//! Content-stream operators (Blood `content.blood`).

use crate::write::append_pdf_string;

const DIGITS: &[u8; 10] = b"0123456789";
const HEX_DIGITS: &[u8; 16] = b"0123456789ABCDEF";

/// Append the write.rs number format for x to `buf`, with no String alloc:
/// non-finite yields "0", magnitudes saturate at 9e16, rounding is to
/// 2 decimals via the scaled i64, trailing zeros/dot are trimmed.
fn push_fmt_num(buf: &mut Vec<u8>, x: f64) {
    if !x.is_finite() {
        buf.push(b'0');
        return;
    }
    // Integral fast path (colors, sizes, most widths): same digits the
    // scaled-i64 path below produces, without the scale/div/mod work.
    // Magnitudes above 9e16 fall through to the clamping path.
    if x == x.trunc() && x.abs() <= 9.0e16 {
        if x == 0.0 {
            buf.push(b'0');
            return;
        }
        if x < 0.0 {
            buf.push(b'-');
        }
        push_u64(buf, x.abs() as u64);
        return;
    }
    let clamped = x.clamp(-9.0e16, 9.0e16);
    let scaled: i64 = if clamped >= 0.0 {
        (clamped * 100.0 + 0.5) as i64
    } else {
        (clamped * 100.0 - 0.5) as i64
    };
    if scaled == 0 {
        buf.push(b'0');
        return;
    }
    let neg = scaled < 0;
    let mag = scaled.unsigned_abs();
    let mut int_part = mag / 100;
    let frac = mag % 100;

    // Integer part, least-significant digit first.
    let mut rev = [0u8; 20];
    let mut n = 0usize;
    loop {
        rev[n] = DIGITS[(int_part % 10) as usize];
        n += 1;
        int_part /= 10;
        if int_part == 0 {
            break;
        }
    }

    let mut tmp = [0u8; 24];
    let mut pos = 0usize;
    if neg {
        tmp[pos] = b'-';
        pos += 1;
    }
    while n > 0 {
        n -= 1;
        tmp[pos] = rev[n];
        pos += 1;
    }
    if frac != 0 {
        tmp[pos] = b'.';
        pos += 1;
        if frac.is_multiple_of(10) {
            tmp[pos] = DIGITS[(frac / 10) as usize];
            pos += 1;
        } else if frac < 10 {
            tmp[pos] = b'0';
            pos += 1;
            tmp[pos] = DIGITS[frac as usize];
            pos += 1;
        } else {
            tmp[pos] = DIGITS[(frac / 10) as usize];
            pos += 1;
            tmp[pos] = DIGITS[(frac % 10) as usize];
            pos += 1;
        }
    }
    buf.extend_from_slice(&tmp[..pos]);
}

/// Append a decimal u64 without allocating a String.
fn push_u64(buf: &mut Vec<u8>, mut v: u64) {
    let mut rev = [0u8; 20];
    let mut n = 0usize;
    loop {
        rev[n] = DIGITS[(v % 10) as usize];
        n += 1;
        v /= 10;
        if v == 0 {
            break;
        }
    }
    let mut tmp = [0u8; 20];
    let mut pos = 0usize;
    while n > 0 {
        n -= 1;
        tmp[pos] = rev[n];
        pos += 1;
    }
    buf.extend_from_slice(&tmp[..pos]);
}

/// Append-only content builder. `buf` is a byte buffer with capacity
/// growth (amortized appends — never per-op string recopying).
#[derive(Debug, Default)]
pub struct ContentBuilder {
    pub buf: Vec<u8>,
}

impl ContentBuilder {
    pub fn new() -> Self {
        ContentBuilder { buf: Vec::new() }
    }

    pub fn content_bytes(&self) -> &[u8] {
        &self.buf
    }

    fn push_num(&mut self, x: f64) {
        push_fmt_num(&mut self.buf, x);
    }

    fn push_nums6(&mut self, values: [f64; 6], suffix: &[u8]) {
        for (i, v) in values.iter().enumerate() {
            if i > 0 {
                self.buf.push(b' ');
            }
            self.push_num(*v);
        }
        self.buf.extend_from_slice(suffix);
    }

    pub fn c_bt(&mut self) {
        self.buf.extend_from_slice(b"BT\n");
    }
    pub fn c_et(&mut self) {
        self.buf.extend_from_slice(b"ET\n");
    }
    pub fn c_tf(&mut self, name: &str, size: f64) {
        self.buf.push(b'/');
        self.buf.extend_from_slice(name.as_bytes());
        self.buf.push(b' ');
        self.push_num(size);
        self.buf.extend_from_slice(b" Tf\n");
    }
    pub fn c_td(&mut self, tx: f64, ty: f64) {
        self.push_num(tx);
        self.buf.push(b' ');
        self.push_num(ty);
        self.buf.extend_from_slice(b" Td\n");
    }
    pub fn c_tj(&mut self, text: &str) {
        // Escape straight into the content buffer: no intermediate
        // String allocation per text line (pdf_string semantics).
        if let Some(extra) = text.len().checked_add(6) {
            self.buf.reserve(extra);
        }
        append_pdf_string(&mut self.buf, text);
        self.buf.extend_from_slice(b" Tj\n");
    }
    pub fn c_tj_cid(&mut self, text: &str) {
        // Up-front reserve: at most 4 hex digits per input byte (ASCII
        // chars are the worst case at 4 digits per byte), plus the
        // "<" and "> Tj\n" framing. Checked so reserve cannot overflow.
        if let Some(extra) = text.len().checked_mul(4).and_then(|n| n.checked_add(6)) {
            self.buf.reserve(extra);
        }
        self.buf.push(b'<');
        for ch in text.chars() {
            let cp = ch as u32;
            if cp <= 0xFFFF {
                // BMP fast path: exactly 4 hex digits (zero-padded),
                // identical to the general min-4-digit loop below.
                self.buf.push(HEX_DIGITS[((cp >> 12) & 0xF) as usize]);
                self.buf.push(HEX_DIGITS[((cp >> 8) & 0xF) as usize]);
                self.buf.push(HEX_DIGITS[((cp >> 4) & 0xF) as usize]);
                self.buf.push(HEX_DIGITS[(cp & 0xF) as usize]);
                continue;
            }
            let mut x = cp;
            let mut rev = [0u8; 6];
            let mut n = 0usize;
            loop {
                rev[n] = HEX_DIGITS[(x & 0xF) as usize];
                n += 1;
                x >>= 4;
                if x == 0 {
                    break;
                }
            }
            let total = n.max(4);
            for _ in n..total {
                self.buf.push(b'0');
            }
            while n > 0 {
                n -= 1;
                self.buf.push(rev[n]);
            }
        }
        self.buf.extend_from_slice(b"> Tj\n");
    }
    pub fn c_tm(&mut self, a: f64, b: f64, cc: f64, dd: f64, e: f64, f: f64) {
        self.push_nums6([a, b, cc, dd, e, f], b" Tm\n");
    }
    pub fn c_tl(&mut self, leading: f64) {
        self.push_num(leading);
        self.buf.extend_from_slice(b" TL\n");
    }
    pub fn c_re(&mut self, x: f64, y: f64, w: f64, h: f64) {
        self.push_num(x);
        self.buf.push(b' ');
        self.push_num(y);
        self.buf.push(b' ');
        self.push_num(w);
        self.buf.push(b' ');
        self.push_num(h);
        self.buf.extend_from_slice(b" re\n");
    }
    pub fn c_m(&mut self, x: f64, y: f64) {
        self.push_num(x);
        self.buf.push(b' ');
        self.push_num(y);
        self.buf.extend_from_slice(b" m\n");
    }
    pub fn c_l(&mut self, x: f64, y: f64) {
        self.push_num(x);
        self.buf.push(b' ');
        self.push_num(y);
        self.buf.extend_from_slice(b" l\n");
    }
    pub fn c_h(&mut self) {
        self.buf.extend_from_slice(b"h\n");
    }
    pub fn c_close_stroke(&mut self) {
        self.buf.extend_from_slice(b"s\n");
    }
    pub fn c_stroke(&mut self) {
        self.buf.extend_from_slice(b"S\n");
    }
    pub fn c_f(&mut self) {
        self.buf.extend_from_slice(b"f\n");
    }
    pub fn c_w(&mut self, width: f64) {
        self.push_num(width);
        self.buf.extend_from_slice(b" w\n");
    }
    pub fn c_rg(&mut self, r: f64, g: f64, b: f64) {
        self.push_num(r);
        self.buf.push(b' ');
        self.push_num(g);
        self.buf.push(b' ');
        self.push_num(b);
        self.buf.extend_from_slice(b" rg\n");
    }
    pub fn c_rg_stroke(&mut self, r: f64, g: f64, b: f64) {
        self.push_num(r);
        self.buf.push(b' ');
        self.push_num(g);
        self.buf.push(b' ');
        self.push_num(b);
        self.buf.extend_from_slice(b" RG\n");
    }
    pub fn c_g(&mut self, gray: f64) {
        self.push_num(gray);
        self.buf.extend_from_slice(b" g\n");
    }
    pub fn c_q_save(&mut self) {
        self.buf.extend_from_slice(b"q\n");
    }
    pub fn c_q_restore(&mut self) {
        self.buf.extend_from_slice(b"Q\n");
    }
    pub fn c_cm(&mut self, a: f64, b: f64, cc: f64, dd: f64, e: f64, f: f64) {
        self.push_nums6([a, b, cc, dd, e, f], b" cm\n");
    }
    pub fn c_do(&mut self, name: &str) {
        self.buf.push(b'/');
        self.buf.extend_from_slice(name.as_bytes());
        self.buf.extend_from_slice(b" Do\n");
    }
    pub fn c_bdc(&mut self, tag: &str, mcid: u64) {
        self.buf.push(b'/');
        self.buf.extend_from_slice(tag.as_bytes());
        self.buf.extend_from_slice(b" <</MCID ");
        push_u64(&mut self.buf, mcid);
        self.buf.extend_from_slice(b">> BDC\n");
    }
    pub fn c_bmc(&mut self, tag: &str) {
        self.buf.push(b'/');
        self.buf.extend_from_slice(tag.as_bytes());
        self.buf.extend_from_slice(b" BMC\n");
    }
    pub fn c_emc(&mut self) {
        self.buf.extend_from_slice(b"EMC\n");
    }
    pub fn c_artifact_top(&mut self) {
        self.buf
            .extend_from_slice(b"/Artifact << /Attached [/Top] /Type /Pagination >> BDC\n");
    }
}

pub fn new_content() -> ContentBuilder {
    ContentBuilder::new()
}

#[cfg(test)]
mod tests {
    use super::*;

    fn text(c: &ContentBuilder) -> String {
        String::from_utf8(c.content_bytes().to_vec()).unwrap()
    }

    #[test]
    fn content_text_ops_exact() {
        let mut c = new_content();
        c.c_bt();
        c.c_tf("F1", 12.0);
        c.c_td(72.0, 700.0);
        c.c_tj("Hi (x)");
        c.c_et();
        assert_eq!(text(&c), "BT\n/F1 12 Tf\n72 700 Td\n(Hi \\(x\\)) Tj\nET\n");
        assert_eq!(c.content_bytes().len(), c.buf.len());
    }

    #[test]
    fn content_tj_cid_and_bdc_exact() {
        let mut c = new_content();
        c.c_bdc("P", 0);
        c.c_tj_cid("A");
        c.c_emc();
        assert_eq!(text(&c), "/P <</MCID 0>> BDC\n<0041> Tj\nEMC\n");

        let mut c2 = new_content();
        c2.c_tj_cid("A\u{e9}");
        assert_eq!(text(&c2), "<004100E9> Tj\n");
    }

    #[test]
    fn content_tj_cid_astral_and_empty() {
        let mut c = new_content();
        c.c_tj_cid("\u{1F600}");
        assert_eq!(text(&c), "<1F600> Tj\n");

        let mut c = new_content();
        c.c_tj_cid("\u{10FFFF}");
        assert_eq!(text(&c), "<10FFFF> Tj\n");

        let mut c = new_content();
        c.c_tj_cid("");
        assert_eq!(text(&c), "<> Tj\n");

        // NUL and DEL-ish controls encode as their codepoints, min 4 digits.
        let mut c = new_content();
        c.c_tj_cid("\u{0}\u{1f}");
        assert_eq!(text(&c), "<0000001F> Tj\n");
    }

    #[test]
    fn content_tj_pdf_string_escapes() {
        let mut c = new_content();
        c.c_tj("a(b)c\\d\ne\rf\tg\u{1}h\u{e9}\u{1F600}");
        // \t is special-cased in pdf_string; other controls and
        // codepoints >= 128 become octal escapes. U+1F600 = 128512
        // decimal = 0o373000.
        assert_eq!(
            text(&c),
            "(a\\(b\\)c\\\\d\\ne\\rf\\tg\\001h\\351\\373000) Tj\n"
        );
        let mut c = new_content();
        c.c_tj("");
        assert_eq!(text(&c), "() Tj\n");
        // DEL (127) is plain, not octal: only <32 and >=128 escape.
        let mut c = new_content();
        c.c_tj("a\u{7f}b");
        assert_eq!(text(&c), "(a\u{7f}b) Tj\n");
    }

    #[test]
    fn content_path_ops_exact() {
        let mut c = new_content();
        c.c_q_save();
        c.c_rg(1.0, 0.0, 0.5);
        c.c_rg_stroke(0.0, 0.0, 0.0);
        c.c_w(0.5);
        c.c_re(36.0, 700.0, 100.0, 20.0);
        c.c_f();
        c.c_m(36.0, 700.0);
        c.c_l(136.0, 700.0);
        c.c_h();
        c.c_close_stroke();
        c.c_stroke();
        c.c_g(0.85);
        c.c_cm(1.0, 0.0, 0.0, 1.0, 10.0, 20.0);
        c.c_do("Im1");
        c.c_bmc("Artifact");
        c.c_q_restore();
        assert_eq!(
            text(&c),
            "q\n1 0 0.5 rg\n0 0 0 RG\n0.5 w\n36 700 100 20 re\nf\n36 700 m\n136 700 l\nh\ns\nS\n0.85 g\n1 0 0 1 10 20 cm\n/Im1 Do\n/Artifact BMC\nQ\n"
        );
    }

    #[test]
    fn content_tm_tl_artifact_exact() {
        let mut c = new_content();
        c.c_tm(1.0, 0.0, 0.0, 1.0, 72.0, 691.89);
        c.c_tl(14.0);
        c.c_artifact_top();
        assert_eq!(
            text(&c),
            "1 0 0 1 72 691.89 Tm\n14 TL\n/Artifact << /Attached [/Top] /Type /Pagination >> BDC\n"
        );
    }

    #[test]
    fn content_number_edges_match_fmt_num() {
        let mut c = new_content();
        c.c_td(f64::NAN, f64::INFINITY);
        c.c_td(f64::NEG_INFINITY, -0.0);
        c.c_td(1e30, -1e30);
        c.c_td(3.3333, 0.5);
        c.c_td(-12.30, 100.0);
        c.c_tf("F1", 12.005);
        assert_eq!(
            text(&c),
            "0 0 Td\n0 0 Td\n90000000000000000 -90000000000000000 Td\n3.33 0.5 Td\n-12.3 100 Td\n/F1 12.01 Tf\n"
        );
    }

    #[test]
    fn content_bdc_large_mcid_and_empty_names() {
        let mut c = new_content();
        c.c_bdc("P", 18446744073709551615);
        c.c_tf("", 12.0);
        c.c_do("");
        c.c_bmc("");
        assert_eq!(
            text(&c),
            "/P <</MCID 18446744073709551615>> BDC\n/ 12 Tf\n/ Do\n/ BMC\n"
        );
    }

    #[test]
    fn builder_reuse_after_clear() {
        let mut c = new_content();
        c.c_bt();
        c.c_tf("F1", 12.0);
        c.c_tj("Hi");
        c.c_et();
        let first = c.content_bytes().to_vec();
        c.buf.clear();
        assert!(c.content_bytes().is_empty());
        c.c_bt();
        c.c_tf("F1", 12.0);
        c.c_tj("Hi");
        c.c_et();
        assert_eq!(c.content_bytes(), first.as_slice());

        let mut fresh = ContentBuilder::new();
        fresh.c_bt();
        assert_eq!(fresh.content_bytes(), b"BT\n");
    }
}
