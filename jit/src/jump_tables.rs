//! `switch` statements. Compilers for x86-64 turn them into
//!     lea base, [rip + table];  movsxd off, [base + index*4];  add off, base;  jmp off
//! with other instructions in between. The console can't translate anything while the game runs, so every case has to
//! be found on the PC.
use crate::decoder::{explore, DecodedFunction, MappedPe};
use iced_x86::{ConditionCode, FlowControl, Instruction, InstructionInfoFactory, Mnemonic, OpAccess, OpKind, Register};
#[allow(unused_imports)] // for the console, where nothing comes by itself (`console/std`)
use std::prelude::v1::*;
use std::collections::{BTreeMap, BTreeSet, HashMap, HashSet};

#[derive(Clone, Debug, PartialEq)]
pub struct JumpTable {
    /// The address of the instruction that reads the table.
    pub read: u64,
    pub targets: Vec<u64>,
    /// No comparison was found that limits it, so it may be too long.
    pub guessed: bool,
}

/// The addresses that `lea reg, [rip + x]` takes in the module's functions: where tables, among other things, begin.
pub fn referenced(pe: &MappedPe) -> Vec<u64> {
    let mut out = Vec::new();
    let mut ins = Instruction::default();
    for &(lo, hi) in &pe.pdata {
        let Some(code) = pe.slice_from(lo, (hi - lo) as usize) else { continue };
        let mut decoder = iced_x86::Decoder::with_ip(64, code, lo, iced_x86::DecoderOptions::NONE);
        while decoder.can_decode() {
            decoder.decode_out(&mut ins);
            if ins.mnemonic() == Mnemonic::Lea && ins.is_ip_rel_memory_operand() {
                out.push(ins.ip_rel_memory_address());
            }
        }
    }
    out.retain(|a| a % 4 == 0 && !pe.contains_code(*a));
    out.sort_unstable();
    out.dedup();
    out
}

/// Finds the jump tables of `f` and adds the code of their cases. Returns the jumps that read a table which couldn't
/// be worked out, and why.
///
/// `known` has tables found in other functions: a case that is translated on its own can contain a jump whose base
/// address is set in the function that it is from.
pub fn resolve(pe: &MappedPe, f: &mut DecodedFunction, referenced: &[u64], known: &dyn Fn(u64) -> Option<JumpTable>) -> Vec<(u64, &'static str)> {
    let mut unknown = BTreeMap::new();
    let is_jump = |i: &Instruction| i.flow_control() == FlowControl::IndirectBranch && i.op0_kind() == OpKind::Register;
    if !f.instructions.values().any(is_jump) {
        return Vec::new(); // nearly every function
    }
    loop {
        let flow = Flow::new(f);
        let jumps: Vec<u64> = f.instructions.values().filter(|i| is_jump(i)).map(|i| i.ip()).filter(|pc| !unknown.contains_key(pc)).collect();
        // Cases can lead back to code before a jump, so earlier results are checked against what is known now. One that
        // no longer holds stays out, or this could go on forever.
        let mut found = BTreeMap::new();
        for pc in jumps {
            let table = flow.table(pe, f, pc, referenced).or_else(|why| known(pc).ok_or(why));
            match (table, f.jump_tables.get(&pc)) {
                (Ok(t), None) => { found.insert(pc, t); }
                (Ok(t), Some(old)) if old.read == t.read && old.targets[0] == t.targets[0] => {
                    // A case can also hide the comparison. The one found before still holds.
                    found.insert(pc, if t.guessed || t.targets.len() < old.targets.len() { old.clone() } else { t });
                }
                (Err(None), None) => {}
                (Err(why), _) => { unknown.insert(pc, why.unwrap_or("no longer a switch")); }
                (Ok(_), _) => { unknown.insert(pc, "two answers"); }
            }
        }
        // Guesses come last: the code of the certain ones can turn them into certain ones, or show where they go wrong.
        let certain = found.iter().any(|(pc, t)| !t.guessed && !f.jump_tables.contains_key(pc));
        if certain {
            found.retain(|pc, t| !t.guessed || f.jump_tables.contains_key(pc));
        }
        let inside = |t: &u64| *t >= f.bound_lo && *t < f.bound_hi;
        let new: BTreeSet<u64> = found.values().flat_map(|t| &t.targets).filter(|t| inside(t) && !f.block_starts.contains(t)).copied().collect();
        let same = found == f.jump_tables;
        f.jump_tables = found;
        if same && new.is_empty() && !certain {
            break;
        }
        let new: Vec<u64> = new.into_iter().collect();
        if explore(pe, f, &new, 0).is_err() {
            unknown.extend(f.jump_tables.keys().map(|&pc| (pc, "function too large")));
            f.jump_tables.clear();
            break;
        }
    }
    if !unknown.is_empty() {
        drop_unreachable(f);
    }
    unknown.into_iter().collect()
}

/// Removes the code that only a table led to that has been given up since.
fn drop_unreachable(f: &mut DecodedFunction) {
    let mut after: HashMap<u64, Vec<u64>> = HashMap::new();
    for (to, from) in Flow::new(f).before {
        from.into_iter().for_each(|p| after.entry(p).or_default().push(to));
    }
    let mut todo = vec![f.entry];
    todo.extend(&f.landing_pads);
    let mut seen: HashSet<u64> = todo.iter().copied().collect();
    while let Some(pc) = todo.pop() {
        for &t in after.get(&pc).into_iter().flatten() {
            if seen.insert(t) {
                todo.push(t);
            }
        }
    }
    f.instructions.retain(|pc, _| seen.contains(pc));
    f.block_starts.retain(|pc| seen.contains(pc));
    f.jump_tables.retain(|pc, _| seen.contains(pc));
}

struct Flow<'a> {
    code: &'a BTreeMap<u64, Instruction>,
    /// The instructions that can run just before each one.
    before: HashMap<u64, Vec<u64>>,
    entry: u64,
}

impl<'a> Flow<'a> {
    fn new(f: &'a DecodedFunction) -> Self {
        let mut before: HashMap<u64, Vec<u64>> = HashMap::with_capacity(f.instructions.len());
        for (&pc, ins) in &f.instructions {
            let mut to = |t: u64| before.entry(t).or_default().push(pc);
            match ins.flow_control() {
                FlowControl::UnconditionalBranch => to(ins.near_branch_target()),
                FlowControl::ConditionalBranch => {
                    to(ins.near_branch_target());
                    to(ins.next_ip());
                }
                FlowControl::Return | FlowControl::Exception => {}
                FlowControl::IndirectBranch => {
                    if let Some(t) = f.jump_tables.get(&pc) {
                        t.targets.iter().collect::<BTreeSet<_>>().into_iter().for_each(|&t| to(t));
                    }
                }
                _ => to(ins.next_ip()),
            }
        }
        Flow { code: &f.instructions, before, entry: f.entry }
    }

    fn only_before(&self, pc: u64) -> Option<&'a Instruction> {
        match self.before.get(&pc).map(|v| v.as_slice()) {
            Some([p]) if pc != self.entry => self.code.get(p),
            _ => None,
        }
    }

    /// The address that `lea` puts in `reg` for use at `pc`, and where. Ways there on which `reg` comes from somewhere
    /// else, such as the stack, must hold the same: the compiler made one table for the jump that this is about. If
    /// several addresses seem possible, it's the one set last before `pc`: the others belong to earlier loops.
    fn constant(&self, reg: Register, pc: u64, depth: u32) -> Option<(u64, u64)> {
        if depth > 4 {
            return None;
        }
        let (use_at, mut best) = (pc, None);
        let (mut seen, mut todo) = (HashSet::new(), vec![pc]);
        while let Some(pc) = todo.pop() {
            for &p in self.before.get(&pc).into_iter().flatten() {
                if !seen.insert(p) {
                    continue;
                }
                let ins = &self.code[&p];
                if !writes(ins, reg) {
                    todo.push(p);
                    continue;
                }
                let whole = ins.op0_kind() == OpKind::Register && ins.op0_register() == reg;
                let v = match ins.mnemonic() {
                    Mnemonic::Lea if whole && ins.is_ip_rel_memory_operand() => Some((ins.ip_rel_memory_address(), p)),
                    Mnemonic::Mov if whole && ins.op1_kind() == OpKind::Register => self.constant(ins.op1_register(), p, depth + 1),
                    _ => None,
                };
                let order = |v: &(u64, u64)| (v.1 < use_at, v.1);
                best = best.into_iter().chain(v).max_by_key(order);
            }
        }
        best
    }

    /// The error says why a table couldn't be worked out. None: it is no `switch`.
    fn table(&self, pe: &MappedPe, f: &DecodedFunction, jump: u64, referenced: &[u64]) -> Result<JumpTable, Option<&'static str>> {
        let (mut target, mut pc) = (self.code[&jump].op0_register(), jump);
        // The address can be worked out far from the jump: once before a loop, for instance, that jumps in every round.
        let mut copies = 0;
        let (a, b) = loop {
            copies += 1;
            if copies > 8 {
                return Err(None);
            }
            let set = self.set_by(target, pc);
            let sum = |pc: &u64| {
                let ins = &self.code[pc];
                let whole = ins.op0_kind() == OpKind::Register && ins.op0_register() == target;
                match ins.mnemonic() {
                    Mnemonic::Add if whole && ins.op1_kind() == OpKind::Register => Some((target, ins.op1_register())),
                    Mnemonic::Lea if whole && ins.memory_index_scale() == 1 && ins.memory_displacement64() == 0
                        && ins.memory_index() != Register::None => Some((ins.memory_base(), ins.memory_index())),
                    _ => None,
                }
            };
            match set[..] {
                [at] => {
                    pc = at;
                    if let Some(two) = sum(&at) {
                        break two;
                    }
                    let ins = &self.code[&at];
                    if ins.mnemonic() != Mnemonic::Mov || ins.op0_register() != target || ins.op1_kind() != OpKind::Register || ins.op1_register() == target {
                        return Err(None);
                    }
                    target = ins.op1_register();
                }
                _ => return Err(set.iter().any(|pc| sum(pc).is_some()).then_some("worked out in several places")),
            }
        };
        for _ in 0..24 {
            let ins = self.only_before(pc).ok_or(Some("several ways into it"))?;
            if matches!(ins.flow_control(), FlowControl::Call | FlowControl::IndirectCall) {
                return Err(Some("a call inside"));
            }
            pc = ins.ip();
            let to = if ins.op0_kind() == OpKind::Register { ins.op0_register() } else { Register::None };
            let other = if to == a { b } else { a };
            if ins.mnemonic() == Mnemonic::Movsxd && (to == a || to == b) && ins.op1_kind() == OpKind::Memory {
                if ins.memory_index_scale() != 4 || !ins.memory_index().is_gpr64() || ins.memory_displacement64() != 0 {
                    return Err(Some("another form of read"));
                }
                // `other` can't change between here and the addition: that would have ended the search.
                let base = self.constant(ins.memory_base(), pc, 0).ok_or(Some("base not constant"))?.0;
                if self.constant(other, pc, 0).map(|c| c.0) != Some(base) {
                    return Err(Some("adds something else"));
                }
                let count = self.count(ins.memory_index(), pc, &mut HashSet::new()).filter(|&n| n > 0);
                if let Some(targets) = count.and_then(|_| read(pe, f, base, count, referenced)) {
                    return Ok(JumpTable { read: pc, targets, guessed: false });
                }
                let targets = read(pe, f, base, None, referenced).ok_or(Some("entries that aren't code"))?;
                return Ok(JumpTable { read: pc, targets, guessed: true });
            }
            if writes(ins, a) || writes(ins, b) {
                return Err(Some("changed after the read"));
            }
        }
        Err(Some("no read found"))
    }

    /// The instructions that can have set `reg` last before `pc`. None of them if it can be from outside the function.
    fn set_by(&self, reg: Register, pc: u64) -> Vec<u64> {
        let (mut seen, mut todo, mut out) = (HashSet::new(), vec![pc], Vec::new());
        while let Some(pc) = todo.pop() {
            if pc == self.entry {
                return Vec::new();
            }
            for &p in self.before.get(&pc).into_iter().flatten() {
                if seen.insert(p) {
                    if writes(&self.code[&p], reg) { out.push(p) } else { todo.push(p) }
                }
            }
        }
        out
    }

    /// How many values `reg` can have at `pc`, going by the comparisons and masks on every way there. 0: no way there
    /// that wasn't `seen` before.
    fn count(&self, mut reg: Register, mut pc: u64, seen: &mut HashSet<(u64, Register)>) -> Option<u64> {
        loop {
            if pc == self.entry || seen.len() > 400 {
                return None;
            }
            if !seen.insert((pc, reg)) {
                return Some(0);
            }
            let before = self.before.get(&pc)?;
            let [p] = before[..] else {
                let mut most = 0;
                for &p in before {
                    most = most.max(match self.step(reg, p, pc) {
                        Step::Limit(n) => n,
                        Step::On(r) => self.count(r, p, seen)?,
                        Step::Unknown => return None,
                    });
                }
                return Some(most);
            };
            match self.step(reg, p, pc) {
                Step::Limit(n) => return Some(n),
                Step::On(r) => reg = r,
                Step::Unknown => return None,
            }
            pc = p;
        }
    }

    /// What the instruction at `p`, on its way to `to`, says about `reg`.
    fn step(&self, reg: Register, p: u64, to: u64) -> Step {
        let ins = &self.code[&p];
        if ins.flow_control() == FlowControl::ConditionalBranch {
            let taken = ins.near_branch_target() == to;
            let extra = match (ins.condition_code(), taken) {
                (ConditionCode::a, false) | (ConditionCode::be, true) => 1,
                (ConditionCode::ae, false) | (ConditionCode::b, true) => 0,
                _ => return Step::On(reg),
            };
            // The comparison itself, unless the register changed since.
            let mut at = p;
            for _ in 0..12 {
                let Some(cmp) = self.only_before(at) else { break };
                at = cmp.ip();
                if cmp.rflags_modified() != 0 {
                    if cmp.mnemonic() == Mnemonic::Cmp && cmp.op0_kind() == OpKind::Register
                        && cmp.op0_register().full_register() == reg && is_immediate(cmp.op1_kind()) {
                        return Step::Limit((cmp.immediate(1) & 0xffff_ffff) + extra);
                    }
                    break;
                }
                if writes(cmp, reg) {
                    break;
                }
            }
            return Step::On(reg);
        }
        if !writes(ins, reg) {
            return Step::On(reg);
        }
        if matches!(ins.flow_control(), FlowControl::Call | FlowControl::IndirectCall) && reg != Register::RAX {
            return Step::Limit(0); // it doesn't come back (see `constant`)
        }
        if ins.op0_kind() != OpKind::Register {
            return Step::Unknown;
        }
        match ins.mnemonic() {
            Mnemonic::And if is_immediate(ins.op1_kind()) && ins.op0_register().size() >= 4 && ins.immediate(1) < 4096 => {
                Step::Limit(ins.immediate(1) + 1)
            }
            Mnemonic::Mov | Mnemonic::Movzx | Mnemonic::Movsxd if ins.op1_kind() == OpKind::Register && ins.op0_register().size() >= 4 => {
                Step::On(ins.op1_register().full_register())
            }
            _ => Step::Unknown,
        }
    }
}

enum Step {
    Limit(u64),
    On(Register),
    Unknown,
}

fn is_immediate(k: OpKind) -> bool {
    matches!(k, OpKind::Immediate8 | OpKind::Immediate32 | OpKind::Immediate8to32 | OpKind::Immediate8to64 | OpKind::Immediate32to64 | OpKind::Immediate16 | OpKind::Immediate8to16)
}

/// Whether `ins` can change the 64-bit register `reg`. A call keeps the ones the System V ABI says it must.
fn writes(ins: &Instruction, reg: Register) -> bool {
    if matches!(ins.flow_control(), FlowControl::Call | FlowControl::IndirectCall) {
        return !matches!(reg, Register::RBX | Register::RBP | Register::RSP | Register::R12 | Register::R13 | Register::R14 | Register::R15);
    }
    InstructionInfoFactory::new().info(ins).used_registers().iter().any(|u| {
        u.register().full_register() == reg
            && matches!(u.access(), OpAccess::Write | OpAccess::CondWrite | OpAccess::ReadWrite | OpAccess::ReadCondWrite)
    })
}

/// The cases of the table at `base`. Without a count, takes entries up to the next address that the code refers to, as
/// long as they lead to what can be an instruction of the function.
fn read(pe: &MappedPe, f: &DecodedFunction, base: u64, count: Option<u64>, referenced: &[u64]) -> Option<Vec<u64>> {
    const MOST: u64 = 4096;
    if count.is_some_and(|n| n > MOST) {
        return None;
    }
    let next = referenced.get(referenced.partition_point(|&a| a <= base)).map_or(MOST, |a| ((a - base) / 4).min(MOST));
    let possible = |t: u64| {
        // The very end stands for cases that the compiler knows can't happen.
        t == f.bound_hi || t >= f.bound_lo && t < f.bound_hi
            && f.instructions.range(..t).next_back().is_none_or(|(_, i)| i.next_ip() <= t || f.instructions.contains_key(&t))
    };
    let mut out = Vec::new();
    for i in 0..count.unwrap_or(next) {
        let b = pe.slice_from(base + i * 4, 4).filter(|b| b.len() == 4);
        let t = b.map(|b| base.wrapping_add(i32::from_le_bytes(b.try_into().unwrap()) as i64 as u64));
        match (t, count) {
            (Some(t), Some(_)) if pe.contains_code(t) => out.push(t),
            (_, Some(_)) => return None,
            (Some(t), None) if possible(t) => out.push(t),
            _ => break,
        }
    }
    (!out.is_empty()).then_some(out)
}
