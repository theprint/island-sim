// World persistence on the internal flash (LittleFS). The SD card is not needed (each save is copied there when one is in).
#include <Arduino.h>
#include <LittleFS.h>
#include "game.h"
#include <stddef.h>

static bool fsOk = false;
#define OLD_VILLAGERS 300  // every save before v16 held 300 villagers
static size_t alignUp(size_t n, size_t a) { return (n + a - 1) / a * a; }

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
  if (ok) sdMirror();  // and a copy on the SD card, if there is one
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
  Villager6 v[OLD_VILLAGERS];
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
  for (int i = 0; i < OLD_VILLAGERS; i++) {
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
// ---- v7..v12: streamed (no second copy of the world in memory). Everything before the villagers is unchanged;
// the villagers are in the v12 layout (no lineage yet); the tribes are in the layout of their version: `prefix`
// bytes that match today's Tribe, then the name at `namePos`; and the houses at the end are new.
struct Villager12 {
  uint8_t alive, tribe, flags, job, state;
  uint8_t x, y, nx, ny, sub;
  uint8_t tx, ty;
  uint8_t carry, carryAmt;
  uint8_t health, hunger;
  uint8_t home, timer, sickDays, aux2, pathLen, pathPos, stuck, task, edu;
  uint8_t pers[2];
  uint8_t cold, sentence, served, purse, notoriety;
  uint16_t aux, partner, seed, ageDays;
  uint8_t path[VPATH_MAX];
};
static bool migrateStream(File& f, int ver, size_t prefix, size_t namePos, size_t tribeSize) {
  const size_t pre = offsetof(World, v);
  const size_t posA = pre + OLD_VILLAGERS * sizeof(Villager12);
  const size_t posT0 = posA + sizeof(W.a);
  const size_t posT = (posT0 + alignof(Tribe) - 1) / alignof(Tribe) * alignof(Tribe);
  size_t end = posT + tribeSize * MAX_TRIBES + sizeof(W.chron);
  end = (end + alignof(World) - 1) / alignof(World) * alignof(World);
  if ((size_t)f.size() != end) {
    Serial.printf("v%d save size %u, expected %u\n", ver, (unsigned)f.size(), (unsigned)end);
    return false;
  }
  f.seek(0);
  if (f.read((uint8_t*)&W, pre) != pre) return false;
  memset(W.v, 0, sizeof(W.v));
  for (int i = 0; i < OLD_VILLAGERS; i++) {
    Villager12 s;
    if (f.read((uint8_t*)&s, sizeof(s)) != sizeof(s)) return false;
    Villager& d = W.v[i];
    memset(&d, 0, sizeof(d));
    memcpy(&d, &s, offsetof(Villager12, notoriety) + 1);  // identical leading fields
    d.aux = s.aux; d.partner = s.partner; d.seed = s.seed; d.ageDays = s.ageDays;
    memcpy(d.path, s.path, VPATH_MAX);
  }
  if (f.read((uint8_t*)W.a, sizeof(W.a)) != sizeof(W.a)) return false;
  f.seek(posT);
  for (int k = 0; k < MAX_TRIBES; k++) {
    uint8_t buf[sizeof(Tribe) + 8];
    if (tribeSize > sizeof(buf) || f.read(buf, tribeSize) != tribeSize) return false;
    Tribe& d = W.t[k];
    memset(&d, 0, sizeof(d));
    memcpy(&d, buf, prefix);
    memcpy(d.name, buf + namePos, sizeof(d.name));
    if (ver <= 11 && d.alive && !d.outlaw) d.iron = 10 + d.era * 5;  // the tools and blades they already had
  }
  if (f.read((uint8_t*)W.chron, sizeof(W.chron)) != sizeof(W.chron)) return false;
  memset((uint8_t*)&W + offsetof(World, houses), 0, sizeof(W) - offsetof(World, houses));  // houses, history: new
  Serial.printf("migrated save v%d -> v%u\n", ver, (unsigned)WORLD_VERSION);
  return true;
}
// ---- v13..v15: today's layout, but with room for only 300 villagers, and each newer version appended a little
// at the very end (v14 the history, v15 truces, golden ages and plagues). Everything up to the villagers is read as
// is, then the 300 villagers, the animals, and from the tribes on whatever that version had; the rest is new.
constexpr size_t v15Size() {
  return ((offsetof(World, v) + OLD_VILLAGERS * sizeof(Villager) + sizeof(Animal) * MAX_ANIMALS + alignof(Tribe) - 1) /
              alignof(Tribe) * alignof(Tribe) + offsetof(World, spare) + sizeof(World::spare) - offsetof(World, t) +
          alignof(World) - 1) / alignof(World) * alignof(World);
}
static_assert(v15Size() == 73380, "a v15 save (the last with 300 villagers) is 73380 bytes");
// v16 -> v17: the church was added at the end, so a v16 save is the start of today's world
static_assert(offsetof(World, ch) == 81980, "a v16 save is 81980 bytes: the church starts right after it");
static bool migrateV16(File& f) {
  const size_t n = offsetof(World, ch);
  if ((size_t)f.size() != n) { Serial.printf("v16 save size %u, expected %u\n", (unsigned)f.size(), (unsigned)n); return false; }
  f.seek(0);
  if (f.read((uint8_t*)&W, n) != n) return false;
  memset((uint8_t*)&W + n, 0, sizeof(W) - n);
  Serial.printf("migrated save v16 -> v%u (the church)\n", (unsigned)WORLD_VERSION);
  return true;
}
static bool migrateV300(File& f, int ver) {
  const size_t fromT = offsetof(World, t);
  size_t tail = ver == 13 ? offsetof(World, dynasty) + sizeof(W.dynasty) - fromT
              : ver == 14 ? offsetof(World, truce) - fromT
                          : offsetof(World, spare) + sizeof(W.spare) - fromT;
  const size_t pre = offsetof(World, v);
  const size_t posA = pre + OLD_VILLAGERS * sizeof(Villager);
  const size_t posT = alignUp(posA + sizeof(W.a), alignof(Tribe));
  const size_t end = alignUp(posT + tail, alignof(World));
  if ((size_t)f.size() != end) {
    Serial.printf("v%d save size %u, expected %u\n", ver, (unsigned)f.size(), (unsigned)end);
    return false;
  }
  f.seek(0);
  if (f.read((uint8_t*)&W, pre) != pre) return false;
  memset(W.v, 0, sizeof(W.v));
  const size_t vb = OLD_VILLAGERS * sizeof(Villager);
  if (f.read((uint8_t*)W.v, vb) != vb) return false;
  if (f.read((uint8_t*)W.a, sizeof(W.a)) != sizeof(W.a)) return false;
  f.seek(posT);
  if (f.read((uint8_t*)&W.t, tail) != tail) return false;
  memset((uint8_t*)&W + fromT + tail, 0, sizeof(W) - fromT - tail);
  Serial.printf("migrated save v%d -> v%u (room for %d villagers)\n", ver, (unsigned)WORLD_VERSION, MAX_VILLAGERS);
  return true;
}
static size_t oldTribeSize(size_t namePos) { return (namePos + 14 + alignof(Tribe) - 1) / alignof(Tribe) * alignof(Tribe); }
static bool migrateOld(File& f, int ver) {
  size_t prefix, namePos;
  if (ver == 7) { prefix = offsetof(Tribe, infamy); namePos = prefix; }            // before infamy
  else if (ver <= 9) { prefix = offsetof(Tribe, infamy) + 1; namePos = prefix; }   // before the larder
  else if (ver <= 11) { prefix = offsetof(Tribe, iron); namePos = prefix; }        // before iron
  else return migrateStream(f, ver, offsetof(Tribe, name), offsetof(Tribe, name), sizeof(Tribe));  // v12: tribes as today
  return migrateStream(f, ver, prefix, namePos, oldTribeSize(namePos));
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
  if (hdr[0] == WORLD_MAGIC && hdr[1] >= 6 && hdr[1] < WORLD_VERSION) {
    int ver = (int)hdr[1];
    bool ok = ver == 6 ? migrateV6(f) : (ver == 16 ? migrateV16(f) : (ver >= 13 ? migrateV300(f, ver) : migrateOld(f, ver)));
    f.close();
    if (!ok) {  // never lose an island: keep the old save aside before a new one is made
      LittleFS.remove("/world.bak");
      LittleFS.rename(path, "/world.bak");
      Serial.println("migration failed; old save kept as /world.bak");
      return false;
    }
    if (ver <= 8) rescaleCalendar();   // 12-day seasons
    if (ver <= 9) initFields();        // crops
    if (ver <= 10) youngTraits();      // upbringing
    if (ver <= 12) foundRulingHouses();  // families & dynasties
    if (ver <= 13) seedMilestones();     // history
    if (ver <= 16) placeHolySites();     // the church: each spirit's holy site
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
