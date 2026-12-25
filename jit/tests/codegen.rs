//! Exhaustive checks of the ARM64 code for shuffles and memory operands, against a model written from the
//! x86 definition. Every case runs as real translated code, so this needs an ARM64 host.
#![cfg(target_arch = "aarch64")]
use bg3jit::cpu::{SeCpu, SE_OK};
use bg3jit::{arm64_dynarec, decoder, w64_jit_call, w64_jit_init};
use std::sync::Mutex;

static LOCK: Mutex<()> = Mutex::new(());
const RET: u64 = 0xDEAD_C0DE_0000_0001;
const SLOT: usize = 64;

/// Translated snippets, one per 64-byte slot, each followed by `ret`.
struct Code { mem: Vec<u8>, n: usize, slot: usize, stack: Vec<u64>, cranelift: bool }
impl Code {
    fn new(snippets: &[Vec<u8>]) -> Self { Self::with_slot(snippets, SLOT) }
    fn with_slot(snippets: &[Vec<u8>], slot: usize) -> Self {
        let mut mem = vec![0x90u8; 0x1000 + (snippets.len() + 1) * slot];
        for (i, s) in snippets.iter().enumerate() {
            assert!(s.len() < slot);
            let o = 0x1000 + i * slot;
            mem[o..o + s.len()].copy_from_slice(s);
            mem[o + s.len()] = 0xC3;
        }
        let base = mem.as_ptr() as u64;
        unsafe { w64_jit_init(base, mem.as_ptr(), mem.len(), core::ptr::null()); }
        Self { mem, n: snippets.len(), slot, stack: vec![0; 512], cranelift: false }
    }
    fn run(&mut self, i: usize, cpu: &mut SeCpu) {
        assert_eq!(self.result(i, cpu), SE_OK, "snippet {i}");
        assert_eq!(cpu.rip, RET);
    }
    fn result(&mut self, i: usize, cpu: &mut SeCpu) -> i32 {
        assert!(i < self.n);
        let va = self.mem.as_ptr() as u64 + 0x1000 + (i * self.slot) as u64;
        let pe = unsafe { decoder::MappedPe::from_memory(self.mem.as_ptr() as u64, self.mem.as_ptr(), self.mem.len()) };
        let d = decoder::decode_function(&pe, va, 0).unwrap();
        assert!(self.cranelift || arm64_dynarec::try_compile_dynarec(Some(&pe), &d, false).unwrap().is_some(), "snippet {i} is not handled by the dynarec");
        let sp = (self.stack.as_mut_ptr() as u64 + 2048) & !15;
        unsafe { *(sp as *mut u64) = RET; }
        cpu.r[4] = sp;
        cpu.call_limit = 64;
        unsafe { w64_jit_call(cpu, va) }
    }
}
fn cpu() -> Box<SeCpu> { unsafe { Box::new(core::mem::zeroed()) } }
fn bytes<T: Copy>(v: &[T]) -> [u8; 16] { let mut b = [0u8; 16]; unsafe { core::ptr::copy_nonoverlapping(v.as_ptr() as *const u8, b.as_mut_ptr(), 16) }; b }

#[test]
fn every_shuffle() {
    let _g = LOCK.lock().unwrap();
    let a = [0xA0u32, 0xA1, 0xA2, 0xA3];
    let b = [0xB0u32, 0xB1, 0xB2, 0xB3];
    let h = [0x10u16, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17];
    let mut code = Vec::new();
    for imm in 0..=255u8 {
        code.push(vec![0x0F, 0xC6, 0xC1, imm]);                   // shufps xmm0, xmm1
        code.push(vec![0x0F, 0xC6, 0xC0, imm]);                   // shufps xmm0, xmm0
        code.push(vec![0x0F, 0xC6, 0x07, imm]);                   // shufps xmm0, [rdi]
        code.push(vec![0x66, 0x0F, 0x70, 0xC1, imm]);             // pshufd xmm0, xmm1
        code.push(vec![0x66, 0x0F, 0x70, 0xC0, imm]);             // pshufd xmm0, xmm0
        code.push(vec![0x66, 0x0F, 0x70, 0x07, imm]);             // pshufd xmm0, [rdi]
        code.push(vec![0xF2, 0x0F, 0x70, 0xC1, imm]);             // pshuflw xmm0, xmm1
        code.push(vec![0xF2, 0x0F, 0x70, 0xC0, imm]);             // pshuflw xmm0, xmm0
    }
    code.push(vec![0x66, 0x0F, 0xF4, 0xC1]);                      // pmuludq xmm0, xmm1
    code.push(vec![0x66, 0x0F, 0xF4, 0xC0]);                      // pmuludq xmm0, xmm0
    let mut c = Code::new(&code);
    #[repr(align(16))] struct A([u32; 4]);
    let m = A(b);
    for i in 0..code.len() {
        let mut s = cpu();
        let words = i % 8 >= 6 && i < 2048;
        s.xmm[0] = bytes(&a);
        s.xmm[1] = if words { bytes(&h) } else { bytes(&b) };
        if words && i % 8 == 7 { s.xmm[0] = bytes(&h); }
        let x1 = s.xmm[1];
        s.r[7] = m.0.as_ptr() as u64;
        c.run(i, &mut s);
        let sel = |k: usize| ((i / 8) >> (2 * k)) & 3;
        let want = if i >= 2048 {
            let q = if i == 2048 { b } else { a };
            bytes(&[a[0] as u64 * q[0] as u64, a[2] as u64 * q[2] as u64])
        } else {
            match i % 8 {
                0 | 2 => bytes(&[a[sel(0)], a[sel(1)], b[sel(2)], b[sel(3)]]),
                1 => bytes(&[a[sel(0)], a[sel(1)], a[sel(2)], a[sel(3)]]),
                3 | 5 => bytes(&[b[sel(0)], b[sel(1)], b[sel(2)], b[sel(3)]]),
                4 => bytes(&[a[sel(0)], a[sel(1)], a[sel(2)], a[sel(3)]]),
                _ => bytes(&[h[sel(0)], h[sel(1)], h[sel(2)], h[sel(3)], h[4], h[5], h[6], h[7]]),
            }
        };
        assert_eq!(s.xmm[0], want, "case {} imm {:#x}", i % 8, i / 8);
        assert_eq!(s.xmm[1], x1, "source changed: case {} imm {:#x}", i % 8, i / 8);
    }
}

#[test]
fn every_address_form() {
    let _g = LOCK.lock().unwrap();
    // [rdi + disp], [rdi + rsi*s + disp], [rsi*s + disp] and [edi + esi*s + disp] for loads, sign-extending loads
    // and stores of every width. rdi is chosen so that the address always lands on `cell`.
    let disps: [i32; 24] = [0, 1, 4, 7, 8, 16, 255, 256, 257, 4080, 4095, 4096, 4097, 0x4010, 0xFFF0, 0x14004, 0x123456, 0xFFFFFF,
        0x1000000, 0x12345678, -1, -256, -257, -0x2345678];
    // opcode bytes, width, kind: 0 load to rax, 1 store from rax, 2 load to xmm0, 3 store from xmm0
    let ops: [(&[u8], usize, u8, bool); 14] = [
        (&[0x0F, 0xB6], 1, 0, false), (&[0x0F, 0xB7], 2, 0, false), (&[0x8B], 4, 0, false), (&[0x48, 0x8B], 8, 0, false),
        (&[0x48, 0x0F, 0xBE], 1, 0, true), (&[0x48, 0x0F, 0xBF], 2, 0, true), (&[0x48, 0x63], 4, 0, true),
        (&[0x89], 4, 1, false), (&[0x48, 0x89], 8, 1, false), (&[0x66, 0x89], 2, 1, false),
        (&[0xF3, 0x0F, 0x10], 4, 2, false), (&[0x0F, 0x10], 16, 2, false), (&[0xF3, 0x0F, 0x11], 4, 3, false), (&[0x0F, 0x11], 16, 3, false),
    ];
    let mut code = Vec::new();
    let mut info = Vec::new();
    for (oi, op) in ops.iter().enumerate() {
        for &d in &disps {
            for form in 0..5usize {
                let mut b = op.0.to_vec();
                match form { // modrm mod=2 (disp32); rm=7 is rdi, rm=4 needs a SIB byte
                    0 => b.push(0x87),
                    f => { b.push(0x84); b.push((((f - 1) as u8) << 6) | (6 << 3) | 7); } // rdi + rsi*{1,2,4,8}
                }
                b.extend_from_slice(&d.to_le_bytes());
                code.push(b);
                info.push((oi, d, form));
            }
        }
    }
    let mut c = Code::new(&code);
    let mut cell = [0u8; 64];
    let pat: Vec<u8> = (0..16).map(|i| 0x91 + 3 * i as u8).collect();
    let mut bad = Vec::new();
    for (i, &(oi, d, form)) in info.iter().enumerate() {
        let (_, w, kind, sx) = ops[oi];
        for mis in [0usize, 3] {
            cell.fill(0xEE);
            if kind % 2 == 0 { cell[16 + mis..32 + mis].copy_from_slice(&pat); }
            let idx: i64 = 0x35;
            let mut s = cpu();
            let at = cell.as_ptr() as i64 + 16 + mis as i64;
            s.r[6] = idx as u64;
            s.r[7] = (at - d as i64 - if form > 0 { idx << (form - 1) } else { 0 }) as u64;
            let rdi = s.r[7];
            s.r[0] = u64::from_le_bytes(pat[..8].try_into().unwrap());
            s.xmm[0].copy_from_slice(&pat);
            // A wrong address would crash the test, so only the address the code computes for `lea` is checked first.
            c.run(i, &mut s);
            let mut v = [0u8; 16];
            v[..w].copy_from_slice(&pat[..w]);
            let ok = match kind {
                0 => {
                    let mut x = u64::from_le_bytes(v[..8].try_into().unwrap());
                    if sx { let k = 64 - 8 * w as u32; x = (((x << k) as i64) >> k) as u64; }
                    s.r[0] == x
                }
                2 => s.xmm[0] == v,
                _ => cell[16 + mis..16 + mis + w] == pat[..w] && cell[..16 + mis].iter().chain(&cell[16 + mis + w..]).all(|&x| x == 0xEE),
            };
            if !ok || s.r[7] != rdi || s.r[6] != idx as u64 { bad.push(format!("op {:02x?} disp {:#x} form {} misaligned {}", ops[oi].0, d, form, mis)); }
        }
    }
    assert!(bad.is_empty(), "{} wrong, first: {:#?}", bad.len(), &bad[..bad.len().min(8)]);
}

/// A `switch` in a loop, with its base address set outside. All of it must become one translated function.
#[test]
fn a_switch() {
    if std::env::var_os("SE64_JIT_NO_DYNAREC").is_some() { return; } // it is about how the dynarec does them
    let _g = LOCK.lock().unwrap();
    let mut mem = vec![0xCCu8; 0x1200];
    let mut put = |at: usize, b: &[u8]| mem[at..at + b.len()].copy_from_slice(b);
    const TABLE: usize = 0x800;
    put(0x1000, &[0x4C, 0x8D, 0x0D]);                 // lea r9, [rip + TABLE]
    put(0x1003, &(TABLE as i32 - 0x1007).to_le_bytes());
    put(0x1007, &[0x89, 0xF8]);                       // again: mov eax, edi
    put(0x1009, &[0x83, 0xF8, 0x03]);                 // cmp eax, 3
    put(0x100C, &[0x77, 0x42]);                       // ja 0x1050
    put(0x100E, &[0x49, 0x63, 0x04, 0x81]);           // movsxd rax, [r9 + rax*4]
    put(0x1012, &[0x31, 0xC9]);                       // xor ecx, ecx
    put(0x1014, &[0x4C, 0x01, 0xC8]);                 // add rax, r9
    put(0x1017, &[0xFF, 0xE0]);                       // jmp rax
    let cases = [0x1020, 0x1028, 0x1030, 0x1038];
    for i in 0..3 { put(cases[i], &[0xB8, 10 + i as u8, 0, 0, 0, 0xC3]); } // mov eax, 10 + i; ret
    put(0x1038, &[0xFF, 0xCF, 0xEB, 0xCB]);           // dec edi; jmp again
    put(0x1050, &[0xB8, 99, 0, 0, 0, 0xC3]);          // mov eax, 99; ret
    for i in 0..5 { put(TABLE + i * 4, &(cases[i % 4] as i32 - TABLE as i32).to_le_bytes()); } // one more than there are

    let base = mem.as_ptr() as u64;
    let pe = unsafe { decoder::MappedPe::from_memory(base, mem.as_ptr(), mem.len()) };
    let mut d = decoder::decode_function(&pe, base + 0x1000, 0).unwrap();
    assert!(bg3jit::jump_tables::resolve(&pe, &mut d, &[], &|_| None).is_empty());
    assert_eq!(d.jump_tables[&(base + 0x1017)].targets, cases.map(|c| base + c as u64));
    assert!(arm64_dynarec::try_compile_dynarec(Some(&pe), &d, false).unwrap().is_some());

    unsafe { w64_jit_init(base, mem.as_ptr(), mem.len(), core::ptr::null()); }
    let count = || { let (mut n, mut c) = (0, 0); bg3jit::w64_jit_stats(&mut n, &mut c); n };
    let mut stack = vec![0u64; 512];
    let mut compiled = 0;
    for (case, result) in [(0u64, 10u64), (1, 11), (2, 12), (3, 12), (4, 99), (0xffff_ffff, 99)] {
        let mut c = cpu();
        let sp = (stack.as_mut_ptr() as u64 + 2048) & !15;
        unsafe { *(sp as *mut u64) = RET; }
        c.r[4] = sp;
        c.r[7] = case;
        c.call_limit = 64;
        assert_eq!(unsafe { w64_jit_call(&mut *c, base + 0x1000) }, SE_OK);
        assert_eq!((c.rip, c.r[0]), (RET, result), "case {case}");
        if case == 0 { compiled = count(); }
    }
    assert_eq!(count(), compiled, "a case was translated on its own");
}

/// Runs `code` with these registers; returns the registers after it.
fn regs(c: &mut Code, i: usize, set: &[(usize, u64)]) -> [u64; 16] {
    let mut s = cpu();
    for &(r, v) in set { s.r[r] = v; }
    c.run(i, &mut s);
    core::array::from_fn(|r| s.r[r])
}

/// x86 `a <op> b` in `bits` bits: the result (of `cmp` and `test`: `a`) and whether condition `cc` holds after it.
/// `op` is the instruction's number in x86's own order: add or adc sbb and sub xor cmp, and 8 for test.
fn model(op: u8, cc: u8, a: u64, b: u64, bits: u32) -> (u64, bool) {
    let m = u64::MAX >> (64 - bits);
    let (a, b) = (a & m, b & m);
    let top = |v: u64| v >> (bits - 1) & 1 == 1;
    let (r, cf, of) = match op {
        0 => { let r = a.wrapping_add(b) & m; (r, r < a, top(a) == top(b) && top(r) != top(a)) }
        5 | 7 => { let r = a.wrapping_sub(b) & m; (r, a < b, top(a) != top(b) && top(r) != top(a)) }
        1 => (a | b, false, false),
        6 => (a ^ b, false, false),
        _ => (a & b, false, false),
    };
    let (zf, sf) = (r == 0, top(r));
    let v = match cc >> 1 { 0 => of, 1 => cf, 2 => zf, 3 => cf || zf, 4 => sf, 6 => sf != of, 7 => zf || sf != of, _ => unreachable!() };
    (if op >= 7 { a } else { r }, v != (cc & 1 == 1))
}

#[test]
fn every_condition_after_arithmetic() {
    let _g = LOCK.lock().unwrap();
    // The first operand is rcx, ch or [rdi]; the second is rdx or a constant. The condition goes to r8.
    #[derive(Clone, Copy, PartialEq)] enum To { Reg, High, Mem }
    let (mut code, mut info) = (Vec::new(), Vec::new());
    for op in [0u8, 1, 4, 5, 6, 7, 8] {
        for to in [To::Reg, To::High, To::Mem] {
            for bits in if to == To::High { &[8u32][..] } else { &[8, 16, 32, 64] } {
                let bits = *bits;
                let imms: Vec<Option<u32>> = match (op, bits) {
                    (_, 8) => vec![None, Some(0), Some(1), Some(5), Some(0x7F), Some(0x80), Some(0xBF), Some(0xFF)],
                    (_, 16) => vec![None, Some(0), Some(1), Some(0xFFF), Some(0x1000), Some(0x8001), Some(0xFFFF)],
                    _ => vec![None, Some(0), Some(1), Some(0xFFF), Some(0x1000), Some(0x12_3000), Some(0x12_3001), Some(0x100_0000), Some(u32::MAX), Some(0xFFFF_F000), Some(0x8000_0000)],
                };
                for imm in imms {
                    for cc in (0..16u8).filter(|c| c >> 1 != 5) { // no parity
                        let mut b = match bits { 16 => vec![0x66], 64 => vec![0x48], _ => vec![] };
                        let wide = (bits != 8) as u8;
                        let rm = match to { To::Reg => 0xC1u8, To::High => 0xC5, To::Mem => 0x07 };
                        match imm {
                            None => b.extend_from_slice(&[if op == 8 { 0x84 } else { op << 3 } | wide, rm | 2 << 3]),
                            Some(v) => {
                                b.extend_from_slice(&if op == 8 { [0xF6 | wide, rm] } else { [0x80 | wide, rm | op << 3] });
                                b.extend_from_slice(&v.to_le_bytes()[..(bits as usize / 8).min(4)]);
                            }
                        }
                        b.extend_from_slice(&[0x41, 0x0F, 0x90 | cc, 0xC0]); // setcc r8b
                        code.push(b);
                        info.push((op, to, bits, imm, cc));
                    }
                }
            }
        }
    }
    for (b, bits) in [(vec![0x84, 0xC9], 8u32), (vec![0x66, 0x85, 0xC9], 16), (vec![0x85, 0xC9], 32)] { // test cl, cl and so on
        for cc in (0..16u8).filter(|c| c >> 1 != 5) {
            code.push([&b[..], &[0x41, 0x0F, 0x90 | cc, 0xC0]].concat());
            info.push((8, To::Reg, bits, Some(u32::MAX), cc));
        }
    }
    let mut c = Code::new(&code);
    let vals = [0u64, 1, 0x7F, 0x80, 0x8080, 0x1000, 0x12_3000, 0x7FFF_FFFF, 0x8000_0000, 0xFFFF_FFFF, 0x1234_5678_9ABC_4001, 1 << 63, u64::MAX];
    let mut bad = Vec::new();
    for (i, &(op, to, bits, imm, cc)) in info.iter().enumerate() {
        for a in vals {
            // One other value for each is enough when neither is a constant: there are thousands of these.
            for b in if imm.is_some() { vec![0x77] } else { vec![a, vals[(i + a as usize % 7) % vals.len()]] } {
                let mut cell = [a, 0x5A5A_5A5A_5A5A_5A5A];
                let r = regs(&mut c, i, &[(1, a), (2, b), (7, cell.as_mut_ptr() as u64), (8, 0xAA00)]);
                let by = imm.map_or(b, |v| if bits == 64 { v as i32 as i64 as u64 } else { v as u64 });
                let sh = if to == To::High { 8 } else { 0 };
                let (res, cond) = model(op, cc, a >> sh, by, bits);
                let m = (u64::MAX >> (64 - bits)) << sh;
                let merged = a & !m | res << sh;
                let cell = unsafe { core::ptr::read_volatile(&cell) };
                let ok = match to {
                    To::Mem => cell[0] == merged && r[1] == a,
                    _ => r[1] == if bits == 32 && op < 7 { res } else { merged } && cell[0] == a,
                };
                if !ok || cell[1] != 0x5A5A_5A5A_5A5A_5A5A || r[2] != b || r[8] != 0xAA00 | cond as u64 {
                    bad.push(format!("{:02x?}: {a:#x} {by:#x}", code[i]));
                }
            }
        }
    }
    assert!(bad.is_empty(), "{} wrong, first: {:#?}", bad.len(), &bad[..bad.len().min(8)]);
}

#[test]
fn every_logical_constant() {
    let _g = LOCK.lock().unwrap();
    // Every run of ones at every rotation, in elements of 2 to 64 bits; and the same with one bit flipped.
    let mut consts = std::collections::BTreeSet::from([0u64, u64::MAX, 5, 0x1234_5678]);
    for size in [2u32, 4, 8, 16, 32, 64] {
        for ones in 1..size {
            for rot in 0..size {
                let run = (1u64 << ones) - 1;
                let e = if rot == 0 { run } else { (run >> rot | run << (size - rot)) & (u64::MAX >> (64 - size)) };
                let v = (0..64 / size).fold(0u64, |v, k| v | e << (k * size));
                consts.insert(v);
                assert!(bg3jit::arm64_asm::Arm64Asm::logical_imm(true, v).is_some(), "{v:#x}");
            }
        }
    }
    let mut enc = std::collections::HashSet::new();
    for &v in &consts {
        if let Some(e) = bg3jit::arm64_asm::Arm64Asm::logical_imm(true, v) { assert!(enc.insert(e), "{v:#x} shares its encoding"); }
    }
    assert_eq!(enc.len(), 5334); // as many as the architecture has
    // As 32-bit constants, and sign-extended for 64 bits. and, or, xor: result in rcx.
    let c32: std::collections::BTreeSet<u32> = consts.iter().map(|&v| v as u32).filter(|v| v.count_ones() % 3 != 1 || *v < 0x1000).collect();
    let (mut code, mut info) = (Vec::new(), Vec::new());
    for &v in &c32 {
        for (op, modrm) in [(0, 0xE1u8), (1, 0xC9), (2, 0xF1)] {
            for wide in [false, true] {
                let mut b = if wide { vec![0x48] } else { vec![] };
                b.extend_from_slice(&[0x81, modrm]);
                b.extend_from_slice(&v.to_le_bytes());
                code.push(b);
                info.push((op, wide, v));
            }
        }
    }
    let mut c = Code::new(&code);
    let a = 0x9E37_79B9_7F4A_7C15u64;
    for (i, &(op, wide, v)) in info.iter().enumerate() {
        let k = v as i32 as i64 as u64;
        let r = match op { 0 => a & k, 1 => a | k, _ => a ^ k };
        let want = if wide { r } else { r & 0xFFFF_FFFF };
        assert_eq!(regs(&mut c, i, &[(1, a)])[1], want, "op {op} wide {wide} constant {v:#x}");
    }
}

#[test]
fn every_lea_form() {
    let _g = LOCK.lock().unwrap();
    // lea with 64/32/16-bit results and 64/32-bit addresses, where the result may be one of the address's registers.
    let disps = [0i32, 1, 0x7FF, 0x1000, 0x1234_5678, -1, -0x1000, -0x1234_5678];
    let (mut code, mut info) = (Vec::new(), Vec::new());
    for prefix in 0..6usize {
        for dst in [0u8, 6, 7] {
            for form in 0..6u8 {
                for d in disps {
                    let mut b = if prefix >= 3 { vec![0x67] } else { vec![] };
                    match prefix % 3 { 0 => b.push(0x48), 1 => {} _ => b.push(0x66) }
                    b.push(0x8D);
                    match form {
                        0 => b.push(0x87 | dst << 3), // [rdi + disp]
                        5 => b.extend_from_slice(&[0x04 | dst << 3, 0x80 | 6 << 3 | 5]), // [rsi*4 + disp]
                        f => b.extend_from_slice(&[0x84 | dst << 3, (f - 1) << 6 | 6 << 3 | 7]), // [rdi + rsi*{1,2,4,8} + disp]
                    }
                    b.extend_from_slice(&d.to_le_bytes());
                    code.push(b);
                    info.push((prefix, dst as usize, form, d));
                }
            }
        }
    }
    let mut c = Code::new(&code);
    let (rdi, rsi, rax) = (0xFEDC_BA98_F654_3210u64, 0x0123_4567_89AB_CDEFu64, 0x5555_6666_7777_8888u64);
    for (i, &(prefix, dst, form, d)) in info.iter().enumerate() {
        let mut ea = d as i64 as u64;
        if form != 5 { ea = ea.wrapping_add(rdi); }
        if form > 0 { ea = ea.wrapping_add(rsi << if form == 5 { 2 } else { form - 1 }); }
        if prefix >= 3 { ea &= 0xFFFF_FFFF; }
        let old = [rax, 0, 0, 0, 0, 0, rsi, rdi][dst];
        let want = match prefix % 3 { 0 => ea, 1 => ea & 0xFFFF_FFFF, _ => old & !0xFFFF | ea & 0xFFFF };
        let r = regs(&mut c, i, &[(0, rax), (6, rsi), (7, rdi)]);
        assert_eq!(r[dst], want, "{:02x?}", code[i]);
        for (k, v) in [(0, rax), (6, rsi), (7, rdi)] { if k != dst { assert_eq!(r[k], v, "{:02x?} changed register {k}", code[i]); } }
    }
}

#[test]
fn pushes_and_pops() {
    let _g = LOCK.lock().unwrap();
    // push/pop runs of every length up to 5 (rax, rcx, rdx, rbx, rsi), popped in the same order, so the values swap ends.
    let regs_ = [0u8, 1, 2, 3, 6];
    let mut code = Vec::new();
    for n in 1..=5usize {
        let mut b: Vec<u8> = regs_[..n].iter().map(|r| 0x50 | r).collect();
        b.extend(regs_[..n].iter().map(|r| 0x58 | r));
        code.push(b);
    }
    code.push(vec![0x50, 0x51, 0x58, 0x58, 0x51, 0x54, 0x5A, 0x59]); // the same register twice, and rsp itself
    let mut c = Code::new(&code);
    let set: Vec<(usize, u64)> = regs_.iter().map(|&r| (r as usize, 0x1111 * (r as u64 + 1))).collect();
    for n in 1..=5usize {
        let r = regs(&mut c, n - 1, &set);
        for k in 0..5 { assert_eq!(r[set[k].0], set[if k < n { n - 1 - k } else { k }].1, "{n} registers, number {k}"); }
    }
    let sp = (c.stack.as_ptr() as u64 + 2048) & !15;
    let r = regs(&mut c, 5, &set);
    assert_eq!((r[0], r[1], r[2], r[4]), (set[0].1, set[1].1, sp - 8, sp + 8));
}

#[test]
fn errors_get_out_of_nested_calls() {
    let _g = LOCK.lock().unwrap();
    // 0 calls 1, 1 calls 2, and 2 divides by rcx after a call to 3 that returns normally. Then each adds 1 to r8.
    let call = |from: usize, at: usize, to: usize| {
        let rel = (to * SLOT) as i32 - (from * SLOT + at + 5) as i32;
        [&[0xE8][..], &rel.to_le_bytes()].concat()
    };
    let inc = [0x49u8, 0xFF, 0xC0];
    let mut code = vec![[call(0, 0, 1), inc.to_vec()].concat(), [call(1, 0, 2), inc.to_vec()].concat()];
    code.push([call(2, 0, 3), vec![0xF7, 0xF1], inc.to_vec()].concat());
    code.push(vec![0x31, 0xD2]); // xor edx, edx
    let mut c = Code::new(&code);
    for (divisor, ok) in [(3u64, true), (0, false), (7, true)] {
        let mut s = cpu();
        (s.r[0], s.r[1]) = (100, divisor);
        let rc = c.result(0, &mut s);
        assert_eq!(rc == SE_OK, ok, "dividing by {divisor}: {rc}");
        assert_eq!(s.r[8], if ok { 3 } else { 0 });
        assert_eq!(s.rip >> 63, ok as u64, "the mark for errors is still in the address: {:#x}", s.rip); // RET has that bit
        if ok { assert_eq!((s.r[0], s.rip), (100 / divisor, RET)); }
    }
}

#[test]
fn extensions_shifts_and_constant_stores() {
    let _g = LOCK.lock().unwrap();
    // (code, what it leaves in rdx, from rcx = a and rdx = b)
    type F = fn(u64, u64) -> u64;
    let on_regs: Vec<(&[u8], F)> = vec![
        (&[0x48, 0x63, 0xD1], |a, _| a as i32 as i64 as u64), // movsxd rdx, ecx
        (&[0x48, 0x0F, 0xBE, 0xD1], |a, _| a as i8 as i64 as u64), // movsx rdx, cl
        (&[0x0F, 0xBE, 0xD1], |a, _| a as i8 as i32 as u32 as u64), // movsx edx, cl
        (&[0x0F, 0xBE, 0xD5], |a, _| (a >> 8) as i8 as i32 as u32 as u64), // movsx edx, ch
        (&[0x0F, 0xBF, 0xD1], |a, _| a as i16 as i32 as u32 as u64), // movsx edx, cx
        (&[0x48, 0x0F, 0xBF, 0xD1], |a, _| a as i16 as i64 as u64), // movsx rdx, cx
        (&[0x66, 0x0F, 0xBE, 0xD1], |a, b| b & !0xFFFF | a as i8 as i16 as u16 as u64), // movsx dx, cl
        (&[0xF7, 0xD2], |_, b| !b & 0xFFFF_FFFF), // not edx
        (&[0x48, 0xF7, 0xD2], |_, b| !b), // not rdx
        (&[0x66, 0xF7, 0xD2], |_, b| b ^ 0xFFFF), // not dx
        (&[0xD3, 0xE2], |a, b| ((b as u32) << (a & 31)) as u64), // shl edx, cl
        (&[0x48, 0xD3, 0xE2], |a, b| b << (a & 63)),
        (&[0xD3, 0xEA], |a, b| ((b as u32) >> (a & 31)) as u64), // shr edx, cl
        (&[0x48, 0xD3, 0xEA], |a, b| b >> (a & 63)),
        (&[0xD3, 0xFA], |a, b| ((b as i32) >> (a & 31)) as u32 as u64), // sar edx, cl
        (&[0x48, 0xD3, 0xFA], |a, b| ((b as i64) >> (a & 63)) as u64),
        (&[0xD3, 0xCA], |a, b| (b as u32).rotate_right(a as u32 & 31) as u64), // ror edx, cl
        (&[0x48, 0xD3, 0xCA], |a, b| b.rotate_right(a as u32 & 63)),
        (&[0xD3, 0xC2], |a, b| (b as u32).rotate_left(a as u32 & 31) as u64), // rol edx, cl
        (&[0x48, 0xD3, 0xC2], |a, b| b.rotate_left(a as u32 & 63)),
    ];
    // Stores of a constant to [rdi], and accesses through fs.
    let stores: [(&[u8], usize, u64); 6] = [
        (&[0xC6, 0x07, 0], 1, 0), (&[0x66, 0xC7, 0x07, 0, 0], 2, 0), (&[0xC7, 0x07, 0, 0, 0, 0], 4, 0), (&[0x48, 0xC7, 0x07, 0, 0, 0, 0], 8, 0),
        (&[0x48, 0xC7, 0x07, 0xFE, 0xFF, 0xFF, 0xFF], 8, -2i64 as u64), (&[0x48, 0xC7, 0x87, 0, 0, 0, 0, 5, 0, 0, 0], 8, 5),
    ];
    let mut code: Vec<Vec<u8>> = on_regs.iter().map(|c| c.0.to_vec()).chain(stores.iter().map(|c| c.0.to_vec())).collect();
    let fs = code.len();
    code.push(vec![0x64, 0x48, 0x8B, 0x14, 0x25, 0x28, 0, 0, 0]); // mov rdx, fs:[0x28]
    code.push(vec![0x64, 0x48, 0x8B, 0x14, 0x25, 0xF0, 0xFF, 0xFF, 0xFF]); // mov rdx, fs:[-0x10]
    code.push(vec![0x64, 0x48, 0x3B, 0x0C, 0x25, 0x28, 0, 0, 0, 0x0F, 0x94, 0xC2]); // cmp rcx, fs:[0x28]; sete dl
    code.push(vec![0x64, 0x48, 0x8B, 0x57, 0x08]); // mov rdx, fs:[rdi + 8]
    let mut c = Code::new(&code);
    for a in [0u64, 1, 7, 0x1F, 0x20, 0x3F, 0x80, 0x8081, 0x7FFF_FF7F, 0x8000_0000, 0xFEDC_BA98_F654_B2A1, u64::MAX] {
        for b in [0u64, 1, 0x8000_0001, 0x9E37_79B9_7F4A_7C15, u64::MAX] {
            for (i, (code, f)) in on_regs.iter().enumerate() {
                assert_eq!(regs(&mut c, i, &[(1, a), (2, b)])[2], f(a, b), "{code:02x?}: {a:#x} {b:#x}");
            }
        }
    }
    for (i, &(code, n, v)) in stores.iter().enumerate() {
        let mut cell = [0xEEu8; 16];
        regs(&mut c, on_regs.len() + i, &[(7, cell.as_mut_ptr() as u64 + 3)]);
        let cell = unsafe { core::ptr::read_volatile(&cell) };
        assert_eq!(&cell[3..3 + n], &v.to_le_bytes()[..n], "{code:02x?}");
        assert!(cell[..3].iter().chain(&cell[3 + n..]).all(|&x| x == 0xEE), "{code:02x?}");
    }
    let tls: [u64; 16] = core::array::from_fn(|k| 0x1000 + k as u64);
    for (i, want) in [0x1000 + 4 + 5, 0x1000 + 4 - 2, 1, 0x1000 + 4 + 3 + 1] .into_iter().enumerate() {
        let mut s = cpu();
        s.fs_base = tls[4..].as_ptr() as u64;
        (s.r[1], s.r[7]) = (0x1000 + 4 + 5, 24);
        c.run(fs + i, &mut s);
        assert_eq!(s.r[2], want, "fs access {i}");
    }
}

#[test]
fn float_to_integer() {
    let _g = LOCK.lock().unwrap();
    // cvt(t)ss2si / cvt(t)sd2si to rdx or edx from xmm1, after a compare whose result is read afterwards.
    let (mut code, mut info) = (Vec::new(), Vec::new());
    for dbl in [false, true] {
        for wide in [false, true] {
            for trunc in [false, true] {
                for flags in [false, true] {
                    let mut b = if flags { vec![0x48, 0x39, 0xF9] } else { vec![] }; // cmp rcx, rdi
                    b.push(if dbl { 0xF2 } else { 0xF3 });
                    if wide { b.push(0x48); }
                    b.extend_from_slice(&[0x0F, if trunc { 0x2C } else { 0x2D }, 0xD1]);
                    if flags { b.extend_from_slice(&[0x41, 0x0F, 0x92, 0xC0]); } // setb r8b
                    code.push(b);
                    info.push((dbl, wide, trunc, flags));
                }
            }
        }
    }
    let n = code.len();
    code.push(vec![0xF3, 0x0F, 0x5B, 0xC1]); // cvttps2dq xmm0, xmm1
    code.push(vec![0x66, 0x0F, 0x5B, 0xC1]); // cvtps2dq xmm0, xmm1
    code.push(vec![0xF3, 0x0F, 0x5B, 0xC9]); // cvttps2dq xmm1, xmm1
    // The usual conversion to u64: rdx = v - 2^63 as i64, rax = v as i64, rdx = rax | (rdx & (rax >> 63)). xmm2 = 2^63.
    code.push(vec![0xF3, 0x48, 0x0F, 0x2C, 0xC1, 0xF3, 0x0F, 0x5C, 0xCA, 0xF3, 0x48, 0x0F, 0x2C, 0xD1,
        0x48, 0x89, 0xC1, 0x48, 0xC1, 0xF9, 0x3F, 0x48, 0x21, 0xCA, 0x48, 0x09, 0xC2]);
    let mut c = Code::new(&code);
    let two = |e: i32| 2f64.powi(e);
    let vals = [0.0, -0.0, 0.5, 1.5, 2.5, -0.5, -1.5, -2.7, 3.99, 1e6, 2147483646.5, 2147483647.0, 2147483647.4, 2147483647.5, 2147483647.9,
        two(31), -two(31), -two(31) - 0.5, -two(31) - 1.0, two(32), 1e15, two(62), two(63), -two(63), two(64), 1e30, -1e30, f64::INFINITY, f64::NEG_INFINITY, f64::NAN];
    // Rust's `as` cuts off and saturates, so check the range first.
    let int = |v: f64, wide: bool, trunc: bool| {
        let r = if trunc { v.trunc() } else { v.round_ties_even() };
        let lim = if wide { two(63) } else { two(31) };
        let fits = r >= -lim && r < lim;
        if wide { if fits { r as i64 as u64 } else { 1 << 63 } } else if fits { r as i32 as u32 as u64 } else { 1 << 31 }
    };
    for v in vals {
        for (i, &(dbl, wide, trunc, flags)) in info.iter().enumerate() {
            let v = if dbl { v } else { v as f32 as f64 };
            for (a, b) in [(1u64, 2u64), (2, 1)] {
                let mut s = cpu();
                (s.r[1], s.r[7]) = (a, b);
                s.xmm[1] = if dbl { bytes(&[v, 0.0]) } else { bytes(&[v as f32, 0.0, 0.0, 0.0]) };
                c.run(i, &mut s);
                assert_eq!(s.r[2], int(v, wide, trunc), "{v} {:?}", info[i]);
                if flags { assert_eq!(s.r[8], (a < b) as u64, "flags lost: {:?}", info[i]); }
            }
        }
        let f = v as f32;
        for (k, trunc, reg) in [(0, true, 0), (1, false, 0), (2, true, 1)] {
            let mut s = cpu();
            s.xmm[1] = bytes(&[f, 1.5, -f, 7.0]);
            c.run(n + k, &mut s);
            let want = [f, 1.5, -f, 7.0].map(|x| int(x as f64, false, trunc) as u32);
            assert_eq!(s.xmm[reg], bytes(&want), "{f} vector {k}");
        }
        if v > -1.0 && f < two(64) as f32 {
            let mut s = cpu();
            s.xmm[1] = bytes(&[f, 0.0, 0.0, 0.0]);
            s.xmm[2] = bytes(&[two(63) as f32, 0.0, 0.0, 0.0]);
            c.run(n + 3, &mut s);
            assert_eq!(s.r[2], f as u64, "{f} to u64");
        }
    }
}

#[test]
fn x87_as_the_game_uses_it() {
    let _g = LOCK.lock().unwrap();
    let (load_a, load_b, store): (&[u8], &[u8], &[u8]) = (&[0xDD, 0x07], &[0xDD, 0x06], &[0xDD, 0x1A]); // [rdi], [rsi], [rdx]
    let cases: [(&[&[u8]], fn(f64, f64) -> f64); 5] = [
        (&[load_a, load_b, &[0xDD, 0xD8], store], |a, _| a),                     // fstp st(0)
        (&[load_a, load_b, &[0xDD, 0xD9], store], |_, b| b),                     // fstp st(1)
        (&[load_a, &[0xD9, 0xC0], &[0xDD, 0xD8], store], |a, _| a),              // fld st(0)
        (&[load_a, &[0xD9, 0xEE], &[0xDD, 0xD8], store], |a, _| a),              // fldz
        (&[load_a, &[0xDB, 0x3A], &[0xDB, 0x2A], store], |a, _| a),              // fstp / fld 80 bits [rdx]
    ];
    let mut c = Code::new(&cases.iter().map(|c| c.0.concat()).collect::<Vec<_>>());
    c.cranelift = true;
    for (i, case) in cases.iter().enumerate() {
        for (a, b) in [(1.5f64, -2.25f64), (-0.0, 7.0), (1e300, 1e-310), (5e-324, f64::INFINITY)] {
            let out = [0f64; 2];
            let mut s = cpu();
            (s.r[7], s.r[6], s.r[2]) = (&a as *const _ as u64, &b as *const _ as u64, out.as_ptr() as u64);
            c.run(i, &mut s);
            let got = unsafe { std::ptr::read_volatile(out.as_ptr()) };
            let want = (case.1)(a, b);
            // 80-bit numbers too small for a normal double become 0 when they are read back.
            let want = if i == 4 && want.is_subnormal() { 0.0 } else { want };
            assert_eq!(got.to_bits(), want.to_bits(), "case {i}: {a} {b}");
        }
    }
}

/// Random programs must return the same and leave the same memory whether or not unread lanes are left out. At a
/// function's end XMM0-3 count as read.
#[test]
fn unread_lanes_make_no_difference() {
    if std::env::var_os("SE64_JIT_NO_DYNAREC").is_some() { return } // only the main generator leaves them out
    let _g = LOCK.lock().unwrap();
    let mut seed = 0x9E37_79B9_7F4A_7C15u64;
    let mut rnd = move |n: u64| { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; (seed >> 20) % n };
    // Prefix (0: none), opcode after 0F, whether an immediate follows, whether it takes a register only (1), memory only (2)
    const OPS: &[(u8, &[u8], bool, u8)] = &[
        (0xF3, &[0x58], false, 0), (0xF3, &[0x59], false, 0), (0xF3, &[0x5C], false, 0), (0xF3, &[0x5E], false, 0), (0xF3, &[0x5D], false, 0),
        (0xF3, &[0x5F], false, 0), (0xF3, &[0x51], false, 0), (0xF3, &[0x10], false, 0), (0xF3, &[0x10], false, 2), (0xF3, &[0x11], false, 2),
        (0xF3, &[0x5A], false, 0), (0xF3, &[0x2A], false, 0), (0xF3, &[0x2C], false, 1), (0xF3, &[0xC2], true, 0), (0xF3, &[0x12], false, 0),
        (0xF3, &[0x16], false, 0), (0xF3, &[0x7E], false, 0), (0xF3, &[0x5B], false, 0),
        (0xF2, &[0x58], false, 0), (0xF2, &[0x59], false, 0), (0xF2, &[0x5C], false, 0), (0xF2, &[0x5E], false, 0), (0xF2, &[0x5D], false, 0),
        (0xF2, &[0x51], false, 0), (0xF2, &[0x10], false, 0), (0xF2, &[0x11], false, 2), (0xF2, &[0x5A], false, 0), (0xF2, &[0x2A], false, 0),
        (0xF2, &[0xC2], true, 0), (0xF2, &[0x2C], false, 1),
        (0, &[0x58], false, 0), (0, &[0x59], false, 0), (0, &[0x5C], false, 0), (0, &[0x5D], false, 0), (0, &[0x5F], false, 0),
        (0, &[0x54], false, 0), (0, &[0x55], false, 0), (0, &[0x56], false, 0), (0, &[0x57], false, 0), (0, &[0x28], false, 0),
        (0, &[0x28], false, 2), (0, &[0x29], false, 2), (0, &[0x10], false, 0), (0, &[0x11], false, 2), (0, &[0xC6], true, 0), (0, &[0xC6], true, 1),
        (0, &[0x14], false, 0), (0, &[0x15], false, 0), (0, &[0x12], false, 0), (0, &[0x16], false, 0), (0, &[0x13], false, 2),
        (0, &[0x17], false, 2), (0, &[0x5B], false, 0), (0, &[0xC2], true, 0),
        (0x66, &[0x58], false, 0), (0x66, &[0x59], false, 0), (0x66, &[0x5C], false, 0), (0x66, &[0x57], false, 0), (0x66, &[0xEF], false, 0),
        (0x66, &[0xDB], false, 0), (0x66, &[0x70], true, 0), (0x66, &[0x14], false, 0), (0x66, &[0x15], false, 0), (0x66, &[0x62], false, 0),
        (0x66, &[0x6A], false, 0), (0x66, &[0x6C], false, 0), (0x66, &[0x6D], false, 0), (0x66, &[0x6E], false, 0), (0x66, &[0x7E], false, 0),
        (0x66, &[0xD6], false, 2), (0x66, &[0xFE], false, 0), (0x66, &[0x76], false, 0), (0x66, &[0x61], false, 0), (0x66, &[0xD4], false, 0),
        (0x66, &[0x12], false, 2), (0x66, &[0x3A, 0x0A], true, 0), (0x66, &[0x3A, 0x0B], true, 0), (0x66, &[0x3A, 0x21], true, 0), (0x66, &[0x38, 0x14], false, 0),
    ];
    // Loads that clear, shuffles and arithmetic are where it matters, so they get half of the places.
    let often: Vec<_> = OPS.iter().filter(|o| matches!((o.0, o.1[0], o.3), (0xF3, 0x10, 2) | (0xF3, 0x58 | 0x51 | 0x12 | 0x16 | 0x7E, _)
        | (0xF2, 0x58, _) | (0, 0xC6 | 0x14 | 0x16 | 0x12, 0) | (0x66, 0x70 | 0x62 | 0x6C | 0xDB, _))).collect();
    const SIZE: usize = 512;
    // More of them, in a release build, after a change of the analysis: 20000 find any one wrong rule but the rarest.
    let count = std::env::var("BG3_TEST_PROGRAMS").map_or(1500, |n| n.parse().unwrap());
    let programs: Vec<Vec<u8>> = (0..count).map(|_| {
        let wide = rnd(3) == 0; // all 16 registers, or a few that meet more often
        let mut one = |b: &mut Vec<u8>| {
            let (prefix, op, imm, kind) = if rnd(2) == 0 { *often[rnd(often.len() as u64) as usize] } else { OPS[rnd(OPS.len() as u64) as usize] };
            let gpr = matches!((prefix, op[0]), (0xF2 | 0xF3, 0x2A) | (0x66, 0x6E | 0x7E));
            let to_gpr = matches!((prefix, op[0]), (0xF2 | 0xF3, 0x2C));
            let n = if wide { 16 } else { 5 };
            let (r, m) = (if to_gpr { 0 } else { rnd(n) as u8 }, if gpr { 0 } else { rnd(n) as u8 });
            let memory = !gpr && (kind == 2 || kind == 0 && rnd(4) == 0);
            if prefix != 0 { b.push(prefix) }
            let rex = 0x40 | (r >> 3) << 2 | if memory { 0 } else { m >> 3 };
            if rex != 0x40 { b.push(rex) }
            b.push(0x0F);
            b.extend(op);
            if memory { b.extend([0x47 | (r & 7) << 3, 16 * rnd(4) as u8]) } else { b.push(0xC0 | (r & 7) << 3 | m & 7) }
            if imm { b.push(if op[0] == 0xC2 { rnd(8) as u8 } else if op.last() == Some(&0x0A) || op.last() == Some(&0x0B) { 8 | rnd(4) as u8 } else { rnd(256) as u8 }) }
        };
        let mut code = Vec::new();
        for _ in 0..3 {
            let top = code.len();
            for _ in 0..3 {
                one(&mut code);
                one(&mut code);
                // ucomiss xmm0, xmm1; ja over some
                let mut skipped = Vec::new();
                one(&mut skipped);
                one(&mut skipped);
                code.extend([0x0F, 0x2E, 0xC1, 0x77, skipped.len() as u8]);
                code.extend(skipped);
            }
            // dec ecx; jg top
            code.extend([0xFF, 0xC9, 0x0F, 0x8F]);
            let back = top as i64 - (code.len() as i64 + 4);
            code.extend((back as i32).to_le_bytes());
        }
        // Real functions leave most registers unread. movaps xmm, [rdi+...]
        for r in 0..16u8 {
            if rnd(3) != 0 {
                if r > 7 { code.push(0x44) }
                code.extend([0x0F, 0x28, 0x47 | (r & 7) << 3, 16 * rnd(4) as u8]);
            }
        }
        code
    }).collect();
    #[repr(align(16))]
    struct Memory([f32; 16]);
    let run = |keep: bool| {
        bg3jit::lanes::KEEP_ALL.store(keep, std::sync::atomic::Ordering::Relaxed);
        let mut code = Code::with_slot(&programs, SIZE);
        let out: Vec<_> = (0..programs.len()).map(|i| {
            let mut c = cpu();
            let mut mem = Memory(core::array::from_fn(|k| k as f32 * 1.25 - 7.5));
            for r in 0..16 { c.xmm[r] = unsafe { core::mem::transmute_copy(&core::array::from_fn::<f32, 4, _>(|k| (r * 4 + k) as f32 * 0.75 - 11.0)) } }
            c.r[7] = mem.0.as_mut_ptr() as u64;
            c.r[0] = 5;
            c.r[1] = 4;
            code.run(i, &mut c);
            let regs: Vec<[u8; 16]> = c.xmm[..4].iter().map(|x| unsafe { core::mem::transmute_copy(x) }).collect();
            (regs, c.r[0], mem.0.map(f32::to_bits))
        }).collect();
        let pe = unsafe { decoder::MappedPe::from_memory(code.mem.as_ptr() as u64, code.mem.as_ptr(), code.mem.len()) };
        let size: Vec<usize> = (0..programs.len()).map(|i| {
            let d = decoder::decode_function(&pe, code.mem.as_ptr() as u64 + 0x1000 + (i * SIZE) as u64, 0).unwrap();
            arm64_dynarec::try_compile_dynarec(Some(&pe), &d, false).unwrap().unwrap().bytes.len()
        }).collect();
        bg3jit::lanes::KEEP_ALL.store(false, std::sync::atomic::Ordering::Relaxed);
        (out, size)
    };
    let ((kept, big), (left_out, small)) = (run(true), run(false));
    for i in 0..programs.len() { assert_eq!(kept[i], left_out[i], "program {i}: {:02x?}", programs[i]) }
    let shorter = big.iter().zip(&small).filter(|(b, s)| s < b).count();
    println!("{shorter} of {} programs got shorter, {} to {} bytes", programs.len(), big.iter().sum::<usize>(), small.iter().sum::<usize>());
    assert!(shorter > programs.len() / 2);
}

/// Loads and stores in functions that synchronize threads keep x86's order. At addresses that aren't a multiple of their
/// width they take another way, kept at the end of the function.
#[test]
fn ordered_accesses_at_any_address() {
    let _g = LOCK.lock().unwrap();
    // opcode, width, store?, sign-extending?; all with [rdi] or [rsi] and rax
    let ops: [(&[u8], usize, bool, bool); 10] = [
        (&[0x0F, 0xB6], 1, false, false), (&[0x0F, 0xB7], 2, false, false), (&[0x8B], 4, false, false), (&[0x48, 0x8B], 8, false, false),
        (&[0x48, 0x0F, 0xBF], 2, false, true), (&[0x48, 0x63], 4, false, true),
        (&[0x88], 1, true, false), (&[0x66, 0x89], 2, true, false), (&[0x89], 4, true, false), (&[0x48, 0x89], 8, true, false),
    ];
    let mut code = Vec::new();
    for (op, ..) in ops {
        let mut s = vec![0xF3, 0x90, 0x48, 0x39, 0xD1]; // pause; cmp rcx, rdx
        s.extend_from_slice(op);
        s.push(0x07); // [rdi], rax
        s.extend_from_slice(&[0x0F, 0x97, 0xC3]); // seta bl: the flags are still there
        s.extend_from_slice(&[0x49, 0x89, 0xC0]); // mov r8, rax
        s.extend_from_slice(op);
        s.push(0x06); // [rsi], rax: a second one with a way of its own
        code.push(s);
    }
    let mut c = Code::new(&code);
    #[repr(align(16))] struct Buf([u8; 64]);
    for (i, (_, width, store, signed)) in ops.into_iter().enumerate() {
        for first in 0..17usize {
            for second in 32..41usize {
                let mut m = Buf(core::array::from_fn(|k| (k as u8).wrapping_mul(37) ^ 0x95));
                let before = m.0;
                let mut s = cpu();
                let value = 0x8182_8384_8586_8788u64;
                (s.r[0], s.r[1], s.r[2]) = (value, 2 + (first & 1) as u64, 3 - (first & 1) as u64);
                (s.r[7], s.r[6]) = (m.0.as_mut_ptr() as u64 + first as u64, m.0.as_mut_ptr() as u64 + second as u64);
                c.run(i, &mut s);
                let read = |at: usize| {
                    let mut b = [0u8; 8];
                    b[..width].copy_from_slice(&before[at..at + width]);
                    let v = u64::from_le_bytes(b);
                    if signed { ((v << (64 - 8 * width)) as i64 >> (64 - 8 * width)) as u64 } else { v }
                };
                // A 16-bit or 8-bit result zero-extends here: movzx.
                let case = format!("case {i} at {first} and {second}");
                assert_eq!(s.r[3] & 0xFF, (first & 1) as u64, "flags, {case}");
                if store {
                    let mut want = before;
                    want[first..first + width].copy_from_slice(&value.to_le_bytes()[..width]);
                    want[second..second + width].copy_from_slice(&value.to_le_bytes()[..width]);
                    assert_eq!(m.0, want, "{case}");
                } else {
                    assert_eq!((s.r[8], s.r[0]), (read(first), read(second)), "{case}");
                    assert_eq!(m.0, before, "{case}");
                }
            }
        }
    }
}
