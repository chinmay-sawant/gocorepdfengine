//! Zerodha domain JSON model (Blood `model.blood`).
//! Scaffold stub: port from the matching Blood module (see CONTRACT.md).

use crate::types::{CoreError, Result};
use serde::Deserialize;
use serde_json::Value;

#[derive(Debug, Clone, Default, Deserialize)]
pub struct Compliance {
    #[serde(default)]
    pub pdf_standard: String,
    #[serde(default)]
    pub accessibility: String,
    #[serde(default)]
    pub icc_profile: String,
}

#[derive(Debug, Clone, Default, Deserialize)]
pub struct Metadata {
    #[serde(default)]
    pub title: String,
    #[serde(default)]
    pub author: String,
    #[serde(default)]
    pub subject: String,
    #[serde(default)]
    pub keywords: Vec<String>,
}

#[derive(Debug, Clone, Default, Deserialize)]
pub struct Features {
    #[serde(default)]
    pub bookmarks: bool,
    #[serde(default)]
    pub internal_links: bool,
    #[serde(default)]
    pub watermark: String,
}

#[derive(Debug, Clone, Default, Deserialize)]
pub struct Client {
    #[serde(default)]
    pub name: String,
    #[serde(default)]
    pub code: String,
    #[serde(default)]
    pub pan: String,
}

#[derive(Debug, Clone, Default, Deserialize)]
pub struct Footer {
    #[serde(default)]
    pub font: String,
    #[serde(default)]
    pub text: String,
    #[serde(default)]
    pub link: String,
}

#[derive(Debug, Clone, Default, Deserialize)]
pub struct DigitalSig {
    #[serde(default)]
    pub enable: bool,
    #[serde(default)]
    pub reason: String,
    #[serde(default)]
    pub location: String,
    #[serde(default)]
    pub contact_info: String,
}

#[derive(Debug, Clone, Default, Deserialize)]
pub struct Trade {
    #[serde(default)]
    pub id: u64,
    #[serde(default)]
    pub time: String,
    #[serde(default)]
    pub symbol: String,
    #[serde(default)]
    pub isin: String,
    #[serde(default)]
    pub action: String,
    #[serde(default)]
    pub qty: u64,
    #[serde(default)]
    pub price: f64,
    #[serde(default)]
    pub total: f64,
    #[serde(default)]
    pub currency: String,
}

#[derive(Debug, Clone, Default, Deserialize)]
pub struct Financials {
    #[serde(default)]
    pub net_obligation: f64,
    #[serde(default)]
    pub stt_tax: f64,
}

#[derive(Debug, Clone, Default, Deserialize)]
pub struct Summary {
    #[serde(default)]
    pub total_turnover: f64,
    #[serde(default)]
    pub brokerage: f64,
    #[serde(default)]
    pub regulatory_charges: f64,
}

#[derive(Debug, Clone, Default, Deserialize)]
pub struct Audit {
    #[serde(default)]
    pub timestamp: String,
    #[serde(default)]
    pub auditor_signature_placeholder: bool,
}

#[derive(Debug, Clone, Default, Deserialize)]
pub struct ContractNote {
    #[serde(default)]
    pub document_type: String,
    #[serde(default)]
    pub compliance: Compliance,
    #[serde(default)]
    pub metadata: Metadata,
    #[serde(default)]
    pub features: Features,
    #[serde(default)]
    pub client: Client,
    #[serde(default)]
    pub footer: Footer,
    #[serde(default)]
    pub digital_signature: DigitalSig,
    #[serde(default)]
    pub trades: Vec<Trade>,
    #[serde(default)]
    pub financials: Financials,
    #[serde(default)]
    pub summary: Summary,
    #[serde(default)]
    pub compliance_audit: Audit,
}

fn parse_err(message: String) -> CoreError {
    CoreError::Parse(message)
}

/// Value at `key`, treating a missing key and an explicit JSON null
/// alike (both yield the zero default), mirroring Blood/V semantics.
fn present<'a>(parent: &'a Value, key: &str) -> Option<&'a Value> {
    match parent.get(key) {
        Some(Value::Null) | None => None,
        Some(v) => Some(v),
    }
}

/// Nested object block: missing/null -> `None` (all defaults),
/// a present non-object value is an error.
fn block<'a>(parent: &'a Value, key: &str) -> Result<Option<&'a Value>> {
    match present(parent, key) {
        None => Ok(None),
        Some(v @ Value::Object(_)) => Ok(Some(v)),
        Some(_) => Err(parse_err(format!("field `{key}` must be an object"))),
    }
}

fn field_str(parent: Option<&Value>, key: &str) -> Result<String> {
    let Some(obj) = parent else {
        return Ok(String::new());
    };
    if !obj.is_object() {
        return Err(parse_err(format!("field `{key}` parent must be an object")));
    }
    match present(obj, key) {
        None => Ok(String::new()),
        Some(Value::String(s)) => Ok(s.clone()),
        Some(_) => Err(parse_err(format!("field `{key}` must be a string"))),
    }
}

fn field_bool(parent: Option<&Value>, key: &str) -> Result<bool> {
    let Some(obj) = parent else {
        return Ok(false);
    };
    if !obj.is_object() {
        return Err(parse_err(format!("field `{key}` parent must be an object")));
    }
    match present(obj, key) {
        None => Ok(false),
        Some(Value::Bool(b)) => Ok(*b),
        Some(_) => Err(parse_err(format!("field `{key}` must be a boolean"))),
    }
}

fn field_f64(parent: Option<&Value>, key: &str) -> Result<f64> {
    let Some(obj) = parent else {
        return Ok(0.0);
    };
    if !obj.is_object() {
        return Err(parse_err(format!("field `{key}` parent must be an object")));
    }
    match present(obj, key) {
        None => Ok(0.0),
        Some(Value::Number(n)) => match n.as_f64() {
            Some(d) if d.is_finite() => Ok(d),
            _ => Err(parse_err(format!("field `{key}` must be a finite number"))),
        },
        Some(_) => Err(parse_err(format!("field `{key}` must be a number"))),
    }
}

fn field_u64(parent: Option<&Value>, key: &str) -> Result<u64> {
    let Some(obj) = parent else {
        return Ok(0);
    };
    if !obj.is_object() {
        return Err(parse_err(format!("field `{key}` parent must be an object")));
    }
    match present(obj, key) {
        None => Ok(0),
        Some(Value::Number(n)) => {
            // serde_json preserves plain integers up to u64::MAX exactly.
            if let Some(u) = n.as_u64() {
                return Ok(u);
            }
            // Exponent/fraction token forms (e.g. 1e3, 1.0): accept an
            // integral f64 within range, like C's field_u64. Negative,
            // non-integral, non-finite and >= 2^64 values are errors.
            match n.as_f64() {
                Some(d)
                    if d.is_finite()
                        && (0.0..18446744073709551616.0).contains(&d)
                        && d.trunc() == d =>
                {
                    Ok(d as u64)
                }
                _ => Err(parse_err(format!(
                    "field `{key}` must be an unsigned integer in range"
                ))),
            }
        }
        Some(_) => Err(parse_err(format!(
            "field `{key}` must be an unsigned integer"
        ))),
    }
}

fn parse_keywords(meta: Option<&Value>) -> Result<Vec<String>> {
    let Some(obj) = meta else {
        return Ok(Vec::new());
    };
    match present(obj, "keywords") {
        None => Ok(Vec::new()),
        Some(Value::Array(items)) => {
            let mut out = Vec::with_capacity(items.len());
            for item in items {
                match item {
                    Value::String(s) => out.push(s.clone()),
                    _ => {
                        return Err(parse_err(
                            "metadata.keywords must contain only strings".to_string(),
                        ));
                    }
                }
            }
            Ok(out)
        }
        Some(_) => Err(parse_err("field `keywords` must be an array".to_string())),
    }
}

fn parse_trades(root: &Value) -> Result<Vec<Trade>> {
    match present(root, "trades") {
        None => Ok(Vec::new()),
        Some(Value::Array(items)) => {
            let mut out = Vec::with_capacity(items.len());
            for el in items {
                if !el.is_object() {
                    return Err(parse_err("trades must contain only objects".to_string()));
                }
                out.push(Trade {
                    id: field_u64(Some(el), "id")?,
                    time: field_str(Some(el), "time")?,
                    symbol: field_str(Some(el), "symbol")?,
                    isin: field_str(Some(el), "isin")?,
                    action: field_str(Some(el), "action")?,
                    qty: field_u64(Some(el), "qty")?,
                    price: field_f64(Some(el), "price")?,
                    total: field_f64(Some(el), "total")?,
                    currency: field_str(Some(el), "currency")?,
                });
            }
            Ok(out)
        }
        Some(_) => Err(parse_err("field `trades` must be an array".to_string())),
    }
}

fn parse_compliance(root: &Value) -> Result<Compliance> {
    let b = block(root, "compliance")?;
    Ok(Compliance {
        pdf_standard: field_str(b, "pdf_standard")?,
        accessibility: field_str(b, "accessibility")?,
        icc_profile: field_str(b, "icc_profile")?,
    })
}

fn parse_metadata(root: &Value) -> Result<Metadata> {
    let b = block(root, "metadata")?;
    Ok(Metadata {
        title: field_str(b, "title")?,
        author: field_str(b, "author")?,
        subject: field_str(b, "subject")?,
        keywords: parse_keywords(b)?,
    })
}

fn parse_features(root: &Value) -> Result<Features> {
    let b = block(root, "features")?;
    Ok(Features {
        bookmarks: field_bool(b, "bookmarks")?,
        internal_links: field_bool(b, "internal_links")?,
        watermark: field_str(b, "watermark")?,
    })
}

fn parse_client(root: &Value) -> Result<Client> {
    let b = block(root, "client")?;
    Ok(Client {
        name: field_str(b, "name")?,
        code: field_str(b, "code")?,
        pan: field_str(b, "pan")?,
    })
}

fn parse_footer(root: &Value) -> Result<Footer> {
    let b = block(root, "footer")?;
    Ok(Footer {
        font: field_str(b, "font")?,
        text: field_str(b, "text")?,
        link: field_str(b, "link")?,
    })
}

fn parse_digital_sig(root: &Value) -> Result<DigitalSig> {
    let b = block(root, "digital_signature")?;
    Ok(DigitalSig {
        enable: field_bool(b, "enable")?,
        reason: field_str(b, "reason")?,
        location: field_str(b, "location")?,
        contact_info: field_str(b, "contact_info")?,
    })
}

fn parse_financials(root: &Value) -> Result<Financials> {
    let b = block(root, "financials")?;
    Ok(Financials {
        net_obligation: field_f64(b, "net_obligation")?,
        stt_tax: field_f64(b, "stt_tax")?,
    })
}

fn parse_summary(root: &Value) -> Result<Summary> {
    let b = block(root, "summary")?;
    Ok(Summary {
        total_turnover: field_f64(b, "total_turnover")?,
        brokerage: field_f64(b, "brokerage")?,
        regulatory_charges: field_f64(b, "regulatory_charges")?,
    })
}

fn parse_audit(root: &Value) -> Result<Audit> {
    let b = block(root, "compliance_audit")?;
    Ok(Audit {
        timestamp: field_str(b, "timestamp")?,
        auditor_signature_placeholder: field_bool(b, "auditor_signature_placeholder")?,
    })
}

/// Parse a contract note from JSON text via a `serde_json::Value`
/// tree with manual field extraction (Blood cursor semantics):
/// missing/null fields take zero defaults, present wrong-typed
/// values are errors, and plain integers up to `u64::MAX` are exact.
pub fn note_from_json(text: &str) -> Result<ContractNote> {
    let root: Value = serde_json::from_str(text).map_err(|e| CoreError::Parse(e.to_string()))?;
    if !root.is_object() {
        return Err(parse_err(
            "contract note JSON root must be an object".to_string(),
        ));
    }
    Ok(ContractNote {
        document_type: field_str(Some(&root), "document_type")?,
        compliance: parse_compliance(&root)?,
        metadata: parse_metadata(&root)?,
        features: parse_features(&root)?,
        client: parse_client(&root)?,
        footer: parse_footer(&root)?,
        digital_signature: parse_digital_sig(&root)?,
        trades: parse_trades(&root)?,
        financials: parse_financials(&root)?,
        summary: parse_summary(&root)?,
        compliance_audit: parse_audit(&root)?,
    })
}

pub fn load_note(path: &str) -> Result<ContractNote> {
    let text = std::fs::read_to_string(path)?;
    note_from_json(&text)
}

const EXPAND_SYMBOLS: [&str; 20] = [
    "RELIANCE",
    "TCS",
    "INFY",
    "HDFCBANK",
    "TATASTEEL",
    "ICICIBANK",
    "SBIN",
    "WIPRO",
    "BHARTIARTL",
    "LT",
    "NIFTY24FEB22000CE",
    "NIFTY24FEB22000PE",
    "BANKNIFTY24FEB46000CE",
    "BANKNIFTY24FEB46000PE",
    "AXISBANK",
    "KOTAKBANK",
    "MARUTI",
    "TITAN",
    "ADANIENT",
    "BAJFINANCE",
];

/// splitmix64 generator matching C `rng_next`/`rng_below`/`rng_unit`
/// exactly, so seeded expansions reproduce C's golden values.
struct SplitMix64 {
    state: u64,
}

impl SplitMix64 {
    fn next_u64(&mut self) -> u64 {
        self.state = self.state.wrapping_add(0x9e3779b97f4a7c15);
        let mut z = self.state;
        z = (z ^ (z >> 30)).wrapping_mul(0xbf58476d1ce4e5b9);
        z = (z ^ (z >> 27)).wrapping_mul(0x94d049bb133111eb);
        z ^ (z >> 31)
    }

    fn below(&mut self, n: u64) -> u64 {
        if n == 0 {
            0
        } else {
            self.next_u64() % n
        }
    }

    fn unit(&mut self) -> f64 {
        (self.next_u64() >> 11) as f64 * (1.0 / 9007199254740992.0)
    }
}

/// Append a decimal u64 to `s` without allocating (stack-buffer digits;
/// avoids `fmt` machinery in the per-trade/per-money-cell hot loops).
fn push_u64_dec(s: &mut String, value: u64) {
    if value == 0 {
        s.push('0');
        return;
    }
    let mut buf = [0u8; 20];
    let mut i = buf.len();
    let mut v = value;
    while v > 0 {
        i -= 1;
        buf[i] = b'0' + (v % 10) as u8;
        v /= 10;
    }
    // Digits are ASCII by construction; the fallback is unreachable.
    if let Ok(digits) = std::str::from_utf8(&buf[i..]) {
        s.push_str(digits);
    }
}

/// Append `value` zero-padded to at least two digits (`{:02}` semantics).
fn push_pad2(s: &mut String, value: u64) {
    if value < 10 {
        s.push('0');
    }
    push_u64_dec(s, value);
}

pub fn expand_trades(note: &mut ContractNote, count: u64, seed: i64) {
    if count == 0 {
        return;
    }
    let kind = note_kind(note);
    let existing = u64::try_from(note.trades.len()).unwrap_or(u64::MAX);
    if kind == "retail" && !note.trades.is_empty() && count <= existing {
        return;
    }
    let has_summary = note.summary.total_turnover != 0.0
        || note.summary.brokerage != 0.0
        || note.summary.regulatory_charges != 0.0;
    let mut rng = SplitMix64 { state: seed as u64 };
    // Capacity hint only, capped so an absurd count cannot force a
    // giant up-front allocation; the loop still runs `count` times.
    let cap_hint = usize::try_from(count).unwrap_or(usize::MAX).min(1_000_000);
    let mut trades: Vec<Trade> = Vec::with_capacity(cap_hint);
    let mut hour: u64 = 9;
    let mut min: u64 = 15;
    let mut sec: u64 = 0;
    let mut turnover: f64 = 0.0;
    for i in 0..count {
        // RNG call order per trade, matching C: below(20) symbol,
        // below(2) action, below(50) qty, unit() price.
        let sym_idx = rng.below(20);
        let action = if rng.below(2) == 1 { "SELL" } else { "BUY" };
        let qty = (rng.below(50) + 1) * 10;
        let raw_price = 100.0 + rng.unit() * 3400.0;
        let cents = (raw_price * 100.0).trunc() as i64;
        let price = cents as f64 / 100.0;
        let total = qty as f64 * price;
        let mut time_str = String::with_capacity(8);
        push_pad2(&mut time_str, hour);
        time_str.push(':');
        push_pad2(&mut time_str, min);
        time_str.push(':');
        push_pad2(&mut time_str, sec);
        sec += 1;
        if sec >= 60 {
            sec = 0;
            min += 1;
        }
        if min >= 60 {
            min = 0;
            hour += 1;
        }
        let symbol = EXPAND_SYMBOLS
            .get(usize::try_from(sym_idx).unwrap_or(usize::MAX))
            .copied()
            .unwrap_or("BAJFINANCE");
        // `.to_string()` allocates per trade (no interning); keeping
        // owned Strings per trade avoids any shared-mutation hazard.
        trades.push(Trade {
            id: i.wrapping_add(1),
            time: time_str,
            symbol: symbol.to_string(),
            isin: String::new(),
            action: action.to_string(),
            qty,
            price,
            total,
            currency: String::new(),
        });
        turnover += total;
    }
    note.trades = trades;
    if kind == "active" || has_summary {
        note.summary.total_turnover = turnover;
        if note.summary.brokerage == 0.0 {
            note.summary.brokerage = 20.0;
        }
        if note.summary.regulatory_charges == 0.0 {
            note.summary.regulatory_charges = 150.0;
        }
    }
}

pub fn clone_note(note: &ContractNote) -> ContractNote {
    note.clone()
}

/// Format a rupee amount as `Rs.<whole>.<two-digit frac>` from
/// `round(v * 100)` cents. Blood/C agree on every finite in-range
/// value, including `Rs.-0.00` for tiny negatives. The `String`
/// return cannot report C's `ERR_RANGE` for non-finite/huge input,
/// so those follow V: NaN formats as zero and magnitudes saturate
/// at 9e16.
pub fn money(v: f64) -> String {
    let mut amt = v;
    if amt.is_nan() {
        amt = 0.0;
    }
    amt = amt.clamp(-9.0e16, 9.0e16);
    let cents_total = (amt * 100.0).round() as i64;
    let neg = cents_total < 0 || (v < 0.0 && cents_total == 0);
    let a = cents_total.unsigned_abs();
    let whole = a / 100;
    let frac = a % 100;
    // Single pre-sized allocation, hand-rolled digits (frac < 100, so
    // both digit bytes are in '0'..='9' by construction).
    let mut out = String::with_capacity(24);
    out.push_str("Rs.");
    if neg {
        out.push('-');
    }
    push_u64_dec(&mut out, whole);
    out.push('.');
    out.push((b'0' + (frac / 10) as u8) as char);
    out.push((b'0' + (frac % 10) as u8) as char);
    out
}

pub fn note_kind(note: &ContractNote) -> String {
    if note.document_type == "contract_note_active" {
        "active".to_string()
    } else if note.document_type == "contract_note_hft" {
        "hft".to_string()
    } else {
        "retail".to_string()
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::fs;

    fn sample_path(name: &str) -> String {
        format!(
            "{}/../sampledata/zerodha/{}",
            env!("CARGO_MANIFEST_DIR"),
            name
        )
    }

    fn load_sample(name: &str) -> ContractNote {
        load_note(&sample_path(name)).expect("sample parses")
    }

    fn expect_parse_err(json: &str) {
        assert!(
            note_from_json(json).is_err(),
            "expected parse error for: {json}"
        );
    }

    #[test]
    fn samples_parse_with_spot_fields() {
        let retail = load_sample("retail_investor.json");
        assert_eq!(retail.document_type, "contract_note_retail");
        assert_eq!(retail.metadata.title, "Contract Note - CN2024001");
        assert_eq!(retail.metadata.author, "GoPDFSUIT Engine");
        assert_eq!(retail.metadata.subject, "Equity Trade Confirmation");
        assert_eq!(retail.metadata.keywords.len(), 4);
        assert_eq!(retail.metadata.keywords[0], "finance");
        assert_eq!(retail.metadata.keywords[3], "legal");
        assert_eq!(retail.client.name, "Rahul Sharma");
        assert_eq!(retail.client.code, "RS9988");
        assert_eq!(retail.client.pan, "ABCDE1234F");
        assert_eq!(retail.footer.font, "Helvetica:8:000:center");
        assert_eq!(
            retail.footer.text,
            "Zerodha Broking Ltd. | Contract Note - CN2024001 | Confidential"
        );
        assert_eq!(retail.footer.link, "");
        assert_eq!(retail.compliance.pdf_standard, "PDF/A-4");
        assert_eq!(retail.compliance.accessibility, "PDF/UA-2");
        assert_eq!(retail.compliance.icc_profile, "sRGB_v4_ICC_preference.icc");
        assert!(retail.digital_signature.enable);
        assert_eq!(
            retail.digital_signature.reason,
            "I am the author of this document"
        );
        assert_eq!(retail.digital_signature.location, "Mumbai, India");
        assert_eq!(
            retail.digital_signature.contact_info,
            "compliance@brokerage.com"
        );
        assert_eq!(retail.trades.len(), 2);
        assert!(!retail.trades.is_empty());
        assert_eq!(retail.trades[0].id, 0);
        assert_eq!(retail.trades[0].time, "");
        assert_eq!(retail.trades[0].symbol, "TATASTEEL");
        assert_eq!(retail.trades[0].isin, "INE081A01012");
        assert_eq!(retail.trades[0].action, "BUY");
        assert_eq!(retail.trades[0].qty, 10);
        assert_eq!(retail.trades[0].price, 145.5);
        assert_eq!(retail.trades[0].total, 1455.0);
        assert_eq!(retail.trades[0].currency, "\u{20b9}");
        assert_eq!(retail.trades[1].symbol, "INFY");
        assert_eq!(retail.trades[1].action, "SELL");
        assert_eq!(retail.trades[1].qty, 5);
        assert_eq!(retail.trades[1].price, 1650.0);
        assert_eq!(retail.financials.net_obligation, 6795.0);
        assert_eq!(retail.financials.stt_tax, 12.5);
        assert!(!retail.features.bookmarks);
        assert!(!retail.features.internal_links);
        assert_eq!(retail.features.watermark, "");
        assert_eq!(retail.summary.total_turnover, 0.0);
        assert_eq!(retail.compliance_audit.timestamp, "");
        assert!(!retail.compliance_audit.auditor_signature_placeholder);
        assert_eq!(note_kind(&retail), "retail");

        let active = load_sample("active_trader.json");
        assert_eq!(active.document_type, "contract_note_active");
        assert_eq!(note_kind(&active), "active");
        assert_eq!(active.trades.len(), 4);
        assert!(!active.trades.is_empty());
        assert_eq!(active.features.watermark, "CONFIDENTIAL");
        assert!(active.features.bookmarks);
        assert!(active.features.internal_links);
        assert_eq!(active.client.name, "Priya Venkatesh");
        assert_eq!(active.client.code, "PV5544");
        assert_eq!(
            active.footer.text,
            "Zerodha Broking Ltd. | Active Trader Note | Confidential"
        );
        assert_eq!(active.metadata.title, "");
        assert_eq!(active.summary.total_turnover, 4500200.0);
        assert_eq!(active.summary.brokerage, 20.0);
        assert_eq!(active.summary.regulatory_charges, 150.0);

        let hft = load_sample("hft_algo.json");
        assert_eq!(hft.document_type, "contract_note_hft");
        assert_eq!(note_kind(&hft), "hft");
        assert_eq!(hft.trades.len(), 3);
        assert!(!hft.trades.is_empty());
        assert_eq!(hft.trades[0].id, 1);
        assert_eq!(hft.trades[0].time, "09:15:01");
        assert_eq!(hft.trades[2].id, 2000);
        assert_eq!(hft.compliance_audit.timestamp, "2024-02-12T17:00:00Z");
        assert!(hft.compliance_audit.auditor_signature_placeholder);
        assert_eq!(hft.summary.total_turnover, 0.0);
    }

    #[test]
    fn expand_counts_40_and_2000() {
        let mut active = load_sample("active_trader.json");
        expand_trades(&mut active, 40, 43);
        assert_eq!(active.trades.len(), 40);
        assert_eq!(active.trades[0].id, 1);
        assert_eq!(active.trades[0].time, "09:15:00");
        assert_eq!(active.trades[1].time, "09:15:01");
        assert_eq!(active.trades[39].id, 40);
        assert!(active.trades[0].qty > 0);
        assert!(active.trades[0].price >= 100.0 && active.trades[0].price < 3500.0);
        let turnover: f64 = active.trades.iter().map(|t| t.total).sum();
        assert_eq!(active.summary.total_turnover, turnover);
        assert!(active.summary.total_turnover > 0.0);
        assert_eq!(active.summary.brokerage, 20.0);
        assert_eq!(active.summary.regulatory_charges, 150.0);

        let mut hft = load_sample("hft_algo.json");
        expand_trades(&mut hft, 2000, 44);
        assert_eq!(hft.trades.len(), 2000);
        assert_eq!(hft.trades[1999].id, 2000);
        assert_eq!(hft.trades[1999].time, "09:48:19");
        // HFT sample carries no summary and is not active: untouched.
        assert_eq!(hft.summary.total_turnover, 0.0);
        assert_eq!(hft.summary.brokerage, 0.0);
        assert_eq!(hft.summary.regulatory_charges, 0.0);
    }

    #[test]
    fn expand_seed42_golden_matches_c() {
        // Golden values from c/tests/test_model.c (seed 42, 5 trades).
        let mut note = note_from_json(
            "{\"document_type\":\"contract_note_active\",\
             \"client\":{\"name\":\"Priya\",\"code\":\"PV1\",\"pan\":\"P1\"}}",
        )
        .expect("parses");
        expand_trades(&mut note, 5, 42);
        assert_eq!(note.trades.len(), 5);
        assert_eq!(note.trades[0].time, "09:15:00");
        assert_eq!(note.trades[0].symbol, "BANKNIFTY24FEB46000PE");
        assert_eq!(note.trades[0].action, "SELL");
        assert_eq!(note.trades[0].qty, 90);
        assert!((note.trades[0].price - 1270.24).abs() < 1e-9);
        assert!((note.trades[0].total - 114321.6).abs() < 1e-6);
        assert_eq!(note.trades[1].symbol, "NIFTY24FEB22000CE");
        assert_eq!(note.trades[1].action, "BUY");
        assert_eq!(note.trades[1].qty, 260);
        assert!((note.trades[1].price - 2822.14).abs() < 1e-9);
        assert_eq!(note.trades[2].symbol, "ICICIBANK");
        assert_eq!(note.trades[2].qty, 80);
        assert!((note.trades[2].price - 1776.16).abs() < 1e-9);
        assert_eq!(note.trades[3].symbol, "ADANIENT");
        assert_eq!(note.trades[3].action, "SELL");
        assert_eq!(note.trades[3].qty, 70);
        assert!((note.trades[3].price - 791.67).abs() < 1e-9);
        assert_eq!(note.trades[4].symbol, "LT");
        assert_eq!(note.trades[4].qty, 480);
        assert!((note.trades[4].price - 2442.41).abs() < 1e-9);
        assert!((note.summary.total_turnover - 2217944.5).abs() < 1e-6);
        assert_eq!(note.summary.brokerage, 20.0);
        assert_eq!(note.summary.regulatory_charges, 150.0);
    }

    #[test]
    fn expand_deterministic_and_retail_guard() {
        let base = note_from_json(
            "{\"document_type\":\"contract_note_active\",\
             \"client\":{\"name\":\"Priya\",\"code\":\"PV1\",\"pan\":\"P1\"},\
             \"trades\":[{\"symbol\":\"HDFCBANK\",\"action\":\"BUY\",\"qty\":100,\"price\":1450.0,\"total\":145000.0}]}",
        )
        .expect("parses");
        let mut a = clone_note(&base);
        let mut b = clone_note(&base);
        expand_trades(&mut a, 5, 42);
        expand_trades(&mut b, 5, 42);
        assert_eq!(a.trades.len(), 5);
        for i in [0usize, 4] {
            assert_eq!(a.trades[i].symbol, b.trades[i].symbol);
            assert_eq!(a.trades[i].action, b.trades[i].action);
            assert_eq!(a.trades[i].qty, b.trades[i].qty);
            assert_eq!(a.trades[i].price, b.trades[i].price);
            assert_eq!(a.trades[i].total, b.trades[i].total);
            assert_eq!(a.trades[i].time, b.trades[i].time);
        }
        assert_eq!(base.trades.len(), 1);
        assert!(a.summary.total_turnover > 0.0);
        assert_eq!(a.summary.brokerage, 20.0);
        assert_eq!(a.summary.regulatory_charges, 150.0);

        let mut retail = note_from_json(
            "{\"document_type\":\"contract_note_retail\",\
             \"trades\":[{\"symbol\":\"TATASTEEL\",\"action\":\"BUY\",\"qty\":10,\"price\":145.5,\"total\":1455.0},\
             {\"symbol\":\"INFY\",\"action\":\"SELL\",\"qty\":5,\"price\":1650.0,\"total\":8250.0}]}",
        )
        .expect("parses");
        expand_trades(&mut retail, 2, 42);
        assert_eq!(retail.trades.len(), 2);
        assert_eq!(retail.trades[0].symbol, "TATASTEEL");
        expand_trades(&mut retail, 0, 42);
        assert_eq!(retail.trades.len(), 2);
        assert_eq!(retail.trades[0].symbol, "TATASTEEL");
        expand_trades(&mut retail, 4, 42);
        assert_eq!(retail.trades.len(), 4);
        assert_eq!(retail.trades[0].id, 1);
        assert_eq!(retail.trades[0].time, "09:15:00");
    }

    #[test]
    fn clone_is_independent() {
        let orig = note_from_json(
            "{\"document_type\":\"contract_note_retail\",\
             \"metadata\":{\"title\":\"T\",\"keywords\":[\"finance\",\"contract\"]},\
             \"client\":{\"name\":\"Rahul Sharma\",\"code\":\"RS\",\"pan\":\"P\"},\
             \"footer\":{\"font\":\"F\",\"text\":\"foot text\"},\
             \"trades\":[{\"symbol\":\"TATASTEEL\",\"action\":\"BUY\",\"qty\":10,\"price\":145.5,\"total\":1455.0}]}",
        )
        .expect("parses");
        let mut clone = clone_note(&orig);
        clone.client.name = "Xahul Sharma".to_string();
        clone.footer.text = "F".to_string();
        clone.trades[0].symbol = "ZATASTEEL".to_string();
        clone.metadata.keywords[0] = "Zinance".to_string();
        assert_eq!(orig.client.name, "Rahul Sharma");
        assert_eq!(orig.footer.text, "foot text");
        assert_eq!(orig.trades[0].symbol, "TATASTEEL");
        assert_eq!(orig.metadata.keywords[0], "finance");
        assert_eq!(clone.metadata.keywords.len(), 2);
        assert_eq!(clone.trades.len(), 1);
        assert_eq!(clone.trades[0].qty, 10);
        assert_eq!(clone.trades[0].price, 145.5);

        // Cloning an expanded note: mutating one cloned trade's
        // strings must not reach the original or sibling trades.
        let mut expanded =
            note_from_json("{\"document_type\":\"contract_note_active\"}").expect("parses");
        expand_trades(&mut expanded, 500, 42);
        let mut expanded_clone = clone_note(&expanded);
        let first_symbol = expanded_clone.trades[0].symbol.clone();
        expanded_clone.trades[0].symbol = "ZZZZ".to_string();
        assert_eq!(expanded.trades[0].symbol, first_symbol);
        assert!(expanded_clone
            .trades
            .iter()
            .skip(1)
            .all(|t| t.symbol != "ZZZZ"));
        // Original stays usable after the clone is dropped.
        drop(expanded_clone);
        assert_eq!(expanded.trades[0].symbol, first_symbol);
    }

    #[test]
    fn money_cases() {
        // Cases from Blood model tests and c/tests/test_model.c.
        let cases: &[(f64, &str)] = &[
            (1455.0, "Rs.1455.00"),
            (12.5, "Rs.12.50"),
            (0.0, "Rs.0.00"),
            (6795.0, "Rs.6795.00"),
            (2400.05, "Rs.2400.05"),
            (8250.0, "Rs.8250.00"),
            (-3.5, "Rs.-3.50"),
            (-0.0, "Rs.0.00"),
            (-0.004, "Rs.-0.00"),
            (0.004, "Rs.0.00"),
            (-12.5, "Rs.-12.50"),
            (9.99, "Rs.9.99"),
            (1234.5, "Rs.1234.50"),
            (1000000.0, "Rs.1000000.00"),
            (0.005, "Rs.0.01"),
            (-0.005, "Rs.-0.01"),
            (9.999, "Rs.10.00"),
            (123456789.12, "Rs.123456789.12"),
            (9007199254740992.0, "Rs.9007199254740992.00"),
            (2.675, "Rs.2.68"),
            (1.005, "Rs.1.00"),
            (999999999999999.0, "Rs.999999999999999.04"),
            (-999999999999999.0, "Rs.-999999999999999.04"),
        ];
        for (value, expect) in cases {
            assert_eq!(money(*value), *expect, "money({value})");
        }
        // Non-finite / huge saturation follows V (C errors instead;
        // the String API here cannot fail).
        assert_eq!(money(f64::NAN), "Rs.0.00");
        assert_eq!(money(f64::INFINITY), "Rs.90000000000000000.00");
        assert_eq!(money(f64::NEG_INFINITY), "Rs.-90000000000000000.00");
        assert_eq!(money(1e30), "Rs.90000000000000000.00");
        assert_eq!(money(-1e30), "Rs.-90000000000000000.00");
    }

    #[test]
    fn defaults_nulls_and_kinds() {
        let note = note_from_json("{}").expect("parses");
        assert_eq!(note.document_type, "");
        assert_eq!(note.compliance.pdf_standard, "");
        assert_eq!(note.metadata.title, "");
        assert!(note.metadata.keywords.is_empty());
        assert!(!note.features.bookmarks);
        assert_eq!(note.client.name, "");
        assert_eq!(note.footer.text, "");
        assert!(!note.digital_signature.enable);
        assert!(note.trades.is_empty());
        assert_eq!(note.financials.net_obligation, 0.0);
        assert_eq!(note.summary.total_turnover, 0.0);
        assert_eq!(note.compliance_audit.timestamp, "");
        assert!(!note.compliance_audit.auditor_signature_placeholder);
        assert_eq!(note_kind(&note), "retail");

        // Explicit nulls take the same zero defaults (Blood/V).
        let note = note_from_json(
            "{\"document_type\":null,\"client\":null,\"trades\":null,\
             \"metadata\":{\"title\":null,\"keywords\":null},\
             \"features\":{\"bookmarks\":null},\
             \"financials\":{\"net_obligation\":null}}",
        )
        .expect("nulls default");
        assert_eq!(note.document_type, "");
        assert_eq!(note.client.name, "");
        assert!(note.trades.is_empty());
        assert_eq!(note.metadata.title, "");
        assert!(note.metadata.keywords.is_empty());
        assert!(!note.features.bookmarks);
        assert_eq!(note.financials.net_obligation, 0.0);

        for (doc, kind) in [
            ("contract_note_active", "active"),
            ("contract_note_hft", "hft"),
            ("contract_note_retail", "retail"),
            ("something_else", "retail"),
            ("", "retail"),
        ] {
            let note = note_from_json(&format!("{{\"document_type\":\"{doc}\"}}")).expect("parses");
            assert_eq!(note_kind(&note), kind);
        }
    }

    #[test]
    fn wrong_types_and_numbers_are_errors() {
        for json in [
            "",
            "   \n\t ",
            "[]",
            "123",
            "\"x\"",
            "null",
            "{}x",
            "{} {}",
            "{",
            "{\"document_type\":123}",
            "{\"trades\":{}}",
            "{\"trades\":[1]}",
            "{\"trades\":[null]}",
            "{\"metadata\":{\"keywords\":[\"a\",1]}}",
            "{\"metadata\":{\"keywords\":[null]}}",
            "{\"metadata\":{\"keywords\":\"finance\"}}",
            "{\"client\":{\"name\":true}}",
            "{\"client\":[]}",
            "{\"features\":{\"bookmarks\":\"yes\"}}",
            "{\"financials\":{\"net_obligation\":\"x\"}}",
            "{\"trades\":[{\"qty\":99999999999999999999999}]}",
            "{\"trades\":[{\"qty\":18446744073709551616}]}",
            "{\"trades\":[{\"qty\":-5}]}",
            "{\"trades\":[{\"qty\":1.5}]}",
            "{\"trades\":[{\"qty\":01}]}",
            "{\"trades\":[{\"qty\":1e999}]}",
            "{\"trades\":[{\"price\":\"12\"}]}",
            "{\"financials\":{\"net_obligation\":1e999}}",
            "{\"trades\":[{\"qty\":1,}]}",
            "{\"trades\":[{\"qty\":1}]}x",
            "{\"document_type\":\"bad\\x\"}",
        ] {
            expect_parse_err(json);
        }

        // Control character inside a string.
        expect_parse_err("{\"document_type\":\"a\u{1}b\"}");

        // Exact u64 resolutions a double cannot hold.
        let note = note_from_json("{\"trades\":[{\"qty\":18446744073709551615,\"price\":1}]}")
            .expect("u64 max parses");
        assert_eq!(note.trades.len(), 1);
        assert_eq!(note.trades[0].qty, u64::MAX);
        assert_eq!(note.trades[0].price, 1.0);

        // Exponent/integral float token forms are accepted for u64.
        let note = note_from_json("{\"trades\":[{\"qty\":1e3,\"price\":2.5e1}]}")
            .expect("exponent forms parse");
        assert_eq!(note.trades[0].qty, 1000);
        assert_eq!(note.trades[0].price, 25.0);

        // Deep nesting errors cleanly instead of overflowing.
        let deep = "{\"x\":".to_string() + &"[".repeat(200) + &"]".repeat(200) + "}";
        expect_parse_err(&deep);
        expect_parse_err(&"[".repeat(200));

        // Valid escapes, including a surrogate pair.
        let note = note_from_json(
            "{\"document_type\":\"A\\u20B9\\ud83d\\ude00\\nB\\\"\\\\\\/\\t\",\
             \"client\":{\"name\":\"X\"}}",
        )
        .expect("escapes parse");
        assert_eq!(note.document_type, "A\u{20b9}\u{1f600}\nB\"\\/\t");
        assert_eq!(note.client.name, "X");
    }

    #[test]
    fn missing_file_is_io_error() {
        match load_note(&sample_path("does_not_exist_12345.json")) {
            Err(CoreError::Io(_)) => {}
            other => panic!("expected Io error, got {other:?}"),
        }
    }

    #[test]
    fn mutation_loop_is_panic_free() {
        let text = fs::read_to_string(sample_path("retail_investor.json"))
            .expect("retail sample readable");
        let bytes = text.as_bytes();
        // Truncations at ~30 lengths: Ok or Err, never a panic.
        for k in 0..30usize {
            let cut = bytes.len() * k / 30;
            let snippet = String::from_utf8_lossy(&bytes[..cut]).into_owned();
            let _ = note_from_json(&snippet);
        }
        // Single-byte flips across strings, numbers and structure.
        const REPL: &[u8] = b"\"\\}9x\x01\xFF{,:e-";
        for iter in 0..180usize {
            let mut copy = bytes.to_vec();
            let pos = (iter * 131 + 17) % copy.len();
            copy[pos] = REPL[iter % REPL.len()];
            let mutated = String::from_utf8_lossy(&copy).into_owned();
            let _ = note_from_json(&mutated);
        }
        assert!(note_from_json(&"[".repeat(500)).is_err());
    }
}
