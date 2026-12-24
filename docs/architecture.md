# How it works

```
on the computer    bg3, libOsiris.so, libBink2x64.so (x86-64)  ->  bg3-aot  ->  bundle of ARM64 code
on the console     loader + bundle + runtime  ->  the game's code runs, and its library calls go to the runtime
```

| Folder | Contents |
|---|---|
| `jit/` | The translator, in Rust. `bg3-aot` translates whole programs in advance |
| `runtime/` | Loads the game's Linux executables and stands in for the libraries they use |
| `platform/switch2/` | Code for the console |
| `android/`, `docker/` | The original Android app and its build |
| `tools/` | Scripts for building, testing and fetching the game's files |

## Translated code

Every x86-64 register has a fixed ARM64 register, so translated functions pass values between each other directly.

| ARM64 | Holds |
|---|---|
| `x0`-`x15` | The 16 general x86-64 registers |
| `v0`-`v15` | The 16 XMM registers |
| `x19` | State of the current game thread (`SeCpu`) |
| `x20` | Table used to look up the target of an indirect call |
| `x21` | The game's thread-local storage base |
| `x26` | Table of runtime helper functions |
| `x18` | Never used |

x86-64 guarantees more about the order in which threads see each other's memory writes than ARM64 does. The translator
adds the stronger ordering only to functions that use atomic instructions.

The code expects the game at fixed addresses: `0x140000000` for `bg3`, `0x150000000` for `libOsiris` and `0x158000000`
for `libBink2`.

## Library calls

Each function the game imports gets a small stub that enters the runtime: C library, threads, SDL2, audio or Vulkan.
Vulkan calls go on to the console's driver.
