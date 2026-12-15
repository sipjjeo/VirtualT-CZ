/*
 * vt_stubs.c - the peripherals the Model 100 port does not emulate.
 *
 * Serial (TELCOM modem), parallel printer, bar-code reader / disk drive
 * (TPDD), sound and the remote-control socket are all compiled out.  The
 * core still calls into them, so they are provided as quiet no-ops.
 */
#include <stdio.h>
#include <string.h>

#include "VirtualT.h"
#include "gen_defs.h"
#include "setup.h"
#include "m100emu.h"

/* Globals the core expects to find somewhere in the program. */
char					path[512] = ".";
peripheral_setup_t		setup;
memory_setup_t			mem_setup;
int						sound_enable = 0;
int						gSocketPort = 0;
int						gTelnet = 0;

void vt_stubs_init_preferences(void)
{
	memset(&setup, 0, sizeof(setup));
	memset(&mem_setup, 0, sizeof(mem_setup));
	mem_setup.mem_mode = SETUP_MEM_BASE;
	mem_setup.mem_installed = 32;
}

/* ---- setup ----------------------------------------------------------- */
void load_setup_preferences(void)
{
	vt_stubs_init_preferences();
}

void load_memory_preferences(void)
{
	vt_stubs_init_preferences();
}

/* ---- serial ---------------------------------------------------------- */
int ser_init(void) { return 0; }
int ser_deinit(void) { return 0; }
int ser_poll(void) { return 0; }
int ser_open_port(void) { return 0; }
int ser_close_port(void) { return 0; }
int ser_set_baud(int baud_rate) { (void) baud_rate; return 0; }
int ser_set_parity(char parity) { (void) parity; return 0; }
int ser_set_bit_size(int bit_size) { (void) bit_size; return 0; }
int ser_set_stop_bits(int stop_bits) { (void) stop_bits; return 0; }
int ser_set_callback(void *cb) { (void) cb; return 0; }
int ser_set_monitor_callback(void *cb) { (void) cb; return 0; }
int ser_set_port(const char *port) { (void) port; return 0; }
int ser_get_port_list(char *list, int max, int *count)
{
	if (list != NULL && max > 0)
		list[0] = 0;
	if (count != NULL)
		*count = 0;
	return 0;
}
int ser_get_port_settings(char *port, int *open_state, int *baud, int *size,
						  int *stop_bits, char *parity)
{
	(void) port;
	if (open_state) *open_state = 0;
	if (baud) *baud = 0;
	if (size) *size = 0;
	if (stop_bits) *stop_bits = 0;
	if (parity) *parity = 0;
	return 0;
}
int ser_get_flags(unsigned char *flags)
{
	if (flags != NULL)
		*flags = 0;
	return 0;
}
int ser_set_signals(unsigned char flags) { (void) flags; return 0; }
int ser_get_signals(unsigned char *signals)
{
	if (signals != NULL)
		*signals = 0;
	return 0;
}
int ser_read_byte(char *data) { (void) data; return 0; }
int ser_write_byte(char data) { (void) data; return 0; }
void *ser_get_tpdd_context(void) { return NULL; }

/* ---- printer --------------------------------------------------------- */
void init_lpt(void) {}
void deinit_lpt(void) {}
void send_to_lpt(unsigned char byte) { (void) byte; }
void handle_lpt_timeout(unsigned long time) { (void) time; }
void lpt_check_errors(void) {}
void lpt_perodic_update(void) {}
void periph_mon_update_lpt_log(void) {}

/* ---- sound ----------------------------------------------------------- */
void init_sound(void) {}
void deinit_sound(void) {}
void sound_start_tone(int freq) { (void) freq; }
void sound_stop_tone(void) {}
void sound_toggle_speaker(int bitVal) { (void) bitVal; }
void sound_set_tone_control(double tone) { (void) tone; }

/* ---- TPDD / bar code reader ------------------------------------------ */
unsigned char tdock_read(void) { return 0; }
void tdock_write(unsigned char device, unsigned char data)
{
	(void) device;
	(void) data;
}

/* ---- remote control socket ------------------------------------------- */
void lock_remote(void) {}
void unlock_remote(void) {}
void init_remote(void) {}
void load_remote_preferences(void) {}
void set_remote_cmdline_port(int port) { (void) port; }
void set_remote_cmdline_telnet(int telnet) { (void) telnet; }

/* ---- mouse wheel key acceleration (FLTK only) ------------------------ */
void handle_wheel_keys(void) {}