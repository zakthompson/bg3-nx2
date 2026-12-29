// For the build scripts of the translator, for a computer and for the console: a number that changes with its source files. It goes
// into every translation, so the launcher knows when one has to be made again (runtime/src/translate.h).
fn fingerprint(src: &str) {
    const FILES: [&str; 14] = ["abi", "aot", "arm64_asm", "arm64_dynarec", "bundle", "cpu", "decoder", "jump_tables", "lanes", "link", "lower", "lower_ext", "nxi", "trampolines"];
    let mut h = 0xcbf2_9ce4_8422_2325u64; // FNV-1a
    for f in FILES {
        let path = format!("{src}/{f}.rs");
        println!("cargo:rerun-if-changed={path}");
        for b in std::fs::read(&path).unwrap() {
            h = (h ^ b as u64).wrapping_mul(0x100_0000_01b3);
        }
    }
    std::fs::write(std::env::var("OUT_DIR").unwrap() + "/fingerprint.rs", format!("pub const FINGERPRINT: u64 = 0x{h:016x};\n")).unwrap();
}
