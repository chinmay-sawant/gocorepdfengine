//! Color + ICC profiles (Blood `color.blood`).

use crate::types::{CoreError, PdfDoc, Result, Rgb};
use std::sync::OnceLock;

pub fn rgb_black() -> Rgb {
    Rgb {
        r: 0.0,
        g: 0.0,
        b: 0.0,
    }
}

pub fn rgb_white() -> Rgb {
    Rgb {
        r: 1.0,
        g: 1.0,
        b: 1.0,
    }
}

fn hex_digit(b: u8, at: usize) -> Result<u32> {
    match b {
        b'0'..=b'9' => Ok(u32::from(b - b'0')),
        b'A'..=b'F' => Ok(u32::from(b - b'A' + 10)),
        b'a'..=b'f' => Ok(u32::from(b - b'a' + 10)),
        _ => Err(CoreError::Parse(format!("invalid hex digit at {at}"))),
    }
}

fn is_trim_byte(b: u8) -> bool {
    // ASCII whitespace: space and \t..\r (9..=13).
    b == b' ' || (9..=13).contains(&b)
}

pub fn parse_hex(s: &str) -> Result<Rgb> {
    // Trim by byte index without allocating (Blood/V semantics).
    let bytes = s.as_bytes();
    let mut lo = 0usize;
    let mut hi = bytes.len();
    while lo < hi && is_trim_byte(bytes[lo]) {
        lo += 1;
    }
    while hi > lo && is_trim_byte(bytes[hi - 1]) {
        hi -= 1;
    }

    let mut start = lo;
    if start < hi && bytes[start] == b'#' {
        start += 1;
    }
    let n = hi - start;
    if n == 3 {
        // In bounds by construction: start + 2 < hi.
        let r = hex_digit(bytes[start], start - lo)?;
        let g = hex_digit(bytes[start + 1], start + 1 - lo)?;
        let b = hex_digit(bytes[start + 2], start + 2 - lo)?;
        let rr = r * 16 + r;
        let gg = g * 16 + g;
        let bb = b * 16 + b;
        Ok(Rgb {
            r: f64::from(rr) / 255.0,
            g: f64::from(gg) / 255.0,
            b: f64::from(bb) / 255.0,
        })
    } else if n == 6 {
        // In bounds by construction: start + 5 < hi.
        let r1 = hex_digit(bytes[start], start - lo)?;
        let r2 = hex_digit(bytes[start + 1], start + 1 - lo)?;
        let g1 = hex_digit(bytes[start + 2], start + 2 - lo)?;
        let g2 = hex_digit(bytes[start + 3], start + 3 - lo)?;
        let b1 = hex_digit(bytes[start + 4], start + 4 - lo)?;
        let b2 = hex_digit(bytes[start + 5], start + 5 - lo)?;
        let rr = r1 * 16 + r2;
        let gg = g1 * 16 + g2;
        let bb = b1 * 16 + b2;
        Ok(Rgb {
            r: f64::from(rr) / 255.0,
            g: f64::from(gg) / 255.0,
            b: f64::from(bb) / 255.0,
        })
    } else {
        Err(CoreError::Parse(format!("invalid hex color length: {n}")))
    }
}

pub fn must_hex(s: &str) -> Rgb {
    parse_hex(s).unwrap_or_else(|_| rgb_black())
}

struct IccTag {
    sig: &'static str,
    data: Vec<u8>,
}

fn align4(n: usize) -> usize {
    let r = n % 4;
    if r == 0 {
        n
    } else {
        n + (4 - r)
    }
}

fn s15_fixed16(v: f64) -> u32 {
    (v * 65536.0) as u32
}

fn put_at(b: &mut [u8], at: usize, s: &str) {
    let sb = s.as_bytes();
    // Callers pass fixed offsets/lengths well within the 128-byte header.
    if at.checked_add(sb.len()).is_some_and(|end| end <= b.len()) {
        b[at..at + sb.len()].copy_from_slice(sb);
    }
}

fn put_u32_be_at(b: &mut [u8], at: usize, v: u32) {
    if at.checked_add(4).is_some_and(|end| end <= b.len()) {
        b[at..at + 4].copy_from_slice(&v.to_be_bytes());
    }
}

fn put_u16_be_at(b: &mut [u8], at: usize, v: u16) {
    if at.checked_add(2).is_some_and(|end| end <= b.len()) {
        b[at..at + 2].copy_from_slice(&v.to_be_bytes());
    }
}

fn push_str(b: &mut Vec<u8>, s: &str) {
    b.extend_from_slice(s.as_bytes());
}

fn push_u32_be(b: &mut Vec<u8>, v: u32) {
    b.extend_from_slice(&v.to_be_bytes());
}

fn push_u16_be(b: &mut Vec<u8>, v: u16) {
    b.extend_from_slice(&v.to_be_bytes());
}

fn build_header(size: u32, device_class: &str, color_space: &str, pcs: &str) -> Vec<u8> {
    let mut b = vec![0u8; 128];
    put_u32_be_at(&mut b, 0, size);
    put_at(&mut b, 4, "appl");
    put_u32_be_at(&mut b, 8, 0x0210_0000);
    put_at(&mut b, 12, device_class);
    put_at(&mut b, 16, color_space);
    put_at(&mut b, 20, pcs);
    put_u16_be_at(&mut b, 24, 2024);
    put_u16_be_at(&mut b, 26, 1);
    put_u16_be_at(&mut b, 28, 1);
    put_u16_be_at(&mut b, 30, 0);
    put_u16_be_at(&mut b, 32, 0);
    put_u16_be_at(&mut b, 34, 0);
    put_at(&mut b, 36, "acsp");
    put_at(&mut b, 40, "APPL");
    put_u32_be_at(&mut b, 64, 0);
    put_u32_be_at(&mut b, 68, s15_fixed16(0.9642));
    put_u32_be_at(&mut b, 72, s15_fixed16(1.0));
    put_u32_be_at(&mut b, 76, s15_fixed16(0.8249));
    put_at(&mut b, 80, "appl");
    b
}

fn build_icc_profile(device_class: &str, color_space: &str, pcs: &str, tags: &[IccTag]) -> Vec<u8> {
    let tag_count = tags.len();
    let tag_table_size = 4 + tag_count * 12;
    let data_start = 128 + tag_table_size;
    let mut total_data_size: usize = 0;
    for t in tags {
        total_data_size += align4(t.data.len());
    }
    let size = data_start + total_data_size;
    let size_u32 = u32::try_from(size).unwrap_or(u32::MAX);
    let mut b = build_header(size_u32, device_class, color_space, pcs);
    push_u32_be(&mut b, u32::try_from(tag_count).unwrap_or(u32::MAX));
    let mut offset = data_start;
    for t in tags {
        push_str(&mut b, t.sig);
        push_u32_be(&mut b, u32::try_from(offset).unwrap_or(u32::MAX));
        push_u32_be(&mut b, u32::try_from(t.data.len()).unwrap_or(u32::MAX));
        offset += align4(t.data.len());
    }
    for t in tags {
        b.extend_from_slice(&t.data);
        while !b.len().is_multiple_of(4) {
            b.push(0);
        }
    }
    b
}

fn build_desc(text: &str) -> Vec<u8> {
    let mut b = Vec::new();
    push_str(&mut b, "desc");
    push_u32_be(&mut b, 0);
    push_u32_be(&mut b, u32::try_from(text.len() + 1).unwrap_or(u32::MAX));
    push_str(&mut b, text);
    b.push(0);
    push_u32_be(&mut b, 0);
    push_u16_be(&mut b, 0);
    b
}

fn build_xyz(x: f64, y: f64, z: f64) -> Vec<u8> {
    let mut b = Vec::new();
    push_str(&mut b, "XYZ ");
    push_u32_be(&mut b, 0);
    push_u32_be(&mut b, s15_fixed16(x));
    push_u32_be(&mut b, s15_fixed16(y));
    push_u32_be(&mut b, s15_fixed16(z));
    b
}

fn build_curve(gamma: f64) -> Vec<u8> {
    let mut b = Vec::new();
    push_str(&mut b, "curv");
    push_u32_be(&mut b, 0);
    push_u32_be(&mut b, 1);
    push_u16_be(
        &mut b,
        u16::try_from((gamma * 256.0 + 0.5) as u32).unwrap_or(u16::MAX),
    );
    b
}

fn build_srgb_profile() -> Vec<u8> {
    build_icc_profile(
        "mntr",
        "RGB ",
        "XYZ ",
        &[
            IccTag {
                sig: "desc",
                data: build_desc("sRGB IEC61966-2.1"),
            },
            IccTag {
                sig: "cprt",
                data: build_desc("Copyright (c)"),
            },
            IccTag {
                sig: "wtpt",
                data: build_xyz(0.9642, 1.0, 0.8249),
            },
            IccTag {
                sig: "rXYZ",
                data: build_xyz(0.4361, 0.2225, 0.0139),
            },
            IccTag {
                sig: "gXYZ",
                data: build_xyz(0.3851, 0.7169, 0.0971),
            },
            IccTag {
                sig: "bXYZ",
                data: build_xyz(0.1431, 0.0606, 0.7140),
            },
            IccTag {
                sig: "rTRC",
                data: build_curve(2.2),
            },
            IccTag {
                sig: "gTRC",
                data: build_curve(2.2),
            },
            IccTag {
                sig: "bTRC",
                data: build_curve(2.2),
            },
        ],
    )
}

fn build_gray_profile() -> Vec<u8> {
    build_icc_profile(
        "mntr",
        "GRAY",
        "XYZ ",
        &[
            IccTag {
                sig: "desc",
                data: build_desc("Gray ICC profile"),
            },
            IccTag {
                sig: "cprt",
                data: build_desc("Copyright (c)"),
            },
            IccTag {
                sig: "wtpt",
                data: build_xyz(0.9642, 1.0, 0.8249),
            },
            IccTag {
                sig: "kTRC",
                data: build_curve(2.2),
            },
        ],
    )
}

static SRGB_PROFILE_CACHE: OnceLock<Vec<u8>> = OnceLock::new();
static GRAY_PROFILE_CACHE: OnceLock<Vec<u8>> = OnceLock::new();

pub fn srgb_profile() -> Vec<u8> {
    SRGB_PROFILE_CACHE.get_or_init(build_srgb_profile).clone()
}

pub fn gray_profile() -> Vec<u8> {
    GRAY_PROFILE_CACHE.get_or_init(build_gray_profile).clone()
}

pub fn add_srgb_obj(doc: &mut PdfDoc) -> u64 {
    doc.add_stream_obj("/N 3 /Alternate /DeviceRGB", &srgb_profile(), true)
}

pub fn add_gray_obj(doc: &mut PdfDoc) -> u64 {
    doc.add_stream_obj("/N 1 /Alternate /DeviceGray", &gray_profile(), true)
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::doc::build_pdf;
    use crate::types::{CoreError, MODE_PDFA4};

    fn be32(p: &[u8], at: usize) -> u32 {
        u32::from_be_bytes([p[at], p[at + 1], p[at + 2], p[at + 3]])
    }

    #[test]
    fn parse_hex_theme_color() {
        let c = parse_hex("#21618C").unwrap();
        assert_eq!(c.r, 33.0 / 255.0);
        assert_eq!(c.g, 97.0 / 255.0);
        assert_eq!(c.b, 140.0 / 255.0);
        let bare = parse_hex("21618C").unwrap();
        assert_eq!(bare, c);
        let short = parse_hex("#abc").unwrap();
        assert_eq!(short.r, 170.0 / 255.0);
        assert_eq!(short.g, 187.0 / 255.0);
        assert_eq!(short.b, 204.0 / 255.0);
        // Lowercase and bare short forms.
        assert_eq!(parse_hex("ABC").unwrap(), short);
        assert_eq!(parse_hex("aBc").unwrap(), short);
        assert_eq!(
            parse_hex("#000000").unwrap(),
            Rgb {
                r: 0.0,
                g: 0.0,
                b: 0.0
            }
        );
        assert_eq!(
            parse_hex("#ffffff").unwrap(),
            Rgb {
                r: 1.0,
                g: 1.0,
                b: 1.0
            }
        );
        assert_eq!(rgb_black(), Rgb::default());
        assert_eq!(
            rgb_white(),
            Rgb {
                r: 1.0,
                g: 1.0,
                b: 1.0
            }
        );
    }

    #[test]
    fn parse_hex_trims_ascii_whitespace() {
        let expected = parse_hex("#21618C").unwrap();
        for s in [
            "  #21618C",
            "#21618C  ",
            "\t#21618C\n",
            "\r\n21618C\r\n",
            "\x0b#21618C\x0c",
            " \t\n\x0b\x0c\r21618C \t\n\x0b\x0c\r",
            "#abc ",
            " #abc\t",
        ] {
            let want = if s.contains("abc") {
                parse_hex("#abc").unwrap()
            } else {
                expected
            };
            assert_eq!(parse_hex(s).unwrap(), want, "input {s:?}");
        }
    }

    #[test]
    fn parse_hex_invalid_returns_parse_err() {
        for s in [
            "",
            " ",
            "   \t\n\x0b\x0c\r  ",
            "#",
            " # ",
            "##abc",
            "#ab",
            "#abcd",
            "#abcde",
            "#abcdefg",
            "12345",
            "1234567",
            "nope",
            "#ggg",
            "#12g",
            "#12345g",
            "#21618 ",
            " # abc",
            "#ab c",
            "ab cde",
            "#21618c\nx",
            "é",
            "ééé",
            "#ééé",
            "#ébc",
            "ébcdef",
            "\u{00a0}#21618C",
            "#21618C\u{00a0}",
        ] {
            match parse_hex(s) {
                Err(CoreError::Parse(_)) => {}
                other => panic!("input {s:?}: expected Err(Parse), got {other:?}"),
            }
        }
    }

    #[test]
    fn must_hex_fallback_black() {
        for s in ["nope", "", "#", "#ggg", "ééé", "12345"] {
            assert_eq!(
                must_hex(s),
                Rgb {
                    r: 0.0,
                    g: 0.0,
                    b: 0.0
                },
                "input {s:?}"
            );
        }
        assert_eq!(must_hex("#21618C"), parse_hex("#21618C").unwrap());
        assert_eq!(must_hex(" #abc "), parse_hex("#abc").unwrap());
    }

    #[test]
    fn srgb_profile_header() {
        let p = srgb_profile();
        assert_eq!(p.len(), 436);
        assert_eq!(be32(&p, 0), 436);
        assert_eq!(p[4], 97); // 'a'
        assert_eq!(p[36], 97); // 'a'
        assert_eq!(&p[36..40], b"acsp");
        assert_eq!(p[12], 109); // 'm'
        assert_eq!(be32(&p, 128), 9);
        assert_eq!(be32(&p, 136), 240);
        assert_eq!(be32(&p, 140), 36);
        assert_eq!(be32(&p, 148), 276);
        assert_eq!(be32(&p, 208), 388);
        assert_eq!(be32(&p, 212), 14);
        assert_eq!(be32(&p, 68), 63189);
        assert_eq!(be32(&p, 72), 65536);
        assert_eq!(be32(&p, 76), 54060);
        // Tag signatures / remaining offsets derivable from Blood table.
        assert_eq!(&p[132..136], b"desc");
        assert_eq!(&p[144..148], b"cprt");
        assert_eq!(be32(&p, 152), 32); // cprt size
        assert_eq!(&p[156..160], b"wtpt");
        assert_eq!(be32(&p, 160), 308);
        assert_eq!(be32(&p, 164), 20);
        assert_eq!(&p[204..208], b"rTRC");
    }

    #[test]
    fn gray_profile_header() {
        let p = gray_profile();
        assert_eq!(p.len(), 284);
        assert_eq!(be32(&p, 0), 284);
        assert_eq!(&p[36..40], b"acsp");
        assert_eq!(p[16], 71); // 'G'
        assert_eq!(p[17], 82); // 'R'
        assert_eq!(be32(&p, 128), 4);
        assert_eq!(be32(&p, 136), 180);
        assert_eq!(be32(&p, 140), 35);
        assert_eq!(p[168], 107); // 'k'
        assert_eq!(&p[168..172], b"kTRC");
        assert_eq!(be32(&p, 172), 268);
        assert_eq!(be32(&p, 176), 14);
    }

    #[test]
    fn profile_cache_mutation_isolation() {
        let mut p = srgb_profile();
        let orig_len = p.len();
        p[0] = 0;
        p[36] = 0;
        p.push(0xff);
        let p2 = srgb_profile();
        assert_eq!(p2.len(), orig_len);
        assert_eq!(be32(&p2, 0), 436);
        assert_eq!(&p2[36..40], b"acsp");

        let mut g = gray_profile();
        g[0] = 0;
        g.push(0xff);
        g.clear();
        let g2 = gray_profile();
        assert_eq!(g2.len(), 284);
        assert_eq!(be32(&g2, 0), 284);
    }

    #[test]
    fn srgb_and_gray_objects() {
        let mut d = PdfDoc::new(2);
        let sid = add_srgb_obj(&mut d);
        assert_eq!(sid, 1);
        assert_eq!(d.objects.len(), 1);
        assert!(d.objects[0].compress);
        assert!(d.objects[0].is_stream);
        assert_eq!(d.objects[0].stream.len(), 436);
        assert!(d.objects[0].dict.contains("/N 3"));
        assert!(d.objects[0].dict.contains("/Alternate /DeviceRGB"));
        let gid = add_gray_obj(&mut d);
        assert_eq!(gid, 2);
        assert_eq!(d.objects.len(), 2);
        assert!(d.objects[1].compress);
        assert_eq!(d.objects[1].stream.len(), 284);
        assert!(d.objects[1].dict.contains("/N 1"));
        assert!(d.objects[1].dict.contains("/Alternate /DeviceGray"));
    }

    #[test]
    fn profile_objects_flate_in_build_pdf() {
        let mut d = PdfDoc::new(MODE_PDFA4);
        let catalog = d.alloc_id();
        d.catalog_id = catalog;
        assert_eq!(add_srgb_obj(&mut d), 2);
        assert_eq!(add_gray_obj(&mut d), 3);
        let pdf = build_pdf(&d).unwrap();
        let s = String::from_utf8_lossy(&pdf);
        assert!(s.contains("/Filter /FlateDecode"), "missing FlateDecode");
        assert!(s.contains("/N 3 /Alternate /DeviceRGB"));
        assert!(s.contains("/N 1 /Alternate /DeviceGray"));
        assert!(s.contains("/Length"));
    }
}
