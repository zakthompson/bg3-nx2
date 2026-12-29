//! Translates the game's executables: finds the functions, compiles each, and writes a bundle (`bundle.rs`) for `link.rs`.
//! `bin/bg3_aot.rs` does it on a computer, `rt/` on the console.

use crate::arm64_dynarec;
use crate::bundle::{write_header, write_pad, write_record, FLAG_DYNAREC, FLAG_EH};
use crate::decoder::{decode_function, DecodedFunction, MappedPe};
use crate::jump_tables;
use crate::lower::{aarch64_android_isa, compile_function_for_isa, function_needs_arm_tso, CompiledCode};
#[cfg(not(feature = "console"))]
use crate::lower::compile_function;
use iced_x86::{Decoder, DecoderOptions, FlowControl, Mnemonic, OpKind};
use std::collections::BTreeSet;
use std::io::Write;
use std::panic::{catch_unwind, AssertUnwindSafe};
#[allow(unused_imports)]
use std::prelude::v1::*;
use std::sync::atomic::{AtomicBool, AtomicUsize, Ordering};
use std::sync::Mutex;

pub const BG3_BASE: u64 = 0x1_4000_0000;
pub const OSIRIS_BASE: u64 = 0x1_5000_0000;
pub const BINK_BASE: u64 = 0x1_5800_0000;

fn rd16(b: &[u8], o: usize) -> u16 {
    u16::from_le_bytes(b[o..o + 2].try_into().unwrap())
}
fn rd32(b: &[u8], o: usize) -> u32 {
    u32::from_le_bytes(b[o..o + 4].try_into().unwrap())
}
fn rd64(b: &[u8], o: usize) -> u64 {
    u64::from_le_bytes(b[o..o + 8].try_into().unwrap())
}

pub struct VirtualElf64 {
    name: String,
    image: Vec<u8>,
    base: u64,
    seeds: BTreeSet<u64>,
}

/// Map an ELF64 x86-64 binary's `PT_LOAD` segments identically to `runtime/src/elf_loader.c`.
pub fn map_elf64(name: &str, raw: &[u8], pref_base: u64) -> Result<VirtualElf64, String> {
    if raw.len() < 64 || &raw[0..4] != b"\x7fELF" || raw[4] != 2 || raw[5] != 1 {
        return Err(format!("{name}: not a valid 64-bit little-endian ELF"));
    }
    let e_machine = rd16(raw, 18);
    if e_machine != 62 {
        return Err(format!("{name}: expected EM_X86_64 (62), got {e_machine}"));
    }
    let e_entry = rd64(raw, 24);
    let e_phoff = rd64(raw, 32) as usize;
    let e_phentsize = rd16(raw, 54) as usize;
    let e_phnum = rd16(raw, 56) as usize;
    if e_phentsize < 56 || e_phoff.saturating_add(e_phnum.saturating_mul(e_phentsize)) > raw.len() {
        return Err(format!("{name}: truncated program headers"));
    }

    let mut min_va = u64::MAX;
    let mut max_va = 0u64;
    for i in 0..e_phnum {
        let po = e_phoff + i * e_phentsize;
        let p_type = rd32(raw, po);
        let p_vaddr = rd64(raw, po + 16);
        let p_memsz = rd64(raw, po + 40);
        if p_type == 1 && p_memsz > 0 {
            let lo = p_vaddr & !0xFFFu64;
            let hi = (p_vaddr.saturating_add(p_memsz).saturating_add(0xFFF)) & !0xFFFu64;
            min_va = min_va.min(lo);
            max_va = max_va.max(hi);
        }
    }
    if min_va >= max_va {
        return Err(format!("{name}: no PT_LOAD segments"));
    }
    let span = (max_va - min_va) as usize;
    if span > 1024 * 1024 * 1024 {
        return Err(format!("{name}: PT_LOAD span too large ({span} bytes)"));
    }
    let base = pref_base.wrapping_sub(min_va);
    let mut image = vec![0u8; span];

    let mut dyn_vaddr = 0u64;
    let mut dyn_memsz = 0u64;
    for i in 0..e_phnum {
        let po = e_phoff + i * e_phentsize;
        let p_type = rd32(raw, po);
        let p_offset = rd64(raw, po + 8) as usize;
        let p_vaddr = rd64(raw, po + 16);
        let p_filesz = rd64(raw, po + 32) as usize;
        let p_memsz = rd64(raw, po + 40);
        if p_type == 1 && p_filesz > 0 {
            let dst_off = p_vaddr.wrapping_sub(min_va) as usize;
            if dst_off < span && p_offset < raw.len() {
                let n = p_filesz.min(raw.len() - p_offset).min(span - dst_off);
                image[dst_off..dst_off + n].copy_from_slice(&raw[p_offset..p_offset + n]);
            }
        } else if p_type == 2 {
            dyn_vaddr = p_vaddr;
            dyn_memsz = p_memsz;
        }
    }

    let mut seeds = BTreeSet::new();
    if e_entry != 0 {
        seeds.insert(base.wrapping_add(e_entry));
    }

    // Parse PT_DYNAMIC for DT_INIT, DT_INIT_ARRAY, DT_SYMTAB, DT_HASH/DT_GNU_HASH exports.
    if dyn_vaddr != 0 && dyn_memsz >= 16 {
        let mut dt_init = 0u64;
        let mut dt_init_arr = 0u64;
        let mut dt_init_arr_sz = 0u64;
        let mut dt_symtab = 0u64;
        let mut dt_strtab = 0u64;
        let mut dt_hash = 0u64;
        let mut dt_rela = 0u64;
        let mut dt_relasz = 0u64;
        let mut pos = dyn_vaddr.wrapping_sub(min_va) as usize;
        let end = pos.saturating_add(dyn_memsz as usize).min(span);
        while pos + 16 <= end {
            let tag = rd64(&image, pos) as i64;
            let val = rd64(&image, pos + 8);
            pos += 16;
            match tag {
                0 => break,
                12 => dt_init = val,
                25 => dt_init_arr = val,
                27 => dt_init_arr_sz = val,
                6 => dt_symtab = val,
                5 => dt_strtab = val,
                4 => dt_hash = val,
                7 => dt_rela = val,
                8 => dt_relasz = val,
                _ => {}
            }
        }
        if dt_init != 0 {
            seeds.insert(base.wrapping_add(dt_init));
        }
        if dt_init_arr != 0 && dt_init_arr_sz >= 8 {
            let off = dt_init_arr.wrapping_sub(min_va) as usize;
            let cnt = (dt_init_arr_sz / 8) as usize;
            for i in 0..cnt {
                let o = off + i * 8;
                if o + 8 > span {
                    break;
                }
                let f = rd64(&image, o);
                if f != 0 && f != u64::MAX {
                    seeds.insert(if f >= base { f } else { base.wrapping_add(f) });
                }
            }
        }
        // Every address the loader writes into data (R_X86_64_RELATIVE); the ones that aren't code are dropped later.
        for i in 0..(dt_relasz / 24) as usize {
            let o = dt_rela.wrapping_sub(min_va) as usize + i * 24;
            if o + 24 <= span && rd32(&image, o + 8) == 8 {
                seeds.insert(base.wrapping_add(rd64(&image, o + 16)));
            }
        }
        // Scan dynamic symbols for defined STT_FUNC entries.
        if dt_symtab != 0 {
            let sym_off = dt_symtab.wrapping_sub(min_va) as usize;
            let mut nsyms = 0usize;
            if dt_hash != 0 {
                let ho = dt_hash.wrapping_sub(min_va) as usize;
                if ho + 8 <= span {
                    nsyms = rd32(&image, ho + 4) as usize;
                }
            } else if dt_strtab > dt_symtab {
                nsyms = ((dt_strtab - dt_symtab) / 24) as usize;
            }
            nsyms = nsyms.min(200_000);
            for i in 1..nsyms {
                let o = sym_off + i * 24;
                if o + 24 > span {
                    break;
                }
                let st_info = image[o + 4];
                let st_shndx = rd16(&image, o + 6);
                let st_value = rd64(&image, o + 8);
                if st_shndx != 0 && (st_info & 0x0f) == 2 && st_value != 0 {
                    seeds.insert(base.wrapping_add(st_value));
                }
            }
        }
    }

    Ok(VirtualElf64 {
        name: name.to_string(),
        image,
        base,
        seeds,
    })
}

/// Code outside `f` that it can reach or point to: calls, jumps that leave it, what follows its last instruction, and
/// addresses it takes.
fn code_references(pe: &MappedPe, f: &DecodedFunction, out: &mut BTreeSet<u64>) {
    let mut add = |va: u64| {
        if pe.contains_code(va) {
            out.insert(va);
        }
    };
    f.jump_tables.values().flat_map(|t| &t.targets).filter(|t| !f.instructions.contains_key(t)).for_each(|&t| add(t));
    for ins in f.instructions.values() {
        let near = ins.op_count() == 1 && matches!(ins.op0_kind(), OpKind::NearBranch64 | OpKind::NearBranch32);
        let flow = ins.flow_control();
        if near && (flow == FlowControl::Call || !f.instructions.contains_key(&ins.near_branch_target())) {
            add(ins.near_branch_target());
        }
        if ins.mnemonic() == Mnemonic::Lea && ins.is_ip_rel_memory_operand() {
            add(ins.ip_rel_memory_address());
        }
        let goes_on = matches!(flow, FlowControl::Next | FlowControl::Call | FlowControl::IndirectCall | FlowControl::ConditionalBranch);
        if goes_on && !f.instructions.contains_key(&ins.next_ip()) && !is_padding(pe, ins.next_ip()) {
            add(ins.next_ip());
        }
    }
}

/// The filler between functions, up to the next multiple of 16. It is what follows a call that never returns.
fn is_padding(pe: &MappedPe, mut va: u64) -> bool {
    let first = va;
    while va % 16 != 0 {
        let Some(bytes) = pe.slice_from(va, 15) else { return true };
        let ins = Decoder::with_ip(64, bytes, va, DecoderOptions::NONE).decode();
        match ins.mnemonic() {
            Mnemonic::Int3 => return true,
            Mnemonic::Nop => va = ins.next_ip(),
            _ => return false,
        }
    }
    va != first
}

pub struct AotStats {
    pub total_candidates: usize,
    pub compiled_dynarec: usize,
    pub compiled_cranelift: usize,
    pub decode_skipped: usize,
    pub compile_skipped: usize,
    pub panics_caught: usize,
    pub code_bytes: u64,
}

/// BG3_AOT_EXPLAIN=<address>: only say what becomes of the jump tables of the function there.
/// BG3_AOT_WHY=<file>: only say why the main generator can't do the functions whose addresses it lists.
#[cfg(not(feature = "console"))]
fn explain(pe: &MappedPe, referenced: &Vec<u64>) -> Result<bool, String> {
    if let Some(va) = std::env::var("BG3_AOT_EXPLAIN").ok().and_then(|v| u64::from_str_radix(v.trim_start_matches("0x"), 16).ok()) {
        if pe.contains_code(va) {
            let mut d = decode_function(pe, va, 0).map_err(|e| format!("{e:?}"))?;
            eprintln!("function 0x{va:x}, 0x{:x}..0x{:x}, {} instructions", d.bound_lo, d.bound_hi, d.instructions.len());
            let unknown = jump_tables::resolve(pe, &mut d, referenced, &|_| None);
            eprintln!("{:x?}\nnot worked out: {unknown:x?}; now {} instructions", d.jump_tables, d.instructions.len());
            std::process::exit(0);
        }
        return Ok(true);
    }
    let Some(list) = std::env::var("BG3_AOT_WHY").ok().and_then(|f| std::fs::read_to_string(f).ok()) else { return Ok(false) };
    for va in list.split_whitespace().filter_map(|v| u64::from_str_radix(v, 16).ok()).filter(|&va| pe.contains_code(va)) {
        let Ok(mut d) = decode_function(pe, va, 0) else { continue };
        jump_tables::resolve(pe, &mut d, referenced, &|_| None);
        if pe.landing_pads.contains_key(&va) {
            if crate::decoder::add_landing_pads(pe, &mut d).is_err() {
                d = decode_function(pe, va, 0).map_err(|e| format!("{e:?}"))?;
            }
            jump_tables::resolve(pe, &mut d, referenced, &|_| None);
        }
        println!("{va:x} {} {} {:?}", d.instructions.len(), pe.is_eh_entry(va), arm64_dynarec::why_not(&d));
    }
    Ok(true)
}

/// For who waits: how many functions are done. And to end it early, with an error.
pub static DONE: AtomicUsize = AtomicUsize::new(0);
pub static STOP: AtomicBool = AtomicBool::new(false);

/// Translates the modules and writes a bundle to `out`, which comes back with what was counted.
pub fn compile_modules_aot<W: Write + Send>(
    modules: &[VirtualElf64],
    out: W,
    use_aarch64: bool,
    use_dynarec: bool,
    jobs: usize,
) -> Result<(W, AotStats), String> {
    if modules.is_empty() {
        return Err("no ELF64 modules provided".into());
    }
    let main_span = modules[0].image.len() as u64;
    let writer = Mutex::new(out);
    write_header(&mut *writer.lock().unwrap(), main_span)
        .map_err(|e| format!("write header: {e}"))?;

    let nthreads = jobs.max(1);
    let isa = if use_aarch64 {
        Some(aarch64_android_isa())
    } else {
        None
    };

    let mut total_candidates = 0usize;
    let compiled_dynarec = AtomicUsize::new(0);
    let compiled_cranelift = AtomicUsize::new(0);
    let decode_skipped = AtomicUsize::new(0);
    let compile_skipped = AtomicUsize::new(0);
    let panics_caught = AtomicUsize::new(0);
    let code_bytes = AtomicUsize::new(0);
    let tables = AtomicUsize::new(0);
    let handlers = AtomicUsize::new(0);
    let guessed = AtomicUsize::new(0);
    let known_tables: Mutex<std::collections::HashMap<u64, jump_tables::JumpTable>> = Mutex::default();
    let unknown_tables: Mutex<std::collections::BTreeMap<u64, &str>> = Mutex::default();

    for m in modules {
        let pe = unsafe { MappedPe::from_memory(m.base, m.image.as_ptr(), m.image.len()) };

        let referenced = jump_tables::referenced(&pe);
        #[cfg(not(feature = "console"))]
        if explain(&pe, &referenced)? {
            continue;
        }
        let mut entries: BTreeSet<u64> = m
            .seeds
            .iter()
            .copied()
            .filter(|&va| pe.contains_code(va))
            .collect();
        for &(lo, _hi) in &pe.pdata {
            if pe.contains_code(lo) {
                entries.insert(lo);
            }
        }

        // Translate in rounds: each one adds the code that the functions of the last one refer to.
        let mut known = entries.clone();
        let mut targets: Vec<u64> = entries.into_iter().collect();
        let mut round = 1;
        while !targets.is_empty() {
            total_candidates += targets.len();
            eprintln!(
                "[bg3-aot] module={} round={round} base=0x{:x} span=0x{:x} code=0x{:x}..0x{:x} fdes={} targets={} target={} dynarec={} jobs={}",
                m.name,
                pe.base,
                pe.size,
                pe.code_lo,
                pe.code_hi,
                pe.pdata.len(),
                targets.len(),
                if use_aarch64 { "aarch64-linux-android" } else { "host" },
                use_aarch64 && use_dynarec,
                nthreads
            );

            let next_idx = AtomicUsize::new(0);
            let found: Mutex<BTreeSet<u64>> = Mutex::new(BTreeSet::new());
            std::thread::scope(|s| {
                for _ in 0..nthreads {
                    s.spawn(|| {
                        let mut refs = BTreeSet::new();
                        let mut batch: Vec<(u64, u32, CompiledCode)> = Vec::with_capacity(64);
                        loop {
                            let i = next_idx.fetch_add(1, Ordering::Relaxed);
                            if i >= targets.len() || STOP.load(Ordering::Relaxed) {
                                break;
                            }
                            let va = targets[i];
                            let has_eh = pe.is_eh_entry(va);
                            let res = catch_unwind(AssertUnwindSafe(|| {
                                let mut decoded = match decode_function(&pe, va, 0) {
                                    Ok(d) => d,
                                    Err(_) => return Ok(None),
                                };
                                let unknown = jump_tables::resolve(&pe, &mut decoded, &referenced, &|pc| known_tables.lock().unwrap().get(&pc).cloned());
                                if !decoded.jump_tables.is_empty() {
                                    known_tables.lock().unwrap().extend(decoded.jump_tables.iter().map(|(&pc, t)| (pc, t.clone())));
                                }
                                // Exception handlers come after the tables, whose analysis they would only blur.
                                if pe.landing_pads.contains_key(&va) {
                                    if crate::decoder::add_landing_pads(&pe, &mut decoded).is_err() {
                                        // Too large with them: they become functions by themselves.
                                        decoded = decode_function(&pe, va, 0).map_err(|_| ())?;
                                    }
                                    let unknown = jump_tables::resolve(&pe, &mut decoded, &referenced, &|pc| known_tables.lock().unwrap().get(&pc).cloned());
                                    known_tables.lock().unwrap().extend(decoded.jump_tables.iter().map(|(&pc, t)| (pc, t.clone())));
                                    unknown_tables.lock().unwrap().extend(unknown);
                                }
                                tables.fetch_add(decoded.jump_tables.len(), Ordering::Relaxed);
                                guessed.fetch_add(decoded.jump_tables.values().filter(|t| t.guessed).count(), Ordering::Relaxed);
                                unknown_tables.lock().unwrap().extend(unknown);
                                code_references(&pe, &decoded, &mut refs);
                                if use_aarch64 && use_dynarec && !has_eh {
                                    let needs_tso = function_needs_arm_tso(&decoded);
                                    if let Ok(Some(cc)) =
                                        arm64_dynarec::try_compile_dynarec(Some(&pe), &decoded, needs_tso)
                                    {
                                        return Ok(Some((cc, true)));
                                    }
                                }
                                if !decoded.jump_tables.is_empty() || !decoded.landing_pads.is_empty() {
                                    // Cranelift doesn't know about tables: there, each case is a function of its own.
                                    refs.extend(decoded.jump_tables.values().flat_map(|t| &t.targets));
                                    decoded = decode_function(&pe, va, 0).map_err(|_| ())?;
                                }
                                let cc = match isa {
                                    Some(target_isa) => {
                                        compile_function_for_isa(&decoded, 0, true, target_isa)
                                    }
                                    #[cfg(not(feature = "console"))]
                                    None => compile_function(&decoded, 0, true),
                                    #[cfg(feature = "console")]
                                    None => return Err(()),
                                };
                                match cc {
                                    Ok(c) => Ok(Some((c, false))),
                                    Err(_) => Err(()),
                                }
                            }));
                            match res {
                                Ok(Ok(Some((cc, is_dyn)))) => {
                                    let len = cc.bytes.len();
                                    let mut flags = 0u32;
                                    if has_eh {
                                        flags |= FLAG_EH;
                                    }
                                    if is_dyn {
                                        flags |= FLAG_DYNAREC;
                                        compiled_dynarec.fetch_add(1, Ordering::Relaxed);
                                    } else {
                                        compiled_cranelift.fetch_add(1, Ordering::Relaxed);
                                    }
                                    if let Some(pads) = pe.landing_pads.get(&va) {
                                        let hi = pe.pdata_range_for(va).unwrap().1;
                                        let mut w = writer.lock().unwrap();
                                        for &p in pads.iter().filter(|p| pe.contains_code(**p)) {
                                            let inside = cc.pads.iter().find(|q| q.0 == p).map(|q| q.1);
                                            if inside.is_none() {
                                                refs.insert(p);
                                            }
                                            handlers.fetch_add(1, Ordering::Relaxed);
                                            let _ = write_pad(&mut *w, p, va, hi, inside);
                                        }
                                    }
                                    batch.push((va, flags, cc));
                                    code_bytes.fetch_add(len, Ordering::Relaxed);
                                    DONE.fetch_add(1, Ordering::Relaxed);
                                    let done = compiled_dynarec.load(Ordering::Relaxed)
                                        + compiled_cranelift.load(Ordering::Relaxed);
                                    if done % 100_000 == 0 {
                                        eprintln!("[bg3-aot] progress: {done} functions compiled...");
                                    }
                                }
                                Ok(Ok(None)) => {
                                    decode_skipped.fetch_add(1, Ordering::Relaxed);
                                }
                                Ok(Err(())) => {
                                    eprintln!("[bg3-aot] SKIPPED the function at 0x{va:x}");
                                    compile_skipped.fetch_add(1, Ordering::Relaxed);
                                }
                                Err(_) => {
                                    eprintln!("[bg3-aot] FAILED on the function at 0x{va:x}");
                                    panics_caught.fetch_add(1, Ordering::Relaxed);
                                }
                            }
                            if batch.len() >= 64 {
                                let mut w = writer.lock().unwrap();
                                for (bva, bflags, bcc) in batch.drain(..) {
                                    let _ = write_record(&mut *w, bva, bflags, &bcc);
                                }
                            }
                        }
                        if !batch.is_empty() {
                            let mut w = writer.lock().unwrap();
                            for (bva, bflags, bcc) in batch.drain(..) {
                                let _ = write_record(&mut *w, bva, bflags, &bcc);
                            }
                        }
                        found.lock().unwrap().extend(refs);
                    });
                }
            });
            if STOP.load(Ordering::Relaxed) {
                return Err("stopped".into());
            }
            targets = found.into_inner().unwrap().into_iter().filter(|&va| known.insert(va)).collect();
            round += 1;
        }
    }

    let mut out = writer.into_inner().unwrap();
    out.flush().map_err(|e| format!("flush output: {e}"))?;

    eprintln!("[bg3-aot] {} exception handlers", handlers.into_inner());
    let unknown = unknown_tables.into_inner().unwrap();
    eprintln!("[bg3-aot] {} jump tables, {} of them with a guessed length; not worked out: {}", tables.into_inner(), guessed.into_inner(), unknown.len());
    for (va, why) in unknown {
        eprintln!("[bg3-aot]   jump at 0x{va:x}: {why}");
    }

    Ok((out, AotStats {
        total_candidates,
        compiled_dynarec: compiled_dynarec.load(Ordering::Relaxed),
        compiled_cranelift: compiled_cranelift.load(Ordering::Relaxed),
        decode_skipped: decode_skipped.load(Ordering::Relaxed),
        compile_skipped: compile_skipped.load(Ordering::Relaxed),
        panics_caught: panics_caught.load(Ordering::Relaxed),
        code_bytes: code_bytes.load(Ordering::Relaxed) as u64,
    }))
}

