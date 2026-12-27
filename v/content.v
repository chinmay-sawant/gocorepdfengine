module main

import math

// Content stream builder: every c_* method appends directly to the
// []u8 `buf` (previous fix: was string `+=`, recopied the whole page
// per operator — quadratic). This pass removes the remaining per-op
// allocations: each operator used to build an interpolated string
// (one alloc per fmt_num result plus one for the whole line) and a
// .bytes() copy, then appended. Now numbers, hex, octal escapes and
// literal text are emitted byte-by-byte into `buf` with no
// intermediate string/array — output bytes are unchanged (the
// number formatter below replicates fmt_num in write.v exactly).

pub struct ContentBuilder {
pub mut:
	// []u8 append buffer: string `+=` recopied the whole page per operator
	// (quadratic); array appends amortize like C buf_t / Blood Bytes.
	buf []u8
}

pub fn new_content() ContentBuilder {
	return ContentBuilder{}
}

pub fn content_from_string(s string) ContentBuilder {
	return ContentBuilder{
		buf: s.bytes()
	}
}

pub fn content_bytes(c ContentBuilder) []u8 {
	return c.buf.clone()
}

// ct_push_str appends a string's bytes by index (s[i] is a u8), so no
// .bytes() array copy is allocated per operator like the old code.
fn (mut c ContentBuilder) ct_push_str(s string) {
	for i in 0 .. s.len {
		c.buf << s[i]
	}
}

// ct_push_num appends fmt_num(x) without building the string:
// replicate write.v fmt_num (NaN -> "0", saturate at 9e16, round to
// 2 decimals, trim trailing zeros/dot) emitting digits from a stack
// buffer.
fn (mut c ContentBuilder) ct_push_num(x f64) {
	if math.is_nan(x) {
		c.buf << u8(48)
		return
	}
	mut v := x
	if v > 90000000000000000.0 {
		v = 90000000000000000.0
	} else if v < -90000000000000000.0 {
		v = -90000000000000000.0
	}
	scaled := if v >= 0 {
		i64(v * 100.0 + 0.5)
	} else {
		i64(v * 100.0 - 0.5)
	}
	if scaled == 0 {
		c.buf << u8(48)
		return
	}
	neg := scaled < 0
	mag := if neg { -scaled } else { scaled }
	if neg {
		c.buf << u8(45)
	}
	frac := mag % 100
	mut int_part := mag / 100
	mut tmp := [20]u8{}
	mut pos := 20
	for {
		pos -= 1
		tmp[pos] = u8(48) + u8(int_part % 10)
		int_part /= 10
		if int_part == 0 {
			break
		}
	}
	for i in pos .. 20 {
		c.buf << tmp[i]
	}
	if frac == 0 {
		return
	}
	c.buf << u8(46)
	if frac % 10 == 0 {
		c.buf << u8(48) + u8(frac / 10)
	} else if frac < 10 {
		c.buf << u8(48)
		c.buf << u8(48) + u8(frac)
	} else {
		c.buf << u8(48) + u8(frac / 10)
		c.buf << u8(48) + u8(frac % 10)
	}
}

// ct_push_u64 appends a decimal u64 (for c_bdc MCID) from a stack buffer.
fn (mut c ContentBuilder) ct_push_u64(v_in u64) {
	mut tmp := [20]u8{}
	mut pos := 20
	mut v := v_in
	for {
		pos -= 1
		tmp[pos] = u8(48) + u8(v % 10)
		v /= 10
		if v == 0 {
			break
		}
	}
	for i in pos .. 20 {
		c.buf << tmp[i]
	}
}

fn ct_hex_byte(n u64) u8 {
	if n < 10 {
		return u8(48) + u8(n)
	}
	return u8(55) + u8(n)
}

// ct_push_hex4 appends uppercase hex, minimum 4 digits (Blood
// ct_hex4): 'A' -> "0041", astral U+1F600 -> "1F600". Values above
// U+10FFFF clamp to U+FFFD as ct_hex_upper did.
fn (mut c ContentBuilder) ct_push_hex4(cp_in u64) {
	mut v := cp_in
	if v > 0x10FFFF {
		v = 0xFFFD
	}
	mut tmp := [16]u8{}
	mut pos := 16
	for {
		pos -= 1
		tmp[pos] = ct_hex_byte(v % 16)
		v /= 16
		if v == 0 {
			break
		}
	}
	mut digits := 16 - pos
	for digits < 4 {
		c.buf << u8(48)
		digits += 1
	}
	for i in pos .. 16 {
		c.buf << tmp[i]
	}
}

// ct_push_octal appends '\' + octal digits padded to >= 3, replicating
// octal_str in write.v.
fn (mut c ContentBuilder) ct_push_octal(cp u64) {
	c.buf << u8(92)
	mut tmp := [24]u8{}
	mut pos := 24
	mut v := cp
	for {
		pos -= 1
		tmp[pos] = u8(48) + u8(v % 8)
		v /= 8
		if v == 0 {
			break
		}
	}
	mut digits := 24 - pos
	for digits < 3 {
		c.buf << u8(48)
		digits += 1
	}
	for i in pos .. 24 {
		c.buf << tmp[i]
	}
}

// ct_push_pdf_string appends pdf_string(text) (write.v) directly:
// '(' + escaped runes + ')', iterating runes_iterator() (same V
// UTF-8 decoder as runes(), so invalid bytes become U+FFFD exactly
// as before) with no []rune or result-string allocation. ASCII
// printable bytes (the hot path) append as-is.
fn (mut c ContentBuilder) ct_push_pdf_string(text string) {
	c.buf << u8(40)
	for r in text.runes_iterator() {
		cp := u64(r)
		match cp {
			40 {
				c.buf << u8(92)
				c.buf << u8(40)
			}
			41 {
				c.buf << u8(92)
				c.buf << u8(41)
			}
			92 {
				c.buf << u8(92)
				c.buf << u8(92)
			}
			10 {
				c.buf << u8(92)
				c.buf << u8(110)
			}
			13 {
				c.buf << u8(92)
				c.buf << u8(114)
			}
			9 {
				c.buf << u8(92)
				c.buf << u8(116)
			}
			else {
				if cp < 32 || cp >= 128 {
					c.ct_push_octal(cp)
				} else {
					c.buf << u8(cp)
				}
			}
		}
	}
	c.buf << u8(41)
}

pub fn (mut c ContentBuilder) c_bt() {
	c.ct_push_str('BT\n')
}

pub fn (mut c ContentBuilder) c_et() {
	c.ct_push_str('ET\n')
}

pub fn (mut c ContentBuilder) c_tf(name string, size f64) {
	c.buf << u8(47)
	c.ct_push_str(name)
	c.buf << u8(32)
	c.ct_push_num(size)
	c.ct_push_str(' Tf\n')
}

pub fn (mut c ContentBuilder) c_td(tx f64, ty f64) {
	c.ct_push_num(tx)
	c.buf << u8(32)
	c.ct_push_num(ty)
	c.ct_push_str(' Td\n')
}

pub fn (mut c ContentBuilder) c_tj(text string) {
	c.ct_push_pdf_string(text)
	c.ct_push_str(' Tj\n')
}

// c_tj_cid: encode each rune of `text` as uppercase hex (minimum 4
// digits, more for astral runes, as in Blood). Invalid UTF-8 handling:
// V's runes iterator decodes invalid sequences as U+FFFD, and any rune
// value that is negative, a surrogate half, or above U+10FFFF is also
// normalized here to U+FFFD, so malformed input encodes as "FFFD"
// per rune and never panics. Digits append directly (no per-rune
// ct_hex4 string, no []rune array via runes()).
pub fn (mut c ContentBuilder) c_tj_cid(text string) {
	c.buf << u8(60)
	for r in text.runes_iterator() {
		raw := i64(r)
		cp := if raw < 0 || raw > 0x10FFFF || (raw >= 0xD800 && raw <= 0xDFFF) {
			u64(0xFFFD)
		} else {
			u64(raw)
		}
		c.ct_push_hex4(cp)
	}
	c.ct_push_str('> Tj\n')
}

pub fn (mut c ContentBuilder) c_tm(a f64, b f64, cc f64, dd f64, e f64, f f64) {
	c.ct_push_num(a)
	c.buf << u8(32)
	c.ct_push_num(b)
	c.buf << u8(32)
	c.ct_push_num(cc)
	c.buf << u8(32)
	c.ct_push_num(dd)
	c.buf << u8(32)
	c.ct_push_num(e)
	c.buf << u8(32)
	c.ct_push_num(f)
	c.ct_push_str(' Tm\n')
}

pub fn (mut c ContentBuilder) c_tl(leading f64) {
	c.ct_push_num(leading)
	c.ct_push_str(' TL\n')
}

pub fn (mut c ContentBuilder) c_re(x f64, y f64, w f64, h f64) {
	c.ct_push_num(x)
	c.buf << u8(32)
	c.ct_push_num(y)
	c.buf << u8(32)
	c.ct_push_num(w)
	c.buf << u8(32)
	c.ct_push_num(h)
	c.ct_push_str(' re\n')
}

pub fn (mut c ContentBuilder) c_m(x f64, y f64) {
	c.ct_push_num(x)
	c.buf << u8(32)
	c.ct_push_num(y)
	c.ct_push_str(' m\n')
}

pub fn (mut c ContentBuilder) c_l(x f64, y f64) {
	c.ct_push_num(x)
	c.buf << u8(32)
	c.ct_push_num(y)
	c.ct_push_str(' l\n')
}

pub fn (mut c ContentBuilder) c_h() {
	c.ct_push_str('h\n')
}

pub fn (mut c ContentBuilder) c_close_stroke() {
	c.ct_push_str('s\n')
}

pub fn (mut c ContentBuilder) c_stroke() {
	c.ct_push_str('S\n')
}

pub fn (mut c ContentBuilder) c_f() {
	c.ct_push_str('f\n')
}

pub fn (mut c ContentBuilder) c_w(width f64) {
	c.ct_push_num(width)
	c.ct_push_str(' w\n')
}

pub fn (mut c ContentBuilder) c_rg(r f64, g f64, b f64) {
	c.ct_push_num(r)
	c.buf << u8(32)
	c.ct_push_num(g)
	c.buf << u8(32)
	c.ct_push_num(b)
	c.ct_push_str(' rg\n')
}

pub fn (mut c ContentBuilder) c_rg_stroke(r f64, g f64, b f64) {
	c.ct_push_num(r)
	c.buf << u8(32)
	c.ct_push_num(g)
	c.buf << u8(32)
	c.ct_push_num(b)
	c.ct_push_str(' RG\n')
}

pub fn (mut c ContentBuilder) c_g(gray f64) {
	c.ct_push_num(gray)
	c.ct_push_str(' g\n')
}

pub fn (mut c ContentBuilder) c_q_save() {
	c.ct_push_str('q\n')
}

pub fn (mut c ContentBuilder) c_q_restore() {
	c.ct_push_str('Q\n')
}

pub fn (mut c ContentBuilder) c_cm(a f64, b f64, cc f64, dd f64, e f64, f f64) {
	c.ct_push_num(a)
	c.buf << u8(32)
	c.ct_push_num(b)
	c.buf << u8(32)
	c.ct_push_num(cc)
	c.buf << u8(32)
	c.ct_push_num(dd)
	c.buf << u8(32)
	c.ct_push_num(e)
	c.buf << u8(32)
	c.ct_push_num(f)
	c.ct_push_str(' cm\n')
}

pub fn (mut c ContentBuilder) c_do(name string) {
	c.buf << u8(47)
	c.ct_push_str(name)
	c.ct_push_str(' Do\n')
}

pub fn (mut c ContentBuilder) c_bdc(tag string, mcid u64) {
	c.buf << u8(47)
	c.ct_push_str(tag)
	c.ct_push_str(' <</MCID ')
	c.ct_push_u64(mcid)
	c.ct_push_str('>> BDC\n')
}

pub fn (mut c ContentBuilder) c_bmc(tag string) {
	c.buf << u8(47)
	c.ct_push_str(tag)
	c.ct_push_str(' BMC\n')
}

pub fn (mut c ContentBuilder) c_emc() {
	c.ct_push_str('EMC\n')
}

pub fn (mut c ContentBuilder) c_artifact_top() {
	c.ct_push_str('/Artifact << /Attached [/Top] /Type /Pagination >> BDC\n')
}
