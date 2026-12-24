//! Links a `bg3-aot` bundle into one block of code that the console can read straight into memory.
//!
//! usage: bg3-link <bundle> <folder with bg3, libOsiris.so, libBink2x64.so> <output.nxi>
//!
//! The game's code is larger than the 128 MiB an ARM64 branch can span. Two islands of relay jumps, a quarter and three
//! quarters of the way through, bring every function within reach of every other. Each island also has its own copy of
//! the import stubs.

use bg3jit::abi::{TAG_C_ABI, TAG_EH};
use bg3jit::cache::{CACHE_MAGIC, CACHE_VERSION, FLAG_DYNAREC, FLAG_EH, FLAG_PAD, RECORD_MAGIC};
use bg3jit::memory::HELPER_COUNT;
use bg3jit::nxi::*;
use std::collections::{BTreeSet, HashMap};
use std::io::Write;

/// Branches longer than this use an island. The real limit is 128 MiB; the margin covers the islands' own size.
const REACH: u64 = 118 << 20;
const VENEER: u64 = 16;

struct Rec {
    va: u64,
    flags: u32,
    relocs: (usize, usize),
    branches: (usize, usize),
    code: (usize, usize),
    off: u64,
}

fn u16_at(b: &[u8], o: usize) -> u16 { u16::from_le_bytes(b[o..o + 2].try_into().unwrap()) }
fn u32_at(b: &[u8], o: usize) -> u32 { u32::from_le_bytes(b[o..o + 4].try_into().unwrap()) }
fn u64_at(b: &[u8], o: usize) -> u64 { u64::from_le_bytes(b[o..o + 8].try_into().unwrap()) }

fn read_records(b: &[u8]) -> (Vec<Rec>, Vec<Rec>, u64) {
    assert!(&b[..8] == CACHE_MAGIC, "not a bg3-aot bundle");
    assert_eq!(u32_at(b, 8), CACHE_VERSION, "the bundle is from another version of the translator");
    assert_eq!(u32_at(b, 12) as usize, HELPER_COUNT);
    let mut out = Vec::new();
    let mut p = 24;
    while p < b.len() {
        assert_eq!(u32_at(b, p), RECORD_MAGIC, "damaged bundle at byte {p}");
        let (code, nr, nb) = (u32_at(b, p + 16) as usize, u32_at(b, p + 20) as usize, u32_at(b, p + 24) as usize);
        let relocs = p + 28;
        let branches = relocs + nr * 8;
        let start = branches + nb * 12;
        out.push(Rec {
            va: u64_at(b, p + 4),
            flags: u32_at(b, p + 12),
            relocs: (relocs, nr),
            branches: (branches, nb),
            code: (start, code),
            off: 0,
        });
        p = start + code;
    }
    let (mut pads, mut out): (Vec<_>, Vec<_>) = out.into_iter().partition(|r: &Rec| r.flags & FLAG_PAD != 0);
    pads.sort_by_key(|r| r.va);
    out.sort_by_key(|r| r.va);
    out.dedup_by_key(|r| r.va);
    (out, pads, u64_at(b, 16))
}

/// The import stubs of an ELF file: `jmp [rip + d]`, 16 bytes each, after the first.
fn read_plt(elf: &[u8], base: u64, out: &mut Vec<(u64, u64)>) {
    let (sh, size, n, names) = (u64_at(elf, 40) as usize, u16_at(elf, 58) as usize, u16_at(elf, 60) as usize, u16_at(elf, 62) as usize);
    let field = |i: usize, o: usize| u64_at(elf, sh + i * size + o) as usize;
    let strings = field(names, 24);
    for i in 0..n {
        let name = &elf[strings + u32_at(elf, sh + i * size) as usize..];
        if !name.starts_with(b".plt\0") && !name.starts_with(b".plt.sec\0") && !name.starts_with(b".plt.got\0") {
            continue;
        }
        let (addr, off, len) = (field(i, 16), field(i, 24), field(i, 32));
        for e in (0..len).step_by(8) {
            if elf[off + e..].starts_with(&[0xff, 0x25]) && (e % 16 == 0 || name.starts_with(b".plt.got\0")) {
                let va = base + (addr + e) as u64;
                out.push((va, va.wrapping_add(6).wrapping_add(u32_at(elf, off + e + 2) as i32 as i64 as u64)));
            }
        }
    }
}

/// Every address in the data of an ELF file (`R_X86_64_RELATIVE`).
fn read_pointers(elf: &[u8], base: u64, out: &mut Vec<u64>) {
    let (sh, size, n) = (u64_at(elf, 40) as usize, u16_at(elf, 58) as usize, u16_at(elf, 60) as usize);
    for i in 0..n {
        let at = sh + i * size;
        if u32_at(elf, at + 4) == 4 { // SHT_RELA
            let (off, len) = (u64_at(elf, at + 24) as usize, u64_at(elf, at + 32) as usize);
            out.extend((off..off + len).step_by(24).filter(|&o| u64_at(elf, o + 8) == 8).map(|o| base + u64_at(elf, o + 16)));
        }
    }
}

fn branch(from: u64, to: u64, link: bool) -> u32 {
    let d = to as i64 - from as i64;
    assert!(d % 4 == 0 && (-(1 << 27)..(1 << 27)).contains(&d), "branch out of range: {d}");
    (if link { 0x9400_0000 } else { 0x1400_0000 }) | ((d >> 2) as u32 & 0x03ff_ffff)
}

/// `x16 = to`, relative to `from`.
fn adr_x16(from: u64, to: u64) -> [u32; 2] {
    let pages = (to >> 12) as i64 - (from >> 12) as i64;
    let (lo, hi) = ((pages & 3) as u32, ((pages >> 2) & 0x7ffff) as u32);
    [0x9000_0010 | lo << 29 | hi << 5, 0x9100_0210 | ((to & 0xfff) as u32) << 10]
}

fn main() {
    let args: Vec<String> = std::env::args().collect();
    if args.len() != 4 {
        eprintln!("usage: bg3-link <bundle> <folder with the game's executables> <output.nxi>");
        std::process::exit(2);
    }
    let read = |p: &str| std::fs::read(p).unwrap_or_else(|e| { eprintln!("{p}: {e}"); std::process::exit(1) });
    let bundle = read(&args[1]);
    let (mut recs, pad_recs, main_span) = read_records(&bundle);
    let mut plt = Vec::new();
    let mut pointers = Vec::new();
    for (name, base) in [("bg3", 0x1_4000_0000), ("libOsiris.so", 0x1_5000_0000), ("libBink2x64.so", 0x1_5800_0000)] {
        let elf = read(&format!("{}/{name}", args[2]));
        read_plt(&elf, base, &mut plt);
        read_pointers(&elf, base, &mut pointers);
    }
    let plt_index: HashMap<u64, usize> = plt.iter().enumerate().map(|(i, p)| (p.0, i)).collect();
    recs.retain(|r| !plt_index.contains_key(&r.va));
    let index: HashMap<u64, usize> = recs.iter().enumerate().map(|(i, r)| (r.va, i)).collect();

    // Place the functions, leaving room for the islands; what goes into an island depends on the distances, so first
    // place them without.
    let head = (TRAMP_SIZE + LATE_SLOTS * SLOT_SIZE) as u64;
    let body: u64 = recs.iter().map(|r| (r.code.1 as u64 + 15) & !15).sum();
    let place = |recs: &mut Vec<Rec>, sizes: [u64; 2]| -> ([u64; 2], u64) {
        let (mut at, mut islands, mut done) = (head, [0; 2], 0);
        for i in 0..recs.len() {
            while done < 2 && at - head - sizes[..done].iter().sum::<u64>() >= body * (2 * done as u64 + 1) / 4 {
                islands[done] = at;
                at += sizes[done];
                done += 1;
            }
            recs[i].off = at;
            at += (recs[i].code.1 as u64 + 15) & !15;
        }
        assert_eq!(done, 2, "too little code to link");
        (islands, at)
    };
    let near = |islands: [u64; 2], at: u64| (islands[1].abs_diff(at) < islands[0].abs_diff(at)) as usize;
    let branches = |r: &Rec| -> Vec<(u32, u64, bool)> {
        (0..r.branches.1)
            .map(|i| {
                let o = r.branches.0 + i * 12;
                let k = u32_at(&bundle, o);
                (k & 0x7fff_ffff, u64_at(&bundle, o + 4), k >> 31 == 0)
            })
            .collect()
    };
    let (islands0, _) = place(&mut recs, [0; 2]);
    let mut wanted = [BTreeSet::new(), BTreeSet::new()];
    for r in &recs {
        for (o, target, _) in branches(r) {
            let from = r.off + o as u64;
            if let Some(&t) = index.get(&target) {
                // A function that uses the C calling convention always needs a relay, which adapts the call.
                if recs[t].flags & FLAG_EH == 0 && (recs[t].flags & FLAG_DYNAREC == 0 || recs[t].off.abs_diff(from) > REACH) {
                    // Near the middle, islands of the final layout could swap places: put the relay in both.
                    if islands0[0].abs_diff(from).abs_diff(islands0[1].abs_diff(from)) < 16 << 20 {
                        wanted[0].insert(t);
                        wanted[1].insert(t);
                    } else {
                        wanted[near(islands0, from)].insert(t);
                    }
                }
            }
        }
    }
    let imports_size = (plt.len() * SLOT_SIZE) as u64;
    let sizes = [0, 1].map(|i| imports_size + wanted[i].len() as u64 * VENEER);
    let (islands, end) = place(&mut recs, sizes);
    let relays: [HashMap<usize, u64>; 2] = [0, 1].map(|i| {
        wanted[i].iter().enumerate().map(|(n, &t)| (t, islands[i] + imports_size + n as u64 * VENEER)).collect()
    });

    let code_size = (end as usize + FILE_ALIGN - 1) & !(FILE_ALIGN - 1);
    let mut code = vec![0u8; code_size];
    let (mut fns, mut relocs, mut imports) = (Vec::new(), Vec::new(), Vec::new());
    let (mut direct, mut relayed, mut to_import, mut unlinked) = (0, 0, 0, 0);
    let mut put = |at: u64, words: &[u32]| {
        for (i, w) in words.iter().enumerate() {
            code[at as usize + i * 4..][..4].copy_from_slice(&w.to_le_bytes());
        }
    };
    for i in 0..2 {
        for (n, &(plt_va, got_va)) in plt.iter().enumerate() {
            imports.push(Import { plt_va, got_va, off: islands[i] as u32 + (n * SLOT_SIZE) as u32, reserved: 0 });
        }
        for (&t, &at) in &relays[i] {
            let [a, b] = adr_x16(at, recs[t].off);
            if recs[t].flags & FLAG_DYNAREC != 0 {
                put(at, &[a, b, 0xd61f_0200]); // br x16
            } else {
                put(at, &[a, b, 0xf940_0359, 0xd61f_0320]); // ldr x25, [x26, #call_c_abi]; br x25
            }
        }
    }
    for r in &recs {
        code_copy(&mut put, r.off, &bundle[r.code.0..r.code.0 + r.code.1]);
        let tag = if r.flags & FLAG_DYNAREC != 0 { 0 } else if r.flags & FLAG_EH != 0 { TAG_EH } else { TAG_C_ABI };
        fns.push(FnEntry { va: r.va, off: r.off as u32, tag: tag as u32 });
        for i in 0..r.relocs.1 {
            let o = r.relocs.0 + i * 8;
            relocs.push(Reloc { off: r.off as u32 + u32_at(&bundle, o), id: u16_at(&bundle, o + 4) as u32 });
        }
        for (o, target, link) in branches(r) {
            let from = r.off + o as u64;
            let island = near(islands, from);
            let to = if let Some(&n) = plt_index.get(&target) {
                to_import += 1;
                islands[island] + (n * SLOT_SIZE) as u64
            } else if let Some(&t) = index.get(&target) {
                if recs[t].flags & FLAG_DYNAREC != 0 && recs[t].off.abs_diff(from) < (1 << 27) - 4 {
                    direct += 1;
                    recs[t].off
                } else if let Some(&v) = relays[island].get(&t) {
                    relayed += 1;
                    v
                } else {
                    unlinked += 1; // Keeps its own slow path.
                    continue;
                }
            } else {
                unlinked += 1;
                continue;
            };
            put(from, &[branch(from, to, link)]);
        }
    }

    let mut own = BTreeSet::new(); // handlers that are functions by themselves
    let pads: Vec<Pad> = pad_recs.iter().map(|r| {
        let (lo, hi, inside) = (u64_at(&bundle, r.code.0), u64_at(&bundle, r.code.0 + 8), u32_at(&bundle, r.code.0 + 16));
        let rel = |va: u64| u32::try_from(va - PAD_BASE).unwrap();
        let off = if inside != u32::MAX {
            (recs[index[&lo]].off as u32 + inside) | PAD_INSIDE
        } else {
            own.insert(r.va);
            let r = &recs[*index.get(&r.va).unwrap_or_else(|| panic!("no code for the handler at 0x{:x}", r.va))];
            r.off as u32 | if r.flags & FLAG_DYNAREC != 0 { 0 } else { TAG_C_ABI as u32 }
        };
        Pad { va: rel(r.va), lo: rel(lo), hi: rel(hi), off }
    }).collect();
    // The unwinder's jump mustn't find them, or it would run them without unwinding the host's stack.
    fns.retain(|f| !own.contains(&f.va));

    // The map of entries holds 4 bytes per function, so of two that start closer together only the first is in it. The
    // other can still be called directly, but nothing may hold its address.
    let mut free_from = 0;
    let mut crowded = BTreeSet::new();
    for f in &mut fns { // in order of address
        if f.va < free_from {
            f.tag |= CROWDED;
            crowded.insert(f.va);
        } else {
            free_from = f.va + 4;
        }
    }
    for p in &pointers {
        assert!(!crowded.contains(p), "the function at 0x{p:x} is called through a pointer, but has no room in the map");
    }

    let header = Header {
        magic: MAGIC,
        version: VERSION,
        code_version: CACHE_VERSION,
        helper_count: HELPER_COUNT as u32,
        fn_count: fns.len() as u32,
        reloc_count: relocs.len() as u32,
        import_count: imports.len() as u32,
        code_offset: 0,
        code_size: code_size as u64,
        main_span,
        pad_count: pads.len() as u64,
    };
    let mut meta = Vec::new();
    push(&mut meta, &[header]);
    push(&mut meta, &fns);
    push(&mut meta, &relocs);
    push(&mut meta, &imports);
    push(&mut meta, &pads);
    meta.resize((meta.len() + FILE_ALIGN - 1) & !(FILE_ALIGN - 1), 0);
    let off = meta.len() as u64;
    meta[core::mem::offset_of!(Header, code_offset)..][..8].copy_from_slice(&off.to_le_bytes());
    let mut f = std::fs::File::create(&args[3]).unwrap();
    f.write_all(&meta).and_then(|_| f.write_all(&code)).unwrap();
    eprintln!(
        "[bg3-link] {} functions, {} exception handlers ({} of them functions by themselves), {} imports, {} helper slots; calls: {direct} direct, {relayed} relayed, {to_import} to imports, {unlinked} unlinked; {} crowded; {:.1} MiB",
        fns.len(), pads.len(), own.len(), plt.len(), relocs.len(), crowded.len(), (meta.len() + code.len()) as f64 / 1048576.0
    );
}

fn code_copy(put: &mut impl FnMut(u64, &[u32]), at: u64, bytes: &[u8]) {
    let mut words: Vec<u32> = bytes.chunks(4).map(|c| {
        let mut w = [0; 4];
        w[..c.len()].copy_from_slice(c);
        u32::from_le_bytes(w)
    }).collect();
    put(at, &std::mem::take(&mut words));
}

fn push<T: Copy>(out: &mut Vec<u8>, items: &[T]) {
    out.extend_from_slice(unsafe { std::slice::from_raw_parts(items.as_ptr() as *const u8, std::mem::size_of_val(items)) });
}
