/*
 * vt_menusig.c - recognise the Model 100 MENU screen from the LCD bitmap.
 *
 * The port has no character matrix (the ROM paints pixels through the display
 * controllers), so the MENU is recognised by a byte-exact template of the
 * "Select:" prompt: the first 48 pixels of the last text row (y = 56..63).
 * That prompt only exists on the MENU screen, and it sits far away from the
 * clock and the "Bytes free" counter, so the signature survives both.
 *
 * The template was captured from the real M100 ROM with
 *   vtz-host --seconds 8 --lcd-dump menu.lcd --text
 * and then cut down to rows 56..63, bytes 0..5 of each 30-byte row.
 */
#include <string.h>

#include "vt_port.h"

#define SIG_Y0  56      /* last of the eight 8-pixel text rows            */
#define SIG_ROWS 8
#define SIG_COLS 6      /* 6 bytes = 48 pixels: "Select: "                 */

static const unsigned char k_menu_sig[SIG_ROWS][SIG_COLS] = {
	{ 0x70, 0x06, 0x00, 0x01, 0x00, 0x00 },
	{ 0x88, 0x02, 0x00, 0x01, 0x00, 0x00 },
	{ 0x81, 0xC2, 0x1C, 0x73, 0xC2, 0x00 },
	{ 0x72, 0x22, 0x22, 0x89, 0x00, 0x00 },
	{ 0x0B, 0xE2, 0x3E, 0x81, 0x00, 0x00 },
	{ 0x8A, 0x02, 0x20, 0x89, 0x22, 0x00 },
	{ 0x71, 0xC7, 0x1C, 0x70, 0xC0, 0x00 },
	{ 0x00, 0x00, 0x00, 0x00, 0x00, 0x00 }
};

int vt_screen_is_menu(void)
{
	unsigned char sig[SIG_ROWS * SIG_COLS];

	if (!vt_lcd_row_sig(sig, SIG_Y0))
		return 0;

	return memcmp(sig, k_menu_sig, sizeof(k_menu_sig)) == 0;
}