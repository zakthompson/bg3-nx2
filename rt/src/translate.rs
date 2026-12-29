//! Makes the translation on the console, as `bg3-aot` and `bg3-link` do on a computer: the same image, byte for byte.
//! It has its own copy of the files that it shares with the engine; nothing goes from one to the other but the finished image.

use alloc::vec::Vec;
use bg3_translate::{aot, arm64_dynarec, link};
use core::sync::atomic::Ordering;

#[repr(C)]
pub struct File {
    data: *const u8,
    size: usize,
}
#[repr(C)]
pub struct Image {
    /// To be written one after the other.
    part: [File; 2],
}
struct Done {
    _parts: (Vec<u8>, Vec<u8>),
}

/// `files`: bg3, libOsiris.so and libBink2x64.so. Returns 0 if they can't be translated completely, or something to give
/// to `bg3_rt_translate_free` once the image is written.
#[no_mangle]
pub unsafe extern "C" fn bg3_rt_translate(files: *const [File; 3], threads: usize, out: *mut Image) -> usize {
    let raw = (*files).each_ref().map(|f| core::slice::from_raw_parts(f.data, f.size));
    let mut modules = Vec::new();
    for (name, raw, base) in [("bg3", raw[0], aot::BG3_BASE), ("libOsiris.so", raw[1], aot::OSIRIS_BASE), ("libBink2x64.so", raw[2], aot::BINK_BASE)] {
        match aot::map_elf64(name, raw, base) {
            Ok(m) => modules.push(m),
            Err(e) => {
                crate::log(format_args!("[translate] {e}"));
                return 0;
            }
        }
    }
    arm64_dynarec::ENTRY_MAP.store(true, Ordering::Relaxed);
    let mut bundle = Vec::new();
    if bundle.try_reserve(288 << 20).is_err() {
        crate::log(format_args!("[translate] not enough memory"));
        return 0;
    }
    let bundle = match aot::compile_modules_aot(&modules, bundle, true, true, threads) {
        Ok((b, st)) => {
            crate::log(format_args!("[translate] {} of {} functions", st.compiled_dynarec + st.compiled_cranelift, st.total_candidates));
            if st.compiled_dynarec + st.compiled_cranelift != st.total_candidates {
                return 0;
            }
            b
        }
        Err(e) => {
            crate::log(format_args!("[translate] {e}"));
            return 0;
        }
    };
    drop(modules);
    let (meta, code, text) = link::link(&bundle, raw);
    crate::log(format_args!("{text}"));
    (*out).part = [&meta, &code].map(|v| File { data: v.as_ptr(), size: v.len() });
    alloc::boxed::Box::into_raw(alloc::boxed::Box::new(Done { _parts: (meta, code) })) as usize
}
#[no_mangle]
pub unsafe extern "C" fn bg3_rt_translate_free(done: usize) {
    if done != 0 {
        drop(alloc::boxed::Box::from_raw(done as *mut Done));
    }
}
