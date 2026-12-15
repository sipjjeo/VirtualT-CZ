/*
 * vt_text.c - recover characters from the LCD bitmap (see vt_text.h).
 *
 * How the glyph table is located
 * ------------------------------
 * Every Model 100 family ROM carries the same 96-glyph character generator
 * as 5 bytes per character (one byte per column, bit0 = topmost row).  The
 * run for '0','1','2' is 15 bytes long and occurs exactly once inside a
 * M100/M102/T200/PC-8201 image, so finding it tells us where the whole table
 * starts - no per-model offsets, no patched ROM.
 *
 * Cost
 * ----
 * Decoding one frame is 320 cells x 5 columns x 8 rows of bit tests plus one
 * hash probe per cell; measured in python on the real 1.0.2 screenshot all
 * 320 cells decoded (10 of them reversed), 0 unknown.
 */
#include <string.h>

#include "gen_defs.h"
#include "memory.h"
#include "vt_port.h"
#include "vt_text.h"

/* '0','1','2' exactly as the ROM stores them. */
static const unsigned char s_fingerprint[15] =
{
	0x3E, 0x51, 0x49, 0x45, 0x3E,
	0x44, 0x42, 0x7F, 0x40, 0x40,
	0x62, 0x51, 0x51, 0x49, 0x46
};

#define GEN_FIRST   0x20
#define GEN_COUNT   0x60			/* 0x20..0x7F */
#define GEN_BYTES   5
#define SLOTS       256

static long			s_base = -1;
static signed char	s_slot[SLOTS];		/* slot -> char, -1 = empty  */

static unsigned char glyph_byte(int ch, int col)
{
	return gSysROM[s_base + (long) (ch - GEN_FIRST) * GEN_BYTES + col];
}

static unsigned int glyph_hash(const unsigned char *g)
{
	/* 40-bit key folded into 8 bits; the table is tiny so collisions are
	 * resolved by linear probing anyway. */
	unsigned int h = 2166136261u;

	for (int i = 0; i < GEN_BYTES; i++)
	{
		h ^= g[i];
		h *= 16777619u;
	}
	return h;
}

int vt_text_init(void)
{
	int i;
	long base = -1;

	for (i = 0; i + 15 <= (int) sizeof(gSysROM); i++)
	{
		if (memcmp(&gSysROM[i], s_fingerprint, 15) == 0)
		{
			base = i - (long) ('0' - GEN_FIRST) * GEN_BYTES;
			break;
		}
	}
	if (base < 0 || base + (long) GEN_COUNT * GEN_BYTES > (long) sizeof(gSysROM))
		return 0;

	s_base = base;
	memset(s_slot, -1, sizeof(s_slot));

	for (i = 0; i < GEN_COUNT; i++)
	{
		unsigned char g[GEN_BYTES];
		int           ch = GEN_FIRST + i;
		unsigned int  h;

		for (int c = 0; c < GEN_BYTES; c++)
			g[c] = glyph_byte(ch, c);

		h = glyph_hash(g) & (SLOTS - 1);
		for (;;)
		{
			int other = s_slot[h];

			if (other < 0)
			{
				s_slot[h] = (signed char) ch;
				break;
			}
			if (memcmp(g, &gSysROM[s_base + (long) (other - GEN_FIRST) * GEN_BYTES],
			           GEN_BYTES) == 0)
				break;				/* same bitmap: keep the first code */
			h = (h + 1) & (SLOTS - 1);
		}
	}
	return 1;
}

long vt_text_glyph_base(void)
{
	return s_base;
}

/* Look a 5-byte pattern up; returns a char code or -1. */
static int lookup(const unsigned char *g)
{
	unsigned int h;

	if (s_base < 0)
		return -1;

	h = glyph_hash(g) & (SLOTS - 1);
	while (s_slot[h] >= 0)
	{
		int ch = s_slot[h];

		if (memcmp(g, &gSysROM[s_base + (long) (ch - GEN_FIRST) * GEN_BYTES], GEN_BYTES) == 0)
			return ch;
		h = (h + 1) & (SLOTS - 1);
	}
	return -1;
}

int vt_text_cells(vt_cell_t *cells)
{
	const unsigned char *bmp = vt_lcd_bitmap();
	int unknown = 0;

	for (int cy = 0; cy < VT_TEXT_ROWS; cy++)
	{
		for (int cx = 0; cx < VT_TEXT_COLS; cx++)
		{
			unsigned char g[GEN_BYTES];
			unsigned char inv[GEN_BYTES];
			int ch, cellx = cx * 6;

			for (int c = 0; c < GEN_BYTES; c++)
			{
				int x = cellx + c;
				const unsigned char *col = bmp + (size_t) (x >> 3);
				unsigned char bits = 0;

				for (int r = 0; r < 8; r++)
					if (col[(size_t) (cy * 8 + r) * VT_LCD_STRIDE] & (0x80 >> (x & 7)))
						bits |= (unsigned char) (1 << r);
				g[c] = bits;
				inv[c] = (unsigned char) ~bits;
			}

			ch = -1;
			if ((g[0] | g[1] | g[2] | g[3] | g[4]) == 0)
				ch = ' ';
			else if ((ch = lookup(g)) < 0)
			{
				ch = lookup(inv);
				if (ch < 0)
				{
					cells[cy * VT_TEXT_COLS + cx].ch = 0;
					cells[cy * VT_TEXT_COLS + cx].rev = 0;
					unknown++;
					continue;
				}
				cells[cy * VT_TEXT_COLS + cx].ch = (unsigned char) ch;
				cells[cy * VT_TEXT_COLS + cx].rev = 1;
				continue;
			}
			cells[cy * VT_TEXT_COLS + cx].ch = (unsigned char) ch;
			cells[cy * VT_TEXT_COLS + cx].rev = 0;
		}
	}
	return unknown;
}