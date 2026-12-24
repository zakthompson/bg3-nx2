//! Where the translator on a computer keeps each thread's x87 state. The console engine has its own version.

use crate::memory::X87State;
use core::cell::RefCell;

std::thread_local! {
    static X87: RefCell<X87State> = const { RefCell::new(X87State::new()) };
}

pub fn with<R>(f: impl FnOnce(&mut X87State) -> R) -> R {
    X87.with(|s| f(&mut s.borrow_mut()))
}
