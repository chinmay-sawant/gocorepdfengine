module main

// rgb_black returns black (0, 0, 0).
pub fn rgb_black() RGB {
	return RGB{}
}

// rgb_white returns white (1, 1, 1).
pub fn rgb_white() RGB {
	return RGB{ r: 1, g: 1, b: 1 }
}

fn color_hex_digit(b u8, at int) !u64 {
	v := u64(b)
	if v >= 48 && v <= 57 {
		return v - 48
	} else if v >= 65 && v <= 70 {
		return v - 55
	} else if v >= 97 && v <= 102 {
		return v - 87
	}
	return error('invalid hex digit at ${at}')
}

// color_is_trim_byte reports whether b is in trim_space's byte set
// (' ' and '\t'..'\r', i.e. 9..13) — see builtin string trim_space.
fn color_is_trim_byte(b u8) bool {
	return b == 32 || (b >= 9 && b <= 13)
}

// parse_hex parses an optional '#', then 3 or 6 hex digits, after trimming whitespace.
// Trimming is done by index and digits read via s[i] (a u8) instead of
// trim_space() + .bytes(), which allocated a string and an array copy per
// call. Render palette helpers call must_hex many times per build_table
// (per trade row for buy/sell/alt-row), so this is a hot path. Error
// positions stay relative to the trimmed string, as before. Digit
// indices are in bounds by construction (n is 3 or 6 within [lo, hi)).
pub fn parse_hex(s string) !RGB {
	mut lo := 0
	mut hi := s.len
	for lo < hi && color_is_trim_byte(s[lo]) {
		lo++
	}
	for hi > lo && color_is_trim_byte(s[hi - 1]) {
		hi--
	}
	mut start := lo
	if start < hi && s[start] == `#` {
		start++
	}
	n := hi - start
	if n == 3 {
		r := color_hex_digit(s[start], start - lo)!
		g := color_hex_digit(s[start + 1], start + 1 - lo)!
		b := color_hex_digit(s[start + 2], start + 2 - lo)!
		rr := r * 16 + r
		gg := g * 16 + g
		bb := b * 16 + b
		return RGB{
			r: f64(rr) / 255.0
			g: f64(gg) / 255.0
			b: f64(bb) / 255.0
		}
	} else if n == 6 {
		r1 := color_hex_digit(s[start], start - lo)!
		r2 := color_hex_digit(s[start + 1], start + 1 - lo)!
		g1 := color_hex_digit(s[start + 2], start + 2 - lo)!
		g2 := color_hex_digit(s[start + 3], start + 3 - lo)!
		b1 := color_hex_digit(s[start + 4], start + 4 - lo)!
		b2 := color_hex_digit(s[start + 5], start + 5 - lo)!
		rr := r1 * 16 + r2
		gg := g1 * 16 + g2
		bb := b1 * 16 + b2
		return RGB{
			r: f64(rr) / 255.0
			g: f64(gg) / 255.0
			b: f64(bb) / 255.0
		}
	}
	return error('invalid hex color length: ${n}')
}

// must_hex is parse_hex with black on any error.
pub fn must_hex(s string) RGB {
	c := parse_hex(s) or { return rgb_black() }
	return c
}

struct ColorIccTag {
	sig  string
	data []u8
}

fn icc_align4(n int) int {
	r := n % 4
	if r == 0 {
		return n
	}
	return n + (4 - r)
}

fn icc_s15_fixed16(v f64) u32 {
	return u32(v * 65536.0)
}

fn icc_push_str(mut b []u8, s string) {
	for c in s.bytes() {
		b << c
	}
}

fn icc_push_u32_be(mut b []u8, v u32) {
	b << u8(v >> 24)
	b << u8((v >> 16) & 0xff)
	b << u8((v >> 8) & 0xff)
	b << u8(v & 0xff)
}

fn icc_push_u16_be(mut b []u8, v u16) {
	b << u8(v >> 8)
	b << u8(v & 0xff)
}

fn icc_put_str_at(mut b []u8, at int, s string) {
	if at < 0 {
		return
	}
	for i, c in s.bytes() {
		idx := at + i
		if idx < b.len {
			b[idx] = c
		}
	}
}

fn icc_put_u32_be_at(mut b []u8, at int, v u32) {
	if at < 0 || at + 4 > b.len {
		return
	}
	b[at] = u8(v >> 24)
	b[at + 1] = u8((v >> 16) & 0xff)
	b[at + 2] = u8((v >> 8) & 0xff)
	b[at + 3] = u8(v & 0xff)
}

fn icc_put_u16_be_at(mut b []u8, at int, v u16) {
	if at < 0 || at + 2 > b.len {
		return
	}
	b[at] = u8(v >> 8)
	b[at + 1] = u8(v & 0xff)
}

fn icc_build_header(size u32, device_class string, color_space string, pcs string) []u8 {
	mut b := []u8{}
	for _ in 0 .. 128 {
		b << u8(0)
	}
	icc_put_u32_be_at(mut b, 0, size)
	icc_put_str_at(mut b, 4, 'appl')
	icc_put_u32_be_at(mut b, 8, 0x02100000)
	icc_put_str_at(mut b, 12, device_class)
	icc_put_str_at(mut b, 16, color_space)
	icc_put_str_at(mut b, 20, pcs)
	icc_put_u16_be_at(mut b, 24, 2024)
	icc_put_u16_be_at(mut b, 26, 1)
	icc_put_u16_be_at(mut b, 28, 1)
	icc_put_u16_be_at(mut b, 30, 0)
	icc_put_u16_be_at(mut b, 32, 0)
	icc_put_u16_be_at(mut b, 34, 0)
	icc_put_str_at(mut b, 36, 'acsp')
	icc_put_str_at(mut b, 40, 'APPL')
	icc_put_u32_be_at(mut b, 64, 0)
	icc_put_u32_be_at(mut b, 68, icc_s15_fixed16(0.9642))
	icc_put_u32_be_at(mut b, 72, icc_s15_fixed16(1.0))
	icc_put_u32_be_at(mut b, 76, icc_s15_fixed16(0.8249))
	icc_put_str_at(mut b, 80, 'appl')
	return b
}

fn icc_build_profile(device_class string, color_space string, pcs string, tags []ColorIccTag) []u8 {
	tag_count := tags.len
	tag_table_size := 4 + tag_count * 12
	data_start := 128 + tag_table_size
	mut total_data_size := 0
	for t in tags {
		total_data_size += icc_align4(t.data.len)
	}
	size := data_start + total_data_size
	mut b := icc_build_header(u32(size), device_class, color_space, pcs)
	icc_push_u32_be(mut b, u32(tag_count))
	mut offset := data_start
	for t in tags {
		icc_push_str(mut b, t.sig)
		icc_push_u32_be(mut b, u32(offset))
		icc_push_u32_be(mut b, u32(t.data.len))
		offset += icc_align4(t.data.len)
	}
	for t in tags {
		for c in t.data {
			b << c
		}
		for b.len % 4 != 0 {
			b << u8(0)
		}
	}
	return b
}

fn icc_build_desc(text string) []u8 {
	mut b := []u8{}
	icc_push_str(mut b, 'desc')
	icc_push_u32_be(mut b, 0)
	icc_push_u32_be(mut b, u32(text.len + 1))
	icc_push_str(mut b, text)
	b << u8(0)
	icc_push_u32_be(mut b, 0)
	icc_push_u16_be(mut b, 0)
	return b
}

fn icc_build_xyz(x f64, y f64, z f64) []u8 {
	mut b := []u8{}
	icc_push_str(mut b, 'XYZ ')
	icc_push_u32_be(mut b, 0)
	icc_push_u32_be(mut b, icc_s15_fixed16(x))
	icc_push_u32_be(mut b, icc_s15_fixed16(y))
	icc_push_u32_be(mut b, icc_s15_fixed16(z))
	return b
}

fn icc_build_curve(gamma f64) []u8 {
	mut b := []u8{}
	icc_push_str(mut b, 'curv')
	icc_push_u32_be(mut b, 0)
	icc_push_u32_be(mut b, 1)
	icc_push_u16_be(mut b, u16(gamma * 256.0 + 0.5))
	return b
}

// build_srgb_profile generates the raw (uncompressed) sRGB ICC profile.
fn build_srgb_profile() []u8 {
	return icc_build_profile('mntr', 'RGB ', 'XYZ ', [
		ColorIccTag{
			sig:  'desc'
			data: icc_build_desc('sRGB IEC61966-2.1')
		},
		ColorIccTag{
			sig:  'cprt'
			data: icc_build_desc('Copyright (c)')
		},
		ColorIccTag{
			sig:  'wtpt'
			data: icc_build_xyz(0.9642, 1.0, 0.8249)
		},
		ColorIccTag{
			sig:  'rXYZ'
			data: icc_build_xyz(0.4361, 0.2225, 0.0139)
		},
		ColorIccTag{
			sig:  'gXYZ'
			data: icc_build_xyz(0.3851, 0.7169, 0.0971)
		},
		ColorIccTag{
			sig:  'bXYZ'
			data: icc_build_xyz(0.1431, 0.0606, 0.7140)
		},
		ColorIccTag{
			sig:  'rTRC'
			data: icc_build_curve(2.2)
		},
		ColorIccTag{
			sig:  'gTRC'
			data: icc_build_curve(2.2)
		},
		ColorIccTag{
			sig:  'bTRC'
			data: icc_build_curve(2.2)
		},
	])
}

// build_gray_profile generates the raw (uncompressed) gray ICC profile.
fn build_gray_profile() []u8 {
	return icc_build_profile('mntr', 'GRAY', 'XYZ ', [
		ColorIccTag{
			sig:  'desc'
			data: icc_build_desc('Gray ICC profile')
		},
		ColorIccTag{
			sig:  'cprt'
			data: icc_build_desc('Copyright (c)')
		},
		ColorIccTag{
			sig:  'wtpt'
			data: icc_build_xyz(0.9642, 1.0, 0.8249)
		},
		ColorIccTag{
			sig:  'kTRC'
			data: icc_build_curve(2.2)
		},
	])
}

// Profiles are build-once constants (436/284 bytes) regenerated per
// compliant document by the old code. Audit probe (v test, debug):
// generation ~21.4us (sRGB) / ~12.9us (gray) per call vs ~0.9us /
// ~1.0us for a clone of the built array, so srgb_profile/gray_profile
// now clone a cached copy. V globals need -enable-globals, which the
// Makefile and vet gate do not pass, so the cache is a function-local
// static: that requires an @[unsafe] fn and an unsafe call site in
// the wrapper (justified here — no other state persists across calls
// without the flag; the clone keeps callers from mutating the cache).
// The engine is single-threaded, so the len==0 build-once guard needs
// no locking.
@[unsafe]
fn srgb_profile_cached() []u8 {
	mut static cache := []u8{}
	if cache.len == 0 {
		cache = build_srgb_profile()
	}
	return cache.clone()
}

// srgb_profile returns the raw (uncompressed) sRGB ICC profile bytes.
pub fn srgb_profile() []u8 {
	return unsafe { srgb_profile_cached() }
}

@[unsafe]
fn gray_profile_cached() []u8 {
	mut static cache := []u8{}
	if cache.len == 0 {
		cache = build_gray_profile()
	}
	return cache.clone()
}

// gray_profile returns the raw (uncompressed) gray ICC profile bytes.
pub fn gray_profile() []u8 {
	return unsafe { gray_profile_cached() }
}

// add_srgb_obj adds the sRGB ICC profile as a compressed stream object.
pub fn add_srgb_obj(mut d PdfDoc) u64 {
	return add_stream_obj(mut d, '/N 3 /Alternate /DeviceRGB', srgb_profile(), true)
}

// add_gray_obj adds the gray ICC profile as a compressed stream object.
pub fn add_gray_obj(mut d PdfDoc) u64 {
	return add_stream_obj(mut d, '/N 1 /Alternate /DeviceGray', gray_profile(), true)
}
