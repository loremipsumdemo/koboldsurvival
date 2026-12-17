# Raid defence: bases designed against Bombs

A core loop of the game: attackers break in with Bombs, defenders design and build bases that make that slow and costly, and keep
their loot. This is the design, the rules that follow from the bomb numbers, and the tests that measure it (`raid.defense`,
`raid.attack`).

## What a bomb can and cannot do (bombs.h)

- 15 damage to every building piece in its 3x3 tiles, on its floor and the floors next to it. A wooden door (60) takes 4 bombs, a
  wooden wall or foundation tile (120) 8. Stone takes 1.5x, iron 2x, crystal 3x. Perimeter pieces 10x (a wooden Perimeter Gate 40).
- 40 damage to every living thing in its 3x3. Anyone within 3.5 tiles of a lit bomb runs clear: a bomb clears its own spot.
- A bomb is put down on a free tile on the ground or a finished floor, beside what it is meant for.

## What follows for a good defence

1. **Doors are the way in.** A door is half a wall, so raiders go for doors (the cheapest way: `stuckBlocker` weighs every piece by
   its health). Every door is a weak point; every door the raiders must pass is a cost to them.
2. **No two doors in one blast.** A bomb hits 3x3. Two doors within 2 tiles of each other (a door, then a second door right behind
   it) are opened by the same 4 bombs. Doors of successive walls must be at least 3 tiles apart, so each is a separate 4 bombs.
3. **Corridors at least 2 tiles wide between walls.** A bomb against an inner wall reaches 1 tile out: with a 1-tile gap it also
   hits the outer wall from inside. 2 tiles keep each wall to its own bombs.
4. **Doors offset round the rings.** An outer door on the east, the next ring's on the west: raiders walk half the corridor (time
   under the guards' arrows), and they cannot line up the doors.
5. **Walls thicker than doors are strong.** A raider takes a wall only when it is cheaper than the doors on the way: two doors in
   a row (8 bombs) are still cheaper than one wooden wall (8) plus... so material matters: stone or iron walls with wooden doors still
   leave doors the weak point, but every door costs 1.5x or 2x more in stone or iron.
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
| hall | the core only, a door on every side, no traps | rebuild doors first |
| keep | the core only, one door, a trap inside it | rebuild doors first |
| vault | one ring round the core, offset doors, traps | rebuild doors first |
| vault2 | two rings, loot on floors 1 to 3 | rebuild doors first |
| tower | the core only, loot on floors 1 and 2 | rebuild doors first |
| tower_ring | one ring, loot on floors 1 and 2 | rebuild doors first |
| stone_vault | as vault, in stone (1.5x) | rebuild doors first |
| vault_adapts | as vault | a piece that broke is rebuilt one material tougher (wood, stone, iron) while the stock lasts; a trap goes on the tile inside it |

The building stock is kept in stockpiles on the core's ground floor: what the faction rebuilds with is behind its walls too.
`planBombsToCore` scores each design by the fewest bombs that open a way to the core.

**Building and keeping it up** (`keptBaseSystem`): while the faction may build, every 5 s each piece of its plan that is not
there (not built yet, or broken) is laid as a blueprint for its citizens: the foundation (all at once at first), then walls and
doors (doors first or walls first by the rules), then each floor up; a piece standing on what is not built yet waits for it. A
piece laid 6 times without standing is given up. No plan files are used.

## Attack strategies (raid.h, `attackStrategies`)

Raiders go in bands of 3 that never fight, 4 Bombs each, in waves from their home. Each band's plan is a set of conditional choices:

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

- **8 sets** far apart in the Debug Room (512 tiles). Each: a defender faction with its Altar (kept fuelled by the test: an unfuelled
  Altar wears away in 48 hours and its claim's props lose their owner) and 10 builders (citizens, no guards: the test is of the base,
  not of fighting), 10,000 building stock (6,000 wood, 3,000 stone, 1,000 iron) and 40 barrels of loot waiting in a yard west of the
  Altar, and a band of 3 raiders of one shared raider faction whose drop point is 30 tiles east of the base, sent against that set only.
- **raid.defense**: a defence strategy per set, every band on `together_two`. **raid.attack**: an attack strategy per band, every
  set on `vault2`. (The "best" each side uses is a guess until the tests have measured it.)
- **Every day, from day 1 to day 20**: the builders have 6 am to 2 am (20 hours: build, mend, reset traps; as each floor a
  stockpile or barrel goes on is finished, one is carried in from the yard, a stand-in for hauling it), the raiders 2 to 6 am (4
  hours: get in, take loot, bring it to their drop point, where it is destroyed). What is still in the yard can be stolen.
- **Out of turn, a side is penned**: moved to its own square of ground far from the base (builders south of their Altar, raiders
  north of their drop point) and kept out cold with full health, so it does nothing and gets in nobody's way. Nobody sleeps. A raider
  downed in its hours is back at its drop point at once with full health and 4 Bombs. What raiders carry at 6 am they drop.
- **Score: items left** after day 20 (stock items, and 100 for each barrel), the most wins; the run ends sooner if no set has
  anything left. A line per set each morning: items, pieces built, what was taken and dropped, pieces missing and laid, hardened,
  traps, and each storey's pieces built / blueprint / missing / given up.
- **Drawn plain** (`tests.plain`): units as squares of their faction's color, models as gray shapes, no textures, effects, clouds or
  labels, always noon's light, at x64 and half resolution. 20 days take about 4.5 real minutes (the raid tests may run 15).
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
