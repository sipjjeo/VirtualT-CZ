/*
 * main_host.c - headless host frontend used to validate the port.
 *
 * Runs the emulation for a fixed wall-clock time, optionally types a script,
 * then writes the LCD as a PPM image and prints it as text (decoded through
 * the ROM character generator).  No GUI, no FLTK: this is the same core the
 * CardputerZero frontend links against.
 *
 *   vtz-host --seconds 3 --out lcd.ppm --text
 *   vtz-host --keys "10 PRINT \"HI\"\r20 GOTO 10\rRUN\r" --seconds 3
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifdef _WIN32
#include <windows.h>
#endif

#include "VirtualT.h"
#include "gen_defs.h"
#include "memory.h"
#include "m100emu.h"
#include "roms.h"
#include "io.h"
#include "memory.h"
extern uchar keyscan[9];
#include "vt_port.h"

extern uchar gSysROM[4 * 32768];

static double      g_seconds = 3.0;
static const char *g_out = NULL;
static const char *g_script = NULL;
static const char *g_rom_dir = "roms";
static double      g_key_delay = 1.5;
static unsigned long special_held = 0;
static int pending_shift = 0;
static int g_debug = 0;
static int g_special_bit = -1;
static const char *g_save_ram = NULL;
static const char *g_lcd_dump = NULL;
static double g_hold = 0.09;
static int         g_want_text = 0;
static double      g_t0 = -1.0;
static double      g_key_start = 0.0;   /* --key-start: wait before typing */
static size_t      g_script_pos = 0;

static double now_sec(void)
{
#ifdef _WIN32
	return (double) GetTickCount64() / 1000.0;
#else
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (double) ts.tv_sec + (double) ts.tv_nsec / 1e9;
#endif
}

static void write_ppm(const char *path)
{
	const unsigned char *bmp = vt_lcd_bitmap();
	FILE *f = fopen(path, "wb");
	int x, y;

	if (f == NULL)
	{
		perror(path);
		return;
	}
	fprintf(f, "P6\n%d %d\n255\n", VT_LCD_W, VT_LCD_H);
	for (y = 0; y < VT_LCD_H; y++)
	{
		for (x = 0; x < VT_LCD_W; x++)
		{
			int on = bmp[y * VT_LCD_STRIDE + (x >> 3)] & (0x80 >> (x & 7));
			/* Model 100 LCD: dark grey-green pixels on a pale LCD */
			fputc(on ? 0x1C : 0xD2, f);
			fputc(on ? 0x22 : 0xDB, f);
			fputc(on ? 0x18 : 0xC4, f);
		}
	}
	fclose(f);
	printf("lcd: %s\n", path);
}

/* Decode the 40x8 cell grid back to text using the ROM's 5x8 font. */
static void print_text(void)
{
	const unsigned char *bmp = vt_lcd_bitmap();
	int row, col, gx, ch, k, ok;
	char line[41];

	if (gStdRomDesc == NULL)
		return;

	for (row = 0; row < 8; row++)
	{
		for (col = 0; col < 40; col++)
		{
			line[col] = ' ';
			for (ch = 0x20; ch < 0x80; ch++)
			{
				ok = 1;
				for (k = 0; k < 6 && ok; k++)
				{
					unsigned char want, got = 0;
					int y;

					want = (k < 5) ? gSysROM[gStdRomDesc->sCharTable + (ch - 0x20) * 5 + k] : 0x00;
					for (y = 0; y < 8; y++)
					{
						gx = col * 6 + k;
						if (bmp[(row * 8 + y) * VT_LCD_STRIDE + (gx >> 3)] & (0x80 >> (gx & 7)))
							got |= (unsigned char) (1 << y);
					}
					if (got != want)
						ok = 0;
				}
				if (ok)
				{
					line[col] = (char) ch;
					break;
				}
			}
		}
		line[40] = 0;
		printf("|%s|\n", line);
	}
}

void vt_frame_hook(void)
{
	double t;

	if (g_t0 < 0.0)
		g_t0 = now_sec();
	t = now_sec() - g_t0;

	/* type the script: hold each key 90 ms, one key every 160 ms */
	if (g_script != NULL)
	{
		static double next_key = 0.0;
		static int    held = 0;
		static double release_at = 0.0;

		if (held != 0 && t >= release_at)
		{
			if (special_held != 0)
			{
				vt_key_special(special_held, 0);
				special_held = 0;
			}
			else
				vt_key_up(held);
			if (pending_shift > 1)
			{
				vt_key_special(MT_SHIFT, 0);
				pending_shift = 0;
			}
			held = 0;
		}
		if (held == 0 && g_script[g_script_pos] != 0 && t >= next_key && t >= g_key_delay + g_key_start)
		{
			int c = (unsigned char) g_script[g_script_pos++];

			/* <F1>..<F8>, <ENTER>, <ESC>, <SHIFT> are sent as matrix modifiers */
			if (c == '<')
			{
				const char *tag = g_script + g_script_pos;
				unsigned long bit = 0;
				size_t len = 0;

				if (strncmp(tag, "SHIFT>", 6) == 0)
				{
					pending_shift = 1;
					g_script_pos += 6;
					goto key_sent;
				}
				bit = vt_script_special(tag, &len);

				if (bit != 0)
				{
					g_script_pos += len;
					vt_key_special(bit, 1);
					held = -1;
					special_held = bit;
					release_at = t + 0.09;
					next_key = t + 0.16;
					goto key_sent;
				}
			}

			if (c == '\n')
				c = '\r';
			if (pending_shift == 1)
			{
				vt_key_special(MT_SHIFT, 1);
				pending_shift = 2;
			}
			vt_key_down(c);
			held = c;
			release_at = t + 0.09;
			next_key = t + 0.16;
		}
key_sent:
	}

	/* --- debug probe ------------------------------------------------- */
	if (g_debug)
	{
		static double next_dbg = 0.0;
		if (t >= next_dbg)
		{
			int k, base = gStdRomDesc ? gStdRomDesc->sKeyscan : 0;
			next_dbg = t + 1.0;
			fprintf(stderr, "t=%4.1f sp=%08lX ram:", t, (unsigned long) gSpecialKeys);
			for (k = 0; k < 9; k++)
				fprintf(stderr, " %02X", get_memory8((unsigned short) (base + k)));
			fprintf(stderr, "  kscan7=%02X\n", keyscan[7]);
		}
	}
	if (t >= g_seconds)
	{
		if (g_out != NULL)
			write_ppm(g_out);
		if (g_want_text)
			print_text();
		vt_request_exit();
	}
}

static int model_from_name(const char *name)
{
	if (strcmp(name, "m102") == 0) return MODEL_M102;
	if (strcmp(name, "t200") == 0) return MODEL_T200;
	if (strcmp(name, "m10") == 0)  return MODEL_M10;
	return MODEL_M100;
}

int main(int argc, char **argv)
{
	int model = MODEL_M100;
	int i, full = 1;

	for (i = 1; i < argc; i++)
	{
		if (strcmp(argv[i], "--seconds") == 0 && i + 1 < argc)
			g_seconds = atof(argv[++i]);
		else if (strcmp(argv[i], "--out") == 0 && i + 1 < argc)
			g_out = argv[++i];
		else if (strcmp(argv[i], "--keys") == 0 && i + 1 < argc)
			g_script = argv[++i];
		else if (strcmp(argv[i], "--hold") == 0 && i + 1 < argc)
			g_hold = atof(argv[++i]);
		else if (strcmp(argv[i], "--save-ram") == 0 && i + 1 < argc)
			g_save_ram = argv[++i];
		else if (strcmp(argv[i], "--special-bit") == 0 && i + 1 < argc)
			g_special_bit = atoi(argv[++i]);
		else if (strcmp(argv[i], "--debug") == 0)
			g_debug = 1;
		else if (strcmp(argv[i], "--text") == 0)
			g_want_text = 1;
		else if (strcmp(argv[i], "--model") == 0 && i + 1 < argc)
			model = model_from_name(argv[++i]);
		else if (strcmp(argv[i], "--key-delay") == 0 && i + 1 < argc)
			g_key_delay = atof(argv[++i]);
		else if (strcmp(argv[i], "--rom-dir") == 0 && i + 1 < argc)
			g_rom_dir = argv[++i];
		else if (strcmp(argv[i], "--realtime") == 0)
			full = 0;
		else if (strcmp(argv[i], "--key-start") == 0 && i + 1 < argc)
			g_key_start = atof(argv[++i]);
		else if (strcmp(argv[i], "--lcd-dump") == 0 && i + 1 < argc)
			g_lcd_dump = argv[++i];
		else
		{
			fprintf(stderr, "usage: %s [--model m100|m102|t200|m10] "
							"[--seconds N] [--out file.ppm] [--text] "
							"[--keys \"script\"] [--realtime]\n", argv[0]);
			return 2;
		}
	}

	/* Headless default: run the CPU flat out, timing only matters on screen */
	fullspeed = full ? 3 : 0;
	gNoGUI = 1;

	vt_core_set_rom_path(g_rom_dir);
	vt_core_boot(model);
	printf("model=%d charrom=%04X\n", model,
		   gStdRomDesc != NULL ? gStdRomDesc->sCharTable : 0);

	vt_core_run();
	vt_core_shutdown();

	if (g_save_ram != NULL)
	{
		FILE *f = fopen(g_save_ram, "wb");

		if (f != NULL)
		{
			fwrite(&gBaseMemory[0x8000], 1, 0x8000, f);
			fclose(f);
			printf("ram: %s\n", g_save_ram);
		}
		else
			perror(g_save_ram);
	}

	/* raw LCD bitmap (64 rows x 30 bytes) - used to derive screen signatures */
	if (g_lcd_dump != NULL)
	{
		FILE *f = fopen(g_lcd_dump, "wb");

		if (f != NULL)
		{
			fwrite(vt_lcd_bitmap(), 1, (size_t) VT_LCD_H * VT_LCD_STRIDE, f);
			fclose(f);
			printf("lcd: %s\n", g_lcd_dump);
		}
		else
			perror(g_lcd_dump);
	}
	return 0;
}