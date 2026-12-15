# Changelog

## 1.0.6 — 2026-12-15

- **fn+1…fn+0 变成机器自己的 F1…F10**。TCA8418 的 fn 层本来就为 `1!…0)` 发
  `KEY_F1…KEY_F10`，现在原样交给模拟机：M100/102/T200/PC-8201 有 F1–F8（矩阵第 7 行，
  `keyscan[7]` 的 bit0–7），F9/F10 按 Tandy 20x 的定义是 `LABEL`/`PRINT`。原来的
  "fn+1 进 BASIC / fn+6 切档 / fn+9 设置" 这套前端快捷键全部取消。
- **前端快捷键搬到 fn 层剩下的空位**：`fn+H`(HELP) 设置、`fn+J`(SYSRQ) 回 ROM 菜单、
  `fn+O`(F11) 键位测试、`fn+P`(F12) 底栏开关、`ESC` 长按 0.7 s 退出。底栏提示改成
  `fn1-0 F1-F10  fnH SET  fnP BAR`。
- **设置页重做：字变大、改成翻页**。菜单用整像素 2 倍点阵（每个字形位变 2×2 像素块，
  不做插值/拉伸），一页 4 项、顶部有页码，`UP/DN` 到边界自动翻页，`LEFT/RIGHT` 整页跳。
  三页：
  - **1/3 DISPLAY**：`SCALE`、`TAB BAR`、`HINT BAR`、`KEY TEST`
  - **2/3 MACHINE**：`ROM`、`CPU SPEED`、`RESET`、`COLD BOOT`
  - **3/3 SYSTEM**：`POWER OFF`、`ABOUT`
- **补齐设置项**：`CPU SPEED` 用的是上游的 `fullspeed`（`NORMAL` 按 ~2.4 MHz 限速，
  `TURBO` 全速跑，ROM 不再慢得像 1983 年）；`COLD BOOT` 重新 exec 自己（RAM 清空，
  等于关机再开机）；`POWER OFF` 就是 Model 100 的 OFF 键（退出模拟器回 APPLaunch）；
  `ABOUT` 显示版本/机型/面板/主频档。`SPEED=` 写进配置文件。
- **ROM 选择页同样改成 4 项/页 + 2 倍字**，7 台机型翻两页，`SET` 标当前，缺 ROM 或
  LCD 未移植的机型变灰。键位测试页同样 2 倍字，一屏显示最近 4 个键。

## 1.0.5 — 2026-12-15

- **ROM 选择器：7 个机型全在列表里，可切换**。设置页 `ROM` 那一行不再是只显示
  "M100" 的值，按 OK 进入 `MACHINE` 页：`M100 / M102 / T200 / M10 / PC8201 / KC85 /
  PC8300` 七行，`*` 标当前，缺 ROM 的行变灰写 `no roms/`。UP/DN 选、OK 载入、ESC 返回。
  选中后写 `ROM=<机型>` 进配置再 `execv("/proc/self/exe")` 自重启 —— 核心的
  `init_memory()/init_cpu()` 不支持原地换机型，重启是最干净的做法。
- **机型实测结论（离屏 1:1 抓帧逐台验证）**：
  - `M100` / `M102` / `PC8201` / `PC8300` / `KC85` —— 正常开机，字库指纹分别落在
    0x07711 / 0x07711 / 0x078B7 / 0x078B7 / 0x073BF，重排文字模式可用。
  - `M10` —— ROM 能跑，但它的字符发生器不是 Model 100 那一套，指纹匹配不到，所以
    **强制走 1x（原始 240×64 像素，仍然不缩放）**，屏幕上写 `1x only (font)`。
  - `T200` —— 需要 T200 自己的 LCD 控制器（8 KB 显存、40×16 字符、MCR/HPITCH 寄存器），
    移植层的显示模型只实现了 M100 的 10 驱动 × 4 page，因此列表里列出但标
    `LCD not ported`，选中会被拦下并在终端提示回退到 M100。
- **修 sym 层打出的字母是 d/e/f/h 的 bug**：`key_char_ascii()` 原来用
  `code - KEY_A` 算字母，但 Linux 的 A..L 是 30..38、Z..M 是 44..50，中间 39/40/41/43
  正是 sym 层的 `# $ % ^`，于是 sym+3 出 `d`。改成显式字母表 + `s_sym_of_base[]`
  （base 码→键帽蓝字），sym 层现在 `! @ # $ % ^ & * ( ) _ + - = [ ] { }` 全对。
- **修"打字掉字"**：`port/vt_keys.c` 改成定时队列敲击引擎（按下入队、每帧
  `vt_keys_poll()` 驱动，按住 `VT_KEY_HOLD_MS`=180 ms → 间隔 `VT_KEY_GAP_MS`=40 ms），
  按键不再落在 ROM 扫描间隙里被整颗丢掉。
- **`--dump-text`**：把 40×8 字符网格打回 stdout，用来闭环验证"按了什么键、屏上出了什么字"。
- **`--page rom`**：直接进机型选择页，方便截图和回归。
- **配置写入去重**：`save_conf()` 现在会丢掉旧的 `ROM=`（之前会把上一台机型留在文件里）。
## 1.0.4 — 2026-12-15

- **键位表重做（按设备实测，不再照搬美式键盘）**：从设备树 `tca8418@34` 的
  `linux,keymap` / `keymap1` / `keymap2` 三张层表，加上 M5 官方
  `/usr/share/keymaps/tca8418_keypad_m5stack_keymap.map`，重建 base / sym / fn 三层。
  base 层只有字母数字和编辑键，**标点全部在 sym 层**（键帽蓝字）；fn 层给 F1–F12、
  方向键、INS/DEL、媒体键。表落在 `docs/keyboard.md`。
- **修 ENTER / BKSP / TAB / ESC 全不通**：`core/io.c` 里 `VT_KEYS_MODE` 的注释写的是
  默认 2，代码却是 `int m = 0`，于是特殊键第 6 列极性反了 —— 按 OK 等于没按。改为代码
  默认 2（环境变量仍可覆盖）。
- **标点和大写真的能打了**：`port/vt_keys.c` 补了 `@ ^ : { } |` 的 SHIFT 拆解；新增
  `vt_key_char()`，用引用计数在按键期间按住 `MT_SHIFT`，所以大写字母、`!`、`?` 这类
  需要 SHIFT 的字符一次成对出现，不会再互相顶掉。
- **顶栏（tab）**：屏幕最上 16 px 画 `BASIC / TEXT / TELE / ADDR / SCHD / SET` 六格，
  右侧标当前档位；ROM 在 MENU 时不高亮，进入应用后对应格反白，**不遮挡 LCD**。
- **底栏（hint）**：最下 16 px 一行快捷键提示，可隐藏；两栏都关掉就回到纯净画面。
- **设置页（`fn`+`9` / 点 `SET`）**：显示档、顶栏开关、底栏开关、键位测试、复位、
  ROM 机型；`fn`+`0` 一键收起两条栏，`fn`+`O` 直接进键位测试页。
- **键位测试页**：把最近 6 个按键的 `code` / 名称 / 解析字符打在屏上，现场核对键位。
- **应用内跳转**：`fn`+`1`…`5` 在 BASIC/TEXT 里也能用——先热复位回 MENU，再走 ROM 自己
  的高亮（`DOWN`→`SCHEDL`，`UP`→首行首列，`RIGHT`×n，`ENTER`），到位后自动补发。
- **配置持久化**：`SCALE=` / `TABS=` / `HINTS=` 一起写回 `~/.config/virtualt/virtualt.conf`；
  `asset/virtualt.conf` 默认 `SCALE=text` + 两栏开。
- 打包：`APP_VER=1.0.4`；README 重写（显示 / 键位 / 设置页 / 真机验证），新增
  `docs/keyboard.md`。
- **顶栏改成 6 等分铺满 320 px**，标签居中，字体仍是同一套 8×16 点阵（不再拉伸）；
  档位标签（`1:1` / `fill` / `1x`）从顶栏右侧挪到**底栏右端**，顶栏不再被切出空白档。
- **`fn`+`7` 改为「回 MENU」**：热复位后等 ROM 的 MENU 出现，若 2.2 s 内没出现就补发一次
  空格（ROM 自己提示的 `Press space bar for MENU`）；实测 BASIC 冷启动后也能稳定回到 MENU。
- **修 `F11`/`F12` 失灵**：`KEY_F11`/`KEY_F12`（87/88）与 `KEY_F1..F10`（59..68）不连续，
  原来按 `code - KEY_F1 + 1` 算成 29/30，落不到任何分支；现在单独判码。`fn+P` 键位测试页、
  `fn+O` 才真的能打开。
- **开机前 1.5 s 丢弃输入事件**：TCA8418 的 FIFO 可能还留着上次没取走的按键，一个幽灵
  `ENTER` 会让 ROM 直接跳过 MENU 进 BASIC。
- 真机验证：192.168.3.51 上 `dpkg -i` 1.0.4 覆盖 1.0.3，`/dev/fb0` 抓帧确认顶栏 +
  320×128 文本 + 底栏；离屏验证 `print "abcdef"` / `print 7*8` / `! @ # [ ] ; :` 全部正确；
  `fn`+`2` 进 TEXT（`File to edit?`）、`fn`+`3` 进 TELCOM、`fn`+`4` 进 ADDRSS（`ADRS.DO not found`）、
  `fn`+`7` 回 MENU 均逐帧确认。

## 1.0.3 — 2026-12-15

- **1:1 原生重排字（默认）**：不再把 240×64 位图放大，而是从 ROM 自带的字符发生器把 40×8 个单元还原成字符，再用 8×16 点阵字一个 bit 画一个像素重绘。屏上每个亮点都对应字库里的一个 bit，**零插值**，字形在 `text`/`textall` 两档完全一致。
- **字模表自动定位**：新增 `port/vt_text.c`。`'0''1''2'` 的 15 字节指纹在整颗 ROM 里唯一（M100 命中 `0x7761`，表首 `0x7711`），所以不需要给每个机型写死偏移；反白按“取反后再查一次”识别，MENU 高亮直接还原成反白块。
- **8×16 ASCII 字库**：`port/vt_font8x16.h`，95 字形 1.5 KB，内嵌（GNU Unifont，GPLv2 + 字体嵌入例外；可换 Terminus OFL）。
- **新的缩放档位**：`text`（默认，320×128 + 上下 16 px 装饰条）、`textall`（行距 21 px，320×168 铺满）、`1x`（原始像素）。`F6` 只在这三个 1:1 档位间循环；`fill`/`fit` 的拉伸视图保留给 `--scale` 做对照，不再出现在设备快捷键里。
- **无法识别的单元不丢内容**：ROM 自绘位图（非字符）按 6×8 原像素 1:1 贴入对应 8×16 槽位，绝不缩放。
- **打包**：补 `Depends: libc6 (>= 2.34)`、`Installed-Size`；新增 `prerm`（升级时先停掉正在跑的 `vtz-fbdev`，避免删掉正在映射的二进制）；`--scale` 拼错不再静默退回 `fit`，会打一行日志并落 `text`。
- 真机验证：192.168.3.51 上 `dpkg -i` 后启动，日志 `chargen at ROM offset 0x07711`，`/dev/fb0` 抓帧确认满屏 1:1。

## 1.0.2 — 2026-12-15

- **MENU 五个入口都能一键进**：`F1`–`F5` 直接在 ROM 自己的 MENU 上走到 `BASIC`/`TEXT`/`TELCOM`/`ADDRSS`/`SCHEDL` 并回车。原 MENU 画面、布局、行为一概不动，跳转靠 ROM 原生按键序列（`DOWN`→必落 SCHEDL，`UP`→回首行首列，然后 `RIGHT`×n，`ENTER`）。
- **MENU 识别**：新增 `port/vt_menusig.c`，对 LCD 最后一行 `Select:` 做像素指纹比对（`port/vt_lcd_row_sig()` 取出 8×6 字节模板）。不在 MENU 时功能键完全不动作，不会打断正在运行的程序。
- **运行时缩放**：`F6` 循环 `fill → fit → 1x`，立即重绘，并把 `SCALE=` 写回 `share/virtualt/virtualt.conf`（wrapper 通过 `VT_CONF` 告诉前端配置文件在哪），下次启动沿用。
- **回 MENU 两条路**：`F7` 发 ROM 自己提示的空格（`Press space bar for MENU`）；`F8` 热复位（`resetcpu()`，等价 OFF/ON 开关，RAM 保留）。`BASIC`/`TEXT`/`TELCOM` 里也能回 MENU。
- **修掉零长度特殊键**：以前 `Esc`、`F7` 这种“按下即抬起”的按键 ROM 根本扫不到（所以 Esc 一直像死的）。改为按住 90 ms 的 tap（`tap_special()`），`Esc` 短按现在真的会送 `MT_ESC`。
- **F 键不再转发**：这版 ROM 的 F 键列解码出乱码（`F5` 会打出 `^C`、`F7` 会跳 BASIC），前端把 `F1`–`F10` 全部留给自己，字符键仍走矩阵。
- 顺手补测试钩子：`--press "F2,F8"`（按顺序喂 Linux 键码进 `handle_key`，离屏模式即可验证设备快捷键）、host 的 `--key-start`、`--lcd-dump`（导出 64×30 原始 LCD 位图，用于生成指纹模板）。
- README 重写按键表（字符键 / 功能键分开），并写清 `ADDRSS`/`SCHEDL` 需要 `ADRS.DO`/`NOTE.DO` 数据文件。

## 1.0.1 — 2026-12-14

- **满屏显示**：`--scale fit|fill|1x`，默认 `fill`（316×166 铺满面板，2 px 留边，最近邻缩放）。`fit` 等比最大 320×85，`1x` 保持原点对点。
- 缩放参数放在 `share/virtualt/virtualt.conf` 的 `SCALE=`，改一行即可，无需重编。
- **帧缓冲探测**：驱动名不再假设 `fb_st7789v`。按 `st7789/mipi/panel/dbid` 关键词匹配 → 探测 320×170 模式 → 回退第一个；`VT_FB=/dev/fbN` 可强制。真机实测驱动为 `panel-mipi-dbid`，`/dev/fb_lcd -> fb0`。
- **打包对齐 APPLaunch 约定**：包名 `virtualt`、版本 `1.0.0-m5stack1`、`Section: APPLaunch`、wrapper 改为 `bin/run-virtualt`、`Exec=bin/run-virtualt`。
- **postinst 修复**：APPLaunch 是桌面用户的 systemd user unit，`systemctl restart APPLaunch.service` 以 root 执行会 “Unit not found”；现在按 PID 属主 `runuser` 到对应用户重启。
- 真机部署验证：`dpkg -i` 后启动器识别条目、拉起进程、满屏出图、退出回启动器。

## 1.0.0 — 2026-12-14

首个可用版本：VirtualT 模拟核心跑在 CardputerZero 的 fbdev 上。

**移植**
* `port/` 适配层：显示、时钟、键盘矩阵、空实现（`lpt` / `tdock` / `sound`）。
* `core/` 保留上游 BSD 源码，4 处补丁标 `port:`（键盘轮询注入、`timeSetEvent` 强转、特殊键列极性开关、Linux 头文件修补）。
* `core/m100emu.c` 的 `main()` 用 `-Dmain=vt_orig_main` 改名，前端各写自己的入口。

**前端**
* `frontends/fbdev`：自动从 `/proc/fb` 找 `fb_st7789v`，支持 16/24/32 bpp，240×64 LCD 1:1 居中，evdev 读键盘，Esc 长按退出，30 fps 限帧；带离屏模式 `--fb none` 与脚本回放（`--script` / `--key-delay` / `--seconds` / `--out`）。
* `frontends/host`：PC 无头前端，PPM 导出、ROM 字库反查文本、按键脚本、`--realtime` 限速。

**按键**
* 大小写归一、`Shift` 组合符号表（`! " # $ % & ( ) * + < > ? _`）、反引号映射 `@`。
* 修掉矩阵去抖：`publish()` 连推 10 次 `gDelayCount`，否则单次事件永远发不出去。
* 修掉特殊键极性：`gSpecialKeys` 低有效，清位才是按下。

**打包**
* `Makefile`：`host` / `cardputer` / `stage` / `install` / `deb` / `dist` / `clean`。
* `.deb` 布局为 `/usr/share/APPLaunch/{bin,applications,share/images,share/virtualt/roms}`，`postinst` 重启 APPLaunch。
* `dist` 支持 `CROSS=` / `ARCH=` 交叉打包，`INCLUDE_ROMS=0` 可打不含 ROM 的公开包。
* GitHub Actions：amd64 + arm64 双架构构建，打 tag 自动挂 Release。

**已知限制**
* `F1`–`F8` 送达但 ROM 不响应，MENU 里只能进 BASIC。
* 冷启动 4–5 秒（按真实 2.4 MHz 限速）。
* 无声音、无 TDock；warm boot（`RAM.bin`）不生效。