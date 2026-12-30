/* what each system has to provide: posix.c + linux.c or mac.m, or win.c */
#include <stddef.h>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <afunix.h>
#define closesock       closesocket
#define MSG_NOSIGNAL    0
#else
#include <sys/socket.h>
#include <sys/un.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <unistd.h>
#define closesock       close
#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL    0
#endif
#endif

#define SONY_UUID_TEXT  "956c7b26-d49a-4ba8-b03f-b17d393cb6e2"
#define SONY_UUID       0x95, 0x6c, 0x7b, 0x26, 0xd4, 0x9a, 0x4b, 0xa8, \
                        0xb0, 0x3f, 0xb1, 0x7d, 0x39, 0x3c, 0xb6, 0xe2

/* Find the headphones (or the ones at address want) and connect. Blocks, and
 * runs in its own thread. Returns a stream socket, or -1 with err filled in. */
int btopen(const char *want, char *err, size_t n);
int toaddr(const char *s, unsigned char a[6]);  /* text to bytes, last byte first */

void sysinit(int argc, char *argv[]);
double now(void);
void nap(int ms);
int spawn(void (*f)(void));
int sockpair(int fd[2]);
void ctlpath(char *b, size_t n);                /* the running cans listens here */

/* the terminal: raw keys can be read from the socket or tty termopen returns */
int termopen(void);
int termread(char *b, size_t n);
void termwrite(const char *b, size_t n);        /* also when it is a file or a pipe */
void termclose(void);
void termsize(int *w, int *h);
extern volatile int termquit;                   /* asked to stop by a signal */
