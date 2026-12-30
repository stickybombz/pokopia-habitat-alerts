/* Native ABI tests for Habitat Alerts: loads the built mod.dll and emulates the Modtopia host. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <direct.h>
#include <modtopia/modtopia.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/tables.h"

typedef struct { char name[32]; MtEventFn fn; void *user; } Event;
static Event events[8];
static unsigned nevents, checks;
static MtConfigFn config_cb;
static void *config_user;
static MtMod *const mod_handle = (MtMod *)(uintptr_t)0x1234;
static const uint64_t memory_base = UINT64_C(0x10000000);
static const uint64_t save_ptr = memory_base + UINT64_C(0x1000);
static const uint64_t gm_ptr = memory_base + UINT64_C(0x2000);
static const uint64_t save_global = memory_base + UINT64_C(0x100);
static const uint64_t gm_global = memory_base + UINT64_C(0x200);
static const uint64_t name_fn = UINT64_C(0x7100b14e48);
static const uint64_t strings_base = memory_base + UINT64_C(0x7f0000);
static unsigned char *mem;
static size_t mem_size = 0x800000;
static uint64_t frame_now;
static int cfg_enabled = 1, cfg_show_habitat = 1, cfg_test;
static double cfg_seconds = 8;
static char cfg_key[32] = "F6";
static int fail_names;
static int notify_count;
static char last_notify[1400];
static double last_seconds;
static int writes;
static MtHost host;
static MtModInitFn mod_init_fn;

/* fake drawing, input and data dir */
static char drawn[300][300];
static float drawn_x[300], drawn_size[300];
static int ndrawn, draw_rect_calls;
static int sim_key_down;
static char sim_key[32];
static MtPad sim_pad;
static MtPad last_block;
static int block_calls;
static char data_dir_buf[512];

/* panel geometry the tests click on (mirrors mod.c) */
enum { PANEL_X = 240, PANEL_Y = 100, PANEL_W = 1440, PANEL_H = 880, ROW_TOP = 236, ROW_H = 48 };

#define CHECK(c, label) do { ++checks; if (!(c)) { fprintf(stderr, "FAIL: %s (line %d)\n", label, __LINE__); exit(1); } } while (0)

static int mem_read(uint64_t addr, void *out, size_t n) {
  if (addr < memory_base || addr - memory_base > mem_size || n > mem_size - (size_t)(addr - memory_base))
    return MT_ERR_FAULT;
  memcpy(out, mem + (size_t)(addr - memory_base), n);
  return MT_OK;
}
static int mem_write(uint64_t addr, const void *in, size_t n) {
  if (addr < memory_base || addr - memory_base > mem_size || n > mem_size - (size_t)(addr - memory_base))
    return MT_ERR_FAULT;
  memcpy(mem + (size_t)(addr - memory_base), in, n);
  ++writes;
  return MT_OK;
}
static void put(uint64_t addr, const void *v, size_t n) { CHECK(mem_write(addr, v, n) == MT_OK, "fixture write"); }

static uint64_t module_base(const char *name) { return !strcmp(name, "main") ? UINT64_C(0x7100000000) : 0; }
static uint64_t resolve(MtMod *mod, const char *name) {
  CHECK(mod == mod_handle, "resolve mod identity");
  if (!strcmp(name, "SaveRoot")) return save_global;
  if (!strcmp(name, "GameMgr")) return gm_global;
  if (!strcmp(name, "Creature::GetCreatureName")) return name_fn;
  return 0;
}
static int call_guest(uint64_t addr, MtCall *call) {
  CHECK(addr == name_fn, "only the name getter is called");
  if (fail_names) return MT_ERR_STATE;
  uint32_t nid = (uint32_t)(call->x[0] & 0xffff);
  for (int slot = 1; slot < ALERT_DEX_MAX; slot++) {
    if (DEX_NAME_ID[slot] == nid && DEX_EN[slot] && DEX_EN[slot][0]) {
      uint64_t at = strings_base + (uint64_t)nid * 48;
      memcpy(mem + (at - memory_base), DEX_EN[slot], strlen(DEX_EN[slot]) + 1);
      call->x[0] = at;
      return MT_OK;
    }
  }
  call->x[0] = 0;
  return MT_OK;
}
static int subscribe(MtMod *mod, const char *name, int priority, MtEventFn fn, void *user) {
  (void)priority;
  CHECK(mod == mod_handle, "subscribe mod identity");
  for (unsigned i = 0; i < nevents; i++)
    if (!strcmp(events[i].name, name)) { /* re-init after a simulated restart */
      events[i].fn = fn;
      events[i].user = user;
      return MT_OK;
    }
  CHECK(nevents < sizeof events / sizeof events[0], "event count");
  snprintf(events[nevents].name, sizeof events[nevents].name, "%s", name);
  events[nevents].fn = fn;
  events[nevents++].user = user;
  return MT_OK;
}
static int config_bool(MtMod *mod, const char *key) {
  CHECK(mod == mod_handle, "config mod identity");
  if (!strcmp(key, "enabled")) return cfg_enabled;
  if (!strcmp(key, "show_habitat")) return cfg_show_habitat;
  if (!strcmp(key, "test")) return cfg_test;
  fprintf(stderr, "unexpected bool setting %s\n", key);
  exit(1);
}
static double config_number(MtMod *mod, const char *key) {
  CHECK(mod == mod_handle, "config mod identity");
  CHECK(!strcmp(key, "seconds"), "number setting is seconds");
  return cfg_seconds;
}
static const char *config_string(MtMod *mod, const char *key) {
  CHECK(mod == mod_handle, "config mod identity");
  if (!strcmp(key, "key")) return cfg_key;
  fprintf(stderr, "unexpected key setting %s\n", key);
  exit(1);
}
static int on_config_changed(MtMod *mod, MtConfigFn fn, void *user) {
  CHECK(mod == mod_handle, "config callback mod identity");
  config_cb = fn;
  config_user = user;
  return MT_OK;
}
/* The mod writes its own settings (API 0.10): only the test switch does it, turning itself off. */
static int config_set(MtMod *mod, const char *key, const char *value) {
  CHECK(mod == mod_handle, "config_set mod identity");
  if (!strcmp(key, "test")) {
    cfg_test = !strcmp(value, "true");
    return MT_OK;
  }
  return MT_ERR_UNKNOWN;
}
static int notify(MtMod *mod, const char *text, double seconds) {
  CHECK(mod == mod_handle, "notify mod identity");
  snprintf(last_notify, sizeof last_notify, "%s", text);
  last_seconds = seconds;
  ++notify_count;
  return MT_OK;
}
static void log_line(MtMod *mod, int level, const char *line) {
  CHECK(mod == mod_handle, "log mod identity");
  if (level >= MT_LOG_ERROR) printf("DLL error: %s\n", line);
}
static uint64_t frame(void) { return frame_now; }
static int key_down(MtMod *mod, const char *key) {
  CHECK(mod == mod_handle, "key_down mod identity");
  return sim_key_down && !strcmp(key, sim_key);
}
static int pad_read(MtMod *mod, int p, MtPad *out) {
  CHECK(mod == mod_handle, "pad_read mod identity");
  if (p != 0) return MT_ERR;
  *out = sim_pad;
  return MT_OK;
}
static int pad_block(MtMod *mod, int p, const MtPad *mask) {
  CHECK(mod == mod_handle, "pad_block mod identity");
  if (p != 0) return MT_ERR;
  ++block_calls;
  memset(&last_block, 0, sizeof last_block);
  if (mask) last_block = *mask;
  return MT_OK;
}
static int draw_rect(MtMod *mod, float x, float y, float w, float h, uint32_t rgba) {
  CHECK(mod == mod_handle, "draw_rect mod identity");
  (void)x; (void)y; (void)w; (void)h; (void)rgba;
  ++draw_rect_calls;
  return MT_OK;
}
static int draw_text(MtMod *mod, float x, float y, float size, uint32_t rgba, const char *text) {
  CHECK(mod == mod_handle, "draw_text mod identity");
  (void)y; (void)rgba;
  if (ndrawn < (int)(sizeof drawn / sizeof drawn[0])) {
    drawn_x[ndrawn] = x;
    drawn_size[ndrawn] = size;
    snprintf(drawn[ndrawn++], sizeof drawn[0], "%s", text);
  }
  return MT_OK;
}
static const char *data_dir(MtMod *mod) {
  CHECK(mod == mod_handle, "data_dir mod identity");
  return data_dir_buf[0] ? data_dir_buf : NULL;
}

static int emit(const char *name, const void *data, uint32_t size) {
  int found = 0;
  for (unsigned i = 0; i < nevents; i++) if (!strcmp(events[i].name, name)) {
    MtEvent ev = {0};
    ev.name = name; ev.data = data; ev.size = size; ev.frame = frame_now;
    found = 1;
    CHECK(events[i].fn(mod_handle, &ev, events[i].user) == MT_EVENT_CONTINUE, "event continues");
  }
  CHECK(found, "event subscribed");
  return found;
}
static int emit_pointer(float x, float y, uint32_t button, uint32_t down) {
  MtPointerData p = {0};
  p.x = x; p.y = y; p.button = button; p.down = down;
  for (unsigned i = 0; i < nevents; i++) if (!strcmp(events[i].name, "PointerClick")) {
    MtEvent ev = {0};
    ev.name = "PointerClick"; ev.data = &p; ev.size = sizeof p; ev.frame = frame_now; ev.cancellable = 1;
    return events[i].fn(mod_handle, &ev, events[i].user);
  }
  CHECK(0, "PointerClick subscribed");
  return 0;
}
static void tick(void) {
  frame_now += 60;
  ndrawn = 0;
  draw_rect_calls = 0;
  emit("FrameStart", NULL, 0);
}
static void enter_area(int area) { MtAreaData a = {0}; a.area = area; a.previous = 0; emit("AreaEntered", &a, sizeof a); }
static void save_loaded(void) { MtSaveData s = {0}; emit("SaveLoaded", &s, sizeof s); }

static uint8_t *dex(void) { return mem + (save_ptr - memory_base) + 0x717e7c; }
static uint8_t *hab(void) { return mem + (save_ptr - memory_base) + 0x71667c; }
static void reset_world(void) {
  memset(mem, 0, mem_size);
  put(save_global, &save_ptr, 8);
  put(gm_global, &gm_ptr, 8);
  frame_now = 0;
  notify_count = 0;
  last_notify[0] = 0;
  cfg_enabled = 1; cfg_show_habitat = 1; cfg_test = 0; cfg_seconds = 8; fail_names = 0;
  snprintf(cfg_key, sizeof cfg_key, "F6");
  sim_key_down = 0;
  sim_key[0] = 0;
  memset(&sim_pad, 0, sizeof sim_pad);
  memset(&last_block, 0, sizeof last_block);
  block_calls = 0;
  writes = 0;
  if (nevents > 0) save_loaded(); /* a fresh world starts as if a save had just loaded */
}
static void befriended(int slot) { dex()[slot] = 3; }

/* ---- panel helpers ---- */
static void tap_key(const char *name) {
  sim_key_down = 1;
  snprintf(sim_key, sizeof sim_key, "%s", name);
  tick();
  sim_key_down = 0;
  tick();
}
static void tap_pad(uint32_t buttons) {
  sim_pad.buttons = buttons;
  tick();
  sim_pad.buttons = 0;
  tick();
}
static int drawn_exact(const char *text) {
  for (int i = 0; i < ndrawn; i++)
    if (!strcmp(drawn[i], text)) return 1;
  return 0;
}
static int drawn_has(const char *part) {
  for (int i = 0; i < ndrawn; i++)
    if (strstr(drawn[i], part)) return 1;
  return 0;
}
/* Every line drawn on the panel (with a generous 0.62 * size per character) ends inside it. */
static int text_fits_panel(void) {
  for (int i = 0; i < ndrawn; i++) {
    float w = (float)strlen(drawn[i]) * drawn_size[i] * 0.62f;
    if (drawn_x[i] < PANEL_X || drawn_x[i] + w > PANEL_X + PANEL_W - 24) return 0;
  }
  return 1;
}
static void wipe_list(const char *key) {
  tap_key(key);                             /* panel starts closed: opens it */
  CHECK(drawn_has("Habitat Alerts"), "panel opens for wiping");
  tap_pad(MT_PAD_Y);
  tap_pad(MT_PAD_B);
}
static void reinit(void) {
  CHECK(mod_init_fn(&host, mod_handle) == MT_OK, "DLL re-initializes");
}

/* 13. Flood -> short alert + full panel; 14. navigation/clearing; 15. befriended auto-clear;
 * 16. dedupe + pointer; 17. custom key / L+R; 18. persistence across a restart. */
static void run_panel_tests(void) {
  /* ---- 13. Many habitats at once (area load): one short alert, every row on the panel ---- */
  reset_world();
  enter_area(1);                            /* Withered Wasteland */
  tick();
  wipe_list("F6");                          /* start from an empty list */
  int built_hab[3] = {169, 33, 3};
  uint16_t seen[64];
  int nseen = 0;
  for (int k = 0; k < 3; k++) {
    int h = built_hab[k];
    hab()[h * 12] = 2;
    unsigned first = HAB_SPECIES_FIRST[h], cnt = HAB_SPECIES_COUNT[h];
    for (unsigned i = 0; i < cnt; i++) {
      uint16_t slot = HAB_SPECIES_SLOTS[first + i];
      int dup = 0;
      for (int s = 0; s < nseen; s++) if (seen[s] == slot) dup = 1;
      if (!dup) seen[nseen++] = slot;
    }
  }
  CHECK(nseen <= 14, "fixture: the flood fits on the visible panel rows");
  tick();
  char want[200];
  snprintf(want, sizeof want, "%d Pokemon appeared in Withered Wasteland", nseen);
  CHECK(notify_count == 1, "a flood of habitats alerts once");
  CHECK(strstr(last_notify, want) != NULL, "names the count and the area");
  CHECK(strstr(last_notify, "press F6") != NULL, "points at the panel key");
  CHECK(strlen(last_notify) < 140, "the flood alert stays short");
  tap_key("F6");                            /* open the panel */
  CHECK(drawn_has("Habitat Alerts"), "panel opens on the hotkey");
  CHECK(drawn_exact("Each row is a Pokemon a built habitat brought, with its area and habitat."),
        "subtitle line 1 is the full first half");
  CHECK(drawn_exact("Rows clear themselves once befriended; test rows stay until cleared."),
        "subtitle line 2 is the full second half");
  CHECK(text_fits_panel(), "every panel line stays inside the panel");
  CHECK(drawn_has("Spinarak") && drawn_has("Ariados") && drawn_has("Grubbin"), "panel lists habitat 33's Pokemon");
  CHECK(drawn_has("Paras") && drawn_has("Parasect"), "panel lists habitat 169's Pokemon");
  CHECK(drawn_has("Bulbasaur"), "panel lists habitat 3's Pokemon");
  CHECK(drawn_has("Withered Wasteland"), "panel shows the area");
  CHECK(drawn_has("yellow tall grass") && drawn_has("elevated flower bed"), "panel shows the habitat names");
  CHECK(block_calls > 0 && last_block.buttons != 0, "panel blocks game input while open");
  tap_pad(MT_PAD_B);                        /* close */
  CHECK(ndrawn == 0, "closed panel draws nothing");
  CHECK(block_calls > 0 && last_block.buttons == 0, "closing the panel lets go of input");
  CHECK(writes == 0, "still never writes game memory");

  /* ---- 14. Panel navigation: down selects the next row, X clears only that row ---- */
  tap_key("F6");
  snprintf(want, sizeof want, "Habitat Alerts  -  %d waiting to be befriended", nseen);
  CHECK(drawn_exact(want), "header counts every waiting Pokemon");
  tap_pad(MT_PAD_DOWN);                     /* selection starts on row 0 -> row 1 */
  tap_pad(MT_PAD_X);                        /* clear row 1 */
  snprintf(want, sizeof want, "Habitat Alerts  -  %d waiting to be befriended", nseen - 1);
  CHECK(drawn_exact(want), "X clears exactly the selected row");
  tap_pad(MT_PAD_Y);                        /* clear all */
  CHECK(drawn_has("No unfriended Pokemon are waiting."), "Y clears every row");
  tap_pad(MT_PAD_B);

  /* ---- 15. A row clears itself when its Pokemon is befriended ---- */
  reset_world();
  enter_area(3);
  tick();                                   /* list is empty from 14 */
  hab()[169 * 12] = 2;                      /* Paras, Parasect */
  tick();
  CHECK(notify_count == 1, "two-Pokemon habitat alerts");
  tap_key("F6");
  CHECK(drawn_has("Paras") && drawn_has("Parasect"), "both rows are listed");
  befriended(31);                           /* Paras befriended */
  tick();
  CHECK(drawn_exact("Habitat Alerts  -  1 waiting to be befriended"), "befriending one Pokemon removes just its row");
  CHECK(drawn_has("Parasect"), "the unfriended one stays");
  befriended(32);                           /* Parasect too */
  tick();
  CHECK(drawn_has("No unfriended Pokemon are waiting."), "befriending the last one empties the list");
  tap_pad(MT_PAD_B);

  /* ---- 16. Same habitat again does not duplicate rows; pointer click clears a row and outside closes ---- */
  reset_world();
  enter_area(3);
  tick();
  hab()[169 * 12] = 2;
  tick();
  hab()[169 * 12] = 0;
  tick();
  hab()[169 * 12] = 2;
  tick();
  tick();                                   /* settled back to the snapshot: no second alert */
  CHECK(notify_count == 1, "the same habitat back after a drop is not alerted twice");
  tap_key("F6");
  CHECK(drawn_exact("Habitat Alerts  -  2 waiting to be befriended"), "no duplicate rows");
  CHECK(emit_pointer(PANEL_X + PANEL_W - 60, ROW_TOP + 20, MT_POINTER_LEFT, 1) == MT_CANCEL, "panel takes the click");
  tick();
  CHECK(drawn_exact("Habitat Alerts  -  1 waiting to be befriended"), "[clear] click removes that row");
  CHECK(emit_pointer(400, ROW_TOP + 20, MT_POINTER_LEFT, 1) == MT_CANCEL, "row click taken");
  tick();
  CHECK(drawn_exact("Habitat Alerts  -  1 waiting to be befriended"), "clicking a row body selects, does not clear");
  CHECK(emit_pointer(20, 20, MT_POINTER_LEFT, 1) == MT_CANCEL, "outside click taken");
  tick();
  CHECK(ndrawn == 0, "clicking outside the panel closes it");

  /* ---- 17. Custom key and controller L+R toggle ---- */
  reset_world();
  enter_area(3);
  tick();
  wipe_list("F6");                          /* drop the row left from 16 */
  snprintf(cfg_key, sizeof cfg_key, "F9");
  tap_key("F6");
  CHECK(ndrawn == 0, "old key does not open once the setting is changed");
  tap_key("F9");
  CHECK(drawn_has("Habitat Alerts"), "the configured key opens the panel");
  tap_pad(MT_PAD_L | MT_PAD_R);
  CHECK(ndrawn == 0, "L+R closes the panel");
  tap_pad(MT_PAD_L | MT_PAD_R);
  CHECK(drawn_has("Habitat Alerts"), "L+R opens it too");
  tap_pad(MT_PAD_L | MT_PAD_R);
  snprintf(cfg_key, sizeof cfg_key, "F6");

  /* ---- 18. The waiting list is saved in the mod's data folder and survives a restart ---- */
  _mkdir("build/persist-test");
  snprintf(data_dir_buf, sizeof data_dir_buf, "build/persist-test");
  remove("build/persist-test/pending.txt");
  reset_world();
  enter_area(3);
  tick();
  hab()[169 * 12] = 2;                      /* Paras, Parasect */
  tick();
  FILE *f = fopen("build/persist-test/pending.txt", "r");
  CHECK(f != NULL, "waiting list file written");
  char buf[512];
  size_t n = fread(buf, 1, sizeof buf - 1, f);
  buf[n] = 0;
  fclose(f);
  CHECK(strstr(buf, "31 169 3") && strstr(buf, "32 169 3"), "file holds each Pokemon with habitat and area");

  reinit();                                 /* simulated restart: list reloads from disk */
  notify_count = 0;
  enter_area(3);
  tick();
  CHECK(notify_count == 0, "restart with the saved list is silent");
  tap_key("F6");
  CHECK(drawn_exact("Habitat Alerts  -  2 waiting to be befriended"), "waiting list reloaded after restart");
  CHECK(drawn_has("Paras") && drawn_has("Parasect"), "reloaded rows show names");
  CHECK(drawn_has("Rocky Ridges") && drawn_has("elevated flower bed"), "reloaded rows keep area and habitat");
  befriended(31);
  tick();
  CHECK(drawn_exact("Habitat Alerts  -  1 waiting to be befriended"), "befriending removes the reloaded row");
  f = fopen("build/persist-test/pending.txt", "r");
  CHECK(f != NULL, "file still written");
  n = fread(buf, 1, sizeof buf - 1, f);
  buf[n] = 0;
  fclose(f);
  CHECK(!strstr(buf, "31 169") && strstr(buf, "32 169"), "befriended Pokemon removed from the file");
  tap_pad(MT_PAD_Y);
  f = fopen("build/persist-test/pending.txt", "r");
  CHECK(f != NULL, "empty list file written");
  n = fread(buf, 1, sizeof buf - 1, f);
  buf[n] = 0;
  fclose(f);
  CHECK(!strstr(buf, "169"), "clear all empties the file");
  tap_pad(MT_PAD_B);

  /* 18b. A test row is saved with its keep flag and survives a restart even when its
   * Pokemon is already befriended. */
  _mkdir("build/persist-test");
  remove("build/persist-test/pending.txt");
  snprintf(data_dir_buf, sizeof data_dir_buf, "build/persist-test");
  reset_world();
  enter_area(3);
  befriended(1);                            /* Bulbasaur already befriended */
  tick();
  cfg_test = 1;
  config_cb(mod_handle, "test", config_user);
  tick();
  f = fopen("build/persist-test/pending.txt", "r");
  CHECK(f != NULL, "test row written to the list file");
  n = fread(buf, 1, sizeof buf - 1, f);
  buf[n] = 0;
  fclose(f);
  CHECK(strstr(buf, "1 3 3 1"), "file marks the test row as kept");
  reinit();
  notify_count = 0;
  enter_area(3);
  tick();
  tick();
  tap_key("F6");
  CHECK(drawn_exact("Habitat Alerts  -  1 waiting to be befriended"), "kept test row reloads after restart");
  CHECK(drawn_has("Bulbasaur"), "reloaded kept row is still shown though befriended");
  tap_pad(MT_PAD_B);
  data_dir_buf[0] = 0;

  /* 19. A habitat with a long name is cut with "..." in its column instead of running into
   * [clear] or off the panel. */
  reset_world();
  enter_area(3);
  tick();
  wipe_list("F6");
  hab()[144 * 12] = 2;                      /* "pointy tree-shaded rocky tall grass" (35 chars) */
  tick();
  CHECK(notify_count == 1, "long-named habitat alerts");
  tap_key("F6");
  CHECK(drawn_exact("pointy tree-shaded rock..."), "long habitat name is cut with an ellipsis in its column");
  CHECK(!drawn_exact("pointy tree-shaded rocky tall grass"), "long habitat name is not drawn at full width");
  CHECK(drawn_exact("[clear]"), "the clear box is still drawn beside a long habitat name");
  CHECK(text_fits_panel(), "long habitat name still fits the panel");
  tap_pad(MT_PAD_Y);
  tap_pad(MT_PAD_B);
}

static void run_all(void) {
  /* 1. Baseline: existing built habitats do not alert; then a built habitat does. */
  reset_world();
  enter_area(3);
  befriended(31); befriended(32);           /* Paras, Parasect */
  hab()[169 * 12] = 3;                      /* already built before the mod watched */
  hab()[5 * 12] = 3;                        /* another old habitat */
  tick();
  CHECK(notify_count == 0, "baseline is silent");
  hab()[1 * 12] = 1;                        /* habitat 1 discovered only: not an appearance yet */
  tick();
  CHECK(notify_count == 0, "discovered (bit 0) alone does not alert");
  hab()[33 * 12] = 3;                       /* Spinarak / Ariados / Grubbin, none befriended */
  tick();
  CHECK(notify_count == 1, "newly built habitat alerts once");
  CHECK(strstr(last_notify, "Spinarak") && strstr(last_notify, "Ariados") && strstr(last_notify, "Grubbin"),
        "lists the habitat's unfriended Pokemon");
  CHECK(strstr(last_notify, "Rocky Ridges"), "names the area");
  CHECK(strstr(last_notify, "yellow tall grass"), "includes the habitat name by default");
  CHECK(strstr(last_notify, "Not befriended yet"), "says it is not befriended yet");
  CHECK(last_seconds == 8, "uses the seconds setting");
  tick();
  CHECK(notify_count == 1, "does not alert again for the same habitat");
  CHECK(writes == 0, "the mod never writes game memory");

  /* 2. Habitat where only one Pokemon is still unfriended. */
  reset_world();
  enter_area(1);
  tick();
  befriended(31);                           /* Paras befriended, Parasect not */
  hab()[169 * 12] = 2;
  tick();
  CHECK(notify_count == 1 && !strstr(last_notify, "Paras /") && strstr(last_notify, "Parasect appeared in Withered Wasteland"),
        "only the unfriended one is named; area is Withered Wasteland");

  /* 3. All Pokemon of the habitat befriended -> silence. */
  reset_world();
  enter_area(3);
  tick();
  befriended(31); befriended(32);
  hab()[169 * 12] = 2;
  tick();
  CHECK(notify_count == 0, "no alert when every Pokemon of the habitat is befriended");

  /* 4. A Pokedex slot that changes in the same poll is preferred as the one that appeared. */
  reset_world();
  enter_area(3);
  tick();
  befriended(4); befriended(6); befriended(7); befriended(28); befriended(55); /* tall grass minus Bulbasaur */
  dex()[1] = 8;                             /* Bulbasaur becomes seen in this same poll */
  hab()[3 * 12] = 2;
  tick();
  CHECK(notify_count == 1 && !strncmp(last_notify, "Bulbasaur appeared in Rocky Ridges", 34),
        "the Pokedex change picks the Pokemon that just appeared");

  /* 5. Area names: Palette Town (12), unknown stage. */
  reset_world();
  enter_area(12);
  tick();
  hab()[169 * 12] = 2;
  tick();
  CHECK(notify_count == 1 && strstr(last_notify, "Palette Town"), "Palette Town area name");
  reset_world();
  enter_area(30);
  tick();
  hab()[169 * 12] = 2;
  tick();
  CHECK(notify_count == 1 && strstr(last_notify, "Area 30"), "unknown stage falls back to Area N");

  /* 6. Habitat name off, seconds clamped. */
  reset_world();
  enter_area(3);
  cfg_show_habitat = 0; cfg_seconds = 99;
  tick();
  hab()[169 * 12] = 2;
  tick();
  CHECK(notify_count == 1 && !strstr(last_notify, "elevated flower bed") &&
        !strcmp(last_notify, "Paras / Parasect appeared in Rocky Ridges! Not befriended yet."),
        "show_habitat=false gives the short sentence");
  CHECK(last_seconds == 30, "seconds are clamped to 30");

  /* 7. More than three candidates become a short count alert naming the panel key. */
  reset_world();
  enter_area(3);
  tick();
  hab()[1 * 12] = 2;                        /* 6 candidates */
  tick();
  CHECK(notify_count == 1 && strstr(last_notify, "6 Pokemon appeared in Rocky Ridges") &&
        strstr(last_notify, "press F6") && strlen(last_notify) < 140,
        "long candidate lists become a short count alert");

  /* 8. Name getter unavailable -> fallback English names still alert. */
  reset_world();
  enter_area(3);
  fail_names = 1;
  tick();
  hab()[169 * 12] = 2;
  tick();
  CHECK(notify_count == 1 && strstr(last_notify, "Paras / Parasect appeared in Rocky Ridges"), "fallback names");

  /* 9. Off switch: nothing while off, and nothing for builds made while off. */
  reset_world();
  enter_area(3);
  tick();
  cfg_enabled = 0;
  hab()[169 * 12] = 2;
  tick();
  CHECK(notify_count == 0, "switched off shows nothing");
  cfg_enabled = 1;
  tick();
  CHECK(notify_count == 0, "builds made while switched off are not alerted when turned on");

  /* 10. Test switch (the game's Settings > Mods tab has no action buttons): turning it On
   * fires the test alert once and the mod turns the switch back Off by itself. */
  reset_world();
  enter_area(3);
  tick();
  CHECK(config_cb != NULL, "config callback registered");
  cfg_test = 0;
  config_cb(mod_handle, "test", config_user);
  tick();
  CHECK(notify_count == 0, "the test switch Off does nothing");
  cfg_test = 1; /* the player picks On in Settings > Mods */
  config_cb(mod_handle, "test", config_user);
  tick();
  CHECK(notify_count == 1 && !strncmp(last_notify, "Test alert: Bulbasaur appeared in Rocky Ridges", 46),
        "turning the test switch On shows a sample alert");
  CHECK(cfg_test == 0, "the test switch turns itself back Off");
  tick();
  tick();
  CHECK(notify_count == 1, "the test switch does not fire again by itself");
  cfg_test = 1; /* On again without the callback: the frame check still sees it */
  tick();
  tick();
  CHECK(notify_count == 2 && cfg_test == 0, "a test switch left On is picked up and turned back Off");
  tap_key("F6");
  CHECK(drawn_has("Bulbasaur"), "the test switch adds Bulbasaur to the list");
  tap_pad(MT_PAD_B);

  /* 10b. Test row stays when Bulbasaur is already befriended (the usual save): it must be
   * visible on the panel so it can be shown/screenshotted, and only clear by hand. */
  reset_world();
  enter_area(3);
  befriended(1);                            /* Bulbasaur already befriended in this save */
  tick();
  wipe_list("F6");                          /* start from an empty list */
  cfg_test = 1;
  config_cb(mod_handle, "test", config_user);
  tick();
  CHECK(notify_count == 1 && cfg_test == 0, "test switch fires and resets with Bulbasaur befriended");
  tick();
  tick();                                   /* more polls: the befriended prune must not drop the test row */
  tap_key("F6");
  CHECK(drawn_exact("Habitat Alerts  -  1 waiting to be befriended"), "the test row counts as waiting");
  CHECK(drawn_has("Bulbasaur") && drawn_has("tall grass"), "the test row stays on the panel even if Bulbasaur is befriended");
  CHECK(!drawn_has("No unfriended Pokemon are waiting."), "the panel is not empty after a test alert");
  tap_pad(MT_PAD_X);
  CHECK(drawn_has("No unfriended Pokemon are waiting."), "X clears the kept test row by hand");
  tap_pad(MT_PAD_B);

  /* 11. Save reload resets the baseline silently. */
  reset_world();
  enter_area(3);
  tick();
  hab()[169 * 12] = 2;
  save_loaded();
  tick();
  CHECK(notify_count == 0, "reload takes a new baseline without alerts");

  /* 12. No save loaded yet: safe and silent. */
  reset_world();
  put(save_global, &(uint64_t){0}, 8);
  enter_area(3);
  tick();
  CHECK(notify_count == 0, "null save pointer is harmless");

  /* 12a. Area load: the game clears the save in memory and fills it again a few seconds later.
   * Old built habitats must not be re-alerted and the rows from before stay as they are. */
  reset_world();
  enter_area(1);
  tick();
  wipe_list("F6");
  hab()[169 * 12] = 2;                      /* Paras / Parasect built in Withered Wasteland */
  tick();
  CHECK(notify_count == 1, "the build before the trip alerts once");
  uint8_t hab_bak[512 * 12], dex_bak[1024];
  memcpy(hab_bak, hab(), sizeof hab_bak);
  memcpy(dex_bak, dex(), sizeof dex_bak);
  enter_area(3);                            /* trip to Rocky Ridges: save cleared, then filled */
  memset(hab(), 0, sizeof hab_bak);
  memset(dex(), 0, sizeof dex_bak);
  tick();
  tick();
  CHECK(notify_count == 1, "the cleared save while moving areas does not alert");
  tap_key("F6");
  CHECK(drawn_exact("Habitat Alerts  -  2 waiting to be befriended"), "waiting rows are kept while the save is cleared");
  tap_pad(MT_PAD_B);
  memcpy(hab(), hab_bak, sizeof hab_bak);
  memcpy(dex(), dex_bak, sizeof dex_bak);
  tick();                                   /* save is back: held, first look */
  tick();                                   /* settled: compared with the snapshot from before the trip */
  CHECK(notify_count == 1, "old built habitats are not re-alerted after the load");
  tap_key("F6");
  CHECK(drawn_exact("Habitat Alerts  -  2 waiting to be befriended"), "no rows are added by the load");
  tap_pad(MT_PAD_B);
  hab()[3 * 12] = 2;                        /* a real new build now */
  tick();
  CHECK(notify_count == 2, "a real build after the area load still alerts");
  CHECK(strstr(last_notify, "Rocky Ridges") != NULL, "the alert names the area after the load");

  /* 12b. A habitat built while the save is being filled again is compared with the pre-load snapshot. */
  reset_world();
  enter_area(1);
  tick();
  wipe_list("F6");
  hab()[169 * 12] = 2;
  tick();
  CHECK(notify_count == 1, "pre-load build alerts");
  memcpy(hab_bak, hab(), sizeof hab_bak);
  memcpy(dex_bak, dex(), sizeof dex_bak);
  enter_area(3);
  memset(hab(), 0, sizeof hab_bak);
  memset(dex(), 0, sizeof dex_bak);
  tick();                                   /* cleared */
  CHECK(notify_count == 1, "cleared save is held");
  memcpy(hab(), hab_bak, sizeof hab_bak);
  memcpy(dex(), dex_bak, sizeof dex_bak);
  hab()[33 * 12] = 2;                       /* newly built while the save settles */
  tick();
  tick();
  CHECK(notify_count == 2, "a habitat built while the load settles is still reported once");
  CHECK(strstr(last_notify, "yellow tall grass") != NULL, "the settled alert names the newly built habitat");
  CHECK(strstr(last_notify, "Rocky Ridges") != NULL, "the settled alert names the area");

  /* 12c. Repeated area loads neither duplicate rows nor lose a befriended prune. */
  reset_world();
  enter_area(1);
  tick();
  wipe_list("F6");
  befriended(31);                           /* Paras befriended, Parasect not */
  hab()[169 * 12] = 2;
  tick();
  CHECK(notify_count == 1, "one row before the trips");
  CHECK(notify_count == 1 && strstr(last_notify, "Parasect") != NULL && !strstr(last_notify, "Paras /"),
        "only the unfriended one was listed");
  memcpy(hab_bak, hab(), sizeof hab_bak);
  memcpy(dex_bak, dex(), sizeof dex_bak);
  for (int k = 0; k < 3; k++) {
    memset(hab(), 0, sizeof hab_bak);
    memset(dex(), 0, sizeof dex_bak);
    tick();
    memcpy(hab(), hab_bak, sizeof hab_bak);
    memcpy(dex(), dex_bak, sizeof dex_bak);
    tick();
    tick();
  }
  CHECK(notify_count == 1, "repeated area loads are silent");
  tap_key("F6");
  CHECK(drawn_exact("Habitat Alerts  -  1 waiting to be befriended"), "repeated area loads do not duplicate rows");
  tap_pad(MT_PAD_B);

  run_panel_tests();
}

int main(int argc, char **argv) {
  if (argc != 2) { fprintf(stderr, "Usage: test_host path/to/mod.dll\n"); return 2; }
  mem = (unsigned char *)calloc(1, mem_size);
  CHECK(mem != NULL, "fixture memory");
  HMODULE dll = LoadLibraryA(argv[1]);
  CHECK(dll != NULL, "DLL loads");
  const uint32_t *api = (const uint32_t *)(uintptr_t)GetProcAddress(dll, "modtopia_api_version");
  CHECK(api != NULL && *api == MT_API_VERSION, "DLL SDK version matches host");
  mod_init_fn = (MtModInitFn)(uintptr_t)GetProcAddress(dll, "mod_init");
  CHECK(mod_init_fn != NULL, "DLL exports mod_init");

  memset(&host, 0, sizeof host);
  host.size = sizeof host;
  host.api_version = MT_API_VERSION;
  host.host_name = "Native ABI test";
  host.game_version = "3.0.0";
  host.log = log_line;
  host.mem_read = mem_read;
  host.mem_write = mem_write;
  host.module_base = module_base;
  host.resolve = resolve;
  host.call_guest = call_guest;
  host.subscribe = subscribe;
  host.config_bool = config_bool;
  host.config_number = config_number;
  host.config_string = config_string;
  host.on_config_changed = on_config_changed;
  host.config_set = config_set;
  host.frame = frame;
  host.notify = notify;
  host.data_dir = data_dir;
  host.key_down = key_down;
  host.pad_read = pad_read;
  host.pad_block = pad_block;
  host.draw_rect = draw_rect;
  host.draw_text = draw_text;

  reset_world();
  CHECK(mod_init_fn(&host, mod_handle) == MT_OK, "DLL initializes");
  CHECK(nevents == 4, "FrameStart, AreaEntered, SaveLoaded and PointerClick subscribed");
  run_all();
  printf("PASS: %u checks using the actual DLL\n", checks);
  FreeLibrary(dll);
  return 0;
}
