# Raid defence: bases designed against Bombs

A core loop of the game: attackers break in with Bombs, defenders design and build bases that make that slow and costly, and keep
their loot. This is the design, the rules that follow from the bomb numbers, and the test that measures it (`raid.duel`).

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

## Base types, by purpose (base_design.h)

The trade-off: every ring and door slows the defenders' own coming and going as much as the raiders'.

- **Vault** (stores, loot): 2-3 rings round a closed core, one door per ring, offset, 2-tile corridors, traps behind doors. Slow to
  get in and out; most bombs to reach the core.
- **Keep** (homes, workshops): one ring, two doors on opposite sides (two ways in for the defenders, two weak points), traps by
  the doors.
- **Hall** (busy places: kitchens, markets): one wall, many doors, quick to use, weak against raids; nothing worth stealing in it.

A design is scored by **bombs to the core**: the fewest bombs on any way from outside to the loot (a shortest path where a door or
wall costs the bombs it takes, open ground nothing). The designer reports it, so designs can be compared and tuned by numbers.

## Automated building (first version)

The defenders' builders design their own plan in code (`designRaidBase`, no files from MAP/BLUEPRINT), sized to the loot they hold,
in the strongest material they can pay for, and lay it like any plan (placePlanAll). Raided factions should later switch their
next buildings to Vaults and Keeps, and rebuild blown pieces at once.

## The test: raid.duel

- **Defenders**: a faction with plenty of stock, 6 guard archers and 6 citizens. Its Vault, designed by `designRaidBase` for 40
  barrels, is put down and built at once (the 3-minute rule: watching ~400 pieces built is its own test, `build.vault`, later). The
  40 barrels of loot stand in the core.
- **Raiders**: 8 units of a hostile faction that never fight (passive). Each carries 4 Bombs. They attack in **waves**
  (raid.h, RaidUnit): they gather at their Altar until every one is up, home and carrying Bombs, then go together; the wave ends when
  none is up with Bombs or on the way to loot. One out of Bombs walks home for 4 more.
- **Respawn, both sides**: a downed unit is taken home to its Altar at once and is up again 30 s later with full health (a raider
  with 4 Bombs). A raider downed holds up the next wave until it is back.
- **Raiders' plan**: the nearest barrel of the defenders; the piece on the cheapest way there (`stuckBlocker`) gets a bomb, from a
  spot beside it they can walk to; with no piece in the way, they walk to the barrel and carry its loot off (the barrel is stolen).
- **Measured**: barrels stolen and when, each ring breached and when, bombs used, raiders downed (respawns), traps sprung, the
  design's bombs-to-core.

## Problems to watch, and how they are met

- **Raiders stuck on a spot they cannot reach** (a door inside a building): bomb spots must be walkable from the raiders
  (`stuckReachable`), else the next spot or piece.
- **Raiders bombing their own way shut**: blasts break, they never build; a fallen floor can block a corridor; the cheapest-way
  search finds the new way.
- **Defenders hurt by their own guards' bombs**: defenders have none; raiders' bombs hurt defenders in the blast, and they run.
- **Traps on defenders**: a Trap only takes units hostile to its owner.
- **A sprung Trap blocking the way**: a sprung trap is open ground; it only holds whoever it caught.
- **Endless respawn**: the test caps time; the measure is how long the loot holds and how many bombs it cost.
