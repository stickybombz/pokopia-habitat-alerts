/* Habitat Alerts - a Modtopia mod for Pokemon Pokopia 3.0.0 (Recompia).
 *
 * Watches the Habitat Dex records in the save the game keeps in memory. When a habitat's
 * "built" bit turns on (the new-habitat scene played and a Pokemon appeared there), the mod
 * lists the Pokemon that can come to that habitat and have not been befriended yet, puts
 * each one on a waiting list, and shows an alert naming them and the area (stage) the player
 * is in. When many habitats fire at once (for example when an area loads) the alert is a
 * short count instead of a wall of text.
 *
 * A hotkey (setting "key", default F6; or hold L+R on a controller) opens a panel that lists
 * every waiting Pokemon with the area and habitat it appeared in. A row clears itself as
 * soon as the Pokemon is befriended (both Pokedex bits set), or the player can clear one
 * row (X / click [clear]) or all rows (Y). The test alert adds a "keep" row (Bulbasaur) that
 * stays even if Bulbasaur is already befriended, so it is always visible on the panel until
 * cleared by hand. The list is kept in the mod's data folder so it survives a restart.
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
enum { MAX_PENDING = 96, MAX_FRESH = 128 };

/* Panel layout in the game's 1920x1080 space. */
enum {
  PANEL_X = 240, PANEL_Y = 100, PANEL_W = 1440, PANEL_H = 880,
  ROW_TOP = PANEL_Y + 136, ROW_H = 48, ROW_VISIBLE = 14,
  COL_NAME_X = PANEL_X + 44, COL_AREA_X = PANEL_X + 404, COL_HAB_X = PANEL_X + 780,
  CLEAR_BOX_W = 168,
  /* Text columns stop this far short of the next column (the [clear] box for the habitat). */
  GUTTER = 16, INFO_W = PANEL_W - 80,
  COL_NAME_W = COL_AREA_X - COL_NAME_X - GUTTER,
  COL_AREA_W = COL_HAB_X - COL_AREA_X - GUTTER,
  COL_HAB_W = (PANEL_X + PANEL_W - 150) - COL_HAB_X - GUTTER
};

typedef struct Pending {
  uint16_t slot; /* Pokedex slot */
  uint16_t hab;  /* habitat number */
  int16_t area;  /* area (stage) id where it appeared */
  uint8_t keep;  /* 1 = stays until cleared by hand, even if that Pokemon is already befriended (test rows) */
  char name[48]; /* cached display name, filled on first draw */
} Pending;

static const MtHost *H;

static uint64_t save_base;
static uint8_t hab_buf[HAB_COUNT * HAB_SIZE];
static uint8_t prev_hab[HAB_COUNT];
static uint8_t prev_dex[DEX_COUNT];
static atomic_int test_flag;
static int have_baseline;
static uint64_t last_poll;
static int cur_area;

/* Area/save loads clear the save data in memory and then fill it again a few seconds later.
 * While that happens every already-built habitat looks newly built, so after the built count
 * drops (a clear) the mod holds its pre-load snapshot until the save is back and stable, and
 * only then compares against it. */
static int reload_guard;
static int guard_hash_valid;
static uint64_t guard_hash;
static int guard_floor;
static uint64_t guard_since;

/* Waiting list: every Pokemon a built habitat brought that is not befriended yet. */
static Pending pending[MAX_PENDING];
static int npending;
static int pending_loaded;
static int panel_open;
static int sel, scroll;
static int blocked_last;
static int key_prev, combo_prev, kclear_prev, kclose_prev;
static uint32_t pad_prev;
static int nav_dir;
static uint64_t nav_next;

static int rd(uint64_t addr, void *out, size_t n) {
  return addr && H->mem_read(addr, out, n) == MT_OK;
}

/* ---------------------------------------------------------------- load guard */

static int count_built(const uint8_t *recs, int stride) {
  int n = 0;
  for (int h = 0; h < HAB_COUNT; h++)
    if (recs[h * stride] & 2) n++;
  return n;
}

/* Fingerprint of the fields the mod acts on (habitat flags and Pokedex bytes). */
static uint64_t save_state_hash(const uint8_t *dex) {
  uint64_t h = UINT64_C(1469598103934665603);
  for (int i = 0; i < HAB_COUNT; i++) {
    h ^= hab_buf[i * HAB_SIZE];
    h *= UINT64_C(1099511628211);
  }
  for (int i = 0; i < DEX_COUNT; i++) {
    h ^= dex[i];
    h *= UINT64_C(1099511628211);
  }
  return h;
}

static void end_guard(void) {
  reload_guard = 0;
  guard_hash_valid = 0;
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

static void habitat_text(int hab, char *out, size_t n) {
  if (hab > 0 && hab < HAB_COUNT && HAB_EN[hab] && HAB_EN[hab][0]) snprintf(out, n, "%s", HAB_EN[hab]);
  else snprintf(out, n, "Habitat #%d", hab);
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

/* ---------------------------------------------------------------- the waiting list */

static int is_befriended(uint8_t v) { return (v & 3) == 3; }

static int pending_find(uint16_t slot, uint16_t hab) {
  for (int i = 0; i < npending; i++)
    if (pending[i].slot == slot && pending[i].hab == hab) return i;
  return -1;
}

static int pending_path(MtMod *mod, char *out, size_t n) {
  if (!MT_HOST_HAS(H, data_dir) || !H->data_dir) return 0;
  const char *dir = H->data_dir(mod);
  if (!dir || !dir[0]) return 0;
  int k = snprintf(out, n, "%s/pending.txt", dir);
  return k > 0 && (size_t)k < n;
}

static void pending_save(MtMod *mod) {
  char path[1024];
  if (!pending_path(mod, path, sizeof path)) return;
  FILE *f = fopen(path, "w");
  if (!f) return;
  fprintf(f, "# habitat_alerts waiting list v1: slot hab area keep\n");
  for (int i = 0; i < npending; i++)
    fprintf(f, "%u %u %d %d\n", (unsigned)pending[i].slot, (unsigned)pending[i].hab, (int)pending[i].area,
            (int)pending[i].keep);
  fclose(f);
}

static void pending_load(MtMod *mod) {
  pending_loaded = 1;
  npending = 0;
  sel = 0;
  scroll = 0;
  char path[1024];
  if (!pending_path(mod, path, sizeof path)) return;
  FILE *f = fopen(path, "r");
  if (!f) return;
  char line[160];
  while (fgets(line, sizeof line, f) && npending < MAX_PENDING) {
    if (line[0] == '#' || line[0] == '\n' || line[0] == '\r') continue;
    unsigned slot = 0, hab = 0, keep = 0;
    int area = 0;
    int nf = sscanf(line, "%u %u %d %u", &slot, &hab, &area, &keep);
    if (nf != 3 && nf != 4) continue;
    if (slot == 0 || slot >= DEX_COUNT || hab >= HAB_COUNT || area < 0 || area > 1023) continue;
    if (pending_find((uint16_t)slot, (uint16_t)hab) >= 0) continue;
    Pending *e = &pending[npending++];
    memset(e, 0, sizeof *e);
    e->slot = (uint16_t)slot;
    e->hab = (uint16_t)hab;
    e->area = (int16_t)area;
    e->keep = keep ? 1 : 0;
  }
  fclose(f);
  if (npending)
    mt_logf(H, mod, MT_LOG_INFO, "loaded %d Pokemon waiting to be befriended from the saved list", npending);
}

/* Returns 1 when the entry is new, 0 when the same Pokemon/habitat was already waiting.
 * keep = 1 marks a test row: it is never auto-cleared when that Pokemon turns out to be
 * befriended already, so the player can see it on the panel and clear it by hand. */
static int pending_add(MtMod *mod, uint16_t slot, uint16_t hab, int area, int keep) {
  int at = pending_find(slot, hab);
  if (at >= 0) {
    int changed = 0;
    if (pending[at].area != area) {
      pending[at].area = (int16_t)area;
      changed = 1;
    }
    if (keep && !pending[at].keep) {
      pending[at].keep = 1;
      changed = 1;
    }
    if (changed) pending_save(mod);
    return 0;
  }
  if (npending >= MAX_PENDING) { /* drop the oldest to make room for the newest */
    memmove(&pending[0], &pending[1], sizeof(Pending) * (MAX_PENDING - 1));
    npending = MAX_PENDING - 1;
    if (sel > 0) sel--;
  }
  Pending *e = &pending[npending++];
  memset(e, 0, sizeof *e);
  e->slot = slot;
  e->hab = hab;
  e->area = (int16_t)area;
  e->keep = keep ? 1 : 0;
  species_name(mod, slot, e->name, sizeof e->name);
  pending_save(mod);
  return 1;
}

static void pending_remove(MtMod *mod, int i) {
  if (i < 0 || i >= npending) return;
  memmove(&pending[i], &pending[i + 1], sizeof(Pending) * (npending - i - 1));
  npending--;
  if (sel >= npending && sel > 0) sel = npending - 1;
  pending_save(mod);
}

static void pending_clear(MtMod *mod) {
  if (npending == 0) return;
  npending = 0;
  sel = 0;
  scroll = 0;
  pending_save(mod);
}

/* Drop every entry whose Pokemon is befriended now (both Pokedex bits set), except test rows. */
static int pending_prune(MtMod *mod, const uint8_t *dex) {
  int w = 0, removed = 0;
  for (int i = 0; i < npending; i++) {
    if (!pending[i].keep && is_befriended(dex[pending[i].slot])) {
      removed++;
      continue;
    }
    if (w != i) pending[w] = pending[i];
    w++;
  }
  npending = w;
  if (sel >= npending && sel > 0) sel = npending - 1;
  if (removed) {
    mt_logf(H, mod, MT_LOG_INFO, "cleared %d befriended Pokemon from the list", removed);
    pending_save(mod);
  }
  return removed;
}

/* ---------------------------------------------------------------- alerts */

/* The unfriended Pokemon for a newly built habitat: the ones whose Pokedex slot changed in this
 * same poll if any (the one that just appeared), otherwise all still-unfriended candidates. */
static int habitat_picks(int hab, const uint8_t *before_dex, const uint8_t *now_dex, uint16_t *out, int max) {
  uint16_t cands[MAX_CANDS], changed[MAX_CANDS];
  int nc = 0, nch = 0;
  if (hab > 0 && hab < HAB_COUNT) {
    unsigned first = HAB_SPECIES_FIRST[hab], count = HAB_SPECIES_COUNT[hab];
    for (unsigned i = 0; i < count && nc < MAX_CANDS; i++) {
      uint16_t slot = HAB_SPECIES_SLOTS[first + i];
      if (slot == 0 || slot >= DEX_COUNT) continue;
      if (is_befriended(now_dex[slot])) continue;
      cands[nc++] = slot;
      if (before_dex && before_dex[slot] != now_dex[slot] && nch < MAX_CANDS) changed[nch++] = slot;
    }
  }
  const uint16_t *pick = nch ? changed : cands;
  int np = nch ? nch : nc;
  if (np > max) np = max;
  for (int i = 0; i < np; i++) out[i] = pick[i];
  return np;
}

static int habitat_has_species(int hab) {
  return hab > 0 && hab < HAB_COUNT && HAB_SPECIES_COUNT[hab] > 0;
}

static const char *panel_key(MtMod *mod) {
  const char *k = NULL;
  if (MT_HOST_HAS(H, config_string) && H->config_string) k = H->config_string(mod, "key");
  return (k && k[0]) ? k : "F6";
}

static void show(MtMod *mod, const char *text) {
  if (!text || !text[0]) return;
  double secs = H->config_number(mod, "seconds");
  if (secs < 2) secs = 2;
  if (secs > 30) secs = 30;
  if (MT_HOST_HAS(H, notify) && H->notify) H->notify(mod, text, secs);
  mt_logf(H, mod, MT_LOG_INFO, "alert: %s", text);
}

/* ---------------------------------------------------------------- polling */

static void poll(MtMod *mod) {
  if (!H->config_bool(mod, "enabled")) {
    have_baseline = 0; /* do not alert for changes made while switched off */
    end_guard();
    return;
  }
  uint64_t addr = H->resolve(mod, "SaveRoot");
  if (!addr) addr = H->module_base("main") + 0x36e3e78;
  uint64_t base = 0;
  if (!rd(addr, &base, sizeof base) || !base) {
    have_baseline = 0;
    end_guard();
    return;
  }
  if (base != save_base) {
    save_base = base;
    have_baseline = 0;
    end_guard();
  }
  uint8_t dex[DEX_COUNT];
  if (!rd(save_base + OFF_HAB, hab_buf, sizeof hab_buf) ||
      !rd(save_base + OFF_DEX, dex, sizeof dex)) {
    have_baseline = 0;
    end_guard();
    return;
  }
  if (cur_area <= 0) return; /* the world is not up yet */

  if (!have_baseline) {
    end_guard();
    memcpy(prev_dex, dex, sizeof dex);
    for (int h = 0; h < HAB_COUNT; h++) prev_hab[h] = hab_buf[h * HAB_SIZE];
    have_baseline = 1;
    int built = count_built(hab_buf, HAB_SIZE);
    pending_prune(mod, dex);
    mt_logf(H, mod, MT_LOG_INFO, "watching the save: %d habitats built, in area %d, %d waiting",
            built, cur_area, npending);
    return;
  }

  /* A load (an area change, going back to the title, a save reload) clears the save data in
   * memory and fills it again a few seconds later. While it is cleared, or while it is
   * being filled, the snapshot is not compared: the pre-load snapshot is kept, and the
   * comparison runs again once the save has settled, so old habitats are not re-alerted. */
  int built_prev = count_built(prev_hab, 1);
  int built_now = count_built(hab_buf, HAB_SIZE);
  if (!reload_guard && built_now < built_prev) {
    reload_guard = 1;
    guard_hash_valid = 0;
    guard_floor = built_prev;
    guard_since = H->frame();
    mt_logf(H, mod, MT_LOG_INFO,
            "save was cleared while loading (%d habitats built, %d before): holding the list until it is back",
            built_now, built_prev);
  }
  if (reload_guard) {
    uint64_t st = save_state_hash(dex);
    uint64_t waited = H->frame() >= guard_since ? H->frame() - guard_since : 0;
    if (waited > 600 && !(guard_hash_valid && st == guard_hash)) {
      /* Ten seconds and the save never came back as it was (a different save, say): take what
       * is there now as the new baseline instead of staying quiet for good. */
      end_guard();
      memcpy(prev_dex, dex, sizeof dex);
      for (int h = 0; h < HAB_COUNT; h++) prev_hab[h] = hab_buf[h * HAB_SIZE];
      pending_prune(mod, dex);
      mt_logf(H, mod, MT_LOG_INFO, "save changed while loading: new baseline, %d habitats built, %d waiting",
              built_now, npending);
      return;
    }
    if (guard_hash_valid && st == guard_hash && built_now >= guard_floor) {
      end_guard();
      mt_logf(H, mod, MT_LOG_INFO, "save is back: %d habitats built, %d waiting", built_now, npending);
      /* fall through: compare the pre-load snapshot with the settled save */
    } else {
      guard_hash = st;
      guard_hash_valid = 1;
      return;
    }
  }

  pending_prune(mod, dex);

  uint16_t fresh_slot[MAX_FRESH], fresh_hab[MAX_FRESH];
  int nfresh = 0, npicked = 0, added = 0, fallback_hab = 0;
  for (int h = 1; h < HAB_COUNT; h++) {
    uint8_t before = prev_hab[h], after = hab_buf[h * HAB_SIZE];
    if ((before & 2) || !(after & 2)) continue;
    uint16_t picks[MAX_CANDS];
    int np = habitat_picks(h, prev_dex, dex, picks, MAX_CANDS);
    if (np == 0) {
      if (!habitat_has_species(h) && !fallback_hab) fallback_hab = h;
      continue;
    }
    for (int i = 0; i < np; i++) {
      if (pending_add(mod, picks[i], (uint16_t)h, cur_area, 0)) added++;
      npicked++;
      if (nfresh < MAX_FRESH) {
        fresh_slot[nfresh] = picks[i];
        fresh_hab[nfresh] = (uint16_t)h;
        nfresh++;
      }
    }
  }
  memcpy(prev_dex, dex, sizeof dex);
  for (int h = 0; h < HAB_COUNT; h++) prev_hab[h] = hab_buf[h * HAB_SIZE];
  if (npicked > 0) mt_logf(H, mod, MT_LOG_INFO, "%d Pokemon picked from new habitats (%d new rows, %d waiting)",
                           npicked, added, npending);

  if (npicked > 0) {
    char msg[520], area[64], habname[96];
    msg[0] = 0;
    area_text(cur_area, area, sizeof area);
    int same_hab = nfresh == npicked;
    for (int i = 1; i < nfresh && same_hab; i++)
      if (fresh_hab[i] != fresh_hab[0]) same_hab = 0;
    if (npicked == 1) {
      char nm[48], habpart[128] = "";
      habitat_text(fresh_hab[0], habname, sizeof habname);
      if (H->config_bool(mod, "show_habitat") && fresh_hab[0] > 0 && fresh_hab[0] < HAB_COUNT &&
          HAB_EN[fresh_hab[0]] && HAB_EN[fresh_hab[0]][0])
        snprintf(habpart, sizeof habpart, " (%s)", habname);
      species_name(mod, fresh_slot[0], nm, sizeof nm);
      snprintf(msg, sizeof msg, "%s appeared in %s%s! Not befriended yet.", nm, area, habpart);
    } else if (same_hab && npicked <= 3) {
      char names[240], habpart[128] = "";
      size_t nl = 0;
      names[0] = 0;
      habitat_text(fresh_hab[0], habname, sizeof habname);
      if (H->config_bool(mod, "show_habitat") && fresh_hab[0] > 0 && fresh_hab[0] < HAB_COUNT &&
          HAB_EN[fresh_hab[0]] && HAB_EN[fresh_hab[0]][0])
        snprintf(habpart, sizeof habpart, " (%s)", habname);
      for (int i = 0; i < npicked; i++) {
        char nm[48];
        species_name(mod, fresh_slot[i], nm, sizeof nm);
        if (i) nl = append(names, sizeof names, nl, " / ");
        nl = append(names, sizeof names, nl, nm);
      }
      snprintf(msg, sizeof msg, "%s appeared in %s%s! Not befriended yet.", names, area, habpart);
    } else {
      snprintf(msg, sizeof msg,
               "%d Pokemon appeared in %s! Not befriended yet - press %s (or L+R) to see the list.",
               npicked, area, panel_key(mod));
    }
    show(mod, msg);
  } else if (fallback_hab > 0) {
    char msg[200], area[64], habname[96];
    area_text(cur_area, area, sizeof area);
    habitat_text(fallback_hab, habname, sizeof habname);
    if (HAB_EN[fallback_hab] && HAB_EN[fallback_hab][0])
      snprintf(msg, sizeof msg, "New habitat %s built in %s!", habname, area);
    else
      snprintf(msg, sizeof msg, "New habitat #%d built in %s!", fallback_hab, area);
    show(mod, msg);
  }
}

/* ---------------------------------------------------------------- the panel */

static int can_draw(void) {
  return MT_HOST_HAS(H, draw_rect) && H->draw_rect && MT_HOST_HAS(H, draw_text) && H->draw_text;
}

static int key_any(MtMod *mod, const char *const *names, int n) {
  if (!MT_HOST_HAS(H, key_down) || !H->key_down) return 0;
  for (int i = 0; i < n; i++)
    if (H->key_down(mod, names[i])) return 1;
  return 0;
}

static void fix_selection(void) {
  if (npending <= 0) {
    sel = 0;
    scroll = 0;
    return;
  }
  if (sel < 0) sel = 0;
  if (sel >= npending) sel = npending - 1;
  if (sel < scroll) scroll = sel;
  if (sel >= scroll + ROW_VISIBLE) scroll = sel - ROW_VISIBLE + 1;
  int maxs = npending > ROW_VISIBLE ? npending - ROW_VISIBLE : 0;
  if (scroll > maxs) scroll = maxs;
  if (scroll < 0) scroll = 0;
}

static void close_panel(MtMod *mod) {
  panel_open = 0;
  if (blocked_last && MT_HOST_HAS(H, pad_block) && H->pad_block) {
    H->pad_block(mod, 0, NULL);
    blocked_last = 0;
  }
}

/* The host has no text-measuring call, so estimate a line's pixel width from the font size
 * (the game's font averages ~0.57 * size per character; 0.62 leaves a margin). */
static float text_width_est(const char *s, float size) {
  return (float)strlen(s) * size * 0.62f;
}

/* Draw one line, cut with "..." if it would run past max_w, so panel text never spills off
 * the panel. The cut backs up over UTF-8 continuation bytes so a name is never split mid-char. */
static void draw_text_fit(MtMod *mod, float x, float y, float size, uint32_t rgba,
                          const char *text, float max_w) {
  char buf[256];
  snprintf(buf, sizeof buf, "%s", text);
  if (text_width_est(buf, size) > max_w) {
    size_t keep = strlen(buf);
    while (keep > 0 && (float)(keep + 3) * size * 0.62f > max_w) {
      keep--;
      while (keep > 0 && ((unsigned char)buf[keep] & 0xC0) == 0x80) keep--;
    }
    buf[keep] = 0;
    if (keep + 3 < sizeof buf) memcpy(buf + keep, "...", 4);
  }
  H->draw_text(mod, x, y, size, rgba, buf);
}

static void draw_panel(MtMod *mod) {
  if (!panel_open || !can_draw()) return;
  fix_selection();
  H->draw_rect(mod, PANEL_X, PANEL_Y, PANEL_W, PANEL_H, 0x0E1628F0u);
  H->draw_rect(mod, PANEL_X, PANEL_Y, PANEL_W, 6, 0x38BDF8DDu);
  H->draw_rect(mod, PANEL_X, PANEL_Y + PANEL_H - 6, PANEL_W, 6, 0x38BDF899u);

  char head[160], foot[300];
  snprintf(head, sizeof head, "Habitat Alerts  -  %d waiting to be befriended", npending);
  draw_text_fit(mod, PANEL_X + 40, PANEL_Y + 24, 42, 0xFFFFFFFFu, head, INFO_W);
  draw_text_fit(mod, PANEL_X + 40, PANEL_Y + 76, 22, 0xBFD8FFD0u,
                "Each row is a Pokemon a built habitat brought, with its area and habitat.", INFO_W);
  draw_text_fit(mod, PANEL_X + 40, PANEL_Y + 101, 22, 0xBFD8FFD0u,
                "Rows clear themselves once befriended; test rows stay until cleared.", INFO_W);

  if (npending == 0) {
    H->draw_text(mod, PANEL_X + 60, ROW_TOP + 60, 34, 0xD7E3F5F0u, "No unfriended Pokemon are waiting.");
    H->draw_text(mod, PANEL_X + 60, ROW_TOP + 108, 28, 0x9FB3D0D0u,
                 "Build a habitat or check the list again later.");
  }
  for (int r = 0; r < ROW_VISIBLE; r++) {
    int i = scroll + r;
    if (i >= npending) break;
    Pending *e = &pending[i];
    float ry = (float)(ROW_TOP + r * ROW_H);
    uint32_t bg = (i == sel) ? 0x2563EBA8u : ((r & 1) ? 0xFFFFFF12u : 0xFFFFFF06u);
    H->draw_rect(mod, (float)(PANEL_X + 24), ry, (float)(PANEL_W - 48), (float)(ROW_H - 4), bg);
    if (!e->name[0]) species_name(mod, e->slot, e->name, sizeof e->name);
    char area[64], hab[96];
    area_text(e->area, area, sizeof area);
    habitat_text(e->hab, hab, sizeof hab);
    uint32_t fg = (i == sel) ? 0xFFFFFFFFu : 0xE6EEFFu;
    draw_text_fit(mod, (float)COL_NAME_X, ry + 6, 30, fg, e->name, (float)COL_NAME_W);
    draw_text_fit(mod, (float)COL_AREA_X, ry + 6, 30, fg, area, (float)COL_AREA_W);
    draw_text_fit(mod, (float)COL_HAB_X, ry + 6, 30, fg, hab, (float)COL_HAB_W);
    H->draw_text(mod, (float)(PANEL_X + PANEL_W - 150), ry + 10, 24, 0xFFD166EEu, "[clear]");
  }

  snprintf(foot, sizeof foot,
           "Up/Down: select   X or click [clear]: clear row   Y: clear all   B or %s: close", panel_key(mod));
  draw_text_fit(mod, PANEL_X + 40, PANEL_Y + PANEL_H - 54, 26, 0xCBD5E8EEu, foot, INFO_W);
}

static void handle_frame_input(MtMod *mod, uint64_t f) {
  int key_held = 0;
  if (MT_HOST_HAS(H, key_down) && H->key_down && cur_area > 0) key_held = H->key_down(mod, panel_key(mod)) != 0;
  int key_tap = key_held && !key_prev;
  key_prev = key_held;

  MtPad pad;
  memset(&pad, 0, sizeof pad);
  int have_pad = MT_HOST_HAS(H, pad_read) && H->pad_read && H->pad_read(mod, 0, &pad) == MT_OK;
  if (!have_pad) memset(&pad, 0, sizeof pad);
  int combo = (pad.buttons & (MT_PAD_L | MT_PAD_R)) == (MT_PAD_L | MT_PAD_R);
  int toggle = ((key_tap || (combo && !combo_prev)) && cur_area > 0);
  combo_prev = combo;

  if (toggle) {
    if (panel_open) {
      close_panel(mod);
      mt_logf(H, mod, MT_LOG_INFO, "alert list closed");
    } else if (can_draw()) {
      panel_open = 1;
      fix_selection();
      pad_prev = pad.buttons;
      nav_dir = 0;
      kclear_prev = kclose_prev = 0;
      mt_logf(H, mod, MT_LOG_INFO, "alert list opened: %d waiting", npending);
    } else {
      mt_logf(H, mod, MT_LOG_WARN, "this host cannot draw panels, so the alert list cannot open");
    }
  }

  if (!panel_open) {
    if (blocked_last) close_panel(mod);
    return;
  }

  if (MT_HOST_HAS(H, pad_block) && H->pad_block) {
    MtPad mask;
    memset(&mask, 0, sizeof mask);
    mask.buttons = 0xFFFFu;
    mask.lx = mask.ly = mask.rx = mask.ry = 1;
    H->pad_block(mod, 0, &mask);
    blocked_last = 1;
  }

  /* Up/Down (d-pad or left stick) with hold repeat; keyboard arrows where the host knows them. */
  static const char *const up_keys[] = {"Up", "ArrowUp", "Arrow Up"};
  static const char *const down_keys[] = {"Down", "ArrowDown", "Arrow Down"};
  static const char *const clear_keys[] = {"Delete", "Backspace"};
  static const char *const close_keys[] = {"Escape"};
  int dir = 0;
  if ((pad.buttons & MT_PAD_DOWN) || pad.ly < -16000) dir = 1;
  else if ((pad.buttons & MT_PAD_UP) || pad.ly > 16000) dir = -1;
  if (!dir) {
    if (key_any(mod, up_keys, 3)) dir = -1;
    else if (key_any(mod, down_keys, 3)) dir = 1;
  }
  if (dir) {
    if (dir != nav_dir) {
      nav_dir = dir;
      nav_next = f + 18;
      sel += dir;
      fix_selection();
    } else if (f >= nav_next) {
      nav_next = f + 6;
      sel += dir;
      fix_selection();
    }
  } else {
    nav_dir = 0;
  }

  uint32_t pressed = have_pad ? (pad.buttons & ~pad_prev) : 0;
  pad_prev = pad.buttons;
  int kclear = key_any(mod, clear_keys, 2);
  int kclose = key_any(mod, close_keys, 1);
  int clear_one = (pressed & MT_PAD_X) || (kclear && !kclear_prev);
  int clear_all = (pressed & MT_PAD_Y) != 0;
  int close = (pressed & (MT_PAD_B | MT_PAD_PLUS | MT_PAD_MINUS)) || (kclose && !kclose_prev);
  kclear_prev = kclear;
  kclose_prev = kclose;
  if (clear_one && npending > 0) {
    pending_remove(mod, sel);
    fix_selection();
  }
  if (clear_all && npending > 0) pending_clear(mod);
  if (close) close_panel(mod);
}

static int on_pointer(MtMod *mod, const MtEvent *ev, void *user) {
  (void)user;
  if (!panel_open) return MT_EVENT_CONTINUE;
  const MtPointerData *p = (ev->data && ev->size >= sizeof(MtPointerData)) ? (const MtPointerData *)ev->data : NULL;
  if (!p) return MT_CANCEL;
  if (p->button != MT_POINTER_LEFT) {
    int inside = p->x >= PANEL_X && p->x < PANEL_X + PANEL_W && p->y >= PANEL_Y && p->y < PANEL_Y + PANEL_H;
    return inside ? MT_CANCEL : MT_EVENT_CONTINUE;
  }
  if (!p->down) return MT_CANCEL;
  int inside = p->x >= PANEL_X && p->x < PANEL_X + PANEL_W && p->y >= PANEL_Y && p->y < PANEL_Y + PANEL_H;
  if (!inside) {
    close_panel(mod);
    return MT_CANCEL;
  }
  if (p->y >= ROW_TOP) {
    int r = (int)((p->y - ROW_TOP) / ROW_H);
    if (r >= 0 && r < ROW_VISIBLE) {
      int i = scroll + r;
      if (i < npending) {
        sel = i;
        if (p->x >= PANEL_X + PANEL_W - CLEAR_BOX_W) pending_remove(mod, i);
        fix_selection();
      }
    }
  }
  return MT_CANCEL;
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
  end_guard();
  return MT_EVENT_CONTINUE;
}

static void on_config(MtMod *mod, const char *key, void *user) {
  (void)user;
  /* "test" is a switch that turns itself back off: the game's Settings > Mods tab has no
   * action buttons (Recompia draws an action setting as an unusable slider), so turning
   * this one On fires the test alert and the mod flips it Off again. */
  if (key && strcmp(key, "test") == 0 && H->config_bool(mod, "test")) atomic_store(&test_flag, 1);
}

static int on_frame(MtMod *mod, const MtEvent *ev, void *user) {
  (void)ev;
  (void)user;
  if (!pending_loaded) pending_load(mod);
  if (H->config_bool(mod, "test")) {
    /* the test switch is On: fire once and turn it Off again where the host can save a setting */
    if (MT_HOST_HAS(H, config_set) && H->config_set) {
      H->config_set(mod, "test", "false");
      atomic_store(&test_flag, 1);
    }
  }
  uint64_t f = H->frame();
  handle_frame_input(mod, f);
  int due = (last_poll == 0 || f < last_poll || f - last_poll >= POLL_FRAMES);
  if (due) {
    last_poll = f;
    if (atomic_exchange(&test_flag, 0)) {
      char area[64], t[200];
      int where = cur_area > 0 ? cur_area : 1;
      area_text(where, area, sizeof area);
      pending_add(mod, 1, 3, where, 1); /* Bulbasaur, tall grass; kept until cleared by hand */
      snprintf(t, sizeof t, "Test alert: Bulbasaur appeared in %s! Not befriended yet.", area);
      show(mod, t);
    }
    poll(mod);
  }
  if (panel_open) draw_panel(mod);
  return MT_EVENT_CONTINUE;
}

MT_EXPORT int mod_init(const MtHost *host, MtMod *mod) {
  H = host;
  atomic_init(&test_flag, 0);
  save_base = 0;
  have_baseline = 0;
  last_poll = 0;
  cur_area = 0;
  npending = 0;
  pending_loaded = 0;
  panel_open = 0;
  sel = scroll = 0;
  blocked_last = 0;
  key_prev = combo_prev = kclear_prev = kclose_prev = 0;
  pad_prev = 0;
  nav_dir = 0;
  reload_guard = 0;
  guard_hash_valid = 0;
  guard_hash = 0;
  guard_floor = 0;
  guard_since = 0;
  if (!host->game_version || strcmp(host->game_version, "3.0.0") != 0) {
    mt_logf(host, mod, MT_LOG_WARN, "Habitat Alerts is made for game 3.0.0; this is %s, staying idle",
            host->game_version ? host->game_version : "?");
    return MT_OK;
  }
  host->subscribe(mod, "FrameStart", MT_PRIORITY_NORMAL, on_frame, NULL);
  host->subscribe(mod, "AreaEntered", MT_PRIORITY_NORMAL, on_area, NULL);
  host->subscribe(mod, "SaveLoaded", MT_PRIORITY_NORMAL, on_save_loaded, NULL);
  host->subscribe(mod, "PointerClick", MT_PRIORITY_NORMAL, on_pointer, NULL);
  host->on_config_changed(mod, on_config, NULL);
  mt_logf(host, mod, MT_LOG_INFO, "Habitat Alerts ready on %s, game %s", host->host_name,
          host->game_version ? host->game_version : "?");
  return MT_OK;
}
