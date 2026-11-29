# pocketfedi Stufe 2 — Gerätetest Anbernic RG35XX SP (muOS)

- **Datum:** 2026-11-29
- **Testkit:** pocketfedi-testkit-stufe2.zip (dist/ fertig gebaut, aarch64)
- **Gerät:** Anbernic RG35XX SP, Hostname `muos-832412`
- **IP beim Test:** 192.168.18.153
- **Host-System:** Linux (Freedesktop SDK 26.08 / Flatpak-Runtime), Kernel 7.0.0-44-generic, erik-ThinkPad-L13-Yoga-Gen-4
- **Zugang:** SSH als `root`, Login über vorhandenen Schlüssel `~/.ssh/id_ed25519_device`
- **Testablauf:** `sh scripts/device.sh 192.168.18.153 all` (deploy, probe, selftest, net, demo mit 27 Screenshots), danach `live` (nur lesend, 10 Screenshots), danach `run --demo --fullscreen --frames 3000` mit Speichermessung. Zusätzlich ein geskripteter Zusatzlauf, um den Inhalt von 27_lemmy_profile am Seitenanfang zu prüfen.

## Tabelle „System“ (aus probe)

| Punkt | Wert |
|---|---|
| Firmware | MustardOS `2601.0 (JACARANDA)` (ID `muos`) |
| Kernel | `Linux muos-832412 4.9.170 #11 SMP PREEMPT Wed Dec 24 23:14:11 CST 2025 aarch64 muOS/2 NeXT` |
| Ports-Ordner | `/mnt/sdcard/ports` (Spiel: `/mnt/sdcard/ports/pocketfedi`) |
| Startskripte | `/mnt/sdcard/ROMS/Ports` |
| SDL | `libSDL2-2.0.so.0.2800.5` (SDL 2.0.28), dazu SDL2_image 2.0.8, SDL2_ttf 2.0.22, SDL2_mixer 2.0.6, SDL2_net 2.0.2, SDL2_gfx 1.0.0 |
| RAM | 973 MB gesamt, 387 MB frei, 758 MB verfügbar, kein Swap |
| Uhrzeit (Gerät, UTC) | `Sun Nov 29 18:32:07 UTC 2026` |
| Uhrzeit (Host, UTC) | Nachmessung 18:45:33 = 18:45:33 |
| **Uhrzeitabweichung** | **0 s** (Statuszeile zeigt „Uhr +0s“) |
| Netzwerk | `wlan0` 192.168.18.153/24 (DHCP), Loopback 127.0.0.1 |
| DNS | 192.168.18.1 (+ IPv6: `fd00::5e49:…`, `2003:cf:…`) |

## Abschnitt „--- video“ aus probe (wörtlich)

Das Skript gibt den Abschnitt so aus (die Bibliotheksliste ist im Skript selbst auf 20 Zeilen begrenzt):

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

Ergänzende Nachmessung (gleiche Quellen, ohne `head -20`; als Zusatz zum wörtlichen Abschnitt gekennzeichnet):

| Punkt | Wert |
|---|---|
| Bibliotheken | `libavcodec.so.58.134.100`, `libavformat.so.58.76.100`, `libswscale.so.5.9.100`, `libmpv.so.2.0.0` |
| Programme | `ffmpeg` → `/usr/bin/ffmpeg`, `ffplay` → `/usr/bin/ffplay`, `mpv` → `/usr/bin/mpv` |
| GStreamer | **nicht vorhanden** (`gst-launch-1.0`, `gst-inspect-1.0` fehlen) |
| /dev-Einträge | nur `/dev/cedar_dev` (Char-Gerät, Major 150); **keine** `/dev/video*`, **kein** `/dev/dri/*` |
| /proc/devices | `81 video4linux`, `150 cedar_dev` (kein separater vpu/h264-Eintrag, keine Mali-Zeile) |
| RAM für Video | `MemTotal 996788 kB`, `MemFree 396668 kB`, `MemAvailable 776336 kB` |

## Tabelle „Läufe“

| Schritt | Exit-Code | Bemerkung |
|---|---|---|
| all (Versuch 1) | 255 | `ssh: connect to host 192.168.18.153 port 22: No route to host` – Gerät kurz nicht erreichbar, nach wenigen Sekunden erneut versucht |
| deploy | 0 | Build 2.0 kopiert, vorhandene `config.ini` (235 Bytes) blieb unverändert; `settings.ini` des Menüs blieb ebenfalls erhalten |
| probe | 0 | siehe Systemtabelle und Video-Abschnitt |
| selftest | 0 | `64 ok, 0 failed` |
| net | 0 | alle drei URLs `status 200` |
| demo | 0 | `exit code 0`, **27 Screenshots** |
| live | 0 | `exit code 0`, 10 Screenshots, 29 Beiträge, nur lesend |
| run 2 (`--demo --fullscreen --frames 3000`) | 0 | `exit code 0`, Speichermessung |
| Zusatzlauf Lemmy-Profil (geskriptet) | 0 | prüft den Seitenanfang von 27_lemmy_profile |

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

Alle drei Ziele **status 200**, keine Zertifikats- oder DNS-Fehler.

## demo / Renderer

```
renderer: opengles2, output 640x480, max texture 8192x8192
posts: 24, glyphs: 871, images: 32.7 MB
shot shots/01_feed.png … shot shots/27_lemmy_profile.png
exit code 0
```

Zweiter Lauf (`--frames 3000`):

```
renderer: opengles2, output 640x480, max texture 8192x8192
posts: 24, glyphs: 234, images: 1.8 MB
exit code 0
```

Im `run.log` von demo und live gibt es außer der Renderer-Zeile und `posts:` **keine** Zeilen mit „image“, „texture“, „error“ oder „Fehler“.

## live (echtes Konto, nur Mastodon aktiv, nur lesend)

```
renderer: opengles2, output 640x480, max texture 8192x8192
posts: 29, glyphs: 646, images: 2.7 MB
shot shots/01_live.png … shot shots/10_status.png
exit code 0
```

## Tabelle „Screenshots“ (demo, 01–27)

| Nr. | Name | Wie erwartet? | Auffälligkeit |
|---|---|---|---|
| 01 | 01_feed | ja | Feed mit Link-Vorschau; Schriftgröße 25 (siehe Abweichung 1), Text bricht dadurch auf drei Zeilen |
| 02 | 02_meme | ja | Lemmy-Meme in voller Breite; unteres Ende unter der Fußleiste (Scroll-Zustand, kein „langes Bild“) |
| 03 | 03_thread | ja | Thread mit Bild in voller Breite; Fußleiste zeigt jetzt „A Öffnen/Bilder“ |
| 04 | 04_comments | ja | Lemmy-Kommentarbaum, zwei Ebenen eingerückt (handheld_hans → pixelpeter) |
| 05 | 05_viewer | ja | Vollbild-Betrachter, 900×760 **komplett** sichtbar, Statuszeile „1/1 · 900×760“ |
| 06 | 06_grid | ja | 2×2-Raster mit „ALT“-Kennzeichnungen |
| 07 | 07_comic | ja | Comic abgeschnitten **mit** sichtbarem Hinweis „▼ langes Bild · X“ |
| 08 | 08_comic_viewer | ja | Comic in voller Breite, „1/1 · 720×2600“ |
| 09 | 09_pan | ja | Weiter unten im Comic (Ausschnitt „Lemmy: 300 Kommentare“) |
| 10 | 10_fit | ja | Ganzer Comic schmal und zentriert mit schwarzen Rändern |
| 11 | 11_bsky_thread | ja | Bluesky-Thread mit genau 2 Antworten (Tom, Eva) |
| 12 | 12_quote | teilweise | Bild (Sticker) füllt den Bildschirm; der zitierte Beitrag liegt darunter außerhalb des Screenshots – unverändert zu Stufe 1/1c |
| 13 | 13_webp | ja | WebP-Meme (800×800) korrekt und farbig |
| 14 | 14_cw | ja | Markdown (fett, kursiv, Liste, Inline-Code, Blockzitat) korrekt; Spoiler-Block liegt bei Schrift 25 unterhalb des sichtbaren Bereichs |
| 15 | 15_unicode | ja | Japanisch, Griechisch, Kyrillisch sauber, farbige Emojis; Deutschland-Flagge weiterhin als „DE“ |
| 16 | 16_filter | ja | Kopfzeile „pocketfedi · Mastodon“, Pille „Filter: Mastodon“ mittig unten |
| 17 | 17_menu | ja | Menü enthält jetzt zusätzlich „Suchen …“; „Schriftgröße: ◀ 25 ▶“ |
| 18 | 18_status | ja | Quellen & Status deckend: Mastodon 9, Pixelfed 2, Bluesky 7, Lemmy 6, alle „ok · Ende erreicht“; Fuß „API-Anfragen: 13 · Bilder: 33 MB … · Uhr +0s“ |
| 19 | 19_actions | ja | Aktionsmenü: Favorisieren, Boosten, Thread öffnen, Anna Beispel, #handheld |
| 20 | 20_liked | ja | Herz **rosa**, Zahl **18**, Hinweis „♥ gesetzt“ |
| 21 | 21_profile | ja | Profil Anna Beispel mit Banner, Avatar, Bio, „400 Beiträge · 80 Folgt · 220 Follower“, darunter ihre Beiträge |
| 22 | 22_hashtag | ja | Kopf „#handheld“, Beiträge aus **Mastodon und Bluesky** gemischt |
| 23 | 23_keyboard | ja | Tastatur mit „handheld“ im Eingabefeld (QWERTZ), Hinweise in der Fußzeile |
| 24 | 24_search | ja | Überschrift „Profile“, darunter Profilkarten (Anna, Ben, Foto Freund) |
| 25 | 25_lemmy_actions | ja | Menü mit **„Upvote entfernen“**, Downvote, Thread, Bilder, meme_lord, !memes@lemmy.demo |
| 26 | 26_community | ja | Community „Memes“, Banner, „54k Abonnenten · 9,9k Beiträge“, darunter Beiträge |
| 27 | 27_lemmy_profile | **teilweise** | Der geskriptete Screenshot zeigt nach `down*3` nur noch das Meme; Kommentar „Klassiker. 😅“ und Hinweis „Jedes. Einzelne. Mal.“ liegen weiter oben. Im Zusatzlauf am Seitenanfang **beides korrekt vorhanden** (siehe Abweichung 2) |

## Tabelle „Screenshots“ (live, 01–10)

| Nr. | Name | Wie erwartet? | Auffälligkeit |
|---|---|---|---|
| 01 | 01_live | ja | echter Mastodon-Feed (#40c3-Post mit Link-Vorschau) |
| 02 | 02_live | ja | weiterer Beitrag (ATASCII-Compo) mit mehreren Bildern |
| 03 | 03_thread | ja | Thread-Ansicht des Beitrags, keine Antworten vorhanden |
| 04 | 04_actions | ja | Aktionsmenü mit **„Favorisieren“** (nicht „entfernen“) → es wurde nichts geliked; sonst Boosten, Thread, Bilder, Profil, Hashtags |
| 05 | 05_profile | ja | Profil „Logiker“ mit Banner, Avatar, „39 Beiträge · 16 Folgt · 19 Follower“, Beiträge darunter |
| 06 | 06_profile_posts | ja | Beitrag des Profils mit Bildkarten |
| 07 | 07_search | ja | Suche „fediverse“ → Überschrift „Profile“ mit Treffern (u. a. @fediverse@lemmy.world) |
| 08 | 08_search_more | ja | weitere Treffer nach Scrollen |
| 09 | 09_hashtag | ja | Hashtag **#retrogaming** mit echtem Beitrag |
| 10 | 10_status | ja | Mastodon mastodon.social · ok · 29 Beiträge; **API-Anfragen: 7** (Erwartung < 30 erfüllt); „Bilder: 3 MB im Speicher, 0 laden · 1,5 MB geladen · Uhr +0s“ |

Auf keinem Screenshot sind Token, Passwörter oder Zugangsdaten zu sehen; im Feed stehen nur öffentliche Beitrags- und Profil-Handles.

## Menü/Schriftgröße und `settings.ini`

Auf dem Gerät liegt im Ports-Ordner eine `settings.ini` (119 Bytes, geschrieben vom Menü):

```
; written by pocketfedi (menu). Delete to use config.ini values again.
[display]
font_size = 25
show_sensitive = false
```

Damit lief der gesamte Test bei Schriftgröße **25** (nicht 19 aus `config.example.ini`). Die Datei stammt aus einem früheren Menü-Test; `config.ini` selbst ist unverändert (MD5 `237898a7…`, 235 Bytes). Wichtig für die Weiterentwicklung: Menü-Änderungen landen in `settings.ini` und überschreiben `config.ini` – das korrigiert die offene Frage aus dem Stufe-1c-Bericht (dort hieß es, die Änderung werde nicht gespeichert; sie wird gespeichert, nur in `settings.ini` statt `config.ini`).

Der Demoschritt für 27_lemmy_profile scrollt bei Schrift 25 zu weit (siehe Abweichung 2).

## Speicher (zweiter Lauf, `--frames 3000`)

Per zweiter SSH-Sitzung `grep VmRSS /proc/$(pidof pocketfedi)/status`, Abtastung alle ~3 s:

| Zeit (UTC) | VmRSS |
|---|---|
| 18:42:08 | 127 868 kB |
| 18:42:13 | 129 196 kB |
| 18:42:19 | 129 712 kB |
| 18:42:25 | 130 120 kB |
| 18:42:32 – 18:42:50 | 130 148 → 130 184 kB, konstant |
| 18:42:56 | Prozess beendet |

Über rund 50 s im Bereich 128–130 MB ohne Wachstum → **kein Hinweis auf ein Speicherleck**.

## Abweichungen und offene Punkte

1. **Schriftgröße 25 statt 19.** Ursache ist die vom Menü geschriebene `settings.ini` (`font_size = 25`), die `config.ini` überschreibt. Kein Fehler, aber es erklärt Layout-Unterschiede zu Stufe 1c (mehr Umbrüche, weniger Inhalt pro Bildschirm). *Vermutung:* Die Datei stammt aus einem früheren Menü-Test; „Delete to use config.ini values again“ steht als Hinweis darin.
2. **27_lemmy_profile zeigt nicht den erwarteten Kommentar.** Nach `down*3` im Demoskript ist die Seite bereits am Meme vorbeigescrollt; am Seitenanfang stehen „Klassiker. 😅“ und „↩ Antwort an ‚Jedes. Einzelne. Mal.‘“ korrekt. *Vermutung:* Das Skript ist für Schriftgröße 19 ausgelegt; bei 25 ist der Kopfbereich höher, deshalb überspringt `down*3` den Kommentar. Behebbar durch `shot` vor dem Scrollen oder `font_size` im Demolauf fixieren.
3. **22_hashtag zeigt 17 statt 18 Likes**, obwohl 20_liked das favorisierte Herz mit 18 zeigt. *Vermutung:* Der Hashtag-Zeitraum wird aus den Fixtures neu geladen und kennt den lokalen Like-Zustand nicht (Demo-Daten, kein Serverzustand).
4. **Zahlen im Suchtreffer weichen vom Profil ab:** Anna erscheint im Suchtreffer mit „300 Beiträge · 80 Folgt · 100 Follower“, im Profil mit „400 · 80 · 220“. *Vermutung:* unterschiedliche Fixture-Dateien (`search.json` vs. `accounts/101.json`) im Demokit, kein Programmfehler.
5. **12_quote** zeigt weiterhin nur das Bild im Screenshot; der zitierte Beitrag liegt unter dem sichtbaren Bereich. *Vermutung:* reine Viewport-Frage, funktional vorhanden.
6. **Flaggen-Emoji 🇩🇪 erscheint als „DE“** (Regional-Indicator-Fallback). Alle anderen Emojis sind farbig. *Vermutung:* Flaggen-Glyphen fehlen im eingebetteten Emoji-Font.
7. **Toast bleibt stehen:** „♥ gesetzt“ bzw. „▲ Upvote“ ist auch auf 21_profile und 26_community noch zu sehen. *Vermutung:* Die Einblendung wird beim Ansichtswechsel nicht zurückgesetzt (kosmetisch).
8. **Wortlaut im Profil:** „80 Folgt · 220 Follower“ – „Folgt“ ohne Zahl davor liest sich wie ein Verb; üblich wäre „Folgt 80“. Rein sprachlich.
9. **Video-Grundlage:** Es gibt `ffmpeg`/`ffplay`/`mpv` und libav*/libmpv, aber **kein** `/dev/video*`, **kein** `/dev/dri`, keine GStreamer-Werkzeuge. Hardware-Dekodierung müsste über `/dev/cedar_dev` (Major 150) laufen. *Vermutung:* Für eine Video-Stufe ist entweder mpv/libmpv mit Cedar-Unterstützung oder ein Software-Decode-Weg nötig; das ist vor der Umsetzung zu klären.
10. **Erster SSH-Versuch schlug fehl** („No route to host“), direkt danach lief alles. *Vermutung:* WLAN des Geräts war kurz im Ruhezustand.
11. **Keine Hänger** während der Läufe; `/tmp/safe_quit` war nicht nötig.

## Wünsche aus dem Handtest (für die Weiterentwicklung)

Diese Punkte sind **Anforderungen des Nutzers**, nicht im Testkit umgesetzt und hier nur dokumentiert – es wurde kein Code geändert:

1. **Schrift etwas größer.** Mit Stufe 2 über START → „Schriftgröße“ einstellbar; auf dem Gerät steht derzeit 25 und wird in `settings.ini` gespeichert.
2. **Konten langfristig auswählbar machen** (Account-Auswahl, z. B. mehrere Konten pro Plattform bzw. Umschalten zwischen Konten).
3. **Hashtags anklickbar machen** – in Stufe 2 über Y → „#handheld“ umgesetzt; offen ist nur noch eine direkte Auswahl im Text.
