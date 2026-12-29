//! Makes the translation on the console, as `bg3-aot` and `bg3-link` do on a computer: the same image, byte for byte.
//! It has its own copy of the files that it shares with the engine; nothing goes from one to the other but the finished image.

use alloc::vec::Vec;
use bg3_translate::{aot, arm64_dynarec, link, sha256::sha256};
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
/// The game's version that everything here is made for: 4.1.1.7854485, `tools/linux-bin.sha256`. An address in `runtime/` means
/// something else in any other.
const FILES: [&str; 3] = [
    "ba6ca8d5fc5568aeb4f3cdca96759fc9dc31dd70d3341cda1d919cadcc5a899b",
    "d7aefbe34130acfd11e1fe037fbc902b40013b3f99889d72e2f964cac5d76d79",
    "9cb56aeacdd74ae7de8abaf3d36962e572f87bf16381e00a6309393ee407a896",
];
struct Done {
    _parts: (Vec<u8>, Vec<u8>),
}

/// `files`: bg3, libOsiris.so and libBink2x64.so. Returns 0 if they can't be translated completely, or something to give
/// to `bg3_rt_translate_free` once the image is written.
#[no_mangle]
pub unsafe extern "C" fn bg3_rt_translate(files: *const [File; 3], threads: usize, out: *mut Image) -> usize {
    let raw = (*files).each_ref().map(|f| core::slice::from_raw_parts(f.data, f.size));
    aot::DONE.store(0, Ordering::Relaxed);
    for (raw, sum) in raw.iter().zip(FILES) {
        if !sha256(raw).iter().enumerate().all(|(i, b)| u8::from_str_radix(&sum[2 * i..2 * i + 2], 16) == Ok(*b)) {
            crate::log(format_args!("[translate] a file of {} bytes isn't the one of the game's version that this is made for", raw.len()));
            return 0;
        }
    }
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
/// How many functions are translated; there are 376,337.
#[no_mangle]
pub extern "C" fn bg3_rt_translate_done() -> usize {
    aot::DONE.load(Ordering::Relaxed)
}
/// 1: ends a translation early, and 0: allows the next one.
#[no_mangle]
pub extern "C" fn bg3_rt_translate_stop(stop: i32) {
    aot::STOP.store(stop != 0, Ordering::Relaxed)
}
/// The translator's own number, the 8 bytes before the code in its images.
#[no_mangle]
pub extern "C" fn bg3_rt_translator() -> u64 {
    link::FINGERPRINT
}
