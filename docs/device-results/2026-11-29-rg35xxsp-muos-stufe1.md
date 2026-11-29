# pocketfedi Stufe 1 — Gerätetest Anbernic RG35XX SP (muOS)

- **Datum:** 2026-11-29
- **Testkit:** pocketfedi-testkit-stufe1.zip (dist/ fertig gebaut, aarch64)
- **Gerät:** Anbernic RG35XX SP, Hostname `muos-832412`
- **IP beim Test:** 192.168.18.153 (im Startprompt stand 192.168.178.68 – siehe „Abweichungen“)
- **Host-System:** Linux (Freedesktop SDK 26.08 / Flatpak-Runtime), Kernel 7.0.0-44-generic, erik-ThinkPad-L13-Yoga-Gen-4
- **Zugang:** SSH als `root`, Login über vorhandenen Schlüssel `~/.ssh/id_ed25519_device` (kein Passwort nötig)
- **Testablauf:** `sh scripts/device.sh 192.168.18.153 all` (deploy, probe, selftest, net, demo), danach ein zweiter Lauf `run --demo --fullscreen --frames 3000` mit Speicher-Messung

## Tabelle „System“ (aus probe)

| Punkt | Wert |
|---|---|
| Firmware | MustardOS `2601.0 (JACARANDA)` (ID `muos`) |
| Kernel | `Linux muos-832412 4.9.170 #11 SMP PREEMPT Wed Dec 24 23:14:11 CST 2025 aarch64 muOS/2 NeXT` |
| Ports-Ordner | `/mnt/sdcard/ports` (Spiel: `/mnt/sdcard/ports/pocketfedi`) |
| Startskripte | `/mnt/sdcard/ROMS/Ports` |
| SDL | `libSDL2-2.0.so.0.2800.5` (SDL 2.0.28), zusätzlich SDL2_image 2.0.8, SDL2_ttf 2.0.22, SDL2_mixer 2.0.6, SDL2_net 2.0.2, SDL2_gfx 1.0.0 |
| RAM | 973 MB gesamt, 471 MB frei, 830 MB verfügbar, kein Swap |
| Uhrzeit (Gerät, UTC) | `Sun Nov 29 16:23:29 UTC 2026` |
| Uhrzeit (Host, UTC) | `Sun Nov 29 16:23:24 UTC 2026` |
| **Uhrzeitabweichung** | **≈ +5 s (Gerät vor Host)** — unkritisch, weit unter der 5-Minuten-Grenze für TLS |
| Netzwerk | `wlan0` 192.168.18.153/24 (DHCP), Loopback 127.0.0.1 |
| DNS | 192.168.18.1 (+ IPv6: `fd00::5e49:…`, `2003:cf:…`) |

## Tabelle „Läufe“

| Schritt | Exit-Code | Bemerkung |
|---|---|---|
| deploy | 0 | `dist/pocketfedi` nach `/mnt/sdcard/ports/pocketfedi` kopiert, `pocketfedi.sh` nach `/mnt/sdcard/ROMS/Ports`; vorhandene `config.ini` blieb unangetastet |
| probe | 0 | siehe Systemtabelle |
| selftest | 0 | `64 ok, 0 failed` |
| net | 0 | alle drei URLs `status 200` |
| demo | 0 | `exit code 0`, 18 Screenshots |
| run 2 (`--demo --fullscreen --frames 3000`) | 0 | `exit code 0`, für Speichermessung |

## selftest (wörtlich)

```
64 ok, 0 failed
```

## net (wörtlich, gekürzt auf die Kopfzeilen)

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

Alle drei Ziele: **status 200**, keine Zertifikats- oder DNS-Fehler.

## demo / Renderer

```
renderer: opengles2, output 640x480, max texture 8192x8192
posts: 24, glyphs: 576, images: 22.8 MB
shot shots/01_feed.png … shot shots/18_status.png
exit code 0
```

Zweiter Lauf (`--frames 3000`, ohne Skript-Navigation):

```
renderer: opengles2, output 640x480, max texture 8192x8192
posts: 24, glyphs: 209, images: 1.8 MB
exit code 0
```

Im `run.log` kommen außer der Renderer-Zeile und `posts:` **keine** Zeilen mit „image“, „texture“, „error“ oder „Fehler“ vor.

## Tabelle „Screenshots“

| Nr. | Name | Wie erwartet? | Auffälligkeit |
|---|---|---|---|
| 01 | 01_feed | ja | Feed mit Link-Vorschau-Karte („Erfahrungen mit dem RG35XX SP“), Kopfzeile „pocketfedi · Alle“, Plattform-Pille „Mastodon“, Fußleiste mit Tasten. Nächster Beitrag (Lemmy) beginnt am unteren Rand – normal. |
| 02 | 02_meme | ja | Lemmy-Meme 900×760 wird in voller Breite gezeigt; unteres Ende liegt unter dem sichtbaren Bereich und ist durch Scrollen erreichbar (kein Abschneide-Hinweis, da kein „langes Bild“). |
| 03 | 03_thread | ja | Thread-Ansicht, Bild in voller Breite, Kopf „pocketfedi · Jedes. Einzelne. Mal.“ |
| 04 | 04_comments | ja | Lemmy-Kommentarbaum, zwei Ebenen sichtbar eingerückt (handheld_hans → pixelpeter), Zähler (▲1,5k / 87, ▲120 / 2, ▲45 / 1) |
| 05 | 05_viewer | ja | Vollbild-Betrachter, Statuszeile „1/1 · 900×760 · A Anpassen X/Y Zoom L/R Bild B zurück“; Bild auf Breite skaliert (640×540), dadurch oben/unten leicht beschnitten |
| 06 | 06_grid | ja | 2×2-Raster mit vier Bildern, „ALT“-Kennzeichnungen, Post „Ein paar Skizzen vom Wochenende“ |
| 07 | 07_comic | **teilweise** | Comic (720×2600) wird abgeschnitten, aber der erwartete Hinweis „▼ langes Bild“ ist **nicht sichtbar** – das Bild endet ohne Markierung direkt an der Fußleiste (siehe Abweichungen) |
| 08 | 08_comic_viewer | ja | Comic in voller Breite, Statuszeile „1/1 · 720×2600“, oben angesetzt |
| 09 | 09_pan | ja | Weiter unten im Comic (Ausschnitt „Lemmy: 300 Kommentare“) |
| 10 | 10_fit | ja | Ganzer Comic schmal und zentriert mit schwarzen Rändern (A = Anpassen) |
| 11 | 11_bsky_thread | ja | Bluesky-Thread mit genau 2 Antworten (Tom, Eva), Hashtag und Erwähnung farblich abgesetzt |
| 12 | 12_quote | **teilweise** | Bild (Sticker 500×500 → 640×640) füllt den Bildschirm; der zitierte Beitrag liegt darunter außerhalb des Screenshots – im Bild selbst also nicht zu sehen |
| 13 | 13_webp | ja | WebP-Meme (800×800) korrekt dekodiert und farbig dargestellt |
| 14 | 14_cw | ja | Lemmy-Beitrag mit Markdown: fett, Aufzählung, Inline-Code, Blockzitat; Spoiler-Block „Lange Liste meiner Spiele“ mit Inhalt |
| 15 | 15_unicode | ja | Japanisch, Griechisch, Kyrillisch sauber, farbige Emojis (🤝 ❤️); keine Kästchen/ToFu. Nur die Deutschland-Flagge erscheint als Buchstaben „DE“ |
| 16 | 16_filter | ja | Kopfzeile „pocketfedi · Mastodon“, Pille „Filter: Mastodon“ mittig unten, nur Mastodon-Beiträge |
| 17 | 17_menu | ja | Menü: Neu laden, Filter ◀ Mastodon ▶, Sensible Medien: verbergen, Quellen & Status, Beenden |
| 18 | 18_status | ja | Quellen & Status: Mastodon 9 Beiträge, Pixelfed 2, Bluesky 7, Lemmy 6 – alle „ok · Ende erreicht“; Fuß „Bilder: 23 MB im Speicher, 0 laden · 0,4 MB g…“ (Rest vom Filter-Streifen überdeckt) |

## Speicher (zweiter Lauf, `--frames 3000`)

Per zweiter SSH-Sitzung `grep VmRSS /proc/$(pidof pocketfedi)/status`, Abtastung alle ~2 s:

| Zeit (UTC) | VmRSS |
|---|---|
| 16:25:44 | kein Prozess (alter Lauf war beendet) |
| 16:25:47 | 122 976 kB (Start) |
| 16:25:51 | 130 636 kB (Maximum, Bilder werden geladen) |
| 16:25:55 | 126 796 kB |
| 16:25:59 – 16:26:34 | 126 796 kB, konstant über ~35 s |
| 16:26:37 | Prozess beendet |

Kein Wachstum über die Laufzeit → **kein Hinweis auf Speicherleck**. Der Wert pendelt sich nach dem Laden der Bilder ein.

Hinweis: Der erste (volle `demo`-)Lauf war bereits mit `exit code 0` beendet, bevor der zweite Lauf gestartet wurde (Abtastung 16:25:44: „kein Prozess“). Es liefen nie zwei Instanzen gleichzeitig.

## Abweichungen und offene Punkte

1. **IP-Adresse:** Der Startprompt nennt `192.168.178.68`, die Nutzerangabe und das Gerät selbst sind `192.168.18.153`. Getestet wurde gegen 192.168.18.153. *Vermutung:* veraltete IP im Prompt.
2. **Hinweis „▼ langes Bild“ fehlt in 07_comic.** Der String ist im Binary vorhanden (`▼ langes Bild · X`), wird aber im Feed-Screenshot nicht gezeichnet; das lange Bild endet ohne Markierung an der Fußleiste. *Vermutung:* Der Hinweis wird unten am Bild gezeichnet, das hier über den sichtbaren Bereich hinausreicht, und fällt dadurch unter den sichtbaren Bereich bzw. hinter die Fußleiste – also ein Layout-/Clip-Problem, kein fehlender Text.
3. **Vollbild-Betrachter beschneidet knapp.** 900×760 wird auf Breite skaliert (640×540) und dadurch oben/unten leicht angeschnitten; das ist laut README gewollt („lange Memes automatisch in voller Breite“), per A wäre die Einpassung erreichbar. *Vermutung:* Grenzfall der „langes Bild“-Erkennung (Seitenverhältnis nur knapp über 4:3).
4. **12_quote zeigt den zitierten Beitrag nicht im Screenshot**, weil das Bild den Bildschirm füllt. Funktional vermutlich vorhanden (Quote-Block unter dem Bild), im Standbild aber nicht prüfbar. *Vermutung:* reine Viewport-Frage, kein Fehler.
5. **Statusseite (18_status) ist halbtransparent** über dem Feed; Titel „Quellen & Status“ überlagert die Kopfleiste, und die Pille „Filter: Mastodon“ bleibt sichtbar und schneidet die Fußzeile ab. Lesbar, aber optisch unsauber. *Vermutung:* Overlay ohne eigenen Hintergrund und ohne Unterdrückung des Filter-Badges.
6. **Flaggen-Emoji 🇩🇪 wird als „DE“ dargestellt** (Regional-Indicator-Fallback). Alle anderen Emojis sind farbig. *Vermutung:* Im eingebetteten Emoji-Font fehlen die Flaggen-Glyphen (bewusst schlank gehaltener Font).
7. **Kleinigkeiten:** In 02_meme/05_viewer ist „WENN DER AKKU 1% HAT“ am linken/rechten Rand angeschnitten, weil das Bild breiter als der Textbereich ist – das ist Quellbild, kein Renderfehler. 01_feed zeigt den Folgebenachrichtigungs-Anfang nur teilweise (normaler Scroll-Zustand).

8. **`font_size` wirkt im Demo-Modus nicht.** Mit `--config` und Werten 8, 12, 17, 19, 21, 26, 999 entstehen pixelgleiche Screenshots; `fixtures/demo.ini` setzt fest `font_size = 17` und überschreibt damit die `config.ini`. Gegenprobe im Nicht-Demo-Pfad (eigene Config mit `demo = false` und `demo://`-Instanzen): 8 vs. 24 ergibt sichtbar unterschiedliche Schrift, die Einstellung greift dort also. *Vermutung:* Demo-Modus lädt `fixtures/demo.ini` als vollständige Konfiguration statt sie nur zu ergänzen. Für den Handtest heißt das: solange `demo = true` ist, lässt sich die Schriftgröße nicht ändern; mit echten Konten (`demo = false`) sollte sie greifen.

Sonst: selftest vollständig grün, alle drei Netzzugriffe 200, Renderer opengles2 mit 640×480, Demo-Lauf ohne Fehlerzeilen, Speicher stabil.

## Wünsche aus dem Handtest (für die Weiterentwicklung)

Diese Punkte sind **Anforderungen des Nutzers**, nicht im Testkit umgesetzt und hier nur dokumentiert – es wurde kein Code geändert:

1. **Schrift etwas größer.** Der Text ist „gerade so ok“; ein bis zwei Stufen mehr wären erwünscht. Beobachtung dazu siehe Abweichung 8 (`font_size` greift im Demo-Modus nicht). Empfehlung für die Umsetzung: `font_size` auch im Demo-Modus aus der `config.ini` übernehmen und einen gut lesbaren Standard knapp über 17 wählen.
2. **Konten langfristig auswählbar machen** (Account-Auswahl, z. B. mehrere Konten pro Plattform bzw. Umschalten zwischen Konten).
3. **Hashtags anklickbar machen** (Tippen/A auf `#Hashtag` öffnet die gefilterte Ansicht dazu). Aktuell werden Hashtags nur farblich hervorgehoben dargestellt.

Beides sind Erweiterungen für spätere Stufen; im Test der Stufe 1 war das Verhalten wie dokumentiert (nicht klickbar, keine Kontoauswahl).
