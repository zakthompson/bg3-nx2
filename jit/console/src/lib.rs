//! The translator without an operating system: the same source files as on a computer, on `std/` in place of Rust's own.
//! `rt/` calls it when the console has no translation of the game yet.

#![no_std]

#[path = "../../src/abi.rs"]
pub mod abi;
#[path = "../../src/aot.rs"]
pub mod aot;
#[path = "../../src/arm64_asm.rs"]
pub mod arm64_asm;
#[path = "../../src/arm64_dynarec.rs"]
pub mod arm64_dynarec;
#[path = "../../src/bundle.rs"]
pub mod bundle;
#[path = "../../src/cpu.rs"]
pub mod cpu;
#[path = "../../src/decoder.rs"]
pub mod decoder;
#[path = "../../src/jump_tables.rs"]
pub mod jump_tables;
#[path = "../../src/lanes.rs"]
pub mod lanes;
#[path = "../../src/link.rs"]
pub mod link;
#[path = "../../src/lower.rs"]
pub mod lower;
#[path = "../../src/lower_ext.rs"]
pub mod lower_ext;
#[path = "../../src/nxi.rs"]
pub mod nxi;
#[path = "../../src/sha256.rs"]
pub mod sha256;
#[path = "../../src/trampolines.rs"]
pub mod trampolines;

/// The names some files know these by. The helpers themselves belong to the engine.
pub mod arena {
    pub use crate::abi::*;
}
pub mod memory {
    pub use crate::abi::{HelperId, HELPER_COUNT};
}
/// Nothing is translated to be run at once here.
pub(crate) fn is_guest_code_va(_: u64) -> bool {
    false
}
