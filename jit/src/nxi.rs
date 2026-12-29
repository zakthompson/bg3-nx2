//! Layout of a linked image (`.nxi`), written by `bg3-link` and loaded by the console engine (`rt/`).
//!
//! `Header`, then `fn_count` × `FnEntry`, `reloc_count` × `Reloc`, `import_count` × `Import`, `pad_count` × `Pad`, then the code at the next
//! 64 KiB boundary. The 8 bytes before the code are the fingerprint of the translator that made it. Every branch inside the code is already linked. The code starts with `TRAMP_SIZE` bytes for the
//! engine's trampolines and `LATE_SLOTS` × `SLOT_SIZE` bytes for host functions registered at run time.

pub const MAGIC: [u8; 8] = *b"BG3NXI\0\0";
pub const VERSION: u32 = 4;
pub const TRAMP_SIZE: usize = 0x1_0000;
pub const LATE_SLOTS: usize = 2048;
/// Room for one import stub.
pub const SLOT_SIZE: usize = 128;
pub const FILE_ALIGN: usize = 0x1_0000;

#[repr(C)]
#[derive(Copy, Clone)]
pub struct Header {
    pub magic: [u8; 8],
    pub version: u32,
    /// `cache::CACHE_VERSION` of the translator that made the code.
    pub code_version: u32,
    pub helper_count: u32,
    pub fn_count: u32,
    pub reloc_count: u32,
    pub import_count: u32,
    pub code_offset: u64,
    pub code_size: u64,
    /// Memory span of the main executable, to reject an image made from another version of the game.
    pub main_span: u64,
    pub pad_count: u64,
}

/// A translated function. `tag` is one of `abi::TAG_*`, plus `CROWDED` if it starts less than 4 bytes after another one,
/// so that the map of entries has no room for it.
#[repr(C)]
#[derive(Copy, Clone)]
pub struct FnEntry {
    pub va: u64,
    pub off: u32,
    pub tag: u32,
}

/// An 8-byte slot in the code that takes the address of runtime helper `id`.
#[repr(C)]
#[derive(Copy, Clone)]
pub struct Reloc {
    pub off: u32,
    pub id: u32,
}

/// A stub for the game's import stub (PLT entry) at `plt_va`, which jumps to the address stored at `got_va`.
#[repr(C)]
#[derive(Copy, Clone)]
pub struct Import {
    pub plt_va: u64,
    pub got_va: u64,
    pub off: u32,
    pub reserved: u32,
}

/// An exception handler (`abi::LandingPad`), sorted by address. Addresses are relative to `PAD_BASE`.
#[repr(C)]
#[derive(Copy, Clone)]
pub struct Pad {
    pub va: u32,
    pub lo: u32,
    pub hi: u32,
    /// The code's offset, and in its low two bits the tag, or `PAD_INSIDE`.
    pub off: u32,
}
pub const CROWDED: u32 = 8;
pub const PAD_BASE: u64 = 0x1_4000_0000;
pub const PAD_INSIDE: u32 = 3;
