# Habitat Alerts

A mod for **Pokémon Pokopia 3.0.0** on **Recompia** (Modtopia). When a habitat you built produces a Pokémon you have not befriended yet, it shows an alert with the Pokémon's name and the area where it appeared:

> **Parasect appeared in Rocky Ridges (elevated flower bed)! Not befriended yet.**

Each one also goes on a waiting list that a hotkey opens as a panel (default **F6**, changeable in the mod's settings in game): every waiting Pokémon with the **area** and **habitat** it appeared in. A row removes itself as soon as you befriend that Pokémon, or you can clear rows by hand.

It only reads the save the game keeps in memory. It never changes the game or the save, does not use the internet, and has no hook points, so installing it does not rebuild the game.

## What counts as "appeared"

- The mod watches the Habitat Dex records and Pokédex bytes in the save.
- A habitat's **built** bit turns on when its new-habitat scene has played and the Pokémon has appeared there. That moment (or the first moment the mod sees it) raises the alert.
- It lists the Pokémon that can come to that habitat and whose Pokédex slot is **not** registered yet (befriended = both registered bits set, the same rule the game uses). If a Pokédex slot changed in the same check, that one is shown alone because it is the one that just appeared; otherwise all still-unfriended ones are listed. Up to three from one habitat, the alert names them (`Paras / Parasect appeared in Rocky Ridges (elevated flower bed)! Not befriended yet.`); more than that, or several habitats at once (for example when a new area loads and a batch of habitats appears), the alert becomes one short line:

> 12 Pokemon appeared in Withered Wasteland! Not befriended yet - press F6 (or L+R) to see the list.

- Every Pokémon that appeared is added to the **waiting list** (see below), so nothing is lost when the alert is shortened.
- The area is the area you are in when the habitat's built bit turns on.
- Already-built habitats when you load the game are taken as a baseline silently, so there is no flood of old alerts. Building a habitat while the mod is switched off, or reloading the save, is also silent. The waiting list is kept across restarts.
- Moving to another area (or going back to the title and loading again) makes the game clear the save data in memory and fill it again a few seconds later. The mod notices that the built count dropped, holds the snapshot from before the load, and only compares again once the save is back and settled - so habitats built in another area are not re-alerted on arrival.

## The waiting list panel

Press the panel key (default **F6**, changeable in the mod's settings in game or the launcher) or hold **L+R** on a controller to open it. The game pauses nothing; the panel is drawn over the picture and holds the game's input while it is open.

The panel lists every Pokémon a built habitat brought that you have not befriended yet, one row each:

```
Pokemon        Area                 Habitat                  [clear]
Paras          Withered Wasteland   elevated flower bed      [clear]
Spinarak       Withered Wasteland   yellow tall grass        [clear]
```

- **A row clears itself** the moment you befriend that Pokémon (both Pokédex bits set); it is dropped on the next save check. The **test row** (Bulbasaur) is kept: it stays until you clear it by hand, even if Bulbasaur is already befriended.
- **Clear one row:** **X** (controller) or Delete/Backspace (keyboard), or click its **[clear]** button. Clicking a row's name selects it.
- **Clear every row:** **Y**.
- **Move:** d-pad / left stick up and down (or keyboard arrows).
- **Close:** **B**, +, -, Esc, the panel key again, L+R, or click outside the panel.
- The list holds up to 96 rows (oldest dropped first), removes duplicates, and is saved to `pending.txt` in the mod's data folder so it survives a restart.

## Settings

| Setting | Default | What it does |
| --- | --- | --- |
| Alert when a built habitat produces an unfriended Pokémon | On | Master switch. Off also forgets the baseline, so turning it back on does not alert for things built while off. |
| How many seconds the alert stays on screen | 8 | 2 to 30. |
| Include the habitat name in the alert | On | Adds e.g. `(elevated flower bed)`. |
| Key: open the list of Pokemon waiting to be befriended | F6 | The hotkey for the waiting list panel (also named in the short count alert). Change it in game under Settings > Mods or in the launcher. |
| Show a test alert now (switches itself back off) and add Bulbasaur to the list | Off | Turn it On in the game's Settings > Mods (or the launcher) to show a sample alert with the area you are in and add a kept Bulbasaur (tall grass) row to the waiting list, so it shows on the panel even if Bulbasaur is already befriended; clear it by hand when done. It is a switch rather than a button because the game's Settings > Mods tab has no action buttons; the mod turns it back Off on its own, ready for the next test. |

Settings are in Recompia's launcher **Mods** page and in the game's **Settings > Mods**.

## What's new

**1.1.4** — the panel text fits now. The subtitle is drawn as two shorter lines inside the panel instead of one long line running off the right edge, and every line drawn on the panel (subtitle, footer, header, row columns) is cut with `...` if it would ever exceed its column or column edge, so long habitat names no longer run into the `[clear]` button either.

**1.1.3** — the test alert now shows on the panel too. The test row (Bulbasaur, in your current area, habitat tall grass) is marked as kept: it stays on the list until you clear it by hand (X / Delete / Backspace or its `[clear]` button), even when Bulbasaur is already befriended in your save, so you can open the panel right after "Show a test alert" and see yours appear on the list (clear all with Y takes it away too). Real waiting rows still clear themselves the moment their Pokemon is befriended. The panel subtitle was shortened so it fits inside the panel.

**1.1.2** — the test alert works in the game's own **Settings > Mods** tab. That tab has no action buttons, so the old "Show a test alert" action rendered as a slider that did nothing; it is now a normal On/Off switch: turn **On**, the sample alert shows and Bulbasaur is added to the waiting list, and the switch turns itself back **Off** so it is ready for the next test (also works from the launcher's Mods page and without a restart).

**1.1.1** — moving to a new area no longer floods the list. When you travel (or go back to the title and load again) the game clears the save data in memory and refills it a few seconds later. The mod now holds the snapshot from before the load and stays quiet until the save is back and settled, then compares again, so already-built habitats are not re-alerted on arrival. A habitat you actually build after arriving still alerts, and a build during the settle window is caught too.

**1.1.0** — the waiting-list panel. Press **F6** (changeable, or hold **L+R** on a controller) to open a panel listing every unfriended Pokemon a built habitat brought, with its **area** and **habitat**; clear a row with **X** / Delete / Backspace or by clicking its `[clear]` button, clear all with **Y**, and rows disappear by themselves once that Pokemon is befriended. When many habitats fire at once the toast becomes one short count line pointing at the panel instead of a wall of text. The list is deduplicated, capped at 96 rows and saved to `pending.txt` in the mod's data folder so it survives a restart. "Show a test alert" also drops Bulbasaur into the list.

**1.0.0** — first release: alert when a habitat you built produces a Pokemon you have not befriended yet, naming the area and habitat.

## Install

- **Launcher (recommended):** download `habitat_alerts-1.1.4.pkmod` from the [latest release](https://github.com/stickybombz/pokopia-habitat-alerts/releases/latest) and put it in Recompia's `mods` folder, or install it from the launcher's Mods page. Allow its code when the launcher asks, make sure it is switched on in the Mods page, then start the game or load your save.
- **From source (this machine):** `python build.py --install` builds, runs the tests, packs the `.pkmod`, copies it into Recompia's `mods` folder, records its checksum in `mods/.modtopia/known-code.toml` and adds it to `mods/modtopia.toml`.

The game log (`pkp.log` or the console window) shows:

```
[habitat_alerts] Habitat Alerts ready on Recompia 0.28.10, game 3.0.0
[habitat_alerts] watching the save: 77 habitats built, in area 3
[habitat_alerts] alert: Paras / Parasect appeared in Rocky Ridges (elevated flower bed)! Not befriended yet.
```

## Build and test

Python 3.11+ and Zig 0.13+ (0.17 tested); on Recompia the compiler is bundled at `tools/build/zig/zig.exe`.

```
python build.py             # build/mod.dll, native ABI tests (tests/test_host.exe), build/habitat_alerts-1.1.4.pkmod
python build.py --install   # also install into Recompia
python build.py --no-test   # skip the ABI tests
```

`tests/test_host.c` loads the real built `mod.dll` into a fake Modtopia host (fake save memory, fake name getter, fake drawing and input) and checks every behaviour above: baseline silence, discovered-only silence, built alert, single unfriended, all befriended, Pokédex-change pick, area names, habitat-name setting, seconds clamp, count alert for long lists and area-load floods, fallback names, off switch, test switch (fires once and turns itself off), save reload and null save; then the panel: opening on the hotkey and on a changed key, L+R toggle, rows showing name/area/habitat, input blocking and release, selection and X clearing one row, Y clearing all, pointer [clear] and outside click, auto-clear when a Pokémon is befriended, duplicate suppression, and the waiting list reloading from disk after a simulated restart. The tests also cover area and save loads that clear the save in memory and fill it again (old habitats stay quiet, rows are kept, a real build after the load still alerts), repeated loads, and a habitat built while the save settles. The CMake presets and `.github/workflows/build.yml` build Windows, Linux, macOS and Android packages for a release (the same template Modtopia's own mods use).

`tools/gen_tables.py` turns the files in `data/` into `src/tables.h`:

| Data | Used for |
| --- | --- |
| `data/habitat_pokemon.json` | habitat number → Pokédex slots that can appear there |
| `data/catalog_residents.bin` | Pokédex slot → name id for the game's own `Creature::GetCreatureName` (id = villager line − 4) |
| `data/dex_en.txt` | English Pokémon names by Pokédex slot (fallback if the game name call fails) |
| `data/habitat_en.txt`, `data/area.txt` | habitat names and area (stage) names |

## Files

| File | What it is |
| --- | --- |
| `mod.toml` | Modtopia manifest: id `habitat_alerts`, game 3.0.0, settings (the test alert is a bool switch, not an action) |
| `src/mod.c` | the mod: save reads, transition watch, alert text, waiting list + persistence, the hotkey panel, events |
| `src/tables.h` | generated tables (see above) |
| `tests/test_host.c` | native ABI tests against the real DLL |
| `build.py` | local Zig build, tests, packing and installing |
| `CMakeLists.txt`, `CMakePresets.json`, `tools/pack.py`, `.github/workflows/build.yml` | Modtopia template build for all platforms |
| `sdk/` | Modtopia SDK header (MIT) |

## Notes and limits

- Game **3.0.0** only (the save offsets are for 3.0.0). Tested with Recompia 0.28.10 and Modtopia 0.12.4.
- When several Pokémon of a habitat are still unfriended, the alert names all of them rather than guessing; the game decides which one appears from weather, time of day and biome. The Pokédex-change preference narrows this to the one that actually just appeared when the game records it at the same time.
- The game's own name getter is called for names, so they follow the game's language; the English table is only a fallback.
- The panel is drawn through Modtopia's mod drawing calls (API 0.10+); on a host that cannot draw for mods the panel stays closed and alerts still work.
- Table facts (habitat ↔ Pokémon, area/habitat names) come from the game's own data files; the extraction approach follows the community **Pokopia-Editor** (cycalo) and **PokoHex** (berichan) projects. The save record layout for 3.0.0 matches the community mappings in **Modtopia** (Dittobyte).
- Built with Superbot (see [Built with Superbot](#built-with-superbot) below); tested in the game on Recompia.

## Built with Superbot

The idea, the in-game testing and the decisions are the author's. The reverse engineering of the 3.0.0 save layout, the mod code (`src/mod.c`), the native test host (`tests/test_host.c`), the data extraction tools and the build/packaging scripts were written in a pair-programming session with **Superbot**, an AI assistant, working from the author's direction and test results.

MIT. Unofficial fan mod; no game files are included.
