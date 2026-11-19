// Rendering primitives shared by render.cpp and ui.cpp
#pragma once
#include "game.h"

#define RGB565(r, g, b) (uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3))
static inline uint16_t swap16(uint16_t c) { return (uint16_t)((c >> 8) | (c << 8)); }

#define BAND_H 40

struct Canvas {
  uint16_t* buf;  // SCREEN_W * h pixels, byte-swapped RGB565
  int y0, h;
  int clipX0, clipY0, clipX1, clipY1;  // screen-space clip (inclusive x0,y0 / exclusive x1,y1)
};

void cvClip(Canvas& c, int x0, int y0, int x1, int y1);
void cvNoClip(Canvas& c);
void cvFill(Canvas& c, int x, int y, int w, int h, uint16_t color);
void cvDim(Canvas& c, int x, int y, int w, int h, int shift);   // darken region (shift 1 = 50%, 2 = 25%)
void cvRect(Canvas& c, int x, int y, int w, int h, uint16_t color);
void cvPixel(Canvas& c, int x, int y, uint16_t color);
void cvHLine(Canvas& c, int x, int y, int w, uint16_t color);
void cvVLine(Canvas& c, int x, int y, int h, uint16_t color);
int  cvText(Canvas& c, int x, int y, const char* s, uint16_t color, int scale = 1);
int  cvTextShadow(Canvas& c, int x, int y, const char* s, uint16_t color, int scale = 1);
int  textWidth(const char* s, int scale = 1);
void cvIcon(Canvas& c, int icon, int x, int y, uint16_t color);  // 7x7 icons
enum Icon { IC_SUN, IC_MOON, IC_FAITH, IC_HEART, IC_FOOD, IC_WOOD, IC_STONE, IC_PEOPLE, IC_CLOSE, IC_NEXT, IC_MENU,
            IC_RAIN, IC_SNOW, IC_SKULL, IC_COUNT };

void renderInit();
void renderFrame(void (*push)(int y, int h, uint16_t* buf), uint16_t* bufA, uint16_t* bufB);
void renderUpdateFx(int dtMs);
uint16_t tribeColor(int k);       // RGB565 (not swapped)
uint16_t paletteColor(int ci);    // a tribe colour by palette index
uint16_t tribeColorDark(int k);
uint16_t mapColor(int x, int y);  // minimap colour (not swapped)
void drawVillagerIcon(Canvas& c, int idx, int sx, int sy, int scale);

// camera (owned by ui.cpp)
extern float g_camX, g_camY;  // world art-pixel coordinate of the view's top-left
extern int g_zoom;            // 1 or 2 screen pixels per art pixel
extern uint32_t g_frame;
bool uiWorldVisible();
void uiDrawBand(Canvas& c);
