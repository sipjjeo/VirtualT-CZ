/*
 * vt_core.c - boot/shutdown glue for the emulation core.
 */
#include <stdio.h>
#include <string.h>

#include "VirtualT.h"
#include "gen_defs.h"
#include "memory.h"
#include "io.h"
#include "display.h"
#include "m100emu.h"
#include "sound.h"
#include "vt_port.h"

/* lpt.h pulls in FLTK types, so declare the two hooks we need here */
void vt_stubs_init_preferences(void);
void init_lpt(void);
int  init_throttle_timer(void);

/* clock.h and the emulation loop are not declared in a portable header */
void get_model_time(void);
void save_model_time(void);
void emulate(void);

static int s_ready = 0;

void vt_core_set_rom_path(const char *dir)
{
	size_t n;

	if (dir == NULL || dir[0] == 0)
		return;
	strncpy(path, dir, sizeof(path) - 1);
	path[sizeof(path) - 1] = 0;
	n = strlen(path);
	if (n + 1 < sizeof(path) && path[n - 1] != '/')
	{
		path[n] = '/';
		path[n + 1] = 0;
	}
}

void vt_core_boot(int model)
{
	gModel = model;

	vt_stubs_init_preferences();

	init_mem();					/* memory map + ROM descriptor        */
	init_io();					/* keyboard matrix, ports, clock      */
	init_display();				/* LCD model                          */
	init_sound();				/* no-op on this port                 */
	init_lpt();					/* no-op on this port                 */
	init_cpu();					/* registers + ROM/RAM load           */
	init_throttle_timer();		/* real-time pacing                   */
	get_model_time();			/* no-op: clock follows the host      */

	s_ready = 1;
}

int vt_core_ready(void)
{
	return s_ready;
}

void vt_core_run(void)
{
	emulate();					/* returns when gExitApp is set       */
}

void vt_core_shutdown(void)
{
	save_model_time();
	s_ready = 0;
}

void vt_request_exit(void)
{
	/* emulate() leaves through gExitLoop; gExitApp ends the outer loop. */
	gExitLoop = 1;
	gExitApp = 1;
}

/* Warm reset: re-runs the boot ROM the way the OFF/ON switch does.  RAM is
 * left untouched (reinit_mem() does not clear it), so programs and files the
 * user saved survive; the machine simply comes back to the MENU screen. */
void vt_core_reset(void)
{
	resetcpu();
	gExitLoop = 0;
	gExitApp = 0;
}