# ResslCore AA09 · Schnellstart

**Entwickelt von Robert Ressl** · [Projektseite](https://aa09.ressl.ch) · [Platine bestellen](https://shop.ressl.ch/de/products/resslcore-aa09) · [Entwicklung unterstützen](https://buymeacoffee.com/ressl)

Die ResslCore AA09 ersetzt das WLAN-Modul AA09 (STE 361252) der **STIEBEL ELTRON WWK-I 300 Plus CH**. Die Wärmepumpe bleibt am Bedienteil steuerbar. ESPHome verbindet sie über das lokale WLAN mit Home Assistant. Die vom Originalmodul abhängigen App- und Fernwartungsfunktionen entfallen.

> **Sicherheit**
>
> Im Gerät liegt Netzspannung an. Nur eine Fachkraft darf das Gerät nach Herstellervorgaben freischalten, die Spannungsfreiheit prüfen und das Modul tauschen. USB ausschließlich an der ausgebauten und vollständig vom Gerät getrennten Platine verwenden. Die Anschlüsse haben eine gemeinsame Masse. Das Originalmodul für den Rückbau aufbewahren. Die Kompatibilität mit anderen WWK-Modellen ist offen.

## Vorbereiten und flashen

1. Modell, Stecker und Halterung mit den [Platinenangaben](../hardware/README.md) und dem [Schaltplan](../hardware/schematic.pdf) vergleichen. Für eine bereits eingerichtete Platine mit bekanntem API-Schlüssel direkt zur Einbindung in Home Assistant weitergehen.
2. Unter Linux oder auf einem Mac mit Apple Silicon [uv](https://docs.astral.sh/uv/getting-started/installation/) installieren und das Projekt laden.

   ```sh
   git clone https://github.com/ressl/aa09.git
   cd aa09
   uv sync --locked --python 3.13
   uv run python tools/new_secrets.py
   ```

3. In `esphome/secrets.yaml` die Felder `wifi_ssid` und `wifi_password` ausfüllen. Den erzeugten API-Schlüssel und die Passwörter sicher aufbewahren. Die Zeitzone in `esphome/wwk-i-300-c6.yaml` prüfen. Voreingestellt ist `Europe/Zurich`.
4. Die lose Platine mit einem USB-C-Datenkabel verbinden. D6 leuchtet grün. Den seriellen Port im folgenden Befehl anpassen.

   ```sh
   uv run esphome run esphome/wwk-i-300-c6.yaml --device /dev/ttyACM0
   ```

5. Bei fehlender USB-Erkennung SW2 (BOOT) gedrückt halten, SW1 (RESET) kurz drücken und SW2 loslassen. Das Gerät erneut auswählen. Ohne Hauptsteuerung ist **I2C Bus Online** aus. Nach dem Test USB abziehen.

## Einbinden und prüfen

Unter **Einstellungen → Geräte & Dienste** das erkannte ESPHome-Gerät hinzufügen. Alternativ den Hostnamen `stiebel-wwk-300-c6.local` oder die IP-Adresse, Port 6053 und den API-Schlüssel eintragen.

Die Fachkraft setzt die Platine anstelle des Originalmoduls in die weiße AA06-Halterung. In der dokumentierten Anlage sitzt der graue Stecker auf X101, X100 bleibt frei. Erst nach vollständigem Zusammenbau wieder einschalten. Die [Einbauaufnahme](images/installed.jpg) zeigt die Orientierung.

1. **I2C Bus Online** und steigende RX-Zähler prüfen. **Warmwasser oben (BT21)** und **Aktive Solltemperatur** mit dem Bedienteil vergleichen. Für langsamere Werte mindestens einen Abfragezyklus von 60 Sekunden abwarten.
2. Ein **neues, leeres Dashboard** anlegen und im Rohkonfigurationseditor den gesamten Inhalt von [dashboard.yaml](../homeassistant/dashboard.yaml) einfügen. Dafür sind keine Zusatzkarten nötig.
3. Bei fehlenden Entitäten das Präfix `stiebel_wwk_i_300_plus_` mit den [Entitäts-IDs](entities.md) der eigenen Installation vergleichen. Die optionale [AA09-Karte](dashboard.md) zeigt deutsche Beschriftungen, wenn Home Assistant auf Deutsch eingestellt ist.
4. Die Registerkarte **Settings** ändert Einstellungen am Gerät. Expertenfreigabe und Relaistests werden im Alltag nicht benötigt. Bei wiederkehrendem Fehler 30272 oder unerwartetem Verhalten keine weiteren Schreibversuche durchführen und die Anlage fachgerecht prüfen lassen.

[Fehlersuche](troubleshooting.md) · [Fertigungsdaten und Stückliste](manufacturing.md) · [Firmware und Zeitprogramm](firmware.md)
