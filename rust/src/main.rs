//! CLI dispatch mirroring blood/main.blood (bench timing wraps the
//! generation loops here, output format parsed by bench_pdf.py /
//! bench_pages.py / bench_x10.py — do not change the field names).

use corepdf::bench::{
    bench_generation, bench_pages_generation, generate_pages_pdf, tier_cached_seed, tier_file,
};
use corepdf::engine::{generate_minimal_pdf, usage_text, FinishOpts};
use corepdf::font::FontRegistry;
use corepdf::layout::{finish_flow_pages, flow_table, new_flow, styled_cell, Row, TableLayout};
use corepdf::render::{render_note, RenderOpts};
use corepdf::types::{
    CoreError, PageSpec, PdfDoc, Rgb, MODE_EMBED_FONTS, MODE_PDF20, MODE_PDFA4, MODE_PDFUA2,
};
use std::io::Write;
use std::process::ExitCode;
use std::time::Instant;

fn arg_or(args: &[String], i: usize, fallback: &str) -> String {
    args.get(i).cloned().unwrap_or_else(|| fallback.to_string())
}

fn write_pdf(out: &str, pdf: &[u8], announce: bool) -> Result<(), CoreError> {
    if out == "-" {
        std::io::stdout().lock().write_all(pdf)?;
        return Ok(());
    }
    std::fs::write(out, pdf)?;
    if announce {
        println!("saved {out} ({} bytes)", pdf.len());
    }
    Ok(())
}

fn run_minimal(out: &str, a4: bool) -> Result<(), CoreError> {
    let mut reg = FontRegistry::new();
    let mut mode = MODE_PDF20;
    if a4 {
        mode |= MODE_PDFA4 | MODE_PDFUA2 | MODE_EMBED_FONTS;
        let _ = reg.register_standard("Helvetica");
    }
    let pdf = generate_minimal_pdf("Hello from Rust corepdf", mode, 24.0, &mut reg)?;
    write_pdf(out, &pdf, true)
}

fn run_table(out: &str) -> Result<(), CoreError> {
    let white = Rgb {
        r: 1.0,
        g: 1.0,
        b: 1.0,
    };
    let black = Rgb {
        r: 0.0,
        g: 0.0,
        b: 0.0,
    };
    let dark = Rgb {
        r: 0.08,
        g: 0.38,
        b: 0.55,
    };
    let rows = vec![
        Row {
            cells: vec![
                styled_cell("Item", "Helvetica", 10.0, white, dark, true, 170.0, 0.0),
                styled_cell("Qty", "Helvetica", 10.0, white, dark, true, 170.0, 0.0),
                styled_cell("Amount", "Helvetica", 10.0, white, dark, true, 170.0, 0.0),
            ],
            height: 0.0,
        },
        Row {
            cells: vec![
                styled_cell(
                    "RELIANCE",
                    "Helvetica",
                    10.0,
                    black,
                    white,
                    false,
                    170.0,
                    0.0,
                ),
                styled_cell("10", "Helvetica", 10.0, black, white, false, 170.0, 0.0),
                styled_cell(
                    "2500.00",
                    "Helvetica",
                    10.0,
                    black,
                    white,
                    false,
                    170.0,
                    0.0,
                ),
            ],
            height: 0.0,
        },
        Row {
            cells: vec![
                styled_cell("TCS", "Helvetica", 10.0, black, white, false, 170.0, 0.0),
                styled_cell("5", "Helvetica", 10.0, black, white, false, 170.0, 0.0),
                styled_cell(
                    "17500.00",
                    "Helvetica",
                    10.0,
                    black,
                    white,
                    false,
                    170.0,
                    0.0,
                ),
            ],
            height: 0.0,
        },
    ];
    let mut d = PdfDoc::new(MODE_PDF20);
    let mut reg = FontRegistry::new();
    let mut fl = new_flow(595.28, 841.89, 36.0, 559.28, 805.89, 36.0);
    flow_table(&mut fl, &mut reg, &TableLayout { rows }, false);
    let pages = finish_flow_pages(&mut fl, &mut reg, "", false);
    let fonts = corepdf::font::emit_fonts(&mut d, &mut reg, MODE_PDF20);
    let mut specs: Vec<PageSpec> = pages
        .iter()
        .map(|page| {
            let mut spec = PageSpec::new(595.28, 841.89);
            spec.content = page.clone();
            spec.fonts = corepdf::types::font_res_vec_clone(&fonts);
            spec
        })
        .collect();
    if specs.is_empty() {
        specs.push(PageSpec::new(595.28, 841.89));
    }
    let pdf = corepdf::engine::finish_pdf(
        &mut d,
        &FinishOpts {
            mode: MODE_PDF20,
            title: "Rust table".to_string(),
            author: String::new(),
            lang: "en-US".to_string(),
        },
        &specs,
        "",
    );
    if pdf.is_empty() {
        return Err(CoreError::Parse("failed to build pdf".to_string()));
    }
    write_pdf(out, &pdf, true)
}

fn run_pdf(tier: &str, out: &str, compliant: bool) -> Result<(), CoreError> {
    let path = corepdf::bench::resolve_note_path(tier_file(tier))?;
    let base = corepdf::model::load_note(&path)?;
    let note = corepdf::bench::prepare_note(&base, tier, tier_cached_seed(tier));
    let opts = RenderOpts {
        compliant,
        watermark: String::new(),
    };
    let pdf = render_note(&note, &opts)?;
    write_pdf(out, &pdf, true)
}

fn run_bench_one(
    tier: &str,
    iterations: u64,
    cache: bool,
    compliant: bool,
) -> Result<(), CoreError> {
    let start = Instant::now();
    let checksum = bench_generation(tier, iterations, cache, compliant)?;
    let elapsed = start.elapsed();
    let total_ms = elapsed.as_secs_f64() * 1000.0;
    let ops = if elapsed.as_nanos() > 0 {
        iterations as f64 * 1.0e9 / elapsed.as_nanos() as f64
    } else {
        0.0
    };
    println!(
        "bench tier={tier} iters={iterations} total_ms={total_ms} ops_per_sec={ops} checksum={checksum} {} {}",
        if cache { "cache" } else { "nocache" },
        if compliant { "comply" } else { "nocomply" }
    );
    Ok(())
}

fn run_bench(
    tier_arg: &str,
    iterations: u64,
    cache: bool,
    compliant: bool,
) -> Result<(), CoreError> {
    if tier_arg == "all" {
        for tier in ["retail", "active", "hft"] {
            run_bench_one(tier, iterations, cache, compliant)?;
        }
        return Ok(());
    }
    run_bench_one(tier_arg, iterations, cache, compliant)
}

fn run_bench_pages(pages: u64, iterations: u64, compliant: bool) -> Result<(), CoreError> {
    let start = Instant::now();
    let checksum = bench_pages_generation(pages, iterations, compliant)?;
    let elapsed = start.elapsed();
    let total_ms = elapsed.as_secs_f64() * 1000.0;
    let ops = if elapsed.as_nanos() > 0 {
        iterations as f64 * 1.0e9 / elapsed.as_nanos() as f64
    } else {
        0.0
    };
    println!(
        "benchpages pages={pages} iters={iterations} total_ms={total_ms} ops_per_sec={ops} checksum={checksum} {}",
        if compliant { "comply" } else { "nocomply" }
    );
    Ok(())
}

fn run_pdf_pages(pages: u64, out: &str, compliant: bool) -> Result<(), CoreError> {
    let pdf = generate_pages_pdf(pages, compliant)?;
    write_pdf(out, &pdf, true)
}

fn parse_num(s: &str) -> Result<u64, std::num::ParseIntError> {
    s.parse::<u64>()
}

fn dispatch(args: &[String]) -> Result<(), CoreError> {
    if args.is_empty() {
        return run_minimal("corepdf_minimal.pdf", false);
    }
    match args[0].as_str() {
        "minimal" => run_minimal(&arg_or(args, 1, "corepdf_minimal.pdf"), false),
        "minimal-a4" => run_minimal(&arg_or(args, 1, "corepdf_minimal_a4.pdf"), true),
        "table" => run_table(&arg_or(args, 1, "corepdf_table.pdf")),
        "pdf" => {
            let tier = arg_or(args, 1, "retail");
            let out = arg_or(args, 2, "-");
            let compliant = !(args.len() > 3 && args[3] == "nocomply");
            run_pdf(&tier, &out, compliant)
        }
        "benchpages" => {
            let pages_s = arg_or(args, 1, "100");
            let pages = parse_num(&pages_s)
                .map_err(|_| CoreError::InvalidArgument(format!("bad page count: {pages_s}")))?;
            let iter_s = arg_or(args, 2, "5");
            let iterations = parse_num(&iter_s).map_err(|_| {
                CoreError::InvalidArgument(format!("bad iteration count: {iter_s}"))
            })?;
            let compliant = !(args.len() > 3 && args[3] == "nocomply");
            run_bench_pages(pages, iterations, compliant)
        }
        "pdfpages" => {
            let pages_s = arg_or(args, 1, "100");
            let pages = parse_num(&pages_s)
                .map_err(|_| CoreError::InvalidArgument(format!("bad page count: {pages_s}")))?;
            let out = arg_or(args, 2, "-");
            let compliant = !(args.len() > 3 && args[3] == "nocomply");
            run_pdf_pages(pages, &out, compliant)
        }
        "bench" => {
            let tier = arg_or(args, 1, "all");
            let iter_s = arg_or(args, 2, "5");
            let iterations = parse_num(&iter_s).map_err(|_| {
                CoreError::InvalidArgument(format!("bad iteration count: {iter_s}"))
            })?;
            let cache = !(args.len() > 3 && args[3] == "nocache");
            let compliant = !(args.len() > 4 && args[4] == "nocomply");
            run_bench(&tier, iterations, cache, compliant)
        }
        _ => {
            eprint!("{}", usage_text());
            std::process::exit(2);
        }
    }
}

fn main() -> ExitCode {
    let args: Vec<String> = std::env::args().skip(1).collect();
    match dispatch(&args) {
        Ok(()) => ExitCode::SUCCESS,
        Err(e) => {
            eprintln!("error: {e}");
            ExitCode::from(1)
        }
    }
}
