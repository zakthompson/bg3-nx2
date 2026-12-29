//! Constants that translated code has built in, shared with the console engine (`rt/`).

pub const CODE_TABLE_SLOTS: usize = 1 << CODE_TABLE_BITS; // 16 MiB. The game's 375,599 functions fill 36%; 2^19 would push 10,587 of them into the locked fallback map
const CODE_TABLE_BITS: u32 = 20;
pub const CODE_TABLE_MASK: usize = CODE_TABLE_SLOTS - 1;
pub const CODE_TABLE_HASH_MUL: u64 = 0x9E37_79B9_7F4A_7C15;
pub const CODE_TABLE_HASH_SHIFT: u32 = 64 - CODE_TABLE_BITS;
/// Where the search for the function at this address begins.
#[inline(always)]
pub fn code_table_hash(target: u64) -> usize {
    ((target.wrapping_mul(CODE_TABLE_HASH_MUL)) >> CODE_TABLE_HASH_SHIFT) as usize & CODE_TABLE_MASK
}
/// Extra trailing linear-probe slots so `slots[h + 0..8]` NEVER wraps or bounds-faults in ARM64 inline probe!
pub const CODE_TABLE_PROBE_PAD: usize = 8;

/// Low-bit pointer tags stored in `CodeTable` slots (`fn_ptr` is always >= 4-byte aligned):
/// - `0`: Direct AArch64 Register-Pinned Dynarec function (no EH)
/// - `TAG_EH (1)`: Cranelift function with `.pdata` EH handler (dispatched via `EH_CALL_HOOK`)
/// - `TAG_C_ABI (2)`: Standard C-ABI function (`extern "C" fn(*mut SeCpu) -> i32`: Cranelift or C shim)
/// - `TAG_FAST_SYSV (3)`: Zero-spill native SysV integer C function (`extern "C" fn(u64..u64) -> u64`)
pub const TAG_EH: usize = 1;
pub const TAG_C_ABI: usize = 2;
pub const TAG_FAST_SYSV: usize = 3;
pub const TAG_MASK: usize = 3;

/// An exception handler that the game's unwinder can jump to, and the function `lo..hi` whose calls it covers.
pub struct LandingPad {
    pub lo: u64,
    pub hi: u64,
    /// Inside the function's own code, to be entered with its host frame in place. Otherwise it is a function by itself.
    pub inside: bool,
    pub code: usize,
    pub tag: usize,
}

/// Stable helper IDs for position-independent relocatable machine code (`cache.rs`).
#[repr(u16)]
#[derive(Copy, Clone, Debug, PartialEq, Eq)]
pub enum HelperId {
    LoadU64 = 0,
    StoreU64 = 1,
    LoadXmm = 2,
    StoreXmm = 3,
    CallGuest = 4,
    TailGuest = 5,
    CallNtGuest = 6,
    TailNtGuest = 7,
    Cpuid = 8,
    Xgetbv = 9,
    Poll = 10,
    PollNt = 11,
    LockCmpxchg = 12,
    LockXadd = 13,
    LockRmw = 14,
    LockCmpxchg16b = 15,
    Idiv = 16,
    Mul128 = 17,
    RepString = 18,
    X87Op = 19,
    Unsupported = 20,
    CallNtDirect = 21,
    Syscall = 22,
    CodeTableSlots = 23,
    FinishDirectCall = 24,
}

pub const HELPER_COUNT: usize = 25;
