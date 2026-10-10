# Pico 2 + FreeRTOS Starter

Minimal starter project for Raspberry Pi Pico 2 (RP2350, ARM mode) using:

- Pico SDK (via CMake)
- FreeRTOS Kernel (as submodule)
- Ninja + ARM GNU toolchain workflow

This repository is structured to be easy to build locally and easy to publish to GitHub.

## Target

- Board: Raspberry Pi Pico 2
- MCU: RP2350
- RTOS: FreeRTOS

## Prerequisites

- CMake 3.20+
- Ninja
- ARM GNU toolchain (`arm-none-eabi`)
- Git
- VS Code extension: `raspberry-pi.raspberry-pi-pico` (recommended on Windows)

## Windows Tooling Setup

Set the local Pico tooling path:

```powershell
$env:PICO_DEV_PATH = "$env:USERPROFILE/.sdk-pico"
```

Set it permanently (optional):

```powershell
[Environment]::SetEnvironmentVariable("PICO_DEV_PATH", "$env:USERPROFILE/.sdk-pico", "User")
```

If your debug profile uses J-Link, ensure this exists:

```powershell
Test-Path "$env:PICO_DEV_PATH/JLink/JLinkGDBServerCL.exe"
```

## Build

Initialize submodules:

```bash
git submodule update --init --recursive
```

Configure:

```bash
cmake -S . -B build/Debug -G Ninja -DCMAKE_BUILD_TYPE=Debug
```

Build:

```bash
cmake --build build/Debug
```

Output files are generated in `build/Debug` (for example `.elf` and `.uf2`).

## Flashing

- UF2: hold BOOTSEL while plugging in USB, then copy the generated `.uf2`.
- SWD: use your normal debug probe flow with the generated `.elf`.

## Publish To GitHub

Use this checklist before first push.

1. Verify generated files are ignored:

```bash
git status
```

`build/` should not be staged (this repo already ignores it in `.gitignore`).

2. Ensure submodule state is valid:

```bash
git submodule status
```

3. Commit your changes:

```bash
git add .
git commit -m "Initial Pico2 FreeRTOS project"
```

4. Add GitHub remote and push:

```bash
git remote add origin https://github.com/<your-user>/<your-repo>.git
git push -u origin master
```

If your remote uses `main` instead of `master`, run:

```bash
git branch -M main
git push -u origin main
```

## Common Push Issues

Large file rejected:

```bash
git rm -r --cached build
git commit -m "Remove build artifacts from index"
git push
```

Push rejected (non-fast-forward):

```bash
git pull --rebase origin <branch-name>
git push
```

Wrong cached CMake paths after moving project folder:

```powershell
Remove-Item -Recurse -Force .\build\Debug
cmake -S . -B build/Debug -G Ninja -DCMAKE_BUILD_TYPE=Debug
```

## Project Layout

- `src/`: application code
- `lib/`: local support code and FreeRTOS config
- `FreeRTOS/`: FreeRTOS Kernel submodule
- `SEGGER_RTT/` and `SEGGER_SystemView/`: tracing/instrumentation sources

## References

- Pico SDK: https://github.com/raspberrypi/pico-sdk
- FreeRTOS Kernel Book: https://github.com/FreeRTOS/FreeRTOS-Kernel-Book/blob/main/toc.md
