#!/usr/bin/env python3
"""Generates the offline demo data in fixtures/ (JSON in the real API shapes
of Mastodon, Pixelfed, Bluesky and Lemmy, plus test images).

All people, posts and images are invented. Run: python3 tools/make_fixtures.py
"""
import json
import math
import os
import shutil
import subprocess
import sys
from datetime import datetime, timedelta, timezone

from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
OUT = os.path.join(ROOT, "fixtures")
IMG = os.path.join(OUT, "img")
FONT = "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"
NOW = datetime.now(timezone.utc).replace(microsecond=0)


def ts(minutes):
    return (NOW - timedelta(minutes=minutes)).isoformat().replace("+00:00", ".000Z")


def write(path, data):
    full = os.path.join(OUT, path)
    os.makedirs(os.path.dirname(full), exist_ok=True)
    with open(full, "w", encoding="utf-8") as f:
        json.dump(data, f, ensure_ascii=False, indent=1)


def font(size):
    return ImageFont.truetype(FONT, size)


def outlined(draw, xy, text, size, anchor="mt"):
    draw.text(xy, text, font=font(size), fill="white", stroke_width=max(2, size // 12), stroke_fill="black",
              anchor=anchor)


# ------------------------------------------------------------------ images

def make_images():
    os.makedirs(IMG, exist_ok=True)

    # Classic two-line meme on a gradient "photo"
    w, h = 900, 760
    im = Image.new("RGB", (w, h))
    d = ImageDraw.Draw(im)
    for y in range(h):
        d.line([(0, y), (w, y)], fill=(40 + y // 8, 90 + y // 12, 140 - y // 10))
    d.ellipse([330, 230, 570, 470], fill=(250, 200, 80))  # "sun"
    d.rectangle([0, 560, w, h], fill=(50, 110, 60))
    outlined(d, (w // 2, 24), "WENN DER AKKU 1% HAT", 56)
    outlined(d, (w // 2, h - 30), "UND DAS UPDATE STARTET", 56, anchor="mb")
    im.save(os.path.join(IMG, "meme1.jpg"), quality=88)

    # Tall comic-style meme (many panels) -> tests "fit width" + scrolling
    w, h = 720, 2600
    im = Image.new("RGB", (w, h), (250, 250, 245))
    d = ImageDraw.Draw(im)
    texts = ["Ich: nur kurz Fediverse checken", "Mastodon: 42 neue Posts", "Bluesky: 17 Reposts",
             "Lemmy: 300 Kommentare", "Ich, 3 Stunden später:", "...nur noch EIN Thread"]
    ph = h // len(texts)
    for i, t in enumerate(texts):
        y0 = i * ph
        d.rectangle([12, y0 + 12, w - 12, y0 + ph - 12], outline=(20, 20, 20), width=6)
        col = [(255, 220, 220), (220, 230, 255), (220, 255, 230), (255, 245, 200), (235, 220, 255), (255, 230, 210)][i]
        d.rectangle([20, y0 + 20, w - 20, y0 + ph - 20], fill=col)
        cx, cy = w // 2, y0 + ph // 2 + 40
        d.ellipse([cx - 70, cy - 120, cx + 70, cy + 20], fill=(255, 210, 170), outline="black", width=4)
        d.line([(cx, cy + 20), (cx, cy + 120)], fill="black", width=6)
        d.text((w // 2, y0 + 50), t, font=font(38), fill="black", anchor="mt")
    im.save(os.path.join(IMG, "comic_tall.png"))

    # Animated GIF (bouncing ball + text)
    frames = []
    for i in range(24):
        f = Image.new("RGB", (400, 300), (30, 30, 60))
        d = ImageDraw.Draw(f)
        y = int(200 - abs(math.sin(i / 24 * math.pi * 2)) * 150)
        d.ellipse([170, y, 230, y + 60], fill=(255, 120, 60))
        d.text((200, 270), "*boing*", font=font(28), fill="white", anchor="mm")
        frames.append(f.convert("P", palette=Image.ADAPTIVE))
    frames[0].save(os.path.join(IMG, "bounce.gif"), save_all=True, append_images=frames[1:], duration=50, loop=0)

    # WebP (Lemmy/pict-rs often serves webp)
    w, h = 800, 800
    im = Image.new("RGB", (w, h), (20, 20, 20))
    d = ImageDraw.Draw(im)
    for r in range(380, 0, -20):
        c = (int(255 * r / 380), 80, int(255 * (1 - r / 380)))
        d.ellipse([w // 2 - r, h // 2 - r, w // 2 + r, h // 2 + r], fill=c)
    outlined(d, (w // 2, 30), "NIEMAND:", 56)
    outlined(d, (w // 2, h - 30), "LEMMY: *webp*", 56, anchor="mb")
    im.save(os.path.join(IMG, "meme_webp.webp"), quality=85)

    # PNG with transparency (sticker)
    im = Image.new("RGBA", (500, 500), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    d.regular_polygon((250, 250, 220), 5, fill=(255, 200, 0, 255), outline=(120, 80, 0, 255), width=8)
    d.text((250, 250), "PNG", font=font(70), fill=(80, 40, 0, 255), anchor="mm")
    im.save(os.path.join(IMG, "sticker.png"))

    # Landscape "photos" for the Pixelfed and grid posts
    for n, (a, b) in enumerate([((255, 140, 60), (60, 20, 90)), ((120, 200, 255), (20, 60, 40)),
                                ((250, 230, 180), (90, 60, 30)), ((200, 255, 220), (30, 30, 80))]):
        w, h = 1200, 800
        im = Image.new("RGB", (w, h))
        d = ImageDraw.Draw(im)
        for y in range(h):
            t = y / h
            d.line([(0, y), (w, y)], fill=tuple(int(a[k] * (1 - t) + b[k] * t) for k in range(3)))
        for k in range(6):
            x = 100 + k * 190
            d.polygon([(x - 160, h), (x, 420 - (k % 3) * 60), (x + 160, h)], fill=(30 + k * 10, 40, 50))
        im.save(os.path.join(IMG, f"photo{n + 1}.jpg"), quality=85)

    # Wide panorama (tests cover/contain)
    im = Image.new("RGB", (2400, 600), (10, 40, 80))
    d = ImageDraw.Draw(im)
    for k in range(40):
        d.ellipse([k * 60, 300 + int(80 * math.sin(k / 3)), k * 60 + 40, 340 + int(80 * math.sin(k / 3))],
                  fill=(255, 255, 200))
    im.save(os.path.join(IMG, "panorama.jpg"), quality=85)

    # Avatars
    colors = [(230, 90, 90), (90, 160, 230), (110, 200, 120), (220, 180, 60), (170, 110, 220), (240, 140, 60),
              (60, 190, 190), (200, 90, 160)]
    for i, c in enumerate(colors):
        im = Image.new("RGB", (96, 96), c)
        d = ImageDraw.Draw(im)
        d.ellipse([28, 16, 68, 56], fill=(255, 255, 255))
        d.ellipse([16, 58, 80, 120], fill=(255, 255, 255))
        im.save(os.path.join(IMG, f"avatar{i}.png"))

    # Link card thumbnail
    im = Image.new("RGB", (400, 400), (40, 60, 90))
    d = ImageDraw.Draw(im)
    d.text((200, 200), "RG35XX", font=font(60), fill="white", anchor="mm")
    im.save(os.path.join(IMG, "card.jpg"), quality=85)


def make_videos():
    """Small H.264 test videos (MP4, looping GIF-video, HLS). Needs ffmpeg."""
    out = os.path.join(OUT, "video")
    if not shutil.which("ffmpeg"):
        print("ffmpeg missing - keeping existing fixtures/video")
        return
    os.makedirs(os.path.join(out, "hls"), exist_ok=True)
    def ff(*args):
        subprocess.run(["ffmpeg", "-hide_banner", "-loglevel", "error", "-y", *args], check=True, cwd=out)
    ff("-f", "lavfi", "-i", "testsrc2=size=640x360:rate=25", "-f", "lavfi", "-i", "sine=frequency=660:sample_rate=44100",
       "-t", "8", "-c:v", "libx264", "-profile:v", "main", "-preset", "veryfast", "-b:v", "500k", "-g", "50",
       "-pix_fmt", "yuv420p", "-c:a", "aac", "-b:a", "64k", "-movflags", "+faststart", "clip.mp4")
    ff("-ss", "2", "-i", "clip.mp4", "-frames:v", "1", "-q:v", "4", "clip.jpg")
    ff("-f", "lavfi", "-i", "mandelbrot=size=480x480:rate=20", "-t", "3", "-c:v", "libx264", "-preset", "veryfast",
       "-b:v", "400k", "-pix_fmt", "yuv420p", "-an", "-movflags", "+faststart", "loop.mp4")
    ff("-i", "loop.mp4", "-frames:v", "1", "-q:v", "4", "loop.jpg")
    for f in os.listdir(os.path.join(out, "hls")):
        os.remove(os.path.join(out, "hls", f))
    ff("-f", "lavfi", "-i", "smptebars=size=640x360:rate=25", "-f", "lavfi", "-i", "sine=frequency=330:sample_rate=44100",
       "-t", "6", "-c:v", "libx264", "-preset", "veryfast", "-b:v", "400k", "-g", "50", "-pix_fmt", "yuv420p",
       "-c:a", "aac", "-b:a", "64k", "-f", "hls", "-hls_time", "2", "-hls_playlist_type", "vod",
       "-hls_segment_filename", "hls/seg%d.ts", "hls/index.m3u8")
    ff("-i", "hls/index.m3u8", "-frames:v", "1", "-q:v", "4", "hls.jpg")


def img(name):
    return "demo://img/" + name


def vid(name):
    return "demo://video/" + name


# ---------------------------------------------------------------- Mastodon

def m_account(i, username, display, host=None):
    acct = username if host is None else f"{username}@{host}"
    return {"id": str(100 + i), "username": username, "acct": acct, "display_name": display,
            "avatar": img(f"avatar{i % 8}.png"), "avatar_static": img(f"avatar{i % 8}.png"),
            "url": f"https://demo.social/@{username}"}


def m_media(name, w, h, desc="", kind="image"):
    return {"id": name, "type": kind, "url": img(name), "preview_url": img(name), "description": desc or None,
            "meta": {"original": {"width": w, "height": h}, "small": {"width": w // 2, "height": h // 2}}}


def m_status(sid, minutes, account, content, **kw):
    s = {"id": str(sid), "created_at": ts(minutes), "url": f"https://demo.social/@{account['username']}/{sid}",
         "uri": f"https://demo.social/users/{account['username']}/statuses/{sid}", "account": account,
         "content": content, "spoiler_text": "", "sensitive": False, "media_attachments": [], "mentions": [],
         "tags": [], "emojis": [], "card": None, "reblog": None, "in_reply_to_id": None,
         "in_reply_to_account_id": None, "replies_count": 0, "reblogs_count": 0, "favourites_count": 0}
    s.update(kw)
    return s


def make_mastodon():
    anna = m_account(0, "anna", "Anna Beispiel 🌻")
    ben = m_account(1, "ben", "Ben", "chaos.social")
    cleo = m_account(2, "cleo", "Cleo ✨", "mastodon.art")
    dev = m_account(3, "retrodev", "Retro Dev", "fosstodon.org")
    statuses = [
        m_status(1001, 3, anna,
                 '<p>Guten Morgen, Fediverse! ☕ Heute endlich den <a href="https://demo.social/tags/handheld" class="mention hashtag" rel="tag">#<span>handheld</span></a> eingerichtet.</p>'
                 '<p>Mehr dazu: <a href="https://example.org/blog/rg35xx-sp-erfahrungen" rel="nofollow noopener" target="_blank"><span class="invisible">https://</span><span class="ellipsis">example.org/blog/rg35xx-sp-erf</span><span class="invisible">ahrungen</span></a></p>',
                 card={"url": "https://example.org/blog/rg35xx-sp-erfahrungen", "title": "Erfahrungen mit dem RG35XX SP",
                       "description": "Ein Klapp-Handheld im Game-Boy-SP-Stil mit H700-Chip: was taugt er im Alltag?",
                       "image": img("card.jpg")},
                 replies_count=4, reblogs_count=2, favourites_count=17),
        m_status(1002, 9, ben,
                 '<p>Montag in einem Bild:</p>',
                 media_attachments=[m_media("meme1.jpg", 900, 760, "Meme: Oben 'Wenn der Akku 1% hat', unten 'und das Update startet'.")],
                 replies_count=12, reblogs_count=88, favourites_count=240),
        m_status(1003, 25, cleo,
                 '<p>Ein paar Skizzen vom Wochenende 🎨</p>',
                 media_attachments=[m_media("photo1.jpg", 1200, 800, "Sonnenuntergang über Bergen"),
                                    m_media("photo2.jpg", 1200, 800, "Blauer Himmel, grüne Hügel"),
                                    m_media("photo3.jpg", 1200, 800, "Wüste"),
                                    m_media("photo4.jpg", 1200, 800, "Nachtlandschaft")],
                 replies_count=3, reblogs_count=10, favourites_count=55),
        m_status(1004, 41, dev,
                 '<p>Mini-Tipp für SDL2 auf Handhelds:</p><pre><code>SDL_SetHint(SDL_HINT_RENDER_VSYNC, "1");\nSDL_RenderSetLogicalSize(r, 640, 480);</code></pre>'
                 '<p>Und <code>SDL_GAMECONTROLLERCONFIG</code> nicht vergessen!</p>'
                 '<ul><li>vsync an</li><li>logische Auflösung</li><li>Controller-Mapping</li></ul>',
                 replies_count=7, reblogs_count=21, favourites_count=64),
        m_status(1005, 58, ben, "<p>Spoiler zur neuen Folge, ihr wurdet gewarnt.</p>",
                 spoiler_text="Spoiler: Staffelfinale", replies_count=1, favourites_count=3),
        m_status(1006, 75, anna,
                 '<p><span class="h-card"><a href="https://chaos.social/@ben" class="u-url mention">@<span>ben</span></a></span> Haha, so wahr 😂</p>',
                 in_reply_to_id="1002", in_reply_to_account_id="101",
                 mentions=[{"id": "101", "username": "ben", "acct": "ben@chaos.social"}], favourites_count=5),
        m_status(1007, 120, cleo, "<p>Lange Meme, aber es lohnt sich 👇</p>",
                 media_attachments=[m_media("comic_tall.png", 720, 2600,
                                            "Sechs Comic-Felder: Ich will nur kurz das Fediverse checken ... drei Stunden später noch ein Thread.")],
                 replies_count=8, reblogs_count=140, favourites_count=410),
        m_status(1010, 33, cleo, "<p>Kurzes Testvideo mit Ton 🎬</p>",
                 media_attachments=[{"id": "v1", "type": "video", "url": vid("clip.mp4"), "preview_url": vid("clip.jpg"),
                                     "description": "Testbild mit Sinuston, 8 Sekunden",
                                     "meta": {"original": {"width": 640, "height": 360}}}],
                 replies_count=1, reblogs_count=3, favourites_count=12),
        m_status(1011, 47, ben, "<p>Endlosschleife (GIF) ♾️</p>",
                 media_attachments=[{"id": "v2", "type": "gifv", "url": vid("loop.mp4"), "preview_url": vid("loop.jpg"),
                                     "description": "Mandelbrot-Animation",
                                     "meta": {"original": {"width": 480, "height": 480}}}],
                 favourites_count=7),
        m_status(1008, 160, dev, '<p>日本語のテスト：こんにちは、フェディバース！ Ελληνικά, Кириллица, emoji 👩‍💻🇩🇪 ❤️</p>'
                 '<p>Flaggen 🇩🇪🇯🇵🇺🇦🏳️‍🌈🏴󠁧󠁢󠁳󠁣󠁴󠁿 · ZWJ 👨‍👩‍👧 ❤️‍🔥 🧑‍🚀 · Hautfarben 👍🏽 👋🏿 · Keycaps 1️⃣ #️⃣ · Text ☺ ✓ → ©</p>',
                 favourites_count=9),
    ]
    # a boost
    boost = m_status(1009, 15, anna, "", reblog=m_status(990, 300, dev,
                     "<p>Wer hat Lust, einen nativen Fediverse-Client für Retro-Handhelds zu testen? 🎮</p>",
                     replies_count=30, reblogs_count=55, favourites_count=120))
    statuses.insert(1, boost)
    statuses.sort(key=lambda s: s["created_at"], reverse=True)
    write("mastodon/api/v1/timelines/home.json", statuses)
    for s in statuses:
        inner = s["reblog"] or s
        write(f"mastodon/api/v1/statuses/{inner['id']}.json", inner)
        write(f"mastodon/api/v1/statuses/{inner['id']}/context.json", {"ancestors": [], "descendants": []})
    # a real thread for the meme
    meme = next(s for s in statuses if s["id"] == "1002")
    r1 = m_status(2001, 8, anna, '<p><span class="h-card"><a href="https://chaos.social/@ben" class="u-url mention">@<span>ben</span></a></span> Das ist mir gestern passiert 😭</p>',
                  in_reply_to_id="1002", in_reply_to_account_id="101", mentions=[{"id": "101", "acct": "ben@chaos.social"}])
    r2 = m_status(2002, 7, ben, '<p>Immer! Und dann 45 Minuten „Bitte nicht ausschalten“.</p>',
                  in_reply_to_id="2001", in_reply_to_account_id="100", mentions=[{"id": "100", "acct": "anna"}])
    r3 = m_status(2003, 5, cleo, '<p>Ich hab das als Sticker:</p>', in_reply_to_id="1002",
                  in_reply_to_account_id="101", media_attachments=[m_media("sticker.png", 500, 500, "Gelber Stern mit PNG")])
    write("mastodon/api/v1/statuses/1002/context.json", {"ancestors": [], "descendants": [r1, r2, r3]})
    reply = next(s for s in statuses if s["id"] == "1006")
    write("mastodon/api/v1/statuses/1006/context.json", {"ancestors": [meme], "descendants": []})
    # profiles, hashtag timeline, search
    accounts = {"100": anna, "101": ben, "102": cleo, "103": dev}
    for aid, acc in accounts.items():
        full = dict(acc)
        full.update({"note": f"<p>Demo-Profil von {acc['display_name']}. Mag <a href=\"https://demo.social/tags/handheld\" class=\"mention hashtag\">#<span>handheld</span></a> und Retro-Spiele 🎮</p>",
                     "header_static": img("photo2.jpg"), "followers_count": 120 + int(aid), "following_count": 80,
                     "statuses_count": 300 + int(aid)})
        write(f"mastodon/api/v1/accounts/{aid}.json", full)
        own = [x for x in statuses if (x["reblog"] or x)["account"]["id"] == aid and not x["reblog"]]
        write(f"mastodon/api/v1/accounts/{aid}/statuses.json", own)
    me = dict(anna, note="<p>Das ist dein eigenes Demo-Profil.</p>", header_static=img("photo3.jpg"),
              followers_count=3, following_count=2, statuses_count=42)
    write("mastodon/api/v1/accounts/verify_credentials.json", me)
    write("mastodon/api/v1/accounts/relationships.json", [{"id": "101", "following": True, "followed_by": True,
                                                            "requested": False}])
    for aid in accounts:
        write(f"mastodon/api/v1/accounts/{aid}/following.json",
              [dict(a, note="<p>Demo</p>") for a in (ben, cleo) if a["id"] != aid])
        write(f"mastodon/api/v1/accounts/{aid}/followers.json",
              [dict(a, note="<p>Demo</p>") for a in (ben, cleo, dev) if a["id"] != aid])
    by_id = {x["id"]: x for x in statuses}
    write("mastodon/api/v1/notifications.json", [
        {"id": "n1", "type": "mention", "created_at": ts(1), "account": ben,
         "status": m_status(2101, 1, ben, '<p><span class="h-card"><a href="https://demo.social/@anna" class="u-url mention">@<span>anna</span></a></span> Kommst du heute zum Retro-Treffen? 🎮</p>',
                            mentions=[{"id": "100", "acct": "anna"}])},
        {"id": "n2", "type": "favourite", "created_at": ts(4), "account": cleo, "status": by_id["1001"]},
        {"id": "n3", "type": "reblog", "created_at": ts(6), "account": dev, "status": by_id["1001"]},
        {"id": "n4", "type": "follow", "created_at": ts(30), "account": dict(dev, note="<p>Retro-Entwickler</p>",
                                                                              followers_count=900, following_count=50,
                                                                              statuses_count=1200)},
    ])
    write("mastodon/api/v1/statuses/2101.json", m_status(2101, 1, ben, "<p>Kommst du heute zum Retro-Treffen? 🎮</p>"))
    write("mastodon/api/v1/statuses/2101/context.json", {"ancestors": [], "descendants": []})
    tagged = [x for x in statuses if "handheld" in (x["reblog"] or x)["content"] or "Handheld" in (x["reblog"] or x)["content"]]
    write("mastodon/api/v1/timelines/tag/handheld.json", tagged)
    write("mastodon/api/v2/search.json", {
        "accounts": [dict(anna, note="<p>Demo-Profil</p>", followers_count=100, following_count=80, statuses_count=300),
                     dict(ben, note="<p>Memes und Akkus.</p>", followers_count=42, following_count=12, statuses_count=99)],
        "hashtags": [{"name": "handheld", "url": "https://demo.social/tags/handheld",
                      "history": [{"day": "1", "uses": "12", "accounts": "5"}, {"day": "2", "uses": "7", "accounts": "3"}]}],
        "statuses": [s for s in statuses if s["id"] in ("1001", "1004")]})


def make_mastodon2():
    """Second Mastodon account (tests several accounts per platform)."""
    eve = m_account(6, "eve", "Eve (Zweitkonto)", "social.example")
    statuses = [
        m_status(3001, 2, eve, "<p>Hallo aus dem <strong>zweiten</strong> Mastodon-Konto 👋</p>", favourites_count=4),
        m_status(3002, 64, eve, "<p>Noch ein Beitrag, nur in diesem Konto sichtbar.</p>",
                 media_attachments=[m_media("photo2.jpg", 1200, 800, "Hügel")]),
    ]
    write("mastodon2/api/v1/timelines/home.json", statuses)
    for st in statuses:
        write(f"mastodon2/api/v1/statuses/{st['id']}.json", st)
        write(f"mastodon2/api/v1/statuses/{st['id']}/context.json", {"ancestors": [], "descendants": []})
    write("mastodon2/api/v2/search.json", {"accounts": [], "hashtags": [], "statuses": []})
    write("mastodon2/api/v1/timelines/tag/handheld.json", [])
    write("mastodon2/api/v1/notifications.json", [])
    write("mastodon2/api/v1/accounts/verify_credentials.json", dict(eve, note="<p>Zweitkonto</p>", followers_count=1,
                                                                     following_count=1, statuses_count=2))
    write("mastodon2/api/v1/accounts/106.json", dict(eve, note="<p>Zweitkonto</p>", followers_count=1,
                                                      following_count=1, statuses_count=2))
    write("mastodon2/api/v1/accounts/106/statuses.json", statuses)
    write("mastodon2/api/v1/accounts/relationships.json", [])


def make_pixelfed():
    acc = m_account(4, "fotofreund", "Foto Freund 📷", None)
    acc2 = m_account(5, "wanderlust", "Wanderlust", None)
    statuses = [
        m_status(5001, 12, acc, "<p>Panorama vom Gipfel heute morgen <a href=\"https://pixelfed.demo/discover/tags/berge\" class=\"mention hashtag\">#berge</a></p>",
                 media_attachments=[m_media("panorama.jpg", 2400, 600, "Breites Panorama mit Lichtern")],
                 replies_count=2, reblogs_count=4, favourites_count=31),
        m_status(5002, 95, acc2, "<p>Zwei Lieblingsbilder aus dem Urlaub 🌅</p>",
                 media_attachments=[m_media("photo1.jpg", 1200, 800), m_media("photo3.jpg", 1200, 800)],
                 favourites_count=12),
    ]
    write("pixelfed/api/v1/timelines/home.json", statuses)
    write("pixelfed/api/v1/timelines/tag/handheld.json", [])
    write("pixelfed/api/v1/notifications.json", [])
    write("pixelfed/api/v1/accounts/verify_credentials.json", dict(acc, note="<p>Pixelfed-Demo</p>"))
    write("pixelfed/api/v1/accounts/relationships.json", [])
    write("pixelfed/api/v1/timelines/tag/berge.json", statuses[:1])
    write("pixelfed/api/v2/search.json", {"accounts": [dict(acc, note="<p>Fotos aus den Bergen</p>")], "hashtags": [],
                                          "statuses": []})
    for a in (acc, acc2):
        write(f"pixelfed/api/v1/accounts/{a['id']}.json", dict(a, note="<p>Pixelfed-Demo</p>", followers_count=55,
                                                                 following_count=10, statuses_count=88))
        write(f"pixelfed/api/v1/accounts/{a['id']}/statuses.json", [x for x in statuses if x["account"]["id"] == a["id"]])
    for s in statuses:
        write(f"pixelfed/api/v1/statuses/{s['id']}.json", s)
        write(f"pixelfed/api/v1/statuses/{s['id']}/context.json", {"ancestors": [], "descendants": []})


# ----------------------------------------------------------------- Bluesky

def b_author(i, handle, name):
    return {"did": f"did:plc:demo{i}", "handle": handle, "displayName": name, "avatar": img(f"avatar{i % 8}.png")}


def facet_for(text, needle, feature):
    b = text.encode("utf-8")
    start = b.find(needle.encode("utf-8"))
    return {"index": {"byteStart": start, "byteEnd": start + len(needle.encode("utf-8"))}, "features": [feature]}


def b_post(rkey, minutes, author, text, facets=None, embed=None, counts=(0, 0, 0), labels=None, reply=None):
    rec = {"$type": "app.bsky.feed.post", "text": text, "createdAt": ts(minutes)}
    if facets:
        rec["facets"] = facets
    if reply:
        rec["reply"] = reply
    p = {"uri": f"at://{author['did']}/app.bsky.feed.post/{rkey}", "cid": "bafy" + rkey, "author": author,
         "record": rec, "indexedAt": ts(minutes), "replyCount": counts[0], "repostCount": counts[1],
         "likeCount": counts[2], "quoteCount": 0, "labels": labels or []}
    if embed:
        p["embed"] = embed
    return p


def b_images(*items):
    return {"$type": "app.bsky.embed.images#view",
            "images": [{"thumb": img(n), "fullsize": img(n), "alt": alt, "aspectRatio": {"width": w, "height": h}}
                       for n, w, h, alt in items]}


def make_bluesky():
    eva = b_author(5, "eva.bsky.social", "Eva 🦋")
    tom = b_author(6, "tom.example.com", "Tom")
    news = b_author(7, "nachrichten.bsky.social", "Nachrichten-Bot")
    t1 = "Neues Handheld-Projekt: ein Fediverse-Reader für das RG35XX SP 🎮 #retrohandheld mit @tom.example.com"
    p1 = b_post("3k1", 6, eva, t1, facets=[
        facet_for(t1, "#retrohandheld", {"$type": "app.bsky.richtext.facet#tag", "tag": "retrohandheld"}),
        facet_for(t1, "@tom.example.com", {"$type": "app.bsky.richtext.facet#mention", "did": "did:plc:demo6"})],
        counts=(2, 5, 33))
    p2 = b_post("3k2", 18, tom, "Physik-Simulation in 24 Frames 😄", embed={
        "$type": "app.bsky.embed.external#view",
        "external": {"uri": "https://media.tenor.com/demo/bounce.gif", "title": "bounce", "description": "Ball springt",
                     "thumb": img("bounce.gif")}}, counts=(0, 3, 21))
    # real animated gif as image embed too
    p2["embed"] = b_images(("bounce.gif", 400, 300, "Ein Ball springt auf und ab"))
    t3 = "Studie: Menschen mit Handhelds sind 37 % glücklicher* \n\n*Quelle: ich"
    p3 = b_post("3k3", 33, news, t3, embed={
        "$type": "app.bsky.embed.external#view",
        "external": {"uri": "https://example.org/studie-handhelds", "title": "Große Handheld-Studie 2026",
                     "description": "Warum kleine Bildschirme uns glücklicher machen – eine nicht ganz ernste Analyse.",
                     "thumb": img("card.jpg")}}, counts=(9, 14, 77))
    quoted = {"$type": "app.bsky.embed.record#viewRecord", "uri": p1["uri"], "cid": p1["cid"], "author": eva,
              "value": p1["record"], "indexedAt": p1["indexedAt"],
              "embeds": []}
    p4 = b_post("3k4", 44, tom, "Bin dabei! Testgerät liegt bereit.", embed={
        "$type": "app.bsky.embed.recordWithMedia#view",
        "media": b_images(("sticker.png", 500, 500, "Gelber Stern")),
        "record": {"record": quoted}}, counts=(1, 0, 8))
    p5 = b_post("3k5", 70, eva, "Webp-Meme aus dem Lemmy-Rabbithole mitgebracht",
                embed=b_images(("meme_webp.webp", 800, 800, "Niemand: / Lemmy: *webp*")), counts=(3, 22, 150))
    p6 = b_post("3k6", 100, news, "Sensibler Inhalt (Testbild)", embed=b_images(("photo4.jpg", 1200, 800, "Testbild")),
                labels=[{"val": "graphic-media", "src": "did:plc:demo7"}])
    p7 = b_post("3k7", 26, eva, "HLS-Video vom Handheld-Treffen 📹", embed={
        "$type": "app.bsky.embed.video#view", "cid": "bafyvid", "playlist": vid("hls/index.m3u8"),
        "thumbnail": vid("hls.jpg"), "alt": "Farbbalken mit Ton", "aspectRatio": {"width": 16, "height": 9}},
        counts=(0, 2, 19))
    feed = [{"post": p1}, {"post": p2}, {"post": p3}, {"post": p7},
            {"post": p4},
            {"post": b_post("3k0", 300, tom, "Alter Beitrag, von Eva geteilt", counts=(0, 1, 2)),
             "reason": {"$type": "app.bsky.feed.defs#reasonRepost", "by": eva, "indexedAt": ts(28)}},
            {"post": p5}, {"post": p6}]
    write("bluesky/xrpc/com.atproto.server.createSession.json",
          {"did": "did:plc:demo5", "handle": "eva.bsky.social", "accessJwt": "demo-access", "refreshJwt": "demo-refresh",
           "didDoc": {"service": [{"id": "#atproto_pds", "type": "AtprotoPersonalDataServer",
                                   "serviceEndpoint": "demo://bluesky"}]}})
    write("bluesky/xrpc/app.bsky.feed.getTimeline.json", {"feed": feed, "cursor": "next"})
    write("bluesky/xrpc/app.bsky.feed.getFeed.json", {"feed": feed, "cursor": "next"})
    for item in feed:
        p = item["post"]
        rkey = p["uri"].rsplit("/", 1)[1]
        write(f"bluesky/xrpc/app.bsky.feed.getPostThread_{rkey}.json",
              {"thread": {"$type": "app.bsky.feed.defs#threadViewPost", "post": p, "replies": []}})
    r1 = b_post("3r1", 5, tom, "Ich teste mit! Welche Firmware?", counts=(1, 0, 2),
                reply={"parent": {"uri": p1["uri"]}, "root": {"uri": p1["uri"]}})
    r2 = b_post("3r2", 4, eva, "muOS 🙂", reply={"parent": {"uri": r1["uri"]}, "root": {"uri": p1["uri"]}})
    write("bluesky/xrpc/app.bsky.actor.getProfile.json", dict(eva, description="Baut Handheld-Sachen. #retrohandheld",
                                                              banner=img("photo3.jpg"), followersCount=321,
                                                              followsCount=123, postsCount=456))
    write("bluesky/xrpc/app.bsky.feed.getAuthorFeed.json", {"feed": [{"post": p1}, {"post": p5}], "cursor": "next"})
    write("bluesky/xrpc/app.bsky.feed.searchPosts.json", {"posts": [p1, p4], "cursor": "next"})
    write("bluesky/xrpc/app.bsky.actor.searchActors.json", {"actors": [dict(eva, description="Handheld-Bastlerin"),
                                                                       dict(tom, description="Testet alles")]})
    write("bluesky/xrpc/app.bsky.graph.getFollows.json", {"follows": [dict(tom, description="Testet alles")]})
    write("bluesky/xrpc/app.bsky.graph.getFollowers.json", {"followers": [dict(tom, description="Testet alles"),
                                                                         dict(news, description="Bot")]})
    write("bluesky/xrpc/app.bsky.notification.listNotifications.json", {"notifications": [
        {"uri": "at://did:plc:demo6/app.bsky.feed.like/l1", "cid": "c1", "author": tom, "reason": "like",
         "reasonSubject": p1["uri"], "record": {}, "indexedAt": ts(2), "isRead": False},
        {"uri": "at://did:plc:demo6/app.bsky.graph.follow/f1", "cid": "c2", "author": news, "reason": "follow",
         "record": {}, "indexedAt": ts(12), "isRead": True},
    ]})
    write("bluesky/xrpc/app.bsky.feed.getPosts.json", {"posts": [p1]})
    write("bluesky/xrpc/com.atproto.repo.createRecord.json", {"uri": "at://did:plc:demo5/app.bsky.feed.like/3demo",
                                                              "cid": "bafydemo"})
    write("bluesky/xrpc/app.bsky.feed.getPostThread_3k1.json", {"thread": {
        "$type": "app.bsky.feed.defs#threadViewPost", "post": p1, "replies": [
            {"$type": "app.bsky.feed.defs#threadViewPost", "post": r1, "replies": [
                {"$type": "app.bsky.feed.defs#threadViewPost", "post": r2, "replies": []}]}]}})


# ------------------------------------------------------------------- Lemmy

def l_person(i, name, host="lemmy.demo"):
    return {"id": i, "name": name, "display_name": None, "actor_id": f"https://{host}/u/{name}",
            "avatar": img(f"avatar{i % 8}.png"), "local": True}


def l_community(i, name, title, host="lemmy.demo", nsfw=False):
    return {"id": i, "name": name, "title": title, "actor_id": f"https://{host}/c/{name}", "nsfw": nsfw}


def l_post(pid, minutes, creator, community, name, body=None, url=None, ctype=None, thumb=None, score=0, comments=0,
           nsfw=False, embed_title=None, embed_description=None):
    post = {"id": pid, "name": name, "body": body, "url": url, "url_content_type": ctype, "thumbnail_url": thumb,
            "published": ts(minutes).replace(".000Z", ".123456Z"), "nsfw": nsfw, "ap_id": f"https://lemmy.demo/post/{pid}",
            "embed_title": embed_title, "embed_description": embed_description}
    return {"post": post, "creator": creator, "community": community,
            "counts": {"post_id": pid, "score": score, "upvotes": score, "downvotes": 0, "comments": comments}}


def l_comment(cid, minutes, creator, path, content, score=0, child_count=0):
    return {"comment": {"id": cid, "content": content, "path": path, "published": ts(minutes), "deleted": False,
                        "removed": False, "ap_id": f"https://lemmy.demo/comment/{cid}"},
            "creator": creator, "counts": {"score": score, "child_count": child_count}}


def make_lemmy():
    memes = l_community(1, "memes", "Memes")
    tech = l_community(2, "retrogaming", "Retro Gaming", "feddit.de")
    a = l_person(1, "meme_lord")
    b = l_person(2, "handheld_hans", "feddit.de")
    c = l_person(3, "pixelpeter")
    posts = [
        l_post(7, 4, a, memes, "Jedes. Einzelne. Mal.", url=img("meme1.jpg"), ctype="image/jpeg", score=1532,
               comments=87),
        l_post(8, 22, b, tech, "RG35XX SP: Welche Custom-Firmware nutzt ihr 2026?",
               body="Ich schwanke zwischen **muOS** und *Knulli*.\n\n"
                    "Wichtig ist mir:\n\n- gute Akkulaufzeit\n- WLAN für ~~Cloud-Saves~~ Syncthing\n- PortMaster\n\n"
                    "> Hat jemand Erfahrung mit dem Ruhezustand?\n\n"
                    "Mein Setup: [Blogpost](https://example.org/setup) · `muOS 2601`\n\n"
                    "::: spoiler Lange Liste meiner Spiele\nPokemon, Zelda, Metroid ...\n:::",
               score=212, comments=45),
        l_post(9, 50, c, memes, "Das lange Wochenend-Meme (Comic)", url=img("comic_tall.png"), ctype="image/png",
               score=877, comments=33),
        l_post(10, 66, a, memes, "Animiert, weil warum nicht", url=img("bounce.gif"), ctype="image/gif", score=310,
               comments=12),
        l_post(11, 90, b, tech, "Linktipp: Großer Vergleich der H700-Handhelds",
               url="https://example.org/h700-vergleich", thumb=img("card.jpg"),
               embed_title="H700-Handhelds im Vergleich", embed_description="RG35XX Plus, SP, H, 40XX und mehr.",
               score=95, comments=20),
        l_post(13, 30, b, tech, "Video ohne Vorschaubild (MP4 direkt verlinkt)", url=vid("clip.mp4"),
               ctype="video/mp4", score=42, comments=0),
        l_post(12, 140, c, memes, "WebP-Meme direkt von pict-rs", url=img("meme_webp.webp"), ctype="image/webp",
               score=640, comments=18),
    ]
    write("lemmy/api/v3/user/login.json", {"jwt": "demo-jwt", "registration_created": False, "verify_email_sent": False})
    write("lemmy/api/v3/post/list.json", {"posts": posts, "next_page": None})
    for p in posts:
        write(f"lemmy/api/v3/post_{p['post']['id']}.json", {"post_view": p})
        write(f"lemmy/api/v3/comment/list_{p['post']['id']}.json", {"comments": []})
    comments = [
        l_comment(101, 3, b, "0.101", "Das Update kommt **immer** dann, wenn man es nicht braucht.", 120, 2),
        l_comment(102, 2, c, "0.101.102", "Und danach ist die Hälfte der Einstellungen weg.", 45, 1),
        l_comment(103, 1, a, "0.101.102.103", "Klassiker. 😅", 12, 0),
        l_comment(104, 2, c, "0.104", "Ich lade nur noch an der Steckdose neben dem Bett …", 33, 0),
        l_comment(105, 1, b, "0.105", "Bild dazu:\n\n![Stern](demo://img/sticker.png)", 8, 0),
    ]
    write("lemmy/api/v3/comment/list_7.json", {"comments": comments})
    write("lemmy/api/v3/user.json", {
        "person_view": {"person": dict(a, bio="Ich poste **nur** Memes. Wirklich.", banner=img("photo1.jpg")),
                        "counts": {"post_count": 321, "comment_count": 1234}},
        "posts": [p for p in posts if p["creator"]["name"] == "meme_lord"],
        "comments": [dict(comments[2], post={"id": 7, "name": "Jedes. Einzelne. Mal."})]})
    write("lemmy/api/v3/community.json", {"community_view": {
        "community": dict(memes, description="Die besten Memes im Fediverse. Regel 1: sei nett.", icon=img("avatar3.png"),
                          banner=img("photo4.jpg")),
        "counts": {"subscribers": 54321, "posts": 9876}, "subscribed": "NotSubscribed"}})
    reply = dict(comments[0])
    reply["post"] = {"id": 7, "name": "Jedes. Einzelne. Mal."}
    reply["comment_reply"] = {"id": 900, "read": False}
    write("lemmy/api/v3/user/replies.json", {"replies": [reply]})
    write("lemmy/api/v3/user/mention.json", {"mentions": []})
    write("lemmy/api/v3/search.json", {
        "users": [{"person": a, "counts": {"post_count": 321, "comment_count": 1234}}],
        "communities": [{"community": dict(memes, description="Memes!"), "counts": {"subscribers": 54321, "posts": 9876}},
                        {"community": dict(tech, description="Alles über Retro-Handhelds"),
                         "counts": {"subscribers": 4321, "posts": 876}}],
        "posts": posts[1:3], "comments": []})


def make_ini():
    with open(os.path.join(OUT, "demo.ini"), "w", encoding="utf-8") as f:
        f.write("; Demo-Konfiguration: alle Daten kommen aus fixtures/ (offline)\n"
                "[general]\n\n"
                "[mastodon]\ninstance = demo://mastodon\ntoken = demo\n\n"
                "[mastodon 2]\nname = Zweitkonto\ninstance = demo://mastodon2\ntoken = demo\n\n"
                "[pixelfed]\ninstance = demo://pixelfed\ntoken = demo\n\n"
                "[bluesky]\nservice = demo://bluesky\nhandle = eva.bsky.social\napp_password = demo\n\n"
                "[lemmy]\ninstance = demo://lemmy\nusername = demo\npassword = demo\n")


if __name__ == "__main__":
    make_images()
    make_videos()
    make_mastodon()
    make_mastodon2()
    make_pixelfed()
    make_bluesky()
    make_lemmy()
    make_ini()
    print("fixtures written to", os.path.normpath(OUT))
