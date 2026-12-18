// MiniWorld - a tiny persistent pixel-art island for the ESP32-2432S028 (CYD)
#include <Arduino.h>
#include <SPI.h>
#include <TFT_eSPI.h>
#include <esp_heap_caps.h>
#include "render.h"

void uiInit();
void uiUpdate(uint32_t now);
void uiTouch(bool down, int x, int y);
void uiAmbient(uint32_t now);
bool uiWorldVisible();

static TFT_eSPI tft;
static uint16_t* bandA;
static uint16_t* bandB;

// ---------------------------------------------------------------- touch (XPT2046 on its own SPI bus)
#define T_CLK 25
#define T_MISO 39
#define T_MOSI 32
#define T_CS 33
#define T_IRQ 36
// raw -> screen calibration. Set by the on-screen calibration and stored in NVS.
// screen x = from raw (swap ? y : x) mapped [calX0..calX1] -> [CAL_M..SCREEN_W-CAL_M], same for y.
#define CAL_M 30
static int calX0 = 200, calX1 = 3700, calY0 = 240, calY1 = 3800;
static bool calSwap = false;
static bool rawTouchLog = false;

// XPT2046 driven in software (bit-banged SPI mode 0, about 400 kHz) on its own pins, so the hardware VSPI bus is
// free for the SD card. NOTE: GPIO25 (clock) is also DAC1, which audio.cpp must keep disabled.
static void tsPins() {
  pinMode(T_CLK, OUTPUT); digitalWrite(T_CLK, LOW);
  pinMode(T_MOSI, OUTPUT); digitalWrite(T_MOSI, LOW);
  pinMode(T_MISO, INPUT);
}
static uint8_t tsByte(uint8_t out) {
  uint8_t in = 0;
  for (int i = 7; i >= 0; i--) {
    digitalWrite(T_MOSI, (out >> i) & 1);
    delayMicroseconds(1);
    digitalWrite(T_CLK, HIGH);
    delayMicroseconds(1);
    in = (uint8_t)((in << 1) | digitalRead(T_MISO));
    digitalWrite(T_CLK, LOW);
  }
  return in;
}
static uint16_t tsWord(uint16_t out) { uint16_t hi = tsByte(out >> 8); return (uint16_t)((hi << 8) | tsByte(out & 0xFF)); }

static bool readTouchRaw(int& x, int& y) {
  bool irq = digitalRead(T_IRQ) == LOW;  // low while pressed
  digitalWrite(T_CS, LOW);
  tsByte(0xB1);
  int z1 = tsWord(0xC1) >> 3;
  int z2 = tsWord(0xD1) >> 3;
  int z = z1 + 4095 - z2;
  int xs = 0, ys = 0;
  tsWord(0xD1);  // first X sample is noisy, discard
  for (int k = 0; k < 3; k++) { xs += tsWord(0x91) >> 3; ys += tsWord(0xD1) >> 3; }
  tsWord(0x90);
  tsWord(0);     // power down, PENIRQ enabled
  digitalWrite(T_CS, HIGH);
  x = xs / 3; y = ys / 3;
  static uint32_t lastLog = 0;
  if (rawTouchLog && millis() - lastLog > 150) {
    lastLog = millis();
    Serial.printf("raw touch x=%d y=%d z1=%d z2=%d z=%d irq=%d\n", x, y, z1, z2, z, irq);
  }
  return z1 > 20 && z > 300 && z < 4090 && x > 50 && x < 4050 && y > 50 && y < 4050;
}

static bool readTouch(int& sx, int& sy) {
  int x, y;
  if (!readTouchRaw(x, y)) return false;
  int a = calSwap ? y : x, b = calSwap ? x : y;
  sx = CAL_M + (a - calX0) * (SCREEN_W - 2 * CAL_M) / (calX1 - calX0);
  sy = CAL_M + (b - calY0) * (SCREEN_H - 2 * CAL_M) / (calY1 - calY0);
  sx = iclamp(sx, 0, SCREEN_W - 1);
  sy = iclamp(sy, 0, SCREEN_H - 1);
  return true;
}

// ---------------------------------------------------------------- on-screen touch calibration
#include <Preferences.h>

static bool loadCalibration() {
  Preferences p;
  if (!p.begin("touch", true)) return false;
  bool ok = p.getBool("ok", false);
  if (ok) {
    calSwap = p.getBool("swap", false);
    calX0 = p.getInt("x0", calX0); calX1 = p.getInt("x1", calX1);
    calY0 = p.getInt("y0", calY0); calY1 = p.getInt("y1", calY1);
  }
  p.end();
  return ok;
}

static void saveCalibration() {
  Preferences p;
  p.begin("touch", false);
  p.putBool("swap", calSwap);
  p.putInt("x0", calX0); p.putInt("x1", calX1); p.putInt("y0", calY0); p.putInt("y1", calY1);
  p.putBool("ok", true);
  p.end();
}

static void drawCross(int x, int y, uint16_t c) {
  tft.drawFastHLine(x - 10, y, 21, c);
  tft.drawFastVLine(x, y - 10, 21, c);
  tft.drawCircle(x, y, 5, c);
}

// waits for a press, returns averaged raw coordinates of the held press
static void calSample(int& rx, int& ry) {
  int x, y;
  while (true) {
    while (!readTouchRaw(x, y)) delay(10);  // wait for press
    static int xs[64], ys[64];
    int n = 0;
    uint32_t t0 = millis();
    while (millis() - t0 < 500 && n < 64) {
      if (readTouchRaw(x, y)) { xs[n] = x; ys[n] = y; n++; }
      delay(8);
    }
    uint32_t up = millis();
    while (millis() - up < 250) { if (readTouchRaw(x, y)) up = millis(); delay(10); }  // wait for release
    if (n >= 8) {
      auto cmp = [](const void* a, const void* b) { return *(const int*)a - *(const int*)b; };
      qsort(xs, n, sizeof(int), cmp);
      qsort(ys, n, sizeof(int), cmp);
      rx = xs[n / 2]; ry = ys[n / 2];  // median: ignores the noisy press/release edges
      return;
    }
  }
}

static void calibrateTouch() {
  const int px[4] = {CAL_M, SCREEN_W - CAL_M, CAL_M, SCREEN_W - CAL_M};
  const int py[4] = {CAL_M, CAL_M, SCREEN_H - CAL_M, SCREEN_H - CAL_M};
  int rx[4], ry[4];
  rawTouchLog = true;  // diagnostics over serial while calibrating
  {  // wait until the screen is released
    int x, y; uint32_t up = millis();
    while (millis() - up < 300) { if (readTouchRaw(x, y)) up = millis(); delay(10); }
  }
  tft.fillScreen(TFT_BLACK);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(TFT_YELLOW, TFT_BLACK);
  tft.drawString("Touch calibration", SCREEN_W / 2, SCREEN_H / 2 - 12, 2);
  tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
  tft.drawString("Press and hold each cross", SCREEN_W / 2, SCREEN_H / 2 + 8, 2);
  for (int i = 0; i < 4; i++) {
    drawCross(px[i], py[i], TFT_WHITE);
    calSample(rx[i], ry[i]);
    drawCross(px[i], py[i], TFT_DARKGREY);
    Serial.printf("cal point %d: raw %d,%d\n", i, rx[i], ry[i]);
  }
  // which raw axis follows screen x?
  int dxx = iabs((rx[1] + rx[3]) - (rx[0] + rx[2])), dxy = iabs((ry[1] + ry[3]) - (ry[0] + ry[2]));
  bool swap = dxy > dxx;
  int a[4], b[4];
  for (int i = 0; i < 4; i++) { a[i] = swap ? ry[i] : rx[i]; b[i] = swap ? rx[i] : ry[i]; }
  // sanity: top and bottom edges must agree on the x span, left and right edges on the y span
  int spanTop = a[1] - a[0], spanBot = a[3] - a[2], spanL = b[2] - b[0], spanR = b[3] - b[1];
  bool ok = iabs(spanTop) > 1000 && iabs(spanBot) > 1000 && iabs(spanL) > 800 && iabs(spanR) > 800 &&
            (spanTop > 0) == (spanBot > 0) && (spanL > 0) == (spanR > 0) &&
            iabs(spanTop - spanBot) < iabs(spanTop) / 3 && iabs(spanL - spanR) < iabs(spanL) / 3;
  if (!ok) {
    Serial.println("calibration inconsistent, retrying");
    tft.fillScreen(TFT_BLACK);
    tft.setTextColor(TFT_ORANGE, TFT_BLACK);
    tft.drawString("Hmm, let's try that again", SCREEN_W / 2, SCREEN_H / 2, 2);
    delay(1500);
    calibrateTouch();
    return;
  }
  calSwap = swap;
  calX0 = (a[0] + a[2]) / 2; calX1 = (a[1] + a[3]) / 2;
  calY0 = (b[0] + b[1]) / 2; calY1 = (b[2] + b[3]) / 2;
  if (calX0 == calX1) calX1++;
  if (calY0 == calY1) calY1++;
  rawTouchLog = false;
  saveCalibration();
  Serial.printf("touch cal: swap=%d x %d..%d y %d..%d\n", calSwap, calX0, calX1, calY0, calY1);
  tft.fillScreen(TFT_BLACK);
  tft.setTextColor(TFT_GREEN, TFT_BLACK);
  tft.drawString("Calibrated!", SCREEN_W / 2, SCREEN_H / 2, 4);
  delay(800);
}

// ---------------------------------------------------------------- backlight
void applyBrightness(int level) {
  static const uint8_t duty[4] = {40, 90, 160, 255};
  ledcWrite(7, duty[level & 3]);
}

// ---------------------------------------------------------------- frame push
static void pushBand(int y, int h, uint16_t* buf) { tft.pushImageDMA(0, y, SCREEN_W, h, buf); }

static bool shotMode = false;
static void pushBandSerial(int y, int h, uint16_t* buf) {
  (void)y;
  Serial.write((const uint8_t*)buf, SCREEN_W * h * 2);  // big-endian RGB565
}

// ---------------------------------------------------------------- world lifecycle
bool g_saveRequested = false;
static bool newWorldRequested = false;
static bool brownoutNotice = false;
void uiToast(const char* msg, uint32_t ms);
void requestNewWorld() { newWorldRequested = true; }

static void newWorld() {
  uint32_t seed = esp_random();
  Serial.printf("Generating island, seed %lu\n", (unsigned long)seed);
  Settings keep = W.set;
  bool hadSettings = W.magic == WORLD_MAGIC;
  generateWorld(seed);
  if (hadSettings) W.set = keep;
  uiInit();
  saveWorld();
}

static void splash(const char* msg) {
  tft.fillScreen(TFT_BLACK);
  tft.setTextColor(TFT_YELLOW, TFT_BLACK);
  tft.setTextDatum(MC_DATUM);
  tft.drawString("MiniWorld", SCREEN_W / 2, SCREEN_H / 2 - 20, 4);
  tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
  tft.drawString(msg, SCREEN_W / 2, SCREEN_H / 2 + 14, 2);
}

// ---------------------------------------------------------------- serial console
static void printStats() {
  tribeCounts();
  Serial.printf("== Y%d %s day %d  tick %lu  alive %d  animals ", curYear(), seasonName(curSeason()), dayOfSeason(),
                (unsigned long)W.tick, countAlive());
  int na = 0; for (int i = 0; i < MAX_ANIMALS; i++) na += W.a[i].alive;
  int wolves = 0, sheep = 0; for (int i = 0; i < MAX_ANIMALS; i++) if (W.a[i].alive) { wolves += W.a[i].type == A_WOLF; sheep += W.a[i].type == A_SHEEP; }
  Serial.printf("%d (wolves %d sheep %d)  faith %d  rain %u storm %u drought %u  crown %d  hunted %d  heap %u\n", na, wolves,
                sheep, W.faith, W.rainTicks, W.stormTicks, W.droughtDays, W.crown - 1, W.hunted - 1, (unsigned)ESP.getFreeHeap());
  {
    int forest = 0, mature = 0, stumps = 0;
    for (int i = 0; i < MAP_N; i++)
      if ((W.tiles[i].t & TF_MASK) == T_FOREST) {
        forest++;
        mature += W.tiles[i].res >= 120;
        stumps += W.tiles[i].res < 40;
      }
    Serial.printf("  forest %d tiles: %d mature, %d stumps\n", forest, mature, stumps);
    Serial.print("  holy sites:");
    for (int d = 0; d < DE_COUNT; d++)
      if (W.ch.siteX[d] != 255)
        Serial.printf(" %s(%d,%d)=%s", siteName(d), W.ch.siteX[d], W.ch.siteY[d], siteHolder(d) >= 0 ? W.t[siteHolder(d)].name : "-");
    Serial.printf("  faith %d/%d\n", W.faith, faithMax());
    // houses: name, town founded in, living members, honor, reigns (* = holds a throne)
    Serial.print("  houses:");
    for (int h = 0; h < MAX_HOUSES; h++) {
      if (!W.houses[h].name[0]) continue;
      int n = 0;
      for (int i = 0; i < MAX_VILLAGERS; i++) n += W.v[i].alive && W.v[i].house == h + 1;
      bool rules = false;
      for (int k = 0; k < MAX_TRIBES; k++) rules |= W.dynasty[k] == h + 1 && W.t[k].alive;
      Serial.printf(" %s%s[%d m%d h%d r%d]", rules ? "*" : "", W.houses[h].name, W.houses[h].tribe, n, W.houses[h].honor,
                    W.houses[h].rulers);
    }
    Serial.println();
  }
  for (int k = 0; k < MAX_TRIBES; k++) {
    const Tribe& T = W.t[k];
    if (!T.alive) continue;
    int jobs[J_COUNT] = {0};
    for (int i = 0; i < MAX_VILLAGERS; i++) if (W.v[i].alive && W.v[i].tribe == k) jobs[W.v[i].job]++;
    Serial.printf(" %-12s era %d pop %2d/%2d reach %2d food %4d wood %4d stone %4d farms %2d know %4u happy %3d trades %u sick %d\n",
                  T.name, T.era, T.pop, T.housing, reachOf(k), T.food, T.wood, T.stone, T.farms, T.knowledge, T.happiness, T.trades, T.outbreak);
    Serial.printf("    jobs F%d W%d M%d B%d Fi%d H%d G%d T%d E%d C%d  rel:", jobs[J_FARMER], jobs[J_WOOD], jobs[J_MINER],
                  jobs[J_BUILDER], jobs[J_FISHER], jobs[J_HUNTER], jobs[J_GATHER], jobs[J_TRADER], jobs[J_ELDER], jobs[J_CHILD]);
    for (int p = 0; p < MAX_TRIBES; p++) if (p != k && W.t[p].alive) Serial.printf(" %d", W.rel[k][p]);
    Serial.println();
    Serial.printf("    specialists Dr%d Su%d Te%d Pr%d He%d Sm%d So%d Sc%d | %s %s | %s %d%% | techs %d researching %s %u\n",
                  jobs[J_DOCTOR], jobs[J_SURGEON], jobs[J_TEACHER], jobs[J_PRIEST], jobs[J_HERDER], jobs[J_SMITH],
                  jobs[J_SOLDIER], jobs[J_SCHOLAR], rulerTitle(k), T.leader ? traitName(T.trait) : "-", deityName(T.deity),
                  T.devotion, __builtin_popcount(T.techs), T.researching < TC_COUNT ? techInfo[T.researching].name : "-",
                  T.research);
    Serial.printf("    filth %d crime %d cold %d repairs %d fire %d pelts %d roads %d liege %d vassals %d threat %d  born %u died %u\n",
                  T.filth, T.crime, T.cold, T.repairs, T.fireB, T.pelts, T.roads, T.liege - 1, vassalCount(k), T.threat,
                  T.births, T.deaths);
    int captives = 0;
    int rogues = 0, upright = 0, young = 0;  // adults with a thief's temperament / principled ones / traits still forming
    for (int i = 0; i < MAX_VILLAGERS; i++) {
      const Villager& v = W.v[i];
      if (v.alive && (v.flags & VF_CAPTIVE) && (T.outlaw ? v.aux == k : v.tribe == k)) captives++;
      if (!v.alive || v.tribe != k) continue;
      if (v.pers[1] == PT_YOUNG) { young++; continue; }
      if (v.ageDays < ADULT_DAYS) continue;
      if (hasPers(v, PT_PRINCIPLED)) upright++;
      else if (hasPers(v, PT_GREEDY) || hasPers(v, PT_DEVIOUS) || hasPers(v, PT_SOCIOPATH)) rogues++;
    }
    Serial.printf("    traits rogues %d principled %d forming %d   forest: foresters %d woodlot %d\n", rogues, upright, young,
                  jobs[J_FORESTER], woodlotOf(k));
    int mines = 0, goldMines = 0, vein = 0;
    for (int i = 0; i < MAX_BUILDINGS; i++)
      if (W.b[i].type == B_MINE && W.b[i].tribe == k && W.b[i].progress >= 100) { mines++; goldMines += W.b[i].pad; vein += W.b[i].age; }
    extern uint32_t boatStats[MAX_TRIBES][3];
    int docks = 0;
    for (int i = 0; i < MAX_BUILDINGS; i++) docks += W.b[i].type == B_DOCK && W.b[i].tribe == k && W.b[i].progress >= 100;
    Serial.printf("    mines %d (gold %d) vein %d  iron %d gold %u  miners %d smiths %d | docks %d fishers %d boat trips %lu landed %lu lost %lu\n",
                  mines, goldMines, vein, T.iron, T.gold, jobs[J_MINER], jobs[J_SMITH], docks, jobs[J_FISHER],
                  (unsigned long)boatStats[k][0], (unsigned long)boatStats[k][1], (unsigned long)boatStats[k][2]);
    Serial.printf("    larder grain %d veg %d fruit %d barley %d hops %d flour %d ale %d wine %d  diet %d/5 [%u %u %u %u %u]  "
                  "Mi%d Ba%d Br%d In%d\n",
                  T.grain, T.veg, T.fruit, T.barley, T.hops, T.flour, T.ale, T.wine, T.variety, T.eaten[0], T.eaten[1],
                  T.eaten[2], T.eaten[3], T.eaten[4], jobs[J_MILLER], jobs[J_BAKER], jobs[J_BREWER], jobs[J_INNKEEPER]);
    Serial.printf("    %s gold %u corrupt %d infamy %d cells %d/%d guards %d jailors %d bandits %d captives %d banditHits %d duel %d\n",
                  T.outlaw ? "OUTLAWS" : "law", T.gold, T.corruption, T.infamy, T.prisoners, T.cells, jobs[J_GUARD],
                  jobs[J_JAILOR], jobs[J_BANDIT], captives, T.banditHits, T.duelA ? 1 : 0);
    {
      int nb[B_COUNT] = {0}, irrig = 0;
      for (int i = 0; i < MAX_BUILDINGS; i++)
        if (W.b[i].tribe == k && W.b[i].type < B_COUNT && W.b[i].progress >= 100) nb[W.b[i].type]++;
      for (int i = 0; i < MAP_N; i++)
        irrig += (W.tiles[i].t & TF_MASK) == T_FARM && (W.tiles[i].t & TF_IRRIG) && (W.tiles[i].meta & 7) == k + 1;
      Serial.printf("    city water %d%% crowding %d fun %d golden %d truce %d | wells %d towers %d aqueduct %d sewers %d | "
                    "dance %d pit %d theatre %d brothel %d arena %d | irrigated %d/%d\n",
                    waterOf(k), densityOf(k), funOf(k), W.golden[k], W.truce[k], nb[B_WELL], nb[B_WATERTOWER],
                    nb[B_AQUEDUCT], nb[B_SEWER], nb[B_DANCEHALL], nb[B_PIT], nb[B_THEATRE], nb[B_BROTHEL], nb[B_ARENA],
                    irrig, T.farms);
      Serial.print("    bldg");
      for (int t = 1; t < B_COUNT; t++) if (nb[t]) Serial.printf(" %s:%d", buildingName(t), nb[t]);
      Serial.println();
      int pil = 0;
      for (int i = 0; i < MAX_VILLAGERS; i++) pil += W.v[i].alive && W.v[i].tribe == k && W.v[i].state == S_PILGRIM;
      int hw = W.ch.holyWar[k] - 1, hs = siteHolder(T.deity);
      Serial.printf("    church coffers %u clergy %d strife %d devotion %d zealous %d holywar %s (%d days) pilgrims out %d next %d"
                    " | %s held by %s | order %s monks %d\n",
                    W.ch.coffers[k], W.ch.clergy[k], W.ch.strife[k], T.devotion, zealous(k),
                    hw >= 0 && W.t[hw].alive ? W.t[hw].name : "-", W.ch.warDays[k], pil, W.ch.pilgrimCd[k],
                    siteName(T.deity), hs >= 0 ? W.t[hs].name : "nobody", orderOf(k) >= 0 ? orderName(orderOf(k)) : "-",
                    jobs[J_MONK]);
    }
  }
  {
    int used = 0;
    int ruins = 0, unowned = 0;
    for (int i = 0; i < MAX_BUILDINGS; i++) {
      used += W.b[i].type != B_NONE;
      ruins += W.b[i].type == B_RUIN;
      unowned += W.b[i].type != B_NONE && W.b[i].type != B_RUIN && W.b[i].tribe >= MAX_TRIBES;
    }
    Serial.printf("buildings %d/%d (ruins %d, unowned %d)\n", used, MAX_BUILDINGS, ruins, unowned);
  }
  extern void printDeathTally();
  printDeathTally();
}

static void handleSerial() {
  static char line[64];
  static int n = 0;
  while (Serial.available()) {
    char ch = Serial.read();
    if (ch == '\r') continue;
    if (ch != '\n' && n < 63) { line[n++] = ch; continue; }
    line[n] = 0; n = 0;
    if (!line[0]) continue;
    int a = 0, b = 0, c = 0, d = 0;
    switch (line[0]) {
      case 's': printStats(); break;
      case 'p': shotMode = true; break;
      case 'f':
        a = atoi(line + 1); if (a <= 0) a = 1;
        Serial.printf("fast-forward %d days...\n", a);
        { uint32_t t0 = millis(); simFastForwardDays(a); Serial.printf("done in %lu ms\n", (unsigned long)(millis() - t0)); }
        printStats();
        break;
      case 'n': newWorldRequested = true; break;
      case 'b': {  // balance test: save, simulate N days with yearly stats, then restore the saved world
        a = atoi(line + 1); if (a <= 0) a = 48;
        if (!saveWorld()) { Serial.println("save failed, aborting"); break; }
        Serial.printf("BALANCE TEST %d days (world restored afterwards)\n", a);
        g_sdQuiet = true;  // none of this goes in the island's archive
        if (strstr(line, "mix")) {  // b<days> mix: every town a different spirit (to see all the holy orders at work)
          int d = strstr(line, "alt") ? 3 : 0;  // (alt: start at the Storm, so the cathedral towns get the other orders)
          for (int k = 0; k < MAX_TRIBES; k++)
            if (isTown(k)) { W.t[k].deity = d++ % DE_COUNT; W.t[k].devotion = 70; }
          cityMetricsAll();
          Serial.println("(mixed faiths: each town a different spirit)");
          if (strstr(line, "orders")) testFoundOrders();  // b<days> mix orders: and every cathedral town gets its order now
        }
        for (int dd = 0; dd < a; dd += DAYS_PER_SEASON) {
          simFastForwardDays(imin(DAYS_PER_SEASON, a - dd));
          printStats();
        }
        int g0 = W.chronCount;
        for (int i = 0; i < g0; i++) {
          const Chron& e = W.chron[(W.chronHead + CHRON_N - g0 + i) % CHRON_N];
          Serial.printf("  day %u: %s\n", e.day, e.text);
        }
        if (loadWorld()) { tribeCounts(); cityMetricsAll(); uiInit(); Serial.println("BALANCE DONE, world restored"); }
        else Serial.println("BALANCE DONE, restore FAILED");
        g_sdQuiet = false;
        break;
      }
      case 'w': saveWorld(); break;
      case 'o': {  // look at something: o (a boat at sea, else a dock) / o1 (a mine) / os<d> (a holy site)
        extern void uiLookAt(int tx, int ty);
        int x = -1, y = -1;
        if (line[1] == 's') {  // os<d>: a holy site (0 Sun .. 5 Earth)
          int d = iclamp(atoi(line + 2), 0, DE_COUNT - 1);
          if (W.ch.siteX[d] != 255) { uiLookAt(W.ch.siteX[d], W.ch.siteY[d]); Serial.printf("looking at the %s\n", siteName(d)); }
          break;
        }
        bool mine = atoi(line + 1) == 1;
        for (int i = 0; i < MAX_BOATS && !mine && x < 0; i++)
          if (g_boats[i].active) { x = g_boats[i].px / TILE; y = g_boats[i].py / TILE; }
        for (int i = 0; i < MAX_BUILDINGS && x < 0; i++)
          if (W.b[i].type == (mine ? B_MINE : B_DOCK) && W.b[i].progress >= 100) { x = W.b[i].x; y = W.b[i].y; }
        if (x >= 0) { uiLookAt(x, y); Serial.printf("looking at %d,%d\n", x, y); }
        else Serial.println("nothing to look at");
        break;
      }
      case 'P': { extern void printProfile(); printProfile(); break; }
      case 'L':  // reload the last save (undo a fast-forward)
        if (loadWorld()) { tribeCounts(); cityMetricsAll(); uiInit(); Serial.println("world reloaded"); sdNote("reloaded the last save"); }
        else Serial.println("reload failed");
        break;
      case 'R':  // R: list the yearly backups on the SD card; R<year>: restore one (the island as it is goes to undo.bin)
        if (!line[1]) { extern void sdBackupList(); sdBackupList(); break; }
        {
          extern bool sdRestore(int year);
          a = atoi(line + 1);
          if (sdRestore(a) && loadWorld()) {
            tribeCounts(); cityMetricsAll(); uiInit();
            char msg[48];
            if (a > 0) snprintf(msg, sizeof(msg), "restored the backup of year %d", a);
            else snprintf(msg, sizeof(msg), "undid the last restore");
            sdNote(msg);
            Serial.printf("restored: year %d, %d villagers\n", curYear(), countAlive());
            sdMirror();  // the card's copy of the latest save follows the restore
          }
        }
        break;
      case 'G': { extern void sdShowLog(); sdShowLog(); break; }
      case 't': if (sscanf(line + 1, "%d %d", &a, &b) == 2) { uiTouch(true, a, b); uiTouch(false, a, b); } break;
      case 'l':
        if (sscanf(line + 1, "%d %d", &a, &b) == 2) {
          uiTouch(true, a, b);
          uint32_t t0 = millis(); while (millis() - t0 < 800) { uiTouch(true, a, b); delay(20); }
          uiTouch(false, a, b);
        }
        break;
      case 'd':
        if (sscanf(line + 1, "%d %d %d %d", &a, &b, &c, &d) == 4) {
          for (int i = 0; i <= 10; i++) uiTouch(true, a + (c - a) * i / 10, b + (d - b) * i / 10);
          uiTouch(false, c, d);
        }
        break;
      case 'g':
        for (int i = 0; i < W.chronCount; i++) {
          const Chron& e = W.chron[(W.chronHead + CHRON_N - W.chronCount + i) % CHRON_N];
          Serial.printf("  day %u: %s\n", e.day, e.text);
        }
        break;
      case 'i':
        W.set.pad[1] ^= 1;
        tft.invertDisplay(!W.set.pad[1]);
        Serial.printf("display inversion %s\n", W.set.pad[1] ? "off" : "on");
        break;
      case 'u': { extern void uiDebug(); uiDebug(); break; }
      case 'D': { extern void sdStatus(); sdStatus(); break; }
      case 'F':  // F FORMAT: format the SD card FAT32 (erases it)
        if (!strcmp(line, "F FORMAT")) { extern void sdFormat(); sdFormat(); }
        else Serial.println("to erase and format the SD card FAT32, send: F FORMAT");
        break;
      case 'v':  // volume: v0 off .. v4 high
        W.set.sound = iclamp(atoi(line + 1), 0, 4);
        audioSetVolume(W.set.sound);
        Serial.printf("sound level %d\n", W.set.sound);
        break;
      case 'a':  // play a test sound: a<id>
        a = atoi(line + 1);
        sfx(iclamp(a, 0, SFX_COUNT - 1));
        Serial.printf("sfx %d\n", a);
        break;
      case 'r': rawTouchLog = !rawTouchLog; Serial.printf("raw touch log %s\n", rawTouchLog ? "on" : "off"); break;
      case 'x': if (sscanf(line + 1, "%d", &a) == 1) { W.set.speed = iclamp(a, 1, 64); Serial.printf("speed x%d\n", W.set.speed); } break;
      case 'c':
        Serial.printf("touch cal: swap=%d x %d..%d y %d..%d\n", calSwap, calX0, calX1, calY0, calY1);
        break;
      case 'k': calibrateTouch(); break;
      case 'C': {  // C swap x0 x1 y0 y1  -> set & save calibration
        int sw;
        if (sscanf(line + 1, "%d %d %d %d %d", &sw, &a, &b, &c, &d) == 5) {
          calSwap = sw; calX0 = a; calX1 = b; calY0 = c; calY1 = d;
          saveCalibration();
        }
        Serial.printf("touch cal: swap=%d x %d..%d y %d..%d\n", calSwap, calX0, calX1, calY0, calY1);
        break;
      }
      case 'h': case '?':
        Serial.println("cmds: s stats | p screenshot | f<days> fast-forward | n new island | w save | t x y tap | l x y longpress | "
                       "d x0 y0 x1 y1 drag | g chronicle | r raw touch | x<n> speed | c minx maxx miny maxy");
        Serial.println("SD: D card status | G end of the chronicle file | R list backups | R<year> restore one | "
                       "R0 undo a restore | F FORMAT erase the card (FAT32)");
        break;
    }
  }
}

// ---------------------------------------------------------------- setup / loop
void setup() {
  Serial.begin(921600);
  Serial.setRxBufferSize(256);
  delay(100);
  Serial.println("\nMiniWorld booting");
  // RGB LED off (active low)
  pinMode(4, OUTPUT); digitalWrite(4, HIGH);
  pinMode(16, OUTPUT); digitalWrite(16, HIGH);
  pinMode(17, OUTPUT); digitalWrite(17, HIGH);

  tft.init();
  tft.setRotation(1);
  tft.invertDisplay(true);  // this CYD panel needs inversion; toggled from the console with 'i'
  tft.setSwapBytes(false);
  ledcSetup(7, 5000, 8);
  ledcAttachPin(TFT_BL, 7);
  ledcWrite(7, 255);
  splash("waking the island...");

  pinMode(T_CS, OUTPUT); digitalWrite(T_CS, HIGH);
  pinMode(T_IRQ, INPUT);
  tsPins();
  {
    // calibrate on first boot, or when a finger is held on the screen during boot
    bool haveCal = loadCalibration();
    bool held = false;
    int rx, ry;
    for (int i = 0; i < 40; i++) { if (readTouchRaw(rx, ry)) held = true; delay(20); }
    if (!haveCal || held) calibrateTouch();
    splash("waking the island...");
  }

  bandA = (uint16_t*)heap_caps_malloc(SCREEN_W * BAND_H * 2, MALLOC_CAP_DMA);
  bandB = (uint16_t*)heap_caps_malloc(SCREEN_W * BAND_H * 2, MALLOC_CAP_DMA);
  if (!bandA || !bandB || !pathInit()) {
    splash("out of memory!");
    Serial.println("FATAL: allocation failed");
    while (true) delay(1000);
  }
  tft.initDMA();
  renderInit();
  persistInit();
  { extern void sdInit(); sdInit(); }
  bool loaded = loadWorld(), fromSd = false;
  if (!loaded && sdReady()) {  // the chip lost its save (another program was flashed): the card has a copy
    splash("bringing the island back from the SD card...");
    loaded = fromSd = sdRecover() && loadWorld();
  }
  if (loaded) {
    ensureTraits();  // older saves had no personalities
    tribeCounts();
    cityMetricsAll();
    Serial.printf("Loaded island%s: year %d, %d villagers\n", fromSd ? " from the SD card" : "", curYear(), countAlive());
    if (fromSd) sdNote("the chip had lost its save; brought the island back from the card");
    uiInit();
  } else {
    splash("shaping a new island...");
    newWorld();
  }
  tribeCounts();
  tft.invertDisplay(!W.set.pad[1]);
  // A brownout reset means the USB supply can't feed the speaker amp: break the reset loop by
  // booting silent with a dimmer backlight. Sound can be turned back on from the menu.
  if (esp_reset_reason() == ESP_RST_BROWNOUT) {
    Serial.println("brownout reset detected: sound off, backlight dimmed");
    W.set.sound = 0;
    if (W.set.bright > 1) W.set.bright = 1;
    brownoutNotice = true;
  }
  applyBrightness(W.set.bright);
  if (W.set.speed < 1) W.set.speed = 1;
  Serial.printf("World struct %u bytes, free heap %u, largest block %u\n", (unsigned)sizeof(W), (unsigned)ESP.getFreeHeap(),
                (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
  Serial.println("type 'h' for console commands");
}

void loop() {
  static uint32_t last = millis();
  static uint32_t tickAcc = 0;  // in 1/1000 ticks
  static uint32_t lastSave = millis();
  static uint32_t lastCount = 0;
  static uint32_t fpsT = millis(), fpsN = 0;
  static bool touchDown = false;
  uint32_t now = millis();
  uint32_t dt = now - last;
  last = now;
  if (dt > 250) dt = 250;

  handleSerial();
  // start audio a little after boot so the amp's inrush doesn't stack on the display's
  static bool audioStarted = false;
  if (!audioStarted && now > 2500) {
    audioStarted = true;
    audioInit();
    tsPins();  // take GPIO25 back as the touch clock after the DAC setup
    audioSetVolume(W.set.sound);
    if (brownoutNotice) uiToast("Power dipped: sound off. Use a stronger USB port", 12000);
  }
  if (newWorldRequested) { newWorldRequested = false; newWorld(); }

  // touch (two samples must agree to count as down)
  int tx, ty;
  bool down = readTouch(tx, ty);
  if (down) {
    int tx2, ty2;
    if (readTouch(tx2, ty2) && abs(tx2 - tx) < 12 && abs(ty2 - ty) < 12) { tx = (tx + tx2) / 2; ty = (ty + ty2) / 2; }
    else down = touchDown;  // ignore a single glitchy sample
  }
  if (down || touchDown) uiTouch(down, tx, ty);
  touchDown = down;

  // simulation
  tickAcc += dt * TICKS_PER_SEC * W.set.speed;
  int ticks = tickAcc / 1000;
  tickAcc -= ticks * 1000;
  if (ticks > 60) { ticks = 60; tickAcc = 0; }
  for (int i = 0; i < ticks; i++) simTick();
  if (now - lastCount > 1000) { tribeCounts(); lastCount = now; }

  uiUpdate(now);
  uiAmbient(now);
  audioSetRain(W.rainTicks && !W.set.pad[0] && uiWorldVisible());
  renderUpdateFx(dt);

  if (shotMode) {
    shotMode = false;
    Serial.printf("SHOT %d %d\n", SCREEN_W, SCREEN_H);
    renderFrame(pushBandSerial, bandA, bandB);
    Serial.println("\nEND");
  } else {
    tft.startWrite();
    renderFrame(pushBand, bandA, bandB);
    tft.dmaWait();
    tft.endWrite();
  }

  // calm 20 fps cap
  uint32_t spent = millis() - now;
  if (spent < 50) delay(50 - spent);

  fpsN++;
  if (now - fpsT > 30000) {
    Serial.printf("fps %.1f  heap %u\n", fpsN * 1000.0f / (now - fpsT), (unsigned)ESP.getFreeHeap());
    fpsT = now; fpsN = 0;
  }
  sdTick(now);
  if (now - lastSave > 5UL * 60 * 1000 || g_saveRequested) {
    g_saveRequested = false;
    lastSave = now;
    saveWorld();
  }
}
