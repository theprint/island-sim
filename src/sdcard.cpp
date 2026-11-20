// The microSD card (VSPI: SCK 18, MISO 19, MOSI 23, CS 5). Optional: everything works without it.
//
// Each island gets a folder, /miniworld/island-<seed>/, holding:
//   chronicle.txt   every chronicle entry, in full (the screen keeps the last 40, cut to 42 letters); * = milestone
//   history.csv     each town's population, once a season
//   saves/Y0092.bin a copy of the world at each new year (restore with the serial command R<year>)
//   saves/latest.bin a copy of every save (each autosave): if the chip loses its save, the island comes back from it
// and /miniworld/last.txt names the island the device ran last.
#include <Arduino.h>
#include <SPI.h>
#include <SD.h>
#include <LittleFS.h>
#include "sd_diskio.h"
#include "ff.h"
#include "diskio.h"
#include "game.h"

static SPIClass sdSPI(VSPI);
static bool sdOk = false;
bool g_sdQuiet = false;  // a balance test: what happens there didn't happen to the island

bool sdReady() { return sdOk; }

void sdStatus() {
  if (!sdOk) { Serial.println("SD: no card mounted (it must be formatted FAT32)"); return; }
  uint8_t t = SD.cardType();
  const char* tn = t == CARD_MMC ? "MMC" : (t == CARD_SD ? "SDSC" : (t == CARD_SDHC ? "SDHC/SDXC" : "unknown"));
  Serial.printf("SD: %s card, %llu MB, filesystem %llu MB, %llu MB used\n", tn, SD.cardSize() >> 20, SD.totalBytes() >> 20,
                SD.usedBytes() >> 20);
}

// ---------------------------------------------------------------- the island's folder
static void islandDir(char* out, size_t n, const char* sub = nullptr) {
  snprintf(out, n, "/miniworld/island-%08lX%s%s", (unsigned long)W.seed, sub ? "/" : "", sub ? sub : "");
}
static void ensureDirs() {
  char p[64];
  if (!SD.exists("/miniworld")) SD.mkdir("/miniworld");
  islandDir(p, sizeof(p));
  if (!SD.exists(p)) SD.mkdir(p);
  islandDir(p, sizeof(p), "saves");
  if (!SD.exists(p)) SD.mkdir(p);
}

// ---------------------------------------------------------------- the chronicle, buffered (written every few seconds)
static char* logBuf;          // 4 KB, on the heap (static RAM is full with the world)
static const size_t LOG_CAP = 4096;
static size_t logLen = 0;

static void flushLog() {
  if (!sdOk || !logLen || !logBuf) return;
  ensureDirs();
  char p[64];
  islandDir(p, sizeof(p), "chronicle.txt");
  File f = SD.open(p, FILE_APPEND);
  if (f) { f.write((const uint8_t*)logBuf, logLen); f.close(); }
  logLen = 0;
}

static void logLine(const char* line) {
  if (!sdOk || g_sdQuiet || !logBuf) return;
  size_t n = strlen(line);
  if (logLen + n + 1 >= LOG_CAP) flushLog();
  if (n + 1 >= LOG_CAP) return;
  memcpy(logBuf + logLen, line, n);
  logLen += n;
  logBuf[logLen++] = '\n';
}

void sdLog(int tribe, const char* text, bool mile) {
  if (!sdOk || g_sdQuiet) return;
  char line[200];
  const char* who = tribe >= 0 && tribe < MAX_TRIBES && W.t[tribe].alive ? W.t[tribe].name : "-";
  snprintf(line, sizeof(line), "Y%d %s %d\t%s%s\t%s", curYear(), seasonName(curSeason()), dayOfSeason(), mile ? "* " : "",
           who, text);
  logLine(line);
}

void sdNote(const char* text) {  // a line about the archive itself (a reload, a restore)
  char line[120];
  snprintf(line, sizeof(line), "--- Y%d %s %d: %s", curYear(), seasonName(curSeason()), dayOfSeason(), text);
  logLine(line);
}

// ---------------------------------------------------------------- history: each town's population, once a season
void sdHistory() {
  if (!sdOk || g_sdQuiet) return;
  ensureDirs();
  char p[64];
  islandDir(p, sizeof(p), "history.csv");
  bool fresh = !SD.exists(p);
  File f = SD.open(p, FILE_APPEND);
  if (!f) return;
  if (fresh) f.print("year,season,towns (name=people)...\n");
  f.printf("%d,%s", curYear(), seasonName(curSeason()));
  for (int k = 0; k < MAX_TRIBES; k++)
    if (W.t[k].alive && !W.t[k].outlaw) f.printf(",%s=%d", W.t[k].name, W.t[k].pop);
  f.print("\n");
  f.close();
}

// ---------------------------------------------------------------- yearly save backups
static bool writeBackup(const char* name) {
  ensureDirs();
  char p[80];
  snprintf(p, sizeof(p), "/miniworld/island-%08lX/saves/%s", (unsigned long)W.seed, name);
  File f = SD.open(p, FILE_WRITE);
  if (!f) return false;
  size_t n = f.write((const uint8_t*)&W, sizeof(W));
  f.close();
  return n == sizeof(W);
}

static void yearlyBackup() {
  static uint32_t seed = 0;
  static int year = 0;
  if (seed == W.seed && year == curYear()) return;
  bool sameIsland = seed == W.seed;
  seed = W.seed; year = curYear();
  char name[16];
  snprintf(name, sizeof(name), "Y%04d.bin", year);
  char p[80];
  snprintf(p, sizeof(p), "/miniworld/island-%08lX/saves/%s", (unsigned long)W.seed, name);
  if (!sameIsland && SD.exists(p)) return;  // after a restart: this year is already kept
  uint32_t t0 = millis();
  bool ok = writeBackup(name);
  Serial.printf("SD: backed up %s (%s, %lu ms)\n", name, ok ? "ok" : "FAILED", (unsigned long)(millis() - t0));
}

void sdBackupList() {
  if (!sdOk) { sdStatus(); return; }
  char p[64];
  islandDir(p, sizeof(p), "saves");
  File d = SD.open(p);
  if (!d) { Serial.println("SD: no backups yet"); return; }
  Serial.print("SD backups:");
  int n = 0;
  for (File e = d.openNextFile(); e; e = d.openNextFile()) { Serial.printf(" %s", e.name()); n++; }
  Serial.printf("  (%d)  restore one with R<year>, e.g. R%d\n", n, curYear());
}

// copy a save from the card over the island's save on the internal flash (loading it is up to the caller)
static bool copyToFlash(const char* p) {
  File src = SD.open(p, FILE_READ);
  if (!src) return false;
  size_t srcSize = src.size();
  File dst = LittleFS.open("/world.tmp", "w");
  if (!dst) { src.close(); return false; }
  const size_t CH = 2048;
  uint8_t* chunk = (uint8_t*)malloc(CH);
  size_t total = 0;
  for (int n; chunk && (n = src.read(chunk, CH)) > 0;) total += dst.write(chunk, n);
  free(chunk);
  src.close(); dst.close();
  if (total != srcSize) {  // (an older version's backup may be smaller: loading migrates it)
    Serial.printf("SD: copied %u of %u bytes; not restoring\n", (unsigned)total, (unsigned)srcSize);
    LittleFS.remove("/world.tmp");
    return false;
  }
  LittleFS.remove("/world.bin");
  if (!LittleFS.rename("/world.tmp", "/world.bin")) return false;
  Serial.printf("SD: copied %s to the chip (%u bytes)\n", p, (unsigned)total);
  return true;
}

// put a backup in place of the island's save on the internal flash, then load it (the island as it is now is kept
// on the card as saves/undo.bin)
bool sdRestore(int year) {
  if (!sdOk) { sdStatus(); return false; }
  char p[80];
  if (year > 0) snprintf(p, sizeof(p), "/miniworld/island-%08lX/saves/Y%04d.bin", (unsigned long)W.seed, year);
  else snprintf(p, sizeof(p), "/miniworld/island-%08lX/saves/undo.bin", (unsigned long)W.seed);  // R0: undo a restore
  if (!SD.exists(p)) { Serial.printf("SD: no %s\n", year > 0 ? "backup for that year" : "undo.bin"); return false; }
  flushLog();
  if (year > 0) writeBackup("undo.bin");
  return copyToFlash(p);
}

// ---------------------------------------------------------------- a copy of every save, and coming back from it
static void rememberIsland() {  // /miniworld/last.txt: the island this device ran last
  static uint32_t noted = 0;
  if (noted == W.seed + 1) return;
  File f = SD.open("/miniworld/last.txt", FILE_WRITE);
  if (!f) return;
  f.printf("%08lX\n", (unsigned long)W.seed);
  f.close();
  noted = W.seed + 1;
}

// called after each save to the chip: the same world goes to saves/latest.bin (written aside, then swapped in, so a
// power cut mid-write leaves the previous copy whole)
void sdMirror() {
  if (!sdOk || g_sdQuiet) return;
  uint32_t t0 = millis();
  char tmp[80], fin[80];
  snprintf(tmp, sizeof(tmp), "/miniworld/island-%08lX/saves/latest.tmp", (unsigned long)W.seed);
  snprintf(fin, sizeof(fin), "/miniworld/island-%08lX/saves/latest.bin", (unsigned long)W.seed);
  bool ok = writeBackup("latest.tmp");
  if (ok) { SD.remove(fin); ok = SD.rename(tmp, fin); }
  if (ok) rememberIsland();
  Serial.printf("SD: copied the save to the card (%s, %lu ms)\n", ok ? "ok" : "FAILED", (unsigned long)(millis() - t0));
}

// at boot, when the chip has no save (another program was flashed in between, or the flash was erased): put the last
// island's newest save from the card on the chip. The caller loads it.
bool sdRecover() {
  if (!sdOk) return false;
  char id[16] = {0};
  File f = SD.open("/miniworld/last.txt", FILE_READ);
  if (f) {
    int n = f.readBytesUntil('\n', id, 8);
    id[n > 0 ? n : 0] = 0;
    f.close();
  }
  if (!id[0]) {  // an island archived before last.txt existed: only if it is the one island on the card
    File d = SD.open("/miniworld");
    if (!d) return false;
    int count = 0;
    for (File e = d.openNextFile(); e; e = d.openNextFile())
      if (e.isDirectory() && !strncmp(e.name(), "island-", 7)) { if (!count) strlcpy(id, e.name() + 7, sizeof(id)); count++; }
    d.close();
    if (count != 1) { if (count) Serial.printf("SD: %d islands on the card and no last.txt; not guessing\n", count); return false; }
  }
  char p[80];
  snprintf(p, sizeof(p), "/miniworld/island-%s/saves/latest.bin", id);
  if (!SD.exists(p)) {  // no copy of the last save: the newest yearly backup
    char dir[64];
    snprintf(dir, sizeof(dir), "/miniworld/island-%s/saves", id);
    File d = SD.open(dir);
    if (!d) return false;
    int best = 0;
    for (File e = d.openNextFile(); e; e = d.openNextFile()) {
      int y;
      if (sscanf(e.name(), "Y%d.bin", &y) == 1 && y > best) best = y;
    }
    d.close();
    if (!best) return false;
    snprintf(p, sizeof(p), "/miniworld/island-%s/saves/Y%04d.bin", id, best);
  }
  Serial.printf("SD: the chip has no save; bringing back island %s from the card\n", id);
  return copyToFlash(p);
}

// ---------------------------------------------------------------- the last part of the chronicle file (serial G)
void sdShowLog() {
  if (!sdOk) { sdStatus(); return; }
  flushLog();
  char p[64];
  islandDir(p, sizeof(p), "chronicle.txt");
  File f = SD.open(p, FILE_READ);
  if (!f) { Serial.println("SD: no chronicle yet"); return; }
  size_t sz = f.size();
  Serial.printf("SD %s: %u bytes; the end:\n", p, (unsigned)sz);
  if (sz > 3000) f.seek(sz - 3000);
  char* buf = (char*)malloc(3001);
  if (!buf) { f.close(); return; }
  int n = f.read((uint8_t*)buf, 3000);
  f.close();
  buf[n > 0 ? n : 0] = 0;
  Serial.println(buf);
  free(buf);
}

// a new folder for an island that already has a past: start the archive with what the device still remembers
// (the last 40 chronicle entries, cut to 42 letters, and the History screen's seasons)
static void backfill() {
  static uint32_t done = 0;
  if (done == W.seed + 1) return;
  done = W.seed + 1;
  char p[64];
  islandDir(p, sizeof(p), "chronicle.txt");
  if (SD.exists(p)) return;
  ensureDirs();
  File f = SD.open(p, FILE_WRITE);
  if (!f) return;
  f.printf("MiniWorld chronicle of island %08lX: day, town, entry (* = a milestone)\n", (unsigned long)W.seed);
  if (W.chronCount) f.print("--- earlier entries, as the device remembered them:\n");
  for (int i = 0; i < W.chronCount; i++) {
    const Chron& e = W.chron[(W.chronHead + CHRON_N - W.chronCount + i) % CHRON_N];
    bool mile = false;
    for (int m = 0; m < W.mileCount && !mile; m++) mile = !memcmp(&W.mile[m], &e, sizeof(Chron));
    const char* who = e.tribe < MAX_TRIBES && W.t[e.tribe].alive ? W.t[e.tribe].name : "-";
    f.printf("Y%d %s %d\t%s%s\t%s\n", e.day / DAYS_PER_YEAR + 1, seasonName((e.day / DAYS_PER_SEASON) % 4),
             e.day % DAYS_PER_SEASON + 1, mile ? "* " : "", who, e.text);
  }
  f.print("--- from here on, as it happens:\n");
  f.close();
  islandDir(p, sizeof(p), "history.csv");
  if (SD.exists(p) || !W.histCount) return;
  f = SD.open(p, FILE_WRITE);
  if (!f) return;
  f.print("year,season,towns (name=people)...\n");
  for (int i = 0; i < W.histCount; i++) {
    const HistSample& s = W.hist[(W.histHead + HIST_N - W.histCount + i) % HIST_N];
    int season = (int)W.histSeason - (W.histCount - 1 - i);
    if (season < 0) continue;
    f.printf("%d,%s", season / 4 + 1, seasonName(season % 4));
    for (int k = 0; k < MAX_TRIBES; k++) {
      if (!s.col[k]) continue;
      bool same = W.t[k].alive && W.t[k].color + 1 == s.col[k];  // the town in that slot may be long gone
      if (same) f.printf(",%s=%d", W.t[k].name, s.pop[k]);
      else f.printf(",town%d=%d", k + 1, s.pop[k]);
    }
    f.print("\n");
  }
  f.close();
}

// called from the main loop: write the buffered chronicle every few seconds, and back up each new year
void sdTick(uint32_t now) {
  if (!sdOk || g_sdQuiet) return;
  static uint32_t last = 0;
  if (now - last < 5000) return;
  last = now;
  backfill();
  flushLog();
  yearlyBackup();
}

// ---------------------------------------------------------------- set-up and repair
// when the card won't mount: is it there at all, and how is it formatted? (reads the partition table)
static void sdDiagnose() {
  uint8_t pdrv = sdcard_init(5, &sdSPI, 4000000);
  if (pdrv == 0xFF) { Serial.println("SD diag: no answer from a card (not inserted, or a bad contact)"); return; }
  if (disk_initialize(pdrv) & STA_NOINIT) { Serial.println("SD diag: a card is there but won't initialise"); sdcard_uninit(pdrv); return; }
  uint64_t mb = (uint64_t)sdcard_num_sectors(pdrv) * sdcard_sector_size(pdrv) >> 20;
  uint8_t* sec = (uint8_t*)malloc(512);
  if (!sec) { sdcard_uninit(pdrv); return; }
  if (disk_read(pdrv, sec, 0, 1) != RES_OK) { Serial.printf("SD diag: card answers (%llu MB) but sector 0 can't be read\n", mb); }
  else {
    uint8_t ptype = sec[0x1C2];
    bool boot = sec[510] == 0x55 && sec[511] == 0xAA;
    const char* fs = ptype == 0x07 ? "exFAT (or NTFS)" : (ptype == 0x0B || ptype == 0x0C ? "FAT32"
                     : (ptype == 0xEE ? "GPT" : (ptype == 0 ? "none / unpartitioned" : "other")));
    if (!memcmp(sec + 3, "EXFAT", 5)) fs = "exFAT (no partition table)";
    Serial.printf("SD diag: card answers, %llu MB; first partition type 0x%02X = %s%s\n", mb, ptype, fs,
                  boot ? "" : " (no boot signature)");
  }
  free(sec);
  sdcard_uninit(pdrv);
}

// format the whole card FAT32 (ERASES IT). Serial "F FORMAT" only: never runs on its own.
void sdFormat() {
  if (sdOk) { flushLog(); SD.end(); sdOk = false; }
  uint8_t pdrv = sdcard_init(5, &sdSPI, 20000000);
  if (pdrv == 0xFF) { Serial.println("SD format: no card"); return; }
  char drv[3] = {(char)('0' + pdrv), ':', 0};
  FATFS* fs = (FATFS*)malloc(sizeof(FATFS));
  const UINT workLen = 32768;
  uint8_t* work = (uint8_t*)malloc(workLen);
  if (!fs || !work) { Serial.println("SD format: out of memory"); free(fs); free(work); sdcard_uninit(pdrv); return; }
  FRESULT r = f_mount(fs, drv, 1);
  Serial.printf("SD format: mount before formatting gives FatFs error %d (%s)\n", (int)r,
                r == FR_OK ? "already readable" : (r == FR_NO_FILESYSTEM ? "no FAT filesystem: exFAT or blank" : "other"));
  f_mount(NULL, drv, 0);
  Serial.println("SD format: writing a FAT32 filesystem over the whole card...");
  uint32_t t0 = millis();
  r = f_mkfs(drv, FM_FAT32, 0, work, workLen);
  Serial.printf("SD format: %s (FatFs %d) in %lu s\n", r == FR_OK ? "done" : "FAILED", (int)r, (unsigned long)(millis() - t0) / 1000);
  free(work); free(fs);
  sdcard_uninit(pdrv);
  sdOk = SD.begin(5, sdSPI, 20000000, "/sd", 3);
  if (sdOk && !logBuf) logBuf = (char*)malloc(LOG_CAP);
  sdStatus();
}

void sdInit() {
  sdSPI.begin(18, 19, 23, 5);
  // (room for 3 open files: each has its own 4 KB cache, and the archive never has more than two open)
  sdOk = SD.begin(5, sdSPI, 20000000, "/sd", 3);
  if (!sdOk) sdOk = SD.begin(5, sdSPI, 4000000, "/sd", 3);  // some cards want a gentler clock
  sdStatus();
  if (!sdOk) { sdDiagnose(); return; }
  if (!logBuf) logBuf = (char*)malloc(LOG_CAP);
}
