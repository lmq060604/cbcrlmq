# HƯỚNG DẪN: Hệ thống giám sát cháy rừng v3
**ESP32 node → LoRa → ESP8266 gateway → Server → Trang web (bản đồ Google) + AI đề xuất**

---

## 0. Node "tự kết nối" gateway như thế nào (đọc trước)

LoRa **không có bước quét rồi kết nối** như WiFi/Bluetooth. Cơ chế thực tế (và đã được code sẵn) là:

1. Mỗi ESP32 node **phát** gói tin LoRa định kỳ, kèm `NETWORK_KEY` và MAC của chip.
2. ESP8266 gateway **luôn lắng nghe** đúng tần số 433 MHz + SF9 + BW125k + sync word 0xF3.
3. Gói nào đúng khóa thì gateway chuyển lên server; server thấy MAC lạ sẽ **tự tạo node mới** trên web.

Kết quả giống hệt điều bạn muốn: bật nguồn node mới (nạp cùng 1 file `node_esp32.ino`) -> vài giây sau nó hiện trên web, gateway **không cần sửa/nạp lại**. Node gửi gói đầu tiên ngay khi bật nguồn.
(Chỉ Blynk là có giới hạn 2 node đầu; web thì không giới hạn.)

**Bạn cần cung cấp cho server:**
- API key của AI (Gemini hoặc Anthropic) -> đặt bằng biến môi trường, không dán vào code.
- `INGEST_KEY` (tự đặt, trùng gateway).
- (Tùy chọn khi đưa lên internet) `DASH_PASS` để đặt mật khẩu cho trang web (tài khoản mặc định `admin`).

---

## 1. Cần những file nào?

Đúng như bạn hiểu, nhưng **node chỉ cần 1 file dùng chung** (không còn node1/node2 riêng):

| File | Chạy ở đâu | Số lượng |
|---|---|---|
| `node_esp32/node_esp32.ino` | Mọi ESP32 node (nạp **cùng 1 file**) | Bao nhiêu node cũng được |
| `gateway_esp8266/gateway_esp8266.ino` | ESP8266 gateway | 1 |
| `server/server.js` | Máy tính/VPS: nhận dữ liệu, **tự thêm node**, gọi AI | 1 |
| `server/index.html` | Trang web, do `server.js` phục vụ (hai file nằm cùng thư mục) | 1 |
| `server/package.json` | Để chạy `npm start` / đưa lên hosting | 1 |

```
[ESP32 node 1] ─┐
[ESP32 node 2] ─┼─ LoRa ─► [ESP8266 gateway] ─ WiFi ─► [server.js] ─► index.html (web + Google Maps)
[ESP32 node N] ─┘            │                              └─► API của AI (đề xuất xử lý)
                             └─► Blynk (tùy chọn, 2 node đầu)
```

**Vì sao thêm node không cần cấu hình lại gateway:** LoRa không có bước "kết nối" như Bluetooth. Mọi node và gateway dùng chung *tần số + sync word + các thông số LoRa + NETWORK_KEY*. Mỗi node tự định danh bằng **MAC của chip ESP32**. Gateway nhận gói đúng khóa là chuyển lên server; server thấy MAC lạ thì tự tạo node mới và lưu lại (`data.json`). Muốn thêm node: nạp cùng file `node_esp32.ino`, bật nguồn.

**Gói tin:** `KEY,mac,status,temp,hum,smoke,flame,lat,lng,locMode,hitCount`
(giống gói cũ `FW,id,...`, chỉ đổi `id` thành `mac`, và `FW` giờ là `NETWORK_KEY`).

---

## 2. Code cũ cần sửa gì? (có phức tạp không)

### Node: sửa nhẹ, chưa tới 20 dòng code (5 chỗ)
Mình lấy đúng `node1_esp32.ino` của bạn làm gốc, **giữ nguyên** toàn bộ: đọc cảm biến, ngưỡng, `evaluateStatus()`, còi, GPS, chu kỳ gửi, thông số LoRa. Chỉ đổi những chỗ sau (diff thật giữa file cũ và file mới):

```diff
--- node1_esp32.ino (cu)
+++ node_esp32.ino (moi)
@@ -1,6 +1,6 @@
 /*
  * ===================================================================
- *  NODE 1 (Núi Vũng Chua) - GIÁM SÁT CHÁY RỪNG - ESP32 + LoRa SX1278 + GPS NEO-6M
+ *  NODE (DÙNG CHUNG CHO MỌI NODE) - GIÁM SÁT CHÁY RỪNG - ESP32 + LoRa SX1278 + GPS NEO-6M
  *  Cảm biến: DHT22 (nhiệt độ/độ ẩm), MQ-2 (khói/khí gas), LM393 (lửa)
  * ===================================================================
  *  Logic:
@@ -10,7 +10,8 @@
  *    - 3 hit      -> status 2: CẢNH BÁO CHÁY
  *
  *  Gói tin LoRa (chuỗi CSV):
- *    FW,id,status,temp,hum,smoke,flame,lat,lng,locMode,hitCount
+ *    KEY,mac,status,temp,hum,smoke,flame,lat,lng,locMode,hitCount
+ *    (mac = địa chỉ MAC của chính chip ESP32 -> node tự định danh, KHÔNG cần đánh số node)
  *    (locMode: 0 = GPS chưa fix, 1 = GPS, 2 = vị trí cố định)
  *
  *  Thư viện cần cài (Library Manager):
@@ -29,12 +30,17 @@
 #include <HardwareSerial.h>
 
 // ===================== CẤU HÌNH NODE (SỬA Ở ĐÂY) =====================
-#define NODE_ID 1                 // Node 1 - Núi Vũng Chua
-
-// ---- VỊ TRÍ ĐẶT NODE 1: Núi Vũng Chua (lấy từ Google Maps) ----
+// Mạng LoRa: PHẢI TRÙNG với gateway. Mỗi node tự định danh bằng MAC của chip
+// => MỌI node nạp CÙNG 1 file này, thêm node mới không cần sửa gì ở gateway.
+const char* NETWORK_KEY = "FW";
+String myMac;
+
+// ---- VỊ TRÍ DỰ PHÒNG (TÙY CHỌN, khác nhau theo từng node) ----
+// Để 0.0 = không dùng: GPS chưa fix thì web hiện 'chưa có GPS'.
+// Muốn test trong nhà: điền tọa độ lấy từ Google Maps rồi đặt USE_FIXED_LOCATION = 1.
 // Dùng khi GPS chưa bắt được vệ tinh (hoặc khi USE_FIXED_LOCATION = 1)
-const double FALLBACK_LAT = 13.742121;
-const double FALLBACK_LNG = 109.190600;
+const double FALLBACK_LAT = 0.0;
+const double FALLBACK_LNG = 0.0;
 
 // 0 = dùng GPS NEO-6M khi đã fix; chưa fix thì dùng vị trí cố định ở trên  <-- mặc định
 // 1 = LUÔN gửi vị trí cố định ở trên (dùng khi test trong nhà, GPS không fix)
@@ -159,8 +165,8 @@
 // ===================== GỬI LORA =====================
 void sendLoRa() {
   char buf[128];
-  snprintf(buf, sizeof(buf), "FW,%d,%d,%.1f,%.1f,%d,%d,%.6f,%.6f,%d,%d",
-           NODE_ID, status, temperature, humidity, smokeValue,
+  snprintf(buf, sizeof(buf), "%s,%s,%d,%.1f,%.1f,%d,%d,%.6f,%.6f,%d,%d",
+           NETWORK_KEY, myMac.c_str(), status, temperature, humidity, smokeValue,
            flameDetected ? 1 : 0, curLat, curLng, locMode, hitCount);
 
   LoRa.beginPacket();
@@ -171,11 +177,22 @@
   Serial.println(buf);
 }
 
+// ===================== ĐỊNH DANH NODE BẰNG MAC =====================
+String makeMac() {
+  uint64_t id = ESP.getEfuseMac();
+  char b[18];
+  snprintf(b, sizeof(b), "%02X:%02X:%02X:%02X:%02X:%02X",
+           (uint8_t)(id), (uint8_t)(id >> 8), (uint8_t)(id >> 16),
+           (uint8_t)(id >> 24), (uint8_t)(id >> 32), (uint8_t)(id >> 40));
+  return String(b);
+}
+
 // ===================== SETUP =====================
 void setup() {
   Serial.begin(115200);
   delay(500);
-  Serial.printf("\n=== NODE %d KHOI DONG ===\n", NODE_ID);
+  myMac = makeMac();
+  Serial.printf("\n=== NODE %s KHOI DONG ===\n", myMac.c_str());
 
   pinMode(FLAME_PIN, INPUT);
   pinMode(BUZZER_PIN, OUTPUT);
```

`node2_esp32.ino` giống node1 chỉ khác `NODE_ID` và tọa độ dự phòng, nên **bỏ luôn**: dùng 1 file chung.
Vị trí dự phòng giờ để `0.0` (không dùng). Cả 2 node của bạn đã có GPS fix nên không cần; chỉ điền khi test trong nhà.

### Gateway: viết lại, nhưng ngắn gọn hơn
- **Giữ nguyên:** chân LoRa (SS=15, RST=16, DIO0=4), thông số **SF9, BW125k, CR4/5, sync word 0xF3, CRC**, cách đẩy Blynk (V0 đến V4), cơ chế "mất kết nối".
- **Bỏ:** trang bản đồ OpenStreetMap chạy ngay trên gateway và giới hạn `MAX_NODE 2`. Trang web mới ở server thay thế và có Google Maps nhúng.
- **Thêm:** chuyển tiếp mọi gói hợp lệ lên server bằng HTTP POST.
- **Blynk (`USE_BLYNK 1`):** Blynk không tự thêm widget được, nên chỉ 2 node **đầu tiên gateway nghe thấy** được gán vào Node1/Node2 (theo thứ tự nghe, lưu trong RAM). Node thứ 3 trở đi chỉ lên web. Đặt `USE_BLYNK 0` nếu không cần.

> **Quan trọng:** mọi thông số LoRa (tần số, SF, BW, CR, sync word, CRC) ở node và gateway phải **giống hệt nhau**, nếu không sẽ không nhận được gì. Cả hai file mới đều đã khớp với code cũ của bạn.

---

## 3. Chuẩn bị

1. **Máy chạy server** có Node.js 18+ (nodejs.org). Kiểm tra: `node -v`.
2. **API key của AI** (mục 4).
3. Arduino IDE + board package ESP32 và ESP8266 (giữ nguyên như đang dùng).
4. Thư viện (giữ như code cũ): LoRa (Sandeep Mistry); DHT sensor library + Adafruit Unified Sensor; TinyGPSPlus; Blynk (nếu `USE_BLYNK 1`).

---

## 4. API của AI: viết ở đâu, lấy key ở đâu

**API của AI nằm ở server (`server.js`, hàm `askAI()`)**, không nằm trong trang web hay ESP, vì key để trong web thì ai mở web cũng lấy được.

Luồng: node báo BẤT THƯỜNG hoặc CHÁY → server nhận → server gọi API AI → lưu câu trả lời → trang web hiển thị.

**Lấy key:** tạo Gemini API key tại [Google AI Studio](https://aistudio.google.com/apikey), hoặc tạo Anthropic API key tại trang quản trị Anthropic.

**Đặt key cho server (không ghi vào file code):**
- Gemini, Windows PowerShell: nhập key bằng SecureString theo lệnh ở mục 5 để key không xuất hiện trong history.
- Gemini, Linux/macOS: `export GEMINI_API_KEY="..."`
- Claude, Windows PowerShell: `$env:ANTHROPIC_API_KEY="sk-ant-..."`
- Claude, Linux/macOS: `export ANTHROPIC_API_KEY="sk-ant-..."`
- Hosting (Render/Railway): mục *Environment Variables*.

Mặc định server gọi Gemini API trực tiếp (`gemini-3.1-flash-lite`, thinking mức low). Khi khởi động, terminal in provider/model và trạng thái key (không in key). Nếu dùng dịch vụ tương thích OpenAI, đặt `AI_PROVIDER=openai`, `AI_BASE_URL` và `AI_MODEL`. Claude được nhận diện tự động khi dùng key `sk-ant-...`.

**Chi phí:** server chỉ gọi AI khi status khác 0, tối đa **1 lần mỗi 2 phút cho mỗi node**. Nút "Hỏi AI" trên web để hỏi thủ công. Đổi model bằng biến `AI_MODEL`. Sửa nội dung câu hỏi ở biến `prompt` trong `askAI()`.

---

## 5. Chạy server

1. Vào thư mục `server/`, mở terminal tại đó.
2. Chạy (PowerShell):

```powershell
$secret = Read-Host "Gemini API key" -AsSecureString
$ptr = [Runtime.InteropServices.Marshal]::SecureStringToBSTR($secret)
try { $env:GEMINI_API_KEY = [Runtime.InteropServices.Marshal]::PtrToStringBSTR($ptr) }
finally { [Runtime.InteropServices.Marshal]::ZeroFreeBSTR($ptr) }
Remove-Item Env:AI_PROVIDER -ErrorAction SilentlyContinue
$env:INGEST_KEY="doi-chuoi-bi-mat-cua-ban"
node server.js
```

3. Mở `http://localhost:3000`. Lúc đầu hiện "Chưa có node nào".

**Thử không cần phần cứng** (terminal khác):

```bash
curl -X POST http://localhost:3000/api/ingest -H "x-key: doi-chuoi-bi-mat-cua-ban" -d "{\"mac\":\"AA:BB:CC:DD:EE:01\",\"t\":31,\"h\":70,\"gas\":3500,\"flame\":1,\"lat\":13.742,\"lon\":109.19,\"status\":2,\"hit\":3,\"fix\":1}"
```

Tải lại web: node xuất hiện, có bản đồ, banner đỏ, vài giây sau có đề xuất của AI.

**Lấy IP máy server** để gateway gọi tới: Windows chạy `ipconfig`, lấy IPv4 (ví dụ `192.168.1.20`). Máy server và gateway phải **cùng mạng WiFi**; cho phép port 3000 qua tường lửa Windows.

---

## 6. Nạp gateway ESP8266

Mở `gateway_esp8266.ino`, sửa mục "CẤU HÌNH":

| Biến | Giá trị |
|---|---|
| `WIFI_SSID`, `WIFI_PASS` | WiFi của bạn |
| `SERVER_URL` | `http://<IP máy server>:3000/api/ingest` |
| `INGEST_KEY` | trùng `INGEST_KEY` của server |
| `NETWORK_KEY` | trùng node (mặc định `FW`) |
| `BLYNK_AUTH_TOKEN` | token Blynk (**xem lưu ý bảo mật ở mục 9**) |

Serial Monitor 115200: thấy `[RX] ...` khi nhận gói và `-> server 200` khi đẩy thành công.

---

## 7. Nạp node ESP32

Mở `node_esp32.ino`. Phần lớn đã là code cũ của bạn nên **không cần đổi gì** nếu mạch giữ nguyên. Chỉ cần kiểm tra:
- `NETWORK_KEY` trùng gateway.
- (tùy chọn) `FALLBACK_LAT/LNG` nếu muốn có vị trí dự phòng.

Nạp **cùng 1 file** cho từng node. Serial Monitor in `NODE <MAC> KHOI DONG`, chính là ID của node trên web.

---

## 8. Dùng trang web

- Node tự hiện khi gateway nhận gói đầu tiên; web tự làm mới mỗi 5 giây.
- **Bấm vào tên node** để đổi tên (ví dụ "Núi Vũng Chua").
- Thẻ đổi màu: xanh (bình thường), cam (bất thường), đỏ (cháy); node nguy hiểm xếp lên đầu; có banner đỏ khi có node cháy.
- **Bản đồ Google** nhúng khi node có tọa độ, kèm link **Chỉ đường (Google Maps)**; dòng nhỏ cho biết vị trí lấy từ GPS, vị trí cố định hay dự phòng.
- Khung **Đề xuất của AI** hiện khi status khác 0; nút **Hỏi AI** để hỏi lại. Nút **Chat với AI** mở hội thoại theo từng node; AI nhận số liệu cảm biến làm ngữ cảnh và giữ tối đa 5 lượt trao đổi trong phiên trang.
- Node im quá 90 giây: hiện "offline" (thẻ mờ).

---

## 9. Đưa lên internet và bảo mật

| Cách | Ghi chú |
|---|---|
| **Chạy trong LAN** | Đơn giản nhất cho demo. |
| **Render / Railway** | Đẩy thư mục `server/` lên GitHub, tạo Web Service, lệnh `npm start`, đặt biến môi trường. Bản miễn phí có thể xóa `data.json` khi khởi động lại (node tự xuất hiện lại nhưng mất tên và lịch sử). |
| **VPS** | Cài Node, chạy `pm2 start server.js`, đặt sau Nginx + HTTPS. |

Khi lên internet: đổi `SERVER_URL` của gateway thành `https://tên-miền/api/ingest`.

**Bảo mật:**
- **Đổi ngay token Blynk và mật khẩu WiFi:** chúng đã nằm trong file `.ino` và đồ án PDF mà bạn chia sẻ. Các file mới **không** chứa chúng; hãy tạo token mới trong Blynk Console (Device → Developer Tools) rồi dán vào `BLYNK_AUTH_TOKEN`. Đừng đưa token/mật khẩu vào bản nộp.
- Web chưa có đăng nhập: ai có link đều xem và xóa node được. Nếu công khai, đặt mật khẩu ở tầng hosting/Nginx.
- `NETWORK_KEY` gửi dạng văn bản qua sóng nên chỉ chống gói lạ, không chống nghe lén.
- Gateway gọi server là thao tác chờ (tối đa ~2 giây). Nếu server tắt, gateway có thể bỏ lỡ một số gói LoRa đến cùng lúc.

---

## 10. Lỗi thường gặp

| Hiện tượng | Nguyên nhân / cách xử lý |
|---|---|
| Gateway không thấy `[RX]` | Lệch thông số LoRa (SF, BW, CR, sync word), sai chân, chưa gắn anten |
| `[RX]` có nhưng báo "sai khoa" | `NETWORK_KEY` node và gateway khác nhau |
| `-> server 401` | `INGEST_KEY` gateway khác server |
| `-> server -1` | Sai IP, tường lửa chặn port 3000, hoặc khác mạng WiFi |
| Ô AI: "Chưa cấu hình API key" | Chưa đặt `GEMINI_API_KEY` hoặc `AI_API_KEY` trước khi chạy server |
| Ô AI báo timeout | Khởi động lại `server.js` và xác nhận terminal báo `AI config: gemini gemini-3.1-flash-lite`. Nếu còn `openai`, xóa biến `AI_PROVIDER` bằng `Remove-Item Env:AI_PROVIDER -ErrorAction SilentlyContinue` rồi khởi động lại đúng `server.js`. Nếu vẫn timeout, kiểm tra outbound HTTPS của máy chạy server; lỗi API key/model thường trả HTTP ngay, không phải timeout. |
| Ô AI: "Lỗi AI (400): ..." | Kiểm tra nhà cung cấp, key, quyền/billing và tên model (`AI_MODEL`) |
| Bản đồ trống | Node chưa có tọa độ (lat/lon = 0) hoặc máy xem web không vào được Google |
| Status 1 mà `hit=2` | Đúng thiết kế: cần **3** cảm biến vượt ngưỡng mới là CHÁY. Muốn nhạy hơn, đổi `hitCount >= 3` thành `>= 2` trong `evaluateStatus()` |
| `Lua=1` khi không có lửa | Code đúng (module LM393 xuất **LOW** khi thấy lửa, `FLAME_ACTIVE_LEVEL LOW`). Thường do module quá nhạy hoặc có ánh sáng mạnh: xoay núm chỉnh độ nhạy đến khi đèn DO tắt |
| MQ2 luôn rất cao (>1800) trong không khí sạch | Cảm biến chưa nóng đủ (cần vài phút, code mới bỏ qua 30 giây đầu) hoặc đang gần khí/cồn; hiệu chỉnh lại `SMOKE_THRESHOLD` theo giá trị đo thực tế |

