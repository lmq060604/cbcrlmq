/*
 * ===================================================================
 *  NODE (DÙNG CHUNG CHO MỌI NODE) - GIÁM SÁT CHÁY RỪNG - ESP32 + LoRa SX1278 + GPS NEO-6M
 *  Cảm biến: DHT22 (nhiệt độ/độ ẩm), MQ-2 (khói/khí gas), LM393 (lửa)
 * ===================================================================
 *  Logic:
 *    - Mỗi cảm biến vượt ngưỡng được tính là 1 "hit"
 *    - 0 hit      -> status 0: BÌNH THƯỜNG
 *    - 1-2 hit    -> status 1: BẤT THƯỜNG
 *    - 3 hit      -> status 2: CẢNH BÁO CHÁY
 *
 *  Gói tin LoRa (chuỗi CSV):
 *    KEY,mac,status,temp,hum,smoke,flame,lat,lng,locMode,hitCount
 *    (mac = địa chỉ MAC của chính chip ESP32 -> node tự định danh, KHÔNG cần đánh số node)
 *    (locMode: 0 = GPS chưa fix, 1 = GPS, 2 = vị trí cố định)
 *
 *  Thư viện cần cài (Library Manager):
 *    - LoRa            (Sandeep Mistry)
 *    - DHT sensor library (Adafruit) + Adafruit Unified Sensor
 *    - TinyGPSPlus     (Mikal Hart)
 *
 *  Board: "ESP32 Dev Module"
 * ===================================================================
 */

#include <SPI.h>
#include <LoRa.h>
#include <DHT.h>
#include <TinyGPSPlus.h>
#include <HardwareSerial.h>

// ===================== CẤU HÌNH NODE (SỬA Ở ĐÂY) =====================
// Mạng LoRa: PHẢI TRÙNG với gateway. Mỗi node tự định danh bằng MAC của chip
// => MỌI node nạp CÙNG 1 file này, thêm node mới không cần sửa gì ở gateway.
const char* NETWORK_KEY = "FW";
String myMac;

// ---- VỊ TRÍ DỰ PHÒNG (TÙY CHỌN, khác nhau theo từng node) ----
// Để 0.0 = không dùng: GPS chưa fix thì web hiện 'chưa có GPS'.
// Muốn test trong nhà: điền tọa độ lấy từ Google Maps rồi đặt USE_FIXED_LOCATION = 1.
// Dùng khi GPS chưa bắt được vệ tinh (hoặc khi USE_FIXED_LOCATION = 1)
const double FALLBACK_LAT = 0.0;
const double FALLBACK_LNG = 0.0;

// 0 = dùng GPS NEO-6M khi đã fix; chưa fix thì dùng vị trí cố định ở trên  <-- mặc định
// 1 = LUÔN gửi vị trí cố định ở trên (dùng khi test trong nhà, GPS không fix)
#define USE_FIXED_LOCATION 0

// Ngưỡng cảm biến
#define TEMP_THRESHOLD   50.0     // °C   : nhiệt độ >= ngưỡng là "hit"
#define SMOKE_THRESHOLD  1800     // ADC 0-4095 : MQ-2 >= ngưỡng là "hit" (cần hiệu chỉnh!)
#define FLAME_ACTIVE_LEVEL LOW    // Module LM393 xuất mức LOW khi thấy lửa

// Thời gian
#define MQ2_WARMUP_MS      30000UL   // bỏ qua MQ-2 trong 30s đầu sau khi bật nguồn
#define SENSOR_PERIOD_MS   2000UL    // chu kỳ đọc cảm biến (DHT22 tối thiểu 2s)
#define SEND_NORMAL_MS     15000UL   // chu kỳ gửi khi bình thường
#define SEND_WARNING_MS    5000UL    // chu kỳ gửi khi bất thường
#define SEND_FIRE_MS       2000UL    // chu kỳ gửi khi cháy

// ===================== CHÂN KẾT NỐI =====================
// LoRa SX1278 (SPI mặc định VSPI: SCK=18, MISO=19, MOSI=23)
#define LORA_SS    5
#define LORA_RST   14
#define LORA_DIO0  26
#define LORA_FREQ  433E6

// DHT22
#define DHT_PIN    4
#define DHT_TYPE   DHT22

// MQ-2 (AO qua cầu phân áp -> GPIO34, chỉ nhập)
#define MQ2_PIN    34

// LM393 Flame sensor (chân DO)
#define FLAME_PIN  27

// GPS NEO-6M -> UART2
#define GPS_RX_PIN 16   // nối với TX của NEO-6M
#define GPS_TX_PIN 17   // nối với RX của NEO-6M
#define GPS_BAUD   9600

// Còi báo (tuỳ chọn, bỏ qua nếu không dùng)
#define BUZZER_PIN 25

// ===================== ĐỐI TƯỢNG =====================
DHT dht(DHT_PIN, DHT_TYPE);
TinyGPSPlus gps;
HardwareSerial gpsSerial(2);

// ===================== BIẾN TOÀN CỤC =====================
float temperature = 0, humidity = 0;
int   smokeValue  = 0;
bool  flameDetected = false;

double curLat = FALLBACK_LAT, curLng = FALLBACK_LNG;
bool   gpsFix = false;
int    locMode = 0;        // 0: GPS chưa fix (dùng vị trí dự phòng), 1: GPS, 2: vị trí cố định

int hitCount = 0;
int status = 0;            // 0 bình thường, 1 bất thường, 2 cháy
int lastSentStatus = 0;

unsigned long lastSensorRead = 0;
unsigned long lastSend = 0;
bool firstSent = false;      // gói đầu tiên gửi ngay sau khi bật nguồn -> node tự hiện trên web
unsigned long sendJitter = 0;

// ===================== ĐỌC CẢM BIẾN =====================
int readSmokeAvg() {
  long sum = 0;
  for (int i = 0; i < 10; i++) {
    sum += analogRead(MQ2_PIN);
    delay(2);
  }
  return sum / 10;
}

void updateGPS() {
  gpsFix = (gps.location.isValid() && gps.location.age() < 5000);
#if USE_FIXED_LOCATION
  curLat = FALLBACK_LAT;
  curLng = FALLBACK_LNG;
  locMode = 2;
#else
  if (gpsFix) {
    curLat = gps.location.lat();
    curLng = gps.location.lng();
    locMode = 1;
  } else {
    curLat = FALLBACK_LAT;
    curLng = FALLBACK_LNG;
    locMode = 0;
  }
#endif
}

void readSensors() {
  float t = dht.readTemperature();
  float h = dht.readHumidity();
  if (!isnan(t)) temperature = t;   // nếu đọc lỗi thì giữ giá trị cũ
  if (!isnan(h)) humidity = h;

  smokeValue = readSmokeAvg();
  flameDetected = (digitalRead(FLAME_PIN) == FLAME_ACTIVE_LEVEL);

  updateGPS();
}

// ===================== ĐÁNH GIÁ TRẠNG THÁI =====================
void evaluateStatus() {
  bool tempHit  = (temperature >= TEMP_THRESHOLD);
  bool smokeHit = (millis() > MQ2_WARMUP_MS) && (smokeValue >= SMOKE_THRESHOLD);
  bool flameHit = flameDetected;

  hitCount = (tempHit ? 1 : 0) + (smokeHit ? 1 : 0) + (flameHit ? 1 : 0);

  if (hitCount >= 3)      status = 2;
  else if (hitCount >= 1) status = 1;
  else                    status = 0;

  // Còi: bật liên tục khi cháy
  digitalWrite(BUZZER_PIN, status == 2 ? HIGH : LOW);
}

// ===================== GỬI LORA =====================
void sendLoRa() {
  char buf[128];
  snprintf(buf, sizeof(buf), "%s,%s,%d,%.1f,%.1f,%d,%d,%.6f,%.6f,%d,%d",
           NETWORK_KEY, myMac.c_str(), status, temperature, humidity, smokeValue,
           flameDetected ? 1 : 0, curLat, curLng, locMode, hitCount);

  LoRa.beginPacket();
  LoRa.print(buf);
  LoRa.endPacket();          // blocking: chờ gửi xong

  Serial.print("[TX] ");
  Serial.println(buf);
}

// ===================== ĐỊNH DANH NODE BẰNG MAC =====================
String makeMac() {
  uint64_t id = ESP.getEfuseMac();
  char b[18];
  snprintf(b, sizeof(b), "%02X:%02X:%02X:%02X:%02X:%02X",
           (uint8_t)(id), (uint8_t)(id >> 8), (uint8_t)(id >> 16),
           (uint8_t)(id >> 24), (uint8_t)(id >> 32), (uint8_t)(id >> 40));
  return String(b);
}

// ===================== SETUP =====================
void setup() {
  Serial.begin(115200);
  delay(500);
  myMac = makeMac();
  Serial.printf("\n=== NODE %s KHOI DONG ===\n", myMac.c_str());

  pinMode(FLAME_PIN, INPUT);
  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, LOW);
  analogReadResolution(12);                 // 0-4095
  analogSetPinAttenuation(MQ2_PIN, ADC_11db);

  dht.begin();
  gpsSerial.begin(GPS_BAUD, SERIAL_8N1, GPS_RX_PIN, GPS_TX_PIN);

  LoRa.setPins(LORA_SS, LORA_RST, LORA_DIO0);
  if (!LoRa.begin(LORA_FREQ)) {
    Serial.println("LOI: Khong khoi dong duoc LoRa! Kiem tra day noi.");
    while (true) delay(1000);
  }
  // Các thông số này PHẢI GIỐNG HỆT bên gateway
  LoRa.setSpreadingFactor(9);
  LoRa.setSignalBandwidth(125E3);
  LoRa.setCodingRate4(5);
  LoRa.setSyncWord(0xF3);
  LoRa.setTxPower(17);
  LoRa.enableCrc();
  Serial.println("LoRa OK");

  randomSeed(esp_random());
  sendJitter = random(0, 1000);
}

// ===================== LOOP =====================
void loop() {
  // Luôn đọc dữ liệu GPS liên tục
  while (gpsSerial.available()) {
    gps.encode(gpsSerial.read());
  }

  unsigned long now = millis();

  // Đọc cảm biến định kỳ
  if (now - lastSensorRead >= SENSOR_PERIOD_MS) {
    lastSensorRead = now;
    readSensors();
    evaluateStatus();
    if (!firstSent) { firstSent = true; lastSend = 0; sendLoRa(); lastSend = now; lastSentStatus = status; }

    Serial.printf("T=%.1fC H=%.1f%% MQ2=%d Lua=%d GPS=%s(%u sat) -> hit=%d status=%d\n",
                  temperature, humidity, smokeValue, flameDetected,
                  gpsFix ? "FIX" : "NOFIX", gps.satellites.value(), hitCount, status);
  }

  // Chu kỳ gửi phụ thuộc trạng thái
  unsigned long interval = SEND_NORMAL_MS;
  if (status == 1) interval = SEND_WARNING_MS;
  if (status == 2) interval = SEND_FIRE_MS;

  bool statusChanged = (status != lastSentStatus);   // gửi ngay khi đổi trạng thái

  if (statusChanged || (now - lastSend >= interval + sendJitter)) {
    lastSend = now;
    lastSentStatus = status;
    sendJitter = random(0, 1000);   // lệch ngẫu nhiên để 2 node đỡ đụng nhau
    sendLoRa();
  }
}
