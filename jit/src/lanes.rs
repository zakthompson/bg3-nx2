//! Which parts of the XMM registers are still read later.
//!
//! x86's scalar float instructions keep the upper parts of their target register; ARM64's clear them. Keeping them
//! costs an extra instruction, which also delays everything that waits for the result. Mostly nobody reads them.
//! This walks backwards through a function and notes, for each instruction, the 32-bit lanes that are read after it.
//!
//! A second walk, forwards, notes the lanes that are certainly zero, as after loading a single number: there, clearing
//! the upper part is what x86 would have left.
//!
//! Calls and returns follow the System V convention: a call reads XMM0-7 at most and leaves XMM8-15 undefined, a
//! return hands back XMM0-3 at most (LLVM's own convention for internal functions uses four). Compilers may deviate
//! between functions of one file, so this checks it: a function that reads other registers after a call is done again
//! without that assumption, and `ODD` collects all that deviate. Anything else that leaves the function, or is
//! unknown, counts as reading everything.
use crate::decoder::DecodedFunction;
use crate::lower::xmm_index;
use iced_x86::{FlowControl, Instruction, InstructionInfoFactory, Mnemonic as M, OpKind};
#[allow(unused_imports)] // for the console, where nothing comes by itself (`console/std`)
use std::prelude::v1::*;
use std::collections::HashMap;
use std::sync::atomic::{AtomicBool, Ordering};
use std::sync::Mutex;

/// Four bits for each register, bit 0 of them for the lowest lane.
pub type Lanes = u64;
/// What is known at the end of an instruction.
#[derive(Clone, Copy)]
pub struct After { pub read: Lanes, pub zero: Lanes }
pub const ALL: Lanes = !0;
/// For the tests: translate as if every lane were read.
pub static KEEP_ALL: AtomicBool = AtomicBool::new(false);

/// Functions that don't follow the convention: the address, whether it is about a call inside, and the lanes read.
pub static ODD: Mutex<Vec<(u64, bool, Lanes)>> = Mutex::new(Vec::new());
const ARGUMENTS: Lanes = 0xFFFF_FFFF; // XMM0-7
const RESULTS: Lanes = 0xFFFF; // XMM0-3

/// What to take for the lanes that other functions read.
#[derive(Clone, Copy, PartialEq)]
enum Others { Nothing, Convention, Everything }

fn get(l: Lanes, r: usize) -> u64 { l >> (4 * r) & 15 }
fn set(l: &mut Lanes, r: usize, v: u64) { *l = *l & !(15 << (4 * r)) | v << (4 * r) }
/// Whole 64-bit halves instead of 32-bit lanes.
fn halves(l: u64) -> u64 { (if l & 3 != 0 { 3 } else { 0 }) | if l & 12 != 0 { 12 } else { 0 } }
fn reg(ins: &Instruction, op: u32) -> Option<usize> {
    (ins.op_count() > op && ins.op_kind(op) == OpKind::Register).then(|| xmm_index(ins.op_register(op))).flatten()
}

/// The lanes that are read from `ins` on, given those that are read after it.
fn before(ins: &Instruction, after: Lanes, others: Others, f: &mut InstructionInfoFactory) -> Lanes {
    if ins.flow_control() != FlowControl::Next {
        return match ins.flow_control() {
            FlowControl::ConditionalBranch | FlowControl::UnconditionalBranch => after,
            FlowControl::IndirectBranch => after, // `read_after` has put together what its targets read
            _ if others == Others::Nothing => 0,
            FlowControl::Call | FlowControl::IndirectCall if others == Others::Convention => ARGUMENTS,
            FlowControl::Return if others == Others::Convention => RESULTS,
            _ => ALL,
        };
    }
    if !(0..ins.op_count()).any(|o| ins.op_kind(o) == OpKind::Register && ins.op_register(o).is_vector_register()) {
        return match ins.mnemonic() {
            M::Fxsave | M::Fxsave64 | M::Xsave | M::Xsave64 | M::Xsavec | M::Xsavec64 | M::Xsaveopt | M::Xsaveopt64 => ALL,
            _ => after,
        };
    }
    let (d, s) = (reg(ins, 0), reg(ins, 1));
    let mut l = after;
    let want = d.map_or(0, |d| get(after, d)); // the target's lanes that are read later
    let same = d.is_some() && d == s;
    let to_reg = d.is_some();
    let shuffle = |low_from: u64, picks: [u32; 4]| -> (u64, u64) {
        // picks[i]: the lane that lane i comes from; bit i of low_from: it comes from the target register
        let (mut a, mut b) = (0, 0);
        for i in 0..4 {
            if want >> i & 1 != 0 {
                if low_from >> i & 1 != 0 { a |= 1 << picks[i] } else { b |= 1 << picks[i] }
            }
        }
        (a, b)
    };
    let imm = |i: u32| ins.immediate8() as u32 >> (2 * i) & 3;
    // The lanes that this needs of the target register's old value, and of the source.
    let (from_d, from_s) = match ins.mnemonic() {
        M::Movaps | M::Movups | M::Movapd | M::Movupd | M::Movdqa | M::Movdqu => if to_reg { (0, want) } else { (0, 15) },
        M::Movss if to_reg && s.is_none() => (0, 0),
        M::Movss if to_reg => (want & !1, want & 1),
        M::Movss => (0, 1),
        M::Movsd if to_reg && s.is_none() => (0, 0),
        M::Movsd if to_reg => (want & !3, want & 3),
        M::Movsd if s.is_some() => (0, 3),
        M::Movd => (0, 1),
        M::Movq => (0, 3),
        M::Movlps | M::Movlpd => if to_reg { (want & !3, 0) } else { (0, 3) },
        M::Movhps | M::Movhpd => if to_reg { (want & !12, 0) } else { (0, 12) },

        M::Addss | M::Subss | M::Mulss | M::Divss | M::Minss | M::Maxss | M::Cmpss | M::Comiss | M::Ucomiss => (want | 1, 1),
        M::Addsd | M::Subsd | M::Mulsd | M::Divsd | M::Minsd | M::Maxsd | M::Cmpsd | M::Comisd | M::Ucomisd if to_reg => (want | 3, 3),
        M::Sqrtss | M::Rcpss | M::Rsqrtss | M::Roundss => (want & !1, 1),
        M::Sqrtsd | M::Roundsd => (want & !3, 3),
        M::Cvtsi2ss => (want & !1, 0),
        M::Cvtsi2sd => (want & !3, 0),
        M::Cvtss2sd => (want & !3, 1),
        M::Cvtsd2ss => (want & !1, 3),
        M::Cvttss2si | M::Cvtss2si => (0, 1),
        M::Cvttsd2si | M::Cvtsd2si => (0, 3),

        M::Xorps | M::Xorpd | M::Pxor | M::Pcmpeqd if same => (0, 0),
        M::Addps | M::Subps | M::Mulps | M::Divps | M::Minps | M::Maxps | M::Cmpps
        | M::Andps | M::Andpd | M::Andnps | M::Andnpd | M::Orps | M::Orpd | M::Xorps | M::Xorpd
        | M::Pand | M::Pandn | M::Por | M::Pxor | M::Paddd | M::Psubd | M::Pcmpeqd | M::Pcmpgtd => (want, want),
        M::Addpd | M::Subpd | M::Mulpd | M::Divpd | M::Minpd | M::Maxpd | M::Cmppd | M::Paddq | M::Psubq => (halves(want), halves(want)),
        M::Sqrtps | M::Rcpps | M::Rsqrtps | M::Cvtdq2ps | M::Cvttps2dq | M::Cvtps2dq => (0, want),

        M::Shufps => shuffle(0b0011, [imm(0), imm(1), imm(2), imm(3)]),
        M::Pshufd => shuffle(0, [imm(0), imm(1), imm(2), imm(3)]),
        M::Movshdup => shuffle(0, [1, 1, 3, 3]),
        M::Movsldup => shuffle(0, [0, 0, 2, 2]),
        M::Unpcklps | M::Punpckldq => shuffle(0b0101, [0, 0, 1, 1]),
        M::Unpckhps | M::Punpckhdq => shuffle(0b0101, [2, 2, 3, 3]),
        M::Unpcklpd | M::Punpcklqdq | M::Movlhps => shuffle(0b0011, [0, 1, 0, 1]),
        M::Unpckhpd | M::Punpckhqdq => shuffle(0b0011, [2, 3, 2, 3]),
        M::Movhlps => shuffle(0b1100, [2, 3, 2, 3]),
        M::Dpps => (ins.immediate8() as u64 >> 4, ins.immediate8() as u64 >> 4),
        _ => {
            for r in f.info(ins).used_registers() {
                if let Some(i) = xmm_index(r.register()) { set(&mut l, i, 15) }
            }
            return l;
        }
    };
    if let Some(d) = d { set(&mut l, d, from_d) }
    if let Some(s) = s { l |= from_s << (4 * s) }
    l
}

/// The lanes that are zero after `ins`, given those that were before it.
fn zero_after(ins: &Instruction, z: Lanes, f: &mut InstructionInfoFactory) -> Lanes {
    match ins.flow_control() {
        FlowControl::Next => {}
        FlowControl::ConditionalBranch | FlowControl::UnconditionalBranch | FlowControl::IndirectBranch => return z,
        _ => return 0,
    }
    if !(0..ins.op_count()).any(|o| ins.op_kind(o) == OpKind::Register && ins.op_register(o).is_vector_register()) {
        return match ins.mnemonic() {
            M::Fxrstor | M::Fxrstor64 | M::Xrstor | M::Xrstor64 => 0,
            _ => z,
        };
    }
    let (d, s) = (reg(ins, 0), reg(ins, 1));
    let old = d.map_or(0, |d| get(z, d));
    let src = s.map_or(0, |s| get(z, s)); // nothing is known of memory
    let pick = |low_from: u64, picks: [u32; 4]| (0..4).fold(0, |a, i| a | (if low_from >> i & 1 != 0 { old } else { src } >> picks[i] & 1) << i);
    let new = match ins.mnemonic() {
        M::Movss | M::Movsd | M::Movd | M::Movq if d.is_some() && s.is_none() => if matches!(ins.mnemonic(), M::Movss | M::Movd) { 14 } else { 12 },
        M::Movss if d.is_some() => old & 14 | src & 1,
        M::Movsd if d.is_some() => old & 12 | src & 3,
        M::Movq if d.is_some() => 12 | src & 3,
        M::Movaps | M::Movups | M::Movapd | M::Movupd | M::Movdqa | M::Movdqu if d.is_some() => src,
        M::Xorps | M::Xorpd | M::Pxor if d.is_some() && d == s => 15,
        M::Addss | M::Subss | M::Mulss | M::Divss | M::Minss | M::Maxss | M::Cmpss | M::Sqrtss | M::Roundss | M::Rcpss
        | M::Rsqrtss | M::Cvtsi2ss | M::Cvtsd2ss => old & 14,
        M::Addsd | M::Subsd | M::Mulsd | M::Divsd | M::Minsd | M::Maxsd | M::Cmpsd | M::Sqrtsd | M::Roundsd
        | M::Cvtsi2sd | M::Cvtss2sd => old & 12,
        M::Andps | M::Andpd | M::Pand => old | src,
        M::Andnps | M::Andnpd | M::Pandn => src,
        M::Orps | M::Orpd | M::Por | M::Xorps | M::Xorpd | M::Pxor => old & src,
        M::Shufps => {
            let i = ins.immediate8() as u32;
            pick(0b0011, [i & 3, i >> 2 & 3, i >> 4 & 3, i >> 6])
        }
        M::Pshufd => {
            let i = ins.immediate8() as u32;
            pick(0, [i & 3, i >> 2 & 3, i >> 4 & 3, i >> 6])
        }
        M::Dpps => !(ins.immediate8() as u64) & 15,
        M::Movshdup => pick(0, [1, 1, 3, 3]),
        M::Movsldup => pick(0, [0, 0, 2, 2]),
        M::Unpcklps | M::Punpckldq => pick(0b0101, [0, 0, 1, 1]),
        M::Unpcklpd | M::Punpcklqdq | M::Movlhps => pick(0b0011, [0, 1, 0, 1]),
        M::Comiss | M::Ucomiss | M::Comisd | M::Ucomisd => return z,
        _ => {
            let mut z = z;
            for r in f.info(ins).used_registers() {
                if let Some(i) = xmm_index(r.register()) { set(&mut z, i, 0) }
            }
            return z;
        }
    };
    let mut z = z;
    if let Some(d) = d { set(&mut z, d, new) }
    z
}

/// What is known after each instruction that names an XMM register. One that is missing: nothing.
pub fn analyze(f: &DecodedFunction) -> HashMap<u64, After> {
    let read = read_after(f);
    if read.is_empty() { return HashMap::new() }
    let blocks = blocks(f);
    let index: HashMap<u64, usize> = blocks.iter().enumerate().map(|(i, b)| (b.start, i)).collect();
    let mut factory = InstructionInfoFactory::new();
    // Starts from "all zero" and only ever takes away. Entries from outside know nothing.
    let mut at: Vec<Lanes> = vec![ALL; blocks.len()];
    for e in f.landing_pads.iter().chain([&f.entry]) {
        if let Some(&i) = index.get(e) { at[i] = 0 }
    }
    let mut out = HashMap::with_capacity(read.len());
    for last in [false, true] {
        let mut changed = true;
        while changed {
            changed = false;
            for (i, b) in blocks.iter().enumerate() {
                let mut z = at[i];
                for ins in &b.ins {
                    z = zero_after(ins, z, &mut factory);
                    if last { if let Some(&read) = read.get(&ins.ip()) { out.insert(ins.ip(), After { read, zero: z }); } }
                }
                for n in &b.next {
                    if let Some(&n) = index.get(n) {
                        changed |= at[n] & !z != 0;
                        at[n] &= z;
                    }
                }
            }
        }
    }
    out
}

/// The lanes read after each instruction that names an XMM register.
fn read_after(f: &DecodedFunction) -> HashMap<u64, Lanes> {
    let mut out = HashMap::new();
    let uses = |i: &Instruction| (0..i.op_count().min(2)).any(|o| reg(i, o).is_some());
    if KEEP_ALL.load(Ordering::Relaxed) || !f.instructions.values().any(uses) { return out }
    let (entry, call) = walk(f, Others::Nothing, &mut out);
    out.clear();
    let mut odd = ODD.lock().unwrap();
    if entry & !ARGUMENTS != 0 { odd.push((f.entry, false, entry & !ARGUMENTS)) }
    if call != 0 { odd.push((f.entry, true, call)) }
    drop(odd);
    walk(f, if call == 0 { Others::Convention } else { Others::Everything }, &mut out);
    out
}

struct Block<'a> { start: u64, ins: Vec<&'a Instruction>, next: Vec<u64>, leaves: bool, before: Lanes }
fn blocks(f: &DecodedFunction) -> Vec<Block<'_>> {
    let is_start = |pc: &u64| f.block_starts.contains(pc) && f.instructions.contains_key(pc);
    let mut blocks = Vec::new();
    for &start in f.block_starts.iter().filter(|s| f.instructions.contains_key(s)) {
        let mut b = Block { start, ins: Vec::new(), next: Vec::new(), leaves: false, before: 0 };
        let mut pc = start;
        loop {
            let Some(ins) = f.instructions.get(&pc) else { b.leaves = true; break };
            if pc != start && is_start(&pc) { b.next.push(pc); break }
            b.ins.push(ins);
            pc = ins.next_ip();
            match ins.flow_control() {
                FlowControl::UnconditionalBranch => { b.next.push(ins.near_branch_target()); break }
                FlowControl::ConditionalBranch => { b.next.extend([ins.near_branch_target(), pc]); break }
                FlowControl::IndirectBranch => {
                    match f.jump_tables.get(&ins.ip()) {
                        Some(t) => b.next.extend(&t.targets),
                        None => b.leaves = true,
                    }
                    break;
                }
                FlowControl::Return => { b.leaves = true; break }
                _ => {}
            }
        }
        if !b.next.iter().all(is_start) { b.leaves = true }
        blocks.push(b);
    }
    blocks
}

/// Fills `out`. Returns the lanes read from the entry on, and those read after calls that no call can hand back.
fn walk(f: &DecodedFunction, others: Others, out: &mut HashMap<u64, Lanes>) -> (Lanes, Lanes) {
    let uses = |i: &Instruction| (0..i.op_count().min(2)).any(|o| reg(i, o).is_some());
    let mut blocks = blocks(f);
    let index: HashMap<u64, usize> = blocks.iter().enumerate().map(|(i, b)| (b.start, i)).collect();
    let mut factory = InstructionInfoFactory::new();
    let mut after_calls = 0;
    // Lanes are only ever added, so this ends.
    for last in [false, true] {
        let mut changed = true;
        while changed {
            changed = false;
            for i in (0..blocks.len()).rev() {
                let mut l = if blocks[i].leaves && others != Others::Nothing { ALL } else { 0 };
                for n in &blocks[i].next {
                    if let Some(&n) = index.get(n) { l |= blocks[n].before }
                }
                for ins in blocks[i].ins.iter().rev() {
                    if last {
                        if uses(ins) { out.insert(ins.ip(), l); }
                        if matches!(ins.flow_control(), FlowControl::Call | FlowControl::IndirectCall) { after_calls |= l & !RESULTS }
                    }
                    l = before(ins, l, others, &mut factory);
                }
                changed |= l != blocks[i].before;
                blocks[i].before = l;
            }
        }
    }
    let entry = index.get(&f.entry).map_or(0, |&i| blocks[i].before);
    (entry, after_calls)
}
