# Test plan: short, pre-set Debug Room tests for every part of the game

Status: step 1 built (the Tests scene, the `test` and `sanity` commands, `Test-Kobold`, the NPC sanity watch, and the felling, perimeter, roles, alarm and sanity cases). Steps 2-4 are not built yet.

## Rules every test follows

- **3 real minutes at most per test**, set-up included. A test stops as soon as its check passes or can no longer pass,
  with a hard cap.
- **Pre-set the scene** so only the thing under test has to happen:
  - place pieces, units, trees and items exactly;
  - give units the needs, gear and roles the test wants;
  - set the clock, and age timers (a stump 23½ h old, a hungry unit);
  - skip phases that aren't under test (a test of a wall gap starts with the ring built and one piece missing).
- **Smallest scene that shows it:** 1–2 factions, a handful of units. The 8-faction Siege and the 1,024-unit War are
  kept as frame-rate benchmarks and balance checks with fixed 60 s windows, never to check one behaviour.
- **One line of numbers per test**, PASS or FAIL, e.g.
  `PASS felling.chop 41 s: marked 1 s, stump 22 s, cleared 41 s`. No screenshots unless the test is about how
  something looks.
- **Fixes go in the simulation** (the real game), never in test-only code; tests only set up and measure.
- **One game copy at a time**, as now: tests run in whichever copy is open, one test after another.

## How the tests run (infrastructure, built first)

1. **A Tests scene in the Debug Room** (`app_debug_tests.cpp`). Each test case is:
   - a name;
   - a set-up function that places everything exactly;
   - a cap in game seconds;
   - a check function, run every game second, that returns pass, fail or still going, plus its numbers.
   The scene is live and runs at x16 or less: a small scene keeps x16, and 180 real seconds at x16 is 48 game minutes.
2. **Control commands:**
   - `test list` lists the cases;
   - `test <name>` runs one case;
   - `test <area>` runs every case in an area (`felling.*`);
   - `test all` runs everything, case after case, one game copy.
   Results go to `control/tests.txt`, one line each.
3. **`Test-Kobold`** in `tools/kobold_control.ps1`:
   - checks that no other game is open;
   - runs the cases with a 3-minute cap on each one;
   - prints a pass/fail table and the slowest cases.
4. **Set-up helpers**, shared by the cases:
   - place a finished prop or building;
   - lay an NPC Perimeter ring finished with chosen gaps (reusing `perimeterRing`);
   - spawn a unit with faction, role, gear and needs set;
   - age a timer;
   - set the hour;
   - start the Siege phase or a boss wave directly;
   - put an intruder at a spot.
5. **The existing tests fold into this:** the War AI test (10 s idle with a foe left) becomes a 16-unit `combat.idle`
   case; the capture scenes stay as the visual check.

## The cases, by area

Each case lists **its set-up → what it checks → when it stops** (cap in game seconds).

### 1. Needs and daily life
- `needs.eat`: hungry unit, food in a store → eats; hunger drops below 20% (cap 120).
- `needs.sleep_bed`: 22:00, a free bed → in it within 30 s, Rested rises at the bed rate (cap 120).
- `needs.sleep_ground`: 22:00, no bed → sleeps on the ground at half the Bedroll rate (cap 120).
- `needs.too_scared`: 22:00, a hostile inside the claim → nobody falls asleep, sleepers wake (cap 60).
- `needs.rest`, `needs.heal`: tired unit and chair; hurt unit and medicine → used, values recover (cap 120).
- `daily.recreation`: 15:00, 6 citizens with a table, a fire and space → at least one Socialize, Sit, Play and Dance
  each (cap 180).
- `daily.schedule`: the clock stepped 05:00 → 06:00 → 14:00 → 22:00 → each unit's activity is the default schedule's
  (cap 30).

### 2. Work and economy
- `work.harvest`: unit with Auto-Harvest beside a tree and an empty store → logs gathered and hauled (cap 120).
- `work.haul`, `work.haul_ground`, `work.supply`: items on a unit or on the ground, store in claim → moved; a
  blueprint gets its logs (cap 120).
- `work.craft`: crafting prop with inputs and a craft order → item made, inputs used (cap 180).
- `work.passive`: campfire with fuel and raw food → cooked food in its output (cap 180).
- `work.share`: hungry unit, ally with food → handed over (cap 60).
- `work.stall`: stall with stock and a keeper, another faction's shopper → a sale, stock and money move (cap 180).
- `work.wheelbarrow`, `work.wagon`: loaded barrow pushed to a store; wagon pulled at three quarters of the speed (cap 120).
- `work.taming`: animal in a taming cage → tamed in its time (aged near done; cap 60).

### 3. Building
- `build.blueprint`: one supplied blueprint and one builder → finished in its build seconds ±10% (cap 120).
- `build.house`: a small saved Building Blueprint laid by an NPC faction, materials stocked → all pieces built (cap 180).
- `build.free_blueprint`: free blueprint → finishes itself in an hour; unfinished one deleted after a day (aged; cap 60).
- `build.stairs_ladder`: blueprint on the upper floor → reached and built via stairs or a ladder (cap 120).
- `build.destroy`: prop broken → Debris left; Clear Junk clears it; Boneheap broken leaves bones (cap 120).
- `build.door_lock`: locked door, a stranger → blocked; picks or smashes it (cap 180).

### 4. Felling and trees (built this session)
- `felling.chop`: one tree marked → stump within 1 game hour, logs dropped, stump cleared (cap 240).
- `felling.in_way`: ring finished but one gap, a tree whose footprint reaches over the gap from the next tile → marked,
  felled, piece laid and built, Perimeter secure (cap 600).
- `felling.claim_sweep`: 20 trees in a claim → 19 marked, one kept unmarked (cap 60).
- `felling.regrow`: an unmarked stump aged 23½ h outside any claim → a tree at the next hourly look (cap 120).
- `felling.guards_chop`: only Fortified units, a marked tree in a wall gap → guards chop it (cap 300).

### 5. NPC Perimeter
- `perimeter.gaps`: ring finished but 6 gaps → laid every quarter hour, built, secure; reports when each gap is laid
  and when it is built (cap 900).
- `perimeter.gate_first`: no Gate yet → Gate laid before any wall (cap 300).
- `perimeter.slopes`: finished ring → four Slopes kept at the far sides (cap 300).
- `perimeter.grow`: claim grown 10 tiles past its ring → the bigger ring is begun once the old one is whole (cap 600).
- `perimeter.rate`: empty claim, Perimeter-first faction of 24 → pieces built per game hour, the number to beat for speed
  work (cap 900, measuring only).

### 6. Roles, guards and duties
- `roles.share`: faction rules 50% Fortified, 20% military → counts reached at the hourly look (cap 180).
- `roles.gate_keeper`, `roles.guard_post`: secure ring with a Gate and a Guard Post → keepers at both (cap 120).
- `roles.patrol`: secure ring with a walkway route → guards walk it point to point (cap 120).
- `roles.build_first`: ring not secure → every guard, keepers too, builds or clears; once secure, back on duty
  (cap 600).

### 7. Threats and the village alarm
- `alarm.on_off`: an intruder walks into a claim → alarm within 1 s and bell shown; intruder downed → alarm off at the
  next look (cap 60).
- `alarm.guards`: archers on walls, melee guard on a walkway, intruder inside → archers shoot, melee guard climbs down
  and fights (cap 120).
- `alarm.citizens_hide`: citizens outside, a finished building, intruder → all inside it within 30 s, none fighting
  unless cornered (cap 90).
- `alarm.stays_on`: intruder caged, carried or playing dead → counted gone; one standing outside the claim's edge (+4)
  → still on (cap 60).

### 7b. NPC sanity under threat
- The sanity watch runs in every live scene and every case: an NPC that goes on with something else for 5 game s while its
  village is on alarm or a foe is near is flagged (what it was doing, its role, why).
- `sanity.recreation`, `sanity.night`: a bear arrives at 15:00 and at 23:00 → nobody plays, dances, sits, sleeps or works
  on while it is about; passes when the bear is down with nobody flagged (cap 180).

### 7c. Bombs and stability (built; docs/bombs-and-raiding.md)
- `bomb.door_four`, `bomb.wall_eight`, `bomb.area`, `bomb.plant`, `bomb.dodge`, `bomb.hurt`, `stability.overhang`: see
  bombs-and-raiding.md, Stage 1. Every piece is laid built at once. Bombs are planted as a player plants them, by a unit of yours
  carrying them (door_four 5 Bombs, wall_eight 17, the next once the last has gone off); only dodge, hurt and reach, which measure
  the blast itself, put theirs down with `placeBomb`, one to a tile. Every case fails at once if two bombs ever share a tile.
- `bomb.make`: a Forge smelts Iron Ore and Sulfur Ore; a Bomb Machine makes a Bomb from 2 Sulfur and 1 Stone.
- `bomb.tiers`: a door of wood, stone, iron and Dragon Crystal for each kind of bomb (Bomb, Mega, Omega), 12 tiles apart, each
  with a unit of yours planting that kind by it one after another till it breaks: 4/2/2, 8/4/3, 10/5/4, 12/6/4. `bomb.reach`:
  the three set off at once on 9x9 foundations with 6 units round each: 9, 13 and 21 foundation tiles hit, and 2, 3 and 4
  units, losing 40, 80 and 120 health (or all they had).
- `bomb.several`: a unit of yours with 4 Bombs, one order: the 3 tiles in front of a wooden door and one two tiles straight out.
  Another spot on a taken tile is refused, a 5th past the 4 it carries is refused, a Bomb put down on a tile with one is refused;
  all 4 are lit together once the last is down, the door goes down 45 at once (the one two out does not reach it; it stands at
  15), and the unit is unhurt with none left.
- `raid.materials` (a few real seconds): a 5x5 house each of wood, stone, iron and Dragon Crystal, and a raider for each carrying
  a Raid Mode bomber's 8 Bombs, 4 Mega and 4 Omega Bombs, planting together. Each must pick the kind its door needs and use no
  other: Bombs on wood (4, three then one), Mega Bombs on stone (4), Omega Bombs on iron and crystal (4 each). It fails at once if a
  raider plants a kind its door doesn't want, or more of one than it wants.
- `raid.tunnel` (3 game days, run with -Stats): a sprawling base from `designTunnelBase(7)`, put
  down finished by `buildPlanNow`: a main tunnel from the way in forks into west and east arms, lined by 32 rooms, each its own
  size (3-7 tiles inside), 1-4 storeys, reached by a tunnel door, a corridor or only through its neighbour, many with doors between
  neighbours, each a kind (store, vault with a Trap, armory, barracks, workshop, hall, pantry with full stockpiles, decoy with all its
  barrels upstairs). Nobody home, no Altar (nothing mends). 3 bombers (8 Bombs each, refilled at home) and 7 loot carriers
  (RaidUnit `carrier`: no Bombs, they go for stores once a way is open) take all they can. The note gives barrels and items taken by
  each day's end, Bombs planted, doors still standing. Stopped as broken if nothing is taken in the first day.

- `raid.city` (3 game days, about 40 real s stats only): a town from `designCityBase(7)` on ground of its own: boulders (grey Rock
  tiles nobody walks on, debug ground only) with round clearings, tan Road winding between them, 64 buildings fitted beside the
  roads (5x5 to 20x20; L, T, U, cross, circle, oval, two-oval and now and then box shapes; 1-4 doors out, inner walls with doors;
  1-3 storeys; kinds as in the tunnel), each of its own material (wood, stone, iron or Dragon Crystal). Barrels hold 4 iron ingots
  each in wood, 8 in stone, 10 in iron, 12 in crystal; stockpiles are full. 32 raiders: 20 bombers (8 Bombs, 4 Mega and 4 Omega
  Bombs each; each bombs its own nearest shut door, empty ones go home for more) and 12
  carriers with Wagons (park outside, carry loot to the Wagon, pull it home full). Home has a Raider Barrel (tests only): what
  comes home is counted and gone. The note gives items by day, barrels emptied, Wagon loads home and what the wagoners are doing.
- `building.catalog` (a few real seconds): the 64 catalog buildings (`building_designs.h`, 8 purposes in 9 shapes; 72 since the Compound shape) built finished
  by `buildPlanNow` for one faction, in rows. Passes when no piece is missed, each has the storeys it was meant to have, no upper
  floor falls at the game's own collapse look, no plan leaves a floor tile unheld (`planUnheldFloors`), a second `connectRooms`
  pass finds no room shut in, every room `roomsOf` finds is lit, and each building has the rooms its purpose promises (a Cottage a
  bedroom, Barracks barracks, a Kitchen a kitchen, a Great Hall a great hall, a Storehouse or Vault storerooms, a Workshop a forge
  or workshop, a Guardhouse beds). Each must also be taken for its own purpose by `planPurposeOf`, as NPC builders read plans.
- `build.needs` (a few real seconds): an NPC base of 12 citizens with no beds under a roof, building before its Perimeter. Passes
  when the first building it lays is one `planPurposeOf` takes for a Barracks (beds come first, and 12 units is a Barracks' worth).
- `build.custom` (a few real seconds): the same base on a claim of rock but for its camp and a strip 5 tiles wide, too narrow for
  any premade Barracks (the Inn, the narrowest, is 6 by 7). Passes when it designs its own ("Custom ..."), lays it in the strip, the
  design is taken for a Barracks, and the plan made again from its name (all a save keeps) is the same.
- `build.repair` (a few real seconds): an NPC base of 6 with a finished wooden Vault (the catalog's first) kept as its building,
  laying nothing new and no Perimeter. Its front door is broken, and the Trap inside it taken away. Passes when the door is laid
  again in stone at the builders' hourly look and built by its citizens, with a Trap laid on the tile inside it.
- `climb.drop` (a few real seconds): drops off upper floors (`startDrop`, `building.h`). Four houses of yours, a unit of yours on
  each upper floor, three sent to the ground outside: A has a gap in its upper wall and no ladder, so it drops through the gap,
  loses a storey's fall (15% of its greatest health) and walks on; B has whole upper walls and no ladder, so it stays up, unhurt;
  D has the gap and a ladder, so it takes the ladder, unhurt (a drop is only planned when nothing else gets a unit down). C's floor
  is broken under it, so it falls to the ground floor of its house, hurt the same as A.

### 8. Combat
- `combat.duel`: two equal melee units → a result, deterministic with the same seed (cap 120).
- `combat.bows`: archer with 10 arrows vs a dummy → 10 shots, arrows used up, switches to melee (cap 120).
- `combat.idle`: 8 v 8 → nobody idle 10 s with a foe in sight (the War rule, small; cap 180).
- `combat.downed`: a downed fighter → caged by the other side; DealWithDowned and Rescue follow their rules (cap 180).
- `combat.flee_playdead`: a badly hurt unit → flees or plays dead per its traits (cap 90).
- `combat.corpse`: a corpse → decays to bones in its time (aged; cap 60).

### 9. Bosses and the Siege
- `boss.wall_reach` (built): a whole Perimeter laid built, Gate shut, nobody home, a Manticore sent at the Altar from the west →
  it strikes a piece from its body's edge, stays on that piece and breaks it in 120 s (-20%/+30%), then takes the Altar's own
  health in 30 s of strikes (cap 900). The camera follows the boss.
- `boss.unit_reach` (built): a Manticore against 8 guards with swords → both sides land hits, the guards from its body's edge
  (not its middle), it hits them from past a unit's reach (cap 120).
- `boss.offering`: a boss corpse burned at an altar → strength ×(up to 10) (cap 60).
- `boss.approach`: a boss outside a claim → reaches the altar and besieges it, path around the walls (cap 300).
- `siege.waves`: start the waves directly on 2 secure factions → wave 1 spawns, wave 2 comes after the pause when a
  faction clears it (cap 600).

### 10. Wildlife
- `wild.aggro`: bear near a unit → attacks within its aggro range, ignores one out of range (cap 60).
- `wild.patrol_spawn`: patrol-spawn task → animals appear and roam within their area (cap 120).

### 11. Movement and paths
- `move.path`: walk 60 tiles over hills and around water → arrives, no stuck reports (cap 120).
- `move.stuck`: a unit boxed in by props → un-sticks or gives up cleanly (cap 60).
- `move.gate`: shut gate, a stranger and a member → the stranger stays out, the member is let in (cap 120).
- `move.upper_floor`: units on walkways and upper floors move and climb down (cap 120).
- `move.airship`: board, fly over water, land on open ground (cap 180).
- `move.squad`: a squad move order → keeps its formation, all arrive (cap 90).

### 12. Claims
- `claim.growth`: altar with upkeep → radius grows at its rate (aged; cap 60).
- `claim.upkeep`: altar without upkeep → NoUpkeep shown, decay starts (cap 60).
- `claim.loss`: altar destroyed → claim released, Debris left, props fall to no one (cap 30).

### 13. Player control
- `orders.move_attack_use`: a move, an attack and a prop order through the same functions the input calls → each
  carried out (cap 90).
- `orders.behavior_groups`: change a group's task list and schedule → its citizens follow it at once (cap 60).
- `ui.panels`: layouts at 1280×720 and 1920×1080 → Information, Unit, Squad and Debug Room panels start folded;
  every data-length list scrolls; nothing off screen (cap 10, layout functions only).

### 14. Saves, world generation and editors
- `save.round_trip`: a small busy scene saved and loaded → the same counts of props, units, items and components, the
  same needs and orders (cap 30).
- `worldgen.same_seed`: a small map made twice from one recipe → identical ground (cap 60).
- `level.round_trip`: a level captured and applied → the same placements (cap 30).

### 15. Looks and frame rate (kept apart from behaviour)
- `look.*`: the existing capture scenes (objects, light, characters, buildings) and emotes such as the bell and the X;
  compared before and after graphics changes. Only these take screenshots.
- `perf.siege60`, `perf.war60`: the big scenes for exactly 60 real seconds at x1; average and lowest FPS and the
  slowest simulation systems from the Profile build.

## Order of work

1. **Infrastructure:** the Tests scene, the `test` commands, `Test-Kobold`, and the set-up helpers. First cases:
   `felling.*`, `perimeter.gaps`, `perimeter.rate`, `roles.build_first`, `alarm.*`. These cover what was built this
   session, so the felling, faster laying and all-hands changes get checked first.
2. **Daily life, work and building:** areas 1–3.
3. **Combat, bosses, wildlife and movement:** areas 8–11.
4. **Claims, player control, saves, world generation and looks/frame rate:** areas 12–15.

Each step ends with `test all` for what exists so far, and a pass/fail table. When a case fails, the fix goes in the
simulation and the case runs again.

## Open questions

- **The other session's balance rounds run for hours.** Should they also move to the 3-minute rule? For example, start
  the waves directly on factions that already have finished Perimeters, one boss wave per test.
- **Hard-to-pre-set cases** (`build.house`, `perimeter.rate`) may need close to the full 3 minutes at x16. If a case
  can't fit, it is split.
