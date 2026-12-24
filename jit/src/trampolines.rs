//! Entry stubs and shared trampolines between C and translated code. Used by the translator and by the
//! console engine (`rt/`), so nothing here may need `std`.

#![allow(dead_code)]

extern crate alloc;

use crate::abi::*;
use crate::arm64_asm::{Arm64Asm, Cond, FP, LR, SP};
use crate::cpu::*;
use alloc::string::String;
use alloc::vec::Vec;

pub(crate) const CPU_REG: u32 = 19;
pub(crate) const TABLE_REG: u32 = 20;
pub(crate) const FS_REG: u32 = 21;
pub(crate) const T0: u32 = 22;
pub(crate) const T1: u32 = 23;
pub(crate) const T2: u32 = 24;
pub(crate) const T3: u32 = 25;
pub(crate) const RT_REG: u32 = 26;
pub(crate) const T4: u32 = 27;
pub(crate) const T5: u32 = 28;
pub(crate) const RA_REG: u32 = 16;
pub(crate) const RC_REG: u32 = 17;
pub(crate) const RSP_REG: u32 = 4;
pub(crate) const RBP_REG: u32 = 5;
pub(crate) const RAX_REG: u32 = 0;
pub(crate) const RCX_REG: u32 = 1;
pub(crate) const RDX_REG: u32 = 2;

pub(crate) const OFF_CALL_C_ABI: u32 = 0;
pub(crate) const OFF_CALL_MISS: u32 = 8;
pub(crate) const OFF_FINISH_DIRECT: u32 = 16;
pub(crate) const OFF_FN_MISS: u32 = 24;
pub(crate) const OFF_FN_FINISH: u32 = 32;
pub(crate) const OFF_FN_IDIV: u32 = 40;
pub(crate) const OFF_IDIV_TRAMP: u32 = 48;
pub(crate) const OFF_REP_TRAMP: u32 = 56;
pub(crate) const OFF_FN_REP: u32 = 64;
pub(crate) const OFF_CMPXCHG16B_TRAMP: u32 = 72;
pub(crate) const OFF_FN_CMPXCHG16B: u32 = 80;
pub(crate) const OFF_CALL_FAST_SYSV: u32 = 88;
pub(crate) const OFF_DIRECT_CALL_TRAMP: u32 = 96;
pub(crate) const OFF_DIRECT_TAIL_TRAMP: u32 = 104;
pub(crate) const OFF_HASH_MUL: u32 = 112;
pub(crate) const OFF_TABLE: u32 = 120;

#[repr(C)]
pub struct DynarecRuntime {
    pub call_c_abi: usize,
    pub call_miss: usize,
    pub finish_direct: usize,
    pub fn_miss: usize,
    pub fn_finish: usize,
    pub fn_idiv: usize,
    pub idiv_tramp: usize,
    pub rep_tramp: usize,
    pub fn_rep: usize,
    pub cmpxchg16b_tramp: usize,
    pub fn_cmpxchg16b: usize,
    pub call_fast_sysv: usize,
    pub direct_call_tramp: usize,
    pub direct_tail_tramp: usize,
    pub hash_mul: u64,
    /// The function table, for the slow paths.
    pub table: u64,
}

const _: () = {
    assert!(core::mem::offset_of!(DynarecRuntime, call_c_abi) == OFF_CALL_C_ABI as usize);
    assert!(core::mem::offset_of!(DynarecRuntime, call_miss) == OFF_CALL_MISS as usize);
    assert!(core::mem::offset_of!(DynarecRuntime, finish_direct) == OFF_FINISH_DIRECT as usize);
    assert!(core::mem::offset_of!(DynarecRuntime, fn_miss) == OFF_FN_MISS as usize);
    assert!(core::mem::offset_of!(DynarecRuntime, fn_finish) == OFF_FN_FINISH as usize);
    assert!(core::mem::offset_of!(DynarecRuntime, fn_idiv) == OFF_FN_IDIV as usize);
    assert!(core::mem::offset_of!(DynarecRuntime, idiv_tramp) == OFF_IDIV_TRAMP as usize);
    assert!(core::mem::offset_of!(DynarecRuntime, rep_tramp) == OFF_REP_TRAMP as usize);
    assert!(core::mem::offset_of!(DynarecRuntime, fn_rep) == OFF_FN_REP as usize);
    assert!(core::mem::offset_of!(DynarecRuntime, cmpxchg16b_tramp) == OFF_CMPXCHG16B_TRAMP as usize);
    assert!(core::mem::offset_of!(DynarecRuntime, fn_cmpxchg16b) == OFF_FN_CMPXCHG16B as usize);
    assert!(core::mem::offset_of!(DynarecRuntime, call_fast_sysv) == OFF_CALL_FAST_SYSV as usize);
    assert!(core::mem::offset_of!(DynarecRuntime, direct_call_tramp) == OFF_DIRECT_CALL_TRAMP as usize);
    assert!(core::mem::offset_of!(DynarecRuntime, direct_tail_tramp) == OFF_DIRECT_TAIL_TRAMP as usize);
    assert!(core::mem::offset_of!(DynarecRuntime, hash_mul) == OFF_HASH_MUL as usize);
    assert!(core::mem::offset_of!(DynarecRuntime, table) == OFF_TABLE as usize);
};

pub type DynarecEnterFn = unsafe extern "C" fn(*mut SeCpu, *const u8) -> i32;


/// Emit `flush x0..x15 & v0..v15 -> cpu (x19)` using `T4` as temp.
pub fn emit_flush_all(a: &mut Arm64Asm) {
    for i in (0..16).step_by(2) {
        a.stp64(i as u32, (i + 1) as u32, CPU_REG, (i * 8) as i32);
    }
    a.add_imm(true, T4, CPU_REG, 152, false);
    for i in 0..16 {
        a.stur_q(i as u32, T4, (i * 16) as i32);
    }
}

/// Emit `reload x0..x15, v0..v15, x21(fs_base) <- cpu (x19)` using `T4` as temp.
pub fn emit_reload_all(a: &mut Arm64Asm) {
    for i in (0..16).step_by(2) {
        a.ldp64(i as u32, (i + 1) as u32, CPU_REG, (i * 8) as i32);
    }
    a.add_imm(true, T4, CPU_REG, 152, false);
    for i in 0..16 {
        a.ldur_q(i as u32, T4, (i * 16) as i32);
    }
    a.ldr_uimm(FS_REG, CPU_REG, 6704, 8);
}

/// Goes to `done` unless `RC_REG` is an error.
fn emit_unless_error(a: &mut Arm64Asm, done: usize) {
    a.cbz(false, RC_REG, done);
    a.sub_imm(false, T5, RC_REG, SE_TAIL_PENDING as u32, false);
    a.cbz(false, T5, done);
}

/// Takes a result code from C or Rust code. After an error, the address in `RA_REG` gets its top bit set: the check after
/// a call only compares that address with the expected one, and an old address could look right by chance.
fn emit_result(a: &mut Arm64Asm) {
    let done = a.new_label();
    a.mov_reg(false, RC_REG, 0);
    emit_unless_error(a, done);
    a.movz(true, T5, 0x8000, 48);
    a.orr_reg(true, RA_REG, RA_REG, T5);
    a.bind(done);
}
/// Takes the mark off again, before others see the address.
fn emit_unmark(a: &mut Arm64Asm) {
    let done = a.new_label();
    emit_unless_error(a, done);
    a.ubfx(true, RA_REG, RA_REG, 0, 63);
    a.bind(done);
}

/// `table_ptr` is what `TABLE_REG` holds while translated code runs: the function table, or with `ENTRY_MAP` the start of the code.
pub fn emit_dynarec_enter(table_ptr: u64, rt_ptr: u64) -> Result<Vec<u8>, String> {
    let mut a = Arm64Asm::new(128);
    // Save AAPCS64 callee-saved x19..x30 (96B) + d8..d15 (64B) = 160B.
    a.sub_imm(true, SP, SP, 160, false);
    a.stp64(19, 20, SP, 0);
    a.stp64(21, 22, SP, 16);
    a.stp64(23, 24, SP, 32);
    a.stp64(25, 26, SP, 48);
    a.stp64(27, 28, SP, 64);
    a.stp64(FP, LR, SP, 80);
    a.stp_d(8, 9, SP, 96);
    a.stp_d(10, 11, SP, 112);
    a.stp_d(12, 13, SP, 128);
    a.stp_d(14, 15, SP, 144);

    a.mov_reg(true, CPU_REG, 0);
    a.mov_reg(true, T3, 1); // entry_fn
    a.ldr_lit64(TABLE_REG, table_ptr);
    a.ldr_lit64(RT_REG, rt_ptr);
    emit_reload_all(&mut a);

    // Call Dynarec function
    a.blr(T3);

    // Store guest GPRs, XMMs, rip (x16) back to cpu
    emit_flush_all(&mut a);
    emit_unmark(&mut a);
    a.str_uimm(RA_REG, CPU_REG, 128, 8);
    a.mov_reg(false, 0, RC_REG); // return rc in w0

    // Restore AAPCS64 callee-saved regs
    a.ldp_d(8, 9, SP, 96);
    a.ldp_d(10, 11, SP, 112);
    a.ldp_d(12, 13, SP, 128);
    a.ldp_d(14, 15, SP, 144);
    a.ldp64(19, 20, SP, 0);
    a.ldp64(21, 22, SP, 16);
    a.ldp64(23, 24, SP, 32);
    a.ldp64(25, 26, SP, 48);
    a.ldp64(27, 28, SP, 64);
    a.ldp64(FP, LR, SP, 80);
    a.add_imm(true, SP, SP, 160, false);
    a.ret();
    a.finish()
}

/// Shared trampoline `rt.call_c_abi`:
/// Input: `x16` = C-ABI function `extern "C" fn(*mut SeCpu) -> i32` (tag already stripped).
/// Output: `w17` = rc, `x16` = `cpu->rip`, all guest regs & `fs_base` reloaded.
/// Also works as a tail-call target (`BR`) once the caller has popped its own `(x29, x30)`.
pub fn emit_tramp_call_c_abi() -> Result<Vec<u8>, String> {
    let mut a = Arm64Asm::new(80);
    a.stp64_pre(FP, LR, SP, -16);
    emit_flush_all(&mut a);
    a.mov_reg(true, 0, CPU_REG);
    a.blr(RA_REG);
    a.ldr_uimm(RA_REG, CPU_REG, 128, 8);
    emit_result(&mut a);
    emit_reload_all(&mut a);
    a.ldp64_post(FP, LR, SP, 16);
    a.ret();
    a.finish()
}

/// Shared trampoline `rt.call_miss`:
/// Input: `x22 (T0)` = target VA, `x23 (T1)` = resume_pc (already pushed on guest stack!).
/// Output: `w17` = rc, `x16` = `cpu->rip`, all guest regs & `fs_base` reloaded.
pub fn emit_tramp_call_miss() -> Result<Vec<u8>, String> {
    let mut a = Arm64Asm::new(80);
    a.stp64_pre(FP, LR, SP, -16);
    emit_flush_all(&mut a);
    a.mov_reg(true, 0, CPU_REG);
    a.mov_reg(true, 1, T0);
    a.mov_reg(true, 2, T1);
    a.ldr_uimm(T5, RT_REG, OFF_FN_MISS, 8);
    a.blr(T5);
    a.ldr_uimm(RA_REG, CPU_REG, 128, 8);
    emit_result(&mut a);
    emit_reload_all(&mut a);
    a.ldp64_post(FP, LR, SP, 16);
    a.ret();
    a.finish()
}

/// Shared trampoline `rt.finish_direct`:
/// Input: `x16` = callee returned rip/tail-target, `w17` = callee rc, `x22 (T0)` = resume_pc.
/// Output: `w17` = rc (`SE_OK` if resumed normally, else `SE_TAIL_PENDING` / error), `x16` = `cpu->rip`.
pub fn emit_tramp_finish_direct() -> Result<Vec<u8>, String> {
    let mut a = Arm64Asm::new(80);
    a.stp64_pre(FP, LR, SP, -16);
    emit_flush_all(&mut a);
    emit_unmark(&mut a);
    a.str_uimm(RA_REG, CPU_REG, 128, 8); // cpu->rip = x16
    a.mov_reg(true, 0, CPU_REG);
    a.mov_reg(false, 1, RC_REG);
    a.mov_reg(true, 2, T0);
    a.add_imm(true, 3, SP, 16, false); // where the call site keeps the address to go on at
    a.ldr_uimm(T5, RT_REG, OFF_FN_FINISH, 8);
    a.blr(T5);
    a.ldr_uimm(RA_REG, CPU_REG, 128, 8);
    emit_result(&mut a);
    emit_reload_all(&mut a);
    a.ldp64_post(FP, LR, SP, 16);
    a.ret();
    a.finish()
}

/// Shared trampoline `rt.idiv_tramp`:
/// Input: `x22 (T0)` = divisor, `w23 (T1)` = size, `w24 (T2)` = signed.
/// Output: `w17` = rc, RAX/RDX updated.
pub fn emit_tramp_idiv() -> Result<Vec<u8>, String> {
    let mut a = Arm64Asm::new(80);
    a.stp64_pre(FP, LR, SP, -16);
    emit_flush_all(&mut a);
    a.mov_reg(true, 0, CPU_REG);
    a.mov_reg(true, 1, T0);
    a.mov_reg(false, 2, T1);
    a.mov_reg(false, 3, T2);
    a.ldr_uimm(T5, RT_REG, OFF_FN_IDIV, 8);
    a.blr(T5);
    emit_result(&mut a);
    emit_reload_all(&mut a);
    a.ldp64_post(FP, LR, SP, 16);
    a.ret();
    a.finish()
}

/// Shared trampoline `rt.rep_tramp`:
/// Input: `w22 (T0)` = op_flags, `w23 (T1)` = elem_size.
/// Clears DF in cpu->flags (always 0 in Dynarec) before calling `se_jit_rep_string`.
pub fn emit_tramp_rep() -> Result<Vec<u8>, String> {
    let mut a = Arm64Asm::new(84);
    a.stp64_pre(FP, LR, SP, -16);
    emit_flush_all(&mut a);
    // Ensure cpu->flags has DF=0 (bit 10 clear), reserved bit 1 set.
    a.movz(true, T5, 2, 0);
    a.str_uimm(T5, CPU_REG, 136, 8);
    a.mov_reg(true, 0, CPU_REG);
    a.mov_reg(false, 1, T0);
    a.mov_reg(false, 2, T1);
    a.ldr_uimm(T5, RT_REG, OFF_FN_REP, 8);
    a.blr(T5);
    emit_result(&mut a);
    emit_reload_all(&mut a);
    a.ldp64_post(FP, LR, SP, 16);
    a.ret();
    a.finish()
}

/// Shared trampoline `rt.cmpxchg16b_tramp`:
/// Input: `x22 (T0)` = addr. Output: `w0` -> `w22 (T0)` = eq (1 or 0), NZCV Z set (`cmp w22, #1`!).
pub fn emit_tramp_cmpxchg16b() -> Result<Vec<u8>, String> {
    let mut a = Arm64Asm::new(84);
    a.stp64_pre(FP, LR, SP, -16);
    emit_flush_all(&mut a);
    a.mov_reg(true, 0, CPU_REG);
    a.mov_reg(true, 1, T0);
    a.movz(false, 2, 1, 0); // identity = 1
    a.ldr_uimm(T5, RT_REG, OFF_FN_CMPXCHG16B, 8);
    a.blr(T5);
    a.mov_reg(false, T0, 0); // save eq (1 or 0) in T0 (preserved across reload!)
    emit_reload_all(&mut a);
    a.cmp_imm(false, T0, 1); // Z=1 iff eq==1!
    a.ldp64_post(FP, LR, SP, 16);
    a.ret();
    a.finish()
}

/// Ultra-fast zero-SeCpu-spill trampoline `rt.call_fast_sysv`:
/// Input: `x16` = native ARM64 C function `fn(u64, u64, u64, u64, u64, u64) -> u64` (tag stripped).
/// SysV x86-64 integer args are ALREADY in `x7(rdi), x6(rsi), x2(rdx), x1(rcx), x8(r8), x9(r9)`!
/// In Linux SysV x86-64 ABI, all XMM0..XMM15 and RAX/RCX/RDX/RSI/RDI/R8..R11 are caller-saved,
/// so we ONLY preserve the 7 SysV callee-saved GPRs (`x3, x4, x5, x12..x15`) + `(x29, x30)`!
/// Zero `SeCpu` memory traffic, zero 512-byte XMM spill/reload!
pub fn emit_tramp_call_fast_sysv() -> Result<Vec<u8>, String> {
    let mut a = Arm64Asm::new(40);
    a.sub_imm(true, SP, SP, 80, false);
    a.stp64(FP, LR, SP, 0);
    a.stp64(3, 4, SP, 16);   // rbx, rsp
    a.stp64(5, 12, SP, 32);  // rbp, r12
    a.stp64(13, 14, SP, 48); // r13, r14
    a.str_uimm(15, SP, 64, 8); // r15

    // Shuffle SysV x86-64 (rdi, rsi, rdx, rcx, r8, r9, [rsp+8], [rsp+16]) -> AAPCS64 (x0..x7)!
    // Supports up to 8 integer/pointer args (including vkCmdBindDescriptorSets!) with zero SeCpu spills!
    a.mov_reg(true, 10, 1);    // save rcx
    a.mov_reg(true, 11, 2);    // save rdx
    a.mov_reg(true, 0, 7);     // arg0 = rdi
    a.mov_reg(true, 1, 6);     // arg1 = rsi
    a.ldp64(6, 7, RSP_REG, 8); // arg6 = [rsp+8], arg7 = [rsp+16] (before overwriting x4!)
    a.mov_reg(true, 2, 11);    // arg2 = rdx
    a.mov_reg(true, 3, 10);    // arg3 = rcx
    a.mov_reg(true, 4, 8);     // arg4 = r8
    a.mov_reg(true, 5, 9);     // arg5 = r9

    a.blr(RA_REG); // return value lands directly in x0 (guest RAX)!

    // Restore callee-saved GPRs + FP/LR (x19..x28 preserved automatically by AAPCS64!)
    a.ldr_uimm(15, SP, 64, 8);
    a.ldp64(13, 14, SP, 48);
    a.ldp64(5, 12, SP, 32);
    a.ldp64(3, 4, SP, 16);
    a.ldp64(FP, LR, SP, 0);
    a.add_imm(true, SP, SP, 80, false);

    // Pop guest return address from [RSP] into x16, w17 = SE_OK (0), return to caller!
    a.ldr64_post(RA_REG, RSP_REG, 8);
    a.movz(false, RC_REG, SE_OK as u16, 0);
    a.ret();
    a.finish()
}

/// Per-import Dynarec-ABI (`tags = 0`) zero-spill native SysV wrapper stub.
/// Supports up to 8 integer/pointer args (`x0..x7`) AND 8 float/double args (`v0..v7`),
/// returning in `x0` (RAX) and/or `v0` (XMM0) with ZERO `SeCpu` spills!
/// Because it uses the exact Dynarec callee ABI (`tags = 0`), BOTH direct PLT calls (`BL wrapper`)
/// AND indirect Vulkan calls (`BLR wrapper` with zero `tagged_lbl` jump!) execute straight-line!
pub fn emit_fast_sysv_wrapper(host_fn: usize) -> Result<Vec<u8>, String> {
    let mut a = Arm64Asm::new(40);
    a.sub_imm(true, SP, SP, 80, false);
    a.stp64(FP, LR, SP, 0);
    a.stp64(3, 4, SP, 16);     // rbx, rsp
    a.stp64(5, 12, SP, 32);    // rbp, r12
    a.stp64(13, 14, SP, 48);   // r13, r14
    a.str_uimm(15, SP, 64, 8); // r15

    a.mov_reg(true, 10, 1);    // save rcx
    a.mov_reg(true, 11, 2);    // save rdx
    a.mov_reg(true, 0, 7);     // arg0 = rdi
    a.mov_reg(true, 1, 6);     // arg1 = rsi
    a.ldp64(6, 7, RSP_REG, 8); // arg6 = [rsp+8], arg7 = [rsp+16]
    a.mov_reg(true, 2, 11);    // arg2 = rdx
    a.mov_reg(true, 3, 10);    // arg3 = rcx
    a.mov_reg(true, 4, 8);     // arg4 = r8
    a.mov_reg(true, 5, 9);     // arg5 = r9

    a.ldr_lit64(RA_REG, host_fn as u64);
    a.blr(RA_REG);

    a.ldr_uimm(15, SP, 64, 8);
    a.ldp64(13, 14, SP, 48);
    a.ldp64(5, 12, SP, 32);
    a.ldp64(3, 4, SP, 16);
    a.ldp64(FP, LR, SP, 0);
    a.add_imm(true, SP, SP, 80, false);

    a.ldr64_post(RA_REG, RSP_REG, 8);
    a.movz(false, RC_REG, SE_OK as u16, 0);
    a.ret();
    a.finish()
}

/// Shared cold direct-call 4-probe dispatcher (`rt.direct_call_tramp`):
/// Shrinks every per-call-site cold stub from ~180 bytes down to 16 bytes so the entire
/// 165k-function JIT cache fits inside one 128 MiB contiguous VA window (~99.5% direct BL patched!).
/// Input: `T0 (x22)` = target_va, `T1 (x23)` = resume_pc, `LR (x30)` = caller's `after_call_lbl`.
pub fn emit_tramp_direct_call() -> Result<Vec<u8>, String> {
    let mut a = Arm64Asm::new(48);
    a.ldr_uimm(T2, RT_REG, OFF_HASH_MUL, 8);
    a.mul(true, T2, T0, T2);
    a.lsr_imm(true, T2, T2, CODE_TABLE_HASH_SHIFT);
    a.ldr_uimm(T3, RT_REG, OFF_TABLE, 8);
    a.add_reg_lsl(true, T2, T3, T2, 4);

    let hit = a.new_label();
    let tagged = a.new_label();
    let real_miss = a.new_label();
    let fast_sysv = a.new_label();

    for p in 0..4u32 {
        let next_p = if p + 1 < 4 { a.new_label() } else { real_miss };
        a.ldp64(T3, RA_REG, T2, (p * 16) as i32);
        a.cmp_reg(true, T3, T0);
        a.b_cond(Cond::Ne, next_p);
        a.cbnz(true, RA_REG, hit);
        a.b(real_miss);
        if p + 1 < 4 {
            a.bind(next_p);
        }
    }

    a.bind(hit);
    a.tst_imm3(RA_REG);
    a.b_cond(Cond::Ne, tagged);
    a.br(RA_REG); // Dynarec callee returns straight to LR = after_call_lbl!

    a.bind(tagged);
    a.and_imm3(T3, RA_REG);
    a.cmp_imm(true, T3, TAG_EH as u32);
    a.b_cond(Cond::Eq, real_miss);
    a.bic_imm3(RA_REG, RA_REG);
    a.cmp_imm(true, T3, TAG_FAST_SYSV as u32);
    a.b_cond(Cond::Eq, fast_sysv);
    a.ldr_uimm(T3, RT_REG, OFF_CALL_C_ABI, 8);
    a.br(T3);
    a.bind(fast_sysv);
    a.ldr_uimm(T3, RT_REG, OFF_CALL_FAST_SYSV, 8);
    a.br(T3);

    a.bind(real_miss);
    a.ldr_uimm(T3, RT_REG, OFF_CALL_MISS, 8);
    a.br(T3); // returns to LR = after_call_lbl (which checks RC_REG & RA_REG == resume_pc)!
    a.finish()
}

/// Shared cold direct-tail 4-probe dispatcher (`rt.direct_tail_tramp`):
/// Shrinks every per-tail-site cold stub from ~160 bytes down to 12 bytes!
/// Input: `T0 (x22)` = target_va, caller's `(FP, LR)` already popped.
pub fn emit_tramp_direct_tail() -> Result<Vec<u8>, String> {
    let mut a = Arm64Asm::new(48);
    a.ldr_uimm(T2, RT_REG, OFF_HASH_MUL, 8);
    a.mul(true, T2, T0, T2);
    a.lsr_imm(true, T2, T2, CODE_TABLE_HASH_SHIFT);
    a.ldr_uimm(T3, RT_REG, OFF_TABLE, 8);
    a.add_reg_lsl(true, T2, T3, T2, 4);

    let hit = a.new_label();
    let tagged = a.new_label();
    let real_miss = a.new_label();
    let fast_sysv = a.new_label();

    for p in 0..4u32 {
        let next_p = if p + 1 < 4 { a.new_label() } else { real_miss };
        a.ldp64(T3, RA_REG, T2, (p * 16) as i32);
        a.cmp_reg(true, T3, T0);
        a.b_cond(Cond::Ne, next_p);
        a.cbnz(true, RA_REG, hit);
        a.b(real_miss);
        if p + 1 < 4 {
            a.bind(next_p);
        }
    }

    a.bind(hit);
    a.tst_imm3(RA_REG);
    a.b_cond(Cond::Ne, tagged);
    a.br(RA_REG);

    a.bind(tagged);
    a.and_imm3(T3, RA_REG);
    a.cmp_imm(true, T3, TAG_EH as u32);
    a.b_cond(Cond::Eq, real_miss);
    a.bic_imm3(RA_REG, RA_REG);
    a.cmp_imm(true, T3, TAG_FAST_SYSV as u32);
    a.b_cond(Cond::Eq, fast_sysv);
    a.ldr_uimm(T3, RT_REG, OFF_CALL_C_ABI, 8);
    a.br(T3);
    a.bind(fast_sysv);
    a.ldr_uimm(T3, RT_REG, OFF_CALL_FAST_SYSV, 8);
    a.br(T3);

    a.bind(real_miss);
    a.mov_reg(true, RA_REG, T0);
    a.movz(false, RC_REG, SE_TAIL_PENDING as u16, 0);
    a.ret();
    a.finish()
}
