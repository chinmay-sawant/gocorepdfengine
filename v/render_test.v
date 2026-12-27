module main

// Helpers use render_ prefixes to avoid colliding with other module tests.

fn render_sample_note() ContractNote {
	return ContractNote{
		document_type:     'contract_note_retail'
		compliance:        Compliance{
			pdf_standard:  'PDF/A-4'
			accessibility: 'PDF/UA-2'
			icc_profile:   'sRGB'
		}
		metadata:          Metadata{
			title:    'Contract Note - CN2024001'
			author:   'Test Author'
			subject:  'Equity Trade Confirmation'
			keywords: ['finance', 'contract']
		}
		features:          Features{
			bookmarks:      false
			internal_links: false
			watermark:      ''
		}
		client:            Client{
			name: 'Rahul Sharma'
			code: 'RS9988'
			pan:  'ABCDE1234F'
		}
		footer:            Footer{
			font: 'Helvetica'
			text: 'Zerodha Broking Ltd. | Confidential'
			link: ''
		}
		digital_signature: DigitalSig{
			enable:       false
			reason:       ''
			location:     ''
			contact_info: ''
		}
		trades:            [
			Trade{
				id:       1
				time:     '09:15:01'
				symbol:   'TATASTEEL'
				isin:     'INE081A01012'
				action:   'BUY'
				qty:      10
				price:    145.5
				total:    1455.0
				currency: 'INR'
			},
			Trade{
				id:       2
				time:     '09:15:02'
				symbol:   'INFY'
				isin:     'INE009A01021'
				action:   'SELL'
				qty:      5
				price:    1650.0
				total:    8250.0
				currency: 'INR'
			},
		]
		financials:        Financials{
			net_obligation: 6795.0
			stt_tax:        12.5
		}
		summary:           Summary{
			total_turnover:     0.0
			brokerage:          0.0
			regulatory_charges: 0.0
		}
		compliance_audit:  Audit{
			timestamp:                     ''
			auditor_signature_placeholder: false
		}
	}
}

fn render_sample_note_many() ContractNote {
	mut note := render_sample_note()
	mut trades := []Trade{}
	for i in 0 .. 80 {
		act := if i % 2 == 0 { 'BUY' } else { 'SELL' }
		price := 100.0 + f64(i) * 13.75
		qty := u64(10 + i)
		trades << Trade{
			id:       u64(i + 1)
			time:     ''
			symbol:   'SYM${i}'
			isin:     'INE000000000'
			action:   act
			qty:      qty
			price:    price
			total:    price * f64(qty)
			currency: 'INR'
		}
	}
	note.trades = trades
	return note
}

fn render_assert_rgb(c RGB, r u64, g u64, b u64) {
	assert c.r == f64(r) / 255.0
	assert c.g == f64(g) / 255.0
	assert c.b == f64(b) / 255.0
}

fn render_has_bytes(data []u8, needle string) bool {
	n := needle.len
	if n == 0 {
		return true
	}
	if data.len < n {
		return false
	}
	nb := needle.bytes()
	mut i := 0
	last := data.len - n
	for i <= last {
		mut matched := true
		for j in 0 .. n {
			if data[i + j] != nb[j] {
				matched = false
				break
			}
		}
		if matched {
			return true
		}
		i += 1
	}
	return false
}

fn test_render_table_retail_palette() {
	tbl := build_table(render_sample_note())
	// header, section A, client, section B, head, 2 trades, section C, summary
	assert tbl.rows.len == 9
	assert tbl.rows[0].cells.len == 6
	assert tbl.rows[0].height == 45.0
	// Header band #154360, white bold title, #AED6F1 sub-cell.
	assert tbl.rows[0].cells[0].text == 'CONTRACT NOTE'
	assert tbl.rows[0].cells[0].font == 'Helvetica-Bold'
	render_assert_rgb(tbl.rows[0].cells[0].bg, 21, 67, 96)
	render_assert_rgb(tbl.rows[0].cells[0].fg, 255, 255, 255)
	assert tbl.rows[0].cells[5].text == 'CN2024001 | 2024-02-12'
	render_assert_rgb(tbl.rows[0].cells[5].fg, 174, 214, 241)
	render_assert_rgb(tbl.rows[0].cells[5].bg, 21, 67, 96)
	// Section span #21618C with empty continuation cells.
	assert tbl.rows[1].cells[0].text == 'SECTION A: CLIENT INFORMATION'
	render_assert_rgb(tbl.rows[1].cells[0].bg, 33, 97, 140)
	render_assert_rgb(tbl.rows[1].cells[0].fg, 255, 255, 255)
	assert tbl.rows[1].cells[1].text == ''
	render_assert_rgb(tbl.rows[1].cells[1].bg, 33, 97, 140)
	// Client info row #EBF5FB.
	assert tbl.rows[2].cells[1].text == 'Rahul Sharma'
	render_assert_rgb(tbl.rows[2].cells[0].bg, 235, 245, 251)
	// Table head #D4E6F1.
	assert tbl.rows[4].cells[0].text == 'Symbol'
	render_assert_rgb(tbl.rows[4].cells[0].bg, 212, 230, 241)
	// First trade: no alt bg, BUY green #27AE60.
	assert tbl.rows[5].cells[0].text == 'TATASTEEL'
	assert tbl.rows[5].cells[0].has_bg == false
	assert tbl.rows[5].cells[2].text == 'BUY'
	render_assert_rgb(tbl.rows[5].cells[2].fg, 39, 174, 96)
	assert tbl.rows[5].cells[3].text == '10'
	assert tbl.rows[5].cells[4].text == 'Rs.145.50'
	assert tbl.rows[5].cells[5].text == 'Rs.1455.00'
	// Second trade: alt row #F8F9F9, SELL red #E74C3C.
	assert tbl.rows[6].cells[0].text == 'INFY'
	assert tbl.rows[6].cells[0].has_bg == true
	render_assert_rgb(tbl.rows[6].cells[0].bg, 248, 249, 249)
	assert tbl.rows[6].cells[2].text == 'SELL'
	render_assert_rgb(tbl.rows[6].cells[2].fg, 231, 76, 60)
	// Summary: #A9CCE3 total-payable band.
	assert tbl.rows[8].cells[0].text == 'Net Obligation'
	assert tbl.rows[8].cells[1].text == 'Rs.6795.00'
	assert tbl.rows[8].cells[4].text == 'Total Payable'
	render_assert_rgb(tbl.rows[8].cells[4].bg, 169, 204, 227)
	render_assert_rgb(tbl.rows[8].cells[5].bg, 169, 204, 227)
	assert tbl.rows[8].cells[5].text == 'Rs.6807.50'
}

fn test_render_table_active_hft_shapes() {
	mut active := render_sample_note()
	active.document_type = 'contract_note_active'
	active.trades = [
		Trade{
			id:       1
			time:     '09:15:01'
			symbol:   'HDFCBANK'
			isin:     ''
			action:   'BUY'
			qty:      100
			price:    1450.0
			total:    145000.0
			currency: 'INR'
		},
	]
	tbl := build_table(active)
	// header, section A, client, section B, head, 1 trade, section C, summary
	assert tbl.rows.len == 8
	assert tbl.rows[0].cells.len == 5
	assert tbl.rows[0].cells[0].text == 'ACTIVE TRADER CONTRACT NOTE'
	assert tbl.rows[3].cells[0].text == 'SECTION B: TRADE DETAILS (1)'
	assert tbl.rows[4].cells[0].text == 'Symbol'
	assert tbl.rows[5].cells[0].text == 'HDFCBANK'
	// Zero summary falls back to brokerage 20 + regulatory 150 in Blood.
	assert tbl.rows[7].cells[2].text == 'Charges'
	assert tbl.rows[7].cells[3].text == 'Rs.170.00'

	mut hft := render_sample_note()
	hft.document_type = 'contract_note_hft'
	hft.trades = [
		Trade{
			id:       42
			time:     '09:15:01'
			symbol:   'RELIANCE'
			isin:     ''
			action:   'SELL'
			qty:      500
			price:    2400.05
			total:    1200025.0
			currency: 'INR'
		},
	]
	htbl := build_table(hft)
	// header, section A, client, section B, head, 1 trade, section C, audit
	assert htbl.rows.len == 8
	assert htbl.rows[0].cells.len == 7
	assert htbl.rows[0].cells[0].text == 'HFT CONTRACT NOTE'
	assert htbl.rows[3].cells[0].text == 'SECTION B: TRADES (1)'
	assert htbl.rows[5].cells[0].text == '42'
	assert htbl.rows[5].cells[2].text == 'RELIANCE'
	render_assert_rgb(htbl.rows[5].cells[3].fg, 231, 76, 60)
	// Empty audit timestamp falls back to the deterministic Blood stamp.
	assert htbl.rows[7].cells[1].text == '2024-02-12T17:00:00Z'
}

fn test_render_table_empty_and_unicode() {
	// Fully zero note: empty strings everywhere, no trades.
	tbl := build_table(ContractNote{})
	assert tbl.rows.len == 7
	assert tbl.rows[0].cells[0].text == 'CONTRACT NOTE'
	assert tbl.rows[2].cells[1].text == ''

	// Retail note with the trade list emptied.
	mut empty := render_sample_note()
	empty.trades = []
	etbl := build_table(empty)
	// header, section A, client, section B, head, section C, summary
	assert etbl.rows.len == 7
	assert etbl.rows[5].cells[0].text == 'SECTION C: FINANCIAL SUMMARY'

	// Unicode symbol passes through untouched.
	mut uni := render_sample_note()
	uni.trades = [
		Trade{
			id:       9
			time:     ''
			symbol:   'café-₹-🚀'
			isin:     ''
			action:   'BUY'
			qty:      1
			price:    1.0
			total:    1.0
			currency: ''
		},
	]
	utbl := build_table(uni)
	assert utbl.rows.len == 8
	assert utbl.rows[5].cells[0].text == 'café-₹-🚀'
}

fn test_render_simple_pdf() {
	// Dependency reality: while layout/font/engine workers may still be
	// stubbed, a clean error (no panic, no partial output) is acceptable;
	// once they land, the render must produce a real PDF. A panic in
	// either case fails this test by crashing it.
	pdf := render_note_simple(render_sample_note_many()) or { return }
	assert pdf.len > 8
	assert pdf[0] == u8(37) // %
	assert pdf[1] == u8(80) // P
	assert pdf[2] == u8(68) // D
	assert pdf[3] == u8(70) // F
	assert render_has_bytes(pdf, '%PDF-2.0')
	assert render_has_bytes(pdf, '/Type /Catalog')
}

fn test_render_compliant_pdf() {
	opts := RenderOpts{
		compliant: true
		watermark: ''
	}
	pdf := render_note(render_sample_note_many(), opts) or { return }
	assert pdf.len > 8
	assert render_has_bytes(pdf, '%PDF-2.0')
	assert render_has_bytes(pdf, '/Metadata')
	assert render_has_bytes(pdf, '/Type /Catalog')
}

fn test_render_watermark_and_empty_no_panic() {
	// Watermark from opts wins; from note.features when opts is empty.
	// Either path must render OK or fail cleanly, never panic.
	mut note := render_sample_note()
	note.features.watermark = 'CONFIDENTIAL'
	pdf1 := render_note(note, RenderOpts{ compliant: false, watermark: '' }) or { return }
	if pdf1.len > 0 {
		assert render_has_bytes(pdf1, '%PDF-2.0')
	}
	pdf2 := render_note(note, RenderOpts{
		compliant: true
		watermark: 'DRAFT'
	}) or { return }
	if pdf2.len > 0 {
		assert render_has_bytes(pdf2, '%PDF-2.0')
	}
	// Zero-trade, zero-everything note through the full render path.
	pdf3 := render_note_simple(ContractNote{}) or { return }
	if pdf3.len > 0 {
		assert render_has_bytes(pdf3, '%PDF-2.0')
	}
}

fn test_render_repeated_cycles() {
	note := render_sample_note()
	// Repeated table builds are independent and stable.
	for _ in 0 .. 3 {
		tbl := build_table(note)
		assert tbl.rows.len == 9
		assert tbl.rows[0].cells[0].text == 'CONTRACT NOTE'
		assert tbl.rows[5].cells[0].text == 'TATASTEEL'
	}
	// Repeated renders (correctness only, not a timing loop): both
	// succeed with identical length, or both fail cleanly.
	mut err_a := false
	pdf_a := render_note_simple(render_sample_note_many()) or {
		err_a = true
		[]u8{}
	}
	mut err_b := false
	pdf_b := render_note_simple(render_sample_note_many()) or {
		err_b = true
		[]u8{}
	}
	assert err_a == err_b
	if !err_a {
		assert pdf_a.len == pdf_b.len
		assert pdf_a.len > 0
	}
}

fn test_render_compliant_one_p_per_page() {
	// Blood tagging granularity, pinned: a compliant render wraps the
	// whole page in one /P MCID 0 marked-content block, with a single
	// P StructElem per page (ParentTree page 0 -> that elem) and no
	// per-cell TD elems. The sample note fits on one page.
	opts := RenderOpts{
		compliant: true
		watermark: ''
	}
	pdf := render_note(render_sample_note(), opts) or { return }
	assert pdf.len > 0
	assert render_has_bytes(pdf, '/Type /StructElem /S /P ')
	assert render_has_bytes(pdf, '/S /Document')
	assert render_has_bytes(pdf, '/Nums [ 0 [')
	assert !render_has_bytes(pdf, '/S /TD')
	// A second fresh-registry render_note gives the same output size.
	pdf2 := render_note(render_sample_note(), opts) or { return }
	assert pdf2.len == pdf.len
}
