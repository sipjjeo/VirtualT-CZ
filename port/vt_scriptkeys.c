/*
 * vt_scriptkeys.c - shared parser for the <TOKEN> syntax used by --script
 * and --keys in both frontends, so the token table lives in one place.
 *
 *   <F1>..<F8>   matrix function keys (F9 = LABEL, F10 = PRINT)
 *   <ESC> <ENTER> <SPACE> <BKSP> <TAB>
 *   <UP> <DOWN> <LEFT> <RIGHT> <INS> <DEL>
 *   <PASTE> <LABEL> <PRINT> <CAPS> <CTRL>
 *
 * <SHIFT> is a modifier and stays in the frontend.
 */
#include <string.h>

#include "VirtualT.h"
#include "io.h"
#include "vt_port.h"

struct script_key
{
	const char    *tag;   /* without the leading '<' */
	unsigned long  bit;
};

static const struct script_key SCRIPT_KEYS[] = {
	{ "F1>",     MT_F1      },
	{ "F2>",     MT_F2      },
	{ "F3>",     MT_F3      },
	{ "F4>",     MT_F4      },
	{ "F5>",     MT_F5      },
	{ "F6>",     MT_F6      },
	{ "F7>",     MT_F7      },
	{ "F8>",     MT_F8      },
	{ "F9>",     MT_LABEL   },
	{ "F10>",    MT_PRINT   },
	{ "ESC>",    MT_ESC     },
	{ "ENTER>",  MT_ENTER   },
	{ "SPACE>",  MT_SPACE   },
	{ "BKSP>",   MT_BKSP    },
	{ "TAB>",    MT_TAB     },
	{ "UP>",     MT_UP      },
	{ "DOWN>",   MT_DOWN    },
	{ "LEFT>",   MT_LEFT    },
	{ "RIGHT>",  MT_RIGHT   },
	{ "INS>",    MT_INS     },
	{ "DEL>",    MT_DEL     },
	{ "PASTE>",  MT_PASTE   },
	{ "LABEL>",  MT_LABEL   },
	{ "PRINT>",  MT_PRINT   },
	{ "CAPS>",   MT_CAP_LOCK},
	{ "CTRL>",   MT_CTRL    },
	{ NULL,      0          }
};

/* Returns the special-key bit for the token that starts at tag, or 0 when the
 * text is not a known token.  *len receives the token length including '>'. */
unsigned long vt_script_special(const char *tag, size_t *len)
{
	int i;

	for (i = 0; SCRIPT_KEYS[i].tag != NULL; i++)
	{
		size_t n = strlen(SCRIPT_KEYS[i].tag);

		if (strncmp(tag, SCRIPT_KEYS[i].tag, n) == 0)
		{
			*len = n;
			return SCRIPT_KEYS[i].bit;
		}
	}
	return 0;
}