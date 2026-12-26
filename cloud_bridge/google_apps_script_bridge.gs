/**
 * ============================================================================
 * TogepiOS × Rotom Dex — Free Google Cloud Bridge (Google Apps Script)
 * ============================================================================
 * 一份免費、免伺服器、免 OAuth 設定的雲端橋接腳本！
 * 專為 Waveshare ESP32-S3-Touch-AMOLED-1.75C 設計，一次打通：
 *   1. Google 行事曆（與 iPhone 同步）＋ 自動偵測節慶關鍵字換房間佈置
 *   2. Gmail 未讀重點信 ＋ Gemini 30 字摘要（大嘴鷗郵局）
 *   3. Google Tasks 冒險委託讀取與打勾（打勾賺波克比金幣）
 *   4. 洛托姆圖鑑 × Gemini 2.5 Flash 對話 ＋ MCP 裝置控制指令
 *   5. Google Drive 自動雲端存檔備份／還原（永不遺失波克比親密度）
 *
 * 【零基礎安裝步驟（3 分鐘完成）】
 *   1. 打開 https://script.google.com → 點「新專案」→ 把這整份程式碼貼上取代原本內容。
 *   2. 到 https://aistudio.google.com/apikey 免費申請一組 Gemini API Key。
 *   3. 點左側齒輪「專案設定」→「指令碼屬性」→ 新增兩組屬性：
 *        - GEMINI_API_KEY = 你的 Gemini API Key
 *        - DEVICE_SECRET  = 自訂一組簡單密碼（例如 togepi175，配網時輸入同一組）
 *   4. （可選，若要用待辦清單）點左側「服務 +」→ 加入「Tasks API」。
 *   5. 點右上角「部署」→「新增部署作業」→ 類型選「網頁應用程式」
 *      → 執行身分選「我」→ 誰可以存取選「所有人」→ 按「部署」並授權！
 *   6. 複製產生的「網頁應用程式網址 (https://script.google.com/macros/s/.../exec)」
 *      貼進波克比遊戲機的 Wi-Fi 配網頁面即可！
 * ============================================================================
 */

const SAVE_FOLDER_NAME = '波克比電子寵物';
const SAVE_FILE_NAME = 'togepios_cloud_save.json';
const GEMINI_MODEL = 'gemini-2.5-flash';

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
  const url = `https://generativelanguage.googleapis.com/v1beta/models/${GEMINI_MODEL}:generateContent?key=${encodeURIComponent(apiKey)}`;
  const payload = {
    contents: [{ parts: [{ text: prompt }] }],
    generationConfig: jsonMode
      ? { responseMimeType: 'application/json', temperature: 0.5, maxOutputTokens: 280 }
      : { temperature: 0.6, maxOutputTokens: 280 }
  };
  const res = UrlFetchApp.fetch(url, {
    method: 'post',
    contentType: 'application/json',
    payload: JSON.stringify(payload),
    muteHttpExceptions: true
  });
  const data = JSON.parse(res.getContentText());
  return (data.candidates && data.candidates[0] && data.candidates[0].content && data.candidates[0].content.parts[0].text) || '';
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
