// World persistence on the internal flash (LittleFS). The SD card is not needed.
#include <Arduino.h>
#include <LittleFS.h>
#include "game.h"
#include <stddef.h>

static bool fsOk = false;

void persistInit() {
  fsOk = LittleFS.begin(true);
  if (!fsOk) Serial.println("LittleFS mount failed");
  else Serial.printf("LittleFS: %u/%u bytes used\n", (unsigned)LittleFS.usedBytes(), (unsigned)LittleFS.totalBytes());
}

bool saveWorld() {
  if (!fsOk) return false;
  uint32_t t0 = millis();
  File f = LittleFS.open("/world.tmp", "w");
  if (!f) return false;
  size_t n = f.write((const uint8_t*)&W, sizeof(W));
  f.close();
  if (n != sizeof(W)) { LittleFS.remove("/world.tmp"); return false; }
  LittleFS.remove("/world.bin");
  bool ok = LittleFS.rename("/world.tmp", "/world.bin");
  Serial.printf("saved world (%u bytes, %lu ms)\n", (unsigned)sizeof(W), (unsigned long)(millis() - t0));
  return ok;
}

// ---- v6 -> v7 migration: law & outlaws (villager purse/sentence/notoriety, a 7th tribe slot, treasury, duels).
struct Villager6 {
  uint8_t alive, tribe, flags, job, state;
  uint8_t x, y, nx, ny, sub;
  uint8_t tx, ty;
  uint8_t carry, carryAmt;
  uint8_t health, hunger;
  uint8_t home, timer, sickDays, aux2, pathLen, pathPos, stuck, task, edu;
  uint8_t pers[2];
  uint8_t cold;
  uint16_t aux, partner, seed, ageDays;
  uint8_t path[VPATH_MAX];
};
struct Tribe6 {
  uint8_t alive, color, era, parent;
  uint8_t cx, cy, centerB, happiness;
  int16_t food, wood, stone, aptitude;
  uint16_t knowledge, founded;
  uint16_t trades, births, deaths, peakPop;
  uint8_t project;
  uint8_t tradeCd, raidCd, exodusCd;
  uint8_t outbreak, famine, settled, festival;
  uint8_t pop, adults, housing, farms;
  uint32_t techs;
  uint16_t research;
  uint8_t researching, trait;
  uint16_t leader;
  uint8_t deity, devotion, roads, liege;
  int16_t pelts;
  uint8_t filth, crime, cold, repairs, fireB, soldiers, threat, fireNews;
  char name[14];
};
struct World6 {
  uint32_t magic, version, seed, rng;
  uint32_t tick;
  uint16_t rainTicks, droughtDays;
  uint8_t faith, chronHead, chronCount, pad0;
  uint8_t crown, bitter;
  uint16_t stormTicks;
  int8_t rel[6][6];
  Settings set;
  uint32_t totalBirths, totalDeaths, totalTrades;
  Tile tiles[MAP_N];
  Building b[MAX_BUILDINGS];
  Villager6 v[MAX_VILLAGERS];
  Animal a[MAX_ANIMALS];
  Tribe6 t[6];
  Chron chron[CHRON_N];
};

static bool migrateV6(File& f) {
  if ((size_t)f.size() != sizeof(World6)) { Serial.printf("v6 save size %u != %u\n", (unsigned)f.size(), (unsigned)sizeof(World6)); return false; }
  World6* o = (World6*)malloc(sizeof(World6));
  if (!o) { Serial.println("migration: out of memory"); return false; }
  f.seek(0);
  if (f.read((uint8_t*)o, sizeof(World6)) != sizeof(World6)) { free(o); return false; }
  memset(&W, 0, sizeof(W));
  W.magic = o->magic; W.version = WORLD_VERSION; W.seed = o->seed; W.rng = o->rng; W.tick = o->tick;
  W.rainTicks = o->rainTicks; W.droughtDays = o->droughtDays;
  W.faith = o->faith; W.chronHead = o->chronHead; W.chronCount = o->chronCount;
  W.crown = o->crown; W.bitter = o->bitter; W.stormTicks = o->stormTicks;
  for (int a = 0; a < 6; a++) for (int b = 0; b < 6; b++) W.rel[a][b] = o->rel[a][b];
  W.set = o->set;
  W.totalBirths = o->totalBirths; W.totalDeaths = o->totalDeaths; W.totalTrades = o->totalTrades;
  memcpy(W.tiles, o->tiles, sizeof(W.tiles));
  memcpy(W.b, o->b, sizeof(W.b));
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    const Villager6& s = o->v[i];
    Villager& d = W.v[i];
    memcpy(&d, &s, offsetof(Villager6, cold) + 1);  // identical leading fields
    d.aux = s.aux; d.partner = s.partner; d.seed = s.seed; d.ageDays = s.ageDays;
    memcpy(d.path, s.path, VPATH_MAX);
    // a little starting wealth: traders and specialists have put some by
    d.purse = d.job == J_TRADER ? 30 : (d.job >= J_DOCTOR ? 15 : (d.ageDays >= ADULT_DAYS ? (d.seed % 10) : 0));
  }
  memcpy(W.a, o->a, sizeof(W.a));
  for (int k = 0; k < 6; k++) {
    const Tribe6& s = o->t[k];
    Tribe& d = W.t[k];
    memcpy(&d, &s, offsetof(Tribe6, name));  // identical leading fields
    memcpy(d.name, s.name, sizeof(d.name));
    d.banditHits = 255;
    d.gold = s.alive ? 20 + s.era * 20 : 0;
    if (s.alive && s.leader) W.v[s.leader - 1].purse = 60;
  }
  memcpy(W.chron, o->chron, sizeof(W.chron));
  free(o);
  Serial.println("migrated save v6 -> v7");
  return true;
}
// ---- v7 -> v8: tribes gained an infamy byte. Streamed (no second copy of the world in memory):
// everything before the tribes and after them is unchanged.
static bool migrateV7(File& f) {
  const size_t tribe7 = offsetof(Tribe, infamy) + 14;                    // old Tribe: no infamy, name right after cells
  const size_t tribe7Aligned = (tribe7 + alignof(Tribe) - 1) / alignof(Tribe) * alignof(Tribe);
  const size_t pre = offsetof(World, t), post = sizeof(World) - offsetof(World, chron);
  if ((size_t)f.size() != pre + tribe7Aligned * MAX_TRIBES + post) {
    Serial.printf("v7 save size %u unexpected\n", (unsigned)f.size());
    return false;
  }
  f.seek(0);
  if (f.read((uint8_t*)&W, pre) != pre) return false;
  for (int k = 0; k < MAX_TRIBES; k++) {
    uint8_t buf[sizeof(Tribe) + 8];
    if (f.read(buf, tribe7Aligned) != tribe7Aligned) return false;
    Tribe& d = W.t[k];
    memset(&d, 0, sizeof(d));
    memcpy(&d, buf, offsetof(Tribe, infamy));
    memcpy(d.name, buf + offsetof(Tribe, infamy), sizeof(d.name));
  }
  if (f.read((uint8_t*)&W + offsetof(World, chron), post) != post) return false;
  W.version = WORLD_VERSION;
  Serial.println("migrated save v7 -> v8");
  return true;
}

// ---- v9 -> v10: tribes gained the larder (grain, vegetables, fruit, barley, hops, flour, ale, wine) and a diet.
// The new fields sit just before the name, so this streams like the v7 migration.
static bool migrateV9(File& f) {
  // in v9 the name came straight after infamy (no padding); in v10 the int16 larder (after a pad byte) sits between
  const size_t prefix = offsetof(Tribe, infamy) + 1;
  const size_t tribe9 = (prefix + 14 + alignof(Tribe) - 1) / alignof(Tribe) * alignof(Tribe);
  const size_t pre = offsetof(World, t), post = sizeof(World) - offsetof(World, chron);
  if ((size_t)f.size() != pre + tribe9 * MAX_TRIBES + post) {
    Serial.printf("v9 save size %u unexpected\n", (unsigned)f.size());
    return false;
  }
  f.seek(0);
  if (f.read((uint8_t*)&W, pre) != pre) return false;
  for (int k = 0; k < MAX_TRIBES; k++) {
    uint8_t buf[sizeof(Tribe) + 8];
    if (f.read(buf, tribe9) != tribe9) return false;
    Tribe& d = W.t[k];
    memset(&d, 0, sizeof(d));
    memcpy(&d, buf, prefix);
    memcpy(d.name, buf + prefix, sizeof(d.name));
  }
  if (f.read((uint8_t*)&W + offsetof(World, chron), post) != post) return false;
  Serial.println("migrated save v9 -> v10");
  return true;
}
// ---- v10/v11 -> v12: tribes gained an iron store, just before the name (streamed like the others)
static bool migrateV11(File& f) {
  const size_t prefix = offsetof(Tribe, iron);  // in v11 the name sat exactly where iron is now
  const size_t tribe11 = (prefix + 14 + alignof(Tribe) - 1) / alignof(Tribe) * alignof(Tribe);
  const size_t pre = offsetof(World, t), post = sizeof(World) - offsetof(World, chron);
  if ((size_t)f.size() != pre + tribe11 * MAX_TRIBES + post) {
    Serial.printf("v11 save size %u unexpected\n", (unsigned)f.size());
    return false;
  }
  f.seek(0);
  if (f.read((uint8_t*)&W, pre) != pre) return false;
  for (int k = 0; k < MAX_TRIBES; k++) {
    uint8_t buf[sizeof(Tribe) + 8];
    if (f.read(buf, tribe11) != tribe11) return false;
    Tribe& d = W.t[k];
    memset(&d, 0, sizeof(d));
    memcpy(&d, buf, prefix);
    memcpy(d.name, buf + prefix, sizeof(d.name));
    if (d.alive && !d.outlaw) d.iron = 10 + d.era * 5;  // the tools and blades they already had
  }
  if (f.read((uint8_t*)&W + offsetof(World, chron), post) != post) return false;
  Serial.println("migrated save v11 -> v12");
  return true;
}

// fields from before crops existed: call them wheat on good soil
static void initFields() {
  for (int i = 0; i < MAP_N; i++) {
    Tile& t = W.tiles[i];
    if ((t.t & TF_MASK) != T_FARM) continue;
    t.t &= ~(TF_PINE | TF_BUSH | TF_ROAD);
    setCrop(t, CR_WHEAT);
    setSoil(t, 2);
  }
}

// ---- v8 -> v9: seasons went from 4 to 12 days. Dates and ages are counted in days, so they're stretched to keep
// everyone the same age and the island on the same date (Y28 Spring day 4 stays Y28 Spring day 4).
static uint32_t newDay(uint32_t d) {  // old 16-day year -> new 48-day year
  const uint32_t oldSeason = 4, oldYear = 16;
  return d / oldYear * DAYS_PER_YEAR + (d % oldYear) / oldSeason * DAYS_PER_SEASON + (d % oldSeason) * (DAYS_PER_SEASON / oldSeason);
}
static void rescaleCalendar() {
  W.tick = newDay(W.tick / TICKS_PER_DAY) * TICKS_PER_DAY + W.tick % TICKS_PER_DAY;
  for (int i = 0; i < MAX_VILLAGERS; i++) W.v[i].ageDays = (uint16_t)(W.v[i].ageDays * 3u > 65535u ? 65535u : W.v[i].ageDays * 3u);
  for (int k = 0; k < MAX_TRIBES; k++) W.t[k].founded = (uint16_t)newDay(W.t[k].founded);
  for (int c = 0; c < CHRON_N; c++) W.chron[c].day = (uint16_t)newDay(W.chron[c].day);
  Serial.println("calendar stretched to 12-day seasons");
}

// ---- v10 -> v11: same layout, but children no longer get their second trait at birth. Today's children let go of
// theirs and will grow into one.
static void youngTraits() {
  for (int i = 0; i < MAX_VILLAGERS; i++) {
    Villager& v = W.v[i];
    if (v.alive && v.ageDays < ADULT_DAYS && v.pers[0] < PT_COUNT) v.pers[1] = PT_YOUNG;
  }
  Serial.println("children's second traits left to their upbringing");
}

bool loadWorld() {
  if (!fsOk) return false;
  const char* path = LittleFS.exists("/world.bin") ? "/world.bin" : (LittleFS.exists("/world.tmp") ? "/world.tmp" : nullptr);
  if (!path) return false;
  File f = LittleFS.open(path, "r");
  if (!f) return false;
  uint32_t hdr[2];
  f.read((uint8_t*)hdr, sizeof(hdr));
  if (hdr[0] == WORLD_MAGIC && hdr[1] >= 6 && hdr[1] <= 9) {
    bool ok;
    if (hdr[1] == 6) ok = migrateV6(f);
    else if (hdr[1] == 7) ok = migrateV7(f);
    else ok = migrateV9(f);  // v8 and v9 share a layout (v8 just has the old calendar)
    f.close();
    if (!ok) {  // never lose an island: keep the old save aside before a new one is made
      LittleFS.remove("/world.bak");
      LittleFS.rename(path, "/world.bak");
      Serial.println("migration failed; old save kept as /world.bak");
      return false;
    }
    if (hdr[1] <= 8) rescaleCalendar();
    initFields();
    youngTraits();
    W.version = WORLD_VERSION;
    return true;
  }
  if (hdr[0] == WORLD_MAGIC && (hdr[1] == 10 || hdr[1] == 11)) {  // v10 and v11 share a layout
    bool ok = migrateV11(f);
    f.close();
    if (!ok) {
      LittleFS.remove("/world.bak");
      LittleFS.rename(path, "/world.bak");
      Serial.println("migration failed; old save kept as /world.bak");
      return false;
    }
    if (hdr[1] == 10) youngTraits();
    W.version = WORLD_VERSION;
    return true;
  }
  if (hdr[0] == WORLD_MAGIC && hdr[1] != WORLD_VERSION) {
    f.close();
    LittleFS.remove("/world.bak");
    LittleFS.rename(path, "/world.bak");
    Serial.printf("unknown save version %u; kept as /world.bak\n", (unsigned)hdr[1]);
    return false;
  }
  if (f.size() != sizeof(W)) { f.close(); Serial.println("save file size mismatch, starting fresh"); return false; }
  if (hdr[0] != WORLD_MAGIC || hdr[1] != WORLD_VERSION) { f.close(); Serial.println("save version mismatch"); return false; }
  f.seek(0);
  size_t n = f.read((uint8_t*)&W, sizeof(W));
  f.close();
  return n == sizeof(W);
}
