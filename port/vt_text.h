/*
 * vt_text.h - "native 1:1" text layer for the CardputerZero port.
 *
 * The Model 100 LCD is 240x64 device pixels, i.e. 40x8 cells of 6x8 px, and
 * the cell ids are not stored anywhere: the ROM paints 5x7 glyphs into the
 * bitmap itself.  To draw text at 1:1 on a 320x170 panel without scaling the
 * bitmap, the frontend needs the *characters*, not the pixels.
 *
 * This layer recovers them: it locates the ROM's own character generator
 * (96 glyphs x 5 bytes, bit0 = top row, stride 5) and maps every 6x8 cell
 * back to an ASCII code plus a reverse-video flag.  Nothing is guessed and
 * nothing is OCR'd - the table is the ROM's own data, so cells in normal use
 * decode exactly.
 */
#ifndef VT_TEXT_H
#define VT_TEXT_H

#ifdef __cplusplus
extern "C" {
#endif

#define VT_TEXT_COLS 40
#define VT_TEXT_ROWS 8

typedef struct
{
	unsigned char ch;		/* 0x20..0x7F, or 0 when unknown            */
	unsigned char rev;		/* 1 = reversed (MENU highlight, cursor)    */
} vt_cell_t;

/* Find the character generator; call once after vt_core_boot().  Returns 1
 * when the table was located. */
int  vt_text_init(void);

/* ROM offset of the character generator (char 0x20), or -1. */
long vt_text_glyph_base(void);

/* Decode the current LCD into cells[VT_TEXT_ROWS][VT_TEXT_COLS].
 * Returns the number of cells that could not be decoded (0 = pure text). */
int  vt_text_cells(vt_cell_t *cells);

#ifdef __cplusplus
}
#endif

#endif /* VT_TEXT_H */