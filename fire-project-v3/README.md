# Forest Fire Monitoring

Hệ thống giám sát nguy cơ cháy rừng gồm node cảm biến ESP32, gateway ESP8266 dùng LoRa và server Node.js cung cấp dashboard/API.

## Cấu trúc

```text
fire-project-v3/
├── gateway_esp8266/
│   └── gateway_esp8266.ino
├── node_esp32/
│   └── node_esp32.ino
├── server/
│   ├── index.html
│   ├── package.json
│   └── server.js
├── HUONG_DAN.md
├── README.md
└── .gitignore
```

- `node_esp32/`: firmware đọc cảm biến, lấy vị trí GPS và gửi trạng thái qua LoRa.
- `gateway_esp8266/`: nhận gói LoRa, chuyển tiếp dữ liệu tới server và tùy chọn gửi lên Blynk.
- `server/`: API, dashboard và tích hợp dịch vụ AI.
- `HUONG_DAN.md`: hướng dẫn phần cứng và cấu hình chi tiết.

## Chạy server trên máy tính

Cần Node.js 18 trở lên. Mở terminal tại thư mục `server`:

```powershell
cd server
$env:INGEST_KEY = "thay-bang-khoa-ngau-nhien"
$env:GEMINI_API_KEY = "gemini-api-key-cua-ban"
npm start
```

Sau đó mở `http://localhost:3000`. Nếu chỉ muốn chạy dashboard/API mà chưa dùng AI, có thể bỏ qua `GEMINI_API_KEY`.

## Deploy lên Render

1. Push nội dung thư mục này lên repository GitHub.
2. Trên Render, tạo **New > Web Service**, kết nối repository.
3. Đặt **Root Directory** là `server`.
4. Đặt **Build Command** là `npm install` và **Start Command** là `npm start`.
5. Thêm các biến môi trường:

   | Biến | Bắt buộc | Mục đích |
   | --- | --- | --- |
   | `INGEST_KEY` | Có | Khóa gateway gửi trong header `x-key`; phải thay khóa mặc định và dùng cùng giá trị trong firmware gateway. |
   | `GEMINI_API_KEY` | Nếu dùng AI | API key Gemini. |
   | `DASH_PASS` | Khuyến nghị | Mật khẩu bảo vệ dashboard và API; để trống thì không bật đăng nhập. |
   | `DASH_USER` | Không | Tên đăng nhập dashboard; mặc định là `admin`. |
   | `AI_PROVIDER` | Không | Nhà cung cấp AI; mặc định tự chọn Gemini nếu không cấu hình khác. |

6. Sau khi Render deploy thành công, sửa `SERVER_URL` trong firmware gateway thành `https://<ten-dich-vu>.onrender.com/api/ingest`, đặt `INGEST_KEY` trùng với biến trên Render, rồi nạp firmware gateway.

Render không tự lưu bền vững file `server/data.json`. Dữ liệu node, lịch sử và tên đã đổi có thể mất khi dịch vụ khởi động lại hoặc deploy lại nếu chưa cấu hình persistent disk hoặc cơ sở dữ liệu.

## Cấu hình firmware

Trước khi nạp firmware, điền Wi-Fi, URL server, `INGEST_KEY` và Blynk token (nếu bật Blynk) trong `gateway_esp8266/gateway_esp8266.ino`. `NETWORK_KEY` trong gateway và node phải giống nhau.

Không commit mật khẩu Wi-Fi, token Blynk, API key hay khóa ingest thật lên repository. Hãy thay các giá trị mẫu trong firmware bằng thông tin riêng ở máy cá nhân sau khi clone repository.

## API chính

- `POST /api/ingest`: nhận dữ liệu từ gateway; yêu cầu header `x-key`.
- `GET /api/nodes`: lấy danh sách và trạng thái các node.
- `POST /api/advice`: yêu cầu AI tạo/cập nhật tư vấn cho node.
- `POST /api/chat`: gửi câu hỏi tới trợ lý AI.

