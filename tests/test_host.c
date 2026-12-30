/* Native ABI tests for Habitat Alerts: loads the built mod.dll and emulates the Modtopia host. */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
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
static int cfg_enabled = 1, cfg_show_habitat = 1;
static double cfg_seconds = 8;
static int fail_names;
static int notify_count;
static char last_notify[1400];
static double last_seconds;
static int writes;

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
  fprintf(stderr, "unexpected bool setting %s\n", key);
  exit(1);
}
static double config_number(MtMod *mod, const char *key) {
  CHECK(mod == mod_handle, "config mod identity");
  CHECK(!strcmp(key, "seconds"), "number setting is seconds");
  return cfg_seconds;
}
static int on_config_changed(MtMod *mod, MtConfigFn fn, void *user) {
  CHECK(mod == mod_handle, "config callback mod identity");
  config_cb = fn;
  config_user = user;
  return MT_OK;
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
  if (level >= MT_LOG_WARN) printf("DLL %s: %s\n", level == MT_LOG_ERROR ? "error" : "warn", line);
}
static uint64_t frame(void) { return frame_now; }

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
static void tick(void) { frame_now += 60; emit("FrameStart", NULL, 0); }
static void enter_area(int area) { MtAreaData a = {0}; a.area = area; a.previous = 0; emit("AreaEntered", &a, sizeof a); }
static void save_loaded(void) { MtSaveData s = {0}; emit("SaveLoaded", &s, sizeof s); }

static uint8_t *dex(void) { return mem + (save_ptr - memory_base) + 0x717e7c; }
static uint8_t *hab(void) { return mem + (save_ptr - memory_base) + 0x71667c; }
static void reset_world(void) {
  memset(mem, 0, mem_size);
  put(save_global, &save_ptr, 8);
  put(gm_global, &gm_ptr, 8);
  writes = 0;
  frame_now = 0;
  notify_count = 0;
  last_notify[0] = 0;
  cfg_enabled = 1; cfg_show_habitat = 1; cfg_seconds = 8; fail_names = 0;
  writes = 0;
}
static void befriended(int slot) { dex()[slot] = 3; }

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

  /* 7. More than three candidates show three names and a count. */
  reset_world();
  enter_area(3);
  tick();
  hab()[1 * 12] = 2;                        /* 6 candidates */
  tick();
  CHECK(notify_count == 1 && strstr(last_notify, " +3 more") && strstr(last_notify, "Bellsprout / Scyther / Pinsir"),
        "long candidate lists are shortened");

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

  /* 10. Test button via config callback on the menu thread. */
  reset_world();
  enter_area(3);
  tick();
  CHECK(config_cb != NULL, "config callback registered");
  config_cb(mod_handle, "test", config_user);
  tick();
  CHECK(notify_count == 1 && !strncmp(last_notify, "Test alert: Bulbasaur appeared in Rocky Ridges", 46),
        "test action shows a sample alert");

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
}

int main(int argc, char **argv) {
  if (argc != 2) { fprintf(stderr, "Usage: test_host path/to/mod.dll\n"); return 2; }
  mem = (unsigned char *)calloc(1, mem_size);
  CHECK(mem != NULL, "fixture memory");
  HMODULE dll = LoadLibraryA(argv[1]);
  CHECK(dll != NULL, "DLL loads");
  const uint32_t *api = (const uint32_t *)(uintptr_t)GetProcAddress(dll, "modtopia_api_version");
  CHECK(api != NULL && *api == MT_API_VERSION, "DLL SDK version matches host");
  MtModInitFn init = (MtModInitFn)(uintptr_t)GetProcAddress(dll, "mod_init");
  CHECK(init != NULL, "DLL exports mod_init");

  MtHost host;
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
  host.on_config_changed = on_config_changed;
  host.frame = frame;
  host.notify = notify;

  reset_world();
  CHECK(init(&host, mod_handle) == MT_OK, "DLL initializes");
  CHECK(nevents == 3, "FrameStart, AreaEntered and SaveLoaded subscribed");
  run_all();
  printf("PASS: %u checks using the actual DLL\n", checks);
  FreeLibrary(dll);
  return 0;
}
