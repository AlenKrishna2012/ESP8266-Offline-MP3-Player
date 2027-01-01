#include <Arduino.h>
#include <ESP8266WiFi.h>
#include <ESP8266WebServer.h>
#include <SPI.h>
#include <SD.h>
#include <EEPROM.h>

#include "AudioFileSourceSD.h"
#include "AudioGeneratorMP3.h"
#include "AudioOutputI2SNoDAC.h"

// Declare this type before Arduino IDE auto-generates function prototypes.
struct ButtonState {
  uint8_t pin;
  bool activeHigh;
  bool stablePressed;
  bool lastRawPressed;
  bool longHandled;
  uint32_t changedAt;
  uint32_t pressedAt;
  uint32_t lastClickAt;
  bool clickPending;
  bool secondClickCandidate;
};


// -------------------- SD CARD --------------------

#define SD_CS_PIN D2
#define SPI_SPEED 20000000UL

bool sdReady = false;
uint8_t sdFatType = 0;
uint64_t sdCapacityBytes = 0;

// -------------------- WIFI --------------------

const char *AP_SSID = "ESP-MP3";
const char *AP_PASSWORD = "12345678";

ESP8266WebServer server(80);

// -------------------- AUDIO --------------------

AudioGeneratorMP3 *mp3 = nullptr;
AudioFileSourceSD *audioFile = nullptr;
AudioOutputI2SNoDAC *audioOutput = nullptr;

float currentGain = 0.5f;

String tracks[100];
uint32_t trackDurations[100];
int trackCount = 0;
int currentTrack = -1;

bool playing = false;
bool shuffleEnabled = false;
bool uploadOK = false;

uint32_t trackElapsedSec = 0;
uint32_t lastTickMs = 0;

enum LoopMode {
  LOOP_OFF,
  LOOP_ALL,
  LOOP_ONE
};

LoopMode loopMode = LOOP_ALL;

// -------------------- SAVED SETTINGS --------------------
// EEPROM is read at boot, but is only written after an explicit Save action.
struct SavedSettings {
  uint32_t magic;
  uint8_t volume;
  uint8_t shuffle;
  uint8_t loop;
};

const uint32_t SETTINGS_MAGIC = 0x4D503331UL;
const int EEPROM_BYTES = 64;
const int EEPROM_SETTINGS_ADDR = 0;

void loadSavedSettings() {
  EEPROM.begin(EEPROM_BYTES);
  SavedSettings saved;
  EEPROM.get(EEPROM_SETTINGS_ADDR, saved);

  if (saved.magic == SETTINGS_MAGIC &&
      saved.volume <= 100 &&
      saved.shuffle <= 1 &&
      saved.loop <= 2) {
    currentGain = saved.volume / 100.0f;
    shuffleEnabled = saved.shuffle != 0;
    loopMode = (LoopMode)saved.loop;
  }
  // No EEPROM.commit() here: boot never writes flash.
}

bool saveSettingsToFlash(uint8_t volume, bool shuffle, uint8_t loop) {
  SavedSettings saved;
  saved.magic = SETTINGS_MAGIC;
  saved.volume = volume;
  saved.shuffle = shuffle ? 1 : 0;
  saved.loop = loop;

  SavedSettings old;
  EEPROM.get(EEPROM_SETTINGS_ADDR, old);
  if (old.magic == saved.magic &&
      old.volume == saved.volume &&
      old.shuffle == saved.shuffle &&
      old.loop == saved.loop) {
    return true; // Avoid an unnecessary flash write.
  }

  EEPROM.put(EEPROM_SETTINGS_ADDR, saved);
  return EEPROM.commit();
}

// -------------------- WEB PAGE --------------------

const char MAIN_PAGE[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="en" class="dark">
<head>
  <meta charset="UTF-8" />
  <meta name="viewport" content="width=device-width, initial-scale=1.0" />
  <title>ESP8266 MP3 Player</title>
  <style>
    :root {
      --font-sans: system-ui, -apple-system, BlinkMacSystemFont, "Segoe UI", Roboto, sans-serif;
      --font-mono: ui-monospace, SFMono-Regular, Menlo, Monaco, Consolas, monospace;
      --bg-obsidian: #0b0e14;
      --bg-chassis: #121721;
      --bg-panel: #171e2b;
      --bg-slate-800: #1e293b;
      --border-slate: #26334e;
      --text-main: #f1f5f9;
      --text-muted: #94a3b8;
      --cyan: #22d3ee;
      --amber: #f59e0b;
      --red: #ef4444;
    }

    *, *::before, *::after { box-sizing: border-box; }

    body {
      margin: 0;
      min-height: 100vh;
      background: var(--bg-obsidian);
      color: var(--text-main);
      font-family: var(--font-sans);
      overflow-x: hidden;
    }

    .mono { font-family: var(--font-mono); }
    .hidden { display: none !important; }

    .app-shell {
      max-width: 1280px;
      margin: 0 auto;
      padding: 16px;
      display: flex;
      flex-direction: column;
      gap: 20px;
    }
    @media (min-width: 640px) { .app-shell { padding: 24px; } }

    .topbar {
      background: rgba(18, 23, 33, 0.92);
      border: 1px solid var(--border-slate);
      border-radius: 16px;
      padding: 14px 16px;
      display: flex;
      flex-wrap: wrap;
      align-items: center;
      justify-content: space-between;
      gap: 12px;
    }

    .brand { display: flex; align-items: center; gap: 12px; }
    .brand-icon {
      width: 40px;
      height: 40px;
      border-radius: 12px;
      background: linear-gradient(135deg, rgba(34, 211, 238, 0.2), rgba(245, 158, 11, 0.2));
      border: 1px solid rgba(34, 211, 238, 0.3);
      display: flex;
      align-items: center;
      justify-content: center;
      color: var(--cyan);
    }
    .brand-title { margin: 0; font-size: 17px; font-weight: 700; display: flex; align-items: center; gap: 8px; }
    .badge-ap {
      font-family: var(--font-mono);
      font-size: 10px;
      text-transform: uppercase;
      padding: 2px 6px;
      border-radius: 5px;
      background: rgba(34, 211, 238, 0.14);
      color: #67e8f9;
      border: 1px solid rgba(34, 211, 238, 0.35);
    }
    .brand-sub { margin: 2px 0 0; font-family: var(--font-mono); font-size: 12px; color: var(--text-muted); }

    .status-group { display: flex; align-items: center; flex-wrap: wrap; gap: 8px; }
    .status-pill {
      display: flex;
      align-items: center;
      gap: 10px;
      padding: 8px 12px;
      border-radius: 12px;
      background: var(--bg-panel);
      border: 1px solid var(--border-slate);
      color: var(--text-main);
    }
    .led { width: 10px; height: 10px; border-radius: 999px; flex-shrink: 0; }
    .led-green { background: #34d399; box-shadow: 0 0 10px rgba(16, 185, 129, 0.55); }
    .led-cyan { background: var(--cyan); box-shadow: 0 0 12px rgba(34, 211, 238, 0.45); }
    .pill-title { font-size: 12px; font-weight: 600; line-height: 1.2; }
    .pill-sub { font-family: var(--font-mono); font-size: 10px; color: var(--text-muted); line-height: 1.2; }

    .btn {
      border: 1px solid var(--border-slate);
      border-radius: 12px;
      padding: 10px 14px;
      background: var(--bg-slate-800);
      color: var(--text-main);
      font-family: var(--font-sans);
      font-size: 13px;
      font-weight: 600;
      cursor: pointer;
      display: inline-flex;
      align-items: center;
      justify-content: center;
      gap: 8px;
    }
    .btn:hover { background: #273653; }
    .btn.active-mode {
      background: rgba(34, 211, 238, 0.18);
      border-color: rgba(34, 211, 238, 0.65);
      color: #67e8f9;
    }
    .btn.active-amber {
      background: rgba(245, 158, 11, 0.18);
      border-color: rgba(245, 158, 11, 0.65);
      color: #fcd34d;
    }
    .btn-cyan {
      background: var(--cyan);
      color: var(--bg-obsidian);
      border-color: transparent;
    }
    .btn-danger {
      background: rgba(239, 68, 68, 0.15);
      color: #f87171;
      border-color: rgba(239, 68, 68, 0.4);
    }

    .main-grid { display: grid; grid-template-columns: 1fr; gap: 20px; align-items: start; }
    @media (min-width: 1024px) { .main-grid { grid-template-columns: 2fr 1fr; } }
    .workspace { display: flex; flex-direction: column; gap: 20px; }

    .card {
      background: var(--bg-chassis);
      border: 1px solid var(--border-slate);
      border-radius: 16px;
      padding: 18px;
    }
    @media (min-width: 640px) { .card { padding: 24px; } }

    .stage-grid { display: grid; grid-template-columns: 1fr; gap: 24px; align-items: center; }
    @media (min-width: 768px) { .stage-grid { grid-template-columns: 5fr 7fr; } }

    .turntable-wrap { display: flex; flex-direction: column; align-items: center; gap: 10px; }
    .plinth {
      position: relative;
      width: 224px;
      height: 224px;
      border-radius: 999px;
      background: rgba(15, 23, 42, 0.92);
      border: 1px solid #334155;
      padding: 12px;
      display: flex;
      align-items: center;
      justify-content: center;
    }
    @media (min-width: 640px) { .plinth { width: 256px; height: 256px; } }

    .vinyl-disc {
      position: relative;
      width: 100%;
      height: 100%;
      border-radius: 999px;
      display: flex;
      align-items: center;
      justify-content: center;
      background:
        radial-gradient(circle at center, #0c0f15 0%, #0c0f15 33%, transparent 33.5%),
        repeating-radial-gradient(circle at center, #141820 0px, #141820 2px, #0d1016 3px, #191f2a 4px);
    }
    .vinyl-label {
      width: 84px;
      height: 84px;
      border-radius: 999px;
      background: linear-gradient(135deg, #f59e0b, #d97706, #c2410c);
      border: 4px solid #090d16;
      display: flex;
      flex-direction: column;
      align-items: center;
      justify-content: center;
      text-align: center;
      padding: 0 8px;
    }
    @keyframes vinylSpin { from { transform: rotate(0deg); } to { transform: rotate(360deg); } }
    .vinyl-spinning { animation: vinylSpin 4.5s linear infinite; }

    .tonearm-assembly {
      position: absolute;
      top: -8px;
      right: -12px;
      width: 144px;
      height: 176px;
      pointer-events: none;
      transform-origin: 78% 18%;
      transform: rotate(-25deg);
      transition: transform 0.35s ease-out;
    }

    .track-info { display: flex; flex-direction: column; gap: 14px; }
    .track-title { margin: 0; font-size: 22px; font-weight: 700; word-break: break-word; }
    .track-meta { margin: 4px 0 0; font-family: var(--font-mono); font-size: 12px; color: var(--text-muted); word-break: break-word; }

    .controls-section { margin-top: 22px; padding-top: 18px; border-top: 1px solid var(--border-slate); display: flex; flex-direction: column; gap: 16px; }
    .time-row { display: flex; justify-content: space-between; font-family: var(--font-mono); font-size: 12px; color: var(--text-muted); margin-bottom: 6px; }

    input[type="range"].hw-slider {
      -webkit-appearance: none;
      appearance: none;
      width: 100%;
      height: 6px;
      border-radius: 999px;
      background: #1f2937;
      outline: none;
      cursor: pointer;
    }
    input[type="range"].hw-slider::-webkit-slider-thumb {
      -webkit-appearance: none;
      appearance: none;
      width: 16px;
      height: 16px;
      border-radius: 50%;
      background: #f8fafc;
      border: 2px solid var(--cyan);
    }
    input[type="range"].hw-slider.amber-thumb::-webkit-slider-thumb { border-color: var(--amber); }

    .transport-bar { display: flex; flex-wrap: wrap; align-items: center; justify-content: space-between; gap: 14px; }
    .transport-center { display: flex; align-items: center; gap: 10px; }
    .play-btn {
      width: 54px;
      height: 54px;
      border-radius: 16px;
      border: 0;
      background: linear-gradient(135deg, var(--cyan), #0891b2);
      color: var(--bg-obsidian);
      display: flex;
      align-items: center;
      justify-content: center;
      cursor: pointer;
    }
    .volume-box { display: flex; align-items: center; gap: 8px; width: 175px; }

    .lower-grid { display: grid; grid-template-columns: 1fr; gap: 20px; }
    @media (min-width: 1280px) { .lower-grid { grid-template-columns: 7fr 5fr; } }
    .section-head { display: flex; flex-wrap: wrap; align-items: center; justify-content: space-between; gap: 8px; margin-bottom: 12px; }
    .section-title { margin: 0; font-size: 14px; font-weight: 600; display: flex; align-items: center; gap: 8px; }
    .search-input { width: 100%; padding: 7px 12px; border-radius: 10px; background: var(--bg-panel); border: 1px solid var(--border-slate); color: var(--text-main); font-size: 12px; }
    @media (min-width: 640px) { .search-input { width: 190px; } }

    .song-list { display: flex; flex-direction: column; gap: 6px; max-height: 320px; overflow-y: auto; }
    .song-row {
      display: flex;
      align-items: center;
      justify-content: space-between;
      gap: 10px;
      padding: 10px 12px;
      border-radius: 11px;
      background: rgba(23, 30, 43, 0.7);
      border: 1px solid var(--border-slate);
      cursor: pointer;
    }
    .song-row.active { background: rgba(34, 211, 238, 0.12); border-color: rgba(34, 211, 238, 0.45); }
    .song-main { display: flex; align-items: center; gap: 10px; min-width: 0; flex: 1; }
    .song-name { font-size: 13px; font-weight: 500; white-space: nowrap; overflow: hidden; text-overflow: ellipsis; }
    .song-file { font-family: var(--font-mono); font-size: 10px; color: var(--text-muted); white-space: nowrap; overflow: hidden; text-overflow: ellipsis; }

    .dropzone {
      border: 2px dashed #334155;
      border-radius: 12px;
      padding: 16px;
      text-align: center;
      background: rgba(23, 30, 43, 0.6);
      cursor: pointer;
      display: flex;
      flex-direction: column;
      align-items: center;
      gap: 6px;
    }
    .progress-track { width: 100%; height: 9px; border-radius: 999px; background: var(--bg-obsidian); border: 1px solid var(--border-slate); overflow: hidden; margin-top: 6px; }
    .progress-fill { height: 100%; width: 0%; background: linear-gradient(90deg, #06b6d4, var(--amber)); transition: width 0.15s; }
    .log-box { height: 120px; overflow-y: auto; background: rgba(11, 14, 20, 0.9); border: 1px solid var(--border-slate); border-radius: 12px; padding: 10px; font-family: var(--font-mono); font-size: 11px; display: flex; flex-direction: column; gap: 4px; }

    .settings-card { display: flex; flex-direction: column; gap: 18px; }
    .field-group { display: flex; flex-direction: column; gap: 6px; }
    .field-row { display: flex; align-items: center; justify-content: space-between; gap: 10px; }
    .select-box { width: 100%; padding: 8px 12px; border-radius: 10px; background: var(--bg-panel); border: 1px solid var(--border-slate); color: var(--text-main); font-size: 12px; }

    .toast-wrap { position: fixed; bottom: 16px; right: 16px; z-index: 60; display: flex; flex-direction: column; gap: 8px; max-width: 300px; }
    .toast { background: rgba(23, 30, 43, 0.96); border: 1px solid rgba(34, 211, 238, 0.5); color: var(--text-main); border-radius: 12px; padding: 10px 14px; font-size: 12px; }
  </style>
</head>
<body>
  <div id="toastContainer" class="toast-wrap"></div>

  <div class="app-shell">
    <header class="topbar">
      <div class="brand">
        <div class="brand-icon">
          <svg width="20" height="20" fill="none" stroke="currentColor" stroke-width="2" viewBox="0 0 24 24">
            <circle cx="12" cy="12" r="9"/><circle cx="12" cy="12" r="2.5"/><path d="M12 3a9 9 0 0 1 9 9"/>
          </svg>
        </div>
        <div>
          <h1 class="brand-title">
            ESP8266 MP3 Player
            <span class="badge-ap">Offline AP</span>
          </h1>
          <p class="brand-sub">
            IP: <span style="color:#e2e8f0;">192.168.4.1</span> · SSID: <span style="color:#e2e8f0;">ESP-MP3</span>
          </p>
        </div>
      </div>

      <div class="status-group">
        <div class="status-pill">
          <span class="led led-green"></span>
          <div>
            <div class="pill-title">AP Active</div>
            <div class="pill-sub">Local Host</div>
          </div>
        </div>

        <div class="status-pill">
          <span id="sdLed" class="led led-cyan"></span>
          <div>
            <div id="sdStatusText" class="pill-title" style="color:#67e8f9;">SD Ready</div>
            <div id="sdSpaceText" class="pill-sub">0 MB</div>
          </div>
        </div>

        <div class="status-pill">
          <span class="led led-amber"></span>
          <div>
            <div id="batteryStatusText" class="pill-title">Battery: checking</div>
            <div id="batteryDetailText" class="pill-sub">Voltage unavailable</div>
          </div>
        </div>
        <button id="settingsToggleBtn" class="btn">Settings</button>
      </div>
    </header>

    <div class="main-grid">
      <main class="workspace">
        <section class="card">
          <div class="stage-grid">
            <div class="turntable-wrap">
              <div class="plinth">
                <div id="vinylDisc" class="vinyl-disc">
                  <div class="vinyl-label">
                    <span class="mono" style="font-size:8px;opacity:0.85;">ESP8266</span>
                    <span id="vinylLabelTitle" style="font-size:10px;font-weight:700;line-height:1.2;margin-top:2px;max-height:24px;overflow:hidden;">No Track</span>
                  </div>
                </div>

                <svg id="tonearm" class="tonearm-assembly" viewBox="0 0 120 150" fill="none">
                  <circle cx="94" cy="27" r="16" fill="#1e293b" stroke="#475569" stroke-width="2"/>
                  <circle cx="94" cy="27" r="7" fill="#0f172a" stroke="#22d3ee" stroke-width="1.5"/>
                  <path d="M94 27 L72 95 L50 118" stroke="#cbd5e1" stroke-width="4.5" stroke-linecap="round" stroke-linejoin="round"/>
                  <rect x="92" y="4" width="12" height="10" rx="2" fill="#334155" stroke="#64748b" stroke-width="1.2" transform="rotate(18 98 9)"/>
                  <g transform="rotate(42 46 122)">
                    <rect x="38" y="116" width="16" height="22" rx="3" fill="#0f172a" stroke="#f59e0b" stroke-width="1.5"/>
                    <circle cx="46" cy="135" r="2" fill="#22d3ee"/>
                  </g>
                </svg>
              </div>
</div>

            <div class="track-info">
              <div>
                <div style="display:flex;align-items:center;gap:8px;">
                  <span id="playbackStateDot" class="led" style="width:8px;height:8px;background:#64748b;"></span>
                  <span id="playbackStateLabel" class="mono" style="font-size:11px;text-transform:uppercase;color:#94a3b8;">Stopped</span>
                </div>
                <h2 id="currentTrackTitle" class="track-title">Select a track to play</h2>
                <p id="currentTrackMeta" class="track-meta">/sd/—</p>
              </div>
</div>
            </div>
          </div>

          <div class="controls-section">
            <div>
              <div class="time-row">
                <span id="elapsedTime">00:00</span>
                <span id="totalDuration">00:00</span>
              </div>
              <input id="seekSlider" type="range" min="0" max="180" value="0" step="1" class="hw-slider" />
            </div>

            <div class="transport-bar">
              <div style="display:flex;gap:8px;">
                <button id="shuffleBtn" class="btn">Shuffle</button>
                <button id="loopBtn" class="btn">Loop: <span id="loopBadge" class="mono">All</span></button>
              </div>

              <div class="transport-center">
                <button id="prevBtn" class="btn" title="Previous">⏮</button>
                <button id="playStopBtn" class="play-btn" title="Play / Stop">
                  <span id="playIcon" style="font-size:20px;">▶</span>
                  <span id="stopIcon" class="hidden" style="font-size:18px;">■</span>
                </button>
                <button id="nextBtn" class="btn" title="Next">⏭</button>
              </div>

              <div class="volume-box">
                <button id="muteBtn" class="btn" style="padding:8px 10px;" title="Mute">🔊</button>
                <input id="volumeSlider" type="range" min="0" max="100" value="50" class="hw-slider amber-thumb" />
                <span id="volumeText" class="mono" style="font-size:12px;color:#fbbf24;width:42px;text-align:right;">50%</span>
              </div>
            </div>
          </div>
        </section>

        <div class="lower-grid">
          <section class="card">
            <div class="section-head">
              <h3 class="section-title">
                <span>SD Card Tracks</span>
                <span id="trackCountBadge" class="mono" style="font-size:11px;padding:2px 8px;border-radius:999px;background:#1e293b;color:#22d3ee;">0</span>
              </h3>
              <input id="searchInput" type="text" placeholder="Filter tracks..." class="search-input" />
            </div>
            <div id="songListContainer" class="song-list"></div>
          </section>

          <section class="card">
            <div class="section-head">
              <h3 class="section-title">Upload MP3 to SD</h3>
              <span class="mono" style="font-size:10px;color:#94a3b8;">Offline AP</span>
            </div>

            <label id="dropZone" for="fileInput" class="dropzone">
              <div style="font-size:12px;font-weight:600;">Drop <span style="color:#22d3ee;">.mp3</span> files or click to browse</div>
              <div style="font-size:11px;color:#64748b;">Uploads directly to SD card</div>
              <input id="fileInput" type="file" accept=".mp3,audio/mpeg" multiple class="hidden" />
            </label>

            <div style="margin-top:12px;">
              <div class="mono" style="display:flex;justify-content:space-between;font-size:11px;">
                <span id="uploadFileName" style="color:#94a3b8;overflow:hidden;text-overflow:ellipsis;white-space:nowrap;max-width:75%;">Idle</span>
                <span id="uploadPercent" style="color:#22d3ee;">0%</span>
              </div>
              <div class="progress-track">
                <div id="uploadProgressBar" class="progress-fill"></div>
              </div>
            </div>

            <div style="margin-top:14px;">
              <div style="display:flex;justify-content:space-between;align-items:center;margin-bottom:6px;">
                <span class="mono" style="font-size:10px;text-transform:uppercase;color:#64748b;">Log</span>
                <button id="clearLogBtn" class="mono" style="background:none;border:0;color:#94a3b8;font-size:10px;cursor:pointer;">Clear</button>
              </div>
              <div id="uploadLog" class="log-box"></div>
            </div>
          </section>
        </div>
      </main>

      <aside id="settingsPanel" class="card settings-card hidden">
        <div style="display:flex;justify-content:space-between;align-items:center;padding-bottom:12px;border-bottom:1px solid var(--border-slate);">
          <div>
            <h2 style="margin:0;font-size:13px;text-transform:uppercase;">Player Settings</h2>
            <p style="margin:3px 0 0;font-size:11px;color:#94a3b8;">Defaults & SD check</p>
          </div>
          <button id="closeSettingsBtn" class="btn" style="padding:6px 10px;">✕</button>
        </div>

        <div class="field-group">
          <div class="field-row">
            <label for="defaultVolumeSlider" style="font-size:12px;">Default Volume</label>
            <span id="defaultVolumeValue" class="mono" style="font-size:12px;color:#fbbf24;">50%</span>
          </div>
          <input id="defaultVolumeSlider" type="range" min="0" max="100" value="50" class="hw-slider amber-thumb" />
        </div>

        <div class="field-row">
          <div>
            <div style="font-size:12px;">Shuffle Playback</div>
            <div style="font-size:11px;color:#64748b;">Randomize next track</div>
          </div>
          <input id="defaultShuffleToggle" type="checkbox" />
        </div>

        <div class="field-group">
          <label for="defaultLoopSelect" style="font-size:12px;">Default Loop Mode</label>
          <select id="defaultLoopSelect" class="select-box">
            <option value="off">Off</option>
            <option value="all" selected>Loop All</option>
            <option value="one">Loop One</option>
          </select>
        </div>

        <button id="saveSettingsBtn" class="btn btn-cyan">Apply & Save Settings</button>

        <div style="padding-top:14px;border-top:1px solid var(--border-slate);">
          <button id="recheckSdBtn" class="btn" style="width:100%;">Recheck SD Card</button>
        </div>
      </aside>
    </div>
  </div>

  <script>
    const TONEARM_START = -25;
    const TONEARM_END = 3;

    const state = {
      tracks: [],
      currentIndex: -1,
      isPlaying: false,
      elapsed: 0,
      duration: 180,
      volume: 50,
      isMuted: false,
      lastVolume: 50,
      shuffle: false,
      loopMode: 'all',
      searchQuery: '',
      isUploading: false,
      isSeeking: false,
      batteryText: 'Battery: checking',
      batteryDetail: 'Voltage unavailable',
    };

    const el = {
      toastContainer: document.getElementById('toastContainer'),
      sdLed: document.getElementById('sdLed'),
      sdStatusText: document.getElementById('sdStatusText'),
      sdSpaceText: document.getElementById('sdSpaceText'),
      batteryStatusText: document.getElementById('batteryStatusText'),
      batteryDetailText: document.getElementById('batteryDetailText'),
      vinylDisc: document.getElementById('vinylDisc'),
      vinylLabelTitle: document.getElementById('vinylLabelTitle'),
      tonearm: document.getElementById('tonearm'),
      playbackStateDot: document.getElementById('playbackStateDot'),
      playbackStateLabel: document.getElementById('playbackStateLabel'),
      currentTrackTitle: document.getElementById('currentTrackTitle'),
      currentTrackMeta: document.getElementById('currentTrackMeta'),
      elapsedTime: document.getElementById('elapsedTime'),
      totalDuration: document.getElementById('totalDuration'),
      seekSlider: document.getElementById('seekSlider'),
      playStopBtn: document.getElementById('playStopBtn'),
      playIcon: document.getElementById('playIcon'),
      stopIcon: document.getElementById('stopIcon'),
      prevBtn: document.getElementById('prevBtn'),
      nextBtn: document.getElementById('nextBtn'),
      shuffleBtn: document.getElementById('shuffleBtn'),
      loopBtn: document.getElementById('loopBtn'),
      loopBadge: document.getElementById('loopBadge'),
      muteBtn: document.getElementById('muteBtn'),
      volumeSlider: document.getElementById('volumeSlider'),
      volumeText: document.getElementById('volumeText'),
      searchInput: document.getElementById('searchInput'),
      trackCountBadge: document.getElementById('trackCountBadge'),
      songListContainer: document.getElementById('songListContainer'),
      dropZone: document.getElementById('dropZone'),
      fileInput: document.getElementById('fileInput'),
      uploadFileName: document.getElementById('uploadFileName'),
      uploadPercent: document.getElementById('uploadPercent'),
      uploadProgressBar: document.getElementById('uploadProgressBar'),
      uploadLog: document.getElementById('uploadLog'),
      clearLogBtn: document.getElementById('clearLogBtn'),
      settingsPanel: document.getElementById('settingsPanel'),
      settingsToggleBtn: document.getElementById('settingsToggleBtn'),
      closeSettingsBtn: document.getElementById('closeSettingsBtn'),
      defaultVolumeSlider: document.getElementById('defaultVolumeSlider'),
      defaultVolumeValue: document.getElementById('defaultVolumeValue'),
      defaultShuffleToggle: document.getElementById('defaultShuffleToggle'),
      defaultLoopSelect: document.getElementById('defaultLoopSelect'),
      saveSettingsBtn: document.getElementById('saveSettingsBtn'),
      recheckSdBtn: document.getElementById('recheckSdBtn')
    };

    function formatTime(sec) {
      const s = Math.max(0, Math.floor(Number(sec) || 0));
      return `${String(Math.floor(s / 60)).padStart(2, '0')}:${String(s % 60).padStart(2, '0')}`;
    }

    function addLog(msg) {
      const div = document.createElement('div');
      div.textContent = `[${new Date().toTimeString().split(' ')[0]}] ${msg}`;
      el.uploadLog.appendChild(div);
      el.uploadLog.scrollTop = el.uploadLog.scrollHeight;
    }

    function showToast(msg) {
      const t = document.createElement('div');
      t.className = 'toast';
      t.textContent = msg;
      el.toastContainer.appendChild(t);
      setTimeout(() => t.remove(), 2500);
    }

    function updateTonearm() {
      const dur = Math.max(1, state.duration || 180);
      if (!state.isPlaying || state.elapsed <= 0) {
        el.tonearm.style.transform = `rotate(${TONEARM_START}deg)`;
        return;
      }
      const ratio = Math.min(Math.max(state.elapsed / dur, 0), 1);
      const deg = TONEARM_START + ratio * (TONEARM_END - TONEARM_START);
      el.tonearm.style.transform = `rotate(${deg.toFixed(2)}deg)`;
    }

    function renderUI() {
      const track = state.currentIndex >= 0 ? state.tracks[state.currentIndex] : null;
      if (track) {
        el.currentTrackTitle.textContent = track.title;
        el.currentTrackMeta.textContent = track.path;
        el.vinylLabelTitle.textContent = track.title;
      } else {
        el.currentTrackTitle.textContent = 'Select a track to play';
        el.currentTrackMeta.textContent = '/sd/—';
        el.vinylLabelTitle.textContent = 'No Track';
      }

      el.totalDuration.textContent = formatTime(state.duration);
      el.elapsedTime.textContent = formatTime(state.elapsed);
      el.seekSlider.max = Math.max(1, state.duration);
      if (!state.isSeeking) el.seekSlider.value = state.elapsed;

      if (state.isPlaying && track && !state.connectionLost && state.sdReady !== false) {
        el.vinylDisc.classList.add('vinyl-spinning');
        el.playIcon.classList.add('hidden');
        el.stopIcon.classList.remove('hidden');
        el.playbackStateDot.style.background = '#22d3ee';
        el.playbackStateLabel.textContent = 'Playing';
        el.playbackStateLabel.style.color = '#22d3ee';
      } else {
        el.vinylDisc.classList.remove('vinyl-spinning');
        el.playIcon.classList.remove('hidden');
        el.stopIcon.classList.add('hidden');
        el.playbackStateDot.style.background = '#64748b';
        el.playbackStateLabel.textContent = 'Stopped';
        el.playbackStateLabel.style.color = '#94a3b8';
      }

      updateTonearm();
      el.shuffleBtn.classList.toggle('active-mode', state.shuffle);
      el.loopBadge.textContent = state.loopMode === 'off' ? 'Off' : state.loopMode === 'all' ? 'All' : '1';
      el.loopBtn.classList.toggle('active-amber', state.loopMode !== 'off');

      el.volumeSlider.value = state.volume;
      el.volumeText.textContent = state.isMuted ? 'MUTE' : `${state.volume}%`;
    }

    function renderTracks() {
      const q = state.searchQuery.trim().toLowerCase();
      const list = state.tracks
        .map((t, idx) => ({ t, idx }))
        .filter(({ t }) => t.title.toLowerCase().includes(q) || t.path.toLowerCase().includes(q));

      el.trackCountBadge.textContent = state.tracks.length;
      el.songListContainer.innerHTML = '';

      if (!list.length) {
        el.songListContainer.innerHTML = '<div class="mono" style="padding:20px;text-align:center;font-size:12px;color:#64748b;">No MP3 files found.</div>';
        return;
      }

      list.forEach(({ t, idx }) => {
        const active = idx === state.currentIndex;
        const row = document.createElement('div');
        row.className = `song-row ${active ? 'active' : ''}`;

        const main = document.createElement('div');
        main.className = 'song-main';
        const number = document.createElement('span');
        number.className = 'mono';
        number.style.cssText = `font-size:12px;color:${active ? '#22d3ee' : '#64748b'};`;
        number.textContent = String(idx + 1).padStart(2, '0');

        const details = document.createElement('div');
        details.style.cssText = 'min-width:0;flex:1;';

        const title = document.createElement('div');
        title.className = 'song-name';
        title.style.color = active ? '#67e8f9' : '#f1f5f9';
        title.textContent = t.title;

        const meta = document.createElement('div');
        meta.className = 'song-file';
        meta.textContent = `${t.path} · ${formatTime(t.duration)}`;

        details.appendChild(title);
        details.appendChild(meta);
        main.appendChild(number);
        main.appendChild(details);
        main.addEventListener('click', () => playIndex(idx));

        const del = document.createElement('button');
        del.className = 'btn btn-danger';
        del.style.padding = '6px 10px';
        del.style.fontSize = '12px';
        del.textContent = '✕';
        del.addEventListener('click', async (e) => {
          e.stopPropagation();
          if (confirm(`Delete ${t.title}?`)) {
            await fetch(`/delete?i=${idx}`);
            addLog(`Deleted ${t.path}`);
            await syncState(true);
          }
        });

        row.appendChild(main);
        row.appendChild(del);
        el.songListContainer.appendChild(row);
      });
    }

    async function syncState(refreshLibrary = false) {
      try {
        const stRes = await fetch('/state', { cache: 'no-store' });
        if (stRes.ok) {
          const st = await stRes.json();
          state.isPlaying = Boolean(st.playing);
          state.sdReady = st.sdReady !== false;
          state.connectionLost = false;
          if (st.batteryPresent) {
            state.batteryText = `Battery: ${Number(st.batteryPercent)}%`;
            state.batteryDetail = `${Number(st.batteryVoltage).toFixed(2)} V`;
          } else {
            state.batteryText = 'Battery: Disconnected';
            state.batteryDetail = 'No battery detected';
          }
          if (el.batteryStatusText) el.batteryStatusText.textContent = state.batteryText;
          if (el.batteryDetailText) el.batteryDetailText.textContent = state.batteryDetail;
          state.volume = Number(st.volume ?? state.volume);
          state.isMuted = state.volume === 0;
          if (state.volume > 0) state.lastVolume = state.volume;
          state.shuffle = Boolean(st.shuffle);
          state.loopMode = ['off', 'all', 'one'][Number(st.loop ?? 0)] || 'off';
          if (!state.isSeeking) {
            state.elapsed = Number(st.elapsed ?? 0);
            state.duration = Number(st.duration ?? 180);
          }
          if (typeof st.index === 'number') state.currentIndex = st.index;

          // Keep the settings controls in sync without writing to flash.
          el.defaultVolumeSlider.value = state.volume;
          el.defaultVolumeValue.textContent = `${state.volume}%`;
          el.defaultShuffleToggle.checked = state.shuffle;
          el.defaultLoopSelect.value = state.loopMode;
        }

        if (refreshLibrary) {
          const [trRes, sdRes] = await Promise.all([
            fetch('/tracks', { cache: 'no-store' }),
            fetch('/sdinfo', { cache: 'no-store' })
          ]);

          if (trRes.ok) {
            const raw = await trRes.json();
            state.tracks = raw.map(item => {
              const path = item.path || String(item);
              const clean = path.replace(/^\/+/, '');
              return {
                path: path.startsWith('/') ? path : '/' + clean,
                title: clean.replace(/\.mp3$/i, '').replace(/[_-]+/g, ' '),
                duration: Number(item.duration) || 180
              };
            });
            renderTracks();
          }

          if (sdRes.ok) {
            const txt = await sdRes.text();
            const mounted = txt.includes('SD mounted: Yes');
            const capLine = txt.split('\n').find(l => l.startsWith('Capacity:'));
            el.sdLed.style.background = mounted ? '#22d3ee' : '#ef4444';
            el.sdStatusText.textContent = mounted ? 'SD Ready' : 'No SD Card';
            el.sdStatusText.style.color = mounted ? '#67e8f9' : '#f87171';
            el.sdSpaceText.textContent = mounted
              ? (capLine ? capLine.replace('Capacity:', '').trim() : 'Mounted')
              : 'Not mounted';
          }
        }

        renderUI();
      } catch (err) {
        // A lost Wi-Fi connection means the player status is unknown.
        // Stop the browser animation instead of showing stale playback.
        state.connectionLost = true;
        state.isPlaying = false;
        renderUI();
        el.playbackStateLabel.textContent = 'Disconnected';
        el.playbackStateLabel.style.color = '#f87171';
        el.sdLed.style.background = '#ef4444';
        el.sdStatusText.textContent = 'Connection lost';
        el.sdStatusText.style.color = '#f87171';
        el.sdSpaceText.textContent = 'Reconnect to player';
      }
    }

    async function playIndex(idx) {
      await fetch(`/play?i=${idx}`);
      addLog(`Playing track #${idx + 1}`);
      await syncState();
    }

    async function sendCmd(action) {
      await fetch(`/cmd?action=${encodeURIComponent(action)}`);
      await syncState();
    }

    function uploadSingleFile(file) {
      return new Promise(resolve => {
        const xhr = new XMLHttpRequest();
        const fd = new FormData();
        fd.append('file', file, file.name);
        xhr.open('POST', '/upload', true);
        xhr.upload.onprogress = e => {
          if (e.lengthComputable) {
            const pct = Math.round((e.loaded / e.total) * 100);
            el.uploadProgressBar.style.width = `${pct}%`;
            el.uploadPercent.textContent = `${pct}%`;
          }
        };
        xhr.onload = () => resolve({
          ok: xhr.status >= 200 && xhr.status < 300,
          message: (xhr.responseText || (xhr.statusText || 'Upload finished')).trim()
        });
        xhr.onerror = () => resolve({ ok: false, message: 'Network error during upload' });
        xhr.onabort = () => resolve({ ok: false, message: 'Upload cancelled' });
        xhr.send(fd);
      });
    }

    async function handleFiles(fileList) {
      const files = Array.from(fileList || []).filter(f => f.name.toLowerCase().endsWith('.mp3'));
      if (!files.length || state.isUploading) return;
      state.isUploading = true;

      for (const f of files) {
        el.uploadProgressBar.style.width = '0%';
        el.uploadPercent.textContent = '0%';
        el.uploadFileName.textContent = f.name;
        addLog(`Uploading ${f.name}...`);
        const result = await uploadSingleFile(f);
        addLog(`${result.ok ? 'SUCCESS' : 'ERROR'}: ${f.name} — ${result.message}`);
        if (!result.ok) showToast(`Upload failed: ${result.message}`);
      }

      state.isUploading = false;
      el.uploadFileName.textContent = 'Idle';
      el.fileInput.value = '';
      await syncState(true);
    }

    function bindEvents() {
      el.playStopBtn.addEventListener('click', () => sendCmd(state.isPlaying ? 'stop' : 'play'));
      el.prevBtn.addEventListener('click', () => sendCmd('prev'));
      el.nextBtn.addEventListener('click', () => sendCmd('next'));

      el.shuffleBtn.addEventListener('click', async () => {
        const nextVal = state.shuffle ? 0 : 1;
        await fetch(`/shuffle?v=${nextVal}`);
        await syncState();
      });

      el.loopBtn.addEventListener('click', async () => {
        const order = ['off', 'all', 'one'];
        const nextIdx = (order.indexOf(state.loopMode) + 1) % order.length;
        await fetch(`/loop?v=${nextIdx}`);
        await syncState();
      });

      el.volumeSlider.addEventListener('input', async () => {
        state.volume = Number(el.volumeSlider.value);
        if (state.volume > 0) state.lastVolume = state.volume;
        state.isMuted = state.volume === 0;
        renderUI();
        await fetch(`/volume?v=${state.volume}`);
      });

      el.muteBtn.addEventListener('click', async () => {
        if (!state.isMuted) {
          if (state.volume > 0) state.lastVolume = state.volume;
          state.isMuted = true;
          state.volume = 0;
          await fetch('/volume?v=0');
        } else {
          state.isMuted = false;
          state.volume = Math.max(1, Number(state.lastVolume) || 50);
          await fetch(`/volume?v=${state.volume}`);
        }
        renderUI();
      });

      el.seekSlider.addEventListener('mousedown', () => { state.isSeeking = true; });
      el.seekSlider.addEventListener('touchstart', () => { state.isSeeking = true; }, { passive: true });
      el.seekSlider.addEventListener('input', () => {
        state.elapsed = Number(el.seekSlider.value);
        el.elapsedTime.textContent = formatTime(state.elapsed);
        updateTonearm();
      });
      const commitSeek = async () => {
        state.isSeeking = false;
        await fetch(`/seek?t=${Math.floor(state.elapsed)}`);
        await syncState();
      };
      el.seekSlider.addEventListener('change', commitSeek);
      el.seekSlider.addEventListener('mouseup', commitSeek);
      el.seekSlider.addEventListener('touchend', commitSeek);

      el.searchInput.addEventListener('input', e => {
        state.searchQuery = e.target.value;
        renderTracks();
      });

      el.fileInput.addEventListener('change', e => handleFiles(e.target.files));
      ['dragenter', 'dragover'].forEach(evt => el.dropZone.addEventListener(evt, e => e.preventDefault()));
      el.dropZone.addEventListener('drop', e => { e.preventDefault(); handleFiles(e.dataTransfer.files); });
      el.clearLogBtn.addEventListener('click', () => { el.uploadLog.innerHTML = ''; });

      el.settingsToggleBtn.addEventListener('click', () => el.settingsPanel.classList.toggle('hidden'));
      el.closeSettingsBtn.addEventListener('click', () => el.settingsPanel.classList.add('hidden'));
      el.defaultVolumeSlider.addEventListener('input', e => {
        el.defaultVolumeValue.textContent = `${e.target.value}%`;
      });

      el.saveSettingsBtn.addEventListener('click', async () => {
        const vol = Number(el.defaultVolumeSlider.value);
        const shuf = el.defaultShuffleToggle.checked ? 1 : 0;
        const loopNum = { off: 0, all: 1, one: 2 }[el.defaultLoopSelect.value] ?? 0;
        try {
          const res = await fetch(`/saveSettings?vol=${vol}&shuffle=${shuf}&loop=${loopNum}`);
          const message = await res.text();
          if (!res.ok) throw new Error(message || 'Save failed');
          showToast('Settings saved permanently');
          addLog(message);
          await syncState();
        } catch (err) {
          showToast(`Settings save failed: ${err.message}`);
          addLog(`Settings save failed: ${err.message}`);
        }
      });

      el.recheckSdBtn.addEventListener('click', async () => {
        addLog('Rechecking SD card...');
        try {
          const res = await fetch('/recheck');
          const msg = await res.text();
          addLog(msg);
          showToast(msg);
        } catch (_) {
          addLog('Recheck failed');
          showToast('Recheck failed');
        }
        await syncState(true);
      });
    }

    window.addEventListener('load', async () => {
      bindEvents();
      renderUI();
      renderTracks();
      await syncState(true);
      setInterval(() => syncState(false), 2500);
    });
  </script>
</body>
</html>
)rawliteral";


// Forward declarations used by the physical-button helpers.
void stopPlayback();
bool playTrack(int index, uint32_t startSec = 0);
void playNextTrack();
void playPreviousTrack();

// -------------------- PHYSICAL CONTROLS & BATTERY --------------------
// Button actions are mutually exclusive:
// short single press -> single action after the double-click window;
// two short presses -> double action only; long press -> hold action only.
// Volume buttons have no double action: each short tap changes volume once,
// while holding repeats +/-2% after the hold threshold.
// D1=GPIO5 Play/Pause (active LOW), D0=GPIO16 Previous (active HIGH),
// D3=GPIO0 Volume-, D4=GPIO2 Next (active LOW), D8=GPIO15 Volume+ (active HIGH).
// GPIO16 has no internal pull-up: Previous connects D0 to 3V3 and uses
// INPUT_PULLDOWN_16. D8 is a boot-strap pin and must be LOW during reset.
// NoDAC audio is output on RX/GPIO3; D4 and D8 are reused as button inputs
// after audio initialization (supported by current ESP8266Audio releases).
#define BTN_PLAY D1
#define BTN_PREV D0
#define BTN_VOL_DOWN D3
#define BTN_NEXT D4
#define BTN_VOL_UP D8
#define BATTERY_ADC A0

static const uint32_t BUTTON_DEBOUNCE_MS = 25;
static const uint32_t DOUBLE_CLICK_MS = 320; // Single/double decision window
static const uint32_t LONG_PRESS_MS = 1200; // Kept for compatibility
static const uint32_t WIFI_LONG_PRESS_MS = 1200;
static const float BATTERY_ADC_SCALE = 4.20f / 1023.0f; // Calibrate against a multimeter.
static const float BATTERY_LOW_V = 3.55f;
static const float BATTERY_CRITICAL_V = 3.30f;

float batteryVoltage = 0.0f;
int batteryPercent = -1;
bool batteryPresent = false;
bool batteryCriticalHandled = false;
uint32_t lastBatteryReadMs = 0;
uint32_t lastLowBatteryWarningMs = 0;
static const uint8_t BATTERY_SAMPLE_COUNT = 40;
static const uint8_t BATTERY_TRIM_COUNT = 4;
static const uint32_t BATTERY_SAMPLE_INTERVAL_MS = 50;
uint16_t batterySamples[BATTERY_SAMPLE_COUNT];
uint8_t batterySampleCount = 0;
bool batteryFilteredInitialized = false;
float batteryFilteredRaw = 0.0f;
bool comboLatched = false;
int comboButtonA = -1;
int comboButtonB = -1;

ButtonState buttons[] = {
  {BTN_PLAY, false, false, false, false, 0, 0, 0, false, false},
  {BTN_PREV, true,  false, false, false, 0, 0, 0, false, false},
  {BTN_VOL_DOWN, false, false, false, false, 0, 0, 0, false, false},
  {BTN_NEXT, false, false, false, false, 0, 0, 0, false, false},
  {BTN_VOL_UP, true, false, false, false, 0, 0, 0, false, false}
};

uint32_t savedResumePosition = 0;
int savedResumeTrack = -1;
bool pausedByButton = false;
uint8_t savedVolumeBeforeMute = 50;
bool muted = false;

struct ResumeState {
  uint32_t magic;
  int16_t track;
  uint16_t reserved;
  uint32_t position;
};
const uint32_t RESUME_MAGIC = 0x52534D31UL;
const int EEPROM_RESUME_ADDR = 32;

int shuffleOrder[100];
int shufflePos = 0;
bool shuffleBagReady = false;
uint32_t lastVolumeRepeatMs[2] = {0, 0};

void saveResumeState() {
  if (currentTrack < 0 || currentTrack >= trackCount) return;
  ResumeState r;
  r.magic = RESUME_MAGIC;
  r.track = (int16_t)currentTrack;
  r.reserved = 0;
  r.position = trackElapsedSec;
  EEPROM.put(EEPROM_RESUME_ADDR, r);
  EEPROM.commit();
  savedResumeTrack = currentTrack;
  savedResumePosition = trackElapsedSec;
}

void loadResumeState() {
  ResumeState r;
  EEPROM.get(EEPROM_RESUME_ADDR, r);
  if (r.magic == RESUME_MAGIC && r.track >= 0 && r.track < 100) {
    savedResumeTrack = r.track;
    savedResumePosition = r.position;
  }
}

void buildShuffleBag() {
  if (trackCount <= 0) { shuffleBagReady = false; shufflePos = 0; return; }
  for (int i = 0; i < trackCount; ++i) shuffleOrder[i] = i;
  for (int i = trackCount - 1; i > 0; --i) {
    int j = random(0, i + 1);
    int t = shuffleOrder[i]; shuffleOrder[i] = shuffleOrder[j]; shuffleOrder[j] = t;
  }
  // Avoid immediately replaying the current track at a bag boundary.
  if (trackCount > 1 && shuffleOrder[0] == currentTrack) {
    int j = random(1, trackCount);
    int t = shuffleOrder[0]; shuffleOrder[0] = shuffleOrder[j]; shuffleOrder[j] = t;
  }
  shufflePos = 0;
  shuffleBagReady = true;
}

void setDigitalVolume(int value) {
  value = constrain(value, 0, 100);
  currentGain = value / 100.0f;
  if (audioOutput) audioOutput->SetGain(currentGain);
  muted = (value == 0);
}

void pausePlaybackExact() {
  if (!playing || !mp3 || !audioFile) return;
  uint32_t pos = trackElapsedSec;
  size_t sz = audioFile->getSize();
  if (sz && currentTrack >= 0 && currentTrack < trackCount) {
    pos = (uint32_t)(((uint64_t)audioFile->getPos() * trackDurations[currentTrack]) / sz);
  }
  stopPlayback();
  trackElapsedSec = pos;
  saveResumeState();
  pausedByButton = true;
}

void resumePlaybackExact() {
  if (currentTrack >= 0 && currentTrack < trackCount) {
    uint32_t p = trackElapsedSec;
    if (p == 0 && savedResumeTrack == currentTrack) p = savedResumePosition;
    playTrack(currentTrack, p);
    pausedByButton = false;
  } else if (trackCount > 0) {
    playTrack(0);
  }
}

void toggleWifiAP(bool enabled) {
  if (enabled) {
    WiFi.mode(WIFI_AP);
    WiFi.softAP(AP_SSID, AP_PASSWORD);
    server.begin();
  } else {
    WiFi.softAPdisconnect(true);
    WiFi.mode(WIFI_OFF);
  }
}

int batteryPercentFromVoltage(float v) {
  // Approximate resting-voltage curve for a single-cell Li-ion battery.
  if (v >= 4.20f) return 100;
  if (v <= 3.30f) return 0;
  if (v >= 4.10f) return 90 + (int)((v - 4.10f) * 100.0f);
  if (v >= 4.00f) return 80 + (int)((v - 4.00f) * 100.0f);
  if (v >= 3.90f) return 65 + (int)((v - 3.90f) * 150.0f);
  if (v >= 3.80f) return 45 + (int)((v - 3.80f) * 200.0f);
  if (v >= 3.70f) return 25 + (int)((v - 3.70f) * 200.0f);
  if (v >= 3.60f) return 10 + (int)((v - 3.60f) * 150.0f);
  return (int)((v - 3.30f) * 33.3f);
}

void updateBattery() {
  const uint32_t now = millis();
  if ((uint32_t)(now - lastBatteryReadMs) < BATTERY_SAMPLE_INTERVAL_MS) return;
  lastBatteryReadMs = now;

  batterySamples[batterySampleCount++] = (uint16_t)analogRead(BATTERY_ADC);
  if (batterySampleCount < BATTERY_SAMPLE_COUNT) return;

  // Sort 40 samples, then discard the four highest and four lowest.
  for (uint8_t i = 1; i < BATTERY_SAMPLE_COUNT; ++i) {
    uint16_t key = batterySamples[i];
    int j = (int)i - 1;
    while (j >= 0 && batterySamples[j] > key) {
      batterySamples[j + 1] = batterySamples[j];
      --j;
    }
    batterySamples[j + 1] = key;
  }

  uint32_t sum = 0;
  for (uint8_t i = BATTERY_TRIM_COUNT;
       i < BATTERY_SAMPLE_COUNT - BATTERY_TRIM_COUNT; ++i) {
    sum += batterySamples[i];
  }
  const float trimmedRaw = sum / (float)(BATTERY_SAMPLE_COUNT -
                                         2 * BATTERY_TRIM_COUNT);
  batterySampleCount = 0;

  // No battery: show disconnected and never trigger low-voltage protection.
  if (trimmedRaw < 80.0f) {
    batteryPresent = false;
    batteryVoltage = 0.0f;
    batteryPercent = -1;
    batteryCriticalHandled = false;
    batteryFilteredInitialized = false;
    return;
  }

  if (!batteryFilteredInitialized) {
    batteryFilteredRaw = trimmedRaw;
    batteryFilteredInitialized = true;
  } else {
    batteryFilteredRaw = batteryFilteredRaw * 0.90f + trimmedRaw * 0.10f;
  }

  batteryPresent = true;
  batteryVoltage = batteryFilteredRaw * BATTERY_ADC_SCALE;
  batteryPercent = constrain(batteryPercentFromVoltage(batteryVoltage), 0, 100);

  if (batteryVoltage <= BATTERY_CRITICAL_V && !batteryCriticalHandled) {
    batteryCriticalHandled = true;
    if (playing) pausePlaybackExact();
    Serial.println(F("[BATTERY] Critical voltage: playback paused."));
  } else if (batteryVoltage > BATTERY_CRITICAL_V + 0.12f) {
    batteryCriticalHandled = false;
  }

  if (batteryVoltage <= BATTERY_LOW_V &&
      (uint32_t)(now - lastLowBatteryWarningMs) > 60000UL) {
    lastLowBatteryWarningMs = now;
    Serial.println(F("[BATTERY] Low battery warning."));
  }
}

bool readButtonPressed(ButtonState &b) {
  int v = digitalRead(b.pin);
  return b.activeHigh ? (v == HIGH) : (v == LOW);
}

// AudioOutputI2SNoDAC sends the audio signal on RX/GPIO3. This firmware
// re-applies D4/GPIO2 and D8/GPIO15 input modes after audio initialization.
// Verify on the actual ESP8266Audio library version and hardware that these
// pins remain stable as button inputs while audio is playing.
void restoreSharedButtonInputs() {
  pinMode(BTN_NEXT, INPUT_PULLUP); // D4/GPIO2: pressed = LOW
  pinMode(BTN_VOL_UP, INPUT);      // D8/GPIO15: board pull-down; pressed = HIGH

  // Synchronize debounce state so reconfiguring the pins cannot create
  // a fake button press or click.
  uint32_t now = millis();
  buttons[3].lastRawPressed = readButtonPressed(buttons[3]);
  buttons[3].stablePressed = buttons[3].lastRawPressed;
  buttons[3].changedAt = now;
  buttons[3].clickPending = false;
  buttons[3].secondClickCandidate = false;
  buttons[3].longHandled = false;

  buttons[4].lastRawPressed = readButtonPressed(buttons[4]);
  buttons[4].stablePressed = buttons[4].lastRawPressed;
  buttons[4].changedAt = now;
  buttons[4].clickPending = false;
  buttons[4].secondClickCandidate = false;
  buttons[4].longHandled = false;
}

void onButtonSingle(int idx) {
  switch (idx) {
    case 0: // Play/Pause
      if (playing) pausePlaybackExact();
      else resumePlaybackExact();
      break;
    case 1: // Previous
      playPreviousTrack();
      break;
    case 2: // Volume -
      setDigitalVolume((int)(currentGain * 100.0f + 0.5f) - 5);
      break;
    case 3: // Next
      playNextTrack();
      break;
    case 4: // Volume +
      setDigitalVolume((int)(currentGain * 100.0f + 0.5f) + 5);
      break;
  }
}

void onButtonDouble(int idx) {
  if (idx == 0) {
    if (savedResumeTrack >= 0 && savedResumeTrack < trackCount)
      playTrack(savedResumeTrack, savedResumePosition);
  } else if (idx == 1) {
    if (currentTrack >= 0) {
      uint32_t target = trackElapsedSec > 5 ? trackElapsedSec - 5 : 0;
      if (playing) playTrack(currentTrack, target); else trackElapsedSec = target;
    }
  } else if (idx == 3) {
    if (currentTrack >= 0) {
      uint32_t target = trackElapsedSec + 5;
      if (target >= trackDurations[currentTrack]) playNextTrack();
      else if (playing) playTrack(currentTrack, target);
      else trackElapsedSec = target;
    }
  }
}

void runButtonCombo(int a, int b) {
  // Indices: 0 Play/Pause, 1 Previous, 2 Volume-, 3 Next, 4 Volume+.
  if ((a == 0 && b == 3) || (a == 3 && b == 0)) {
    shuffleEnabled = !shuffleEnabled;
    shuffleBagReady = false;
    if (shuffleEnabled && trackCount > 0) buildShuffleBag();
    Serial.println(shuffleEnabled ? F("[BUTTON] Shuffle ON") : F("[BUTTON] Shuffle OFF"));
  } else if ((a == 0 && b == 1) || (a == 1 && b == 0)) {
    loopMode = (LoopMode)(((int)loopMode + 1) % 3);
    Serial.print(F("[BUTTON] Loop mode: "));
    Serial.println(loopMode == LOOP_OFF ? F("OFF") :
                   loopMode == LOOP_ALL ? F("ALL") : F("ONE"));
  } else if ((a == 2 && b == 4) || (a == 4 && b == 2)) {
    if (muted || currentGain <= 0.001f) {
      int restore = savedVolumeBeforeMute;
      if (restore <= 0) restore = 50;
      setDigitalVolume(restore);
    } else {
      savedVolumeBeforeMute = (uint8_t)constrain(
          (int)(currentGain * 100.0f + 0.5f), 1, 100);
      setDigitalVolume(0);
    }
    Serial.println(muted ? F("[BUTTON] Muted") : F("[BUTTON] Unmuted"));
  } else if ((a == 1 && b == 3) || (a == 3 && b == 1)) {
    if (currentTrack >= 0 && currentTrack < trackCount) playTrack(currentTrack, 0);
  } else if ((a == 1 && b == 4) || (a == 4 && b == 1)) {
    if (trackCount > 0) {
      int chosen = trackCount > 1 ? random(0, trackCount) : 0;
      if (trackCount > 1 && chosen == currentTrack)
        chosen = (chosen + 1 + random(0, trackCount - 1)) % trackCount;
      playTrack(chosen);
    }
  } else if ((a == 2 && b == 3) || (a == 3 && b == 2)) {
    if (trackCount > 0) playTrack(0);
  }
}

void updateButtons() {
  const uint32_t now = millis();

  // Phase 1: debounce every button before dispatching any single-button action.
  for (int i = 0; i < 5; ++i) {
    ButtonState &b = buttons[i];
    const bool raw = readButtonPressed(b);
    if (raw != b.lastRawPressed) {
      b.lastRawPressed = raw;
      b.changedAt = now;
    }
    if ((uint32_t)(now - b.changedAt) >= BUTTON_DEBOUNCE_MS &&
        raw != b.stablePressed) {
      b.stablePressed = raw;
      if (raw) {
        b.pressedAt = now;
        b.longHandled = false;
        const bool supportsDouble = (i == 0 || i == 1 || i == 3);
        b.secondClickCandidate = supportsDouble && b.clickPending &&
            (uint32_t)(now - b.lastClickAt) <= DOUBLE_CLICK_MS;
        if (b.clickPending && !b.secondClickCandidate) {
          b.clickPending = false;
          onButtonSingle(i);
        }
        if (i == 2) lastVolumeRepeatMs[0] = now;
        if (i == 4) lastVolumeRepeatMs[1] = now;
      }
    }
  }

  // Keep a detected chord suppressed until both buttons are released.
  if (comboLatched && !buttons[comboButtonA].stablePressed &&
      !buttons[comboButtonB].stablePressed) {
    comboLatched = false;
    comboButtonA = comboButtonB = -1;
  }

  // Detect the six requested chords; button press edges must be within 250 ms.
  if (!comboLatched) {
    static const uint8_t pairs[6][2] = {
      {0, 3}, {0, 1}, {2, 4}, {1, 3}, {1, 4}, {2, 3}
    };
    for (uint8_t c = 0; c < 6; ++c) {
      int a = pairs[c][0], b = pairs[c][1];
      if (buttons[a].stablePressed && buttons[b].stablePressed) {
        uint32_t ta = buttons[a].pressedAt, tb = buttons[b].pressedAt;
        uint32_t delta = ta > tb ? ta - tb : tb - ta;
        if (delta <= 250UL) {
          comboLatched = true;
          comboButtonA = a;
          comboButtonB = b;
          for (int k = 0; k < 5; ++k) {
            if (k == a || k == b) {
              buttons[k].clickPending = false;
              buttons[k].secondClickCandidate = false;
              buttons[k].longHandled = true;
            }
          }
          runButtonCombo(a, b);
          break;
        }
      }
    }
  }

  // Phase 2: existing single, double and hold behaviour for non-chord buttons.
  static bool previousStable[5] = {false, false, false, false, false};
  for (int i = 0; i < 5; ++i) {
    ButtonState &b = buttons[i];
    if (comboLatched && (i == comboButtonA || i == comboButtonB)) {
      b.clickPending = false;
      b.secondClickCandidate = false;
      previousStable[i] = b.stablePressed;
      continue;
    }

    if (b.clickPending && !b.stablePressed &&
        (uint32_t)(now - b.lastClickAt) > DOUBLE_CLICK_MS) {
      b.clickPending = false;
      b.secondClickCandidate = false;
      onButtonSingle(i);
    }

    if (previousStable[i] != b.stablePressed) {
      previousStable[i] = b.stablePressed;
      if (!b.stablePressed) {
        const uint32_t held = now - b.pressedAt;
        if (b.longHandled) {
          b.clickPending = false;
          b.secondClickCandidate = false;
        } else if (b.secondClickCandidate) {
          b.clickPending = false;
          b.secondClickCandidate = false;
          onButtonDouble(i);
        } else if (i == 2 || i == 4) {
          if (held < 600) onButtonSingle(i);
          b.clickPending = false;
          b.secondClickCandidate = false;
        } else {
          b.clickPending = true;
          b.lastClickAt = now;
        }
      }
    }

    if (b.stablePressed && !b.longHandled) {
      const uint32_t held = now - b.pressedAt;
      if ((i == 1 || i == 3) && held >= WIFI_LONG_PRESS_MS) {
        b.clickPending = false;
        b.secondClickCandidate = false;
        if (i == 1) toggleWifiAP(false);
        else toggleWifiAP(true);
        b.longHandled = true;
      } else if ((i == 2 || i == 4) && held >= 600) {
        b.clickPending = false;
        b.secondClickCandidate = false;
        b.longHandled = true;
        lastVolumeRepeatMs[(i == 4) ? 1 : 0] = now;
      }
    }

    if (b.stablePressed && b.longHandled && (i == 2 || i == 4)) {
      const int slot = (i == 4) ? 1 : 0;
      if ((uint32_t)(now - lastVolumeRepeatMs[slot]) >= 180) {
        lastVolumeRepeatMs[slot] = now;
        const int delta = (i == 4) ? 2 : -2;
        const int volume = (int)(currentGain * 100.0f + 0.5f) + delta;
        setDigitalVolume(volume);
      }
    }
  }
}

// -------------------- PROTOTYPES --------------------

bool playTrack(int index, uint32_t startSec);

// -------------------- HELPERS --------------------

uint32_t estimateMp3DurationSec(const char *path) {
  File f = SD.open(path, FILE_READ);
  if (!f) return 180;
  size_t sz = f.size();
  if (sz < 10) {
    f.close();
    return 180;
  }

  uint8_t header[10];
  f.read(header, 10);
  size_t audioOffset = 0;
  if (header[0] == 'I' && header[1] == 'D' && header[2] == '3') {
    audioOffset = ((uint32_t)(header[6] & 0x7F) << 21) |
                  ((uint32_t)(header[7] & 0x7F) << 14) |
                  ((uint32_t)(header[8] & 0x7F) << 7)  |
                   (uint32_t)(header[9] & 0x7F);
    audioOffset += 10;
  }

  f.seek(audioOffset);
  uint8_t buf[256];
  int bytesRead = f.read(buf, sizeof(buf));
  f.close();

  const uint16_t v1_l3[16] = {0, 32, 40, 48, 56, 64, 80, 96, 112, 128, 160, 192, 224, 256, 320, 0};
  const uint16_t v2_l3[16] = {0, 8, 16, 24, 32, 40, 48, 56, 64, 80, 96, 112, 128, 144, 160, 0};

  uint32_t bitrate = 128000;
  for (int i = 0; i < bytesRead - 3; i++) {
    if (buf[i] == 0xFF && (buf[i + 1] & 0xE0) == 0xE0) {
      uint8_t ver   = (buf[i + 1] >> 3) & 0x03;
      uint8_t layer = (buf[i + 1] >> 1) & 0x03;
      uint8_t idx   = (buf[i + 2] >> 4) & 0x0F;
      if (layer == 1 && idx > 0 && idx < 15) {
        bitrate = (ver == 3 ? v1_l3[idx] : v2_l3[idx]) * 1000UL;
        break;
      }
    }
  }

  size_t audioBytes = (sz > audioOffset) ? (sz - audioOffset) : sz;
  uint32_t est = (uint32_t)(((uint64_t)audioBytes * 8) / bitrate);
  return est > 0 ? est : 1;
}

String jsonEscape(String s) {
  s.replace("\\", "\\\\");
  s.replace("\"", "\\\"");
  s.replace("\n", "");
  s.replace("\r", "");
  return s;
}

// -------------------- TRACK SCANNING --------------------

void scanTracks() {
  trackCount = 0;
  if (!sdReady) return;

  File dir = SD.open("/");
  if (!dir) return;

  File entry = dir.openNextFile();
  while (entry && trackCount < 100) {
    if (!entry.isDirectory()) {
      String name = String(entry.name());
      String lower = name;
      lower.toLowerCase();
      if (lower.endsWith(".mp3")) {
        if (!name.startsWith("/")) name = "/" + name;
        tracks[trackCount] = name;
        trackDurations[trackCount] = estimateMp3DurationSec(name.c_str());
        trackCount++;
      }
    }
    entry.close();
    entry = dir.openNextFile();
  }
  dir.close();
  if (savedResumeTrack >= trackCount) {
    savedResumeTrack = -1;
    savedResumePosition = 0;
  }
  shuffleBagReady = false;
}

// -------------------- AUDIO CONTROL --------------------

void stopPlayback() {
  if (mp3) {
    if (mp3->isRunning()) mp3->stop();
    delete mp3;
    mp3 = nullptr;
  }
  if (audioFile) {
    delete audioFile;
    audioFile = nullptr;
  }
  playing = false;
  trackElapsedSec = 0;
}

bool playTrack(int index, uint32_t startSec) {
  if (!sdReady || index < 0 || index >= trackCount) return false;
  if (currentTrack >= 0 && currentTrack < trackCount && currentTrack != index) {
    saveResumeState();
  }

  stopPlayback();
  currentTrack = index;

  audioFile = new AudioFileSourceSD(tracks[currentTrack].c_str());
  if (!audioFile) return false;

  uint32_t dur = trackDurations[currentTrack];
  if (startSec > 0 && startSec < dur) {
    size_t fileSz = audioFile->getSize();
    size_t offset = (size_t)((uint64_t)fileSz * startSec / dur);
    audioFile->seek(offset, SEEK_SET);
    trackElapsedSec = startSec;
  } else {
    trackElapsedSec = 0;
  }

  mp3 = new AudioGeneratorMP3();
  if (!mp3) {
    delete audioFile;
    audioFile = nullptr;
    return false;
  }

  if (!mp3->begin(audioFile, audioOutput)) {
    delete mp3;
    delete audioFile;
    mp3 = nullptr;
    audioFile = nullptr;
    return false;
  }

  // I2S initialization has now run; restore the NoDAC-reusable clock pins
  // as button inputs before normal loop/button scanning continues.
  restoreSharedButtonInputs();

  playing = true;
  lastTickMs = millis();
  return true;
}

void playNextTrack() {
  if (trackCount == 0) return;
  if (shuffleEnabled && trackCount > 1) {
    if (!shuffleBagReady || shufflePos >= trackCount) buildShuffleBag();
    if (shufflePos < trackCount) {
      int pick = shuffleOrder[shufflePos++];
      if (pick == currentTrack && trackCount > 1) {
        if (shufflePos >= trackCount) buildShuffleBag();
        pick = shuffleOrder[shufflePos++];
      }
      playTrack(pick);
      return;
    }
  }
  int next = currentTrack + 1;
  if (next >= trackCount) {
    if (loopMode == LOOP_ALL) next = 0;
    else { stopPlayback(); saveResumeState(); return; }
  }
  playTrack(next);
}

void playPreviousTrack() {
  if (trackCount == 0) return;
  int previous = currentTrack - 1;
  if (previous < 0) {
    previous = (loopMode == LOOP_ALL) ? trackCount - 1 : 0;
  }
  playTrack(previous);
}

// -------------------- WEB HANDLERS --------------------

void handleRoot() {
  server.send_P(200, "text/html", MAIN_PAGE);
}

void handleState() {
  String song = "";
  uint32_t dur = 180;
  if (currentTrack >= 0 && currentTrack < trackCount) {
    song = tracks[currentTrack];
    song.replace("/", "");
    dur = trackDurations[currentTrack];
  }

  String json = "{";
  json += "\"playing\":";
  json += playing ? "true" : "false";
  json += ",\"index\":" + String(currentTrack);
  json += ",\"song\":\"" + jsonEscape(song) + "\"";
  json += ",\"elapsed\":" + String(trackElapsedSec);
  json += ",\"duration\":" + String(dur);
  json += ",\"volume\":" + String((int)(currentGain * 100));
  json += ",\"shuffle\":";
  json += shuffleEnabled ? "true" : "false";
  json += ",\"loop\":" + String((int)loopMode);
  json += ",\"sdReady\":";
  json += sdReady ? "true" : "false";
  json += ",\"batteryPresent\":";
  json += batteryPresent ? "true" : "false";
  json += ",\"batteryVoltage\":" + String(batteryVoltage, 2);
  json += ",\"batteryPercent\":" + String(batteryPercent);
  json += "}";

  server.send(200, "application/json", json);
}

void handleTracks() {
  String json = "[";
  for (int i = 0; i < trackCount; i++) {
    if (i > 0) json += ",";
    json += "{\"path\":\"" + jsonEscape(tracks[i]) + "\",\"duration\":" + String(trackDurations[i]) + "}";
  }
  json += "]";
  server.send(200, "application/json", json);
}

void handleCommand() {
  String action = server.arg("action");
  if (action == "play") {
    if (currentTrack < 0 && trackCount > 0) resumePlaybackExact();
    else if (!playing && currentTrack >= 0) resumePlaybackExact();
  } else if (action == "stop") {
    saveResumeState();
    stopPlayback();
  } else if (action == "next") {
    playNextTrack();
  } else if (action == "prev") {
    playPreviousTrack();
  }
  server.send(200, "text/plain", "OK");
}

void handlePlay() {
  int index = server.arg("i").toInt();
  if (playTrack(index)) {
    server.send(200, "text/plain", "Playing");
  } else {
    server.send(400, "text/plain", "Could not play track");
  }
}

void handleSeek() {
  uint32_t targetSec = (uint32_t)max(0L, server.arg("t").toInt());
  if (currentTrack >= 0 && currentTrack < trackCount) {
    if (targetSec >= trackDurations[currentTrack]) {
      playNextTrack();
    } else if (playing) {
      playTrack(currentTrack, targetSec);
    } else {
      trackElapsedSec = targetSec;
    }
  }
  server.send(200, "text/plain", "OK");
}

void handleVolume() {
  int v = constrain(server.arg("v").toInt(), 0, 100);
  setDigitalVolume(v);
  server.send(200, "text/plain", "OK");
}

void handleShuffle() {
  shuffleEnabled = server.arg("v").toInt() != 0;
  shuffleBagReady = false;
  server.send(200, "text/plain", "OK");
}

void handleLoop() {
  int v = constrain(server.arg("v").toInt(), 0, 2);
  loopMode = (LoopMode)v;
  server.send(200, "text/plain", "OK");
}

void handleSaveSettings() {
  uint8_t volume = (uint8_t)constrain(server.arg("vol").toInt(), 0, 100);
  bool shuffle = server.arg("shuffle").toInt() != 0;
  uint8_t loop = (uint8_t)constrain(server.arg("loop").toInt(), 0, 2);

  if (!saveSettingsToFlash(volume, shuffle, loop)) {
    server.send(500, "text/plain", "Could not save settings to flash");
    return;
  }

  setDigitalVolume(volume);
  shuffleEnabled = shuffle;
  loopMode = (LoopMode)loop;
  shuffleBagReady = false;
  server.send(200, "text/plain", "Settings saved to flash");
}

void handleDelete() {
  int index = server.arg("i").toInt();
  if (index < 0 || index >= trackCount) {
    server.send(400, "text/plain", "Invalid track");
    return;
  }
  if (currentTrack == index) {
    stopPlayback();
    currentTrack = -1;
  } else if (currentTrack > index) {
    currentTrack--;
  }
  String path = tracks[index];
  if (SD.remove(path.c_str())) {
    scanTracks();
    server.send(200, "text/plain", "Deleted");
  } else {
    server.send(500, "text/plain", "Delete failed");
  }
}

void handleSDInfo() {
  if (!sdReady) {
    server.send(200, "text/plain", "SD mounted: No\nFAT type: None\nCapacity: 0 MB\nMP3 files: 0");
    return;
  }
  String info = "SD mounted: Yes\n";
  info += "FAT type: FAT" + String(sdFatType) + "\n";
  info += "Capacity: " + String((unsigned long)(sdCapacityBytes / 1024 / 1024)) + " MB\n";
  info += "MP3 files: " + String(trackCount);
  server.send(200, "text/plain", info);
}

void handleRecheckSD() {
  stopPlayback();
  currentTrack = -1;
  SD.end();
  delay(50);

  sdReady = SD.begin(SD_CS_PIN, SPI_SPEED);
  if (sdReady) {
    sdFatType = SD.fatType();
    sdCapacityBytes = SD.size64();
    scanTracks();
    server.send(200, "text/plain", "SD mounted (" + String(trackCount) + " tracks)");
  } else {
    sdFatType = 0;
    sdCapacityBytes = 0;
    trackCount = 0;
    server.send(200, "text/plain", "SD card not detected");
  }
}

// -------------------- UPLOAD --------------------

File uploadFile;

void handleUploadData() {
  HTTPUpload &upload = server.upload();

  if (upload.status == UPLOAD_FILE_START) {
    uploadOK = sdReady;
    if (!sdReady) return;
    String filename = upload.filename;
    filename.replace("\\", "/");
    int slash = filename.lastIndexOf('/');
    if (slash >= 0) filename = filename.substring(slash + 1);
    filename.toLowerCase();

    if (!filename.endsWith(".mp3")) {
      uploadOK = false;
      return;
    }

    String path = "/" + filename;
    if (SD.exists(path.c_str())) SD.remove(path.c_str());
    uploadFile = SD.open(path.c_str(), FILE_WRITE);
    uploadOK = (bool)uploadFile;
  } else if (upload.status == UPLOAD_FILE_WRITE) {
    if (uploadFile) {
      if (uploadFile.write(upload.buf, upload.currentSize) != upload.currentSize) {
        uploadOK = false;
      }
    }
  } else if (upload.status == UPLOAD_FILE_END) {
    if (uploadFile) uploadFile.close();
  } else if (upload.status == UPLOAD_FILE_ABORTED) {
    if (uploadFile) uploadFile.close();
    uploadOK = false;
  }
}

void handleUploadResult() {
  if (uploadOK) {
    if (uploadFile) uploadFile.close();
    scanTracks();
    shuffleBagReady = false;
    server.send(200, "text/plain", "Upload complete");
  } else {
    if (uploadFile) uploadFile.close();
    server.send(500, "text/plain", "Upload failed: check SD card, filename and free space");
  }
}

// -------------------- SETUP & LOOP --------------------

void setup() {
  // Keep the Wi-Fi radio disabled from the start of setup.
  // The AP is enabled later only by the configured long-press action.
  WiFi.persistent(false);
  WiFi.mode(WIFI_OFF);

  Serial.begin(115200, SERIAL_8N1, SERIAL_TX_ONLY);
  delay(500);
  randomSeed(micros());

  loadSavedSettings();
  loadResumeState();

  // ================================================================
  // PHYSICAL BUTTON CONNECTIONS (NodeMCU ESP8266)
  // Each pushbutton connects the listed GPIO pin to the listed rail:
  //   PLAY / PAUSE : D1 (GPIO5)  <-> GND  [INPUT_PULLUP, active LOW]
  //   PREVIOUS     : D0 (GPIO16) <-> 3V3  [INPUT_PULLDOWN_16, active HIGH]
  //   VOLUME -     : D3 (GPIO0)  <-> GND  [INPUT_PULLUP, active LOW]
  //   NEXT         : D4 (GPIO2)  <-> GND  [INPUT_PULLUP, active LOW]
  //   VOLUME +     : D8 (GPIO15) <-> 3V3  [INPUT, board pull-down, active HIGH]
  //
  // BOOT SAFETY:
  //   D3/GPIO0 and D4/GPIO2 must be HIGH during reset/boot.
  //   D8/GPIO15 must be LOW during reset/boot.
  //   Do not hold these buttons while powering on or resetting.
  //   D0/GPIO16 uses INPUT_PULLDOWN_16; it does NOT have a normal pull-up.
  //
  // AUDIO:
  //   PAM8403 input is connected to RX/GPIO3 for AudioOutputI2SNoDAC.
  //   D4/D8 are configured as button inputs again after audio initialization.
  // ================================================================
  pinMode(BTN_PLAY, INPUT_PULLUP);
  pinMode(BTN_PREV, INPUT_PULLDOWN_16);
  pinMode(BTN_VOL_DOWN, INPUT_PULLUP);
  pinMode(BTN_NEXT, INPUT_PULLUP);
  pinMode(BTN_VOL_UP, INPUT); // GPIO15 has the NodeMCU board pull-down.
  for (int i = 0; i < 5; ++i) {
    buttons[i].lastRawPressed = readButtonPressed(buttons[i]);
    buttons[i].stablePressed = buttons[i].lastRawPressed;
    buttons[i].changedAt = millis();
  }

  pinMode(SD_CS_PIN, OUTPUT);
  digitalWrite(SD_CS_PIN, HIGH);
  SPI.begin();

  sdReady = SD.begin(SD_CS_PIN, SPI_SPEED);
  if (sdReady) {
    sdFatType = SD.fatType();
    sdCapacityBytes = SD.size64();
    scanTracks();
  }

  audioOutput = new AudioOutputI2SNoDAC();
  audioOutput->SetOversampling(32);
  audioOutput->SetGain(currentGain);

  // Restore D4 and D8 as button inputs after creating the NoDAC audio output.
  restoreSharedButtonInputs();

  // Register web routes, but leave Wi-Fi disabled at boot.
  server.on("/", HTTP_GET, handleRoot);
  server.on("/state", HTTP_GET, handleState);
  server.on("/tracks", HTTP_GET, handleTracks);
  server.on("/cmd", HTTP_GET, handleCommand);
  server.on("/play", HTTP_GET, handlePlay);
  server.on("/seek", HTTP_GET, handleSeek);
  server.on("/volume", HTTP_GET, handleVolume);
  server.on("/shuffle", HTTP_GET, handleShuffle);
  server.on("/loop", HTTP_GET, handleLoop);
  server.on("/saveSettings", HTTP_GET, handleSaveSettings);
  server.on("/delete", HTTP_GET, handleDelete);
  server.on("/sdinfo", HTTP_GET, handleSDInfo);
  server.on("/recheck", HTTP_GET, handleRecheckSD);
  server.on("/upload", HTTP_POST, handleUploadResult, handleUploadData);

  updateBattery();

  // If shuffle is enabled, make a shuffled first selection at boot.
  if (sdReady && trackCount > 0 && shuffleEnabled) {
    buildShuffleBag();
    playNextTrack();
  } else if (sdReady && savedResumeTrack >= 0 &&
             savedResumeTrack < trackCount) {
    currentTrack = savedResumeTrack;
    trackElapsedSec = min(savedResumePosition, trackDurations[currentTrack]);
  }
}

void loop() {
  if (WiFi.getMode() == WIFI_AP) server.handleClient();
  updateButtons();
  updateBattery();

  if (playing && mp3 && audioFile) {
    uint32_t now = millis();
    if (now - lastTickMs >= 500) {
      lastTickMs = now;
      size_t fileSz = audioFile->getSize();
      if (fileSz > 0 && currentTrack >= 0) {
        trackElapsedSec = (uint32_t)(((uint64_t)audioFile->getPos() * trackDurations[currentTrack]) / fileSz);
      }
    }

    if (!mp3->loop()) {
      trackElapsedSec = 0;
      saveResumeState();
      stopPlayback();

      // If decoding stopped because the SD card was removed or became
      // unreadable, mark it unavailable and do not auto-advance/restart.
      bool cardStillPresent = SD.begin(SD_CS_PIN, SPI_SPEED);
      if (!cardStillPresent) {
        sdReady = false;
        sdFatType = 0;
        sdCapacityBytes = 0;
        trackCount = 0;
        currentTrack = -1;
      } else if (loopMode == LOOP_ONE) {
        if (currentTrack >= 0) playTrack(currentTrack);
      } else if (shuffleEnabled && shufflePos < trackCount) {
        playNextTrack(); // Finish this shuffled bag before stopping.
      } else if (loopMode == LOOP_ALL) {
        playNextTrack();
      }
    }
  }

  yield();
}
        
