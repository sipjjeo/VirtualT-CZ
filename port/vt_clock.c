/*
 * vt_clock.c - real-time clock chips used by the emulated models.
 *
 * M100/M102/M10 use the uPD1990AC serial clock (shift register, driven from
 * io.c); T200/PC-8201 use the RP5C01.  Both are ported from upstream
 * clock.cpp; the only change is that nothing is persisted to FLTK
 * preferences, the emulated time simply follows the host clock.
 */
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "VirtualT.h"
#include "gen_defs.h"
#include "memory.h"
#include "m100emu.h"

uchar  clock_serial_out = 0;

static uchar    s_sr[5];
static uchar    s_sr_save[5];
static int      s_clock_mode = 0;
static time_t   s_start_time = 0;
static time_t   s_ref_time = 0;
static time_t   s_last_clock_time = 0;

static uchar    s_rp5c01_mode = 0;
static uchar    s_rp5c01_data[4][16];

void init_clock(void)
{
	memset(s_sr, 0, sizeof(s_sr));
	memset(s_sr_save, 0, sizeof(s_sr_save));
	s_clock_mode = 0;
	s_start_time = s_ref_time = s_last_clock_time = 0;
}

/* ---- uPD1990AC ------------------------------------------------------- */

void pd1990ac_chip_cmd(uchar val)
{
	time_t		 now, delta;
	struct tm	 lt, when;
	int			 x;

	s_clock_mode = val & 0x07;

	switch (s_clock_mode)
	{
	case 0:									/* NOP */
		break;

	case 1:									/* serial shift */
		clock_serial_out = s_sr[0] & 0x01;
		break;

	case 2:									/* write clock chip */
		now = time(&now);
		s_start_time = now;
		lt = *localtime(&now);

		memset(&when, 0, sizeof(when));
		when.tm_sec  = (s_sr[0] & 0x0F) + (s_sr[0] >> 4) * 10;
		when.tm_min  = (s_sr[1] & 0x0F) + (s_sr[1] >> 4) * 10;
		when.tm_hour = (s_sr[2] & 0x0F) + (s_sr[2] >> 4) * 10;
		when.tm_mday = (s_sr[3] & 0x0F) + (s_sr[3] >> 4) * 10;
		when.tm_wday = s_sr[4] & 0x0F;
		when.tm_mon  = (s_sr[4] >> 4) - 1;
		when.tm_year = lt.tm_year;
		when.tm_isdst = -1;
		s_ref_time = mktime(&when);

		for (x = 0; x < 5; x++)
			s_sr_save[x] = s_sr[x];
		break;

	case 3:									/* read clock chip */
		for (x = 0; x < 5; x++)
			s_sr[x] = s_sr_save[x];

		now = time(&now);
		if (now == s_last_clock_time)
			break;

		if (s_start_time == 0)
			s_start_time = s_ref_time = now;

		delta = now - s_start_time;
		s_last_clock_time = now;
		lt = *localtime((time_t[]) { s_ref_time + delta });

		s_sr[0] = (lt.tm_sec % 10)  | ((lt.tm_sec / 10) << 4);
		s_sr[1] = (lt.tm_min % 10)  | ((lt.tm_min / 10) << 4);
		s_sr[2] = (lt.tm_hour % 10) | ((lt.tm_hour / 10) << 4);
		s_sr[3] = (lt.tm_mday % 10) | ((lt.tm_mday / 10) << 4);
		s_sr[4] = (lt.tm_wday % 10) | ((lt.tm_mon + 1) << 4);

		for (x = 0; x < 5; x++)
			s_sr_save[x] = s_sr[x];

		/* The ROM keeps the year in RAM; fill it in when it is still zero */
		if (gStdRomDesc != NULL)
		{
			if (gModel == MODEL_PC8201)
			{
				if ((get_memory8(gStdRomDesc->sYear + 1) == '8') &&
					(get_memory8(gStdRomDesc->sYear) == '3'))
				{
					set_memory8(gStdRomDesc->sYear, (uchar) (lt.tm_year % 10) + '0');
					set_memory8(gStdRomDesc->sYear + 1, (uchar) ((lt.tm_year % 100) / 10) + '0');
				}
			}
			else if ((get_memory8(gStdRomDesc->sYear + 1) == 0) &&
					 (get_memory8(gStdRomDesc->sYear) == 0))
			{
				set_memory8(gStdRomDesc->sYear, (uchar) (lt.tm_year % 10));
				set_memory8(gStdRomDesc->sYear + 1, (uchar) ((lt.tm_year % 100) / 10));
			}
		}
		break;
	}
}

void pd1990ac_clk_pulse(uchar val)
{
	int i;

	if (s_clock_mode != 1)
		return;

	for (i = 0; i < 4; i++)
	{
		s_sr[i] >>= 1;
		s_sr[i] |= (s_sr[i + 1] & 1) ? 0x80 : 0;
	}
	s_sr[4] >>= 1;
	s_sr[4] |= (val & 0x10) ? 0x80 : 0;
	clock_serial_out = s_sr[0] & 1;
}

/* ---- RP5C01 (T200 / PC-8201) ---------------------------------------- */

void rp5c01_write(uchar port, uchar val)
{
	struct tm	 when;
	time_t		 t;

	if (port == 0x9D)
	{
		if (gModel == MODEL_T200)
			s_rp5c01_mode = val;
		return;
	}

	s_rp5c01_data[s_rp5c01_mode & 0x03][port & 0x0F] = val;

	if ((s_rp5c01_mode & 3) == 0 && port == 0x9C)
	{
		memset(&when, 0, sizeof(when));
		when.tm_sec  = s_rp5c01_data[0][0] + s_rp5c01_data[0][1] * 10;
		when.tm_min  = s_rp5c01_data[0][2] + s_rp5c01_data[0][3] * 10;
		when.tm_hour = s_rp5c01_data[0][4] + s_rp5c01_data[0][5] * 10;
		when.tm_wday = s_rp5c01_data[0][6];
		when.tm_mday = s_rp5c01_data[0][7] + s_rp5c01_data[0][8] * 10;
		when.tm_mon  = (s_rp5c01_data[0][9] + s_rp5c01_data[0][10] * 10) - 1;
		when.tm_year = s_rp5c01_data[0][11] + s_rp5c01_data[0][12] * 10 + 100;
		when.tm_isdst = -1;
		t = mktime(&when);
		s_ref_time = t;
		s_start_time = time(NULL);
	}
}

uchar rp5c01_read(uchar port)
{
	static time_t	last = 0;
	time_t			now, delta;
	struct tm		lt;

	if (gModel != MODEL_T200)
		return 0;

	if (port == 0x9D)
		return s_rp5c01_mode;

	if ((s_rp5c01_mode & 3) == 0 && port == 0x90)
	{
		now = time(NULL);
		if (now != last)
		{
			if (s_start_time == 0)
				s_start_time = s_ref_time = now;

			last = now;
			delta = now - s_start_time;
			lt = *localtime((time_t[]) { s_ref_time + delta });

			s_rp5c01_data[0][0] = lt.tm_sec % 10;
			s_rp5c01_data[0][1] = lt.tm_sec / 10;
			s_rp5c01_data[0][2] = lt.tm_min % 10;
			s_rp5c01_data[0][3] = lt.tm_min / 10;
			s_rp5c01_data[0][4] = lt.tm_hour % 10;
			s_rp5c01_data[0][5] = lt.tm_hour / 10;
			s_rp5c01_data[0][6] = lt.tm_wday;
			s_rp5c01_data[0][7] = lt.tm_mday % 10;
			s_rp5c01_data[0][8] = lt.tm_mday / 10;
			s_rp5c01_data[0][9] = (lt.tm_mon + 1) % 10;
			s_rp5c01_data[0][10] = (lt.tm_mon + 1) / 10;
			s_rp5c01_data[0][11] = lt.tm_year % 10;
			s_rp5c01_data[0][12] = (lt.tm_year % 100) / 10;
		}
	}

	return s_rp5c01_data[s_rp5c01_mode & 0x03][port & 0x0F];
}

/* ---- model time persistence (no-op on this port) --------------------- */

void save_model_time(void)
{
}

void get_model_time(void)
{
}