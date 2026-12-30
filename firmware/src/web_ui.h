#pragma once

static const char WEB_UI_HTML[] = R"HTML(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<title>Mission Deck · OS 27</title>
<style>
:root{
  color-scheme:dark;
  --sans:-apple-system,BlinkMacSystemFont,"SF Pro Display","SF Pro Text","Helvetica Neue",sans-serif;
  --mono:"SF Mono",ui-monospace,SFMono-Regular,Menlo,Consolas,monospace;
  --bg:#06070a;
  --glass:rgba(28,30,36,.56);
  --glass2:rgba(44,46,54,.52);
  --glass-hi:rgba(255,255,255,.15);
  --bd:rgba(255,255,255,.10);
  --bd-hi:rgba(255,255,255,.20);
  --txt:#f5f6f8;--mut:#9498a4;--dim:#636773;
  --blue:#0a84ff;--green:#30d158;--orange:#ff9f0a;--red:#ff453a;
  --r:22px;
}
*{box-sizing:border-box;-webkit-tap-highlight-color:transparent}
html,body{margin:0;padding:0;min-height:100vh;font-family:var(--sans);color:var(--txt);background:var(--bg);-webkit-font-smoothing:antialiased}
body::before{
  content:"";position:fixed;inset:0;z-index:-1;pointer-events:none;
  background:
    radial-gradient(60% 45% at 18% 0%,rgba(10,132,255,.18),transparent 65%),
    radial-gradient(50% 40% at 85% 5%,rgba(48,209,88,.10),transparent 65%),
    radial-gradient(60% 50% at 50% 100%,rgba(94,92,230,.12),transparent 70%);
}
.glass{
  background:var(--glass);
  backdrop-filter:blur(34px) saturate(185%);
  -webkit-backdrop-filter:blur(34px) saturate(185%);
  border:1px solid var(--bd);
  box-shadow:inset 0 1px 0 rgba(255,255,255,.14),0 14px 40px rgba(0,0,0,.38);
  border-radius:var(--r);
}

/* Floating OS 27 Capsule Navbar */
.nav-wrap{position:sticky;top:12px;z-index:30;max-width:980px;margin:12px auto 0;padding:0 14px}
.nav{
  display:flex;align-items:center;justify-content:space-between;gap:10px;flex-wrap:wrap;
  padding:8px 12px;border-radius:999px;
  background:rgba(24,26,32,.68);
  backdrop-filter:blur(40px) saturate(200%);
  -webkit-backdrop-filter:blur(40px) saturate(200%);
  border:1px solid rgba(255,255,255,.14);
  box-shadow:inset 0 1px 0 rgba(255,255,255,.20),0 12px 34px rgba(0,0,0,.45);
}
.brand{display:flex;align-items:center;gap:9px;padding-left:6px;font-weight:600;font-size:14.5px;letter-spacing:-.015em}
.dot{width:8px;height:8px;border-radius:50%;background:var(--dim);flex-shrink:0}
.dot.live{background:var(--green);box-shadow:0 0 10px var(--green)}
.dot.err{background:var(--red)}
.ver{font-size:11px;font-weight:600;color:var(--mut);font-family:var(--mono);padding:2px 8px;border-radius:999px;background:rgba(255,255,255,.07)}
.seg{display:inline-flex;background:rgba(0,0,0,.34);padding:3px;border-radius:999px;border:1px solid rgba(255,255,255,.08)}
.seg button{border:0;background:transparent;color:var(--mut);padding:6px 15px;border-radius:999px;font-size:13px;font-weight:600;cursor:pointer;transition:.18s}
.seg button.on{background:rgba(255,255,255,.16);color:#fff;box-shadow:inset 0 1px 0 rgba(255,255,255,.22)}
.nav-r{display:flex;align-items:center;gap:8px}
.chip{display:inline-flex;align-items:center;gap:6px;padding:5px 11px;border-radius:999px;font-size:11.5px;font-weight:600;color:var(--mut);background:rgba(255,255,255,.06);border:1px solid rgba(255,255,255,.08);font-variant-numeric:tabular-nums}

main{max-width:980px;margin:16px auto 48px;padding:0 14px;display:grid;gap:14px}
.pane{display:none}.pane.on{display:grid;gap:14px}
.grid2{display:grid;grid-template-columns:repeat(auto-fit,minmax(310px,1fr));gap:14px}
.card{padding:18px}
.card-hd{display:flex;justify-content:space-between;align-items:center;gap:10px;margin-bottom:14px}
.card-hd h2{margin:0;font-size:12px;font-weight:700;text-transform:uppercase;letter-spacing:.07em;color:var(--mut)}
.row{display:flex;justify-content:space-between;align-items:center;gap:8px;flex-wrap:wrap}

/* Metrics */
.kpi-grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(120px,1fr));gap:10px}
.kpi{background:rgba(0,0,0,.32);border:1px solid rgba(255,255,255,.07);border-radius:16px;padding:12px 13px}
.kpi .k{font-size:10.5px;font-weight:600;color:var(--mut);letter-spacing:.04em;text-transform:uppercase}
.kpi .v{font-size:21px;font-weight:700;font-family:var(--mono);font-variant-numeric:tabular-nums;margin-top:4px;letter-spacing:-.02em}
.kpi .sub{font-size:11px;color:var(--dim);margin-top:2px}

/* Lists & Rows */
.list-row{display:flex;justify-content:space-between;align-items:center;gap:10px;padding:9px 0;border-bottom:1px solid rgba(255,255,255,.06);font-size:13px}
.list-row:last-child{border-bottom:0;padding-bottom:0}
.badge{padding:3px 9px;border-radius:999px;font-size:11px;font-weight:600;font-family:var(--mono);background:rgba(255,255,255,.08);color:var(--mut)}
.badge.on{background:rgba(48,209,88,.18);color:var(--green)}
.badge.warn{background:rgba(255,159,10,.20);color:var(--orange)}
.badge.err{background:rgba(255,69,58,.18);color:var(--red)}

/* Strict Apple Button System: Neutral Glass = Action/OFF, Green = ON, Blue = Primary CTA */
.btn{
  border:1px solid rgba(255,255,255,.12);
  background:rgba(255,255,255,.08);
  color:var(--txt);padding:8px 14px;border-radius:999px;
  font-size:12.5px;font-weight:600;cursor:pointer;
  display:inline-flex;align-items:center;justify-content:center;gap:6px;transition:.15s;
}
.btn:hover{background:rgba(255,255,255,.15);border-color:var(--bd-hi)}
.btn.sm{padding:5px 11px;font-size:11.5px}
.btn.primary{background:var(--blue);border-color:var(--blue);color:#fff}
.btn.primary:hover{filter:brightness(1.1)}
.btn.on{background:rgba(48,209,88,.18);border-color:rgba(48,209,88,.55);color:var(--green)}
.btn.warn{background:rgba(255,159,10,.18);border-color:rgba(255,159,10,.55);color:var(--orange)}
.btn.danger{background:rgba(255,69,58,.16);border-color:rgba(255,69,58,.45);color:var(--red)}

/* Form Controls */
.fgrid{display:grid;grid-template-columns:repeat(auto-fit,minmax(220px,1fr));gap:12px}
.field{display:grid;gap:5px}
.field label{font-size:11.5px;color:var(--mut);font-weight:600}
input,select,textarea{
  background:rgba(0,0,0,.38);border:1px solid rgba(255,255,255,.11);color:var(--txt);
  padding:9px 12px;border-radius:12px;font-size:13px;width:100%;font-family:var(--sans);outline:none;transition:.15s;
}
input:focus,select:focus,textarea:focus{border-color:var(--blue);box-shadow:0 0 0 3px rgba(10,132,255,.18)}
textarea{font-family:var(--mono);resize:vertical}

/* OS 27 Collapsible Accordion Sections */
details.acc{
  background:var(--glass);
  backdrop-filter:blur(34px) saturate(185%);
  -webkit-backdrop-filter:blur(34px) saturate(185%);
  border:1px solid var(--bd);
  box-shadow:inset 0 1px 0 rgba(255,255,255,.12);
  border-radius:20px;overflow:hidden;
}
details.acc summary{
  list-style:none;cursor:pointer;padding:15px 18px;
  display:flex;align-items:center;justify-content:space-between;gap:12px;
  font-size:14px;font-weight:600;user-select:none;
}
details.acc summary::-webkit-details-marker{display:none}
details.acc summary .s-sub{font-size:12px;color:var(--mut);font-weight:500;margin-left:auto;margin-right:8px}
details.acc summary .chev{color:var(--mut);font-size:12px;transition:transform .2s}
details.acc[open] summary .chev{transform:rotate(90deg);color:var(--txt)}
details.acc[open] summary{border-bottom:1px solid rgba(255,255,255,.07)}
.acc-body{padding:16px 18px;display:grid;gap:12px}

/* Terminal / Logs */
.term{
  background:#050608;border:1px solid rgba(255,255,255,.10);border-radius:16px;
  padding:12px 14px;font-family:var(--mono);font-size:12px;line-height:1.5;
  color:#d6d8e0;overflow:auto;white-space:pre-wrap;min-height:240px;max-height:380px;
}
.ln-err{color:#ff6961}.ln-wrn{color:#ffd60a}.ln-ok{color:#30d158}.ln-tx{color:#64d2ff}
.qkeys{display:flex;flex-wrap:wrap;gap:6px}

/* Agents */
.agent{background:rgba(0,0,0,.28);border:1px solid rgba(255,255,255,.08);border-radius:15px;padding:12px;margin-bottom:8px}
.agent.wait{border-color:rgba(255,159,10,.65);background:rgba(255,159,10,.08)}

/* OS 27 Login Modal */
#loginOverlay{
  position:fixed;inset:0;z-index:99;display:none;align-items:center;justify-content:center;padding:20px;
  background:rgba(4,5,8,.78);backdrop-filter:blur(42px) saturate(180%);-webkit-backdrop-filter:blur(42px) saturate(180%);
}
#loginOverlay.show{display:flex}
.login-card{width:100%;max-width:340px;padding:30px 26px;text-align:center}
.lock-ic{
  width:52px;height:52px;border-radius:16px;margin:0 auto 14px;
  display:flex;align-items:center;justify-content:center;
  background:rgba(255,255,255,.08);border:1px solid rgba(255,255,255,.15);color:#fff;
}
</style>
</head>
<body>

<div id="loginOverlay">
  <div class="glass login-card">
    <div class="lock-ic">
      <svg width="22" height="22" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2"><rect x="3" y="11" width="18" height="11" rx="2"/><path d="M7 11V7a5 5 0 0 1 10 0v4"/></svg>
    </div>
    <div style="font-size:19px;font-weight:700;letter-spacing:-.02em;margin-bottom:4px">Mission Deck</div>
    <div style="font-size:12.5px;color:var(--mut);margin-bottom:18px">Enter password to unlock dashboard</div>
    <input id="loginPass" type="password" placeholder="Password" style="text-align:center;margin-bottom:12px" onkeydown="if(event.key==='Enter')doLogin()">
    <button class="btn primary" style="width:100%;padding:10px" onclick="doLogin()">Unlock</button>
    <div id="loginErr" style="font-size:12px;color:var(--red);margin-top:10px;min-height:16px"></div>
  </div>
</div>

<div class="nav-wrap">
  <nav class="nav">
    <div class="brand">
      <span class="dot" id="dStatus"></span>
      <span id="pHost">Mission Deck</span>
      <span class="ver" id="pVer">v3.7.2</span>
    </div>
    <div class="seg">
      <button class="on" id="tabDash" onclick="setTab('dash')">Overview</button>
      <button id="tabSer" onclick="setTab('ser')">Terminal</button>
      <button id="tabSet" onclick="setTab('set')">Settings</button>
    </div>
    <div class="nav-r">
      <span class="chip" id="pQuick">--</span>
      <button class="btn sm" onclick="doLogout()" title="Logout">Lock</button>
    </div>
  </nav>
</div>

<main>
  <!-- TAB 1: OVERVIEW -->
  <section class="pane on" id="pane-dash">
    <div id="alertHost"></div>

    <div class="glass card">
      <div class="card-hd">
        <h2>System &amp; Hardware</h2>
        <span style="font-size:12px;color:var(--mut);font-family:var(--mono)" id="clockStr">--:--</span>
      </div>
      <div class="kpi-grid">
        <div class="kpi"><div class="k">CPU</div><div class="v" id="sCpu">--%</div><div class="sub" id="sUp">Uptime --</div></div>
        <div class="kpi"><div class="k">Memory</div><div class="v" id="sRam">--%</div><div class="sub" id="sDisk">Disk --</div></div>
        <div class="kpi"><div class="k">Server Temp</div><div class="v" id="sTemp">--C</div><div class="sub" id="pMode">Offline</div></div>
        <div class="kpi"><div class="k">ESP32 / 3S</div><div class="v" id="pBatt">--</div><div class="sub" id="pEspT">ESP --C</div></div>
        <div class="kpi"><div class="k">Mimo 720-S</div><div class="v" id="pMimo" style="font-size:16px">--</div><div class="sub" id="pDram">DRAM -- KB</div></div>
      </div>
    </div>

    <div class="grid2">
      <div class="glass card">
        <div class="card-hd"><h2>AI Agents</h2><span class="badge" id="agCnt">0</span></div>
        <div id="agentList" style="color:var(--mut);font-size:13px">No active agents.</div>
      </div>
      <div class="glass card">
        <div class="card-hd"><h2>Services &amp; Schedule</h2><span class="badge" id="svcCnt">0</span></div>
        <div id="svcList" style="color:var(--mut);font-size:13px">Loading...</div>
        <div style="height:10px"></div>
        <div id="schedList" style="color:var(--mut);font-size:12.5px"></div>
      </div>
    </div>

    <details class="acc">
      <summary>
        <span>Activity Log</span>
        <span class="s-sub" id="logCnt">0 entries</span>
        <span class="chev">&#9656;</span>
      </summary>
      <div class="acc-body">
        <div class="term" id="logBox" style="min-height:120px;max-height:220px">...</div>
      </div>
    </details>
  </section>

  <!-- TAB 2: TERMINAL (SERIAL MONITOR PRO) -->
  <section class="pane" id="pane-ser">
    <div class="glass card" style="display:grid;gap:12px">
      <div class="row">
        <div style="display:flex;align-items:center;gap:8px;flex-wrap:wrap">
          <span class="badge" id="uUartBadge">IDLE</span>
          <span style="font-size:12.5px;color:var(--mut)" id="uChipInfo">USB-UART · TCP :2323</span>
          <span class="chip" id="uBytes">0 / 0 B</span>
        </div>
        <div style="display:flex;gap:6px;flex-wrap:wrap;align-items:center">
          <select id="uBaudSel" onchange="setUartBaud(this.value)" style="width:auto;padding:6px 10px;border-radius:999px">
            <option value="9600">9600</option>
            <option value="57600">57600</option>
            <option value="115200" selected>115200</option>
            <option value="460800">460800</option>
            <option value="921600">921600</option>
          </select>
          <input id="serFilter" placeholder="Filter..." style="width:150px;padding:6px 12px;border-radius:999px" oninput="renderSerial()">
          <button class="btn sm" id="btnUartPause" onclick="uartCtrl('pause')">Pause</button>
          <button class="btn sm" onclick="uartCtrl('clear')">Clear</button>
          <button class="btn sm" onclick="copySerial()">Copy</button>
          <button class="btn sm" onclick="downloadSerial()">.txt</button>
        </div>
      </div>

      <div class="term" id="uartLogBox">Headless Direct USB-UART ready. Plug CP2102 / CH340 / FTDI / ESP32-CDC into OTG port...</div>

      <div class="qkeys">
        <button class="btn sm" onclick="sendRawHex('03')">^C</button>
        <button class="btn sm" onclick="sendRawHex('04')">^D</button>
        <button class="btn sm" onclick="sendRawHex('1A')">^Z</button>
        <button class="btn sm" onclick="sendRawHex('0C')">^L</button>
        <button class="btn sm" onclick="sendRawHex('09')">Tab</button>
        <button class="btn sm" onclick="sendRawHex('1B')">Esc</button>
        <button class="btn sm" onclick="sendRawHex('1B5B41')">&#8593;</button>
        <button class="btn sm" onclick="sendRawHex('1B5B42')">&#8595;</button>
        <button class="btn sm" onclick="sendRawHex('0D')">Enter</button>
        <select id="cmdHistSel" onchange="if(this.value){document.getElementById('uartTxIn').value=this.value;this.value='';}" style="width:auto;max-width:200px;padding:5px 10px;border-radius:999px;font-size:11.5px">
          <option value="">History (20)...</option>
        </select>
      </div>

      <div style="display:grid;gap:8px">
        <textarea id="uartTxIn" rows="2" placeholder="Command(s) — Enter to send, Shift+Enter for newline..." onkeydown="if(event.key==='Enter'&&!event.shiftKey){event.preventDefault();sendUartTx();}"></textarea>
        <div class="row">
          <div style="display:flex;align-items:center;gap:8px;font-size:12px;color:var(--mut)">
            <span>Delay (ms)</span>
            <input id="txDelay" type="number" min="0" max="5000" value="80" style="width:76px;padding:5px 9px;border-radius:999px">
          </div>
          <button class="btn primary" onclick="sendUartTx()">Send</button>
        </div>
      </div>
    </div>

    <details class="acc">
      <summary>
        <span>Mimo Remote Terminal Status</span>
        <span class="s-sub" id="rtSummary">Idle</span>
        <span class="chev">&#9656;</span>
      </summary>
      <div class="acc-body">
        <div class="list-row"><span>Mode</span><b id="rtMode">--</b></div>
        <div class="list-row"><span>Target</span><span id="rtTarget" style="font-family:var(--mono)">--</span></div>
        <div class="list-row"><span>State</span><span id="rtState" style="color:var(--mut)">--</span></div>
      </div>
    </details>
  </section>

  <!-- TAB 3: SETTINGS (CLEAN COLLAPSIBLE ACCORDIONS) -->
  <section class="pane" id="pane-set">
    <!-- Always-visible Health Strip -->
    <div class="glass card">
      <div class="card-hd">
        <h2>Box Health &amp; Memory Guard</h2>
        <button class="btn sm" onclick="clearCache()">Clear Cache</button>
      </div>
      <div class="kpi-grid">
        <div class="kpi"><div class="k">Internal DRAM</div><div class="v" id="hInt">-- KB</div></div>
        <div class="kpi"><div class="k">Min Heap</div><div class="v" id="hMin">-- KB</div></div>
        <div class="kpi"><div class="k">PSRAM Free</div><div class="v" id="hPs">-- KB</div></div>
        <div class="kpi"><div class="k">Uptime / Reset</div><div class="v" id="hUp" style="font-size:15px">--</div></div>
      </div>
      <div id="cacheMsg" style="font-size:11.5px;color:var(--mut);margin-top:10px">Auto-Clean Watchdog (&lt;14 KB &amp; 15m) · BOOT: Click=Tab · 5s=Web · 10s=AP</div>
    </div>

    <!-- Accordion 1: Server & Terminal -->
    <details class="acc">
      <summary>
        <span>Server &amp; Remote Terminal</span>
        <span class="s-sub" id="accSrvSub">LAN / Cloud</span>
        <span class="chev">&#9656;</span>
      </summary>
      <div class="acc-body">
        <div class="fgrid">
          <div class="field">
            <label>Zorin Mode</label>
            <select id="cfgMode">
              <option value="lan">Local LAN Direct</option>
              <option value="cloud">Cloudflare Relay (HTTPS)</option>
            </select>
          </div>
          <div class="field">
            <label>Mimo Term Mode</label>
            <select id="cfgTermMode">
              <option value="0">Flasher Box (TCP :2323)</option>
              <option value="1">Zorin Shell (PTY / SSH)</option>
            </select>
          </div>
          <div class="field"><label>Flasher Box IP (:2323)</label><input id="cfgFlasherIp" placeholder="e.g. 192.168.8.155"></div>
          <div class="field"><label>Local LAN Zorin IP</label><input id="cfgLan" placeholder="192.168.1.100"></div>
          <div class="field"><label>Cloud Relay URL</label><input id="cfgUrl" placeholder="https://deck.example.com"></div>
          <div class="field"><label>Device ID</label><input id="cfgDev" placeholder="zorin-main"></div>
          <div class="field"><label>API Token (blank = keep)</label><input id="cfgTok" type="password" placeholder="Bearer token"></div>
          <div class="field"><label>Poll Interval (ms)</label><input id="cfgPoll" type="number" min="800" max="30000" value="2000"></div>
        </div>
        <div class="row"><span id="cfgMsg1" style="font-size:12px;color:var(--mut)"></span><button class="btn primary" onclick="saveConfig('cfgMsg1')">Save</button></div>
      </div>
    </details>

    <!-- Accordion 2: Display, Font & Hardware -->
    <details class="acc">
      <summary>
        <span>Display, Font &amp; Hardware</span>
        <span class="s-sub" id="accDispSub">100% · Tahoma Crisp</span>
        <span class="chev">&#9656;</span>
      </summary>
      <div class="acc-body">
        <div class="fgrid">
          <div class="field">
            <label>Brightness: <span id="bVal">100%</span></label>
            <input id="cfgBright" type="range" min="10" max="100" step="10" value="100" oninput="document.getElementById('bVal').textContent=this.value+'%'">
          </div>
          <div class="field">
            <label>Display Font (1-bit Pixel)</label>
            <select id="cfgFont">
              <option value="0">Tahoma Crisp</option>
              <option value="1">Monaco Pixel</option>
              <option value="2">Geneva Pixel</option>
              <option value="3">Classic Pixel 8x8</option>
            </select>
          </div>
          <div class="field">
            <label>Auto-Sleep</label>
            <select id="cfgSleep">
              <option value="5">5 Minutes</option>
              <option value="10">10 Minutes</option>
              <option value="30">30 Minutes</option>
              <option value="0">Never</option>
            </select>
          </div>
          <div class="field">
            <label>BLE Keyboard</label>
            <select id="cfgBle">
              <option value="0">OFF</option>
              <option value="1">ON</option>
            </select>
          </div>
          <div class="field"><label>3S Divider Scale (GPIO2)</label><input id="cfgBattSc" type="number" step="0.001" min="1" max="25" value="11.2820"></div>
        </div>
        <div class="row"><span id="cfgMsg2" style="font-size:12px;color:var(--mut)"></span><button class="btn primary" onclick="saveConfig('cfgMsg2')">Save</button></div>
      </div>
    </details>

    <!-- Accordion 3: Wi-Fi Network -->
    <details class="acc">
      <summary>
        <span>Wi-Fi Network &amp; Roaming</span>
        <span class="s-sub" id="accWifiSub">--</span>
        <span class="chev">&#9656;</span>
      </summary>
      <div class="acc-body">
        <div class="row">
          <span style="font-size:12px;color:var(--mut)">Scan nearby networks or connect manually</span>
          <button class="btn sm" onclick="scanWifi()">Scan Wi-Fi</button>
        </div>
        <div id="wList" style="display:flex;flex-wrap:wrap;gap:6px"></div>
        <div class="fgrid">
          <div class="field"><label>SSID</label><input id="wSsid" placeholder="Network name"></div>
          <div class="field"><label>Password (blank for saved/open)</label><input id="wPass" type="password" placeholder="Wi-Fi Password"></div>
        </div>
        <div class="row">
          <span id="wMsg" style="font-size:12px;color:var(--mut)"></span>
          <div style="display:flex;gap:8px">
            <button class="btn danger sm" onclick="clearWifi()">Forget All</button>
            <button class="btn primary sm" onclick="connectWifi()">Connect</button>
          </div>
        </div>
        <div style="border-top:1px solid rgba(255,255,255,.07);padding-top:10px">
          <div style="font-size:11.5px;color:var(--mut);margin-bottom:6px">Saved Profiles (Auto-Roaming up to 8)</div>
          <div id="wSaved"></div>
        </div>
      </div>
    </details>

    <!-- Accordion 4: Security & Password -->
    <details class="acc">
      <summary>
        <span>Security &amp; Dashboard Password</span>
        <span class="s-sub">Protected</span>
        <span class="chev">&#9656;</span>
      </summary>
      <div class="acc-body">
        <div class="fgrid">
          <div class="field"><label>New Dashboard Password</label><input id="cfgWebPass" type="password" placeholder="Leave blank to keep current"></div>
        </div>
        <div class="row"><span id="cfgMsg3" style="font-size:12px;color:var(--mut)"></span><button class="btn primary" onclick="saveConfig('cfgMsg3')">Update Password</button></div>
      </div>
    </details>

    <!-- Accordion 5: Firmware OTA -->
    <details class="acc">
      <summary>
        <span>Firmware OTA Update</span>
        <span class="s-sub" id="otaVer">v3.7.2</span>
        <span class="chev">&#9656;</span>
      </summary>
      <div class="acc-body">
        <div class="row">
          <input id="otaFile" type="file" accept=".bin" style="flex:1">
          <button class="btn primary" onclick="uploadOta()">Upload OTA</button>
        </div>
        <div id="otaMsg" style="font-size:12px;color:var(--mut)"></div>
      </div>
    </details>
  </section>
</main>

<script>
let cfgLoaded=false, lastSerLines=[], authed=false;
const HIST_KEY='zdeck_cmd_hist_v1';
function loadHist(){
  try{
    const arr=JSON.parse(localStorage.getItem(HIST_KEY)||'[]');
    const sel=document.getElementById('cmdHistSel');
    sel.innerHTML='<option value="">History ('+arr.length+'/20)...</option>'+arr.map(c=>`<option value="${c.replace(/"/g,'&quot;')}">${c}</option>`).join('');
  }catch(e){}
}
function pushHist(cmd){
  if(!cmd)return;
  try{
    let arr=JSON.parse(localStorage.getItem(HIST_KEY)||'[]').filter(x=>x!==cmd);
    arr.unshift(cmd);if(arr.length>20)arr=arr.slice(0,20);
    localStorage.setItem(HIST_KEY,JSON.stringify(arr));loadHist();
  }catch(e){}
}
function setTab(t){
  ['dash','ser','set'].forEach(k=>document.getElementById('pane-'+k).classList.toggle('on',t===k));
  document.getElementById('tabDash').classList.toggle('on',t==='dash');
  document.getElementById('tabSer').classList.toggle('on',t==='ser');
  document.getElementById('tabSet').classList.toggle('on',t==='set');
}
function showLogin(show){
  document.getElementById('loginOverlay').classList.toggle('show',show);
  if(show)setTimeout(()=>document.getElementById('loginPass').focus(),60);
}
async function doLogin(){
  const password=document.getElementById('loginPass').value;
  document.getElementById('loginErr').textContent='';
  const r=await fetch('/api/auth/login',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({password})});
  if(r.ok){authed=true;document.getElementById('loginPass').value='';showLogin(false);refresh();loadSavedWifi();}
  else{document.getElementById('loginErr').textContent='Wrong password.';}
}
async function doLogout(){await fetch('/api/auth/logout',{method:'POST'});authed=false;cfgLoaded=false;showLogin(true);}
async function clearCache(){
  const r=await fetch('/api/cache/clear',{method:'POST'});const j=await r.json();
  document.getElementById('cacheMsg').textContent=j.ok?('Cache cleared — DRAM free: '+Math.round(j.heap_int_free/1024)+' KB'):'Failed';
  refresh();
}
function escHtml(s){return s.replace(/&/g,'&amp;').replace(/</g,'&lt;').replace(/>/g,'&gt;');}
function renderSerial(){
  const f=(document.getElementById('serFilter').value||'').toLowerCase();
  const box=document.getElementById('uartLogBox');
  const filt=f?lastSerLines.filter(l=>l.toLowerCase().includes(f)):lastSerLines;
  if(!filt.length)return;
  box.innerHTML=filt.map(l=>{
    let cls='';
    if(l.includes('E (')||l.includes('ERROR')||l.includes('FAIL'))cls='ln-err';
    else if(l.includes('W (')||l.includes('WARN'))cls='ln-wrn';
    else if(l.startsWith('>'))cls='ln-tx';
    else if(l.includes('I (')||l.includes('[UART]'))cls='ln-ok';
    return `<div class="${cls}">${escHtml(l)}</div>`;
  }).join('');
  box.scrollTop=box.scrollHeight;
}
function copySerial(){navigator.clipboard&&navigator.clipboard.writeText(lastSerLines.join('\n'));}
function downloadSerial(){
  const b=new Blob([lastSerLines.join('\n')],{type:'text/plain'});
  const a=document.createElement('a');a.href=URL.createObjectURL(b);a.download='mission-deck-uart.txt';a.click();
}
async function uartCtrl(op){await fetch('/api/uart/ctrl',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({op})});refresh();}
async function setUartBaud(b){await fetch('/api/serial/baud',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({baud:Number(b)})});refresh();}
async function sendRawHex(hex){await fetch('/api/serial/send',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({raw_hex:hex})});setTimeout(refresh,150);}
async function sendUartTx(){
  const inp=document.getElementById('uartTxIn');const raw=inp.value;if(!raw)return;inp.value='';
  const lines=raw.split('\n');const delay=Math.max(0,Number(document.getElementById('txDelay').value)||0);
  for(let i=0;i<lines.length;i++){
    const l=lines[i];if(l.trim())pushHist(l.trim());
    await fetch('/api/serial/send',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({line:l})});
    if(i<lines.length-1&&delay>0)await new Promise(res=>setTimeout(res,delay));
  }
  refresh();
}
async function sendAct(agentId,source,approvalId,action){
  await fetch('/api/action',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({agent_id:agentId,source,approval_id:approvalId,action})});
  refresh();
}
async function saveConfig(msgId){
  const body={
    cloud_mode:document.getElementById('cfgMode').value==='cloud',
    term_mode:Number(document.getElementById('cfgTermMode').value)||0,
    flasher_ip:document.getElementById('cfgFlasherIp').value.trim(),
    lan_url:document.getElementById('cfgLan').value.trim(),
    relay_url:document.getElementById('cfgUrl').value.trim(),
    device_id:document.getElementById('cfgDev').value.trim(),
    api_token:document.getElementById('cfgTok').value,
    web_pass:document.getElementById('cfgWebPass').value,
    poll_ms:Number(document.getElementById('cfgPoll').value)||2000,
    brightness_pct:Number(document.getElementById('cfgBright').value)||100,
    ui_font:Number(document.getElementById('cfgFont').value)||0,
    batt_scale:Number(document.getElementById('cfgBattSc').value)||11.2820,
    sleep_min:Number(document.getElementById('cfgSleep').value)||0,
    ble_enabled:document.getElementById('cfgBle').value==='1'
  };
  const el=document.getElementById(msgId||'cfgMsg1');
  el.textContent='Saving...';
  const r=await fetch('/api/config',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(body)});
  const j=await r.json();
  el.textContent=j.ok?'Saved!':'Failed';
  document.getElementById('cfgTok').value='';
  document.getElementById('cfgWebPass').value='';
  refresh();
}
async function loadSavedWifi(){
  try{
    const r=await fetch('/api/wifi/saved');if(r.status===401)return;
    const j=await r.json();const list=j.saved||[];
    const box=document.getElementById('wSaved');
    if(!list.length){box.innerHTML='<span style="font-size:12px;color:var(--mut)">No saved networks.</span>';return;}
    box.innerHTML=list.map(n=>{
      const esc=n.ssid.replace(/\\/g,'\\\\').replace(/'/g,"\\'");
      return `<div class="list-row"><span><span class="dot ${n.active?'live':''}" style="display:inline-block;margin-right:8px"></span>${n.ssid}</span><span style="display:flex;gap:6px"><button type="button" class="btn sm" onclick="quickConnect('${esc}')">Connect</button><button type="button" class="btn danger sm" onclick="forgetOne('${esc}')">&#10005;</button></span></div>`;
    }).join('');
  }catch(e){}
}
async function quickConnect(ssid){document.getElementById('wSsid').value=ssid;document.getElementById('wPass').value='';await connectWifi();}
async function forgetOne(ssid){await fetch('/api/wifi/forget',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({ssid})});loadSavedWifi();refresh();}
async function scanWifi(){
  document.getElementById('wMsg').textContent='Scanning...';
  const r=await fetch('/api/wifi/scan');const j=await r.json();
  const nets=(j.networks||[]).sort((a,b)=>b.rssi-a.rssi);
  document.getElementById('wList').innerHTML=nets.map(n=>{
    const esc=n.ssid.replace(/\\/g,'\\\\').replace(/'/g,"\\'");
    return `<button type="button" class="btn sm" onclick="document.getElementById('wSsid').value='${esc}';document.getElementById('wPass').focus()">${n.ssid} (${n.rssi}dBm)</button>`;
  }).join('');
  document.getElementById('wMsg').textContent='Found '+nets.length+' networks.';
}
async function connectWifi(){
  const ssid=document.getElementById('wSsid').value.trim(),password=document.getElementById('wPass').value;
  document.getElementById('wMsg').textContent='Connecting...';
  const r=await fetch('/api/wifi/connect',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({ssid,password})});
  const j=await r.json();
  document.getElementById('wMsg').textContent=j.ok?('Connected: '+j.ip):('Error: '+j.error);
  loadSavedWifi();refresh();
}
async function clearWifi(){await fetch('/api/wifi/clear',{method:'POST'});loadSavedWifi();refresh();}
async function uploadOta(){
  const f=document.getElementById('otaFile').files[0];
  if(!f){document.getElementById('otaMsg').textContent='Choose firmware.bin first.';return;}
  document.getElementById('otaMsg').textContent='Uploading '+Math.round(f.size/1024)+' KB...';
  const r=await fetch('/api/ota/upload',{method:'POST',body:f});
  const j=await r.json();
  document.getElementById('otaMsg').textContent=j.ok?'OTA OK! Rebooting...':('Failed: '+(j.error||'err'));
}
async function refresh(){
  try{
    const r=await fetch('/api/state');
    if(r.status===401){authed=false;showLogin(true);return;}
    authed=true;showLogin(false);
    const d=await r.json();
    document.getElementById('dStatus').className='dot '+(d.connected?'live':'err');
    document.getElementById('pHost').textContent=d.system.hostname||'Mission Deck';
    document.getElementById('pMode').textContent=d.connected?(d.config.cloud_mode?'Cloud Live':'LAN Live'):'Offline';
    if(d.fw_version){document.getElementById('pVer').textContent=d.fw_version;document.getElementById('otaVer').textContent=d.fw_version;}
    document.getElementById('pMimo').textContent=d.mimo.display_connected?(d.mimo.touch_connected?'Display + Touch':'Display Only'):'Headless';
    if(d.battery){
      if(d.battery.esp_temp_valid)document.getElementById('pEspT').textContent='ESP '+Number(d.battery.esp_temp_c).toFixed(1)+'C';
      document.getElementById('pBatt').textContent=d.battery.present?(d.battery.percent+'%'):'--';
      document.getElementById('pQuick').textContent=(d.battery.present?('3S '+d.battery.percent+'% · '):'')+(d.wifi.sta_connected?d.wifi.sta_ip:d.wifi.ap_ip);
    }
    if(d.health){
      const kb=Math.round(d.health.heap_int_free/1024);
      document.getElementById('pDram').textContent='DRAM '+kb+' KB';
      document.getElementById('hInt').textContent=kb+' KB';
      document.getElementById('hMin').textContent=Math.round(d.health.min_free_heap/1024)+' KB';
      document.getElementById('hPs').textContent=Math.round(d.health.psram_free/1024)+' KB';
      document.getElementById('hUp').textContent=Math.floor((d.health.uptime_s||0)/60)+'m · '+(d.health.reset_reason||'-');
    }
    document.getElementById('accWifiSub').textContent=d.wifi.sta_connected?(d.wifi.sta_ssid+' ('+d.wifi.sta_ip+')'):'AP Only';
    document.getElementById('accSrvSub').textContent=(d.config.cloud_mode?'Cloud':'LAN')+' · '+(d.config.term_mode===1?'Zorin PTY':'Flasher');
    const fnames=['Tahoma Crisp','Monaco Pixel','Geneva Pixel','Classic 8x8'];
    document.getElementById('accDispSub').textContent=(d.config.brightness_pct||100)+'% · '+(fnames[d.config.ui_font||0]||'Pixel');

    if(!cfgLoaded && d.config){
      cfgLoaded=true;
      document.getElementById('cfgMode').value=d.config.cloud_mode?'cloud':'lan';
      document.getElementById('cfgTermMode').value=String(d.config.term_mode||0);
      document.getElementById('cfgFlasherIp').value=d.config.flasher_ip||'';
      document.getElementById('cfgLan').value=d.config.lan_url||'';
      document.getElementById('cfgUrl').value=d.config.relay_url||'';
      document.getElementById('cfgDev').value=d.config.device_id||'zorin-main';
      document.getElementById('cfgPoll').value=d.config.poll_ms||2000;
      const bp=d.config.brightness_pct||100;
      document.getElementById('cfgBright').value=bp;document.getElementById('bVal').textContent=bp+'%';
      document.getElementById('cfgFont').value=String(d.config.ui_font||0);
      if(d.config.batt_scale)document.getElementById('cfgBattSc').value=Number(d.config.batt_scale).toFixed(4);
      document.getElementById('cfgSleep').value=String(d.config.sleep_min!==undefined?d.config.sleep_min:10);
      document.getElementById('cfgBle').value=d.config.ble_enabled?'1':'0';
    }

    document.getElementById('clockStr').textContent=(d.system.clock||'--:--')+(d.system.date?' · '+d.system.date:'');
    document.getElementById('sCpu').textContent=Math.round(d.system.cpu_pct||0)+'%';
    document.getElementById('sRam').textContent=Math.round(d.system.ram_pct||0)+'%';
    document.getElementById('sTemp').textContent=Math.round(d.system.cpu_temp||0)+'C';
    document.getElementById('sDisk').textContent='Disk '+(d.system.disk_pct||0).toFixed(0)+'%';
    document.getElementById('sUp').textContent='Up '+(d.system.uptime||'--');

    document.getElementById('svcCnt').textContent=d.services.length;
    document.getElementById('svcList').innerHTML=d.services.length?d.services.map(s=>
      `<div class="list-row"><span><span class="dot ${s.active?'live':'err'}" style="display:inline-block;margin-right:8px"></span>${s.name}</span><span style="color:var(--mut)">${s.status}</span></div>`
    ).join(''):'No services.';

    document.getElementById('schedList').innerHTML=d.schedule.length?d.schedule.map(s=>
      `<div class="list-row"><span style="color:${s.highlight?'var(--orange)':'var(--txt)'}"><b>${s.time}</b> &nbsp;${s.title}</span><span class="badge">${s.tag||''}</span></div>`
    ).join(''):'';

    document.getElementById('agCnt').textContent=d.agents.length;
    const waiting=d.agents.find(a=>a.state==='WAITING_APPROVAL');
    document.getElementById('alertHost').innerHTML=waiting?`
      <div class="glass card" style="border-color:rgba(255,159,10,.65);background:rgba(255,159,10,.10)">
        <div class="row" style="margin-bottom:8px"><strong style="color:var(--orange)">APPROVAL REQUIRED · ${waiting.source}</strong><span class="badge warn">${waiting.model||''}</span></div>
        <div style="font-size:13.5px;margin-bottom:6px"><b>${waiting.prompt_title||waiting.title}</b></div>
        <div style="font-family:var(--mono);font-size:12px;color:#ffe58f;margin-bottom:12px">${waiting.prompt_detail||waiting.focus||''}</div>
        <div class="row"><div style="display:flex;gap:8px"><button class="btn on" onclick="sendAct('${waiting.id}','${waiting.source}','${waiting.approval_id}','approve')">Approve</button><button class="btn danger" onclick="sendAct('${waiting.id}','${waiting.source}','${waiting.approval_id}','reject')">Reject</button><button class="btn warn" onclick="sendAct('${waiting.id}','${waiting.source}','${waiting.approval_id}','stop')">Stop</button></div></div>
      </div>`:'';

    document.getElementById('agentList').innerHTML=d.agents.length?d.agents.map(a=>`
      <div class="agent ${a.state==='WAITING_APPROVAL'?'wait':''}">
        <div class="row"><div><b>${a.source}</b> · ${a.title}</div><span class="badge ${a.state==='RUNNING'||a.state==='DONE'?'on':(a.state==='WAITING_APPROVAL'?'warn':'')}">${a.state}</span></div>
        <div style="font-size:12px;color:var(--mut);margin-top:4px">${a.focus||'-'}</div>
      </div>`).join(''):'No active agents.';

    const logs=d.logs||[];
    document.getElementById('logCnt').textContent=logs.length+' entries';
    document.getElementById('logBox').textContent=logs.join('\n');

    if(d.remote_term){
      const rt=d.remote_term;
      document.getElementById('rtSummary').textContent=rt.connected?('Connected ('+rt.target+')'):(rt.state_msg||'Idle');
      document.getElementById('rtMode').textContent=rt.mode===1?'Zorin Shell (WS/WSS)':'Flasher Box TCP :2323';
      document.getElementById('rtTarget').textContent=rt.target||'--';
      document.getElementById('rtState').textContent=rt.state_msg||'Idle';
    }
    if(d.uart){
      const u=d.uart;
      const ub=document.getElementById('uUartBadge');
      ub.textContent=u.connected?(u.chip+' OK'):'IDLE';
      ub.className='badge '+(u.connected?'on':'');
      document.getElementById('uChipInfo').textContent=(u.connected?(u.chip+' ('+u.vidpid+')'):'No USB-UART')+' · TCP :2323';
      document.getElementById('uBytes').textContent=(u.rx_bytes||0)+' / '+(u.tx_bytes||0)+' B';
      const pb=document.getElementById('btnUartPause');
      pb.textContent=u.paused?'Paused':'Pause';
      pb.className='btn sm'+(u.paused?' warn':'');
      if(Array.isArray(u.lines)&&u.lines.length){lastSerLines=u.lines;renderSerial();}
    }
  }catch(e){}
}
loadHist();
refresh();
loadSavedWifi();
setInterval(()=>{if(authed)refresh();},1500);
</script>
</body>
</html>)HTML";
