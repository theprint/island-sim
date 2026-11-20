// Island generation
#include "game.h"
#include <math.h>
#include <stdio.h>

int foundTribe(int x, int y, int parent, int settlers, bool withCamp);
int spawnAnimal(int type, int x, int y);

static float hnoise(int xi, int yi, uint32_t s) {
  return (hash32((uint32_t)(xi * 73856093) ^ (uint32_t)(yi * 19349663) ^ s) & 0xFFFF) / 65535.0f;
}
static float vnoise(float x, float y, uint32_t s) {
  int xi = (int)floorf(x), yi = (int)floorf(y);
  float fx = x - xi, fy = y - yi;
  float sx = fx * fx * (3 - 2 * fx), sy = fy * fy * (3 - 2 * fy);
  float a = hnoise(xi, yi, s), b = hnoise(xi + 1, yi, s), c = hnoise(xi, yi + 1, s), d = hnoise(xi + 1, yi + 1, s);
  return (a * (1 - sx) + b * sx) * (1 - sy) + (c * (1 - sx) + d * sx) * sy;
}
static float fbm(float x, float y, uint32_t s) {
  float a = 0.5f, f = 1, sum = 0, norm = 0;
  for (int o = 0; o < 5; o++) { sum += a * vnoise(x * f, y * f, s + o * 1013); norm += a; a *= 0.5f; f *= 2.0f; }
  return sum / norm;
}

void generateWorld(uint32_t seed) {
  memset(&W, 0, sizeof(W));
  W.magic = WORLD_MAGIC;
  W.version = WORLD_VERSION;
  W.seed = seed;
  W.rng = hash32(seed) | 1;
  W.faith = 6;
  W.tick = TICKS_PER_DAY / 4;  // start at morning, spring
  W.set.speed = 1; W.set.zoom = 2; W.set.sound = 1; W.set.bright = 3; W.set.tour = 1;

  const float cx = MAP_W / 2.0f, cy = MAP_H / 2.0f;
  // slightly squashed, rotated island shape for variety
  float ang = (hash32(seed + 5) % 628) / 100.0f;
  float ca = cosf(ang), sa = sinf(ang);
  float stretch = 0.85f + (hash32(seed + 9) % 30) / 100.0f;

  for (int y = 0; y < MAP_H; y++)
    for (int x = 0; x < MAP_W; x++) {
      float dx = (x - cx) / (MAP_W * 0.5f), dy = (y - cy) / (MAP_H * 0.5f);
      float rx = dx * ca - dy * sa, ry = (dx * sa + dy * ca) * stretch;
      float d2 = rx * rx + ry * ry;
      float e = fbm(x * 0.045f, y * 0.045f, seed);
      float h = e * 0.95f + (1.0f - d2 * 1.15f) * 0.6f - 0.64f;
      float m = fbm(x * 0.07f, y * 0.07f, seed + 999);
      float r = fbm(x * 0.11f, y * 0.11f, seed + 555);  // breaks mountains into ranges with passes
      Tile& t = tileAt(x, y);
      uint32_t hh = hash32(seed ^ (x * 131 + y * 7919));
      if (x < 2 || y < 2 || x >= MAP_W - 2 || y >= MAP_H - 2) h = -1;
      if (h < -0.05f) { t.t = T_DEEP; t.res = 0; }
      else if (h < 0.0f) { t.t = T_WATER; t.res = 120 + hh % 100; }
      else if (h < 0.035f) { t.t = T_SAND; }
      else if (h < 0.33f) {
        if (m > 0.50f) { t.t = T_FOREST; t.res = 140 + hh % 116; if (h > 0.22f || (hh >> 8) % 5 == 0) t.t |= TF_PINE; }
        else { t.t = T_GRASS; t.res = hh % 256; if ((hh >> 12) % 100 < 5) t.t |= TF_BUSH; }
      } else if (h < 0.42f || r < 0.5f) {
        if (m > 0.60f) { t.t = T_FOREST | TF_PINE; t.res = 120 + hh % 136; }
        else { t.t = T_HILL; t.res = 200 + hh % 56; }
      } else { t.t = T_MOUNTAIN; }
    }

  // ---- main landmass: flood fill from most central land tile
  // scratch buffers only needed while generating: borrow them from the heap
  uint8_t* mark = (uint8_t*)calloc(MAP_N, 1);
  uint16_t* q = (uint16_t*)malloc(MAP_N * sizeof(uint16_t));
  if (!mark || !q) { free(mark); free(q); return; }
  int sx = -1, sy = -1, best = 1 << 30;
  for (int y = 0; y < MAP_H; y++)
    for (int x = 0; x < MAP_W; x++)
      if (passable(x, y) && terr(x, y) != T_MOUNTAIN) {
        int d = (x - MAP_W / 2) * (x - MAP_W / 2) + (y - MAP_H / 2) * (y - MAP_H / 2);
        if (d < best) { best = d; sx = x; sy = y; }
      }
  if (sx < 0) { sx = MAP_W / 2; sy = MAP_H / 2; setTerr(sx, sy, T_GRASS); }
  {
    int qh = 0, qt = 0;
    q[qt++] = sy * MAP_W + sx; mark[sy * MAP_W + sx] = 1;
    while (qh < qt) {
      int i = q[qh++], x = i % MAP_W, y = i / MAP_W;
      static const int8_t d4[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
      for (auto& d : d4) {
        int nx = x + d[0], ny = y + d[1];
        if (!passable(nx, ny)) continue;
        int j = ny * MAP_W + nx;
        if (mark[j]) continue;
        mark[j] = 1; q[qt++] = j;
      }
    }
  }

  // ---- choose tribe sites
  int sites[3][2]; int nSites = 0;
  for (int k = 0; k < 3; k++) {
    int bestScore = -1, bx = -1, by = -1;
    for (int tries = 0; tries < 700; tries++) {
      int x = 6 + rndi(MAP_W - 12), y = 6 + rndi(MAP_H - 12);
      if (!mark[y * MAP_W + x] || terr(x, y) != T_GRASS) continue;
      bool ok = true;
      for (int s = 0; s < nSites; s++) {
        int dx = x - sites[s][0], dy = y - sites[s][1];
        if (dx * dx + dy * dy < 26 * 26) ok = false;
      }
      if (!ok) continue;
      int score = 0;
      for (int yy = y - 7; yy <= y + 7; yy++)
        for (int xx = x - 7; xx <= x + 7; xx++) {
          if (!inMap(xx, yy)) continue;
          int d = cheb(x, y, xx, yy);
          uint8_t t = terr(xx, yy);
          if (t == T_GRASS && d <= 4) score += 3;
          if (t == T_FOREST && d >= 3) score += 2;
          if (t == T_HILL) score += 2;
          if (t == T_WATER && d <= 6) score += 2;
          if (t == T_MOUNTAIN && d <= 3) score -= 4;
          if ((t == T_DEEP || t == T_WATER) && d <= 2) score -= 6;
        }
      score += rndi(20);
      if (score > bestScore) { bestScore = score; bx = x; by = y; }
    }
    if (bx < 0) break;
    sites[nSites][0] = bx; sites[nSites][1] = by; nSites++;
  }

  for (int s = 0; s < nSites; s++) foundTribe(sites[s][0], sites[s][1], 255, 9, true);

  // ---- wildlife
  int placed = 0;
  for (int tries = 0; tries < 3000 && placed < 26; tries++) {
    int x = rndi(MAP_W), y = rndi(MAP_H);
    if (!mark[y * MAP_W + x]) continue;
    uint8_t t = terr(x, y);
    if (t != T_FOREST && t != T_GRASS) continue;
    bool nearTown = false;
    for (int s = 0; s < nSites; s++) if (cheb(x, y, sites[s][0], sites[s][1]) < 10) nearTown = true;
    if (nearTown) continue;
    if (spawnAnimal(placed % 4 == 3 ? A_BOAR : A_DEER, x, y) >= 0) placed++;
  }
  free(mark);
  free(q);
  placeHolySites();
  chronicle(-1, MAP_W / 2, MAP_H / 2, "The island wakes. %d tribes", nSites);
}
