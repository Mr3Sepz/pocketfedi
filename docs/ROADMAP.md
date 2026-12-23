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

## Stufe 3 – Video (fertig, getestet; Ton aus dem Ports-Menü funktioniert)
- 4b: schnelles H.264-Dekodieren (`[video] fast`), CPU-Boost während Videos, Anzeige der
  Auflösung und verworfener Bilder
- libmpv der Firmware per dlopen, Software-Rendering in eine SDL-Textur, Ton über mpv
- MP4 (Mastodon, Pixelfed, Lemmy), HLS (Bluesky, kleinste Auflösung), GIF-Videos in Schleife
- Gerätetest 2c: kein nutzbarer Hardware-Decoder, Software reicht bis 720p; Ton beim
  Start aus dem Ports-Menü noch zu prüfen

## Stufe 4 – Komfort (fertig, auf dem Gerät getestet am 05.12.2026)
- mehrere Konten pro Plattform, Filter pro Konto
- Flaggen und kombinierte Emojis über die GSUB-Ligaturen der Emoji-Schrift
- Bild-Cache auf der SD-Karte
- Feed startet an der letzten Position, „▲ N neu“

## Stufe 5 – Schreiben und soziales Netz (fertig, wartet auf den Gerätetest)
- Antworten, eigene Beiträge (Mastodon, Bluesky, Lemmy in Communities), Bestätigung vor dem Senden
- Folgen/Entfolgen, Follower-/Folgt-Listen, Lemmy-Communities abonnieren
- Mein Profil, Benachrichtigungen

## Android-App 0.2 (Dezember 2026)
- Touch-Oberfläche im selben Programm (`src/Touch.cpp`, `src/Accounts.cpp`), dazu Android-Bildschirme
  für Texteingabe, Video und Anmeldung (`android/`)
- Anmeldung in der App (Mastodon/Pixelfed über den Browser), gespeicherte Sitzungen,
  automatische Erneuerung bei Bluesky und Lemmy
- Bilder anhängen, Umfragen, gespeicherte Beiträge, eigene Beiträge löschen, eigene Emojis

## Als Nächstes: Übernahme auf den Handheld
Bereits im gemeinsamen Code und damit auch auf dem Handheld: gespeicherte und erneuerte Sitzungen,
ein Netzwerk-Thread pro Konto (ein langsamer Server hält die anderen nicht mehr auf), Speichern,
Löschen, Umfragen, Schutz vor doppeltem Senden, Sichtbarkeit von Antworten, eigene Emojis.
Offen: Gerätetest, Anmeldung auf dem Gerät ohne config.ini, PortMaster-Release.
