/* terminal, threads and paths on Linux and macOS */
#include <sys/ioctl.h>

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <termios.h>
#include <time.h>

#include "sys.h"

volatile int termquit;
static struct termios orig;

double
now(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec + t.tv_nsec / 1e9;
}

void nap(int ms) { poll(NULL, 0, ms); }
int sockpair(int fd[2]) { return socketpair(AF_UNIX, SOCK_STREAM, 0, fd); }

static void *
call(void *f)
{
	(*(void (**)(void))f)();
	free(f);
	return NULL;
}

int
spawn(void (*f)(void))
{
	pthread_t t;
	void (**p)(void) = malloc(sizeof *p);
	if (!p) return -1;
	*p = f;
	if (pthread_create(&t, NULL, call, p)) {
		free(p);
		return -1;
	}
	return pthread_detach(t);
}

void
ctlpath(char *b, size_t n)
{
	/* only directories that belong to one user */
	const char *d = getenv("XDG_RUNTIME_DIR");
#ifdef __APPLE__
	if (!d) d = getenv("TMPDIR");
#endif
	if (!d || (size_t)snprintf(b, n, "%s/cans.sock", d) >= n) *b = 0;
}

static void
onsignal(int s)
{
	(void)s;
	termquit = 1;
}

/* poll returns early on a signal; the size is read again on every turn */
static void onresize(int s) { (void)s; }

int
termopen(void)
{
	struct sigaction q = { .sa_handler = onsignal }, w = { .sa_handler = onresize };
	struct termios t;
	if (!isatty(0) || !isatty(1) || tcgetattr(0, &orig)) return -1;
	sigaction(SIGINT, &q, NULL);
	sigaction(SIGTERM, &q, NULL);
	sigaction(SIGHUP, &q, NULL);
	sigaction(SIGWINCH, &w, NULL);
	t = orig;
	t.c_iflag &= ~(BRKINT | ICRNL | INPCK | ISTRIP | IXON);
	t.c_lflag &= ~(ECHO | ICANON | IEXTEN | ISIG);
	t.c_cc[VMIN] = 1;
	t.c_cc[VTIME] = 0;
	tcsetattr(0, TCSAFLUSH, &t);
	return 0;
}

int
termread(char *b, size_t n)
{
	ssize_t r = read(0, b, n);
	return r < 0 && (errno == EINTR || errno == EAGAIN) ? 0 : r > 0 ? (int)r : -1;
}

void
termwrite(const char *b, size_t n)
{
	ssize_t w;
	for (; n; b += w, n -= w)
		if ((w = write(1, b, n)) < 0) {
			if (errno != EINTR && errno != EAGAIN) return;
			w = 0;
		}
}

void termclose(void) { tcsetattr(0, TCSAFLUSH, &orig); }

void
termsize(int *w, int *h)
{
	struct winsize ws;
	if (ioctl(1, TIOCGWINSZ, &ws) || !ws.ws_col || !ws.ws_row) ws.ws_col = 80, ws.ws_row = 24;
	*w = ws.ws_col;
	*h = ws.ws_row;
}
