# Roadmap

## Stufe 1 – Lesen (fertig, auf dem Gerät getestet am 29.11.2026)
- Mastodon, Pixelfed, Bluesky, Lemmy → gemeinsamer Feed, Filter
- HTML, Markdown, Facets; Unicode, CJK, farbige Emojis
- Bilder: JPEG, PNG, WebP, GIF (auch animiert), Raster, lange Memes, Vollbild-Betrachter
- Threads und Kommentarbäume, Link-Vorschauen, Zitate, Inhaltswarnungen, sensible Medien
- Demo-Modus, Selbsttests, Gerätetest-Skript

## Stufe 2 – Aktionen und Entdecken (fertig, wartet auf den Gerätetest)
- Liken/Favorisieren, Boosten/Reposten, Up-/Downvote (Aktionsmenü auf Y)
- Profile, Hashtag-Timelines (plattformübergreifend), Lemmy-Communities
- Suche mit Bildschirmtastatur über alle Konten

## Stufe 3 – Video
- vorher prüfen: Bibliotheken der Firmware (`probe`), Leistung des H700
- FFmpeg (nur H.264/AAC, MP4 und HLS) statisch, Software-Dekodierung bis ca. 480p,
  Ton über SDL; Bluesky-HLS in der kleinsten Auflösung, Mastodon-MP4 vorab laden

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
