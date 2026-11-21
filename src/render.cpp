// Pixel-art renderer: palette-indexed art, banded framebuffer, particles, weather, day/night
#include <Arduino.h>
#include <math.h>
#include "render.h"
#include "font5x7.h"

uint32_t g_frame = 0;
volatile uint32_t g_flash = 0;

// =====================================================================================  palette
enum {
  P_TRANS, P_OUT, P_WHITE, P_LGREY, P_GREY, P_DGREY, P_BROWN, P_DBROWN, P_STRAW, P_GOLD, P_RED, P_ORANGE, P_FLAME,
  P_SKIN, P_SKIN2, P_HAIR, P_TRIBE, P_TRIBED, P_CREAM, P_DEEP, P_WATER, P_WAVE, P_SHALLOW, P_SAND, P_SANDD,
  P_GRASS1, P_GRASS2, P_GRASS3, P_LEAF, P_LEAFD, P_PINE, P_PINED, P_TRUNK, P_HILL, P_HILLD, P_ROCK, P_SNOW,
  P_SOIL, P_SOILD, P_CROP, P_WHEAT, P_BLIGHT, P_ASH, P_BERRY, P_PATH, P_SICK, P_WINDOW, P_DEER, P_WAVE2,
  P_DEEPW, P_BLOND, P_BLACK, P_AUBURN, P_FOAM, NPAL
};
static const char PCHARS[NPAL + 1] = ".kwLgGbByYrofpPhTtcDuvUsS123eEnNqmMR*dOCWxa+izljVQHKAF";

struct RGB { uint8_t r, g, b; };
static const RGB BASE[NPAL] = {
    {0, 0, 0},       {28, 24, 32},    {240, 240, 232}, {176, 176, 180}, {130, 130, 138}, {80, 80, 92},
    {140, 92, 52},   {88, 56, 34},    {214, 184, 96},  {246, 206, 64},  {196, 48, 40},   {242, 136, 36},
    {255, 224, 96},  {232, 184, 144}, {176, 116, 80},  {70, 44, 30},    {200, 60, 60},   {140, 40, 40},
    {222, 212, 182}, {24, 52, 112},   {44, 96, 170},   {130, 180, 230}, {58, 128, 190},  {222, 204, 146},
    {194, 172, 112}, {84, 164, 64},   {58, 134, 50},   {124, 194, 84},  {64, 152, 58},   {38, 112, 42},
    {30, 110, 64},   {16, 72, 44},    {104, 66, 38},   {150, 130, 96},  {112, 94, 68},   {168, 168, 170},
    {244, 248, 255}, {120, 78, 46},   {90, 56, 32},    {100, 180, 60},  {232, 196, 72},  {96, 64, 90},
    {64, 60, 58},    {210, 36, 70},   {176, 146, 98},  {130, 196, 96},  {60, 70, 92},    {164, 112, 62},
    {130, 180, 230}, {50, 84, 150},   {214, 170, 80},  {36, 30, 34},    {156, 72, 40},   {230, 240, 250},
};
#define NCOLORS 9  // 7 for settlements, 2 drab ones for outlaw bands
static const RGB TRIBE_C[NCOLORS][2] = {
    {{214, 64, 64}, {150, 36, 40}},   {{64, 120, 230}, {36, 72, 150}},  {{236, 176, 40}, {168, 112, 20}},
    {{160, 92, 214}, {100, 52, 140}}, {{236, 236, 236}, {164, 164, 176}}, {{40, 184, 172}, {20, 120, 114}},
    {{240, 120, 172}, {170, 70, 110}},
    {{96, 90, 84}, {52, 48, 46}},     {{110, 96, 60}, {64, 54, 34}},
};

static uint16_t pal[MAX_TRIBES + 1][NPAL];  // swapped, tinted, per tribe (+ neutral)
static uint16_t palUI[NPAL];                // swapped, untinted neutral (for UI icons)
static uint8_t charIdx[128];

uint16_t tribeColor(int k) {
  if (k < 0 || k >= MAX_TRIBES) return RGB565(150, 140, 130);
  const RGB& c = TRIBE_C[W.t[k].color % NCOLORS][0];
  return RGB565(c.r, c.g, c.b);
}
uint16_t paletteColor(int ci) {  // a tribe colour by index (for towns that may be long gone)
  const RGB& c = TRIBE_C[ci % NCOLORS][0];
  return RGB565(c.r, c.g, c.b);
}
uint16_t tribeColorDark(int k) {
  if (k < 0 || k >= MAX_TRIBES) return RGB565(100, 92, 86);
  const RGB& c = TRIBE_C[W.t[k].color % NCOLORS][1];
  return RGB565(c.r, c.g, c.b);
}

static RGB lerpRGB(RGB a, RGB b, float t) {
  return {(uint8_t)(a.r + (b.r - a.r) * t), (uint8_t)(a.g + (b.g - a.g) * t), (uint8_t)(a.b + (b.b - a.b) * t)};
}

static float g_light = 1;  // 0 night .. 1 day

static void buildPalettes() {
  RGB base[NPAL];
  memcpy(base, BASE, sizeof(base));
  int s = curSeason();
  // seasonal colours: grass, leaves, pine, hills
  static const RGB grass[4][3] = {
      {{96, 178, 70}, {66, 146, 54}, {140, 206, 92}},
      {{84, 160, 60}, {58, 130, 46}, {124, 190, 80}},
      {{156, 150, 62}, {124, 118, 50}, {186, 172, 84}},
      {{218, 226, 234}, {186, 198, 214}, {244, 248, 252}},
  };
  static const RGB leaf[4][2] = {
      {{98, 184, 76}, {52, 132, 52}},
      {{60, 150, 56}, {34, 108, 40}},
      {{224, 132, 40}, {172, 80, 32}},
      {{226, 232, 240}, {150, 138, 126}},
  };
  float dayInSeason = (curDay() % DAYS_PER_SEASON + dayFrac()) / DAYS_PER_SEASON;
  int ns = (s + 1) & 3;
  float blend = dayInSeason > 0.75f ? (dayInSeason - 0.75f) * 4.0f * 0.5f : 0;  // ease into next season
  for (int i = 0; i < 3; i++) base[P_GRASS1 + i] = lerpRGB(grass[s][i], grass[ns][i], blend);
  for (int i = 0; i < 2; i++) base[P_LEAF + i] = lerpRGB(leaf[s][i], leaf[ns][i], blend);
  if (W.droughtDays && s == SUMMER)
    for (int i = 0; i < 3; i++) base[P_GRASS1 + i] = lerpRGB(base[P_GRASS1 + i], grass[AUTUMN][i], 0.6f);
  if (s == WINTER) {
    base[P_PINE] = {196, 216, 214};
    base[P_HILL] = {200, 200, 206};
    base[P_HILLD] = {150, 152, 164};
    base[P_SAND] = {226, 222, 206};
    base[P_SOIL] = {150, 132, 120};
    base[P_SOILD] = {116, 96, 86};
    base[P_SHALLOW] = {74, 136, 186};
    base[P_TRUNK] = {90, 64, 48};
  }
  // water shimmer by palette cycling
  int ph = (g_frame / 16) & 3;
  RGB shallow = base[P_SHALLOW], deep = base[P_DEEP];
  base[P_WAVE] = (ph == 0 || ph == 1) ? RGB{132, 186, 232} : shallow;
  base[P_WAVE2] = (ph == 2 || ph == 3) ? RGB{132, 186, 232} : shallow;
  base[P_DEEPW] = (ph & 1) ? RGB{52, 90, 156} : deep;
  base[P_FOAM] = (ph == 1 || ph == 2) ? RGB{236, 244, 252} : RGB{150, 196, 230};
  // fire flicker
  if ((g_frame / 4) & 1) { RGB t = base[P_ORANGE]; base[P_ORANGE] = base[P_FLAME]; base[P_FLAME] = t; }

  // lighting
  float f = dayFrac();
  float L;
  if (f < 0.18f) L = 0;
  else if (f < 0.28f) L = (f - 0.18f) / 0.10f;
  else if (f < 0.78f) L = 1;
  else if (f < 0.88f) L = 1 - (f - 0.78f) / 0.10f;
  else L = 0;
  g_light = L;
  float warm = sinf(L * 3.14159f) * 0.22f;
  float fr = (0.28f + 0.72f * L) * (1 + warm), fg = (0.32f + 0.68f * L) * (1 + warm * 0.3f), fb = (0.52f + 0.48f * L) * (1 - warm * 0.4f);
  if (W.stormTicks) { fr *= 0.62f; fg *= 0.66f; fb *= 0.78f; }
  else if (W.rainTicks) { fr *= 0.80f; fg *= 0.82f; fb *= 0.88f; }
  RGB win = L < 0.5f ? RGB{255, 214, 110} : RGB{58, 66, 88};

  for (int p = 0; p <= MAX_TRIBES; p++) {
    RGB b2[NPAL];
    memcpy(b2, base, sizeof(b2));
    if (p < MAX_TRIBES) { b2[P_TRIBE] = TRIBE_C[W.t[p].color % NCOLORS][0]; b2[P_TRIBED] = TRIBE_C[W.t[p].color % NCOLORS][1]; }
    else { b2[P_TRIBE] = {150, 140, 130}; b2[P_TRIBED] = {100, 92, 86}; }
    for (int i = 0; i < NPAL; i++) {
      RGB c = b2[i];
      bool glow = (i == P_ORANGE || i == P_FLAME || i == P_WINDOW);
      int r, g, bl;
      if (i == P_WINDOW) { r = win.r; g = win.g; bl = win.b; }
      else if (glow) { r = c.r; g = c.g; bl = c.b; }
      else { r = (int)(c.r * fr); g = (int)(c.g * fg); bl = (int)(c.b * fb); }
      pal[p][i] = swap16(RGB565(imin(r, 255), imin(g, 255), imin(bl, 255)));
      if (p == MAX_TRIBES) palUI[i] = swap16(RGB565(base[i].r, base[i].g, base[i].b));
    }
  }
}

// =====================================================================================  art
struct Spr { uint8_t w, h; uint8_t* px; };

static Spr makeSpr(const char* const* rows, int h) {
  Spr s;
  s.w = strlen(rows[0]); s.h = h;
  s.px = (uint8_t*)malloc(s.w * s.h);
  for (int y = 0; y < h; y++) {
    int len = strlen(rows[y]);
    for (int x = 0; x < s.w; x++) {
      char ch = x < len ? rows[y][x] : '.';
      s.px[y * s.w + x] = charIdx[(uint8_t)ch & 127];
    }
    if (len != s.w) Serial.printf("sprite row length mismatch: '%s'\n", rows[y]);
  }
  return s;
}
#define MK(a) makeSpr(a, sizeof(a) / sizeof(a[0]))

static const char* const A_TENT[] = {"........", "...kk...", "..kTTk..", "..TTtT..", ".TTTttT.", ".TTkktTT", "TTTkktTT", "tttkkttt"};
static const char* const A_HUT[] = {"...yy...", "..yyyy..", ".yyYyyy.", "yyyyyYyy", "BBBBBBBB", ".bblbTb.", ".bbbkkb.", ".bbbkkb."};
static const char* const A_HOUSE[] = {"...TT.G.", "..TTTTG.", ".TTTTTT.", "TTTTTTTT", "tttttttt", ".clcclcc", ".cccckkc", ".cccckkc"};
static const char* const A_STORE[] = {"..BBBB..", ".BbbbbB.", "BbbbbbbB", "BBBBBBBB", "bbkkkkbb", "bbkBBkbb", "bbkBBkbb", "bbkkkkbb"};
static const char* const A_WELL[] = {".BBBBBB.", "..B..B..", "..B..B..", "..BqqB..", ".gggggg.", ".gQDQDg.", ".gggggg.", "........"};
static const char* const A_WORKSHOP[] = {"......G.", "..TTTTG.", ".TTTTTTT", "TTTTTTTT", "tttttttt", ".bbbbbbb", ".bkkbgGb", ".bkkbbGb"};
static const char* const A_MARKET[] = {"TwTwTwTw", "TwTwTwTw", "tttttttt", ".b....b.", ".bW+oub.", ".bbbbbb.", ".b....b.", ".b....b."};
static const char* const A_TEMPLE[] = {"...YY...", "...YY...", "..cTTc..", "..cTTc..", ".cccccc.", "TTTTTTTT", "tttttttt",
                                       ".cGcGcGc", ".cGcGcGc", ".ccckkcc", ".ccckkcc", "cccccccc"};
static const char* const A_TOWER[] = {"...T....", "...Tt...", "...k....", "..g.g.g.", "..ggggg.", "...gGg..", "...glg..",
                                      "...gGg..", "...ggg..", "...gkg..", "..ggggg.", "..GGGGG."};
static const char* const A_RUIN[] = {"........", "........", ".g....G.", ".gG..gG.", ".gGa.gG.", "ggGaagGa", "aGgaGgaa", "........"};
static const char* const A_SCAFF[] = {"b......b", "bbbbbbbb", "b.b..b.b", "b..bb..b", "bbbbbbbb", "b.b..b.b", "b..bb..b", "bbbbbbbb"};
static const char* const A_FOUND[] = {"........", "........", "........", "........", "........", "........", "gGgGgGgG", "GgGgGgGg"};
static const char* const A_CAMP[] = {"T.......", "TT......", "Tt......", "k.......", "k...o...", "k..ofo..", "k.BofoB.", "k.BBBBB."};
static const char* const A_LONG[] = {"T.......", "TT......", "k..yy...", "k.yyyy..", "kyyyyyy.", "yyyyyyyy", "bbbbbbbb", "bTblkbTb", "bbbbkbbb"};
static const char* const A_HALL[] = {"...T....", "...TT...", "...k....", "..TTTT..", ".TTTTTT.", "TTTTTTTT", "cccccccc", "clcTTclc", "ccckkccc", "ccckkccc"};
static const char* const A_KEEP[] = {"....TT..", "....Tt..", "....k...", "gg.gg.gg", "gggggggg", "gGgggGgg", "ggglgggg",
                                     "gggggggg", "gGgggGgg", "gggkkggg", "gggkkggg", "GGGGGGGG"};
static const char* const A_CASTLE[] = {"..T......T..", "..TT.....TT.", "..k......k..", "g.g.g..g.g.g", "ggggg..ggggg", "gGlgg..gGlgg",
                                       "gggggTTggggg", "ggggTTTTgggg", "gGggggggggGg", "ggggkkkkgggg", "gggkkkkkkggg", "GGGkkkkkkGGG"};
static const char* const A_TREE[] = {"..eEe...", ".eeeeEe.", "eeeeeeeE", "eEeeeeEE", "eeeeeEEE", ".EeeEEE.", "..EEEE..", "...qq...", "...qq...", "..qqqq.."};
static const char* const A_PINE[] = {"...nN...", "...nN...", "..nnNN..", "..nnNN..", ".nnnNNN.", ".nnnNNN.", "nnnnNNNN", "..NNNN..", "...qq...", "...qq..."};
static const char* const A_SAPLING[] = {".eE..", "eeeE.", ".eEE.", "..q..", "..q.."};
static const char* const A_PSAP[] = {"..n..", ".nnN.", "nnNNN", "..q..", "..q.."};
static const char* const A_STUMP[] = {".bb.", "qBBq", "qqqq"};
static const char* const A_BUSH[] = {".EEE..", "EeEeE.", "EEeEEE", ".EEEE."};
static const char* const A_FIRE[] = {"...f....", "..fo..f.", "..ofo.o.", ".ofofoof", ".offfoo.", "ofrfofro", "orrfrrfo", ".rrorro."};
static const char* const A_SPROUT[] = {"........", ".C..C..C", "........", ".C..C..C", "........", "C..C..C.", "........", "C..C..C."};
static const char* const A_GROW[] = {".C.C.C.C", ".C.C.C.C", "........", "C.C.C.C.", "C.C.C.C.", "........", ".C.C.C.C", ".C.C.C.C"};
static const char* const A_RIPE[] = {"WY.WY.WY", ".W..W..W", ".C..C..C", "YW.YW.YW", "W..W..W.", "C..C..C.", ".WY.WY.W", "..W..W.."};
static const char* const A_BLIGHT[] = {".x...x..", "xOx.x.x.", "....x...", ".x.xOx.x", "x....x..", "..x.....", ".xOx..x.", "..x....."};
static const char* const A_CLINIC[] = {"...TT...", "..TTTT..", ".TTTTTT.", "tttttttt", ".cwrwcl.", ".crrrcc.", ".cwrwkc.", ".ccccKc."};
static const char* const A_HOSPITAL[] = {".TTTTTT.", "TTTTTTTT", "wwwwwwww", "wlwwrwlw", "wwwrrrww", "wlwwrwlw", "wwwwwwww",
                                         "wlwkkwlw", "wwwkkwww"};
static const char* const A_SCHOOL[] = {"....Y...", "...TTT..", "..TTTTT.", ".TTTTTTT", "tttttttt", ".clclclc", ".cccccc.", ".ccckkc."};
static const char* const A_PASTURE[] = {"b..b..b.", "BBBBBBBB", "b......b", "B......B", "b......b", "B......B", "b..b..b.", "BBBBBBBB"};
static const char* const A_DOCK[] = {"........", "........", "bbbbbbbb", "BqBqBqBq", "bbbbbbbb", "BqBqBqBq", "q..q..q.", "q..q..q."};
static const char* const A_BOAT[] = {"...w...", "...ww..", "...q...", "bbbbbbb", ".BBBBB."};
static const char* const A_SHEEP0[] = {".www.", "wwwwk", "wwww.", ".k.k."};
static const char* const A_SHEEP1[] = {".www.", "wwwwk", "wwww.", "k..k."};
static const char* const A_DEER0[] = {"....B.", "....jk", "wjjjjj", ".jjjj.", ".B..B."};
static const char* const A_DEER1[] = {"....B.", "....jk", "wjjjjj", ".jjjj.", "..BB.."};
static const char* const A_BOAR0[] = {".GG..", "GGGGG", "GGGGk", ".k.k."};
static const char* const A_BOAR1[] = {".GG..", "GGGGG", "GGGGk", "k..k."};
static const char* const A_WOLF0[] = {"g.....", "gg..gk", ".ggggg", ".gGGg.", ".G..G."};
static const char* const A_WOLF1[] = {"g.....", "gg..gk", ".ggggg", ".gGGg.", "G....G"};
static const char* const A_BARRACKS[] = {"T......T", "TT....TT", "gggggggg", "gGgggGgg", "gggTTggg", "ggTttTgg", "gggkkggg",
                                         "GGGkkGGG"};
static const char* const A_LIBRARY[] = {"...cc...", "..cccc..", ".cccccc.", "TTTTTTTT", "c.c.c.c.", "clclclcl", "c.ckkc.c",
                                        "cccckkcc"};
static const char* const A_BATH[] = {"..g..g..", "...gg...", "gggggggg", "gUUUUUUg", "gUvUUvUg", "gUUUUUUg", "gggggggg",
                                     "........"};
static const char* const A_FLAME[] = {"..f.....", ".fof..f.", ".ofo.fo.", "ofrfofro", ".rrorr.."};
static const char* const A_JAIL[] = {"..TTTT..", ".gggggg.", "gGgGgGgg", "gkgkgkgg", "gGgGgGgg", "gggggggg", "gkGgGgkg",
                                     "ggGkkGgg", "GGGkkGGG"};
static const char* const A_DUNGEON[] = {"T........T", "TT......TT", "GgGgGgGgGg", "GggggggggG", "GgkGkGkgGG", "GggggggggG",
                                        "GGgGgGgGgG", "GgggkkgggG", "GgggkkgggG", "GGGGkkGGGG"};
static const char* const A_GUARDH[] = {"...T....", "...Tt...", "...k....", "cccccccc", "cTTTTTTc", "cggggggc", "cgkggkgc",
                                       "cggkkggc", "cggkkggc"};
static const char* const A_HIDEOUT[] = {"..t.....", ".tTt....", "tTTTt...", "tTkTt.f.", "tTkTtofo", "BYYB.ror", "BbbB...."};
static const char* const A_BEAR0[] = {".....BB", ".bbbbbk", "bbbbbbb", "bbbbbb.", ".B..B.."};
static const char* const A_BEAR1[] = {".....BB", ".bbbbbk", "bbbbbbb", "bbbbbb.", "B....B."};
static const char* const A_WAGON[] = {".yYyYy.", "bbbbbbb", ".k...k."};
// crops when ripe (wheat uses A_RIPE)
static const char* const A_BARLEY[] = {"S.yS.yS.", ".y..y..y", ".C..C..C", "yS.yS.yS", "y..y..y.", "C..C..C.", ".Sy.Sy.S", "..y..y.."};
static const char* const A_HOPS[] = {"b..b..b.", "Ce.Ce.Ce", "b..b..b.", "eC.eC.eC", "b..b..b.", "Ce.Ce.Ce", "b..b..b.", "b..b..b."};
static const char* const A_TURNIP[] = {".C..C..C", "C.C.C.C.", ".w+.w+.w", "........", ".C..C..C", "C.C.C.C.", "w+.w+.w+", "........"};
static const char* const A_CARROT[] = {"C.C.C.C.", ".C.C.C.C", ".o..o..o", "........", "C.C.C.C.", ".C.C.C.C", "o..o..o.", "........"};
static const char* const A_CABBAGE[] = {".eE..eE.", "eEEe.EEe", ".EE..EE.", "........", "eE..eE..", "EEe.EEe.", "EE..EE..", "........"};
static const char* const A_BEET[] = {".E..E..E", "E.E.E.E.", ".+r.+r.+", "........", ".E..E..E", "E.E.E.E.", "+r.+r.+r", "........"};
// food buildings
static const char* const A_GRANARY[] = {"...yy...", "..yyyy..", ".yyYyyy.", "yyyyyyyy", "bbbbbbbb", "bBbbbbBb", "bBbBBbBb",
                                        "bbbBBbbb", "BBBBBBBB"};
static const char* const A_MILL[] = {"..cc..", ".cccc.", ".cBcc.", ".cccc.", "cccccc", "cBccBc", "cccccc", "cckkcc", "cckkcc"};
static const char* const A_BAKERY[] = {"......G.", "..TTTTG.", ".TTTTTTG", "TTTTTTTT", "tttttttt", ".cYcccc.", ".cYckkc.", ".ccckkc."};
static const char* const A_BREWERY[] = {"..TTTT..", ".TTTTTT.", "TTTTTTTT", "tttttttt", ".bbbbbb.", ".bYbbkk.", "BbBbbkk.", "BBB....."};
static const char* const A_WINERY[] = {"..TTTT..", ".TTTTTT.", "TTTTTTTT", "tttttttt", ".cccccc.", ".c+cckk.", "B+Bcckk.", "BBB....."};
static const char* const A_TAVERN[] = {"...TT...", "..TTTT..", ".TTTTTT.", "TTTTTTTT", "tttttttt", "clcclccY", "cccccccY",
                                       "clckkclc", "ccckkccc"};
// a timbered adit into the rock, with a spoil heap
static const char* const A_MINE[] = {"..RRRR..", ".RRRRRR.", "RRBBBBRR", "RRbkkbRR", "RRbkkbRM", "RMbkkbMM",
                                     "MMbkkbMg", "MMMMMMgg"};
// water works: a cistern on stilts, the aqueduct's arches, a sewer grate
static const char* const A_WTOWER[] = {"...T....", "..gggg..", ".gUUUUg.", ".gUvUUg.", ".gUUUUg.", "..gggg..",
                                       "..b..b..", "..bbbb..", "..b..b..", ".bb..bb."};
static const char* const A_AQUEDUCT[] = {"UvUUvUUvUUvU", "gggggggggggg", "gGggGggGggGg", "g..gg..gg..g",
                                         "g..gg..gg..g", "g..gg..gg..g", "G..GG..GG..G", "G..GG..GG..G"};
static const char* const A_SEWER[] = {"........", "..gggg..", ".gGGGGg.", "gGkGkGkg", "gkGkGkGg", "gGkGkGkg", ".gGGGGg.",
                                      "..gggg.."};
// entertainment
static const char* const A_DANCE[] = {"r.Y.r.Y.", "..TTTT..", ".TTTTTT.", "TTTTTTTT", "tttttttt", "bYbbbbYb", ".bllbllb",
                                      ".bbbkkbb", ".bbbkkbb"};
static const char* const A_PIT[] = {"b......b", "BbbbbbbB", "bssSssSb", "bsSssSsb", "BbbbbbbB", "b......b"};
static const char* const A_THEATRE[] = {"....cc....", "...cTTc...", "..cTYTTc..", ".cccccccc.", "wGwGwGwGwG", "wGwGwGwGwG",
                                        "wGwGwGwGwG", "wGwkkkkGwG", "wGwkkkkGwG", "LLLLLLLLLL"};
static const char* const A_BROTHEL[] = {"...TT...", "..TTTT..", ".TTTTTT.", "TTTTTTTT", "tttttttt", "rcllcllr", "r+ccrrcr",
                                        ".cccrrc."};
static const char* const A_ARENA[] = {"...T....T...", "..gggggggg..", ".gGgGgGgGgG.", "gGssSsssSsGg", "gGsssssSssGg",
                                      "gGgGgGgGgGgg", "gkggGkggGkgg", "gkggGkggGkgg", "GGGGGGGGGGGG"};
// the church: a cathedral, and the holy sites of the six spirits (o, f and l glow at night)
static const char* const A_CATHEDRAL[] = {"....YY....", "....kk....", "....TT....", "...cTTc...", "...cTTc...", "..cTTTTc..",
                                          ".cTTTTTTc.", "TTTTTTTTTT", "tttttttttt", "cGccooccGc", "cGcoffocGc",
                                          "cGccooccGc", "cGcckkccGc", "cccckkcccc", "LLLLLLLLLL"};
static const char* const A_MONASTERY[] = {"......Y...", ".....ccc..", ".....cYc..", "..TTTcccT.", ".TTTTcccTT", "TTTTTTTTTT", "tttttttttt", "cGclcclcGc", "cGcccckkcc", "LLLLLLkkLL"};
static const char* const A_SUNSTONE[] = {"....YYYY....", "...YooooY...", "....YYYY....", "............", "G..gG..Gg..G", "gG.gG..gG.Gg", "gG.gG..gG.Gg", "gG.gG..gG.Gg", "GG.GG..GG.GG", "............"};
static const char* const A_SEASHRINE[] = {"...ll...", "..wwww..", ".wLLLLw.", ".wL..Lw.", ".wLuuLw.", ".wL..Lw.", "wwwwwwww",
                                          "LLLLLLLL"};
static const char* const A_ELDERTREE[] = {"...eEEEEe...", "..eEoeeeEe..", ".eEeeEeEoEe.", "eEeEeeEeeEEe", "EeoeEEeeEeoE", "eEEeeEoeEeEe", ".eEeEeeEeEe.", "..EEeqqeEE..", "....qqqq....", "....qBqq....", "...qqqqqq...", "..qq.qq.qq..", ".gg......gg."};
static const char* const A_STORMPEAK[] = {"....Y.....", "...YkY....", "....krr...", "....krrr..", "....kr....", "....k.....", "...gGg....", "..gGgGg...", ".gGgGgGg..", "gGgGgGgGg."};
static const char* const A_MOONPOOL[] = {"....www...", "...ww.....", "...ww.....", "....www...", "..........", ".gGgGgGg..", "gUuuvuuUg.", "GuvuuuvuG.", ".gGgGgGg.."};
static const char* const A_DEEPCAVE[] = {"..MMMM..", ".MRRRRM.", "MRKKKKRM", "RKKooKKR", "RKKffKKR", "MMMMMMMM"};
static const char* const A_ORCHARD[] = {".ee..ee.", "eeEeeeEe", "eEEeEEEe", ".EE..EE.", "..q...q.", "..q...q.", "........", "........"};

enum { S_TENT, S_HUT, S_HOUSE, S_STORE, S_WELL, S_WORKSHOP, S_MARKET, S_TEMPLE, S_TOWER, S_RUIN, S_SCAFF, S_FOUND,
       S_CAMP, S_LONG, S_HALL, S_KEEP, S_CASTLE, S_TREE, S_PINE, S_SAPLING, S_PSAP, S_STUMP, S_BUSH, S_FIRE,
       S_SPROUT, S_GROW, S_RIPE, S_BLIGHTS, S_DEER0, S_DEER1, S_BOAR0, S_BOAR1,
       S_CLINIC, S_HOSPITAL, S_SCHOOLB, S_PASTURE, S_DOCK, S_BOAT, S_SHEEP0, S_SHEEP1,
       S_WOLF0, S_WOLF1, S_BARRACKS, S_LIBRARY, S_BATH, S_FLAME,
       S_JAIL, S_DUNGEON, S_GUARDH, S_HIDEOUT, S_BEAR0, S_BEAR1, S_WAGON,
       S_BARLEY, S_HOPS, S_TURNIP, S_CARROT, S_CABBAGE, S_BEET,
       S_GRANARY, S_MILL, S_BAKERY, S_BREWERY, S_WINERY, S_TAVERN, S_ORCHARD, S_MINE,
       S_WTOWER, S_AQUEDUCT, S_SEWER, S_DANCE, S_PIT, S_THEATRE, S_BROTHEL, S_ARENA,
       S_CATHEDRAL, S_MONASTERY, S_SITE0, S_SITE1, S_SITE2, S_SITE3, S_SITE4, S_SITE5, S_NUM };
static Spr spr[S_NUM];

// ground tiles (8x8 index arrays)
enum { G_GRASS0, G_GRASS1, G_GRASS2, G_GRASS3, G_PATH1, G_PATH2, G_PATH3, G_SAND0, G_SAND1, G_SHAL0, G_SHAL1,
       G_DEEP0, G_DEEP1, G_HILL0, G_HILL1, G_MOUNT0, G_MOUNT1, G_FARM, G_ASH0, G_ASH1, G_ROAD0, G_ROAD1, G_NUM };
static uint8_t ground[G_NUM][64];

static void genGround() {
  uint32_t h = 12345;
  auto R = [&]() { h = hash32(h + 0x9E3779B9u); return h; };
  for (int v = 0; v < 4; v++)
    for (int i = 0; i < 64; i++) {
      uint32_t r = R() % 100;
      ground[G_GRASS0 + v][i] = r < 16 ? P_GRASS2 : (r < 22 ? P_GRASS3 : P_GRASS1);
    }
  for (int v = 0; v < 4; v++)  // grass blades
    for (int k = 0; k < 2; k++) {
      int x = R() % 8, y = 1 + R() % 6;
      ground[G_GRASS0 + v][y * 8 + x] = P_GRASS3;
      ground[G_GRASS0 + v][(y + 1) * 8 + x] = P_GRASS2;
    }
  for (int w = 0; w < 3; w++)
    for (int i = 0; i < 64; i++) {
      int x = i % 8, y = i / 8;
      uint32_t r = R() % 100;
      int dens = w == 0 ? 30 : (w == 1 ? 62 : 90);
      // denser towards the middle so paths look like tracks
      int cx = iabs(x * 2 - 7), cy = iabs(y * 2 - 7);
      int centre = (cx + cy) * 3;
      bool dirt = (int)r < dens - centre / 2;
      ground[G_PATH1 + w][i] = dirt ? (r % 7 == 0 ? P_SANDD : P_PATH) : ground[G_GRASS0 + (w & 3)][i];
    }
  for (int v = 0; v < 2; v++)
    for (int i = 0; i < 64; i++) ground[G_SAND0 + v][i] = (R() % 100 < 12) ? P_SANDD : P_SAND;
  for (int v = 0; v < 2; v++) {
    for (int i = 0; i < 64; i++) ground[G_SHAL0 + v][i] = P_SHALLOW;
    for (int k = 0; k < 3; k++) {
      int x = R() % 6, y = R() % 8;
      uint8_t c = (k + v) & 1 ? P_WAVE : P_WAVE2;
      ground[G_SHAL0 + v][y * 8 + x] = c; ground[G_SHAL0 + v][y * 8 + x + 1] = c; ground[G_SHAL0 + v][y * 8 + x + 2] = c;
    }
  }
  for (int v = 0; v < 2; v++) {
    for (int i = 0; i < 64; i++) ground[G_DEEP0 + v][i] = P_DEEP;
    for (int k = 0; k < 2; k++) {
      int x = R() % 7, y = R() % 8;
      ground[G_DEEP0 + v][y * 8 + x] = P_DEEPW; ground[G_DEEP0 + v][y * 8 + x + 1] = P_DEEPW;
    }
  }
  for (int v = 0; v < 2; v++) {
    for (int i = 0; i < 64; i++) ground[G_HILL0 + v][i] = (R() % 100 < 10) ? P_HILLD : P_HILL;
    // a mound with shading
    int cx = 2 + v * 3, cy = 3 + v;
    for (int y = 0; y < 8; y++)
      for (int x = 0; x < 8; x++) {
        int dx = x - cx, dy = y - cy;
        if (dx * dx + dy * dy * 2 <= 6 && (dx > 0 || dy > 0)) ground[G_HILL0 + v][y * 8 + x] = P_HILLD;
      }
    int rx = 5 - v * 3, ry = 5 - v;
    ground[G_HILL0 + v][ry * 8 + rx] = P_ROCK;
    ground[G_HILL0 + v][ry * 8 + rx + 1] = P_GREY;
    ground[G_HILL0 + v][(ry + 1) * 8 + rx] = P_GREY;
  }
  for (int v = 0; v < 2; v++)
    for (int y = 0; y < 8; y++)
      for (int x = 0; x < 8; x++) {
        int px = 3 + v;  // peak column
        int dist = iabs(x - px);
        uint8_t c;
        if (y < dist) c = P_DGREY;          // background between peaks
        else if (y < 3 && y >= dist) c = P_SNOW;
        else c = x < px ? P_GREY : P_DGREY;
        if (y >= 6 && ((x + y + v) % 3 == 0)) c = P_DGREY;
        ground[G_MOUNT0 + v][y * 8 + x] = c;
      }
  for (int i = 0; i < 64; i++) ground[G_FARM][i] = ((i / 8) & 1) ? P_SOILD : P_SOIL;
  for (int v = 0; v < 2; v++)
    for (int i = 0; i < 64; i++) ground[G_ASH0 + v][i] = (R() % 100 < 15) ? P_DGREY : P_ASH;
  // cobbled road: staggered stones with dark mortar lines
  for (int v = 0; v < 2; v++)
    for (int i = 0; i < 64; i++) {
      int x = i % 8, y = i / 8;
      int cx = (x + ((y / 3 + v) & 1) * 2) % 4;
      ground[G_ROAD0 + v][i] = (y % 3 == 2 || cx == 3) ? P_DGREY : ((R() % 5 == 0) ? P_LGREY : P_GREY);
    }
}

void renderInit() {
  memset(charIdx, 0, sizeof(charIdx));
  for (int i = 0; i < NPAL; i++) charIdx[(uint8_t)PCHARS[i]] = i;
  spr[S_TENT] = MK(A_TENT); spr[S_HUT] = MK(A_HUT); spr[S_HOUSE] = MK(A_HOUSE); spr[S_STORE] = MK(A_STORE);
  spr[S_WELL] = MK(A_WELL); spr[S_WORKSHOP] = MK(A_WORKSHOP); spr[S_MARKET] = MK(A_MARKET);
  spr[S_TEMPLE] = MK(A_TEMPLE); spr[S_TOWER] = MK(A_TOWER); spr[S_RUIN] = MK(A_RUIN); spr[S_SCAFF] = MK(A_SCAFF);
  spr[S_FOUND] = MK(A_FOUND); spr[S_CAMP] = MK(A_CAMP); spr[S_LONG] = MK(A_LONG); spr[S_HALL] = MK(A_HALL);
  spr[S_KEEP] = MK(A_KEEP); spr[S_CASTLE] = MK(A_CASTLE); spr[S_TREE] = MK(A_TREE); spr[S_PINE] = MK(A_PINE);
  spr[S_SAPLING] = MK(A_SAPLING); spr[S_PSAP] = MK(A_PSAP); spr[S_STUMP] = MK(A_STUMP); spr[S_BUSH] = MK(A_BUSH);
  spr[S_FIRE] = MK(A_FIRE); spr[S_SPROUT] = MK(A_SPROUT); spr[S_GROW] = MK(A_GROW); spr[S_RIPE] = MK(A_RIPE);
  spr[S_BLIGHTS] = MK(A_BLIGHT); spr[S_DEER0] = MK(A_DEER0); spr[S_DEER1] = MK(A_DEER1);
  spr[S_BOAR0] = MK(A_BOAR0); spr[S_BOAR1] = MK(A_BOAR1);
  spr[S_CLINIC] = MK(A_CLINIC); spr[S_HOSPITAL] = MK(A_HOSPITAL); spr[S_SCHOOLB] = MK(A_SCHOOL);
  spr[S_PASTURE] = MK(A_PASTURE); spr[S_DOCK] = MK(A_DOCK); spr[S_BOAT] = MK(A_BOAT);
  spr[S_SHEEP0] = MK(A_SHEEP0); spr[S_SHEEP1] = MK(A_SHEEP1);
  spr[S_WOLF0] = MK(A_WOLF0); spr[S_WOLF1] = MK(A_WOLF1);
  spr[S_BARRACKS] = MK(A_BARRACKS); spr[S_LIBRARY] = MK(A_LIBRARY); spr[S_BATH] = MK(A_BATH); spr[S_FLAME] = MK(A_FLAME);
  spr[S_JAIL] = MK(A_JAIL); spr[S_DUNGEON] = MK(A_DUNGEON); spr[S_GUARDH] = MK(A_GUARDH); spr[S_HIDEOUT] = MK(A_HIDEOUT);
  spr[S_BEAR0] = MK(A_BEAR0); spr[S_BEAR1] = MK(A_BEAR1); spr[S_WAGON] = MK(A_WAGON);
  spr[S_BARLEY] = MK(A_BARLEY); spr[S_HOPS] = MK(A_HOPS); spr[S_TURNIP] = MK(A_TURNIP); spr[S_CARROT] = MK(A_CARROT);
  spr[S_CABBAGE] = MK(A_CABBAGE); spr[S_BEET] = MK(A_BEET);
  spr[S_GRANARY] = MK(A_GRANARY); spr[S_MILL] = MK(A_MILL); spr[S_BAKERY] = MK(A_BAKERY); spr[S_BREWERY] = MK(A_BREWERY);
  spr[S_WINERY] = MK(A_WINERY); spr[S_TAVERN] = MK(A_TAVERN); spr[S_ORCHARD] = MK(A_ORCHARD); spr[S_MINE] = MK(A_MINE);
  spr[S_WTOWER] = MK(A_WTOWER); spr[S_AQUEDUCT] = MK(A_AQUEDUCT); spr[S_SEWER] = MK(A_SEWER); spr[S_DANCE] = MK(A_DANCE);
  spr[S_PIT] = MK(A_PIT); spr[S_THEATRE] = MK(A_THEATRE); spr[S_BROTHEL] = MK(A_BROTHEL); spr[S_ARENA] = MK(A_ARENA);
  spr[S_CATHEDRAL] = MK(A_CATHEDRAL); spr[S_MONASTERY] = MK(A_MONASTERY);
  spr[S_SITE0 + DE_SUN] = MK(A_SUNSTONE); spr[S_SITE0 + DE_SEA] = MK(A_SEASHRINE); spr[S_SITE0 + DE_FOREST] = MK(A_ELDERTREE);
  spr[S_SITE0 + DE_STORM] = MK(A_STORMPEAK); spr[S_SITE0 + DE_MOON] = MK(A_MOONPOOL); spr[S_SITE0 + DE_EARTH] = MK(A_DEEPCAVE);
  genGround();
  buildPalettes();
}

// =====================================================================================  canvas primitives
void cvClip(Canvas& c, int x0, int y0, int x1, int y1) {
  c.clipX0 = imax(0, x0); c.clipY0 = imax(c.y0, y0);
  c.clipX1 = imin(SCREEN_W, x1); c.clipY1 = imin(c.y0 + c.h, y1);
}
void cvNoClip(Canvas& c) { cvClip(c, 0, 0, SCREEN_W, SCREEN_H); }

static inline void put(Canvas& c, int x, int y, uint16_t sw) {
  if (x < c.clipX0 || x >= c.clipX1 || y < c.clipY0 || y >= c.clipY1) return;
  c.buf[(y - c.y0) * SCREEN_W + x] = sw;
}

void cvPixel(Canvas& c, int x, int y, uint16_t color) { put(c, x, y, swap16(color)); }

void cvFill(Canvas& c, int x, int y, int w, int h, uint16_t color) {
  int x0 = imax(x, c.clipX0), x1 = imin(x + w, c.clipX1);
  int y0 = imax(y, c.clipY0), y1 = imin(y + h, c.clipY1);
  if (x0 >= x1 || y0 >= y1) return;
  uint16_t s = swap16(color);
  for (int yy = y0; yy < y1; yy++) {
    uint16_t* p = c.buf + (yy - c.y0) * SCREEN_W + x0;
    for (int xx = x0; xx < x1; xx++) *p++ = s;
  }
}

void cvDim(Canvas& c, int x, int y, int w, int h, int shift) {
  int x0 = imax(x, c.clipX0), x1 = imin(x + w, c.clipX1);
  int y0 = imax(y, c.clipY0), y1 = imin(y + h, c.clipY1);
  if (x0 >= x1 || y0 >= y1) return;
  uint16_t mask = shift == 1 ? 0x7BEF : 0x39E7;
  for (int yy = y0; yy < y1; yy++) {
    uint16_t* p = c.buf + (yy - c.y0) * SCREEN_W + x0;
    for (int xx = x0; xx < x1; xx++, p++) {
      uint16_t v = swap16(*p);
      v = (v >> shift) & mask;
      *p = swap16(v);
    }
  }
}

void cvHLine(Canvas& c, int x, int y, int w, uint16_t color) { cvFill(c, x, y, w, 1, color); }
void cvVLine(Canvas& c, int x, int y, int h, uint16_t color) { cvFill(c, x, y, 1, h, color); }
void cvRect(Canvas& c, int x, int y, int w, int h, uint16_t color) {
  cvHLine(c, x, y, w, color); cvHLine(c, x, y + h - 1, w, color);
  cvVLine(c, x, y, h, color); cvVLine(c, x + w - 1, y, h, color);
}

int textWidth(const char* s, int scale) { return (int)strlen(s) * 6 * scale; }

int cvText(Canvas& c, int x, int y, const char* s, uint16_t color, int scale) {
  if (y + 8 * scale <= c.clipY0 || y >= c.clipY1) return x + textWidth(s, scale);
  uint16_t sw = swap16(color);
  for (; *s; s++) {
    uint8_t ch = (uint8_t)*s;
    const unsigned char* g = font5x7 + ch * 5;
    for (int col = 0; col < 5; col++) {
      uint8_t bits = g[col];
      for (int row = 0; row < 8; row++)
        if (bits & (1 << row)) {
          if (scale == 1) put(c, x + col, y + row, sw);
          else
            for (int a = 0; a < scale; a++)
              for (int b = 0; b < scale; b++) put(c, x + col * scale + a, y + row * scale + b, sw);
        }
    }
    x += 6 * scale;
  }
  return x;
}
int cvTextShadow(Canvas& c, int x, int y, const char* s, uint16_t color, int scale) {
  cvText(c, x + 1, y + 1, s, RGB565(10, 10, 16), scale);
  return cvText(c, x, y, s, color, scale);
}

static const uint8_t ICONS[IC_COUNT][7] = {
    {0x08, 0x2A, 0x1C, 0x7F, 0x1C, 0x2A, 0x08},  // sun
    {0x1C, 0x38, 0x70, 0x70, 0x70, 0x38, 0x1C},  // moon
    {0x08, 0x1C, 0x3E, 0x7F, 0x3E, 0x1C, 0x08},  // faith diamond
    {0x36, 0x7F, 0x7F, 0x7F, 0x3E, 0x1C, 0x08},  // heart
    {0x1C, 0x22, 0x7F, 0x7F, 0x7F, 0x3E, 0x1C},  // food (bowl)
    {0x00, 0x7E, 0x7F, 0x7E, 0x00, 0x7E, 0x7F},  // wood logs
    {0x1C, 0x3E, 0x7F, 0x7F, 0x7F, 0x3E, 0x00},  // stone
    {0x1C, 0x1C, 0x08, 0x3E, 0x08, 0x14, 0x22},  // person
    {0x41, 0x22, 0x14, 0x08, 0x14, 0x22, 0x41},  // close
    {0x10, 0x18, 0x1C, 0x1E, 0x1C, 0x18, 0x10},  // next (triangle)
    {0x00, 0x7F, 0x00, 0x7F, 0x00, 0x7F, 0x00},  // menu
    {0x1C, 0x3E, 0x7F, 0x00, 0x22, 0x44, 0x11},  // rain
    {0x49, 0x2A, 0x1C, 0x7F, 0x1C, 0x2A, 0x49},  // snow
    {0x1C, 0x3E, 0x6B, 0x7F, 0x3E, 0x2A, 0x00},  // skull
};
void cvIcon(Canvas& c, int icon, int x, int y, uint16_t color) {
  uint16_t sw = swap16(color);
  for (int row = 0; row < 7; row++)
    for (int col = 0; col < 7; col++)
      if (ICONS[icon][row] & (0x40 >> col)) put(c, x + col, y + row, sw);
}

// =====================================================================================  sprite blitting
static int camXi, camYi, Z;

static void blitIdx(Canvas& c, const uint8_t* px, int w, int h, int wx, int wy, const uint16_t* p, bool flip) {
  // wx, wy: world art pixel of sprite top-left
  int sx = (wx - camXi) * Z, sy = HUD_H + (wy - camYi) * Z;
  if (sx >= c.clipX1 || sy >= c.clipY1 || sx + w * Z <= c.clipX0 || sy + h * Z <= c.clipY0) return;
  for (int y = 0; y < h; y++) {
    int yy = sy + y * Z;
    if (yy + Z <= c.clipY0 || yy >= c.clipY1) continue;
    const uint8_t* row = px + y * w;
    for (int x = 0; x < w; x++) {
      uint8_t i = row[flip ? w - 1 - x : x];
      if (!i) continue;
      uint16_t col = p[i];
      int xx = sx + x * Z;
      if (Z == 1) put(c, xx, yy, col);
      else { put(c, xx, yy, col); put(c, xx + 1, yy, col); put(c, xx, yy + 1, col); put(c, xx + 1, yy + 1, col); }
    }
  }
}
static inline void blitSpr(Canvas& c, const Spr& s, int wx, int wy, const uint16_t* p, bool flip = false) {
  blitIdx(c, s.px, s.w, s.h, wx, wy, p, flip);
}
// sprite anchored to bottom-centre of a tile
static inline void blitOnTile(Canvas& c, const Spr& s, int tx, int ty, const uint16_t* p, int dx = 0) {
  blitSpr(c, s, tx * TILE + (TILE - s.w) / 2 + dx, ty * TILE + TILE - s.h, p);
}

static inline void wpix(Canvas& c, int wx, int wy, uint16_t sw) {
  int sx = (wx - camXi) * Z, sy = HUD_H + (wy - camYi) * Z;
  put(c, sx, sy, sw);
  if (Z == 2) { put(c, sx + 1, sy, sw); put(c, sx, sy + 1, sw); put(c, sx + 1, sy + 1, sw); }
  else if (Z > 2)
    for (int a = 0; a < Z; a++)
      for (int b = 0; b < Z; b++) put(c, sx + a, sy + b, sw);
}

// =====================================================================================  ground
static const uint8_t* groundFor(int x, int y, uint32_t h) {
  const Tile& t = tileAt(x, y);
  if (t.t & TF_ROAD) {
    if (t.res < 70 && ((h >> 3) % 70) >= t.res) return ground[G_PATH3];  // missing cobbles: rutted dirt shows through
    return ground[G_ROAD0 + (h & 1)];
  }
  switch (t.t & TF_MASK) {
    case T_DEEP: return ground[G_DEEP0 + (h & 1)];
    case T_WATER: return ground[G_SHAL0 + (h & 1)];
    case T_SAND: {
      int w = t.meta >> 3;
      if (w >= 10) return ground[G_PATH1 + imin(2, (w - 10) / 7)];
      return ground[G_SAND0 + (h & 1)];
    }
    case T_HILL: return ground[G_HILL0 + (h & 1)];
    case T_MOUNTAIN: return ground[G_MOUNT0 + (h & 1)];
    case T_FARM: return ground[G_FARM];
    case T_ASH: case T_FIRE: return ground[G_ASH0 + (h & 1)];
    default: {
      int w = t.meta >> 3;
      if (w >= 4) return ground[G_PATH1 + imin(2, (w - 4) / 8)];
      return ground[G_GRASS0 + (h & 3)];
    }
  }
}

static void drawGround(Canvas& c, int tx0, int ty0, int tx1, int ty1) {
  const uint16_t* p = pal[MAX_TRIBES];
  for (int ty = ty0; ty <= ty1; ty++)
    for (int tx = tx0; tx <= tx1; tx++) {
      if (!inMap(tx, ty)) { blitIdx(c, ground[G_DEEP0], 8, 8, tx * TILE, ty * TILE, p, false); continue; }
      uint32_t h = hash32(tx * 92837111u ^ ty * 689287499u);
      blitIdx(c, groundFor(tx, ty, h), 8, 8, tx * TILE, ty * TILE, p, false);
      const Tile& t = tileAt(tx, ty);
      uint8_t tt = t.t & TF_MASK;
      if (tt == T_FARM) {
        if (soilOf(t) == 0) {  // worn-out soil: dry and cracked
          uint16_t dry = p[P_SANDD];
          wpix(c, tx * TILE + 1 + (h & 3), ty * TILE + 2, dry); wpix(c, tx * TILE + 5, ty * TILE + 5 + ((h >> 3) & 1), dry);
          wpix(c, tx * TILE + 2 + ((h >> 5) & 3), ty * TILE + 6, dry);
        }
        if (t.t & TF_IRRIG)  // an irrigation ditch along the field's edge
          for (int x = 0; x < 8; x++) wpix(c, tx * TILE + x, ty * TILE + 7, p[((x + (g_frame >> 4)) % 4) ? P_SHALLOW : P_WAVE]);
        static const uint8_t ripe[CR_COUNT] = {S_RIPE, S_RIPE, S_BARLEY, S_HOPS, S_TURNIP, S_CARROT, S_CABBAGE, S_BEET};
        if (t.res == CROP_BLIGHT) blitOnTile(c, spr[S_BLIGHTS], tx, ty, p);
        else if (t.res >= CROP_RIPE) blitOnTile(c, spr[ripe[cropOf(t)]], tx, ty, p);
        else if (t.res >= 90) blitOnTile(c, spr[S_GROW], tx, ty, p);
        else if (t.res >= 1) blitOnTile(c, spr[S_SPROUT], tx, ty, p);
      } else if (tt == T_WATER) {
        // foam along coasts
        uint16_t foam = p[P_FOAM];
        for (int d = 0; d < 4; d++) {
          static const int8_t ddx[4] = {1, -1, 0, 0}, ddy[4] = {0, 0, 1, -1};
          int nx = tx + ddx[d], ny = ty + ddy[d];
          if (!inMap(nx, ny) || isWater(terr(nx, ny))) continue;
          for (int k = 0; k < 8; k++) {
            if (((k + (h >> 4) + (g_frame >> 4)) % 3) == 0) continue;
            int fx = d == 0 ? 7 : (d == 1 ? 0 : k), fy = d == 2 ? 7 : (d == 3 ? 0 : k);
            wpix(c, tx * TILE + fx, ty * TILE + fy, foam);
          }
        }
      }
    }
}

static void drawBorders(Canvas& c, int tx0, int ty0, int tx1, int ty1) {
  for (int ty = imax(0, ty0); ty <= imin(MAP_H - 1, ty1); ty++)
    for (int tx = imax(0, tx0); tx <= imin(MAP_W - 1, tx1); tx++) {
      uint8_t o = owner(tx, ty);
      if (!o) continue;
      const uint16_t col = pal[o - 1][P_TRIBE];
      // right & bottom edges
      if (tx + 1 < MAP_W && owner(tx + 1, ty) != o && !isWater(terr(tx, ty)))
        for (int k = (g_frame >> 3) & 1; k < 8; k += 3) wpix(c, tx * TILE + 7, ty * TILE + k, col);
      if (tx > 0 && owner(tx - 1, ty) != o && !isWater(terr(tx, ty)))
        for (int k = (g_frame >> 3) & 1; k < 8; k += 3) wpix(c, tx * TILE, ty * TILE + k, col);
      if (ty + 1 < MAP_H && owner(tx, ty + 1) != o && !isWater(terr(tx, ty)))
        for (int k = (g_frame >> 3) & 1; k < 8; k += 3) wpix(c, tx * TILE + k, ty * TILE + 7, col);
      if (ty > 0 && owner(tx, ty - 1) != o && !isWater(terr(tx, ty)))
        for (int k = (g_frame >> 3) & 1; k < 8; k += 3) wpix(c, tx * TILE + k, ty * TILE, col);
    }
}

// =====================================================================================  drawables
enum { K_TILE, K_VILL, K_ANIM };
struct Drawable { int16_t key; uint8_t kind; uint16_t idx; };
static Drawable* dl;  // 1600 entries, on the heap (static RAM is full with the world)
static int dlN;

static int cmpDraw(const void* a, const void* b) {
  const Drawable* x = (const Drawable*)a; const Drawable* y = (const Drawable*)b;
  if (x->key != y->key) return x->key - y->key;
  return x->kind - y->kind;
}

static void villPos(const Villager& v, int* wx, int* wy) {
  *wx = v.x * TILE + ((int)v.nx - (int)v.x) * v.sub * TILE / 256;
  *wy = v.y * TILE + ((int)v.ny - (int)v.y) * v.sub * TILE / 256;
}
static void animPos(const Animal& a, int* wx, int* wy) {
  *wx = a.x * TILE + ((int)a.nx - (int)a.x) * a.sub * TILE / 256;
  *wy = a.y * TILE + ((int)a.ny - (int)a.y) * a.sub * TILE / 256;
}

static void buildDrawList(int tx0, int ty0, int tx1, int ty1) {
  dlN = 0;
  if (!dl) dl = (Drawable*)malloc(1600 * sizeof(Drawable));
  if (!dl) return;
  for (int ty = imax(0, ty0); ty <= imin(MAP_H - 1, ty1); ty++)
    for (int tx = imax(0, tx0); tx <= imin(MAP_W - 1, tx1); tx++) {
      const Tile& t = tileAt(tx, ty);
      uint8_t tt = t.t & TF_MASK;
      if (t.bld || tt == T_FOREST || tt == T_FIRE || (t.t & TF_BUSH) || holySiteAt(tx, ty) >= 0) {
        if (dlN >= 1500) break;
        dl[dlN++] = {(int16_t)(ty * TILE + 7), K_TILE, (uint16_t)(ty * MAP_W + tx)};
      }
    }
  int wx0 = tx0 * TILE, wx1 = (tx1 + 1) * TILE, wy0 = ty0 * TILE, wy1 = (ty1 + 2) * TILE;
  for (int i = 0; i < MAX_VILLAGERS && dlN < 1590; i++) {
    const Villager& v = W.v[i];
    if (!v.alive || (v.flags & VF_HIDDEN)) continue;
    int wx, wy; villPos(v, &wx, &wy);
    if (wx < wx0 - 8 || wx > wx1 || wy < wy0 - 8 || wy > wy1) continue;
    dl[dlN++] = {(int16_t)(wy + 7), K_VILL, (uint16_t)i};
  }
  for (int i = 0; i < MAX_ANIMALS && dlN < 1600; i++) {
    const Animal& a = W.a[i];
    if (!a.alive) continue;
    int wx, wy; animPos(a, &wx, &wy);
    if (wx < wx0 - 8 || wx > wx1 || wy < wy0 - 8 || wy > wy1) continue;
    dl[dlN++] = {(int16_t)(wy + 7), K_ANIM, (uint16_t)i};
  }
  qsort(dl, dlN, sizeof(Drawable), cmpDraw);
}

static void drawBuilding(Canvas& c, const Building& b) {
  const uint16_t* p = pal[b.tribe < MAX_TRIBES ? b.tribe : MAX_TRIBES];
  int s;
  uint8_t type = b.type;
  bool building = b.progress < 100;
  if (building && b.ntype == 0) {
    // new construction: foundation, then frame
    blitOnTile(c, spr[S_FOUND], b.x, b.y, p);
    if (b.progress >= 30) blitOnTile(c, spr[S_SCAFF], b.x, b.y, p);
    return;
  }
  switch (type) {
    case B_CENTER: {
      int era = b.tribe < MAX_TRIBES ? W.t[b.tribe].era : 0;
      static const uint8_t es[5] = {S_CAMP, S_LONG, S_HALL, S_KEEP, S_CASTLE};
      s = es[imin(era, 4)];
      break;
    }
    case B_TENT: s = S_TENT; break;
    case B_HUT: s = S_HUT; break;
    case B_HOUSE: s = S_HOUSE; break;
    case B_STORE: s = S_STORE; break;
    case B_WELL: s = S_WELL; break;
    case B_WORKSHOP: s = S_WORKSHOP; break;
    case B_MARKET: s = S_MARKET; break;
    case B_TEMPLE: s = S_TEMPLE; break;
    case B_TOWER: s = S_TOWER; break;
    case B_CLINIC: s = S_CLINIC; break;
    case B_HOSPITAL: s = S_HOSPITAL; break;
    case B_SCHOOL: s = S_SCHOOLB; break;
    case B_PASTURE: s = S_PASTURE; break;
    case B_BARRACKS: s = S_BARRACKS; break;
    case B_LIBRARY: s = S_LIBRARY; break;
    case B_BATHHOUSE: s = S_BATH; break;
    case B_JAIL: s = S_JAIL; break;
    case B_DUNGEON: s = S_DUNGEON; break;
    case B_GUARDHOUSE: s = S_GUARDH; break;
    case B_HIDEOUT: s = S_HIDEOUT; break;
    case B_GRANARY: s = S_GRANARY; break;
    case B_WINDMILL: s = S_MILL; break;
    case B_BAKERY: s = S_BAKERY; break;
    case B_BREWERY: s = S_BREWERY; break;
    case B_WINERY: s = S_WINERY; break;
    case B_TAVERN: s = S_TAVERN; break;
    case B_ORCHARD: s = S_ORCHARD; break;
    case B_MINE: s = S_MINE; break;
    case B_WATERTOWER: s = S_WTOWER; break;
    case B_AQUEDUCT: s = S_AQUEDUCT; break;
    case B_SEWER: s = S_SEWER; break;
    case B_DANCEHALL: s = S_DANCE; break;
    case B_PIT: s = S_PIT; break;
    case B_THEATRE: s = S_THEATRE; break;
    case B_BROTHEL: s = S_BROTHEL; break;
    case B_ARENA: s = S_ARENA; break;
    case B_CATHEDRAL: s = S_CATHEDRAL; break;
    case B_MONASTERY: s = S_MONASTERY; break;
    case B_DOCK: {
      s = S_DOCK;
      // a little boat moored on the first neighbouring water tile, bobbing gently (unless it's out at sea)
      static const int8_t d4[4][2] = {{0, 1}, {1, 0}, {-1, 0}, {0, -1}};
      if (boatOut((int)(&b - W.b))) break;
      for (auto& q : d4) {
        int wx = b.x + q[0], wy = b.y + q[1];
        if (inMap(wx, wy) && terr(wx, wy) == T_WATER) {
          int bob = ((g_frame / 12) & 1);
          blitSpr(c, spr[S_BOAT], wx * TILE, wy * TILE + 3 + bob, p);
          break;
        }
      }
      break;
    }
    default: s = S_RUIN; break;
  }
  blitOnTile(c, spr[s], b.x, b.y, p);
  if (building) blitOnTile(c, spr[S_SCAFF], b.x, b.y, p);  // upgrading
  const Spr& sp = spr[s];
  int x0 = b.x * TILE + (TILE - sp.w) / 2, y0 = b.y * TILE + TILE - sp.h;
  if (type == B_WINDMILL && !building) {  // four sails turning in the wind
    int hx = x0 + 3, hy = y0 + 1;
    bool diag = (g_frame / (W.stormTicks ? 3 : 8)) & 1;
    uint16_t sail = p[P_WHITE], spar = p[P_DBROWN];
    for (int r = 1; r <= 4; r++) {
      if (diag) { wpix(c, hx + r, hy - r, r > 1 ? sail : spar); wpix(c, hx - r, hy + r, r > 1 ? sail : spar);
                  wpix(c, hx + r, hy + r, r > 1 ? sail : spar); wpix(c, hx - r, hy - r, r > 1 ? sail : spar); }
      else { wpix(c, hx + r, hy, r > 1 ? sail : spar); wpix(c, hx - r, hy, r > 1 ? sail : spar);
             wpix(c, hx, hy - r, r > 1 ? sail : spar); wpix(c, hx, hy + r, r > 1 ? sail : spar); }
    }
  }
  if (type == B_ORCHARD && !building) {  // blossom in spring, red apples in autumn
    int season = curSeason();
    uint16_t dot = 0;
    if (season == SPRING && b.age >= DAYS_PER_YEAR / 2) dot = p[P_WHITE];
    else if (season == AUTUMN && b.pad) dot = p[P_RED];
    if (dot) {
      static const int8_t ax[6] = {1, 2, 5, 6, 3, 7}, ay[6] = {1, 2, 1, 2, 0, 1};
      int n = season == AUTUMN ? imin(6, b.pad / 2 + 1) : 6;
      for (int k = 0; k < n; k++) wpix(c, x0 + ax[k], y0 + ay[k], dot);
    }
  }
  if (type == B_MINE && !building && b.pad && b.progress >= 100) {  // a gold seam glints in the spoil
    wpix(c, x0 + 6, y0 + 6, p[P_GOLD]); wpix(c, x0 + 7, y0 + 7, p[P_GOLD]); wpix(c, x0 + 1, y0 + 4, p[P_GOLD]);
  }
  if (b.hp < 55 && type != B_RUIN) {  // in poor repair: cracks and holes
    uint32_t h = hash32(b.x * 131 + b.y * 7);
    int n = b.hp < 25 ? 4 : 2;
    for (int k = 0; k < n; k++, h = hash32(h)) wpix(c, x0 + 1 + (int)(h % (sp.w - 2)), y0 + 2 + (int)((h >> 8) % (sp.h - 3)), p[P_OUT]);
  }
  if (b.fire) {  // flames licking at the roof
    blitSpr(c, spr[S_FLAME], x0 + (sp.w - 8) / 2 + ((g_frame >> 2) & 1), y0 - 2, p, (g_frame >> 3) & 1);
    if (b.fire > 6) blitSpr(c, spr[S_FLAME], x0 + (sp.w - 8) / 2 - 2, y0 + 2, p, !((g_frame >> 3) & 1));
  }
}

static void drawTileObj(Canvas& c, int i) {
  int tx = i % MAP_W, ty = i / MAP_W;
  const Tile& t = tileAt(tx, ty);
  const uint16_t* p = pal[MAX_TRIBES];
  if (t.bld) { drawBuilding(c, W.b[t.bld - 1]); return; }
  int site = holySiteAt(tx, ty);
  if (site >= 0) { blitOnTile(c, spr[S_SITE0 + site], tx, ty, p); return; }
  uint8_t tt = t.t & TF_MASK;
  uint32_t h = hash32(i * 2246822519u);
  int jit = (int)(h % 3) - 1;
  if (tt == T_FOREST) {
    bool pine = t.t & TF_PINE;
    if (t.res < 40) blitOnTile(c, spr[S_STUMP], tx, ty, p, jit);
    else if (t.res < 120) blitOnTile(c, spr[pine ? S_PSAP : S_SAPLING], tx, ty, p, jit);
    else blitOnTile(c, spr[pine ? S_PINE : S_TREE], tx, ty, p, jit);
  } else if (tt == T_FIRE) {
    blitOnTile(c, spr[S_FIRE], tx, ty, p);
  } else if (t.t & TF_BUSH) {
    blitOnTile(c, spr[S_BUSH], tx, ty, p, jit);
    int s = curSeason();
    if (t.res >= 150 && (s == SUMMER || s == AUTUMN)) {
      int bx = tx * TILE + (TILE - 6) / 2 + jit, by = ty * TILE + TILE - 4;
      uint16_t bc = p[P_BERRY];
      wpix(c, bx + 1, by + 1, bc); wpix(c, bx + 3, by + 1, bc); wpix(c, bx + 2, by + 2, bc); wpix(c, bx + 4, by + 2, bc);
    }
  }
}

static uint8_t hairFor(const Villager& v) {
  if (v.ageDays >= ELDER_DAYS) return P_LGREY;
  static const uint8_t hc[4] = {P_HAIR, P_BLOND, P_BLACK, P_AUBURN};
  return hc[hash32(v.seed) & 3];
}

// villager sprite drawn procedurally. (wx,wy) = tile-space top-left of position
static void drawVillagerAt(Canvas& c, const Villager& v, int wx, int wy, const uint16_t* p, int idx) {
  bool child = v.ageDays < ADULT_DAYS;  // apprentices (9-11) still look like children
  bool moving = v.x != v.nx || v.y != v.ny;
  int frame = moving ? ((g_frame / 5 + idx) & 1) : 0;
  uint8_t hair = hairFor(v);
  uint8_t skin = (v.flags & VF_SICK) ? P_SICK : ((hash32(v.seed * 3) & 3) == 0 ? P_SKIN2 : P_SKIN);
  bool flip = v.flags & VF_FLIP;
  int bob = 0;
  if (v.state == S_WORK && ((g_frame / 5 + idx) & 1)) bob = 1;
  if (v.state == S_FESTIVAL && ((g_frame / 6 + idx) & 1)) bob = -1;
  uint16_t H = p[hair], S = p[skin], T = p[P_TRIBE], Td = p[P_TRIBED], L = p[P_DBROWN];
  if (child) {
    int x0 = wx + 3, y0 = wy + 4 + bob;
    wpix(c, x0 + 1, y0, H);
    wpix(c, x0, y0 + 1, H); wpix(c, x0 + 1, y0 + 1, S); wpix(c, x0 + 2, y0 + 1, H);
    wpix(c, x0, y0 + 2, S); wpix(c, x0 + 1, y0 + 2, T); wpix(c, x0 + 2, y0 + 2, S);
    if (frame) { wpix(c, x0, y0 + 3, L); wpix(c, x0 + 2, y0 + 3, L); }
    else wpix(c, x0 + 1, y0 + 3, L);
  } else {
    int x0 = wx + 2, y0 = wy + 2 + bob;
    bool fem = v.flags & VF_FEMALE;
    bool raider = v.state == S_RAID_GO || v.state == S_RAID_BACK;
    bool outlaw = v.tribe < MAX_TRIBES && W.t[v.tribe].outlaw;
    bool monk = v.job == J_MONK || (v.state == S_ESCORT && v.aux2 == J_MONK);
    bool soldier = v.job == J_SOLDIER || (raider && v.aux2 == J_SOLDIER) || v.state == S_ESCORT || (v.job == J_GUARD && !outlaw) ||
                   (monk && orderOf(v.tribe) == DE_STORM);
    // head: soldiers and guards wear an iron cap, outlaws a dark hood, other raiders a red band
    uint16_t hc = monk ? p[P_DBROWN] : (soldier ? p[P_LGREY] : (outlaw ? p[P_TRIBED] : (raider ? p[P_RED] : H)));
    wpix(c, x0 + 1, y0, hc); wpix(c, x0 + 2, y0, hc);
    if (outlaw || monk) { wpix(c, x0, y0 + 1, hc); wpix(c, x0 + 3, y0 + 1, hc); }
    if (fem) { wpix(c, x0, y0 + 1, H); wpix(c, x0 + 3, y0 + 1, H); }
    wpix(c, x0 + 1, y0 + 1, S); wpix(c, x0 + 2, y0 + 1, S);
    // body
    for (int k = 0; k < 4; k++) wpix(c, x0 + k, y0 + 2, T);
    wpix(c, x0, y0 + 3, S); wpix(c, x0 + 1, y0 + 3, T); wpix(c, x0 + 2, y0 + 3, T); wpix(c, x0 + 3, y0 + 3, S);
    wpix(c, x0 + 1, y0 + 4, Td); wpix(c, x0 + 2, y0 + 4, Td);
    if (fem) { wpix(c, x0, y0 + 4, Td); wpix(c, x0 + 3, y0 + 4, Td); }
    if (frame) { wpix(c, x0, y0 + 5, L); wpix(c, x0 + 3, y0 + 5, L); }
    else { wpix(c, x0 + 1, y0 + 5, L); wpix(c, x0 + 2, y0 + 5, L); }
    // tools while working
    if (v.state == S_WORK) {
      int tx = flip ? x0 - 1 : x0 + 4;
      bool up = (g_frame / 5 + idx) & 1;
      switch (v.job) {
        case J_WOOD: wpix(c, tx, y0 + (up ? 1 : 3), p[P_GREY]); wpix(c, tx, y0 + 2, p[P_BROWN]); break;
        case J_FORESTER:  // a spade, or a hatchet when thinning
          if (v.task == 1) { wpix(c, tx, y0 + (up ? 1 : 3), p[P_GREY]); wpix(c, tx, y0 + 2, p[P_BROWN]); }
          else { wpix(c, tx, y0 + 2, p[P_BROWN]); wpix(c, tx, y0 + (up ? 3 : 4), p[P_LGREY]); }
          break;
        case J_MINER: wpix(c, tx, y0 + (up ? 1 : 3), p[P_LGREY]); wpix(c, tx, y0 + 2, p[P_BROWN]); break;
        case J_BUILDER: wpix(c, tx, y0 + (up ? 2 : 3), p[P_DGREY]); break;
        case J_FARMER: wpix(c, tx, y0 + 2, p[P_BROWN]); wpix(c, tx, y0 + (up ? 3 : 4), p[P_BROWN]); break;
        case J_FISHER:
        case J_GATHER:
          if (v.task == 7 || v.job == J_FISHER) {
            wpix(c, tx, y0 + 1, p[P_BROWN]); wpix(c, tx + (flip ? -1 : 1), y0, p[P_BROWN]);
            wpix(c, tx + (flip ? -2 : 2), y0 + 1 + (up ? 1 : 0), p[P_LGREY]);
          }
          break;
        default: break;
      }
    }
    if (v.job == J_TRADER) {
      int bx = flip ? x0 + 4 : x0 - 1;
      wpix(c, bx, y0 + 2, p[P_GOLD]); wpix(c, bx, y0 + 3, p[P_BROWN]);
    }
    if (soldier) {  // a spear
      int sx = flip ? x0 - 1 : x0 + 4;
      wpix(c, sx, y0 - 1, p[P_LGREY]);
      for (int k = 0; k < 5; k++) wpix(c, sx, y0 + k, p[P_BROWN]);
      if (v.job == J_GUARD) wpix(c, x0 + 1, y0 - 1, p[P_GOLD]);  // the town guard's crest
    } else if (outlaw && v.ageDays >= ADULT_DAYS) {  // a knife
      int kx = flip ? x0 - 1 : x0 + 4;
      wpix(c, kx, y0 + 2, p[P_LGREY]); wpix(c, kx, y0 + 3, p[P_DBROWN]);
    }
    if (v.state == S_DUEL) {  // a sword raised for the trial by combat
      int sx = flip ? x0 - 1 : x0 + 4;
      bool up = (g_frame / 4 + idx) & 1;
      for (int k = 0; k < 3; k++) wpix(c, sx, y0 - 1 + k + (up ? 0 : 1), p[P_WHITE]);
      wpix(c, sx, y0 + 3, p[P_DBROWN]);
    }
    if (v.state == S_PILGRIM) {  // a pilgrim's staff
      int sx = flip ? x0 - 1 : x0 + 4;
      for (int k = 0; k < 6; k++) wpix(c, sx, y0 - 1 + k, p[P_BROWN]);
      wpix(c, sx, y0 - 2, p[P_CREAM]);
    }
    if (v.flags & (VF_JAILED | VF_CAPTIVE)) {  // in chains (or tied with rope)
      uint16_t ch = p[(v.flags & VF_CAPTIVE) ? P_BROWN : P_GREY];
      wpix(c, x0, y0 + 3, ch); wpix(c, x0 + 1, y0 + 4, ch); wpix(c, x0 + 2, y0 + 4, ch); wpix(c, x0 + 3, y0 + 3, ch);
    }
    if (v.job == J_TRADER && v.carryAmt >= 8 && (v.state == S_TRADE_GO || v.state == S_TRADE_BACK)) {
      // a loaded wagon trundles behind
      blitSpr(c, spr[S_WAGON], flip ? wx + 7 : wx - 6, wy + 4, p, flip);
    }
    if (v.job == J_SCHOLAR && v.state == S_WORK) {  // nose in a book
      int bx = flip ? x0 - 1 : x0 + 3;
      wpix(c, bx, y0 + 2, p[P_RED]); wpix(c, bx + 1, y0 + 2, p[P_WHITE]);
    }
    if (v.tribe < MAX_TRIBES && W.t[v.tribe].leader == idx + 1) {  // the chief wears a little crown
      bool king = W.crown == v.tribe + 1;
      uint16_t g = p[P_GOLD];
      for (int k = 0; k < 4; k++) wpix(c, x0 + k, y0 - 1, g);
      wpix(c, x0, y0 - 2, g); wpix(c, x0 + 3, y0 - 2, g);
      if (king) { wpix(c, x0 + 1, y0 - 2, p[P_RED]); wpix(c, x0 + 2, y0 - 2, g); wpix(c, x0 + 2, y0 - 3, g); }
      else if (vassalCount(v.tribe)) wpix(c, x0 + 1, y0 - 2, g);  // a lord's coronet
    }
  }
  // carried goods
  if (v.carryAmt && v.carry) {
    static const uint8_t carryCol[R_COUNT] = {P_WHEAT, P_WHEAT, P_BROWN, P_LGREY, P_WATER, P_GREY, P_WHEAT, P_ORANGE, P_RED,
                                              P_DBROWN, P_BERRY, P_STRAW, P_CROP, P_DGREY};
    uint8_t ci = carryCol[v.carry < R_COUNT ? v.carry : 0];
    int cx = wx + 3, cy = wy + (child ? 1 : -1) + bob;
    wpix(c, cx, cy, p[ci]); wpix(c, cx + 1, cy, p[ci]); wpix(c, cx, cy + 1, p[ci]); wpix(c, cx + 1, cy + 1, p[ci]);
  }
}

void drawVillagerIcon(Canvas& c, int idx, int sx, int sy, int scale) {
  // draws villager in UI at screen position using untinted tribe palette
  const Villager& v = W.v[idx];
  int sCamX = camXi, sCamY = camYi, sZ = Z;
  Z = scale; camXi = 0; camYi = 0;
  static uint16_t tp[NPAL];
  memcpy(tp, palUI, sizeof(tp));
  if (v.tribe < MAX_TRIBES) {
    const RGB& a = TRIBE_C[W.t[v.tribe].color % NCOLORS][0];
    const RGB& b = TRIBE_C[W.t[v.tribe].color % NCOLORS][1];
    tp[P_TRIBE] = swap16(RGB565(a.r, a.g, a.b)); tp[P_TRIBED] = swap16(RGB565(b.r, b.g, b.b));
  }
  Villager tmp = v; tmp.state = S_IDLE; tmp.nx = tmp.x; tmp.ny = tmp.y;
  drawVillagerAt(c, tmp, sx / scale, (sy - HUD_H) / scale, tp, idx);
  Z = sZ; camXi = sCamX; camYi = sCamY;
}

static void drawAnimal(Canvas& c, const Animal& a, int idx) {
  int wx, wy; animPos(a, &wx, &wy);
  bool moving = a.x != a.nx || a.y != a.ny;
  int frame = moving ? ((g_frame / 4 + idx) & 1) : 0;
  const Spr& s = a.type == A_DEER    ? spr[frame ? S_DEER1 : S_DEER0]
                 : a.type == A_SHEEP ? spr[frame ? S_SHEEP1 : S_SHEEP0]
                 : a.type == A_WOLF  ? spr[frame ? S_WOLF1 : S_WOLF0]
                 : a.type == A_BEAR  ? spr[frame ? S_BEAR1 : S_BEAR0]
                                     : spr[frame ? S_BOAR1 : S_BOAR0];
  blitSpr(c, s, wx + (TILE - s.w) / 2, wy + TILE - s.h - 1, pal[MAX_TRIBES], a.flip);
}

// =====================================================================================  particles
struct Particle { int16_t x, y, vx, vy; uint8_t life, type; };  // x,y in 1/16 art px
#define MAXP 96
static Particle parts[MAXP];

void fxSpawn(int type, int wx, int wy) {
  int n = type == FX_SPLASH ? 4 : (type == FX_DUST ? 3 : (type == FX_SPARKLE ? 3 : (type == FX_LEAF ? 3 : 1)));
  for (int k = 0; k < n; k++) {
    for (int i = 0; i < MAXP; i++)
      if (!parts[i].life) {
        Particle& p = parts[i];
        uint32_t r = hash32(g_frame * 31 + i * 7 + k * 101 + wx * 13 + wy);
        p.type = type;
        p.x = (wx + (int)(r % 7) - 3) * 16; p.y = (wy + (int)((r >> 3) % 5) - 3) * 16;
        p.vx = (int)((r >> 8) % 17) - 8; p.vy = -6 - (int)((r >> 13) % 8);
        p.life = 30 + (r >> 17) % 20;
        switch (type) {
          case FX_SMOKE: p.vx = 1 + (r >> 9) % 3; p.vy = -4; p.life = 60; break;
          case FX_HEART: case FX_SKULL: p.vx = 0; p.vy = -5; p.life = 50; p.x = wx * 16; p.y = (wy - 6) * 16; break;
          case FX_SPLASH: p.vy = -14 - (int)((r >> 13) % 8); p.life = 18; break;
          case FX_LEAF: p.vy = 3; p.life = 40; break;
          case FX_COIN: p.vx = 0; p.vy = -5; p.life = 22; p.x = wx * 16; p.y = (wy - 4) * 16; break;
          case FX_BOLT: p.vx = 0; p.vy = 0; p.life = 10; p.x = wx * 16; p.y = wy * 16; break;
          default: break;
        }
        break;
      }
  }
}

void renderUpdateFx(int dtMs) {
  (void)dtMs;
  // lightning in a storm
  if (W.stormTicks && uiWorldVisible() && curSeason() != WINTER && hash32(g_frame * 7919u + 13) % 140 == 0) {
    g_flash = 2;
    sfx(SFX_THUNDER);
  }
  for (int i = 0; i < MAXP; i++) {
    Particle& p = parts[i];
    if (!p.life) continue;
    p.life--;
    p.x += p.vx; p.y += p.vy;
    if (p.type == FX_SPLASH) p.vy += 2;  // only water splashes fall back down
    if (p.type == FX_LEAF) p.vx = ((g_frame + i) & 8) ? 3 : -3;
  }
  // ambient: chimney smoke, embers
  if ((g_frame & 7) == 0) {
    int tx0 = (int)g_camX / TILE, ty0 = (int)g_camY / TILE;
    int tw = SCREEN_W / (TILE * g_zoom) + 1, th = VIEW_H / (TILE * g_zoom) + 1;
    for (int k = 0; k < 3; k++) {
      int tx = tx0 + (int)(hash32(g_frame + k * 977) % tw), ty = ty0 + (int)(hash32(g_frame * 3 + k) % th);
      if (!inMap(tx, ty)) continue;
      const Tile& t = tileAt(tx, ty);
      uint8_t tt = t.t & TF_MASK;
      if (tt == T_FIRE) fxSpawn(FX_EMBER, tx * TILE + 4, ty * TILE + 1);
      else if (t.bld) {
        const Building& b = W.b[t.bld - 1];
        bool cold = curSeason() == WINTER || g_light < 0.6f;
        // a cold hearth sends up no smoke when the tribe has run out of firewood
        bool hearth = !(curSeason() == WINTER && b.tribe < MAX_TRIBES && W.t[b.tribe].cold && (hash32(t.bld) & 1));
        if (b.fire) fxSpawn(FX_EMBER, tx * TILE + 4, ty * TILE - 2);
        else if (b.progress >= 100 && hearth && ((b.type == B_CENTER && W.t[b.tribe < MAX_TRIBES ? b.tribe : 0].era == 0) ||
                                  b.type == B_WORKSHOP || (cold && (b.type == B_HOUSE || b.type == B_HUT))))
          fxSpawn(FX_SMOKE, tx * TILE + (b.type == B_CENTER ? 4 : 6), ty * TILE - 1);
      } else if (tt == T_WATER && (hash32(g_frame + tx) & 31) == 0) {
        fxSpawn(FX_SPLASH, tx * TILE + 4, ty * TILE + 4);
      }
    }
  }
}

static void drawParticles(Canvas& c) {
  for (int i = 0; i < MAXP; i++) {
    const Particle& p = parts[i];
    if (!p.life) continue;
    int x = p.x >> 4, y = p.y >> 4;
    switch (p.type) {
      case FX_SMOKE: {
        uint16_t col = swap16(p.life > 40 ? RGB565(170, 170, 176) : (p.life > 20 ? RGB565(130, 130, 140) : RGB565(96, 96, 104)));
        wpix(c, x, y, col);
        if (p.life > 30) wpix(c, x + 1, y, col);
        break;
      }
      case FX_SPARKLE: {
        uint16_t col = swap16((p.life / 4) & 1 ? RGB565(255, 240, 140) : RGB565(255, 255, 255));
        wpix(c, x, y, col);
        if (p.life & 4) { wpix(c, x - 1, y, col); wpix(c, x + 1, y, col); wpix(c, x, y - 1, col); wpix(c, x, y + 1, col); }
        break;
      }
      case FX_HEART: {
        uint16_t col = swap16(RGB565(240, 70, 110));
        wpix(c, x - 1, y, col); wpix(c, x + 1, y, col);
        wpix(c, x - 1, y + 1, col); wpix(c, x, y + 1, col); wpix(c, x + 1, y + 1, col); wpix(c, x, y + 2, col);
        break;
      }
      case FX_SKULL: {
        uint16_t col = swap16(RGB565(220, 226, 240));
        wpix(c, x, y, col); wpix(c, x, y + 1, col); wpix(c, x - 1, y + 1, col); wpix(c, x + 1, y + 1, col);
        if (p.life & 8) wpix(c, x - 1, y + 2, col); else wpix(c, x + 1, y + 2, col);
        break;
      }
      case FX_SPLASH: wpix(c, x, y, swap16(RGB565(210, 230, 250))); break;
      case FX_LEAF: wpix(c, x, y, pal[MAX_TRIBES][P_LEAF]); break;
      case FX_EMBER: wpix(c, x, y, swap16((p.life & 4) ? RGB565(255, 180, 40) : RGB565(255, 90, 20))); break;
      case FX_DUST: wpix(c, x, y, pal[MAX_TRIBES][P_PATH]); break;
      case FX_COIN: {  // small gold glint that rises and twinkles out
        uint16_t col = swap16(p.life > 8 ? RGB565(255, 214, 60) : RGB565(200, 150, 40));
        wpix(c, x, y, col);
        if (p.life > 12) wpix(c, x + 1, y, col);
        break;
      }
      case FX_BOLT: {
        uint16_t col = swap16((p.life & 2) ? RGB565(255, 255, 255) : RGB565(255, 240, 120));
        int bx = x, by = y;
        int top = (int)g_camY - 4;
        uint32_t h = hash32(i * 7919 + (p.x >> 4));
        while (by > top) {
          wpix(c, bx, by, col);
          by--;
          if ((h & 3) == 0) bx += ((h >> 2) & 1) ? 1 : -1;
          h = hash32(h);
        }
        break;
      }
    }
  }
}

// =====================================================================================  weather
static void drawWeather(Canvas& c) {
  if (!W.rainTicks) return;
  bool snow = curSeason() == WINTER;
  int n = (snow ? 70 : 90) * (W.stormTicks ? 2 : 1);
  uint16_t col = swap16(snow ? RGB565(240, 244, 255) : RGB565(150, 180, 230));
  for (int i = 0; i < n; i++) {
    uint32_t h = hash32(i * 2654435761u + 77);
    int speed = snow ? 1 : 6;
    int x = (int)(h % (SCREEN_W + 60)) - (snow ? 0 : (int)(g_frame * speed / 2) % 60);
    int y = HUD_H + (int)((h >> 9) % VIEW_H + g_frame * speed) % VIEW_H;
    if (snow) x += (int)(3 * sinf((g_frame + i * 13) * 0.08f));
    else x = (x + (int)(g_frame * 3)) % (SCREEN_W + 60) - 30;
    put(c, x, y, col);
    if (!snow) { put(c, x - 1, y + 1, col); put(c, x - 2, y + 2, col); }
    else if (i & 1) put(c, x + 1, y, col);
  }
}

// =====================================================================================  minimap colour
uint16_t mapColor(int x, int y) {
  const Tile& t = tileAt(x, y);
  uint8_t tt = t.t & TF_MASK;
  int s = curSeason();
  uint16_t c;
  if (t.bld) {
    const Building& b = W.b[t.bld - 1];
    if (b.fire) return (g_frame & 4) ? RGB565(255, 120, 20) : RGB565(255, 220, 60);
    return b.tribe < MAX_TRIBES ? tribeColor(b.tribe) : RGB565(120, 120, 120);
  }
  switch (tt) {
    case T_DEEP: c = RGB565(24, 52, 112); break;
    case T_WATER: c = RGB565(58, 128, 190); break;
    case T_SAND: c = RGB565(222, 204, 146); break;
    case T_GRASS: c = s == WINTER ? RGB565(220, 226, 234) : (s == AUTUMN ? RGB565(150, 148, 64) : RGB565(84, 164, 64)); break;
    case T_FOREST: c = (t.t & TF_PINE) ? RGB565(30, 100, 60) : (s == AUTUMN ? RGB565(200, 120, 40) : RGB565(46, 126, 46)); break;
    case T_HILL: c = RGB565(150, 130, 96); break;
    case T_MOUNTAIN: c = RGB565(110, 110, 120); break;
    case T_FARM: c = t.res >= CROP_RIPE && t.res != CROP_BLIGHT ? RGB565(232, 196, 72) : RGB565(130, 90, 50); break;
    case T_ASH: c = RGB565(64, 60, 58); break;
    case T_FIRE: c = (g_frame & 4) ? RGB565(255, 120, 20) : RGB565(255, 220, 60); break;
    default: c = 0;
  }
  if ((t.meta >> 3) >= 8 && (tt == T_GRASS || tt == T_SAND)) c = RGB565(176, 146, 98);
  if (t.t & TF_ROAD) c = RGB565(150, 150, 156);
  uint8_t o = t.meta & 7;
  if (o && !isWater(tt)) {
    // tint toward tribe colour
    uint16_t tc = tribeColor(o - 1);
    c = ((c >> 1) & 0x7BEF) + ((tc >> 2) & 0x39E7) + ((c >> 2) & 0x39E7);
  }
  return c;
}

// fishing boats under sail, with their fisher aboard (and a line over the side while the nets are out)
static void drawBoats(Canvas& c) {
  for (int i = 0; i < MAX_BOATS; i++) {
    const Boat& b = g_boats[i];
    if (!b.active) continue;
    const Villager& v = W.v[b.crew % MAX_VILLAGERS];
    const uint16_t* p = pal[v.tribe < MAX_TRIBES ? v.tribe : MAX_TRIBES];
    int bob = ((g_frame / 12) + i) & 1;
    int x = b.px, y = b.py + 3 + bob;
    blitSpr(c, spr[S_BOAT], x, y, p);
    wpix(c, x + 1, y + 1, p[P_SKIN]);   // the fisher
    wpix(c, x + 1, y + 2, p[P_TRIBE]);
    if (b.phase == 1) { wpix(c, x - 1, y + 3, p[P_LGREY]); wpix(c, x - 1, y + 5, p[P_LGREY]); }
  }
}

// =====================================================================================  frame
void renderFrame(void (*push)(int y, int h, uint16_t* buf), uint16_t* bufA, uint16_t* bufB) {
  g_frame++;
  buildPalettes();
  Z = g_zoom;
  camXi = (int)g_camX; camYi = (int)g_camY;
  bool world = uiWorldVisible();
  int tx0 = camXi / TILE - 1, ty0 = camYi / TILE - 1;
  int tx1 = (camXi + SCREEN_W / Z) / TILE + 1, ty1 = (camYi + VIEW_H / Z) / TILE + 2;
  if (world) buildDrawList(tx0, ty0, tx1, ty1);
  uint16_t* bufs[2] = {bufA, bufB};
  for (int band = 0, y = 0; y < SCREEN_H; band++, y += BAND_H) {
    Canvas c;
    c.buf = bufs[band & 1];
    c.y0 = y; c.h = imin(BAND_H, SCREEN_H - y);
    if (world && y + c.h > HUD_H) {
      cvClip(c, 0, HUD_H, SCREEN_W, SCREEN_H);
      int wy0 = camYi + (imax(c.y0, HUD_H) - HUD_H) / Z, wy1 = camYi + (c.y0 + c.h - HUD_H) / Z;
      drawGround(c, tx0 + 1, wy0 / TILE, tx1 - 1, wy1 / TILE);
      drawBorders(c, tx0 + 1, wy0 / TILE, tx1 - 1, wy1 / TILE);
      drawBoats(c);
      int bandTop = wy0, bandBot = wy1 + 16;
      for (int k = 0; k < dlN; k++) {
        const Drawable& d = dl[k];
        if (d.key < bandTop - 2 || d.key > bandBot) continue;
        if (d.kind == K_TILE) drawTileObj(c, d.idx);
        else if (d.kind == K_VILL) {
          const Villager& v = W.v[d.idx];
          int wx, wy; villPos(v, &wx, &wy);
          drawVillagerAt(c, v, wx, wy, pal[(v.flags & VF_STRANGER) ? MAX_TRIBES : v.tribe], d.idx);  // castaways: plain clothes
          if ((int)d.idx == g_follow && ((g_frame >> 3) & 1)) {
            uint16_t mc = swap16(RGB565(255, 240, 80));
            int ax = wx + 3, ay = wy - 4 + (v.job == J_CHILD ? 3 : 0);
            wpix(c, ax, ay, mc); wpix(c, ax + 1, ay, mc); wpix(c, ax - 1, ay - 1, mc); wpix(c, ax + 2, ay - 1, mc);
          }
        } else drawAnimal(c, W.a[d.idx], d.idx);
      }
      drawParticles(c);
      drawWeather(c);
      if (g_flash) cvDim(c, 0, 0, SCREEN_W, SCREEN_H, 1);  // dramatic dark flash under the bolt
    } else {
      cvNoClip(c);
      cvFill(c, 0, c.y0, SCREEN_W, c.h, RGB565(16, 20, 30));
    }
    cvNoClip(c);
    uiDrawBand(c);
    push(c.y0, c.h, c.buf);
  }
  if (g_flash) g_flash--;
}
