# Changelog

Alle wesentlichen Änderungen an **FHEM_Arduino_S0_CNT6 (HB-ES-S0-CNT6 V2.0)** werden in dieser Datei dokumentiert.

## [2.0.0] – 2026-12-28

Erweiterung und Fehlerbehebung auf Basis von Tom Majors [HB-ES-S0-CNT6 V1.00](https://github.com/TomMajor/SmartHome/tree/master/HB-ES-S0-CNT6) für den Einsatz mit **Arduino UNO R3 (16 MHz) + Ethernet Shield 2 (W5500)** und **FHEM (`HTTPMOD`)**.

### Neu
- **~1-W-Echtzeit-Leistungsmessung (`Power_1..6`, `PulseMs_1..6`, `AgeMs_1..6`):** Millisekunden-genaue Impulsabstandsmessung direkt in der Timer2-ISR statt grober 360-W-Stufen beim 10-s-Polling.
  - Bei kleinen/mittleren Lasten (`< 1.800 W`) liefert jeder einzelne Impuls sofort einen ~1-W-genauen Messwert.
  - Bei hohen Lasten (z. B. `11 kW`) mittelt ein adaptives `>= 2 s`-Fenster mit Burst-Beschleunigung auf `< 0,1 %` Jitter.
  - Sanftes Live-Abklingen bis `0 W` anhand von `AgeMs` bei Lastabfall; automatischer Reset auf `0 W` nach `6 Min.` ohne Impuls (inkl. `49,7`-Tage-`millis()`-Rollover-Schutz).
- **Konfigurierbare Impulskonstante je Kanal (`cIMP_PER_KWH[6]`):** Unterstützung für 1.000, 2.000, 800, 500 Imp./kWh etc.
- **Firmware-Erkennung (`FW,2.0,`):** 100 % abwärtskompatible Erweiterung der `/counter`-Ausgabe (hinter `Counter_1..6` und `CRC`).
- **Neue HTTP-Endpunkte:**
  - `/save` – Sofortiges EEPROM-Backup bei Änderung (max. 1×/Min., z. B. vor Wartung / Stromabschaltung).
  - `/set?ch=1..6&val=<Impulse>&key=<SYNC_KEY>` – Exakte Zählerstands-Synchronisation übers LAN (Cooldown 10 s).
- **Erweiterte serielle Konsole (57.600 Baud):** `STATUS`, `SAVE`, `SET <1..6> <Wert>` zusätzlich zu `FACTORY_RESET`.
- **FHEM-Beispielkonfiguration (`fhem/fhem_httpmod_beispiel.cfg`):** Bereinigte Regex, `timeout 5`, `set Arduino_S0 save_eeprom`, V1/V2-kompatible `userReadings` sowie `event-on-change-reading` / `event-min-interval` (~80–85 % kleinere FileLogs).

### Verbessert & Behoben
- **16-MHz-Timer2-Fix:** `OCR2A = 31` bei `F_CPU >= 16 MHz` (`2,048 ms`-Raster und `~14..154 ms` Impulsbreiten-Filter wie beim originalen 8-MHz-Pro-Mini; 8 MHz weiterhin über `#if F_CPU` unterstützt).
- **Atomares 32-Bit-Auslesen (`cli()`/`SREG`):** Behebt potenzielle 32-Bit-Torn-Reads auf 8-Bit-AVR in `getCounter()`.
- **1500-ms-HTTP-Socket-Timeout:** Verhindert Hänger der Hauptschleife bei halb-offenen TCP-Verbindungen.
- **Korrekte 5-Argument-Signatur für `Ethernet.begin(mac, ip, dnsServer, gateway, subnet)`** (offizielle `Ethernet`-Library `2.0.2`).
- **15-Min.-EEPROM-Backup mit Dirty-Check:** Identisches 12-Slot-CRC32-Layout ab Adresse `512` (100 % nahtlose Übernahme bestehender V1-Zählerstände beim USB-Upload), 4× geringerer möglicher Verlust bei Stromausfall, `> 34 Jahre` EEPROM-Lebensdauer sowie automatisches Backup vor Ethernet-Link-Reset.
