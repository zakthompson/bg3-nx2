//! The console's engine: loads a linked image (`jit/src/nxi.rs`) and runs its code. It has the C interface of the
//! translator (`w64_jit_*` in `runtime/include/bg3_cpu.h`), so the runtime doesn't know which one it is linked with.
//!
//! The helpers that translated code calls are the translator's own source files.

#![no_std]

extern crate alloc;

#[path = "../../jit/src/abi.rs"]
pub mod abi;
#[path = "../../jit/src/arm64_asm.rs"]
pub mod arm64_asm;
#[path = "../../jit/src/cpu.rs"]
pub mod cpu;
#[path = "../../jit/src/div_mul.rs"]
pub mod div_mul;
#[path = "../../jit/src/memory.rs"]
pub mod memory;
#[path = "../../jit/src/nxi.rs"]
pub mod nxi;
#[path = "../../jit/src/trampolines.rs"]
pub mod trampolines;

mod engine;
mod translate;
mod x87_env;

pub use engine::{code_table_slots_ptr, is_guest_code_va, nt_fast_lookup_global, nt_table_hit_global, landing_pad};

/// The names `memory.rs` knows these by in the translator.
pub mod arena {
    pub use crate::abi::*;
}
pub mod arm64_dynarec {
    pub use crate::engine::dynarec_enter_fn;
}
pub mod lower {
    pub use crate::div_mul::{se_jit_idiv, se_jit_mul128};
    pub use crate::engine::se_jit_unsupported;
}

/// What the C side provides.
mod host {
    use core::ffi::c_void;
    extern "C" {
        pub fn bg3_rt_alloc(size: usize, align: usize) -> *mut c_void;
        pub fn bg3_rt_free(p: *mut c_void);
        pub fn bg3_rt_log(text: *const u8, len: usize);
        pub fn bg3_rt_abort() -> !;
        /// The calling thread's x87 state: `memory::X87State`, zeroed at first. At least 128 bytes.
        pub fn bg3_rt_x87() -> *mut c_void;
    }
}

struct Heap;
unsafe impl core::alloc::GlobalAlloc for Heap {
    unsafe fn alloc(&self, l: core::alloc::Layout) -> *mut u8 {
        host::bg3_rt_alloc(l.size(), l.align()) as *mut u8
    }
    unsafe fn dealloc(&self, p: *mut u8, _: core::alloc::Layout) {
        host::bg3_rt_free(p as *mut _)
    }
}
#[global_allocator]
static HEAP: Heap = Heap;

pub(crate) fn log(args: core::fmt::Arguments) {
    let s = alloc::fmt::format(args);
    unsafe { host::bg3_rt_log(s.as_ptr(), s.len()) }
}

#[panic_handler]
fn panic(info: &core::panic::PanicInfo) -> ! {
    log(format_args!("panic: {info}"));
    unsafe { host::bg3_rt_abort() }
}
