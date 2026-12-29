//! What the translator uses of Rust's standard library, on top of `core`, `alloc` and a few functions of the console's program.
//! It takes the name `std` there, so the translator's source files are the same for a computer and for the console.
//! Whoever uses it has to provide the memory allocator and the panic handler (`rt/`).

#![no_std]
extern crate alloc;

pub use alloc::{format, slice, vec};
pub use core::{ffi, mem, ptr};

/// What the C side provides.
pub mod host {
    use core::ffi::c_void;
    extern "C" {
        pub fn bg3_rt_log(text: *const u8, len: usize);
        /// Lets another thread run.
        pub fn bg3_rt_yield();
        /// Runs `f(to, 0)` to `f(to, n - 1)`, each in a thread of its own, and waits for all of them.
        pub fn bg3_rt_threads(n: usize, f: extern "C" fn(*mut c_void, usize), to: *mut c_void);
    }
    pub fn log(args: core::fmt::Arguments) {
        let s = alloc::fmt::format(args);
        unsafe { bg3_rt_log(s.as_ptr(), s.len()) }
    }
}
#[macro_export]
macro_rules! eprintln { ($($t:tt)*) => { $crate::host::log(core::format_args!($($t)*)) } }

pub mod prelude {
    pub mod v1 {
        pub use alloc::borrow::ToOwned;
        pub use alloc::boxed::Box;
        pub use alloc::string::{String, ToString};
        pub use alloc::vec::Vec;
        pub use alloc::{format, vec};
        pub use crate::eprintln;
    }
}

pub mod collections {
    pub use alloc::collections::{btree_map, BTreeMap, BTreeSet, VecDeque};
    pub use hashbrown::{hash_map, HashMap, HashSet};
}

/// There are no environment variables.
pub mod env {
    pub fn var(_: &str) -> Result<alloc::string::String, ()> {
        Err(())
    }
    pub fn var_os(_: &str) -> Option<alloc::string::String> {
        None
    }
}

pub mod io {
    pub type Error = &'static str;
    pub type Result<T> = core::result::Result<T, Error>;
    pub trait Write {
        fn write_all(&mut self, b: &[u8]) -> Result<()>;
        fn flush(&mut self) -> Result<()> {
            Ok(())
        }
    }
    impl Write for alloc::vec::Vec<u8> {
        fn write_all(&mut self, b: &[u8]) -> Result<()> {
            self.try_reserve(b.len()).map_err(|_| "not enough memory")?;
            self.extend_from_slice(b);
            Ok(())
        }
    }
}

/// A panic ends the program here, so nothing is ever caught.
pub mod panic {
    pub struct AssertUnwindSafe<T>(pub T);
    pub fn catch_unwind<R, F: FnOnce() -> R>(f: AssertUnwindSafe<F>) -> Result<R, ()> {
        Ok((f.0)())
    }
}

pub mod sync {
    pub use alloc::sync::Arc;
    pub use core::sync::atomic;
    use atomic::{AtomicBool, AtomicU8, Ordering};
    use core::cell::UnsafeCell;
    use core::ops::{Deref, DerefMut};

    fn wait(tries: &mut u32) {
        *tries += 1;
        if *tries < 64 { core::hint::spin_loop() } else { unsafe { crate::host::bg3_rt_yield() } }
    }

    /// For short waits. Nothing poisons it, as a panic ends the program.
    #[derive(Default)]
    pub struct Mutex<T: ?Sized> {
        held: AtomicBool,
        value: UnsafeCell<T>,
    }
    unsafe impl<T: ?Sized + Send> Send for Mutex<T> {}
    unsafe impl<T: ?Sized + Send> Sync for Mutex<T> {}
    pub struct MutexGuard<'a, T: ?Sized>(&'a Mutex<T>);
    // Without this it could be handed to another thread by its T alone.
    unsafe impl<T: ?Sized + Sync> Sync for MutexGuard<'_, T> {}
    impl<T> Mutex<T> {
        pub const fn new(value: T) -> Self {
            Mutex { held: AtomicBool::new(false), value: UnsafeCell::new(value) }
        }
        pub fn into_inner(self) -> Result<T, core::convert::Infallible> {
            Ok(self.value.into_inner())
        }
    }
    impl<T: ?Sized> Mutex<T> {
        pub fn lock(&self) -> Result<MutexGuard<'_, T>, core::convert::Infallible> {
            let mut tries = 0;
            while self.held.swap(true, Ordering::Acquire) {
                while self.held.load(Ordering::Relaxed) {
                    wait(&mut tries);
                }
            }
            Ok(MutexGuard(self))
        }
    }
    impl<T: ?Sized> Deref for MutexGuard<'_, T> {
        type Target = T;
        fn deref(&self) -> &T {
            unsafe { &*self.0.value.get() }
        }
    }
    impl<T: ?Sized> DerefMut for MutexGuard<'_, T> {
        fn deref_mut(&mut self) -> &mut T {
            unsafe { &mut *self.0.value.get() }
        }
    }
    impl<T: ?Sized> Drop for MutexGuard<'_, T> {
        fn drop(&mut self) {
            self.0.held.store(false, Ordering::Release);
        }
    }

    /// Only for values that are never dropped (statics).
    pub struct OnceLock<T> {
        state: AtomicU8, // 0: empty, 1: being made, 2: there
        value: UnsafeCell<Option<T>>,
    }
    unsafe impl<T: Send> Send for OnceLock<T> {}
    unsafe impl<T: Send + Sync> Sync for OnceLock<T> {}
    impl<T> OnceLock<T> {
        #[allow(clippy::new_without_default)]
        pub const fn new() -> Self {
            OnceLock { state: AtomicU8::new(0), value: UnsafeCell::new(None) }
        }
        pub fn get(&self) -> Option<&T> {
            if self.state.load(Ordering::Acquire) == 2 { unsafe { (*self.value.get()).as_ref() } } else { None }
        }
        pub fn get_or_init(&self, make: impl FnOnce() -> T) -> &T {
            if self.state.compare_exchange(0, 1, Ordering::Acquire, Ordering::Acquire).is_ok() {
                unsafe { *self.value.get() = Some(make()) };
                self.state.store(2, Ordering::Release);
            }
            let mut tries = 0;
            loop {
                if let Some(v) = self.get() {
                    return v;
                }
                wait(&mut tries);
            }
        }
    }
}

pub mod thread {
    use alloc::boxed::Box;
    use alloc::vec::Vec;
    use core::cell::RefCell;
    use core::ffi::c_void;

    type Job<'a> = Box<dyn FnOnce() + Send + 'a>;
    pub struct Scope<'a>(RefCell<Vec<crate::sync::Mutex<Option<Job<'a>>>>>);
    impl<'a> Scope<'a> {
        pub fn spawn(&self, f: impl FnOnce() + Send + 'a) {
            self.0.borrow_mut().push(crate::sync::Mutex::new(Some(Box::new(f))));
        }
    }
    /// Unlike in `std`, the threads begin only when `f` has returned.
    pub fn scope<'a>(f: impl FnOnce(&Scope<'a>)) {
        let s = Scope(RefCell::new(Vec::new()));
        f(&s);
        let jobs = s.0.into_inner();
        extern "C" fn run(jobs: *mut c_void, i: usize) {
            // Sound: `bg3_rt_threads` returns only when all are done, and each takes its own.
            let jobs = unsafe { &*(jobs as *const Vec<crate::sync::Mutex<Option<Job<'static>>>>) };
            let job = jobs[i].lock().unwrap().take();
            if let Some(job) = job {
                job()
            }
        }
        unsafe { crate::host::bg3_rt_threads(jobs.len(), run, &jobs as *const _ as *mut c_void) }
    }
}
