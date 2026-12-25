//! Lookup table, image loading and the C interface.

use crate::abi::*;
use crate::arm64_asm::Arm64Asm;
use crate::cpu::*;
use crate::memory;
use crate::nxi::*;
use crate::trampolines::*;
use alloc::vec::Vec;
use core::cell::UnsafeCell;
use core::ffi::c_void;
use core::mem::{size_of, transmute};
use core::sync::atomic::{AtomicBool, AtomicPtr, AtomicU32, AtomicU64, AtomicUsize, Ordering::*};

const SLOTS: usize = CODE_TABLE_SLOTS + CODE_TABLE_PROBE_PAD;
/// Translated code itself looks at this many slots; the rest of `CODE_TABLE_PROBE_PAD` is reached through a helper.
const FAST_PROBES: usize = 4;

struct Table(UnsafeCell<[(AtomicU64, AtomicUsize); SLOTS]>);
unsafe impl Sync for Table {}
static TABLE: Table = Table(UnsafeCell::new([const { (AtomicU64::new(0), AtomicUsize::new(0)) }; SLOTS]));

/// Entries that found no room near their place in the table. A few at most.
static OVERFLOW: [(AtomicU64, AtomicUsize); 1024] = [const { (AtomicU64::new(0), AtomicUsize::new(0)) }; 1024];
static OVERFLOW_LEN: AtomicUsize = AtomicUsize::new(0);
static INSERT_LOCK: AtomicBool = AtomicBool::new(false);
static LIVE: AtomicBool = AtomicBool::new(false);

fn slots() -> &'static [(AtomicU64, AtomicUsize); SLOTS] {
    unsafe { &*TABLE.0.get() }
}
pub fn code_table_slots_ptr() -> u64 {
    TABLE.0.get() as u64
}
fn hash(va: u64) -> usize {
    (va.wrapping_mul(CODE_TABLE_HASH_MUL) >> CODE_TABLE_HASH_SHIFT) as usize
}

fn get(va: u64) -> Option<usize> {
    let h = hash(va);
    for s in &slots()[h..h + CODE_TABLE_PROBE_PAD] {
        match s.0.load(Relaxed) {
            0 => return None,
            k if k == va => return Some(s.1.load(Acquire)).filter(|&f| f != 0),
            _ => {}
        }
    }
    OVERFLOW[..OVERFLOW_LEN.load(Acquire)].iter().find(|s| s.0.load(Relaxed) == va).map(|s| s.1.load(Acquire))
}

/// Before the game runs, an entry that is further from its place takes the slot of one that is closer, which keeps
/// every entry close. Once other threads read the table, entries stay where they are.
fn insert(mut va: u64, mut f: usize) {
    while INSERT_LOCK.compare_exchange_weak(false, true, Acquire, Relaxed).is_err() {
        core::hint::spin_loop();
    }
    let t = slots();
    let live = LIVE.load(Relaxed);
    let (mut at, mut dist) = (hash(va), 0);
    let mut placed = false;
    while dist < CODE_TABLE_PROBE_PAD {
        let s = &t[at];
        let k = s.0.load(Relaxed);
        if k == 0 || k == va {
            s.1.store(f, Release);
            s.0.store(va, Release);
            placed = true;
            break;
        }
        let theirs = at - hash(k);
        if !live && theirs < dist {
            let old = s.1.load(Relaxed);
            s.0.store(va, Relaxed);
            s.1.store(f, Relaxed);
            (va, f, dist) = (k, old, theirs);
        }
        at += 1;
        dist += 1;
    }
    if !placed {
        let n = OVERFLOW_LEN.load(Relaxed);
        if let Some(s) = OVERFLOW[..n].iter().find(|s| s.0.load(Relaxed) == va) {
            s.1.store(f, Release);
        } else if n < OVERFLOW.len() {
            OVERFLOW[n].1.store(f, Relaxed);
            OVERFLOW[n].0.store(va, Relaxed);
            OVERFLOW_LEN.store(n + 1, Release);
        } else {
            panic!("function table is full");
        }
    }
    INSERT_LOCK.store(false, Release);
}

/// Where the game's x86 code would be, and the addresses that stand for library functions. For each function that
/// translated code can branch to as it is, the 4 bytes at its address say where that is, from the start of the code
/// (see `ENTRY_MAP` in the translator). At offset 0 is the trampoline that searches the table.
static AREAS: [(AtomicU64, AtomicU64); 4] = [const { (AtomicU64::new(0), AtomicU64::new(0)) }; 4];
static AREA_COUNT: AtomicUsize = AtomicUsize::new(0);
#[no_mangle]
pub extern "C" fn bg3_rt_entry_area(from: u64, to: u64) {
    let n = AREA_COUNT.load(Relaxed);
    AREAS[n].0.store(from, Relaxed);
    AREAS[n].1.store(to, Relaxed);
    AREA_COUNT.store(n + 1, Release);
}
unsafe fn publish(va: u64, f: usize, code: usize) {
    if f & TAG_MASK == 0 && AREAS[..AREA_COUNT.load(Acquire)].iter().any(|a| a.0.load(Relaxed) <= va && va + 4 <= a.1.load(Relaxed)) {
        core::ptr::write_unaligned(va as *mut u32, (f - code) as u32);
    }
}

fn unpack(raw: usize) -> (SeNtFn64, usize) {
    (unsafe { transmute::<usize, SeNtFn64>(raw & !TAG_MASK) }, raw & TAG_MASK)
}
#[inline(always)]
pub fn nt_table_hit_global(va: u64) -> Option<(SeNtFn64, usize)> {
    get(va).map(unpack)
}
pub fn nt_fast_lookup_global(va: u64) -> Option<(SeNtFn64, usize)> {
    get(va).map(unpack)
}
/// In the translator this means "can be translated now". Nothing can, here.
pub fn is_guest_code_va(_: u64) -> bool {
    false
}

static PADS: AtomicPtr<Pad> = AtomicPtr::new(core::ptr::null_mut());
static PAD_COUNT: AtomicUsize = AtomicUsize::new(0);
#[cold]
pub fn landing_pad(va: u64) -> Option<LandingPad> {
    let pad_base = PAD_BASE + MOVED.load(Relaxed);
    let rel = u32::try_from(va.wrapping_sub(pad_base)).ok()?;
    let pads = match PADS.load(Acquire) {
        p if p.is_null() => return None,
        p => unsafe { core::slice::from_raw_parts(p, PAD_COUNT.load(Relaxed)) },
    };
    let p = pads[pads.binary_search_by_key(&rel, |p| p.va).ok()?];
    let tag = p.off & 3;
    Some(LandingPad {
        lo: pad_base + p.lo as u64,
        hi: pad_base + p.hi as u64,
        inside: tag == PAD_INSIDE,
        code: IMAGE.load(Relaxed) + (p.off & !3) as usize,
        tag: if tag == PAD_INSIDE { 0 } else { tag as usize },
    })
}
static IMAGE: AtomicUsize = AtomicUsize::new(0);
static MOVED: AtomicU64 = AtomicU64::new(0);

static RT: AtomicPtr<DynarecRuntime> = AtomicPtr::new(core::ptr::null_mut());
static ENTER: AtomicUsize = AtomicUsize::new(0);
#[inline(always)]
pub fn dynarec_enter_fn() -> Option<DynarecEnterFn> {
    match ENTER.load(Relaxed) {
        0 => None,
        p => Some(unsafe { transmute::<usize, DynarecEnterFn>(p) }),
    }
}

/// Host functions with native arguments. Each has a stub in the image that reads its address from here.
static HOST_FNS: [AtomicUsize; LATE_SLOTS] = [const { AtomicUsize::new(0) }; LATE_SLOTS];
static HOST_FN_COUNT: AtomicUsize = AtomicUsize::new(0);
static CODE_BASE: AtomicUsize = AtomicUsize::new(0);
static FN_COUNT: AtomicU32 = AtomicU32::new(0);

fn stub_of(slot: usize) -> usize {
    CODE_BASE.load(Acquire) + TRAMP_SIZE + slot * SLOT_SIZE
}

#[no_mangle]
pub unsafe extern "C" fn w64_jit_register_fast_sysv(target: u64, f: *const c_void) {
    if target == 0 || f.is_null() {
        return;
    }
    let n = HOST_FN_COUNT.load(Acquire).min(LATE_SLOTS);
    let slot = HOST_FNS[..n].iter().position(|h| h.load(Relaxed) == f as usize).unwrap_or_else(|| {
        let s = HOST_FN_COUNT.fetch_add(1, AcqRel);
        assert!(s < LATE_SLOTS, "too many host functions");
        HOST_FNS[s].store(f as usize, Release);
        s
    });
    if CODE_BASE.load(Acquire) == 0 {
        insert(target, f as usize | TAG_FAST_SYSV); // `load` replaces it with the stub.
    } else {
        insert(target, stub_of(slot));
        publish(target, stub_of(slot), CODE_BASE.load(Relaxed));
    }
}

#[no_mangle]
pub unsafe extern "C" fn w64_jit_register_direct(target: u64, f: *const c_void) {
    if target != 0 && !f.is_null() {
        assert!(f as usize & TAG_MASK == 0);
        insert(target, f as usize | TAG_C_ABI);
    }
}

/// Images are only needed for translating.
#[no_mangle]
pub extern "C" fn w64_jit_init(_: u64, _: *const u8, _: usize, _: *const c_void) -> i32 {
    0
}
#[no_mangle]
pub extern "C" fn w64_jit_add_image(_: u64, _: *const u8, _: usize) -> i32 {
    0
}

/// Prepares an image. `meta` is the file up to `code_offset`. The code has been read to `code`, and will run at `exec`
/// once the caller has made it executable. The game must be in memory with its imports resolved. Returns the number of
/// functions, or a negative number. `moved` is how much higher than in the image all addresses of the game are; the code has
/// been changed to that already.
#[no_mangle]
pub unsafe extern "C" fn bg3_rt_load(meta: *const u8, meta_len: usize, code: *mut u8, exec: usize, main_span: u64, moved: u64) -> i32 {
    if meta_len < size_of::<Header>() {
        return -1;
    }
    let h = &*(meta as *const Header);
    if h.magic != MAGIC || h.version != VERSION || h.helper_count as usize != memory::HELPER_COUNT {
        return -2;
    }
    if h.main_span != main_span {
        return -3;
    }
    let (fns, rels, imps) = (h.fn_count as usize, h.reloc_count as usize, h.import_count as usize);
    let need = size_of::<Header>() + fns * size_of::<FnEntry>() + rels * size_of::<Reloc>() + imps * size_of::<Import>() + h.pad_count as usize * size_of::<Pad>();
    if need > meta_len || meta_len as u64 != h.code_offset {
        return -4;
    }
    let p = meta.add(size_of::<Header>()) as *const FnEntry;
    let fns = core::slice::from_raw_parts(p, fns);
    let p = p.add(fns.len()) as *const Reloc;
    let rels = core::slice::from_raw_parts(p, rels);
    let imps = core::slice::from_raw_parts(p.add(rels.len()) as *const Import, imps);
    let pads = core::slice::from_raw_parts(imps.as_ptr().add(imps.len()) as *const Pad, h.pad_count as usize);
    let code = core::slice::from_raw_parts_mut(code, h.code_size as usize);
    PAD_COUNT.store(pads.len(), Relaxed);
    IMAGE.store(exec, Relaxed);
    MOVED.store(moved, Relaxed);
    PADS.store(alloc::boxed::Box::leak(pads.to_vec().into_boxed_slice()).as_mut_ptr(), Release);

    // Trampolines.
    let mut at = 0;
    let mut emit = |bytes: Vec<u8>| {
        let start = at;
        code[at..at + bytes.len()].copy_from_slice(&bytes);
        at = (at + bytes.len() + 15) & !15;
        assert!(at <= TRAMP_SIZE);
        exec + start
    };
    let direct_tail_tramp = emit(emit_tramp_direct_tail().unwrap());
    assert!(direct_tail_tramp == exec); // offset 0; for calls too, as `blr` has set the return address
    let rt = alloc::boxed::Box::new(DynarecRuntime {
        call_c_abi: emit(emit_tramp_call_c_abi().unwrap()),
        call_miss: emit(emit_tramp_call_miss().unwrap()),
        finish_direct: emit(emit_tramp_finish_direct().unwrap()),
        fn_miss: memory::se_jit_dynarec_miss as *const () as usize,
        fn_finish: memory::se_jit_finish_dynarec_call as *const () as usize,
        fn_idiv: crate::div_mul::se_jit_idiv as *const () as usize,
        idiv_tramp: emit(emit_tramp_idiv().unwrap()),
        rep_tramp: emit(emit_tramp_rep().unwrap()),
        fn_rep: memory::se_jit_rep_string as *const () as usize,
        cmpxchg16b_tramp: emit(emit_tramp_cmpxchg16b().unwrap()),
        fn_cmpxchg16b: memory::se_jit_lock_cmpxchg16b as *const () as usize,
        call_fast_sysv: emit(emit_tramp_call_fast_sysv().unwrap()),
        direct_call_tramp: emit(emit_tramp_direct_call().unwrap()),
        direct_tail_tramp,
        hash_mul: CODE_TABLE_HASH_MUL,
        table: code_table_slots_ptr(),
    });
    let rt = alloc::boxed::Box::into_raw(rt);
    let enter = emit(emit_dynarec_enter(exec as u64, rt as u64).unwrap());

    let mut stub = |off: usize, bytes: Vec<u8>| {
        assert!(bytes.len() <= SLOT_SIZE);
        code[off..off + bytes.len()].copy_from_slice(&bytes);
    };
    for (i, f) in HOST_FNS.iter().enumerate() {
        stub(TRAMP_SIZE + i * SLOT_SIZE, emit_sysv_stub(f as *const _ as u64, true));
    }
    let registered = HOST_FN_COUNT.load(Acquire).min(LATE_SLOTS);
    let stubs_at = exec + TRAMP_SIZE;
    for s in slots() {
        let f = s.1.load(Relaxed);
        if f & TAG_MASK == TAG_FAST_SYSV {
            if let Some(i) = HOST_FNS[..registered].iter().position(|h| h.load(Relaxed) == f & !TAG_MASK) {
                s.1.store(stubs_at + i * SLOT_SIZE, Relaxed);
            }
        }
    }
    for f in fns {
        insert(f.va + moved, (exec + f.off as usize) | (f.tag & !CROWDED) as usize);
    }

    // Imports: go straight to whatever the loader resolved each one to.
    let (mut to_host, mut to_game, mut slow) = (0, 0, 0);
    for i in imps {
        let target = core::ptr::read_unaligned((i.got_va + moved) as *const u64);
        let bytes = match get(target) {
            Some(f) if f & TAG_MASK == 0 && (stubs_at..stubs_at + LATE_SLOTS * SLOT_SIZE).contains(&f) => {
                to_host += 1;
                emit_sysv_stub(HOST_FNS[(f - stubs_at) / SLOT_SIZE].load(Relaxed) as u64, false)
            }
            Some(f) if f & TAG_MASK == 0 => {
                to_game += 1;
                emit_jump(f as u64, None)
            }
            Some(f) if f & TAG_MASK == TAG_C_ABI => {
                to_host += 1;
                emit_jump((f & !TAG_MASK) as u64, Some(OFF_CALL_C_ABI))
            }
            _ => {
                slow += 1;
                emit_late_import(target)
            }
        };
        stub(i.off as usize, bytes);
        insert(i.plt_va + moved, exec + i.off as usize);
    }
    for r in rels {
        let Some(a) = memory::helper_address(r.id as u16) else { return -5 };
        code[r.off as usize..][..8].copy_from_slice(&a.to_le_bytes());
    }

    let crowded: Vec<u64> = fns.iter().filter(|f| f.tag & CROWDED != 0).map(|f| f.va + moved).collect();
    for s in slots().iter().chain(&OVERFLOW) {
        let va = s.0.load(Relaxed);
        if va != 0 && !crowded.contains(&va) {
            publish(va, s.1.load(Relaxed), exec);
        }
    }

    let far = slots().iter().enumerate().filter(|(i, s)| {
        let k = s.0.load(Relaxed);
        k != 0 && i - hash(k) >= FAST_PROBES
    });
    crate::log(format_args!(
        "{} functions; imports: {to_host} host, {to_game} game, {slow} not implemented; {} slow to look up, {} overflowed",
        fns.len(), far.count(), OVERFLOW_LEN.load(Relaxed)
    ));
    RT.store(rt, Release);
    FN_COUNT.store(fns.len() as u32, Relaxed);
    LIVE.store(true, Release);
    CODE_BASE.store(exec, Release);
    ENTER.store(enter, Release);
    fns.len() as i32
}

/// A stub that calls a C function with native arguments. `emit_fast_sysv_wrapper` loads its address from a literal;
/// `indirect` makes that the address of a variable that holds it.
fn emit_sysv_stub(address: u64, indirect: bool) -> Vec<u8> {
    let mut code = emit_fast_sysv_wrapper(address as usize).unwrap();
    if indirect {
        // Make room for `ldr x16, [x16]` before the call, and move the literal's load one instruction back to match.
        const BLR_X16: [u8; 4] = 0xd63f_0200u32.to_le_bytes();
        let call = code.chunks(4).position(|w| w == BLR_X16).unwrap() * 4;
        let load = u32::from_le_bytes(code[call - 4..call].try_into().unwrap());
        assert!(load & 0xff00_001f == 0x5800_0010, "expected ldr x16, <literal>");
        let literal = (call - 4) + ((load >> 5 & 0x7ffff) * 4) as usize;
        let mut tail = Vec::from(&code[call..literal]);
        while tail.last_chunk::<4>().is_some_and(|w| *w == [0; 4] || *w == 0xd503_201fu32.to_le_bytes()) {
            tail.truncate(tail.len() - 4);
        }
        code.truncate(call - 4);
        let mut end = code.len() + 8 + tail.len();
        end = (end + 7) & !7;
        let load = 0x5800_0010 | ((end - code.len()) as u32 / 4) << 5;
        code.extend_from_slice(&load.to_le_bytes());
        code.extend_from_slice(&0xf940_0210u32.to_le_bytes());
        code.extend_from_slice(&tail);
        code.resize(end, 0);
        code.extend_from_slice(&address.to_le_bytes());
    }
    code
}

/// Goes to `f`: directly, or through one of the runtime's trampolines.
fn emit_jump(f: u64, through: Option<u32>) -> Vec<u8> {
    let mut a = Arm64Asm::new(8);
    a.ldr_lit64(RA_REG, f);
    match through {
        None => a.br(RA_REG),
        Some(t) => {
            a.ldr_uimm(T3, RT_REG, t, 8);
            a.br(T3);
        }
    }
    a.finish().unwrap()
}

/// Looks the import's target up on every call, and reports it if it still doesn't exist.
fn emit_late_import(target: u64) -> Vec<u8> {
    let mut a = Arm64Asm::new(8);
    a.ldr_lit64(T0, target);
    a.ldr_uimm(T3, RT_REG, OFF_DIRECT_TAIL_TRAMP, 8);
    a.br(T3);
    a.finish().unwrap()
}

unsafe fn run(c: *mut SeCpu, mut target: u64) -> i32 {
    loop {
        let Some((f, tag)) = nt_table_hit_global(target) else {
            if let Some(d) = (*c).dispatch {
                return d(c, target);
            }
            (*c).rip = target;
            (*c).error = SE_TARGET;
            return SE_TARGET;
        };
        let rc = memory::invoke_jit(c, target, f, tag);
        if rc != SE_TAIL_PENDING || (*c).error != SE_OK {
            return rc;
        }
        target = (*c).rip;
    }
}
#[no_mangle]
pub unsafe extern "C" fn w64_jit_call(c: *mut SeCpu, target: u64) -> i32 {
    if c.is_null() { SE_TARGET } else { run(c, target) }
}
#[no_mangle]
pub unsafe extern "C" fn w64_jit_call_raw(c: *mut SeCpu, target: u64) -> i32 {
    w64_jit_call(c, target)
}

#[no_mangle]
pub unsafe extern "C" fn w64_jit_stats(compiled: *mut u64, cached: *mut u64) {
    if !compiled.is_null() {
        *compiled = 0;
    }
    if !cached.is_null() {
        *cached = FN_COUNT.load(Relaxed) as u64;
    }
}

/// The game function that contains the code address `pc`, for crash reports.
#[no_mangle]
pub unsafe extern "C" fn w64_jit_lookup_host_pc(pc: usize, off: *mut usize) -> u64 {
    let (mut best, mut dist) = (0, 0x10_0000);
    for s in slots() {
        let p = s.1.load(Relaxed) & !TAG_MASK;
        if p != 0 && pc >= p && pc - p < dist {
            (best, dist) = (s.0.load(Relaxed), pc - p);
        }
    }
    if !off.is_null() {
        *off = if best == 0 { 0 } else { dist };
    }
    best
}

#[no_mangle]
pub unsafe extern "C" fn se_jit_unsupported(c: *mut SeCpu, pc: u64, mnemonic: u32) -> i32 {
    crate::log(format_args!("unsupported instruction {mnemonic} at {pc:#x}"));
    (*c).rip = pc;
    (*c).error = SE_TARGET;
    SE_TARGET
}
