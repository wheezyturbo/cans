/* terminal and Bluetooth on Windows 10 and newer */
#include "sys.h"
#include <windows.h>
#include <ws2bth.h>
#include <bluetoothapis.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef ENABLE_VIRTUAL_TERMINAL_INPUT
#define ENABLE_VIRTUAL_TERMINAL_INPUT 0x0200
#endif
#ifndef ENABLE_VIRTUAL_TERMINAL_PROCESSING
#define ENABLE_VIRTUAL_TERMINAL_PROCESSING 0x0004
#endif

volatile int termquit;
static DWORD inmode, outmode;
static int keysock[2] = { -1, -1 };

void
sysinit(int argc, char *argv[])
{
	WSADATA d;
	(void)argc, (void)argv;
	WSAStartup(MAKEWORD(2, 2), &d);
}

double
now(void)
{
	return GetTickCount64() / 1000.0;
}

void nap(int ms) { Sleep(ms); }

static DWORD WINAPI
call(LPVOID f)
{
	((void (*)(void))f)();
	return 0;
}

int
spawn(void (*f)(void))
{
	HANDLE h = CreateThread(NULL, 0, call, (LPVOID)f, 0, NULL);
	if (!h) return -1;
	CloseHandle(h);
	return 0;
}

/* there is no socketpair: connect to ourselves */
int
sockpair(int fd[2])
{
	struct sockaddr_in a = { .sin_family = AF_INET }, peer, self;
	int l = sizeof a, n = sizeof peer, ls = socket(AF_INET, SOCK_STREAM, 0);
	a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	fd[0] = fd[1] = -1;
	if (bind(ls, (struct sockaddr *)&a, l) || getsockname(ls, (struct sockaddr *)&a, &l) || listen(ls, 1))
		goto bad;
	fd[0] = socket(AF_INET, SOCK_STREAM, 0);
	if (connect(fd[0], (struct sockaddr *)&a, l)) goto bad;
	fd[1] = accept(ls, (struct sockaddr *)&peer, &n);
	n = sizeof self;
	/* make sure that it was us who connected */
	if (fd[1] < 0 || getsockname(fd[0], (struct sockaddr *)&self, &n) || self.sin_port != peer.sin_port) goto bad;
	closesocket(ls);
	return 0;
bad:
	closesocket(ls);
	if (fd[0] >= 0) closesocket(fd[0]);
	if (fd[1] >= 0) closesocket(fd[1]);
	return -1;
}

void
ctlpath(char *b, size_t n)
{
	const char *d = getenv("LOCALAPPDATA");
	if (!d || (size_t)snprintf(b, n, "%s\\cans.sock", d) >= n) *b = 0;
}

/* a console can't be polled together with sockets, so a thread passes the keys on */
static void
keys(void)
{
	char b[1024];
	DWORD n;
	while (ReadFile(GetStdHandle(STD_INPUT_HANDLE), b, sizeof b, &n, NULL) && n)
		if (send(keysock[1], b, n, 0) <= 0) break;
	closesocket(keysock[1]);
}

int
termopen(void)
{
	HANDLE in = GetStdHandle(STD_INPUT_HANDLE), out = GetStdHandle(STD_OUTPUT_HANDLE);
	if (!GetConsoleMode(in, &inmode) || !GetConsoleMode(out, &outmode) || sockpair(keysock)) return -1;
	SetConsoleMode(out, outmode | ENABLE_PROCESSED_OUTPUT | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
	SetConsoleMode(in, ENABLE_VIRTUAL_TERMINAL_INPUT | ENABLE_EXTENDED_FLAGS);
	if (spawn(keys)) return -1;
	return keysock[0];
}

int
termread(char *b, size_t n)
{
	int r = recv(keysock[0], b, (int)n, 0);
	return r > 0 ? r : -1;
}

/* UTF-16 to a console, which doesn't depend on its code page; UTF-8 elsewhere */
void
termwrite(const char *b, size_t n)
{
	static wchar_t w[1 << 15];
	HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
	DWORD m, done;
	int l;
	if (!GetConsoleMode(out, &m)) {
		WriteFile(out, b, (DWORD)n, &done, NULL);
		return;
	}
	l = MultiByteToWideChar(CP_UTF8, 0, b, (int)n, w, sizeof w / sizeof *w);
	for (int i = 0; i < l; i += done)
		if (!WriteConsoleW(out, w + i, l - i, &done, NULL) || !done) return;
}

void
termclose(void)
{
	SetConsoleMode(GetStdHandle(STD_INPUT_HANDLE), inmode);
	SetConsoleMode(GetStdHandle(STD_OUTPUT_HANDLE), outmode);
}

void
termsize(int *w, int *h)
{
	CONSOLE_SCREEN_BUFFER_INFO i;
	*w = 80, *h = 24;
	if (!GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &i)) return;
	*w = i.srWindow.Right - i.srWindow.Left + 1;
	*h = i.srWindow.Bottom - i.srWindow.Top + 1;
}

static int
find(BTH_ADDR *addr, char *err, size_t en)
{
	BLUETOOTH_DEVICE_SEARCH_PARAMS p = { .dwSize = sizeof p, .fReturnAuthenticated = TRUE,
		.fReturnRemembered = TRUE, .fReturnConnected = TRUE };
	BLUETOOTH_DEVICE_INFO d = { .dwSize = sizeof d };
	static const wchar_t *names[] = { L"WH-CH720N", L"WH-", L"WF-", L"LinkBuds", L"ULT WEAR" };
	int best = 0, on = 0;
	char name[128] = "";
	HBLUETOOTH_DEVICE_FIND f = BluetoothFindFirstDevice(&p, &d);
	if (f) {
		do {
			int score = 0;
			for (int i = 0; i < 5 && !score; i++)
				if (!wcsncmp(d.szName, names[i], wcslen(names[i]))) score = i ? 1 : 2;
			if (score && d.fConnected) score += 4;
			if (score > best) {
				best = score, on = d.fConnected;
				*addr = d.Address.ullLong;
				WideCharToMultiByte(CP_UTF8, 0, d.szName, -1, name, sizeof name - 1, NULL, NULL);
			}
		} while (BluetoothFindNextDevice(f, &d));
		BluetoothFindDeviceClose(f);
	}
	if (!best)
		snprintf(err, en, "No Sony headphones are paired with this computer. Pair them in Windows Settings, under Bluetooth");
	else if (!on)
		snprintf(err, en, "%s is paired but not connected. Is it turned on?", name);
	return best && on;
}

int
btopen(const char *want, char *err, size_t en)
{
	SOCKADDR_BTH a = { .addressFamily = AF_BTH, .serviceClassId =
		{ 0x956c7b26, 0xd49a, 0x4ba8, { 0xb0, 0x3f, 0xb1, 0x7d, 0x39, 0x3c, 0xb6, 0xe2 } } };
	unsigned char b[6];
	ULONG yes = 1;
	SOCKET s;
	if (want) {
		if (!toaddr(want, b)) return snprintf(err, en, "%s is not a Bluetooth address", want), -1;
		for (int i = 0; i < 6; i++) a.btAddr |= (BTH_ADDR)b[i] << (8 * i);
	} else if (!find(&a.btAddr, err, en))
		return -1;
	if ((s = socket(AF_BTH, SOCK_STREAM, BTHPROTO_RFCOMM)) == INVALID_SOCKET)
		return snprintf(err, en, "No Bluetooth on this computer (error %d)", WSAGetLastError()), -1;
	setsockopt(s, SOL_RFCOMM, SO_BTH_ENCRYPT, (char *)&yes, sizeof yes);
	/* port 0: Windows looks the service up itself */
	if (connect(s, (struct sockaddr *)&a, sizeof a)) {
		int e = WSAGetLastError();
		closesocket(s);
		if (e == WSAEADDRINUSE || e == WSAEACCES) snprintf(err, en, "Another program is controlling the headphones");
		else if (e == WSAETIMEDOUT || e == WSAEHOSTDOWN) snprintf(err, en, "The headphones don't answer");
		else if (e == WSASERVICE_NOT_FOUND) snprintf(err, en, "These headphones don't have the settings service cans knows");
		else snprintf(err, en, "Can't open the control channel (error %d)", e);
		return -1;
	}
	return (int)s;
}
