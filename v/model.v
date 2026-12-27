module main

import json2
import math
import os

pub struct Compliance {
pub mut:
	pdf_standard  string
	accessibility string
	icc_profile   string
}

pub struct Metadata {
pub mut:
	title    string
	author   string
	subject  string
	keywords []string
}

pub struct Features {
pub mut:
	bookmarks      bool
	internal_links bool
	watermark      string
}

pub struct Client {
pub mut:
	name string
	code string
	pan  string
}

pub struct Footer {
pub mut:
	font string
	text string
	link string
}

pub struct DigitalSig {
pub mut:
	enable       bool
	reason       string
	location     string
	contact_info string
}

pub struct Trade {
pub mut:
	id       u64
	time     string
	symbol   string
	isin     string
	action   string
	qty      u64
	price    f64
	total    f64
	currency string
}

pub struct Financials {
pub mut:
	net_obligation f64
	stt_tax        f64
}

pub struct Summary {
pub mut:
	total_turnover     f64
	brokerage          f64
	regulatory_charges f64
}

pub struct Audit {
pub mut:
	timestamp                     string
	auditor_signature_placeholder bool
}

pub struct ContractNote {
pub mut:
	document_type     string
	compliance        Compliance
	metadata          Metadata
	features          Features
	client            Client
	footer            Footer
	digital_signature DigitalSig
	trades            []Trade
	financials        Financials
	summary           Summary
	compliance_audit  Audit
}

// note_from_json decodes JSON text into a ContractNote.
//
// One json2.parse pass: every known field is type-checked and
// extracted from the dynamic tree with Blood's cursor semantics
// (verified against blood/std.json): a missing field or a present
// null yields the zero default, while a present value of the wrong
// type is an error. Unknown keys are skipped. This replaces the
// previous parse-to-validate + json2.decode-to-extract double pass
// over the same text.
//
// One caveat: json2's dynamic tree holds every number as f64, which
// cannot represent all u64 values exactly at or above 2^53.
// Extraction flags that case (field_u64) and the generic decoder
// then re-reads the text so the exact integer is preserved; it only
// runs for notes carrying such a value. U64 values above 2^64 are
// rejected during extraction, and exactly 2^64 (the f64 rounding of
// u64 max, or a true overflow) is left to that same decoder.
pub fn note_from_json(txt string) !ContractNote {
	root_any := json2.parse(txt, json2.DecoderOptions{})!
	if root_any is map[string]json2.Any {
		return extract_note(root_any, txt)!
	}
	return error('contract note JSON root must be an object')
}

fn any_field(m map[string]json2.Any, key string) ?json2.Any {
	if key !in m {
		return none
	}
	return m[key] or { return none }
}

fn any_number_f64(v json2.Any) ?f64 {
	match v {
		i8, i16, i32, i64, int, u8, u16, u32, u64, f32, f64 {
			return f64(v)
		}
		else {
			return none
		}
	}
}

fn nested_object(m map[string]json2.Any, key string) !map[string]json2.Any {
	v := any_field(m, key) or { return {} }
	if v is map[string]json2.Any {
		return v
	}
	if v is json2.Null {
		return {}
	}
	return error('field `${key}` must be an object')
}

fn array_field(m map[string]json2.Any, key string) ![]json2.Any {
	v := any_field(m, key) or { return [] }
	if v is []json2.Any {
		return v
	}
	if v is json2.Null {
		return []
	}
	return error('field `${key}` must be an array')
}

fn field_str(m map[string]json2.Any, key string) !string {
	v := any_field(m, key) or { return '' }
	if v is string {
		return v
	}
	if v is json2.Null {
		return ''
	}
	return error('field `${key}` must be a string')
}

fn field_bool(m map[string]json2.Any, key string) !bool {
	v := any_field(m, key) or { return false }
	if v is bool {
		return v
	}
	if v is json2.Null {
		return false
	}
	return error('field `${key}` must be a boolean')
}

fn field_f64(m map[string]json2.Any, key string) !f64 {
	v := any_field(m, key) or { return 0.0 }
	if v is json2.Null {
		return 0.0
	}
	fv := any_number_f64(v) or { return error('field `${key}` must be a number') }
	if math.is_nan(fv) || math.is_inf(fv, 0) {
		return error('field `${key}` must be a finite number')
	}
	return fv
}

// field_u64 extracts an unsigned-integer field from the tree. The
// second result is true when the value reached 2^53, where the f64
// tree may have rounded it; extract_note falls back to the generic
// decoder (exact integer text) when any field sets it.
fn field_u64(m map[string]json2.Any, key string) !(u64, bool) {
	v := any_field(m, key) or { return 0, false }
	if v is json2.Null {
		return 0, false
	}
	fv := any_number_f64(v) or {
		return error('field `${key}` must be an unsigned integer')
	}
	if fv < 0.0 || math.is_inf(fv, 0) || fv != math.trunc(fv) || fv > 18446744073709551616.0 {
		return error('field `${key}` must be an unsigned integer')
	}
	if fv >= 18446744073709551616.0 {
		// fv == 2^64 exactly: either the f64 rounding of u64 max
		// (18446744073709551615) or a true overflow just above it.
		// The generic decoder decides from the exact text.
		return 0, true
	}
	return u64(fv), fv >= 9007199254740992.0
}

fn extract_compliance(m map[string]json2.Any) !Compliance {
	pdf_standard := field_str(m, 'pdf_standard')!
	accessibility := field_str(m, 'accessibility')!
	icc_profile := field_str(m, 'icc_profile')!
	return Compliance{
		pdf_standard:  pdf_standard
		accessibility: accessibility
		icc_profile:   icc_profile
	}
}

fn extract_metadata(m map[string]json2.Any) !Metadata {
	title := field_str(m, 'title')!
	author := field_str(m, 'author')!
	subject := field_str(m, 'subject')!
	kw_anys := array_field(m, 'keywords')!
	mut keywords := []string{cap: kw_anys.len}
	for kw in kw_anys {
		if kw is string {
			keywords << kw
			continue
		}
		return error('metadata.keywords must contain only strings')
	}
	return Metadata{
		title:    title
		author:   author
		subject:  subject
		keywords: keywords
	}
}

fn extract_features(m map[string]json2.Any) !Features {
	bookmarks := field_bool(m, 'bookmarks')!
	internal_links := field_bool(m, 'internal_links')!
	watermark := field_str(m, 'watermark')!
	return Features{
		bookmarks:      bookmarks
		internal_links: internal_links
		watermark:      watermark
	}
}

fn extract_client(m map[string]json2.Any) !Client {
	name := field_str(m, 'name')!
	code := field_str(m, 'code')!
	pan := field_str(m, 'pan')!
	return Client{
		name: name
		code: code
		pan:  pan
	}
}

fn extract_footer(m map[string]json2.Any) !Footer {
	font := field_str(m, 'font')!
	text := field_str(m, 'text')!
	link := field_str(m, 'link')!
	return Footer{
		font: font
		text: text
		link: link
	}
}

fn extract_digital_signature(m map[string]json2.Any) !DigitalSig {
	enable := field_bool(m, 'enable')!
	reason := field_str(m, 'reason')!
	location := field_str(m, 'location')!
	contact_info := field_str(m, 'contact_info')!
	return DigitalSig{
		enable:       enable
		reason:       reason
		location:     location
		contact_info: contact_info
	}
}

fn extract_financials(m map[string]json2.Any) !Financials {
	net_obligation := field_f64(m, 'net_obligation')!
	stt_tax := field_f64(m, 'stt_tax')!
	return Financials{
		net_obligation: net_obligation
		stt_tax:        stt_tax
	}
}

fn extract_summary(m map[string]json2.Any) !Summary {
	total_turnover := field_f64(m, 'total_turnover')!
	brokerage := field_f64(m, 'brokerage')!
	regulatory_charges := field_f64(m, 'regulatory_charges')!
	return Summary{
		total_turnover:     total_turnover
		brokerage:          brokerage
		regulatory_charges: regulatory_charges
	}
}

fn extract_audit(m map[string]json2.Any) !Audit {
	timestamp := field_str(m, 'timestamp')!
	auditor_signature_placeholder := field_bool(m, 'auditor_signature_placeholder')!
	return Audit{
		timestamp:                     timestamp
		auditor_signature_placeholder: auditor_signature_placeholder
	}
}

fn extract_note(m map[string]json2.Any, txt string) !ContractNote {
	document_type := field_str(m, 'document_type')!
	compliance := extract_compliance(nested_object(m, 'compliance')!)!
	metadata := extract_metadata(nested_object(m, 'metadata')!)!
	features := extract_features(nested_object(m, 'features')!)!
	client := extract_client(nested_object(m, 'client')!)!
	footer := extract_footer(nested_object(m, 'footer')!)!
	digital_signature := extract_digital_signature(nested_object(m, 'digital_signature')!)!
	mut risk := false
	trade_anys := array_field(m, 'trades')!
	mut trades := []Trade{cap: trade_anys.len}
	for trade_any in trade_anys {
		if trade_any is map[string]json2.Any {
			id, id_risk := field_u64(trade_any, 'id')!
			if id_risk {
				risk = true
			}
			time_s := field_str(trade_any, 'time')!
			symbol := field_str(trade_any, 'symbol')!
			isin := field_str(trade_any, 'isin')!
			action := field_str(trade_any, 'action')!
			qty, qty_risk := field_u64(trade_any, 'qty')!
			if qty_risk {
				risk = true
			}
			price := field_f64(trade_any, 'price')!
			total := field_f64(trade_any, 'total')!
			currency := field_str(trade_any, 'currency')!
			trades << Trade{
				id:       id
				time:     time_s
				symbol:   symbol
				isin:     isin
				action:   action
				qty:      qty
				price:    price
				total:    total
				currency: currency
			}
			continue
		}
		return error('trades must contain only objects')
	}
	financials := extract_financials(nested_object(m, 'financials')!)!
	summary := extract_summary(nested_object(m, 'summary')!)!
	compliance_audit := extract_audit(nested_object(m, 'compliance_audit')!)!
	if risk {
		// A u64 field reached 2^53, where the f64 tree may have
		// rounded it. Validation above has already rejected every
		// wrong-typed value, so the generic decoder's leniency is
		// unreachable here; it re-reads the exact integer text.
		return json2.decode[ContractNote](txt, json2.DecoderOptions{})!
	}
	return ContractNote{
		document_type:     document_type
		compliance:        compliance
		metadata:          metadata
		features:          features
		client:            client
		footer:            footer
		digital_signature: digital_signature
		trades:            trades
		financials:        financials
		summary:           summary
		compliance_audit:  compliance_audit
	}
}

// load_note reads a JSON file and decodes it into a ContractNote.
pub fn load_note(path string) !ContractNote {
	txt := os.read_file(path)!
	return note_from_json(txt)!
}

// Deterministic splitmix64 RNG for expand_trades. Blood only specifies a
// `seeded` generator with `below(n)` in [0, n) and `unit()` in [0, 1);
// its exact stream is not part of the contract, so the concrete values
// generated here may differ from Blood's for the same seed. Within this
// implementation expansion is fully reproducible for a given seed.
struct ModelRng {
mut:
	state u64
}

fn (mut r ModelRng) next_u64() u64 {
	r.state += 0x9E3779B97F4A7C15
	mut z := r.state
	z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9
	z = (z ^ (z >> 27)) * 0x94D049BB133111EB
	return z ^ (z >> 31)
}

fn (mut r ModelRng) below(n u64) u64 {
	if n == 0 {
		return 0
	}
	return r.next_u64() % n
}

fn (mut r ModelRng) unit() f64 {
	// Top 53 bits scaled into [0, 1).
	return f64(r.next_u64() >> 11) * (1.0 / 9007199254740992.0)
}

// The symbol literals below need no interning table: V string literals
// share storage, so every generated trade with the same index carries
// the same string header, and strings are immutable.
fn expand_symbol(idx u64) string {
	match idx {
		0 { return 'RELIANCE' }
		1 { return 'TCS' }
		2 { return 'INFY' }
		3 { return 'HDFCBANK' }
		4 { return 'TATASTEEL' }
		5 { return 'ICICIBANK' }
		6 { return 'SBIN' }
		7 { return 'WIPRO' }
		8 { return 'BHARTIARTL' }
		9 { return 'LT' }
		10 { return 'NIFTY24FEB22000CE' }
		11 { return 'NIFTY24FEB22000PE' }
		12 { return 'BANKNIFTY24FEB46000CE' }
		13 { return 'BANKNIFTY24FEB46000PE' }
		14 { return 'AXISBANK' }
		15 { return 'KOTAKBANK' }
		16 { return 'MARUTI' }
		17 { return 'TITAN' }
		18 { return 'ADANIENT' }
		else { return 'BAJFINANCE' }
	}
}

// append_u64 appends the decimal form of v to b directly, with no
// intermediate string allocation. Digits are produced reversed into
// a fixed stack scratch (20 digits cover any u64), then appended.
fn append_u64(mut b []u8, v u64) {
	if v == 0 {
		b << u8(48)
		return
	}
	mut rev := [20]u8{}
	mut n := 0
	mut w := v
	for w > 0 {
		rev[n] = u8(48) + u8(w % 10)
		n++
		w /= 10
	}
	for i := n - 1; i >= 0; i-- {
		b << rev[i]
	}
}

// append_pad2 appends v zero-padded to at least two digits: a leading
// '0' below 10, plain decimal otherwise (values >= 100 keep all digits).
fn append_pad2(mut b []u8, v u64) {
	if v < 10 {
		b << u8(48)
	}
	append_u64(mut b, v)
}

// expand_trades replaces the trade list with `count` generated trades.
pub fn expand_trades(mut n ContractNote, count u64, seed i64) {
	if count == 0 {
		return
	}
	// Inline note_kind's classification: expand only needs the
	// active/retail distinction and should not depend on it.
	is_active := n.document_type == 'contract_note_active'
	is_retail := !is_active && n.document_type != 'contract_note_hft'
	if is_retail && n.trades.len > 0 && count <= u64(n.trades.len) {
		return
	}
	mut rng := ModelRng{
		state: u64(seed)
	}
	// Cap hint only: int(count) panics for count > i64 max (negative
	// cap) and a huge hint forces a giant up-front allocation. The
	// loop below still produces exactly count trades when count is
	// achievable; absurd counts remain caller-requested work.
	cap_hint := if count <= 1000000 { int(count) } else { 0 }
	mut trades := []Trade{cap: cap_hint}
	mut hour := u64(9)
	mut min := u64(15)
	mut sec := u64(0)
	// Turnover accumulates in generation order, exactly as the
	// previous second pass over the finished list summed it.
	mut turnover := 0.0
	for i := u64(0); i < count; i++ {
		sym := expand_symbol(rng.below(20))
		mut action := 'BUY'
		if rng.below(2) == 1 {
			action = 'SELL'
		}
		qty := (rng.below(50) + 1) * 10
		raw_price := 100.0 + rng.unit() * 3400.0
		cents := i64(math.trunc(raw_price * 100.0))
		price := f64(cents) / 100.0
		total := f64(qty) * price
		turnover += total
		// HH:MM:SS built bytewise: the previous pad2+interpolation
		// form allocated three temporary strings per trade before
		// the final one; this allocates the scratch (cap 8 covers
		// HH:MM:SS) plus the one string copy.
		mut tb := []u8{cap: 8}
		append_pad2(mut tb, hour)
		tb << u8(58)
		append_pad2(mut tb, min)
		tb << u8(58)
		append_pad2(mut tb, sec)
		time_str := tb.bytestr()
		sec++
		if sec >= 60 {
			sec = 0
			min++
		}
		if min >= 60 {
			min = 0
			hour++
		}
		trades << Trade{
			id:       i + 1
			time:     time_str
			symbol:   sym
			isin:     ''
			action:   action
			qty:      qty
			price:    price
			total:    total
			currency: ''
		}
	}
	n.trades = trades
	has_summary := n.summary.total_turnover != 0.0 || n.summary.brokerage != 0.0
		|| n.summary.regulatory_charges != 0.0
	if is_active || has_summary {
		n.summary.total_turnover = turnover
		if n.summary.brokerage == 0.0 {
			n.summary.brokerage = 20.0
		}
		if n.summary.regulatory_charges == 0.0 {
			n.summary.regulatory_charges = 150.0
		}
	}
}

// clone_note returns a deep copy of a ContractNote.
pub fn clone_note(n ContractNote) ContractNote {
	// Deep copy: strings are immutable and sharing their headers is
	// safe, but every array (keywords, trades) gets its own storage
	// and every trade element its own value copy, so mutating the
	// clone can never alias the original. The bulk array clone
	// replaces the previous field-by-field rebuild of each trade.
	return ContractNote{
		document_type:     n.document_type
		compliance:        n.compliance
		metadata:          Metadata{
			title:    n.metadata.title
			author:   n.metadata.author
			subject:  n.metadata.subject
			keywords: n.metadata.keywords.clone()
		}
		features:          n.features
		client:            n.client
		footer:            n.footer
		digital_signature: n.digital_signature
		trades:            n.trades.clone()
		financials:        n.financials
		summary:           n.summary
		compliance_audit:  n.compliance_audit
	}
}

// money formats a rupee amount with two decimal places. Non-finite
// amounts format as zero and huge magnitudes saturate at 9e16, keeping
// the i64(v * 100) cast in range (see fmt_num in write.v).
pub fn money(v f64) string {
	mut amt := v
	if math.is_nan(amt) {
		amt = 0.0
	} else if amt > 90000000000000000.0 {
		amt = 90000000000000000.0
	} else if amt < -90000000000000000.0 {
		amt = -90000000000000000.0
	}
	cents_total := i64(math.round(amt * 100.0))
	neg := cents_total < 0 || (v < 0.0 && cents_total == 0)
	mut a := u64(cents_total)
	if cents_total < 0 {
		a = u64(-cents_total)
	}
	whole := a / 100
	frac := a % 100
	// One byte buffer instead of nested interpolation (which built a
	// temporary frac string and temporary whole digits before the
	// final string): 'Rs.' + whole digits + '.' + two frac digits.
	// Cap 24 covers the saturated maximum: 'Rs.-' + 17 digits + '.' +
	// 2 digits; the buffer grows if a value ever needs more.
	mut buf := []u8{cap: 24}
	buf << `R`
	buf << `s`
	buf << `.`
	if neg {
		buf << `-`
	}
	append_u64(mut buf, whole)
	buf << `.`
	buf << u8(48) + u8(frac / 10)
	buf << u8(48) + u8(frac % 10)
	return buf.bytestr()
}

// note_kind classifies a note as active, hft or retail.
pub fn note_kind(n ContractNote) string {
	if n.document_type == 'contract_note_active' {
		return 'active'
	}
	if n.document_type == 'contract_note_hft' {
		return 'hft'
	}
	return 'retail'
}
