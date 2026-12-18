// MiniWorld - shared types, constants and cross-module API
#pragma once
#include <stdint.h>
#include <string.h>
#include <stdlib.h>

// ---------------------------------------------------------------- screen
#define SCREEN_W 320
#define SCREEN_H 240
#define HUD_H 12
#define VIEW_H (SCREEN_H - HUD_H)
#define TILE 8

// ---------------------------------------------------------------- world size
#define MAP_W 96
#define MAP_H 96
#define MAP_N (MAP_W * MAP_H)

#define MAX_TRIBES 7                 // tile ownership has 3 bits: at most 7 (6 settlements + outlaw bands)
#define MAX_SETTLEMENTS 6
#define MAX_BANDS 2
#define MAX_VILLAGERS 400            // (saves before v16 held 300)
#define MAX_BUILDINGS 250            // building index + 1 must fit a byte
#define MAX_ANIMALS 72
#define VPATH_MAX 40
#define CHRON_N 40
#define TRIBE_POP_CAP 80

// ---------------------------------------------------------------- time
#define TICKS_PER_SEC 5
#define TICKS_PER_DAY 900            // 3 min per day at 1x
#define DAYS_PER_SEASON 12
#define DAYS_PER_YEAR 48             // 2.4 h per year at 1x
#define SEASON_SCALE 3               // seasons are 3x longer than the original 4-day ones: per-year odds are divided by this
#define SCAN_PERIOD 30               // ticks per full rolling tile scan
#define YEARS(n) ((n) * DAYS_PER_YEAR)
#define ADULT_DAYS YEARS(12)
#define APPRENTICE_DAYS YEARS(9)   // children start light work at 9
#define ELDER_DAYS YEARS(52)

enum Season { SPRING, SUMMER, AUTUMN, WINTER };

// ---------------------------------------------------------------- tiles
enum Terrain : uint8_t { T_DEEP, T_WATER, T_SAND, T_GRASS, T_FOREST, T_HILL, T_MOUNTAIN, T_FARM, T_ASH, T_FIRE, T_COUNT };
#define TF_MASK 0x0F
#define TF_RESERVED 0x10
#define TF_PINE 0x20
#define TF_BUSH 0x40
#define TF_ROAD 0x80   // paved road (Road building tech)
#define TF_IRRIG TF_PINE  // on a field: irrigated (fed by water nearby)

#define CROP_RIPE 200
#define CROP_BLIGHT 255

struct Tile {
  uint8_t t;     // terrain | flags
  uint8_t res;   // resource / growth / timer
  uint8_t bld;   // building index + 1
  uint8_t meta;  // bits 0-2 owner (tribe+1), bits 3-7 path wear (on farm fields: bits 3-5 crop, 6-7 soil)
};

// ---- fields: what grows there and how good the soil is (packed into meta, where grass keeps its path wear)
enum Crop { CR_FALLOW, CR_WHEAT, CR_BARLEY, CR_HOPS, CR_TURNIP, CR_CARROT, CR_CABBAGE, CR_BEET, CR_COUNT };
inline uint8_t cropOf(const Tile& t) { return (t.meta >> 3) & 7; }
inline uint8_t soilOf(const Tile& t) { return t.meta >> 6; }   // 0 exhausted .. 3 rich
inline void setCrop(Tile& t, int c) { t.meta = (uint8_t)((t.meta & ~0x38) | ((c & 7) << 3)); }
inline void setSoil(Tile& t, int s) { t.meta = (uint8_t)((t.meta & 0x3F) | ((s < 0 ? 0 : (s > 3 ? 3 : s)) << 6)); }
const char* cropName(int c);
// food groups for a varied diet
enum FoodGroup { FG_GRAIN, FG_VEG, FG_FRUIT, FG_MEAT, FG_FISH, FG_COUNT };

// ---------------------------------------------------------------- buildings
enum BType : uint8_t { B_NONE, B_CENTER, B_TENT, B_HUT, B_HOUSE, B_STORE, B_WELL, B_WORKSHOP, B_MARKET, B_TEMPLE, B_TOWER,
                       B_CLINIC, B_HOSPITAL, B_SCHOOL, B_PASTURE, B_DOCK, B_RUIN, B_BARRACKS, B_LIBRARY, B_BATHHOUSE,
                       B_JAIL, B_DUNGEON, B_GUARDHOUSE, B_HIDEOUT,
                       B_GRANARY, B_WINDMILL, B_BAKERY, B_BREWERY, B_WINERY, B_TAVERN, B_ORCHARD, B_MINE,
                       // water: towers (buckets for fires), the aqueduct (running water) and sewers (plumbing)
                       B_WATERTOWER, B_AQUEDUCT, B_SEWER,
                       // entertainment
                       B_DANCEHALL, B_PIT, B_THEATRE, B_BROTHEL, B_ARENA,
                       // the church: a city's temple, rebuilt in glory with the church's own gold
                       B_CATHEDRAL,
                       B_MONASTERY,  // a holy order's house, out past the town (needs a cathedral)
                       B_COUNT };
#define JAIL_CELLS 6
#define DUNGEON_CELLS 20
struct Building {
  uint8_t type, tribe, x, y;
  uint8_t progress;  // 0..100 (100 = complete)
  uint8_t hp;        // 0..100 condition: weather, age and fire wear it down, builders mend it
  uint8_t ntype;     // upgrade target (B_NONE if not upgrading)
  uint8_t age;       // days as ruin; orchards: age; mines: what is left of the vein
  uint8_t fire;      // 0 or burning intensity 1..12
  uint8_t pad;       // orchards: apples left on the trees this autumn; mines: 1 = a gold vein
};
inline bool isStoneB(uint8_t t) {
  return t == B_CENTER || t == B_HOUSE || t == B_WELL || t == B_TEMPLE || t == B_TOWER || t == B_HOSPITAL ||
         t == B_BARRACKS || t == B_BATHHOUSE || t == B_JAIL || t == B_DUNGEON || t == B_GUARDHOUSE ||
         t == B_WATERTOWER || t == B_AQUEDUCT || t == B_SEWER || t == B_THEATRE || t == B_ARENA || t == B_CATHEDRAL;
}
// city life, recomputed daily (not saved): clean water 0..100 %, people per 10 tiles of town, entertainment cheer
int waterOf(int k);
int densityOf(int k);
int funOf(int k);
bool goldenAge(int k);
int reachOf(int k);
void cityMetricsAll();  // (after loading a save)

// ---------------------------------------------------------------- villagers
enum Job : uint8_t { J_NONE, J_FARMER, J_WOOD, J_MINER, J_BUILDER, J_FISHER, J_HUNTER, J_GATHER, J_TRADER, J_ELDER, J_CHILD,
                     J_DOCTOR, J_SURGEON, J_TEACHER, J_PRIEST, J_HERDER, J_SMITH, J_SOLDIER, J_SCHOLAR,
                     J_GUARD, J_JAILOR, J_BANDIT, J_MILLER, J_BAKER, J_BREWER, J_INNKEEPER, J_FORESTER,
                     J_MONK,  // a brother of the town's holy order: what they do depends on the spirit
                     J_COUNT };
enum VState : uint8_t { S_IDLE, S_TOWORK, S_WORK, S_DELIVER, S_GOHOME, S_SLEEP, S_WANDER, S_TRADE_GO, S_TRADE_BACK,
                        S_MIGRATE, S_RAID_GO, S_RAID_BACK, S_FESTIVAL, S_SCHOOL,
                        S_JAILED,   // in a cell or held captive (hidden; home = the jail / hideout)
                        S_DUEL,     // walking to / standing in a trial by combat
                        S_AMBUSH,   // bandit closing in on a traveller (aux = villager)
                        S_ESCORT,   // guarding a traveller (aux = villager)
                        S_ATSEA,    // out on a fishing boat (hidden; the boat carries them)
                        S_PILGRIM,  // on pilgrimage (aux = the spirit whose holy site; task 0 going, 1 praying, 2 home)
                        S_COUNT };
#define EDU_EDUCATED 40   // edu points a child needs to grow up "educated"
enum Res : uint8_t { R_NONE, R_FOOD, R_WOOD, R_STONE, R_FISH, R_PELT, R_GRAIN, R_VEG, R_FRUIT, R_ALE, R_WINE, R_BARLEY,
                     R_HOPS, R_IRON, R_COUNT };
// villager task codes shared by the sim and the activity text
#define TASK_FIRE 20     // fighting a fire (aux = building)
#define TASK_REPAIR 10   // mending a building (aux = building)
#define TASK_BLIGHT 4    // burning blighted crops
#define TASK_PATROL 97   // soldier on watch
#define TASK_HUNTWOLF 1  // hunter/soldier after a wolf

#define VF_FEMALE 1
#define VF_SICK 2
#define VF_HIDDEN 4
#define VF_IMMUNE 8
#define VF_FLIP 16
#define VF_STRANGER 32   // castaway still looking for a tribe
#define VF_JAILED 64     // a convict: in a cell, or being marched to one
#define VF_CAPTIVE 128   // held by outlaws for ransom (tribe = their own people, aux = the band)

struct Villager {
  uint8_t alive, tribe, flags, job, state;
  uint8_t x, y, nx, ny, sub;
  uint8_t tx, ty;
  uint8_t carry, carryAmt;
  uint8_t health, hunger;
  uint8_t home;       // building index + 1
  uint8_t timer;
  uint8_t sickDays;
  uint8_t aux2;       // job to return to / misc
  uint8_t pathLen, pathPos;
  uint8_t stuck;
  uint8_t task;       // sub-task for current job
  uint8_t edu;        // schooling received (>= EDU_EDUCATED = educated)
  uint8_t pers[2];    // two personality traits (Pers), never equal or opposed; a child's second is PT_YOUNG
  uint8_t cold;       // nights spent without heat this winter
  uint8_t sentence;   // days left in a cell (or until a ransom is due)
  uint8_t served;     // days spent in captivity so far
  uint8_t purse;      // personal wealth: bribes, champions, pardons
  uint8_t notoriety;  // crimes on record; bandits: their gear
  uint8_t house;      // noble or merchant house + 1 (0 = common folk)
  uint8_t kinPad;
  uint16_t aux;       // trade/raid tribe, patient (villager), prey (animal), building
  uint16_t partner;   // spouse: villager index + 1
  uint16_t seed;
  uint16_t ageDays;
  uint16_t mother, father;  // villager index + 1 (check with parentOf: slots get reused)
  uint8_t path[VPATH_MAX];
};

// personality traits (two per villager)
enum Pers { PT_NURTURING, PT_SLY, PT_STRONG, PT_CURIOUS, PT_PIOUS, PT_BRAVE, PT_LAZY, PT_DILIGENT, PT_GREEDY,
            PT_QUARREL, PT_CHARMING, PT_CLEVER, PT_HARDY, PT_SICKLY, PT_RESTLESS, PT_GREEN,
            PT_RECKLESS, PT_CALCULATED, PT_EMPATHIC, PT_SOCIOPATH, PT_OPTIMIST, PT_PESSIMIST, PT_PATIENT, PT_IMPATIENT,
            PT_PRINCIPLED, PT_DEVIOUS, PT_COUNT };
#define PT_YOUNG 255   // second trait not formed yet: upbringing decides it when the child comes of age
inline bool hasPers(const Villager& v, int p) { return v.pers[0] == p || v.pers[1] == p; }
const char* persName(uint8_t p);
int persOpposite(int p);                                     // the opposing trait, or -1
void rollTraits(Villager& c, const Villager* mom, const Villager* dad);
int compat(const Villager& a, const Villager& b);            // how well two people get along (-8..+6)
int talent(const Villager& v, int job);                      // -4..+4 aptitude for a job from personality
void ensureTraits();                                         // repair villagers with missing/invalid traits
int woodlotOf(int k);                                        // forest tiles on a tribe's own land (recounted daily)
void comeOfAge(Villager& v);                                 // form the second trait from the child's upbringing
// ---------------------------------------------------------------- fishing boats (in RAM only: a boat at sea when the
// island is saved simply comes home; its fisher steps ashore at the dock)
#define MAX_BOATS 8
struct Boat {
  uint8_t active, phase;  // phase 0 rowing out, 1 fishing, 2 heading home
  uint8_t gx, gy, hx, hy; // fishing ground / harbour water tile
  uint8_t catchAmt;
  uint16_t dock, crew, timer;
  int16_t px, py;         // world pixels
};
extern Boat g_boats[MAX_BOATS];
bool boatOut(int dockIdx);  // the dock's boat is at sea

// ---------------------------------------------------------------- animals
enum AType : uint8_t { A_DEER, A_BOAR, A_SHEEP, A_WOLF, A_BEAR, A_COUNT };
// home: pasture building + 1 (sheep) / days since the last meal (wolves)
struct Animal { uint8_t alive, type, x, y, nx, ny, sub, timer, flip, home; };

// ---------------------------------------------------------------- technology
enum Tech { TC_STONEWORK, TC_HERBALISM, TC_HUSBANDRY, TC_WRITING, TC_MASONRY, TC_IRRIGATION, TC_BOATS, TC_THEOLOGY,
            TC_CURRENCY, TC_SMITHING, TC_MEDICINE, TC_ROADS, TC_ASTRONOMY, TC_ENGINEERING,
            TC_PRESERVATION, TC_TANNING, TC_ROTATION, TC_MYSTICISM, TC_ALCHEMY, TC_OCCULT, TC_WEAPONRY, TC_TACTICS,
            TC_FORTIFY, TC_SANITATION, TC_LAW, TC_MILLING, TC_BREWING, TC_AQUEDUCTS, TC_PLUMBING, TC_DRAMA, TC_COUNT };
// fields of study: scholars favour one, according to their personality
enum Field { FL_FOOD, FL_CRAFT, FL_LORE, FL_WAR, FL_COUNT };
struct TechInfo { const char* name; uint16_t cost; uint32_t prereq; uint8_t field; const char* unlocks; };
extern const TechInfo techInfo[TC_COUNT];
const char* fieldName(int f);
int interestOf(const Villager& v);   // the field a villager would rather study

// ---------------------------------------------------------------- leaders & faith
enum Trait { TR_TRADER, TR_BUILDER, TR_HOTHEAD, TR_HEALER, TR_SCHOLAR, TR_PIOUS, TR_COUNT };
enum Deity { DE_SUN, DE_SEA, DE_FOREST, DE_STORM, DE_MOON, DE_EARTH, DE_COUNT };
const char* traitName(uint8_t t);
const char* deityName(uint8_t d);
const char* leaderTitle(uint8_t era);
const char* rulerTitle(int tribe);   // the tribe's leader: Elder .. Mayor, Lord/Lady with vassals, King/Queen with the crown
int vassalCount(int tribe);

// ---------------------------------------------------------------- tribes
struct Tribe {
  uint8_t alive, color, era, parent;
  uint8_t cx, cy, centerB, happiness;
  int16_t food, wood, stone, aptitude;
  uint16_t knowledge, founded;
  uint16_t trades, births, deaths, peakPop;
  uint8_t project;
  uint8_t tradeCd, raidCd, exodusCd;
  uint8_t outbreak, famine, settled, festival;
  uint8_t pop, adults, housing, farms;
  uint32_t techs;       // bitmask of Tech
  uint16_t research;    // progress on current research
  uint8_t researching;  // Tech id or 255
  uint8_t trait;        // leader's Trait
  uint16_t leader;      // villager index + 1
  uint8_t deity, devotion, roads, liege;  // liege: overlord tribe + 1 (0 = independent)
  int16_t pelts;
  uint8_t filth, crime;   // 0..100, recomputed daily
  uint8_t cold;           // households left without heat last night
  uint8_t repairs;        // buildings in poor repair
  uint8_t fireB;          // a building of ours on fire (index + 1)
  uint8_t soldiers;       // soldiers on the rolls
  uint8_t threat;         // days since raiders or wolves were last seen nearby (255 = long ago)
  uint8_t fireNews;       // low byte of the day fire was last reported (keeps the chronicle readable)
  // ---- law & outlaws
  uint8_t outlaw;         // 1: an outlaw band (no territory; centerB = its hideout)
  uint8_t corruption;     // 0..100: how easily justice is bought (recomputed daily)
  uint16_t gold;          // treasury (settlement) / loot (band)
  uint16_t duelA, duelB;  // a trial by combat: the accused (or their champion) vs the town's champion (villager + 1)
  uint16_t duelFor;       // the convict whose fate rides on the duel (villager + 1)
  uint8_t duelTimer;      // half-hours until the duel is fought
  uint8_t banditHits;     // days since bandits last struck us (255 = long ago)
  uint8_t prisoners;      // in our cells (recounted daily)
  uint8_t cells;          // capacity of our jail / dungeon
  uint8_t infamy;         // 0..100 slow-moving reputation for crime and corruption (mostly a city's curse)
  // ---- land & harvest: raw stores feed the kitchen (T.food) each day; drinks are made from them
  int16_t grain, veg, fruit, barley, hops, flour, ale, wine;
  uint16_t eaten[FG_COUNT];  // what the town has been eating lately, by food group (fades daily)
  uint8_t variety;           // food groups making up a real share of the diet (0..5)
  uint8_t harvestYear;       // low byte of the year the harvest festival was last held
  // ---- mines
  int16_t iron;              // tools for the smiths, arms for the soldiers and guards
  char name[14];
};
inline bool hasTech(const Tribe& T, int t) { return (T.techs >> t) & 1; }
inline bool isTown(int k);   // a living settlement (not an outlaw band)

struct Chron { uint16_t day; uint8_t tribe; uint8_t x, y; char text[43]; };

struct Settings { uint8_t speed, zoom, sound, bright, tour, pad[3]; };
// history: one sample a season; col = the town's colour + 1 (0 = no town in that slot), so a reused slot shows
// as a different town
#define HIST_N 160
#define MILE_N 40
struct HistSample { uint8_t pop[MAX_TRIBES]; uint8_t col[MAX_TRIBES]; };
// a noble or merchant house: founded by a ruler or a fortune, carried on by the children
#define MAX_HOUSES 24
struct House {
  char name[11];      // empty = free slot
  uint8_t tribe;      // where it was founded
  uint8_t honor;      // deeds and reigns (prestige also counts living members and their wealth)
  uint8_t rulers;     // how many of its blood have held a throne
  uint16_t founded;   // day
};

#define WORLD_MAGIC 0x4D575244u
#define WORLD_VERSION 17u
#define FAITH_MAX 20   // the god's faith limit, +5 for each cathedral on the island (see faithMax)

struct World {
  uint32_t magic, version, seed, rng;
  uint32_t tick;
  uint16_t rainTicks, droughtDays;
  uint8_t faith, chronHead, chronCount;
  uint8_t hunted;         // band + 1 with a bounty on its captain: the towns set their feuds aside to hunt it
  uint8_t crown;          // tribe + 1 whose ruler is monarch of the whole island
  uint8_t bitter;         // this winter is a bitter one (hearths burn twice the wood)
  uint16_t stormTicks;    // a storm is raging
  int8_t rel[MAX_TRIBES][MAX_TRIBES];
  Settings set;
  uint32_t totalBirths, totalDeaths, totalTrades;
  Tile tiles[MAP_N];
  Building b[MAX_BUILDINGS];
  Villager v[MAX_VILLAGERS];
  Animal a[MAX_ANIMALS];
  Tribe t[MAX_TRIBES];
  Chron chron[CHRON_N];
  // ---- families & dynasties
  House houses[MAX_HOUSES];
  uint8_t dynasty[MAX_TRIBES];  // the house (+1) that holds each town's throne
  // ---- history: each town's population every season (40 years), and the island's milestones
  uint16_t histSeason;          // season number of the newest sample
  uint8_t histHead, histCount, mileHead, mileCount;
  HistSample hist[HIST_N];
  Chron mile[MILE_N];
  // ---- v15: peace after a war, and a city's golden age
  uint8_t truce[MAX_TRIBES];    // days no one may march on this town (after it threw off a lord)
  uint8_t golden[MAX_TRIBES];   // 1: a flourishing city in its golden age
  uint8_t plague[MAX_TRIBES];   // 1: this town's outbreak is a great plague
  uint8_t reach[MAX_TRIBES];    // territory radius around B_CENTER (6..14; 0 = init on load)
  uint8_t reachCd[MAX_TRIBES];  // consecutive days pop has been too low to hold current reach
  uint8_t spare[11];            // reserved (zero): room for small additions without a migration
  // ---- v17: the church
  struct alignas(4) Church {
    uint16_t coffers[MAX_TRIBES];   // the temple's own treasury: tithes and offerings
    uint8_t clergy[MAX_TRIBES];     // 0..100: the priests' sway over the town
    uint8_t strife[MAX_TRIBES];     // days the clergy and an impious ruler have been at odds
    uint8_t holyWar[MAX_TRIBES];    // town + 1 this one has declared a holy war on
    uint8_t warDays[MAX_TRIBES];    // how long that holy war has gone on
    uint8_t pilgrimCd[MAX_TRIBES];  // days until the town sends pilgrims again
    uint8_t siteX[DE_COUNT], siteY[DE_COUNT];  // each spirit's holy site (255 = none on this island)
    uint8_t zeal[MAX_TRIBES];       // 1: the town burns with zeal (on at 78% devotion and a strong clergy, off below 65%)
    uint8_t steadfast[MAX_TRIBES];  // days a newly converted town holds to its new faith before it can be swayed again
    uint8_t spare[6];
  } ch;
};
extern World W;
static_assert(sizeof(W.reach) + sizeof(W.reachCd) + sizeof(W.spare) == 25, "World spare size");
inline bool houseAlive(int h) { return h >= 0 && h < MAX_HOUSES && W.houses[h].name[0]; }
const Villager* parentOf(const Villager& c, bool mother);  // null if unknown, or the slot has been reused
bool siblings(const Villager& a, const Villager& b);
void makeHouseName(uint32_t seed, char* out);              // out >= 11 chars
void foundRulingHouses();                                    // old saves: each sitting ruler founds a house
void seedMilestones();                                       // old saves: turning points from the chronicle
inline bool isTown(int k) { return k >= 0 && k < MAX_TRIBES && W.t[k].alive && !W.t[k].outlaw; }
inline bool isBand(int k) { return k >= 0 && k < MAX_TRIBES && W.t[k].alive && W.t[k].outlaw; }

// ---------------------------------------------------------------- inline helpers
inline uint32_t curDay() { return W.tick / TICKS_PER_DAY; }
inline uint32_t dayTick() { return W.tick % TICKS_PER_DAY; }
inline float dayFrac() { return (float)dayTick() / TICKS_PER_DAY; }
inline int curSeason() { return (curDay() / DAYS_PER_SEASON) % 4; }
inline int curYear() { return curDay() / DAYS_PER_YEAR + 1; }
inline int dayOfSeason() { return curDay() % DAYS_PER_SEASON + 1; }
inline bool stormYear() { return curYear() % 4 == 0; }   // every fourth year is wet and stormy
inline bool inMap(int x, int y) { return x >= 0 && y >= 0 && x < MAP_W && y < MAP_H; }
inline Tile& tileAt(int x, int y) { return W.tiles[y * MAP_W + x]; }
inline uint8_t terr(int x, int y) { return W.tiles[y * MAP_W + x].t & TF_MASK; }
inline void setTerr(int x, int y, uint8_t t) { Tile& q = tileAt(x, y); q.t = (q.t & ~(TF_MASK | TF_PINE | TF_BUSH | TF_ROAD)) | t; }
inline uint8_t owner(int x, int y) { return W.tiles[y * MAP_W + x].meta & 7; }
inline uint8_t wear(int x, int y) { return W.tiles[y * MAP_W + x].meta >> 3; }
inline bool isWater(uint8_t t) { return t == T_DEEP || t == T_WATER; }
extern bool g_snowbound;  // winter: snow closes the mountain passes (refreshed every tick)
inline bool passable(int x, int y) {
  if (!inMap(x, y)) return false;
  uint8_t t = terr(x, y);
  return !(t == T_DEEP || t == T_WATER || t == T_FIRE || (t == T_MOUNTAIN && g_snowbound));
}
inline bool isNight() { float f = dayFrac(); return f < 0.20f || f >= 0.86f; }
inline int ageYears(const Villager& v) { return v.ageDays / DAYS_PER_YEAR; }
inline int iabs(int a) { return a < 0 ? -a : a; }
inline int imin(int a, int b) { return a < b ? a : b; }
inline int imax(int a, int b) { return a > b ? a : b; }
inline int iclamp(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline int cheb(int x0, int y0, int x1, int y1) { return imax(iabs(x0 - x1), iabs(y0 - y1)); }

// ---------------------------------------------------------------- rng (deterministic, saved)
uint32_t rnd();
inline int rndi(int n) { return n <= 1 ? 0 : (int)(rnd() % (uint32_t)n); }
inline bool chance(int permille) { return rndi(1000) < permille; }
uint32_t hash32(uint32_t x);

// ---------------------------------------------------------------- names
void makeTribeName(uint16_t seed, char* out);
void makeBandName(uint16_t seed, char* out);     // "Red Knives", "Ash Hoods" ...
void villagerName(const Villager& v, char* out);   // out >= 12 chars
const char* jobName(uint8_t job);
const char* eraName(uint8_t era);
const char* seasonName(int s);
const char* buildingName(uint8_t type);
void villagerActivity(const Villager& v, char* out, int n);

// ---------------------------------------------------------------- worldgen / sim
void generateWorld(uint32_t seed);
void simTick();
void simFastForwardDays(int days);
int spawnVillager(int tribe, int x, int y, int ageDays);
int countAlive();
void tribeCounts();
void chronicle(int tribe, int x, int y, const char* fmt, ...);
void milestone(int tribe, int x, int y, const char* fmt, ...);  // a chronicle entry the History screen keeps
int  findTribeAt(int tx, int ty);   // owner or nearest center within range, -1 none

// ---- the church (sim.cpp)
void placeHolySites();                 // a new island, or a save from before v17
int holySiteAt(int x, int y);          // the spirit whose holy site is here, or -1
const char* siteName(int deity);       // "Storm Peak" ...
int siteHolder(int deity);             // the town whose lands hold that site (-1 none); refreshed daily
bool zealous(int k);                   // devout, with the priests in charge: intolerant, and ready for holy war
int faithMax();                        // the god's faith limit: 20, +5 for each cathedral (at most 40)
int godPowerCostAt(int p, int tx, int ty);  // powers cast at a holy site cost half
int orderOf(int k);                    // the spirit whose holy order keeps a monastery in this town, or -1
void testFoundOrders();                // balance tests only: every town with a cathedral founds its order at once
const char* orderName(int deity);      // "Storm Guard" ...

// god powers
enum GodPower { GP_RAIN, GP_BLESS, GP_HEAL, GP_BOLT, GP_GROW, GP_PLAGUE, GP_EXODUS, GP_SETTLE, GP_COUNT };
extern const char* const godPowerName[GP_COUNT];
extern const uint8_t godPowerCost[GP_COUNT];
bool godPower(int p, int tx, int ty, char* msg, int n);

// pathfinding
bool pathInit();

// ---------------------------------------------------------------- effects / ui hooks (render.cpp / ui.cpp)
enum FxType { FX_SMOKE, FX_SPARKLE, FX_HEART, FX_SPLASH, FX_LEAF, FX_EMBER, FX_DUST, FX_SKULL, FX_COIN, FX_BOLT };
void fxSpawn(int type, int wx, int wy);           // world art-pixel coords
inline void fxTile(int type, int tx, int ty) { fxSpawn(type, tx * TILE + 4, ty * TILE + 4); }
bool tileOnScreen(int tx, int ty);
void uiOnVillagerDied(int idx);
extern int g_follow;   // followed villager or -1
extern volatile uint32_t g_flash;  // screen flash frames

// ---------------------------------------------------------------- audio
enum Sfx { SFX_TAP, SFX_BIRTH, SFX_DEATH, SFX_TRADE, SFX_ERA, SFX_PLAGUE, SFX_TRIBE, SFX_THUNDER, SFX_BLESS,
           SFX_HEAL, SFX_CHOP, SFX_MINE, SFX_BIRD, SFX_CRICKET, SFX_BUILD, SFX_FIRE, SFX_SPLASH, SFX_MENU, SFX_COUNT };
void audioInit();
void sfx(int id);
void audioSetRain(bool on);
void audioSetVolume(int level);   // 0 off, 1 low, 2 med, 3 high

// ---------------------------------------------------------------- the SD card archive (sdcard.cpp; all optional)
void sdLog(int tribe, const char* text, bool milestone);  // every chronicle entry, in full
void sdHistory();                                         // a season's population sample
void sdNote(const char* text);                            // a line about the archive itself
void sdTick(uint32_t nowMs);                              // main loop: flush the log, back up each new year
void sdMirror();   // after each save: a copy on the card (saves/latest.bin)
bool sdRecover();  // boot without a save: put the last island's copy back on the chip
bool sdReady();
extern bool g_sdQuiet;                                    // balance tests don't go in the island's archive

// ---------------------------------------------------------------- persistence
bool saveWorld();
bool loadWorld();
void persistInit();
