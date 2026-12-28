//---------------------------------------------------------
// HB-ES-S0-CNT6 V2.0 (Arduino UNO R3 + Ethernet Shield 2 / W5500)
// Original V1.00: 2019-02-28 Tom Major (CC BY-NC-SA 3.0)
//   https://github.com/TomMajor/SmartHome/tree/master/HB-ES-S0-CNT6
//   https://creativecommons.org/licenses/by-nc-sa/3.0/
// V2.0 Erweiterungen: CC BY-NC-SA 4.0 International
//   https://creativecommons.org/licenses/by-nc-sa/4.0/
//
// Neuerungen in V2.0:
//  1) ~1 W Echtzeit-Leistungsmessung per ms-Impulsabstand (Power_1..6,
//     PulseMs_1..6, AgeMs_1..6) - 100 % abwaertskompatibel zu V1!
//  2) 16-MHz-Timer2-Fix: OCR2A = 31 @ 16 MHz (exakt 2,048 ms wie 8 MHz)
//  3) Atomares getCounter() gegen 32-Bit-Torn-Reads auf 8-Bit-AVR
//  4) 1500 ms HTTP-Socket-Timeout (kein Einfrieren bei halb-offenem TCP)
//  5) 15-Min.-EEPROM-Backup nur bei Aenderung (>34 J. Lebensdauer,
//     4x geringerer Verlust bei Stromausfall) + Backup vor Link-Reset
//  6) Neue Endpunkte: /save (Sofort-Backup) & /set?ch=X&val=Y&key=...
//     (exakte MID-Display-Synchronisation uebers Netzwerk)
//  7) Korrekte 5-Argument-Ethernet.begin(mac, ip, dns, gateway, subnet)
//
// Anschluss S0-Zaehler (max. 6 Kanaele):
//  - Kanal 1..6: S0+ an Arduino Digital-Pin D2..D7 (interner Pull-up aktiv)
//  - Gemeinsame Masse: S0- an Arduino GND
//  - Hinweis Ethernet Shield 2 (W5500): Pin D4 ist intern mit SD_CS
//    belegt -> falls Kanal 3 (D4) genutzt wird, KEINE MicroSD-Karte stecken!
//  - Optional: Status-LED (mit Vorwiderstand) an Pin A0 gegen GND.
//
// Update von V1 auf V2:
//  - Normaler USB-Upload (Optiboot) loescht das EEPROM NICHT -> alle
//    bestehenden kWh-Zaehlerstaende aus V1 werden nahtlos uebernommen!
//---------------------------------------------------------

// =========================================================================
// KONFIGURATION - BITTE VOR DEM FLASHEN AN DEIN NETZWERK ANPASSEN!
// =========================================================================

// 1) MAC-Adresse (steht auf dem Aufkleber auf dem Ethernet Shield 2,
//    alternativ eigene eindeutige lokale MAC im LAN verwenden):
static byte mac[] = { 0xDE, 0xAD, 0xBE, 0xEF, 0xFE, 0x01 };

// 2) Statische Netzwerkdaten fuer dein Heimnetz (Beispiel: 192.168.1.x):
static byte ip[]        = { 192, 168, 1, 63 };     // Feste IP fuer diesen Arduino
static byte dnsServer[] = { 192, 168, 1, 1 };      // IP deines Routers / DNS
static byte gateway[]   = { 192, 168, 1, 1 };      // IP deines Routers / Gateways
static byte subnet[]    = { 255, 255, 255, 0 };    // Subnetzmaske

// 3) Sicherheits-Key fuer den HTTP-Endpunkt /set?ch=1&val=123456&key=...
//    Bitte vor dem Flashen auf ein eigenes Passwort aendern!
#define SYNC_KEY "BITTE_AENDERN"

// 4) Impulskonstanten [Impulse pro kWh] fuer Kanal 1..6 (D2..D7):
//    Typische Werte: 1000 (z. B. ORNO OR-WE-513, Eltako DSZ15D),
//                    2000 (z. B. viele 1-Phasen-Zaehler), 800, 500
//    Hinweis: Counter_1..6 zaehlt immer Rohimpulse. Bei 1000 Imp./kWh
//             entspricht 1 Impuls = 1 Wh (kWh = Counter / 1000).
//             Power_1..6 rechnet automatisch mit cIMP_PER_KWH[ch] in Watt um!
static const uint16_t cIMP_PER_KWH[6] = {
    1000,    // Kanal 1 (Pin D2)
    1000,    // Kanal 2 (Pin D3)
    1000,    // Kanal 3 (Pin D4 - Hinweis: keine SD-Karte im Shield!)
    1000,    // Kanal 4 (Pin D5)
    1000,    // Kanal 5 (Pin D6)
    1000     // Kanal 6 (Pin D7)
};

// =========================================================================
// AB HIER KEINE AENDERUNGEN FUER DEN NORMALBETRIEB ERFORDERLICH
// =========================================================================
void loop() __attribute__((__optimize__("O2")));

#include <Ethernet.h>
#include <avr/wdt.h>
#include <stdlib.h>
#include <string.h>
#include "src/Counter.h"
#include "src/CRC32.h"

#define PIN_LED          A0
#define PIN_RESET_W5500  A1
#define PIN_ETH_CS       10
#define RXBUFFER_LEN     32
#define HTTP_TIMEOUT_MS  1500UL

EthernetServer         server(80);
COUNTER<PIN_LED>       counter;
CRC32                  crc32;
uint16_t               timerEthernetLinkOff = 0;
uint8_t                timerEnableResetCmd  = 0;
unsigned long          uptimeSeconds        = 0;
EthernetHardwareStatus ethHWStatus          = EthernetNoHardware;
char                   outBuf[48];
char                   requestBuf[96];
uint8_t                requestPtr           = 0;

// Vorwaertsdeklarationen
uint8_t startEthernet();
void    printLinkStatus(EthernetLinkStatus linkStatus);
void    blinkLED(uint16_t timeLED, uint16_t loops);
void    resetAVR();
void    resetW5500();
void    startTimer();
void    stopTimer();
void    pageCounter(EthernetClient& client);
void    pageSave(EthernetClient& client);
void    pageSet(EthernetClient& client, const char* req);
void    serialCmdLineInterpreter();

//---------------------------------------------------------
void setup()
{
    // Watchdog sicherheitshalber sofort deaktivieren
    MCUSR = 0;
    wdt_disable();

    delay(2500);    // Stabilisierte Versorgungsspannung abwarten

    timerEthernetLinkOff = 0;
    timerEnableResetCmd  = 0;
    uptimeSeconds        = 0;

    Serial.begin(57600);
    Serial.println(F("Starting HB-ES-S0-CNT6 V2.0"));

    pinMode(PIN_RESET_W5500, OUTPUT);
    resetW5500();    // Fuer WIZ850io (auf Ethernet Shield 2 unbeschaltet, unschaedlich)

    if (startEthernet() != 1) {
        pinMode(PIN_LED, OUTPUT);
        digitalWrite(PIN_LED, LOW);
        blinkLED(100, 150);
        resetAVR();
    }

    counter.init(&Serial);
    startTimer();
}

//---------------------------------------------------------
void loop()
{
    // Eingehende HTTP-Clients bearbeiten (mit 1500-ms-Timeout gegen Haenger!)
    EthernetClient client = server.available();
    if (client) {
        bool          currentLineIsBlank = true;
        bool          firstLineDone      = false;
        unsigned long reqStart           = millis();
        memset(requestBuf, 0, sizeof(requestBuf));
        requestPtr = 0;

        while (client.connected() && (millis() - reqStart) < HTTP_TIMEOUT_MS) {
            if (client.available()) {
                char c = client.read();
                if (!firstLineDone && requestPtr < (sizeof(requestBuf) - 1)) {
                    if (c == '\r' || c == '\n') {
                        firstLineDone = true;
                    } else {
                        requestBuf[requestPtr++] = c;
                    }
                }
                if (c == '\n' && currentLineIsBlank) {
                    client.println(F("HTTP/1.1 200 OK"));
                    client.println(F("Content-Type: text/html"));
                    client.println(F("Connection: close"));
                    client.println();
                    client.println(F("<!DOCTYPE HTML>"));
                    client.println(F("<html>"));

                    if (strncmp_P(requestBuf, PSTR("GET /counter "), 13) == 0) {
                        pageCounter(client);
                    } else if (strncmp_P(requestBuf, PSTR("GET /debug "), 11) == 0) {
                        counter.debugOutput(client, cIMP_PER_KWH, uptimeSeconds);
                    } else if (strncmp_P(requestBuf, PSTR("GET /save "), 10) == 0) {
                        pageSave(client);
                    } else if (strncmp_P(requestBuf, PSTR("GET /set?"), 9) == 0) {
                        pageSet(client, requestBuf);
                    } else {
                        client.println(F("Usage: /counter, /debug, /save, /set?ch=1..6&val=Wh&key=..."));
                    }

                    client.println(F("</html>"));
                    break;
                }
                if (c == '\n') {
                    currentLineIsBlank = true;
                } else if (c != '\r') {
                    currentLineIsBlank = false;
                }
            }
        }
        client.flush();
        delay(5);
        client.stop();
    }

    serialCmdLineInterpreter();

    static unsigned long      timeStamp = 0;
    static EthernetLinkStatus lastLink  = Unknown;
    if ((millis() - timeStamp) >= 1000UL) {
        timeStamp = millis();
        uptimeSeconds++;
        if (timerEnableResetCmd > 0) {
            timerEnableResetCmd--;
            if (timerEnableResetCmd == 0) {
                Serial.println(F("Timeout"));
            }
        }
        if (!(uptimeSeconds % 5UL)) {
            counter.loop();
            if (ethHWStatus == EthernetW5500) {
                EthernetLinkStatus currentLink = Ethernet.linkStatus();
                if (currentLink != lastLink) {
                    lastLink = currentLink;
                    Serial.print(F("Ethernet link: "));
                    printLinkStatus(currentLink);
                }
                if (currentLink == LinkOFF) {
                    timerEthernetLinkOff += 5;
                } else {
                    timerEthernetLinkOff = 0;
                }
                if (timerEthernetLinkOff > 5400) {
                    stopTimer();
                    counter.saveIfDirty(true);    // Vor Reboot noch sichern -> 0 Wh Verlust!
                    Serial.println(F("*** No Ethernet link for 1.5h, resetting ***"));
                    delay(500);
                    resetAVR();
                }
            }
        }
    }
}

//---------------------------------------------------------
// 100 % abwaertskompatibel zu V1 (Counter_1..6 + CRC zuerst),
// erweitert um Power_1..6 (W), PulseMs_1..6 (ms), AgeMs_1..6 (ms), FW
void pageCounter(EthernetClient& client)
{
    uint32_t pW[cCOUNTER_SIZE];
    uint32_t pMs[cCOUNTER_SIZE];
    uint32_t aMs[cCOUNTER_SIZE];

    crc32.reset();
    for (uint8_t ch = 0; ch < cCOUNTER_SIZE; ch++) {
        uint32_t value = counter.getCounter(ch);
        snprintf_P(outBuf, sizeof(outBuf), PSTR("Counter_%u,%010lu,"), ch + 1, value);
        client.println(outBuf);
        client.println(F("<br>"));
        crc32.update(value);
        counter.getPowerMetrics(ch, cIMP_PER_KWH[ch], pW[ch], pMs[ch], aMs[ch]);
    }

    uint32_t crc = crc32.finalize();
    snprintf_P(outBuf, sizeof(outBuf), PSTR("CRC,%010lu,"), crc);
    client.println(outBuf);
    client.println(F("<br>"));

    for (uint8_t ch = 0; ch < cCOUNTER_SIZE; ch++) {
        snprintf_P(outBuf, sizeof(outBuf), PSTR("Power_%u,%lu,"), ch + 1, pW[ch]);
        client.println(outBuf);
        client.println(F("<br>"));
    }
    for (uint8_t ch = 0; ch < cCOUNTER_SIZE; ch++) {
        snprintf_P(outBuf, sizeof(outBuf), PSTR("PulseMs_%u,%lu,"), ch + 1, pMs[ch]);
        client.println(outBuf);
        client.println(F("<br>"));
    }
    for (uint8_t ch = 0; ch < cCOUNTER_SIZE; ch++) {
        snprintf_P(outBuf, sizeof(outBuf), PSTR("AgeMs_%u,%lu,"), ch + 1, aMs[ch]);
        client.println(outBuf);
        client.println(F("<br>"));
    }
    client.println(F("FW,2.0,"));
}

//---------------------------------------------------------
void pageSave(EthernetClient& client)
{
    uint8_t res = counter.saveIfDirty(false);
    if (res == 1) {
        client.println(F("OK: EEPROM saved"));
    } else if (res == 0) {
        client.println(F("OK: unchanged (no EEPROM write needed)"));
    } else {
        client.println(F("WAIT: cooldown active (max 1x per 60s)"));
    }
}

//---------------------------------------------------------
// Extrahiert Query-Parameter aus "GET /set?ch=1&val=123456&key=mein_key HTTP/1.1"
static bool getQueryParam(const char* query, const char* name, char* dest, size_t destLen)
{
    size_t nameLen = strlen(name);
    const char* p  = query;
    while (p && *p) {
        if (strncmp(p, name, nameLen) == 0 && p[nameLen] == '=') {
            const char* valStart = p + nameLen + 1;
            size_t n = 0;
            while (valStart[n] && valStart[n] != '&' && valStart[n] != ' ' && n < (destLen - 1)) {
                dest[n] = valStart[n];
                n++;
            }
            dest[n] = '\0';
            return (n > 0);
        }
        p = strchr(p, '&');
        if (p) {
            p++;
        }
    }
    return false;
}

static bool parseStrictUint32(const char* s, uint32_t& outVal)
{
    if (!s || !*s) {
        return false;
    }
    uint32_t acc = 0;
    for (const char* p = s; *p; p++) {
        if (*p < '0' || *p > '9') {
            return false;
        }
        uint32_t d = (uint32_t)(*p - '0');
        if (acc > (429496729UL) || (acc == 429496729UL && d > 5)) {
            return false;    // uint32_t Overflow abfangen
        }
        acc = acc * 10UL + d;
    }
    outVal = acc;
    return true;
}

void pageSet(EthernetClient& client, const char* req)
{
    const char* q = strchr(req, '?');
    if (!q) {
        client.println(F("ERROR: missing query"));
        return;
    }
    q++;

    char chStr[4];
    char valStr[16];
    char keyStr[24];

    if (!getQueryParam(q, "key", keyStr, sizeof(keyStr)) || strcmp_P(keyStr, PSTR(SYNC_KEY)) != 0) {
        client.println(F("ERROR: invalid key"));
        return;
    }
    if (!getQueryParam(q, "ch", chStr, sizeof(chStr)) || !getQueryParam(q, "val", valStr, sizeof(valStr))) {
        client.println(F("ERROR: use /set?ch=1..6&val=Wh&key=..."));
        return;
    }

    uint32_t chNum = 0;
    uint32_t newVal = 0;
    if (!parseStrictUint32(chStr, chNum) || chNum < 1 || chNum > cCOUNTER_SIZE) {
        client.println(F("ERROR: ch must be 1..6"));
        return;
    }
    if (!parseStrictUint32(valStr, newVal)) {
        client.println(F("ERROR: invalid val"));
        return;
    }

    uint8_t res = counter.setCounter((uint8_t)(chNum - 1), newVal, false);
    if (res == 1) {
        snprintf_P(outBuf, sizeof(outBuf), PSTR("OK: Counter_%lu=%010lu (saved)"), chNum, newVal);
        client.println(outBuf);
    } else if (res == 2) {
        client.println(F("WAIT: cooldown active (10s)"));
    } else {
        client.println(F("ERROR: set failed"));
    }
}

//---------------------------------------------------------
void serialCmdLineInterpreter()
{
    static char buffer[RXBUFFER_LEN];
    static uint8_t length = 0;

    while (Serial.available()) {
        int data = Serial.read();
        if (data == '\b' || data == '\177') {
            if (length) {
                length--;
            }
        } else if (data == '\r' || data == '\n') {
            buffer[length] = '\0';
            if (length) {
                if (strcmp_P(buffer, PSTR("FACTORY_RESET")) == 0) {
                    Serial.println(F("Factory reset, sure? Type YES within 10s"));
                    timerEnableResetCmd = 10;
                } else if ((strcmp_P(buffer, PSTR("YES")) == 0) && (timerEnableResetCmd > 0)) {
                    stopTimer();
                    counter.clearAll();
                    Serial.println(F("*** FACTORY RESET: cleared EEPROM ***"));
                    delay(500);
                    resetAVR();
                } else if (strcmp_P(buffer, PSTR("SAVE")) == 0) {
                    uint8_t r = counter.saveIfDirty(true);
                    Serial.println(r == 1 ? F("Saved") : F("Unchanged"));
                } else if (strncmp_P(buffer, PSTR("SET "), 4) == 0) {
                    // Format: SET 1 123456
                    char* p = buffer + 4;
                    char* sp = strchr(p, ' ');
                    if (sp) {
                        *sp = '\0';
                        uint32_t ch = 0, val = 0;
                        if (parseStrictUint32(p, ch) && ch >= 1 && ch <= cCOUNTER_SIZE &&
                            parseStrictUint32(sp + 1, val)) {
                            counter.setCounter((uint8_t)(ch - 1), val, true);
                            Serial.println(F("OK"));
                        } else {
                            Serial.println(F("ERR: SET 1..6 <uint32>"));
                        }
                    } else {
                        Serial.println(F("ERR: SET 1..6 <uint32>"));
                    }
                } else if (strcmp_P(buffer, PSTR("STATUS")) == 0) {
                    for (uint8_t i = 0; i < cCOUNTER_SIZE; i++) {
                        uint32_t pW = 0, pMs = 0, aMs = 0;
                        counter.getPowerMetrics(i, cIMP_PER_KWH[i], pW, pMs, aMs);
                        snprintf_P(outBuf, sizeof(outBuf), PSTR("Ch%u: %lu (%lu W)"), i + 1, counter.getCounter(i), pW);
                        Serial.println(outBuf);
                    }
                } else {
                    Serial.print(F("Unknown cmd: "));
                    Serial.println(buffer);
                }
            }
            length = 0;
        } else if (length < (RXBUFFER_LEN - 1)) {
            buffer[length++] = (char)data;
        }
    }
}

//---------------------------------------------------------
uint8_t startEthernet()
{
    uint8_t ret = 0;

    Ethernet.init(PIN_ETH_CS);
    Ethernet.begin(mac, ip, dnsServer, gateway, subnet);

    ethHWStatus = Ethernet.hardwareStatus();
    switch (ethHWStatus) {
    case EthernetW5100:
        Serial.println(F("WIZnet W5100 found"));
        break;
    case EthernetW5200:
        Serial.println(F("WIZnet W5200 found"));
        break;
    case EthernetW5500:
        Serial.println(F("WIZnet W5500 found"));
        ret = 1;
        break;
    case EthernetNoHardware:
    default:
        Serial.println(F("Error: No Ethernet HW found"));
        break;
    }

    if (ethHWStatus != EthernetNoHardware) {
        Serial.print(F("Ethernet link: "));
        printLinkStatus(Ethernet.linkStatus());
        server.begin();
        Serial.print(F("IP Address: "));
        Serial.println(Ethernet.localIP());
    }

    return ret;
}

//---------------------------------------------------------
void printLinkStatus(EthernetLinkStatus linkStatus)
{
    switch (linkStatus) {
    case LinkON:
        Serial.println(F("on"));
        break;
    case LinkOFF:
        Serial.println(F("off"));
        break;
    case Unknown:
    default:
        Serial.println(F("unknown"));
        break;
    }
}

//---------------------------------------------------------
void blinkLED(uint16_t timeLED, uint16_t loops)
{
    for (uint16_t i = 0; i < loops; i++) {
        digitalWrite(PIN_LED, HIGH);
        delay(timeLED);
        digitalWrite(PIN_LED, LOW);
        delay(timeLED);
    }
}

//---------------------------------------------------------
void resetAVR()
{
    wdt_enable(WDTO_500MS);
    while (1) {
    }
}

//---------------------------------------------------------
void resetW5500()
{
    digitalWrite(PIN_RESET_W5500, LOW);
    delay(50);
    digitalWrite(PIN_RESET_W5500, HIGH);
    delay(500);
}

//---------------------------------------------------------
void startTimer()
{
    TCCR2A = (1 << WGM21);                               // Timer2 CTC mode
    TCCR2B = (1 << CS22) | (1 << CS21) | (1 << CS20);    // clk/1024
#if F_CPU >= 16000000UL
    OCR2A  = 31;                                         // 16MHz/1024/32 = 488.28 Hz -> 2.048 ms
#else
    OCR2A  = 15;                                         //  8MHz/1024/16 = 488.28 Hz -> 2.048 ms
#endif
    TIFR2  = (1 << OCF2A);
    TIMSK2 = (1 << OCIE2A);
}

//---------------------------------------------------------
void stopTimer()
{
    TCCR2B = 0;
    TIMSK2 = 0;
    TIFR2  = (1 << OCF2A);
}

//~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~~
ISR(TIMER2_COMPA_vect)    // @2.048ms (16 MHz & 8 MHz)
{
    counter.timer2ms();
}
