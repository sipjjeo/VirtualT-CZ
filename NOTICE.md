# NOTICE

## Upstream projects

**VirtualT** — the TRS-80 Model 100/102/200 emulator that this port is built on.

* Upstream used for this port: <https://github.com/sboger/VirtualT-DevTerm>
  (a DevTerm fork of Ken Pettit's VirtualT).
* Original project: <http://sourceforge.net/projects/virtualt/>
* License: BSD (see the header of every file under `core/`).
* Copyright 2004 Stephen Hurd and Ken Pettit; KC85 support Jerome Vernet and
  Ken Pettit; `genwrap.c` Rob Swindell.

The files under `core/` are upstream VirtualT with the minimum patches needed to
run headless.  Every patch is marked with a `port:` comment so it can be
diffed against upstream:

| File | Patch |
| --- | --- |
| `core/m100emu.c` | call `update_keys()` + `vt_frame_hook()` after `maint()` in both maintenance blocks (upstream relied on an FLTK timer that no longer exists) |
| `core/m100emu.c` | cast `ThrottleProc` to `LPTIMECALLBACK` for 64-bit `timeSetEvent` |
| `core/io.c` | optional polarity switch on the special-key column (`VT_KEYS_MODE`) |
| `core/io.c` | add `<stdlib.h>` / `<sys/time.h>` (Linux implicit declarations truncated pointers) |

Line endings in `core/` were normalised to LF so the tree builds identically on
Windows and Linux; no code was changed by that pass.  `git diff -w` against the
upstream tag is therefore a clean view of the four patches above.

## ROM images — read this before publishing

`roms/` holds the original Model 100/102/200/10, PC-8201, KC85 and PC-8300
firmware dumps.  They are **not** covered by this repository's BSD license:
they are proprietary ROMs owned by their respective rights holders, shipped
here only for personal/local use.

* `roms/**/*.bin` is listed in `.gitignore`, so `git add .` will never commit
  them — a public repository stays clean by default.
* The prebuilt package in `dist/` **does** embed them.  If you publish a
  release publicly, rebuild it without ROMs and tell users to drop their own
  dumps into `roms/<MODEL>/<MODEL>rom.bin`:

  ```sh
  make dist INCLUDE_ROMS=0
  ```
* The emulator exits cleanly with a black screen if a ROM is missing — it does
  not print an error on the device.

## CardputerZero platform

`asset/virtualt.desktop`, the `/usr/share/APPLaunch` layout and the `postinst`
restart hook follow the M5Stack CardputerZero APPLaunch contract
(AArch64 Linux, APPLaunch running as root, `Terminal=false` executables are
allowed).  The app icon in `asset/` and `docs/screenshots/icon.png` was
generated for this port.