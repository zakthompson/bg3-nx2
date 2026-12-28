//! Links a bundle of `bg3-aot` into the image that the console's engine loads: `link.rs`.

use std::io::Write;

fn main() {
    let args: Vec<String> = std::env::args().collect();
    if args.len() != 4 {
        eprintln!("usage: bg3-link <bundle> <folder with the game's executables> <output.nxi>");
        std::process::exit(2);
    }
    let read = |p: &str| std::fs::read(p).unwrap_or_else(|e| { eprintln!("{p}: {e}"); std::process::exit(1) });
    let elfs = ["bg3", "libOsiris.so", "libBink2x64.so"].map(|name| read(&format!("{}/{name}", args[2])));
    let (meta, code, text) = bg3jit::link::link(&read(&args[1]), [&elfs[0], &elfs[1], &elfs[2]]);
    let mut f = std::fs::File::create(&args[3]).unwrap();
    f.write_all(&meta).and_then(|_| f.write_all(&code)).unwrap();
    eprintln!("{text}");
}
