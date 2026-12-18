# Raid defence: bases designed against Bombs

A core loop of the game: attackers break in with Bombs, defenders design and build bases that make that slow and costly, and keep
their loot. This is the design, the rules that follow from the bomb numbers, and the tests that measure it (`raid.defense`,
`raid.attack`).

## What a bomb can and cannot do (bombs.h)

- 15 damage to every building piece in its 3x3 tiles, on its floor and the floors next to it. A wooden door (60) takes 4 bombs, a
  wooden wall or foundation tile (240, four doors) 16. Stone takes 2x, iron 2.5x, crystal 3x. Perimeter pieces 10x (a wooden Perimeter Gate 40).
  A Mega Bomb does twice that and reaches 2 tiles, an Omega Bomb three times and 2.5 tiles (bombs.h).
- 40 damage to every living thing in its 3x3. Anyone within 3.5 tiles of a lit bomb runs clear: a bomb clears its own spot.
- A bomb is put down on a free tile on the ground or a finished floor, beside what it is meant for.

## What follows for a good defence

1. **Doors are the way in.** A door is a tenth of a wall, so raiders go for doors (the cheapest way: `stuckBlocker` weighs every piece
   by its health, 20 a door's worth). Every door is a weak point; every door the raiders must pass is a cost to them.
2. **No two doors in one blast.** A bomb hits 3x3. Two doors within 2 tiles of each other (a door, then a second door right behind
   it) are opened by the same 4 bombs. Doors of successive walls must be at least 3 tiles apart, so each is a separate 4 bombs.
3. **Corridors at least 2 tiles wide between walls.** A bomb against an inner wall reaches 1 tile out: with a 1-tile gap it also
   hits the outer wall from inside. 2 tiles keep each wall to its own bombs.
4. **Doors offset round the rings.** An outer door on the east, the next ring's on the west: raiders walk half the corridor (time
   under the guards' arrows), and they cannot line up the doors.
5. **Walls thicker than doors are strong.** A raider takes a wall only when it is cheaper than the doors on the way: two doors in
   a row (8 bombs) are far cheaper than one wooden wall (40), so material matters: stone or iron walls with wooden doors still
   leave doors the weak point, but every door costs 2x or 2.5x more in stone or iron.
6. **Traps behind doors.** A Trap one tile inside a door holds the first raider through it (TRAP_HOLD_SECONDS) for the guards, then
   stays shut until a defender resets it.
7. **Loot in the middle, away from outer walls.** Stores against an outer wall are one bomb from outside.
8. **Upper floors on inner walls only.** A floor tile more than 4 tiles from what holds it falls (collapseCheck), so an outer wall
   blown can drop a floor: hold upper floors on inner walls.

## Defence strategies (base_design.h, `defenseStrategies`)

A strategy is a layout and conditional rules for keeping it up. Every base must fit inside its Altar's claim (radius 25) and leave
room for other buildings, so the strong ones go **up**, not out: the loot on upper floors behind the core's walls on every floor,
reached by a ladder from the core's ground floor. A bomb on the ground reaches one floor up, so loot two floors up is out of
reach of any blast outside.

| Strategy | Layout | Rules |
|---|---|---|
| compound | rooms with their uses round a courtyard with the Altar in it: a great hall (tables, seats, torches) with a kitchen and a forge off it, barracks (8 beds), a gatehouse (the way in, a trap inside), and south a hallway cut by doors with bedrooms and a bath off it and a storeroom behind each, the loot spread over the storerooms; a Perimeter round it all, its Gate on the raiders' side | rebuild doors first |
| compound_open | as compound, no Perimeter | rebuild doors first |
| vault_walled | vault, and its Altar, inside a Perimeter | rebuild doors first |
| keep | the core only, one door, a trap inside it | rebuild doors first |
| vault | one ring round the core, offset doors, traps | rebuild doors first |
| courtyard | four towers of 2 by 2 rooms at the corners of an open yard, a hallway room between each two, one way round (no loop), loot upstairs in the towers (a ladder in each) | rebuild doors first |
| tower_ring | one ring, loot on floors 1 and 2 | rebuild doors first |
| deep_vault | two rings, one floor | rebuild doors first |
| walls_first | as vault | walls rebuilt before doors; a trap inside a breach |
| vault_adapts | as vault | a piece that broke is rebuilt one material tougher (wood, stone, iron) while the stock lasts; a trap goes on the tile inside it |

**Rooms, not halls.** With a wall four doors strong (16 bombs; these designs were made when it was ten), what a raider pays to
reach loot is the doors on its way, 4 bombs each, or a wall where that saves more than four doors. A
big open area behind one door costs one door, however big. So halls, maze and courtyard cut the base into rooms of 3 by 3, each
behind its own door, joined in a tree (one way to each room). Each door goes where it is farthest from every other door, so one
blast opens one door. The loot is spread one barrel to a room, deepest rooms first, then a second barrel to each, and so on, and
the stockpiles after the barrels. Every barrel past the first costs the raiders more doors.

In the ring designs the building stock is kept in stockpiles on the core's ground floor: what the faction rebuilds with is behind its walls too.
`planBombsToCore` scores each design by the fewest bombs that open a way to the core.

**Building and keeping it up** (`keptBaseSystem`): while the faction may build, every 5 s each piece of its plan that is not
there (not built yet, or broken) is laid as a blueprint for its citizens: the foundation (all at once at first), then walls and
doors (doors first or walls first by the rules), then each floor up; a piece standing on what is not built yet waits for it. A
piece laid 6 times without standing is given up. No plan files are used.

## Attack strategies (raid.h, `attackStrategies`)

Raiders go in bands of 3 that never fight, in waves from their home (in the tournament, 8 Bombs a carry, refilled each wave). Each band's plan is a set of conditional choices:

| Strategy | Choice |
|---|---|
| cheapest | the piece on the cheapest way to the nearest loot (doors first), one bomb at a time |
| straight | the piece on the straight way to the loot |
| together | every raider with Bombs plants at once round the piece (as many as it takes) |
| two_in_one | a spot whose blast hits two pieces in the way first |
| stores_first | the stockpiles (what the defenders rebuild with) before the barrels |
| probe_traps | once the way is open, one goes in first to set off any trap; the rest follow 12 s later |
| together_two | together and two_in_one |
| all_tricks | together, two_in_one and probe_traps |

Once the way is open they take a barrel whole, or 100 items from a stockpile, and carry it home, where it is theirs. One downed
drops what it carries.

## The tests: raid.defense and raid.attack

- **16 sets, each in its own three zones** of ground, in 4 columns and 4 rows of the Debug Room, each set its own test
  faction (Test Faction 1 to 16, made for the test only); everything else is no ground at all
  (`zonedFlatSource`: drawn black, not walkable, not seen through), so no set's units meet, see or get in the way of another's:
  - the **building zone** (64 by 64): the defenders' Altar (kept fuelled by the test: an unfuelled Altar wears away in 48 hours and
    its claim's props lose their owner) and base, and 3 builders (citizens, no guards: the test is of the base, not of fighting);
  - the **raiders' zone** (32 by 48) east of it and open into it: 3 raiders of one shared raider faction wait there out cold out of
    turn, and bring loot to their drop point in its middle, where it is destroyed;
  - the **defenders' waiting zone** (24 by 16) south of it and apart: the builders are penned there out cold during raids.
- **The base grows from one barrel.** A faction starts with one barrel, 100 wood and 20 stone in stockpiles on a finished 3 by 3
  foundation, and nothing else. Each morning it is given one more barrel, 100 more wood and 20 more stone (a fifth of the wood, each
  stone piece twice as strong): about what 3 builders lay in a day, so the stone is short and where it goes is the design's choice
  (its stone plan: docs/raid-tournament.md). Wooden pieces the stone pays for are rebuilt in stone from noon to 10 pm. Its strategy's plan is drawn for 20 barrels and
  6 stockpiles and laid stage by stage as the wood allows; a new barrel waits on the start foundation till a barrel spot of the plan
  is built, then is carried to it (the plan's order of spots is the strategy's choice of where loot goes).
- **raid.defense**: a design per set from the tournament's pool (docs/raid-tournament.md), every band on `together_two`; at the end
  designs doing 50% worse than the average (and a barrel worse) are dropped and replaced. **raid.attack**: an attack strategy per band, every
  set on the best defence so far.
- **A base grows from a starter** (base_design.h planBuildLayers): first the rooms that hold its first 3 barrels and its
  stockpiles, closed in by their walls, then each room or ring one wall further out, the Perimeter last; a layer is finished before
  the next is begun. The first morning brings the starter's wood (a fifth more for waste) if that is more than the day's 100; the
  extra is not counted in the score. Before this, a base laid its whole plan's foundation first and ran out of wood: at the first raid
  most designs had built 9-62% of their plan, and the score measured plan size, not design.
- **The first 48 hours are all building**, then the sides take turns of 12 hours, raiders first, till day 20 (the run starts at
  midnight; a day's raid is midnight to noon). Everyone works every hour: the test factions' schedules are all Work, no sleep and no
  free time. If no raider anywhere has taken anything by the end of the first day, the run is stopped as broken. The raiders have
  8 Bombs a carry, refilled each wave, filled up again whenever they get home (get in, take loot,
  bring it to their drop point, where it is destroyed).
- **Out of the game**: a faction left with no barrel after a raid is out (no more barrels, wood or building). The test should be
  hard enough that at least half the factions are out by day 20; if fewer are, it is made harder (fewer builders, less wood, more
  raiders), if all are out early, easier.
- **Score: items lost**: barrels gone (100 items each) plus the stock raiders took home; wood built with is not lost. Ranking:
  those still in by items lost (fewest first), then those out, the later out the better.
- **Out of turn, a side is penned**: moved to its waiting zone (builders) or the corner of its zone (raiders) and kept out cold with full health, so it does nothing and gets
  in nobody's way. Nobody sleeps. A raider downed in its hours is back at its drop point at once with full health and its Bombs. What raiders carry at noon they drop.
- **Sieges**: with nothing on the way to the loot that one wave can break, a band works on the cheapest piece anyway (100 Bombs at most),
  wave after wave. A piece mends a tenth of its health an hour, but not for an hour after a Bomb hurt it (bombs.h BombStruck), so a
  siege adds up: a Perimeter has to earn its score.
- **Every room has a way out**: a design is checked as it is made (a walk from outside, through doors and up ladders, to every floor
  tile); a shut-in room gets a wall made a door, and a run with tiles still shut in says so.
- **The graph** (drawn in the game while the test runs, bottom left): two panels, a line per set in its faction's color, a point each game
  hour. Left, the defenders' items kept: barrels (100 each) and wood in the base, plus wood spent on building. Right, the raiders'
  take: items carried home (barrels 100 each) plus building pieces broken, by bombs or blows (`BrokenTally`, by the pieces' faction).
- A line per set each morning: items lost, barrels, stock, pieces built, what was taken and dropped, pieces missing and laid,
  hardened, traps, and each storey's pieces built / blueprint / missing / given up.
- **Rooms** (`rooms.h`): each morning's line counts the base's rooms by use: a room is finished floor closed all round by walls and
  doors, with a door (or a ladder up into it); what stands in it says what it is (a Forge a forge, a Stove a kitchen, a Water Pump a
  bath, beds a bedroom or barracks, stores a storeroom, tables and seats in a 5 by 5 or bigger a great hall, ...), and it is lit
  when a torch or fire is in it or a Wall Torch faces into it.
- **Raiders bomb their way in**: they never pick a lock (`NoLockpicking`: every unit can pick a level-1 door, which would make doors
  free), and Perimeter Gates are shut through the raiders' hours (an NPC faction otherwise leaves its gates open).
- **Stats only** (F3, or `Test-Kobold raid.defense -Stats`): no world is drawn, only how far the run is (the day, the pace, about
  how long it has to go, a bar across its days), the graph and a table of every set (barrels kept, items lost, pieces built, what
  raiders took and broke, the day it went out), best first; the frame goes to the simulation. The simulation is what takes the time (about 4 game days a real minute either way), so this is for reading the
  numbers, not for speed. Each morning the standing is written to `control/raid-progress.txt` too, so a run closed early still
  leaves what it found.
- **Drawn plain** (`tests.plain`): units as squares of their faction's color, models as gray shapes, no textures, effects, clouds or
  labels, always noon's light, at x64 and half resolution. 20 days of 16 sets take about 5 real minutes (the raid tests may run 15).

## Problems to watch, and how they are met

- **Raiders stuck on a spot they cannot reach** (a door inside a building): bomb spots must be walkable from the raiders
  (`stuckReachable`), else the next spot or piece.
- **Raiders bombing their own way shut**: blasts break, they never build; a fallen floor can block a corridor; the cheapest-way
  search finds the new way.
- **Defenders hurt by their own guards' bombs**: defenders have none; raiders' bombs hurt defenders in the blast, and they run.
- **Traps on defenders**: a Trap only takes units hostile to its owner.
- **A sprung Trap blocking the way**: a sprung trap is open ground; it only holds whoever it caught.
- **Endless respawn**: the test runs a set number of days; the measure is what is left.
- **A base that does not fit its claim**: its foundation is not laid where the claim does not reach; the test reports the
  foundation check and the pieces built.
