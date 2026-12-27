//! Low-level PDF syntax helpers (Blood `write.blood`).

pub fn ref_str(id: u64) -> String {
    format!("{id} 0 R")
}

/// Round to 2 decimals, trim trailing zeros/dot
/// (100.0 -> "100", 595.28 -> "595.28", 0.5 -> "0.5", 3.3333 -> "3.33", -0.0 -> "0").
/// Non-finite input yields "0"; magnitudes saturate at 9e16 so the scaled
/// i64 conversion can never overflow (V audit fix, kept here from the start).
pub fn fmt_num(x: f64) -> String {
    if !x.is_finite() {
        return "0".to_string();
    }
    let clamped = x.clamp(-9.0e16, 9.0e16);
    let scaled: i64 = if clamped >= 0.0 {
        (clamped * 100.0 + 0.5) as i64
    } else {
        (clamped * 100.0 - 0.5) as i64
    };
    if scaled == 0 {
        return "0".to_string();
    }
    let neg = scaled < 0;
    let mag = scaled.unsigned_abs();
    let int_part = mag / 100;
    let frac = mag % 100;
    let sign = if neg { "-" } else { "" };
    if frac == 0 {
        format!("{sign}{int_part}")
    } else if frac.is_multiple_of(10) {
        format!("{sign}{int_part}.{}", frac / 10)
    } else if frac < 10 {
        format!("{sign}{int_part}.0{frac}")
    } else {
        format!("{sign}{int_part}.{frac}")
    }
}

/// Append `\ooo` (backslash plus at least 3 octal digits) for `cp`.
fn push_octal(out: &mut Vec<u8>, cp: u32) {
    out.push(b'\\');
    if cp == 0 {
        out.extend_from_slice(b"000");
        return;
    }
    let mut rev = [0u8; 11];
    let mut n = 0usize;
    let mut v = cp;
    while v > 0 {
        rev[n] = b'0' + (v % 8) as u8;
        n += 1;
        v /= 8;
    }
    for _ in n..3 {
        out.push(b'0');
    }
    while n > 0 {
        n -= 1;
        out.push(rev[n]);
    }
}

/// Append the literal-string form of `s` (parentheses included) directly
/// to `out`: escapes `(`, `)`, `\`; `\n`/`\r`/`\t` short forms; other
/// controls and codepoints >= 128 as octal (Blood semantics, identical
/// to `pdf_string`). Runs of plain ASCII (32..=127) copy in one slice.
/// Output is pure ASCII.
pub(crate) fn append_pdf_string(out: &mut Vec<u8>, s: &str) {
    out.push(b'(');
    let bytes = s.as_bytes();
    let mut i = 0usize;
    while i < bytes.len() {
        match bytes[i] {
            b'(' => {
                out.extend_from_slice(b"\\(");
                i += 1;
            }
            b')' => {
                out.extend_from_slice(b"\\)");
                i += 1;
            }
            b'\\' => {
                out.extend_from_slice(b"\\\\");
                i += 1;
            }
            b'\n' => {
                out.extend_from_slice(b"\\n");
                i += 1;
            }
            b'\r' => {
                out.extend_from_slice(b"\\r");
                i += 1;
            }
            b'\t' => {
                out.extend_from_slice(b"\\t");
                i += 1;
            }
            32..=127 => {
                let start = i;
                while i < bytes.len() {
                    match bytes[i] {
                        32..=127 if bytes[i] != b'(' && bytes[i] != b')' && bytes[i] != b'\\' => {
                            i += 1;
                        }
                        _ => break,
                    }
                }
                out.extend_from_slice(&bytes[start..i]);
            }
            _ => match s.get(i..).and_then(|rest| rest.chars().next()) {
                Some(ch) => {
                    push_octal(out, ch as u32);
                    i += ch.len_utf8();
                }
                None => {
                    i += 1;
                }
            },
        }
    }
    out.push(b')');
}

/// Literal string with parentheses, escaping `(`, `)`, `\`, and control
/// characters; codepoints >= 128 as octal escapes (Blood semantics).
pub fn pdf_string(s: &str) -> String {
    let mut out: Vec<u8> = Vec::with_capacity(s.len() + 2);
    append_pdf_string(&mut out, s);
    String::from_utf8(out).unwrap_or_default()
}

pub fn hex_string(data: &[u8]) -> String {
    const DIGITS: &[u8; 16] = b"0123456789ABCDEF";
    let mut out = String::with_capacity(data.len() * 2 + 2);
    out.push('<');
    for &b in data {
        out.push(DIGITS[(b >> 4) as usize] as char);
        out.push(DIGITS[(b & 0xF) as usize] as char);
    }
    out.push('>');
    out
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn fmt_num_cases() {
        assert_eq!(fmt_num(100.0), "100");
        assert_eq!(fmt_num(595.28), "595.28");
        assert_eq!(fmt_num(0.5), "0.5");
        assert_eq!(fmt_num(3.3333), "3.33");
        assert_eq!(fmt_num(-0.0), "0");
        assert_eq!(fmt_num(-12.30), "-12.3");
        assert_eq!(fmt_num(f64::NAN), "0");
        assert_eq!(fmt_num(f64::INFINITY), "0");
        assert_eq!(fmt_num(1e30), "90000000000000000");
    }

    #[test]
    fn ref_and_strings() {
        assert_eq!(ref_str(12), "12 0 R");
        assert_eq!(pdf_string("a(b)"), "(a\\(b\\))");
        assert_eq!(pdf_string("a\\b"), "(a\\\\b)");
        assert_eq!(pdf_string("a\u{7f}b"), "(a\u{7f}b)");
        assert_eq!(hex_string(&[0xAB, 0x0C]), "<AB0C>");
    }
}
