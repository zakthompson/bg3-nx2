//! Host AOT cross-compiler for Baldur's Gate 3 (Linux/Steam Deck ELF64 -> ARM64 AOT bundle).
//!
//! Reads the user's own PC ELF64 binaries (`bin/bg3`, `bin/libOsiris.so`, `bin/libBink2x64.so` —
//! read-only), maps `PT_LOAD` segments at their exact runtime fixed bases (`0x140000000`,
//! `0x150000000`, `0x158000000`), harvests all DWARF `.eh_frame` FDE functions + entry points +
//! `DT_INIT`/`DT_INIT_ARRAY` + exported `STT_FUNC` symbols + direct `CALL` leaf targets, compiles
//! them ahead-of-time in parallel via BG3's register-pinned ARM64 Dynarec (`v15`) with Cranelift
//! ARM64 fallback, and emits a `BG3JIT01` v15 `REC2` bundle linked into `libbg3port.so`
//! (`.rodata.aot_bundle`). At Android startup, `cache.rs` loads the bundle into a single VA-sorted
//! contiguous RX slab with full Pass-2 direct `BL`/`B` + ELF PLT chaining, while any unharvested
//! or dynamic target seamlessly falls back to on-device Lazy JIT.

use bg3jit::aot::{compile_modules_aot, map_elf64, AotStats, VirtualElf64, BG3_BASE, BINK_BASE, OSIRIS_BASE};
use bg3jit::arm64_dynarec;
use std::env;
use std::fs::{self, File};
use std::io::BufWriter;
use std::path::{Path, PathBuf};
use std::time::Instant;

fn to_file(modules: &[VirtualElf64], path: &Path, use_aarch64: bool, use_dynarec: bool, jobs: usize) -> Result<AotStats, String> {
    if let Some(parent) = path.parent() {
        fs::create_dir_all(parent).map_err(|e| format!("create output dir: {e}"))?;
    }
    let file = File::create(path).map_err(|e| format!("create {}: {e}", path.display()))?;
    compile_modules_aot(modules, BufWriter::with_capacity(4 * 1024 * 1024, file), use_aarch64, use_dynarec, jobs).map(|r| r.1)
}

fn usage() -> ! {
    eprintln!(
        "usage: bg3-aot <game-dir | bin-dir | bg3> <output.bin> [--target aarch64|host] [--jobs N] [--no-dynarec]"
    );
    std::process::exit(2);
}

fn main() {
    let args: Vec<String> = env::args().skip(1).collect();
    if args.len() < 2 {
        usage();
    }
    let input = PathBuf::from(&args[0]);
    let output = PathBuf::from(&args[1]);
    let mut use_aarch64 = true;
    let mut use_dynarec = true;
    let mut entry_map = true;
    let mut jobs = std::thread::available_parallelism()
        .map(|n| n.get())
        .unwrap_or(4);

    let mut i = 2;
    while i < args.len() {
        match args[i].as_str() {
            "--target" => {
                i += 1;
                let t = args.get(i).unwrap_or_else(|| usage());
                use_aarch64 = match t.as_str() {
                    "aarch64" | "arm64" => true,
                    "host" => false,
                    _ => usage(),
                };
            }
            "--jobs" => {
                i += 1;
                jobs = args
                    .get(i)
                    .and_then(|s| s.parse::<usize>().ok())
                    .unwrap_or_else(|| usage());
            }
            "--no-dynarec" => {
                use_dynarec = false;
            }
            // For running it with the translator's own engine, as tools/cpubench does.
            "--no-entry-map" => entry_map = false,
            _ => usage(),
        }
        i += 1;
    }

    arm64_dynarec::ENTRY_MAP.store(entry_map, std::sync::atomic::Ordering::Relaxed);

    let (bg3_path, bin_dir) = if input.is_file() {
        let dir = input.parent().unwrap_or_else(|| Path::new(".")).to_path_buf();
        (input.clone(), dir)
    } else if input.is_dir() {
        let direct = input.join("bg3");
        let sub_bin = input.join("bin").join("bg3");
        if direct.is_file() {
            (direct, input.clone())
        } else if sub_bin.is_file() {
            (sub_bin, input.join("bin"))
        } else {
            eprintln!("[bg3-aot] bin/bg3 not found in {}", input.display());
            std::process::exit(1);
        }
    } else {
        eprintln!("[bg3-aot] path does not exist: {}", input.display());
        std::process::exit(1);
    };

    let t0 = Instant::now();
    let bg3_raw = fs::read(&bg3_path).unwrap_or_else(|e| {
        eprintln!("[bg3-aot] failed to read {}: {e}", bg3_path.display());
        std::process::exit(1);
    });
    let mut modules = Vec::new();
    match map_elf64("bg3", &bg3_raw, BG3_BASE) {
        Ok(m) => modules.push(m),
        Err(e) => {
            eprintln!("[bg3-aot] error: {e}");
            std::process::exit(1);
        }
    }
    for &(dll, fixed_base) in &[("libOsiris.so", OSIRIS_BASE), ("libBink2x64.so", BINK_BASE)] {
        let p = bin_dir.join(dll);
        if p.is_file() {
            match fs::read(&p).and_then(|raw| {
                map_elf64(dll, &raw, fixed_base)
                    .map_err(|e| std::io::Error::new(std::io::ErrorKind::InvalidData, e))
            }) {
                Ok(m) => modules.push(m),
                Err(e) => eprintln!("[bg3-aot] warning: skipping {dll}: {e}"),
            }
        }
    }

    match to_file(&modules, &output, use_aarch64, use_dynarec, jobs) {
        Ok(st) => {
            let total_ok = st.compiled_dynarec + st.compiled_cranelift;
            let mut odd = std::mem::take(&mut *bg3jit::lanes::ODD.lock().unwrap());
            odd.sort_unstable();
            odd.dedup();
            eprintln!("[bg3-aot] XMM registers outside the calling convention: {} functions read some on entry, {} after a call",
                      odd.iter().filter(|o| !o.1).count(), odd.iter().filter(|o| o.1).count());
            for (va, call, lanes) in odd.iter().take(400) { eprintln!("[bg3-aot]   0x{va:x} {} {lanes:016x}", if *call { "after a call" } else { "on entry" }) }
            let out_len = fs::metadata(&output).map(|m| m.len()).unwrap_or(0);
            eprintln!(
                "[bg3-aot] done in {:.1}s: modules={} compiled={}/{} (dynarec={}, cranelift={}, decode_skip={}, compile_skip={}, panics={}) code={:.1} MiB bundle={:.1} MiB -> {}",
                t0.elapsed().as_secs_f64(),
                modules.len(),
                total_ok,
                st.total_candidates,
                st.compiled_dynarec,
                st.compiled_cranelift,
                st.decode_skipped,
                st.compile_skipped,
                st.panics_caught,
                st.code_bytes as f64 / (1024.0 * 1024.0),
                out_len as f64 / (1024.0 * 1024.0),
                output.display()
            );
            if total_ok == 0 {
                eprintln!("[bg3-aot] error: 0 functions compiled");
                std::process::exit(1);
            }
        }
        Err(e) => {
            eprintln!("[bg3-aot] error: {e}");
            std::process::exit(1);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use bg3jit::arena::{CodeTable, WxArena};
    use bg3jit::cache::load_bundles;

    fn wr16(b: &mut [u8], o: usize, v: u16) {
        b[o..o + 2].copy_from_slice(&v.to_le_bytes());
    }
    fn wr32(b: &mut [u8], o: usize, v: u32) {
        b[o..o + 4].copy_from_slice(&v.to_le_bytes());
    }
    fn wr64(b: &mut [u8], o: usize, v: u64) {
        b[o..o + 8].copy_from_slice(&v.to_le_bytes());
    }

    /// Build a minimal valid x86-64 ELF64 binary with one RX `PT_LOAD` segment containing two
    /// functions (`0x1000` calls `0x1020` via `CALL rel32`).
    fn synthetic_elf64() -> Vec<u8> {
        let mut raw = vec![0u8; 0x2000];
        // ELF64 header
        raw[0..4].copy_from_slice(b"\x7fELF");
        raw[4] = 2; // ELFCLASS64
        raw[5] = 1; // ELFDATA2LSB
        raw[6] = 1; // EV_CURRENT
        wr16(&mut raw, 16, 3); // ET_DYN (PIE)
        wr16(&mut raw, 18, 62); // EM_X86_64
        wr32(&mut raw, 20, 1); // EV_CURRENT
        wr64(&mut raw, 24, 0x1000); // e_entry
        wr64(&mut raw, 32, 64); // e_phoff
        wr16(&mut raw, 52, 64); // e_ehsize
        wr16(&mut raw, 54, 56); // e_phentsize
        wr16(&mut raw, 56, 1); // e_phnum

        // Phdr 0: PT_LOAD (0..0x2000, RX)
        let ph = 64;
        wr32(&mut raw, ph, 1); // PT_LOAD
        wr32(&mut raw, ph + 4, 5); // PF_R | PF_X
        wr64(&mut raw, ph + 8, 0); // p_offset
        wr64(&mut raw, ph + 16, 0); // p_vaddr
        wr64(&mut raw, ph + 24, 0); // p_paddr
        wr64(&mut raw, ph + 32, 0x2000); // p_filesz
        wr64(&mut raw, ph + 40, 0x2000); // p_memsz
        wr64(&mut raw, ph + 48, 0x1000); // p_align

        raw[0x1000..0x2000].fill(0xCC);
        // fn1 at 0x1000: call +0x1b (0x1020); add eax, 1; ret
        let fn1: &[u8] = &[0xE8, 0x1B, 0x00, 0x00, 0x00, 0x83, 0xC0, 0x01, 0xC3];
        raw[0x1000..0x1000 + fn1.len()].copy_from_slice(fn1);
        // fn2 at 0x1020: mov eax, 41; ret
        let fn2: &[u8] = &[0xB8, 41, 0, 0, 0, 0xC3];
        raw[0x1020..0x1020 + fn2.len()].copy_from_slice(fn2);
        raw
    }

    #[test]
    fn aot_cross_compiles_elf64_to_aarch64_dynarec_and_host_roundtrip() {
        let elf = synthetic_elf64();
        let m = map_elf64("bg3", &elf, BG3_BASE).expect("map_elf64 failed");
        let tmp_arm = env::temp_dir().join("bg3_aot_test_arm64.bin");
        let st_arm = to_file(&[m], &tmp_arm, true, true, 2)
            .expect("aarch64 AOT Dynarec compile failed");
        assert_eq!(st_arm.compiled_dynarec + st_arm.compiled_cranelift, 2);
        assert!(st_arm.compiled_dynarec >= 1, "expected ARM64 Dynarec path to emit code");
        let arm_bytes = fs::read(&tmp_arm).unwrap();
        assert_eq!(&arm_bytes[0..8], b"BG3JIT01");
        let _ = fs::remove_file(&tmp_arm);

        let m2 = map_elf64("bg3", &elf, BG3_BASE).expect("map_elf64 failed");
        let tmp_host = env::temp_dir().join("bg3_aot_test_host.bin");
        let st_host = to_file(&[m2], &tmp_host, false, false, 2)
            .expect("host AOT compile failed");
        assert_eq!(st_host.compiled_cranelift, 2);
        let host_bytes = fs::read(&tmp_host).unwrap();
        let arena = WxArena::new();
        let table = CodeTable::new();
        let (loaded, _, _, _) = load_bundles(
            &[&host_bytes],
            elf.len() as u64,
            &arena,
            &table,
            |_| None,
        );
        assert_eq!(loaded, 2);
        assert!(table.get_tagged(BG3_BASE + 0x1000).is_some());
        assert!(table.get_tagged(BG3_BASE + 0x1020).is_some());
        let _ = fs::remove_file(&tmp_host);
    }

    /// Code that is only jumped to, fallen into or pointed at is translated too; the filler between functions isn't.
    #[test]
    fn finds_code_without_calls() {
        let mut raw = synthetic_elf64();
        let mut put = |at: usize, b: &[u8]| raw[at..at + b.len()].copy_from_slice(b);
        put(0x1020, &[0xE9, 0x5B, 0, 0, 0]); // jmp 0x1080
        put(0x1080, &[0x48, 0x8D, 0x05, 0x79, 0, 0, 0, 0xC3]); // lea rax, [0x1100]; ret
        put(0x1100, &[0xE8, 0xFB, 0, 0, 0]); // call 0x1200, which doesn't return: int3 follows, up to 0x1200
        put(0x1200, &[0x0F, 0x0B]); // ud2
        let m = map_elf64("bg3", &raw, BG3_BASE).unwrap();
        let tmp = env::temp_dir().join("bg3_aot_test_found.bin");
        to_file(&[m], &tmp, true, true, 2).unwrap();
        let bundle = fs::read(&tmp).unwrap();
        let _ = fs::remove_file(&tmp);
        let has = |va: u64| bundle.windows(12).any(|w| w[..4] == bg3jit::cache::RECORD_MAGIC.to_le_bytes() && w[4..] == (BG3_BASE + va).to_le_bytes());
        for va in [0x1000, 0x1020, 0x1100, 0x1200] { // 0x1080 is part of the one that jumps there
            assert!(has(va), "0x{va:x} is missing");
        }
        assert!(!has(0x1105), "filler was translated");
    }
}
