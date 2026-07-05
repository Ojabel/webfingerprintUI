#include <Arduino.h>
#include <SPI.h>c
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include <Adafruit_Fingerprint.h>
#include <WiFi.h>
#include <WebSocketsServer.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>

// ============================================================
//  *** EDIT THESE ***
// ============================================================
const char* SSID     = "OJTECH";
const char* PASSWORD = "OJTECH4199";
const char* OWM_KEY  = "your_owm_api_key";   // openweathermap.org free key
const char* CITY     = "Abuja,NG";

// ============================================================
//  PINS
// ============================================================
#define TFT_SCLK   18
#define TFT_MOSI   23
#define TFT_RST     4
#define TFT_DC      2
#define TFT_CS      5
#define TFT_BLK    15
#define FP_RX      16
#define FP_TX      17
#define ENROLL_BTN  0   // BOOT button

// ============================================================
//  COLOURS (RGB565)
// ============================================================
#define C_BG     0x0001
#define C_PANEL  0x000C
#define C_WHITE  0xFFFF
#define C_CYAN   0x07FF
#define C_GREEN  0x07E0
#define C_RED    0xF800
#define C_AMBER  0xFD20
#define C_BLUE   0x025F
#define C_DBLUE  0x000D
#define C_PURPLE 0x401F
#define C_GRAY   0x4208
#define C_DGRAY  0x18C3
#define C_YELLOW 0xFFE0

// ============================================================
//  OBJECTS
//  FIX #1: Use pointer constructor — matches the working test sketch
// ============================================================
Adafruit_ST7789      tft      = Adafruit_ST7789(TFT_CS, TFT_DC, TFT_RST);
HardwareSerial       fpSerial(2);
Adafruit_Fingerprint finger   = Adafruit_Fingerprint(&fpSerial);  // <-- FIXED
WebSocketsServer     wsServer(81);

// ============================================================
//  APP STATE
// ============================================================
enum AppMode { HOME, ENROLLING };
AppMode appMode = HOME;

float  wxTemp = 0, wxWind = 0;
int    wxHum  = 0;
String wxDesc = "---";
float  btcPrice = 0, btcChange = 0;

int           hr = 0, mn = 0, sc = 0;
unsigned long upSec = 0;
unsigned long lastTick = 0, lastWX = 0, lastBTC = 0;

bool   wifiOK  = false;
int    rssi    = 0;
String ipStr   = "---";
bool   fpReady = false;

int enrollID   = 1;
int enrollStep = 0;

// Stats for portal
int totalScans = 0, totalMatch = 0, totalDeny = 0;

// Event log
#define MAX_LOG 20
struct FPEvent { String type; int id; int conf; String ts; };
FPEvent fpLog[MAX_LOG];
int fpLogCount = 0;

// ============================================================
//  DISPLAY INIT
// ============================================================
void initDisplay() {
  pinMode(TFT_BLK, OUTPUT); digitalWrite(TFT_BLK, HIGH);
  pinMode(TFT_RST, OUTPUT);
  digitalWrite(TFT_RST, HIGH); delay(50);
  digitalWrite(TFT_RST, LOW);  delay(200);
  digitalWrite(TFT_RST, HIGH); delay(200);
  SPI.begin(TFT_SCLK, -1, TFT_MOSI, TFT_CS);
  SPI.setFrequency(20000000);
  tft.init(240, 240, SPI_MODE3);
  tft.setRotation(2);
  tft.sendCommand(0x11); delay(150);
  tft.sendCommand(0x29); delay(150);
  tft.fillScreen(C_BG);
}

// ============================================================
//  DRAW HELPERS
// ============================================================
void drawBox(int x, int y, int w, int h, uint16_t border, uint16_t fill = C_PANEL) {
  tft.fillRoundRect(x, y, w, h, 5, fill);
  tft.drawRoundRect(x, y, w, h, 5, border);
}

void dp(int x, int y, uint16_t col, uint8_t sz, const char* s) {
  tft.setTextColor(col); tft.setTextSize(sz); tft.setCursor(x, y); tft.print(s);
}

void dpS(int x, int y, uint16_t col, uint8_t sz, String s) {
  tft.setTextColor(col); tft.setTextSize(sz); tft.setCursor(x, y); tft.print(s);
}

void dpC(int y, uint16_t col, uint8_t sz, const char* s) {
  tft.setTextSize(sz);
  int16_t x1, y1; uint16_t tw, th;
  tft.getTextBounds(s, 0, y, &x1, &y1, &tw, &th);
  tft.setTextColor(col);
  tft.setCursor((240 - tw) / 2, y);
  tft.print(s);
}

void drawWifi(int x, int y, bool ok) {
  uint16_t c = ok ? C_GREEN : C_DGRAY;
  tft.drawFastHLine(x,     y + 9,  12, c);
  tft.drawFastHLine(x + 2, y + 6,   8, c);
  tft.drawFastHLine(x + 4, y + 3,   4, c);
  tft.fillCircle(x + 6, y + 11, 2, c);
}

void drawFPIcon(int cx, int cy, uint16_t col) {
  tft.drawCircle(cx, cy, 14, col);
  tft.drawCircle(cx, cy,  9, col);
  tft.drawCircle(cx, cy,  5, col);
  tft.drawFastVLine(cx, cy - 14,  8, col);
  tft.drawFastVLine(cx, cy +  6,  8, col);
}

// ============================================================
//  STATUS BAR (top 22px)
// ============================================================
void drawStatusBar() {
  tft.fillRect(0, 0, 240, 22, C_DBLUE);
  tft.drawFastHLine(0, 22, 240, 0x0818);
  char tb[9]; sprintf(tb, "%02d:%02d:%02d", hr, mn, sc);
  dp(4, 6, C_CYAN, 1, tb);
  drawWifi(134, 6, wifiOK);
  if (wifiOK) {
    char rb[10]; sprintf(rb, "%ddBm", rssi);
    dp(150, 6, C_DGRAY, 1, rb);
  } else {
    dp(150, 6, C_RED, 1, "No WiFi");
  }
  // Battery placeholder
  tft.drawRect(210, 7, 22, 9, C_GRAY);
  tft.fillRect(232, 10, 3, 3, C_GRAY);
  tft.fillRect(211, 8, 16, 7, C_GREEN);
}

// ============================================================
//  WIFI
// ============================================================
void connectWiFi() {
  tft.fillScreen(C_BG);
  drawStatusBar();

  WiFi.disconnect(true, true);
  WiFi.mode(WIFI_OFF);
  delay(1000);

  WiFi.mode(WIFI_STA);
  delay(200);
  WiFi.setHostname("ESP32-FP-Dashboard");
  WiFi.setSleep(false);

  drawBox(10, 60, 220, 130, C_CYAN);
  dpC(70,  C_CYAN,  1, "CONNECTING TO WIFI");
  dpC(90,  C_WHITE, 2, "Please wait...");
  dpC(118, C_GRAY,  1, SSID);
  dp(20, 140, C_DGRAY, 1, "Attempt: ");

  Serial.println("\n[WiFi] Starting connection...");
  Serial.print("[WiFi] SSID: "); Serial.println(SSID);

  WiFi.begin(SSID, PASSWORD);

  int  tries     = 0;
  int  dotX      = 20;
  bool connected = false;

  while (tries < 80) {
    delay(500);
    tries++;

    wl_status_t status = WiFi.status();
    Serial.printf("[WiFi] try=%d status=%d\n", tries, (int)status);

    tft.fillRect(100, 136, 120, 14, C_PANEL);
    char ab[12]; sprintf(ab, "%d / 80", tries);
    dp(100, 140, C_AMBER, 1, ab);

    tft.setTextColor(C_AMBER); tft.setTextSize(2);
    tft.setCursor(dotX, 158); tft.print(".");
    dotX += 14;
    if (dotX > 200) { dotX = 20; tft.fillRect(20, 156, 200, 20, C_PANEL); }

    if (status == WL_CONNECTED) { connected = true; break; }

    if (tries % 20 == 0) {
      Serial.println("[WiFi] Retrying...");
      WiFi.disconnect();
      delay(500);
      WiFi.begin(SSID, PASSWORD);
      tft.fillRect(20, 156, 200, 20, C_PANEL);
      dotX = 20;
    }
  }

  wifiOK = connected;
  tft.fillRect(10, 68, 220, 122, C_PANEL);

  if (wifiOK) {
    ipStr = WiFi.localIP().toString();
    rssi  = WiFi.RSSI();
    Serial.println("[WiFi] Connected! IP: " + ipStr);
    Serial.printf("[WiFi] RSSI: %d dBm\n", rssi);
    dpC(90,  C_GREEN, 2, "Connected!");
    char ib[20]; sprintf(ib, "IP: %s", ipStr.c_str()); dpC(118, C_GRAY,  1, ib);
    char rb[20]; sprintf(rb, "RSSI: %d dBm", rssi);     dpC(132, C_DGRAY, 1, rb);
    delay(1500);
  } else {
    Serial.println("[WiFi] FAILED after 80 attempts");
    dpC(90,  C_RED,  2, "FAILED!");
    dpC(118, C_GRAY, 1, "Check SSID & password");
    dpC(132, C_GRAY, 1, "Hotspot must be 2.4GHz");
    dpC(148, C_DGRAY,1, "Running offline mode");
    delay(3000);
  }
}

// ============================================================
//  WEATHER
// ============================================================
void fetchWeather() {
  if (!wifiOK) return;
  Serial.println("[WX] Fetching...");
  HTTPClient http;
  String url = "http://api.openweathermap.org/data/2.5/weather?q=";
  url += CITY; url += "&appid="; url += OWM_KEY; url += "&units=metric";
  http.begin(url); http.setTimeout(8000);
  int code = http.GET();
  Serial.printf("[WX] HTTP %d\n", code);
  if (code == 200) {
    DynamicJsonDocument doc(2048);
    deserializeJson(doc, http.getString());
    wxTemp = doc["main"]["temp"];
    wxHum  = doc["main"]["humidity"];
    wxWind = (float)doc["wind"]["speed"] * 3.6f;
    wxDesc = doc["weather"][0]["description"].as<String>();
    if (wxDesc.length()) wxDesc[0] = toupper(wxDesc[0]);
    Serial.printf("[WX] %.1f°C  %s\n", wxTemp, wxDesc.c_str());
  }
  http.end();
}

// ============================================================
//  BTC
// ============================================================
void fetchBTC() {
  if (!wifiOK) return;
  Serial.println("[BTC] Fetching...");
  HTTPClient http;
  http.begin("https://api.coingecko.com/api/v3/simple/price"
             "?ids=bitcoin&vs_currencies=usd&include_24hr_change=true");
  http.setTimeout(8000);
  http.addHeader("Accept", "application/json");
  int code = http.GET();
  Serial.printf("[BTC] HTTP %d\n", code);
  if (code == 200) {
    DynamicJsonDocument doc(512);
    deserializeJson(doc, http.getString());
    btcPrice  = doc["bitcoin"]["usd"];
    btcChange = doc["bitcoin"]["usd_24h_change"];
    Serial.printf("[BTC] $%.0f  %+.2f%%\n", btcPrice, btcChange);
  }
  http.end();
}

// ============================================================
//  HOME SCREEN
// ============================================================
void drawHome() {
  tft.fillScreen(C_BG);
  drawStatusBar();

  // --- Weather card ---
  drawBox(4, 26, 112, 88, C_BLUE);
  dp(10, 30, C_BLUE, 1, "WEATHER");
  tft.drawFastHLine(8, 40, 104, 0x001A);
  char tb[6]; sprintf(tb, "%.0f", wxTemp);
  tft.setTextColor(C_WHITE); tft.setTextSize(3);
  tft.setCursor(12, 48); tft.print(tb);
  dp(52, 44, C_GRAY, 1, "o"); dp(58, 48, C_GRAY, 1, "C");
  String desc = wxDesc.length() ? wxDesc.substring(0, 12) : "---";
  dpS(10, 80, C_GRAY, 1, desc);
  char hb[18]; sprintf(hb, "H:%d%%  W:%.0fkm/h", wxHum, wxWind);
  dp(10, 92, C_DGRAY, 1, hb);
  char lu[12]; sprintf(lu, "@ %02d:%02d", hr, mn);
  dp(10, 106, 0x18A3, 1, lu);

  // --- BTC card ---
  drawBox(120, 26, 116, 88, C_AMBER);
  dp(126, 30, C_AMBER, 1, "BITCOIN");
  tft.drawFastHLine(124, 40, 112, 0x2800);
  tft.drawCircle(140, 70, 14, C_AMBER);
  tft.setTextColor(C_AMBER); tft.setTextSize(2);
  tft.setCursor(134, 63); tft.print("B");
  char pb[12];
  if (btcPrice > 0) sprintf(pb, "$%.0f", btcPrice); else strcpy(pb, "$---");
  dp(160, 50, C_WHITE, 1, pb);
  uint16_t cc = btcChange >= 0 ? C_GREEN : C_RED;
  char cb[10];
  if (btcPrice > 0) sprintf(cb, "%+.2f%%", btcChange); else strcpy(cb, "---");
  dp(160, 64, cc, 1, cb);
  dp(160, 76, C_DGRAY, 1, "24h chg");
  sprintf(lu, "@ %02d:%02d", hr, mn);
  dp(126, 100, 0x18A3, 1, lu);

  // --- Clock bar ---
  drawBox(4, 118, 232, 38, C_PURPLE);
  int cx = 22, cy = 137, r = 13;
  tft.drawCircle(cx, cy, r, C_PURPLE);
  float ha = ((hr % 12) + mn / 60.0f) * 30.0f * PI / 180.0f;
  float ma = mn * 6.0f * PI / 180.0f;
  tft.drawLine(cx, cy, cx + (int)((r - 5) * sin(ha)), cy - (int)((r - 5) * cos(ha)), C_WHITE);
  tft.drawLine(cx, cy, cx + (int)((r - 2) * sin(ma)), cy - (int)((r - 2) * cos(ma)), C_PURPLE + 0x1010);
  tft.fillCircle(cx, cy, 2, C_WHITE);
  char clk[9]; sprintf(clk, "%02d:%02d:%02d", hr, mn, sc);
  tft.setTextColor(C_WHITE); tft.setTextSize(2);
  tft.setCursor(42, 124); tft.print(clk);
  char up[16]; sprintf(up, "Up %02lu:%02lu:%02lu", upSec / 3600, (upSec % 3600) / 60, upSec % 60);
  dp(42, 144, C_DGRAY, 1, up);

  // --- Fingerprint bar ---
  drawBox(4, 160, 232, 34, C_CYAN);
  drawFPIcon(22, 177, C_CYAN);
  dp(44, 163, C_CYAN, 1, "FINGERPRINT SYSTEM");
  tft.drawFastHLine(8, 172, 224, 0x0082);
  if (!fpReady) {
    dp(44, 177, C_RED,   1, "Sensor NOT found!");
    dp(44, 189, C_DGRAY, 1, "Check AS608 wiring (GPIO16/17)");
  } else {
    finger.getTemplateCount();
    char cnt[36]; sprintf(cnt, "Enrolled:%d  Tap=Scan  Hold=Enroll", finger.templateCount);
    dp(44, 177, C_WHITE, 1, cnt);
    dp(44, 189, C_DGRAY, 1, "Hold BOOT button to enroll");
  }

  // --- Portal / IP strip ---
  tft.fillRect(0, 198, 240, 20, 0x0002);
  tft.drawFastHLine(0, 198, 240, 0x081A);
  if (wifiOK) {
    char pb2[38]; sprintf(pb2, "Portal: http://%s:81", ipStr.c_str());
    dp(4, 204, C_DGRAY, 1, pb2);
  } else {
    dp(4, 204, C_RED, 1, "WiFi not connected");
  }

  tft.fillRect(0, 218, 240, 22, 0x0001);
  tft.drawFastHLine(0, 218, 240, 0x0409);
  char ib[40];
  sprintf(ib, "IP:%-16s Heap:%luKB",
          wifiOK ? ipStr.c_str() : "---",
          ESP.getFreeHeap() / 1024);
  dp(4, 224, 0x18A3, 1, ib);
}

// ============================================================
//  ENROLL SCREEN
// ============================================================
void drawEnrollScreen(int id, int step, const char* msg, uint16_t col) {
  tft.fillScreen(C_BG);
  drawStatusBar();
  drawBox(4, 26, 232, 36, C_AMBER);
  dpC(30, C_AMBER, 1, "ENROLL MODE");
  char ib[24]; sprintf(ib, "Enrolling Slot ID: %d", id);
  dpC(42, C_WHITE, 1, ib);
  drawBox(4, 66, 232, 18, step == 0 ? C_AMBER : C_GREEN);
  char sb[32]; sprintf(sb, "Step %d of 2: %s", step + 1, step == 0 ? "First scan" : "Confirm scan");
  dpC(70, step == 0 ? C_AMBER : C_GREEN, 1, sb);
  // Large FP icon
  int icx = 120, icy = 130;
  for (int rr = 6; rr <= 28; rr += 7) { tft.drawCircle(icx, icy, rr, col); }
  tft.drawFastVLine(icx, icy - 28, 16, col);
  tft.drawFastVLine(icx, icy + 12, 16, col);
  drawBox(4, 168, 232, 46, col);
  tft.setTextColor(col); tft.setTextSize(1);
  String m = String(msg);
  tft.setCursor(10, 174);
  if (m.length() > 32) {
    tft.println(m.substring(0, 32));
    tft.setCursor(10, 186);
    tft.println(m.substring(32));
  } else {
    tft.println(m);
  }
  dp(10, 200, C_DGRAY, 1, "Hold BOOT to cancel");
}

// ============================================================
//  SCAN RESULT SCREEN
// ============================================================
void drawScanResult(bool match, int id, int conf) {
  tft.fillScreen(match ? 0x0380 : 0x4000);
  delay(80);
  tft.fillScreen(C_BG);
  drawStatusBar();
  uint16_t col = match ? C_GREEN : C_RED;
  drawBox(4, 30, 232, 100, col, match ? 0x0200 : 0x2000);
  if (match) {
    for (int i = 0; i < 3; i++) {
      tft.drawLine(58 + i, 85,  83 + i, 108, col);
      tft.drawLine(83 + i, 108, 128 + i, 60, col);
    }
    dpC(36,  col,    1, "ACCESS GRANTED");
    char ib[18]; sprintf(ib, "User ID: %d", id);
    dpC(56,  C_WHITE, 2, ib);
    char cb[24]; sprintf(cb, "Confidence: %d%%", conf);
    dpC(118, C_GRAY,  1, cb);
  } else {
    for (int i = 0; i < 3; i++) {
      tft.drawLine(65 + i, 55,  115 + i, 105, col);
      tft.drawLine(115 + i, 55, 65 + i,  105, col);
    }
    dpC(36,  col,    1, "ACCESS DENIED");
    dpC(56,  C_WHITE, 2, "No Match");
    dpC(118, C_GRAY,  1, "Not registered");
  }
  char ts[26]; sprintf(ts, "Scanned at %02d:%02d:%02d", hr, mn, sc);
  drawBox(4, 138, 232, 18, 0x0818);
  dpC(143, C_DGRAY, 1, ts);
  drawBox(4, 160, 232, 34, col);
  drawFPIcon(22, 177, col);
  dp(44, 166, col,    1, "FINGERPRINT SYSTEM");
  dp(44, 180, C_WHITE, 1, match ? "Identity verified" : "Unknown fingerprint");
  dp(44, 192, C_DGRAY, 1, "Returning to home...");
  char pb2[38]; sprintf(pb2, "Portal: http://%s:81", ipStr.c_str());
  tft.fillRect(0, 198, 240, 22, 0x0002);
  dpC(204, C_DGRAY, 1, pb2);
  delay(3000);
  drawHome();
}

// ============================================================
//  WEBSOCKET BROADCAST
// ============================================================
void wsBroadcast(DynamicJsonDocument& doc) {
  if (!wifiOK) return;
  String out; serializeJson(doc, out);
  wsServer.broadcastTXT(out);
}

void broadcastStatus() {
  DynamicJsonDocument doc(512);
  doc["type"]     = "status";
  doc["wifi"]     = wifiOK;
  doc["rssi"]     = rssi;
  doc["ip"]       = ipStr;
  doc["time"]     = String(hr) + ":" + String(mn) + ":" + String(sc);
  doc["uptime"]   = (int)upSec;
  doc["mode"]     = appMode == ENROLLING ? "enroll" : "home";
  doc["fp_ready"] = fpReady;
  int cnt = 0;
  if (fpReady) { finger.getTemplateCount(); cnt = finger.templateCount; }
  doc["fp_count"] = cnt;
  doc["wx_temp"]  = (int)wxTemp;
  doc["wx_desc"]  = wxDesc;
  doc["wx_hum"]   = wxHum;
  doc["btc"]      = (int)btcPrice;
  doc["btc_chg"]  = (float)((int)(btcChange * 100)) / 100.0f;
  doc["scans"]    = totalScans;
  doc["matched"]  = totalMatch;
  doc["denied"]   = totalDeny;
  wsBroadcast(doc);
}

void broadcastFPEvent(const char* type, int id, int conf = 0) {
  char ts[10]; sprintf(ts, "%02d:%02d:%02d", hr, mn, sc);
  if (fpLogCount < MAX_LOG) {
    fpLog[fpLogCount++] = { type, id, conf, String(ts) };
  } else {
    for (int i = 0; i < MAX_LOG - 1; i++) fpLog[i] = fpLog[i + 1];
    fpLog[MAX_LOG - 1] = { type, id, conf, String(ts) };
  }
  DynamicJsonDocument doc(256);
  doc["type"]       = "fp_event";
  doc["event"]      = type;
  doc["id"]         = id;
  doc["confidence"] = conf;
  doc["time"]       = ts;
  wsBroadcast(doc);
}

void broadcastLog() {
  DynamicJsonDocument doc(2048);
  doc["type"] = "log";
  JsonArray arr = doc.createNestedArray("events");
  for (int i = fpLogCount - 1; i >= 0; i--) {
    JsonObject o = arr.createNestedObject();
    o["event"] = fpLog[i].type; o["id"]   = fpLog[i].id;
    o["conf"]  = fpLog[i].conf; o["time"] = fpLog[i].ts;
  }
  wsBroadcast(doc);
}

// ============================================================
//  WEBSOCKET COMMAND HANDLER
// ============================================================
void onWSEvent(uint8_t num, WStype_t wsType, uint8_t* payload, size_t len) {
  if (wsType == WStype_CONNECTED) {
    Serial.printf("[WS] Client #%d connected\n", num);
    broadcastStatus();
    broadcastLog();
    return;
  }
  if (wsType != WStype_TEXT) return;

  DynamicJsonDocument doc(512);
  if (deserializeJson(doc, payload, len)) return;
  String cmd = doc["cmd"] | "";
  Serial.printf("[WS] cmd=%s\n", cmd.c_str());

  if (cmd == "get_status") {
    broadcastStatus();
    broadcastLog();
  }
  else if (cmd == "enroll_start") {
    if (!fpReady) {
      DynamicJsonDocument r(128); r["type"] = "error"; r["msg"] = "Sensor not ready";
      String o; serializeJson(r, o); wsServer.sendTXT(num, o); return;
    }
    enrollID = doc["id"] | 1; enrollStep = 0; appMode = ENROLLING;
    drawEnrollScreen(enrollID, 0, "Place finger on sensor...", C_AMBER);
    DynamicJsonDocument r(128); r["type"] = "enroll_started"; r["id"] = enrollID;
    String o; serializeJson(r, o); wsServer.sendTXT(num, o);
  }
  else if (cmd == "delete") {
    int id = doc["id"] | 0;
    bool ok = fpReady && (finger.deleteModel(id) == FINGERPRINT_OK);
    DynamicJsonDocument r(128); r["type"] = "delete_result"; r["id"] = id; r["success"] = ok;
    String o; serializeJson(r, o); wsServer.sendTXT(num, o);
    broadcastStatus();
  }
  else if (cmd == "delete_all") {
    bool ok = fpReady && (finger.emptyDatabase() == FINGERPRINT_OK);
    DynamicJsonDocument r(128); r["type"] = "delete_all_result"; r["success"] = ok;
    String o; serializeJson(r, o); wsServer.sendTXT(num, o);
    broadcastStatus();
  }
  else if (cmd == "cancel") {
    appMode = HOME; drawHome();
    DynamicJsonDocument r(128); r["type"] = "cancelled";
    String o; serializeJson(r, o); wsServer.sendTXT(num, o);
  }
}

// ============================================================
//  FINGERPRINT: ENROLL
// ============================================================
void handleEnroll() {
  if (enrollStep == 0) {
    uint8_t res = finger.getImage();
    if (res == FINGERPRINT_NOFINGER) return;
    if (res != FINGERPRINT_OK) { drawEnrollScreen(enrollID, 0, "Image error. Try again.", C_RED); return; }
    res = finger.image2Tz(1);
    if (res != FINGERPRINT_OK) { drawEnrollScreen(enrollID, 0, "Poor quality. Try again.", C_RED); return; }
    enrollStep = 1;
    drawEnrollScreen(enrollID, 1, "First scan OK! Lift finger, then place again.", C_CYAN);
    DynamicJsonDocument doc(128); doc["type"] = "enroll_step1_ok"; wsBroadcast(doc);
    delay(1200);
    while (finger.getImage() != FINGERPRINT_NOFINGER) delay(100);
    drawEnrollScreen(enrollID, 1, "Place SAME finger again.", C_AMBER);
  } else {
    uint8_t res = finger.getImage();
    if (res == FINGERPRINT_NOFINGER) return;
    if (res != FINGERPRINT_OK) { drawEnrollScreen(enrollID, 1, "Image error. Try again.", C_RED); return; }
    res = finger.image2Tz(2);
    if (res != FINGERPRINT_OK) { drawEnrollScreen(enrollID, 1, "Poor quality. Try again.", C_RED); return; }
    res = finger.createModel();
    if (res != FINGERPRINT_OK) {
      drawEnrollScreen(enrollID, 1, "Fingers did not match! Retry from step 1.", C_RED);
      broadcastFPEvent("enroll_mismatch", enrollID);
      DynamicJsonDocument doc(128); doc["type"] = "enroll_mismatch"; wsBroadcast(doc);
      delay(2500); enrollStep = 0;
      drawEnrollScreen(enrollID, 0, "Place finger on sensor...", C_AMBER);
      return;
    }
    res = finger.storeModel(enrollID);
    if (res == FINGERPRINT_OK) {
      char msg[44]; sprintf(msg, "Enrolled as ID %d! Returning home...", enrollID);
      drawEnrollScreen(enrollID, 1, msg, C_GREEN);
      broadcastFPEvent("enrolled", enrollID);
      DynamicJsonDocument doc(128); doc["type"] = "enroll_done"; doc["id"] = enrollID;
      wsBroadcast(doc); delay(2000);
    } else {
      drawEnrollScreen(enrollID, 1, "Store failed. Sensor issue?", C_RED);
      broadcastFPEvent("enroll_failed", enrollID); delay(2000);
    }
    enrollStep = 0; enrollID = 1; appMode = HOME; drawHome();
  }
}

// ============================================================
//  FINGERPRINT: SCAN
// ============================================================
void handleScan() {
  uint8_t res = finger.getImage();
  if (res == FINGERPRINT_NOFINGER) return;
  if (res != FINGERPRINT_OK) return;
  res = finger.image2Tz();
  if (res != FINGERPRINT_OK) return;
  res = finger.fingerSearch();
  totalScans++;
  if (res == FINGERPRINT_OK) {
    totalMatch++;
    broadcastFPEvent("match", finger.fingerID, finger.confidence);
    drawScanResult(true, finger.fingerID, finger.confidence);
  } else {
    totalDeny++;
    broadcastFPEvent("nomatch", -1, 0);
    drawScanResult(false, -1, 0);
  }
}

// ============================================================
//  FINGERPRINT SENSOR INIT  (FIX #2 — matches working test sketch)
// ============================================================
void initFingerprint() {
  tft.fillScreen(C_BG);
  drawStatusBar();
  drawBox(20, 90, 200, 60, C_AMBER);
  dpC(102, C_AMBER, 1, "INITIALISING");
  dpC(118, C_WHITE, 1, "Fingerprint sensor...");

  // FIX: begin serial FIRST with a generous settling delay, THEN init library
  fpSerial.begin(57600, SERIAL_8N1, FP_RX, FP_TX);
  delay(1000);           // <-- critical: let UART2 and sensor fully settle

  finger.begin(57600);
  delay(200);

  // FIX: retry loop — sensor sometimes misses first verifyPassword() on cold boot
  fpReady = false;
  for (int attempt = 1; attempt <= 5; attempt++) {
    Serial.printf("[FP] verifyPassword attempt %d/5 ...\n", attempt);

    // Show attempt on screen
    tft.fillRect(20, 145, 200, 12, C_PANEL);
    char ab[28]; sprintf(ab, "Attempt %d / 5...", attempt);
    dpC(147, C_DGRAY, 1, ab);

    if (finger.verifyPassword()) {
      fpReady = true;
      break;
    }
    delay(500);
  }

  if (fpReady) {
    finger.getTemplateCount();
    Serial.printf("[FP] Ready — %d templates stored\n", finger.templateCount);
    tft.fillRect(20, 98, 200, 52, C_PANEL);
    dpC(110, C_GREEN, 2, "FP Ready!");
    char cnt[24]; sprintf(cnt, "%d templates stored", finger.templateCount);
    dpC(132, C_GRAY, 1, cnt);
    delay(1000);
  } else {
    Serial.println("[FP] AS608 NOT detected — check wiring GPIO16(RX) / GPIO17(TX)!");
    tft.fillRect(20, 98, 200, 52, C_PANEL);
    dpC(106, C_RED,   2, "FP FAILED");
    dpC(128, C_GRAY,  1, "Check GPIO16/17 wiring");
    dpC(140, C_DGRAY, 1, "Running without sensor");
    delay(2000);
  }
}

// ============================================================
//  SETUP
// ============================================================
void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println("\n========================================");
  Serial.println(" ESP32 Fingerprint Dashboard");
  Serial.println("========================================");

  pinMode(ENROLL_BTN, INPUT_PULLUP);

  // Display first
  initDisplay();

  // Splash screen
  drawBox(20, 80, 200, 80, C_CYAN);
  dpC(92,  C_CYAN,  1, "FINGERPRINT DASHBOARD");
  dpC(108, C_WHITE, 2, "Booting...");
  delay(1000);

  // WiFi
  connectWiFi();

  // Fingerprint sensor — uses fixed init function
  initFingerprint();

  // Fetch live data
  if (wifiOK) {
    tft.fillScreen(C_BG);
    drawStatusBar();
    drawBox(20, 90, 200, 60, C_CYAN);
    dpC(102, C_CYAN,  1, "FETCHING DATA");
    dpC(118, C_WHITE, 1, "Weather & Bitcoin...");
    fetchWeather();
    fetchBTC();

    // Start WebSocket server
    wsServer.begin();
    wsServer.onEvent(onWSEvent);
    Serial.println("[WS] WebSocket server started on port 81");
    Serial.print("[WS] Portal URL: http://");
    Serial.print(ipStr);
    Serial.println(":81");
  }

  drawHome();
  lastTick = lastWX = lastBTC = millis();
}

// ============================================================
//  LOOP
// ============================================================
void loop() {
  if (wifiOK) wsServer.loop();

  unsigned long now = millis();

  // --- BOOT button: hold to enroll ---
  if (appMode == HOME && digitalRead(ENROLL_BTN) == LOW) {
    delay(80);
    if (digitalRead(ENROLL_BTN) == LOW && fpReady) {
      finger.getTemplateCount();
      enrollID = finger.templateCount + 1;
      if (enrollID > 127) enrollID = 1;
      enrollStep = 0; appMode = ENROLLING;
      drawEnrollScreen(enrollID, 0, "Place finger on sensor...", C_AMBER);
      DynamicJsonDocument doc(128);
      doc["type"] = "enroll_started"; doc["id"] = enrollID;
      wsBroadcast(doc);
      while (digitalRead(ENROLL_BTN) == LOW) delay(10);
    }
  }

  // --- BOOT button during enroll: cancel ---
  if (appMode == ENROLLING && digitalRead(ENROLL_BTN) == LOW) {
    delay(80);
    if (digitalRead(ENROLL_BTN) == LOW) {
      while (digitalRead(ENROLL_BTN) == LOW) delay(10);
      enrollStep = 0; appMode = HOME; drawHome();
      DynamicJsonDocument doc(128); doc["type"] = "cancelled"; wsBroadcast(doc);
    }
  }

  // --- Fingerprint state machine ---
  if (fpReady) {
    if (appMode == ENROLLING) handleEnroll();
    else                      handleScan();
  }

  // --- Clock tick: every second ---
  if (now - lastTick >= 1000UL) {
    lastTick = now; upSec++;
    sc++; if (sc >= 60) { sc = 0; mn++; }
    if (mn >= 60) { mn = 0; hr++; }
    if (hr >= 24) hr = 0;

    // WiFi watchdog
    if (WiFi.status() != WL_CONNECTED) {
      if (wifiOK) {
        wifiOK = false;
        Serial.println("[WiFi] Lost connection — reconnecting...");
        WiFi.reconnect();
      }
    } else {
      if (!wifiOK) {
        wifiOK = true;
        ipStr = WiFi.localIP().toString();
        Serial.println("[WiFi] Reconnected: " + ipStr);
      }
      rssi = WiFi.RSSI();
    }

    if (appMode == HOME) drawStatusBar();
    if (wifiOK) broadcastStatus();
  }

  // --- Weather: every 10 minutes ---
  if (now - lastWX >= 600000UL) {
    lastWX = now;
    fetchWeather();
    if (appMode == HOME) drawHome();
  }

  // --- BTC price: every 60 seconds ---
  if (now - lastBTC >= 60000UL) {
    lastBTC = now;
    fetchBTC();
    if (appMode == HOME) drawHome();
  }
}
