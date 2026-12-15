/*
 * vt_port.h - VirtualT CardputerZero port: core <-> frontend interface.
 *
 * The emulation core (CPU, memory, ROM, I/O) is upstream VirtualT.
 * Everything the GUI used to provide (LCD, keyboard, sound, printer,
 * serial, remote control) is supplied here as a small portable layer.
 */
#ifndef VT_PORT_H
#define VT_PORT_H

#include <stddef.h>

#include "gen_defs.h"

#ifdef __cplusplus
extern "C" {
#endif

#define VT_LCD_W        240     /* Model 100 LCD: 40 chars x 6 px            */
#define VT_LCD_H         64     /*               8 rows  x 8 px              */
#define VT_LCD_STRIDE    30     /* bytes per row, bit7 = leftmost pixel      */

/* ---- lifecycle (frontend calls these) ------------------------------- */
void vt_core_set_rom_path(const char *dir);   /* e.g. "/roms" or "roms"      */
void vt_core_boot(int model);           /* init memory/io/display/cpu      */
void vt_core_run(void);                 /* blocks until gExitApp           */
void vt_core_shutdown(void);

/* Frontend tick: called from the emulation maintenance loop, roughly
 * every 1024 instructions.  Implement it in the frontend; pace it yourself
 * (render at most once per frame, poll input, sleep a little). */
void vt_frontend_tick(void);

/* ---- LCD ------------------------------------------------------------ */
const unsigned char *vt_lcd_bitmap(void);   /* VT_LCD_H * VT_LCD_STRIDE     */
int  vt_lcd_take_dirty(void);               /* 1 if content changed         */
int  vt_lcd_is_powered_down(void);          /* M100 OFF key was pressed     */

/* ---- keyboard (frontend -> core) ------------------------------------ */
void vt_key_down(int ascii);                /* matrix key, ASCII code       */
void vt_key_up(int ascii);
void vt_key_char(int ascii, int down);      /* as above, but upper case and
                                             * shifted symbols press MT_SHIFT
                                             * for as long as they are held  */
int  vt_key_needs_shift(int ch, int *base); /* report the shift/base pair   */
void vt_key_special(unsigned long bits, int on);  /* MT_SHIFT, MT_CTRL, ...  */
void vt_key_release_all(void);

/* The key queue: the frontend pushes keys, the core-side timing engine turns
 * them into properly timed strokes so the ROM always sees them.  Poll it from
 * the frontend tick (every few milliseconds of real time). */
void vt_keys_poll(void);
int  vt_keys_pending(void);                 /* 1 while a stroke is in flight */
int  vt_key_busy(void);                     /* same, from the UI's viewpoint */

/* ---- screen signature ----------------------------------------------- */
/* Copies the first 48 pixels of text rows y0..y0+7 (6 bytes per row) out of
 * the LCD bitmap, so the frontend can recognise a known screen.  Returns 0
 * when y0+8 exceeds the panel. */
int  vt_lcd_row_sig(unsigned char *out /* 8*6 */, int y0);

/* 1 when the LCD currently shows the Model 100 MENU ("Select:" prompt). */
int  vt_screen_is_menu(void);

/* ---- misc ----------------------------------------------------------- */
void vt_request_exit(void);                 /* leave the emulation loop     */
void vt_core_reset(void);                   /* warm reset: back to MENU     */
int  vt_core_ready(void);

/* Shared <TOKEN> table for the --script / --keys mini language.  Returns the
 * MT_* bit for a token ("F1>", "RIGHT>", ...) or 0 when it is unknown; *len is
 * set to the token length including the trailing '>'. */
unsigned long vt_script_special(const char *tag, size_t *len);

#ifdef __cplusplus
}
#endif

#endif /* VT_PORT_H */