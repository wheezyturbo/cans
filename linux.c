/* Bluetooth on Linux: BlueZ knows the devices, the kernel does the rest */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>

#include "sys.h"

/* from the kernel's headers, so that libbluetooth isn't needed */
#define AF_BT           31
#define BT_L2CAP        0
#define BT_RFCOMM       3
#define SOL_RFCOMM      18
#define RFCOMM_LM       3
#define LM_SECURE       (0x02 | 0x04)    /* authenticated, encrypted */

struct bt_rc { sa_family_t family; uint8_t addr[6]; uint8_t channel; };
struct bt_l2 { sa_family_t family; uint8_t psm[2]; uint8_t addr[6]; uint16_t cid; uint8_t type; };

void sysinit(int argc, char *argv[]) { (void)argc, (void)argv; signal(SIGPIPE, SIG_IGN); }

/* ask the headphones which channel Sony's service is on; 0 if they don't say */
static int
findchannel(const uint8_t *addr)
{
	static const uint8_t req[] = { 0x06, 0, 1, 0, 27,        /* search, 27 bytes */
		0x35, 0x11, 0x1c, SONY_UUID, 0x02, 0x00,         /* the service, reply size */
		0x35, 0x03, 0x09, 0x00, 0x04, 0x00 };            /* its protocols */
	struct bt_l2 a = { .family = AF_BT, .psm = { 1, 0 } };
	struct timeval tv = { 4, 0 };
	uint8_t b[1024];
	ssize_t n = 0;
	int fd = socket(AF_BT, SOCK_SEQPACKET | SOCK_CLOEXEC, BT_L2CAP);
	if (fd < 0)
		return 0;
	memcpy(a.addr, addr, 6);
	setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
	setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
	if (!connect(fd, (struct sockaddr *)&a, sizeof a) && write(fd, req, sizeof req) == sizeof req)
		n = read(fd, b, sizeof b);
	close(fd);
	for (ssize_t i = 0; i + 4 < n; i++)      /* uuid16 RFCOMM, uint8 channel */
		if (!memcmp(b + i, "\x19\x00\x03\x08", 4) && b[i + 4] >= 1 && b[i + 4] <= 30)
			return b[i + 4];
	return 0;
}

/* the paired headphones, connected ones first */
static int
find(char best[18], char *err, size_t en)
{
	char line[256], cmd[96], name[128] = "", bestname[128] = "", list[64][18];
	unsigned char a[6];
	int n = 0, bestscore = 0, older = 0;
	FILE *f = popen("bluetoothctl devices </dev/null 2>/dev/null", "r");
	if (!f)
		return snprintf(err, en, "Can't run bluetoothctl"), 0;
	while (n < 64 && fgets(line, sizeof line, f))
		if (sscanf(line, "Device %17s", list[n]) == 1 && toaddr(list[n], a))
			n++;
	if (pclose(f) >> 8 == 127)
		return snprintf(err, en, "bluetoothctl is missing. Install bluez (bluez-utils on Arch)"), 0;
	for (int i = 0; i < n; i++) {
		int score = 0, on = 0;
		*name = 0;
		snprintf(cmd, sizeof cmd, "bluetoothctl info %.17s </dev/null 2>/dev/null", list[i]);
		if (!(f = popen(cmd, "r")))
			continue;
		while (fgets(line, sizeof line, f)) {
			if (sscanf(line, " Name: %127[^\n]", name) == 1) continue;
			if (strstr(line, SONY_UUID_TEXT)) score |= 4;
			else if (strstr(line, "96cc203e-5068-46ad-b32d-e316f5e069ba")) older = 1;
			else if (strstr(line, "Connected: yes")) on = 1;
		}
		pclose(f);
		if (strstr(name, "WH-CH720N")) score |= 2;
		if (score && on) score |= 8;
		if (score > bestscore) {
			bestscore = score;
			strcpy(best, list[i]);
			strcpy(bestname, name);
		}
	}
	if (!bestscore)
		snprintf(err, en, older ? "These headphones use Sony's older protocol, which cans doesn't speak" :
			"No Sony headphones are paired with this computer. Pair them in your Bluetooth settings");
	else if (!(bestscore & 8))
		snprintf(err, en, "%s is paired but not connected. Is it turned on?", bestname);
	else if (!strncmp(bestname, "LE-", 3) && !(bestscore & 4))
		snprintf(err, en, "%s is connected over LE Audio, which can't change settings. Pair it again as %s", bestname, bestname + 3);
	else
		return 1;
	return 0;
}

int
btopen(const char *want, char *err, size_t en)
{
	struct bt_rc a = { .family = AF_BT };
	struct timeval tv = { 10, 0 }, none = { 0, 0 };
	char addr[18];
	int fd, lm = LM_SECURE;
	if (want)
		snprintf(addr, sizeof addr, "%s", want);
	else if (!find(addr, err, en))
		return -1;
	if (!toaddr(addr, a.addr))
		return snprintf(err, en, "%s is not a Bluetooth address", addr), -1;
	if (!(a.channel = findchannel(a.addr)))
		a.channel = 18;                  /* where the CH720N is known to have it */
	for (int i = 0; ; i++) {
		if ((fd = socket(AF_BT, SOCK_STREAM | SOCK_CLOEXEC, BT_RFCOMM)) < 0)
			return snprintf(err, en, "No Bluetooth on this computer: %s", strerror(errno)), -1;
		setsockopt(fd, SOL_RFCOMM, RFCOMM_LM, &lm, sizeof lm);
		setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
		if (!connect(fd, (struct sockaddr *)&a, sizeof a))
			break;
		close(fd);
		/* the channel stays busy for a moment after someone else closes it */
		if (errno != EBUSY || i == 4) {
			snprintf(err, en, errno == EBUSY ? "Another program is controlling the headphones" :
				errno == EINPROGRESS || errno == EAGAIN || errno == ETIMEDOUT ? "The headphones don't answer" :
				"Can't open the control channel: %s", strerror(errno));
			return -1;
		}
		nap(400);
	}
	setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &none, sizeof none);
	return fd;
}
