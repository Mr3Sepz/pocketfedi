#!/usr/bin/env python3
"""Tests the installed app in an emulator with real touches (adb), against the
mock server and - read only, without an account - public servers.

test_android.py TEST_APK RELEASE_APK OUTDIR full|short"""
import json, os, re, subprocess, sys, time, urllib.request
import xml.etree.ElementTree as ET

DEBUG, RELEASE, OUT, MODE = sys.argv[1:5]
OFF = 0  # before Android 11 the window starts below the status bar
PKG = "io.github.mr3sepz.pocketfedi.test"
ACT = PKG + "/io.github.mr3sepz.pocketfedi.MainActivity"
HOST = "http://10.0.2.2:8123"
os.makedirs(OUT, exist_ok=True)
ok = bad = shots = 0
here = os.path.dirname(os.path.abspath(__file__))


def adb(*a, data=None, binary=False, timeout=90):
    try:
        p = subprocess.run(["adb", *a], input=data, capture_output=True, timeout=timeout)
    except subprocess.TimeoutExpired:
        return b"" if binary else ""
    return p.stdout if binary else p.stdout.decode(errors="replace")


def sh(cmd, **k):
    return adb("shell", cmd, **k)


def check(c, name, info=""):
    global ok, bad
    print(("ok   " if c else "FAIL ") + name + ("" if c else "  " + str(info)[:900]), flush=True)
    ok, bad = ok + bool(c), bad + (not c)
    if not c:
        shot("FAIL_" + re.sub(r"\W+", "_", name)[:40])
    return c


def shot(name):
    global shots
    shots += 1
    png = adb("exec-out", "screencap", "-p", binary=True)
    with open("%s/%02d_%s.png" % (OUT, shots, name), "wb") as f:
        f.write(png)


def hits():
    t = sh("run-as %s cat files/hits.txt" % PKG)
    idle, toast, l = False, "", []
    for line in t.splitlines():
        if line.startswith("#"):
            idle = line == "#idle"
        elif line.startswith("!"):
            toast = line[1:]
        else:
            p = line.split("\t", 4)
            if len(p) == 5:
                l.append((*map(int, p[:4]), p[4]))
    return idle, toast, l


def idle(t=40):
    end = time.time() + t
    n = 0
    while time.time() < end:
        n = n + 1 if hits()[0] else 0
        if n >= 2:
            return True
        time.sleep(0.4)
    return False


def find(name, t=15):
    end = time.time() + t
    while True:
        for x, y, w, h, i in reversed(hits()[2]):
            if name in i and w > 0 and h > 0:
                return x, y, w, h
        if time.time() > end:
            return None
        time.sleep(0.4)


def tap(name, t=15, fx=0.5, fy=0.5):
    # the list of areas is only current while the app is in front
    if "MainActivity" not in top():
        time.sleep(1)
        if "MainActivity" not in top():
            start()
    if name.startswith("nav|"):  # leave threads and other pages first
        for _ in range(6):
            if find(name, 2):
                break
            back()
    undialog()
    r = find(name, 2)
    if not r and "MainActivity" not in top():
        start()  # an extra "back" left the app
    r = r or find(name, t)
    if not r:
        check(False, "tippen: " + name, [h[4] for h in hits()[2]][:14])
        return False
    for _ in range(12):  # wait until the list has stopped rolling
        time.sleep(0.4)
        r2 = find(name, 1)
        if not r2 or r2 == r:
            break
        r = r2
    sh("input tap %d %d" % (r[0] + r[2] * fx, OFF + r[1] + r[3] * fy))
    time.sleep(0.7)
    return True


def reveal(name, n=14):
    """scroll down until the area is comfortably visible"""
    for i in range(2 * n):  # down, then back up in smaller steps
        r = find(name, 1)
        if r and r[1] > H * 0.10 and r[1] + min(r[3], 200) < H * 0.86:
            time.sleep(1.5)  # still rolling?
            r = find(name, 1)
            if r and r[1] > H * 0.08 and r[1] + min(r[3], 200) < H * 0.88:
                return r
        swipe(*((0.68, 0.45) if i < n else (0.45, 0.62)), 900)
        time.sleep(1.0)
    return find(name, 1)


def toast(text, t=25):
    end = time.time() + t
    seen = set()
    while time.time() < end:
        x = hits()[1]
        seen.add(x)
        if text in x:
            return True
        time.sleep(0.25)
    print("   Meldungen:", seen)
    return False


def swipe(a, b, ms=300, x=0.5):
    sh("input swipe %d %d %d %d %d" % (W * x, H * a, W * x, H * b, ms))


def ui():
    for _ in range(4):
        sh("uiautomator dump /sdcard/ui.xml >/dev/null 2>&1")
        t = adb("exec-out", "cat", "/sdcard/ui.xml", binary=True)
        try:
            return ET.fromstring(t)
        except ET.ParseError:
            time.sleep(1)
    return ET.Element("x")


def node(text, t=20, cls=None):
    end = time.time() + t
    while True:
        # exact label first ("Anmelden" also occurs in the headline)
        nodes = sorted(ui().iter("node"), key=lambda n: n.get("text") != text)
        for n in nodes:
            s = " | ".join((n.get("text", ""), n.get("content-desc", ""), n.get("hint", ""), n.get("resource-id", "")))
            if text.lower() in s.lower() and (not cls or cls in n.get("class", "")):
                b = list(map(int, re.findall(r"-?\d+", n.get("bounds", ""))))
                if len(b) == 4 and b[2] > b[0] and b[3] > b[1]:
                    return n, (b[0] + b[2]) // 2, (b[1] + b[3]) // 2
        if time.time() > end:
            return None
        time.sleep(0.7)


def tapui(text, t=20, cls=None, must=True):
    n = node(text, t, cls)
    if not n:
        if must:
            check(False, "Systemansicht: " + text, [x.get("text") or x.get("content-desc") for x in ui().iter("node") if x.get("text") or x.get("content-desc")][:14])
        return False
    sh("input tap %d %d" % n[1:])
    time.sleep(0.7)
    return True


def typ(s):
    sh("input text '%s'" % s.replace(" ", "%s").replace("'", ""))
    time.sleep(0.4)


def say(s):
    """Types into the open form and makes sure that it arrived."""
    for _ in range(3):
        typ(s)
        n = node(s, 2, "EditText")
        if n:
            return
        print("     Text kam nicht an:", s, "| Fokus:", [x.get("text") or x.get("class") for x in ui().iter("node") if x.get("focused") == "true"])
        n = node("", 2, "EditText")
        if not n:
            return
        sh("input tap %d %d" % (n[1], n[2]))
        sh("input keyevent 123 " + "67 " * (len(s) + 2))  # away with half a word
        time.sleep(0.5)


def enter():
    """Sends the form. On a slow emulator the first key can get lost."""
    for _ in range(3):
        sh("input keyevent 66")
        time.sleep(1.5)
        if not node("", 0, "EditText"):
            return


def fill(label, value):
    if tapui(label, cls="EditText"):
        sh("input keyevent KEYCODE_MOVE_END")
        for _ in range(2):
            sh("input keyevent " + " ".join(["67"] * 30))
        typ(value)


def back():
    sh("input keyevent 4")
    time.sleep(0.8)


def mock(**kw):
    r = urllib.request.Request("http://127.0.0.1:8123/_mock", data=json.dumps(kw).encode() if kw else None, headers={"Content-Type": "application/json"})
    return json.load(urllib.request.urlopen(r))


def start():
    sh("am start -W -n %s --es hits 1" % ACT)
    time.sleep(1.5)


def alive(p=PKG):
    return sh("pidof " + p).strip() != ""


def top():
    return sh("dumpsys activity activities | grep -E 'topResumedActivity|mResumedActivity' | head -1")


def undialog():
    """Freshly booted emulators show "Pixel Launcher isn't responding" on top of the app."""
    for _ in range(4):
        if "Application Not Responding" not in sh("dumpsys window | grep -E 'mCurrentFocus|mFocusedWindow'"):
            return
        print("     fremde Systemmeldung geschlossen", flush=True)
        if not tapui("Wait", 5, must=False):
            back()
        time.sleep(2)


def config(text):
    sh("am force-stop " + PKG)
    adb("shell", "run-as %s sh -c 'cat > files/data/config.ini'" % PKG, data=text.encode())
    sh("run-as %s rm -f files/data/state.ini files/data/sessions.ini files/hits.txt" % PKG)


# ---------------------------------------------------------------- set-up
api = int(sh("getprop ro.build.version.sdk"))
sh("settings put global window_animation_scale 0; settings put global transition_animation_scale 0; settings put global animator_duration_scale 0")
sh("settings put system screen_off_timeout 1800000; settings put secure show_ime_with_hard_keyboard 0; settings put global hide_error_dialogs 1")
sh("settings put system accelerometer_rotation 0; settings put system user_rotation 0")
W, H = map(int, re.findall(r"(\d+)x(\d+)", sh("wm size"))[-1])
print("Android API", api, "Bildschirm", W, H, "Dichte", sh("wm density").strip())
if api < 30:
    OFF = round(24 * int(re.findall(r"\d+", sh("wm density"))[-1]) / 160)
srv = subprocess.Popen([sys.executable, os.path.join(here, "server.py"), "8123"])
sh("logcat -G 16M")
adb("logcat", "-c")
sh("settings put secure immersive_mode_confirmations confirmed")  # no "Viewing full screen" over the video
sh("settings put global hide_error_dialogs 1")  # "Launcher isn't responding" covers the app
print(adb("install", "-r", DEBUG, timeout=240).strip())
for _ in range(30):  # freshly booted emulators are busy with themselves for a while
    la = sh("cat /proc/loadavg").split()
    if la and float(la[0]) < 3:
        break
    time.sleep(8)
print("     Last vor dem Start:", la[:3])
start()
if not check(find("welcome|add", 60), "Start: Willkommen"):
    print(adb("logcat", "-d", "-b", "crash")[-6000:])
    print("\n".join(l for l in adb("logcat", "-d").splitlines() if "SDL" in l or "pocketfedi" in l)[-6000:])
    print("Abbruch: App startet nicht")
    srv.kill()
    sys.exit(1)
time.sleep(15)
undialog()
shot("willkommen")

# ---------------------------------------------------------------- demo
tap("welcome|demo")
idle()
check(find("post|"), "Beispiele: Feed")
shot("demo_feed")
reveal("media0|Jedes")
shot("demo_meme")
tap("media0|Jedes")
idle()
shot("bild")
sh("input tap %d %d & sleep 0.12; input tap %d %d; wait" % (W / 2, H / 2, W / 2, H / 2))
time.sleep(0.6)
shot("bild_doppeltipp")
back()
time.sleep(1.5)
if find("viewer|close", 1):
    back()
check(find("nav|feed"), "zurück aus dem Bild")
r = None
for attempt in range(2):  # a "back" still on its way resets the filter in a slow emulator
    time.sleep(2)
    tap("chip|Mastodon")
    time.sleep(1)
    r = reveal("media0|Kurzes Testvideo", 40)
    if r:
        break
    print("     Video nicht gefunden, Gesten:", *[l[6:18] + l.split("Geste:")[1][:60] for l in adb("logcat", "-d").splitlines() if "Geste: tippen" in l][-12:], sep="\n       ")
if check(r, "Video im Feed gefunden"):
    tap("media0|Kurzes Testvideo")
    time.sleep(4)
    tapui("Got it", 2, must=False)  # Android's hint about full screen
    check("PlayerActivity" in top(), "Video öffnet sich", top())
    shot("video")
    a = sh("dumpsys media.metrics 2>/dev/null | tail -3")
    check(node("abspielen", 2) is None, "Video ohne Fehlermeldung")
    for _ in range(4):
        if "PlayerActivity" in top():
            tapui("Got it", 2, must=False)
            back()
            time.sleep(1)
else:
    shot("kein_video")
tap("nav|feed")
tap("chip|Alle")
check(find("nav|menu"), "zurück aus dem Video")
if MODE == "full":
    # fast scrolling through everything
    for _ in range(12):
        swipe(0.75, 0.25, 120)
    time.sleep(1)
    for _ in range(3):  # a slow emulator can take a swipe for a tap on a picture
        if find("navbar", 2):
            break
        back()
    shot("demo_unten")
    tap("nav|feed")
    tap("chip|Lemmy")
    time.sleep(1)
    shot("demo_lemmy")
    reveal("post|Jedes")
    tap("community|memes")
    idle()
    check(find("button|"), "Community-Seite")
    shot("demo_community")
    back()
    # rotation
    sh("cmd window user-rotation lock 1 || wm set-user-rotation lock 1; settings put system user_rotation 1")
    time.sleep(4)
    shot("quer")
    n = find("navbar", 5)
    check(n and n[2] > W * 1.5, "Querformat nutzt die Breite", n)
    sh("cmd window user-rotation lock 0 || wm set-user-rotation lock 0; settings put system user_rotation 0")
    time.sleep(3)
    check(find("nav|menu"), "wieder hochkant")
tap("nav|menu")
shot("menue")
tap("row|Beispiele beenden")
check(find("welcome|add"), "Beispiele beendet")

# -------------------------------------------------------------- logins
# Chrome's first-run screens would be in the way
sh("echo 'chrome --disable-fre --no-default-browser-check --no-first-run --disable-features=TranslateUI' > /data/local/tmp/chrome-command-line; "
   "am set-debug-app --persistent com.android.chrome; pm grant com.android.chrome android.permission.POST_NOTIFICATIONS")
tap("welcome|add")
time.sleep(0.5)
shot("netzwerk")
tap("sheet|Mastodon")
check(node("Mit Mastodon anmelden"), "Anmeldeformular")
fill("Server", HOST)
shot("mastodon_formular")
tapui("Weiter zur Anmeldung")
time.sleep(5)
if node("JUST ONCE", 2):
    tapui("Chrome", 3, must=False)
    time.sleep(1)
if tapui("JUST ONCE", 2, must=False):  # Android 8 with two browsers: first pick Chrome
    time.sleep(6)
shot("browser")
for t in ("Accept & continue", "Use without an account", "No thanks", "ACCEPT & CONTINUE", "NEXT", "NO THANKS", "Got it"):
    if node("AUTORISIEREN", 1):
        break
    tapui(t, 1, must=False)
if tapui("AUTORISIEREN", 30):
    time.sleep(2)
    for t in ("pocketfedi Test", "Open", "Continue", "Just once"):
        if "MainActivity" in top():
            break
        tapui(t, 2, must=False)
check(find("chip|Mastodon", 40), "Mastodon-Anmeldung über den Browser", top())
idle()
check(find("post|Nur für Follower"), "Mastodon-Feed geladen", [h[4] for h in hits()[2]][:20])
shot("mastodon_feed")


def add(kind, values, button="Anmelden"):
    tap("nav|menu")
    tap("row|Konten verwalten")
    tap("row|Konto hinzu")
    tap("sheet|" + kind)
    for k, v in values:
        fill(k, v)
    shot(kind.lower() + "_formular")
    sh("input keyevent 111")  # hide the keyboard
    tapui(button)


add("Bluesky", [("Handle", "ich.mock"), ("App-Passwort", "app-pass"), ("Server (nur", HOST)])
check(find("chip|Bluesky", 40), "Bluesky-Anmeldung", hits()[1])
add("Lemmy", [("Server", HOST), ("Benutzername", "lemmytest"), ("Passwort", "pass wort")])
check(find("chip|Lemmy", 40), "Lemmy-Anmeldung", hits()[1])
idle()
check(find("post|Lemmy-Testbeitrag") or reveal("post|Lemmy-Testbeitrag", 3), "gemeinsamer Feed")
shot("feed_alle")
r = reveal("media0|Bild im AVIF")
time.sleep(2)
r = find("media0|Bild im AVIF", 2)
shot("avif")
check(r and r[3] > 400, "AVIF-Bild wird angezeigt", r)  # an error box would be much lower
tap("nav|feed")
tap("order")
time.sleep(0.5)
shot("reihenfolge")
tap("sheet|Top")
time.sleep(0.5)
shot("zeitraum")
tap("sheet|Letzte 24")
idle()
check(find("post|Bluesky-Hit") or find("post|Lemmy-Hit"), "Sortierung: Top", [h[4] for h in hits()[2]][:10])
shot("top")
mock(history=900)
tap("period")
tap("sheet|Letzte 7")
idle(60)
check(find("post|Wochen-Hit", 5) and not find("post|Monats-Hit", 1), "Sortierung: Top 7 Tage", [h[4] for h in hits()[2]][:10])
shot("top_woche")
tap("order")
tap("sheet|Neueste")
idle()
tap("nav|menu")
shot("menue_konten")

# ------------------------------------------------------------- writing
tap("nav|feed")
tap("nav|write")
tap("sheet|Mastodon")
check(node("Was möchtest du", cls="EditText"), "Schreib-Ansicht")
typ("Hallo Emulator")
shot("schreiben")
sh("input keyevent 111")
back()
if "ComposeActivity" in top():
    back()
check(find("nav|write"), "Schreiben abgebrochen", top())
tap("nav|write")
tap("sheet|Mastodon")
check(node("Hallo Emulator"), "Entwurf ist noch da")
if MODE == "full":
    # a photo with a GPS position goes through the system's picture picker
    pic = "gps.jpg"
    adb("push", pic, "/sdcard/Pictures/gps.jpg")
    sh("am broadcast -a android.intent.action.MEDIA_SCANNER_SCAN_FILE -d file:///sdcard/Pictures/gps.jpg; content call --method scan_volume --uri content://media --arg external_primary >/dev/null 2>&1")
    time.sleep(3)
    sh("input keyevent 111")
    tapui("+ Bild")
    time.sleep(4)
    shot("bildauswahl")
    tapui("Photo taken", 15, must=False) or tapui("Foto", 5, must=False) or tapui("gps", 5, must=False)
    time.sleep(1)
    for t in ("Add (1)", "Add", "Hinzufügen", "Done", "Select"):
        if "ComposeActivity" in top():
            break
        tapui(t, 2, must=False)
    time.sleep(3)
    if check(node("Bildbeschreibung"), "Bild ausgewählt", top()):
        tapui("Bildbeschreibung", cls="EditText")
        typ("Ein Berg")
        sh("input keyevent 111")
        shot("schreiben_bild")
tapui("Senden")
check(toast("Gesendet", 40), "Beitrag gesendet")
p = mock()["mine"]
check(p and "Hallo Emulator" in p[-1]["content"], "Beitrag am Server angekommen", p)
if MODE == "full" and p and p[-1]["media_attachments"]:
    m = mock()["media"][p[-1]["media_attachments"][0]["id"]]
    check(m["jpeg"] and not m["exif"] and m["size"] < 1000000 and m["alt"] == "Ein Berg", "Bild verkleinert, ohne Standort, mit Beschreibung", m)
idle()
tap("nav|feed")
check(find("post|Hallo Emulator"), "eigener Beitrag im Feed")
shot("gesendet")
tap("chip|Lemmy")
reveal("up|Lemmy-Test")
tap("up|Lemmy-Test")
tap("chip|Bluesky")
tap("like|Bluesky-Test")
idle()
check(len(mock()["bsky_likes"]) == 1 and "POST /api/v3/post/like" in mock()["log"], "Like und Upvote angekommen")
tap("reply|Bluesky-Test")
if node("Antwort an Tom Mock"):
    typ("Antwort vom Handy")
    tapui("Senden")
    check(toast("Gesendet", 40), "Antwort gesendet")
    check(mock()["bsky"] and mock()["bsky"][-1]["record"].get("reply"), "Antwort hängt am Beitrag")
tap("nav|search")
shot("suche_start")
tap("what|Communities")
tap("searchfield")
if node("Community, zum Beispiel memes"):
    say("test")
    enter()
idle()
check(find("account|Test-Community"), "Suche: Community", hits()[2][:8])
shot("suche_community")
tap("searchclear")
tap("what|Hashtags")
tap("searchfield")
time.sleep(1.5)
say("japan")
enter()
idle()
shot("japanisch")
tap("link|猫")
idle()
check("mastodon tag 猫のいる生活" in mock()["searches"] and find("tagfollow|Mastodon|猫のいる生活", 5), "japanischer Hashtag angetippt", mock()["searches"][-6:])
shot("japanisch_hashtag")
back()
tap("searchclear")
tap("searchfield")
time.sleep(1.5)
say("test")
enter()
idle()
check("mastodon tag test" in mock()["searches"] and "bluesky posts #test" in mock()["searches"], "Suche: Hashtag überall", mock()["searches"][-6:])
shot("suche_hashtag")
tap("where|Mastodon")
time.sleep(1)
check(find("where|Mastodon"), "Suche: nur Mastodon")
tap("tagfollow|Mastodon|test")
idle()
time.sleep(1)
check("test" in mock()["tags"], "Hashtag folgen", mock()["tags"])
shot("hashtag_gefolgt")
tap("tagfollow|Mastodon|test")
idle()
time.sleep(1)
check("test" not in mock()["tags"], "Hashtag entfolgen", mock()["tags"])
shot("suche_mastodon")
back()
# the real account first, then a search inside it
tap("nav|search")
tap("where|Alle")
tap("what|Profile")
tap("searchfield")
time.sleep(1.5)
for _ in range(12):  # the last word is still in the field
    sh("input keyevent 123 67")
say("tagesschau")
enter()
idle()
l = [h[4] for h in hits()[2] if h[4].startswith("account|")]
check(l[:2] == ["account|tagesschau", "account|Tagesschau Bot"], "Profile: das echte zuerst", l)
shot("profile_reihenfolge")
tap("where|Mastodon")
time.sleep(1)
tap("account|tagesschau")
idle()
tap("inside")
time.sleep(1.5)
if node("Stichwort"):
    say("klima")
    enter()
idle(60)
check(find("post|Meldung 10 ", 5) and find("searchon", 2), "Suche im Profil", [h[4] for h in hits()[2]][:8])
shot("suche_im_profil")
back()
# between two dates, one typed, one from the calendar
tap("inside")
time.sleep(1.5)
day = time.strftime("%d.%m.%Y", time.localtime(time.time() - 100 * 86400))
fill("Von (freiwillig)", day)
fill("Bis (freiwillig)", day)
shot("datum_formular")
if tapui("Kalender"):
    time.sleep(1.5)
    shot("datum_kalender")
    if not tapui("OK"):
        back()
    time.sleep(1)
enter()
idle(60)
check(find("post|Meldung 1", 5) and not find("post|Meldung 10 ", 0), "Suche im Profil nach Datum", [h[4] for h in hits()[2]][:8])
shot("suche_nach_datum")
back()
back()
# the list of media accounts, pasted (the web page is left alone here)
if find("searchclear", 1):
    tap("searchclear")
tap("row|Medien im")
time.sleep(1)
shot("medien_start")
tap("row|Accounts einf")
time.sleep(1.5)
say("@ben@anderswo.example @zwei@blatt.example")
enter()
idle()
check(find("listfollow|@ben@anderswo.example", 5) and find("media|language", 1), "Medienliste", [h[4] for h in hits()[2]][:8])
tap("listfollow|@zwei")
idle()
tap("listfollow|@ben")
idle()
time.sleep(1)
shot("medien_liste")
back()
tap("where|Alle")
tap("what|Communities")
if find("searchclear", 1):
    tap("searchclear")
tap("row|Zuf")
idle()
check(find("dice", 5), "Zufällige Community")
shot("zufall")
tap("dice")
idle()
check(find("dice", 5), "Zufall: noch einmal")
back()
# scrolls by itself and keeps the screen on only then
KEEP = "(dumpsys window windows; dumpsys power) | grep -c -e KEEP_SCREEN_ON -e \"SCREEN_BRIGHT_WAKE_LOCK.*WindowManager\""
tap("nav|feed")
tap("chip|Alle")
time.sleep(1)
off = sh(KEEP).strip()
tap("nav|menu")
tap("row|Einstellungen")
tap("row|Automatisch")
back()
tap("nav|feed")
time.sleep(4)
a = [h[:2] for h in hits()[2] if h[4].startswith("post|")]
on = sh(KEEP).strip()
time.sleep(3)
b = [h[:2] for h in hits()[2] if h[4].startswith("post|")]
check(a != b, "scrollt von selbst", (a[:2], b[:2]))
check(off == "0" and on != "0", "Bildschirm bleibt nur beim Scrollen an", (off, on))
shot("autoscroll")
tap("autoscroll")
time.sleep(1)
tap("nav|menu")
tap("row|Einstellungen")
tap("row|Automatisch")
back()
tap("nav|feed")
time.sleep(1)
tap("nav|feed")
tap("nav|bell")
idle()
check(find("account|Tom Mock"), "Mitteilungen")
shot("mitteilungen")
tap("nav|feed")
tap("chip|Alle")
tap("more|", 10)
shot("mehr")
tap("sheet|Link teilen")
time.sleep(2)
shot("teilen")
check(node("Teilen", 3) or node("Shar", 4) or "ChooserActivity" in top(), "Teilen-Dialog", top())
back()
find("nav|feed")

# -------------------------------- app ends, sessions expire, comes back
lg = mock()["logins"]
sh("input keyevent 3")
time.sleep(1.5)
sh("am kill " + PKG)
time.sleep(1)
sh("am force-stop " + PKG)
mock(expire_bsky=True, expire_lemmy=True)
start()
idle()
check(find("chip|Lemmy", 40) and find("chip|Mastodon"), "Konten nach dem Neustart noch da")
check(not find("error", 2), "abgelaufene Sitzungen wurden erneuert", hits()[2][:6])
l2 = mock()["logins"]
check(l2["refresh"] == lg["refresh"] + 1 and l2["bsky"] == lg["bsky"], "Bluesky ohne neues Passwort-Login erneuert", (lg, l2))
# home and back
sh("input keyevent 3")
time.sleep(2)
start()
check(find("nav|feed") and alive(), "Home und zurück")
back()
time.sleep(1)
check("MainActivity" not in top() and alive(), "Zurück-Taste schließt in den Hintergrund", top())
start()

# --------------------------------------------------- idle power, memory
time.sleep(4)
if MODE == "full":
    mem = re.search(r"TOTAL PSS:\s+(\d+)|TOTAL\s+(\d+)", sh("dumpsys meminfo " + PKG))
    if mem:
        print("     Speicher (PSS): %d MB" % (int(mem.group(1) or mem.group(2)) // 1024))

# ------------------------------------------- real public servers, read only
if MODE == "full":
    inst = None
    for h in ("mastodon.online", "troet.cafe", "social.tchncs.de", "chaos.social", "norden.social", "mstdn.social", "fosstodon.org", "mas.to", "social.vivaldi.net"):
        try:
            with urllib.request.urlopen(urllib.request.Request("https://%s/api/v1/timelines/public?local=true&limit=2" % h, headers={"User-Agent": "pocketfedi-test"}), timeout=15) as r:
                if r.status == 200 and len(json.load(r)):
                    inst = h
                    break
        except Exception as e:
            print("    ", h, e)
    print("     offener Mastodon-Server:", inst)
    c = "[bluesky]\nfeed = discover\n\n[lemmy]\ninstance = https://feddit.org\nlisting = All\nsort = Hot\n"
    if inst:
        c = "[mastodon]\ninstance = https://%s\ntimeline = local\n\n" % inst + c
    config(c)
    start()
    idle(60)
    errs = [h[4] for h in hits()[2] if h[4] == "error"]
    check(not errs, "echte Server: keine Fehler")
    shot("live_alle")
    for n in ("Mastodon", "Bluesky", "Lemmy"):
        if n == "Mastodon" and not inst:
            continue
        tap("chip|" + n)
        idle(40)
        check(find("post|", 5), "echte Beiträge: " + n)
        shot("live_" + n.lower())
        tap("post|", fy=0.12, fx=0.75)
        idle(40)
        shot("live_%s_thread" % n.lower())
        check(find("back", 5), "Thread geöffnet: " + n)
        back()
        if find("back", 1):  # the key got lost
            back()
        for _ in range(5):
            swipe(0.75, 0.3, 200)
            time.sleep(1.2)
        idle(40)
        shot("live_%s_weiter" % n.lower())
    # a real video, if one comes along (Bluesky: HLS)
    tap("chip|Bluesky")
    tap("nav|feed")
    seen = False
    for _ in range(25):
        r = find("video|", 0.5)
        if r:  # let the list come to rest, the video may still roll away
            time.sleep(2)
            r = find("video|", 0.5)
        if r and H * 0.1 < r[1] < H * 0.8:
            tap("video|")
            time.sleep(8)
            tapui("Got it", 2, must=False)
            seen = True
            shot("live_video")
            check("PlayerActivity" in top() and node("abspielen", 2) is None, "echtes Video", top())
            for _ in range(2):
                if "PlayerActivity" in top():
                    back()
            break
        swipe(0.75, 0.3, 200)
        time.sleep(1)
    print("     echtes Video gefunden:", seen)
    # best of a short period with real servers (short: few requests)
    tap("nav|feed")
    tap("order")
    tap("sheet|Top")
    tap("sheet|Letzte 6 ")
    time.sleep(0.3)
    shot("live_laden")
    idle(60)
    tap("chip|Lemmy")
    check(find("post|", 5), "echte Server: Top 6 Std. bei Lemmy")
    shot("live_top_lemmy")
    tap("chip|Bluesky")
    time.sleep(1)
    shot("live_top_bluesky")
    tap("order")
    tap("sheet|Neueste")
    idle(40)
    # the search with real servers: one community search, one hashtag, no login
    tap("nav|search")
    tap("what|Communities")
    tap("row|Beliebte")
    idle(40)
    check(find("account|", 5), "echte Suche: beliebte Communities")
    shot("live_communities")
    back()
    tap("searchfield")
    if node("Community, zum Beispiel memes"):
        say("memes")
        enter()
    idle(40)
    check(find("account|", 5), "echte Suche: Community memes")
    shot("live_suche_memes")
    if inst:
        tap("what|Hashtags")
        tap("where|Mastodon")
        idle(40)
        shot("live_suche_hashtag")  # some servers show hashtags only after a login
    tap("where|Alle")
    tap("what|Communities")
    tap("searchclear")
    tap("row|Zuf")
    idle(40)
    check(find("dice", 5) and find("post|", 15), "echte Server: zufällige Community")
    shot("live_zufall")
    back()
    tap("where|Bluesky")
    tap("what|Hashtags")
    tap("row|Zuf")
    idle(40)
    shot("live_zufall_hashtag")
    back()
    tap("where|Alle")
    tap("what|Profile")
    tap("searchfield")
    time.sleep(1.5)
    say("tagesschau")
    enter()
    idle(40)
    shot("live_tagesschau")
    tap("nav|menu")
    tap("row|Verbindungsstatus")
    shot("live_status")
    log = sh("run-as %s ls -la files/data" % PKG)

# --------------------------------------------------------- release build
rel = PKG[:-5]
print(adb("install", "-r", RELEASE, timeout=240).strip())
sh("am start -W -n %s/io.github.mr3sepz.pocketfedi.MainActivity" % rel)
time.sleep(7)
shot("release")
check(alive(rel), "Release-APK startet")
def ticks():
    f = sh("cat /proc/$(pidof %s)/stat" % rel).rsplit(")", 1)[-1].split()
    return int(f[11]) + int(f[12])


cpu = ""
try:
    t0 = ticks()
    time.sleep(10)
    load = (ticks() - t0) / 10.0  # 100 ticks per second
    check(load < 12, "Ruhe: kaum Prozessorlast", cpu)
    print("     Prozessorlast in Ruhe: %.1f %%" % load)
except (IndexError, ValueError):
    print("     Prozessorlast nicht messbar", cpu)
print(adb("install", "-r", RELEASE, timeout=240).strip())

lc = adb("logcat", "-d", timeout=120)
check("SSL connect error" not in lc and "SSL peer" not in lc, "verschlüsselte Verbindungen halten", [l[-150:] for l in lc.splitlines() if "again: " in l][:5])
crash = [l for l in lc.splitlines() if re.search(r"FATAL EXCEPTION|Fatal signal|beginning of crash|ANR in io.github.mr3sepz|pocketfedi: action", l)]
check(not crash, "keine Abstürze", "\n".join(crash[:8]))
if crash:
    print(adb("logcat", "-d", "-b", "crash")[-6000:])
with open(OUT + "/logcat.txt", "w") as f:
    f.write("\n".join(l for l in lc.splitlines() if re.search("pocketfedi|SDL|DEBUG|AndroidRuntime|libc  ", l))[-200000:])
srv.kill()
print("%d ok, %d failed" % (ok, bad))
