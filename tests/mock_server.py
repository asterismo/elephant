#!/usr/bin/env python3
"""Tiny fake Mastodon server to test Elephant without a real instance.

    python3 tests/mock_server.py [port] [media_dir]

OAuth: valid authorization codes are GOODCODE (token "tok", @santiago) and
GOODCODE2 (token "tok2", @roland, another Home).
GET /_add?n=5 adds n new posts to the home timeline.
"""
import json
import os
import re
import sys
import urllib.parse
from datetime import datetime, timedelta, timezone
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

PORT = int(sys.argv[1]) if len(sys.argv) > 1 else 8099
MEDIA = sys.argv[2] if len(sys.argv) > 2 else "/tmp/mock_media"
BASE = f"http://127.0.0.1:{PORT}"
NOW = datetime.now(timezone.utc)

NAMES = [("ana", "Ana Pérez 🇺🇾"), ("observatorio", "Observatorio 🔭"),
         ("lucia", "Lucía"), ("bot", ""), ("pedro", "Pedro <script>")]


def account(i):
    acct, name = NAMES[i % len(NAMES)]
    if i % 3 == 0:
        acct += "@astrodon.social"
    return {"id": str(i), "acct": acct, "display_name": name,
            "avatar": f"{BASE}/media/avatar{i % 5}.png",
            "avatar_static": f"{BASE}/media/avatar{i % 5}.png"}


def media(kind, n, desc=None):
    return {"id": str(n), "type": kind,
            "url": f"{BASE}/media/photo{n % 3}.png",
            "preview_url": f"{BASE}/media/photo{n % 3}.png",
            "remote_url": None, "description": desc}


def status(sid):
    i = sid
    s = {"id": str(sid),
         "created_at": (NOW - timedelta(minutes=(2000 - sid) * 7)).strftime("%Y-%m-%dT%H:%M:%S.000Z"),
         "url": f"{BASE}/@x/{sid}", "spoiler_text": "", "sensitive": False,
         "replies_count": i % 4, "reblogs_count": i % 7, "favourites_count": i % 11,
         "account": account(i), "media_attachments": [], "reblog": None, "poll": None,
         "language": "en" if sid % 2 else "es", "visibility": "public",
         "content": f"<p>Post número {sid}. Hola <a href=\"{BASE}/@ana\" class=\"u-url mention\">@<span>ana</span></a> "
                    f"y <a href=\"{BASE}/tags/astro\" class=\"mention hashtag\">#<span>astro</span></a> &amp; amigos. 🌝✨❤️ 👨‍👩‍👧 1️⃣ ⚠️</p>"}
    s["favourited"] = sid in FAV
    s["reblogged"] = sid in REB
    s["favourites_count"] += 1 if sid in FAV else 0
    s["reblogs_count"] += 1 if sid in REB else 0
    s["mentions"] = [{"acct": "ana"}, {"acct": "santiago"}, {"acct": "lucia@astrodon.social"}]
    s["visibility"] = "direct" if sid % 17 == 0 else "private" if sid % 13 == 0 else "public"
    s["quotes_count"] = sid % 4
    s["quote_approval"] = {"automatic": ["public"], "manual": [],
                           "current_user": "denied" if sid % 13 == 0 else
                                           "manual" if sid % 5 == 0 else "automatic"}
    k = sid % 9
    if k == 1:
        s["content"] = ("<p>Júpiter esta noche con el refractor de 80 mm. Seeing regular, "
                        "pero se ven bien las bandas y la Gran Mancha Roja. Mirá la página: "
                        "<a href=\"https://www.example.com/planetaria/jupiter/2026/diciembre?x=1&amp;y=2\">"
                        "<span class=\"invisible\">https://www.</span><span class=\"ellipsis\">"
                        "example.com/planetaria/jupit</span><span class=\"invisible\">er/2026/diciembre"
                        "?x=1&amp;y=2</span></a></p><p>Segundo párrafo con &lt;símbolos&gt; y "
                        "un texto bastante largo para ver cómo se corta la línea cuando la ventana "
                        "es angosta. 🌝</p>")
        s["media_attachments"] = [media("image", sid, "Júpiter con dos bandas oscuras. " + "Una descripción larga, como las que se escriben para accesibilidad: " * 3 + "\n\n@ana@astrodon.social\n@lucia@astrodon.social\n@pedro@mastodon.social\n\nTexto de prueba para ver que el panel tiene su propio scroll y nunca empuja la ventana fuera de la pantalla. " * 3)]
    elif k == 2:
        s["spoiler_text"] = "Spoiler de la serie"
        s["sensitive"] = True
        s["content"] = "<p>Texto oculto detrás de la advertencia.</p>"
        s["media_attachments"] = [media("image", sid, "foto oculta")]
    elif k == 3:
        s["reblog"] = status(sid + 5000) if sid < 5000 else None
        s["content"] = ""
    elif k == 4:
        s["media_attachments"] = [media("image", sid + j, f"foto {j}") for j in range(4)]
    elif k == 5:
        s["media_attachments"] = [media("video", sid, "un video")]
        s["media_attachments"][0]["url"] = "https://example.com/video.mp4"
    elif k == 6:
        s["sensitive"] = True
        s["media_attachments"] = [media("image", sid, None)]
    elif k == 7:
        s["poll"] = {"id": "1"}
        s["content"] = "<p>¿Qué preferís?</p>"
    return s


TIMELINE = list(range(1100, 1000, -1))   # newest first
MEDIA_N = [100]
FAV = set()
REB = set()
PENDING = {}
PEOPLE = [("ana", "Ana Pérez 🇺🇾"), ("anibal", "Aníbal"), ("ana@astrodon.social", "Ana (astro)"),
          ("lucia", "Lucía"), ("luchuco", "Luchuco Cadáver"), ("observatorio", "Observatorio 🔭")]
TAGS = ["astro", "astronomia", "astrophotography", "astrofotografia", "luna", "jupiter"]


def search(q, kind):
    if kind == "hashtags":
        return {"accounts": [], "statuses": [],
                "hashtags": [{"name": t} for t in TAGS if t.startswith(q)][:6]}
    return {"hashtags": [], "statuses": [],
            "accounts": [{"acct": a, "display_name": n} for a, n in PEOPLE
                         if a.startswith(q) or n.lower().startswith(q)][:6]}


class H(BaseHTTPRequestHandler):
    def log_message(self, fmt, *a):
        sys.stderr.write("MOCK %s %s\n" % (self.command, self.path))

    def send(self, code, obj, ctype="application/json", raw=None):
        body = raw if raw is not None else json.dumps(obj).encode()
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def raw(self):
        n = int(self.headers.get("Content-Length") or 0)
        return self.rfile.read(n)

    def form(self):
        return dict(urllib.parse.parse_qsl(self.raw().decode()))

    def authed(self):
        return self.headers.get("Authorization") in ("Bearer tok", "Bearer tok2")

    def second(self):   # the second test account (code GOODCODE2)
        return self.headers.get("Authorization") == "Bearer tok2"

    def do_POST(self):
        if self.path == "/api/v2/media":
            body = self.raw()
            if not self.authed():
                return self.send(401, {"error": "The access token is invalid"})
            MEDIA_N[0] += 1
            mid = str(MEDIA_N[0])
            video = b"video/" in body or b".mp4" in body
            desc = ""
            if b'name="description"' in body:
                desc = body.split(b'name="description"', 1)[1].split(b"\r\n\r\n", 1)[1].split(b"\r\n--", 1)[0].decode()
            sys.stderr.write(f"MOCK UPLOAD id={mid} bytes={len(body)} video={video} description={desc!r}\n")
            PENDING[mid] = 2 if video else 0
            return self.send(202 if video else 200,
                             {"id": mid, "type": "video" if video else "image",
                              "url": None if video else f"{BASE}/media/photo0.png", "description": desc})
        m = re.match(r"/api/v1/statuses/(\d+)/(favourite|unfavourite|reblog|unreblog)$", self.path)
        if m:
            self.raw()
            sid, act = int(m.group(1)), m.group(2)
            {"favourite": FAV.add, "unfavourite": FAV.discard,
             "reblog": REB.add, "unreblog": REB.discard}[act](sid)
            sys.stderr.write(f"MOCK ACTION {act} {sid}\n")
            st = status(sid)
            if act == "reblog":   # Mastodon answers with the boost wrapping the post
                return self.send(200, {"id": "9" + str(sid), "reblog": st, "account": account(1),
                                       "content": "", "media_attachments": []})
            return self.send(200, st)
        if self.path == "/api/v1/statuses":
            pairs = urllib.parse.parse_qsl(self.raw().decode())
            sys.stderr.write("MOCK POSTED " + json.dumps(pairs, ensure_ascii=False) + "\n")
            if not self.authed():
                return self.send(401, {"error": "The access token is invalid"})
            top = TIMELINE[0] + 1
            TIMELINE.insert(0, top)
            return self.send(200, status(top))
        f = self.form()
        if self.path == "/api/v1/apps":
            assert f.get("redirect_uris") == "urn:ietf:wg:oauth:2.0:oob", f
            return self.send(200, {"client_id": "cid", "client_secret": "csecret"})
        if self.path == "/oauth/token":
            if f.get("code") == "GOODCODE2" and f.get("client_secret") == "csecret":
                return self.send(200, {"access_token": "tok2", "token_type": "Bearer"})
            if f.get("code") == "GOODCODE" and f.get("client_secret") == "csecret":
                return self.send(200, {"access_token": "tok", "token_type": "Bearer"})
            return self.send(400, {"error": "invalid_grant",
                                   "error_description": "The provided authorization grant is invalid"})
        if self.path.startswith("/api/v1/statuses/") and self.path.endswith("/translate"):
            if not self.authed():
                return self.send(401, {"error": "The access token is invalid"})
            sid = self.path.split("/")[4]
            return self.send(200, {"content": f"<p>Texto traducido del post {sid}, con "
                                              f"<a href=\"{BASE}/tags/astro\">#astro</a>.</p>",
                                   "detected_source_language": "en", "provider": "LibreTranslate"})
        if self.path == "/oauth/revoke":
            return self.send(200, {})
        self.send(404, {"error": "Not found"})

    def do_GET(self):
        u = urllib.parse.urlparse(self.path)
        q = dict(urllib.parse.parse_qsl(u.query))
        if u.path.startswith("/media/"):
            p = os.path.join(MEDIA, os.path.basename(u.path))
            if os.path.exists(p):
                return self.send(200, None, "image/png", open(p, "rb").read())
            return self.send(404, {"error": "no"})
        if u.path == "/_add":
            n = int(q.get("n", 5))
            top = TIMELINE[0]
            for k in range(n):
                TIMELINE.insert(0, top + 1 + k)
            return self.send(200, {"newest": TIMELINE[0]})
        if not self.authed():
            return self.send(401, {"error": "The access token is invalid"})
        if u.path == "/api/v2/instance":
            return self.send(200, {"configuration": {"statuses": {"max_characters": 500, "max_media_attachments": 4},
                                                     "polls": {"max_options": 4, "max_characters_per_option": 50}}})
        if u.path.startswith("/api/v1/media/"):
            mid = u.path.rsplit("/", 1)[1]
            if PENDING.get(mid, 0) > 0:
                PENDING[mid] -= 1
                return self.send(206, {"id": mid, "url": None})
            return self.send(200, {"id": mid, "url": f"{BASE}/media/photo0.png"})
        if u.path == "/api/v2/search":
            return self.send(200, search(q.get("q", "").lower(), q.get("type")))
        if u.path == "/api/v1/accounts/verify_credentials":
            if self.second():
                return self.send(200, {"id": "2", "acct": "roland", "display_name": "Roland",
                                       "avatar_static": f"{BASE}/media/avatar3.png"})
            return self.send(200, {"id": "1", "acct": "santiago", "display_name": "Santiago",
                                   "avatar_static": f"{BASE}/media/avatar1.png"})
        if u.path == "/api/v1/timelines/home":
            limit = int(q.get("limit", 20))
            ids = TIMELINE
            if self.second():
                ids = list(range(5040, 5000, -1))
            if "max_id" in q:
                ids = [i for i in ids if i < int(q["max_id"])][:limit]
            elif "min_id" in q:
                ids = [i for i in ids if i > int(q["min_id"])][-limit:]
            else:
                ids = ids[:limit]
            return self.send(200, [status(i) for i in ids])
        if u.path == "/api/v1/timelines/public":
            base = 3000 if q.get("local") == "true" else 4000
            ids = list(range(base + 60, base, -1))
            lim = int(q.get("limit", 20))
            if "max_id" in q:
                ids = [i for i in ids if i < int(q["max_id"])][:lim]
            elif "min_id" in q:
                ids = [i for i in ids if i > int(q["min_id"])][-lim:]
            else:
                ids = ids[:lim]
            return self.send(200, [status(i) for i in ids])
        if u.path == "/api/v1/trends/statuses":
            off, lim = int(q.get("offset", 0)), int(q.get("limit", 20))
            ids = list(range(2050, 2000, -1))[off:off + lim]
            return self.send(200, [status(i) for i in ids])
        if u.path == "/api/v1/notifications":
            types = ["mention", "favourite", "reblog", "follow", "poll", "update",
                     "follow_request", "status", "admin.sign_up", "quote"]
            ids = list(range(900, 800, -1))
            if "max_id" in q:
                ids = [i for i in ids if i < int(q["max_id"])]
            elif "min_id" in q:
                ids = [i for i in ids if i > int(q["min_id"])]
            out = []
            for i in ids[:int(q.get("limit", 20))]:
                t = types[i % len(types)]
                n = {"id": str(i), "type": t, "account": account(i),
                     "created_at": (NOW - timedelta(minutes=(900 - i) * 13)).strftime("%Y-%m-%dT%H:%M:%S.000Z"),
                     "status": None}
                n["account"]["url"] = f"{BASE}/@{n['account']['acct']}"
                if t not in ("follow", "follow_request", "admin.sign_up"):
                    n["status"] = status(i + 6000 if i % 9 != 3 else i + 6001)
                    if t == "mention" and i % 20 == 0:   # a private message
                        n["status"]["visibility"] = "direct"
                out.append(n)
            return self.send(200, out)
        self.send(404, {"error": "Not found"})


if __name__ == "__main__":
    ThreadingHTTPServer(("127.0.0.1", PORT), H).serve_forever()
