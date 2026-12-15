/*
 * vt_display.c - LCD model for the Model 100 (10 controllers x 4 pages).
 *
 * Reimplements the data path of upstream display.cpp (T100_Disp::SetByte /
 * Command) without FLTK.  The LCD is a 240 x 64 bit-mapped panel split into
 * two banks of five display drivers; each driver holds four "pages" of 50
 * bytes, one byte = eight vertical pixels, and the page order can be rotated
 * by a scroll command (0x3E), which the ROM uses for scrolling text.
 */
#include <stdio.h>
#include <string.h>

#include "VirtualT.h"
#include "gen_defs.h"
#include "display.h"
#include "m100emu.h"
#include "vt_port.h"

/* gDelayUpdateKeys lives in io.c on this port */

static uchar  s_lcd[10][256];
static int    s_top_row[10];
static uchar  s_bitmap[VT_LCD_H][VT_LCD_STRIDE];
static int    s_dirty = 1;
static int    s_powered_down = 0;

static void render(void)
{
	int drv, page, col, bit, y, x;
	uchar v;

	memset(s_bitmap, 0, sizeof(s_bitmap));
	for (drv = 0; drv < 10; drv++)
	{
		for (page = 0; page < 4; page++)
		{
			for (col = 0; col < 50; col++)
			{
				v = s_lcd[drv][(page << 6) | col];
				if (v == 0)
					continue;
				x = (drv % 5) * 50 + col;
				if (x >= VT_LCD_W)
					continue;
				y = (((page - s_top_row[drv]) + 4) % 4) * 8;
				if (drv > 4)
					y += 32;
				for (bit = 0; bit < 8; bit++)
					if (v & (1 << bit))
						s_bitmap[y + bit][x >> 3] |= (uchar) (0x80 >> (x & 7));
			}
		}
	}
}

const unsigned char *vt_lcd_bitmap(void)
{
	if (s_dirty)
	{
		render();
		s_dirty = 0;
	}
	return &s_bitmap[0][0];
}

int vt_lcd_take_dirty(void)
{
	int d = s_dirty || s_powered_down;
	s_dirty = 0;
	return d;
}

int vt_lcd_is_powered_down(void)
{
	return s_powered_down;
}

int vt_lcd_row_sig(unsigned char *out, int y0)
{
	const unsigned char *bmp = vt_lcd_bitmap();
	int y, x;

	if (out == NULL || y0 < 0 || y0 + 8 > VT_LCD_H)
		return 0;

	for (y = 0; y < 8; y++)
	{
		const unsigned char *src = bmp + (size_t) (y0 + y) * VT_LCD_STRIDE;

		for (x = 0; x < 6; x++)			/* 6 bytes = 48 pixels */
			out[y * 6 + x] = src[x];
	}
	return 1;
}

/* ---- display.h implementation --------------------------------------- */

void init_display(void)
{
	memset(s_lcd, 0, sizeof(s_lcd));
	memset(s_top_row, 0, sizeof(s_top_row));
	s_dirty = 1;
	s_powered_down = 0;
}

void deinit_display(void)
{
}

void drawbyte(int driver, int column, int value)
{
	if (driver < 0 || driver > 9)
		return;
	if (column < 0 || column > 255)
		return;

	/* Bytes 50..63 of a page are controller commands, not pixels. */
	s_lcd[driver][column] = (uchar) value;
	if (((column & 0x3F) <= 49) || ((column & 0xC0) != 0))
		s_dirty = 1;
}

void lcdcommand(int driver, int value)
{
	if (driver < 0 || driver > 9)
		return;
	if ((value & 0x3F) == 0x3E)
	{
		s_top_row[driver] = (value >> 6) & 0x03;
		s_dirty = 1;
	}
}

void power_down(void)
{
	s_powered_down = 1;
	s_dirty = 1;
}

void show_error(const char *msg)
{
	if (msg != NULL)
		fprintf(stderr, "VirtualT: %s\n", msg);
}

void display_cpu_speed(void)
{
}

void display_map_mode(char *str)
{
	(void) str;
}

void init_pref(void)
{
}

void init_other_windows(void)
{
}

void process_windows_event(void)
{
}

void handle_simkey(void)
{
}

void switch_model(int model)
{
	(void) model;
}

void t200_command(unsigned char ir, unsigned char data)
{
	(void) ir;
	(void) data;
}

unsigned char t200_readport(unsigned char port)
{
	(void) port;
	return 0;
}

void enable_tpdd_log_menu(int bEnabled)
{
	(void) bEnabled;
}