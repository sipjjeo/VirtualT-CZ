# 🖥️⌨️ VirtualT for CardputerZero 👾🚀

> 把一台 1983 年的 TRS-80 Model 100 塞进 M5Stack **CardputerZero**，像素一个都不拉伸，字体一个都不背叛。💾

![panel](docs/screenshots/panel.png)

> 🔧 纯 C 模拟核心 · 📟 Linux fbdev + evdev 前端 · 📦 自带 `.deb` 打包 · 🎛️ 七台机型 · 🎯 1:1 原生像素，零插值

## 📌 这是什么

把 [sboger/VirtualT-DevTerm](https://github.com/sboger/VirtualT-DevTerm)（TRS-80 Model 100 便携电脑模拟器）移植到 M5Stack **CardputerZero**（AArch64 Linux，320×170 ST7789V 屏，APPLaunch 启动器）。

上游是 FLTK 1.4 + X11 + ALSA 的桌面程序，跑不到设备上。我们的做法是 **✨ 保留纯 C 的模拟核心，重写前端**：`core/` 一行不删（只打标了 `port:` 的补丁），用 `port/` 提供核心需要的显示 / 时钟 / 键盘 / 空实现，前端换成 Linux fbdev + evdev —— 不引入 LVGL，不加任何新依赖。🧱

| | |
| --- | --- |
| 🧩 设备 | CardputerZero（AArch64，320×170 ST7789V 帧缓冲，APPLaunch） |
| 🤖 模拟机型 | TRS-80 Model 100 / 102 / 200、Model 10、PC-8201、KC85、PC-8300 |
| 📦 安装包 | `virtualt_<版本>-m5stack1_arm64.deb` → `/usr/share/APPLaunch/...` |
| ⚖️ 许可 | 代码 BSD-3-Clause；ROM 是各自版权方固件，见 `NOTICE.md` |

## 🎯 显示：1:1 原生重排字（拒绝拉伸！）

面板 320×170，而 M100 的 LCD 只有 240×64。把 240×64 放大到 320 宽，无论用哪种插值都会把字形搞坏（横竖笔画忽粗忽细、基线 2/3 px 交替）。😵‍💫 所以从 1.0.3 起默认走 **重排字**：

1. 🔍 从 ROM 自带的字符发生器（M100 在 `0x7711`，每字符 5 字节）把 40×8 个单元反查成字符；
2. 🖌️ 再用一套 8×16 点阵字「一个 bit 画一个面板像素」重绘。

**🚫 全程零缩放**，字形在任何档位都保持同一个样子。字符发生器定位是全自动的：`'0''1''2'` 的 15 字节在 ROM 里只出现一次，反白（MENU 高亮）按取反再查一次识别。

| SCALE | 效果 |
| --- | --- |
| `text` | ✨ **默认**。8×16 字元，40×8 = 320×128，顶栏 + 底栏各 16 px |
| `textall` | 同一套字形，行距自适应（有栏时 17 px，无栏时 21 px），铺满可用高度 |
| `1x` | 240×64 点对点居中，ROM 原始像素 |
| `fill` / `fit` | 👴 旧的拉伸位图视图，仅保留做对照（会重采样，不平整） |

## 🎛️ 顶栏、底栏与设置页

屏幕上下各留 16 px 作为装饰条，**不遮挡 LCD**：🧷

* **📌 顶栏（tab）**：`BASIC / TEXT / TELE / ADDR / SCHD / SET` 六格，320 px 等分铺满、标签居中。ROM 处于自己的 MENU 时不高亮任何应用格；进入某个应用后对应格反白。文字是同一套 8×16 点阵，**不做横向拉伸**。
* **📝 底栏（hint）**：一行快捷键提示，右端显示当前档位（`1:1`、`fill`、`1x`），随时可隐藏。
* **⚙️ 设置页（`fn+H`）**：三页、每页 4 项、`UP/DN` 翻页、顶栏有页码。字是**整像素 2 倍点阵**（每个字形位画成 2×2 像素块，不插值），所以在 320×170 上大而清晰。
  * 1/3 DISPLAY：`SCALE`（text / textall / 1x）、`TAB BAR`、`HINT BAR`、`KEY TEST`
  * 2/3 MACHINE：`ROM`、`CPU SPEED`（NORMAL / TURBO）、`RESET`（热复位回菜单）、`COLD BOOT`（清 RAM 重开）
  * 3/3 SYSTEM：`POWER OFF`（等于 Model 100 的 OFF 键，退出模拟器）、`ABOUT`
* **🔤 键位测试页**：一屏 4 行、2 倍字，显示最近按下的键的 `code` / 名称 / 字符。
* **🤖 机型选择页（`MACHINE`）**：七台机器的 ROM 翻两页列出，`SET` 标当前，灰行表示缺 ROM 或本移植层画不了；UP/DN 选、OK 载入、ESC 返回。

## 🤖 七台机器都能选

仓库和设备里都带七套 ROM（`roms/<机型>/<机型>rom.bin`）。设置页 → `ROM` → `MACHINE` 一行一台，选中即换机型（写 `ROM=` 到配置并自重启，因为核心的 `init_memory()/init_cpu()` 不支持原地换机型）。🔁

| 机型 | ROM | 状态 |
| --- | --- | --- |
| M100 | 32768 B | ✅ 正常，字库 0x07711 |
| M102 | 32768 B | ✅ 正常，字库同 M100 |
| PC8201 | 32768 B | ✅ 正常，字库 0x078B7 |
| PC8300 | 131072 B | ✅ 正常，字库 0x078B7 |
| KC85 | 32768 B | ✅ 正常，字库 0x073BF |
| M10 | 32784 B | ⚠️ 能跑，但字库不是 M100 那套 → 固定 `1x`（原始像素，不缩放） |
| T200 | 73728 B | 🚧 暂不支持：要 T200 自己的 LCD 控制器（8 KB 显存 / 40×16 / MCR 寄存器） |

`1x` 不是“缩小”：它把 240×64 的原始位图按 1 bit = 1 像素铺在屏幕中央（上下各留 53 px 黑边），屏幕上的字形与 `1:1` 档完全一致，只是不再按 8×16 网格重排。

顶栏和底栏可以同时关掉，回到纯净的 320×128（或 320×168）画面。🕶️

## ⌨️ 按键（不是猜的美式键盘！）

CardputerZero 是 5×10 矩阵（TCA8418），三层修饰键（sym / shift / fn）由内核驱动解析。前端的键位表**不是**按美式键盘猜的，全部来自设备本身：🎯

* 🌳 设备树 `/proc/device-tree/.../tca8418@34` 的 `linux,keymap` / `keymap1` / `keymap2` 三张层表；
* 🗺️ M5 官方符号表 `/usr/share/keymaps/tca8418_keypad_m5stack_keymap.map`。

base 层只有字母、数字、空格、回车、退格、Tab、ESC —— **没有任何标点**；标点全在 sym 层（键帽蓝字），方向键在 fn 层（键帽橙字）。

完整对照表（含三层的 50 个格位）见 **[docs/keyboard.md](docs/keyboard.md)**。

### 🚪 快捷键

| 按键 | 作用 |
| --- | --- |
| `fn`+`1`…`5` | 跳到 ROM 菜单第 1…5 项：BASIC / TEXT / TELCOM / ADDRSS / SCHEDL |
| `fn`+`6` | 显示档循环 `text → textall → 1x` |
| `fn`+`7` | 回 MENU：热复位等 MENU，未出现则补发一次空格（ROM 提示的 `Press space bar for MENU`） |
| `fn`+`8` | 热复位（等价 OFF/ON 开关，RAM 保留） |
| `fn`+`9` | 设置页 |
| `fn`+`0` | 顶栏 + 底栏一起显示/隐藏 |
| `fn`+`O` / `fn`+`P` | 键位测试页 / 只切换底栏 |
| `fn`+`F/X/Z/C` | 方向键 |
| `Esc` 短按 | 把 ESC 发给模拟机（设置页里是返回） |
| `Esc` 长按 0.7 s | 👋 退出，回 APPLaunch |

`fn`+`1`…`5` 在应用内部也能用：前端先热复位回到 MENU，再走 ROM 自己的高亮（`DOWN` 落 `SCHEDL`、`UP` 回首行首列 `BASIC`、`RIGHT`×n、`ENTER`），不修改 ROM 的 MENU。

所有设置写回 `~/.config/virtualt/virtualt.conf`（首次运行从 `share/virtualt/virtualt.conf` 复制）：

```ini
SCALE=text      # text | textall | 1x | fill | fit
TABS=1          # 顶栏
HINTS=1         # 底栏
```

## 🚀 快速开始

### 💻 电脑上跑（不需要设备）

```sh
make host
./build/vtz-host --rom-dir roms --seconds 20 \
                 --key-delay 2.2 --keys "<ENTER>print 6*7<ENTER>" --text
# ... print 6*7 | 42 | Ok 🎉
```

### 📟 设备上跑

```sh
make cardputer                                   # 在设备上原生编译
make dist ARCH=arm64                             # -> dist/*.deb
sudo dpkg -i dist/virtualt_*-m5stack1_arm64.deb  # postinst 会重启 APPLaunch
```

也可以不打包、就地安装：`sudo make install`。

### 🧪 没有设备也能验证设备前端

fbdev 前端带离屏模式，跑的是与真机完全相同的代码路径：

```sh
./build/vtz-fbdev --fb none --rom-dir roms --seconds 8 --out panel.ppm
./build/vtz-fbdev --fb none --rom-dir roms --page cfg  --seconds 4 --out cfg.ppm
./build/vtz-fbdev --fb none --rom-dir roms --pre-delay 6 \
                  --script "<ENTER>print 1+2<ENTER>" --out shot.ppm
```

`--page cfg|keys` 直接打开设置页 / 键位测试页，`--press F9` 模拟按键，`--pre-delay` 等 ROM 启动完再打字。

## 📁 目录结构

```
core/               上游 VirtualT（BSD），只有标了 "port:" 的补丁
port/               适配层：display / clock / keys / text / stubs / core glue
frontends/host/     无头前端：PPM 导出、文本反查、按键脚本
frontends/fbdev/    设备前端：/dev/fbN + evdev，顶栏/设置页/Esc 长按退出
asset/              run-virtualt、virtualt.desktop、virtualt.conf、virtualt.png
docs/keyboard.md    键位表（设备树 + 官方符号表实测）
roms/               ROM 放这里（.gitignore 排除，见 roms/README.md）
```

## 🧩 为什么不是直接把 UI 搬过来

上游 `display.cpp` 是 2400 行 FLTK 控件代码，绑死 X11 和 ALSA。与其把 FLTK 拖到设备上，不如让 `port/` 实现核心真正调用的那几个符号（`display.h`、`setup.h`、`clock.h`、`lpt.h`、`tdock.h`、`sound.h`），循环交给前端：

* `core/m100emu.c` 保留 `emulate()`，它的 `main()` 用 `-Dmain=vt_orig_main` 改名；
* 核心每轮维护后回调 `vt_frame_hook()`，fbdev 前端在那里贴图并轮询输入；
* 按键写进 `gKeyStates[]` / `gSpecialKeys`，正是 ROM 矩阵扫描读的那两个数组。

### 🔧 核心上的补丁

| 文件 | 补丁 |
| --- | --- |
| `core/m100emu.c` | 两个维护块里 `maint()` 之后加 `update_keys()` + `vt_frame_hook()` |
| `core/m100emu.c` | `timeSetEvent` 的 `ThrottleProc` 强转 `(LPTIMECALLBACK)` |
| `core/io.c` | 特殊键列极性开关 `VT_KEYS_MODE`（**默认 2**：第 6 列取反，ENTER/BKSP/TAB/ESC 才通） |
| `core/io.c` | 补 `<stdlib.h>` / `<sys/time.h>` |

## ✅ 已验证（真机 CardputerZero，Debian 13 / kernel 6.18）

| 检查项 | 结果 |
| --- | --- |
| 🔨 原生编译 | 零 error（只剩上游 `memory.c` / `io.c` 的风格类 warning） |
| 📦 安装 | `dpkg -i` 后启动器识别条目、拉起 `vtz-fbdev`、退出后回启动器 |
| 🖥️ 显示 | `/dev/fb0` 抓帧确认 320×128 文本 + 顶栏 + 底栏，1:1 无缩放 |
| ⌨️ 文字输入 | `print "abcdef"`、`print 7*8`、符号 `! @ # [ ] ; :`、大写全部正确 |
| 🎛️ 设置页 / 键位页 | 真机抓帧确认（`docs/screenshots/`） |
| 🧱 包内容 | 7 个机型 ROM，md5 与构建产物一致 |

## ⚠️ 已知限制

* `ADDRSS` / `SCHEDL` 需要原厂 `ADRS.DO` / `NOTE.DO`（不在 ROM 里也不在本仓库里），入口能进，进去后提示 `not found`，按空格回 MENU。
* 🐢 冷启动 4–5 秒才出字：按 Model 100 真实 ~2.4 MHz 限速，不是卡死。
* `<ENTER>` 后紧跟的第一个字符偶尔被 BASIC 吞掉（ROM 行为），手动打字慢一点即可。
* 🔇 `sound.h` / `tdock.h` 是空实现 —— 没有声音，没有 TDock。
* Model 100 没有 `` ` `` 和 `~`，这两颗按下不会有字符输出。
* `TELCOM` 的标签栏要靠 `F` 键激活，这版 ROM 的 F 键列解码不对，所以只能用终端本身。
* 顶栏高亮靠 ROM 菜单签名识别：开机直接落到 BASIC 时（ROM 自己跳过 MENU），顶栏可能不高亮任何一格；用 `fn+1..5` 跳转则一定高亮正确。
* `T200` 未支持（见上表）；`M10` 只有 `1x` 档。

## 📦 发布注意

`roms/**/*.bin` 已在 `.gitignore` 里，干净的 `git add .` 得到的是纯源码仓库。`dist/` 里的 `.deb` 内嵌 ROM，仅供自用；公开发布请 `make dist INCLUDE_ROMS=0`，并让用户按 `roms/README.md` 自备固件，细节见 `NOTICE.md`。

## 🌍 English

> 👾 A from-scratch CardputerZero port of VirtualT (TRS-80 Model 100 family). The upstream emulation core is kept as-is (patches marked `port:`); the FLTK/X11/ALSA frontend is replaced by a small fbdev + evdev frontend that re-typesets the 240×64 LCD with 8×16 glyphs (one glyph bit = one panel pixel, **no scaling at all**) and adds a tab bar, a settings page and a key tester.

⌨️ Keyboard: the mapping is taken from the device itself (TCA8418 device tree layers + the official `tca8418_keypad_m5stack_keymap.map`), not guessed from a US layout — see [docs/keyboard.md](docs/keyboard.md). Device shortcuts: `fn+1..5` ROM menu entries, `fn+6` display, `fn+7` MENU, `fn+8` warm reset, `fn+9` settings, `fn+0` bars, `Esc` hold to quit.

```sh
make host                                   # 💻 PC: headless, PPM dump, key scripts
make cardputer && make dist ARCH=arm64      # 📟 device package -> dist/*.deb
make dist INCLUDE_ROMS=0                    # 📦 public release without ROMs
```

💾 ROM images are proprietary and not licensed with this project.

## 🙏 致谢

VirtualT 由 Ken Pettit、Stephen Hurd、Jerome Vernet 及贡献者开发（<https://github.com/sboger/VirtualT-DevTerm>，原始项目在 SourceForge）。CardputerZero 移植、前端与打包：Michael He。

---

<p align="center">
  <b>🖥️ 一台 1983 年的小机器，在 2026 年的小键盘上满血复活。</b> 🚀
</p>
