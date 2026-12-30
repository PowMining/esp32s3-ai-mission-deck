#!/usr/bin/env node
/**
 * Mission Deck Mini Server Service (Zero-dependency Node.js >= 18)
 *
 * Decoupled server-side agent for Zorin OS / Linux / macOS.
 * Supports BOTH:
 *   - Cloudflare Relay Mode (Remote HTTPS from anywhere via `relayUrl` + `deviceId` + `apiToken`)
 *   - Local LAN Mode (Direct push to ESP32-S3 `esp32Url`)
 *
 * Switch servers anytime from ESP32 Settings UI by changing `deviceId` — zero firmware rebuild!
 *
 * Usage:
 *   node index.mjs
 *   node index.mjs --mode cloud --relay https://...workers.dev --id zorin-main --token SECRET
 *   node index.mjs --mode lan --esp http://zorin-deck.local --demo
 */

import crypto from 'node:crypto';
import fs from 'node:fs';
import http from 'node:http';
import net from 'node:net';
import os from 'node:os';
import path from 'node:path';
import { execFile, spawn } from 'node:child_process';
import { fileURLToPath } from 'node:url';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const ARGS = process.argv.slice(2);
const DEMO_MODE = ARGS.includes('--demo');

function getArg(flag, fallback) {
  const idx = ARGS.indexOf(flag);
  return idx >= 0 && ARGS[idx + 1] ? ARGS[idx + 1] : fallback;
}

function loadConfig() {
  const cfgPath = path.join(__dirname, 'config.json');
  const exPath = path.join(__dirname, 'config.example.json');
  const base = JSON.parse(fs.readFileSync(fs.existsSync(cfgPath) ? cfgPath : exPath, 'utf8'));
  base.mode = getArg('--mode', process.env.DECK_MODE || base.mode || 'lan');
  base.relayUrl = (getArg('--relay', process.env.DECK_RELAY_URL || base.relayUrl || '')).replace(/\/+$/, '');
  base.deviceId = getArg('--id', process.env.DECK_DEVICE_ID || base.deviceId || 'zorin-main');
  base.apiToken = getArg('--token', process.env.DECK_API_TOKEN || base.apiToken || '');
  base.esp32Url = (getArg('--esp', process.env.DECK_ESP32_URL || base.esp32Url || 'http://zorin-deck.local')).replace(/\/+$/, '');
  return base;
}

const CFG = loadConfig();
const IS_CLOUD = CFG.mode === 'cloud' && Boolean(CFG.relayUrl);
const HOOK_AGENTS = new Map();
const DECISIONS = new Map();
const OC_PERM_DIR = new Map();
const OC_SESS_DIR = new Map();
let lastActionSeq = 0;
let lastTelemetryPayload = null;
let cloudBackoffUntil = 0;
let lastServiceLog = { name: '', lines: [], ts: 0 };

// Reverse USB/IP Tunnel over WebSocket (/ws/usbip <-> local TCP 127.0.0.1:3240)
let usbipWsSock = null;
let usbipLocalCli = null;
let usbipWsBuf = Buffer.alloc(0);

function wsSendFrame(sock, opcode, payloadBuf) {
  if (!sock || sock.destroyed) return false;
  const data = payloadBuf || Buffer.alloc(0);
  const len = data.length;
  let hdr;
  if (len < 126) {
    hdr = Buffer.alloc(2);
    hdr[0] = 0x80 | (opcode & 0x0F);
    hdr[1] = len;
  } else if (len < 65536) {
    hdr = Buffer.alloc(4);
    hdr[0] = 0x80 | (opcode & 0x0F);
    hdr[1] = 126;
    hdr.writeUInt16BE(len, 2);
  } else {
    hdr = Buffer.alloc(10);
    hdr[0] = 0x80 | (opcode & 0x0F);
    hdr[1] = 127;
    hdr.writeBigUInt64BE(BigInt(len), 2);
  }
  try {
    sock.write(Buffer.concat([hdr, data]));
    return true;
  } catch {
    return false;
  }
}

function usbipTunnelSend(typeByte, payloadBuf) {
  if (!usbipWsSock || usbipWsSock.destroyed) return false;
  const pkt = payloadBuf && payloadBuf.length
    ? Buffer.concat([Buffer.from([typeByte]), payloadBuf])
    : Buffer.from([typeByte]);
  return wsSendFrame(usbipWsSock, 0x02, pkt);
}

// Interactive Zorin PTY Shell over WebSocket (/ws/terminal) for ESP32-S3 Mission Deck v3.7.0+
const PTY_HELPER_PY = `
import os, pty, select, sys, struct, fcntl, termios, signal
m, s = pty.openpty()
fcntl.ioctl(s, termios.TIOCSWINSZ, struct.pack('HHHH', 20, 88, 0, 0))
pid = os.fork()
if pid == 0:
    os.setsid()
    fcntl.ioctl(s, termios.TIOCSCTTY, 0)
    os.dup2(s, 0); os.dup2(s, 1); os.dup2(s, 2)
    os.close(m); os.close(s)
    os.execvp('/bin/bash', ['/bin/bash', '-i'])
os.close(s)
try:
    while True:
        r, _, _ = select.select([m, 0], [], [], 1.0)
        if m in r:
            try:
                d = os.read(m, 4096)
                if not d: break
                os.write(1, d)
            except OSError:
                break
        if 0 in r:
            d = os.read(0, 4096)
            if not d: break
            os.write(m, d)
finally:
    try: os.kill(pid, signal.SIGHUP)
    except Exception: pass
`;

function handleTerminalWsUpgrade(req, socket, head) {
  if (req.headers['cf-connecting-ip'] && CFG.apiToken) {
    const auth = String(req.headers.authorization || '');
    if (auth !== `Bearer ${CFG.apiToken}`) {
      socket.write('HTTP/1.1 401 Unauthorized\r\n\r\n');
      socket.destroy();
      return;
    }
  }
  const key = req.headers['sec-websocket-key'];
  if (!key) {
    socket.write('HTTP/1.1 400 Bad Request\r\n\r\n');
    socket.destroy();
    return;
  }
  const accept = crypto
    .createHash('sha1')
    .update(key + '258EAFA5-E914-47DA-95CA-C5AB0DC85B11')
    .digest('base64');
  socket.write(
    'HTTP/1.1 101 Switching Protocols\r\n' +
    'Upgrade: websocket\r\n' +
    'Connection: Upgrade\r\n' +
    `Sec-WebSocket-Accept: ${accept}\r\n\r\n`
  );
  socket.setNoDelay(true);
  console.log('[TERM] Remote Zorin PTY session opened');

  const ptyProc = spawn('python3', ['-u', '-c', PTY_HELPER_PY], {
    cwd: os.homedir(),
    env: {
      ...process.env,
      TERM: 'dumb',
      COLUMNS: '88',
      LINES: '20',
      LANG: 'C.UTF-8',
    },
    stdio: ['pipe', 'pipe', 'pipe'],
  });

  const pingTimer = setInterval(() => {
    if (!socket.destroyed) wsSendFrame(socket, 0x09, Buffer.from('t'));
  }, 15000);

  let cleaned = false;
  const cleanup = () => {
    if (cleaned) return;
    cleaned = true;
    clearInterval(pingTimer);
    try { ptyProc.kill('SIGHUP'); } catch {}
    try { if (!socket.destroyed) socket.destroy(); } catch {}
    console.log('[TERM] Remote Zorin PTY session closed');
  };

  ptyProc.stdout.on('data', (chunk) => {
    if (!socket.destroyed) wsSendFrame(socket, 0x02, chunk);
  });
  ptyProc.stderr.on('data', (chunk) => {
    if (!socket.destroyed) wsSendFrame(socket, 0x02, chunk);
  });
  ptyProc.on('exit', cleanup);

  let wsBuf = head && head.length ? Buffer.from(head) : Buffer.alloc(0);
  const processBuf = () => {
    while (wsBuf.length >= 2) {
      const b0 = wsBuf[0];
      const b1 = wsBuf[1];
      const opcode = b0 & 0x0F;
      const masked = (b1 & 0x80) !== 0;
      let plen = b1 & 0x7F;
      let off = 2;
      if (plen === 126) {
        if (wsBuf.length < 4) return;
        plen = wsBuf.readUInt16BE(2);
        off = 4;
      } else if (plen === 127) {
        if (wsBuf.length < 10) return;
        plen = Number(wsBuf.readBigUInt64BE(2));
        off = 10;
      }
      const maskLen = masked ? 4 : 0;
      if (wsBuf.length < off + maskLen + plen) return;
      const payload = Buffer.alloc(plen);
      if (masked) {
        const mask = wsBuf.subarray(off, off + 4);
        const raw = wsBuf.subarray(off + 4, off + 4 + plen);
        for (let i = 0; i < plen; i++) payload[i] = raw[i] ^ mask[i & 3];
      } else {
        wsBuf.copy(payload, 0, off, off + plen);
      }
      wsBuf = wsBuf.subarray(off + maskLen + plen);

      if (opcode === 0x08) { cleanup(); return; }
      if (opcode === 0x09) { wsSendFrame(socket, 0x0A, payload); continue; }
      if ((opcode === 0x01 || opcode === 0x02) && payload.length > 0) {
        try { ptyProc.stdin.write(payload); } catch {}
      }
    }
  };

  socket.on('data', (chunk) => {
    wsBuf = Buffer.concat([wsBuf, chunk]);
    processBuf();
  });
  socket.on('close', cleanup);
  socket.on('error', cleanup);
  if (wsBuf.length) processBuf();
}

function handleUsbipWsUpgrade(req, socket, head) {
  if (req.headers['cf-connecting-ip'] && CFG.apiToken) {
    const auth = String(req.headers.authorization || '');
    if (auth !== `Bearer ${CFG.apiToken}`) {
      socket.write('HTTP/1.1 401 Unauthorized\r\n\r\n');
      socket.destroy();
      return;
    }
  }
  const key = req.headers['sec-websocket-key'];
  if (!key) {
    socket.write('HTTP/1.1 400 Bad Request\r\n\r\n');
    socket.destroy();
    return;
  }
  const accept = crypto
    .createHash('sha1')
    .update(key + '258EAFA5-E914-47DA-95CA-C5AB0DC85B11')
    .digest('base64');
  socket.write(
    'HTTP/1.1 101 Switching Protocols\r\n' +
    'Upgrade: websocket\r\n' +
    'Connection: Upgrade\r\n' +
    `Sec-WebSocket-Accept: ${accept}\r\n\r\n`
  );
  socket.setNoDelay(true);

  if (usbipWsSock && usbipWsSock !== socket) {
    try { usbipWsSock.destroy(); } catch {}
  }
  usbipWsSock = socket;
  usbipWsBuf = head && head.length ? Buffer.from(head) : Buffer.alloc(0);
  console.log('[USB/IP-TUNNEL] Remote ESP32 connected on /ws/usbip -> local 127.0.0.1:3240 ready!');
  scheduleUsbipAutoAttach();

  const processWsBuf = () => {
    while (usbipWsBuf.length >= 2) {
      const b0 = usbipWsBuf[0];
      const b1 = usbipWsBuf[1];
      const opcode = b0 & 0x0F;
      const masked = (b1 & 0x80) !== 0;
      let plen = b1 & 0x7F;
      let off = 2;
      if (plen === 126) {
        if (usbipWsBuf.length < 4) return;
        plen = usbipWsBuf.readUInt16BE(2);
        off = 4;
      } else if (plen === 127) {
        if (usbipWsBuf.length < 10) return;
        plen = Number(usbipWsBuf.readBigUInt64BE(2));
        off = 10;
      }
      const maskLen = masked ? 4 : 0;
      if (usbipWsBuf.length < off + maskLen + plen) return;
      const payload = Buffer.alloc(plen);
      if (masked) {
        const mask = usbipWsBuf.subarray(off, off + 4);
        const raw = usbipWsBuf.subarray(off + 4, off + 4 + plen);
        for (let i = 0; i < plen; i++) payload[i] = raw[i] ^ mask[i & 3];
      } else {
        usbipWsBuf.copy(payload, 0, off, off + plen);
      }
      usbipWsBuf = usbipWsBuf.subarray(off + maskLen + plen);

      if (opcode === 0x08) {
        socket.destroy();
        return;
      }
      if (opcode === 0x09) {
        wsSendFrame(socket, 0x0A, payload);
        continue;
      }
      if (opcode === 0x02 && payload.length >= 1) {
        const mtype = payload[0];
        const body = payload.subarray(1);
        if (mtype === 0x02 && usbipLocalCli && !usbipLocalCli.destroyed) {
          usbipLocalCli.write(body);
        } else if (mtype === 0x03 && usbipLocalCli) {
          try { usbipLocalCli.end(); } catch {}
          usbipLocalCli = null;
        }
      }
    }
  };

  socket.on('data', (chunk) => {
    usbipWsBuf = Buffer.concat([usbipWsBuf, chunk]);
    processWsBuf();
  });
  socket.on('close', () => {
    if (usbipWsSock === socket) {
      usbipWsSock = null;
      if (usbipLocalCli) {
        try { usbipLocalCli.destroy(); } catch {}
        usbipLocalCli = null;
      }
      console.log('[USB/IP-TUNNEL] Remote ESP32 disconnected');
      autoDetachUsbip().catch(() => {});
    }
  });
  socket.on('error', () => {
    try { socket.destroy(); } catch {}
  });
  if (usbipWsBuf.length) processWsBuf();
}

let usbipAttachedBusId = '';
let usbipAutoAttachTimer = null;

async function autoDetachUsbip() {
  if (usbipAutoAttachTimer) {
    clearTimeout(usbipAutoAttachTimer);
    usbipAutoAttachTimer = null;
  }
  const portList = await runCmd('usbip', ['port'], 2000);
  const ports = [];
  for (const line of portList.split('\n')) {
    const m = line.match(/^Port\s+(\d+):/i);
    if (m) ports.push(m[1]);
  }
  for (const p of ports) {
    await runCmd('sudo', ['-n', '/usr/bin/usbip', 'detach', '-p', p], 3000);
    console.log(`[USB/IP-AUTO] Detached stale virtual USB port ${p}`);
  }
  usbipAttachedBusId = '';
}

async function autoAttachUsbip(attempt = 1) {
  if (CFG.usbipAutoAttach === false) return;
  if (!usbipWsSock || usbipWsSock.destroyed) return;
  const raw = await runCmd('usbip', ['list', '-r', '127.0.0.1'], 5000);
  const m = raw.match(/^\s*(\d+-\d+(?:\.\d+)?)\s*:/m);
  if (!m) {
    if (attempt < 3) {
      usbipAutoAttachTimer = setTimeout(() => {
        autoAttachUsbip(attempt + 1).catch(() => {});
      }, 2000);
      return;
    }
    console.log('[USB/IP-AUTO] No exported USB busid yet on 127.0.0.1:3240');
    return;
  }
  const busid = m[1];
  const res = await runCmd('sudo', ['-n', '/usr/bin/usbip', 'attach', '-r', '127.0.0.1', '-b', busid], 5000);
  const verify = await runCmd('usbip', ['port'], 2000);
  if (verify.includes(busid) || /Port\s+\d+:/i.test(verify)) {
    usbipAttachedBusId = busid;
    console.log(`[USB/IP-AUTO] Attached remote USB device bus ${busid} to Zorin automatically!`);
    runCmd('notify-send', ['Mission Deck USB/IP', `Attached remote USB device (${busid}) via 127.0.0.1`]).catch(() => {});
  } else {
    console.warn(`[USB/IP-AUTO] Auto-attach ${busid} skipped (run install-usbip-auto.sh once): ${res}`);
  }
}

function scheduleUsbipAutoAttach() {
  if (usbipAutoAttachTimer) clearTimeout(usbipAutoAttachTimer);
  usbipAutoAttachTimer = setTimeout(() => {
    autoAttachUsbip(1).catch(() => {});
  }, 1500);
}

function startLocalUsbipProxy() {
  const port = CFG.usbipProxyPort || 3240;
  const tcp = net.createServer((cli) => {
    cli.setNoDelay(true);
    if (!usbipWsSock || usbipWsSock.destroyed) {
      cli.destroy();
      return;
    }
    if (usbipLocalCli) {
      try { usbipLocalCli.destroy(); } catch {}
    }
    usbipLocalCli = cli;
    usbipTunnelSend(0x01, null); // OPEN session on ESP32

    cli.on('data', (chunk) => {
      usbipTunnelSend(0x02, chunk); // DATA -> ESP32
    });
    cli.on('close', () => {
      if (usbipLocalCli === cli) {
        usbipLocalCli = null;
        usbipTunnelSend(0x03, null); // CLOSE
      }
    });
    cli.on('error', () => {
      try { cli.destroy(); } catch {}
    });
  });
  tcp.on('error', (err) => {
    console.warn(`[USB/IP-PROXY] Port ${port} unavailable: ${err.message}`);
  });
  tcp.listen(port, '127.0.0.1', () => {
    console.log(`[USB/IP-PROXY] Local USB/IP proxy listening on 127.0.0.1:${port} (use: usbip list -r 127.0.0.1)`);
  });
  setInterval(() => {
    if (usbipWsSock && !usbipWsSock.destroyed) {
      wsSendFrame(usbipWsSock, 0x09, Buffer.from('ping'));
    }
  }, 10000);
}

function saveConfigDisk() {
  try {
    const cfgPath = path.join(__dirname, 'config.json');
    fs.writeFileSync(cfgPath, JSON.stringify(CFG, null, 2));
  } catch (e) {
    console.warn(`[BRIDGE] saveConfig error: ${e.message}`);
  }
}

function targetHeaders() {
  const h = { 'Content-Type': 'application/json' };
  if (IS_CLOUD && CFG.apiToken) h.Authorization = `Bearer ${CFG.apiToken}`;
  return h;
}

function telemetryEndpoint() {
  return IS_CLOUD
    ? `${CFG.relayUrl}/api/deck/${encodeURIComponent(CFG.deviceId)}/telemetry`
    : `${CFG.esp32Url}/api/telemetry`;
}

function actionsEndpoint(since) {
  return IS_CLOUD
    ? `${CFG.relayUrl}/api/deck/${encodeURIComponent(CFG.deviceId)}/actions?since=${since}`
    : `${CFG.esp32Url}/api/actions?since=${since}`;
}

function runCmd(bin, args, timeout = 1500) {
  return new Promise((resolve) => {
    execFile(bin, args, { timeout }, (err, stdout) => {
      resolve(err ? '' : String(stdout || '').trim());
    });
  });
}

// ---------------------------------------------------------------------------
// 1. Server Telemetry Collector

let prevCpuTimes = null;
function readCpuPct() {
  const cpus = os.cpus();
  let idle = 0, total = 0;
  for (const c of cpus) {
    idle += c.times.idle;
    total += c.times.user + c.times.nice + c.times.sys + c.times.idle + c.times.irq;
  }
  if (!prevCpuTimes) {
    prevCpuTimes = { idle, total };
    return 0;
  }
  const dIdle = idle - prevCpuTimes.idle;
  const dTotal = total - prevCpuTimes.total;
  prevCpuTimes = { idle, total };
  return dTotal > 0 ? Math.max(0, Math.min(100, ((dTotal - dIdle) / dTotal) * 100)) : 0;
}

function readCpuTemp() {
  // 1. Prefer real CPU package sensors in /sys/class/hwmon (coretemp, k10temp, zenpower)
  try {
    const hw = '/sys/class/hwmon';
    if (fs.existsSync(hw)) {
      const preferred = ['coretemp', 'k10temp', 'zenpower', 'cpu_thermal', 'soc_thermal'];
      for (const entry of fs.readdirSync(hw)) {
        const dir = path.join(hw, entry);
        const namePath = path.join(dir, 'name');
        const tPath = path.join(dir, 'temp1_input');
        if (!fs.existsSync(namePath) || !fs.existsSync(tPath)) continue;
        const name = fs.readFileSync(namePath, 'utf8').trim().toLowerCase();
        if (preferred.some((p) => name.includes(p))) {
          const val = Number(fs.readFileSync(tPath, 'utf8').trim());
          if (Number.isFinite(val) && val > 1000) return val / 1000;
        }
      }
    }
  } catch {}

  // 2. Next prefer x86_pkg_temp / cpu-thermal in /sys/class/thermal (avoid acpitz ambient!)
  try {
    const base = '/sys/class/thermal';
    if (!fs.existsSync(base)) return 0;
    let fallback = 0;
    for (const entry of fs.readdirSync(base)) {
      if (!entry.startsWith('thermal_zone')) continue;
      const zdir = path.join(base, entry);
      const tPath = path.join(zdir, 'temp');
      const typePath = path.join(zdir, 'type');
      if (!fs.existsSync(tPath)) continue;
      const val = Number(fs.readFileSync(tPath, 'utf8').trim());
      if (!Number.isFinite(val) || val <= 1000) continue;
      const ztype = fs.existsSync(typePath) ? fs.readFileSync(typePath, 'utf8').trim().toLowerCase() : '';
      if (ztype.includes('pkg') || ztype.includes('cpu') || ztype.includes('core') || ztype.includes('soc')) {
        return val / 1000;
      }
      if (!fallback) fallback = val / 1000;
    }
    return fallback;
  } catch {}
  return 0;
}

let prevNet = null;
function readNetKbps() {
  try {
    if (!fs.existsSync('/proc/net/dev')) return { rx: 0, tx: 0 };
    const lines = fs.readFileSync('/proc/net/dev', 'utf8').split('\n').slice(2);
    let rx = 0, tx = 0;
    for (const line of lines) {
      const m = line.trim().match(/^([^:]+):\s*(.+)$/);
      if (!m || m[1] === 'lo') continue;
      const cols = m[2].trim().split(/\s+/);
      rx += Number(cols[0] || 0);
      tx += Number(cols[8] || 0);
    }
    const now = Date.now();
    if (!prevNet) {
      prevNet = { rx, tx, ts: now };
      return { rx: 0, tx: 0 };
    }
    const dt = Math.max(0.2, (now - prevNet.ts) / 1000);
    const out = {
      rx: Math.max(0, (rx - prevNet.rx) / 1024 / dt),
      tx: Math.max(0, (tx - prevNet.tx) / 1024 / dt),
    };
    prevNet = { rx, tx, ts: now };
    return out;
  } catch {
    return { rx: 0, tx: 0 };
  }
}

async function readDiskRoot() {
  const out = await runCmd('df', ['-BG', '/']);
  const lines = out.split('\n');
  if (lines.length >= 2) {
    const cols = lines[1].trim().split(/\s+/);
    return {
      total: parseFloat(cols[1]) || 0,
      used: parseFloat(cols[2]) || 0,
      pct: parseFloat(cols[4]) || 0,
    };
  }
  return { used: 0, total: 0, pct: 0 };
}

function formatUptime(sec) {
  const d = Math.floor(sec / 86400);
  const h = Math.floor((sec % 86400) / 3600);
  const m = Math.floor((sec % 3600) / 60);
  if (d > 0) return `Up ${d}d ${h}h`;
  if (h > 0) return `Up ${h}h ${m}m`;
  return `Up ${m}m`;
}

function getLocalIp() {
  const ifaces = os.networkInterfaces();
  for (const list of Object.values(ifaces)) {
    for (const iface of list || []) {
      if (iface.family === 'IPv4' && !iface.internal) return iface.address;
    }
  }
  return '127.0.0.1';
}

async function collectServices() {
  const results = [];
  for (const svc of CFG.services || []) {
    let active = false;
    let status = 'STOPPED';
    if (svc.systemd) {
      const out = await runCmd('systemctl', ['is-active', svc.systemd]);
      active = out === 'active';
      status = active ? 'ACTIVE' : (out ? out.toUpperCase() : 'INACTIVE');
    } else if (svc.process) {
      const out = await runCmd('pgrep', ['-f', svc.process]);
      active = out.length > 0;
      status = active ? 'RUNNING' : 'STOPPED';
    }
    results.push({ name: svc.name, status, active, detail: '' });
  }
  return results;
}

// ---------------------------------------------------------------------------
// 2. AI Agents Collector (Antigravity + OpenCode)

function collectAntigravityAgents() {
  const brainDir = path.join(os.homedir(), '.gemini', 'antigravity', 'brain');
  if (!fs.existsSync(brainDir)) return [];

  const dirs = [];
  try {
    for (const entry of fs.readdirSync(brainDir)) {
      const logPath = path.join(brainDir, entry, '.system_generated', 'logs', 'transcript.jsonl');
      if (fs.existsSync(logPath)) {
        dirs.push({ id: entry, logPath, mtimeMs: fs.statSync(logPath).mtimeMs });
      }
    }
  } catch {
    return [];
  }

  dirs.sort((a, b) => b.mtimeMs - a.mtimeMs);
  const agents = [];

  for (const d of dirs.slice(0, 3)) {
    const ageSec = Math.floor((Date.now() - d.mtimeMs) / 1000);
    if (ageSec > 300) continue; // Hide conversations idle for > 5 minutes

    let state = ageSec < 12 ? 'RUNNING' : 'IDLE';
    let model = 'Antigravity';
    let title = `AGY ${d.id.slice(0, 8)}`;
    let focus = ageSec < 12 ? 'Processing task...' : `Updated ${ageSec}s ago`;
    let promptTitle = '';
    let promptDetail = '';
    let approvalId = '';

    try {
      const stat = fs.statSync(d.logPath);
      const readSize = Math.min(stat.size, 32768);
      const fd = fs.openSync(d.logPath, 'r');
      const buf = Buffer.alloc(readSize);
      fs.readSync(fd, buf, 0, readSize, stat.size - readSize);
      fs.closeSync(fd);
      const lines = buf.toString('utf8').split('\n').filter(Boolean).slice(-6);
      for (const line of lines) {
        try {
          const obj = JSON.parse(line);
          if (obj.model) model = String(obj.model).slice(0, 22);
          if (obj.type === 'PLANNER_RESPONSE' && obj.status === 'RUNNING') state = 'THINKING';
          if (Array.isArray(obj.tool_calls)) {
            for (const tc of obj.tool_calls) {
              if (tc.name === 'update_focus' && tc.args?.focus) {
                focus = String(tc.args.focus).replace(/^"|"$/g, '').slice(0, 90);
              }
              if (tc.name === 'ask_question' && ageSec < 300) {
                state = 'WAITING_APPROVAL';
                promptTitle = 'Antigravity requires your input:';
                promptDetail = 'Review question or tap Approve / Reject';
                approvalId = `agy-${d.id.slice(0, 8)}-${obj.step_index || 0}`;
              }
              if (tc.name === 'run_command' && obj.status === 'WAITING_FOR_USER') {
                state = 'WAITING_APPROVAL';
                promptTitle = 'Command Approval Required:';
                promptDetail = String(tc.args?.CommandLine || '').replace(/^"|"$/g, '').slice(0, 150);
                approvalId = `agy-${d.id.slice(0, 8)}-${obj.step_index || 0}`;
              }
            }
          }
        } catch {}
      }
    } catch {}

    agents.push({
      id: `agy-${d.id.slice(0, 12)}`,
      source: 'ANTIGRAVITY',
      title,
      model,
      state,
      focus,
      elapsed_sec: ageSec,
      prompt_title: promptTitle,
      prompt_detail: promptDetail,
      approval_id: approvalId,
    });
  }
  return agents;
}

function loadOpenCodeAuthHeader() {
  let pwd = process.env.OPENCODE_SERVER_PASSWORD || CFG.opencodePassword || '';
  if (!pwd) {
    try {
      const envPath = path.join(os.homedir(), '.config', 'opencode', 'server.env');
      if (fs.existsSync(envPath)) {
        const lines = fs.readFileSync(envPath, 'utf8').split('\n');
        for (const line of lines) {
          const m = line.trim().match(/^OPENCODE_SERVER_PASSWORD=(.+)$/);
          if (m) {
            pwd = m[1].trim().replace(/^["']|["']$/g, '');
            break;
          }
        }
      }
    } catch {}
  }
  if (!pwd) return {};
  return { Authorization: `Basic ${Buffer.from(`opencode:${pwd}`).toString('base64')}` };
}

async function fetchJsonQuick(url, timeoutMs = 1200, extraHeaders = {}) {
  const ctrl = new AbortController();
  const t = setTimeout(() => ctrl.abort(), timeoutMs);
  try {
    const res = await fetch(url, { signal: ctrl.signal, headers: extraHeaders });
    if (!res.ok) return null;
    const ct = res.headers.get('content-type') || '';
    if (!ct.includes('json')) return null;
    return await res.json();
  } catch {
    return null;
  } finally {
    clearTimeout(t);
  }
}

async function collectOpenCodeAgents() {
  const agents = [];
  if (CFG.opencodeApiUrl) {
    const base = CFG.opencodeApiUrl.replace(/\/+$/, '');
    const ocHeaders = loadOpenCodeAuthHeader();

    // Try OpenCode v2.x API (/api/session, /api/session/active, /api/permission/request) first
    const [v2SessionsEnv, v2ActiveEnv, v2ProjectsEnv, v2PermsEnv] = await Promise.all([
      fetchJsonQuick(`${base}/api/session`, 1200, ocHeaders),
      fetchJsonQuick(`${base}/api/session/active`, 1200, ocHeaders),
      fetchJsonQuick(`${base}/api/project`, 1200, ocHeaders),
      fetchJsonQuick(`${base}/api/permission/request`, 1200, ocHeaders),
    ]);

    if (v2SessionsEnv && (Array.isArray(v2SessionsEnv.data) || Array.isArray(v2SessionsEnv))) {
      const v2Sessions = Array.isArray(v2SessionsEnv.data) ? v2SessionsEnv.data : v2SessionsEnv;
      const sessionsById = new Map();
      const dirs = new Set();
      for (const s of v2Sessions) {
        if (s?.id) sessionsById.set(s.id, s);
        if (s?.location?.directory) {
          dirs.add(s.location.directory);
          OC_SESS_DIR.set(s.id, s.location.directory);
        }
      }
      const v2Projects = Array.isArray(v2ProjectsEnv?.data) ? v2ProjectsEnv.data : (Array.isArray(v2ProjectsEnv) ? v2ProjectsEnv : []);
      for (const p of v2Projects) {
        if (p?.worktree && p.worktree !== '/') dirs.add(p.worktree);
      }

      const activeIds = new Set();
      const activeData = v2ActiveEnv?.data ?? v2ActiveEnv;
      if (Array.isArray(activeData)) {
        for (const a of activeData) {
          if (typeof a === 'string') activeIds.add(a);
          else if (a?.id) activeIds.add(a.id);
          else if (a?.sessionID) activeIds.add(a.sessionID);
        }
      } else if (activeData && typeof activeData === 'object') {
        for (const sid of Object.keys(activeData)) activeIds.add(sid);
      }

      const pendingBySession = new Map();
      const nowTs = Date.now();
      const addPerms = (env, fallbackDir) => {
        const list = Array.isArray(env?.data) ? env.data : (Array.isArray(env) ? env : []);
        const dir = env?.location?.directory || fallbackDir || '';
        for (const perm of list) {
          if (!perm?.id) continue;
          const prevDec = DECISIONS.get(perm.id);
          if (prevDec && (nowTs - prevDec.ts) < 20000) continue;
          const sid = perm.sessionID || perm.sessionId || perm.id;
          if (dir) {
            OC_PERM_DIR.set(perm.id, dir);
            OC_SESS_DIR.set(sid, dir);
          }
          if (!pendingBySession.has(sid)) {
            pendingBySession.set(sid, { perm, dir });
          }
        }
      };
      addPerms(v2PermsEnv, '');
      await Promise.all(Array.from(dirs).slice(0, 6).map(async (dir) => {
        const q = `directory=${encodeURIComponent(dir)}`;
        const pEnv = await fetchJsonQuick(`${base}/api/permission/request?${q}`, 900, ocHeaders);
        addPerms(pEnv, dir);
      }));

      // 1. Pending approvals first
      const addedIds = new Set();
      for (const [sid, { perm, dir }] of pendingBySession.entries()) {
        const s = sessionsById.get(sid);
        const title = String(s?.title || path.basename(dir || '') || 'OpenCode').replace(/^Title:\s*/i, '').slice(0, 44);
        const modelStr = typeof s?.model === 'string'
          ? s.model
          : (s?.model?.id || s?.model?.modelID || s?.model?.name || 'OpenCode');
        const parts = [];
        if (perm.metadata?.description) parts.push(String(perm.metadata.description));
        if (perm.metadata?.command) parts.push(String(perm.metadata.command));
        if (perm.metadata?.filepath) parts.push(String(perm.metadata.filepath));
        if (Array.isArray(perm.resources) && perm.resources.length) {
          const resStr = perm.resources.join('\n');
          if (!parts.some((p) => p.includes(resStr))) parts.push(resStr);
        }
        if (Array.isArray(perm.patterns) && perm.patterns.length) {
          const pat = perm.patterns.join(', ');
          if (!parts.some((p) => p.includes(pat))) parts.push(pat);
        }
        const permAction = perm.action || perm.permission || perm.type || 'Permission';
        const cmdDetail = parts.join('\n') || perm.title || permAction || 'Permission requested';
        agents.push({
          id: String(sid).slice(0, 38),
          source: 'OPENCODE',
          title,
          model: String(modelStr).slice(0, 22),
          state: 'WAITING_APPROVAL',
          focus: String(cmdDetail).replace(/\s+/g, ' ').slice(0, 90),
          elapsed_sec: 0,
          prompt_title: `OpenCode: ${permAction}`,
          prompt_detail: String(cmdDetail).slice(0, 250),
          approval_id: String(perm.id).slice(0, 38),
        });
        addedIds.add(sid);
      }

      // 2. Active & recent non-archived sessions (updated within 15 minutes)
      const sorted = Array.from(sessionsById.values())
        .filter((s) => s?.id && !s?.time?.archived)
        .sort((a, b) => Number(b?.time?.updated || 0) - Number(a?.time?.updated || 0));

      for (const s of sorted) {
        if (agents.length >= 4) break;
        if (addedIds.has(s.id)) continue;
        const updatedMs = Number(s.time?.updated || 0);
        const busyMs = Number(s.time?.busy || 0);
        const idleMs = Number(s.time?.idle || 0);
        const isBusy = activeIds.has(s.id) || (busyMs > 0 && busyMs > idleMs);
        const ageSec = updatedMs ? Math.max(0, Math.floor((nowTs - updatedMs) / 1000)) : 9999;
        if (!isBusy && ageSec > 900) continue;

        const modelStr = typeof s.model === 'string'
          ? s.model
          : (s.model?.id || s.model?.modelID || s.model?.name || 'OpenCode');
        const st = isBusy
          ? (s.agent === 'build' ? 'BUILDING' : 'RUNNING')
          : (s.outcome === 'failed' ? 'ERROR' : (ageSec < 60 && s.outcome === 'succeeded' ? 'DONE' : 'IDLE'));
        const title = String(s.title || 'OpenCode Session').replace(/^Title:\s*/i, '').slice(0, 44);
        const dirName = s.location?.directory ? path.basename(s.location.directory) : '';
        const focus = isBusy
          ? `Running (${s.agent || 'agent'})${dirName ? ' · ' + dirName : ''}`
          : `${s.outcome === 'succeeded' ? 'Completed' : 'Updated'} ${ageSec < 60 ? ageSec + 's' : Math.floor(ageSec / 60) + 'm'} ago${dirName ? ' · ' + dirName : ''}`;
        agents.push({
          id: String(s.id).slice(0, 38),
          source: 'OPENCODE',
          title,
          model: String(modelStr).slice(0, 22),
          state: st,
          focus: focus.slice(0, 90),
          elapsed_sec: ageSec,
          prompt_title: '',
          prompt_detail: '',
          approval_id: '',
        });
        addedIds.add(s.id);
      }
      return agents;
    }

    // Legacy OpenCode v1 fallback (/project, /session, /permission)
    const dirs = new Set([path.join(os.homedir(), '.opencode')]);

    // 1. Discover all OpenCode project worktrees + session directories
    const [projects, rootSessions] = await Promise.all([
      fetchJsonQuick(`${base}/project`),
      fetchJsonQuick(`${base}/session`),
    ]);
    if (Array.isArray(projects)) {
      for (const p of projects) {
        if (p?.worktree && p.worktree !== '/') dirs.add(p.worktree);
      }
    }
    const sessionsById = new Map();
    if (Array.isArray(rootSessions)) {
      for (const s of rootSessions) {
        if (s?.id) sessionsById.set(s.id, s);
        if (s?.directory) dirs.add(s.directory);
      }
    }

    // 2. Query /permission?directory=... and /session/status?directory=... for every workspace
    const pendingBySession = new Map();
    const statusBySession = new Map();
    await Promise.all(Array.from(dirs).map(async (dir) => {
      const q = `directory=${encodeURIComponent(dir)}`;
      const [perms, stMap, dirSessions] = await Promise.all([
        fetchJsonQuick(`${base}/permission?${q}`),
        fetchJsonQuick(`${base}/session/status?${q}`),
        fetchJsonQuick(`${base}/session?${q}`),
      ]);
      if (Array.isArray(dirSessions)) {
        for (const s of dirSessions.slice(0, 4)) {
          if (s?.id && !sessionsById.has(s.id)) sessionsById.set(s.id, s);
          if (s?.id) OC_SESS_DIR.set(s.id, dir);
        }
      }
      if (stMap && typeof stMap === 'object') {
        for (const [sid, info] of Object.entries(stMap)) {
          statusBySession.set(sid, info?.type || 'busy');
          OC_SESS_DIR.set(sid, dir);
        }
      }
      if (Array.isArray(perms)) {
        const nowTs = Date.now();
        for (const perm of perms) {
          if (!perm?.id) continue;
          const prevDec = DECISIONS.get(perm.id);
          if (prevDec && (nowTs - prevDec.ts) < 20000) continue;
          const sid = perm.sessionID || perm.id;
          OC_PERM_DIR.set(perm.id, dir);
          OC_SESS_DIR.set(sid, dir);
          if (!pendingBySession.has(sid)) {
            pendingBySession.set(sid, { perm, dir });
          }
        }
      }
    }));

    // 3. Build agent list: pending approvals FIRST so Mimo 720-S popup triggers immediately!
    const addedIds = new Set();
    for (const [sid, { perm, dir }] of pendingBySession.entries()) {
      const s = sessionsById.get(sid);
      const title = String(s?.title || path.basename(dir) || 'OpenCode').replace(/^Title:\s*/i, '').slice(0, 44);
      const modelStr = typeof s?.model === 'string'
        ? s.model
        : (s?.model?.modelID || s?.model?.name || s?.model?.id || 'OpenCode-Local');
      const parts = [];
      if (perm.metadata?.description) parts.push(String(perm.metadata.description));
      if (perm.metadata?.command) parts.push(String(perm.metadata.command));
      if (perm.metadata?.filepath) parts.push(String(perm.metadata.filepath));
      if (Array.isArray(perm.patterns) && perm.patterns.length) {
        const pat = perm.patterns.join(', ');
        if (!parts.some((p) => p.includes(pat))) parts.push(pat);
      }
      const cmdDetail = parts.join('\n') || perm.permission || 'Permission requested';
      agents.push({
        id: String(sid).slice(0, 38),
        source: 'OPENCODE',
        title,
        model: String(modelStr).slice(0, 22),
        state: 'WAITING_APPROVAL',
        focus: String(cmdDetail).replace(/\s+/g, ' ').slice(0, 90),
        elapsed_sec: 0,
        prompt_title: `OpenCode: ${perm.permission || 'Permission'}`,
        prompt_detail: String(cmdDetail).slice(0, 250),
        approval_id: String(perm.id).slice(0, 38),
      });
      addedIds.add(sid);
    }

    // 4. Add remaining recent OpenCode sessions (only active or updated within last 5 minutes)
    const sortedSessions = Array.from(sessionsById.values())
      .sort((a, b) => Number(b?.time?.updated || 0) - Number(a?.time?.updated || 0));
    for (const s of sortedSessions) {
      if (agents.length >= 4) break;
      if (!s?.id || addedIds.has(s.id)) continue;
      const modelStr = typeof s.model === 'string'
        ? s.model
        : (s.model?.modelID || s.model?.name || s.model?.id || 'OpenCode-Local');
      const updatedMs = Number(s.time?.updated || 0);
      const ageSec = updatedMs ? Math.max(0, Math.floor((Date.now() - updatedMs) / 1000)) : 9999;
      const liveType = statusBySession.get(s.id);
      if (!liveType && ageSec > 300) continue;
      const st = liveType === 'busy'
        ? 'RUNNING'
        : (liveType === 'retry' ? 'THINKING' : (updatedMs && ageSec < 20 ? 'RUNNING' : 'IDLE'));
      const title = String(s.title || 'OpenCode Session').replace(/^Title:\s*/i, '').slice(0, 44);
      agents.push({
        id: String(s.id).slice(0, 38),
        source: 'OPENCODE',
        title,
        model: String(modelStr).slice(0, 22),
        state: st,
        focus: String(s.focus || s.directory || 'OpenCode active').slice(0, 90),
        elapsed_sec: ageSec,
        prompt_title: '',
        prompt_detail: '',
        approval_id: '',
      });
      addedIds.add(s.id);
    }
  }

  if (agents.length === 0 && !CFG.opencodeApiUrl) {
    const pid = await runCmd('pgrep', ['-f', 'opencode']);
    if (pid) {
      agents.push({
        id: 'oc-process',
        source: 'OPENCODE',
        title: 'OpenCode CLI',
        model: 'Qwen-Local',
        state: 'RUNNING',
        focus: 'OpenCode process active on server',
        elapsed_sec: 0,
        prompt_title: '',
        prompt_detail: '',
        approval_id: '',
      });
    }
  }
  return agents;
}

// ---------------------------------------------------------------------------
// 3. Action Executor (Approve / Reject / Stop from Mimo 720s)

async function executeAction(act) {
  console.log(`[ACTION #${act.seq}] ${act.action.toUpperCase()} -> ${act.source} (${act.agent_id})`);

  if (act.approval_id) {
    DECISIONS.set(act.approval_id, { action: act.action, ts: Date.now() });
  }

  if (act.action === 'svc_logs' || act.action === 'svc_restart' || act.action === 'svc_stop' || act.action === 'svc_start') {
    const svcName = String(act.payload || act.agent_id || '').trim();
    const svcObj = (CFG.services || []).find((s) => s.name === svcName);
    const userUnit = svcObj?.userSystemd || (svcName === 'opencode' ? 'opencode-web.service' : '');
    const sysUnit = svcObj?.systemd || '';
    const op = act.action.replace('svc_', '');
    let outLines = [];

    if (op === 'logs') {
      let raw = '';
      if (userUnit) {
        raw = await runCmd('journalctl', ['--user', '-u', userUnit, '-n', '10', '--no-pager', '-o', 'cat'], 2500);
      } else if (sysUnit) {
        raw = await runCmd('journalctl', ['-u', sysUnit, '-n', '10', '--no-pager', '-o', 'cat'], 2500);
        if (!raw) raw = await runCmd('systemctl', ['status', sysUnit, '--no-pager', '-n', '8'], 2500);
      } else if (svcObj?.process) {
        raw = await runCmd('pgrep', ['-af', svcObj.process], 1500);
      }
      outLines = raw
        ? raw.split('\n').filter(Boolean).slice(-8).map((l) => l.slice(0, 90))
        : [`No recent logs for ${svcName}`];
    } else {
      let okMsg = '';
      if (userUnit) {
        const r = await runCmd('systemctl', ['--user', op, userUnit], 5000);
        okMsg = `[OK] systemctl --user ${op} ${userUnit} ${r}`;
      } else if (sysUnit) {
        const r = await runCmd('sudo', ['-n', 'systemctl', op, sysUnit], 5000);
        const st = await runCmd('systemctl', ['is-active', sysUnit], 1500);
        okMsg = `[SYS] ${op} ${sysUnit} -> status: ${st || r || 'requires sudoers'}`;
      } else if (svcObj?.process && op === 'stop') {
        await runCmd('pkill', ['-f', svcObj.process], 2000);
        okMsg = `[OK] Stopped process ${svcObj.process}`;
      } else {
        okMsg = `[INFO] ${svcName}: ${op} not configured`;
      }
      outLines = [okMsg.slice(0, 90)];
      console.log(`[SVC] ${okMsg}`);
    }
    lastServiceLog = { name: svcName, lines: outLines, ts: Date.now() };
    pushTelemetry().catch(() => {});
    return;
  }

  if (act.action === 'sched_toggle') {
    const idx = Number(act.payload);
    if (Array.isArray(CFG.schedule) && idx >= 0 && idx < CFG.schedule.length) {
      const cur = CFG.schedule[idx].enabled !== false;
      CFG.schedule[idx].enabled = !cur;
      saveConfigDisk();
      console.log(`[SCHED] #${idx} "${CFG.schedule[idx].title}" -> ${CFG.schedule[idx].enabled ? 'ON' : 'OFF'}`);
    }
    pushTelemetry().catch(() => {});
    return;
  }

  if (HOOK_AGENTS.has(act.agent_id)) {
    const a = HOOK_AGENTS.get(act.agent_id);
    a.state = act.action === 'approve' ? 'RUNNING' : 'IDLE';
    a.prompt_title = '';
    a.prompt_detail = '';
    a.focus = `${act.action.toUpperCase()} received from Mission Deck`;
    a._expiresAt = Date.now() + (act.action === 'approve' ? 60000 : 12000);
  }

  if (act.source === 'OPENCODE' && CFG.opencodeApiUrl) {
    const base = CFG.opencodeApiUrl.replace(/\/+$/, '');
    const sid = String(act.agent_id || '').replace(/^oc-/, '');
    const dir = OC_PERM_DIR.get(act.approval_id) || OC_SESS_DIR.get(sid) || path.join(os.homedir(), '.opencode');
    const q = `directory=${encodeURIComponent(dir)}`;
    const ocHeaders = { 'Content-Type': 'application/json', ...loadOpenCodeAuthHeader() };
    try {
      if (act.action === 'stop' && sid) {
        // Try OpenCode v2.x /api/session/{id}/interrupt first, fallback to legacy /session/{id}/abort
        let res = await fetch(`${base}/api/session/${encodeURIComponent(sid)}/interrupt`, {
          method: 'POST',
          headers: ocHeaders,
          body: '{}',
        });
        if (res.status === 404) {
          res = await fetch(`${base}/session/${encodeURIComponent(sid)}/abort?${q}`, {
            method: 'POST',
            headers: ocHeaders,
            body: '{}',
          });
        }
        console.log(`[OPENCODE] stop/interrupt ${sid} -> HTTP ${res.status}`);
      } else if (act.approval_id) {
        const replyVal = act.action === 'approve' ? 'once' : 'reject';
        // OpenCode v2.6.6+ uses {"decision": "once"|"always"|"reject"} -> HTTP 204
        let res = sid
          ? await fetch(`${base}/api/session/${encodeURIComponent(sid)}/permission/${encodeURIComponent(act.approval_id)}/reply`, {
              method: 'POST',
              headers: ocHeaders,
              body: JSON.stringify({ decision: replyVal }),
            })
          : { status: 404 };
        if (res.status === 404) {
          // Legacy OpenCode v1 fallback
          res = await fetch(`${base}/permission/${encodeURIComponent(act.approval_id)}/reply?${q}`, {
            method: 'POST',
            headers: ocHeaders,
            body: JSON.stringify({ reply: replyVal }),
          });
        }
        console.log(`[OPENCODE] permission ${act.approval_id} decision=${replyVal} -> HTTP ${res.status}`);
      }
    } catch (e) {
      console.warn(`[OPENCODE] action error: ${e.message}`);
    }
  }

  const customMap = {
    approve: CFG.actions?.antigravityApproveCmd,
    reject: CFG.actions?.antigravityRejectCmd,
    stop: CFG.actions?.antigravityStopCmd,
  };
  if (customMap[act.action]) {
    runCmd('sh', ['-c', customMap[act.action]], 3000);
  }

  runCmd('notify-send', [
    'Mission Deck',
    `${act.action.toUpperCase()} -> ${act.source} (${act.agent_id})`,
  ]).catch(() => {});

  // Immediately refresh cached telemetry so ESP32-S3 does not see stale approval on next poll
  pushTelemetry().catch(() => {});
}

// ---------------------------------------------------------------------------
// 4. Local Hook API (for OpenCode plugins & custom scripts)

function startHookServer() {
  const port = CFG.hookPort || 8787;
  const srv = http.createServer((req, res) => {
    res.setHeader('Content-Type', 'application/json');
    if (req.method === 'POST' && req.url === '/hook/agent') {
      let raw = '';
      req.on('data', (c) => { raw += c; });
      req.on('end', () => {
        try {
          const data = JSON.parse(raw);
          const id = data.id || `hook-${Date.now()}`;
          HOOK_AGENTS.set(id, {
            id,
            source: data.source || 'OPENCODE',
            title: data.title || 'AI Agent',
            model: data.model || 'Local',
            state: data.state || 'RUNNING',
            focus: data.focus || '',
            elapsed_sec: data.elapsed_sec || 0,
            prompt_title: data.prompt_title || '',
            prompt_detail: data.prompt_detail || '',
            approval_id: data.approval_id || id,
            _expiresAt: Date.now() + 300000,
          });
          res.end(JSON.stringify({ ok: true, id }));
        } catch {
          res.statusCode = 400;
          res.end(JSON.stringify({ ok: false, error: 'Bad JSON' }));
        }
      });
      return;
    }

    if (req.method === 'GET' && req.url?.startsWith('/hook/decision/')) {
      const approvalId = decodeURIComponent(req.url.slice('/hook/decision/'.length));
      res.end(JSON.stringify({ ok: true, decision: DECISIONS.get(approvalId) || null }));
      return;
    }

    if (req.method === 'GET' && (req.url === '/api/telemetry' || /^\/api\/deck\/[^/]+\/telemetry/.test(req.url || ''))) {
      // Protect remote Cloudflare Tunnel requests with Bearer API Token
      if (req.headers['cf-connecting-ip'] && CFG.apiToken) {
        const auth = String(req.headers.authorization || '');
        if (auth !== `Bearer ${CFG.apiToken}`) {
          res.statusCode = 401;
          res.end(JSON.stringify({ ok: false, error: 'Unauthorized' }));
          return;
        }
      }
      res.end(JSON.stringify({
        ok: true,
        online: Boolean(lastTelemetryPayload),
        deviceId: CFG.deviceId,
        telemetry: lastTelemetryPayload,
      }));
      return;
    }

    if (req.method === 'POST' && (req.url === '/api/action' || /^\/api\/deck\/[^/]+\/action/.test(req.url || ''))) {
      if (req.headers['cf-connecting-ip'] && CFG.apiToken) {
        const auth = String(req.headers.authorization || '');
        if (auth !== `Bearer ${CFG.apiToken}`) {
          res.statusCode = 401;
          res.end(JSON.stringify({ ok: false, error: 'Unauthorized' }));
          return;
        }
      }
      let raw = '';
      req.on('data', (c) => { raw += c; });
      req.on('end', async () => {
        try {
          const body = JSON.parse(raw || '{}');
          await executeAction(body);
          res.end(JSON.stringify({ ok: true }));
        } catch (e) {
          res.statusCode = 400;
          res.end(JSON.stringify({ ok: false, error: e.message }));
        }
      });
      return;
    }

    res.end(JSON.stringify({
      ok: true,
      service: 'mission-deck-bridge',
      mode: IS_CLOUD ? 'cloud' : 'lan',
      deviceId: CFG.deviceId,
      usbip_remote_online: Boolean(usbipWsSock && !usbipWsSock.destroyed),
      usbip_attached_busid: usbipAttachedBusId || null,
      usbip_auto_attach: CFG.usbipAutoAttach !== false,
      target: IS_CLOUD ? telemetryEndpoint() : `http://${getLocalIp()}:${port}/api/deck/${CFG.deviceId}/telemetry`,
    }));
  });
  srv.on('upgrade', (req, socket, head) => {
    const u = req.url || '';
    if (u.startsWith('/ws/terminal')) {
      handleTerminalWsUpgrade(req, socket, head);
    } else if (u.startsWith('/ws/usbip')) {
      handleUsbipWsUpgrade(req, socket, head);
    } else {
      socket.destroy();
    }
  });
  srv.listen(port, '0.0.0.0', () => {
    console.log(`[BRIDGE] Local LAN + Hook API: http://0.0.0.0:${port} (LAN IP: http://${getLocalIp()}:${port})`);
  });
}

// ---------------------------------------------------------------------------
// 5. Main Loops

async function pushTelemetry() {
  const now = new Date();
  const hh = String(now.getHours()).padStart(2, '0');
  const mm = String(now.getMinutes()).padStart(2, '0');
  const dateStr = now.toLocaleDateString('en-US', { weekday: 'short', month: 'short', day: 'numeric' });

  const totalMem = os.totalmem() / (1024 ** 3);
  const usedMem = (os.totalmem() - os.freemem()) / (1024 ** 3);
  const disk = await readDiskRoot();
  const net = readNetKbps();
  const services = await collectServices();

  // Auto-prune expired hook agents so old test/completed items never linger
  const nowMs = Date.now();
  for (const [hid, ha] of HOOK_AGENTS.entries()) {
    if (ha._expiresAt && nowMs > ha._expiresAt) {
      HOOK_AGENTS.delete(hid);
    }
  }
  const activeHooks = Array.from(HOOK_AGENTS.values()).map(({ _expiresAt, ...clean }) => clean);

  const mergedAgents = [
    ...activeHooks,
    ...(await collectOpenCodeAgents()),
    ...collectAntigravityAgents(),
  ].slice(0, 8);

  const payload = {
    system: {
      hostname: os.hostname(),
      clock: `${hh}:${mm}`,
      date: dateStr,
      uptime: formatUptime(os.uptime()),
      ip: getLocalIp(),
      cpu_pct: Number(readCpuPct().toFixed(1)),
      cpu_temp: Number(readCpuTemp().toFixed(1)),
      load_1m: Number(os.loadavg()[0].toFixed(2)),
      ram_used_gb: Number(usedMem.toFixed(1)),
      ram_total_gb: Number(totalMem.toFixed(1)),
      ram_pct: Number(((usedMem / Math.max(0.1, totalMem)) * 100).toFixed(1)),
      disk_used_gb: disk.used,
      disk_total_gb: disk.total,
      disk_pct: disk.pct,
      net_rx_kbps: Number(net.rx.toFixed(1)),
      net_tx_kbps: Number(net.tx.toFixed(1)),
    },
    services,
    schedule: (CFG.schedule || []).map((s) => ({ ...s, enabled: s.enabled !== false })),
    service_log: lastServiceLog.name ? lastServiceLog : undefined,
    agents: mergedAgents,
  };

  lastTelemetryPayload = payload;

  // In LAN mode, ESP32-S3 pulls directly from http://<zorin-ip>:8787 (zero Cloudflare requests!).
  // Only push outward if Cloud mode is explicitly enabled (or optional pushToEsp32 in LAN mode).
  if (!IS_CLOUD && !CFG.pushToEsp32) return;
  if (IS_CLOUD && Date.now() < cloudBackoffUntil) return;

  try {
    const res = await fetch(telemetryEndpoint(), {
      method: 'POST',
      headers: targetHeaders(),
      body: JSON.stringify(payload),
    });
    if (!res.ok) {
      console.warn(`[BRIDGE] Push HTTP ${res.status}`);
      if (IS_CLOUD && (res.status === 429 || res.status >= 500)) {
        cloudBackoffUntil = Date.now() + 60000;
        console.warn('[BRIDGE] Cloud rate/quota error -> backing off 60s');
      }
    }
  } catch (err) {
    console.warn(`[BRIDGE] Push error: ${err.message}`);
  }
}

async function pollActions() {
  if (!IS_CLOUD && !CFG.pushToEsp32) return;
  if (IS_CLOUD && Date.now() < cloudBackoffUntil) return;
  try {
    const res = await fetch(actionsEndpoint(lastActionSeq), { headers: targetHeaders() });
    if (!res.ok) {
      if (IS_CLOUD && (res.status === 429 || res.status >= 500)) {
        cloudBackoffUntil = Date.now() + 60000;
      }
      return;
    }
    const data = await res.json();
    if (Array.isArray(data.actions)) {
      for (const act of data.actions) {
        if (act.seq > lastActionSeq) {
          lastActionSeq = act.seq;
          await executeAction(act);
        }
      }
    }
  } catch {}
}

if (DEMO_MODE) {
  HOOK_AGENTS.set('demo-oc-1', {
    id: 'demo-oc-1',
    source: 'OPENCODE',
    title: 'Qwen Firmware Builder',
    model: 'Qwen-2.5-Coder',
    state: 'WAITING_APPROVAL',
    focus: 'Waiting for command approval',
    elapsed_sec: 42,
    prompt_title: 'Command Approval Required:',
    prompt_detail: 'pio run -e esp32s3 && git push origin main',
    approval_id: 'demo-apr-001',
  });
  HOOK_AGENTS.set('demo-agy-1', {
    id: 'demo-agy-1',
    source: 'ANTIGRAVITY',
    title: 'Zorin Mission Control',
    model: 'Gemini-4',
    state: 'THINKING',
    focus: 'Analyzing systemd services & cloud relay...',
    elapsed_sec: 19,
    prompt_title: '',
    prompt_detail: '',
    approval_id: '',
  });
  console.log('[BRIDGE] DEMO MODE active');
}

startHookServer();
startLocalUsbipProxy();
console.log(`[BRIDGE] Mode=${IS_CLOUD ? 'CLOUDFLARE RELAY' : 'LOCAL LAN (PULL :8787)'} DeviceID=${CFG.deviceId}`);
pushTelemetry();
const pushMs = IS_CLOUD ? Math.max(10000, CFG.pushIntervalMs || 10000) : (CFG.pushIntervalMs || 2000);
const pollMs = IS_CLOUD ? Math.max(5000, CFG.pollActionIntervalMs || 5000) : (CFG.pollActionIntervalMs || 1500);
setInterval(pushTelemetry, pushMs);
if (IS_CLOUD || CFG.pushToEsp32) {
  setInterval(pollActions, pollMs);
}
