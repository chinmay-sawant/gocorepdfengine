module main

import math

fn test_fmt_num() {
	assert fmt_num(100.0) == '100'
	assert fmt_num(595.28) == '595.28'
	assert fmt_num(0.5) == '0.5'
	assert fmt_num(3.3333) == '3.33'
	assert fmt_num(-0.0) == '0'
	assert fmt_num(-12.30) == '-12.3'
}

fn test_fmt_num_nonfinite_and_huge() {
	// Saturated at 9e16 (scaled 9e18 fits i64); NaN formats as 0.
	// Regression: the i64 cast overflowed to INT64_MIN garbage such
	// as "--92233720368547758.0-8" for 1e18 and above.
	assert fmt_num(math.nan()) == '0'
	assert fmt_num(math.inf(1)) == '90000000000000000'
	assert fmt_num(math.inf(-1)) == '-90000000000000000'
	assert fmt_num(1e308) == '90000000000000000'
	assert fmt_num(-1e308) == '-90000000000000000'
	assert fmt_num(1e18) == '90000000000000000'
	assert fmt_num(595.28) == '595.28'
}

fn test_ref_and_strings() {
	assert ref_str(12) == '12 0 R'
	assert pdf_string('a(b)') == '(a\\(b\\))'
	assert pdf_string('a\\b') == '(a\\\\b)'
	assert hex_string([u8(0xAB), u8(0x0C)]) == '<AB0C>'
}
