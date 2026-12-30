# Habitat Alerts

A mod for **Pokémon Pokopia 3.0.0** on **Recompia** (Modtopia). When a habitat you built produces a Pokémon you have not befriended yet, it shows an alert with the Pokémon's name and the area where it appeared:

> **Parasect appeared in Rocky Ridges (elevated flower bed)! Not befriended yet.**

It only reads the save the game keeps in memory. It never changes the game or the save, does not use the internet, and has no hook points, so installing it does not rebuild the game.

## What counts as "appeared"

- The mod watches the Habitat Dex records and Pokédex bytes in the save.
- A habitat's **built** bit turns on when its new-habitat scene has played and the Pokémon has appeared there. That moment (or the first moment the mod sees it) raises the alert.
- It lists the Pokémon that can come to that habitat and whose Pokédex slot is **not** registered yet (befriended = both registered bits set, the same rule the game uses). If more than one is still unfriended (which one shows up depends on weather, time of day and the biome), all of them are named, up to three, with a count of the rest. If a Pokédex slot changed in the same check, that one is shown alone because it is the one that just appeared.
- The area is the area you are in when the habitat's built bit turns on.
- Already-built habitats when you load the game are taken as a baseline silently, so there is no flood of old alerts. Building a habitat while the mod is switched off, or reloading the save, is also silent.

## Settings

| Setting | Default | What it does |
| --- | --- | --- |
| Alert when a built habitat produces an unfriended Pokémon | On | Master switch. Off also forgets the baseline, so turning it back on does not alert for things built while off. |
| How many seconds the alert stays on screen | 8 | 2 to 30. |
| Include the habitat name in the alert | On | Adds e.g. `(elevated flower bed)`. |
| Show a test alert | button | Shows a sample alert with the area you are in, to check that notifications work. |

Settings are in Recompia's launcher **Mods** page and in the game's **Settings > Mods**.

## Install

- **Launcher (recommended):** download `habitat_alerts-1.0.0.pkmod` from the release and put it in Recompia's `mods` folder, or install it from the launcher's Mods page. Allow its code when the launcher asks, make sure it is switched on in the Mods page, then start the game or load your save.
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
python build.py             # build/mod.dll, native ABI tests (tests/test_host.exe), build/habitat_alerts-1.0.0.pkmod
python build.py --install   # also install into Recompia
python build.py --no-test   # skip the ABI tests
```

`tests/test_host.c` loads the real built `mod.dll` into a fake Modtopia host (fake save memory, fake name getter) and checks every behaviour above: baseline silence, discovered-only silence, built alert, single unfriended, all befriended, Pokédex-change pick, area names, habitat-name setting, seconds clamp, list shortening, fallback names, off switch, test button, save reload and null save. The CMake presets and `.github/workflows/build.yml` build Windows, Linux, macOS and Android packages for a release (the same template Modtopia's own mods use).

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
| `mod.toml` | Modtopia manifest: id `habitat_alerts`, game 3.0.0, settings |
| `src/mod.c` | the mod: save reads, transition watch, alert text, events |
| `src/tables.h` | generated tables (see above) |
| `tests/test_host.c` | native ABI tests against the real DLL |
| `build.py` | local Zig build, tests, packing and installing |
| `CMakeLists.txt`, `CMakePresets.json`, `tools/pack.py`, `.github/workflows/build.yml` | Modtopia template build for all platforms |
| `sdk/` | Modtopia SDK header (MIT) |

## Notes and limits

- Game **3.0.0** only (the save offsets are for 3.0.0). Tested with Recompia 0.28.10 and Modtopia 0.12.4.
- When several Pokémon of a habitat are still unfriended, the alert names all of them rather than guessing; the game decides which one appears from weather, time of day and biome. The Pokédex-change preference narrows this to the one that actually just appeared when the game records it at the same time.
- The game's own name getter is called for names, so they follow the game's language; the English table is only a fallback.
- Table facts (habitat ↔ Pokémon, area/habitat names) come from the game's own data files; the extraction approach follows the community **Pokopia-Editor** (cycalo) and **PokoHex** (berichan) projects. The save record layout for 3.0.0 matches the community mappings in **Modtopia** (Dittobyte).
- Built with Superbot (see [Built with Superbot](#built-with-superbot) above); tested in the game on Recompia.

## Built with Superbot

The idea, the in-game testing and the decisions are the author's. The reverse engineering of the 3.0.0 save layout, the mod code (`src/mod.c`), the native test host (`tests/test_host.c`), the data extraction tools and the build/packaging scripts were written in a pair-programming session with **Superbot**, an AI assistant, working from the author's direction and test results.

MIT. Unofficial fan mod; no game files are included.
