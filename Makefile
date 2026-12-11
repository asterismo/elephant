# Elephant - a lightweight Mastodon client in C/GTK2
#
# Works with GNU make (Slackware, Debian/Ubuntu) and the BSD make of NetBSD.
#   make
#   make install            (PREFIX=/usr/local by default)
#   make uninstall          (with the same PREFIX)
#   make PREFIX=/usr DESTDIR=/tmp/pkg install
#   make icons              (redraws the icons; needs rsvg-convert)
#
# For old Pentium 4 / Xeon (NetBurst) machines:
#   make CFLAGS="-O2 -march=pentium4"

APP       = elephant
PREFIX   ?= /usr/local
BINDIR   ?= $(PREFIX)/bin
DATADIR  ?= $(PREFIX)/share
CC       ?= cc
CFLAGS   ?= -O2
PKGS      = gtk+-2.0 libcurl json-c fontconfig

PKG_CFLAGS != pkg-config --cflags $(PKGS)
PKG_LIBS   != pkg-config --libs $(PKGS)

WARN      = -Wall -Wextra -Wno-unused-parameter -Wno-deprecated-declarations
ALL_CFLAGS = -std=gnu99 $(WARN) $(CFLAGS) $(PKG_CFLAGS) -DELEPHANT_DATADIR=\"$(DATADIR)\"

OBJS = src/account.o src/api.o src/browse.o src/compose.o src/config.o src/emoji.o src/html.o src/main.o src/theme.o \
       src/net.o src/post.o src/prefs.o src/timeline.o src/viewer.o

ICON_SIZES = 16 22 24 32 48 64 128 256
LOGO_SIZES = 48 64 128 256
ACTION_SIZES = 16 22 24 32
ACTIONS    = elephant-refresh elephant-go-top
ICONDIR    = $(DATADIR)/icons/hicolor

all: $(APP)

$(APP): $(OBJS)
	$(CC) $(LDFLAGS) -o $(APP) $(OBJS) $(PKG_LIBS) -lpthread -lm

.SUFFIXES: .c .o
.c.o:
	$(CC) $(ALL_CFLAGS) -c $< -o $@

$(OBJS): src/common.h src/net.h src/api.h src/html.h src/config.h \
         src/account.h src/app.h src/post.h src/timeline.h src/viewer.h \
         src/theme.h src/prefs.h src/emoji.h src/compose.h src/browse.h

icons:
	python3 data/icons/make_icons.py

install: $(APP)
	mkdir -p $(DESTDIR)$(BINDIR) $(DESTDIR)$(DATADIR)/applications \
		$(DESTDIR)$(ICONDIR)/scalable/apps
	install -m 755 $(APP) $(DESTDIR)$(BINDIR)/$(APP)
	mkdir -p $(DESTDIR)$(DATADIR)/$(APP)/fonts
	install -m 644 data/fonts/NotoColorEmoji.ttf data/fonts/OFL.txt $(DESTDIR)$(DATADIR)/$(APP)/fonts/
	install -m 644 data/$(APP).desktop $(DESTDIR)$(DATADIR)/applications/$(APP).desktop
	install -m 644 data/icons/hicolor/scalable/apps/$(APP).svg \
		data/icons/hicolor/scalable/apps/$(APP)-logo.svg $(DESTDIR)$(ICONDIR)/scalable/apps/
	for s in $(ICON_SIZES); do \
		mkdir -p $(DESTDIR)$(ICONDIR)/$${s}x$${s}/apps; \
		install -m 644 data/icons/hicolor/$${s}x$${s}/apps/$(APP).png \
			$(DESTDIR)$(ICONDIR)/$${s}x$${s}/apps/$(APP).png; \
	done
	for s in $(LOGO_SIZES); do \
		install -m 644 data/icons/hicolor/$${s}x$${s}/apps/$(APP)-logo.png \
			$(DESTDIR)$(ICONDIR)/$${s}x$${s}/apps/$(APP)-logo.png; \
	done
	mkdir -p $(DESTDIR)$(ICONDIR)/scalable/actions
	for a in $(ACTIONS); do \
		install -m 644 data/icons/hicolor/scalable/actions/$$a.svg $(DESTDIR)$(ICONDIR)/scalable/actions/; \
		for s in $(ACTION_SIZES); do \
			mkdir -p $(DESTDIR)$(ICONDIR)/$${s}x$${s}/actions; \
			install -m 644 data/icons/hicolor/$${s}x$${s}/actions/$$a.png \
				$(DESTDIR)$(ICONDIR)/$${s}x$${s}/actions/$$a.png; \
		done; \
	done
	@if [ -z "$(DESTDIR)" ]; then \
		gtk-update-icon-cache -q -f -t $(ICONDIR) 2>/dev/null || true; \
		update-desktop-database -q $(DATADIR)/applications 2>/dev/null || true; \
	fi

uninstall:
	rm -f $(DESTDIR)$(BINDIR)/$(APP) \
		$(DESTDIR)$(DATADIR)/applications/$(APP).desktop \
		$(DESTDIR)$(ICONDIR)/scalable/apps/$(APP).svg \
		$(DESTDIR)$(ICONDIR)/scalable/apps/$(APP)-logo.svg
	rm -rf $(DESTDIR)$(DATADIR)/$(APP)
	for a in $(ACTIONS); do \
		rm -f $(DESTDIR)$(ICONDIR)/scalable/actions/$$a.svg; \
		for s in $(ACTION_SIZES); do rm -f $(DESTDIR)$(ICONDIR)/$${s}x$${s}/actions/$$a.png; done; \
	done
	for s in $(ICON_SIZES); do \
		rm -f $(DESTDIR)$(ICONDIR)/$${s}x$${s}/apps/$(APP).png \
			$(DESTDIR)$(ICONDIR)/$${s}x$${s}/apps/$(APP)-logo.png; \
	done
	@if [ -z "$(DESTDIR)" ]; then \
		gtk-update-icon-cache -q -f -t $(ICONDIR) 2>/dev/null || true; \
		update-desktop-database -q $(DATADIR)/applications 2>/dev/null || true; \
	fi

clean:
	rm -f $(APP) $(OBJS)

.PHONY: all icons install uninstall clean
