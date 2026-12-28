//! The file that `aot.rs` writes and `link.rs` and `cache.rs` read: a header, then one record per function or exception handler.

use crate::abi::HELPER_COUNT;
use crate::lower::CompiledCode;
use std::io::Write;
#[allow(unused_imports)] // where `std` is the console's, nothing comes by itself
use std::prelude::v1::*;

pub const CACHE_MAGIC: &[u8; 8] = b"BG3JIT01";
pub const CACHE_VERSION: u32 = 21; // 21: unaligned ordered accesses at the end of the function. 20: upper parts of XMM registers. 18: the check after calls. 17: exception handlers. 16: the lookup table size, which translated code has built in, doubled
pub const RECORD_MAGIC: u32 = 0x5245_4332; // "REC2"

pub const FLAG_EH: u32 = 4;
/// Not code but an exception handler: the function's first address and its end, then the offset in that function's code,
/// or `u32::MAX` if the handler has a record of its own as well.
pub const FLAG_PAD: u32 = 16;
pub const FLAG_DYNAREC: u32 = 8;

pub fn write_header(w: &mut impl Write, pe_size: u64) -> std::io::Result<()> {
    let mut hdr = [0u8; 24];
    hdr[0..8].copy_from_slice(CACHE_MAGIC);
    hdr[8..12].copy_from_slice(&CACHE_VERSION.to_le_bytes());
    hdr[12..16].copy_from_slice(&(HELPER_COUNT as u32).to_le_bytes());
    hdr[16..24].copy_from_slice(&pe_size.to_le_bytes());
    w.write_all(&hdr)
}

pub fn write_pad(w: &mut impl Write, pad: u64, lo: u64, hi: u64, off: Option<u32>) -> std::io::Result<()> {
    let mut bytes = Vec::with_capacity(20);
    bytes.extend_from_slice(&lo.to_le_bytes());
    bytes.extend_from_slice(&hi.to_le_bytes());
    bytes.extend_from_slice(&off.unwrap_or(u32::MAX).to_le_bytes());
    write_record(w, pad, FLAG_PAD, &CompiledCode { pads: Vec::new(), bytes, relocs: Vec::new(), direct_branches: Vec::new() })
}

pub fn write_record(
    w: &mut impl Write,
    va: u64,
    flags: u32,
    unpatched: &CompiledCode,
) -> std::io::Result<()> {
    let cap = 28
        + unpatched.relocs.len() * 8
        + unpatched.direct_branches.len() * 12
        + unpatched.bytes.len();
    let mut buf = Vec::with_capacity(cap);
    buf.extend_from_slice(&RECORD_MAGIC.to_le_bytes());
    buf.extend_from_slice(&va.to_le_bytes());
    buf.extend_from_slice(&flags.to_le_bytes());
    buf.extend_from_slice(&(unpatched.bytes.len() as u32).to_le_bytes());
    buf.extend_from_slice(&(unpatched.relocs.len() as u32).to_le_bytes());
    buf.extend_from_slice(&(unpatched.direct_branches.len() as u32).to_le_bytes());
    for &(off, id) in &unpatched.relocs {
        buf.extend_from_slice(&off.to_le_bytes());
        buf.extend_from_slice(&id.to_le_bytes());
        buf.extend_from_slice(&0u16.to_le_bytes());
    }
    for &(off, target_va, is_tail) in &unpatched.direct_branches {
        let off_kind = (off & 0x7FFF_FFFF) | if is_tail { 0x8000_0000 } else { 0 };
        buf.extend_from_slice(&off_kind.to_le_bytes());
        buf.extend_from_slice(&target_va.to_le_bytes());
    }
    buf.extend_from_slice(&unpatched.bytes);
    w.write_all(&buf)
}
