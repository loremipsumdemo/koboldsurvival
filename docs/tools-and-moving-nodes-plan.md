# Plan: the Tool Workbench, Shovel, Pickaxe and Hatchet, moving Boulders and Ore, replanting, roads, Dragon Crystals that grow back

Status: **plan only, nothing built.** Written 2026-12-18 from the owner's request:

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

## Part E: Dragon Crystals that grow back

- **Harvest instead of Break:** a Dragon Crystal becomes a `resource` worked with a **Pickaxe** (2 game hours, Mining), giving
  **2 Dragon Crystals**; it leaves a new prop **`SpentCrystal`** (a dull, cracked stub model) instead of vanishing.
  Break by hand stays for a unit with no Pickaxe (1 crystal, and still leaves the stub).
- **Feed it Stone:** right-click the SpentCrystal: **Feed Stone** takes **5 Stone** from the unit (or from a store within reach). After
  **24 game hours** it is a Dragon Crystal again; with no Stone it stays spent for ever. Its glow comes back slowly (drawn: a small
  glow growing over the day, optional).
- Saved: a fed stub's start time (the same `GrowsSince` record as Part C).
- Movable in a vehicle (Part B) whether spent, fed or grown, so a base can keep its crystal inside the walls.
- Test: harvest, feed, 24 h, harvest again; the count of Dragon Crystals in store goes 0 -> 2 -> 4.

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
