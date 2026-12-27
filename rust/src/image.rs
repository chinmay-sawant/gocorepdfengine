//! Raster images (Blood `image.blood`).
//!
//! JPEG bytes pass through unchanged with `/DCTDecode`. PNG decoding
//! supports only 8-bit color types 0 (gray), 2 (RGB), and 6 (RGBA with
//! alpha stripped); the result is unfiltered rows with `/FlateDecode`.
//! The doc assembler adds `/Filter /FlateDecode` for those, so
//! `image_dict_inner` omits it. PNG chunk CRCs are skipped unverified,
//! as in Blood. Palette, gray+alpha, 16-bit, and interlaced PNGs fail.
//! Following the V port, a PNG must contain IEND, so every proper
//! prefix of a valid PNG is an error.

use crate::types::{CoreError, PdfDoc, Result};
use crate::write::fmt_num;
use std::io::Read;

#[derive(Debug, Clone, Default)]
pub struct PdfImage {
    pub w: u64,
    pub h: u64,
    pub colorspace: String,
    pub bpc: u64,
    pub filter: String,
    pub data: Vec<u8>,
}

const PNG_MAX_RAW_BYTES: u64 = 512 * 1024 * 1024;

fn parse_err(msg: &str) -> CoreError {
    CoreError::Parse(msg.to_string())
}

fn byte_at(data: &[u8], at: usize) -> Result<u8> {
    data.get(at)
        .copied()
        .ok_or_else(|| parse_err("image: index out of bounds"))
}

fn be16_at(data: &[u8], at: usize) -> Result<u64> {
    let hi = u64::from(byte_at(data, at)?);
    let lo = u64::from(byte_at(data, at.wrapping_add(1))?);
    Ok((hi << 8) | lo)
}

fn be32_at(data: &[u8], at: usize) -> Result<u64> {
    let b0 = u64::from(byte_at(data, at)?);
    let b1 = u64::from(byte_at(data, at.wrapping_add(1))?);
    let b2 = u64::from(byte_at(data, at.wrapping_add(2))?);
    let b3 = u64::from(byte_at(data, at.wrapping_add(3))?);
    Ok((b0 << 24) | (b1 << 16) | (b2 << 8) | b3)
}

fn has_eoi(data: &[u8], from: usize) -> bool {
    let mut j = from;
    while j + 1 < data.len() {
        if data.get(j) == Some(&0xFFu8) && data.get(j + 1) == Some(&0xD9u8) {
            return true;
        }
        j += 1;
    }
    false
}

pub fn image_from_jpeg(data: &[u8]) -> Result<PdfImage> {
    let n = data.len();
    if n < 2 || byte_at(data, 0)? != 0xFF || byte_at(data, 1)? != 0xD8 {
        return Err(parse_err("jpeg: missing SOI marker"));
    }
    let mut width: u64 = 0;
    let mut height: u64 = 0;
    let mut precision: u64 = 0;
    let mut cs = "/DeviceRGB";
    let mut found = false;
    let mut i: usize = 2;
    while i < n {
        if byte_at(data, i)? != 0xFF {
            i += 1;
            continue;
        }
        i += 1;
        if i >= n {
            return Err(parse_err("jpeg: truncated marker"));
        }
        let marker_byte = byte_at(data, i)?;
        if marker_byte == 0 || marker_byte == 0xFF {
            i += 1;
            continue;
        }
        let marker = u64::from(marker_byte);
        if (192..=194).contains(&marker) {
            // SOF: need bytes i+3..=i+8. Subtraction form cannot
            // overflow because i < n.
            if n - i <= 8 {
                return Err(parse_err("jpeg: truncated SOF segment"));
            }
            precision = u64::from(byte_at(data, i + 3)?);
            height = be16_at(data, i + 4)?;
            width = be16_at(data, i + 6)?;
            let comps = u64::from(byte_at(data, i + 8)?);
            if precision == 0 || width == 0 || height == 0 {
                return Err(parse_err("jpeg: invalid SOF fields"));
            }
            if comps == 1 {
                cs = "/DeviceGray";
            } else if comps == 3 {
                cs = "/DeviceRGB";
            } else if comps == 4 {
                cs = "/DeviceCMYK";
            } else {
                return Err(parse_err("jpeg: unsupported component count"));
            }
            if !has_eoi(data, i + 1) {
                return Err(parse_err("jpeg: missing EOI marker"));
            }
            found = true;
            break;
        }
        if marker == 217 {
            return Err(parse_err("jpeg: EOI before SOF"));
        }
        if marker == 218 {
            return Err(parse_err("jpeg: SOS before SOF"));
        }
        if marker == 1 || (208..=215).contains(&marker) {
            i += 1;
            continue;
        }
        if n - i <= 2 {
            return Err(parse_err("jpeg: truncated segment length"));
        }
        let seglen = be16_at(data, i + 1)?;
        if seglen < 2 {
            return Err(parse_err("jpeg: invalid segment length"));
        }
        let seglen_usize =
            usize::try_from(seglen).map_err(|_| parse_err("jpeg: segment length overflow"))?;
        i = i
            .checked_add(1)
            .and_then(|v| v.checked_add(seglen_usize))
            .ok_or_else(|| parse_err("jpeg: segment length overflow"))?;
    }
    if !found {
        return Err(parse_err("jpeg: SOF marker not found"));
    }
    Ok(PdfImage {
        w: width,
        h: height,
        colorspace: cs.to_string(),
        bpc: precision,
        filter: "/DCTDecode".to_string(),
        data: data.to_vec(),
    })
}

fn chunk_is(data: &[u8], at: usize, typ: &[u8; 4]) -> bool {
    let Some(chunk) = data.get(at..at.wrapping_add(4)) else {
        return false;
    };
    chunk == typ.as_slice()
}

fn paeth(a: u8, b: u8, c: u8) -> u8 {
    let p = i32::from(a) + i32::from(b) - i32::from(c);
    let pa = (p - i32::from(a)).abs();
    let pb = (p - i32::from(b)).abs();
    let pc = (p - i32::from(c)).abs();
    if pa <= pb && pa <= pc {
        a
    } else if pb <= pc {
        b
    } else {
        c
    }
}

pub fn image_from_png(data: &[u8]) -> Result<PdfImage> {
    let n = data.len();
    const SIG: [u8; 8] = [137, 80, 78, 71, 13, 10, 26, 10];
    if n < 8 || data.get(..8) != Some(SIG.as_slice()) {
        return Err(parse_err("png: bad signature"));
    }
    let mut w: u64 = 0;
    let mut h: u64 = 0;
    let mut colortype: u64 = 0;
    let mut cs = "/DeviceRGB";
    let mut seen_ihdr = false;
    let mut seen_idat = false;
    let mut seen_iend = false;
    let mut idat: Vec<u8> = Vec::new();
    let mut pos: usize = 8;
    while pos < n && !seen_iend {
        // Chunk header needs 4 length + 4 type bytes. pos < n, so
        // the subtraction cannot overflow.
        if n - pos < 8 {
            return Err(parse_err("png: truncated chunk header"));
        }
        let clen = be32_at(data, pos)?;
        let remaining = n - pos;
        // A chunk is 4 len + 4 type + clen data + 4 CRC. Subtraction
        // form: never add clen to pos before this check.
        if remaining < 12 || clen > u64::try_from(remaining - 12).unwrap_or(u64::MAX) {
            return Err(parse_err("png: chunk length exceeds input"));
        }
        let clen_usize =
            usize::try_from(clen).map_err(|_| parse_err("png: chunk length overflow"))?;
        // Now in bounds: type at pos+4, data at pos+8..pos+8+clen,
        // CRC at pos+8+clen..pos+12+clen.
        if chunk_is(data, pos + 4, b"IHDR") {
            if clen != 13 {
                return Err(parse_err("png: bad IHDR length"));
            }
            w = be32_at(data, pos + 8)?;
            h = be32_at(data, pos + 12)?;
            let bitdepth = u64::from(byte_at(data, pos + 16)?);
            colortype = u64::from(byte_at(data, pos + 17)?);
            let compression = u64::from(byte_at(data, pos + 18)?);
            let filter_method = u64::from(byte_at(data, pos + 19)?);
            let interlace = u64::from(byte_at(data, pos + 20)?);
            if w == 0 || h == 0 || w > 16_777_216 || h > 16_777_216 {
                return Err(parse_err("png: invalid dimensions"));
            }
            if bitdepth != 8 || compression != 0 || filter_method != 0 || interlace != 0 {
                return Err(parse_err("png: unsupported IHDR"));
            }
            if colortype == 0 {
                cs = "/DeviceGray";
            } else if colortype == 2 || colortype == 6 {
                cs = "/DeviceRGB";
            } else {
                return Err(parse_err("png: unsupported color type"));
            }
            seen_ihdr = true;
        } else if chunk_is(data, pos + 4, b"IDAT") {
            if !seen_ihdr {
                return Err(parse_err("png: IDAT before IHDR"));
            }
            seen_idat = true;
            let start = pos
                .checked_add(8)
                .ok_or_else(|| parse_err("png: chunk offset overflow"))?;
            let end = start
                .checked_add(clen_usize)
                .ok_or_else(|| parse_err("png: chunk offset overflow"))?;
            let payload = data
                .get(start..end)
                .ok_or_else(|| parse_err("png: chunk data out of bounds"))?;
            idat.extend_from_slice(payload);
        } else if chunk_is(data, pos + 4, b"IEND") {
            seen_iend = true;
        }
        // CRC bytes are skipped without verification (Blood
        // limitation); their presence was bounds-checked above.
        pos = pos
            .checked_add(12)
            .and_then(|v| v.checked_add(clen_usize))
            .ok_or_else(|| parse_err("png: chunk offset overflow"))?;
    }
    if !seen_ihdr || !seen_idat || !seen_iend {
        return Err(parse_err("png: missing IHDR/IDAT/IEND"));
    }
    let bpp: u64 = if colortype == 0 {
        1
    } else if colortype == 2 {
        3
    } else {
        4
    };
    let stride = w
        .checked_mul(bpp)
        .ok_or_else(|| parse_err("png: size overflow"))?;
    let row_bytes = stride
        .checked_add(1)
        .ok_or_else(|| parse_err("png: size overflow"))?;
    let expected64 = h
        .checked_mul(row_bytes)
        .ok_or_else(|| parse_err("png: size overflow"))?;
    // Cap BEFORE decoding: a tiny crafted PNG cannot force a huge
    // allocation, and the capped .take() below bounds inflate output.
    if expected64 > PNG_MAX_RAW_BYTES {
        return Err(parse_err("png: decompressed size exceeds 512MiB cap"));
    }
    let expected = usize::try_from(expected64).map_err(|_| parse_err("png: size overflow"))?;
    let stride_usize = usize::try_from(stride).map_err(|_| parse_err("png: size overflow"))?;
    let row_bytes_usize =
        usize::try_from(row_bytes).map_err(|_| parse_err("png: size overflow"))?;
    let bpp_usize = usize::try_from(bpp).map_err(|_| parse_err("png: size overflow"))?;
    let w_usize = usize::try_from(w).map_err(|_| parse_err("png: size overflow"))?;
    let h_usize = usize::try_from(h).map_err(|_| parse_err("png: size overflow"))?;
    let out_row: usize = if colortype == 6 {
        w_usize
            .checked_mul(3)
            .ok_or_else(|| parse_err("png: size overflow"))?
    } else {
        stride_usize
    };
    let out_len = h_usize
        .checked_mul(out_row)
        .ok_or_else(|| parse_err("png: size overflow"))?;

    let limit = u64::try_from(expected)
        .map_err(|_| parse_err("png: size overflow"))?
        .checked_add(1)
        .ok_or_else(|| parse_err("png: size overflow"))?;
    let decoder = flate2::read::ZlibDecoder::new(idat.as_slice());
    let mut raw: Vec<u8> = Vec::new();
    decoder
        .take(limit)
        .read_to_end(&mut raw)
        .map_err(|_| parse_err("png: zlib decompress failed"))?;
    if raw.len() != expected {
        return Err(parse_err("png: decompressed length mismatch"));
    }

    // Length validation is done (raw.len() == expected, row and prev
    // have length stride, out has length h*out_row), so direct
    // indexing below stays in bounds: base+1+idx < raw.len() and
    // idx-bpp < stride for every idx < stride.
    let mut out = vec![0u8; out_len];
    let mut prev = vec![0u8; stride_usize];
    let mut row = vec![0u8; stride_usize];
    for y in 0..h_usize {
        let base = y
            .checked_mul(row_bytes_usize)
            .ok_or_else(|| parse_err("png: size overflow"))?;
        let ftype = raw[base];
        if ftype > 4 {
            return Err(parse_err("png: invalid filter type"));
        }
        for idx in 0..stride_usize {
            let filt = raw[base + 1 + idx];
            let left = if idx >= bpp_usize {
                row[idx - bpp_usize]
            } else {
                0
            };
            let up = if y > 0 { prev[idx] } else { 0 };
            let up_left = if idx >= bpp_usize && y > 0 {
                prev[idx - bpp_usize]
            } else {
                0
            };
            let pred = match ftype {
                0 => 0,
                1 => left,
                2 => up,
                3 => ((u16::from(left) + u16::from(up)) / 2) as u8,
                _ => paeth(left, up, up_left),
            };
            row[idx] = filt.wrapping_add(pred);
        }
        let out_base = y
            .checked_mul(out_row)
            .ok_or_else(|| parse_err("png: size overflow"))?;
        if colortype == 6 {
            for px in 0..w_usize {
                let src = px * 4;
                let dst = out_base + px * 3;
                out[dst] = row[src];
                out[dst + 1] = row[src + 1];
                out[dst + 2] = row[src + 2];
            }
        } else {
            out[out_base..out_base + stride_usize].copy_from_slice(&row);
        }
        prev.copy_from_slice(&row);
    }
    Ok(PdfImage {
        w,
        h,
        colorspace: cs.to_string(),
        bpc: 8,
        filter: "/FlateDecode".to_string(),
        data: out,
    })
}

pub fn image_dict_inner(img: &PdfImage, colorspace: &str) -> String {
    let cs = if colorspace.is_empty() {
        img.colorspace.as_str()
    } else {
        colorspace
    };
    let mut dict = format!(
        "/Type /XObject /Subtype /Image /Width {} /Height {} /ColorSpace {} /BitsPerComponent {}",
        img.w, img.h, cs, img.bpc
    );
    if img.filter != "/FlateDecode" {
        dict.push_str(&format!(" /Filter {}", img.filter));
    }
    dict
}

pub fn add_image_obj(doc: &mut PdfDoc, img: &PdfImage, colorspace: &str) -> u64 {
    let dict = image_dict_inner(img, colorspace);
    let compress = img.filter == "/FlateDecode";
    // add_stream_obj copies the bytes once; pass the slice, no clone here.
    doc.add_stream_obj(&dict, &img.data, compress)
}

pub fn image_name(n: u64) -> String {
    format!("Im{n}")
}

pub fn draw_image_ops(content: &[u8], name: &str, x: f64, y: f64, w: f64, h: f64) -> Vec<u8> {
    let mut out = content.to_vec();
    out.extend_from_slice(b"q\n");
    out.extend_from_slice(
        format!(
            "{} 0 0 {} {} {} cm\n",
            fmt_num(w),
            fmt_num(h),
            fmt_num(x),
            fmt_num(y)
        )
        .as_bytes(),
    );
    out.extend_from_slice(format!("/{name} Do\n").as_bytes());
    out.extend_from_slice(b"Q\n");
    out
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::types::MODE_PDF20;
    use flate2::{write::ZlibEncoder, Compression};

    fn jpeg_sof0() -> Vec<u8> {
        vec![
            255, 216, 255, 192, 0, 17, 8, 0, 16, 0, 32, 3, 1, 17, 0, 2, 17, 1, 3, 17, 1, 255, 217,
        ]
    }

    fn jpeg_with_app0(sof_marker: u8, comps: u8) -> Vec<u8> {
        let mut v = vec![255, 216];
        // APP0 segment: marker, length 16 (includes the 2 length bytes).
        v.extend_from_slice(&[255, 224, 0, 16]);
        v.extend_from_slice(b"JFIF\0");
        v.extend_from_slice(&[1, 1, 0, 0, 1, 0, 1, 0, 0]);
        // SOF segment.
        let seglen: u16 = 8 + 3 * u16::from(comps);
        v.extend_from_slice(&[255, sof_marker]);
        v.extend_from_slice(&seglen.to_be_bytes());
        v.extend_from_slice(&[8, 0, 5, 0, 7, comps]);
        for c in 1..=comps {
            v.extend_from_slice(&[c, 17, 0]);
        }
        v.extend_from_slice(&[255, 217]);
        v
    }

    fn zlib_compress(raw: &[u8]) -> Vec<u8> {
        use std::io::Write;
        let mut enc = ZlibEncoder::new(Vec::new(), Compression::fast());
        enc.write_all(raw).unwrap();
        enc.finish().unwrap()
    }

    fn push_chunk(out: &mut Vec<u8>, typ: &[u8; 4], payload: &[u8]) {
        out.extend_from_slice(&(payload.len() as u32).to_be_bytes());
        out.extend_from_slice(typ);
        out.extend_from_slice(payload);
        out.extend_from_slice(&[0, 0, 0, 0]);
    }

    fn ihdr(w: u32, h: u32, bitdepth: u8, colortype: u8, comp: u8, filt: u8, inter: u8) -> Vec<u8> {
        let mut v = Vec::with_capacity(13);
        v.extend_from_slice(&w.to_be_bytes());
        v.extend_from_slice(&h.to_be_bytes());
        v.extend_from_slice(&[bitdepth, colortype, comp, filt, inter]);
        v
    }

    fn png_from_chunks(chunks: &[([u8; 4], Vec<u8>)]) -> Vec<u8> {
        let mut v = vec![137, 80, 78, 71, 13, 10, 26, 10];
        for (typ, payload) in chunks {
            push_chunk(&mut v, typ, payload);
        }
        v
    }

    fn make_png(w: u32, h: u32, colortype: u8, raw: &[u8]) -> Vec<u8> {
        png_from_chunks(&[
            (*b"IHDR", ihdr(w, h, 8, colortype, 0, 0, 0)),
            (*b"IDAT", zlib_compress(raw)),
            (*b"IEND", Vec::new()),
        ])
    }

    fn assert_parse<T: std::fmt::Debug>(r: Result<T>) {
        assert!(
            matches!(r, Err(CoreError::Parse(_))),
            "expected Parse error, got {r:?}"
        );
    }

    #[test]
    fn jpeg_sof0_dims() {
        let data = jpeg_sof0();
        let img = image_from_jpeg(&data).unwrap();
        assert_eq!(img.w, 32);
        assert_eq!(img.h, 16);
        assert_eq!(img.bpc, 8);
        assert_eq!(img.colorspace, "/DeviceRGB");
        assert_eq!(img.filter, "/DCTDecode");
        assert_eq!(img.data, data);
    }

    #[test]
    fn jpeg_sof2_gray_and_sof1_cmyk() {
        let gray: Vec<u8> = vec![
            255, 216, 255, 194, 0, 11, 8, 0, 5, 0, 7, 1, 1, 17, 0, 255, 217,
        ];
        let img = image_from_jpeg(&gray).unwrap();
        assert_eq!((img.w, img.h), (7, 5));
        assert_eq!(img.colorspace, "/DeviceGray");

        // SOF1 with 4 components, preceded by an APP0 segment.
        let cmyk = jpeg_with_app0(193, 4);
        let img = image_from_jpeg(&cmyk).unwrap();
        assert_eq!((img.w, img.h), (7, 5));
        assert_eq!(img.colorspace, "/DeviceCMYK");
        assert_eq!(img.data, cmyk);

        // SOF0 with 1 component through the APP0 path.
        let img = image_from_jpeg(&jpeg_with_app0(192, 1)).unwrap();
        assert_eq!(img.colorspace, "/DeviceGray");
    }

    #[test]
    fn jpeg_padding_and_rst_markers_before_sof() {
        // 0xFF stuffing, TEM (0x01), and RST0 (0xD0) are skipped.
        let mut v = vec![255, 216, 255, 255, 255, 1, 255, 208];
        v.extend_from_slice(&jpeg_sof0()[2..]);
        let img = image_from_jpeg(&v).unwrap();
        assert_eq!((img.w, img.h), (32, 16));
    }

    #[test]
    fn jpeg_every_truncation_prefix_errors() {
        for valid in [jpeg_sof0(), jpeg_with_app0(192, 3)] {
            assert!(image_from_jpeg(&valid).is_ok());
            for cut in 0..valid.len() {
                let r = image_from_jpeg(&valid[..cut]);
                assert!(
                    matches!(r, Err(CoreError::Parse(_))),
                    "cut {cut} of {valid:?}"
                );
            }
        }
    }

    #[test]
    fn jpeg_mutated_and_unsupported_inputs_error() {
        // Bad SOI.
        for bad in [
            vec![],
            vec![0],
            vec![0, 0],
            vec![255, 217],
            vec![254, 216, 255, 217],
        ] {
            assert_parse(image_from_jpeg(&bad));
        }
        // EOI or SOS before any SOF.
        assert_parse(image_from_jpeg(&[255, 216, 255, 217]));
        assert_parse(image_from_jpeg(&[
            255, 216, 255, 218, 0, 8, 1, 1, 0, 0, 63, 0,
        ]));
        // Segment length below 2.
        assert_parse(image_from_jpeg(&[255, 216, 255, 224, 0, 1, 9, 9]));
        assert_parse(image_from_jpeg(&[255, 216, 255, 224, 0, 0, 9, 9]));
        // SOF with EOI removed.
        let mut no_eoi = jpeg_sof0();
        no_eoi.truncate(no_eoi.len() - 2);
        assert_parse(image_from_jpeg(&no_eoi));
        // Zero precision / height / width in SOF0 (bytes 6, 8, 10).
        for pos in [6usize, 8, 10] {
            let mut bad = jpeg_sof0();
            bad[pos] = 0;
            assert_parse(image_from_jpeg(&bad));
        }
        // Unsupported component counts 0, 2, 5.
        for comps in [0u8, 2, 5] {
            assert_parse(image_from_jpeg(&jpeg_with_app0(192, comps)));
        }
        // Mutated APP0 length that skips past the SOF segment.
        let mut bad = jpeg_with_app0(192, 3);
        bad[5] = 200;
        assert_parse(image_from_jpeg(&bad));
    }

    #[test]
    fn png_rgb_filter0_dims_and_pixels() {
        let raw: [u8; 14] = [0, 255, 0, 0, 0, 255, 0, 0, 0, 0, 255, 255, 255, 255];
        let png = make_png(2, 2, 2, &raw);
        let img = image_from_png(&png).unwrap();
        assert_eq!((img.w, img.h, img.bpc), (2, 2, 8));
        assert_eq!(img.colorspace, "/DeviceRGB");
        assert_eq!(img.filter, "/FlateDecode");
        assert_eq!(
            img.data,
            vec![255, 0, 0, 0, 255, 0, 0, 0, 255, 255, 255, 255]
        );
    }

    #[test]
    fn png_unfilter_each_type() {
        // Filter 0 (None) is covered above; cover 1..=4 here plus
        // the combined Blood vector.
        // Sub (1): left predictor.
        let img = image_from_png(&make_png(2, 1, 2, &[1, 10, 20, 30, 30, 30, 30])).unwrap();
        assert_eq!(img.data, vec![10, 20, 30, 40, 50, 60]);
        // Up (2): predictor is the row above.
        let img = image_from_png(&make_png(
            2,
            2,
            2,
            &[0, 10, 20, 30, 40, 50, 60, 2, 1, 2, 3, 4, 5, 6],
        ))
        .unwrap();
        assert_eq!(
            img.data,
            vec![10, 20, 30, 40, 50, 60, 11, 22, 33, 44, 55, 66]
        );
        // Avg (3): predictor is floor((left + up) / 2).
        let img = image_from_png(&make_png(
            2,
            2,
            2,
            &[0, 10, 20, 30, 40, 50, 60, 3, 15, 20, 25, 20, 20, 20],
        ))
        .unwrap();
        assert_eq!(
            img.data,
            vec![10, 20, 30, 40, 50, 60, 20, 30, 40, 50, 60, 70]
        );
        // Paeth (4).
        let img = image_from_png(&make_png(1, 2, 2, &[0, 10, 20, 30, 4, 5, 5, 5])).unwrap();
        assert_eq!(img.data, vec![10, 20, 30, 15, 25, 35]);
        // Blood combined vector: Sub, Up, Avg, Paeth rows in one image.
        let raw: [u8; 28] = [
            1, 10, 20, 30, 30, 30, 30, 2, 1, 2, 3, 4, 5, 6, 3, 15, 19, 24, 18, 18, 17, 4, 5, 5, 5,
            5, 5, 5,
        ];
        let img = image_from_png(&make_png(2, 4, 2, &raw)).unwrap();
        assert_eq!(
            img.data,
            vec![
                10, 20, 30, 40, 50, 60, 11, 22, 33, 44, 55, 66, 20, 30, 40, 50, 60, 70, 25, 35, 45,
                55, 65, 75
            ]
        );
        // Invalid filter types 5 and 255.
        assert_parse(image_from_png(&make_png(1, 1, 2, &[5, 1, 2, 3])));
        assert_parse(image_from_png(&make_png(1, 1, 2, &[255, 1, 2, 3])));
    }

    #[test]
    fn png_rgba_strips_alpha_and_gray() {
        let img = image_from_png(&make_png(2, 1, 6, &[0, 9, 8, 7, 255, 6, 5, 4, 128])).unwrap();
        assert_eq!(img.colorspace, "/DeviceRGB");
        assert_eq!(img.data, vec![9, 8, 7, 6, 5, 4]);

        // RGBA rows under a nonzero filter still strip alpha after
        // unfiltering (Sub with bpp 4).
        let img = image_from_png(&make_png(2, 1, 6, &[1, 9, 8, 7, 255, 1, 1, 1, 0])).unwrap();
        assert_eq!(img.data, vec![9, 8, 7, 10, 9, 8]);

        let img = image_from_png(&make_png(2, 1, 0, &[0, 100, 200])).unwrap();
        assert_eq!(img.colorspace, "/DeviceGray");
        assert_eq!(img.data, vec![100, 200]);
    }

    #[test]
    fn png_multi_idat_and_ancillary_chunks() {
        let raw: [u8; 14] = [0, 255, 0, 0, 0, 255, 0, 0, 0, 0, 255, 255, 255, 255];
        let comp = zlib_compress(&raw);
        let mid1 = 1usize.min(comp.len());
        let mid2 = comp.len().saturating_sub(1).max(mid1);
        let png = png_from_chunks(&[
            (*b"IHDR", ihdr(2, 2, 8, 2, 0, 0, 0)),
            (*b"tEXt", b"Comment\0ancillary".to_vec()),
            (*b"IDAT", comp[..mid1].to_vec()),
            (*b"IDAT", Vec::new()),
            (*b"IDAT", comp[mid1..mid2].to_vec()),
            (*b"gAMA", vec![0, 0, 0, 1]),
            (*b"IDAT", comp[mid2..].to_vec()),
            (*b"IEND", Vec::new()),
        ]);
        let img = image_from_png(&png).unwrap();
        assert_eq!(
            img.data,
            vec![255, 0, 0, 0, 255, 0, 0, 0, 255, 255, 255, 255]
        );
    }

    #[test]
    fn png_crc_bytes_are_ignored() {
        let mut png = make_png(1, 1, 2, &[0, 7, 8, 9]);
        // Scribble over every CRC field: bytes 29..33 (IHDR),
        // then the IDAT CRC, then the IEND CRC at the end.
        for b in png.iter_mut().skip(29).take(4) {
            *b = 0xAB;
        }
        let n = png.len();
        for b in png.iter_mut().skip(n - 4) {
            *b = 0xCD;
        }
        let img = image_from_png(&png).unwrap();
        assert_eq!(img.data, vec![7, 8, 9]);
    }

    #[test]
    fn png_every_truncation_prefix_errors() {
        let png = make_png(
            2,
            2,
            2,
            &[0, 255, 0, 0, 0, 255, 0, 0, 0, 0, 255, 255, 255, 255],
        );
        assert!(image_from_png(&png).is_ok());
        for cut in 0..png.len() {
            let r = image_from_png(&png[..cut]);
            assert!(matches!(r, Err(CoreError::Parse(_))), "cut {cut}");
        }
        // EOF right after IDAT (complete IDAT, no IEND) also errors.
        let no_iend = png_from_chunks(&[
            (*b"IHDR", ihdr(1, 1, 8, 2, 0, 0, 0)),
            (*b"IDAT", zlib_compress(&[0, 1, 2, 3])),
        ]);
        assert_parse(image_from_png(&no_iend));
    }

    #[test]
    fn png_mutated_headers_lengths_and_streams_error() {
        // Bad signature: mutate each signature byte in turn.
        let good = make_png(1, 1, 2, &[0, 1, 2, 3]);
        for k in 0..8 {
            let mut bad = good.clone();
            bad[k] ^= 0xFF;
            assert_parse(image_from_png(&bad));
        }
        assert_parse(image_from_png(&[]));
        assert_parse(image_from_png(&[1, 2, 3]));

        // IHDR length other than 13 (payload shortened and lengthened).
        let short_ihdr = png_from_chunks(&[
            (*b"IHDR", ihdr(1, 1, 8, 2, 0, 0, 0)[..12].to_vec()),
            (*b"IDAT", zlib_compress(&[0, 1, 2, 3])),
            (*b"IEND", Vec::new()),
        ]);
        assert_parse(image_from_png(&short_ihdr));

        // Chunk length claiming more than the input holds.
        let mut huge_len = vec![137, 80, 78, 71, 13, 10, 26, 10];
        huge_len.extend_from_slice(&u32::MAX.to_be_bytes());
        huge_len.extend_from_slice(b"IHDR");
        huge_len.extend_from_slice(&[0u8; 16]);
        assert_parse(image_from_png(&huge_len));

        // IHDR length field bumped from 13 to 14 in a valid file.
        let mut bumped = good.clone();
        bumped[11] = 14;
        assert_parse(image_from_png(&bumped));

        // IDAT before IHDR, and missing IDAT entirely.
        let idat_first = png_from_chunks(&[
            (*b"IDAT", zlib_compress(&[0, 1, 2, 3])),
            (*b"IHDR", ihdr(1, 1, 8, 2, 0, 0, 0)),
            (*b"IEND", Vec::new()),
        ]);
        assert_parse(image_from_png(&idat_first));
        let no_idat = png_from_chunks(&[
            (*b"IHDR", ihdr(1, 1, 8, 2, 0, 0, 0)),
            (*b"IEND", Vec::new()),
        ]);
        assert_parse(image_from_png(&no_idat));

        // IDAT payload that is not a zlib stream.
        let not_zlib = png_from_chunks(&[
            (*b"IHDR", ihdr(1, 1, 8, 2, 0, 0, 0)),
            (*b"IDAT", b"not a zlib stream at all".to_vec()),
            (*b"IEND", Vec::new()),
        ]);
        assert_parse(image_from_png(&not_zlib));

        // Truncated zlib stream (chunk framing still valid).
        let mut comp = zlib_compress(&[0, 1, 2, 3]);
        comp.truncate(comp.len() - 2);
        let truncated_zlib = png_from_chunks(&[
            (*b"IHDR", ihdr(1, 1, 8, 2, 0, 0, 0)),
            (*b"IDAT", comp),
            (*b"IEND", Vec::new()),
        ]);
        assert_parse(image_from_png(&truncated_zlib));

        // Decompressed data too short and too long for the IHDR size.
        assert_parse(image_from_png(&make_png(2, 2, 2, &[0, 1, 2, 3])));
        assert_parse(image_from_png(&make_png(
            2,
            2,
            2,
            &[0, 255, 0, 0, 0, 255, 0, 0, 0, 0, 255, 255, 255, 255, 99],
        )));
    }

    #[test]
    fn png_unsupported_variants_error() {
        let raw: [u8; 4] = [0, 1, 2, 3];
        // Color types other than 0, 2, 6 (palette is 3).
        for ct in [1u8, 3, 4, 5, 7, 255] {
            assert_parse(image_from_png(&make_png(1, 1, ct, &raw)));
        }
        // Bit depths other than 8.
        for bd in [1u8, 2, 4, 16] {
            let p = png_from_chunks(&[
                (*b"IHDR", ihdr(1, 1, bd, 2, 0, 0, 0)),
                (*b"IDAT", zlib_compress(&raw)),
                (*b"IEND", Vec::new()),
            ]);
            assert_parse(image_from_png(&p));
        }
        // Interlace, compression, and filter method must be 0.
        for (comp_m, filt_m, inter) in [(1u8, 0u8, 0u8), (0, 1, 0), (0, 0, 1), (0, 0, 2)] {
            let p = png_from_chunks(&[
                (*b"IHDR", ihdr(1, 1, 8, 2, comp_m, filt_m, inter)),
                (*b"IDAT", zlib_compress(&raw)),
                (*b"IEND", Vec::new()),
            ]);
            assert_parse(image_from_png(&p));
        }
        // Zero or oversized dimensions.
        for (w, h) in [(0u32, 1u32), (1, 0), (16_777_217, 1), (1, 16_777_217)] {
            assert_parse(image_from_png(&make_png(w, h, 2, &raw)));
        }
        // Dimensions inside the per-axis bound but over the 512MiB
        // decompressed cap: rejected before any large allocation.
        let huge = png_from_chunks(&[
            (*b"IHDR", ihdr(16_777_216, 16_777_216, 8, 2, 0, 0, 0)),
            (*b"IDAT", zlib_compress(&raw)),
            (*b"IEND", Vec::new()),
        ]);
        assert_parse(image_from_png(&huge));
        let over_cap = png_from_chunks(&[
            (*b"IHDR", ihdr(100_000, 100_000, 8, 6, 0, 0, 0)),
            (*b"IDAT", zlib_compress(&raw)),
            (*b"IEND", Vec::new()),
        ]);
        assert_parse(image_from_png(&over_cap));
    }

    #[test]
    fn image_dict_inner_exact_strings() {
        let jpg = image_from_jpeg(&jpeg_sof0()).unwrap();
        assert_eq!(
            image_dict_inner(&jpg, "/DeviceRGB"),
            "/Type /XObject /Subtype /Image /Width 32 /Height 16 /ColorSpace /DeviceRGB /BitsPerComponent 8 /Filter /DCTDecode"
        );
        // Empty colorspace falls back to the image's own.
        assert_eq!(
            image_dict_inner(&jpg, ""),
            "/Type /XObject /Subtype /Image /Width 32 /Height 16 /ColorSpace /DeviceRGB /BitsPerComponent 8 /Filter /DCTDecode"
        );

        let png_img = image_from_png(&make_png(1, 1, 2, &[0, 255, 0, 0])).unwrap();
        // FlateDecode images omit /Filter; the assembler adds it.
        assert_eq!(
            image_dict_inner(&png_img, "/DeviceRGB"),
            "/Type /XObject /Subtype /Image /Width 1 /Height 1 /ColorSpace /DeviceRGB /BitsPerComponent 8"
        );

        let gray = image_from_png(&make_png(2, 1, 0, &[0, 100, 200])).unwrap();
        assert_eq!(
            image_dict_inner(&gray, ""),
            "/Type /XObject /Subtype /Image /Width 2 /Height 1 /ColorSpace /DeviceGray /BitsPerComponent 8"
        );
        // Caller-supplied colorspace wins when non-empty.
        assert_eq!(
            image_dict_inner(&gray, "/DeviceRGB"),
            "/Type /XObject /Subtype /Image /Width 2 /Height 1 /ColorSpace /DeviceRGB /BitsPerComponent 8"
        );
    }

    #[test]
    fn add_image_obj_name_and_draw_ops() {
        let mut doc = PdfDoc::new(MODE_PDF20);
        let png_img = image_from_png(&make_png(1, 1, 2, &[0, 255, 0, 0])).unwrap();
        let id = add_image_obj(&mut doc, &png_img, "/DeviceRGB");
        assert_eq!(id, 1);
        assert_eq!(doc.objects.len(), 1);
        assert!(doc.objects[0].is_stream);
        assert!(doc.objects[0].compress);
        assert_eq!(doc.objects[0].stream, png_img.data);
        assert_eq!(
            doc.objects[0].dict,
            "/Type /XObject /Subtype /Image /Width 1 /Height 1 /ColorSpace /DeviceRGB /BitsPerComponent 8"
        );

        let jpg_bytes = jpeg_sof0();
        let jpg = image_from_jpeg(&jpg_bytes).unwrap();
        let id2 = add_image_obj(&mut doc, &jpg, "/DeviceRGB");
        assert_eq!(id2, 2);
        assert!(!doc.objects[1].compress);
        assert_eq!(doc.objects[1].stream, jpg_bytes);

        assert_eq!(image_name(3), "Im3");
        assert_eq!(image_name(0), "Im0");
        assert_eq!(image_name(12), "Im12");

        let ops = draw_image_ops(b"BT\n", "Im1", 10.0, 20.0, 100.0, 50.0);
        assert_eq!(ops, b"BT\nq\n100 0 0 50 10 20 cm\n/Im1 Do\nQ\n".to_vec());
        let ops = draw_image_ops(b"", "Im2", 10.5, 20.25, 595.28, 841.89);
        assert_eq!(
            ops,
            b"q\n595.28 0 0 841.89 10.5 20.25 cm\n/Im2 Do\nQ\n".to_vec()
        );
    }

    struct Rng(u64);

    impl Rng {
        fn next(&mut self) -> u64 {
            // xorshift64*
            let mut x = self.0;
            x ^= x >> 12;
            x ^= x << 25;
            x ^= x >> 27;
            self.0 = x;
            x.wrapping_mul(0x2545_F491_4F6C_DD1D)
        }

        fn below(&mut self, n: usize) -> usize {
            if n == 0 {
                0
            } else {
                (self.next() % n as u64) as usize
            }
        }
    }

    #[test]
    fn fuzz_mutated_inputs_never_panic() {
        let png = make_png(
            3,
            2,
            6,
            &[
                0, 9, 8, 7, 255, 6, 5, 4, 128, 1, 2, 3, 4, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13,
                14,
            ],
        );
        let jpg = jpeg_with_app0(192, 3);
        let mut rng = Rng(0x9E37_79B9_7F4A_7C15);
        for _case in 0..600 {
            let mut buf = if rng.below(2) == 0 {
                png.clone()
            } else {
                jpg.clone()
            };
            match rng.below(3) {
                0 => {
                    // Pure random bytes.
                    let len = rng.below(80);
                    buf = (0..len).map(|_| rng.next() as u8).collect();
                }
                1 => {
                    // Random truncation of a valid file.
                    let cut = rng.below(buf.len() + 1);
                    buf.truncate(cut);
                }
                _ => {
                    // Random byte flips inside a valid file.
                    let flips = 1 + rng.below(4);
                    for _ in 0..flips {
                        if !buf.is_empty() {
                            let p = rng.below(buf.len());
                            buf[p] = rng.next() as u8;
                        }
                    }
                }
            }
            // A panic in either parser fails this test. Errors, when
            // they happen, must be Parse errors.
            if let Err(e) = image_from_png(&buf) {
                assert!(matches!(e, CoreError::Parse(_)), "png error: {e}");
            }
            if let Err(e) = image_from_jpeg(&buf) {
                assert!(matches!(e, CoreError::Parse(_)), "jpeg error: {e}");
            }
        }
    }
}
