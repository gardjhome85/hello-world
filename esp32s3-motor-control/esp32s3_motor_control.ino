/*
 * ESP32-S3 Wireless 12V DC Motor Control
 * ---------------------------------------
 * ESP32-S3 version of ../esp32-motor-control/esp32_motor_control.ino.
 * Only the motor pins differ: the S3 has no GPIO 25-27.
 *
 * Drives a 12V DC motor through an IBT-2 (BTS7960) H-bridge module.
 * The ESP32 creates its own WiFi hotspot and serves a mobile-friendly
 * web page with Forward / Reverse / Stop controls and a speed slider.
 * No app install is required -- just connect a phone or laptop to the
 * ESP32's WiFi network and open the page in a browser.
 *
 * Hardware: an ESP32-S3 dev board (e.g. ESP32-S3-DevKitC-1) + IBT-2 /
 * BTS7960 motor driver module.
 *
 * Wiring (see README.md):
 *   ESP32-S3 GPIO4 -> IBT-2 RPWM
 *   ESP32-S3 GPIO5 -> IBT-2 LPWM
 *   ESP32-S3 GPIO6 -> IBT-2 R_EN + L_EN (tied together)
 *   ESP32 3V3     -> IBT-2 VCC
 *   ESP32 GND     -> IBT-2 GND  -> 12V supply GND (common ground!)
 *   12V supply +  -> IBT-2 B+
 *   12V supply -  -> IBT-2 B-
 *   Motor         -> IBT-2 M+ / M-
 *
 * Note: there is no automatic stop. Once started, the motor keeps running
 * at its last commanded speed until STOP is pressed (or power is cut),
 * even if the browser disconnects or the page is closed.
 */

#include <WiFi.h>
#include <WebServer.h>

#if !CONFIG_IDF_TARGET_ESP32S3
#error "This sketch is for the ESP32-S3. For an original ESP32, use esp32-motor-control/esp32_motor_control.ino, or pick an ESP32-S3 board under Tools > Board."
#endif

// Home WiFi credentials live in secrets.h, which is NOT committed to git
// (see .gitignore). Copy secrets.example.h to secrets.h and fill it in.
// If secrets.h is missing, the sketch just runs as a hotspot.
#if __has_include("secrets.h")
#include "secrets.h"
#endif
#ifndef STA_SSID
#define STA_SSID ""
#define STA_PASSWORD ""
#endif

// ---------------------------------------------------------------------
// Configuration
// ---------------------------------------------------------------------

// WiFi hotspot credentials (the ESP32 creates this network itself).
// WPA2 passwords must be at least 8 characters.
const char *AP_SSID = "ESP32-Motor";
const char *AP_PASSWORD = "motor1234";

// How long to try joining home WiFi before falling back to the hotspot.
const unsigned long STA_CONNECT_TIMEOUT_MS = 15000;

// Motor driver pins (IBT-2 / BTS7960).
// The ESP32-S3 has no GPIO 25-27, and GPIO 26-37 are wired to flash/PSRAM
// on most S3 modules. GPIO 4/5/6 are free general-purpose pins on the
// ESP32-S3-DevKitC-1 and most S3 boards (not strapping or USB pins).
const int PIN_RPWM = 4;    // forward PWM
const int PIN_LPWM = 5;    // reverse PWM
const int PIN_ENABLE = 6;  // tied to R_EN + L_EN on the IBT-2

// PWM properties
const int PWM_FREQ_HZ = 20000; // 20 kHz -- above audible range
const int PWM_RESOLUTION_BITS = 8; // duty cycle 0-255 (must stay 8: the page sends speeds 0-255)

// ---------------------------------------------------------------------

WebServer server(80);

int currentSpeed = 0;      // 0-255
int currentDirection = 0;  // -1 = reverse, 0 = stopped, 1 = forward

// ---------------------------------------------------------------------
// Vibration patterns
// ---------------------------------------------------------------------
// Each pattern is a list of steps that loops until STOP, FORWARD or
// REVERSE is pressed. Percentages mean the same as the speed slider.
//
// The steps below are written on a 30-60 scale. When a pattern plays,
// that scale is mapped onto PATTERN_MIN_PCT .. PATTERN_MAX_PCT, so the
// shape of every pattern stays the same while the range changes: with
// 30..50, a step written as 60 plays at 50% and one written as 45 plays
// at 40%. The result is also clamped to that range, so no pattern can
// go outside it even if a step is edited wrongly.
const int PATTERN_MIN_PCT = 30; // lowest level any pattern plays
const int PATTERN_MAX_PCT = 50; // highest level any pattern plays
const int PATTERN_DESIGN_MIN = 30; // scale the steps below are written in
const int PATTERN_DESIGN_MAX = 60;

struct PatternStep {
  uint8_t pct;   // target level, 30-60
  uint16_t ms;   // how long this step lasts
  bool ramp;     // true = glide smoothly to pct over ms; false = jump and hold
};

// Tip: a DC vibration motor needs ~100 ms to change speed, so steps
// shorter than that blur together.
const PatternStep PAT_PULSE[] = {
  {60, 400, false}, {30, 400, false},
};
const PatternStep PAT_WAVE[] = {
  {60, 2500, true}, {30, 2500, true},
};
const PatternStep PAT_HEARTBEAT[] = {
  {55, 120, false}, {30, 120, false}, {60, 140, false}, {30, 900, false},
};
// Slow build with a long hold near the top, then a sudden drop to low
// and a rest before it starts building again.
const PatternStep PAT_EDGE[] = {
  {45, 6000, true}, {55, 6000, true}, {60, 4000, true}, {60, 3000, false},
  {30, 4000, false},
};
// Low teasing holds broken up by short surges to the top.
const PatternStep PAT_TEASE[] = {
  {35, 3000, false}, {60, 600, true}, {35, 600, true}, {35, 2000, false},
  {60, 400, false}, {30, 3000, true},
};
// Pulses that get faster and faster, a hold at the top, then a slow
// fade back down.
const PatternStep PAT_CRESCENDO[] = {
  {50, 800, false}, {30, 800, false}, {52, 600, false}, {30, 600, false},
  {55, 400, false}, {32, 400, false}, {57, 250, false}, {35, 250, false},
  {58, 150, false}, {38, 150, false}, {60, 150, false}, {40, 150, false},
  {60, 2500, false}, {30, 4000, true},
};
// Long slow climb, a fast plunge, then two smaller hills.
const PatternStep PAT_ROLLERCOASTER[] = {
  {60, 8000, true}, {30, 900, true}, {45, 1500, true}, {32, 1000, true},
  {50, 1500, true}, {30, 1200, true},
};
// Waves that get bigger each time, then start small again.
const PatternStep PAT_TIDAL[] = {
  {45, 3000, true}, {30, 3000, true}, {52, 3500, true}, {30, 3500, true},
  {60, 4000, true}, {60, 1000, false}, {30, 4500, true},
};
// A low rumble, then three strong bursts.
const PatternStep PAT_THUNDER[] = {
  {36, 200, false}, {32, 200, false}, {36, 200, false}, {32, 200, false},
  {36, 200, false}, {32, 200, false}, {38, 200, false}, {32, 200, false},
  {60, 300, false}, {30, 200, false}, {60, 300, false}, {30, 200, false},
  {60, 700, false}, {30, 1500, true},
};
// Quick flickers: soft first, then strong.
const PatternStep PAT_FLUTTER[] = {
  {45, 110, false}, {35, 110, false}, {45, 110, false}, {35, 110, false},
  {45, 110, false}, {35, 110, false}, {45, 110, false}, {35, 110, false},
  {60, 110, false}, {42, 110, false}, {60, 110, false}, {42, 110, false},
  {60, 110, false}, {42, 110, false}, {60, 110, false}, {42, 110, false},
  {30, 1200, true},
};

struct Pattern {
  const char *name;
  const PatternStep *steps; // nullptr = "Surprise": random steps
  uint8_t count;
};

#define PATTERN(name, arr) {name, arr, sizeof(arr) / sizeof(arr[0])}
const Pattern PATTERNS[] = {
  PATTERN("Pulse", PAT_PULSE),
  PATTERN("Wave", PAT_WAVE),
  PATTERN("Heartbeat", PAT_HEARTBEAT),
  PATTERN("Tease", PAT_TEASE),
  PATTERN("Edge", PAT_EDGE),
  PATTERN("Crescendo", PAT_CRESCENDO),
  PATTERN("Rollercoaster", PAT_ROLLERCOASTER),
  PATTERN("Tidal", PAT_TIDAL),
  PATTERN("Thunder", PAT_THUNDER),
  PATTERN("Flutter", PAT_FLUTTER),
  {"Surprise", nullptr, 0},
};
const int PATTERN_COUNT = sizeof(PATTERNS) / sizeof(PATTERNS[0]);

int patternId = -1;            // -1 = no pattern running
int patternDir = 1;            // 1 = forward, -1 = reverse
int patternStepIdx = 0;
int patternFromPct = PATTERN_DESIGN_MIN; // level at the start of the current step
unsigned long patternStepStartMs = 0;
PatternStep patternRandomStep = {PATTERN_DESIGN_MIN, 500, false};

const char INDEX_HTML[] PROGMEM = R"HTML(
<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1, viewport-fit=cover">
<title>ESP32 Motor Control</title>
<style>
  :root {
    color-scheme: dark;
    --bg: #14171c;
    --bg-image: none;
    --fg: #f2f3f5;
    --muted: #9aa3af;
  }
  * { box-sizing: border-box; -webkit-tap-highlight-color: transparent; }
  body {
    margin: 0;
    min-height: 100vh;
    background-color: var(--bg);
    background-image: var(--bg-image);
    background-size: cover;
    background-position: center;
    background-repeat: no-repeat;
    font-family: -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, sans-serif;
    display: flex;
    justify-content: center;
    padding: 24px 16px calc(24px + env(safe-area-inset-bottom, 0px));
  }
  /* No card: the controls sit straight on the background so the
     background image shows through everywhere. */
  .card {
    width: 100%;
    max-width: 400px;
    display: flex;
    flex-direction: column;
    align-items: center;
    background: transparent;
    padding: 24px 20px;
    color: var(--fg);
    text-shadow: 0 1px 3px rgba(0, 0, 0, 0.85);
  }
  h1 { font-size: 1.1rem; font-weight: 600; color: var(--muted); margin: 0 0 24px; letter-spacing: .02em; }
  #status {
    font-size: .9rem;
    color: #6ee7a7;
    margin-bottom: 20px;
    min-height: 1.2em;
  }
  #status.warn { color: #f5a742; }
  .dpad {
    display: grid;
    grid-template-columns: repeat(2, minmax(120px, 1fr));
    gap: 16px;
    width: 100%;
    margin-bottom: 24px;
  }
  button {
    font-size: 1.1rem;
    font-weight: 600;
    padding: 28px 12px;
    border-radius: 16px;
    border: none;
    color: #fff;
    user-select: none;
    touch-action: manipulation;
  }
  #fwd { background: #2563eb; }
  #rev { background: #7c3aed; }
  #stop {
    grid-column: 1 / -1;
    background: #dc2626;
    padding: 20px 12px;
  }
  button:active { filter: brightness(0.85); transform: scale(0.98); }
  #fwd.active, #rev.active { box-shadow: 0 0 0 3px #ffffffaa inset; }
  .speed-wrap {
    width: 100%;
    text-align: center;
    margin-bottom: 28px;
  }
  .speed-wrap label { display: block; margin-bottom: 8px; color: var(--muted); font-size: .9rem; }
  input[type="range"] { width: 100%; }
  #speedVal { font-variant-numeric: tabular-nums; }
  .presets {
    display: grid;
    grid-template-columns: repeat(4, 1fr);
    gap: 10px;
    width: 100%;
    margin-bottom: 10px;
  }
  .preset {
    padding: 14px 6px;
    font-size: .95rem;
    border-radius: 12px;
    background: rgba(42, 46, 55, 0.45);
    border: 1px solid rgba(255, 255, 255, 0.18);
    color: var(--fg);
    text-shadow: inherit;
  }
  .patterns {
    display: grid;
    grid-template-columns: repeat(2, 1fr);
    gap: 10px;
    width: 100%;
    margin-bottom: 28px;
  }
  .pattern {
    padding: 14px 6px;
    font-size: .95rem;
    border-radius: 12px;
    background: rgba(42, 46, 55, 0.45);
    border: 1px solid rgba(255, 255, 255, 0.18);
    color: var(--fg);
    text-shadow: inherit;
  }
  .pattern.active { box-shadow: 0 0 0 3px #ffffffaa inset; background: rgba(219, 39, 119, 0.55); }
  .section-label { width: 100%; text-align: center; color: var(--muted); font-size: .9rem; margin: 0 0 10px; }
  .presets.editing .preset { outline: 2px dashed var(--muted); outline-offset: 2px; }
  .link-btn {
    background: none;
    border: none;
    padding: 6px 4px;
    font-size: .8rem;
    font-weight: 500;
    color: var(--muted);
    text-decoration: underline;
    margin-bottom: 28px;
  }
  .panel {
    width: 100%;
    text-align: center;
    padding-top: 16px;
  }
  .panel label { display: block; margin-bottom: 10px; color: var(--muted); font-size: .9rem; }
  .swatches { display: flex; justify-content: center; gap: 10px; margin-bottom: 14px; }
  .swatch {
    width: 32px;
    height: 32px;
    padding: 0;
    border-radius: 50%;
    border: 2px solid transparent;
  }
  .swatch.active { border-color: var(--fg); }
  #bgPicker {
    width: 44px;
    height: 32px;
    padding: 0;
    border: none;
    border-radius: 8px;
    background: none;
    cursor: pointer;
  }
  .bg-row {
    display: flex;
    flex-wrap: wrap;
    align-items: center;
    justify-content: center;
    gap: 10px;
  }
  .file-btn {
    display: inline-block;
    padding: 8px 14px;
    font-size: .85rem;
    font-weight: 500;
    border-radius: 10px;
    background: rgba(42, 46, 55, 0.45);
    border: 1px solid rgba(255, 255, 255, 0.18);
    color: var(--fg);
    cursor: pointer;
  }
</style>
</head>
<body>
  <div class="card">
    <h1>xxx</h1>
    <div id="status">stopped</div>

    <div class="dpad">
      <button id="fwd">&#9650; FORWARD</button>
      <button id="rev">&#9660; REVERSE</button>
      <button id="stop">&#9632; STOP</button>
    </div>

    <div class="speed-wrap">
      <label>Speed: <span id="speedVal">60</span>%</label>
      <input type="range" id="speed" min="0" max="100" value="60">
    </div>

    <div class="presets" id="presets">
      <button class="preset" data-idx="0">25%</button>
      <button class="preset" data-idx="1">50%</button>
      <button class="preset" data-idx="2">75%</button>
      <button class="preset" data-idx="3">100%</button>
    </div>
    <button class="link-btn" id="editPresetsBtn">&#9998; Edit presets</button>

    <div class="section-label">Patterns (30&ndash;50%)</div>
    <div class="patterns" id="patterns"></div>

    <div class="panel">
      <label>Background</label>
      <div class="swatches" id="swatches">
        
      <div class="bg-row">
        <input type="color" id="bgPicker" value="#14171c">
        <label class="file-btn" for="bgImageInput">Choose image&hellip;</label>
        <input type="file" id="bgImageInput" accept="image/*" hidden>
        <button class="link-btn" id="clearImageBtn" style="margin-bottom:0">Clear image</button>
      </div>
    </div>
  </div>

<script>
  const statusEl = document.getElementById('status');
  const speedInput = document.getElementById('speed');
  const speedVal = document.getElementById('speedVal');
  let heartbeat = null;
  let activeDir = null; // 'fwd' | 'rev' | null
  let activePattern = null; // { id, name } while a pattern runs, else null

  function currentStatusText() {
    if (activePattern) return 'pattern: ' + activePattern.name;
    if (activeDir) return (activeDir === 'fwd' ? 'forward' : 'reverse') + ' @ ' + speedInput.value + '%';
    return 'stopped';
  }

  speedInput.addEventListener('input', () => {
    speedVal.textContent = speedInput.value;
  });

  function pct255() {
    return Math.round(speedInput.value * 255 / 100);
  }

  async function send(path) {
    try {
      await fetch(path, { cache: 'no-store' });
      if (statusEl.classList.contains('warn')) {
        statusEl.classList.remove('warn');
        statusEl.textContent = currentStatusText();
      }
    } catch (e) {
      statusEl.textContent = 'connection lost';
      statusEl.classList.add('warn');
    }
  }

  const fwdBtn = document.getElementById('fwd');
  const revBtn = document.getElementById('rev');
  const stopBtn = document.getElementById('stop');

  function setActiveButton(btn) {
    fwdBtn.classList.remove('active');
    revBtn.classList.remove('active');
    if (btn) btn.classList.add('active');
  }

  // Click FORWARD or REVERSE to start moving in that direction -- it keeps
  // running (no need to hold the button down) until STOP is pressed or you
  // switch to the other direction.
  function startDirection(dir, btn) {
    clearActivePattern(); // the ESP32 also cancels any running pattern
    activeDir = dir;
    setActiveButton(btn);
    const path = dir === 'fwd' ? '/forward' : '/reverse';
    statusEl.textContent = (dir === 'fwd' ? 'forward' : 'reverse') + ' @ ' + speedInput.value + '%';
    send(path + '?speed=' + pct255());
    clearInterval(heartbeat);
    // Keep re-sending the command on a timer in the background so the
    // speed updates live as the slider moves.
    heartbeat = setInterval(() => {
      if (activeDir === dir) send(path + '?speed=' + pct255());
    }, 250);
  }

  function stopDirection() {
    clearActivePattern();
    setActiveButton(null);
    activeDir = null;
    clearInterval(heartbeat);
    statusEl.textContent = 'stopped';
    send('/stop');
  }

  // ---------------------------------------------------------------
  // Vibration patterns. The pattern itself runs on the ESP32 (smooth
  // timing even if WiFi lags); the page only starts it. The list of
  // patterns comes from the ESP32, which also keeps every pattern
  // between 30% and 50%.
  // ---------------------------------------------------------------
  const patternsEl = document.getElementById('patterns');
  let patternButtons = [];

  function clearActivePattern() {
    activePattern = null;
    patternButtons.forEach((b) => b.classList.remove('active'));
  }

  function startPattern(p, btn) {
    clearInterval(heartbeat); // don't let the speed slider fight the pattern
    const dir = activeDir === 'rev' ? 'rev' : 'fwd';
    clearActivePattern();
    activePattern = p;
    btn.classList.add('active');
    statusEl.textContent = currentStatusText();
    send('/pattern?id=' + p.id + '&dir=' + dir);
  }

  fetch('/patterns', { cache: 'no-store' })
    .then((r) => r.json())
    .then((list) => {
      list.forEach((p) => {
        const btn = document.createElement('button');
        btn.className = 'pattern';
        btn.textContent = p.name;
        btn.addEventListener('click', () => startPattern(p, btn));
        patternsEl.appendChild(btn);
        patternButtons.push(btn);
      });
    })
    .catch(() => { patternsEl.textContent = 'patterns unavailable'; });

  fwdBtn.addEventListener('click', () => startDirection('fwd', fwdBtn));
  revBtn.addEventListener('click', () => startDirection('rev', revBtn));
  stopBtn.addEventListener('click', stopDirection);

  // ---------------------------------------------------------------
  // Preset speed buttons (saved on this device via localStorage)
  // ---------------------------------------------------------------
  const DEFAULT_PRESETS = [40, 45, 55, 60];
  const presetButtons = Array.from(document.querySelectorAll('.preset'));
  const presetsEl = document.getElementById('presets');
  const editPresetsBtn = document.getElementById('editPresetsBtn');
  let editingPresets = false;

  function clampPct(n) {
    n = Math.round(Number(n));
    if (isNaN(n)) n = 0;
    return Math.max(0, Math.min(100, n));
  }

  function loadPresets() {
    try {
      const saved = JSON.parse(localStorage.getItem('motorPresets'));
      if (Array.isArray(saved) && saved.length === 4) return saved.map(clampPct);
    } catch (e) { /* ignore -- fall back to defaults */ }
    return DEFAULT_PRESETS.slice();
  }

  let presets = loadPresets();

  function savePresets() {
    try { localStorage.setItem('motorPresets', JSON.stringify(presets)); } catch (e) { /* storage unavailable */ }
  }

  function renderPresets() {
    presetButtons.forEach((btn, i) => { btn.textContent = presets[i] + '%'; });
  }

  function applyPreset(i) {
    speedInput.value = presets[i];
    speedVal.textContent = presets[i];
    // If the motor is already running, push the new speed immediately
    // instead of waiting for the next timer tick.
    // While a pattern runs the preset only moves the slider (it's used
    // again once you press FORWARD/REVERSE), so the pattern isn't cut off.
    if (activeDir && !activePattern) {
      const path = activeDir === 'fwd' ? '/forward' : '/reverse';
      statusEl.textContent = (activeDir === 'fwd' ? 'forward' : 'reverse') + ' @ ' + presets[i] + '%';
      send(path + '?speed=' + pct255());
    }
  }

  presetButtons.forEach((btn, i) => {
    btn.addEventListener('click', () => {
      if (editingPresets) {
        const val = prompt('Preset ' + (i + 1) + ' speed (0-100%):', presets[i]);
        if (val !== null) {
          presets[i] = clampPct(val);
          savePresets();
          renderPresets();
        }
      } else {
        applyPreset(i);
      }
    });
  });

  editPresetsBtn.addEventListener('click', () => {
    editingPresets = !editingPresets;
    editPresetsBtn.textContent = editingPresets ? 'Done' : '✎ Edit presets';
    presetsEl.classList.toggle('editing', editingPresets);
  });

  renderPresets();

  // ---------------------------------------------------------------
  // Background: solid color or a photo, saved on this device via
  // localStorage. A photo is downscaled/recompressed client-side
  // before storing so it fits comfortably in localStorage. Choosing
  // a color clears any stored photo (they're mutually exclusive --
  // the photo would otherwise just paint over the solid color).
  // ---------------------------------------------------------------
  const bgPicker = document.getElementById('bgPicker');
  const bgImageInput = document.getElementById('bgImageInput');
  const clearImageBtn = document.getElementById('clearImageBtn');
  const swatchButtons = Array.from(document.querySelectorAll('.swatch'));

  function setBgColorVar(hex) {
    document.documentElement.style.setProperty('--bg', hex);
    bgPicker.value = hex;
    swatchButtons.forEach((s) => s.classList.toggle('active', s.dataset.color.toLowerCase() === hex.toLowerCase()));
  }

  function setBgImageVar(dataUrl) {
    document.documentElement.style.setProperty('--bg-image', dataUrl ? 'url("' + dataUrl + '")' : 'none');
  }

  function chooseColor(hex) {
    setBgColorVar(hex);
    setBgImageVar(null);
    try {
      localStorage.setItem('motorBgColor', hex);
      localStorage.removeItem('motorBgImage');
    } catch (e) { /* storage unavailable */ }
  }

  function chooseImage(dataUrl) {
    setBgImageVar(dataUrl);
    try { localStorage.setItem('motorBgImage', dataUrl); } catch (e) {
      alert('Could not save that image (it may be too large for this browser). The background was applied for this session only.');
    }
  }

  function clearImage() {
    setBgImageVar(null);
    try { localStorage.removeItem('motorBgImage'); } catch (e) { /* storage unavailable */ }
  }

  // Downscale and re-compress the chosen photo so it stays well within
  // localStorage's size limits and loads quickly.
  function loadImageFile(file) {
    const MAX_DIM = 1600;
    return new Promise((resolve, reject) => {
      const img = new Image();
      const objectUrl = URL.createObjectURL(file);
      img.onload = () => {
        let { width, height } = img;
        if (width > MAX_DIM || height > MAX_DIM) {
          const scale = MAX_DIM / Math.max(width, height);
          width = Math.round(width * scale);
          height = Math.round(height * scale);
        }
        const canvas = document.createElement('canvas');
        canvas.width = width;
        canvas.height = height;
        canvas.getContext('2d').drawImage(img, 0, 0, width, height);
        URL.revokeObjectURL(objectUrl);
        resolve(canvas.toDataURL('image/jpeg', 0.82));
      };
      img.onerror = (e) => { URL.revokeObjectURL(objectUrl); reject(e); };
      img.src = objectUrl;
    });
  }

  swatchButtons.forEach((btn) => btn.addEventListener('click', () => chooseColor(btn.dataset.color)));
  bgPicker.addEventListener('input', () => chooseColor(bgPicker.value));
  clearImageBtn.addEventListener('click', clearImage);

  bgImageInput.addEventListener('change', async () => {
    const file = bgImageInput.files && bgImageInput.files[0];
    bgImageInput.value = ''; // allow re-selecting the same file later
    if (!file) return;
    try {
      chooseImage(await loadImageFile(file));
    } catch (e) {
      alert('Could not load that image.');
    }
  });

  let savedColor = '#14171c';
  try { savedColor = localStorage.getItem('motorBgColor') || savedColor; } catch (e) { /* storage unavailable */ }
  setBgColorVar(savedColor);

  try {
    const savedImage = localStorage.getItem('motorBgImage');
    if (savedImage) setBgImageVar(savedImage);
  } catch (e) { /* storage unavailable */ }
</script>
</body>
</html>
)HTML";

// ---------------------------------------------------------------------
// Motor driver helpers
// ---------------------------------------------------------------------

void driverInit() {
  pinMode(PIN_ENABLE, OUTPUT);
  digitalWrite(PIN_ENABLE, HIGH); // enable the IBT-2 bridge

  ledcAttach(PIN_RPWM, PWM_FREQ_HZ, PWM_RESOLUTION_BITS);
  ledcAttach(PIN_LPWM, PWM_FREQ_HZ, PWM_RESOLUTION_BITS);
  ledcWrite(PIN_RPWM, 0);
  ledcWrite(PIN_LPWM, 0);
}

void motorStop() {
  ledcWrite(PIN_RPWM, 0);
  ledcWrite(PIN_LPWM, 0);
  currentDirection = 0;
  currentSpeed = 0;
}

void motorForward(int speed) {
  speed = constrain(speed, 0, 255);
  ledcWrite(PIN_LPWM, 0);
  ledcWrite(PIN_RPWM, speed);
  currentDirection = 1;
  currentSpeed = speed;
}

void motorReverse(int speed) {
  speed = constrain(speed, 0, 255);
  ledcWrite(PIN_RPWM, 0);
  ledcWrite(PIN_LPWM, speed);
  currentDirection = -1;
  currentSpeed = speed;
}

int pctToDuty(int pct) {
  return (pct * 255 + 50) / 100; // same rounding as the page's slider
}

void patternWritePct(int pct) {
  // Map the 30-60 design scale onto the allowed range, then clamp.
  pct = PATTERN_MIN_PCT + ((pct - PATTERN_DESIGN_MIN) * (PATTERN_MAX_PCT - PATTERN_MIN_PCT) +
        (PATTERN_DESIGN_MAX - PATTERN_DESIGN_MIN) / 2) / (PATTERN_DESIGN_MAX - PATTERN_DESIGN_MIN);
  pct = constrain(pct, PATTERN_MIN_PCT, PATTERN_MAX_PCT);
  int duty = pctToDuty(pct);
  if (duty == currentSpeed && currentDirection == patternDir) return;
  if (patternDir < 0) motorReverse(duty);
  else motorForward(duty);
}

const PatternStep &patternCurrentStep() {
  const Pattern &p = PATTERNS[patternId];
  if (p.steps == nullptr) return patternRandomStep;
  return p.steps[patternStepIdx];
}

// "Surprise": wanders up and down unpredictably, mostly in small moves
// from wherever it is now, with the occasional burst to the top.
void patternNewRandomStep() {
  int from = patternRandomStep.pct;
  int pct;
  if (random(8) == 0) {
    pct = PATTERN_DESIGN_MAX;                       // sudden burst
    patternRandomStep.ms = random(300, 901);
    patternRandomStep.ramp = false;
  } else {
    pct = from + random(-12, 13);                   // drift from current level
    patternRandomStep.ms = random(400, 2501);
    patternRandomStep.ramp = random(3) != 0;        // mostly smooth glides
  }
  patternRandomStep.pct = constrain(pct, PATTERN_DESIGN_MIN, PATTERN_DESIGN_MAX);
}

void patternStart(int id, int dir) {
  patternId = id;
  patternDir = dir;
  patternStepIdx = 0;
  patternFromPct = PATTERN_DESIGN_MIN;
  patternStepStartMs = millis();
  if (PATTERNS[id].steps == nullptr) patternNewRandomStep();
  const PatternStep &s = patternCurrentStep();
  patternWritePct(s.ramp ? patternFromPct : s.pct);
}

void patternCancel() {
  patternId = -1;
}

void patternUpdate() {
  if (patternId < 0) return;
  unsigned long now = millis();
  const PatternStep *s = &patternCurrentStep();
  // Move on to the next step(s) once the current one has run its time.
  while (s->ms > 0 && now - patternStepStartMs >= s->ms) {
    patternStepStartMs += s->ms;
    patternFromPct = s->pct;
    const Pattern &p = PATTERNS[patternId];
    if (p.steps == nullptr) patternNewRandomStep();
    else patternStepIdx = (patternStepIdx + 1) % p.count;
    s = &patternCurrentStep();
  }
  int pct = s->pct;
  if (s->ramp && s->ms > 0) {
    unsigned long elapsed = now - patternStepStartMs;
    pct = patternFromPct + (int)((long)(s->pct - patternFromPct) * (long)elapsed / (long)s->ms);
  }
  patternWritePct(pct);
}

// ---------------------------------------------------------------------
// Web server handlers
// ---------------------------------------------------------------------

void handleRoot() {
  server.send_P(200, "text/html", INDEX_HTML);
}

void handleForward() {
  patternCancel();
  int speed = currentSpeed;
  if (server.hasArg("speed")) speed = server.arg("speed").toInt();
  motorForward(speed);
  server.send(200, "text/plain", "OK");
}

void handleReverse() {
  patternCancel();
  int speed = currentSpeed;
  if (server.hasArg("speed")) speed = server.arg("speed").toInt();
  motorReverse(speed);
  server.send(200, "text/plain", "OK");
}

void handleStop() {
  patternCancel();
  motorStop();
  server.send(200, "text/plain", "OK");
}

// GET /patterns -> [{"id":0,"name":"Pulse"}, ...]
void handlePatterns() {
  String json = "[";
  for (int i = 0; i < PATTERN_COUNT; i++) {
    if (i) json += ",";
    json += "{\"id\":" + String(i) + ",\"name\":\"" + PATTERNS[i].name + "\"}";
  }
  json += "]";
  server.send(200, "application/json", json);
}

// GET /pattern?id=N[&dir=rev] -> start pattern N (forward unless dir=rev)
void handlePattern() {
  int id = server.hasArg("id") ? server.arg("id").toInt() : -1;
  if (id < 0 || id >= PATTERN_COUNT) {
    server.send(400, "text/plain", "bad pattern id");
    return;
  }
  int dir = (server.hasArg("dir") && server.arg("dir") == "rev") ? -1 : 1;
  patternStart(id, dir);
  server.send(200, "text/plain", "OK");
}

void handleNotFound() {
  server.send(404, "text/plain", "Not found");
}

// ---------------------------------------------------------------------
// WiFi: join home WiFi if secrets.h provides credentials, otherwise (or
// if that fails) create the ESP32's own hotspot.
// ---------------------------------------------------------------------

void startHotspot() {
  WiFi.mode(WIFI_AP);
  WiFi.softAP(AP_SSID, AP_PASSWORD);
  Serial.print("Hotspot started. Connect to WiFi \"");
  Serial.print(AP_SSID);
  Serial.print("\" and open http://");
  Serial.print(WiFi.softAPIP());
  Serial.println("/");
}

void startWiFi() {
  if (strlen(STA_SSID) == 0) {
    startHotspot();
    return;
  }

  WiFi.mode(WIFI_STA);
  WiFi.begin(STA_SSID, STA_PASSWORD);
  Serial.print("Connecting to ");
  Serial.print(STA_SSID);
  unsigned long start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < STA_CONNECT_TIMEOUT_MS) {
    delay(500);
    Serial.print(".");
  }
  Serial.println();

  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("Connected. Open http://");
    Serial.print(WiFi.localIP());
    Serial.println("/");
  } else {
    Serial.println("Could not join home WiFi -- falling back to hotspot.");
    WiFi.disconnect(true);
    startHotspot();
  }
}

// ---------------------------------------------------------------------

void setup() {
  Serial.begin(115200);
  randomSeed(esp_random());
  driverInit();

  startWiFi();

  server.on("/", handleRoot);
  server.on("/forward", handleForward);
  server.on("/reverse", handleReverse);
  server.on("/stop", handleStop);
  server.on("/patterns", handlePatterns);
  server.on("/pattern", handlePattern);
  server.onNotFound(handleNotFound);
  server.begin();
}

void loop() {
  server.handleClient();
  patternUpdate();
}
