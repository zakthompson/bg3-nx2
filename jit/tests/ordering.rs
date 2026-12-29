//! Which loads and stores of a function that synchronizes threads are ordered. In a file of its own, as the setting is read once per process.
#![cfg(target_arch = "aarch64")]
use bg3jit::{arm64_dynarec, decoder};

/// `before` loads and stores, `xchg [rsi], rcx`, `after` of them, `ret`; the kinds of memory accesses of the translation.
fn translate(before: usize, after: usize) -> [usize; 6] {
    let mut mem = vec![0x90u8; 0x4000];
    let pair = [0x48, 0x8B, 0x47, 0x08, 0x48, 0x89, 0x42, 0x10]; // mov rax, [rdi+8]; mov [rdx+16], rax
    let mut code = pair.repeat(before);
    code.extend([0x48, 0x87, 0x0E]);
    code.extend(pair.repeat(after));
    code.push(0xC3);
    mem[0x1000..0x1000 + code.len()].copy_from_slice(&code);
    let base = mem.as_ptr() as u64;
    let pe = unsafe { decoder::MappedPe::from_memory(base, mem.as_ptr(), mem.len()) };
    let d = decoder::decode_function(&pe, base + 0x1000, 0).unwrap();
    let c = arm64_dynarec::try_compile_dynarec(Some(&pe), &d, true).unwrap().unwrap();
    let mut n = [0; 6];
    for w in c.bytes.chunks_exact(4).map(|b| u32::from_le_bytes(b.try_into().unwrap())) {
        let at = |rn: u32| w >> 5 & 31 == rn;
        n[0] += usize::from(w & 0xffff_fc00 == 0xc8df_fc00); // ldar
        n[1] += usize::from(w & 0xffff_fc00 == 0xc89f_fc00); // stlr
        n[2] += usize::from(w & 0xffff_fc00 == 0xf940_0400 && at(7)); // ldr x, [rdi, #8]
        n[3] += usize::from(w & 0xffff_fc00 == 0xf900_0800 && at(2)); // str x, [rdx, #16]
        n[4] += usize::from(w & 0x3fff_fc00 == 0x38bf_c000); // ldapr
        n[5] += usize::from(w & 0xffe0_fc00 == 0xf8e0_8000); // swpal
    }
    n
}

#[test]
fn ordered_near_what_synchronizes() {
    std::env::set_var("SE64_JIT_TSO_NEAR", "1");
    // A small function: all of them, and never by LDAPR, which the engine makes of them.
    assert_eq!(translate(20, 10), [30, 30, 0, 0, 0, 1]);
    // A large one: 400 bytes to each side, 8 for a pair. The store before is 4 bytes nearer than its load.
    assert_eq!(translate(200, 200), [50 + 50, 50 + 50, 150 + 150, 150 + 150, 0, 1]);
}
