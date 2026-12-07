/*
 * ==========================================================================
 * LAB GUARDIAN - ESP-12E (ESP8266 NodeMCU) TELEMETRY + WEB DASHBOARD
 * ==========================================================================
 * Board: NodeMCU 1.0 (ESP-12E), Arduino core for ESP8266.
 * Wi-Fi: standalone SoftAP, SSID "LabGuardian_WiFi", WPA2, IP 192.168.4.1.
 * UART: SoftwareSerial, RX = D7 (GPIO13) <- STM32 PA9 USART1_TX,
 *       TX = D6 (GPIO12) (optional). 115200 8N1, 3.3 V logic, common GND.
 * Parser: accepts "$LAB,...*HH" lines, verifies XOR checksum, supports the
 *         17-field (no mic) and 18-field (with mic) frame layouts.
 * HTTP:   "/" serves the dashboard from PROGMEM, "/api/data" returns JSON.
 *         Browser polls every 500 ms; link shown LIVE if a valid frame
 *         arrived in the last 3 s.
 * Test:   typing LOOP in the USB serial monitor sends a known-good frame
 *         out of D6 (jumper D6->D7 to self-test the receive path).
 * ==========================================================================
 */
#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>
#include <SoftwareSerial.h>

// ===================== Wi-Fi Config (Standalone AP Mode) =====================
const char* AP_SSID = "LabGuardian_WiFi";
const char* AP_PASS = "lab12345";

// ===================== Software UART to STM32 =====================
static const uint8_t STM_RX_PIN = D7;   // Connect to Nucleo D8 (PA9 / USART1_TX)
static const uint8_t STM_TX_PIN = D6;   // Optional: Nucleo D2 (PA10 / USART1_RX)
static const uint32_t STM_BAUD  = 115200;

SoftwareSerial STMSerial(STM_RX_PIN, STM_TX_PIN);
ESP8266WebServer server(80);

// ===================== Telemetry Struct =====================
struct LabFrame {
  uint32_t seq;
  int temp_x10;
  int dtemp_x10;
  int hum_x10;
  int d135;
  int d3;
  int mic_rms;
  int vib_rms_mg;
  int vib_peak_hz;
  int band1;
  int band2;
  int band3;
  int door;
  int radar;
  int armed;
  int state_id;
  int conf_pct;
  int flags;
  char raw[160];
};

LabFrame latestFrame = {};
bool hasValidData = false;
uint32_t lastRxMs = 0;
uint32_t validPacketCount = 0;
uint32_t badChecksumCount = 0;
uint32_t lastLogMs = 0;

char stmBuf[180];
size_t stmPos = 0;
char usbBuf[180];
size_t usbPos = 0;

// ===================== NMEA-Style $LAB Parser =====================
bool parseLabFrame(const char* line, LabFrame* out) {
  if (strncmp(line, "$LAB,", 5) != 0) return false;

  const char* star = strchr(line, '*');
  if (!star || strlen(star) < 3) return false;

  uint8_t calcCsum = 0;
  for (const char* p = line + 1; p < star; p++) {
    calcCsum ^= (uint8_t)(*p);
  }
  char hexBuf[3] = { star[1], star[2], '\0' };
  uint8_t rxCsum = (uint8_t)strtol(hexBuf, NULL, 16);
  if (calcCsum != rxCsum) {
    badChecksumCount++;
    return false;
  }

  size_t payloadLen = (size_t)(star - (line + 5));
  if (payloadLen == 0 || payloadLen >= 150) return false;

  char payload[152];
  memcpy(payload, line + 5, payloadLen);
  payload[payloadLen] = '\0';

  int vals[20];
  int count = 0;
  char* saveptr = NULL;
  char* tok = strtok_r(payload, ",", &saveptr);
  while (tok != NULL && count < 20) {
    vals[count++] = atoi(tok);
    tok = strtok_r(NULL, ",", &saveptr);
  }

  if (count != 17 && count != 18) return false;

  memset(out, 0, sizeof(LabFrame));
  out->seq       = (uint32_t)vals[0];
  out->temp_x10  = vals[1];
  out->dtemp_x10 = vals[2];
  out->hum_x10   = vals[3];
  out->d135      = vals[4];
  out->d3        = vals[5];

  int idx = 6;
  if (count == 18) {
    out->mic_rms = vals[idx++];
  }
  out->vib_rms_mg  = vals[idx++];
  out->vib_peak_hz = vals[idx++];
  out->band1       = vals[idx++];
  out->band2       = vals[idx++];
  out->band3       = vals[idx++];
  out->door        = vals[idx++];
  out->radar       = vals[idx++];
  out->armed       = vals[idx++];
  out->state_id    = vals[idx++];
  out->conf_pct    = vals[idx++];
  out->flags       = vals[idx++];

  strncpy(out->raw, line, sizeof(out->raw) - 1);
  out->raw[sizeof(out->raw) - 1] = '\0';
  return true;
}

void processIncomingLine(const char* line, const char* sourceTag) {
  if (strncmp(line, "$LAB,", 5) == 0) {
    LabFrame parsed;
    if (parseLabFrame(line, &parsed)) {
      latestFrame = parsed;
      hasValidData = true;
      lastRxMs = millis();
      validPacketCount++;
      Serial.printf("[%s] Accepted Seq=%lu State=%d\n",
                    sourceTag, (unsigned long)parsed.seq, parsed.state_id);
    } else {
      Serial.printf("[%s] REJECTED bad frame/checksum: %s\n", sourceTag, line);
    }
  }
}

// ===================== Dark + Light Mode Dashboard HTML =====================
static const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width,initial-scale=1">
<title>Lab Guardian</title>
<style>
:root{
  --bg:#07080c;
  --bgGlow1:rgba(124,77,255,.22);
  --bgGlow2:rgba(56,217,255,.10);
  --heroBg:linear-gradient(160deg,rgba(24,29,43,.92),rgba(13,16,24,.96));
  --cardBg:linear-gradient(180deg,rgba(21,26,38,.94),rgba(14,17,26,.96));
  --tileBg:linear-gradient(180deg,rgba(31,38,56,.75),rgba(20,25,38,.9));
  --subCardBg:rgba(24,30,45,.85);
  --insetBg:#121723;
  --chartBg:rgba(7,9,14,.62);
  --trackBg:#202637;
  --tabWrapBg:rgba(16,19,28,.9);
  --tabActiveBg:#ffffff;
  --tabActiveTxt:#090b10;
  --pillBg:rgba(255,255,255,.035);
  --pillTxt:#cbd5e1;
  --termBg:#090c12;
  --termTxt:#a3e635;
  --shadow:0 20px 50px rgba(0,0,0,.42);
  --cardShadow:0 14px 34px rgba(0,0,0,.32);
  --border:rgba(255,255,255,.075);
  --borderHi:rgba(255,255,255,.14);
  --text:#f1f5ff;
  --text2:#dbe4ff;
  --muted:#8d97b0;
  --purple:#7c4dff;
  --purple2:#b694ff;
  --cyan:#38d9ff;
  --green:#7dff73;
  --amber:#ffc247;
  --red:#ff5474;
  --blue:#60a5fa;
  --hm0:#181e2b;--hm1:#31215e;--hm2:#5231b3;--hm3:#7c4dff;--hm4:#c1a3ff;
  --sbCodeBg:rgba(0,0,0,.28);
}
body.light{
  --bg:#f2f5fb;
  --bgGlow1:rgba(124,77,255,.11);
  --bgGlow2:rgba(14,165,233,.09);
  --heroBg:linear-gradient(160deg,#ffffff,#f7f9fe);
  --cardBg:linear-gradient(180deg,#ffffff,#fafcff);
  --tileBg:linear-gradient(180deg,#f8fafc,#f1f5f9);
  --subCardBg:#f6f8fc;
  --insetBg:#ffffff;
  --chartBg:#f8fafd;
  --trackBg:#e2e8f0;
  --tabWrapBg:#e8edf5;
  --tabActiveBg:#0f172a;
  --tabActiveTxt:#ffffff;
  --pillBg:#ffffff;
  --pillTxt:#334155;
  --termBg:#0f172a;
  --termTxt:#86efac;
  --shadow:0 12px 32px rgba(15,23,42,.08);
  --cardShadow:0 8px 24px rgba(15,23,42,.06);
  --border:rgba(15,23,42,.09);
  --borderHi:rgba(15,23,42,.16);
  --text:#0f172a;
  --text2:#1e293b;
  --muted:#64748b;
  --purple:#6d28d9;
  --purple2:#7c3aed;
  --cyan:#0284c7;
  --green:#16a34a;
  --amber:#d97706;
  --red:#dc2626;
  --blue:#2563eb;
  --hm0:#e7ecf4;--hm1:#ddd6fe;--hm2:#a78bfa;--hm3:#7c3aed;--hm4:#4c1d95;
  --sbCodeBg:rgba(255,255,255,.72);
}

*{box-sizing:border-box;margin:0;padding:0}
body{
  font-family:Inter,system-ui,-apple-system,Segoe UI,Roboto,Arial,sans-serif;
  background:
    radial-gradient(600px circle at 92% -5%, var(--bgGlow1), transparent 55%),
    radial-gradient(500px circle at 5% 0%, var(--bgGlow2), transparent 50%),
    var(--bg);
  color:var(--text);
  min-height:100vh;
  -webkit-font-smoothing:antialiased;
  transition:background-color .22s ease,color .22s ease;
}
.tnum{font-variant-numeric:tabular-nums}
.wrap{max-width:1180px;margin:auto;padding:18px 16px 32px}

/* Top Bar */
.topbar{
  display:flex;justify-content:space-between;align-items:center;
  gap:12px;flex-wrap:wrap;margin-bottom:18px;
}
.brand{
  display:flex;align-items:center;gap:11px;font-size:20px;font-weight:800;
  letter-spacing:-.5px;
}
.logo{
  width:34px;height:34px;border-radius:50%;flex-shrink:0;
  background:conic-gradient(from 210deg,var(--purple),var(--purple2),#fff,var(--green),var(--cyan),var(--purple));
  box-shadow:0 0 20px rgba(124,77,255,.38),inset 0 0 0 1px rgba(255,255,255,.35);
}
.tabs{
  display:flex;gap:4px;background:var(--tabWrapBg);border:1px solid var(--border);
  padding:4px;border-radius:999px;
}
.tab{
  border:none;background:transparent;color:var(--muted);font-size:13px;
  font-weight:700;padding:8px 16px;border-radius:999px;cursor:pointer;
  transition:all .18s ease;
}
.tab:hover{color:var(--text)}
.tab.active{background:var(--tabActiveBg);color:var(--tabActiveTxt);box-shadow:0 4px 12px rgba(0,0,0,.15)}

.pills{display:flex;gap:8px;flex-wrap:wrap;align-items:center}
.pill{
  display:inline-flex;align-items:center;gap:7px;
  padding:7px 13px;border-radius:999px;
  background:var(--pillBg);border:1px solid var(--border);
  color:var(--pillTxt);font-size:12px;font-weight:700;white-space:nowrap;
}
.pill.muted{color:var(--muted)}
.themeBtn{
  cursor:pointer;transition:all .18s ease;
}
.themeBtn:hover{border-color:var(--borderHi);color:var(--text)}
.dot{width:8px;height:8px;border-radius:50%;background:var(--red);flex-shrink:0}
.dot.live{
  background:var(--green);box-shadow:0 0 10px var(--green);
  animation:pulse 2s infinite;
}
@keyframes pulse{
  0%,100%{opacity:1;transform:scale(1)}
  50%{opacity:.55;transform:scale(.85)}
}

.section{display:none;animation:fadeIn .22s ease}
.section.active{display:block}
@keyframes fadeIn{from{opacity:0;transform:translateY(4px)}to{opacity:1;transform:none}}

/* Hero Panel */
.hero{
  background:var(--heroBg);
  border:1px solid var(--border);border-top-color:var(--borderHi);
  border-radius:24px;padding:22px;margin-bottom:16px;
  box-shadow:var(--shadow);
}
.heroGrid{display:grid;grid-template-columns:1.18fr .82fr;gap:20px;align-items:stretch}
@media(max-width:920px){.heroGrid{grid-template-columns:1fr}}

.kicker{
  display:inline-flex;align-items:center;gap:8px;font-size:12px;font-weight:600;
  color:var(--muted);margin-bottom:10px;letter-spacing:.2px;flex-wrap:wrap;
}
.kicker .chip{
  background:rgba(124,77,255,.14);color:var(--purple2);
  border:1px solid rgba(124,77,255,.30);padding:2px 9px;border-radius:999px;font-size:11px;font-weight:700;
}
.title{
  font-size:clamp(28px,3.6vw,38px);font-weight:800;letter-spacing:-1px;line-height:1.1;
  margin-bottom:8px;display:flex;align-items:baseline;gap:10px;flex-wrap:wrap;
}
.title .accent{font-weight:700;color:var(--muted)}
.subtitle{font-size:13.5px;color:var(--muted);margin-bottom:16px;line-height:1.45}

/* Status Banner */
.stateBanner{
  display:flex;align-items:center;justify-content:space-between;gap:12px;flex-wrap:wrap;
  border-radius:16px;padding:13px 16px;margin-bottom:16px;border:1px solid transparent;
  transition:all .25s ease;
}
.sbLeft{display:flex;align-items:center;gap:11px}
.sbDot{width:10px;height:10px;border-radius:50%;background:currentColor;box-shadow:0 0 10px currentColor;flex-shrink:0}
.sbMain{font-size:15px;font-weight:800;letter-spacing:-.2px}
.sbSub{font-size:12px;opacity:.85;font-weight:500;margin-top:2px}
.sbCode{
  font-family:ui-monospace,SFMono-Regular,Consolas,monospace;font-size:11px;font-weight:700;
  padding:5px 10px;border-radius:999px;background:var(--sbCodeBg);border:1px solid var(--border);
}
.safe{background:rgba(22,163,74,.11);border-color:rgba(22,163,74,.28);color:var(--green)}
.normal{background:rgba(37,99,235,.10);border-color:rgba(37,99,235,.28);color:var(--blue)}
.warn{background:rgba(217,119,6,.12);border-color:rgba(217,119,6,.30);color:var(--amber)}
.danger{background:rgba(220,38,38,.12);border-color:rgba(220,38,38,.32);color:var(--red)}
.wait{background:var(--subCardBg);border-color:var(--border);color:var(--muted)}

/* Hero Stat Tiles */
.heroStats{display:grid;grid-template-columns:repeat(4,minmax(0,1fr));gap:10px}
@media(max-width:700px){.heroStats{grid-template-columns:repeat(2,minmax(0,1fr))}}
.stat{
  background:var(--tileBg);
  border:1px solid var(--border);border-radius:16px;padding:14px 14px 13px;
  position:relative;overflow:hidden;
}
.stat::before{
  content:"";position:absolute;top:0;left:0;right:0;height:2.5px;
  background:var(--accent,var(--purple));opacity:.85;
}
.stat .label{font-size:10.5px;color:var(--muted);text-transform:uppercase;letter-spacing:.7px;font-weight:700}
.stat .value{
  font-size:25px;font-weight:800;margin-top:8px;letter-spacing:-.6px;
  white-space:nowrap;display:flex;align-items:baseline;gap:3px;
}
.stat .unit{font-size:13px;font-weight:700;color:var(--muted)}
.stat .sub{font-size:11.5px;color:var(--muted);margin-top:6px;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}

/* Right Severity Cards */
.rightCards{display:flex;flex-direction:column;justify-content:space-between;gap:10px}
.levelCard{
  background:var(--subCardBg);border:1px solid var(--border);border-radius:16px;padding:13px 15px;
}
.levelTop{display:flex;justify-content:space-between;align-items:center;gap:10px;margin-bottom:9px}
.levelTop .name{font-size:13px;font-weight:700;color:var(--text2)}
.levelTop .num{font-size:12.5px;color:var(--muted);font-weight:700}
.bar{
  height:9px;background:var(--trackBg);border-radius:999px;overflow:hidden;
  box-shadow:inset 0 1px 2px rgba(0,0,0,.22);
}
.fill{height:100%;width:0%;border-radius:999px;transition:width .35s cubic-bezier(.2,.8,.2,1)}
.fill.thermal{background:linear-gradient(90deg,var(--purple),var(--purple2))}
.fill.air{background:linear-gradient(90deg,#0284c7,var(--cyan))}
.fill.vib{background:linear-gradient(90deg,#d97706,var(--amber))}

.occPills{display:grid;grid-template-columns:1fr 1fr;gap:8px}
.occPill{
  display:flex;align-items:center;justify-content:space-between;gap:6px;
  padding:8px 11px;border-radius:12px;background:var(--insetBg);border:1px solid var(--border);
  font-size:12px;font-weight:700;
}
.occPill .k{color:var(--muted);font-weight:600}
.occPill .v{display:inline-flex;align-items:center;gap:6px}
.occPill i{width:7px;height:7px;border-radius:50%;display:inline-block}

/* Bottom Analytics Row */
.cards{display:grid;grid-template-columns:1.25fr .75fr;gap:16px;margin-bottom:16px}
@media(max-width:960px){.cards{grid-template-columns:1fr}}
.card{
  background:var(--cardBg);
  border:1px solid var(--border);border-top-color:var(--borderHi);
  border-radius:22px;padding:18px;box-shadow:var(--cardShadow);
}
.cardHead{display:flex;justify-content:space-between;align-items:center;gap:10px;margin-bottom:12px;flex-wrap:wrap}
.cardTitle{font-size:17px;font-weight:800;letter-spacing:-.3px}
.badge{
  font-size:11.5px;color:var(--muted);padding:5px 10px;border-radius:999px;
  background:var(--pillBg);border:1px solid var(--border);font-weight:600;
}
.legend{display:flex;gap:16px;flex-wrap:wrap;margin-bottom:10px;color:var(--muted);font-size:12px;font-weight:600}
.legend span{display:inline-flex;align-items:center;gap:7px}
.box{width:9px;height:9px;border-radius:3px}
.chartBox{
  height:235px;background:var(--chartBg);border:1px solid var(--border);
  border-radius:16px;padding:8px 6px 4px;position:relative;
}
.chartBox svg{width:100%;height:100%;display:block}
.axis{display:flex;justify-content:space-between;color:var(--muted);font-size:11px;margin-top:8px;padding:0 4px}

/* Heatmap */
.hmWrap{display:grid;grid-template-columns:repeat(7,1fr);gap:7px;margin-top:6px}
.hmCell{
  aspect-ratio:1/.82;border-radius:9px;background:var(--hm0);
  border:1px solid var(--border);transition:background .3s ease;
}
.hm0{background:var(--hm0)}
.hm1{background:var(--hm1)}
.hm2{background:var(--hm2)}
.hm3{background:var(--hm3)}
.hm4{background:var(--hm4)}
.hmLabels{display:grid;grid-template-columns:repeat(7,1fr);gap:7px;color:var(--muted);font-size:11px;margin-top:9px;text-align:center}
.hmLegend{display:flex;align-items:center;justify-content:space-between;gap:8px;margin-top:14px;font-size:11px;color:var(--muted)}
.hmSwatches{display:flex;align-items:center;gap:5px}
.hmSwatches i{width:11px;height:11px;border-radius:3px;display:inline-block}

/* Sensors Tab */
.sensorGrid{display:grid;grid-template-columns:repeat(3,minmax(0,1fr));gap:12px}
@media(max-width:900px){.sensorGrid{grid-template-columns:repeat(2,minmax(0,1fr))}}
@media(max-width:560px){.sensorGrid{grid-template-columns:1fr}}
.sensor{
  background:var(--tileBg);
  border:1px solid var(--border);border-radius:18px;padding:15px;
  transition:border-color .2s ease,transform .2s ease;
}
.sensor:hover{border-color:var(--borderHi);transform:translateY(-1px)}
.sensorTop{display:flex;justify-content:space-between;align-items:center;gap:8px;margin-bottom:10px}
.sensorName{font-size:13.5px;font-weight:700;color:var(--text2)}
.sensorChip{
  font-size:10.5px;color:var(--muted);padding:4px 9px;border-radius:999px;
  background:var(--pillBg);border:1px solid var(--border);font-weight:700;
}
.sensorValue{font-size:24px;font-weight:800;letter-spacing:-.5px;line-height:1.15}
.sensorHint{font-size:11.5px;color:var(--muted);margin-top:6px}
.miniBar{height:5px;background:var(--trackBg);border-radius:999px;overflow:hidden;margin-top:10px}
.miniFill{height:100%;width:0%;border-radius:999px;transition:width .3s ease}

/* System Tab */
.sysGrid{display:grid;grid-template-columns:1fr 1.1fr;gap:16px}
@media(max-width:900px){.sysGrid{grid-template-columns:1fr}}
.list{display:flex;flex-direction:column;gap:10px}
.row{
  display:flex;justify-content:space-between;align-items:center;gap:12px;
  background:var(--subCardBg);border:1px solid var(--border);border-radius:15px;padding:13px 15px;
}
.rowL{display:flex;align-items:center;gap:11px}
.rowDot{width:9px;height:9px;border-radius:50%;flex-shrink:0}
.rowName{font-size:13.5px;font-weight:700}
.rowSub{font-size:11.5px;color:var(--muted);margin-top:2px}
.rowVal{text-align:right;font-size:13.5px;font-weight:800}
.termHead{display:flex;align-items:center;gap:8px}
.btnSm{
  border:1px solid var(--border);background:var(--pillBg);color:var(--text);
  font-size:11.5px;font-weight:700;padding:5px 10px;border-radius:999px;cursor:pointer;
}
.btnSm:hover{border-color:var(--borderHi)}
pre{
  margin:0;white-space:pre-wrap;word-break:break-all;
  font-family:ui-monospace,SFMono-Regular,Consolas,monospace;font-size:11.5px;line-height:1.65;
  color:var(--termTxt);background:var(--termBg);border:1px solid var(--border);
  border-radius:15px;padding:14px;min-height:210px;max-height:290px;overflow-y:auto;
}
.footerNote{color:var(--muted);font-size:11.5px;margin-top:10px;line-height:1.45}
</style>
</head>
<body>
<div class="wrap">

  <!-- TOP NAVIGATION -->
  <div class="topbar">
    <div class="brand"><div class="logo"></div>Lab Guardian</div>

    <div class="tabs">
      <button class="tab active" onclick="showTab('overview',this)">Overview</button>
      <button class="tab" onclick="showTab('sensors',this)">Sensors</button>
      <button class="tab" onclick="showTab('system',this)">System</button>
    </div>

    <div class="pills tnum">
      <div class="pill"><span id="liveDot" class="dot"></span><span id="liveText">Waiting STM32</span></div>
      <div class="pill muted" id="armedPill">Disarmed</div>
      <div class="pill muted" id="seqPill">Seq --</div>
      <div class="pill muted" id="pktPill">Valid 0 • Bad 0</div>
      <button class="pill themeBtn" id="themeBtn" onclick="toggleTheme()" title="Switch Dark / Light Mode">☀ Light</button>
    </div>
  </div>

  <!-- OVERVIEW TAB -->
  <div id="overview" class="section active">
    <div class="hero">
      <div class="heroGrid">
        <div>
          <div class="kicker">
            <span class="chip">STM32F446RE → ESP-12E</span>
            <span>FreeRTOS Sensor Fusion</span>
          </div>
          <div class="title">
            <span>Lab Safety</span>
            <span id="stateTitle" class="accent">Waiting</span>
          </div>
          <div class="subtitle">Real-time multi-sensor hazard classification, vibration FFT analytics, and checksummed UART telemetry.</div>

          <div id="stateBanner" class="stateBanner wait">
            <div class="sbLeft">
              <span class="sbDot"></span>
              <div>
                <div class="sbMain" id="stateBannerTitle">Waiting for Live Stream</div>
                <div class="sbSub" id="stateBannerSub">Listening for $LAB,...*HH telemetry frames on UART</div>
              </div>
            </div>
            <span class="sbCode" id="stateCodePill">NO_DATA</span>
          </div>

          <div class="heroStats tnum">
            <div class="stat" style="--accent:var(--green)">
              <div class="label">Temperature</div>
              <div class="value" id="tempVal">--<span class="unit">°C</span></div>
              <div class="sub" id="dtempVal">Δ -- / 10s</div>
            </div>
            <div class="stat" style="--accent:var(--cyan)">
              <div class="label">Humidity</div>
              <div class="value" id="humVal">--<span class="unit">%</span></div>
              <div class="sub">Ambient RH</div>
            </div>
            <div class="stat" style="--accent:var(--purple2)">
              <div class="label">Vibration RMS</div>
              <div class="value" id="vibVal">--<span class="unit">mg</span></div>
              <div class="sub" id="peakVal">Peak -- Hz</div>
            </div>
            <div class="stat" style="--accent:var(--blue)">
              <div class="label">Confidence</div>
              <div class="value" id="confVal">--<span class="unit">%</span></div>
              <div class="sub" id="flagsVal">Health OK</div>
            </div>
          </div>
        </div>

        <div class="rightCards tnum">
          <div class="levelCard">
            <div class="levelTop">
              <div class="name">Thermal Stress</div>
              <div class="num" id="thermalText">0%</div>
            </div>
            <div class="bar"><div id="thermalFill" class="fill thermal"></div></div>
          </div>

          <div class="levelCard">
            <div class="levelTop">
              <div class="name">Air & Gas Index</div>
              <div class="num" id="airText">0%</div>
            </div>
            <div class="bar"><div id="airFill" class="fill air"></div></div>
          </div>

          <div class="levelCard">
            <div class="levelTop">
              <div class="name">Vibration Load</div>
              <div class="num" id="vibText">0%</div>
            </div>
            <div class="bar"><div id="vibFill" class="fill vib"></div></div>
          </div>

          <div class="levelCard">
            <div class="levelTop" style="margin-bottom:10px">
              <div class="name">Occupancy & Entry</div>
              <div class="num" id="occText">Live Inputs</div>
            </div>
            <div class="occPills">
              <div class="occPill" id="occDoorPill">
                <span class="k">Door</span>
                <span class="v"><i style="background:var(--muted)"></i>--</span>
              </div>
              <div class="occPill" id="occRadarPill">
                <span class="k">Radar</span>
                <span class="v"><i style="background:var(--muted)"></i>--</span>
              </div>
            </div>
          </div>
        </div>
      </div>
    </div>

    <div class="cards">
      <div class="card">
        <div class="cardHead">
          <div class="cardTitle">Live Telemetry Trends</div>
          <div class="badge tnum" id="trendBadge">Last 30 samples</div>
        </div>
        <div class="legend">
          <span><i class="box" style="background:var(--green)"></i>Temperature (°C)</span>
          <span><i class="box" style="background:var(--purple2)"></i>Vibration RMS (mg)</span>
        </div>
        <div class="chartBox">
          <svg id="trendSvg" viewBox="0 0 680 230" preserveAspectRatio="none"></svg>
        </div>
        <div class="axis tnum"><span>-30</span><span>-24</span><span>-18</span><span>-12</span><span>-6</span><span>Now</span></div>
      </div>

      <div class="card">
        <div class="cardHead">
          <div class="cardTitle">Activity Heatmap</div>
          <div class="badge tnum" id="hmScore">Score --</div>
        </div>
        <div class="hmWrap" id="heatmap"></div>
        <div class="hmLabels tnum">
          <span>T-6</span><span>T-5</span><span>T-4</span><span>T-3</span><span>T-2</span><span>T-1</span><span>Now</span>
        </div>
        <div class="hmLegend">
          <span>Thermal + Gas + Vib + Radar</span>
          <div class="hmSwatches">
            <span>Low</span>
            <i class="hm0"></i><i class="hm1"></i><i class="hm2"></i><i class="hm3"></i><i class="hm4"></i>
            <span>High</span>
          </div>
        </div>
      </div>
    </div>
  </div>

  <!-- SENSORS TAB -->
  <div id="sensors" class="section">
    <div class="card">
      <div class="cardHead">
        <div class="cardTitle">Sensor Status Matrix</div>
        <div class="badge">Live decoded STM32 telemetry</div>
      </div>

      <div class="sensorGrid tnum">
        <div class="sensor">
          <div class="sensorTop"><div class="sensorName">Door Switch</div><div class="sensorChip">MC-38</div></div>
          <div class="sensorValue" id="doorVal">--</div>
          <div class="sensorHint">Magnetic entry contact</div>
        </div>

        <div class="sensor">
          <div class="sensorTop"><div class="sensorName">24 GHz Radar</div><div class="sensorChip">HMMD</div></div>
          <div class="sensorValue" id="radarVal">--</div>
          <div class="sensorHint">mmWave human presence</div>
        </div>

        <div class="sensor">
          <div class="sensorTop"><div class="sensorName">MQ-135 Air Quality</div><div class="sensorChip">ADC0</div></div>
          <div class="sensorValue" id="mq135Val">--</div>
          <div class="sensorHint">Delta from clean-air baseline</div>
          <div class="miniBar"><div class="miniFill" id="mq135Bar" style="background:var(--cyan)"></div></div>
        </div>

        <div class="sensor">
          <div class="sensorTop"><div class="sensorName">MQ-3 Alcohol Gas</div><div class="sensorChip">ADC1</div></div>
          <div class="sensorValue" id="mq3Val">--</div>
          <div class="sensorHint">Solvent / alcohol delta</div>
          <div class="miniBar"><div class="miniFill" id="mq3Bar" style="background:var(--amber)"></div></div>
        </div>

        <div class="sensor">
          <div class="sensorTop"><div class="sensorName">Vibration RMS</div><div class="sensorChip">MPU6500</div></div>
          <div class="sensorValue" id="imuRmsVal">--</div>
          <div class="sensorHint">Acceleration magnitude (mg)</div>
        </div>

        <div class="sensor">
          <div class="sensorTop"><div class="sensorName">FFT Peak Freq</div><div class="sensorChip">DSP</div></div>
          <div class="sensorValue" id="imuPeakVal">--</div>
          <div class="sensorHint">Dominant vibration harmonic</div>
        </div>

        <div class="sensor">
          <div class="sensorTop"><div class="sensorName">Band Energy 1</div><div class="sensorChip">Low</div></div>
          <div class="sensorValue" id="band1Val">--</div>
          <div class="miniBar"><div class="miniFill" id="band1Bar" style="background:var(--purple2)"></div></div>
        </div>

        <div class="sensor">
          <div class="sensorTop"><div class="sensorName">Band Energy 2</div><div class="sensorChip">Mid</div></div>
          <div class="sensorValue" id="band2Val">--</div>
          <div class="miniBar"><div class="miniFill" id="band2Bar" style="background:var(--cyan)"></div></div>
        </div>

        <div class="sensor">
          <div class="sensorTop"><div class="sensorName">Band Energy 3</div><div class="sensorChip">High</div></div>
          <div class="sensorValue" id="band3Val">--</div>
          <div class="miniBar"><div class="miniFill" id="band3Bar" style="background:var(--amber)"></div></div>
        </div>

        <div class="sensor">
          <div class="sensorTop"><div class="sensorName">System Mode</div><div class="sensorChip">ARMED</div></div>
          <div class="sensorValue" id="armedVal">--</div>
          <div class="sensorHint">After-hours security toggle</div>
        </div>

        <div class="sensor">
          <div class="sensorTop"><div class="sensorName">Classifier State</div><div class="sensorChip">ID</div></div>
          <div class="sensorValue" id="stateIdVal">--</div>
          <div class="sensorHint" id="stateNameHint">Waiting</div>
        </div>

        <div class="sensor">
          <div class="sensorTop"><div class="sensorName">Health Flags</div><div class="sensorChip">I2C / Bus</div></div>
          <div class="sensorValue" id="flagsOnlyVal">--</div>
          <div class="sensorHint">0 = all sensors healthy</div>
        </div>
      </div>
    </div>
  </div>

  <!-- SYSTEM TAB -->
  <div id="system" class="section">
    <div class="sysGrid">
      <div class="card">
        <div class="cardHead">
          <div class="cardTitle">System Summary</div>
          <div class="badge">UART & Health</div>
        </div>

        <div class="list tnum">
          <div class="row">
            <div class="rowL">
              <div class="rowDot" id="rowLiveDot" style="background:var(--red)"></div>
              <div>
                <div class="rowName">STM32 Link</div>
                <div class="rowSub">ESP-12E receiving 115200 8N1 UART frames</div>
              </div>
            </div>
            <div class="rowVal" id="rowLiveText">Waiting</div>
          </div>

          <div class="row">
            <div class="rowL">
              <div class="rowDot" style="background:var(--cyan)"></div>
              <div>
                <div class="rowName">Packet Integrity</div>
                <div class="rowSub" id="packetRate">XOR checksum pass rate</div>
              </div>
            </div>
            <div class="rowVal" id="packetText">0 / 0</div>
          </div>

          <div class="row">
            <div class="rowL">
              <div class="rowDot" style="background:var(--purple2)"></div>
              <div>
                <div class="rowName">Current State</div>
                <div class="rowSub">Latest STM32 classifier output</div>
              </div>
            </div>
            <div class="rowVal" id="sysStateText">Waiting</div>
          </div>

          <div class="row">
            <div class="rowL">
              <div class="rowDot" style="background:var(--amber)"></div>
              <div>
                <div class="rowName">Frame Sequence</div>
                <div class="rowSub">Monotonic STM32 telemetry counter</div>
              </div>
            </div>
            <div class="rowVal" id="sysSeqText">--</div>
          </div>
        </div>
      </div>

      <div class="card">
        <div class="cardHead">
          <div class="cardTitle">Live UART Stream</div>
          <div class="termHead">
            <button class="btnSm" id="copyBtn" onclick="copyRaw()">Copy Latest</button>
            <div class="badge">XOR Verified</div>
          </div>
        </div>
        <pre id="rawFrame">Waiting for $LAB,...*HH telemetry frames...</pre>
        <div class="footerNote">Showing the most recent 12 accepted frames from STM32 USART1 (PA9) → ESP-12E D7.</div>
      </div>
    </div>
  </div>

</div>

<script>
const MAX_POINTS = 30;
let tempHist = [], vibHist = [], heatHist = Array(42).fill(0), rawHist = [];
let lastSeq = -1, latestRawStr = '';

const STATE_INFO = {
  0: { raw:'SAFE_IDLE', title:'Safe & Idle', sub:'Lab unoccupied — all environmental metrics nominal', cls:'safe', col:'var(--green)' },
  1: { raw:'NORMAL_OCCUPIED_WORK', title:'Normal Occupied', sub:'Occupancy detected — temperature, gas, and vibration within safe limits', cls:'normal', col:'var(--blue)' },
  2: { raw:'WARNING', title:'Warning', sub:'Elevated sensor reading detected — verify lab conditions', cls:'warn', col:'var(--amber)' },
  3: { raw:'HAZARD_ALERT', title:'Hazard Alert', sub:'Threshold exceeded — inspect sensors and lab immediately', cls:'danger', col:'var(--red)' },
  4: { raw:'CRITICAL_ALERT', title:'Critical Alert', sub:'Severe multi-sensor hazard — immediate action required', cls:'danger', col:'var(--red)' }
};

function applyTheme(mode){
  const isLight = (mode === 'light');
  document.body.classList.toggle('light', isLight);
  const btn = document.getElementById('themeBtn');
  if(btn) btn.innerHTML = isLight ? '☾ Dark' : '☀ Light';
  try{ localStorage.setItem('lg_theme', mode); }catch(e){}
  renderChart();
}

function toggleTheme(){
  applyTheme(document.body.classList.contains('light') ? 'dark' : 'light');
}

function showTab(id, btn){
  document.querySelectorAll('.tab').forEach(t=>t.classList.remove('active'));
  btn.classList.add('active');
  document.querySelectorAll('.section').forEach(s=>s.classList.remove('active'));
  document.getElementById(id).classList.add('active');
}

function clamp(v,min,max){ return Math.max(min, Math.min(max, v)); }
function prettyEnum(s){
  return String(s||'').replace(/_/g,' ').toLowerCase().replace(/\b\w/g,c=>c.toUpperCase());
}
function setText(id, val){ const e=document.getElementById(id); if(e) e.textContent = val; }
function setBar(id, pct){
  const e=document.getElementById(id);
  if(e) e.style.width = (pct > 0 ? Math.max(4, clamp(pct,0,100)) : 0) + '%';
}

function copyRaw(){
  if(!latestRawStr) return;
  if(navigator.clipboard) navigator.clipboard.writeText(latestRawStr).catch(()=>{});
  const b=document.getElementById('copyBtn');
  b.textContent='Copied!';
  setTimeout(()=>b.textContent='Copy Latest',1200);
}

function heatLevel(v){
  if(v < 12) return 0;
  if(v < 30) return 1;
  if(v < 52) return 2;
  if(v < 75) return 3;
  return 4;
}

function initHeatmap(){
  const hm = document.getElementById('heatmap');
  hm.innerHTML = '';
  for(let i=0;i<42;i++){
    const d = document.createElement('div');
    d.className = 'hmCell hm0';
    hm.appendChild(d);
  }
}

function renderHeatmap(){
  const kids = document.getElementById('heatmap').children;
  for(let i=0;i<kids.length;i++){
    kids[i].className = 'hmCell hm' + heatLevel(heatHist[i]);
  }
}

function smoothPath(arr, xAt, yAt){
  let d = `M ${xAt(0).toFixed(1)} ${yAt(arr[0]).toFixed(1)}`;
  for(let i=1;i<arr.length;i++){
    const x0=xAt(i-1), y0=yAt(arr[i-1]), x1=xAt(i), y1=yAt(arr[i]);
    const cx=(x0+x1)/2;
    d += ` C ${cx.toFixed(1)} ${y0.toFixed(1)}, ${cx.toFixed(1)} ${y1.toFixed(1)}, ${x1.toFixed(1)} ${y1.toFixed(1)}`;
  }
  return d;
}

function renderChart(){
  const svg = document.getElementById('trendSvg');
  if(!svg) return;
  const light = document.body.classList.contains('light');
  const C = light ? {
    t:'#16a34a', v:'#7c3aed', grid:'rgba(15,23,42,.08)', cursor:'rgba(15,23,42,.22)',
    lblT:'#15803d', lblV:'#6d28d9', dotBg:'#ffffff', pillBg:'#ffffff',
    pillBd:'rgba(15,23,42,.15)', pillTxt:'#0f172a', mut:'#64748b'
  } : {
    t:'#7dff73', v:'#b694ff', grid:'rgba(255,255,255,.06)', cursor:'rgba(255,255,255,.16)',
    lblT:'rgba(125,255,115,.72)', lblV:'rgba(182,148,255,.72)', dotBg:'#090c12', pillBg:'#171d2c',
    pillBd:'rgba(255,255,255,.12)', pillTxt:'#e2e8f0', mut:'#8d97b0'
  };

  if(tempHist.length < 2){
    svg.innerHTML = `<text x="340" y="118" fill="${C.mut}" font-size="13" text-anchor="middle">Collecting live STM32 samples...</text>`;
    return;
  }
  const W=680, H=230, padL=40, padR=42, padT=26, padB=16;
  const n = tempHist.length;
  const xAt = i => padL + (i / Math.max(1, MAX_POINTS - 1)) * (W - padL - padR);

  const tMin = Math.floor(Math.min(...tempHist) - 1.5);
  const tMax = Math.ceil(Math.max(...tempHist) + 1.5);
  const yTemp = v => H - padB - ((v - tMin) / Math.max(1, tMax - tMin)) * (H - padT - padB);

  const vMax = Math.max(40, Math.ceil(Math.max(...vibHist, 10) * 1.25 / 10) * 10);
  const yVib = v => H - padB - (clamp(v, 0, vMax) / vMax) * (H - padT - padB);

  let grid = '';
  for(let g=0;g<=3;g++){
    const y = padT + (g/3)*(H - padT - padB);
    const tv = (tMax - (g/3)*(tMax - tMin)).toFixed(1);
    const vv = Math.round(vMax - (g/3)*vMax);
    grid += `<line x1="${padL}" y1="${y.toFixed(1)}" x2="${W-padR}" y2="${y.toFixed(1)}" stroke="${C.grid}" stroke-dasharray="3 4"/>`;
    grid += `<text x="${padL-6}" y="${(y+4).toFixed(1)}" fill="${C.lblT}" font-size="10.5" text-anchor="end">${tv}°</text>`;
    grid += `<text x="${W-padR+6}" y="${(y+4).toFixed(1)}" fill="${C.lblV}" font-size="10.5" text-anchor="start">${vv}</text>`;
  }

  const pT = smoothPath(tempHist, xAt, yTemp);
  const pV = smoothPath(vibHist, xAt, yVib);
  const lx = xAt(n-1), lyt = yTemp(tempHist[n-1]), lyv = yVib(vibHist[n-1]);
  const areaT = `${pT} L ${lx.toFixed(1)} ${H-padB} L ${padL} ${H-padB} Z`;
  const areaV = `${pV} L ${lx.toFixed(1)} ${H-padB} L ${padL} ${H-padB} Z`;

  svg.innerHTML = `
    <defs>
      <linearGradient id="gT" x1="0" y1="0" x2="0" y2="1">
        <stop offset="0%" stop-color="${C.t}" stop-opacity="0.24"/>
        <stop offset="100%" stop-color="${C.t}" stop-opacity="0.0"/>
      </linearGradient>
      <linearGradient id="gV" x1="0" y1="0" x2="0" y2="1">
        <stop offset="0%" stop-color="${C.v}" stop-opacity="0.20"/>
        <stop offset="100%" stop-color="${C.v}" stop-opacity="0.0"/>
      </linearGradient>
    </defs>
    ${grid}
    <line x1="${lx.toFixed(1)}" y1="${padT}" x2="${lx.toFixed(1)}" y2="${H-padB}" stroke="${C.cursor}" stroke-dasharray="3 3"/>
    <path d="${areaV}" fill="url(#gV)"/>
    <path d="${areaT}" fill="url(#gT)"/>
    <path d="${pV}" fill="none" stroke="${C.v}" stroke-width="2.2" stroke-linecap="round"/>
    <path d="${pT}" fill="none" stroke="${C.t}" stroke-width="2.6" stroke-linecap="round"/>
    <circle cx="${lx.toFixed(1)}" cy="${lyv.toFixed(1)}" r="4" fill="${C.v}" stroke="${C.dotBg}" stroke-width="2"/>
    <circle cx="${lx.toFixed(1)}" cy="${lyt.toFixed(1)}" r="4.8" fill="${C.t}" stroke="${C.dotBg}" stroke-width="2"/>
    <rect x="${W-padR-154}" y="2" width="150" height="20" rx="10" fill="${C.pillBg}" stroke="${C.pillBd}"/>
    <text x="${W-padR-79}" y="15.5" fill="${C.pillTxt}" font-size="10.5" font-weight="700" text-anchor="middle">${tempHist[n-1].toFixed(1)}°C • ${vibHist[n-1]} mg</text>
  `;
}

function updateUI(d){
  const liveDot = document.getElementById('liveDot');
  liveDot.className = 'dot' + (d.live ? ' live' : '');
  setText('liveText', d.live ? 'STM32 LIVE' : (d.hasData ? 'STM32 Idle' : 'Waiting STM32'));
  setText('pktPill', `Valid ${d.validPackets} \u2022 Bad ${d.badPackets}`);
  setText('packetText', `${d.validPackets} / ${d.badPackets}`);
  const tot = d.validPackets + d.badPackets;
  setText('packetRate', tot > 0 ? `${((d.validPackets/tot)*100).toFixed(1)}% XOR checksum pass rate` : 'XOR checksum pass rate');
  document.getElementById('rowLiveDot').style.background = d.live ? 'var(--green)' : 'var(--red)';
  setText('rowLiveText', d.live ? 'Live' : 'Waiting');

  if(!d.hasData) return;

  const info = STATE_INFO[d.state_id] || { raw:'STATE_'+d.state_id, title:'State '+d.state_id, sub:'Live classifier output', cls:'wait', col:'var(--muted)' };
  const stEl = document.getElementById('stateTitle');
  stEl.textContent = info.title;
  stEl.style.color = info.col;

  const banner = document.getElementById('stateBanner');
  banner.className = 'stateBanner ' + info.cls;
  setText('stateBannerTitle', info.title);
  setText('stateBannerSub', info.sub);
  setText('stateCodePill', info.raw);

  setText('armedPill', d.armed ? 'Armed' : 'Disarmed');
  setText('seqPill', 'Seq ' + d.seq);
  setText('sysSeqText', String(d.seq));
  setText('sysStateText', info.raw);

  const tempC = d.temp_x10 / 10;
  const dtempC = d.dtemp_x10 / 10;
  const humP = d.hum_x10 / 10;

  document.getElementById('tempVal').innerHTML = `${tempC.toFixed(1)}<span class="unit">°C</span>`;
  setText('dtempVal', `\u0394 ${dtempC>=0?'+':''}${dtempC.toFixed(1)}\u00B0C / 10s`);
  document.getElementById('humVal').innerHTML = `${humP.toFixed(1)}<span class="unit">%</span>`;
  document.getElementById('vibVal').innerHTML = `${d.vib_rms_mg}<span class="unit">mg</span>`;
  setText('peakVal', `Peak ${d.vib_peak_hz} Hz`);
  document.getElementById('confVal').innerHTML = `${d.conf_pct}<span class="unit">%</span>`;
  setText('flagsVal', d.flags === 0 ? 'Health OK' : `Fault (${d.flags})`);

  const thermalPct = clamp(Math.round(((tempC - 18) / 32) * 100), 0, 100);
  const airSum = Math.max(0, d.d135) + Math.max(0, d.d3);
  const airPct = clamp(Math.round((airSum / 500) * 100), 0, 100);
  const vibPct = clamp(Math.round((d.vib_rms_mg / 350) * 100), 0, 100);

  setText('thermalText', `${thermalPct}% (${tempC.toFixed(1)}\u00B0C)`);
  setBar('thermalFill', thermalPct);
  setText('airText', `${airPct}% (\u0394${airSum})`);
  setBar('airFill', airPct);
  setText('vibText', `${vibPct}% (${d.vib_rms_mg} mg)`);
  setBar('vibFill', vibPct);

  const doorCol = d.door ? 'var(--amber)' : 'var(--green)';
  const radarCol = d.radar ? 'var(--blue)' : 'var(--green)';
  document.getElementById('occDoorPill').innerHTML =
    `<span class="k">Door</span><span class="v" style="color:${doorCol}"><i style="background:${doorCol}"></i>${d.door?'Open':'Closed'}</span>`;
  document.getElementById('occRadarPill').innerHTML =
    `<span class="k">Radar</span><span class="v" style="color:${radarCol}"><i style="background:${radarCol}"></i>${d.radar?'Present':'Clear'}</span>`;

  const setSens = (id, txt, col) => { const e=document.getElementById(id); e.textContent=txt; if(col) e.style.color=col; };
  setSens('doorVal', d.door ? 'OPEN' : 'CLOSED', doorCol);
  setSens('radarVal', d.radar ? 'PRESENT' : 'CLEAR', radarCol);
  setSens('mq135Val', (d.d135>=0?'+':'') + d.d135, d.d135>180?'var(--red)':d.d135>70?'var(--amber)':'var(--cyan)');
  setBar('mq135Bar', clamp((Math.max(0,d.d135)/300)*100,0,100));
  setSens('mq3Val', (d.d3>=0?'+':'') + d.d3, d.d3>150?'var(--red)':d.d3>60?'var(--amber)':'var(--text)');
  setBar('mq3Bar', clamp((Math.max(0,d.d3)/300)*100,0,100));
  setSens('imuRmsVal', d.vib_rms_mg + ' mg', d.vib_rms_mg>200?'var(--red)':d.vib_rms_mg>60?'var(--amber)':'var(--purple2)');
  setSens('imuPeakVal', d.vib_peak_hz + ' Hz', 'var(--text)');
  setSens('band1Val', String(d.band1), 'var(--text)'); setBar('band1Bar', clamp(d.band1*2,0,100));
  setSens('band2Val', String(d.band2), 'var(--text)'); setBar('band2Bar', clamp(d.band2*2,0,100));
  setSens('band3Val', String(d.band3), 'var(--text)'); setBar('band3Bar', clamp(d.band3*2,0,100));
  setSens('armedVal', d.armed ? 'ARMED' : 'DISARMED', d.armed ? 'var(--purple2)' : 'var(--muted)');
  setSens('stateIdVal', String(d.state_id), info.col);
  setText('stateNameHint', info.raw);
  setSens('flagsOnlyVal', d.flags === 0 ? 'ALL OK' : 'FAULT ' + d.flags, d.flags === 0 ? 'var(--green)' : 'var(--amber)');

  if(d.seq !== lastSeq){
    lastSeq = d.seq;
    tempHist.push(tempC); if(tempHist.length > MAX_POINTS) tempHist.shift();
    vibHist.push(d.vib_rms_mg); if(vibHist.length > MAX_POINTS) vibHist.shift();

    const score = clamp(Math.round(
      clamp((tempC - 24) * 5, 0, 35) +
      clamp(airSum / 10, 0, 30) +
      clamp(d.vib_rms_mg / 10, 0, 25) +
      ((d.door || d.radar) ? 14 : 0)
    ), 0, 100);
    heatHist.shift(); heatHist.push(score);
    setText('hmScore', `Score ${score}/100`);

    renderChart();
    renderHeatmap();

    if(d.raw){
      latestRawStr = d.raw;
      rawHist.unshift(d.raw);
      if(rawHist.length > 12) rawHist.pop();
      setText('rawFrame', rawHist.join('\n'));
    }
  }
}

async function poll(){
  try{
    const res = await fetch('/api/data', {cache:'no-store'});
    if(!res.ok) throw new Error('HTTP ' + res.status);
    updateUI(await res.json());
  }catch(e){
    document.getElementById('liveDot').className = 'dot';
    setText('liveText', 'ESP Offline');
  }
}

initHeatmap();
try{ applyTheme(localStorage.getItem('lg_theme') || 'dark'); }catch(e){ applyTheme('dark'); }
setInterval(poll, 500);
poll();
</script>
</body>
</html>
)rawliteral";

// ===================== HTTP Handlers =====================
void handleRoot() {
  server.send_P(200, "text/html", INDEX_HTML);
}

void handleApiData() {
  bool isLive = hasValidData && ((millis() - lastRxMs) < 3000);

  String json = "{";
  json += "\"hasData\":" + String(hasValidData ? "true" : "false") + ",";
  json += "\"live\":" + String(isLive ? "true" : "false") + ",";
  json += "\"validPackets\":" + String((unsigned long)validPacketCount) + ",";
  json += "\"badPackets\":" + String((unsigned long)badChecksumCount) + ",";
  json += "\"seq\":" + String((unsigned long)latestFrame.seq) + ",";
  json += "\"temp_x10\":" + String(latestFrame.temp_x10) + ",";
  json += "\"dtemp_x10\":" + String(latestFrame.dtemp_x10) + ",";
  json += "\"hum_x10\":" + String(latestFrame.hum_x10) + ",";
  json += "\"d135\":" + String(latestFrame.d135) + ",";
  json += "\"d3\":" + String(latestFrame.d3) + ",";
  json += "\"vib_rms_mg\":" + String(latestFrame.vib_rms_mg) + ",";
  json += "\"vib_peak_hz\":" + String(latestFrame.vib_peak_hz) + ",";
  json += "\"band1\":" + String(latestFrame.band1) + ",";
  json += "\"band2\":" + String(latestFrame.band2) + ",";
  json += "\"band3\":" + String(latestFrame.band3) + ",";
  json += "\"door\":" + String(latestFrame.door) + ",";
  json += "\"radar\":" + String(latestFrame.radar) + ",";
  json += "\"armed\":" + String(latestFrame.armed) + ",";
  json += "\"state_id\":" + String(latestFrame.state_id) + ",";
  json += "\"conf_pct\":" + String(latestFrame.conf_pct) + ",";
  json += "\"flags\":" + String(latestFrame.flags) + ",";
  json += "\"raw\":\"" + String(latestFrame.raw) + "\"";
  json += "}";

  server.send(200, "application/json", json);
}

// ===================== Setup & Loop =====================
void setup() {
  Serial.begin(115200);
  delay(500);

  STMSerial.begin(STM_BAUD);

  WiFi.mode(WIFI_AP);
  WiFi.softAP(AP_SSID, AP_PASS);

  Serial.println("\n=== Lab Guardian Dashboard Ready ===");
  Serial.print("Wi-Fi SSID : "); Serial.println(AP_SSID);
  Serial.print("Password   : "); Serial.println(AP_PASS);
  Serial.print("Dashboard  : http://"); Serial.println(WiFi.softAPIP());

  server.on("/", handleRoot);
  server.on("/data", handleApiData);
  server.on("/api/data", handleApiData);
  server.begin();
}

void loop() {
  server.handleClient();

  while (STMSerial.available() > 0) {
    char c = (char)STMSerial.read();
    if (c == '\r') continue;
    if (c == '\n') {
      stmBuf[stmPos] = '\0';
      if (stmPos > 6) processIncomingLine(stmBuf, "STM_UART");
      stmPos = 0;
    } else if (stmPos < sizeof(stmBuf) - 1) {
      stmBuf[stmPos++] = c;
    } else {
      stmPos = 0;
    }
  }

  while (Serial.available() > 0) {
    char c = (char)Serial.read();
    if (c == '\r') continue;
    if (c == '\n') {
      usbBuf[usbPos] = '\0';
      if (strcmp(usbBuf, "LOOP") == 0) {
        Serial.println("[TEST] Sending frame out D6 -> wire D6 to D7 to verify receive pin...");
        STMSerial.println("$LAB,1,285,0,550,0,0,0,0,0,0,0,0,0,0,0,100,0*5C");
      } else if (usbPos > 6) {
        processIncomingLine(usbBuf, "USB_TEST");
      }
      usbPos = 0;
    } else if (usbPos < sizeof(usbBuf) - 1) {
      usbBuf[usbPos++] = c;
    } else {
      usbPos = 0;
    }
  }

  if (millis() - lastLogMs >= 3000) {
    lastLogMs = millis();
    if (hasValidData) {
      Serial.printf("[ESP-12E] Valid=%lu Bad=%lu | Seq=%lu | T=%.1fC H=%.1f%% | State=%d Flags=%d\n",
                    (unsigned long)validPacketCount, (unsigned long)badChecksumCount,
                    (unsigned long)latestFrame.seq, latestFrame.temp_x10 / 10.0f,
                    latestFrame.hum_x10 / 10.0f, latestFrame.state_id, latestFrame.flags);
    } else {
      Serial.println("[ESP-12E] Ready on http://192.168.4.1 — waiting for STM32 on D7.");
    }
  }
}