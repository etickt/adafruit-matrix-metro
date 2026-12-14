#include <Arduino.h>
#include <SPI.h>
#include <WiFiNINA.h>
#include <ArduinoJson.h>
#include <Adafruit_Protomatter.h>
#include "secrets.h"

// ============================================================================
// Wi-Fi & WMATA API Configuration
// ============================================================================
// WIFI_SSID, WIFI_PASSWORD, and WMATA_API_KEY are defined in secrets.h
// Query both stations in a single WMATA API call:
//   - F05 = Navy Yard-Ballpark (Group "1" = Northbound: Greenbelt / Mt Vernon Sq)
//   - D05 = Capitol South      (Group "2" = Westbound: Vienna / Franconia / Ashburn)
const char* WMATA_HOST    = "api.wmata.com";
const char* WMATA_PATH    = "/StationPrediction.svc/json/GetPrediction/F05,D05";

struct StationConfig {
    const char* code;
    const char* group;
    const char* header;     // Shown on Row 0 (max 9 chars with compact space -> X=0..48)
    const char* debugName;
};

static const int NUM_STATIONS = 2;
static const StationConfig STATIONS[NUM_STATIONS] = {
    { "F05", "1", "NAVY YARD", "Navy Yard (F05) Northbound" },
    { "D05", "2", "CAP SOUTH", "Capitol South (D05) Westbound" }
};

const unsigned long FETCH_INTERVAL_MS  = 20000; // Refresh predictions every 20s
const unsigned long SWITCH_INTERVAL_MS = 15000; // Alternate stations every 15s
const unsigned long BLINK_INTERVAL_MS  = 600;   // Blink ARR / BRD indicator

// ============================================================================
// Adafruit MatrixPortal M4 Hardware Pin Definitions (ADABOX 016)
// ============================================================================
// HUB75 64x32 RGB LED Matrix Pins
uint8_t rgbPins[]  = {7, 8, 9, 10, 11, 12};
uint8_t addrPins[] = {17, 18, 19, 20}; // 4 address pins for 32-row panel
uint8_t clockPin   = 14;
uint8_t latchPin   = 15;
uint8_t oePin      = 16;

// Double-buffered 64x32 matrix at 4-bit color depth for flicker-free updates
Adafruit_Protomatter matrix(
    64, 4, 1, rgbPins, 4, addrPins, clockPin, latchPin, oePin, true
);

// ESP32 Wi-Fi Co-Processor Pins on MatrixPortal M4
#if !defined(SPIWIFI_SS)
  #define SPIWIFI       SPI
  #define SPIWIFI_SS    33
  #define SPIWIFI_ACK   31
  #define ESP32_RESETN  30
  #define ESP32_GPIO0   -1
#endif

// ============================================================================
// 64x32 Matrix Layout (2px Line Color Bar + Expanded Destination + MIN Column)
// ============================================================================
// Top-left Y coordinate for each of the 4 rows (7px tall glyph + 1px gap = 8px)
static const int16_t ROW_Y[4] = { 0, 8, 16, 24 };

// Header X positions:
#define HDR_LN_X        0
#define HDR_DEST_X      16
#define COL_MIN_X       52

// Train row X positions:
// - 2px wide vertical line bar at X = 0..1
// - 3px clear gap at X = 2..4
// - Destination text starts at X = 5 (overlapping under LN header for extra width!)
// - MIN column at X = 52..62 (11px wide: fits 3 compact chars "MIN"/"ARR"/"BRD" OR 2 full-size 5x7 digits!)
#define BAR_X           0
#define BAR_WIDTH       2
#define BAR_HEIGHT      7
#define TRAIN_DEST_X    5

uint16_t colorRed;
uint16_t colorAmber;
uint16_t colorOrange;
uint16_t colorGreen;
uint16_t colorYellow;
uint16_t colorBlue;
uint16_t colorSilver;

struct TrainPrediction {
    bool valid;
    String line;
    String dest;
    String min;
};

TrainPrediction stationTrains[NUM_STATIONS][3];
int activeStation = 0;
bool hasFetchedOnce = false;
bool blinkState = true;
unsigned long lastFetchTime = 0;
unsigned long lastSwitchTime = 0;
unsigned long lastBlinkTime = 0;

// Draw a single compact 3x6 character (used for 3-letter labels: MIN, ARR, BRD, DLY)
void drawCompactChar(int16_t x, int16_t y, char c, uint16_t color) {
    uint8_t rows[6] = {0, 0, 0, 0, 0, 0};
    switch (toupper(c)) {
        case 'A': rows[0]=2; rows[1]=5; rows[2]=7; rows[3]=5; rows[4]=5; rows[5]=5; break;
        case 'B': rows[0]=6; rows[1]=5; rows[2]=6; rows[3]=5; rows[4]=5; rows[5]=6; break;
        case 'D': rows[0]=6; rows[1]=5; rows[2]=5; rows[3]=5; rows[4]=5; rows[5]=6; break;
        case 'I': rows[0]=7; rows[1]=2; rows[2]=2; rows[3]=2; rows[4]=2; rows[5]=7; break;
        case 'L': rows[0]=4; rows[1]=4; rows[2]=4; rows[3]=4; rows[4]=4; rows[5]=7; break;
        case 'M': rows[0]=5; rows[1]=7; rows[2]=7; rows[3]=5; rows[4]=5; rows[5]=5; break;
        case 'N': rows[0]=6; rows[1]=5; rows[2]=5; rows[3]=5; rows[4]=5; rows[5]=5; break;
        case 'R': rows[0]=6; rows[1]=5; rows[2]=6; rows[3]=6; rows[4]=5; rows[5]=5; break;
        case 'Y': rows[0]=5; rows[1]=5; rows[2]=2; rows[3]=2; rows[4]=2; rows[5]=2; break;
        case '-': rows[2]=7; break;
        default:  return;
    }

    // Offset by +1px vertically so the 6px-tall glyph aligns with the bottom of the 7px row
    for (int16_t r = 0; r < 6; r++) {
        for (int16_t col = 0; col < 3; col++) {
            if (rows[r] & (1 << (2 - col))) {
                matrix.drawPixel(x + col, y + 1 + r, color);
            }
        }
    }
}

// Draw the MIN column (X = 52..62, 11px wide):
// - 1 or 2 digit numbers use the full-size 5x7 font (2 chars * 6px - 1 = 11px!)
// - 3-letter words ("MIN", "ARR", "BRD", "DLY") use the compact 3x6 font (3 chars * 4px - 1 = 11px!)
void drawMinColumn(int16_t x, int16_t y, const String& text, uint16_t color) {
    if (text.length() <= 2) {
        char buf[4];
        snprintf(buf, sizeof(buf), "%2s", text.c_str());
        matrix.setTextColor(color);
        matrix.setCursor(x, y);
        matrix.print(buf);
    } else {
        char buf[6];
        snprintf(buf, sizeof(buf), "%3s", text.c_str());
        for (int i = 0; i < 3 && buf[i]; i++) {
            drawCompactChar(x + i * 4, y, buf[i], color);
        }
    }
}

// Draw destination string with proportional spacing on narrow lowercase letters
// Starting at X = 5 gives 44px of width (enough for 8 chars like "Greenblt" / "MtVernSq"!)
void drawDestText(int16_t x, int16_t y, const String& text, uint16_t color) {
    int16_t curX = x;
    for (unsigned int i = 0; i < text.length(); i++) {
        char c = text[i];
        if (curX + 5 > COL_MIN_X - 3) break; // Always preserve at least 3px clear gap before MIN
        matrix.drawChar(curX, y, c, color, 0, 1);
        if (c == 'l' || c == 'i' || c == '1') {
            curX += 4;
        } else if (c == 'r' || c == 't' || c == 'f') {
            curX += 5;
        } else {
            curX += 6;
        }
    }
}

// Draw station title on Row 0 with a compact 3px word space so both
// "NAVY YARD" and "CAP SOUTH" span X = 0..48 (3px clear gap before MIN at X = 52)
void drawHeaderText(int16_t x, int16_t y, const char* text, uint16_t color) {
    int16_t curX = x;
    for (int i = 0; text[i] != '\0'; i++) {
        char c = text[i];
        if (c == ' ') {
            curX += 2; // +1px trailing char gap = 3px total space between words
            continue;
        }
        if (curX + 5 > COL_MIN_X - 3) break;
        matrix.drawChar(curX, y, c, color, 0, 1);
        curX += 6;
    }
}

// Format destination string (supports up to 8 chars thanks to starting at X=5!)
String formatDest(const String& raw) {
    if (raw.equalsIgnoreCase("Greenbelt")) return "Greenblt";
    if (raw.startsWith("Mt Vernon")) return "MtVernSq";
    if (raw.startsWith("Franconia") || raw.startsWith("Frnconia")) return "Frnconia";
    if (raw.startsWith("Wiehle")) return "Wiehle";
    if (raw.startsWith("East Falls") || raw.startsWith("E Falls")) return "EFallsCh";
    if (raw.startsWith("West Falls") || raw.startsWith("W Falls")) return "WFallsCh";
    if (raw.startsWith("National") || raw.startsWith("Reagan")) return "NatlArpt";
    if (raw.startsWith("No") || raw.equalsIgnoreCase("ssenger")) return "NoPsngr";
    if (raw.length() > 8) return raw.substring(0, 8);
    return raw;
}

uint16_t getLineColor(const String& ln) {
    if (ln == "GR") return colorGreen;
    if (ln == "YL") return colorYellow;
    if (ln == "RD") return colorRed;
    if (ln == "BL") return colorBlue;
    if (ln == "OR") return colorOrange;
    if (ln == "SV") return colorSilver;
    return colorSilver;
}

// Render the entire 64x32 WMATA board buffer for activeStation and swap to display
void renderBoard() {
    matrix.fillScreen(0);
    matrix.setFont(NULL); // Classic 5x7 dot-matrix font
    matrix.setTextWrap(false);
    matrix.setTextSize(1);

    // ------------------------------------------------------------------------
    // Row 0: WMATA Red Station Header ("NAVY YARD  MIN" or "CAP SOUTH  MIN")
    // ------------------------------------------------------------------------
    drawHeaderText(HDR_LN_X, ROW_Y[0], STATIONS[activeStation].header, colorRed);
    drawMinColumn(COL_MIN_X, ROW_Y[0], "MIN", colorRed);

    // ------------------------------------------------------------------------
    // Rows 1..3: Next 3 Trains for the Active Station
    // ------------------------------------------------------------------------
    TrainPrediction* trains = stationTrains[activeStation];
    for (int i = 0; i < 3; i++) {
        int16_t y = ROW_Y[i + 1];

        if (trains[i].valid) {
            String ln = trains[i].line.substring(0, 2);
            ln.toUpperCase();

            // 2-pixel-wide vertical color bar at X = 0..1
            matrix.fillRect(BAR_X, y, BAR_WIDTH, BAR_HEIGHT, getLineColor(ln));

            // Destination in Amber starting at X = 5 (3px gap after line color bar)
            drawDestText(TRAIN_DEST_X, y, formatDest(trains[i].dest), colorAmber);

            // Minutes: full-size 5x7 font for 1-2 digit numbers, compact font for ARR/BRD
            String m = trains[i].min;
            m.toUpperCase();
            bool isArrOrBrd = (m == "ARR" || m == "BRD");

            if (!isArrOrBrd || blinkState) {
                uint16_t minColor = isArrOrBrd ? colorRed : colorAmber;
                drawMinColumn(COL_MIN_X, y, m, minColor);
            }
        } else if (i == 0 && hasFetchedOnce) {
            matrix.setTextColor(colorAmber);
            matrix.setCursor(HDR_LN_X, y);
            matrix.print("NO TRAINS");
        }
    }

    matrix.show();
}

// Show status messages on the 64x32 LED matrix during startup
void drawStatusScreen(const char* line1, const char* line2, const char* line3) {
    matrix.fillScreen(0);
    matrix.setFont(NULL);
    matrix.setTextWrap(false);
    matrix.setTextSize(1);

    // Header
    matrix.setTextColor(colorRed);
    matrix.setCursor(HDR_LN_X,   ROW_Y[0]);
    matrix.print("LN");
    matrix.setCursor(HDR_DEST_X, ROW_Y[0]);
    matrix.print("DEST");
    drawMinColumn(COL_MIN_X, ROW_Y[0], "MIN", colorRed);

    // Status lines
    matrix.setTextColor(colorAmber);
    if (line1) { matrix.setCursor(HDR_LN_X, ROW_Y[1]); matrix.print(line1); }
    if (line2) { matrix.setCursor(HDR_LN_X, ROW_Y[2]); matrix.print(line2); }
    if (line3) { matrix.setCursor(HDR_LN_X, ROW_Y[3]); matrix.print(line3); }

    matrix.show();
}

bool fetchWmataPredictions() {
    if (WiFi.status() != WL_CONNECTED) {
        return false;
    }

    // Use HTTP on port 80 to avoid the outdated 2020 root CA cert store
    // baked into the MatrixPortal M4's onboard ESP32 NINA co-processor firmware.
    WiFiClient client;
    client.setTimeout(5000);
    if (!client.connect(WMATA_HOST, 80)) {
        Serial.println("WMATA HTTP connection failed");
        return false;
    }

    client.print(String("GET ") + WMATA_PATH + " HTTP/1.1\r\n" +
                 "Host: " + WMATA_HOST + "\r\n" +
                 "api_key: " + WMATA_API_KEY + "\r\n" +
                 "Accept: application/json\r\n" +
                 "Connection: close\r\n\r\n");

    // Wait for response
    unsigned long startWait = millis();
    while (client.connected() && !client.available()) {
        if (millis() - startWait > 8000) {
            Serial.println("WMATA response timeout");
            client.stop();
            return false;
        }
        delay(10);
    }

    // Verify HTTP 200 status line
    String statusLine = client.readStringUntil('\n');
    statusLine.trim();
    if (!statusLine.startsWith("HTTP/") || statusLine.indexOf("200") < 0) {
        Serial.print("Unexpected HTTP status: ");
        Serial.println(statusLine);
        client.stop();
        return false;
    }

    // Read response headers and detect chunked transfer encoding
    bool isChunked = false;
    while (client.connected() || client.available()) {
        String headerLine = client.readStringUntil('\n');
        headerLine.trim();
        if (headerLine.length() == 0) {
            break; // End of headers
        }
        String lowerHeader = headerLine;
        lowerHeader.toLowerCase();
        if (lowerHeader.startsWith("transfer-encoding:") && lowerHeader.indexOf("chunked") >= 0) {
            isChunked = true;
        }
    }

    // Filter JSON to only keep the fields we render (reduces RAM usage across multi-station payloads)
    JsonDocument filter;
    filter["Trains"][0]["LocationCode"] = true;
    filter["Trains"][0]["Group"]        = true;
    filter["Trains"][0]["Line"]         = true;
    filter["Trains"][0]["Destination"]  = true;
    filter["Trains"][0]["Min"]          = true;

    JsonDocument doc;
    DeserializationError err;
    if (isChunked) {
        String body;
        body.reserve(4096);
        char buf[256];
        while (client.connected() || client.available()) {
            String sizeLine = client.readStringUntil('\n');
            sizeLine.trim();
            if (sizeLine.length() == 0) continue;
            long chunkSize = strtol(sizeLine.c_str(), NULL, 16);
            if (chunkSize <= 0) break;
            long remaining = chunkSize;
            unsigned long chunkWaitStart = millis();
            while (remaining > 0 && (millis() - chunkWaitStart < 5000)) {
                int avail = client.available();
                if (avail > 0) {
                    int toRead = (remaining < (long)(sizeof(buf) - 1)) ? (int)remaining : (int)(sizeof(buf) - 1);
                    if (avail < toRead) toRead = avail;
                    int got = client.read((uint8_t*)buf, toRead);
                    if (got > 0) {
                        buf[got] = '\0';
                        body += buf;
                        remaining -= got;
                        chunkWaitStart = millis();
                    }
                } else if (!client.connected()) {
                    break;
                } else {
                    delay(1);
                }
            }
            client.readStringUntil('\n'); // Consume trailing CRLF after chunk data
        }
        client.stop();
        err = deserializeJson(doc, body, DeserializationOption::Filter(filter));
    } else {
        err = deserializeJson(doc, client, DeserializationOption::Filter(filter));
        client.stop();
    }

    if (err) {
        Serial.print("JSON parse error: ");
        Serial.println(err.c_str());
        return false;
    }

    int counts[NUM_STATIONS] = { 0, 0 };
    for (int s = 0; s < NUM_STATIONS; s++) {
        for (int i = 0; i < 3; i++) {
            stationTrains[s][i].valid = false;
        }
    }

    JsonArray trains = doc["Trains"].as<JsonArray>();
    for (JsonObject t : trains) {
        const char* loc   = t["LocationCode"] | "";
        const char* group = t["Group"]        | "";

        for (int s = 0; s < NUM_STATIONS; s++) {
            if (counts[s] < 3 &&
                strcmp(loc, STATIONS[s].code) == 0 &&
                strcmp(group, STATIONS[s].group) == 0) {
                int idx = counts[s];
                stationTrains[s][idx].valid = true;
                stationTrains[s][idx].line  = t["Line"]        | "--";
                stationTrains[s][idx].dest  = t["Destination"] | "";
                stationTrains[s][idx].min   = t["Min"]         | "";
                counts[s]++;
                break;
            }
        }
    }

    for (int s = 0; s < NUM_STATIONS; s++) {
        Serial.print("Fetched trains at ");
        Serial.print(STATIONS[s].debugName);
        Serial.print(": ");
        Serial.println(counts[s]);
    }
    return true;
}

bool tryConnectSSID(const char* ssid, const char* password, int maxAttempts) {
    String wifiLabel = String("WIFI:") + String(ssid).substring(0, 5);
    drawStatusScreen(wifiLabel.c_str(), "CONNECTING", "NAVY/CAP S");
    Serial.print("Connecting to Wi-Fi SSID: ");
    Serial.println(ssid);

    int status = WL_IDLE_STATUS;
    int attempts = 0;
    while (status != WL_CONNECTED && attempts < maxAttempts) {
        status = WiFi.begin(ssid, password);
        if (status == WL_CONNECTED) return true;
        delay(2000);
        attempts++;
    }
    return (WiFi.status() == WL_CONNECTED);
}

void connectWiFi() {
    WiFi.setPins(SPIWIFI_SS, SPIWIFI_ACK, ESP32_RESETN, ESP32_GPIO0, &SPIWIFI);

    if (WiFi.status() == WL_NO_MODULE) {
        Serial.println("ESP32 Wi-Fi co-processor not found!");
        drawStatusScreen("WIFI ERR", "NO MODULE", "CHECK BRD");
        return;
    }

    const int MAX_ATTEMPTS_PER_SSID = 3;
    bool connected = tryConnectSSID(WIFI_SSID, WIFI_PASSWORD, MAX_ATTEMPTS_PER_SSID);

#ifdef WIFI_FALLBACK_SSID
    if (!connected && strlen(WIFI_FALLBACK_SSID) > 0) {
        Serial.print("Primary Wi-Fi failed, trying fallback SSID: ");
        Serial.println(WIFI_FALLBACK_SSID);
        WiFi.disconnect();
        delay(500);
        connected = tryConnectSSID(WIFI_FALLBACK_SSID, WIFI_PASSWORD, MAX_ATTEMPTS_PER_SSID);
    }
#endif

    if (connected) {
        Serial.print("Wi-Fi connected to ");
        Serial.print(WiFi.SSID());
        Serial.print("! IP: ");
        Serial.println(WiFi.localIP());
        drawStatusScreen("WIFI OK!", "LOADING...", "NAVY/CAP S");
    } else {
        Serial.println("Wi-Fi connection failed on all configured networks.");
        drawStatusScreen("WIFI ERROR", "NO CONNECT", "RETRYING..");
    }
}

void setup() {
    Serial.begin(115200);
    delay(500);
    Serial.println("Starting Adafruit MatrixPortal M4 — WMATA Navy Yard NB / Capitol South WB PIDS");

    ProtomatterStatus status = matrix.begin();
    Serial.print("Protomatter begin() status: ");
    Serial.println((int)status);

    // Dialed-in LED matrix brightness colors for indoor viewing
    colorRed    = matrix.color565(200, 10, 0);
    colorAmber  = matrix.color565(220, 85, 0);
    colorOrange = matrix.color565(255, 50, 0);
    colorGreen  = matrix.color565(0, 200, 15);
    colorYellow = matrix.color565(200, 180, 0);
    colorBlue   = matrix.color565(0, 80, 220);
    colorSilver = matrix.color565(150, 150, 150);

    connectWiFi();

    if (WiFi.status() == WL_CONNECTED) {
        if (fetchWmataPredictions()) {
            hasFetchedOnce = true;
            renderBoard();
        } else {
            drawStatusScreen("WMATA ERR", "RETRYING..", "NAVY/CAP S");
        }
    }

    unsigned long now = millis();
    lastFetchTime  = now;
    lastSwitchTime = now;
    lastBlinkTime  = now;
}

void loop() {
    unsigned long now = millis();

    // Alternate displayed station every 15 seconds (Navy Yard NB <-> Capitol South WB)
    if (hasFetchedOnce && (now - lastSwitchTime >= SWITCH_INTERVAL_MS)) {
        lastSwitchTime = now;
        activeStation = (activeStation + 1) % NUM_STATIONS;
        blinkState = true;
        lastBlinkTime = now;
        renderBoard();
    }

    // Blink ARR / BRD indicators every 600ms
    if (hasFetchedOnce && (now - lastBlinkTime >= BLINK_INTERVAL_MS)) {
        lastBlinkTime = now;
        blinkState = !blinkState;
        bool hasBlinkingTrain = false;
        for (int i = 0; i < 3; i++) {
            String m = stationTrains[activeStation][i].min;
            m.toUpperCase();
            if (stationTrains[activeStation][i].valid && (m == "ARR" || m == "BRD")) {
                hasBlinkingTrain = true;
            }
        }
        if (hasBlinkingTrain) {
            renderBoard();
        }
    }

    // Refresh WMATA predictions for both stations every 20 seconds
    if (now - lastFetchTime >= FETCH_INTERVAL_MS) {
        lastFetchTime = now;

        if (WiFi.status() != WL_CONNECTED) {
            connectWiFi();
        }

        if (WiFi.status() == WL_CONNECTED) {
            if (fetchWmataPredictions()) {
                if (!hasFetchedOnce) {
                    lastSwitchTime = millis();
                }
                hasFetchedOnce = true;
                renderBoard();
            }
        }
    }

    delay(50);
}
