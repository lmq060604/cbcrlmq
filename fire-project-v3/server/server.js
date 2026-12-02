// Server giám sát cháy rừng: nhận dữ liệu từ gateway, tự thêm node, gọi AI đề xuất xử lý.
// Chạy: node server.js   (cần Node 18+, không cần cài thư viện)
const http = require('http'), fs = require('fs'), path = require('path'), dns = require('dns');
dns.setDefaultResultOrder('ipv4first');

const PORT = process.env.PORT || 3000;
const INGEST_KEY = process.env.INGEST_KEY || 'doi-khoa-nay';      // gateway gửi kèm header x-key
const AI_PROVIDER = process.env.AI_PROVIDER || (
  (process.env.ANTHROPIC_API_KEY && !process.env.GEMINI_API_KEY) ||
  (process.env.AI_API_KEY || '').startsWith('sk-ant-') ? 'anthropic' : 'gemini'
);
const AI_KEY = (AI_PROVIDER === 'anthropic'
  ? process.env.ANTHROPIC_API_KEY || process.env.AI_API_KEY || ''
  : AI_PROVIDER === 'gemini'
    ? process.env.GEMINI_API_KEY || process.env.AI_API_KEY || ''
    : process.env.AI_API_KEY || process.env.GEMINI_API_KEY || '')
  .replace(/[\u0000-\u0020\u007f-\u009f]/g, '');
const GEMINI_API_BASE_URL = process.env.GEMINI_API_BASE_URL || 'https://generativelanguage.googleapis.com/v1beta';
const AI_BASE_URL = process.env.AI_BASE_URL || 'https://generativelanguage.googleapis.com/v1beta/openai';   // Gemini; chỉ dùng khi KHÔNG phải mã Claude
const AI_MODEL = process.env.AI_MODEL || (AI_PROVIDER === 'anthropic' ? 'claude-sonnet-5-5' : 'gemini-3.1-flash-lite');
const AI_TIMEOUT_MS = Number(process.env.AI_TIMEOUT_MS) || 40000;   // chờ tối đa mỗi lần gọi AI
const AI_RETRY_MS = Number(process.env.AI_RETRY_MS) || 3000;        // nghỉ giữa các lần thử lại
const ONLINE_MS = 90 * 1000;
const DASH_USER = process.env.DASH_USER || 'admin';
const DASH_PASS = process.env.DASH_PASS || '';       // để trống = không đặt mật khẩu cho trang web
const DB_FILE = path.join(__dirname, 'data.json');

console.log('AI config:', AI_PROVIDER, AI_MODEL, '- API key', AI_KEY ? 'set' : 'missing');

let db = { nodes: {} };
try { db = JSON.parse(fs.readFileSync(DB_FILE, 'utf8')); } catch {}
const save = () => fs.writeFileSync(DB_FILE, JSON.stringify(db));
const STATUS = ['BÌNH THƯỜNG', 'BẤT THƯỜNG', 'CHÁY'];

async function requestAI(systemPrompt, messages, maxOutputTokens) {
  if (!AI_KEY) return { error: 'Chưa cấu hình API key. Hãy đặt GEMINI_API_KEY hoặc AI_API_KEY rồi khởi động lại server.' };
  const attempts = 3;                              // gặp quá tải/timeout thì tự thử lại tối đa 3 lần
  let lastErr = '';
  for (let i = 1; i <= attempts; i++) {
    const requestStartedAt = Date.now();
    try {
      let r, j, text;
      if (AI_PROVIDER === 'anthropic') {
        r = await fetch('https://api.anthropic.com/v1/messages', {
          method: 'POST',
          headers: { 'content-type': 'application/json', 'x-api-key': AI_KEY, 'anthropic-version': '2023-06-01' },
          body: JSON.stringify({ model: AI_MODEL, max_tokens: maxOutputTokens, system: systemPrompt, messages }),
          signal: AbortSignal.timeout(AI_TIMEOUT_MS)
        });
        j = await readJson(r);
        text = j.content?.filter(part => part.type === 'text').map(part => part.text).join('').trim();
      } else if (AI_PROVIDER === 'gemini') {
        r = await fetch(`${GEMINI_API_BASE_URL.replace(/\/$/, '')}/models/${encodeURIComponent(AI_MODEL)}:generateContent`, {
          method: 'POST',
          headers: { 'content-type': 'application/json', 'x-goog-api-key': AI_KEY },
          body: JSON.stringify({
            systemInstruction: { parts: [{ text: systemPrompt }] },
            contents: messages.map(message => ({
              role: message.role === 'assistant' ? 'model' : 'user',
              parts: [{ text: message.content }]
            })),
            generationConfig: { maxOutputTokens, thinkingConfig: { thinkingLevel: 'low' } }
          }),
          signal: AbortSignal.timeout(AI_TIMEOUT_MS)
        });
        console.log(`[AI] Gemini HTTP ${r.status} after ${Date.now() - requestStartedAt}ms`);
        j = await readJson(r);
        text = j.candidates?.[0]?.content?.parts?.map(part => part.text || '').join('').trim();
      } else {
        r = await fetch(AI_BASE_URL.replace(/\/$/, '') + '/chat/completions', {
          method: 'POST',
          headers: { 'content-type': 'application/json', 'authorization': 'Bearer ' + AI_KEY },
          body: JSON.stringify({
            model: AI_MODEL,
            max_tokens: maxOutputTokens,
            messages: [{ role: 'system', content: systemPrompt }, ...messages]
          }),
          signal: AbortSignal.timeout(AI_TIMEOUT_MS)
        });
        j = await readJson(r);
        text = j.choices?.[0]?.message?.content;
      }
      if (text) return { text };
      const detail = j.error?.message || JSON.stringify(j);
      lastErr = r.status === 401
        ? AI_PROVIDER === 'gemini'
          ? 'Google từ chối API key (401). Kiểm tra key trong Google AI Studio và khởi động lại server.'
          : 'Nhà cung cấp AI từ chối API key (401). Kiểm tra cấu hình key.'
        : 'Lỗi AI (' + r.status + '): ' + String(detail).slice(0, 300);
      if (![429, 500, 502, 503, 504].includes(r.status)) return { error: lastErr };
    } catch (e) {
      const timedOut = e.name === 'TimeoutError' || e.name === 'AbortError';
      const errorDetails = [e.message, e.cause?.message].filter(Boolean).join(': ').split(AI_KEY).join('[redacted]');
      console.error(`[AI] ${AI_PROVIDER}/${AI_MODEL} ${e.name}${e.cause?.code ? ' (' + e.cause.code + ')' : ''} after ${Date.now() - requestStartedAt}ms: ${errorDetails}`);
      const invalidApiKeyHeader = AI_PROVIDER === 'gemini' &&
        /invalid (?:x-goog-api-key )?header|invalid header value/i.test(errorDetails);
      lastErr = invalidApiKeyHeader
        ? 'Lỗi AI: API key nhập vào Terminal có ký tự không hợp lệ. Nhập lại toàn bộ key Gemini; không gõ dấu * và không thêm dấu nháy.'
        : timedOut
        ? `AI bị timeout sau ${AI_TIMEOUT_MS / 1000}s (${AI_PROVIDER}/${AI_MODEL}). ${errorDetails}`
        : 'Không gọi được AI (' + AI_PROVIDER + '/' + AI_MODEL + '): ' + errorDetails;
      if (timedOut || invalidApiKeyHeader || e.cause?.code === 'UND_ERR_INVALID_ARG') return { error: lastErr };
    }
    if (i < attempts) await new Promise(res => setTimeout(res, AI_RETRY_MS * i));
  }
  return { error: lastErr + ' (đã thử ' + attempts + ' lần, hãy hỏi lại sau ít phút)' };
}

async function askAI(node) {
  const d = node.last;
  const prompt =
`Một node cảm biến báo tình trạng: ${STATUS[d.status]}.
Số liệu: nhiệt độ ${d.t}°C, độ ẩm ${d.h}%, khí MQ2 (ADC) ${d.gas}, cảm biến lửa ${d.flame ? 'PHÁT HIỆN' : 'không'}, ` +
`số cảm biến vượt ngưỡng ${d.hit}, GPS ${d.lat ? d.lat + ',' + d.lon : 'chưa có tín hiệu'}.
Hãy trả lời bằng tiếng Việt, ngắn gọn (tối đa 6 gạch đầu dòng): (1) khả năng nguyên nhân, (2) việc cần làm ngay, (3) cách xác minh báo giả.`;
  const result = await requestAI('Bạn là trợ lý hệ thống cảnh báo cháy rừng.', [{ role: 'user', content: prompt }], 256);
  return result.text || result.error;
}

async function chatAI(node, messages) {
  const d = node.last;
  const ageMinutes = Math.max(0, Math.round((Date.now() - node.lastSeen) / 60000));
  const context =
`Bạn là trợ lý hệ thống cảnh báo cháy rừng. Trả lời người dùng bằng tiếng Việt, rõ ràng và thực tế.
Dữ liệu node ${node.name} (${node.mac}): trạng thái ${STATUS[d.status]}, nhiệt độ ${d.t}°C, độ ẩm ${d.h}%, khí MQ2 ${d.gas}, cảm biến lửa ${d.flame ? 'phát hiện' : 'không phát hiện'}, ${d.hit} cảm biến vượt ngưỡng, GPS ${d.lat && d.lon ? `${d.lat},${d.lon}` : 'chưa có'}.
Dữ liệu được cập nhật lần cuối khoảng ${ageMinutes} phút trước. Nếu dữ liệu cũ hoặc không đủ để kết luận, hãy nói rõ điều đó. Với nguy cơ cháy, ưu tiên khuyến nghị an toàn và không khẳng định chắc chắn chỉ từ cảm biến.`;
  return requestAI(context, messages, 512);
}

async function readJson(response) {
  const text = await response.text();
  try { return JSON.parse(text); }
  catch { return { error: { message: text || response.statusText } }; }
}

async function maybeAdvise(node, force) {
  const s = node.last.status;
  if (s === 0 && !force) return;
  const a = node.advice;
  const fresh = a && a.status === s && Date.now() - a.at < 120000;
  if (fresh && !force) return;
  if (node.busy) return;
  node.busy = true;
  const text = await askAI(node);
  node.advice = { status: s, text, at: Date.now() };
  node.busy = false;
  save();
}

function body(req) {
  return new Promise(res => { let b = ''; req.on('data', c => { b += c; if (b.length > 20000) req.destroy(); }); req.on('end', () => { try { res(JSON.parse(b)); } catch { res({}); } }); });
}
const json = (res, code, obj) => { res.writeHead(code, { 'content-type': 'application/json' }); res.end(JSON.stringify(obj)); };
const num = v => (Number.isFinite(+v) ? +v : 0);

http.createServer(async (req, res) => {
  const url = new URL(req.url, 'http://x');

  // Nếu đặt DASH_PASS: trang web và API (trừ /api/ingest của gateway) cần đăng nhập
  if (DASH_PASS && url.pathname !== '/api/ingest') {
    const got = Buffer.from((req.headers.authorization || '').replace(/^Basic /, ''), 'base64').toString();
    if (got !== DASH_USER + ':' + DASH_PASS) {
      res.writeHead(401, { 'www-authenticate': 'Basic realm="Giam sat chay rung"' });
      return res.end('Can dang nhap');
    }
  }

  if (req.method === 'POST' && url.pathname === '/api/ingest') {
    if (req.headers['x-key'] !== INGEST_KEY) return json(res, 401, { error: 'sai khoa' });
    const b = await body(req);
    const mac = String(b.mac || '').slice(0, 20);
    if (!mac) return json(res, 400, { error: 'thieu mac' });
    const now = Date.now();
    let n = db.nodes[mac];
    if (!n) {                                   // node mới: tự thêm
      n = db.nodes[mac] = { mac, name: 'Node ' + (Object.keys(db.nodes).length + 1), firstSeen: now, history: [], events: [] };
    }
    const prev = n.last ? n.last.status : 0;
    n.last = { t: num(b.t), h: num(b.h), gas: num(b.gas), flame: num(b.flame), lat: num(b.lat), lon: num(b.lon),
               status: Math.min(2, Math.max(0, num(b.status))), hit: num(b.hit), fix: num(b.fix), rssi: num(b.rssi) };
    n.lastSeen = now;
    n.history.push({ at: now, t: n.last.t, h: n.last.h, gas: n.last.gas, status: n.last.status });
    if (n.history.length > 60) n.history.shift();
    if (n.last.status !== prev) {
      n.events.unshift({ at: now, status: n.last.status });
      n.events = n.events.slice(0, 30);
    }
    save();
    maybeAdvise(n, false);
    return json(res, 200, { ok: true });
  }

  if (req.method === 'GET' && url.pathname === '/api/nodes') {
    const now = Date.now();
    const list = Object.values(db.nodes).map(n => ({ ...n, busy: undefined, online: now - n.lastSeen < ONLINE_MS }));
    return json(res, 200, list);
  }

  if (req.method === 'POST' && url.pathname === '/api/chat') {
    const b = await body(req);
    const n = db.nodes[String(b.mac || '')];
    if (!n) return json(res, 404, { error: 'Không tìm thấy node.' });
    if (!Array.isArray(b.messages) || b.messages.length < 1 || b.messages.length > 12) {
      return json(res, 400, { error: 'Cuộc trò chuyện không hợp lệ.' });
    }
    const messages = [];
    for (const message of b.messages) {
      if (!message || !['user', 'assistant'].includes(message.role) ||
          typeof message.content !== 'string' || !message.content.trim() || message.content.length > 1500) {
        return json(res, 400, { error: 'Tin nhắn không hợp lệ hoặc dài hơn 1500 ký tự.' });
      }
      messages.push({ role: message.role, content: message.content.trim() });
    }
    if (messages[messages.length - 1].role !== 'user') {
      return json(res, 400, { error: 'Tin nhắn cuối phải là câu hỏi của bạn.' });
    }
    const result = await chatAI(n, messages);
    if (result.error) return json(res, 502, { error: result.error });
    return json(res, 200, { reply: result.text });
  }

  if (req.method === 'POST' && url.pathname === '/api/advice') {
    const n = db.nodes[url.searchParams.get('mac')];
    if (!n) return json(res, 404, { error: 'khong co node' });
    await maybeAdvise(n, true);
    return json(res, 200, n.advice || {});
  }

  if (req.method === 'POST' && url.pathname === '/api/rename') {
    const b = await body(req);
    const n = db.nodes[b.mac];
    if (!n) return json(res, 404, { error: 'khong co node' });
    n.name = String(b.name || '').slice(0, 40) || n.name;
    save();
    return json(res, 200, { ok: true });
  }

  if (req.method === 'POST' && url.pathname === '/api/delete') {
    const b = await body(req);
    delete db.nodes[b.mac]; save();
    return json(res, 200, { ok: true });
  }

  if (req.method === 'GET' && (url.pathname === '/' || url.pathname === '/index.html')) {
    res.writeHead(200, { 'content-type': 'text/html; charset=utf-8' });
    return res.end(fs.readFileSync(path.join(__dirname, 'index.html')));
  }
  res.writeHead(404); res.end('Not found');
}).listen(PORT, () => console.log('Server chạy tại http://localhost:' + PORT));