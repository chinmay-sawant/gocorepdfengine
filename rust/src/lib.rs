//! corepdf — PDF 2.0 / PDF/A-4 / PDF/UA-2 engine (Rust port of the Blood engine).
//! Module layout mirrors `blood/*.blood` one file per module.

pub mod bench;
pub mod color;
pub mod content;
pub mod doc;
pub mod engine;
pub mod extra;
pub mod font;
pub mod image;
pub mod layout;
pub mod meta;
pub mod model;
pub mod page;
pub mod pdfa;
pub mod render;
pub mod structure;
pub mod types;
pub mod write;

pub use types::*;
