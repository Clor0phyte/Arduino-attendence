#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>
#include <ArduinoOTA.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>
#include <SPI.h>
#include <MFRC522.h>
#include <esp_system.h>

#define SS_PIN 10
#define RST_PIN 9
#define LED_GREEN 6
#define LED_RED 7
#define BUZZER_PIN 4

#ifndef RFID_DEVICE_KEY
#define RFID_DEVICE_KEY ""
#endif
static const char* DEVICE_API_TOKEN = RFID_DEVICE_KEY;
uint32_t scanRevision = 0;
uint32_t studentsRevision = 0;

MFRC522 rfid(SS_PIN, RST_PIN);
WebServer server(80);
Preferences prefs;

String wifiSsid = "";
String wifiPass = "";
String apPass = "12345678";
String apiBaseUrl = "https://intita.com";

String lastCardUid = "—";
String lastStatusText = "Очікування картки";

// Режим пристрою: "work" (робочий з API) або "admin" (адмін-режим без check-in у API)
String deviceMode = "work";
// Одноразові підрежими поверх поточного стану: "" (звичайне сканування), "bind", "rewrite"
String pendingAction = "";
int bindStudentId = 0;
String bindExpectedUid = "";
String bindStudentName = "";

unsigned long lastHeartbeatTime = 0;
bool heartbeatState = false;
const unsigned long HEARTBEAT_INTERVAL = 3000;
const unsigned long HEARTBEAT_DURATION = 80;

const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="uk">
<head>
  <meta charset="UTF-8">
  <meta name="viewport" content="width=device-width, initial-scale=1.0">
  <title>INTITA RFID Термінал</title>
  <style>
    * { box-sizing: border-box; font-family: system-ui, -apple-system, sans-serif; }
    body { margin: 0; padding: 16px; background: #0f172a; color: #f8fafc; }
    .layout {
      display: grid;
      grid-template-columns: 380px 1fr;
      gap: 16px;
      align-items: start;
      max-width: 1440px;
      margin: 0 auto;
    }
    @media (max-width: 900px) {
      .layout { grid-template-columns: 1fr; }
    }
    .left-col { display: flex; flex-direction: column; gap: 14px; }
    .right-col { display: flex; flex-direction: column; gap: 14px; min-width: 0; }
    .card { background: #1e293b; border: 1px solid #334155; border-radius: 14px; padding: 16px; }
    h1 { font-size: 18px; margin: 0 0 10px; color: #38bdf8; }
    h2 { font-size: 15px; margin: 0 0 10px; color: #e2e8f0; }
    .mode-switch { display: grid; grid-template-columns: 1fr 1fr; gap: 8px; margin-bottom: 10px; }
    .mode-btn { width: 100%; padding: 9px; border-radius: 8px; border: 1px solid #475569; background: #0f172a; color: #94a3b8; font-size: 13px; font-weight: 600; cursor: pointer; margin: 0; }
    .mode-btn.active-work { background: #0284c7; border-color: #38bdf8; color: #fff; }
    .mode-btn.active-admin { background: #7c3aed; border-color: #a78bfa; color: #fff; }
    .uid-box { background: #0f172a; border: 1px dashed #475569; border-radius: 10px; padding: 12px; text-align: center; font-size: 18px; font-weight: 700; letter-spacing: 0.6px; color: #4ade80; margin-bottom: 8px; word-break: break-word; }
    .status-line { font-size: 13px; color: #cbd5e1; margin-bottom: 10px; line-height: 1.4; }
    .meta { font-size: 13px; color: #94a3b8; display: flex; justify-content: space-between; margin-bottom: 6px; gap: 8px; }
    .hint { font-size: 11px; color: #94a3b8; margin: -6px 0 10px; }
    label { display: block; font-size: 13px; color: #cbd5e1; margin-bottom: 4px; }
    input { width: 100%; padding: 9px 11px; border-radius: 8px; border: 1px solid #475569; background: #0f172a; color: #f8fafc; margin-bottom: 10px; font-size: 14px; }
    input:focus { outline: none; border-color: #38bdf8; }
    button { width: 100%; padding: 10px; border: none; border-radius: 8px; background: #0284c7; color: #fff; font-size: 14px; font-weight: 600; cursor: pointer; margin-bottom: 6px; }
    button:hover { filter: brightness(1.08); }
    button.sec { background: #334155; }
    button.rewrite-btn { background: #7c3aed; }
    button.sm-btn { width: auto; padding: 5px 10px; font-size: 12px; margin: 0; background: #334155; }
    button.sm-btn.bind { background: #b45309; }
    .ok { color: #4ade80; }
    .warn { color: #fbbf24; }
    .admin-box { border-top: 1px solid #334155; padding-top: 10px; margin-top: 8px; }
    .hidden { display: none; }

    .toolbar { display: flex; gap: 10px; align-items: center; margin-bottom: 12px; flex-wrap: wrap; }
    .toolbar input { margin-bottom: 0; flex: 1; min-width: 200px; }
    .toolbar button { width: auto; margin-bottom: 0; padding: 9px 14px; white-space: nowrap; }
    .count-badge { font-size: 12px; color: #94a3b8; background: #0f172a; padding: 6px 10px; border-radius: 8px; border: 1px solid #334155; }

    .table-wrap { max-height: calc(100vh - 155px); overflow-y: auto; border: 1px solid #334155; border-radius: 10px; }
    table { width: 100%; border-collapse: collapse; font-size: 13px; }
    thead { position: sticky; top: 0; background: #0f172a; z-index: 1; }
    th { text-align: left; padding: 10px 12px; color: #94a3b8; font-weight: 600; border-bottom: 1px solid #334155; }
    td { padding: 9px 12px; border-bottom: 1px solid #263349; vertical-align: middle; }
    tr:hover td { background: #263349; }
    tr.active-row td { background: rgba(180, 83, 9, 0.22); }
    tr.matched-row td { background: rgba(56, 189, 248, 0.18); }
    .uid-pill { font-family: ui-monospace, SFMono-Regular, monospace; font-size: 12px; padding: 3px 8px; border-radius: 6px; background: #0f172a; border: 1px solid #334155; color: #4ade80; display: inline-block; }
    .uid-empty { color: #64748b; font-style: italic; }
    .empty-msg { text-align: center; padding: 28px 12px; color: #94a3b8; }
  </style>
</head>
<body>
  <div class="layout">
    <div class="left-col">
      <div class="card">
        <h1>INTITA RFID Термінал</h1>
        <div class="mode-switch">
          <button type="button" id="btnWork" class="mode-btn active-work" onclick="setDeviceMode('work')">Робочий режим</button>
          <button type="button" id="btnAdmin" class="mode-btn" onclick="setDeviceMode('admin')">Адмін режим</button>
        </div>
        <div class="meta"><span>Wi-Fi:</span><strong id="wifiState" class="warn">...</strong></div>
        <div class="meta"><span>IP:</span><strong id="ipAddr">—</strong></div>
        <div class="meta"><span>API:</span><strong id="apiShow">—</strong></div>
      </div>

      <div class="card">
        <h2 id="scanTitle">Сканування та Check-in</h2>
        <div class="uid-box" id="uidVal">—</div>
        <div class="status-line" id="scanStatus">Очікування картки</div>

        <div id="adminControls" class="admin-box hidden">
          <button type="button" class="rewrite-btn" onclick="armRewrite()">Перезаписати ID картки</button>
          <button type="button" class="sec" onclick="cancelPendingAction()">Скасувати дію</button>
        </div>
      </div>

      <div class="card">
        <h2>Налаштування Wi-Fi та API</h2>
        <form method="POST" action="/save" onsubmit="return validateSaveForm()">
          <label for="ssid">SSID</label>
          <input id="ssid" name="ssid" type="text" required>
          <label for="pass">Пароль Wi-Fi</label>
          <input id="pass" name="pass" type="password">
          <label for="apPass">Пароль точки доступу (INTITA-RFID-Setup)</label>
          <input id="apPass" name="apPass" type="password" minlength="8" placeholder="Залиште порожнім, щоб не змінювати">
          <div class="hint">Мінімум 8 символів (інакше пароль AP не зміниться)</div>
          <label for="apiUrl">Базовий URL API (без слеша в кінці)</label>
          <input id="apiUrl" name="apiUrl" type="text" required placeholder="https://intita.com">
          <button type="submit">Зберегти та перезавантажити</button>
        </form>
      </div>
    </div>

    <div class="right-col">
      <div class="card">
        <h2>Список студентів та прив&#39;язані картки</h2>
        <div class="toolbar">
          <input id="searchInput" type="search" placeholder="Пошук за ім&#39;ям, ID або UID картки..." oninput="onSearchInput()">
          <span class="count-badge" id="studentsCount">0 студентів</span>
          <button type="button" id="btnRestoreList" class="rewrite-btn hidden" onclick="restoreFullList()">Повернути весь список</button>
          <button type="button" class="sec" onclick="loadStudents()">Оновити список</button>
        </div>

        <div class="table-wrap">
          <table>
            <thead>
              <tr>
                <th style="width: 74px;">ID</th>
                <th>Студент</th>
                <th style="width: 145px;">UID картки</th>
                <th style="width: 135px;">Дія</th>
              </tr>
            </thead>
            <tbody id="studentsBody">
              <tr><td colspan="4" class="empty-msg">Завантаження списку студентів...</td></tr>
            </tbody>
          </table>
        </div>
      </div>
    </div>
  </div>

  <script src="/app.js"></script>
</body>
</html>
)rawliteral";

const char APP_JS[] PROGMEM = R"rawliteral(
var studentsCache = [];
var selectedStudentId = null;
var matchedStudentId = null;
var isolatedStudentId = null;
var lastMatchedScan = null;
var studentsRevision = null;
var polling = false;
var studentsRequest = 0;

function validateSaveForm() {
  var apPass = document.getElementById("apPass").value;
  if (apPass.length > 0 && apPass.length < 8) {
    alert("Пароль точки доступу має містити щонайменше 8 символів.");
    return false;
  }
  return true;
}

function updateRestoreButton() {
  var btn = document.getElementById("btnRestoreList");
  if (!btn) return;
  if (isolatedStudentId !== null) {
    btn.classList.remove("hidden");
  } else {
    btn.classList.add("hidden");
  }
}

function restoreFullList() {
  isolatedStudentId = null;
  matchedStudentId = null;
  updateRestoreButton();
  renderStudents();
}

function onSearchInput() {
  if (isolatedStudentId !== null) {
    isolatedStudentId = null;
    updateRestoreButton();
  }
  renderStudents();
}

function applyModeUi(mode) {
  var btnWork = document.getElementById("btnWork");
  var btnAdmin = document.getElementById("btnAdmin");
  var adminBox = document.getElementById("adminControls");
  var scanTitle = document.getElementById("scanTitle");

  if (mode === "admin") {
    btnWork.className = "mode-btn";
    btnAdmin.className = "mode-btn active-admin";
    adminBox.classList.remove("hidden");
    scanTitle.textContent = "Адмін-сканування та ID картки";
  } else {
    btnWork.className = "mode-btn active-work";
    btnAdmin.className = "mode-btn";
    adminBox.classList.add("hidden");
    scanTitle.textContent = "Сканування та Check-in";
    if (isolatedStudentId !== null) {
      isolatedStudentId = null;
      matchedStudentId = null;
      updateRestoreButton();
      renderStudents();
    }
  }
}

function findStudentByUid(uid) {
  if (!uid || uid === "—") return null;
  var clean = String(uid).trim().toUpperCase();
  for (var i = 0; i < studentsCache.length; i++) {
    var s = studentsCache[i];
    if (String(s.rfid_uid || "").trim().toUpperCase() === clean) return s;
  }
  return null;
}

async function setDeviceMode(mode) {
  applyModeUi(mode);
  if (mode !== "admin") {
    matchedStudentId = null;
    isolatedStudentId = null;
    updateRestoreButton();
    renderStudents();
  }
  try {
    await fetch("/mode", {
      method: "POST",
      headers: { "Content-Type": "application/json" },
      body: JSON.stringify({ mode: mode })
    });
  } catch (e) {}
  poll();
}

async function poll() {
  if (polling) return;
  polling = true;
  try {
    var res = await fetch("/status");
    if (!res.ok) throw new Error("HTTP " + res.status);
    var data = await res.json();
    applyModeUi(data.mode || "work");

    document.getElementById("uidVal").textContent = data.uid;
    document.getElementById("ipAddr").textContent = data.ip;
    document.getElementById("apiShow").textContent = data.apiUrl;

    var stEl = document.getElementById("scanStatus");
    if (data.mode === "admin" && data.pending === "" && data.scanStatus.startsWith("Скановано UID:")) {
      var owner = findStudentByUid(data.uid);
      if (owner && data.scanRevision !== lastMatchedScan) {
        lastMatchedScan = data.scanRevision;
        matchedStudentId = owner.id;
        isolatedStudentId = owner.id;
        renderStudents();
      } else if (!owner && matchedStudentId !== null) {
        matchedStudentId = null;
        isolatedStudentId = null;
        renderStudents();
      }
      stEl.textContent = owner
        ? "Картка приписана до: #" + owner.id + " - " + owner.name
        : "Картка не приписана до жодного студента";
      stEl.className = "status-line " + (owner ? "ok" : "warn");
    } else {
      stEl.textContent = data.scanStatus;
      stEl.className = "status-line " + (data.lastOk ? "ok" : "warn");
    }

    if (studentsRevision !== null && data.studentsRevision !== studentsRevision) {
      loadStudents();
    }
    studentsRevision = data.studentsRevision;

    var wEl = document.getElementById("wifiState");
    if (data.connected) {
      wEl.textContent = "Підключено (" + data.ssid + ")";
      wEl.className = "ok";
    } else {
      wEl.textContent = "Точка доступу";
      wEl.className = "warn";
    }

    var ssidInput = document.getElementById("ssid");
    var apiInput = document.getElementById("apiUrl");
    if (!ssidInput.dataset.loaded) {
      ssidInput.value = data.ssid || "";
      ssidInput.dataset.loaded = "1";
    }
    if (!apiInput.dataset.loaded) {
      apiInput.value = data.apiUrl || "";
      apiInput.dataset.loaded = "1";
    }
  } catch (e) {
    var status = document.getElementById("wifiState");
    status.textContent = "Термінал недоступний";
    status.className = "warn";
  } finally {
    polling = false;
  }
}

async function armRewrite() {
  await fetch("/rewrite/arm", { method: "POST" });
  poll();
}

async function cancelPendingAction() {
  await fetch("/action/cancel", { method: "POST" });
  poll();
}

async function loadStudents() {
  var request = ++studentsRequest;
  var tbody = document.getElementById("studentsBody");
  tbody.innerHTML = "<tr><td colspan=\"4\" class=\"empty-msg\">Оновлення...</td></tr>";
  try {
    var res = await fetch("/api-proxy/students");
    if (!res.ok) throw new Error("HTTP " + res.status);
    var students = await res.json();
    if (!Array.isArray(students)) throw new Error("Invalid student list");
    if (request !== studentsRequest) return;
    studentsCache = students;
    renderStudents();
  } catch (e) {
    if (request !== studentsRequest) return;
    tbody.innerHTML = "<tr><td colspan=\"4\" class=\"empty-msg\">Не вдалося завантажити список</td></tr>";
  }
}

function renderStudents() {
  var q = (document.getElementById("searchInput").value || "").trim().toLowerCase();
  var filtered = studentsCache.filter(function(st) {
    if (isolatedStudentId !== null) {
      return Number(st.id) === Number(isolatedStudentId);
    }
    if (!q) return true;
    var idStr = String(st.id || "");
    var nameStr = String(st.name || "").toLowerCase();
    var uidStr = String(st.rfid_uid || "").toLowerCase();
    return idStr.indexOf(q) !== -1 || nameStr.indexOf(q) !== -1 || uidStr.indexOf(q) !== -1;
  });

  document.getElementById("studentsCount").textContent = filtered.length + " з " + studentsCache.length;
  updateRestoreButton();

  var tbody = document.getElementById("studentsBody");
  if (filtered.length === 0) {
    tbody.innerHTML = "<tr><td colspan=\"4\" class=\"empty-msg\">Нікого не знайдено</td></tr>";
    return;
  }

  tbody.innerHTML = "";
  filtered.forEach(function(st) {
    var tr = document.createElement("tr");
    if (String(st.id) === String(selectedStudentId)) tr.className = "active-row";
    else if (String(st.id) === String(matchedStudentId)) tr.className = "matched-row";

    var hasUid = !!(st.rfid_uid);
    var uidHtml = hasUid
      ? "<span class=\"uid-pill\">" + escapeHtml(String(st.rfid_uid)) + "</span>"
      : "<span class=\"uid-empty\">не прив&#39;язано</span>";

    tr.innerHTML =
      "<td>#" + escapeHtml(st.id) + "</td>" +
      "<td>" + escapeHtml(st.name || "") + "</td>" +
      "<td>" + uidHtml + "</td>" +
      "<td><button type=\"button\" class=\"sm-btn bind\">" + (hasUid ? "Замінити" : "Прив&#39;язати") + "</button></td>";

    tr.querySelector("button").onclick = function() {
      quickArm(st.id);
    };

    tr.onclick = function(e) {
      if (e.target.tagName === "BUTTON") return;
      selectedStudentId = st.id;
      renderStudents();
    };
    tbody.appendChild(tr);
  });
}

function escapeHtml(str) {
  var s = String(str);
  var out = "";
  for (var i = 0; i < s.length; i++) {
    var ch = s.charAt(i);
    if (ch === "&") out += "&amp;";
    else if (ch === "<") out += "&lt;";
    else if (ch === ">") out += "&gt;";
    else if (ch === "\"") out += "&quot;";
    else if (ch.charCodeAt(0) === 39) out += "&#39;";
    else out += ch;
  }
  return out;
}

async function quickArm(id) {
  selectedStudentId = id;
  renderStudents();
  var found = null;
  for (var i = 0; i < studentsCache.length; i++) {
    if (Number(studentsCache[i].id) === Number(id)) {
      found = studentsCache[i];
      break;
    }
  }
  if (!found) return;
  var expected = (found.rfid_uid && found.rfid_uid !== null) ? String(found.rfid_uid) : "";
  await fetch("/bind/arm", {
    method: "POST",
    headers: { "Content-Type": "application/json" },
    body: JSON.stringify({
      id: found.id,
      name: found.name,
      expected_rfid_uid: expected
    })
  });
  poll();
}

poll();
loadStudents();
setInterval(poll, 2500);
)rawliteral";

void blinkPin(int pin, int times, int onMs, int offMs) {
  for (int i = 0; i < times; i++) {
    digitalWrite(pin, HIGH);
    delay(onMs);
    digitalWrite(pin, LOW);
    if (i + 1 < times) delay(offMs);
  }
}

void beepTimes(int times, int onMs, int offMs) {
  for (int i = 0; i < times; i++) {
    digitalWrite(BUZZER_PIN, HIGH);
    delay(onMs);
    digitalWrite(BUZZER_PIN, LOW);
    if (i + 1 < times) delay(offMs);
  }
}

void signalSuccess() {
  heartbeatState = false;
  lastHeartbeatTime = millis();
  digitalWrite(LED_GREEN, HIGH);
  beepTimes(1, 120, 0);
  delay(180);
  digitalWrite(LED_GREEN, LOW);
}

void signalWifiError() {
  heartbeatState = false;
  lastHeartbeatTime = millis();
  for (int i = 0; i < 2; i++) {
    digitalWrite(LED_RED, HIGH);
    digitalWrite(BUZZER_PIN, HIGH);
    delay(110);
    digitalWrite(LED_RED, LOW);
    digitalWrite(BUZZER_PIN, LOW);
    if (i + 1 < 2) delay(110);
  }
}

void signalApiError() {
  heartbeatState = false;
  lastHeartbeatTime = millis();
  for (int i = 0; i < 3; i++) {
    digitalWrite(LED_RED, HIGH);
    digitalWrite(BUZZER_PIN, HIGH);
    delay(85);
    digitalWrite(LED_RED, LOW);
    digitalWrite(BUZZER_PIN, LOW);
    if (i + 1 < 3) delay(85);
  }
}

void updateHeartbeat() {
  unsigned long now = millis();
  if (!heartbeatState && now - lastHeartbeatTime >= HEARTBEAT_INTERVAL) {
    heartbeatState = true;
    lastHeartbeatTime = now;
    digitalWrite(LED_GREEN, HIGH);
  } else if (heartbeatState && now - lastHeartbeatTime >= HEARTBEAT_DURATION) {
    heartbeatState = false;
    lastHeartbeatTime = now;
    digitalWrite(LED_GREEN, LOW);
  }
}

String formatUidClean(byte *buffer, byte bufferSize) {
  String uid = "";
  for (byte i = 0; i < bufferSize; i++) {
    if (buffer[i] < 0x10) uid += "0";
    uid += String(buffer[i], HEX);
  }
  uid.toUpperCase();
  return uid;
}

void generateRandomUid4(byte outUid[4]) {
  while (true) {
    uint32_t rnd = esp_random();
    outUid[0] = (rnd >> 24) & 0xFF;
    outUid[1] = (rnd >> 16) & 0xFF;
    outUid[2] = (rnd >> 8) & 0xFF;
    outUid[3] = rnd & 0xFF;

    bool allZero = (outUid[0] == 0 && outUid[1] == 0 && outUid[2] == 0 && outUid[3] == 0);
    bool allFf = (outUid[0] == 0xFF && outUid[1] == 0xFF && outUid[2] == 0xFF && outUid[3] == 0xFF);
    if (!allZero && !allFf) {
      return;
    }
  }
}

bool performRewriteRandomUid(const String &oldUidStr, String &outPair) {
  byte newUid[4];
  generateRandomUid4(newUid);
  String newUidStr = formatUidClean(newUid, 4);
  outPair = oldUidStr + " -> " + newUidStr;

  bool wrote = rfid.MIFARE_SetUid(newUid, 4, true);
  rfid.PICC_HaltA();
  rfid.PCD_StopCrypto1();
  rfid.PCD_Init();

  if (wrote) {
    lastStatusText = "Перезаписано: " + outPair;
    return true;
  }

  lastStatusText = "Не вдалося перезаписати (" + outPair + ")";
  return false;
}

String joinUrl(const String &path) {
  String base = apiBaseUrl;
  while (base.endsWith("/")) base.remove(base.length() - 1);
  if (!path.startsWith("/")) return base + "/" + path;
  return base + path;
}

bool startApiRequest(HTTPClient &http, WiFiClient &plainClient, WiFiClientSecure &tlsClient, const String &url, bool withJsonBody) {
  if (DEVICE_API_TOKEN[0] == '\0') return false;
  bool ok = false;
  if (url.startsWith("https://")) {
    tlsClient.setInsecure();
    ok = http.begin(tlsClient, url);
  } else {
    ok = http.begin(plainClient, url);
  }
  if (!ok) return false;

  http.setConnectTimeout(4000);
  http.setTimeout(5000);
  http.addHeader("Authorization", String("Bearer ") + DEVICE_API_TOKEN);
  http.addHeader("Accept", "application/json");
  if (withJsonBody) {
    http.addHeader("Content-Type", "application/json");
  }
  return true;
}

bool sendUidRotationRequest(const char *phase, const String &payload, String &response) {
  WiFiClient plainClient;
  WiFiClientSecure tlsClient;
  HTTPClient http;
  String url = joinUrl(String("/api/v1/rfid/uid-rotation/") + phase);
  if (!startApiRequest(http, plainClient, tlsClient, url, true)) return false;

  int code = http.POST(payload);
  if (code >= 200 && code < 300) response = http.getString();
  http.end();
  return code >= 200 && code < 300;
}

bool selectCardWithUid(const String &uid) {
  byte atqa[2];
  byte length = sizeof(atqa);
  if (rfid.PICC_WakeupA(atqa, &length) != MFRC522::STATUS_OK) return false;
  return rfid.PICC_ReadCardSerial() && formatUidClean(rfid.uid.uidByte, rfid.uid.size) == uid;
}

void rotateUidAfterCheckIn(const String &oldUid, int eventId) {
  auto type = rfid.PICC_GetType(rfid.uid.sak);
  if (eventId <= 0 || rfid.uid.size != 4 ||
      (type != MFRC522::PICC_TYPE_MIFARE_MINI &&
       type != MFRC522::PICC_TYPE_MIFARE_1K &&
       type != MFRC522::PICC_TYPE_MIFARE_4K)) return;

  byte newUid[4];
  String newUidText;
  do {
    generateRandomUid4(newUid);
    newUidText = formatUidClean(newUid, sizeof(newUid));
  } while (newUid[0] == 0x88 || newUidText == oldUid);

  JsonDocument request;
  request["event_id"] = eventId;
  request["old_uid"] = oldUid;
  request["new_uid"] = newUidText;
  String payload;
  serializeJson(request, payload);
  String response;
  if (!sendUidRotationRequest("prepare", payload, response)) {
    lastStatusText += ". Оновлення UID не підготовлено";
    return;
  }

  JsonDocument prepared;
  if (deserializeJson(prepared, response) != DeserializationError::Ok ||
      !(prepared["prepared"] | false)) {
    lastStatusText += ". Сервер не підтвердив резервування UID";
    return;
  }
  String rotationId = prepared["rotation_id"] | "";
  if (rotationId.isEmpty()) {
    lastStatusText += ". Сервер не повернув ID операції";
    return;
  }

  rfid.PICC_HaltA();
  rfid.PCD_StopCrypto1();
  if (!selectCardWithUid(oldUid)) {
    lastStatusText += ". Картка зникла до запису UID";
    return;
  }

  rfid.MIFARE_SetUid(newUid, sizeof(newUid), false);
  rfid.PICC_HaltA();
  rfid.PCD_StopCrypto1();
  rfid.PCD_Init();
  if (!selectCardWithUid(newUidText)) {
    lastStatusText += ". Новий UID не підтверджено зчитуванням";
    return;
  }
  lastCardUid = newUidText;
  rfid.PICC_HaltA();
  rfid.PCD_StopCrypto1();

  request.clear();
  request["rotation_id"] = rotationId;
  payload = "";
  response = "";
  serializeJson(request, payload);
  JsonDocument confirmed;
  if (!sendUidRotationRequest("confirm", payload, response) ||
      deserializeJson(confirmed, response) != DeserializationError::Ok ||
      !(confirmed["confirmed"] | false)) {
    lastStatusText += ". UID записано, очікується підтвердження сервера";
    return;
  }
  ++studentsRevision;
  lastStatusText += ". UID оновлено";
}

bool performCheckIn(const String &uid) {
  if (WiFi.status() != WL_CONNECTED || apiBaseUrl.length() == 0) {
    lastStatusText = "Немає Wi-Fi або API URL";
    return false;
  }

  WiFiClient plainClient;
  WiFiClientSecure tlsClient;
  HTTPClient http;
  String url = joinUrl("/api/v1/attendance/check-in");

  if (!startApiRequest(http, plainClient, tlsClient, url, true)) {
    lastStatusText = "Помилка підключення до API";
    return false;
  }

  String payload = "{\"card_uid\":\"" + uid + "\"}";
  int code = http.POST(payload);
  String body = http.getString();
  http.end();

  if (code <= 0) {
    lastStatusText = "Помилка з'єднання з API (" + String(code) + ")";
    return false;
  }

  if (code < 200 || code >= 300) {
    lastStatusText = "Check-in відхилено (HTTP " + String(code) + ")";
    return false;
  }

  JsonDocument doc;
  if (deserializeJson(doc, body) != DeserializationError::Ok) {
    lastStatusText = "Некоректна відповідь API";
    return false;
  }

  bool checkedIn = doc["checked_in"] | false;
  bool alreadyPresent = doc["already_present"] | false;
  int eventId = doc["event_id"] | 0;

  if (checkedIn || alreadyPresent) {
    String stateName = checkedIn ? "Відмічено" : "Вже присутній";
    lastStatusText = stateName + " (event_id: " + String(eventId) + ")";
    // Розкоментуйте разом із блоком ротації UID.
    if (checkedIn && !alreadyPresent) rotateUidAfterCheckIn(uid, eventId);
    return true;
  }

  lastStatusText = "Немає активної події або check-in недоступний";
  return false;
}

bool performBindCard(int studentId, const String &newUid, const String &expectedUid) {
  if (WiFi.status() != WL_CONNECTED || apiBaseUrl.length() == 0) {
    lastStatusText = "Немає Wi-Fi або API URL";
    return false;
  }

  WiFiClient plainClient;
  WiFiClientSecure tlsClient;
  HTTPClient http;
  String url = joinUrl("/api/v1/rfid/students/" + String(studentId) + "/card");

  if (!startApiRequest(http, plainClient, tlsClient, url, true)) {
    lastStatusText = "Помилка з'єднання з API при прив'язці";
    return false;
  }

  JsonDocument reqDoc;
  reqDoc["rfid_uid"] = newUid;
  if (expectedUid.length() > 0) {
    reqDoc["expected_rfid_uid"] = expectedUid;
  }
  String payload;
  serializeJson(reqDoc, payload);

  int code = http.PUT(payload);
  http.getString();
  http.end();

  if (code <= 0) {
    lastStatusText = "Помилка з'єднання з API (" + String(code) + ")";
    return false;
  }

  if (code == 409) {
    lastStatusText = "Конфлікт (409): rfid_uid_changed — оновіть список";
    return false;
  }

  if (code >= 200 && code < 300) {
    lastStatusText = "Картку прив'язано до #" + String(studentId);
    return true;
  }

  lastStatusText = "Помилка прив'язки (HTTP " + String(code) + ")";
  return false;
}

void connectWifi() {
  WiFi.mode(WIFI_AP_STA);
  if (apPass.length() >= 8) {
    WiFi.softAP("INTITA-RFID-Setup", apPass.c_str());
  } else {
    WiFi.softAP("INTITA-RFID-Setup");
  }

  if (wifiSsid.length() == 0) {
    signalWifiError();
    return;
  }

  WiFi.begin(wifiSsid.c_str(), wifiPass.c_str());
  unsigned long start = millis();
  bool ledOn = false;
  unsigned long lastToggle = 0;

  while (WiFi.status() != WL_CONNECTED && millis() - start < 6000) {
    unsigned long now = millis();
    if (now - lastToggle >= 250) {
      lastToggle = now;
      ledOn = !ledOn;
      digitalWrite(LED_GREEN, ledOn ? HIGH : LOW);
    }
    delay(20);
  }

  digitalWrite(LED_GREEN, LOW);
  if (WiFi.status() == WL_CONNECTED) {
    blinkPin(LED_GREEN, 3, 100, 100);
  } else {
    signalWifiError();
  }
}

void setupOta() {
  ArduinoOTA.setHostname("intita-rfid");
  ArduinoOTA.setPassword("intita-ota");
  ArduinoOTA.onStart([]() {
    digitalWrite(LED_GREEN, HIGH);
    digitalWrite(LED_RED, LOW);
    digitalWrite(BUZZER_PIN, LOW);
  });
  ArduinoOTA.onEnd([]() {
    digitalWrite(LED_GREEN, LOW);
  });
  ArduinoOTA.onError([](ota_error_t error) {
    digitalWrite(LED_GREEN, LOW);
    signalApiError();
  });
  ArduinoOTA.begin();
}

void handleRoot() {
  server.send_P(200, "text/html; charset=utf-8", INDEX_HTML);
}

void handleAppJs() {
  server.send_P(200, "application/javascript; charset=utf-8", APP_JS);
}

void handleStatus() {
  bool connected = (WiFi.status() == WL_CONNECTED);
  String ip = connected ? WiFi.localIP().toString() : WiFi.softAPIP().toString();
  bool lastOk = lastStatusText.startsWith("Відмічено") ||
                lastStatusText.startsWith("Вже присутній") ||
                lastStatusText.startsWith("Картку прив'язано") ||
                lastStatusText.startsWith("Перезаписано:") ||
                lastStatusText.startsWith("Скановано UID:");

  JsonDocument doc;
  doc["mode"] = deviceMode;
  doc["pending"] = pendingAction;
  doc["connected"] = connected;
  doc["ssid"] = wifiSsid;
  doc["ip"] = ip;
  doc["apiUrl"] = apiBaseUrl;
  doc["uid"] = lastCardUid;
  doc["scanStatus"] = lastStatusText;
  doc["lastOk"] = lastOk;
  doc["scanRevision"] = scanRevision;
  doc["studentsRevision"] = studentsRevision;

  String out;
  serializeJson(doc, out);
  server.send(200, "application/json", out);
}

void handleSetMode() {
  if (!server.hasArg("plain")) {
    server.send(400, "text/plain", "Bad Request");
    return;
  }
  JsonDocument doc;
  if (deserializeJson(doc, server.arg("plain")) != DeserializationError::Ok) {
    server.send(400, "text/plain", "Invalid JSON");
    return;
  }

  String nextMode = String(doc["mode"] | "");
  if (nextMode != "work" && nextMode != "admin") {
    server.send(400, "text/plain", "Invalid mode");
    return;
  }
  lastCardUid = "—";
  pendingAction = "";
  bindStudentId = 0;
  bindExpectedUid = "";
  bindStudentName = "";

  if (nextMode == "admin") {
    deviceMode = "admin";
    lastStatusText = "Адмін-режим (без API): піднесіть картку або натисніть перезапис";
  } else {
    deviceMode = "work";
    lastStatusText = "Робочий режим (Check-in через API)";
  }

  server.send(200, "application/json", "{\"ok\":true}");
}

void handleProxyStudents() {
  if (WiFi.status() != WL_CONNECTED || apiBaseUrl.length() == 0) {
    server.send(503, "application/json", "[]");
    return;
  }

  WiFiClient plainClient;
  WiFiClientSecure tlsClient;
  HTTPClient http;
  String url = joinUrl("/api/v1/rfid/students");

  if (!startApiRequest(http, plainClient, tlsClient, url, false)) {
    signalApiError();
    server.send(502, "application/json", "[]");
    return;
  }

  int code = http.GET();
  String body = http.getString();
  http.end();

  if (code >= 200 && code < 300) {
    server.send(code, "application/json", body);
  } else {
    signalApiError();
    server.send(code > 0 ? code : 502, "application/json", "[]");
  }
}

void handleBindArm() {
  if (!server.hasArg("plain")) {
    server.send(400, "text/plain", "Bad Request");
    return;
  }
  JsonDocument doc;
  if (deserializeJson(doc, server.arg("plain")) != DeserializationError::Ok) {
    server.send(400, "text/plain", "Invalid JSON");
    return;
  }

  int studentId = doc["id"] | 0;
  if (studentId <= 0) {
    server.send(400, "text/plain", "Invalid student ID");
    return;
  }
  bindStudentId = studentId;
  bindStudentName = String((const char *)(doc["name"] | ""));
  if (doc["expected_rfid_uid"].isNull()) {
    bindExpectedUid = "";
  } else {
    bindExpectedUid = String((const char *)(doc["expected_rfid_uid"] | ""));
    bindExpectedUid.trim();
    bindExpectedUid.toUpperCase();
  }
  pendingAction = "bind";
  lastStatusText = "Прив'язка для #" + String(bindStudentId) + " (" + bindStudentName + "): піднесіть картку";
  server.send(200, "application/json", "{\"armed\":true}");
}

void handleRewriteArm() {
  deviceMode = "admin";
  pendingAction = "rewrite";
  bindStudentId = 0;
  bindExpectedUid = "";
  bindStudentName = "";
  lastStatusText = "Перезапис ID (без API): піднесіть картку";
  server.send(200, "application/json", "{\"armed\":\"rewrite\"}");
}

void handleActionCancel() {
  pendingAction = "";
  bindStudentId = 0;
  bindExpectedUid = "";
  bindStudentName = "";
  lastStatusText = (deviceMode == "admin")
    ? "Адмін-режим (без API): піднесіть картку"
    : "Робочий режим (Check-in через API)";
  server.send(200, "application/json", "{\"ok\":true}");
}

void handleSave() {
  if (server.hasArg("ssid")) {
    String newSsid = server.arg("ssid");
    String newPass = server.arg("pass");
    String newApi = server.arg("apiUrl");
    String newApPass = server.hasArg("apPass") ? server.arg("apPass") : "";
    newApi.trim();
    while (newApi.endsWith("/")) newApi.remove(newApi.length() - 1);

    prefs.begin("wifi-cfg", false);
    prefs.putString("ssid", newSsid);
    prefs.putString("pass", newPass);
    if (newApi.length() > 0) {
      prefs.putString("apiUrl", newApi);
    }
    if (newApPass.length() >= 8) {
      prefs.putString("apPass", newApPass);
    }
    prefs.end();

    server.send(200, "text/html; charset=utf-8",
      "<body style='background:#0f172a;color:#fff;font-family:sans-serif;text-align:center;padding:40px'>"
      "<h2>Збережено! Перезавантаження...</h2></body>");
    server.client().flush();
    delay(300);
    ESP.restart();
  } else {
    server.send(400, "text/plain", "Missing SSID");
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(LED_GREEN, OUTPUT);
  pinMode(LED_RED, OUTPUT);
  pinMode(BUZZER_PIN, OUTPUT);

  SPI.begin();
  rfid.PCD_Init();

  prefs.begin("wifi-cfg", true);
  wifiSsid = prefs.getString("ssid", "");
  wifiPass = prefs.getString("pass", "");
  apPass = prefs.getString("apPass", "12345678");
  apiBaseUrl = prefs.getString("apiUrl", "https://intita.com");
  prefs.end();

  connectWifi();
  setupOta();

  server.on("/", HTTP_GET, handleRoot);
  server.on("/app.js", HTTP_GET, handleAppJs);
  server.on("/status", HTTP_GET, handleStatus);
  server.on("/mode", HTTP_POST, handleSetMode);
  server.on("/api-proxy/students", HTTP_GET, handleProxyStudents);
  server.on("/bind/arm", HTTP_POST, handleBindArm);
  server.on("/rewrite/arm", HTTP_POST, handleRewriteArm);
  server.on("/action/cancel", HTTP_POST, handleActionCancel);
  server.on("/save", HTTP_POST, handleSave);
  server.begin();
}

void loop() {
  ArduinoOTA.handle();
  server.handleClient();
  updateHeartbeat();

  if (!rfid.PICC_IsNewCardPresent() || !rfid.PICC_ReadCardSerial()) {
    return;
  }

  String scannedUid = formatUidClean(rfid.uid.uidByte, rfid.uid.size);
  ++scanRevision;

  if (pendingAction == "rewrite") {
    String pair = "";
    bool ok = performRewriteRandomUid(scannedUid, pair);
    lastCardUid = pair;
    pendingAction = "";
    if (ok) {
      signalSuccess();
    } else {
      signalApiError();
    }
    return;
  }

  lastCardUid = scannedUid;

  if (pendingAction == "bind" && bindStudentId > 0) {
    pendingAction = "";
    int studentId = bindStudentId;
    String expectedUid = bindExpectedUid;
    bindStudentId = 0;
    bindExpectedUid = "";
    bindStudentName = "";
    if (WiFi.status() != WL_CONNECTED) {
      lastStatusText = "Немає підключення до Wi-Fi";
      signalWifiError();
      rfid.PICC_HaltA();
      rfid.PCD_StopCrypto1();
      return;
    }
    bool ok = performBindCard(studentId, scannedUid, expectedUid);
    if (ok) {
      ++studentsRevision;
      signalSuccess();
    } else {
      signalApiError();
    }
    rfid.PICC_HaltA();
    rfid.PCD_StopCrypto1();
    return;
  }

  if (deviceMode == "admin") {
    lastStatusText = "Скановано UID: " + scannedUid + " (адмін-режим, без API)";
    signalSuccess();
    rfid.PICC_HaltA();
    rfid.PCD_StopCrypto1();
    return;
  }

  if (WiFi.status() != WL_CONNECTED) {
    lastStatusText = "Немає підключення до Wi-Fi";
    signalWifiError();
    rfid.PICC_HaltA();
    rfid.PCD_StopCrypto1();
    return;
  }

  bool ok = performCheckIn(scannedUid);
  if (ok) {
    signalSuccess();
  } else {
    signalApiError();
  }

  rfid.PICC_HaltA();
  rfid.PCD_StopCrypto1();
}
