# Bombs and raiding: plan

The goal: Bombs as an item and a placed entity, used to raid through a base's pieces; building stability so nothing floats; then NPC
raiding behaviour, then NPC base designs built around being raided.

## Numbers

- Building pieces' health (building.h): a wall 120 (WALL_HEALTH), a door 60 (DOOR_HEALTH, half a wall), times the material's
  toughness. New: a foundation tile has a wall's health (120), an upper floor tile a door's (60). Perimeter pieces stay 10x, and a blast reaches them too (they stand on open ground, not on a foundation). A piece a Bomb hurt does
  not mend by itself for an hour after (BombStruck), so a siege adds up.
- A bomb does BOMB_DAMAGE = DOOR_HEALTH / 4 = 15 to every piece in its blast: **4 bombs break a wooden door**, 16 a wooden wall or
  foundation tile (WALL_HEALTH = 4 doors = 240; it was 10 doors until 2026-12-18, and save version 22 scales older saves' walls).
  Stone, iron and Dragon Crystal pieces take 2, 2.5 and 3 times as many (materialToughness).
- The blast: the 3x3 tiles round the bomb, on its own floor, the floor below and the floor above (27 cells). Every living thing in
  it loses BOMB_UNIT_DAMAGE = 40 health. Anyone within BOMB_DODGE_RADIUS = 3.5 tiles of a lit bomb runs 5 tiles clear and waits
  (BombDodge; no work is picked up meanwhile); units of yours run too, whatever their orders (the order goes on after the blast).
  With several lit, it runs away from all of them, to a spot a tile clear of every lit one's reach where there is one, and runs again
  if a bomb lit since reaches where it was going. It runs only to a spot it can reach at once: first one in a straight line with no
  wall, door or closed ground between, else any it can walk to (a spot past the door being bombed left it standing in the blast). One
  whose walk would end within a lit bomb's reach turns away before it gets there, and a unit running from a bomb leaves its squad's
  place (steering.cpp) and its raid task until the bomb has gone off. A raider on its way to plant waits there till the bomb has gone off, then goes on.
- Fuse: BOMB_FUSE_SECONDS = 4 game seconds, flickering red faster as it runs down.
- **Three kinds** (props.txt's `bomb:item:power:reach` flag; all made at the Bomb Machine). Power multiplies both damages; reach is
  in tiles from the bomb's own, so 1.5 is the 3x3, 2 adds the tiles 2 straight off (13), 2.5 those a knight's move off too (21).
  The fireball, sparks and smoke grow with the reach (Puff::scale), both of the material's booms play for the bigger two, and
  those near a lit one run as much further.

  | Bomb | item | made of | power | reach | wood / stone / iron / crystal door | sprite |
  |---|---|---|---|---|---|---|
  | Bomb | 166 | 2 Sulfur, 1 Stone | 1 | 1.5 | 4 / 8 / 10 / 12 | bomb.png |
  | Mega Bomb | 168 | 4 Sulfur, 2 Stone | 2 | 2 | 2 / 4 / 5 / 6 | bomb.png in yellow |
  | Omega Bomb | 169 | 6 Sulfur, 3 Stone | 3 | 2.5 | 2 / 3 / 4 / 4 | bomb.png in red |

  So four of the right kind break a door of each material: Bombs wood, Mega Bombs stone, Omega Bombs iron and crystal. The
  yellow and red sprites are made by `tools/make_items.py "Mega Bomb" "Omega Bomb"` (RECOLOURED); tests `bomb.tiers` and
  `bomb.reach`.
- **One bomb to a tile** (2026-12-18; Plant 4 Together, which stacked a bundle that blew as four, is gone). Bombs are never put
  on a tile that has one, or that some order is already sending one to. Several bombs whose blasts reach a piece, each on its own
  tile, break it faster: a Bomb reaches a door from the three tiles in front of it (and the three behind), a Mega Bomb from the
  tile two straight out too, an Omega Bomb from five in the front row and three in the next. For example, four Mega Bombs:

  ```
  0D0     0 wall, D door
  BBB     B a bomb, on a tile of its own
  xBx     x open ground
  ```

  The item menu's **Plant** picks spots one click a tile, the blast's reach outlined in orange round the pointer and the spots
  already picked in green, till right-click or every bomb of that kind it carries has a spot (BOMB_ORDER_SPOTS = 16 at most). The
  unit walks to each in turn and lays one there, unlit (BombLaid); once the last is down it lights them all, so they go off
  together and it is never among lit ones while laying. An order cut short (another order, knocked out) has what it laid lit
  within a second. Test `bomb.several`.

  **Everyone plants by these rules** (reviewed 2026-12-18). A player's clicks, NPC raiders and the Debug Room's tests all send a
  unit carrying the bombs (`orderPlantBomb`), which refuses a tile some order already has and never gives a unit more spots than
  it carries bombs for (of that kind, and in all). NPC raiders pick their tiles as a player would (`bombSpotsReaching`): each bomber
  its own free tiles whose blast reaches the piece, as many as the piece still needs after what is already on its way to it
  (`bombDamageComing`: bombs down and spots raiders are sent to), up to what it carries, laid and lit together; one bomb a look
  for the plans that bomb one at a time. Never a tile behind the piece: one inside the house whose door it is, got to only through
  that door or another locked to the raider, is shut in (`stuckShutIn` looks out from the spot, a few hundred tiles at most; the
  walker's own search, `stuckReachable`, said yes whenever there was open ground round the walker), so a Bomb has three tiles at a
  door, not six. Whether the raider can walk to a spot at all is asked of the navigation regions (`walkOverGround`), not a search of
  the ground for every spot (a raider weighing three kinds of bomb asks for spots three times). A bomb
  put down without a unit (`placeBomb`: the Developer panel's Props, a level) goes only where a planted one could. Every Debug
  Room case fails at once if two bombs share a tile.

  **Which kind a raider plants** (`bombKindFor`, raid.cpp): the weakest that does the job, so the strong ones are kept for the
  doors that need them. That is the first kind it carries enough of for what is left of the piece, in at most two volleys from the
  tiles it has at it; failing every kind, the one whose single volley does the most. With a Raid Mode bomber's load (8 Bombs,
  4 Mega and 4 Omega Bombs) that is Bombs on wood (4: three, then one), Mega Bombs on stone (4), and Omega Bombs on iron and
  crystal (4 each). Test `raid.materials`.

## Stage 1: the bomb (done; `test bomb`, `test stability` all pass)

1. **Sulfur Ore** (item 167, tags `ore, sulfur_ore`): Ore sometimes gives it instead of Iron Ore (props.txt `alt_item`, 1 in 4).
   A Forge smelts it into **Sulfur** (tag `sulfur`): the Forge's input is `smeltable`, any item with a `smelts_into` in
   itemdb.txt (Iron Ore into Iron Ingots, Sulfur Ore into Sulfur), each made into its own item.
2. **Bomb** (item 166): made at the **Bomb Machine** (a crafting prop, Forging) from 2 Sulfur and 1 Stone, 1 a batch.
3. **Planting a Bomb** (the item menu's Plant): the pointer places a Bomb prop with the same checks as placing a wall piece (a free
   spot, on the ground or a finished floor, one bomb to a tile). The unit carrying it walks there and plants it (a PlantBomb
   order); the bomb leaves its inventory only when planted.
4. **The Bomb prop**: owned by the planter's faction, flickers red over its fuse, then explodes: a flash, fire sparks and smoke
   puffs, a blast sound, BOMB_DAMAGE to every piece in the blast, pieces at 0 broken (breakBuilding).
5. **Stability**: after anything breaks, every upper floor tile must be held up: a tile with a finished wall, door, ladder or stairs
   under it on the floor below, or within FLOOR_SPAN = 4 tiles of one through floor tiles of its own level. What is not held up
   falls, with everything standing on it and above it. A foundation tile that breaks takes what stands on it (as now). A unit whose
   floor falls in falls with it, to the floor below or the ground, losing 15% of its greatest health a storey (FALL_DAMAGE_PER_STOREY).
   A unit stranded upstairs (its ladder or the floor round it broken) whose walk has no other way down steps
   off the floor's edge instead: through a broken wall, an open side or a hole, onto the floor below or the ground, hurt the same
   way, never when the fall would knock it out (`startDrop`, `planRoute`; test `climb.drop`).
6. **Tests** (Tests scene, `test bomb`): bomb.door_four (a wooden door breaks on the 4th bomb, not the 3rd), bomb.wall_eight (on
   the 16th), bomb.area (one bomb by a door: 3 wall/door pieces, 3 foundation and 3 floor tiles hit, nothing else), bomb.plant (a
   unit of yours walks over and plants it), bomb.dodge (6 citizens round a lit bomb all get clear, none hurt), bomb.hurt (set off at
   once: the 3 units in its 3x3 lose 40, one 3 tiles off nothing, measured at the blast, before anyone heals), stability.overhang (a
   10x3 house loses its walls past the 3rd column: the 20 floor tiles within 4 stay, the other 10 fall). In door_four, wall_eight,
   area, plant, several and tiers a unit of yours carries the bombs and plants every one, as a player would (the next once the last
   has gone off); only dodge, hurt and reach, which measure the blast itself, put theirs down with `placeBomb`, one to a tile.

## Stage 2: NPC raiding (started)

Built (raid.h, raid.cpp; test `raid.breach` passes): every 3 s an NPC faction whose units carry Bombs picks, of the hostile
factions' finished walls, doors, Gates and Perimeter pieces within 80 tiles, the one that takes the fewest Bombs it has (at most
40), the nearer first among equals; its nearest carrier plants at a free spot whose blast reaches it, on open ground outside, one
bomb at a time (or, for the plans that bomb together, each bomber as many as the piece still needs, each on a tile of its own),
running clear each time, until the piece is down. In the test, 4 raiders with 2 bombs each walk round a house to its far-side door
and break it with exactly 4 bombs in 64 s (65 s after the placement review of 2026-12-18).

Raiders keep their Bombs: an NPC faction's raiders are its citizens, and their Auto-Haul task used to put everything they carried
into their own store, Bombs too (the test once read "5 bombs used" with 2 of them in the raiders' store and the door still
standing). A haul task now leaves on a unit what it carries to fight with (`keptOnHand`, prop_use.cpp): its Bombs and the
ammunition of the ranged weapon in its hand, so a citizen archer keeps its arrows too. A store order given by hand still stores
everything.

Still to do:
- A faction at war with another, with Bombs in its stores, sends a raid squad: carriers pick the weakest way in (a door: 4 bombs,
  before a wall: 8), plant them together, then go in through the gap to the Altar or stores.
- Defenders: a bomb planted on their pieces raises the village alarm; guards go for the planter and the bomb.
- Factions mine Ore and make Bombs when at war (a crafting order kept stocked).
- Tests: raid.picks_door, raid.breach (a squad with 4 bombs gets through one door), raid.alarm (defenders go for the planter).

## Stage 3: NPC base designs against raids (after)

- Plans in MAP/BLUEPRINT that make raiding cost more: doors behind a second wall (an airlock), stores in the middle away from
  outer walls, iron or crystal on the outer pieces, upper floors held by inner walls so one blast does not drop a floor.
- The builder picks such plans once its faction has been raided, or is at war.
- Tests: design.bombs_needed (the bombs a plan takes from outside to its store, worked out and compared between plans).
