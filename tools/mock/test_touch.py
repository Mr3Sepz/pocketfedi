#!/usr/bin/env python3
"""Runs the phone interface headless against the mock server and checks what
really arrived there. Usage: test_touch.py BINARY BASEDIR [SHOTDIR]"""
import json, os, re, shutil, subprocess, sys, tempfile, time, urllib.request

BIN, BASE = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
SHOTS = sys.argv[3] if len(sys.argv) > 3 else tempfile.mkdtemp()
os.makedirs(SHOTS, exist_ok=True)
PORT = 8123
HOST = "http://127.0.0.1:%d" % PORT
here = os.path.dirname(os.path.abspath(__file__))
work = tempfile.mkdtemp()
for n in ("fonts", "cacert.pem", "fixtures"):
    os.symlink(os.path.join(BASE, n), os.path.join(work, n))
from_pic = os.path.join(work, "bild.jpg")
shutil.copy(next(os.path.join(r, f) for r, _, fs in os.walk(os.path.join(BASE, "fixtures")) for f in fs if f.endswith(".jpg")), from_pic)
ok = bad = 0
FIND = {"Ben": "Hallo", "Tom": "Bluesky-Test", "@testerin": "siehst du das", "Achtung": "Mein <Test"}


def check(cond, name, info=""):
    global ok, bad
    if cond:
        ok += 1
    else:
        bad += 1
        print("FAIL", name, info)


def mock(**kw):
    req = urllib.request.Request(HOST + "/_mock", data=json.dumps(kw).encode() if kw else None, headers={"Content-Type": "application/json"})
    return json.load(urllib.request.urlopen(req))


def run(name, steps, quiet=False):
    # posts outside the screen have no tappable area: bring them into view first
    steps = re.sub(r"((?:expect|tap):(?:post|link|like|save|boost|reply|more|up|author|reveal|vote|poll\d)\|)([^,]+)",
                   lambda m: ("find:" + FIND.get(m[2], m[2]) + ",wait:2," if FIND.get(m[2], m[2]) else "") + m[0], steps)
    p = subprocess.run([BIN, "--base", work, "--touch", "--headless", "--fake-system", "--size", "1080x2340@2.8", "--shots", SHOTS, "--script", steps],
                       capture_output=True, text=True, timeout=240)
    check(p.returncode == 0, name, "exit %d\n%s" % (p.returncode, "\n".join(p.stderr.splitlines()[-22:])))
    return p.stderr


srv = subprocess.Popen([sys.executable, os.path.join(here, "server.py"), str(PORT)], stdout=subprocess.DEVNULL)
time.sleep(0.8)
try:
    # ---- logins
    run("welcome + mastodon oauth start", "idle,expect:welcome|add,shot:m01_welcome,tap:welcome|add,shot:m02_network,tap:sheet|Mastodon,called:instance,form:instance=" + HOST +
        ",idle,wait:20,called:oauth/authorize,quit")
    o = open(os.path.join(work, "oauth.ini")).read()
    state = o.split("state = ")[1].split("\n")[0]
    cid = o.split("id = ")[1].split("\n")[0]
    # the browser part
    html = urllib.request.urlopen("%s/oauth/authorize?client_id=%s&state=%s&redirect_uri=pocketfedi%%3A%%2F%%2Foauth" % (HOST, cid, state)).read().decode()
    back = html.split("href='")[1].split("'")[0]
    run("oauth wrong state is refused", "idle,oauth:pocketfedi://oauth?code=x&state=falsch,idle,toast:passt nicht,expect:welcome|add")
    run("oauth return after the app was closed", "idle,oauth:" + back + ",idle,wait:30,idle,expect:chip|Mastodon,expect:post|Nur für Follower,shot:m03_feed")
    cfg = open(os.path.join(work, "config.ini")).read()
    check("name = @testerin@127.0.0.1:8123" in cfg and "token = tok" in cfg, "mastodon account saved", cfg)
    check(oct(os.stat(os.path.join(work, "config.ini")).st_mode)[-3:] == "600", "config.ini readable only by the owner")
    run("bluesky: wrong password, then right", "idle,tap:nav|menu,tap:row|Konten verwalten,tap:row|Konto hinzu,tap:sheet|Bluesky,called:app-passwords,form:handle=ich.mock;app_password=falsch;service=" + HOST +
        ",idle,wait:20,toast:App-Passwort falsch,tap:row|Konto hinzu,tap:sheet|Bluesky,form:handle=@ich.mock;app_password=app-pass;service=" + HOST + ",idle,wait:30,idle,expect:chip|Bluesky,expect:post|Bluesky-Testbeitrag")
    run("lemmy: missing data, wrong, right", "idle,tap:nav|menu,tap:row|Konten verwalten,tap:row|Konto hinzu,tap:sheet|Lemmy,form:instance=" + HOST + ";username=lemmytest,toast:Bitte Server,"
        "tap:row|Konto hinzu,tap:sheet|Lemmy,form:instance=" + HOST + ";username=lemmytest;password=x,idle,wait:20,toast:Passwort falsch,"
        "tap:row|Konto hinzu,tap:sheet|Lemmy,form:instance=" + HOST + ";username=lemmytest;password=pass wort,idle,wait:30,idle,expect:chip|Lemmy,expect:post|Lemmy-Testbeitrag,"
        "tap:nav|menu,shot:m04_menu,tap:row|Konten verwalten,shot:m05_accounts,tap:row|lemmytest,shot:m06_account")

    # ---- sessions survive a restart, expired ones are renewed
    before = mock()["logins"].copy()
    run("restart", "idle,expect:post|Bluesky-Testbeitrag,expect:post|Lemmy-Testbeitrag,gone:error")
    after = mock()["logins"]
    check(before == after, "no new login on restart", (before, after))
    mock(expire_bsky=True, expire_lemmy=True)
    run("expired sessions at start", "idle,expect:post|Bluesky-Testbeitrag,expect:post|Lemmy-Testbeitrag,gone:error")
    l = mock()["logins"]
    check(l["refresh"] == after["refresh"] + 1 and l["bsky"] == after["bsky"] and l["lemmy"] == after["lemmy"] + 1, "renewed: bluesky by refresh, lemmy by login", l)
    mock(expire_bsky_all=True)
    run("bluesky refresh token gone too", "idle,expect:post|Bluesky-Testbeitrag,gone:error")
    check(mock()["logins"]["bsky"] == l["bsky"] + 1, "bluesky logged in again")
    # expiry while running
    s = subprocess.Popen([BIN, "--base", work, "--touch", "--headless", "--fake-system", "--size", "1080x2340@2.8", "--shots", SHOTS, "--script",
                          "idle,wait:900,tap:chip|Lemmy,tap:up|Lemmy-Test,idle,wait:30,tap:chip|Bluesky,tap:like|Bluesky-Test,idle,wait:30,gone:Nicht"], stderr=subprocess.PIPE, text=True)
    time.sleep(1.0)
    mock(expire_bsky=True, expire_lemmy=True)
    s.communicate(timeout=120)
    m = mock()
    check(s.returncode == 0 and len(m["bsky_likes"]) == 1, "vote and like with a session that expired meanwhile", m["bsky_likes"])

    # ---- actions
    run("mastodon actions", "idle,tap:chip|Mastodon,tap:like|Nur für,tap:save|Nur für,tap:boost|Nur für,toast:nicht öffentlich,tap:boost|Hallo,idle,wait:20,shot:m07_actions,"
        "scroll:400,expect:poll0|Umfrage,tap:poll1|Umfrage,shot:m08_poll,tap:vote|Umfrage,idle,wait:20,gone:vote|,shot:m09_voted")
    m = mock()
    check(len(m["bookmarks"]) == 1, "bookmark arrived")
    check("POST /api/v1/polls/77/votes" in m["log"], "vote arrived")
    run("bookmarks view", "idle,tap:nav|menu,tap:row|Gespeicherte Bei,idle,expect:post|Nur für Follower,gone:post|Lemmy-Test")
    run("bluesky + lemmy bookmarks", "idle,tap:chip|Bluesky,tap:save|Bluesky-Test,tap:chip|Lemmy,tap:save|Lemmy-Test,idle,wait:20,tap:nav|menu,tap:row|Gespeicherte Bei,idle,expect:post|Lemmy-Test,expect:post|Bluesky-Test,shot:m10_saved")

    # ---- writing
    run("mastodon post with picture", "idle,tap:nav|write,shot:m11_write,tap:sheet|Mastodon,called:visibilities,compose:text=Mein <Test> & mehr #handheld;visibility=unlisted;cw=Achtung;image=" + from_pic +
        ";alt=Ein Testbild,idle,wait:60,idle,toast:Gesendet,expect:reveal|Achtung,shot:m12_posted")
    m = mock()
    p = m["mine"][-1]
    check(p["visibility"] == "unlisted" and p["spoiler_text"] == "Achtung" and p["sensitive"] and p["media_attachments"][0]["description"] == "Ein Testbild", "mastodon post content", p)
    run("reply keeps followers-only and mentions", "idle,tap:chip|Mastodon,tap:reply|Nur für,called:\"visibility\":\"private\",called:@ben@anderswo.example,compose:text=@ben@anderswo.example Antwort;visibility=private,idle,wait:60,toast:Gesendet")
    p = mock()["mine"][-1]
    check(p["visibility"] == "private" and p["in_reply_to_id"], "reply is private", p)
    # answer lost after the server took the post: retry must not double it
    mock(fail={"/api/v1/statuses": {"method": "POST", "times": 1, "after": True, "code": 0}})
    run("lost answer, retry", "idle,tap:nav|write,tap:sheet|Mastodon,compose:text=Nur einmal bitte;visibility=public,idle,wait:60,expect:sheet|Entwurf,tap:sheet|Entwurf,compose:text=Nur einmal bitte;visibility=public,idle,wait:60,toast:Gesendet")
    check(sum("Nur einmal" in x["content"] for x in mock()["mine"]) == 1, "mastodon: no double post")
    mock(fail={"/xrpc/com.atproto.repo.createRecord": {"method": "POST", "times": 1, "after": True, "code": 0}})
    run("bluesky lost answer", "idle,tap:nav|write,tap:sheet|Bluesky,compose:text=Hallo @tom.mock https://example.org/x　＃猫です。;image=" + from_pic + ";alt=Bild,idle,wait:60,toast:Gesendet,shot:m13_bsky")
    b = mock()["bsky"]
    check(len(b) == 1, "bluesky: no double post", len(b))
    kinds = [f["features"][0]["$type"].split("#")[1] for f in b[0]["record"]["facets"]]
    check(b[0]["record"]["facets"][2]["features"][0]["tag"] == "猫です", "bluesky: hashtag with wide signs", b[0]["record"]["facets"])
    check(kinds == ["mention", "link", "tag"] and b[0]["embed"]["images"][0]["alt"] == "Bild", "bluesky facets and picture", b[0])
    run("bluesky reply in thread", "idle,tap:chip|Bluesky,tap:post|Bluesky-Testbeitrag,idle,tap:reply|Bluesky-Test,compose:text=Antwort im Thread,idle,wait:60,toast:Gesendet,expect:post|Antwort im Thread,shot:m14_thread")
    check(mock()["bsky"][-1]["record"].get("reply", {}).get("root", {}).get("uri", "").endswith(tuple("0123456789")), "bluesky reply refs")
    run("lemmy post in community", "idle,tap:nav|write,tap:sheet|Lemmy,idle,tap:account|Test-Community,idle,shot:m15_community,tap:button|Neuer Beitrag,called:titleField,compose:title=Titel aus dem Test;text=Mit **Text**;sensitive=1;image=" + from_pic +
        ",idle,wait:60,toast:Gesendet,expect:Titel aus dem Test")
    m = mock()["lemmy"][-1]["post"]
    check(m["name"] == "Titel aus dem Test" and m["nsfw"] and "/pictrs/image/" in m["url"], "lemmy post", m)
    run("lemmy comment", "idle,tap:chip|Lemmy,tap:reply|Lemmy-Test,compose:text=Ein Kommentar,idle,wait:60,toast:Gesendet,tap:post|Lemmy-Test,idle,expect:post|Ein Kommentar,shot:m16_comment,"
        "tap:reply|Ein Kommentar,compose:text=Antwort auf den Kommentar,idle,wait:60,expect:post|Antwort auf den")
    c = mock()["comments"]
    check(len(c) == 2 and c[1]["comment"]["path"].count(".") == 2, "lemmy nested comment", c)

    # ---- profile, follow, delete, notifications, search, links in the text
    run("profile and follow", "idle,tap:chip|Mastodon,tap:author|Ben,idle,expect:button|Entfolgen,shot:m17_profile,tap:button|Entfolgen,idle,wait:20,expect:button|Folgen,tap:button|Folgen,idle,wait:20,"
        "expect:button|Entfolgen,tap:count|Follower,idle,expect:account|Ben Mock,back,back,expect:nav|feed")
    run("bluesky follow", "idle,tap:chip|Bluesky,tap:author|Tom,idle,tap:button|Folgen,idle,wait:20,expect:button|Entfolgen")
    check(len(mock()["bsky_follow"]) == 1, "bluesky follow arrived")
    run("mention in text opens profile", "idle,tap:chip|Mastodon,tap:link|@testerin,idle,expect:button|Gespeicherte Bei")
    run("notifications", "idle,tap:nav|bell,idle,expect:post|Hallo,expect:account|Tom Mock,shot:m18_notifications")
    def searched(name, steps, *want, never=()):
        before = len(mock()["searches"])
        run(name, steps)
        got = mock()["searches"][before:]
        check(all(w in got for w in want) and not any(g.startswith(n) for g in got for n in never), name + ": requests", got)

    OPEN = "idle,tap:nav|search,"
    searched("search everything, then narrow it down", OPEN + "shot:m19_search_home,expect:what|Communities,expect:where|Bluesky,tap:searchfield,called:\"search\",form:q=test,idle,wait:20,"
             "expect:all|Communities,expect:account|Test-Community,shot:m19_search_all,tap:what|Communities,idle,wait:20,expect:account|Test-Community,gone:post|Bluesky-Test,shot:m19_search_com,"
             "tap:what|Beiträge,idle,wait:20,tap:where|Lemmy,idle,gone:post|Bluesky-Test,tap:where|Bluesky,idle,expect:post|Bluesky-Test,shot:m19_search_bsky",
             "mastodon  test", "lemmy Communities test", "bluesky posts test", "mastodon statuses test")
    searched("hashtag on all networks", OPEN + "tap:searchfield,form:q=#handheld,idle,wait:20,expect:where|Mastodon,expect:post|Hallo,shot:m19_tag,tap:where|Mastodon,idle,gone:post|Bluesky-Test",
             "mastodon tag handheld", "bluesky posts #handheld", never=("lemmy",))
    # the last choice (hashtags, Mastodon only) is still there after a restart of the page
    searched("hashtag only on Mastodon", OPEN + "tap:what|Hashtags,tap:where|Mastodon,tap:searchfield,form:q=retro gaming,idle,wait:20,expect:post|Hallo", "mastodon tag retrogaming", never=("lemmy", "bluesky"))
    FOLLOW = OPEN + "tap:what|Hashtags,tap:where|Alle,tap:searchfield,form:q=RetroTag,idle,wait:20,"
    run("follow any hashtag", FOLLOW + "expect:tagfollow|Mastodon|RetroTag,expect:tagfollow|Bluesky|RetroTag,shot:m50_tag,tap:tagfollow|Mastodon|RetroTag,idle,wait:5,toast:Du folgst #RetroTag,tap:tagfollow|Bluesky,idle,wait:5,"
        "toast:mischt die,shot:m51_followed,tap:nav|feed,idle,wait:5,expect:post|Fremder Fund,gone:post|Alter Fund,shot:m52_feed")
    check(mock()["tags"] == ["retrotag"], "followed on the Mastodon server", mock()["tags"])
    run("followed hashtags after a restart", "idle,wait:5,find:Fremder Fund,tap:order,tap:sheet|Top,tap:sheet|Letzte 7,idle,wait:10,find:Alter Fund,tap:order,tap:sheet|Neueste,idle,"
        "tap:nav|search,tap:what|Hashtags,tap:row|Meine Hashtags,idle,wait:5,expect:tagfollow|Mastodon|retrotag,shot:m53_mine,tap:tagfollow|Bluesky,idle,wait:5,toast:entfolgt,tap:tagfollow|Mastodon,idle,wait:5,"
        "back,tap:nav|feed,idle,gone:post|Fremder Fund")
    check(mock()["tags"] == [], "unfollowed on the Mastodon server", mock()["tags"])
    run("unfollowed stays unfollowed", "idle,wait:10,gone:post|Fremder Fund")
    run("hashtag nobody suggests, from the general search", OPEN + "tap:what|Alles,tap:searchfield,form:q=gibtesnichtzz,idle,wait:20,shot:m54_all,expect:tag|gibtesnichtzz,tap:tag|gibtesnichtzz,idle,wait:20,expect:tagfollow|Mastodon|gibtesnichtzz,shot:m55_rare")
    searched("hashtags in Japanese: tapped", OPEN + "tap:what|Hashtags,tap:where|Alle,tap:searchfield,form:q=japan,idle,wait:20,shot:m56_japan,tap:link|猫,idle,wait:20,shot:m57_cat,expect:tagfollow|Mastodon|猫のいる生活,back,tap:link|写,idle,wait:20,expect:tagfollow|Bluesky|写真,back,"
             "tap:link|#K,idle,wait:20,expect:tagfollow|Mastodon|Köln", "mastodon tag 猫のいる生活", "mastodon tag 写真", "mastodon tag köln", "bluesky posts #猫のいる生活", "bluesky posts #写真")
    searched("hashtags in Japanese: typed with wide signs", OPEN + "tap:what|Alles,tap:where|Alle,tap:searchfield,form:q=　＃猫　のいる,idle,wait:20,expect:tagfollow|Mastodon|猫のいる,tap:tagfollow|Mastodon|猫のいる,idle,toast:Du folgst #猫のいる,tap:tagfollow|Bluesky|猫のいる,idle,wait:5",
             "mastodon tag 猫のいる", "bluesky posts #猫のいる")
    check(mock()["tags"] == ["猫のいる"], "Japanese hashtag followed on the server", mock()["tags"])
    run("Japanese hashtags after a restart", "idle,wait:5,tap:nav|search,tap:what|Hashtags,tap:row|Meine Hashtags,idle,wait:5,shot:m58_mine,tap:tagfollow|Bluesky|猫のいる,idle,wait:5,toast:entfolgt,tap:tagfollow|Mastodon|猫のいる,idle,wait:5")
    check(mock()["tags"] == [], "and unfollowed", mock()["tags"])
    searched("Lemmy has no hashtags", OPEN + "tap:what|Hashtags,tap:where|Lemmy,toast:Lemmy hat keine Hashtags,tap:what|Communities,tap:where|Mastodon,toast:nur bei Lemmy")
    searched("community by name", OPEN + "tap:searchfield,form:q=!testcom@example.org,idle,wait:20,expect:account|Test-Community,tap:account|Test-Community,idle,expect:post|Lemmy-Test,back,expect:searchfield",
             "lemmy resolve !testcom@example.org", "lemmy Communities testcom", never=("mastodon", "bluesky"))
    searched("community like a subreddit", OPEN + "tap:searchfield,form:q=r/testcom,idle,wait:20,expect:account|Test-Community", "lemmy Communities testcom", never=("mastodon", "bluesky"))
    searched("profile", OPEN + "tap:searchfield,form:q=@ben,idle,wait:20,expect:account|Ben Mock,expect:account|Tom Mock,shot:m19_people,tap:where|Mastodon,idle,gone:account|Tom Mock,tap:account|Ben Mock,idle,expect:button|Entfolgen",
             "mastodon accounts @ben", "bluesky accounts ben", "lemmy Users ben")
    searched("popular communities and hashtags", OPEN + "tap:what|Communities,tap:row|Meine Communities,idle,expect:account|Test-Community,back,tap:row|Beliebte,idle,expect:account|Test-Community,back,"
             "tap:what|Hashtags,tap:row|Angesagte,idle,wait:20,shot:m19_trends", "lemmy list Subscribed", "lemmy list All")
    searched("recent searches", OPEN + "tap:what|Communities,tap:row|!testcom,idle,wait:20,expect:account|Test-Community,tap:searchclear,expect:row|!testcom", "lemmy Communities testcom")
    searched("nothing found", OPEN + "tap:what|Profile,tap:where|Lemmy,tap:searchfield,form:q=gibtesnicht,idle,wait:20,shot:m19_nothing", "lemmy Users gibtesnicht", never=("mastodon", "bluesky"))
    n = len(mock()["mine"])
    run("delete own post", "idle,tap:chip|Mastodon,tap:more|Nur einmal,shot:m20_sheet,tap:sheet|Löschen,expect:sheet|Abbrechen,tap:sheet|Löschen,idle,wait:20,toast:Gelöscht,gone:post|Nur einmal")
    check(len(mock()["mine"]) == n - 1, "post deleted on the server")

    # ---- AVIF, order of the feed
    err = run("avif picture", "idle,find:Bild im AVIF,wait:3,expect:media0|Bild im AVIF,idle,shot:m23_avif")
    check("AVIF" not in err, "avif decoded", err[-500:])
    # ---- order of search results
    searched("search posts: newest, top of a period, discussed", OPEN + "tap:what|Beiträge,tap:where|Alle,expect:how|Top,tap:searchfield,form:q=sortier,idle,wait:20,shot:m60_new,"
             "tap:how|Top,shot:m61_period,tap:sheet|Letzte 7,idle,wait:20,idle,found:Sortier-Wochenhit,gone:post|Sortier-Monatshit,shot:m62_top,tap:how|Viel,tap:sheet|Letzte 7,idle,wait:20,idle,found:Sortier-Streit,"
             "tap:how|Top,tap:sheet|Letzte 30,idle,wait:20,idle,found:Sortier-Monatshit,tap:how|Neueste,idle,wait:5,found:Sortier 0",
             "bluesky sort top since", "lemmy sort TopWeek", "lemmy sort TopMonth", "lemmy sort New")
    searched("hashtag: top of a week, reads back by itself", OPEN + "tap:what|Hashtags,tap:where|Mastodon,tap:searchfield,form:q=sortier,idle,wait:20,tap:how|Top,tap:sheet|Letzte 7,idle,wait:60,idle,"
             "find:Sortier-Wochenhit,gone:post|Sortier-Monatshit,shot:m63_tagtop,tap:how|Top,tap:sheet|Letzte 30,idle,wait:60,idle,find:Sortier-Monatshit,shot:m64_tagmonth", never=("lemmy", "bluesky"))
    pages = mock()["searches"].count("mastodon tag sortier")
    check(pages <= 1 + 6 + 10, "not more than 10 pages per search", pages)
    run("order of the search survives a restart", OPEN + "tap:what|Hashtags,expect:how|Top,shot:m65_kept,tap:how|Neueste,tap:what|Alles,gone:how|Top,tap:where|Alle")
    # ---- between two dates
    day = lambda n, f="%d.%m.%Y": time.strftime(f, time.localtime(time.time() - n * 86400))
    searched("hashtag between two dates", OPEN + "tap:what|Hashtags,tap:where|Alle,tap:searchfield,form:q=sortier,idle,wait:20,tap:how|Top,tap:sheet|Von,form:from=" + day(12) + ";to=" + day(10) +
             ",idle,wait:40,idle,found:Sortier-Monatshit,gone:post|Sortier-Wochenhit,shot:m83_tag,tap:how|Neueste", "jump to a date", "bluesky sort top since")
    searched("profile between two dates, with and without a word", OPEN + "tap:what|Profile,tap:where|Mastodon,tap:searchfield,form:q=tagesschau,idle,wait:20,tap:account|tagesschau,idle,wait:20,tap:inside,"
             "form:q=;from=" + day(101) + ";to=" + day(99) + ",idle,wait:30,idle,expect:post|Meldung 1,gone:post|Meldung 10 ,shot:m84_inside,back,tap:inside,form:q=klima;from=" + day(101) + ";to=" + day(99) +
             ",idle,wait:30,idle,found:Meldung 1200,back,tap:inside,form:q=klima;from=" + day(60) + ";to=" + day(50) + ",idle,wait:30,idle,gone:post|", "jump to a date")
    # ---- the real account first
    run("profiles: the real one first, empty ones last", OPEN + "tap:what|Profile,tap:searchfield,form:q=tagesschau,idle,wait:20,shot:m71_people,top:tagesschau@ard.example|Tagesschau Bot|||,"
        "tap:what|Alles,idle,wait:20,top:tagesschau@ard.example|Tagesschau Bot||,shot:m72_people_all")
    # ---- search inside an account
    was = mock()["searches"].count("mastodon posts of tagesschau")
    searched("search inside a Mastodon account", OPEN + "tap:what|Profile,tap:where|Mastodon,tap:searchfield,form:q=tagesschau,idle,wait:20,tap:account|tagesschau,idle,wait:20,shot:m73_profile,tap:inside,called:\"search\","
             "form:q=klima öster,idle,wait:60,idle,expect:post|Meldung 10 ,gone:post|Meldung 1200,expect:searchon,shot:m74_inside,tap:searchon,idle,wait:60,idle,expect:post|Meldung 1200,gone:searchon,back,expect:inside")
    n = mock()["searches"].count("mastodon posts of tagesschau") - was
    check(n <= 1 + 25 + 15 + 2, "pages read", n)
    searched("search inside Bluesky and Lemmy", OPEN + "tap:what|Profile,tap:where|Bluesky,tap:searchfield,form:q=@tom,idle,wait:20,tap:account|Tom,idle,tap:inside,form:q=test,idle,wait:20,expect:post|Bluesky-Test,back,back,"
             "tap:where|Alle,tap:what|Communities,tap:searchfield,form:q=testcom,idle,wait:20,tap:account|Test-Com,idle,tap:inside,form:q=lemmy,idle,wait:20", "bluesky inside did:plc:tom test", "lemmy inside community_id lemmy")
    # ---- the list of media accounts: loaded by hand, once, kept
    with open(os.path.join(work, "config.ini"), "a") as f:
        f.write("\n[media]\nlist_url = %s/fediverse/overview.html\n" % HOST)
    mock(medialist="broken")
    searched("media list: page not readable, then pasted", OPEN + "tap:what|Profile,shot:m85_home,tap:row|Medien im,shot:m86_empty,tap:row|Liste laden,idle,wait:10,toast:anders aufgebaut,tap:row|Liste laden,toast:warte eine Minute,"
             "tap:row|Accounts einf,form:list=nichts,toast:keinen Account,tap:row|Accounts einf,form:list=Handle \"@ben@anderswo.example\" \"@zwei@blatt.example\",idle,toast:2 Accounts,expect:account|ben,expect:account|zwei,expect:media|language",
             "media page", never=("media data",))
    os.remove(os.path.join(work, "media_list.json"))
    mock(medialist="ok")
    searched("media list: load, language, search, follow, profile", OPEN + "tap:what|Alles,tap:row|Medien im,tap:row|Liste laden,idle,wait:10,idle,toast:1303 Medien,top:Ben Zeitung|Tagblatt 1||,gone:account|The Mock,shot:m87_list,"
             "tap:media|language,shot:m88_lang,tap:sheet|Alle,top:The Mock Times|Ben Zeitung|,tap:media|language,tap:sheet|Deutsch,tap:media|search,form:q=eingeschl,idle,expect:account|Eingeschlafenes,gone:account|Ben,shot:m89_search,"
             "tap:media|search,form:q=,idle,tap:listfollow|@ben@,idle,toast:Du folgst,expect:listfollow|@ben@,tap:account|Ben Zeitung,idle,wait:10,expect:button|Entfolgen,back,tap:listfollow|@ben@,idle,toast:Entfolgt,scroll:30000,wait:5,shot:m90_far",
             "media page", "media data", "mastodon accounts ben@anderswo.example")
    mock(clear_log=True)
    searched("media list: kept after a restart, once a day", OPEN + "tap:what|Alles,tap:row|Medien im,idle,top:Ben Zeitung|,tap:media|list,shot:m91_menu,tap:sheet|Neu von,toast:erst von heute", never=("media",))
    # ---- random
    searched("random community, again, back", OPEN + "tap:what|Communities,shot:m66_home,tap:row|Zufällige,idle,wait:20,expect:dice,expect:post|,expect:biomore,shot:m67_random,tap:biomore,gone:post|,shot:m67_open,tap:dice,idle,wait:20,expect:dice,back,expect:searchfield,tap:roll,idle,wait:20,expect:dice",
             "lemmy random", never=("mastodon", "bluesky"))
    searched("random hashtag of each network", OPEN + "tap:what|Alles,tap:where|Bluesky,tap:roll,idle,wait:20,expect:tagfollow|Bluesky|wuerfel,shot:m68_randomtag,back,tap:where|Mastodon,tap:roll,idle,wait:20,expect:dice,"
             "back,tap:where|Alle,tap:row|Überrasch,idle,wait:20,expect:dice", "bluesky popular feed", "mastodon trends")
    # ---- automatic scrolling
    run("scrolls by itself, a finger and the button stop it", "idle,tap:nav|menu,tap:row|Einstellungen,tap:row|Automatisch,tap:plus|Tempo,shot:m69_settings,back,tap:nav|feed,wait:200,mark,wait:60,moved,shot:m70_auto,tap:autoscroll,wait:5,mark,wait:200,still,"
        "tap:autoscroll,wait:5,mark,wait:60,moved,tap:more|,wait:5,mark,wait:200,still,back,mark,wait:20,still,wait:200,moved")
    run("automatic scrolling after a restart, then off", "idle,wait:250,mark,wait:60,moved,tap:nav|menu,tap:row|Einstellungen,tap:row|Automatisch,gone:plus|Tempo,back,tap:nav|feed,wait:200,mark,wait:100,still,gone:autoscroll")

    TOP, TALK = "tap:order,tap:sheet|Top,", "tap:order,tap:sheet|Viel,"
    run("order: hot, top, discussed, mixed", "idle,tap:order,shot:m24_order,tap:sheet|Top,shot:m24_period,tap:sheet|Letzte 24,idle,wait:30,idle,expect:period,first:von heute,find:Mastodon-Hit,wait:3,above:5,shot:m25_top,"
        + TALK + "tap:sheet|Letzte 24,idle,wait:10,first:Lemmy-Streit,tap:order,tap:sheet|Gemischt,idle,wait:3,mixed:3,shot:m26_mix,tap:order,tap:sheet|Angesagt,idle,wait:3,shot:m27_hot,first:von heute")
    run("order survives a restart, reading place stays while loading", "idle,expect:order,first:von heute,scroll:1500,wait:3,keep,scroll:1,idle,wait:250,idle,kept,tap:order,tap:sheet|Neueste,idle,gone:sheet")
    ini = open(os.path.join(work, "settings.ini")).read()
    check("order = 0" in ini, "order saved", ini)

    # ---- best of a period
    mock(history=900, clear_log=True)
    run("top of 7 days", "idle," + TOP + "tap:sheet|Letzte 7,idle,wait:10,idle,first:Hit,expect:post|Wochen-Hit,gone:post|Monats-Hit,shot:m40_week")
    log = [x for x in mock()["log"] if "timelines/home" in x]
    check(8 <= len(log) <= 12, "a week needs few requests", len(log))
    check("lemmy top TopWeek" in mock()["searches"], "Lemmy ranks on the server", mock()["searches"])
    mock(clear_log=True)
    run("top of 30 days, period chip, back without loading", "idle,expect:period,tap:period,shot:m41_periods,tap:sheet|Letzte 30,idle,wait:10,idle,expect:post|Monats-Hit,shot:m42_month,tap:period,tap:sheet|Letzte 7,"
        "expect:post|Wochen-Hit,gone:post|Monats-Hit,tap:order,tap:sheet|Neueste,idle,wait:5,gone:period,gone:post|Wochen-Hit,tap:period?" .replace(",tap:period?", ""))
    log = [x for x in mock()["log"] if "timelines/home" in x]
    check(len(log) <= 12 + 20 + 1, "never more than 20 pages per account", len(log))
    searched("feed: top between two dates", "idle," + TOP + "shot:m80_menu,tap:sheet|Von,called:\"from\",form:from=" + day(13) + ";to=" + day(11) + ",idle,wait:20,idle,expect:post|Monats-Hit,gone:post|Wochen-Hit,shot:m81_range,"
             "tap:period,tap:sheet|✓ Von,form:from=" + day(3, "%d%m%Y") + ";to=" + day(5, "%Y-%m-%d") + ",idle,wait:20,idle,expect:post|Wochen-Hit,gone:post|Monats-Hit", "jump to a date")
    run("dates survive a restart, unreadable and empty ones", "idle,wait:10,idle,expect:post|Wochen-Hit,gone:post|Monats-Hit,tap:period,tap:sheet|✓ Von,form:from=31.02.2026;to=,toast:nicht lesen,tap:period,tap:sheet|✓ Von,form:from=;to=,toast:nicht lesen,"
        "tap:period,tap:sheet|✓ Von,form:from=10.05.2012;to=14.05.2012,idle,wait:10,idle,shot:m82_2012,gone:post|,tap:order,tap:sheet|Neueste,idle,expect:post|")
    run("likes follow into the other order", "idle,tap:chip|Lemmy," + TOP + "tap:sheet|Letzte 24,idle,wait:5,tap:up|Lemmy-Hit von heute,idle,tap:order,tap:sheet|Neueste,idle,wait:5,shot:m43_liked,tap:chip|Alle")
    run("empty period", "idle,tap:chip|Lemmy," + TOP + "tap:sheet|Letzte 6 ,idle,wait:5,shot:m44_six,tap:order,tap:sheet|Neueste,idle")
    run("change while loading", "wait:2," + TOP + "tap:sheet|Letzte 30,wait:6,tap:period,tap:sheet|Letzte 24,wait:4,tap:order,tap:sheet|Neueste,idle,wait:5,expect:post|,tap:order,tap:sheet|Top,tap:sheet|Letzte 30,idle,wait:5,idle,expect:post|Monats-Hit,tap:chip|Mastodon,idle,scroll:200000,wait:3,scroll:200000,wait:3,scroll:200000,wait:3,shot:m45_end,tap:order,tap:sheet|Neueste,idle")
    mock(slow=1.5)
    run("loading screens", "wait:30,shot:m46_loading,wait:20,idle," + TOP + "tap:sheet|Letzte 30,wait:200,shot:m47_deep,tap:order,tap:sheet|Neueste,tap:nav|search,tap:what|Communities,tap:searchfield,form:q=test,wait:10,shot:m48_search,idle")
    mock(slow=0)

    # ---- trouble
    # ---- connections that break off
    import shutil
    for d in os.listdir(work):
        if "cache" in d and os.path.isdir(os.path.join(work, d)):
            shutil.rmtree(os.path.join(work, d))
    mock(clear_log=True, fail={"/api/v1/timelines/home": {"times": 2, "after": True, "code": 0}, "/files/avif.avif": {"times": 2, "after": True, "code": 0}})
    e = run("lost connections are tried again", "idle,wait:60,idle,tap:chip|Lemmy,idle,wait:60,expect:post|Bild im AVIF,wait:200,idle,shot:m92_again")
    check(e.count("again: ") >= 4 and "image http" not in e and "0 B" not in e.split("images: ")[-1][:6], "picture arrives in the end", e[-800:])
    mock(fail={"/files/avif.avif": {"times": 3, "after": True, "code": 0}})
    for d in os.listdir(work):
        if "cache" in d and os.path.isdir(os.path.join(work, d)):
            shutil.rmtree(os.path.join(work, d))
    e = run("a picture that failed comes back on a tap", "idle,wait:60,idle,tap:chip|Lemmy,idle,wait:60,expect:post|Bild im AVIF,wait:300,idle,shot:m93_failed,tap:media0|Bild im AVIF,idle,wait:60,shot:m94_viewer,back,wait:60,idle,shot:m95_back")
    check("Verbindung unterbrochen" in e, "three losses are shown", e[-800:])
    mock(fail={"/api/v1/timelines/home": {"times": 1, "code": 429}})
    run("429 pauses this account only", "idle,expect:error,expect:post|Lemmy-Test,shot:m21_error,tap:error,expect:row|Mastodon,shot:m22_status")
    mock(clear_log=True)
    run("long scrolling stays polite", "idle," + "scroll:3000,wait:5," * 60 + "idle")
    calls = [x for x in mock()["log"] if x.startswith("GET /api/v1/timelines")]
    check(1 < len(calls) <= 6, "few timeline requests", len(calls))
    mock(revoke_mastodon=True)
    run("revoked token: clear message, others work", "idle,expect:error,expect:post|Bluesky-Test")
    err = run("remove account", "idle,tap:nav|menu,tap:row|Konten verwalten,tap:row|@testerin,tap:row|Konto entfernen,tap:sheet|Entfernen,idle,gone:chip|Mastodon,gone:error")
    check("testerin" not in open(os.path.join(work, "config.ini")).read(), "account removed from config")
    se = open(os.path.join(work, "sessions.ini")).read()
    check("[mastodon" not in se, "session removed", se.count("["))
    run("change lemmy feed", "idle,tap:nav|menu,tap:row|Konten verwalten,tap:row|lemmytest,tap:row|Feed,tap:Alle,idle,expect:row|Feed,back,back,back,expect:nav|feed")
    check("listing = All" in open(os.path.join(work, "config.ini")).read(), "listing saved")
finally:
    srv.kill()
print("%d ok, %d failed" % (ok, bad))
shutil.rmtree(work)
sys.exit(bad > 0)
