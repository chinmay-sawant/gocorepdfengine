module main

import os
import time

fn arg_or(args []string, i int, fallback string) string {
	if i >= 0 && i < args.len {
		return args[i]
	}
	return fallback
}

fn fail(err IError) {
	eprintln('error: ${err.msg()}')
	exit(1)
}

fn write_pdf(out string, pdf []u8, announce bool) ! {
	if out == '-' {
		print(pdf.bytestr())
		return
	}
	os.write_bytes(out, pdf)!
	if announce {
		println('saved ${out} (${pdf.len} bytes)')
	}
}

fn run_minimal(out string, a4 bool) ! {
	mut reg := new_registry()
	mut mode := mode_pdf20
	if a4 {
		mode = mode_pdf20 | mode_pdfa4 | mode_pdfua2 | mode_embed_fonts
		register_standard(mut reg, 'Helvetica') or {
			// best effort, as in Blood main
		}
	}
	pdf := generate_minimal_pdf('Hello from V corepdf', mode, 24.0, mut reg)!
	write_pdf(out, pdf, true)!
}

fn run_table(out string) ! {
	white := rgb_white()
	black := rgb_black()
	dark := RGB{ r: 0.08, g: 0.38, b: 0.55 }
	mut rows := []Row{}
	rows << Row{
		cells: [
			styled_cell('Item', 'Helvetica', 10.0, white, dark, true, 170.0, 0.0),
			styled_cell('Qty', 'Helvetica', 10.0, white, dark, true, 170.0, 0.0),
			styled_cell('Amount', 'Helvetica', 10.0, white, dark, true, 170.0, 0.0),
		]
	}
	rows << Row{
		cells: [
			styled_cell('RELIANCE', 'Helvetica', 10.0, black, white, false, 170.0, 0.0),
			styled_cell('10', 'Helvetica', 10.0, black, white, false, 170.0, 0.0),
			styled_cell('2500.00', 'Helvetica', 10.0, black, white, false, 170.0, 0.0),
		]
	}
	rows << Row{
		cells: [
			styled_cell('TCS', 'Helvetica', 10.0, black, white, false, 170.0, 0.0),
			styled_cell('5', 'Helvetica', 10.0, black, white, false, 170.0, 0.0),
			styled_cell('17500.00', 'Helvetica', 10.0, black, white, false, 170.0, 0.0),
		]
	}
	mut d := new_doc(mode_pdf20)
	mut reg := new_registry()
	mut fl := new_flow(595.28, 841.89, 36.0, 559.28, 805.89, 36.0)
	flow_table(mut fl, mut reg, TableLayout{ rows: rows }, false)
	pages := finish_flow_pages(mut fl, mut reg, '', false)
	fonts := emit_fonts(mut d, mut reg, mode_pdf20)
	mut specs := []PageSpec{}
	for page in pages {
		mut spec := new_page_spec(595.28, 841.89)
		spec.content = page
		spec.fonts = font_res_vec_clone(fonts)
		specs << spec
	}
	if specs.len == 0 {
		specs << new_page_spec(595.28, 841.89)
	}
	pdf := finish_pdf(mut d, FinishOpts{ mode: mode_pdf20, title: 'V table', lang: 'en-US' }, specs, '')
	write_pdf(out, pdf, true)!
}

fn run_pdf(tier string, out string, compliant bool) ! {
	path := resolve_note_path(tier_file(tier))!
	base := load_note(path)!
	note := prepare_note(base, tier, tier_cached_seed(tier))
	pdf := render_note(note, RenderOpts{ compliant: compliant })!
	write_pdf(out, pdf, true)!
}

fn run_bench_one(tier string, iterations u64, cache bool, compliant bool) ! {
	start := time.now().unix_nano()
	checksum := bench_generation(tier, iterations, cache, compliant)!
	elapsed_ns := time.now().unix_nano() - start
	total_ms := f64(elapsed_ns) / 1.0e6
	ops := if elapsed_ns > 0 { f64(iterations) * 1.0e9 / f64(elapsed_ns) } else { 0.0 }
	cache_s := if cache { 'cache' } else { 'nocache' }
	comp_s := if compliant { 'comply' } else { 'nocomply' }
	println('bench tier=${tier} iters=${iterations} total_ms=${total_ms} ops_per_sec=${ops} checksum=${checksum} ${cache_s} ${comp_s}')
}

fn run_bench_pages(pages u64, iterations u64, compliant bool) ! {
	start := time.now().unix_nano()
	checksum := bench_pages_generation(pages, iterations, compliant)!
	elapsed_ns := time.now().unix_nano() - start
	total_ms := f64(elapsed_ns) / 1.0e6
	ops := if elapsed_ns > 0 { f64(iterations) * 1.0e9 / f64(elapsed_ns) } else { 0.0 }
	comp_s := if compliant { 'comply' } else { 'nocomply' }
	println('benchpages pages=${pages} iters=${iterations} total_ms=${total_ms} ops_per_sec=${ops} checksum=${checksum} ${comp_s}')
}

fn run_pdf_pages(pages u64, out string, compliant bool) ! {
	pdf := generate_pages_pdf(pages, compliant)!
	write_pdf(out, pdf, true)!
}

fn run_bench(tier_arg string, iterations u64, cache bool, compliant bool) ! {
	if tier_arg == 'all' {
		for tier in ['retail', 'active', 'hft'] {
			run_bench_one(tier, iterations, cache, compliant)!
		}
		return
	}
	run_bench_one(tier_arg, iterations, cache, compliant)!
}

fn dispatch(args []string) ! {
	if args.len == 0 {
		run_minimal('corepdf_minimal.pdf', false)!
	} else if args[0] == 'minimal' {
		run_minimal(arg_or(args, 1, 'corepdf_minimal.pdf'), false)!
	} else if args[0] == 'minimal-a4' {
		run_minimal(arg_or(args, 1, 'corepdf_minimal_a4.pdf'), true)!
	} else if args[0] == 'table' {
		run_table(arg_or(args, 1, 'corepdf_table.pdf'))!
	} else if args[0] == 'pdf' {
		tier := arg_or(args, 1, 'retail')
		out := arg_or(args, 2, '-')
		compliant := args.len <= 3 || args[3] != 'nocomply'
		run_pdf(tier, out, compliant)!
	} else if args[0] == 'benchpages' {
		pages_s := arg_or(args, 1, '100')
		pages_i := pages_s.int()
		if pages_i < 0 {
			return error('pages must be non-negative: ${pages_s}')
		}
		iter_s := arg_or(args, 2, '5')
		iter_i := iter_s.int()
		if iter_i < 0 {
			return error('iterations must be non-negative: ${iter_s}')
		}
		compliant := args.len <= 3 || args[3] != 'nocomply'
		run_bench_pages(u64(pages_i), u64(iter_i), compliant)!
	} else if args[0] == 'pdfpages' {
		pages_s := arg_or(args, 1, '100')
		pages_i := pages_s.int()
		if pages_i < 0 {
			return error('pages must be non-negative: ${pages_s}')
		}
		out := arg_or(args, 2, '-')
		compliant := args.len <= 3 || args[3] != 'nocomply'
		run_pdf_pages(u64(pages_i), out, compliant)!
	} else if args[0] == 'bench' {
		tier := arg_or(args, 1, 'all')
		iter_s := arg_or(args, 2, '5')
		iter_i := iter_s.int()
		if iter_i < 0 {
			return error('iterations must be non-negative: ${iter_s}')
		}
		iterations := u64(iter_i)
		cache := args.len <= 3 || args[3] != 'nocache'
		compliant := args.len <= 4 || args[4] != 'nocomply'
		run_bench(tier, iterations, cache, compliant)!
	} else {
		eprintln(usage_text())
		exit(2)
	}
}

fn main() {
	mut rest := []string{}
	if os.args.len > 0 {
		rest = os.args[1..]
	}
	dispatch(rest) or { fail(err) }
}
