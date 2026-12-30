# data/

Facts extracted from Pokémon Pokopia's own tables (game 3.0.0), used by `tools/gen_tables.py` to build `src/tables.h`.

| File | What | Source |
| --- | --- | --- |
| `habitat_pokemon.json` | habitat number → Pokédex slots that can appear there | game habitat table, as extracted by cycalo/Pokopia-Editor (`data/habitat_pokemon.json`) |
| `catalog_residents.bin` | u16 per Pokédex slot: resident line of the Pokémon (name id = line − 4) | cycalo/Pokopia-Editor (`data/catalog_residents.bin`), which follows PokoHex |
| `dex_en.txt` | English Pokémon names by Pokédex slot | game text table, via cycalo/Pokopia-Editor (`data/dex.txt`) |
| `habitat_en.txt` | English habitat names by habitat number | game text table, via cycalo/Pokopia-Editor (`data/habitat.txt`) |
| `area.txt` | area (stage) names by stage id | game text table, via cycalo/Pokopia-Editor (`data/area.txt`) |

These are numbers and names from the game's tables, not game files; the mod ships no game assets, models, sounds or code.
If a future game update changes a table, regenerate `src/tables.h` with `python tools/gen_tables.py`.
