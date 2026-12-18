// MiniWorld simulation: villagers, tribes, economy, events, god powers
#include <Arduino.h>
#include "game.h"
#include <stdarg.h>
#include <stdio.h>

World W;

void uiOnChronicle();
static bool needsPeople(int k);
// law & outlaws (defined further down)
static bool crimeCommitted(int vi, int sev, const char* what);
static void resolveAmbush(int bi);
static void sackHideout(int si);
static void banish(int vi, const char* why);
static int fightStrength(const Villager& v);
static void bearAttack(Animal& a, int vi);
static void joinBand(int vi, int band);
static bool turnOutlaw(int k, bool exodus);
static int chooseBand(const Villager& v, bool mayFound);
static const Villager* ruler(int k);
static int celebrate(int k, bool grand);
int foundTribe(int x, int y, int parent, int settlers, bool withCamp);
static void recomputeTerritory(bool friction = true);
#define REACH_MIN 6
#define REACH_MAX 14
#define REACH_SHRINK_DAYS DAYS_PER_SEASON
static const uint8_t REACH_GROW[REACH_MAX - REACH_MIN + 1] = {0, 8, 10, 14, 18, 23, 28, 35, 42};
static const uint8_t REACH_HOLD[REACH_MAX - REACH_MIN + 1] = {0, 5, 7, 10, 13, 17, 21, 26, 32};

int reachOf(int k) {
  if (!isTown(k)) return REACH_MIN;
  int maxR = imin(REACH_MAX, REACH_MIN + W.t[k].era * 2);
  int r = W.reach[k];
  if (r < REACH_MIN || r > maxR) return maxR;
  return r;
}

static void initReach() {
  bool changed = false;
  for (int k = 0; k < MAX_TRIBES; k++) {
    if (!isTown(k)) { W.reach[k] = W.reachCd[k] = 0; continue; }
    if (W.reach[k] >= REACH_MIN && W.reach[k] <= REACH_MAX) continue;
    int maxR = imin(REACH_MAX, REACH_MIN + W.t[k].era * 2);
    int r = REACH_MIN;
    while (r < maxR && W.t[k].pop >= REACH_HOLD[r + 1 - REACH_MIN]) r++;
    W.reach[k] = (uint8_t)r;
    W.reachCd[k] = 0;
    changed = true;
  }
  if (changed) recomputeTerritory(false);
}

static void updateReach() {
  for (int k = 0; k < MAX_TRIBES; k++) {
    if (!isTown(k)) { W.reach[k] = W.reachCd[k] = 0; continue; }
    if (!W.t[k].settled) { W.reach[k] = REACH_MIN; W.reachCd[k] = 0; continue; }
    int maxR = imin(REACH_MAX, REACH_MIN + W.t[k].era * 2);
    int r = iclamp(W.reach[k] ? (int)W.reach[k] : maxR, REACH_MIN, maxR);
    int pop = W.t[k].pop;
    int grew = r;
    while (grew < maxR && pop >= REACH_GROW[grew + 1 - REACH_MIN]) grew++;
    if (grew > r) {
      W.reach[k] = (uint8_t)grew;
      W.reachCd[k] = 0;
      continue;
    }
    if (r > REACH_MIN && pop < REACH_HOLD[r - REACH_MIN]) {
      if (++W.reachCd[k] >= REACH_SHRINK_DAYS) { r--; W.reachCd[k] = 0; }
    } else if (W.reachCd[k]) {
      W.reachCd[k]--;
    }
    W.reach[k] = (uint8_t)r;
  }
}
int spawnAnimal(int type, int x, int y);
static int animalCount(int type);
#define SHEEP_CAP 40  // the island's flocks, all told: wild game and wolves need room in the animal table too

static const int8_t DX[8] = {1, 0, -1, 0, 1, -1, -1, 1};
static const int8_t DY[8] = {0, 1, 0, -1, 1, 1, -1, -1};

// =====================================================================================  chronicle
static bool s_milestone = false;
void chronicle(int tribe, int x, int y, const char* fmt, ...) {
  char full[160];  // the screen keeps 42 letters; the SD card keeps it all
  va_list ap; va_start(ap, fmt);
  vsnprintf(full, sizeof(full), fmt, ap);
  va_end(ap);
  Chron& c = W.chron[W.chronHead];
  c.day = (uint16_t)curDay();
  c.tribe = tribe < 0 ? 255 : tribe;
  c.x = x; c.y = y;
  strncpy(c.text, full, sizeof(c.text) - 1);
  c.text[sizeof(c.text) - 1] = 0;
  W.chronHead = (W.chronHead + 1) % CHRON_N;
  if (W.chronCount < CHRON_N) W.chronCount++;
  Serial.printf("[Y%d %s %d] %s\n", curYear(), seasonName(curSeason()), dayOfSeason(), full);
  sdLog(tribe, full, s_milestone);
  uiOnChronicle();
}
// the turning points of the island's story: kept for the History screen long after the chronicle has moved on
void milestone(int tribe, int x, int y, const char* fmt, ...) {
  char text[160];
  va_list ap; va_start(ap, fmt);
  vsnprintf(text, sizeof(text), fmt, ap);
  va_end(ap);
  s_milestone = true;
  chronicle(tribe, x, y, "%s", text);
  s_milestone = false;
  W.mile[W.mileHead] = W.chron[(W.chronHead + CHRON_N - 1) % CHRON_N];
  W.mileHead = (W.mileHead + 1) % MILE_N;
  if (W.mileCount < MILE_N) W.mileCount++;
}
// an older save: pick the turning points out of what the chronicle still remembers
void seedMilestones() {
  static const char* const keys[] = {"has grown into", " found ", "is no more", "House ", "succeeds", "bends the knee",
                                     "swears fealty", "strikes gold", "Long live", "Crime grips", "year of storms",
                                     "claims the bounty", "line becomes"};
  for (int n = W.chronCount - 1; n >= 0; n--) {  // oldest first
    const Chron& e = W.chron[(W.chronHead + CHRON_N - 1 - n) % CHRON_N];
    bool key = false;
    for (const char* k : keys) key |= strstr(e.text, k) != nullptr;
    if (!key || strstr(e.text, "Fire")) continue;
    W.mile[W.mileHead] = e;
    W.mileHead = (W.mileHead + 1) % MILE_N;
    if (W.mileCount < MILE_N) W.mileCount++;
  }
}
// each town's population, once a season
static void histSample() {
  HistSample& s = W.hist[W.histHead];
  for (int k = 0; k < MAX_TRIBES; k++) {
    bool town = W.t[k].alive && !W.t[k].outlaw;
    s.pop[k] = town ? (uint8_t)imin(255, W.t[k].pop) : 0;
    s.col[k] = town ? W.t[k].color + 1 : 0;
  }
  W.histSeason = (uint16_t)(curDay() / DAYS_PER_SEASON);
  W.histHead = (W.histHead + 1) % HIST_N;
  if (W.histCount < HIST_N) W.histCount++;
  sdHistory();
}

// =====================================================================================  pathfinding
static uint16_t* bfsQ;
static uint8_t* bfsVis;
static uint8_t* bfsDir;
static uint8_t bfsStamp;

bool pathInit() {
  bfsQ = (uint16_t*)malloc(MAP_N * 2);
  bfsVis = (uint8_t*)malloc(MAP_N);
  bfsDir = (uint8_t*)malloc(MAP_N);
  if (!bfsQ || !bfsVis || !bfsDir) return false;
  memset(bfsVis, 0, MAP_N);
  bfsStamp = 0;
  return true;
}

typedef bool (*Pred)(int x, int y, void* ctx);

extern uint32_t prof[12];
static int bfsInner(int sx, int sy, Pred pred, void* ctx, int maxNodes);
static int bfs(int sx, int sy, Pred pred, void* ctx, int maxNodes) {
  uint32_t t0 = micros();
  int r = bfsInner(sx, sy, pred, ctx, maxNodes);
  prof[8] += micros() - t0; prof[9]++;
  return r;
}
static int bfsInner(int sx, int sy, Pred pred, void* ctx, int maxNodes) {
  if (++bfsStamp == 0) { memset(bfsVis, 0, MAP_N); bfsStamp = 1; }
  int qh = 0, qt = 0;
  int s = sy * MAP_W + sx;
  bfsQ[qt++] = s; bfsVis[s] = bfsStamp; bfsDir[s] = 255;
  while (qh < qt) {
    int i = bfsQ[qh++];
    prof[11]++;
    int x = i % MAP_W, y = i / MAP_W;
    if (pred(x, y, ctx)) return i;
    if (qt >= maxNodes) continue;
    for (int d = 0; d < 8; d++) {
      int nx = x + DX[d], ny = y + DY[d];
      if (!passable(nx, ny)) continue;
      if (d >= 4 && (!passable(x + DX[d], y) || !passable(x, y + DY[d]))) continue;
      int j = ny * MAP_W + nx;
      if (bfsVis[j] == bfsStamp) continue;
      bfsVis[j] = bfsStamp; bfsDir[j] = d; bfsQ[qt++] = j;
    }
  }
  return -1;
}

static void buildPath(Villager& v, int target) {
  static uint8_t tmp[512];
  int n = 0, i = target;
  while (bfsDir[i] != 255 && n < 512) {
    uint8_t d = bfsDir[i];
    tmp[n++] = d;
    int x = i % MAP_W - DX[d], y = i / MAP_W - DY[d];
    i = y * MAP_W + x;
  }
  int len = imin(n, VPATH_MAX);
  for (int k = 0; k < len; k++) v.path[k] = tmp[n - 1 - k];
  v.pathLen = len; v.pathPos = 0;
  v.tx = target % MAP_W; v.ty = target / MAP_W;
}

struct XY { int x, y; };
static bool pAt(int x, int y, void* c) { XY* p = (XY*)c; return x == p->x && y == p->y; }

// Most trips cross open ground: walk straight (diagonal first, then along the axis) when nothing is in the way,
// which is also a shortest 8-way path. Only fall back to the flood-fill search when blocked.
static bool tryDirect(Villager& v, int x, int y) {
  if (cheb(v.x, v.y, x, y) > VPATH_MAX) return false;
  int cx = v.x, cy = v.y, n = 0;
  while ((cx != x || cy != y) && n < VPATH_MAX) {
    int dx = x > cx ? 1 : (x < cx ? -1 : 0), dy = y > cy ? 1 : (y < cy ? -1 : 0);
    int nx = cx + dx, ny = cy + dy;
    if (!passable(nx, ny)) return false;
    if (dx && dy && (!passable(nx, cy) || !passable(cx, ny))) return false;  // no squeezing between corners
    int d = 0;
    while (d < 8 && !(DX[d] == dx && DY[d] == dy)) d++;
    v.path[n++] = d;
    cx = nx; cy = ny;
  }
  if (cx != x || cy != y) return false;
  v.pathLen = n; v.pathPos = 0;
  return true;
}

static bool goTo(Villager& v, int x, int y) {
  v.tx = x; v.ty = y;
  if (v.x == x && v.y == y) { v.pathLen = v.pathPos = 0; return true; }
  if (tryDirect(v, x, y)) return true;
  XY p = {x, y};
  int t = bfs(v.x, v.y, pAt, &p, MAP_N);
  if (t < 0) return false;
  buildPath(v, t);
  return true;
}

// A failed search (no ripe field, no blight, nothing to pave...) is remembered per tribe for a short while, so the
// next twenty villagers who look for the same thing don't each flood 2000 tiles to learn the same answer.
// (Profiling showed pathfinding was ~90% of the sim's time, mostly searches that found nothing.)
static Pred failPred[16];
static uint32_t failUntil[MAX_TRIBES][16];
static int predSlot(Pred p) {
  for (int i = 0; i < 16; i++) {
    if (failPred[i] == p) return i;
    if (!failPred[i]) { failPred[i] = p; return i; }
  }
  return -1;
}

static bool goFind(Villager& v, Pred pred, void* ctx, int maxNodes) {
  int slot = v.tribe < MAX_TRIBES ? predSlot(pred) : -1;
  if (slot >= 0) {
    int32_t left = (int32_t)(failUntil[v.tribe][slot] - W.tick);
    if (left > 0 && left < 200) return false;
  }
  int t = bfs(v.x, v.y, pred, ctx, maxNodes);
  if (t < 0) {
    if (slot >= 0) failUntil[v.tribe][slot] = W.tick + 40 + rndi(30);
    return false;
  }
  buildPath(v, t);
  return true;
}

static inline bool isMoving(const Villager& v) { return v.x != v.nx || v.y != v.ny || v.pathPos < v.pathLen; }
// in a cell, or held by outlaws
static inline bool inCustody(const Villager& v) { return v.flags & (VF_JAILED | VF_CAPTIVE); }
// busy with something that mustn't be interrupted (custody, a duel, a journey, an escort, an ambush, a raid)
static inline bool unavailable(const Villager& v) {
  return inCustody(v) || v.state == S_DUEL || v.state == S_AMBUSH || v.state == S_ESCORT || v.state == S_MIGRATE || v.state == S_ATSEA ||
         v.state == S_RAID_GO || v.state == S_RAID_BACK || v.state == S_TRADE_GO || v.state == S_TRADE_BACK ||
         v.state == S_PILGRIM;
}

// =====================================================================================  relations
static void relAdd(int a, int b, int d) {
  if (a == b || a >= MAX_TRIBES || b >= MAX_TRIBES) return;
  if (W.t[a].outlaw || W.t[b].outlaw) { W.rel[a][b] = W.rel[b][a] = -100; return; }  // no one befriends outlaws
  int r = iclamp(W.rel[a][b] + d, -100, 100);
  W.rel[a][b] = W.rel[b][a] = (int8_t)r;
}

// =====================================================================================  buildings
struct BInfo { uint8_t wood, stone, minEra, cap, tech; };  // tech: required Tech or 255
static const BInfo BI[B_COUNT] = {
    {0, 0, 0, 0, 255},                 // NONE
    {0, 0, 0, 4, 255},                 // CENTER
    {4, 0, 0, 3, 255},                 // TENT
    {10, 0, 0, 4, 255},                // HUT
    {8, 10, 0, 6, TC_MASONRY},         // HOUSE
    {14, 0, 1, 0, 255},                // STORE
    {2, 10, 0, 0, TC_STONEWORK},       // WELL
    {14, 12, 0, 0, TC_SMITHING},       // WORKSHOP
    {16, 8, 0, 0, TC_CURRENCY},        // MARKET
    {16, 30, 0, 0, TC_THEOLOGY},       // TEMPLE
    {6, 20, 3, 0, TC_MASONRY},         // TOWER
    {10, 4, 0, 0, TC_HERBALISM},       // CLINIC
    {14, 24, 0, 0, TC_MEDICINE},       // HOSPITAL
    {16, 6, 0, 0, TC_WRITING},         // SCHOOL
    {12, 0, 0, 0, TC_HUSBANDRY},       // PASTURE
    {14, 0, 0, 0, TC_BOATS},           // DOCK
    {0, 0, 0, 0, 255},                 // RUIN
    {14, 20, 0, 4, TC_WEAPONRY},       // BARRACKS (soldiers bunk there)
    {18, 12, 2, 0, TC_WRITING},        // LIBRARY
    {12, 24, 0, 0, TC_SANITATION},     // BATHHOUSE
    {10, 20, 2, 0, TC_MASONRY},        // JAIL (6 cells)
    {10, 40, 4, 0, TC_MASONRY},        // DUNGEON (a city's jail, rebuilt: 20 cells)
    {12, 24, 4, 3, TC_SMITHING},       // GUARDHOUSE (city guards bunk there)
    {0, 0, 0, 0, 255},                 // HIDEOUT (an outlaw camp and its stash)
    {16, 8, 1, 0, TC_STONEWORK},       // GRANARY (grain, vegetables and apples keep)
    {20, 10, 2, 0, TC_MILLING},        // WINDMILL (grain -> flour)
    {12, 14, 2, 0, TC_MILLING},        // BAKERY (flour -> bread)
    {16, 10, 1, 0, TC_BREWING},        // BREWERY (barley + hops -> ale)
    {14, 8, 1, 0, TC_BREWING},         // WINERY (apples -> wine)
    {18, 8, 1, 0, TC_BREWING},         // TAVERN
    {6, 0, 0, 0, TC_HUSBANDRY},        // ORCHARD (apple trees: fruit in autumn)
    {14, 6, 1, 0, TC_SMITHING},        // MINE (dug into a foothill at the mountain face: iron, or with luck gold)
    {10, 24, 3, 0, TC_ENGINEERING},    // WATER TOWER (a cistern on stilts: water close at hand for fires and fields)
    {20, 60, 4, 0, TC_AQUEDUCTS},      // AQUEDUCT (running water for a whole city)
    {10, 40, 4, 0, TC_PLUMBING},       // SEWERS (plumbing: the filth is carried away)
    {18, 6, 2, 0, TC_BREWING},         // DANCE HALL
    {10, 4, 2, 0, 255},                // FIGHT PIT
    {24, 20, 3, 0, TC_DRAMA},          // THEATRE
    {16, 6, 3, 0, TC_CURRENCY},        // BROTHEL
    {20, 80, 4, 0, TC_ENGINEERING},    // ARENA (a city's great games)
    {30, 60, 4, 0, TC_THEOLOGY},       // CATHEDRAL (a city's temple rebuilt with the church's gold; counts as a temple)
    {24, 30, 4, 0, TC_THEOLOGY},       // MONASTERY (a holy order's house; the church pays)
};
// what the newer works cost the treasury on top of the materials
#define CATHEDRAL_GOLD 500  // from the church's coffers, not the treasury
#define MONASTERY_GOLD 250
static int bGold(int type) {
  switch (type) {
    case B_WATERTOWER: return 40;
    case B_AQUEDUCT: return 300;
    case B_SEWER: return 400;
    case B_DANCEHALL: return 60;
    case B_PIT: return 30;
    case B_THEATRE: return 150;
    case B_BROTHEL: return 60;
    case B_ARENA: return 500;
    default: return 0;
  }
}

#define TB(t) (1u << (t))
const TechInfo techInfo[TC_COUNT] = {
    {"Stonework", 100, 0, FL_CRAFT, "Wells; miners haul more"},
    {"Herbalism", 120, 0, FL_LORE, "Clinic & doctors"},
    {"Husbandry", 140, 0, FL_FOOD, "Pasture & herders"},
    {"Writing", 160, 0, FL_LORE, "School, library, teachers"},
    {"Masonry", 200, TB(TC_STONEWORK), FL_CRAFT, "Stone houses, towers"},
    {"Irrigation", 180, TB(TC_STONEWORK), FL_FOOD, "Bigger harvests"},
    {"Boatbuilding", 180, 0, FL_FOOD, "Docks & boats"},
    {"Theology", 220, TB(TC_WRITING), FL_LORE, "Temple & priests"},
    {"Currency", 240, TB(TC_WRITING), FL_CRAFT, "Market, richer caravans"},
    {"Smithing", 260, TB(TC_MASONRY), FL_CRAFT, "Workshop, smiths & mines"},
    {"Medicine", 520, TB(TC_HERBALISM) | TB(TC_WRITING), FL_LORE, "Hospital & surgeons"},
    {"Road building", 440, TB(TC_MASONRY), FL_CRAFT, "Paved roads"},
    {"Astronomy", 640, TB(TC_THEOLOGY) | TB(TC_WRITING), FL_LORE, "Faster research, weather lore"},
    {"Engineering", 800, TB(TC_SMITHING) | TB(TC_ROADS), FL_CRAFT, "Master builders; cities"},
    {"Preservation", 900, TB(TC_HUSBANDRY), FL_FOOD, "Smoked & salted food keeps"},
    {"Tanning", 700, TB(TC_HUSBANDRY), FL_FOOD, "Hides from game, warm furs"},
    {"Crop rotation", 1600, TB(TC_IRRIGATION), FL_FOOD, "Richer fields, less blight"},
    {"Mysticism", 1100, TB(TC_THEOLOGY), FL_LORE, "Seers foretell storms"},
    {"Alchemy", 2800, TB(TC_MYSTICISM) | TB(TC_HERBALISM), FL_LORE, "Elixirs: cures, long lives"},
    {"Occultism", 4800, TB(TC_ALCHEMY) | TB(TC_ASTRONOMY), FL_LORE, "Rites that calm the storms"},
    {"Weaponry", 1200, TB(TC_SMITHING), FL_WAR, "Barracks & soldiers"},
    {"Tactics", 2800, TB(TC_WEAPONRY) | TB(TC_WRITING), FL_WAR, "Disciplined soldiers"},
    {"Fortification", 4400, TB(TC_TACTICS) | TB(TC_ENGINEERING), FL_WAR, "Walls: raiders fear the town"},
    {"Sanitation", 3600, TB(TC_ENGINEERING) | TB(TC_MEDICINE), FL_CRAFT, "Bathhouse, cleaner streets"},
    {"Feudal law", 2400, TB(TC_CURRENCY), FL_CRAFT, "Courts, vassals & fealty"},
    {"Milling", 600, TB(TC_MASONRY), FL_FOOD, "Windmill & bakery: bread"},
    {"Brewing", 500, TB(TC_HUSBANDRY), FL_FOOD, "Hops, brewery, winery, tavern"},
    {"Aqueducts", 2600, TB(TC_ENGINEERING) | TB(TC_MASONRY), FL_CRAFT, "Running water (cities)"},
    {"Plumbing", 4000, TB(TC_AQUEDUCTS) | TB(TC_SANITATION), FL_CRAFT, "Sewers: far less sickness"},
    {"Drama", 1500, TB(TC_WRITING) | TB(TC_CURRENCY), FL_LORE, "Theatre & players"},
};

static bool canBuild(int k, int type) {
  const Tribe& T = W.t[k];
  return T.era >= BI[type].minEra && (BI[type].tech == 255 || hasTech(T, BI[type].tech));
}

static inline bool bUsable(const Building& b) { return b.type && b.type != B_RUIN && (b.progress >= 100 || b.ntype); }

int placeBuilding(int type, int tribe, int x, int y, bool complete) {
  if (!inMap(x, y)) return -1;
  for (int i = 0; i < MAX_BUILDINGS; i++)
    if (W.b[i].type == B_NONE) {
      Tile& t = tileAt(x, y);
      if (t.bld) return -1;
      Building& b = W.b[i];
      b.type = type; b.tribe = tribe; b.x = x; b.y = y;
      b.progress = complete ? 100 : 0; b.hp = 100; b.ntype = 0; b.age = 0; b.fire = 0;
      t.bld = i + 1;
      uint8_t tt = t.t & TF_MASK;
      if (tt == T_FOREST || tt == T_FARM || tt == T_ASH || tt == T_FIRE) setTerr(x, y, T_GRASS);
      t.t &= ~(TF_BUSH | TF_RESERVED);
      if (tribe < MAX_TRIBES) t.meta = (t.meta & ~7) | (tribe + 1);
      return i;
    }
  return -1;
}

static void ruinBuilding(int i) {
  Building& b = W.b[i];
  for (int k = 0; k < MAX_VILLAGERS; k++) if (W.v[k].home == i + 1) W.v[k].home = 0;
  for (int k = 0; k < MAX_TRIBES; k++) if (W.t[k].project == i + 1) W.t[k].project = 0;
  b.type = B_RUIN; b.ntype = 0; b.progress = 100; b.age = 0; b.tribe = 255; b.fire = 0;
}

// the worst-kept building of a tribe below a condition threshold (-1 none)
static int worstBuilding(int k, int below) {
  int bi = -1, bh = below;
  for (int i = 0; i < MAX_BUILDINGS; i++) {
    const Building& b = W.b[i];
    if (b.tribe != k || !b.type || b.type == B_RUIN || b.progress < 100 || b.fire) continue;
    if (b.hp < bh) { bh = b.hp; bi = i; }
  }
  return bi;
}

static void removeBuilding(int i) {
  Building& b = W.b[i];
  if (inMap(b.x, b.y)) tileAt(b.x, b.y).bld = 0;
  memset(&b, 0, sizeof(b));
}

static int countB(int k, int type) {
  int n = 0;
  for (int i = 0; i < MAX_BUILDINGS; i++) {
    const Building& b = W.b[i];
    if (b.tribe == k && bUsable(b) && (b.type == type || (type == B_TEMPLE && b.type == B_CATHEDRAL))) n++;
  }
  return n;
}
static inline bool tribeHas(int k, int type) { return countB(k, type) > 0; }
// can a field be watered by a ditch? Open water, a well or a water tower close by, or a city's aqueduct
static bool irrigable(int k, int x, int y) {
  if (k >= MAX_TRIBES || !hasTech(W.t[k], TC_IRRIGATION)) return false;
  for (int yy = y - 3; yy <= y + 3; yy++)
    for (int xx = x - 3; xx <= x + 3; xx++)
      if (inMap(xx, yy) && terr(xx, yy) == T_WATER) return true;
  for (int i = 0; i < MAX_BUILDINGS; i++) {
    const Building& b = W.b[i];
    if (b.tribe != k || b.progress < 100) continue;
    int d = cheb(b.x, b.y, x, y);
    if (((b.type == B_WELL || b.type == B_WATERTOWER) && d <= 3) || (b.type == B_AQUEDUCT && d <= 10)) return true;
  }
  return false;
}
// a water tower within reach: fires are fought (and fields watered) from it
static bool waterNear(int x, int y, int r) {
  for (int i = 0; i < MAX_BUILDINGS; i++) {
    const Building& b = W.b[i];
    if (b.type == B_WATERTOWER && b.progress >= 100 && cheb(b.x, b.y, x, y) <= r) return true;
  }
  return false;
}

struct PlaceCtx { int tribe, cx, cy, rmin, rmax; bool forest; };
static bool pBuildSite(int x, int y, void* c) {
  PlaceCtx* p = (PlaceCtx*)c;
  int d = cheb(x, y, p->cx, p->cy);
  if (d < p->rmin || d > p->rmax) return false;
  const Tile& t = tileAt(x, y);
  if (t.bld) return false;
  uint8_t tt = t.t & TF_MASK;
  if (!(tt == T_GRASS || tt == T_SAND || (p->forest && tt == T_FOREST))) return false;
  if ((t.meta >> 3) >= 10 || (t.t & TF_ROAD)) return false;  // keep the roads open
  uint8_t o = t.meta & 7;
  if (o && o != p->tribe + 1) return false;
  int nb = 0;
  for (int d8 = 0; d8 < 8; d8++) {
    int nx = x + DX[d8], ny = y + DY[d8];
    if (!inMap(nx, ny)) return false;
    if (tileAt(nx, ny).bld) nb++;
    if (isWater(terr(nx, ny))) return false;
  }
  return nb <= 2 && holySiteAt(x, y) < 0;
}

static int findBuildSite(int k, int rmin, int rmax) {
  Tribe& T = W.t[k];
  PlaceCtx p = {k, T.cx, T.cy, rmin, rmax, false};
  int i = bfs(T.cx, T.cy, pBuildSite, &p, 1400);
  if (i < 0) { p.forest = true; i = bfs(T.cx, T.cy, pBuildSite, &p, 1400); }
  return i;
}

static bool pDockSite(int x, int y, void* c) {
  PlaceCtx* p = (PlaceCtx*)c;
  int d = cheb(x, y, p->cx, p->cy);
  if (d < 2 || d > p->rmax) return false;
  const Tile& t = tileAt(x, y);
  uint8_t tt = t.t & TF_MASK;
  if (t.bld || (tt != T_GRASS && tt != T_SAND) || (t.t & TF_ROAD)) return false;
  uint8_t o = t.meta & 7;
  if ((o && o != p->tribe + 1) || holySiteAt(x, y) >= 0) return false;
  static const int8_t d4[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
  for (auto& q : d4) {
    int nx = x + q[0], ny = y + q[1];
    if (inMap(nx, ny) && terr(nx, ny) == T_WATER) return true;
  }
  return false;
}

// a mine goes into a foothill at the foot of the mountains, on our land or unclaimed ground
static bool pMineSite(int x, int y, void* c) {
  PlaceCtx* p = (PlaceCtx*)c;
  if (cheb(x, y, p->cx, p->cy) > p->rmax) return false;
  const Tile& t = tileAt(x, y);
  if (t.bld || (t.t & (TF_MASK | TF_RESERVED)) != T_HILL) return false;
  uint8_t o = t.meta & 7;
  if (o && o != p->tribe + 1) return false;
  bool face = false;
  for (int d = 0; d < 8; d++) {
    int nx = x + DX[d], ny = y + DY[d];
    if (!inMap(nx, ny)) continue;
    if (tileAt(nx, ny).bld) return false;
    face |= terr(nx, ny) == T_MOUNTAIN;
  }
  return face && holySiteAt(x, y) < 0;
}
static int findMineSite(int k, int rmax) {
  Tribe& T = W.t[k];
  PlaceCtx p = {k, T.cx, T.cy, 0, rmax, false};
  return bfs(T.cx, T.cy, pMineSite, &p, 2200);
}

static int findDockSite(int k, int rmax) {
  Tribe& T = W.t[k];
  PlaceCtx p = {k, T.cx, T.cy, 2, rmax, false};
  return bfs(T.cx, T.cy, pDockSite, &p, 2500);
}

// =====================================================================================  villagers
int countAlive() {
  int n = 0;
  for (int i = 0; i < MAX_VILLAGERS; i++) n += W.v[i].alive;
  return n;
}

// =====================================================================================  personality
static bool persOk(int a, int b) { return a != b && persOpposite(a) != b; }

// Children take after their parents: a trait both parents share is passed on 75% of the time,
// otherwise each slot has a fair chance to come from either parent. The rest is chance.
void rollTraits(Villager& c, const Villager* mom, const Villager* dad) {
  int pick[2] = {-1, -1}, n = 0;
  if (mom && dad) {
    for (int i = 0; i < 2 && n < 2; i++) {
      int t = mom->pers[i];
      if (hasPers(*dad, t) && rndi(100) < 75) pick[n++] = t;
    }
  }
  const Villager* par[2] = {mom, dad};
  for (int p = 0; p < 2 && n < 2; p++)
    if (par[p] && rndi(100) < 35) {
      int t = par[p]->pers[rndi(2)];
      if (n == 0 || persOk(pick[0], t)) pick[n++] = t;
    }
  int guard = 0;
  while (n < 2 && guard++ < 100) {
    int t = rndi(PT_COUNT);
    if (n == 0 || persOk(pick[0], t)) pick[n++] = t;
  }
  if (n < 2 || !persOk(pick[0], pick[1])) { pick[0] = PT_CURIOUS; pick[1] = PT_OPTIMIST; }
  c.pers[0] = pick[0]; c.pers[1] = pick[1];
  if (c.ageDays < ADULT_DAYS) c.pers[1] = PT_YOUNG;  // born with one; the world they grow up in shapes the other
}

// How well two people get along: kindred spirits like each other, opposites grate.
int compat(const Villager& a, const Villager& b) {
  int s = 0;
  for (int i = 0; i < 2; i++) {
    if (a.pers[i] >= PT_COUNT) continue;                  // not formed yet
    if (hasPers(b, a.pers[i])) s += 2;                    // shared trait
    if (hasPers(b, persOpposite(a.pers[i]))) s -= 3;      // opposing trait
  }
  // values that clash between people
  const Villager* pr[2] = {&a, &b};
  for (int k = 0; k < 2; k++) {
    const Villager& x = *pr[k];
    const Villager& y = *pr[1 - k];
    if (hasPers(x, PT_PRINCIPLED) && (hasPers(y, PT_SLY) || hasPers(y, PT_GREEDY) || hasPers(y, PT_SOCIOPATH))) s -= 2;
    if (hasPers(x, PT_NURTURING) && hasPers(y, PT_SOCIOPATH)) s -= 2;
    if (hasPers(x, PT_CHARMING) || hasPers(x, PT_EMPATHIC)) s += 1;  // easy to like
    if (hasPers(x, PT_QUARREL) || hasPers(x, PT_SOCIOPATH)) s -= 1;  // hard to like
  }
  return iclamp(s, -8, 6);
}

// how well each personality trait suits each job (-2..+2); a villager's talent is the sum for both traits
static const int8_t TALENT[J_COUNT][PT_COUNT] = {
    //            Nur Sly Str Cur Pio Brv Lzy Dil Grd Qrl Chr Clv Hdy Sck Rst Grn Rck Cal Emp Soc Opt Pes Pat Imp Pri Dev
    /*NONE   */ {0},
    /*FARMER */ {0, 0, 1, 0, 0, 0, -1, 1, 0, 0, 0, 0, 0, 0, -1, 2, 0, 0, 0, 0, 0, 0, 1, -1, 0, 0},
    /*WOOD   */ {0, 0, 2, 0, 0, 0, -1, 1, 0, 1, 0, 0, 1, -1, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0},
    /*MINER  */ {0, 0, 2, 0, 0, 0, -1, 1, 0, 0, 0, 0, 1, -2, 0, 0, -1, 1, 0, 0, 0, 0, 0, 0, 0, 0},
    /*BUILDER*/ {0, 0, 1, 0, 0, 0, -2, 1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, -1, 0, 0},
    /*FISHER */ {0, 0, 0, 0, 0, 0, 1, 0, 0, -1, 0, 0, 1, 0, -1, 0, 0, 0, 0, 0, 0, 0, 2, -2, 0, 0},
    /*HUNTER */ {-1, 1, 0, 0, 0, 2, -1, 0, 0, 1, 0, 0, 0, 0, 1, 0, 1, 0, -1, 1, 0, 0, 0, 0, 0, 0},
    /*GATHER */ {0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0},
    /*TRADER */ {0, 2, 0, 0, 0, 0, -1, 0, 1, -2, 2, 0, 0, 0, 1, 0, 0, 1, 1, 1, 1, -1, 0, 0, 0, 1},
    /*ELDER  */ {0},
    /*CHILD  */ {0},
    /*DOCTOR */ {2, 0, 0, 1, 0, 0, -1, 0, -1, -1, 0, 2, 0, -1, 0, 0, -1, 1, 2, -2, 0, 0, 1, 0, 0, 0},
    /*SURGEON*/ {1, 0, 0, 0, 0, 1, -1, 0, 0, 0, 0, 2, 0, -1, 0, 0, -2, 2, 1, 0, 0, 0, 0, 0, 0, 0},
    /*TEACHER*/ {2, 0, 0, 1, 0, 0, -1, 0, 0, -2, 1, 1, 0, 0, -1, 0, 0, 0, 1, -2, 0, 0, 2, -2, 1, 0},
    /*PRIEST */ {2, 2, 0, 0, 2, 0, 0, 0, -1, -2, 1, 0, 0, 0, -1, 0, 0, 0, 1, 0, 1, 0, 0, 0, 1, 1},
    /*HERDER */ {1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, -1, 2, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0},
    /*SMITH  */ {0, 0, 2, 0, 0, 0, -1, 1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0},
    /*SOLDIER*/ {-1, 0, 2, 0, 0, 2, -1, 1, 0, 1, 0, 0, 1, -2, 0, 0, 0, 1, -1, 1, 0, 0, 0, -1, 1, 0},
    /*SCHOLAR*/ {0, 0, 0, 2, 1, 0, -1, 1, 0, -1, 0, 2, 0, 0, -2, 0, -1, 1, 0, 0, 0, 0, 2, -2, 0, 0},
    /*GUARD  */ {0, 0, 2, 0, 0, 2, -1, 1, -1, 0, 0, 1, 1, -1, 0, 0, -1, 1, 0, 0, 0, 0, 1, -1, 2, -2},
    /*JAILOR */ {-1, 0, 2, 0, 0, 1, -1, 1, 0, 1, 0, 0, 1, 0, 0, 0, 0, 1, -2, 1, 0, 1, 1, 0, 0, 0},
    /*BANDIT */ {-1, 2, 2, 0, 0, 2, 0, 0, 1, 1, 0, 0, 1, -1, 1, 0, 2, 0, -1, 2, 0, 0, 0, 0, -2, 2},
    //            Nur Sly Str Cur Pio Brv Lzy Dil Grd Qrl Chr Clv Hdy Sck Rst Grn Rck Cal Emp Soc Opt Pes Pat Imp Pri Dev
    /*MILLER */ {0, 0, 2, 0, 0, 0, -1, 1, 0, 0, 0, 0, 1, 0, -1, 0, 0, 1, 0, 0, 0, 0, 1, -1, 0, 0},
    /*BAKER  */ {1, 0, 0, 0, 0, 0, -1, 2, 0, -1, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 1, -1, 0, 0},
    /*BREWER */ {0, 0, 0, 1, 0, 0, -1, 0, 0, 0, 0, 1, 0, 0, 0, 1, -1, 1, 0, 0, 0, 0, 2, -2, 0, 0},
    /*INNKEEP*/ {0, 1, 0, 0, 0, 0, 0, 0, 1, -2, 2, 0, 0, 0, 0, 0, 0, 0, 1, -1, 1, -1, 1, -1, 0, 0},
    /*FOREST */ {1, 0, 1, 1, 0, 0, -1, 1, 0, 0, 0, 0, 1, 0, -1, 2, -1, 1, 0, 0, 0, 0, 2, -2, 0, 0},
    /*MONK   */ {1, -1, 0, 1, 2, 0, -1, 1, -2, -1, 0, 0, 0, 0, -2, 0, -1, 0, 1, -2, 0, 0, 2, -1, 1, -2},
};

int talent(const Villager& v, int job) {
  if (job < 0 || job >= J_COUNT) return 0;
  int a = v.pers[0], b = v.pers[1];
  if (a == b || a >= PT_COUNT) return 0;
  return TALENT[job][a] + (b < PT_COUNT ? TALENT[job][b] : 0);  // apprentices have only the one trait so far
}

// work duration scaled by talent and temperament
static int workScale(const Villager& v, int job, int dur) {
  int pct = 100 - talent(v, job) * 10;
  if (hasPers(v, PT_LAZY)) pct += 15;
  if (hasPers(v, PT_DILIGENT)) pct -= 10;
  if (hasPers(v, PT_RECKLESS) || hasPers(v, PT_IMPATIENT)) pct -= 10;  // rush the job
  if (v.edu >= EDU_EDUCATED) pct -= 20;
  return dur * iclamp(pct, 50, 160) / 100;
}

// repair villagers with missing or invalid traits
void ensureTraits() {
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    Villager& v = W.v[i];
    if (!v.alive) continue;
    bool young = v.pers[1] == PT_YOUNG && v.ageDays < ADULT_DAYS && v.pers[0] < PT_COUNT;
    if (!young && (v.pers[0] >= PT_COUNT || v.pers[1] >= PT_COUNT || !persOk(v.pers[0], v.pers[1])))
      rollTraits(v, nullptr, nullptr);
    if (v.partner) {
      const Villager& p = W.v[v.partner - 1];
      if (!p.alive || p.partner != i + 1 || p.tribe != v.tribe) v.partner = 0;
    }
  }
}

int spawnVillager(int tribe, int x, int y, int ageDays) {
  for (int i = 0; i < MAX_VILLAGERS; i++)
    if (!W.v[i].alive) {
      Villager& v = W.v[i];
      memset(&v, 0, sizeof(v));
      v.alive = 1; v.tribe = tribe;
      v.flags = (rnd() & 1) ? VF_FEMALE : 0;
      v.x = v.nx = v.tx = x; v.y = v.ny = v.ty = y;
      v.health = 100; v.hunger = 0;
      v.ageDays = ageDays;
      v.seed = (uint16_t)rnd();
      rollTraits(v, nullptr, nullptr);
      v.job = ageDays < ADULT_DAYS ? J_CHILD : (ageDays >= ELDER_DAYS ? J_ELDER : J_GATHER);
      v.state = S_IDLE;
      return i;
    }
  return -1;
}

static void releaseTarget(Villager& v) {
  if ((v.state == S_TOWORK || v.state == S_WORK) && inMap(v.tx, v.ty)) tileAt(v.tx, v.ty).t &= ~TF_RESERVED;
}

// diagnostics: deaths by cause since boot (serial 's')
static const char* const deathCauses[] = {"old age", "sickness", "hunger", "infant fever", "wolves", "a wolf", "the storm",
                                          "a skirmish", "a raid", "a fight", "an accident", "lightning", "prison",
                                          "execution", "trial by combat", "an ambush", "a bear", "bandits", "a cave-in",
                                          "the sea", "the pit"};
static const int NCAUSE = sizeof(deathCauses) / sizeof(deathCauses[0]);
static uint16_t deathTally[NCAUSE + 1];
void printDeathTally() {
  Serial.print("deaths:");
  for (int c = 0; c < NCAUSE; c++) if (deathTally[c]) Serial.printf(" %s %u,", deathCauses[c], deathTally[c]);
  Serial.printf(" other %u\n", deathTally[NCAUSE]);
}

static void bequeath(int vi);
static void killVillager(int i, const char* cause) {
  Villager& v = W.v[i];
  if (!v.alive) return;
  {
    int c = 0;
    while (c < NCAUSE && strcmp(cause, deathCauses[c])) c++;
    deathTally[c]++;
  }
  releaseTarget(v);
  Tribe& T = W.t[v.tribe];
  char nm[12]; villagerName(v, nm);
  int age = ageYears(v);
  bequeath(i);  // the purse passes to the family
  v.alive = 0;
  if (v.partner) { Villager& p = W.v[v.partner - 1]; if (p.partner == i + 1) p.partner = 0; v.partner = 0; }  // widowed
  T.deaths++; W.totalDeaths++;
  if (T.leader == i + 1) {
    if (T.outlaw) chronicle(v.tribe, v.x, v.y, "Captain %s died (%s)", nm, cause);
    else chronicle(v.tribe, v.x, v.y, "%s %s of %s died (%s)", rulerTitle(v.tribe), nm, T.name, cause);
    T.leader = 0;
    if (g_follow == i) uiOnVillagerDied(i);
  } else if (g_follow == i) {
    chronicle(v.tribe, v.x, v.y, "%s of %s died (%s), %d", nm, T.name, cause, age);
    uiOnVillagerDied(i);
  } else if (age >= 58 && !strcmp(cause, "old age")) {
    chronicle(v.tribe, v.x, v.y, "Elder %s of %s passed, %d", nm, T.name, age);
  }
  if (!strcmp(cause, "sickness") && T.outbreak) T.outbreak++;
  if (tileOnScreen(v.x, v.y)) { fxTile(FX_SKULL, v.x, v.y); sfx(SFX_DEATH); }
}

static int speedOf(const Villager& v) {
  int s = 26;
  if (v.job == J_CHILD) s = 20;
  else if (v.job == J_ELDER) s = 17;
  if (v.flags & VF_SICK) s = s * 2 / 3;
  if (v.state == S_RAID_GO || v.state == S_RAID_BACK || v.state == S_AMBUSH) s = 32;
  if (v.state == S_TRADE_GO || v.state == S_TRADE_BACK || v.state == S_ESCORT) s = 29;
  if (v.state == S_PILGRIM) s = 24;
  if (v.flags & (VF_JAILED | VF_CAPTIVE)) s = 22;  // in chains
  if (v.flags & VF_STRANGER) s = 17;  // a weary castaway on the last cumbersome path
  uint8_t t = terr(v.nx, v.ny);
  if (t == T_FOREST || t == T_HILL) s = s * 3 / 4;
  else if (t == T_MOUNTAIN) s /= 2;
  const Tile& nt = tileAt(v.nx, v.ny);
  if ((nt.t & TF_ROAD) && nt.res >= 70) s = s * 8 / 5;           // paved road in good repair
  else if ((nt.t & TF_ROAD) || ((nt.t & TF_MASK) != T_FARM && wear(v.nx, v.ny) >= 14)) s = s * 5 / 4;  // rutted road / worn path
  if (W.stormTicks) s = s * 3 / 4;                                // leaning into the gale
  return s;
}

static int jobCount(int k, int job) {
  int n = 0;
  for (int i = 0; i < MAX_VILLAGERS; i++) n += W.v[i].alive && W.v[i].tribe == k && W.v[i].job == job;
  return n;
}
static inline bool educated(const Villager& v) { return v.edu >= EDU_EDUCATED; }

static void addWear(int x, int y) {
  Tile& t = tileAt(x, y);
  uint8_t tt = t.t & TF_MASK;
  if (tt != T_GRASS && tt != T_SAND) return;
  uint8_t w = t.meta >> 3;
  if (w < 31 && rndi(5) == 0) t.meta = (t.meta & 7) | ((w + 1) << 3);
  if (w > 12 && (t.t & TF_BUSH)) t.t &= ~TF_BUSH;
}

static void stepMove(Villager& v) {
  if (v.x == v.nx && v.y == v.ny) {
    if (v.pathPos >= v.pathLen) return;
    uint8_t d = v.path[v.pathPos++];
    int nx = v.x + DX[d], ny = v.y + DY[d];
    if (!passable(nx, ny)) { v.pathLen = v.pathPos = 0; return; }
    v.nx = nx; v.ny = ny; v.sub = 0;
    if (DX[d] < 0) v.flags |= VF_FLIP; else if (DX[d] > 0) v.flags &= ~VF_FLIP;
  }
  int spd = speedOf(v);
  if (v.x != v.nx && v.y != v.ny) spd = spd * 181 / 256;
  int s = v.sub + imax(spd, 4);
  if (s >= 256) { v.x = v.nx; v.y = v.ny; v.sub = 0; addWear(v.x, v.y); }
  else v.sub = s;
}

static int storeFor(int k, int x, int y, int* ox, int* oy) {
  int best = 1 << 20, bi = -1;
  for (int i = 0; i < MAX_BUILDINGS; i++) {
    const Building& b = W.b[i];
    if (b.tribe != k || !bUsable(b) || (b.type != B_CENTER && b.type != B_STORE)) continue;
    int d = cheb(x, y, b.x, b.y);
    if (d < best) { best = d; bi = i; }
  }
  if (bi >= 0) { *ox = W.b[bi].x; *oy = W.b[bi].y; }
  else { *ox = W.t[k].cx; *oy = W.t[k].cy; }
  return bi;
}

static void homeFor(const Villager& v, int* ox, int* oy) {
  if (v.home) {
    const Building& b = W.b[v.home - 1];
    if (bUsable(b) && b.tribe == v.tribe) { *ox = b.x; *oy = b.y; return; }
  }
  *ox = W.t[v.tribe].cx; *oy = W.t[v.tribe].cy;
}

static int16_t* stockOf(Tribe& T, uint8_t r) {
  switch (r) {
    case R_WOOD: return &T.wood;
    case R_STONE: return &T.stone;
    case R_PELT: return &T.pelts;
    case R_GRAIN: return &T.grain;
    case R_VEG: return &T.veg;
    case R_FRUIT: return &T.fruit;
    case R_ALE: return &T.ale;
    case R_WINE: return &T.wine;
    case R_BARLEY: return &T.barley;
    case R_HOPS: return &T.hops;
    case R_IRON: return &T.iron;
    default: return &T.food;  // food and fish
  }
}
static inline void eat(Tribe& T, int group, int amt) { T.eaten[group] = (uint16_t)imin(60000, T.eaten[group] + amt); }
static void deposit(Tribe& T, uint8_t r, int amt) {
  if (amt <= 0 || r == R_NONE) return;
  int16_t* s = stockOf(T, r);
  *s = (int16_t)imin(*s + amt, 30000);
  if (r == R_FISH) eat(T, FG_FISH, amt);       // goes straight into the pot
  else if (r == R_FOOD) eat(T, FG_MEAT, amt);  // game, mutton, salted provisions
}
// what a load of each good is worth in trade (a load of food = 1)
static int goodValue(uint8_t r) {
  static const uint8_t v[R_COUNT] = {0, 1, 1, 1, 1, 5, 1, 1, 2, 3, 5, 1, 2, 3};
  if (r == R_PELT) return curSeason() == WINTER || curSeason() == AUTUMN ? 6 : 4;
  return r < R_COUNT ? v[r] : 1;
}

// iron a town wants on hand: tools for its smiths, arms for its soldiers and guards
static int ironWanted(const Tribe& T, int k) {
  int w = (countB(k, B_WORKSHOP) ? 12 : 0) + T.soldiers * 2 + jobCount(k, J_GUARD) * 2;
  return w ? w + 6 : 0;
}

static void wander(Villager& v, int ax, int ay, int r, uint8_t st) {
  for (int tries = 0; tries < 8; tries++) {
    int x = ax + rndi(2 * r + 1) - r, y = ay + rndi(2 * r + 1) - r;
    if (!passable(x, y)) continue;
    if (goTo(v, x, y)) { v.state = st; v.timer = 20 + rndi(50); v.stuck = 0; return; }
  }
  v.state = S_WANDER; v.timer = 30; v.tx = v.x; v.ty = v.y; v.pathLen = v.pathPos = 0;
}

// ---- work predicates
static int g_predTribe;
static bool ownerOk(int x, int y) { uint8_t o = owner(x, y); return o == 0 || o == g_predTribe + 1; }
static bool pWood(int x, int y, void*) {
  const Tile& t = tileAt(x, y);
  return (t.t & TF_MASK) == T_FOREST && !(t.t & TF_RESERVED) && t.res >= 120 && !t.bld && holySiteAt(x, y) < 0;
}
// ---- forestry. Woods on a town's own land only grow back if someone tends them (recounted daily; not saved)
static uint8_t foresters[MAX_TRIBES];
// ---- the holy orders (a monastery in the town; the order follows the town's spirit). Cached: refreshed daily
static int8_t s_order[MAX_TRIBES] = {-1, -1, -1, -1, -1, -1, -1};
static const char* const ORDER_NAMES[DE_COUNT] = {"Dawn Brothers", "Wavewalkers", "Green Hermits", "Storm Guard",
                                                  "Moon Scribes", "Stonebrothers"};
const char* orderName(int d) { return d >= 0 && d < DE_COUNT ? ORDER_NAMES[d] : "?"; }
int orderOf(int k) { return k >= 0 && k < MAX_TRIBES ? s_order[k] : -1; }
static void refreshOrders() {
  for (int k = 0; k < MAX_TRIBES; k++) s_order[k] = -1;
  for (int i = 0; i < MAX_BUILDINGS; i++) {
    const Building& b = W.b[i];
    if (b.type == B_MONASTERY && b.progress >= 100 && isTown(b.tribe)) s_order[b.tribe] = W.t[b.tribe].deity % DE_COUNT;
  }
}
static inline bool warriorMonk(const Villager& v) { return v.job == J_MONK && v.tribe < MAX_TRIBES && s_order[v.tribe] == DE_STORM; }
static uint16_t woodlot[MAX_TRIBES];  // forest tiles on the tribe's own land
int woodlotOf(int k) { return k >= 0 && k < MAX_TRIBES ? woodlot[k] : 0; }
// ---- city life (recomputed daily): the bigger and denser the town, the harder it is to keep clean, healthy and happy
static uint16_t townLand[MAX_TRIBES];  // the town's own open ground (not fields, woods or water): its footprint
static uint8_t s_water[MAX_TRIBES];    // clean water: % of the people a well, tower or aqueduct can serve
static uint8_t s_dens[MAX_TRIBES];     // people per 100 tiles of town
static uint8_t s_fun[MAX_TRIBES];      // cheer from the dance halls, pits, theatres, brothels and arenas open today
static int8_t s_vice[MAX_TRIBES];      // crime the pits and brothels bring (less what the theatre calms)
static uint8_t s_venue[MAX_TRIBES];    // venues open today: 1 dance hall, 2 pit, 4 theatre, 8 brothel, 16 arena
enum { VN_DANCE = 1, VN_PIT = 2, VN_THEATRE = 4, VN_BROTHEL = 8, VN_ARENA = 16 };
int waterOf(int k) { return k >= 0 && k < MAX_TRIBES ? s_water[k] : 100; }
int densityOf(int k) { return k >= 0 && k < MAX_TRIBES ? s_dens[k] : 0; }
int funOf(int k) { return k >= 0 && k < MAX_TRIBES ? s_fun[k] : 0; }
bool goldenAge(int k) { return k >= 0 && k < MAX_TRIBES && W.golden[k]; }
// old growth that can be thinned without felling the tree
static bool pOldWood(int x, int y, void*) {
  const Tile& t = tileAt(x, y);
  return (t.t & TF_MASK) == T_FOREST && !(t.t & TF_RESERVED) && t.res >= 230 && !t.bld && ownerOk(x, y) && holySiteAt(x, y) < 0;
}
// open ground on our own land, out past the houses, to plant: next to the woods, or well out of town
static bool pPlant(int x, int y, void*) {
  const Tile& t = tileAt(x, y);
  uint8_t tt = t.t & TF_MASK;
  if (t.bld || (t.t & (TF_RESERVED | TF_ROAD | TF_BUSH)) || !(tt == T_GRASS || tt == T_ASH)) return false;
  if ((t.meta & 7) != g_predTribe + 1 || (t.meta >> 3) >= 2) return false;  // ours, and not a footpath
  const Tribe& T = W.t[g_predTribe];
  int d = cheb(x, y, T.cx, T.cy);
  if (d < 6) return false;
  int trees = 0, fields = 0;
  for (int k = 0; k < 8; k++) {
    int nx = x + DX[k], ny = y + DY[k];
    if (!inMap(nx, ny)) continue;
    const Tile& n = tileAt(nx, ny);
    if (n.bld) return false;  // not against a building
    uint8_t nt = n.t & TF_MASK;
    trees += nt == T_FOREST;
    fields += nt == T_FARM;
  }
  if (fields && trees < 3) return false;  // leave the farmers room
  return trees >= 2 || d >= 9;
}
static bool pStone(int x, int y, void*) {
  const Tile& t = tileAt(x, y);
  return (t.t & TF_MASK) == T_HILL && !(t.t & TF_RESERVED) && t.res > 0 && !t.bld;
}
static bool pBerry(int x, int y, void*) {
  int s = curSeason();
  if (s != SUMMER && s != AUTUMN) return false;
  const Tile& t = tileAt(x, y);
  return (t.t & (TF_MASK | TF_BUSH | TF_RESERVED)) == (T_GRASS | TF_BUSH) && t.res >= 150 && !t.bld;
}
static bool pShore(int x, int y, void*) {
  const Tile& t = tileAt(x, y);
  if ((t.t & TF_RESERVED) || t.bld || (t.t & TF_MASK) == T_MOUNTAIN) return false;
  for (int d = 0; d < 4; d++) {
    int nx = x + DX[d], ny = y + DY[d];
    if (inMap(nx, ny) && terr(nx, ny) == T_WATER && tileAt(nx, ny).res >= 40) return true;
  }
  return false;
}
static bool pRipe(int x, int y, void*) {
  const Tile& t = tileAt(x, y);
  return (t.t & TF_MASK) == T_FARM && !(t.t & TF_RESERVED) && t.res == CROP_RIPE && ownerOk(x, y);
}
static bool pBlight(int x, int y, void*) {
  const Tile& t = tileAt(x, y);
  return (t.t & TF_MASK) == T_FARM && !(t.t & TF_RESERVED) && t.res == CROP_BLIGHT && ownerOk(x, y);
}
static bool pSow(int x, int y, void*) {
  const Tile& t = tileAt(x, y);
  return (t.t & TF_MASK) == T_FARM && !(t.t & TF_RESERVED) && t.res == 0 && ownerOk(x, y);
}
static bool pTill(int x, int y, void* c) {
  PlaceCtx* p = (PlaceCtx*)c;
  int d = cheb(x, y, p->cx, p->cy);
  if (d < 2 || d > p->rmax) return false;
  const Tile& t = tileAt(x, y);
  if (t.bld || (t.t & (TF_MASK | TF_BUSH | TF_RESERVED)) != T_GRASS) return false;
  if ((t.meta >> 3) >= 6 || !ownerOk(x, y) || holySiteAt(x, y) >= 0) return false;
  if (d <= 4) return true;
  for (int k = 0; k < 4; k++) {
    int nx = x + DX[k], ny = y + DY[k];
    if (inMap(nx, ny) && terr(nx, ny) == T_FARM) return true;
  }
  return false;
}

static bool canPlant() {
  int s = curSeason();
  return s == SPRING || (s == SUMMER && dayOfSeason() <= DAYS_PER_SEASON / 2);
}

static void startWork(Villager& v, uint8_t task, int dur) {
  dur = workScale(v, v.job, dur);  // talent, temperament and schooling
  v.task = task;
  v.state = S_TOWORK;
  v.timer = dur;
  v.stuck = 0;
  tileAt(v.tx, v.ty).t |= TF_RESERVED;
}

static int nearestBuildingOf(int k, int type, int x, int y) {
  int best = 1 << 20, bi = -1;
  for (int i = 0; i < MAX_BUILDINGS; i++) {
    const Building& b = W.b[i];
    if (b.tribe != k || b.type != type || b.progress < 100) continue;
    int d = cheb(x, y, b.x, b.y);
    if (d < best) { best = d; bi = i; }
  }
  return bi;
}

// professions that work at a building (doctor at the clinic, teacher at the school ...)
static bool goStation(Villager& v, int type, int dur, uint8_t task = 0) {
  int b = nearestBuildingOf(v.tribe, type, v.x, v.y);
  if (b < 0 || !goTo(v, W.b[b].x, W.b[b].y)) return false;
  dur = workScale(v, v.job, dur);
  v.task = task; v.state = S_TOWORK; v.timer = dur; v.stuck = 0;
  return true;
}

// a well-trodden path worth paving, or one of our roads that needs new cobbles
static bool pPave(int x, int y, void*) {
  const Tile& t = tileAt(x, y);
  uint8_t tt = t.t & TF_MASK;
  if (!(tt == T_GRASS || tt == T_SAND) || (t.t & TF_RESERVED) || t.bld || (t.meta & 7) != g_predTribe + 1) return false;
  if (t.t & TF_ROAD) return t.res < 130;
  return (t.meta >> 3) >= 12;
}
static bool pRoadRepair(int x, int y, void* c) {
  const Tile& t = tileAt(x, y);
  return (t.t & TF_ROAD) && t.res < 90 && pPave(x, y, c);
}

// fields by crop, per tribe (recounted daily; not saved)
static uint8_t cropCount[MAX_TRIBES][CR_COUNT];

static inline bool depletes(int c) { return c == CR_WHEAT || c == CR_BARLEY || c == CR_HOPS; }
static inline bool restores(int c) { return c == CR_TURNIP || c == CR_BEET; }

// What to sow on this field: whatever the town is shortest of, but a tired field gets turnips or beets,
// and a town that knows crop rotation never plants the same family twice running.
static int chooseCrop(const Villager& v, const Tile& t) {
  const Tribe& T = W.t[v.tribe];
  int k = v.tribe, pop = imax(4, T.pop), last = cropOf(t), soil = soilOf(t);
  bool rot = hasTech(T, TC_ROTATION);
  bool wise = rot || hasPers(v, PT_GREEN) || hasPers(v, PT_CLEVER) || hasPers(v, PT_PATIENT);
  if (soil <= 1 && (wise ? true : rndi(2))) return rndi(2) ? CR_TURNIP : CR_BEET;  // let it recover
  int w[CR_COUNT] = {0};
  auto need = [&](int have, int target) { return iclamp((target - have) * 100 / imax(1, target), 0, 100); };
  w[CR_WHEAT] = 30 + need(T.grain, pop * 12);
  int vegW = 25 + need(T.veg, pop * 6);
  w[CR_TURNIP] = w[CR_CARROT] = w[CR_CABBAGE] = w[CR_BEET] = vegW;
  bool brewing = hasTech(T, TC_BREWING) && countB(k, B_BREWERY);
  // a brewery takes three barley to every hop
  w[CR_BARLEY] = brewing ? 25 + need(T.barley, pop + 30) : (T.barley < pop ? 5 : 0);
  w[CR_HOPS] = brewing ? 5 + need(T.hops, 15) / 2 : 0;
  for (int c = 1; c < CR_COUNT; c++) {
    w[c] = w[c] * 8 / (8 + cropCount[k][c]);                       // spread the planting around
    if (rot && depletes(c) && depletes(last)) w[c] /= 3;           // rotate: no grain after grain
    if (rot && c == last) w[c] /= 2;
  }
  int best = CR_WHEAT, bw = -1;
  for (int c = 1; c < CR_COUNT; c++) {
    if (w[c] <= 0) continue;  // nobody wants it (no hops without a brewery)
    int s = w[c] + rndi(w[c] / 3 + 1);
    if (s > bw) { bw = s; best = c; }
  }
  return best;
}

// an orchard of ours with apples still on the trees
static int ripeOrchard(int k, int x, int y) {
  int best = -1, bd = 1 << 20;
  for (int i = 0; i < MAX_BUILDINGS; i++) {
    const Building& b = W.b[i];
    if (b.tribe != k || b.type != B_ORCHARD || b.progress < 100 || b.pad < 3) continue;
    int d = cheb(x, y, b.x, b.y);
    if (d < bd) { bd = d; best = i; }
  }
  return best;
}

static bool decideFarmer(Villager& v) {
  Tribe& T = W.t[v.tribe];
  g_predTribe = v.tribe;
  // blight first: burn the sick crop before it spreads
  if (goFind(v, pBlight, nullptr, 1800)) { startWork(v, TASK_BLIGHT, 30); return true; }
  if (goFind(v, pRipe, nullptr, 1800)) { startWork(v, 1, 40); return true; }
  // autumn: the apples are in
  if (curSeason() == AUTUMN) {
    int o = ripeOrchard(v.tribe, v.x, v.y);
    if (o >= 0 && goTo(v, W.b[o].x, W.b[o].y)) {
      v.task = 5; v.aux = o; v.state = S_TOWORK; v.timer = workScale(v, J_FARMER, 40); v.stuck = 0;
      return true;
    }
  }
  if (canPlant()) {
    if (goFind(v, pSow, nullptr, 1800)) { startWork(v, 2, 25); return true; }
    int wanted = T.pop * 3 / 2 + 2;
    if (T.farms < wanted) {
      PlaceCtx p = {v.tribe, T.cx, T.cy, 2, reachOf(v.tribe) + 1, false};
      if (goFind(v, pTill, &p, 1800)) { startWork(v, 3, 50); return true; }
    }
  }
  return false;
}

// nearest game; wolves count as much closer than they are (hunters go after them first)
static int nearestAnimal(int x, int y, int maxd, bool wolvesOnly = false) {
  int best = maxd + 1, bi = -1;
  for (int i = 0; i < MAX_ANIMALS; i++) {
    const Animal& a = W.a[i];
    if (!a.alive || a.type == A_SHEEP || a.type == A_BEAR) continue;  // sheep belong to someone; bears are left well alone
    if (wolvesOnly && a.type != A_WOLF) continue;
    int d = cheb(x, y, a.x, a.y);
    if (d > maxd) continue;
    if (a.type == A_WOLF) d = imax(0, d - 8);
    if (d < best) { best = d; bi = i; }
  }
  return bi;
}
static int wolvesNear(int x, int y, int r) {
  int n = 0;
  for (int i = 0; i < MAX_ANIMALS; i++) n += W.a[i].alive && W.a[i].type == A_WOLF && cheb(x, y, W.a[i].x, W.a[i].y) <= r;
  return n;
}

static void goDeliver(Villager& v) {
  int sx, sy;
  storeFor(v.tribe, v.x, v.y, &sx, &sy);
  if (goTo(v, sx, sy)) { v.state = S_DELIVER; v.stuck = 0; }
  else { v.carryAmt = 0; v.state = S_IDLE; }
}

static void goHome(Villager& v) {
  int hx, hy;
  homeFor(v, &hx, &hy);
  if (goTo(v, hx, hy)) { v.state = S_GOHOME; v.stuck = 0; }
  else { v.state = S_SLEEP; v.flags |= VF_HIDDEN; }
}

static int firefighters(int k, int bi) {
  int n = 0;
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    const Villager& o = W.v[i];
    n += o.alive && o.tribe == k && o.task == TASK_FIRE && o.aux == bi && (o.state == S_TOWORK || o.state == S_WORK);
  }
  return n;
}

// can the tribe afford to mend this building? (a plank, or a stone for stone buildings)
static bool canRepair(const Tribe& T, const Building& b) { return isStoneB(b.type) ? T.stone >= 1 : T.wood >= 1; }

static bool goRepair(Villager& v, int bi) {
  if (bi < 0 || !canRepair(W.t[v.tribe], W.b[bi]) || !goTo(v, W.b[bi].x, W.b[bi].y)) return false;
  v.task = TASK_REPAIR; v.aux = bi; v.state = S_TOWORK; v.timer = workScale(v, J_BUILDER, 45); v.stuck = 0;
  return true;
}

static inline bool outdoorJob(int j) {
  return j == J_FARMER || j == J_WOOD || j == J_MINER || j == J_FISHER || j == J_GATHER || j == J_HUNTER || j == J_HERDER ||
         j == J_BUILDER || j == J_CHILD || j == J_FORESTER;
}

// =====================================================================================  fishing boats
Boat g_boats[MAX_BOATS];
uint32_t boatStats[MAX_TRIBES][3];  // trips, fish landed, boats lost (since boot; for the serial status)

bool boatOut(int dockIdx) {
  for (const Boat& b : g_boats) if (b.active && b.dock == dockIdx) return true;
  return false;
}
static bool atSea(int vi) {
  for (const Boat& b : g_boats) if (b.active && b.crew == vi) return true;
  return false;
}
// boats stay in harbour through the winter, in a storm, and late in the day
static bool sailingWeather(const Tribe& T) {
  if (curSeason() == WINTER || W.stormTicks || dayFrac() > 0.50f) return false;
  if (stormYear() && hasTech(T, TC_MYSTICISM) && rndi(2)) return false;  // the seers warned of the storms this year
  return true;
}
// a dock in our harbour whose boat is tied up
static int freeDock(int k, int x, int y) {
  int best = -1, bd = 1 << 20;
  for (int i = 0; i < MAX_BUILDINGS; i++) {
    const Building& b = W.b[i];
    if (b.type != B_DOCK || b.tribe != k || b.progress < 100 || boatOut(i)) continue;
    int d = cheb(x, y, b.x, b.y);
    if (d < bd) { bd = d; best = i; }
  }
  return best;
}
// open water all the way from the harbour to the fishing ground
static bool clearPassage(int x0, int y0, int x1, int y1) {
  int n = imax(abs(x1 - x0), abs(y1 - y0));
  for (int s = 1; s <= n; s++) {
    int x = x0 + (x1 - x0) * s / n, y = y0 + (y1 - y0) * s / n;
    if (!inMap(x, y) || !isWater(terr(x, y))) return false;
  }
  return true;
}
// put to sea from the dock the fisher is standing on (false: nowhere to go, so fish from the dock instead)
static bool launchBoat(Villager& v, int vi, int dock) {
  const Building& d = W.b[dock];
  int slot = -1;
  for (int i = 0; i < MAX_BOATS; i++) if (!g_boats[i].active) { slot = i; break; }
  if (slot < 0 || boatOut(dock)) return false;
  int hx = -1, hy = -1;
  for (int q = 0; q < 4; q++) {
    int nx = d.x + DX[q], ny = d.y + DY[q];
    if (inMap(nx, ny) && terr(nx, ny) == T_WATER) { hx = nx; hy = ny; break; }
  }
  if (hx < 0) return false;
  // the best of a few likely grounds out past the shallows; deep water holds the most fish
  int gx = -1, gy = -1, gs = -1;
  for (int tries = 0; tries < 40; tries++) {
    int x = hx + rndi(23) - 11, y = hy + rndi(23) - 11;
    if (!inMap(x, y) || cheb(x, y, hx, hy) < 4 || !isWater(terr(x, y)) || !clearPassage(hx, hy, x, y)) continue;
    int s = tileAt(x, y).res + (terr(x, y) == T_DEEP ? 40 : 0) + rndi(30);
    if (s > gs) { gs = s; gx = x; gy = y; }
  }
  if (gx < 0) return false;
  Boat& b = g_boats[slot];
  b.active = 1; b.phase = 0; b.dock = dock; b.crew = vi; b.timer = 0; b.catchAmt = 0;
  b.hx = hx; b.hy = hy; b.gx = gx; b.gy = gy;
  b.px = hx * TILE; b.py = hy * TILE;
  releaseTarget(v);
  v.state = S_ATSEA; v.flags |= VF_HIDDEN; v.task = 6; v.pathLen = v.pathPos = 0;
  return true;
}
// back at the dock (or ashore after a restart): out of the boat with whatever they caught
static void comeAshore(Villager& v, int amt) {
  v.flags &= ~VF_HIDDEN;
  v.state = S_IDLE; v.task = 0;
  if (amt > 0) { v.carry = R_FISH; v.carryAmt = (uint8_t)imin(255, amt); }
}
static void boatsTick() {
  for (Boat& b : g_boats) {
    if (!b.active) continue;
    Villager& v = W.v[b.crew % MAX_VILLAGERS];
    if (!v.alive || v.state != S_ATSEA) { b.active = 0; continue; }  // the fisher died out there (or was called away)
    Tribe& T = W.t[v.tribe];
    // a storm catches them out: run for home, and pray
    if (W.stormTicks && b.phase != 2) { b.phase = 2; b.catchAmt /= 2; }
    if (W.stormTicks && rndi(700) == 0) {
      char nm[12]; villagerName(v, nm);
      chronicle(v.tribe, b.px / TILE, b.py / TILE, "A boat of %s was lost at sea with %s", T.name, nm);
      if (tileOnScreen(b.px / TILE, b.py / TILE)) fxTile(FX_SPLASH, b.px / TILE, b.py / TILE);
      b.active = 0;
      if (v.tribe < MAX_TRIBES) boatStats[v.tribe][2]++;
      killVillager(b.crew, "the sea");
      continue;
    }
    if (b.phase == 1) {  // nets out
      if (b.timer && dayFrac() < 0.72f) { b.timer--; continue; }
      // the sea takes the odd boat even on a fair day: a squall, a rogue wave (worse in a year of storms)
      if (chance((stormYear() ? 6 : 2) * (hasPers(v, PT_RECKLESS) ? 2 : 1))) {
        char nm[12]; villagerName(v, nm);
        chronicle(v.tribe, b.gx, b.gy, "A boat of %s was lost at sea with %s", T.name, nm);
        b.active = 0;
        if (v.tribe < MAX_TRIBES) boatStats[v.tribe][2]++;
        killVillager(b.crew, "the sea");
        continue;
      }
      Tile& g = tileAt(b.gx, b.gy);
      int amt = 10 + T.era * 2 + (W.rainTicks ? 2 : 0) + talent(v, J_FISHER);
      if (g.res < 80) amt /= 2;  // fished out
      if (b.timer) amt = amt * 2 / 3;  // called home early
      g.res -= imin((int)g.res, 60);
      b.catchAmt = (uint8_t)imax(1, amt);
      b.phase = 2;
      if (tileOnScreen(b.gx, b.gy)) fxTile(FX_SPLASH, b.gx, b.gy);
      continue;
    }
    int tx = (b.phase == 0 ? b.gx : b.hx) * TILE, ty = (b.phase == 0 ? b.gy : b.hy) * TILE;
    if (W.tick & 1) {  // under sail: half a pixel a tick
      b.px += b.px < tx ? 1 : (b.px > tx ? -1 : 0);
      b.py += b.py < ty ? 1 : (b.py > ty ? -1 : 0);
    }
    if (b.px != tx || b.py != ty) continue;
    if (b.phase == 0) { b.phase = 1; b.timer = 120 + rndi(120); continue; }
    // home: tie up and haul the catch ashore
    b.active = 0;
    comeAshore(v, b.catchAmt);
    if (v.tribe < MAX_TRIBES) { boatStats[v.tribe][0]++; boatStats[v.tribe][1] += b.catchAmt; }
    if (b.catchAmt >= 20 && rndi(10) == 0) chronicle(v.tribe, b.hx, b.hy, "The boats of %s bring in a fine catch", T.name);
  }
}

static void decide(Villager& v) {
  Tribe& T = W.t[v.tribe];
  float f = dayFrac();
  // fire! everyone able nearby runs to help, day or night
  if (T.fireB && v.ageDays >= YEARS(12) && v.job != J_ELDER && v.job != J_TRADER && !(v.flags & (VF_SICK | VF_STRANGER))) {
    int bi = T.fireB - 1;
    const Building& b = W.b[bi];
    if (b.fire && cheb(b.x, b.y, v.x, v.y) <= 16 && firefighters(v.tribe, bi) < 4) {
      int fx = b.x + rndi(3) - 1, fy = b.y + rndi(3) - 1;
      if (!passable(fx, fy) || tileAt(fx, fy).bld) { fx = b.x; fy = b.y; }
      if (goTo(v, fx, fy)) { v.task = TASK_FIRE; v.aux = bi; v.state = S_TOWORK; v.timer = 25; v.stuck = 0; return; }
    }
  }
  float quit = hasPers(v, PT_LAZY) ? 0.74f : (hasPers(v, PT_DILIGENT) ? 0.84f : 0.80f);
  bool evening = f >= quit || f < 0.20f;
  // early evening: a few adults stop at the tavern for a drink first (if there's anything to pour)
  if (evening && !v.carryAmt && v.task != 91 && f >= quit && f < 0.88f && v.ageDays >= ADULT_DAYS && !(v.flags & VF_SICK) &&
      T.ale + T.wine > 0 && chance(hasPers(v, PT_CHARMING) || hasPers(v, PT_RECKLESS) || hasPers(v, PT_OPTIMIST) ? 350 : 180)) {
    int tv = nearestBuildingOf(v.tribe, B_TAVERN, v.x, v.y);
    if (tv >= 0) {
      wander(v, W.b[tv].x, W.b[tv].y, 1, S_WANDER);
      v.task = 91; v.timer = 60 + rndi(90);
      return;
    }
  }
  if (evening) {
    if (v.carryAmt) goDeliver(v); else goHome(v);
    return;
  }
  if (v.carryAmt) { goDeliver(v); return; }
  // in a storm, outdoor folk mostly stay in (the reckless and the brave less so)
  if (W.stormTicks && outdoorJob(v.job) && rndi(4) < (hasPers(v, PT_RECKLESS) || hasPers(v, PT_BRAVE) ? 1 : 3)) {
    goHome(v);
    return;
  }
  v.task = 0;
  // the lazy sometimes take a nap instead of working
  if (hasPers(v, PT_LAZY) && v.job != J_CHILD && rndi(7) == 0) {
    wander(v, v.x, v.y, 2, S_WANDER);
    v.task = 99; v.timer = 80 + rndi(80);
    return;
  }
  if (T.festival) { wander(v, T.cx, T.cy, 2, S_FESTIVAL); return; }
  int hx, hy;
  homeFor(v, &hx, &hy);
  if ((v.flags & VF_SICK) && rndi(2)) { wander(v, hx, hy, 1, S_WANDER); return; }

  bool ok = false;
  g_predTribe = v.tribe;
  switch (v.job) {
    case J_CHILD:
      if (v.ageDays >= YEARS(6)) {
        // school in the morning/midday, if there is a school with a teacher
        if (f >= 0.26f && f < 0.62f && v.edu < 250) {
          int s = nearestBuildingOf(v.tribe, B_SCHOOL, v.x, v.y);
          if (s >= 0 && jobCount(v.tribe, J_TEACHER) > 0) {
            const Building& b = W.b[s];
            int sx = b.x + rndi(3) - 1, sy = b.y + rndi(3) - 1;
            if (!passable(sx, sy)) { sx = b.x; sy = b.y; }
            if (goTo(v, sx, sy)) { v.state = S_SCHOOL; v.timer = 50 + rndi(30); v.stuck = 0; return; }
          }
        }
        if ((curSeason() == SUMMER || curSeason() == AUTUMN) && rndi(3) == 0 && goFind(v, pBerry, nullptr, 300)) {
          startWork(v, 0, 40);
          return;
        }
      }
      wander(v, hx, hy, 3, S_WANDER);
      return;
    case J_DOCTOR: {
      // visit the nearest sick tribesperson, otherwise prepare remedies at the clinic
      int best = -1, bd = 30;
      for (int i = 0; i < MAX_VILLAGERS; i++) {
        const Villager& p = W.v[i];
        if (!p.alive || p.tribe != v.tribe || !(p.flags & VF_SICK) || (p.flags & VF_HIDDEN) || &p == &v) continue;
        int d = cheb(p.x, p.y, v.x, v.y);
        if (d < bd) { bd = d; best = i; }
      }
      if (best >= 0 && goTo(v, W.v[best].x, W.v[best].y)) {
        v.aux = best; v.task = 1; v.state = S_TOWORK; v.timer = 30; v.stuck = 0; ok = true;
      } else ok = goStation(v, B_CLINIC, 120);
      break;
    }
    case J_SURGEON: ok = goStation(v, B_HOSPITAL, 150); break;
    case J_TEACHER: ok = goStation(v, B_SCHOOL, 150); break;
    case J_PRIEST: ok = goStation(v, B_TEMPLE, 150); break;
    case J_HERDER: ok = goStation(v, B_PASTURE, 100); break;
    case J_SMITH: ok = goStation(v, B_WORKSHOP, 120); break;
    case J_SCHOLAR: ok = goStation(v, B_LIBRARY, 150) || goStation(v, B_SCHOOL, 150); break;
    case J_JAILOR: ok = goStation(v, B_DUNGEON, 150) || goStation(v, B_JAIL, 150); break;
    // the food trades: each works at their building while there's something to work with
    case J_MILLER: if (T.grain >= 4) ok = goStation(v, B_WINDMILL, 100); break;
    case J_BAKER: if (T.flour >= 3) ok = goStation(v, B_BAKERY, 100); break;
    case J_BREWER:
      if (T.barley >= 3 && T.hops >= 1) ok = goStation(v, B_BREWERY, 120, 0);
      if (!ok && T.fruit >= 4) ok = goStation(v, B_WINERY, 120, 1);
      break;
    case J_INNKEEPER: ok = goStation(v, B_TAVERN, 150); break;
    case J_FORESTER:
      // plant out the town's woodlot while it is thin; otherwise thin the old growth for timber, leaving the trees
      if (curSeason() != WINTER && woodlot[v.tribe] < 30 + T.pop / 2 && goFind(v, pPlant, nullptr, 1500)) {
        startWork(v, 0, 40); ok = true;
      } else if (T.wood < 100 + T.era * 50 + T.pop * 6 && goFind(v, pOldWood, nullptr, 2000)) {  // only when wood is wanted
        startWork(v, 1, 50); ok = true;
      }
      break;
    case J_GUARD:
      if (T.outlaw) {  // minding the stash
        wander(v, T.cx, T.cy, 1, S_WANDER);
        v.task = 92;
        return;
      }
      if (rndi(4) == 0 && goStation(v, B_GUARDHOUSE, 60)) { ok = true; break; }
      wander(v, T.cx, T.cy, 3 + T.era, S_WANDER);  // walking the beat through town
      v.task = TASK_PATROL;
      return;
    case J_BANDIT:
      if (T.food < T.pop * 4) {  // an empty pot: even a cutthroat picks berries and fishes
        if (goFind(v, pBerry, nullptr, 2200)) { startWork(v, 0, 30); ok = true; break; }
        if (goFind(v, pShore, nullptr, 1600)) { startWork(v, 0, 80); v.task = 7; ok = true; break; }
      }
      wander(v, T.cx, T.cy, 6, S_WANDER);  // lurking in the woods around the camp
      v.task = 93;
      return;
    case J_SOLDIER: {
      // wolves prowling near the village come first
      int a = nearestAnimal(T.cx, T.cy, 12 + T.era, true);
      if (a >= 0 && goTo(v, W.a[a].x, W.a[a].y)) {
        v.aux = a; v.task = TASK_HUNTWOLF; v.state = S_TOWORK; v.timer = 1; v.stuck = 0; ok = true;
      } else if (rndi(3) == 0) {
        ok = goStation(v, B_BARRACKS, 90);  // drill
      } else {
        wander(v, T.cx, T.cy, 5 + T.era, S_WANDER);  // walk the bounds
        v.task = TASK_PATROL;
        return;
      }
      break;
    }
    case J_ELDER:
      T.knowledge++;
      wander(v, T.cx, T.cy, 3, S_WANDER);
      return;
    case J_FARMER: ok = decideFarmer(v); break;
    case J_WOOD:
      if (goFind(v, pWood, nullptr, 2600)) { startWork(v, 0, 50); ok = true; }
      break;
    case J_MINER: {
      // down the mine while there is ore to win (gold always; iron while the town wants it), otherwise quarry stone
      // a gold seam first, then the nearest iron mine if the town wants iron
      int m = -1, md = 1 << 20;
      bool wantIron = T.iron < ironWanted(T, v.tribe) + 30;
      for (int i = 0; i < MAX_BUILDINGS; i++) {
        const Building& b = W.b[i];
        if (b.type != B_MINE || b.tribe != v.tribe || b.progress < 100 || !b.age || !(b.pad || wantIron)) continue;
        int d = cheb(v.x, v.y, b.x, b.y) - (b.pad ? 1000 : 0);
        if (d < md) { md = d; m = i; }
      }
      bool dig = m >= 0 && (T.stone >= 25 + T.era * 10 || rndi(3));
      if (dig) {  // a shaft takes three at most
        int crew = 0;
        for (int i = 0; i < MAX_VILLAGERS && crew < 3; i++) {
          const Villager& o = W.v[i];
          crew += o.alive && &o != &v && o.job == J_MINER && o.task == 1 && o.aux == m && (o.state == S_TOWORK || o.state == S_WORK);
        }
        dig = crew < 3;
      }
      if (dig && goTo(v, W.b[m].x, W.b[m].y)) {
        v.aux = m; v.task = 1; v.state = S_TOWORK; v.timer = workScale(v, J_MINER, 70); v.stuck = 0; ok = true;
      } else if (T.stone < 100 + T.era * 50 + T.repairs * 2 && goFind(v, pStone, nullptr, 3200)) {  // stone while it's wanted
        startWork(v, 0, 60); ok = true;
      }
      break;
    }
    case J_BUILDER:
      // a building close to collapse first, then the current project, then general upkeep, then roads
      if (goRepair(v, worstBuilding(v.tribe, 40))) { ok = true; break; }
      if (T.project) {
        Building& b = W.b[T.project - 1];
        if (goTo(v, b.x, b.y)) { v.task = 0; v.state = S_TOWORK; v.timer = 40; v.stuck = 0; ok = true; }
      }
      if (ok) break;
      if (goRepair(v, worstBuilding(v.tribe, 70))) { ok = true; break; }
      if (T.roads && T.stone >= 1 && goFind(v, pRoadRepair, nullptr, 1500)) {
        startWork(v, 6, 40); ok = true;  // relaying worn cobbles
      } else if (hasTech(T, TC_ROADS) && T.stone >= 2 && goFind(v, pPave, nullptr, 1500)) {
        startWork(v, 6, 60); ok = true;  // road crew
      } else if (T.wood < 25) {
        if (goFind(v, pWood, nullptr, 2600)) { startWork(v, 0, 50); v.task = 9; ok = true; }
      } else if (T.stone < 40 + T.era * 50 && goFind(v, pStone, nullptr, 3200)) {
        startWork(v, 0, 60); v.task = 8; ok = true;
      }
      break;
    case J_FISHER:
      if (tribeHas(v.tribe, B_DOCK)) {
        int d = freeDock(v.tribe, v.x, v.y);
        if (d >= 0 && sailingWeather(T) && goTo(v, W.b[d].x, W.b[d].y)) {  // down to the boat, to put to sea
          v.task = 6; v.state = S_TOWORK; v.timer = 5; v.stuck = 0; ok = true;
        } else if (rndi(3)) ok = goStation(v, B_DOCK, 70, 5);  // fish from the dock
      }
      if (!ok && goFind(v, pShore, nullptr, 2600)) { startWork(v, 0, 80); ok = true; }
      break;
    case J_HUNTER: {
      int a = nearestAnimal(v.x, v.y, 26);
      if (a >= 0 && goTo(v, W.a[a].x, W.a[a].y)) {
        v.aux = a; v.task = W.a[a].type == A_WOLF ? TASK_HUNTWOLF : 0; v.state = S_TOWORK; v.timer = 1; v.stuck = 0; ok = true;
      }
      break;
    }
    case J_GATHER:
      if (goFind(v, pBerry, nullptr, 2200)) { startWork(v, 0, 30); ok = true; }
      else if (goFind(v, pShore, nullptr, 1200)) { startWork(v, 0, 80); v.task = 7; ok = true; }
      break;
    case J_TRADER:
      v.job = v.aux2 ? v.aux2 : J_GATHER;
      break;
    case J_MONK: {
      int o = s_order[v.tribe];
      if (o == DE_SUN) {  // the Dawn Brothers nurse the sick
        int best = -1, bd = 30;
        for (int i = 0; i < MAX_VILLAGERS; i++) {
          const Villager& p = W.v[i];
          if (!p.alive || p.tribe != v.tribe || !(p.flags & VF_SICK) || (p.flags & VF_HIDDEN) || &p == &v) continue;
          int d = cheb(p.x, p.y, v.x, v.y);
          if (d < bd) { bd = d; best = i; }
        }
        if (best >= 0 && goTo(v, W.v[best].x, W.v[best].y)) {
          v.aux = best; v.task = 1; v.state = S_TOWORK; v.timer = 30; v.stuck = 0; ok = true;
          break;
        }
      } else if (o == DE_STORM) {  // the Storm Guard: wolves first, then a turn on watch
        int a = nearestAnimal(T.cx, T.cy, 12 + T.era, true);
        if (a >= 0 && goTo(v, W.a[a].x, W.a[a].y)) {
          v.aux = a; v.task = TASK_HUNTWOLF; v.state = S_TOWORK; v.timer = 1; v.stuck = 0; ok = true;
          break;
        }
        if (rndi(3) == 0) { wander(v, T.cx, T.cy, 5 + T.era, S_WANDER); v.task = TASK_PATROL; return; }
      } else if (o == DE_FOREST) {  // the Green Hermits plant out thin woods
        if (curSeason() != WINTER && woodlot[v.tribe] < 40 + T.pop / 2 && rndi(2) && goFind(v, pPlant, nullptr, 1500)) {
          startWork(v, 0, 40); ok = true;
          break;
        }
      }
      ok = goStation(v, B_MONASTERY, 150, 50);
      break;
    }
    default: break;
  }
  if (!ok) wander(v, T.cx, T.cy, 4, S_WANDER);
}

// ---- mines: a shift underground wins iron ore (or gold), wears down the vein, and now and then the roof comes down
static void mineShift(Villager& v, int idx, int bi, bool tools, bool seen) {
  Building& m = W.b[bi];
  Tribe& T = W.t[v.tribe];
  char nm[12]; villagerName(v, nm);
  int risk = (hasTech(T, TC_ENGINEERING) ? 4 : 8) * (hasPers(v, PT_RECKLESS) ? 2 : 1) * (m.hp < 50 ? 2 : 1);
  if (chance(risk)) {  // a cave-in
    m.hp = m.hp > 25 ? m.hp - 25 : 1;
    int dmg = 30 + rndi(60);
    if (v.health <= dmg) {
      chronicle(v.tribe, m.x, m.y, "A cave-in at the mine of %s killed %s", T.name, nm);
      killVillager(idx, "a cave-in");
      return;
    }
    v.health -= dmg;
    chronicle(v.tribe, m.x, m.y, "A cave-in at the mine of %s! %s was hurt", T.name, nm);
    if (seen) fxTile(FX_DUST, m.x, m.y);
    return;
  }
  bool strong = hasPers(v, PT_STRONG);
  if (m.pad) {  // gold: straight into the treasury, and a little into the miner's own purse
    int g = 2 + rndi(3) + (strong ? 1 : 0);
    T.gold = imin(60000, T.gold + g);
    v.purse = (uint8_t)imin(255, v.purse + 1);
    if (rndi(3) == 0) m.age--;
    if (seen) fxTile(FX_COIN, m.x, m.y);
  } else {
    v.carry = R_IRON; v.carryAmt = 2 + (strong ? 1 : 0) + (tools ? 1 : 0);
    if (rndi(2)) m.age--;  // an iron seam runs deep
    if (seen) fxTile(FX_DUST, m.x, m.y);
  }
  if (g_follow == idx) sfx(SFX_MINE);
  if (!m.age) {
    chronicle(v.tribe, m.x, m.y, m.pad ? "The gold of %s's mine runs out" : "The mine of %s is worked out", T.name);
    ruinBuilding(bi);
  }
}

static void finishWork(Villager& v, int idx) {
  Tribe& T = W.t[v.tribe];
  Tile& t = tileAt(v.tx, v.ty);
  t.t &= ~TF_RESERVED;
  bool ws = tribeHas(v.tribe, B_WORKSHOP) && T.iron > 0;  // iron tools from the smithy
  bool seen = tileOnScreen(v.x, v.y);
  bool followed = g_follow == idx;
  uint8_t tt = t.t & TF_MASK;
  uint8_t o = t.meta & 7;
  if (o && o != v.tribe + 1 && rndi(3) == 0 && v.task != TASK_FIRE) {  // poaching on their land (not within a realm)
    const Tribe &A = W.t[v.tribe], &B = W.t[o - 1];
    bool realm = A.liege == o || B.liege == v.tribe + 1 || (A.liege && A.liege == B.liege);
    if (!realm) relAdd(v.tribe, o - 1, -1);
  }
  v.state = S_IDLE;

  if (v.task == TASK_FIRE) {  // a bucket chain: wells and strong arms help
    v.task = 0;
    if (v.aux >= MAX_BUILDINGS) return;
    Building& b = W.b[v.aux];
    if (!b.fire) return;
    int douse = 1 + (tribeHas(v.tribe, B_WELL) && rndi(2) ? 1 : 0) + (hasPers(v, PT_STRONG) || hasPers(v, PT_BRAVE) ? rndi(2) : 0) +
                (W.rainTicks ? 2 : 0) + (waterNear(b.x, b.y, 6) ? 2 : 0) + (tribeHas(v.tribe, B_AQUEDUCT) ? 1 : 0);
    if (hasPers(v, PT_RECKLESS) && chance(60)) {  // too close to the flames
      v.health = v.health > 20 ? v.health - 20 : 1;
      if (followed) { char nm[12]; villagerName(v, nm); chronicle(v.tribe, v.x, v.y, "%s was burned fighting a fire", nm); }
    }
    if (b.fire <= douse) {
      b.fire = 0;
      if (T.fireB == v.aux + 1) T.fireB = 0;
      if (b.tribe < MAX_TRIBES && b.hp < 40 && rndi(2))  // a close call
        chronicle(v.tribe, b.x, b.y, "%s saves its %s from fire", T.name, buildingName(b.type));
      if (seen) fxTile(FX_SMOKE, b.x, b.y);
    } else b.fire -= douse;
    if (seen) fxTile(FX_SPLASH, b.x, b.y);
    return;
  }
  if (v.task == TASK_REPAIR) {  // mend a worn or scorched building
    v.task = 0;
    if (v.aux >= MAX_BUILDINGS) return;
    Building& b = W.b[v.aux];
    if (!b.type || b.type == B_RUIN || b.tribe != v.tribe || b.fire) return;
    bool stone = isStoneB(b.type);
    int16_t& mat = stone ? T.stone : T.wood;
    if (mat < 1) return;
    mat--;
    b.hp = imin(100, b.hp + 22 + (ws ? 6 : 0) + (hasTech(T, TC_ENGINEERING) ? 8 : 0) + (hasPers(v, PT_DILIGENT) ? 4 : 0));
    if (seen) fxTile(FX_DUST, b.x, b.y);
    if (followed) sfx(SFX_BUILD);
    return;
  }
  if (v.task == TASK_BLIGHT) {  // burn the blighted stalks so the rot can't spread
    v.task = 0;
    if (tt == T_FARM && t.res == CROP_BLIGHT) {
      t.res = 0;
      if (seen) { fxTile(FX_SMOKE, v.tx, v.ty); fxTile(FX_EMBER, v.tx, v.ty); }
    }
    return;
  }

  int job = v.job;
  if (job == J_MONK && s_order[v.tribe] == DE_SUN && v.task == 1) job = J_DOCTOR;
  if (job == J_MONK && s_order[v.tribe] == DE_FOREST && v.task == 0) job = J_FORESTER;
  if (job == J_BUILDER && v.task == 9) job = J_WOOD;
  if (job == J_BUILDER && v.task == 8) job = J_MINER;
  if (job == J_BANDIT) job = v.task == 7 ? J_FISHER : J_GATHER;  // bandits foraging
  if (job == J_GATHER && v.task == 7) job = J_FISHER;
  if (job == J_CHILD) job = J_GATHER;
  if (job == J_BUILDER && v.task == 6) {  // paving a road, or relaying its cobbles
    if ((tt == T_GRASS || tt == T_SAND) && !t.bld) {
      if (t.t & TF_ROAD) {
        if (T.stone >= 1) { T.stone--; t.res = 255; }
      } else if (T.stone >= 2) {
        t.t |= TF_ROAD;
        t.t &= ~TF_BUSH;
        t.res = 255;  // a road's res is its condition
        T.stone -= 2;
        if (T.roads < 255 && ++T.roads == 1) chronicle(v.tribe, v.tx, v.ty, "%s paves its first road", T.name);
      }
      if (seen) fxTile(FX_DUST, v.tx, v.ty);
      if (followed) sfx(SFX_BUILD);
    }
    return;
  }
  // the reckless cut corners, and sometimes pay for it
  if (hasPers(v, PT_RECKLESS) && (job == J_WOOD || job == J_MINER || job == J_BUILDER) && chance(12)) {
    char nm[12]; villagerName(v, nm);
    int dmg = 25 + rndi(50);
    if (v.health <= dmg) { chronicle(v.tribe, v.x, v.y, "Reckless %s died in an accident", nm); killVillager(idx, "an accident"); return; }
    v.health -= dmg;
    if (followed || rndi(3) == 0) chronicle(v.tribe, v.x, v.y, "%s was hurt in an accident", nm);
    if (seen) fxTile(FX_DUST, v.x, v.y);
  }

  switch (job) {
    case J_DOCTOR:
      if (v.task == 1) {
        Villager& p = W.v[v.aux];
        if (p.alive && (p.flags & VF_SICK) && cheb(p.x, p.y, v.x, v.y) <= 2) {
          int cure = 350 + (educated(v) ? 150 : 0) + (T.trait == TR_HEALER ? 100 : 0) + talent(v, J_DOCTOR) * 50 -
                     T.filth * 4 - (W.plague[p.tribe] ? 200 : 0);  // in a filthy city the doctors can't keep up
          if (chance(cure)) { p.flags &= ~VF_SICK; p.flags |= VF_IMMUNE; }
          p.health = imin(100, p.health + (W.plague[p.tribe] ? 10 : 20));  // there's little cure for the plague
          if (seen) fxTile(FX_SPARKLE, p.x, p.y);
        }
      } else T.knowledge++;
      break;
    case J_SMITH:  // forging and mending iron tools: they wear out, so the smithy eats iron
      T.knowledge++;
      if (T.iron > 0 && rndi(2)) T.iron--;
      break;
    case J_SURGEON: case J_TEACHER:
      T.knowledge++;
      break;
    case J_MILLER: {  // grain -> flour
      int g = imin(T.grain, 6 + (hasPers(v, PT_STRONG) ? 2 : 0));
      T.grain -= g; T.flour = imin(30000, T.flour + g);
      break;
    }
    case J_BAKER: {  // flour -> bread: much more food than boiling the grain
      int f = imin(T.flour, 10);
      T.flour -= f;
      T.food = imin(30000, T.food + f * 8 / 5);
      eat(T, FG_GRAIN, f);
      if (seen && rndi(2)) fxSpawn(FX_SMOKE, v.x * TILE + 4, v.y * TILE - 2);
      break;
    }
    case J_BREWER:
      if (v.task == 1) {  // apples -> wine
        int a = imin(T.fruit, 4);
        T.fruit -= a; T.wine = imin(30000, T.wine + a / 2);
      } else if (T.barley >= 3 && T.hops >= 1) {  // barley and hops -> ale
        T.barley -= 3; T.hops -= 1; T.ale = imin(30000, T.ale + 4);
      }
      break;
    case J_INNKEEPER:
      if (seen && rndi(3) == 0) fxTile(FX_HEART, v.x, v.y);
      break;
    case J_FORESTER:
      if (v.task == 0 && (tt == T_GRASS || tt == T_ASH) && !t.bld && !(t.t & TF_ROAD)) {  // a sapling goes in
        setTerr(v.tx, v.ty, T_FOREST | (rndi(3) == 0 ? TF_PINE : 0));
        t.res = 40;
        t.t &= ~TF_BUSH;
        if (woodlot[v.tribe] < 65535) woodlot[v.tribe]++;
        if (seen) fxTile(FX_LEAF, v.tx, v.ty);
      } else if (v.task == 1 && tt == T_FOREST && t.res >= 230) {  // thinning: timber without felling the tree
        t.res -= 100;
        v.carry = R_WOOD; v.carryAmt = 3 + (hasPers(v, PT_STRONG) ? 1 : 0);
        if (seen) fxTile(FX_LEAF, v.tx, v.ty);
        if (followed) sfx(SFX_CHOP);
      }
      break;
    case J_SCHOLAR: {
      // scholars push the current research; much better at what they love, slower at the rest
      int pts = 2 + (educated(v) ? 1 : 0) + (T.trait == TR_SCHOLAR && rndi(2) ? 1 : 0);
      if (T.researching < TC_COUNT) {
        if (techInfo[T.researching].field == interestOf(v)) pts = pts * 3 / 2 + 1;
        else pts = imax(1, pts * 2 / 3);
        T.research += pts;
      }
      T.knowledge += 2;
      if (seen && rndi(3) == 0) fxTile(FX_SPARKLE, v.x, v.y);
      break;
    }
    case J_PRIEST:
      if (seen && rndi(2)) fxTile(FX_SPARKLE, v.x, v.y);
      break;
    case J_MONK: {  // a day of prayer and labour at the monastery
      int o = s_order[v.tribe];
      if (rndi(3) == 0 && T.barley >= 2) { T.barley -= 2; T.ale = imin(30000, T.ale + 3); }  // monks brew a fine ale
      if (o == DE_MOON) {  // the Moon Scribes copy books: research
        if (T.researching < TC_COUNT) T.research += 2 + (educated(v) ? 1 : 0);
        T.knowledge += 2;
      } else if (o == DE_EARTH) {  // the Stonebrothers lend a hand on the works (the builders finish them)
        if (T.project && W.b[T.project - 1].progress < 99) W.b[T.project - 1].progress = imin(99, W.b[T.project - 1].progress + 4);
        else {
          int bi = worstBuilding(v.tribe, 80);
          if (bi >= 0) W.b[bi].hp = imin(100, W.b[bi].hp + 6);
        }
      } else if (o == DE_FOREST) {  // the Green Hermits tend the orchards
        int s = curSeason();
        if (s == SUMMER || s == AUTUMN)
          for (int i = 0; i < MAX_BUILDINGS; i++) {
            Building& ob = W.b[(i + rndi(MAX_BUILDINGS)) % MAX_BUILDINGS];
            if (ob.tribe == v.tribe && ob.type == B_ORCHARD && ob.progress >= 100) { if (ob.pad < 20) ob.pad++; break; }
          }
      } else T.knowledge++;
      if (seen && rndi(2)) fxTile(FX_SPARKLE, v.x, v.y);
      break;
    }
    case J_HERDER:
      v.carry = R_FOOD; v.carryAmt = 2 + (T.era >= 2 ? 1 : 0) + (hasPers(v, PT_GREEN) ? 1 : 0);
      break;
    case J_FARMER:
      if (v.task == 5) {  // picking apples
        if (v.aux < MAX_BUILDINGS && W.b[v.aux].type == B_ORCHARD && W.b[v.aux].pad) {
          Building& ob = W.b[v.aux];
          int n = imin(ob.pad, 4);
          ob.pad -= n;
          v.carry = R_FRUIT; v.carryAmt = n * 3 + (hasPers(v, PT_GREEN) ? 2 : 0);
          if (seen) fxTile(FX_LEAF, ob.x, ob.y);
        }
        break;
      }
      if (tt != T_FARM && v.task != 3) break;
      if (v.task == 1 && t.res == CROP_RIPE) {
        t.res = 0;
        int c = cropOf(t) ? cropOf(t) : CR_WHEAT;
        // (crops take a week to ripen, so a harvest is a big one; good soil gives more, worn soil less)
        static const uint8_t soilPct[4] = {50, 80, 100, 125};
        int base = (4 + T.era + (W.rainTicks ? 1 : 0) + ((t.t & TF_IRRIG) ? 3 : 0) + (hasPers(v, PT_GREEN) ? 2 : 0) +
                    (hasTech(T, TC_ROTATION) ? 2 : 0)) * 3 / 2 * soilPct[soilOf(t)] / 100;
        v.carry = c == CR_WHEAT ? R_GRAIN : (c == CR_BARLEY ? R_BARLEY : (c == CR_HOPS ? R_HOPS : R_VEG));
        v.carryAmt = (uint8_t)imax(1, c == CR_HOPS ? base / 2 : base);
        // grain and hops tire the soil; turnips and beets put it back (crop rotation helps both ways)
        bool rot = hasTech(T, TC_ROTATION);
        if (depletes(c) && chance(rot ? 300 : 500)) setSoil(t, soilOf(t) - 1);
        else if ((c == CR_CABBAGE || c == CR_CARROT) && chance(rot ? 150 : 250)) setSoil(t, soilOf(t) - 1);
        else if (restores(c) && chance(rot ? 600 : 400)) setSoil(t, soilOf(t) + 1);
        if (seen) fxTile(FX_DUST, v.tx, v.ty);
      } else if (v.task == 2 && t.res == 0 && canPlant()) {
        setCrop(t, chooseCrop(v, t));
        t.res = 1;
        // with irrigation, a field near water (a stream, a well, a water tower or the aqueduct) gets a ditch
        if (irrigable(v.tribe, v.tx, v.ty)) t.t |= TF_IRRIG; else t.t &= ~TF_IRRIG;
      } else if (v.task == 3 && tt == T_GRASS && !t.bld) {
        setTerr(v.tx, v.ty, T_FARM); t.res = 0; t.meta = (t.meta & 7);
        setSoil(t, 2);  // fresh ground is good soil
        if (!o) t.meta = (t.meta & ~7) | (v.tribe + 1);
        T.farms++;
        if (seen) fxTile(FX_DUST, v.tx, v.ty);
      }
      break;
    case J_WOOD:
      if (tt == T_FOREST && t.res >= 80) {
        // old growth can spare a load and stand; anything younger is felled, leaving a stump
        t.res = t.res >= 230 ? t.res - 110 : 5;
        v.carry = R_WOOD; v.carryAmt = 3 + (ws ? 1 : 0) + (hasPers(v, PT_STRONG) ? 1 : 0);
        if (seen) fxTile(FX_LEAF, v.tx, v.ty);
        if (followed) sfx(SFX_CHOP);
      }
      break;
    case J_MINER:
      if (v.task == 1) {  // a shift down the mine
        if (!t.bld || W.b[t.bld - 1].type != B_MINE || W.b[t.bld - 1].tribe != v.tribe || !W.b[t.bld - 1].age) break;
        mineShift(v, idx, t.bld - 1, ws, seen);
        break;
      }
      if (tt == T_HILL && t.res > 0) {
        t.res--;
        v.carry = R_STONE;
        v.carryAmt = 2 + (ws ? 1 : 0) + (hasTech(T, TC_STONEWORK) ? 1 : 0) + (hasPers(v, PT_STRONG) ? 1 : 0);
        if (seen) fxTile(FX_DUST, v.tx, v.ty);
        if (followed) sfx(SFX_MINE);
      }
      break;
    case J_FISHER: {
      if (v.task == 6) {  // at the dock: cast off (or, if the boat's gone or there's nowhere to go, fish from the dock)
        if (t.bld && W.b[t.bld - 1].type == B_DOCK && W.b[t.bld - 1].tribe == v.tribe && sailingWeather(T) &&
            launchBoat(v, idx, t.bld - 1))
          return;
        v.task = 5;
      }
      int bx = -1, by = -1, br = 0;
      for (int d = 0; d < 4; d++) {
        int nx = v.tx + DX[d], ny = v.ty + DY[d];
        if (inMap(nx, ny) && terr(nx, ny) == T_WATER && tileAt(nx, ny).res > br) { br = tileAt(nx, ny).res; bx = nx; by = ny; }
      }
      if (bx >= 0) {
        bool boat = v.task == 5;  // working from the dock
        int p = boat ? 850 : (curSeason() == WINTER ? 400 : 650);
        if (chance(p)) {
          tileAt(bx, by).res -= imin(br, boat ? 20 : 45);  // boats fish further out, the shallows last longer
          v.carry = R_FISH; v.carryAmt = 2 + (T.era >= 2 ? 1 : 0) + (boat ? 1 : 0);
        }
        if (seen) { fxTile(FX_SPLASH, bx, by); }
        if (followed) sfx(SFX_SPLASH);
      }
      break;
    }
    case J_GATHER:
      if (tt == T_GRASS && (t.t & TF_BUSH) && t.res >= 100) {
        t.res -= 100;
        v.carry = R_FRUIT; v.carryAmt = v.job == J_CHILD ? 1 : 2;  // berries count as fruit in the diet
      }
      break;
    case J_BUILDER: {
      if (!T.project) break;
      Building& b = W.b[T.project - 1];
      // (half the old pace: a building takes a few days of work, longer for a lone builder)
      b.progress = imin(100, b.progress + imax(1, (8 + (ws ? 5 : 0) + (hasTech(T, TC_ENGINEERING) ? 6 : 0) +
                                                   (T.trait == TR_BUILDER ? 3 : 0) + (hasPers(v, PT_STRONG) ? 3 : 0) +
                                                   (hasPers(v, PT_LAZY) ? -3 : 0)) / 2));
      if (seen && rndi(2)) fxTile(FX_DUST, b.x, b.y);
      if (followed) sfx(SFX_BUILD);
      if (b.progress >= 100) {
        if (b.ntype) { b.type = b.ntype; b.ntype = 0; }
        b.hp = 100;
        T.project = 0;
        if (b.type == B_MINE) {  // what's in the hill? Mostly iron; one mine in five strikes gold
          b.pad = chance(200) ? 1 : 0;
          b.age = b.pad ? 90 + rndi(80) : 160 + rndi(96);
          if (b.pad) milestone(v.tribe, b.x, b.y, "%s strikes gold!", T.name);
        } else if (b.type == B_AQUEDUCT) milestone(v.tribe, b.x, b.y, "Running water flows in %s", T.name);
        else if (b.type == B_SEWER) milestone(v.tribe, b.x, b.y, "%s lays sewers under its streets", T.name);
        else if (b.type == B_CATHEDRAL) milestone(v.tribe, b.x, b.y, "The cathedral of %s is raised!", T.name);
        else if (b.type == B_MONASTERY) {
          milestone(v.tribe, b.x, b.y, "The %s settle in %s", orderName(T.deity), T.name);
          refreshOrders();
        }
        else if (b.type == B_ARENA) milestone(v.tribe, b.x, b.y, "%s raises a great arena", T.name);
        else if (b.type >= B_STORE && b.type != B_RUIN)
          chronicle(v.tribe, b.x, b.y, strchr("AEIOU", buildingName(b.type)[0]) ? "%s built an %s" : "%s built a %s", T.name,
                    buildingName(b.type));
        if (b.type == B_PASTURE)
          for (int s = 0; s < 3 && animalCount(A_SHEEP) < SHEEP_CAP; s++) {
            int ai = spawnAnimal(A_SHEEP, b.x, b.y);
            if (ai >= 0) W.a[ai].home = (uint8_t)(&b - W.b) + 1;
          }
        if (seen) { fxTile(FX_SPARKLE, b.x, b.y); sfx(SFX_BUILD); }
      } else if (dayFrac() < 0.80f) {
        v.state = S_WORK; v.timer = 40;  // keep building until dusk
      }
      break;
    }
  }
}

// =====================================================================================  feudal ties
// A tribe (vassal) may owe fealty to a stronger one (its liege). Lords protect their vassals and take tribute;
// a realm that holds most of the island crowns its ruler King or Queen.
static int realmPop(int k) {
  int n = W.t[k].pop;
  for (int i = 0; i < MAX_TRIBES; i++) if (isTown(i) && W.t[i].liege == k + 1) n += W.t[i].pop;
  return n;
}
static inline int realmOf(int k) { return W.t[k].liege ? W.t[k].liege - 1 : k; }
static inline bool sameRealm(int a, int b) { return realmOf(a) == realmOf(b); }

static bool canTakeVassal(int lord, int k, bool forced) {
  const Tribe& L = W.t[lord];
  const Tribe& T = W.t[k];
  if (lord == k || !isTown(lord) || !isTown(k) || !T.settled || L.liege || T.liege == lord + 1) return false;
  if (!hasTech(L, TC_LAW) || L.era < 3) return false;
  if (T.liege && !forced) return false;  // already sworn to someone else
  return realmPop(lord) >= realmPop(k) * 3 / 2 + 4;
}

static void makeVassal(int k, int lord, bool forced) {
  Tribe& T = W.t[k];
  T.liege = lord + 1;
  for (int i = 0; i < MAX_TRIBES; i++)  // its own vassals now answer to the new lord
    if (W.t[i].alive && W.t[i].liege == k + 1) W.t[i].liege = lord + 1;
  if (W.crown == k + 1) W.crown = 0;
  relAdd(k, lord, forced ? -15 : 20);
  // the war is over: bitter, but the old feud is settled by the defeat
  if (forced && W.rel[k][lord] < -20) W.rel[k][lord] = W.rel[lord][k] = -20;
  milestone(k, T.cx, T.cy, forced ? "%s bends the knee to %s" : "%s swears fealty to %s", T.name, W.t[lord].name);
  if (tileOnScreen(T.cx, T.cy)) fxTile(FX_SPARKLE, T.cx, T.cy);
  sfx(SFX_ERA);
}

static void freeVassal(int k, const char* how) {
  Tribe& T = W.t[k];
  if (!T.liege) return;
  int lord = T.liege - 1;
  T.liege = 0;
  W.truce[k] = DAYS_PER_YEAR;  // a year's peace: no one marches on a town that just won its freedom
  chronicle(k, T.cx, T.cy, how, T.name, W.t[lord].name);
}

// how much of a good a town keeps for itself before it will trade any away
static int tradeReserve(const Tribe& T, int k, uint8_t r) {
  int pop = T.pop;
  switch (r) {
    case R_FOOD: return pop * 4 + 8;
    case R_WOOD: return 25 + (curSeason() == AUTUMN || curSeason() == WINTER ? pop * 6 : 0);
    case R_STONE: return 20;
    case R_PELT: return pop / 3 + 1;
    case R_GRAIN: return pop * 8;
    case R_VEG: return pop * 3;
    case R_FRUIT: return pop * 2 + (countB(k, B_WINERY) ? 20 : 0);
    case R_ALE: return pop / 4 + 6;
    case R_WINE: return 6;
    case R_BARLEY: return countB(k, B_BREWERY) ? 30 : 5;
    case R_HOPS: return countB(k, B_BREWERY) ? 10 : 0;
    case R_IRON: return ironWanted(T, k);
    default: return 1000;
  }
}

static void doTrade(Villager& v, int idx) {
  Tribe& T = W.t[v.tribe];
  int p = v.aux;
  if (p >= MAX_TRIBES || !W.t[p].alive) { v.state = S_TRADE_BACK; goTo(v, T.cx, T.cy); return; }
  Tribe& P = W.t[p];
  uint8_t give = v.carry; int amt = v.carryAmt;
  uint8_t want = v.task;  // resource wanted in return (R_NONE for gifts)
  deposit(P, give, amt);
  char nm[12]; villagerName(v, nm);
  if (want == R_NONE) {
    relAdd(v.tribe, p, 15);
    if (rndi(3) == 0) chronicle(v.tribe, P.cx, P.cy, "%s gifted food to hungry %s", T.name, P.name);
    v.carry = R_NONE; v.carryAmt = 0;
  } else {
    int16_t* stock = stockOf(P, want);
    bool crook = (hasPers(v, PT_SLY) || hasPers(v, PT_GREEDY) || hasPers(v, PT_DEVIOUS) || hasPers(v, PT_SOCIOPATH)) &&
                 !hasPers(v, PT_PRINCIPLED);
    int bonus = (crook ? 3 : 0) + (hasPers(v, PT_CALCULATED) ? 2 : 0) + (hasPers(v, PT_CHARMING) ? 1 : 0);
    // goods change hands by worth: a pelt or a cask of wine is worth several loads of turnips
    int gv = goodValue(give), wv = goodValue(want);
    int value = amt * gv + (tribeHas(p, B_MARKET) ? 3 : 0) + bonus;
    int got = imin(imax(1, value / wv), imax(0, *stock - (wv >= 4 ? 0 : 4)));
    *stock -= got;
    v.carry = want; v.carryAmt = got;
    int warmth = 6 + (hasPers(v, PT_CHARMING) ? 4 : 0) - (hasPers(v, PT_QUARREL) ? 4 : 0) + (hasPers(v, PT_PRINCIPLED) ? 2 : 0);
    if (P.leader && W.v[P.leader - 1].alive) warmth += compat(v, W.v[P.leader - 1]);  // chemistry with their chief
    if (crook && chance(hasPers(v, PT_CALCULATED) ? 40 : 80)) {  // caught cheating
      warmth = -10;
      chronicle(p, P.cx, P.cy, "%s of %s cheated %s", nm, T.name, P.name);
    }
    relAdd(v.tribe, p, warmth);
    T.trades++; P.trades++; W.totalTrades++;
    T.gold = imin(60000, T.gold + 2); P.gold = imin(60000, P.gold + 1);  // tolls and market dues
    v.purse = (uint8_t)imin(255, v.purse + 4 + (crook ? 3 : 0));       // a trader's cut
    T.knowledge += 3; P.knowledge += 3;  // ideas travel with the caravans
    if (T.researching < TC_COUNT && hasTech(P, T.researching)) T.research += 15;  // learn from those who know
    if (P.researching < TC_COUNT && hasTech(T, P.researching)) P.research += 15;
    if (T.trait == TR_TRADER || P.trait == TR_TRADER) relAdd(v.tribe, p, 2);
    if (T.trades == 1 || T.trades % 15 == 0)
      chronicle(v.tribe, P.cx, P.cy, "%s trades with %s (#%d)", T.name, P.name, T.trades);
  }
  if (tileOnScreen(v.x, v.y)) { fxTile(FX_COIN, v.x, v.y); sfx(SFX_TRADE); }
  v.state = S_TRADE_BACK;
  if (!goTo(v, T.cx, T.cy)) { deposit(T, v.carry, v.carryAmt); v.carryAmt = 0; v.job = v.aux2; v.state = S_IDLE; }
  (void)idx;
}

static void doRaid(Villager& v) {
  int p = v.aux;
  Tribe& T = W.t[v.tribe];
  if (p >= MAX_TRIBES || !W.t[p].alive) { v.state = S_RAID_BACK; goTo(v, T.cx, T.cy); return; }
  Tribe& P = W.t[p];
  // the war is already won (an earlier soldier made them bend the knee): no pillage, just march home
  if (!isBand(v.tribe) && sameRealm(v.tribe, p)) { v.state = S_RAID_BACK; if (!goTo(v, T.cx, T.cy)) { v.job = v.aux2; v.state = S_IDLE; } return; }
  bool soldier = v.job == J_SOLDIER || v.aux2 == J_SOLDIER;
  int stolen = imin(soldier ? 14 : 8, imax(0, (int)P.food));
  P.food -= stolen;
  v.carry = R_FOOD; v.carryAmt = stolen;
  relAdd(v.tribe, p, -6);
  P.threat = 0;
  if (isBand(v.tribe)) {  // bandits also lift what purses (and casks) they can find
    P.banditHits = 0;
    int g = imin((int)P.gold, 5 + rndi(10));
    P.gold -= g; W.t[v.tribe].gold = imin(60000, W.t[v.tribe].gold + g);
    int a = imin((int)imax(0, P.ale), 4), w = imin((int)imax(0, P.wine), 2);
    P.ale -= a; P.wine -= w;
    W.t[v.tribe].ale = imin(30000, W.t[v.tribe].ale + a); W.t[v.tribe].wine = imin(30000, W.t[v.tribe].wine + w);
    if (P.iron >= 2) {  // iron makes better blades: the raider's kit improves
      P.iron -= 2;
      v.notoriety = (uint8_t)imin(255, v.notoriety + 1);
    }
  }
  static uint16_t sackDay[MAX_TRIBES];
  if (s_order[p] >= 0 && W.ch.coffers[p] >= 100 && sackDay[p] != (uint16_t)curDay() && chance(100)) {  // the monastery's silver
    sackDay[p] = (uint16_t)curDay();
    int g = imin(W.ch.coffers[p] / 4, 80);
    W.ch.coffers[p] -= g;
    T.gold = (uint16_t)imin(60000, T.gold + g);
    chronicle(v.tribe, P.cx, P.cy, "%s sack the monastery of %s", isBand(v.tribe) ? T.name : "Raiders", P.name);
  }
  if (P.liege && P.liege - 1 != v.tribe) relAdd(v.tribe, P.liege - 1, -8);  // their lord takes note
  if (tileOnScreen(v.x, v.y)) fxTile(FX_DUST, v.x, v.y);
  // skirmish
  int deathP = tribeHas(p, B_TOWER) ? 450 : 200;
  if (hasTech(P, TC_FORTIFY)) deathP += 200;  // walls
  if (hasPers(v, PT_BRAVE)) deathP /= 2;
  if (soldier) deathP = deathP * (hasTech(T, TC_TACTICS) ? 2 : 3) / 5;
  // brave defenders and soldiers nearby make the raid deadlier for the raider
  int guards = 0;
  for (int k = 0; k < MAX_VILLAGERS; k++) {
    const Villager& d = W.v[k];
    if (!d.alive || d.tribe != p || (d.flags & VF_HIDDEN) || cheb(d.x, d.y, v.x, v.y) >= 7) continue;
    if (d.job == J_SOLDIER) guards += hasTech(P, TC_TACTICS) ? 3 : 2;
    else if (hasPers(d, PT_BRAVE)) guards++;
  }
  deathP += imin(guards, 4) * 150;
  if (chance(imin(900, deathP))) { killVillager((int)(&v - W.v), "a skirmish"); return; }
  if (guards >= 2 && chance(500)) {  // driven off empty-handed
    P.food += v.carryAmt; v.carryAmt = 0;
  } else if (chance(hasPers(v, PT_BRAVE) || hasPers(v, PT_QUARREL) || soldier ? 250 : 150)) {
    for (int k = 0; k < MAX_VILLAGERS; k++) {
      Villager& d = W.v[(k + rndi(MAX_VILLAGERS)) % MAX_VILLAGERS];
      if (d.alive && d.tribe == p && d.job != J_CHILD && d.ageDays >= ADULT_DAYS && cheb(d.x, d.y, v.x, v.y) < 8) {
        killVillager((int)(&d - W.v), "a raid");
        break;
      }
    }
  }
  // a dying tribe's raiders carry off a child
  if (v.task == 1 && needsPeople(v.tribe)) {
    int best = -1, bd = 12;
    for (int k = 0; k < MAX_VILLAGERS; k++) {
      const Villager& c = W.v[k];
      if (!c.alive || c.tribe != p || c.ageDays < YEARS(3) || c.ageDays >= APPRENTICE_DAYS || c.state == S_MIGRATE) continue;
      int d = cheb(c.x, c.y, v.x, v.y) + ((c.flags & VF_HIDDEN) ? 4 : 0);
      if (d < bd) { bd = d; best = k; }
    }
    if (best >= 0) {
      Villager& c = W.v[best];
      char cn[12]; villagerName(c, cn);
      releaseTarget(c);
      c.tribe = v.tribe; c.home = 0; c.partner = 0; c.job = J_CHILD; c.carryAmt = 0;
      c.flags &= ~VF_HIDDEN;
      c.x = c.nx = v.x; c.y = c.ny = v.y; c.sub = 0;  // snatched from the raider's side
      c.aux2 = 77;                                    // marks a captive for the activity text
      if (goTo(c, T.cx, T.cy)) { c.state = S_MIGRATE; c.stuck = 0; } else c.state = S_IDLE;
      relAdd(v.tribe, p, -40);
      chronicle(v.tribe, v.x, v.y, "%s carried off %s of %s!", T.name, cn, P.name);
      sfx(SFX_PLAGUE);
    }
  }
  // a lord's soldiers may force a weaker neighbour to bend the knee
  if (v.task == 2 && soldier && canTakeVassal(v.tribe, p, true) && chance(guards ? 120 : 300)) makeVassal(p, v.tribe, true);
  v.state = S_RAID_BACK;
  if (!goTo(v, T.cx, T.cy)) { deposit(T, v.carry, v.carryAmt); v.carryAmt = 0; v.job = v.aux2; v.state = S_IDLE; }
}

static void settleTribe(int k);

static void pilgrimStep(Villager& v);
static void updateVillager(int i) {
  Villager& v = W.v[i];
  if (!v.alive || v.state == S_JAILED) return;  // in a cell or a bandit camp: the days are counted elsewhere
  if (v.state == S_ATSEA) {  // the boat carries them (boatsTick); after a restart there's no boat: step ashore
    if (!atSea(i)) comeAshore(v, 3);
    return;
  }

  if (v.state == S_SLEEP) {
    float f = dayFrac();
    float wake = hasPers(v, PT_DILIGENT) ? 0.18f : (hasPers(v, PT_LAZY) ? 0.32f : 0.20f);
    if (f >= wake && f < 0.80f && rndi(40) == 0) {
      v.flags &= ~VF_HIDDEN;
      v.state = S_IDLE;
    }
    return;
  }

  if (isMoving(v)) {
    stepMove(v);
    if (isMoving(v)) return;
  }

  // ambushers and escorts follow a moving traveller (aux = villager)
  if (v.state == S_AMBUSH || v.state == S_ESCORT) {
    Villager& t = W.v[v.aux % MAX_VILLAGERS];
    bool travelling = t.alive && !(t.flags & VF_HIDDEN) &&
                      (t.state == S_TRADE_GO || t.state == S_TRADE_BACK || t.state == S_MIGRATE || t.state == S_PILGRIM);
    if (v.state == S_AMBUSH) {
      if (!travelling || ++v.stuck > 40) { v.state = S_IDLE; v.task = 0; return; }
      if (cheb(t.x, t.y, v.x, v.y) <= 1) { resolveAmbush(i); return; }
    } else if (!travelling) {  // the journey is over: ride home
      v.state = S_TRADE_BACK; v.carryAmt = 0;
      if (!goTo(v, W.t[v.tribe].cx, W.t[v.tribe].cy)) { v.job = v.aux2 ? v.aux2 : J_GATHER; v.state = S_IDLE; }
      return;
    } else if (cheb(t.x, t.y, v.x, v.y) <= 1) {
      return;  // close enough: keep pace
    }
    if (!goTo(v, t.x, t.y) && ++v.stuck > 10) { v.state = S_IDLE; v.job = v.aux2 ? v.aux2 : v.job; }
    return;
  }

  // arrived (or idle). Need re-path?
  bool targeted = v.state == S_TOWORK || v.state == S_DELIVER || v.state == S_GOHOME || v.state == S_TRADE_GO ||
                  v.state == S_TRADE_BACK || v.state == S_MIGRATE || v.state == S_RAID_GO || v.state == S_RAID_BACK ||
                  v.state == S_DUEL || v.state == S_PILGRIM;
  bool hunting = v.state == S_TOWORK && (v.job == J_HUNTER || ((v.job == J_SOLDIER || v.job == J_MONK) && v.task == TASK_HUNTWOLF));
  if (targeted && (v.x != v.tx || v.y != v.ty)) {
    if (hunting) {
      // hunter: check prey nearby
      const Animal& a = W.a[v.aux % MAX_ANIMALS];
      if (a.alive && cheb(a.x, a.y, v.x, v.y) <= 1) { v.tx = v.x; v.ty = v.y; }
      else if (++v.stuck > 5 || !a.alive || !goTo(v, a.x, a.y)) { v.state = S_IDLE; }
      return;
    }
    if (++v.stuck > 12 || !goTo(v, v.tx, v.ty)) {
      releaseTarget(v);
      if (v.state == S_MIGRATE || v.state == S_DUEL) { v.tx = v.x; v.ty = v.y; }  // settle where we stand
      else if (v.state == S_TRADE_GO || v.state == S_TRADE_BACK || v.state == S_RAID_GO || v.state == S_RAID_BACK) {
        deposit(W.t[v.tribe], v.carry, v.carryAmt); v.carryAmt = 0; v.job = v.aux2 ? v.aux2 : J_GATHER; v.state = S_IDLE;
        return;
      } else { v.state = S_IDLE; return; }
    } else return;
  }

  Tribe& T = W.t[v.tribe];
  switch (v.state) {
    case S_TOWORK:
      if (hunting) {
        Animal& a = W.a[v.aux % MAX_ANIMALS];
        if (a.alive && a.type != A_SHEEP && cheb(a.x, a.y, v.x, v.y) <= (hasPers(v, PT_BRAVE) ? 2 : 1)) {  // the brave close in boldly
          bool seen = tileOnScreen(v.x, v.y);
          if (a.type == A_WOLF) {
            // a wolf fights back
            bool tough = v.job == J_SOLDIER || warriorMonk(v) || hasPers(v, PT_BRAVE) || hasPers(v, PT_STRONG);
            if (chance(tough ? 120 : 280)) {
              int dmg = 15 + rndi(30);
              char nm[12]; villagerName(v, nm);
              if (v.health <= dmg) { chronicle(v.tribe, v.x, v.y, "%s was killed by a wolf", nm); killVillager(i, "a wolf"); return; }
              v.health -= dmg;
              if (g_follow == i) chronicle(v.tribe, v.x, v.y, "%s was bitten by a wolf", nm);
            }
            if (chance(v.job == J_SOLDIER ? 650 : 450)) {
              a.alive = 0;
              v.carry = R_PELT; v.carryAmt = 1;
              if (seen) fxTile(FX_DUST, a.x, a.y);
              if (g_follow == i || rndi(4) == 0) {
                char nm[12]; villagerName(v, nm);
                chronicle(v.tribe, a.x, a.y, "%s of %s slew a wolf", nm, T.name);
              }
            } else { a.timer = 255; }  // it got away
          } else {
            a.alive = 0;
            v.carry = R_FOOD; v.carryAmt = a.type == A_BOAR ? 7 : 5;
            if (hasTech(T, TC_TANNING) && rndi(2)) T.pelts++;  // a hide for the tanners
            if (seen) fxTile(FX_DUST, a.x, a.y);
          }
        }
        v.state = S_IDLE;
        v.task = 0;
        return;
      }
      v.state = S_WORK;
      if (v.job == J_FARMER || v.job == J_BUILDER) {} // timer already set
      return;
    case S_WORK:
      if (v.timer) { v.timer--; return; }
      finishWork(v, i);
      return;
    case S_DELIVER:
      deposit(T, v.carry, v.carryAmt);
      if (v.carryAmt && tileOnScreen(v.x, v.y) && v.carry != R_NONE) fxTile(FX_COIN, v.x, v.y);
      v.carry = R_NONE; v.carryAmt = 0; v.state = S_IDLE;
      return;
    case S_GOHOME:
      v.state = S_SLEEP; v.flags |= VF_HIDDEN;
      return;
    case S_TRADE_GO: doTrade(v, i); return;
    case S_RAID_GO:
      if (isBand(v.aux) && !isBand(v.tribe)) sackHideout(i);  // soldiers storm an outlaw camp
      else doRaid(v);
      return;
    case S_TRADE_BACK:
    case S_RAID_BACK:
      deposit(T, v.carry, v.carryAmt);
      v.carry = R_NONE; v.carryAmt = 0;
      v.job = v.aux2 ? v.aux2 : J_GATHER;
      v.state = S_IDLE;
      return;
    case S_DUEL:
      return;  // stand and wait for the duel (fought in duelTick)
    case S_PILGRIM: pilgrimStep(v); return;
    case S_MIGRATE:
      if (v.flags & (VF_JAILED | VF_CAPTIVE)) {  // delivered to a cell / dragged into a bandit camp
        v.state = S_JAILED; v.flags |= VF_HIDDEN; v.pathLen = v.pathPos = 0;
        return;
      }
      if (v.carryAmt) { deposit(T, v.carry, v.carryAmt); v.carryAmt = 0; }  // a band moving its stash
      if (!T.settled) {
        T.cx = v.x; T.cy = v.y;
        settleTribe(v.tribe);
      }
      if (v.flags & VF_STRANGER) {  // a castaway reaches the village and is taken in
        v.flags &= ~VF_STRANGER;
        char nm[12]; villagerName(v, nm);
        chronicle(v.tribe, v.x, v.y, "Castaway %s joins %s", nm, T.name);
        if (tileOnScreen(v.x, v.y)) fxTile(FX_HEART, v.x, v.y);
      }
      if (v.aux2 == 77) v.aux2 = 0;  // a captive child arrives
      v.state = S_IDLE;
      return;
    case S_WANDER:
    case S_FESTIVAL:
    case S_SCHOOL:
      if (v.timer) {
        v.timer--;
        if (v.state == S_FESTIVAL && rndi(60) == 0 && tileOnScreen(v.x, v.y)) fxTile(rndi(2) ? FX_HEART : FX_SPARKLE, v.x, v.y);
        return;
      }
      if (v.state == S_SCHOOL && v.edu < 248) {  // a lesson learned
        int gain = 1 + (hasPers(v, PT_CURIOUS) ? 1 : 0);
        for (int t = 0; t < MAX_VILLAGERS; t++) {  // a nurturing teacher brings out the best in pupils
          const Villager& tc = W.v[t];
          if (tc.alive && tc.tribe == v.tribe && tc.job == J_TEACHER && hasPers(tc, PT_NURTURING)) { gain++; break; }
        }
        v.edu += gain;
      }
      v.state = S_IDLE;
      return;
    default: {
      uint32_t t0 = micros();
      decide(v);
      prof[10] += micros() - t0;
      return;
    }
  }
}

// =====================================================================================  animals
static int animalCount(int type) {
  int n = 0;
  for (int i = 0; i < MAX_ANIMALS; i++) n += W.a[i].alive && W.a[i].type == type;
  return n;
}

int spawnAnimal(int type, int x, int y) {
  if (!passable(x, y)) return -1;
  for (int i = 0; i < MAX_ANIMALS; i++)
    if (!W.a[i].alive) {
      Animal& a = W.a[i];
      a.alive = 1; a.type = type; a.x = a.nx = x; a.y = a.ny = y; a.sub = 0; a.timer = rndi(60); a.flip = rndi(2);
      a.home = 0;
      return i;
    }
  return -1;
}

static bool animalStep(Animal& a, int dx, int dy) {
  dx = iclamp(dx, -1, 1); dy = iclamp(dy, -1, 1);
  const int8_t cand[3][2] = {{(int8_t)dx, (int8_t)dy}, {(int8_t)dx, 0}, {0, (int8_t)dy}};
  for (auto& c : cand) {
    int nx = a.x + c[0], ny = a.y + c[1];
    if (!(c[0] || c[1]) || !passable(nx, ny) || terr(nx, ny) == T_MOUNTAIN || tileAt(nx, ny).bld) continue;
    a.nx = nx; a.ny = ny; a.sub = 0;
    if (c[0]) a.flip = c[0] < 0;
    return true;
  }
  return false;
}

// ---- wolves: sheep are their favourite meal, then wild game; a hungry wolf may go for a lone traveller
static void wolfAttack(Animal& a, int vi) {
  Villager& v = W.v[vi];
  Tribe& T = W.t[v.tribe];
  char nm[12]; villagerName(v, nm);
  bool child = v.ageDays < ADULT_DAYS;
  bool tough = v.job == J_SOLDIER || v.job == J_HUNTER || hasPers(v, PT_BRAVE) || hasPers(v, PT_STRONG);
  bool armed = v.job == J_SOLDIER || v.job == J_HUNTER || v.job == J_GUARD || v.job == J_BANDIT;
  bool frail = child || (v.ageDays >= ELDER_DAYS && !armed);  // children and old folk with nothing to fight with
  bool starving = a.home >= 5;  // a starving wolf can't be scared off: it must be killed
  T.threat = 0;
  if (tileOnScreen(v.x, v.y)) fxTile(FX_DUST, v.x, v.y);
  // grown folk fight back with axe, hoe or stick; the tough and the well-armed often win outright
  int fight = child ? 0 : (tough ? 550 : 250) + (hasTech(T, TC_WEAPONRY) ? 100 : 0) + (v.health >= 80 ? 50 : -100);
  if (frail && !child) fight /= 3;  // an old man with a stick
  if (chance(fight)) {
    if (tough && chance(500)) {
      a.alive = 0;
      T.pelts++;
      chronicle(v.tribe, v.x, v.y, "%s of %s slew a wolf", nm, T.name);
    } else if (starving) {  // beaten back, but too hungry to give up: it keeps coming
      int hurt = 10 + rndi(20);
      if (v.health <= hurt) {
        chronicle(v.tribe, v.x, v.y, "A starving wolf killed %s of %s", nm, T.name);
        killVillager(vi, "a wolf");
        a.home = 0; a.timer = 200;
        return;
      }
      v.health -= hurt;
      if (tileOnScreen(v.x, v.y)) chronicle(v.tribe, v.x, v.y, "%s holds off a starving wolf", nm);
      a.timer = 8;
    } else {  // driven off with a bloody nose: it backs away and goes back to hunting game for a while
      if (tileOnScreen(v.x, v.y)) chronicle(v.tribe, v.x, v.y, "%s of %s fought off a wolf", nm, T.name);
      animalStep(a, a.x - v.x, a.y - v.y);
      a.timer = 255;
      a.home = imin(a.home, 1);
    }
    return;
  }
  int dmg = (child ? 45 : 20) + rndi(child ? 35 : 30);
  if (v.health <= dmg) {
    chronicle(v.tribe, v.x, v.y, "Wolves killed %s of %s", nm, T.name);
    killVillager(vi, "a wolf");
    a.home = 0;  // fed
    a.timer = 200;
    return;
  }
  v.health -= dmg;
  chronicle(v.tribe, v.x, v.y, "%s was mauled by wolves", nm);
  releaseTarget(v);
  v.state = S_WANDER; v.task = 95; v.timer = 80; v.pathLen = v.pathPos = 0; v.tx = v.x; v.ty = v.y;
  v.carryAmt = 0;
  // a starving wolf doesn't let go, and one that has a child or an old body down usually doesn't either
  if (starving || (frail && chance(750))) {
    a.timer = 8;  // it comes again in a moment (unless help arrives: two people or anyone armed scare it off)
    return;
  }
  // otherwise it slinks off and won't come back for the wounded straight away
  animalStep(a, a.x - v.x, a.y - v.y);
  a.timer = 255;
  a.home = imin(a.home, 1);
}

// trees (not stumps) within two tiles: cover a wolf will hunt from
static bool woodsNear(int x, int y) {
  for (int yy = y - 2; yy <= y + 2; yy++)
    for (int xx = x - 2; xx <= x + 2; xx++)
      if (inMap(xx, yy) && terr(xx, yy) == T_FOREST && tileAt(xx, yy).res >= 40) return true;
  return false;
}

static void updateWolf(Animal& a, int ai) {
  // people in numbers, or anyone armed, frighten it off
  int fx = 0, fy = 0, near = 0, prey = -1, pd = 99;
  bool armed = false;
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    const Villager& v = W.v[i];
    if (!v.alive || (v.flags & VF_HIDDEN)) continue;
    int d = cheb(v.x, v.y, a.x, a.y);
    if (d <= 2) {
      fx += a.x - v.x; fy += a.y - v.y; near++;
      if (v.job == J_SOLDIER || v.job == J_HUNTER || v.job == J_GUARD || v.job == J_BANDIT || warriorMonk(v)) armed = true;
    }
    if (d <= 6 && d < pd) { pd = d; prey = i; }
  }
  if (near >= 2 || armed) {
    animalStep(a, fx ? fx : rndi(3) - 1, fy ? fy : rndi(3) - 1);
    a.timer = 255;
    return;
  }
  int hunger = a.home, tx = -1, ty = -1;
  if (hunger >= 1) {
    // sheep
    int si = -1, sd = 15;
    for (int i = 0; i < MAX_ANIMALS; i++) {
      const Animal& s = W.a[i];
      if (!s.alive || s.type != A_SHEEP) continue;
      int d = cheb(s.x, s.y, a.x, a.y);
      if (d < sd) { sd = d; si = i; }
    }
    if (si >= 0) {
      Animal& s = W.a[si];
      if (sd <= 1) {
        int owner = -1;
        if (s.home && W.b[s.home - 1].type == B_PASTURE) owner = W.b[s.home - 1].tribe;
        if (owner >= MAX_TRIBES) owner = -1;
        // a herder close by may drive it off
        for (int i = 0; owner >= 0 && i < MAX_VILLAGERS; i++) {
          Villager& h = W.v[i];
          if (!h.alive || h.tribe != owner || h.job != J_HERDER || (h.flags & VF_HIDDEN) || cheb(h.x, h.y, s.x, s.y) > 3) continue;
          if (chance(hasPers(h, PT_BRAVE) || hasPers(h, PT_STRONG) ? 700 : 400)) {
            if (chance(250)) { a.alive = 0; W.t[owner].pelts++; }
            else a.timer = 255;
            if (tileOnScreen(s.x, s.y)) fxTile(FX_DUST, s.x, s.y);
            return;
          }
          break;
        }
        s.alive = 0;
        a.home = 0;
        a.timer = 150;  // a full belly
        if (tileOnScreen(s.x, s.y)) fxTile(FX_SKULL, s.x, s.y);
        if (owner >= 0) {
          W.t[owner].threat = 0;
          if (rndi(3) == 0) chronicle(owner, s.x, s.y, "Wolves took a sheep from %s", W.t[owner].name);
        }
        return;
      }
      tx = s.x; ty = s.y;
    }
  }
  if (tx < 0 && hunger >= 1) {
    // wild game
    int gi = -1, gd = 9;
    for (int i = 0; i < MAX_ANIMALS; i++) {
      const Animal& g = W.a[i];
      if (!g.alive || (g.type != A_DEER && g.type != A_BOAR)) continue;
      int d = cheb(g.x, g.y, a.x, a.y);
      if (d < gd) { gd = d; gi = i; }
    }
    if (gi >= 0) {
      Animal& g = W.a[gi];
      if (gd <= 1) {
        if (chance(g.type == A_BOAR ? 300 : 500)) { g.alive = 0; a.home = 0; a.timer = 150; return; }
        g.timer = 255;  // it bolts
      } else { tx = g.x; ty = g.y; }
    }
  }
  if (tx < 0 && prey >= 0 && hunger >= (isNight() ? 2 : 3)) {
    // a lone traveller out in the wilds; only a starving wolf dares the tilled land around a settlement
    const Villager& v = W.v[prey];
    bool settled = owner(v.x, v.y) == v.tribe + 1;
    bool alone = cheb(v.x, v.y, W.t[v.tribe].cx, W.t[v.tribe].cy) > 5 && v.state != S_SLEEP &&
                 (!settled || hunger >= (isNight() ? 5 : 7));
    for (int i = 0; alone && i < MAX_VILLAGERS; i++) {
      const Villager& o = W.v[i];
      if (i != prey && o.alive && !(o.flags & VF_HIDDEN) && cheb(o.x, o.y, v.x, v.y) <= 3) alone = false;
    }
    if (alone) {
      if (pd <= 1) { wolfAttack(a, prey); return; }
      tx = v.x; ty = v.y;
    }
  }
  // wolves keep to the woods and their edges; only a starving one hunts out across open, cleared land
  bool bold = hunger >= 4;
  if (tx >= 0 && !bold && !woodsNear(tx, ty)) tx = -1;
  if (tx >= 0) {
    if (animalStep(a, tx - a.x, ty - a.y)) { a.timer = 254; return; }
  }
  if (!bold && !woodsNear(a.x, a.y)) {  // caught in the open: head for the nearest cover
    int bx = -1, by = -1, bd = 99;
    for (int y = a.y - 6; y <= a.y + 6; y++)
      for (int x = a.x - 6; x <= a.x + 6; x++)
        if (inMap(x, y) && terr(x, y) == T_FOREST && tileAt(x, y).res >= 40 && cheb(x, y, a.x, a.y) < bd) {
          bd = cheb(x, y, a.x, a.y); bx = x; by = y;
        }
    if (bx >= 0 && animalStep(a, bx - a.x, by - a.y)) { a.timer = 20 + rndi(20); return; }
  }
  // roam the wilds; a sated wolf keeps away from settled land
  for (int tries = 0; tries < 4; tries++) {
    int dx = rndi(3) - 1, dy = rndi(3) - 1, nx = a.x + dx, ny = a.y + dy;
    if (!inMap(nx, ny) || (hunger < 2 && owner(nx, ny))) continue;
    if (!bold && woodsNear(a.x, a.y) && !woodsNear(nx, ny)) continue;
    if (animalStep(a, dx, dy)) break;
  }
  a.timer = 15 + rndi(40);
  (void)ai;
}

static void updateAnimal(Animal& a) {
  if (!a.alive) return;
  if (a.x != a.nx || a.y != a.ny) {
    int sp = a.timer == 255 ? 40 : (a.timer == 254 ? 30 : (a.type == A_WOLF ? 18 : (a.type == A_BEAR ? 9 : 14)));
    int s = a.sub + sp;
    if (s >= 256) { a.x = a.nx; a.y = a.ny; a.sub = 0; if (a.timer == 255) a.timer = 10; else if (a.timer == 254) a.timer = 0; }
    else a.sub = s;
    return;
  }
  if (a.timer && a.timer < 254) { a.timer--; return; }
  if (a.type == A_WOLF) { updateWolf(a, (int)(&a - W.a)); return; }
  if (a.type == A_BEAR) {
    // bears sleep the winter away in their dens, and wake hungry
    if (curSeason() == WINTER) { a.timer = 200; return; }
    // a bear keeps to the rocks near its cave and swipes at anyone who wanders too close
    int close = -1, crowd = 0;
    for (int i = 0; i < MAX_VILLAGERS; i++) {
      const Villager& v = W.v[i];
      if (!v.alive || (v.flags & VF_HIDDEN)) continue;
      int d = cheb(v.x, v.y, a.x, a.y);
      if (d <= 2) crowd++;
      if (d <= 1) close = i;
    }
    // it leaves groups alone; fresh out of the den in early spring it is hungry and short-tempered
    bool hungry = curSeason() == SPRING && dayOfSeason() < DAYS_PER_SEASON / 2;
    if (close >= 0 && crowd < 2 && chance(hungry ? 200 : 100)) { bearAttack(a, close); return; }
    for (int tries = 0; tries < 4; tries++) {
      int dx = rndi(3) - 1, dy = rndi(3) - 1, nx = a.x + dx, ny = a.y + dy;
      bool rocky = false;
      for (int yy = ny - 2; yy <= ny + 2 && !rocky; yy++)
        for (int xx = nx - 2; xx <= nx + 2 && !rocky; xx++) rocky = inMap(xx, yy) && terr(xx, yy) == T_MOUNTAIN;
      if (rocky && animalStep(a, dx, dy)) break;
    }
    a.timer = 40 + rndi(80);
    return;
  }
  if (a.type == A_SHEEP) {  // graze around the home pasture, never flee
    int hx = a.x, hy = a.y;
    if (a.home) {
      const Building& b = W.b[a.home - 1];
      if (b.type == B_PASTURE) { hx = b.x; hy = b.y; } else a.home = 0;
    }
    int dx = rndi(3) - 1, dy = rndi(3) - 1, nx = a.x + dx, ny = a.y + dy;
    if ((dx || dy) && passable(nx, ny) && terr(nx, ny) != T_MOUNTAIN && (!a.home || cheb(nx, ny, hx, hy) <= 2) &&
        (!tileAt(nx, ny).bld || tileAt(nx, ny).bld == a.home)) {
      a.nx = nx; a.ny = ny; a.sub = 0;
      if (dx) a.flip = dx < 0;
    }
    a.timer = 40 + rndi(80);
    return;
  }
  // flee from nearby villagers
  int fx = 0, fy = 0; bool flee = false;
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    const Villager& v = W.v[i];
    if (!v.alive || (v.flags & VF_HIDDEN)) continue;
    if (cheb(v.x, v.y, a.x, a.y) <= 2) { fx += a.x - v.x; fy += a.y - v.y; flee = true; }
  }
  int dx, dy;
  if (flee) { dx = fx > 0 ? 1 : (fx < 0 ? -1 : rndi(3) - 1); dy = fy > 0 ? 1 : (fy < 0 ? -1 : rndi(3) - 1); }
  else { dx = rndi(3) - 1; dy = rndi(3) - 1; }
  int nx = a.x + dx, ny = a.y + dy;
  if ((dx || dy) && passable(nx, ny) && !tileAt(nx, ny).bld && terr(nx, ny) != T_MOUNTAIN) {
    a.nx = nx; a.ny = ny; a.sub = 0;
    if (dx) a.flip = dx < 0;
  }
  a.timer = flee ? 255 : 25 + rndi(70);
}

// =====================================================================================  tribes
static const uint8_t NUM_COLORS = 7;

int foundTribe(int x, int y, int parent, int settlers, bool withCamp) {
  int k = -1, towns = 0;
  for (int i = 0; i < MAX_TRIBES; i++) towns += isTown(i);
  if (towns >= MAX_SETTLEMENTS) return -1;
  for (int i = 0; i < MAX_TRIBES; i++) if (!W.t[i].alive) { k = i; break; }
  if (k < 0) return -1;
  W.dynasty[k] = 0;  // a new town in an old slot: no throne yet (nor the old town's truce, golden age or plague)
  W.truce[k] = W.golden[k] = W.plague[k] = 0;
  W.reach[k] = REACH_MIN; W.reachCd[k] = 0;
  W.ch.coffers[k] = 0; W.ch.clergy[k] = W.ch.strife[k] = W.ch.holyWar[k] = W.ch.warDays[k] = 0;
  W.ch.pilgrimCd[k] = 24; W.ch.zeal[k] = W.ch.steadfast[k] = 0;
  for (int i = 0; i < MAX_TRIBES; i++) if (W.ch.holyWar[i] == k + 1) W.ch.holyWar[i] = 0;
  // pick an unused colour
  bool used[NUM_COLORS] = {0};
  for (int i = 0; i < MAX_TRIBES; i++) if (isTown(i)) used[W.t[i].color % NUM_COLORS] = true;
  int c0 = rndi(NUM_COLORS), color = c0;
  for (int i = 0; i < NUM_COLORS; i++) if (!used[(c0 + i) % NUM_COLORS]) { color = (c0 + i) % NUM_COLORS; break; }

  Tribe& T = W.t[k];
  memset(&T, 0, sizeof(T));
  T.alive = 1; T.color = color; T.parent = parent;
  T.cx = x; T.cy = y;
  T.happiness = 60; T.founded = (uint16_t)curDay();
  T.food = 45; T.wood = 12;
  // unique-ish name
  for (int tries = 0; tries < 10; tries++) {
    makeTribeName((uint16_t)rnd(), T.name);
    bool dup = false;
    for (int i = 0; i < MAX_TRIBES; i++) if (i != k && W.t[i].alive && !strcmp(W.t[i].name, T.name)) dup = true;
    if (!dup) break;
  }
  for (int i = 0; i < MAX_TRIBES; i++) { W.rel[k][i] = W.rel[i][k] = isBand(i) ? -100 : 0; }
  T.banditHits = 255;
  T.gold = 10;
  if (parent < MAX_TRIBES) relAdd(k, parent, -25);
  T.aptitude = 70 + rndi(61);
  T.researching = 255;
  T.deity = (parent < MAX_TRIBES && rndi(10) < 6) ? W.t[parent].deity : rndi(DE_COUNT);
  T.devotion = 25 + rndi(20);
  T.threat = 255;

  if (withCamp) {
    settleTribe(k);
    for (int s = 0; s < settlers; s++) {
      int vx = x + rndi(5) - 2, vy = y + rndi(5) - 2;
      if (!passable(vx, vy)) { vx = x; vy = y; }
      int vi = spawnVillager(k, vx, vy, YEARS(14) + rndi(YEARS(26)));
      if (vi >= 0 && s < 2) W.v[vi].flags = (W.v[vi].flags & ~VF_FEMALE) | (s == 0 ? VF_FEMALE : 0);
    }
  }
  return k;
}

static void settleTribe(int k) {
  Tribe& T = W.t[k];
  int x = T.cx, y = T.cy;
  if (tileAt(x, y).bld) {  // find a free spot nearby
    PlaceCtx p = {k, x, y, 0, 6, true};
    int i = bfs(x, y, pBuildSite, &p, 400);
    if (i >= 0) { x = i % MAP_W; y = i / MAP_W; }
  }
  if (terr(x, y) == T_MOUNTAIN || terr(x, y) == T_HILL) setTerr(x, y, T_GRASS);
  T.cx = x; T.cy = y;
  int c = placeBuilding(B_CENTER, k, x, y, true);
  T.centerB = c + 1;
  T.settled = 1;
  for (int n = 0; n < 2; n++) {
    int s = findBuildSite(k, 2, 4);
    if (s >= 0) placeBuilding(B_TENT, k, s % MAP_W, s / MAP_W, true);
  }
  // a few starter fields
  int made = 0;
  for (int r = 2; r <= 4 && made < 3; r++)
    for (int yy = y - r; yy <= y + r && made < 3; yy++)
      for (int xx = x - r; xx <= x + r && made < 3; xx++)
        if (inMap(xx, yy) && cheb(xx, yy, x, y) == r && terr(xx, yy) == T_GRASS && !tileAt(xx, yy).bld &&
            !(tileAt(xx, yy).t & TF_BUSH) && rndi(3) == 0) {
          setTerr(xx, yy, T_FARM); tileAt(xx, yy).res = 0; made++;
        }
  if (T.parent < MAX_TRIBES)  // (a milestone only if it lasts: see the first anniversary)
    chronicle(k, x, y, "Outcasts of %s found %s", W.t[T.parent].name, T.name);
  else if (curDay() > 0)
    milestone(k, x, y, "Settlers found %s", T.name);
  else
    chronicle(k, x, y, "The %s people make camp", T.name);
  if (tileOnScreen(x, y)) fxTile(FX_SPARKLE, x, y);
  if (curDay() > 0) sfx(SFX_TRIBE);
  recomputeTerritory(false);
}

static void tribeDies(int k, bool quietly = false) {
  Tribe& T = W.t[k];
  if (!quietly) milestone(k, T.cx, T.cy, "%s is no more. Only ruins remain", T.name);
  sfx(SFX_DEATH);
  for (int i = 0; i < MAX_BUILDINGS; i++) if (W.b[i].type && W.b[i].tribe == k) ruinBuilding(i);
  for (int i = 0; i < MAP_N; i++) if ((W.tiles[i].meta & 7) == k + 1) W.tiles[i].meta &= ~7;
  T.alive = 0;
  T.liege = 0;
  T.outlaw = 0;
  W.reach[k] = W.reachCd[k] = 0;
  W.dynasty[k] = 0;  // the throne goes with the town
  T.duelA = T.duelB = T.duelFor = 0;
  for (int i = 0; i < MAX_TRIBES; i++) {
    W.rel[k][i] = W.rel[i][k] = 0;
    if (W.t[i].liege == k + 1) W.t[i].liege = 0;  // its vassals go free
  }
  if (W.crown == k + 1) {
    W.crown = 0;
    chronicle(-1, T.cx, T.cy, "The island's crown lies vacant");
  }
}

void tribeCounts() {
  for (int k = 0; k < MAX_TRIBES; k++) { W.t[k].pop = 0; W.t[k].adults = 0; W.t[k].housing = 0; }
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    const Villager& v = W.v[i];
    if (!v.alive) continue;
    Tribe& T = W.t[v.tribe];
    if (T.pop < 255) T.pop++;
    if (v.job != J_CHILD && v.job != J_ELDER && T.adults < 255) T.adults++;
  }
  for (int i = 0; i < MAX_BUILDINGS; i++) {
    const Building& b = W.b[i];
    if (b.tribe < MAX_TRIBES && bUsable(b)) W.t[b.tribe].housing = imin(255, W.t[b.tribe].housing + BI[b.type].cap);
  }
}

int findTribeAt(int tx, int ty) {
  if (inMap(tx, ty)) {
    uint8_t o = owner(tx, ty);
    if (o && W.t[o - 1].alive) return o - 1;
  }
  int best = 13, bk = -1;
  for (int k = 0; k < MAX_TRIBES; k++)
    if (W.t[k].alive) {
      int d = cheb(tx, ty, W.t[k].cx, W.t[k].cy);
      if (d < best) { best = d; bk = k; }
    }
  return bk;
}

static void recomputeTerritory(bool friction) {
  for (int i = 0; i < MAP_N; i++) W.tiles[i].meta &= ~7;
  static uint8_t contested[MAX_TRIBES][MAX_TRIBES];
  memset(contested, 0, sizeof(contested));
  // Pass 1: standing town buildings always keep their immediate r=2 footprint
  for (int i = 0; i < MAX_BUILDINGS; i++) {
    const Building& b = W.b[i];
    if (!b.type || b.type == B_RUIN || b.tribe >= MAX_TRIBES || !isTown(b.tribe)) continue;  // outlaws hold no land
    const int r = 2;
    for (int y = b.y - r; y <= b.y + r; y++)
      for (int x = b.x - r; x <= b.x + r; x++) {
        if (!inMap(x, y)) continue;
        int dx = x - b.x, dy = y - b.y;
        if (dx * dx + dy * dy > r * r + r) continue;
        Tile& t = tileAt(x, y);
        uint8_t o = t.meta & 7;
        if (!o) t.meta |= b.tribe + 1;
        else if (o != b.tribe + 1 && contested[b.tribe][o - 1] < 255) contested[b.tribe][o - 1]++;
      }
  }
  // Pass 2: each town's Hall sphere of influence divides cleanly by closest Hall distance
  int hr[MAX_TRIBES];
  for (int k = 0; k < MAX_TRIBES; k++)
    hr[k] = (isTown(k) && W.t[k].settled && W.t[k].centerB) ? reachOf(k) : 0;
  for (int k = 0; k < MAX_TRIBES; k++) {
    int r = hr[k];
    if (!r) continue;
    int cx = W.t[k].cx, cy = W.t[k].cy, r2 = r * r + r;
    for (int y = cy - r; y <= cy + r; y++)
      for (int x = cx - r; x <= cx + r; x++) {
        if (!inMap(x, y)) continue;
        int dx = x - cx, dy = y - cy;
        int d2 = dx * dx + dy * dy;
        if (d2 > r2) continue;
        Tile& t = tileAt(x, y);
        uint8_t o = t.meta & 7;
        if (o && o != k + 1) {
          if (contested[k][o - 1] < 255) contested[k][o - 1]++;
          continue;
        }
        bool yield = false;
        for (int q = 0; q < MAX_TRIBES; q++) {
          if (q == k || !hr[q]) continue;
          int qdx = x - W.t[q].cx, qdy = y - W.t[q].cy;
          int qd2 = qdx * qdx + qdy * qdy;
          if (qd2 <= hr[q] * hr[q] + hr[q]) {
            if (q < k && contested[k][q] < 255) contested[k][q]++;
            if (qd2 < d2 || (qd2 == d2 && q < k)) yield = true;
          }
        }
        if (!yield && !o) t.meta |= k + 1;
      }
  }
  if (friction) {
    for (int a = 0; a < MAX_TRIBES; a++)
      for (int b = a + 1; b < MAX_TRIBES; b++)
        if ((int)contested[a][b] + (int)contested[b][a] > 8 && rndi(2)) relAdd(a, b, -1);
  }
}

static void assignJobs(int k) {
  Tribe& T = W.t[k];
  static int16_t able[MAX_VILLAGERS];
  int A = 0;
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    Villager& v = W.v[i];
    if (!v.alive || v.tribe != k) continue;
    if ((v.flags & (VF_JAILED | VF_CAPTIVE)) || v.state == S_DUEL || v.state == S_ESCORT || v.state == S_AMBUSH || v.state == S_ATSEA)
      continue;
    if (v.ageDays < APPRENTICE_DAYS) { v.job = J_CHILD; continue; }  // from 9, apprentices work
    if (v.ageDays >= ELDER_DAYS) { if (v.job != J_TRADER) v.job = J_ELDER; continue; }
    if (v.job == J_TRADER || v.state == S_MIGRATE || v.state == S_RAID_GO || v.state == S_RAID_BACK || v.state == S_PILGRIM) continue;
    able[A++] = i;
  }
  if (!A) return;
  int season = curSeason();
  int want[J_COUNT] = {0};
  int builders = 0;
  if (T.project) builders = (A >= 8 ? 2 : 1) + (A >= 24 ? 1 : 0) + (T.trait == TR_BUILDER ? 1 : 0);
  else if ((hasTech(T, TC_ROADS) || T.roads) && A >= 10) builders = 1;  // road crew
  if (T.repairs) builders += 1 + (T.repairs >= 6 ? 1 : 0) + (T.repairs >= 14 ? 1 : 0);  // upkeep
  if (stormYear() && A >= 12) builders++;
  builders = imin(builders, A / 3 + 1);
  want[J_BUILDER] = builders;
  int R = A - builders;
  // specialists staff the buildings unlocked by research
  {
    int kids = 0;
    for (int i = 0; i < MAX_VILLAGERS; i++)
      if (W.v[i].alive && W.v[i].tribe == k && W.v[i].job == J_CHILD && W.v[i].ageDays >= YEARS(6)) kids++;
    int spec[J_COUNT] = {0};
    if (tribeHas(k, B_CLINIC)) spec[J_DOCTOR] = 1 + T.pop / 25;
    if (tribeHas(k, B_HOSPITAL)) spec[J_SURGEON] = 1;
    if (tribeHas(k, B_SCHOOL) && kids) spec[J_TEACHER] = 1 + kids / 12;
    if (tribeHas(k, B_TEMPLE)) spec[J_PRIEST] = 1 + T.pop / 30 + (T.trait == TR_PIOUS ? 1 : 0);
    if (s_order[k] >= 0) spec[J_MONK] = imin(5, 2 + T.pop / 25);
    spec[J_HERDER] = countB(k, B_PASTURE);
    if (tribeHas(k, B_WORKSHOP)) spec[J_SMITH] = 1;
    if (tribeHas(k, B_BARRACKS))
      spec[J_SOLDIER] = 1 + T.pop / 15 + (T.trait == TR_HOTHEAD ? 1 : 0) + (T.threat < 4 ? 1 : 0) +
                        (vassalCount(k) || W.crown == k + 1 ? 1 : 0);
    if (tribeHas(k, B_LIBRARY)) spec[J_SCHOLAR] = 1 + T.pop / 20 + (T.trait == TR_SCHOLAR ? 1 : 0);
    else if (tribeHas(k, B_SCHOOL) && T.era >= 2) spec[J_SCHOLAR] = 1;
    if (tribeHas(k, B_GUARDHOUSE)) spec[J_GUARD] = imax(1, T.pop / 12);  // a city guard for every 12 souls
    if (T.prisoners) spec[J_JAILOR] = countB(k, B_JAIL) + countB(k, B_DUNGEON) * 3;
    // the food trades
    if (tribeHas(k, B_WINDMILL)) spec[J_MILLER] = 1;
    if (tribeHas(k, B_BAKERY)) spec[J_BAKER] = 1 + T.pop / 40;
    spec[J_BREWER] = countB(k, B_BREWERY) + countB(k, B_WINERY);
    if (tribeHas(k, B_TAVERN)) spec[J_INNKEEPER] = 1;
    // from Town on, foresters keep a woodlot on the town's land (more when its woods are thin)
    if (T.era >= 3 && !T.outlaw) spec[J_FORESTER] = 1 + T.pop / 40 + (woodlot[k] < 15 + T.pop / 4 ? 1 : 0);
    int budget = R * 3 / 5;  // a big town runs on its trades: up to three fifths of the workforce
    // posts filled in order of need: prisoners minded, the sick tended, the temple and the flocks kept,
    // bread baked, then the swords, then the rest
    static const uint8_t prio[] = {J_JAILOR, J_DOCTOR, J_PRIEST, J_MONK, J_HERDER, J_MILLER, J_BAKER, J_GUARD, J_FORESTER, J_BREWER,
                                   J_INNKEEPER, J_SOLDIER, J_TEACHER, J_SMITH, J_SURGEON, J_SCHOLAR};
    for (uint8_t j : prio) {
      if (budget <= 0) break;
      int n = imin(spec[j], budget);
      want[j] = n; budget -= n; R -= n;
    }
  }
  int w[J_COUNT] = {0};
  int edible = T.food + imax(0, T.grain) + imax(0, T.veg) + imax(0, T.fruit);  // the pot plus the raw stores
  bool hungry = edible < T.pop * 3;
  w[J_FARMER] = season == WINTER ? 0 : (season == AUTUMN ? 3 : 6) + (hungry ? 2 : 0);
  if (edible > T.pop * 30) w[J_FARMER] = imin(w[J_FARMER], 2);  // granaries are bursting
  // stop hoarding: cutters and miners rest once the stockpile is comfortable
  // (but firewood for the winter comes first: each home burns a load or two a night)
  bool cold = season == AUTUMN || season == WINTER;
  int winterWood = cold ? T.pop * 6 + 40 : 0;  // a 12-night winter burns a lot of wood
  int woodCap = 60 + T.era * 50 + winterWood, stoneCap = 40 + T.era * 50 + T.repairs * 2;
  w[J_WOOD] = T.wood < 20 + T.era * 10 + winterWood ? 4 + (winterWood ? 2 : 0) : (T.wood < woodCap ? 2 : 0);
  w[J_MINER] = T.era >= 1 ? (T.stone < 25 + T.era * 10 ? 3 : (T.stone < stoneCap ? 1 : 0))
                          : (T.stone < 10 && T.pop >= 8 ? 1 : 0);
  // a crew for the mine, while it has ore the town wants (gold always)
  for (int i = 0; i < MAX_BUILDINGS; i++) {
    const Building& b = W.b[i];
    if (b.type == B_MINE && b.tribe == k && b.progress >= 100 && b.age && (b.pad || T.iron < ironWanted(T, k) + 30)) {
      w[J_MINER] += 2;
      break;
    }
  }
  // coast and game near?
  g_predTribe = k;
  bool coast = bfs(T.cx, T.cy, pShore, nullptr, 1800) >= 0;
  w[J_FISHER] = coast ? (hungry ? 4 : 2) + (season == WINTER ? 2 : 0) : 0;
  w[J_HUNTER] = nearestAnimal(T.cx, T.cy, 24) >= 0 ? (hungry || season == WINTER ? 2 : 1) : 0;
  int wolves = wolvesNear(T.cx, T.cy, 20);
  if (wolves) w[J_HUNTER] += 1 + wolves;  // wolves about: send out the hunters
  if (cold && T.pelts < T.pop / 4 && hasTech(T, TC_TANNING)) w[J_HUNTER] += 1;
  w[J_GATHER] = (season == SUMMER || season == AUTUMN) ? 2 : 0;
  int wsum = 0;
  for (int j = 0; j < J_COUNT; j++) wsum += w[j];
  if (wsum == 0) { w[J_WOOD] = 1; wsum = 1; }
  int given = 0, rem[J_COUNT] = {0};
  for (int j = 0; j < J_COUNT; j++) {
    if (!w[j]) continue;
    want[j] += R * w[j] / wsum;
    given += R * w[j] / wsum;
    rem[j] = (R * w[j]) % wsum;
  }
  while (given < R) {
    int bj = -1, br = -1;
    for (int j = 0; j < J_COUNT; j++) if (w[j] && rem[j] > br) { br = rem[j]; bj = j; }
    if (bj < 0) break;
    want[bj]++; rem[bj] = -1; given++;
  }
  // Talent-based assignment that keeps people in their jobs where possible:
  // 1) over-staffed jobs release their least talented workers, 2) open posts go to the most talented free person,
  //    specialists first, 3) a free person much better suited than an incumbent can take over a specialist post.
  int have[J_COUNT] = {0};
  static uint8_t isFree[MAX_VILLAGERS];
  for (int n = 0; n < A; n++) {
    Villager& v = W.v[able[n]];
    bool valid = v.job != J_NONE && v.job != J_CHILD && v.job != J_ELDER && v.job < J_COUNT;
    isFree[n] = !valid;
    if (valid) have[v.job]++;
  }
  for (int j = 1; j < J_COUNT; j++)
    while (have[j] > want[j]) {
      int worst = -1, wt = 99;
      for (int n = 0; n < A; n++)
        if (!isFree[n] && W.v[able[n]].job == j && talent(W.v[able[n]], j) < wt) { wt = talent(W.v[able[n]], j); worst = n; }
      if (worst < 0) break;
      isFree[worst] = 1; have[j]--;
    }
  static const uint8_t order[] = {J_PRIEST, J_MONK, J_DOCTOR, J_SURGEON, J_TEACHER, J_SMITH, J_SOLDIER, J_SCHOLAR, J_GUARD,
                                  J_JAILOR, J_MILLER, J_BAKER, J_BREWER, J_INNKEEPER, J_HERDER, J_FORESTER,
                                  J_BUILDER, J_HUNTER, J_FARMER, J_FISHER, J_WOOD, J_MINER, J_GATHER};
  for (uint8_t j : order)
    while (have[j] < want[j]) {
      int best = -1, bt = -99;
      for (int n = 0; n < A; n++)
        if (isFree[n] && talent(W.v[able[n]], j) > bt) { bt = talent(W.v[able[n]], j); best = n; }
      if (best < 0) break;
      Villager& v = W.v[able[best]];
      if (v.job != j && (v.state == S_TOWORK || v.state == S_WORK)) { releaseTarget(v); v.state = S_IDLE; v.pathLen = v.pathPos = 0; }
      v.job = j; isFree[best] = 0; have[j]++;
    }
  for (int n = 0; n < A; n++)
    if (isFree[n]) {  // anyone left over gathers
      Villager& v = W.v[able[n]];
      if (v.state == S_TOWORK || v.state == S_WORK) { releaseTarget(v); v.state = S_IDLE; v.pathLen = v.pathPos = 0; }
      v.job = J_GATHER;
    }
  // a natural talent may take over a specialist post from someone poorly suited (one swap a day)
  for (int i = 0; i < 16; i++) {  // the specialist posts (everything before the builders in order[])
    uint8_t j = order[i];
    int inc = -1, it = 99, cand = -1, ct = -99;
    for (int n = 0; n < A; n++) {
      const Villager& v = W.v[able[n]];
      int t = talent(v, j);
      if (v.job == j) { if (t < it) { it = t; inc = n; } }
      else if (v.job != J_BUILDER && t > ct) { ct = t; cand = n; }
    }
    if (inc >= 0 && cand >= 0 && ct >= it + 3) {
      Villager& a = W.v[able[inc]];
      Villager& b = W.v[able[cand]];
      uint8_t bj = b.job;
      if (b.state == S_TOWORK || b.state == S_WORK) { releaseTarget(b); b.state = S_IDLE; b.pathLen = b.pathPos = 0; }
      if (a.state == S_TOWORK || a.state == S_WORK) { releaseTarget(a); a.state = S_IDLE; a.pathLen = a.pathPos = 0; }
      b.job = j; a.job = bj;
      break;
    }
  }
}

static void chooseProject(int k) {
  Tribe& T = W.t[k];
  if (T.project) {
    Building& b = W.b[T.project - 1];
    if (!b.type || b.type == B_RUIN || b.tribe != k) T.project = 0;
    else return;
  }
  int want = B_NONE, upgrade = -1;
  bool rich = T.wood >= 60 && (T.era < 2 || T.stone >= 40);
  int buffer = (rich ? 5 : 2) + (T.trait == TR_BUILDER ? 3 : 0);
  int kids = 0;
  for (int i = 0; i < MAX_VILLAGERS; i++) kids += W.v[i].alive && W.v[i].tribe == k && W.v[i].job == J_CHILD;
  g_predTribe = k;
  bool coast = bfs(T.cx, T.cy, pShore, nullptr, 900) >= 0;
  // a mine, if there are mountains within reach (a town may work two)
  int mineSite = -1;
  if (canBuild(k, B_MINE) && countB(k, B_MINE) < (T.era >= 3 ? 2 : 1) && !T.outlaw) mineSite = findMineSite(k, 10 + T.era * 3);
  if (T.pop + buffer > T.housing) {
    if (canBuild(k, B_HOUSE) && T.stone >= BI[B_HOUSE].stone + 2) want = B_HOUSE;
    else if (T.era >= 1 || T.wood >= 14) want = B_HUT;
    else want = B_TENT;
  } else {
    // what the ruler cares for: a pious or principled one won't have a brothel; a fighter likes a pit
    const Villager* L = ruler(k);
    bool prude = T.trait == TR_PIOUS || (L && (hasPers(*L, PT_PIOUS) || hasPers(*L, PT_PRINCIPLED)));
    bool vice = !prude && !zealous(k) && (T.corruption >= 10 || T.devotion < 30 ||
                           (L && (hasPers(*L, PT_GREEDY) || hasPers(*L, PT_SLY) || hasPers(*L, PT_DEVIOUS))));
    bool brawny = T.trait == TR_HOTHEAD || T.pop >= 45 ||
                  (L && (hasPers(*L, PT_BRAVE) || hasPers(*L, PT_QUARREL) || hasPers(*L, PT_RECKLESS)));
    int water = s_water[k];
    // civic buildings, in priority order; each needs its technology
    struct Want { uint8_t type; bool need; };
    const Want list[] = {
        {B_STORE, !countB(k, B_STORE) && T.pop >= 8},
        {B_WELL, countB(k, B_WELL) < (countB(k, B_AQUEDUCT) ? 1 : 1 + T.pop / 30)},
        {B_CLINIC, !countB(k, B_CLINIC) && T.pop >= 8},
        {B_SCHOOL, !countB(k, B_SCHOOL) && kids >= 2},
        {B_TEMPLE, !countB(k, B_TEMPLE) && T.trait == TR_PIOUS},
        {B_PASTURE, countB(k, B_PASTURE) < imin(3, 1 + T.pop / 20)},
        {B_DOCK, countB(k, B_DOCK) < (T.era >= 3 && T.pop >= 40 ? 2 : 1) && coast},  // a big harbour town runs two boats
        {B_MARKET, !countB(k, B_MARKET)},
        {B_WORKSHOP, !countB(k, B_WORKSHOP)},
        {B_MINE, mineSite >= 0},
        {B_TEMPLE, !countB(k, B_TEMPLE)},
        {B_HOSPITAL, !countB(k, B_HOSPITAL) && T.pop >= 18},
        {B_AQUEDUCT, !countB(k, B_AQUEDUCT)},                              // (cities only)
        {B_WATERTOWER, countB(k, B_WATERTOWER) < (T.pop >= 30 ? 1 + T.pop / 45 : 0) && water < 100},
        {B_SEWER, !countB(k, B_SEWER) && countB(k, B_AQUEDUCT)},
        {B_LIBRARY, !countB(k, B_LIBRARY) && T.pop >= 16},
        {B_BARRACKS, !countB(k, B_BARRACKS) && (T.pop >= 20 || T.threat < 8)},
        {B_GRANARY, countB(k, B_GRANARY) < 1 + T.pop / 50 && T.farms >= 8},
        {B_ORCHARD, countB(k, B_ORCHARD) < imin(3, 1 + T.pop / 25)},
        {B_WINDMILL, !countB(k, B_WINDMILL) && T.pop >= 16},
        {B_BAKERY, !countB(k, B_BAKERY) && countB(k, B_WINDMILL)},
        {B_BREWERY, !countB(k, B_BREWERY) && T.pop >= 14},
        {B_WINERY, !countB(k, B_WINERY) && countB(k, B_ORCHARD) >= 2},
        {B_TAVERN, !countB(k, B_TAVERN) && T.pop >= 16 && (countB(k, B_BREWERY) || countB(k, B_WINERY))},
        {B_DANCEHALL, !countB(k, B_DANCEHALL) && T.pop >= 20},
        {B_THEATRE, !countB(k, B_THEATRE) && T.pop >= 30},
        {B_ARENA, !countB(k, B_ARENA) && T.pop >= 45},                      // (cities only)
        {B_PIT, !countB(k, B_PIT) && T.pop >= 24 && brawny},
        {B_BROTHEL, !countB(k, B_BROTHEL) && T.pop >= 30 && vice},
        {B_BATHHOUSE, !countB(k, B_BATHHOUSE) && T.filth >= 25},
        {B_JAIL, !countB(k, B_JAIL) && !countB(k, B_DUNGEON) && T.pop >= 18 && (T.crime >= 10 || T.pop >= 30)},
        {B_GUARDHOUSE, !countB(k, B_GUARDHOUSE) && T.crime >= 15},
        {B_TOWER, countB(k, B_TOWER) < imax(0, T.era - 2) + (T.trait == TR_HOTHEAD ? 1 : 0)},
        {B_STORE, countB(k, B_STORE) < 2 && T.pop >= 30},
        {B_WELL, countB(k, B_WELL) < 2 + T.pop / 25 && water < 100},  // more wells: cleaner water, buckets for fires
    };
    for (const Want& w : list)  // (the newer works also need the gold for them, with some left over)
      if (w.need && canBuild(k, w.type) && (!bGold(w.type) || T.gold >= bGold(w.type) + 20 + T.pop)) { want = w.type; break; }
    // a city whose jail is bursting rebuilds it as a dungeon
    if (want == B_NONE && canBuild(k, B_DUNGEON) && T.cells && !countB(k, B_DUNGEON) &&
        ((T.prisoners + 1 >= T.cells && T.crime >= 25) || T.crime >= 50))
      for (int i = 0; i < MAX_BUILDINGS; i++) {
        Building& b = W.b[i];
        if (b.tribe == k && b.type == B_JAIL && b.progress >= 100 && !b.ntype) { upgrade = i; want = B_DUNGEON; break; }
      }
    // a devout city's church rebuilds the temple as a cathedral, with its own gold
    if (want == B_NONE && canBuild(k, B_CATHEDRAL) && hasTech(T, TC_ENGINEERING) && !countB(k, B_CATHEDRAL) &&
        T.devotion >= 55 && W.ch.coffers[k] >= CATHEDRAL_GOLD + 100)
      for (int i = 0; i < MAX_BUILDINGS; i++) {
        Building& b = W.b[i];
        if (b.tribe == k && b.type == B_TEMPLE && b.progress >= 100 && !b.ntype) { upgrade = i; want = B_CATHEDRAL; break; }
      }
    // ...and then founds a holy order, whose monastery stands out past the houses
    if (want == B_NONE && canBuild(k, B_MONASTERY) && countB(k, B_CATHEDRAL) && !countB(k, B_MONASTERY) &&
        T.devotion >= 55 && W.ch.coffers[k] >= MONASTERY_GOLD + 50)
      want = B_MONASTERY;
    if (want == B_NONE) {
      // upgrade dwellings when rich
      for (int i = 0; i < MAX_BUILDINGS; i++) {
        Building& b = W.b[i];
        if (b.tribe != k || b.progress < 100 || b.ntype) continue;
        if (b.type == B_TENT && T.wood >= BI[B_HUT].wood + 10) { upgrade = i; want = B_HUT; break; }
        if (b.type == B_HUT && canBuild(k, B_HOUSE) && T.stone >= BI[B_HOUSE].stone + 10 && T.wood >= BI[B_HOUSE].wood + 10) {
          upgrade = i; want = B_HOUSE; break;
        }
      }
    }
  }
  if (want == B_NONE) return;
  const BInfo& bi = BI[want];
  if (T.wood < bi.wood || T.stone < bi.stone) return;  // wait for materials
  if (upgrade >= 0) {
    W.b[upgrade].ntype = want; W.b[upgrade].progress = 0;
    T.project = upgrade + 1;
  } else {
    int rmax = imax(4, reachOf(k) - 2) + (T.pop > 25 ? 2 : 0);
    int s = want == B_DOCK ? findDockSite(k, rmax + 4)
          : (want == B_MINE ? mineSite : (want == B_MONASTERY ? findBuildSite(k, 5, rmax + 4) : findBuildSite(k, 2, rmax)));
    if (s < 0) return;
    int b = placeBuilding(want, k, s % MAP_W, s / MAP_W, false);
    if (b < 0) return;
    T.project = b + 1;
  }
  T.wood -= bi.wood; T.stone -= bi.stone;
  T.gold = (uint16_t)imax(0, (int)T.gold - bGold(want));
  if (want == B_CATHEDRAL) {
    W.ch.coffers[k] -= CATHEDRAL_GOLD;
    chronicle(k, T.cx, T.cy, "%s begins a cathedral", T.name);
  }
  if (want == B_MONASTERY) {
    W.ch.coffers[k] -= MONASTERY_GOLD;
    chronicle(k, T.cx, T.cy, "%s begins a monastery", T.name);
  }
}

static void checkEra(int k) {
  Tribe& T = W.t[k];
  int houses = countB(k, B_HOUSE);
  int nt = __builtin_popcount(T.techs);
  bool up = false;
  switch (T.era) {
    case 0: up = T.pop >= 10 && T.knowledge >= 60; break;
    case 1: up = T.pop >= 18 && nt >= 3 && tribeHas(k, B_STORE) && tribeHas(k, B_WELL); break;
    case 2: up = T.pop >= 28 && nt >= 6 && tribeHas(k, B_MARKET) && (tribeHas(k, B_TEMPLE) || tribeHas(k, B_SCHOOL)) &&
                 houses >= 3; break;
    case 3: up = T.pop >= 42 && nt >= 10 && hasTech(T, TC_ENGINEERING) && tribeHas(k, B_TEMPLE) && houses >= 7; break;
    default: break;
  }
  if (!up) return;
  T.era++;
  celebrate(k, true);
  milestone(k, T.cx, T.cy, "%s has grown into a %s!", T.name, eraName(T.era));
  sfx(SFX_ERA);
  if (tileOnScreen(T.cx, T.cy)) fxTile(FX_SPARKLE, T.cx, T.cy);
}

static bool pNewSite(int x, int y, void* c) {
  if (terr(x, y) != T_GRASS || tileAt(x, y).bld || owner(x, y)) return false;
  for (int k = 0; k < MAX_TRIBES; k++) {
    if (!W.t[k].alive) continue;
    int minD = isTown(k) ? 12 : 6;
    if (cheb(x, y, W.t[k].cx, W.t[k].cy) < minD) return false;
  }
  int good = 0;
  for (int yy = y - 3; yy <= y + 3; yy++)
    for (int xx = x - 3; xx <= x + 3; xx++) {
      if (!inMap(xx, yy)) return false;
      uint8_t t = terr(xx, yy);
      if (t == T_GRASS || t == T_FOREST) good++;
      if (owner(xx, yy)) return false;
    }
  return good >= 30;
}

static int startExodus(int k, int count) {
  Tribe& T = W.t[k];
  int site = bfs(T.cx, T.cy, pNewSite, nullptr, MAP_N);
  if (site < 0) return -1;
  int n = foundTribe(site % MAP_W, site / MAP_W, k, 0, false);
  if (n < 0) return -1;
  Tribe& N = W.t[n];
  N.food = imin(T.food / 4, 30); T.food -= N.food;
  N.wood = imin(T.wood / 4, 10); T.wood -= N.wood;
  int moved = 0;
  for (int pass = 0; pass < 2; pass++)  // the restless (and the quarrelsome) leave first
  for (int i = 0; i < MAX_VILLAGERS && moved < count; i++) {
    Villager& v = W.v[(i * 7 + curDay()) % MAX_VILLAGERS];
    if (!v.alive || v.tribe != k || v.tribe == n || v.job == J_TRADER || unavailable(v) || v.ageDays < YEARS(15) || v.ageDays >= YEARS(45)) continue;
    bool eager = hasPers(v, PT_RESTLESS) || hasPers(v, PT_QUARREL) || hasPers(v, PT_PESSIMIST) || v.notoriety >= 2;
    if (pass == 0 && !eager) continue;
    if (pass == 1 && eager) continue;
    if (W.t[k].leader == (int)(&v - W.v) + 1) continue;  // the chief stays
    if (v.state == S_RAID_GO || v.state == S_RAID_BACK || v.state == S_MIGRATE) continue;
    releaseTarget(v);
    v.tribe = n; v.home = 0; v.carryAmt = 0; v.job = J_GATHER;
    v.flags &= ~VF_HIDDEN;
    if (goTo(v, N.cx, N.cy)) { v.state = S_MIGRATE; v.stuck = 0; }
    else { v.state = S_IDLE; }
    moved++;
  }
  if (!moved) { N.alive = 0; T.food += N.food; return -1; }
  chronicle(k, T.cx, T.cy, "%d outcasts leave %s", moved, T.name);
  T.exodusCd = 30;
  // outcasts led by known criminals take to the woods instead of founding a village
  int rough = 0;
  for (int i = 0; i < MAX_VILLAGERS; i++) rough += W.v[i].alive && W.v[i].tribe == n && W.v[i].notoriety >= 2;
  if (rough * 2 >= moved && rough >= 2 && chance(600)) turnOutlaw(n, true);
  return n;
}

static void tradeDecision(int k) {
  Tribe& T = W.t[k];
  if (T.tradeCd) { T.tradeCd--; return; }
  if (T.pop < 4 || !T.settled) return;
  // already a trader out?
  for (int i = 0; i < MAX_VILLAGERS; i++)
    if (W.v[i].alive && W.v[i].tribe == k && W.v[i].job == J_TRADER) return;
  int need = R_NONE, offer = R_NONE;
  bool cold = curSeason() == AUTUMN || curSeason() == WINTER;
  int total = 0;
  for (int g = 0; g < FG_COUNT; g++) total += T.eaten[g];
  auto lacking = [&](int g) { return total >= 20 && T.eaten[g] * 10 < total; };
  bool brewery = countB(k, B_BREWERY) > 0;
  if (T.food < T.pop * 3 && T.grain + T.veg < T.pop * 3) need = R_FOOD;
  else if (T.wood < 15 + (cold ? T.pop * 3 : 0)) need = R_WOOD;
  else if (T.era >= 1 && T.stone < 15) need = R_STONE;
  else if (cold && T.pelts < T.pop / 4) need = R_PELT;  // furs for the winter
  else if (T.variety <= 3 && lacking(FG_FRUIT)) need = R_FRUIT;  // a varied table
  else if (T.variety <= 3 && lacking(FG_VEG)) need = R_VEG;
  else if (T.variety <= 3 && lacking(FG_GRAIN)) need = R_GRAIN;
  else if (brewery && T.hops < 4) need = R_HOPS;
  else if (brewery && T.barley < 9) need = R_BARLEY;
  else if (countB(k, B_TAVERN) && T.ale + T.wine < T.pop / 8 + 2) need = R_ALE;
  else if (T.iron < ironWanted(T, k) / 2) need = R_IRON;  // no mine of our own: buy iron for tools and arms
  if (T.pelts > T.pop / 3 + 2) offer = R_PELT;
  else if (T.iron > ironWanted(T, k) + 12) offer = R_IRON;
  else if (T.wine > tradeReserve(T, k, R_WINE) + 4) offer = R_WINE;
  else if (T.ale > tradeReserve(T, k, R_ALE) + 8) offer = R_ALE;
  else if (T.fruit > tradeReserve(T, k, R_FRUIT) + 10) offer = R_FRUIT;
  else if (T.veg > tradeReserve(T, k, R_VEG) + 10) offer = R_VEG;
  else if (T.grain > tradeReserve(T, k, R_GRAIN) + 20) offer = R_GRAIN;
  else if (T.food > T.pop * 6 + 10) offer = R_FOOD;
  else if (T.wood > 40 + (cold ? T.pop * 6 : 0)) offer = R_WOOD;
  else if (T.stone > 35) offer = R_STONE;

  int bestP = -1, bestScore = -1000, bestWant = R_NONE;
  bool gift = false;
  for (int p = 0; p < MAX_TRIBES; p++) {
    if (p == k || !isTown(p) || !W.t[p].settled) continue;
    Tribe& P = W.t[p];
    int rel = W.rel[k][p];
    if (rel < -40) continue;
    // nobody wants to drive a wagon into a den of thieves without swords alongside (or at all, if it's bad enough)
    int swords = T.soldiers + jobCount(k, J_GUARD);
    if (P.infamy >= 70 && swords < 2) continue;
    if (P.infamy >= 85) continue;
    // nobody takes a wagonload of what their own stores are already overflowing with
    if (offer != R_NONE && *stockOf(P, offer) > tradeReserve(P, p, offer) * 3 + 20) continue;
    int dist = cheb(T.cx, T.cy, P.cx, P.cy);
    // markets, taverns, breweries and wineries draw traders
    int score = rel - dist / 2 + (tribeHas(p, B_MARKET) ? 10 : 0) + (tribeHas(p, B_TAVERN) ? 6 : 0) +
                (tribeHas(p, B_BREWERY) || tribeHas(p, B_WINERY) ? 3 : 0) + rndi(10) - P.infamy / 2;
    // what could P give?
    int pWant = R_NONE;
    auto spare = [&](uint8_t r) { return *stockOf(P, r) > tradeReserve(P, p, r) + 6; };
    if (need != R_NONE && spare(need)) pWant = need;
    else if (offer != R_NONE) {
      // friendly exchange of surpluses
      static const uint8_t swap[] = {R_WOOD, R_STONE, R_FOOD, R_FRUIT, R_VEG, R_GRAIN, R_ALE, R_WINE, R_IRON};
      for (uint8_t r : swap)
        if (r != offer && spare(r) && *stockOf(T, r) < tradeReserve(T, k, r) * 2) { pWant = r; break; }
    }
    if (pWant != R_NONE && (offer != R_NONE || need != R_NONE)) {
      if (score > bestScore) { bestScore = score; bestP = p; bestWant = pWant; gift = false; }
    }
    // generosity
    if (T.food > T.pop * 8 + 20 && P.food < P.pop * 2 && rel > -10 && score + 30 > bestScore) {
      bestScore = score + 30; bestP = p; bestWant = R_NONE; gift = true;
    }
  }
  if (bestP < 0) return;
  uint8_t give = gift ? R_FOOD : (offer != R_NONE ? offer : (T.food > T.pop * 3 ? R_FOOD : (T.wood > 15 ? R_WOOD : R_STONE)));
  int16_t* stock = stockOf(T, give);
  int amt = goodValue(give) >= 4 ? imin(3, *stock - tradeReserve(T, k, give))  // pelts and wine go by the few
                                 : imin(gift ? 15 : 8 + (tribeHas(k, B_MARKET) ? 4 : 0), *stock / 2);
  if (amt < (goodValue(give) >= 4 ? 1 : 3)) return;
  // choose a trader
  int best = -1, bt = -99;  // the tribe's most natural trader goes
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    Villager& v = W.v[i];
    if (!v.alive || v.tribe != k || v.job == J_CHILD || v.job == J_ELDER || v.job == J_BUILDER || (v.flags & VF_SICK)) continue;
    if (v.job >= J_DOCTOR || v.job == J_NONE || unavailable(v)) continue;
    int t = talent(v, J_TRADER) * 4 + (v.job == J_GATHER || v.job == J_HUNTER ? 1 : 0);
    if (t > bt) { bt = t; best = i; }
  }
  if (best < 0) return;
  Villager& v = W.v[best];
  releaseTarget(v);
  v.aux = bestP; v.aux2 = v.job; v.job = J_TRADER;
  v.task = gift ? R_NONE : bestWant;
  v.carry = give; v.carryAmt = amt; *stock -= amt;
  v.flags &= ~VF_HIDDEN;
  if (v.state == S_SLEEP) { v.state = S_IDLE; }
  if (goTo(v, W.t[bestP].cx, W.t[bestP].cy)) { v.state = S_TRADE_GO; v.stuck = 0; }
  else { *stock += amt; v.carryAmt = 0; v.job = v.aux2; v.state = S_IDLE; return; }
  T.tradeCd = (tribeHas(k, B_MARKET) ? 1 : 2) - (T.trait == TR_TRADER ? 1 : 0);
  // with outlaws about, a loaded wagon rides with a guard or two
  // (routinely after recent bandit trouble, sometimes otherwise; always into an infamous town)
  bool bandits = W.t[bestP].infamy >= 40;
  for (int b = 0; b < MAX_TRIBES; b++)
    if (isBand(b) && (T.banditHits < 48 || chance(300))) bandits = true;
  if (bandits && (amt >= 8 || give == R_PELT || W.t[bestP].infamy >= 40) && T.soldiers + jobCount(k, J_GUARD) >= 2) {
    int want = T.banditHits < 30 || W.t[bestP].infamy >= 60 ? 2 : 1;
    for (int i = 0; i < MAX_VILLAGERS && want > 0; i++) {
      Villager& e = W.v[i];
      if (!e.alive || e.tribe != k || (e.job != J_SOLDIER && e.job != J_GUARD) || unavailable(e) || (e.flags & VF_SICK)) continue;
      releaseTarget(e);
      if (e.carryAmt) { deposit(T, e.carry, e.carryAmt); e.carryAmt = 0; }
      e.aux2 = e.job; e.aux = best; e.state = S_ESCORT; e.stuck = 0; e.task = 0; e.flags &= ~VF_HIDDEN;
      goTo(e, v.x, v.y);
      want--;
    }
  }
}

// a tribe that is dying out (too few people, or no one of one sex) may steal a child from a neighbour
static bool needsPeople(int k) {
  const Tribe& T = W.t[k];
  if (!T.settled) return false;
  int fem = 0, mal = 0;
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    const Villager& v = W.v[i];
    if (!v.alive || v.tribe != k || v.ageDays > YEARS(40)) continue;
    if (v.flags & VF_FEMALE) fem++; else mal++;
  }
  return T.pop <= 6 || fem == 0 || mal == 0;
}

// would tribe p take in the last of tribe k? (friends, kindly chiefs, or their own lord)
static bool friendlyHost(int k, int p) {
  const Tribe& P = W.t[p];
  if (p == k || !isTown(p) || !P.settled || P.pop < 6) return false;
  int r = W.rel[k][p];
  return r >= 25 || W.t[k].liege == p + 1 || (r >= 0 && (P.trait == TR_HEALER || P.trait == TR_PIOUS || sameRealm(k, p)));
}
static int findHost(int k) {
  int best = -1, bs = -1000;
  for (int p = 0; p < MAX_TRIBES; p++)
    if (friendlyHost(k, p)) {
      int s = W.rel[k][p] + (W.t[k].liege == p + 1 ? 50 : 0) - cheb(W.t[k].cx, W.t[k].cy, W.t[p].cx, W.t[p].cy);
      if (s > bs) { bs = s; best = p; }
    }
  return best;
}

static void raidDecision(int k) {
  Tribe& T = W.t[k];
  if (T.raidCd) { T.raidCd--; return; }
  bool hot = T.trait == TR_HOTHEAD;
  bool hungry = T.food < T.pop && T.adults >= 4;
  // a dying tribe only steals children if it has the strength and no friend to turn to
  bool desperate = needsPeople(k) && T.adults >= 3 && findHost(k) < 0;
  // a strong tribe with soldiers presses claims on weaker neighbours, or settles old feuds
  int soldiers = jobCount(k, J_SOLDIER) + (W.hunted ? jobCount(k, J_GUARD) / 2 : 0) +  // the city watch joins a bounty hunt
                 (s_order[k] == DE_STORM ? jobCount(k, J_MONK) : 0);                     // and the Storm Guard ride out
  bool warlike = soldiers >= 2 && T.food >= T.pop * 2 && !T.liege;
  int target = -1, mode = 0;  // 0 plunder, 1 a child, 2 conquest, 3 burning out a bandit camp
  // bandits have been preying on us (or hold one of ours): send the soldiers to burn out their camp
  // ...and a ruler with a taste for glory goes after the most infamous gang on the island
  bool glory = false;
  if (soldiers >= 2) {
    const Villager* L = ruler(k);
    bool hero = hot || (L && (hasPers(*L, PT_BRAVE) || hasPers(*L, PT_QUARREL) || hasPers(*L, PT_RECKLESS)));
    int near = -1, bd = 50, famous = -1, fi = 29;
    for (int b = 0; b < MAX_TRIBES; b++) {
      if (!isBand(b)) continue;
      int d = cheb(T.cx, T.cy, W.t[b].cx, W.t[b].cy);
      if (d < bd) { bd = d; near = b; }
      if (hero && W.t[b].infamy > fi && d < 70) { fi = W.t[b].infamy; famous = b; }
    }
    if (W.hunted && isBand(W.hunted - 1) && chance(400)) { target = W.hunted - 1; mode = 3; glory = true; }  // the bounty hunt
    else if (T.banditHits < 16 && near >= 0 && chance(hot ? 500 : 300)) { target = near; mode = 3; }
    else if (famous >= 0 && soldiers * 3 >= W.t[famous].pop && chance(60 + fi * 3)) { target = famous; mode = 3; glory = true; }
  }
  if (W.hunted && mode != 3) return;  // a truce between towns while the island hunts the gang
  if (target < 0 && !hungry && !desperate && !warlike) return;
  for (int p = 0; p < MAX_TRIBES && mode != 3; p++) {
    const Tribe& P = W.t[p];
    if (p == k || !isTown(p) || !P.settled || sameRealm(k, p)) continue;  // no raiding within a realm
    if (W.truce[p] && !desperate) continue;                                 // nor a town under a truce
    int r = W.rel[k][p];
    if (W.ch.holyWar[k] == p + 1 && warlike && !hungry && !desperate) {  // a holy war: conquer them, or harry them
      target = p; mode = canTakeVassal(k, p, true) ? 2 : 0;
      break;
    }
    if (hungry && r <= (hot ? -30 : -50) && P.food > 20) { target = p; mode = 0; }
    else if (desperate && r <= 15 && P.pop >= 8) { target = p; mode = 1; }  // any tribe that isn't a close friend
    else if (warlike && !hungry && !desperate) {
      if (canTakeVassal(k, p, true) && r <= (hot ? 25 : 0)) { target = p; mode = 2; }
      else if (r <= -60 && mode != 2) { target = p; mode = 0; }
    }
  }
  if (target < 0) return;
  bool holy = mode != 3 && W.ch.holyWar[k] == target + 1;
  int p = mode == 3 ? 1000 : (mode == 1 ? 90 : (mode == 2 ? (hot ? 70 : 30) : (hungry ? (hot ? 500 : 300) : 40)));
  if (holy) p = 150;
  if (mode != 3 && W.t[target].liege && W.t[target].liege != k + 1) p /= 2;  // they have a lord to call on
  if (!chance(p)) return;
  int sent = 0, maxSent = mode == 1 ? 2 : (mode >= 2 ? imin(soldiers, 5) : 3 + (soldiers ? 1 : 0));
  for (int pass = 0; pass < 3; pass++)  // soldiers march first, then the brave and the quarrelsome volunteer
  for (int i = 0; i < MAX_VILLAGERS && sent < maxSent; i++) {
    Villager& v = W.v[i];
    if (!v.alive || v.tribe != k || v.job == J_CHILD || v.job == J_ELDER || v.job == J_TRADER || v.job == J_NONE ||
        (v.flags & VF_SICK))
      continue;
    if (unavailable(v) || v.ageDays < ADULT_DAYS) continue;
    bool sold = v.job == J_SOLDIER || (mode == 3 && W.hunted && v.job == J_GUARD && (i & 1)) ||  // half the watch rides out
                (warriorMonk(v) && (mode == 3 || W.ch.holyWar[k] == target + 1));             // the Storm Guard: outlaws, holy war
    bool eager = hasPers(v, PT_BRAVE) || hasPers(v, PT_QUARREL) || hasPers(v, PT_RECKLESS) || hasPers(v, PT_SOCIOPATH);
    bool refuses = hasPers(v, PT_PRINCIPLED) || hasPers(v, PT_EMPATHIC) || hasPers(v, PT_NURTURING);
    if (pass == 0 && !sold) continue;
    if (pass > 0 && (sold || mode >= 2)) continue;  // a conquest (or a camp) is soldiers' work
    if (refuses && !eager && !desperate && !sold) continue;  // won't raid their neighbours (unless the tribe is dying)
    if (pass == 1 && !eager) continue;
    if (pass == 2 && (eager || (hasPers(v, PT_CALCULATED) && !desperate))) continue;
    releaseTarget(v);
    v.aux = target; v.aux2 = v.job; v.carryAmt = 0;
    v.task = mode;  // 1: they've come for a child, 2: to make them bend the knee
    v.flags &= ~VF_HIDDEN;
    if (v.state == S_SLEEP) v.state = S_IDLE;
    if (goTo(v, W.t[target].cx, W.t[target].cy)) { v.state = S_RAID_GO; v.stuck = 0; sent++; }
  }
  if (!sent) return;
  T.raidCd = mode == 3 ? 4 : (mode == 2 ? 6 : 8);
  W.t[target].threat = 0;
  if (mode == 3) {
    chronicle(k, W.t[target].cx, W.t[target].cy, glory ? "%s hunts the feared %s" : "%s hunts the %s", T.name, W.t[target].name);
    return;
  }
  relAdd(k, target, mode == 2 ? -12 : -20);
  if (holy) chronicle(k, W.t[target].cx, W.t[target].cy, "Holy warriors of %s march on %s", T.name, W.t[target].name);
  else if (mode == 2) chronicle(k, W.t[target].cx, W.t[target].cy, "%s's soldiers march on %s", T.name, W.t[target].name);
  else chronicle(k, W.t[target].cx, W.t[target].cy, "Raiders of %s march on %s!", T.name, W.t[target].name);
}

// the last of a dying tribe go to live with friends
static void joinTribe(int k, int p) {
  Tribe& T = W.t[k];
  Tribe& P = W.t[p];
  int moved = 0;
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    Villager& v = W.v[i];
    if (!v.alive || v.tribe != k) continue;
    releaseTarget(v);
    if (v.state == S_TRADE_GO || v.state == S_TRADE_BACK || v.state == S_RAID_GO || v.state == S_RAID_BACK) {
      v.job = v.aux2 ? v.aux2 : J_GATHER;
    }
    v.tribe = p; v.home = 0;
    if (v.job != J_CHILD && v.job != J_ELDER) v.job = J_GATHER;
    v.flags &= ~VF_HIDDEN;
    if (goTo(v, P.cx, P.cy)) { v.state = S_MIGRATE; v.stuck = 0; } else v.state = S_IDLE;
    moved++;
  }
  P.food = imin(30000, P.food + imax(0, (int)T.food)); P.wood = imin(30000, P.wood + imax(0, (int)T.wood));
  P.stone = imin(30000, P.stone + imax(0, (int)T.stone)); P.pelts = imin(30000, P.pelts + imax(0, (int)T.pelts));
  chronicle(p, T.cx, T.cy, "The last %d of %s join %s", moved, T.name, P.name);
  tribeDies(k, true);
}

// castaways wash up on a beach and trek inland to a tribe with room (struggling tribes first)
static void castawayDaily() {
  int alive = countAlive();
  if (alive >= MAX_VILLAGERS - 3) return;
  bool roomy = alive < MAX_VILLAGERS - 25;  // when the island is crowded, only struggling tribes get castaways
  int weights[MAX_TRIBES] = {0}, sum = 0;
  bool urgent = false;
  for (int k = 0; k < MAX_TRIBES; k++) {
    const Tribe& T = W.t[k];
    if (!isTown(k) || !T.settled || T.pop >= T.housing || T.infamy >= 50) continue;  // newcomers shun a den of thieves
    bool needy = T.pop < 10 || needsPeople(k);
    if (!needy && !roomy) continue;
    weights[k] = needy ? 8 : 1;
    sum += weights[k];
    urgent |= needy;
  }
  if (!sum || !chance(urgent ? 45 : 8)) return;
  int r = rndi(sum), k = 0;
  for (; k < MAX_TRIBES; k++) { if (r < weights[k]) break; r -= weights[k]; }
  if (k >= MAX_TRIBES) return;
  // a lonely beach, away from the villages
  for (int tries = 0; tries < 400; tries++) {
    int x = 2 + rndi(MAP_W - 4), y = 2 + rndi(MAP_H - 4);
    if (terr(x, y) != T_SAND || tileAt(x, y).bld) continue;
    bool shore = false, far = true;
    for (int d = 0; d < 4; d++) if (isWater(terr(x + DX[d], y + DY[d]))) shore = true;
    for (int q = 0; q < MAX_TRIBES; q++)
      if (W.t[q].alive && cheb(x, y, W.t[q].cx, W.t[q].cy) < 12) far = false;
    if (!shore || !far) continue;
    int vi = spawnVillager(k, x, y, YEARS(16) + rndi(YEARS(18)));
    if (vi < 0) return;
    Villager& v = W.v[vi];
    // a dying tribe that lacks a sex is sent the one it needs
    int fem = 0, mal = 0;
    for (int i = 0; i < MAX_VILLAGERS; i++)
      if (i != vi && W.v[i].alive && W.v[i].tribe == k && W.v[i].ageDays >= YEARS(14)) { if (W.v[i].flags & VF_FEMALE) fem++; else mal++; }
    if (fem == 0) v.flags |= VF_FEMALE;
    else if (mal == 0) v.flags &= ~VF_FEMALE;
    v.flags |= VF_STRANGER;
    v.health = 70; v.hunger = 40;
    if (!goTo(v, W.t[k].cx, W.t[k].cy)) { v.alive = 0; continue; }
    v.state = S_MIGRATE; v.stuck = 0;
    char nm[12]; villagerName(v, nm);
    chronicle(-1, x, y, "A castaway, %s, washes ashore", nm);
    // a rough sort may fall in with the outlaws instead
    if ((hasPers(v, PT_SOCIOPATH) || hasPers(v, PT_DEVIOUS) || hasPers(v, PT_QUARREL) || hasPers(v, PT_GREEDY)) && chance(500)) {
      int b = chooseBand(v, false);
      if (b >= 0) {
        joinBand(vi, b);
        chronicle(b, x, y, "%s fell in with the %s", nm, W.t[b].name);
      }
    }
    return;
  }
}

static void infect(Villager& v) {
  if (!v.alive || (v.flags & (VF_SICK | VF_IMMUNE))) return;
  v.flags |= VF_SICK; v.sickDays = 0;
}

// =====================================================================================  families & dynasties
// Parents are slot references: a parent is checked to still be the same person (older than the child by a
// generation, and the right sex) since a dead villager's slot is eventually reused.
const Villager* parentOf(const Villager& c, bool mother) {
  uint16_t p = mother ? c.mother : c.father;
  if (!p || p > MAX_VILLAGERS) return nullptr;
  const Villager& v = W.v[p - 1];
  if (v.ageDays < c.ageDays + YEARS(14) || ((v.flags & VF_FEMALE) != 0) != mother) return nullptr;
  return &v;
}
bool siblings(const Villager& a, const Villager& b) {
  if (&a == &b) return false;
  const Villager* am = parentOf(a, true);
  const Villager* af = parentOf(a, false);
  return (am && am == parentOf(b, true)) || (af && af == parentOf(b, false));
}
static bool parentChild(const Villager& a, const Villager& b) {
  return parentOf(a, true) == &b || parentOf(a, false) == &b || parentOf(b, true) == &a || parentOf(b, false) == &a;
}
// a house's standing: its deeds and reigns, how many of its blood are living, and their wealth
static int housePrestige(int h) {
  if (!houseAlive(h)) return 0;
  int members = 0, wealth = 0;
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    const Villager& v = W.v[i];
    if (v.alive && v.house == h + 1) { members++; wealth += v.purse; }
  }
  return W.houses[h].honor + W.houses[h].rulers * 5 + members * 3 + wealth / 40;
}
static int foundHouse(const Villager& v, int k) {
  int h = -1;
  for (int i = 0; i < MAX_HOUSES; i++) if (!W.houses[i].name[0]) { h = i; break; }
  if (h < 0) return -1;
  House& H = W.houses[h];
  for (int tries = 0; tries < 8; tries++) {  // a name nobody else bears
    makeHouseName(v.seed * 131u + W.tick + tries * 977u, H.name);
    bool dup = false;
    for (int j = 0; j < MAX_HOUSES; j++) if (j != h && W.houses[j].name[0] && !strcmp(W.houses[j].name, H.name)) dup = true;
    if (!dup) break;
  }
  H.tribe = (uint8_t)k; H.honor = 10; H.rulers = 0; H.founded = (uint16_t)curDay();
  return h;
}
// the founder's household (spouse and children without a house of their own) takes the name too
static void bringInFamily(int vi, int h) {
  Villager& f = W.v[vi];
  f.house = h + 1;
  if (f.partner) { Villager& p = W.v[f.partner - 1]; if (p.alive && !p.house) p.house = h + 1; }
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    Villager& c = W.v[i];
    if (c.alive && !c.house && (parentOf(c, true) == &f || parentOf(c, false) == &f)) c.house = h + 1;
  }
}
// old saves: each sitting ruler founds a house; their spouse and the children under their roof join it
void foundRulingHouses() {
  for (int k = 0; k < MAX_TRIBES; k++) {
    Tribe& T = W.t[k];
    if (!T.alive || T.outlaw || !T.leader) continue;
    Villager& L = W.v[T.leader - 1];
    if (!L.alive || L.house) continue;
    int h = foundHouse(L, k);
    if (h < 0) continue;
    L.house = h + 1;
    if (L.partner && W.v[L.partner - 1].alive) W.v[L.partner - 1].house = h + 1;
    for (int i = 0; i < MAX_VILLAGERS; i++) {
      Villager& c = W.v[i];
      if (c.alive && c.tribe == k && L.home && c.home == L.home && c.ageDays + YEARS(16) <= L.ageDays) c.house = h + 1;
    }
    W.houses[h].rulers = 1;
    W.dynasty[k] = h + 1;
    char nm[12]; villagerName(L, nm);
    chronicle(k, T.cx, T.cy, "%s's line becomes House %s", nm, W.houses[h].name);
  }
}
// a death: the purse passes to the spouse and children, or to the town if there's no one
static void bequeath(int vi) {
  Villager& v = W.v[vi];
  int purse = v.purse;
  v.purse = 0;
  if (!purse) return;
  Villager* sp = v.partner && W.v[v.partner - 1].alive ? &W.v[v.partner - 1] : nullptr;
  int kids[8], n = 0;
  for (int i = 0; i < MAX_VILLAGERS && n < 8; i++) {
    const Villager& c = W.v[i];
    if (c.alive && i != vi && (parentOf(c, true) == &v || parentOf(c, false) == &v)) kids[n++] = i;
  }
  if (sp) { int half = n ? purse / 2 : purse; sp->purse = (uint8_t)imin(255, sp->purse + half); purse -= half; }
  for (int j = 0; j < n && purse > 0; j++) {
    int share = purse / (n - j);
    W.v[kids[j]].purse = (uint8_t)imin(255, W.v[kids[j]].purse + share);
    purse -= share;
  }
  if (purse > 0 && v.tribe < MAX_TRIBES) W.t[v.tribe].gold = imin(60000, W.t[v.tribe].gold + purse);
}
// a newborn: lineage from both parents, the house of whichever parent's house stands higher
static void newbornLineage(Villager& c, int mi, int di) {
  c.mother = mi + 1; c.father = di + 1;
  int mh = W.v[mi].house - 1, dh = W.v[di].house - 1;
  if (houseAlive(mh) && houseAlive(dh)) c.house = (housePrestige(mh) > housePrestige(dh) ? mh : dh) + 1;
  else if (houseAlive(dh)) c.house = dh + 1;
  else if (houseAlive(mh)) c.house = mh + 1;
  int h = c.house - 1;
  if (houseAlive(h) && W.houses[h].honor < 250 && rndi(3) == 0) W.houses[h].honor++;  // a growing line
}
// houses die out; the newly rich found merchant houses
static void housesDaily() {
  uint8_t members[MAX_HOUSES] = {0};
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    const Villager& v = W.v[i];
    if (v.alive && v.house && v.house <= MAX_HOUSES && members[v.house - 1] < 255) members[v.house - 1]++;
  }
  for (int h = 0; h < MAX_HOUSES; h++) {
    if (!W.houses[h].name[0] || members[h]) continue;
    int k = W.houses[h].tribe < MAX_TRIBES ? W.houses[h].tribe : -1;
    (W.houses[h].rulers ? milestone : chronicle)(k, k >= 0 ? W.t[k].cx : MAP_W / 2, k >= 0 ? W.t[k].cy : MAP_H / 2, "House %s is no more", W.houses[h].name);
    memset(&W.houses[h], 0, sizeof(House));
    for (int t = 0; t < MAX_TRIBES; t++) if (W.dynasty[t] == h + 1) W.dynasty[t] = 0;
  }
  // a great fortune (trade, gold, office) founds a merchant house: a few per town, and room is kept for royal lines
  int freeSlots = 0, perTown[MAX_TRIBES] = {0};
  for (int h = 0; h < MAX_HOUSES; h++) {
    if (!W.houses[h].name[0]) { freeSlots++; continue; }
    bool royal = W.houses[h].rulers > 0;
    if (!royal && W.houses[h].tribe < MAX_TRIBES) perTown[W.houses[h].tribe]++;
  }
  if (freeSlots <= 8) return;
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    Villager& v = W.v[i];
    if (!v.alive || v.house || v.purse < 220 || v.ageDays < ADULT_DAYS || !isTown(v.tribe) || W.t[v.tribe].era < 2 ||
        perTown[v.tribe] >= 3 || !chance(15))
      continue;
    int h = foundHouse(v, v.tribe);
    if (h < 0) return;
    bringInFamily(i, h);
    char nm[12]; villagerName(v, nm);
    chronicle(v.tribe, v.x, v.y, "The merchant House %s rises", W.houses[h].name);
    perTown[v.tribe]++;
    if (--freeSlots <= 8) return;
  }
}

// ---- leaders
static void enthrone(int k, int best, bool succession);
static void updateLeader(int k) {
  Tribe& T = W.t[k];
  if (T.leader) {
    const Villager& L = W.v[T.leader - 1];
    if (!L.alive || L.tribe != k) T.leader = 0;
  }
  int dyn = W.dynasty[k] ? W.dynasty[k] - 1 : -1;
  if (!houseAlive(dyn)) dyn = -1;
  if (T.leader) {
    // a hated ruler may be overthrown by the strongest rival house
    Villager& L = W.v[T.leader - 1];
    if (T.era < 2 || T.happiness >= 30 || !chance(40)) return;
    int ruling = L.house ? housePrestige(L.house - 1) : 0, rival = -1, rs = ruling + 10;
    for (int i = 0; i < MAX_VILLAGERS; i++) {
      const Villager& v = W.v[i];
      if (!v.alive || v.tribe != k || !v.house || v.house == L.house || v.ageDays < YEARS(18) || unavailable(v)) continue;
      if (!(hasPers(v, PT_CHARMING) || hasPers(v, PT_SOCIOPATH) || hasPers(v, PT_RESTLESS) || hasPers(v, PT_BRAVE))) continue;
      int s = housePrestige(v.house - 1) + rndi(10);
      if (s > rs) { rs = s; rival = i; }
    }
    if (rival < 0) return;
    milestone(k, T.cx, T.cy, "House %s seizes %s", W.houses[W.v[rival].house - 1].name, T.name);
    if (L.house) W.houses[L.house - 1].honor = (uint8_t)imax(0, W.houses[L.house - 1].honor - 10);
    T.happiness = (uint8_t)imin(100, T.happiness + 10);  // a fresh start
    T.leader = 0;
    enthrone(k, rival, false);
    return;
  }
  // succession: from a Village on, the throne passes down the ruling house (the eldest of its blood)
  int best = -1, bs = -1;
  bool heir = false;
  if (dyn >= 0 && T.era >= 2) {
    for (int i = 0; i < MAX_VILLAGERS; i++) {
      const Villager& v = W.v[i];
      if (!v.alive || v.tribe != k || v.house != dyn + 1 || v.ageDays < YEARS(16) || unavailable(v)) continue;
      int s = imin(ageYears(v), 60) * 2 + (v.mother || v.father ? 20 : 0) + rndi(6);  // born to the house, not married in
      if (s > bs) { bs = s; best = i; }
    }
    heir = best >= 0;
  }
  if (!heir) {  // the people choose; a great house's name counts for something
    for (int i = 0; i < MAX_VILLAGERS; i++) {
      const Villager& v = W.v[i];
      if (!v.alive || v.tribe != k || v.ageDays < YEARS(18) || unavailable(v)) continue;
      int s = imin(ageYears(v), 55) + v.edu / 3 + rndi(15) + (hasPers(v, PT_CHARMING) ? 15 : 0) +
              (hasPers(v, PT_BRAVE) || hasPers(v, PT_CLEVER) ? 6 : 0) - (hasPers(v, PT_LAZY) ? 10 : 0) +
              (v.house ? imin(20, housePrestige(v.house - 1) / 5) : 0);
      if (s > bs) { bs = s; best = i; }
    }
  }
  if (best < 0) return;
  if (!heir && dyn >= 0 && W.v[best].house != dyn + 1)
    milestone(k, T.cx, T.cy, "House %s falls in %s", W.houses[dyn].name, T.name);
  enthrone(k, best, heir);
}
static void enthrone(int k, int best, bool succession) {
  Tribe& T = W.t[k];
  Villager& L = W.v[best];
  T.leader = best + 1;
  // a new ruler without a name founds a house (from a Hamlet on)
  if (!L.house && T.era >= 1) {
    int h = foundHouse(L, k);
    if (h >= 0) {
      bringInFamily(best, h);
      milestone(k, T.cx, T.cy, "House %s rises in %s", W.houses[h].name, T.name);
    }
  }
  if (L.house) {
    House& H = W.houses[L.house - 1];
    if (H.rulers < 255) H.rulers++;
    H.honor = (uint8_t)imin(250, H.honor + 5);
    W.dynasty[k] = L.house;
    if (succession) {
      char nm[12]; villagerName(L, nm);
      milestone(k, T.cx, T.cy, "%s %s %s succeeds", rulerTitle(k), nm, H.name);
    }
  }
  // the chief's style follows from their personality
  static const int8_t styleOf[PT_COUNT] = {TR_HEALER, TR_TRADER, TR_BUILDER, TR_SCHOLAR, TR_PIOUS, TR_HOTHEAD, -1, TR_BUILDER,
                                           TR_TRADER, TR_HOTHEAD, TR_TRADER, TR_SCHOLAR, -1, -1, TR_HOTHEAD, -1,
                                           TR_HOTHEAD, TR_SCHOLAR, TR_HEALER, TR_HOTHEAD, TR_BUILDER, -1, TR_SCHOLAR,
                                           TR_BUILDER, TR_PIOUS, TR_TRADER};
  int s1 = styleOf[L.pers[0] % PT_COUNT], s2 = styleOf[L.pers[1] % PT_COUNT];
  T.trait = s1 >= 0 && (s2 < 0 || rndi(2)) ? s1 : (s2 >= 0 ? s2 : (int)(hash32(L.seed * 7u + 11u) % TR_COUNT));
  char nm[12]; villagerName(L, nm);
  if (W.crown == k + 1) milestone(k, L.x, L.y, "Long live %s %s of the island!", rulerTitle(k), nm);
  else if (!succession) (T.era >= 2 ? milestone : chronicle)(k, L.x, L.y, "%s (%s) is %s of %s", nm, traitName(T.trait), rulerTitle(k), T.name);
}

// ---- research
static int pickResearch(int k) {
  Tribe& T = W.t[k];
  int w[TC_COUNT], sum = 0;
  bool coast = false;
  g_predTribe = k;
  coast = bfs(T.cx, T.cy, pShore, nullptr, 900) >= 0;
  // what do our scholars want to study?
  int keen[FL_COUNT] = {0};
  for (int i = 0; i < MAX_VILLAGERS; i++)
    if (W.v[i].alive && W.v[i].tribe == k && W.v[i].job == J_SCHOLAR) keen[interestOf(W.v[i])]++;
  for (int t = 0; t < TC_COUNT; t++) {
    w[t] = 0;
    if (hasTech(T, t) || (T.techs & techInfo[t].prereq) != techInfo[t].prereq) continue;
    int s = 10 + keen[techInfo[t].field] * 20;
    switch (t) {
      case TC_PRESERVATION: s += T.food > T.pop * 15 ? 20 : 0; break;
      case TC_TANNING: s += T.cold ? 30 : 0; break;
      case TC_ROTATION: s += T.farms >= 20 ? 15 : 0; break;
      case TC_MYSTICISM: case TC_OCCULT: if (T.trait == TR_PIOUS) s += 25; if (stormYear()) s += 15; break;
      case TC_ALCHEMY: if (T.trait == TR_HEALER) s += 20; break;
      case TC_WEAPONRY: case TC_TACTICS: case TC_FORTIFY:
        if (T.trait == TR_HOTHEAD) s += 30;
        if (T.threat < 8) s += 20;
        break;
      case TC_SANITATION: s += T.filth / 2; break;
      case TC_LAW: s += T.crime / 2 + (T.era >= 3 ? 20 : 0); break;
      case TC_AQUEDUCTS: s += T.era >= 4 ? 30 + (100 - waterOf(k)) / 2 : 0; break;
      case TC_PLUMBING: s += T.era >= 4 ? 20 + T.filth / 2 + (T.outbreak ? 20 : 0) : 0; break;
      case TC_DRAMA: s += T.happiness < 75 ? 25 : 5; break;
      default: break;
    }
    switch (t) {
      case TC_HERBALISM: s += T.outbreak ? 30 : 0; if (T.trait == TR_HEALER) s += 30; break;
      case TC_MEDICINE: if (T.trait == TR_HEALER) s += 30; s += T.outbreak ? 15 : 0; break;
      case TC_HUSBANDRY: case TC_IRRIGATION: s += T.food < T.pop * 3 ? 25 : 0; break;
      case TC_BOATS: s = coast ? s + 5 : 2; break;
      case TC_WRITING: case TC_ASTRONOMY: if (T.trait == TR_SCHOLAR) s += 30; break;
      case TC_THEOLOGY: if (T.trait == TR_PIOUS) s += 40; s += T.devotion / 5; break;
      case TC_CURRENCY: if (T.trait == TR_TRADER) s += 35; break;
      case TC_MASONRY: case TC_ROADS: case TC_ENGINEERING: if (T.trait == TR_BUILDER) s += 30; break;
      case TC_SMITHING: if (T.trait == TR_HOTHEAD) s += 25; break;
      default: break;
    }
    w[t] = s; sum += s;
  }
  if (!sum) return 255;
  int r = rndi(sum);
  for (int t = 0; t < TC_COUNT; t++) { if (r < w[t]) return t; r -= w[t]; }
  return 255;
}

static void researchStep(int k, int gain) {
  Tribe& T = W.t[k];
  if (T.researching >= TC_COUNT || hasTech(T, T.researching)) { T.researching = pickResearch(k); T.research = 0; }
  if (T.researching >= TC_COUNT) return;
  T.research += gain;
  const TechInfo& ti = techInfo[T.researching];
  if (T.research < ti.cost) return;
  T.techs |= 1u << T.researching;
  chronicle(k, T.cx, T.cy, "%s discovers %s", T.name, ti.name);
  if (tileOnScreen(T.cx, T.cy)) fxTile(FX_SPARKLE, T.cx, T.cy);
  T.researching = 255; T.research = 0;
}

// ---- religion
static int holySeason(uint8_t deity) {
  static const uint8_t s[DE_COUNT] = {SUMMER, AUTUMN, SPRING, AUTUMN, WINTER, SPRING};
  return s[deity % DE_COUNT];
}
static const Villager* ruler(int k);

// ---- holy sites: one per spirit, somewhere fitting (a hilltop, the shore, deep woods, a peak, a lake, a cave)
static const char* const SITE_NAMES[DE_COUNT] = {"Sun Stone", "Sea Shrine", "Elder Tree", "Storm Peak", "Moon Pool", "Deep Cave"};
const char* siteName(int d) { return d >= 0 && d < DE_COUNT ? SITE_NAMES[d] : "?"; }
int holySiteAt(int x, int y) {
  for (int d = 0; d < DE_COUNT; d++)
    if (W.ch.siteX[d] == x && W.ch.siteY[d] == y) return d;
  return -1;
}
static bool nearHolySite(int x, int y, int r) {
  for (int d = 0; d < DE_COUNT; d++)
    if (W.ch.siteX[d] != 255 && cheb(x, y, W.ch.siteX[d], W.ch.siteY[d]) <= r) return true;
  return false;
}

static int siteScore(int d, int x, int y) {
  uint8_t t = terr(x, y);
  if (tileAt(x, y).bld || t == T_FARM || t == T_FIRE || t == T_ASH || isWater(t)) return -1;
  if (x < 2 || y < 2 || x >= MAP_W - 2 || y >= MAP_H - 2) return -1;
  for (int k = 0; k < MAX_TRIBES; k++)
    if (W.t[k].alive && cheb(x, y, W.t[k].cx, W.t[k].cy) < 9) return -1;  // out in the wilds, not in a town
  for (int e = 0; e < DE_COUNT; e++)
    if (e != d && W.ch.siteX[e] != 255 && cheb(x, y, W.ch.siteX[e], W.ch.siteY[e]) < 12) return -1;
  bool open = false;  // somewhere to stand
  for (int dy = -1; dy <= 1; dy++)
    for (int dx = -1; dx <= 1; dx++) {
      uint8_t n = terr(x + dx, y + dy);
      if ((dx || dy) && !isWater(n) && n != T_MOUNTAIN) open = true;
    }
  if (!open) return -1;
  int cnt[T_COUNT] = {0};
  for (int yy = y - 3; yy <= y + 3; yy++)
    for (int xx = x - 3; xx <= x + 3; xx++)
      if (inMap(xx, yy)) cnt[terr(xx, yy)]++;
  switch (d) {
    case DE_SUN: return (t == T_HILL || t == T_GRASS) ? 10 + cnt[T_HILL] * 2 + cnt[T_GRASS] - cnt[T_FOREST] * 2 : -1;
    case DE_SEA: return (t == T_SAND || t == T_GRASS) && cnt[T_DEEP] ? 10 + cnt[T_DEEP] * 2 + cnt[T_SAND] : -1;
    case DE_FOREST: return t == T_FOREST ? 10 + cnt[T_FOREST] * 3 : -1;
    case DE_STORM: return (t == T_MOUNTAIN || t == T_HILL) ? 10 + cnt[T_MOUNTAIN] * 3 + (t == T_MOUNTAIN ? 20 : 0) : -1;
    case DE_MOON:  // a still lake far from the sea (or at least a quiet meadow)
      if (cnt[T_DEEP] || (t != T_GRASS && t != T_SAND && t != T_HILL)) return -1;
      return 10 + cnt[T_WATER] * 4 + cnt[T_GRASS] / 4;
    case DE_EARTH: return t == T_HILL && cnt[T_MOUNTAIN] ? 10 + cnt[T_MOUNTAIN] * 2 + cnt[T_HILL] : -1;
  }
  return -1;
}

void placeHolySites() {
  memset(W.ch.siteX, 255, sizeof(W.ch.siteX));
  memset(W.ch.siteY, 255, sizeof(W.ch.siteY));
  static const uint8_t order[DE_COUNT] = {DE_STORM, DE_EARTH, DE_SEA, DE_FOREST, DE_MOON, DE_SUN};  // the pickiest first
  for (int o = 0; o < DE_COUNT; o++) {
    int d = order[o], best = -1, bs = 0;
    for (int i = 0; i < MAP_N; i++) {
      int s = siteScore(d, i % MAP_W, i / MAP_W);
      if (s < 0) continue;
      s = s * 8 + (int)(hash32(W.seed * 31u + i * 7u + d) & 7);
      if (s > bs) { bs = s; best = i; }
    }
    if (best < 0) continue;
    W.ch.siteX[d] = best % MAP_W; W.ch.siteY[d] = best / MAP_W;
    Tile& q = tileAt(best % MAP_W, best / MAP_W);
    q.t &= ~(TF_BUSH | TF_RESERVED);
  }
}

// the town whose lands hold each site: the owner of the ground, else the nearest town within a day's walk
static int8_t s_holder[DE_COUNT] = {-1, -1, -1, -1, -1, -1};
static uint8_t s_devTarget[MAX_TRIBES];   // where each town's devotion is drifting (recomputed daily)
static uint8_t s_piousN[MAX_TRIBES];      // pious souls in the town (from yesterday's count)
static void refreshHolders() {
  for (int d = 0; d < DE_COUNT; d++) {
    s_holder[d] = -1;
    if (W.ch.siteX[d] == 255) continue;
    int x = W.ch.siteX[d], y = W.ch.siteY[d];
    int o = owner(x, y) - 1;
    if (o >= 0 && isTown(o)) { s_holder[d] = o; continue; }
    int bd = 23;  // within a day or so's walk of the town
    for (int k = 0; k < MAX_TRIBES; k++) {
      if (!isTown(k) || !W.t[k].settled) continue;
      int dd = cheb(x, y, W.t[k].cx, W.t[k].cy);
      if (dd < bd) { bd = dd; s_holder[d] = k; }
    }
  }
}
int siteHolder(int d) { return d >= 0 && d < DE_COUNT ? s_holder[d] : -1; }

bool zealous(int k) { return isTown(k) && W.ch.zeal[k]; }

int faithMax() {
  int n = 0;
  for (int i = 0; i < MAX_BUILDINGS; i++) n += W.b[i].type == B_CATHEDRAL && W.b[i].progress >= 100;
  return imin(40, FAITH_MAX + n * 5);
}
int godPowerCostAt(int p, int tx, int ty) {
  int c = godPowerCost[p];
  return nearHolySite(tx, ty, 3) ? (c + 1) / 2 : c;
}

// ---- pilgrims: a handful of the faithful walk to their spirit's holy site, pray, and walk home
static void pilgrimageDaily(int k) {
  Tribe& T = W.t[k];
  if (W.ch.pilgrimCd[k]) { W.ch.pilgrimCd[k]--; return; }
  int d = T.deity % DE_COUNT;
  if (W.ch.siteX[d] == 255 || T.devotion < 40 || T.pop < 10 || !T.settled || T.famine) return;
  if (curSeason() == WINTER || W.stormTicks || W.hunted) return;  // no one sets out in the snow, a gale, or a manhunt
  int h = s_holder[d];
  if (h >= 0 && !sameRealm(h, k) && W.rel[k][h] <= -50) return;  // the road runs through enemy land
  int sx = W.ch.siteX[d], sy = W.ch.siteY[d];
  if (!chance(curSeason() == holySeason(d) ? 250 : 50)) return;  // the holy season draws the most
  int want = 2 + T.devotion / 30 + (T.pop >= 40 ? 1 : 0);
  int sent = 0;
  for (int pass = 0; pass < 2 && sent < want; pass++)  // the pious first
    for (int i = 0; i < MAX_VILLAGERS && sent < want; i++) {
      Villager& v = W.v[i];
      if (!v.alive || v.tribe != k || v.ageDays < ADULT_DAYS || v.job == J_ELDER || v.job == J_CHILD || v.job == J_NONE) continue;
      if (unavailable(v) || (v.flags & (VF_SICK | VF_STRANGER)) || T.leader == i + 1 || v.state == S_PILGRIM) continue;
      if (v.job == J_SOLDIER || v.job == J_GUARD || v.job == J_JAILOR || v.job == J_TRADER || v.job == J_BUILDER) continue;
      bool pious = hasPers(v, PT_PIOUS) || v.job == J_PRIEST;
      if (pass == 0 && !pious) continue;
      if (pass == 1 && (pious || rndi(3))) continue;
      releaseTarget(v);
      if (v.carryAmt) { deposit(T, v.carry, v.carryAmt); v.carry = R_NONE; v.carryAmt = 0; }
      v.flags &= ~VF_HIDDEN;
      if (!goTo(v, sx, sy)) { v.state = S_IDLE; continue; }
      v.state = S_PILGRIM; v.aux = d; v.task = 0; v.stuck = 0; v.timer = 0;
      sent++;
    }
  W.ch.pilgrimCd[k] = sent ? 16 + rndi(16) : 6;
  if (sent) chronicle(k, T.cx, T.cy, "%s's pilgrims seek the %s", T.name, siteName(d));
  if (sent && s_order[k] == DE_STORM) {  // a brother of the Storm Guard rides with them
    int lead = -1;
    for (int i = 0; i < MAX_VILLAGERS && lead < 0; i++)
      if (W.v[i].alive && W.v[i].tribe == k && W.v[i].state == S_PILGRIM && W.v[i].task == 0) lead = i;
    for (int i = 0; i < MAX_VILLAGERS && lead >= 0; i++) {
      Villager& e = W.v[i];
      if (!e.alive || e.tribe != k || e.job != J_MONK || unavailable(e) || (e.flags & VF_SICK)) continue;
      releaseTarget(e);
      e.aux2 = J_MONK; e.aux = lead; e.state = S_ESCORT; e.stuck = 0; e.task = 0; e.flags &= ~VF_HIDDEN;
      goTo(e, W.v[lead].x, W.v[lead].y);
      break;
    }
  }
}

// ---- the Wavewalkers: a missionary walks to a town of another faith and preaches there
static void missionDaily(int k) {
  Tribe& T = W.t[k];
  if (s_order[k] != DE_SEA || curSeason() == WINTER || !chance(90)) return;
  int best = -1, bs = -1000;
  for (int p = 0; p < MAX_TRIBES; p++) {
    if (p == k || !isTown(p) || W.t[p].deity == T.deity || W.rel[k][p] <= -40) continue;
    int s = W.rel[k][p] - W.t[p].devotion - cheb(T.cx, T.cy, W.t[p].cx, W.t[p].cy) + rndi(20);
    if (s > bs) { bs = s; best = p; }
  }
  if (best < 0) return;
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    Villager& v = W.v[i];
    if (!v.alive || v.tribe != k || v.job != J_MONK || unavailable(v) || (v.flags & VF_SICK)) continue;
    releaseTarget(v);
    v.flags &= ~VF_HIDDEN;
    if (!goTo(v, W.t[best].cx, W.t[best].cy)) { v.state = S_IDLE; return; }
    v.state = S_PILGRIM; v.aux = DE_COUNT + best; v.task = 0; v.stuck = 0; v.timer = 0;
    return;
  }
}

void testFoundOrders() {
  for (int k = 0; k < MAX_TRIBES; k++) {
    if (!isTown(k) || !countB(k, B_CATHEDRAL) || countB(k, B_MONASTERY)) continue;
    int s = findBuildSite(k, 5, 12);
    bool room = false;  // the building table is often full: make room (ruins first, else one of the town's towers)
    for (int i = 0; i < MAX_BUILDINGS; i++) room |= W.b[i].type == B_NONE;
    for (int i = 0; i < MAX_BUILDINGS && !room; i++)
      if (W.b[i].type == B_RUIN) { removeBuilding(i); room = true; }
    for (int i = 0; i < MAX_BUILDINGS && !room; i++)
      if (W.b[i].tribe == k && W.b[i].type == B_TOWER) { removeBuilding(i); room = true; }
    if (s >= 0 && placeBuilding(B_MONASTERY, k, s % MAP_W, s / MAP_W, true) >= 0)
      Serial.printf("(test: the %s settle in %s)\n", orderName(W.t[k].deity), W.t[k].name);
  }
  refreshOrders();
}

static void missionStep(Villager& v) {
  Tribe& T = W.t[v.tribe];
  int p = v.aux - DE_COUNT;
  if (v.task == 0) {
    v.task = 1; v.timer = 60;
    if (p < 0 || p >= MAX_TRIBES || !isTown(p) || W.t[p].deity == T.deity) { v.timer = 0; return; }
    Tribe& P = W.t[p];
    char nm[12]; villagerName(v, nm);
    if (zealous(p)) {  // a devout town won't hear it
      relAdd(v.tribe, p, -4);
      chronicle(p, v.x, v.y, "%s drives out a preacher of %s", P.name, T.name);
      v.timer = 5;
      return;
    }
    P.devotion = (uint8_t)imax(0, P.devotion - 5);
    if (P.devotion < 40 && !W.ch.steadfast[p] && chance(250)) {
      P.deity = T.deity; P.devotion = 35; W.ch.steadfast[p] = DAYS_PER_YEAR * 2;
      W.ch.holyWar[p] = 0;
      relAdd(v.tribe, p, 8);
      milestone(p, P.cx, P.cy, "%s turns to the %s", P.name, deityName(T.deity));
    } else if (chance(300)) chronicle(v.tribe, v.x, v.y, "%s of %s preaches in %s", nm, T.name, P.name);
    if (tileOnScreen(v.x, v.y)) fxTile(FX_SPARKLE, v.x, v.y);
    return;
  }
  if (v.task == 1) {
    if (v.timer) { v.timer--; return; }
    v.task = 2;
    if (!goTo(v, T.cx, T.cy)) { v.state = S_IDLE; v.task = 0; }
    return;
  }
  v.state = S_IDLE; v.task = 0;
}

static void pilgrimStep(Villager& v) {
  if (v.aux >= DE_COUNT) { missionStep(v); return; }
  Tribe& T = W.t[v.tribe];
  int d = v.aux % DE_COUNT;
  bool seen = tileOnScreen(v.x, v.y);
  if (v.task == 0) {  // arrived: an offering, and prayers
    v.task = 1; v.timer = 50 + rndi(40);
    T.devotion = (uint8_t)imin(100, T.devotion + 1);
    if (rndi(2) && W.faith < faithMax()) W.faith++;  // the god hears them
    int coin = imin(v.purse, 2 + v.purse / 10);
    v.purse -= coin;
    int h = s_holder[d];
    if (h >= 0 && h != v.tribe && isTown(h)) {
      if (W.t[h].deity != T.deity && zealous(h)) {  // heathens on holy ground: jeered and turned out
        relAdd(v.tribe, h, -3);
        if (chance(60)) chronicle(h, v.x, v.y, "%s jeers %s's pilgrims", W.t[h].name, T.name);
        v.timer = 10;
      } else {
        W.t[h].gold = (uint16_t)imin(60000, W.t[h].gold + coin + 1);  // pilgrims spend at the keepers' inns
        relAdd(v.tribe, h, W.t[h].deity == T.deity ? 2 : 1);
      }
    } else {
      W.ch.coffers[v.tribe] = (uint16_t)imin(60000, W.ch.coffers[v.tribe] + coin);
    }
    if (seen) fxTile(FX_SPARKLE, v.x, v.y);
    return;
  }
  if (v.task == 1) {  // praying
    if (v.timer) {
      v.timer--;
      if (seen && rndi(30) == 0) fxTile(FX_SPARKLE, v.x, v.y);
      return;
    }
    v.task = 2;
    if (!goTo(v, T.cx, T.cy)) { v.state = S_IDLE; v.task = 0; }
    return;
  }
  v.state = S_IDLE; v.task = 0;  // home again
}

// ---- the clergy and the throne
static int piousCandidate(int k) {
  const Tribe& T = W.t[k];
  int best = -1, bs = 0;
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    const Villager& v = W.v[i];
    if (!v.alive || v.tribe != k || v.ageDays < YEARS(20) || T.leader == i + 1 || unavailable(v) || (v.flags & VF_SICK)) continue;
    bool pious = hasPers(v, PT_PIOUS);
    if (!pious && v.job != J_PRIEST) continue;
    int s = (pious ? 30 : 0) + (v.job == J_PRIEST ? 20 : 0) + imin(ageYears(v), 50) + (v.house ? imin(20, housePrestige(v.house - 1) / 5) : 0) +
            rndi(10);
    if (s > bs) { bs = s; best = i; }
  }
  return best;
}

static void clergyVsRuler(int k) {
  Tribe& T = W.t[k];
  uint8_t& strife = W.ch.strife[k];
  const Villager* L = ruler(k);
  bool piousRuler = T.trait == TR_PIOUS || (L && hasPers(*L, PT_PIOUS));
  if (T.era < 2 || !L || piousRuler || W.ch.clergy[k] < 55) { strife = (uint8_t)imax(0, strife - 2); return; }
  if (strife < 250) strife++;
  if (strife < 72 || !chance(80)) return;
  char nm[12]; villagerName(*L, nm);
  bool yields = hasPers(*L, PT_PATIENT) || hasPers(*L, PT_CALCULATED) || hasPers(*L, PT_CHARMING) ||
                hasPers(*L, PT_EMPATHIC) || hasPers(*L, PT_NURTURING) || hasPers(*L, PT_OPTIMIST);
  bool defiant = hasPers(*L, PT_QUARREL) || hasPers(*L, PT_IMPATIENT) || hasPers(*L, PT_RECKLESS) ||
                 hasPers(*L, PT_SOCIOPATH) || hasPers(*L, PT_GREEDY) || hasPers(*L, PT_DEVIOUS);
  int give = 35 + (yields ? 35 : 0) - (defiant ? 30 : 0);
  strife = 0;
  if (rndi(100) < give) {  // the ruler bows to the priests
    T.trait = TR_PIOUS;
    W.ch.clergy[k] = (uint8_t)imin(100, W.ch.clergy[k] + 5);
    chronicle(k, L->x, L->y, "%s %s bows to the priests", rulerTitle(k), nm);
    return;
  }
  int cand = W.ch.clergy[k] >= 75 && chance(500) ? piousCandidate(k) : -1;
  if (cand >= 0) {  // the priests have had enough: a pious successor is crowned
    if (L->house) W.houses[L->house - 1].honor = (uint8_t)imax(0, W.houses[L->house - 1].honor - 10);
    milestone(k, T.cx, T.cy, "Priests of %s depose %s", T.name, nm);
    T.leader = 0;
    enthrone(k, cand, false);
    T.trait = TR_PIOUS;
    T.happiness = (uint8_t)imax(0, T.happiness - 5);
    return;
  }
  // the ruler strikes first: the temple's gold goes to the treasury
  int took = W.ch.coffers[k] * 2 / 3;
  T.gold = (uint16_t)imin(60000, T.gold + took);
  W.ch.coffers[k] -= took;
  W.ch.clergy[k] = (uint8_t)imax(0, W.ch.clergy[k] - 25);
  T.devotion = (uint8_t)imax(0, T.devotion - 10);
  T.happiness = (uint8_t)imax(0, T.happiness - 6);
  chronicle(k, L->x, L->y, "%s %s seizes the temple gold", rulerTitle(k), nm);
}

// ---- holy war: a zealous town marches to win its spirit's holy site from a town of another faith
static void holyWarDaily(int k) {
  Tribe& T = W.t[k];
  uint8_t& war = W.ch.holyWar[k];
  int d = T.deity % DE_COUNT;
  if (war) {
    int p = war - 1;
    if (W.ch.warDays[k] < 255) W.ch.warDays[k]++;
    if (!isTown(p)) { war = 0; return; }
    if (sameRealm(k, p)) {  // they bent the knee: the site is ours
      milestone(k, T.cx, T.cy, "%s wins the %s", T.name, siteName(d));
      T.devotion = (uint8_t)imin(100, T.devotion + 10);
      W.ch.clergy[k] = (uint8_t)imin(100, W.ch.clergy[k] + 10);
      if (W.t[p].deity != T.deity && chance(500)) {
        W.t[p].deity = T.deity; W.t[p].devotion = 30; W.ch.steadfast[p] = DAYS_PER_YEAR * 2;
        chronicle(p, W.t[p].cx, W.t[p].cy, "%s is made to worship the %s", W.t[p].name, deityName(T.deity));
      }
      war = 0;
      return;
    }
    if (W.ch.warDays[k] >= DAYS_PER_YEAR * 2 || T.devotion < 60 || T.liege || W.truce[p]) {
      chronicle(k, T.cx, T.cy, "%s's holy war peters out", T.name);
      relAdd(k, p, 10);
      war = 0;
    }
    return;
  }
  if (!zealous(k) || T.era < 3 || T.liege || W.hunted || T.food < T.pop * 2 || jobCount(k, J_SOLDIER) < 3 || !chance(30)) return;
  int h = s_holder[d];
  if (h < 0 || sameRealm(k, h) || W.t[h].deity == T.deity || W.rel[k][h] >= 40 || W.truce[h]) return;  // (not for close friends)
  war = h + 1;
  W.ch.warDays[k] = 0;
  relAdd(k, h, -30);
  milestone(k, T.cx, T.cy, "%s declares holy war on %s", T.name, W.t[h].name);
  sfx(SFX_THUNDER);
}

static void religionDaily(int k) {
  Tribe& T = W.t[k];
  uint16_t& coffers = W.ch.coffers[k];
  uint8_t& clergy = W.ch.clergy[k];
  int d = T.deity % DE_COUNT;
  int priests = jobCount(k, J_PRIEST);
  bool temple = tribeHas(k, B_TEMPLE);  // (a cathedral is a temple too)
  bool cathedral = tribeHas(k, B_CATHEDRAL);
  const Villager* L = ruler(k);
  bool piousRuler = T.trait == TR_PIOUS || (L && hasPers(*L, PT_PIOUS));
  bool wasZealous = zealous(k);
  int h = s_holder[d];
  bool holdsSite = h >= 0 && sameRealm(h, k);
  // devotion drifts toward what the town's priests, temples, ruler and troubles make of it (no longer pinned at
  // 100%): comfort, vice and a crooked clergy cool it
  int tgt = 20 + imin(20, priests * 5) + (temple ? 8 : 0) + (cathedral ? 8 : 0) + (piousRuler ? 10 : 0) +
            ((T.outbreak || T.famine) ? 10 : 0) + (holdsSite ? 8 : 0) + imin(6, (int)s_piousN[k]) + clergy / 10 +
            (s_order[k] >= 0 ? 4 : 0) -
            (T.era >= 4 ? 6 : 0) - ((s_venue[k] & VN_BROTHEL) ? 6 : 0) - T.corruption / 10;
  tgt = iclamp(tgt, 5, 95);
  s_devTarget[k] = (uint8_t)tgt;
  if (T.devotion < tgt) T.devotion++;
  else if (T.devotion > tgt && rndi(2)) T.devotion--;
  // devout tribes with priests feed the god's faith
  if (priests && chance(150 + T.devotion * 6) && W.faith < faithMax()) W.faith++;
  // the tithe: a share of the treasury goes to the temple
  if (temple && T.gold) {
    int t = T.pop * T.devotion / 1400 + (rndi(1400) < (T.pop * T.devotion) % 1400 ? 1 : 0);
    t = imin(t, (int)T.gold);
    T.gold -= t;
    coffers = (uint16_t)imin(60000, coffers + t);
  }
  // the priests' sway: devotion, numbers, a cathedral, and a fat purse
  int ct = (temple ? T.devotion / 2 : T.devotion / 4) + imin(20, priests * 4) + (cathedral ? 10 : 0) + imin(15, coffers / 150);
  if (clergy < ct) clergy++;
  else if (clergy > ct) clergy--;
  // a rich church spends on alms and good works (keeps its coffers from piling up without end)
  if (coffers > 1000) {
    coffers -= coffers / 200;
    if (rndi(4) == 0) T.happiness = (uint8_t)imin(100, T.happiness + 1);
  }
  // the church feeds the hungry
  if (T.famine && coffers >= 10 && rndi(3) == 0) {
    int give = imin((int)coffers, T.pop / 2 + 5);
    coffers -= give;
    T.food += give * 2;
    clergy = (uint8_t)imin(100, clergy + 1);
    if (chance(300)) chronicle(k, T.cx, T.cy, "The temple of %s feeds the hungry", T.name);
  }
  // holy day: the church pays for the festival if it can
  if (curSeason() == holySeason(T.deity) && dayOfSeason() == 2 && T.devotion >= 20) {
    if (T.food >= T.pop * 4) {
      int cost = T.pop * (1 + T.era) / 4 + T.era * 4, pay = imin((int)coffers, cost / 2);  // half: the treasury pays the rest
      coffers -= pay;
      T.gold = (uint16_t)imin(60000, T.gold + pay);
    }
    int r = celebrate(k, false);
    if (r) T.devotion = imin(100, T.devotion + 5);
    if (r == 2) chronicle(k, T.cx, T.cy, "%s celebrates the %s festival", T.name, deityName(T.deity));
    else if (r == 1) chronicle(k, T.cx, T.cy, "A humble %s festival in %s", deityName(T.deity), T.name);
    else chronicle(k, T.cx, T.cy, "No %s festival in poor %s", deityName(T.deity), T.name);
  }
  // conversion by a devout friend (not while a newly converted town is still settling into its faith)
  if (W.ch.steadfast[k]) W.ch.steadfast[k]--;
  else if (chance(12)) {
    for (int p = 0; p < MAX_TRIBES; p++) {
      Tribe& P = W.t[p];
      if (p == k || !isTown(p) || P.deity == T.deity || W.rel[k][p] < 40 || P.devotion < T.devotion + 25) continue;
      T.deity = P.deity; T.devotion = 30; W.ch.steadfast[k] = DAYS_PER_YEAR * 2;
      W.ch.holyWar[k] = 0;  // a new faith, a new cause
      relAdd(k, p, 5);
      chronicle(k, T.cx, T.cy, "%s now worships the %s, like %s", T.name, deityName(T.deity), P.name);
      break;
    }
  }
  clergyVsRuler(k);
  // zeal: the devout lose patience with sin and with other faiths
  if (!W.ch.zeal[k] && T.devotion >= 78 && clergy >= 55) W.ch.zeal[k] = 1;
  else if (W.ch.zeal[k] && (T.devotion < 65 || clergy < 45)) {
    W.ch.zeal[k] = 0;
    chronicle(k, T.cx, T.cy, "The zeal of %s cools", T.name);
  }
  bool zeal = zealous(k);
  if (zeal && !wasZealous) chronicle(k, T.cx, T.cy, "%s burns with zeal for the %s", T.name, deityName(T.deity));
  if (zeal) {
    if ((s_venue[k] & VN_BROTHEL) && chance(60))
      for (int i = 0; i < MAX_BUILDINGS; i++)
        if (W.b[i].tribe == k && W.b[i].type == B_BROTHEL && W.b[i].progress >= 100) {
          removeBuilding(i);
          clergy = (uint8_t)imin(100, clergy + 3);
          chronicle(k, T.cx, T.cy, "Priests of %s close the brothel", T.name);
          break;
        }
    for (int p = 0; p < MAX_TRIBES; p++)
      if (p != k && isTown(p) && W.t[p].deity != T.deity && W.rel[k][p] < 40 && W.rel[k][p] > -60 && rndi(4) == 0)
        relAdd(k, p, -1);
  }
  holyWarDaily(k);
  pilgrimageDaily(k);
  missionDaily(k);
}

// daily effects of the tribe's personalities
static int g_persHappy[MAX_TRIBES], g_persKnow[MAX_TRIBES];
static void personalityDaily(int k) {
  Tribe& T = W.t[k];
  int mood = 0, curious = 0, pious = 0, members = 0, chiefBond = 0;
  const Villager* chief = T.leader && W.v[T.leader - 1].alive ? &W.v[T.leader - 1] : nullptr;
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    Villager& v = W.v[i];
    if (!v.alive || v.tribe != k || unavailable(v)) continue;
    bool adult = v.ageDays >= ADULT_DAYS;
    members++;
    if (adult) {
      if (hasPers(v, PT_NURTURING) || hasPers(v, PT_EMPATHIC)) mood += 2;  // lift everyone's spirits
      if (hasPers(v, PT_OPTIMIST)) mood += 1;
      if (hasPers(v, PT_PESSIMIST)) mood -= 1;
      if (hasPers(v, PT_SOCIOPATH)) mood -= 2;
      if (chief && chief != &v) chiefBond += compat(v, *chief);
    }
    if (hasPers(v, PT_CURIOUS) || hasPers(v, PT_CLEVER) || hasPers(v, PT_CALCULATED)) curious++;
    if (hasPers(v, PT_PIOUS)) pious++;
    char nm[12];
    // thieves sometimes help themselves to the stores (the principled never do)
    // (crowded, lawless towns breed more of them; soldiers on watch catch more)
    bool thief = (hasPers(v, PT_GREEDY) || hasPers(v, PT_DEVIOUS) || hasPers(v, PT_SOCIOPATH)) && !hasPers(v, PT_PRINCIPLED);
    if (!thief && adult && T.crime >= 40 && (hasPers(v, PT_SLY) || hasPers(v, PT_RECKLESS)) && chance(T.crime / 10)) thief = true;
    if (thief && adult && T.food > 20 && chance((hasPers(v, PT_GREEDY) ? 25 : 12) * (100 + T.crime * 2) / 100)) {
      T.food -= 4 + rndi(5) + T.crime / 20;
      if (T.crime >= 30 && rndi(3) == 0) T.pelts = imax(0, T.pelts - 1);
      v.purse = (uint8_t)imin(255, v.purse + 2 + rndi(3));  // something for themselves, too
      if (crimeCommitted(i, 1, "theft")) {
        T.happiness = T.happiness > 3 ? T.happiness - 3 : 0;
        if (!v.alive || v.tribe != k || inCustody(v)) continue;
      }
    }
    // a hardened criminal with nothing to lose may run off to join the outlaws
    if (adult && v.notoriety >= 2 && (thief || hasPers(v, PT_RECKLESS)) && T.leader != i + 1 &&
        (!v.partner || hasPers(v, PT_SOCIOPATH) || hasPers(v, PT_DEVIOUS)) && chance(15)) {
      int band = chooseBand(v, false);
      if (band >= 0) {
        villagerName(v, nm);
        chronicle(k, v.x, v.y, "%s ran off to join the %s", nm, W.t[band].name);
        joinBand(i, band);
        continue;
      }
    }
    // the restless sometimes move to a friendly neighbouring tribe
    if (hasPers(v, PT_RESTLESS) && adult && !v.partner && T.pop > 8 && T.leader != i + 1 && v.job != J_TRADER &&
        v.state != S_RAID_GO && v.state != S_RAID_BACK && chance(5)) {  // marriage settles the restless
      for (int p = 0; p < MAX_TRIBES; p++) {
        Tribe& P = W.t[p];
        if (p == k || !isTown(p) || !P.settled || W.rel[k][p] < 20 || P.pop >= P.housing || P.infamy >= 40) continue;
        releaseTarget(v);
        villagerName(v, nm);
        v.tribe = p; v.home = 0; v.job = J_GATHER; v.carryAmt = 0;
        v.flags &= ~VF_HIDDEN;
        if (goTo(v, P.cx, P.cy)) { v.state = S_MIGRATE; v.stuck = 0; } else v.state = S_IDLE;
        chronicle(k, v.x, v.y, "%s leaves %s for %s", nm, T.name, P.name);
        break;
      }
    }
  }
  // the people's mood: kindly souls, optimists, and whether they get along with their chief
  int bond = members > 1 ? iclamp(chiefBond * 2 / (members - 1), -6, 6) : 0;
  g_persHappy[k] = iclamp(mood, -8, 10) + bond;
  g_persKnow[k] = curious;
  s_piousN[k] = (uint8_t)imin(255, pious);  // they raise where the town's devotion settles
}

// singles pair up with the most compatible partner in their tribe; couples split when one moves away
static void pairUp(int k) {
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    Villager& v = W.v[i];
    if (!v.alive || v.tribe != k || !v.partner) continue;
    const Villager& p = W.v[v.partner - 1];
    if (!p.alive || p.tribe != k || p.partner != i + 1) v.partner = 0;
  }
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    Villager& f = W.v[i];
    if (!f.alive || f.tribe != k || !(f.flags & VF_FEMALE) || f.partner || inCustody(f) || f.ageDays < YEARS(16) || f.ageDays > YEARS(50) ||
        f.state == S_MIGRATE || !chance(250))
      continue;
    int best = -1, bc = -1;
    for (int j = 0; j < MAX_VILLAGERS; j++) {
      const Villager& m = W.v[j];
      if (!m.alive || m.tribe != k || (m.flags & VF_FEMALE) || m.partner || inCustody(m) || m.ageDays < YEARS(16) || m.ageDays > YEARS(55) ||
          m.state == S_MIGRATE)
        continue;
      if (siblings(f, m) || parentChild(f, m)) continue;  // not within the family
      int c = compat(f, m) * 4 + rndi(4);
      if (f.house && m.house && f.house != m.house) c += 6;  // a match between two houses: an alliance
      if (c > bc) { bc = c; best = j; }
    }
    if (best < 0 || bc < 0) continue;  // nobody they can stand
    Villager& m = W.v[best];
    f.partner = best + 1; m.partner = i + 1;
    // whoever has no house marries into the other's
    if (!f.house && houseAlive(m.house - 1)) f.house = m.house;
    else if (!m.house && houseAlive(f.house - 1)) m.house = f.house;
    const Tribe& T = W.t[k];
    bool royal = (T.leader == i + 1 || T.leader == best + 1) ||
                 (T.leader && (parentOf(f, true) == &W.v[T.leader - 1] || parentOf(f, false) == &W.v[T.leader - 1] ||
                               parentOf(m, true) == &W.v[T.leader - 1] || parentOf(m, false) == &W.v[T.leader - 1]));
    if (g_follow == i || g_follow == best || (royal && f.house && m.house && f.house != m.house)) {
      char a[12], b[12]; villagerName(f, a); villagerName(m, b);
      if (royal && f.house && m.house && f.house != m.house)
        chronicle(k, f.x, f.y, "Houses %s & %s wed", W.houses[f.house - 1].name, W.houses[m.house - 1].name);
      else chronicle(k, f.x, f.y, "%s and %s of %s wed", a, b, W.t[k].name);
    }
    if (tileOnScreen(f.x, f.y)) fxTile(FX_HEART, f.x, f.y);
  }
}

// villagers itching for a fight
static void brawls() {
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    Villager& a = W.v[i];
    if (!a.alive || (a.flags & VF_HIDDEN) || a.ageDays < ADULT_DAYS || a.state == S_MIGRATE) continue;
    int temper = hasPers(a, PT_QUARREL) ? 6 : ((hasPers(a, PT_IMPATIENT) || hasPers(a, PT_SOCIOPATH)) ? 3 : 1);
    if (hasPers(a, PT_PATIENT) || hasPers(a, PT_EMPATHIC)) temper = 0;
    // city streets are rougher, and a drinker at the tavern after dark is quicker with their fists
    int drunk = a.task == 91 ? 3 : 1;
    int vent = (a.tribe < MAX_TRIBES && (s_venue[a.tribe] & VN_PIT)) ? 200 : 100;  // the pit lets off the steam
    if (!temper || !chance(temper * drunk * (100 + W.t[a.tribe].crime * 2) / vent)) continue;
    for (int j = 0; j < MAX_VILLAGERS; j++) {
      Villager& b = W.v[j];
      if (j == i || !b.alive || (b.flags & VF_HIDDEN) || b.ageDays < ADULT_DAYS || cheb(a.x, a.y, b.x, b.y) > 1) continue;
      if (inCustody(a) || inCustody(b) || a.state == S_DUEL || b.state == S_DUEL) break;
      int c = compat(a, b);
      // the quarrelsome pick fights with almost anyone; others only with people they can't stand
      if (c > (hasPers(a, PT_QUARREL) ? 1 : (temper == 1 ? -4 : -1))) continue;
      if (hasPers(b, PT_NURTURING) || hasPers(b, PT_CHARMING) || hasPers(b, PT_EMPATHIC) || hasPers(b, PT_PATIENT)) break;  // talked down
      a.health = a.health > 12 ? a.health - 12 : 1;
      b.health = b.health > 15 ? b.health - 15 : 1;
      if (a.state == S_IDLE || a.state == S_WANDER) { a.state = S_WANDER; a.task = 98; a.timer = 60; a.pathLen = a.pathPos = 0; }
      if (b.state == S_IDLE || b.state == S_WANDER) { b.state = S_WANDER; b.task = 98; b.timer = 60; b.pathLen = b.pathPos = 0; }
      if (tileOnScreen(a.x, a.y)) { fxTile(FX_DUST, a.x, a.y); fxTile(FX_DUST, b.x, b.y); }
      char na[12], nb[12];
      villagerName(a, na); villagerName(b, nb);
      if (chance(hasPers(a, PT_SOCIOPATH) ? 60 : (hasPers(a, PT_QUARREL) || hasPers(a, PT_RECKLESS) ? 12 : 0))) {  // a fight that goes too far
        chronicle(a.tribe, b.x, b.y, "%s killed %s in a fight", na, nb);
        if (a.tribe != b.tribe) relAdd(a.tribe, b.tribe, -25);
        killVillager(j, "a fight");
        crimeCommitted(i, 5, "murder");
        break;
      }
      if (a.tribe != b.tribe) {
        relAdd(a.tribe, b.tribe, -6);
        chronicle(a.tribe, a.x, a.y, "%s of %s fights %s of %s", na, W.t[a.tribe].name, nb, W.t[b.tribe].name);
      } else if (g_follow == i || g_follow == j || rndi(4) == 0) {
        chronicle(a.tribe, a.x, a.y, "%s and %s came to blows", na, nb);
      }
      // a guard on the beat, or a victim who complains, brings the brawler before the ruler
      bool guardNear = false;
      for (int g = 0; g < MAX_VILLAGERS && !guardNear; g++)
        guardNear = W.v[g].alive && W.v[g].job == J_GUARD && W.v[g].tribe == a.tribe && cheb(W.v[g].x, W.v[g].y, a.x, a.y) <= 4;
      if (guardNear || chance(250)) crimeCommitted(i, 2, "assault");
      break;
    }
  }
}

// =====================================================================================  land & harvest
// The kitchen: each day the households cook from the raw stores into the pot (T.food) that everyone eats from.
// Fresh vegetables and apples first, then bread (from the bakery) or porridge boiled from grain, and a share of the
// ale (liquid bread). What goes into the pot is remembered by food group, and a varied diet keeps people healthy.
static void kitchenDaily(int k) {
  Tribe& T = W.t[k];
  int need = T.pop + 2;
  int v = imin((int)imax(0, T.veg), need / 2 + 1);
  T.veg -= v; T.food = imin(30000, T.food + v); eat(T, FG_VEG, v);
  int keepFruit = countB(k, B_WINERY) ? 20 : 0;  // the winery wants some of the apples
  int fr = imin(imax(0, T.fruit - keepFruit), need / 4 + 1);
  T.fruit -= fr; T.food = imin(30000, T.food + fr); eat(T, FG_FRUIT, fr);
  // porridge from grain, unless the bakery is turning it into bread; more when the pot runs low
  bool baking = countB(k, B_BAKERY) && T.flour > 0;
  int por = baking ? 0 : imin((int)imax(0, T.grain), need / 2);
  if (T.food < need * 2) por = imin((int)imax(0, T.grain), imax(por, need * 2 - T.food));
  T.grain -= por; T.food = imin(30000, T.food + por * 4 / 5); eat(T, FG_GRAIN, por);
  if (T.food < need) {  // lean times: barley porridge too
    int b = imin((int)imax(0, T.barley), need - T.food);
    T.barley -= b; T.food += b * 4 / 5; eat(T, FG_GRAIN, b);
  }
  // ale with the meal: "liquid bread", a real part of the diet
  int al = imin((int)imax(0, T.ale), need / 8 + (T.food < need ? need / 4 : 0));
  T.ale -= al; T.food = imin(30000, T.food + al); eat(T, FG_GRAIN, al);
  // the memory of meals fades; how many food groups make up a real share of the diet?
  int total = 0;
  for (int g = 0; g < FG_COUNT; g++) { T.eaten[g] = (uint16_t)(T.eaten[g] * 15 / 16); total += T.eaten[g]; }
  int var = 0;
  for (int g = 0; g < FG_COUNT; g++) var += T.eaten[g] >= 4 && T.eaten[g] * 10 >= total;
  T.variety = (uint8_t)var;
}

// raw stores spoil (a granary keeps them); taverns pour; orchards ripen; the harvest is celebrated
static int larderDaily(int k) {
  Tribe& T = W.t[k];
  int season = curSeason();
  int granaries = countB(k, B_GRANARY);
  int keep = granaries ? 3 : 1;  // a granary keeps things three times as long
  if (T.grain > 30) T.grain -= T.grain / (90 * keep);
  if (T.barley > 30) T.barley -= T.barley / (90 * keep);
  if (T.veg > 10) T.veg -= T.veg / ((season == WINTER ? 40 : 25) * keep);
  if (T.fruit > 10) T.fruit -= T.fruit / ((season == WINTER ? 30 : 15) * keep);
  // orchards grow up over a year, then bear apples every autumn
  for (int i = 0; i < MAX_BUILDINGS; i++) {
    Building& b = W.b[i];
    if (b.tribe != k || b.type != B_ORCHARD || b.progress < 100) continue;
    if (b.age < 255) b.age++;
    if (season == AUTUMN && dayOfSeason() == 1 && b.age >= DAYS_PER_YEAR) b.pad = 24 + T.era * 4;
    if (season == WINTER) b.pad = 0;  // the windfalls rot
  }
  // the tavern: an evening's drinking cheers the town (and loosens tongues and fists)
  int cheer = 0;
  if (countB(k, B_TAVERN) && jobCount(k, J_INNKEEPER)) {
    int want = T.pop / 10 + 1 + (T.festival ? T.pop / 8 : 0);
    int a = imin((int)imax(0, T.ale), want), w = imin((int)imax(0, T.wine), want - a);
    T.ale -= a; T.wine -= w;
    if (a + w >= want) cheer = 6 + (w ? 2 : 0);
    else if (a + w) cheer = 3;
    eat(T, FG_GRAIN, a / 2);
  }
  // the harvest festival, once a year when the fields are in
  int yr = curYear() & 255;
  if (season == AUTUMN && dayOfSeason() == DAYS_PER_SEASON * 2 / 3 && T.farms >= 6 && T.harvestYear != yr) {
    T.harvestYear = (uint8_t)yr;
    int r = celebrate(k, false);
    if (r == 2) chronicle(k, T.cx, T.cy, "%s celebrates the harvest", T.name);
    else if (r == 1) chronicle(k, T.cx, T.cy, "A humble harvest feast in %s", T.name);
    if (r && T.ale + T.wine >= T.pop / 4) { cheer += 6; T.ale = imax(0, T.ale - T.pop / 6); }
  }
  return cheer;
}

// =====================================================================================  hardships
// ---- upkeep: weather and the years wear buildings down; builders must keep mending them
static void upkeepDaily(int k) {
  Tribe& T = W.t[k];
  int season = curSeason(), worn = 0;
  for (int i = 0; i < MAX_BUILDINGS; i++) {
    Building& b = W.b[i];
    if (b.tribe != k || !b.type || b.type == B_RUIN || b.progress < 100) continue;
    int p = isStoneB(b.type) ? 400 : 900;  // permille chance per point of wear
    if (season == WINTER) p += 400;
    if (stormYear()) p += 300;
    if (b.type == B_DOCK) p += 400;        // salt and surf
    if (b.type == B_CENTER) p /= 2;
    int loss = p / 1000 + (chance(p % 1000) ? 1 : 0);
    b.hp = b.hp > loss ? b.hp - loss : 0;
    if (!b.hp) {
      if (b.type == B_CENTER) { b.hp = 5; continue; }
      chronicle(k, b.x, b.y, "A %s of %s collapses", buildingName(b.type), T.name);
      ruinBuilding(i);
      continue;
    }
    if (b.hp < 70) worn++;
  }
  T.repairs = (uint8_t)imin(255, worn);
}

// ---- fire
static void igniteBuilding(int bi, const char* why) {
  Building& b = W.b[bi];
  if (b.fire || !b.type || b.type == B_RUIN || b.progress < 100) return;
  b.fire = 4 + rndi(4);
  if (b.tribe < MAX_TRIBES) {
    Tribe& T = W.t[b.tribe];
    // one report per blaze, not one per roof it reaches
    if (why && !T.fireB && T.fireNews != (uint8_t)curDay()) chronicle(b.tribe, b.x, b.y, why, buildingName(b.type), T.name);
    T.fireNews = (uint8_t)curDay();
    T.fireB = bi + 1;
  }
  if (tileOnScreen(b.x, b.y)) { fxTile(FX_EMBER, b.x, b.y); sfx(SFX_FIRE); }
}

static void firesDaily(int k) {
  Tribe& T = W.t[k];
  // hearths, lamps and dry thatch: crowded towns burn more often, and winter most of all
  int p = 6 + T.pop / 3 + (curSeason() == WINTER ? 25 : 0) + (W.droughtDays ? 10 : 0) - (tribeHas(k, B_WELL) ? 3 : 0);
  if (chance(p)) {
    for (int tries = 0; tries < 60; tries++) {
      int i = rndi(MAX_BUILDINGS);
      const Building& b = W.b[i];
      if (b.tribe != k || !b.type || b.type == B_RUIN || b.type == B_WELL || b.progress < 100) continue;
      if (isStoneB(b.type) && rndi(3)) continue;  // stone burns less readily
      igniteBuilding(i, "Fire! A %s of %s burns");
      break;
    }
  }
  // arson: in a lawless town, a sociopath or a devious soul may set a fire
  if (T.crime >= 35 && chance(T.crime / 10)) {
    for (int tries = 0; tries < 60; tries++) {
      int vi = rndi(MAX_VILLAGERS);
      const Villager& v = W.v[vi];
      if (!v.alive || v.tribe != k || v.ageDays < ADULT_DAYS || inCustody(v) || !(hasPers(v, PT_SOCIOPATH) || hasPers(v, PT_DEVIOUS)))
        continue;
      for (int t2 = 0; t2 < 40; t2++) {
        int i = rndi(MAX_BUILDINGS);
        const Building& b = W.b[i];
        if (b.tribe != k || !b.type || b.type == B_RUIN || b.type == B_CENTER || b.progress < 100) continue;
        igniteBuilding(i, "Arson! A %s of %s burns");
        crimeCommitted(vi, 4, "arson");
        break;
      }
      break;
    }
  }
}

// every 30 ticks: fires grow, spread and eat away at buildings; sleepers nearby are woken to fight them
static void fireTick() {
  for (int k = 0; k < MAX_TRIBES; k++) W.t[k].fireB = 0;
  for (int i = 0; i < MAX_BUILDINGS; i++) {
    Building& b = W.b[i];
    if (!b.fire) continue;
    if (!b.type || b.type == B_RUIN) { b.fire = 0; continue; }
    if (W.rainTicks && rndi(3) == 0) b.fire = b.fire > 2 ? b.fire - 2 : 0;
    if (!b.fire) continue;
    bool stone = isStoneB(b.type);
    int dmg = (stone ? 2 : 5) + b.fire / 3;
    b.hp = b.hp > dmg ? b.hp - dmg : 0;
    if (b.fire < 12 && chance(stone ? 250 : 500)) b.fire++;
    if (b.tribe < MAX_TRIBES) W.t[b.tribe].fireB = i + 1;
    if (tileOnScreen(b.x, b.y)) { fxTile(FX_EMBER, b.x, b.y); fxSpawn(FX_SMOKE, b.x * TILE + 4, b.y * TILE - 2); }
    if (chance(b.fire * (waterNear(b.x, b.y, 6) ? 5 : 12))) {  // sparks on the wind (wet roofs near a water tower)
      int nx = b.x + rndi(5) - 2, ny = b.y + rndi(5) - 2;
      if (inMap(nx, ny)) {
        Tile& n = tileAt(nx, ny);
        if (n.bld && n.bld - 1 != i) {
          const Building& o = W.b[n.bld - 1];
          if (!o.fire && o.type != B_RUIN && chance(isStoneB(o.type) ? 250 : 650)) igniteBuilding(n.bld - 1, "Fire spreads to a %s of %s");
        } else if (!n.bld) {
          uint8_t nt = n.t & TF_MASK;
          if ((nt == T_FOREST || (nt == T_GRASS && !(n.t & TF_ROAD)) || nt == T_FARM) && rndi(3) == 0) {
            setTerr(nx, ny, T_FIRE); n.res = 6 + rndi(6);
          }
        }
      }
    }
    if (!b.hp) {
      if (b.type == B_CENTER) { b.hp = 10; b.fire = 0; continue; }
      if (b.tribe < MAX_TRIBES) chronicle(b.tribe, b.x, b.y, "Fire destroys a %s of %s", buildingName(b.type), W.t[b.tribe].name);
      if (tileOnScreen(b.x, b.y)) fxTile(FX_SMOKE, b.x, b.y);
      ruinBuilding(i);
    }
  }
  // the alarm wakes sleepers nearby
  for (int k = 0; k < MAX_TRIBES; k++) {
    if (!W.t[k].fireB) continue;
    int bi = W.t[k].fireB - 1;
    const Building& b = W.b[bi];
    int need = (isNight() ? 2 : 4) - firefighters(k, bi);  // only the light sleepers hear the alarm at night
    for (int i = 0; i < MAX_VILLAGERS && need > 0; i++) {
      Villager& v = W.v[i];
      if (!v.alive || v.tribe != k || v.state != S_SLEEP || v.ageDays < YEARS(12) || v.job == J_ELDER || (v.flags & VF_SICK)) continue;
      if (cheb(v.x, v.y, b.x, b.y) > 12) continue;
      v.state = S_IDLE; v.flags &= ~VF_HIDDEN;
      need--;
    }
  }
}

// ---- winter: every home burns firewood through the long nights; furs make it go further
static void winterDaily(int k) {
  Tribe& T = W.t[k];
  int season = curSeason();
  if (season != WINTER) {
    if (season == SPRING && dayOfSeason() == 1)
      for (int i = 0; i < MAX_VILLAGERS; i++) if (W.v[i].tribe == k) W.v[i].cold = 0;
    T.cold = 0;
    return;
  }
  static uint8_t occ[MAX_BUILDINGS];
  memset(occ, 0, sizeof(occ));
  int homeless = 0;
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    const Villager& v = W.v[i];
    if (!v.alive || v.tribe != k || v.state == S_MIGRATE) continue;
    if (v.home) occ[v.home - 1]++; else homeless++;
  }
  int need = (homeless + 2) / 3;  // around the hall fire
  for (int i = 0; i < MAX_BUILDINGS; i++) {
    const Building& b = W.b[i];
    if (!occ[i] || b.tribe != k) continue;
    need += (b.type == B_HOUSE || b.type == B_CENTER || b.type == B_BARRACKS) ? 2 : 3;  // stone holds the heat
    if (b.hp < 50) need++;  // draughty
  }
  if (W.stormTicks) need += need / 2;  // a blizzard
  if (W.bitter) need *= 2;
  int furs = imin(need / 2, imax(0, (int)T.pelts) / 3);
  int burn = need - furs;
  int used = imin(burn, imax(0, (int)T.wood));
  T.wood -= used;
  T.pelts -= T.pelts / (16 * SEASON_SCALE);  // furs wear out (over the whole winter, as before)
  int shortfall = burn - used;
  int was = T.cold;
  T.cold = (uint8_t)imin(255, shortfall);
  if (!shortfall) return;
  if (!was) chronicle(k, T.cx, T.cy, "%s runs out of firewood", T.name);
  int pCold = shortfall * 1000 / imax(1, need);
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    Villager& v = W.v[i];
    if (!v.alive || v.tribe != k || v.state == S_MIGRATE || !chance(pCold)) continue;
    if (v.cold < 255) v.cold++;
    v.health = v.health > 6 ? v.health - 6 : 1;
    int sick = 40 + v.cold * 30 + (v.ageDays < YEARS(6) || v.ageDays > YEARS(50) ? 40 : 0);
    if (hasPers(v, PT_HARDY)) sick /= 2;
    if (hasPers(v, PT_SICKLY)) sick = sick * 3 / 2;
    if (chance(sick)) {
      infect(v);
      if (!T.outbreak) { T.outbreak = 1; chronicle(k, v.x, v.y, "Cold sickness spreads in %s", T.name); }
    }
  }
}

// ---- water and entertainment: what a growing town must provide (and pay for) to stay healthy and content
static void cityMetrics(int k) {
  const Tribe& T = W.t[k];
  // clean water: a stream serves a hamlet, each well and tower so many more; an aqueduct serves a whole city
  int serve = 12 + countB(k, B_WELL) * 20 + countB(k, B_WATERTOWER) * 25;
  s_water[k] = tribeHas(k, B_AQUEDUCT) ? 100 : (uint8_t)imin(100, serve * 100 / imax(1, T.pop));
  // crowding: how packed the town is (people per 100 tiles of its ground), weighted by its size: a big, dense city
  // is the hardest to keep clean and healthy (0 until the first count)
  int perTile = townLand[k] ? T.pop * 100 / imax(20, (int)townLand[k]) : 0;
  s_dens[k] = (uint8_t)imin(255, perTile * T.pop / 40);
}
void cityMetricsAll() {
  initReach();
  for (int k = 0; k < MAX_TRIBES; k++) if (isTown(k)) cityMetrics(k);
  refreshHolders();
  refreshOrders();
}
static void cityLifeDaily(int k) {
  Tribe& T = W.t[k];
  int pop = imax(1, T.pop);
  cityMetrics(k);
  // the venues: each serves so many people and pays its players every day; one the treasury can't pay stays dark
  struct Venue { uint8_t type, bit, cap, cheer, wage; };
  static const Venue V[] = {{B_DANCEHALL, VN_DANCE, 40, 6, 1}, {B_PIT, VN_PIT, 30, 5, 0}, {B_THEATRE, VN_THEATRE, 60, 8, 2},
                            {B_BROTHEL, VN_BROTHEL, 30, 5, 0}, {B_ARENA, VN_ARENA, 120, 12, 3}};
  int fun = 0, vice = 0;
  uint8_t open = 0;
  for (const Venue& v : V) {
    int n = countB(k, v.type);
    if (!n) continue;
    int wage = v.wage ? v.wage * n + T.pop / 15 : 0;  // bigger crowds, more players
    if (T.gold < wage) continue;
    T.gold -= wage;
    open |= v.bit;
    fun += v.cheer * imin(pop, n * v.cap) / pop;
  }
  if (open & VN_PIT) { vice += 3; T.gold = imin(60000, T.gold + 1 + T.pop / 30); }      // wagers: the house takes a cut
  if (open & VN_BROTHEL) {                                                                 // a tax on sin
    vice += 5;
    T.gold = imin(60000, T.gold + 1 + T.pop / 25);
    if (chance(300) && T.devotion) T.devotion--;
  }
  if (open & VN_THEATRE) { vice -= 4; T.knowledge = imin(60000, T.knowledge + 2); }
  // a fat treasury tempts the officials: a little of whatever the town doesn't need goes missing every day
  {
    int spare = (int)T.gold - (500 + T.pop * 10);
    if (spare > 0) T.gold -= (uint16_t)imax(1, spare * (2 + T.corruption / 2) / 2000);
  }
  s_fun[k] = (uint8_t)imin(30, fun);
  s_vice[k] = (int8_t)vice;
  s_venue[k] = open;
  // a compact town (the island has room for only so many buildings): wells the aqueduct has replaced are filled
  // in, and spare orchards cleared, one at a time
  if (chance(150)) {
    int drop = (tribeHas(k, B_AQUEDUCT) && countB(k, B_WELL) > 1) ? B_WELL
               : (countB(k, B_ORCHARD) > 3 ? B_ORCHARD : (countB(k, B_PASTURE) > 3 ? B_PASTURE : 0));
    int gone = -1;
    for (int i = 0; drop && i < MAX_BUILDINGS && gone < 0; i++)
      if (W.b[i].tribe == k && W.b[i].type == drop && W.b[i].progress >= 100 && !W.b[i].fire) gone = i;
    if (gone >= 0) {
      if (drop == B_PASTURE) {  // its sheep move to another of the town's pastures
        int to = -1;
        for (int i = 0; i < MAX_BUILDINGS && to < 0; i++)
          if (i != gone && W.b[i].tribe == k && W.b[i].type == B_PASTURE && W.b[i].progress >= 100) to = i;
        for (int a = 0; a < MAX_ANIMALS; a++)
          if (W.a[a].alive && W.a[a].type == A_SHEEP && W.a[a].home == gone + 1) W.a[a].home = to >= 0 ? to + 1 : 0;
      }
      removeBuilding(gone);
    }
  }
  // a bout in the pit goes wrong now and then
  if ((open & VN_PIT) && chance(25)) {
    for (int tries = 0; tries < 30; tries++) {
      int i = rndi(MAX_VILLAGERS);
      Villager& v = W.v[i];
      if (!v.alive || v.tribe != k || v.ageDays < ADULT_DAYS || v.job == J_ELDER || unavailable(v) ||
          !(hasPers(v, PT_BRAVE) || hasPers(v, PT_QUARREL) || hasPers(v, PT_STRONG) || hasPers(v, PT_RECKLESS)))
        continue;
      char nm[12]; villagerName(v, nm);
      if (chance(hasPers(v, PT_RECKLESS) ? 200 : 80)) {
        chronicle(k, v.x, v.y, "%s died in the fight pit", nm);
        killVillager(i, "the pit");
      } else {
        v.health = v.health > 30 ? v.health - 30 : 1;
        if (g_follow == i || rndi(3) == 0) chronicle(k, v.x, v.y, "%s was hurt in the fight pit", nm);
      }
      break;
    }
  }
}

// a celebration costs food and gold, more for a bigger town (decorations, musicians, a feast for everyone);
// a poor town makes do with a humble feast, or can't celebrate at all. Returns how well it went (0..2).
static int celebrate(int k, bool grand) {
  Tribe& T = W.t[k];
  int food = T.pop * (grand ? 3 : 2);
  int gold = (T.pop * (1 + T.era) / 4 + T.era * 4) * (grand ? 2 : 1);
  if (T.food < food + T.pop * 2) {  // nothing to spare
    T.happiness = (uint8_t)imax(0, T.happiness - 3);
    return 0;
  }
  T.food -= food;
  T.festival = 1;
  if (T.gold < gold) {  // bread and ale, no musicians
    T.happiness = (uint8_t)imin(100, T.happiness + 3);
    return 1;
  }
  T.gold -= gold;
  T.happiness = (uint8_t)imin(100, T.happiness + (grand ? 10 : 6));
  if (s_venue[k] & VN_ARENA) {  // and games at the arena
    T.gold = (uint16_t)imax(0, (int)T.gold - T.pop / 2);
    T.happiness = (uint8_t)imin(100, T.happiness + 5);
    chronicle(k, T.cx, T.cy, "Games at the arena of %s!", T.name);
  }
  if (tileOnScreen(T.cx, T.cy)) fxTile(FX_SPARKLE, T.cx, T.cy);
  return 2;
}

// ---- city life: crowding breeds filth and sickness; anonymity, misery and thieves breed crime
static void filthCrimeDaily(int k) {
  Tribe& T = W.t[k];
  int wells = countB(k, B_WELL), pastures = countB(k, B_PASTURE), homeless = imax(0, T.pop - T.housing);
  int f = (T.pop - 18) * 3 / 2 + (T.era >= 3 ? 8 : 0) + (T.era >= 4 ? 8 : 0) + pastures * 2 + homeless * 2 - wells * 5 -
          (tribeHas(k, B_BATHHOUSE) ? 30 : 0) + s_dens[k] / 4 + (100 - s_water[k]) / 5;  // packed streets, foul water
  if (hasTech(T, TC_SANITATION)) f = f * 3 / 5 - 5;
  if (tribeHas(k, B_AQUEDUCT)) f -= 8;  // running water washes the gutters
  if (tribeHas(k, B_SEWER)) f -= 20;    // and the sewers carry it all away
  T.filth = (uint8_t)iclamp(f, 0, 100);
  int thieves = 0, soldiers = 0, guards = 0;
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    const Villager& v = W.v[i];
    if (!v.alive || v.tribe != k || inCustody(v)) continue;  // the ones behind bars aren't stealing
    if (v.job == J_SOLDIER) soldiers++;
    if (v.job == J_GUARD) guards++;
    if (v.ageDays >= ADULT_DAYS && (hasPers(v, PT_GREEDY) || hasPers(v, PT_DEVIOUS) || hasPers(v, PT_SOCIOPATH)) &&
        !hasPers(v, PT_PRINCIPLED))
      thieves++;
  }
  T.soldiers = (uint8_t)imin(255, soldiers);
  int c = (T.pop - 24) + (60 - (int)T.happiness) / 3 + thieves * 2 - soldiers * 3 - guards * 5 -
          (hasTech(T, TC_LAW) ? 15 : 0) - (tribeHas(k, B_TEMPLE) ? 4 : 0) + (T.trait == TR_HOTHEAD ? 5 : 0) + T.corruption / 5 +
          (tribeHas(k, B_TAVERN) ? 4 : 0) + s_vice[k];
  int was = T.crime;
  T.crime = (uint8_t)iclamp(c, 0, 100);
  if (was < 50 && T.crime >= 50) milestone(k, T.cx, T.cy, "Crime grips the streets of %s", T.name);
}

// ---- fealty: vassals pay tribute and may rebel; small tribes seek a strong, friendly lord
static void feudalDaily(int k) {
  Tribe& T = W.t[k];
  if (T.liege) {
    int l = T.liege - 1;
    Tribe& L = W.t[l];
    if (!L.alive || l == k) { T.liege = 0; return; }
    int tf = imin(T.food - T.pop * 6, 1 + T.pop / 6);
    if (tf > 0) { T.food -= tf; L.food = imin(30000, L.food + tf); }
    if (T.wood > 60) { T.wood -= 2; L.wood = imin(30000, L.wood + 2); }
    int d = (L.trait == TR_HOTHEAD ? -1 : 0) + (L.trait == TR_HEALER || L.trait == TR_PIOUS || L.trait == TR_TRADER ? 1 : 0) +
            (W.crown == l + 1 ? 1 : 0) - (T.famine ? 2 : 0) - (L.infamy >= 50 ? 1 : 0);  // a crooked lord shames his vassals
    if (d) relAdd(k, l, d);
    bool weak = L.pop < T.pop;
    if ((W.rel[k][l] < -30 || weak) && chance(weak ? 60 : 120)) {
      relAdd(k, l, -30);
      freeVassal(k, "%s breaks free of %s");
    }
    return;
  }
  if ((T.era >= 3 && T.pop >= 30) || vassalCount(k)) return;  // proud cities and lords don't kneel freely
  for (int l = 0; l < MAX_TRIBES; l++) {
    if (!canTakeVassal(l, k, false) || W.rel[k][l] < 40) continue;
    int p = 15 + (T.threat < 6 ? 25 : 0) + (T.famine ? 20 : 0) + (W.crown == l + 1 ? 20 : 0);
    if (chance(p)) { makeVassal(k, l, false); return; }
  }
}

// =====================================================================================  law & outlaws
static int bandCount() { int n = 0; for (int k = 0; k < MAX_TRIBES; k++) n += isBand(k); return n; }

static int fightStrength(const Villager& v) {
  int s = 10 + v.health / 10;
  switch (v.job) {
    case J_SOLDIER: case J_GUARD: s += 7; break;
    case J_MONK: if (warriorMonk(v)) s += 6; break;
    case J_BANDIT: s += 5; break;
    case J_HUNTER: case J_JAILOR: s += 3; break;
    default: break;
  }
  if (isBand(v.tribe)) s += imin(v.notoriety, 12) / 2;  // a bandit's gear
  else if (v.job == J_SOLDIER || v.job == J_GUARD) {
    if (hasTech(W.t[v.tribe], TC_TACTICS)) s += 3;
    if (v.tribe < MAX_TRIBES && W.t[v.tribe].iron > 0) s += 3;  // iron blades and mail
  }
  if (hasPers(v, PT_STRONG)) s += 4;
  if (hasPers(v, PT_BRAVE)) s += 3;
  if (hasPers(v, PT_RECKLESS) || hasPers(v, PT_QUARREL) || hasPers(v, PT_SOCIOPATH)) s += 2;
  if (hasPers(v, PT_HARDY) || hasPers(v, PT_CALCULATED)) s += 1;
  if (hasPers(v, PT_SICKLY)) s -= 3;
  if (hasPers(v, PT_LAZY)) s -= 2;
  if (hasPers(v, PT_NURTURING) || hasPers(v, PT_EMPATHIC)) s -= 1;
  if (v.ageDays < ADULT_DAYS) s -= 8;
  else if (v.ageDays > YEARS(50)) s -= 4;
  return imax(1, s);
}
static bool fight(const Villager& a, const Villager& b) { return fightStrength(a) + rndi(14) >= fightStrength(b) + rndi(14); }

// rich, well-born or well-armed: the people justice treats gently
static bool highStatus(const Villager& v) {
  int i = (int)(&v - W.v);
  const Tribe& T = W.t[v.tribe];
  if (T.leader == i + 1 || (T.leader && W.v[T.leader - 1].partner == i + 1)) return true;
  return v.purse >= 60 || v.job == J_SOLDIER || v.job == J_GUARD || v.job == J_TRADER ||
         (v.edu >= EDU_EDUCATED && v.ageDays >= ADULT_DAYS);
}
static const Villager* ruler(int k) {
  const Tribe& T = W.t[k];
  return T.leader && W.v[T.leader - 1].alive ? &W.v[T.leader - 1] : nullptr;
}
static void unlinkPartner(Villager& v) {
  if (!v.partner) return;
  Villager& p = W.v[v.partner - 1];
  if (p.partner == (int)(&v - W.v) + 1) p.partner = 0;
  v.partner = 0;
}

// ---- cells
static int jailOf(int k) {  // our dungeon if we have one, else our jail
  int j = -1;
  for (int i = 0; i < MAX_BUILDINGS; i++) {
    const Building& b = W.b[i];
    if (b.tribe != k || !bUsable(b)) continue;
    if (b.type == B_DUNGEON) return i;
    if (b.type == B_JAIL) j = i;
  }
  return j;
}
static void countCells(int k) {
  Tribe& T = W.t[k];
  T.cells = (uint8_t)imin(255, countB(k, B_JAIL) * JAIL_CELLS + countB(k, B_DUNGEON) * DUNGEON_CELLS);
  int n = 0;
  for (int i = 0; i < MAX_VILLAGERS; i++) n += W.v[i].alive && W.v[i].tribe == k && (W.v[i].flags & VF_JAILED);
  T.prisoners = (uint8_t)imin(255, n);
}
static int cellsFree(int k) { countCells(k); return (int)W.t[k].cells - W.t[k].prisoners; }

static bool imprison(int vi, int k, int days) {
  int jb = jailOf(k);
  if (jb < 0) return false;
  Villager& v = W.v[vi];
  releaseTarget(v);
  if (v.carryAmt) { deposit(W.t[v.tribe], v.carry, v.carryAmt); v.carryAmt = 0; }
  if (W.t[v.tribe].leader == vi + 1) W.t[v.tribe].leader = 0;  // a jailed ruler rules no more
  if (houseAlive(v.house - 1)) W.houses[v.house - 1].honor = (uint8_t)imax(0, W.houses[v.house - 1].honor - 4);  // a stain on the name
  v.tribe = k;
  v.flags = (v.flags | VF_JAILED | VF_HIDDEN) & ~VF_CAPTIVE;
  v.state = S_JAILED; v.home = jb + 1; v.job = J_NONE; v.task = 0; v.aux2 = 0;
  v.sentence = (uint8_t)imin(255, days); v.served = 0;
  v.x = v.nx = v.tx = W.b[jb].x; v.y = v.ny = v.ty = W.b[jb].y; v.sub = 0; v.pathLen = v.pathPos = 0;
  W.t[k].prisoners++;
  return true;
}

// out of a cell or a bandit camp; convicts held for another town, and ransomed captives, walk home
static void setFree(int vi) {
  Villager& v = W.v[vi];
  v.flags &= ~(VF_JAILED | VF_CAPTIVE | VF_HIDDEN);
  v.state = S_IDLE; v.home = 0; v.task = 0; v.sentence = 0; v.served = 0;
  v.job = v.ageDays >= ELDER_DAYS ? J_ELDER : (v.ageDays < APPRENTICE_DAYS ? J_CHILD : J_GATHER);
  int home = v.tribe;
  if (v.aux2 && v.aux2 - 1 < MAX_TRIBES && isTown(v.aux2 - 1)) home = v.aux2 - 1;
  v.aux2 = 0;
  v.tribe = home;
  if (isTown(home) && goTo(v, W.t[home].cx, W.t[home].cy)) { v.state = S_MIGRATE; v.stuck = 0; }
}

static void startEscort(int ei, int ti) {
  Villager& e = W.v[ei];
  releaseTarget(e);
  if (e.carryAmt) { deposit(W.t[e.tribe], e.carry, e.carryAmt); e.carryAmt = 0; }
  e.aux2 = e.job; e.aux = ti; e.state = S_ESCORT; e.stuck = 0; e.task = 0;
  e.flags &= ~VF_HIDDEN;
  goTo(e, W.v[ti].x, W.v[ti].y);
}
static int escortsFor(int k, int ti, int want) {
  int n = 0;
  for (int i = 0; i < MAX_VILLAGERS && n < want; i++) {
    const Villager& e = W.v[i];
    if (!e.alive || e.tribe != k || (e.job != J_SOLDIER && e.job != J_GUARD) || unavailable(e) || (e.flags & VF_SICK)) continue;
    startEscort(i, ti);
    n++;
  }
  return n;
}

// ---- outlaw bands
static bool hideoutSite(int x, int y) {
  if (x < 3 || y < 3 || x >= MAP_W - 3 || y >= MAP_H - 3) return false;
  const Tile& t = tileAt(x, y);
  uint8_t tt = t.t & TF_MASK;
  if (t.bld || owner(x, y) || !(tt == T_FOREST || tt == T_HILL || tt == T_GRASS) || holySiteAt(x, y) >= 0) return false;
  for (int k = 0; k < MAX_TRIBES; k++)
    if (W.t[k].alive && cheb(x, y, W.t[k].cx, W.t[k].cy) < 16) return false;
  int cover = 0;  // forest to hide in, or rock to hole up in (caves)
  for (int d = 0; d < 8; d++) {
    uint8_t n = terr(x + DX[d], y + DY[d]);
    cover += n == T_FOREST ? 1 : (n == T_MOUNTAIN ? 2 : 0);
  }
  return cover >= 4;
}
static int findHideoutSite() {
  for (int tries = 0; tries < 800; tries++) {
    int i = rndi(MAP_N);
    if (hideoutSite(i % MAP_W, i / MAP_W)) return i;
  }
  return -1;
}
static bool caveCamp(int k) {  // a camp under the mountains (bears) rather than in the forest (wolves)
  for (int d = 0; d < 8; d++) if (terr(W.t[k].cx + DX[d], W.t[k].cy + DY[d]) == T_MOUNTAIN) return true;
  return false;
}

static int foundBand() {
  int k = -1;
  if (bandCount() >= MAX_BANDS) return -1;
  for (int i = 0; i < MAX_TRIBES; i++) if (!W.t[i].alive) { k = i; break; }
  if (k < 0) return -1;
  int site = findHideoutSite();
  if (site < 0) return -1;
  Tribe& T = W.t[k];
  memset(&T, 0, sizeof(T));
  T.alive = 1; T.outlaw = 1; T.settled = 1; T.parent = 255;
  T.color = 7 + (bandCount() & 1);
  T.cx = site % MAP_W; T.cy = site / MAP_W;
  T.founded = (uint16_t)curDay(); T.happiness = 50; T.aptitude = 80; T.researching = 255;
  T.deity = rndi(DE_COUNT); T.threat = 255; T.banditHits = 255; T.food = 20;
  makeBandName((uint16_t)rnd(), T.name);
  for (int i = 0; i < MAX_TRIBES; i++) W.rel[k][i] = W.rel[i][k] = i == k ? 0 : -100;
  int b = placeBuilding(B_HIDEOUT, k, T.cx, T.cy, true);
  T.centerB = b >= 0 ? b + 1 : 0;
  chronicle(k, T.cx, T.cy, "Outlaws band together: the %s", T.name);
  sfx(SFX_TRIBE);
  return k;
}

static void joinBand(int vi, int band) {
  Villager& v = W.v[vi];
  releaseTarget(v);
  if (W.t[v.tribe].leader == vi + 1) W.t[v.tribe].leader = 0;
  unlinkPartner(v);
  v.carryAmt = 0;
  v.flags &= ~(VF_JAILED | VF_CAPTIVE | VF_HIDDEN | VF_STRANGER);
  v.tribe = band; v.home = 0; v.aux2 = 0; v.task = 0; v.sentence = 0; v.served = 0;
  v.job = v.ageDays < APPRENTICE_DAYS ? J_CHILD : J_BANDIT;
  if (goTo(v, W.t[band].cx, W.t[band].cy)) { v.state = S_MIGRATE; v.stuck = 0; } else v.state = S_IDLE;
}

// ---- a gang's name: most new outlaws flock to the most feared band; the ambitious look for a weak one to take
// over, or start their own
static bool ambitious(const Villager& v) {
  return hasPers(v, PT_CHARMING) || hasPers(v, PT_SOCIOPATH) || hasPers(v, PT_RESTLESS);
}
static int chooseBand(const Villager& v, bool mayFound) {
  bool amb = ambitious(v);
  int me = fightStrength(v), best = -1, bs = -100000;
  for (int k = 0; k < MAX_TRIBES; k++) {
    if (!isBand(k) || W.t[k].pop >= 30) continue;
    const Tribe& B = W.t[k];
    int d = cheb(v.x, v.y, B.cx, B.cy), s;
    if (amb) {
      const Villager* L = ruler(k);
      s = (L && me + 4 < fightStrength(*L) ? 0 : 60) - B.infamy - B.pop * 2 - d / 4;  // a captain they could topple
    } else s = B.infamy * 2 + B.pop - d / 4;
    if (s > bs) { bs = s; best = k; }
  }
  if (mayFound && amb && (best < 0 || bs < 30) && bandCount() < MAX_BANDS && chance(500)) {
    int nb = foundBand();  // no gang worth taking over: start their own
    if (nb >= 0) return nb;
  }
  if (best < 0 && mayFound) best = foundBand();
  return best;
}

// numbers, kit, deeds (failed ones too) and a captain to fear
static void gangInfamy(int k) {
  Tribe& T = W.t[k];
  int n = 0, gear = 0;
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    const Villager& v = W.v[i];
    if (!v.alive || v.tribe != k || v.ageDays < ADULT_DAYS || inCustody(v)) continue;
    n++; gear += imin(v.notoriety, 12);
  }
  const Villager* L = ruler(k);
  int target = n * 4 + (n ? gear * 4 / n : 0) + imin((int)T.trades * 2, 30) + (L ? fightStrength(*L) / 2 + imin(L->notoriety, 10) : 0);
  int was = T.infamy;
  T.infamy = (uint8_t)((T.infamy * 7 + iclamp(target, 0, 100) + 4) / 8);
  if (was < 50 && T.infamy >= 50) chronicle(k, T.cx, T.cy, "The %s are feared island-wide", T.name);
  if (T.trades && chance(30)) T.trades--;  // old deeds fade from memory
}

// how hard a town looks to an outlaw: swords, towers, walls, and a name for law and order (or for bent guards)
static int deterrence(int p) {
  const Tribe& P = W.t[p];
  int arms = P.soldiers + jobCount(p, J_GUARD);
  int d = arms * 3 + countB(p, B_TOWER) * 4 + (hasTech(P, TC_FORTIFY) ? 8 : 0);
  if (P.infamy < 25 && arms) d += (25 - P.infamy) / 2;
  if (countB(p, B_TAVERN)) d -= 2;  // full cellars and loose talk
  return d - P.infamy / 5;
}
static int gangPower(int k) {
  int raiders = 0, gear = 0;
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    const Villager& b = W.v[i];
    if (!b.alive || b.tribe != k || b.job != J_BANDIT) continue;
    raiders++; gear += imin(b.notoriety, 12);
  }
  return raiders * 3 + gear / 3 + W.t[k].infamy / 5 + (W.t[k].trait == TR_HOTHEAD ? 3 : 0);
}

// a feared gang sends word to a town: pay, or else. (band.liege = the town that pays, band.exodusCd = days left;
// band.project = a town that refused, now marked for a visit)
static void demandTribute(int k) {
  Tribe& B = W.t[k];
  int pow = gangPower(k), tgt = -1, ts = -1000;
  for (int p = 0; p < MAX_TRIBES; p++) {
    if (!isTown(p) || !W.t[p].settled || W.t[p].gold < 10) continue;
    int s = pow - deterrence(p) - cheb(B.cx, B.cy, W.t[p].cx, W.t[p].cy) / 4;
    if (s > ts) { ts = s; tgt = p; }
  }
  if (tgt < 0 || pow * 2 < deterrence(tgt)) return;  // they'd only laugh
  Tribe& P = W.t[tgt];
  int fee = 10 + B.infamy / 2;
  const Villager* L = ruler(tgt);
  int will = 300 + (B.infamy - 35) * 10 + (pow - deterrence(tgt)) * 15 + (P.trait == TR_TRADER ? 100 : 0) -
             (P.trait == TR_HOTHEAD ? 300 : 0);
  if (L) {
    if (hasPers(*L, PT_BRAVE) || hasPers(*L, PT_QUARREL) || hasPers(*L, PT_RECKLESS)) will -= 400;
    if (hasPers(*L, PT_PRINCIPLED)) will -= 300;
    if (hasPers(*L, PT_GREEDY)) will -= 100;
    if (hasPers(*L, PT_PESSIMIST) || hasPers(*L, PT_PATIENT) || hasPers(*L, PT_CALCULATED)) will += 150;
  }
  if (P.gold >= fee && chance(will)) {
    P.gold -= fee; B.gold = imin(60000, B.gold + fee);
    B.liege = tgt + 1; B.exodusCd = DAYS_PER_YEAR;
    P.corruption = (uint8_t)imin(100, P.corruption + 3);
    chronicle(tgt, P.cx, P.cy, "%s pays off the %s", P.name, B.name);
  } else {
    B.project = tgt + 1; B.raidCd = 0;
    P.banditHits = 0;  // they know trouble is coming
    chronicle(tgt, P.cx, P.cy, "%s defies the %s", P.name, B.name);
  }
}

// cast out: off to the outlaws, or away over the sea
static void banish(int vi, const char* why) {
  Villager& v = W.v[vi];
  (void)why;
  int best = chooseBand(v, true);
  if (best >= 0) { joinBand(vi, best); return; }
  if (W.t[v.tribe].leader == vi + 1) W.t[v.tribe].leader = 0;
  unlinkPartner(v);
  releaseTarget(v);
  v.alive = 0;  // they take a boat and are never seen again
  if (g_follow == vi) uiOnVillagerDied(vi);
}

// the band moves camp, everyone hauling a share of the stash (and the captives dragged along)
static void relocateBand(int k, const char* why) {
  Tribe& T = W.t[k];
  int site = findHideoutSite();
  if (site < 0) return;
  if (T.centerB && W.b[T.centerB - 1].type == B_HIDEOUT && W.b[T.centerB - 1].tribe == k) removeBuilding(T.centerB - 1);
  T.cx = site % MAP_W; T.cy = site / MAP_W;
  int b = placeBuilding(B_HIDEOUT, k, T.cx, T.cy, true);
  T.centerB = b >= 0 ? b + 1 : 0;
  T.threat = 255;
  int n = 0;
  for (int i = 0; i < MAX_VILLAGERS; i++) n += W.v[i].alive && W.v[i].tribe == k && !inCustody(W.v[i]);
  int share = imax(0, (int)T.food) / imax(1, n);
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    Villager& v = W.v[i];
    if (!v.alive) continue;
    bool captive = (v.flags & VF_CAPTIVE) && v.aux == k;
    if ((v.tribe != k && !captive) || v.state == S_RAID_GO || v.state == S_AMBUSH) continue;
    releaseTarget(v);
    v.flags &= ~VF_HIDDEN;
    if (captive) v.home = T.centerB;
    else if (share > 0) { int load = imin(share, 30); v.carry = R_FOOD; v.carryAmt = load; T.food -= load; }
    if (goTo(v, T.cx, T.cy)) { v.state = S_MIGRATE; v.stuck = 0; }
    else if (captive) { v.state = S_JAILED; v.flags |= VF_HIDDEN; }
    else v.state = S_IDLE;
  }
  if (b >= 0) chronicle(k, T.cx, T.cy, why, T.name);  // (no room for a camp when the building table is full: they just move)
}

static void takeCaptive(int vi, int band) {
  Villager& v = W.v[vi];
  releaseTarget(v);
  v.carryAmt = 0;
  v.flags = (v.flags | VF_CAPTIVE) & ~(VF_HIDDEN | VF_JAILED);
  v.aux = band; v.aux2 = 0; v.job = J_NONE; v.task = 0;
  v.sentence = 10;  // days until the ransom is due
  v.served = 0;
  v.home = W.t[band].centerB;
  if (goTo(v, W.t[band].cx, W.t[band].cy)) { v.state = S_MIGRATE; v.stuck = 0; }
  else { v.state = S_JAILED; v.flags |= VF_HIDDEN; }
}

// a bandit has caught up with a traveller
static void resolveAmbush(int bi) {
  Villager& b = W.v[bi];
  int band = b.tribe;
  int ti = b.aux % MAX_VILLAGERS;
  Villager& t = W.v[ti];
  int town = (t.flags & VF_JAILED) && t.aux2 ? t.aux2 - 1 : t.tribe;
  char bn[12], tn[12];
  villagerName(b, bn); villagerName(t, tn);
  if (tileOnScreen(t.x, t.y)) fxTile(FX_DUST, t.x, t.y);
  // the escort steps in first
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    Villager& e = W.v[i];
    if (!e.alive || e.state != S_ESCORT || e.aux != ti || cheb(e.x, e.y, b.x, b.y) > 4) continue;
    if (fight(e, b)) {
      char en[12]; villagerName(e, en);
      if (chance(600)) { chronicle(e.tribe, b.x, b.y, "%s cut down a bandit", en); killVillager(bi, "an ambush"); }
      else { b.state = S_IDLE; b.health = b.health > 30 ? b.health - 30 : 1; }
      return;
    }
    int dmg = 25 + rndi(50);
    if (e.health <= dmg) killVillager(i, "an ambush"); else e.health -= dmg;
  }
  if (isTown(town)) { W.t[town].banditHits = 0; W.t[town].threat = 0; }
  Tribe& B = W.t[band];
  if (t.flags & VF_JAILED) {  // a prisoner transport: the convict is freed and joins the band
    chronicle(band, t.x, t.y, "The %s freed a prisoner", B.name);
    joinBand(ti, band);
  } else {
    int loot = t.carryAmt;
    uint8_t what = t.carry ? t.carry : R_FOOD;
    int coin = t.purse / 2;
    t.purse -= coin; t.carryAmt = 0;
    B.gold = imin(60000, B.gold + coin);
    b.carry = what; b.carryAmt = (uint8_t)imin(255, loot);
    if (highStatus(t) && (B.trait == TR_TRADER || chance(450))) {
      takeCaptive(ti, band);
      if (B.trades < 60000) B.trades += 2;
      chronicle(band, t.x, t.y, "%s seized by the %s", tn, B.name);
    } else if ((hasPers(t, PT_BRAVE) || hasPers(t, PT_STRONG)) && chance(500)) {
      if (fight(t, b)) { chronicle(t.tribe, t.x, t.y, "%s fought off a bandit", tn); killVillager(bi, "an ambush"); return; }
      chronicle(band, t.x, t.y, "Bandits killed %s of %s", tn, W.t[t.tribe].name);
      killVillager(ti, "bandits");
    } else {
      if (t.state == S_PILGRIM) chronicle(band, t.x, t.y, "Bandits rob pilgrims of %s", W.t[t.tribe].name);
      else chronicle(band, t.x, t.y, loot ? "%s's caravan robbed by bandits" : "%s robbed by bandits", loot ? W.t[t.tribe].name : tn);
      if (t.state == S_TRADE_GO) { t.state = S_TRADE_BACK; goTo(t, W.t[t.tribe].cx, W.t[t.tribe].cy); }
    }
  }
  b.state = S_RAID_BACK; b.task = 0; b.aux2 = J_BANDIT;
  if (!goTo(b, B.cx, B.cy)) { deposit(B, b.carry, b.carryAmt); b.carryAmt = 0; b.state = S_IDLE; }
}

// soldiers storm an outlaw camp: fight whoever is there, then seize the stash (minus what sticks to their fingers)
static void sackHideout(int si) {
  Villager& s = W.v[si];
  int band = s.aux, town = s.tribe;
  Tribe& B = W.t[band];
  Tribe& T = W.t[town];
  char sn[12]; villagerName(s, sn);
  if (cheb(s.x, s.y, B.cx, B.cy) > 3) {  // the camp has moved on: nothing here but cold ashes
    s.state = S_RAID_BACK;
    if (!goTo(s, T.cx, T.cy)) { s.job = s.aux2 ? s.aux2 : J_GATHER; s.state = S_IDLE; }
    return;
  }
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    Villager& d = W.v[i];
    if (!d.alive || d.tribe != band || inCustody(d) || d.ageDays < ADULT_DAYS || cheb(d.x, d.y, B.cx, B.cy) > 4) continue;
    d.flags &= ~VF_HIDDEN;
    if (d.state == S_SLEEP) d.state = S_IDLE;
    if (fight(s, d)) {
      char dn[12]; villagerName(d, dn);
      if (B.leader == i + 1) {  // the captain falls: glory, and a bounty if the island had put one on their head
        chronicle(town, B.cx, B.cy, "%s slew Captain %s!", sn, dn);
        B.infamy = B.infamy > 30 ? B.infamy - 30 : 0;
        T.happiness = (uint8_t)imin(100, T.happiness + 10);
        s.purse = (uint8_t)imin(255, s.purse + 20);
        if (W.hunted == band + 1) {
          int pot = 0;
          for (int p = 0; p < MAX_TRIBES; p++)
            if (isTown(p) && p != town) { int g = imin((int)W.t[p].gold, 15); W.t[p].gold -= g; pot += g; relAdd(p, town, 10); }
          T.gold = imin(60000, T.gold + pot);
          W.hunted = 0;
          milestone(town, T.cx, T.cy, "%s claims the bounty: %d gold", T.name, pot);
        }
        killVillager(i, "a raid");
        continue;
      }
      if (cellsFree(town) > 0 && chance(350)) {  // taken alive, to face the town's justice
        imprison(i, town, 32 + rndi(32));  // (in days, as before the seasons grew longer)
        chronicle(town, B.cx, B.cy, "Bandit %s is jailed in %s", dn, T.name);
      } else killVillager(i, "a raid");
      continue;
    }
    int dmg = 30 + rndi(50);
    if (s.health <= dmg) { chronicle(town, B.cx, B.cy, "%s fell storming the %s", sn, B.name); killVillager(si, "a raid"); return; }
    s.health -= dmg;
    s.state = S_RAID_BACK;
    if (!goTo(s, T.cx, T.cy)) { s.job = s.aux2 ? s.aux2 : J_GATHER; s.state = S_IDLE; }
    return;
  }
  bool camp = B.centerB && W.b[B.centerB - 1].type == B_HIDEOUT;
  if (camp || B.food > 0 || B.gold) {
    const Villager* L = ruler(town);
    int skim = T.corruption / 2 + (L && compat(s, *L) < 0 ? 15 : 0) +
               (hasPers(s, PT_GREEDY) || hasPers(s, PT_DEVIOUS) ? 15 : 0) - (hasPers(s, PT_PRINCIPLED) ? 25 : 0);
    skim = iclamp(skim, 0, 80);
    int food = imax(0, (int)B.food), gold = B.gold, pelts = imax(0, (int)B.pelts);
    B.food = 0; B.gold = 0; B.pelts = 0;
    T.food = imin(30000, T.food + food * (100 - skim) / 100);
    T.gold = imin(60000, T.gold + gold * (100 - skim) / 100);
    T.pelts = imin(30000, T.pelts + pelts * (100 - skim) / 100);
    s.purse = (uint8_t)imin(255, s.purse + gold * skim / 100 + food * skim / 400);
    chronicle(town, B.cx, B.cy, "%s sacked the %s camp", T.name, B.name);
    if (B.infamy >= 40) {  // glory for whoever brought down a feared gang
      chronicle(town, T.cx, T.cy, "%s wins glory over the %s", T.name, B.name);
      T.happiness = (uint8_t)imin(100, T.happiness + 10);
      T.devotion = (uint8_t)imin(100, T.devotion + 5);
      if (T.leader) W.v[T.leader - 1].purse = (uint8_t)imin(255, W.v[T.leader - 1].purse + 10);
    }
    B.infamy = B.infamy > 20 ? B.infamy - 20 : 0;  // a gang whose camp was burnt is less feared
    if (B.trades < 60000) B.trades++;           // ...but the tale still spreads
    if (skim >= 25 && rndi(2)) chronicle(town, B.cx, B.cy, "Some of the loot never arrived");
    for (int i = 0; i < MAX_VILLAGERS; i++)  // the captives go home
      if (W.v[i].alive && (W.v[i].flags & VF_CAPTIVE) && W.v[i].aux == band) {
        char cn[12]; villagerName(W.v[i], cn);
        chronicle(W.v[i].tribe, B.cx, B.cy, "%s rescued from the %s", cn, B.name);
        setFree(i);
      }
    if (camp) { ruinBuilding(B.centerB - 1); B.centerB = 0; }
    B.threat = 0;
    T.banditHits = 255;
    s.carry = R_FOOD; s.carryAmt = (uint8_t)imin(30, food / 4);
  }
  s.state = S_RAID_BACK;
  if (!goTo(s, T.cx, T.cy)) { deposit(T, s.carry, s.carryAmt); s.carryAmt = 0; s.job = s.aux2 ? s.aux2 : J_GATHER; s.state = S_IDLE; }
}

// ---- justice
enum { PUN_WHIP, PUN_SHORT, PUN_LONG, PUN_BANISH, PUN_DEATH };

static void execute(int vi, const char* what) {
  Villager& v = W.v[vi];
  int k = v.tribe;
  Tribe& T = W.t[k];
  char nm[12]; villagerName(v, nm);
  const Villager* L = ruler(k);
  const char* how = T.trait == TR_HOTHEAD || (L && hasPers(*L, PT_SOCIOPATH)) ? "beheaded" : "hanged";
  chronicle(k, T.cx, T.cy, "%s %s for %s", nm, how, what);
  if (tileOnScreen(T.cx, T.cy)) fxTile(FX_SKULL, T.cx, T.cy);
  killVillager(vi, "execution");
  T.crime = T.crime > 5 ? T.crime - 5 : 0;  // a grim deterrent
}

// a full jail can pay a neighbour with room to hold its convict; the prisoner is marched there under guard
static bool transferPrisoner(int vi, int from, int days) {
  Tribe& F = W.t[from];
  int best = -1, bs = -1000;
  for (int h = 0; h < MAX_TRIBES; h++) {
    if (h == from || !isTown(h) || cellsFree(h) < 2) continue;
    int r = W.rel[from][h];
    if (r < 0 && !sameRealm(from, h)) continue;
    int s = r - cheb(F.cx, F.cy, W.t[h].cx, W.t[h].cy);
    if (s > bs) { bs = s; best = h; }
  }
  if (best < 0) return false;
  int fee = 8 + days / 3;
  if (F.gold >= fee) F.gold -= fee;
  else if (F.food >= fee * 3 + F.pop * 2) F.food -= fee * 3;
  else return false;
  Tribe& H = W.t[best];
  H.gold = imin(60000, H.gold + fee);
  relAdd(from, best, 2);
  Villager& v = W.v[vi];
  if (!imprison(vi, best, days)) return false;
  // set off from the town square in chains
  v.flags &= ~VF_HIDDEN; v.aux2 = from + 1;
  v.x = v.nx = F.cx; v.y = v.ny = F.cy;
  const Building& jb = W.b[v.home - 1];
  if (goTo(v, jb.x, jb.y)) { v.state = S_MIGRATE; v.stuck = 0; }
  else { v.state = S_JAILED; v.flags |= VF_HIDDEN; v.x = v.nx = jb.x; v.y = v.ny = jb.y; }
  if (v.state == S_MIGRATE) escortsFor(from, vi, bandCount() ? 2 : 1);
  char nm[12]; villagerName(v, nm);
  chronicle(from, F.cx, F.cy, "%s sent to %s's jail", nm, H.name);
  return true;
}

static void whip(int vi, const char* what) {
  Villager& v = W.v[vi];
  char nm[12]; villagerName(v, nm);
  chronicle(v.tribe, v.x, v.y, "%s flogged for %s", nm, what);
  v.health = v.health > 20 ? v.health - 15 : 5;
}

static void sentence(int vi, int pun, int days, const char* what) {
  Villager& v = W.v[vi];
  int k = v.tribe;
  char nm[12]; villagerName(v, nm);
  switch (pun) {
    case PUN_WHIP: whip(vi, what); break;
    case PUN_SHORT:
    case PUN_LONG:
      if (cellsFree(k) > 0 && imprison(vi, k, days)) {
        if (pun == PUN_SHORT) chronicle(k, v.x, v.y, "%s jailed %d days for %s", nm, days, what);
        else chronicle(k, v.x, v.y, "%s jailed %d seasons for %s", nm, (days + DAYS_PER_SEASON / 2) / DAYS_PER_SEASON, what);
      } else if (transferPrisoner(vi, k, days)) {
      } else if (pun == PUN_SHORT) whip(vi, what);
      else { chronicle(k, v.x, v.y, "%s banished for %s", nm, what); banish(vi, what); }
      break;
    case PUN_BANISH: chronicle(k, v.x, v.y, "%s banished for %s", nm, what); banish(vi, what); break;
    case PUN_DEATH: execute(vi, what); break;
  }
}

// the champion: the town's best sword (or anyone game, for a fee)
static int champion(int k, int ex1, int ex2, bool armsOnly) {
  int best = -1, bs = -1;
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    const Villager& c = W.v[i];
    if (!c.alive || c.tribe != k || i == ex1 || i == ex2 || c.ageDays < ADULT_DAYS || unavailable(c) || (c.flags & VF_SICK)) continue;
    if (armsOnly ? (c.job != J_SOLDIER && c.job != J_GUARD)
                 : !(hasPers(c, PT_BRAVE) || hasPers(c, PT_GREEDY) || hasPers(c, PT_RECKLESS) || hasPers(c, PT_QUARREL) ||
                     hasPers(c, PT_STRONG)))
      continue;
    int s = fightStrength(c);
    if (s > bs) { bs = s; best = i; }
  }
  return best;
}
static void toArena(int vi, int x, int y) {
  Villager& v = W.v[vi];
  releaseTarget(v);
  v.flags &= ~VF_HIDDEN;
  v.state = S_DUEL; v.task = 0; v.stuck = 0; v.carryAmt = 0;
  if (!goTo(v, x, y)) { v.tx = v.x; v.ty = v.y; v.pathLen = v.pathPos = 0; }
}
static bool scheduleDuel(int vi) {
  Villager& v = W.v[vi];
  int k = v.tribe;
  Tribe& T = W.t[k];
  int champ = champion(k, vi, -1, true);
  if (champ < 0 && T.gold >= 15) {  // the town pays someone to fight for it
    champ = champion(k, vi, -1, false);
    if (champ >= 0) { T.gold -= 15; W.v[champ].purse = (uint8_t)imin(255, W.v[champ].purse + 15); }
  }
  if (champ < 0) return false;
  int fighter = vi;
  if (v.purse >= 40) {  // a rich convict hires a better sword
    int h = champion(k, vi, champ, false);
    if (h >= 0 && fightStrength(W.v[h]) > fightStrength(v)) {
      v.purse -= 40; W.v[h].purse = (uint8_t)imin(255, W.v[h].purse + 40);
      fighter = h;
    }
  }
  T.duelA = fighter + 1; T.duelB = champ + 1; T.duelFor = vi + 1; T.duelTimer = 8;
  toArena(fighter, T.cx - 1, T.cy + 1);
  toArena(champ, T.cx + 1, T.cy + 1);
  if (fighter != vi) toArena(vi, T.cx, T.cy + 2);
  char nm[12]; villagerName(v, nm);
  chronicle(k, T.cx, T.cy, "%s demands trial by combat!", nm);
  return true;
}

static void endDuel(Tribe& T) {
  uint16_t ids[3] = {T.duelA, T.duelB, T.duelFor};
  T.duelA = T.duelB = T.duelFor = 0;
  for (uint16_t id : ids)
    if (id && W.v[id - 1].alive && W.v[id - 1].state == S_DUEL) W.v[id - 1].state = S_IDLE;
}

// every half hour: is it time? Then steel decides
static void duelTick(int k) {
  Tribe& T = W.t[k];
  if (!T.duelA || !T.alive) return;
  int ai = T.duelA - 1, bi2 = T.duelB - 1, ci = T.duelFor - 1;
  Villager& A = W.v[ai];
  Villager& B = W.v[bi2];
  Villager& C = W.v[ci];
  if (!C.alive) { endDuel(T); return; }
  bool aWins;
  if (!A.alive || !B.alive) aWins = A.alive;  // someone vanished: the one still standing wins
  else {
    if (T.duelTimer) { T.duelTimer--; return; }
    aWins = fight(A, B);
    int win = aWins ? ai : bi2, lose = aWins ? bi2 : ai;
    char wn[12], ln[12]; villagerName(W.v[win], wn); villagerName(W.v[lose], ln);
    chronicle(k, T.cx, T.cy, "%s slew %s in a duel", wn, ln);
    if (tileOnScreen(T.cx, T.cy)) { fxTile(FX_DUST, T.cx, T.cy + 1); fxTile(FX_SKULL, T.cx, T.cy + 1); }
    Villager& Wn = W.v[win];
    Wn.health = Wn.health > 35 ? Wn.health - 10 - rndi(25) : Wn.health;
    endDuel(T);
    killVillager(lose, "trial by combat");
    if (!C.alive) return;
  }
  endDuel(T);
  char cn[12]; villagerName(C, cn);
  if (aWins) chronicle(k, T.cx, T.cy, "%s goes free: the gods have judged", cn);
  else execute(ci, "their crimes");
}

static void judge(int vi, int sev, const char* what) {
  Villager& v = W.v[vi];
  int k = v.tribe;
  Tribe& T = W.t[k];
  const Villager* L = ruler(k);
  if (L == &v) return;  // the ruler is above the law (for now)
  char nm[12]; villagerName(v, nm);
  bool noble = highStatus(v);
  // how hard the law falls: the crime, the record, the offender's standing, and the ruler's temper
  // (a long record weighs heavily: the fourth or fifth conviction for theft means banishment)
  int score = sev * 2 + imin(v.notoriety * 3 / 2, 9) - (noble ? 2 : 0) + (T.trait == TR_HOTHEAD ? 2 : 0);
  if (L) {
    if (hasPers(*L, PT_SOCIOPATH) || hasPers(*L, PT_IMPATIENT) || hasPers(*L, PT_QUARREL)) score += 2;
    if (hasPers(*L, PT_EMPATHIC) || hasPers(*L, PT_NURTURING) || hasPers(*L, PT_PATIENT)) score -= 2;
  }
  int pun = score <= 3 ? PUN_SHORT : (score <= 6 ? PUN_LONG : (score <= 9 ? PUN_BANISH : PUN_DEATH));
  if (sev <= 1 && pun > PUN_BANISH) pun = PUN_BANISH;  // no gallows for a stolen loaf
  if (pun == PUN_DEATH && L && (hasPers(*L, PT_EMPATHIC) || hasPers(*L, PT_NURTURING) || hasPers(*L, PT_PIOUS)) && rndi(2))
    pun = cellsFree(k) > 0 ? PUN_LONG : PUN_BANISH;
  int days = pun == PUN_SHORT ? 4 + rndi(5) : (pun == PUN_LONG ? imin(80, 16 + (score - 5) * 10 + rndi(16)) : 0);
  // the rich buy pardons from a corruptible ruler...
  int cost = (pun + 1) * 12 + days / 2;
  if (L && !hasPers(*L, PT_PRINCIPLED) && v.purse >= cost) {
    int p = T.corruption * 8 + (hasPers(*L, PT_GREEDY) || hasPers(*L, PT_DEVIOUS) || hasPers(*L, PT_SLY) ? 300 : 0);
    if (chance(p)) {
      v.purse -= cost;
      Villager& R = W.v[T.leader - 1];
      R.purse = (uint8_t)imin(255, R.purse + cost / 2);
      T.gold = imin(60000, T.gold + cost / 2);
      T.corruption = (uint8_t)imin(100, T.corruption + 5);
      chronicle(k, v.x, v.y, "%s bought a pardon for %s", nm, what);
      return;
    }
  }
  // ...or pay some poor soul to take the blame
  if ((pun == PUN_LONG || pun == PUN_BANISH) && v.purse >= 40) {
    for (int n = 0; n < 40; n++) {
      int i = rndi(MAX_VILLAGERS);
      Villager& s = W.v[i];
      if (!s.alive || s.tribe != k || i == vi || unavailable(s) || s.ageDays < ADULT_DAYS || s.purse >= 10 || T.leader == i + 1)
        continue;
      bool willing = (hasPers(s, PT_GREEDY) || hasPers(s, PT_PESSIMIST) || hasPers(s, PT_RECKLESS) || s.hunger > 40 ||
                      compat(s, v) >= 3) && !hasPers(s, PT_PRINCIPLED);
      if (!willing || !chance(500)) break;
      v.purse -= 40; s.purse += 30;
      T.corruption = (uint8_t)imin(100, T.corruption + 3);
      if (v.notoriety) v.notoriety--;
      if (s.notoriety < 255) s.notoriety++;
      char sn[12]; villagerName(s, sn);
      chronicle(k, v.x, v.y, "%s took the blame for %s", sn, nm);
      sentence(i, pun, days, what);
      return;
    }
  }
  // the well-born and the bold may demand trial by combat
  if ((pun == PUN_DEATH || (pun == PUN_BANISH && noble)) && (noble || hasPers(v, PT_BRAVE)) && !T.duelA && chance(700) &&
      scheduleDuel(vi))
    return;
  sentence(vi, pun, days, what);
}

// a crime is committed: is the culprit caught?
static bool crimeCommitted(int vi, int sev, const char* what) {
  Villager& v = W.v[vi];
  int k = v.tribe;
  if (!v.alive || !isTown(k) || inCustody(v) || v.state == S_DUEL) return false;
  Tribe& T = W.t[k];
  // dense towns hide criminals; guards, soldiers and the law catch them; corruption looks away
  int guards = jobCount(k, J_GUARD), need = imax(1, T.pop / 12);
  int p = 450 - T.pop * 4 + sev * 90 + T.soldiers * 10 + (hasTech(T, TC_LAW) ? 120 : 0) - T.corruption * 3;
  if (guards) p += p * 30 * imin(guards, need) / need / 100;  // guards: +30% when fully staffed
  if (hasPers(v, PT_SLY) || hasPers(v, PT_CALCULATED)) p -= 80;
  if (hasPers(v, PT_RECKLESS)) p += 60;
  if (!chance(iclamp(p, 40, 950))) return false;
  if (v.notoriety < 255) v.notoriety++;
  judge(vi, sev, what);
  return true;
}

// ---- captivity: sentences run down; prisons kill the weak in time; some escape; captives wait on a ransom
static void ransomDay(int ci) {
  Villager& c = W.v[ci];
  int band = c.aux;
  if (!isBand(band)) { setFree(ci); return; }  // the band is gone
  int town = c.tribe;
  if (!isTown(town)) { joinBand(ci, band); return; }  // no one left to pay
  Tribe& T = W.t[town];
  Tribe& B = W.t[band];
  char nm[12]; villagerName(c, nm);
  if (rndi(10000) < 30 + c.served * 6) {  // a bandit camp is rough lodging
    chronicle(band, B.cx, B.cy, "%s died in the %s camp", nm, B.name);
    killVillager(ci, "bandits");
    return;
  }
  bool family = T.leader && W.v[T.leader - 1].partner == ci + 1;
  // a feared gang asks more, and is more readily paid
  int price = 20 + (highStatus(c) ? 30 : 0) + (family ? 60 : 0) + B.infamy / 2;
  const Villager* L = ruler(town);
  int will = 250 + (highStatus(c) ? 200 : 0) + (family ? 500 : 0) + (T.trait == TR_TRADER || T.trait == TR_HEALER ? 150 : 0) -
             (T.trait == TR_HOTHEAD ? 350 : 0) + B.infamy * 4;
  if (L) {
    will += compat(*L, c) * 50;
    if (hasPers(*L, PT_PRINCIPLED)) will -= 200;  // no deals with outlaws
    if (hasPers(*L, PT_GREEDY)) will -= 150;
    if (hasPers(*L, PT_EMPATHIC) || hasPers(*L, PT_NURTURING)) will += 200;
  }
  bool canPay = c.purse + T.gold >= price || T.food >= price * 3 + T.pop * 2;
  if (canPay && chance(will)) {
    int fromPurse = imin((int)c.purse, price), rest = price - fromPurse;
    c.purse -= fromPurse;
    B.gold = imin(60000, B.gold + fromPurse);
    if (rest) {
      if (T.gold >= rest) { T.gold -= rest; B.gold = imin(60000, B.gold + rest); }
      else { T.food -= rest * 3; B.food = imin(30000, B.food + rest * 3); }
    }
    chronicle(town, T.cx, T.cy, "%s ransomed for %d gold", nm, price);
    setFree(ci);
    return;
  }
  if (T.trait == TR_HOTHEAD || (L && hasPers(*L, PT_BRAVE))) T.banditHits = 0;  // they'll come with swords instead
  if (c.sentence) { c.sentence--; return; }
  // no ransom: it ends badly, or not
  const Villager* cap = ruler(band);
  bool cruel = cap && (hasPers(*cap, PT_SOCIOPATH) || hasPers(*cap, PT_QUARREL));
  int r = rndi(100);
  if (cruel || r < 50) { chronicle(band, B.cx, B.cy, "Unransomed, %s was killed", nm); killVillager(ci, "bandits"); }
  else if (r < 75) { chronicle(band, B.cx, B.cy, "The %s let %s go", B.name, nm); setFree(ci); }
  else { chronicle(band, B.cx, B.cy, "%s joined the %s", nm, B.name); joinBand(ci, band); }
}

static void custodyDaily() {
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    Villager& v = W.v[i];
    if (!v.alive || !inCustody(v) || v.state != S_JAILED) continue;
    if (v.served < 255) v.served++;
    if (v.flags & VF_CAPTIVE) { ransomDay(i); continue; }
    int k = v.tribe;
    Tribe& T = W.t[k];
    char nm[12]; villagerName(v, nm);
    const Building* jb = v.home ? &W.b[v.home - 1] : nullptr;
    if (!jb || !bUsable(*jb) || jb->tribe != k || (jb->type != B_JAIL && jb->type != B_DUNGEON)) {
      int nj = jailOf(k);  // the jail is gone (burnt, ruined): move them, or they slip away
      if (nj < 0) {
        chronicle(k, v.x, v.y, "%s escaped the ruined jail", nm);
        if (v.notoriety < 255) v.notoriety++;
        banish(i, "escape");
        continue;
      }
      v.home = nj + 1;
      jb = &W.b[nj];
    }
    bool dungeon = jb->type == B_DUNGEON;
    // death behind bars (knives, fever, hunger): unlikely at first, likelier every season;
    // only the meanest and toughest last for years, and the dungeon is crueller still
    int p = dungeon ? 20 + v.served * 5 : 10 + v.served * 5 / 2;  // per 10,000 a day
    int m = 100;
    static const uint8_t toughT[] = {PT_STRONG, PT_HARDY, PT_BRAVE, PT_QUARREL, PT_SOCIOPATH};
    static const uint8_t softT[] = {PT_SICKLY, PT_NURTURING, PT_EMPATHIC};
    for (uint8_t t : toughT) if (hasPers(v, t)) m = m * 3 / 5;
    for (uint8_t t : softT) if (hasPers(v, t)) m = m * 3 / 2;
    if (v.ageDays < ADULT_DAYS || v.ageDays > YEARS(50)) m *= 2;
    if (T.famine) m *= 2;
    if (T.prisoners > T.cells) m = m * 3 / 2;
    int need = countB(k, B_JAIL) + countB(k, B_DUNGEON) * 3;
    bool shortStaffed = jobCount(k, J_JAILOR) < need;
    if (shortStaffed) m = m * 13 / 10;
    if (rndi(10000) < p * m / 100) {
      static const char* const how[] = {"%s was knifed in jail", "%s died of jail fever", "%s starved in a cell"};
      chronicle(k, v.x, v.y, how[rndi(3)], nm);
      killVillager(i, "prison");
      continue;
    }
    int esc = (shortStaffed ? 25 : 6) / (dungeon ? 3 : 1);
    if (hasPers(v, PT_SLY) || hasPers(v, PT_RECKLESS) || hasPers(v, PT_BRAVE)) esc *= 2;
    if (chance(esc)) {
      chronicle(k, v.x, v.y, "%s broke out of jail in %s", nm, T.name);
      if (v.notoriety < 255) v.notoriety++;
      int cell = v.home;
      banish(i, "escape");
      // cellmates may follow them out through the hole in the wall
      int band = v.alive ? v.tribe : -1, more = 0;
      for (int j = 0; j < MAX_VILLAGERS && band >= 0 && isBand(band); j++) {
        Villager& o = W.v[j];
        if (!o.alive || !(o.flags & VF_JAILED) || o.state != S_JAILED || o.home != cell || !chance(450)) continue;
        if (o.notoriety < 255) o.notoriety++;
        joinBand(j, band);
        more++;
      }
      if (more) chronicle(k, v.x, v.y, "%d more prisoners fled with them", more);
      continue;
    }
    if (v.sentence) v.sentence--;
    if (!v.sentence) {
      if (v.served >= 32 || g_follow == i)
        chronicle(k, v.x, v.y, "%s walks free after %d seasons", nm, (v.served + DAYS_PER_SEASON / 2) / DAYS_PER_SEASON);
      setFree(i);
    }
  }
}

// ---- the bands' own days
static void bearAttack(Animal& a, int vi) {
  Villager& v = W.v[vi];
  Tribe& T = W.t[v.tribe];
  char nm[12]; villagerName(v, nm);
  bool tough = v.job == J_SOLDIER || v.job == J_HUNTER || v.job == J_BANDIT || hasPers(v, PT_STRONG) || hasPers(v, PT_BRAVE);
  bool armed = v.job == J_SOLDIER || v.job == J_HUNTER || v.job == J_GUARD || v.job == J_BANDIT;
  bool grown = v.ageDays >= ADULT_DAYS;
  if (tileOnScreen(v.x, v.y)) fxTile(FX_DUST, v.x, v.y);
  // a bear is as strong as four wolves: one person alone almost never kills it, and only the tough can drive it off
  if (grown && tough && armed && chance(hasTech(T, TC_WEAPONRY) ? 150 : 100)) {
    a.alive = 0;
    T.food = imin(30000, T.food + 10); T.pelts += 2;
    chronicle(v.tribe, v.x, v.y, "%s killed a bear", nm);
    if (houseAlive(v.house - 1)) W.houses[v.house - 1].honor = (uint8_t)imin(250, W.houses[v.house - 1].honor + 6);
    return;
  }
  if (grown && tough && chance(250)) {  // stood their ground, bloodied: the bear lumbers off
    v.health = v.health > 15 ? v.health - 15 : 1;
    chronicle(v.tribe, v.x, v.y, "%s drove off a bear", nm);
    animalStep(a, a.x - v.x, a.y - v.y);
    a.timer = 255;
    return;
  }
  int dmg = 40 + rndi(60) + (grown ? 0 : 20);
  a.timer = 150;
  if (v.health <= dmg) { chronicle(v.tribe, v.x, v.y, "A bear killed %s of %s", nm, T.name); killVillager(vi, "a bear"); return; }
  v.health -= dmg;
  chronicle(v.tribe, v.x, v.y, "%s was mauled by a bear", nm);
  if (v.state == S_SLEEP) { v.state = S_IDLE; v.flags &= ~VF_HIDDEN; }
}

static void bandLeader(int k) {
  Tribe& T = W.t[k];
  if (T.leader) {
    const Villager& L = W.v[T.leader - 1];
    if (!L.alive || L.tribe != k || inCustody(L)) T.leader = 0;
  }
  // in hard times someone may knife the captain; an ambitious one who fancies their chances won't wait for hard times
  bool hard = T.famine || T.happiness < 30;
  if (T.leader && chance(hard ? 120 : 40)) {
    int li = T.leader - 1, c = -1, cs = -1, capS = fightStrength(W.v[li]);
    for (int i = 0; i < MAX_VILLAGERS; i++) {
      const Villager& v = W.v[i];
      if (!v.alive || v.tribe != k || i == li || v.ageDays < ADULT_DAYS || unavailable(v)) continue;
      if (!hard && !(ambitious(v) && fightStrength(v) + 2 >= capS)) continue;
      int s = fightStrength(v) + (hasPers(v, PT_SOCIOPATH) || hasPers(v, PT_QUARREL) ? 5 : 0) + (ambitious(v) ? 4 : 0);
      if (s > cs) { cs = s; c = i; }
    }
    if (c >= 0) {
      char a[12], b[12]; villagerName(W.v[c], a); villagerName(W.v[li], b);
      if (fight(W.v[c], W.v[li])) {
        chronicle(k, T.cx, T.cy, "%s knifed %s to lead", a, b);
        killVillager(li, "a fight");
        T.leader = 0;
      } else if (chance(500)) {
        chronicle(k, T.cx, T.cy, "%s put down %s's mutiny", b, a);
        killVillager(c, "a fight");
      }
    }
  }
  if (T.leader) return;
  int best = -1, bs = -1;
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    const Villager& v = W.v[i];
    if (!v.alive || v.tribe != k || v.ageDays < ADULT_DAYS || inCustody(v)) continue;
    int s = fightStrength(v) + imin(v.notoriety, 10) + (hasPers(v, PT_CHARMING) ? 6 : 0) + (hasPers(v, PT_SOCIOPATH) ? 4 : 0) + rndi(8);
    if (s > bs) { bs = s; best = i; }
  }
  if (best < 0) return;
  T.leader = best + 1;
  const Villager& L = W.v[best];
  T.trait = hasPers(L, PT_SLY) || hasPers(L, PT_GREEDY) || hasPers(L, PT_CHARMING) || hasPers(L, PT_CALCULATED) ? TR_TRADER : TR_HOTHEAD;
  char nm[12]; villagerName(L, nm);
  chronicle(k, L.x, L.y, "%s is Captain of the %s", nm, T.name);
}

// the captain's favourites get the raiding, the best gear and the first share of food; the rest forage or guard the loot
static void assignBandJobs(int k) {
  Tribe& T = W.t[k];
  static int16_t m[MAX_VILLAGERS], fav[MAX_VILLAGERS];
  const Villager* L = ruler(k);
  int n = 0;
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    const Villager& v = W.v[i];
    if (!v.alive || v.tribe != k || inCustody(v) || v.ageDays < APPRENTICE_DAYS || unavailable(v)) continue;
    int f = fightStrength(v) + (L ? compat(v, *L) * 3 : 0) + (L == &v ? 100 : 0);
    int j = n++;
    while (j > 0 && fav[j - 1] < f) { m[j] = m[j - 1]; fav[j] = fav[j - 1]; j--; }
    m[j] = i; fav[j] = f;
  }
  if (!n) return;
  // a small gang all ride out together; a big one keeps a lookout and foragers at camp
  int raiders = n >= 6 ? n * 2 / 5 : imax(1, (n + 1) / 2), guards = n >= 5 ? 1 : 0;
  bool game = nearestAnimal(T.cx, T.cy, 20) >= 0;
  for (int r = 0; r < n; r++) {
    Villager& v = W.v[m[r]];
    int job = r < raiders ? J_BANDIT : (r < raiders + guards ? J_GUARD : (game && (r & 1) ? J_HUNTER : J_GATHER));
    if (v.job == job) continue;
    if (v.state == S_TOWORK || v.state == S_WORK) { releaseTarget(v); v.state = S_IDLE; v.pathLen = v.pathPos = 0; }
    v.job = job;
  }
  // gear for a favourite, paid from the loot (a bandit's notoriety doubles as their kit)
  for (int r = 0; r < raiders && T.gold >= 8; r++) {
    Villager& v = W.v[m[r]];
    if (v.notoriety < 12) { v.notoriety++; T.gold -= 8; break; }
  }
}

// a few times a day: is there a caravan or a prisoner transport worth taking?
static void banditTick(int k) {
  Tribe& T = W.t[k];
  if (T.raidCd || isNight()) return;
  int best = -1, bs = 0;
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    const Villager& t = W.v[i];
    if (!t.alive || !isTown(t.tribe) || (t.flags & (VF_HIDDEN | VF_CAPTIVE))) continue;
    if (T.liege == t.tribe + 1) continue;  // they've paid to be left alone
    bool transport = t.state == S_MIGRATE && (t.flags & VF_JAILED);
    bool caravan = (t.state == S_TRADE_GO || t.state == S_TRADE_BACK) && t.carryAmt;
    bool pilgrim = t.state == S_PILGRIM && t.task != 1 && t.purse >= 8;
    if (!transport && !caravan && !pilgrim) continue;
    int d = cheb(t.x, t.y, T.cx, T.cy);
    if (d > 30) continue;
    // a guarded wagon is a hard nut: only a big band tries it
    int guards = 0;
    for (int e = 0; e < MAX_VILLAGERS; e++) guards += W.v[e].alive && W.v[e].state == S_ESCORT && W.v[e].aux == i;
    int raiders = 0;
    for (int b = 0; b < MAX_VILLAGERS; b++) raiders += W.v[b].alive && W.v[b].tribe == k && W.v[b].job == J_BANDIT;
    if (guards && raiders < guards * 2 + 2) continue;
    int s = (transport ? 60 : (pilgrim ? t.purse / 2 : t.carryAmt * goodValue(t.carry))) + (highStatus(t) ? 20 : 0) + 30 - d - guards * 15;
    if (s > bs) { bs = s; best = i; }
  }
  int sent = 0, want = 3;
  if (best >= 0 && chance(450)) {
    for (int i = 0; i < MAX_VILLAGERS && sent < want; i++) {
      Villager& b = W.v[i];
      if (!b.alive || b.tribe != k || b.job != J_BANDIT || unavailable(b) || b.state == S_SLEEP) continue;
      releaseTarget(b);
      b.aux = best; b.aux2 = J_BANDIT; b.state = S_AMBUSH; b.stuck = 0; b.task = 0;
      b.flags &= ~VF_HIDDEN;
      goTo(b, W.v[best].x, W.v[best].y);
      sent++;
    }
    if (sent) { T.raidCd = 1; if (T.trades < 60000) T.trades++; }  // every hold-up adds to the legend
    return;
  }
  // raid a town's outskirts. Bandits are cruel, not stupid: a well-guarded town with a name for law and order
  // scares them off, a crooked one invites them in, and only a big, well-armed (and famous) gang dares a hard one.
  int raiders = 0;
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    const Villager& b = W.v[i];
    raiders += b.alive && b.tribe == k && b.job == J_BANDIT && !unavailable(b);
  }
  int gang = gangPower(k);
  bool hungry = T.food < T.pop * 4;
  bool grudge = T.project && isTown(T.project - 1);  // a town that defied our demands
  if (raiders >= 2 && chance(hungry ? (T.food < T.pop ? 200 : 60) : (grudge ? 80 : 15))) {
    int tgt = -1, ts = -1000;
    for (int p = 0; p < MAX_TRIBES; p++) {
      const Tribe& P = W.t[p];
      if (!isTown(p) || !P.settled || P.food < 20 || T.liege == p + 1) continue;
      int deter = deterrence(p);
      int margin = gang - deter + (T.project == p + 1 ? 6 : 0);
      // a weaker gang may still chance it now and then, more so the closer the odds
      if (margin < 0 && (margin < -gang || !chance(150 + margin * 1000 / imax(1, deter)))) continue;
      int s = margin * 4 - cheb(T.cx, T.cy, P.cx, P.cy) + (int)P.food / 100 + (T.project == p + 1 ? 30 : 0);
      if (s > ts) { ts = s; tgt = p; }
    }
    if (tgt < 0) return;
    for (int i = 0; i < MAX_VILLAGERS && sent < want; i++) {
      Villager& b = W.v[i];
      if (!b.alive || b.tribe != k || b.job != J_BANDIT || unavailable(b) || b.state == S_SLEEP) continue;
      releaseTarget(b);
      b.aux = tgt; b.aux2 = J_BANDIT; b.task = 0; b.carryAmt = 0;
      b.flags &= ~VF_HIDDEN;
      if (goTo(b, W.t[tgt].cx, W.t[tgt].cy)) { b.state = S_RAID_GO; b.stuck = 0; sent++; }
    }
    if (sent) {
      T.raidCd = 3;
      if (T.trades < 60000) T.trades += 2;
      if (T.project == tgt + 1) T.project = 0;  // the grudge is settled
      chronicle(k, W.t[tgt].cx, W.t[tgt].cy, "The %s raid %s!", T.name, W.t[tgt].name);
    }
  }
}

static void outlawDaily(int k) {
  Tribe& T = W.t[k];
  if (T.pop == 0) {
    if (T.founded != curDay()) { milestone(k, T.cx, T.cy, "The %s are no more", T.name); tribeDies(k, true); }
    return;
  }
  T.festival = 0;
  if (T.threat < 255) T.threat++;
  if (T.raidCd) T.raidCd--;
  // a gang of one or two folds into a bigger band, or drifts away over the sea
  if (T.pop <= 2) {
    int other = -1;
    for (int b = 0; b < MAX_TRIBES; b++) if (b != k && isBand(b) && W.t[b].pop > T.pop) other = b;
    for (int i = 0; i < MAX_VILLAGERS; i++) {
      Villager& v = W.v[i];
      if (!v.alive || v.tribe != k || inCustody(v) || unavailable(v)) continue;
      char nm[12]; villagerName(v, nm);
      if (other >= 0 && chance(300)) { chronicle(other, v.x, v.y, "%s joined the %s", nm, W.t[other].name); joinBand(i, other); }
      else if (other < 0 && T.pop == 1 && chance(80)) {
        chronicle(k, v.x, v.y, "%s, last of the %s, sailed away", nm, T.name);
        releaseTarget(v); unlinkPartner(v); v.alive = 0;
        if (g_follow == i) uiOnVillagerDied(i);
      }
    }
  }
  // the camp is gone (burnt, sacked) or found out: move on
  bool camp = T.centerB && W.b[T.centerB - 1].type == B_HIDEOUT && W.b[T.centerB - 1].tribe == k;
  if (!camp && (T.centerB || chance(150))) relocateBand(k, "The %s make a new camp");  // (without a camp, look now and then)
  else if ((T.threat < 3 && chance(500)) || chance(8)) relocateBand(k, "The %s move their hideout");
  bandLeader(k);
  assignBandJobs(k);
  gangInfamy(k);
  // protection money: a paid-off town is left alone for a year; a feared gang sends new demands
  if (T.liege) {
    if (T.exodusCd) T.exodusCd--;
    if (!T.exodusCd || !isTown(T.liege - 1)) T.liege = 0;
  }
  if (T.project && !isTown(T.project - 1)) T.project = 0;
  if (!T.liege && T.infamy >= 35 && chance(150)) demandTribute(k);
  // lean times: the least favoured go without, tempers fray, some slip away
  if (T.food < T.pop) {
    T.happiness = T.happiness > 10 ? T.happiness - 10 : 0;
    if (chance(250)) {
      int a = -1, b = -1;
      for (int n = 0; n < 60 && b < 0; n++) {
        int i = rndi(MAX_VILLAGERS);
        const Villager& v = W.v[i];
        if (!v.alive || v.tribe != k || v.ageDays < ADULT_DAYS || inCustody(v)) continue;
        if (a < 0) a = i; else if (i != a) b = i;
      }
      if (b >= 0) {
        char an[12]; villagerName(W.v[a], an);
        chronicle(k, T.cx, T.cy, "The %s fight over scraps", T.name);
        int loser = fight(W.v[a], W.v[b]) ? b : a;
        if (chance(300)) killVillager(loser, "a fight"); else W.v[loser].health = W.v[loser].health > 30 ? W.v[loser].health - 25 : 5;
      }
    }
    if (chance(150) && T.pop > 2) {
      const Villager* L = ruler(k);
      int worst = -1, ws = 1000;
      for (int i = 0; i < MAX_VILLAGERS; i++) {
        const Villager& v = W.v[i];
        if (!v.alive || v.tribe != k || inCustody(v) || unavailable(v) || &v == L) continue;
        int f = L ? compat(v, *L) : 0;
        if (f < ws) { ws = f; worst = i; }
      }
      if (worst >= 0) {
        char nm[12]; villagerName(W.v[worst], nm);
        chronicle(k, T.cx, T.cy, "%s deserted the %s", nm, T.name);
        unlinkPartner(W.v[worst]);
        releaseTarget(W.v[worst]);
        W.v[worst].alive = 0;
        if (g_follow == worst) uiOnVillagerDied(worst);
      }
    }
  } else T.happiness = (uint8_t)imin(100, T.happiness + 3);
  // sleeping rough: caves have bears, forests have wolves
  if (caveCamp(k)) {
    for (int i = 0; i < MAX_ANIMALS && curSeason() != WINTER; i++) {  // (bears sleep through the winter)
      Animal& a = W.a[i];
      if (!a.alive || a.type != A_BEAR || cheb(a.x, a.y, T.cx, T.cy) > 6 || !chance(150)) continue;
      for (int n = 0; n < 40; n++) {
        int vi = rndi(MAX_VILLAGERS);
        if (W.v[vi].alive && W.v[vi].tribe == k && !inCustody(W.v[vi])) { bearAttack(a, vi); break; }
      }
      break;
    }
  } else if (wolvesNear(T.cx, T.cy, 10) && chance(120)) {
    int wi = nearestAnimal(T.cx, T.cy, 10, true);
    for (int n = 0; wi >= 0 && n < 40; n++) {
      int vi = rndi(MAX_VILLAGERS);
      if (W.v[vi].alive && W.v[vi].tribe == k && !inCustody(W.v[vi])) { wolfAttack(W.a[wi], vi); break; }
    }
  }
}

// a dying band of last survivors with no friends may take to the woods as outlaws
static bool turnOutlaw(int k, bool exodus) {
  if (bandCount() >= MAX_BANDS) return false;
  int site = findHideoutSite();
  if (site < 0) return false;
  Tribe& T = W.t[k];
  char old[14]; memcpy(old, T.name, sizeof(old));
  for (int i = 0; i < MAX_BUILDINGS; i++) if (W.b[i].type && W.b[i].tribe == k) ruinBuilding(i);
  for (int i = 0; i < MAP_N; i++) if ((W.tiles[i].meta & 7) == k + 1) W.tiles[i].meta &= ~7;
  W.reach[k] = W.reachCd[k] = 0;
  for (int i = 0; i < MAX_TRIBES; i++) if (W.t[i].liege == k + 1) W.t[i].liege = 0;
  if (W.crown == k + 1) W.crown = 0;
  T.outlaw = 1; T.settled = 1; T.liege = 0; T.project = 0; T.color = 7 + (bandCount() & 1); T.duelA = T.duelB = T.duelFor = 0;
  T.trades = 0; T.infamy = 0; T.exodusCd = 0; T.raidCd = 0;
  makeBandName((uint16_t)rnd(), T.name);
  for (int i = 0; i < MAX_TRIBES; i++) W.rel[k][i] = W.rel[i][k] = i == k ? 0 : -100;
  T.cx = site % MAP_W; T.cy = site / MAP_W;
  int b = placeBuilding(B_HIDEOUT, k, T.cx, T.cy, true);
  T.centerB = b >= 0 ? b + 1 : 0;
  T.threat = 255;
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    Villager& v = W.v[i];
    if (!v.alive || v.tribe != k) continue;
    if (inCustody(v)) { setFree(i); v.tribe = k; }
    releaseTarget(v);
    v.home = 0; v.flags &= ~VF_HIDDEN;
    if (v.job != J_CHILD && v.job != J_ELDER) v.job = J_BANDIT;
    if (goTo(v, T.cx, T.cy)) { v.state = S_MIGRATE; v.stuck = 0; } else v.state = S_IDLE;
  }
  if (exodus) chronicle(k, T.cx, T.cy, "The outcasts become the %s", T.name);
  else chronicle(k, T.cx, T.cy, "The last of %s turn outlaw", old);
  recomputeTerritory(false);
  return true;
}

// ---- a town's daily business with the law: corruption, the treasury, wages and the running costs of order
static void lawDaily(int k) {
  Tribe& T = W.t[k];
  countCells(k);
  if (T.banditHits < 255) T.banditHits++;
  const Villager* L = ruler(k);
  int c = 5 + T.era * 3 + T.crime / 4;
  if (L) {
    if (hasPers(*L, PT_GREEDY) || hasPers(*L, PT_DEVIOUS) || hasPers(*L, PT_SLY)) c += 30;
    if (hasPers(*L, PT_SOCIOPATH)) c += 15;
    if (hasPers(*L, PT_PRINCIPLED)) c -= 30;
    if (hasPers(*L, PT_EMPATHIC)) c -= 10;
  }
  T.corruption = (uint8_t)((T.corruption * 3 + iclamp(c, 0, 100)) / 4);
  // infamy: what the island says about the place. It drifts slowly (about two years to settle) toward the town's
  // crime, corruption, bandit troubles and overflowing jails, and mostly sticks to big towns and cities
  {
    int target = T.crime * 6 / 10 + T.corruption * 4 / 10 + (T.banditHits < 16 ? 12 : 0) + (T.prisoners > T.cells ? 10 : 0);
    target = target * (T.era >= 4 ? 4 : T.era) / 4;
    int was = T.infamy;
    int next = (T.infamy * 31 + iclamp(target, 0, 100) + 16) / 32;
    if (next == was && target > was) next++;  // creep, don't stall, on the way up
    T.infamy = (uint8_t)iclamp(next, 0, 100);
    if (was < 50 && T.infamy >= 50) chronicle(k, T.cx, T.cy, "%s is called a den of thieves", T.name);
    if (was >= 30 && T.infamy < 30) chronicle(k, T.cx, T.cy, "%s has cleaned up its streets", T.name);
  }
  T.gold = imin(60000, T.gold + T.pop / 10 + (tribeHas(k, B_MARKET) ? 2 : 0));  // a levy and market dues
  if (T.liege && T.gold > 10) { T.gold--; W.t[T.liege - 1].gold++; }
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    Villager& v = W.v[i];
    if (!v.alive || v.tribe != k || v.ageDays < ADULT_DAYS || inCustody(v)) continue;
    int add = 0;
    if (T.leader == i + 1) add = 3 + T.corruption / 25;  // the ruler's stipend (and skim)
    else if ((v.job == J_SOLDIER || v.job == J_GUARD || v.job == J_JAILOR) && T.gold && rndi(3) == 0) { T.gold--; add = 1; }
    else if (v.job >= J_DOCTOR && v.job <= J_SCHOLAR && rndi(2)) add = 1;
    v.purse = (uint8_t)imin(255, v.purse + add);
  }
  // garrisons eat; jails burn torches and need mending
  if (tribeHas(k, B_BARRACKS)) T.food -= imin((int)imax(0, T.food), (jobCount(k, J_SOLDIER) + 1) / 2);
  if (tribeHas(k, B_GUARDHOUSE)) T.food -= imin((int)imax(0, T.food), (jobCount(k, J_GUARD) + 1) / 2);
  int jails = countB(k, B_JAIL) + countB(k, B_DUNGEON);
  if (jails && T.wood > 0) T.wood -= imin((int)T.wood, jails);
  if (countB(k, B_DUNGEON) && T.stone > 0 && rndi(2)) T.stone--;
  // blades and mail need mending: a little iron every few days per handful of soldiers and guards
  int arms = jobCount(k, J_SOLDIER) + jobCount(k, J_GUARD);
  if (arms && T.iron > 0 && rndi(3) == 0) T.iron -= imin((int)T.iron, (arms + 3) / 4);
}

// a dying tribe with friends goes to live with them rather than fade away
static bool mergeCheck(int k) {
  Tribe& T = W.t[k];
  if (T.pop > 8 || !needsPeople(k)) return false;
  if (curDay() - T.founded < 2 * DAYS_PER_SEASON) return false;  // a new band gives it two seasons before giving up
  int h = findHost(k);
  if (h < 0) {
    // no friends to take them in: hard folk under a hard chief may take to the woods instead
    int rough = 0;
    for (int i = 0; i < MAX_VILLAGERS; i++) {
      const Villager& v = W.v[i];
      if (v.alive && v.tribe == k && (v.notoriety >= 2 || hasPers(v, PT_SOCIOPATH) || hasPers(v, PT_DEVIOUS))) rough++;
    }
    if (T.pop <= 6 && (T.trait == TR_HOTHEAD || rough * 3 >= T.pop) && chance(60)) return turnOutlaw(k, false);
    return false;
  }
  if (!chance(T.pop <= 3 ? 250 : 120)) return false;
  joinTribe(k, h);
  return true;
}

static void tribeDaily(int k) {
  Tribe& T = W.t[k];
  if (!T.alive) return;
  if (T.outlaw) { outlawDaily(k); return; }
  if (T.pop == 0) {
    if (T.founded != curDay()) tribeDies(k);  // a tribe founded today hasn't been counted yet
    return;
  }
  T.festival = 0;
  if (!T.settled) return;

  int season = curSeason();
  bool well = tribeHas(k, B_WELL), temple = tribeHas(k, B_TEMPLE), market = tribeHas(k, B_MARKET);
  bool store = tribeHas(k, B_STORE);

  // spoilage: stored food rots unless eaten or traded away: faster in summer, slower in the cold;
  // storehouses and preserving help, and whatever the granaries can't hold simply rots
  {
    int div = store ? 26 : 14;
    if (season == SUMMER) div = div * 2 / 3;
    if (season == WINTER) div *= 2;
    if (hasTech(T, TC_PRESERVATION)) div *= 2;
    if (T.food > 20) T.food -= T.food / div;
    int cap = T.pop * (25 + countB(k, B_GRANARY) * 10) + 60;  // granaries hold more
    if (T.food > cap) T.food -= (T.food - cap) / 5;
  }

  pairUp(k);
  // births: couples have children, if there is food and room
  if (T.food >= T.pop * 2 && T.pop < T.housing && T.pop < TRIBE_POP_CAP) {
    int born = 0;
    // too many mouths: wait for the children to grow up before having more
    int kids = 0;
    for (int i = 0; i < MAX_VILLAGERS; i++) kids += W.v[i].alive && W.v[i].tribe == k && W.v[i].job == J_CHILD;
    bool tooMany = kids * 2 > imax(2, T.adults) * 3;
    int off = rndi(MAX_VILLAGERS);
    for (int n = 0; n < MAX_VILLAGERS && born < 2 && !tooMany; n++) {
      int mi = (n + off) % MAX_VILLAGERS;
      const Villager& m = W.v[mi];
      if (!m.alive || m.tribe != k || !(m.flags & VF_FEMALE) || !m.partner || (m.flags & VF_SICK) || inCustody(m)) continue;
      if (m.ageDays < YEARS(16) || m.ageDays > YEARS(42) || m.state == S_MIGRATE) continue;
      const Villager& d = W.v[m.partner - 1];
      if (!d.alive || d.tribe != k) continue;
      if (T.pop + born >= T.housing) break;
      int c = compat(m, d);  // happy couples have more children
      // (odds per day, scaled so a couple has as many children per year as before the seasons grew longer)
      if (rndi(1000 * SEASON_SCALE) >= 55 + T.happiness / 2 + c * 8 + (tribeHas(k, B_HOSPITAL) && jobCount(k, J_SURGEON) ? 25 : 0) -
                                          T.infamy / 2 + ((s_venue[k] & VN_DANCE) ? 12 : 0) + (W.golden[k] ? 20 : 0))
        continue;
      int b = spawnVillager(k, m.x, m.y, 0);
      if (b < 0) break;
      rollTraits(W.v[b], &m, &d);
      newbornLineage(W.v[b], mi, m.partner - 1);
      W.v[b].state = S_SLEEP; W.v[b].flags |= VF_HIDDEN;
      born++; T.births++; W.totalBirths++;
      if (tileOnScreen(m.x, m.y)) { fxTile(FX_HEART, m.x, m.y); sfx(SFX_BIRTH); }
    }
    T.pop += born;
    if (T.pop > T.peakPop) {
      if (T.pop / 10 > T.peakPop / 10) chronicle(k, T.cx, T.cy, "%s now numbers %d souls", T.name, T.pop);
      T.peakPop = T.pop;
    }
  }

  // knowledge & happiness
  updateLeader(k);
  religionDaily(k);
  personalityDaily(k);
  {
    // knowledge: each tribe has its own aptitude (70..130 %), plus elders, the educated, buildings and luck
    if (T.aptitude < 50 || T.aptitude > 150) T.aptitude = 70 + rndi(61);
    int elders = 0, learned = 0;
    for (int i = 0; i < MAX_VILLAGERS; i++) {
      const Villager& v = W.v[i];
      if (!v.alive || v.tribe != k) continue;
      if (v.job == J_ELDER) elders++;
      if (v.job != J_CHILD && educated(v)) learned++;
    }
    // (scholars add their own work directly as they study)
    int gain = T.adults / 8 + rndi(T.adults / 8 + 2) + elders / 2 + learned / 5 + g_persKnow[k] / 4 + (temple ? 1 : 0) +
               (tribeHas(k, B_WORKSHOP) ? 1 : 0) + (market ? 1 : 0) + (tribeHas(k, B_SCHOOL) ? 2 : 0) +
               (tribeHas(k, B_LIBRARY) ? 3 : 0);
    int pct = T.aptitude + (T.trait == TR_SCHOLAR ? 25 : 0) + (hasTech(T, TC_ASTRONOMY) ? 25 : 0);
    gain = imax(1, gain * pct / 100);
    T.knowledge = imin(60000, T.knowledge + gain);
    researchStep(k, gain);
  }
  // the hard parts of life
  cityLifeDaily(k);
  lawDaily(k);
  filthCrimeDaily(k);
  upkeepDaily(k);
  firesDaily(k);
  winterDaily(k);
  feudalDaily(k);
  int cheer = larderDaily(k);
  if (T.threat < 255) T.threat++;
  int h = 55 + cheer;
  // a varied table makes for contented people; bread and water alone, not so much
  if (T.variety >= 4) h += 4;
  else if (T.variety <= 2 && T.pop >= 6) h -= 5;
  h -= T.filth / 8 + T.crime / 6;
  if (T.cold) h -= 10;
  if (W.crown == k + 1) h += 8;
  if (T.liege) h -= 3;  // tribute stings
  h -= T.infamy / 5;     // nobody likes living in a den of thieves
  h += T.food >= T.pop * 4 ? 10 : (T.food < T.pop ? -20 : 0);
  if (T.pop > T.housing) h -= 15;
  if (T.outbreak) h -= 15;
  if (T.famine) h -= 15;
  if (temple) h += 15;
  if (market) h += 5;
  if (well) h += 5;
  if (W.rainTicks && season == SUMMER) h += 3;
  h += g_persHappy[k];  // nurturing souls lift everyone's spirits
  // a big town is harder to keep content: crowds and noise, strangers, and people who expect more as it grows
  h -= imax(0, T.pop - 25) / 2 + T.era * 2;
  h -= (100 - s_water[k]) / 8;  // queueing at the well, or drinking from the ditch
  if (tribeHas(k, B_AQUEDUCT)) h += 4;
  h += s_fun[k];                // ...and what a good night out makes up for
  T.happiness = (uint8_t)iclamp((T.happiness * 2 + h) / 3, 0, 100);
  // a golden age: a great city that keeps its people healthy and content flourishes (and slips if it doesn't)
  {
    bool flourish = T.era >= 4 && T.pop >= 50 && T.happiness >= 85 && T.filth < 30 && T.crime < 15 && !T.famine;
    if (!W.golden[k] && flourish && chance(100)) {
      W.golden[k] = 1;
      milestone(k, T.cx, T.cy, "A golden age dawns in %s", T.name);
    } else if (W.golden[k] && (T.era < 4 || T.happiness < 70 || T.famine || T.crime >= 30)) {
      W.golden[k] = 0;
      milestone(k, T.cx, T.cy, "The golden age of %s fades", T.name);
    }
    if (W.golden[k]) {  // trade, learning and fame
      T.gold = imin(60000, T.gold + T.pop / 15);
      T.knowledge = imin(60000, T.knowledge + 2);
      researchStep(k, 4);
    }
  }

  if (W.truce[k]) W.truce[k]--;
  if (T.founded && curDay() - T.founded == DAYS_PER_YEAR && T.settled)
    milestone(k, T.cx, T.cy, "%s endures its first year", T.name);
  if (mergeCheck(k)) return;  // the tribe is gone: its people now live with friends
  assignJobs(k);
  chooseProject(k);
  checkEra(k);
  tradeDecision(k);
  raidDecision(k);

  // outbreak (filthy streets breed it)
  if (!T.outbreak) {
    // crowded, filthy streets and foul water breed it; sewers carry most of it away
    int p = 6 + (100 - s_water[k]) / 6 + (T.famine ? 10 : 0) + T.pop / 10 + s_dens[k] / 6 + (season == WINTER ? 6 : 0) -
            T.era - (T.trait == TR_HEALER ? 3 : 0) - (hasTech(T, TC_HERBALISM) ? 2 : 0) + T.filth / 4 + (T.cold ? 10 : 0) +
            ((s_venue[k] & VN_BROTHEL) ? 4 : 0);
    if (tribeHas(k, B_SEWER)) p = p * 2 / 5;
    if (T.pop >= 6 && chance(imax(1, p))) {
      for (int tries = 0; tries < 20; tries++) {
        Villager& v = W.v[rndi(MAX_VILLAGERS)];
        if (v.alive && v.tribe == k && !(v.flags & VF_IMMUNE)) {
          infect(v);
          T.outbreak = 1;
          // in a crowded city a fever can become a great plague: it spreads like wildfire
          if (s_dens[k] >= 30 && chance((s_dens[k] - 20) * 8)) {
            W.plague[k] = 1;
            milestone(k, v.x, v.y, "Plague sweeps through %s!", T.name);
          } else chronicle(k, v.x, v.y, "Sickness spreads in %s", T.name);
          sfx(SFX_PLAGUE);
          break;
        }
      }
    }
  } else {
    bool any = false;
    for (int i = 0; i < MAX_VILLAGERS; i++)
      if (W.v[i].alive && W.v[i].tribe == k && (W.v[i].flags & VF_SICK)) any = true;
    if (!any) {
      if (W.plague[k]) milestone(k, T.cx, T.cy, "The plague in %s ends (%d lost)", T.name, T.outbreak - 1);
      else if (T.outbreak > 1) chronicle(k, T.cx, T.cy, "The sickness in %s passes (%d lost)", T.name, T.outbreak - 1);
      else chronicle(k, T.cx, T.cy, "The sickness in %s passes", T.name);
      T.outbreak = 0;
      W.plague[k] = 0;
    }
  }

  // exodus
  if (T.exodusCd) T.exodusCd--;
  else if (T.pop >= 18) {
    bool unhappy = T.pop > T.housing || T.happiness < 40;
    int p = (unhappy ? 90 : (T.pop >= 32 ? 20 : 0)) + T.infamy;  // decent folk leave a lawless place
    if (T.trait == TR_HOTHEAD && p) p *= 2;  // a hard-headed chief drives people away
    if (p && chance(p)) startExodus(k, 3 + rndi(4));
  }

  // blight: a small chance each growing season (about one year in four); it spreads unless farmers burn it
  if (season != WINTER && T.farms >= 5 && rndi(1000 * SEASON_SCALE) < (hasTech(T, TC_ROTATION) ? 10 : 22)) {
    for (int tries = 0; tries < 60; tries++) {
      int x = T.cx + rndi(21) - 10, y = T.cy + rndi(21) - 10;
      if (inMap(x, y) && terr(x, y) == T_FARM && tileAt(x, y).res > 0 && tileAt(x, y).res < CROP_RIPE) {
        tileAt(x, y).res = CROP_BLIGHT;
        chronicle(k, x, y, "Blight strikes the fields of %s", T.name);
        break;
      }
    }
  }
}

// ---- coming of age: a child is born with one trait, and the second grows out of how and where they were raised.
// Everything they grew up around is weighed once, the three likeliest traits are kept (never the one they already
// have, nor its opposite), and chance picks among those. Hard times breed hard people, crime-ridden streets raise
// rogues, a scholar's household raises the curious - but never all of them.
void comeOfAge(Villager& c) {
  if (c.pers[0] >= PT_COUNT) { rollTraits(c, nullptr, nullptr); return; }
  int16_t s[PT_COUNT];
  for (int p = 0; p < PT_COUNT; p++) s[p] = rndi(5);  // and a little that nobody can account for
  auto add = [&](int p, int w) { s[p] += w; };
  const int k = c.tribe;
  const Tribe& T = W.t[k];
  if (T.outlaw) {  // raised in an outlaw camp
    add(PT_SLY, 8); add(PT_DEVIOUS, 7); add(PT_BRAVE, 5); add(PT_RECKLESS, 5); add(PT_HARDY, 5); add(PT_QUARREL, 4);
    add(PT_GREEDY, 3); add(PT_SOCIOPATH, 3); add(PT_RESTLESS, 3);
  } else {
    // resources: lean years harden people; plenty softens them
    int perHead = (imax(0, T.food) + imax(0, T.grain) + imax(0, T.veg) + imax(0, T.fruit)) / imax(1, T.pop);
    if (T.famine || perHead < 4 || c.hunger >= 50) {
      add(PT_HARDY, 7); add(PT_GREEDY, 5); add(PT_PESSIMIST, 5); add(PT_DILIGENT, 3); add(PT_SLY, 3); add(PT_PATIENT, 2);
    } else if (perHead >= 25) {
      add(PT_OPTIMIST, 5); add(PT_LAZY, 4); add(PT_CHARMING, 3); add(PT_NURTURING, 2);
    }
    if (T.variety >= 4) add(PT_STRONG, 3);
    else if (T.variety <= 2) add(PT_SICKLY, 2);
    if (c.health < 60) add(PT_SICKLY, 3);
    if (c.flags & VF_IMMUNE) add(PT_HARDY, 3);  // came through a fever
    if (c.cold) add(PT_HARDY, 3);
    // the mood of the town
    if (T.happiness >= 70) add(PT_OPTIMIST, (T.happiness - 60) / 8);
    else if (T.happiness < 45) { add(PT_PESSIMIST, (50 - T.happiness) / 6); add(PT_RESTLESS, 2); }
    // the streets: crime, corruption and squalor - or a safe, well-kept town
    add(PT_SLY, T.crime / 14); add(PT_DEVIOUS, T.crime / 16 + T.infamy / 25); add(PT_QUARREL, T.crime / 18);
    add(PT_RECKLESS, T.crime / 20); add(PT_SOCIOPATH, T.crime / 40); add(PT_GREEDY, T.corruption / 16);
    add(PT_PESSIMIST, T.filth / 25); add(PT_SICKLY, T.filth / 30);
    if (T.crime < 15 && (T.soldiers || jobCount(k, J_GUARD))) { add(PT_PRINCIPLED, 5); add(PT_CALCULATED, 2); add(PT_PATIENT, 2); }
    else if (T.crime >= 40) add(PT_PRINCIPLED, 3);  // some grow up hating what they saw
    if (T.threat < 24 || T.banditHits < 24) { add(PT_BRAVE, 4); add(PT_HARDY, 2); add(PT_PESSIMIST, 2); }
    // faith, town and country
    add(PT_PIOUS, T.devotion / 16);
    if (tribeHas(k, B_TAVERN)) { add(PT_CHARMING, 2); add(PT_QUARREL, 2); }
    if (T.pop >= 50) { add(PT_RESTLESS, 2); add(PT_IMPATIENT, 3); add(PT_SLY, 2); add(PT_GREEDY, 2); add(PT_CHARMING, 1); }  // city-bred
    else if (T.pop < 25) { add(PT_GREEN, 4); add(PT_PATIENT, 2); add(PT_NURTURING, 1); }                    // country-bred
    else add(PT_GREEN, 2);
    // mentors
    int edu = imin(c.edu, 60);  // schooling opens a mind, up to a point
    add(PT_CURIOUS, edu / 10); add(PT_CLEVER, edu / 10); add(PT_CALCULATED, edu / 20);
    if (jobCount(k, J_SCHOLAR)) add(PT_CURIOUS, 2);
    if (jobCount(k, J_PRIEST)) { add(PT_PIOUS, 2); add(PT_EMPATHIC, 1); }
    if (jobCount(k, J_DOCTOR)) add(PT_NURTURING, 2);
  }
  // role models: the grown-ups at home weigh most, then the ruler, then the friends they ran with
  const Villager* ruler = T.leader ? &W.v[T.leader - 1] : nullptr;
  int friends = 0, hhPurse = 0, hhN = 0, purse = 0, adults = 0;
  bool royal = false;
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    const Villager& o = W.v[i];
    if (!o.alive || &o == &c || o.tribe != k) continue;
    if (o.ageDays >= ADULT_DAYS) { purse += o.purse; adults++; }
    int w = 0;
    if (c.home && o.home == c.home && o.ageDays >= ADULT_DAYS + YEARS(4)) {  // parents and kin
      w = 5; hhPurse += o.purse; hhN++;
      if (&o == ruler) royal = true;
    }
    else if (&o == ruler) w = 3;
    else if (friends < 4 && o.ageDays + YEARS(3) >= c.ageDays && o.ageDays <= c.ageDays + YEARS(6) && cheb(o.x, o.y, c.x, c.y) <= 6) {
      w = 2; friends++;
    }
    for (int j = 0; j < 2 && w; j++) if (o.pers[j] < PT_COUNT) add(o.pers[j], w);
  }
  // standing: the ruler's children and the well-off grow up entitled; the poor in a rich town grow up hungry for more
  if (!T.outlaw) {
    int avg = adults ? purse / adults : 0, hh = hhN ? hhPurse / hhN : avg;
    if (royal) { add(PT_GREEDY, 3); add(PT_CHARMING, 3); add(PT_PRINCIPLED, 2); add(PT_LAZY, 2); add(PT_BRAVE, 2); }
    else if (hh >= 20 && hh >= avg * 2) { add(PT_GREEDY, 4); add(PT_LAZY, 3); add(PT_CHARMING, 2); add(PT_CALCULATED, 2); }
    else if (hh * 3 < avg || (hh < 3 && avg >= 10)) {
      add(PT_SLY, 3); add(PT_GREEDY, 2); add(PT_DILIGENT, 3); add(PT_RESTLESS, 2); add(PT_HARDY, 2);
      if (T.pop >= 50) { add(PT_DEVIOUS, 2); add(PT_QUARREL, 2); }  // nothing in a crowded city is as bitter as being poor in it
    }
  }
  // never the trait they have, nor its opposite; keep the three likeliest and let chance choose
  s[c.pers[0]] = -1000;
  if (persOpposite(c.pers[0]) >= 0) s[persOpposite(c.pers[0])] = -1000;
  int top[3] = {-1, -1, -1};
  for (int p = 0; p < PT_COUNT; p++) {
    if (s[p] <= -1000) continue;
    for (int r = 0; r < 3; r++)
      if (top[r] < 0 || s[p] > s[top[r]]) {
        for (int q = 2; q > r; q--) top[q] = top[q - 1];
        top[r] = p;
        break;
      }
  }
  c.pers[1] = (uint8_t)top[rndi(3)];
  if (royal) {  // the island takes note of what the ruler's child turns out to be
    char nm[16];
    villagerName(c, nm);
    chronicle(k, c.x, c.y, "Heir %s grows up %s", nm, persName(c.pers[1]));
  }
}

static void villagersDaily() {
  // feeding
  uint8_t wasFamine[MAX_TRIBES];
  for (int k = 0; k < MAX_TRIBES; k++) { wasFamine[k] = W.t[k].famine; W.t[k].famine = 0; }
  int off = rndi(MAX_VILLAGERS);
  for (int n = 0; n < MAX_VILLAGERS; n++) {
    int i = (n + off) % MAX_VILLAGERS;
    Villager& v = W.v[i];
    if (!v.alive) continue;
    Tribe& T = W.t[v.tribe];
    if (T.food > 0) {
      T.food--;
      v.hunger = v.hunger > 40 ? v.hunger - 40 : 0;
      if (!(v.flags & VF_SICK)) v.health = imin(100, v.health + 10);
    } else {
      v.hunger = imin(100, v.hunger + 35);
      if (v.hunger >= 70) v.health = v.health > 20 ? v.health - 20 : 0;
      if (!T.famine) {
        T.famine = 1;
        if (!wasFamine[v.tribe]) chronicle(v.tribe, T.cx, T.cy, "Famine grips %s", T.name);
      }
    }
  }
  // who is sick, and how many of them the doctors (at a clinic) and surgeons (at a hospital) can tend
  uint8_t sickN[MAX_TRIBES] = {0}, careN[MAX_TRIBES] = {0};
  bool hasClinic[MAX_TRIBES], hasHosp[MAX_TRIBES];
  for (int k = 0; k < MAX_TRIBES; k++) { hasClinic[k] = tribeHas(k, B_CLINIC); hasHosp[k] = tribeHas(k, B_HOSPITAL); }
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    const Villager& v = W.v[i];
    if (!v.alive || v.tribe >= MAX_TRIBES) continue;
    if ((v.flags & VF_SICK) && sickN[v.tribe] < 255) sickN[v.tribe]++;
    if (v.job == J_DOCTOR && hasClinic[v.tribe]) careN[v.tribe] = imin(255, careN[v.tribe] + 3);
    if (v.job == J_SURGEON && hasHosp[v.tribe]) careN[v.tribe] = imin(255, careN[v.tribe] + 5);
    if (v.job == J_MONK && s_order[v.tribe] == DE_SUN) careN[v.tribe] = imin(255, careN[v.tribe] + 3);
  }
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    Villager& v = W.v[i];
    if (!v.alive) continue;
    Tribe& T = W.t[v.tribe];
    v.ageDays += 2;  // people age two years per island year, so generations turn over in hours, not days
    if (v.job == J_CHILD && v.ageDays >= APPRENTICE_DAYS) v.job = J_GATHER;
    if (v.pers[1] == PT_YOUNG && v.ageDays >= ADULT_DAYS) comeOfAge(v);
    if (v.ageDays >= ELDER_DAYS && v.job != J_TRADER && v.job != J_ELDER) v.job = J_ELDER;
    if (v.flags & VF_IMMUNE && chance(30)) v.flags &= ~VF_IMMUNE;
    if (v.flags & VF_SICK) {
      v.sickDays++;
      int k = v.tribe;
      bool hospital = hasHosp[k] && careN[k];
      // tended or not: when the sick outnumber what the doctors can handle, some lie alone
      bool tended = careN[k] && (careN[k] >= sickN[k] || rndi(sickN[k]) < careN[k]);
      int water = s_water[k], dens = s_dens[k];
      // packed streets, filth and foul water make a fever far worse; a doctor at the bedside blunts it
      int dmg = 9 + dens / 12 + T.filth / 8 + (100 - water) / 15 + (tended ? -3 : 4) - (hospital ? 2 : 0) -
                (T.trait == TR_HEALER ? 2 : 0) - (hasTech(T, TC_ALCHEMY) ? 1 : 0);
      dmg = imax(3, dmg) + (W.plague[k] ? (s_order[k] == DE_SUN ? 4 : 8) : 0);  // the Dawn Brothers know the plague
      if (v.ageDays < YEARS(5) || v.ageDays > YEARS(50)) dmg += 5;
      if (v.cold) dmg += 3;
      if (hasPers(v, PT_HARDY)) dmg = imax(2, dmg - 3);
      if (hasPers(v, PT_SICKLY)) dmg += 3;
      v.health = v.health > dmg ? v.health - dmg : 0;
      // surgeons pull most of the gravely ill through, but a crowded, filthy city overwhelms them
      if (hospital && tended && v.health < 15 && chance(800 - T.filth * 5 - T.outbreak * 20 - dens * 3)) v.health = 15;
      int rec = 200 + T.era * 20 + (tended ? 200 : 0) + (hospital ? 100 : 0) + (hasPers(v, PT_OPTIMIST) ? 100 : 0) +
                (T.variety >= 4 ? 100 : (T.variety <= 2 ? -100 : 0)) - (hasPers(v, PT_PESSIMIST) ? 50 : 0) -
                T.filth * 3 - dens * 2 - (100 - water) * 2 - (W.plague[k] ? 150 : 0);  // fevers linger in crowded, filthy streets
      if (v.sickDays >= 2 && chance(rec)) {
        v.flags &= ~VF_SICK; v.flags |= VF_IMMUNE;
      }
      if (v.health == 0) { killVillager(i, "sickness"); continue; }
    }
    if (v.health == 0) { killVillager(i, "hunger"); continue; }
    // the very young are fragile: squalor, cold and hunger take some of them
    if (v.ageDays < YEARS(2)) {
      int p = T.filth / 6 + (v.cold ? 15 : 0) + (T.famine ? 25 : 0) + ((v.flags & VF_SICK) ? 20 : 0) -
              (tribeHas(v.tribe, B_HOSPITAL) ? 4 : 0);
      if (p > 0 && rndi(1000 * SEASON_SCALE) < p) { killVillager(i, "infant fever"); continue; }  // (per year, as before)
    }
    int yrs = ageYears(v);
    if (yrs >= 46) {
      int p = imin(500, (yrs - 46) * (yrs - 46) * 4 / 5 + 2);  // doubled: ages advance two years a year
      if (hasPers(v, PT_HARDY)) p = p * 2 / 3;
      if (hasPers(v, PT_SICKLY)) p = p * 3 / 2;
      if (hasTech(T, TC_ALCHEMY)) p = p * 3 / 4;  // elixirs of long life (some of them even work)
      if (T.variety >= 4) p = p * 3 / 4;          // a varied table: a longer life
      else if (T.variety <= 2) p = p * 5 / 4;     // porridge every day: a shorter one
      if (rndi(1000 * SEASON_SCALE) < p) { killVillager(i, "old age"); continue; }  // (per year, as before)
    }
    // house assignment check (a prisoner's "home" is the jail, a captive's the bandit camp)
    if (v.home && !inCustody(v)) {
      const Building& b = W.b[v.home - 1];
      if (!bUsable(b) || b.tribe != v.tribe) v.home = 0;
    }
  }
  // assign homes
  static uint8_t occ[MAX_BUILDINGS];
  memset(occ, 0, sizeof(occ));
  for (int i = 0; i < MAX_VILLAGERS; i++) if (W.v[i].alive && W.v[i].home) occ[W.v[i].home - 1]++;
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    Villager& v = W.v[i];
    if (!v.alive || v.home || inCustody(v)) continue;
    int best = -1, bd = 1000;
    for (int b = 0; b < MAX_BUILDINGS; b++) {
      const Building& B = W.b[b];
      if (B.tribe != v.tribe || !bUsable(B)) continue;
      int cap = BI[B.type].cap;
      if (occ[b] >= cap) continue;
      int d = cheb(B.x, B.y, v.x, v.y);
      if (d < bd) { bd = d; best = b; }
    }
    if (best >= 0) { v.home = best + 1; occ[best]++; }
  }
}

static void countFarms() {
  for (int k = 0; k < MAX_TRIBES; k++) { W.t[k].farms = 0; W.t[k].roads = 0; }
  memset(cropCount, 0, sizeof(cropCount));
  memset(woodlot, 0, sizeof(woodlot));
  memset(townLand, 0, sizeof(townLand));
  memset(foresters, 0, sizeof(foresters));
  for (int i = 0; i < MAX_VILLAGERS; i++)
    if (W.v[i].alive && W.v[i].job == J_FORESTER && W.v[i].tribe < MAX_TRIBES && foresters[W.v[i].tribe] < 255) foresters[W.v[i].tribe]++;
  for (int i = 0; i < MAP_N; i++) {
    Tile& t = W.tiles[i];
    uint8_t o = t.meta & 7;
    t.t &= ~TF_RESERVED;
    if (o && (t.t & TF_MASK) == T_FOREST && woodlot[o - 1] < 65535) woodlot[o - 1]++;
    if (o && ((t.t & TF_MASK) == T_GRASS || (t.t & TF_MASK) == T_SAND || (t.t & TF_MASK) == T_HILL || t.bld) &&
        townLand[o - 1] < 65535)
      townLand[o - 1]++;
    if ((t.t & TF_MASK) == T_FARM) {  // (a field keeps its crop and soil where grass keeps path wear)
      if (o && W.t[o - 1].farms < 255) W.t[o - 1].farms++;
      if (o && t.res && cropCount[o - 1][cropOf(t)] < 255) cropCount[o - 1][cropOf(t)]++;
      continue;
    }
    if ((t.t & TF_ROAD) && o && W.t[o - 1].roads < 255) W.t[o - 1].roads++;
    // path wear slowly fades
    uint8_t w = t.meta >> 3;
    if (w && rndi(3) == 0) t.meta = (t.meta & 7) | ((w - 1) << 3);
  }
  // re-reserve tiles currently targeted
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    Villager& v = W.v[i];
    if (v.alive && (v.state == S_TOWORK || v.state == S_WORK) && inMap(v.tx, v.ty)) tileAt(v.tx, v.ty).t |= TF_RESERVED;
  }
}

static void igniteRandomForest() {
  for (int tries = 0; tries < 200; tries++) {
    int x = rndi(MAP_W), y = rndi(MAP_H);
    if (terr(x, y) == T_FOREST && tileAt(x, y).res > 100) {
      setTerr(x, y, T_FIRE); tileAt(x, y).res = 12;
      int k = findTribeAt(x, y);
      if (k >= 0) chronicle(k, x, y, "Wildfire near %s!", W.t[k].name);
      else chronicle(-1, x, y, "A wildfire rages in the wilds");
      return;
    }
  }
}

// ---- storms: buildings battered, people caught outdoors hurt, low fields flooded, lightning
static void stormStrikes() {
  for (int k = 0; k < MAX_TRIBES; k++) {
    Tribe& T = W.t[k];
    if (!T.alive || !T.settled) continue;
    int hits = 2 + rndi(3);
    if (hasTech(T, TC_OCCULT)) hits /= 2;  // rites to calm the storm
    for (int tries = 0; tries < 60 && hits > 0; tries++) {
      int i = rndi(MAX_BUILDINGS);
      Building& b = W.b[i];
      if (b.tribe != k || !b.type || b.type == B_RUIN || b.progress < 100) continue;
      hits--;
      int dmg = isStoneB(b.type) ? 2 + rndi(5) : 6 + rndi(11);
      if (b.type == B_DOCK) dmg *= 2;
      if (b.type == B_CENTER && b.hp <= dmg) continue;
      b.hp = b.hp > dmg ? b.hp - dmg : 0;
      if (!b.hp) { chronicle(k, b.x, b.y, "The storm wrecks a %s of %s", buildingName(b.type), T.name); ruinBuilding(i); }
      else if (chance(35)) igniteBuilding(i, "Lightning! A %s of %s burns");
    }
  }
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    Villager& v = W.v[i];
    if (!v.alive || (v.flags & VF_HIDDEN) || v.state == S_SLEEP) continue;
    const Tribe& T = W.t[v.tribe];
    int p = hasTech(T, TC_OCCULT) ? 10 : (hasTech(T, TC_MYSTICISM) ? 20 : 40);  // seers warn them to stay in
    if (hasPers(v, PT_RECKLESS)) p *= 2;
    if (!chance(p)) continue;
    char nm[12]; villagerName(v, nm);
    int dmg = 15 + rndi(45) + (v.ageDays < ADULT_DAYS || v.ageDays > YEARS(50) ? 15 : 0);  // falling branches, flying thatch
    if (v.health <= dmg) { chronicle(v.tribe, v.x, v.y, "%s was killed in the storm", nm); killVillager(i, "the storm"); continue; }
    v.health -= dmg;
    if (g_follow == i || rndi(3) == 0) chronicle(v.tribe, v.x, v.y, "%s was hurt in the storm", nm);
  }
  for (int n = 0; n < 40; n++) {  // low fields flood
    int i = rndi(MAP_N), x = i % MAP_W, y = i / MAP_W;
    if (terr(x, y) != T_FARM || W.tiles[i].res == CROP_BLIGHT) continue;
    for (int d = 0; d < 4; d++)
      if (inMap(x + DX[d], y + DY[d]) && isWater(terr(x + DX[d], y + DY[d]))) { W.tiles[i].res = 0; break; }
  }
}

// ---- the crown: a realm holding most of the island crowns its ruler; rivals may contest it
static void crownDaily() {
  int island = 0;
  for (int k = 0; k < MAX_TRIBES; k++) if (isTown(k) && W.t[k].settled) island += W.t[k].pop;
  if (island < 30) return;
  if (W.crown) {
    int c = W.crown - 1;
    const Tribe& C = W.t[c];
    if (!C.alive || C.liege || realmPop(c) * 100 < island * 40) {
      W.crown = 0;
      chronicle(c, C.cx, C.cy, "The crown of %s falls", C.name);
      for (int i = 0; i < MAX_TRIBES; i++)
        if (W.t[i].alive && W.t[i].liege == c + 1 && chance(300)) freeVassal(i, "%s breaks with %s");
      return;
    }
    for (int k = 0; k < MAX_TRIBES; k++) {  // a strong independent lord may defy the crown
      const Tribe& K = W.t[k];
      if (k == c || !isTown(k) || K.liege || !vassalCount(k)) continue;
      if (realmPop(k) * 10 > realmPop(c) * 7 && W.rel[k][c] > -40 && chance(25)) {
        relAdd(k, c, -45);
        chronicle(k, K.cx, K.cy, "%s defies the crown of %s", K.name, C.name);
      }
    }
    return;
  }
  for (int k = 0; k < MAX_TRIBES; k++) {
    Tribe& K = W.t[k];
    if (!isTown(k) || !K.settled || K.liege || !K.leader || !W.v[K.leader - 1].alive) continue;
    int vc = vassalCount(k);
    if (!vc) continue;
    bool all = true;
    for (int p = 0; p < MAX_TRIBES; p++)
      if (p != k && isTown(p) && W.t[p].settled && W.t[p].liege != k + 1) all = false;
    if (!all && !(vc >= 2 && realmPop(k) * 100 >= island * 60)) continue;
    W.crown = k + 1;
    char nm[12]; villagerName(W.v[K.leader - 1], nm);
    chronicle(k, K.cx, K.cy, "%s is crowned %s of the island!", nm, rulerTitle(k));
    for (int p = 0; p < MAX_TRIBES; p++)
      if (isTown(p) && (p == k || W.t[p].liege == k + 1)) celebrate(p, true);
    if (tileOnScreen(K.cx, K.cy)) fxTile(FX_SPARKLE, K.cx, K.cy);
    sfx(SFX_ERA);
    return;
  }
}

// ---- a gang so prolific that rival rulers set their differences aside to hunt down its captain
static void bountyDaily() {
  if (W.hunted) {
    int b = W.hunted - 1;
    if (!isBand(b) || !W.t[b].leader || W.t[b].infamy < 40) {
      if (b < MAX_TRIBES && W.t[b].alive) chronicle(b, W.t[b].cx, W.t[b].cy, "The hunt for the %s is over", W.t[b].name);
      W.hunted = 0;
      return;
    }
    // while they share an enemy, old rivals warm to one another
    for (int a = 0; a < MAX_TRIBES; a++)
      for (int c = a + 1; c < MAX_TRIBES; c++)
        if (isTown(a) && isTown(c) && rndi(2)) relAdd(a, c, 1);
    return;
  }
  for (int b = 0; b < MAX_TRIBES; b++) {
    const Tribe& B = W.t[b];
    if (!isBand(b) || B.infamy < 60 || !B.leader) continue;
    int armed = 0;
    for (int k = 0; k < MAX_TRIBES; k++) armed += isTown(k) && W.t[k].soldiers + jobCount(k, J_GUARD) >= 2;
    if (armed < 2) continue;
    W.hunted = b + 1;
    char nm[12]; villagerName(W.v[B.leader - 1], nm);
    chronicle(b, B.cx, B.cy, "Rivals unite to hunt Captain %s", nm);
    for (int a = 0; a < MAX_TRIBES; a++)
      for (int c = a + 1; c < MAX_TRIBES; c++)
        if (isTown(a) && isTown(c)) relAdd(a, c, 10);
    sfx(SFX_ERA);
    return;
  }
}

// ---- wolves: more sheep means more wolves; starving wolves die off
static void wolvesDaily() {
  int wolves = 0, sheep = 0, prey = 0;
  for (int i = 0; i < MAX_ANIMALS; i++) {
    Animal& a = W.a[i];
    if (!a.alive) continue;
    if (a.type == A_WOLF) {
      if (++a.home >= 9) { a.alive = 0; continue; }  // starved
      wolves++;
    } else if (a.type == A_SHEEP) sheep++;
    else prey++;
  }
  int target = imin(10, 1 + sheep / 4 + prey / 12);
  if (wolves >= target || !chance(wolves < 3 ? 700 : 400)) return;
  for (int tries = 0; tries < 200; tries++) {
    int x = rndi(MAP_W), y = rndi(MAP_H);
    if (terr(x, y) != T_FOREST || owner(x, y)) continue;
    bool far = true;
    for (int k = 0; k < MAX_TRIBES; k++) if (W.t[k].alive && cheb(x, y, W.t[k].cx, W.t[k].cy) < 12) far = false;
    if (!far) continue;
    int n = 1 + (wolves + 1 < target ? 1 + rndi(2) : 0), made = 0;  // a pack
    for (int j = 0; j < n; j++) made += spawnAnimal(A_WOLF, x, y) >= 0;
    if (!wolves && made) chronicle(-1, x, y, "Wolves howl in the deep forest");
    return;
  }
}

static void dailyUpdate() {
  refreshHolders();
  refreshOrders();
  int season = curSeason();
  bool seasonStart = curDay() % DAYS_PER_SEASON == 0;
  if (seasonStart && season == WINTER) {
    for (int i = 0; i < MAP_N; i++)
      if ((W.tiles[i].t & TF_MASK) == T_FARM) {  // fields lie fallow, and resting does the soil good
        Tile& f = W.tiles[i];
        f.res = 0;
        if (chance(300)) setSoil(f, soilOf(f) + 1);
      }
    W.bitter = chance(stormYear() ? 400 : 250);
    if (W.bitter) chronicle(-1, MAP_W / 2, MAP_H / 2, "A bitter winter grips the island");
    int peaks = 0;
    for (int i = 0; i < MAP_N && !peaks; i++) peaks = (W.tiles[i].t & TF_MASK) == T_MOUNTAIN;
    if (peaks) chronicle(-1, MAP_W / 2, MAP_H / 2, "Snow closes the mountain passes");
  }
  if (season != WINTER) W.bitter = 0;
  if (seasonStart && season == SPRING) {
    (stormYear() ? milestone : chronicle)(-1, MAP_W / 2, MAP_H / 2, stormYear() ? "Year %d: a year of storms begins" : "Spring of year %d", curYear());
    if (stormYear())
      for (int k = 0; k < MAX_TRIBES; k++)
        if (W.t[k].alive && hasTech(W.t[k], TC_MYSTICISM) && rndi(2))
          chronicle(k, W.t[k].cx, W.t[k].cy, "The seers of %s foretold it", W.t[k].name);
  }
  if (W.faith < faithMax()) W.faith++;
  // weather: every fourth year is wet and stormy
  if (!W.rainTicks && chance((season == SUMMER ? 70 : 170) * (stormYear() ? 2 : 1))) W.rainTicks = 250 + rndi(650);
  if (!W.stormTicks && rndi(1000 * SEASON_SCALE) < (stormYear() ? (season == SUMMER ? 150 : 250) : 20)) {
    W.stormTicks = 300 + rndi(400);
    W.rainTicks = imax(W.rainTicks, W.stormTicks);
    W.droughtDays = 0;
    chronicle(-1, MAP_W / 2, MAP_H / 2, season == WINTER ? "A blizzard howls across the island" : "A great storm lashes the island");
    g_flash = 2;
    sfx(SFX_THUNDER);
    stormStrikes();
  }
  wolvesDaily();
  castawayDaily();
  if (W.droughtDays) W.droughtDays--;
  else if (season == SUMMER && rndi(1000 * SEASON_SCALE) < 30) {
    W.droughtDays = 5;
    chronicle(-1, MAP_W / 2, MAP_H / 2, "A drought parches the island");
  }
  if (season == SUMMER && !W.rainTicks && rndi(1000 * SEASON_SCALE) < (W.droughtDays ? 150 : 30)) igniteRandomForest();

  tribeCounts();
  countFarms();
  for (int k = 0; k < MAX_TRIBES; k++) if (W.t[k].alive && W.t[k].settled) kitchenDaily(k);  // cook before the meal
  villagersDaily();
  custodyDaily();
  tribeCounts();
  for (int k = 0; k < MAX_TRIBES; k++) tribeDaily(k);
  crownDaily();
  housesDaily();
  if (curDay() % DAYS_PER_SEASON == 0 || !W.histCount) histSample();
  bountyDaily();
  updateReach();
  recomputeTerritory(true);
  // relations drift toward mild friendliness
  for (int a = 0; a < MAX_TRIBES; a++)
    for (int b = a + 1; b < MAX_TRIBES; b++) {
      int r = W.rel[a][b];
      bool hot = W.t[a].trait == TR_HOTHEAD || W.t[b].trait == TR_HOTHEAD;
      if (r < 5 && !(hot && rndi(2))) relAdd(a, b, 1);
      else if (r > 40 && rndi(3) == 0) relAdd(a, b, -1);
      if (W.t[a].alive && W.t[b].alive && W.t[a].deity == W.t[b].deity && r < 60 && rndi(2)) relAdd(a, b, 1);  // shared faith
    }
  // ruins decay
  for (int i = 0; i < MAX_BUILDINGS; i++)
    if (W.b[i].type == B_RUIN && ++W.b[i].age > 60) removeBuilding(i);
  // flocks: each pasture keeps three sheep, but the island's flocks are capped so wild game and wolves keep room
  int animals = 0, flock = animalCount(A_SHEEP);
  for (int i = 0; i < MAX_ANIMALS; i++) animals += W.a[i].alive;
  if (flock > SHEEP_CAP) {  // too many mouths on the pastures: the herders slaughter one for the pot
    int off = rndi(MAX_ANIMALS);
    for (int n = 0; n < MAX_ANIMALS; n++) {
      Animal& s = W.a[(n + off) % MAX_ANIMALS];
      if (!s.alive || s.type != A_SHEEP) continue;
      if (s.home && W.b[s.home - 1].type == B_PASTURE && W.b[s.home - 1].tribe < MAX_TRIBES) {
        Tribe& O = W.t[W.b[s.home - 1].tribe];
        O.food = imin(30000, O.food + 6);
        eat(O, FG_MEAT, 6);
      }
      s.alive = 0; flock--; animals--;
      break;
    }
  }
  for (int b = 0; b < MAX_BUILDINGS && animals < MAX_ANIMALS - 8 && flock < SHEEP_CAP; b++) {
    if (W.b[b].type != B_PASTURE || W.b[b].progress < 100) continue;
    int n = 0;
    for (int i = 0; i < MAX_ANIMALS; i++) n += W.a[i].alive && W.a[i].type == A_SHEEP && W.a[i].home == b + 1;
    if (n < 3) { int ai = spawnAnimal(A_SHEEP, W.b[b].x, W.b[b].y); if (ai >= 0) { W.a[ai].home = b + 1; animals++; flock++; } }
  }
  // wildlife (leave room in the herd tables for sheep and wolves)
  int na = 0, others = 0;
  for (int i = 0; i < MAX_ANIMALS; i++) {
    if (!W.a[i].alive) continue;
    if (W.a[i].type == A_DEER || W.a[i].type == A_BOAR) na++; else others++;
  }
  if (na < imin(34, MAX_ANIMALS - 10 - others)) {
    int births = na < 8 ? 3 : 1 + na / 12;
    for (int n = 0; n < births; n++)
      for (int tries = 0; tries < 60; tries++) {
        int x = rndi(MAP_W), y = rndi(MAP_H);
        if (terr(x, y) == T_FOREST && !owner(x, y)) { spawnAnimal(rndi(4) == 0 ? A_BOAR : A_DEER, x, y); break; }
      }
  }
  // a bear or two den in the caves under the mountains
  int bears = 0;
  for (int i = 0; i < MAX_ANIMALS; i++) bears += W.a[i].alive && W.a[i].type == A_BEAR;
  if (bears < 2 && chance(40))
    for (int tries = 0; tries < 300; tries++) {
      int x = 2 + rndi(MAP_W - 4), y = 2 + rndi(MAP_H - 4);
      uint8_t t = terr(x, y);
      if ((t != T_FOREST && t != T_HILL) || owner(x, y) || tileAt(x, y).bld) continue;
      bool cave = false, far = true;
      for (int d = 0; d < 8; d++) if (terr(x + DX[d], y + DY[d]) == T_MOUNTAIN) cave = true;
      for (int k = 0; k < MAX_TRIBES; k++) if (isTown(k) && cheb(x, y, W.t[k].cx, W.t[k].cy) < 10) far = false;
      if (cave && far) { spawnAnimal(A_BEAR, x, y); break; }
    }
}

static void scanTiles() {
  int part = W.tick % SCAN_PERIOD;
  int i0 = part * MAP_N / SCAN_PERIOD, i1 = (part + 1) * MAP_N / SCAN_PERIOD;
  int season = curSeason();
  bool pass2 = (W.tick / SCAN_PERIOD) & 1;
  for (int i = i0; i < i1; i++) {
    Tile& t = W.tiles[i];
    uint8_t tt = t.t & TF_MASK;
    int x = i % MAP_W, y = i / MAP_W;
    switch (tt) {
      case T_FOREST: {
        // trees take a couple of seasons to grow back (twice as fast in a tended woodlot). On a tribe's own land a
        // stump nobody tends is grubbed out for open ground: settlements push the woods back unless they keep foresters
        uint8_t o = t.meta & 7;
        bool tended = o && foresters[o - 1];
        if (o && !tended && t.res < 40) {
          if (rndi(400) == 0) { setTerr(x, y, T_GRASS); t.res = 0; t.meta &= 7; }
          break;
        }
        if (t.res < 255 && season != WINTER && rndi(tended ? 2 : 4) == 0) t.res++;
        if (t.res >= 200 && rndi(1200) == 0) {  // old woods seed the open ground beside them (wild land only)
          int d = rndi(4), nx = x + DX[d], ny = y + DY[d];
          if (inMap(nx, ny) && terr(nx, ny) == T_GRASS && !tileAt(nx, ny).bld && !owner(nx, ny) && wear(nx, ny) < 3) {
            setTerr(nx, ny, T_FOREST | (t.t & TF_PINE)); tileAt(nx, ny).res = 10;
          }
        }
        break;
      }
      case T_GRASS:
      case T_SAND:
        if (t.t & TF_ROAD) {  // cobbles work loose: weather, frost and feet; storms tear them up
          if (t.res && rndi(W.stormTicks ? 2 : (season == WINTER ? 4 : 5)) == 0) t.res--;
          if (!t.res) t.t &= ~TF_ROAD;  // back to a dirt track
        } else if (tt == T_GRASS && (t.t & TF_BUSH) && t.res < 255 && season != WINTER) t.res++;
        break;
      case T_FARM:
        if (t.res >= 1 && t.res < CROP_RIPE) {
          // about a week from seed to harvest in spring and summer, twice that in autumn
          int g = season == SPRING || season == SUMMER ? 1 : (season == AUTUMN && pass2 ? 1 : 0);
          if (cropOf(t) == CR_HOPS && !pass2) g = 0;  // hops climb slowly and come in late
          if (W.droughtDays && pass2) {
            uint8_t o = t.meta & 7;  // weather lore lets astronomers ration water through droughts
            if (!(o && hasTech(W.t[o - 1], TC_ASTRONOMY)) && !(t.t & TF_IRRIG)) g = 0;  // ditches keep the water coming
          }
          if (W.rainTicks && g && pass2) g++;
          t.res = imin(CROP_RIPE, t.res + g);
        } else if (t.res == CROP_BLIGHT) {
          for (int d = 0; d < 4; d++) {
            int nx = x + DX[d], ny = y + DY[d];
            if (inMap(nx, ny) && terr(nx, ny) == T_FARM) {
              Tile& n = tileAt(nx, ny);
              if (n.res > 0 && n.res < CROP_BLIGHT && rndi(120) == 0) n.res = CROP_BLIGHT;
            }
          }
        }
        if (!(t.meta & 7) && rndi(600) == 0) { setTerr(x, y, T_GRASS); t.res = 100; t.meta &= 7; }
        break;
      case T_FIRE:
        if (W.rainTicks && rndi(4) == 0) t.res = 0;
        if (t.res) t.res--;
        if (!t.res) { setTerr(x, y, T_ASH); t.res = 0; break; }
        for (int d = 0; d < 8; d++) {
          int nx = x + DX[d], ny = y + DY[d];
          if (!inMap(nx, ny)) continue;
          Tile& n = tileAt(nx, ny);
          uint8_t nt = n.t & TF_MASK;
          if (n.bld) {
            const Building& b = W.b[n.bld - 1];
            if (b.type != B_RUIN && !b.fire && rndi(isStoneB(b.type) ? 20 : 6) == 0)
              igniteBuilding(n.bld - 1, "Wildfire reaches a %s of %s!");
            continue;
          }
          int p = nt == T_FOREST ? 70 : (nt == T_GRASS ? 12 : (nt == T_FARM ? 30 : 0));
          if (W.rainTicks) p /= 4;
          if (p && rndi(1000) < p) { setTerr(nx, ny, T_FIRE); n.res = 8 + rndi(8); }
        }
        break;
      case T_ASH:
        if (t.res < 250) t.res += 2;
        else if (!(t.meta & 7) && rndi(2)) { setTerr(x, y, T_FOREST | (rndi(3) == 0 ? TF_PINE : 0)); t.res = 10; t.meta &= 7; }  // the wilds reseed
        else { setTerr(x, y, T_GRASS); t.res = rndi(256); t.meta &= 7; }
        break;
      case T_WATER:
        if (t.res < 250) t.res++;
        break;
      case T_DEEP:  // the deep fishing grounds restock more slowly
        if (t.res < 250 && rndi(3) == 0) t.res++;
        break;
      default: break;
    }
  }
}

static void spreadSickness() {
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    const Villager& s = W.v[i];
    if (!s.alive || !(s.flags & VF_SICK)) continue;
    for (int j = 0; j < MAX_VILLAGERS; j++) {
      Villager& o = W.v[j];
      if (!o.alive || j == i || (o.flags & (VF_SICK | VF_IMMUNE))) continue;
      if (cheb(s.x, s.y, o.x, o.y) > 1) continue;
      int p = 50 - W.t[o.tribe].era * 6 - s_water[o.tribe] / 8;
      p = imax(8, p) + W.t[o.tribe].filth / 5 + s_dens[o.tribe] / 8;  // filthy, crowded streets
      if (W.plague[o.tribe] || W.plague[s.tribe]) p *= 3;               // a great plague
      if (hasPers(o, PT_HARDY)) p /= 3;
      if (hasPers(o, PT_SICKLY)) p *= 2;
      if (chance(p)) {
        infect(o);
        if (o.tribe != s.tribe && !W.t[o.tribe].outbreak) {
          W.t[o.tribe].outbreak = 1;
          chronicle(o.tribe, o.x, o.y, "Sickness reaches %s", W.t[o.tribe].name);
        }
      }
    }
  }
}

// profiling: microseconds spent per part of the sim since the last 'P' (serial)
uint32_t prof[12];
void printProfile() {
  static const char* const n[12] = {"daily", "tiles", "villagers", "animals", "sickness", "brawls", "fire", "ticks",
                                    "bfs", "bfsCalls", "decide", "nodes"};
  for (int i = 0; i < 12; i++) {
    bool raw = i == 7 || i == 9 || i == 11;
    Serial.printf("%s %lu%s", n[i], (unsigned long)(raw ? prof[i] : prof[i] / 1000), raw ? "  " : "ms  ");
  }
  Serial.println();
  memset(prof, 0, sizeof(prof));
}
#define PROF(slot, stmt) do { uint32_t _t = micros(); stmt; prof[slot] += micros() - _t; } while (0)

bool g_snowbound = false;

void simTick() {
  W.tick++;
  prof[7]++;
  g_snowbound = curSeason() == WINTER;
  if (dayTick() == 0) PROF(0, dailyUpdate());
  PROF(1, scanTiles());
  PROF(2, for (int i = 0; i < MAX_VILLAGERS; i++) updateVillager(i));
  boatsTick();
  PROF(3, for (int i = 0; i < MAX_ANIMALS; i++) updateAnimal(W.a[i]));
  if (W.tick % 15 == 0) PROF(4, spreadSickness());
  if (W.tick % 30 == 7) PROF(5, brawls());
  if (W.tick % 30 == 19) PROF(6, fireTick());
  if (W.tick % 30 == 23) for (int k = 0; k < MAX_TRIBES; k++) duelTick(k);
  if (W.tick % 150 == 77) for (int k = 0; k < MAX_TRIBES; k++) if (isBand(k)) banditTick(k);
  if (W.stormTicks) {
    W.stormTicks--;
    if (W.stormTicks && W.stormTicks % 150 == 0) stormStrikes();
  }
  if (W.rainTicks) W.rainTicks--;
}

void simFastForwardDays(int days) {
  for (long i = 0; i < (long)days * TICKS_PER_DAY; i++) {
    simTick();
    if ((i & 1023) == 0) yield();
  }
}

// =====================================================================================  god powers
const char* const godPowerName[GP_COUNT] = {"Rain", "Bless", "Heal", "Lightning", "Grow", "Plague", "Exodus", "Settlers"};
const uint8_t godPowerCost[GP_COUNT] = {2, 3, 2, 1, 1, 2, 4, 6};

bool godPower(int p, int tx, int ty, char* msg, int n) {
  if (!inMap(tx, ty)) { snprintf(msg, n, "Off the map"); return false; }
  int cost = godPowerCostAt(p, tx, ty);
  if (W.faith < cost) { snprintf(msg, n, "Not enough faith"); return false; }
  int k = findTribeAt(tx, ty);
  switch (p) {
    case GP_RAIN:
      W.rainTicks = TICKS_PER_DAY;
      for (int i = 0; i < MAP_N; i++) if ((W.tiles[i].t & TF_MASK) == T_FIRE) W.tiles[i].res = 1;
      for (int i = 0; i < MAX_BUILDINGS; i++) W.b[i].fire = 0;
      chronicle(-1, tx, ty, "The heavens open: rain falls");
      sfx(SFX_HEAL);
      break;
    case GP_BLESS:
      if (k < 0) { snprintf(msg, n, "Tap near a village"); return false; }
      W.t[k].food += 25 + W.t[k].pop * 2;
      W.t[k].happiness = imin(100, W.t[k].happiness + 20);
      for (int i = 0; i < 6; i++) fxSpawn(FX_SPARKLE, W.t[k].cx * TILE + rndi(24) - 12, W.t[k].cy * TILE + rndi(24) - 12);
      chronicle(k, W.t[k].cx, W.t[k].cy, "%s receives a bountiful blessing", W.t[k].name);
      sfx(SFX_BLESS);
      break;
    case GP_HEAL: {
      int cured = 0;
      for (int i = 0; i < MAX_VILLAGERS; i++) {
        Villager& v = W.v[i];
        if (v.alive && cheb(v.x, v.y, tx, ty) <= 7) {
          if (v.flags & VF_SICK) cured++;
          v.flags &= ~VF_SICK; v.flags |= VF_IMMUNE; v.health = 100;
          fxTile(FX_SPARKLE, v.x, v.y);
        }
      }
      for (int y = ty - 7; y <= ty + 7; y++)
        for (int x = tx - 7; x <= tx + 7; x++)
          if (inMap(x, y) && terr(x, y) == T_FARM && tileAt(x, y).res == CROP_BLIGHT) tileAt(x, y).res = 0;
      chronicle(k, tx, ty, cured ? "A healing light cures %d" : "A healing light shines", cured);
      sfx(SFX_HEAL);
      break;
    }
    case GP_BOLT: {
      g_flash = 3;
      fxSpawn(FX_BOLT, tx * TILE + 4, ty * TILE + 4);
      sfx(SFX_THUNDER);
      Tile& t = tileAt(tx, ty);
      uint8_t tt = t.t & TF_MASK;
      for (int i = 0; i < MAX_ANIMALS; i++) if (W.a[i].alive && W.a[i].x == tx && W.a[i].y == ty) W.a[i].alive = 0;
      for (int i = 0; i < MAX_VILLAGERS; i++) {
        Villager& v = W.v[i];
        if (v.alive && !(v.flags & VF_HIDDEN) && v.x == tx && v.y == ty) {
          v.health = v.health > 60 ? v.health - 60 : 0;
          if (!v.health) killVillager(i, "lightning");
        }
      }
      if (t.bld) {
        Building& b = W.b[t.bld - 1];
        if (b.type != B_CENTER && b.type != B_RUIN) {
          b.hp = b.hp > 50 ? b.hp - 50 : 0;
          if (!b.hp) ruinBuilding(t.bld - 1);
          else igniteBuilding(t.bld - 1, nullptr);
        }
      } else if (tt == T_FOREST || tt == T_GRASS || tt == T_FARM) {
        setTerr(tx, ty, T_FIRE); t.res = 14;
      }
      break;
    }
    case GP_GROW: {
      int grown = 0;
      for (int y = ty - 3; y <= ty + 3; y++)
        for (int x = tx - 3; x <= tx + 3; x++) {
          if (!inMap(x, y) || (x - tx) * (x - tx) + (y - ty) * (y - ty) > 10) continue;
          Tile& t = tileAt(x, y);
          uint8_t tt = t.t & TF_MASK;
          if (t.bld || (tt != T_GRASS && tt != T_ASH && tt != T_SAND) || (t.meta >> 3) > 6) continue;
          if (tt == T_SAND && rndi(2)) continue;
          setTerr(x, y, T_FOREST | (rndi(3) == 0 ? TF_PINE : 0)); t.res = 60 + rndi(150);
          grown++;
          if (rndi(3) == 0) fxTile(FX_LEAF, x, y);
        }
      if (rndi(2)) spawnAnimal(A_DEER, tx, ty);
      snprintf(msg, n, "%d trees sprout", grown);
      sfx(SFX_BLESS);
      break;
    }
    case GP_PLAGUE: {
      int best = -1, bd = 5;
      for (int i = 0; i < MAX_VILLAGERS; i++) {
        Villager& v = W.v[i];
        if (!v.alive) continue;
        int d = cheb(v.x, v.y, tx, ty);
        if (d < bd) { bd = d; best = i; }
      }
      if (best < 0) { snprintf(msg, n, "No one there"); return false; }
      Villager& v = W.v[best];
      v.flags &= ~VF_IMMUNE; infect(v);
      Tribe& T = W.t[v.tribe];
      if (!T.outbreak) T.outbreak = 1;
      chronicle(v.tribe, v.x, v.y, "A pestilence descends on %s", T.name);
      sfx(SFX_PLAGUE);
      break;
    }
    case GP_EXODUS:
      if (k < 0 || W.t[k].pop < 8) { snprintf(msg, n, "Need a village of 8+"); return false; }
      if (startExodus(k, 3 + rndi(3)) < 0) { snprintf(msg, n, "No room for a new tribe"); return false; }
      sfx(SFX_TRIBE);
      break;
    case GP_SETTLE: {
      if (!passable(tx, ty) || terr(tx, ty) == T_MOUNTAIN) { snprintf(msg, n, "Pick open land"); return false; }
      if (owner(tx, ty)) { snprintf(msg, n, "Inside another border"); return false; }
      for (int q = 0; q < MAX_TRIBES; q++) {
        if (!W.t[q].alive) continue;
        int minD = isTown(q) ? 10 : 6;
        if (cheb(tx, ty, W.t[q].cx, W.t[q].cy) < minD) { snprintf(msg, n, "Too close to a village"); return false; }
      }
      if (countAlive() > MAX_VILLAGERS - 6) { snprintf(msg, n, "The island is full"); return false; }
      int nk = foundTribe(tx, ty, 255, 5, true);
      if (nk < 0) { snprintf(msg, n, "No room for a new tribe"); return false; }
      W.t[nk].food = 30;
      break;
    }
  }
  // the people notice: kindness strengthens their faith, wrath shakes it
  for (int q = 0; q < MAX_TRIBES; q++) {
    if (!W.t[q].alive) continue;
    int dd = 0;
    if (p == GP_RAIN) dd = 3;
    else if (q == k) dd = (p == GP_BLESS || p == GP_HEAL || p == GP_GROW) ? 10 : ((p == GP_BOLT || p == GP_PLAGUE) ? -8 : 0);
    W.t[q].devotion = (uint8_t)iclamp(W.t[q].devotion + dd, 0, 100);
  }
  W.faith -= cost;
  if (!msg[0]) snprintf(msg, n, "%s!", godPowerName[p]);
  return true;
}
