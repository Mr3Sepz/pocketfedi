# Testen auf dem Handheld

`scripts/device.sh` kopiert pocketfedi per SSH aufs Gerät, führt Selbsttests,
einen Netzwerktest und einen geskripteten Durchlauf durch die Demo-Daten aus und
holt Log und Screenshots zurück. Geschrieben für muOS (Zielgerät: Anbernic
RG35XX SP). Bei anderen Firmwares setzt du `PORTS_DIR` und `SH_DIR`.

## Einmalig

1. Auf dem Handheld (muOS): WLAN verbinden, unter „Web Services“ **SSH**
   einschalten und die IP-Adresse notieren.
2. Am PC: `ssh-copy-id root@<ip>` ausführen, damit keine Passwortabfrage stört.

## Ablauf

Das Testkit-ZIP enthält `dist/` schon fertig gebaut, `scripts/build-arm64.sh` ist
also nicht nötig.

```sh
sh scripts/device.sh <ip> all 2>&1 | tee device-run.txt
```

`all` führt nacheinander aus:

| Schritt | Prüft |
|---|---|
| `deploy` | kopiert `dist/pocketfedi` und `pocketfedi.sh` (eine vorhandene `config.ini` bleibt erhalten) |
| `probe` | Firmware, Ordner, SDL, Speicher, **Uhrzeit (UTC)**, Netzwerk |
| `selftest` | `pocketfedi --test`: Text-Parser, JSON-Umwandlung, Bild-Decoder inkl. WebP und GIF |
| `net` | HTTPS mit dem eingebauten TLS-Stack zu mastodon.social, Bluesky und lemmy.world (ohne Login) |
| `demo` | geskripteter Durchlauf durch die Demo-Daten, 35 Screenshots (ab 19: Aktionen, Like, Profil, Hashtag, Tastatur, Suche, Lemmy-Vote, Community, Lemmy-Profil; ab 28: Video-Vorschau, Wiedergabe, Spulen, Pause, Lautstärke, GIF-Video, Bluesky-HLS, Lemmy-Video; 36-38: Emoji-Kombinationen, Filter auf ein einzelnes Konto, Statusseite mit zwei Mastodon-Konten; 39-52: Antworten, Schreiben, Bestätigung, Benachrichtigungen, neuer Beitrag, eigenes Profil, Follower, Entfolgen, Lemmy-Abo und neuer Lemmy-Beitrag – alles nur mit Demo-Daten) |

Weitere Befehle:

```sh
sh scripts/device.sh <ip> live    # mit der config.ini auf dem Gerät (echte Konten), 15 Screenshots, nur lesend
sh scripts/device.sh <ip> log     # log.txt vom letzten Start aus dem Ports-Menü
```

```sh
sh scripts/device.sh <ip> video   # Video-Fähigkeiten: ffmpeg/mpv, Decoder-Tempo, Hardware-Dekodierung,
                                  # je 5 s Wiedergabe auf dem Bildschirm (360p, 480p, 720p) - zuschauen!
```

Die Ergebnisse landen in `device-out/<lauf>/` (`run.log` und `shots/`).

**Während eines geskripteten Laufs keine Tasten drücken.** Das muOS-Menü läuft im
Hintergrund weiter und liest die Tasten mit. Hängt es danach, hilft
`ssh root@<ip> touch /tmp/safe_quit`.

`live` liest nur: Feed, Thread, Profil, Suche nach „fediverse“, Hashtag
#retrogaming, Benachrichtigungen, eigenes Profil, „Folgt“-Liste, Statusseite. Es liked, teilt und votet **nichts**. Das echte Liken
prüfst du von Hand (siehe unten), damit kein Skript in deinem Namen handelt.

## Was ein Mensch prüfen sollte

Die Tasten stimmen erst beim Start aus dem Ports-Menü. Über SSH fehlt das
Controller-Mapping, deshalb ersetzt der geskriptete Lauf diesen Test nicht.

1. Ports → pocketfedi starten. Beim ersten Start erscheint der Demo-Feed.
2. Steuerkreuz, A (Thread), B (zurück), X (Bild), im Bild A/X/Y/L1/R1/SELECT,
   Y (Filter), START (Menü), SELECT+START (Beenden).
3. Laufen GIFs flüssig? Ist der Text auf dem Display gut lesbar? Wenn nicht, die
   Schriftgröße mit `font_size` in `config.ini` ändern.
4. Danach echte Konten in `config.ini` eintragen, `demo = false` setzen und neu
   starten. Unter START → „Quellen & Status“ stehen pro Konto Fehler und Anzahl der
   Beiträge.
5. Aktionen: Y auf einem Beitrag → Favorisieren. Das Herz wird rosa, die Zahl steigt.
   Gegenprobe im Browser/Handy, dann mit Y → „Favorit entfernen“ zurücknehmen.
   Kommt „Token ohne Schreibrecht“, fehlt dem Mastodon-Token `write:favourites`.
6. Profil (Y → 👤), Hashtag (Y → #…), Suche (R2) einmal mit echten Daten durchgehen.
7. Video **aus dem Ports-Menü** (nur dort ist der Ton sicher verfügbar): Demo-Beitrag
   „Kurzes Testvideo mit Ton“ → X. Ist ein Ton zu hören? Läuft das Bild flüssig?
   Lautstärke mit hoch/runter, Spulen mit links/rechts, Pause mit A. Danach ein echtes
   Video aus dem Feed (Mastodon/Bluesky). Steht unten „kein Ton“, kam mpv nicht an das
   Audiogerät.
7b. Ruckeln: Steht unten im Video „… verworfen“, wurden Bilder ausgelassen. Notieren,
   bei welcher Auflösung (unten z. B. „720p“). Zum Vergleich in config.ini unter [video]
   `fast = false` setzen und dasselbe Video noch einmal ansehen.
8. Letzte Position: im echten Feed ein paar Beiträge nach unten gehen, pocketfedi über
   START → Beenden schließen, neu starten. Der Feed sollte beim gleichen Beitrag stehen,
   oben „▲ N neu“, wenn inzwischen Neues kam. Einmal auch mit SELECT+START beenden.
9. Bild-Cache: beim zweiten Start sollten Bilder sofort da sein (in log.txt steht beim
   Start „Bild-Cache: N Dateien, X MB“).
11. Schreiben (nur von Hand, mit echten Konten): einen eigenen Testbeitrag posten
    (START → Neuer Beitrag), auf ihn antworten (Y → Antworten), ihn danach im Browser
    löschen. Jeweils vor dem Senden erscheint „Wirklich senden?“. Lemmy: in einer
    Test-Community oder als Kommentar. Mastodon-Token braucht `write:statuses`,
    Folgen braucht `write:follows`.
12. Folgen: auf einem Profil A → „Folgen“/„Entfolgen“ einmal hin und zurück.
10. Optional mehrere Konten: zweiten Abschnitt z. B. `[mastodon 2]` mit `name = …`
    eintragen; L2 zeigt dann „Mastodon: <name>“.

## Ergebnisse festhalten

Bitte als `docs/device-results/<datum>-rg35xxsp-muos-<stufe>.md` anlegen, mit:
System (`probe`), Ergebnis von `selftest` und `net`, Auffälligkeiten auf den
Screenshots, Beobachtungen aus dem Handtest. Die Screenshots und `device-run.txt`
gehören ins Ergebnis-ZIP.

## Ohne Gerät testen

```sh
SDL_VIDEODRIVER=dummy SSH_CMD="sh -c" PORTS_DIR=/tmp/dev/ports SH_DIR=/tmp/dev/sh \
  DIST=<dist mit x86-Binary> scripts/device.sh fake demo
```
