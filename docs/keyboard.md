# CardputerZero 键盘映射（实测）

本文是前端键位表的唯一依据。所有数据来自设备本身，不是按美式键盘猜的：

1. 内核设备树 `/proc/device-tree/soc/i2c@7e804000/tca8418@34` 里 TCA8418 的
   `keypad,num-rows = 5`、`keypad,num-columns = 10`，以及三张表
   `linux,keymap`（base）、`linux,keymap1`（sym）、`linux,keymap2`（fn）。
2. M5 自带启动器的符号表 `/usr/share/keymaps/tca8418_keypad_m5stack_keymap.map`，
   把 sym 层的按键键值翻回键帽上印的符号名。
3. M5 官方操作说明（modifier 的按住 / 单按 / 双按锁定语义）。

驱动已经把三层修饰键解析完了，前端收到的就是「最终键值」，**不需要**再判断
sym / fn 的状态。

## 1. 物理布局（5x10 矩阵，蛇形走线）

```
row4: 4,0 ESC/HOME   4,1 SHIFT   4,2 SYM   4,3 FN   4,4 「1!」
row0: 0,0 2@  0,1 3#  0,2 4$  0,3 5%  0,4 6^  0,5 7&  0,6 8*  0,7 9(  0,8 0)  0,9 DEL
row1: 1,0 Q~  1,1 W`  1,2 E_  1,3 R-  1,4 T+  1,5 Y=  1,6 U[  1,7 I]  1,8 O{  1,9 P}
row2: 2,0 A;  2,1 S:  2,2 D'  2,3 F"  2,4 G<  2,5 H>  2,6 J\  2,7 K|  2,8 L,  2,9 OK/ENTER
row3: 3,0 CTRL 3,1 ALT 3,2 Z,  3,3 X.  3,4 C/  3,5 V?  3,6 B   3,7 N   3,8 M   3,9 SPACE
```

顶行是蛇形的：`1` 在 (4,4)，`2`..`0` 在 (0,0)..(0,8)，`DEL` 在 (0,9)；左侧一列是
ESC / SHIFT / SYM / FN 四颗竖排键，`TAB` 单独在 (4,9)。

## 2. 三层键值

base 层只有字母、数字、空格、回车、退格、Tab、ESC —— **没有任何标点**，
标点全部在 sym 层，和键帽蓝字一致。

### sym 层（32 个，来自 keymap1 + 官方 .map 文件）

| 物理键 | 键值 | 输出 | 物理键 | 键值 | 输出 |
|---|---|---|---|---|---|
| sym+1 | 26 | `!` | sym+Q | 55 | `~` |
| sym+2 | 27 | `@` | sym+W | 69 | `` ` `` |
| sym+3 | 39 | `#` | sym+E | 70 | `_` |
| sym+4 | 40 | `$` | sym+R | 71 | `-` |
| sym+5 | 41 | `%` | sym+T | 72 | `+` |
| sym+6 | 43 | `^` | sym+Y | 73 | `=` |
| sym+7 | 51 | `&` | sym+U | 74 | `[` |
| sym+8 | 52 | `*` | sym+I | 75 | `]` |
| sym+9 | 53 | `(` | sym+O | 76 | `{` |
| sym+0 | 94 | `)` | sym+P | 77 | `}` |
| sym+A | 79 | `;` | sym+Z | 90 | `,` |
| sym+S | 80 | `:` | sym+X | 91 | `.` |
| sym+D | 81 | `'` | sym+C | 92 | `/` |
| sym+F | 82 | `"` | sym+V | 93 | `?` |
| sym+G | 83 | `<` | sym+J | 86 | `\` |
| sym+H | 85 | `>` | sym+K | 89 | `|` |

### fn 层（橙色）

| 物理键 | 键值 | 输出 |
|---|---|---|
| fn+1 … fn+9 / fn+0 | 59…68 | F1…F10 |
| fn+O / fn+P | 87 / 88 | F11 / F12 |
| fn+F / fn+X / fn+Z / fn+C | 103 / 108 / 105 / 106 | 上 / 下 / 左 / 右 |
| fn+B / fn+N / fn+M | 110 / 107 / 109 | INS / END / PGDN |
| fn+K / fn+L | 102 / 104 | HOME / PGUP |
| fn+Backspace | 111 | DELETE |
| fn+Q / fn+W / fn+E | 164 / 165 / 163 | 播放 / 上一曲 / 下一曲 |
| fn+A / fn+S / fn+D | 113 / 114 / 115 | 静音 / 音量- / 音量+ |
| fn+U / fn+I | 224 / 225 | 亮度- / 亮度+ |

## 3. 前端如何处理

* 字母 / 数字 / 空格 → `vt_key_char()`，自动配对 `MT_SHIFT`。
* **字母不能用 `code - KEY_A` 算**：Linux 的 `A..L` 是 30..38、`Z..M` 是 44..50，中间
  39/40/41/43 是 `SEMICOLON / APOSTROPHE / GRAVE / BACKSLASH`，而 sym 层恰好用这四个码
  表示键帽蓝字的 `# $ % ^`。1.0.4 之前因此出现「按 sym+3 出 d」。现在用显式字母表
  `s_alpha[]`，再加 `s_sym_of_base[]`（base 码 → 键帽蓝字）在 `g_sym_host` 下优先查表。
* sym 层的 32 个键值 → 查表还原成键帽符号，再交给 `vt_key_char()`；
  `! @ # $ % ^ & * ( ) : { } | _ + < > ?` 在 Model 100 上是「SHIFT + 另一颗键」，
  由 `port/vt_keys.c` 的 `s_shift_map` 自动拆解。
* 按键走**定时队列**（`vt_keys_poll()`）：每次敲击按住 180 ms、间隔 40 ms，按住期间
  每 12 ms 重新发布一次矩阵，避免落在 ROM 扫描间隙里被整颗丢掉（这就是以前“打字掉字”的原因）。
* Model 100 没有 `` ` `` 和 `~`，这两颗按下不会有字符输出（不报错、不卡死）。
* fn 层的方向键 / INS / DEL 直接映射到 `MT_UP` 等位；`HOME / END / PGUP / PGDN`
  也当方向键用（有些用户习惯那一组）。
* **fn+1…fn+0 不再被前端拦下**：fn 层发的是 `KEY_F1…KEY_F10`，现在直接变成
  `MT_F1…MT_F8` / `MT_LABEL` / `MT_PRINT` 进键盘矩阵，ROM 自己的功能键标签因此可用。
  进 BASIC / TEXT / TELCOM 请走 ROM 菜单（按首字母或方向键 + Enter），这也是真机的用法。
* F1–F12 归前端所有（ROM 自己的 F 键在这版 ROM 上解成乱码），见下表。

## 4. 前端快捷键

| 按键 | 作用 |
|---|---|
| fn+1 … fn+8 | 机器自己的 **F1…F8**（`keyscan[7]` bit0–7，与真机一致） |
| fn+9 / fn+0 | **F9 = LABEL / F10 = PRINT**（Tandy 20x 定义；M100 系无此键，按下无反应） |
| fn+H (HELP) | 设置页（三页菜单：DISPLAY / MACHINE / SYSTEM） |
| fn+J (SYSRQ) | 回 ROM 菜单（热复位 + 等 MENU + 补发空格） |
| fn+O (F11) | 键位测试页 |
| fn+P (F12) | 底栏开关 |
| Esc 短按 | 把 ESC 发给模拟机（在设置页里是「返回」） |
| Esc 长按 0.7 s | 退出，回到 APPLaunch |

## 5. 复现这张表

```sh
# 三张层表（大端 cells: row<<24 | col<<16 | keycode）
python3 - <<'EOF'
import os, struct
d = "/proc/device-tree/soc/i2c@7e804000/tca8418@34"
for name in ("linux,keymap", "linux,keymap1", "linux,keymap2"):
    b = open(os.path.join(d, name), "rb").read()
    cells = struct.unpack(">%dI" % (len(b) // 4), b)
    print(name, " ".join("%d,%d=%d" % (c >> 24, (c >> 16) & 0xFF, c & 0xFFFF) for c in cells))
EOF

# 符号表
cat /usr/share/keymaps/tca8418_keypad_m5stack_keymap.map
```

设备上验证某一颗键：

```sh
/usr/share/APPLaunch/bin/vtz-fbdev --rom-dir /usr/share/APPLaunch/share/virtualt/roms \
    --fb /dev/fb0 --page keys      # 然后按 fn+O 之外的任何键，屏幕会打印 code / 名称 / 字符
```