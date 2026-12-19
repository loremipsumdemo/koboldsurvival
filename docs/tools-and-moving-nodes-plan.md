# Plan: the Tool Workbench, Shovel, Pickaxe and Hatchet, moving Boulders and Ore, replanting, roads, Dragon Crystals that grow back

Status: **built** (owner: "continue until complete with recommended", 2026-12-18). Parts A to I are in the game; see Done so far at the end. Written 2026-12-18 from the owner's request:

> should be workbench for tools, Shovel, Pickaxe, Hatchet. Shovel lets you make roads or dig up tree stumps to replant them inside
> your base. you can pick up boulders into an empty wheelbarrow to move them inside your base. etc. dragon crystals can be
> reharvested too after a day if you reapply stone to them. ore you can also move like boulder.

The aim: a base can bring the land it needs inside its walls (trees, a boulder, ore, a crystal) instead of walking out to it, and
shape its ground (roads). Each part below says what exists today, what to reuse, what is new, and how to test it. Parts are built
and committed one at a time, in this order, each playable on its own.

## What exists today (checked in the code)

| Thing | Today | Where |
|---|---|---|
| Harvesting | Tree (Woodcutting), Boulder and Ore (Mining) are `resource` props worked for ever, no tool needed, never used up | `props.txt`, `prop_use.cpp`, `automation.cpp` |
| Stumps | A tree marked by an NPC faction is felled to a `Stump` (3 logs); a Stump is Debris cleared by Clear Junk; one left standing grows back into a Tree after 24 game hours | `felling.h/.cpp` (`STUMP_REGROW_HOURS`, `StumpSince`, not saved) |
| Felling for the player | None: only NPC factions mark trees (`FellMark`) | `felling.cpp` |
| Dragon Crystal | `rare` scatter prop (one per level), `destroyed_by_hand`: Break gives one Dragon Crystal (item 162) and it is gone for good | `props.txt` |
| Wheelbarrow, Wagon | `occupy` props with a store; the holder pushes (Wheelbarrow) or pulls (Wagon, slower) it; items in it weigh nothing | `wheelbarrow.h/.cpp` |
| Roads | A ground type (`Biome::Road`) painted only by the Map Editor (`MapEdits::setTile`, kept in `MAP/<name>.edits`) or test scenes; `terrain.reloadChunk` redraws a chunk | `biome.h`, `map_edits.h`, `app_map_editor.cpp` |
| Ground changes in a game | The save has a `groundedit` record (corner heights only, `x z h`) | `savegame.cpp` |
| Crafting benches | WeaponBench, ArmorBench, AmmoBench, BombMachine, Stove: `crafting` props with `recipes.txt` lines | `props.txt`, `recipes.txt` |
| Axe | A weapon (item 76, made at the WeaponBench), no use as a tool | `itemdb.txt`, `recipes.txt` |

## Decisions I recommend (the owner can change any)

1. **Tools are carried, not wielded.** A tool counts when it is anywhere in the unit's inventory, so a fighter keeps their weapon. The
   Axe counts as a Hatchet, so nothing already made is wasted.
2. **Harvesting still needs no tool; a tool makes it faster (x1.5).** Old saves, NPC factions and the DEMO play keep working without
   tools. The **new** actions (digging, felling on your order, moving nodes, roads) need the tool.
3. **A Wheelbarrow carries one Boulder or Ore, a Wagon two.** It must be empty of items to load one; the load counts as "heavy",
   so even the Wheelbarrow slows its pusher to the Wagon's pace (`PULLED_SPEED`).
4. **Roads make walking faster** (x1.25 on a Road tile) so they are worth digging; otherwise they are only looks. Optional: say no
   and they are looks only.
5. **Replanting works anywhere a tree may stand** (not on a foundation, floor or road), so "inside your base" is the player's
   choice, not a rule.

## Part A: the Tool Workbench and the three tools

- **New prop `ToolBench`** (props.txt row: `crafting`, stat `Carpentry`, the `advanced` flag, `built`, `build_anywhere`), on the Build
  tab with the other benches. Its model is made by `tools/make_models.py ToolBench` (a low table with a vice and hung tools).
- **New items** in `itemdb.txt`: Shovel, Pickaxe, Hatchet (`type = item`, a new flag `tool = shovel|pickaxe|hatchet`, weight 2 to 3,
  sprites by `make_items.py` then painted as the rest). The Axe gets `tool = hatchet`.
- **Recipes** (`recipes.txt`, known from the start, 1 game hour each): Shovel = 1 Iron Ingot + 2 Wood Logs; Pickaxe = 2 Iron Ingots +
  1 Wood Log; Hatchet = 1 Iron Ingot + 1 Wood Log. Also a cheap **Stone** version of each (2 Stone + 1 Wood Log, half speed bonus)
  so a new camp with no forge can make them.
- **Code:** one helper `bool hasTool(World&, ObjectId unit, ToolKind)` / `float toolSpeed(...)` in a new small `tools.h/.cpp`
  (sim). `prop_use.cpp`'s work speed multiplies by `toolSpeed` for Mining (Pickaxe) and Woodcutting (Hatchet). Nothing else changes.
- **Item descriptions** say exactly what each tool does (the owner asked that descriptions match real uses).
- Test: a Freeplay game: build a ToolBench by the `build` control path, craft each tool, `units` shows the Mining time drop.

## Part B: moving a Boulder or Ore in a Wheelbarrow or Wagon

- **Right-click a Boulder or Ore** while holding an empty Wheelbarrow or Wagon (or with one beside you): **Load into the Wheelbarrow**.
  Needs a **Pickaxe** (prying it loose), takes 1 game hour of work, like any prop task (reuse the work-on-prop flow of `prop_use.cpp`).
- The node prop is **taken out of the world** and kept on the vehicle as a new component `VehicleCargo { std::vector<PropKind> kinds }`
  (saved: one new save record word). While it has cargo the vehicle's store takes no items. It is drawn sitting in the vehicle
  (the node's model at 0.6 scale, one draw added beside the vehicle's in the renderer).
- **Right-click ground** while pushing a loaded vehicle: **Unload here** (the tile in front must be free, outside, not on a road or
  foundation: the same test a scattered node passes). Puts the prop back, harvestable as before.
- Works for: Boulder, Ore. Proposed also: a **spent or grown Dragon Crystal** (Part E), and a **Sapling** (Part C) — say if not.
- NPC and DEMO play use: later (Part F).
- Test (one run, under 3 minutes): a pre-set scene: a unit with a Wheelbarrow and a Pickaxe beside a Boulder; load, walk 20 tiles,
  unload; `builds` lists the Boulder inside the claim; save and load keeps a loaded barrow.

## Part C: the Shovel and stumps: dig up, carry, replant

- **Felling for the player**: right-click a Tree with a **Hatchet**: **Fell**. Reuses `fellTree` (logs dropped, a Stump left).
  Today only NPC marks fell trees; this gives the player the same path through a player order.
- **Right-click a Stump** with a **Shovel**: **Dig up**. Takes 30 game minutes; the Stump is gone and the digger gets a new item
  **Sapling** (`itemdb.txt`, weight 2). A Stump not dug up still grows back where it stands (unchanged).
- **Use a Sapling** (inventory right-click, or the Build tab's ground placement as a "plant" mode): **Plant** on a free tile ->
  a new prop **`Sapling`** (small tree model). It grows into a full Tree after **24 game hours**, reusing the stump regrowth in
  `fellingSystem` (`StumpSince` becomes `GrowsSince` for both, **and is saved** so a reload does not restart the clock; today's stumps
  just restart, which is acceptable for them but not for a tree you planted).
- NPC factions' hourly felling must **not mark a Sapling or a tree planted by its own faction** (a planted tree gets an `Owner`),
  otherwise they would chop what the player planted inside their own claim.
- Test: fell, dig, plant, `hour +24` (or x8 run inside 3 min), the Sapling is a Tree.

## Part D: the Shovel and roads

- **Placed like foundations** (owner's word, 2026-12-18): the Build tab gets a **Road** entry that drags out tiles exactly as
  Foundation does (same drag, same footprint preview and blueprint ghost, so uild_plan.cpp's foundation placing is reused),
  but nothing is built on the tile and no material is taken. Each marked tile is a **dig job**: a unit **with a Shovel** walks to
  it and works the spot for a short time (about 10 game minutes at skill 1, Strength), and the tile's ground turns to Road. The
  mark then goes away; no prop is left. Units with Auto-Construct take these jobs as they take blueprints; a unit without a Shovel
  skips them. The same drag on Road tiles with a **Fill in** mode turns them back to grass the same way.
- The ground change reuses the Map Editor's path: the game's Terrain is already opened through `editedSource`, so a game keeps a
  live `MapEdits`, `setTile(x, z, Biome::Road)`, then `terrain.reloadChunk` for the chunk (and its neighbours on an edge).
- **Saved** as a new save record `roadtile x z biome` (the old biome, to fill in back). **SAVE_VERSION bump** with an empty migrate step.
  The map's own `.edits` file is never written from a game.
- Walking: `steering.cpp` speed x1.25 on a Road tile (decision 4); paths may prefer roads later, not in this part.
- NPC factions could lay roads between their buildings' doors and the gate later (Part F); the raid town already paints its roads.
- Test: dig a 10-tile road, save, load, it is still there; a unit walks it faster (`units` speed).

## Part E: Ore and Dragon Crystals that grow back with Stone

Owner's word (2026-12-18): Ore grows back the same way, **once every other day**; a Dragon Crystal **once every 4 days**.

- **Ore runs out:** an Ore node gives **8 Iron Ore** in all, then turns into a new prop **SpentOre** (a bare, cracked rock).
- **Dragon Crystal:** worked as a esource with a **Pickaxe** (Mining) for **2 Dragon Crystals**, then turns into **SpentCrystal**
  (a dull stub). Break by hand stays for a unit without a Pickaxe (1 crystal, and still leaves the stub).
- **Feed it Stone:** right-click a SpentOre or SpentCrystal: **Feed Stone** takes **5 Stone** from the unit. It grows back after
  **48 game hours** (Ore) or **96 game hours** (Dragon Crystal). With no Stone it stays spent for ever.
- Saved: the fed node's start time (the same GrowsSince record as Part C).
- Movable in a vehicle (Part B) whether spent, fed or grown.
- Test: harvest, feed, skip the hours, harvest again.
## Part F: NPC factions and DEMO play use all this (after A to E work for the player)

- NPC builders queue a **ToolBench** among their first buildings, and citizens craft one tool of each kind per 5 citizens (the
  commerce/crafting order paths they already use).
- The hourly felling look (`fellingSystem`) keeps **planting**: when a claim has fewer than 3 trees, a citizen with a Shovel digs a
  stump outside and plants it inside, away from buildings and the Perimeter.
- A citizen with a Wheelbarrow and a Pickaxe brings **one Boulder and one Ore** into the claim when none is inside.
- With a Dragon Crystal in reach they harvest, feed and move it home.
- **Roads**: from the gate to each building's door, after the Perimeter is whole.
- The player's faction gets all of this under **DEMO play** for free (it runs the same NPC code, Part 5 of the base plan). It also
  fixes the wood shortage seen in the DEMO test (trees inside the base).

## Part G: vehicles made at workstations (owner, 2026-12-18: "make something for it")

- A vehicle is crafted as a packed item, then set down where it is wanted, as a Sapling is planted: the item's
  right-click menu has **Set Down**, the spot is picked like a prop's, the unit walks there and the prop appears.
- Recipes: Wheelbarrow at the Tool Workbench (Wood Log x4, Iron Ingot x1), Wagon at the Tool Workbench
  (Wood Log x8, Iron Ingot x2), Airship at the Weapon Workbench (Wood Log x12, Iron Ingot x6, Dragon Crystal x2).
  The Wagon and Airship are research nodes (Part H). Building them from the Build tab stays as it is.

## Part H: the Research tree, at the Altar (owner: "part of the altar than a workbench on its own")

- Today: a Research Table prop holds Gizmos; its right-click Research window lists every recipe that costs Gizmos
  and unlocks one per click, for the whole faction. There is no order, no picture, no branching.
- New: the Altar's right-click menu has **Research**, which opens a skill tree window. Each node has a round icon
  (the picture of what it unlocks), a name, a description, its cost in **Widgets** and lines to the nodes it needs.
  Locked nodes are dim, ones you can afford glow, done ones are gold; a bar shows how much of the tree is done.
  The tree scrolls and wheels; clicking an affordable node unlocks it.
- Widgets: the item now called Gizmo is shown as **Widget** (same id and key, so saves keep working). They are
  spent from your faction's stores in the claim (and the packs of units of yours standing in it).
- The tree lives in `data/research.txt` (key, branch, icon item, cost, needs, unlocks recipes), read with the other
  tables and checked by the data check. Branches: Weapons, Armor, Ammunition, Tools and Vehicles. A recipe a node
  unlocks is locked until that node is done; recipes in no node are known from the start.
- The Research Table stays as a prop for old saves and levels but leaves the Build tab; its menu opens the same tree.
- Saved: the done nodes, by key (old saves' researched recipes count their nodes as done).

## Part I: Prospecting and Mounds (owner's rules)

- **Prospect** is a unit action (its right-click menu, and the unit panel's): only for a unit with a Shovel in its
  hand, and once per game hour per unit.
- It puts a **Mound** (a temporary prop, like a resource node) on free open ground 30 to 100 tiles from the unit, and
  says which way and how far. The Mound lasts 60 seconds of play (it counts the game's own speed); left undug it
  disappears.
- Digging it is a Shovel job (a few seconds): 1 to 5 Widgets, or 20 at a 5% chance, into the digger's pack.
- The Mound shows on the world map and its hover says the seconds left.
## Not in this plan (ideas for later, say if wanted)

- A Pickaxe digging into hills (lowering ground corners) and a Shovel raising them, saved by the existing `groundedit` record.
- Wells, farms or hedges planted with the Shovel.
- Tools wearing out.

## Files touched, by part

A: `props.txt`, `itemdb.txt`, `recipes.txt`, languages, new `tools.h/.cpp` (in `SIM_SOURCES`), `prop_use.cpp`, `make_models.py` run.
B: `wheelbarrow.h/.cpp`, `orders.cpp` / right-click menu (`app_context_menu*.cpp`), `systems_internal.h` (new order registered in
`hasPlayerOrder`), save files, renderer draw of cargo.
C: `felling.h/.cpp`, `itemdb.txt`, `props.txt` (`Sapling`), right-click menu, save files.
D: `level.cpp` (keep the game's `MapEdits`), Build tab Road entry (foundation drag reused, `build_plan.cpp`), a dig-job blueprint kind, `steering.cpp`, save files and `save_migrate.cpp`.
E: `props.txt` (`SpentCrystal`, DragonCrystal row), `prop_use.cpp`, right-click menu, save files.
F: `npc_builders.cpp`, `npc_roles.cpp`, `felling.cpp`, `automation.cpp`.

Every new string in both language files; `debug-room.md` gets any new control verbs; each part tested in one game run under 3 real
minutes, from a pre-set scene where it can be.

## Done so far (2026-12-18)

Tested through the control channel (`land ...` verbs, docs/debug-room.md) in four short Freeplay runs:

- A: the Tool Workbench makes Stone tools from the start and Iron ones once researched; tools speed work from the pack or the hand.
- B: a unit holding a Wheelbarrow loads a Boulder (Pickaxe), walks slower while it is loaded, and Unload puts it down.
- C: Fell (Hatchet) leaves a Stump; Dig Up (Shovel) gives a Sapling; Plant puts it in the ground, where it grows into a tree.
- D: the Build tab's Road is dragged out like a foundation; one Dig Road order digs the whole drag, tile after tile.
- E: Ore ran out after 8 items into Spent Ore; 5 Stone fed to a Spent Dragon Crystal grew it back after 96 hours.
- F: NPC factions (and yours in DEMO play) keep the trees they planted, and when they have fewer than 3, a unit digs up a
  Stump and plants the Sapling in the outer claim. Once a day they lay a road from each Gate toward the Altar, and units on
  Auto-Construct (yours too) dig any Road Marks of their faction. Tested: your faction in DEMO play laid 21 marks from its Gate
  and its citizens dug them all. The replanting never fired in a test (no faction fell under 3 planted trees).
  Retested 2026-12-18 with every tree made no one's: 10 factions sent replanters and planted again; a replanter called away now
  forgets its spot, so another can be sent.
  Built later the same day (src/npc_steward.cpp): the steward. Every hour each NPC faction lays its workbenches and stockpiles,
  orders tools, arms, armor, arrows and Bombs from what it lacks, researches, sends idle units on errands (tools and gear from
  its stores, Prospecting, Stone to spent nodes in reach, a packed Wheelbarrow set down, an Ore or Sulfur deposit brought home in
  a Wheelbarrow every 6 hours when it has none), keeps its Forges supplied, and arms up to 3 bombers at dusk while at war.
  Tested on map 0 (15 factions) with `land steward`: every faction did each of these in 2-minute runs.
- No tool locks (owner, 2026-12-18): Fell, Load, Dig Up and Dig Road work without the tool at a quarter of the pace (NO_TOOL_SPEED);
  only Prospecting and digging a Mound need a Shovel. Tested: bare hands felled a tree and loaded a Boulder.
- G: Packed Wheelbarrow, Wagon and Airship items; Set Down from the item's menu, like Plant.
- H: the Research tree at the Altar (18 nodes, 4 branches), with Widgets spent from your stores and packs.
- I: Prospect: 5 Mounds found 34 to 94 tiles away, all dug in time, 1 to 5 Widgets each. A heavily loaded unit (speed 0.8)
  could not reach one 53 tiles away within the minute.
- Sulfur (owner, 2026-12-18): Sulfur Deposits of its own, mined for Sulfur Ore, running out into a Spent Sulfur Deposit after 8,
  regrown by 5 Stone in 48 hours. Ore no longer gives Sulfur Ore. NPC citizens Auto-Harvest Sulfur Deposits too.
- Stockpiles (owner, 2026-12-18): a Sulfur Stockpile and a Bomb Stockpile with models. Auto-Haul puts ore, ingots, Sulfur and
  Bombs in their own stockpile first, brings Iron and Sulfur Ore to Forges, and carries what a Forge has smelted out to the stores.
