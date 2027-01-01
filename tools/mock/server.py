#!/usr/bin/env python3
"""Test server that plays Mastodon, Pixelfed, Bluesky and Lemmy at once.

Used by the automatic tests (scripts/test-touch.sh, .github/workflows): real
logins, posting, uploads, expired sessions - without touching real accounts.
State is kept in memory. The path prefix selects nothing: the APIs of the
three systems do not overlap.

  server.py [PORT]      control: POST /_mock {"expire": true, ...}, GET /_mock
"""
import json, os, re, sys, threading, time, urllib.parse
from datetime import datetime, timedelta, timezone
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

LOCK = threading.RLock()
S = {
    "log": [], "searches": [], "tags": [], "statuses": {}, "order": [], "media": {}, "idem": {}, "next": 5000, "following": {"2"}, "bookmarks": set(),
    "apps": 0, "codes": {}, "tokens": {"testtoken"}, "bsky_access": None, "bsky_refresh": None, "bsky_n": 0, "bsky_posts": {}, "bsky_order": [],
    "bsky_likes": {}, "bsky_follow": {}, "bsky_bm": set(), "jwt": None, "jwt_n": 0, "lemmy_posts": {}, "lemmy_comments": {}, "lemmy_sub": {"7"},
    "logins": {"bsky": 0, "lemmy": 0, "refresh": 0}, "fail": {}, "slow": 0,
}


def below(l, max_id):
    """Posts older than max_id: an id of the list, or a date made into an id."""
    ids = [s["id"] for s in l]
    if max_id in ids:
        return l[ids.index(max_id) + 1:]
    S["searches"].append("jump to a date")
    t = datetime.fromtimestamp((int(max_id) >> 16) / 1000, timezone.utc).strftime("%Y-%m-%dT%H:%M:%S")
    return [s for s in l if s["created_at"] < t]


def iso(minutes_ago=0.0):
    return (datetime.now(timezone.utc) - timedelta(minutes=minutes_ago)).strftime("%Y-%m-%dT%H:%M:%S.000Z")


def nid():
    S["next"] += 1
    return S["next"]


ME = {"id": "1", "username": "testerin", "acct": "testerin", "display_name": "Testerin :blob:", "url": "http://mock/@testerin", "avatar": "", "avatar_static": "",
      "header_static": "", "note": "<p>Ich teste.</p>", "followers_count": 3, "following_count": 2, "statuses_count": 1,
      "emojis": [{"shortcode": "blob", "url": "", "static_url": ""}]}
BEN = {**ME, "id": "2", "username": "ben", "acct": "ben@anderswo.example", "display_name": "Ben Mock", "url": "http://anderswo.example/@ben", "emojis": [], "note": "<p>Ben</p>"}


def status(acc, text, ago=0.0, **kw):
    i = str(nid())
    st = {"id": i, "created_at": iso(ago), "content": "<p>" + text + "</p>", "account": acc, "visibility": "public", "spoiler_text": "", "sensitive": False,
          "uri": "http://mock/s/" + i, "url": "http://mock/s/" + i, "replies_count": 0, "reblogs_count": 1, "favourites_count": 2, "favourited": False,
          "reblogged": False, "bookmarked": False, "media_attachments": [], "mentions": [], "tags": [], "emojis": [], "reblog": None, "in_reply_to_id": None,
          "in_reply_to_account_id": None, "poll": None, "card": None}
    st.update(kw)
    S["statuses"][i] = st
    S["order"].append(i)
    return st


def bpost(did, handle, name, text, ago=0.0, reply=None, embed=None, rkey=None, facets=None):
    rkey = rkey or "k%d" % nid()
    uri = "at://%s/app.bsky.feed.post/%s" % (did, rkey)
    S["bsky_posts"][uri] = {"uri": uri, "cid": "cid" + rkey, "author": {"did": did, "handle": handle, "displayName": name}, "record":
                            {"$type": "app.bsky.feed.post", "text": text, "createdAt": iso(ago), **({"reply": reply} if reply else {}), **({"facets": facets} if facets else {})},
                            "replyCount": 0, "repostCount": 0, "likeCount": 1, "indexedAt": iso(ago), "viewer": {}, **({"embed": embed} if embed else {})}
    S["bsky_order"].append(uri)
    return S["bsky_posts"][uri]


TAGGED = []  # posts that only the search for #retrotag finds


# "tagesschau": the real account, unofficial copies and empty ones
TS = {**ME, "id": "50", "username": "tagesschau", "acct": "tagesschau@ard.example", "display_name": "tagesschau", "url": "http://ard.example/@tagesschau", "emojis": [],
      "note": "<p>Offizieller Account.</p>", "followers_count": 47000, "statuses_count": 61000, "last_status_at": iso(5)[:10],
      "fields": [{"name": "Web", "value": "<a href=\"https://www.tagesschau.de\">tagesschau.de</a>", "verified_at": iso(9999)}]}
TS_EMPTY = {**TS, "id": "51", "url": "http://leer.example/@tagesschau", "acct": "tagesschau@leer.example", "display_name": "Tagesschau", "note": "", "followers_count": 2, "statuses_count": 0, "fields": [], "last_status_at": None}
BSKY_TS = [{"did": "did:plc:tsleer", "handle": "tagesschau24.bsky.social", "displayName": "Tagesschau"}, {"did": "did:plc:tsbot", "handle": "tagesschau.bsky.social", "displayName": "Tagesschau Bot"}]
BSKY_FULL = {"did:plc:tsleer": {"followersCount": 4, "postsCount": 0}, "did:plc:tsbot": {"followersCount": 30000, "postsCount": 9000, "description": "Inoffizieller Bot"}, "did:plc:tom": {"followersCount": 1, "postsCount": 1}}
TS_POSTS = []


def ts_posts():
    if not TS_POSTS:
        for k in range(1500):
            st = status(TS, "Meldung %d%s" % (k, " zum KLIMA in \u00d6sterreich" if k in (10, 1200) else ""), 3 + 120 * k)
            S["order"].remove(st["id"])
            del S["statuses"][st["id"]]
            TS_POSTS.append(st)
    return TS_POSTS


SORTED = []  # a long hashtag timeline (#sortier), newest first


def sorted_posts():
    if not SORTED:
        for k in range(300):
            st = status(BEN, "Sortier %d #sortier" % k, 5 + 60 * k, favourites_count=k % 3, reblogs_count=0)
            SORTED.append(st)
        for text, ago, fav, rep in (("Sortier-Wochenhit #sortier", 3 * 1440, 500, 1), ("Sortier-Streit #sortier", 2 * 1440, 3, 90), ("Sortier-Monatshit #sortier", 11 * 1440, 5000, 2)):
            SORTED.append(status(BEN, text, ago, favourites_count=fav, replies_count=rep))
        for st in SORTED:  # only the search finds them
            S["order"].remove(st["id"])
            del S["statuses"][st["id"]]
        SORTED.sort(key=lambda s: s["created_at"], reverse=True)
    return SORTED


def lpost(name, body="", url=None, mine=False, com=None, ago=0.0):
    i = nid()
    v = {"post": {"id": i, "name": name, "body": body, "ap_id": "http://mock/post/%d" % i, "published": iso(ago), "nsfw": False, "deleted": False, "removed": False},
         "creator": {"id": 1 if mine else 2, "name": "lemmytest" if mine else "maria", "actor_id": "http://MOCK/u/" + ("lemmytest" if mine else "maria"), "local": True},
         "community": com or COM, "counts": {"score": 5, "comments": 0}, "my_vote": 0, "saved": False, "subscribed": "Subscribed"}
    if url:
        v["post"]["url"] = url
    S["lemmy_posts"][i] = v
    return v


COM = {"id": 7, "name": "testcom", "title": "Test-Community", "actor_id": "http://MOCK/c/testcom", "description": "Zum Testen\n\n" + "\n\n".join("Regel %d: bitte nett sein." % k for k in range(1, 30)), "nsfw": False}


def seed():
    poll = {"id": "77", "expires_at": iso(-600), "expired": False, "multiple": False, "votes_count": 3, "voted": False, "own_votes": [], "emojis": [],
            "options": [{"title": "Kaffee, und zwar den ganzen Tag \u00fcber, bis sp\u00e4t in die Nacht hinein (50 Zch)", "votes_count": 2}, {"title": "Tee", "votes_count": 1}]}
    status(BEN, "Umfrage zum Testen", 30, poll=poll)
    status(BEN, "Hallo <span class=\"h-card\"><a href=\"http://mock/@testerin\" class=\"u-url mention\">@<span>testerin</span></a></span>, siehst du das?", 20,
           mentions=[{"id": "1", "acct": "testerin", "username": "testerin", "url": "http://mock/@testerin"}])
    status(BEN, "Nur f&uuml;r Follower", 10, visibility="private")
    for n in range(45):
        status(BEN, "&Auml;lterer Beitrag %d" % n, 100 + n)
    bpost("did:plc:tom", "tom.mock", "Tom Mock", "Bluesky-Testbeitrag", 15)
    lpost("Lemmy-Testbeitrag", "Etwas **Text**", ago=12)
    S["media"]["avif"] = {"raw": open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "fixtures", "avif", "bild.avif"), "rb").read(), "alt": ""}
    lpost("Bild im AVIF-Format", url="http://MOCK/files/avif.avif", ago=11)
    # for the feed orders: old but popular, popular yesterday, much discussed
    v = lpost("Lemmy-Hit von heute", ago=300)
    v["counts"].update(score=900, comments=3)
    v = lpost("Lemmy-Hit von vorgestern", ago=3000)
    v["counts"].update(score=5000, comments=10)
    v = lpost("Lemmy-Streit", ago=200)
    v["counts"].update(score=1, comments=800)
    for k, (text, ago) in enumerate((("Fremder Fund #retrotag", 3), ("Alter Fund #retrotag", 60 * 24 * 3))):
        TAGGED.append(bpost("did:plc:fremd", "fremd.mock", "Fremde Person", text, ago, rkey="tag%d" % k))
        S["bsky_order"].pop()
    x = bpost("did:plc:tom", "tom.mock", "Tom Mock", "Bluesky-Hit von heute", 280)
    x["likeCount"] = 90000
    status(BEN, "Mastodon-Hit von heute", 260, favourites_count=40, reblogs_count=20)
    t = S["order"]
    t.sort(key=lambda i: S["statuses"][i]["created_at"])


class H(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *a):
        pass

    def out(self, code, obj=None, raw=None, ctype="application/json", headers=()):
        body = raw if raw is not None else json.dumps(obj if obj is not None else {}).encode()
        body = body.replace(b"http://MOCK", ("http://" + self.headers.get("Host", "mock")).encode()) if raw is None else body
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        for k, v in headers:
            self.send_header(k, v)
        self.end_headers()
        self.wfile.write(body)

    def handle_any(self):
        n = int(self.headers.get("Content-Length") or 0)
        data = self.rfile.read(n) if n else b""
        u = urllib.parse.urlparse(self.path)
        q = urllib.parse.parse_qs(u.query)
        self.q = {k: v[0] for k, v in q.items()}
        self.qs = q
        ctype = self.headers.get("Content-Type", "")
        js = {}
        if "json" in ctype and data:
            js = json.loads(data)
        if "urlencoded" in ctype:
            js = {k: v[0] for k, v in urllib.parse.parse_qs(data.decode()).items()}
        tok = (self.headers.get("Authorization") or "").replace("Bearer ", "")
        if S["slow"] and not u.path.startswith("/_mock"):
            time.sleep(S["slow"])
        with LOCK:
            if not u.path.startswith("/_mock"):
                S["log"].append("%s %s" % (self.command, u.path))
            f = S["fail"].get(u.path)
            if f and self.command == f.get("method", self.command) and f["times"] > 0:
                f["times"] -= 1
                if f.get("after"):  # do the work, but lose the answer
                    self.route(u.path, js, data, tok, ctype, drop=True)
                    self.close_connection = True
                    return
                return self.out(f["code"], {"error": f.get("error", "mock")})
            self.route(u.path, js, data, tok, ctype)

    do_GET = do_POST = do_PUT = do_DELETE = handle_any

    def route(self, p, js, data, tok, ctype, drop=False):
        if drop:
            self.out = lambda *a, **k: None
        m = self.command
        if p == "/_mock":
            if m == "POST":
                if js.get("expire_bsky"):
                    S["bsky_access"] = "weg"
                if js.get("expire_bsky_all"):
                    S["bsky_access"] = S["bsky_refresh"] = "weg"
                if js.get("expire_lemmy"):
                    S["jwt"] = "weg"
                if js.get("revoke_mastodon"):
                    S["tokens"].clear()
                if "slow" in js:
                    S["slow"] = js["slow"]
                if "fail" in js:
                    S["fail"].update(js["fail"])
                if "medialist" in js:
                    S["medialist"] = js["medialist"]
                if js.get("clear_log"):
                    S["log"], S["searches"] = [], []
                if "history" in js:  # a long home timeline, one post every half hour
                    for k in range(js["history"]):
                        status(BEN, "Archiv %d" % k, 1600 + 30 * k, favourites_count=k % 3, reblogs_count=0)
                    status(BEN, "Wochen-Hit", 4 * 1440 + 7, favourites_count=500, reblogs_count=300)
                    status(BEN, "Monats-Hit", 12 * 1440 + 7, favourites_count=5000, reblogs_count=3000)
                    S["order"] = sorted((i for i in S["order"] if i in S["statuses"]), key=lambda i: S["statuses"][i]["created_at"])
                if "new" in js:
                    status(BEN, js["new"])
            mine = [s for s in S["statuses"].values() if s["account"]["id"] == "1"]
            return self.out(200, {"log": S["log"], "searches": S["searches"], "tags": S["tags"], "logins": S["logins"], "mine": mine, "media": {k: {x: y for x, y in v.items() if x != "raw"} for k, v in S["media"].items()},
                                  "bsky": [S["bsky_posts"][x] for x in S["bsky_order"] if x.startswith("at://did:plc:ich/")], "bsky_likes": S["bsky_likes"],
                                  "following": sorted(S["following"]), "bookmarks": sorted(S["bookmarks"]), "bsky_bm": sorted(S["bsky_bm"]),
                                  "lemmy": [v for v in S["lemmy_posts"].values() if v["creator"]["id"] == 1],
                                  "comments": list(S["lemmy_comments"].values()), "sub": sorted(S["lemmy_sub"]), "bsky_follow": S["bsky_follow"]})
        if p.startswith("/files/"):
            x = S["media"].get(p[7:].split(".")[0])
            return self.out(200, raw=x["raw"], ctype="image/jpeg") if x else self.out(404)
        if p.startswith("/oauth/authorize"):
            if self.q.get("client_id") != "client%d" % S["apps"]:
                return self.out(400, {"error": "invalid_client"})
            code = "code%d" % nid()
            S["codes"][code] = self.q["redirect_uri"]
            link = "%s?code=%s&state=%s" % (self.q["redirect_uri"], code, urllib.parse.quote(self.q.get("state", "")))
            html = "<html><meta name=viewport content='width=device-width'><body style='font-size:30px'><p>Mock-Server</p><a id=ok href='%s'>AUTORISIEREN</a></body></html>" % link
            return self.out(200, raw=html.encode(), ctype="text/html; charset=utf-8")
        if p == "/oauth/token":
            if js.get("code") not in S["codes"] or js.get("client_secret") != "geheim":
                return self.out(400, {"error": "invalid_grant", "error_description": "Der Code ist ungültig"})
            del S["codes"][js["code"]]
            t = "tok%d" % nid()
            S["tokens"].add(t)
            return self.out(200, {"access_token": t, "token_type": "Bearer", "scope": "read"})
        if p.startswith("/xrpc/"):
            return self.bsky(p[6:], js, data, tok, ctype)
        if p.startswith("/api/v3/") or p.startswith("/pictrs"):
            return self.lemmy(p, js, data, tok, ctype)
        return self.mastodon(p, js, data, tok, ctype)

    # ------------------------------------------------------------ Mastodon
    def multipart(self, data, ctype):
        b = re.search("boundary=(.*)", ctype).group(1).encode()
        res = {}
        for part in data.split(b"--" + b)[1:-1]:
            head, body = part.strip(b"\r\n").split(b"\r\n\r\n", 1) if b"\r\n\r\n" in part else (part, b"")
            name = re.search(rb'name="([^"]*)"', head).group(1).decode()
            res[name] = body
        return res

    def mastodon(self, p, js, data, tok, ctype):
        m = self.command
        if p == "/api/v1/apps":
            S["apps"] += 1
            assert js["redirect_uris"].startswith("pocketfedi://"), js
            return self.out(200, {"client_id": "client%d" % S["apps"], "client_secret": "geheim"})
        if p == "/fediverse/overview.html":  # the list of media accounts
            S["searches"].append("media page")
            if S.get("medialist") == "broken":
                return self.out(200, raw=b"<html><body>Umgebaut</body></html>", ctype="text/html")
            return self.out(200, raw=b"""<html><head><script src="https://cdn.datatables.net/2.3.1/js/dataTables.js"></script></head><body><table><thead><tr><th>Handle</th><th>Language</th></tr></thead></table>
<script>new DataTable('#t', {language: {url: '//cdn.datatables.net/plug-ins/2.3.1/i18n/en-GB.json'},
  // ajax: 'alt.json',
  ajax: 'daten/medien.json', columns: [{data: 'Handle'}]});</script></body></html>""", ctype="text/html")
        if p == "/fediverse/daten/medien.json":
            S["searches"].append("media data")
            rows = [{"Name": "Ben Zeitung", "Handle": "ben@anderswo.example", "For Import": "@ben@anderswo.example", "Country": "DE", "Language": "GER", "Followers": 95964, "Last Status": iso(60), "Software": "Mastodon", "Bio": "nicht @der@richtige.example"},
                    {"Name": "Eingeschlafenes Blatt", "For Import": "@alt@blatt.example", "Language": "GER", "Followers": 999999, "Last Status": "2024-03-01T10:00:00.000Z", "Software": "Flipboard"},
                    {"Name": "The Mock Times", "For Import": "@times@mock.example", "Language": "ENG", "Followers": "1.234.567", "Last Status": iso(5), "Software": "Ghost"}]
            rows += [{"Name": "Tagblatt %d" % k, "For Import": "@blatt%d@presse.example" % k, "Language": "GER" if k % 3 else "FRE", "Followers": 5000 - k, "Last Status": iso(60 * k % 900), "Software": "Mastodon"} for k in range(1300)]
            return self.out(200, {"data": rows})
        if tok not in S["tokens"]:
            return self.out(401, {"error": "The access token is invalid"})
        if p == "/api/v1/accounts/verify_credentials":
            return self.out(200, ME)
        if p.startswith("/api/v1/timelines/tag/"):
            t = urllib.parse.unquote(p.rsplit("/", 1)[1]).lower()
            S["searches"].append("mastodon tag %s" % t)
            if t == "japan":  # hashtags as Mastodon, Misskey and Pixelfed write them
                a = "https://mock.example/tags/" + urllib.parse.quote("猫のいる生活")
                return self.out(200, [dict(next(iter(S["statuses"].values())), id="777000", content='<p>Schriftprobe <a href="%s" class="mention hashtag" rel="tag">#<span>猫のいる生活</span></a> und '
                    '<a href="https://misskey.example/tags/%s" rel="nofollow noopener">#写真</a> und <a href="https://mock.example/tags/%s" class="mention hashtag">#<span>Köln</span></a></p>' % (a, urllib.parse.quote("写真"), urllib.parse.quote("Köln")))])
            if t == "sortier":
                l = sorted_posts()
                if "max_id" in self.q:
                    l = below(l, self.q["max_id"])
                return self.out(200, l[:int(self.q.get("limit", 20))])
            return self.out(200, [s for s in S["statuses"].values() if "hallo" in s["content"].lower()] if "max_id" not in self.q else [])
        if p.startswith("/api/v1/timelines/"):
            ids = [i for i in S["order"] if i in S["statuses"]]
            ids.sort(key=lambda i: S["statuses"][i]["created_at"], reverse=True)
            if "max_id" in self.q:
                ids = [x["id"] for x in below([S["statuses"][i] for i in ids], self.q["max_id"])]
            return self.out(200, [S["statuses"][i] for i in ids[:int(self.q.get("limit", 20))]])
        if p in ("/api/v2/media", "/api/v1/media") and m == "POST":
            f = self.multipart(data, ctype)
            i = str(nid())
            S["media"][i] = {"raw": f["file"], "size": len(f["file"]), "jpeg": f["file"][:2] == b"\xff\xd8", "exif": b"Exif" in f["file"][:4000], "alt": f.get("description", b"").decode()}
            return self.out(202 if p == "/api/v2/media" else 200, {"id": i, "type": "image", "url": None})
        x = re.match(r"/api/v1/media/(\d+)$", p)
        if x:
            return self.out(200, {"id": x.group(1), "type": "image"})
        if p == "/api/v1/statuses" and m == "POST":
            k = self.headers.get("Idempotency-Key")
            if k and k in S["idem"]:
                return self.out(200, S["statuses"][S["idem"][k]])
            media = [{"id": i, "type": "image", "url": "http://MOCK/files/" + i, "preview_url": "http://MOCK/files/" + i, "description": S["media"][i]["alt"], "meta": {}}
                     for i in js.get("media_ids", [])]
            st = status(ME, js.get("status", "").replace("&", "&amp;").replace("<", "&lt;").replace("\n", "<br>"), 0, visibility=js["visibility"],
                        spoiler_text=js.get("spoiler_text", ""), sensitive=js.get("sensitive", False), in_reply_to_id=js.get("in_reply_to_id"),
                        in_reply_to_account_id="2" if js.get("in_reply_to_id") else None, media_attachments=media, favourites_count=0, reblogs_count=0)
            if k:
                S["idem"][k] = st["id"]
            return self.out(200, st)
        x = re.match(r"/api/v1/statuses/(\d+)(?:/(\w+))?$", p)
        if x:
            st = S["statuses"].get(x.group(1))
            if not st:
                return self.out(404, {"error": "Record not found"})
            a = x.group(2)
            if m == "DELETE":
                del S["statuses"][x.group(1)]
                return self.out(200, st)
            if a == "context":
                return self.out(200, {"ancestors": [], "descendants": [s for s in S["statuses"].values() if s["in_reply_to_id"] == st["id"]]})
            if a in ("favourite", "unfavourite"):
                on = a == "favourite"
                st["favourites_count"] += (1 if on else -1) if st["favourited"] != on else 0
                st["favourited"] = on
            if a in ("reblog", "unreblog"):
                st["reblogged"] = a == "reblog"
            if a in ("bookmark", "unbookmark"):
                st["bookmarked"] = a == "bookmark"
                (S["bookmarks"].add if st["bookmarked"] else S["bookmarks"].discard)(st["id"])
            return self.out(200, st)
        if p == "/api/v1/bookmarks":
            return self.out(200, [S["statuses"][i] for i in S["bookmarks"] if i in S["statuses"]])
        if p == "/api/v1/polls/77/votes":
            for st in S["statuses"].values():
                if st["poll"]:
                    po = st["poll"]
                    po["voted"] = True
                    po["own_votes"] = js["choices"]
                    for c in js["choices"]:
                        po["options"][c]["votes_count"] += 1
                        po["votes_count"] += 1
                    return self.out(200, po)
        if p == "/api/v1/notifications":
            some = [s for s in S["statuses"].values() if "siehst du das" in s["content"]]
            return self.out(200, [{"id": "n1", "type": "mention", "created_at": iso(20), "account": BEN, "status": some[0]}, {"id": "n2", "type": "follow", "created_at": iso(50), "account": BEN}])
        if p == "/api/v1/accounts/relationships":
            i = self.qs["id[]"][0]
            return self.out(200, [{"id": i, "following": i in S["following"], "requested": False, "followed_by": True}])
        x = re.match(r"/api/v1/accounts/(\d+)(?:/(\w+))?$", p)
        if x:
            acc, a = {"1": ME, "2": BEN, "50": TS, "51": TS_EMPTY}.get(x.group(1)), x.group(2)
            if a == "statuses" and x.group(1) == "50":
                l = ts_posts()
                if "max_id" in self.q:
                    l = below(l, self.q["max_id"])
                S["searches"].append("mastodon posts of tagesschau")
                return self.out(200, l[:int(self.q.get("limit", 20))])
            if a == "statuses":
                l = [s for s in S["statuses"].values() if s["account"]["id"] == acc["id"]]
                l.sort(key=lambda s: s["created_at"], reverse=True)
                return self.out(200, l[:20] if "max_id" not in self.q else [])
            if a in ("follow", "unfollow"):
                (S["following"].add if a == "follow" else S["following"].discard)(acc["id"])
                return self.out(200, {"id": acc["id"], "following": a == "follow", "requested": False})
            if a in ("followers", "following"):
                return self.out(200, [BEN])
            return self.out(200, acc)
        if p == "/api/v2/search":
            t, k = self.q.get("q", "").lower(), self.q.get("type", "")
            S["searches"].append("mastodon %s %s" % (k, t))
            if k == "statuses" and t == "sortier":
                l = sorted_posts()
                if "min_id" in self.q:
                    t0 = datetime.fromtimestamp((int(self.q["min_id"]) >> 16) / 1000, timezone.utc).strftime("%Y-%m-%dT%H:%M:%S")
                    l = [s for s in l if s["created_at"] >= t0]
                if "max_id" in self.q:
                    l = below(l, self.q["max_id"])
                o = int(self.q.get("offset", 0))
                return self.out(200, {"accounts": [], "hashtags": [], "statuses": l[o:o + int(self.q.get("limit", 20))]})
            if int(self.q.get("offset", 0)) > 0:
                return self.out(200, {"accounts": [], "hashtags": [], "statuses": []})
            r = {"accounts": [TS_EMPTY, TS] if t.strip("@") == "tagesschau" else [a for a in (ME, BEN) if t.strip("@") in a["acct"]],
                 "hashtags": [] if t.startswith("gibtesnicht") else [{"name": t, "history": []}, {"name": "super" + t, "history": [{"day": "1", "uses": "7"}], "following": "super" + t in S["tags"]}],
                 "statuses": [s for s in S["statuses"].values() if t in s["content"].lower()][:5]}
            return self.out(200, {x: v if k in ("", x) else [] for x, v in r.items()})
        if p == "/api/v1/followed_tags":
            return self.out(200, [{"name": x, "history": [], "following": True} for x in S["tags"]])
        if p.startswith("/api/v1/tags/"):
            x = urllib.parse.unquote(p.split("/")[4]).lower()
            if m == "POST":
                S["tags"] = [y for y in S["tags"] if y != x] + ([x] if p.endswith("/follow") else [])
            return self.out(200, {"name": x, "history": [{"day": "1", "uses": "3"}], "following": x in S["tags"]})
        if p == "/api/v1/trends/tags":
            S["searches"].append("mastodon trends")
            if int(self.q.get("offset", 0)) > 0:
                return self.out(200, [])
            return self.out(200, [{"name": "trendtag", "history": [{"day": "1", "uses": "42"}]}, {"name": "zweitertag", "history": [{"day": "1", "uses": "9"}]}])
        self.out(404, {"error": "mock: " + p})

    # ------------------------------------------------------------- Bluesky
    def bsky(self, p, js, data, tok, ctype):
        def session():
            S["bsky_n"] += 1
            S["bsky_access"], S["bsky_refresh"] = "acc%d" % S["bsky_n"], "ref%d" % S["bsky_n"]
            return {"accessJwt": S["bsky_access"], "refreshJwt": S["bsky_refresh"], "did": "did:plc:ich", "handle": "ich.mock"}
        if p == "com.atproto.server.createSession":
            if js["identifier"] != "ich.mock" or js["password"] != "app-pass":
                return self.out(401, {"error": "AuthenticationRequired", "message": "Invalid identifier or password"})
            S["logins"]["bsky"] += 1
            return self.out(200, session())
        if p == "com.atproto.server.refreshSession":
            if tok != S["bsky_refresh"]:
                return self.out(400, {"error": "ExpiredToken", "message": "Token has expired"})
            S["logins"]["refresh"] += 1
            return self.out(200, session())
        if tok != S["bsky_access"]:
            return self.out(400, {"error": "ExpiredToken", "message": "Token has expired"})
        P = S["bsky_posts"]
        if p == "app.bsky.feed.getFeed":
            S["searches"].append("bluesky popular feed")
            x = json.loads(json.dumps(next(iter(P.values()))))
            x["record"]["facets"] = [{"index": {"byteStart": 0, "byteEnd": 2}, "features": [{"$type": "app.bsky.richtext.facet#tag", "tag": t}]} for t in ("wuerfelblau", "wuerfelhimmel")]
            return self.out(200, {"feed": [{"post": x}]})
        if p == "app.bsky.feed.getTimeline":
            return self.out(200, {"feed": [{"post": P[x]} for x in reversed(S["bsky_order"]) if x in P]})
        if p == "app.bsky.feed.getPosts":
            return self.out(200, {"posts": [P[x] for x in self.qs.get("uris", []) if x in P]})
        if p == "app.bsky.feed.getPostThread":
            u = self.q["uri"]
            return self.out(200, {"thread": {"post": P[u], "replies": [{"post": x} for x in P.values() if x["record"].get("reply", {}).get("parent", {}).get("uri") == u]}})
        if p == "app.bsky.actor.getProfile":
            me = self.q["actor"] in ("did:plc:ich", "ich.mock")
            return self.out(200, {"did": "did:plc:ich" if me else "did:plc:tom", "handle": "ich.mock" if me else "tom.mock", "displayName": "Ich Mock" if me else "Tom Mock",
                                  "followersCount": 1, "followsCount": 1, "postsCount": 1, "viewer": {} if me else {"following": next(iter(S["bsky_follow"]), None), "followedBy": "x"}})
        if p == "app.bsky.feed.getAuthorFeed":
            return self.out(200, {"feed": [{"post": x} for x in P.values() if self.q["actor"] in (x["author"]["did"], x["author"]["handle"])]})
        if p == "app.bsky.notification.listNotifications":
            return self.out(200, {"notifications": [{"uri": "x", "cid": "nb1", "author": {"did": "did:plc:tom", "handle": "tom.mock", "displayName": "Tom Mock"}, "reason": "follow", "indexedAt": iso(5)}]})
        if p == "com.atproto.identity.resolveHandle":
            return self.out(200, {"did": "did:plc:tom"}) if self.q["handle"] == "tom.mock" else self.out(400, {"error": "InvalidRequest"})
        if p == "com.atproto.repo.uploadBlob":
            i = str(nid())
            assert len(data) <= 1000000 and ctype == "image/jpeg", (len(data), ctype)
            S["media"][i] = {"raw": data, "size": len(data), "jpeg": data[:2] == b"\xff\xd8", "exif": b"Exif" in data[:4000], "alt": ""}
            return self.out(200, {"blob": {"$type": "blob", "ref": {"$link": i}, "mimeType": ctype, "size": len(data)}})
        if p == "com.atproto.repo.createRecord":
            r = js["record"]
            if js["collection"] == "app.bsky.feed.post":
                assert len(r["text"]) <= 300
                uri = "at://did:plc:ich/app.bsky.feed.post/" + js.get("rkey", "x")
                if uri in P:
                    return self.out(400, {"error": "InvalidRequest", "message": "Record already exists"})
                emb = None
                if "embed" in r:
                    emb = {"$type": "app.bsky.embed.images#view", "images": [{"thumb": "http://MOCK/files/" + i["image"]["ref"]["$link"], "fullsize": "http://MOCK/files/" + i["image"]["ref"]["$link"],
                                                                                "alt": i["alt"], "aspectRatio": i.get("aspectRatio", {})} for i in r["embed"]["images"]]}
                x = bpost("did:plc:ich", "ich.mock", "Ich Mock", r["text"], 0, r.get("reply"), emb, js.get("rkey"), r.get("facets"))
                return self.out(200, {"uri": x["uri"], "cid": x["cid"]})
            if js["collection"] == "app.bsky.graph.follow":
                u = "at://did:plc:ich/app.bsky.graph.follow/f%d" % nid()
                S["bsky_follow"][u] = r["subject"]
                return self.out(200, {"uri": u, "cid": "c"})
            u = "at://did:plc:ich/%s/l%d" % (js["collection"], nid())
            S["bsky_likes"][u] = r["subject"]["uri"]
            P[r["subject"]["uri"]]["viewer"]["like" if js["collection"].endswith("like") else "repost"] = u
            return self.out(200, {"uri": u, "cid": "c"})
        if p == "com.atproto.repo.getRecord":
            u = "at://%s/%s/%s" % (self.q["repo"], self.q["collection"], self.q["rkey"])
            return self.out(200, {"uri": u, "cid": P[u]["cid"], "value": P[u]["record"]}) if u in P else self.out(400, {"error": "RecordNotFound"})
        if p == "com.atproto.repo.deleteRecord":
            u = "at://did:plc:ich/%s/%s" % (js["collection"], js["rkey"])
            for d in (P, S["bsky_follow"], S["bsky_likes"]):
                d.pop(u, None)
            return self.out(200, {})
        if p.startswith("app.bsky.bookmark."):
            if p.endswith("getBookmarks"):
                return self.out(200, {"bookmarks": [{"item": P[u]} for u in S["bsky_bm"] if u in P]})
            (S["bsky_bm"].add if "create" in p else S["bsky_bm"].discard)(js["uri"])
            P[js["uri"]]["viewer"]["bookmarked"] = "create" in p
            return self.out(200, raw=b"")
        if p in ("app.bsky.graph.getFollows", "app.bsky.graph.getFollowers"):
            k = "follows" if p.endswith("Follows") else "followers"
            return self.out(200, {k: [{"did": "did:plc:tom", "handle": "tom.mock", "displayName": "Tom Mock"}]})
        if p == "app.bsky.actor.searchActors":
            S["searches"].append("bluesky accounts %s" % self.q["q"])
            if self.q["q"].lower() == "tagesschau":
                return self.out(200, {"actors": BSKY_TS})
            return self.out(200, {"actors": [{"did": "did:plc:tom", "handle": "tom.mock", "displayName": "Tom Mock"}]})
        if p == "app.bsky.actor.getProfiles":
            tom = {"did": "did:plc:tom", "handle": "tom.mock", "displayName": "Tom Mock"}
            return self.out(200, {"profiles": [dict(a, **BSKY_FULL[a["did"]]) for a in BSKY_TS + [tom] if a["did"] in self.qs["actors"]]})
        if p == "app.bsky.feed.searchPosts" and "author" in self.q:
            S["searches"].append("bluesky inside %s %s" % (self.q["author"], self.q["q"]))
            return self.out(200, {"posts": [x for x in P.values() if x["author"]["did"] == self.q["author"] and self.q["q"].lower() in x["record"]["text"].lower()]})
        if p == "app.bsky.feed.searchPosts":
            if self.q["q"].lower() == "#retrotag":
                S["searches"].append("bluesky tag retrotag %s" % self.q["sort"])
                l = [x for x in TAGGED if self.q.get("since", "") <= x["record"]["createdAt"] < self.q.get("until", "9")]
                return self.out(200, {"posts": l})
            S["searches"].append("bluesky sort %s %s" % (self.q.get("sort"), "since" if "since" in self.q else ""))
            S["searches"].append("bluesky %s %s" % ("tag" if "tag" in self.q else "posts", self.q.get("tag", self.q.get("q"))))
            if "tag" in self.q or self.q["q"].startswith("#"):
                return self.out(200, {"posts": [x for x in P.values() if "bluesky-test" in x["record"]["text"].lower()]})
            return self.out(200, {"posts": [x for x in P.values() if self.q["q"].lower() in x["record"]["text"].lower()]})
        self.out(501, {"error": "MethodNotImplemented", "message": p})

    # --------------------------------------------------------------- Lemmy
    def lemmy(self, p, js, data, tok, ctype):
        me = bool(tok) and tok == S["jwt"]
        if p == "/api/v3/user/login":
            if js["username_or_email"] not in ("lemmytest", "lemmy@example.org") or js["password"] != "pass wort":
                return self.out(401, {"error": "incorrect_login"})
            if js.get("totp_2fa_token") == "":
                return self.out(400, {"error": "missing_totp_token"})
            S["logins"]["lemmy"] += 1
            S["jwt_n"] += 1
            S["jwt"] = "jwt%d" % S["jwt_n"]
            return self.out(200, {"jwt": S["jwt"], "registration_created": False, "verify_email_sent": False})
        if p == "/api/v3/site":
            r = {"site_view": {}, "version": "0.19.9"}
            if me:
                r["my_user"] = {"local_user_view": {"person": {"id": 1, "name": "lemmytest", "actor_id": "http://MOCK/u/lemmytest"}}}
            return self.out(200, r)
        LP, LC = S["lemmy_posts"], S["lemmy_comments"]
        com = {"community": COM, "subscribed": "Subscribed" if "7" in S["lemmy_sub"] else "NotSubscribed", "counts": {"subscribers": 12, "posts": len(LP)}}
        if p == "/api/v3/post/list":
            l = [v for v in LP.values() if not v["post"]["deleted"]]
            if self.q.get("type_") == "Subscribed" and not me:
                l = []
            if self.q.get("saved_only") == "true":
                l = [v for v in l if v["saved"]]
            if int(self.q.get("page", 1)) > 1:
                l = []
            s = self.q.get("sort", "")
            if s.startswith("Top"):
                S["searches"].append("lemmy top " + s)
                h = {"TopSixHour": 6, "TopDay": 24, "TopWeek": 168, "TopMonth": 720, "TopYear": 8760}.get(s, 10 ** 6)
                l = [v for v in l if v["post"]["published"] >= iso(h * 60)]
                return self.out(200, {"posts": sorted(l, key=lambda v: -v["counts"]["score"])})
            return self.out(200, {"posts": sorted(l, key=lambda v: -v["post"]["id"])})
        if p == "/api/v3/community":
            return self.out(200, {"community_view": com}) if self.q["name"].startswith(("testcom", "zufall")) else self.out(404, {"error": "couldnt_find_community"})
        if p == "/api/v3/community/list":
            S["searches"].append("lemmy list %s" % self.q.get("type_"))
            if "show_nsfw" in self.q:
                S["searches"].append("lemmy random")
                return self.out(200, {"communities": [dict(com, community=dict(COM, name="zufall%d" % k, title="Zufall %d" % k, nsfw=k == 3), counts={"subscribers": 9000, "posts": 50}) for k in range(1, 4)]})
            return self.out(200, {"communities": [com]})
        if p == "/api/v3/post" and self.command == "GET":
            return self.out(200, {"post_view": LP[int(self.q["id"])]})
        if p == "/api/v3/comment/list":
            return self.out(200, {"comments": [c for c in LC.values() if c["post"]["id"] == int(self.q["post_id"])]})
        if p == "/api/v3/resolve_object":
            S["searches"].append("lemmy resolve %s" % self.q["q"])
            return self.out(200, {"community": com}) if self.q["q"].startswith("!testcom") else self.out(404, {"error": "couldnt_find_object"})
        if p == "/api/v3/search":
            k = self.q.get("type_", "All")
            S["searches"].append("lemmy %s %s" % (k, self.q["q"]))
            S["searches"].append("lemmy sort %s" % self.q.get("sort"))
            for x in ("creator_id", "community_id"):
                if x in self.q:
                    S["searches"].append("lemmy inside %s %s" % (x, self.q["q"]))
            if k == "Users" and self.q["q"] == "tagesschau" or k == "All" and self.q["q"] == "tagesschau":
                return self.out(200, {"users": [{"person": {"id": 90 + n, "name": "tagesschau", "actor_id": "http://leer%d.example/u/tagesschau" % n}, "counts": {"post_count": 0, "comment_count": 0}} for n in (1, 2)],
                                      "communities": [], "posts": []})
            if int(self.q.get("page", 1)) > 1:
                return self.out(200, {"users": [], "communities": [], "posts": []})
            maria = {"person": {"id": 2, "name": "maria", "actor_id": "http://MOCK/u/maria"}, "counts": {"post_count": 1, "comment_count": 2}}
            return self.out(200, {"users": [maria] if k in ("All", "Users") and self.q["q"].lower() in "maria" else [],
                                  "communities": [com] if k in ("All", "Communities") and self.q["q"].lower() in "testcom" else [],
                                  "posts": [v for v in LP.values() if self.q["q"].lower() in v["post"]["name"].lower()] if k in ("All", "Posts") else []})
        if p == "/api/v3/user":
            mine = self.q["username"].startswith("lemmytest")
            person = {"id": 1 if mine else 2, "name": "lemmytest" if mine else "maria", "actor_id": "http://MOCK/u/" + ("lemmytest" if mine else "maria")}
            return self.out(200, {"person_view": {"person": person, "counts": {"post_count": 1, "comment_count": 2}}, "posts": [v for v in LP.values() if v["creator"]["name"] == person["name"]]
                                  if self.q.get("page") == "1" else [], "comments": []})
        if p.startswith("/pictrs/image/"):
            x = S["media"].get(p[14:].split(".")[0])
            return self.out(200, raw=x["raw"], ctype="image/jpeg") if x else self.out(404)
        if not me:
            return self.out(401 if S["jwt_n"] % 2 else 400, {"error": "not_logged_in"})
        if p == "/api/v3/user/replies":
            return self.out(200, {"replies": []})
        if p == "/api/v3/user/mention":
            return self.out(200, {"mentions": []})
        if p == "/pictrs/image":
            f = self.multipart(data, ctype)
            i = str(nid())
            raw = f["images[]"]
            S["media"][i] = {"raw": raw, "size": len(raw), "jpeg": raw[:2] == b"\xff\xd8", "exif": b"Exif" in raw[:4000], "alt": ""}
            return self.out(201, {"msg": "ok", "files": [{"file": i + ".jpg", "delete_token": "x"}]})
        if p == "/api/v3/post":
            v = lpost(js["name"], js.get("body", ""), js.get("url"), True)
            v["post"]["nsfw"] = js.get("nsfw", False)
            v["post"]["alt_text"] = js.get("alt_text")
            return self.out(200, {"post_view": v})
        if p == "/api/v3/post/like":
            v = LP[js["post_id"]]
            v["counts"]["score"] += js["score"] - v["my_vote"]
            v["my_vote"] = js["score"]
            return self.out(200, {"post_view": v})
        if p == "/api/v3/post/save" and self.command == "PUT":
            LP[js["post_id"]]["saved"] = js["save"]
            return self.out(200, {"post_view": LP[js["post_id"]]})
        if p == "/api/v3/post/delete":
            LP[js["post_id"]]["post"]["deleted"] = js["deleted"]
            return self.out(200, {"post_view": LP[js["post_id"]]})
        if p == "/api/v3/comment":
            i = nid()
            v = LP[js["post_id"]]
            parent = LC.get(js.get("parent_id"))
            LC[i] = {"comment": {"id": i, "content": js["content"], "path": (parent["comment"]["path"] if parent else "0") + ".%d" % i, "published": iso(), "ap_id": "http://mock/c/%d" % i},
                     "creator": {"id": 1, "name": "lemmytest", "actor_id": "http://MOCK/u/lemmytest"}, "post": v["post"], "community": COM, "counts": {"score": 1, "child_count": 0}, "my_vote": 1, "saved": False}
            v["counts"]["comments"] += 1
            return self.out(200, {"comment_view": LC[i]})
        if p == "/api/v3/comment/delete":
            LC.pop(js["comment_id"], None)
            return self.out(200, {})
        if p == "/api/v3/community/follow":
            (S["lemmy_sub"].add if js["follow"] else S["lemmy_sub"].discard)(str(js["community_id"]))
            com["subscribed"] = "Subscribed" if js["follow"] else "NotSubscribed"
            return self.out(200, {"community_view": com})
        self.out(404, {"error": "mock: " + p})


if __name__ == "__main__":
    seed()
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8123
    print("mock server on", port, flush=True)
    ThreadingHTTPServer(("0.0.0.0", port), H).serve_forever()
