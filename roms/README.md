# ROM images

This directory is intentionally empty in git — the Model 100 / 102 / 200 / 10,
PC-8201, KC85 and PC-8300 ROMs are proprietary firmware and are **not** covered
by this project's BSD license (see `../NOTICE.md`).

Expected layout:

```
roms/
├── M100/M100rom.bin      32768 B
├── M102/M102rom.bin      32768 B
├── T200/T200rom.bin      73728 B
├── M10/M10rom.bin        32784 B
├── PC8201/PC8201rom.bin  32768 B
├── KC85/KC85rom.bin      32768 B
└── PC8300/PC8300rom.bin 131072 B
```

Default model is `M100`; pick another with `--model`:

```sh
./build/vtz-fbdev --rom-dir roms --model t200
```

Verify your dumps land where the loader expects them:

```sh
cd .. && make host && ./build/vtz-host --rom-dir roms --seconds 8 --text
```

If the ROM is missing the emulator starts to a black screen without an error
message, so a silent screen usually means "wrong path or wrong filename".