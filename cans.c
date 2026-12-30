/* cans: control panel for Sony WH-CH720N headphones. See LICENSE. */
#include <ctype.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <strings.h>
#include <sys/stat.h>
#endif

#include "sys.h"

#define LEN(a)          (sizeof(a) / sizeof *(a))
#define MIN(a, b)       ((a) < (b) ? (a) : (b))
#define MAX(a, b)       ((a) > (b) ? (a) : (b))
#define CLAMP(x, a, b)  MIN(MAX(x, a), b)

enum { Norm, Bold, Dim, Faint, Heading, Accent, AccentB, Error, StyleMask = 15, SelBg = 16 };

/* message kinds: the two command tables, and acknowledgements */
enum { Ack = 0x01, T1 = 0x0c, T2 = 0x0e };

/* functions the headphones can say they have, table 1 then table 2 */
enum { FPowerOff = 0x23, FAutoOff = 0x24, FEq = 0x50, FButton = 0x69, FNcAsm = 0x6b,
       FAlert = 0x90, FPlay = 0xa1, FGs = 0xd1, FPrior = 0xe1, FDsee = 0xe2,
       FAssist = 0xf4, FReset = 0xf9,
       FPairClassic = 0x130, FPairClass = 0x132, FPairLE = 0x133,
       FGuide = 0x140, FGuideVol = 0x142, FGuideLang = 0x144, FGuideOnly = 0x145 };

/* everything that has a value */
enum { None, Mode, Level, Voice, Preset, Band, Dsee, Prior, Play, Volume, Gs, Dev,
       Pairing, Button, Assist, AutoOff, Guide, GuideVol, PowerOff, Reset };

enum { Blank, Head, Text, Choice, Slider, Centred, Action };   /* kinds of row */

typedef struct { const char *seq, *cmd; } Key;
typedef struct { int v; const char *key, *label; } Opt;
typedef struct { int kind, id, arg; char label[48]; } Row;
typedef struct { int y, x0, x1, row, v; } Hit;                 /* v: option, -1 row, -2 slider */
typedef struct { uint8_t kind, n, b[60]; } Msg;
typedef struct { char s[24]; uint8_t n, w; int st; } Cell;
typedef struct { char addr[18], name[64]; int on; } Device;

#include "config.h"

static struct {
	uint8_t has[64];
	char model[64], fw[32], addr[18];
	int battery, charging, codec;
	int on, mode, voice, level, button;
	int eq, eqok, nband, band[10], npreset;
	struct { int id; char name[32]; } preset[32];
	int dsee, dseeok, prior;
	struct { int known, on; char name[64]; } gs[4];
	int assist, nassist, assists[8];
	int autooff, lastoff, noff, offs[8];
	int guide, guidevol, volume, playing, pairing;
	char title[256], album[256], artist[256];
	int ndev;
	Device dev[16];
} hp;

static const char *codecs[256] = { [0x01] = "SBC", [0x02] = "AAC", [0x10] = "LDAC",
	[0x20] = "aptX", [0x21] = "aptX HD", [0x30] = "LC3" };

static const Opt onoff[]   = { { 1, "on", "On" }, { 0, "off", "Off" } };
static const Opt modes[]   = { { 1, "nc", "Noise cancelling" }, { 2, "ambient", "Ambient" }, { 0, "off", "Off" } };
static const Opt priors[]  = { { 0, "quality", "Sound quality" }, { 1, "stable", "Stable connection" } };
static const Opt buttons[] = { { 1, "nc-ambient-off", "NC, ambient, off" }, { 2, "nc-ambient", "NC, ambient" },
	{ 3, "nc-off", "NC, off" }, { 4, "ambient-off", "Ambient, off" } };
static const Opt plays[]   = { { 3, "prev", "Previous" }, { 7, "play", "Play" }, { 2, "next", "Next" } };
static const Opt pauses[]  = { { 3, "prev", "Previous" }, { 1, "pause", "Pause" }, { 2, "next", "Next" } };
static const Opt assists[] = { { 0x30, "phone", "Phone's own" }, { 0x31, "google", "Google" },
	{ 0x32, "alexa", "Alexa" }, { 0x33, "xiaowei", "Xiaowei" }, { 0x34, "sony", "Sony" }, { 0xff, "none", "None" } };
static const Opt offs[]    = { { 0, "5", "5 min" }, { 4, "15", "15 min" }, { 1, "30", "30 min" },
	{ 2, "60", "1 h" }, { 3, "180", "3 h" }, { 0x11, "never", "Never" } };
static const Opt presets[] = {
	{ 0x00, "off", "Off" }, { 0x01, "rock", "Rock" }, { 0x02, "pop", "Pop" }, { 0x03, "jazz", "Jazz" },
	{ 0x04, "dance", "Dance" }, { 0x05, "edm", "EDM" }, { 0x06, "rnb", "R&B / hip hop" },
	{ 0x07, "acoustic", "Acoustic" }, { 0x10, "bright", "Bright" }, { 0x11, "excited", "Excited" },
	{ 0x12, "mellow", "Mellow" }, { 0x13, "relaxed", "Relaxed" }, { 0x14, "vocal", "Vocal" },
	{ 0x15, "treble", "Treble boost" }, { 0x16, "bass", "Bass boost" }, { 0x17, "speech", "Speech" },
	{ 0x30, "heavy", "Heavy" }, { 0x31, "clear", "Clear" }, { 0x32, "hard", "Hard" }, { 0x33, "soft", "Soft" },
	{ 0xa0, "manual", "Manual" }, { 0xa1, "custom1", "Custom 1" }, { 0xa2, "custom2", "Custom 2" } };
static const char *bands6[]  = { "Clear bass", "400 Hz", "1 kHz", "2.5 kHz", "6.3 kHz", "16 kHz" };
static const char *bands10[] = { "31 Hz", "63 Hz", "125 Hz", "250 Hz", "500 Hz", "1 kHz", "2 kHz", "4 kHz", "8 kHz", "16 kHz" };

/* settings by the names commands use */
static const struct { const char *name; int id, arg; } settings[] = {
	{ "mode", Mode, 0 }, { "ambient", Level, 0 }, { "voice", Voice, 0 }, { "eq", Preset, 0 },
	{ "bass", Band, 0 }, { "dsee", Dsee, 0 }, { "priority", Prior, 0 }, { "volume", Volume, 0 },
	{ "multipoint", Gs, 0 }, { "pairing", Pairing, 0 }, { "button", Button, 0 }, { "assistant", Assist, 0 },
	{ "autooff", AutoOff, 0 }, { "guidance", Guide, 0 }, { "guidance-volume", GuideVol, 0 },
};

/* the link */
enum { Down, Looking, Hello, Up };
static int link_ = Down, lfd = -1, findfd[2] = { -1, -1 }, asked, ready;
static uint8_t rx[4096];
static size_t rxn;
static Msg queue[96];
static int qn, tries, seq, sent;
static double deadline, retry, polltime, quiet;
static char why[200];

/* the screen */
static int W, H, running = 1, rawmode, prompting, help, count, spin;
static int curid = Mode, curarg, currow, off[2], nrow, split, nhit;
static Row rows[96];
static Hit hits[512];
static Cell *scr, *old;
static char pend[32], input[256], msg[200];
static int msgerr, alertmsg = -1, drag = -1;
static int askid, askarg, askv;
static Device askdev;                    /* the list may change while asking */

/* the command being run for a shell: `cans mode nc` */
static struct { int fd, state, err, id, arg, want; double limit; char cmd[256]; } sh = { .fd = -1 };
static int tui, ttyfd = -1, ctlfd = -1;
static struct sockaddr_un ctladdr;

static void run(const char *line);

static char outb[1 << 15];
static size_t outn;

static void
emitflush(void)
{
	if (outn) termwrite(outb, outn);
	outn = 0;
}

/* terminal output, collected and written in one go */
static void
emit(const char *f, ...)
{
	va_list ap;
	if (outn + 256 > sizeof outb) emitflush();
	va_start(ap, f);
	outn += vsnprintf(outb + outn, sizeof outb - outn, f, ap);
	va_end(ap);
}

static void
restore(void)
{
	if (rawmode) {
		emit("\033[0m\033[?1002l\033[?1006l\033[?25h\033[?1049l");
		emitflush();
		termclose();
		rawmode = 0;
	}
}

static void
die(const char *f, ...)
{
	va_list ap;
	restore();
	fputs("cans: ", stderr);
	va_start(ap, f);
	vfprintf(stderr, f, ap);
	va_end(ap);
	putc('\n', stderr);
	exit(1);
}

static void
say(int err, const char *f, ...)
{
	va_list ap;
	va_start(ap, f);
	vsnprintf(msg, sizeof msg, f, ap);
	va_end(ap);
	msgerr = err;
	if (sh.state && err)
		sh.err = 1;
}

/* names come from other devices: keep control characters away from the tty */
static void
copy(char *d, size_t size, const uint8_t *s, size_t n)
{
	size_t j = 0;
	for (size_t i = 0; i < n && j + 1 < size; i++)
		if (s[i] >= 0x20 && s[i] != 0x7f)
			d[j++] = s[i];
	d[j] = 0;
}

static int has(int f) { return hp.has[f >> 3] >> (f & 7) & 1; }

int
toaddr(const char *s, unsigned char a[6])
{
	unsigned v[6];
	char end;
	if (sscanf(s, "%2x:%2x:%2x:%2x:%2x:%2x%c", v, v + 1, v + 2, v + 3, v + 4, v + 5, &end) != 6)
		return 0;
	for (int i = 0; i < 6; i++)
		a[5 - i] = v[i];
	return 1;
}

/* ---- the link: framing, acknowledgements, a queue with one message in flight ---- */

static void
linkdown(const char *f, ...)
{
	va_list ap;
	if (lfd >= 0)
		closesock(lfd);
	lfd = -1;
	if (f) {
		va_start(ap, f);
		vsnprintf(why, sizeof why, f, ap);
		va_end(ap);
	}
	link_ = Down;
	retry = now() + 2;
	qn = tries = sent = asked = ready = 0;
	rxn = 0;
	alertmsg = -1;
	if (prompting == 'y')
		prompting = 0;
}

static void
frame(int kind, int s, const uint8_t *p, size_t n)
{
	uint8_t raw[80], out[170], sum = 0;
	size_t o = 0, r = 0;
	raw[r++] = kind;
	raw[r++] = s;
	raw[r++] = 0, raw[r++] = 0, raw[r++] = n >> 8, raw[r++] = n;
	if (n) memcpy(raw + r, p, n);
	r += n;
	for (size_t i = 0; i < r; i++)
		sum += raw[i];
	raw[r++] = sum;
	out[o++] = 0x3e;
	for (size_t i = 0; i < r; i++)
		if (raw[i] >= 0x3c && raw[i] <= 0x3e)
			out[o++] = 0x3d, out[o++] = raw[i] & 0xef;
		else
			out[o++] = raw[i];
	out[o++] = 0x3c;
	if (send(lfd, (char *)out, o, MSG_NOSIGNAL) != (int)o)
		linkdown("Lost the connection");
}

static void
pump(void)
{
	if (lfd < 0 || link_ < Hello || sent || !qn)
		return;
	sent = 1;
	deadline = now() + 1;
	frame(queue[0].kind, seq, queue[0].b, queue[0].n);
}

/* setting commands are the get command + 2 in every family */
static int isset(const Msg *m) { return m->b[0] != 0x94 && m->b[0] != 0xc4 && (m->b[0] & 7) == 0 && (m->b[0] & 15) == 8; }

static void
tx_(int kind, const uint8_t *b, size_t n)
{
	Msg m = { .kind = kind, .n = n };
	if (link_ < Hello)
		return;
	memcpy(m.b, b, n);
	/* a newer value replaces one that is still waiting; a slider sends dozens.
	 * Not for playback buttons, addresses or answers to questions. */
	for (int i = sent; i < qn; i++) {
		Msg *q = &queue[i];
		if (q->kind == kind && q->b[0] == b[0] && q->b[1] == b[1] &&
		    (isset(&m) ? b[0] != 0x98 : n == q->n && !memcmp(q->b, b, n) && b[0] != 0xa4)) {
			memmove(q, q + 1, (--qn - i) * sizeof *q);
			break;
		}
	}
	if (qn == LEN(queue))
		return;
	queue[qn++] = m;
	pump();
}
#define tx(kind, ...) tx_(kind, (const uint8_t[]){ __VA_ARGS__ }, sizeof (const uint8_t[]){ __VA_ARGS__ })

/* is a newer value for this parameter still on its way out? */
static int
stale(int kind, int set, int type)
{
	for (int i = 0; i < qn; i++)
		if (queue[i].kind == kind && queue[i].b[0] == set && queue[i].b[1] == type)
			return 1;
	return 0;
}

static int pairtype(void) { return has(FPairClass) || has(FPairLE) ? 2 : 0; }
static int guidetype(void) { return has(FGuide) ? 0 : has(FGuideLang) ? 2 : has(FGuideOnly) ? 3 : 1; }
static int canguide(void) { return has(FGuide) || has(0x141) || has(FGuideVol) || has(FGuideLang) || has(FGuideOnly); }
static int canpair(void) { return has(FPairClassic) || has(FPairClass) || has(FPairLE); }

static void
askall(void)
{
	asked = 1;
	tx(T1, 0x04, 0x01);
	tx(T1, 0x04, 0x02);
	if (has(0x20)) tx(T1, 0x22, 0x00);
	if (has(FNcAsm)) tx(T1, 0x66, 0x17);
	if (has(FButton)) tx(T1, 0x66, 0x30);
	if (has(FEq)) {
		tx(T1, 0x50, 0x00, 0x01);
		tx(T1, 0x52, 0x00);
		tx(T1, 0x56, 0x00);
	}
	if (has(0x12)) tx(T1, 0x12, 0x02);
	if (has(FPlay)) {
		tx(T1, 0xa6, 0x01);
		tx(T1, 0xa6, 0x20);
		tx(T1, 0xa2, 0x01);
	}
	if (has(FDsee)) {
		tx(T1, 0xe2, 0x01);
		tx(T1, 0xe6, 0x01);
	}
	if (has(FPrior)) tx(T1, 0xe6, 0x00);
	for (int i = 0; i < 4; i++)
		if (has(FGs + i)) {
			tx(T1, 0xd0, 0xd1 + i, 0x01);
			tx(T1, 0xd6, 0xd1 + i);
		}
	if (canpair()) {
		tx(T2, 0x32, pairtype());
		tx(T2, 0x36, pairtype());
	}
	if (has(FAutoOff)) {
		tx(T1, 0x20, 0x04);
		tx(T1, 0x26, 0x04);
	}
	if (has(FAssist)) {
		tx(T1, 0xf0, 0x04);
		tx(T1, 0xf6, 0x04);
	}
	if (canguide()) tx(T2, 0x46, guidetype());
	if (has(FGuideVol)) tx(T2, 0x46, 0x20);
	if (has(FAlert)) tx(T1, 0x94, 0x00, 0x00);       /* tell us before disconnecting */
}

/* ---- what the headphones say ---- */

static const char *
alerttext(int m)
{
	switch (m) {
	case 0x00: case 0x01: case 0x06: case 0x07: case 0x24: case 0x25: case 0x26: case 0x27:
	case 0x2c: case 0x2d: case 0x2e: case 0x30: case 0x31:
		return "The headphones will disconnect for a moment to change this";
	case 0x08: case 0x2b: return "This makes the battery run down faster";
	case 0x05: return "Only one voice assistant can be used at a time";
	case 0x1c: case 0x71: return "Sound may cut out more with sound quality first";
	case 0x29: case 0x2a: return "LDAC can't be used with this setting";
	case 0x70: case 0x72: return "LDAC with two devices connected can make the sound cut out";
	}
	return NULL;
}

static void
setsupport(int base, const uint8_t *p, int n)
{
	if (n < 3)
		return;
	for (int i = 0; i < p[2] && 4 + i * 2 < n + 1; i++) {
		int f = base + p[3 + i * 2];
		hp.has[f >> 3] |= 1 << (f & 7);
	}
}

static void
heard1(const uint8_t *p, int n)
{
	int c = p[0], k = n > 1 ? p[1] : -1, i, j;
	switch (c) {
	case 0x01:
		if (n < 8 || p[6]) {
			linkdown("These headphones don't answer the commands cans knows");
			retry = now() + 30;
			return;
		}
		link_ = Up;
		tx(T1, 0x06, 0x00);
		if (!p[7])
			tx(T2, 0x06, 0x00);
		else
			polltime = -1;           /* ask as soon as table 1 is in */
		break;
	case 0x05:
		if (n < 3 || p[2] > n - 3) break;
		if (k == 1) copy(hp.model, sizeof hp.model, p + 3, p[2]);
		if (k == 2) copy(hp.fw, sizeof hp.fw, p + 3, p[2]);
		break;
	case 0x07:
		setsupport(0, p, n);
		if (polltime < 0) {
			polltime = 0;
			askall();
		}
		break;
	case 0x13: case 0x15:
		if (k == 2 && n > 2) hp.codec = p[2];
		break;
	case 0x21:
		if (k != 4 || n < 3) break;
		for (hp.noff = i = 0; i < p[2] && 3 + i < n && hp.noff < (int)LEN(hp.offs); i++)
			hp.offs[hp.noff++] = p[3 + i];
		break;
	case 0x23: case 0x25:
		if (k == 0 && n > 3) hp.battery = MIN(p[2], 100), hp.charging = p[3];
		break;
	case 0x27: case 0x29:
		if (k == 4 && n > 3 && !stale(T1, 0x28, 4)) hp.autooff = p[2], hp.lastoff = p[3];
		break;
	case 0x51:
		if (n < 5) break;
		for (hp.npreset = 0, j = 5, i = 0; i < p[4] && j + 1 < n && hp.npreset < (int)LEN(hp.preset); i++) {
			int l = p[j + 1];
			if (j + 2 + l > n) break;
			hp.preset[hp.npreset].id = p[j];
			copy(hp.preset[hp.npreset++].name, sizeof hp.preset->name, p + j + 2, l);
			j += 2 + l;
		}
		break;
	case 0x53: case 0x55:
		if (n > 2) hp.eqok = !p[2];
		break;
	case 0x57: case 0x59:
		if (k || n < 4 || stale(T1, 0x58, 0)) break;
		hp.eq = p[2];
		if ((p[3] == 6 || p[3] == 10) && n >= 4 + p[3])
			for (hp.nband = p[3], i = 0; i < p[3]; i++)
				hp.band[i] = p[4 + i] - (p[3] == 6 ? 10 : 6);
		break;
	case 0x67: case 0x69:
		if (k == 0x17 && n > 6 && !stale(T1, 0x68, 0x17))
			hp.on = p[3], hp.mode = p[4], hp.voice = p[5], hp.level = p[6];
		if (k == 0x30 && n > 2 && !stale(T1, 0x68, 0x30))
			hp.button = p[2];
		break;
	case 0x99:
		if (k || n < 4) break;
		if (p[3] == 0) {                 /* nothing to answer */
			if (alerttext(p[2])) say(0, "%s", alerttext(p[2]));
			break;
		}
		if (!tui || sh.state) {          /* asked for by name: go ahead */
			tx(T1, 0x98, 0x00, p[2], 0x01);
			break;
		}
		alertmsg = p[2];
		prompting = 'y';
		askid = None;
		snprintf(input, sizeof input, "%s", alerttext(p[2]) ? alerttext(p[2]) : "The headphones ask you to confirm this");
		break;
	case 0xa3: case 0xa5:
		if (k == 1 && n > 3) hp.playing = p[3];
		break;
	case 0xa7: case 0xa9:
		if (k == 0x20 && n > 2 && !stale(T1, 0xa8, 0x20)) hp.volume = p[2];
		if (k != 1) break;
		for (i = 0, j = 2; i < 3 && j + 1 < n; i++) {
			char *d = i == 0 ? hp.title : i == 1 ? hp.album : hp.artist;
			int l = MIN(p[j + 1], n - j - 2);
			copy(d, sizeof hp.title, p + j + 2, l);
			j += 2 + l;
		}
		break;
	case 0xd1: case 0xd7: case 0xd9:
		i = k - 0xd1;
		if (i < 0 || i > 3 || n < 4 || p[2] != 0) break;    /* on and off only */
		if (c == 0xd1) {
			if (n > 4 && 5 + p[4] <= n) copy(hp.gs[i].name, sizeof hp.gs->name, p + 5, p[4]);
		} else if (!stale(T1, 0xd8, k))
			hp.gs[i].known = 1, hp.gs[i].on = !p[3];
		break;
	case 0xe3: case 0xe5:
		if (k == 1 && n > 2) hp.dseeok = !p[2];
		break;
	case 0xe7: case 0xe9:
		if (n < 3 || stale(T1, 0xe8, k)) break;
		if (k == 1) hp.dsee = p[2];
		if (k == 0) hp.prior = p[2];
		break;
	case 0xf1:
		if (k != 4 || n < 4) break;
		for (hp.nassist = i = 0; i < p[3] && 4 + i < n && hp.nassist < (int)LEN(hp.assists); i++)
			hp.assists[hp.nassist++] = p[4 + i];
		break;
	case 0xf7: case 0xf9:
		if (k == 4 && n > 2 && !stale(T1, 0xf8, 4)) hp.assist = p[2];
		if (c == 0xf9 && k == 9) {
			say(n > 2 && p[2], n > 2 && p[2] ? "The headphones could not reset" : "Settings reset");
			askall();
		}
		break;
	}
}

static void
heard2(const uint8_t *p, int n)
{
	int k = n > 1 ? p[1] : -1, i, j;
	switch (p[0]) {
	case 0x07:
		setsupport(256, p, n);
		askall();
		break;
	case 0x33: case 0x35:
		if (k == pairtype() && n > 2) hp.pairing = p[2] == 1;
		break;
	case 0x37: case 0x39:
		if (k != pairtype() || n < 3) break;
		for (hp.ndev = i = 0, j = 3; i < p[2] && hp.ndev < (int)LEN(hp.dev); i++) {
			Device *d = &hp.dev[hp.ndev];
			int skip = k == 2 ? 3 : 0;       /* class of device */
			if (j + 19 + skip > n || j + 19 + skip + p[j + 18 + skip] > n) break;
			copy(d->addr, sizeof d->addr, p + j, 17);
			d->on = p[j + 17];
			copy(d->name, sizeof d->name, p + j + 19 + skip, p[j + 18 + skip]);
			if (!*d->name) strcpy(d->name, d->addr);
			j += 19 + skip + p[j + 18 + skip];
			hp.ndev++;
		}
		break;
	case 0x3d:
		if (n > 3 && k != 1) {
			if ((p[3] & 15) == 1 || (p[3] & 15) == 3)
				say(1, p[3] >> 4 == 0 ? "Could not disconnect it" : p[3] >> 4 == 1 ?
					"Could not connect. Is that device nearby, with Bluetooth on?" : "The headphones could not do that");
			tx(T2, 0x36, pairtype());
		}
		break;
	case 0x47: case 0x49:
		if (k == 0x20 && n > 2 && !stale(T2, 0x48, 0x20)) hp.guidevol = (int8_t)p[2];
		if (k == guidetype() && n > 2 && !stale(T2, 0x48, k)) hp.guide = !p[2];
		break;
	}
}

static void
receive(void)
{
	uint8_t raw[sizeof rx], *e;
	int got = recv(lfd, (char *)rx + rxn, sizeof rx - rxn, 0);
	if (got <= 0) {
		linkdown("The headphones disconnected");
		return;
	}
	rxn += got;
	quiet = now();
	while (lfd >= 0 && (e = memchr(rx, 0x3c, rxn))) {
		size_t len = e - rx + 1, r = 0, i = 0, size;
		uint8_t sum = 0;
		while (i < len && rx[i] != 0x3e) i++;
		for (i++; i + 1 < len; i++)
			raw[r++] = rx[i] == 0x3d ? rx[++i] | 0x10 : rx[i];
		memmove(rx, rx + len, rxn -= len);
		if (r < 7)
			continue;
		size = (size_t)raw[2] << 24 | raw[3] << 16 | raw[4] << 8 | raw[5];
		for (i = 0; i < r - 1; i++)
			sum += raw[i];
		if (size != r - 7 || sum != raw[r - 1])
			continue;                /* damaged: not acknowledged, so sent again */
		if (raw[0] == Ack) {
			if (sent && raw[1] == !seq) {
				seq = raw[1];
				memmove(queue, queue + 1, --qn * sizeof *queue);
				sent = tries = 0;
			}
			continue;
		}
		frame(Ack, !raw[1], NULL, 0);
		if (lfd >= 0 && size && (raw[0] == T1 || raw[0] == T2))
			(raw[0] == T1 ? heard1 : heard2)(raw + 6, size);
	}
	if (rxn == sizeof rx)
		rxn = 0;
	pump();
}

static void
opened(void)
{
	link_ = Hello;
	*why = 0;
	memset(&hp, 0, sizeof hp);
	hp.battery = hp.eq = hp.autooff = hp.assist = hp.button = -1;
	hp.eqok = hp.dseeok = 1;
	seq = sent = tries = qn = 0;
	rxn = 0;
	tx(T1, 0x00, 0x00);
}

/* a test headset, "tcp:PORT" on this machine */
static int
simopen(int port, char *err, size_t n)
{
	struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons(port) };
	int fd = socket(AF_INET, SOCK_STREAM, 0);
	a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	if (!connect(fd, (struct sockaddr *)&a, sizeof a))
		return fd;
	closesock(fd);
	snprintf(err, n, "No test headset on port %d", port);
	return -1;
}

/* runs in its own thread, because finding and connecting can block */
static void
finder(void)
{
	struct { int fd; char err[200]; } r = { -1, "Can't connect to the headphones" };
	if (address && !strncmp(address, "tcp:", 4))
		r.fd = simopen(atoi(address + 4), r.err, sizeof r.err);
	else
		r.fd = btopen(address, r.err, sizeof r.err);
	send(findfd[1], (char *)&r, sizeof r, MSG_NOSIGNAL);
}

static void
look(void)
{
	link_ = Looking;
	if (findfd[0] < 0 && sockpair(findfd))
		die("no sockets");
	if (spawn(finder))
		linkdown("Can't start a thread");
}

static void
found(void)
{
	struct { int fd; char err[200]; } r;
	if (recv(findfd[0], (char *)&r, sizeof r, MSG_WAITALL) != sizeof r)
		return;
	if ((lfd = r.fd) < 0)
		linkdown("%s", r.err);
	else
		opened();
}

static void
timers(void)
{
	double t = now();
	if (link_ == Down && t >= retry)
		look();
	else if (sent && t > deadline) {
		if (++tries < 3) {
			sent = 0;
			pump();
		} else if (link_ == Hello)
			linkdown("The headphones don't answer. Turn them off and on");
		else {
			/* some commands are ignored rather than refused */
			int again = !asked || isset(&queue[0]) || queue[0].b[0] == 0xa4;
			if (asked && again)
				say(1, "The headphones ignored that");
			memmove(queue, queue + 1, --qn * sizeof *queue);
			sent = tries = 0;
			if (qn == 0 && again)
				askall();
			pump();
		}
	}
	/* an acknowledgement comes before the answer, so also wait for silence */
	if (link_ == Up && !qn) {
		if (!asked && t - quiet > 1.5)
			askall();
		else if (asked && !ready && t - quiet > 0.3)
			ready = 1, polltime = t + 60;
		else if (ready && t > polltime) {
			polltime = t + 60;
			if (has(0x20)) tx(T1, 0x22, 0x00);
			if (has(FPlay)) tx(T1, 0xa6, 0x01);
		}
	}
}

/* ---- settings: one place that knows how to read and change each ---- */

static const char *
bandname(int i)
{
	return hp.nband == 10 ? bands10[i] : bands6[i];
}

/* the choices for a setting; 0 when it is a number or a button */
static int
options(int id, Opt *o)
{
	int n = 0;
	const Opt *all = onoff;
	size_t len = LEN(onoff);
	switch (id) {
	case Mode: all = modes, len = LEN(modes); break;
	case Prior: all = priors, len = LEN(priors); break;
	case Button: all = buttons, len = LEN(buttons); break;
	case Play: all = hp.playing == 1 ? pauses : plays, len = LEN(plays); break;
	case Voice: case Dsee: case Gs: case Pairing: case Guide: break;
	case Preset:
		for (int i = 0; i < hp.npreset; i++) {
			o[n] = (Opt){ hp.preset[i].id, "", hp.preset[i].name };
			for (size_t j = 0; j < LEN(presets); j++)
				if (presets[j].v == hp.preset[i].id) {
					o[n].key = presets[j].key;
					if (!*o[n].label) o[n].label = presets[j].label;
				}
			if (!*o[n].label) o[n].label = "Preset";
			n++;
		}
		return n;
	case Assist:
		for (size_t j = 0; j < LEN(assists); j++)
			for (int i = 0; i < hp.nassist; i++)
				if (assists[j].v == hp.assists[i]) o[n++] = assists[j];
		return n;
	case AutoOff:
		for (size_t j = 0; j < LEN(offs); j++)
			for (int i = 0; i < hp.noff; i++)
				if (offs[j].v == hp.offs[i]) o[n++] = offs[j];
		return n;
	default: return 0;
	}
	memcpy(o, all, len * sizeof *o);
	return len;
}

static int
range(int id, int *lo, int *hi)
{
	int e = hp.nband == 10 ? 6 : 10;
	switch (id) {
	case Level: *lo = 1, *hi = 20; return 1;
	case Band: *lo = -e, *hi = e; return 1;
	case Volume: *lo = 0, *hi = 30; return 1;
	case GuideVol: *lo = -2, *hi = 2; return 1;
	}
	return 0;
}

static int
get(int id, int arg)
{
	switch (id) {
	case Mode: return hp.on ? hp.mode + 1 : 0;
	case Level: return hp.level;
	case Voice: return hp.voice;
	case Preset: return hp.eq;
	case Band: return hp.band[arg];
	case Dsee: return hp.dsee;
	case Prior: return hp.prior;
	case Volume: return hp.volume;
	case Gs: return hp.gs[arg].on;
	case Dev: return hp.dev[arg].on;
	case Pairing: return hp.pairing;
	case Button: return hp.button;
	case Assist: return hp.assist;
	case AutoOff: return hp.autooff;
	case Guide: return hp.guide;
	case GuideVol: return hp.guidevol;
	}
	return -1;
}

static int
available(int id, int arg)
{
	switch (id) {
	case Mode: case Level: case Voice: return has(FNcAsm);
	case Preset: return has(FEq) && hp.npreset;
	case Band: return has(FEq) && arg < hp.nband;
	case Dsee: return has(FDsee);
	case Prior: return has(FPrior);
	case Play: case Volume: return has(FPlay);
	case Gs: return hp.gs[arg].known;
	case Dev: return arg < hp.ndev;
	case Pairing: return canpair();
	case Button: return has(FButton);
	case Assist: return has(FAssist) && hp.nassist;
	case AutoOff: return has(FAutoOff) && hp.noff;
	case Guide: return canguide();
	case GuideVol: return has(FGuideVol);
	case PowerOff: return has(FPowerOff);
	case Reset: return has(FReset);
	}
	return 0;
}

static void
setdev(const Device *d, int action)
{
	uint8_t b[20] = { 0x3c, pairtype(), action };
	memcpy(b + 3, d->addr, 17);
	tx_(T2, b, sizeof b);
}

static void
set(int id, int arg, int v)
{
	if (link_ != Up) {
		say(1, "Not connected");
		return;
	}
	if (!available(id, arg)) {
		say(1, "These headphones don't have that");
		return;
	}
	switch (id) {
	case Mode: case Level: case Voice:
		if (id == Mode) {
			hp.on = v > 0;
			if (v) hp.mode = v - 1;
		} else if (id == Level) hp.level = v;
		else hp.voice = v;
		tx(T1, 0x68, 0x17, 0x01, hp.on, hp.mode, hp.voice, hp.level);
		tx(T1, 0x66, 0x17);
		break;
	case Preset:
		if (!hp.eqok) say(1, "The equalizer can't be used right now");
		hp.eq = v;
		tx(T1, 0x58, 0x00, v, 0x00);
		tx(T1, 0x56, 0x00);
		break;
	case Band: {
		uint8_t b[14] = { 0x58, 0x00, 0, hp.nband };
		if (!hp.eqok) say(1, "The equalizer can't be used right now");
		hp.band[arg] = v;
		if (hp.eq < 0xa0 || hp.eq > 0xa5) hp.eq = 0xa0;   /* presets stay as they are */
		b[2] = hp.eq;
		for (int i = 0; i < hp.nband; i++)
			b[4 + i] = hp.band[i] + (hp.nband == 6 ? 10 : 6);
		tx_(T1, b, 4 + hp.nband);
		tx(T1, 0x56, 0x00);
		break;
	}
	case Dsee: hp.dsee = v; tx(T1, 0xe8, 0x01, v); tx(T1, 0xe6, 0x01); break;
	case Prior: tx(T1, 0xe8, 0x00, v); break;        /* these two can be declined: */
	case Gs: tx(T1, 0xd8, 0xd1 + arg, 0x00, !v); break;     /* wait for the answer */
	case Play: tx(T1, 0xa4, 0x01, 0x00, v); tx(T1, 0xa2, 0x01); break;
	case Volume: hp.volume = v; tx(T1, 0xa8, 0x20, v); tx(T1, 0xa6, 0x20); break;
	case Dev:
		say(0, v ? "Connecting to %s" : "Disconnecting %s", hp.dev[arg].name);
		setdev(&hp.dev[arg], v ? 1 : 0);
		break;
	case Pairing:
		hp.pairing = v;
		tx(T2, 0x34, pairtype(), v, 0x00);
		tx(T2, 0x32, pairtype());
		break;
	case Button: hp.button = v; tx(T1, 0x68, 0x30, v); tx(T1, 0x66, 0x30); break;
	case Assist: hp.assist = v; tx(T1, 0xf8, 0x04, v); tx(T1, 0xf6, 0x04); break;
	case AutoOff:
		hp.autooff = v;
		if (v < 0x10) hp.lastoff = v;
		tx(T1, 0x28, 0x04, v, hp.lastoff);
		tx(T1, 0x26, 0x04);
		break;
	case Guide: hp.guide = v; tx(T2, 0x48, guidetype(), !v); tx(T2, 0x46, guidetype()); break;
	case GuideVol: hp.guidevol = v; tx(T2, 0x48, 0x20, v, 0x00); tx(T2, 0x46, 0x20); break;
	case PowerOff: tx(T1, 0x24, 0x03, 0x01); say(0, "Turning off"); break;
	case Reset: tx(T1, 0xf8, 0x09, 0x00); break;
	}
}

/* move a setting n steps */
static void
step(int id, int arg, int n, int wrap)
{
	Opt o[32];
	int lo, hi, k = options(id, o), v = get(id, arg);
	if (range(id, &lo, &hi)) {
		int w = CLAMP(v + n, lo, hi);
		if (w != v) set(id, arg, w);
	} else if (id == Play)
		set(id, 0, n < 0 ? 3 : 2);
	else if (k) {
		int i;
		for (i = 0; i < k && o[i].v != v; i++);
		if (i == k) i = n > 0 ? -1 : 0;
		i = wrap ? ((i + n) % k + k) % k : CLAMP(i + n, 0, k - 1);
		if (o[i].v != v) set(id, arg, o[i].v);
	}
}

/* ---- rows ---- */

static void
row(int kind, int id, int arg, const char *label)
{
	Row *r = &rows[nrow];
	if (nrow == LEN(rows) || (id && !available(id, arg)))
		return;
	r->kind = kind, r->id = id, r->arg = arg;
	snprintf(r->label, sizeof r->label, "%s", label);
	nrow++;
}

static void
head(const char *s)
{
	/* a heading that got no rows is dropped */
	if (nrow && rows[nrow - 1].kind == Head)
		nrow -= nrow > 1 && rows[nrow - 2].kind == Blank ? 2 : 1;
	if (s && nrow && (nrow != split || W < widemin)) row(Blank, 0, 0, "");
	if (s) row(Head, 0, 0, s);
}

/* MULTIPOINT_SETTING and the like */
static const char *
gsname(const char *s)
{
	static char b[48];
	size_t i, n;
	if (strstr(s, "MULTIPOINT")) return "Two devices";
	if (strstr(s, "SIDETONE")) return "Hear yourself in calls";
	if (strstr(s, "TOUCH_PANEL")) return "Touch panel";
	snprintf(b, sizeof b, "%s", *s ? s : "Setting");
	n = strlen(b);
	if (n > 8 && !strcmp(b + n - 8, "_SETTING")) b[n - 8] = 0;
	for (i = 0; b[i]; i++)
		b[i] = b[i] == '_' ? ' ' : i ? tolower((unsigned char)b[i]) : b[i];
	return b;
}

static void
build(void)
{
	nrow = split = 0;
	if (link_ != Up)
		return;
	head("Noise control");
	row(Choice, Mode, 0, "Mode");
	row(Slider, Level, 0, "Ambient level");
	row(Choice, Voice, 0, "Focus on voices");
	head("Equalizer");
	row(Choice, Preset, 0, "Preset");
	for (int i = 0; i < hp.nband; i++)
		row(Centred, Band, i, bandname(i));
	head("Sound");
	row(Choice, Dsee, 0, "DSEE upscaling");
	row(Choice, Prior, 0, "Put first");
	head(NULL);
	split = nrow;
	head("Playing");
	if (*hp.title && has(FPlay)) row(Text, 0, 0, "");
	row(Choice, Play, 0, "Controls");
	row(Slider, Volume, 0, "Volume");
	head("Devices");
	for (int i = 0; i < 4; i++)
		row(Choice, Gs, i, gsname(hp.gs[i].name));
	row(Choice, Pairing, 0, "Pairing mode");
	for (int i = 0; i < hp.ndev; i++)
		row(Action, Dev, i, hp.dev[i].name);
	head("Headphones");
	row(Choice, Button, 0, "NC/AMB button");
	row(Choice, Assist, 0, "Voice assistant");
	row(Choice, AutoOff, 0, "Auto power off");
	row(Choice, Guide, 0, "Voice guidance");
	row(Centred, GuideVol, 0, "Guidance volume");
	row(Action, Reset, 0, "Reset settings");
	row(Action, PowerOff, 0, "Turn off");
	head(NULL);
	/* keep the cursor on the setting, not on the line number */
	for (int i = 0; i < nrow; i++)
		if (rows[i].id == curid && rows[i].arg == curarg) {
			currow = i;
			return;
		}
	currow = CLAMP(currow, 0, MAX(nrow - 1, 0));
	for (int i = currow; i < nrow; i++)
		if (rows[i].id) {
			currow = i, curid = rows[i].id, curarg = rows[i].arg;
			return;
		}
}

static void
gorow(int i)
{
	if (i >= 0 && i < nrow && rows[i].id)
		currow = i, curid = rows[i].id, curarg = rows[i].arg;
}

static void
move(int n)
{
	int i = currow, last = currow;
	for (int d = n < 0 ? -1 : 1; n && i + d >= 0 && i + d < nrow; ) {
		i += d;
		if (rows[i].id) last = i, n -= d;
	}
	gorow(last);
}

/* ---- commands: keys, ':' and the shell all end up here ---- */

static const Opt *
match(const Opt *o, int n, const char *s)
{
	size_t l = strlen(s);
	for (int i = 0; i < n; i++)
		if (!strcasecmp(o[i].key, s) || !strcasecmp(o[i].label, s)) return &o[i];
	for (int i = 0; i < n; i++)
		if (l && (!strncasecmp(o[i].key, s, l) || !strncasecmp(o[i].label, s, l))) return &o[i];
	return NULL;
}

static int
number(const char *s, int *v)
{
	char *e;
	long l = strtol(s, &e, 10);
	if (e == s || *e || l < -999 || l > 999) return 0;
	*v = l;
	return 1;
}

static void
ask(int id, int arg, int v, const char *q)
{
	if (!tui || sh.state) {
		set(id, arg, v);
		return;
	}
	if (!available(id, arg))
		return;
	askid = id, askarg = arg, askv = v;
	if (id == Dev) askdev = hp.dev[arg];
	prompting = 'y';
	snprintf(input, sizeof input, "%s", q);
}

static const char *
valuename(int id, int arg)
{
	static char b[128];
	Opt o[32];
	int k = options(id, o), v = get(id, arg), lo, hi;
	for (int i = 0; i < k; i++)
		if (o[i].v == v) {
			snprintf(b, sizeof b, "%s", *o[i].key ? o[i].key : o[i].label);
			return b;
		}
	if (range(id, &lo, &hi)) snprintf(b, sizeof b, lo < 0 && v ? "%+d" : "%d", v);
	else snprintf(b, sizeof b, "?");
	return b;
}

static int
gsarg(void)                              /* which general setting is multipoint */
{
	for (int i = 0; i < 4; i++)
		if (hp.gs[i].known && strstr(hp.gs[i].name, "MULTIPOINT")) return i;
	return 0;
}

/* answer the shell */
static void
shput(const char *f, ...)
{
	char b[2300];
	va_list ap;
	va_start(ap, f);
	vsnprintf(b, sizeof b, f, ap);
	va_end(ap);
	if (tui) send(sh.fd, b, strlen(b), MSG_NOSIGNAL);
	else termwrite(b, strlen(b));
}

static void
status(int brief)
{
	const char *m = !has(FNcAsm) ? "" : get(Mode, 0) == 1 ? " nc" : get(Mode, 0) == 2 ? " ambient" : " off";
	char b[2048];
	size_t n = 0;
#define add(...) (n += snprintf(b + n, sizeof b - n, __VA_ARGS__), n = MIN(n, sizeof b - 1))
	if (brief)
		add("%d%%%s%s\n", hp.battery, hp.charging == 1 ? "+" : "", m);
	else {
		add("model %s\nfirmware %s\n", hp.model, hp.fw);
		if (hp.battery >= 0) add("battery %d\ncharging %s\n", hp.battery, hp.charging == 1 ? "yes" : "no");
		if (codecs[hp.codec & 255]) add("codec %s\n", codecs[hp.codec & 255]);
		for (size_t i = 0; i < LEN(settings); i++) {
			int arg = settings[i].id == Gs ? gsarg() : settings[i].arg;
			if (settings[i].id == Band) {
				if (!hp.nband) continue;
				add("levels");
				for (int j = 0; j < hp.nband; j++) add(" %d", hp.band[j]);
				add("\n");
			} else if (available(settings[i].id, arg))
				add("%s %s\n", settings[i].name, valuename(settings[i].id, arg));
		}
		if (has(FPlay)) add("playing %s\n", hp.playing == 1 ? "yes" : "no");
		if (*hp.title) add("title %s\nartist %s\nalbum %s\n", hp.title, hp.artist, hp.album);
		for (int i = 0; i < hp.ndev; i++)
			add("device %s %s %s\n", hp.dev[i].addr, hp.dev[i].on ? "connected" : "known", hp.dev[i].name);
	}
#undef add
	shput("%s", b);
}

static void
change(int id, int arg, const char *s)
{
	Opt o[32];
	const Opt *m;
	int k = options(id, o), v = 0, lo, hi, isnum = number(s, &v);
	if (range(id, &lo, &hi)) {
		if (!isnum) {
			say(1, "Expected a number from %d to %d", lo, hi);
			return;
		}
		if (lo >= 0 && (*s == '+' || *s == '-'))
			v += get(id, arg);
		if (v < lo || v > hi) {
			if (*s != '+' && *s != '-') {
				say(1, "Expected a number from %d to %d", lo, hi);
				return;
			}
			v = CLAMP(v, lo, hi);
		}
		set(id, arg, v);
	} else if (!strcmp(s, "next") || !strcmp(s, "toggle"))
		step(id, arg, 1, 1);
	else if (!strcmp(s, "prev"))
		step(id, arg, -1, 1);
	else if ((m = match(o, k, s)))
		set(id, arg, m->v);
	else {
		char l[160] = "";
		for (int i = 0; i < k; i++)
			snprintf(l + strlen(l), sizeof l - strlen(l), "%s%s", i ? ", " : "", o[i].key);
		say(1, "Expected one of: %s", l);
	}
	if (sh.state && !msgerr) {
		int w = get(id, arg);
		sh.id = id, sh.arg = arg;
		sh.want = id == Prior || id == Gs ? (m = match(o, k, s)) ? m->v : !w : w;
	}
}

static int
finddev(const char *s)
{
	int hit = -1;
	for (int i = 0; i < hp.ndev; i++)
		if (!strcasecmp(hp.dev[i].addr, s) || !strcasecmp(hp.dev[i].name, s)) return i;
	for (int i = 0; i < hp.ndev; i++)
		if (*s && !strncasecmp(hp.dev[i].name, s, strlen(s))) hit = hit < 0 ? i : -2;
	if (hit < 0) say(1, hit == -1 ? "The headphones don't know a device called %s" : "More than one device starts with %s", s);
	return hit;
}

static void
activate(void)
{
	Opt o[32];
	Row *r = &rows[currow];
	if (!nrow || !r->id) return;
	if (r->id == Dev) set(Dev, r->arg, !hp.dev[r->arg].on);
	else if (r->id == Play) set(Play, 0, hp.playing == 1 ? 1 : 7);
	else if (r->id == PowerOff) ask(PowerOff, 0, 0, "Turn the headphones off?");
	else if (r->id == Reset) ask(Reset, 0, 0, "Reset every setting on the headphones? Paired devices are kept");
	else if (options(r->id, o)) step(r->id, r->arg, 1, 1);
}

static void
section(int d)
{
	int i = currow;
	/* top of this section, then of the next or previous one */
	while (i > 0 && rows[i - 1].kind != Head) i--;
	if (d < 0) {
		for (i -= 2; i > 0 && rows[i - 1].kind != Head; i--);
	} else
		for (i = currow + 1; i < nrow && rows[i - 1].kind != Head; i++);
	while (i >= 0 && i < nrow && !rows[i].id) i++;
	gorow(i);
}

static void
run(const char *line)
{
	char cmd[256], *a;
	int n = MAX(count, 1), v;
	snprintf(cmd, sizeof cmd, "%s", line + strspn(line, " "));
	for (size_t l = strlen(cmd); l && cmd[l - 1] == ' '; ) cmd[--l] = 0;
	if (!*cmd) return;
	msgerr = 0;
	if ((a = strchr(cmd, ' '))) {
		*a++ = 0;
		a += strspn(a, " ");
	} else
		a = cmd + strlen(cmd);

	if (tui && !sh.state) {
		int ui = 1;
		if (!strcmp(cmd, "down")) move(n);
		else if (!strcmp(cmd, "up")) move(-n);
		else if (!strcmp(cmd, "top")) { move(-999); }
		else if (!strcmp(cmd, "bottom")) move(999);
		else if (!strcmp(cmd, "section")) while (n--) section(atoi(a));
		else if (!strcmp(cmd, "less")) { if (nrow) step(rows[currow].id, rows[currow].arg, -n, 0); }
		else if (!strcmp(cmd, "more")) { if (nrow) step(rows[currow].id, rows[currow].arg, n, 0); }
		else if (!strcmp(cmd, "act")) activate();
		else if (!strcmp(cmd, "zero")) { if (nrow && rows[currow].kind == Centred) set(rows[currow].id, rows[currow].arg, 0); }
		else if (!strcmp(cmd, "column")) {
			int w = currow < split, y = currow - (w ? 0 : split), i = MIN((w ? split : 0) + y, w ? nrow - 1 : split - 1);
			for (int d = 0; d < nrow; d++) {
				int up = i - d, dn = i + d;
				if (up >= (w ? split : 0) && rows[up].id) { gorow(up); break; }
				if (dn < (w ? nrow : split) && rows[dn].id) { gorow(dn); break; }
			}
		}
		else if (!strcmp(cmd, "forget")) {
			if (nrow && rows[currow].id == Dev) {
				char q[160];
				snprintf(q, sizeof q, "Make the headphones forget %s?", hp.dev[rows[currow].arg].name);
				ask(Dev, rows[currow].arg, 2, q);
			}
		}
		else if (!strcmp(cmd, "prompt")) prompting = ':', *input = 0;
		else if (!strcmp(cmd, "help")) help = !help;
		else if (!strcmp(cmd, "redraw")) W = 0;
		else if (!strcmp(cmd, "refresh")) { if (link_ == Up) askall(); else retry = 0; }
		else if (!strcmp(cmd, "quit") || !strcmp(cmd, "q")) running = 0;
		else ui = 0;
		if (ui) return;
	}
	if (sh.state && (!strcmp(cmd, "status") || !strcmp(cmd, "-s"))) {
		status(*cmd == '-');
		return;
	}
	if (link_ != Up) {
		say(1, "%s", *why ? why : "Not connected");
		return;
	}
	if (!strcmp(cmd, "next")) set(Play, 0, 2);
	else if (!strcmp(cmd, "prev")) set(Play, 0, 3);
	else if (!strcmp(cmd, "play")) set(Play, 0, 7);
	else if (!strcmp(cmd, "pause")) set(Play, 0, 1);
	else if (!strcmp(cmd, "playpause")) set(Play, 0, hp.playing == 1 ? 1 : 7);
	else if (!strcmp(cmd, "poweroff")) ask(PowerOff, 0, 0, "Turn the headphones off?");
	else if (!strcmp(cmd, "reset")) ask(Reset, 0, 0, "Reset every setting on the headphones? Paired devices are kept");
	else if (!strcmp(cmd, "connect") || !strcmp(cmd, "disconnect")) {
		if ((v = finddev(a)) >= 0) set(Dev, v, *cmd == 'c');
	} else if (!strcmp(cmd, "eq") && strchr(a, ' ')) {      /* eq 0 3 1 0 2 4: every band */
		int b[10], k = 0, lo, hi;
		range(Band, &lo, &hi);
		for (char *w = strtok(a, " "); w; w = strtok(NULL, " "))
			if (k >= hp.nband || !number(w, &b[k]) || b[k] < lo || b[k++] > hi) {
				k = -1;
				break;
			}
		if (k != hp.nband || !k) {
			say(1, "Expected %d numbers from %d to %d", hp.nband, lo, hi);
			return;
		}
		memcpy(hp.band, b, k * sizeof *b);
		set(Band, 0, b[0]);
	} else {
		for (size_t i = 0; i < LEN(settings); i++)
			if (!strcmp(settings[i].name, cmd)) {
				int arg = settings[i].id == Gs ? gsarg() : settings[i].arg;
				if (!available(settings[i].id, arg)) say(1, "These headphones don't have that");
				else if (*a) change(settings[i].id, arg, a);
				else if (sh.state) shput("%s\n", valuename(settings[i].id, arg));
				else say(0, "%s is %s", cmd, valuename(settings[i].id, arg));
				return;
			}
		say(1, "No command called %s", cmd);
	}
}

/* ---- drawing: fill a grid of cells, send the ones that changed ---- */

/* next character of UTF-8 text; broken bytes become '?' */
static const char *
utf8(const char *s, uint32_t *c, int *n)
{
	const unsigned char *u = (const unsigned char *)s;
	int l = *u < 0x80 ? 1 : *u >= 0xf0 ? 4 : *u >= 0xe0 ? 3 : *u >= 0xc2 ? 2 : 0;
	*c = l == 1 ? *u : l == 4 ? *u & 7 : l == 3 ? *u & 15 : *u & 31;
	for (int i = 1; i < l; i++) {
		if ((u[i] & 0xc0) != 0x80) l = 0;
		else *c = *c << 6 | (u[i] & 0x3f);
	}
	*n = l;
	if (!l) *c = '?';
	return s + (l ? l : 1);
}

/* the same on every system, unlike wcwidth */
static int
cells(uint32_t c)
{
	static const struct { uint32_t a, b; int w; } t[] = {
		{ 0x0000, 0x001f, -1 }, { 0x007f, 0x009f, -1 }, { 0x0300, 0x036f, 0 }, { 0x0591, 0x05bd, 0 },
		{ 0x064b, 0x065f, 0 }, { 0x093c, 0x093c, 0 }, { 0x0941, 0x0948, 0 }, { 0x094d, 0x094d, 0 },
		{ 0x0d41, 0x0d44, 0 }, { 0x0d4d, 0x0d4d, 0 }, { 0x0e31, 0x0e31, 0 }, { 0x0e34, 0x0e3a, 0 },
		{ 0x0e47, 0x0e4e, 0 }, { 0x1100, 0x115f, 2 }, { 0x1ab0, 0x1aff, 0 }, { 0x200b, 0x200f, 0 },
		{ 0x2028, 0x202e, -1 }, { 0x2060, 0x2069, -1 }, { 0x20d0, 0x20ff, 0 }, { 0x2e80, 0x303e, 2 },
		{ 0x3041, 0xa4cf, 2 }, { 0xa960, 0xa97f, 2 }, { 0xac00, 0xd7a3, 2 }, { 0xf900, 0xfaff, 2 },
		{ 0xfe00, 0xfe0f, 0 }, { 0xfe20, 0xfe2f, 0 }, { 0xfe30, 0xfe6f, 2 }, { 0xfeff, 0xfeff, 0 },
		{ 0xff00, 0xff60, 2 }, { 0xffe0, 0xffe6, 2 }, { 0x1f300, 0x1f64f, 2 }, { 0x1f680, 0x1f6ff, 2 },
		{ 0x1f900, 0x1f9ff, 2 }, { 0x20000, 0x3fffd, 2 } };
	for (size_t i = 0; i < LEN(t) && c >= t[i].a; i++)
		if (c <= t[i].b) return t[i].w;
	return 1;
}

/* draw s in at most w cells; returns cells used */
static int
put(int y, int x, int w, int st, const char *s)
{
	int used = 0, n, cw;
	uint32_t c;
	Cell *last = NULL;
	if (y < 0 || y >= H || x < 0)
		return 0;
	w = MIN(w, W - x);
	for (const char *e; *s; s = e) {
		e = utf8(s, &c, &n);
		if ((cw = cells(c)) < 0)
			continue;
		if (cw == 0) {
			if (last && last->n + n < (int)sizeof last->s) {
				memcpy(last->s + last->n, s, n);
				last->n += n;
			}
			continue;
		}
		if (used + cw > w) {
			if (last && w > 0) {
				if (last->w == 2)
					last[1] = (Cell){ " ", 1, 1, st };
				*last = (Cell){ "…", 3, 1, st };
			}
			return used;
		}
		last = &scr[y * W + x + used];
		*last = (Cell){ .n = n ? n : 1, .w = cw, .st = st };
		memcpy(last->s, n ? s : "?", last->n);
		if (cw == 2)
			last[1] = (Cell){ .st = st };
		used += cw;
	}
	return used;
}

static int
width(const char *s)
{
	int w = 0, n;
	uint32_t c;
	while (*s) {
		s = utf8(s, &c, &n);
		w += MAX(cells(c), 0);
	}
	return w;
}

static void
flush(void)
{
	int st = -1, cx = -1, cy = -1, any = 0;
	for (int y = 0; y < H; y++)
		for (int x = 0; x < W; x++) {
			Cell *c = &scr[y * W + x], *o = &old[y * W + x];
			if (c->w == 0 || !memcmp(c, o, sizeof *c))
				continue;
			if (!any++)
				emit("\033[?2026h");
			if (cx != x || cy != y)
				emit("\033[%d;%dH", y + 1, x + 1);
			if (c->st != st) {
				st = c->st;
				emit("\033[0;%s%s%sm", style[st & StyleMask], st & SelBg ? ";" : "", st & SelBg ? selbg : "");
			}
			emit("%.*s", c->n, c->s);
			/* terminals disagree on some widths: place the next cell explicitly */
			cx = c->n > 1 ? -1 : x + 1;
			cy = y;
		}
	if (any)
		emit("\033[0m\033[?2026l");
	emitflush();
	memcpy(old, scr, W * H * sizeof *scr);
}

static void
hit(int y, int x0, int x1, int r, int v)
{
	if (nhit < (int)LEN(hits))
		hits[nhit++] = (Hit){ y, x0, x1, r, v };
}

static void
drawrow(int i, int y, int x, int w)
{
	Row *r = &rows[i];
	Opt o[32];
	char b[600];
	int sel = i == currow, bg = sel ? SelBg : 0, lw = MIN(21, w / 3), vx = x + lw + 1, vw = w - lw - 1;
	int k, v, lo, hi, dim = 0;

	if (r->kind == Blank) return;
	if (r->kind == Head) {
		put(y, x, w, Heading, r->label);
		return;
	}
	if (r->kind == Text) {
		int n = put(y, x, w, Bold, hp.title);
		if (*hp.artist && n + 3 < w) put(y, x + n + 2, w - n - 2, Dim, hp.artist);
		return;
	}
	if (sel) {
		for (int j = -1; j <= w; j++) put(y, x + j, 1, Norm | bg, " ");
		put(y, x - 2, 1, Accent, "▎");
	}
	hit(y, x - 2, x + w, i, -1);
	k = options(r->id, o);
	v = get(r->id, r->arg);
	if (r->id == Level || r->id == Voice) dim = get(Mode, 0) != 2;
	if (r->id == Preset || r->id == Band) dim = !hp.eqok;
	if (r->id == Dsee) dim = !hp.dseeok;
	if (r->id == GuideVol) dim = !hp.guide;
	if (r->kind == Action) {
		put(y, x, w - 14, Norm | bg, r->label);
		if (r->id == Dev) {
			const char *s = v ? "connected" : "connect";
			put(y, x + w - width(s), 14, (v ? Accent : Faint) | bg, s);
		}
		return;
	}
	put(y, x, lw, (dim ? Dim : Norm) | bg, r->label);
	if (range(r->id, &lo, &hi)) {
		int bw = MIN(vw - 6, r->kind == Centred ? 41 : 40), at, mid;
		if (r->kind == Centred) bw -= !(bw & 1);
		if (bw < 5) bw = 5;
		at = ((CLAMP(v, lo, hi) - lo) * (bw - 1) * 2 + (hi - lo)) / (2 * (hi - lo));
		mid = r->kind == Centred ? bw / 2 : 0;
		for (int j = 0; j < bw; j++) {
			int in = r->kind == Centred ? (j >= MIN(at, mid) && j <= MAX(at, mid)) : j <= at;
			put(y, vx + j, 1, (j == at ? dim ? Dim : AccentB : in && !dim ? Accent : Faint) | bg,
				j == at ? "●" : r->kind == Centred && j == mid ? "┼" : in ? "━" : "─");
		}
		snprintf(b, sizeof b, r->kind == Centred && v ? "%+d" : "%d", v);
		put(y, vx + bw + 5 - width(b), 6, (dim ? Dim : Norm) | bg, b);
		hit(y, vx, vx + bw - 1, i, -2);
		return;
	}
	/* every choice side by side if they fit, otherwise only the current one */
	int all = 0;
	for (int j = 0; j < k; j++) all += width(o[j].label) + (j ? 3 : 0);
	if (all <= vw) {
		for (int j = 0, cx = vx; j < k; j++) {
			int on = r->id != Play && o[j].v == v;
			int n = put(y, cx, vw, (r->id == Play ? Dim : on ? dim ? Dim : AccentB : Faint) | bg, o[j].label);
			hit(y, cx - 1, cx + n, i, o[j].v);
			cx += n + 3;
		}
		return;
	}
	const char *s = "?";
	int at = -1;
	for (int j = 0; j < k; j++)
		if (o[j].v == v) s = o[j].label, at = j;
	int n = put(y, vx, 2, (at > 0 ? Dim : Faint) | bg, "‹ ");
	hit(y, vx - 1, vx + 1, i, -3);
	n += put(y, vx + n, vw - 4, (dim ? Dim : AccentB) | bg, s);
	put(y, vx + n, 2, (at < k - 1 ? Dim : Faint) | bg, " ›");
	hit(y, vx + n, vx + n + 2, i, -4);
	snprintf(b, sizeof b, "%d of %d", at + 1, k);
	if (n + 12 < vw && at >= 0) put(y, x + w - width(b), 12, Faint | bg, b);
}

static void
drawcolumn(int c, int from, int to, int x, int w)
{
	int y0 = 3, h = H - y0 - 2, n = to - from;
	if (currow >= from && currow < to) {
		int r = currow - from, top = r;
		while (top > 0 && !rows[from + top - 1].id && r - top < 2) top--;   /* keep the heading in view */
		off[c] = CLAMP(off[c], r - h + 1, top);
	}
	off[c] = CLAMP(off[c], 0, MAX(n - h, 0));
	for (int i = 0; i < h && off[c] + i < n; i++)
		drawrow(from + off[c] + i, y0 + i, x, w);
	if (off[c] > 0) put(y0 - 1, x + w - 1, 1, Faint, "↑");
	if (off[c] + h < n) put(y0 + h, x + w - 1, 1, Faint, "↓");
}

static void
drawhelp(void)
{
	static const char *t[][2] = {
		{ "j k", "move" }, { "h l", "change" }, { "5l", "change by 5" }, { "gg G", "first, last" },
		{ "{ }", "section" }, { "tab", "other column" }, { "space", "switch, press, connect" },
		{ "=", "level back to 0" }, { "x", "forget a device" }, { "", "" },
		{ "n a o", "noise cancelling, ambient, off" }, { "v", "focus on voices" }, { "e E", "next, previous preset" },
		{ "p < >", "play or pause, previous, next" }, { "- +", "volume" }, { "", "" },
		{ ":", "any command, such as eq bass" }, { "r", "read everything again" }, { "q", "quit" },
	};
	put(3, 3, W, Heading, "Keys");
	for (int i = 0; i < (int)LEN(t); i++) {
		int h = MAX(H - 7, 1), x = 3 + i / h * 46;
		put(5 + i % h, x, 10, Accent, t[i][0]);
		put(5 + i % h, x + 10, 34, Norm, t[i][1]);
	}
}

static void
draw(void)
{
	static const char *f[] = { "⠋", "⠙", "⠹", "⠸", "⠼", "⠴", "⠦", "⠧", "⠇", "⠏" };
	char b[600];
	int x = 3, w = W - 6;

	for (int i = 0; i < W * H; i++)
		scr[i] = (Cell){ " ", 1, 1, Norm };
	nhit = 0;
	build();
	x += put(1, x, w, link_ == Up ? AccentB : Bold, link_ == Up && *hp.model ? hp.model : "cans") + 3;
	if (link_ == Up) {
		int low = hp.battery >= 0 && hp.battery <= lowbattery && hp.charging != 1, bx;
		snprintf(b, sizeof b, "%s%s%s%s", codecs[hp.codec & 255] ? codecs[hp.codec & 255] : "",
			codecs[hp.codec & 255] && *hp.fw ? " · " : "", *hp.fw ? "firmware " : "", hp.fw);
		if (hp.battery >= 0) {
			char c[64];
			int n = 10, on = (hp.battery * n + 50) / 100;
			snprintf(c, sizeof c, "%s%d%%", hp.charging == 1 ? "charging " : "", hp.battery);
			bx = W - 3 - width(c);
			put(1, bx, 24, low ? Error : Norm, c);
			bx -= n + 2;
			for (int i = 0; i < n; i++) put(1, bx + i, 1, i < MAX(on, 1) ? low ? Error : Accent : Faint, i < MAX(on, 1) ? "━" : "─");
			put(1, x, bx - x - 2, Dim, b);
		} else
			put(1, x, W - x - 3, Dim, b);
	}
	if (help)
		drawhelp();
	else if (link_ != Up) {
		int y = H / 2 - 1;
		snprintf(b, sizeof b, "%s", *why ? why : "Looking for your headphones");
		put(y, MAX(3, (W - width(b)) / 2), W - 6, Norm, b);
		snprintf(b, sizeof b, "%s %s", f[spin % LEN(f)], *why ? "trying again" : "connecting");
		put(y + 2, MAX(3, (W - width(b)) / 2), W - 6, Dim, b);
	} else if (W >= widemin && nrow > split) {
		int cw = MIN((W - 6 - 7) / 2, 76), rx_ = 3 + cw + 7;
		drawcolumn(0, 0, split, 3, cw);
		drawcolumn(1, split, nrow, rx_, cw);
		for (int y = 3; y < H - 2; y++) put(y, 3 + cw + 3, 1, Faint, "│");
	} else
		drawcolumn(0, 0, nrow, 3, w);

	if (prompting == ':') {
		int n = put(H - 1, 3, w, Accent, ":");
		n += put(H - 1, 3 + n, w - n - 1, Norm, input);
		put(H - 1, 3 + n, 1, Accent, "█");
	} else if (prompting == 'y') {
		int n = put(H - 1, 3, w - 6, Bold, input);
		put(H - 1, 3 + n + 2, 6, Accent, "y / n");
		hit(H - 1, 3 + n + 2, 3 + n + 2, -1, 'y');
		hit(H - 1, 3 + n + 6, 3 + n + 6, -1, 'n');
	} else {
		if (*msg) put(H - 1, 3, w - 8, msgerr ? Error : Dim, msg);
		put(H - 1, W - 9, 6, Faint, help ? "? back" : "? keys");
		hit(H - 1, W - 9, W - 4, -1, '?');
	}
	flush();
}

/* ---- input ---- */

static void
promptkey(const char *k)
{
	size_t n = strlen(input);
	if (prompting == 'y') {
		int yes = !strcmp(k, "y") || !strcmp(k, "Y") || !strcmp(k, "<cr>");
		prompting = 0;
		*msg = 0;
		if (alertmsg >= 0) {
			tx(T1, 0x98, 0x00, alertmsg, yes);
			alertmsg = -1;
		} else if (yes && askid == Dev && askv == 2) {
			setdev(&askdev, 2);
		} else if (yes)
			set(askid, askarg, askv);
		return;
	}
	if (!strcmp(k, "<esc>") || !strcmp(k, "<c-c>") || (!strcmp(k, "<bs>") && !n)) {
		prompting = 0;
	} else if (!strcmp(k, "<cr>")) {
		char line[sizeof input];
		strcpy(line, input);
		prompting = 0;
		run(line);
	} else if (!strcmp(k, "<bs>")) {
		do n--; while (n > 0 && (input[n] & 0xc0) == 0x80);
		input[n] = 0;
	} else if (!strcmp(k, "<c-u>"))
		*input = 0;
	else if (!strcmp(k, "<tab>")) {
		for (size_t i = 0; n && i < LEN(settings); i++)
			if (!strncmp(settings[i].name, input, n)) {
				snprintf(input, sizeof input, "%s ", settings[i].name);
				break;
			}
	} else {
		if (!strcmp(k, "<space>")) k = " ";
		else if (!strcmp(k, "<lt>")) k = "<";
		else if (*k == '<') return;
		if (n + strlen(k) < sizeof input) strcat(input, k);
	}
}

static void
key(const char *k)
{
	int prefix = 0;
	if (prompting) {
		promptkey(k);
		return;
	}
	if (!strcmp(k, "<lt>")) k = "<";
	*msg = 0;
	if (!*pend && isdigit((unsigned char)*k) && (*k != '0' || count)) {
		count = MIN(count * 10 + *k - '0', 999);
		return;
	}
	if (!strcmp(k, "<esc>")) {
		*pend = count = help = 0;
		return;
	}
	if (!strcmp(k, "<c-c>")) {
		running = 0;
		return;
	}
	if (strlen(pend) + strlen(k) >= sizeof pend) *pend = 0;
	strcat(pend, k);
	for (size_t i = 0; i < LEN(keys); i++) {
		if (!strcmp(keys[i].seq, pend)) {
			*pend = 0;
			run(keys[i].cmd);
			count = 0;
			return;
		}
		prefix |= !strncmp(keys[i].seq, pend, strlen(pend));
	}
	if (!prefix) *pend = count = 0;
}

static void
slide(const Hit *h, int x)
{
	Row *r = &rows[h->row];
	int lo, hi, v, n = h->x1 - h->x0;
	if (h->row >= nrow || !range(r->id, &lo, &hi)) return;
	v = lo + ((CLAMP(x, h->x0, h->x1) - h->x0) * (hi - lo) * 2 + n) / (2 * n);
	if (v != get(r->id, r->arg)) set(r->id, r->arg, v);
}

static void
mouse(int b, int x, int y, int press)
{
	static Hit held;
	int best = -1;
	if (!press) {
		drag = -1;
		return;
	}
	if (b & 32) {                            /* dragging */
		if (drag >= 0) slide(&held, x);
		return;
	}
	for (int i = 0; i < nhit; i++)
		if (hits[i].y == y && x >= hits[i].x0 && x <= hits[i].x1) best = i;      /* the last is on top */
	if (b == 64 || b == 65) {
		if (prompting) return;
		if (best >= 0 && hits[best].v == -2) {   /* wheel on a slider moves it */
			gorow(hits[best].row);
			step(rows[currow].id, rows[currow].arg, b == 64 ? 1 : -1, 0);
		} else
			move(b == 64 ? -1 : 1);
		return;
	}
	if (b || best < 0) return;
	Hit h = hits[best];
	if (h.row < 0) {
		key(h.v == 'y' ? "y" : h.v == 'n' ? "n" : "?");
		return;
	}
	if (prompting) return;
	*msg = 0;
	gorow(h.row);
	if (h.v == -2) {
		held = h;
		drag = 1;
		slide(&h, x);
	} else if (h.v == -3 || h.v == -4)
		step(rows[currow].id, rows[currow].arg, h.v == -3 ? -1 : 1, 0);
	else if (h.v == -1) {
		if (rows[currow].kind == Action) activate();
	} else
		set(rows[currow].id, rows[currow].arg, h.v);
}

static void
readkeys(void)
{
	static const struct { const char *seq, *name; } esc[] = {
		{ "[A", "<up>" }, { "[B", "<down>" }, { "[C", "<right>" }, { "[D", "<left>" },
		{ "OA", "<up>" }, { "OB", "<down>" }, { "OC", "<right>" }, { "OD", "<left>" },
		{ "[H", "<home>" }, { "[F", "<end>" }, { "OH", "<home>" }, { "OF", "<end>" },
		{ "[1~", "<home>" }, { "[4~", "<end>" }, { "[5~", "<pgup>" }, { "[6~", "<pgdn>" },
	};
	char b[4096], k[16], c1;
	int n = termread(b, sizeof b - 1);
	if (n < 0) running = 0;
	if (n <= 0) return;
	b[n] = 0;
	for (int i = 0; i < n; ) {
		unsigned char c = b[i];
		size_t e;
		int mb, mx, my, used;
		if (c == 27 && i + 1 < n) {
			for (e = 0; e < LEN(esc) && strncmp(b + i + 1, esc[e].seq, strlen(esc[e].seq)); e++);
			if (sscanf(b + i, "\033[<%d;%d;%d%c%n", &mb, &mx, &my, &c1, &used) == 4) {
				mouse(mb, mx - 1, my - 1, c1 == 'M');
				i += used;
				build();
			} else if (e < LEN(esc)) {
				key(esc[e].name);
				i += 1 + strlen(esc[e].seq);
			} else if (b[i + 1] == '[') {    /* unknown sequence: skip it */
				for (i += 2; i < n && (b[i] < '@' || b[i] > '~'); i++);
				i++;
			} else {
				key("<esc>");
				i++;
			}
			continue;
		}
		if (c == 27) strcpy(k, "<esc>");
		else if (c == '\r' || c == '\n') strcpy(k, "<cr>");
		else if (c == '\t') strcpy(k, "<tab>");
		else if (c == 127 || c == 8) strcpy(k, "<bs>");
		else if (c == ' ') strcpy(k, "<space>");
		else if (c == '<') strcpy(k, "<lt>");
		else if (c < 27) snprintf(k, sizeof k, "<c-%c>", c + 'a' - 1);
		else {
			int l = 1;
			while (i + l < n && (b[i + l] & 0xc0) == 0x80 && l < 6) l++;
			snprintf(k, sizeof k, "%.*s", l, b + i);
			i += l - 1;
		}
		i++;
		key(k);
	}
}

/* ---- commands from the shell ---- */

enum { ShIdle, ShReading, ShWaiting, ShRunning };

static void
shdone(void)
{
	if (sh.err && tui) shput("!%s\n", *msg ? msg : "It didn't work");
	else if (sh.err) fprintf(stderr, "cans: %s\n", *msg ? msg : "It didn't work");
	if (tui) closesock(sh.fd);
	sh.fd = -1;
	sh.state = ShIdle;
	if (tui) *msg = 0;
	else running = 0;
}

/* wait for the headphones to be ready, run the command, wait for them to finish */
static void
shell(void)
{
	double t = now();
	if (sh.state == ShWaiting) {
		if (link_ == Down && *why) {
			say(1, "%s", why);
			shdone();
		} else if (ready) {
			sh.state = ShRunning;
			sh.id = None;
			*msg = msgerr = 0;
			quiet = t;
			run(sh.cmd);
			if (sh.err) shdone();
			else if (!qn) shdone();
		} else if (t > sh.limit) {
			say(1, "The headphones don't answer");
			shdone();
		}
	} else if (sh.state == ShRunning) {
		/* changing some settings makes them hang up: that is success */
		if (link_ != Up) shdone();
		else if (!qn && t - quiet > (sh.id == Prior || sh.id == Gs ? 0.8 : 0.3)) {
			if (sh.id && get(sh.id, sh.arg) != sh.want) say(1, "The headphones didn't accept that");
			shdone();
		} else if (t > sh.limit) {
			say(1, "The headphones don't answer");
			shdone();
		}
	}
}

static void
start(int fd, const char *cmd)
{
	snprintf(sh.cmd, sizeof sh.cmd, "%s", cmd);
	sh.fd = fd;
	sh.err = 0;
	sh.state = ShWaiting;
	sh.limit = now() + 20;
}

static void
shread(void)
{
	char b[256];
	int n = recv(sh.fd, b, sizeof b - 1, 0);
	if (n <= 0) {
		closesock(sh.fd);
		sh.fd = -1;
		sh.state = ShIdle;
		return;
	}
	b[n] = 0;
	b[strcspn(b, "\n")] = 0;
	start(sh.fd, b);
}

static void
shaccept(void)
{
	if ((sh.fd = accept(ctlfd, NULL, NULL)) >= 0) sh.state = ShReading;
}

/* hand the command to a cans that is already open; -1 if there is none */
static int
forward(const char *cmd)
{
	char b[4096];
	size_t got = 0;
	int n, fd;
	if (!*ctladdr.sun_path || (fd = socket(AF_UNIX, SOCK_STREAM, 0)) < 0)
		return -1;
	if (connect(fd, (struct sockaddr *)&ctladdr, sizeof ctladdr)) {
		closesock(fd);
		return -1;
	}
	if (cmd) {
		send(fd, cmd, strlen(cmd), MSG_NOSIGNAL);
		send(fd, "\n", 1, MSG_NOSIGNAL);
		while (got < sizeof b - 1 && (n = recv(fd, b + got, sizeof b - 1 - got, 0)) > 0) got += n;
	}
	b[got] = 0;
	closesock(fd);
	if (*b == '!') {
		fprintf(stderr, "cans: %s", b + 1);
		return 1;
	}
	termwrite(b, got);
	return 0;
}

/* ---- setup ---- */

static void
resize(void)
{
	int w, h;
	termsize(&w, &h);
	if (w == W && h == H)
		return;
	W = w, H = h;
	scr = realloc(scr, W * H * sizeof *scr);
	old = realloc(old, W * H * sizeof *old);
	if (!scr || !old) die("out of memory");
	memset(old, 0, W * H * sizeof *old);
	emit("\033[0m\033[2J");
}

static void
openui(void)
{
	if (*ctladdr.sun_path) {
		if (forward(NULL) == 0) die("already open in another terminal");
		remove(ctladdr.sun_path);
		if ((ctlfd = socket(AF_UNIX, SOCK_STREAM, 0)) >= 0 &&
		    (bind(ctlfd, (struct sockaddr *)&ctladdr, sizeof ctladdr) || listen(ctlfd, 8))) {
			closesock(ctlfd);
			ctlfd = -1;
		}
#ifndef _WIN32
		if (ctlfd >= 0) chmod(ctladdr.sun_path, 0600);
#endif
	}
	if ((ttyfd = termopen()) < 0) die("not a terminal");
	rawmode = tui = 1;
	emit("\033[?1049h\033[?25l\033[?1002h\033[?1006h");
}

static void
usage(void)
{
	fputs("usage: cans [-a address] [command]\n"
	      "       cans            open the control panel\n"
	      "       cans mode nc    change a setting; without a value, print it\n"
	      "       cans status     print everything\n"
	      "       cans -s         battery and mode on one line, for a status bar\n"
	      "       cans -v\n"
	      "settings: mode ambient voice eq bass dsee priority volume multipoint pairing\n"
	      "          button assistant autooff guidance guidance-volume\n"
	      "actions:  play pause playpause next prev connect disconnect reset poweroff\n", stderr);
	exit(1);
}

int
main(int argc, char *argv[])
{
	char cmd[256] = "";
	int i;

	sysinit(argc, argv);
	for (i = 1; i < argc && argv[i][0] == '-'; i++) {
		if (!strcmp(argv[i], "-a") && i + 1 < argc)
			address = argv[++i];
		else if (!strcmp(argv[i], "-v")) {
			puts("cans " VERSION);
			return 0;
		} else if (!strcmp(argv[i], "-s") && i + 1 == argc)
			strcpy(cmd, "-s");
		else
			usage();
	}
	for (; i < argc; i++)
		snprintf(cmd + strlen(cmd), sizeof cmd - strlen(cmd), "%s%s", *cmd ? " " : "", argv[i]);

	ctladdr.sun_family = AF_UNIX;
	ctlpath(ctladdr.sun_path, sizeof ctladdr.sun_path);
	if (*cmd) {
		if ((i = forward(cmd)) >= 0) return i;
		start(1, cmd);
	} else
		openui();

	while (running && !termquit) {
		int idle = tui && link_ == Up && !qn && !sh.state && ready;
		struct { int fd; void (*f)(void); } on[] = {
			{ ttyfd, readkeys }, { lfd, receive }, { findfd[0], found },
			{ sh.state ? -1 : ctlfd, shaccept }, { sh.state == ShReading ? sh.fd : -1, shread } };
		fd_set r;
		struct timeval tv = { 0, idle ? 500000 : 50000 };
		int n = -1, seen = lfd;
		if (tui) {
			resize();
			draw();
		}
		FD_ZERO(&r);
		for (i = 0; i < (int)LEN(on); i++)
			if (on[i].fd >= 0) {
				FD_SET(on[i].fd, &r);
				n = MAX(n, on[i].fd);
			}
		/* not poll: macOS can't poll terminals. Windows can't select nothing */
		if (n < 0) nap(50);
		else if (select(n + 1, &r, NULL, NULL, &tv) > 0)
			for (i = 0; i < (int)LEN(on); i++)
				if (on[i].fd >= 0 && FD_ISSET(on[i].fd, &r) && (i != 1 || lfd == seen)) on[i].f();
		spin++;
		timers();
		if (sh.state) shell();
	}
	restore();
	if (ctlfd >= 0) {
		closesock(ctlfd);
		remove(ctladdr.sun_path);
	}
	if (lfd >= 0) closesock(lfd);
	return !tui && sh.err;
}
