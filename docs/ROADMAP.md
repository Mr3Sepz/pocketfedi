# Roadmap

## Stufe 1 – Lesen (fertig, auf dem Gerät getestet am 29.11.2026)
- Mastodon, Pixelfed, Bluesky, Lemmy → gemeinsamer Feed, Filter
- HTML, Markdown, Facets; Unicode, CJK, farbige Emojis
- Bilder: JPEG, PNG, WebP, GIF (auch animiert), Raster, lange Memes, Vollbild-Betrachter
- Threads und Kommentarbäume, Link-Vorschauen, Zitate, Inhaltswarnungen, sensible Medien
- Demo-Modus, Selbsttests, Gerätetest-Skript

## Stufe 2 – Aktionen und Entdecken (fertig, auf dem Gerät getestet)
- Liken/Favorisieren, Boosten/Reposten, Up-/Downvote (Aktionsmenü auf Y)
- Profile, Hashtag-Timelines (plattformübergreifend), Lemmy-Communities
- Suche mit Bildschirmtastatur über alle Konten

## Stufe 3 – Video (fertig, wartet auf den Gerätetest)
- libmpv der Firmware per dlopen, Software-Rendering in eine SDL-Textur, Ton über mpv
- MP4 (Mastodon, Pixelfed, Lemmy), HLS (Bluesky, kleinste Auflösung), GIF-Videos in Schleife
- Gerätetest 2c: kein nutzbarer Hardware-Decoder, Software reicht bis 720p; Ton beim
  Start aus dem Ports-Menü noch zu prüfen

## Danach – Komfort
- **Konten auswählen**: mehrere Konten pro Plattform, im Menü umschalten (Wunsch aus dem Handtest)
- Flaggen und kombinierte Emojis (👩‍💻) über die GSUB-Ligaturen der Emoji-Schrift
- Bild-Cache auf der SD-Karte (weniger Downloads nach einem Neustart)
- Gelesen-Markierung und „neue Beiträge“-Hinweis, Feed beim Start an der letzten Position
- Eigene Emojis bei Mastodon (:shortcode:) als Bilder
- Mehrere Konten pro Plattform

## Stufe 3 – Einfache Aktionen
- Liken/Favorisieren, Boosten/Reposten, Up-/Downvoten
- Lesezeichen, Link als QR-Code anzeigen (zum Öffnen am Handy)

## Später / offen
- Antworten über die Bildschirmtastatur
