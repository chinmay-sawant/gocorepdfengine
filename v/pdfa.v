module main

// add_output_intent_obj adds a PDF/A OutputIntent pointing at icc_id.
pub fn add_output_intent_obj(mut d PdfDoc, icc_id u64) u64 {
	return add_obj(mut d, '/Type /OutputIntent /S /GTS_PDFA1 /OutputConditionIdentifier (sRGB IEC61966-2.1) /RegistryName (http://www.color.org) /Info (sRGB IEC61966-2.1) /DestOutputProfile ${icc_id} 0 R')
}

// output_intents_entry returns the catalog /OutputIntents entry for oi.
pub fn output_intents_entry(oi u64) string {
	return '/OutputIntents [${oi} 0 R] '
}

// page_colorspace_extra returns the page /ColorSpace DefaultRGB/DefaultGray entry.
pub fn page_colorspace_extra(srgb u64, gray u64) string {
	return '/ColorSpace << /DefaultRGB [/ICCBased ${srgb} 0 R] /DefaultGray [/ICCBased ${gray} 0 R] >>'
}
