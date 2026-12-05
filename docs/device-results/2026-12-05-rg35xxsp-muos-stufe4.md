# pocketfedi Stufe 4 — Gerätetest Anbernic RG35XX SP (muOS)

- **Datum:** 2026-12-05
- **Testkit:** Stufe 4 aus `Anbernic SP/pocketfedi/test Stufe 4` (dist/ fertig gebaut, aarch64); keine Neubauten, keine Codeänderungen
- **Gerät:** Anbernic RG35XX SP, Hostname `muos-832412`
- **IP beim Test:** 192.168.178.86
- **Host-System:** Linux 7.0.0-44-generic (x86_64), `erik-ThinkPad-L13-Yoga-Gen-4`
- **Zugang:** SSH als `root`; der vorhandene Schlüssel `~/.ssh/id_ed25519_device` war auf diesem Gerät **nicht** autorisiert, daher Anmeldung über den muOS-Standardzugang mit einem askpass-Wrapper (Passwort wird hier nicht dokumentiert)
- **Testablauf:** `sh scripts/device.sh 192.168.178.86 all` (deploy, probe, selftest, net, demo mit 38 Screenshots), danach `video`, `live` (nur lesend, 10 Screenshots), `run --demo --fullscreen --frames 3000` mit Speichermessung sowie gezielte Zusatzläufe für letzte Position, Bild-Cache, Menü und Filter
- **Wichtig:** Es wurde nichts geliked, geboostet, gevotet oder gepostet. Die Aktionen im Demo-Lauf betreffen ausschließlich lokale Fixture-Daten; der Live-Lauf war rein lesend.

## Tabelle „System“ (aus probe)

| Punkt | Wert |
|---|---|
| Firmware | MustardOS `2606.0 (ANDROMEDA)` (ID `muos`) |
| Kernel | `Linux muos-832412 4.9.170 #11 SMP PREEMPT Wed Dec 24 23:14:11 CST 2025 aarch64 muOS/2 NeXT` |
| Laufzeit | `up 1:44` um 20:52 UTC; Probe um 19:27 UTC, also ca. 19 min nach dem Boot |
| Ports-Ordner | `/mnt/sdcard/ports` (Spiel: `/mnt/sdcard/ports/pocketfedi`) |
| Startskripte | `/mnt/sdcard/ROMS/Ports` |
| SDL | `libSDL2-2.0.so.0.2800.5` (SDL 2.0.28), dazu SDL2_image 2.0.8, SDL2_ttf 2.0.22, SDL2_mixer 2.0.6, SDL2_net 2.0.2, SDL2_gfx 1.0.0 |
| RAM | 973 MB gesamt, 165 MB belegt, 789 MB verfügbar, kein Swap |
| Uhrzeit (Gerät, UTC) | `Sat Dec  5 19:27:43 UTC 2026` |
| Uhrzeit (Host, UTC) | 19:52:56 (Nachmessung), Gerät 19:52:56 → **0 s Abweichung**; Statusseite zeigt „Uhr +0s“ |
| Netzwerk | `wlan0` 192.168.178.86/24 (DHCP), Loopback 127.0.0.1 |
| DNS | 192.168.178.1 |
| SD-Karte | 116,5 GB, 50,8 GB frei (20:44 UTC) |
| Akku / Temperatur | 59 % entladend; Thermal Zone 46,15 °C |
| CPU-Takt während der SSH-Läufe | Governor `powersave`, alle vier Kerne bei 288 MHz (Maximum 1.800 MHz) — siehe Abweichung 3 |

## Abschnitt „--- video“ aus probe (wörtlich)

Das Skript gibt den Abschnitt wörtlich so aus:

```
--- video (for a later stage)
libavcodec.so
libavcodec.so.58
libavcodec.so.58.134.100
libavformat.so
libavformat.so.58
libavformat.so.58.76.100
libmpv.so
libmpv.so.2
libmpv.so.2.0.0
libswscale.so
libswscale.so.5
libswscale.so.5.9.100
/usr/bin/ffmpeg
/usr/bin/ffplay
/usr/bin/mpv
/dev/cedar_dev
150 cedar_dev
```

## Tabelle „Läufe“

| Schritt | Exit-Code | Bemerkung |
|---|---|---|
| deploy | 0 | Build kopiert; `config.ini` (481 Bytes, unverändert, nicht gelesen) und `settings.ini` blieben erhalten |
| probe | 0 | siehe Systemtabelle und Video-Abschnitt |
| selftest | 0 | `75 ok, 0 failed` |
| net | 0 | alle drei URLs `status 200` |
| demo | 0 | `exit code 0`, **38 Screenshots** (01–38), `posts: 30` |
| video | 0 (Skript) | Decode-Messungen und HTTPS-Stream ok; die drei Bildschirm-Wiedergaben enden mit `exit 2` wegen Audio-Initialisierung (siehe Video) |
| live | 0 | `exit code 0`, 10 Screenshots, 58 Beiträge aus zwei Quellen, nur lesend |
| run `--demo --frames 3000` | 0 | `exit code 0`, Speichermessung, 30 Beiträge |
| Zusatzläufe (Menü, Filter, Position, Cache) | 0 | gezielte Screenshots, siehe unten; keine Hänger, `/tmp/safe_quit` nicht nötig |

## selftest (wörtlich)

```
config [mastodon]: aktiv
config [mastodon 2]: aktiv
config [lemmy:alt]: nicht aktiv - enabled = false
config [pixelfed]: nicht aktiv - Abschnitt fehlt
config [bluesky]: nicht aktiv - Abschnitt fehlt
75 ok, 0 failed
```

Die `config`-Zeilen sind **synthetische Selbsttest-Abschnitte** (u. a. `[mastodon 2]`, `[lemmy:alt]`) und nicht die Gerätekonfiguration.

## net (wörtlich, so im Log)

```
== https://mastodon.social/api/v1/instance
status 200, 23327 bytes
{"uri":"mastodon.social","title":"Mastodon.social","short_description":"The original server of Mastodon, operated by Mastodon GmbH for the common good.\r\n\r\n","description":"","email":"staff@mastodon.social","version":"5.0.0","urls":{"streaming_api":"wss://streaming.mastodon.social"},"stats":{"use

== https://public.api.bsky.app/xrpc/_health
status 200, 54 bytes
{"version":"7d01142036198f6b236b93837f409c822b59550d"}

== https://lemmy.world/api/v3/site
status 200, 28122 bytes
{"site_view":{"site":{"id":1,"name":"Lemmy.World","sidebar":"The World's Internet Frontpage  \nLemmy.World is a general-purpose Lemmy instance of various topics, for the entire world to use.\n\nBe polite and follow the rules ⚖  \nhttps://lemmy.world/tos\n\n## Get started\nSee the [Get St
```

Alle drei Ziele **status 200**.

## demo (Renderer und Log)

```
renderer: opengles2, output 640x480, max texture 8192x8192
config [mastodon]: aktiv
config [mastodon 2]: aktiv
config [pixelfed]: aktiv
config [bluesky]: aktiv
config [lemmy]: aktiv
Quelle: Mastodon mastodon [mastodon]
Quelle: Mastodon Zweitkonto [mastodon 2]
Quelle: Pixelfed pixelfed [pixelfed]
Quelle: Bluesky eva.bsky.social [bluesky]
Quelle: Lemmy demo@lemmy [lemmy]
Bild-Cache: 0 Dateien, 0.0 MB (Limit 200 MB)
Mastodon (mastodon): 11 Beiträge geladen
Mastodon (Zweitkonto): 2 Beiträge geladen
Pixelfed (pixelfed): 2 Beiträge geladen
Bluesky (eva.bsky.social): 8 Beiträge geladen
Lemmy (demo@lemmy): 7 Beiträge geladen
posts: 30, glyphs: 882, images: 35.2 MB
exit code 0
```

Alle fünf Demo-Quellen (inkl. Zweitkonto) laden; der Feed ist zeitlich gemischt.

## Video

**ffmpeg:** `ffmpeg version 4.4.4` (Buildroot). `--hwaccels` ist **leer**. Decoder vorhanden: `h264`, `hevc`, `vp8`, `vp9`, `av1`, `libvpx`, `libvpx-vp9`, `aac`, `mp3`, `opus`; dazu `*_v4l2m2m`-Wrapper (h264, mpeg1/2/4, vc1, vp8). Protokolle: `https`, `hls`, `tls`, `crypto`.

**Software-Decode** (15-s-Clips, 4 Threads, `-f null`, gemessen bei 288 MHz):

| Clip | Auflösung | rtime | Faktor Realtime | maxrss |
|---|---|---|---|---|
| clip360 | 640×360 | 3,670 s | ≈ 4,1× | 25 704 kB |
| clip480 | 854×480 | 6,229 s | ≈ 2,4× | 30 036 kB |
| clip720 | 1280×720 | 12,265 s | ≈ 1,22× | 43 140 kB |

**mpv:** `mpv 0.35.1` (Buildroot, `--enable-sdl2`, `--disable-drm`, kein EGL-DRM, kein VAAPI). Video-Outputs: `libmpv`, `gpu`, `sdl`, `null`, `image`, `tct`. Audio-Outputs: `alsa`, `sdl`, `null`, `pcm`. hwdec-Werte: `v4l2m2m-copy` (h264/h263/mpeg*/vc1/vp8), `auto`, `no`, `auto-safe`, `auto-copy`.

**Hardware-Dekodierung:** Bei `--hwdec=auto` wählt mpv `h264_v4l2m2m-v4l2m2m-copy`, meldet „Using underlying hw-decoder 'h264_v4l2m2m'“, scheitert dann aber mit `DR failed - disabling` und fällt auf Software zurück. Es gibt weiterhin nur `/dev/cedar_dev`, keine `/dev/video*`-Knoten. Die Messung mit `hwdec=no` und `hwdec=auto` ist identisch (480p 7 s, 720p 12–13 s für 15 s Video).

**Wiedergabe auf dem Bildschirm** (je 5 s, `--hwdec=auto`, Logauswertung):

| Clip | Ergebnis | Beobachtung |
|---|---|---|
| clip360 | Bild läuft, `exit 2` | `VO: [sdl] 640x360 yuv420p`, opengles2; Timecode erreicht 5 s; am Ende Audiofehler |
| clip480 | Bild läuft, `exit 2` | dito, 480p wird auf 640×480 skaliert |
| clip720 | Bild läuft, `exit 2` | dito, 720p skaliert, keine sichtbaren Aussetzer im Log; nach 5 s beendet |

mpv beendet die drei Einzelaufrufe mit `exit 2`, weil die Audioausgabe nicht initialisiert werden kann (`ALSA: Couldn't open audio device: Host is down` → `finished playback, audio output initialization failed (reason 4)`). Das Bild lief bis zum Ende; die App selbst ignoriert diesen Fehler und spielt weiter (siehe Demo 29–35).

**HTTPS-Stream:** `mpv --vo=null` mit einer entfernten MP4-URL lief durch (5 s Video, exit 0, keine Fehlermeldung). Netzwerk-Streaming über TLS funktioniert.

**In-App-Wiedergabe (Demo):** MP4 (Mastodon), GIF-Schleife, Bluesky-HLS und Lemmy-MP4 wurden geladen und abgespielt; Einzelheiten in der Screenshot-Tabelle (28–35). Die App zeigt bei fehlendem Audiogerät unten „kein Ton“ (im SSH-Lauf); Ton selbst ist über SSH nicht prüfbar (Handtest).

**Einordnung:** Software-Decode reicht bei 288 MHz für 480p gut und für 720p knapp (1,22× Realtime); aus dem Ports-Menü ist der Takt vermutlich höher. Hardware über Cedar ist mit diesem mpv/ffmpeg-Build nicht erreichbar. Ton bleibt der offene Punkt.

## live (echtes Konto, zwei Quellen, nur lesend)

```
renderer: opengles2, output 640x480, max texture 8192x8192
config [mastodon]: aktiv
config [pixelfed]: nicht aktiv - enabled = false
config [bluesky]: aktiv
config [lemmy]: nicht aktiv - enabled = false
Quelle: Mastodon mastodon.social [mastodon]
Quelle: Bluesky mr3sepz.bsky.social [bluesky]
Bild-Cache: 0 Dateien, 0.0 MB (Limit 200 MB)
Mastodon (mastodon.social): 30 Beiträge geladen
Bluesky (mr3sepz.bsky.social): 28 Beiträge geladen
posts: 58, glyphs: 652, images: 3.7 MB
exit code 0
```

Die Live-Konfiguration hat nur Mastodon und Bluesky aktiv; Pixelfed und Lemmy sind vorhanden, aber `enabled = false`. Es wurde nichts geliked, geboostet oder gepostet.

## Tabelle „Screenshots“ (demo, 01–38)

| Nr. | Name | Wie erwartet? | Auffälligkeit |
|---|---|---|---|
| 01 | 01_feed | ja | gemischter Feed, fünf Quellen, Link-Vorschau, Schrift 19 (per `--font-size 19`) |
| 02 | 02_meme | ja | Lemmy-Meme in voller Breite |
| 03 | 03_thread | ja | Thread mit Bild in voller Breite |
| 04 | 04_comments | ja | Lemmy-Kommentarbaum, zwei Ebenen eingerückt |
| 05 | 05_viewer | ja | Vollbild-Betrachter, `1/1 · 900×760`, SELECT Alt-Text |
| 06 | 06_grid | ja | 2×2-Raster mit „ALT“-Kennzeichnung |
| 07 | 07_comic | ja | „▼ langes Bild · X“ oben rechts sichtbar |
| 08 | 08_comic_viewer | ja | Comic in voller Breite, `1/1 · 720×2600` |
| 09 | 09_pan | ja | weiter unten im langen Comic, Text bleibt lesbar |
| 10 | 10_fit | ja | ganzer Comic schmal und zentriert |
| 11 | 11_bsky_thread | ja | Bluesky-Thread mit zwei Antworten |
| 12 | 12_quote | teilweise | im Screenshot nur das Bild sichtbar; der zitierte Beitrag liegt darunter außerhalb des Viewports (bekannt) |
| 13 | 13_webp | ja | WebP-Meme farbig und korrekt |
| 14 | 14_cw | ja | Lemmy-Markdown: fett, kursiv, durchgestrichen, Zitat, Liste, Link, Code, Spoiler-Block |
| 15 | 15_unicode | ja | Japanisch/Griechisch/Kyrillisch und Emojis; Flaggen, ZWJ, Hautfarben, Keycaps korrekt |
| 16 | 16_filter | ja | „pocketfedi · Mastodon“, Filter-Pille unten |
| 17 | 17_menu | ja | Menü: Neu laden, Suchen, Filter, **Schriftgröße ◀19▶**, sensible Medien, Quellen & Status, Beenden |
| 18 | 18_status | ja | alle fünf Quellen ok (11/2/2/8/7), „API-Anfragen: 15“, „Bilder: 33 MB im Speicher“, „0,5 MB geladen“, „Uhr +0s“ |
| 19 | 19_actions | ja | Favorisieren, Boosten, Thread öffnen, Profil Anna, #handheld |
| 20 | 20_liked | ja | Herz rosa, Zahl 18, Hinweis „♥ gesetzt“ (lokale Demo-Daten) |
| 21 | 21_profile | ja | Banner, Bio, **„400 Beiträge · folgt 80 · 220 Follower“**, Beiträge darunter |
| 22 | 22_hashtag | ja | #handheld aus Mastodon **und** Bluesky; oben noch 17 Likes (siehe Abweichung 4), Toast „Mastodon: HTTP 404 - not in demo data“ |
| 23 | 23_keyboard | ja | Tastatur mit „handheld“ im Feld |
| 24 | 24_search | ja | „Profile“-Überschrift mit Profilkarten (Mastodon, Mastodon, Pixelfed), 404-Toast |
| 25 | 25_lemmy_actions | ja | Lemmy-Menü mit „Upvote entfernen“ (lokaler Fixture-Zustand) |
| 26 | 26_community | ja | „Memes“, Banner, „54k Abonnenten · 9,9k Beiträge“; Toast „▲ Upvote“ bleibt stehen |
| 27 | 27_lemmy_profile | ja | Banner, Bio, „321 Beiträge · 1,2k Kommentare“, Kommentar „Klassiker. 😅“, darunter der Beitrag |
| 28 | 28_video_feed | ja | Beitrag „Kurzes Testvideo mit Ton“ mit Vorschau und Play-Kennzeichnung |
| 29 | 29_video_play | ja | Video läuft, Zeitanzeige `7.966 / 8 s`, Bild sichtbar |
| 30 | 30_video_seek | ja | Spulen nach rechts klemmt am Ende (8 s), letztes Bild |
| 31 | 31_video_pause | teilweise | Pause am Ende startet von vorn; ein pausiertes Standbild ist so nicht zu sehen (kurzer Clip) |
| 32 | 32_video_volume | teilweise | Lautstärke-Taste reagiert, aber kein Lautstärke-Overlay im Screenshot sichtbar |
| 33 | 33_gifv | ja | GIF-Video läuft als Endlosschleife |
| 34 | 34_bsky_hls | ja | Bluesky-HLS, Zeitanzeige `5 / 6 s` |
| 35 | 35_lemmy_video | ja | Lemmy-MP4, Zeitanzeige `6.24 s` |
| 36 | 36_emoji | ja | Flaggen 🇩🇪🇯🇵🇺🇦🏳️‍🌈🏴󠁧󠁢󠁳󠁣󠁴󠁿, ❤️‍🔥, Hautfarben, Keycaps und Textsymbole korrekt; Familie 👨‍👩‍👧 einfarbig (Abweichung 5) |
| 37 | 37_account_filter | ja | Filter „Mastodon: Zweitkonto“, genau 2 Beiträge, Pille „Filter: Mastodon: Zweitkonto“ |
| 38 | 38_status_accounts | ja | alle fünf Quellen mit „Ende erreicht“, „API-Anfragen: 32“, „Bilder: 35 MB im Speicher“, „0,6 MB geladen“, „Uhr +0s“ |

Auf keinem Screenshot sind Token, Passwörter oder Zugangsdaten zu sehen; im Feed stehen nur öffentliche Handles. Die Statusseite zeigt öffentliche Kontonamen, keine Geheimnisse.

## Tabelle „Screenshots“ (live, 01–10)

| Nr. | Name | Wie erwartet? | Auffälligkeit |
|---|---|---|---|
| 01 | 01_live | ja | echter Mastodon-Beitrag mit Link-Vorschau, Abzeichen „via Mastodon“ |
| 02 | 02_live | ja | Beitrag mit vielen Erwähnungen, Text wird umbrochen |
| 03 | 03_thread | ja | Thread-Ansicht, Erwähnungen und Link-Karte |
| 04 | 04_actions | ja | Menü: Favorisieren, Boosten, Thread öffnen, Profile aller Erwähnten; **nichts ausgeführt** |
| 05 | 05_profile | ja | Profil mit Banner „C3STOC“, Bio, „75 Beiträge · folgt 0 · 1 Follower“ |
| 06 | 06_profile_posts | ja | Beitrag des Profils, Zeit „44 Min.“ |
| 07 | 07_search | ja | Suche „fediverse“ → „Profile“ mit Trefferkarten |
| 08 | 08_search_more | ja | weitere Treffer nach Scrollen (`@fediverse@threads.net` u. a.), Abzeichen „via Mastodon“ |
| 09 | 09_hashtag | ja | #retrogaming mit echtem Beitrag und Bildkarte |
| 10 | 10_status | ja | **Mastodon 30, Bluesky 28, beide ok**, „API-Anfragen: 12“, „Bilder: 4 MB im Speicher“, „2,2 MB geladen“, „Uhr +0s“ |

## Letzte Position und Bild-Cache

**Letzte Position:** Vor den Tests existierte keine `state.ini`. Nach einem Lauf schreibt die App z. B.:

```
; reading position, written by pocketfedi
[feed]
key = Mastodon:1003
seen = 1796496500
```

Test: `key = Mastodon:1003` mit älterem `seen` gesetzt, App neu gestartet. Der Feed springt an den Beitrag mit dieser ID (Cleo, „Ein paar Skizzen vom Wochenende“); oben steht **„▲ 9 neu“**, unten erscheint der Hinweis **„27 neue Beiträge ▲“**. Darüber liegen die neueren Beiträge. Nach den Läufen stand in der Datei `seen = 1796496500` (18:48 UTC), nach dem Positionstest `seen = 1796495120` (18:25 UTC) — also nicht die aktuelle Wanduhrzeit. *Vermutung:* `seen` ist der Zeitstempel des zuletzt gesehenen Beitrags; die genaue Semantik ist aus den Daten nicht eindeutig. Die Zählungen (9 vs. 27) passen zu „pro Quelle“ bzw. „gesamt“; auch das ist eine **Vermutung**, ebenso dass die App absichtlich ein Stück oberhalb der letzten Position bleibt.

**Bild-Cache:** `cache/` wurde beim ersten Lauf angelegt. Beim zweiten Start stand im Log:

```
Bild-Cache: 15 Dateien, 0.9 MB (Limit 200 MB)
```

Später `17 Dateien, 1.1 MB`; `cache/` ist 2,6 MB groß. Der Live-Lauf startete mit `0 Dateien` (frischer Deploy) und füllte den Cache. Die Bilder waren beim zweiten Start sofort da; der Cache wird nicht geleert.

## Speicher (Lauf `--demo --fullscreen --frames 3000`)

Per zweiter SSH-Sitzung `grep VmRSS /proc/$(pidof pocketfedi)/status`, Abtastung alle 3 s:

| Zeit (UTC) | VmRSS |
|---|---|
| 19:37:56 | 114 272 kB |
| 19:38:00 – 19:38:10 | 117 076 kB |
| 19:38:14 – 19:38:28 | 118 032 kB |
| 19:38:31 | 118 272 kB |
| 19:38:35 | Prozess beendet |

Über rund 35 s im Bereich 114–118 MB, moderater Anstieg um ca. 4 MB, danach sauberes Ende (`exit code 0`) → **kein Hinweis auf ein Speicherleck** in diesem kurzen Lauf. Der Lauf war mit 288 MHz getaktet; die Bildmenge war mit 0,6 MB klein (kein Video).

## Abweichungen und offene Punkte

1. **Bildschirm-mpv endet über SSH mit Exit 2.** Die drei 5-s-Clips zeigen Bild, aber mpv bricht am Ende wegen fehlender Audioausgabe ab (`ALSA: Couldn't open audio device: Host is down`, `audio output initialization failed (reason 4)`). Die App selbst läuft weiter und zeigt „kein Ton“. *Vermutung:* Das ALSA-Gerät ist vom muOS-Frontend/PipeWire belegt oder wird der SSH-Sitzung nicht zugeteilt; aus dem Ports-Menü kann das anders sein. **Handtest nötig.**
2. **Keine Hardware-Dekodierung.** `--hwaccels` ist leer; `hwdec=auto` wählt zwar `h264_v4l2m2m`, scheitert aber mit `DR failed - disabling`. Es existieren keine `/dev/video*`-Knoten, nur `/dev/cedar_dev`. *Vermutung:* Cedar/V4L2 ist nicht als Video-Knoten exponiert oder der mpv/ffmpeg-Build nutzt den Cedar-Weg nicht. Software-Decode reicht für 480p, 720p ist knapp.
3. **CPU bleibt bei 288 MHz (powersave).** Während der SSH-Läufe standen alle Kerne auf 288 MHz, Maximum 1.800 MHz. *Vermutung:* muOS hebt den Takt nur beim Start aus dem Menü an; die Video- und Speicherwerte sind dadurch pessimistisch. Aus dem Ports-Menü gegenprüfen.
4. **22_hashtag zeigt 17 statt 18 Likes** (20_liked zeigt 18, „♥ gesetzt“ bleibt sichtbar). *Vermutung:* Der Hashtag-Zeitraum wird aus den Fixtures neu geladen und kennt den lokalen Like-Zustand nicht (Demo-Daten). Kein echter Like.
5. **Familien-Emoji 👨‍👩‍👧 ist einfarbig**, während Flaggen, ❤️‍🔥, Hautfarben und Keycaps korrekt sind (❤️‍🔥 vom Nutzer bestätigt). *Vermutung:* Für diese ZWJ-Sequenz fehlt die Ligatur im Emoji-Font; Einzelcodepoints und andere ZWJ-Folgen funktionieren.
6. **12_quote** zeigt im Screenshot nur das Bild; der zitierte Beitrag liegt unter dem sichtbaren Bereich. *Vermutung:* reine Viewport-Frage, kein Darstellungsfehler.
7. **Toast bleibt stehen** („♥ gesetzt“, „▲ Upvote“) und ist auf späteren Ansichten noch zu sehen. *Vermutung:* Einblendung wird beim Ansichtswechsel nicht zurückgesetzt (kosmetisch).
8. **404-Toast in Demo-Hashtag/Suche:** „Mastodon: HTTP 404 - not in demo data“. *Vermutung:* Die Demo-Fixtures haben für den Remote-Abruf keinen passenden Endpunkt; die lokalen Treffer werden trotzdem angezeigt. Kosmetisch.
9. **Suchtreffer-Zahlen weichen vom Profil ab** (Anna im Suchtreffer 300/80/100, im Profil 400/80/220). *Vermutung:* unterschiedliche Fixture-Dateien, kein Programmfehler.
10. **Abzeichen „Mastodon“ vs. „via Mastodon“.** Dasselbe Konto erscheint je nach Ansicht mit unterschiedlichem Text. *Vermutung:* Das Abzeichen zeigt die Abfragequelle bzw. den Remote-Instanz-Hinweis; kosmetisch, bei gemischten Feeds aber uneinheitlich.
11. **`settings.ini` wurde durch den Menü-Test auf 19 gesetzt.** Der Demo-Lauf erzwingt `--font-size 19`; beim Öffnen des Menüs schrieb die App diesen Wert in `settings.ini` (vorher 25). Nach dem Test wieder auf **25** zurückgesetzt. Für Handtests gilt: Menü-Änderungen landen in `settings.ini` und überschreiben `config.ini`.
12. **Screenshot-Artefakte bei `/dev/fb0`-Mitschnitten.** Bei zwei zusätzlichen Framebuffer-Aufnahmen (letzte Position) lagen muOS-Logo und Doppelpuffer-Streifen über dem Bild. Die regulären App-Screenshots (`--shots`) sind sauber. *Vermutung:* Lesen des Framebuffers während des Seitenwechsels, kein App-Fehler.
13. **`video`-Skript meldet Exit 0 trotz `exit 2` der Einzelaufrufe**, weil die Ausgabe durch `tee` läuft. Der Abbruch ist nur im Log sichtbar; die Prüfungen selbst liefen vollständig durch.
14. **Harmlose mpv-Warnungen:** `option ytdl=no: option not found` und `option osc=no: option not found`. Der Build kennt diese Optionen nicht; die Wiedergabe funktioniert.
15. **Keine Hänger** während der Läufe; `/tmp/safe_quit` war nicht nötig. Testreste auf dem Gerät wurden entfernt (`state.ini`, `shots/`, `run.log`, `/tmp/pfv*`); `cache/` bleibt als App-Daten erhalten.

## Wünsche aus dem Handtest

Aus diesem Lauf gibt es **keine neuen Wünsche**. Die früher notierten Punkte sind in Stufe 4 umgesetzt: Schriftgröße im Menü (Demo 19, Gerät 25), Kontenfilter bzw. mehrere Konten pro Plattform (Demo 37, Status 38) und Hashtags über Y. Offen bleibt nur der **Ton-Test aus dem Ports-Menü**, weil er über SSH nicht möglich ist. Es wurde kein Code geändert; Wünsche sind hier nur dokumentiert.
