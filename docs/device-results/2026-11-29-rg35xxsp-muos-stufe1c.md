# pocketfedi Stufe 1c — Gerätetest Anbernic RG35XX SP (muOS)

- **Datum:** 2026-11-29
- **Testkit:** pocketfedi-testkit-stufe1c.zip (dist/ fertig gebaut, aarch64)
- **Gerät:** Anbernic RG35XX SP, Hostname `muos-832412`
- **IP beim Test:** 192.168.18.153 (Startprompt nennt weiterhin 192.168.178.68 – siehe „Abweichungen“)
- **Host-System:** Linux (Freedesktop SDK 26.08 / Flatpak-Runtime), Kernel 7.0.0-44-generic, erik-ThinkPad-L13-Yoga-Gen-4
- **Zugang:** SSH als `root`, Login über vorhandenen Schlüssel `~/.ssh/id_ed25519_device`
- **Testablauf:** `sh scripts/device.sh 192.168.18.153 all` (deploy, probe, selftest, net, demo), dann `live` mit der bereitgestellten `config.ini` (nur Mastodon aktiv), danach `run --demo --fullscreen --frames 3000` mit Speichermessung sowie ein geskripteter Test der neuen Menü-Funktion „Schriftgröße“

## Tabelle „System“ (aus probe)

| Punkt | Wert |
|---|---|
| Firmware | MustardOS `2601.0 (JACARANDA)` (ID `muos`) |
| Kernel | `Linux muos-832412 4.9.170 #11 SMP PREEMPT Wed Dec 24 23:14:11 CST 2025 aarch64 muOS/2 NeXT` |
| Ports-Ordner | `/mnt/sdcard/ports` (Spiel: `/mnt/sdcard/ports/pocketfedi`) |
| Startskripte | `/mnt/sdcard/ROMS/Ports` |
| SDL | `libSDL2-2.0.so.0.2800.5` (SDL 2.0.28), dazu SDL2_image 2.0.8, SDL2_ttf 2.0.22, SDL2_mixer 2.0.6, SDL2_net 2.0.2, SDL2_gfx 1.0.0 |
| RAM | 973 MB gesamt, 332 MB frei, 753 MB verfügbar, kein Swap |
| Uhrzeit (Gerät, UTC) | `Sun Nov 29 16:45:34 UTC 2026` |
| Uhrzeit (Host, UTC) | `16:45:3x`, Nachmessung 16:51:39 = 16:51:39 |
| **Uhrzeitabweichung** | **0 s** (Statuszeile im Programm zeigt „Uhr +0s“) |
| Netzwerk | `wlan0` 192.168.18.153/24 (DHCP), Loopback 127.0.0.1 |
| DNS | 192.168.18.1 (+ IPv6: `fd00::5e49:…`, `2003:cf:…`) |

## Tabelle „Läufe“

| Schritt | Exit-Code | Bemerkung |
|---|---|---|
| deploy | 0 | neuer Build 1c kopiert; vorhandene `config.ini` blieb erhalten, danach durch die bereitgestellte `config.ini` ersetzt (MD5 vor/nach dem Kopieren gleich, Inhalt nie gelesen/ausgegeben) |
| probe | 0 | siehe Systemtabelle |
| selftest | 0 | `64 ok, 0 failed` |
| net | 0 | alle drei URLs `status 200` |
| demo | 0 | `exit code 0`, 18 Screenshots |
| live | 0 | `exit code 0`, 4 Screenshots, 29 Beiträge |
| run 2 (`--demo --fullscreen --frames 3000`) | 0 | `exit code 0`, Speichermessung |
| Schriftgröße-Test (geskriptet, temporäre Config) | 0 | 19 → 22 → 21, wirkt sofort; Menüpunkt vorhanden |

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
posts: 24, glyphs: 619, images: 22.8 MB
shot shots/01_feed.png … shot shots/18_status.png
exit code 0
```

Zweiter Lauf (`--frames 3000`):

```
renderer: opengles2, output 640x480, max texture 8192x8192
posts: 24, glyphs: 229, images: 1.8 MB
exit code 0
```

Im `run.log` von demo und live gibt es außer der Renderer-Zeile und `posts:` **keine** Zeilen mit „image“, „texture“, „error“ oder „Fehler“.

## live (echtes Konto, nur Mastodon aktiv)

```
renderer: opengles2, output 640x480, max texture 8192x8192
posts: 29, glyphs: 264, images: 1.9 MB
shot shots/01_live.png … shot shots/04_status.png
exit code 0
```

## Tabelle „Screenshots“ (demo)

| Nr. | Name | Wie erwartet? | Auffälligkeit |
|---|---|---|---|
| 01 | 01_feed | ja | Feed mit Link-Vorschau; Schrift jetzt größer (Standard 19), alles sauber umbrochen |
| 02 | 02_meme | ja | Lemmy-Meme in voller Breite; unteres Ende liegt unter dem sichtbaren Bereich und ist durch Scrollen erreichbar |
| 03 | 03_thread | ja | Thread mit Bild in voller Breite, Kopf „pocketfedi · Jedes. Einzelne. Mal.“ |
| 04 | 04_comments | ja | Lemmy-Kommentarbaum, zwei Ebenen eingerückt (handheld_hans → pixelpeter), Zähler sichtbar |
| 05 | 05_viewer | ja | Vollbild-Betrachter; das 900×760-Bild ist jetzt **komplett** sichtbar (schwarze Ränder links/rechts) |
| 06 | 06_grid | ja | 2×2-Raster mit „ALT“-Kennzeichnungen |
| 07 | 07_comic | ja | Comic abgeschnitten **mit sichtbarem Hinweis** „▼ langes Bild · X“ oben rechts (**behoben gegenüber Stufe 1**) |
| 08 | 08_comic_viewer | ja | Comic in voller Breite, Statuszeile „1/1 · 720×2600“ |
| 09 | 09_pan | ja | Weiter unten im Comic (Ausschnitt „Lemmy: 300 Kommentare“) |
| 10 | 10_fit | ja | Ganzer Comic schmal und zentriert mit schwarzen Rändern |
| 11 | 11_bsky_thread | ja | Bluesky-Thread mit genau 2 Antworten (Tom, Eva) |
| 12 | 12_quote | teilweise | Bild (Sticker) füllt den Bildschirm; der zitierte Beitrag liegt darunter außerhalb des Screenshots – unverändert zu Stufe 1 |
| 13 | 13_webp | ja | WebP-Meme (800×800) korrekt und farbig |
| 14 | 14_cw | ja | Markdown (fett, Liste, Inline-Code, Blockzitat) und Spoiler-Block korrekt, bei Schrift 19 noch vollständig im Bild |
| 15 | 15_unicode | ja | Japanisch, Griechisch, Kyrillisch sauber, farbige Emojis; Text bricht auf zwei Zeilen um, keine Kästchen |
| 16 | 16_filter | ja | Kopfzeile „pocketfedi · Mastodon“, Pille „Filter: Mastodon“ mittig unten |
| 17 | 17_menu | ja | Menü enthält jetzt **„Schriftgröße: ◀ 19 ▶“** (neu in 1c) |
| 18 | 18_status | ja | Quellen & Status jetzt **deckend und sauber** (kein Durchscheinen, keine überlappende Filter-Pille); Fußzeile mit „API-Anfragen: 13 · Bilder: 23 MB … · Uhr +0s“ (**verbessert gegenüber Stufe 1**) |

## Tabelle „Screenshots“ (live)

| Nr. | Name | Wie erwartet? | Auffälligkeit |
|---|---|---|---|
| 01 | 01_live | ja | echter Mastodon-Feed, 3 Beiträge sichtbar (deutsch/englisch), Avatare und Hashtags korrekt |
| 02 | 02_live | ja | Auswahl eins weiter gewandert (zweiter Beitrag hervorgehoben) |
| 03 | 03_live | ja | Beitrag mit Bild (Pixel-Art), Link und Hashtags sauber dargestellt |
| 04 | 04_status | ja | **Mastodon mastodon.social · ok · 29 Beiträge**; Fuß „API-Anfragen: 1 · Bilder: 2 MB im Speicher, 0 laden · 1,7 MB geladen · Uhr +0s“. Nur Mastodon aktiv, weil die bereitgestellte `config.ini` nur Mastodon eingeschaltet hat (Pixelfed/Bluesky/Lemmy `enabled = false`) – kein Fehler |

Auf keinem Screenshot sind Token, Passwörter oder Zugangsdaten zu sehen; im Feed stehen nur öffentliche Beitrags-Handles.

## Menü „Schriftgröße“ (neu in 1c, geskriptet geprüft)

- Menü zeigt „Schriftgröße: ◀ 19 ▶“; dreimal rechts → 22, einmal links → 21.
- Die Änderung wirkt **sofort** nach dem Schließen des Menüs (Screenshots `1_before` 19 / `2_menu` 22 / `3_after` 21).
- Getestet mit einer temporären Konfiguration; die bereitgestellte `config.ini` auf dem Gerät blieb unverändert (MD5 `237898a7…`, 235 Bytes vor und nach allen Tests).
- **Die Änderung wird nicht in die Konfigurationsdatei zurückgeschrieben:** nach `quit` stand im Testfile weiterhin `font_size = 19`. Offen, ob der reguläre Weg (SELECT+START bzw. Beenden über das Ports-Menü) speichert – das ist ein Punkt für den Handtest.

## Speicher (zweiter Lauf, `--frames 3000`)

Per zweiter SSH-Sitzung `grep VmRSS /proc/$(pidof pocketfedi)/status`, Abtastung alle ~3 s:

| Zeit (UTC) | VmRSS |
|---|---|
| 16:48:17 | 59 044 kB (Start) |
| 16:48:22 | 126 852 kB |
| 16:48:28 – 16:49:08 | 127 104 → 130 640 → 130 880 kB (Bilder laden) |
| 16:49:13 | 126 768 kB |
| 16:49:17 | Prozess beendet |

Über rund 40 s im Bereich 126–131 MB ohne monotones Wachstum → **kein Hinweis auf ein Speicherleck**.

## Abweichungen und offene Punkte

1. **IP-Adresse:** Startprompt nennt `192.168.178.68`, tatsächlich ist das Gerät `192.168.18.153`. Getestet wurde gegen 192.168.18.153. *Vermutung:* veraltete IP im Prompt.
2. **Schriftgröße wird nicht gespeichert.** Im Menü änderbar und sofort wirksam, aber nach `quit` blieb `font_size` in der Testkonfiguration bei 19. *Vermutung:* Die Einstellung gilt nur zur Laufzeit; dauerhaft müsste sie in `config.ini` stehen. Ob der normale Beenden-Weg speichert, ist offen (Handtest).
3. **Kein Persistenz-/Speicherfehler gefunden**, aber auch kein Langzeittest über Stunden – der `--frames 3000`-Lauf deckt ca. 40 s ab.
4. **12_quote** zeigt weiterhin nur das Bild im Screenshot; der zitierte Beitrag liegt unterhalb des sichtbaren Bereichs. *Vermutung:* reine Viewport-Frage, kein Fehler (funktional im Thread vorhanden).
5. **Flaggen-Emoji 🇩🇪 erscheint als „DE“** (Regional-Indicator-Fallback). Alle anderen Emojis sind farbig. *Vermutung:* Flaggen-Glyphen fehlen im eingebetteten Emoji-Font.
6. **02_meme**: unteres Bildende liegt unter der Fußleiste (normaler Scroll-Zustand, kein „langes Bild“, da 900×760 unter der Comic-Schwelle liegt).
7. **Nur Mastodon in `live`**, weil die bereitgestellte `config.ini` nur Mastodon aktiviert. Sobald die anderen Dienste eingetragen sind, lohnt ein erneuter `live`-Lauf zur Prüfung der Statusseite pro Quelle.
8. **Kleinigkeit:** `--script` kennt keinen Schritt `select+start` (Meldung `script: unknown step 'select+start'`), der Lauf lief danach normal zu Ende. Nur für künftige Skripte relevant.

## Wünsche aus dem Handtest (für die Weiterentwicklung)

Diese Punkte sind **Anforderungen des Nutzers**, nicht im Testkit umgesetzt und hier nur dokumentiert – es wurde kein Code geändert:

1. **Schrift etwas größer.** In 1c jetzt über START → „Schriftgröße“ einstellbar (Standard 19); im Test wirkte die Änderung sofort. Offen bleibt das dauerhafte Speichern (Punkt 2 oben).
2. **Konten langfristig auswählbar machen** (Account-Auswahl, z. B. mehrere Konten pro Plattform bzw. Umschalten zwischen Konten).
3. **Hashtags anklickbar machen** (Tippen/A auf `#Hashtag` öffnet die gefilterte Ansicht dazu). Aktuell werden Hashtags nur farblich hervorgehoben dargestellt.
