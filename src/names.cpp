// Names, labels and small text helpers
#include "game.h"
#include <stdio.h>

uint32_t rnd() {
  uint32_t x = W.rng;
  x ^= x << 13; x ^= x >> 17; x ^= x << 5;
  W.rng = x ? x : 0x9E3779B9u;
  return W.rng;
}

uint32_t hash32(uint32_t x) {
  x ^= x >> 16; x *= 0x7feb352dU; x ^= x >> 15; x *= 0x846ca68bU; x ^= x >> 16;
  return x;
}

static const char* const tPre[] = {"Moss", "Ash", "Red", "Stone", "Wind", "Sun", "Raven", "Elk", "Salt", "Fern", "Mist",
                                   "Thorn", "Oak", "Storm", "Amber", "Heron", "Briar", "Cold", "Gull", "Willow", "Ember", "Hare"};
static const char* const tSuf[] = {"ford", "vale", "holm", "mere", "stead", "crag", "wick", "haven", "brook", "fell",
                                   "moor", "dell", "reach", "hollow"};

void makeTribeName(uint16_t seed, char* out) {
  uint32_t h = hash32(seed * 7919u + 17);
  snprintf(out, 14, "%s%s", tPre[h % (sizeof(tPre) / sizeof(tPre[0]))],
           tSuf[(h >> 8) % (sizeof(tSuf) / sizeof(tSuf[0]))]);
}

void makeBandName(uint16_t seed, char* out) {
  static const char* const a[] = {"Red", "Ash", "Night", "Grey", "Black", "Bone", "Mud", "Iron", "Crow", "Thorn", "Rust"};
  static const char* const b[] = {"Knives", "Hoods", "Crows", "Wolves", "Boars", "Blades", "Masks", "Rats", "Fangs"};
  uint32_t h = hash32(seed * 31337u + 5);
  snprintf(out, 14, "%s %s", a[h % 11], b[(h >> 8) % 9]);
}

void makeHouseName(uint32_t seed, char* out) {
  static const char* const a[] = {"Raven", "Ash", "Oak", "Grey", "Black", "Stone", "Wolf", "Thorn", "Hawk", "Elm",
                                  "Frost", "Gold", "Briar", "Storm", "Red", "Hart", "Fern", "Dun", "Wynd", "Sel"};
  static const char* const b[] = {"wood", "mere", "ford", "helm", "crest", "vale", "holt", "wick", "burn", "more",
                                  "cliff", "hold", "brook", "well", "ton", "ley"};
  uint32_t h = hash32(seed * 2654435761u + 17);
  snprintf(out, 11, "%s%s", a[h % 20], b[(h >> 8) % 16]);
}

static const char* const vA[] = {"Ka", "Ri", "To", "El", "An", "Mo", "Sa", "Bri", "Du", "Tor", "Ul", "Fen", "Ida", "Ash",
                                 "Ny", "Os", "Ve", "Lu", "Har", "Ma", "Ro", "Si", "Gre", "Ev"};
static const char* const vB[] = {"ra", "n", "lin", "ma", "rik", "ta", "ro", "li", "dan", "wyn", "na", "sa", "mir", "do",
                                 "ri", "la", "ven", "is", "go", "th"};
static const char* const vC[] = {"", "", "", "a", "n", "e", "o", "s", "", "ia", "en", "us"};

void villagerName(const Villager& v, char* out) {
  uint32_t h = hash32(v.seed * 2654435761u + 3);
  snprintf(out, 12, "%s%s%s", vA[h % 24], vB[(h >> 6) % 20], vC[(h >> 12) % 12]);
  out[11] = 0;
}

const char* jobName(uint8_t job) {
  static const char* const n[J_COUNT] = {"Idler", "Farmer", "Woodcutter", "Miner", "Builder", "Fisher",
                                         "Hunter", "Gatherer", "Trader", "Elder", "Child",
                                         "Doctor", "Surgeon", "Teacher", "Priest", "Herder", "Smith",
                                         "Soldier", "Scholar", "Guard", "Jailor", "Bandit", "Miller", "Baker", "Brewer",
                                         "Innkeeper", "Forester", "Monk"};
  return job < J_COUNT ? n[job] : "?";
}
const char* eraName(uint8_t era) {
  static const char* const n[] = {"Camp", "Hamlet", "Village", "Town", "City"};
  return era < 5 ? n[era] : "?";
}
const char* seasonName(int s) {
  static const char* const n[] = {"Spring", "Summer", "Autumn", "Winter"};
  return n[s & 3];
}
const char* buildingName(uint8_t type) {
  static const char* const n[B_COUNT] = {"-", "Hall", "Tent", "Hut", "House", "Storehouse", "Well",
                                         "Workshop", "Market", "Temple", "Tower", "Clinic", "Hospital",
                                         "School", "Pasture", "Dock", "Ruins", "Barracks", "Library", "Bathhouse",
                                         "Jail", "Dungeon", "Guardhouse", "Hideout", "Granary", "Windmill", "Bakery",
                                         "Brewery", "Winery", "Tavern", "Orchard", "Mine", "Water tower",
                                         "Aqueduct", "Sewers", "Dance hall", "Fight pit", "Theatre", "Brothel",
                                         "Arena", "Cathedral", "Monastery"};
  return type < B_COUNT ? n[type] : "?";
}

const char* cropName(int c) {
  static const char* const n[CR_COUNT] = {"fallow", "wheat", "barley", "hops", "turnips", "carrots", "cabbage", "beets"};
  return c >= 0 && c < CR_COUNT ? n[c] : "?";
}

const char* fieldName(int f) {
  static const char* const n[FL_COUNT] = {"farming", "crafts", "lore", "war"};
  return f >= 0 && f < FL_COUNT ? n[f] : "?";
}

// what each trait draws a mind towards (-1: no particular pull)
int interestOf(const Villager& v) {
  static const int8_t pull[PT_COUNT] = {
      FL_LORE /*nurturing: healing*/, FL_LORE /*sly: secrets*/, FL_WAR /*strong*/, FL_LORE /*curious*/,
      FL_LORE /*pious*/, FL_WAR /*brave*/, -1 /*lazy*/, FL_CRAFT /*diligent*/, FL_CRAFT /*greedy*/,
      FL_WAR /*quarrelsome*/, FL_CRAFT /*charming*/, FL_CRAFT /*clever*/, FL_FOOD /*hardy*/, FL_LORE /*sickly*/,
      FL_WAR /*restless*/, FL_FOOD /*green*/, FL_WAR /*reckless*/, FL_CRAFT /*calculated*/, FL_LORE /*empathic*/,
      FL_WAR /*sociopath*/, FL_FOOD /*optimist*/, FL_LORE /*pessimist: the occult*/, FL_FOOD /*patient*/,
      FL_WAR /*impatient*/, FL_CRAFT /*principled: law*/, FL_LORE /*devious: the occult*/};
  int a = v.pers[0] < PT_COUNT ? pull[v.pers[0]] : -1, b = v.pers[1] < PT_COUNT ? pull[v.pers[1]] : -1;
  if (a < 0) return b < 0 ? (int)(hash32(v.seed) % FL_COUNT) : b;
  if (b < 0 || a == b) return a;
  return (v.seed & 1) ? a : b;
}

int vassalCount(int k) {
  int n = 0;
  for (int i = 0; i < MAX_TRIBES; i++) n += W.t[i].alive && !W.t[i].outlaw && W.t[i].liege == k + 1;
  return n;
}

const char* rulerTitle(int k) {
  if (k < 0 || k >= MAX_TRIBES) return "Elder";
  const Tribe& T = W.t[k];
  bool fem = T.leader && (W.v[T.leader - 1].flags & VF_FEMALE);
  if (T.outlaw) return "Captain";
  if (W.crown == k + 1) return fem ? "Queen" : "King";
  if (vassalCount(k)) return fem ? "Lady" : "Lord";
  return leaderTitle(T.era);
}

const char* persName(uint8_t p) {
  static const char* const n[PT_COUNT] = {"Nurturing", "Sly", "Strong", "Curious", "Pious", "Brave", "Lazy", "Diligent",
                                          "Greedy", "Quarrelsome", "Charming", "Clever", "Hardy", "Sickly", "Restless",
                                          "Green-thumbed", "Reckless", "Calculated", "Empathic", "Sociopath", "Optimist",
                                          "Pessimist", "Patient", "Impatient", "Principled", "Devious"};
  return p < PT_COUNT ? n[p] : "?";
}

int persOpposite(int p) {
  static const int8_t opp[PT_COUNT] = {
      -1, -1, -1, -1, -1, -1, PT_DILIGENT, PT_LAZY, -1, -1, -1, -1, PT_SICKLY, PT_HARDY, -1, -1,
      PT_CALCULATED, PT_RECKLESS, PT_SOCIOPATH, PT_EMPATHIC, PT_PESSIMIST, PT_OPTIMIST, PT_IMPATIENT, PT_PATIENT,
      PT_DEVIOUS, PT_PRINCIPLED};
  return p >= 0 && p < PT_COUNT ? opp[p] : -1;
}

const char* traitName(uint8_t t) {
  static const char* const n[TR_COUNT] = {"Trader", "Builder", "Hothead", "Healer", "Scholar", "Pious"};
  return t < TR_COUNT ? n[t] : "?";
}
const char* deityName(uint8_t d) {
  static const char* const n[DE_COUNT] = {"Sun", "Sea", "Forest", "Storm", "Moon", "Earth"};
  return d < DE_COUNT ? n[d] : "?";
}
const char* leaderTitle(uint8_t era) {
  static const char* const n[] = {"Elder", "Chief", "Chief", "Mayor", "Mayor"};
  return era < 5 ? n[era] : "Mayor";
}

void villagerActivity(const Villager& v, char* out, int n) {
  char partner[14] = "";
  if ((v.state == S_TRADE_GO || v.state == S_TRADE_BACK || v.state == S_RAID_GO || v.state == S_RAID_BACK) &&
      v.aux < MAX_TRIBES)
    strncpy(partner, W.t[v.aux].name, 13);
  if (!v.alive) { snprintf(out, n, "Rests in peace"); return; }
  switch (v.state) {
    case S_SLEEP: snprintf(out, n, (v.flags & VF_SICK) ? "Sleeping fitfully" : "Sleeping"); return;
    case S_GOHOME: snprintf(out, n, "Heading home"); return;
    case S_ATSEA: snprintf(out, n, "Out at sea in the boat"); return;
    case S_DELIVER: {
      static const char* const r[R_COUNT] = {"", "food", "wood", "stone", "fish", "pelts", "grain", "vegetables", "apples",
                                             "ale", "wine", "barley", "hops", "iron ore"};
      snprintf(out, n, "Hauling %d %s", v.carryAmt, r[v.carry < R_COUNT ? v.carry : 0]);
      return;
    }
    case S_TRADE_GO: snprintf(out, n, "Off to trade at %s", partner); return;
    case S_TRADE_BACK: snprintf(out, n, "Returning from %s", partner); return;
    case S_JAILED:
      if (v.flags & VF_CAPTIVE) snprintf(out, n, "Held for ransom (%d days)", v.sentence);
      else snprintf(out, n, "In a cell, %d days to go", v.sentence);
      return;
    case S_DUEL: snprintf(out, n, "Trial by combat!"); return;
    case S_PILGRIM:
      if (v.aux >= DE_COUNT) {  // a missionary
        const char* town = v.aux - DE_COUNT < MAX_TRIBES ? W.t[v.aux - DE_COUNT].name : "?";
        snprintf(out, n, v.task == 0 ? "Off to preach in %s" : (v.task == 1 ? "Preaching in %s" : "Home from %s"), town);
        return;
      }
      snprintf(out, n, v.task == 0 ? "On pilgrimage to the %s" : (v.task == 1 ? "Praying at the %s" : "Home from the %s"),
               siteName(v.aux % DE_COUNT));
      return;
    case S_AMBUSH: snprintf(out, n, "Lying in ambush"); return;
    case S_ESCORT: snprintf(out, n, "Riding escort"); return;
    case S_MIGRATE:
      if (v.flags & VF_CAPTIVE) snprintf(out, n, "Dragged off by bandits!");
      else if (v.flags & VF_JAILED) snprintf(out, n, "Marched off in chains");
      else if (v.flags & VF_STRANGER) snprintf(out, n, "Castaway, seeking people");
      else if (v.ageDays < ADULT_DAYS && v.job == J_CHILD && v.aux2 == 77) snprintf(out, n, "Carried off by raiders!");
      else snprintf(out, n, "Seeking new lands");
      return;
    case S_RAID_GO: snprintf(out, n, "Raiding %s!", partner); return;
    case S_RAID_BACK: snprintf(out, n, "Fleeing with loot"); return;
    case S_FESTIVAL: snprintf(out, n, "Celebrating"); return;
    case S_SCHOOL: snprintf(out, n, "At school"); return;
    case S_WANDER:
      if (v.task == 99) snprintf(out, n, "Napping in the shade");
      else if (v.task == 98) snprintf(out, n, "Nursing a black eye");
      else if (v.task == TASK_PATROL) snprintf(out, n, v.job == J_GUARD ? "Walking the beat" : "Keeping watch");
      else if (v.task == 93) snprintf(out, n, "Lurking in the woods");
      else if (v.task == 91) snprintf(out, n, "Drinking at the tavern");
      else if (v.task == 92) snprintf(out, n, "Guarding the loot");
      else if (v.task == 96) snprintf(out, n, "Sheltering from the storm");
      else if (v.task == 95) snprintf(out, n, "Licking wolf bites");
      else if (v.job == J_CHILD) snprintf(out, n, "Playing");
      else if (v.job == J_ELDER) snprintf(out, n, "Telling old stories");
      else if (v.flags & VF_SICK) snprintf(out, n, "Feeling feverish");
      else snprintf(out, n, "Strolling");
      return;
    default: break;
  }
  bool going = v.state == S_TOWORK;
  if (v.task == TASK_FIRE && (v.state == S_TOWORK || v.state == S_WORK)) {
    snprintf(out, n, going ? "Running to a fire!" : "Fighting the fire!");
    return;
  }
  switch (v.job) {
    case J_FARMER:
      if (v.task == 1) snprintf(out, n, going ? "Off to harvest" : "Harvesting grain");
      else if (v.task == 2) snprintf(out, n, going ? "Off to sow seeds" : "Sowing seeds");
      else if (v.task == 3) snprintf(out, n, going ? "Off to till a field" : "Tilling new field");
      else if (v.task == TASK_BLIGHT) snprintf(out, n, going ? "Off to the blighted field" : "Burning blighted crops");
      else if (v.task == 5) snprintf(out, n, going ? "Off to the orchard" : "Picking apples");
      else snprintf(out, n, "Tending the fields");
      return;
    case J_WOOD: snprintf(out, n, going ? "Looking for trees" : "Chopping a tree"); return;
    case J_MINER:
      if (v.task == 1) snprintf(out, n, going ? "Off to the mine" : "Down the mine");
      else snprintf(out, n, going ? "Walking to the hills" : "Breaking stone");
      return;
    case J_BUILDER:
      if (v.task == TASK_REPAIR) snprintf(out, n, going ? "Off to make repairs" : "Mending a building");
      else if (v.task == 6) snprintf(out, n, going ? "Off to fix the road" : "Laying cobbles");
      else if (v.task == 9) snprintf(out, n, going ? "Fetching timber" : "Felling timber");
      else if (v.task == 8) snprintf(out, n, going ? "Fetching stone" : "Quarrying stone");
      else snprintf(out, n, going ? "Off to building site" : "Building");
      return;
    case J_FISHER:
      if (v.task == 6) snprintf(out, n, "Off to the boat");
      else if (v.task == 5) snprintf(out, n, going ? "Off to the dock" : "Fishing from the dock");
      else snprintf(out, n, going ? "Walking to the shore" : "Fishing");
      return;
    case J_HUNTER: snprintf(out, n, v.task == TASK_HUNTWOLF ? "Tracking a wolf" : (going ? "Stalking game" : "Hunting")); return;
    case J_SOLDIER: snprintf(out, n, v.task == TASK_HUNTWOLF ? "Hunting a wolf" : (going ? "Off to drill" : "Drilling with spears")); return;
    case J_SCHOLAR: snprintf(out, n, going ? "Off to the library" : "Studying old texts"); return;
    case J_GUARD: snprintf(out, n, going ? "Off to the guardhouse" : "Keeping the peace"); return;
    case J_JAILOR: snprintf(out, n, going ? "Off to the jail" : "Rattling the keys"); return;
    case J_BANDIT: snprintf(out, n, "Sharpening a knife"); return;
    case J_MILLER: snprintf(out, n, going ? "Off to the windmill" : "Grinding flour"); return;
    case J_BAKER: snprintf(out, n, going ? "Off to the bakery" : "Baking bread"); return;
    case J_BREWER: snprintf(out, n, going ? "Off to the brewhouse" : (v.task == 1 ? "Pressing apples" : "Brewing ale")); return;
    case J_INNKEEPER: snprintf(out, n, going ? "Off to the tavern" : "Pouring ale"); return;
    case J_FORESTER:
      if (v.task == 1) snprintf(out, n, going ? "Marking old trees" : "Thinning the woods");
      else snprintf(out, n, going ? "Off to the woodlot" : "Planting saplings");
      return;
    case J_GATHER:
      if (v.task == 7) snprintf(out, n, going ? "Walking to the shore" : "Fishing");
      else snprintf(out, n, going ? "Looking for berries" : "Picking berries");
      return;
    case J_ELDER: snprintf(out, n, "Resting old bones"); return;
    case J_DOCTOR:
      if (v.task == 1) snprintf(out, n, going ? "Visiting a patient" : "Treating a patient");
      else snprintf(out, n, going ? "Off to the clinic" : "Mixing herbal remedies");
      return;
    case J_SURGEON: snprintf(out, n, going ? "Off to the hospital" : "Caring for patients"); return;
    case J_TEACHER: snprintf(out, n, going ? "Off to school" : "Teaching the children"); return;
    case J_PRIEST: snprintf(out, n, going ? "Off to the temple" : "Leading the prayers"); return;
    case J_HERDER: snprintf(out, n, going ? "Off to the pasture" : "Tending the sheep"); return;
    case J_SMITH: snprintf(out, n, going ? "Off to the forge" : "Forging tools"); return;
    case J_MONK: {
      int o = orderOf(v.tribe);
      if (o == DE_SUN && v.task == 1) { snprintf(out, n, going ? "Visiting the sick" : "Nursing the sick"); return; }
      if (o == DE_FOREST && v.task == 0) { snprintf(out, n, going ? "Off to the woods" : "Planting saplings"); return; }
      if (o == DE_STORM && v.task == TASK_HUNTWOLF) { snprintf(out, n, "Hunting a wolf"); return; }
      static const char* const at[DE_COUNT] = {"Brewing herbal cures", "Praying for sailors", "Tending the herb garden",
                                               "Drilling with staves", "Copying old books", "Carving stone"};
      snprintf(out, n, going ? "Off to the monastery" : (o >= 0 ? at[o] : "Praying"));
      return;
    }
    case J_CHILD: snprintf(out, n, "Playing"); return;
    default: snprintf(out, n, "Thinking"); return;
  }
}
