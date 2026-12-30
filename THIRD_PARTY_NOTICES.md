# Third-Party Notices

This project is an independent, clean-room on-device runtime and launcher for running your own legally acquired Linux / Steam Deck copy of *Baldur's Gate 3* on Android (`arm64-v8a`, Vulkan 1.3).

No copyrighted game binaries, shaders, scripts, textures, audio, or other game assets are included in this repository or its release APKs.

## Open-Source Components

- **Cranelift (`cranelift-codegen`, `cranelift-frontend`, `cranelift-module`, `cranelift-jit`, `cranelift-object`)** — Apache-2.0 WITH LLVM-exception (Bytecode Alliance).
- **iced-x86** — MIT License (0xd4d).
- **object / gimli / libc** — Apache-2.0 / MIT.
- **Android NDK / AAudio / Vulkan Headers** — Apache-2.0.

## Trademarks

*Baldur's Gate 3* and Larian Studios are trademarks of Larian Studios / Wizards of the Coast LLC. This project is unaffiliated with and not endorsed by Larian Studios or Wizards of the Coast.

- **libadrenotools** (`https://github.com/bylaws/libadrenotools`) — BSD-2-Clause License (optional custom Vulkan driver loader with automatic fallback to System Vulkan).
- **Mesa Turnip (`libvulkan_turnip.so`, v26.0.0-R8)** (`https://gitlab.freedesktop.org/mesa/mesa`, packaged via `https://github.com/K11MCH1/AdrenoToolsDrivers`) — MIT License (bundled Adreno 6xx/7xx Vulkan 1.4 driver, auto-selected on Adreno 6xx and legacy Vulkan <1.3 Adreno 7xx with automatic fallback to System Vulkan).

## Switch 2

- **`baldurs-gate-3-android`** by zwaetschge — MIT. This project is a fork of it.
- Console programs link **libounce** and **libnx** (ISC), **OunceVK / Mesa NVK** (MIT) and **libkaihen** (ISC) from the ounce-devkit, and **curl** and **zlib** (their own permissive licences) from devkitPro. They are not included in this repository.
- The launcher links **borealis** (Apache-2.0) with **Yoga**, **Tweeny**, **{fmt}**, **libpulsar**, **libromfs** (MIT) and **NanoVG** (zlib), and **SDL 3** (zlib). They are not included in this repository either; a release has their licence texts in `switch/bg3-nx2/licences`.
- If their sources are there when it is built (`tools/get_upscalers.sh`), the game program links **Arm Accuracy Super Resolution** (Arm Limited, with parts by Advanced Micro Devices) and the upscaler of **AMD FidelityFX Super Resolution 3.1** from the FidelityFX SDK 1.1.4 (Advanced Micro Devices, Inc.) — both MIT. They are not included in this repository; a release has their licence texts.
- **QR Code generator library** (`launcher/qrcodegen`) by Project Nayuki — MIT.
- **LZMA SDK** (`launcher/lzma`, from 7-Zip 24.09) by Igor Pavlov — public domain. Only the decoder.
- **Zstandard** (`launcher/zstd`, 1.5.7) by Meta Platforms, Inc. — BSD-3-Clause, see `launcher/zstd/LICENSE`. Only the decoder, put into one file with its own script.
