/**
 * ============================================================================
 * TogepiOS × Rotom Dex — Free Google Cloud Bridge (Google Apps Script)
 * ============================================================================
 * 一份免費、免伺服器、免 OAuth 設定的雲端橋接腳本！
 * 專為 Waveshare ESP32-S3-Touch-AMOLED-1.75C 設計，一次打通：
 *   1. Google 行事曆（與 iPhone 同步）＋ 自動偵測節慶關鍵字換房間佈置
 *   2. Gmail 未讀重點信 ＋ Gemini 30 字摘要（大嘴鷗郵局）
 *   3. Google Tasks 冒險委託讀取與打勾（打勾賺波克比金幣）
 *   4. 語音助手：直接聽懂錄音 → 回答／控制裝置／排行程／加待辦／查天氣 → 用語音回覆
 *   5. Google Drive 自動雲端存檔備份／還原（永不遺失波克比親密度）
 *
 * 【零基礎安裝步驟（3 分鐘完成）】
 *   1. 打開 https://script.google.com → 點「新專案」→ 把這整份程式碼貼上取代原本內容。
 *   2. 到 https://aistudio.google.com/apikey 免費申請一組 Gemini API Key。
 *   3. 點左側齒輪「專案設定」→「指令碼屬性」→ 新增兩組屬性：
 *        - GEMINI_API_KEY = 你的 Gemini API Key
 *        - DEVICE_SECRET  = 自訂一組不好猜的密碼（配網時輸入同一組）
 *      選填：LAT、LON（天氣位置，預設台北）、VOICE（語音名稱，預設 Leda）、
 *            GEMINI_MODEL、TTS_MODEL（日後 Google 換模型時，改這裡就好，不用改程式）
 *   4. （可選，若要用待辦清單）點左側「服務 +」→ 加入「Tasks API」。
 *   5. 點右上角「部署」→「新增部署作業」→ 類型選「網頁應用程式」
 *      → 執行身分選「我」→ 誰可以存取選「所有人」→ 按「部署」並授權！
 *   6. 複製產生的「網頁應用程式網址 (https://script.google.com/macros/s/.../exec)」
 *      貼進波克比遊戲機的 Wi-Fi 配網頁面即可！
 *
 * 【從舊版更新】貼上新程式碼後，選一次上方的 authorizeAll 按「執行」完成授權，再到
 *   「部署」→「管理部署作業」→ 鉛筆 →「版本：新版本」→ 部署。網址不會改變。
 * ============================================================================
 */

const SAVE_FOLDER_NAME = '波克比電子寵物';
const SAVE_FILE_NAME = 'togepios_cloud_save.json';
const DEFAULT_MODEL = 'gemini-3.5-flash-lite';       // 聽懂語音、回答（反應快）
const DEFAULT_TTS_MODEL = 'gemini-3.8-flash-lite-tts'; // 語音合成
const DEFAULT_VOICE = 'Leda';

/** 更新後手動執行一次，讓 Google 詢問需要的權限 */
function authorizeAll() {
  CalendarApp.getDefaultCalendar().getName();
  GmailApp.getInboxUnreadCount();
  DriveApp.getRootFolder().getName();
  UrlFetchApp.fetch('https://api.open-meteo.com/v1/forecast?latitude=25&longitude=121&current=temperature_2m');
}

function prop_(name, fallback) {
  return PropertiesService.getScriptProperties().getProperty(name) || fallback;
}

function doGet(e) {
  return handleRequest_(e.parameter || {}, null);
}

function doPost(e) {
  let body = {};
  try {
    if (e.postData && e.postData.contents) {
      body = JSON.parse(e.postData.contents);
    }
  } catch (err) {
    return jsonOut_({ ok: false, error: 'invalid_json' });
  }
  return handleRequest_(Object.assign({}, e.parameter || {}, body), body);
}

function handleRequest_(params, body) {
  const props = PropertiesService.getScriptProperties();
  const expectedSecret = props.getProperty('DEVICE_SECRET') || '';
  if (expectedSecret && params.secret !== expectedSecret) {
    return jsonOut_({ ok: false, error: 'unauthorized' });
  }

  const action = String(params.action || 'ping');
  try {
    if (action === 'ping') {
      return jsonOut_({
        ok: true,
        service: 'TogepiOS Rotom Bridge',
        now: new Date().toISOString(),
        tz: Session.getScriptTimeZone()
      });
    }
    if (action === 'sync_all' || action === 'sync') return jsonOut_(syncAll_(props));
    if (action === 'calendar') return jsonOut_(getCalendarEvents_());
    if (action === 'add_event') return jsonOut_(addCalendarEvent_(params));
    if (action === 'gmail') return jsonOut_(getGmailDigest_(props));
    if (action === 'tasks') return jsonOut_(getTasks_());
    if (action === 'task_done') return jsonOut_(completeTask_(params.taskId, params.listId));
    if (action === 'voice') return jsonOut_(voiceAssistant_(props, params));
    if (action === 'tts') return textToSpeech_(props, params);
    if (action === 'gemini') return jsonOut_(askRotomGemini_(props, params));
    if (action === 'save') return jsonOut_(saveToDrive_(body && body.state ? body.state : params.state));
    if (action === 'load') return jsonOut_(loadFromDrive_());
    return jsonOut_({ ok: false, error: 'unknown_action', action });
  } catch (err) {
    return jsonOut_({ ok: false, error: String(err) });
  }
}

/* ==================== 1. GOOGLE CALENDAR + HOLIDAY ROOM SYNC ==================== */
function getCalendarEvents_() {
  const now = new Date();
  const end = new Date(now.getTime() + 48 * 3600 * 1000);
  const events = CalendarApp.getDefaultCalendar().getEvents(now, end).slice(0, 6);
  const items = events.map(ev => ({
    id: ev.getId(),
    time: Utilities.formatDate(ev.getStartTime(), Session.getScriptTimeZone(), 'MM/dd HH:mm'),
    ts: Math.floor(ev.getStartTime().getTime() / 1000),
    title: ev.getTitle().slice(0, 32)
  }));

  const joined = items.map(i => i.title).join(' ');
  let holiday = 'auto';
  if (/生日|慶生|birthday/i.test(joined)) holiday = 'birthday';
  else if (/過年|春節|除夕|初一/i.test(joined)) holiday = 'cny';
  else if (/萬聖|halloween/i.test(joined)) holiday = 'halloween';
  else if (/聖誕|耶誕|christmas|xmas/i.test(joined)) holiday = 'xmas';

  return { ok: true, holiday, events: items };
}

function addCalendarEvent_(params) {
  const title = String(params.title || '波克比冒險日程').slice(0, 48);
  const hoursFromNow = Number(params.hoursFromNow || 24);
  const start = new Date(Date.now() + hoursFromNow * 3600 * 1000);
  const end = new Date(start.getTime() + 3600 * 1000);
  CalendarApp.getDefaultCalendar().createEvent(title, start, end);
  return { ok: true, added: title, time: Utilities.formatDate(start, Session.getScriptTimeZone(), 'MM/dd HH:mm') };
}

/* ==================== 2. PELIPPER POST: GMAIL + GEMINI 30-CHAR SUMMARY ==================== */
function getGmailDigest_(props) {
  const threads = GmailApp.search('is:unread in:inbox', 0, 4);
  const mails = threads.map(th => {
    const msg = th.getMessages()[th.getMessages().length - 1];
    const fromRaw = msg.getFrom() || '未知寄件者';
    const from = fromRaw.replace(/<.*>/, '').replace(/"/g, '').trim().slice(0, 18);
    const subject = (msg.getSubject() || '(無主旨)').slice(0, 32);
    const snippet = (msg.getPlainBody() || '').replace(/\s+/g, ' ').trim().slice(0, 260);
    return { id: th.getId(), from, subject, snippet, unread: true };
  });

  const apiKey = props.getProperty('GEMINI_API_KEY');
  if (apiKey && mails.length > 0) {
    const prompt =
      '請把以下每封信件壓縮成不超過 26 個繁體中文字的一句話重點，回傳純 JSON 陣列 ["摘要1", "摘要2", ...]：\n' +
      mails.map((m, i) => `${i + 1}. 寄件者:${m.from} 主旨:${m.subject} 內容:${m.snippet}`).join('\n');
    const txt = callGeminiText_(apiKey, prompt, true);
    try {
      const arr = JSON.parse(txt);
      if (Array.isArray(arr)) {
        mails.forEach((m, i) => { m.summary = String(arr[i] || m.subject).slice(0, 34); delete m.snippet; });
        return { ok: true, mails };
      }
    } catch (e) {}
  }

  mails.forEach(m => { m.summary = (m.snippet || m.subject).slice(0, 30); delete m.snippet; });
  return { ok: true, mails };
}

/* ==================== 3. GOOGLE TASKS (ADVENTURE QUESTS) ==================== */
function getTasks_() {
  if (typeof Tasks === 'undefined') {
    return { ok: true, note: 'Tasks API not enabled yet', tasks: [] };
  }
  const lists = Tasks.Tasklists.list().items || [];
  if (!lists.length) return { ok: true, tasks: [] };
  const listId = lists[0].id;
  const raw = Tasks.Tasks.list(listId, { showCompleted: false, maxResults: 8 }).items || [];
  const tasks = raw.map(t => ({ id: t.id, listId, title: (t.title || '').slice(0, 32), done: t.status === 'completed' }));
  return { ok: true, tasks };
}

function completeTask_(taskId, listId) {
  if (typeof Tasks === 'undefined' || !taskId || !listId) return { ok: false, error: 'tasks_unavailable' };
  Tasks.Tasks.patch({ status: 'completed' }, listId, taskId);
  return { ok: true, completed: taskId, rewardCoins: 30 };
}

/* ==================== 4. ROTOM DEX x GEMINI AI + DEVICE MCP COMMANDS ==================== */
function askRotomGemini_(props, params) {
  const apiKey = props.getProperty('GEMINI_API_KEY');
  const query = String(params.q || '今天有什麼行程？').slice(0, 240);
  const persona = params.persona === 'togepi' ? 'togepi' : 'rotom';
  if (!apiKey) {
    return { ok: false, error: 'missing_gemini_api_key', reply: '尚未設定 GEMINI_API_KEY 洛托！' };
  }

  const cal = getCalendarEvents_();
  const calCtx = cal.events.map(e => `${e.time} ${e.title}`).join('；') || '今日尚無排程';

  const systemPrompt =
    persona === 'rotom'
      ? '你是「洛托姆圖鑑」AI 助手，使用台灣繁體中文，語氣可愛有活力，句尾常加「洛托！」，回答限制在 65 字以內適合圓形小螢幕閱讀。'
      : '你是「波克比翻譯機」，使用台灣繁體中文，語氣天真可愛，開頭可加「恰給普哩～」，回答限制在 60 字以內。';

  const mcpInstruction =
    `${systemPrompt}\n` +
    `使用者今天的行事曆：${calCtx}\n` +
    `請嚴格回傳 JSON 物件（不要加 markdown 圍欄），格式如下：\n` +
    `{"reply":"簡短中文回覆","mcp_tool":"none | feed_berry | toggle_flashlight | bath_mode | add_event | switch_friend","mcp_arg":"選填參數(如 oran/sitrus/marill/pikachu/事件標題)"}\n` +
    `使用者說：${query}`;

  const raw = callGeminiText_(apiKey, mcpInstruction, true);
  try {
    const parsed = JSON.parse(raw);
    if (parsed.mcp_tool === 'add_event' && parsed.mcp_arg) {
      addCalendarEvent_({ title: parsed.mcp_arg, hoursFromNow: 24 });
    }
    return {
      ok: true,
      reply: String(parsed.reply || '收到洛托！').slice(0, 90),
      mcp_tool: parsed.mcp_tool || 'none',
      mcp_arg: parsed.mcp_arg || ''
    };
  } catch (e) {
    return { ok: true, reply: raw.slice(0, 90), mcp_tool: 'none', mcp_arg: '' };
  }
}

function callGeminiText_(apiKey, prompt, jsonMode) {
  const url = `https://generativelanguage.googleapis.com/v1beta/models/${prop_('GEMINI_MODEL', DEFAULT_MODEL)}:generateContent`;
  const payload = {
    contents: [{ parts: [{ text: prompt }] }],
    generationConfig: jsonMode
      ? { responseMimeType: 'application/json', temperature: 0.5, maxOutputTokens: 1024 }
      : { temperature: 0.6, maxOutputTokens: 1024 }
  };
  const res = UrlFetchApp.fetch(url, {
    method: 'post',
    contentType: 'application/json',
    headers: { 'x-goog-api-key': apiKey },
    payload: JSON.stringify(payload),
    muteHttpExceptions: true
  });
  const data = JSON.parse(res.getContentText());
  return (data.candidates && data.candidates[0] && data.candidates[0].content && data.candidates[0].content.parts[0].text) || '';
}

/* ==================== 4b. VOICE ASSISTANT (audio in -> answer + device command) ==================== */
const VOICE_COMMANDS = [
  'none：只是聊天或回答問題',
  'feed：餵食，arg = oran 或 sitrus 或 puff',
  'bath：洗澡', 'heal：帶去寶可夢中心治療', 'play_ball：丟球玩', 'praise：稱讚牠',
  'sleep：讓牠去睡覺', 'wake：叫牠起床',
  'visit：拜訪朋友，arg = marill 或 pikachu 或 gym 或 eevee', 'room：回房間',
  'game：玩小遊戲，arg = berry(接樹果) 或 guess(左右猜) 或 bubble(泡泡) 或 memory(燈光記憶) 或 marble(星星彈珠)',
  'timer：倒數計時，arg = "秒數|名稱"，例如 "300|泡麵"', 'cancel_timer：取消計時',
  'flashlight：手電筒', 'clock：時鐘畫面', 'agenda：打開今日行程畫面',
  'volume：音量，arg = 0 到 100 或 up 或 down', 'brightness：亮度，arg = 10 到 100 或 up 或 down',
  'mute：靜音',
  'add_event：新增行事曆，arg = "yyyy-MM-ddTHH:mm|標題"',
  'add_task：新增待辦事項，arg = 事項內容'
];

function cached_(key, seconds, fn) {
  const cache = CacheService.getScriptCache();
  const hit = cache.get(key);
  if (hit !== null) return hit;
  let val = '';
  try { val = String(fn() || ''); } catch (e) { val = ''; }
  if (val) cache.put(key, val.slice(0, 8000), seconds);
  return val;
}

function weatherText_() {
  return cached_('weather', 1800, () => {
    const lat = prop_('LAT', '25.04'), lon = prop_('LON', '121.52');
    const d = JSON.parse(UrlFetchApp.fetch(
      `https://api.open-meteo.com/v1/forecast?latitude=${lat}&longitude=${lon}` +
      '&current=temperature_2m,weather_code&daily=temperature_2m_max,temperature_2m_min,precipitation_probability_max' +
      '&timezone=Asia%2FTaipei&forecast_days=3').getContentText());
    const days = ['今天', '明天', '後天'].map((n, i) =>
      `${n} ${Math.round(d.daily.temperature_2m_min[i])}-${Math.round(d.daily.temperature_2m_max[i])}度 降雨機率${d.daily.precipitation_probability_max[i]}%`);
    return `現在${Math.round(d.current.temperature_2m)}度(WMO天氣碼${d.current.weather_code})；${days.join('；')}`;
  });
}

function voiceAssistant_(props, params) {
  const apiKey = props.getProperty('GEMINI_API_KEY');
  if (!apiKey) return { ok: false, error: 'missing_gemini_api_key', reply: '還沒有設定 GEMINI_API_KEY，請到指令碼屬性填入。' };
  if (!params.audio) return { ok: false, error: 'no_audio' };

  const tz = Session.getScriptTimeZone();
  const calendar = cached_('cal_ctx', 300, () => getCalendarEvents_().events.map(e => `${e.time} ${e.title}`).join('；') || '沒有行程');
  const cache = CacheService.getScriptCache();
  const history = JSON.parse(cache.get('voice_history') || '[]');

  const system =
    '你是住在一台圓形小螢幕裝置裡的語音助手，陪伴使用者和牠的電子寵物。使用台灣繁體中文與台灣用語，語氣親切有活力。\n' +
    '回答會被唸出來，所以用口語、不要條列、不要表情符號、不要 markdown，最多 70 個字，先講重點。\n' +
    '不知道或無法確認的即時資訊要直說，不要編造。聽不清楚就請對方再說一次。\n' +
    `現在時間：${Utilities.formatDate(new Date(), tz, 'yyyy-MM-dd HH:mm EEE')}（${tz}）\n` +
    `48 小時內行程：${calendar}\n天氣：${weatherText_() || '目前查不到'}\n寵物狀態：${String(params.context || '').slice(0, 240)}\n` +
    (history.length ? `最近的對話：\n${history.map(h => `使用者：${h.u}\n你：${h.a}`).join('\n')}\n` : '') +
    `可以執行的裝置指令：\n${VOICE_COMMANDS.join('\n')}\n` +
    '使用者明確要求時才下指令，一次一個；reply 要自然地說明你做了什麼。只有你反問對方時 follow 才是 true。\n' +
    '只輸出 JSON：{"heard":"使用者說的話逐字稿","reply":"你的回答","cmd":"指令名稱","arg":"參數或空字串","follow":false}';

  const res = UrlFetchApp.fetch(
    `https://generativelanguage.googleapis.com/v1beta/models/${prop_('GEMINI_MODEL', DEFAULT_MODEL)}:generateContent`, {
      method: 'post',
      contentType: 'application/json',
      headers: { 'x-goog-api-key': apiKey },
      muteHttpExceptions: true,
      payload: JSON.stringify({
        systemInstruction: { parts: [{ text: system }] },
        contents: [{ role: 'user', parts: [{ inlineData: { mimeType: 'audio/wav', data: params.audio } }] }],
        generationConfig: { responseMimeType: 'application/json', temperature: 0.6, maxOutputTokens: 1024 }
      })
    });
  const code = res.getResponseCode();
  if (code === 429) return { ok: false, error: 'quota', reply: '今天的 AI 額度用完了，晚點再聊吧。' };
  if (code !== 200) {
    console.error(res.getContentText().slice(0, 500));
    return { ok: false, error: `gemini_${code}`, reply: `AI 服務回應錯誤 ${code}，請檢查金鑰或模型設定。` };
  }
  const data = JSON.parse(res.getContentText());
  const parts = (((data.candidates || [])[0] || {}).content || {}).parts || [];
  const raw = parts.filter(p => p.text && !p.thought).map(p => p.text).join('');
  const out = parseJsonLoose_(raw);
  if (!out || !out.reply) return { ok: false, error: 'bad_reply', reply: '我沒有聽懂，可以再說一次嗎？' };

  let cmd = String(out.cmd || 'none'), arg = String(out.arg || ''), reply = String(out.reply).slice(0, 120);
  try {
    if (cmd === 'add_event') {
      const m = arg.match(/^(\d{4}-\d{2}-\d{2})T(\d{2}:\d{2})[^|]*\|(.+)$/);
      if (!m) throw new Error('bad event');
      const start = Utilities.parseDate(`${m[1]} ${m[2]}`, tz, 'yyyy-MM-dd HH:mm');
      CalendarApp.getDefaultCalendar().createEvent(m[3].slice(0, 60), start, new Date(start.getTime() + 3600000));
      cache.remove('cal_ctx');
      cmd = 'none'; arg = '';
    } else if (cmd === 'add_task') {
      if (typeof Tasks === 'undefined') {
        reply = '待辦功能還沒開啟，請在腳本的「服務」加入 Tasks API。';
      } else {
        Tasks.Tasks.insert({ title: arg.slice(0, 100) }, '@default');
      }
      cmd = 'none'; arg = '';
    }
  } catch (e) {
    console.error(String(e));
    reply = '這件事沒有記成功，可以再說一次時間和內容嗎？';
    cmd = 'none'; arg = '';
  }

  history.push({ u: String(out.heard || '').slice(0, 80), a: reply });
  cache.put('voice_history', JSON.stringify(history.slice(-6)), 1200);
  return { ok: true, heard: String(out.heard || '').slice(0, 60), reply, cmd, arg: arg.slice(0, 40), follow: out.follow === true };
}

function parseJsonLoose_(txt) {
  const a = txt.indexOf('{'), b = txt.lastIndexOf('}');
  if (a < 0 || b <= a) return null;
  try { return JSON.parse(txt.slice(a, b + 1)); } catch (e) { return null; }
}

/** 回傳純 base64 文字（16kHz μ-law），裝置邊收邊存、直接播放 */
function textToSpeech_(props, params) {
  const apiKey = props.getProperty('GEMINI_API_KEY');
  const text = String(params.text || '').slice(0, 160);
  if (!apiKey || !text) return jsonOut_({ ok: false, error: 'tts_unavailable' });
  const res = UrlFetchApp.fetch('https://generativelanguage.googleapis.com/v1beta/interactions', {
    method: 'post',
    contentType: 'application/json',
    headers: { 'x-goog-api-key': apiKey },
    muteHttpExceptions: true,
    payload: JSON.stringify({
      model: prop_('TTS_MODEL', DEFAULT_TTS_MODEL),
      input: [{ type: 'user_input', content: [{ type: 'text', text,
        annotations: [{ type: 'speech_metadata', style: 'cheerful, friendly, natural Taiwanese Mandarin' }] }] }],
      response_format: { type: 'audio', mime_type: 'audio/mulaw', sample_rate: 16000 },
      generation_config: { speech_config: [{ voice: prop_('VOICE', DEFAULT_VOICE) }] }
    })
  });
  if (res.getResponseCode() !== 200) {
    console.error(res.getContentText().slice(0, 500));
    return jsonOut_({ ok: false, error: `tts_${res.getResponseCode()}` });
  }
  let audio = '';
  (JSON.parse(res.getContentText()).steps || []).forEach(s => {
    if (s.type === 'model_output') (s.content || []).forEach(c => { if (c.type === 'audio' && c.data) audio = c.data; });
  });
  if (!audio) return jsonOut_({ ok: false, error: 'tts_empty' });
  return ContentService.createTextOutput(audio).setMimeType(ContentService.MimeType.TEXT);
}

/* ==================== 5. GOOGLE DRIVE SAVE BACKUP & SYNC ALL ==================== */
function getOrCreateFolder_() {
  const it = DriveApp.getFoldersByName(SAVE_FOLDER_NAME);
  return it.hasNext() ? it.next() : DriveApp.createFolder(SAVE_FOLDER_NAME);
}

function saveToDrive_(stateObj) {
  if (!stateObj) return { ok: false, error: 'empty_state' };
  const folder = getOrCreateFolder_();
  const content = typeof stateObj === 'string' ? stateObj : JSON.stringify(stateObj, null, 2);
  const files = folder.getFilesByName(SAVE_FILE_NAME);
  if (files.hasNext()) {
    files.next().setContent(content);
  } else {
    folder.createFile(SAVE_FILE_NAME, content, MimeType.PLAIN_TEXT);
  }
  return { ok: true, savedAt: new Date().toISOString() };
}

function loadFromDrive_() {
  const folder = getOrCreateFolder_();
  const files = folder.getFilesByName(SAVE_FILE_NAME);
  if (!files.hasNext()) return { ok: true, found: false, state: null };
  const txt = files.next().getBlob().getDataAsString();
  return { ok: true, found: true, state: JSON.parse(txt) };
}

function syncAll_(props) {
  const cal = getCalendarEvents_();
  const gmail = getGmailDigest_(props);
  const tasks = getTasks_();
  return {
    ok: true,
    now: Utilities.formatDate(new Date(), Session.getScriptTimeZone(), 'yyyy-MM-dd HH:mm'),
    holiday: cal.holiday,
    events: cal.events,
    mails: gmail.mails,
    tasks: tasks.tasks
  };
}

function jsonOut_(obj) {
  return ContentService.createTextOutput(JSON.stringify(obj)).setMimeType(ContentService.MimeType.JSON);
}
