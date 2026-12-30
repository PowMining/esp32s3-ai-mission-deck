#pragma once

static const char WEB_UI_HTML[] = R"HTML(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<title>Mission Deck v3.7.0</title>
<style>
:root{
  color-scheme:dark;
  --sans:-apple-system,BlinkMacSystemFont,"SF Pro Display","SF Pro Text","Helvetica Neue",sans-serif;
  --mono:"SF Mono",ui-monospace,SFMono-Regular,Menlo,Consolas,monospace;
  --bg:#000;--card:rgba(28,28,30,.88);--card2:#2c2c2e;--bd:rgba(255,255,255,.10);
  --txt:#f5f5f7;--mut:#98989d;--blue:#0a84ff;--green:#30d158;--orange:#ff9f0a;--red:#ff453a;--purple:#bf5af2;
}
*{box-sizing:border-box}
body{margin:0;font-family:var(--sans);background:radial-gradient(ellipse 75% 45% at 15% 0%,rgba(10,132,255,.16),transparent 60%),radial-gradient(ellipse 65% 45% at 85% 0%,rgba(191,90,242,.12),transparent 60%),var(--bg);color:var(--txt);min-height:100vh;-webkit-font-smoothing:antialiased}
header{position:sticky;top:0;z-index:20;background:rgba(20,20,22,.85);backdrop-filter:blur(24px) saturate(180%);-webkit-backdrop-filter:blur(24px) saturate(180%);border-bottom:1px solid var(--bd);padding:11px 18px;display:flex;justify-content:space-between;align-items:center;gap:10px;flex-wrap:wrap}
.brand{display:flex;align-items:center;gap:9px;font-weight:600;font-size:15px}
.seg{display:inline-flex;background:rgba(255,255,255,.07);padding:3px;border-radius:10px;border:1px solid var(--bd)}
.seg button{border:0;background:transparent;color:var(--mut);padding:6px 13px;border-radius:8px;font-size:13px;font-weight:600;cursor:pointer;display:inline-flex;align-items:center;gap:6px;transition:.15s}
.seg button.on{background:rgba(255,255,255,.15);color:#fff}
.pill{display:inline-flex;align-items:center;gap:6px;padding:4px 10px;border-radius:999px;font-size:11.5px;font-weight:600;border:1px solid var(--bd);background:rgba(255,255,255,.06)}
.dot{width:8px;height:8px;border-radius:50%;background:#636366}
.dot.live{background:var(--green);box-shadow:0 0 8px var(--green)}
.dot.prev{background:var(--blue);box-shadow:0 0 8px var(--blue)}
.dot.err{background:var(--red);box-shadow:0 0 8px var(--red)}
main{max-width:1100px;margin:0 auto;padding:16px;display:grid;gap:14px}
.pane{display:none}.pane.on{display:grid;gap:14px}
.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(290px,1fr));gap:14px}
.card{background:var(--card);backdrop-filter:blur(20px);border:1px solid var(--bd);border-radius:18px;padding:16px}
.card h2{margin:0 0 12px;font-size:12px;font-weight:600;text-transform:uppercase;letter-spacing:.06em;color:var(--mut);display:flex;justify-content:space-between;align-items:center;gap:8px;flex-wrap:wrap}
.h-ic{display:inline-flex;align-items:center;gap:7px}
.stat-row{display:grid;grid-template-columns:repeat(3,1fr);gap:10px;margin-bottom:12px}
.stat{background:rgba(0,0,0,.38);border:1px solid var(--bd);border-radius:14px;padding:10px}
.stat .k{font-size:10.5px;color:var(--mut);font-weight:600}.stat .v{font-size:20px;font-weight:700;font-family:var(--mono);margin-top:3px}
.agent{background:rgba(255,255,255,.04);border:1px solid var(--bd);border-radius:14px;padding:12px;margin-bottom:8px}
.agent.wait{border-color:rgba(255,159,10,.7);background:rgba(255,159,10,.09)}
.row{display:flex;justify-content:space-between;align-items:center;gap:8px;flex-wrap:wrap}
.badge{padding:3px 9px;border-radius:999px;font-size:11px;font-weight:600;font-family:var(--mono)}
.b-run{background:rgba(48,209,88,.18);color:#30d158}.b-build{background:rgba(10,132,255,.20);color:#64d2ff}
.b-think{background:rgba(191,90,242,.20);color:#da8fff}.b-wait{background:rgba(255,159,10,.22);color:#ffd60a}
.b-err{background:rgba(255,69,58,.20);color:#ff6961}.b-idle{background:rgba(255,255,255,.08);color:var(--mut)}
.btn{border:1px solid var(--bd);background:rgba(255,255,255,.08);color:#fff;padding:7px 13px;border-radius:10px;font-size:12.5px;font-weight:600;cursor:pointer;display:inline-flex;align-items:center;gap:6px;transition:.15s}
.btn:hover{background:rgba(255,255,255,.16)}
.btn.sm{padding:4px 9px;font-size:11.5px;border-radius:8px}
.btn.primary{background:var(--blue);border-color:var(--blue);color:#fff}
.btn.ok{background:rgba(48,209,88,.20);border-color:rgba(48,209,88,.5);color:#30d158}
.btn.no{background:rgba(255,69,58,.20);border-color:rgba(255,69,58,.5);color:#ff6961}
.btn.warn{background:rgba(255,159,10,.20);border-color:rgba(255,159,10,.5);color:#ffd60a}
.svc{display:flex;justify-content:space-between;align-items:center;padding:7px 0;border-bottom:1px solid rgba(255,255,255,.06);font-size:13px}
.svc:last-child{border-bottom:0}
.field{display:grid;gap:5px;margin-bottom:10px}
.field label{font-size:12px;color:var(--mut);font-weight:600}
input,select,textarea{background:rgba(0,0,0,.45);border:1px solid var(--bd);color:#fff;padding:8px 11px;border-radius:10px;font-size:13px;width:100%;font-family:var(--sans)}
textarea{font-family:var(--mono);resize:vertical}
.chk{display:flex;align-items:center;gap:8px;font-size:13px;cursor:pointer;margin:6px 0}
.chk input{width:auto}
.logbox{background:#060608;border:1px solid var(--bd);border-radius:12px;padding:11px;font-family:var(--mono);font-size:12px;max-height:220px;overflow:auto;color:#d1d1d6;white-space:pre-wrap;line-height:1.48}
.ser-box{max-height:360px;min-height:220px}
.ln-err{color:#ff6961}.ln-wrn{color:#ffd60a}.ln-ok{color:#30d158}.ln-tx{color:#64d2ff}
.qbar{display:flex;flex-wrap:wrap;gap:6px;margin:10px 0}
svg{width:15px;height:15px;flex-shrink:0}
#loginOverlay{position:fixed;inset:0;z-index:99;background:rgba(0,0,0,.86);backdrop-filter:blur(28px);-webkit-backdrop-filter:blur(28px);display:none;align-items:center;justify-content:center;padding:20px}
#loginOverlay.show{display:flex}
.login-card{width:100%;max-width:360px;background:rgba(28,28,30,.96);border:1px solid rgba(255,255,255,.14);border-radius:22px;padding:28px;text-align:center;box-shadow:0 24px 60px rgba(0,0,0,.6)}
</style>
</head>
<body>

<div id="loginOverlay">
  <div class="login-card">
    <div style="width:48px;height:48px;border-radius:14px;background:rgba(10,132,255,.18);border:1px solid rgba(10,132,255,.4);display:inline-flex;align-items:center;justify-content:center;margin-bottom:12px;color:#0a84ff">
      <svg style="width:24px;height:24px" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2"><rect x="3" y="11" width="18" height="11" rx="2"/><path d="M7 11V7a5 5 0 0 1 10 0v4"/></svg>
    </div>
    <h1 style="margin:0 0 6px;font-size:20px;font-weight:700">Mission Deck</h1>
    <div style="font-size:13px;color:var(--mut);margin-bottom:18px">Enter Dashboard Password to continue</div>
    <input id="loginPass" type="password" placeholder="Password" style="margin-bottom:12px;text-align:center" onkeydown="if(event.key==='Enter')doLogin()">
    <button class="btn primary" style="width:100%;justify-content:center;padding:10px" onclick="doLogin()">Sign In</button>
    <div id="loginErr" style="font-size:12px;color:var(--red);margin-top:10px;min-height:16px"></div>
  </div>
</div>

<header>
  <div class="brand">
    <span class="dot" id="dStatus"></span>
    <span id="pHost">Mission Deck</span>
    <span class="pill" id="pMode">LAN</span>
    <span class="pill" id="pVer" style="color:var(--blue)">v3.7.0</span>
  </div>
  <div class="seg">
    <button class="on" id="tabDash" onclick="setTab('dash')">Dashboard</button>
    <button id="tabSer" onclick="setTab('ser')">Serial Monitor Pro</button>
    <button id="tabSet" onclick="setTab('set')">Settings</button>
  </div>
  <div class="row">
    <span class="pill" id="pEspT">ESP32: --C</span>
    <span class="pill" id="pBatt">3S: --</span>
    <span class="pill" id="pMimo">Mimo: ...</span>
    <button class="btn sm" onclick="doLogout()">Logout</button>
  </div>
</header>

<main>
  <!-- DASHBOARD PANE -->
  <section class="pane on" id="pane-dash">
    <div id="alertHost"></div>
    <div class="grid">
      <div class="card">
        <h2><span class="h-ic">System</span><span id="clockStr">--:--</span></h2>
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
        <h2><span class="h-ic">Services</span><span id="svcCnt">0</span></h2>
        <div id="svcList" style="color:var(--mut);font-size:13px">Loading...</div>
      </div>
      <div class="card">
        <h2><span class="h-ic">Schedule</span><span id="dateStr">--</span></h2>
        <div id="schedList" style="color:var(--mut);font-size:13px">No upcoming events.</div>
      </div>
    </div>

    <div class="card">
      <h2><span class="h-ic">AI Agents (OpenCode &amp; Antigravity)</span><span id="agCnt">0</span></h2>
      <div id="agentList" style="color:var(--mut);font-size:13px">No active agents.</div>
    </div>

    <div class="card">
      <h2>Activity Log</h2>
      <div class="logbox" id="logBox">...</div>
    </div>
  </section>

  <!-- SERIAL MONITOR PRO PANE (Headless Direct USB-UART like Flasher Box v1.5.0) -->
  <section class="pane" id="pane-ser">
    <div class="card">
      <h2>
        <span class="h-ic">Direct USB-UART Serial Monitor Pro (Headless OTG)</span>
        <span style="display:flex;gap:6px;align-items:center">
          <span class="badge b-idle" id="uUartBadge">IDLE</span>
          <span class="pill" id="uBytes" style="font-family:var(--mono)">0 / 0 B</span>
        </span>
      </h2>
      <div class="row" style="margin-bottom:10px">
        <div style="display:flex;gap:6px;flex-wrap:wrap;align-items:center">
          <select id="uBaudSel" onchange="setUartBaud(this.value)" style="width:auto">
            <option value="9600">9600 bps</option>
            <option value="57600">57600 bps</option>
            <option value="115200" selected>115200 bps</option>
            <option value="460800">460800 bps</option>
            <option value="921600">921600 bps</option>
          </select>
          <input id="serFilter" placeholder="Filter / search logs..." style="width:200px" oninput="renderSerial()">
          <button class="btn sm" id="btnUartPause" onclick="uartCtrl('pause')">Pause</button>
          <button class="btn sm" onclick="uartCtrl('clear')">Clear</button>
          <button class="btn sm" onclick="copySerial()">Copy</button>
          <button class="btn sm" onclick="downloadSerial()">Download .txt</button>
        </div>
        <span style="font-size:12px;color:var(--mut)" id="uChipInfo">Chip: None · TCP :2323</span>
      </div>

      <div class="logbox ser-box" id="uartLogBox">Unplug Mimo 720-S and plug any USB-UART device (CP2102 / CH340 / FTDI / ESP32 CDC) directly into OTG port...</div>

      <div class="qbar">
        <button class="btn sm no" onclick="sendRawHex('03')">Ctrl+C</button>
        <button class="btn sm warn" onclick="sendRawHex('04')">Ctrl+D</button>
        <button class="btn sm" onclick="sendRawHex('1A')">Ctrl+Z</button>
        <button class="btn sm" onclick="sendRawHex('0C')">Ctrl+L</button>
        <button class="btn sm" onclick="sendRawHex('09')">Tab</button>
        <button class="btn sm" onclick="sendRawHex('1B')">Esc</button>
        <button class="btn sm" onclick="sendRawHex('1B5B41')">Up</button>
        <button class="btn sm" onclick="sendRawHex('1B5B42')">Down</button>
        <button class="btn sm primary" onclick="sendRawHex('0D')">Enter</button>
        <select id="cmdHistSel" onchange="if(this.value){document.getElementById('uartTxIn').value=this.value;this.value='';}" style="width:auto;max-width:220px;padding:4px 8px;font-size:11.5px">
          <option value="">History (20)...</option>
        </select>
      </div>

      <div style="display:grid;gap:8px">
        <textarea id="uartTxIn" rows="2" placeholder="Type single or multi-line commands (Enter = Send, Shift+Enter = Newline)..." onkeydown="if(event.key==='Enter'&&!event.shiftKey){event.preventDefault();sendUartTx();}"></textarea>
        <div class="row">
          <div style="display:flex;align-items:center;gap:8px;font-size:12px;color:var(--mut)">
            <span>Batch delay (ms):</span>
            <input id="txDelay" type="number" min="0" max="5000" value="80" style="width:82px;padding:5px 8px">
          </div>
          <button class="btn primary" onclick="sendUartTx()">Send Command(s)</button>
        </div>
      </div>
    </div>

    <div class="card">
      <h2>Mimo Remote Terminal Status (When Mimo 720-S Plugged) <span class="badge b-idle" id="rtBadge">IDLE</span></h2>
      <div class="svc"><span>Active Mode</span><b id="rtMode">Flasher Box TCP :2323</b></div>
      <div class="svc"><span>Target</span><span id="rtTarget" style="font-family:var(--mono)">--</span></div>
      <div class="svc"><span>State</span><span id="rtState" style="color:var(--mut)">Idle</span></div>
    </div>
  </section>

  <!-- SETTINGS PANE -->
  <section class="pane" id="pane-set">
    <div class="card">
      <h2>
        <span>Box Health &amp; Anti-Crash Memory Guard</span>
        <button class="btn warn sm" onclick="clearCache()">Clear Cache</button>
      </h2>
      <div class="stat-row" style="grid-template-columns:repeat(auto-fit,minmax(140px,1fr))">
        <div class="stat"><div class="k">INTERNAL DRAM</div><div class="v" id="hInt">-- KB</div></div>
        <div class="stat"><div class="k">MIN HEAP EVER</div><div class="v" id="hMin">-- KB</div></div>
        <div class="stat"><div class="k">PSRAM FREE</div><div class="v" id="hPs">-- KB</div></div>
        <div class="stat"><div class="k">UPTIME / RESET</div><div class="v" id="hUp" style="font-size:15px">--</div></div>
      </div>
      <div id="cacheMsg" style="font-size:12px;color:var(--mut)">Auto-Clear Watchdog active (&lt;14 KB DRAM &amp; 15-min soft cleanup). BOOT: Click=Tab · 5s=Web ON · 10s=AP Mode.</div>
    </div>

    <div class="grid">
      <div class="card">
        <h2><span>Server, Terminal &amp; Security</span><span id="cSyncLbl">IDLE</span></h2>
        <div class="grid" style="grid-template-columns:1fr 1fr;gap:10px">
          <div class="field">
            <label>Zorin Connection Mode</label>
            <select id="cfgMode">
              <option value="lan">Local LAN Direct</option>
              <option value="cloud">Cloudflare Relay (HTTPS)</option>
            </select>
          </div>
          <div class="field">
            <label>Mimo Term Default Mode</label>
            <select id="cfgTermMode">
              <option value="0">Flasher Box (TCP :2323)</option>
              <option value="1">Zorin PTY Shell (SSH)</option>
            </select>
          </div>
        </div>
        <div class="field">
          <label>ESP32-S3 Flasher Box IP (for Mimo Term Mode 1)</label>
          <input id="cfgFlasherIp" placeholder="e.g. 192.168.8.155 (or tap IP box on Mimo)">
        </div>
        <div class="field">
          <label>Local LAN Zorin IP / URL</label>
          <input id="cfgLan" placeholder="192.168.1.100">
        </div>
        <div class="field">
          <label>Cloudflare Relay URL</label>
          <input id="cfgUrl" placeholder="https://deck.example.com">
        </div>
        <div class="grid" style="grid-template-columns:1fr 1fr;gap:10px">
          <div class="field">
            <label>Device ID</label>
            <input id="cfgDev" placeholder="zorin-main">
          </div>
          <div class="field">
            <label>API Token (blank = keep)</label>
            <input id="cfgTok" type="password" placeholder="Bearer token">
          </div>
        </div>
        <div class="grid" style="grid-template-columns:1fr 1fr;gap:10px">
          <div class="field">
            <label>Change Dashboard Password</label>
            <input id="cfgWebPass" type="password" placeholder="Leave blank to keep">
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
              <option value="0">Tahoma Crisp (1-bit)</option>
              <option value="1">Monaco Pixel (Apple)</option>
              <option value="2">Geneva Pixel (Mac)</option>
              <option value="3">Classic Pixel (8x8)</option>
            </select>
          </div>
        </div>
        <div class="grid" style="grid-template-columns:1fr 1fr 1fr;gap:10px">
          <div class="field">
            <label>3S Scale (GPIO2)</label>
            <input id="cfgBattSc" type="number" step="0.001" min="1" max="25" value="11.2820">
          </div>
          <div class="field">
            <label>Auto-Sleep</label>
            <select id="cfgSleep">
              <option value="5">5 Min</option>
              <option value="10">10 Min</option>
              <option value="30">30 Min</option>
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
        </div>
        <div class="row" style="margin-top:10px">
          <button class="btn primary" onclick="saveConfig()">Save Settings</button>
          <span id="cfgMsg" style="font-size:12px;color:var(--mut)"></span>
        </div>
      </div>

      <div class="card">
        <h2><span>Wi-Fi Network</span><button class="btn primary sm" onclick="scanWifi()">Scan Wi-Fi</button></h2>
        <div id="wList" style="display:flex;flex-wrap:wrap;gap:6px;margin-bottom:10px"></div>
        <div class="field">
          <label>SSID</label>
          <input id="wSsid" placeholder="Select from Scan or type SSID">
        </div>
        <div class="field">
          <label>Password (blank for saved/open)</label>
          <input id="wPass" type="password" placeholder="Wi-Fi Password">
        </div>
        <div class="row">
          <button class="btn ok" onclick="connectWifi()">Connect Wi-Fi</button>
          <button class="btn no" onclick="clearWifi()">Forget All</button>
        </div>
        <div id="wMsg" style="font-size:12px;color:var(--mut);margin-top:8px"></div>
        <div style="margin-top:12px;padding-top:10px;border-top:1px solid var(--bd)">
          <div style="font-size:12px;color:var(--mut);margin-bottom:6px">Saved Wi-Fi Profiles (Auto-Roaming up to 8)</div>
          <div id="wSaved" style="display:flex;flex-direction:column;gap:6px"></div>
        </div>
        <div style="margin-top:12px;padding-top:10px;border-top:1px solid var(--bd)">
          <div class="row" style="font-size:12px;color:var(--mut);margin-bottom:6px">
            <span>Wi-Fi OTA Firmware Update (.bin)</span>
            <span id="otaVer" style="color:var(--blue);font-family:var(--mono)">v3.7.0</span>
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
    arr.unshift(cmd);
    if(arr.length>20)arr=arr.slice(0,20);
    localStorage.setItem(HIST_KEY,JSON.stringify(arr));
    loadHist();
  }catch(e){}
}
function setTab(t){
  ['dash','ser','set'].forEach(k=>{
    document.getElementById('pane-'+k).classList.toggle('on',t===k);
  });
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
  if(r.ok){
    authed=true;
    document.getElementById('loginPass').value='';
    showLogin(false);
    refresh();
    loadSavedWifi();
  }else{
    document.getElementById('loginErr').textContent='Wrong password. Please try again.';
  }
}
async function doLogout(){
  await fetch('/api/auth/logout',{method:'POST'});
  authed=false;
  cfgLoaded=false;
  showLogin(true);
}
async function clearCache(){
  const r=await fetch('/api/cache/clear',{method:'POST'});
  const j=await r.json();
  document.getElementById('cacheMsg').textContent=j.ok?('Cache cleared! Internal DRAM free: '+Math.round(j.heap_int_free/1024)+' KB'):'Failed';
  refresh();
}
function escHtml(s){return s.replace(/&/g,'&amp;').replace(/</g,'&lt;').replace(/>/g,'&gt;');}
function renderSerial(){
  const f=(document.getElementById('serFilter').value||'').toLowerCase();
  const box=document.getElementById('uartLogBox');
  const filt=f?lastSerLines.filter(l=>l.toLowerCase().includes(f)):lastSerLines;
  if(!filt.length){return;}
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
async function uartCtrl(op){
  await fetch('/api/uart/ctrl',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({op})});
  refresh();
}
async function setUartBaud(b){
  await fetch('/api/serial/baud',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({baud:Number(b)})});
  refresh();
}
async function sendRawHex(hex){
  await fetch('/api/serial/send',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({raw_hex:hex})});
  setTimeout(refresh,150);
}
async function sendUartTx(){
  const inp=document.getElementById('uartTxIn');
  const raw=inp.value;
  if(!raw)return;
  inp.value='';
  const lines=raw.split('\n');
  const delay=Math.max(0,Number(document.getElementById('txDelay').value)||0);
  for(let i=0;i<lines.length;i++){
    const l=lines[i];
    if(l.trim())pushHist(l.trim());
    await fetch('/api/serial/send',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({line:l})});
    if(i<lines.length-1&&delay>0)await new Promise(res=>setTimeout(res,delay));
  }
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
    body:JSON.stringify({agent_id:agentId,source,approval_id:approvalId,action})});
  refresh();
}
async function saveConfig(){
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
  document.getElementById('cfgMsg').textContent='Saving...';
  const r=await fetch('/api/config',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(body)});
  const j=await r.json();
  document.getElementById('cfgMsg').textContent=j.ok?'Saved to NVS!':'Save failed.';
  document.getElementById('cfgTok').value='';
  document.getElementById('cfgWebPass').value='';
  refresh();
}
async function loadSavedWifi(){
  try{
    const r=await fetch('/api/wifi/saved');
    if(r.status===401)return;
    const j=await r.json();
    const list=j.saved||[];
    const box=document.getElementById('wSaved');
    if(!list.length){box.innerHTML='<span style="font-size:12px;color:var(--mut)">No saved networks.</span>';return;}
    box.innerHTML=list.map(n=>{
      const esc=n.ssid.replace(/\\/g,'\\\\').replace(/'/g,"\\'");
      return `<div class="svc"><span><span class="dot ${n.active?'live':'prev'}" style="display:inline-block;margin-right:8px"></span>${n.ssid}</span><span style="display:flex;gap:6px"><button type="button" class="btn primary sm" onclick="quickConnect('${esc}')">Connect</button><button type="button" class="btn no sm" onclick="forgetOne('${esc}')">&#10005;</button></span></div>`;
    }).join('');
  }catch(e){}
}
async function quickConnect(ssid){document.getElementById('wSsid').value=ssid;document.getElementById('wPass').value='';await connectWifi();}
async function forgetOne(ssid){
  await fetch('/api/wifi/forget',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({ssid})});
  loadSavedWifi();refresh();
}
async function scanWifi(){
  document.getElementById('wMsg').textContent='Scanning...';
  const r=await fetch('/api/wifi/scan');const j=await r.json();
  const nets=(j.networks||[]).sort((a,b)=>b.rssi-a.rssi);
  document.getElementById('wList').innerHTML=nets.map(n=>{
    const esc=n.ssid.replace(/\\/g,'\\\\').replace(/'/g,"\\'");
    return `<button type="button" class="pill" style="cursor:pointer" onclick="document.getElementById('wSsid').value='${esc}';document.getElementById('wPass').focus()">${n.ssid} (${n.rssi}dBm)</button>`;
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
    document.getElementById('pMode').textContent=d.connected?(d.config.cloud_mode?'CLOUD LIVE':'LAN LIVE'):'OFFLINE';
    if(d.fw_version){document.getElementById('pVer').textContent=d.fw_version;document.getElementById('otaVer').textContent=d.fw_version;}
    document.getElementById('pMimo').textContent='Mimo: '+(d.mimo.display_connected?'Display OK':'Headless')+(d.mimo.touch_connected?' + Touch':'');
    if(d.battery){
      if(d.battery.esp_temp_valid)document.getElementById('pEspT').textContent='ESP32: '+Number(d.battery.esp_temp_c).toFixed(1)+'C';
      document.getElementById('pBatt').textContent=d.battery.present?('3S: '+d.battery.percent+'% ('+Number(d.battery.voltage_v).toFixed(2)+'V)'):'3S: --';
    }
    if(d.health){
      document.getElementById('hInt').textContent=Math.round(d.health.heap_int_free/1024)+' KB';
      document.getElementById('hMin').textContent=Math.round(d.health.min_free_heap/1024)+' KB';
      document.getElementById('hPs').textContent=Math.round(d.health.psram_free/1024)+' KB';
      const mins=Math.floor((d.health.uptime_s||0)/60);
      document.getElementById('hUp').textContent=mins+'m · '+(d.health.reset_reason||'-');
    }
    document.getElementById('cSyncLbl').textContent=d.cloud.online?'CLOUD ONLINE':(d.cloud.active?'POLLING':'LOCAL');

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
    ).join(''):'No services.';

    document.getElementById('schedList').innerHTML=d.schedule.length?d.schedule.map(s=>
      `<div class="svc"><span style="color:${s.highlight?'var(--orange)':'var(--txt)'}"><b>${s.time}</b> &nbsp;${s.title}</span><span class="badge b-idle">${s.tag||''}</span></div>`
    ).join(''):'No upcoming events.';

    document.getElementById('agCnt').textContent=d.agents.length;
    const waiting=d.agents.find(a=>a.state==='WAITING_APPROVAL');
    document.getElementById('alertHost').innerHTML=waiting?`
      <div class="card" style="border-color:rgba(255,159,10,.8);background:rgba(255,159,10,.12)">
        <div class="row" style="margin-bottom:8px"><strong style="color:#ffd60a">APPROVAL REQUIRED &middot; ${waiting.source} &middot; ${waiting.title}</strong><span class="badge b-wait">${waiting.model||''}</span></div>
        <div style="font-size:13.5px;margin-bottom:6px"><b>${waiting.prompt_title||'Permission required:'}</b></div>
        <div style="font-family:var(--mono);font-size:12px;color:#ffe58f;margin-bottom:12px">${waiting.prompt_detail||waiting.focus||''}</div>
        <div class="row"><button class="btn ok" onclick="sendAct('${waiting.id}','${waiting.source}','${waiting.approval_id}','approve')">Approve</button><button class="btn no" onclick="sendAct('${waiting.id}','${waiting.source}','${waiting.approval_id}','reject')">Reject</button><button class="btn warn" onclick="sendAct('${waiting.id}','${waiting.source}','${waiting.approval_id}','stop')">Stop</button></div>
      </div>`:'';

    document.getElementById('agentList').innerHTML=d.agents.length?d.agents.map(a=>`
      <div class="agent ${a.state==='WAITING_APPROVAL'?'wait':''}">
        <div class="row"><div><b>${a.source}</b> &middot; ${a.title} <span style="color:var(--mut);font-size:12px">(${a.model||'-'})</span></div><span class="badge ${badgeCls(a.state)}">${a.state}</span></div>
        <div style="font-size:12.5px;color:var(--mut);margin-top:5px">${a.focus||'-'}</div>
      </div>`).join(''):'No active agents.';

    document.getElementById('logBox').textContent=(d.logs||[]).join('\n');

    if(d.remote_term){
      const rt=d.remote_term;
      const b=document.getElementById('rtBadge');
      b.textContent=rt.connected?'CONNECTED':(rt.active?'CONNECTING':'IDLE');
      b.className='badge '+(rt.connected?'b-run':(rt.active?'b-wait':'b-idle'));
      document.getElementById('rtMode').textContent=rt.mode===1?'Zorin PTY Shell (WS/WSS)':'Flasher Box TCP :2323';
      document.getElementById('rtTarget').textContent=rt.target||'--';
      document.getElementById('rtState').textContent=rt.state_msg||'Idle';
    }
    if(d.uart){
      const u=d.uart;
      const ub=document.getElementById('uUartBadge');
      ub.textContent=u.connected?(u.chip+' OK'):'IDLE';
      ub.className='badge '+(u.connected?'b-run':'b-idle');
      document.getElementById('uChipInfo').textContent='Chip: '+(u.connected?(u.chip+' ('+u.vidpid+')'):'None')+' · TCP :2323'+(u.tcp_client?' [CLI]':'');
      document.getElementById('uBytes').textContent=(u.rx_bytes||0)+' / '+(u.tx_bytes||0)+' B';
      document.getElementById('btnUartPause').textContent=u.paused?'Resume':'Pause';
      if(Array.isArray(u.lines)&&u.lines.length){
        lastSerLines=u.lines;
        renderSerial();
      }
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
