//! Clean-room Direct AArch64 Register-Pinned Dynarec backend for BG3 Android.
//!
//! Eliminates Cranelift's per-function `SeCpu` prologue/epilogue loads/stores,
//! call-site register flushes/reloads, software RFLAGS reconstruction, and
//! `SE_TAIL_PENDING` bounce overhead by permanently pinning all 16 x86-64 GPRs
//! (`x0..x15`) and all 16 128-bit XMM registers (`v0..v15`) in AArch64 hardware
//! registers and lowering flags directly to hardware `NZCV`.
//!
//! Register Map (AArch64 Dynarec ABI):
//! - `x0..x15`   : Guest RAX, RCX, RDX, RBX, RSP, RBP, RSI, RDI, R8..R15
//! - `v0..v15`   : Guest XMM0..XMM15 (128-bit live across all Dynarec calls!)
//! - `x16`       : Return address popped on RET / tail target VA
//! - `w17`       : Return status (`SE_OK = 0` or `SE_TAIL_PENDING = 257` / error)
//! - `x18`       : NEVER TOUCHED (Android platform / ShadowCallStack register!)
//! - `x19`       : `SeCpu *cpu`
//! - `x20`       : `CodeTable::slots` base pointer
//! - `x21`       : `cpu->fs_base` (TLS base; reloaded across C-ABI calls)
//! - `x22..x25`  : Emitter scratch `T0..T3`
//! - `x26`       : `&DYNAREC_RT` (trampoline & C helper pointer table -> 0 relocs!)
//! - `x27..x28`  : EA / load / store internal scratch `T4..T5`
//! - `x29, x30`  : Native FP/LR (saved ONLY in non-leaf functions!)
//! - `v16..v23`  : NEON scratch registers `VT0..VT7`

#![allow(dead_code)]

#[cfg(not(feature = "console"))]
use crate::{abi::CODE_TABLE_HASH_MUL, arena::WxArena};
use crate::abi::CODE_TABLE_HASH_SHIFT;
use crate::arm64_asm::{Arm64Asm, Cond, FP, LR, SP, XZR};
use crate::cpu::*;
use crate::decoder::{DecodedFunction, MappedPe};
const OFF_SWITCH_CASE: u32 = core::mem::offset_of!(crate::cpu::SeCpu, switch_case) as u32;
const OFF_MXCSR: u32 = core::mem::offset_of!(crate::cpu::SeCpu, mxcsr) as u32;
use crate::lanes;
use crate::lower::{compute_live_flags_detailed, gpr_info, xmm_index, CompiledCode};
#[cfg(not(feature = "console"))]
use crate::memory::{
    se_jit_dynarec_miss, se_jit_finish_dynarec_call, se_jit_lock_cmpxchg16b, se_jit_rep_string,
};
#[cfg(not(feature = "console"))]
use crate::lower::se_jit_idiv;
use iced_x86::{
    Code, ConditionCode, Decoder, DecoderOptions, FlowControl, Instruction, InstructionInfoFactory,
    Mnemonic, OpKind, Register, RflagsBits,
};
#[allow(unused_imports)] // for the console, where nothing comes by itself (`console/std`)
use std::prelude::v1::*;
use std::collections::HashMap;
use std::sync::atomic::{AtomicU64, Ordering};
#[cfg(not(feature = "console"))]
use std::sync::OnceLock;

pub use crate::trampolines::*;

const VT0: u32 = 16;
const VT1: u32 = 17;
const VT2: u32 = 18;
const VT3: u32 = 19;
const VT4: u32 = 20;

#[cfg(not(feature = "console"))]
pub struct DynarecTrampolines {
    pub enter: DynarecEnterFn,
    pub rt: Box<DynarecRuntime>,
}
#[cfg(not(feature = "console"))]
unsafe impl Send for DynarecTrampolines {}
#[cfg(not(feature = "console"))]
unsafe impl Sync for DynarecTrampolines {}

#[cfg(not(feature = "console"))]
static TRAMPS: OnceLock<DynarecTrampolines> = OnceLock::new();

// Diagnostic fallback counters (indexed by iced_x86 Mnemonic as usize, up to 2048).
static FALLBACK_REASON_FLAGS: AtomicU64 = AtomicU64::new(0);
static FALLBACK_REASON_MNEM: [AtomicU64; 2048] = [const { AtomicU64::new(0) }; 2048];

pub fn record_fallback_mnemonic(m: Mnemonic) {
    let idx = (m as usize).min(2047);
    FALLBACK_REASON_MNEM[idx].fetch_add(1, Ordering::Relaxed);
}

pub fn format_top_fallbacks() -> String {
    let mut counts: Vec<(u64, usize)> = Vec::new();
    for (i, c) in FALLBACK_REASON_MNEM.iter().enumerate() {
        let v = c.load(Ordering::Relaxed);
        if v > 0 {
            counts.push((v, i));
        }
    }
    counts.sort_unstable_by(|a, b| b.0.cmp(&a.0));
    let fl = FALLBACK_REASON_FLAGS.load(Ordering::Relaxed);
    let mut out = format!("flags={fl}");
    for (cnt, id) in counts.into_iter().take(6) {
        out.push_str(&format!(" m{id}={cnt}"));
    }
    out
}

/// How indirect calls find the translated function. Without this, in the table. With it, the 4 bytes at the function's
/// original address are its offset from `TABLE_REG`, the start of the code; 0 leads to the slow path, which is there.
/// The engine for linked images (`rt/`) keeps that map in place of the x86 code, and needs code made this way.
pub static ENTRY_MAP: core::sync::atomic::AtomicBool = core::sync::atomic::AtomicBool::new(false);

/// Initialize the per-process Dynarec entry stub and shared trampolines once.
#[cfg(not(feature = "console"))]
pub fn init_trampolines(arena: &WxArena, table_ptr: u64) -> &'static DynarecTrampolines {
    TRAMPS.get_or_init(|| {
        let call_c_abi = arena.emit(&emit_tramp_call_c_abi().unwrap()).unwrap() as usize;
        let call_miss = arena.emit(&emit_tramp_call_miss().unwrap()).unwrap() as usize;
        let finish_direct = arena.emit(&emit_tramp_finish_direct().unwrap()).unwrap() as usize;
        let idiv_tramp = arena.emit(&emit_tramp_idiv().unwrap()).unwrap() as usize;
        let rep_tramp = arena.emit(&emit_tramp_rep().unwrap()).unwrap() as usize;
        let cmpxchg16b_tramp = arena.emit(&emit_tramp_cmpxchg16b().unwrap()).unwrap() as usize;
        let call_fast_sysv = arena.emit(&emit_tramp_call_fast_sysv().unwrap()).unwrap() as usize;
        let direct_call_tramp = arena.emit(&emit_tramp_direct_call().unwrap()).unwrap() as usize;
        let direct_tail_tramp = arena.emit(&emit_tramp_direct_tail().unwrap()).unwrap() as usize;

        let rt = Box::new(DynarecRuntime {
            call_c_abi,
            call_miss,
            finish_direct,
            fn_miss: se_jit_dynarec_miss as *const () as usize,
            fn_finish: se_jit_finish_dynarec_call as *const () as usize,
            fn_idiv: se_jit_idiv as *const () as usize,
            idiv_tramp,
            rep_tramp,
            fn_rep: se_jit_rep_string as *const () as usize,
            cmpxchg16b_tramp,
            fn_cmpxchg16b: se_jit_lock_cmpxchg16b as *const () as usize,
            call_fast_sysv,
            direct_call_tramp,
            direct_tail_tramp,
            hash_mul: CODE_TABLE_HASH_MUL,
            table: table_ptr,
        });
        let rt_ptr = (&*rt as *const DynarecRuntime) as u64;
        let enter_ptr = arena.emit(&emit_dynarec_enter(table_ptr, rt_ptr).unwrap()).unwrap();
        let enter: DynarecEnterFn = unsafe { core::mem::transmute(enter_ptr) };
        DynarecTrampolines { enter, rt }
    })
}

#[cfg(not(feature = "console"))]
#[inline(always)]
pub fn dynarec_enter_fn() -> Option<DynarecEnterFn> {
    TRAMPS.get().map(|t| t.enter)
}

// ============================================================================
// Flag-mode tracking & eligibility analysis
// ============================================================================

#[derive(Copy, Clone, Debug, PartialEq, Eq)]
enum FlagMode {
    Unknown,
    AddNormal,   // ARM64 C == x86 CF
    SubInverted, // ARM64 C == !x86 CF
    FloatCmp,    // ARM64 FCMP NZCV directly
}

/// `movsd` that copies 4 bytes from [rsi] to [rdi], not the one for doubles.
fn is_string_movsd(ins: &Instruction) -> bool { ins.code() == Code::Movsd_m32_m32 }

#[inline]
fn is_supported_mnemonic(ins: &Instruction) -> bool {
    let m = ins.mnemonic();
    if ins.has_rep_prefix() || ins.has_repe_prefix() || ins.has_repne_prefix() {
        return matches!(
            m,
            Mnemonic::Movsb
                | Mnemonic::Movsw
                | Mnemonic::Movsd
                | Mnemonic::Movsq
                | Mnemonic::Stosb
                | Mnemonic::Stosw
                | Mnemonic::Stosd
                | Mnemonic::Stosq
        );
    }
    if ins.has_lock_prefix() {
        return matches!(
            m,
            Mnemonic::Add
                | Mnemonic::Sub
                | Mnemonic::And
                | Mnemonic::Or
                | Mnemonic::Xor
                | Mnemonic::Inc
                | Mnemonic::Dec
                | Mnemonic::Xadd
                | Mnemonic::Xchg
                | Mnemonic::Cmpxchg
                | Mnemonic::Cmpxchg16b
                | Mnemonic::Bts
                | Mnemonic::Btr
                | Mnemonic::Btc
        );
    }
    match m {
        Mnemonic::Nop
        | Mnemonic::Fnop
        | Mnemonic::Endbr64
        | Mnemonic::Prefetcht0
        | Mnemonic::Prefetcht1
        | Mnemonic::Prefetcht2
        | Mnemonic::Prefetchnta
        | Mnemonic::Prefetchw
        | Mnemonic::Pause
        | Mnemonic::Lfence
        | Mnemonic::Sfence
        | Mnemonic::Mfence
        | Mnemonic::Cld
        | Mnemonic::Mov
        | Mnemonic::Movzx
        | Mnemonic::Movsx
        | Mnemonic::Movsxd
        | Mnemonic::Lea
        | Mnemonic::Xchg
        | Mnemonic::Bswap
        | Mnemonic::Cbw
        | Mnemonic::Cwde
        | Mnemonic::Cdqe
        | Mnemonic::Cdq
        | Mnemonic::Cqo
        | Mnemonic::Push
        | Mnemonic::Pop
        | Mnemonic::Leave
        | Mnemonic::Add
        | Mnemonic::Sub
        | Mnemonic::Cmp
        | Mnemonic::Adc
        | Mnemonic::Sbb
        | Mnemonic::Inc
        | Mnemonic::Dec
        | Mnemonic::Neg
        | Mnemonic::Not
        | Mnemonic::And
        | Mnemonic::Or
        | Mnemonic::Xor
        | Mnemonic::Test
        | Mnemonic::Shl
        | Mnemonic::Sal
        | Mnemonic::Shr
        | Mnemonic::Sar
        | Mnemonic::Rol
        | Mnemonic::Ror
        | Mnemonic::Shld
        | Mnemonic::Shrd
        | Mnemonic::Bt
        | Mnemonic::Bts
        | Mnemonic::Btr
        | Mnemonic::Btc
        | Mnemonic::Bsf
        | Mnemonic::Bsr
        | Mnemonic::Tzcnt
        | Mnemonic::Lzcnt
        | Mnemonic::Popcnt
        | Mnemonic::Mul
        | Mnemonic::Imul
        | Mnemonic::Div
        | Mnemonic::Idiv
        | Mnemonic::Xadd
        | Mnemonic::Cmpxchg
        | Mnemonic::Cmpxchg16b
        | Mnemonic::Cmovo
        | Mnemonic::Cmovno
        | Mnemonic::Cmovb
        | Mnemonic::Cmovae
        | Mnemonic::Cmove
        | Mnemonic::Cmovne
        | Mnemonic::Cmovbe
        | Mnemonic::Cmova
        | Mnemonic::Cmovs
        | Mnemonic::Cmovns
        | Mnemonic::Cmovp
        | Mnemonic::Cmovnp
        | Mnemonic::Cmovl
        | Mnemonic::Cmovge
        | Mnemonic::Cmovle
        | Mnemonic::Cmovg
        | Mnemonic::Seto
        | Mnemonic::Setno
        | Mnemonic::Setb
        | Mnemonic::Setae
        | Mnemonic::Sete
        | Mnemonic::Setne
        | Mnemonic::Setbe
        | Mnemonic::Seta
        | Mnemonic::Sets
        | Mnemonic::Setns
        | Mnemonic::Setp
        | Mnemonic::Setnp
        | Mnemonic::Setl
        | Mnemonic::Setge
        | Mnemonic::Setle
        | Mnemonic::Setg
        | Mnemonic::Jo
        | Mnemonic::Jno
        | Mnemonic::Jb
        | Mnemonic::Jae
        | Mnemonic::Je
        | Mnemonic::Jne
        | Mnemonic::Jbe
        | Mnemonic::Ja
        | Mnemonic::Js
        | Mnemonic::Jns
        | Mnemonic::Jp
        | Mnemonic::Jnp
        | Mnemonic::Jl
        | Mnemonic::Jge
        | Mnemonic::Jle
        | Mnemonic::Jg
        | Mnemonic::Jmp
        | Mnemonic::Call
        | Mnemonic::Ret
        | Mnemonic::Jrcxz
        | Mnemonic::Jecxz
        | Mnemonic::Rdtsc
        | Mnemonic::Int3
        | Mnemonic::Ud2
        // SSE / SSE2 / SSSE3 / SSE4.1
        | Mnemonic::Movaps
        | Mnemonic::Movups
        | Mnemonic::Movapd
        | Mnemonic::Movupd
        | Mnemonic::Movdqa
        | Mnemonic::Movdqu
        | Mnemonic::Movntps
        | Mnemonic::Movntpd
        | Mnemonic::Movntdq
        | Mnemonic::Movss
        | Mnemonic::Movd
        | Mnemonic::Movq
        | Mnemonic::Addss
        | Mnemonic::Subss
        | Mnemonic::Mulss
        | Mnemonic::Divss
        | Mnemonic::Sqrtss
        | Mnemonic::Minss
        | Mnemonic::Maxss
        | Mnemonic::Comiss
        | Mnemonic::Ucomiss
        | Mnemonic::Addsd
        | Mnemonic::Subsd
        | Mnemonic::Mulsd
        | Mnemonic::Divsd
        | Mnemonic::Sqrtsd
        | Mnemonic::Minsd
        | Mnemonic::Maxsd
        | Mnemonic::Comisd
        | Mnemonic::Ucomisd
        | Mnemonic::Addps
        | Mnemonic::Subps
        | Mnemonic::Mulps
        | Mnemonic::Divps
        | Mnemonic::Sqrtps
        | Mnemonic::Minps
        | Mnemonic::Maxps
        | Mnemonic::Cmpps
        | Mnemonic::Addpd
        | Mnemonic::Subpd
        | Mnemonic::Mulpd
        | Mnemonic::Divpd
        | Mnemonic::Sqrtpd
        | Mnemonic::Minpd
        | Mnemonic::Maxpd
        | Mnemonic::Cmppd
        | Mnemonic::Andps
        | Mnemonic::Andnps
        | Mnemonic::Orps
        | Mnemonic::Xorps
        | Mnemonic::Andpd
        | Mnemonic::Andnpd
        | Mnemonic::Orpd
        | Mnemonic::Xorpd
        | Mnemonic::Pand
        | Mnemonic::Pandn
        | Mnemonic::Por
        | Mnemonic::Pxor
        | Mnemonic::Cvtsi2ss
        | Mnemonic::Cvtsi2sd
        | Mnemonic::Cvtss2sd
        | Mnemonic::Cvtsd2ss
        | Mnemonic::Cvttss2si
        | Mnemonic::Cvttsd2si
        | Mnemonic::Cvtss2si
        | Mnemonic::Cvtsd2si
        | Mnemonic::Cvtdq2ps
        | Mnemonic::Cvttps2dq
        | Mnemonic::Cvtps2dq
        | Mnemonic::Cvtps2pd
        | Mnemonic::Cvtpd2ps
        | Mnemonic::Movmskps
        | Mnemonic::Movmskpd
        | Mnemonic::Shufps
        | Mnemonic::Pshufd
        | Mnemonic::Unpcklps
        | Mnemonic::Unpckhps
        | Mnemonic::Unpcklpd
        | Mnemonic::Unpckhpd
        | Mnemonic::Punpcklbw
        | Mnemonic::Punpckhbw
        | Mnemonic::Punpcklwd
        | Mnemonic::Punpckhwd
        | Mnemonic::Punpckldq
        | Mnemonic::Punpckhdq
        | Mnemonic::Punpcklqdq
        | Mnemonic::Punpckhqdq
        | Mnemonic::Pextrd
        | Mnemonic::Pextrq
        | Mnemonic::Pextrw
        | Mnemonic::Extractps
        | Mnemonic::Pinsrd
        | Mnemonic::Pinsrq
        | Mnemonic::Pinsrw
        | Mnemonic::Insertps
        | Mnemonic::Ptest
        | Mnemonic::Cmpss
        | Mnemonic::Cmpsd
        | Mnemonic::Blendps
        | Mnemonic::Blendpd
        | Mnemonic::Pblendw
        | Mnemonic::Roundss
        | Mnemonic::Roundsd
        | Mnemonic::Pmovzxbw
        | Mnemonic::Pmovzxbd
        | Mnemonic::Pmovzxbq
        | Mnemonic::Pmovzxwd
        | Mnemonic::Pmovzxwq
        | Mnemonic::Pmovzxdq
        | Mnemonic::Pmovsxbw
        | Mnemonic::Pmovsxbd
        | Mnemonic::Pmovsxbq
        | Mnemonic::Pmovsxwd
        | Mnemonic::Pmovsxwq
        | Mnemonic::Pmovsxdq
        | Mnemonic::Pmuludq
        | Mnemonic::Haddps
        | Mnemonic::Haddpd
        | Mnemonic::Hsubps
        | Mnemonic::Packusdw
        | Mnemonic::Packssdw
        | Mnemonic::Pshuflw
        | Mnemonic::Pextrb
        | Mnemonic::Psllw
        | Mnemonic::Psrlw
        | Mnemonic::Psraw
        | Mnemonic::Pslld
        | Mnemonic::Psrld
        | Mnemonic::Psrad
        | Mnemonic::Psllq
        | Mnemonic::Psrlq
        | Mnemonic::Movhlps
        | Mnemonic::Movlhps
        | Mnemonic::Movlps
        | Mnemonic::Movhps
        | Mnemonic::Movlpd
        | Mnemonic::Movhpd
        | Mnemonic::Movsldup
        | Mnemonic::Movshdup
        | Mnemonic::Movddup
        | Mnemonic::Paddb
        | Mnemonic::Paddw
        | Mnemonic::Paddd
        | Mnemonic::Paddq
        | Mnemonic::Psubb
        | Mnemonic::Psubw
        | Mnemonic::Psubd
        | Mnemonic::Psubq
        | Mnemonic::Pcmpeqb
        | Mnemonic::Pcmpeqw
        | Mnemonic::Pcmpeqd
        | Mnemonic::Pcmpeqq
        | Mnemonic::Pcmpgtb
        | Mnemonic::Pcmpgtw
        | Mnemonic::Pcmpgtd
        | Mnemonic::Pcmpgtq
        | Mnemonic::Pmulld
        | Mnemonic::Pminsd
        | Mnemonic::Pmaxsd
        | Mnemonic::Pminud
        | Mnemonic::Pmaxud
        | Mnemonic::Pabsd
        | Mnemonic::Pshufb
        | Mnemonic::Psrldq
        | Mnemonic::Pslldq
        | Mnemonic::Blendvps
        | Mnemonic::Blendvpd
        | Mnemonic::Roundps
        | Mnemonic::Rcpps
        | Mnemonic::Rsqrtps
        | Mnemonic::Rcpss
        | Mnemonic::Rsqrtss
        | Mnemonic::Dpps
        | Mnemonic::Pminsb
        | Mnemonic::Pminsw
        | Mnemonic::Pminub
        | Mnemonic::Pminuw
        | Mnemonic::Pmaxsb
        | Mnemonic::Pmaxsw
        | Mnemonic::Pmaxub
        | Mnemonic::Pmaxuw
        | Mnemonic::Paddsb
        | Mnemonic::Paddsw
        | Mnemonic::Paddusb
        | Mnemonic::Paddusw
        | Mnemonic::Psubsb
        | Mnemonic::Psubsw
        | Mnemonic::Psubusb
        | Mnemonic::Psubusw
        | Mnemonic::Pmullw
        | Mnemonic::Pmulhw
        | Mnemonic::Pmulhuw
        | Mnemonic::Pmaddwd
        | Mnemonic::Packsswb
        | Mnemonic::Packuswb
        | Mnemonic::Pblendvb
        | Mnemonic::Palignr
        | Mnemonic::Pmovmskb
        | Mnemonic::Phaddw
        | Mnemonic::Phaddd
        | Mnemonic::Phsubw
        | Mnemonic::Phsubd
        | Mnemonic::Pshufhw
        | Mnemonic::Psadbw
        | Mnemonic::Pinsrb
        | Mnemonic::Pabsb
        | Mnemonic::Pabsw
        | Mnemonic::Phminposuw
        | Mnemonic::Cvtdq2pd
        | Mnemonic::Cvttpd2dq
        | Mnemonic::Roundpd
        | Mnemonic::Ldmxcsr
        | Mnemonic::Stmxcsr
        | Mnemonic::Movsb
        | Mnemonic::Movsw
        | Mnemonic::Movsq
        | Mnemonic::Stosb
        | Mnemonic::Stosw
        | Mnemonic::Stosd
        | Mnemonic::Stosq => {
            // Special check: exclude non-SSE segment/CR/DR MOV, 16-bit PUSH/POP, far RET/JMP/CALL.
            if matches!(m, Mnemonic::Mov) {
                for op in 0..ins.op_count() {
                    if ins.op_kind(op) == OpKind::Register {
                        if gpr_info(ins.op_register(op)).is_none() {
                            return false;
                        }
                    }
                }
            }
            if matches!(m, Mnemonic::Push | Mnemonic::Pop) {
                if ins.op0_kind() == OpKind::Register && gpr_info(ins.op0_register()).is_none() {
                    return false;
                }
                if ins.op0_kind() == OpKind::Memory && ins.memory_size().size() != 8 {
                    return false;
                }
            }
            if matches!(m, Mnemonic::Call | Mnemonic::Jmp) {
                if matches!(
                    ins.op0_kind(),
                    OpKind::FarBranch16 | OpKind::FarBranch32
                ) {
                    return false;
                }
            }
            // Exclude non-64/32/16/8 weird widths on memory ops or YMM/ZMM registers
            for op in 0..ins.op_count() {
                if ins.op_kind(op) == OpKind::Register {
                    let r = ins.op_register(op);
                    if r.is_ymm() || r.is_zmm() || r.is_mm() || r.is_st() {
                        return false;
                    }
                }
            }
            // Exclude segment overrides other than None / FS / GS
            if !matches!(
                ins.segment_prefix(),
                Register::None | Register::DS | Register::SS | Register::CS | Register::ES | Register::FS | Register::GS
            ) {
                return false;
            }
            // Check shift/rotate: only support imm or CL (no weird encodings)
            if matches!(m, Mnemonic::Rol | Mnemonic::Ror) {
                // Only accept if flags are dead after (checked below).
            }
            true
        }
        Mnemonic::Movsd => {
            // Both SSE MOVSD (2 ops) and string MOVSD (0 ops or mem-mem) supported!
            if is_string_movsd(ins) {
                true // string MOVSD -> rep_tramp
            } else {
                // SSE MOVSD
                for op in 0..ins.op_count() {
                    if ins.op_kind(op) == OpKind::Register && !ins.op_register(op).is_xmm() {
                        return false;
                    }
                }
                true
            }
        }
        _ => false,
    }
}

/// What FlagMode does executing `ins` (given current `mode` and `live_after`) produce?
/// Returns `Err(())` if this instruction's flag semantics cannot be represented cleanly in hardware NZCV.
fn step_flag_mode(ins: &Instruction, cur: FlagMode, live_after: u32) -> Result<FlagMode, ()> {
    let m = ins.mnemonic();
    let reads = ins.rflags_read();

    // AF is never supported in NZCV.
    if (reads & RflagsBits::AF) != 0 {
        return Err(());
    }
    // PF is only supported directly after FloatCmp (UCOMISS/UCOMISD -> JP/JNP/CMOVP/SETP).
    if (reads & RflagsBits::PF) != 0 && cur != FlagMode::FloatCmp {
        return Err(());
    }
    // Any arithmetic flag read requires a known valid FlagMode.
    if (reads & (RflagsBits::CF | RflagsBits::ZF | RflagsBits::SF | RflagsBits::OF | RflagsBits::PF)) != 0
        && cur == FlagMode::Unknown
    {
        return Err(());
    }
    // Conditional branches/set/cmov reading signed/overflow flags after FloatCmp are nonsensical.
    if cur == FlagMode::FloatCmp
        && (reads & (RflagsBits::SF | RflagsBits::OF)) != 0
    {
        return Err(());
    }

    // The helper for string instructions doesn't preserve NZCV.
    if ins.has_rep_prefix() || ins.has_repe_prefix() || ins.has_repne_prefix()
        || matches!(
            m,
            Mnemonic::Movsb | Mnemonic::Movsw | Mnemonic::Movsq
            | Mnemonic::Stosb | Mnemonic::Stosw | Mnemonic::Stosd | Mnemonic::Stosq
        )
        || is_string_movsd(ins)
    {
        // With flags that are read later, `lower_insn` keeps them.
        return Ok(if live_after == 0 { FlagMode::Unknown } else { cur });
    }

    match m {
        Mnemonic::Call => Ok(FlagMode::Unknown),
        Mnemonic::Sub | Mnemonic::Cmp => {
            if live_after == 0 && m == Mnemonic::Sub {
                Ok(FlagMode::Unknown)
            } else {
                Ok(FlagMode::SubInverted)
            }
        }
        Mnemonic::Add => {
            if live_after == 0 {
                Ok(FlagMode::Unknown)
            } else {
                Ok(FlagMode::AddNormal)
            }
        }
        Mnemonic::Adc => Ok(if live_after == 0 { FlagMode::Unknown } else { FlagMode::AddNormal }),
        Mnemonic::Sbb => Ok(if live_after == 0 { FlagMode::Unknown } else { FlagMode::SubInverted }),
        Mnemonic::Neg => {
            if live_after == 0 {
                Ok(FlagMode::Unknown)
            } else {
                Ok(FlagMode::SubInverted)
            }
        }
        Mnemonic::Inc => {
            if live_after == 0 {
                Ok(FlagMode::Unknown)
            } else if (live_after & RflagsBits::CF) != 0 {
                if ins.has_lock_prefix() || cur == FlagMode::Unknown || cur == FlagMode::FloatCmp {
                    return Err(());
                }
                Ok(FlagMode::AddNormal)
            } else {
                Ok(FlagMode::AddNormal)
            }
        }
        Mnemonic::Dec => {
            if live_after == 0 {
                Ok(FlagMode::Unknown)
            } else if (live_after & RflagsBits::CF) != 0 {
                if ins.has_lock_prefix() || cur == FlagMode::Unknown || cur == FlagMode::FloatCmp {
                    return Err(());
                }
                Ok(FlagMode::AddNormal)
            } else {
                Ok(FlagMode::SubInverted)
            }
        }
        Mnemonic::Test | Mnemonic::And => {
            if live_after == 0 && m == Mnemonic::And {
                Ok(FlagMode::Unknown)
            } else {
                // 32/64-bit ANDS -> C=0 (AddNormal); 8/16-bit CMP -> C=1 (SubInverted).
                let w = op_byte_size(ins, 0);
                Ok(if w >= 4 { FlagMode::AddNormal } else { FlagMode::SubInverted })
            }
        }
        Mnemonic::Or | Mnemonic::Xor => {
            if live_after == 0 {
                Ok(FlagMode::Unknown)
            } else {
                // ORR/EOR + CMP #0 -> C=1, V=0 (SubInverted, CF=0, OF=0!).
                Ok(FlagMode::SubInverted)
            }
        }
        Mnemonic::Comiss | Mnemonic::Ucomiss | Mnemonic::Comisd | Mnemonic::Ucomisd => {
            Ok(FlagMode::FloatCmp)
        }
        Mnemonic::Ptest => {
            if (live_after & (RflagsBits::SF | RflagsBits::OF | RflagsBits::PF)) != 0 {
                return Err(());
            }
            Ok(FlagMode::AddNormal)
        }
        Mnemonic::Cmpxchg => Ok(FlagMode::SubInverted),
        Mnemonic::Cmpxchg16b => {
            if (live_after & !RflagsBits::ZF) != 0 {
                return Err(());
            }
            Ok(FlagMode::SubInverted)
        }
        Mnemonic::Xadd => Ok(if live_after == 0 { FlagMode::Unknown } else { FlagMode::AddNormal }),
        Mnemonic::Shl | Mnemonic::Sal | Mnemonic::Shr | Mnemonic::Sar => {
            if live_after == 0 {
                Ok(FlagMode::Unknown)
            } else if (live_after & (RflagsBits::CF | RflagsBits::OF)) != 0 {
                // Immediate shifts (1..w*8-1) can compute CF cleanly; fall back if OF or var-count CF is needed.
                if (live_after & RflagsBits::OF) != 0 {
                    return Err(());
                }
                if !matches!(ins.op1_kind(), OpKind::Immediate8) {
                    return Err(());
                }
                Ok(FlagMode::AddNormal)
            } else {
                // Only ZF/SF needed!
                if !matches!(ins.op1_kind(), OpKind::Immediate8) {
                    return Err(());
                }
                Ok(FlagMode::SubInverted)
            }
        }
        Mnemonic::Rol | Mnemonic::Ror | Mnemonic::Shld | Mnemonic::Shrd => {
            if live_after == 0 {
                Ok(FlagMode::Unknown)
            } else {
                Err(())
            }
        }
        Mnemonic::Bt | Mnemonic::Bts | Mnemonic::Btr | Mnemonic::Btc => {
            if live_after == 0 {
                Ok(FlagMode::Unknown)
            } else if (live_after & !RflagsBits::CF) != 0 {
                Err(())
            } else {
                Ok(FlagMode::AddNormal)
            }
        }
        Mnemonic::Bsf | Mnemonic::Bsr | Mnemonic::Tzcnt | Mnemonic::Lzcnt => {
            if live_after == 0 {
                Ok(FlagMode::Unknown)
            } else if (live_after & !RflagsBits::ZF) != 0 {
                Err(())
            } else {
                Ok(FlagMode::SubInverted)
            }
        }
        Mnemonic::Popcnt => {
            if live_after == 0 {
                Ok(FlagMode::Unknown)
            } else if (live_after & !RflagsBits::ZF) != 0 {
                Err(())
            } else {
                Ok(FlagMode::SubInverted)
            }
        }
        // CF and OF say whether the upper half is in use; x86 leaves the others undefined.
        Mnemonic::Mul if live_after != 0 && live_after & !(RflagsBits::CF | RflagsBits::OF) == 0 => Ok(FlagMode::AddNormal),
        Mnemonic::Mul | Mnemonic::Imul | Mnemonic::Div | Mnemonic::Idiv => {
            if live_after == 0 {
                Ok(FlagMode::Unknown)
            } else {
                Err(())
            }
        }
        // Instructions that do NOT modify arithmetic flags preserve `cur`!
        _ => Ok(cur),
    }
}

#[inline]
fn op_byte_size(ins: &Instruction, op: u32) -> u32 {
    match ins.op_kind(op) {
        OpKind::Register => {
            let r = ins.op_register(op);
            if let Some((_, w, _)) = gpr_info(r) {
                w as u32
            } else {
                r.size() as u32
            }
        }
        OpKind::Memory => ins.memory_size().size() as u32,
        OpKind::Immediate8 | OpKind::Immediate8to16 | OpKind::Immediate8to32 | OpKind::Immediate8to64 => {
            op_byte_size(ins, 0)
        }
        OpKind::Immediate16 => 2,
        OpKind::Immediate32 | OpKind::Immediate32to64 => op_byte_size(ins, 0),
        OpKind::Immediate64 => 8,
        _ => 8,
    }
}

/// Analyze whether `decoded` can be compiled cleanly to Direct AArch64 Dynarec,
/// returning per-block entry `FlagMode` map if eligible.
fn analyze_dynarec(
    decoded: &DecodedFunction,
    live_flags: &HashMap<u64, u32>,
    block_live_in: &HashMap<u64, u32>,
) -> Option<HashMap<u64, FlagMode>> {
    analyze(decoded, live_flags, block_live_in, None)
}

/// Every reason why `decoded` can't be compiled here, for bg3-aot's BG3_AOT_WHY.
pub fn why_not(decoded: &DecodedFunction) -> std::collections::BTreeSet<String> {
    let mut why = Default::default();
    let (live_flags, block_live_in) = compute_live_flags_detailed(decoded, 0, true);
    analyze(decoded, &live_flags, &block_live_in, Some(&mut why));
    why
}

fn analyze(
    decoded: &DecodedFunction,
    live_flags: &HashMap<u64, u32>,
    block_live_in: &HashMap<u64, u32>,
    mut why: Option<&mut std::collections::BTreeSet<String>>,
) -> Option<HashMap<u64, FlagMode>> {
    // Entry must not have live-in flags.
    if block_live_in.get(&decoded.entry).copied().unwrap_or(0) != 0 {
        let Some(why) = why.as_mut() else {
            FALLBACK_REASON_FLAGS.fetch_add(1, Ordering::Relaxed);
            return None;
        };
        why.insert("flags at the entry".into());
    }

    // 1. Check every instruction's mnemonic/operand support.
    for ins in decoded.instructions.values() {
        if !is_supported_mnemonic(ins) {
            let Some(why) = why.as_mut() else {
                record_fallback_mnemonic(ins.mnemonic());
                return None;
            };
            why.insert(format!("{:?} at {:x}", ins.code(), ins.ip()));
        }
    }

    // 2. Build basic blocks and propagate FlagMode across CFG edges.
    let mut starts: Vec<u64> = decoded
        .block_starts
        .iter()
        .copied()
        .filter(|s| decoded.instructions.contains_key(s))
        .collect();
    starts.sort_unstable();
    let start_set: std::collections::HashSet<u64> = starts.iter().copied().collect();

    let mut blk_in: HashMap<u64, FlagMode> = HashMap::with_capacity(starts.len());
    blk_in.insert(decoded.entry, FlagMode::Unknown);
    // The jump through a table uses the host's flags, so its targets can't expect any. Neither can exception handlers.
    for &t in decoded.jump_tables.values().flat_map(|t| &t.targets).chain(&decoded.landing_pads) {
        if block_live_in.get(&t).copied().unwrap_or(0) != 0 {
            let Some(why) = why.as_mut() else {
                FALLBACK_REASON_FLAGS.fetch_add(1, Ordering::Relaxed);
                return None;
            };
            why.insert(format!("flags at a jump table's target or handler {t:x}"));
        }
        if start_set.contains(&t) {
            blk_in.insert(t, FlagMode::Unknown);
        }
    }

    // Fixpoint propagation of FlagMode across internal CFG edges.
    loop {
        let mut changed = false;
        for &start in &starts {
            let Some(&entry_mode) = blk_in.get(&start) else {
                continue;
            };
            let mut mode = entry_mode;
            let mut pc = start;
            let mut succs = [None, None];
            while let Some(ins) = decoded.instructions.get(&pc) {
                if pc != start && start_set.contains(&pc) {
                    succs[0] = Some(pc);
                    break;
                }
                let live_after = live_flags.get(&pc).copied().unwrap_or(0);
                mode = match step_flag_mode(ins, mode, live_after) {
                    Ok(nm) => nm,
                    Err(()) => {
                        let Some(why) = why.as_mut() else {
                            FALLBACK_REASON_FLAGS.fetch_add(1, Ordering::Relaxed);
                            return None;
                        };
                        if !(mode == FlagMode::Unknown && ins.rflags_read() != 0) {
                            why.insert(format!("flags of {:?} {mode:?} live {live_after:x} at {:x}", ins.code(), ins.ip()));
                        } else {
                            why.insert(format!("(unknown flags) {:?} at {:x}", ins.code(), ins.ip()));
                        }
                        FlagMode::Unknown
                    }
                };
                match ins.flow_control() {
                    FlowControl::UnconditionalBranch => {
                        let t = ins.near_branch_target();
                        if start_set.contains(&t) {
                            succs[0] = Some(t);
                        }
                        break;
                    }
                    FlowControl::ConditionalBranch => {
                        let t = ins.near_branch_target();
                        let f = ins.next_ip();
                        if start_set.contains(&t) {
                            succs[0] = Some(t);
                        }
                        if start_set.contains(&f) {
                            succs[1] = Some(f);
                        }
                        break;
                    }
                    FlowControl::Return
                    | FlowControl::IndirectBranch
                    | FlowControl::Exception => break,
                    FlowControl::Interrupt if ins.mnemonic() != Mnemonic::Int3 => break,
                    _ => pc = ins.next_ip(),
                }
            }

            for s in succs.into_iter().flatten() {
                let s_live_in = block_live_in.get(&s).copied().unwrap_or(0);
                let pushed = if s_live_in == 0 { FlagMode::Unknown } else { mode };
                if let Some(&prev) = blk_in.get(&s) {
                    if prev != pushed {
                        // Allow AddNormal/SubInverted merge ONLY if CF and PF are NOT live-in!
                        let cf_pf_live = (s_live_in & (RflagsBits::CF | RflagsBits::PF)) != 0;
                        let both_int = matches!(
                            (prev, pushed),
                            (FlagMode::AddNormal, FlagMode::SubInverted)
                                | (FlagMode::SubInverted, FlagMode::AddNormal)
                        );
                        if !cf_pf_live && both_int {
                            // Compatible (N, Z, V identical in AddNormal and SubInverted).
                        } else {
                            let Some(why) = why.as_mut() else {
                                FALLBACK_REASON_FLAGS.fetch_add(1, Ordering::Relaxed);
                                return None;
                            };
                            why.insert(format!("two kinds of flags {prev:?} {pushed:?} live {s_live_in:x} at {s:x}"));
                        }
                    }
                } else {
                    blk_in.insert(s, pushed);
                    changed = true;
                }
            }
        }
        if !changed {
            break;
        }
    }

    // Ensure every reachable block was visited (unreachable blocks get Unknown).
    for &s in &starts {
        blk_in.entry(s).or_insert(FlagMode::Unknown);
    }

    Some(blk_in)
}

// ============================================================================
// Direct AArch64 Emitter
// ============================================================================

struct ColdCallStub {
    /// For the table: where to go if the function isn't in its first place, and to where that returns.
    miss_lbl: Option<(usize, usize)>,
    finish_lbl: usize,
    post_call_lbl: usize,
    resume_pc: u64,
}

struct ColdDirectCallStub {
    stub_lbl: usize,
    finish_lbl: usize,
    post_call_lbl: usize,
    target_va: u64,
    resume_pc: u64,
}

struct ColdDirectTailStub {
    stub_lbl: usize,
    target_va: u64,
}

struct ColdTailStub {
    lbl: usize,
    target_va: u64,
}

/// An ordered load or store at an address that isn't a multiple of its size, which `LDAR` and `STLR` can't do.
struct ColdUnaligned {
    lbl: usize,
    done: usize,
    store: bool,
    reg: u32,
    addr_reg: u32,
    size: u32,
}

#[derive(Clone)]
struct InlineLeaf {
    starts: Vec<u64>, // entry first, then sorted internal blocks
    instructions: std::collections::BTreeMap<u64, Instruction>,
    live_flags: HashMap<u64, u32>,
    lanes: HashMap<u64, lanes::After>,
    blk_modes: HashMap<u64, FlagMode>,
}

struct DynarecCompiler<'a> {
    a: Arm64Asm,
    pe: Option<&'a MappedPe>,
    decoded: &'a DecodedFunction,
    live_flags: &'a HashMap<u64, u32>,
    /// The parts of the XMM registers that are read after each instruction, and after the present one.
    lanes: HashMap<u64, lanes::After>,
    lanes_after: lanes::After,
    inlined_leaves: HashMap<u64, InlineLeaf>,
    blk_labels: HashMap<u64, usize>,
    inline_ret_lbl: Option<usize>,
    has_calls: bool,
    arm_tso: bool,
    /// Only accesses near these addresses are ordered; `None`: all (`tso_near`).
    tso_near: Option<Vec<u64>>,
    early_ret_lbl: usize,
    shared_finish_lbl: usize,
    /// Start of the block that is emitted right after the current one.
    next_start: Option<u64>,
    cold_calls: Vec<ColdCallStub>,
    cold_direct_calls: Vec<ColdDirectCallStub>,
    cold_direct_tails: Vec<ColdDirectTailStub>,
    cold_tails: Vec<ColdTailStub>,
    cold_unaligned: Vec<ColdUnaligned>,
    direct_branches: Vec<(u32, u64, bool)>,
}

/// Check if a direct call target inside `pe` is a small self-contained leaf function
/// (`<= 24` insns, `<= 5` internal basic blocks, e.g. C++ null-check getters / clamps / ECS accessors)
/// that never touches `RSP` (other than `RET`) and has no external branches/calls, so we can inline
/// its full mini-CFG directly at the `CALL` site (zero push/pop, zero BL/RET, zero return check!).
fn try_decode_inline_leaf(pe: &MappedPe, entry_pc: u64, target: u64) -> Option<InlineLeaf> {
    if target == entry_pc || !pe.contains_code(target) || pe.is_eh_entry(target) {
        return None;
    }
    let slice = pe.slice_from(target, 192)?;
    let end_va = target + slice.len() as u64;

    let mut instructions: std::collections::BTreeMap<u64, Instruction> = std::collections::BTreeMap::new();
    let mut block_starts: std::collections::BTreeSet<u64> = std::collections::BTreeSet::new();
    let mut worklist: std::collections::VecDeque<u64> = std::collections::VecDeque::new();
    let mut visited: std::collections::HashSet<u64> = std::collections::HashSet::new();
    let mut factory = InstructionInfoFactory::new();

    block_starts.insert(target);
    worklist.push_back(target);

    while let Some(start_pc) = worklist.pop_front() {
        if !visited.insert(start_pc) {
            continue;
        }
        if block_starts.len() > 5 {
            return None;
        }
        let mut pc = start_pc;
        loop {
            if pc < target || pc >= end_va {
                return None;
            }
            if instructions.contains_key(&pc) {
                break;
            }
            if instructions.len() >= 24 {
                return None;
            }
            let off = (pc - target) as usize;
            let mut dec = Decoder::with_ip(64, &slice[off..], pc, DecoderOptions::NONE);
            if !dec.can_decode() {
                return None;
            }
            let ins = dec.decode();
            if ins.is_invalid() || ins.len() == 0 {
                return None;
            }
            let m = ins.mnemonic();
            if m == Mnemonic::Ret {
                if ins.op_count() != 0 {
                    return None; // RET imm16 modifies RSP
                }
                instructions.insert(pc, ins);
                break;
            }
            if ins.has_lock_prefix()
                || ins.has_rep_prefix()
                || ins.has_repe_prefix()
                || ins.has_repne_prefix()
                || matches!(
                    m,
                    Mnemonic::Push
                        | Mnemonic::Pop
                        | Mnemonic::Leave
                        | Mnemonic::Div
                        | Mnemonic::Idiv
                        | Mnemonic::Cmpxchg16b
                        | Mnemonic::Movsb
                        | Mnemonic::Movsw
                        | Mnemonic::Movsq
                        | Mnemonic::Stosb
                        | Mnemonic::Stosw
                        | Mnemonic::Stosd
                        | Mnemonic::Stosq
                        | Mnemonic::Ud2
                        | Mnemonic::Int3
                        | Mnemonic::Pause
                )
                || is_string_movsd(&ins)
            {
                return None;
            }
            if !is_supported_mnemonic(&ins) {
                return None;
            }
            // Reject any instruction reading or writing RSP (e.g. stack frame / stack args).
            if matches!(ins.memory_base(), Register::RSP | Register::ESP)
                || matches!(ins.memory_index(), Register::RSP | Register::ESP)
            {
                return None;
            }
            let info = factory.info(&ins);
            for ur in info.used_registers() {
                if matches!(ur.register(), Register::RSP | Register::ESP | Register::SP | Register::SPL) {
                    return None;
                }
            }
            instructions.insert(pc, ins);

            match ins.flow_control() {
                FlowControl::Next => {
                    pc = ins.next_ip();
                }
                FlowControl::UnconditionalBranch => {
                    if !matches!(
                        ins.op0_kind(),
                        OpKind::NearBranch64 | OpKind::NearBranch32 | OpKind::NearBranch16
                    ) {
                        return None;
                    }
                    let t = ins.near_branch_target();
                    if t < target || t >= end_va {
                        return None;
                    }
                    block_starts.insert(t);
                    worklist.push_back(t);
                    break;
                }
                FlowControl::ConditionalBranch => {
                    let t = ins.near_branch_target();
                    let f = ins.next_ip();
                    if t < target || t >= end_va || f < target || f >= end_va {
                        return None;
                    }
                    block_starts.insert(t);
                    block_starts.insert(f);
                    worklist.push_back(t);
                    worklist.push_back(f);
                    break;
                }
                _ => return None,
            }
        }
    }

    if instructions.is_empty() || block_starts.len() > 5 {
        return None;
    }
    // Every block start must have decoded cleanly.
    if !block_starts.iter().all(|s| instructions.contains_key(s)) {
        return None;
    }

    let mini = DecodedFunction {
        entry: target,
        bound_lo: target,
        bound_hi: end_va,
        instructions,
        block_starts,
        jump_tables: Default::default(),
        landing_pads: Vec::new(),
    };
    let (live_flags, block_live_in) = compute_live_flags_detailed(&mini, 0, true);
    let blk_modes = analyze_dynarec(&mini, &live_flags, &block_live_in)?;
    let lanes = lanes::analyze(&mini);

    let mut starts: Vec<u64> = mini.block_starts.into_iter().collect();
    if let Some(pos) = starts.iter().position(|&s| s == target) {
        starts.remove(pos);
        starts.insert(0, target);
    }

    Some(InlineLeaf {
        starts,
        instructions: mini.instructions,
        live_flags,
        lanes,
        blk_modes,
    })
}

/// x86 bytes around a synchronizing instruction in which accesses are ordered, and from how many instructions on a function is large.
const TSO_NEAR: u64 = 400;
const TSO_LARGE: usize = 320;

/// `SE64_JIT_TSO_NEAR=1`: the synchronizing instructions of a large function, around which alone its accesses are ordered. Without it a
/// single XCHG orders all of them, in the largest function that records drawing commands 5,000 instructions. With a LOCK XADD in its place
/// large functions have plain accesses anyway (`function_needs_arm_tso`), so this is no new kind of risk, but not strictly right.
fn tso_near(decoded: &DecodedFunction) -> Option<Vec<u64>> {
    static ON: std::sync::OnceLock<bool> = std::sync::OnceLock::new();
    let on = *ON.get_or_init(|| std::env::var("SE64_JIT_TSO_NEAR").is_ok_and(|v| v == "1"));
    (on && decoded.instructions.len() > TSO_LARGE).then(|| sync_points(decoded))
}
fn sync_points(decoded: &DecodedFunction) -> Vec<u64> {
    let memory = |i: &Instruction| i.op0_kind() == OpKind::Memory || i.op1_kind() == OpKind::Memory;
    decoded
        .instructions
        .iter()
        .filter(|(_, i)| match i.mnemonic() {
            Mnemonic::Pause | Mnemonic::Cmpxchg | Mnemonic::Cmpxchg16b => true,
            Mnemonic::Xchg => memory(i),
            _ => false,
        })
        .map(|(&at, _)| at)
        .collect()
}

impl<'a> DynarecCompiler<'a> {
    fn new(
        pe: Option<&'a MappedPe>,
        decoded: &'a DecodedFunction,
        live_flags: &'a HashMap<u64, u32>,
        arm_tso: bool,
    ) -> Self {
        // Pre-scan direct CALL targets to see which ones can be inlined as zero-overhead leaves!
        let mut inlined_leaves: HashMap<u64, InlineLeaf> = HashMap::new();
        if let Some(pe_ref) = pe {
            for ins in decoded.instructions.values() {
                if ins.mnemonic() == Mnemonic::Call
                    && matches!(
                        ins.op0_kind(),
                        OpKind::NearBranch64 | OpKind::NearBranch32 | OpKind::NearBranch16
                    )
                {
                    let tva = ins.near_branch_target();
                    if !inlined_leaves.contains_key(&tva) {
                        if let Some(leaf) = try_decode_inline_leaf(pe_ref, decoded.entry, tva) {
                            inlined_leaves.insert(tva, leaf);
                        }
                    }
                }
            }
        }

        let mut has_calls = false;
        for ins in decoded.instructions.values() {
            let is_inlined_call = ins.mnemonic() == Mnemonic::Call
                && matches!(
                    ins.op0_kind(),
                    OpKind::NearBranch64 | OpKind::NearBranch32 | OpKind::NearBranch16
                )
                && inlined_leaves.contains_key(&ins.near_branch_target());
            if (!is_inlined_call
                && matches!(ins.flow_control(), FlowControl::Call | FlowControl::IndirectCall))
                || ins.has_rep_prefix()
                || ins.has_repe_prefix()
                || ins.has_repne_prefix()
                || matches!(
                    ins.mnemonic(),
                    Mnemonic::Div
                        | Mnemonic::Idiv
                        | Mnemonic::Cmpxchg16b
                        | Mnemonic::Movsb
                        | Mnemonic::Movsw
                        | Mnemonic::Movsq
                        | Mnemonic::Stosb
                        | Mnemonic::Stosw
                        | Mnemonic::Stosd
                        | Mnemonic::Stosq
                )
                || is_string_movsd(ins)
            {
                has_calls = true;
                break;
            }
        }
        let mut a = Arm64Asm::new(decoded.instructions.len() * 4 + 32);
        let early_ret_lbl = a.new_label();
        let shared_finish_lbl = a.new_label();
        let mut blk_labels = HashMap::with_capacity(decoded.block_starts.len());
        for &s in &decoded.block_starts {
            if decoded.instructions.contains_key(&s) {
                blk_labels.insert(s, a.new_label());
            }
        }
        Self {
            a,
            pe,
            decoded,
            live_flags,
            lanes: lanes::analyze(decoded),
            lanes_after: lanes::After { read: lanes::ALL, zero: 0 },
            inlined_leaves,
            blk_labels,
            inline_ret_lbl: None,
            has_calls,
            arm_tso,
            tso_near: if arm_tso { tso_near(decoded) } else { None },
            early_ret_lbl,
            shared_finish_lbl,
            next_start: None,
            cold_calls: Vec::new(),
            cold_direct_calls: Vec::new(),
            cold_direct_tails: Vec::new(),
            cold_tails: Vec::new(),
            cold_unaligned: Vec::new(),
            direct_branches: Vec::new(),
        }
    }

    // ------------------------------------------------------------------
    // Effective Address & Folded Load/Store Helpers (clobber only T4, T5)
    // ------------------------------------------------------------------

    /// Compute full guest memory effective address into `dst`. Clobbers only `T5`.
    fn compute_ea(&mut self, ins: &Instruction, dst: u32) {
        self.compute_ea_sized(ins, dst, true)
    }

    /// `sf` false: only the low 32 bits, zero-extended. `dst` may be one of the address's own registers.
    fn compute_ea_sized(&mut self, ins: &Instruction, dst: u32, sf: bool) {
        // Scratch for wide displacements and GS. It must differ from `dst`, which holds the partial sum.
        let tmp = if dst == T5 { T4 } else { T5 };
        let disp = ins.memory_displacement64();
        let reg = |r: Register| if r == Register::None || r == Register::RIP { None } else { gpr_info(r) };
        let (base, idx) = (reg(ins.memory_base()), reg(ins.memory_index()));
        // With 32-bit registers the whole sum has 32 bits.
        let sf = sf && base.or(idx).is_none_or(|(_, w, _)| w == 8);
        let sh = ins.memory_index_scale().trailing_zeros();
        match (base, idx) {
            (Some((b, ..)), Some((i, ..))) => self.a.add_reg_lsl(sf, dst, b as u32, i as u32, sh),
            (Some((b, ..)), None) if disp == 0 || dst == b as u32 => {
                if dst != b as u32 || !sf {
                    self.a.mov_reg(sf, dst, b as u32);
                }
            }
            (Some((b, ..)), None) => self.a.add_i64(sf, dst, b as u32, disp as i64, tmp),
            (None, Some((i, ..))) if sh == 0 => {
                if dst != i as u32 || !sf {
                    self.a.mov_reg(sf, dst, i as u32);
                }
            }
            (None, Some((i, ..))) => self.a.lsl_imm(sf, dst, i as u32, sh),
            (None, None) if sf => self.a.mov_imm64(dst, disp),
            (None, None) => self.a.mov_imm32(dst, disp as u32),
        }
        let added = matches!((base, idx), (None, None)) || matches!((base, idx), (Some((b, ..)), None) if dst != b as u32);
        if !added && disp != 0 {
            self.a.add_i64(sf, dst, dst, disp as i64, tmp);
        }
        let seg = ins.segment_prefix();

        match seg {
            Register::FS => {
                self.a.add_reg(true, dst, dst, FS_REG);
            }
            Register::GS => {
                self.a.ldr_uimm(tmp, CPU_REG, 464, 8);
                self.a.add_reg(true, dst, dst, tmp);
            }
            _ => {}
        }
    }

    /// True if `[reg, #off]` fits one load or store of `size` bytes (scaled unsigned or unscaled signed offset).
    #[inline]
    fn offset_fits(off: i64, size: u32) -> bool {
        (off >= 0 && off < 4096 * size as i64 && off & (size as i64 - 1) == 0) || (-256..=255).contains(&off)
    }

    /// Address of `ins` as `(reg, offset)` with an offset that passes `offset_fits`, in as few instructions as
    /// possible: `[base + idx*s + disp]` is one `add` plus the access. Uses `dst` if it needs a register. Not for TSO
    /// accesses: LDAR/STLR take no offset.
    fn ea_with_offset(&mut self, ins: &Instruction, dst: u32, size: u32) -> (u32, i64) {
        let (base, idx) = (ins.memory_base(), ins.memory_index());
        let wide = |r: Register| gpr_info(r).filter(|&(_, w, _)| w == 8).map(|(i, _, _)| i as u32);
        let seg = matches!(ins.segment_prefix(), Register::FS | Register::GS);
        if base == Register::RIP && !seg {
            // Global data. Most of the address's low 16 bits can go into the access, which saves loading them.
            let at = ins.memory_displacement64();
            let low = (at & 0xFFFF) as i64;
            if low != 0 && Self::offset_fits(low, size) {
                self.a.mov_imm64(dst, at & !0xFFFF);
                return (dst, low);
            }
        }
        let breg = if base == Register::None || base == Register::RIP { None } else { wide(base) };
        let ireg = if idx == Register::None { None } else { wide(idx) };
        let (Some(b), false) = (breg, seg || (idx != Register::None && ireg.is_none())) else {
            self.compute_ea(ins, dst);
            return (dst, 0);
        };
        let mut reg = b;
        if let Some(i) = ireg {
            self.a.add_reg_lsl(true, dst, b, i, ins.memory_index_scale().trailing_zeros());
            reg = dst;
        }
        let disp = ins.memory_displacement64() as i64;
        if Self::offset_fits(disp, size) {
            return (reg, disp);
        }
        if disp > 0 && disp < 1 << 24 && Self::offset_fits(disp & 0xFFF, size) {
            self.a.add_imm(true, dst, reg, (disp >> 12) as u32, true);
            return (dst, disp & 0xFFF);
        }
        self.a.add_i64(true, dst, reg, disp, if dst == T5 { T4 } else { T5 });
        (dst, 0)
    }

    #[inline]
    fn needs_tso_for_mem(&self, ins: &Instruction) -> bool {
        if !self.arm_tso {
            return false;
        }
        // Thread-private stack / RIP-relative .rodata / FS TLS never need LDAR/STLR.
        if matches!(ins.memory_base(), Register::RSP | Register::RBP | Register::RIP)
            || ins.segment_prefix() == Register::FS
        {
            return false;
        }
        match &self.tso_near {
            // What isn't of this function is a leaf put into it, and stays ordered.
            Some(near) if self.decoded.instructions.contains_key(&ins.ip()) => near.iter().any(|&at| at.abs_diff(ins.ip()) <= TSO_NEAR),
            _ => true,
        }
    }

    /// Try to represent a memory operand as `(base_reg, offset)` for 1-insn folded LDR/STR!
    fn try_simple_mem(&self, ins: &Instruction) -> Option<(u32, i64)> {
        if self.needs_tso_for_mem(ins) {
            return None;
        }
        if ins.segment_prefix() == Register::GS || ins.memory_index() != Register::None {
            return None;
        }
        let base = ins.memory_base();
        if ins.segment_prefix() == Register::FS {
            // fs:0x28 is read twice in every function with a stack protector.
            return (base == Register::None).then(|| (FS_REG, ins.memory_displacement64() as i64));
        }
        if base == Register::None || base == Register::RIP {
            return None;
        }
        let (bidx, bw, _) = gpr_info(base)?;
        if bw != 8 {
            return None;
        }
        Some((bidx as u32, ins.memory_displacement64() as i64))
    }

    /// Try to represent `[base + idx*scale]` (disp==0, scale==1 or scale==size, 64-bit base & idx)
    /// for 1-instruction ARM64 register-offset `LDR/STR [Xn, Xm, LSL #sh]`!
    fn try_indexed_mem(&self, ins: &Instruction, size: u32) -> Option<(u32, u32, bool)> {
        if self.needs_tso_for_mem(ins) {
            return None;
        }
        if matches!(ins.segment_prefix(), Register::FS | Register::GS) {
            return None;
        }
        if ins.memory_displacement64() != 0 {
            return None;
        }
        let base = ins.memory_base();
        let idx = ins.memory_index();
        if base == Register::None || base == Register::RIP || idx == Register::None {
            return None;
        }
        let (bidx, bw, _) = gpr_info(base)?;
        let (iidx, iw, _) = gpr_info(idx)?;
        if bw != 8 || iw != 8 {
            return None;
        }
        let scale = ins.memory_index_scale();
        if scale == 1 {
            Some((bidx as u32, iidx as u32, false))
        } else if scale == size {
            Some((bidx as u32, iidx as u32, true))
        } else {
            None
        }
    }

    /// Branches to a stub at the end of the function if `addr_reg` isn't a multiple of `size`. The usual way has no jump.
    /// Leaves the flags alone. `addr_reg` must not be `tmp_reg`.
    fn unaligned_elsewhere(&mut self, store: bool, reg: u32, addr_reg: u32, size: u32, tmp_reg: u32) -> usize {
        let (lbl, done) = (self.a.new_label(), self.a.new_label());
        self.a.ubfx(false, tmp_reg, addr_reg, 0, size.trailing_zeros());
        self.a.cbnz(false, tmp_reg, lbl);
        self.cold_unaligned.push(ColdUnaligned { lbl, done, store, reg, addr_reg, size });
        done
    }

    /// `LDAPR`, or `DMB ISH + LDR + DMB ISH` for an unaligned address. x86 lets a load overtake earlier stores, and an `LDAR` would
    /// wait for each `STLR` before it. x86 also keeps a load behind an earlier locked instruction; Arm's memory model does that for
    /// `LDAPR` as well, as those are `CASAL`, `SWPAL`, `LDADDAL` and the like (herdtools7, aarch64hwreqs.cat, "bob").
    fn emit_tso_load(&mut self, dst: u32, addr_reg: u32, size: u32, tmp_reg: u32) {
        if size == 1 {
            self.a.ldapr(dst, addr_reg, 1);
            return;
        }
        let done = self.unaligned_elsewhere(false, dst, addr_reg, size, tmp_reg);
        self.a.ldapr(dst, addr_reg, size);
        self.a.bind(done);
    }

    /// `STLR`, or `DMB ISH + STR + DMB ISH` for an unaligned address.
    fn emit_tso_store(&mut self, src: u32, addr_reg: u32, size: u32, tmp_reg: u32) {
        if size == 1 {
            self.a.stlr(src, addr_reg, 1);
            return;
        }
        let done = self.unaligned_elsewhere(true, src, addr_reg, size, tmp_reg);
        self.a.stlr(src, addr_reg, size);
        self.a.bind(done);
    }

    /// Load `size` bytes (1/2/4/8) from `ins` memory operand into `dst` (zero-extended).
    /// Clobbers `T4, T5`.
    fn load_mem(&mut self, ins: &Instruction, dst: u32, size: u32) {
        if let Some((breg, disp)) = self.try_simple_mem(ins) {
            if disp >= 0 && (disp as u64) < (4096 * size as u64) && ((disp as u32) & (size - 1)) == 0 {
                self.a.ldr_uimm(dst, breg, disp as u32, size);
                return;
            }
            if (-256..=255).contains(&disp) {
                self.a.ldur(dst, breg, disp as i32, size);
                return;
            }
        }
        if let Some((breg, ireg, scaled)) = self.try_indexed_mem(ins, size) {
            self.a.ldr_reg(dst, breg, ireg, size, scaled);
            return;
        }
        if self.needs_tso_for_mem(ins) {
            self.compute_ea(ins, T5);
            self.emit_tso_load(dst, T5, size, T4);
            return;
        }
        let (reg, off) = self.ea_with_offset(ins, T5, size);
        if off >= 0 && off & (size as i64 - 1) == 0 {
            self.a.ldr_uimm(dst, reg, off as u32, size);
        } else {
            self.a.ldur(dst, reg, off as i32, size);
        }
    }

    /// Load `size` bytes (1/2/4) sign-extended to 64-bit into `dst`. Clobbers `T4, T5`.
    fn load_mem_sx(&mut self, ins: &Instruction, dst: u32, size: u32) {
        if let Some((breg, disp)) = self.try_simple_mem(ins) {
            if disp >= 0 && (disp as u64) < (4096 * size as u64) && ((disp as u32) & (size - 1)) == 0 {
                self.a.ldrs_uimm(dst, breg, disp as u32, size);
                return;
            }
            if (-256..=255).contains(&disp) {
                self.a.ldurs(dst, breg, disp as i32, size);
                return;
            }
        }
        if let Some((breg, ireg, scaled)) = self.try_indexed_mem(ins, size) {
            self.a.ldrs_reg(dst, breg, ireg, size, scaled);
            return;
        }
        if self.needs_tso_for_mem(ins) {
            self.compute_ea(ins, T5);
            self.emit_tso_load(dst, T5, size, T4);
            self.a.sbfx(true, dst, dst, 0, size * 8);
            return;
        }
        let (reg, off) = self.ea_with_offset(ins, T5, size);
        if off >= 0 && off & (size as i64 - 1) == 0 {
            self.a.ldrs_uimm(dst, reg, off as u32, size);
        } else {
            self.a.ldurs(dst, reg, off as i32, size);
        }
    }

    /// Store `size` bytes (1/2/4/8) from `src` to `ins` memory operand. Clobbers `T4, T5`.
    fn store_mem(&mut self, ins: &Instruction, src: u32, size: u32) {
        if let Some((breg, disp)) = self.try_simple_mem(ins) {
            if disp >= 0 && (disp as u64) < (4096 * size as u64) && ((disp as u32) & (size - 1)) == 0 {
                self.a.str_uimm(src, breg, disp as u32, size);
                return;
            }
            if (-256..=255).contains(&disp) {
                self.a.stur(src, breg, disp as i32, size);
                return;
            }
        }
        if let Some((breg, ireg, scaled)) = self.try_indexed_mem(ins, size) {
            self.a.str_reg(src, breg, ireg, size, scaled);
            return;
        }
        if self.needs_tso_for_mem(ins) {
            self.compute_ea(ins, T4);
            self.emit_tso_store(src, T4, size, T5);
            return;
        }
        let (reg, off) = self.ea_with_offset(ins, T4, size);
        if off >= 0 && off & (size as i64 - 1) == 0 {
            self.a.str_uimm(src, reg, off as u32, size);
        } else {
            self.a.stur(src, reg, off as i32, size);
        }
    }

    fn load_xmm_mem(&mut self, ins: &Instruction, vt: u32, bytes: u32) {
        if let Some((breg, disp)) = self.try_simple_mem(ins) {
            match bytes {
                16 => {
                    if disp >= 0 && (disp as u64) < 4096 * 16 && (disp & 15) == 0 {
                        self.a.ldr_q_uimm(vt, breg, disp as u32);
                        return;
                    }
                    if (-256..=255).contains(&disp) {
                        self.a.ldur_q(vt, breg, disp as i32);
                        return;
                    }
                }
                8 => {
                    if disp >= 0 && (disp as u64) < 4096 * 8 && (disp & 7) == 0 {
                        self.a.ldr_d_uimm(vt, breg, disp as u32);
                        return;
                    }
                    if (-256..=255).contains(&disp) {
                        self.a.ldur_d(vt, breg, disp as i32);
                        return;
                    }
                }
                4 => {
                    if disp >= 0 && (disp as u64) < 4096 * 4 && (disp & 3) == 0 {
                        self.a.ldr_s_uimm(vt, breg, disp as u32);
                        return;
                    }
                    if (-256..=255).contains(&disp) {
                        self.a.ldur_s(vt, breg, disp as i32);
                        return;
                    }
                }
                _ => {}
            }
        }
        if let Some((breg, ireg, scaled)) = self.try_indexed_mem(ins, bytes) {
            self.a.ldr_v_reg(vt, breg, ireg, bytes, scaled);
            return;
        }
        // SSE accesses carry no TSO ordering here, the same as the folded forms above.
        let (reg, off) = self.ea_with_offset(ins, T4, bytes);
        match (bytes, off >= 0 && off & (bytes as i64 - 1) == 0) {
            (16, true) => self.a.ldr_q_uimm(vt, reg, off as u32),
            (8, true) => self.a.ldr_d_uimm(vt, reg, off as u32),
            (4, true) => self.a.ldr_s_uimm(vt, reg, off as u32),
            (16, false) => self.a.ldur_q(vt, reg, off as i32),
            (8, false) => self.a.ldur_d(vt, reg, off as i32),
            (4, false) => self.a.ldur_s(vt, reg, off as i32),
            _ => unreachable!(),
        }
    }

    fn store_xmm_mem(&mut self, ins: &Instruction, vt: u32, bytes: u32) {
        if let Some((breg, disp)) = self.try_simple_mem(ins) {
            match bytes {
                16 => {
                    if disp >= 0 && (disp as u64) < 4096 * 16 && (disp & 15) == 0 {
                        self.a.str_q_uimm(vt, breg, disp as u32);
                        return;
                    }
                    if (-256..=255).contains(&disp) {
                        self.a.stur_q(vt, breg, disp as i32);
                        return;
                    }
                }
                8 => {
                    if disp >= 0 && (disp as u64) < 4096 * 8 && (disp & 7) == 0 {
                        self.a.str_d_uimm(vt, breg, disp as u32);
                        return;
                    }
                    if (-256..=255).contains(&disp) {
                        self.a.stur_d(vt, breg, disp as i32);
                        return;
                    }
                }
                4 => {
                    if disp >= 0 && (disp as u64) < 4096 * 4 && (disp & 3) == 0 {
                        self.a.str_s_uimm(vt, breg, disp as u32);
                        return;
                    }
                    if (-256..=255).contains(&disp) {
                        self.a.stur_s(vt, breg, disp as i32);
                        return;
                    }
                }
                _ => {}
            }
        }
        if let Some((breg, ireg, scaled)) = self.try_indexed_mem(ins, bytes) {
            self.a.str_v_reg(vt, breg, ireg, bytes, scaled);
            return;
        }
        // SSE accesses carry no TSO ordering here, the same as the folded forms above.
        let (reg, off) = self.ea_with_offset(ins, T4, bytes);
        match (bytes, off >= 0 && off & (bytes as i64 - 1) == 0) {
            (16, true) => self.a.str_q_uimm(vt, reg, off as u32),
            (8, true) => self.a.str_d_uimm(vt, reg, off as u32),
            (4, true) => self.a.str_s_uimm(vt, reg, off as u32),
            (16, false) => self.a.stur_q(vt, reg, off as i32),
            (8, false) => self.a.stur_d(vt, reg, off as i32),
            (4, false) => self.a.stur_s(vt, reg, off as i32),
            _ => unreachable!(),
        }
    }

    // ------------------------------------------------------------------
    // Operand Read / Write Helpers
    // ------------------------------------------------------------------

    /// Read GPR into `dst` (zero-extended to `width` bytes).
    fn read_gpr_to(&mut self, reg: Register, dst: u32) {
        let (idx, w, hi) = gpr_info(reg).unwrap();
        let src = idx as u32;
        if hi {
            self.a.ubfx(false, dst, src, 8, 8);
        } else {
            match w {
                8 => {
                    if dst != src {
                        self.a.mov_reg(true, dst, src);
                    }
                }
                4 => self.a.mov_reg(false, dst, src),
                2 => self.a.ubfx(false, dst, src, 0, 16),
                1 => self.a.ubfx(false, dst, src, 0, 8),
                _ => unreachable!(),
            }
        }
    }

    /// Write `val` into GPR (exact x86-64 partial-register rules: 32-bit zero-extends, 8/16/hi preserves upper!).
    fn write_gpr_from(&mut self, reg: Register, val: u32) {
        let (idx, w, hi) = gpr_info(reg).unwrap();
        let dst = idx as u32;
        if hi {
            self.a.bfi(true, dst, val, 8, 8);
        } else {
            match w {
                8 => {
                    if dst != val {
                        self.a.mov_reg(true, dst, val);
                    }
                }
                4 => self.a.mov_reg(false, dst, val),
                2 => self.a.bfi(true, dst, val, 0, 16),
                1 => self.a.bfi(true, dst, val, 0, 8),
                _ => unreachable!(),
            }
        }
    }

    /// Read operand `op` into `dst` (masked to `width` bytes). Clobbers only `T5`.
    fn read_op_to(&mut self, ins: &Instruction, op: u32, width: u32, dst: u32) {
        match ins.op_kind(op) {
            OpKind::Register => self.read_gpr_to(ins.op_register(op), dst),
            OpKind::Memory => self.load_mem(ins, dst, width),
            OpKind::Immediate8 => self.a.movz(false, dst, ins.immediate8() as u16, 0),
            OpKind::Immediate16 => self.a.movz(false, dst, ins.immediate16(), 0),
            OpKind::Immediate32 => self.a.mov_imm32(dst, ins.immediate32()),
            OpKind::Immediate64 => self.a.mov_imm64(dst, ins.immediate64()),
            OpKind::Immediate8to16 => self.a.movz(false, dst, ins.immediate8to16() as u16, 0),
            OpKind::Immediate8to32 => self.a.mov_imm32(dst, ins.immediate8to32() as u32),
            OpKind::Immediate8to64 => self.a.mov_imm64(dst, ins.immediate8to64() as u64),
            OpKind::Immediate32to64 => self.a.mov_imm64(dst, ins.immediate32to64() as u64),
            _ => unreachable!("unexpected op_kind {:?}", ins.op_kind(op)),
        }
    }

    /// Return immediate value if operand `op` is an immediate (sign-extended to width if appropriate).
    fn op_imm_u64(&self, ins: &Instruction, op: u32) -> Option<u64> {
        match ins.op_kind(op) {
            OpKind::Immediate8 => Some(ins.immediate8() as u64),
            OpKind::Immediate16 => Some(ins.immediate16() as u64),
            OpKind::Immediate32 => Some(ins.immediate32() as u64),
            OpKind::Immediate64 => Some(ins.immediate64()),
            OpKind::Immediate8to16 => Some(ins.immediate8to16() as u16 as u64),
            OpKind::Immediate8to32 => Some(ins.immediate8to32() as u32 as u64),
            OpKind::Immediate8to64 => Some(ins.immediate8to64() as u64),
            OpKind::Immediate32to64 => Some(ins.immediate32to64() as u64),
            _ => None,
        }
    }

    /// Fast direct register read for 32/64-bit GPR operand without copying, or load into `tmp`.
    fn read_op_fast(&mut self, ins: &Instruction, op: u32, width: u32, tmp: u32) -> u32 {
        if ins.op_kind(op) == OpKind::Register {
            let (idx, w, hi) = gpr_info(ins.op_register(op)).unwrap();
            if !hi && (w as u32) == width && width >= 4 {
                return idx as u32;
            }
        }
        self.read_op_to(ins, op, width, tmp);
        tmp
    }

    /// An 8/16-bit operand in the low bits of the returned register, with anything above it.
    fn read_low(&mut self, ins: &Instruction, op: u32, width: u32, tmp: u32) -> u32 {
        match gpr_info(ins.op_register(op)) {
            Some((idx, _, false)) if ins.op_kind(op) == OpKind::Register => idx as u32,
            _ => {
                self.read_op_to(ins, op, width, tmp);
                tmp
            }
        }
    }

    /// `rd = rn + imm` or `rn - imm` in one instruction, if there is one for this constant. x - (-k) and x + k give the
    /// same flags, the carry included, for every k but 0.
    fn add_sub_const(&mut self, is_sub: bool, set_flags: bool, sf: bool, rd: u32, rn: u32, imm: u64) -> bool {
        let simm = if sf { imm as i64 } else { imm as u32 as i32 as i64 };
        let (is_sub, k) = if simm < 0 { (!is_sub, simm.unsigned_abs()) } else { (is_sub, simm as u64) };
        let (k, high) = match k {
            0..=0xFFF => (k as u32, false),
            0x1000..=0xFF_FFFF if k & 0xFFF == 0 => ((k >> 12) as u32, true),
            _ => return false,
        };
        match (is_sub, set_flags) {
            (true, true) => self.a.subs_imm(sf, rd, rn, k, high),
            (true, false) => self.a.sub_imm(sf, rd, rn, k, high),
            (false, true) => self.a.adds_imm(sf, rd, rn, k, high),
            (false, false) => self.a.add_imm(sf, rd, rn, k, high),
        }
        true
    }

    fn write_op_from(&mut self, ins: &Instruction, op: u32, val: u32, width: u32) {
        match ins.op_kind(op) {
            OpKind::Register => self.write_gpr_from(ins.op_register(op), val),
            OpKind::Memory => self.store_mem(ins, val, width),
            _ => unreachable!(),
        }
    }

    /// Of the lanes of `dst` above its lowest `bytes`: whether nothing reads them later, and whether they may be cleared,
    /// because of that or because they are zero anyway.
    fn upper(&self, dst: u32, bytes: u32) -> (bool, bool) {
        let up = if bytes == 8 { 0b1100 } else { 0b1110 };
        let read = self.lanes_after.read >> (4 * dst) & up;
        (read == 0, read & !(self.lanes_after.zero >> (4 * dst)) == 0)
    }
    /// Where a scalar instruction may write its result: straight into `dst`, which clears the upper part, or into `tmp`.
    /// `put_scalar` has to follow.
    fn scalar_target(&self, dst: u32, tmp: u32, bytes: u32) -> u32 {
        if self.upper(dst, bytes).1 { dst } else { tmp }
    }
    /// The lowest `bytes` of `dst` become those of `src`; the rest stays if it matters.
    fn put_scalar(&mut self, dst: u32, src: u32, bytes: u32) {
        if dst == src { return }
        match self.upper(dst, bytes) {
            (true, _) => self.a.mov_v(dst, src),
            (_, true) => self.a.fmov_sc(bytes == 8, dst, src),
            _ => self.a.ins_v_elem(dst, 0, src, 0, bytes),
        }
    }

    /// Read XMM operand into `tmp_v` (or return permanent `v0..v15` directly if register!).
    fn read_xmm_fast(&mut self, ins: &Instruction, op: u32, bytes: u32, tmp_v: u32) -> u32 {
        match ins.op_kind(op) {
            OpKind::Register => xmm_index(ins.op_register(op)).unwrap() as u32,
            OpKind::Memory => {
                self.load_xmm_mem(ins, tmp_v, bytes);
                tmp_v
            }
            _ => unreachable!(),
        }
    }

    // ------------------------------------------------------------------
    // Condition Code Mapping (AddNormal / SubInverted / FloatCmp)
    // ------------------------------------------------------------------

    /// Convert `ConditionCode` under `mode` to a single ARM64 `Cond` when possible,
    /// or return `None` for 2-part conditions (AddNormal A/BE, FloatCmp E/NE).
    fn cond_simple(&self, cc: ConditionCode, mode: FlagMode) -> Option<Cond> {
        match mode {
            FlagMode::SubInverted => Some(match cc {
                ConditionCode::e => Cond::Eq,
                ConditionCode::ne => Cond::Ne,
                ConditionCode::b => Cond::Cc,
                ConditionCode::ae => Cond::Cs,
                ConditionCode::be => Cond::Ls,
                ConditionCode::a => Cond::Hi,
                ConditionCode::s => Cond::Mi,
                ConditionCode::ns => Cond::Pl,
                ConditionCode::o => Cond::Vs,
                ConditionCode::no => Cond::Vc,
                ConditionCode::l => Cond::Lt,
                ConditionCode::ge => Cond::Ge,
                ConditionCode::le => Cond::Le,
                ConditionCode::g => Cond::Gt,
                _ => return None,
            }),
            FlagMode::AddNormal => Some(match cc {
                ConditionCode::e => Cond::Eq,
                ConditionCode::ne => Cond::Ne,
                ConditionCode::b => Cond::Cs,
                ConditionCode::ae => Cond::Cc,
                ConditionCode::s => Cond::Mi,
                ConditionCode::ns => Cond::Pl,
                ConditionCode::o => Cond::Vs,
                ConditionCode::no => Cond::Vc,
                ConditionCode::l => Cond::Lt,
                ConditionCode::ge => Cond::Ge,
                ConditionCode::le => Cond::Le,
                ConditionCode::g => Cond::Gt,
                ConditionCode::a | ConditionCode::be => return None,
                _ => return None,
            }),
            FlagMode::FloatCmp => Some(match cc {
                ConditionCode::p => Cond::Vs,
                ConditionCode::np => Cond::Vc,
                ConditionCode::a => Cond::Gt,
                ConditionCode::ae => Cond::Ge,
                ConditionCode::be => Cond::Le,
                ConditionCode::b => Cond::Lt,
                ConditionCode::e | ConditionCode::ne => return None,
                _ => return None,
            }),
            FlagMode::Unknown => unreachable!("condition read in Unknown FlagMode"),
        }
    }

    /// Compute boolean 0/1 of `cc` into `dst` without clobbering NZCV (clobbers `T5`).
    fn emit_eval_cond(&mut self, cc: ConditionCode, mode: FlagMode, dst: u32) {
        if let Some(c) = self.cond_simple(cc, mode) {
            self.a.cset(false, dst, c);
            return;
        }
        match (mode, cc) {
            (FlagMode::FloatCmp, ConditionCode::e) => {
                // a == b || NaN => Z==1 || V==1
                self.a.cset(false, dst, Cond::Eq);
                self.a.cset(false, T5, Cond::Vs);
                self.a.orr_reg(false, dst, dst, T5);
            }
            (FlagMode::FloatCmp, ConditionCode::ne) => {
                // a != b && !NaN => Z==0 && V==0
                self.a.cset(false, dst, Cond::Ne);
                self.a.cset(false, T5, Cond::Vc);
                self.a.and_reg(false, dst, dst, T5);
            }
            (FlagMode::AddNormal, ConditionCode::a) => {
                // CF==0 && ZF==0 => C==0 && Z==0
                self.a.cset(false, dst, Cond::Cc);
                self.a.cset(false, T5, Cond::Ne);
                self.a.and_reg(false, dst, dst, T5);
            }
            (FlagMode::AddNormal, ConditionCode::be) => {
                // CF==1 || ZF==1 => C==1 || Z==1
                self.a.cset(false, dst, Cond::Cs);
                self.a.cset(false, T5, Cond::Eq);
                self.a.orr_reg(false, dst, dst, T5);
            }
            _ => unreachable!("unhandled cond {:?} in mode {:?}", cc, mode),
        }
    }

    /// Emit conditional branch to `target_lbl` on `cc` (preserves NZCV!).
    fn emit_branch_cond(&mut self, cc: ConditionCode, mode: FlagMode, target_lbl: usize) {
        if let Some(c) = self.cond_simple(cc, mode) {
            self.a.b_cond(c, target_lbl);
            return;
        }
        match (mode, cc) {
            (FlagMode::FloatCmp, ConditionCode::e) => {
                self.a.b_cond(Cond::Eq, target_lbl);
                self.a.b_cond(Cond::Vs, target_lbl);
            }
            (FlagMode::FloatCmp, ConditionCode::ne) => {
                let skip = self.a.new_label();
                self.a.b_cond(Cond::Eq, skip);
                self.a.b_cond(Cond::Vc, target_lbl);
                self.a.bind(skip);
            }
            (FlagMode::AddNormal, ConditionCode::a) => {
                let skip = self.a.new_label();
                self.a.b_cond(Cond::Cs, skip);
                self.a.b_cond(Cond::Ne, target_lbl);
                self.a.bind(skip);
            }
            (FlagMode::AddNormal, ConditionCode::be) => {
                self.a.b_cond(Cond::Cs, target_lbl);
                self.a.b_cond(Cond::Eq, target_lbl);
            }
            _ => unreachable!("unhandled branch cond {:?} in mode {:?}", cc, mode),
        }
    }

    // ------------------------------------------------------------------
    // Arithmetic / Logic / Shift / Atomic Emission
    // ------------------------------------------------------------------

    /// Emit `ADD`/`SUB`/`CMP` with exact 8/16/32/64-bit semantics + optional NZCV update.
    fn emit_add_sub_cmp(&mut self, ins: &Instruction, is_sub: bool, write_dst: bool, live: u32) {
        let w = op_byte_size(ins, 0);
        let set_flags = !write_dst || live != 0;

        // Ultra-fast 32/64-bit register destination path!
        if w >= 4 && ins.op0_kind() == OpKind::Register {
            let sf = w == 8;
            let (didx, _, _) = gpr_info(ins.op0_register()).unwrap();
            let dst = didx as u32;
            let rd = if write_dst { dst } else { XZR };

            if let Some(imm) = self.op_imm_u64(ins, 1) {
                if self.add_sub_const(is_sub, set_flags, sf, rd, dst, imm) {
                    return;
                }
            }

            let rhs = self.read_op_fast(ins, 1, w, T1);
            if is_sub {
                if set_flags { self.a.subs_reg(sf, rd, dst, rhs); }
                else { self.a.sub_reg(sf, rd, dst, rhs); }
            } else {
                if set_flags { self.a.adds_reg(sf, rd, dst, rhs); }
                else { self.a.add_reg(sf, rd, dst, rhs); }
            }
            return;
        }

        if w < 4 && !write_dst {
            return self.emit_small_cmp(ins, w, live);
        }

        // General path (memory dst, or 8/16-bit)
        if w >= 4 {
            let sf = w == 8;
            let rd = if write_dst { T2 } else { XZR };
            self.read_op_to(ins, 0, w, T0);
            if let Some(imm) = self.op_imm_u64(ins, 1) {
                if self.add_sub_const(is_sub, set_flags, sf, rd, T0, imm) {
                    if write_dst {
                        self.write_op_from(ins, 0, T2, w);
                    }
                    return;
                }
            }
            let rhs = self.read_op_fast(ins, 1, w, T1);
            if is_sub {
                if set_flags { self.a.subs_reg(sf, rd, T0, rhs); }
                else { self.a.sub_reg(sf, rd, T0, rhs); }
            } else {
                if set_flags { self.a.adds_reg(sf, rd, T0, rhs); }
                else { self.a.add_reg(sf, rd, T0, rhs); }
            }
            if write_dst {
                self.write_op_from(ins, 0, T2, w);
            }
        } else {
            // Bits above the value don't matter here: the shift, or the write at the end, drops them.
            let a = self.read_low(ins, 0, w, T0);
            let b = self.read_low(ins, 1, w, T1);
            if set_flags {
                let sh = 32 - w * 8;
                self.a.lsl_imm(false, T2, a, sh);
                self.a.lsl_imm(false, T3, b, sh);
                if is_sub {
                    self.a.subs_reg(false, T2, T2, T3);
                } else {
                    self.a.adds_reg(false, T2, T2, T3);
                }
                if write_dst {
                    self.a.lsr_imm(false, T2, T2, sh);
                    self.write_op_from(ins, 0, T2, w);
                }
            } else {
                if is_sub {
                    self.a.sub_reg(false, T2, a, b);
                } else {
                    self.a.add_reg(false, T2, a, b);
                }
                if write_dst {
                    self.write_op_from(ins, 0, T2, w);
                }
            }
        }
    }

    /// 8/16-bit `CMP`. Equality and unsigned order are the same for the zero-extended values; the rest needs the values
    /// at the top of the register.
    fn emit_small_cmp(&mut self, ins: &Instruction, w: u32, live: u32) {
        let sh = 32 - w * 8;
        let imm = self.op_imm_u64(ins, 1).map(|v| v as u32 & (u32::MAX >> sh));
        self.read_op_to(ins, 0, w, T0);
        if live & !(RflagsBits::ZF | RflagsBits::CF) == 0 {
            match imm {
                Some(v) if v < 4096 => self.a.cmp_imm(false, T0, v),
                _ => {
                    self.read_op_to(ins, 1, w, T1);
                    self.a.cmp_reg(false, T0, T1);
                }
            }
            return;
        }
        match imm {
            Some(0) => {
                self.a.lsl_imm(false, T2, T0, sh);
                self.a.cmp_imm(false, T2, 0);
            }
            Some(v) => {
                self.a.lsl_imm(false, T2, T0, sh);
                self.a.mov_imm32(T3, v << sh);
                self.a.cmp_reg(false, T2, T3);
            }
            None => {
                self.read_op_to(ins, 1, w, T1);
                self.a.lsl_imm(false, T2, T0, sh);
                self.a.lsl_imm(false, T3, T1, sh);
                self.a.cmp_reg(false, T2, T3);
            }
        }
    }

    /// 8/16-bit `TEST` where one side is a constant, or both are the same register. False: not one of these.
    fn emit_small_test(&mut self, ins: &Instruction, w: u32, live: u32) -> bool {
        let sh = 32 - w * 8;
        let all = u32::MAX >> sh;
        let same = ins.op0_kind() == OpKind::Register && ins.op1_kind() == OpKind::Register && ins.op0_register() == ins.op1_register();
        let mask = if same { all } else if let Some(v) = self.op_imm_u64(ins, 1) { v as u32 & all } else { return false };
        // The mask removes whatever is above the value, so a register can be used as it is.
        let val = match ins.op0_kind() {
            OpKind::Register if !gpr_info(ins.op0_register()).unwrap().2 => gpr_info(ins.op0_register()).unwrap().0 as u32,
            _ => {
                self.read_op_to(ins, 0, w, T0);
                T0
            }
        };
        if live & !RflagsBits::ZF == 0 {
            match Arm64Asm::logical_imm(false, mask as u64) {
                Some(enc) => self.a.ands_enc(false, XZR, val, enc),
                None => {
                    self.a.mov_imm32(T1, mask);
                    self.a.tst_reg(false, val, T1);
                }
            }
        } else if mask == all {
            self.a.lsl_imm(false, T3, val, sh);
            self.a.cmp_imm(false, T3, 0); // C=1 (CF=0), V=0
        } else {
            return false;
        }
        true
    }

    /// `rd = rn <m> operand 1` for 32/64-bit AND, OR, XOR and TEST, with the flags if `set_flags`.
    fn emit_logic_wide(&mut self, ins: &Instruction, m: Mnemonic, w: u32, rd: u32, rn: u32, set_flags: bool) {
        let sf = w == 8;
        match self.op_imm_u64(ins, 1).and_then(|v| Arm64Asm::logical_imm(sf, v)) {
            Some(enc) => match m {
                Mnemonic::Test => self.a.ands_enc(sf, XZR, rn, enc),
                Mnemonic::And if set_flags => self.a.ands_enc(sf, rd, rn, enc),
                Mnemonic::And => self.a.and_enc(sf, rd, rn, enc),
                Mnemonic::Or => self.a.orr_enc(sf, rd, rn, enc),
                _ => self.a.eor_enc(sf, rd, rn, enc),
            },
            None => {
                let rhs = self.read_op_fast(ins, 1, w, T1);
                match m {
                    Mnemonic::Test => self.a.tst_reg(sf, rn, rhs),
                    Mnemonic::And if set_flags => self.a.ands_reg(sf, rd, rn, rhs),
                    Mnemonic::And => self.a.and_reg(sf, rd, rn, rhs),
                    Mnemonic::Or => self.a.orr_reg(sf, rd, rn, rhs),
                    _ => self.a.eor_reg(sf, rd, rn, rhs),
                }
            }
        }
        if set_flags && matches!(m, Mnemonic::Or | Mnemonic::Xor) {
            self.a.cmp_imm(sf, rd, 0);
        }
    }

    /// Emit `ADC` / `SBB` (exact carry-in for both `AddNormal` and `SubInverted`!).
    fn emit_adc_sbb(&mut self, ins: &Instruction, is_sbb: bool, cur_mode: FlagMode, live: u32) {
        let w = op_byte_size(ins, 0);
        // Ensure ARM64 C matches what ADCS/SBCS expects:
        // ADCS expects C == x86 CF (AddNormal).
        // SBCS expects C == !x86 CF (SubInverted).
        let want_inverted = is_sbb;
        let is_inverted = cur_mode == FlagMode::SubInverted;
        if cur_mode == FlagMode::FloatCmp {
            self.a.cset(false, T3, Cond::Lt); // CF: less, or NaN
            if is_sbb { self.a.cmp_reg(false, XZR, T3); } else { self.a.cmp_imm(false, T3, 1); }
        } else if want_inverted != is_inverted {
            // Flip bit 29 of NZCV!
            self.a.mrs_nzcv(T3);
            self.a.movz(true, T4, 0x2000, 16); // 1 << 29
            self.a.eor_reg(true, T3, T3, T4);
            self.a.msr_nzcv(T3);
        }

        self.read_op_to(ins, 0, w, T0);
        self.read_op_to(ins, 1, w, T1);
        if w >= 4 {
            let sf = w == 8;
            if is_sbb {
                if live != 0 { self.a.sbcs(sf, T2, T0, T1); }
                else { self.a.sbc(sf, T2, T0, T1); }
            } else {
                if live != 0 { self.a.adcs(sf, T2, T0, T1); }
                else { self.a.adc(sf, T2, T0, T1); }
            }
            self.write_op_from(ins, 0, T2, w);
        } else {
            // 8/16-bit exact ADC/SBB via 32-bit arithmetic + explicit N/Z/C/V reconstruction.
            let sh = 32 - w * 8;
            let bits = w * 8;
            if is_sbb {
                // C == !CF -> cf = (C == 0)
                self.a.cset(false, T3, Cond::Cc);
                self.a.sub_reg(false, T2, T0, T1);
                self.a.sub_reg(false, T2, T2, T3); // diff = a - b - cf
            } else {
                // C == CF -> cf = (C == 1)
                self.a.cset(false, T3, Cond::Cs);
                self.a.add_reg(false, T2, T0, T1);
                self.a.add_reg(false, T2, T2, T3); // sum = a + b + cf
            }
            if live != 0 {
                // Set N and Z via `lsl T4, T2, #sh; cmp T4, #0`
                self.a.lsl_imm(false, T4, T2, sh);
                self.a.cmp_imm(false, T4, 0);
                self.a.mrs_nzcv(T4);
                // Clear C (bit 29) and V (bit 28) in T4: mask 0xC000_0000
                self.a.ubfx(false, T4, T4, 30, 2);
                self.a.lsl_imm(false, T4, T4, 30);
                // Compute CF = bit `bits` of T2
                self.a.ubfx(false, T5, T2, bits, 1);
                if is_sbb {
                    // SubInverted: C = !CF
                    self.a.movz(false, T3, 1, 0);
                    self.a.eor_reg(false, T5, T5, T3);
                }
                self.a.lsl_imm(false, T5, T5, 29);
                self.a.orr_reg(false, T4, T4, T5);
                // Compute OF:
                // ADC: (!(a^b) & (a^r)) >> (bits-1)
                // SBB: ((a^b) & (a^r)) >> (bits-1)
                self.a.eor_reg(false, T5, T0, T1);
                if !is_sbb {
                    self.a.mvn_reg(false, T5, T5);
                }
                self.a.eor_reg(false, T3, T0, T2);
                self.a.and_reg(false, T5, T5, T3);
                self.a.ubfx(false, T5, T5, bits - 1, 1);
                self.a.lsl_imm(false, T5, T5, 28);
                self.a.orr_reg(false, T4, T4, T5);
                self.a.msr_nzcv(T4);
            }
            self.write_op_from(ins, 0, T2, w);
        }
    }

    fn emit_inc_dec(&mut self, ins: &Instruction, is_dec: bool, cur_mode: FlagMode, live: u32) {
        let w = op_byte_size(ins, 0);
        let save_cf = (live & RflagsBits::CF) != 0;
        let set_flags = live != 0;
        if save_cf {
            self.a.mrs_nzcv(T3);
            if cur_mode == FlagMode::SubInverted {
                self.a.movz(true, T4, 0x2000, 16); // bit 29
                self.a.eor_reg(true, T3, T3, T4);
            }
        }
        if w >= 4 && ins.op0_kind() == OpKind::Register && !save_cf {
            let sf = w == 8;
            let (didx, _, _) = gpr_info(ins.op0_register()).unwrap();
            let dst = didx as u32;
            if is_dec {
                if set_flags { self.a.subs_imm(sf, dst, dst, 1, false); }
                else { self.a.sub_imm(sf, dst, dst, 1, false); }
            } else {
                if set_flags { self.a.adds_imm(sf, dst, dst, 1, false); }
                else { self.a.add_imm(sf, dst, dst, 1, false); }
            }
            return;
        }
        self.read_op_to(ins, 0, w, T0);
        if w >= 4 {
            let sf = w == 8;
            if is_dec {
                if set_flags { self.a.subs_imm(sf, T1, T0, 1, false); }
                else { self.a.sub_imm(sf, T1, T0, 1, false); }
            } else {
                if set_flags { self.a.adds_imm(sf, T1, T0, 1, false); }
                else { self.a.add_imm(sf, T1, T0, 1, false); }
            }
            self.write_op_from(ins, 0, T1, w);
        } else if set_flags {
            let sh = 32 - w * 8;
            self.a.lsl_imm(false, T1, T0, sh);
            self.a.movz(false, T2, 1, 0);
            self.a.lsl_imm(false, T2, T2, sh);
            if is_dec {
                self.a.subs_reg(false, T1, T1, T2);
            } else {
                self.a.adds_reg(false, T1, T1, T2);
            }
            self.a.lsr_imm(false, T1, T1, sh);
            self.write_op_from(ins, 0, T1, w);
        } else {
            if is_dec { self.a.sub_imm(false, T1, T0, 1, false); }
            else { self.a.add_imm(false, T1, T0, 1, false); }
            self.write_op_from(ins, 0, T1, w);
        }
        if save_cf {
            // Restore saved CF (bit 29 of T3, already normalized to AddNormal) into NZCV!
            self.a.mrs_nzcv(T4);
            self.a.ubfx(false, T3, T3, 29, 1);
            self.a.bfi(false, T4, T3, 29, 1);
            self.a.msr_nzcv(T4);
        }
    }

    fn emit_logic(&mut self, ins: &Instruction, m: Mnemonic, live: u32) {
        let w = op_byte_size(ins, 0);
        let write_dst = m != Mnemonic::Test;
        let set_flags = !write_dst || live != 0;

        // Ultra-fast `xor reg32, reg32` / `xor reg64, reg64` idiom (zeros register in 1 insn!)
        if m == Mnemonic::Xor
            && ins.op0_kind() == OpKind::Register
            && ins.op1_kind() == OpKind::Register
            && ins.op0_register() == ins.op1_register()
            && w >= 4
        {
            let (didx, _, _) = gpr_info(ins.op0_register()).unwrap();
            let dst = didx as u32;
            self.a.movz(false, dst, 0, 0);
            if set_flags {
                self.a.cmp_imm(false, dst, 0); // Z=1, N=0, C=1 (SubInverted CF=0), V=0
            }
            return;
        }

        if w >= 4 && ins.op0_kind() == OpKind::Register {
            let (didx, _, _) = gpr_info(ins.op0_register()).unwrap();
            return self.emit_logic_wide(ins, m, w, didx as u32, didx as u32, set_flags);
        }
        if w < 4 && m == Mnemonic::Test && self.emit_small_test(ins, w, live) {
            return;
        }

        if w >= 4 {
            self.read_op_to(ins, 0, w, T0);
            self.emit_logic_wide(ins, m, w, T2, T0, set_flags);
            if write_dst {
                self.write_op_from(ins, 0, T2, w);
            }
        } else {
            let a = self.read_low(ins, 0, w, T0);
            let b = self.read_low(ins, 1, w, T1);
            match m {
                Mnemonic::Test | Mnemonic::And => self.a.and_reg(false, T2, a, b),
                Mnemonic::Or => self.a.orr_reg(false, T2, a, b),
                Mnemonic::Xor => self.a.eor_reg(false, T2, a, b),
                _ => unreachable!(),
            }
            if set_flags {
                let sh = 32 - w * 8;
                self.a.lsl_imm(false, T3, T2, sh);
                self.a.cmp_imm(false, T3, 0); // SubInverted: N, Z exact, C=1(CF=0), V=0(OF=0)
            }
            if write_dst {
                self.write_op_from(ins, 0, T2, w);
            }
        }
    }

    fn emit_shift_rotate(&mut self, ins: &Instruction, m: Mnemonic, live: u32) {
        let w = op_byte_size(ins, 0);
        let sf = w == 8;
        let bits = w * 8;
        let mask_bits = if w == 8 { 63u32 } else { 31u32 };

        if let Some(imm) = self.op_imm_u64(ins, 1) {
            let cnt = (imm as u32) & mask_bits;
            if cnt == 0 {
                // x86 shift by 0 is a no-op (does not even touch flags, though 32-bit zero-ext still applies on reg? No, 32-bit zero-ext on x86-64 still happens for `shl eax, 0`!)
                if w == 4 && ins.op0_kind() == OpKind::Register {
                    let (didx, _, _) = gpr_info(ins.op0_register()).unwrap();
                    self.a.mov_reg(false, didx as u32, didx as u32);
                }
                return;
            }
            // Fast 32/64-bit register shift without live flags
            if w >= 4 && live == 0 && ins.op0_kind() == OpKind::Register {
                let (didx, _, _) = gpr_info(ins.op0_register()).unwrap();
                let dst = didx as u32;
                match m {
                    Mnemonic::Shl | Mnemonic::Sal => self.a.lsl_imm(sf, dst, dst, cnt),
                    Mnemonic::Shr => self.a.lsr_imm(sf, dst, dst, cnt),
                    Mnemonic::Sar => self.a.asr_imm(sf, dst, dst, cnt),
                    Mnemonic::Ror => self.a.ror_imm(sf, dst, dst, cnt),
                    Mnemonic::Rol => self.a.ror_imm(sf, dst, dst, (bits - (cnt % bits)) % bits),
                    _ => unreachable!(),
                }
                return;
            }

            self.read_op_to(ins, 0, w, T0);
            // Save CF if live (AddNormal: C = last bit shifted out)
            let need_cf = (live & RflagsBits::CF) != 0;
            if need_cf {
                match m {
                    Mnemonic::Shl | Mnemonic::Sal => {
                        if cnt <= bits {
                            self.a.ubfx(sf, T3, T0, bits - cnt, 1);
                        } else {
                            self.a.movz(false, T3, 0, 0);
                        }
                    }
                    Mnemonic::Shr => {
                        if cnt <= bits {
                            self.a.ubfx(sf, T3, T0, cnt - 1, 1);
                        } else {
                            self.a.movz(false, T3, 0, 0);
                        }
                    }
                    Mnemonic::Sar => {
                        let bit_idx = (cnt - 1).min(bits - 1);
                        self.a.ubfx(sf, T3, T0, bit_idx, 1);
                    }
                    _ => {}
                }
            }

            match m {
                Mnemonic::Shl | Mnemonic::Sal => {
                    if cnt >= bits { self.a.movz(sf, T1, 0, 0); }
                    else { self.a.lsl_imm(sf, T1, T0, cnt); }
                }
                Mnemonic::Shr => {
                    if cnt >= bits { self.a.movz(sf, T1, 0, 0); }
                    else { self.a.lsr_imm(sf, T1, T0, cnt); }
                }
                Mnemonic::Sar => {
                    if w < 4 {
                        self.a.sbfx(false, T0, T0, 0, bits);
                    }
                    let eff = cnt.min(bits - 1);
                    self.a.asr_imm(sf, T1, T0, eff);
                }
                Mnemonic::Ror => {
                    let s = cnt % bits;
                    if w >= 4 {
                        self.a.ror_imm(sf, T1, T0, s);
                    } else if s == 0 {
                        self.a.mov_reg(false, T1, T0);
                    } else {
                        self.a.lsr_imm(false, T1, T0, s);
                        self.a.lsl_imm(false, T2, T0, bits - s);
                        self.a.orr_reg(false, T1, T1, T2);
                    }
                }
                Mnemonic::Rol => {
                    let s = cnt % bits;
                    if w >= 4 {
                        self.a.ror_imm(sf, T1, T0, (bits - s) % bits);
                    } else if s == 0 {
                        self.a.mov_reg(false, T1, T0);
                    } else {
                        self.a.lsl_imm(false, T1, T0, s);
                        self.a.lsr_imm(false, T2, T0, bits - s);
                        self.a.orr_reg(false, T1, T1, T2);
                    }
                }
                _ => unreachable!(),
            }

            if live != 0 {
                if w >= 4 {
                    self.a.cmp_imm(sf, T1, 0);
                } else {
                    self.a.lsl_imm(false, T2, T1, 32 - bits);
                    self.a.cmp_imm(false, T2, 0);
                }
                if need_cf {
                    // Insert T3 (0 or 1) into NZCV bit 29 (AddNormal!)
                    self.a.mrs_nzcv(T2);
                    self.a.bfi(false, T2, T3, 29, 1);
                    self.a.msr_nzcv(T2);
                }
            }
            self.write_op_from(ins, 0, T1, w);
            return;
        }

        // Variable count in CL (note: live == 0 guaranteed by step_flag_mode!)
        if w >= 4 && ins.op0_kind() == OpKind::Register && !matches!(m, Mnemonic::Rol) {
            // ARM uses as many bits of the count as x86 does.
            let (d, _, _) = gpr_info(ins.op0_register()).unwrap();
            let d = d as u32;
            match m {
                Mnemonic::Shr => self.a.lsrv(sf, d, d, RCX_REG),
                Mnemonic::Sar => self.a.asrv(sf, d, d, RCX_REG),
                Mnemonic::Ror => self.a.rorv(sf, d, d, RCX_REG),
                _ => self.a.lslv(sf, d, d, RCX_REG),
            }
            return;
        }
        self.read_op_to(ins, 0, w, T0);
        if w == 8 {
            self.a.ubfx(true, T2, RCX_REG, 0, 6); // cl & 63
        } else {
            self.a.ubfx(false, T2, RCX_REG, 0, 5); // cl & 31
        }
        match m {
            Mnemonic::Shl | Mnemonic::Sal => self.a.lslv(sf, T1, T0, T2),
            Mnemonic::Shr => self.a.lsrv(sf, T1, T0, T2),
            Mnemonic::Sar => {
                if w < 4 {
                    self.a.sbfx(false, T0, T0, 0, bits);
                }
                self.a.asrv(sf, T1, T0, T2);
            }
            Mnemonic::Ror => {
                if w >= 4 {
                    self.a.rorv(sf, T1, T0, T2);
                } else {
                    // (T0 >> (cl % bits)) | (T0 << (bits - (cl % bits)))
                    self.a.ubfx(false, T2, RCX_REG, 0, bits.trailing_zeros());
                    self.a.lsrv(false, T1, T0, T2);
                    self.a.movz(false, T3, bits as u16, 0);
                    self.a.sub_reg(false, T3, T3, T2);
                    self.a.lslv(false, T3, T0, T3);
                    self.a.orr_reg(false, T1, T1, T3);
                }
            }
            Mnemonic::Rol => {
                if w >= 4 {
                    self.a.neg(sf, T3, T2);
                    self.a.rorv(sf, T1, T0, T3);
                } else {
                    self.a.ubfx(false, T2, RCX_REG, 0, bits.trailing_zeros());
                    self.a.lslv(false, T1, T0, T2);
                    self.a.movz(false, T3, bits as u16, 0);
                    self.a.sub_reg(false, T3, T3, T2);
                    self.a.lsrv(false, T3, T0, T3);
                    self.a.orr_reg(false, T1, T1, T3);
                }
            }
            _ => unreachable!(),
        }
        self.write_op_from(ins, 0, T1, w);
    }

    /// Emit `LOCK` LSE atomic RMW (`ADD/SUB/AND/OR/XOR/INC/DEC/XADD/XCHG`).
    fn emit_lock_rmw(&mut self, ins: &Instruction, m: Mnemonic, live: u32) {
        let w = op_byte_size(ins, 0);
        let sf = w == 8;
        self.compute_ea(ins, T0); // T0 = addr

        let (opc, rhs_reg) = match m {
            Mnemonic::Add | Mnemonic::Xadd => {
                self.read_op_to(ins, 1, w, T1);
                (0u32 /* LDADDAL */, T1)
            }
            Mnemonic::Sub => {
                self.read_op_to(ins, 1, w, T1);
                self.a.neg(sf, T2, T1);
                (0u32 /* LDADDAL(-rhs) */, T2)
            }
            Mnemonic::Inc => {
                self.a.movz(sf, T1, 1, 0);
                (0u32, T1)
            }
            Mnemonic::Dec => {
                self.a.movn(sf, T1, 0, 0); // -1
                (0u32, T1)
            }
            Mnemonic::And => {
                self.read_op_to(ins, 1, w, T1);
                self.a.mvn_reg(sf, T2, T1); // LDCLRAL clears bits set in Rs!
                (1u32 /* LDCLRAL */, T2)
            }
            Mnemonic::Or => {
                self.read_op_to(ins, 1, w, T1);
                (3u32 /* LDSETAL */, T1)
            }
            Mnemonic::Xor => {
                self.read_op_to(ins, 1, w, T1);
                (2u32 /* LDEORAL */, T1)
            }
            Mnemonic::Xchg => {
                let src_op = if ins.op0_kind() == OpKind::Memory { 1 } else { 0 };
                self.read_op_to(ins, src_op, w, T1);
                (8u32 /* SWPAL */, T1)
            }
            _ => unreachable!(),
        };

        // Execute SeqCst LSE atomic: old value returned in T3!
        self.a.lse_rmw_al(opc, rhs_reg, T3, T0, w);

        if m == Mnemonic::Xadd {
            self.write_op_from(ins, 1, T3, w);
        } else if m == Mnemonic::Xchg {
            let dst_op = if ins.op0_kind() == OpKind::Memory { 1 } else { 0 };
            self.write_op_from(ins, dst_op, T3, w);
            return;
        }

        if live != 0 {
            match m {
                Mnemonic::Add | Mnemonic::Xadd => {
                    if w >= 4 {
                        self.a.adds_reg(sf, XZR, T3, T1);
                    } else {
                        let sh = 32 - w * 8;
                        self.a.lsl_imm(false, T0, T3, sh);
                        self.a.lsl_imm(false, T2, T1, sh);
                        self.a.adds_reg(false, XZR, T0, T2);
                    }
                }
                Mnemonic::Sub => {
                    if w >= 4 {
                        self.a.subs_reg(sf, XZR, T3, T1);
                    } else {
                        let sh = 32 - w * 8;
                        self.a.lsl_imm(false, T0, T3, sh);
                        self.a.lsl_imm(false, T2, T1, sh);
                        self.a.subs_reg(false, XZR, T0, T2);
                    }
                }
                Mnemonic::Inc => {
                    if w >= 4 {
                        self.a.adds_imm(sf, XZR, T3, 1, false);
                    } else {
                        let sh = 32 - w * 8;
                        self.a.lsl_imm(false, T0, T3, sh);
                        self.a.movz(false, T2, 1, 0);
                        self.a.lsl_imm(false, T2, T2, sh);
                        self.a.adds_reg(false, XZR, T0, T2);
                    }
                }
                Mnemonic::Dec => {
                    if w >= 4 {
                        self.a.subs_imm(sf, XZR, T3, 1, false);
                    } else {
                        let sh = 32 - w * 8;
                        self.a.lsl_imm(false, T0, T3, sh);
                        self.a.movz(false, T2, 1, 0);
                        self.a.lsl_imm(false, T2, T2, sh);
                        self.a.subs_reg(false, XZR, T0, T2);
                    }
                }
                Mnemonic::And => {
                    if w >= 4 {
                        self.a.ands_reg(sf, XZR, T3, T1);
                    } else {
                        self.a.and_reg(false, T0, T3, T1);
                        self.a.lsl_imm(false, T0, T0, 32 - w * 8);
                        self.a.cmp_imm(false, T0, 0);
                    }
                }
                Mnemonic::Or => {
                    self.a.orr_reg(sf, T0, T3, T1);
                    if w >= 4 {
                        self.a.cmp_imm(sf, T0, 0);
                    } else {
                        self.a.lsl_imm(false, T0, T0, 32 - w * 8);
                        self.a.cmp_imm(false, T0, 0);
                    }
                }
                Mnemonic::Xor => {
                    self.a.eor_reg(sf, T0, T3, T1);
                    if w >= 4 {
                        self.a.cmp_imm(sf, T0, 0);
                    } else {
                        self.a.lsl_imm(false, T0, T0, 32 - w * 8);
                        self.a.cmp_imm(false, T0, 0);
                    }
                }
                _ => {}
            }
        }
    }

    // ------------------------------------------------------------------
    // CALL & Tail-JMP CodeTable Dispatch
    // ------------------------------------------------------------------

    /// Emit direct or indirect `CALL` with:
    /// - Fast path 0: pure straight-line leaf (`<=24` insns) inlined directly!
    /// - Fast path 1 (direct CALL): 1-word direct `BL stub` patched to `BL target_dynarec` (0 CodeTable miss, 0 BLR)!
    /// - Fast path 2 (indirect CALL / unpatched direct CALL): 4-probe same-cacheline CodeTable lookup (`probes 0..3`)!
    fn emit_call(&mut self, ins: &Instruction) {
        let resume_pc = ins.next_ip();
        let direct_target = match ins.op0_kind() {
            OpKind::NearBranch64 | OpKind::NearBranch32 | OpKind::NearBranch16 => {
                Some(ins.near_branch_target())
            }
            _ => None,
        };

        // Fast path 0: small self-contained leaf (<= 24 insns, <= 5 blocks) inlined directly!
        if let Some(tva) = direct_target {
            if let Some(leaf) = self.inlined_leaves.get(&tva).cloned() {
                let done_lbl = self.a.new_label();
                let mut leaf_labels: HashMap<u64, usize> = HashMap::with_capacity(leaf.starts.len());
                for &s in &leaf.starts {
                    leaf_labels.insert(s, self.a.new_label());
                }
                let saved_labels = core::mem::replace(&mut self.blk_labels, leaf_labels);
                let saved_ret = self.inline_ret_lbl.replace(done_lbl);
                let saved_next = self.next_start;

                for (bi, &start) in leaf.starts.iter().enumerate() {
                    self.next_start = leaf.starts.get(bi + 1).copied();
                    let lbl = self.blk_labels[&start];
                    self.a.bind(lbl);
                    let mut leaf_mode = leaf.blk_modes.get(&start).copied().unwrap_or(FlagMode::Unknown);
                    let mut pc = start;
                    while let Some(leaf_ins) = leaf.instructions.get(&pc) {
                        if pc != start && self.blk_labels.contains_key(&pc) {
                            let next_emitted = leaf.starts.get(bi + 1).copied();
                            if next_emitted != Some(pc) {
                                self.a.b(self.blk_labels[&pc]);
                            }
                            break;
                        }
                        let leaf_live = leaf.live_flags.get(&pc).copied().unwrap_or(0);
                        self.lanes_after = leaf.lanes.get(&pc).copied().unwrap_or(lanes::After { read: lanes::ALL, zero: 0 });
                        let is_term = self.lower_insn_with_live(leaf_ins, leaf_mode, leaf_live);
                        leaf_mode = step_flag_mode(leaf_ins, leaf_mode, leaf_live)
                            .unwrap_or(FlagMode::Unknown);
                        if is_term {
                            break;
                        }
                        pc = leaf_ins.next_ip();
                    }
                }

                self.blk_labels = saved_labels;
                self.inline_ret_lbl = saved_ret;
                self.next_start = saved_next;
                self.a.bind(done_lbl);
                return;
            }
        }

        // Fast path 1: direct CALL -> ultra-compact 7-insn hot call site with 1-branch return check & patchable `BL`!
        if let Some(tva) = direct_target {
            self.a.ldr_lit64(T1, resume_pc);
            self.a.str64_pre(T1, RSP_REG, -8);

            let stub_lbl = self.a.new_label();
            let finish_lbl = self.a.new_label();
            let post_call_lbl = self.a.new_label();

            let patch_off = self.a.cur_byte_off();
            self.a.bl(stub_lbl);
            if self.pe.map(|p| p.contains_code(tva) && !p.is_eh_entry(tva)).unwrap_or(false) {
                self.direct_branches.push((patch_off, tva, false));
            }

            // The address alone tells: after an error it is never a real one (see `emit_result`), and with
            // SE_TAIL_PENDING, "go to the return address" is a return. T0 is for `shared_finish_lbl`.
            self.a.ldr_lit64(T0, resume_pc);
            self.a.cmp_reg(true, RA_REG, T0);
            self.a.b_cond(Cond::Ne, finish_lbl);
            self.a.bind(post_call_lbl);

            self.cold_direct_calls.push(ColdDirectCallStub {
                stub_lbl,
                finish_lbl,
                post_call_lbl,
                target_va: tva,
                resume_pc,
            });
            return;
        }

        // Indirect CALL: read target VA into T0 BEFORE pushing resume_pc (in case CALL [rsp+N]!).
        self.read_op_to(ins, 0, 8, T0);
        self.a.ldr_lit64(T1, resume_pc);
        self.a.str64_pre(T1, RSP_REG, -8);

        if ENTRY_MAP.load(core::sync::atomic::Ordering::Relaxed) {
            let (finish_lbl, post_call_lbl) = (self.a.new_label(), self.a.new_label());
            self.a.ldr_uimm(RA_REG, T0, 0, 4);
            self.a.add_reg(true, RA_REG, TABLE_REG, RA_REG);
            self.a.blr(RA_REG);
            self.a.ldr_lit64(T0, resume_pc);
            self.a.cmp_reg(true, RA_REG, T0);
            self.a.b_cond(Cond::Ne, finish_lbl);
            self.a.bind(post_call_lbl);
            self.cold_calls.push(ColdCallStub { miss_lbl: None, finish_lbl, post_call_lbl, resume_pc });
            return;
        }

        // Load HASH_MUL from L1-D-hot DynarecRuntime (zero per-site literal pool!)
        self.a.ldr_uimm(T2, RT_REG, OFF_HASH_MUL, 8);
        self.a.mul(true, T2, T0, T2);
        self.a.lsr_imm(true, T2, T2, CODE_TABLE_HASH_SHIFT);
        self.a.add_reg_lsl(true, T2, TABLE_REG, T2, 4);

        let miss_lbl = self.a.new_label();
        let finish_lbl = self.a.new_label();
        let after_call_lbl = self.a.new_label();
        let post_call_lbl = self.a.new_label();

        // Probe 0 inline on hot path; probe 1..3 + tagged + miss share `rt.direct_call_tramp`.
        self.a.ldp64(T3, RA_REG, T2, 0);
        self.a.cmp_reg(true, T3, T0);
        self.a.b_cond(Cond::Ne, miss_lbl);
        self.a.cbz(true, RA_REG, miss_lbl);
        self.a.tst_imm3(RA_REG);
        self.a.b_cond(Cond::Ne, miss_lbl);
        self.a.blr(RA_REG);

        self.a.bind(after_call_lbl);
        self.a.ldr_lit64(T0, resume_pc);
        self.a.cmp_reg(true, RA_REG, T0);
        self.a.b_cond(Cond::Ne, finish_lbl);
        self.a.bind(post_call_lbl);

        self.cold_calls.push(ColdCallStub {
            miss_lbl: Some((miss_lbl, after_call_lbl)),
            finish_lbl,
            post_call_lbl,
            resume_pc,
        });
    }

    /// The end of `RET`, once the return address is in `RA_REG` and off the stack.
    fn emit_return(&mut self) {
        self.a.movz(false, RC_REG, SE_OK as u16, 0);
        if self.has_calls {
            self.a.ldp64_post(FP, LR, SP, 16);
        }
        self.a.ret();
    }

    /// Two pushes, two pops, or a pop and a return as one access. Returns the second instruction.
    fn emit_stack_pair(&mut self, ins: &Instruction) -> Option<Instruction> {
        let reg = |i: &Instruction| {
            let (r, w, _) = (i.op0_kind() == OpKind::Register).then(|| gpr_info(i.op0_register()))??;
            (w == 8 && r as u32 != RSP_REG).then_some(r as u32)
        };
        let m = ins.mnemonic();
        if !matches!(m, Mnemonic::Push | Mnemonic::Pop) || self.blk_labels.contains_key(&ins.next_ip()) {
            return None;
        }
        let next = *self.decoded.instructions.get(&ins.next_ip())?;
        let first = reg(ins)?;
        if m == Mnemonic::Pop && next.mnemonic() == Mnemonic::Ret && next.op_count() == 0 {
            self.a.ldp64_post(first, RA_REG, RSP_REG, 16);
            self.emit_return();
            return Some(next);
        }
        if next.mnemonic() != m {
            return None;
        }
        let second = reg(&next)?;
        if m == Mnemonic::Push {
            self.a.stp64_pre(second, first, RSP_REG, -16);
        } else if first != second {
            self.a.ldp64_post(first, second, RSP_REG, 16);
        } else {
            return None;
        }
        Some(next)
    }

    /// Emit direct external tail jump to `target_va`: 1-word patchable `B` (0 insns overhead in leaves!).
    fn emit_direct_tail_jmp(&mut self, target_va: u64) {
        if self.has_calls {
            self.a.ldp64_post(FP, LR, SP, 16);
        }
        let stub_lbl = self.a.new_label();
        let patch_off = self.a.cur_byte_off();
        self.a.b(stub_lbl);
        if self.pe.map(|p| p.contains_code(target_va) && !p.is_eh_entry(target_va)).unwrap_or(false) {
            self.direct_branches.push((patch_off, target_va, true));
        }
        self.cold_direct_tails.push(ColdDirectTailStub { stub_lbl, target_va });
    }

    /// `switch`: jump to the case that was read from the table (see `compile`). Goes on if there is no such case.
    fn emit_table_jmp(&mut self, targets: &[u64]) {
        let (table, none) = (self.a.new_label(), self.a.new_label());
        self.a.ldr_uimm(T1, CPU_REG, OFF_SWITCH_CASE, 4);
        self.a.mov_imm32(T2, targets.len() as u32);
        self.a.cmp_reg(false, T1, T2);
        self.a.b_cond(Cond::Cs, none);
        self.a.adr(T2, table);
        self.a.add_reg_lsl(true, T2, T2, T1, 2);
        self.a.br(T2);
        self.a.bind(table);
        for &t in targets {
            let lbl = self.blk_labels.get(&t).copied().unwrap_or_else(|| {
                let lbl = self.a.new_label();
                self.cold_tails.push(ColdTailStub { lbl, target_va: t });
                lbl
            });
            self.a.b(lbl);
        }
        self.a.bind(none);
    }

    /// Emit compact indirect external tail jump to target VA already in `T0` (x22);
    /// probe 0 inline, slow path (probes 1..3 / tagged / miss) shared via `rt.direct_tail_tramp`!
    fn emit_tail_jmp_reg(&mut self) {
        if self.has_calls {
            self.a.ldp64_post(FP, LR, SP, 16);
        }
        if ENTRY_MAP.load(core::sync::atomic::Ordering::Relaxed) {
            self.a.ldr_uimm(RA_REG, T0, 0, 4);
            self.a.add_reg(true, RA_REG, TABLE_REG, RA_REG);
            self.a.br(RA_REG);
            return;
        }
        self.a.ldr_uimm(T2, RT_REG, OFF_HASH_MUL, 8);
        self.a.mul(true, T2, T0, T2);
        self.a.lsr_imm(true, T2, T2, CODE_TABLE_HASH_SHIFT);
        self.a.add_reg_lsl(true, T2, TABLE_REG, T2, 4);

        let slow = self.a.new_label();
        self.a.ldp64(T3, RA_REG, T2, 0);
        self.a.cmp_reg(true, T3, T0);
        self.a.b_cond(Cond::Ne, slow);
        self.a.cbz(true, RA_REG, slow);
        self.a.tst_imm3(RA_REG);
        self.a.b_cond(Cond::Ne, slow);
        self.a.br(RA_REG);

        self.a.bind(slow);
        self.a.ldr_uimm(T3, RT_REG, OFF_DIRECT_TAIL_TRAMP, 8);
        self.a.br(T3);
    }

    // ------------------------------------------------------------------
    // SSE / SSE2 / SSSE3 / SSE4.1 Lowering (Permanent v0..v15!)
    // ------------------------------------------------------------------

    /// `dst = [a[s0], a[s1], b[s2], b[s3]]`, for 32-bit lanes. Inserting lanes one by one into a scratch register
    /// makes every shuffle wait for the last one that used that register, so each path here starts from a fresh value.
    fn emit_shuffle(&mut self, dst: u32, a: u32, b: u32, s: [u32; 4]) {
        let x = &mut self.a;
        if a == b {
            match s {
                [0, 1, 2, 3] => return x.mov_v(dst, a),
                [i, j, k, l] if i == j && j == k && k == l => return x.dup_4s_elem(dst, a, i),
                [0, 0, 1, 1] => return x.zip1_4s(dst, a, a),
                [2, 2, 3, 3] => return x.zip2_4s(dst, a, a),
                [0, 0, 2, 2] => return x.trn1_4s(dst, a, a),
                [1, 1, 3, 3] => return x.trn2_4s(dst, a, a),
                [1, 0, 3, 2] => return x.rev64_4s(dst, a),
                [1, 2, 3, 0] => return x.ext_16b(dst, a, a, 4),
                [3, 0, 1, 2] => return x.ext_16b(dst, a, a, 12),
                _ => {}
            }
        }
        match s {
            [0, 1, 0, 1] => return x.zip1_2d(dst, a, b),
            [2, 3, 2, 3] => return x.zip2_2d(dst, a, b),
            [0, 2, 0, 2] => return x.uzp1_4s(dst, a, b),
            [1, 3, 1, 3] => return x.uzp2_4s(dst, a, b),
            [2, 3, 0, 1] => return x.ext_16b(dst, a, b, 8),
            [i, j, k, l] if i == j && k == l => {
                x.dup_4s_elem(VT1, a, i);
                x.dup_4s_elem(VT2, b, k);
                return x.zip1_2d(dst, VT1, VT2);
            }
            _ => {}
        }
        // Start from whichever copy already has the most lanes in place.
        let from_a = (s[0] == 0) as u32 + (s[1] == 1) as u32 + if a == b { (s[2] == 2) as u32 + (s[3] == 3) as u32 } else { 0 };
        let from_b = (s[2] == 2) as u32 + (s[3] == 3) as u32;
        let start = if from_a >= from_b { a } else { b };
        x.mov_v(VT1, start);
        for lane in 0..4 {
            let src = if lane < 2 { a } else { b };
            if src != start || s[lane as usize] != lane {
                x.ins_v_elem(VT1, lane, src, s[lane as usize], 4);
            }
        }
        x.mov_v(dst, VT1);
    }

    /// For conversions to i32: ones in the lanes of VT1 where `src` is below 2^31 (and not NaN), and the smallest i32 in
    /// all lanes of VT2, which is x86's answer for the others.
    fn emit_fits_4s(&mut self, src: u32) {
        self.a.movi_4s_top(VT1, 0x4F);
        self.a.fcmgt_4s(VT1, VT1, src);
        self.a.movi_4s_top(VT2, 0x80);
    }

    fn emit_sse(&mut self, ins: &Instruction, m: Mnemonic) {
        match m {
            Mnemonic::Movaps
            | Mnemonic::Movups
            | Mnemonic::Movapd
            | Mnemonic::Movupd
            | Mnemonic::Movdqa
            | Mnemonic::Movdqu
            | Mnemonic::Movntps
            | Mnemonic::Movntpd
            | Mnemonic::Movntdq => {
                if ins.op0_kind() == OpKind::Register {
                    let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                    if ins.op1_kind() == OpKind::Register {
                        let src = xmm_index(ins.op1_register()).unwrap() as u32;
                        self.a.mov_v(dst, src);
                    } else {
                        self.load_xmm_mem(ins, dst, 16);
                    }
                } else {
                    let src = xmm_index(ins.op1_register()).unwrap() as u32;
                    self.store_xmm_mem(ins, src, 16);
                }
            }
            Mnemonic::Movss | Mnemonic::Movsd => {
                let bytes = if m == Mnemonic::Movsd { 8 } else { 4 };
                if ins.op0_kind() == OpKind::Register {
                    let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                    if ins.op1_kind() == OpKind::Register {
                        // reg <- reg: insert lane 0, preserve upper lanes!
                        let src = xmm_index(ins.op1_register()).unwrap() as u32;
                        self.put_scalar(dst, src, bytes);
                    } else {
                        // reg <- mem: ARM64 LDR Sd/Dd automatically zero-extends upper bits!
                        self.load_xmm_mem(ins, dst, bytes);
                    }
                } else {
                    let src = xmm_index(ins.op1_register()).unwrap() as u32;
                    self.store_xmm_mem(ins, src, bytes);
                }
            }
            Mnemonic::Movd | Mnemonic::Movq => {
                let is_q = m == Mnemonic::Movq;
                let bytes = if is_q { 8 } else { 4 };
                if ins.op0_kind() == OpKind::Register && ins.op0_register().is_xmm() {
                    let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                    match ins.op1_kind() {
                        OpKind::Register if ins.op1_register().is_xmm() => {
                            let src = xmm_index(ins.op1_register()).unwrap() as u32;
                            self.a.umov_x(T0, src, 0);
                            self.a.fmov_to_v(true, dst, T0); // zero-extends upper 64 bits!
                        }
                        OpKind::Register => {
                            let r = self.read_op_fast(ins, 1, bytes, T0);
                            self.a.fmov_to_v(is_q, dst, r); // zero-extends upper lanes!
                        }
                        OpKind::Memory => {
                            self.load_xmm_mem(ins, dst, bytes);
                        }
                        _ => unreachable!(),
                    }
                } else {
                    let src = xmm_index(ins.op1_register()).unwrap() as u32;
                    if ins.op0_kind() == OpKind::Register {
                        let (didx, _, _) = gpr_info(ins.op0_register()).unwrap();
                        self.a.fmov_from_v(is_q, didx as u32, src);
                    } else {
                        self.store_xmm_mem(ins, src, bytes);
                    }
                }
            }

            // Scalar FP arithmetic (preserves upper lanes of dst!)
            Mnemonic::Addss | Mnemonic::Subss | Mnemonic::Mulss | Mnemonic::Divss | Mnemonic::Sqrtss
            | Mnemonic::Minss | Mnemonic::Maxss
            | Mnemonic::Addsd | Mnemonic::Subsd | Mnemonic::Mulsd | Mnemonic::Divsd | Mnemonic::Sqrtsd
            | Mnemonic::Minsd | Mnemonic::Maxsd => {
                let dbl = matches!(
                    m,
                    Mnemonic::Addsd | Mnemonic::Subsd | Mnemonic::Mulsd | Mnemonic::Divsd
                    | Mnemonic::Sqrtsd | Mnemonic::Minsd | Mnemonic::Maxsd
                );
                let bytes = if dbl { 8 } else { 4 };
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let rhs = self.read_xmm_fast(ins, 1, bytes, VT0);
                let to = self.scalar_target(dst, VT1, bytes);
                match m {
                    Mnemonic::Addss | Mnemonic::Addsd => self.a.fadd_sc(dbl, to, dst, rhs),
                    Mnemonic::Subss | Mnemonic::Subsd => self.a.fsub_sc(dbl, to, dst, rhs),
                    Mnemonic::Mulss | Mnemonic::Mulsd => self.a.fmul_sc(dbl, to, dst, rhs),
                    Mnemonic::Divss | Mnemonic::Divsd => self.a.fdiv_sc(dbl, to, dst, rhs),
                    Mnemonic::Sqrtss | Mnemonic::Sqrtsd => self.a.fsqrt_sc(dbl, to, rhs),
                    Mnemonic::Minss | Mnemonic::Minsd => {
                        // x86 MINSS/MINSD: if (a < b) a else b (NaN/±0 returns rhs; NEVER clobbers NZCV!)
                        if dbl { self.a.fcmgt_2d(VT1, rhs, dst); } else { self.a.fcmgt_4s(VT1, rhs, dst); }
                        self.a.bsl_v(VT1, dst, rhs);
                        self.put_scalar(dst, VT1, bytes);
                        return;
                    }
                    Mnemonic::Maxss | Mnemonic::Maxsd => {
                        // x86 MAXSS/MAXSD: if (a > b) a else b (NaN/±0 returns rhs; NEVER clobbers NZCV!)
                        if dbl { self.a.fcmgt_2d(VT1, dst, rhs); } else { self.a.fcmgt_4s(VT1, dst, rhs); }
                        self.a.bsl_v(VT1, dst, rhs);
                        self.put_scalar(dst, VT1, bytes);
                        return;
                    }
                    _ => unreachable!(),
                }
                self.put_scalar(dst, to, bytes);
            }

            Mnemonic::Comiss | Mnemonic::Ucomiss | Mnemonic::Comisd | Mnemonic::Ucomisd => {
                let dbl = matches!(m, Mnemonic::Comisd | Mnemonic::Ucomisd);
                let bytes = if dbl { 8 } else { 4 };
                let lhs = xmm_index(ins.op0_register()).unwrap() as u32;
                let rhs = self.read_xmm_fast(ins, 1, bytes, VT0);
                self.a.fcmp_sc(dbl, lhs, rhs);
            }

            // Packed 128-bit FP arithmetic
            Mnemonic::Addps | Mnemonic::Subps | Mnemonic::Mulps | Mnemonic::Divps | Mnemonic::Sqrtps
            | Mnemonic::Addpd | Mnemonic::Subpd | Mnemonic::Mulpd | Mnemonic::Divpd | Mnemonic::Sqrtpd => {
                let dbl = matches!(
                    m,
                    Mnemonic::Addpd | Mnemonic::Subpd | Mnemonic::Mulpd | Mnemonic::Divpd | Mnemonic::Sqrtpd
                );
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let rhs = self.read_xmm_fast(ins, 1, 16, VT0);
                match m {
                    Mnemonic::Addps | Mnemonic::Addpd => self.a.fadd_v(dbl, dst, dst, rhs),
                    Mnemonic::Subps | Mnemonic::Subpd => self.a.fsub_v(dbl, dst, dst, rhs),
                    Mnemonic::Mulps | Mnemonic::Mulpd => self.a.fmul_v(dbl, dst, dst, rhs),
                    Mnemonic::Divps | Mnemonic::Divpd => self.a.fdiv_v(dbl, dst, dst, rhs),
                    Mnemonic::Sqrtps | Mnemonic::Sqrtpd => self.a.fsqrt_v(dbl, dst, rhs),
                    _ => unreachable!(),
                }
            }

            Mnemonic::Minps | Mnemonic::Maxps | Mnemonic::Minpd | Mnemonic::Maxpd => {
                // x86 exact NaN semantics: MIN = (a < b) ? a : b; MAX = (a > b) ? a : b
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let rhs = self.read_xmm_fast(ins, 1, 16, VT0);
                match m {
                    Mnemonic::Minps => self.a.fcmgt_4s(VT1, rhs, dst), // rhs > dst == dst < rhs
                    Mnemonic::Maxps => self.a.fcmgt_4s(VT1, dst, rhs),
                    Mnemonic::Minpd => self.a.fcmgt_2d(VT1, rhs, dst),
                    Mnemonic::Maxpd => self.a.fcmgt_2d(VT1, dst, rhs),
                    _ => unreachable!(),
                }
                self.a.bsl_v(VT1, dst, rhs);
                self.a.mov_v(dst, VT1);
            }

            Mnemonic::Cmpps | Mnemonic::Cmppd => {
                let dbl = m == Mnemonic::Cmppd;
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let rhs = self.read_xmm_fast(ins, 1, 16, VT0);
                let pred = ins.immediate8() & 7;
                macro_rules! fcmp_eq { ($d:expr, $a:expr, $b:expr) => { if dbl { self.a.fcmeq_2d($d, $a, $b); } else { self.a.fcmeq_4s($d, $a, $b); } }; }
                macro_rules! fcmp_gt { ($d:expr, $a:expr, $b:expr) => { if dbl { self.a.fcmgt_2d($d, $a, $b); } else { self.a.fcmgt_4s($d, $a, $b); } }; }
                macro_rules! fcmp_ge { ($d:expr, $a:expr, $b:expr) => { if dbl { self.a.fcmge_2d($d, $a, $b); } else { self.a.fcmge_4s($d, $a, $b); } }; }
                match pred {
                    0 => fcmp_eq!(dst, dst, rhs),                 // EQ
                    1 => fcmp_gt!(dst, rhs, dst),                 // LT (rhs > dst)
                    2 => fcmp_ge!(dst, rhs, dst),                 // LE (rhs >= dst)
                    3 => {
                        // UNORD: !(dst==dst && rhs==rhs)
                        fcmp_eq!(VT1, dst, dst);
                        fcmp_eq!(VT2, rhs, rhs);
                        self.a.and_v(VT1, VT1, VT2);
                        self.a.not_v(dst, VT1);
                    }
                    4 => {
                        // NEQ: !(dst == rhs)
                        fcmp_eq!(VT1, dst, rhs);
                        self.a.not_v(dst, VT1);
                    }
                    5 => {
                        // NLT: !(rhs > dst)
                        fcmp_gt!(VT1, rhs, dst);
                        self.a.not_v(dst, VT1);
                    }
                    6 => {
                        // NLE: !(rhs >= dst)
                        fcmp_ge!(VT1, rhs, dst);
                        self.a.not_v(dst, VT1);
                    }
                    7 => {
                        // ORD: (dst==dst) & (rhs==rhs)
                        fcmp_eq!(VT1, dst, dst);
                        fcmp_eq!(VT2, rhs, rhs);
                        self.a.and_v(dst, VT1, VT2);
                    }
                    _ => unreachable!(),
                }
            }

            Mnemonic::Rcpps | Mnemonic::Rsqrtps => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let rhs = self.read_xmm_fast(ins, 1, 16, VT0);
                // Exact 1.0f / x or 1.0f / sqrt(x) (even more accurate than x86 12-bit approx!)
                self.a.mov_imm32(T0, 1.0f32.to_bits());
                self.a.dup_4s_gpr(VT1, T0);
                if m == Mnemonic::Rsqrtps {
                    self.a.fsqrt_v(false, VT2, rhs);
                    self.a.fdiv_v(false, dst, VT1, VT2);
                } else {
                    self.a.fdiv_v(false, dst, VT1, rhs);
                }
            }

            // Packed 128-bit bitwise logic
            Mnemonic::Andps | Mnemonic::Andpd | Mnemonic::Pand => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let rhs = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.and_v(dst, dst, rhs);
            }
            Mnemonic::Andnps | Mnemonic::Andnpd | Mnemonic::Pandn => {
                // x86: dst = (~dst) & rhs == ARM64 BIC(rhs, dst)!
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let rhs = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.bic_v(dst, rhs, dst);
            }
            Mnemonic::Orps | Mnemonic::Orpd | Mnemonic::Por => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let rhs = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.orr_v(dst, dst, rhs);
            }
            Mnemonic::Xorps | Mnemonic::Xorpd | Mnemonic::Pxor => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                if ins.op1_register() == ins.op0_register() && self.lanes_after.read >> (4 * dst) & 15 == 0 {
                    return; // only there to free x86's scalar conversions from the old value
                }
                let rhs = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.eor_v(dst, dst, rhs);
            }

            // Conversions
            Mnemonic::Cvtsi2ss | Mnemonic::Cvtsi2sd => {
                let dbl = m == Mnemonic::Cvtsi2sd;
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let sw = op_byte_size(ins, 1);
                let src = self.read_op_fast(ins, 1, sw, T0);
                let bytes = if dbl { 8 } else { 4 };
                let to = self.scalar_target(dst, VT0, bytes);
                self.a.scvtf_sc(sw == 8, dbl, to, src);
                self.put_scalar(dst, to, bytes);
            }
            Mnemonic::Cvtss2sd => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let src = self.read_xmm_fast(ins, 1, 4, VT0);
                let to = self.scalar_target(dst, VT1, 8);
                self.a.fcvt_s_to_d(to, src);
                self.put_scalar(dst, to, 8);
            }
            Mnemonic::Cvtsd2ss => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let src = self.read_xmm_fast(ins, 1, 8, VT0);
                let to = self.scalar_target(dst, VT1, 4);
                self.a.fcvt_d_to_s(to, src);
                self.put_scalar(dst, to, 4);
            }
            Mnemonic::Cvttss2si | Mnemonic::Cvttsd2si | Mnemonic::Cvtss2si | Mnemonic::Cvtsd2si => {
                let dbl = matches!(m, Mnemonic::Cvttsd2si | Mnemonic::Cvtsd2si);
                let trunc = matches!(m, Mnemonic::Cvttss2si | Mnemonic::Cvttsd2si);
                let dw = op_byte_size(ins, 0);
                let (didx, _, _) = gpr_info(ins.op0_register()).unwrap();
                let src = self.read_xmm_fast(ins, 1, if dbl { 8 } else { 4 }, VT0);
                // What doesn't fit gives the smallest integer on x86, NaN too. ARM only agrees for negative numbers.
                // Conversions to u64 rely on it. MI: less than the limit, and not NaN.
                let keep_flags = self.live_flags.get(&ins.ip()).is_none_or(|&f| f != 0);
                if keep_flags {
                    self.a.mrs_nzcv(T2);
                }
                let limit = match (dbl, dw == 8) {
                    (false, false) => 0x4F00_0000,
                    (false, true) => 0x5F00_0000,
                    (true, true) => 0x43E0_0000_0000_0000,
                    (true, false) if trunc => 0x41E0_0000_0000_0000,
                    (true, false) => 0x41DF_FFFF_FFE0_0000, // 2^31 - 0.5, which rounds up
                };
                self.a.mov_imm64(T0, limit);
                self.a.fmov_to_v(dbl, VT1, T0);
                self.a.fcmp_sc(dbl, src, VT1);
                if trunc {
                    self.a.fcvtzs_sc(dw == 8, dbl, T0, src);
                } else {
                    self.a.fcvtns_sc(dw == 8, dbl, T0, src);
                }
                self.a.movz(dw == 8, T1, 0x8000, if dw == 8 { 48 } else { 16 });
                self.a.csel(dw == 8, didx as u32, T0, T1, Cond::Mi);
                if keep_flags {
                    self.a.msr_nzcv(T2);
                }
            }
            Mnemonic::Cvtdq2ps => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let src = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.scvtf_4s(dst, src);
            }
            Mnemonic::Cvttps2dq => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let src = self.read_xmm_fast(ins, 1, 16, VT0);
                self.emit_fits_4s(src);
                self.a.fcvtzs_4s(dst, src);
                self.a.bif_v(dst, VT2, VT1);
            }
            Mnemonic::Cvtps2dq => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let src = self.read_xmm_fast(ins, 1, 16, VT0);
                self.emit_fits_4s(src);
                self.a.fcvtns_4s(dst, src);
                self.a.bif_v(dst, VT2, VT1);
            }
            Mnemonic::Cvtps2pd => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let src = self.read_xmm_fast(ins, 1, 8, VT0);
                self.a.fcvtl_2d_2s(dst, src);
            }
            Mnemonic::Cvtpd2ps => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let src = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.fcvtn_2s_2d(dst, src);
            }
            Mnemonic::Movmskps => {
                let (didx, _, _) = gpr_info(ins.op0_register()).unwrap();
                let src = xmm_index(ins.op1_register()).unwrap() as u32;
                self.a.ushr_v_imm(64 - 31, VT0, src); // the top bit of each lane; then two together, then all four
                self.a.usra_v_imm(128 - 31, VT0, VT0);
                self.a.umov_w(T0, VT0, 0);
                self.a.umov_w(T1, VT0, 2);
                self.a.add_reg_lsl(false, didx as u32, T0, T1, 2);
                // As long as the sequence before it: the engine's hooks know places in some of these functions by offset.
                for _ in 0..5 { self.a.nop(); }
            }
            Mnemonic::Movmskpd => {
                let (didx, _, _) = gpr_info(ins.op0_register()).unwrap();
                let src = xmm_index(ins.op1_register()).unwrap() as u32;
                self.a.umov_x(T0, src, 0);
                self.a.umov_x(T1, src, 1);
                self.a.lsr_imm(true, T0, T0, 63);
                self.a.lsr_imm(true, T1, T1, 63);
                self.a.add_reg_lsl(false, didx as u32, T0, T1, 1);
            }
            Mnemonic::Punpcklbw => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let src = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.zip1_16b(dst, dst, src);
            }
            Mnemonic::Punpckhbw => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let src = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.zip2_16b(dst, dst, src);
            }
            Mnemonic::Punpcklwd => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let src = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.zip1_8h(dst, dst, src);
            }
            Mnemonic::Punpckhwd => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let src = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.zip2_8h(dst, dst, src);
            }
            Mnemonic::Punpckldq => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let src = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.zip1_4s(dst, dst, src);
            }
            Mnemonic::Punpckhdq => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let src = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.zip2_4s(dst, dst, src);
            }
            Mnemonic::Punpcklqdq => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let src = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.zip1_2d(dst, dst, src);
            }
            Mnemonic::Punpckhqdq => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let src = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.zip2_2d(dst, dst, src);
            }
            Mnemonic::Pextrd | Mnemonic::Extractps => {
                let src = xmm_index(ins.op1_register()).unwrap() as u32;
                let idx = (ins.immediate8() & 3) as u32;
                self.a.umov_w(T0, src, idx);
                self.write_op_from(ins, 0, T0, 4);
            }
            Mnemonic::Pextrq => {
                let src = xmm_index(ins.op1_register()).unwrap() as u32;
                let idx = (ins.immediate8() & 1) as u32;
                self.a.umov_x(T0, src, idx);
                self.write_op_from(ins, 0, T0, 8);
            }
            Mnemonic::Pinsrd => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let idx = (ins.immediate8() & 3) as u32;
                let r = self.read_op_fast(ins, 1, 4, T0);
                self.a.ins_w_gpr(dst, idx, r);
            }
            Mnemonic::Pinsrq => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let idx = (ins.immediate8() & 1) as u32;
                let r = self.read_op_fast(ins, 1, 8, T0);
                self.a.ins_x_gpr(dst, idx, r);
            }
            Mnemonic::Psllw | Mnemonic::Psrlw | Mnemonic::Psraw
            | Mnemonic::Pslld | Mnemonic::Psrld | Mnemonic::Psrad
            | Mnemonic::Psllq | Mnemonic::Psrlq if ins.op1_kind() != OpKind::Immediate8 => {
                // One count for all lanes: the lower 64 bits of the operand. Anything too large counts as 64, which
                // clears the lanes, or fills them with their sign.
                let sz = match m {
                    Mnemonic::Psllw | Mnemonic::Psrlw | Mnemonic::Psraw => 1,
                    Mnemonic::Pslld | Mnemonic::Psrld | Mnemonic::Psrad => 2,
                    _ => 3,
                };
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let count = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.uqxtn_2s(VT1, count);
                self.a.movi_4s(VT2, 64);
                self.a.umin_4s(VT1, VT1, VT2);
                match sz { 1 => self.a.dup_8h_elem0(VT1, VT1), 2 => self.a.dup_4s_elem(VT1, VT1, 0), _ => self.a.dup_2d_elem(VT1, VT1, 0) }
                if !matches!(m, Mnemonic::Psllw | Mnemonic::Pslld | Mnemonic::Psllq) { self.a.neg_v(sz, VT1, VT1); }
                if matches!(m, Mnemonic::Psraw | Mnemonic::Psrad) { self.a.sshl_v(sz, dst, dst, VT1); } else { self.a.ushl_v(sz, dst, dst, VT1); }
            }
            Mnemonic::Psllw | Mnemonic::Psrlw | Mnemonic::Psraw
            | Mnemonic::Pslld | Mnemonic::Psrld | Mnemonic::Psrad
            | Mnemonic::Psllq | Mnemonic::Psrlq => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let cnt = ins.immediate8() as u32;
                if cnt == 0 {
                    // no-op
                } else {
                    match m {
                        Mnemonic::Psllw => {
                            if cnt >= 16 { self.a.movi_zero_v(dst); }
                            else { self.a.shl_v_imm(16 + cnt, dst, dst); }
                        }
                        Mnemonic::Psrlw => {
                            if cnt >= 16 { self.a.movi_zero_v(dst); }
                            else { self.a.ushr_v_imm(32 - cnt, dst, dst); }
                        }
                        Mnemonic::Psraw => {
                            let c = cnt.min(15);
                            self.a.sshr_v_imm(32 - c, dst, dst);
                        }
                        Mnemonic::Pslld => {
                            if cnt >= 32 { self.a.movi_zero_v(dst); }
                            else { self.a.shl_v_imm(32 + cnt, dst, dst); }
                        }
                        Mnemonic::Psrld => {
                            if cnt >= 32 { self.a.movi_zero_v(dst); }
                            else { self.a.ushr_v_imm(64 - cnt, dst, dst); }
                        }
                        Mnemonic::Psrad => {
                            let c = cnt.min(31);
                            self.a.sshr_v_imm(64 - c, dst, dst);
                        }
                        Mnemonic::Psllq => {
                            if cnt >= 64 { self.a.movi_zero_v(dst); }
                            else { self.a.shl_v_imm(64 + cnt, dst, dst); }
                        }
                        Mnemonic::Psrlq => {
                            if cnt >= 64 { self.a.movi_zero_v(dst); }
                            else { self.a.ushr_v_imm(128 - cnt, dst, dst); }
                        }
                        _ => unreachable!(),
                    }
                }
            }

            // Shuffles / Unpacks / Moves
            Mnemonic::Shufps | Mnemonic::Pshufd => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let src = self.read_xmm_fast(ins, 1, 16, VT0);
                let imm = ins.immediate8() as u32;
                let lo = if m == Mnemonic::Shufps { dst } else { src };
                self.emit_shuffle(dst, lo, src, [imm & 3, (imm >> 2) & 3, (imm >> 4) & 3, (imm >> 6) & 3]);
            }
            Mnemonic::Unpcklps => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let src = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.zip1_4s(dst, dst, src);
            }
            Mnemonic::Unpckhps => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let src = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.zip2_4s(dst, dst, src);
            }
            Mnemonic::Unpcklpd => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let src = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.zip1_2d(dst, dst, src);
            }
            Mnemonic::Unpckhpd => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let src = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.zip2_2d(dst, dst, src);
            }
            Mnemonic::Movhlps => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let src = xmm_index(ins.op1_register()).unwrap() as u32;
                self.a.ins_v_elem(dst, 0, src, 1, 8);
            }
            Mnemonic::Movlhps => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let src = xmm_index(ins.op1_register()).unwrap() as u32;
                self.a.ins_v_elem(dst, 1, src, 0, 8);
            }
            Mnemonic::Movlps | Mnemonic::Movlpd => {
                if ins.op0_kind() == OpKind::Register {
                    let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                    self.load_xmm_mem(ins, VT0, 8);
                    self.a.ins_v_elem(dst, 0, VT0, 0, 8);
                } else {
                    let src = xmm_index(ins.op1_register()).unwrap() as u32;
                    self.store_xmm_mem(ins, src, 8);
                }
            }
            Mnemonic::Movhps | Mnemonic::Movhpd => {
                if ins.op0_kind() == OpKind::Register {
                    let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                    self.load_xmm_mem(ins, VT0, 8);
                    self.a.ins_v_elem(dst, 1, VT0, 0, 8);
                } else {
                    let src = xmm_index(ins.op1_register()).unwrap() as u32;
                    self.a.ins_v_elem(VT0, 0, src, 1, 8);
                    self.store_xmm_mem(ins, VT0, 8);
                }
            }
            Mnemonic::Movsldup => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let src = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.trn1_4s(dst, src, src);
            }
            Mnemonic::Movshdup => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let src = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.trn2_4s(dst, src, src);
            }
            Mnemonic::Movddup => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let src = self.read_xmm_fast(ins, 1, 8, VT0);
                self.a.dup_2d_elem(dst, src, 0);
            }

            // Packed Integer Ops
            Mnemonic::Paddb | Mnemonic::Paddw | Mnemonic::Paddd | Mnemonic::Paddq => {
                let sz = match m { Mnemonic::Paddb => 0, Mnemonic::Paddw => 1, Mnemonic::Paddd => 2, _ => 3 };
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let rhs = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.add_v(sz, dst, dst, rhs);
            }
            Mnemonic::Psubb | Mnemonic::Psubw | Mnemonic::Psubd | Mnemonic::Psubq => {
                let sz = match m { Mnemonic::Psubb => 0, Mnemonic::Psubw => 1, Mnemonic::Psubd => 2, _ => 3 };
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let rhs = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.sub_v(sz, dst, dst, rhs);
            }
            Mnemonic::Pcmpeqb | Mnemonic::Pcmpeqw | Mnemonic::Pcmpeqd | Mnemonic::Pcmpeqq => {
                let sz = match m { Mnemonic::Pcmpeqb => 0, Mnemonic::Pcmpeqw => 1, Mnemonic::Pcmpeqd => 2, _ => 3 };
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let rhs = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.cmeq_v(sz, dst, dst, rhs);
            }
            Mnemonic::Pcmpgtb | Mnemonic::Pcmpgtw | Mnemonic::Pcmpgtd | Mnemonic::Pcmpgtq => {
                let sz = match m { Mnemonic::Pcmpgtb => 0, Mnemonic::Pcmpgtw => 1, Mnemonic::Pcmpgtd => 2, _ => 3 };
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let rhs = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.cmgt_v(sz, dst, dst, rhs);
            }
            Mnemonic::Pmulld => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let rhs = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.mul_4s(dst, dst, rhs);
            }
            Mnemonic::Pminsd => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let rhs = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.smin_4s(dst, dst, rhs);
            }
            Mnemonic::Pmaxsd => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let rhs = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.smax_4s(dst, dst, rhs);
            }
            Mnemonic::Pminud => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let rhs = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.umin_4s(dst, dst, rhs);
            }
            Mnemonic::Pmaxud => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let rhs = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.umax_4s(dst, dst, rhs);
            }
            Mnemonic::Pabsd => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let rhs = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.abs_4s(dst, rhs);
            }
            Mnemonic::Pshufb => {
                // x86 PSHUFB: if ctrl[i] & 0x80 != 0 => 0, else src[ctrl[i] & 0x0F].
                // ARM64 TBL1: if idx >= 16 => 0, else src[idx].
                // Map ctrl -> (ctrl & 0x8F) so high-bit bytes remain >= 0x80 (>= 16 -> 0!) and low bytes become 0..15!
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let rhs = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.mov_imm32(T0, 0x8F8F_8F8F);
                self.a.dup_4s_gpr(VT1, T0);
                self.a.and_v(VT1, rhs, VT1);
                self.a.tbl1_16b(dst, dst, VT1);
            }
            Mnemonic::Psrldq => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let cnt = ins.immediate8() as u32;
                if cnt == 0 {
                } else if cnt >= 16 {
                    self.a.movi_zero_v(dst);
                } else {
                    self.a.movi_zero_v(VT0);
                    self.a.ext_16b(dst, dst, VT0, cnt);
                }
            }
            Mnemonic::Pslldq => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let cnt = ins.immediate8() as u32;
                if cnt == 0 {
                } else if cnt >= 16 {
                    self.a.movi_zero_v(dst);
                } else {
                    self.a.movi_zero_v(VT0);
                    self.a.ext_16b(dst, VT0, dst, 16 - cnt);
                }
            }
            Mnemonic::Blendvps | Mnemonic::Blendvpd => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let rhs = self.read_xmm_fast(ins, 1, 16, VT0);
                // Implicit mask in XMM0 (v0)! Sign-extend MSB of each lane via SSHR #31 (4S) or #63 (2D)!
                if m == Mnemonic::Blendvps {
                    // immh=0100 (32-bit), shift=31 -> immb = 64-31 = 33 -> immh:immb = 0b0100_001 = 0x21!
                    // Wait: for SSHR 4S shift `s` in 1..=32: `immh:immb = 64 - s`. For s=31 -> `64 - 31 = 33 = 0x21`.
                    self.a.sshr_v_imm(64 - 31, VT1, 0);
                } else {
                    // For SSHR 2D shift `s` in 1..=64: `immh:immb = 128 - s`. For s=63 -> `128 - 63 = 65 = 0x41`.
                    self.a.sshr_v_imm(128 - 63, VT1, 0);
                }
                self.a.bsl_v(VT1, rhs, dst); // if mask==1 -> rhs, else dst!
                self.a.mov_v(dst, VT1);
            }
            Mnemonic::Roundps => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let src = self.read_xmm_fast(ins, 1, 16, VT0);
                match ins.immediate8() & 3 {
                    0 => self.a.frintn_4s(dst, src),
                    1 => self.a.frintm_4s(dst, src),
                    2 => self.a.frintp_4s(dst, src),
                    _ => self.a.frintz_4s(dst, src),
                }
            }
            Mnemonic::Roundss | Mnemonic::Roundsd => {
                let dbl = m == Mnemonic::Roundsd;
                let bytes = if dbl { 8 } else { 4 };
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let src = self.read_xmm_fast(ins, 1, bytes, VT0);
                match ins.immediate8() & 3 {
                    0 => self.a.frintn_sc(dbl, VT1, src),
                    1 => self.a.frintm_sc(dbl, VT1, src),
                    2 => self.a.frintp_sc(dbl, VT1, src),
                    _ => self.a.frintz_sc(dbl, VT1, src),
                }
                self.put_scalar(dst, VT1, bytes);
            }
            Mnemonic::Ptest => {
                // ZF = ((dst & rhs) == 0), CF = (((~dst) & rhs) == 0), N=V=0 (AddNormal!)
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let rhs = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.and_v(VT1, dst, rhs);
                self.a.umaxv_4s(VT1, VT1);
                self.a.umov_w(T0, VT1, 0);
                self.a.bic_v(VT2, rhs, dst);
                self.a.umaxv_4s(VT2, VT2);
                self.a.umov_w(T1, VT2, 0);
                self.a.cmp_imm(false, T0, 0);
                self.a.cset(false, T0, Cond::Eq);
                self.a.cmp_imm(false, T1, 0);
                self.a.cset(false, T1, Cond::Eq);
                self.a.lsl_imm(false, T0, T0, 30);
                self.a.add_reg_lsl(false, T0, T0, T1, 29);
                self.a.msr_nzcv(T0);
            }
            Mnemonic::Insertps => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let imm = ins.immediate8() as u32;
                let count_d = (imm >> 4) & 3;
                let zmask = imm & 0xF;
                if ins.op1_kind() == OpKind::Register {
                    let src = xmm_index(ins.op1_register()).unwrap() as u32;
                    let count_s = (imm >> 6) & 3;
                    self.a.ins_v_elem(dst, count_d, src, count_s, 4);
                } else {
                    self.load_xmm_mem(ins, VT0, 4);
                    self.a.ins_v_elem(dst, count_d, VT0, 0, 4);
                }
                if zmask == 0xF {
                    self.a.movi_zero_v(dst);
                } else if zmask != 0 {
                    for lane in 0..4u32 {
                        if (zmask & (1 << lane)) != 0 {
                            self.a.ins_w_gpr(dst, lane, XZR);
                        }
                    }
                }
            }
            Mnemonic::Pinsrw => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let idx = (ins.immediate8() & 7) as u32;
                let sw = if ins.op1_kind() == OpKind::Memory { 2 } else { 4 };
                let r = self.read_op_fast(ins, 1, sw, T0);
                self.a.ins_h_gpr(dst, idx, r);
            }
            Mnemonic::Pextrw => {
                let src = xmm_index(ins.op1_register()).unwrap() as u32;
                let idx = (ins.immediate8() & 7) as u32;
                self.a.umov_h(T0, src, idx);
                let dw = if ins.op0_kind() == OpKind::Memory { 2 } else { op_byte_size(ins, 0) };
                self.write_op_from(ins, 0, T0, dw);
            }
            Mnemonic::Cmpss | Mnemonic::Cmpsd => {
                let dbl = m == Mnemonic::Cmpsd;
                let bytes = if dbl { 8 } else { 4 };
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let rhs = self.read_xmm_fast(ins, 1, bytes, VT0);
                let pred = ins.immediate8() & 7;
                macro_rules! fcmp_eq { ($d:expr, $a:expr, $b:expr) => { if dbl { self.a.fcmeq_2d($d, $a, $b); } else { self.a.fcmeq_4s($d, $a, $b); } }; }
                macro_rules! fcmp_gt { ($d:expr, $a:expr, $b:expr) => { if dbl { self.a.fcmgt_2d($d, $a, $b); } else { self.a.fcmgt_4s($d, $a, $b); } }; }
                macro_rules! fcmp_ge { ($d:expr, $a:expr, $b:expr) => { if dbl { self.a.fcmge_2d($d, $a, $b); } else { self.a.fcmge_4s($d, $a, $b); } }; }
                match pred {
                    0 => fcmp_eq!(VT1, dst, rhs),
                    1 => fcmp_gt!(VT1, rhs, dst),
                    2 => fcmp_ge!(VT1, rhs, dst),
                    3 => {
                        fcmp_eq!(VT1, dst, dst);
                        fcmp_eq!(VT2, rhs, rhs);
                        self.a.and_v(VT1, VT1, VT2);
                        self.a.not_v(VT1, VT1);
                    }
                    4 => {
                        fcmp_eq!(VT1, dst, rhs);
                        self.a.not_v(VT1, VT1);
                    }
                    5 => {
                        fcmp_gt!(VT1, rhs, dst);
                        self.a.not_v(VT1, VT1);
                    }
                    6 => {
                        fcmp_ge!(VT1, rhs, dst);
                        self.a.not_v(VT1, VT1);
                    }
                    7 => {
                        fcmp_eq!(VT1, dst, dst);
                        fcmp_eq!(VT2, rhs, rhs);
                        self.a.and_v(VT1, VT1, VT2);
                    }
                    _ => unreachable!(),
                }
                self.put_scalar(dst, VT1, bytes);
            }
            Mnemonic::Blendps | Mnemonic::Blendpd | Mnemonic::Pblendw => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let rhs = self.read_xmm_fast(ins, 1, 16, VT0);
                if dst != rhs {
                    let imm = ins.immediate8() as u32;
                    let (lanes, lb) = match m {
                        Mnemonic::Blendps => (4u32, 4u32),
                        Mnemonic::Blendpd => (2u32, 8u32),
                        _ => (8u32, 2u32),
                    };
                    for lane in 0..lanes {
                        if (imm & (1 << lane)) != 0 {
                            self.a.ins_v_elem(dst, lane, rhs, lane, lb);
                        }
                    }
                }
            }
            Mnemonic::Pmovzxbw | Mnemonic::Pmovsxbw => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let src = self.read_xmm_fast(ins, 1, 8, VT0);
                if m == Mnemonic::Pmovzxbw { self.a.uxtl_8h(dst, src); }
                else { self.a.sxtl_8h(dst, src); }
            }
            Mnemonic::Pmovzxbd | Mnemonic::Pmovsxbd => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let src = self.read_xmm_fast(ins, 1, 4, VT0);
                if m == Mnemonic::Pmovzxbd {
                    self.a.uxtl_8h(VT1, src);
                    self.a.uxtl_4s(dst, VT1);
                } else {
                    self.a.sxtl_8h(VT1, src);
                    self.a.sxtl_4s(dst, VT1);
                }
            }
            Mnemonic::Pmovzxbq | Mnemonic::Pmovsxbq => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let src = if ins.op1_kind() == OpKind::Register {
                    xmm_index(ins.op1_register()).unwrap() as u32
                } else {
                    self.load_mem(ins, T0, 2);
                    self.a.fmov_to_v(false, VT0, T0);
                    VT0
                };
                if m == Mnemonic::Pmovzxbq {
                    self.a.uxtl_8h(VT1, src);
                    self.a.uxtl_4s(VT1, VT1);
                    self.a.uxtl_2d(dst, VT1);
                } else {
                    self.a.sxtl_8h(VT1, src);
                    self.a.sxtl_4s(VT1, VT1);
                    self.a.sxtl_2d(dst, VT1);
                }
            }
            Mnemonic::Pmovzxwd | Mnemonic::Pmovsxwd => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let src = self.read_xmm_fast(ins, 1, 8, VT0);
                if m == Mnemonic::Pmovzxwd { self.a.uxtl_4s(dst, src); }
                else { self.a.sxtl_4s(dst, src); }
            }
            Mnemonic::Pmovzxwq | Mnemonic::Pmovsxwq => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let src = self.read_xmm_fast(ins, 1, 4, VT0);
                if m == Mnemonic::Pmovzxwq {
                    self.a.uxtl_4s(VT1, src);
                    self.a.uxtl_2d(dst, VT1);
                } else {
                    self.a.sxtl_4s(VT1, src);
                    self.a.sxtl_2d(dst, VT1);
                }
            }
            Mnemonic::Pmovzxdq | Mnemonic::Pmovsxdq => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let src = self.read_xmm_fast(ins, 1, 8, VT0);
                if m == Mnemonic::Pmovzxdq { self.a.uxtl_2d(dst, src); }
                else { self.a.sxtl_2d(dst, src); }
            }
            Mnemonic::Pmuludq => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let rhs = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.uzp1_4s(VT1, dst, dst);
                self.a.uzp1_4s(VT2, rhs, rhs);
                self.a.umull_2d(dst, VT1, VT2);
            }
            Mnemonic::Haddps => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let rhs = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.faddp_4s(dst, dst, rhs);
            }
            Mnemonic::Haddpd => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let rhs = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.faddp_2d(dst, dst, rhs);
            }
            Mnemonic::Hsubps => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let rhs = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.uzp1_4s(VT1, dst, rhs);
                self.a.uzp2_4s(VT2, dst, rhs);
                self.a.fsub_v(false, dst, VT1, VT2);
            }
            Mnemonic::Packusdw => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let rhs = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.sqxtun_4h(VT1, dst);
                self.a.sqxtun2_8h(VT1, rhs);
                self.a.mov_v(dst, VT1);
            }
            Mnemonic::Packssdw => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let rhs = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.sqxtn_4h(VT1, dst);
                self.a.sqxtn2_8h(VT1, rhs);
                self.a.mov_v(dst, VT1);
            }
            Mnemonic::Pshuflw => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let src = self.read_xmm_fast(ins, 1, 16, VT0);
                let imm = ins.immediate8() as u32;
                self.a.mov_v(VT1, src);
                for lane in 0..4 {
                    let from = (imm >> (2 * lane)) & 3;
                    if from != lane {
                        self.a.ins_v_elem(VT1, lane, src, from, 2);
                    }
                }
                self.a.mov_v(dst, VT1);
            }
            Mnemonic::Pextrb => {
                let src = xmm_index(ins.op1_register()).unwrap() as u32;
                let idx = (ins.immediate8() & 15) as u32;
                self.a.umov_b(T0, src, idx);
                let dw = if ins.op0_kind() == OpKind::Memory { 1 } else { op_byte_size(ins, 0) };
                self.write_op_from(ins, 0, T0, dw);
            }

            Mnemonic::Rcpss | Mnemonic::Rsqrtss => {
                // As Rcpps: the exact value, where x86 has 12 bits.
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let src = self.read_xmm_fast(ins, 1, 4, VT0);
                let to = self.scalar_target(dst, VT1, 4);
                self.a.fmov_one_s(VT2);
                let by = if m == Mnemonic::Rsqrtss { self.a.fsqrt_sc(false, VT0, src); VT0 } else { src };
                self.a.fdiv_sc(false, to, VT2, by);
                self.put_scalar(dst, to, 4);
            }
            Mnemonic::Dpps => {
                // (p0 + p1) + (p2 + p3), where the products that the constant leaves out are +0.
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let rhs = self.read_xmm_fast(ins, 1, 16, VT0);
                let imm = ins.immediate8() as u32;
                self.a.fmul_v(false, VT1, dst, rhs);
                if imm != 0xFF && imm != 0xF1 { self.a.movi_4s(VT2, 0); }
                for lane in (0..4).filter(|l| imm >> (4 + l) & 1 == 0) { self.a.ins_v_elem(VT1, lane, VT2, 0, 4); }
                self.a.faddp_4s(VT1, VT1, VT1);
                match imm & 15 {
                    1 => self.a.faddp_s(dst, VT1), // clears the others
                    15 => { self.a.faddp_s(VT1, VT1); self.a.dup_4s_elem(dst, VT1, 0); }
                    to => {
                        self.a.faddp_s(VT1, VT1);
                        self.a.dup_4s_elem(dst, VT1, 0);
                        for lane in (0..4).filter(|l| to >> l & 1 == 0) { self.a.ins_v_elem(dst, lane, VT2, 0, 4); }
                    }
                }
            }
            Mnemonic::Pminsb | Mnemonic::Pminsw | Mnemonic::Pminub | Mnemonic::Pminuw
            | Mnemonic::Pmaxsb | Mnemonic::Pmaxsw | Mnemonic::Pmaxub | Mnemonic::Pmaxuw
            | Mnemonic::Paddsb | Mnemonic::Paddsw | Mnemonic::Paddusb | Mnemonic::Paddusw
            | Mnemonic::Psubsb | Mnemonic::Psubsw | Mnemonic::Psubusb | Mnemonic::Psubusw
            | Mnemonic::Pmullw | Mnemonic::Phaddw | Mnemonic::Phaddd => {
                let d = xmm_index(ins.op0_register()).unwrap() as u32;
                let s = self.read_xmm_fast(ins, 1, 16, VT0);
                match m {
                    Mnemonic::Pminsb => self.a.smin_v(0, d, d, s),
                    Mnemonic::Pminsw => self.a.smin_v(1, d, d, s),
                    Mnemonic::Pminub => self.a.umin_v(0, d, d, s),
                    Mnemonic::Pminuw => self.a.umin_v(1, d, d, s),
                    Mnemonic::Pmaxsb => self.a.smax_v(0, d, d, s),
                    Mnemonic::Pmaxsw => self.a.smax_v(1, d, d, s),
                    Mnemonic::Pmaxub => self.a.umax_v(0, d, d, s),
                    Mnemonic::Pmaxuw => self.a.umax_v(1, d, d, s),
                    Mnemonic::Paddsb => self.a.sqadd_v(0, d, d, s),
                    Mnemonic::Paddsw => self.a.sqadd_v(1, d, d, s),
                    Mnemonic::Paddusb => self.a.uqadd_v(0, d, d, s),
                    Mnemonic::Paddusw => self.a.uqadd_v(1, d, d, s),
                    Mnemonic::Psubsb => self.a.sqsub_v(0, d, d, s),
                    Mnemonic::Psubsw => self.a.sqsub_v(1, d, d, s),
                    Mnemonic::Psubusb => self.a.uqsub_v(0, d, d, s),
                    Mnemonic::Psubusw => self.a.uqsub_v(1, d, d, s),
                    Mnemonic::Pmullw => self.a.mul_v(1, d, d, s),
                    Mnemonic::Phaddw => self.a.addp_v(1, d, d, s),
                    _ => self.a.addp_v(2, d, d, s),
                }
            }
            Mnemonic::Phsubw | Mnemonic::Phsubd => {
                let d = xmm_index(ins.op0_register()).unwrap() as u32;
                let s = self.read_xmm_fast(ins, 1, 16, VT0);
                if m == Mnemonic::Phsubw {
                    self.a.uzp1_8h(VT1, d, s);
                    self.a.uzp2_8h(VT2, d, s);
                    self.a.sub_v(1, d, VT1, VT2);
                } else {
                    self.a.uzp1_4s(VT1, d, s);
                    self.a.uzp2_4s(VT2, d, s);
                    self.a.sub_v(2, d, VT1, VT2);
                }
            }
            Mnemonic::Pabsb | Mnemonic::Pabsw => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let src = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.abs_v((m == Mnemonic::Pabsw) as u32, dst, src);
            }
            Mnemonic::Pmulhw | Mnemonic::Pmulhuw | Mnemonic::Pmaddwd => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let rhs = self.read_xmm_fast(ins, 1, 16, VT0);
                let unsigned = m == Mnemonic::Pmulhuw;
                self.a.mull_4s(unsigned, false, VT1, dst, rhs);
                self.a.mull_4s(unsigned, true, VT2, dst, rhs);
                if m == Mnemonic::Pmaddwd { self.a.addp_v(2, dst, VT1, VT2); } else { self.a.uzp2_8h(dst, VT1, VT2); }
            }
            Mnemonic::Packsswb | Mnemonic::Packuswb => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let rhs = self.read_xmm_fast(ins, 1, 16, VT0);
                if m == Mnemonic::Packsswb {
                    self.a.sqxtn_v(0, false, VT1, dst);
                    self.a.sqxtn_v(0, true, VT1, rhs);
                } else {
                    self.a.sqxtun_v(0, false, VT1, dst);
                    self.a.sqxtun_v(0, true, VT1, rhs);
                }
                self.a.mov_v(dst, VT1);
            }
            Mnemonic::Pblendvb => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let rhs = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.sshr_v_imm(16 - 7, VT1, 0); // the top bit of each byte of XMM0
                self.a.bsl_v(VT1, rhs, dst);
                self.a.mov_v(dst, VT1);
            }
            Mnemonic::Palignr => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let rhs = self.read_xmm_fast(ins, 1, 16, VT0);
                match ins.immediate8() as u32 {
                    0 => self.a.mov_v(dst, rhs),
                    by @ 1..16 => self.a.ext_16b(dst, rhs, dst, by),
                    16 => {}
                    by @ 17..32 => { self.a.movi_4s(VT1, 0); self.a.ext_16b(dst, dst, VT1, by - 16); }
                    _ => self.a.movi_4s(dst, 0),
                }
            }
            Mnemonic::Pmovmskb => {
                // The top bits, moved together in pairs, fours and eights.
                let (didx, _, _) = gpr_info(ins.op0_register()).unwrap();
                let src = xmm_index(ins.op1_register()).unwrap() as u32;
                self.a.ushr_v_imm(16 - 7, VT0, src);
                self.a.usra_v_imm(32 - 7, VT0, VT0);
                self.a.usra_v_imm(64 - 14, VT0, VT0);
                self.a.usra_v_imm(128 - 28, VT0, VT0);
                self.a.umov_b(T0, VT0, 0);
                self.a.umov_b(T1, VT0, 8);
                self.a.add_reg_lsl(false, didx as u32, T0, T1, 8);
            }
            Mnemonic::Pshufhw => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let src = self.read_xmm_fast(ins, 1, 16, VT0);
                let imm = ins.immediate8() as u32;
                self.a.mov_v(VT1, src);
                for lane in 0..4 {
                    let from = (imm >> (2 * lane)) & 3;
                    if from != lane { self.a.ins_v_elem(VT1, 4 + lane, src, 4 + from, 2); }
                }
                self.a.mov_v(dst, VT1);
            }
            Mnemonic::Psadbw => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let rhs = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.uabd_16b(VT1, dst, rhs);
                self.a.uaddlp_v(0, VT1, VT1);
                self.a.uaddlp_v(1, VT1, VT1);
                self.a.uaddlp_v(2, dst, VT1);
            }
            Mnemonic::Pinsrb => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let w = if ins.op1_kind() == OpKind::Memory { 1 } else { 4 };
                let r = self.read_op_fast(ins, 1, w, T0);
                self.a.ins_b_gpr(dst, ins.immediate8() as u32 & 15, r);
            }
            Mnemonic::Phminposuw => {
                // Each value above its position in 32 bits; the smallest of those is the first smallest value.
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let src = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.mov_imm64(T0, 0x0003_0002_0001_0000);
                self.a.mov_imm64(T1, 0x0007_0006_0005_0004);
                self.a.fmov_to_v(true, VT1, T0);
                self.a.ins_x_gpr(VT1, 1, T1);
                self.a.zip1_8h(VT2, VT1, src);
                self.a.zip2_8h(VT1, VT1, src);
                self.a.umin_4s(VT1, VT1, VT2);
                self.a.uminv_4s(VT1, VT1); // clears the rest
                self.a.rev32_8h(dst, VT1);
            }
            Mnemonic::Cvtdq2pd => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let src = self.read_xmm_fast(ins, 1, 8, VT0);
                self.a.sxtl_2d(VT1, src);
                self.a.scvtf_2d(dst, VT1);
            }
            Mnemonic::Cvttpd2dq => {
                // Narrowing gives the smallest i32 to all below. x86 gives it to those above too, and to NaN.
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let src = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.mov_imm64(T0, 0x41E0_0000_0000_0000); // 2^31
                self.a.dup_2d_gpr(VT1, T0);
                self.a.fcmgt_2d(VT1, VT1, src);
                self.a.xtn_2s(VT1, VT1);
                self.a.fcvtzs_2d(VT2, src);
                self.a.sqxtn_v(2, false, VT2, VT2);
                self.a.movi_4s_top(VT3, 0x80);
                self.a.bsl_v(VT1, VT2, VT3);
                self.a.fmov_sc(true, dst, VT1); // clears the upper half
            }
            Mnemonic::Roundpd => {
                let dst = xmm_index(ins.op0_register()).unwrap() as u32;
                let src = self.read_xmm_fast(ins, 1, 16, VT0);
                self.a.frint_2d(ins.immediate8() as u32 & 3, dst, src);
            }
            // As in `lower.rs`: the value is kept, but rounding doesn't follow it.
            Mnemonic::Ldmxcsr => {
                self.load_mem(ins, T0, 4);
                self.a.str_uimm(T0, CPU_REG, OFF_MXCSR, 4);
            }
            Mnemonic::Stmxcsr => {
                self.a.ldr_uimm(T0, CPU_REG, OFF_MXCSR, 4);
                self.store_mem(ins, T0, 4);
            }
            _ => unreachable!("unhandled SSE mnemonic {:?}", m),
        }
    }

    // ------------------------------------------------------------------
    // Main Instruction Lowering
    // ------------------------------------------------------------------

    fn lower_insn(&mut self, ins: &Instruction, cur_mode: FlagMode) -> bool {
        let live = self.live_flags.get(&ins.ip()).copied().unwrap_or(0);
        self.lanes_after = self.lanes.get(&ins.ip()).copied().unwrap_or(lanes::After { read: lanes::ALL, zero: 0 });
        self.lower_insn_with_live(ins, cur_mode, live)
    }

    fn lower_insn_with_live(&mut self, ins: &Instruction, cur_mode: FlagMode, live: u32) -> bool {
        let m = ins.mnemonic();

        // String / REP instructions -> shared `rt.rep_tramp`!
        let is_str_movsd = is_string_movsd(ins);
        if ins.has_rep_prefix()
            || ins.has_repe_prefix()
            || ins.has_repne_prefix()
            || is_str_movsd
            || matches!(
                m,
                Mnemonic::Movsb | Mnemonic::Movsw | Mnemonic::Movsq
                | Mnemonic::Stosb | Mnemonic::Stosw | Mnemonic::Stosd | Mnemonic::Stosq
            )
        {
            let (op, sz) = match m {
                Mnemonic::Movsb => (0u32, 1u32),
                Mnemonic::Movsw => (0, 2),
                Mnemonic::Movsd => (0, 4),
                Mnemonic::Movsq => (0, 8),
                Mnemonic::Stosb => (1, 1),
                Mnemonic::Stosw => (1, 2),
                Mnemonic::Stosd => (1, 4),
                Mnemonic::Stosq => (1, 8),
                _ => unreachable!(),
            };
            let rep = if ins.has_rep_prefix() || ins.has_repe_prefix() {
                1u32
            } else if ins.has_repne_prefix() {
                2u32
            } else {
                0u32
            };
            let op_flags = op | (rep << 4) | 0x100; // identity_mem = 1
            self.a.movz(false, T0, op_flags as u16, 0);
            self.a.movz(false, T1, sz as u16, 0);
            self.a.ldr_uimm(T5, RT_REG, OFF_REP_TRAMP, 8);
            if live != 0 { self.a.mrs_nzcv(T2); } // neither the helper nor what it calls changes T2
            self.a.blr(T5);
            if live != 0 { self.a.msr_nzcv(T2); }
            return false;
        }

        // LOCK atomics
        if ins.has_lock_prefix() {
            match m {
                Mnemonic::Cmpxchg => {
                    let w = op_byte_size(ins, 0);
                    let sf = w == 8;
                    self.compute_ea(ins, T0); // addr
                    self.read_op_to(ins, 1, w, T2); // desired
                    // Expected in RAX (masked to width)
                    if w == 8 { self.a.mov_reg(true, T1, RAX_REG); }
                    else if w == 4 { self.a.mov_reg(false, T1, RAX_REG); }
                    else { self.a.ubfx(false, T1, RAX_REG, 0, w * 8); }
                    self.a.casal(T1, T2, T0, w);
                    // Now T1 = old value from memory. Compare RAX vs old -> sets SubInverted flags!
                    if w >= 4 {
                        self.a.subs_reg(sf, XZR, RAX_REG, T1);
                    } else {
                        let sh = 32 - w * 8;
                        self.a.lsl_imm(false, T2, RAX_REG, sh);
                        self.a.lsl_imm(false, T3, T1, sh);
                        self.a.subs_reg(false, XZR, T2, T3);
                    }
                    let ok_lbl = self.a.new_label();
                    self.a.b_cond(Cond::Eq, ok_lbl);
                    match w {
                        8 => self.a.mov_reg(true, RAX_REG, T1),
                        4 => self.a.mov_reg(false, RAX_REG, T1),
                        2 => self.a.bfi(true, RAX_REG, T1, 0, 16),
                        1 => self.a.bfi(true, RAX_REG, T1, 0, 8),
                        _ => unreachable!(),
                    }
                    self.a.bind(ok_lbl);
                    return false;
                }
                Mnemonic::Cmpxchg16b => {
                    self.compute_ea(ins, T0);
                    self.a.ldr_uimm(T5, RT_REG, OFF_CMPXCHG16B_TRAMP, 8);
                    self.a.blr(T5);
                    return false;
                }
                Mnemonic::Bts | Mnemonic::Btr | Mnemonic::Btc => {
                    let w = op_byte_size(ins, 0);
                    let sf = w == 8;
                    let mask_log2 = (w * 8).trailing_zeros();
                    self.compute_ea(ins, T0);
                    self.read_op_to(ins, 1, w, T1);
                    if ins.op1_kind() == OpKind::Register {
                        if w == 4 { self.a.sbfx(true, T1, T1, 0, 32); }
                        else if w == 2 { self.a.sbfx(true, T1, T1, 0, 16); }
                        self.a.asr_imm(true, T2, T1, mask_log2);
                        self.a.add_reg_lsl(true, T0, T0, T2, w.trailing_zeros());
                    }
                    self.a.ubfx(sf, T1, T1, 0, mask_log2);
                    self.a.movz(sf, T2, 1, 0);
                    self.a.lslv(sf, T2, T2, T1); // T2 = 1 << bit_in_word
                    let opc = match m {
                        Mnemonic::Bts => 3u32, // LDSETAL
                        Mnemonic::Btr => 1u32, // LDCLRAL
                        _ => 2u32,             // LDEORAL
                    };
                    self.a.lse_rmw_al(opc, T2, T3, T0, w); // T3 = old value
                    if live != 0 {
                        self.a.lsrv(sf, T3, T3, T1);
                        self.a.ubfx(false, T3, T3, 0, 1);
                        self.a.lsl_imm(false, T3, T3, 29);
                        self.a.msr_nzcv(T3);
                    }
                    return false;
                }
                _ => {
                    self.emit_lock_rmw(ins, m, live);
                    return false;
                }
            }
        }

        match m {
            Mnemonic::Nop
            | Mnemonic::Fnop
            | Mnemonic::Endbr64
            | Mnemonic::Prefetcht0
            | Mnemonic::Prefetcht1
            | Mnemonic::Prefetcht2
            | Mnemonic::Prefetchnta
            | Mnemonic::Prefetchw
            | Mnemonic::Cld
            | Mnemonic::Int3 => {}

            Mnemonic::Pause => {
                self.a.yield_hint();
            }

            Mnemonic::Lfence | Mnemonic::Sfence | Mnemonic::Mfence => {
                self.a.dmb_ish();
            }

            Mnemonic::Ud2 => {
                self.a.mov_imm64(RA_REG, ins.ip());
                self.a.movz(false, RC_REG, SE_TRAP as u16, 0);
                if self.has_calls {
                    self.a.ldp64_post(FP, LR, SP, 16);
                }
                self.a.ret();
                return true;
            }

            Mnemonic::Rdtsc => {
                // MRS x0, CNTVCT_EL0 -> EDX:EAX
                self.a.emit(0xD53B_E040 | RAX_REG);
                self.a.lsr_imm(true, RDX_REG, RAX_REG, 32);
                self.a.mov_reg(false, RAX_REG, RAX_REG);
            }

            Mnemonic::Mov => {
                let w = op_byte_size(ins, 0);
                // Direct 32/64-bit reg <- reg or reg <- mem or mem <- reg fast paths!
                if ins.op0_kind() == OpKind::Register && w >= 4 {
                    let (didx, _, _) = gpr_info(ins.op0_register()).unwrap();
                    let dst = didx as u32;
                    match ins.op1_kind() {
                        OpKind::Register => {
                            let (sidx, _, _) = gpr_info(ins.op1_register()).unwrap();
                            self.a.mov_reg(w == 8, dst, sidx as u32);
                        }
                        OpKind::Memory => self.load_mem(ins, dst, w),
                        _ => self.read_op_to(ins, 1, w, dst),
                    }
                } else if ins.op0_kind() == OpKind::Memory && ins.op1_kind() == OpKind::Register {
                    let (sidx, _, hi) = gpr_info(ins.op1_register()).unwrap();
                    if hi {
                        self.a.ubfx(false, T0, sidx as u32, 8, 8);
                        self.store_mem(ins, T0, 1);
                    } else {
                        self.store_mem(ins, sidx as u32, w);
                    }
                } else if ins.op0_kind() == OpKind::Memory && self.op_imm_u64(ins, 1) == Some(0) {
                    self.store_mem(ins, XZR, w);
                } else {
                    self.read_op_to(ins, 1, w, T0);
                    self.write_op_from(ins, 0, T0, w);
                }
            }

            Mnemonic::Movzx => {
                let sw = op_byte_size(ins, 1);
                let dw = op_byte_size(ins, 0);
                if dw >= 4 && ins.op0_kind() == OpKind::Register {
                    let (didx, _, _) = gpr_info(ins.op0_register()).unwrap();
                    self.read_op_to(ins, 1, sw, didx as u32);
                } else {
                    self.read_op_to(ins, 1, sw, T0);
                    self.write_op_from(ins, 0, T0, dw);
                }
            }

            Mnemonic::Movsx | Mnemonic::Movsxd => {
                let sw = op_byte_size(ins, 1);
                let dw = op_byte_size(ins, 0);
                if ins.op1_kind() == OpKind::Memory && dw >= 4 && ins.op0_kind() == OpKind::Register {
                    let (didx, _, _) = gpr_info(ins.op0_register()).unwrap();
                    self.load_mem_sx(ins, didx as u32, sw);
                    if dw == 4 {
                        self.a.mov_reg(false, didx as u32, didx as u32);
                    }
                } else if ins.op1_kind() == OpKind::Register && dw >= 4 {
                    let (didx, _, _) = gpr_info(ins.op0_register()).unwrap();
                    let (sidx, _, high) = gpr_info(ins.op1_register()).unwrap();
                    self.a.sbfx(dw == 8, didx as u32, sidx as u32, if high { 8 } else { 0 }, sw * 8);
                } else {
                    self.read_op_to(ins, 1, sw, T0);
                    self.a.sbfx(true, T0, T0, 0, sw * 8);
                    self.write_op_from(ins, 0, T0, dw);
                }
            }

            Mnemonic::Lea => {
                let dw = op_byte_size(ins, 0);
                if dw >= 4 {
                    let (didx, _, _) = gpr_info(ins.op0_register()).unwrap();
                    self.compute_ea_sized(ins, didx as u32, dw == 8);
                } else {
                    self.compute_ea(ins, T0);
                    self.write_op_from(ins, 0, T0, dw);
                }
            }

            Mnemonic::Xchg => {
                if ins.op0_kind() == OpKind::Memory || ins.op1_kind() == OpKind::Memory {
                    self.emit_lock_rmw(ins, m, 0);
                } else {
                    let w = op_byte_size(ins, 0);
                    self.read_op_to(ins, 0, w, T0);
                    self.read_op_to(ins, 1, w, T1);
                    self.write_op_from(ins, 0, T1, w);
                    self.write_op_from(ins, 1, T0, w);
                }
            }

            Mnemonic::Bswap => {
                let w = op_byte_size(ins, 0);
                let (didx, _, _) = gpr_info(ins.op0_register()).unwrap();
                self.a.rev(w == 8, didx as u32, didx as u32);
            }

            Mnemonic::Cbw => {
                self.a.sbfx(false, T0, RAX_REG, 0, 8);
                self.a.bfi(true, RAX_REG, T0, 0, 16);
            }
            Mnemonic::Cwde => self.a.sbfx(false, RAX_REG, RAX_REG, 0, 16),
            Mnemonic::Cdqe => self.a.sbfx(true, RAX_REG, RAX_REG, 0, 32),
            Mnemonic::Cdq => self.a.asr_imm(false, RDX_REG, RAX_REG, 31),
            Mnemonic::Cqo => self.a.asr_imm(true, RDX_REG, RAX_REG, 63),

            Mnemonic::Push => {
                // Fast 1-insn `STR Xt, [x4, #-8]!` for register PUSH!
                if ins.op0_kind() == OpKind::Register {
                    let (sidx, _, _) = gpr_info(ins.op0_register()).unwrap();
                    if sidx as u32 == RSP_REG {
                        self.a.mov_reg(true, T0, RSP_REG);
                        self.a.str64_pre(T0, RSP_REG, -8);
                    } else {
                        self.a.str64_pre(sidx as u32, RSP_REG, -8);
                    }
                } else {
                    self.read_op_to(ins, 0, 8, T0);
                    self.a.str64_pre(T0, RSP_REG, -8);
                }
            }

            Mnemonic::Pop => {
                if ins.op0_kind() == OpKind::Register {
                    let (didx, _, _) = gpr_info(ins.op0_register()).unwrap();
                    if didx as u32 == RSP_REG {
                        self.a.ldr_uimm(RSP_REG, RSP_REG, 0, 8);
                    } else {
                        self.a.ldr64_post(didx as u32, RSP_REG, 8);
                    }
                } else {
                    self.a.ldr64_post(T0, RSP_REG, 8);
                    self.store_mem(ins, T0, 8);
                }
            }

            Mnemonic::Leave => {
                self.a.mov_reg(true, RSP_REG, RBP_REG);
                self.a.ldr64_post(RBP_REG, RSP_REG, 8);
            }

            Mnemonic::Add => self.emit_add_sub_cmp(ins, false, true, live),
            Mnemonic::Sub => self.emit_add_sub_cmp(ins, true, true, live),
            Mnemonic::Cmp => self.emit_add_sub_cmp(ins, true, false, live),
            Mnemonic::Adc => self.emit_adc_sbb(ins, false, cur_mode, live),
            Mnemonic::Sbb => self.emit_adc_sbb(ins, true, cur_mode, live),
            Mnemonic::Inc => self.emit_inc_dec(ins, false, cur_mode, live),
            Mnemonic::Dec => self.emit_inc_dec(ins, true, cur_mode, live),

            Mnemonic::Neg => {
                let w = op_byte_size(ins, 0);
                let set_flags = live != 0;
                self.read_op_to(ins, 0, w, T0);
                if w >= 4 {
                    if set_flags { self.a.negs(w == 8, T1, T0); }
                    else { self.a.neg(w == 8, T1, T0); }
                } else if set_flags {
                    let sh = 32 - w * 8;
                    self.a.lsl_imm(false, T1, T0, sh);
                    self.a.negs(false, T1, T1);
                    self.a.lsr_imm(false, T1, T1, sh);
                } else {
                    self.a.neg(false, T1, T0);
                }
                self.write_op_from(ins, 0, T1, w);
            }

            Mnemonic::Not => {
                let w = op_byte_size(ins, 0);
                if w >= 4 && ins.op0_kind() == OpKind::Register {
                    let (d, _, _) = gpr_info(ins.op0_register()).unwrap();
                    self.a.mvn_reg(w == 8, d as u32, d as u32);
                    return false;
                }
                self.read_op_to(ins, 0, w, T0);
                self.a.mvn_reg(w == 8, T1, T0);
                self.write_op_from(ins, 0, T1, w);
            }

            Mnemonic::And | Mnemonic::Or | Mnemonic::Xor | Mnemonic::Test => {
                self.emit_logic(ins, m, live);
            }

            Mnemonic::Shl | Mnemonic::Sal | Mnemonic::Shr | Mnemonic::Sar | Mnemonic::Rol | Mnemonic::Ror => {
                self.emit_shift_rotate(ins, m, live);
            }

            Mnemonic::Shld | Mnemonic::Shrd => {
                // Double-precision shift (live == 0 guaranteed by step_flag_mode!):
                // Immediate 32/64-bit compiles to a SINGLE ARM64 `EXTR` instruction!
                let w = op_byte_size(ins, 0);
                let sf = w == 8;
                let bits = w * 8;
                let is_left = m == Mnemonic::Shld;
                let mask = if w == 8 { 63u32 } else { 31u32 };

                if ins.op2_kind() == OpKind::Immediate8 {
                    let cnt = (ins.immediate8() as u32) & mask;
                    if cnt == 0 {
                        if w == 4 && ins.op0_kind() == OpKind::Register {
                            let (didx, _, _) = gpr_info(ins.op0_register()).unwrap();
                            self.a.mov_reg(false, didx as u32, didx as u32);
                        }
                    } else if w >= 4 {
                        self.read_op_to(ins, 0, w, T0);
                        self.read_op_to(ins, 1, w, T1);
                        if is_left {
                            self.a.extr(sf, T2, T0, T1, bits - cnt);
                        } else {
                            self.a.extr(sf, T2, T1, T0, cnt);
                        }
                        self.write_op_from(ins, 0, T2, w);
                    } else {
                        // 16-bit SHLD/SHRD with immediate
                        let c = cnt % 16;
                        if c != 0 {
                            self.read_op_to(ins, 0, 2, T0);
                            self.read_op_to(ins, 1, 2, T1);
                            if is_left {
                                self.a.lsl_imm(false, T2, T0, c);
                                self.a.lsr_imm(false, T3, T1, 16 - c);
                            } else {
                                self.a.lsr_imm(false, T2, T0, c);
                                self.a.lsl_imm(false, T3, T1, 16 - c);
                            }
                            self.a.orr_reg(false, T2, T2, T3);
                            self.write_op_from(ins, 0, T2, 2);
                        }
                    }
                } else {
                    // Variable count in CL
                    self.read_op_to(ins, 0, w, T0);
                    self.read_op_to(ins, 1, w, T1);
                    if w == 8 {
                        self.a.ubfx(true, T2, RCX_REG, 0, 6);
                    } else {
                        self.a.ubfx(false, T2, RCX_REG, 0, 5);
                    }
                    let done = self.a.new_label();
                    if w == 4 {
                        self.a.mov_reg(false, T0, T0);
                    }
                    self.a.cbz(sf, T2, done);
                    if w >= 4 {
                        self.a.movz(sf, T3, bits as u16, 0);
                        self.a.sub_reg(sf, T3, T3, T2); // bits - cnt
                        if is_left {
                            self.a.lslv(sf, T4, T0, T2);
                            self.a.lsrv(sf, T5, T1, T3);
                        } else {
                            self.a.lsrv(sf, T4, T0, T2);
                            self.a.lslv(sf, T5, T1, T3);
                        }
                        self.a.orr_reg(sf, T0, T4, T5);
                    } else {
                        // 16-bit variable count (cnt &= 15)
                        self.a.ubfx(false, T2, T2, 0, 4);
                        self.a.cbz(false, T2, done);
                        self.a.movz(false, T3, 16, 0);
                        self.a.sub_reg(false, T3, T3, T2);
                        if is_left {
                            self.a.lslv(false, T4, T0, T2);
                            self.a.lsrv(false, T5, T1, T3);
                        } else {
                            self.a.lsrv(false, T4, T0, T2);
                            self.a.lslv(false, T5, T1, T3);
                        }
                        self.a.orr_reg(false, T0, T4, T5);
                    }
                    self.a.bind(done);
                    self.write_op_from(ins, 0, T0, w);
                }
            }

            Mnemonic::Bt | Mnemonic::Bts | Mnemonic::Btr | Mnemonic::Btc => {
                let w = op_byte_size(ins, 0);
                let sf = w == 8;
                let bits = w * 8;
                let mask_log2 = bits.trailing_zeros();
                self.read_op_to(ins, 1, w, T1);
                if ins.op0_kind() == OpKind::Memory && ins.op1_kind() == OpKind::Register {
                    // Memory bit-test with register index can offset byte address by signed (bit >> log2(bits)) * w!
                    self.compute_ea(ins, T0);
                    if w == 4 { self.a.sbfx(true, T1, T1, 0, 32); }
                    else if w == 2 { self.a.sbfx(true, T1, T1, 0, 16); }
                    self.a.asr_imm(true, T2, T1, mask_log2);
                    self.a.add_reg_lsl(true, T0, T0, T2, w.trailing_zeros());
                    self.a.ubfx(sf, T1, T1, 0, mask_log2);
                    self.a.ldr_uimm(T2, T0, 0, w);
                    self.a.lsrv(sf, T3, T2, T1);
                    self.a.ubfx(false, T3, T3, 0, 1);
                    if m != Mnemonic::Bt {
                        self.a.movz(sf, T4, 1, 0);
                        self.a.lslv(sf, T4, T4, T1);
                        match m {
                            Mnemonic::Bts => self.a.orr_reg(sf, T2, T2, T4),
                            Mnemonic::Btr => self.a.bic_reg(sf, T2, T2, T4),
                            Mnemonic::Btc => self.a.eor_reg(sf, T2, T2, T4),
                            _ => unreachable!(),
                        }
                        self.a.str_uimm(T2, T0, 0, w);
                    }
                } else {
                    self.read_op_to(ins, 0, w, T0);
                    self.a.ubfx(sf, T1, T1, 0, mask_log2);
                    self.a.lsrv(sf, T3, T0, T1);
                    self.a.ubfx(false, T3, T3, 0, 1);
                    if m != Mnemonic::Bt {
                        self.a.movz(sf, T2, 1, 0);
                        self.a.lslv(sf, T2, T2, T1);
                        match m {
                            Mnemonic::Bts => self.a.orr_reg(sf, T0, T0, T2),
                            Mnemonic::Btr => self.a.bic_reg(sf, T0, T0, T2),
                            Mnemonic::Btc => self.a.eor_reg(sf, T0, T0, T2),
                            _ => unreachable!(),
                        }
                        self.write_op_from(ins, 0, T0, w);
                    }
                }
                if live != 0 {
                    // Put T3 (0 or 1) into NZCV C (bit 29, AddNormal!)
                    self.a.lsl_imm(false, T3, T3, 29);
                    self.a.msr_nzcv(T3);
                }
            }

            Mnemonic::Bsf | Mnemonic::Tzcnt | Mnemonic::Bsr | Mnemonic::Lzcnt => {
                let w = op_byte_size(ins, 0);
                let sf = w == 8;
                let bits = w * 8;
                self.read_op_to(ins, 1, w, T0);
                if w < 4 {
                    self.a.ubfx(false, T0, T0, 0, bits);
                }
                match m {
                    Mnemonic::Bsf => {
                        self.a.rbit(sf, T1, T0);
                        self.a.clz(sf, T1, T1);
                        if live != 0 {
                            self.a.cmp_imm(sf, T0, 0);
                        }
                        // If src == 0, BSF leaves dst unmodified (skip write!)
                        let done = self.a.new_label();
                        self.a.cbz(sf, T0, done);
                        self.write_op_from(ins, 0, T1, w);
                        self.a.bind(done);
                    }
                    Mnemonic::Tzcnt => {
                        if w == 2 {
                            self.a.movz(false, T2, 1, 16);
                            self.a.orr_reg(false, T0, T0, T2);
                        }
                        self.a.rbit(sf, T1, T0);
                        self.a.clz(sf, T1, T1);
                        self.write_op_from(ins, 0, T1, w);
                        if live != 0 {
                            self.a.cmp_imm(sf, T1, 0);
                        }
                    }
                    Mnemonic::Bsr => {
                        self.a.clz(sf, T1, T0);
                        self.a.movz(sf, T2, (if sf { 63 } else { 31 }) as u16, 0);
                        self.a.sub_reg(sf, T1, T2, T1);
                        if live != 0 {
                            self.a.cmp_imm(sf, T0, 0);
                        }
                        let done = self.a.new_label();
                        self.a.cbz(sf, T0, done);
                        self.write_op_from(ins, 0, T1, w);
                        self.a.bind(done);
                    }
                    Mnemonic::Lzcnt => {
                        self.a.clz(sf, T1, T0);
                        if w == 2 {
                            self.a.sub_imm(false, T1, T1, 16, false);
                        }
                        self.write_op_from(ins, 0, T1, w);
                        if live != 0 {
                            self.a.cmp_imm(sf, T1, 0);
                        }
                    }
                    _ => unreachable!(),
                }
            }

            Mnemonic::Popcnt => {
                let w = op_byte_size(ins, 1);
                self.read_op_to(ins, 1, w, T0);
                if w < 8 {
                    self.a.ubfx(true, T0, T0, 0, w * 8);
                }
                self.a.fmov_to_v(true, VT0, T0);
                self.a.cnt_8b(VT0, VT0);
                self.a.addv_8b(VT0, VT0);
                self.a.umov_b0(T1, VT0);
                self.write_op_from(ins, 0, T1, op_byte_size(ins, 0));
                if live != 0 {
                    self.a.cmp_imm(w == 8, T0, 0);
                }
            }

            Mnemonic::Imul => {
                let w = op_byte_size(ins, 0);
                let sf = w == 8;
                match ins.op_count() {
                    1 => {
                        self.read_op_to(ins, 0, w, T1);
                        match w {
                            8 => {
                                self.a.smulh(RDX_REG, RAX_REG, T1);
                                self.a.mul(true, RAX_REG, RAX_REG, T1);
                            }
                            4 => {
                                self.a.sbfx(true, T0, RAX_REG, 0, 32);
                                self.a.sbfx(true, T1, T1, 0, 32);
                                self.a.mul(true, T2, T0, T1);
                                self.a.mov_reg(false, RAX_REG, T2);
                                self.a.lsr_imm(true, RDX_REG, T2, 32);
                            }
                            2 => {
                                self.a.sbfx(false, T0, RAX_REG, 0, 16);
                                self.a.sbfx(false, T1, T1, 0, 16);
                                self.a.mul(false, T2, T0, T1);
                                self.a.bfi(true, RAX_REG, T2, 0, 16);
                                self.a.lsr_imm(false, T2, T2, 16);
                                self.a.bfi(true, RDX_REG, T2, 0, 16);
                            }
                            1 => {
                                self.a.sbfx(false, T0, RAX_REG, 0, 8);
                                self.a.sbfx(false, T1, T1, 0, 8);
                                self.a.mul(false, T2, T0, T1);
                                self.a.bfi(true, RAX_REG, T2, 0, 16);
                            }
                            _ => unreachable!(),
                        }
                    }
                    2 => {
                        let a = self.read_op_fast(ins, 0, w, T0);
                        let b = self.read_op_fast(ins, 1, w, T1);
                        if w >= 4 && ins.op0_kind() == OpKind::Register {
                            let (didx, _, _) = gpr_info(ins.op0_register()).unwrap();
                            self.a.mul(sf, didx as u32, a, b);
                        } else {
                            self.a.mul(sf, T2, a, b);
                            self.write_op_from(ins, 0, T2, w);
                        }
                    }
                    3 => {
                        let a = self.read_op_fast(ins, 1, w, T0);
                        let b = self.read_op_fast(ins, 2, w, T1);
                        if w >= 4 && ins.op0_kind() == OpKind::Register {
                            let (didx, _, _) = gpr_info(ins.op0_register()).unwrap();
                            self.a.mul(sf, didx as u32, a, b);
                        } else {
                            self.a.mul(sf, T2, a, b);
                            self.write_op_from(ins, 0, T2, w);
                        }
                    }
                    _ => unreachable!(),
                }
            }

            Mnemonic::Mul => {
                let w = op_byte_size(ins, 0);
                self.read_op_to(ins, 0, w, T1);
                match w {
                    8 => {
                        self.a.umulh(RDX_REG, RAX_REG, T1);
                        self.a.mul(true, RAX_REG, RAX_REG, T1);
                    }
                    4 => {
                        self.a.mov_reg(false, T0, RAX_REG);
                        self.a.mov_reg(false, T1, T1);
                        self.a.mul(true, T2, T0, T1);
                        self.a.mov_reg(false, RAX_REG, T2);
                        self.a.lsr_imm(true, RDX_REG, T2, 32);
                    }
                    2 => {
                        self.a.ubfx(false, T0, RAX_REG, 0, 16);
                        self.a.mul(false, T2, T0, T1);
                        self.a.bfi(true, RAX_REG, T2, 0, 16);
                        self.a.lsr_imm(false, T2, T2, 16);
                        self.a.bfi(true, RDX_REG, T2, 0, 16);
                    }
                    1 => {
                        self.a.ubfx(false, T0, RAX_REG, 0, 8);
                        self.a.mul(false, T2, T0, T1);
                        self.a.bfi(true, RAX_REG, T2, 0, 16);
                    }
                    _ => unreachable!(),
                }
                if live != 0 {
                    if w >= 4 {
                        self.a.cmp_imm(w == 8, RDX_REG, 0);
                    } else {
                        if w == 1 { self.a.ubfx(false, T2, RAX_REG, 8, 8); }
                        self.a.cmp_imm(false, T2, 0);
                    }
                    self.a.ccmn_zero(0b0011, Cond::Eq); // C and V if there is an upper half
                }
            }

            Mnemonic::Div | Mnemonic::Idiv => {
                let signed = m == Mnemonic::Idiv;
                let w = op_byte_size(ins, 0);
                self.read_op_to(ins, 0, w, T0); // divisor in T0
                if w == 4 || w == 8 {
                    let sf = w == 8;
                    let slow = self.a.new_label();
                    let done = self.a.new_label();
                    self.a.cbz(sf, T0, slow);
                    if signed {
                        // Fast path when RDX == sign_extend(RAX) and !(RAX==MIN && div==-1)
                        self.a.asr_imm(sf, T1, RAX_REG, if sf { 63 } else { 31 });
                        self.a.cmp_reg(sf, RDX_REG, T1);
                        self.a.b_cond(Cond::Ne, slow);
                        // Check div == -1 (rare, send to slow so MIN/-1 traps cleanly)
                        self.a.cmn_imm(sf, T0, 1);
                        self.a.b_cond(Cond::Eq, slow);
                        self.a.sdiv(sf, T2, RAX_REG, T0);
                        self.a.msub(sf, RDX_REG, T2, T0, RAX_REG);
                        self.a.mov_reg(sf, RAX_REG, T2);
                    } else {
                        // Fast path when RDX == 0
                        self.a.cbnz(sf, RDX_REG, slow);
                        self.a.udiv(sf, T2, RAX_REG, T0);
                        self.a.msub(sf, RDX_REG, T2, T0, RAX_REG);
                        self.a.mov_reg(sf, RAX_REG, T2);
                    }
                    self.a.b(done);
                    self.a.bind(slow);
                    self.a.movz(false, T1, w as u16, 0);
                    self.a.movz(false, T2, signed as u16, 0);
                    self.a.ldr_uimm(T5, RT_REG, OFF_IDIV_TRAMP, 8);
                    self.a.blr(T5);
                    self.a.cbnz(false, RC_REG, self.early_ret_lbl);
                    self.a.bind(done);
                } else {
                    self.a.movz(false, T1, w as u16, 0);
                    self.a.movz(false, T2, signed as u16, 0);
                    self.a.ldr_uimm(T5, RT_REG, OFF_IDIV_TRAMP, 8);
                    self.a.blr(T5);
                    self.a.cbnz(false, RC_REG, self.early_ret_lbl);
                }
            }

            // CMOVcc (NOTE: on x86-64, 32-bit CMOV ALWAYS zero-extends destination even when false!)
            Mnemonic::Cmovo | Mnemonic::Cmovno | Mnemonic::Cmovb | Mnemonic::Cmovae
            | Mnemonic::Cmove | Mnemonic::Cmovne | Mnemonic::Cmovbe | Mnemonic::Cmova
            | Mnemonic::Cmovs | Mnemonic::Cmovns | Mnemonic::Cmovp | Mnemonic::Cmovnp
            | Mnemonic::Cmovl | Mnemonic::Cmovge | Mnemonic::Cmovle | Mnemonic::Cmovg => {
                let w = op_byte_size(ins, 0);
                let cc = ins.condition_code();
                let (didx, _, _) = gpr_info(ins.op0_register()).unwrap();
                let dst = didx as u32;
                let src = self.read_op_fast(ins, 1, w, T0);
                if let Some(c) = self.cond_simple(cc, cur_mode) {
                    if w >= 4 {
                        self.a.csel(w == 8, dst, src, dst, c);
                    } else {
                        self.a.csel(false, T1, src, dst, c);
                        self.a.bfi(true, dst, T1, 0, 16);
                    }
                } else {
                    // 2-part condition: evaluate into T1 (0/1), branchless CSEL!
                    self.emit_eval_cond(cc, cur_mode, T1);
                    let skip = self.a.new_label();
                    if w == 4 {
                        // Zero-extend dst unconditionally first
                        self.a.mov_reg(false, dst, dst);
                    }
                    self.a.cbz(false, T1, skip);
                    self.write_gpr_from(ins.op0_register(), src);
                    self.a.bind(skip);
                }
            }

            // SETcc
            Mnemonic::Seto | Mnemonic::Setno | Mnemonic::Setb | Mnemonic::Setae
            | Mnemonic::Sete | Mnemonic::Setne | Mnemonic::Setbe | Mnemonic::Seta
            | Mnemonic::Sets | Mnemonic::Setns | Mnemonic::Setp | Mnemonic::Setnp
            | Mnemonic::Setl | Mnemonic::Setge | Mnemonic::Setle | Mnemonic::Setg => {
                let cc = ins.condition_code();
                self.emit_eval_cond(cc, cur_mode, T0);
                self.write_op_from(ins, 0, T0, 1);
            }

            // Jcc
            Mnemonic::Jo | Mnemonic::Jno | Mnemonic::Jb | Mnemonic::Jae
            | Mnemonic::Je | Mnemonic::Jne | Mnemonic::Jbe | Mnemonic::Ja
            | Mnemonic::Js | Mnemonic::Jns | Mnemonic::Jp | Mnemonic::Jnp
            | Mnemonic::Jl | Mnemonic::Jge | Mnemonic::Jle | Mnemonic::Jg => {
                let target = ins.near_branch_target();
                let next_pc = ins.next_ip();
                let cc = ins.condition_code();
                let tgt_lbl = if let Some(&lbl) = self.blk_labels.get(&target) {
                    lbl
                } else {
                    let lbl = self.a.new_label();
                    self.cold_tails.push(ColdTailStub { lbl, target_va: target });
                    lbl
                };
                self.emit_branch_cond(cc, cur_mode, tgt_lbl);
                if let Some(&fall_lbl) = self.blk_labels.get(&next_pc) {
                    if self.next_start != Some(next_pc) {
                        self.a.b(fall_lbl);
                    }
                } else {
                    self.emit_direct_tail_jmp(next_pc);
                }
                return true;
            }

            Mnemonic::Jrcxz | Mnemonic::Jecxz => {
                let target = ins.near_branch_target();
                let next_pc = ins.next_ip();
                let tgt_lbl = if let Some(&lbl) = self.blk_labels.get(&target) {
                    lbl
                } else {
                    let lbl = self.a.new_label();
                    self.cold_tails.push(ColdTailStub { lbl, target_va: target });
                    lbl
                };
                self.a.cbz(m == Mnemonic::Jrcxz, RCX_REG, tgt_lbl);
                if let Some(&fall_lbl) = self.blk_labels.get(&next_pc) {
                    if self.next_start != Some(next_pc) {
                        self.a.b(fall_lbl);
                    }
                } else {
                    self.emit_direct_tail_jmp(next_pc);
                }
                return true;
            }

            Mnemonic::Jmp => {
                if matches!(
                    ins.op0_kind(),
                    OpKind::NearBranch64 | OpKind::NearBranch32 | OpKind::NearBranch16
                ) {
                    let target = ins.near_branch_target();
                    if let Some(&lbl) = self.blk_labels.get(&target) {
                        if self.next_start != Some(target) {
                            self.a.b(lbl);
                        }
                    } else {
                        self.emit_direct_tail_jmp(target);
                    }
                } else {
                    self.read_op_to(ins, 0, 8, T0);
                    if let Some(table) = self.decoded.jump_tables.get(&ins.ip()) {
                        self.emit_table_jmp(&table.targets);
                    }
                    self.emit_tail_jmp_reg();
                }
                return true;
            }

            Mnemonic::Call => {
                self.emit_call(ins);
            }

            Mnemonic::Ret => {
                if let Some(done_lbl) = self.inline_ret_lbl {
                    self.a.b(done_lbl);
                    return true;
                }
                self.a.ldr64_post(RA_REG, RSP_REG, 8);
                if ins.op_count() == 1 && ins.op0_kind() == OpKind::Immediate16 {
                    let imm = ins.immediate16() as i64;
                    if imm != 0 {
                        self.a.add_i64(true, RSP_REG, RSP_REG, imm, T0);
                    }
                }
                self.emit_return();
                return true;
            }

            Mnemonic::Cmpxchg => {
                // Non-LOCK CMPXCHG (still use CASAL or normal compare; CASAL is 1 insn & safe!)
                let w = op_byte_size(ins, 0);
                let sf = w == 8;
                if ins.op0_kind() == OpKind::Memory {
                    self.compute_ea(ins, T0);
                    self.read_op_to(ins, 1, w, T2);
                    if w == 8 { self.a.mov_reg(true, T1, RAX_REG); }
                    else if w == 4 { self.a.mov_reg(false, T1, RAX_REG); }
                    else { self.a.ubfx(false, T1, RAX_REG, 0, w * 8); }
                    self.a.casal(T1, T2, T0, w);
                    if w >= 4 {
                        self.a.subs_reg(sf, XZR, RAX_REG, T1);
                    } else {
                        let sh = 32 - w * 8;
                        self.a.lsl_imm(false, T2, RAX_REG, sh);
                        self.a.lsl_imm(false, T3, T1, sh);
                        self.a.subs_reg(false, XZR, T2, T3);
                    }
                    let ok_lbl = self.a.new_label();
                    self.a.b_cond(Cond::Eq, ok_lbl);
                    match w {
                        8 => self.a.mov_reg(true, RAX_REG, T1),
                        4 => self.a.mov_reg(false, RAX_REG, T1),
                        2 => self.a.bfi(true, RAX_REG, T1, 0, 16),
                        1 => self.a.bfi(true, RAX_REG, T1, 0, 8),
                        _ => unreachable!(),
                    }
                    self.a.bind(ok_lbl);
                } else {
                    self.read_op_to(ins, 0, w, T0);
                    self.read_op_to(ins, 1, w, T1);
                    if w >= 4 {
                        self.a.subs_reg(sf, XZR, RAX_REG, T0);
                    } else {
                        let sh = 32 - w * 8;
                        self.a.lsl_imm(false, T2, RAX_REG, sh);
                        self.a.lsl_imm(false, T3, T0, sh);
                        self.a.subs_reg(false, XZR, T2, T3);
                    }
                    let neq = self.a.new_label();
                    let done = self.a.new_label();
                    self.a.b_cond(Cond::Ne, neq);
                    self.write_op_from(ins, 0, T1, w);
                    self.a.b(done);
                    self.a.bind(neq);
                    match w {
                        8 => self.a.mov_reg(true, RAX_REG, T0),
                        4 => self.a.mov_reg(false, RAX_REG, T0),
                        2 => self.a.bfi(true, RAX_REG, T0, 0, 16),
                        1 => self.a.bfi(true, RAX_REG, T0, 0, 8),
                        _ => unreachable!(),
                    }
                    self.a.bind(done);
                }
            }

            Mnemonic::Xadd => {
                if ins.op0_kind() == OpKind::Memory {
                    self.emit_lock_rmw(ins, m, live);
                } else {
                    let w = op_byte_size(ins, 0);
                    self.read_op_to(ins, 0, w, T0);
                    self.read_op_to(ins, 1, w, T1);
                    if w >= 4 {
                        if live != 0 { self.a.adds_reg(w == 8, T2, T0, T1); }
                        else { self.a.add_reg(w == 8, T2, T0, T1); }
                    } else {
                        let sh = 32 - w * 8;
                        self.a.lsl_imm(false, T2, T0, sh);
                        self.a.lsl_imm(false, T3, T1, sh);
                        if live != 0 { self.a.adds_reg(false, T2, T2, T3); }
                        else { self.a.add_reg(false, T2, T2, T3); }
                        self.a.lsr_imm(false, T2, T2, sh);
                    }
                    self.write_op_from(ins, 1, T0, w);
                    self.write_op_from(ins, 0, T2, w);
                }
            }

            Mnemonic::Cmpxchg16b => {
                self.compute_ea(ins, T0);
                self.a.ldr_uimm(T5, RT_REG, OFF_CMPXCHG16B_TRAMP, 8);
                self.a.blr(T5);
            }

            // Everything else supported by `is_supported_mnemonic` is SSE/SSE2/SSSE3/SSE4.1!
            _ => self.emit_sse(ins, m),
        }
        false
    }

    fn compile(mut self, blk_modes: &HashMap<u64, FlagMode>) -> Result<CompiledCode, String> {
        // Entry prologue: ZERO instructions for leaf functions!
        if self.has_calls {
            self.a.stp64_pre(FP, LR, SP, -16);
        }

        // Order blocks with entry first, then sorted by PC (preserves fallthrough locality!)
        let mut starts: Vec<u64> = self.blk_labels.keys().copied().collect();
        starts.sort_unstable();
        if let Some(pos) = starts.iter().position(|&s| s == self.decoded.entry) {
            starts.remove(pos);
            starts.insert(0, self.decoded.entry);
        }

        let table_reads: std::collections::HashSet<u64> = self.decoded.jump_tables.values().map(|t| t.read).collect();
        for (bi, &start) in starts.iter().enumerate() {
            self.next_start = starts.get(bi + 1).copied();
            let lbl = self.blk_labels[&start];
            self.a.bind(lbl);
            let mut mode = blk_modes.get(&start).copied().unwrap_or(FlagMode::Unknown);
            let mut pc = start;
            let mut terminated = false;

            while let Some(ins) = self.decoded.instructions.get(&pc) {
                if pc != start && self.blk_labels.contains_key(&pc) {
                    // Fallthrough into next basic block: skip explicit `b` if it's literally the next emitted block!
                    let next_emitted = starts.get(bi + 1).copied();
                    if next_emitted != Some(pc) {
                        self.a.b(self.blk_labels[&pc]);
                    }
                    terminated = true;
                    break;
                }
                let live_after = self.live_flags.get(&pc).copied().unwrap_or(0);
                if table_reads.contains(&pc) {
                    // Keep the case's number for the jump: the load often overwrites it.
                    let (index, _, _) = gpr_info(ins.memory_index()).unwrap();
                    self.a.str_uimm(index as u32, CPU_REG, OFF_SWITCH_CASE, 4);
                }
                if let Some(next) = self.emit_stack_pair(ins) {
                    // Neither of them touches flags.
                    if next.mnemonic() == Mnemonic::Ret {
                        terminated = true;
                        break;
                    }
                    pc = next.next_ip();
                    continue;
                }
                let is_term = self.lower_insn(ins, mode);
                mode = step_flag_mode(ins, mode, live_after).unwrap_or(FlagMode::Unknown);
                if is_term {
                    terminated = true;
                    break;
                }
                pc = ins.next_ip();
            }

            if !terminated {
                // Fell off end of decoded instructions -> direct tail jump to `pc`
                self.emit_direct_tail_jmp(pc);
            }
        }

        // Shared early-return epilogue for error / non-local unwind from calls/idiv
        self.a.bind(self.early_ret_lbl);
        if self.has_calls {
            self.a.ldp64_post(FP, LR, SP, 16);
        }
        self.a.ret();

        // Shared per-function finish_direct stub (entered with T0=resume_pc, T1=post_call_lbl).
        // Cuts every per-call-site `finish_lbl` from 20 bytes down to 8 bytes!
        let cold_calls = core::mem::take(&mut self.cold_calls);
        let cold_direct_calls = core::mem::take(&mut self.cold_direct_calls);
        if !cold_calls.is_empty() || !cold_direct_calls.is_empty() {
            self.a.bind(self.shared_finish_lbl);
            self.a.str64_pre(T1, SP, -16);
            self.a.ldr_uimm(T3, RT_REG, OFF_FINISH_DIRECT, 8);
            self.a.blr(T3);
            self.a.ldr64_post(T1, SP, 16);
            self.a.cbnz(false, RC_REG, self.early_ret_lbl);
            self.a.br(T1);
        }

        // Emit ultra-compact 4-insn cold indirect-call stubs (16B + 8B finish vs 120B!)
        for stub in cold_calls {
            if let Some((miss_lbl, after_call_lbl)) = stub.miss_lbl {
                self.a.bind(miss_lbl);
                self.a.ldr_lit64(T1, stub.resume_pc);
                self.a.ldr_uimm(T3, RT_REG, OFF_DIRECT_CALL_TRAMP, 8);
                self.a.blr(T3);
                self.a.b(after_call_lbl);
            }

            self.a.bind(stub.finish_lbl);
            self.a.adr(T1, stub.post_call_lbl);
            self.a.b(self.shared_finish_lbl);
        }

        // Emit ultra-compact 4-insn cold direct-call fallback stubs (bypassed once `BL` is patched!)
        for stub in cold_direct_calls {
            // Entered via `BL stub.stub_lbl`, so `LR` == return-check right after `BL`!
            self.a.bind(stub.stub_lbl);
            self.a.ldr_lit64(T0, stub.target_va);
            self.a.ldr_lit64(T1, stub.resume_pc);
            self.a.ldr_uimm(T3, RT_REG, OFF_DIRECT_CALL_TRAMP, 8);
            self.a.br(T3);

            self.a.bind(stub.finish_lbl);
            self.a.adr(T1, stub.post_call_lbl);
            self.a.b(self.shared_finish_lbl);
        }

        for u in core::mem::take(&mut self.cold_unaligned) {
            self.a.bind(u.lbl);
            self.a.dmb_ish();
            if u.store {
                self.a.str_uimm(u.reg, u.addr_reg, 0, u.size);
            } else {
                self.a.ldr_uimm(u.reg, u.addr_reg, 0, u.size);
            }
            self.a.dmb_ish();
            self.a.b(u.done);
        }

        // Emit cold conditional tail-jump stubs (if any Jcc targeted outside function)
        let cold_tails = core::mem::take(&mut self.cold_tails);
        for st in cold_tails {
            self.a.bind(st.lbl);
            self.emit_direct_tail_jmp(st.target_va);
        }

        // Emit ultra-compact 3-insn cold direct-tail fallback stubs (bypassed once `B` is patched!)
        let cold_direct_tails = core::mem::take(&mut self.cold_direct_tails);
        for st in cold_direct_tails {
            self.a.bind(st.stub_lbl);
            self.a.ldr_lit64(T0, st.target_va);
            self.a.ldr_uimm(T3, RT_REG, OFF_DIRECT_TAIL_TRAMP, 8);
            self.a.br(T3);
        }

        let direct_branches = core::mem::take(&mut self.direct_branches);
        // The unwinder's way in: the caller's frame is this function's own, so past the prologue.
        let pads = self.decoded.landing_pads.iter()
            .filter_map(|p| Some((*p, self.a.offset_of(*self.blk_labels.get(p)?)?)))
            .collect();
        let bytes = self.a.finish()?;
        Ok(CompiledCode {
            pads,
            bytes,
            relocs: Vec::new(),
            direct_branches,
        })
    }
}

/// Attempt to compile `decoded` using the Direct AArch64 Register-Pinned Dynarec.
/// Returns `Ok(Some(code))` on success, `Ok(None)` to fall back to Cranelift, or `Err` on asm error.
pub fn try_compile_dynarec(
    pe: Option<&MappedPe>,
    decoded: &DecodedFunction,
    arm_tso: bool,
) -> Result<Option<CompiledCode>, String> {
    let (live_flags, block_live_in) = compute_live_flags_detailed(decoded, 0, true);
    let Some(blk_modes) = analyze_dynarec(decoded, &live_flags, &block_live_in) else {
        return Ok(None);
    };
    let compiler = DynarecCompiler::new(pe, decoded, &live_flags, arm_tso);
    let compiled = compiler.compile(&blk_modes)?;
    Ok(Some(compiled))
}
