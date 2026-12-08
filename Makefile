# Elephant - a lightweight Mastodon client in C/GTK2
#
# Works with GNU make (Slackware) and the BSD make of NetBSD.
#   make
#   make install            (PREFIX=/usr/local by default)
#   make PREFIX=/usr DESTDIR=/tmp/pkg install
#
# For old Pentium 4 / Xeon (NetBurst) machines:
#   make CFLAGS="-O2 -march=pentium4"

PREFIX   ?= /usr/local
BINDIR   ?= $(PREFIX)/bin
DATADIR  ?= $(PREFIX)/share
CC       ?= cc
CFLAGS   ?= -O2
PKGS      = gtk+-2.0 libcurl json-c

PKG_CFLAGS != pkg-config --cflags $(PKGS)
PKG_LIBS   != pkg-config --libs $(PKGS)

WARN      = -Wall -Wextra -Wno-unused-parameter -Wno-deprecated-declarations
ALL_CFLAGS = -std=gnu99 $(WARN) $(CFLAGS) $(PKG_CFLAGS)

OBJS = src/account.o src/api.o src/config.o src/html.o src/main.o src/theme.o \
       src/net.o src/post.o src/prefs.o src/timeline.o src/viewer.o

all: elephant

elephant: $(OBJS)
	$(CC) $(LDFLAGS) -o elephant $(OBJS) $(PKG_LIBS) -lpthread -lm

.SUFFIXES: .c .o
.c.o:
	$(CC) $(ALL_CFLAGS) -c $< -o $@

$(OBJS): src/common.h src/net.h src/api.h src/html.h src/config.h \
         src/account.h src/app.h src/post.h src/timeline.h src/viewer.h \
         src/theme.h src/prefs.h

install: elephant
	mkdir -p $(DESTDIR)$(BINDIR) $(DESTDIR)$(DATADIR)/applications
	install -m 755 elephant $(DESTDIR)$(BINDIR)/elephant
	install -m 644 data/elephant.desktop $(DESTDIR)$(DATADIR)/applications/elephant.desktop

uninstall:
	rm -f $(DESTDIR)$(BINDIR)/elephant
	rm -f $(DESTDIR)$(DATADIR)/applications/elephant.desktop

clean:
	rm -f elephant $(OBJS)

.PHONY: all install uninstall clean
