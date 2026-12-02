/*
 * ===================================================================
 *  GATEWAY v3 - ESP8266 (NodeMCU) + LoRa SX1278
 * ===================================================================
 *  1. Nhận gói LoRa từ BẤT KỲ node nào đúng NETWORK_KEY + đúng thông số LoRa
 *  2. Chuyển tiếp lên SERVER (trang web + AI): POST /api/ingest
 *     -> node mới tự xuất hiện trên web, KHÔNG phải khai báo gì ở gateway
 *  3. (Tùy chọn, USE_BLYNK = 1) Đẩy 2 node ĐẦU TIÊN gateway nghe thấy lên Blynk:
 *         V0 = thông số node 1    V2 = trạng thái node 1 (0/1/2)
 *         V1 = thông số node 2    V3 = trạng thái node 2 (0/1/2)
 *         V4 = nhật ký sự kiện
 *     Blynk không tự thêm widget được nên chỉ có 2 chỗ cố định;
 *     node thứ 3 trở đi chỉ hiện trên web.
 *
 *  Gói tin: KEY,mac,status,temp,hum,smoke,flame,lat,lng,locMode,hitCount
 *
 *  Thư viện: LoRa (Sandeep Mistry); Blynk (Volodymyr Shymanskyy) nếu USE_BLYNK = 1
 *  Board: "NodeMCU 1.0 (ESP-12E Module)"
 * ===================================================================
 */

#define USE_BLYNK 1          // 1 = vẫn đẩy 2 node đầu lên Blynk, 0 = chỉ dùng web mới

#if USE_BLYNK
// Phải đặt TRƯỚC các dòng #include. Lấy trên blynk.cloud
#define BLYNK_TEMPLATE_ID   "TMPL66IvqZyWq"
#define BLYNK_TEMPLATE_NAME "Forest Fire"
#define BLYNK_AUTH_TOKEN    "DAN_TOKEN_BLYNK_MOI_CUA_BAN"
#endif

#include <SPI.h>
#include <LoRa.h>
#include <ESP8266WiFi.h>
#include <ESP8266HTTPClient.h>
#include <WiFiClientSecure.h>
#if USE_BLYNK
#include <BlynkSimpleEsp8266.h>
#endif

// ===================== CẤU HÌNH (ĐỔI Ở ĐÂY) =====================
const char* WIFI_SSID   = "TEN_WIFI";
const char* WIFI_PASS   = "MAT_KHAU_WIFI";
const char* SERVER_URL  = "http://192.168.1.20:3000/api/ingest";   // IP máy chạy server (hoặc https://tên-miền/api/ingest)
const char* INGEST_KEY  = "doi-chuoi-bi-mat-cua-ban";              // trùng INGEST_KEY của server
const char* NETWORK_KEY = "FW";                                    // trùng NETWORK_KEY của node

#define OFFLINE_AFTER_S 90       // quá số giây này không nhận được tin -> báo mất kết nối (Blynk)

// Chu kỳ đẩy lên Blynk (tiết kiệm số "message" của gói Free)
#define BLYNK_EVERY_NORMAL_MS  600000UL   // bình thường: 10 phút/lần
#define BLYNK_EVERY_WARNING_MS  60000UL   // bất thường : 1 phút/lần
#define BLYNK_EVERY_FIRE_MS     20000UL   // cháy       : 20 giây/lần

// ===================== CHÂN LORA (NodeMCU) - GIỮ NGUYÊN NHƯ CODE CŨ =====================
// SCK=D5(14) MISO=D6(12) MOSI=D7(13) là SPI phần cứng
#define LORA_SS    15   // D8
#define LORA_RST   16   // D0
#define LORA_DIO0  4    // D2
#define LORA_FREQ  433E6

// ===================== TRẠNG THÁI 2 NODE ĐẦU (cho Blynk) =====================
#define BLYNK_NODES 2
struct NodeData {
  bool used = false;
  String mac;
  int status = 0;
  float temp = 0, hum = 0;
  int smoke = 0, flame = 0, cnt = 0;
  unsigned long last = 0, lastPush = 0;
  bool pushed = false, offlineSent = false;
};
NodeData nodes[BLYNK_NODES];

// ===================== TIỆN ÍCH =====================
const char* statusText(int s) {
  if (s >= 2) return "CẢNH BÁO CHÁY";
  if (s == 1) return "BẤT THƯỜNG";
  return "BÌNH THƯỜNG";
}

// Chỉ giữ ký tự hợp lệ của MAC để JSON luôn đúng
String cleanMac(const String& s) {
  String o;
  for (unsigned i = 0; i < s.length() && o.length() < 17; i++) {
    char c = toupper(s[i]);
    if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'F') || c == ':') o += c;
  }
  return o;
}

// ===================== ĐẨY LÊN SERVER =====================
int postJson(WiFiClient& client, const String& json) {
  HTTPClient http;
  http.setTimeout(2000);
  if (!http.begin(client, SERVER_URL)) return -1;
  http.addHeader("Content-Type", "application/json");
  http.addHeader("x-key", INGEST_KEY);
  int code = http.POST(json);
  http.end();
  return code;
}

void pushToServer(const String& mac, const String* f, int rssi) {
  if (WiFi.status() != WL_CONNECTED) return;
  String json = "{\"mac\":\"" + mac + "\"" +
                ",\"status\":" + String(f[2].toInt()) +
                ",\"t\":" + String(f[3].toFloat(), 1) +
                ",\"h\":" + String(f[4].toFloat(), 1) +
                ",\"gas\":" + String(f[5].toInt()) +
                ",\"flame\":" + String(f[6].toInt()) +
                ",\"lat\":" + String(f[7].toDouble(), 6) +
                ",\"lon\":" + String(f[8].toDouble(), 6) +
                ",\"fix\":" + String(f[9].toInt()) +
                ",\"hit\":" + String(f[10].toInt()) +
                ",\"rssi\":" + String(rssi) + "}";

  int code;
  if (strncmp(SERVER_URL, "https", 5) == 0) {
    WiFiClientSecure c;
    c.setInsecure();                 // không kiểm chứng chứng chỉ (đủ cho demo)
    code = postJson(c, json);
  } else {
    WiFiClient c;
    code = postJson(c, json);
  }
  Serial.printf("  -> server %d\n", code);
}

// ===================== BLYNK (TÙY CHỌN) =====================
#if USE_BLYNK
void blynkEvent(const String& text) {
  Serial.println("[Event] " + text);
  if (Blynk.connected()) Blynk.virtualWrite(V4, text);
}

void pushNode(int slot) {
  if (!Blynk.connected()) return;
  NodeData& n = nodes[slot];
  String t = String(statusText(n.status)) + " | " + String(n.temp, 1) + "°C " +
             String(n.hum, 0) + "% | Khói " + String(n.smoke) +
             " | Lửa " + (n.flame ? "CÓ" : "không") + " | " + String(n.cnt) + "/3";
  Blynk.virtualWrite(slot == 0 ? V0 : V1, t);
  Blynk.virtualWrite(slot == 0 ? V2 : V3, n.status);
  n.lastPush = millis();
  n.pushed = true;
  n.offlineSent = false;
}

unsigned long pushInterval(int status) {
  if (status >= 2) return BLYNK_EVERY_FIRE_MS;
  if (status == 1) return BLYNK_EVERY_WARNING_MS;
  return BLYNK_EVERY_NORMAL_MS;
}

void blynkPeriodic() {
  if (!Blynk.connected()) return;
  unsigned long now = millis();
  for (int s = 0; s < BLYNK_NODES; s++) {
    NodeData& n = nodes[s];
    if (!n.used) continue;
    bool offline = (now - n.last) / 1000 > OFFLINE_AFTER_S;
    if (offline) {
      if (!n.offlineSent) {
        n.offlineSent = true;
        Blynk.virtualWrite(s == 0 ? V0 : V1, "MẤT KẾT NỐI (không nhận được tin LoRa)");
        blynkEvent("Node " + String(s + 1) + ": MẤT KẾT NỐI");
      }
    } else if (!n.pushed || now - n.lastPush >= pushInterval(n.status)) {
      pushNode(s);
    }
  }
}

void blynkTick() {
  if (WiFi.status() != WL_CONNECTED) return;
  if (Blynk.connected()) { Blynk.run(); return; }
  static unsigned long lastTry = 0;
  if (millis() - lastTry > 20000) {
    lastTry = millis();
    Serial.println("Thu ket noi Blynk...");
    if (Blynk.connect(3000)) Serial.println("Blynk OK");
  }
}

// MAC đầu tiên -> slot 1, MAC thứ hai -> slot 2 (theo thứ tự nghe thấy, giữ trong RAM)
void updateBlynkSlot(const String& mac, const String* f) {
  int slot = -1;
  for (int i = 0; i < BLYNK_NODES; i++) if (nodes[i].used && nodes[i].mac == mac) slot = i;
  if (slot < 0) {
    for (int i = 0; i < BLYNK_NODES; i++) if (!nodes[i].used) { nodes[i].used = true; nodes[i].mac = mac; slot = i; break; }
  }
  if (slot < 0) return;             // node thứ 3 trở đi: chỉ lên web

  NodeData& n = nodes[slot];
  int prev = n.pushed ? n.status : 0;
  bool wasOffline = n.pushed && ((millis() - n.last) / 1000 > OFFLINE_AFTER_S);

  n.status = f[2].toInt();
  n.temp   = f[3].toFloat();
  n.hum    = f[4].toFloat();
  n.smoke  = f[5].toInt();
  n.flame  = f[6].toInt();
  n.cnt    = f[10].toInt();
  n.last   = millis();

  if (n.status != prev || !n.pushed || wasOffline) {
    if (n.status != prev) {
      blynkEvent("Node " + String(slot + 1) + ": " + statusText(n.status) +
                 " (" + String(n.cnt) + "/3 cảm biến)");
    }
    pushNode(slot);
  }
}
#endif

// ===================== XỬ LÝ GÓI LORA =====================
void handleLoRa() {
  int size = LoRa.parsePacket();
  if (size == 0) return;

  String msg;
  while (LoRa.available()) msg += (char)LoRa.read();
  int rssi = LoRa.packetRssi();
  Serial.printf("[RX] %s (RSSI %d)\n", msg.c_str(), rssi);

  String f[11];
  int count = 0, start = 0;
  for (int i = 0; i <= (int)msg.length() && count < 11; i++) {
    if (i == (int)msg.length() || msg[i] == ',') {
      f[count++] = msg.substring(start, i);
      start = i + 1;
    }
  }
  if (count < 11 || f[0] != NETWORK_KEY) { Serial.println("  -> Goi tin khong hop le / sai khoa, bo qua"); return; }

  String mac = cleanMac(f[1]);
  if (mac.length() != 17) { Serial.println("  -> MAC khong hop le, bo qua"); return; }

  pushToServer(mac, f, rssi);
#if USE_BLYNK
  updateBlynkSlot(mac, f);
#endif
}

// ===================== SETUP / LOOP =====================
void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("\n=== GATEWAY v3 KHOI DONG ===");

  LoRa.setPins(LORA_SS, LORA_RST, LORA_DIO0);
  if (!LoRa.begin(LORA_FREQ)) {
    Serial.println("LOI: Khong khoi dong duoc LoRa! Kiem tra day noi.");
    while (true) delay(1000);
  }
  // PHẢI GIỐNG HỆT bên node
  LoRa.setSpreadingFactor(9);
  LoRa.setSignalBandwidth(125E3);
  LoRa.setCodingRate4(5);
  LoRa.setSyncWord(0xF3);
  LoRa.enableCrc();
  Serial.println("LoRa OK");

  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  Serial.print("Ket noi WiFi");
  unsigned long t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 20000) {
    delay(500);
    Serial.print(".");
  }
  if (WiFi.status() == WL_CONNECTED) {
    Serial.printf("\nWiFi OK, IP gateway: %s\n", WiFi.localIP().toString().c_str());
  } else {
    Serial.println("\nKhong ket noi duoc WiFi (van nhan LoRa nhung khong day duoc len server)");
  }

#if USE_BLYNK
  Blynk.config(BLYNK_AUTH_TOKEN);
#endif
}

void loop() {
  handleLoRa();
#if USE_BLYNK
  blynkTick();
  blynkPeriodic();
#endif

  static unsigned long lastWifiCheck = 0;
  if (millis() - lastWifiCheck > 15000) {
    lastWifiCheck = millis();
    if (WiFi.status() != WL_CONNECTED) WiFi.reconnect();
  }
}
