#pragma once

static const char WEB_UI_HTML[] = R"HTML(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<title>Mission Deck</title>
<style>
:root{
  color-scheme:dark;
  --sans:-apple-system,BlinkMacSystemFont,"SF Pro Display","SF Pro Text","Helvetica Neue",sans-serif;
  --mono:"SF Mono",ui-monospace,SFMono-Regular,Menlo,Consolas,monospace;
  --bg:#000000;--card:rgba(28,28,30,.86);--card2:#2c2c2e;--bd:rgba(255,255,255,.10);
  --txt:#f5f5f7;--mut:#98989d;--blue:#0a84ff;--green:#30d158;--orange:#ff9f0a;--red:#ff453a;--purple:#bf5af2;
}
*{box-sizing:border-box}
body{margin:0;font-family:var(--sans);background:radial-gradient(ellipse 75% 45% at 15% 0%,rgba(10,132,255,.16),transparent 60%),radial-gradient(ellipse 65% 45% at 85% 0%,rgba(191,90,242,.12),transparent 60%),var(--bg);color:var(--txt);min-height:100vh;-webkit-font-smoothing:antialiased}
header{position:sticky;top:0;z-index:20;background:rgba(20,20,22,.82);backdrop-filter:blur(24px) saturate(180%);-webkit-backdrop-filter:blur(24px) saturate(180%);border-bottom:1px solid var(--bd);padding:12px 20px;display:flex;justify-content:space-between;align-items:center;gap:12px;flex-wrap:wrap}
.brand{display:flex;align-items:center;gap:10px;font-weight:600;font-size:15px;letter-spacing:-.01em}
.seg{display:inline-flex;background:rgba(255,255,255,.07);padding:3px;border-radius:10px;border:1px solid var(--bd)}
.seg button{border:0;background:transparent;color:var(--mut);padding:6px 14px;border-radius:8px;font-size:13px;font-weight:600;cursor:pointer;display:inline-flex;align-items:center;gap:6px;transition:.15s}
.seg button.on{background:rgba(255,255,255,.14);color:#fff}
.pill{display:inline-flex;align-items:center;gap:6px;padding:4px 11px;border-radius:999px;font-size:11.5px;font-weight:600;border:1px solid var(--bd);background:rgba(255,255,255,.06)}
.dot{width:8px;height:8px;border-radius:50%;background:#636366}
.dot.live{background:var(--green);box-shadow:0 0 8px var(--green)}
.dot.prev{background:var(--blue);box-shadow:0 0 8px var(--blue)}
.dot.err{background:var(--red);box-shadow:0 0 8px var(--red)}
main{max-width:1080px;margin:0 auto;padding:18px;display:grid;gap:14px}
.pane{display:none}.pane.on{display:grid;gap:14px}
.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(290px,1fr));gap:14px}
.card{background:var(--card);backdrop-filter:blur(20px);border:1px solid var(--bd);border-radius:18px;padding:16px}
.card h2{margin:0 0 12px;font-size:12.5px;font-weight:600;text-transform:uppercase;letter-spacing:.06em;color:var(--mut);display:flex;justify-content:space-between;align-items:center}
.h-ic{display:inline-flex;align-items:center;gap:7px}
.stat-row{display:grid;grid-template-columns:repeat(3,1fr);gap:10px;margin-bottom:12px}
.stat{background:rgba(0,0,0,.38);border:1px solid var(--bd);border-radius:14px;padding:11px}
.stat .k{font-size:11px;color:var(--mut);font-weight:600}.stat .v{font-size:22px;font-weight:700;font-family:var(--mono);margin-top:3px;letter-spacing:-.02em}
.agent{background:rgba(255,255,255,.04);border:1px solid var(--bd);border-radius:14px;padding:12px;margin-bottom:8px}
.agent.wait{border-color:rgba(255,159,10,.7);background:rgba(255,159,10,.09)}
.row{display:flex;justify-content:space-between;align-items:center;gap:8px;flex-wrap:wrap}
.badge{padding:3px 9px;border-radius:999px;font-size:11px;font-weight:600;font-family:var(--mono)}
.b-run{background:rgba(48,209,88,.18);color:#30d158}
.b-build{background:rgba(10,132,255,.20);color:#64d2ff}
.b-think{background:rgba(191,90,242,.20);color:#da8fff}
.b-wait{background:rgba(255,159,10,.22);color:#ffd60a}
.b-err{background:rgba(255,69,58,.20);color:#ff6961}
.b-idle{background:rgba(255,255,255,.08);color:var(--mut)}
.btn{border:1px solid var(--bd);background:rgba(255,255,255,.08);color:#fff;padding:8px 14px;border-radius:10px;font-size:13px;font-weight:600;cursor:pointer;display:inline-flex;align-items:center;gap:6px;transition:.15s}
.btn:hover{background:rgba(255,255,255,.15)}
.btn.primary{background:var(--blue);border-color:var(--blue);color:#fff}
.btn.ok{background:rgba(48,209,88,.20);border-color:rgba(48,209,88,.5);color:#30d158}
.btn.no{background:rgba(255,69,58,.20);border-color:rgba(255,69,58,.5);color:#ff6961}
.btn.warn{background:rgba(255,159,10,.20);border-color:rgba(255,159,10,.5);color:#ffd60a}
.svc{display:flex;justify-content:space-between;align-items:center;padding:7px 0;border-bottom:1px solid rgba(255,255,255,.06);font-size:13px}
.svc:last-child{border-bottom:0}
.field{display:grid;gap:5px;margin-bottom:11px}
.field label{font-size:12px;color:var(--mut);font-weight:600}
input,select{background:rgba(0,0,0,.42);border:1px solid var(--bd);color:#fff;padding:9px 12px;border-radius:10px;font-size:13.5px;width:100%;font-family:var(--sans)}
.chk{display:flex;align-items:center;gap:8px;font-size:13px;cursor:pointer;margin:8px 0}
.chk input{width:auto}
.logbox{background:#08080a;border:1px solid var(--bd);border-radius:12px;padding:11px;font-family:var(--mono);font-size:11.5px;max-height:175px;overflow:auto;color:#d1d1d6;white-space:pre-wrap;line-height:1.5}
svg{width:15px;height:15px;flex-shrink:0}
</style>
</head>
<body>
<header>
  <div class="brand">
    <span class="dot" id="dStatus"></span>
    <span id="pHost">Mission Deck</span>
    <span class="pill" id="pMode">PREVIEW</span>
    <span class="pill" id="pVer" style="color:var(--blue)">v3.6.0</span>
  </div>
  <div class="seg">
    <button class="on" id="tabDash" onclick="setTab('dash')">
      <svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2"><rect x="3" y="3" width="7" height="7" rx="1.5"/><rect x="14" y="3" width="7" height="7" rx="1.5"/><rect x="3" y="14" width="7" height="7" rx="1.5"/><rect x="14" y="14" width="7" height="7" rx="1.5"/></svg>
      Dashboard
    </button>
    <button id="tabUsb" onclick="setTab('usb')">
      <svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2"><polyline points="4 17 10 11 4 5"/><line x1="12" y1="19" x2="20" y2="19"/></svg>
      USB / UART
    </button>
    <button id="tabSet" onclick="setTab('set')">
      <svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2"><circle cx="12" cy="12" r="3"/><path d="M19.4 15a1.65 1.65 0 0 0 .33 1.82l.06.06a2 2 0 1 1-2.83 2.83l-.06-.06a1.65 1.65 0 0 0-1.82-.33 1.65 1.65 0 0 0-1 1.51V21a2 2 0 0 1-4 0v-.09A1.65 1.65 0 0 0 9 19.4a1.65 1.65 0 0 0-1.82.33l-.06.06a2 2 0 1 1-2.83-2.83l.06-.06a1.65 1.65 0 0 0 .33-1.82 1.65 1.65 0 0 0-1.51-1H3a2 2 0 0 1 0-4h.09A1.65 1.65 0 0 0 4.6 9a1.65 1.65 0 0 0-.33-1.82l-.06-.06a2 2 0 1 1 2.83-2.83l.06.06a1.65 1.65 0 0 0 1.82.33H9a1.65 1.65 0 0 0 1-1.51V3a2 2 0 0 1 4 0v.09a1.65 1.65 0 0 0 1 1.51 1.65 1.65 0 0 0 1.82-.33l.06-.06a2 2 0 1 1 2.83 2.83l-.06.06a1.65 1.65 0 0 0-.33 1.82V9c.26.604.852.997 1.51 1H21a2 2 0 0 1 0 4h-.09a1.65 1.65 0 0 0-1.51 1z"/></svg>
      Settings
    </button>
  </div>
  <div class="row">
    <span class="pill" id="pEspT">ESP32: --C</span>
    <span class="pill" id="pBatt">3S: --</span>
    <span class="pill" id="pMimo">Mimo 720s: ...</span>
    <span class="pill" id="pWifi">Wi-Fi</span>
  </div>
</header>

<main>
  <!-- DASHBOARD PANE -->
  <section class="pane on" id="pane-dash">
    <div id="alertHost"></div>
    <div class="grid">
      <div class="card">
        <h2><span class="h-ic"><svg viewBox="0 0 24 24" fill="none" stroke="#0a84ff" stroke-width="2"><rect x="4" y="4" width="16" height="16" rx="2"/><rect x="9" y="9" width="6" height="6"/></svg>System</span><span id="clockStr">--:--</span></h2>
        <div class="stat-row">
          <div class="stat"><div class="k">CPU</div><div class="v" id="sCpu">--%</div></div>
          <div class="stat"><div class="k">MEMORY</div><div class="v" id="sRam">--%</div></div>
          <div class="stat"><div class="k">TEMP</div><div class="v" id="sTemp">--C</div></div>
        </div>
        <div class="row" style="font-size:12.5px;color:var(--mut)">
          <span id="sDisk">Storage: --</span>
          <span id="sUp">Uptime: --</span>
        </div>
      </div>
      <div class="card">
        <h2><span class="h-ic"><svg viewBox="0 0 24 24" fill="none" stroke="#30d158" stroke-width="2"><rect x="2" y="3" width="20" height="7" rx="2"/><rect x="2" y="14" width="20" height="7" rx="2"/></svg>Services</span><span id="svcCnt">0</span></h2>
        <div id="svcList" style="color:var(--mut);font-size:13px">Loading...</div>
      </div>
      <div class="card">
        <h2><span class="h-ic"><svg viewBox="0 0 24 24" fill="none" stroke="#ff9f0a" stroke-width="2"><rect x="3" y="4" width="18" height="18" rx="2"/><line x1="16" y1="2" x2="16" y2="6"/><line x1="8" y1="2" x2="8" y2="6"/><line x1="3" y1="10" x2="21" y2="10"/></svg>Schedule</span><span id="dateStr">--</span></h2>
        <div id="schedList" style="color:var(--mut);font-size:13px">No upcoming events.</div>
      </div>
    </div>

    <div class="card">
      <h2><span class="h-ic"><svg viewBox="0 0 24 24" fill="none" stroke="#bf5af2" stroke-width="2"><path d="M12 2l2.4 7.6L22 12l-7.6 2.4L12 22l-2.4-7.6L2 12l7.6-2.4z"/></svg>AI Agents (OpenCode &amp; Antigravity)</span><span id="agCnt">0</span></h2>
      <div id="agentList" style="color:var(--mut);font-size:13px">No active agents.</div>
    </div>

    <div class="card">
      <h2>Activity Log <button class="btn warn" style="padding:4px 10px;font-size:11.5px" onclick="triggerDemoAlert()">Test Approval Alert</button></h2>
      <div class="logbox" id="logBox">...</div>
    </div>
  </section>

  <!-- SETTINGS PANE -->
  <section class="pane" id="pane-set">
    <div class="grid">
      <div class="card">
        <h2><span class="h-ic"><svg viewBox="0 0 24 24" fill="none" stroke="#0a84ff" stroke-width="2"><path d="M18 10h-1.26A8 8 0 1 0 9 20h9a5 5 0 0 0 0-10z"/></svg>Server &amp; Cloudflare Relay</span><span id="cSyncLbl">IDLE</span></h2>
        <div class="field">
          <label>Connection Mode</label>
          <select id="cfgMode">
            <option value="lan">Local LAN Direct (Zero Cloud Quota)</option>
            <option value="cloud">Cloudflare Relay (Remote HTTPS)</option>
          </select>
        </div>
        <div class="field">
          <label>Local LAN Server IP / URL (e.g. 192.168.1.100 or http://192.168.1.100:8787)</label>
          <input id="cfgLan" placeholder="192.168.1.100">
        </div>
        <div class="field">
          <label>Cloudflare Relay URL (used only in Cloud mode)</label>
          <input id="cfgUrl" placeholder="https://zorin-mission-deck-relay.yourname.workers.dev">
        </div>
        <div class="field">
          <label>Server / Device ID (switch servers without reflashing)</label>
          <input id="cfgDev" placeholder="zorin-main">
        </div>
        <div class="field">
          <label>API Token (leave blank to keep existing)</label>
          <input id="cfgTok" type="password" placeholder="Bearer token">
        </div>
        <div class="grid" style="grid-template-columns:1fr 1fr;gap:10px">
          <div class="field">
            <label>Server Display Label</label>
            <input id="cfgLbl" placeholder="Zorin Server">
          </div>
          <div class="field">
            <label>Poll Interval (ms)</label>
            <input id="cfgPoll" type="number" min="800" max="30000" value="2000">
          </div>
        </div>
        <div class="grid" style="grid-template-columns:1fr 1fr;gap:10px">
          <div class="field">
            <label>Display Brightness: <span id="bVal">100%</span></label>
            <input id="cfgBright" type="range" min="10" max="100" step="10" value="100" oninput="document.getElementById('bVal').textContent=this.value+'%'">
          </div>
          <div class="field">
            <label>Display Font (1-bit Pixel-Sharp)</label>
            <select id="cfgFont">
              <option value="0">Tahoma Crisp (1-bit Sharp UI)</option>
              <option value="1">Monaco Pixel (Apple Mono)</option>
              <option value="2">Geneva Pixel (Classic Mac)</option>
              <option value="3">Classic Pixel (8x8)</option>
            </select>
          </div>
        </div>
        <div class="grid" style="grid-template-columns:2fr 1fr;gap:10px">
          <div class="field">
            <label>Touch Calibration Matrix (a, b, c, d, e, f — Mimo 720-S 5-Point)</label>
            <input id="cfgCal" placeholder="-1.042016, -0.001464, 1.023403, -0.008374, -1.038281, 1.022043">
          </div>
          <div class="field">
            <label>3S Battery Divider Scale (GPIO2 100k/10k)</label>
            <input id="cfgBattSc" type="number" step="0.001" min="1" max="25" value="11.0000">
          </div>
        </div>
        <div class="grid" style="grid-template-columns:1fr 1fr;gap:10px">
          <div class="field">
            <label>Auto-Sleep Display (Save 3S Battery)</label>
            <select id="cfgSleep">
              <option value="5">5 Minutes</option>
              <option value="10">10 Minutes</option>
              <option value="30">30 Minutes</option>
              <option value="0">Never (Always On)</option>
            </select>
          </div>
          <div class="field">
            <label>Bluetooth BLE Battery Service</label>
            <select id="cfgBle">
              <option value="0">OFF (Max Display Priority)</option>
              <option value="1">ON (Phone Battery View)</option>
            </select>
          </div>
        </div>
        <div class="row" style="gap:14px;margin:6px 0">
          <label class="chk"><input type="checkbox" id="cfgDemo" checked> Preview UI when offline</label>
          <label class="chk"><input type="checkbox" id="cfgFlipX"> Touch Flip X</label>
          <label class="chk"><input type="checkbox" id="cfgFlipY"> Touch Flip Y</label>
          <label class="chk"><input type="checkbox" id="cfgSwapXY"> Swap X/Y</label>
        </div>
        <div class="row" style="margin-top:12px">
          <button class="btn primary" onclick="saveConfig()">Save Settings</button>
          <button class="btn warn" onclick="triggerDemoAlert()">Test Alert on Mimo</button>
        </div>
        <div id="cfgMsg" style="font-size:12.5px;color:var(--mut);margin-top:8px"></div>
      </div>

      <div class="card">
        <h2><span class="h-ic"><svg viewBox="0 0 24 24" fill="none" stroke="#30d158" stroke-width="2"><path d="M5 12.55a11 11 0 0 1 14.08 0"/><path d="M1.42 9a16 16 0 0 1 21.16 0"/><path d="M8.53 16.11a6 6 0 0 1 6.95 0"/><line x1="12" y1="20" x2="12.01" y2="20"/></svg>Wi-Fi Network</span><button class="btn primary" style="padding:5px 11px;font-size:12px" onclick="scanWifi()">Scan Wi-Fi</button></h2>
        <div id="wList" style="display:flex;flex-wrap:wrap;gap:6px;margin-bottom:10px"></div>
        <div class="field">
          <label>SSID</label>
          <input id="wSsid" placeholder="Select from Scan or type Network Name">
        </div>
        <div class="field">
          <label>Password (leave blank for saved/open network)</label>
          <input id="wPass" type="password" placeholder="Wi-Fi Password">
        </div>
        <div class="row">
          <button class="btn ok" onclick="connectWifi()">Connect Wi-Fi</button>
          <button class="btn no" onclick="clearWifi()">Forget All</button>
        </div>
        <div id="wMsg" style="font-size:12.5px;color:var(--mut);margin-top:10px"></div>
        <div style="margin-top:14px;padding-top:10px;border-top:1px solid var(--bd)">
          <div style="font-size:12px;color:var(--mut);margin-bottom:6px">Saved Wi-Fi Profiles (Auto-Roaming up to 8 networks)</div>
          <div id="wSaved" style="display:flex;flex-direction:column;gap:6px"></div>
        </div>
        <div style="margin-top:14px;padding-top:10px;border-top:1px solid var(--bd)">
          <div class="row" style="font-size:12px;color:var(--mut);margin-bottom:6px">
            <span>Wi-Fi OTA Firmware Update (.bin)</span>
            <span id="otaVer" style="color:var(--blue);font-family:var(--mono)">Current: v3.0.0</span>
          </div>
          <div class="row">
            <input id="otaFile" type="file" accept=".bin" style="font-size:12px;flex:1">
            <button class="btn warn" onclick="uploadOta()">Upload OTA</button>
          </div>
          <div id="otaMsg" style="font-size:12px;color:var(--mut);margin-top:6px"></div>
        </div>
      </div>
    </div>
  </section>

  <!-- USB / UART CONSOLE PANE -->
  <section class="pane" id="pane-usb">
    <div class="grid">
      <div class="card">
        <h2><span class="h-ic"><svg viewBox="0 0 24 24" fill="none" stroke="#0a84ff" stroke-width="2"><path d="M12 2v14"/><path d="M5 9l7-7 7 7"/><circle cx="12" cy="20" r="2"/></svg>USB / USB-IP Device</span><span class="badge b-idle" id="uIpBadge">WAITING</span></h2>
        <div class="stat-row">
          <div class="stat"><div class="k">DEVICE ID</div><div class="v" id="uVidPid" style="font-size:17px">--:--</div></div>
          <div class="stat"><div class="k">BUS ID</div><div class="v" id="uBusId" style="font-size:17px">--</div></div>
          <div class="stat"><div class="k">URBS</div><div class="v" id="uUrbs" style="font-size:17px">0</div></div>
        </div>
        <div class="svc"><span>Device Name / Class</span><b id="uDevName" style="color:var(--txt)">No USB device plugged</b></div>
        <div class="svc"><span>Remote WSS Tunnel (127.0.0.1:3240)</span><span id="uTunnel" class="badge b-idle">OFFLINE</span></div>
        <div class="svc"><span>Zorin Client Attached</span><span id="uAttached" class="badge b-idle">NO</span></div>
        <div class="row" style="margin-top:12px">
          <button class="btn primary" id="btnUsbMode" onclick="toggleUsbMode()">Mode: UART+IP</button>
          <span style="font-size:12px;color:var(--mut)">USB/IP forwards UART, Token, iPhone &amp; Flash Drives to Zorin</span>
        </div>
      </div>

      <div class="card">
        <h2><span class="h-ic"><svg viewBox="0 0 24 24" fill="none" stroke="#30d158" stroke-width="2"><polyline points="4 17 10 11 4 5"/><line x1="12" y1="19" x2="20" y2="19"/></svg>USB-UART Bridge (:2323)</span><span class="badge b-idle" id="uUartBadge">IDLE</span></h2>
        <div class="svc"><span>UART Chip</span><b id="uChip">None</b></div>
        <div class="svc"><span>RX / TX Bytes</span><span id="uBytes" style="font-family:var(--mono);color:var(--mut)">0 / 0 B</span></div>
        <div class="row" style="margin-top:12px">
          <select id="uBaudSel" onchange="setUartBaud(this.value)" style="width:auto">
            <option value="9600">9600 bps</option>
            <option value="115200" selected>115200 bps</option>
            <option value="921600">921600 bps</option>
          </select>
          <button class="btn" id="btnUartPause" onclick="uartCtrl('pause')">Pause</button>
          <button class="btn" onclick="uartCtrl('clear')">Clear</button>
        </div>
      </div>
    </div>

    <div class="card">
      <h2><span class="h-ic"><svg viewBox="0 0 24 24" fill="none" stroke="#bf5af2" stroke-width="2"><rect x="3" y="4" width="18" height="16" rx="2"/><polyline points="7 9 10 12 7 15"/><line x1="12" y1="15" x2="17" y2="15"/></svg>Live UART Console</span><span style="font-size:11.5px;color:var(--mut)">TCP :2323 &amp; Web TX</span></h2>
      <div class="logbox" id="uartLogBox" style="max-height:300px;min-height:180px">Waiting for UART device (CP2102 / CH340 / FTDI / USB-CDC)...</div>
      <div class="row" style="margin-top:10px">
        <input id="uartTxIn" placeholder="Type command to send to UART TX..." style="flex:1;font-family:var(--mono)" onkeydown="if(event.key==='Enter')sendUartTx()">
        <button class="btn primary" onclick="sendUartTx()">Send TX</button>
      </div>
    </div>
  </section>
</main>

<script>
let cfgLoaded=false;
function setTab(t){
  document.getElementById('pane-dash').classList.toggle('on',t==='dash');
  document.getElementById('pane-usb').classList.toggle('on',t==='usb');
  document.getElementById('pane-set').classList.toggle('on',t==='set');
  document.getElementById('tabDash').classList.toggle('on',t==='dash');
  document.getElementById('tabUsb').classList.toggle('on',t==='usb');
  document.getElementById('tabSet').classList.toggle('on',t==='set');
}
function guessUsbName(vid,pid){
  if(!vid)return 'No USB device plugged';
  const v=vid.toString(16).toUpperCase().padStart(4,'0');
  const p=pid.toString(16).toUpperCase().padStart(4,'0');
  if(v==='05AC')return 'Apple iPhone / iPad ('+v+':'+p+')';
  if(v==='125F')return 'A-DATA USB Flash Drive ('+v+':'+p+')';
  if(v==='0781')return 'SanDisk USB Flash Drive ('+v+':'+p+')';
  if(v==='0951')return 'Kingston USB Drive ('+v+':'+p+')';
  if(v==='10C4')return 'Silicon Labs CP210x UART ('+v+':'+p+')';
  if(v==='1A86')return 'WCH CH340/CH341 UART ('+v+':'+p+')';
  if(v==='0403')return 'FTDI USB-Serial ('+v+':'+p+')';
  if(v==='303A')return 'Espressif ESP32 USB ('+v+':'+p+')';
  if(v==='1050')return 'Yubico Security Key ('+v+':'+p+')';
  if(v==='08E6'||v==='072F')return 'USB SmartCard / Token ('+v+':'+p+')';
  return 'Generic USB Device ('+v+':'+p+')';
}
async function toggleUsbMode(){
  await fetch('/api/usb/mode',{method:'POST',headers:{'Content-Type':'application/json'},body:'{}'});
  refresh();
}
async function uartCtrl(op){
  await fetch('/api/uart/ctrl',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({op})});
  refresh();
}
async function setUartBaud(b){
  await fetch('/api/uart/ctrl',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({op:'baud',baud:Number(b)})});
  refresh();
}
async function sendUartTx(){
  const inp=document.getElementById('uartTxIn');
  const line=inp.value;
  inp.value='';
  await fetch('/api/uart/tx',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({line})});
  refresh();
}
function badgeCls(st){
  if(st==='WAITING_APPROVAL')return 'b-wait';
  if(st==='BUILDING')return 'b-build';
  if(st==='RUNNING'||st==='DONE')return 'b-run';
  if(st==='THINKING')return 'b-think';
  if(st==='ERROR')return 'b-err';
  return 'b-idle';
}
async function sendAct(agentId,source,approvalId,action){
  await fetch('/api/action',{method:'POST',headers:{'Content-Type':'application/json'},
    body:JSON.stringify({agent_id:agentId,source:source,approval_id:approvalId,action:action})});
  refresh();
}
async function triggerDemoAlert(){
  await fetch('/api/demo/alert',{method:'POST',headers:{'Content-Type':'application/json'},body:'{"enable":true}'});
  refresh();
}
async function saveConfig(){
  const body={
    cloud_mode:document.getElementById('cfgMode').value==='cloud',
    lan_url:document.getElementById('cfgLan').value.trim(),
    relay_url:document.getElementById('cfgUrl').value.trim(),
    device_id:document.getElementById('cfgDev').value.trim(),
    api_token:document.getElementById('cfgTok').value,
    server_label:document.getElementById('cfgLbl').value.trim(),
    poll_ms:Number(document.getElementById('cfgPoll').value)||2000,
    demo_fallback:document.getElementById('cfgDemo').checked,
    brightness_pct:Number(document.getElementById('cfgBright').value)||100,
    ui_font:Number(document.getElementById('cfgFont').value)||0,
    touch_flip_x:document.getElementById('cfgFlipX').checked,
    touch_flip_y:document.getElementById('cfgFlipY').checked,
    touch_swap_xy:document.getElementById('cfgSwapXY').checked,
    touch_cal:document.getElementById('cfgCal').value.split(',').map(s=>Number(s.trim())).filter(n=>Number.isFinite(n)),
    batt_scale:Number(document.getElementById('cfgBattSc').value)||11.0000,
    sleep_min:Number(document.getElementById('cfgSleep').value)||0,
    ble_enabled:document.getElementById('cfgBle').value==='1'
  };
  document.getElementById('cfgMsg').textContent='Saving to NVS...';
  const r=await fetch('/api/config',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(body)});
  const j=await r.json();
  document.getElementById('cfgMsg').textContent=j.ok?'Saved! Active immediately (no reboot required).':'Save failed.';
  document.getElementById('cfgTok').value='';
  refresh();
}
async function loadSavedWifi(){
  try{
    const r=await fetch('/api/wifi/saved');
    const j=await r.json();
    const list=j.saved||[];
    const box=document.getElementById('wSaved');
    if(!list.length){box.innerHTML='<span style="font-size:12px;color:var(--mut)">No saved networks yet.</span>';return;}
    box.innerHTML=list.map(n=>{
      const esc=n.ssid.replace(/\\/g,'\\\\').replace(/'/g,"\\'");
      return `<div class="svc"><span><span class="dot ${n.active?'live':'prev'}" style="display:inline-block;margin-right:8px"></span>${n.ssid}</span><span style="display:flex;gap:6px"><button type="button" class="btn primary" style="padding:3px 9px;font-size:11.5px" onclick="quickConnect('${esc}')">Connect</button><button type="button" class="btn no" style="padding:3px 8px;font-size:11.5px" onclick="forgetOne('${esc}')">&#10005;</button></span></div>`;
    }).join('');
  }catch(e){}
}
async function quickConnect(ssid){
  document.getElementById('wSsid').value=ssid;
  document.getElementById('wPass').value='';
  await connectWifi();
}
async function forgetOne(ssid){
  await fetch('/api/wifi/forget',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({ssid})});
  document.getElementById('wMsg').textContent='Removed saved Wi-Fi: '+ssid;
  loadSavedWifi();
  refresh();
}
async function scanWifi(){
  const box=document.getElementById('wList');
  document.getElementById('wMsg').textContent='Scanning nearby Wi-Fi networks (2-3s)...';
  try{
    const r=await fetch('/api/wifi/scan');
    const j=await r.json();
    const nets=(j.networks||[]).sort((a,b)=>b.rssi-a.rssi);
    if(!nets.length){
      box.innerHTML='';
      document.getElementById('wMsg').textContent=j.error?('Scan error: '+j.error):'No networks found. Try again.';
      return;
    }
    box.innerHTML=nets.map(n=>{
      const esc=n.ssid.replace(/\\/g,'\\\\').replace(/'/g,"\\'");
      const tag=n.saved?' <span style="color:var(--green)">&#9733;</span>':'';
      return `<button type="button" class="pill" style="cursor:pointer" onclick="document.getElementById('wSsid').value='${esc}';document.getElementById('wPass').focus()">${n.open?'':'&#128274; '}${n.ssid}${tag} <span style="color:var(--mut)">(${n.rssi}dBm)</span></button>`;
    }).join('');
    document.getElementById('wMsg').textContent='Found '+nets.length+' networks. Tap one to select.';
  }catch(e){
    document.getElementById('wMsg').textContent='Scan failed.';
  }
}
async function connectWifi(){
  const ssid=document.getElementById('wSsid').value.trim();
  const password=document.getElementById('wPass').value;
  document.getElementById('wMsg').textContent='Connecting...';
  const r=await fetch('/api/wifi/connect',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({ssid,password})});
  const j=await r.json();
  document.getElementById('wMsg').textContent=j.ok?('Connected & saved: '+j.ip):('Error: '+j.error);
  loadSavedWifi();
  refresh();
}
async function clearWifi(){
  await fetch('/api/wifi/clear',{method:'POST'});
  document.getElementById('wMsg').textContent='All saved Wi-Fi networks cleared.';
  loadSavedWifi();
  refresh();
}
async function uploadOta(){
  const f=document.getElementById('otaFile').files[0];
  if(!f){document.getElementById('otaMsg').textContent='Please choose firmware.bin first.';return;}
  document.getElementById('otaMsg').textContent='Uploading '+f.name+' ('+Math.round(f.size/1024)+' KB)... Do not unplug!';
  try{
    const r=await fetch('/api/ota/upload',{method:'POST',body:f});
    const j=await r.json();
    document.getElementById('otaMsg').textContent=j.ok?'OTA OK! Rebooting ESP32-S3...':('OTA failed: '+(j.error||'error'));
  }catch(e){
    document.getElementById('otaMsg').textContent='OTA error: '+e.message;
  }
}
async function refresh(){
  try{
    const r=await fetch('/api/state');
    const d=await r.json();
    document.getElementById('dStatus').className='dot '+(d.connected?'live':(d.preview?'prev':'err'));
    document.getElementById('pHost').textContent=d.system.hostname||'Mission Deck';
    document.getElementById('pMode').textContent=d.connected?(d.config.cloud_mode?'CLOUD LIVE':'LAN LIVE'):(d.preview?'PREVIEW':'OFFLINE');
    if(d.fw_version){
      document.getElementById('pVer').textContent=d.fw_version;
      document.getElementById('otaVer').textContent='Current: '+d.fw_version;
    }
    document.getElementById('pMimo').textContent='Mimo 720s: '+(d.mimo.display_connected?'Display OK':'Standby')+(d.mimo.touch_connected?' + Touch':'');
    if(d.battery){
      if(d.battery.esp_temp_valid){
        document.getElementById('pEspT').textContent='ESP32: '+Number(d.battery.esp_temp_c).toFixed(1)+'C';
      }
      document.getElementById('pBatt').textContent=d.battery.present
        ?('3S: '+d.battery.percent+'% ('+Number(d.battery.voltage_v).toFixed(2)+'V)'+(d.battery.ble_connected?' · BLE':''))
        :(d.battery.ble_active?('BLE: '+(d.battery.ble_name||'Ready')):'BLE: Off');
    }
    document.getElementById('pWifi').textContent=d.wifi.sta_connected?('Wi-Fi: '+d.wifi.sta_ip):('AP: '+d.wifi.ap_ip);
    document.getElementById('cSyncLbl').textContent=d.cloud.online?'CLOUD ONLINE':(d.cloud.active?'POLLING':'LOCAL');

    if(!cfgLoaded && d.config){
      cfgLoaded=true;
      document.getElementById('cfgMode').value=d.config.cloud_mode?'cloud':'lan';
      document.getElementById('cfgLan').value=d.config.lan_url||'';
      document.getElementById('cfgUrl').value=d.config.relay_url||'';
      document.getElementById('cfgDev').value=d.config.device_id||'zorin-main';
      document.getElementById('cfgLbl').value=d.config.server_label||'Zorin Server';
      document.getElementById('cfgPoll').value=d.config.poll_ms||2000;
      document.getElementById('cfgDemo').checked=!!d.config.demo_fallback;
      const bp=d.config.brightness_pct||100;
      document.getElementById('cfgBright').value=bp;
      document.getElementById('bVal').textContent=bp+'%';
      document.getElementById('cfgFont').value=String(d.config.ui_font||0);
      document.getElementById('cfgFlipX').checked=!!d.config.touch_flip_x;
      document.getElementById('cfgFlipY').checked=!!d.config.touch_flip_y;
      document.getElementById('cfgSwapXY').checked=!!d.config.touch_swap_xy;
      if(Array.isArray(d.config.touch_cal)&&d.config.touch_cal.length===6){
        document.getElementById('cfgCal').value=d.config.touch_cal.map(v=>Number(v).toFixed(6)).join(', ');
      }
      if(d.config.batt_scale){
        document.getElementById('cfgBattSc').value=Number(d.config.batt_scale).toFixed(4);
      }
      document.getElementById('cfgSleep').value=String(d.config.sleep_min!==undefined?d.config.sleep_min:10);
      document.getElementById('cfgBle').value=d.config.ble_enabled?'1':'0';
    }

    document.getElementById('clockStr').textContent=d.system.clock||'--:--';
    document.getElementById('dateStr').textContent=d.system.date||'';
    document.getElementById('sCpu').textContent=Math.round(d.system.cpu_pct||0)+'%';
    document.getElementById('sRam').textContent=Math.round(d.system.ram_pct||0)+'%';
    document.getElementById('sTemp').textContent=Math.round(d.system.cpu_temp||0)+'C';
    document.getElementById('sDisk').textContent='Storage: '+(d.system.disk_pct||0).toFixed(0)+'%';
    document.getElementById('sUp').textContent='Uptime: '+(d.system.uptime||'--');

    document.getElementById('svcCnt').textContent=d.services.length;
    document.getElementById('svcList').innerHTML=d.services.length?d.services.map(s=>
      `<div class="svc"><span><span class="dot ${s.active?'live':'err'}" style="display:inline-block;margin-right:8px"></span>${s.name}</span><span style="color:var(--mut)">${s.status}</span></div>`
    ).join(''):'No services reported.';

    document.getElementById('schedList').innerHTML=d.schedule.length?d.schedule.map(s=>
      `<div class="svc"><span style="color:${s.highlight?'var(--orange)':'var(--txt)'}"><b>${s.time}</b> &nbsp;${s.title}</span><span class="badge b-idle">${s.tag||''}</span></div>`
    ).join(''):'No upcoming events.';

    document.getElementById('agCnt').textContent=d.agents.length;
    const waiting=d.agents.find(a=>a.state==='WAITING_APPROVAL');
    document.getElementById('alertHost').innerHTML=waiting?`
      <div class="card" style="border-color:rgba(255,159,10,.8);background:rgba(255,159,10,.12)">
        <div class="row" style="margin-bottom:8px">
          <strong style="color:#ffd60a">APPROVAL REQUIRED &middot; ${waiting.source} &middot; ${waiting.title}</strong>
          <span class="badge b-wait">${waiting.model||''}</span>
        </div>
        <div style="font-size:13.5px;margin-bottom:6px"><b>${waiting.prompt_title||'Agent is requesting confirmation:'}</b></div>
        <div style="font-family:var(--mono);font-size:12px;color:#ffe58f;margin-bottom:12px">${waiting.prompt_detail||waiting.focus||''}</div>
        <div class="row">
          <button class="btn ok" onclick="sendAct('${waiting.id}','${waiting.source}','${waiting.approval_id}','approve')">Approve</button>
          <button class="btn no" onclick="sendAct('${waiting.id}','${waiting.source}','${waiting.approval_id}','reject')">Reject</button>
          <button class="btn warn" onclick="sendAct('${waiting.id}','${waiting.source}','${waiting.approval_id}','stop')">Stop Agent</button>
        </div>
      </div>`:'';

    document.getElementById('agentList').innerHTML=d.agents.length?d.agents.map(a=>`
      <div class="agent ${a.state==='WAITING_APPROVAL'?'wait':''}">
        <div class="row">
          <div><b>${a.source}</b> &middot; ${a.title} <span style="color:var(--mut);font-size:12px">(${a.model||'-'})</span></div>
          <span class="badge ${badgeCls(a.state)}">${a.state}</span>
        </div>
        <div style="font-size:12.5px;color:var(--mut);margin-top:5px">${a.focus||'-'}</div>
        <div class="row" style="margin-top:9px">
          ${a.state==='WAITING_APPROVAL'?`
            <button class="btn ok" onclick="sendAct('${a.id}','${a.source}','${a.approval_id}','approve')">Approve</button>
            <button class="btn no" onclick="sendAct('${a.id}','${a.source}','${a.approval_id}','reject')">Reject</button>`:''}
          <button class="btn warn" onclick="sendAct('${a.id}','${a.source}','${a.approval_id}','stop')">Stop</button>
        </div>
      </div>`).join(''):'No active agents.';

    document.getElementById('logBox').textContent=(d.logs||[]).join('\n');

    if(d.usbip){
      const ip=d.usbip;
      const b=document.getElementById('uIpBadge');
      b.textContent=ip.attached?'ATTACHED':(ip.exported?'EXPORTED':'WAITING');
      b.className='badge '+(ip.attached?'b-run':(ip.exported?'b-build':'b-idle'));
      document.getElementById('uVidPid').textContent=ip.exported?ip.vidpid:'--:--';
      document.getElementById('uBusId').textContent=ip.exported?ip.busid:'--';
      document.getElementById('uUrbs').textContent=String(ip.urbs||0);
      document.getElementById('uDevName').textContent=ip.exported?guessUsbName(ip.vid,ip.pid):'No USB device plugged';
      const ut=document.getElementById('uTunnel');
      ut.textContent=ip.remote_online?'ONLINE (127.0.0.1:3240)':'OFFLINE';
      ut.className='badge '+(ip.remote_online?'b-run':'b-idle');
      const ua=document.getElementById('uAttached');
      ua.textContent=ip.attached?'YES (LIVE)':'NO';
      ua.className='badge '+(ip.attached?'b-run':'b-idle');
      const bm=document.getElementById('btnUsbMode');
      bm.textContent=ip.usbip_force?'Mode: USB/IP (Force)':'Mode: UART+IP (Auto)';
    }
    if(d.uart){
      const u=d.uart;
      const ub=document.getElementById('uUartBadge');
      ub.textContent=u.connected?(u.chip+' OK'):'IDLE';
      ub.className='badge '+(u.connected?'b-run':'b-idle');
      document.getElementById('uChip').textContent=u.connected?(u.chip+' ('+u.vidpid+')'):'None';
      document.getElementById('uBytes').textContent=(u.rx_bytes||0)+' / '+(u.tx_bytes||0)+' B';
      document.getElementById('btnUartPause').textContent=u.paused?'Resume':'Pause';
      const box=document.getElementById('uartLogBox');
      if(Array.isArray(u.lines)&&u.lines.length){
        box.textContent=u.lines.join('\n');
        box.scrollTop=box.scrollHeight;
      }
    }
  }catch(e){}
}
refresh();
loadSavedWifi();
setInterval(refresh,1500);
</script>
</body>
</html>)HTML";
