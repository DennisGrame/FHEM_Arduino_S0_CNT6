# HB-ES-S0-CNT6 V2.0 – 6-fach S0-Stromzähler per LAN für FHEM

[![License: CC BY-NC-SA 4.0](https://img.shields.io/badge/License-CC%20BY--NC--SA%204.0-lightgrey.svg)](LICENSE)
[![Platform: Arduino UNO R3](https://img.shields.io/badge/Arduino-UNO%20R3%20(ATmega328P)-00979D.svg)](#1-hardware--verdrahtung)
[![Ethernet: W5500](https://img.shields.io/badge/Ethernet-Shield%202%20(W5500)-blue.svg)](#1-hardware--verdrahtung)
[![FHEM: HTTPMOD](https://img.shields.io/badge/FHEM-HTTPMOD%20V1%2FV2-orange.svg)](#4-einbindung-in-fhem)

Erweiterte Arduino-Firmware **V2.0** für **Arduino UNO R3 + Arduino Ethernet Shield 2 (W5500)** zum direkten Auslesen von bis zu **6 S0-Stromzählern per LAN in FHEM (`HTTPMOD`)** – basierend auf Tom Majors [HB-ES-S0-CNT6 V1.00](https://github.com/TomMajor/SmartHome/tree/master/HB-ES-S0-CNT6).

Statt grober **360-W-Stufen** (1 Wh pro 10-s-Poll) liefert V2.0 eine **~1-W-Echtzeit-Leistungsmessung** über den Millisekunden-Abstand der S0-Impulse – bei **100 % Abwärtskompatibilität** zu bestehenden V1-EEPROM-Zählerständen und FHEM-Konfigurationen.

> **Support & Diskussion:** Fragen, Feedback und Erfahrungsberichte bitte direkt im zugehörigen FHEM-Forum-Thread:
> [Arduino 6fach S0-Stromzähler per LAN: HB-ES-S0-CNT6 Abwandlung (forum.fhem.de)](https://forum.fhem.de/index.php?topic=138857.0)

---

## Was ist neu in V2.0 gegenüber V1.00?

| Bereich | V1.00 (Original auf UNO R3) | V2.0 (dieses Repository) |
|---|---|---|
| **Live-Leistung (1.000 Imp./kWh)** | Grobe **360-W-Stufen** bei 10-s-Polling (`0 / 360 / 720 W`) | **~1-W-Echtzeitauflösung** per ms-Impulsabstand (`Power_1..6`), `< 0,1 %` Jitter bei Hochlast, sanftes Abklingen bis `0 W` |
| **Timer2-Takt auf UNO R3 (16 MHz)** | `OCR2A = 15` (für 8 MHz ausgelegt → doppelter Takt) | **`OCR2A = 31`** bei `16 MHz` → exaktes `2,048 ms`-Raster (`#if F_CPU` auch 8-MHz-kompatibel) |
| **32-Bit-Zählerzugriff (8-Bit AVR)** | Ohne Interrupt-Sperre | **Atomares `getCounter()`** (`cli()`/`SREG`) gegen Torn-Reads |
| **HTTP-Server & Netzwerk** | Kein Socket-Timeout, 4-Arg `Ethernet.begin()` | **1500-ms-Socket-Timeout** & korrekte 5-Arg `Ethernet.begin(mac, ip, dns, gw, subnet)` |
| **EEPROM-Backup (12 Slots, CRC32)** | Alle 60 Min. (bis zu 60 Min. Verlust bei Stromausfall) | Alle **15 Min. nur bei Änderung** (`> 34 Jahre` Lebensdauer), **100 % identisches Layout ab Adr. 512** + Backup vor Link-Reset |
| **Wartung & Zählerstand-Sync** | Nur seriell (`FACTORY_RESET`) | HTTP **`/save`** (FHEM `set Arduino_S0 save_eeprom`), **`/set?ch=...&val=...&key=...`** & seriell `STATUS`/`SAVE`/`SET` |
| **FHEM-Abwärtskompatibilität** | `Counter_1..6` + `CRC` | **100 % kompatibel**: neue Zeilen (`Power_1..6`, `PulseMs_1..6`, `AgeMs_1..6`, `FW,2.0,`) folgen erst nach `CRC` |

### Messbeispiel aus dem Live-Betrieb (1.000 Imp./kWh)

```text
Zaehler1 (Grundlast): 402 W   (PulseMs_1 =   8952 ms)  | vorher: 0 / 360 / 720 W
Zaehler2 (Grundlast): 385 W   (PulseMs_2 =   9360 ms)  | vorher: 0 / 360 / 720 W
Zaehler3 (Standby):    28 W   (PulseMs_1 = 129573 ms)  | vorher: 2 Min. 0 W, dann 360-W-Peak
Zaehler4 (Standby):    56 W   (PulseMs_2 =  64110 ms)  | vorher: 1 Min. 0 W, dann 360-W-Peak
```

---

## Repository-Struktur

```text
FHEM_Arduino_S0_CNT6/
├── HB-ES-S0-CNT6_V2/
│   ├── HB-ES-S0-CNT6_V2.ino   # Haupt-Sketch (IP, MAC, SYNC_KEY & Imp./kWh oben konfigurieren)
│   └── src/
│       ├── Counter.h          # S0-ISR, ms-Impulsabstandsmessung, 15-Min.-EEPROM-Ringpuffer
│       └── CRC32.h            # ISO-3309 CRC32 (100 % kompatibel zu V1)
├── fhem/
│   └── fhem_httpmod_beispiel.cfg  # Fertige FHEM-HTTPMOD-Raw-Definition (Arduino_S0, Zaehler1/2)
├── CHANGELOG.md
├── LICENSE                    # CC BY-NC-SA 4.0 International
└── README.md
```

---

## 1. Hardware & Verdrahtung

- **Board:** Arduino UNO R3 (ATmega328P, 16 MHz)
- **LAN-Shield:** Arduino Ethernet Shield 2 (WIZnet W5500, direkt aufsteckbar)
- **Stromversorgung:** 5 V USB-Netzteil (oder Hutschienen-Netzteil)
- **Zähler:** Bis zu 6 S0-Stromzähler nach DIN 43864 (z. B. ORNO OR-WE-513, Eltako DSZ15D, 1.000 Imp./kWh)

Die internen Pull-up-Widerstände (`INPUT_PULLUP`) sind im Sketch für alle 6 Eingänge aktiviert – es werden keine externen Widerstände benötigt:

| Kanal | Arduino-Pin | Anschluss am S0-Zähler | Hinweis |
|---|---|---|---|
| Kanal 1 (`Counter_1` / `Power_1`) | **D2** | `S0+` | Standard |
| Kanal 2 (`Counter_2` / `Power_2`) | **D3** | `S0+` | Standard |
| Kanal 3 (`Counter_3` / `Power_3`) | **D4** | `S0+` | **Keine MicroSD-Karte im Shield stecken!** (`D4 = SD_CS`) |
| Kanal 4 (`Counter_4` / `Power_4`) | **D5** | `S0+` | Standard |
| Kanal 5 (`Counter_5` / `Power_5`) | **D6** | `S0+` | Standard |
| Kanal 6 (`Counter_6` / `Power_6`) | **D7** | `S0+` | Standard |
| Gemeinsame Masse | **GND** | `S0-` (alle Zähler) | Polarität beachten (`S0+` an Pin, `S0-` an `GND`) |
| Optional: Impuls-LED | **A0** | LED + Vorwiderstand nach `GND` | Blinkt ~150 ms pro erkanntem Impuls |

---

## 2. Firmware konfigurieren & flashen

### Schritt A – Bibliothek installieren
1. **Arduino IDE** (v2.x oder v1.8.x) öffnen.
2. Im **Bibliotheksverwalter** (*Library Manager*) nach **`Ethernet`** suchen und die offizielle **„Ethernet by Various“ (Version 2.0.2)** installieren.

### Schritt B – Sketch anpassen
1. `HB-ES-S0-CNT6_V2/HB-ES-S0-CNT6_V2.ino` öffnen (der Unterordner `src/` muss im selben Ordner liegen).
2. Im Block **`KONFIGURATION`** ganz oben im Sketch anpassen:
   - **`mac[]`**: MAC-Adresse vom Aufkleber auf dem Ethernet Shield 2 (bei mehreren Arduinos im selben LAN muss jede MAC eindeutig sein).
   - **`ip[]`**, **`dnsServer[]`**, **`gateway[]`**, **`subnet[]`**: Freie statische IPv4-Adresse außerhalb des Router-DHCP-Bereichs sowie Router-IP.
   - **`SYNC_KEY`**: Eigenes kurzes Passwort für den `/set`-Endpunkt vergeben (nicht auf `"BITTE_AENDERN"` belassen).
   - **`cIMP_PER_KWH[6]`**: Impulskonstante pro Kanal (Standard: `1000` Imp./kWh; z. B. `2000` für viele 1-Phasen-Zähler).

### Schritt C – Kompilieren & Hochladen
1. Board wählen: **Werkzeuge → Board → Arduino AVR Boards → Arduino Uno**.
2. COM-Port wählen und **Hochladen** klicken.
   - Verifizierter Speicherbedarf (`arduino:avr:uno`, `Ethernet 2.0.2`, `--warnings all`, 0 Warnungen): **24.416 / 32.256 Bytes Flash (75 %)**, **863 / 2.048 Bytes SRAM (42 %, 1.185 Bytes Stack frei)**.

### Alternative: Per Android-Handy direkt am Einbauort flashen (ohne Laptop)
1. In der Arduino IDE über **Sketch → Kompilierte Binärdatei exportieren** die `.hex`-Datei erzeugen (`...ino.hex`, **nicht** `with_bootloader`).
2. `.hex`-Datei aufs Android-Handy kopieren und Arduino per **USB-OTG-Kabel** verbinden.
3. In **ZFlasher AVR** wählen:
   - **Programmer:** `Arduino, STK500 v1, 115200`
   - **Microcontroller:** `ATmega328P`
   - **Speicher:** `flash`
   - **Aktion:** `Write`
   - Keine der „deaktivieren“-Optionen anhaken (Standard belassen).

> **Update von V1 auf V2:** Beim normalen Upload über USB (Optiboot-Bootloader) bleibt der **EEPROM-Speicher vollständig erhalten**. Da V2.0 exakt dasselbe 12-Slot-CRC32-Layout ab Adresse `512` wie V1 nutzt, zählen alle vorhandenen kWh-Stände nahtlos weiter.

---

## 3. HTTP-Endpunkte & serielle Konsole

Nach dem Einschalten ca. **5 Sekunden** warten (`delay(2500)` + Ethernet-Init), dann im Browser testen:

- **`http://<IP>/counter`** – Liefert `Counter_1..6`, `CRC`, `Power_1..6` (Watt), `PulseMs_1..6` (ms), `AgeMs_1..6` (ms) und `FW,2.0,`.
- **`http://<IP>/debug`** – Zeigt Uptime, `F_CPU: 16000000 | OCR2A: 31`, `Dirty`-Flag, RAM-Werte, Impulsbreiten `L`/`H`, aktuelle Leistung und alle 12 EEPROM-Slots.
- **`http://<IP>/save`** – Sichert geänderte Zählerstände sofort ins EEPROM (Cooldown 60 s; ideal vor Stromabschaltung / Wartung).
- **`http://<IP>/set?ch=1&val=123456&key=<DEIN_KEY>`** – Setzt Kanal 1 auf exakt `123456` Impulse (`= 123,46 kWh` bei 1.000 Imp./kWh) und speichert sofort ins EEPROM (Cooldown 10 s).

### Serielle Konsole (`57.600 Baud`, optional)
- `STATUS` – Aktuelle Zählerstände & Momentanleistung aller 6 Kanäle
- `SAVE` – Sofortiges EEPROM-Backup (wenn geändert)
- `SET <1..6> <Wert>` – Kanal auf genauen Impulsstand setzen
- `FACTORY_RESET` (danach binnen 10 s `YES`) – EEPROM komplett löschen & Neustart

---

## 4. Einbindung in FHEM

Die komplette, kommentierte Beispielkonfiguration liegt in [`fhem/fhem_httpmod_beispiel.cfg`](fhem/fhem_httpmod_beispiel.cfg).

1. IP-Adresse (`192.168.1.63`) sowie bei Bedarf Device-/Zählernamen (`Arduino_S0`, `Zaehler1`, `Zaehler2`) anpassen.
2. In FHEMWEB oben auf **`+` (Raw definition)** klicken, Inhalt einfügen und **Execute commands** klicken.
3. Abschließend oben links auf **Save config** klicken.
4. Nach ~10 Sekunden erscheinen `FW = 2.0`, `Counter_1/2`, `Power_1/2` und `Zaehler1_Power` / `Zaehler2_Power` in ~1-W-Auflösung.

Besonderheiten der FHEM-Konfiguration:
- **100 % abwärtskompatibel zu V1:** Solange ein Gerät noch kein `FW`-Reading liefert, greift automatisch der Fallback über die reale Zeitdifferenz (`dt`).
- **Log-Optimierung:** `event-on-change-reading` + `event-min-interval` reduzieren die FileLog-Größe um ca. 80–85 %, während alle Readings mindestens alle 60 s (bzw. kWh alle 300 s) aktuell bleiben.
- **Wartungsbefehl:** `set Arduino_S0 save_eeprom` triggert direkt `/save` auf dem Arduino.

---

## 5. Kurz-Check bei Problemen

- **Zähler zählt nicht:** Polarität prüfen (`S0+` an `D2..D7`, `S0-` an `GND`) und unter `/debug` prüfen, ob `L` nach einem Impuls zwischen `007` und `075` (`~14–154 ms`) liegt. Bei Kanal 3 (`D4`) prüfen, dass keine MicroSD-Karte steckt.
- **Keine LAN-Antwort:** Statische IP/Subnetz/Gateway im Sketch prüfen; Ethernet-Link-LED am Shield muss leuchten; nach Einschalten ca. 5 s warten.
- **kWh-Stand weicht vom Display ab:** Einmalig im Browser `http://<IP>/set?ch=1&val=<Display_kWh_mal_1000>&key=<DEIN_KEY>` aufrufen – fertig.

---

## Hinweis zur Sicherheit & Haftung (Privates Hobby-Projekt)

- **Privates Open-Source-Projekt ohne Gewährleistung:** Dieses Repository ist ein rein privates, unentgeltliches Hobby-Projekt außerhalb jeder gewerblichen Tätigkeit. Software, Schaltbeispiele und Konfigurationsvorlagen werden im Zustand „wie besehen“ (*AS IS*) ohne jegliche Gewährleistung oder Haftung (vgl. Abschnitt 5 der [CC BY-NC-SA 4.0-Lizenz](LICENSE)) bereitgestellt; Nachbau und Betrieb erfolgen auf eigene Verantwortung.
- **Elektrosicherheit:** Arbeiten im Zählerschrank sowie der Einbau oder Anschluss von Stromzählern an Netzspannung (`230 V / 400 V`) dürfen ausschließlich durch eine qualifizierte **Elektrofachkraft** im spannungsfreien Zustand erfolgen. Der Arduino selbst wird ausschließlich an der galvanisch getrennten **S0-Kleinspannungsschnittstelle** (DIN 43864) betrieben.

---

## Lizenz & Credits

- **Ursprüngliches Projekt (V1.00):** [Tom Major – HB-ES-S0-CNT6](https://github.com/TomMajor/SmartHome/tree/master/HB-ES-S0-CNT6) (2019), lizenziert unter [Creative Commons BY-NC-SA 3.0](https://creativecommons.org/licenses/by-nc-sa/3.0/).
- **V2.0-Erweiterungen & Anpassungen (dieses Repository):** Lizenziert unter **[Creative Commons BY-NC-SA 4.0 International](LICENSE)** (gemäß der ShareAlike-Kompatibilitätsklausel von CC BY-NC-SA 3.0 Abschnitt 4b; Nachnutzer erfüllen die Bedingungen beider Lizenzen durch Einhaltung von CC BY-NC-SA 4.0).
