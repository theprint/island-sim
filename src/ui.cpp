// Touch UI, camera, screens, auto-tour
#include <Arduino.h>
#include <stdio.h>
#include <math.h>
#include "render.h"

float g_camX = 0, g_camY = 0;
int g_zoom = 2;
int g_follow = -1;

void applyBrightness(int level);
void requestNewWorld();
extern bool g_saveRequested;

enum Screen { SC_WORLD, SC_MENU, SC_MAP, SC_TRIBES, SC_LOG, SC_GOD, SC_TRIBE, SC_HISTORY };
static int histScroll = 0, histScroll0 = 0, milesTop = 0;  // History screen: milestone list scroll (rows)
static int screen = SC_WORLD;
static int detailTribe = 0;
static int detailScroll = 0;  // tribe detail page scroll offset (px)
static void detailScrollBy(int base, int dy);
static int panelTribe = -1;           // tribe info panel (-1 none)
static int godTarget = -1;            // armed god power
static char toast[56];
static uint32_t toastUntil = 0;
static int toastX = -1, toastY = -1;
static uint32_t lastInput = 0;
static bool touring = false;
static uint32_t tourNext = 0;
static float camTX = -1, camTY = -1;  // camera target centre (world px), -1 none
static uint32_t followDeadAt = 0;
static uint32_t confirmNewUntil = 0;
static uint32_t tourSeed = 1;

static const uint16_t C_TEXT = RGB565(236, 236, 228);
static const uint16_t C_DIM = RGB565(150, 156, 170);
static const uint16_t C_HUD = RGB565(20, 24, 36);
static const uint16_t C_ACCENT = RGB565(255, 214, 90);
static const uint16_t C_BTN = RGB565(40, 48, 70);
static const uint16_t C_BTN2 = RGB565(62, 74, 104);
static const uint16_t C_PANEL = RGB565(14, 16, 26);

static uint32_t urand() { tourSeed = hash32(tourSeed + millis()); return tourSeed; }

static inline int viewW() { return SCREEN_W / g_zoom; }
static inline int viewH() { return VIEW_H / g_zoom; }

static void clampCam() {
  float maxX = MAP_W * TILE - viewW(), maxY = MAP_H * TILE - viewH();
  if (g_camX < 0) g_camX = 0;
  if (g_camY < 0) g_camY = 0;
  if (g_camX > maxX) g_camX = maxX;
  if (g_camY > maxY) g_camY = maxY;
}

static void centreOn(float wx, float wy, bool snap) {
  camTX = wx; camTY = wy;
  if (snap) { g_camX = wx - viewW() / 2.0f; g_camY = wy - viewH() / 2.0f; clampCam(); }
}

// debug: snap the camera to a world tile (serial 'o')
void uiLookAt(int tx, int ty) { centreOn(tx * TILE + TILE / 2, ty * TILE + TILE / 2, true); }

bool tileOnScreen(int tx, int ty) {
  if (screen != SC_WORLD) return false;
  int wx = tx * TILE, wy = ty * TILE;
  return wx >= g_camX - 8 && wx <= g_camX + viewW() && wy >= g_camY - 8 && wy <= g_camY + viewH();
}

bool uiWorldVisible() { return screen == SC_WORLD; }

void uiOnChronicle() {
  int i = (W.chronHead + CHRON_N - 1) % CHRON_N;
  snprintf(toast, sizeof(toast), "%s", W.chron[i].text);
  toastUntil = millis() + 7000;
  toastX = W.chron[i].x; toastY = W.chron[i].y;
  // tour mode likes drama
  if (touring && toastX >= 0 && (urand() % 3) == 0) {
    g_follow = -1;
    centreOn(toastX * TILE + 4, toastY * TILE + 4, false);
    tourNext = millis() + 25000;
  }
}

void uiDebug() {
  Serial.printf("ui: screen %d follow %d panelTribe %d touring %d tour %d idle %lus cam %.0f,%.0f target %.0f,%.0f zoom %d\n",
                screen, g_follow, panelTribe, touring, W.set.tour, (unsigned long)((millis() - lastInput) / 1000), g_camX,
                g_camY, camTX, camTY, g_zoom);
  if (g_follow >= 0) {
    const Villager& v = W.v[g_follow];
    Serial.printf("    followed: alive %d hidden %d state %d at %d,%d\n", v.alive, (v.flags & VF_HIDDEN) ? 1 : 0, v.state, v.x, v.y);
  }
}

void uiToast(const char* msg, uint32_t ms) {
  snprintf(toast, sizeof(toast), "%s", msg);
  toastUntil = millis() + ms;
  toastX = -1;
}

void uiOnVillagerDied(int idx) {
  (void)idx;
  followDeadAt = millis();
}

void uiInit() {
  g_zoom = W.set.zoom == 1 ? 1 : 2;
  // start looking at the first village
  for (int k = 0; k < MAX_TRIBES; k++)
    if (W.t[k].alive) { centreOn(W.t[k].cx * TILE + 4, W.t[k].cy * TILE + 4, true); break; }
  lastInput = millis();
}

// -------------------------------------------------------------------------- following
static void follow(int idx) {
  g_follow = idx;
  followDeadAt = 0;
  panelTribe = -1;
  camTX = camTY = -1;
}

static int pickInteresting() {
  int best = -1, bestScore = -1;
  for (int n = 0; n < 40; n++) {
    int i = urand() % MAX_VILLAGERS;
    const Villager& v = W.v[i];
    if (!v.alive || (v.flags & VF_HIDDEN)) continue;
    int s = urand() % 10;
    switch (v.state) {
      case S_TRADE_GO: case S_TRADE_BACK: s += 25; break;
      case S_MIGRATE: case S_RAID_GO: s += 40; break;
      case S_FESTIVAL: s += 20; break;
      case S_WORK: case S_TOWORK: s += 10; break;
      default: break;
    }
    if (v.flags & VF_SICK) s += 15;
    if (v.job == J_CHILD) s += 5;
    if (s > bestScore) { bestScore = s; best = i; }
  }
  if (best < 0) {  // night: everyone is indoors, so pick a sleeper
    int n = countAlive();
    if (n) {
      int pick = urand() % n;
      for (int i = 0; i < MAX_VILLAGERS; i++)
        if (W.v[i].alive && pick-- == 0) return i;
    }
  }
  return best;
}

static void tourStep(uint32_t now) {
  if (!W.set.tour || screen != SC_WORLD || godTarget >= 0) { touring = false; return; }
  // signed differences: input timestamps can be a few ms newer than 'now' (taken at the start of the frame)
  if ((int32_t)(now - lastInput) < 60000) { touring = false; return; }
  if (!touring) { touring = true; tourNext = now; }
  if (g_follow >= 0 && !W.v[g_follow].alive && followDeadAt && (int32_t)(now - followDeadAt) > 4000) tourNext = now;
  if (g_follow >= 0 && (W.v[g_follow].flags & VF_HIDDEN) && !isNight()) tourNext = imin(tourNext, now + 3000);
  if ((int32_t)(now - tourNext) < 0) return;
  uint32_t r = urand() % 100;
  if (isNight()) r = 60 + r % 40;  // at night, look at the sleeping villages
  if (r < 55) {
    int i = pickInteresting();
    if (i >= 0) follow(i);
  } else {
    g_follow = -1;
    int alive[MAX_TRIBES], n = 0;
    for (int k = 0; k < MAX_TRIBES; k++) if (W.t[k].alive) alive[n++] = k;
    if (n) {
      int k = alive[urand() % n];
      centreOn(W.t[k].cx * TILE + 4 + (int)(urand() % 40) - 20, W.t[k].cy * TILE + 4 + (int)(urand() % 30) - 15, false);
    }
  }
  tourNext = now + 30000 + urand() % 25000;
}

// -------------------------------------------------------------------------- per-frame update
void uiUpdate(uint32_t now) {
  tourStep(now);
  if (g_follow >= 0) {
    const Villager& v = W.v[g_follow];
    if (!v.alive && followDeadAt && (int32_t)(now - followDeadAt) > 5000) { g_follow = -1; }
    else if (v.alive || followDeadAt) {
      int wx = v.x * TILE + ((int)v.nx - (int)v.x) * v.sub * TILE / 256 + 4;
      int wy = v.y * TILE + ((int)v.ny - (int)v.y) * v.sub * TILE / 256 + 4;
      float tx = wx - viewW() / 2.0f, ty = wy - viewH() / 2.0f + (g_zoom == 2 ? 8 : 12);
      g_camX += (tx - g_camX) * 0.15f; g_camY += (ty - g_camY) * 0.15f;
    }
  } else if (camTX >= 0) {
    float tx = camTX - viewW() / 2.0f, ty = camTY - viewH() / 2.0f;
    float k = touring ? 0.025f : 0.2f;
    g_camX += (tx - g_camX) * k; g_camY += (ty - g_camY) * k;
    if (fabsf(tx - g_camX) < 0.5f && fabsf(ty - g_camY) < 0.5f) camTX = camTY = -1;
  }
  clampCam();
}

// -------------------------------------------------------------------------- input
static bool inRect(int x, int y, int rx, int ry, int rw, int rh) { return x >= rx && y >= ry && x < rx + rw && y < ry + rh; }

static void setZoom(int z, int sx, int sy) {
  float wx = g_camX + sx / (float)g_zoom, wy = g_camY + (sy - HUD_H) / (float)g_zoom;
  g_zoom = z;
  W.set.zoom = z;
  g_camX = wx - sx / (float)g_zoom; g_camY = wy - (sy - HUD_H) / (float)g_zoom;
  clampCam();
}

static void worldPick(int sx, int sy) {
  float wx = g_camX + sx / (float)g_zoom, wy = g_camY + (sy - HUD_H) / (float)g_zoom;
  int best = -1; float bd = g_zoom == 2 ? 7 : 6;
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    const Villager& v = W.v[i];
    if (!v.alive || (v.flags & VF_HIDDEN)) continue;
    float vx = v.x * TILE + ((int)v.nx - (int)v.x) * v.sub * TILE / 256.0f + 4;
    float vy = v.y * TILE + ((int)v.ny - (int)v.y) * v.sub * TILE / 256.0f + 4;
    float d = fabsf(vx - wx) + fabsf(vy - wy);
    if (d < bd) { bd = d; best = i; }
  }
  if (best >= 0) { follow(best); sfx(SFX_TAP); return; }
  int tx = (int)wx / TILE, ty = (int)wy / TILE;
  if (inMap(tx, ty)) {
    // building tap -> tribe panel; check this tile and the one below (tall sprites)
    for (int dy = 0; dy <= 1; dy++) {
      if (!inMap(tx, ty + dy)) continue;
      const Tile& t = tileAt(tx, ty + dy);
      if (t.bld) {
        const Building& b = W.b[t.bld - 1];
        if (b.tribe < MAX_TRIBES && W.t[b.tribe].alive) { panelTribe = b.tribe; g_follow = -1; sfx(SFX_TAP); return; }
      }
    }
  }
  g_follow = -1;
  panelTribe = -1;
}

static void menuTap(int x, int y);
static void mapTap(int x, int y);
static void tribesTap(int x, int y);
static void logTap(int x, int y);
static void godTap(int x, int y);
static void tribeDetailTap(int x, int y);
static void historyTap(int x, int y);

static void tap(int x, int y) {
  uint32_t now = millis();
  // menu tab (top-right, generous hit box) or the top bar; on other screens the bar / "< Back" corner goes back
  bool menuHit = y < HUD_H + 4 || (screen == SC_WORLD && x >= SCREEN_W - 44 && y < HUD_H + 22) ||
                 (screen != SC_WORLD && x < 70 && y < HUD_H + 12);
  if (menuHit) {
    if (screen == SC_WORLD) { screen = SC_MENU; godTarget = -1; } else screen = SC_WORLD;
    sfx(SFX_MENU);
    return;
  }
  switch (screen) {
    case SC_MENU: menuTap(x, y); return;
    case SC_MAP: mapTap(x, y); return;
    case SC_TRIBES: tribesTap(x, y); return;
    case SC_LOG: logTap(x, y); return;
    case SC_GOD: godTap(x, y); return;
    case SC_TRIBE: tribeDetailTap(x, y); return;
    case SC_HISTORY: historyTap(x, y); return;
    default: break;
  }
  // ---- world
  if (godTarget >= 0) {
    if (inRect(x, y, SCREEN_W - 90, HUD_H, 60, 20)) { godTarget = -1; sfx(SFX_MENU); return; }
    float wx = g_camX + x / (float)g_zoom, wy = g_camY + (y - HUD_H) / (float)g_zoom;
    char msg[48] = "";
    bool ok = godPower(godTarget, (int)wx / TILE, (int)wy / TILE, msg, sizeof(msg));
    snprintf(toast, sizeof(toast), "%s", msg);
    toastUntil = now + 4000; toastX = -1;
    if (ok) godTarget = -1;
    return;
  }
  if (now < toastUntil && inRect(x, y, 0, HUD_H, SCREEN_W - 44, 14) && toastX >= 0) {
    g_follow = -1; panelTribe = -1;
    centreOn(toastX * TILE + 4, toastY * TILE + 4, false);
    toastUntil = 0;
    return;
  }
  if (g_follow >= 0 || panelTribe >= 0) {
    const int ph = g_follow >= 0 ? 48 : 38;  // follow panel / tribe panel height
    if (inRect(x, y, SCREEN_W - 26, SCREEN_H - ph, 26, 22)) { g_follow = -1; panelTribe = -1; sfx(SFX_MENU); return; }
    if (g_follow >= 0 && inRect(x, y, SCREEN_W - 26, SCREEN_H - 24, 26, 24)) {
      // next villager of the same tribe
      int k = W.v[g_follow].tribe;
      for (int n = 1; n <= MAX_VILLAGERS; n++) {
        int i = (g_follow + n) % MAX_VILLAGERS;
        if (W.v[i].alive && W.v[i].tribe == k && !(W.v[i].flags & VF_HIDDEN)) { follow(i); break; }
      }
      sfx(SFX_TAP);
      return;
    }
    if (panelTribe >= 0 && g_follow < 0 && y >= SCREEN_H - 38) { detailTribe = panelTribe; detailScroll = 0; screen = SC_TRIBE; sfx(SFX_MENU); return; }
    if (y >= SCREEN_H - ph) return;
  }
  worldPick(x, y);
}

// gesture state
static bool tDown = false, tDrag = false, tLong = false;
static int tsx, tsy, tlx, tly, tScroll0;
static float tcx, tcy;
static uint32_t tt0;

void uiTouch(bool down, int x, int y) {
  uint32_t now = millis();
  if (down) lastInput = now;
  if (down && !tDown) {
    tDown = true; tDrag = false; tLong = false;
    tsx = tlx = x; tsy = tly = y; tcx = g_camX; tcy = g_camY; tt0 = now; tScroll0 = detailScroll; histScroll0 = histScroll;
    if (touring) { touring = false; }
    return;
  }
  if (down && tDown) {
    tlx = x; tly = y;
    if (!tDrag && (iabs(x - tsx) > 10 || iabs(y - tsy) > 10)) tDrag = true;
    if (tDrag && screen == SC_TRIBE) detailScrollBy(tScroll0, y - tsy);  // scroll the tribe page
    if (tDrag && screen == SC_HISTORY) histScroll = iclamp(histScroll0 - (y - tsy) / 10, 0, imax(0, W.mileCount - 4));
    if (tDrag && screen == SC_WORLD && tsy > HUD_H + 2) {
      g_follow = -1; camTX = camTY = -1;
      g_camX = tcx - (x - tsx) / (float)g_zoom;
      g_camY = tcy - (y - tsy) / (float)g_zoom;
      clampCam();
    }
    if (!tDrag && !tLong && now - tt0 > 700 && screen == SC_WORLD && tsy > HUD_H + 14 && godTarget < 0) {
      tLong = true;
      setZoom(g_zoom == 2 ? 1 : 2, tsx, tsy);
      sfx(SFX_MENU);
    }
    return;
  }
  if (!down && tDown) {
    tDown = false;
    if (!tDrag && !tLong) tap(tsx, tsy);
  }
}

// -------------------------------------------------------------------------- menu
static const char* menuLabel(int i, char* buf) {
  static const char* const snd[] = {"Off", "Quiet", "Low", "Med", "High"};
  static const int br[] = {25, 50, 75, 100};
  switch (i) {
    case 0: return "Island map";
    case 1: return "Tribes";
    case 2: return "Chronicle";
    case 3: return "God powers";
    case 4: return "Follow someone";
    case 5: sprintf(buf, "Auto tour: %s", W.set.tour ? "On" : "Off"); return buf;
    case 6: sprintf(buf, "Speed: x%d", W.set.speed); return buf;
    case 7: return "History";  // (zoom: long-press the map)
    case 8: sprintf(buf, "Sound: %s", snd[W.set.sound % 5]); return buf;
    case 9: sprintf(buf, "Nature: %s", W.set.pad[0] ? "Off" : "On"); return buf;
    case 10: sprintf(buf, "Bright: %d%%", br[W.set.bright & 3]); return buf;
    case 11: return millis() < confirmNewUntil ? "Tap: confirm!" : "New island";
  }
  return "";
}

static void menuTap(int x, int y) {
  int col = x / 106, row = (y - HUD_H - 6) / 54;
  if (col < 0 || col > 2 || row < 0 || row > 3) return;
  int i = row * 3 + col;
  sfx(SFX_MENU);
  switch (i) {
    case 0: screen = SC_MAP; break;
    case 1: screen = SC_TRIBES; break;
    case 2: screen = SC_LOG; break;
    case 3: screen = SC_GOD; break;
    case 4: { int v = pickInteresting(); if (v >= 0) follow(v); screen = SC_WORLD; break; }
    case 5: W.set.tour ^= 1; break;
    case 6: { static const uint8_t sp[] = {1, 2, 4, 8, 16}; int k = 0; while (k < 5 && sp[k] != W.set.speed) k++; W.set.speed = sp[(k + 1) % 5]; break; }
    case 7: screen = SC_HISTORY; histScroll = 0; break;
    case 8: W.set.sound = (W.set.sound + 1) % 5; audioSetVolume(W.set.sound); sfx(SFX_TAP); break;
    case 9: W.set.pad[0] ^= 1; break;
    case 10: W.set.bright = (W.set.bright + 1) & 3; applyBrightness(W.set.bright); break;
    case 11:
      if (millis() < confirmNewUntil) { confirmNewUntil = 0; requestNewWorld(); screen = SC_WORLD; }
      else confirmNewUntil = millis() + 3000;
      break;
  }
}

static void drawMenu(Canvas& c) {
  char buf[32];
  for (int i = 0; i < 12; i++) {
    int col = i % 3, row = i / 3;
    int x = 4 + col * 106, y = HUD_H + 6 + row * 54;
    bool hot = i == 3 || (i == 11 && millis() < confirmNewUntil);
    cvFill(c, x, y, 100, 48, hot ? RGB565(70, 54, 96) : C_BTN);
    cvRect(c, x, y, 100, 48, C_BTN2);
    const char* l = menuLabel(i, buf);
    // split label at ':' into two lines
    const char* colon = strchr(l, ':');
    if (colon) {
      char a[24]; int n = imin((int)(colon - l), 23); memcpy(a, l, n); a[n] = 0;
      cvText(c, x + 50 - textWidth(a) / 2, y + 12, a, C_DIM);
      const char* b = colon + 1; while (*b == ' ') b++;
      cvText(c, x + 50 - textWidth(b) / 2, y + 26, b, C_TEXT);
    } else {
      cvText(c, x + 50 - textWidth(l) / 2, y + 20, l, C_TEXT);
    }
  }
}

// -------------------------------------------------------------------------- map
#define MAP_X0 4
#define MAP_Y0 (HUD_H + 8)
static void drawMap(Canvas& c) {
  // terrain
  for (int sy = imax(c.y0, MAP_Y0); sy < imin(c.y0 + c.h, MAP_Y0 + MAP_H * 2); sy++) {
    int ty = (sy - MAP_Y0) / 2;
    uint16_t* row = c.buf + (sy - c.y0) * SCREEN_W + MAP_X0;
    for (int tx = 0; tx < MAP_W; tx++) {
      uint16_t col = swap16(mapColor(tx, ty));
      row[tx * 2] = col; row[tx * 2 + 1] = col;
    }
  }
  // villagers as dots
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    const Villager& v = W.v[i];
    if (!v.alive || (v.flags & VF_HIDDEN)) continue;
    cvPixel(c, MAP_X0 + v.x * 2, MAP_Y0 + v.y * 2, i == g_follow ? C_ACCENT : RGB565(255, 255, 255));
  }
  // the holy sites: a little gold cross
  for (int d = 0; d < DE_COUNT; d++) {
    if (W.ch.siteX[d] == 255) continue;
    int sx = MAP_X0 + W.ch.siteX[d] * 2, sy = MAP_Y0 + W.ch.siteY[d] * 2;
    uint16_t gc = RGB565(255, 214, 90);
    cvPixel(c, sx, sy - 1, gc); cvPixel(c, sx - 1, sy, gc); cvPixel(c, sx, sy, gc); cvPixel(c, sx + 1, sy, gc);
    cvPixel(c, sx, sy + 1, gc); cvPixel(c, sx, sy + 2, gc);
  }
  // camera rectangle
  int rx = MAP_X0 + (int)g_camX / 4, ry = MAP_Y0 + (int)g_camY / 4;
  cvRect(c, rx, ry, viewW() / 4, viewH() / 4, C_ACCENT);
  // legend
  int y = MAP_Y0;
  cvText(c, 206, y, "Tap to go there", C_DIM); y += 14;
  for (int k = 0; k < MAX_TRIBES; k++) {
    const Tribe& T = W.t[k];
    if (!T.alive) continue;
    cvFill(c, 206, y, 8, 8, tribeColor(k));
    cvText(c, 218, y, T.name, C_TEXT);
    char b[32];
    snprintf(b, sizeof(b), "%s, %d%s", eraName(T.era), T.pop, W.crown == k + 1 ? " Crown" : (T.liege ? " vassal" : ""));
    cvText(c, 218, y + 9, b, C_DIM);
    y += 22;
  }
  char b[40];
  snprintf(b, sizeof(b), "Born %lu", (unsigned long)W.totalBirths); cvText(c, 206, SCREEN_H - 30, b, C_DIM);
  snprintf(b, sizeof(b), "Died %lu", (unsigned long)W.totalDeaths); cvText(c, 206, SCREEN_H - 20, b, C_DIM);
  snprintf(b, sizeof(b), "Trades %lu", (unsigned long)W.totalTrades); cvText(c, 206, SCREEN_H - 10, b, C_DIM);
}

static void mapTap(int x, int y) {
  if (x >= MAP_X0 && x < MAP_X0 + MAP_W * 2 && y >= MAP_Y0 && y < MAP_Y0 + MAP_H * 2) {
    int tx = (x - MAP_X0) / 2, ty = (y - MAP_Y0) / 2;
    g_follow = -1; panelTribe = -1;
    centreOn(tx * TILE + 4, ty * TILE + 4, true);
    screen = SC_WORLD;
    sfx(SFX_TAP);
    return;
  }
  int yy = MAP_Y0 + 14;
  for (int k = 0; k < MAX_TRIBES; k++) {
    if (!W.t[k].alive) continue;
    if (x >= 204 && y >= yy && y < yy + 22) {
      g_follow = -1; panelTribe = k;
      centreOn(W.t[k].cx * TILE + 4, W.t[k].cy * TILE + 4, true);
      screen = SC_WORLD;
      sfx(SFX_TAP);
      return;
    }
    yy += 22;
  }
}

// -------------------------------------------------------------------------- tribes
static void drawTribeStats(Canvas& c, int k, int x, int y, bool compact) {
  const Tribe& T = W.t[k];
  char b[64];
  cvFill(c, x, y, 4, compact ? 30 : 34, tribeColor(k));
  snprintf(b, sizeof(b), "%s", T.name);
  int nx = cvText(c, x + 8, y, b, C_TEXT);
  snprintf(b, sizeof(b), " %s", T.outlaw ? "outlaws" : (T.settled ? eraName(T.era) : "migrating"));
  nx = cvText(c, nx, y, b, C_DIM);
  cvIcon(c, IC_PEOPLE, nx + 6, y, C_TEXT);
  snprintf(b, sizeof(b), "%d/%d", T.pop, T.housing);
  nx = cvText(c, nx + 15, y, b, C_TEXT);
  cvIcon(c, IC_HEART, nx + 6, y, T.happiness >= 60 ? RGB565(120, 220, 120) : (T.happiness >= 40 ? C_ACCENT : RGB565(230, 90, 90)));
  snprintf(b, sizeof(b), "%d%%", T.happiness);
  cvText(c, nx + 15, y, b, C_TEXT);
  // standing in the realm
  if (W.crown == k + 1) cvText(c, SCREEN_W - 40, y, "Crown", C_ACCENT);
  else if (T.liege) {
    cvText(c, SCREEN_W - 50, y, "vassal", C_DIM);
    cvFill(c, SCREEN_W - 12, y, 6, 7, tribeColor(T.liege - 1));
  } else if (vassalCount(k)) cvText(c, SCREEN_W - 28, y, "Lord", RGB565(230, 200, 140));

  int y2 = y + 11;
  int xx = x + 8;
  cvIcon(c, IC_FOOD, xx, y2, C_ACCENT); snprintf(b, sizeof(b), "%d", T.food); xx = cvText(c, xx + 9, y2, b, T.food < T.pop * 2 ? RGB565(240, 110, 100) : C_TEXT);
  cvIcon(c, IC_WOOD, xx + 6, y2, RGB565(190, 130, 80)); snprintf(b, sizeof(b), "%d", T.wood); xx = cvText(c, xx + 15, y2, b, T.cold ? RGB565(240, 110, 100) : C_TEXT);
  cvIcon(c, IC_STONE, xx + 6, y2, RGB565(170, 170, 180)); snprintf(b, sizeof(b), "%d", T.stone); xx = cvText(c, xx + 15, y2, b, C_TEXT);
  if (T.outlaw) snprintf(b, sizeof(b), "  Loot %u  Infamy %d%%%s", T.gold, T.infamy, W.hunted == k + 1 ? "  BOUNTY" : "");
  else snprintf(b, sizeof(b), "  Pelts %d  Gold %u", T.pelts, T.gold);
  cvText(c, xx, y2, b, C_DIM);
  if (T.fireB) cvIcon(c, IC_SUN, SCREEN_W - 22, y2, RGB565(255, 120, 20));
  if (T.outbreak) cvIcon(c, IC_SKULL, SCREEN_W - 12, y2, RGB565(140, 220, 110));

  int y3 = y + 22;
  xx = x + 8;
  bool any = false;
  if (T.outlaw) {  // outlaws have no friends, only marks
    cvText(c, xx, y3, "Wanted by every town on the island", RGB565(230, 120, 100));
    return;
  }
  for (int p = 0; p < MAX_TRIBES; p++) {
    if (p == k || !W.t[p].alive || W.t[p].outlaw) continue;
    any = true;
    int r = W.rel[k][p];
    cvFill(c, xx, y3, 6, 7, tribeColor(p));
    snprintf(b, sizeof(b), "%+d", r);
    uint16_t col = r >= 20 ? RGB565(120, 220, 120) : (r <= -30 ? RGB565(240, 100, 90) : C_DIM);
    xx = cvText(c, xx + 8, y3, b, col) + 8;
  }
  if (!any) cvText(c, xx, y3, "Alone on the island", C_DIM);
  (void)compact;
}

static void drawTribes(Canvas& c) {
  int y = HUD_H + 4;
  int n = 0;
  for (int k = 0; k < MAX_TRIBES; k++) {
    if (!W.t[k].alive) continue;
    drawTribeStats(c, k, 2, y, false);
    y += 37; n++;
  }
  if (!n) cvText(c, 20, 100, "The island is empty...", C_DIM);
}

static void tribesTap(int x, int y) {
  (void)x;
  int yy = HUD_H + 4;
  for (int k = 0; k < MAX_TRIBES; k++) {
    if (!W.t[k].alive) continue;
    if (y >= yy && y < yy + 37) {
      detailTribe = k;
      detailScroll = 0;
      screen = SC_TRIBE;
      sfx(SFX_TAP);
      return;
    }
    yy += 37;
  }
}

// -------------------------------------------------------------------------- tribe detail
// members of the detail tribe: leader first, then oldest to youngest (rebuilt once per frame)
static int memIdx[MAX_VILLAGERS], memN = 0;
static uint32_t memFrame = 0xFFFFFFFF;
static int detailContentH = 0, memberTop = 0;

static void buildMembers() {
  if (memFrame == g_frame) return;
  memFrame = g_frame;
  const Tribe& T = W.t[detailTribe];
  memN = 0;
  if (T.leader && W.v[T.leader - 1].alive && W.v[T.leader - 1].tribe == detailTribe) memIdx[memN++] = T.leader - 1;
  for (int i = 0; i < MAX_VILLAGERS; i++)
    if (W.v[i].alive && W.v[i].tribe == detailTribe && T.leader != i + 1) memIdx[memN++] = i;
  // insertion sort by age, oldest first (leader stays on top)
  for (int a = 2; a < memN; a++) {
    int v = memIdx[a], b = a - 1;
    while (b >= 1 && W.v[memIdx[b]].ageDays < W.v[v].ageDays) { memIdx[b + 1] = memIdx[b]; b--; }
    memIdx[b + 1] = v;
  }
  if (!(T.leader && W.v[T.leader - 1].alive && W.v[T.leader - 1].tribe == detailTribe) && memN > 1) {
    // no leader: sort the whole list
    for (int a = 1; a < memN; a++) {
      int v = memIdx[a], b = a - 1;
      while (b >= 0 && W.v[memIdx[b]].ageDays < W.v[v].ageDays) { memIdx[b + 1] = memIdx[b]; b--; }
      memIdx[b + 1] = v;
    }
  }
}

static void drawTribeDetail(Canvas& c) {
  const int k = detailTribe;
  const Tribe& T = W.t[k];
  if (!T.alive) { cvText(c, 20, 100, "This tribe is no more.", C_DIM); return; }
  buildMembers();
  cvClip(c, 0, HUD_H, SCREEN_W, SCREEN_H);
  char b[64];
  const int top = HUD_H + 4 - detailScroll;
  int y = top;
  cvFill(c, 2, y, 4, 18, tribeColor(k));
  cvTextShadow(c, 10, y + 2, T.name, tribeColor(k), 2);
  snprintf(b, sizeof(b), "%s, %d souls", T.outlaw ? "Outlaw band" : (T.settled ? eraName(T.era) : "Migrating"), T.pop);
  cvText(c, SCREEN_W - textWidth(b) - 4, y + 6, b, C_TEXT);
  y += 22;
  // leader
  if (T.leader && W.v[T.leader - 1].alive) {
    const Villager& L = W.v[T.leader - 1];
    char nm[12]; villagerName(L, nm);
    cvIcon(c, IC_PEOPLE, 4, y, C_ACCENT);
    snprintf(b, sizeof(b), "%s %s%s%s, %d - leads as a %s", rulerTitle(k), nm, houseAlive(L.house - 1) ? " " : "",
             houseAlive(L.house - 1) ? W.houses[L.house - 1].name : "", ageYears(L), traitName(T.trait));
    cvText(c, 14, y, b, C_TEXT);
  } else cvText(c, 14, y, "No leader yet", C_DIM);
  y += 11;
  // the houses of the town: the ruling one first, with how many of its blood live here
  if (!T.outlaw) {
    int dyn = W.dynasty[k] - 1, n = 0;
    uint8_t cnt[MAX_HOUSES] = {0};
    for (int i = 0; i < MAX_VILLAGERS; i++)
      if (W.v[i].alive && W.v[i].tribe == k && W.v[i].house && W.v[i].house <= MAX_HOUSES && cnt[W.v[i].house - 1] < 255)
        cnt[W.v[i].house - 1]++;
    int lx = 14;
    if (houseAlive(dyn)) {
      snprintf(b, sizeof(b), "House %s rules (%d reign%s)", W.houses[dyn].name, W.houses[dyn].rulers,
               W.houses[dyn].rulers == 1 ? "" : "s");
      lx = cvText(c, lx, y, b, RGB565(230, 200, 120));
      n++;
    }
    for (int h = 0; h < MAX_HOUSES; h++) {
      if (h == dyn || !cnt[h] || !houseAlive(h)) continue;
      snprintf(b, sizeof(b), "%s%s %d", n ? ", " : "Houses: ", W.houses[h].name, cnt[h]);
      if (lx + textWidth(b) > SCREEN_W - 8) break;
      lx = cvText(c, lx, y, b, C_DIM);
      n++;
    }
    if (n) y += 11;
  }
  // the realm
  {
    int vc = vassalCount(k);
    if (W.crown == k + 1) {
      snprintf(b, sizeof(b), "Rules the island, with %d vassal%s", vc, vc == 1 ? "" : "s");
      cvText(c, 14, y, b, C_ACCENT);
      y += 11;
    } else if (vc) {
      int x = cvText(c, 14, y, "Vassals:", RGB565(230, 200, 140));
      for (int p = 0; p < MAX_TRIBES; p++)
        if (W.t[p].alive && W.t[p].liege == k + 1) {
          cvFill(c, x + 6, y, 6, 7, tribeColor(p));
          x = cvText(c, x + 14, y, W.t[p].name, C_TEXT);
        }
      y += 11;
    } else if (T.liege) {
      snprintf(b, sizeof(b), "Sworn vassal of %s (pays tribute)", W.t[T.liege - 1].name);
      cvFill(c, 4, y, 6, 7, tribeColor(T.liege - 1));
      cvText(c, 14, y, b, C_DIM);
      y += 11;
    }
  }
  // faith
  cvIcon(c, IC_SUN, 4, y, RGB565(255, 200, 120));
  snprintf(b, sizeof(b), "Worships the %s spirit", deityName(T.deity));
  int x = cvText(c, 14, y, b, C_TEXT);
  cvFill(c, x + 8, y + 2, 60, 4, RGB565(50, 50, 60));
  cvFill(c, x + 8, y + 2, 60 * T.devotion / 100, 4, RGB565(255, 200, 120));
  snprintf(b, sizeof(b), "%d%%", T.devotion);
  cvText(c, x + 72, y, b, C_DIM);
  y += 11;
  if (!T.outlaw && (W.ch.coffers[k] || W.ch.clergy[k] >= 10 || W.ch.holyWar[k])) {  // the church
    int hs = siteHolder(T.deity);
    snprintf(b, sizeof(b), "Church %ug  Clergy %d%%", W.ch.coffers[k], W.ch.clergy[k]);
    int cx = cvText(c, 14, y, b, C_DIM);
    if (W.ch.holyWar[k] && isTown(W.ch.holyWar[k] - 1)) {
      snprintf(b, sizeof(b), "  HOLY WAR on %s", W.t[W.ch.holyWar[k] - 1].name);
      cvText(c, cx, y, b, RGB565(240, 110, 100));
    } else if (zealous(k)) cx = cvText(c, cx, y, "  ZEALOUS", RGB565(255, 170, 80));
    if (!W.ch.holyWar[k] && hs == k) {
      snprintf(b, sizeof(b), "  Holds the %s", siteName(T.deity));
      cx = cvText(c, cx, y, b, RGB565(255, 214, 90));
    }
    if (orderOf(k) >= 0) {
      snprintf(b, sizeof(b), "  %s", orderName(orderOf(k)));
      if (cx + textWidth(b) <= SCREEN_W - 4) cvText(c, cx, y, b, RGB565(200, 170, 120));
    }
    y += 10;
  }
  // (happiness is on the heart in the header)
  snprintf(b, sizeof(b), "Food %d Wood %d Stone %d Pelts %d Iron %d", T.food, T.wood, T.stone, T.pelts, T.iron);
  cvText(c, 14, y, b, C_DIM);
  y += 10;
  if (!T.outlaw) {  // the larder and the diet
    snprintf(b, sizeof(b), "Grain %d Veg %d Apples %d Ale %d Wine %d", T.grain, T.veg, T.fruit, T.ale, T.wine);
    int lx = cvText(c, 14, y, b, C_DIM);
    snprintf(b, sizeof(b), " Diet %d/5", T.variety);
    cvText(c, lx, y, b, T.variety >= 4 ? RGB565(120, 220, 120) : (T.variety <= 2 ? RGB565(240, 110, 100) : C_ACCENT));
    y += 10;
  }
  {
    // the hard parts of town life
    int x = cvText(c, 14, y, "Filth", C_DIM);
    x = cvText(c, x + 4, y, (snprintf(b, sizeof(b), "%d%%", T.filth), b), T.filth >= 50 ? RGB565(190, 160, 80) : C_TEXT);
    x = cvText(c, x + 8, y, "Crime", C_DIM);
    x = cvText(c, x + 4, y, (snprintf(b, sizeof(b), "%d%%", T.crime), b), T.crime >= 50 ? RGB565(240, 110, 100) : C_TEXT);
    snprintf(b, sizeof(b), "  Soldiers %d  Repairs %d", T.soldiers, T.repairs);
    x = cvText(c, x, y, b, C_DIM);
    if (T.cold) cvText(c, x + 6, y, "COLD", RGB565(150, 200, 255));
    else if (T.fireB) cvText(c, x + 6, y, "FIRE", RGB565(255, 120, 20));
  }
  y += 10;
  if (!T.outlaw) {  // city life: clean water, how packed the streets are, and a good night out
    int w = waterOf(k);
    int x = cvText(c, 14, y, "Water", C_DIM);
    x = cvText(c, x + 4, y, (snprintf(b, sizeof(b), "%d%%", w), b), w < 60 ? RGB565(240, 110, 100) : C_TEXT);
    snprintf(b, sizeof(b), "  Crowding %d  Fun %d", densityOf(k), funOf(k));
    x = cvText(c, x, y, b, C_DIM);
    if (goldenAge(k)) cvText(c, x + 6, y, "GOLDEN AGE", RGB565(250, 210, 90));
    y += 10;
  }
  {
    // the law: treasury, how bent it is, and who is behind bars
    int guards = 0, jailors = 0, captives = 0;
    for (int i = 0; i < MAX_VILLAGERS; i++) {
      const Villager& v = W.v[i];
      if (!v.alive) continue;
      if (v.tribe == k && v.job == J_GUARD) guards++;
      if (v.tribe == k && v.job == J_JAILOR) jailors++;
      if ((v.flags & VF_CAPTIVE) && (T.outlaw ? v.aux == k : v.tribe == k)) captives++;
    }
    if (T.outlaw)
      snprintf(b, sizeof(b), "Loot %u Infamy %d%% Hostages %d%s%s", T.gold, T.infamy, captives,
               T.liege && T.liege - 1 < MAX_TRIBES ? " Paid by " : "", T.liege && T.liege - 1 < MAX_TRIBES ? W.t[T.liege - 1].name : "");
    else
      snprintf(b, sizeof(b), "Gold %u Graft %d%% Cells %d/%d Guards %d%s", T.gold, T.corruption, T.prisoners, T.cells, guards,
               captives ? " HOSTAGE" : "");
    int lx = cvText(c, 14, y, b, captives && !T.outlaw ? RGB565(240, 150, 110) : C_DIM);
    if (!T.outlaw && T.infamy >= 10) {  // the town's reputation
      snprintf(b, sizeof(b), " Infamy %d%%", T.infamy);
      cvText(c, lx, y, b, T.infamy >= 50 ? RGB565(240, 90, 80) : RGB565(220, 170, 110));
    }
  }
  y += 14;
  // research
  if (T.researching < TC_COUNT) {
    const TechInfo& ti = techInfo[T.researching];
    snprintf(b, sizeof(b), "Researching %s (%s)", ti.name, fieldName(ti.field));
    x = cvText(c, 4, y, b, C_ACCENT);
    snprintf(b, sizeof(b), "%d/%d", imin(T.research, ti.cost), ti.cost);
    int w = imax(10, SCREEN_W - x - textWidth(b) - 14);
    cvFill(c, x + 6, y + 2, w, 4, RGB565(50, 50, 60));
    cvFill(c, x + 6, y + 2, w * imin(T.research, ti.cost) / ti.cost, 4, C_ACCENT);
    cvText(c, SCREEN_W - textWidth(b) - 2, y, b, C_DIM);
    y += 10;
    snprintf(b, sizeof(b), "  unlocks: %s", ti.unlocks);
    cvText(c, 4, y, b, C_DIM);
  } else cvText(c, 4, y, __builtin_popcount(T.techs) == TC_COUNT ? "All knowledge discovered!" : "Choosing what to study...",
                C_DIM);
  y += 14;
  // discoveries
  snprintf(b, sizeof(b), "Discoveries (%d/%d)", __builtin_popcount(T.techs), TC_COUNT);
  cvText(c, 4, y, b, C_TEXT);
  y += 10;
  int n = 0;
  for (int t = 0; t < TC_COUNT; t++) {
    if (!hasTech(T, t)) continue;
    cvText(c, 10 + (n % 3) * 104, y + (n / 3) * 9, techInfo[t].name, RGB565(140, 210, 255));
    n++;
  }
  if (!n) { cvText(c, 10, y, "none yet", C_DIM); n = 1; }
  y += ((n + 2) / 3) * 9 + 6;
  // members: leader first, then by age
  snprintf(b, sizeof(b), "Members (%d)  - tap to follow", memN);
  cvText(c, 4, y, b, C_TEXT);
  y += 11;
  memberTop = y + detailScroll;  // in content coordinates
  for (int m = 0; m < memN; m++, y += 10) {
    if (y + 10 < HUD_H || y >= SCREEN_H) continue;
    const Villager& v = W.v[memIdx[m]];
    if (m & 1) cvFill(c, 0, y - 1, SCREEN_W, 10, RGB565(24, 28, 42));
    bool chief = T.leader == memIdx[m] + 1;
    if (chief) cvIcon(c, IC_PEOPLE, 2, y, C_ACCENT);
    char nm[12]; villagerName(v, nm);
    uint16_t nc = chief ? C_ACCENT : ((v.flags & VF_SICK) ? RGB565(140, 220, 110) : C_TEXT);
    cvText(c, 12, y, nm, nc);
    snprintf(b, sizeof(b), "%d", ageYears(v));
    cvText(c, 82, y, b, C_DIM);
    const char* role = (v.flags & VF_STRANGER)                     ? "Castaway"
                       : (v.flags & VF_JAILED)                     ? "Prisoner"
                       : (v.flags & VF_CAPTIVE)                    ? "Hostage"
                       : (v.aux2 == 77 && v.state == S_MIGRATE)    ? "Captive"
                       : (T.outlaw && v.job == J_GUARD)            ? "Lookout"
                                                                   : jobName(v.job);
    uint16_t rc = (v.flags & (VF_JAILED | VF_CAPTIVE)) ? RGB565(240, 150, 110)
                  : (v.job == J_SOLDIER || v.job == J_GUARD || v.job == J_BANDIT) ? RGB565(230, 150, 130)
                  : (v.job >= J_DOCTOR ? RGB565(255, 190, 230) : C_DIM);
    cvText(c, 102, y, role, rc);
    if (v.pers[1] == PT_YOUNG) snprintf(b, sizeof(b), "%s/..", persName(v.pers[0]));
    else snprintf(b, sizeof(b), "%s/%s", persName(v.pers[0]), persName(v.pers[1]));
    cvText(c, 170, y, b, RGB565(255, 170, 220));
  }
  detailContentH = y + detailScroll - top + 30;
  // go-there button (fixed)
  cvNoClip(c);
  cvFill(c, SCREEN_W - 84, SCREEN_H - 22, 80, 18, C_BTN);
  cvRect(c, SCREEN_W - 84, SCREEN_H - 22, 80, 18, C_BTN2);
  cvText(c, SCREEN_W - 74, SCREEN_H - 17, "Go there >", C_TEXT);
}

static void tribeDetailTap(int x, int y) {
  if (x >= SCREEN_W - 90 && y >= SCREEN_H - 28) {
    const Tribe& T = W.t[detailTribe];
    g_follow = -1; panelTribe = detailTribe;
    centreOn(T.cx * TILE + 4, T.cy * TILE + 4, true);
    screen = SC_WORLD;
    sfx(SFX_TAP);
    return;
  }
  int row = (y + detailScroll - memberTop) / 10;
  if (y + detailScroll >= memberTop && row >= 0 && row < memN) {
    follow(memIdx[row]);
    screen = SC_WORLD;
    sfx(SFX_TAP);
  }
}

static void detailScrollBy(int base, int dy) {
  int maxS = imax(0, detailContentH - (SCREEN_H - HUD_H));
  detailScroll = iclamp(base - dy, 0, maxS);
}

// -------------------------------------------------------------------------- chronicle
static void dateStr(uint16_t day, char* b) {
  static const char* const s[] = {"Sp", "Su", "Au", "Wi"};
  sprintf(b, "Y%d%s%d", day / DAYS_PER_YEAR + 1, s[(day / DAYS_PER_SEASON) & 3], day % DAYS_PER_SEASON + 1);
}

static void drawLog(Canvas& c) {
  int y = HUD_H + 3;
  for (int n = 0; n < W.chronCount && y < SCREEN_H - 9; n++) {
    const Chron& e = W.chron[(W.chronHead + CHRON_N - 1 - n) % CHRON_N];
    char d[12]; dateStr(e.day, d);
    cvText(c, 2, y, d, C_DIM);
    if (e.tribe < MAX_TRIBES) cvFill(c, 44, y, 3, 7, tribeColor(e.tribe));
    cvText(c, 50, y, e.text, n == 0 ? C_ACCENT : C_TEXT);
    y += 10;
  }
}

static void logTap(int x, int y) {
  (void)x;
  int n = (y - HUD_H - 3) / 10;
  if (n < 0 || n >= W.chronCount) return;
  const Chron& e = W.chron[(W.chronHead + CHRON_N - 1 - n) % CHRON_N];
  g_follow = -1; panelTribe = -1;
  centreOn(e.x * TILE + 4, e.y * TILE + 4, true);
  screen = SC_WORLD;
  sfx(SFX_TAP);
}

// -------------------------------------------------------------------------- history
static void uiLine(Canvas& c, int x0, int y0, int x1, int y1, uint16_t col) {
  int dx = iabs(x1 - x0), dy = -iabs(y1 - y0), sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, err = dx + dy;
  for (int n = 0; n < 400; n++) {
    cvPixel(c, x0, y0, col);
    if (x0 == x1 && y0 == y1) break;
    int e2 = 2 * err;
    if (e2 >= dy) { err += dy; x0 += sx; }
    if (e2 <= dx) { err += dx; y0 += sy; }
  }
}

// each town's population over the last 40 years, and the island's milestones
static void drawHistory(Canvas& c) {
  char b[48];
  const int gx0 = 22, gx1 = SCREEN_W - 6, gy0 = HUD_H + 16, gy1 = gy0 + 84;
  int n = W.histCount;
  cvText(c, 4, HUD_H + 3, "Population", C_ACCENT);
  if (n) {
    int s0 = (int)W.histSeason - (n - 1);
    snprintf(b, sizeof(b), "Y%d - Y%d", imax(0, s0) / 4 + 1, W.histSeason / 4 + 1);
    cvText(c, gx1 - textWidth(b), HUD_H + 3, b, C_DIM);
  }
  cvFill(c, gx0, gy0, gx1 - gx0, gy1 - gy0, RGB565(22, 26, 36));
  int maxP = 20;
  for (int i = 0; i < n; i++) {
    const HistSample& s = W.hist[(W.histHead + HIST_N - n + i) % HIST_N];
    for (int k = 0; k < MAX_TRIBES; k++) if (s.col[k] && s.pop[k] > maxP) maxP = s.pop[k];
  }
  maxP = (maxP + 19) / 20 * 20;
  snprintf(b, sizeof(b), "%d", maxP);
  cvText(c, gx0 - 2 - textWidth(b), gy0, b, C_DIM);
  cvText(c, gx0 - 8, gy1 - 7, "0", C_DIM);
  for (int q = 1; q < maxP / 20; q++) {  // a faint line every 20 souls
    int y = gy1 - (gy1 - gy0) * q * 20 / maxP;
    for (int x = gx0; x < gx1; x += 3) cvPixel(c, x, y, RGB565(44, 50, 64));
  }
  if (n < 2) {
    cvText(c, gx0 + 8, gy0 + 36, "The story is just beginning...", C_DIM);
  } else {
    auto px = [&](int i) { return gx0 + (gx1 - gx0 - 1) * i / (n - 1); };
    auto py = [&](int p) { return gy1 - 1 - (gy1 - gy0 - 2) * p / maxP; };
    // years: a mark every 5 (labelled every 10 when the span is long)
    for (int i = 0; i < n; i++) {
      int s = (int)W.histSeason - (n - 1 - i);
      if (s < 0 || s % 4) continue;
      int y = s / 4 + 1;
      if (y % 5) continue;
      int x = px(i);
      for (int yy = gy0; yy < gy1; yy += 2) cvPixel(c, x, yy, RGB565(52, 58, 74));
      if (n <= 100 || y % 10 == 0) {
        snprintf(b, sizeof(b), "Y%d", y);
        cvText(c, imin(gx1 - textWidth(b), imax(gx0, x - textWidth(b) / 2)), gy1 + 2, b, C_DIM);
      }
    }
    // one line per town (a slot reused by a new town starts a new line in its own colour)
    for (int k = 0; k < MAX_TRIBES; k++)
      for (int i = 1; i < n; i++) {
        const HistSample& a = W.hist[(W.histHead + HIST_N - n + i - 1) % HIST_N];
        const HistSample& s = W.hist[(W.histHead + HIST_N - n + i) % HIST_N];
        if (!s.col[k] || a.col[k] != s.col[k]) continue;
        uiLine(c, px(i - 1), py(a.pop[k]), px(i), py(s.pop[k]), paletteColor(s.col[k] - 1));
      }
  }
  // today's towns
  int lx = 4, ly = gy1 + 12;
  for (int k = 0; k < MAX_TRIBES; k++) {
    if (!isTown(k)) continue;
    snprintf(b, sizeof(b), "%s %d", W.t[k].name, W.t[k].pop);
    int w = 8 + textWidth(b) + 8;
    if (lx + w > SCREEN_W) { lx = 4; ly += 10; }
    cvFill(c, lx, ly + 1, 5, 5, tribeColor(k));
    cvText(c, lx + 8, ly, b, C_TEXT);
    lx += w;
  }
  // milestones, newest first (drag to scroll, tap to go there)
  int y = ly + 13;
  cvHLine(c, 4, y - 2, SCREEN_W - 8, RGB565(52, 58, 74));
  milesTop = y;
  if (!W.mileCount) cvText(c, 4, y + 2, "No milestones yet", C_DIM);
  for (int r = histScroll; r < W.mileCount && y < SCREEN_H - 9; r++, y += 10) {
    const Chron& e = W.mile[(W.mileHead + MILE_N - 1 - r) % MILE_N];
    char d[12]; dateStr(e.day, d);
    cvText(c, 2, y, d, C_DIM);
    if (e.tribe < MAX_TRIBES) cvFill(c, 44, y, 3, 7, tribeColor(e.tribe));
    cvText(c, 50, y, e.text, r == 0 ? C_ACCENT : C_TEXT);
  }
}

static void historyTap(int x, int y) {
  (void)x;
  if (y < milesTop) return;
  int r = (y - milesTop) / 10 + histScroll;
  if (r < 0 || r >= W.mileCount) return;
  const Chron& e = W.mile[(W.mileHead + MILE_N - 1 - r) % MILE_N];
  g_follow = -1; panelTribe = -1;
  centreOn(e.x * TILE + 4, e.y * TILE + 4, true);
  screen = SC_WORLD;
  sfx(SFX_TAP);
}

// -------------------------------------------------------------------------- god powers
static const char* const godDesc[GP_COUNT] = {"Douse fires, grow crops", "Gift food to a village", "Cure sickness & rot",
                                              "Smite! Sparks fires", "Sprout a forest", "Spread a pestilence",
                                              "Split off a new tribe", "Found a new tribe"};
static void drawGod(Canvas& c) {
  char b[48];
  cvIcon(c, IC_FAITH, 6, HUD_H + 5, C_ACCENT);
  snprintf(b, sizeof(b), "Faith %d/%d  (half price at a holy site)", W.faith, faithMax());
  cvText(c, 18, HUD_H + 5, b, C_TEXT);
  for (int i = 0; i < GP_COUNT; i++) {
    int col = i % 2, row = i / 2;
    int x = 4 + col * 158, y = HUD_H + 18 + row * 52;
    bool can = W.faith >= godPowerCost[i];
    cvFill(c, x, y, 154, 48, can ? C_BTN : RGB565(30, 32, 40));
    cvRect(c, x, y, 154, 48, can ? C_BTN2 : RGB565(44, 46, 56));
    cvText(c, x + 8, y + 8, godPowerName[i], can ? C_TEXT : C_DIM, 2);
    for (int k = 0; k < godPowerCost[i]; k++) cvIcon(c, IC_FAITH, x + 146 - 8 * (k + 1), y + 4, can ? C_ACCENT : C_DIM);
    cvText(c, x + 8, y + 32, godDesc[i], C_DIM);
  }
}

static void godTap(int x, int y) {
  int col = (x - 4) / 158, row = (y - HUD_H - 18) / 52;
  if (col < 0 || col > 1 || row < 0 || row > 3 || y < HUD_H + 18) return;
  int i = row * 2 + col;
  if (W.faith < (godPowerCost[i] + 1) / 2) { sfx(SFX_TAP); return; }  // (a holy site halves the cost)
  godTarget = i;
  screen = SC_WORLD;
  g_follow = -1; panelTribe = -1;
  sfx(SFX_MENU);
}

// -------------------------------------------------------------------------- HUD & panels
static void drawHud(Canvas& c) {
  if (c.y0 >= HUD_H) return;
  cvFill(c, 0, 0, SCREEN_W, HUD_H, C_HUD);
  char b[40];
  if (screen != SC_WORLD) {
    static const char* const titles[] = {"", "Menu", "Island map", "Tribes", "Chronicle", "God powers", "Tribe", "History"};
    cvText(c, 3, 2, "< Back", C_ACCENT);
    cvText(c, SCREEN_W / 2 - textWidth(titles[screen]) / 2, 2, titles[screen], C_TEXT);
    snprintf(b, sizeof(b), "Y%d %s", curYear(), seasonName(curSeason()));
    cvText(c, SCREEN_W - textWidth(b) - 3, 2, b, C_DIM);
    return;
  }
  snprintf(b, sizeof(b), "Y%d %s %d", curYear(), seasonName(curSeason()), dayOfSeason());
  int x = cvText(c, 3, 2, b, C_TEXT);
  cvIcon(c, isNight() ? IC_MOON : IC_SUN, x + 4, 2, isNight() ? RGB565(200, 210, 255) : C_ACCENT);
  x += 13;
  if (W.rainTicks) {
    cvIcon(c, curSeason() == WINTER ? IC_SNOW : IC_RAIN, x, 2, W.stormTicks ? RGB565(200, 140, 255) : RGB565(150, 190, 240));
    x += 10;
  }  x += 4;
  for (int k = 0; k < MAX_TRIBES; k++) {
    if (!W.t[k].alive) continue;
    cvFill(c, x, 3, 6, 6, tribeColor(k));
    snprintf(b, sizeof(b), "%d", W.t[k].pop);
    x = cvText(c, x + 8, 2, b, C_TEXT) + 5;
  }
  // right side (the menu tab itself is drawn below the bar by drawMenuTab)
  int rx = SCREEN_W - 30;
  snprintf(b, sizeof(b), "%d", W.faith);
  rx -= textWidth(b);
  cvText(c, rx, 2, b, C_TEXT);
  cvIcon(c, IC_FAITH, rx - 9, 2, C_ACCENT);
  rx -= 9;
  if (W.set.speed > 1) {
    snprintf(b, sizeof(b), "x%d", W.set.speed);
    rx -= textWidth(b) + 5;
    cvText(c, rx, 2, b, RGB565(140, 220, 255));
  }
  if (touring) { rx -= 30; cvText(c, rx, 2, "TOUR", RGB565(140, 220, 140)); }
}

static void drawBar(Canvas& c, int x, int y, int w, int val, uint16_t col) {
  cvFill(c, x, y, w, 4, RGB565(50, 50, 60));
  cvFill(c, x, y, w * iclamp(val, 0, 100) / 100, 4, col);
}

#define FOLLOW_H 48
static void drawFollowPanel(Canvas& c) {
  const int y = SCREEN_H - FOLLOW_H;
  if (c.y0 + c.h <= y) return;
  const Villager& v = W.v[g_follow];
  cvDim(c, 0, y, SCREEN_W, FOLLOW_H, 2);
  cvHLine(c, 0, y, SCREEN_W, tribeColor(v.tribe));
  if (v.alive) drawVillagerIcon(c, g_follow, 4, y + 8, 3);
  else cvIcon(c, IC_SKULL, 8, y + 14, C_TEXT);
  char nm[12]; villagerName(v, nm);
  char b[64];
  int x = 24;
  bool chief = W.t[v.tribe].leader == g_follow + 1 && v.alive;
  if (chief) {
    snprintf(b, sizeof(b), "%s ", rulerTitle(v.tribe));
    x = cvTextShadow(c, x, y + 4, b, C_ACCENT);
  }
  x = cvTextShadow(c, x, y + 4, nm, C_TEXT);
  if (houseAlive(v.house - 1)) {  // the family name
    snprintf(b, sizeof(b), " %s", W.houses[v.house - 1].name);
    x = cvTextShadow(c, x, y + 4, b, RGB565(230, 200, 120));
  }
  snprintf(b, sizeof(b), " %d, %s%s", ageYears(v), (v.job != J_CHILD && v.ageDays < ADULT_DAYS) ? "young " : "",
           jobName(v.job));
  x = cvText(c, x, y + 4, b, C_DIM);
  snprintf(b, sizeof(b), " of %s", W.t[v.tribe].name);
  if (x + textWidth(b) < SCREEN_W - 24) cvText(c, x, y + 4, b, tribeColor(v.tribe));
  villagerActivity(v, b, sizeof(b));
  cvTextShadow(c, 24, y + 15, b, C_ACCENT);
  if (v.partner && W.v[v.partner - 1].alive) {  // spouse
    char pn[12]; villagerName(W.v[v.partner - 1], pn);
    int px = SCREEN_W - 26 - textWidth(pn) - 10;
    cvIcon(c, IC_HEART, px, y + 15, RGB565(240, 90, 130));
    cvText(c, px + 9, y + 15, pn, RGB565(240, 170, 190));
  }
  cvText(c, 24, y + 27, "HP", C_DIM);
  drawBar(c, 38, y + 29, 40, v.health, (v.flags & VF_SICK) ? RGB565(140, 220, 110) : RGB565(220, 80, 80));
  cvText(c, 86, y + 27, "Fed", C_DIM);
  drawBar(c, 106, y + 29, 40, 100 - v.hunger, RGB565(230, 190, 70));
  if (v.flags & VF_SICK) cvText(c, 154, y + 27, "sick", RGB565(140, 220, 110));
  if (v.edu >= EDU_EDUCATED) cvText(c, 184, y + 27, "edu", RGB565(140, 210, 255));
  else if (v.job == J_CHILD && v.edu) {
    snprintf(b, sizeof(b), "sch %d%%", v.edu * 100 / EDU_EDUCATED);
    cvText(c, 184, y + 27, b, RGB565(140, 210, 255));
  }
  // purse, and a criminal record (for outlaws: their kit)
  snprintf(b, sizeof(b), "%dg", v.purse);
  int px = cvText(c, 214, y + 27, b, C_ACCENT);
  if (v.notoriety) {
    bool outlaw = v.tribe < MAX_TRIBES && W.t[v.tribe].outlaw;
    snprintf(b, sizeof(b), outlaw ? " kit %d" : " record %d", v.notoriety);
    cvText(c, px, y + 27, b, outlaw ? RGB565(190, 190, 200) : RGB565(240, 130, 110));
  }
  // personality and what it suits them for
  if (v.pers[1] == PT_YOUNG) {  // the second trait is still forming
    x = cvText(c, 24, y + 38, persName(v.pers[0]), RGB565(255, 170, 220));
    x = cvText(c, x, y + 38, " & still growing", C_DIM);
  } else {
    snprintf(b, sizeof(b), "%s & %s", persName(v.pers[0]), persName(v.pers[1]));
    x = cvText(c, 24, y + 38, b, RGB565(255, 170, 220));
  }
  if (chief) {
    snprintf(b, sizeof(b), "  leads as a %s", traitName(W.t[v.tribe].trait));
    cvText(c, x, y + 38, b, C_ACCENT);
  } else if (v.alive && v.job == J_SCHOLAR) {
    snprintf(b, sizeof(b), "  loves %s", fieldName(interestOf(v)));
    cvText(c, x, y + 38, b, RGB565(140, 210, 255));
  } else if (v.alive && v.ageDays < ADULT_DAYS && (parentOf(v, true) || parentOf(v, false))) {  // a child: whose?
    const Villager* mo = parentOf(v, true);
    const Villager* fa = parentOf(v, false);
    char a[12] = "", d[12] = "";
    if (mo) villagerName(*mo, a);
    if (fa) villagerName(*fa, d);
    snprintf(b, sizeof(b), "  child of %s%s%s", a, mo && fa ? " & " : "", d);
    if (x + textWidth(b) > SCREEN_W - 24) snprintf(b, sizeof(b), "  child of %s", mo ? a : d);  // room for one name
    if (x + textWidth(b) <= SCREEN_W - 24) cvText(c, x, y + 38, b, C_DIM);
  } else if (v.alive) {
    static const uint8_t jobs[] = {J_FARMER, J_WOOD, J_MINER, J_BUILDER, J_FISHER, J_HUNTER, J_TRADER,
                                   J_DOCTOR, J_SURGEON, J_TEACHER, J_PRIEST, J_HERDER, J_SMITH, J_SOLDIER, J_SCHOLAR,
                                   J_FORESTER};
    int bj = -1, bt = 1;
    for (uint8_t j : jobs) { int t = talent(v, j); if (t > bt) { bt = t; bj = j; } }
    if (bj >= 0) {
      snprintf(b, sizeof(b), bt >= 4 ? "  a born %s" : "  suited to %s", jobName(bj));
      cvText(c, x, y + 38, b, C_DIM);
    }
  }
  // buttons
  cvFill(c, SCREEN_W - 20, y + 2, 18, 18, C_BTN); cvIcon(c, IC_CLOSE, SCREEN_W - 15, y + 7, C_TEXT);
  cvFill(c, SCREEN_W - 20, y + 27, 18, 19, C_BTN); cvIcon(c, IC_NEXT, SCREEN_W - 15, y + 33, C_TEXT);
}

static void drawTribePanel(Canvas& c) {
  const int y = SCREEN_H - 38;
  if (c.y0 + c.h <= y) return;
  cvDim(c, 0, y, SCREEN_W, 38, 2);
  drawTribeStats(c, panelTribe, 0, y + 3, true);
  cvFill(c, SCREEN_W - 20, y + 2, 18, 16, C_BTN); cvIcon(c, IC_CLOSE, SCREEN_W - 15, y + 6, C_TEXT);
}

static void drawMenuTab(Canvas& c) {
  // a tab hanging from the top-right of the bar: 28 x 22 px
  const int x = SCREEN_W - 28, w = 28, h = HUD_H + 10;
  if (c.y0 >= h) return;
  cvFill(c, x, 0, w, h, C_HUD);
  cvFill(c, x + 1, h - 1, w - 2, 1, C_BTN2);
  cvVLine(c, x, HUD_H, h - HUD_H - 1, C_BTN2);
  for (int i = 0; i < 3; i++) cvFill(c, x + 7, 5 + i * 5, 14, 2, C_TEXT);
}

void uiDrawBand(Canvas& c) {
  drawHud(c);
  if (screen == SC_WORLD) drawMenuTab(c);
  switch (screen) {
    case SC_MENU: drawMenu(c); return;
    case SC_MAP: drawMap(c); return;
    case SC_TRIBES: drawTribes(c); return;
    case SC_LOG: drawLog(c); return;
    case SC_GOD: drawGod(c); return;
    case SC_TRIBE: drawTribeDetail(c); return;
    case SC_HISTORY: drawHistory(c); return;
    default: break;
  }
  uint32_t now = millis();
  if (godTarget >= 0) {
    cvDim(c, 0, HUD_H, SCREEN_W, 14, 1);
    char b[48]; snprintf(b, sizeof(b), "Tap a target for %s", godPowerName[godTarget]);
    cvTextShadow(c, 4, HUD_H + 3, b, C_ACCENT);
    cvFill(c, SCREEN_W - 84, HUD_H + 1, 52, 12, RGB565(110, 40, 40));
    cvText(c, SCREEN_W - 76, HUD_H + 3, "Cancel", C_TEXT);
  } else if (now < toastUntil) {
    cvDim(c, 0, HUD_H, SCREEN_W - 28, 12, 1);
    cvTextShadow(c, 4, HUD_H + 2, toast, RGB565(255, 236, 170));
  }
  if (g_follow >= 0) drawFollowPanel(c);
  else if (panelTribe >= 0 && W.t[panelTribe].alive) drawTribePanel(c);
}

// -------------------------------------------------------------------------- ambient sounds
void uiAmbient(uint32_t now) {
  static uint32_t next = 0;
  if (now < next || W.set.pad[0] || !W.set.sound || screen != SC_WORLD) return;
  next = now + 2500 + urand() % 7000;
  int s = curSeason();
  if (W.rainTicks) return;
  if (!isNight() && s != WINTER) { if (urand() % 3 == 0) sfx(SFX_BIRD); }
  else if (isNight() && (s == SUMMER || s == AUTUMN)) sfx(SFX_CRICKET);
}
