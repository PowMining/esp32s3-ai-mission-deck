#pragma once

static const char WEB_UI_HTML[] = R"HTML(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1,viewport-fit=cover">
<title>Mission Deck · OS 27</title>
<style>
:root{
  color-scheme:dark;
  --sans:-apple-system,BlinkMacSystemFont,"SF Pro Display","SF Pro Text","Helvetica Neue",sans-serif;
  --mono:"SF Mono",ui-monospace,SFMono-Regular,Menlo,Consolas,monospace;
  --bg:#06070a;
  --glass:rgba(28,30,36,.62);
  --bd:rgba(255,255,255,.10);
  --bd-hi:rgba(255,255,255,.20);
  --txt:#f5f6f8;--mut:#9498a4;--dim:#636773;
  --blue:#0a84ff;--green:#30d158;--orange:#ff9f0a;--red:#ff453a;
  --nav-h:58px;
}
*{box-sizing:border-box;-webkit-tap-highlight-color:transparent}
html,body{margin:0;padding:0;min-height:100vh;font-family:var(--sans);color:var(--txt);background:var(--bg);-webkit-font-smoothing:antialiased}
body{padding-top:calc(var(--nav-h) + env(safe-area-inset-top) + 12px);padding-bottom:32px}
body::before{
  content:"";position:fixed;inset:0;z-index:-1;pointer-events:none;
  background:
    radial-gradient(60% 45% at 15% 0%,rgba(10,132,255,.16),transparent 65%),
    radial-gradient(50% 40% at 88% 5%,rgba(48,209,88,.09),transparent 65%),
    radial-gradient(60% 50% at 50% 100%,rgba(94,92,230,.10),transparent 70%);
}
.glass{
  background:var(--glass);
  backdrop-filter:blur(32px) saturate(185%);
  -webkit-backdrop-filter:blur(32px) saturate(185%);
  border:1px solid var(--bd);
  box-shadow:inset 0 1px 0 rgba(255,255,255,.13),0 10px 30px rgba(0,0,0,.35);
  border-radius:18px;
}

/* Fixed OS 27 Top Bar — stays pinned on Mac & iPad Air 4 when scrolling/typing */
.topbar{
  position:fixed;top:0;left:0;right:0;z-index:50;
  padding:calc(8px + env(safe-area-inset-top)) 16px 8px;
  background:rgba(12,13,18,.78);
  backdrop-filter:blur(36px) saturate(200%);
  -webkit-backdrop-filter:blur(36px) saturate(200%);
  border-bottom:1px solid rgba(255,255,255,.10);
}
.nav-in{
  max-width:960px;margin:0 auto;height:40px;
  display:flex;align-items:center;justify-content:space-between;gap:10px;flex-wrap:nowrap;
}
.brand{display:flex;align-items:center;gap:8px;font-weight:600;font-size:14px;white-space:nowrap;min-width:0}
.dot{width:8px;height:8px;border-radius:50%;background:var(--dim);flex-shrink:0}
.dot.live{background:var(--green);box-shadow:0 0 8px var(--green)}
.dot.err{background:var(--red)}
.ver{font-size:10.5px;font-weight:600;color:var(--mut);font-family:var(--mono);padding:2px 7px;border-radius:999px;background:rgba(255,255,255,.07)}
.seg{display:inline-flex;background:rgba(255,255,255,.06);padding:3px;border-radius:999px;border:1px solid rgba(255,255,255,.09);flex-shrink:0}
.seg button{border:0;background:transparent;color:var(--mut);padding:5px 14px;border-radius:999px;font-size:12.5px;font-weight:600;cursor:pointer;transition:.15s;white-space:nowrap}
.seg button.on{background:rgba(255,255,255,.16);color:#fff;box-shadow:inset 0 1px 0 rgba(255,255,255,.2)}
.nav-r{display:flex;align-items:center;gap:7px;flex-shrink:0}
.chip{display:inline-flex;align-items:center;gap:5px;padding:4px 9px;border-radius:999px;font-size:11px;font-weight:600;color:var(--mut);background:rgba(255,255,255,.06);border:1px solid rgba(255,255,255,.08);font-variant-numeric:tabular-nums;white-space:nowrap}

main{max-width:960px;margin:0 auto;padding:0 16px;display:grid;gap:12px}
.pane{display:none}.pane.on{display:grid;gap:12px}
.grid2{display:grid;grid-template-columns:1fr 1fr;gap:12px}
.card{padding:15px}
.card-hd{display:flex;justify-content:space-between;align-items:center;gap:8px;margin-bottom:11px}
.card-hd h2{margin:0;font-size:11.5px;font-weight:700;text-transform:uppercase;letter-spacing:.07em;color:var(--mut)}
.row{display:flex;justify-content:space-between;align-items:center;gap:8px;flex-wrap:wrap}

.kpi-grid{display:grid;grid-template-columns:repeat(5,1fr);gap:8px}
.kpi{background:rgba(0,0,0,.32);border:1px solid rgba(255,255,255,.07);border-radius:13px;padding:10px 11px}
.kpi .k{font-size:10px;font-weight:600;color:var(--mut);letter-spacing:.04em;text-transform:uppercase}
.kpi .v{font-size:18px;font-weight:700;font-family:var(--mono);font-variant-numeric:tabular-nums;margin-top:3px}
.kpi .sub{font-size:10.5px;color:var(--dim);margin-top:2px;white-space:nowrap;overflow:hidden;text-overflow:ellipsis}

.list-row{display:flex;justify-content:space-between;align-items:center;gap:8px;padding:7px 0;border-bottom:1px solid rgba(255,255,255,.06);font-size:12.5px}
.list-row:last-child{border-bottom:0;padding-bottom:0}
.badge{padding:2px 8px;border-radius:999px;font-size:10.5px;font-weight:600;font-family:var(--mono);background:rgba(255,255,255,.08);color:var(--mut);white-space:nowrap}
.badge.on{background:rgba(48,209,88,.18);color:var(--green)}
.badge.warn{background:rgba(255,159,10,.20);color:var(--orange)}
.badge.err{background:rgba(255,69,58,.18);color:var(--red)}

/* Strict Apple Button System: Neutral Glass = Action/OFF, Green = ON, Blue = Primary CTA */
.btn{
  border:1px solid rgba(255,255,255,.12);background:rgba(255,255,255,.08);
  color:var(--txt);height:32px;padding:0 12px;border-radius:999px;
  font-size:12px;font-weight:600;cursor:pointer;display:inline-flex;align-items:center;justify-content:center;gap:5px;transition:.15s;white-space:nowrap;
}
.btn:hover{background:rgba(255,255,255,.15);border-color:var(--bd-hi)}
.btn.sm{height:28px;padding:0 10px;font-size:11.5px}
.btn.primary{background:var(--blue);border-color:var(--blue);color:#fff}
.btn.on{background:rgba(48,209,88,.18);border-color:rgba(48,209,88,.55);color:var(--green)}
.btn.warn{background:rgba(255,159,10,.18);border-color:rgba(255,159,10,.55);color:var(--orange)}
.btn.danger{background:rgba(255,69,58,.16);border-color:rgba(255,69,58,.45);color:var(--red)}

/* Compact Controls tuned for Mac & iPad Air 4 */
.fgrid{display:grid;grid-template-columns:repeat(auto-fit,minmax(200px,1fr));gap:10px}
.field{display:grid;gap:4px}
.field label{font-size:11px;color:var(--mut);font-weight:600}
input,select,textarea{
  background:rgba(0,0,0,.40);border:1px solid rgba(255,255,255,.11);color:var(--txt);
  height:34px;padding:0 10px;border-radius:10px;font-size:12.5px;width:100%;font-family:var(--sans);outline:none;transition:.15s;
}
input[type=range]{height:28px;padding:0;background:transparent;border:0}
input[type=file]{padding:5px 8px;height:34px;font-size:12px}
input:focus,select:focus,textarea:focus{border-color:var(--blue);box-shadow:0 0 0 2px rgba(10,132,255,.22)}
textarea{height:auto;padding:7px 10px;font-family:var(--mono);font-size:12px;resize:vertical}

/* Collapsible Settings Accordions */
details.acc{
  background:var(--glass);backdrop-filter:blur(32px) saturate(185%);-webkit-backdrop-filter:blur(32px) saturate(185%);
  border:1px solid var(--bd);box-shadow:inset 0 1px 0 rgba(255,255,255,.12);border-radius:16px;overflow:hidden;
}
details.acc summary{
  list-style:none;cursor:pointer;padding:13px 16px;display:flex;align-items:center;justify-content:space-between;gap:10px;
  font-size:13.5px;font-weight:600;user-select:none;
}
details.acc summary::-webkit-details-marker{display:none}
details.acc summary .s-sub{font-size:11.5px;color:var(--mut);font-weight:500;margin-left:auto;margin-right:6px}
details.acc summary .chev{color:var(--mut);font-size:11px;transition:transform .2s}
details.acc[open] summary .chev{transform:rotate(90deg);color:var(--txt)}
details.acc[open] summary{border-bottom:1px solid rgba(255,255,255,.07)}
.acc-body{padding:14px 16px;display:grid;gap:10px}

/* Terminal */
.term{
  background:#050608;border:1px solid rgba(255,255,255,.10);border-radius:14px;
  padding:10px 12px;font-family:var(--mono);font-size:12px;line-height:1.45;
  color:#d6d8e0;overflow:auto;white-space:pre-wrap;height:calc(100vh - 280px);min-height:220px;max-height:460px;
}
.ln-err{color:#ff6961}.ln-wrn{color:#ffd60a}.ln-ok{color:#30d158}.ln-tx{color:#64d2ff}
.qkeys{display:flex;flex-wrap:wrap;gap:5px;align-items:center}
.cmd-bar{display:flex;gap:7px;align-items:center}
.cmd-bar input{flex:1;height:36px;font-family:var(--mono);font-size:12.5px}

.agent{background:rgba(0,0,0,.28);border:1px solid rgba(255,255,255,.08);border-radius:13px;padding:10px 12px;margin-bottom:7px}
.agent.wait{border-color:rgba(255,159,10,.65);background:rgba(255,159,10,.08)}

#loginOverlay{
  position:fixed;inset:0;z-index:99;display:none;align-items:center;justify-content:center;padding:20px;
  background:rgba(4,5,8,.80);backdrop-filter:blur(42px);-webkit-backdrop-filter:blur(42px);
}
#loginOverlay.show{display:flex}
.login-card{width:100%;max-width:320px;padding:26px 22px;text-align:center}

@media (max-width:780px){
  .kpi-grid{grid-template-columns:repeat(3,1fr)}
  .grid2{grid-template-columns:1fr}
  .chip.hide-sm,.ver{display:none}
  .seg button{padding:5px 11px;font-size:12px}
}
</style>
</head>
<body>

<div id="loginOverlay">
  <div class="glass login-card">
    <div style="font-size:18px;font-weight:700;margin-bottom:4px">Mission Deck</div>
    <div style="font-size:12px;color:var(--mut);margin-bottom:16px">Enter password to unlock</div>
    <input id="loginPass" type="password" placeholder="Password" style="text-align:center;margin-bottom:10px;height:36px" onkeydown="if(event.key==='Enter')doLogin()">
    <button class="btn primary" style="width:100%;height:36px" onclick="doLogin()">Unlock</button>
    <div id="loginErr" style="font-size:11.5px;color:var(--red);margin-top:8px;min-height:15px"></div>
  </div>
</div>

<header class="topbar">
  <div class="nav-in">
    <div class="brand">
      <span class="dot" id="dStatus"></span>
      <span id="pHost">Mission Deck</span>
      <span class="ver" id="pVer">v3.9.0</span>
    </div>
    <div class="seg">
      <button class="on" id="tabDash" onclick="setTab('dash')">Overview</button>
      <button id="tabSer" onclick="setTab('ser')">Terminal</button>
      <button id="tabSet" onclick="setTab('set')">Settings</button>
    </div>
    <div class="nav-r">
      <span class="chip hide-sm" id="pQuick">--</span>
      <button class="btn sm" onclick="doLogout()">Lock</button>
    </div>
  </div>
</header>

<main>
  <!-- TAB 1: OVERVIEW -->
  <section class="pane on" id="pane-dash">
    <div id="alertHost"></div>

    <div class="glass card">
      <div class="card-hd">
        <h2>System &amp; Hardware</h2>
        <span style="font-size:11.5px;color:var(--mut);font-family:var(--mono)" id="clockStr">--:--</span>
      </div>
      <div class="kpi-grid">
        <div class="kpi"><div class="k">CPU</div><div class="v" id="sCpu">--%</div><div class="sub" id="sUp">Up --</div></div>
        <div class="kpi"><div class="k">Memory</div><div class="v" id="sRam">--%</div><div class="sub" id="sDisk">Disk --</div></div>
        <div class="kpi"><div class="k">Server</div><div class="v" id="sTemp">--C</div><div class="sub" id="pMode">Offline</div></div>
        <div class="kpi"><div class="k">3S / ESP</div><div class="v" id="pBatt">--</div><div class="sub" id="pEspT">ESP --C</div></div>
        <div class="kpi"><div class="k">Mimo</div><div class="v" id="pMimo" style="font-size:14.5px">--</div><div class="sub" id="pDram">DRAM --</div></div>
      </div>
    </div>

    <div class="grid2">
      <div class="glass card">
        <div class="card-hd"><h2>AI Agents</h2><span class="badge" id="agCnt">0</span></div>
        <div id="agentList" style="color:var(--mut);font-size:12.5px">No active agents.</div>
      </div>
      <div class="glass card">
        <div class="card-hd"><h2>Services &amp; Schedule</h2><span class="badge" id="svcCnt">0</span></div>
        <div id="svcList" style="color:var(--mut);font-size:12.5px">Loading...</div>
        <div style="height:8px"></div>
        <div id="schedList" style="color:var(--mut);font-size:12px"></div>
      </div>
    </div>

    <details class="acc">
      <summary><span>Activity Log</span><span class="s-sub" id="logCnt">0</span><span class="chev">&#9656;</span></summary>
      <div class="acc-body"><div class="term" id="logBox" style="height:150px;min-height:110px">...</div></div>
    </details>
  </section>

  <!-- TAB 2: DIRECT USB-UART SERIAL MONITOR PRO -->
  <section class="pane" id="pane-ser">
    <div class="glass card" style="display:grid;gap:9px">
      <div class="row">
        <div style="display:flex;align-items:center;gap:7px;flex-wrap:wrap">
          <span class="badge" id="uUartBadge">USB OTG IDLE</span>
          <span style="font-size:12px;color:var(--mut)" id="uChipInfo">Direct USB-UART (Unplug Mimo &amp; plug UART into OTG)</span>
          <span class="chip" id="uBytes">0 / 0 B</span>
        </div>
        <div style="display:flex;gap:5px;flex-wrap:wrap;align-items:center">
          <select id="uBaudSel" onchange="setUartBaud(this.value)" style="width:auto;height:28px;padding:0 8px;border-radius:999px;font-size:11.5px">
            <option value="9600">9600</option>
            <option value="19200">19200</option>
            <option value="38400">38400</option>
            <option value="57600">57600</option>
            <option value="115200" selected>115200</option>
            <option value="230400">230400</option>
            <option value="460800">460800</option>
            <option value="921600">921600</option>
          </select>
          <input id="serFilter" placeholder="Filter..." style="width:120px;height:28px;border-radius:999px;font-size:11.5px" oninput="renderSerial()">
          <button class="btn sm" id="btnUartPause" onclick="uartCtrl('pause')">Pause</button>
          <button class="btn sm" onclick="clearSerial()">Clear</button>
          <button class="btn sm" onclick="pulseReset()" title="DTR/RTS Reset">Reset</button>
          <button class="btn sm" onclick="copySerial()">Copy</button>
          <button class="btn sm" onclick="downloadSerial()">.txt</button>
        </div>
      </div>

      <div class="term" id="uartLogBox">Direct USB-UART ready (CP210x / CH340 / FTDI / PL2303 / USB-CDC)...</div>

      <div class="qkeys">
        <button class="btn sm" onclick="sendRawHex('03')">^C</button>
        <button class="btn sm" onclick="sendRawHex('04')">^D</button>
        <button class="btn sm" onclick="sendRawHex('1A')">^Z</button>
        <button class="btn sm" onclick="sendRawHex('0C')">^L</button>
        <button class="btn sm" onclick="sendRawHex('0F')">^O</button>
        <button class="btn sm" onclick="sendRawHex('18')">^X</button>
        <button class="btn sm" onclick="sendRawHex('09')">Tab</button>
        <button class="btn sm" onclick="sendRawHex('1B')">Esc</button>
        <button class="btn sm" onclick="sendRawHex('1B5B41')">&#8593;</button>
        <button class="btn sm" onclick="sendRawHex('1B5B42')">&#8595;</button>
        <button class="btn sm" onclick="sendRawHex('0D')">Enter</button>
        <select id="macroSel" onchange="if(this.value){sendMacro(this.value);this.value='';}" style="width:auto;max-width:140px;height:28px;padding:0 8px;border-radius:999px;font-size:11.5px">
          <option value="">Macros...</option>
        </select>
        <select id="cmdHistSel" onchange="if(this.value){setCmdVal(this.value);this.value='';}" style="width:auto;max-width:150px;height:28px;padding:0 8px;border-radius:999px;font-size:11.5px">
          <option value="">History</option>
        </select>
        <button class="btn sm" id="btnMulti" onclick="toggleMulti()">Multi</button>
      </div>

      <div class="cmd-bar" id="singleBar">
        <input id="uartTxIn" placeholder="Send UART command (Enter)..." onkeydown="if(event.key==='Enter')sendUartTx()">
        <button class="btn primary" onclick="sendUartTx()">Send</button>
      </div>
      <div id="multiBar" style="display:none;gap:7px">
        <textarea id="uartTxMulti" rows="3" placeholder="Multi-line batch commands..."></textarea>
        <div class="row">
          <span style="font-size:11.5px;color:var(--mut)">Delay (ms) <input id="txDelay" type="number" min="0" max="5000" value="80" style="width:68px;height:28px;display:inline-block;margin-left:4px"></span>
          <button class="btn primary sm" onclick="sendUartTx()">Send Batch</button>
        </div>
      </div>
    </div>

    <details class="acc" id="rtAcc" style="display:none">
      <summary><span>Mimo Remote Terminal (Display Plugged)</span><span class="s-sub" id="rtSummary">Idle</span><span class="chev">&#9656;</span></summary>
      <div class="acc-body">
        <div class="list-row"><span>Mode</span><b id="rtMode">--</b></div>
        <div class="list-row"><span>Target</span><span id="rtTarget" style="font-family:var(--mono)">--</span></div>
        <div class="list-row"><span>State</span><span id="rtState" style="color:var(--mut)">--</span></div>
      </div>
    </details>
  </section>

  <!-- TAB 3: SETTINGS (COLLAPSIBLE ACCORDIONS) -->
  <section class="pane" id="pane-set">
    <div class="glass card">
      <div class="card-hd">
        <h2>Box Health &amp; Memory Guard</h2>
        <button class="btn sm" onclick="clearCache()">Clear Cache</button>
      </div>
      <div class="kpi-grid" style="grid-template-columns:repeat(4,1fr)">
        <div class="kpi"><div class="k">DRAM Free</div><div class="v" id="hInt">-- KB</div></div>
        <div class="kpi"><div class="k">Min Heap</div><div class="v" id="hMin">-- KB</div></div>
        <div class="kpi"><div class="k">PSRAM</div><div class="v" id="hPs">-- KB</div></div>
        <div class="kpi"><div class="k">Uptime</div><div class="v" id="hUp" style="font-size:14px">--</div></div>
      </div>
      <div id="cacheMsg" style="font-size:11px;color:var(--mut);margin-top:8px">Auto-Clean Watchdog (&lt;14 KB &amp; 15m) · BOOT: Click=Tab · 5s=Web · 10s=AP</div>
    </div>

    <details class="acc">
      <summary><span>Server &amp; Remote Terminal</span><span class="s-sub" id="accSrvSub">--</span><span class="chev">&#9656;</span></summary>
      <div class="acc-body">
        <div class="fgrid">
          <div class="field"><label>Zorin Mode</label><select id="cfgMode"><option value="lan">Local LAN Direct</option><option value="cloud">Cloudflare Relay (HTTPS)</option></select></div>
          <div class="field"><label>Mimo Term Mode</label><select id="cfgTermMode"><option value="0">Flasher Box (TCP :2323)</option><option value="1">Zorin Shell (PTY / SSH)</option></select></div>
          <div class="field"><label>Flasher Box IP (:2323)</label><input id="cfgFlasherIp" placeholder="e.g. 192.168.8.155"></div>
          <div class="field"><label>Local LAN Zorin IP</label><input id="cfgLan" placeholder="192.168.1.100"></div>
          <div class="field"><label>Cloud Relay URL</label><input id="cfgUrl" placeholder="https://deck.example.com"></div>
          <div class="field"><label>Device ID</label><input id="cfgDev" placeholder="zorin-main"></div>
          <div class="field"><label>API Token (blank = keep)</label><input id="cfgTok" type="password" placeholder="Bearer token"></div>
          <div class="field"><label>Poll Interval (ms)</label><input id="cfgPoll" type="number" min="800" max="30000" value="2000"></div>
        </div>
        <div class="row"><span id="cfgMsg1" style="font-size:11.5px;color:var(--mut)"></span><button class="btn primary sm" onclick="saveConfig('cfgMsg1')">Save</button></div>
      </div>
    </details>

    <details class="acc">
      <summary><span>Display, Font &amp; Hardware</span><span class="s-sub" id="accDispSub">--</span><span class="chev">&#9656;</span></summary>
      <div class="acc-body">
        <div class="fgrid">
          <div class="field"><label>Brightness: <span id="bVal">100%</span></label><input id="cfgBright" type="range" min="10" max="100" step="10" value="100" oninput="document.getElementById('bVal').textContent=this.value+'%'"></div>
          <div class="field"><label>Display Font</label><select id="cfgFont"><option value="0">Tahoma Crisp</option><option value="1">Monaco Pixel</option><option value="2">Geneva Pixel</option><option value="3">Classic 8x8</option></select></div>
          <div class="field"><label>Auto-Sleep</label><select id="cfgSleep"><option value="5">5 Min</option><option value="10">10 Min</option><option value="30">30 Min</option><option value="0">Never</option></select></div>
          <div class="field"><label>BLE Keyboard</label><select id="cfgBle"><option value="0">OFF</option><option value="1">ON</option></select></div>
          <div class="field"><label>3S Divider Scale (GPIO2)</label><input id="cfgBattSc" type="number" step="0.001" min="1" max="25" value="11.2820"></div>
        </div>
        <div class="row"><span id="cfgMsg2" style="font-size:11.5px;color:var(--mut)"></span><button class="btn primary sm" onclick="saveConfig('cfgMsg2')">Save</button></div>
      </div>
    </details>

    <details class="acc">
      <summary><span>Wi-Fi Network &amp; Roaming</span><span class="s-sub" id="accWifiSub">--</span><span class="chev">&#9656;</span></summary>
      <div class="acc-body">
        <div class="row"><span style="font-size:11.5px;color:var(--mut)">Scan nearby networks</span><button class="btn sm" onclick="scanWifi()">Scan</button></div>
        <div id="wList" style="display:flex;flex-wrap:wrap;gap:5px"></div>
        <div class="fgrid">
          <div class="field"><label>SSID</label><input id="wSsid" placeholder="Network name"></div>
          <div class="field"><label>Password</label><input id="wPass" type="password" placeholder="Blank for saved/open"></div>
        </div>
        <div class="row">
          <span id="wMsg" style="font-size:11.5px;color:var(--mut)"></span>
          <div style="display:flex;gap:6px"><button class="btn danger sm" onclick="clearWifi()">Forget All</button><button class="btn primary sm" onclick="connectWifi()">Connect</button></div>
        </div>
        <div style="border-top:1px solid rgba(255,255,255,.07);padding-top:8px"><div id="wSaved"></div></div>
      </div>
    </details>

    <details class="acc">
      <summary><span>Security &amp; Password</span><span class="s-sub">Protected</span><span class="chev">&#9656;</span></summary>
      <div class="acc-body">
        <div class="fgrid"><div class="field"><label>New Dashboard Password</label><input id="cfgWebPass" type="password" placeholder="Leave blank to keep"></div></div>
        <div class="row"><span id="cfgMsg3" style="font-size:11.5px;color:var(--mut)"></span><button class="btn primary sm" onclick="saveConfig('cfgMsg3')">Update</button></div>
      </div>
    </details>

    <details class="acc">
      <summary><span>Firmware OTA Update</span><span class="s-sub" id="otaVer">v3.9.0</span><span class="chev">&#9656;</span></summary>
      <div class="acc-body">
        <div class="row"><input id="otaFile" type="file" accept=".bin" style="flex:1"><button class="btn primary sm" onclick="uploadOta()">Upload OTA</button></div>
        <div id="otaMsg" style="font-size:11.5px;color:var(--mut)"></div>
      </div>
    </details>
  </section>
</main>

<script>
let cfgLoaded=false, lastSerLog='', lastSerSeq=-1, curTab='dash', authed=false, multiMode=false;
const HIST_KEY='zdeck_cmd_hist_v1';
const MACROS=[
  {n:'Check IP',c:'ip a || ifconfig'},
  {n:'Sys Info',c:'uname -a && uptime && free -m'},
  {n:'OpenWrt WiFi',c:'uci show wireless'},
  {n:'AT Check',c:'AT'}
];
function initMacros(){
  const sel=document.getElementById('macroSel');
  sel.innerHTML='<option value="">Macros...</option>'+MACROS.map(m=>`<option value="${m.c.replace(/"/g,'&quot;')}">${m.n}</option>`).join('');
}
async function sendMacro(cmd){
  pushHist(cmd);
  await fetch('/api/serial/send',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({text:cmd,newline:true,delay_ms:80})});
  setTimeout(pollSerial,120);
}
function toggleMulti(){
  multiMode=!multiMode;
  document.getElementById('singleBar').style.display=multiMode?'none':'flex';
  document.getElementById('multiBar').style.display=multiMode?'grid':'none';
  document.getElementById('btnMulti').className='btn sm'+(multiMode?' on':'');
}
function setCmdVal(v){
  if(multiMode)document.getElementById('uartTxMulti').value=v;
  else document.getElementById('uartTxIn').value=v;
}
function loadHist(){
  try{
    const arr=JSON.parse(localStorage.getItem(HIST_KEY)||'[]');
    const sel=document.getElementById('cmdHistSel');
    sel.innerHTML='<option value="">History ('+arr.length+'/20)</option>'+arr.map(c=>`<option value="${c.replace(/"/g,'&quot;')}">${c}</option>`).join('');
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
  curTab=t;
  ['dash','ser','set'].forEach(k=>document.getElementById('pane-'+k).classList.toggle('on',t===k));
  document.getElementById('tabDash').classList.toggle('on',t==='dash');
  document.getElementById('tabSer').classList.toggle('on',t==='ser');
  document.getElementById('tabSet').classList.toggle('on',t==='set');
  window.scrollTo({top:0,behavior:'instant'});
  if(t==='ser'&&authed)pollSerial();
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
  if(!lastSerLog)return;
  const lines=lastSerLog.split('\n');
  const filt=f?lines.filter(l=>l.toLowerCase().includes(f)):lines;
  const atBot=(box.scrollHeight-box.scrollTop-box.clientHeight)<40;
  box.innerHTML=filt.map(l=>{
    let cls='';
    if(l.includes('E (')||l.includes('ERROR')||l.includes('FAIL')||l.includes('error '))cls='ln-err';
    else if(l.includes('W (')||l.includes('WARN'))cls='ln-wrn';
    else if(l.startsWith('>'))cls='ln-tx';
    else if(l.includes('I (')||l.includes('[UART]'))cls='ln-ok';
    return `<div class="${cls}">${escHtml(l)}</div>`;
  }).join('');
  if(atBot)box.scrollTop=box.scrollHeight;
}
function copySerial(){navigator.clipboard&&navigator.clipboard.writeText(lastSerLog);}
function downloadSerial(){
  const b=new Blob([lastSerLog],{type:'text/plain'});
  const a=document.createElement('a');a.href=URL.createObjectURL(b);a.download='mission-deck-uart.txt';a.click();
}
async function pollSerial(){
  if(!authed)return;
  try{
    const r=await fetch('/api/serial');
    if(r.status===401){authed=false;showLogin(true);return;}
    const u=await r.json();
    const ub=document.getElementById('uUartBadge');
    ub.textContent=u.connected?('USB OTG: '+u.chip):'USB OTG IDLE';
    ub.className='badge '+(u.connected?'on':'');
    document.getElementById('uChipInfo').textContent=u.connected?('Direct USB-UART ('+u.vidpid+') · TCP :2323'+(u.tcp_client?' [CLI]':'')):'Direct USB-UART (Unplug Mimo & plug UART into OTG)';
    document.getElementById('uBytes').textContent=(u.rx||0)+' / '+(u.tx||0)+' B';
    const pb=document.getElementById('btnUartPause');
    pb.textContent=u.paused?'Paused':'Pause';
    pb.className='btn sm'+(u.paused?' warn':'');
    if(u.baud && document.activeElement!==document.getElementById('uBaudSel'))document.getElementById('uBaudSel').value=String(u.baud);
    if(u.seq!==lastSerSeq){
      lastSerSeq=u.seq;
      lastSerLog=u.log||'';
      if(lastSerLog)renderSerial();
      else document.getElementById('uartLogBox').textContent='Direct USB-UART ready (CP210x / CH340 / FTDI / PL2303 / USB-CDC)...';
    }
  }catch(e){}
}
async function clearSerial(){await fetch('/api/serial/clear',{method:'POST'});lastSerSeq=-1;lastSerLog='';pollSerial();}
async function pulseReset(){await fetch('/api/serial/dtr_rts',{method:'POST',headers:{'Content-Type':'application/json'},body:'{"pulse_reset":true}'});setTimeout(pollSerial,250);}
async function uartCtrl(op){await fetch('/api/uart/ctrl',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({op})});pollSerial();}
async function setUartBaud(b){await fetch('/api/serial/baud',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({baud:Number(b)})});setTimeout(pollSerial,150);}
async function sendRawHex(hex){await fetch('/api/serial/send',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({raw_hex:hex})});setTimeout(pollSerial,120);}
async function sendUartTx(){
  const inp=multiMode?document.getElementById('uartTxMulti'):document.getElementById('uartTxIn');
  const raw=inp.value;inp.value='';
  if(raw.trim())pushHist(raw.split('\n')[0].trim());
  const delay=Math.max(0,Number(document.getElementById('txDelay').value)||80);
  await fetch('/api/serial/send',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({text:raw,newline:true,delay_ms:delay})});
  setTimeout(pollSerial,120);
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
  const el=document.getElementById(msgId||'cfgMsg1');el.textContent='Saving...';
  const r=await fetch('/api/config',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(body)});
  const j=await r.json();
  el.textContent=j.ok?'Saved!':'Failed';
  document.getElementById('cfgTok').value='';document.getElementById('cfgWebPass').value='';
  refresh();
}
async function loadSavedWifi(){
  try{
    const r=await fetch('/api/wifi/saved');if(r.status===401)return;
    const j=await r.json();const list=j.saved||[];
    const box=document.getElementById('wSaved');
    if(!list.length){box.innerHTML='<span style="font-size:11.5px;color:var(--mut)">No saved networks.</span>';return;}
    box.innerHTML=list.map(n=>{
      const esc=n.ssid.replace(/\\/g,'\\\\').replace(/'/g,"\\'");
      return `<div class="list-row"><span><span class="dot ${n.active?'live':''}" style="display:inline-block;margin-right:7px"></span>${n.ssid}</span><span style="display:flex;gap:5px"><button type="button" class="btn sm" onclick="quickConnect('${esc}')">Connect</button><button type="button" class="btn danger sm" onclick="forgetOne('${esc}')">&#10005;</button></span></div>`;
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
    document.getElementById('pMimo').textContent=d.mimo.display_connected?(d.mimo.touch_connected?'Display+Touch':'Display'):'Headless';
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
      `<div class="list-row"><span><span class="dot ${s.active?'live':'err'}" style="display:inline-block;margin-right:7px"></span>${s.name}</span><span style="color:var(--mut)">${s.status}</span></div>`
    ).join(''):'No services.';

    document.getElementById('schedList').innerHTML=d.schedule.length?d.schedule.map(s=>
      `<div class="list-row"><span style="color:${s.highlight?'var(--orange)':'var(--txt)'}"><b>${s.time}</b> &nbsp;${s.title}</span><span class="badge">${s.tag||''}</span></div>`
    ).join(''):'';

    document.getElementById('agCnt').textContent=d.agents.length;
    const waiting=d.agents.find(a=>a.state==='WAITING_APPROVAL');
    document.getElementById('alertHost').innerHTML=waiting?`
      <div class="glass card" style="border-color:rgba(255,159,10,.65);background:rgba(255,159,10,.10)">
        <div class="row" style="margin-bottom:6px"><strong style="color:var(--orange);font-size:13px">APPROVAL REQUIRED · ${waiting.source}</strong><span class="badge warn">${waiting.model||''}</span></div>
        <div style="font-size:13px;margin-bottom:5px"><b>${waiting.prompt_title||waiting.title}</b></div>
        <div style="font-family:var(--mono);font-size:11.5px;color:#ffe58f;margin-bottom:10px">${waiting.prompt_detail||waiting.focus||''}</div>
        <div style="display:flex;gap:7px"><button class="btn on sm" onclick="sendAct('${waiting.id}','${waiting.source}','${waiting.approval_id}','approve')">Approve</button><button class="btn danger sm" onclick="sendAct('${waiting.id}','${waiting.source}','${waiting.approval_id}','reject')">Reject</button><button class="btn warn sm" onclick="sendAct('${waiting.id}','${waiting.source}','${waiting.approval_id}','stop')">Stop</button></div>
      </div>`:'';

    document.getElementById('agentList').innerHTML=d.agents.length?d.agents.map(a=>`
      <div class="agent ${a.state==='WAITING_APPROVAL'?'wait':''}">
        <div class="row"><div><b>${a.source}</b> · ${a.title}</div><span class="badge ${a.state==='RUNNING'||a.state==='DONE'?'on':(a.state==='WAITING_APPROVAL'?'warn':'')}">${a.state}</span></div>
        <div style="font-size:11.5px;color:var(--mut);margin-top:3px">${a.focus||'-'}</div>
      </div>`).join(''):'No active agents.';

    const logs=d.logs||[];
    document.getElementById('logCnt').textContent=logs.length;
    document.getElementById('logBox').textContent=logs.join('\n');

    // Only show Mimo Remote Terminal card when Mimo display is actually plugged in
    const rtAcc=document.getElementById('rtAcc');
    rtAcc.style.display=d.mimo.display_connected?'block':'none';
    if(d.remote_term){
      const rt=d.remote_term;
      document.getElementById('rtSummary').textContent=rt.connected?('Connected ('+rt.target+')'):(rt.state_msg||'Idle');
      document.getElementById('rtMode').textContent=rt.mode===1?'Zorin Shell (PTY/SSH)':'Flasher Box TCP :2323';
      document.getElementById('rtTarget').textContent=rt.target||'--';
      document.getElementById('rtState').textContent=rt.state_msg||'Idle';
    }
    if(d.uart && curTab!=='ser'){
      const u=d.uart;
      const ub=document.getElementById('uUartBadge');
      ub.textContent=u.connected?('USB OTG: '+u.chip):'USB OTG IDLE';
      ub.className='badge '+(u.connected?'on':'');
    }
  }catch(e){}
}
initMacros();
loadHist();
refresh();
loadSavedWifi();
setInterval(()=>{if(authed)refresh();},2000);
setInterval(()=>{if(authed&&curTab==='ser')pollSerial();},400);
</script>
</body>
</html>)HTML";
