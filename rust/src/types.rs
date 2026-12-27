//! Modes, error type, and core value types (Blood `types.blood`).

use std::fmt;

pub type Result<T> = std::result::Result<T, CoreError>;

/// Every fallible library function returns `Result<_, CoreError>`.
/// Library code never panics on bad input, prints, or exits.
#[derive(Debug)]
pub enum CoreError {
    InvalidArgument(String),
    Io(std::io::Error),
    Parse(String),
    NotImplemented,
    Range(String),
}

impl fmt::Display for CoreError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            CoreError::InvalidArgument(s) => write!(f, "invalid argument: {s}"),
            CoreError::Io(e) => write!(f, "io error: {e}"),
            CoreError::Parse(s) => write!(f, "malformed input: {s}"),
            CoreError::NotImplemented => write!(f, "not implemented yet"),
            CoreError::Range(s) => write!(f, "value out of range: {s}"),
        }
    }
}

impl std::error::Error for CoreError {
    fn source(&self) -> Option<&(dyn std::error::Error + 'static)> {
        match self {
            CoreError::Io(e) => Some(e),
            _ => None,
        }
    }
}

impl From<std::io::Error> for CoreError {
    fn from(e: std::io::Error) -> Self {
        CoreError::Io(e)
    }
}

pub const MODE_PDF20: u32 = 1;
pub const MODE_PDFA4: u32 = 2;
pub const MODE_PDFUA2: u32 = 4;
pub const MODE_EMBED_FONTS: u32 = 8;

pub const ALIGN_LEFT: u64 = 0;
pub const ALIGN_CENTER: u64 = 1;
pub const ALIGN_RIGHT: u64 = 2;

#[derive(Debug, Clone, Copy, Default, PartialEq)]
pub struct Rgb {
    pub r: f64,
    pub g: f64,
    pub b: f64,
}

#[derive(Debug, Clone, Copy, Default, PartialEq)]
pub struct Point {
    pub x: f64,
    pub y: f64,
}

#[derive(Debug, Clone, Copy, Default, PartialEq)]
pub struct Rect {
    pub x: f64,
    pub y: f64,
    pub w: f64,
    pub h: f64,
}

/// One PDF object. `dict` is the dict INNER text WITHOUT the surrounding
/// `<< >>` and WITHOUT `/Length` (the doc assembler adds them). `stream`
/// holds RAW bytes; when `compress` is true the assembler zlib-deflates
/// it at level 1 and adds `/Filter /FlateDecode`.
#[derive(Debug, Clone)]
pub struct PdfObj {
    pub id: u64,
    pub dict: String,
    pub stream: Vec<u8>,
    pub is_stream: bool,
    pub compress: bool,
}

#[derive(Debug, Clone)]
pub struct PdfDoc {
    pub mode: u32,
    pub next_id: u64,
    pub catalog_id: u64,
    pub pages_id: u64,
    pub objects: Vec<PdfObj>,
}

#[derive(Debug, Clone)]
pub struct FontRes {
    pub name: String,
    pub obj: u64,
}

#[derive(Debug, Clone)]
pub struct ImageRes {
    pub name: String,
    pub obj: u64,
}

#[derive(Debug, Clone)]
pub struct PageSpec {
    pub w: f64,
    pub h: f64,
    pub content: Vec<u8>,
    pub fonts: Vec<FontRes>,
    pub images: Vec<ImageRes>,
    pub annots: Vec<u64>,
    pub struct_parents: i64,
    pub tabs_s: bool,
    pub colorspace_extra: String,
}

impl PageSpec {
    pub fn new(w: f64, h: f64) -> Self {
        PageSpec {
            w,
            h,
            content: Vec::new(),
            fonts: Vec::new(),
            images: Vec::new(),
            annots: Vec::new(),
            struct_parents: -1,
            tabs_s: false,
            colorspace_extra: String::new(),
        }
    }
}

pub fn font_res_clone(r: &FontRes) -> FontRes {
    r.clone()
}

pub fn font_res_vec_clone(rs: &[FontRes]) -> Vec<FontRes> {
    rs.to_vec()
}
