/* Bluetooth on macOS. IOBluetooth only works from the main thread of a program
 * that sits in its run loop, so cans starts itself a second time as a bridge:
 * RFCOMM on one side, a socket on the other, which is its standard input. */
#import <Foundation/Foundation.h>
#import <IOKit/IOReturn.h>
#import <IOBluetooth/IOBluetooth.h>
#include <fcntl.h>
#include <mach-o/dyld.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>

#include "sys.h"

extern char **environ;

@interface Bridge : NSObject <IOBluetoothRFCOMMChannelDelegate>
@end

static IOBluetoothRFCOMMChannel *chan;

static void
fail(NSString *s)
{
	NSString *line = [NSString stringWithFormat:@"!%@\n", s];
	(void)!write(0, line.UTF8String, strlen(line.UTF8String));
	exit(1);
}

@implementation Bridge
- (void)rfcommChannelOpenComplete:(IOBluetoothRFCOMMChannel *)c status:(IOReturn)e {
	if (e != kIOReturnSuccess)
		fail(e == kIOReturnBusy || e == kIOReturnExclusiveAccess ? @"Another program is controlling the headphones" :
			[NSString stringWithFormat:@"Can't open the control channel (error %x)", e]);
	chan = c;
	(void)!write(0, "+\n", 2);
	dispatch_source_t s = dispatch_source_create(DISPATCH_SOURCE_TYPE_READ, 0, 0, dispatch_get_main_queue());
	dispatch_source_set_event_handler(s, ^{
		char b[256];
		ssize_t n = read(0, b, sizeof b);
		if (n <= 0) {
			[chan closeChannel];
			exit(0);
		}
		if ([chan writeSync:(void *)b length:(UInt16)n] != kIOReturnSuccess) exit(1);
	});
	dispatch_resume(s);
	(void)CFBridgingRetain(s);
}
- (void)rfcommChannelData:(IOBluetoothRFCOMMChannel *)c data:(void *)p length:(size_t)n {
	for (size_t i = 0; i < n; ) {
		ssize_t w = write(0, (char *)p + i, n - i);
		if (w <= 0) exit(1);
		i += w;
	}
}
- (void)rfcommChannelClosed:(IOBluetoothRFCOMMChannel *)c {
	exit(0);
}
@end

static IOBluetoothSDPServiceRecord *
service(IOBluetoothDevice *d)
{
	static const unsigned char u[] = { SONY_UUID };
	return [d getServiceRecordForUUID:[IOBluetoothSDPUUID uuidWithBytes:u length:sizeof u]];
}

static void
bridge(const char *want)
{
	@autoreleasepool {
		IOBluetoothDevice *best = nil;
		BluetoothRFCOMMChannelID ch = 18;
		IOBluetoothSDPServiceRecord *r;
		IOBluetoothRFCOMMChannel *c = nil;
		static Bridge *me;
		if (*want)
			best = [IOBluetoothDevice deviceWithAddressString:@(want)];
		else
			for (IOBluetoothDevice *d in [IOBluetoothDevice pairedDevices]) {
				BOOL sony = service(d) != nil || [d.name hasPrefix:@"WH-CH720N"];
				if (sony && (!best || (d.isConnected && !best.isConnected))) best = d;
			}
		if (!best)
			fail(@"No Sony headphones are paired with this Mac. Pair them in System Settings, under Bluetooth");
		if (!best.isConnected)
			fail([NSString stringWithFormat:@"%@ is paired but not connected. Is it turned on?", best.name]);
		if ((r = service(best))) [r getRFCOMMChannelID:&ch];
		me = [Bridge new];
		IOReturn e = [best openRFCOMMChannelAsync:&c withChannelID:ch delegate:me];
		if (e != kIOReturnSuccess)
			fail([NSString stringWithFormat:@"Can't open the control channel (error %x)", e]);
		chan = c;
		[[NSRunLoop mainRunLoop] run];
	}
}

void
sysinit(int argc, char *argv[])
{
	signal(SIGPIPE, SIG_IGN);
	if (argc == 3 && !strcmp(argv[1], "--bridge")) {
		bridge(argv[2]);
		exit(1);
	}
}

int
btopen(const char *want, char *err, size_t en)
{
	char self[4096], line[256];
	uint32_t n = sizeof self;
	size_t got = 0;
	int fd[2];
	pid_t pid;
	posix_spawn_file_actions_t fa;
	posix_spawnattr_t at;
	char *argv[] = { "cans", "--bridge", (char *)(want ? want : ""), NULL };
	if (_NSGetExecutablePath(self, &n) || sockpair(fd))
		return snprintf(err, en, "Can't start the Bluetooth bridge"), -1;
	posix_spawn_file_actions_init(&fa);
	posix_spawn_file_actions_adddup2(&fa, fd[1], 0);
	posix_spawn_file_actions_addopen(&fa, 1, "/dev/null", O_WRONLY, 0);
	posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
	posix_spawnattr_init(&at);
	posix_spawnattr_setflags(&at, POSIX_SPAWN_CLOEXEC_DEFAULT);
	signal(SIGCHLD, SIG_IGN);                /* nobody waits for the bridge */
	n = posix_spawn(&pid, self, &fa, &at, argv, environ);
	posix_spawn_file_actions_destroy(&fa);
	posix_spawnattr_destroy(&at);
	close(fd[1]);
	/* first a line that says how it went, then whatever the headphones send */
	while (!n && got < sizeof line - 1) {
		struct pollfd p = { .fd = fd[0], .events = POLLIN };
		if (poll(&p, 1, 20000) <= 0 || read(fd[0], line + got, 1) != 1) break;
		if (line[got++] == '\n') {
			if (*line == '+') return fd[0];
			line[got - 1] = 0;
			snprintf(err, en, "%s", line + 1);
			close(fd[0]);
			return -1;
		}
	}
	close(fd[0]);
	snprintf(err, en, "macOS didn't let cans use Bluetooth. Allow your terminal in System Settings, Privacy & Security, Bluetooth");
	return -1;
}
