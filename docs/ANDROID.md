# Android-App

## Installieren
1. APK von der [Release-Seite](https://github.com/Mr3Sepz/pocketfedi/releases) laden und öffnen.
2. Android fragt nach der Erlaubnis, Apps aus dieser Quelle zu installieren. Play Protect
   kann zusätzlich warnen, weil die App nicht aus dem Play Store kommt.
3. „Konto hinzufügen“ oder „Beispiele ansehen“.

Neue Versionen lassen sich über die alte installieren, Konten bleiben erhalten.

## Anmelden
| Netzwerk | Was du brauchst |
|---|---|
| Mastodon, Pixelfed | nur den Server, zum Beispiel `mastodon.social`; die Anmeldung läuft im Browser |
| Bluesky | Handle und ein App-Passwort (Bluesky → Einstellungen → Datenschutz und Sicherheit → App-Passwörter) |
| Lemmy | Server, Benutzername, Passwort, bei Bedarf den Zwei-Faktor-Code |

Zugangsdaten liegen im privaten Speicher der App (`config.ini`, `sessions.ini`), sind von
Backups ausgenommen und gehen nur an den jeweiligen Server.

## Aufbau
- `src/` – gemeinsames C++-Programm. `ui::touch` und `ui::S()` (UiConst.h) schalten zwischen
  Handheld (1 Einheit = 1 Pixel) und Handy (Bildschirmdichte) um. `Cards.cpp` zeichnet die
  Karten für beide, `Touch.cpp` und `Accounts.cpp` sind die Handy-Oberfläche.
- `src/Platform.*` – kleine JSON-Nachrichten zwischen C++ und Android.
- `android/app/src/main/java` – Eingabeformulare, Schreiben (mit Entwürfen und Bildern),
  Videoplayer (Media3), Browser-Rückkehr, Teilen und Speichern.

## Bauen
`scripts/build-android-deps.sh` (braucht `ANDROID_NDK_HOME`), danach
`cd android && gradle assembleRelease`. Auf GitHub erledigt das `.github/workflows/android.yml`.

Der Signaturschlüssel `android/app/dev.keystore` ist öffentlich, damit jeder Build über den
vorigen passt. Er beweist also nicht, von wem eine APK stammt: nur von der Release-Seite installieren.

## Testen
- Ohne Android: `./build/pocketfedi --base DIR --touch --size 1080x2340@2.8` (Maus = Finger)
- `python3 tools/mock/test_touch.py build/pocketfedi DIR` – Oberfläche gegen einen Testserver,
  der Mastodon, Bluesky und Lemmy nachspielt (`tools/mock/server.py`)
- `tools/mock/test_android.py` – im Emulator mit echten Berührungen, dazu nur lesend echte
  öffentliche Feeds ohne Konto. Ergebnisse und Bilder: Branch `android-test`.
