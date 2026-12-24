# Contributing

- **Never commit anything from the game or made from it:** executables, `.pak` files, translated code, saves. The
  `.gitignore` covers the usual names, but check what you add.
- **Mind the licence.** This project is MIT. Several other Switch 2 ports are GPL or LGPL: learn from them, but don't
  copy their code here.
- **System calls:** kaiHEN allows homebrew only some of them, and ends the program without a message on any other. Use
  libounce's functions instead of raw calls.
- **Speed claims need numbers:** before and after, on the same scene or test, saying which device.
- Translator changes: run `tools/test_jit.sh`. If the generated code changes, raise `CACHE_VERSION` in
  `jit/src/cache.rs`.
- Record choices between approaches in `docs/decisions/`.
