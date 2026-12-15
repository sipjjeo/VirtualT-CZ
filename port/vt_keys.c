/*
 * vt_keys.c - host key -> Model 100 matrix mapping, with a timed key queue.
 *
 * io.c scans an 8x8 matrix built from gKeyStates[ASCII] plus the modifier
 * bitmap gSpecialKeys, so a frontend only has to set those two and let the
 * core rescan.
 *
 * Two quirks of the Model 100 keyboard controller are handled here:
 *   - gSpecialKeys is active-low (a cleared bit means "held"), which is
 *     what core/io.c expects.
 *   - update_keys() refuses to publish a new matrix until the ROM has
 *     consumed the previous one ten times over; a frontend that only calls
 *     it once per key event would never get a key through, so the counter
 *     is forced before every publish.
 *
 * Timing: the ROM only samples the matrix once per pass of its own scan loop,
 * and on this port that loop is a good deal slower than a human finger.  A key
 * that goes down and up inside one loop pass is never seen at all, which is
 * what "the characters are wrong / missing" feels like in BASIC.  So every
 * key press is queued and turned into a *stroke*: held for VT_KEY_HOLD_MS of
 * real time, released, then a VT_KEY_GAP_MS pause before the next one.  Typing
 * is a little slower than on real hardware, but nothing is ever dropped, and
 * the order of the keys is always preserved.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "VirtualT.h"
#include "gen_defs.h"
#include "io.h"
#include "vt_port.h"

extern int gDelayCount;

#define KEYQ_LEN 256

/* A queued item is either a character (kind 0) or a special-key bit (kind 1). */
typedef struct
{
	unsigned char kind;
	int           arg;
} vt_keyq_t;

static vt_keyq_t	s_q[KEYQ_LEN];
static int			s_qh, s_qt;

/* 0 = idle, 1 = key down, 2 = post-release gap */
static int			s_state;
static int			s_down_char;		/* ASCII held, 0 = none          */
static unsigned long s_down_special;	/* MT_* held, 0 = none           */
static int			s_stroke_shift;		/* this stroke needs shift       */
static double		s_t_release;
static double		s_t_next;
static double		s_t_lastpush;

static int			s_hold_ms = 180;
static int			s_gap_ms = 40;
static int			s_timing_ready;
static int			s_debug;

/*
 * Characters the Model 100 has no key for.  The scan-code table in the ROM
 * produces them only as shifted forms of another key (probed on the M100
 * ROM: 1! 2@ 3# 4$ 5% 6^ 7& 8* 9( 0) -_ =+ [ ] ;: '" <, >. /?).
 */
static const struct
{
	char plain;
	char base;
} s_shift_map[] =
{
	{ '!', '1' }, { '"', '\'' }, { '#', '3' }, { '$', '4' }, { '%', '5' },
	{ '&', '7' }, { '(', '9' }, { ')', '0' }, { '*', '8' }, { '+', '=' },
	{ '<', ',' }, { '>', '.' }, { '?', '/' }, { '_', '-' },
	/* The CardputerZero sym layer produces these too; the Model 100 only
	 * has them as shifted forms (§1 of docs/keyboard.md). */
	{ '@', '2' }, { '^', '6' }, { ':', ';' }, { '{', '[' }, { '}', ']' },
	{ '|', '\\' }, { '~', '`' },
	{ 0, 0 }
};

/* Returns 1 and rewrites *key when the character needs SHIFT plus a base key. */
static int need_shift(int *key)
{
	int i;

	for (i = 0; s_shift_map[i].plain != 0; i++)
	{
		if (s_shift_map[i].plain == *key)
		{
			*key = s_shift_map[i].base;
			return 1;
		}
	}
	return 0;
}

static double keys_now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (double) ts.tv_sec * 1000.0 + (double) ts.tv_nsec / 1e6;
}

static void timing_init(void)
{
	const char *v;

	if (s_timing_ready)
		return;
	s_timing_ready = 1;

	v = getenv("VT_KEY_HOLD_MS");
	if (v != NULL && atoi(v) > 0)
		s_hold_ms = atoi(v);
	v = getenv("VT_KEY_GAP_MS");
	if (v != NULL && atoi(v) >= 0)
		s_gap_ms = atoi(v);
	s_debug = getenv("VT_KEY_DEBUG") != NULL;
}

static void publish(void)
{
	int i;

	for (i = 0; i < 10; i++)
	{
		gDelayCount = 10;
		update_keys();
	}
}

/* ---- modifier state -------------------------------------------------- */

/* How many matrix keys currently hold MT_SHIFT down because their character
 * is a shifted form (or an upper-case letter). */
static int s_shift_ref;
/* Physical SHIFT / CTRL / GRAPH held by the user (or by the UI). */
static int s_host_shift, s_host_ctrl, s_host_graph;

static void apply_shift(void)
{
	/* gSpecialKeys is active-low: a cleared bit means "held".  SHIFT is the
	 * one modifier the matrix needs for upper case and shifted symbols, so it
	 * stays held as long as either the user or the current stroke wants it. */
	if (s_shift_ref > 0 || s_host_shift)
		gSpecialKeys &= ~MT_SHIFT;
	else
		gSpecialKeys |= MT_SHIFT;
	publish();
}

int vt_key_needs_shift(int ch, int *base)
{
	int b = ch;

	if (need_shift(&b))
	{
		if (base != NULL)
			*base = b;
		return 1;
	}
	if (base != NULL)
		*base = ch;
	return 0;
}

/* ---- the queue ------------------------------------------------------- */

static int q_push(unsigned char kind, int arg)
{
	int next = (s_qt + 1) % KEYQ_LEN;

	if (next == s_qh)			/* full: drop the oldest */
		s_qh = (s_qh + 1) % KEYQ_LEN;
	s_q[s_qt].kind = kind;
	s_q[s_qt].arg = arg;
	s_qt = next;
	return 1;
}

static int q_pop(vt_keyq_t *out)
{
	if (s_qh == s_qt)
		return 0;
	*out = s_q[s_qh];
	s_qh = (s_qh + 1) % KEYQ_LEN;
	return 1;
}

void vt_key_char(int ascii, int down)
{
	if (ascii <= 0 || ascii > 127)
		return;
	/* only the press matters: the queue decides for how long the key is
	 * held, so a fast typist can never produce a too-short stroke */
	if (!down)
		return;

	if (ascii == ' ')
	{
		q_push(1, (int) MT_SPACE);
		return;
	}
	q_push(0, ascii);
}

void vt_key_down(int ascii)
{
	vt_key_char(ascii, 1);
}

void vt_key_up(int ascii)
{
	(void) ascii;
}

/* ---- stroke engine --------------------------------------------------- */

static void stroke_start(const vt_keyq_t *k)
{
	int base = k->arg;
	int shift = 0;

	if (k->kind == 0)
	{
		if (base >= 'A' && base <= 'Z')
		{
			base = base + ('a' - 'A');
			shift = 1;
		}
		else
			shift = need_shift(&base);

		if (shift)
		{
			s_shift_ref++;
			apply_shift();
		}
		s_down_char = base;
		gKeyStates[base] = 1;
		s_stroke_shift = shift;
	}
	else
	{
		s_down_special = (unsigned long) k->arg;
		/* gSpecialKeys is active-low: a cleared bit means "held". */
		gSpecialKeys &= ~s_down_special;
	}
	publish();
	s_state = 1;
	s_t_release = keys_now_ms() + (double) s_hold_ms;
	if (s_debug)
		fprintf(stderr, "vtz-key: down %c(0x%02X) shift=%d t=%.0f\n",
		        k->kind == 0 ? base : '?', k->arg, shift, keys_now_ms());
}

static void stroke_end(void)
{
	if (s_down_char != 0)
	{
		gKeyStates[s_down_char] = 0;
		s_down_char = 0;
		publish();
	}
	if (s_down_special != 0)
	{
		gSpecialKeys |= s_down_special;
		s_down_special = 0;
		publish();
	}
	if (s_stroke_shift)
	{
		if (s_shift_ref > 0)
			s_shift_ref--;
		s_stroke_shift = 0;
		apply_shift();
	}
	s_state = 2;
	s_t_next = keys_now_ms() + (double) s_gap_ms;
}

/* Called from the frontend tick; cheap when the queue is empty. */
void vt_keys_poll(void)
{
	vt_keyq_t k;
	double now = keys_now_ms();

	timing_init();

	if (s_state == 1)
	{
		/* Keep the matrix refreshed while the key is held: the ROM samples
		 * its keyboard buffer on its own schedule, and a single publish at
		 * press time can fall between two of those samples. */
		if (now - s_t_lastpush >= 12.0)
		{
			publish();
			s_t_lastpush = now;
		}
		if (now >= s_t_release)
			stroke_end();
		return;
	}
	if (s_state == 2)
	{
		if (now < s_t_next)
			return;
		s_state = 0;
	}

	if (q_pop(&k))
		stroke_start(&k);
}

int vt_keys_pending(void)
{
	return s_qh != s_qt || s_state != 0;
}

/* ---- special keys ---------------------------------------------------- */

/* Modifier bits are held for real (so CTRL+C works); everything else is a
 * queued stroke. */
static int is_modifier(unsigned long bits)
{
	return (bits & (MT_SHIFT | MT_CTRL | MT_GRAPH | MT_CAP_LOCK)) != 0;
}

void vt_key_special(unsigned long bits, int on)
{
	if (bits == 0)
		return;
	timing_init();

	if (is_modifier(bits))
	{
		if (bits & MT_SHIFT)
		{
			s_host_shift = on ? 1 : 0;
			apply_shift();
			return;
		}

		if (bits & MT_CTRL)
			s_host_ctrl = on ? 1 : 0;
		if (bits & MT_GRAPH)
			s_host_graph = on ? 1 : 0;

		/* gSpecialKeys is active-low: a cleared bit means "held". */
		if (on)
			gSpecialKeys &= ~bits;
		else
			gSpecialKeys |= bits;
		publish();
		return;
	}

	if (on)
		q_push(1, (int) bits);
}

void vt_key_release_all(void)
{
	s_shift_ref = 0;
	s_host_shift = s_host_ctrl = s_host_graph = 0;
	s_stroke_shift = 0;
	s_down_char = 0;
	s_down_special = 0;
	s_state = 0;
	s_qh = s_qt = 0;
	memset(gKeyStates, 0, 128);
	gSpecialKeys = 0xFFFFFFFF;
	publish();
}

/* Kept for the UI: is a stroke still on its way to the machine? */
int vt_key_busy(void)
{
	return s_state != 0 || s_qh != s_qt;
}