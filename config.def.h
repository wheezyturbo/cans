/* cans: copy to config.h, edit, recompile. */

/* your headphones' address, "AA:BB:CC:DD:EE:FF". NULL: find them */
static const char *address = NULL;

/* colours are SGR parameters. The background is always your terminal's own.
 * To follow the terminal palette (pywal etc.) use e.g. "32" for Accent,
 * "90" for Dim and "100" for selbg. */
static const char *style[] = {
	[Norm]   = "0",
	[Bold]   = "1",
	[Dim]    = "38;5;246",
	[Faint]  = "38;5;240",
	[Heading]= "1;38;5;246",
	[Accent] = "38;2;143;201;158",
	[AccentB]= "1;38;2;143;201;158",
	[Error]  = "38;2;224;122;108",
};
static const char *selbg = "48;5;236";   /* cursor line */

static const int widemin = 104;          /* two columns from this width */
static const int lowbattery = 20;        /* percent; shown in the Error colour */

/* Every key runs a command, the same ones ':' and the shell take.
 * Specials: <cr> <esc> <space> <tab> <bs> <up> <down> <left> <right>
 * <pgup> <pgdn> <home> <end> <c-a>..<c-z>. Sequences work; counts too. */
static const Key keys[] = {
	{ "j",       "down" },        { "<down>",  "down" },
	{ "k",       "up" },          { "<up>",    "up" },
	{ "h",       "less" },        { "<left>",  "less" },
	{ "l",       "more" },        { "<right>", "more" },
	{ "gg",      "top" },         { "<home>",  "top" },
	{ "G",       "bottom" },      { "<end>",   "bottom" },
	{ "}",       "section 1" },   { "{",       "section -1" },
	{ "<c-d>",   "section 1" },   { "<c-u>",   "section -1" },
	{ "<tab>",   "column" },      { "<c-w>w",  "column" },
	{ "<space>", "act" },         { "<cr>",    "act" },
	{ "=",       "zero" },
	{ "x",       "forget" },
	{ "n",       "mode nc" },
	{ "a",       "mode ambient" },
	{ "o",       "mode off" },
	{ "v",       "voice toggle" },
	{ "e",       "eq next" },     { "E",       "eq prev" },
	{ "p",       "playpause" },
	{ ">",       "next" },        { "<",       "prev" },
	{ "+",       "volume +1" },   { "-",       "volume -1" },
	{ ":",       "prompt" },
	{ "r",       "refresh" },
	{ "?",       "help" },
	{ "<c-l>",   "redraw" },
	{ "q",       "quit" },        { "ZZ",      "quit" },
};
