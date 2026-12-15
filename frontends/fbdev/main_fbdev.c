/*
 * main_fbdev.c - CardputerZero (Linux fbdev + evdev) frontend.
 *
 * Draws the Model 100 LCD 1:1 in the middle of the 320x170 panel, with a tab
 * bar above and a hint bar below (both can be hidden), and feeds key events
 * from the built-in TCA8418 keyboard into the emulation core.  No X11, no SDL,
 * no LVGL: APPLaunch starts it with Terminal=false and it talks to the
 * framebuffer directly.
 *
 *   vtz-fbdev [--rom-dir DIR] [--fb /dev/fb1] [--input /dev/input/eventN]
 *             [--model m100|m102|t200] [--scale text|textall|1x]
 *
 * For a dry run on a normal PC:
 *   vtz-fbdev --fb none --rom-dir roms --seconds 20 --key-delay 2.2 \
 *             --script "<ENTER>print (3+4)*2<ENTER>" --out shot.ppm
 *
 * Key map (see docs/keyboard.md):
 *   Every printable key is resolved from the CardputerZero matrix, not from a
 *   US layout guess: the sym layer (blue legends) arrives as the 32 key codes
 *   in /usr/share/keymaps/tca8418_keypad_m5stack_keymap.map and is translated
 *   back to the symbol printed on the key, and the fn layer (orange legends)
 *   arrives as F1..F12, arrows, INS/DEL, media keys.
 *
 *   fn+1..fn+5   jump to a ROM menu entry (BASIC/TEXT/TELCOM/ADDRSS/SCHEDL)
 *   fn+6         cycle the display: text -> textall -> 1x
 *   fn+7         "space bar for MENU": the ROM's own way back to the MENU
 *   fn+8         warm reset (OFF/ON), RAM preserved, lands on MENU
 *   fn+9         settings page
 *   fn+0         show/hide the tab bar and the hint bar
 *   fn+F/X/Z/C   arrow keys
 *   Esc short    send ESC to the emulated machine
 *   Esc long     quit back to APPLaunch
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <time.h>
#include <dirent.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <linux/fb.h>
#include <linux/input.h>

#include "VirtualT.h"
#include "gen_defs.h"
#include "io.h"
#include "memory.h"
#include "m100emu.h"
#include "vt_port.h"
#include "vt_text.h"
#include "vt_font8x16.h"

/* upstream VirtualT pacing knob: 0 = real ~2.4 MHz, 3 = host speed */
extern int fullspeed;

#define SCR_W_DEFAULT   320
#define SCR_H_DEFAULT   170
#define ESC_LONG_MS     700
#define FRAME_MS        33
#define TAB_H           16
#define HINT_H          16

#define ZOOM_FIT        0       /* legacy: stretched, kept for comparison   */
#define ZOOM_FILL       1       /* legacy: stretched, kept for comparison   */
#define ZOOM_ONE        2       /* dot-for-dot 240x64                        */
#define ZOOM_TEXT       3       /* 8x16 cells, 40x8, 16 px pitch             */
#define ZOOM_TEXT_ALL   4       /* same glyphs, pitch fills the free area    */

/* Chrome colours: the same palette the panel has always used. */
#define COL_PAPER       0xC9D4B4
#define COL_INK         0x1B2318
#define COL_BEZEL       0x6E7B5E
#define COL_BODY        0x121417
#define COL_BAR         0x1C201E
#define COL_BAR_TXT     0x9FB291
#define COL_BAR_DIM     0x6E7B5E

#define MACRO_MS        220.0   /* gap between the keys of a macro    */
#define KEY_HOLD_MS     90.0    /* how long a macro key stays pressed */

/* Pages: the emulated machine, the settings page, the key tester. */
#define PAGE_MACHINE    0
#define PAGE_CFG        1
#define PAGE_KEYS       2
#define PAGE_ROM        3
#define PAGE_ABOUT      4

/* Tab 0 is "no ROM app selected" (the ROM's own MENU is on screen). */
#define TAB_SET         6

static int              g_fb_fd = -1;
static int              g_in_fd = -1;
static unsigned char   *g_fb_map = NULL;
static size_t           g_fb_len = 0;
static int              g_fb_bpp = 16;
static int              g_fb_stride = 0;
static int              g_scr_w = SCR_W_DEFAULT;
static int              g_scr_h = SCR_H_DEFAULT;
static int              g_zoom = ZOOM_TEXT;
static int              g_pitch = 16;
static int              g_lcd_x = 0;
static int              g_lcd_y = 21;
static int              g_lcd_w = VT_LCD_W;
static int              g_lcd_h = VT_LCD_H;
static const char      *g_rom_dir = NULL;
static int              g_dirty_frames = 0;

static int              g_show_tabs = 1;
static int              g_show_hints = 1;
static int              g_page = PAGE_MACHINE;
static int              g_cfg_sel = 0;
static int              g_rom_sel = 0;
static char           **g_argv = NULL;
static int              g_dump_text = 0;
static int              g_tab = 0;          /* highlighted tab, 0 = none  */
static int              g_model = MODEL_M100;

/* Test mode: render the same 320x170 composition into memory instead of a
 * real panel, so this frontend can be run and inspected on any Linux box. */
static int              g_virtual = 0;
static const char      *g_script = NULL;
static const char      *g_out = NULL;
static double           g_key_delay = 1.5;
static double           g_pre_delay = 0.0;  /* wait before the script starts */
static double           g_deadline = 0.0;
static double           g_start = 0.0;
static const char      *g_conf = NULL;  /* VT_CONF: where SCALE= is kept  */
static const char      *g_press = NULL; /* test: "F2,F6" pressed in order  */
static unsigned long     g_tap_bit = 0;      /* special key held down       */
static double            g_tap_release = 0.0;

/* Last few key codes, for the key tester page. */
static unsigned short    g_last_code[6];
static int               g_last_count = 0;

/* A pending ROM-app jump: set when the jump needs a reset first. */
static int               g_pending_app = 0;
static int               g_pending_home = 0;  /* 1 = wait for MENU, 2 = SPACE held */
static double            g_pending_at = 0.0;

/* A script/macro channel: a string of plain characters and <TOKEN> tags that
 * is typed into the emulated keyboard one key at a time. */
typedef struct
{
	const char     *s;
	int             pos;
	int             held;
	unsigned long   special_held;
	int             shift;
	double          release_at;
	double          next;
} script_chan;

static script_chan      g_script_ch;
static script_chan      g_macro_ch;
static char             g_macro_buf[128];

static double now_ms(void);

/* A special key must stay pressed for a few scans of the ROM's keyboard
 * handler; a zero-length press is simply never seen (that is why ESC looked
 * dead before this). */
static void tap_special(unsigned long bit)
{
	if (g_tap_bit != 0)
		vt_key_special(g_tap_bit, 0);
	vt_key_special(bit, 1);
	g_tap_bit = bit;
	g_tap_release = now_ms() + KEY_HOLD_MS;
}

static int key_char_ascii(unsigned short code);
static void start_macro(const char *keys, double t);
static void save_conf(void);

/* ------------------------------------------------------------------ */
/* Pixels and glyphs                                                   */
/* ------------------------------------------------------------------ */
static void put_pixel(int x, int y, unsigned int rgb)
{
	unsigned char *p;
	unsigned int r = (rgb >> 16) & 0xFF, g = (rgb >> 8) & 0xFF, b = rgb & 0xFF;

	if (x < 0 || y < 0 || x >= g_scr_w || y >= g_scr_h)
		return;

	p = g_fb_map + (size_t) y * g_fb_stride + (size_t) x * (g_fb_bpp / 8);
	if (g_fb_bpp == 16)
		*(unsigned short *) p = (unsigned short) (((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
	else if (g_fb_bpp == 32)
		*(unsigned int *) p = (0xFFu << 24) | (r << 16) | (g << 8) | b;
	else if (g_fb_bpp == 24)
	{
		p[0] = (unsigned char) b;
		p[1] = (unsigned char) g;
		p[2] = (unsigned char) r;
	}
}

static void fill_rect(int x, int y, int w, int h, unsigned int rgb)
{
	int i, j;
	for (j = 0; j < h; j++)
		for (i = 0; i < w; i++)
			put_pixel(x + i, y + j, rgb);
}

/* One 8x16 glyph.  With bg < 0 the cell background is left alone, so the same
 * routine draws both the solid tab labels and the bare status text. */
static void draw_glyph(int x, int y, int ch, unsigned int fg, long bg)
{
	const unsigned char *g;
	int r, b;

	if (ch < 0x20 || ch > 0x7E)
		return;
	if (bg >= 0)
		fill_rect(x, y, 8, 16, (unsigned int) bg);

	g = vt_font8x16[ch - 0x20];
	for (r = 0; r < 16; r++)
	{
		unsigned int bits = g[r];

		for (b = 0; b < 8; b++)
			if (bits & (0x80u >> b))
				put_pixel(x + b, y + r, fg);
	}
}

static void draw_str(int x, int y, const char *s, unsigned int fg, long bg)
{
	while (*s != 0)
	{
		draw_glyph(x, y, (unsigned char) *s, fg, bg);
		x += 8;
		s++;
	}
}

static int str_w(const char *s)
{
	return (int) strlen(s) * 8;
}

/* 2x UI text for menus: every glyph bit becomes a 2x2 block of panel pixels.
 * No interpolation, no resampling - it is the same 8x16 bitmap drawn with a
 * bigger pen, which is why it stays crisp on the 320x170 panel. */
static void draw_glyph2(int x, int y, int ch, unsigned int fg, long bg)
{
	const unsigned char *g;
	int r, b;

	if (ch < 0x20 || ch > 0x7E)
		return;
	if (bg >= 0)
		fill_rect(x, y, 16, 32, (unsigned int) bg);

	g = vt_font8x16[ch - 0x20];
	for (r = 0; r < 16; r++)
	{
		unsigned int bits = g[r];

		for (b = 0; b < 8; b++)
			if (bits & (0x80u >> b))
				fill_rect(x + b * 2, y + r * 2, 2, 2, fg);
	}
}

static void draw_str2(int x, int y, const char *s, unsigned int fg, long bg)
{
	while (*s != 0)
	{
		draw_glyph2(x, y, (unsigned char) *s, fg, bg);
		x += 16;
		s++;
	}
}

static int str_w2(const char *s)
{
	return (int) strlen(s) * 16;
}

/* Draw one undecodable cell: its 6x8 pixels, 1:1, centred in the slot. */
static void draw_cell_raw(const unsigned char *bmp, int cx, int cy, int x0, int y0, int pitch)
{
	int r, c;
	int top = (pitch - 8) / 2;

	for (r = 0; r < 8; r++)
	{
		for (c = 0; c < 6; c++)
		{
			int x = cx * 6 + c;
			int on = bmp[(size_t) r * VT_LCD_STRIDE + (x >> 3)] & (0x80 >> (x & 7));

			put_pixel(x0 + 1 + c, y0 + top + r, on ? COL_INK : COL_PAPER);
		}
	}
}

/* Re-typeset the 40x8 character grid with 8x16 glyphs: one glyph bit becomes
 * exactly one panel pixel, so this is 1:1 by construction - no LUT, no
 * interpolation, no fractional scaling anywhere. */
static void draw_text(int ox, int oy, int pitch)
{
	static vt_cell_t cells[VT_TEXT_ROWS * VT_TEXT_COLS];
	const unsigned char *bmp = vt_lcd_bitmap();
	int cx, cy, r, b;

	vt_text_cells(cells);

	for (cy = 0; cy < VT_TEXT_ROWS; cy++)
	{
		for (cx = 0; cx < VT_TEXT_COLS; cx++)
		{
			const vt_cell_t *cell = &cells[cy * VT_TEXT_COLS + cx];
			const unsigned char *g;
			int x0 = ox + cx * 8, y0 = oy + cy * pitch;

			if (cell->ch < 0x20 || cell->ch > 0x7E)
			{
				draw_cell_raw(bmp, cx, cy, x0, y0, pitch);
				continue;
			}

			g = vt_font8x16[cell->ch - 0x20];
			for (r = 0; r < 16; r++)
			{
				unsigned int bits = g[r];

				if (cell->rev)
					bits = ~bits & 0xFFu;
				for (b = 0; b < 8; b++)
					put_pixel(x0 + b, y0 + r,
					          (bits & (0x80u >> b)) ? COL_INK : COL_PAPER);
			}
			/* reversed cell: the 8th column belongs to the highlight block */
			if (cell->rev)
				for (r = 0; r < 16; r++)
					put_pixel(x0 + 7, y0 + r, COL_INK);
		}
	}
}

/* ------------------------------------------------------------------ */
/* Chrome: tab bar on top, hint bar at the bottom                      */
/* ------------------------------------------------------------------ */
static const char *s_tab_name[6] = { "BASIC", "TEXT", "TELE", "ADDR", "SCHD", "SET" };

/* The ROM apps are numbered 1..5 like the MENU entries; the settings page is
 * tab 6.  Tab 0 means "nothing selected", which is the state the ROM's own
 * MENU screen puts us in. */
static int active_tab(void)
{
	if (g_page == PAGE_CFG || g_page == PAGE_KEYS || g_page == PAGE_ROM)
		return TAB_SET;
	if (vt_screen_is_menu())
		return 0;
	return g_tab >= 1 && g_tab <= 5 ? g_tab : 0;
}

static void draw_tabs(void)
{
	int i, x = 0;
	int act = active_tab();
	int w = g_scr_w / 6;

	fill_rect(0, 0, g_scr_w, TAB_H, COL_BAR);

	for (i = 0; i < 6; i++)
	{
		int tw = (i == 5) ? g_scr_w - x : w;
		int on = (i + 1) == act;
		int tx = x + (tw - str_w(s_tab_name[i])) / 2;

		if (on)
			fill_rect(x, 0, tw, TAB_H, COL_PAPER);
		draw_str(tx, 0, s_tab_name[i], on ? COL_INK : COL_BAR_TXT, -1);
		if (!on && i != 5)
			fill_rect(x + tw - 1, 4, 1, TAB_H - 8, COL_BAR_DIM);
		x += tw;
	}
}

static void draw_hints(void)
{
	const char *txt;
	const char *tag;
	int y = g_scr_h - HINT_H;

	fill_rect(0, y, g_scr_w, HINT_H, COL_BAR);

	if (g_page == PAGE_CFG)
		txt = "UP/DN MOVE  OK CHANGE  ESC BACK";
	else if (g_page == PAGE_KEYS)
		txt = "PRESS ANY KEY  ESC BACK";
	else if (g_page == PAGE_ROM)
		txt = "UP/DN PICK  OK LOAD  ESC BACK";
	else
		txt = "fn1-0 F1-F10  fnH SET  fnP BAR";

	draw_str(4, y, txt, COL_BAR_TXT, -1);

	/* right-hand tag: which rendering is on screen */
	tag = g_zoom == ZOOM_ONE ? "1x" :
	      g_zoom == ZOOM_TEXT_ALL ? "fill" :
	      g_zoom == ZOOM_FILL ? "str" :
	      g_zoom == ZOOM_FIT ? "fit" : "1:1";
	{
		int tx = g_scr_w - str_w(tag) - 4;

		if (tx > 4 + str_w(txt) + 8)
			draw_str(tx, y, tag, COL_BAR_DIM, -1);
	}
}

/* ------------------------------------------------------------------ */
/* Geometry                                                            */
/* ------------------------------------------------------------------ */
static int chrome_top(void)   { return g_show_tabs ? TAB_H : 0; }
static int chrome_bot(void)   { return g_show_hints ? HINT_H : 0; }

/* Largest undistorted rectangle for the 240x64 LCD inside the panel ("fit"),
 * a stretched full-screen blit ("fill"), the dot-for-dot view ("1x"), or the
 * re-typeset character grids. */
static void compute_lcd_rect(void)
{
	int top = chrome_top(), bot = chrome_bot();
	int avail_y = top, avail_h = g_scr_h - top - bot;
	int w, h;

	if (avail_h < 8)
	{
		avail_y = 0;
		avail_h = g_scr_h;
	}

	if (g_zoom == ZOOM_TEXT)
	{
		g_pitch = 16;
		w = VT_TEXT_COLS * 8;			/* 320 */
		h = VT_TEXT_ROWS * g_pitch;		/* 128 */
		if (h > avail_h)				/* squeeze the pitch, never the glyph */
		{
			g_pitch = avail_h / VT_TEXT_ROWS;
			if (g_pitch < 12)
				g_pitch = 12;
			h = VT_TEXT_ROWS * g_pitch;
		}
	}
	else if (g_zoom == ZOOM_TEXT_ALL)
	{
		g_pitch = avail_h / VT_TEXT_ROWS;
		if (g_pitch > 21)
			g_pitch = 21;
		if (g_pitch < 12)
			g_pitch = 12;
		w = VT_TEXT_COLS * 8;
		h = VT_TEXT_ROWS * g_pitch;
	}
	else if (g_zoom == ZOOM_FILL)
	{
		w = g_scr_w - 4;
		h = avail_h - 4;
	}
	else if (g_zoom == ZOOM_ONE)
	{
		w = VT_LCD_W;
		h = VT_LCD_H;
	}
	else
	{
		w = g_scr_w;
		h = w * VT_LCD_H / VT_LCD_W;
		if (h > avail_h)
		{
			h = avail_h;
			w = h * VT_LCD_W / VT_LCD_H;
		}
	}

	if (w < 1) w = 1;
	if (h < 1) h = 1;
	g_lcd_w = w;
	g_lcd_h = h;
	g_lcd_x = (g_scr_w - w) / 2;
	g_lcd_y = avail_y + (avail_h - h) / 2;
}

static void draw_machine(void)
{
	const unsigned char *bmp = vt_lcd_bitmap();
	static unsigned char col_byte[512], col_mask[512], row_src[512];
	int cmax = g_lcd_w < 512 ? g_lcd_w : 512;
	int rmax = g_lcd_h < 512 ? g_lcd_h : 512;
	int x, y, i;

	if (g_zoom == ZOOM_TEXT || g_zoom == ZOOM_TEXT_ALL)
	{
		fill_rect(0, chrome_top(), g_scr_w, g_scr_h - chrome_top() - chrome_bot(), COL_PAPER);
		draw_text(g_lcd_x, g_lcd_y, g_pitch);
		return;
	}

	/* destination column -> source byte + bit inside the 240x64 bitmap */
	for (i = 0; i < cmax; i++)
	{
		int sx = i * VT_LCD_W / g_lcd_w;

		col_byte[i] = (unsigned char) (sx >> 3);
		col_mask[i] = (unsigned char) (0x80 >> (sx & 7));
	}
	for (i = 0; i < rmax; i++)
		row_src[i] = (unsigned char) (i * VT_LCD_H / g_lcd_h);

	/* backdrop, then a thin bezel around the scaled LCD */
	fill_rect(0, 0, g_scr_w, g_scr_h, COL_BODY);
	fill_rect(g_lcd_x - 3, g_lcd_y - 3, g_lcd_w + 6, g_lcd_h + 6, COL_BEZEL);
	fill_rect(g_lcd_x - 1, g_lcd_y - 1, g_lcd_w + 2, g_lcd_h + 2, COL_PAPER);

	for (y = 0; y < rmax; y++)
	{
		const unsigned char *row = bmp + (size_t) row_src[y] * VT_LCD_STRIDE;

		for (x = 0; x < cmax; x++)
			put_pixel(g_lcd_x + x, g_lcd_y + y,
			          (row[col_byte[x]] & col_mask[x]) ? COL_INK : COL_PAPER);
	}
}

/* ------------------------------------------------------------------ */
/* Settings page                                                       */
/* ------------------------------------------------------------------ */
static const char *zoom_name(int z)
{
	return z == ZOOM_TEXT     ? "text" :
	       z == ZOOM_TEXT_ALL ? "textall" :
	       z == ZOOM_FILL     ? "fill" :
	       z == ZOOM_FIT      ? "fit" :
	       z == ZOOM_ONE      ? "1x" : "text";
}

static const char *model_name(int m)
{
	switch (m)
	{
	case MODEL_M102:   return "M102";
	case MODEL_T200:   return "T200";
	case MODEL_M10:    return "M10";
	case MODEL_PC8201: return "PC8201";
	case MODEL_KC85:   return "KC85";
	case MODEL_PC8300: return "PC8300";
	default:           return "M100";
	}
}

/* Every machine the upstream VirtualT core knows about.  The directory name is
 * what get_rom_path() builds, so it must match roms/<DIR>/<DIR>rom.bin. */
static const struct
{
	int         id;
	const char *idname;		/* --model / ROM= spelling                 */
	const char *dir;		/* roms/<dir>/<dir>rom.bin                 */
	const char *label;		/* short name for the settings page        */
	const char *note;		/* what the machine actually is            */
}
s_models[] =
{
	{ MODEL_M100,   "m100",   "M100",   "M100",   "TRS-80 Model 100" },
	{ MODEL_M102,   "m102",   "M102",   "M102",   "TRS-80 Model 102" },
	{ MODEL_T200,   "t200",   "T200",   "T200",   "Tandy 200" },
	{ MODEL_M10,    "m10",    "M10",    "M10",    "Olivetti M10" },
	{ MODEL_PC8201, "pc8201", "PC8201", "PC8201", "NEC PC-8201" },
	{ MODEL_KC85,   "kc85",   "KC85",   "KC85",   "Kyocera KC-85" },
	{ MODEL_PC8300, "pc8300", "PC8300", "PC8300", "NEC PC-8300" }
};

#define MODEL_COUNT ((int) (sizeof(s_models) / sizeof(s_models[0])))

/* Index in s_models[] for a model id (0 = M100 when unknown). */
static int model_index(int id)
{
	int i;

	for (i = 0; i < MODEL_COUNT; i++)
		if (s_models[i].id == id)
			return i;
	return 0;
}

/* Is roms/<DIR>/<DIR>rom.bin on disk? */
static int model_available(int idx)
{
	char file[512];
	FILE *f;

	if (g_rom_dir == NULL)
		return 0;
	snprintf(file, sizeof(file), "%s/%s/%srom.bin",
	         g_rom_dir, s_models[idx].dir, s_models[idx].dir);
	f = fopen(file, "rb");
	if (f == NULL)
		return 0;
	fclose(f);
	return 1;
}

/* Which machines this port can actually drive.  The T200 has its own LCD
 * controller (8 KB display RAM, 40x16 characters) that the M100 display model
 * in port/vt_display.c does not implement, so it is listed but not loadable.
 * The Olivetti M10 boots fine, but its ROM carries a different character
 * generator, so the 1:1 re-typeset text mode cannot decode it: the M10 always
 * runs in "1x" (raw 240x64 pixels, still unscaled). */
static int model_supported(int idx)
{
	return s_models[idx].id != MODEL_T200;
}

static int model_text_ok(int idx)
{
	return s_models[idx].id != MODEL_M10 && s_models[idx].id != MODEL_T200;
}

#define CFG_PER_PAGE 4

/* Every adjustable knob of the port, in menu order.  Four per page at 2x
 * text, so ten items become three pages: DISPLAY / MACHINE / SYSTEM. */
enum {
	CFG_SCALE = 0,
	CFG_TABS,
	CFG_HINTS,
	CFG_KEYTEST,
	CFG_ROM,
	CFG_SPEED,
	CFG_RESET,
	CFG_COLD,
	CFG_POWER,
	CFG_ABOUT,
	CFG_COUNT
};

#define CFG_PAGES ((CFG_COUNT + CFG_PER_PAGE - 1) / CFG_PER_PAGE)

static const char *cfg_label(int i)
{
	switch (i)
	{
	case CFG_SCALE:   return "SCALE";
	case CFG_TABS:    return "TAB BAR";
	case CFG_HINTS:   return "HINT BAR";
	case CFG_KEYTEST: return "KEY TEST";
	case CFG_ROM:     return "ROM";
	case CFG_SPEED:   return "CPU SPEED";
	case CFG_RESET:   return "RESET";
	case CFG_COLD:    return "COLD BOOT";
	case CFG_POWER:   return "POWER OFF";
	case CFG_ABOUT:   return "ABOUT";
	default:          return "";
	}
}

static void cfg_value(int i, char *buf, int len)
{
	switch (i)
	{
	case CFG_SCALE:   snprintf(buf, len, "%s", zoom_name(g_zoom));            break;
	case CFG_TABS:    snprintf(buf, len, "%s", g_show_tabs ? "ON" : "OFF");  break;
	case CFG_HINTS:   snprintf(buf, len, "%s", g_show_hints ? "ON" : "OFF"); break;
	case CFG_KEYTEST: snprintf(buf, len, ">");                               break;
	case CFG_ROM:     snprintf(buf, len, "%s >", model_name(g_model));       break;
	case CFG_SPEED:   snprintf(buf, len, "%s", fullspeed ? "TURBO" : "NORMAL"); break;
	case CFG_RESET:   snprintf(buf, len, ">");                               break;
	case CFG_COLD:    snprintf(buf, len, ">");                               break;
	case CFG_POWER:   snprintf(buf, len, ">");                               break;
	case CFG_ABOUT:   snprintf(buf, len, ">");                               break;
	default:          buf[0] = 0;                                            break;
	}
}

static void save_conf(void);
static void restart_self(void);

/* Modal menu chrome: no tab bar (the menu needs the height), one header line
 * with the page counter, one hint line at the bottom. */
static void draw_hint_line(const char *txt);

static void draw_menu_frame(const char *title, const char *counter)
{
	fill_rect(0, 0, g_scr_w, g_scr_h, COL_PAPER);
	fill_rect(0, 0, g_scr_w, 16, COL_BEZEL);
	draw_str(4, 0, title, COL_BODY, -1);
	if (counter != NULL && counter[0] != 0)
		draw_str(g_scr_w - str_w(counter) - 8, 0, counter, COL_BODY, -1);
}

static void draw_cfg(void)
{
	char val[24];
	char page[16];
	int i;

	snprintf(page, sizeof(page), "%d/%d", g_cfg_sel / CFG_PER_PAGE + 1, CFG_PAGES);
	draw_menu_frame("SETTINGS", page);

	for (i = 0; i < CFG_PER_PAGE; i++)
	{
		int idx = (g_cfg_sel / CFG_PER_PAGE) * CFG_PER_PAGE + i;
		int y = 20 + i * 32;
		int sel = idx == g_cfg_sel;

		if (idx >= CFG_COUNT)
			break;

		if (sel)
			fill_rect(0, y, g_scr_w, 32, COL_BAR);

		draw_str2(4, y, cfg_label(idx), sel ? COL_PAPER : COL_INK, -1);

		cfg_value(idx, val, sizeof(val));
		draw_str2(g_scr_w - str_w2(val) - 6, y, val,
		          sel ? COL_PAPER : COL_BEZEL, -1);
	}

	draw_hint_line("UP/DN  OK CHANGE  ESC BACK");
}

static void cfg_change(int dir)
{
	(void) dir;

	switch (g_cfg_sel)
	{
	case CFG_SCALE:
		g_zoom = g_zoom == ZOOM_TEXT ? ZOOM_TEXT_ALL :
		         g_zoom == ZOOM_TEXT_ALL ? ZOOM_ONE : ZOOM_TEXT;
		compute_lcd_rect();
		save_conf();
		break;
	case CFG_TABS:
		g_show_tabs = !g_show_tabs;
		compute_lcd_rect();
		save_conf();
		break;
	case CFG_HINTS:
		g_show_hints = !g_show_hints;
		compute_lcd_rect();
		save_conf();
		break;
	case CFG_KEYTEST:
		g_page = PAGE_KEYS;
		break;
	case CFG_ROM:
		g_page = PAGE_ROM;			/* pick a machine, then reboot */
		g_rom_sel = model_index(g_model);
		break;
	case CFG_SPEED:
		/* upstream: 0 = paced at the real ~2.4 MHz, 3 = as fast as the
		 * host can go (the ROM then feels instant instead of 1983-slow) */
		fullspeed = fullspeed ? 0 : 3;
		save_conf();
		break;
	case CFG_RESET:
		vt_key_release_all();
		vt_core_reset();
		g_page = PAGE_MACHINE;
		g_tab = 0;
		break;
	case CFG_COLD:
		/* exec ourselves: RAM starts empty again, exactly like a cold boot */
		save_conf();
		restart_self();
		break;
	case CFG_POWER:
		/* what the Model 100 OFF key does: leave the emulator */
		vt_key_release_all();
		vt_request_exit();
		break;
	case CFG_ABOUT:
		g_page = PAGE_ABOUT;
		break;
	default:
		break;
	}
}

/* ------------------------------------------------------------------ */
/* ROM / machine picker                                                */
/* ------------------------------------------------------------------ */
static void draw_rom(void)
{
	char line[48];
	int i;
	int first = (g_rom_sel / CFG_PER_PAGE) * CFG_PER_PAGE;

	fill_rect(0, 0, g_scr_w, g_scr_h, COL_PAPER);
	fill_rect(0, 0, g_scr_w, 16, COL_BEZEL);
	draw_str(4, 0, "MACHINE", COL_BODY, -1);
	snprintf(line, sizeof(line), "%d/%d", g_rom_sel / CFG_PER_PAGE + 1,
	         (MODEL_COUNT + CFG_PER_PAGE - 1) / CFG_PER_PAGE);
	draw_str(g_scr_w - str_w(line) - 8, 0, line, COL_BODY, -1);

	for (i = 0; i < CFG_PER_PAGE; i++)
	{
		int idx = first + i;
		int y = 20 + i * 32;
		int sel, have, ok;
		const char *note;

		if (idx >= MODEL_COUNT)
			break;

		sel = idx == g_rom_sel;
		have = model_available(idx);
		ok = model_supported(idx);

		if (!have)
			note = "no rom";
		else if (!ok)
			note = "no LCD";
		else if (!model_text_ok(idx))
			note = "1x";
		else
			note = "";

		if (sel)
			fill_rect(0, y, g_scr_w, 32, COL_BAR);

		if (note[0] != 0)
			snprintf(line, sizeof(line), "%s %s", s_models[idx].label, note);
		else
			snprintf(line, sizeof(line), "%s", s_models[idx].label);
		draw_str2(4, y, line, sel ? COL_PAPER : (have && ok ? COL_INK : COL_BEZEL), -1);

		draw_str2(g_scr_w - str_w2(s_models[idx].id == g_model ? "SET" : "") - 4, y,
		          s_models[idx].id == g_model ? "SET" : "",
		          sel ? COL_PAPER : COL_BEZEL, -1);
	}

	draw_hint_line("UP/DN  OK LOAD  ESC BACK");
}

/* About page: what the port is, what the panel is, where the ROMs live. */
static void draw_about(void)
{
	char line[64];

	draw_menu_frame("ABOUT", "");
	draw_str2(4, 20, "VirtualT 1.0.6", COL_INK, -1);
	snprintf(line, sizeof(line), "%s", s_models[model_index(g_model)].note);
	draw_str2(4, 52, line, COL_INK, -1);
	snprintf(line, sizeof(line), "%dx%d  %dbpp", g_scr_w, g_scr_h, g_fb_bpp);
	draw_str2(4, 84, line, COL_INK, -1);
	draw_str2(4, 116, fullspeed ? "CPU TURBO" : "CPU 2.4MHZ", COL_INK, -1);
	draw_hint_line("ESC BACK");
}

static void restart_self(void)
{
	if (g_fb_map != NULL)
	{
		if (g_virtual)
			free(g_fb_map);
		else
			munmap(g_fb_map, g_fb_len);
		g_fb_map = NULL;
	}
	if (g_fb_fd >= 0)
	{
		close(g_fb_fd);
		g_fb_fd = -1;
	}
	if (g_in_fd >= 0)
	{
		close(g_in_fd);
		g_in_fd = -1;
	}

	if (g_argv != NULL)
		execv("/proc/self/exe", g_argv);

	_exit(0);
}

/* ------------------------------------------------------------------ */
/* Key tester page                                                     */
/* ------------------------------------------------------------------ */
static const char *key_name(unsigned short code)
{
	static char buf[12];
	static const struct { unsigned short c; const char *n; } tab[] = {
		{ KEY_ESC, "ESC" }, { KEY_TAB, "TAB" }, { KEY_ENTER, "ENTER" },
		{ KEY_BACKSPACE, "BKSP" }, { KEY_SPACE, "SPACE" },
		{ KEY_LEFTSHIFT, "LSHIFT" }, { KEY_LEFTCTRL, "LCTRL" },
		{ KEY_LEFTALT, "LALT" }, { KEY_UP, "UP" }, { KEY_DOWN, "DOWN" },
		{ KEY_LEFT, "LEFT" }, { KEY_RIGHT, "RIGHT" },
		{ KEY_INSERT, "INS" }, { KEY_DELETE, "DEL" },
		{ KEY_HOME, "HOME" }, { KEY_END, "END" },
		{ KEY_PAGEUP, "PGUP" }, { KEY_PAGEDOWN, "PGDN" },
		{ 383, "FN" }, { 389, "SYM" }
	};
	size_t i;

	for (i = 0; i < sizeof(tab) / sizeof(tab[0]); i++)
		if (tab[i].c == code)
			return tab[i].n;

	if (code >= KEY_A && code <= KEY_Z)
	{
		snprintf(buf, sizeof(buf), "%c", 'A' + (code - KEY_A));
		return buf;
	}
	if (code >= KEY_1 && code <= KEY_9)
	{
		snprintf(buf, sizeof(buf), "%c", '1' + (code - KEY_1));
		return buf;
	}
	if (code == KEY_0)
		return "0";
	if (code >= KEY_F1 && code <= KEY_F10)
	{
		snprintf(buf, sizeof(buf), "F%d", code - KEY_F1 + 1);
		return buf;
	}
	if (code == KEY_F11) return "F11";
	if (code == KEY_F12) return "F12";
	return NULL;
}

static void draw_hint_line(const char *txt)
{
	fill_rect(0, g_scr_h - 16, g_scr_w, 16, COL_BEZEL);
	draw_str(4, g_scr_h - 16, txt, COL_BODY, -1);
}

static void draw_keys(void)
{
	int i;

	if (g_last_count == 0)
	{
		draw_menu_frame("KEY TEST", "");
		draw_str2(4, 60, "PRESS A KEY", COL_BEZEL, -1);
		draw_hint_line("ESC BACK");
		return;
	}

	draw_menu_frame("KEY TEST", "");

	for (i = 0; i < 4; i++)
	{
		int y = 20 + i * 32;
		int idx = (g_last_count - 1 - i) % 6;
		char line[32];
		const char *nm;
		int ch;

		if (idx < 0)
			continue;
		if (i >= g_last_count)
			break;

		nm = key_name(g_last_code[idx]);
		ch = key_char_ascii(g_last_code[idx]);

		if (nm != NULL && ch > 32)
			snprintf(line, sizeof(line), "%-5s %d '%c'", nm, g_last_code[idx], ch);
		else if (nm != NULL)
			snprintf(line, sizeof(line), "%-5s %d", nm, g_last_code[idx]);
		else if (ch > 32)
			snprintf(line, sizeof(line), "%d '%c'", g_last_code[idx], ch);
		else
			snprintf(line, sizeof(line), "%d", g_last_code[idx]);

		draw_str2(4, y, line, i == 0 ? COL_INK : COL_BEZEL, -1);
	}

	draw_hint_line("PRESS ANY KEY   ESC BACK");
}

/* ------------------------------------------------------------------ */
/* Panel and keyboard discovery                                        */
/* ------------------------------------------------------------------ */
static const char *find_fb(void)
{
	static char name[64];
	const char *env = getenv("VT_FB");
	FILE *f = fopen("/proc/fb", "r");
	char line[256];
	int first = -1, want = -1;
	int i;

	if (env != NULL && *env != '\0')
	{
		snprintf(name, sizeof(name), "%s", env);
		return name;
	}

	if (f != NULL)
	{
		while (fgets(line, sizeof(line), f) != NULL)
		{
			int idx;

			if (sscanf(line, "%d", &idx) != 1)
				continue;
			if (first < 0)
				first = idx;
			if (strstr(line, "st7789") != NULL)
			{
				want = idx;
				break;
			}
			if (want < 0 && (strstr(line, "panel") != NULL || strstr(line, "mipi") != NULL ||
			                 strstr(line, "dbid") != NULL || strstr(line, "ili9") != NULL))
				want = idx;
		}
		fclose(f);
	}

	if (want < 0)
	{
		for (i = 0; i < 4; i++)
		{
			struct fb_var_screeninfo vi;
			char probe[32];
			int fd;

			snprintf(probe, sizeof(probe), "/dev/fb%d", i);
			fd = open(probe, O_RDONLY);
			if (fd < 0)
				continue;
			if (ioctl(fd, FBIOGET_VSCREENINFO, &vi) == 0 &&
			    vi.xres == SCR_W_DEFAULT && vi.yres == SCR_H_DEFAULT)
				want = i;
			close(fd);
			if (want >= 0)
				break;
		}
	}

	if (want < 0)
		want = first;
	if (want < 0)
		return NULL;

	snprintf(name, sizeof(name), "/dev/fb%d", want);
	return name;
}

static const char *find_keyboard(void)
{
	static const char *paths[] = {
		"/dev/input/by-path/platform-3f804000.i2c-event",
		NULL
	};
	int i;

	for (i = 0; paths[i] != NULL; i++)
		if (access(paths[i], R_OK) == 0)
			return paths[i];

	/* fall back to the first event device that reports keys */
	{
		DIR *d = opendir("/dev/input");
		struct dirent *e;
		static char name[64];

		if (d == NULL)
			return NULL;
		while ((e = readdir(d)) != NULL)
		{
			if (strncmp(e->d_name, "event", 5) != 0)
				continue;
			snprintf(name, sizeof(name), "/dev/input/%.40s", e->d_name);
			closedir(d);
			return name;
		}
		closedir(d);
	}
	return NULL;
}

/* ------------------------------------------------------------------ */
/* CardputerZero key map                                               */
/*                                                                     */
/* The TCA8418 matrix is wired as 5 rows x 10 columns and the driver   */
/* resolves the three modifier layers itself (sym / shift / fn), so    */
/* what arrives here are already final key codes:                      */
/*                                                                     */
/*   base   KEY_A..KEY_Z, KEY_1..KEY_0, space, enter, bksp, tab, esc   */
/*   sym    the 32 codes listed below - the driver reuses the US       */
/*          punctuation codes for the blue legends, see               */
/*          /usr/share/keymaps/tca8418_keypad_m5stack_keymap.map      */
/*   fn     F1..F12, arrows, INS/DEL, media, brightness               */
/*                                                                     */
/* There is no punctuation on the base layer at all: every symbol is   */
/* sym+key, exactly as printed on the keycaps.                        */
/* ------------------------------------------------------------------ */
static const struct { unsigned short code; char ch; } s_sym_keys[] = {
	{ 26, '!' }, { 27, '@' }, { 39, '#' }, { 40, '$' }, { 41, '%' },
	{ 43, '^' }, { 51, '&' }, { 52, '*' }, { 53, '(' }, { 94, ')' },
	{ 55, '~' }, { 69, '`' }, { 70, '_' }, { 71, '-' }, { 72, '+' },
	{ 73, '=' }, { 74, '[' }, { 75, ']' }, { 76, '{' }, { 77, '}' },
	{ 79, ';' }, { 80, ':' }, { 81, '\'' }, { 82, '"' }, { 83, '<' },
	{ 85, '>' }, { 86, '\\' }, { 89, '|' }, { 90, ',' }, { 91, '.' },
	{ 92, '/' }, { 93, '?' },
	{ 0, 0 }
};

/* Shifted forms of the base digit row: ! @ # $ % ^ & * ( ) */
static const char s_shift_digit[10] = { '!', '@', '#', '$', '%', '^', '&', '*', '(', ')' };

/* The letters, spelled out: Linux KEY_A..KEY_Z are NOT contiguous (Q..P is
 * 16..25, A..L is 30..38, Z..M is 44..50), so a range check would swallow the
 * sym-layer codes 39, 40, 41 and 43 - which are exactly the '#', '$', '%' and
 * '^' keys of the CardputerZero top row - and turn them into d, e, f, h. */
static const struct { unsigned short code; char ch; } s_alpha[] = {
	{ KEY_Q, 'q' }, { KEY_W, 'w' }, { KEY_E, 'e' }, { KEY_R, 'r' },
	{ KEY_T, 't' }, { KEY_Y, 'y' }, { KEY_U, 'u' }, { KEY_I, 'i' },
	{ KEY_O, 'o' }, { KEY_P, 'p' },
	{ KEY_A, 'a' }, { KEY_S, 's' }, { KEY_D, 'd' }, { KEY_F, 'f' },
	{ KEY_G, 'g' }, { KEY_H, 'h' }, { KEY_J, 'j' }, { KEY_K, 'k' },
	{ KEY_L, 'l' },
	{ KEY_Z, 'z' }, { KEY_X, 'x' }, { KEY_C, 'c' }, { KEY_V, 'v' },
	{ KEY_B, 'b' }, { KEY_N, 'n' }, { KEY_M, 'm' },
	{ 0, 0 }
};

/* What each base key produces while SYM is held.  This is the blue legend on
 * the keycaps, i.e. the keymap1 layer of the device tree.  It is only used
 * when the kernel hands us a *base* code while SYM is down (drivers differ in
 * whether the layer switch happens in the kernel or in userspace). */
static const struct { unsigned short code; char ch; } s_sym_of_base[] = {
	{ KEY_1, '!' }, { KEY_2, '@' }, { KEY_3, '#' }, { KEY_4, '$' },
	{ KEY_5, '%' }, { KEY_6, '^' }, { KEY_7, '&' }, { KEY_8, '*' },
	{ KEY_9, '(' }, { KEY_0, ')' },
	{ KEY_Q, '~' }, { KEY_W, '`' }, { KEY_E, '_' }, { KEY_R, '-' },
	{ KEY_T, '+' }, { KEY_Y, '=' }, { KEY_U, '[' }, { KEY_I, ']' },
	{ KEY_O, '{' }, { KEY_P, '}' },
	{ KEY_A, ';' }, { KEY_S, ':' }, { KEY_D, '\'' }, { KEY_G, '"' },
	{ KEY_H, '<' }, { KEY_J, '>' }, { KEY_K, '\\' }, { KEY_L, '|' },
	{ KEY_V, ',' }, { KEY_B, '.' }, { KEY_N, '/' }, { KEY_M, '?' },
	{ 0, 0 }
};

static int g_shift_host = 0;    /* the shift key is down on the device      */
static int g_sym_host = 0;      /* the SYM key (code 389) is down           */

/* Plain character produced by a key code, before shift is applied. */
static int key_char_ascii(unsigned short code)
{
	int i;

	for (i = 0; s_alpha[i].code != 0; i++)
		if (s_alpha[i].code == code)
			return s_alpha[i].ch;

	if (code >= KEY_1 && code <= KEY_9)
		return '1' + (code - KEY_1);
	if (code == KEY_0)
		return '0';
	if (code == KEY_SPACE)
		return ' ';
	if (code == KEY_ENTER)
		return '\r';
	if (code == KEY_TAB)
		return '\t';

	for (i = 0; s_sym_keys[i].code != 0; i++)
		if (s_sym_keys[i].code == code)
			return s_sym_keys[i].ch;

	return -1;
}

/* Character when SYM is held on a keyboard whose driver does not switch the
 * layer itself. */
static int key_char_sym(unsigned short code)
{
	int i;

	for (i = 0; s_sym_of_base[i].code != 0; i++)
		if (s_sym_of_base[i].code == code)
			return s_sym_of_base[i].ch;
	return -1;
}

/* Character after the shift and SYM keys have been taken into account. */
static int key_char_shifted(unsigned short code, int shift)
{
	int ch;

	if (g_sym_host)
	{
		int s = key_char_sym(code);

		if (s >= 0)
			ch = s;
		else
			ch = key_char_ascii(code);	/* already a sym-layer code */
	}
	else
		ch = key_char_ascii(code);

	if (!shift || ch < 0)
		return ch;

	if (ch >= 'a' && ch <= 'z')
		return ch - 'a' + 'A';
	if (ch >= '1' && ch <= '9')
		return s_shift_digit[ch - '1'];
	if (ch == '0')
		return s_shift_digit[9];
	if (ch == '/')
		return '?';
	if (ch == ',')
		return '<';
	if (ch == '.')
		return '>';
	if (ch == ';')
		return ':';
	if (ch == '\'')
		return '"';
	if (ch == '-')
		return '_';
	if (ch == '=')
		return '+';
	if (ch == '[')
		return '{';
	if (ch == ']')
		return '}';
	if (ch == '\\')
		return '|';
	if (ch == '`')
		return '~';
	return ch;
}

/* ---- host side actions -------------------------------------------- */

static void start_macro(const char *keys, double t);
static void jump_app(int idx, double t);
static void cycle_scale(void);

static void remember_key(unsigned short code)
{
	g_last_code[g_last_count % 6] = code;
	g_last_count++;
}

/* Returns 1 when the key was consumed by the UI. */
static int ui_key(unsigned short code)
{
	if (g_page == PAGE_CFG)
	{
		switch (code)
		{
		case KEY_UP:
			g_cfg_sel = (g_cfg_sel + CFG_COUNT - 1) % CFG_COUNT;
			return 1;
		case KEY_DOWN:
			g_cfg_sel = (g_cfg_sel + 1) % CFG_COUNT;
			return 1;
		case KEY_LEFT:
			g_cfg_sel = (g_cfg_sel + CFG_COUNT - CFG_PER_PAGE) % CFG_COUNT;
			return 1;
		case KEY_RIGHT:
			g_cfg_sel = (g_cfg_sel + CFG_PER_PAGE) % CFG_COUNT;
			return 1;
		case KEY_ENTER:
		case KEY_SPACE:
			cfg_change(1);
			return 1;
		case KEY_ESC:
			g_page = PAGE_MACHINE;
			return 1;
		default:
			return 0;
		}
	}

	if (g_page == PAGE_KEYS)
	{
		if (code == KEY_ESC)
			g_page = PAGE_CFG;
		return 1;
	}

	if (g_page == PAGE_ABOUT)
	{
		if (code == KEY_ESC || code == KEY_ENTER || code == KEY_SPACE)
			g_page = PAGE_CFG;
		return 1;
	}

	if (g_page == PAGE_ROM)
	{
		switch (code)
		{
		case KEY_UP:
			g_rom_sel = (g_rom_sel + MODEL_COUNT - 1) % MODEL_COUNT;
			return 1;
		case KEY_DOWN:
			g_rom_sel = (g_rom_sel + 1) % MODEL_COUNT;
			return 1;
		case KEY_ENTER:
		case KEY_SPACE:
			if (model_available(g_rom_sel) && model_supported(g_rom_sel))
			{
				g_model = s_models[g_rom_sel].id;
				/* the M10 font is not the Model 100 one: stay at 1x */
				if (!model_text_ok(g_rom_sel))
					g_zoom = ZOOM_ONE;
				save_conf();
				restart_self();
			}
			return 1;
		case KEY_ESC:
			g_page = PAGE_CFG;
			return 1;
		default:
			return 1;
		}
	}

	return 0;
}

/* Map one evdev key code onto the emulated machine or the UI.  `down` is only
 * ever 1 for a fresh press: auto-repeat is filtered by the caller. */
static int handle_key(unsigned short code, int down)
{
	static int esc_down = 0;
	static double esc_time = 0.0;
	double t = now_ms();
	unsigned long special = 0;
	int ch;

	if (down)
		remember_key(code);

	/* Shift stays a frontend-side state: every character that needs it
	 * presses MT_SHIFT for as long as the key is held (vt_key_char), which
	 * keeps the ROM's scan-code view consistent. */
	if (code == KEY_LEFTSHIFT || code == KEY_RIGHTSHIFT)
	{
		g_shift_host = down;
		return 1;
	}

	/* SYM (389) and FN (383) are CardputerZero-only codes: FN is consumed by
	 * the kernel's layer logic (it arrives as F1..F12 / arrows), SYM is
	 * tracked here so that a driver which leaves the layer switch to
	 * userspace still produces the blue keycap symbols. */
	if (code == 389)
	{
		g_sym_host = down;
		return 1;
	}
	if (code == 383)
		return 1;

	if (code == KEY_ESC)
	{
		if (g_page != PAGE_MACHINE)
		{
			if (down)
				ui_key(code);
			return 1;
		}
		if (down)
		{
			esc_down = 1;
			esc_time = t;
		}
		else if (esc_down)
		{
			esc_down = 0;
			if (t - esc_time >= ESC_LONG_MS)
			{
				vt_request_exit();
				return 1;
			}
			tap_special(MT_ESC);
		}
		return 1;
	}

	/* Function row.  The fn layer of the CardputerZero TCA8418 sends
	 * F1..F10 for fn+1..fn+0, and these are now handed to the machine
	 * itself: on a Tandy/Model 100 that is exactly what the function keys
	 * are for, and the ROM's own labels (TEXT, TELCOM, BASIC programs)
	 * start working.  F9/F10 exist on the Tandy 20x line as LABEL/PRINT,
	 * so they are passed through as well.
	 *
	 * The frontend keeps the keys the ROM has no code for:
	 *   fn+H  HELP    -> this menu
	 *   fn+J  SYSRQ   -> back to the ROM MENU
	 *   fn+O  F11     -> key tester
	 *   fn+P  F12     -> hint bar on/off
	 *   fn+K/L/N/M  HOME/END/PGUP/PGDN -> arrow cluster (some users expect it)
	 */
	if (code >= KEY_F1 && code <= KEY_F10)
	{
		int n = code - KEY_F1;
		unsigned long fkey = n < 8 ? (MT_F1 << n)
		                           : (n == 8 ? MT_LABEL : MT_PRINT);

		if (g_page != PAGE_MACHINE)
		{
			if (down)
				ui_key(code);
			return 1;
		}
		vt_key_special(fkey, down);
		return 1;
	}

	if (code == KEY_F11)				/* fn+O: key tester */
	{
		if (down)
			g_page = (g_page == PAGE_KEYS) ? PAGE_MACHINE : PAGE_KEYS;
		return 1;
	}

	if (code == KEY_F12)				/* fn+P: hint bar */
	{
		if (down)
		{
			g_show_hints = !g_show_hints;
			compute_lcd_rect();
			save_conf();
		}
		return 1;
	}

	if (code == KEY_HELP)				/* fn+H: the menu */
	{
		if (down)
		{
			g_page = (g_page == PAGE_CFG) ? PAGE_MACHINE : PAGE_CFG;
			g_cfg_sel = 0;
		}
		return 1;
	}

	if (code == KEY_SYSRQ)				/* fn+J: back to the ROM MENU */
	{
		if (down)
		{
			vt_key_release_all();
			vt_core_reset();
			g_macro_ch.s = NULL;
			g_pending_app = 0;
			g_pending_home = 1;
			g_pending_at = t + 3500.0;
			g_page = PAGE_MACHINE;
			g_tab = 0;
		}
		return 1;
	}

	if (code == KEY_HOME || code == KEY_END || code == KEY_PAGEUP || code == KEY_PAGEDOWN)
	{
		unsigned long arrow = code == KEY_HOME ? MT_UP :
		                      code == KEY_END ? MT_DOWN :
		                      code == KEY_PAGEUP ? MT_LEFT : MT_RIGHT;

		if (g_page != PAGE_MACHINE)
		{
			if (down)
				ui_key(code == KEY_HOME ? KEY_UP : code == KEY_END ? KEY_DOWN :
				       code == KEY_PAGEUP ? KEY_LEFT : KEY_RIGHT);
			return 1;
		}
		vt_key_special(arrow, down);
		return 1;
	}

	/* Media / brightness keys of the fn layer have no Model 100 meaning. */
	if (code == 113 || code == 114 || code == 115 ||
	    code == 163 || code == 164 || code == 165 ||
	    code == 224 || code == 225)
		return 1;

	if (g_page != PAGE_MACHINE)
	{
		if (down)
			ui_key(code);
		return 1;
	}

	switch (code)
	{
	case KEY_ENTER:      special = MT_ENTER; break;
	case KEY_BACKSPACE:  special = MT_BKSP;  break;
	case KEY_TAB:        special = MT_TAB;   break;
	case KEY_UP:         special = MT_UP;    break;
	case KEY_DOWN:       special = MT_DOWN;  break;
	case KEY_LEFT:       special = MT_LEFT;  break;
	case KEY_RIGHT:      special = MT_RIGHT; break;
	case KEY_INSERT:     special = MT_INS;   break;
	case KEY_DELETE:     special = MT_DEL;   break;
	case KEY_LEFTCTRL:
	case KEY_RIGHTCTRL:  special = MT_CTRL;  break;
	default:             special = 0;        break;
	}

	if (special != 0)
	{
		vt_key_special(special, down);
		return 1;
	}

	ch = key_char_shifted(code, g_shift_host);
	if (ch < 0)
		return 0;

	vt_key_char(ch, down);
	return 1;
}

/* ------------------------------------------------------------------ */
/* Display scale                                                       */
/* ------------------------------------------------------------------ */
static void save_conf(void)
{
	FILE *f;
	char out[2048];
	char buf[2048];
	size_t n = 0, used = 0;
	int have[5] = { 0, 0, 0, 0, 0 };

	if (g_conf == NULL || g_conf[0] == 0)
		return;

	f = fopen(g_conf, "rb");
	if (f != NULL)
	{
		n = fread(buf, 1, sizeof(buf) - 1, f);
		fclose(f);
		buf[n] = 0;
	}
	else
		buf[0] = 0;

	/* copy every line that is not one of ours, then append ours */
	{
		char *p = buf;

		while (*p != 0 && used < sizeof(out) - 64)
		{
			char *eol = strchr(p, '\n');
			size_t len = eol != NULL ? (size_t) (eol - p) : strlen(p);

			if (len >= 6 && strncmp(p, "SPEED=", 6) == 0)
		{
			fullspeed = atoi(p + 6) ? 3 : 0;
		}
		else if (len >= 6 && strncmp(p, "SCALE=", 6) == 0)
				have[0] = 1;
			else if (len >= 5 && strncmp(p, "TABS=", 5) == 0)
				have[1] = 1;
			else if (len >= 6 && strncmp(p, "HINTS=", 6) == 0)
				have[2] = 1;
			else if (len >= 4 && strncmp(p, "ROM=", 4) == 0)
				have[3] = 1;
			else if (len >= 6 && strncmp(p, "SPEED=", 6) == 0)
				have[4] = 1;
			else
			{
				memcpy(out + used, p, len);
				used += len;
				out[used++] = '\n';
			}
			if (eol == NULL)
				break;
			p = eol + 1;
		}
	}

	used += snprintf(out + used, sizeof(out) - used, "SCALE=%s\n", zoom_name(g_zoom));
	used += snprintf(out + used, sizeof(out) - used, "TABS=%d\n", g_show_tabs ? 1 : 0);
	used += snprintf(out + used, sizeof(out) - used, "HINTS=%d\n", g_show_hints ? 1 : 0);
	used += snprintf(out + used, sizeof(out) - used, "ROM=%s\n",
	                 s_models[model_index(g_model)].idname);
	used += snprintf(out + used, sizeof(out) - used, "SPEED=%d\n", fullspeed ? 3 : 0);

	f = fopen(g_conf, "wb");
	if (f == NULL)
	{
		fprintf(stderr, "vtz: cannot write %s: %s\n", g_conf, strerror(errno));
		return;
	}
	fwrite(out, 1, used, f);
	fclose(f);
	fprintf(stderr, "vtz: saved scale=%s tabs=%d hints=%d to %s\n",
	        zoom_name(g_zoom), g_show_tabs, g_show_hints, g_conf);
	(void) have;
}

static void cycle_scale(void)
{
	/* Only 1:1 renderings are reachable from the device: the font stays
	 * byte-identical in every step, only the line pitch changes.  The old
	 * stretched modes remain available through --scale for comparison. */
	g_zoom = g_zoom == ZOOM_TEXT     ? ZOOM_TEXT_ALL :
	         g_zoom == ZOOM_TEXT_ALL ? ZOOM_ONE :
	         g_zoom == ZOOM_ONE      ? ZOOM_TEXT : ZOOM_TEXT;
	compute_lcd_rect();
	save_conf();
}

/* ------------------------------------------------------------------ */
/* ROM menu jumps                                                      */
/* ------------------------------------------------------------------ */
static void start_macro(const char *keys, double t)
{
	snprintf(g_macro_buf, sizeof(g_macro_buf), "%s", keys);
	memset(&g_macro_ch, 0, sizeof(g_macro_ch));
	g_macro_ch.s = g_macro_buf;
	g_macro_ch.next = t;
}

/* Walk the ROM's own MENU highlight to entry 1..5 and press ENTER.
 * DOWN always lands on SCHEDL and UP comes back to the first row, first
 * column, i.e. BASIC: that is the only anchor the ROM's MENU offers, because
 * LEFT/RIGHT wrap around the five entries. */
static void menu_jump(int entry, double t)
{
	char keys[64];
	int i, n = 0;

	n += snprintf(keys + n, sizeof(keys) - n, "<DOWN><UP>");
	if (entry <= 4)
		for (i = 1; i < entry; i++)
			n += snprintf(keys + n, sizeof(keys) - n, "<RIGHT>");
	else
		n += snprintf(keys + n, sizeof(keys) - n, "<DOWN>");
	snprintf(keys + n, sizeof(keys) - n, "<ENTER>");
	start_macro(keys, t);
}

/* F1..F5 / tab click: go to a ROM app.  From inside an app this needs a warm
 * reset first, so the request is parked until the MENU shows up again. */
static void jump_app(int idx, double t)
{
	if (idx < 1 || idx > 5)
		return;

	g_tab = idx;
	g_page = PAGE_MACHINE;

	if (vt_screen_is_menu())
	{
		menu_jump(idx, t);
		return;
	}

	vt_key_release_all();
	vt_core_reset();
	g_pending_app = idx;
	g_pending_at = t + 900.0;		/* let the ROM finish its splash */
}

static void poll_pending(double t)
{
	if (g_pending_home)
	{
		if (t < g_pending_at)
			return;
		if (vt_screen_is_menu())
		{
			g_pending_home = 0;
			return;
		}
		/* the ROM's own apps say "Press space bar for MENU" */
		if (t > g_pending_at + 2200.0)
		{
			vt_key_char(' ', 1);
			g_pending_home = 2;
			g_pending_at = t + 150.0;
			return;
		}
	}
	else if (g_pending_home == 2)
	{
		if (t < g_pending_at)
			return;
		vt_key_char(' ', 0);
		g_pending_home = 0;
		return;
	}

	if (g_pending_app == 0)
		return;
	if (t < g_pending_at)
		return;
	if (!vt_screen_is_menu())
	{
		if (t > g_pending_at + 4000.0)		/* give up rather than loop */
			g_pending_app = 0;
		return;
	}
	menu_jump(g_pending_app, t);
	g_pending_app = 0;
}

/* ------------------------------------------------------------------ */
/* Script / macro typing                                               */
/* ------------------------------------------------------------------ */
static void script_step(script_chan *ch, double t, double delay)
{
	if (ch->s == NULL)
		return;

	if (ch->held != 0 && t >= ch->release_at)
	{
		if (ch->special_held != 0)
		{
			vt_key_special(ch->special_held, 0);
			ch->special_held = 0;
		}
		else if (ch->held > 0)
			vt_key_up(ch->held);
		if (ch->shift > 1)
		{
			vt_key_special(MT_SHIFT, 0);
			ch->shift = 0;
		}
		ch->held = 0;
	}

	if (ch->held == 0 && ch->s[ch->pos] != 0 && t >= ch->next)
	{
		char c = ch->s[ch->pos++];
		unsigned long bit = 0;
		size_t len = 0;
		const char *tag = ch->s + ch->pos;

		if (c == '<')
		{
			if (strncmp(tag, "SHIFT>", 6) == 0)
			{
				ch->shift = 1;
				ch->pos += 6;
				return;
			}
			bit = vt_script_special(tag, &len);

			if (bit != 0)
			{
				ch->pos += len;
				vt_key_special(bit, 1);
				ch->held = -1;
				ch->special_held = bit;
				ch->release_at = t + KEY_HOLD_MS;
				ch->next = t + delay * 1000.0;
				return;
			}
		}

		if (ch->shift == 1)
		{
			vt_key_special(MT_SHIFT, 1);
			ch->shift = 2;
		}
		if (c == '\n')
			c = '\r';
		vt_key_char(c, 1);
		ch->held = c;
		ch->release_at = t + KEY_HOLD_MS;
		ch->next = t + delay * 1000.0;
	}
}

/* Test helper: --press "F2,F6" feeds the named keys through handle_key() the
 * way the keyboard driver would. */
static unsigned short press_code(const char **name)
{
	static const struct { const char *n; unsigned short c; } tab[] = {
		{ "ESC", KEY_ESC }, { "ENTER", KEY_ENTER }, { "TAB", KEY_TAB },
		/* two-digit names first: "F1" would otherwise swallow "F11" */
		{ "F10", KEY_F10 }, { "F11", KEY_F11 }, { "F12", KEY_F12 },
		{ "F1", KEY_F1 }, { "F2", KEY_F2 }, { "F3", KEY_F3 },
		{ "F4", KEY_F4 }, { "F5", KEY_F5 }, { "F6", KEY_F6 },
		{ "F7", KEY_F7 }, { "F8", KEY_F8 }, { "F9", KEY_F9 },
		{ "SPACE", KEY_SPACE }, { "UP", KEY_UP }, { "DOWN", KEY_DOWN },
		{ "LEFT", KEY_LEFT }, { "RIGHT", KEY_RIGHT }
	};
	size_t i;
	const char *p = *name;

	while (*p == ' ' || *p == ',')
		p++;

	/* "#NN" = raw evdev code, so the sym/fn layer codes (26, 39, 383, 389,
	 * ...) can be tested without inventing names for them */
	if (*p == '#')
	{
		int v = atoi(p + 1);

		*name = p + 1;
		while (*(*name) >= '0' && *(*name) <= '9')
			(*name)++;
		return (unsigned short) v;
	}

	for (i = 0; i < sizeof(tab) / sizeof(tab[0]); i++)
	{
		size_t len = strlen(tab[i].n);

		if (strncmp(p, tab[i].n, len) == 0)
		{
			*name = p + len;
			return tab[i].c;
		}
	}
	*name = p + strlen(p);			/* unknown: stop the list */
	return 0;
}

static void feed_press(double ms)
{
	static int done = 0;
	static int index = 0;
	const char *p = g_press;
	unsigned short code;
	int i;

	if (g_press == NULL || done)
		return;

	for (i = 0; i < index; i++)
	{
		code = press_code(&p);
		if (code == 0)
			return;
	}
	if (ms < 6000.0 + index * 1200.0)
		return;

	code = press_code(&p);
	if (code == 0)
	{
		done = 1;
		return;
	}
	index++;
	handle_key(code, 1);
	handle_key(code, 0);
}

/* ------------------------------------------------------------------ */
/* Frame                                                               */
/* ------------------------------------------------------------------ */
static void draw_screen(void)
{
	/* Menus are modal: they paint the whole panel (own header + hint line)
	 * so the 2x text has room and never fights with the tab bar. */
	if (g_page == PAGE_CFG)
		draw_cfg();
	else if (g_page == PAGE_KEYS)
		draw_keys();
	else if (g_page == PAGE_ROM)
		draw_rom();
	else if (g_page == PAGE_ABOUT)
		draw_about();
	else
		draw_machine();

	if (g_page != PAGE_MACHINE)
		return;

	if (g_show_tabs)
		draw_tabs();
	if (g_show_hints)
		draw_hints();
}

static double now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (double) ts.tv_sec * 1000.0 + (double) ts.tv_nsec / 1e6;
}

/* Writes the composed panel as a P6 PPM (test mode only). */
/* Prints the 40x8 character grid the ROM is showing, as plain text.  Used by
 * the typing tests: type a string with --script, then read back exactly which
 * characters the emulated machine received. */
static void dump_text_grid(void)
{
	static vt_cell_t cells[VT_TEXT_ROWS][VT_TEXT_COLS];
	char line[VT_TEXT_COLS + 1];
	int bad, r, c;

	bad = vt_text_cells(&cells[0][0]);
	printf("---- LCD text (undecoded cells: %d) ----\n", bad);
	for (r = 0; r < VT_TEXT_ROWS; r++)
	{
		for (c = 0; c < VT_TEXT_COLS; c++)
			line[c] = cells[r][c].ch != 0 ? (char) cells[r][c].ch : '?';
		line[VT_TEXT_COLS] = 0;
		printf("|%s|\n", line);
	}
	fflush(stdout);
}

static void dump_ppm(const char *file)
{
	FILE *f = fopen(file, "wb");
	int x, y;

	if (f == NULL)
	{
		perror(file);
		return;
	}
	fprintf(f, "P6\n%d %d\n255\n", g_scr_w, g_scr_h);
	for (y = 0; y < g_scr_h; y++)
		for (x = 0; x < g_scr_w; x++)
		{
			const unsigned char *q = g_fb_map + (size_t) y * g_fb_stride +
			                         (size_t) x * (g_fb_bpp / 8);
			unsigned char rgb[3];

			if (g_fb_bpp == 24)
			{
				rgb[0] = q[2];
				rgb[1] = q[1];
				rgb[2] = q[0];
			}
			else
			{
				rgb[0] = rgb[1] = rgb[2] = q[0];
			}
			fwrite(rgb, 1, 3, f);
		}
	fclose(f);
	fprintf(stderr, "vtz: wrote %s (%dx%d)\n", file, g_scr_w, g_scr_h);
}

/* Called from the emulation maintenance loop (~every 1024 instructions). */
void vt_frame_hook(void)
{
	static double next_frame = 0.0;
	double t = now_ms();

	/* drain the keyboard; value 2 is auto-repeat and is dropped so that a
	 * held function key does not cycle the UI over and over.  The first
	 * 1.5 s are swallowed: the TCA8418 FIFO can still hold a key that was
	 * queued before we opened the node, and a stray ENTER on the ROM MENU
	 * makes the machine boot straight into BASIC instead of the menu. */
	if (g_in_fd >= 0)
	{
		struct input_event ev[32];
		ssize_t n;
		int i, count;
		int warm = (t - g_start) < 1500.0;

		while ((n = read(g_in_fd, ev, sizeof(ev))) > 0)
		{
			if (warm)
				continue;
			count = (int) (n / sizeof(ev[0]));
			for (i = 0; i < count; i++)
			{
				if (ev[i].type != EV_KEY)
					continue;
				if (ev[i].value == 2)
					continue;
				handle_key(ev[i].code, ev[i].value != 0);
			}
		}
	}

	script_step(&g_script_ch, t, g_key_delay);
	if (g_tap_bit != 0 && t >= g_tap_release)
	{
		vt_key_special(g_tap_bit, 0);
		g_tap_bit = 0;
	}
	vt_keys_poll();
	script_step(&g_macro_ch, t, MACRO_MS / 1000.0);
	poll_pending(t);
	feed_press(t - g_start);
	if (g_deadline > 0.0 && (t - g_start) >= g_deadline)
		vt_request_exit();

	/* 30 fps is plenty for a 64-row LCD and keeps the CPU cool */
	if (t >= next_frame)
	{
		draw_screen();
		next_frame = t + FRAME_MS;
	}
}

/* ------------------------------------------------------------------ */
/* main                                                                */
/* ------------------------------------------------------------------ */
static void load_conf(void)
{
	FILE *f;
	char buf[2048];
	char *p;

	if (g_conf == NULL || g_conf[0] == 0)
		return;
	f = fopen(g_conf, "rb");
	if (f == NULL)
		return;
	buf[fread(buf, 1, sizeof(buf) - 1, f)] = 0;
	fclose(f);

	p = buf;
	while (p != NULL && *p != 0)
	{
		char *eol = strchr(p, '\n');
		size_t len = eol != NULL ? (size_t) (eol - p) : strlen(p);

		if (len >= 6 && strncmp(p, "SCALE=", 6) == 0)
		{
			char v[16];
			size_t n = len - 6 < sizeof(v) - 1 ? len - 6 : sizeof(v) - 1;

			memcpy(v, p + 6, n);
			v[n] = 0;
			if (strcmp(v, "textall") == 0)
				g_zoom = ZOOM_TEXT_ALL;
			else if (strcmp(v, "1x") == 0)
				g_zoom = ZOOM_ONE;
			else if (strcmp(v, "text") == 0)
				g_zoom = ZOOM_TEXT;
		}
		else if (len >= 5 && strncmp(p, "TABS=", 5) == 0)
			g_show_tabs = p[5] != '0';
		else if (len >= 6 && strncmp(p, "HINTS=", 6) == 0)
			g_show_hints = p[6] != '0';
		else if (len >= 4 && strncmp(p, "ROM=", 4) == 0)
		{
			char v[16];
			size_t n = len - 4 < sizeof(v) - 1 ? len - 4 : sizeof(v) - 1;
			int k;

			memcpy(v, p + 4, n);
			v[n] = 0;
			for (k = 0; k < MODEL_COUNT; k++)
				if (strcasecmp(v, s_models[k].idname) == 0)
					g_model = s_models[k].id;
		}

		if (eol == NULL)
			break;
		p = eol + 1;
	}
}

int main(int argc, char **argv)
{
	int i;
	const char *fbdev = NULL, *inputdev = NULL;
	(void) g_dirty_frames;

	g_argv = argv;

	for (i = 1; i < argc; i++)
	{
		if (strcmp(argv[i], "--rom-dir") == 0 && i + 1 < argc)
			g_rom_dir = argv[++i];
		else if (strcmp(argv[i], "--fb") == 0 && i + 1 < argc)
			fbdev = argv[++i];
		else if (strcmp(argv[i], "--input") == 0 && i + 1 < argc)
			inputdev = argv[++i];
		else if (strcmp(argv[i], "--script") == 0 && i + 1 < argc)
			g_script = argv[++i];
		else if (strcmp(argv[i], "--out") == 0 && i + 1 < argc)
			g_out = argv[++i];
		else if (strcmp(argv[i], "--key-delay") == 0 && i + 1 < argc)
			g_key_delay = atof(argv[++i]);
		else if (strcmp(argv[i], "--seconds") == 0 && i + 1 < argc)
			g_deadline = atof(argv[++i]) * 1000.0;
		else if (strcmp(argv[i], "--model") == 0 && i + 1 < argc)
		{
			const char *m = argv[++i];
			int k;

			for (k = 0; k < MODEL_COUNT; k++)
				if (strcmp(m, s_models[k].idname) == 0 ||
				    strcasecmp(m, s_models[k].dir) == 0)
					g_model = s_models[k].id;
		}
		else if (strcmp(argv[i], "--dump-text") == 0)
			g_dump_text = 1;
		else if (strcmp(argv[i], "--scale") == 0 && i + 1 < argc)
		{
			const char *s = argv[++i];

			if (strcmp(s, "fill") == 0)
				g_zoom = ZOOM_FILL;
			else if (strcmp(s, "text") == 0)
				g_zoom = ZOOM_TEXT;
			else if (strcmp(s, "textall") == 0)
				g_zoom = ZOOM_TEXT_ALL;
			else if (strcmp(s, "1x") == 0 || strcmp(s, "one") == 0)
				g_zoom = ZOOM_ONE;
			else if (strcmp(s, "fit") == 0)
				g_zoom = ZOOM_FIT;
			else
			{
				fprintf(stderr, "vtz: unknown scale '%s', using text\n", s);
				g_zoom = ZOOM_TEXT;
			}
		}
		else if (strcmp(argv[i], "--press") == 0 && i + 1 < argc)
			g_press = argv[++i];
		else if (strcmp(argv[i], "--conf") == 0 && i + 1 < argc)
			g_conf = argv[++i];
		else if (strcmp(argv[i], "--pre-delay") == 0 && i + 1 < argc)
			g_pre_delay = atof(argv[++i]);
		else if (strcmp(argv[i], "--page") == 0 && i + 1 < argc)
		{
			const char *p = argv[++i];

			g_page = strcmp(p, "cfg") == 0 ? PAGE_CFG :
			         strcmp(p, "keys") == 0 ? PAGE_KEYS :
			         strcmp(p, "rom") == 0 ? PAGE_ROM : PAGE_MACHINE;
		}
	}

	if (fbdev != NULL && strcmp(fbdev, "none") == 0)
	{
		/* test mode: an in-memory 320x170 RGB panel, no ioctl, no root */
		g_virtual = 1;
		g_scr_w = SCR_W_DEFAULT;
		g_scr_h = SCR_H_DEFAULT;
		g_fb_bpp = 24;
		g_fb_stride = g_scr_w * 3;
		g_fb_len = (size_t) g_fb_stride * g_scr_h;
		g_fb_map = (unsigned char *) calloc(1, g_fb_len);
		if (g_fb_map == NULL)
		{
			fprintf(stderr, "vtz: out of memory for the test panel\n");
			return 1;
		}
		if (g_deadline <= 0.0)
			g_deadline = 30000.0;
	}
	else
	{
		fbdev = fbdev != NULL ? fbdev : find_fb();
		if (fbdev == NULL)
		{
			fprintf(stderr, "vtz: no usable framebuffer found (checked /proc/fb and /dev/fb0-3; "
			                "set VT_FB=/dev/fbN to force one)\n");
			return 1;
		}

		g_fb_fd = open(fbdev, O_RDWR);
		if (g_fb_fd < 0)
		{
			perror(fbdev);
			return 1;
		}

		{
			struct fb_var_screeninfo vi;
			struct fb_fix_screeninfo fi;

			if (ioctl(g_fb_fd, FBIOGET_VSCREENINFO, &vi) < 0 ||
			    ioctl(g_fb_fd, FBIOGET_FSCREENINFO, &fi) < 0)
			{
				perror("FBIOGET_*");
				return 1;
			}
			g_scr_w = (int) vi.xres;
			g_scr_h = (int) vi.yres;
			g_fb_bpp = (int) vi.bits_per_pixel;
			g_fb_stride = (int) fi.line_length;
			g_fb_len = fi.smem_len;

			g_fb_map = mmap(NULL, g_fb_len, PROT_READ | PROT_WRITE, MAP_SHARED, g_fb_fd, 0);
			if (g_fb_map == MAP_FAILED)
			{
				perror("mmap");
				return 1;
			}
		}
	}

	inputdev = inputdev != NULL ? inputdev : find_keyboard();
	if (inputdev != NULL)
		g_in_fd = open(inputdev, O_RDONLY | O_NONBLOCK);

	/* --conf wins; the wrapper's VT_CONF is the normal source. */
	if (g_conf == NULL)
		g_conf = getenv("VT_CONF");
	load_conf();

	if (g_script != NULL)
	{
		memset(&g_script_ch, 0, sizeof(g_script_ch));
		g_script_ch.s = g_script;
		g_script_ch.next = now_ms() + g_pre_delay * 1000.0;
	}

	compute_lcd_rect();
	fprintf(stderr, "vtz: panel %dx%d, LCD %dx%d at (%d,%d), pitch=%d, scale=%s, "
	                "tabs=%d hints=%d, input=%s\n",
	        g_scr_w, g_scr_h, g_lcd_w, g_lcd_h, g_lcd_x, g_lcd_y, g_pitch,
	        zoom_name(g_zoom), g_show_tabs, g_show_hints,
	        inputdev != NULL ? inputdev : "(none)");
	fprintf(stderr, "vtz: fn1-5 app, fn6 zoom, fn7 menu, fn8 reset, fn9 settings, "
	                "fn0 bars, fnF/X/Z/C arrows, Esc long quit\n");

	g_start = now_ms();

	/* Guard rails for the machines this port cannot draw: fall back instead of
	 * showing an empty panel. */
	if (!model_supported(model_index(g_model)))
	{
		fprintf(stderr, "vtz: %s needs the T200 LCD controller, which this port does "
		                "not implement - falling back to M100\n", model_name(g_model));
		g_model = MODEL_M100;
	}
	if (!model_text_ok(model_index(g_model)))
		g_zoom = ZOOM_ONE;

	vt_core_set_rom_path(g_rom_dir);
	vt_core_boot(g_model);

	/* The character generator lives inside the ROM image, so this must run
	 * after the ROM is loaded and before the first frame is drawn. */
	if (!vt_text_init())
		fprintf(stderr, "vtz: character generator not found - text modes will "
		                "fall back to raw pixels\n");
	else
		fprintf(stderr, "vtz: chargen at ROM offset 0x%05lX\n", vt_text_glyph_base());

	vt_core_run();			/* returns when Esc was held or power off */

	if (g_dump_text)
		dump_text_grid();

	if (g_out != NULL)
		dump_ppm(g_out);

	if (g_virtual)
		free(g_fb_map);
	else
		munmap(g_fb_map, g_fb_len);
	if (g_fb_fd >= 0)
		close(g_fb_fd);
	if (g_in_fd >= 0)
		close(g_in_fd);
	return 0;
}