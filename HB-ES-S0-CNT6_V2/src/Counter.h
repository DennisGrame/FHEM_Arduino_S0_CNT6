//---------------------------------------------------------
// Counter.h - HB-ES-S0-CNT6 V2.0
// Original V1.00: 2019-02-28 Tom Major (CC BY-NC-SA 3.0)
//   https://creativecommons.org/licenses/by-nc-sa/3.0/
// V2.0 Erweiterungen: CC BY-NC-SA 4.0 International
//   https://creativecommons.org/licenses/by-nc-sa/4.0/
//
// V2.0 Erweiterungen & Fixes:
// - 100% gleiches EEPROM-Layout ab Adresse 512 (12 Slots, CRC32) ->
//   bestehende V1-Zaehlerstaende bleiben beim USB-Upload erhalten!
// - Atomares getCounter() mit cli()/SREG (behebt 32-Bit-Torn-Reads)
// - Millisekunden-Impulsabstandsmessung (~1 W Echtzeit-Aufloesung,
//   adaptives ~2s-Fenster bei hoher Last, sanftes Abklingen bis 0 W,
//   49,7-Tage millis()-Rollover-sicher)
// - 15-Min.-EEPROM-Backup NUR bei Aenderung (Dirty-Check -> >34 J.
//   EEPROM-Lebensdauer bei 4x geringerem Stromausfall-Risiko)
// - Manuelles saveIfDirty() (/save) und setCounter() (/set)
//---------------------------------------------------------

#ifndef _COUNTER_H_
#define _COUNTER_H_

#include <Arduino.h>
#include <EEPROM.h>
#include <Ethernet.h>
#include <string.h>
#include "CRC32.h"

const uint8_t  cCOUNTER_SIZE     = 6;      // S0 Input pins: Arduino D2..D7 (PD2..PD7)
const uint16_t cEE_BEGIN         = 512;    // Unveraendert zu V1!
const uint8_t  cEE_STORAGE_COUNT = 12;     // 12 Ringpuffer-Slots a 32 Byte (512..895)

// EEPROM-Backup alle 15 Min. (nur wenn sich mindestens ein Zaehler geaendert hat!)
// 12 Slots * 100.000 Zyklen = 1.200.000 Writes -> selbst bei 24/7-Last > 34 Jahre
const unsigned long cSaveIntervallMSec     = 900000UL;   // 15 Minuten
const unsigned long cManualSaveCooldownMs  = 60000UL;    // max. 1x/Min. via /save
const unsigned long cSetSaveCooldownMs     = 10000UL;    // max. 1x/10s via /set
const unsigned long cZeroPowerTimeoutMs    = 360000UL;   // 6 Min. ohne Impuls -> 0 W (< 10 W @ 1000 Imp/kWh)
const unsigned long cBurstFinalizeWindowMs = 2000UL;     // >= 2s Fenster bei hoher Last (< 0,1% Jitter)

template <uint8_t LED_PIN> class COUNTER {

private:
    // ACHTUNG: Struct-Layout NICHT aendern (muss 1:1 zu V1 EEPROM passen!)
    typedef struct {
        uint32_t Counter[cCOUNTER_SIZE];
        uint32_t WriteCounter;
        uint32_t CRC;
    } COUNTER_STORAGE;

    volatile bool     _initialized;
    uint8_t           _currentEEStorageIndex;
    uint8_t           _pinState;
    uint8_t           _pulseLengthLo[cCOUNTER_SIZE];
    uint8_t           _pulseLengthHi[cCOUNTER_SIZE];
    unsigned long     _lastTimeEESaved;
    unsigned long     _lastManualSaveMs;
    bool              _hasManualSaved;

    COUNTER_STORAGE   _counterStorage;
    uint32_t          _lastSavedCounters[cCOUNTER_SIZE];
    CRC32             _crc32;
    uint8_t           _ledCounter;
    volatile uint8_t* _ledPort;
    uint8_t           _ledBit;
    HardwareSerial*   _pSerial;

    // Impulsabstands-Zeitmessung (in ISR geschrieben, atomar gelesen)
    volatile uint8_t  _hasPrevMask;
    volatile uint32_t _lastPulseMs[cCOUNTER_SIZE];
    volatile uint32_t _winStartMs[cCOUNTER_SIZE];
    volatile uint16_t _winPulses[cCOUNTER_SIZE];
    volatile uint32_t _lastSpanMs[cCOUNTER_SIZE];
    volatile uint16_t _lastSpanPulses[cCOUNTER_SIZE];

    uint32_t calculateCRC(const COUNTER_STORAGE& storage)
    {
        _crc32.reset();
        for (uint8_t i = 0; i < cCOUNTER_SIZE; i++) {
            _crc32.update(storage.Counter[i]);
        }
        _crc32.update(storage.WriteCounter);
        return _crc32.finalize();
    }

    void incrementEEStorageIndex()
    {
        _currentEEStorageIndex++;
        if (_currentEEStorageIndex >= cEE_STORAGE_COUNT) {
            _currentEEStorageIndex = 0;
        }
    }

    void writeCurrentToEEPROM(unsigned long nowMs)
    {
        COUNTER_STORAGE tmp;
        // Atomare Kopie aus dem RAM holen
        uint8_t sreg = SREG;
        cli();
        _counterStorage.WriteCounter++;
        memcpy(&tmp, &_counterStorage, sizeof(COUNTER_STORAGE));
        SREG = sreg;

        tmp.CRC = calculateCRC(tmp);
        uint16_t eeAddr = cEE_BEGIN + ((uint16_t)_currentEEStorageIndex * sizeof(COUNTER_STORAGE));
        EEPROM.put(eeAddr, tmp);
        memcpy(_lastSavedCounters, tmp.Counter, sizeof(_lastSavedCounters));
        _lastTimeEESaved = nowMs;

        if (_pSerial) {
            char buf[40];
            snprintf_P(buf, sizeof(buf), PSTR("EE saved 0x%03X idx=%u wc=%lu"),
                       eeAddr, _currentEEStorageIndex, tmp.WriteCounter);
            _pSerial->println(buf);
        }
        incrementEEStorageIndex();
    }

public:
    COUNTER()
        : _initialized(false)
        , _currentEEStorageIndex(0)
        , _pinState(0)
        , _lastTimeEESaved(0)
        , _lastManualSaveMs(0)
        , _hasManualSaved(false)
        , _ledCounter(0)
        , _ledPort(0)
        , _ledBit(0)
        , _pSerial(0)
        , _hasPrevMask(0)
    {
        memset(&_counterStorage, 0, sizeof(_counterStorage));
        memset(_lastSavedCounters, 0, sizeof(_lastSavedCounters));
        memset((void*)_lastPulseMs, 0, sizeof(_lastPulseMs));
        memset((void*)_winStartMs, 0, sizeof(_winStartMs));
        memset((void*)_winPulses, 0, sizeof(_winPulses));
        memset((void*)_lastSpanMs, 0, sizeof(_lastSpanMs));
        memset((void*)_lastSpanPulses, 0, sizeof(_lastSpanPulses));
    }

    void init(HardwareSerial* pSerial)
    {
        _pSerial = pSerial;

        if (_pSerial) {
            _pSerial->println(F("COUNTER V2 init"));
        }

        // S0-Eingaenge D2..D7 mit internem Pull-up (Hinweis: D4 = SD_CS auf Ethernet Shield 2 -> keine SD-Karte stecken!)
        pinMode(2, INPUT_PULLUP);
        pinMode(3, INPUT_PULLUP);
        pinMode(4, INPUT_PULLUP);
        pinMode(5, INPUT_PULLUP);
        pinMode(6, INPUT_PULLUP);
        pinMode(7, INPUT_PULLUP);
        pinMode(LED_PIN, OUTPUT);
        digitalWrite(LED_PIN, LOW);

        // Direkter Portzugriff fuer schnelle LED-Ansteuerung in ISR
        _ledBit      = digitalPinToBitMask(LED_PIN);
        uint8_t port = digitalPinToPort(LED_PIN);
        _ledPort     = portOutputRegister(port);

        // Initialen Pin-Zustand uebernehmen, damit beim Start kein Fehl-Impuls gezaehlt wird
        _pinState = (PIND & 0xFC) >> 2;
        memset(_pulseLengthLo, 0, sizeof(_pulseLengthLo));
        memset(_pulseLengthHi, 0, sizeof(_pulseLengthHi));

        int8_t          lastStorageIndex = -1;
        uint32_t        maxWriteCounter  = 0;
        COUNTER_STORAGE tmp;

        // Letzten gueltigen EEPROM-Slot (hoechster WriteCounter mit gueltiger CRC32) suchen
        for (uint8_t i = 0; i < cEE_STORAGE_COUNT; i++) {
            memset(&tmp, 0, sizeof(COUNTER_STORAGE));
            uint16_t eeAddr = cEE_BEGIN + ((uint16_t)i * sizeof(COUNTER_STORAGE));
            EEPROM.get(eeAddr, tmp);
            if (tmp.WriteCounter == 0xFFFFFFFFUL) {
                continue;
            }
            if (tmp.CRC == calculateCRC(tmp)) {
                if (tmp.WriteCounter > maxWriteCounter) {
                    maxWriteCounter  = tmp.WriteCounter;
                    lastStorageIndex = i;
                }
            }
        }

        if (lastStorageIndex >= 0) {
            uint16_t eeAddr = cEE_BEGIN + ((uint16_t)lastStorageIndex * sizeof(COUNTER_STORAGE));
            EEPROM.get(eeAddr, _counterStorage);
            _currentEEStorageIndex = (uint8_t)lastStorageIndex;
            incrementEEStorageIndex();
            if (_pSerial) {
                char buf[36];
                snprintf_P(buf, sizeof(buf), PSTR("EE loaded idx=%d wc=%lu"),
                           lastStorageIndex, _counterStorage.WriteCounter);
                _pSerial->println(buf);
            }
        } else {
            if (_pSerial) {
                _pSerial->println(F("No valid EE data (fresh device)"));
            }
            memset(&_counterStorage, 0, sizeof(COUNTER_STORAGE));
            _currentEEStorageIndex = 0;
        }

        memcpy(_lastSavedCounters, _counterStorage.Counter, sizeof(_lastSavedCounters));
        _lastTimeEESaved = millis();
        _initialized     = true;
    }

    bool isDirty()
    {
        uint32_t snap[cCOUNTER_SIZE];
        uint8_t sreg = SREG;
        cli();
        memcpy(snap, _counterStorage.Counter, sizeof(snap));
        SREG = sreg;
        return (memcmp(snap, _lastSavedCounters, sizeof(snap)) != 0);
    }

    // 0 = unveraendert, 1 = gespeichert, 2 = Cooldown aktiv
    uint8_t saveIfDirty(bool bypassCooldown)
    {
        if (!_initialized) {
            return 0;
        }
        unsigned long now = millis();
        if (!bypassCooldown && _hasManualSaved && (now - _lastManualSaveMs) < cManualSaveCooldownMs) {
            return 2;
        }
        if (!isDirty()) {
            _lastTimeEESaved = now;
            return 0;
        }
        writeCurrentToEEPROM(now);
        _lastManualSaveMs = now;
        _hasManualSaved   = true;
        return 1;
    }

    // Einzelnen Zaehler (ch: 0..5) auf exakten MID-Stand setzen + ins EEPROM sichern
    // Rueckgabe: 1 = OK, 0 = ungueltiger Kanal, 2 = Cooldown
    uint8_t setCounter(uint8_t ch, uint32_t value, bool bypassCooldown)
    {
        if (!_initialized || ch >= cCOUNTER_SIZE) {
            return 0;
        }
        unsigned long now = millis();
        if (!bypassCooldown && _hasManualSaved && (now - _lastManualSaveMs) < cSetSaveCooldownMs) {
            return 2;
        }

        uint8_t sreg = SREG;
        cli();
        _counterStorage.Counter[ch] = value;
        // Leistungs-Zeitmessung fuer diesen Kanal sauber zuruecksetzen
        _hasPrevMask &= ~(1u << ch);
        _winPulses[ch]      = 0;
        _lastSpanMs[ch]     = 0;
        _lastSpanPulses[ch] = 0;
        SREG = sreg;

        writeCurrentToEEPROM(now);
        _lastManualSaveMs = now;
        _hasManualSaved   = true;
        return 1;
    }

    void loop()
    {
        if (!_initialized) {
            return;
        }
        unsigned long now = millis();

        // 1) Zyklisches EEPROM-Backup alle 15 Min. (nur bei Aenderung)
        if ((now - _lastTimeEESaved) >= cSaveIntervallMSec) {
            if (isDirty()) {
                writeCurrentToEEPROM(now);
            } else {
                _lastTimeEESaved = now;
            }
        }

        // 2) Rollover-Schutz: Kanal nach > 6 Min. ohne Impuls sauber als "idle" markieren,
        //    damit millis() nach 49,7 Tagen bei ungenutzten Kanaelen nie ueberlaeuft
        for (uint8_t i = 0; i < cCOUNTER_SIZE; i++) {
            uint8_t sreg = SREG;
            cli();
            bool hasPrev = (_hasPrevMask & (1u << i)) != 0;
            uint32_t lastMs = _lastPulseMs[i];
            if (hasPrev && (now - lastMs) >= cZeroPowerTimeoutMs) {
                _hasPrevMask &= ~(1u << i);
                _winPulses[i]      = 0;
                _lastSpanMs[i]     = 0;
                _lastSpanPulses[i] = 0;
            }
            SREG = sreg;
        }
    }

    // Atomares Auslesen eines 32-Bit-Zaehlers (verhindert 8-Bit-AVR Torn-Reads!)
    uint32_t getCounter(uint8_t i)
    {
        if (i >= cCOUNTER_SIZE) {
            return 0;
        }
        uint8_t sreg = SREG;
        cli();
        uint32_t val = _counterStorage.Counter[i];
        SREG = sreg;
        return val;
    }

    // Berechnet Momentanleistung (~1 W Aufloesung), Impulsabstand (ms) und Alter (ms)
    void getPowerMetrics(uint8_t ch, uint16_t impPerKwh,
                         uint32_t& outPowerW, uint32_t& outPulseMs, uint32_t& outAgeMs)
    {
        outPowerW  = 0;
        outPulseMs = 0;
        outAgeMs   = 0;
        if (ch >= cCOUNTER_SIZE || impPerKwh == 0) {
            return;
        }

        uint8_t sreg = SREG;
        cli();
        bool     hasPrev        = (_hasPrevMask & (1u << ch)) != 0;
        uint32_t lastPulseMs    = _lastPulseMs[ch];
        uint32_t winStartMs     = _winStartMs[ch];
        uint16_t winPulses      = _winPulses[ch];
        uint32_t lastSpanMs     = _lastSpanMs[ch];
        uint16_t lastSpanPulses = _lastSpanPulses[ch];
        SREG = sreg;

        if (!hasPrev) {
            return;
        }

        uint32_t now = millis();
        uint32_t ageMs = now - lastPulseMs;
        outAgeMs = ageMs;

        if (ageMs >= cZeroPowerTimeoutMs) {
            return;
        }

        // Bestes verfuegbares Messintervall waehlen:
        // - Standard: letztes abgeschlossenes >=2s-Intervall (bei <1800 W jeder Einzelimpuls!)
        // - Live-Burst-Beschleunigung: wenn im aktuellen Fenster bereits >=2 Impulse (oder
        //   erster Impuls nach Idle) schneller als das alte Intervall eintreffen -> sofort uebernehmen!
        uint32_t useSpan   = lastSpanMs;
        uint16_t usePulses = lastSpanPulses;

        if (winPulses >= 1) {
            uint32_t curSpan = lastPulseMs - winStartMs;
            if (curSpan > 0) {
                if (useSpan == 0 || usePulses == 0) {
                    useSpan   = curSpan;
                    usePulses = winPulses;
                } else if (winPulses >= 2 && curSpan >= 400UL) {
                    uint32_t avgCur  = curSpan / winPulses;
                    uint32_t avgLast = useSpan / usePulses;
                    if (avgCur > 0 && avgCur < avgLast) {
                        useSpan   = curSpan;
                        usePulses = winPulses;
                    }
                }
            }
        }

        if (useSpan == 0 || usePulses == 0) {
            return;
        }

        uint32_t avgPeriodMs = (useSpan + (usePulses >> 1)) / usePulses;
        if (avgPeriodMs == 0) {
            avgPeriodMs = 1;
        }
        outPulseMs = avgPeriodMs;

        // 1 Impuls = (3.600.000.000 / impPerKwh) W*ms  (bei 1000 Imp/kWh = 3.600.000)
        uint32_t whScale = 3600000000UL / (uint32_t)impPerKwh;
        uint32_t powerW;
        if (usePulses <= 500U) {
            powerW = (whScale * (uint32_t)usePulses + (useSpan >> 1)) / useSpan;
        } else {
            powerW = (whScale + (avgPeriodMs >> 1)) / avgPeriodMs;
        }

        // Sanftes Abklingen bei Lastabfall/Abschaltung:
        // Ist seit dem letzten Impuls mehr Zeit vergangen als der letzte Impulsabstand,
        // kann die reale Durchschnittsleistung hoechstens whScale / ageMs betragen.
        if (ageMs > avgPeriodMs) {
            uint32_t decayW = (whScale + (ageMs >> 1)) / ageMs;
            if (decayW < powerW) {
                powerW = decayW;
            }
        }

        outPowerW = powerW;
    }

    // Wird alle 2,048 ms von ISR(TIMER2_COMPA_vect) aufgerufen (16 MHz & 8 MHz identisch!)
    void timer2ms()
    {
        if (!_initialized) {
            return;
        }
        bool     bLedOn   = false;
        uint32_t nowMs    = 0;
        bool     haveTime = false;
        uint8_t  pinLevel = (PIND & 0xFC) >> 2;    // Arduino Pins D2..D7 -> PD2..PD7

        for (uint8_t i = 0; i < cCOUNTER_SIZE; i++) {
            uint8_t mask = (1u << i);
            if (_pinState & mask) {        // bisher HIGH
                if (pinLevel & mask) {     // weiterhin HIGH
                    if (_pulseLengthHi[i] < 255) {
                        _pulseLengthHi[i]++;
                    }
                } else {                   // Flanke H -> L (Beginn S0-Impuls)
                    _pulseLengthLo[i] = 0;
                    _pinState &= ~mask;
                }
            } else {                       // bisher LOW
                if (!(pinLevel & mask)) {  // weiterhin LOW
                    if (_pulseLengthLo[i] < 255) {
                        _pulseLengthLo[i]++;
                    }
                } else {                   // Flanke L -> H (Ende S0-Impuls)
                    // Gueltige S0-Impulsbreite: 7..75 Ticks * 2,048 ms = ~14..154 ms
                    if ((_pulseLengthLo[i] >= 7) && (_pulseLengthLo[i] <= 75)) {
                        _counterStorage.Counter[i]++;
                        bLedOn = true;

                        if (!haveTime) {
                            nowMs    = millis();
                            haveTime = true;
                        }
                        if (!(_hasPrevMask & mask)) {
                            _hasPrevMask |= mask;
                            _winStartMs[i]  = nowMs;
                            _winPulses[i]   = 0;
                            _lastPulseMs[i] = nowMs;
                        } else {
                            uint32_t singleDt = nowMs - _lastPulseMs[i];
                            _lastPulseMs[i]   = nowMs;
                            if (singleDt >= cBurstFinalizeWindowMs) {
                                // Einzelimpuls-Abstand >= 2s (auch sauber bei Lastabfall Hoch->Niedrig)
                                _lastSpanMs[i]     = singleDt;
                                _lastSpanPulses[i] = 1;
                                _winStartMs[i]     = nowMs;
                                _winPulses[i]      = 0;
                            } else {
                                _winPulses[i]++;
                                uint32_t span = nowMs - _winStartMs[i];
                                if (span >= cBurstFinalizeWindowMs) {
                                    _lastSpanMs[i]     = span;
                                    _lastSpanPulses[i] = _winPulses[i];
                                    _winStartMs[i]     = nowMs;
                                    _winPulses[i]      = 0;
                                }
                            }
                        }
                    }
                    _pulseLengthHi[i] = 0;
                    _pinState |= mask;
                }
            }
        }

        if (bLedOn) {
            _ledCounter = 75;    // ~150 ms LED ein
            *_ledPort |= _ledBit;
        }
        if (_ledCounter > 0) {
            _ledCounter--;
            if (_ledCounter == 0) {
                *_ledPort &= ~_ledBit;
            }
        }
    }

    void clearAll()
    {
        COUNTER_STORAGE emptySt;
        memset(&emptySt, 0xFF, sizeof(COUNTER_STORAGE));
        for (uint8_t i = 0; i < cEE_STORAGE_COUNT; i++) {
            uint16_t eeAddr = cEE_BEGIN + ((uint16_t)i * sizeof(COUNTER_STORAGE));
            EEPROM.put(eeAddr, emptySt);
        }
    }

    void debugOutput(EthernetClient& client, const uint16_t* impPerKwh, uint32_t uptimeSec)
    {
        char buf[96];
        char b1[12];

        client.println(F("<body><div style=\"font-family:monospace\">"));
        client.println(F("<b>HB-ES-S0-CNT6 V2.0</b><br>"));
        snprintf_P(buf, sizeof(buf), PSTR("Uptime: %lus | F_CPU: %lu | OCR2A: %u | Dirty: %u"),
                   uptimeSec, (unsigned long)F_CPU, (unsigned int)OCR2A, (unsigned int)isDirty());
        client.println(buf);
        client.println(F("<br><br>Counter Debug: RAM Data<br>"));

        snprintf_P(buf, sizeof(buf), PSTR("_initialized: %d"), (int)_initialized);
        client.println(buf);
        client.println(F("<br>"));
        snprintf_P(buf, sizeof(buf), PSTR("_currentEEStorageIndex: %u"), _currentEEStorageIndex);
        client.println(buf);
        client.println(F("<br>"));
        snprintf_P(buf, sizeof(buf), PSTR("_counterStorage.WriteCounter: %08lX"), _counterStorage.WriteCounter);
        client.println(buf);
        client.println(F("<br>"));

        for (uint8_t i = 0; i < cCOUNTER_SIZE; i++) {
            uint32_t cnt = getCounter(i);
            uint32_t pW = 0, pMs = 0, aMs = 0;
            getPowerMetrics(i, impPerKwh[i], pW, pMs, aMs);
            snprintf_P(buf, sizeof(buf), PSTR("Cnt%02u: %08lX (%lu) L %03u H %03u | %lu W (dt=%lums age=%lums)"),
                       i, cnt, cnt, _pulseLengthLo[i], _pulseLengthHi[i], pW, pMs, aMs);
            client.println(buf);
            client.println(F("<br>"));
        }

        client.println(F("<br>Counter Debug: EEPROM Data<br>"));
        COUNTER_STORAGE tmpSt;
        for (uint8_t n = 0; n < cEE_STORAGE_COUNT; n++) {
            buf[0] = '\0';
            snprintf_P(b1, sizeof(b1), PSTR("%02u: "), n);
            strcat(buf, b1);
            memset(&tmpSt, 0, sizeof(COUNTER_STORAGE));
            uint16_t eeAddr = cEE_BEGIN + ((uint16_t)n * sizeof(COUNTER_STORAGE));
            EEPROM.get(eeAddr, tmpSt);
            for (uint8_t i = 0; i < cCOUNTER_SIZE; i++) {
                snprintf_P(b1, sizeof(b1), PSTR("%08lX "), tmpSt.Counter[i]);
                strcat(buf, b1);
            }
            snprintf_P(b1, sizeof(b1), PSTR("%08lX "), tmpSt.WriteCounter);
            strcat(buf, b1);
            snprintf_P(b1, sizeof(b1), PSTR("%08lX"), tmpSt.CRC);
            strcat(buf, b1);
            client.println(buf);
            client.println(F("<br>"));
        }
        client.println(F("</div></body>"));
    }
};

#endif
