# pocketfedi Stufe 2c — Gerätetest Anbernic RG35XX SP (muOS)

- **Datum:** 2026-11-29
- **Testkit:** pocketfedi-testkit-stufe2c.zip (dist/ fertig gebaut, aarch64)
- **Gerät:** Anbernic RG35XX SP, Hostname `muos-832412`
- **IP beim Test:** 192.168.18.153
- **Host-System:** Linux (Freedesktop SDK 26.08 / Flatpak-Runtime), Kernel 7.0.0-44-generic, erik-ThinkPad-L13-Yoga-Gen-4
- **Zugang:** SSH als `root`, Login über vorhandenen Schlüssel `~/.ssh/id_ed25519_device`
- **Testablauf:** `sh scripts/device.sh 192.168.18.153 all` (deploy, probe, selftest, net, demo mit 27 Screenshots), danach `video` (Video-Fähigkeiten), `live` (nur lesend, 10 Screenshots) und `run --demo --fullscreen --frames 3000` mit Speichermessung. Der `video`-Befehl brach wegen eines Skriptfehlers ab (siehe Abweichung 1); die restlichen Video-Prüfungen wurden einzeln nachgeholt. Wichtig: Die App selbst spielt noch keine Videos ab – laut README werden Videos nur als Vorschaubild angezeigt. Der `video`-Befehl prüft ausschließlich, was die Firmware für eine spätere Video-Stufe kann.

## Tabelle „System“ (aus probe)

| Punkt | Wert |
|---|---|
| Firmware | MustardOS `2601.0 (JACARANDA)` (ID `muos`) |
| Kernel | `Linux muos-832412 4.9.170 #11 SMP PREEMPT Wed Dec 24 23:14:11 CST 2025 aarch64 muOS/2 NeXT` |
| Laufzeit | `up 16 min` am Ende des Tests; Boot ca. 3 min vor Testbeginn |
| Ports-Ordner | `/mnt/sdcard/ports` (Spiel: `/mnt/sdcard/ports/pocketfedi`) |
| Startskripte | `/mnt/sdcard/ROMS/Ports` |
| SDL | `libSDL2-2.0.so.0.2800.5` (SDL 2.0.28), dazu SDL2_image 2.0.8, SDL2_ttf 2.0.22, SDL2_mixer 2.0.6, SDL2_net 2.0.2, SDL2_gfx 1.0.0 |
| RAM | 973 MB gesamt, 420 MB frei, 835 MB verfügbar, kein Swap |
| Uhrzeit (Gerät, UTC) | `Sun Nov 29 21:04:49 UTC 2026` |
| Uhrzeit (Host, UTC) | 21:17:57 (Nachmessung), Gerät 21:17:58 |
| **Uhrzeitabweichung** | **≈ 1 s** (Statuszeile zeigt „Uhr +0s“) |
| Netzwerk | `wlan0` 192.168.18.153/24 (DHCP), Loopback 127.0.0.1 |
| DNS | 192.168.18.1 (+ IPv6: `fd00::5e49:…`, `2003:cf:…`) |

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

## Video-Prüfung (Ergebnis des `video`-Befehls und Nachholung)

**ffmpeg:** `ffmpeg version 4.4.4` (Buildroot). `--hwaccels` ist **leer** (keine Hardware-Beschleunigung registriert). Decoder vorhanden: `h264`, `hevc`, `vp8`, `vp9`, `av1`, `libvpx`, `libvpx-vp9`, `aac`, `mp3`, `opus`; dazu `*_v4l2m2m`-Wrapper (h264, hevc nicht, mpeg1/2/4, vc1, vp8). Protokolle: `https`, `hls`, `tls`, `crypto`.

**Software-Decode** (15-s-Clips, 4 Threads, `-f null`):

| Clip | Auflösung | rtime | Faktor Realtime | maxrss |
|---|---|---|---|---|
| clip360 | 640×360 | 1,712 s | ≈ 8,8× | 25 504 kB |
| clip480 | 854×480 | 2,802 s | ≈ 5,4× | 30 112 kB |
| clip720 | 1280×720 | 5,765 s | ≈ 2,6× | 40 816 kB |

**mpv:** `mpv 0.35.1` (Buildroot, u. a. `--enable-sdl2`, `--disable-drm`, kein EGL-DRM, kein VAAPI). Video-Outputs: `libmpv`, `gpu`, `sdl`, `null`, `image`, `tct`. Audio-Outputs: `alsa`, `sdl`, `null`, `pcm`. hwdec-Optionen: `v4l2m2m-copy` (h264/h263/mpeg*/vc1/vp8), `auto`, `no`, `auto-safe`, `auto-copy`.

**Hardware-Dekodierung:** Bei `--hwdec=auto` versucht mpv `h264_v4l2m2m-v4l2m2m-copy` und scheitert mit `h264_v4l2m2m: Could not find a valid device`; danach `Falling back to software decoding`. Grund: es gibt **kein** `/dev/video*` (nur `/dev/cedar_dev`, Major 150) und `video4linux` ist im Kernel zwar registriert (Major 81), hat aber keine Knoten. **Hardware-Dekodierung ist auf diesem Gerät derzeit nicht nutzbar.**

**Wiedergabe auf dem Bildschirm** (5–8 s je Clip, `--hwdec=auto`, Framebuffer-Snapshots während der Wiedergabe):

| Clip | Ergebnis | Beobachtung |
|---|---|---|
| clip360 | läuft | farbige Testbilder, Letterbox oben/unten, Timecode läuft realtime (00:00:02.100) |
| clip480 | läuft | Timecode 00:00:02.000 → 00:00:04.067 in 2 s, also realtime; keine Aussetzer im Bild |
| clip720 | läuft | skaliert auf Bildschirmbreite, Letterbox, Timecode 2,067 s, keine sichtbaren Aussetzer |

Der Video-Output ist `vo/sdl` mit `opengles2` (mpv warnt: „this legacy VO has bad performance“), das Bild ist farbrichtig und nicht verzerrt.

**Audio:** In der SSH-Sitzung **kein Ton**. ALSA: `Could not open audio device: Host is down`; auch `--ao=sdl` scheitert (`ALSA: Couldn't open audio device: Host is down`). mpv beendet mit `finished playback, audio output initialization failed (reason 4)`, das Bild läuft trotzdem weiter. *Vermutung:* Das muOS-Frontend bzw. ein anderer Prozess hält das ALSA-Gerät, oder die SSH-Sitzung bekommt kein Audio-Gerät; beim Start aus dem Ports-Menü kann das anders sein (Handtest).

**HTTPS-Stream:** `mpv --vo=null` mit einer entfernten MP4-URL lief durch (5 s Video in 6 s, exit 0, keine Fehlermeldung). Netzwerk-Streaming über TLS funktioniert also.

**Einordnung für die Video-Stufe:** Software-Decode reicht für 360p/480p locker, 720p mit ≈ 2,6× Realtime ebenfalls; Hardware über Cedar ist mit dem vorhandenen mpv/ffmpeg-Build nicht erreichbar. Ton ist der offene Punkt.

## Tabelle „Läufe“

| Schritt | Exit-Code | Bemerkung |
|---|---|---|
| deploy | 0 | Build 2c kopiert, `config.ini` (481 Bytes) und `settings.ini` blieben erhalten |
| probe | 0 | siehe Systemtabelle und Video-Abschnitt |
| selftest | 0 | `64 ok, 0 failed` |
| net | 0 | alle drei URLs `status 200` |
| demo | 0 | `exit code 0`, **27 Screenshots**, jetzt mit `--font-size 19` |
| video | 0 (unvollständig) | endet nach dem ersten mpv-Test mit `sh: divide by zero`; das Skript bricht ab, `tee` maskiert den Fehler aber als Exit 0. Rest manuell nachgeholt |
| live | 0 | `exit code 0`, 10 Screenshots, 60 Beiträge aus zwei Quellen, nur lesend |
| run 2 (`--demo --fullscreen --frames 3000`) | 0 | `exit code 0`, Speichermessung |

## selftest (wörtlich)

```
64 ok, 0 failed
```

## net (wörtlich, Kopfzeilen)

```
== https://mastodon.social/api/v1/instance
status 200, 23349 bytes
{"uri":"mastodon.social","title":"Mastodon.social",…,"version":"5.0.0-rc.2+pr-41953-abe1fc8",…}

== https://public.api.bsky.app/xrpc/_health
status 200, 54 bytes
{"version":"3c154e9a63317ebab87f256e0fcfd0eba4086fa5"}

== https://lemmy.world/api/v3/site
status 200, 28122 bytes
{"site_view":{"site":{"id":1,"name":"Lemmy.World",…}
```

Alle drei Ziele **status 200**.

## demo / Renderer

```
renderer: opengles2, output 640x480, max texture 8192x8192
Quelle: Mastodon mastodon
Quelle: Pixelfed pixelfed
Quelle: Bluesky eva.bsky.social
Quelle: Lemmy demo@lemmy
Mastodon (mastodon): 9 Beiträge geladen
Pixelfed (pixelfed): 2 Beiträge geladen
Bluesky (eva.bsky.social): 7 Beiträge geladen
Lemmy (demo@lemmy): 6 Beiträge geladen
posts: 24, glyphs: 808, images: 32.7 MB
shot shots/01_feed.png … shot shots/27_lemmy_profile.png
exit code 0
```

Zweiter Lauf (`--frames 3000`): gleiche Quellenzeilen, `posts: 24, glyphs: 237, images: 1.8 MB`, `exit code 0`.

Neu und nützlich: Das Log nennt jetzt jede Quelle und die je Quelle geladene Beitragszahl.

## live (echtes Konto, zwei Quellen, nur lesend)

```
renderer: opengles2, output 640x480, max texture 8192x8192
Quelle: Mastodon mastodon.social
Quelle: Bluesky mr3sepz.bsky.social
Mastodon (mastodon.social): 30 Beiträge geladen
Bluesky (mr3sepz.bsky.social): 30 Beiträge geladen
posts: 60, glyphs: 638, images: 5.6 MB
shot shots/01_live.png … shot shots/10_status.png
exit code 0
```

## Tabelle „Screenshots“ (demo, 01–27)

| Nr. | Name | Wie erwartet? | Auffälligkeit |
|---|---|---|---|
| 01 | 01_feed | ja | Feed mit Link-Vorschau, Schrift 19 (per `--font-size 19` erzwungen) |
| 02 | 02_meme | ja | Lemmy-Meme in voller Breite |
| 03 | 03_thread | ja | Thread mit Bild in voller Breite |
| 04 | 04_comments | ja | Lemmy-Kommentarbaum, zwei Ebenen eingerückt |
| 05 | 05_viewer | ja | Vollbild-Betrachter, 900×760 komplett sichtbar |
| 06 | 06_grid | ja | 2×2-Raster mit „ALT“ |
| 07 | 07_comic | ja | „▼ langes Bild · X“ sichtbar |
| 08 | 08_comic_viewer | ja | Comic in voller Breite, „1/1 · 720×2600“ |
| 09 | 09_pan | ja | Weiter unten im Comic |
| 10 | 10_fit | ja | Ganzer Comic schmal und zentriert |
| 11 | 11_bsky_thread | ja | Bluesky-Thread mit 2 Antworten |
| 12 | 12_quote | teilweise | weiterhin nur Bild im Screenshot, Zitat darunter (bekannt) |
| 13 | 13_webp | ja | WebP-Meme farbig und korrekt |
| 14 | 14_cw | ja | Markdown und Spoiler-Block korrekt |
| 15 | 15_unicode | ja | Japanisch/Griechisch/Kyrillisch und Emojis; Flagge weiter „DE“ |
| 16 | 16_filter | ja | „pocketfedi · Mastodon“, Filter-Pille unten |
| 17 | 17_menu | ja | Menü mit Suchen, Filter, **Schriftgröße ◀19▶**, sensible Medien, Status |
| 18 | 18_status | ja | alle vier Quellen ok (9/2/7/6), „API-Anfragen: 13“, „Bilder: 33 MB im Speicher“, „Uhr +0s“ |
| 19 | 19_actions | ja | Favorisieren, Boosten, Thread, Profil, #handheld |
| 20 | 20_liked | ja | Herz rosa, Zahl 18, Hinweis „♥ gesetzt“ |
| 21 | 21_profile | ja | Banner, Bio, **„400 Beiträge · folgt 80 · 220 Follower“** (Wortlaut korrigiert), Beiträge darunter |
| 22 | 22_hashtag | ja | #handheld aus Mastodon **und** Bluesky |
| 23 | 23_keyboard | ja | Tastatur mit „handheld“ im Feld |
| 24 | 24_search | ja | „Profile“-Überschrift mit Profilkarten (Mastodon, Mastodon, Pixelfed) |
| 25 | 25_lemmy_actions | ja | Menü mit „Upvote entfernen“ |
| 26 | 26_community | ja | „Memes“, Banner, „54k Abonnenten · 9,9k Beiträge“ |
| 27 | 27_lemmy_profile | **ja** | jetzt ohne Scrollen: Banner, Bio, „321 Beiträge · 1,2k Kommentare“, Kommentar **„Klassiker. 😅“** mit „↩ Antwort an ‚Jedes. Einzelne. Mal.'“, darunter der Beitrag (behoben gegenüber Stufe 2) |

## Tabelle „Screenshots“ (live, 01–10)

| Nr. | Name | Wie erwartet? | Auffälligkeit |
|---|---|---|---|
| 01 | 01_live | ja | Bluesky-Konto (über `bsky.brid.gy`) mit Link-Vorschau; Abzeichen rechts „Mastodon“, vermutlich weil der Beitrag über Mastodon kommt |
| 02 | 02_live | ja | weiterer Beitrag (Text mit Link-Vorschau) |
| 03 | 03_thread | ja | Thread-Ansicht, letzte Zeile „Photo: Patty Neu“ |
| 04 | 04_actions | ja | Menü mit „Favorisieren“ (nichts geliked), Boosten, Thread, Bilder, Profil, Hashtags |
| 05 | 05_profile | ja | echtes Profil mit Banner, „1 Beiträge · folgt 30 · 0 Follower“, Beiträge darunter |
| 06 | 06_profile_posts | ja | Beitrag mit Link-Vorschau (unten angeschnitten) |
| 07 | 07_search | ja | Suche „fediverse“ → „Profile“, u. a. `@fediverse@lemmy.world` |
| 08 | 08_search_more | ja | weitere Treffer nach Scrollen (`@fediverse@threads.net`, hanbitgaram) |
| 09 | 09_hashtag | ja | #retrogaming mit echtem Beitrag („Mac Source Ports“, Bildkarte unten) |
| 10 | 10_status | ja | **Mastodon 30, Bluesky 30, beide ok**, „API-Anfragen: 13“ (Erwartung < 30 erfüllt), „Bilder: 6 MB im Speicher, 1,6 MB geladen“, „Uhr +0s“ |

Auf keinem Screenshot sind Token, Passwörter oder Zugangsdaten zu sehen; im Feed stehen nur öffentliche Handles. Die Statusseite zeigt den Bluesky-Handle des Kontos – das ist öffentliche Kontoinfo, kein Zugangsdatum.

## Speicher (zweiter Lauf, `--frames 3000`)

Per zweiter SSH-Sitzung `grep VmRSS /proc/$(pidof pocketfedi)/status`, Abtastung alle ~5 s:

| Zeit (UTC) | VmRSS |
|---|---|
| 21:14:46 | 126 200 kB |
| 21:14:53 | 129 220 kB |
| 21:15:04 – 21:15:11 | 129 484 kB |
| 21:15:18 – 21:15:25 | 129 936 kB |
| 21:15:33 | Prozess beendet |

Über rund 40 s im Bereich 126–130 MB ohne Wachstum → **kein Hinweis auf ein Speicherleck**.

## Abweichungen und offene Punkte

1. **`video`-Befehl bricht ab (Skriptfehler), meldet aber Exit 0.** `date +%s%N` liefert auf dem muOS-BusyBox den Literalstring `1795986436%N`, dadurch scheitert `$(( (e - s) / 1000000 ))` mit `sh: divide by zero`; der Lauf endet nach dem ersten mpv-Test und die restlichen Schritte entfallen. Weil die Prüfung in `{ … } | tee` läuft, beendet der Fehler nur die Subshell, und `tee` liefert Exit 0 – der Abbruch fällt also nicht am Exit-Code auf. Nachgestellt: `rc=0` trotz Abbruch. *Vermutung:* `%N` (Nanosekunden) fehlt in dieser BusyBox. Behebung: `date +%s` (Sekunden) verwenden, Zeit mit `time`/`ffmpeg -benchmark` messen und den Fehler nicht von `tee` verdecken lassen (`set -o pipefail` bzw. Ausgabe in Datei). Die fehlenden Prüfungen habe ich manuell nachgeholt.
2. **Keine Hardware-Dekodierung.** `--hwaccels` ist leer, und `h264_v4l2m2m` findet kein Gerät (`Could not find a valid device`), weil keine `/dev/video*`-Knoten existieren; nur `/dev/cedar_dev`. *Vermutung:* Cedar/V4L2 ist im Kernel registriert, aber nicht als Video-Knoten exponiert, oder der mpv/ffmpeg-Build nutzt den Cedar-Weg nicht. Für die Video-Stufe heißt das: Software-Decode (720p ≈ 2,6× Realtime, reicht).
3. **Kein Ton in der SSH-Sitzung.** ALSA meldet `Could not open audio device: Host is down`, auch über `--ao=sdl`. *Vermutung:* Audio-Gerät ist vom muOS-Frontend belegt; beim Start aus dem Ports-Menü zu prüfen (Handtest, Punkt „Ton“).
4. **Video-Output ist der langsame SDL-VO** (`vo/sdl`, opengles2), mpv warnt selbst. *Vermutung:* Ohne DRM/EGL-DRM bleibt nur dieser Weg; für 480p reicht er, bei 720p ist das die knappste Stelle.
5. **22_hashtag zeigt 17 statt 18 Likes** (20_liked zeigt 18, Hinweis „♥ gesetzt“ bleibt sichtbar). *Vermutung:* Hashtag-Zeitraum wird aus den Fixtures neu geladen und kennt den lokalen Like-Zustand nicht (Demo-Daten).
6. **12_quote** zeigt weiterhin nur das Bild im Screenshot; der zitierte Beitrag liegt unter dem sichtbaren Bereich. *Vermutung:* reine Viewport-Frage.
7. **Flaggen-Emoji 🇩🇪 erscheint als „DE“**, alle anderen Emojis farbig. *Vermutung:* Flaggen-Glyphen fehlen im eingebetteten Emoji-Font.
8. **Toast bleibt stehen** („♥ gesetzt“ / „▲ Upvote“) und ist auf späteren Ansichten noch zu sehen. *Vermutung:* Einblendung wird beim Ansichtswechsel nicht zurückgesetzt (kosmetisch).
9. **Suchtreffer-Zahlen weichen vom Profil ab** (Anna im Suchtreffer 300/80/100, im Profil 400/80/220). *Vermutung:* unterschiedliche Fixture-Dateien, kein Programmfehler.
10. **Abzeichen „Mastodon“ auch bei fremden Netzwerken.** In der Live-Suche trägt `@fediverse@lemmy.world` das Abzeichen „Mastodon“; im Feed ebenso ein Bluesky-Konto, das über `bsky.brid.gy` kommt. *Vermutung:* Das Abzeichen zeigt die Abfragequelle (Mastodon-API) und fällt bei unbekannter Software auf „Mastodon“ zurück; im Demo-Suchlauf wird Pixelfed korrekt erkannt. Kosmetisch, aber bei gemischten Feeds irreführend.
11. **`settings.ini` überschreibt `config.ini`.** Auf dem Gerät stand `font_size = 25` aus einem früheren Menü-Test; der Demolauf erzwingt jetzt `--font-size 19`, daher sind die Demoscreenshots wieder bei 19. Für Handtests gilt: Menü-Änderungen landen in `settings.ini`.
12. **Keine Hänger** während der Läufe; `/tmp/safe_quit` war nicht nötig.

## Wünsche aus dem Handtest (für die Weiterentwicklung)

Diese Punkte sind **Anforderungen des Nutzers**, nicht im Testkit umgesetzt und hier nur dokumentiert – es wurde kein Code geändert:

1. **Schrift etwas größer.** Über START → „Schriftgröße“ einstellbar; der Demo-Lauf nutzt jetzt fest 19.
2. **Konten langfristig auswählbar machen** (Account-Auswahl, z. B. mehrere Konten pro Plattform bzw. Umschalten zwischen Konten).
3. **Hashtags anklickbar machen** – über Y → „#handheld“ umgesetzt; offen ist nur noch eine direkte Auswahl im Text.
4. **Video-Stufe:** Ton und Hardware-Dekodierung sind vor der Umsetzung zu klären (siehe Abweichungen 2 und 3).
