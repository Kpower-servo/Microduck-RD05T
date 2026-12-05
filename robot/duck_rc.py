#!/usr/bin/env python3
import http.server, json, os, random, re, shutil, socket, subprocess, threading, time

SOCK_PATH = "/run/robotd.sock"
ROBOTCTL = os.environ.get("ROBOTCTL_PATH") or shutil.which("robotctl") or "/home/spiiling/microduck/target/release/robotctl"
RC_TOKEN = os.environ.get("DUCK_RC_TOKEN", "").strip()
ALSA_CARD = "1"
ALSA_CONTROLS = ("Line DAC", "Mono DAC", "HP DAC", "HPCOM DAC")
ALSA_MAX = 118
RANDOM_TAGS = ("chirp", "coo", "inquire", "greet", "peck")

HTML = """<!doctype html>
<html lang="zh-CN">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,maximum-scale=1,user-scalable=no,viewport-fit=cover">
<title>MicroDuck RD05T 遥控台</title>
<style>
  :root{
    --bg:#090d14;
    --bg-grad:radial-gradient(circle at 50% 0%,#162033 0%,#090d14 68%);
    --card:rgba(19,26,39,.86);
    --card-border:rgba(148,163,184,.14);
    --text:#eef4fb;
    --muted:#8fa1b8;
    --cyan:#38bdf8;
    --amber:#f59e0b;
    --btn:#1e293b;
    --btn-hi:#273549;
  }
  *{box-sizing:border-box;user-select:none;-webkit-user-select:none;-webkit-touch-callout:none}
  html,body{margin:0;min-height:100%;background:var(--bg);background-image:var(--bg-grad);color:var(--text);font-family:-apple-system,BlinkMacSystemFont,"Segoe UI","PingFang SC","Microsoft YaHei",system-ui,sans-serif;touch-action:auto;overflow-y:auto;-webkit-overflow-scrolling:touch}
  #joyWrap,#stick,.pad button,#quackBtn{touch-action:none}
  body{display:flex;justify-content:center;padding:12px 12px 24px}
  .app{width:100%;max-width:460px;display:flex;flex-direction:column;gap:12px}

  .topbar{display:flex;align-items:center;justify-content:space-between;padding:10px 14px;background:var(--card);border:1px solid var(--card-border);border-radius:16px;backdrop-filter:blur(10px)}
  .brand{display:flex;align-items:center;gap:10px}
  .logo{width:34px;height:34px;border-radius:10px;background:linear-gradient(135deg,#f59e0b,#ea580c);display:grid;place-items:center;box-shadow:0 4px 14px rgba(245,158,11,.32);font-size:18px}
  .brand-title{font-size:16px;font-weight:700;letter-spacing:.3px;line-height:1.15}
  .brand-sub{font-size:11px;color:var(--muted)}
  .pill{display:flex;align-items:center;gap:6px;padding:5px 10px;border-radius:999px;background:rgba(56,189,248,.12);border:1px solid rgba(56,189,248,.28);font-size:11px;color:#7dd3fc;font-weight:600}
  .dot{width:7px;height:7px;border-radius:50%;background:#22c55e;box-shadow:0 0 8px #22c55e}

  .card{background:var(--card);border:1px solid var(--card-border);border-radius:16px;padding:12px;backdrop-filter:blur(10px)}
  .sec-head{display:flex;align-items:center;justify-content:space-between;margin-bottom:10px}
  .sec-title{font-size:12px;font-weight:700;color:var(--muted);letter-spacing:.6px;text-transform:uppercase}
  .mono{font-family:ui-monospace,SFMono-Regular,Menlo,Consolas,monospace}

  .power-grid{display:grid;grid-template-columns:repeat(4,1fr);gap:8px}
  button{border:0;border-radius:12px;color:#fff;font-weight:600;cursor:pointer;transition:transform .08s ease,filter .12s ease,background .12s ease;display:flex;flex-direction:column;align-items:center;justify-content:center;gap:3px}
  button:active{transform:scale(.95);filter:brightness(1.12)}
  .pbtn{padding:11px 6px;font-size:13px;box-shadow:0 4px 12px rgba(0,0,0,.22)}
  .pbtn .sub{font-size:10px;opacity:.78;font-weight:500}
  .btn-init{background:linear-gradient(180deg,#3b82f6,#1d4ed8)}
  .btn-en{background:linear-gradient(180deg,#22c55e,#15803d)}
  .btn-stop{background:linear-gradient(180deg,#ef4444,#b91c1c);box-shadow:0 4px 16px rgba(220,38,38,.35)}
  .btn-relax{background:linear-gradient(180deg,#64748b,#475569)}

  .status-bar{margin-top:10px;padding:8px 10px;border-radius:10px;background:rgba(15,23,42,.75);border:1px solid rgba(148,163,184,.12);display:flex;align-items:center;justify-content:space-between;gap:8px;font-size:12px}
  #status{color:#bae6fd;overflow:hidden;text-overflow:ellipsis;white-space:nowrap}
  #velTag{color:#fbbf24;font-size:11px;white-space:nowrap;flex-shrink:0}

  .drive-wrap{display:flex;flex-direction:column;align-items:center;gap:14px}
  #joyWrap{
    position:relative;width:216px;height:216px;border-radius:50%;
    background:
      radial-gradient(circle at center,rgba(56,189,248,.12) 0%,rgba(56,189,248,.03) 34%,transparent 35%),
      radial-gradient(circle at center,transparent 65%,rgba(148,163,184,.16) 66%,transparent 67%),
      radial-gradient(circle,#1b2638 0%,#0f1623 72%,#0b101a 100%);
    border:2px solid rgba(56,189,248,.32);
    box-shadow:inset 0 0 28px rgba(0,0,0,.6),0 8px 24px rgba(0,0,0,.35);
  }
  #joyWrap::before,#joyWrap::after{content:"";position:absolute;background:rgba(148,163,184,.14);pointer-events:none}
  #joyWrap::before{left:50%;top:14px;bottom:14px;width:1px}
  #joyWrap::after{top:50%;left:14px;right:14px;height:1px}
  .joy-lbl{position:absolute;font-size:10px;color:rgba(148,163,184,.65);pointer-events:none;font-weight:700}
  .jl-n{top:7px;left:50%;transform:translateX(-50%)}
  .jl-s{bottom:7px;left:50%;transform:translateX(-50%)}
  .jl-w{left:9px;top:50%;transform:translateY(-50%)}
  .jl-e{right:9px;top:50%;transform:translateY(-50%)}
  #stick{
    position:absolute;left:50%;top:50%;width:68px;height:68px;margin:-34px 0 0 -34px;border-radius:50%;
    background:radial-gradient(circle at 32% 30%,#7dd3fc,#0284c7 68%,#0369a1 100%);
    border:2px solid rgba(255,255,255,.35);
    box-shadow:0 0 22px rgba(56,189,248,.55),0 6px 14px rgba(0,0,0,.45);
    transition:box-shadow .12s ease;
  }
  #stick.active{box-shadow:0 0 28px rgba(245,158,11,.75),0 4px 12px rgba(0,0,0,.5);background:radial-gradient(circle at 32% 30%,#fde68a,#f59e0b 68%,#d97706 100%)}

  .pad{display:grid;grid-template-columns:repeat(3,1fr);gap:8px;width:100%;max-width:320px}
  .pad button{padding:12px 6px;font-size:13px;background:var(--btn);border:1px solid rgba(148,163,184,.16)}
  .pad button:active,.pad button.pressed{background:#0284c7;border-color:#7dd3fc}

  .skill-grid{display:grid;grid-template-columns:repeat(3,1fr);gap:8px}
  .sbtn{padding:11px 6px;font-size:13px;background:var(--btn);border:1px solid rgba(148,163,184,.14)}
  .sbtn:hover{background:var(--btn-hi)}
  .sbtn .ic{font-size:16px;line-height:1}
  .sbtn .sub{font-size:10px;color:var(--muted);font-weight:500}
  .sbtn-amber{background:rgba(245,158,11,.14);border-color:rgba(245,158,11,.35);color:#fde68a}
  .sbtn-amber.singing{background:rgba(245,158,11,.35);border-color:#fbbf24;box-shadow:0 0 16px rgba(245,158,11,.4)}
  .sbtn-auto{grid-column:span 3;flex-direction:row;gap:8px;padding:10px;background:rgba(34,197,94,.14);border:1px solid rgba(34,197,94,.35);color:#86efac;font-size:12px}
  .sbtn-auto.off{background:rgba(100,116,139,.14);border-color:rgba(148,163,184,.25);color:#cbd5e1}
  .sys-row{display:grid;grid-template-columns:1fr 1fr;gap:8px;margin-top:8px}
  .sbtn-warn{flex-direction:row;gap:6px;padding:10px;background:rgba(239,68,68,.1);border:1px solid rgba(239,68,68,.28);color:#fca5a5;font-size:12px}
  .sbtn-pwr{flex-direction:row;gap:6px;padding:10px;background:rgba(220,38,38,.22);border:1px solid rgba(239,68,68,.5);color:#fecaca;font-size:12px}

  .ctrl-row{display:flex;flex-direction:column;gap:8px}
  .ctrl-row + .ctrl-row{margin-top:14px;padding-top:12px;border-top:1px solid rgba(148,163,184,.12)}
  .ctrl-head{display:flex;align-items:center;justify-content:space-between;font-size:13px}
  .val-badge{padding:2px 8px;border-radius:999px;background:rgba(56,189,248,.14);color:#7dd3fc;font-weight:700;font-size:12px}
  .val-badge.amber{background:rgba(245,158,11,.16);color:#fcd34d}
  input[type=range]{
    -webkit-appearance:none;appearance:none;width:100%;height:8px;border-radius:999px;
    background:#1e293b;outline:none;touch-action:pan-x;
  }
  input[type=range]::-webkit-slider-thumb{
    -webkit-appearance:none;appearance:none;width:22px;height:22px;border-radius:50%;
    background:var(--cyan);border:2px solid #e0f2fe;box-shadow:0 0 10px rgba(56,189,248,.5);cursor:pointer;
  }
  #vol::-webkit-slider-thumb{background:var(--amber);border-color:#fef3c7;box-shadow:0 0 10px rgba(245,158,11,.5)}
  .vol-actions{display:grid;grid-template-columns:repeat(3,1fr);gap:8px;margin-top:2px}
  .vbtn{padding:8px 6px;font-size:12px;background:#1e293b;border:1px solid rgba(148,163,184,.16);flex-direction:row;gap:4px}
  .vbtn.muted{background:rgba(239,68,68,.2);border-color:rgba(239,68,68,.45);color:#fca5a5}
  .hint{font-size:11px;color:var(--muted);text-align:center}

  @media (min-width:700px){
    .app{max-width:780px}
    .drive-wrap{flex-direction:row;justify-content:space-around;padding:6px 0}
  }
</style>
</head>
<body oncontextmenu="return false">
<div class="app">
  <div class="topbar">
    <div class="brand">
      <div class="logo">🦆</div>
      <div>
        <div class="brand-title">MicroDuck RD05T</div>
        <div class="brand-sub">无线遥控与音效台 v2</div>
      </div>
    </div>
    <div class="pill"><span class="dot"></span><span>在线 :8090</span></div>
  </div>

  <div class="card">
    <div class="power-grid">
      <button class="pbtn btn-init" onclick="act('init')">起立<span class="sub">Init</span></button>
      <button class="pbtn btn-en" onclick="act('enable')">开平衡<span class="sub">Enable</span></button>
      <button class="pbtn btn-stop" onclick="stopNow()">急停<span class="sub">Stop</span></button>
      <button class="pbtn btn-relax" onclick="act('relax')">卸力<span class="sub">Relax</span></button>
    </div>
    <div class="status-bar">
      <div id="status">就绪：扶稳后先点「起立」→「开平衡」</div>
      <div id="velTag" class="mono">0.00 / 0.00</div>
    </div>
  </div>

  <div class="card">
    <div class="sec-head">
      <span class="sec-title">运动控制</span>
      <span class="hint">摇杆 / 按键 / 键盘 WASD</span>
    </div>
    <div class="drive-wrap">
      <div id="joyWrap">
        <span class="joy-lbl jl-n">前</span>
        <span class="joy-lbl jl-s">后</span>
        <span class="joy-lbl jl-w">左转</span>
        <span class="joy-lbl jl-e">右转</span>
        <div id="stick"></div>
      </div>
      <div class="pad">
        <button data-k="q" onpointerdown="hold(0,0,0.8)" onpointerup="rel()" onpointercancel="rel()" onpointerleave="rel()">↺ 左转</button>
        <button data-k="w" onpointerdown="hold(1,0,0)" onpointerup="rel()" onpointercancel="rel()" onpointerleave="rel()">▲ 前进</button>
        <button data-k="e" onpointerdown="hold(0,0,-0.8)" onpointerup="rel()" onpointercancel="rel()" onpointerleave="rel()">↻ 右转</button>
        <button data-k="a" onpointerdown="hold(0,0.25,0)" onpointerup="rel()" onpointercancel="rel()" onpointerleave="rel()">◀ 左移</button>
        <button data-k="s" onpointerdown="hold(-0.7,0,0)" onpointerup="rel()" onpointercancel="rel()" onpointerleave="rel()">▼ 后退</button>
        <button data-k="d" onpointerdown="hold(0,-0.25,0)" onpointerup="rel()" onpointercancel="rel()" onpointerleave="rel()">▶ 右移</button>
      </div>
    </div>
  </div>

  <div class="card">
    <div class="sec-head">
      <span class="sec-title">动作与叫声</span>
      <span class="hint">叫声支持短按 / 长按持续叫</span>
    </div>
    <div class="skill-grid">
      <button class="sbtn" onclick="act('do_sit_toggle')"><span class="ic">🪑</span>坐 / 站<span class="sub">Sit</span></button>
      <button class="sbtn" onclick="act('do_ground_pick')"><span class="ic">🤏</span>拾取<span class="sub">Pick</span></button>
      <button class="sbtn" onclick="act('do_roulade')"><span class="ic">🌀</span>翻滚<span class="sub">Roulade</span></button>
      <button class="sbtn" onclick="act('do_kick_left')"><span class="ic">🦵</span>左踢<span class="sub">Kick L</span></button>
      <button class="sbtn" onclick="act('do_kick_right')"><span class="ic">🦶</span>右踢<span class="sub">Kick R</span></button>
      <button id="quackBtn" class="sbtn sbtn-amber" onpointerdown="quackDown(event)" onpointerup="quackUp()" onpointercancel="quackUp()" onpointerleave="quackUp()"><span class="ic">🔊</span>叫声<span class="sub">短按/长按Wheee</span></button>
      <button id="autoVoiceBtn" class="sbtn sbtn-auto" onclick="toggleRandomVoice()">🎲 站立随机叫声 (3~15s)：加载中</button>
    </div>
    <div class="sys-row">
      <button class="sbtn sbtn-warn" onclick="confirmReboot()">🔄 重启舵机</button>
      <button class="sbtn sbtn-pwr" onclick="confirmPoweroff()">⏻ 安全关机</button>
    </div>
  </div>

  <div class="card">
    <div class="ctrl-row">
      <div class="ctrl-head">
        <span>最大前进速度</span>
        <span class="val-badge mono"><span id="spdVal">0.26</span> m/s</span>
      </div>
      <input id="spd" type="range" min="0.18" max="0.40" step="0.01" value="0.26" oninput="spdVal.textContent=Number(this.value).toFixed(2)">
    </div>

    <div class="ctrl-row">
      <div class="ctrl-head">
        <span>🔊 喇叭音量（aic3104）</span>
        <span class="val-badge amber mono" id="volVal">--%</span>
      </div>
      <input id="vol" type="range" min="0" max="100" step="1" value="93" oninput="onVolInput(this.value)" onchange="setVolume(this.value,false)">
      <div class="vol-actions">
        <button id="muteBtn" class="vbtn" onclick="toggleMute()">🔇 静音</button>
        <button class="vbtn" onclick="act('quack')">🦆 试音</button>
        <button class="vbtn" onclick="setVolume(vol.value,true)">💾 保存开机</button>
      </div>
    </div>
  </div>
</div>

<script>
const _rcTok = new URLSearchParams(location.search).get("token") || "";
if (_rcTok) { const _f = window.fetch; window.fetch = (u, o={}) => _f(u, {...o, headers: {...(o.headers||{}), "X-RC-Token": _rcTok}}); }
let target = {vx:0, vy:0, vyaw:0}, dragging = false, lastVol = 93, volTimer = null;
let wheeeTimer = null, wheeeHeartbeat = null, wheeeActive = false, quackPressed = false;
let autoVoiceEnabled = true;

const wrap = document.getElementById('joyWrap'), stick = document.getElementById('stick');
const st = document.getElementById('status'), velTag = document.getElementById('velTag');
const vol = document.getElementById('vol'), volVal = document.getElementById('volVal'), muteBtn = document.getElementById('muteBtn');
const quackBtn = document.getElementById('quackBtn'), autoVoiceBtn = document.getElementById('autoVoiceBtn');

function maxSpd(){ return parseFloat(document.getElementById('spd').value); }
function updateVelTag(){ velTag.textContent = `${target.vx.toFixed(2)} / ${target.vyaw.toFixed(2)}`; }
function pushMove(obj){
  updateVelTag();
  fetch('/api/move', {method:'POST', headers:{'Content-Type':'application/json'}, body:JSON.stringify(obj)}).catch(()=>{});
}
function setJoy(dx, dy){
  const R = 74, dist = Math.hypot(dx, dy);
  if (dist > R) { dx = dx * R / dist; dy = dy * R / dist; }
  stick.style.transform = `translate(${dx}px, ${dy}px)`;
  const nx = dx / R, ny = -dy / R, spd = maxSpd();
  target.vx = Math.abs(ny) < 0.12 ? 0 : +(ny * spd).toFixed(3);
  target.vy = 0;
  target.vyaw = Math.abs(nx) < 0.12 ? 0 : +(-nx * 1.0).toFixed(3);
  pushMove(target);
}
wrap.addEventListener('pointerdown', e => {
  dragging = true; stick.classList.add('active'); wrap.setPointerCapture(e.pointerId);
  const r = wrap.getBoundingClientRect();
  setJoy(e.clientX - (r.left + r.width/2), e.clientY - (r.top + r.height/2));
});
wrap.addEventListener('pointermove', e => {
  if (!dragging) return;
  const r = wrap.getBoundingClientRect();
  setJoy(e.clientX - (r.left + r.width/2), e.clientY - (r.top + r.height/2));
});
function rel(){
  dragging = false; stick.classList.remove('active'); stick.style.transform = '';
  target = {vx:0, vy:0, vyaw:0}; pushMove(target);
}
wrap.addEventListener('pointerup', rel);
wrap.addEventListener('pointercancel', rel);
function hold(sx, vy, vyaw){ target = {vx: +(sx * maxSpd()).toFixed(3), vy, vyaw}; pushMove(target); }

async function act(cmd){
  st.textContent = '执行 ' + cmd + ' ...';
  try {
    const r = await fetch('/api/act?cmd=' + encodeURIComponent(cmd), {method:'POST'});
    const j = await r.json();
    st.textContent = j.msg || (j.ok ? '成功' : '失败');
  } catch(e){ st.textContent = '请求失败: ' + e; }
}
function confirmReboot(){ if (confirm('确认重启全部舵机吗？')) act('reboot'); }
function confirmPoweroff(){ if (confirm('确认先卸力并安全关机吗？（等板子指示灯熄灭后再拔电池）')) act('poweroff'); }
async function stopNow(){ rel(); quackUp(); await fetch('/api/stop', {method:'POST'}).catch(()=>{}); st.textContent = '已急停归零'; }

// 短按 quack，长按 (>=220ms) 持续 wheee
function sendWheee(holdOn){
  return fetch('/api/wheee', {
    method:'POST', headers:{'Content-Type':'application/json'},
    body:JSON.stringify({hold: !!holdOn})
  }).catch(()=>{});
}
function quackDown(e){
  if (quackPressed) return;
  quackPressed = true;
  wheeeActive = false;
  try { quackBtn.setPointerCapture(e.pointerId); } catch(_){}
  clearTimeout(wheeeTimer);
  wheeeTimer = setTimeout(() => {
    if (!quackPressed) return;
    wheeeActive = true;
    quackBtn.classList.add('singing');
    st.textContent = '长叫 Wheee 中（松手停止）...';
    sendWheee(true);
    clearInterval(wheeeHeartbeat);
    wheeeHeartbeat = setInterval(() => { if (wheeeActive) sendWheee(true); }, 220);
  }, 220);
}
function quackUp(){
  if (!quackPressed) return;
  quackPressed = false;
  clearTimeout(wheeeTimer);
  clearInterval(wheeeHeartbeat);
  quackBtn.classList.remove('singing');
  if (wheeeActive) {
    wheeeActive = false;
    sendWheee(false);
    st.textContent = '长叫已停止';
  } else {
    act('quack');
  }
}

function renderAutoVoice(enabled){
  autoVoiceEnabled = !!enabled;
  autoVoiceBtn.classList.toggle('off', !autoVoiceEnabled);
  autoVoiceBtn.textContent = autoVoiceEnabled
    ? '🎲 站立随机叫声 (3~15s)：开启'
    : '🎲 站立随机叫声 (3~15s)：关闭';
}
async function toggleRandomVoice(){
  try {
    const r = await fetch('/api/random_voice', {
      method:'POST', headers:{'Content-Type':'application/json'},
      body:JSON.stringify({enabled: !autoVoiceEnabled})
    });
    const j = await r.json();
    if (j.ok) {
      renderAutoVoice(j.enabled);
      st.textContent = j.msg;
    }
  } catch(e){ st.textContent = '切换失败: ' + e; }
}
async function loadRandomVoice(){
  try {
    const r = await fetch('/api/random_voice');
    const j = await r.json();
    if (j.ok) renderAutoVoice(j.enabled);
  } catch(_){}
}

function renderVol(v){
  const n = Math.max(0, Math.min(100, Math.round(Number(v))));
  vol.value = n;
  volVal.textContent = n + '%';
  muteBtn.classList.toggle('muted', n === 0);
  muteBtn.textContent = n === 0 ? '🔊 取消静音' : '🔇 静音';
}
function onVolInput(v){
  renderVol(v);
  clearTimeout(volTimer);
  volTimer = setTimeout(() => setVolume(v, false), 120);
}
async function setVolume(v, save){
  const n = Math.max(0, Math.min(100, Math.round(Number(v))));
  if (n > 0) lastVol = n;
  renderVol(n);
  try {
    const r = await fetch('/api/volume', {
      method:'POST', headers:{'Content-Type':'application/json'},
      body:JSON.stringify({vol: n, save: !!save})
    });
    const j = await r.json();
    st.textContent = j.msg || `音量已设 ${n}%`;
  } catch(e){ st.textContent = '音量设置失败: ' + e; }
}
function toggleMute(){
  if (Number(vol.value) > 0) { lastVol = Number(vol.value); setVolume(0, false); }
  else { setVolume(lastVol || 85, false); }
}
async function loadVolume(){
  try {
    const r = await fetch('/api/volume');
    const j = await r.json();
    if (j.ok && typeof j.vol === 'number') {
      if (j.vol > 0) lastVol = j.vol;
      renderVol(j.vol);
    }
  } catch(_){}
}

const keyMap = {
  w:[1,0,0], arrowup:[1,0,0],
  s:[-0.7,0,0], arrowdown:[-0.7,0,0],
  a:[0,0.25,0], arrowleft:[0,0,0.8],
  d:[0,-0.25,0], arrowright:[0,0,-0.8],
  q:[0,0,0.8], e:[0,0,-0.8]
};
let activeKey = null;
window.addEventListener('keydown', e => {
  const k = e.key.toLowerCase();
  if (k === ' ') { e.preventDefault(); stopNow(); return; }
  if (keyMap[k] && activeKey !== k) {
    activeKey = k;
    const [sx, vy, vyaw] = keyMap[k];
    hold(sx, vy, vyaw);
    const btn = document.querySelector(`.pad button[data-k="${k}"]`);
    if (btn) btn.classList.add('pressed');
  }
});
window.addEventListener('keyup', e => {
  const k = e.key.toLowerCase();
  if (activeKey === k) {
    activeKey = null; rel();
    document.querySelectorAll('.pad button.pressed').forEach(b => b.classList.remove('pressed'));
  }
});

setInterval(() => { if (target.vx || target.vy || target.vyaw) pushMove(target); }, 60);
loadVolume();
loadRandomVoice();
</script>
</body>
</html>"""

state_lock = threading.Lock()
tgt, cur, last_hb, sock = [0.0, 0.0, 0.0], [0.0, 0.0, 0.0], 0.0, None

voice_lock = threading.Lock()
wheee_holding = False
wheee_last_beat = 0.0
random_voice_enabled = True
robot_standing = False
robot_state_ts = 0.0

def get_alsa_volume():
    for ctrl in ALSA_CONTROLS:
        r = subprocess.run(["amixer", "-c", ALSA_CARD, "sget", ctrl], capture_output=True, text=True)
        if r.returncode == 0:
            m = re.search(r"Playback\s+(\d+)\s+\[(\d+)%\]", r.stdout)
            if m:
                raw = int(m.group(1))
                return max(0, min(100, round(raw * 100 / ALSA_MAX))), raw
    return None, None

def set_alsa_volume(pct, save=False):
    pct = max(0, min(100, int(round(pct))))
    raw = max(0, min(ALSA_MAX, round(pct * ALSA_MAX / 100)))
    applied = []
    for ctrl in ALSA_CONTROLS:
        r = subprocess.run(["amixer", "-c", ALSA_CARD, "sset", ctrl, str(raw)], capture_output=True, text=True)
        if r.returncode == 0:
            applied.append(ctrl)
    if not applied:
        return False, "未找到 card 1 (aic3104) 音量通道"
    saved_msg = ""
    if save:
        sr = subprocess.run(["alsactl", "store"], capture_output=True, text=True)
        saved_msg = "（已保存开机默认）" if sr.returncode == 0 else f"（保存失败: {sr.stderr.strip()}）"
    return True, f"喇叭音量: {pct}%（DAC {raw}/{ALSA_MAX}）{saved_msg}"

def send_notify(method, params=None):
    global sock
    msg = {"jsonrpc": "2.0", "method": method}
    if params is not None:
        msg["params"] = params
    line = (json.dumps(msg) + "\n").encode()
    for _ in range(2):
        try:
            if sock is None:
                sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
                sock.settimeout(1.0)
                sock.connect(SOCK_PATH)
            sock.sendall(line)
            return True
        except Exception:
            try:
                if sock:
                    sock.close()
            except Exception:
                pass
            sock = None
    return False

def call_rpc(method, params=None):
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.settimeout(3.0)
    s.connect(SOCK_PATH)
    s.sendall((json.dumps({"jsonrpc": "2.0", "id": 1, "method": method, "params": params or {}}) + "\n").encode())
    rep = s.recv(1024).decode(errors="ignore")
    s.close()
    return rep

def pulse_mouth(duration_s=0.35, open_val=1.0):
    def _run():
        t1 = time.time() + duration_s
        while time.time() < t1:
            send_notify("robot.mouth", {"open": open_val})
            time.sleep(0.08)
        send_notify("robot.mouth", {"open": 0.0})
    threading.Thread(target=_run, daemon=True).start()

def play_sound_tag(tag):
    try:
        call_rpc("robot.sound", {"tag": tag})
        pulse_mouth(0.35, 1.0)
        return True
    except Exception:
        return False

def state_watcher():
    global robot_standing, robot_state_ts
    while True:
        s = None
        try:
            s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            s.settimeout(3.0)
            s.connect(SOCK_PATH)
            s.sendall((json.dumps({"jsonrpc": "2.0", "id": 1, "method": "robot.subscribe", "params": {"hz": 2}}) + "\n").encode())
            f = s.makefile("r", encoding="utf-8", errors="ignore")
            for line in f:
                line = line.strip()
                if not line:
                    continue
                msg = json.loads(line)
                if msg.get("method") != "robot.state":
                    continue
                p = msg.get("params") or {}
                pol = p.get("policy", "")
                fallen = bool((p.get("safety") or {}).get("fallen", False))
                with state_lock:
                    moving = abs(cur[0]) > 0.02 or abs(cur[1]) > 0.02 or abs(cur[2]) > 0.05
                standing_now = (pol in ("stand", "walk")) and (not fallen) and (not moving)
                with voice_lock:
                    robot_standing = standing_now
                    robot_state_ts = time.monotonic()
        except Exception:
            with voice_lock:
                robot_standing = False
        finally:
            try:
                if s:
                    s.close()
            except Exception:
                pass
        time.sleep(1.5)

def random_voice_loop():
    global wheee_holding
    was_ready = False
    next_fire = 0.0
    while True:
        time.sleep(0.25)
        now = time.monotonic()
        with voice_lock:
            if wheee_holding and (now - wheee_last_beat > 0.8):
                wheee_holding = False
                try:
                    call_rpc("robot.sound", {"tag": "wheee", "hold": False})
                except Exception:
                    pass
                send_notify("robot.mouth", {"open": 0.0})
            enabled = random_voice_enabled
            standing = robot_standing and (now - robot_state_ts < 3.0)
            busy_wheee = wheee_holding
        ready = enabled and standing and (not busy_wheee)
        if not ready:
            was_ready = False
            continue
        if not was_ready:
            was_ready = True
            next_fire = now + random.uniform(1.5, 6.0)
            continue
        if now >= next_fire:
            tag = random.choice(RANDOM_TAGS)
            play_sound_tag(tag)
            next_fire = now + random.uniform(3.0, 15.0)

def slew(c, t, step):
    if abs(t - c) <= step:
        return t
    return c + step if t > c else c - step

def loop():
    zero_tail = 0
    while True:
        time.sleep(0.04)
        with state_lock:
            if time.monotonic() - last_hb > 0.35:
                tgt[0], tgt[1], tgt[2] = 0.0, 0.0, 0.0
            cur[0] = slew(cur[0], tgt[0], 0.025)
            cur[1] = slew(cur[1], tgt[1], 0.025)
            cur[2] = slew(cur[2], tgt[2], 0.12)
            vx, vy, vyaw = cur
        if vx != 0.0 or vy != 0.0 or vyaw != 0.0:
            send_notify("robot.move", {"vx": round(vx, 3), "vy": round(vy, 3), "vyaw": round(vyaw, 3)})
            zero_tail = 5
        elif zero_tail > 0:
            send_notify("robot.move", {"vx": 0.0, "vy": 0.0, "vyaw": 0.0})
            zero_tail -= 1

class Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass
    def _json(self, code, obj):
        b = json.dumps(obj, ensure_ascii=False).encode()
        self.send_response(code)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(b)))
        self.end_headers()
        self.wfile.write(b)
    def do_GET(self):
        if self.path == "/api/volume":
            pct, raw = get_alsa_volume()
            if pct is None:
                return self._json(200, {"ok": False, "msg": "读取音量失败"})
            return self._json(200, {"ok": True, "vol": pct, "raw": raw})
        if self.path == "/api/random_voice":
            with voice_lock:
                en = random_voice_enabled
            return self._json(200, {"ok": True, "enabled": en})
        b = HTML.encode()
        self.send_response(200)
        self.send_header("Content-Type", "text/html; charset=utf-8")
        self.send_header("Cache-Control", "no-store, no-cache, must-revalidate")
        self.send_header("Content-Length", str(len(b)))
        self.end_headers()
        self.wfile.write(b)
    def do_POST(self):
        global last_hb, wheee_holding, wheee_last_beat, random_voice_enabled
        if RC_TOKEN and self.headers.get("X-RC-Token", "") != RC_TOKEN and f"token={RC_TOKEN}" not in self.path:
            return self._json(401, {"ok": False, "msg": "未授权：请在网址末尾附带 ?token=口令"})
        n = int(self.headers.get("Content-Length", "0"))
        body = self.rfile.read(n) if n > 0 else b"{}"
        if self.path == "/api/move":
            d = json.loads(body)
            with state_lock:
                tgt[0], tgt[1], tgt[2] = float(d.get("vx", 0.0)), float(d.get("vy", 0.0)), float(d.get("vyaw", 0.0))
                last_hb = time.monotonic()
            return self._json(200, {"ok": True})
        if self.path == "/api/stop":
            with state_lock:
                tgt[:] = [0.0, 0.0, 0.0]
                cur[:] = [0.0, 0.0, 0.0]
            send_notify("robot.move", {"vx": 0.0, "vy": 0.0, "vyaw": 0.0})
            return self._json(200, {"ok": True})
        if self.path == "/api/volume":
            d = json.loads(body)
            ok, msg = set_alsa_volume(d.get("vol", 90), save=bool(d.get("save", False)))
            return self._json(200, {"ok": ok, "msg": msg})
        if self.path == "/api/wheee":
            d = json.loads(body)
            hold_on = bool(d.get("hold", False))
            with voice_lock:
                wheee_holding = hold_on
                wheee_last_beat = time.monotonic()
            try:
                call_rpc("robot.sound", {"tag": "wheee", "hold": hold_on})
                send_notify("robot.mouth", {"open": 1.0 if hold_on else 0.0})
                return self._json(200, {"ok": True})
            except Exception as e:
                return self._json(200, {"ok": False, "msg": str(e)})
        if self.path == "/api/random_voice":
            d = json.loads(body)
            with voice_lock:
                random_voice_enabled = bool(d.get("enabled", True))
                en = random_voice_enabled
            return self._json(200, {"ok": True, "enabled": en, "msg": f"站立随机叫声已{'开启' if en else '关闭'}（3~15s 随机触发）"})
        if self.path.startswith("/api/act?cmd="):
            cmd = self.path.split("cmd=")[-1]
            if cmd in ("init", "enable"):
                r = subprocess.run([ROBOTCTL, "robot", cmd], capture_output=True, text=True)
                ok = r.returncode == 0
                return self._json(200, {"ok": ok, "msg": f"{cmd}: {'成功' if ok else r.stderr.strip()}"})
            if cmd.startswith("do_"):
                sk = cmd[3:]
                r = subprocess.run([ROBOTCTL, "robot", "do", sk], capture_output=True, text=True)
                if r.returncode == 0 and sk == "ground_pick":
                    def _gp():
                        for v, dur in ((0.0, 0.30), (1.0, 0.80)):
                            t1 = time.time() + dur
                            while time.time() < t1:
                                send_notify("robot.mouth", {"open": v})
                                time.sleep(0.08)
                        send_notify("robot.mouth", {"open": 0.0})
                    threading.Thread(target=_gp, daemon=True).start()
                ok = r.returncode == 0
                return self._json(200, {"ok": ok, "msg": f"{sk}: {'成功' if ok else r.stderr.strip()}"})
            if cmd in ("quack", "reboot"):
                args = [ROBOTCTL, "quack"] if cmd == "quack" else [ROBOTCTL, "robot", "reboot-motors"]
                r = subprocess.run(args, capture_output=True, text=True)
                if r.returncode == 0 and cmd == "quack":
                    pulse_mouth(0.35, 1.0)
                ok = r.returncode == 0
                return self._json(200, {"ok": ok, "msg": f"{cmd}: {'成功' if ok else r.stderr.strip()}"})
            if cmd == "relax":
                with state_lock:
                    tgt[:] = [0.0, 0.0, 0.0]
                    cur[:] = [0.0, 0.0, 0.0]
                try:
                    rep = call_rpc("robot.relax")
                    return self._json(200, {"ok": True, "msg": "已卸力: " + rep.strip()})
                except Exception as e:
                    return self._json(200, {"ok": False, "msg": str(e)})
            if cmd == "poweroff":
                with state_lock:
                    tgt[:] = [0.0, 0.0, 0.0]
                    cur[:] = [0.0, 0.0, 0.0]
                try:
                    call_rpc("robot.relax")
                except Exception:
                    pass
                def _po():
                    time.sleep(0.5)
                    subprocess.run(["sync"])
                    subprocess.Popen(["systemctl", "poweroff"])
                threading.Thread(target=_po, daemon=True).start()
                return self._json(200, {"ok": True, "msg": "已卸力并同步磁盘，正在安全关机..."})
        self._json(404, {"ok": False})

threading.Thread(target=loop, daemon=True).start()
threading.Thread(target=state_watcher, daemon=True).start()
threading.Thread(target=random_voice_loop, daemon=True).start()
def _get_local_ips():
    ips = []
    try:
        out = subprocess.check_output(["hostname", "-I"], text=True, timeout=2).strip()
        for ip in out.split():
            if ":" not in ip and not ip.startswith("127.") and ip not in ips:
                ips.append(ip)
    except Exception:
        pass
    if not ips:
        try:
            s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            s.connect(("8.8.8.8", 80))
            ip = s.getsockname()[0]
            s.close()
            if ip and not ip.startswith("127."):
                ips.append(ip)
        except Exception:
            pass
    return ips

_ips = _get_local_ips()
_host = socket.gethostname()
_urls = [f"http://{ip}:8090" for ip in _ips] + [f"http://{_host}.local:8090"]
print("MicroDuck 手机遥控已启动 -> 请用手机/电脑浏览器打开: " + " 或 ".join(_urls), flush=True)
http.server.ThreadingHTTPServer(("0.0.0.0", 8090), Handler).serve_forever()
