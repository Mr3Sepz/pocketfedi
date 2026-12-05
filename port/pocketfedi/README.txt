pocketfedi - Mastodon, Pixelfed, Bluesky und Lemmy in einem Feed
=================================================================

Installation
  pocketfedi.sh  -> in den Ordner mit den Port-Startskripten (muOS: ROMS/Ports)
  pocketfedi/    -> in den Ports-Ordner (muOS: /mnt/sdcard/ports)

Beim ersten Start wird config.ini aus config.example.ini angelegt, mit
demo = true (Beispieldaten). Zugangsdaten eintragen und demo = false setzen.

Tasten (Feed)
  Steuerkreuz      Beitrag wählen / in langen Beiträgen scrollen
  L1 / R1          5 Beiträge zurück / vor
  A                Thread mit Antworten bzw. Kommentaren öffnen
  X                Bilder des Beitrags im Vollbild
  Y                Aktionen: Liken/Teilen/Voten, Profile, Hashtags, Communities
  B                zurück
  R2               Suche (Bildschirmtastatur: A tippen, B löschen, START suchen)
  L2               Filter: Alle / Mastodon / Bluesky / Lemmy / Pixelfed
  SELECT           neu laden
  START            Menü (Suche, Filter, Schriftgröße, sensible Medien, Status)
  SELECT + START   beenden

Tasten (Bildbetrachter)
  A                ganzes Bild / an Breite anpassen (lange Memes)
  X / Y            hinein- / herauszoomen
  Steuerkreuz      verschieben (R2 gedrückt = schneller)
  L1 / R1          vorheriges / nächstes Bild
  SELECT           Alt-Text (Bildbeschreibung) ein/aus
  B                zurück

Schreiben (Y -> Antworten, START -> Neuer Beitrag)
  A Taste, B löschen, L1/R1 Cursor, X Leerzeichen, Y Großbuchstabe,
  R2 Sichtbarkeit, START senden (mit Bestätigung), SELECT abbrechen

Tasten (Video)
  A                Pause / weiter
  links / rechts   5 Sekunden zurück / vor
  hoch / runter    Lautstärke
  L1 / R1          vorheriges / nächstes Medium
  B                zurück

Probleme
  log.txt in diesem Ordner enthält Fehlermeldungen.
  Zertifikatsfehler: meist stimmt die Uhrzeit des Geräts nicht (WLAN an, Uhr
  über NTP stellen lassen).
