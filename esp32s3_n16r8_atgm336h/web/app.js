(() => {
'use strict';

/* ============================================================
 *  基础工具
 * ============================================================ */
const $ = s => document.querySelector(s);
const $$ = s => Array.from(document.querySelectorAll(s));
const pad = n => String(n).padStart(2, '0');
const DEMO = window.__DEMO__ === true || new URLSearchParams(location.search).has('demo');
const NO_NET = window.__NO_NET__ === true;
const PAGE = document.body.dataset.page || 'dashboard';

const FIXTEXT = ['未定位', 'GPS 定位', '差分定位', 'PPS 定位', 'RTK 固定', 'RTK 浮点', '估算', '手动', '模拟'];
const SYSNAME = { 1: 'GPS', 2: 'GLO', 3: 'GAL', 4: 'BDS', 5: 'QZSS', 6: 'GNSS' };
const SYSCOLOR = { 1: '#2563eb', 2: '#7c3aed', 3: '#0891b2', 4: '#d97706', 5: '#db2777', 6: '#64748b' };
const SRC_INFO = {
  PPS: ['PPS 硬件授时', '秒脉冲已锁定：系统时钟每秒在 PPS 上升沿对齐，精度 < 1 ms。'],
  NMEA: ['GPS 报文授时', '已用 NMEA 报文校时；接入 PPS 秒脉冲（GPIO16）后可提升到毫秒级精度。'],
  SNTP: ['网络临时授时', 'GPS 尚未定位，暂用网络时间兜底；GPS 定位后会自动切回 GPS 授时。'],
  RTC: ['RTC 保持（GPS 失锁）', 'GPS 报文中断，当前由内部时钟保持走时，等待重新定位。'],
  none: ['等待授时', '模块上电后通常需要 30–60 秒在室外空旷处完成首次定位（冷启动更久）。']
};
const SRC_NOTE = {
  PPS: '系统时钟由 GPS 秒脉冲每秒同步，可直接作为局域网 NTP 源。',
  NMEA: '当前仅用报文时间校时（约 ±100 ms）；把模块 PPS 接到 GPIO16 可达到毫秒级。',
  SNTP: '尚未获得 GPS 授时，暂用网络时间兜底；室外定位成功后自动切换为 GPS 时钟。',
  RTC: 'GPS 信号中断，内部时钟正在保持；请检查天线是否在室外开阔处。',
  none: '模块上电后通常需要 30–60 秒在室外空旷处完成首次定位（冷启动更久）。'
};

const S = {
  data: null, offset: 0, hasOffset: false, tz: 480, offline: false,
  track: [], follow: true, map: null, marker: null, line: null, mapReady: false,
  tab: 'map', cfgLoaded: false, cmdTab: 'win', ip: '', otaBusy: false, demoCfg: null
};

function toast(msg) {
  const t = $('#toast');
  if (!t) return;
  t.textContent = msg;
  t.classList.add('show');
  clearTimeout(toast._t);
  toast._t = setTimeout(() => t.classList.remove('show'), 2200);
}
function setText(id, v) { const el = document.getElementById(id); if (el) el.textContent = v; }
function setTip(id, html) {
  const el = document.getElementById(id);
  if (!el) return;
  el.dataset.tip = html || '';
  if (window.__refreshTip) window.__refreshTip(el);
}
function dur(s) {
  s = Math.max(0, Math.floor(s || 0));
  const d = Math.floor(s / 86400), h = Math.floor(s % 86400 / 3600), m = Math.floor(s % 3600 / 60), ss = s % 60;
  return d ? `${d}天 ${pad(h)}:${pad(m)}:${pad(ss)}` : `${pad(h)}:${pad(m)}:${pad(ss)}`;
}
function fmtDist(m) { return m >= 1000 ? (m / 1000).toFixed(2) + ' km' : (m || 0).toFixed(0) + ' m'; }
function tzLabel(tz) {
  const sign = tz < 0 ? '-' : '+', a = Math.abs(tz);
  return `UTC${sign}${pad(Math.floor(a / 60))}:${pad(a % 60)}`;
}
function localDate(ms, tz) { return new Date(ms + tz * 60000); }
function dms(v, pos, neg) {
  const a = Math.abs(v), d = Math.floor(a), mf = (a - d) * 60, m = Math.floor(mf), s = (mf - m) * 60;
  return `${d}°${pad(m)}'${s.toFixed(1)}"${v >= 0 ? pos : neg}`;
}
function haversine(lat1, lon1, lat2, lon2) {
  const R = 6371000, r = Math.PI / 180;
  const dp = (lat2 - lat1) * r, dl = (lon2 - lon1) * r;
  const a = Math.sin(dp / 2) ** 2 + Math.cos(lat1 * r) * Math.cos(lat2 * r) * Math.sin(dl / 2) ** 2;
  return 2 * R * Math.asin(Math.min(1, Math.sqrt(a)));
}
function bearing(lat1, lon1, lat2, lon2) {
  const r = Math.PI / 180;
  const y = Math.sin((lon2 - lon1) * r) * Math.cos(lat2 * r);
  const x = Math.cos(lat1 * r) * Math.sin(lat2 * r) - Math.sin(lat1 * r) * Math.cos(lat2 * r) * Math.cos((lon2 - lon1) * r);
  return (Math.atan2(y, x) * 180 / Math.PI + 360) % 360;
}
function snrColor(snr) { return snr >= 40 ? '#10b981' : snr >= 30 ? '#84cc16' : snr >= 20 ? '#f59e0b' : '#ef4444'; }
function srcInfo(d) { return SRC_INFO[d && d.src] || SRC_INFO.none; }

/* ============================================================
 *  模拟数据（离线预览：?demo=1 / preview 目录）
 * ============================================================ */
const DEMO_WALL = Date.now();
const DEMO_BASE = Date.UTC(2026, 11, 16, 11, 46, 20);
const DEMO_SATS = [
  [1, 2, 62, 135, 44], [1, 5, 48, 58, 40], [1, 12, 31, 210, 36], [1, 17, 24, 300, 29], [1, 25, 15, 80, 22],
  [4, 1, 70, 40, 45], [4, 3, 55, 165, 42], [4, 6, 41, 240, 38], [4, 8, 33, 310, 37], [4, 10, 27, 95, 34],
  [4, 16, 18, 200, 30], [4, 21, 12, 270, 24],
  [2, 65, 50, 120, 38], [2, 72, 36, 260, 33], [2, 81, 22, 330, 27],
  [3, 4, 45, 170, 40], [3, 9, 29, 75, 32], [3, 21, 19, 290, 25]
];
function demoElapsed() { return (Date.now() - DEMO_WALL) / 1000 + 5; }
function demoPos(t) {
  const p = ((t % 600) + 600) % 600;
  return { lat: 39.9050 + 0.006 * Math.sin(p / 95) + 0.00003, lon: 116.3970 + p * 0.00017 };
}
function demoStatus() {
  const t = demoElapsed(), p = demoPos(t), p2 = demoPos(t + 0.5), dt = ((t % 600) + 600) % 600;
  const d2 = haversine(p.lat, p.lon, p2.lat, p2.lon);
  const speed = d2 / 0.5 * 3.6, course = bearing(p.lat, p.lon, p2.lat, p2.lon);
  const n = Math.min(480, Math.floor(t)) + 1;
  let dist = 0, prev = demoPos(t - (n - 1));
  for (let i = 1; i < n; i++) { const q = demoPos(t - (n - 1) + i); dist += haversine(prev.lat, prev.lon, q.lat, q.lon); prev = q; }
  const sats = DEMO_SATS.map((s, i) => [s[0], s[1], s[2], s[3], Math.max(8, Math.round(s[4] + 3 * Math.sin(t / 5 + i * 1.7)))]);
  const active = t % 1 < 0.8;
  return {
    known: true, now: DEMO_BASE + t * 1000, tz: 480, coordFmt: (S.demoCfg && S.demoCfg.coordFmt) || 'dd', src: 'PPS', gpsAge: 160,
    gpsSec: Math.floor((DEMO_BASE + t * 1000) / 1000), gpsMs: 0, gpsSyncs: Math.floor(t) + 120,
    gpsSyncHits: 58, gpsSyncWin: 60, gpsSyncRate: 97,
    pps: {
      active: active, cnt: Math.floor(t) + 1000, synced: true, errMs: 0.12 + 0.1 * Math.sin(t / 3),
      lockCnt: Math.floor(t) + 900, lockAgeSec: Math.floor(t) + 900, lost: 0, relock: 1,
      avgAbsMs: 0.18, maxAbsMs: 0.42, ageMs: 120
    },
    gps: { fix: 1, lat: p.lat, lon: p.lon, alt: 43.0 + 1.5 * Math.sin(dt / 40), sats: 14, hdop: 0.8 + 0.1 * Math.sin(t / 9), speed: speed, course: course },
    wifi: { sta: true, ip: '192.168.1.50', ssid: 'HomeWiFi-5G', rssi: -52, mac: 'A0:B1:C2:3F:2A', ap: 'GPS-Clock-3F2A', apIp: '192.168.4.1', apClients: 0 },
    sys: { up: 3620 + Math.floor(t), heap: 186000, baud: 9600, nmea: 12345 + Math.floor(t * 8), bad: 0, satsView: sats.length, oled: true, ver: '1.0.0-demo' },
    track: { n: n, dist: dist, max: 58.3 },
    ntp: { served: 3 + Math.floor(t / 25), stratum: 1 },
    sats: sats
  };
}
function demoTrack() {
  const t = demoElapsed(), n = Math.min(480, Math.floor(t)) + 1, pts = [];
  for (let i = 0; i < n; i++) { const q = demoPos(t - (n - 1) + i); pts.push([q.lat, q.lon]); }
  return { n: pts.length, pts: pts };
}
const DEMO_NMEA = [
  '$GNGGA,114625.000,3954.3012,N,11623.8280,E,1,14,0.8,43.2,M,-8.1,M,,*5C',
  '$GNGSA,A,3,02,05,12,17,25,01,03,06,65,72,04,09,1.5,0.8,1.2,1*2A',
  '$GPGSV,3,1,11,02,62,135,44,05,48,058,40,12,31,210,36,17,24,300,29,1*6B',
  '$GPGSV,3,2,11,25,15,080,22,01,70,040,45,03,55,165,42,06,41,240,38,1*69',
  '$GPGSV,3,3,11,08,33,310,37,10,27,095,34,16,18,200,30,1*5E',
  '$GNRMC,114625.000,A,3954.3012,N,11623.8280,E,29.6,88.6,161226,,,A,V*0F',
  '$GNVTG,88.6,T,,M,29.6,N,54.8,K,A*2D',
  '$GNZDA,114625.000,16,12,2026,00,00*72'
];
const DEMO_DEBUG = {
  fw: '2.0.0-s3-atgm336h-demo', chip: 'ESP32-S3', cpuMHz: 240, flashKB: 16384, psramKB: 8192, heapFree: 186000, heapMin: 142000,
  resetReason: 1, uptimeSec: 3620, baud: 9600, autoBaud: true, nmeaOk: 12345, nmeaBad: 0, antenna: 'OK', lastLineOkAgeMs: 120,
  ppsCount: 1000, ppsSynced: true, ppsLockCnt: 900,
  wifi: { sta: true, rssi: -52, ssid: 'HomeWiFi-5G', ip: '192.168.1.50', ap: 'GPS-Clock-3F2A', apIp: '192.168.4.1', apClients: 0 },
  agnss: { cached: true, bytes: 3612, ageSec: 1800, gpsEph: 12, bdsEph: 8 },
  timeAgeMs: 160, posAgeMs: 210, trackPoints: 120, ntpServed: 12
};
function demoApi(path, opts) {
  const method = ((opts && opts.method) || 'GET').toUpperCase();
  const u = path.split('?')[0];
  if (u === '/api/status') return Promise.resolve(demoStatus());
  if (u === '/api/track') return Promise.resolve(demoTrack());
  if (u === '/api/nmea') return Promise.resolve(DEMO_NMEA.join('\n'));
  if (u === '/api/debug') return Promise.resolve(Object.assign({}, DEMO_DEBUG, { uptimeSec: 3620 + Math.floor(demoElapsed()) }));
  if (u === '/api/config' && method === 'GET') {
    if (!S.demoCfg) S.demoCfg = { ssid: 'HomeWiFi-5G', hasPass: true, baud: 9600, tz: 480, autoBaud: true, ap: 'GPS-Clock-3F2A', apPass: 'gps12345', mdns: 'gps.local', oled: 'ssd1306', oledOn: true, tftOn: true, tftRot: 0, ledOn: true, apOn: false, apRunning: false, wifiPs: true, coordFmt: 'dd' };
    return Promise.resolve(Object.assign({}, S.demoCfg, { apRunning: !!S.demoCfg.apOn }));
  }
  if (u === '/api/gps_cfg') {
    return Promise.resolve({
      ok: true, msg: '（演示）已发送 PCAS 配置：GPS+北斗双模 + 1Hz，并保存到模块 Flash',
      steps: [
        { name: 'PCAS04 双模(GPS+BDS)', cmd: '$PCAS04,3*1A', sent: true },
        { name: 'PCAS02 1Hz', cmd: '$PCAS02,1000*2E', sent: true },
        { name: 'PCAS00 保存', cmd: '$PCAS00*01', sent: true }
      ]
    });
  }
  if (u === '/api/gps_restore') {
    return Promise.resolve({
      ok: true, msg: '（演示）已恢复默认配置：GPS+北斗双模 + 1Hz + 标准 NMEA 语句并保存',
      steps: [
        { name: 'PCAS03 默认语句', sent: true },
        { name: 'PCAS04 双模(GPS+BDS)', sent: true },
        { name: 'PCAS02 1Hz', sent: true },
        { name: 'PCAS00 保存', sent: true }
      ]
    });
  }
  if (u === '/api/gps_info') {
    return Promise.resolve({ ok: true, cmd: '$PCAS06,0*1B', lines: '（演示）ATGM336H-5N 模块版本信息' });
  }
  if (u === '/api/agnss') {
    const cacheOnly = path.indexOf('src=cache') >= 0;
    return Promise.resolve({
      ok: true, source: cacheOnly ? 'cache' : 'net', bytes: 3612, frames: 28,
      gpsEph: 12, bdsEph: 8, ionoUtc: 6, aidIni: 1, ack: 28, nack: 0,
      limitation: '1/1000', elapsedMs: 420,
      msg: cacheOnly ? '（演示）已回注 Flash 缓存的星历包' : '（演示）已下载并注入星历：3612 字节 / 28 帧（GPS 12 + 北斗 8），ACK 28 / NACK 0，已写入 Flash 缓存'
    });
  }
  if (u === '/api/agnss_status') {
    return Promise.resolve({
      ok: true, fs: true, auto: true,
      cache: { present: true, bytes: 3612, frames: 28, gpsEph: 12, bdsEph: 8, ionoUtc: 6, aidIni: 1, savedUnix: Math.floor(Date.now() / 1000) - 1800, ageSec: 1800, limitation: '1/1000' },
      last: { ok: true, msg: '（演示）已下载并注入星历', ageSec: 1800 }
    });
  }
  if (u === '/api/coord') {
    const q = new URLSearchParams((path.split('?')[1]) || '');
    if (S.demoCfg && q.has('fmt')) S.demoCfg.coordFmt = (q.get('fmt') === 'dms' || q.get('fmt') === '1') ? 'dms' : 'dd';
    return Promise.resolve({ ok: true, coordFmt: (S.demoCfg && S.demoCfg.coordFmt) || 'dd' });
  }
  if (u === '/api/ntp_log') {
    if (!demoApi._ntpLog) {
      const now = DEMO_BASE + demoElapsed() * 1000;
      const ips = ['192.168.1.1', '192.168.1.20', '192.168.1.88', '10.0.0.12', '10.0.0.66'];
      const recs = [];
      for (let i = 0; i < 8; i++) {
        const ts = now - i * 60000;
        const d = new Date(ts);
        const utc = d.toISOString().replace('T', ' ').slice(0, 19);
        const ld = localDate(ts, 480);
        const local = `${ld.getUTCFullYear()}-${pad(ld.getUTCMonth() + 1)}-${pad(ld.getUTCDate())} ${pad(ld.getUTCHours())}:${pad(ld.getUTCMinutes())}:${pad(ld.getUTCSeconds())}`;
        recs.push({ seq: 128 - i, ts, utc, local, ip: ips[i % ips.length], port: 123, stratum: 1, src: i % 2 ? 'NMEA' : 'PPS' });
      }
      demoApi._ntpLog = { count: recs.length, max: 100, records: recs };
    }
    return Promise.resolve(demoApi._ntpLog);
  }
  if (u === '/api/oled') {
    const q = new URLSearchParams((path.split('?')[1]) || '');
    if (S.demoCfg) {
      if (q.has('on')) S.demoCfg.oledOn = !(q.get('on') === '0' || q.get('on') === 'off' || q.get('on') === 'false');
      if (q.has('type')) S.demoCfg.oled = q.get('type') === 'sh1106' ? 'sh1106' : 'ssd1306';
    }
    return Promise.resolve({ ok: true, oled: (S.demoCfg && S.demoCfg.oled) || 'ssd1306', on: !S.demoCfg || S.demoCfg.oledOn !== false, ready: true });
  }
  if (u === '/api/config' && method === 'POST') {
    const q = new URLSearchParams(opts.body);
    if (S.demoCfg) {
      S.demoCfg.ssid = q.get('ssid') || '';
      S.demoCfg.baud = Number(q.get('baud')) || 9600;
      S.demoCfg.tz = Number(q.get('tz')) || 480;
      S.demoCfg.autoBaud = q.get('autoBaud') === '1';
      if (q.has('oledOn')) S.demoCfg.oledOn = q.get('oledOn') !== '0';
      if (q.has('tftOn')) S.demoCfg.tftOn = q.get('tftOn') !== '0';
      if (q.has('tftRot')) S.demoCfg.tftRot = q.get('tftRot') === '1' ? 1 : 0;
      if (q.has('ledOn')) S.demoCfg.ledOn = q.get('ledOn') === '1';
      if (q.has('apOn')) S.demoCfg.apOn = q.get('apOn') === '1';
      if (q.has('wifiPs')) S.demoCfg.wifiPs = q.get('wifiPs') === '1';
      if (q.has('coordFmt')) S.demoCfg.coordFmt = (q.get('coordFmt') === 'dms' || q.get('coordFmt') === '1') ? 'dms' : 'dd';
      if (q.get('pass')) S.demoCfg.hasPass = true;
      S.tz = S.demoCfg.tz;
    }
    return Promise.resolve({ ok: true, msg: '（演示）已保存并应用' });
  }
  if (u === '/api/scan') {
    return Promise.resolve([
      { ssid: 'HomeWiFi-5G', rssi: -48, enc: 3 }, { ssid: 'HomeWiFi', rssi: -63, enc: 3 },
      { ssid: 'TP-LINK_2.4G', rssi: -71, enc: 4 }, { ssid: 'CMCC-Free', rssi: -80, enc: 0 }
    ]);
  }
  if (u === '/api/action') {
    const q = new URLSearchParams(opts.body || '');
    const cmd = q.get('cmd');
    if (cmd === 'reset_track') return Promise.resolve({ ok: true, msg: '轨迹已清除（演示数据会继续生成）' });
    if (cmd === 'reboot') return Promise.resolve({ ok: true, msg: '设备重启中（演示）' });
    if (cmd === 'clear_wifi') return Promise.resolve({ ok: true, msg: '（演示）WiFi 配置已清除' });
    return Promise.resolve({ ok: true, msg: '（演示）已执行' });
  }
  return Promise.resolve({ ok: true, msg: '（演示）' });
}

/* ============================================================
 *  API 封装 & 状态轮询
 * ============================================================ */
async function api(path, opts) {
  if (DEMO) return demoApi(path, opts);
  const r = await fetch(path, Object.assign({ cache: 'no-store' }, opts || {}));
  const ct = r.headers.get('content-type') || '';
  const body = ct.includes('json') ? await r.json() : await r.text();
  if (!r.ok) throw new Error((body && body.msg) || ('HTTP ' + r.status));
  return body;
}

function setOffline(v) {
  S.offline = v;
  const b = $('#offline');
  if (b) b.classList.toggle('show', v);
  document.body.classList.toggle('offline-on', v);
}

async function pollStatus() {
  let delay = 1000;
  try {
    const d = await api('/api/status');
    if (S.offline) setOffline(false);
    S.data = d;
    const off = d.now - Date.now();
    if (!S.hasOffset || Math.abs(off - S.offset) > 900) S.offset = off;
    else S.offset = S.offset * 0.8 + off * 0.2;
    S.hasOffset = true;
    S.tz = d.tz;
    renderChrome(d);
    refreshStatusPanel();
    if (PAGE === 'dashboard') renderDashboard(d);
    else if (PAGE === 'position') renderPosition(d);
    else if (PAGE === 'sats') renderSats(d);
    else if (PAGE === 'ntp') renderNtp(d);
    else if (PAGE === 'map') renderMap(d);
    else if (PAGE === 'settings') renderSettings(d);
    if (PAGE === 'settings' && !S.cfgLoaded) { S.cfgLoaded = true; loadConfig().catch(() => {}); }
  } catch (e) {
    if (!S.offline) setOffline(true);
    delay = 2000;
  }
  setTimeout(pollStatus, delay);
}

function renderChrome(d) {
  const g = d.gps;
  const dot = $('#navDot');
  if (dot) dot.className = 'nav-dot ' + (!d.known ? 'warn' : g.fix > 0 ? 'ok' : 'warn');
  setText('footInfo', `MAC ${d.wifi.mac || '—'} · 固件 v${d.sys.ver} · 堆 ${(d.sys.heap / 1024).toFixed(0)} KB`);
}

/* ============================================================
 *  时钟（导航栏 + 总览大钟 + 授时页系统时钟）
 * ============================================================ */
/* 标题栏时钟：本地时间 / UTC 时间每 4 秒上下滚动切换 */
function initNavClock() {
  const el = document.getElementById('navClk');
  if (!el || el.dataset.ncInit) return;
  el.dataset.ncInit = '1';
  el.innerHTML = '<span class="nc-inner"><span class="nc-item"><span class="nc-tag">本地</span><span data-nc="local">--:--:--</span></span><span class="nc-item"><span class="nc-tag">UTC</span><span data-nc="utc">--:--:--</span></span></span>';
  el.title = '标题栏时间：本地时间 / UTC 时间轮流滚动';
}
let navClkLocal = '', navClkUtc = '', navClkSlot = -1;
function setNavClock(local, utc) {
  if (local !== navClkLocal) {
    navClkLocal = local;
    const e = document.querySelector('#navClk [data-nc="local"]');
    if (e) e.textContent = local; else setText('navClk', local);
  }
  if (utc !== '' && utc !== navClkUtc) {
    navClkUtc = utc;
    const e = document.querySelector('#navClk [data-nc="utc"]');
    if (e) e.textContent = utc;
  }
  const inner = document.querySelector('#navClk .nc-inner');
  if (!inner) return;
  const slot = Math.floor(Date.now() / 4000) % 2;   // 每 4 秒切换：0=本地，1=UTC
  if (slot !== navClkSlot) {
    navClkSlot = slot;
    const h = (inner.children[0] && inner.children[0].offsetHeight) || 26;
    inner.style.transform = `translateY(${-slot * h}px)`;
  }
}

function tickClock() {
  const d = S.data;
  const known = d && d.known;
  if (!known) {
    setNavClock('--:--:--', '');
    setText('clk', '--:--:--'); setText('clkMs', '');
    setText('dialTzLocal', '本地 ' + tzLabel(S.tz || 0));
    setAnalogClock(null, null);
    return;
  }
  const ms = Date.now() + S.offset;
  const t = localDate(ms, S.tz), u = new Date(ms);
  setText('dialTzLocal', '本地 ' + tzLabel(S.tz));
  setAnalogClock(t, u);
  const lStr = `${pad(t.getUTCHours())}:${pad(t.getUTCMinutes())}:${pad(t.getUTCSeconds())}`;
  const uStr = `${pad(u.getUTCHours())}:${pad(u.getUTCMinutes())}:${pad(u.getUTCSeconds())}`;
  setNavClock(lStr, uStr);
  setText('clk', lStr);
  setText('clkMs', '.' + pad(Math.floor(t.getUTCMilliseconds() / 10)));
  setText('clkDate', `${t.getUTCFullYear()}年${t.getUTCMonth() + 1}月${t.getUTCDate()}日 星期${'日一二三四五六'[t.getUTCDay()]} · ${tzLabel(S.tz)}`);
  setText('clkUtc', `UTC ${u.getUTCFullYear()}-${pad(u.getUTCMonth() + 1)}-${pad(u.getUTCDate())} ${pad(u.getUTCHours())}:${pad(u.getUTCMinutes())}:${pad(u.getUTCSeconds())}`);
  setText('nLocalTime', `${pad(t.getUTCHours())}:${pad(t.getUTCMinutes())}:${pad(t.getUTCSeconds())}`);
  setText('nLocalDate', `${t.getUTCFullYear()}-${pad(t.getUTCMonth() + 1)}-${pad(t.getUTCDate())} · ${tzLabel(S.tz)}`);
  setText('nUtcTime', `UTC ${pad(u.getUTCHours())}:${pad(u.getUTCMinutes())}:${pad(u.getUTCSeconds())} · ${u.getUTCFullYear()}-${pad(u.getUTCMonth() + 1)}-${pad(u.getUTCDate())}`);
}
setInterval(tickClock, 50);

/* ============================================================
 *  总览页
 * ============================================================ */
function setPill(el, cls, text) {
  if (!el) return;
  el.className = 'pill ' + (cls || '');
  const s = el.querySelector('span');
  if (s) s.textContent = text;
}

function setSrcBadge(el, d) {
  if (!el) return;
  const info = srcInfo(d);
  el.className = el.className.split(' ')[0] + ' ' + d.src;
  const sp = el.querySelector('span');
  if (sp) sp.textContent = info[0];
}

function renderDashboard(d) {
  const g = d.gps, w = d.wifi, p = d.pps;
  const ok = g.fix > 0;

  // pills
  setPill($('#pillFix'), ok ? 'ok' : 'warn', ok ? (FIXTEXT[g.fix] || '已定位') : 'GPS 未定位');
  setPill($('#pillSats'), ok ? 'ok' : '', `卫星 ${ok ? g.sats : 0}`);
  setPill($('#pillPps'), p.active ? 'ok' : '', p.active ? 'PPS 同步' : 'PPS —');
  setPill($('#pillWifi'), w.sta ? (w.rssi > -70 ? 'ok' : 'warn') : 'warn', w.sta ? `Wi-Fi ${w.rssi} dBm` : '热点模式');

  // hero
  setSrcBadge($('#srcBadge'), d);
  setTip('srcNote', SRC_NOTE[d.src] || SRC_NOTE.none);
  const pd = $('#ppsDot'); if (pd) pd.classList.toggle('on', !!p.active);
  const ageEl = $('#hAge');
  if (ageEl) {
    if (d.gpsAge >= 0) { ageEl.textContent = d.gpsAge + ' ms'; ageEl.className = 'v ' + (d.gpsAge < 1500 ? 'good' : 'warnc'); }
    else { ageEl.textContent = '—'; ageEl.className = 'v dim'; }
  }
  const errEl = $('#hErr');
  if (errEl) {
    if (p.synced) { errEl.textContent = (p.errMs >= 0 ? '+' : '') + p.errMs.toFixed(2) + ' ms'; errEl.className = 'v ' + (Math.abs(p.errMs) < 5 ? 'good' : 'warnc'); }
    else { errEl.textContent = '—'; errEl.className = 'v dim'; }
  }
  setText('hNtp', String(d.ntp.served));
  setText('hUp', dur(d.sys.up));

  // summary: position
  setText('dFixTag', ok ? (FIXTEXT[g.fix] || '已定位') : '未定位');
  const df = $('#dFixTag'); if (df) df.className = 'tag ' + (ok ? 'ok' : 'warn');
  const dmsMode = d.coordFmt === 'dms';
  const dsw = $('#dashCoordSwitch');
  if (dsw && !dsw.disabled) dsw.checked = dmsMode;
  const dlDD = $('#dashCoordLblDD'), dlDMS = $('#dashCoordLblDMS');
  if (dlDD) dlDD.classList.toggle('on', !dmsMode);
  if (dlDMS) dlDMS.classList.toggle('on', dmsMode);
  const latDD = Math.abs(g.lat).toFixed(6) + '° ' + (g.lat >= 0 ? 'N' : 'S');
  const lonDD = Math.abs(g.lon).toFixed(6) + '° ' + (g.lon >= 0 ? 'E' : 'W');
  const latDMS = dms(g.lat, 'N', 'S'), lonDMS = dms(g.lon, 'E', 'W');
  setText('dLat', ok ? (dmsMode ? latDMS : latDD) : '— —');
  setText('dLon', ok ? (dmsMode ? lonDMS : lonDD) : '— —');
  setText('dDms', ok ? (dmsMode ? `${latDD}  ${lonDD}` : `${latDMS}  ${lonDMS}`) : '等待 GPS 定位…');
  setText('dAlt', ok ? g.alt.toFixed(1) + ' m' : '—');
  setText('dSpeed', ok ? g.speed.toFixed(1) + ' km/h' : '—');

  // summary: satellites
  const sats = d.sats || [];
  setText('dSatInView', String(sats.length));
  setText('dSatUsed', ok ? String(g.sats) : '0');
  const best = sats.reduce((a, s) => Math.max(a, s[4] || 0), 0);
  setText('dBestSnr', sats.length ? best + ' dB' : '—');
  const ds = $('#dSatSys');
  if (ds) {
    const cnt = {}; sats.forEach(s => { cnt[s[0]] = (cnt[s[0]] || 0) + 1; });
    ds.innerHTML = [1, 4, 2, 3, 5, 6].filter(k => cnt[k]).map(k =>
      `<span class="sat-sys"><i style="background:${SYSCOLOR[k]}"></i>${SYSNAME[k]} <b>${cnt[k]}</b></span>`).join('') || '<span class="sat-sys">暂无卫星数据</span>';
  }

  // summary: time sync
  setSrcBadge($('#dSrcBadge'), d);
  setText('dPpsState', p.active ? (p.synced ? '已锁定' : '脉冲中') : '未接入');
  setText('dSyncs', d.gpsSyncWin ? (d.gpsSyncRate || 0) + '%' : '—');
  setText('dErrMs', p.synced ? (p.errMs >= 0 ? '+' : '') + p.errMs.toFixed(2) + ' ms' : '—');

  // summary: network
  setText('dNetIp', w.sta ? w.ip : w.apIp);
  setText('dNetSsid', w.sta ? (w.ssid || '—') : '热点模式');
  setText('dNetRssi', w.sta ? w.rssi + ' dBm' : 'AP 热点');
  setText('dUptime', dur(d.sys.up));
}

/* ============================================================
 *  定位页
 * ============================================================ */
function renderPosition(d) {
  const g = d.gps, p = d.pps;
  const ok = g.fix > 0;
  const dmsMode = d.coordFmt === 'dms';
  const sw = $('#coordSwitch');
  if (sw && !sw.disabled) sw.checked = dmsMode;
  const ddLbl = $('#coordLblDD'), dmsLbl = $('#coordLblDMS');
  if (ddLbl) ddLbl.classList.toggle('on', !dmsMode);
  if (dmsLbl) dmsLbl.classList.toggle('on', dmsMode);
  setText('coordSub', 'WGS-84');
  setText('latVal', ok ? (dmsMode ? dms(g.lat, 'N', 'S') : Math.abs(g.lat).toFixed(6) + '° ' + (g.lat >= 0 ? 'N' : 'S')) : '— —');
  setText('lonVal', ok ? (dmsMode ? dms(g.lon, 'E', 'W') : Math.abs(g.lon).toFixed(6) + '° ' + (g.lon >= 0 ? 'E' : 'W')) : '— —');
  const fb = $('#fixBadge');
  if (fb) { fb.textContent = ok ? (FIXTEXT[g.fix] || '已定位') : '未定位'; fb.className = 'tag ' + (ok ? 'ok' : 'warn'); }
  setText('pAlt', ok ? g.alt.toFixed(1) + ' m' : '—');
  setText('pSpeed', ok ? g.speed.toFixed(1) + ' km/h' : '—');
  setText('pCourse', ok ? g.course.toFixed(0) + '°' : '—');
  setText('pHdop', ok ? g.hdop.toFixed(2) : '—');
  setText('pSats', ok ? String(g.sats) : '—');
  setText('pView', String(d.sys.satsView));
  setText('pAge', d.gpsAge >= 0 ? d.gpsAge + ' ms' : '—');
  setText('pFixText', ok ? (FIXTEXT[g.fix] || '已定位') + ' (fix=' + g.fix + ')' : '无定位 (fix=0)');
  const tp = $('#tagPps');
  if (tp) {
    tp.textContent = p.synced && p.active ? 'PPS 已锁定' : (p.active ? 'PPS 脉冲' : 'PPS 未接入');
    tp.className = 'tag ' + (p.synced && p.active ? 'ok' : (p.active ? 'info' : ''));
  }
  setText('tagBaud', d.sys.baud + ' bps');
}

/* ============================================================
 *  卫星页
 * ============================================================ */
function renderSats(d) {
  const sats = (d.sats || []).slice();
  const g = d.gps;
  setText('satSub', `${sats.length} 颗在视`);
  setText('satInView', String(sats.length));
  setText('satUsed', String(g.fix > 0 ? g.sats : 0));
  const best = sats.reduce((a, s) => Math.max(a, s[4] || 0), 0);
  setText('satBest', sats.length ? best + ' dB' : '—');
  const cnt = {};
  sats.forEach(s => { cnt[s[0]] = (cnt[s[0]] || 0) + 1; });
  const chipHtml = [1, 4, 2, 3, 5, 6].filter(k => cnt[k]).map(k =>
    `<span class="sat-sys"><i style="background:${SYSCOLOR[k]}"></i>${SYSNAME[k]} <b>${cnt[k]}</b></span>`).join('');
  const sc = $('#satSys'); if (sc) sc.innerHTML = chipHtml || '<span class="sat-sys">等待卫星信号…</span>';
  drawSky(sats);
  const body = $('#satsBody');
  if (body) {
    const rows = sats.slice().sort((a, b) => b[4] - a[4]).map(s => {
      const snr = s[4] || 0;
      return `<tr>
        <td><span class="sys-dot" style="background:${SYSCOLOR[s[0]] || '#64748b'}"></span>${SYSNAME[s[0]] || '?'}</td>
        <td class="mono">${pad(s[1])}</td>
        <td class="mono">${s[2]}°</td>
        <td class="mono">${s[3]}°</td>
        <td><span class="snr"><span class="bar"><i style="width:${Math.min(100, snr * 2)}%;background:${snrColor(snr)}"></i></span><span class="num">${snr}</span></span></td>
      </tr>`;
    }).join('');
    body.innerHTML = rows || '<tr><td colspan="5" class="empty">暂未收到 GSV 卫星数据（请确认 GPS 模块在室外有天空视野）</td></tr>';
  }
}

function drawSky(sats) {
  const c = $('#sky');
  if (!c) return;
  const size = c.clientWidth || 300;
  const dpr = window.devicePixelRatio || 1;
  c.width = Math.round(size * dpr); c.height = Math.round(size * dpr);
  const g = c.getContext('2d');
  g.setTransform(dpr, 0, 0, dpr, 0, 0);
  g.clearRect(0, 0, size, size);
  const cx = size / 2, cy = size / 2, R = size / 2 - 20;

  const dark = isDarkTheme();
  const grad = g.createRadialGradient(cx, cy, 4, cx, cy, R);
  grad.addColorStop(0, dark ? '#162740' : '#ffffff'); grad.addColorStop(1, dark ? '#0d1a2d' : '#eef4fb');
  g.beginPath(); g.arc(cx, cy, R, 0, Math.PI * 2); g.fillStyle = grad; g.fill();
  g.lineWidth = 1; g.strokeStyle = dark ? '#263850' : '#dbe4ef';
  [1, 2 / 3, 1 / 3].forEach((f, i) => {
    g.beginPath(); g.arc(cx, cy, R * f, 0, Math.PI * 2); g.stroke();
    if (i < 2) {
      g.save(); g.fillStyle = dark ? '#7d90a9' : '#9aa9bd'; g.font = '9px ui-monospace,monospace'; g.textAlign = 'center';
      g.fillText(`${i === 0 ? 30 : 60}°`, cx, cy - R * f + 11); g.restore();
    }
  });
  g.beginPath(); g.moveTo(cx - R, cy); g.lineTo(cx + R, cy); g.moveTo(cx, cy - R); g.lineTo(cx, cy + R); g.stroke();
  g.fillStyle = dark ? '#9fb0c6' : '#64748b'; g.font = '600 10px sans-serif'; g.textAlign = 'center'; g.textBaseline = 'middle';
  g.fillText('N', cx, cy - R - 10); g.fillText('S', cx, cy + R + 10);
  g.fillText('E', cx + R + 11, cy); g.fillText('W', cx - R - 11, cy);

  if (!sats.length) {
    g.fillStyle = dark ? '#8494ab' : '#94a3b8'; g.font = '12px sans-serif';
    g.fillText('等待卫星信号…', cx, cy + R * 0.55);
    return;
  }
  sats.forEach(s => {
    const [, prn, elev, az, snr] = s;
    const r = R * (1 - Math.min(90, Math.max(0, elev)) / 90);
    const a = (az - 90) * Math.PI / 180;
    const x = cx + r * Math.cos(a), y = cy + r * Math.sin(a);
    g.beginPath(); g.arc(x, y, snr >= 30 ? 5.2 : 4.2, 0, Math.PI * 2);
    g.fillStyle = snrColor(snr); g.fill();
    g.lineWidth = 1.5; g.strokeStyle = dark ? '#0d1a2d' : '#fff'; g.stroke();
    if (snr >= 22) {
      g.fillStyle = dark ? '#dbe6f5' : '#334155'; g.font = '9px ui-monospace,monospace'; g.textAlign = 'center'; g.textBaseline = 'bottom';
      g.fillText(String(prn), x, y - 7);
    }
  });
}

/* ============================================================
 *  授时页
 * ============================================================ */
function cmdFor(tab, ip) {
  const h = ip || '<设备IP>';
  if (tab === 'win') return `w32tm /config /manualpeerlist:"${h}" /syncfromflags:manual /update\r\nw32tm /resync`;
  if (tab === 'linux') return `sudo chronyc add server ${h} iburst\r\n# 或临时同步：sudo ntpdate ${h}`;
  return `sudo sntp -sS ${h}`;
}
function updateCmdBox() { setText('cmdBox', cmdFor(S.cmdTab, S.ip)); }

function renderNtp(d) {
  const g = d.gps, w = d.wifi, p = d.pps;
  setSrcBadge($('#syncBadge'), d);
  setTip('ntpSrcNote', SRC_NOTE[d.src] || SRC_NOTE.none);
  setText('nAge', d.gpsAge >= 0 ? d.gpsAge + ' ms' : '—');
  setText('nPpsState', p.active ? (p.synced ? '已锁定（随秒脉冲闪）' : '收到脉冲') : '未接入 PPS');
  const ne = $('#nErr');
  if (ne) {
    ne.textContent = p.synced ? (p.errMs >= 0 ? '+' : '') + p.errMs.toFixed(2) + ' ms' : '—';
    ne.style.color = p.synced && Math.abs(p.errMs) < 5 ? (isDarkTheme() ? '#34d399' : '#047857') : '';
  }
  setText('nLockAge', dur(p.lockAgeSec || 0));
  setText('nLost', String(p.lost || 0));
  setText('nRelock', String(p.relock || 0));
  setText('nRate', d.gpsSyncWin ? `${d.gpsSyncRate || 0}%（${d.gpsSyncHits || 0}/${d.gpsSyncWin}）` : '—');
  const nae = $('#nAvgErr'), nme = $('#nMaxErr');
  if (nae) nae.textContent = (p.lockCnt || p.avgAbsMs) ? (p.avgAbsMs || 0).toFixed(2) + ' ms' : '—';
  if (nme) nme.textContent = (p.lockCnt || p.maxAbsMs) ? (p.maxAbsMs || 0).toFixed(2) + ' ms' : '—';

  const ip = w.sta ? w.ip : w.apIp;
  if (ip && ip !== S.ip) { S.ip = ip; updateCmdBox(); }
  setText('ntpIp', ip || '—');
  const ns = $('#ntpState');
  if (ns) {
    if (d.ntp.stratum > 0) { ns.textContent = '运行中 · GPS 同步'; ns.className = 'tag ok'; }
    else { ns.textContent = '等待 GPS 授时'; ns.className = 'tag warn'; }
  }
  setText('ntpStratum', d.ntp.stratum > 0 ? '1' : '—');
  setText('ntpServed', String(d.ntp.served));
  setText('ntpClients', String(w.apClients || 0));
}

/* ---------- NTP 授时记录（最近 100 条） ---------- */
let ntpLogTimer = null;
function renderNtpLog(r) {
  const body = $('#ntpLogBody');
  if (!body) return;
  const recs = (r && r.records) || [];
  setText('ntpLogSub', `最近 ${(r && r.max) || 100} 条 · 已记录 ${(r && r.count) || 0} 条 · 自动覆盖`);
  if (!recs.length) {
    body.innerHTML = '<tr><td colspan="7" class="log-empty">暂无记录（局域网设备向本机 UDP 123 对时后会自动出现）</td></tr>';
    return;
  }
  body.innerHTML = recs.map(x => {
    const cls = x.src === 'PPS' ? 'ok' : (x.src === 'NMEA' ? 'info' : '');
    return `<tr><td class="mono">${x.seq}</td><td class="mono">${x.local}</td><td class="mono">${x.utc}</td>` +
           `<td class="mono">${x.ip}</td><td class="mono">${x.port}</td><td>${x.stratum}</td>` +
           `<td><span class="tag tiny ${cls}">${x.src}</span></td></tr>`;
  }).join('');
}
async function pollNtpLog() {
  clearTimeout(ntpLogTimer);
  try {
    const r = await api('/api/ntp_log');
    renderNtpLog(r);
  } catch (e) {}
  if (PAGE === 'ntp') ntpLogTimer = setTimeout(pollNtpLog, 3000);
}

/* ============================================================
 *  地图 / 轨迹页
 * ============================================================ */
function loadLeaflet() {
  return new Promise(resolve => {
    if (NO_NET) { resolve(false); return; }
    if (window.L) { resolve(true); return; }
    let done = false;
    const finish = ok => { if (done) return; done = true; resolve(ok); };
    const s = document.createElement('script');
    s.src = 'https://unpkg.com/leaflet@1.9.4/dist/leaflet.js';
    s.async = true;
    s.onload = () => {
      const css = document.createElement('link');
      css.rel = 'stylesheet';
      css.href = 'https://unpkg.com/leaflet@1.9.4/dist/leaflet.css';
      document.head.appendChild(css);
      finish(true);
    };
    s.onerror = () => finish(false);
    document.head.appendChild(s);
    setTimeout(() => finish(!!window.L), 4500);
  });
}

function initMap() {
  if (S.mapReady) return;
  if (!window.L) {
    const b = $('#segTabs button[data-view="map"]');
    if (b) { b.disabled = true; b.title = '地图需浏览器可访问外网'; }
    switchView('track');
    return;
  }
  S.mapReady = true;
  S.map = L.map('map', { zoomControl: true, attributionControl: true, minZoom: 3, maxZoom: 19 }).setView([35.5, 105], 4);
  L.tileLayer('https://tile.openstreetmap.org/{z}/{x}/{y}.png', {
    maxZoom: 19, attribution: '&copy; OpenStreetMap'
  }).addTo(S.map);
  S.line = L.polyline([], { color: '#2563eb', weight: 4, opacity: 0.85 }).addTo(S.map);
  S.map.on('dragstart', () => { S.follow = false; });
  setTimeout(() => S.map.invalidateSize(), 200);
}

function renderMap(d) {
  const g = d.gps, ok = g.fix > 0;
  setText('trkPts', String(d.track.n));
  setText('trkDist', fmtDist(d.track.dist));
  setText('trkMax', d.track.max.toFixed(1) + ' km/h');
  const tt = $('#tagTrack');
  if (tt) {
    if (ok && g.speed > 1.2) { tt.textContent = '移动中'; tt.className = 'tag ok'; }
    else if (ok) { tt.textContent = '静止'; tt.className = 'tag info'; }
    else { tt.textContent = '无定位'; tt.className = 'tag'; }
  }
  const ll = ok ? [g.lat, g.lon] : null;
  if (S.mapReady && S.map) {
    if (ll) {
      if (!S.marker) {
        const icon = L.divIcon({ className: 'gps-marker', html: '<span></span>', iconSize: [18, 18], iconAnchor: [9, 9] });
        S.marker = L.marker(ll, { icon: icon }).addTo(S.map);
        S.map.setView(ll, 16);
      } else {
        S.marker.setLatLng(ll);
      }
      if (S.follow) S.map.panTo(ll, { animate: true, duration: 0.4 });
    }
  }
  if (S.line) S.line.setLatLngs(S.track.map(p => [p[0], p[1]]));
  if (S.tab === 'track' || !S.mapReady) drawTrackCanvas(S.track, ll);
}

function switchView(v) {
  S.tab = v;
  $$('#segTabs button').forEach(b => b.classList.toggle('on', b.dataset.view === v));
  const mapEl = $('#map'), wrap = $('#trackWrap'), btn = $('#btnFollow');
  if (!mapEl || !wrap) return;
  if (v === 'map' && S.mapReady) {
    mapEl.classList.remove('hidden'); wrap.classList.add('hidden'); if (btn) btn.classList.remove('hidden');
    setTimeout(() => S.map.invalidateSize(), 60);
  } else {
    mapEl.classList.add('hidden'); wrap.classList.remove('hidden'); if (btn) btn.classList.add('hidden');
    drawTrackCanvas(S.track, S.data && S.data.gps.fix > 0 ? [S.data.gps.lat, S.data.gps.lon] : null);
  }
}

function drawTrackCanvas(pts, cur) {
  const c = $('#trackC');
  if (!c || !c.parentElement) return;
  const box = c.parentElement;
  const w = box.clientWidth, h = box.clientHeight;
  if (!w || !h) return;
  const dpr = window.devicePixelRatio || 1;
  c.width = Math.round(w * dpr); c.height = Math.round(h * dpr);
  const g = c.getContext('2d');
  g.setTransform(dpr, 0, 0, dpr, 0, 0);
  g.clearRect(0, 0, w, h);
  g.strokeStyle = 'rgba(148,163,184,.16)'; g.lineWidth = 1;
  for (let x = 0; x < w; x += 32) { g.beginPath(); g.moveTo(x, 0); g.lineTo(x, h); g.stroke(); }
  for (let y = 0; y < h; y += 32) { g.beginPath(); g.moveTo(0, y); g.lineTo(w, y); g.stroke(); }

  const all = pts.slice();
  if (cur) all.push(cur);
  if (all.length < 2) {
    g.fillStyle = '#94a3b8'; g.font = '13px sans-serif'; g.textAlign = 'center'; g.textBaseline = 'middle';
    g.fillText('等待 GPS 定位，轨迹会自动绘制在这里…', w / 2, h / 2);
    return;
  }
  let minLat = 90, maxLat = -90, minLon = 180, maxLon = -180;
  all.forEach(p => { minLat = Math.min(minLat, p[0]); maxLat = Math.max(maxLat, p[0]); minLon = Math.min(minLon, p[1]); maxLon = Math.max(maxLon, p[1]); });
  const cLat = (minLat + maxLat) / 2, cLon = (minLon + maxLon) / 2;
  const kx = Math.cos(cLat * Math.PI / 180) || 1;
  const spanX = Math.max((maxLon - minLon) * kx, 1e-6), spanY = Math.max(maxLat - minLat, 1e-6);
  const padPx = 34;
  const scale = Math.min((w - padPx * 2) / spanX, (h - padPx * 2) / spanY);
  const px = p => w / 2 + (p[1] - cLon) * kx * scale;
  const py = p => h / 2 - (p[0] - cLat) * scale;

  if (pts.length > 1) {
    g.beginPath();
    pts.forEach((p, i) => { const x = px(p), y = py(p); i ? g.lineTo(x, y) : g.moveTo(x, y); });
    g.strokeStyle = '#2563eb'; g.lineWidth = 3; g.lineJoin = 'round'; g.lineCap = 'round';
    g.shadowColor = 'rgba(37,99,235,.35)'; g.shadowBlur = 10; g.stroke(); g.shadowBlur = 0;
    g.beginPath(); g.arc(px(pts[0]), py(pts[0]), 5, 0, Math.PI * 2);
    g.fillStyle = '#fff'; g.fill(); g.lineWidth = 2.5; g.strokeStyle = '#10b981'; g.stroke();
  }
  if (cur) {
    const x = px(cur), y = py(cur);
    g.beginPath(); g.arc(x, y, 12, 0, Math.PI * 2); g.fillStyle = 'rgba(37,99,235,.15)'; g.fill();
    g.beginPath(); g.arc(x, y, 6, 0, Math.PI * 2); g.fillStyle = '#2563eb'; g.fill();
    g.lineWidth = 2.5; g.strokeStyle = '#fff'; g.stroke();
  }
}

async function pollTrack() {
  try {
    const r = await api('/api/track');
    if (Array.isArray(r.pts)) {
      S.track = r.pts;
      if (S.line) S.line.setLatLngs(S.track.map(p => [p[0], p[1]]));
      if (S.tab === 'track' || !S.mapReady) {
        drawTrackCanvas(S.track, S.data && S.data.gps.fix > 0 ? [S.data.gps.lat, S.data.gps.lon] : null);
      }
    }
  } catch (e) {}
  setTimeout(pollTrack, 5000);
}

/* ============================================================
 *  设置页（配置 + OTA）
 * ============================================================ */
/* 常用时区及代表城市（按偏移分钟数升序；含半小时/45 分钟时区） */
const TZ_CITIES = [
  [-720, '贝克岛 / 豪兰岛（无人区）'],
  [-660, '帕果帕果 / 纽埃'],
  [-600, '檀香山 / 塔希提'],
  [-570, '马克萨斯群岛'],
  [-540, '安克雷奇'],
  [-480, '洛杉矶 / 温哥华 / 旧金山 / 西雅图'],
  [-420, '丹佛 / 凤凰城 / 卡尔加里'],
  [-360, '芝加哥 / 墨西哥城 / 温尼伯'],
  [-300, '纽约 / 多伦多 / 利马 / 波哥大'],
  [-240, '圣地亚哥 / 加拉加斯 / 哈利法克斯'],
  [-210, '圣约翰斯'],
  [-180, '圣保罗 / 布宜诺斯艾利斯 / 蒙得维的亚'],
  [-120, '费尔南多·迪诺罗尼亚'],
  [-60, '亚速尔群岛 / 佛得角'],
  [0, '伦敦 / 都柏林 / 里斯本 / 雷克雅未克'],
  [60, '柏林 / 巴黎 / 罗马 / 马德里 / 阿姆斯特丹'],
  [120, '开罗 / 雅典 / 赫尔辛基 / 约翰内斯堡'],
  [180, '莫斯科 / 伊斯坦布尔 / 利雅得 / 内罗毕'],
  [210, '德黑兰'],
  [240, '迪拜 / 阿布扎比 / 巴库 / 马斯喀特'],
  [270, '喀布尔'],
  [300, '卡拉奇 / 塔什干 / 叶卡捷琳堡 / 阿拉木图'],
  [330, '新德里 / 孟买 / 科伦坡'],
  [345, '加德满都'],
  [360, '达卡 / 比什凯克 / 鄂木斯克'],
  [390, '仰光 / 科科斯群岛'],
  [420, '曼谷 / 雅加达 / 河内 / 胡志明市'],
  [480, '北京 / 上海 / 香港 / 台北 / 新加坡 / 吉隆坡 / 珀斯'],
  [540, '东京 / 首尔 / 大阪 / 雅库茨克'],
  [570, '阿德莱德 / 达尔文'],
  [600, '悉尼 / 墨尔本 / 布里斯班 / 关岛'],
  [630, '豪勋爵岛'],
  [660, '努美阿 / 所罗门群岛 / 马加丹'],
  [720, '奥克兰 / 斐济 / 堪察加'],
  [765, '查塔姆群岛'],
  [780, '阿皮亚 / 努库阿洛法'],
  [840, '基里蒂马蒂（圣诞岛）']
];
const TZ_NAMES = {};
TZ_CITIES.forEach(([m, c]) => { TZ_NAMES[m] = c; });
function fillTzSelect() {
  const sel = $('#tz');
  if (!sel) return;
  sel.innerHTML = '';
  TZ_CITIES.forEach(([m, c]) => {
    const o = document.createElement('option');
    o.value = String(m);
    o.textContent = `${tzLabel(m)} · ${c}`;
    sel.appendChild(o);
  });
}

const RESET_REASON = ['未知', '上电复位', '外部复位', '软件复位', '异常/看门狗复位', '中断看门狗', '任务看门狗', '看门狗', '深度睡眠唤醒', '欠压复位', 'SDIO 复位'];
const SRC_SHORT = { PPS: 'PPS 硬件授时', NMEA: 'NMEA 报文授时', SNTP: '网络临时授时', RTC: 'RTC 保持', none: '等待授时' };
function kbStr(v) { return Math.round((v || 0) / 1024) + ' KB'; }
function tzShort(tz) { return (TZ_NAMES[tz] || '').split(' / ')[0]; }

async function loadDeviceInfo() {
  try { S.debug = await api('/api/debug'); } catch (e) { /* 保留旧值 */ }
  if (PAGE === 'settings' && S.data) renderSettings(S.data);
}

function renderSettings(d) {
  const w = d.wifi || {}, sy = d.sys || {}, g = d.gps || {}, p = d.pps || {};
  const dbg = S.debug || {};
  const dn = $('#devNet');
  const apUp = w.apOn === true;
  if (dn) dn.textContent = w.sta
    ? `已连接 ${w.ssid} · ${w.rssi} dBm${apUp ? ' · 热点开启' : ''}`
    : (apUp ? `热点模式 · ${w.apClients || 0} 个客户端` : '未连接路由器 · 热点已关闭');
  setText('devIp', w.sta ? w.ip : (apUp ? (w.apIp || '192.168.4.1') : '—'));
  setText('devMac', w.mac || '—');
  setText('devVer', 'v' + (sy.ver || dbg.fw || '—'));
  setText('devChip', dbg.chip || '—');
  const cpuNow = sy.cpuMHz || dbg.cpuMHz;
  setText('devCpu', cpuNow ? cpuNow + ' MHz' : '—');
  setText('devFlash', dbg.flashKB ? dbg.flashKB + ' KB（' + (dbg.flashKB / 1024).toFixed(0) + ' MB）' : '—');
  setText('devHeap', kbStr(sy.heap) + (dbg.heapMin ? '（最低 ' + kbStr(dbg.heapMin) + '）' : ''));
  setText('devReset', dbg.resetReason !== undefined ? (RESET_REASON[dbg.resetReason] || '未知') : '—');
  setText('devAp', apUp
    ? `${w.ap || 'GPS-Clock-XXXX'}（${w.apIp || '192.168.4.1'}） · ${S.mdns || 'gps.local'}`
    : `已关闭 · ${S.mdns || 'gps.local'}`);
  setText('devWifiPs', w.wifiPs === false ? '关闭' : '开启（Modem-sleep）');
  setText('devLed', sy.ledOn === false ? '关闭' : '开启');
  setText('devGps', `ATGM336H（北斗+GPS） · ${sy.baud || '—'} bps${dbg.autoBaud === false ? '（固定）' : '（自动识别）'}`);
  setText('devGpsState', g.fix > 0 ? `已定位 · ${g.sats} 颗 · HDOP ${(g.hdop || 0).toFixed(2)}` : '未定位');
  const ppsTxt = p.active ? (p.synced ? `已锁定 ${dur(p.lockAgeSec || 0)}` : '脉冲中') : '未接入';
  setText('devSrc', `${SRC_SHORT[d.src] || d.src || '—'} · PPS ${ppsTxt}`);
  const tzName = tzShort(d.tz);
  setText('devLocale', `${tzLabel(d.tz)}${tzName ? ' ' + tzName : ''} · ${d.coordFmt === 'dms' ? '度分秒' : '十进制度'}`);
  const drv = (S.oled === 'sh1106') ? 'SH1106' : 'SSD1306';
  setText('devOled', !sy.oled ? '未检测到' : `${drv} · ${sy.oledOn === false ? '已熄屏' : '显示中'}`);
  setText('devTft', !sy.tft ? '未初始化' : `ST7789 240×320 · ${sy.tftOn === false ? '已关闭' : '显示中'}${sy.tftRot ? ' · 翻转180°' : ''}`);
  setText('devUp', `${dur(sy.up)} · NTP 应答 ${d.ntp ? d.ntp.served : 0} 次`);
}

async function loadConfig() {
  const c = await api('/api/config');
  const set = (id, v) => { const el = document.getElementById(id); if (el) el.value = v; };
  set('ssid', c.ssid || '');
  set('baud', String(c.baud || 9600));
  set('tz', String(typeof c.tz === 'number' ? c.tz : 480));
  const ab = $('#autoBaud'); if (ab) ab.checked = c.autoBaud !== false;
  if (c.oled) set('oledType', c.oled);
  S.oled = c.oled || 'ssd1306';
  S.mdns = c.mdns || 'gps.local';
  const oo = $('#oledOn'); if (oo) oo.checked = c.oledOn !== false;
  const to = $('#tftOn'); if (to) to.checked = c.tftOn !== false;
  set('tftRot', String(c.tftRot === 1 ? 1 : 0));
  const lo = $('#ledOn'); if (lo) lo.checked = c.ledOn !== false;
  const ao = $('#apOn'); if (ao) ao.checked = c.apOn === true;
  const wp = $('#wifiPs'); if (wp) wp.checked = c.wifiPs !== false;
  updateCoordUI(c.coordFmt === 'dms' ? 'dms' : 'dd');
  const pw = $('#pass'); if (pw) pw.placeholder = c.hasPass ? '已保存（留空不修改）' : '未设置';
  const apInfo = $('#apInfo');
  if (apInfo && c.ap) {
    const apOnNow = c.apRunning === true;
    apInfo.innerHTML = `<div class="ap-status ${apOnNow ? 'on' : ''}">${apOnNow ? '● 热点运行中' : '○ 热点未开启（当前仅 STA 连接路由器）'}</div>`
      + `<span class="ap-chip">热点 <b>${c.ap}</b></span><span class="ap-chip">密码 <b>${c.apPass || 'gps12345'}</b></span><span class="ap-chip">地址 <b>192.168.4.1</b></span><span class="ap-chip">mDNS <b>${c.mdns || 'gps.local'}</b></span>`;
  }
  if (PAGE === 'settings') {
    if (S.data) renderSettings(S.data);
    loadDeviceInfo();
    loadAgnssInfo();
  }
}

function cfgMsg(text, err) {
  const el = $('#cfgMsg');
  if (!el) return;
  el.textContent = text;
  el.className = 'cfg-msg' + (err ? ' err' : '');
  clearTimeout(cfgMsg._t);
  if (!err) cfgMsg._t = setTimeout(() => { el.textContent = ''; }, 4000);
}

async function saveConfig() {
  const btn = $('#btnSave');
  if (btn) btn.disabled = true;
  try {
    const body = new URLSearchParams({
      ssid: $('#ssid').value.trim(),
      pass: $('#pass').value,
      baud: $('#baud').value,
      tz: $('#tz').value,
      autoBaud: $('#autoBaud').checked ? '1' : '0',
      oled: $('#oledType') ? $('#oledType').value : 'ssd1306',
      oledOn: ($('#oledOn') && !$('#oledOn').checked) ? '0' : '1',
      tftOn: ($('#tftOn') && !$('#tftOn').checked) ? '0' : '1',
      tftRot: $('#tftRot') ? $('#tftRot').value : '0',
      ledOn: ($('#ledOn') && !$('#ledOn').checked) ? '0' : '1',
      apOn: ($('#apOn') && $('#apOn').checked) ? '1' : '0',
      wifiPs: ($('#wifiPs') && !$('#wifiPs').checked) ? '0' : '1',
      coordFmt: $('#coordFmt') ? $('#coordFmt').value : 'dd'
    });
    const r = await api('/api/config', { method: 'POST', headers: { 'Content-Type': 'application/x-www-form-urlencoded' }, body });
    cfgMsg(r.msg || '已保存');
    $('#pass').value = '';
    updateCoordUI(body.get('coordFmt'));
    if (!DEMO) loadConfig().catch(() => {});
  } catch (e) {
    cfgMsg(e.message || '保存失败', true);
  }
  if (btn) btn.disabled = false;
}

async function setOledOn(on) {
  const el = $('#oledOn');
  if (el) el.disabled = true;
  try {
    const r = await api('/api/oled?on=' + (on ? '1' : '0'));
    const nowOn = r && r.on !== false;
    if (el) el.checked = nowOn;
    toast(nowOn ? 'OLED 屏幕已开启' : 'OLED 屏幕已关闭（熄屏）');
  } catch (e) {
    if (el) el.checked = !on;
    toast(e.message || '屏幕切换失败');
  }
  if (el) el.disabled = false;
}

/* ---------- ATGM336H 配置（中科微 PCAS NMEA 指令，ESP32-S3 UART2 GPIO17/18） ---------- */
async function gpsCfgAction(kind) {
  const msg = $('#gpsCfgMsg'), btn = $('#btnGpsCfg'), btnR = $('#btnGpsRestore'), btnI = $('#btnGpsInfo');
  if (kind === 'cfg' && !confirm('确认向 ATGM336H 下发 GPS+北斗双模 + 1Hz 配置？\n\n· PCAS04,3：GPS + 北斗双模\n· PCAS02,1000：1Hz 输出\n· PCAS00：保存到模块 Flash（掉电保持）')) return;
  if (kind === 'restore' && !confirm('确认恢复 ATGM336H 默认输出配置？\n\n· 重新开启标准 NMEA 语句集合（GGA/GLL/GSA/GSV/RMC/VTG/ZDA/TXT）\n· GPS+北斗双模 + 1Hz 并保存\n· 不做清星历的冷启动，不影响 AGNSS 缓存')) return;
  const url = kind === 'cfg' ? '/api/gps_cfg' : (kind === 'restore' ? '/api/gps_restore' : '/api/gps_info');
  const labels = { cfg: ['下发中…', '下发 北斗+GPS 双模 + 1Hz'], restore: ['恢复中…', '恢复默认输出'], info: ['查询中…', '查询模块版本'] };
  if (btn) btn.disabled = true;
  if (btnR) btnR.disabled = true;
  if (btnI) btnI.disabled = true;
  if (btn && kind === 'cfg') btn.textContent = labels.cfg[0];
  if (btnR && kind === 'restore') btnR.textContent = labels.restore[0];
  if (btnI && kind === 'info') btnI.textContent = labels.info[0];
  if (msg) { msg.textContent = kind === 'info' ? '正在发送 $PCAS06,0 并等待回复…' : '正在经 UART2 发送 PCAS 指令（无 ACK，随后以 NMEA 输出验证）…'; msg.className = 'cfg-msg'; }
  try {
    const r = await api(url);
    if (kind === 'info') {
      const txt = (r.lines || '').trim().replace(/\n/g, ' | ');
      if (msg) { msg.textContent = txt || '未收到回复（模块可能不支持 PCAS06 或串口未接）'; msg.className = 'cfg-msg'; }
    } else {
      const steps = r.steps || [];
      const sentN = steps.filter(x => x.sent).length;
      if (msg) { msg.textContent = `${r.msg || '已发送'}（${sentN}/${steps.length} 条）`; msg.className = 'cfg-msg'; }
      toast(kind === 'cfg' ? 'ATGM336H 双模 + 1Hz 配置已下发' : 'ATGM336H 默认输出已恢复');
      setTimeout(() => { if (msg) msg.textContent = ''; }, 8000);
    }
  } catch (e) {
    if (msg) { msg.textContent = e.message || '操作失败'; msg.className = 'cfg-msg err'; }
    toast(e.message || '操作失败');
  }
  if (btn) { btn.disabled = false; btn.textContent = labels.cfg[1]; }
  if (btnR) { btnR.disabled = false; btnR.textContent = labels.restore[1]; }
  if (btnI) { btnI.disabled = false; btnI.textContent = labels.info[1]; }
}

/* ---------- AGNSS 星历：联网下载并注入 / 回注 Flash 缓存 ---------- */
async function loadAgnssInfo() {
  const el = $('#agnssInfo');
  if (!el) return;
  try {
    const s = await api('/api/agnss_status');
    const c = s.cache || {};
    if (!c.present) {
      el.textContent = '星历缓存：无（联网后自动下载，或点「下载并注入星历」）';
    } else {
      const age = (c.ageSec >= 0) ? dur(c.ageSec) + '前' : '时间未知';
      el.textContent = `星历缓存：${c.bytes} 字节 · ${c.frames} 帧（GPS ${c.gpsEph} + 北斗 ${c.bdsEph}）· 更新于 ${age}` + ((s.last && s.last.msg) ? ` · 最近：${s.last.msg}` : '');
    }
  } catch (e) {
    el.textContent = '星历缓存：读取失败';
  }
}

async function runAgnss(cacheOnly) {
  const btn = $('#btnAgnss'), btnC = $('#btnAgnssCache'), msg = $('#agnssMsg');
  if (btn) btn.disabled = true;
  if (btnC) btnC.disabled = true;
  if (btn && !cacheOnly) btn.textContent = '下载中…';
  if (btnC && cacheOnly) btnC.textContent = '回注中…';
  if (msg) { msg.textContent = cacheOnly ? '正在把 Flash 缓存的星历包经 UART2 注入模块…' : '正在连接 AGNSS 网关下载星历并注入模块（约 1–5 秒）…'; msg.className = 'cfg-msg'; }
  try {
    const r = await api(cacheOnly ? '/api/agnss?src=cache' : '/api/agnss');
    if (msg) { msg.textContent = r.msg || (r.ok ? '已完成' : '失败'); msg.className = 'cfg-msg' + (r.ok ? '' : ' err'); }
    toast(r.ok ? 'AGNSS 星历已注入模块' : 'AGNSS 操作失败');
    loadAgnssInfo();
  } catch (e) {
    if (msg) { msg.textContent = e.message || 'AGNSS 操作失败'; msg.className = 'cfg-msg err'; }
    toast(e.message || 'AGNSS 操作失败');
  }
  if (btn) { btn.disabled = false; btn.textContent = '下载并注入星历'; }
  if (btnC) { btnC.disabled = false; btnC.textContent = '回注 Flash 缓存'; }
}

/* ---------- 坐标显示格式（十进制度 / 度分秒） ---------- */
function updateCoordUI(fmt) {
  const dmsMode = fmt === 'dms';
  $$('#coordSwitch, #dashCoordSwitch').forEach(el => { el.checked = dmsMode; });
  const sel = $('#coordFmt'); if (sel) sel.value = dmsMode ? 'dms' : 'dd';
  const a = $('#coordLblDD'), b = $('#coordLblDMS');
  if (a) a.classList.toggle('on', !dmsMode);
  if (b) b.classList.toggle('on', dmsMode);
  const da = $('#dashCoordLblDD'), db = $('#dashCoordLblDMS');
  if (da) da.classList.toggle('on', !dmsMode);
  if (db) db.classList.toggle('on', dmsMode);
  if (S.data) S.data.coordFmt = fmt;
  if (PAGE === 'position' && S.data) renderPosition(S.data);
  if (PAGE === 'dashboard' && S.data) renderDashboard(S.data);
}
async function setCoordFmt(fmt) {
  const els = $$('#coordSwitch, #dashCoordSwitch');
  const prev = (S.data && S.data.coordFmt) || 'dd';
  els.forEach(e => { e.disabled = true; });
  updateCoordUI(fmt);
  try {
    const r = await api('/api/coord?fmt=' + encodeURIComponent(fmt));
    const cur = (r && r.coordFmt) || fmt;
    els.forEach(e => { e.disabled = false; });
    updateCoordUI(cur);
    toast(cur === 'dms' ? '坐标显示：度分秒' : '坐标显示：十进制度');
  } catch (e) {
    updateCoordUI(prev);
    toast(e.message || '坐标格式切换失败');
  }
  els.forEach(e => { e.disabled = false; });
}

async function scanWifi() {
  const btn = $('#btnScan');
  if (btn) { btn.disabled = true; btn.textContent = '扫描中…'; }
  try {
    const list = await api('/api/scan');
    const sel = $('#scanList');
    sel.innerHTML = '<option value="">— 选择扫描到的网络 —</option>' + (list || []).map(n =>
      `<option value="${String(n.ssid).replace(/"/g, '&quot;')}">${n.ssid}（${n.rssi} dBm${n.enc ? '' : ' · 开放'}）</option>`
    ).join('');
    sel.classList.remove('hidden');
    if (!list || !list.length) cfgMsg('没有扫描到 Wi-Fi', true);
  } catch (e) {
    cfgMsg(e.message || '扫描失败', true);
  }
  if (btn) { btn.disabled = false; btn.textContent = '扫描'; }
}

async function doAction(cmd, confirmText) {
  if (confirmText && !confirm(confirmText)) return false;
  try {
    const r = await api('/api/action', { method: 'POST', headers: { 'Content-Type': 'application/x-www-form-urlencoded' }, body: new URLSearchParams({ cmd }) });
    toast(r.msg || '已执行');
    return r;
  } catch (e) {
    toast(e.message || '操作失败');
    return null;
  }
}

/* ---------- OTA ---------- */
function otaMsg(text, cls) {
  const el = $('#otaMsg');
  if (!el) return;
  el.textContent = text;
  el.className = 'ota-msg' + (cls ? ' ' + cls : '');
}

async function waitReboot() {
  otaMsg('固件已写入，设备正在重启，等待重新连接…', 'ok');
  for (let i = 0; i < 40; i++) {
    await new Promise(r => setTimeout(r, 2000));
    try {
      const r = await fetch('/api/status', { cache: 'no-store' });
      if (r.ok) { location.reload(); return; }
    } catch (e) {}
  }
  otaMsg('设备重启超时，请刷新页面重试（若仍无法访问，请检查 Wi-Fi 或重新上电）。', 'err');
}

function startOta() {
  if (S.otaBusy) return;
  const fEl = $('#otaFile');
  const f = fEl && fEl.files[0];
  if (!f) { otaMsg('请先选择固件 .bin 文件', 'err'); return; }
  if (!/\.bin$/i.test(f.name)) { otaMsg('固件文件应为 .bin 格式', 'err'); return; }
  const keyEl = $('#otaKey');
  const key = ((keyEl && keyEl.value) || '').trim();
  if (!confirm(`确认升级固件？\n\n文件：${f.name}\n大小：${(f.size / 1024).toFixed(1)} KB\n\n升级过程中请勿断电或关闭页面。`)) return;
  S.otaBusy = true;
  const btn = $('#btnOta'); if (btn) btn.disabled = true;
  const prog = $('#otaProg'); if (prog) prog.classList.add('show');
  const bar = $('#otaBar'); if (bar) bar.style.width = '0%';
  otaMsg('正在上传固件，请勿断电…', '');

  if (DEMO) {
    let p = 0;
    const t = setInterval(() => {
      p = Math.min(100, p + 8 + Math.random() * 10);
      if (bar) bar.style.width = p + '%';
      if (p >= 100) {
        clearInterval(t);
        otaMsg('（演示）升级成功，设备重启中…', 'ok');
        S.otaBusy = false; if (btn) btn.disabled = false;
      }
    }, 180);
    return;
  }

  const xhr = new XMLHttpRequest();
  xhr.open('POST', '/api/ota?key=' + encodeURIComponent(key));
  xhr.timeout = 180000;
  xhr.upload.onprogress = e => {
    if (e.lengthComputable) {
      const pct = Math.min(99, e.loaded / e.total * 100);
      if (bar) bar.style.width = pct.toFixed(1) + '%';
      otaMsg(`正在上传固件… ${pct.toFixed(0)}%（${(e.loaded / 1024).toFixed(0)} / ${(e.total / 1024).toFixed(0)} KB）`, '');
    }
  };
  xhr.onload = () => {
    let r = {};
    try { r = JSON.parse(xhr.responseText); } catch (e) {}
    S.otaBusy = false; if (btn) btn.disabled = false;
    if (xhr.status === 200 && r.ok) {
      if (bar) bar.style.width = '100%';
      waitReboot();
    } else {
      otaMsg('升级失败：' + (r.msg || ('HTTP ' + xhr.status)), 'err');
    }
  };
  xhr.onerror = () => { S.otaBusy = false; if (btn) btn.disabled = false; otaMsg('上传中断：网络连接失败，请确认设备在线后重试', 'err'); };
  xhr.ontimeout = () => { S.otaBusy = false; if (btn) btn.disabled = false; otaMsg('上传超时，请重试', 'err'); };
  const fd = new FormData();
  fd.append('firmware', f, f.name);
  xhr.send(fd);
}

/* ============================================================
 *  调试页（NMEA / API / 诊断）
 * ============================================================ */
let nmeaBusy = false;
async function pollNmea() {
  if (nmeaBusy) return;
  nmeaBusy = true;
  try {
    const txt = await api('/api/nmea');
    const box = $('#nmeaBox');
    if (box) {
      const stick = box.scrollHeight - box.scrollTop - box.clientHeight < 30;
      box.textContent = (txt && txt.trim()) ? txt.trim() : '尚未收到 NMEA 数据（请检查模块供电与 TX/RX 接线）';
      if (stick) box.scrollTop = box.scrollHeight;
    }
  } catch (e) {}
  nmeaBusy = false;
}

async function pollDebug() {
  try {
    const d = await api('/api/debug');
    const box = $('#debugBox');
    if (box) box.textContent = JSON.stringify(d, null, 2);
    setText('dbgAt', '更新于 ' + new Date().toLocaleTimeString('zh-CN', { hour12: false }));
  } catch (e) {}
}

/* ============================================================
 *  事件绑定
 * ============================================================ */
function bind() {
  const on = (sel, ev, fn) => { const el = $(sel); if (el) el.addEventListener(ev, fn); };

  on('#btnSave', 'click', saveConfig);
  on('#oledOn', 'change', e => setOledOn(e.target.checked));
  on('#btnGpsCfg', 'click', () => gpsCfgAction('cfg'));
  on('#btnGpsRestore', 'click', () => gpsCfgAction('restore'));
  on('#btnGpsInfo', 'click', () => gpsCfgAction('info'));
  on('#btnAgnss', 'click', () => runAgnss(false));
  on('#btnAgnssCache', 'click', () => runAgnss(true));
  on('#coordSwitch', 'change', e => setCoordFmt(e.target.checked ? 'dms' : 'dd'));
  on('#dashCoordSwitch', 'change', e => setCoordFmt(e.target.checked ? 'dms' : 'dd'));
  on('#btnScan', 'click', scanWifi);
  on('#scanList', 'change', e => { if (e.target.value) { $('#ssid').value = e.target.value; $('#pass').focus(); } });
  on('#btnReboot', 'click', () => doAction('reboot', '确认重启 ESP32？'));
  on('#btnClearWifi', 'click', () => doAction('clear_wifi', '确认清除已保存的 Wi-Fi 配置？清除后设备将打开配置热点（192.168.4.1），需重新连接热点配网。'));
  on('#btnClearTrack', 'click', async () => {
    if (!confirm('确认清除当前轨迹与里程统计？')) return;
    const r = await doAction('reset_track');
    if (r && r.ok) { S.track = []; if (S.line) S.line.setLatLngs([]); switchView(S.tab); }
  });
  $$('#segTabs button').forEach(b => b.addEventListener('click', () => switchView(b.dataset.view)));
  on('#btnFollow', 'click', () => {
    S.follow = true;
    if (S.mapReady && S.marker) S.map.setView(S.marker.getLatLng(), Math.max(S.map.getZoom(), 15));
    toast('已回到当前位置');
  });
  $$('.tabs .tab-btn').forEach(b => b.addEventListener('click', () => {
    S.cmdTab = b.dataset.tab;
    $$('.tabs .tab-btn').forEach(x => x.classList.toggle('on', x === b));
    updateCmdBox();
  }));
  on('#copyCmd', 'click', async () => {
    const txt = cmdFor(S.cmdTab, S.ip);
    try {
      await navigator.clipboard.writeText(txt);
      toast('命令已复制');
    } catch (e) {
      const ta = document.createElement('textarea');
      ta.value = txt; document.body.appendChild(ta); ta.select();
      try { document.execCommand('copy'); toast('命令已复制'); } catch (_) { toast('复制失败，请手动选择'); }
      document.body.removeChild(ta);
    }
  });
  on('#btnOta', 'click', startOta);
  on('#btnDebugRefresh', 'click', pollDebug);
  window.addEventListener('resize', () => {
    if (PAGE === 'sats' && S.data) drawSky(S.data.sats || []);
    if (PAGE === 'map' && (S.tab === 'track' || !S.mapReady)) drawTrackCanvas(S.track, S.data && S.data.gps.fix > 0 ? [S.data.gps.lat, S.data.gps.lon] : null);
  });
}

/* ============================================================
 *  主题（浅色 / 深色 / 跟随系统）
 * ============================================================ */
const THEME_KEY = 'gps_theme';
const THEME_LABEL = { light: '浅色', dark: '深色', system: '跟随系统' };
const THEME_ICONS = {
  light: '<svg viewBox="0 0 24 24"><circle cx="12" cy="12" r="4.2"/><path d="M12 2.5v2.2M12 19.3v2.2M2.5 12h2.2M19.3 12h2.2M5.3 5.3l1.6 1.6M17.1 17.1l1.6 1.6M18.7 5.3l-1.6 1.6M6.9 17.1l-1.6 1.6"/></svg>',
  dark: '<svg viewBox="0 0 24 24"><path d="M20 14.5A8.5 8.5 0 0 1 9.5 4a7 7 0 1 0 10.5 10.5z"/></svg>',
  system: '<svg viewBox="0 0 24 24"><rect x="3" y="4.5" width="18" height="12" rx="2"/><path d="M8 20h8M12 16.5V20"/></svg>'
};
function themePref() {
  try { const v = localStorage.getItem(THEME_KEY); return (v === 'light' || v === 'dark' || v === 'system') ? v : 'system'; }
  catch (e) { return 'system'; }
}
function systemPrefersDark() { return !!(window.matchMedia && window.matchMedia('(prefers-color-scheme: dark)').matches); }
function isDarkTheme() { return document.documentElement.dataset.theme === 'dark'; }
function applyTheme(pref, save) {
  const p = (pref === 'light' || pref === 'dark' || pref === 'system') ? pref : 'system';
  const dark = p === 'dark' || (p === 'system' && systemPrefersDark());
  document.documentElement.dataset.theme = dark ? 'dark' : 'light';
  document.documentElement.dataset.themePref = p;
  if (save !== false) { try { localStorage.setItem(THEME_KEY, p); } catch (e) {} }
  const ico = $('#themeIco');
  if (ico) ico.innerHTML = THEME_ICONS[p];
  const btn = $('#btnTheme');
  if (btn) {
    btn.title = `明暗主题：${THEME_LABEL[p]}（点击切换）`;
    btn.setAttribute('aria-label', btn.title);
  }
  $$('#themePop [data-theme-pref]').forEach(el => {
    const on = el.dataset.themePref === p;
    el.classList.toggle('on', on);
    const ck = el.querySelector('.ck');
    if (ck) ck.textContent = on ? '✓' : '';
  });
  if (S.data) {
    if (PAGE === 'sats') drawSky(S.data.sats || []);
    if (PAGE === 'map' && (S.tab === 'track' || !S.mapReady)) drawTrackCanvas(S.track, S.data.gps && S.data.gps.fix > 0 ? [S.data.gps.lat, S.data.gps.lon] : null);
  }
}

/* ============================================================
 *  顶栏增强：说明 / 状态 / 主题
 * ============================================================ */
function escHtml(s) {
  return String(s == null ? '' : s).replace(/[&<>"]/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c]));
}
function statusRow(k, v, cls) {
  return `<div class="st-row"><span class="k">${k}</span><span class="v ${cls || ''}">${v}</span></div>`;
}
function renderStatusPanel() {
  const el = $('#statusBody');
  if (!el) return;
  const d = S.data;
  if (!d) { el.innerHTML = '<div class="st-empty">正在读取设备状态…</div>'; return; }
  const g = d.gps || {}, w = d.wifi || {}, p = d.pps || {}, sy = d.sys || {};
  const ok = g.fix > 0;
  const rows = [];
  rows.push('<div class="st-sec">授时与定位</div>');
  rows.push(statusRow('时间源', `<span class="st-dot ${d.src === 'PPS' || d.src === 'NMEA' ? 'ok' : (d.src === 'none' ? 'bad' : 'warn')}"></span>${escHtml(SRC_SHORT[d.src] || d.src || '—')}`));
  rows.push(statusRow('GPS 报文年龄', d.gpsAge >= 0 ? d.gpsAge + ' ms' : '—', d.gpsAge >= 0 && d.gpsAge < 1500 ? 'good' : 'warnc'));
  rows.push(statusRow('定位', ok ? `${FIXTEXT[g.fix] || '已定位'} · ${g.sats} 颗 · HDOP ${(g.hdop || 0).toFixed(2)}` : '未定位', ok ? 'good' : 'warnc'));
  rows.push(statusRow('PPS 秒脉冲', p.active ? (p.synced ? `已锁定 ${dur(p.lockAgeSec || 0)}` : '脉冲中') : '未接入', p.active && p.synced ? 'good' : ''));
  if (p.synced) rows.push(statusRow('PPS 误差', `${p.errMs >= 0 ? '+' : ''}${p.errMs.toFixed(2)} ms <small>平均 |e| ${(p.avgAbsMs || 0).toFixed(2)} ms</small>`, Math.abs(p.errMs) < 5 ? 'good' : 'warnc'));
  rows.push(statusRow('授时成功率', d.gpsSyncWin ? `${d.gpsSyncRate}% <small>${d.gpsSyncHits}/${d.gpsSyncWin} 秒</small>` : '—'));
  rows.push(statusRow('坐标', ok ? `${g.lat.toFixed(5)}, ${g.lon.toFixed(5)} <small>${d.coordFmt === 'dms' ? '度分秒' : '十进制度'}</small>` : '—'));
  rows.push('<div class="st-sec">设备与网络</div>');
  rows.push(statusRow('网络', w.sta ? `${escHtml(w.ssid || '—')} · ${w.rssi} dBm${w.apOn ? ' · 热点开' : ''}` : (w.apOn ? `热点 ${escHtml(w.ap || '—')}` : '未连接'), w.sta ? (w.rssi > -70 ? 'good' : 'warnc') : 'warnc'));
  rows.push(statusRow('地址', w.sta ? `${escHtml(w.ip)} <small>mDNS ${escHtml(S.mdns || 'gps.local')}</small>` : (w.apOn ? `${escHtml(w.apIp || '192.168.4.1')} <small>热点 AP</small>` : '—')));
  rows.push(statusRow('CPU 主频', `${sy.cpuMHz || '—'} MHz`));
  rows.push(statusRow('固件 / 运行', `v${escHtml(sy.ver || '—')} · ${dur(sy.up)}`));
  rows.push(statusRow('空闲内存', kbStr(sy.heap)));
  rows.push(statusRow('GPS 串口', `${sy.baud || '—'} bps`));
  rows.push(statusRow('OLED 屏幕', !sy.oled ? '未检测到' : `${(S.oled === 'sh1106' ? 'SH1106' : 'SSD1306')} · ${sy.oledOn === false ? '已熄屏' : '显示中'}`));
  rows.push(statusRow('NTP 应答', `${d.ntp ? d.ntp.served : 0} 次${d.ntp && d.ntp.stratum ? ' <small>stratum ' + d.ntp.stratum + '</small>' : ''}`));
  el.innerHTML = rows.join('');
}
function refreshStatusPanel() {
  const pop = $('#statusPop');
  if (pop && pop.classList.contains('open')) renderStatusPanel();
}

const HELP_HTML = `
<div class="help-sec">
  <div class="help-t">设备概览</div>
  <p>ESP32-S3 N16R8（16MB Flash + 8MB PSRAM）+ ATGM336H（北斗+GPS）模块：室外定位、PPS/NMEA 校时、局域网 NTP 服务器、轨迹记录、Web 仪表盘、Wi-Fi OTA 升级与 AGNSS 星历下载注入。默认 1Hz 定位，接 PPS 秒脉冲后授时精度 &lt; 1 ms。</p>
</div>
<div class="help-sec">
  <div class="help-t">页面导航</div>
  <ul class="help-list">
    <li><b>总览</b>：大时钟、授时源、PPS 与定位/网络摘要。</li>
    <li><b>定位</b>：经纬度（十进制度/度分秒可切换）、海拔、速度、HDOP。</li>
    <li><b>卫星</b>：天空图、各系统卫星数量与 SNR 列表。</li>
    <li><b>授时</b>：当前授时源、系统时钟、NTP 地址与各平台校时命令、NTP 授时记录（CSV）。</li>
    <li><b>地图</b>：在线地图 / 轨迹图切换、里程与最高速度、GPX/CSV 导出。</li>
    <li><b>设置</b>：Wi-Fi 配网、Wi-Fi 省电与热点 AP 开关、GPS 波特率、时区、OLED/LED 开关、坐标格式、ATGM336H 双模/1Hz 配置、AGNSS 星历下载与注入、设备信息、OTA 升级。</li>
    <li><b>调试</b>：API 列表、原始 NMEA 与诊断 JSON。</li>
  </ul>
</div>
<div class="help-sec">
  <div class="help-t">接线速查</div>
  <table class="help-tbl">
    <tr><th>模块引脚</th><th>ESP32-S3</th><th>说明</th></tr>
    <tr><td>GPS TXD</td><td>GPIO17（RX2）</td><td>必须交叉：模块 TX → 板子 RX2</td></tr>
    <tr><td>GPS RXD</td><td>GPIO18（TX2）</td><td>模块 RX ← 板子 TX2</td></tr>
    <tr><td>GPS VCC / GND</td><td>3V3 / GND</td><td>ATGM336H 推荐 3.3V 供电，务必共地，TX/RX 为 3.3V 电平</td></tr>
    <tr><td>GPS PPS（可选）</td><td>GPIO16</td><td>接上后授时精度从 ±100 ms 提升到 &lt;1 ms</td></tr>
    <tr><td>OLED SDA / SCL</td><td>GPIO8 / GPIO9</td><td>0.96" SSD1306（或 SH1106），3V3 供电</td></tr>
    <tr><td>LED1 / LED2</td><td>GPIO4 / GPIO5</td><td>各串 220Ω–1kΩ 到 GND</td></tr>
  </table>
</div>
<div class="help-sec">
  <div class="help-t">使用提示</div>
  <ul class="help-list">
    <li>GPS 陶瓷天线面朝上，放在室外或靠南窗台；首次冷启动通常 30–60 秒，联网后会自动下载 AGNSS 星历辅助定位。</li>
    <li>未接 PPS 时使用 NMEA 报文授时（约 ±100 ms）；PPS 接 GPIO16 后每秒硬件对齐。</li>
    <li>ESP32-S3 N16R8 需避让 GPIO26–37（Flash/PSRAM）、GPIO19/20（USB）、GPIO43/44（UART0）和 GPIO0/3/45/46（启动脚）。</li>
    <li>AGNSS 星历：设置页可手动「下载并注入星历」或「回注 Flash 缓存」；缓存位于 16MB Flash 的 agnss 分区，2 小时自动更新一次。</li>
    <li>设备热点：<b>GPS-Clock-XXXX</b> / 密码 <b>gps12345</b> / 地址 <b>192.168.4.1</b>；mDNS 域名 <b>gps.local</b>。</li>
    <li>OTA 升级：设置页上传 <b>firmware.bin</b>，默认密码 <b>gpsota</b>；双槽分区，升级失败不影响当前固件。</li>
    <li>右上角「主题」可切换 浅色 / 深色 / 跟随系统；「状态」可随时查看实时授时、定位与网络信息。</li>
    <li>所有数据接口带 CORS，索引见「调试」页或访问 <b>/api</b>。</li>
  </ul>
</div>`;

function enhanceHeader() {
  const right = $('.nav-right');
  if (!right || $('#btnHelp')) return;
  const icoHelp = '<svg viewBox="0 0 24 24"><circle cx="12" cy="12" r="9"/><path d="M9.6 9.2a2.5 2.5 0 1 1 3.6 2.2c-.8.4-1.2.9-1.2 1.8"/><circle cx="12" cy="16.8" r=".8" fill="currentColor" stroke="none"/></svg>';
  const icoStatus = '<svg viewBox="0 0 24 24"><path d="M4 17l4.5-5 3.5 3 5-7 3 2.5"/><path d="M4 20h16"/></svg>';
  const makeBtn = (id, label, title) => {
    const b = document.createElement('button');
    b.type = 'button'; b.id = id; b.className = 'nav-btn'; b.title = title;
    b.innerHTML = `<span class="nav-btn-ico"></span><span>${label}</span>`;
    return b;
  };
  const help = makeBtn('btnHelp', '说明', '使用说明与接线');
  help.querySelector('.nav-btn-ico').innerHTML = icoHelp;
  const status = makeBtn('btnStatus', '状态', '设备实时状态');
  status.querySelector('.nav-btn-ico').innerHTML = icoStatus;
  const theme = makeBtn('btnTheme', '主题', '明暗主题（浅色 / 深色 / 跟随系统）');
  theme.querySelector('.nav-btn-ico').id = 'themeIco';
  theme.querySelector('#themeIco').innerHTML = THEME_ICONS[themePref()];
  right.insertBefore(help, right.firstChild);
  right.insertBefore(status, help.nextSibling);
  right.insertBefore(theme, status.nextSibling);

  const statusPop = document.createElement('div');
  statusPop.id = 'statusPop'; statusPop.className = 'popover status-pop';
  statusPop.innerHTML = '<div class="pop-h"><div class="pop-t">设备状态</div><span class="pop-live"><i></i>实时刷新</span></div><div id="statusBody" class="status-body"></div>';
  right.appendChild(statusPop);

  const themePop = document.createElement('div');
  themePop.id = 'themePop'; themePop.className = 'popover theme-pop';
  themePop.innerHTML = '<div class="pop-t">明暗主题</div>' + ['system', 'light', 'dark'].map(k =>
    `<button type="button" class="theme-opt" data-theme-pref="${k}"><span class="ck"></span><span class="t-ico">${THEME_ICONS[k]}</span><span class="t-lbl">${THEME_LABEL[k]}</span><span class="t-sub">${k === 'system' ? '随系统外观自动切换' : (k === 'light' ? '浅色白底' : '深色暗底')}</span></button>`).join('');
  right.appendChild(themePop);

  const mask = document.createElement('div');
  mask.id = 'helpModal'; mask.className = 'modal-mask';
  mask.innerHTML = `<div class="modal" role="dialog" aria-modal="true" aria-labelledby="helpTitle"><div class="modal-h"><div class="modal-title"><span class="modal-ico">${icoHelp}</span><h3 id="helpTitle">使用说明</h3></div><button type="button" class="modal-x" id="btnHelpClose" aria-label="关闭">×</button></div><div class="modal-b">${HELP_HTML}</div></div>`;
  document.body.appendChild(mask);

  const closePops = () => {
    $$('.popover.open').forEach(p => p.classList.remove('open'));
    $$('.nav-btn.active').forEach(b => b.classList.remove('active'));
  };
  const togglePop = (btn, pop, onOpen) => {
    const was = pop.classList.contains('open');
    closePops();
    if (!was) {
      pop.classList.add('open'); btn.classList.add('active');
      if (onOpen) onOpen();
    }
  };
  help.addEventListener('click', e => { e.stopPropagation(); closePops(); mask.classList.add('show'); });
  status.addEventListener('click', e => { e.stopPropagation(); togglePop(status, statusPop, renderStatusPanel); });
  theme.addEventListener('click', e => { e.stopPropagation(); togglePop(theme, themePop); });
  themePop.addEventListener('click', e => {
    const b = e.target.closest('[data-theme-pref]');
    if (!b) return;
    applyTheme(b.dataset.themePref, true);
    closePops();
    toast('主题：' + THEME_LABEL[b.dataset.themePref]);
  });
  $('#btnHelpClose').addEventListener('click', () => mask.classList.remove('show'));
  mask.addEventListener('click', e => { if (e.target === mask) mask.classList.remove('show'); });
  document.addEventListener('click', e => {
    if (e.target.closest('.popover') || e.target.closest('.nav-btn')) return;
    closePops();
  });
  document.addEventListener('keydown', e => {
    if (e.key === 'Escape') { closePops(); mask.classList.remove('show'); }
  });
  if (window.matchMedia) {
    const mq = window.matchMedia('(prefers-color-scheme: dark)');
    const onSys = () => { if (themePref() === 'system') applyTheme('system', false); };
    if (mq.addEventListener) mq.addEventListener('change', onSys); else if (mq.addListener) mq.addListener(onSys);
  }
  applyTheme(themePref(), false);
}

/* ============================================================
 *  圆圈问号悬浮提示（标题后的 .help-q，data-tip 为 HTML）
 * ============================================================ */
function initHelpTips() {
  const pop = document.createElement('div');
  pop.id = 'tipPop';
  document.body.appendChild(pop);
  let cur = null, shownAt = 0;
  const hide = () => { if (cur) cur.classList.remove('on'); cur = null; pop.classList.remove('show'); };
  const place = el => {
    pop.innerHTML = el.dataset.tip || '';
    pop.classList.add('show');
    const r = el.getBoundingClientRect(), pr = pop.getBoundingClientRect();
    let left = r.left + r.width / 2 - pr.width / 2;
    left = Math.max(8, Math.min(left, window.innerWidth - pr.width - 8));
    let top = r.bottom + 8;
    if (top + pr.height > window.innerHeight - 8) top = Math.max(8, r.top - pr.height - 8);
    pop.style.left = Math.round(left) + 'px';
    pop.style.top = Math.round(top) + 'px';
  };
  const show = el => {
    if (!el.dataset.tip) return;
    if (cur && cur !== el) cur.classList.remove('on');
    cur = el; shownAt = Date.now(); el.classList.add('on'); place(el);
  };
  window.__refreshTip = el => { if (cur === el) place(el); };
  document.addEventListener('pointerover', e => {
    if (e.pointerType === 'touch') return;
    const el = e.target.closest && e.target.closest('.help-q');
    if (el) show(el);
  });
  document.addEventListener('pointerout', e => {
    if (e.pointerType === 'touch') return;
    const el = e.target.closest && e.target.closest('.help-q');
    if (el && cur === el) hide();
  });
  document.addEventListener('click', e => {
    const el = e.target.closest && e.target.closest('.help-q');
    if (!el) { if (cur) hide(); return; }
    e.preventDefault();
    if (cur === el && Date.now() - shownAt > 350) hide(); else show(el);
  });
  document.addEventListener('keydown', e => { if (e.key === 'Escape' && cur) hide(); });
  window.addEventListener('scroll', hide, true);
  window.addEventListener('resize', hide);
}

/* ============================================================
 *  首页圆盘时钟（SVG 双表盘：本地时区 + UTC，指针平滑转动）
 * ============================================================ */
function initAnalogClock() {
  const gs = document.querySelectorAll('.analog .clockTicks');
  if (!gs.length) return;
  let s = '';
  for (let i = 0; i < 60; i++) {
    const a = (i * 6 - 90) * Math.PI / 180, major = i % 5 === 0;
    const r1 = major ? 73 : 78, r2 = 84;
    s += `<line x1="${(100 + Math.cos(a) * r1).toFixed(1)}" y1="${(100 + Math.sin(a) * r1).toFixed(1)}" x2="${(100 + Math.cos(a) * r2).toFixed(1)}" y2="${(100 + Math.sin(a) * r2).toFixed(1)}" stroke="${major ? '#7dd3fc' : 'rgba(148,163,184,.42)'}" stroke-width="${major ? 2.4 : 1}" stroke-linecap="round"/>`;
  }
  gs.forEach(g => { g.innerHTML = s; });
}
function setAnalogClock(localT, utcT) {
  const setOne = (wrapId, t) => {
    const wrap = document.getElementById(wrapId);
    if (!wrap) return;
    wrap.classList.toggle('off', !t);
    if (!t) return;
    const h = t.getUTCHours() % 12, m = t.getUTCMinutes(), s = t.getUTCSeconds() + t.getUTCMilliseconds() / 1000;
    const rot = (cls, deg) => { const el = wrap.querySelector('.' + cls); if (el) el.setAttribute('transform', `rotate(${deg.toFixed(2)} 100 100)`); };
    rot('hrHand', (h + m / 60 + s / 3600) * 30);
    rot('minHand', (m + s / 60) * 6);
    rot('secHand', s * 6);
  };
  setOne('analogLocal', localT);
  setOne('analogUtc', utcT);
}

/* ============================================================
 *  启动
 * ============================================================ */
function boot() {
  fillTzSelect();
  enhanceHeader();
  initHelpTips();
  initAnalogClock();
  initNavClock();
  bind();
  const base = $('#apiBase');
  if (base) base.textContent = (location.protocol.startsWith('http') && !DEMO) ? location.origin : 'http://<设备IP>';
  if (DEMO) {
    const pills = $('#pills');
    if (pills) {
      const tag = document.createElement('span');
      tag.className = 'pill warn';
      tag.innerHTML = '<i></i><span>演示数据（离线预览）</span>';
      pills.appendChild(tag);
    }
    // 离线预览时 API / 导出链接不可用
    $$('a[href^="/api/"]').forEach(a => { a.removeAttribute('href'); a.style.opacity = .5; a.title = '离线预览不可用'; });
  }
  pollStatus();
  if (PAGE === 'dashboard' || PAGE === 'ntp') updateCmdBox();
  if (PAGE === 'ntp') pollNtpLog();
  if (PAGE === 'map') {
    pollTrack();
    loadLeaflet().then(ok => { initMap(); });
  }
  if (PAGE === 'debug') {
    setInterval(pollNmea, 2000);
    pollNmea();
    pollDebug();
    setInterval(pollDebug, 5000);
  }
  tickClock();
}
boot();
})();
