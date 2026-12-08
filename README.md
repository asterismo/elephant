# Elephant

A lightweight Mastodon client for old computers, written in C with GTK2.

Elephant talks to the Mastodon REST API and draws everything with plain
GTK2 widgets. It does not embed a web engine and runs no JavaScript, so it
stays fast on 32-bit machines where a modern browser struggles. It is
developed on a dual Xeon "Gallatin" (Pentium 4 era, 32-bit only) running
Slackware 15 and NetBSD.

## Features (0.1)

- Columns side by side, like the Mastodon web deck: **Home**,
  **Notifications**, **This server**, **Federated** and **Explore**
  (trending posts). Choose them in the **View** menu.
- OAuth login: Elephant never sees your password.
- Posts with avatars, clickable links, mentions and hashtags, content
  warnings, sensitive media hidden until you click, and alt text as a
  tooltip.
- Pictures open in a built-in viewer; videos, GIFs and audio open in
  `mpv` (works for PeerTube links too).
- Two looks for posts (**View > Posts**): *Classic*, simple and flat with
  lines between posts, and *Styled*, with rounded cards and avatars.
- Three color themes (**View > Colors**): *System* (your GTK theme),
  *Light* and *Dark*, with the colors of the Mastodon web interface. They
  change at once and cost no memory.
- **Translate** link on posts written in another language (uses the
  translation service of your server).
- **Edit > Preferences**: load thumbnails always, on click or never; open
  content warnings by default; show sensitive media; how often to check
  notifications and timelines; posts kept per column; browser and player.
- Automatic refresh, "load older posts", and a limit of posts kept in
  memory per column.
- Also works with servers that speak the Mastodon API (Akkoma, Pleroma,
  GoToSocial), although it is tested against Mastodon first.

Read-only for now: posting, replying, boosting and favoriting come in 0.2.

## Building

Dependencies: GTK 2, libcurl, json-c and pkg-config.

- **Slackware 15**: all of them come with a full installation.
- **NetBSD** (pkgsrc): `x11/gtk2`, `www/curl`, `textproc/json-c`,
  `devel/pkgconf`.

```sh
make
make install                    # to /usr/local; needs root
make PREFIX=/usr DESTDIR=/tmp/pkg install
```

The Makefile works with GNU make and with the BSD make of NetBSD. For
Pentium 4 / NetBurst Xeons:

```sh
make CFLAGS="-O2 -march=pentium4"
```

## Settings

`~/.config/elephant/elephant.ini` is created on the first run:

```ini
[general]
# Opens web links (the URL is added at the end)
browser=xdg-open
# Plays videos, GIFs and audio
media_player=mpv
# Minutes between automatic refreshes, 0 = never
refresh_minutes=5
# Minutes between checks of the notifications, 0 = never
notif_minutes=2
# Posts kept in memory in each column
max_posts=100
columns=home;notifications;local;explore
# system, light or dark
theme=system
# classic or styled
view=styled
# always, click or never
thumbnails=always
expand_cw=false
show_sensitive=false
```

Comments go on their own line (a `#` after a value is part of the value).
On NetBSD without `xdg-open`, set `browser` to your browser, for example
`browser=palemoon`.

The account (server and access token) is stored in
`~/.config/elephant/account.ini` with mode 0600. Downloaded pictures are
cached in `~/.cache/elephant/img` and deleted after 7 days.

## Testing without a server

`tests/mock_server.py` is a tiny fake Mastodon server:

```sh
python3 tests/mock_server.py 8099 /path/to/test/pictures
```

Log in to `http://127.0.0.1:8099` with the code `GOODCODE`.

## Copyright

Copyright © 2026 Santiago Roland Alvarez (@asterismo)
