# Plan: NPC defences and buildings, Raid Mode, DEMO-play, emotes, world generation

Seven updates asked for on 18 December 2026. **All seven parts are built (each section says what is done and what is left).** Each part says what exists today (with the files),
what would change, which code is reused rather than rewritten, and how it is tested (every test 3 real minutes at most).
Questions are at the end.

| # | Part | What you get | Mostly reuses | Size |
|---|---|---|---|---|
| 1 | Freeplay perimeters and defences | Each faction's own guard and military share back; a premade defence kit at the Perimeter (gatehouse, corner Watchtowers, Guard Posts) | `perimeterHour`, `gates.cpp` duties, `npc_roles.cpp` | small |
| 2 | 64 building types | 64 premade plans, 8 shapes x 8 purposes, 5x5 to 20x20, as ordinary `.blueprint` files you can open and edit | The raid town's building generator (`designCityBase`), `build_plan.cpp` files | medium (mostly moved code) |
| 3 | Smart NPC building | Builds what the faction needs; fits its own custom buildings where no premade one fits; raid lessons as rules; repairs after raids | `npcBuilderSystem`, `roomsOf`, `keptBaseSystem`'s rules, `planBombsToCore` | large |
| 4 | Raid Mode | A title-screen mode: the town, your raiders, a time limit, loot to the Raider Barrel, a score, high scores | The `raid.city` test's set-up, `raid.cpp`, the Raider Barrel prop, `valueOf` | large |
| 5 | DEMO-play | A Faction setting: Off / Non-military / Whole faction, in Freeplay and Raid Mode | The NPC systems themselves, one switch instead of ~15 "not yours" checks; the Faction tab's rule rows | medium |
| 6 | Emotes | All 43 repainted with ComfyUI, inside one fixed bubble (white fill, thick black outline) | `make_items_ai.py`'s ComfyUI client, `drawEmotes` | medium (GPU time) |
| 7 | World generation | Eight new map styles made by math (one a black Dungeon Cavern), sliders named per style, painting on the map before the Map Editor | `styledHeight` and its helpers, the theme presets, the World Generation tabs | large |

---

## 1. Freeplay NPC perimeters and defences

### Was the old behaviour overwritten by the raid work?

Not by the raid work. I compared the code of 17 November (commit 70e11ef) with today:

- **`npc_builders.cpp`** (the Perimeter, `perimeterHour`, and the houses, `npcBuilderSystem`): the raid commits of 17 December only
  added to it. Trees and stumps in a piece's way are now marked to fell instead of removed; while a ring is open it is looked at
  every quarter hour instead of every hour; and a test-only switch (`NpcOwnPlansOnly`) lets the raid tests' factions skip it. The
  Perimeter rules themselves are unchanged: a ring round the claim, the Gate first on a side that can be walked out of, what is in
  the way cleared, four Slopes up to the walkway, a new ring when the claim grows, the old inner ring taken down.
- **`building.cpp`**: the raid work changed what pieces can take (stone 1.5x wood became 2x, iron 2x became 2.5x), made floors
  breakable and able to fall, and let Bombs hurt Perimeter pieces. Nothing about how NPCs build.
- **One earlier change did flatten NPC defences.** On 17 November the Scenario Editor commit (0cc6107) took each faction's
  `fortified=` and `military=` shares out of `data/factions.txt`. Since then every NPC faction has the same 23% Fortified and 10%
  military. Before, they differed a lot:

  | Faction | Fortified (guards on the Perimeter) | Military (roaming) |
  |---|---|---|
  | Thicket | 40% | 10% |
  | Umber | 35% | 25% |
  | Dawn, Glacier | 30% | 10%, 20% |
  | Jade, Tidal, Cobalt | 25% | 20%, 25%, 40% |
  | Amber, Verdant, Mystic | 20% | 20%, 15%, 30% |
  | Solar, Veil, Blossom | 15% | 30%, 10%, 20% |
  | Ember, Zephyr, Garnet | 10% | 50%, 40%, 60% |

  That is the likeliest "it used to be better": the guard-heavy factions used to hold their walls with two or three times the
  guards, and the warlike ones used to roam with five or six times the soldiers.
- **What never existed:** NPC factions have never placed Watchtowers or Guard Posts (searched the whole history). Those are yours
  only. The gates code already gives an NPC faction's Fortified a Guard Post to stand at if the faction owns one
  (`gates.cpp`, posts of every faction with an Altar), so the only thing missing is NPCs placing them.

### What Freeplay NPC factions build today (measured)

A Freeplay game on the first map, the Outpost scenario, at x8 (`freeplay 0`, `gamespeed 8`, `builds`). Pieces each faction
owns; Perimeter 1 means its ring is whole, built and has a Gate, 2 open:

| Faction | Claim | Perimeter at hour 20 | Perimeter Walls h20 / h35 | Foundation tiles h20 / h35 | Walls (houses) h20 / h35 |
|---|---|---|---|---|---|
| 100 Ember | 27 | open | 78 / 78 | 90 / 90 | 40 / 40 |
| 101 Solar | 27 | whole | 78 / 78 | 16 / 16 | 11 / 11 |
| 102 Amber | 29 | whole | 78 / 78 | 25 / 25 | 18 / 18 |
| 103 Dawn | 27 | whole | 78 / 78 | 16 / 16 | 11 / 11 |
| 104 Umber | 33 | whole | 78 / 78 | 96 / 96 | 59 / 59 |
| 105 Thicket | 27 | whole | 78 / 78 | 53 / 53 | 30 / 30 |
| 106 Verdant | 27 | whole | 78 / 78 | 81 / 81 | 36 / 36 |
| 107 Jade | 29 | open | 94 / 94 | 50 / 50 | 33 / 33 |
| 108 Tidal | 27 | open | 86 / 86 | 90 / 90 | 40 / 40 |
| 109 Glacier | 27 | whole | 86 / 86 | 16 / 16 | 11 / 11 |
| 110 Zephyr | 27 | open | 86 / 86 | 53 / 53 | 30 / 30 |
| 111 Cobalt | 27 | open | 35 / 73 | 65 / 65 | 25 / 25 |
| 112 Mystic | 29 | open | 36 / 85 | 74 / 74 | 32 / 32 |
| 114 Garnet | 31 to 35 | none yet (base first) | 0 / 0 | 59 / 100 | 40 / 66 |
| 115 Blossom | 33 to 35 | none yet | 0 / 0 | 88 / 125 | 55 / 74 |

**What this shows: NPC building stops after the first day.** Between game hour 20 and hour 35, 11 of the 15 factions (100 to
110) built nothing at all: four of them with their Perimeter still open, seven with it whole and only one or two small houses.
No faction placed a Watchtower or a Guard Post. Finding and fixing this stall is the first step below. Suspects: since 17
December a ring piece with a tree in its spot waits for the citizens to fell the tree (`markToFell`) instead of the tree being
removed, and if they never get to it the ring stays open, and under the Perimeter-first rule nothing else is begun; the stores
running out of wood; or the builders' tasks not picking the blueprints up. The seven with whole rings point at more than the
trees.

### The plan

0. **Find and fix the stall.** `builds` gains, for each faction, its blueprints waiting, trees marked to fell, wood and stone in
   its stores, and its units by role. With those numbers the cause is fixed in the simulation (`npc_builders.cpp`, `felling.cpp`,
   the citizens' tasks), so real games get it, never in test-only code. The measure: in the same 2.5-minute run, every faction
   keeps building between hour 20 and hour 35, and every Perimeter is whole by hour 35.
1. **Each faction's character back.** Restore the 17 November `fortified=`/`military=` values in `data/factions.txt`. The defaults
   for a faction with none (and your own) stay 23 / 10, the Siege rounds' best.
2. **A premade defence kit**, laid by `perimeterHour` once a ring is whole and has its Gate:
   - **Gatehouse**: a small walled building on the inside of each Gate, an airlock: an outer door and an inner door at least 3
     tiles apart (one Bomb blast never opens both, from the raid tests), a Trap one tile inside the outer door, a Guard Post
     inside. It is a plan file (`MAP/BLUEPRINT/Gatehouse.blueprint`), so it is premade and editable in Building Blueprints, and it
     is placed with the same code as the houses (`placePlanAll`, `PlanSite`), turned to face the Gate (`gateOutward`).
   - **Watchtowers at the ring's corners** (the prop exists: one unit occupies it, out of melee reach, and shoots). New: a
     `TowerDuty` for the Fortified, the way `GuardPostDuty` works, so NPC guards climb them.
   - **Guard Posts**: one inside each Gate and one at each Watchtower's foot. `gates.cpp` already sends NPC Fortified to them.
   - **Stone on the Gate first** (the raid tests' second-best stone plan was "the Gate").
   - **A second ring for a faction that was raided or is at war**, 2 tiles outside the first (corridors at least 2 wide, so one
     blast never reaches both rings). `perimeterHour` already makes a new ring when the claim grows; this adds a reason to.
   - Each piece goes through `perimeterHour`'s own `place()`, which already clears what is in the way, marks trees to fell and
     checks the spot, so the kit needs no placement code of its own.
3. **Measuring**: the control commands added while looking into this (`freeplay N` starts a Freeplay game on map N, `gamespeed N`
   sets the Speed tab, `builds` reports each faction's claim, Perimeter state and pieces) stay, for this and later checks.

**Tests** (3 minutes each): a Freeplay game at x8 for 2.5 real minutes (about 35 game hours), `builds` before and after; the Debug
Room Siege scene once, to see that the kit's towers are manned and the gatehouse holds the boss at the airlock.

### Done so far

Measured each time on the first Freeplay map at x8 (`freeplay 0`, `gamespeed 8`, `builds` at game hours 21 and 35):

- **The stall (step 0).** Three causes, all fixed in the simulation:
  - *No wood.* The stores ran dry and nobody cut more. NPC citizens now Auto-Harvest trees, boulders and ore
    (`behavior_groups.cpp`), out to 40 tiles past their claim, never in another faction's claim or at another's marked trees
    (`automation.cpp`, `harvestTarget`). The Perimeter and the next house switch to stone when wood runs low and stone is in store
    (`npc_builders.cpp`).
  - *Floors falling as they were laid.* The collapse check counted floors not built yet, so every house with an upper floor lost
    it at once. Since 17 December (commit 032f635) nothing stopped it. Now an unbuilt floor never falls, and it carries the hold
    to the finished tiles beside it, as scaffolding would, so a tile finished in the middle of a floor stands (`building.cpp`,
    `collapseCheck`). "Part of a floor falls in" went from 47 to 51 messages a run to none.
  - *Build Priority was a bar, not an order.* Builders now take the prioritised piece in a second pass (`building.cpp`).
  - Result: every faction keeps building between hours 21 and 35; upper floors stand (47 to 153 tiles a faction, against 1 to 7).
- **Bedrolls.** A claim lays all the bedrolls it lacks at once (yours too), at most one for each of the faction's units across
  all its claims. A unit asleep on the ground gets up for a free bed it can reach (every 5 s), and shows the Sleeping emote.
  No unit slept on the ground in the last runs.
- **Step 1**: the 17 November shares are back in `data/factions.txt`.
- **Step 2, the kit, in part.** Once a ring is whole, built, gated and secure, `perimeterHour` lays a Guard Post inside each Gate,
  a Watchtower just inside each of the ring's four diagonal corners, and a Guard Post at each tower's foot, at most two waiting at
  a time (`layDefences`). The Gate is of stone when the stores hold enough. Fortified who shoot man the towers (`TowerDuty`, before
  the posts; one at a post moves to an empty tower). Measured: no NPC guard could shoot, because an NPC sheds weight at spawn from
  the last inventory slots first, so an armoured archer lost all its arrows and kept the bow. Archers now keep their arrows at
  spawn (`unit_spawn.cpp`), and a faction with an empty tower and no archer arms a guard once an hour: a Short Bow and 20 Wood
  Arrows, paid for at the recipes' cost (5 Wood Logs) from its stores (`gates.cpp`, `armForTower`). Measured again: arming was
  tried every hour but the stores held no logs, because builders spend each log as it comes in. While a tower waits for a guard,
  the builders now leave the 5 logs in store (`TowerArming::keep`): by hour 30, 8 guards armed instead of 2, one faction with all 4
  towers on duty. A tower guard is never also handed a post (it went back and forth between them). Still to do: the gatehouse
  plan, and the second ring.
- **The feed.** The same message again among the last six of its kind is one line with a count ("A Bedroll is finished (x26)")
  instead of a new line each time (`game_log.cpp`).
- **Ore** is a quarter of the boulders (179 to 729), seed-safe (see part 7).
- The `builds` report gained the resource nodes, the alarm, the defences and the duties; `logcount` counts feed messages and
  names the most said; `key` presses a key.

---

## 2. 64 building types

### What exists

- `MAP/BLUEPRINT` has 6 hand-made plans (Armory, Barracks, Inn, Kitchen, Shed, Tower). NPC factions pick one at random.
- **The raid town already makes 64 buildings**: `designCityBase` in `base_design.cpp` (the `raid.city` test). Its `building`
  code makes 8 shapes (box, L, T, U, cross, circle, oval, two ovals run together), 5x5 to 20x20, inner walls with doors in the
  bigger ones, 1 to 3 storeys with ladders, a Wall Torch in every room and by every outer door, seats turned to face a table, and
  contents by kind (store, vault, armory, barracks, workshop, hall, pantry, decoy). But it is a lambda inside the town function,
  random for each seed, and its kinds are for raiding, not for living in.
- `rooms.h` (`roomsOf`) already names rooms by what stands in them: bedroom, barracks, kitchen, forge, bath, workshop, study,
  training room, storeroom, great hall.

### The catalog: 8 shapes x 8 purposes = 64

Shapes: **Box, L, T, U, Cross, Round, Oval, Twin** (two ovals), the town generator's own eight, and since 2026-12-18 a ninth, **Compound**
(72 buildings): a few circles and rectangles run together, each one rolled from its seed: a rotunda with a smaller one at its front,
a keep with towers on its back corners and a porch, a wing run into a rotunda, a square with a round tower at each corner, a long
hall round in the middle and at both ends, two rotundas joined by a hall, or a cluster grown one shape at a time on the edge of the
last; mirrored half the time, only its biggest joined part kept, moved up to the road. It takes a box of 12x10 or more; the town
rolls it one time in six, and NPC builders may pick it for long or square sites.

| Purpose | What is inside (so `roomsOf` names each room what it is for) | Sizes | Storeys |
|---|---|---|---|
| Cottage | 2 to 4 beds, a table and seats, a chest | 5x5 to 11x11 | 1 to 2 |
| Barracks | 8 to 16 beds, end tables, a Weapon Rack | 9x9 to 16x16 | 1 to 2 |
| Kitchen | a Stove, a Food Pantry, tables and seats | 7x7 to 13x13 | 1 |
| Great Hall | long tables, benches, Standing Torches | 12x12 to 20x20 | 1 |
| Storehouse | barrels, wood and stone stockpiles, cut into rooms | 7x7 to 16x16 | 1 to 3 |
| Vault | loot in rooms behind their own doors, upstairs, Traps (the raid lessons, part 3) | 9x9 to 16x16 | 2 to 3 |
| Workshop | a Forge, a Bomb Machine, crafting benches, a Research Table | 8x8 to 14x14 | 1 to 2 |
| Guardhouse | beds for the Fortified, Weapon Racks, Armor Stands, a lookout floor | 6x6 to 12x12 | 2 |

Each of the 64 gets a fixed size inside its purpose's range that its shape needs (the generator's own limits: a cross needs
11x11, a U 13x8, a T 11x8, an L 8x8, round and oval 7x7, twin 12x8), so they also differ in footprint. Names read "L Cottage",
"Cross Great Hall", "Twin Vault".

### How, reusing the town's code

1. **Move, don't rewrite.** The town's `building` lambda becomes its own function in a new sim file, `building_designs.cpp`:
   `designBuilding(const BuildingGenes&)` returns a `BuildPlan`. Genes: shape, purpose, width, depth, storeys, seed, and the raid
   lesson switches of part 3. `designCityBase` then calls it, its kinds mapped onto purposes (store to Storehouse, vault to Vault,
   barracks to Barracks, ...), so the town keeps working and gets every later improvement too.
2. The town's `switch (kind)` of contents becomes a table per purpose: what goes along the walls, what in the middle, what upstairs.
3. **Ordinary plan files.** A control command (`catalog write`) writes the 64 as `.blueprint` files with `writePlanFile`
   (`MAP/BLUEPRINT/Catalog L Cottage.blueprint`, ...). They are made once and shipped in the repo. They open in Building
   Blueprints like any plan, so any of them can be changed by hand, and NPC factions read them as they read today's 6. The
   blueprint rules hold: a foundation of at least 3x3, a door on the ground floor, at most 64x64 tiles and 8 floors; any prop key
   is allowed, so furniture goes in the plan.
4. **Seeing them**: the Debug Room's Buildings scene gets a Catalog view that sets all 64 out, built (`buildPlanNow`), in rows.

**Tests**: a `catalog` case in the Tests scene: all 64 stand complete, `roomsOf` finds the rooms each purpose promises, and every
room has a way out (`connectRooms` leaves none shut in). Then `KOBOLD_CAPTURE=buildings` for a few pictures.

### Done so far

- **One designer, used by both.** `designBuilding` (`building_designs.cpp`) is the only building designer: the raid town
  (`designCityBase`) and the catalog both call it, so whatever improves one improves the other. Nothing is copied. Its regular
  behaviour now, for both:
  - Inner walls with their doors on every storey (upstairs used to be one open floor), laid before the doors out, so a door out
    always opens onto floor. (Laid after them, two inner walls could cross beside a door and wall its inside tile in: a door out into
    a closet, shut in altogether upstairs.)
  - Every floor held up. A floor tile more than `FLOOR_SPAN` (4) tiles from a wall under it falls in, so where tiles are out of
    reach a pillar (a lone wall tile in open floor) goes up under them. A Great Hall has no inner walls and stands on pillars.
  - Ladders against a wall (not a door), with a tile of floor in front where the climb starts and ends, toward the back; failing
    that, in open floor. Two storeys need one ladder; more take two side by side, by turns, so none stands in the opening another
    comes up through.
  - Furniture room by room, so each room is what the purpose needs (`roomsOf` names it): things along the walls facing into the room;
    tables in the middle with their seats facing them; long tables with benches on both sides in a Great Hall, Standing Torches
    clear of them. A purpose's key pieces (Forge, Stove, crafting benches, Research Table, chest, racks, stockpiles) go to the next
    room with space rather than being left out. Tiles inside doors and round ladders are kept clear only on the storeys that need
    them.
  - A Wall Torch in every room on every storey.
  - The town keeps its own 8 kinds; the catalog adds Cottage, Kitchen and Guardhouse. The town changed with all this, as it should
    (`cityhash 7`: 18,915 pieces and 236 doors before; now 20,898 pieces, 298 doors and 987 barrels, no floor tile unheld,
    hash 5bfebade50db4c93).
- **The catalog**: 8 purposes x 8 shapes (Box, L, T, U, Cross, Round, Oval, Twin), each at its own size inside its purpose's range,
  from the 6x6 Box Cottage to the 19x19 Cross Great Hall, 1 to 3 storeys, named "Catalog L Cottage" and so on (`buildingCatalog`,
  `catalogPlan`, `catalogLayout`).
- **Seeing them**: the Debug Room's Buildings scene sets all 64 out finished in rows south of the saved plans, a view per row
  (`catalog_cottage` to `catalog_guardhouse`). Control commands: `catalog` (a line each: size, storeys, pieces, doors, pillars,
  floor tiles unheld, furniture), `catalog show <name>` (one building as a text map, storey by storey), `catalog write` (the plan
  files), and `lookat <x> <z>` (the Debug Room camera on a tile, cut away to the ground floor when it is in a building).
- **Test** `building.catalog` passes: 64 of 64 buildings have the rooms their purpose promises; all 244 rooms lit; every building
  has its storeys; no piece missed; all 9,944 floor tiles stand after the game's own collapse look; no door had to be added to
  reach a room.
- **Claims sized for the catalog**: an Altar's claim now starts at a radius of 32 tiles, not 25 (`CLAIM_RADIUS`), still growing 2
  a finished building. NPC builders keep every corner of a building 7 tiles inside the Perimeter ring, which starts at the claim's
  edge and moves out only once the claim has grown 8 past it. At 25 that left 18 tiles: the L and Cross Great Halls could not be
  placed at all, and a town of every purpose at a middle size (two Cottages and seven others) stalled at about 3 buildings, too few
  for the claim to grow past its ring. A simulation of the builders' own placement (random spots, a tile between buildings, the
  growth and the ring moving out), 60 runs at each radius, buildings up of 9: 25 gave 3.3, 28 gave 5.1, 30 gave 7.0, 32 gave 8.8
  (the whole town in 47 runs), 35 gave 8.9 (57 runs) for twice the land of 25. Factions are placed further apart to match (twice
  the radius and 6). Altar claims of two factions never overlap: in a save or level from before, Altars nearer than two claims now
  reach give up their overlap in proportion to their size (`computeClaims`).
- **The plan files are not shipped**, on purpose: NPC builders make a catalog plan in memory from the designer by its name
  (`catalogPlanNamed`), so the catalog never goes stale when the designer improves (a file of the same name in `MAP/BLUEPRINT` would
  win over it). `catalog write` writes them, for anyone who wants to edit one by hand.

---

## 3. Smart NPC building

### What exists

`npcBuilderSystem`: every 10 s an NPC faction with an Altar may start one building: 3 of wood, then 2 of stone and 1 of metal, 6
at most. It picks **a plan at random** from `MAP/BLUEPRINT`, tries 48 spots and 4 turns in its claim, and lays the whole plan as
auto-placed blueprints that go up stage by stage (`PlanSite`). A building stuck 10 game days is condemned and pulled down. It does
not look at what the faction needs, and **nothing rebuilds what raiders break**: the raid bases' keeper (`keptBaseSystem`) does,
but only for the Debug Room's test bases.

### Needs first

Every look, the first need that is not met decides the purpose:

| Need | Measured by | Builds |
|---|---|---|
| Loot safety | raided in the last 3 game days (`RaidState` hauls, `BrokenTally`), or at war with a faction carrying Bombs, and loot stored outside a Vault | Vault |
| Beds | more units than beds and bedrolls under a roof | Cottage (under 12 units) or Barracks |
| Food | no kitchen room | Kitchen |
| Storage | stores more than 80% full | Storehouse |
| Guards | Fortified, and no Guardhouse within 12 tiles of a Gate | Guardhouse |
| Crafting | ore, ingots or Sulfur in stock, and no forge or workshop room | Workshop |
| Gathering | 20 or more units and no great hall | Great Hall |

The limit grows with the faction: one building for each 4 units instead of always 6, while the claim has room. The claim still
grows by 2 for each complete building.

### Premade first, custom when nothing fits

- **Premade**: of the plans of the needed purpose (the catalog's, and any hand-made plan given that purpose), the biggest that
  fits a free spot in the claim, found the same way as now (48 spots, 4 turns, `planFoundationFits`).
- **Custom**: when none fits, the faction makes its own: `designBuilding` for that purpose, sized to the largest free box it found,
  in a shape that suits the box (a long narrow gap gets a box or an oval, a wide square one a cross or a U). It is checked before
  it is laid: every room has a way out (`connectRooms`), no two doors in one blast, and a Vault must take at least as many Bombs to
  reach its loot (`planBombsToCore`) as the premade Vault of its size, or it is not used. A custom plan is saved as its genes, one
  short line in `PlanSite` (it is made again the same way on loading), so the save only gains a word.

### What the raid tests taught, used as rules

From docs/raid-defense.md and the tournament's lessons (`control/raid-lessons.txt`, 4 generations; items missed, fewer is better).
Each number comes from only 2 to 4 designs, so these are good hints rather than proof.

| Lesson | Evidence | Where it goes |
|---|---|---|
| Rooms, not halls: a base cut into rooms, each behind its own door | 1,297 to 3,559 items missed against about 4,400 | Vault and Storehouse: inner walls make rooms, loot one barrel to a room, the deepest first |
| No two doors in one blast | a blast is 3x3; 4 Bombs open a wooden door | `designBuilding`: doors at least 3 tiles apart (the town's rule is 2) |
| Corridors at least 2 tiles between walls | a blast reaches 1 tile | Vault layouts; the second Perimeter ring |
| Stone first on the outer walls or the Gate | 1,696 to 3,112 against about 4,400 with no stone plan | Vault and Guardhouse outer walls, and the Perimeter Gate, get stone first |
| A breach mended one material tougher, and a Trap put inside it | about 2,450 against 4,380 | repairs, below |
| Walls before doors when mending | 3,020 against 4,139 | repairs |
| Loot away from outer walls, and upstairs | a blast reaches one floor up | Vault: loot upstairs, the ladder inside |
| Upper floors held by inner walls | a floor tile more than 4 tiles from what holds it falls | `designBuilding` checks `FLOOR_SPAN` |
| A Perimeter did not pay for itself against bombers | 3,700 against 4,370 | kept anyway: in Freeplay it stops beasts and raiders on foot; only its Gate gets stone first |

### Repairs

The keeper's rules move out of `keptBaseSystem` into shared functions, used by the tests and by `npcBuilderSystem`: once a game
hour, each NPC building's `PlanSite` is compared with its plan, and a piece that is gone (broken by Bombs or blows) is laid again
as a blueprint: walls before doors, one material tougher while the stock lasts, and a Trap on the tile inside it, once.

**Tests** (Tests scene, each under 3 minutes): `build.needs` (12 units and 2 beds: it builds sleeping room first), `build.custom`
(a claim with only a long narrow gap gets a custom building that fits it), `build.repair` (a Bomb opens an NPC Vault's door: it
comes back in stone with a Trap inside). Then a Freeplay run at x8 with `builds`.

### Done so far

- **Needs first** (`measureNeeds`, `needOf` in `npc_builders.cpp`): a faction not building looks every 10 s, and the first need of
  the table it has not met decides the purpose; needing none, it builds nothing. Simpler than the table in places: raided means a
  piece of its was hit by another faction's Bomb in the last 72 game hours (`BombedAt`, set by `blastBomb`), not hauls or a war with
  bombers; a Guardhouse is wanted by a faction with any Fortified until it has one, anywhere in the claim, not near a Gate; beds
  count only in rooms (`roomsOf`), so the camp's bedrolls in the open do not; stores-full reads barrels and chests (stores with a
  filter), while ore, ingots and Sulfur are looked for in every store, stockpiles too.
- **What a plan is for** is read from what stands in it (`planPurposeOf`): Traps with stores a Vault; a Forge or crafting bench a
  Workshop; a Stove a Kitchen; 7 beds or more a Barracks, fewer a Guardhouse (with weapon racks) or a Cottage; 2 tables and 4 seats
  a Great Hall; racks an Armory; stores a Storehouse. So hand-made plans count too: the Barracks plan and the Inn (7 beds) are
  Barracks, the Tower (6 beds) a Cottage, the Shed a Storehouse. `building.catalog` checks that all 64 catalog buildings are taken
  for their own purpose.
- **Premade first**: the plans of the need in a random order (not always the biggest, so bases differ), those the stores pay for
  first, each tried at 24 spots and turns.
- **Custom when nothing fits**: the largest free box in the claim (`largestFreeBox`: inside the room, off the ring's reserve, a tile
  from any foundation, walkable, no prop on it), at least 5 by 5; a building as big as the box allows, up to the purpose's largest;
  a box 1.6 times as long as it is wide gets a Box, Oval or Twin, a squarer one the other shapes, each only where it fits
  (`shapeFits`); `designPlan` with a random seed, laid if `planProblem` finds nothing wrong. Its name holds its genes ("Custom Box
  Barracks 16x5x1 #127257575"), the one word a save keeps, and `customPlanFromName` makes it again. Not done: the Vault's
  bombs-to-core check (there is no `planBombsToCore` yet), and the custom design is not checked for two doors in one blast.
- **Material by what the stores pay for** (`affordableMaterial`): the wanted material (wood for the first 3, then stone for 2 and
  metal for 1 once those are complete; stone for a Vault or Guardhouse) if the stores pay for the whole plan, else wood or stone,
  whichever they pay for (metal too for a Vault or Guardhouse; otherwise metal is kept for the forge), else whichever there is more
  of. Before this, bases went on laying wood with no Wood Logs and hundreds of stone in store.
- **How many**: one building for each 4 units, at least 2 (a camp of 30 may have 8). A faction that finds no room for any looks
  again a game hour later rather than every 10 s, and a designed plan is kept in memory only once it is laid.
- **Repairs** (`repairSite`): a finished NPC building keeps its `PlanSite` (`done`; saved, save version 21, a `plandone` line). Once
  a game hour what is gone of it is laid again, at most 24 pieces a look: its foundation by the game's own foundation rule, then
  each storey's walls, then doors, ladders and stairs, then the floor over them. A ground-floor wall or door on the outside comes
  back one material tougher while 4 of that are in store, with a Trap on the tile inside it if none is there. They are ordinary
  blueprints its citizens build. The test bases' keeper (`keptBaseSystem`) is left as it was.
- **Save fix**: a plan name with a space broke its `plansite` line (the reader took one word); spaces are written as `|` now.
- **Reports**: `builds` prints each faction's needs, its limit, the pieces laid again, and its sites with material and stage.
- **Tests**, all passing: `build.needs` (at 10 s the camp of 12 lays the Catalog Round Barracks), `build.custom` (the claim rock but
  a strip 5 wide: it designs a Custom Box Barracks 16x5 for the strip, taken for a Barracks, made the same again from its name),
  `build.repair` (the Vault's front door laid again in stone at the hourly look and built 5 s later, a Trap laid inside it), and
  again `building.catalog`, `perimeter.gaps`, `roles.build_first`, `raid.breach`.
- **Freeplay at x8** (map 0, 15 NPC bases of 30 units): with wood first and nothing else, no base had finished a building at game
  hour 36, most with no Wood Logs left and 300 to 500 stone in store. With the material by what the stores pay for, by hour 33 8 of
  15 had finished one (one had finished two), the next ones of stone. What holds them back now is wood: the felling rules clear
  the claim of trees but one, and NPC citizens bring in little wood after that. Not changed here.

---

## 4. Raid Mode

### What exists: the town raid test

`raid.city` in the Debug Room: `designCityBase(7)` lays the town (64 buildings, winding roads, Boulders and Trees) on ground of
its own; 20 bombers (8 Bombs each, more at home) and 12 carriers with Wagons of a raider faction run on `raidSystem`'s best attack;
a Raider Barrel (tests only) at their home, 30 tiles south of the town's way in, counts what reaches it; 3 game days; nobody home
in the town.

Everything a player needs to raid by hand is already in the game: Use a Bomb from the item menu (the unit plants it), take hold of
a Wagon, drag items out of one store and into another in the storage window, and the Raider Barrel is an ordinary store.

### The mode

- **Title screen**: Raid Mode, under Story Mode.
- **Raid Mode screen** (Back, Start):
  - **Town**: its number (seed), a New town button, or type a number in. The same number always makes the same town, so scores
    compare.
  - **Defenders**: Empty (nobody home, as in the test), Watch (guards on the roads and at doors), Town awake (citizens too; the
    village alarm calls everyone out once a Bomb goes off).
  - **Time**: half a day, a day or two days of game time (12, 24 or 48 game hours: 6, 12 or 24 minutes at normal speed, where a
    game day is 12 real minutes). It is counted on the game clock, so Pause and the Speed tab change nothing about what fits in it.
    The raid starts at dusk.
  - **DEMO-play**: Off, Haulers only, Whole raid (part 5).
  - **High scores** for this town and these settings, the top 10.
- **Your raiders**: your faction's colour and name; 4 bombers with 8 Bombs each and 4 haulers with Wagons, the same for everyone so
  scores compare; a Bomb Crate at home to refill from.
- **During the raid**: the time left and the score so far at the top; Pause and the Speed tab work; no saving (a raid is short).
  Leaving asks "Give up the raid?".
- **The score**: what is in the Raider Barrel when time runs out, by each item's value (`valueOf` in `commerce.cpp`, the price
  traders use). The barrel counts what is put in and empties itself, so it never fills. Loot anywhere else at the end counts
  nothing.
- **The end**: the world stops; a panel shows the score, what was taken by kind, Bombs used, units downed and your place in the
  table, with Again (same town), New town and Title.
- **High scores**: `%APPDATA%\KoboldSurvival\raid_scores.txt`, a line for each finished raid (date, town, defenders, minutes,
  DEMO or not, score, faction name). DEMO raids have their own table, so they never push players off it.

### Reuse

- **One set-up for both**: the town set-up moves out of `app_debug_tests.cpp` (`case RaidCity`) into one function: the ground with
  its roads painted, the Boulders and Trees, `buildPlanNow` the town, the barrels filled, the Raider Barrel and the raiders placed.
  The test calls it with its numbers (20 bombers, 12 carriers, raider AI), Raid Mode with yours.
- **Defenders need no new AI**: the town gets an Altar and an NPC faction (a colour you are not), so the existing systems run it:
  roles (`npc_roles.cpp`: Fortified and citizens), gates, the village alarm (`alarm.cpp`) and the trespass rule set to attack.
- New: the mode's screen, the timer and score bar, the end panel, the high score file, and the Raider Barrel's tally.

**Test**: a 3-minute play test with real input: start Raid Mode, blow a door, load a Wagon, pull it home, put loot in the
barrel and watch the score rise; then a half-day raid at x8 (45 real seconds) runs out and shows the end panel and the new line
in the score file.

### Done so far

- **Built** (Title > Raid Mode): the screen (town number, New town, Defenders, Time, how long the raid lasts and who is home, the
  rules, the high scores for this town and these settings), the raid on ground of its own (`raid_mode.cpp`: `placeRaidTown` and
  `stockRaidBase`, which `raid.city` uses too; `startRaid`; `raidModeSystem`), the box at the top left (time left, score, Bombs
  left), the end window (score, place, Bombs used, units downed, what was brought home; Again, New town, Raid menu), "Give up the
  raid?", and `raid_scores.txt` (a line for each finished raid that scored; a score of 0 is never listed).
- **Decided on the way**: the town's doors can't be picked (Bombs only); only loot stolen from the town scores (the stolen mark is
  in the item's id); the Raider Barrel is a real store now (`props.txt` use `storage`, 32 slots, buildable in Freeplay too), scores
  and empties itself, and in Raid Mode takes everything, the town's logs and stone too; haulers start holding their Wagons; Town
  awake raises the town's alarm at the first blast (`AlarmArea`); a raid is never saved.
- **From the play test**: a wooden door took four rounds of right-click, Use, click. Now:
  - **Plant 4 Together** in the Bomb's inventory menu planted a bundle (`BombCharges`) that blew as four Bombs, so one plant
    opened a wooden door. Replaced the same day by **one bomb to a tile**: Plant picks a spot a click, and the bombs of one order
    are lit together once the last is down, so several on the tiles round a door break it as fast (docs/bombs-and-raiding.md).
  - **Deposit All** in the menu of a store that is yours or no one's (barrels, the Raider Barrel, stockpiles, Wagons): each selected
    unit walks there and puts in everything the store takes from its pack and from the Wagon it pulls (one pulling that very Wagon
    does it at once). It keeps its Bombs and the ammunition of the weapon in its hand (`keptOnHand`), as a hauler does.
- **Checked** with real input events: the menus; a door blown with one Plant 4 Together (Bombs 64 to 60); 4 Iron Ingots taken from
  the town's barrel, put in the hauler's Wagon with Deposit All, then Deposit All at the Raider Barrel: score 120 (4 x 30).
  `raid.breach`, `perimeter.gaps` and the `bomb` group pass, and the town's hash is unchanged.
- **Mega and Omega Bombs** (built): twice and three times a Bomb's power, reaching 2 and 2.5 tiles; Raid Mode bombers carry 8
  Bombs, 4 Mega and 4 Omega each. Walls are four doors strong (they were ten).
- **Everyone plants by the player's rules** (reviewed 2026-12-18): NPC raiders, the Debug Room's tests and the Developer panel
  follow the limits your clicks have, one bomb to a tile and no more spots than bombs carried (docs/bombs-and-raiding.md). Raider
  bands pick their own tiles within their bomb's reach, as many as the piece still needs.
- **A Standing Torch beside the Raider Barrel**, so home is easy to find at night (a raid starts at dusk).
- **Stone, iron and Dragon Crystal buildings** (built 2026-12-18): each building of the town is made of its own material
  (`townMaterial`, rolled by what it is for: Vaults mostly crystal and iron, Armories iron and stone, Stores and Guardhouses
  often stone, homes mostly wood; a roll of its own, so the layout and its hash are unchanged). Town 7 has 36 wood, 17 stone,
  7 iron and 4 crystal buildings. A door takes as many more bombs as its material is tough (stone twice a wooden one's, iron
  two and a half, crystal three times), and the barrels in it hold that much more (4, 8, 10 and 12 Iron Ingots). NPC raiders
  plant the weakest kind that does the job (docs/bombs-and-raiding.md; test `raid.materials`). Metal is rust brown now, so it is
  never taken for stone, and Dragon Crystal walls and doors are flat on top (their points stood up into the floor above).
- **Endless, Custom and Missions** (built 2026-12-18): tabs on the Raid screen (`RaidKind`, `RaidSetup` in `raid_mode.h`).
  - **Endless**: no clock; the box counts up and has End Raid; over when you end it or every raider is down. Its scores have their
    own table (hours 0 in `raid_scores.txt`).
  - **Custom**: bombers, haulers, Bombs and Mega/Omega Bombs each, and the hours (1 to 72), with spares at home of one more load
    for each bomber. Practice: never on a table.
  - **Missions**: five set raids (`RAID_MISSIONS`: First Door, Stone Walls, Night Watch, Iron Vault, The Town Wakes), each a town,
    who is home, your raiders and a score to reach. Won the moment the score is reached; 10 game hours at most (5 real minutes at
    x1), made for 6 (3 minutes). Their table is the quickest times at x1 (`mission` lines in `raid_scores.txt`); the end window
    has Next mission. The scores to reach (360 to 1,200) are a first guess and want a play test each.
  - Control: `raid mission <1-5>`, `raid <town> <who> 0` (Endless), `raid end`, `raidmenu <tab>`.
  - **Watch DEMO** (Missions tab, `raid mission <n> demo`): the game plays the mission with your raiders as an NPC band of the raider
    AI (`RaidDemoPlay`, `together_two`); loot reaches the Raider Barrel and scores as yours would, the camera follows the busiest
    raider every 8 s, and no table is written. Bombers home with no bombs take a load from the spare-bomb barrel. Each mission was
    won by DEMO play, drawn at x4 (2026-12-18).
  - **Raiders in a fight** (raid.cpp, for every raider band): one hit by someone within RAID_FIGHT_REACH (6 tiles) lets go of its
    Wagon and fights back (an AttackOrder), its raid task waiting; below half health it is afraid instead (RaidAfraid) and runs home,
    dropping its store or bomb. Raid Mode raiders start with town-style fighting gear (`randomHostileGear`, arrows with a bow).
  - **Wagons and stores**: a carrier that comes no nearer its store for 10 s leaves it (a door still locked is the bombers'); a Wagon
    goes home when full, after 90 s of loading, or when its carrier has no store left to go to.

---

## 5. DEMO-play

### What exists

- NPC factions run themselves through about 15 checks in the simulation of the form "this faction is not yours"
  (`owner != FACTION_PLAYER`, `factionRunsItself`): house building, the Perimeter, roles, the gates' closed hours, tree felling,
  the behaviour groups' NPC defaults (work priorities), schedules, raiding.
- Your Faction tab's Settings is a list of rule rows (`app_faction_rules.cpp`, `RuleRow`), kept in the save.
- Story Mode's DEMO-NPC is different: it plays a mission's scripted steps with player orders. It is not reused here, only its name.

### The setting

A new row in the Faction tab's Settings, in Freeplay and in Raid Mode:

| Choice | Freeplay | Raid Mode |
|---|---|---|
| Off | as now | as now |
| Non-military | your citizens and Fortified are run as an NPC faction's are: it builds by need from the catalog, keeps the Perimeter and its defence kit, keeps your Faction Rules' Fortified share, sets work priorities and gate hours, fells trees in the way. Your squads stay yours. | your haulers haul by themselves (go to an open store, fill the Wagon, pull it home, unload); you lead the bombers |
| Whole faction | as above, and your military too (NPC roaming and defence) | the whole raid on the raid tests' best attack; you watch |

Your own orders still win: a unit with an order from you is left alone until the order is done (`hasPlayerOrder`). Turning it off
leaves what it laid as ordinary blueprints you can cancel. A DEMO tag shows on screen while it is on.

### Code

- One function in `factions.h`, `runsByItself(World&, faction, part)`: true for NPC factions, and for yours where DEMO-play covers
  that part. The ~15 checks call it instead of comparing with `FACTION_PLAYER`. No NPC system is copied.
- `FactionRules` gains `demo` (0, 1, 2), with a `RuleRow` and its choices; the save's `factionrules` line keeps it (`SAVE_VERSION`
  bumped, with a step in `save_migrate.cpp`).
- `npc_roles.cpp` for your faction in Non-military counts only citizens and Fortified, and never touches your squads.
- Raid Mode: Haulers gives your carriers `RaidUnit{ carrier = true }`; Whole raid gives every raider a `RaidUnit` on the best
  attack, as the test does.

**Test**: Freeplay with DEMO-play on Non-military at x8 for 2.5 minutes: `builds` shows your faction's Perimeter and buildings
growing like an NPC faction's, and your squad stays where you left it.

### Done so far

- **Built 2026-12-18.** The row is `DEMO play` (Off, Non-military, Whole faction; save word `demo=off|citizens|all`, no save version
  bump: old saves lack the word). `runsByItself(w, faction, military)` in `factions.h` is asked by the house builders and Perimeter
  (`npcAltarClaim`, the `npc` flag, keeping and un-stalling sites), harvesting past the claim (`automation.cpp`) and trap resetting.
  `npc_roles.cpp`'s `playerRolesHour` keeps your gate hours and Fortified share (and military share on Whole faction) by your own
  `makeFortified` / `makeMilitary`, moving only idle units with no order of yours. A tag shows at the top while it is on. In Raid
  Mode `raidDemoSync` gives the haulers (Non-military) or everyone (Whole faction, which makes it a DEMO raid, off the tables) a
  `RaidUnit`, and takes it back when the row is turned down. Control: `rule demo=citizens`.
- **Tested** (Freeplay map 0, x8, 2.5 min): your faction went from nothing to 102 Perimeter pieces, 37 foundations, 39 walls and an
  Inn by hour 14, its Perimeter whole by hour 35 with a post and tower laid; Fortified 7 to 6 of 30, the 3 in squads untouched.
- **Not done**: it ran out of wood at hour 14 (the Inn waits at stage 3): your citizens follow your own Behavior Groups, whose
  default list patrols and gathers nothing. Whole faction keeps only the military share; the military follow your own Military list.

---

## 6. Emotes

### What exists

`tools/make_emotes.py` draws 43 emotes in code: a speech bubble in its type's colour (white status, yellow warning, red alarm, green
cue), a symbol drawn on it, an outline, shrunk to 64x64. `data/emotes.txt` names each file. The game draws the whole picture about 28
pixels wide, in three places (`renderer_overlays.cpp`: over units, over props, and the Fell X). `tools/make_items_ai.py` already
paints the item sprites with the local ComfyUI: a prompt, 1024x1024, a birefnet cut-out, trimmed, fitted and outlined; it waits
while the game is open, so the GPU runs one job at a time.

Unclear now: Playing (a diamond and dots), Following (two ovals and an arrow), Carried (a blue and tan blob), Stall (a gold disc),
Decaying (a cracked grey block), No Upkeep (crossed-out logs, though it means no bones in the Altar), and less so Encumbered,
Carrying and Sharing.

### The plan

- **One bubble for all**, drawn once in code: white fill, a thick black outline (about 3 pixels at the size the game shows it),
  and a tail, saved as `data/emote/bubble.png`. The renderer draws the bubble, then the emote's picture inside its window, through
  one `drawEmote` helper used by all three places. Every emote then has exactly the same bubble, and a picture can be replaced
  without touching it.
- **The pictures**: a new `tools/make_emotes_ai.py` that imports `make_items_ai.py`'s ComfyUI functions (`run`, the cut-out,
  `contact_sheet`, `wait_for_no_game`, `start_server`) instead of copying them, with a prompt for each emote that says what it
  means (Playing: two dice and a playing card; Following: a trail of footprints; No Upkeep: an empty bowl beside a bone; Carried:
  a figure slung over a shoulder; ...). Each is painted at 1024x1024, cut out and trimmed to its subject at full size (kept in
  `out/art_preview/emotes_big/`), then shrunk, keeping its aspect ratio, to fit the bubble's window. `drawFitted` already keeps
  the aspect ratio.
- **Meaning colours**: the bubble no longer shows the type's colour, so warnings and alarms carry their red or yellow in the
  picture itself (a red bell, a red X, a yellow sack).
- **Picking**: 4 tries per emote on a contact sheet; the clearest is kept and its seed written down (as `make_items_ai.py`'s
  SEEDS). You see the sheet before anything goes into `data/`.
- **Time**: 43 emotes x 4 tries is about 170 pictures, roughly 30 to 45 minutes of GPU time with the game closed.

**Test**: the Debug Room Characters scene with emotes showing, one screenshot at the game's real size.

### Done so far (2026-12-18)

- **One bubble**: `tools/make_emotes.py` draws `data/emote/bubble.png` (white, a black outline about 3 pixels at the size shown,
  a tail); `Renderer::drawEmote` draws it and then the emote's picture inside its window, in all three places (over units, over
  Altars, the Fell X). The window's shares match make_emotes.py's `WINDOW`.
- **Painted pictures**: `tools/make_emotes_ai.py` (uses make_items_ai.py's ComfyUI functions) painted every emote 4 times, then
  the 16 unclear ones 4 more times with plainer prompts. 34 tries were kept (`PICKS`, seed 1000 x number + try); the other 9
  (Unconscious, Playing Dead, the two hover cues, Building, Strength, Fleeing, Following, Talking) keep make_emotes.py's
  code-drawn symbols, now without a bubble of their own. `make_emotes.py` leaves the painted ones alone unless given `--all`.
- Tested in a game: units' emotes show in the new bubble. The pick sheets are out/art_preview/emotes_ai_tries.png and emotes.png.
- Not done: the nine kept as symbols could be painted again with other prompts (`--ids ... --tries 4 --first 8`).

---

## 7. World generation: eight math-made styles, labelled sliders, painting, the Dungeon Cavern

### What exists

- **A map is a recipe** (`world_gen.h`): a seed, a size, a style and eight numbers from 0 to 100 (Land, Continents, Coast warp,
  Hills, Mountains, Moisture, Temperature, Forests), plus a theme. `WorldGenerator::heightAt` works out any tile from the recipe
  alone, in whole numbers, so the same recipe gives bit-identical ground on every machine, and chunks are made on any thread in
  any order. `WORLD_GEN_VERSION` (1) must go up, with the old path kept, if what an existing recipe makes changes.
- **Seven styles** (`MapStyle`): Overworld (layered noise), Walled Valley, Archipelago, Cavern, Galaxy Sea, Void Islands, Caldera.
  All but the Caldera's radial sea are noise fields bent by noise. The walled ones get a cliff at the map's edge
  (`insideWall`, `WALL_RISE`).
- **Themes** (`map_theme.h`): sky kind and colours, stars, sun, moon, clouds, day cycle or a fixed hour, light, fog, water. A black
  sky is already possible: every sky colour 0x000000, no stars, sun, moon or clouds.
- **Story Mode's maps** (`tools/make_story_maps.py`) are laid out by hand from shapes: rivers with fords, a canyon, a plateau ring
  with one road up, fields in a grid, sandbars. That is the look asked for here, but made by the generator from the seed.
- **Resource nodes** (`world_setup.cpp`, `placeResourceNodes`) are placed from the seed alone, each kind on its own random stream,
  so a map has the same trees, boulders and ore every time it is started or loaded. Ore is now a quarter of the boulders (179 to
  729 on the first map); lowering ore's chance kept a subset of the same ore nodes and moved nothing else.

### What changes

1. **Eight new styles, each a shape made by math**, written beside the old ones in `styledHeight` (new `case`s; no old line
   changes):

   | Style | The shape | The math |
   |---|---|---|
   | Dungeon Cavern | A black cavern, high walls at the edge, stone halls and rooms across it, oasis patches | A lattice of halls and rooms decided per edge by the seed's hash (below) |
   | River Delta | A river from the high side to the sea, splitting into branches, islands and marsh between, fords | Distance to branching polylines, each bend hashed |
   | Mesa Canyons | Flat-topped plateaus in steps, canyons between, a few ramps up | Ridged field cut into terraces (`shelved`), ramps where the hash says |
   | Crater Field | Overlapping craters: raised rims, bowls, central peaks; some flooded | Radial profiles at hashed points of a jittered grid |
   | Fjord Coast | High coast cut by long narrow inlets | Bent stripes across the coast, sheer sides |
   | Shattered Plateaus | Flat cells at different heights, cliffs between, ramps on some borders | Nearest-point cells (Voronoi), one height per cell |
   | Atoll | A ring of land round a lagoon, broken by channels, islets inside | Distance from a ring, broken where the hash says |
   | Mountain Pass | Two lowlands split by a range, crossed by two to four passes | A ridge along a bent line, notched at the passes |

   Each is local (a tile needs only its neighbourhood's hashes), so chunks still come out in any order on any thread.
2. **Each style names its sliders.** `MapStyleInfo` gains one label per slider (none: the usual name), so the Dungeon's
   Continents reads *Halls*, its Moisture *Oasis*, the Delta's Warp *Meander*, and so on. The recipe keeps the same eight numbers,
   so the `.map` format does not change for this.
3. **Painting on the map in World Generation**, before the Map Editor: a **Paint** tab beside World and Theme, with brushes
   (Land, Water, Mountain, Forest, Hall wall, Clear) and a size. The paint is a coarse grid over the whole map (128 by 128 cells,
   whatever the map's size), saved in the recipe as one compressed `paint` line, so the map stays a recipe of a few kilobytes. The
   generator reads it smoothly (whole-number blending between cells) and pushes the ground toward what was painted. The preview
   is made again when a stroke ends; Ctrl+Z takes back strokes. The Map Editor's brushes stay as they are, for fine work after.
4. **The Dungeon Cavern**, as asked:
   - **Black sky**: a new theme preset, *Abyss*: every sky colour black, no stars, sun, moon or clouds, a fixed hour, low ambient
     light, black fog, so torches and fires light the way.
   - **High walls at the edges**: the walled styles' cliff, twice as high (`WALL_RISE` times a per-style factor).
   - **Stone halls**: a lattice every 32 to 96 tiles (the *Halls* slider); each lattice edge, by the seed's hash, is a hall (two
     walls 2 tiles thick, 6 tiles of floor between, a few doorways) or open; each lattice point is a room 10 to 18 tiles across,
     doorways where halls meet it. Walls are Rock and cannot be walked; floors are cave stone.
   - **Oasis segments**: some of the cells between halls (the *Oasis* slider, about one in six) are grass and forest round a pool
     of water; the rest are open cavern with stalagmites and acid pools, as the Cavern style has.
   - **Resources**: ore and crystal favour the cavern floor and the hall walls' feet, trees the oases. The style carries its own
     resource weights; the old styles keep 1.0 for every kind, so their nodes do not move.

### Keeping old maps the same

No existing recipe's ground may change. Before the new styles are added, a control command (`genhash <style> <seed> <size>`) hashes
`heightAt` over a grid for each old style and a few seeds; the same hashes must come out after. With no `paint` line, the generator
takes exactly the old path. `WORLD_GEN_VERSION` stays 1 unless that check fails somewhere it cannot be avoided, and then the old
path is kept behind the version.

### Reuse

`styledHeight`'s helpers (`layered`, `ridged`, `shardInside`, `shoreAt`, `shelved`, `insideWall`), the style picker and slider rows
of the World tab, the theme presets table, `preview()` for the picture, and the map file reader and writer (one new optional line).

**Tests** (3 minutes each): World Generation shows each new style's preview (one screenshot sheet of all eight); a Freeplay game on
a Dungeon Cavern map walks from the camp through two halls; the old-style hashes match.

### Done so far (2026-12-18)

- **Eight new styles** in WorldGenerator::shapedHeight (world_gen.cpp), all whole-number math and local to each tile's
  neighbourhood: Dungeon Cavern, River Delta, Mesa Canyons, Crater Field, Fjord Coast, Shattered Plateaus, Atoll, Mountain Pass.
  Dungeon, Mesa, Craters, Plateaus and Pass are walled in; the Delta, Fjords and Atoll end in sea.
- **Old maps unchanged**: `genhash all` gave the same 21 hashes (7 old styles x 3 seeds) before and after; `WORLD_GEN_VERSION`
  stays 1.
- **Slider names per style** (`MapStyleInfo::sliderKeys`): the Dungeon's Continents read Halls, its Moisture Oases, its Mountains
  Stalagmites, the Delta's Warp Meander, and so on.
- **Paint tab** in World Generation: Land, Water, Mountain, Forest, Hall wall and Clear brushes, a brush size, Clear all paint,
  Ctrl+Z to take back a stroke. The paint is a 128 x 128 grid saved as one run-length `paint` line in the `.map`; the
  generator blends the four nearest cells and pushes the ground toward what was painted (forest changes the ground type). With no
  paint the generator takes exactly the old path.
- **Dungeon Cavern**: a lattice of rooms (10 to 18 tiles across) joined by halls on six edges in ten (6 tiles of floor, walls 2 thick,
  doorways), oases with a pool and grass in about one square in six, open cavern with stalagmites and acid pools elsewhere, walls at
  the map's edge rising twice as steeply. The new **Abyss** theme: a black sky with nothing in it, low light, black fog.
- **Resources by style** (`ChunkSource::resourcesWeighted`): on the Dungeon, trees only in the oases (three times as likely there),
  ore, Dragon Crystal and Sulfur 1.7 times as likely on the cave floor. Every other style places its nodes exactly as before.
- Tested: a sheet of all eight previews; the Paint tab (a Forest dab saved into the map file); a Freeplay game on a new Dungeon
  map, where a unit walked 110 tiles across the halls to where it was sent. The Delta's marsh was too wet in the first sheet and
  was thinned.

---

## Order and commits

1. Part 1 (defences), then commit and push.
2. Part 2 (64 types), commit.
3. Part 3 (smart building), commit.
4. Part 4 (Raid Mode), commit.
5. Part 5 (DEMO-play), commit.
6. Emotes stand alone and can go at any point; they use the GPU, so not while the game is running.
7. Part 7 (world generation) after Part 1; it touches none of the other parts' files.

Each part is built, tested in the game as described, checked for garbled text and language-file order (every new string a key in
both language files), and pushed to `main` before the next one starts.

## Review of this plan

Read through once more against the code and the measurements before starting; what it changed:

1. **The stall comes first.** The measurement found NPC building stopping after the first day, so part 1 starts by finding and
   fixing that (step 0). A defence kit on top of builders who stop would not show.
2. **Raid Mode's time is in game hours.** A game day is 12 real minutes, so "10 minutes of game time" would have been 20 real
   seconds. Fixed above: 12, 24 or 48 game hours.
3. **The town must stay the same.** Moving the town's building code into `designBuilding` (part 2) must keep `designCityBase(7)`
   identical: the same random draws in the same order, the town's own eight kinds kept as purposes of their own. Checked by the
   plan's piece count and a hash of its pieces before and after the move, so the `raid.city` numbers stay comparable.
4. **Emote files lose their bubble.** With the bubble drawn by the game, `make_emotes.py` draws only `bubble.png`; its code-drawn
   symbols stay in it as a fallback for an emote ComfyUI gets wrong.
5. **No new prop for Raid Mode's spare Bombs**: a barrel of yours at home, filled with Bombs, does it.
6. **The DEMO-play save change may not need a version bump**: `factionrules` is saved as key=value words
   (`factionRulesText`), so `demo=` can be an optional word that old saves simply lack. Checked when it is written; bumped only if
   the reader refuses an unknown word.
7. **Performance**: more buildings per faction (one per 4 units) means more placement searches. They stay one faction at a time
   every 10 s, and are profiled (`PROFILED`) as the house searches are now.

## Decisions taken for now (say if you want any changed)

1. The per-faction guard and military shares come back as they were in November.
2. Raid Mode Bombs are a fixed supply: 8 on each of the 4 bombers and 32 more in a barrel at home, 64 in all, shown on screen.
3. Raid Mode's default defenders: Watch.
4. The 64 types use the 8 purposes above.
5. The emote bubble is identical for all, as asked; warnings and alarms carry their colour in the picture.
