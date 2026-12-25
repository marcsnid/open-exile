# Exile III → Blades of Exile conversion scripts

> **Town-exit placement rule (fixed 2026-11-16):** a town gate that leads to
> the outdoors arrives on the tile *outside* the `city_locs` entrance, one
> step in the direction of the town side the gate is on. For Fort Emergence
> that is global **(68,408)** = sector (1,8), local **(20,24)** -- not the
> entrance tile itself at (20,25). The converter derives the side from the
> town start markers, so this is a general rule, not a Fort Emergence special
> case.


These scripts read a user's own **Exile III: Ruined World** installation and
write a Blades of Exile scenario.  They contain no game assets.

```sh
# Conventional location:
./scripts/exile3/convert_exile3.sh

# Explicit paths:
./scripts/exile3/convert_exile3.sh \
  "$HOME/Downloads/Exile Anthology/Exile 3" \
  build/exile3-scenario
```

The output is a normal unpacked BoE scenario directory (`header.exs`,
`scenario.xml`, `towns/`, `out/`, ...).  It is a **v3-format scenario**:
`header.exs` says it was made by the v3 editor, and the scenario can carry a
`<ruleset>` overlay later without changing the format.

> The converted maps are **not fully correct yet**; do not treat this README's
> status table as a completeness claim.

The default template is `rsrc/scenarios/busywork`.  It supplies BoE's base
`items.xml` and `monsters.xml`; Exile III's terrain art is imported as custom
scenario graphics, and `terrain.xml` is generated with Exile III names and
pictures.  Pass `--template` to use a different BoE scenario for the item and
monster placeholders.

---

## 2026-11-16 latest notes

- `in_town_rect` is `top,left,bottom,right` like area rectangles. The old
  Windows-RECT interpretation excluded Fort Emergence’s guest quarters and
  pushed the party outdoors immediately.
- Exile terrain movement/obstacle flags are read from EXE file offset
  `0x5DC7E`; doors, portcullises, secret doors, signs and town entrances are
  built from Exile data/names.
- Overworld **Road** is Exile terrain 232/233/234 with encoded underlays:
  `232=Cave Floor`, `233=Grass`, `234=Hills`. The converter replaces the
  terrain with that underlay and adds BoE road field `&25`.
- **Walkway 245/246 is indoor brick walkway, not Road.** The two ids have
  different ground underlays: 245 is Cave Floor, 246 is Grass (confirmed by
  their corner art: cyan vs green edges). BoE `trim-for` is set to ground
  class 0 for 245 and 1 for 246, and the BoE template's real ground classes
  are preserved. This fixes stone paths over Grass drawing Cave Floor edges.
  (The old corner-remap experiment is still not used.)
- Water/lava/pit shores use BoE `trim=frills`.
- Terrain specials follow the exact-name BoE block: beds use BoE `bed` (party
  graphic changes), chests/bookshelves/dressers/cases use BoE `box`, and
  bridges, belts, waterfalls, damaging/dangerous terrain, wilderness and
  monster-block flags are preserved instead of being wiped to `none`.
  Closed doors get `step-change` with sound flag 58; open doors get
  `use-change` with sound flag 59, so opening/closing uses the door noises
  rather than the generic step sound.
- The Exile special-node action records are partly decoded.  In a `0x8005`
  record, labels `0_N` set SDF N, `1_N` give item N, and `5_N` are text
  controls; the prose is the message.  The converter emits BoE `if-sdf` /
  `give-item` / `set-sdf` / `disp-msg` chains **only for white-spot encounter
  terrain (237..242)**, which is the only place in town data where `spec_id`
  is confirmed to be a global `0x8005` node id.  Ordinary terrain specials
  (doors, levers, signs, bookshelves, walkways) also store a `spec_id` byte,
  but it is a local/terrain-owned value; feeding those through the global
  table made Fort Emergence doorways display Shayder's city-entry text.  The
  Exile item table (`0x17A13`, 59-byte records, 499 items) is written as a
  custom `items.xml`, so preset items and `give-item` actions use the real
  Exile ids.
- Town creatures are emitted. Exile monster ids are **1-based** and the name
  table is 0-based, so id N uses name N-1. The name table starts at `0x8006`
  resource 17 (nine zero padding bytes, then seven Townsperson variants), not
  resource 18; the old reader shifted every monster by seven. The converter
  maps each Exile id to the BoE monster with the matching name, so the visible
  name and the preset graphic agree.
- Monster default attitudes are now derived from the town creature records:
  for each BoE monster id, the most common Exile start attitude becomes its
  `default_attitude` in `monsters.xml`. This fixes cases where BoE's template
  attitude is wrong for Exile (Vahnatai are friendly in BoE but hostile in
  Exile), which previously made wandering/random encounters spawn friendly
  monsters. Town placements still use their own `<attitude>` values.
- Town wandering groups were already emitted, but were writing **raw Exile
  monster ids**. They now go through `mapped_monster_id()` like placed
  creatures, so town random encounters spawn the intended BoE monster.
- The 20-byte records at `OUTDOOR.DAT` `meta+0x5E` are **outdoor object
  placements** (wall paintings, crossed weapons, doors, etc.), not wandering
  monster groups.  Treating them as `<wandering>` spawned those objects as
  monsters, so they are deliberately not emitted.  Outdoor wandering and
  special-encounter ids 50..57 still need the real table decoded; town
  wandering groups are unaffected.
- Preset gold/food amounts are now written to `<charges>` from the Exile
  preset item's ability word, so chests contain the right amount.
- Later story-state town variants with only placeholder signs now borrow the
  fullest sign set from another record with the same town name.
- The broken Exile `MONST*.BMP` custom-art importer has been **removed**: the
  56x72 block is four 28x36 frames, not one large sprite, and the BMP
  background needs an alpha mask. BoE's preset sheets (1x1, proper alpha) are
  used. Invalid Exile `spec1`/`spec2` words are not written as BoE SDFs.
- Town sign text now reads the non-empty strings from the EXE town record
  instead of the first 12 entries.  The record has a fixed-size string table
  with empty padding; the old reader put the later signs on empty strings.
  Underground sign terrains now include `Runes` and `Obelisk` in the `sign`
  special.  Outdoor signs use the `0x1E716` index table and the `0x1F9E00`
  string table; clean text is written as `<sign>` nodes and `!` map features.
- NPC talk is wired from two sources.  The `0xB600` table maps talk ids 20..56
  to `0x8006` personality resources (ids 89 and above are used directly).
  The actual keyword-response nodes are in a global length-prefixed table in
  `EXILE3.EXE`; each record is
  `<header: talkid^link1^link2^type^ex0^ex1^ex2^ex3^99><text>`.  The converter
  now parses that table for every talk id used by a town and writes real
  `<node>` elements into `talkN.xml` (437 nodes across 16 towns).  Safe node
  types (regular, SDF conditions, inn, time condition, identify, enchant,
  end-fight/alarm/die, call-local/global) are translated; shop/buy/sell node
  types are skipped until Exile shop data is converted, so they cannot open
  nonexistent BoE shops.  Towns whose creatures only use event words rather
  than talk ids still have no nodes.
- White-spot special encounters (terrain 237..242) are wired through BoE's
  native `spec_enc_code` mechanism: when the town has a non-zero
  `spec_enc_code` creature group, the converter emits a `once-town-encounter`
  node with that code and a reserved one-shot SDF (nearest group if a town
  has several; the group may be placed anywhere in the town).  This covers
  **248 of 352** white spots with a combat group.  Every white spot with a
  0x8005 prose text also gets a `disp-msg` node.  Placeholders are not used.
  In the shipped data this leaves 39 tiles (five node ids: 15-18 and 26) with
  no data-backed text, creature group or wandering group; their action is in
  the still-undecoded node table, so they are intentionally left unwired.
- Town→outdoor gate events are derived from data by `build_town_exit_links()`:
  outdoor `city_locs` entrances, outdoor event text naming the town and saying
  “emerge”, and the single town special beside a start marker.  The start
  marker (N,E,S,W) tells which side of town the gate leaves through, and the
  arrival is the `city_locs` entrance stepped one tile outward in that
  direction.  Fort Emergence therefore resolves to town 21 special 11 →
  outdoor sector 73 `(20,24)` (global `(68,408)`), with the extracted “You
  emerge...” event text.  The matching outdoor event is recorded in
  `CONSUMED_OUTDOOR_EVENTS`, so the town gate is the single delivery point for
  that text and stepping onto the outdoor event tile does not show it again.
  If the gate special sits on the inward entry ray from a start marker, that
  start marker is advanced to the first walkable tile past the gate.  Fort
  Emergence's north start therefore moves from (30,4) to (30,6), beyond the
  gate at (30,5), so entering from outdoors does not immediately re-trigger
  the exit.  Ambiguous or inconsistent towns are skipped.
- Town start markers are written in Exile’s native N,E,S,W order.  BoE’s
  engine selects `start_locs[0]` for a party entering from the north side, so
  the old shifted mapping put north-gate entries on the south start tile.
- Exile bridge ids 65–70, 72 and 73 are walkable bridge decks; id 71 is Water.
  Bridges are their own connection: the converter does **not** put BoE’s
  `&25` road field on bridge tiles.  Town exits at `x == 0` or `y == 0` are no
  longer dropped.
- Outdoor text events are converted from the `0x8006` EXE resources.  Sector
  **N** uses resource **173 + N**; special id **N** uses string **N-1** after
  stripping zero padding.  The converter writes the strings and `disp-msg`
  nodes for all outdoor sectors that have matching text.  Transition/effect
  nodes beyond text are still undecoded.

---

## Current status

| Data | Status |
| --- | --- |
| Town terrain (64×64, 48×48, 32×32) | converted for slots 0–119 |
| Mapless towns (slots 120–199) | **assembled from 8×8 chunks of town 20's map** (the original game's template library) |
| Terrain graphics | imported from `TER1.BMP`..`TER5.BMP` + `TERANIM.BMP` as custom sheets |
| Town names and difficulty | converted from `EXILE3.EXE` |
| Town area descriptions and rectangles | converted |
| Town sign locations and sign texts | converted |
| Town start/exit locations | converted (N,E,S,W starts / N,S,E,W exits remapped to BoE order) |
| Door/portcullis/fragile special targets | remapped from BoE ids back to the matching Exile terrains |
| Town preset fields | **not converted** — they are invisible movement flags, not map fields |
| Town preset items | converted; gold/food amounts written to `<charges>` |
| Town creature starts (14-byte records) | emitted; Exile monster ids mapped by name to BoE ids |
| Town wandering groups | converted with Exile→BoE monster id mapping |
| Outdoor terrain (48×48 × 90 sectors) | converted |
| Outdoor sector names and area-description text | converted, including the 8 area rectangles |
| Outdoor town entrances | converted from the outdoor `exit_locs`/`exit_dests` table |
| Outdoor wandering metadata | `meta+0x5E` is object placement, not encounters; still not decoded |
| Special-node scripts (`.spec`) | decoded `0x8005` actions: set-SDF, give-item, text; portals/stairs/gates and white-spot combat encounters wired |
| Dialogue (`talkN.xml`) | personalities + keyword-response nodes parsed from the EXE talk-node table |
| Exile III terrain names/pictures | converted (terrain picture table decoded) |
| Exile III terrain blockage/special flags | blockage from Exile flags; specials/ground/sounds from the exact-name BoE block |
| Exile III monsters | names mapped to the matching BoE monster; default attitudes derived from town data; BoE preset art used (Exile art import disabled pending 1x1/alpha fix) |
| Exile III items table | names + ids converted; stats cloned from matching BoE items |
| Exile III graphics and sounds | terrain graphics imported; other art/sounds **not yet** |
| Exile III rules (spells, skills, costs, formulas) | **not yet** (BoE base ruleset) |

The demo starts in **Fort Emergence (TOWN.DAT slot 21)**.  The EXE town-name
table is not indexed directly by TOWN.DAT slot: slots 20, 39, 67, 68, 69, 83
and 112..119 are unnamed template/placeholder maps.  Slot 20 is the chunk
library/template, not Fort Emergence.  The manual's landmarks confirm slot 21:
bookshelf at (10,4), Anaximander's chair at (1,5), guest quarters at
x=57..63,y=3..18.  The new game starts at the guest-bedroom special
encounter at (61,6).

Fort Emergence's north-gate special (id 11 at (30,5)) is not hard-coded in
the converter.  It must come from the shared Exile event table, which is still
undecoded.  The ordinary south exit leads to Upper Exile, outdoor sector 89,
(36,36).

Exile III stores town start locations in **N,E,S,W** order and town exits in
**N,S,E,W** order; BoE uses **S,W,N,E** for starts and **N,W,S,E** for exits.
The converter maps both explicitly.  Towns whose exits are `(0,0)` use BoE's
default "step outside the town bounds" behaviour.  Outdoor town entrances
come from the outdoor record's real `exit_locs` / `exit_dests` table.  For
Fort Emergence Area (sector 73) that gives the original entrances at
`(12,9)`, `(20,25)` and `(33,18)`.  The ordinary south exit from Fort
Emergence is in Upper Exile sector 89 at `(36,36)`.

Exile III has **200 town slots**.  Slots 0–119 have real terrain in
`TOWN.DAT`; slots 120–199 are "outdoor towns" (small surface villages) with
a header and a 640-byte block but **no terrain**.  The original game
assembles their 48×48 map from 8×8 chunks of the **town-20 template map**
(`FUN_1038_1600`; the chunk library is loaded from TOWN.DAT slot 20 by
`FUN_1038_3f89`).  The converter reproduces that assembler, including chunk
rotation/mirroring and the ten area-fill records.  This is why the scenario
declares `num-towns=200` and why outdoor entrances with town numbers up to
177 work instead of reporting "town doesn't exist".

### Validation

The generated directory loads through the engine's XML readers.  A quick
out-of-tree check is to add a temporary Catch test that calls:

* `readScenarioFromXml`
* `readTerrainFromXml`, `readItemsFromXml`, `readMonstersFromXml`
* `readOutdoorsFromXml` + `loadOutMapData` for all 9×10 sectors
* `readTownFromXml` + `loadTownMapData` + `readDialogueFromXml` for all 120 towns

That exact test was run while developing this converter; the current output
has all 200 towns (including the 80 chunk-assembled mapless towns) and all 90
outdoor sectors load through the engine's XML readers.  It is not committed
because it depends on a local Exile III install.

In-game:

```sh
"build/cmake/bin/Blades of Exile.app/Contents/MacOS/Blades of Exile" \
  --scenario "$PWD/build/exile3-scenario" --start
```

---

## File-format notes

These notes are deliberately kept beside the parser (`exile3_format.py`)
because the formats are not documented anywhere else.  All multi-byte values
are **big-endian on disk** unless stated otherwise.

### TOWN.DAT

Flat array of 200 slots.  Record size is hard-coded by slot index:

| Slots | Record size | Map | Area rects | Creatures | Lighting rows |
| --- | ---: | ---: | ---: | ---: | ---: |
| 0–39 | 6962 | 64×64 | 12 | 60 | 8 |
| 40–79 | 4590 | 48×48 | 10 | 40 | 6 |
| 80–119 | 2782 | 32×32 | 4 | 30 | 4 |
| 120–199 | 1698 | 48×48 assembled | 10 area-fill records | 30 | 0 |

Each record is:

```
0x000  town header (1058 bytes = 0x422)
0x422  size-specific block
```

The game seeks to `town_start = sum(previous record sizes)`, reads 1058 bytes
into memory, byte-swaps selected 16-bit fields, then reads the size-specific
block.  The reconstructed header layout is:

```
0x000  int16    town_chop_time
0x002  int16    town_chop_key
0x004  u8[4][4] wandering monster lists
0x014  loc[4]   wandering_locs
0x01C  loc[40]  special_locs
0x06C  u8[40]   spec_id
0x094  loc[12]  sign_locs
0x0AC  int16    lighting type (0 lit, 1 dark, 2 drains, 3 none)
0x0AE  loc[4]   start_locs (south, west, north, east)
0x0B6  int16[4] exit_specs
0x0BE  loc[4]   exit_locs (north, west, south, east)
0x0C6  rect     in_town_rect (top,left,bottom,right)
0x0CE  item[64] preset items (10 bytes each)
0x34E  int16    max_num_monst (not used by converter)
0x350  int16    unused
0x354  field[50] preset fields (int16 type, loc)
0x41C  int16    spec_on_entry
0x41E  int16    spec_on_entry_if_dead
0x420  int16    header difficulty (unused; EXE's string is authoritative)
```

Size-specific block:

```
terrain[dim][dim]                (x-major: terrain[x][y], x is the slow index)
rect[rect_count]                 (8 bytes each, top,left,bottom,right)
char[rect_count][30]             (area description strings)
creature_start[creature_count]   (14 bytes each)
u8[dim][lighting_rows]           (lighting)
```

Two orientation details matter a lot:

* **Terrain is x-major and starts at file offset 0x422.**  The first `dim`
  bytes of the terrain block are `x=0, y=0..dim-1`, not a row of `y=0`.
  Reading from offset 0 reads the town header instead of the map.
* **Town and outdoor area rectangles are `top, left, bottom, right`.**  The
  raw Guest Quarters rect in Fort Emergence is `(3,57,18,63)` and covers
  x=57..63, y=3..18.  `in_town_rect` uses the same `top, left, bottom, right` order.

`creature_start` (14 bytes, Exile III order):

```
u8 number             monster id
u8 start_attitude     0 docile, 1 hostile-a, 2 friendly, 3 hostile-b
u8 x, u8 y
u8 mobile
u8 time_flag
u8 extra1, u8 extra2
u8 spec_enc_code
u8 time_code
int16 spec1           (big-endian in the file)
int16 spec2           (big-endian in the file)
```

Note: the two big-endian words are at offsets +10 and +12, not +8 and +10
as in BoE's legacy record.  The old parser had `spec1`/`spec2` shifted by two
bytes; the loader at `FUN_1038_1e1c` swaps +10 and +12.

### Mapless towns (slots 120–199)

The 640-byte block after the 0x422-byte header that begins at file offset
0x422 is:

```
+0x000  30 creature starts (14 bytes each)
+0x1A4  15 chunk placements (8 bytes each)
+0x21C  10 area records (8-byte rect + terrain byte + mode byte)
```

Chunk placement (big-endian int16 fields):

```
int16 chunk         0..63; 70 = skip
int16 flag
 u8   rotation      0..3 = rotate; 4..7 = mirror rows then rotate
 u8   unused
 u8   x, u8 y       destination chunk origin in the 48×48 map
```

The chunk library is the 64×64 terrain of TOWN.DAT slot 20.  Chunk `c`
occupies rows `(c % 8) * 8 .. +8` and columns `(c // 8) * 8 .. +8`.  Tiles
0..4 are transparent (the default grass fill shows through).  Area records
are applied **before** the chunks; mode 0 fills the whole rect, mode 1 fills
only its border.  The assembler rotates directional terrain pieces with the
game's four 4-cycles and its mirror/rotation swap pairs.

`preset_item` (10 bytes):

```
loc           x,y
int16 code
int16 ability
u8 charges
u8 always_there
u8 property
u8 contained
```

`preset_field` (4 bytes):

```
int16 field_type
loc   x,y
```

The 12/10/4 area rectangles are followed by the same number of 30-byte
description strings.  For big towns the game only copies 10 descriptions, but
the extra two strings are still present (usually empty).

### OUTDOOR.DAT

90 fixed records of 3220 bytes:

```
0x000  terrain[48][48]    2304 bytes
0x900  metadata            916 bytes
```

Fields extracted today:

```
meta + 262  char[8][30]  area description strings
meta + 502  char[30]     sector name
```

The rest of the metadata is close to BoE's legacy outdoor record
(special locations, town exits, sign locations, wandering encounters), but the
exact Exile III offsets have not been proven yet.  Do not guess: the
converter currently leaves those features out.

The 90 sectors form a **9-wide × 10-tall** world, row-major.  That is why the
scenario uses `out-width=9`, `out-height=10` and file names `outX~Y`.

### EXILE3.EXE string tables

The executable stores several tables as 1-byte-length-prefixed strings.

**Terrain names**: start at the first `0x0A "Cave Floor"`.  There are 256
entries.  Some entries are separated by NUL padding, so skip NULs between
entries.  This list is the key to mapping Exile III terrain ids onto BoE ids.

**Town strings**: the table starts at the first `0x07 "Krizsan"`.  Each town
record begins with:

```
name (length-prefixed)
difficulty (length-prefixed decimal, e.g. "2", "10", "120")
"" (length 0)
"" (length 0)
...sign strings (length-prefixed; may be empty)...
```

The record runs until the next `name/difficulty/empty/empty` pattern.  This
yields 161 named records in the shipped build; the first 120 correspond to the
map-bearing town slots.  `TOWN.DAT` itself does **not** store town names.

The sign strings are assigned to the town's 12 sign locations in order.  Some
strings contain `|` for line breaks.

### Terrain mapping

Exile III terrain ids 0–78 line up almost exactly with BoE's terrain table
(Cave Floor, Grass, Cave Wall, Mountains, Hills, Water, Bridges, Lava, ...).
After that the tables diverge (Exile III 79 is Rubble; BoE 79 is Road).  The
converter maps by normalized terrain name, preferring the same index when
names match and falling back to the same number or grass when they do not.
`terrain-map.json` records the behaviour mapping used.  The scenario's
`terrain.xml` uses the original Exile III names and pictures (custom graphics
`1000 + id`), while blockage/special/trim are copied from the closest BoE
terrain for each id.  The converter maps by
**semantic name**, not by raw numeric id, and then applies explicit overrides
for the ids where BoE has several similarly-named variants.  For example:

* Exile III `Wall w. Door` variants map to BoE's door family rather than all
  collapsing to one door.
* Exile III `Wall w. Sign` maps to a wall; the sign is placed as a map feature.
* `Sign` and `Sign on Grass` map to their background terrain (cave floor /
  grass); the sign is placed as a map feature.
* `Special Encounter` terrain maps to grass while specials are not converted.
* `Townsperson` maps to grass.

### Terrain pictures (EXILE3.EXE 0x00B6A0)

The terrain-id -> picture-index table is a 256-entry array of little-endian
16-bit values at `EXILE3.EXE` file offset **0x00B6A0** (segment `10F8:00A0`).
It is not the table at 0x1EA68 or 0x1F000; those are animation/map tables.
The real one is used by the map renderer:

```
FUN_1048_2F5F  reads terrain[x][y]
  -> FUN_1048_2A2A(terrain)   indexes 10F8:00A0
     -> FUN_1048_2825(graphic) queues graphics for loading
        -> FUN_1048_3200      loads the matching TER*.BMP sheet
```

Values below 300 are flat tile numbers in `TER1.BMP`..`TER5.BMP`:

| Value | Sheet | Tile |
| --- | --- | --- |
| 0–49 | `TER1.BMP` | value |
| 50–99 | `TER2.BMP` | value − 50 |
| 100–149 | `TER3.BMP` | value − 100 |
| 150–199 | `TER4.BMP` | value − 150 |
| 200–249 | `TER5.BMP` | value − 200 (TER5 has 40 tiles) |

Values 300+ are four-frame animation groups in `TERANIM.BMP`.  The first
frame of group `g = value − 300` is:

```
row  = g % 5
col  = (g // 5) * 4
tile = row * 12 + col          # TERANIM.BMP is 12 tiles wide
```

The game forms the other frames by adding 800/900/1000 to the value.  The
converter uses the first frame as a deterministic static picture.  For
example terrain 75 (`Lava`) -> 304 -> `TERANIM.BMP` tile 48 (the dark red
lava frame), and terrain 50 (`Water`) -> 46 -> `TER1.BMP` tile 46.

The converter writes the selected tile into BoE custom-graphics slot
`terrain_id`, so `terrain.xml` keeps using `picture = 1000 + terrain_id`.
`terrain-map.json` records both the raw table and the resolved
`sheet:tile` for every terrain id.  Sanity anchors checked at load time:
`0->0`, `2->2`, `50->46`, `75->304`, `100->88`, `232->202`.

Terrain behaviour now comes from Exile III's own 256-byte movement/obstacle
class table at `EXILE3.EXE` file offset `0x5DC7E` (DGROUP `0x1170:0x1C7E`).
Values 0–2 are walkable, 3 is water, 4 is a blocking object/closed portcullis,
and 5 is a wall/solid object.  Door, portcullis, secret-door and cracked-wall
specials are derived from the Exile terrain names.  Outdoor town-entrance
terrains get BoE's `town` special, and sign terrains get BoE's `sign` special.

Outdoor sign locations are **not** written yet.  Exile III's outdoor sign
strings have not been decoded, and writing a placeholder (`Sign`) would put
text into the scenario that the original data does not contain.  The outdoor
sign locations are still parsed so the real strings can be attached once
their source is found.

---

## Next decoding targets

1. **Outdoor metadata (remaining fields).**  The 916-byte metadata block's
   town-entrance, sign, area-description and name offsets are decoded.  The
   wandering/special-encounter records and the special-node arrays still need
   mapping.
2. **Special nodes.**  Exile III specials are the same conceptual system as
   BoE's.  We need the town/outdoor special node arrays and the string table
   so `.spec` files can be generated instead of left empty.
3. **Dialogue.**  Exile III talk nodes are in the town data block; the BoE
   `talkN.xml` schema is already known (`personality`, `node`, `keyword`,
   `type`, `param`, `text`).
4. **Monster/item/terrain tables.**  These live in `EXILE3.EXE`'s data
   segment.  Terrain pictures are decoded (see above); terrain behaviour
   flags, monsters and items are still placeholders.  Creature and item
   emission is deliberately disabled until those tables are decoded, because
   raw Exile ids do not mean the same thing in BoE.  Once extracted, they can
   become a `game.json` + `ruleset.xml` profile, or a scenario-carried
   `<ruleset>` overlay.
5. **Exile I and II.**  The anthology copies in
   `~/Downloads/Exile Anthology/Exile` and `.../Exile 2` only contain
   `INSTALL.EXE` (a Win16 self-extracting installer), not the installed game
   data.  `7zz` and `unar` do not recognize the installer format.  Extract it
   by running the installer under a Win16/Windows 3.1/95 environment (DOSBox,
   Wine, a VM), or reverse the installer.  Once `TOWN.DAT`/`OUTDOOR.DAT` are
   available, they are expected to be earlier variants of the Exile III
   formats, but that is unverified.

## v3 scenario vs. rules engine

Almost everything above is scenario data, so v3 scenarios are the right
container: maps, town headers, creature starts, specials and dialogue all have
first-class scenario representations.  The parts that are **rules** rather
than scenario data are Exile III's spell/skill lists, item categories,
monster ability definitions and combat tables.  The engine already supports
layering a scenario `<ruleset>` over the game profile, and a per-game
`game.json` + `ruleset.xml` profile.  Try those first.

If a difference cannot be expressed as a ruleset overlay (for example, a
different spell-slot count or a combat formula that is not a data field), stop
and discuss a rules-engine change before implementing it.
