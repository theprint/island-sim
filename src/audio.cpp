// Tiny synth on the CYD speaker (GPIO26 = DAC2, via the onboard amp) using I2S built-in DAC mode
#include <Arduino.h>
#include <math.h>
#include <driver/i2s.h>
#include <driver/dac.h>
#include "game.h"

#define SR 32000
#define NV 8
#define BUF_FRAMES 256

struct Voice {
  float phase, inc, slide, amp, env, decay, attack, lp, lpk;
  int32_t delay;
  uint8_t wave, on, attacking;
};

static Voice voices[NV];
static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
static float master = 0.5f;
static volatile bool rainOn = false;
static float sine[256];
static bool ready = false;
static uint32_t noiseState = 22222;

enum { WV_SINE, WV_TRI, WV_SOFTSQ, WV_NOISE };

static inline float noise() {
  noiseState ^= noiseState << 13; noiseState ^= noiseState >> 17; noiseState ^= noiseState << 5;
  return (int32_t)noiseState / 2147483648.0f;
}

// freq Hz, dur seconds (decay time constant), vol 0..1, delay seconds
static void note(float freq, float dur, float vol, int wave, float delay, float slideHzPerSec = 0, float lpk = 0.2f) {
  portENTER_CRITICAL(&mux);
  int best = 0; float lowest = 10;
  for (int i = 0; i < NV; i++) {
    if (!voices[i].on) { best = i; lowest = -1; break; }
    if (voices[i].env * voices[i].amp < lowest) { lowest = voices[i].env * voices[i].amp; best = i; }
  }
  Voice& v = voices[best];
  v.phase = 0;
  v.inc = freq * 256.0f / SR;
  v.slide = slideHzPerSec * 256.0f / SR / SR;
  v.amp = vol;
  v.env = 0;
  v.attack = 1.0f / (0.004f * SR);
  v.attacking = 1;
  v.decay = expf(-1.0f / (dur * SR));
  v.delay = (int32_t)(delay * SR);
  v.wave = wave;
  v.lp = 0; v.lpk = lpk;
  v.on = 1;
  portEXIT_CRITICAL(&mux);
}

static float N(int semis) { return 440.0f * powf(2.0f, semis / 12.0f); }  // semitones from A4

void sfx(int id) {
  if (!ready || master <= 0) return;
  switch (id) {
    case SFX_TAP: note(1800, 0.015f, 0.25f, WV_SINE, 0); break;
    case SFX_MENU: note(N(7), 0.03f, 0.3f, WV_TRI, 0); note(N(12), 0.04f, 0.25f, WV_TRI, 0.035f); break;
    case SFX_BIRTH: note(N(19), 0.12f, 0.35f, WV_SINE, 0); note(N(24), 0.25f, 0.35f, WV_SINE, 0.12f); break;
    case SFX_DEATH: note(N(-12), 0.5f, 0.45f, WV_SINE, 0); note(N(-17), 0.8f, 0.35f, WV_SINE, 0.25f); break;
    case SFX_TRADE: note(N(14), 0.05f, 0.35f, WV_TRI, 0); note(N(19), 0.18f, 0.35f, WV_TRI, 0.07f); break;
    case SFX_ERA:
      note(N(3), 0.25f, 0.4f, WV_SOFTSQ, 0); note(N(7), 0.25f, 0.4f, WV_SOFTSQ, 0.15f);
      note(N(10), 0.25f, 0.4f, WV_SOFTSQ, 0.30f); note(N(15), 0.6f, 0.45f, WV_SOFTSQ, 0.45f);
      break;
    case SFX_PLAGUE:
      note(N(-7), 0.5f, 0.4f, WV_TRI, 0); note(N(-10), 0.5f, 0.4f, WV_TRI, 0.3f); note(N(-14), 0.9f, 0.45f, WV_TRI, 0.6f);
      break;
    case SFX_TRIBE:
      note(N(-2), 0.2f, 0.35f, WV_TRI, 0); note(N(2), 0.2f, 0.35f, WV_TRI, 0.12f);
      note(N(5), 0.2f, 0.35f, WV_TRI, 0.24f); note(N(10), 0.5f, 0.4f, WV_TRI, 0.36f);
      break;
    case SFX_THUNDER: note(80, 0.9f, 0.9f, WV_NOISE, 0, 0, 0.06f); note(60, 1.5f, 0.6f, WV_NOISE, 0.15f, 0, 0.03f); break;
    case SFX_BLESS:
      for (int i = 0; i < 5; i++) note(N(15 + i * 4), 0.2f, 0.25f, WV_SINE, i * 0.06f);
      break;
    case SFX_HEAL: note(N(3), 0.4f, 0.3f, WV_SINE, 0, 300); note(N(10), 0.5f, 0.25f, WV_SINE, 0.1f, 300); break;
    case SFX_CHOP: note(320, 0.03f, 0.5f, WV_TRI, 0); note(0, 0.02f, 0.3f, WV_NOISE, 0, 0, 0.5f); break;
    case SFX_MINE: note(900, 0.02f, 0.4f, WV_TRI, 0); note(0, 0.03f, 0.3f, WV_NOISE, 0, 0, 0.7f); break;
    case SFX_BUILD: note(500, 0.025f, 0.4f, WV_TRI, 0); note(500, 0.025f, 0.35f, WV_TRI, 0.12f); break;
    case SFX_SPLASH: note(0, 0.08f, 0.25f, WV_NOISE, 0, 0, 0.35f); break;
    case SFX_BIRD: {
      int n = 2 + (esp_random() % 3);
      float base = 2600 + esp_random() % 1200;
      for (int i = 0; i < n; i++) note(base, 0.05f, 0.28f, WV_SINE, i * 0.11f, 9000);
      break;
    }
    case SFX_CRICKET:
      for (int i = 0; i < 3; i++) note(4400, 0.015f, 0.18f, WV_SINE, i * 0.05f);
      break;
    case SFX_FIRE: note(0, 0.02f, 0.2f, WV_NOISE, 0, 0, 0.6f); break;
  }
}

void audioSetRain(bool on) { rainOn = on; }

void audioSetVolume(int level) {
  // The DAC is only 8-bit, so volume must stay in a range with enough steps to sound clean;
  // the peak is also capped (see audioTask) so the amp can't brown out a weak USB supply.
  // The CYD amp has a lot of fixed gain and the DAC is 8-bit: below ~0.07 the sound turns grainy.
  // For a quieter speaker, add a series resistor (see README) and use Med/High.
  static const float vols[5] = {0, 0.07f, 0.11f, 0.2f, 0.35f};
  master = vols[iclamp(level, 0, 4)];
}

static void audioTask(void*) {
  static uint16_t buf[BUF_FRAMES * 2];
  float err = 0;  // 1st-order noise-shaping error feedback
  float bias = 0;  // DAC idle level, ramped slowly to avoid a pop and a current surge in the amp
  const float biasStep = 128.0f / (SR * 0.8f);
  for (;;) {
    float target = master > 0 ? 128.0f : 0.0f;
    portENTER_CRITICAL(&mux);
    for (int n = 0; n < BUF_FRAMES; n++) {
      float s = 0;
      for (int i = 0; i < NV; i++) {
        Voice& v = voices[i];
        if (!v.on) continue;
        if (v.delay > 0) { v.delay--; continue; }
        if (v.attacking) { v.env += v.attack; if (v.env >= 1) { v.env = 1; v.attacking = 0; } }
        else { v.env *= v.decay; if (v.env < 0.002f) { v.on = 0; continue; } }
        float x;
        uint8_t ph = (uint8_t)v.phase;
        switch (v.wave) {
          case WV_SINE: x = sine[ph]; break;
          case WV_TRI: { float p = v.phase / 256.0f; x = p < 0.5f ? 4 * p - 1 : 3 - 4 * p; break; }
          case WV_SOFTSQ: x = sine[ph] + 0.33f * sine[(uint8_t)(ph * 3)]; break;
          default: v.lp += v.lpk * (noise() - v.lp); x = v.lp * 2.5f; break;
        }
        s += x * v.env * v.amp;
        v.phase += v.inc;
        if (v.phase >= 256) v.phase -= 256;
        v.inc += v.slide;
        if (v.inc < 0) v.inc = 0;
      }
      if (bias < target) bias = bias + biasStep > target ? target : bias + biasStep;
      else if (bias > target) bias = bias - biasStep < target ? target : bias - biasStep;
      float lim = bias < 46.0f ? bias : 46.0f;  // never swing below 0 V, and cap the peak current
      float y = s * master * 110.0f;
      if (y > lim) y = lim; else if (y < -lim) y = -lim;
      // gentle 1st-order noise shaping: pushes the 8-bit rounding error towards 16 kHz
      float want = bias + y + err;
      int q = (int)floorf(want + 0.5f);
      q = iclamp(q, 0, 255);
      err = want - q;
      if (err > 1.0f) err = 1.0f; else if (err < -1.0f) err = -1.0f;
      uint16_t val = (uint16_t)(q << 8);
      buf[n * 2] = val; buf[n * 2 + 1] = val;
    }
    portEXIT_CRITICAL(&mux);
    size_t written;
    i2s_write(I2S_NUM_0, buf, sizeof(buf), &written, portMAX_DELAY);
  }
}

void audioInit() {
  for (int i = 0; i < 256; i++) sine[i] = sinf(i * 2 * 3.14159265f / 256);
  i2s_config_t cfg = {};
  cfg.mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_TX | I2S_MODE_DAC_BUILT_IN);
  cfg.sample_rate = SR;
  cfg.bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT;
  cfg.channel_format = I2S_CHANNEL_FMT_RIGHT_LEFT;
  cfg.communication_format = I2S_COMM_FORMAT_STAND_MSB;
  cfg.intr_alloc_flags = 0;
  cfg.dma_buf_count = 4;
  cfg.dma_buf_len = BUF_FRAMES;
  cfg.use_apll = false;
  if (i2s_driver_install(I2S_NUM_0, &cfg, 0, nullptr) != ESP_OK) { Serial.println("audio: i2s install failed"); return; }
  i2s_set_pin(I2S_NUM_0, nullptr);
  i2s_set_dac_mode(I2S_DAC_CHANNEL_LEFT_EN);  // GPIO26
  // i2s_set_pin(NULL) enabled BOTH DACs; DAC1 is GPIO25 = the touch controller's clock on the CYD. Turn it off.
  dac_output_disable(DAC_CHANNEL_1);
  ready = true;
  xTaskCreatePinnedToCore(audioTask, "audio", 3072, nullptr, 3, nullptr, 0);
}
