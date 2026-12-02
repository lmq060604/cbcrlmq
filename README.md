# Forest Fire Monitoring

Hệ thống giám sát cháy rừng gồm node cảm biến ESP32, gateway ESP8266 dùng LoRa và ứng dụng web Node.js.

## Các thành phần

- `fire-project-v3/node_esp32/`: firmware ESP32 đọc cảm biến và gửi dữ liệu qua LoRa.
- `fire-project-v3/gateway_esp8266/`: firmware ESP8266 nhận dữ liệu, chuyển tiếp tới server và hỗ trợ Blynk tùy chọn.
- `fire-project-v3/server/`: dashboard, API và tích hợp AI; đây là phiên bản có cấu hình bảo vệ dashboard.
- `fire-project-v3/README.md`: hướng dẫn chạy và deploy cho phiên bản có cấu trúc.
- Các file `server.js`, `index.html`, `package.json` ở thư mục gốc là bản chạy độc lập cũ.

## Deploy phiên bản có cấu trúc lên Render

1. Tạo **Web Service** từ repository này trên Render.
2. Đặt **Root Directory** thành `fire-project-v3/server`.
3. Đặt **Build Command** là `npm install`, **Start Command** là `npm start`.
4. Cấu hình biến môi trường:
   - `INGEST_KEY`: khóa riêng, phải khớp với khóa trong firmware gateway.
   - `DASH_PASS`: mật khẩu dashboard (nên đặt).
   - `GEMINI_API_KEY`: nếu muốn bật tính năng AI.
   - `DASH_USER`: tùy chọn, mặc định `admin`.
5. Sau khi deploy, sửa `SERVER_URL` trong `fire-project-v3/gateway_esp8266/gateway_esp8266.ino` thành `https://<ten-dich-vu>.onrender.com/api/ingest`, điền Wi-Fi và `INGEST_KEY`, rồi nạp lại gateway.

`data.json` được tạo cạnh server khi chạy và không được đưa lên Git. Render cần persistent disk hoặc cơ sở dữ liệu riêng nếu cần giữ dữ liệu qua các lần khởi động/deploy.

## Chạy bản ở thư mục gốc trên Windows

Cần Node.js 18 trở lên. Đặt `INGEST_KEY` và `GEMINI_API_KEY` trong môi trường PowerShell, sau đó chạy:

```powershell
$env:INGEST_KEY = "khoa-rieng-cua-ban"
$env:GEMINI_API_KEY = "gemini-api-key-cua-ban"
.\start.bat
```

Không commit khóa API, mật khẩu Wi-Fi, Blynk token, khóa ingest hoặc dữ liệu `data.json`. Hãy thay các giá trị mẫu trong firmware tại máy cá nhân trước khi nạp thiết bị.
