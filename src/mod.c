/* Habitat Alerts - a Modtopia mod for Pokemon Pokopia 3.0.0 (Recompia).
 *
 * Watches the Habitat Dex records in the save the game keeps in memory. When a habitat's
 * "built" bit turns on (the new-habitat scene played and a Pokemon appeared there), the mod
 * lists the Pokemon that can come to that habitat and have not been befriended yet, and
 * shows an alert naming them and the area (stage) the player is in.
 *
 * It only reads memory (mem_read) and calls the game's own read-only name getter
 * (Creature::GetCreatureName) so names show in the game's language. It writes nothing to
 * the game or the save, and declares no hook points, so installing it needs no rebuild.
 */
#include <modtopia/modtopia.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "tables.h"

MT_DECLARE_MOD()

/* Save layout for game 3.0.0, relative to the pointer resolved through Modtopia's "SaveRoot"
 * (main+0x36e3e78): Pokedex bytes (1 per slot: bits 0+1 = befriended, bit 3 = seen) and
 * Habitat Dex records (12 bytes each: byte 0 bit 0 = discovered, bit 1 = built/scene shown). */
enum { OFF_DEX = 0x717e7c, OFF_HAB = 0x71667c };
enum { HAB_COUNT = 512, HAB_SIZE = 12, DEX_COUNT = 1024, POLL_FRAMES = 30, MAX_CANDS = 16 };

static const MtHost *H;

static uint64_t save_base;
static uint8_t hab_buf[HAB_COUNT * HAB_SIZE];
static uint8_t prev_hab[HAB_COUNT];
static uint8_t prev_dex[DEX_COUNT];
static atomic_int test_flag;
static int have_baseline;
static uint64_t last_poll;
static int cur_area;

static int rd(uint64_t addr, void *out, size_t n) {
  return addr && H->mem_read(addr, out, n) == MT_OK;
}

/* ---------------------------------------------------------------- names */

static void species_name(MtMod *mod, uint16_t slot, char *out, size_t n) {
  out[0] = 0;
  if (slot == 0 || slot >= DEX_COUNT) {
    snprintf(out, n, "Pokemon #%u", (unsigned)slot);
    return;
  }
  uint16_t name_id = DEX_NAME_ID[slot];
  if (name_id) {
    uint64_t fn = H->resolve(mod, "Creature::GetCreatureName");
    if (fn) {
      MtCall call;
      memset(&call, 0, sizeof call);
      call.x[0] = name_id;
      if (H->call_guest(fn, &call) == MT_OK && call.x[0]) {
        char tmp[48];
        memset(tmp, 0, sizeof tmp);
        if (rd(call.x[0], tmp, sizeof tmp - 1) && tmp[0]) {
          snprintf(out, n, "%s", tmp);
          return;
        }
      }
    }
  }
  if (DEX_EN[slot] && DEX_EN[slot][0]) snprintf(out, n, "%s", DEX_EN[slot]);
  else snprintf(out, n, "Pokemon #%u", (unsigned)slot);
}

static void area_text(int stage, char *out, size_t n) {
  if (stage > 0 && stage < 32 && AREA_NAME[stage] && AREA_NAME[stage][0])
    snprintf(out, n, "%s", AREA_NAME[stage]);
  else
    snprintf(out, n, "Area %d", stage);
}

static size_t append(char *buf, size_t cap, size_t len, const char *s) {
  if (len >= cap) return len;
  size_t k = strlen(s);
  if (k > cap - 1 - len) k = cap - 1 - len;
  memcpy(buf + len, s, k);
  len += k;
  buf[len] = 0;
  return len;
}

/* ---------------------------------------------------------------- one alert */

static int is_befriended(uint8_t v) { return (v & 3) == 3; }

/* Append the alert for one newly built habitat to buf. Returns 1 when text was added. */
static int habitat_alert(MtMod *mod, int hab, const uint8_t *before_dex, const uint8_t *now_dex,
                         char *buf, size_t cap, size_t *len) {
  char area[64], line[460], habpart[128];
  area_text(cur_area, area, sizeof area);
  int show_hab = H->config_bool(mod, "show_habitat");
  const char *hab_nm =
      (hab > 0 && hab < HAB_COUNT && HAB_EN[hab] && HAB_EN[hab][0]) ? HAB_EN[hab] : NULL;
  habpart[0] = 0;
  if (show_hab && hab_nm) snprintf(habpart, sizeof habpart, " (%s)", hab_nm);

  uint16_t cands[MAX_CANDS], changed[MAX_CANDS];
  int nc = 0, nch = 0, total = 0;
  if (hab > 0 && hab < HAB_COUNT) {
    unsigned first = HAB_SPECIES_FIRST[hab], count = HAB_SPECIES_COUNT[hab];
    total = (int)count;
    for (unsigned i = 0; i < count && nc < MAX_CANDS; i++) {
      uint16_t slot = HAB_SPECIES_SLOTS[first + i];
      if (slot == 0 || slot >= DEX_COUNT) continue;
      if (is_befriended(now_dex[slot])) continue;
      cands[nc++] = slot;
      if (before_dex && before_dex[slot] != now_dex[slot] && nch < MAX_CANDS) changed[nch++] = slot;
    }
  }
  if (total > 0 && nc == 0) return 0; /* every Pokemon of this habitat is already befriended */

  /* If a Pokedex slot changed in the same poll, it is the one that just appeared; use those. */
  const uint16_t *pick = nch ? changed : cands;
  int npick = nch ? nch : nc;

  if (npick > 0) {
    char names[240];
    size_t nl = 0;
    names[0] = 0;
    int shown = npick > 3 ? 3 : npick;
    for (int i = 0; i < shown; i++) {
      char nm[48];
      species_name(mod, pick[i], nm, sizeof nm);
      if (i) nl = append(names, sizeof names, nl, " / ");
      nl = append(names, sizeof names, nl, nm);
    }
    if (npick > shown) {
      char more[32];
      snprintf(more, sizeof more, " +%d more", npick - shown);
      nl = append(names, sizeof names, nl, more);
    }
    snprintf(line, sizeof line, "%s appeared in %s%s! Not befriended yet.", names, area, habpart);
  } else if (hab_nm) {
    snprintf(line, sizeof line, "New habitat %s built in %s!", hab_nm, area);
  } else {
    snprintf(line, sizeof line, "New habitat #%d built in %s!", hab, area);
  }
  if (*len) *len = append(buf, cap, *len, "  ");
  *len = append(buf, cap, *len, line);
  return 1;
}

/* ---------------------------------------------------------------- polling */

static void show(MtMod *mod, const char *text) {
  if (!text || !text[0]) return;
  double secs = H->config_number(mod, "seconds");
  if (secs < 2) secs = 2;
  if (secs > 30) secs = 30;
  if (MT_HOST_HAS(H, notify) && H->notify) H->notify(mod, text, secs);
  mt_logf(H, mod, MT_LOG_INFO, "alert: %s", text);
}

static void poll(MtMod *mod) {
  if (!H->config_bool(mod, "enabled")) {
    have_baseline = 0; /* do not alert for changes made while switched off */
    return;
  }
  uint64_t addr = H->resolve(mod, "SaveRoot");
  if (!addr) addr = H->module_base("main") + 0x36e3e78;
  uint64_t base = 0;
  if (!rd(addr, &base, sizeof base) || !base) {
    have_baseline = 0;
    return;
  }
  if (base != save_base) {
    save_base = base;
    have_baseline = 0;
  }
  uint8_t dex[DEX_COUNT];
  if (!rd(save_base + OFF_HAB, hab_buf, sizeof hab_buf) ||
      !rd(save_base + OFF_DEX, dex, sizeof dex)) {
    have_baseline = 0;
    return;
  }
  if (cur_area <= 0) return; /* the world is not up yet */

  if (!have_baseline) {
    memcpy(prev_dex, dex, sizeof dex);
    for (int h = 0; h < HAB_COUNT; h++) prev_hab[h] = hab_buf[h * HAB_SIZE];
    have_baseline = 1;
    int built = 0;
    for (int h = 1; h < HAB_COUNT; h++)
      if (hab_buf[h * HAB_SIZE] & 2) built++;
    mt_logf(H, mod, MT_LOG_INFO, "watching the save: %d habitats built, in area %d", built, cur_area);
    return;
  }

  char msg[1200];
  size_t len = 0;
  msg[0] = 0;
  int any = 0;
  for (int h = 1; h < HAB_COUNT; h++) {
    uint8_t before = prev_hab[h], after = hab_buf[h * HAB_SIZE];
    if (!(before & 2) && (after & 2)) {
      any |= habitat_alert(mod, h, prev_dex, dex, msg, sizeof msg, &len);
    }
  }
  memcpy(prev_dex, dex, sizeof dex);
  for (int h = 0; h < HAB_COUNT; h++) prev_hab[h] = hab_buf[h * HAB_SIZE];
  if (any) show(mod, msg);
}

/* ---------------------------------------------------------------- events */

static int on_area(MtMod *mod, const MtEvent *ev, void *user) {
  (void)mod;
  (void)user;
  const MtAreaData *a = (const MtAreaData *)ev->data;
  cur_area = a ? a->area : 0;
  last_poll = 0; /* look at the save on the first frame in the new area */
  return MT_EVENT_CONTINUE;
}

static int on_save_loaded(MtMod *mod, const MtEvent *ev, void *user) {
  (void)mod;
  (void)ev;
  (void)user;
  have_baseline = 0; /* the save arrays are rebuilt silently */
  return MT_EVENT_CONTINUE;
}

static void on_config(MtMod *mod, const char *key, void *user) {
  (void)mod;
  (void)user;
  if (key && strcmp(key, "test") == 0) atomic_store(&test_flag, 1);
}

static int on_frame(MtMod *mod, const MtEvent *ev, void *user) {
  (void)ev;
  (void)user;
  uint64_t f = H->frame();
  if (last_poll != 0 && f >= last_poll && f - last_poll < POLL_FRAMES) return MT_EVENT_CONTINUE;
  last_poll = f;
  if (atomic_exchange(&test_flag, 0)) {
    char area[64], t[160];
    area_text(cur_area > 0 ? cur_area : 1, area, sizeof area);
    snprintf(t, sizeof t, "Test alert: Bulbasaur appeared in %s! Not befriended yet.", area);
    show(mod, t);
  }
  poll(mod);
  return MT_EVENT_CONTINUE;
}

MT_EXPORT int mod_init(const MtHost *host, MtMod *mod) {
  H = host;
  atomic_init(&test_flag, 0);
  if (!host->game_version || strcmp(host->game_version, "3.0.0") != 0) {
    mt_logf(host, mod, MT_LOG_WARN, "Habitat Alerts is made for game 3.0.0; this is %s, staying idle",
            host->game_version ? host->game_version : "?");
    return MT_OK;
  }
  host->subscribe(mod, "FrameStart", MT_PRIORITY_NORMAL, on_frame, NULL);
  host->subscribe(mod, "AreaEntered", MT_PRIORITY_NORMAL, on_area, NULL);
  host->subscribe(mod, "SaveLoaded", MT_PRIORITY_NORMAL, on_save_loaded, NULL);
  host->on_config_changed(mod, on_config, NULL);
  mt_logf(host, mod, MT_LOG_INFO, "Habitat Alerts ready on %s, game %s", host->host_name,
          host->game_version ? host->game_version : "?");
  return MT_OK;
}
