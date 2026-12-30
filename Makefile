VERSION = 0.1.0
PREFIX  = /usr/local
MANPREFIX = $(PREFIX)/share/man

CFLAGS   = -std=gnu99 -Os -Wall -Wextra
CPPFLAGS = -D_GNU_SOURCE -D_DARWIN_C_SOURCE -DVERSION=\"$(VERSION)\"

DEPS = cans.c sys.h config.h Makefile

cans: $(DEPS) posix.c linux.c mac.m
	@case `uname` in \
	Darwin) set -x; $(CC) $(CPPFLAGS) $(CFLAGS) -fobjc-arc -o $@ cans.c posix.c mac.m $(LDFLAGS) \
		-framework Foundation -framework IOBluetooth ;; \
	*) set -x; $(CC) $(CPPFLAGS) $(CFLAGS) -o $@ cans.c posix.c linux.c $(LDFLAGS) -lpthread ;; \
	esac

# on Linux, with mingw-w64: make cans.exe
WINCC = x86_64-w64-mingw32-gcc
cans.exe: $(DEPS) win.c
	$(WINCC) $(CPPFLAGS) -D__USE_MINGW_ANSI_STDIO=1 $(CFLAGS) -static -s -o $@ cans.c win.c -lws2_32 -lbthprops

config.h:
	cp config.def.h $@

check: cans
	./tests/run.sh

dist:
	git archive --prefix=cans-$(VERSION)/ -o cans-$(VERSION).tar.gz HEAD

clean:
	rm -rf cans cans.exe tests/tmp

install: cans
	mkdir -p $(DESTDIR)$(PREFIX)/bin $(DESTDIR)$(MANPREFIX)/man1
	install -m 755 cans $(DESTDIR)$(PREFIX)/bin/cans
	install -m 644 cans.1 $(DESTDIR)$(MANPREFIX)/man1/cans.1

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/cans $(DESTDIR)$(MANPREFIX)/man1/cans.1

.PHONY: check clean dist install uninstall
