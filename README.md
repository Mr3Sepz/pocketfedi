# pocketfedi

Eine Fediverse-App für **Android** und für 640×480-Linux-Handhelds (Anbernic
RG35XX SP mit muOS). Beide Versionen sind dasselbe Programm mit zwei Bedienungen:
Touch auf dem Handy, Tasten auf dem Handheld. **Mastodon, Pixelfed, Bluesky und Lemmy** erscheinen
in einem gemeinsamen, nach Zeit sortierten Feed. Der Schwerpunkt liegt auf dem
Lesen und Ansehen, besonders von Bildern und Memes.

Auf dem Handy wählst du in der Suche, **was** du suchst (Beiträge, Profile, Hashtags,
Communities) und **wo** (alle Netzwerke oder eins).

Stand: **Stufe 5**. Lesen, Threads, Bilder, Videos, Liken/Teilen/Voten, Profile,
Hashtags, Communities, Suche, Antworten, eigene Beiträge, Folgen und
Benachrichtigungen.

## Android-App

Die APK liegt unter [Releases](https://github.com/Mr3Sepz/pocketfedi/releases)
(ab Android 8, für 64-Bit-Handys). Anleitung und Technik: [docs/ANDROID.md](docs/ANDROID.md).

## Was es kann

(Tastenangaben beziehen sich auf den Handheld; auf dem Handy tippst du die Dinge an.)

- **Gemeinsamer Feed** aus allen eingerichteten Konten, sortiert nach Zeit.
  Geteilte Beiträge (Boosts und Reposts) werden zum Zeitpunkt des Teilens einsortiert.
  Mit Y filterst du nach Plattform.
- **Texte werden richtig dargestellt:** Mastodon-HTML, Lemmy-Markdown (fett, kursiv,
  Code, Zitate, Listen, Links, Spoiler-Blöcke, Tabellen) und Bluesky-Facets
  (Erwähnungen, Links, Hashtags).
- **Unicode:** Latein, Griechisch, Kyrillisch, Chinesisch, Japanisch und Koreanisch
  (WenQuanYi) sowie **farbige Emojis** (Noto Color Emoji, direkt aus den
  CBDT-Bitmaps gelesen).
- **Reihenfolge wählbar:** Neueste, Angesagt, Top 24 Stunden, Viel diskutiert, Gemischt (Konten im
  Wechsel). Beliebtheit zählt im Vergleich zum jeweiligen Netzwerk.
- **Bilder:** JPEG, PNG, **WebP**, **AVIF** (beide auch animiert) und **animierte GIFs**.
  - Im Feed wird ein einzelnes Bild ganz gezeigt. Erst sehr lange Bilder (Comics)
    werden abgeschnitten und mit „▼ langes Bild“ markiert. Mehrere Bilder erscheinen
    als Raster.
  - Im Thread siehst du alle Bilder in voller Breite und Länge.
  - Der Vollbild-Betrachter passt das Bild ein, lange Memes zeigt er automatisch in
    voller Breite. Dazu kommen Zoom, Verschieben, Blättern und der Alt-Text.
- **Threads:** Antworten bei Mastodon, Pixelfed und Bluesky, Kommentarbäume bei Lemmy,
  jeweils eingerückt.
- **Link-Vorschauen, zitierte Beiträge** (Bluesky und Mastodon 4.4+),
  **Inhaltswarnungen**, **sensible Medien** (verborgen, bis du X drückst).
- **Aktionen (Y):** Favorisieren/Boosten (Mastodon, Pixelfed), Gefällt mir/Reposten
  (Bluesky), Up-/Downvote (Lemmy). Dazu Profile der Autorin, der teilenden Person
  und aller Erwähnten, Hashtags und Lemmy-Communities aus dem Text.
- **Profile** mit Banner, Bio, Zahlen und den Beiträgen (bei Lemmy auch Kommentaren).
- **Hashtags** als gemeinsame Timeline aus Mastodon, Pixelfed und Bluesky.
  **Lemmy-Communities** mit Beschreibung und Beiträgen.
- **Suche (R2)** über die Bildschirmtastatur auf allen Konten: Profile, Hashtags,
  Communities und Beiträge. `#tag` öffnet direkt den Hashtag, `!name@instanz` die Community.
- **Schreiben:** Antworten (Y → Antworten) auf allen Plattformen, neue Beiträge
  (START → Neuer Beitrag) bei Mastodon und Bluesky, bei Lemmy in einer Community
  (Community öffnen, A → Neuer Beitrag). Eigene Tastatur mit Cursor (L1/R1),
  Zeilenumbruch und Zeichenzähler; vor dem Senden immer „Wirklich senden?“.
  Bluesky-Links, #Tags und @Erwähnungen werden als Facets mitgeschickt.
- **Folgen:** auf einem Profil A → Folgen/Entfolgen, „Folgt“- und „Follower“-Listen
  (Mastodon, Pixelfed, Bluesky); Lemmy-Communities abonnieren.
- **Mein Profil** und **Benachrichtigungen** (Erwähnungen, Antworten, Likes, Boosts,
  neue Follower) im Menü (START).
- **Mehrere Konten pro Plattform** (`[mastodon 2]`, `[bluesky arbeit]` …, optional
  `name = …`); der Filter (L2) schaltet auch zwischen einzelnen Konten um.
- **Letzte Position:** beim Start springt der Feed an die zuletzt gelesene Stelle,
  oben steht „▲ N neu“ für die neueren Beiträge darüber (`state.ini`).
- **Bild-Cache** auf der SD-Karte (Ordner `cache/`, Standard 200 MB, `image_cache_mb`).
- **Emoji-Kombinationen:** Flaggen 🇩🇪, 👩‍💻, ❤️‍🔥, Hautfarben, Keycaps – aus den
  Ligaturen der Emoji-Schrift.
- **Ohne Konto:** Mastodon und Lemmy zeigen dann öffentliche Timelines, Bluesky den
  Discover-Feed.
- **Demo-Modus** mit erfundenen Beispieldaten, offline (`--demo` oder `demo = true`).

- **Videos** (X auf einem Beitrag): MP4 von Mastodon, Pixelfed und Lemmy, HLS-Streams von
  Bluesky (kleinste Auflösung), GIF-Videos als Endlosschleife. Abgespielt wird über die
  `libmpv` der Firmware (muOS bringt sie mit), dekodiert in Software, flüssig bis 720p.
  Fehlt `libmpv`, gibt es nur das Vorschaubild.

## Einrichten

1. `pocketfedi.sh` kommt in den Ordner der Port-Startskripte (muOS: `ROMS/Ports`),
   der Ordner `pocketfedi/` in den Ports-Ordner (muOS: `/mnt/sdcard/ports`).
2. Beim ersten Start entsteht `config.ini` mit `demo = true`.
3. Trag in `config.ini` die Zugangsdaten ein und setze `demo = false`:
   - **Mastodon:** Einstellungen → Entwicklung → Neue Anwendung → „Dein Zugriffstoken“.
     Berechtigungen: `read`, zum Liken `write:favourites`, zum Boosten, Antworten und
     Posten `write:statuses`, zum Folgen `write:follows`
   - **Pixelfed:** Einstellungen → Anwendungen → Persönliches Zugriffs-Token
   - **Bluesky:** Handle und ein **App-Passwort** (Einstellungen → Datenschutz und
     Sicherheit), nicht das normale Passwort
   - **Lemmy:** Instanz, Benutzername und Passwort

Die Datei enthält Zugangsdaten. Gib sie nicht weiter und lade sie nicht ins Repo hoch
(`.gitignore` schließt `config.ini` aus).

## Tasten

| Feed und Listen | |
|---|---|
| Steuerkreuz | Beitrag wählen; lange Beiträge werden zuerst gescrollt |
| L1 / R1 | 5 Beiträge zurück / vor |
| A | Thread öffnen (in Listen: Profil, Hashtag, Community öffnen) |
| B | zurück |
| X | Bilder im Vollbild |
| Y | Aktionen: Liken, Teilen, Voten, Profile, Hashtags, Communities |
| R2 | Suche |
| L2 | Filter (nur im Feed) |
| SELECT | neu laden (nur im Feed) |
| START | Menü (Suche, Filter, Schriftgröße, sensible Medien, Status) |
| SELECT + START | beenden |

| Video | |
|---|---|
| A | Pause / weiter (am Ende: von vorn) |
| ◀ / ▶ | 5 Sekunden zurück / vor |
| ▲ / ▼ | Lautstärke (wird gespeichert) |
| L1 / R1 | vorheriges / nächstes Medium |
| SELECT | Alt-Text |
| B | zurück |

| Schreiben | |
|---|---|
| Steuerkreuz + A | Taste wählen und tippen (⏎ = neue Zeile) |
| B | Zeichen vor dem Cursor löschen |
| L1 / R1 | Cursor nach links / rechts |
| X / Y | Leerzeichen / Großbuchstabe |
| R2 | Sichtbarkeit (Mastodon: öffentlich, nicht gelistet, nur Follower) |
| START | senden (danach Bestätigung mit A) |
| SELECT | abbrechen, Entwurf bleibt erhalten |

| Bildschirmtastatur | |
|---|---|
| Steuerkreuz + A | Taste wählen und tippen |
| B | löschen (bei leerem Feld: abbrechen) |
| X / Y | Leerzeichen / Großbuchstabe |
| START | suchen |
| SELECT | abbrechen |

| Bildbetrachter | |
|---|---|
| A | ganzes Bild / an Breite anpassen |
| X / Y | hinein- / herauszoomen |
| Steuerkreuz | verschieben (mit gedrücktem R2 schneller) |
| L1 / R1 | vorheriges / nächstes Bild |
| SELECT | Alt-Text |
| B | zurück |

## Bauen

```sh
pip install ziglang
scripts/build-arm64.sh        # → dist/ (aarch64, glibc 2.28)
```

Das Skript baut SDL2 (nur zum Linken), mbedTLS, libcurl und libwebp. Die letzten drei
werden statisch eingebunden. Auf dem Gerät braucht das Programm daher nur die
`libSDL2` der Firmware und die libc.

Für Tests am PC brauchst du `libsdl2-dev`, `libcurl4-openssl-dev` und `libwebp-dev`:

```sh
cmake -B build && cmake --build build
mkdir -p run && ln -s ../assets/fonts run/fonts && ln -s ../fixtures run/fixtures && ln -s ../assets/cacert.pem run/
./build/pocketfedi --base run --test        # Selbsttests
./build/pocketfedi --base run --demo        # Demo im Fenster (Tastatur: Pfeile, Enter, Esc, x, y, q/w, s, Tab)
```

Gerätetests über SSH beschreibt [docs/DEVICE_TESTING.md](docs/DEVICE_TESTING.md).
Die Demo-Daten erzeugt `python3 tools/make_fixtures.py`.

## Lizenz

GPLv3, siehe `LICENSE`. Die Lizenzen der Schriften und Bibliotheken stehen in
[NOTICE.md](NOTICE.md).
