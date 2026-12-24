//! Per-thread x87 state, and the floating point functions that Rust has only in `std`.

use crate::memory::X87State;
use core::arch::asm;

const _: () = assert!(core::mem::size_of::<X87State>() <= 128 && core::mem::align_of::<X87State>() <= 16);

/// All-zero memory is a valid state; the control word is never read.
pub fn with<R>(f: impl FnOnce(&mut X87State) -> R) -> R {
    f(unsafe { &mut *(crate::host::bg3_rt_x87() as *mut X87State) })
}

pub trait Float {
    fn sqrt(self) -> f64;
    fn trunc(self) -> f64;
    fn round_ties_even(self) -> f64;
}

macro_rules! op {
    ($x:expr, $ins:literal) => {{
        let r: f64;
        unsafe { asm!(concat!($ins, " {0:d}, {1:d}"), out(vreg) r, in(vreg) $x, options(pure, nomem, nostack)) };
        r
    }};
}
impl Float for f64 {
    fn sqrt(self) -> f64 { op!(self, "fsqrt") }
    fn trunc(self) -> f64 { op!(self, "frintz") }
    fn round_ties_even(self) -> f64 { op!(self, "frintn") }
}
