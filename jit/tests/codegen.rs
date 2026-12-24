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
struct Code { mem: Vec<u8>, n: usize, stack: Vec<u64> }
impl Code {
    fn new(snippets: &[Vec<u8>]) -> Self {
        let mut mem = vec![0x90u8; 0x1000 + (snippets.len() + 1) * SLOT];
        for (i, s) in snippets.iter().enumerate() {
            assert!(s.len() < SLOT);
            let o = 0x1000 + i * SLOT;
            mem[o..o + s.len()].copy_from_slice(s);
            mem[o + s.len()] = 0xC3;
        }
        let base = mem.as_ptr() as u64;
        unsafe { w64_jit_init(base, mem.as_ptr(), mem.len(), core::ptr::null()); }
        Self { mem, n: snippets.len(), stack: vec![0; 512] }
    }
    fn run(&mut self, i: usize, cpu: &mut SeCpu) {
        assert!(i < self.n);
        let va = self.mem.as_ptr() as u64 + 0x1000 + (i * SLOT) as u64;
        let pe = unsafe { decoder::MappedPe::from_memory(self.mem.as_ptr() as u64, self.mem.as_ptr(), self.mem.len()) };
        let d = decoder::decode_function(&pe, va, 0).unwrap();
        assert!(arm64_dynarec::try_compile_dynarec(Some(&pe), &d, false).unwrap().is_some(), "snippet {i} is not handled by the dynarec");
        let sp = (self.stack.as_mut_ptr() as u64 + 2048) & !15;
        unsafe { *(sp as *mut u64) = RET; }
        cpu.r[4] = sp;
        cpu.call_limit = 64;
        assert_eq!(unsafe { w64_jit_call(cpu, va) }, SE_OK, "snippet {i}");
        assert_eq!(cpu.rip, RET);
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
