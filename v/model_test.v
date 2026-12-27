module main

import math
import os

fn model_sample_path(file string) string {
	for candidate in ['../sampledata/zerodha/${file}', 'sampledata/zerodha/${file}'] {
		if os.exists(candidate) {
			return candidate
		}
	}
	mut dir := os.getwd()
	mut i := 0
	for i < 8 {
		path := '${dir}/sampledata/zerodha/${file}'
		if os.exists(path) {
			return path
		}
		parent := os.dir(dir)
		if parent == dir {
			break
		}
		dir = parent
		i++
	}
	return '../sampledata/zerodha/${file}'
}

fn model_load_sample(file string) ContractNote {
	return load_note(model_sample_path(file)) or { panic(err.msg()) }
}

fn test_model_parses_retail_sample() {
	n := model_load_sample('retail_investor.json')
	assert n.document_type == 'contract_note_retail'
	assert note_kind(n) == 'retail'
	assert n.compliance.pdf_standard == 'PDF/A-4'
	assert n.compliance.accessibility == 'PDF/UA-2'
	assert n.compliance.icc_profile == 'sRGB_v4_ICC_preference.icc'
	assert n.metadata.title == 'Contract Note - CN2024001'
	assert n.metadata.author == 'GoPDFSUIT Engine'
	assert n.metadata.subject == 'Equity Trade Confirmation'
	assert n.metadata.keywords.len == 4
	assert n.metadata.keywords[0] == 'finance'
	assert n.metadata.keywords[3] == 'legal'
	assert n.client.name == 'Rahul Sharma'
	assert n.client.code == 'RS9988'
	assert n.client.pan == 'ABCDE1234F'
	assert n.footer.font == 'Helvetica:8:000:center'
	assert n.footer.text == 'Zerodha Broking Ltd. | Contract Note - CN2024001 | Confidential'
	assert n.footer.link == ''
	assert n.digital_signature.enable == true
	assert n.digital_signature.reason == 'I am the author of this document'
	assert n.digital_signature.location == 'Mumbai, India'
	assert n.digital_signature.contact_info == 'compliance@brokerage.com'
	assert n.features.bookmarks == false
	assert n.features.watermark == ''
	assert n.trades.len == 2
	assert n.trades[0].symbol == 'TATASTEEL'
	assert n.trades[0].isin == 'INE081A01012'
	assert n.trades[0].action == 'BUY'
	assert n.trades[0].qty == 10
	assert n.trades[0].price == 145.5
	assert n.trades[0].total == 1455.0
	assert n.trades[0].currency == '₹'
	assert n.trades[1].symbol == 'INFY'
	assert n.trades[1].action == 'SELL'
	assert n.trades[1].qty == 5
	assert n.trades[1].price == 1650.0
	assert n.financials.net_obligation == 6795.0
	assert n.financials.stt_tax == 12.5
	assert n.summary.total_turnover == 0.0
	assert n.compliance_audit.timestamp == ''
}

fn test_model_parses_active_sample_and_expands_40() {
	mut n := model_load_sample('active_trader.json')
	assert n.document_type == 'contract_note_active'
	assert note_kind(n) == 'active'
	assert n.features.bookmarks == true
	assert n.features.internal_links == true
	assert n.features.watermark == 'CONFIDENTIAL'
	assert n.footer.text == 'Zerodha Broking Ltd. | Active Trader Note | Confidential'
	assert n.client.name == 'Priya Venkatesh'
	assert n.client.pan == 'FGHIJ5678K'
	assert n.metadata.title == ''
	assert n.trades.len == 4
	assert n.trades[0].symbol == 'NIFTY24FEB22000CE'
	assert n.trades[0].qty == 50
	assert n.trades[0].price == 120.5
	assert n.trades[3].symbol == 'HDFCBANK'
	assert n.summary.total_turnover == 4500200.0
	assert n.summary.brokerage == 20.0
	assert n.summary.regulatory_charges == 150.0

	expand_trades(mut n, 40, 43)
	assert n.trades.len == 40
	assert n.trades[0].id == 1
	assert n.trades[0].time == '09:15:00'
	assert n.trades[39].id == 40
	mut turnover := 0.0
	for t in n.trades {
		assert t.qty > 0
		assert t.qty % 10 == 0
		assert t.price >= 100.0 && t.price < 3500.0
		assert t.total == f64(t.qty) * t.price
		assert t.action == 'BUY' || t.action == 'SELL'
		assert t.symbol.len > 0
		assert t.isin == ''
		assert t.currency == ''
		turnover += t.total
	}
	assert n.summary.total_turnover == turnover
	assert n.summary.total_turnover > 0.0
	assert n.summary.brokerage == 20.0
	assert n.summary.regulatory_charges == 150.0
}

fn test_model_parses_hft_sample_and_expands_2000() {
	mut n := model_load_sample('hft_algo.json')
	assert n.document_type == 'contract_note_hft'
	assert note_kind(n) == 'hft'
	assert n.footer.text == 'Zerodha Broking Ltd. | HFT Contract Note - Algo Capital LLP | Confidential'
	assert n.client.name == 'Algo Capital LLP'
	assert n.client.code == 'HFT001'
	assert n.trades.len == 3
	assert n.trades[0].id == 1
	assert n.trades[0].time == '09:15:01'
	assert n.trades[0].symbol == 'RELIANCE'
	assert n.trades[0].qty == 500
	assert n.trades[0].price == 2400.05
	assert n.trades[0].total == 1200025.0
	assert n.trades[2].id == 2000
	assert n.trades[2].time == '15:29:59'
	assert n.compliance_audit.timestamp == '2024-02-12T17:00:00Z'
	assert n.compliance_audit.auditor_signature_placeholder == true

	expand_trades(mut n, 2000, 44)
	assert n.trades.len == 2000
	assert n.trades[0].id == 1
	assert n.trades[0].time == '09:15:00'
	assert n.trades[59].time == '09:15:59'
	assert n.trades[60].time == '09:16:00'
	assert n.trades[1999].id == 2000
	// hft kind carries no summary block, so expansion leaves it zeroed.
	assert n.summary.total_turnover == 0.0
}

fn test_model_inline_shapes() {
	retail_txt := '{"document_type":"contract_note_retail","compliance":{"pdf_standard":"PDF/A-4","accessibility":"PDF/UA-2","icc_profile":"sRGB.icc"},"metadata":{"title":"Contract Note - CN2024001","author":"GoPDFSUIT Engine","subject":"Equity Trade Confirmation","keywords":["finance","contract","equity","legal"]},"client":{"name":"Rahul Sharma","code":"RS9988","pan":"ABCDE1234F"},"footer":{"font":"Helvetica:8:000:center","text":"Zerodha Broking Ltd. | Confidential"},"digital_signature":{"enable":true,"reason":"I am the author","location":"Mumbai, India","contact_info":"compliance@brokerage.com"},"trades":[{"symbol":"TATASTEEL","isin":"INE081A01012","action":"BUY","qty":10,"price":145.5,"total":1455.0,"currency":"INR"},{"symbol":"INFY","isin":"INE009A01021","action":"SELL","qty":5,"price":1650.0,"total":8250.0,"currency":"INR"}],"financials":{"net_obligation":6795.0,"stt_tax":12.5}}'
	retail := note_from_json(retail_txt) or { panic(err.msg()) }
	assert retail.document_type == 'contract_note_retail'
	assert retail.metadata.title == 'Contract Note - CN2024001'
	assert retail.metadata.keywords.len == 4
	assert retail.footer.text == 'Zerodha Broking Ltd. | Confidential'
	assert retail.digital_signature.enable == true
	assert retail.trades.len == 2
	assert retail.trades[0].currency == 'INR'
	assert note_kind(retail) == 'retail'

	active_txt := '{"document_type":"contract_note_active","features":{"bookmarks":true,"internal_links":true,"watermark":"CONFIDENTIAL"},"footer":{"font":"Helvetica:8:000:center","text":"Active Trader Note"},"client":{"name":"Priya Venkatesh","code":"PV5544","pan":"FGHIJ5678K"},"trades":[{"symbol":"HDFCBANK","action":"BUY","qty":100,"price":1450.0,"total":145000.0}],"_note":"generated at runtime","summary":{"total_turnover":4500200.0,"brokerage":20.0,"regulatory_charges":150.0}}'
	active := note_from_json(active_txt) or { panic(err.msg()) }
	assert active.features.watermark == 'CONFIDENTIAL'
	assert active.metadata.title == ''
	assert active.trades.len == 1
	assert note_kind(active) == 'active'

	hft_txt := '{"document_type":"contract_note_hft","performance_mode":"batch_processing","footer":{"font":"Helvetica:8:000:center","text":"HFT Note"},"client":{"name":"Algo Capital LLP","code":"HFT001","pan":"ZZZZZ9999Z"},"trades":[{"id":1,"time":"09:15:01","symbol":"RELIANCE","action":"BUY","qty":500,"price":2400.05,"total":1200025.0},{"id":2000,"time":"15:29:59","symbol":"TCS","action":"BUY","qty":100,"price":3500.0,"total":350000.0}],"compliance_audit":{"timestamp":"2024-02-12T17:00:00Z","auditor_signature_placeholder":true}}'
	hft := note_from_json(hft_txt) or { panic(err.msg()) }
	assert hft.trades.len == 2
	assert hft.trades[0].id == 1
	assert hft.trades[1].id == 2000
	assert hft.compliance_audit.auditor_signature_placeholder == true
	assert note_kind(hft) == 'hft'
}

fn test_model_missing_fields_default_zero() {
	n := note_from_json('{"document_type":"contract_note_retail","trades":[]}') or {
		panic(err.msg())
	}
	assert n.compliance.pdf_standard == ''
	assert n.metadata.title == ''
	assert n.metadata.keywords.len == 0
	assert n.features.bookmarks == false
	assert n.client.name == ''
	assert n.footer.text == ''
	assert n.digital_signature.enable == false
	assert n.trades.len == 0
	assert n.financials.net_obligation == 0.0
	assert n.summary.total_turnover == 0.0
	assert n.compliance_audit.auditor_signature_placeholder == false
	assert note_kind(n) == 'retail'

	empty := note_from_json('{}') or { panic(err.msg()) }
	assert empty.document_type == ''
	assert note_kind(empty) == 'retail'

	unknown := note_from_json('{"document_type":"something_else","trades":[]}') or {
		panic(err.msg())
	}
	assert note_kind(unknown) == 'retail'

	// Blood cursor semantics: a present null behaves like a missing
	// field (zero default) at every level, including nested blocks.
	nulls := note_from_json('{"document_type":null,"compliance":null,"metadata":{"title":null,"keywords":null},"features":null,"client":null,"footer":{"text":null},"digital_signature":null,"trades":null,"financials":null,"summary":null,"compliance_audit":null}') or {
		panic(err.msg())
	}
	assert nulls.document_type == ''
	assert nulls.compliance.pdf_standard == ''
	assert nulls.metadata.title == ''
	assert nulls.metadata.keywords.len == 0
	assert nulls.footer.text == ''
	assert nulls.trades.len == 0
	assert note_kind(nulls) == 'retail'
}

fn test_model_wrong_types_error() {
	cases := [
		'',
		'{',
		'{"document_type":',
		'[]',
		'"text"',
		'null',
		'42',
		'{}x',
		'{"trades":"x"}',
		'{"trades":{}}',
		'{"trades":[{"qty":"10"}]}',
		'{"trades":[{"qty":"ten"}]}',
		'{"trades":[{"qty":true}]}',
		'{"trades":[{"price":"145.5"}]}',
		'{"trades":[{"price":1e999}]}',
		'{"trades":[{"qty":99999999999999999999999999999}]}',
		'{"trades":[{"symbol":123}]}',
		'{"client":{"name":123}}',
		'{"client":"Priya"}',
		'{"compliance":"PDF/A-4"}',
		'{"features":{"bookmarks":"true"}}',
		'{"metadata":{"keywords":"finance"}}',
		'{"metadata":{"keywords":[1,2]}}',
		'{"document_type":123}',
		'{"financials":{"net_obligation":"6795"}}',
		'{"digital_signature":{"enable":1}}',
		'{"client":{"name":{"x":1}}}',
		'{"metadata":{"title":["a","b"]}}',
		'{"compliance":42}',
		'{"trades":[null]}',
		'{"trades":["RELIANCE"]}',
		'{"metadata":{"keywords":[null]}}',
		'{"trades":[{"qty":1.5}]}',
		'{"trades":[{"qty":-5}]}',
		'{"features":{"watermark":true}}',
	]
	for c in cases {
		if _ := note_from_json(c) {
			panic('wrong-typed JSON accepted: ${c}')
		}
	}
}

fn test_model_expand_deterministic_and_guards() {
	txt := '{"document_type":"contract_note_active","client":{"name":"Priya","code":"PV1","pan":"P1"},"trades":[{"symbol":"HDFCBANK","action":"BUY","qty":100,"price":1450.0,"total":145000.0},{"symbol":"INFY","action":"SELL","qty":5,"price":1650.0,"total":8250.0}]}'
	base := note_from_json(txt) or { panic(err.msg()) }
	mut a := clone_note(base)
	mut b := clone_note(base)
	expand_trades(mut a, 5, 42)
	expand_trades(mut b, 5, 42)
	assert a.trades.len == 5
	assert b.trades.len == 5
	assert a.trades[0].id == 1
	assert a.trades[0].time == '09:15:00'
	assert a.trades[1].time == '09:15:01'
	assert a.trades[4].id == 5
	assert a.trades[0].symbol == b.trades[0].symbol
	assert a.trades[0].action == b.trades[0].action
	assert a.trades[0].qty == b.trades[0].qty
	assert a.trades[0].price == b.trades[0].price
	assert a.trades[0].total == b.trades[0].total
	assert a.trades[0].time == b.trades[0].time
	assert a.trades[4].symbol == b.trades[4].symbol
	assert a.trades[4].price == b.trades[4].price
	assert a.summary.total_turnover == b.summary.total_turnover
	assert a.summary.total_turnover > 0.0
	assert a.summary.brokerage == 20.0
	assert a.summary.regulatory_charges == 150.0
	// Golden values for seed 42: the splitmix sequence and the
	// symbol table order are the contract within this implementation.
	assert a.trades[0].symbol == 'BANKNIFTY24FEB46000PE'
	assert a.trades[0].action == 'SELL'
	assert a.trades[0].qty == 90
	assert a.trades[0].price == 1270.24
	assert a.trades[0].total == 90.0 * 1270.24
	assert a.trades[1].symbol == 'NIFTY24FEB22000CE'
	assert a.trades[1].action == 'BUY'
	assert a.trades[1].qty == 260
	assert a.trades[1].price == 2822.14
	assert a.trades[2].symbol == 'ICICIBANK'
	assert a.trades[2].qty == 80
	assert a.trades[2].price == 1776.16
	assert a.trades[4].symbol == 'LT'
	assert a.trades[4].action == 'SELL'
	assert a.trades[4].qty == 480
	assert a.trades[4].price == 2442.41
	assert a.trades[4].total == 480.0 * 2442.41
	// The source note is untouched by expanding its clones.
	assert base.trades.len == 2
	assert base.trades[0].symbol == 'HDFCBANK'

	// Zero count is a no-op even for active notes.
	mut zero := clone_note(base)
	expand_trades(mut zero, 0, 42)
	assert zero.trades.len == 2
	assert zero.trades[0].symbol == 'HDFCBANK'

	// Retail guard: count <= existing trades keeps the originals.
	retail_txt := '{"document_type":"contract_note_retail","client":{"name":"Rahul","code":"R1","pan":"P1"},"trades":[{"symbol":"TATASTEEL","isin":"I1","action":"BUY","qty":10,"price":145.5,"total":1455.0,"currency":"INR"},{"symbol":"INFY","isin":"I2","action":"SELL","qty":5,"price":1650.0,"total":8250.0}]}'
	mut retail := note_from_json(retail_txt) or { panic(err.msg()) }
	expand_trades(mut retail, 2, 42)
	assert retail.trades.len == 2
	assert retail.trades[0].symbol == 'TATASTEEL'
	expand_trades(mut retail, 0, 42)
	assert retail.trades.len == 2
	assert retail.trades[0].symbol == 'TATASTEEL'
	expand_trades(mut retail, 4, 42)
	assert retail.trades.len == 4
	assert retail.trades[0].id == 1
	// Retail note without a summary block keeps zeroed summary fields.
	assert retail.summary.total_turnover == 0.0
}

fn test_model_clone_independence() {
	base := model_load_sample('retail_investor.json')
	mut cloned := clone_note(base)
	assert cloned.trades.len == 2
	assert cloned.trades[0].qty == 10
	assert cloned.metadata.keywords.len == 4

	cloned.trades[0].qty = 999
	cloned.trades[0].symbol = 'MUTATED'
	cloned.trades[0].price = 1.0
	cloned.trades[1].action = 'HOLD'
	cloned.metadata.keywords[0] = 'mutated'
	cloned.metadata.title = 'Mutated Title'
	cloned.client.name = 'Mutated Name'
	cloned.trades << Trade{
		id:     99
		symbol: 'NEWCO'
	}
	cloned.metadata.keywords << 'extra'

	assert base.trades.len == 2
	assert base.trades[0].qty == 10
	assert base.trades[0].symbol == 'TATASTEEL'
	assert base.trades[0].price == 145.5
	assert base.trades[1].action == 'SELL'
	assert base.metadata.keywords.len == 4
	assert base.metadata.keywords[0] == 'finance'
	assert base.metadata.title == 'Contract Note - CN2024001'
	assert base.client.name == 'Rahul Sharma'

	// Expanding a clone does not touch the original either.
	mut orig := model_load_sample('active_trader.json')
	mut grown := clone_note(orig)
	expand_trades(mut grown, 40, 43)
	assert grown.trades.len == 40
	assert orig.trades.len == 4
	assert orig.trades[0].symbol == 'NIFTY24FEB22000CE'
	orig.trades[0].symbol = 'CHANGED'
	assert grown.trades[0].symbol != 'CHANGED'

	// Repeated bulk clones stay independent under autofree: mutating
	// every clone leaves the source intact.
	for _ in 0 .. 200 {
		mut c := clone_note(base)
		c.trades[0].symbol = 'X'
		c.trades[0].qty = 1
		c.metadata.keywords[0] = 'x'
	}
	assert base.trades[0].symbol == 'TATASTEEL'
	assert base.trades[0].qty == 10
	assert base.metadata.keywords[0] == 'finance'
}

fn test_model_u64_precision_preserved() {
	// The dynamic JSON tree holds numbers as f64, which rounds
	// integers at or above 2^53; extraction must still deliver the
	// exact u64 values from the text.
	n := note_from_json('{"trades":[{"id":9007199254740993,"qty":18446744073709551615}]}') or {
		panic(err.msg())
	}
	assert n.trades[0].id == 9007199254740993
	assert n.trades[0].qty == 18446744073709551615
	// One past the u64 maximum still errors.
	if _ := note_from_json('{"trades":[{"qty":18446744073709551616}]}') {
		panic('u64 overflow accepted')
	}
}

fn test_model_money() {
	assert money(1455.0) == 'Rs.1455.00'
	assert money(12.5) == 'Rs.12.50'
	assert money(0.0) == 'Rs.0.00'
	assert money(6795.0) == 'Rs.6795.00'
	assert money(2400.05) == 'Rs.2400.05'
	assert money(8250.0) == 'Rs.8250.00'
	assert money(-3.5) == 'Rs.-3.50'
	assert money(0.05) == 'Rs.0.05'
	assert money(0.1) == 'Rs.0.10'
	assert money(2.5) == 'Rs.2.50'
	assert money(-12.34) == 'Rs.-12.34'
	assert money(999999.99) == 'Rs.999999.99'
	assert money(1000000.0) == 'Rs.1000000.00'
	assert money(-0.001) == 'Rs.-0.00'
	assert money(1200025.0) == 'Rs.1200025.00'
	// Non-finite / huge amounts saturate instead of overflowing the
	// i64 cents cast (regression: 1e308 formatted as a negative
	// INT64_MIN-derived amount).
	assert money(math.nan()) == 'Rs.0.00'
	assert money(math.inf(1)) == 'Rs.90000000000000000.00'
	assert money(1e308) == 'Rs.90000000000000000.00'
	assert money(-1e308) == 'Rs.-90000000000000000.00'
}

fn test_model_load_missing_file_error() {
	if _ := load_note('../sampledata/zerodha/does_not_exist_model_xyz.json') {
		panic('missing file loaded without error')
	}
	if _ := load_note(model_sample_path('does_not_exist_model_xyz.json')) {
		panic('missing resolved file loaded without error')
	}
	if _ := load_note('') {
		panic('empty path loaded without error')
	}
}

fn test_model_mutation_never_panics() {
	retail_txt := os.read_file(model_sample_path('retail_investor.json')) or {
		panic(err.msg())
	}
	// Every truncation of the retail sample: error or Ok, never a panic.
	for i in 0 .. retail_txt.len {
		note_from_json(retail_txt[..i]) or {}
	}
	// Single-byte flips across the whole retail sample, cycling through
	// structural, string, identifier and digit replacements.
	replacements := [u8(`"`), u8(`{`), u8(`x`), u8(`9`), u8(`}`), u8(`.`), u8(`,`), u8(`e`)]
	for i in 0 .. retail_txt.len {
		mut bytes := retail_txt.bytes()
		bytes[i] = replacements[i % replacements.len]
		note_from_json(bytes.bytestr()) or {}
	}
	// Truncations and flips (stepped) across the other two samples.
	for file in ['active_trader.json', 'hft_algo.json'] {
		txt := os.read_file(model_sample_path(file)) or { panic(err.msg()) }
		mut i := 0
		for i < txt.len {
			note_from_json(txt[..i]) or {}
			mut bytes := txt.bytes()
			bytes[i] = replacements[(i + 3) % replacements.len]
			note_from_json(bytes.bytestr()) or {}
			i += 3
		}
	}
	// Deep nesting must error out, not crash or overflow the stack.
	mut deep_obj := ''
	for _ in 0 .. 600 {
		deep_obj += '{"x":'
	}
	deep_obj += '1'
	for _ in 0 .. 600 {
		deep_obj += '}'
	}
	if _ := note_from_json(deep_obj) {
		panic('deep object nesting accepted')
	}
	mut deep_arr := '{"trades":'
	for _ in 0 .. 600 {
		deep_arr += '['
	}
	for _ in 0 .. 600 {
		deep_arr += ']'
	}
	deep_arr += '}'
	if _ := note_from_json(deep_arr) {
		panic('deep array nesting accepted')
	}
	// Huge numbers must error out.
	for c in [
		'{"trades":[{"price":1e309}]}',
		'{"trades":[{"price":-1e309}]}',
		'{"trades":[{"qty":18446744073709551616}]}',
		'{"financials":{"net_obligation":1e999}}',
	] {
		if _ := note_from_json(c) {
			panic('huge number accepted: ${c}')
		}
	}
}
