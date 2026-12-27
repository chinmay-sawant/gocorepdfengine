module main

import math

pub fn ref_str(id u64) string {
	return '${id} 0 R'
}

// fmt_num: round to 2 decimals, trim trailing zeros/dot
// (100.0 -> "100", 595.28 -> "595.28", 0.5 -> "0.5", 3.3333 -> "3.33", -0.0 -> "0").
// Non-finite input yields "0"; finite magnitudes are saturated at 9e16 so
// the i64(x * 100) cast stays in range (9e18 < i64 max) instead of
// overflowing to garbage for caller-controlled sizes like 1e18 or Inf.
pub fn fmt_num(x f64) string {
	if math.is_nan(x) {
		return '0'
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
		return '0'
	}
	neg := scaled < 0
	mag := if neg { -scaled } else { scaled }
	int_part := mag / 100
	frac := mag % 100
	sign := if neg { '-' } else { '' }
	if frac == 0 {
		return '${sign}${int_part}'
	} else if frac % 10 == 0 {
		return '${sign}${int_part}.${frac / 10}'
	} else if frac < 10 {
		return '${sign}${int_part}.0${frac}'
	}
	return '${sign}${int_part}.${frac}'
}

fn octal_str(cp u64) string {
	digits := '01234567'
	if cp == 0 {
		return '000'
	}
	mut rev := ''
	mut v := cp
	for v > 0 {
		rev += digits[v % 8].ascii_str()
		v /= 8
	}
	mut out := ''
	for _ in 0 .. (3 - rev.len) {
		out += '0'
	}
	for i := rev.len - 1; i >= 0; i-- {
		out += rev[i].ascii_str()
	}
	return out
}

// pdf_string: literal string with parentheses, escaping ( ) \ and control
// characters; runes >= 128 as octal escapes (same rule as Blood/Go).
pub fn pdf_string(s string) string {
	mut out := '('
	for r in s.runes() {
		cp := u64(r)
		match cp {
			40 { out += '\\(' }
			41 { out += '\\)' }
			92 { out += '\\\\' }
			10 { out += '\\n' }
			13 { out += '\\r' }
			9 { out += '\\t' }
			else {
				if cp < 32 || cp >= 128 {
					out += '\\${octal_str(cp)}'
				} else {
					out += u8(cp).ascii_str()
				}
			}
		}
	}
	out += ')'
	return out
}

pub fn hex_string(data []u8) string {
	digits := '0123456789ABCDEF'
	mut out := '<'
	for b in data {
		out += digits[(b >> 4) & 0xF].ascii_str()
		out += digits[b & 0xF].ascii_str()
	}
	out += '>'
	return out
}
