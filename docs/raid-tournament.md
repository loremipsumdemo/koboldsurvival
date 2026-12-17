# Raid tournament: finding the best bases and the best raids

The raid tests (`raid.defense`, `raid.attack`; docs/raid-defense.md) pit bases against bands of Bomb raiders. This plan turns them
into a tournament: many designs at once, the weak ones dropped and replaced each run, then the raiders' side, then each side
answering the other, until a final pairing of the best base with the best raid. What wins goes into the real game, for the NPC
factions to build and raid with.

## The setup every phase shares

- **16 bases at once** (shorter runs: about 5 real minutes for 20 days), each in its own zones of ground (a building zone, the raiders' zone beside it, a waiting zone apart), each its
  own faction. The game has 15 colored NPC factions, so the tests make test factions of their own (ids 300 on, "Test
  Faction 1" to 16), there only while a test runs.
- **3 builders and 3 raiders a zone.** Each raider carries 8 Bombs and gets more each time it gets home (each wave) in their 12 hours (midnight to noon); with nothing one wave can break they lay siege, wave after wave.
- **What a base is given**, each morning: one barrel of loot (100 items), 100 wood and 20 stone (a fifth of the wood). Stone pieces
  are twice as strong as wood (a stone door takes 8 Bombs, a stone wall 80). Wood used to be 1,000 a day, for 10 builders; 3 builders
  lay about 60 to 100 pieces a day, so at 1,000 there would always be stone to spare and nothing to choose. At 20 a day stone covers
  about a third of a small base by the first raid: where it goes is a choice that matters.
- **The days**: five to build, then a raid every night from day 6 to day 20 (midnight to noon). The side out of turn is out cold in its pen.
- **The score** (fewest first): items missed: of everything a base still in would have been given by the end (a barrel of 100,
  the wood and the stone each morning), what it does not have, built with or kept: carried off, or never given because it went out
  (so going out early costs every day it misses). Then pieces broken, then the pieces of its plan (cheaper is better). A design that runs again keeps the average of all its runs,
  so one lucky night does not decide it.
- **A run that tells nothing is stopped** (docs/raid-defense.md): a unit out of its zones or out of its pen in the other side's
  hours, a builder dead, an Altar lost, moved, another's or not placed. Warnings for what may spoil a result without ruining it.
- **Each run is a generation.** The pool, every design's genes and its scores so far, is kept in `control/raid-pool.txt` beside the
  game; each run reads it, and at the end writes the next generation there and adds a line per design to `control/raid-history.txt`.
  Copies are kept in the repo as `docs/raid-pool.txt` and `docs/raid-history.txt`.

## Plan 1: better base designs

A design is a set of genes, so new ones can be made, changed a little, and compared:

| Gene | Choices |
|---|---|
| shape | rings (walls round a core), rooms (3 by 3 rooms behind doors: a maze, a hallway with rooms off it, or a comb), compound (rooms with uses round the Altar) |
| size | rings 0 to 3; rooms from 2 by 2 to 5 by 5 |
| doors | one per wall (each on the far side from the last), two, or four |
| loot | on the ground or upstairs (1 to 3 floors); in one core, or spread one barrel to a room, the deepest first |
| big room | a 7 by 7 hall (beds for the builders) inside, or none |
| Perimeter | a ring of Perimeter Walls with its Gate on the raiders' side, or none |
| traps | a Trap inside each way in; one added inside each piece that broke |
| rules | broken doors mended before walls (or walls first); a broken piece mended a material tougher |
| stone | where stone goes first: nowhere, the doors, the outer wall, the core, the Perimeter Gate, the cheapest way in, or everything |

"The cheapest way in" is the one that learns where stone counts: the keeper finds the way into the loot that takes the fewest Bombs,
puts stone on its pieces, finds the next cheapest way with that stone counted, and so on: every stone raises what the cheapest way
costs. Stone goes on new pieces while the stock lasts, and between noon and 10 pm the keeper also rebuilds wooden pieces in stone,
in its order, when stone is left over.

The first generation: the 10 hand designs (compound, keep, vault, tower, the others) and 22 made from random genes. Each run:

1. All 16 against the best raid so far (`together_two`: volleys of Bombs, a spot that hits two pieces).
2. Ranked by the score. Only designs doing much worse than the rest are dropped: items missed at least 1.5 times the pool's
   average and a barrel (100) more. A decently good design is never culled; a round where none is that bad drops none.
3. In their place: changes of the top 6 (one or two genes changed, the best changed most often), every 4th a new random design (so
   ideas the pool has lost can come back).
4. Again, until the best 4 are the same for 3 runs in a row (about 6 to 10 runs).

What happened first (two generations, 17 December): the raiders carried 4 Bombs each and only went for a piece one wave could break,
so they never attacked a Perimeter at all (its Gate takes 40). 10 of 16 designs scored 0 and were ranked by their size: the pool
bred cheap Perimeters and learned nothing. Those runs were thrown out (control/raid-pool-before-siege.txt), and the raiders were
given sieges, 40 Bombs each and 12 hours. Every score started again at zero, with the 10 hand designs back in. The next run showed the sieges starting but nothing
breaking: a bomb's blast only reached pieces on foundations, so Perimeter Walls and Gates (on open ground) could not be hurt at all,
in real games too. Bombs now damage them (bombs.cpp), and the tournament started over once more (control/*-before-bomb-fix.txt).

Then three more runs (48 hours of building, then 12-hour turns) showed most bases raided half built: a base laid its whole plan's
foundation first and ran out of wood. Bases now grow from a starter (raid-defense.md). Sieges still never broke a Perimeter: a
count of each band's Bombs showed 0 to 11 planted in three nights. 40 Bombs weigh 60 against a carry limit of 40, so every raider
walked at a tenth of its speed and spent the night on the way. A raider now carries 8 and fetches more each wave, and the scores
started again (control/*-before-carry-fix.txt). The progress file counts each band's Bombs planted, spots found taken and given up.

What each run must teach: every design's row says how many nights it was attacked (a base never attacked tells nothing), and
control/raid-lessons.txt gets a table each run: each gene's designs against the rest (Perimeter or not, each shape, each stone plan,
traps and the rules), the one that made the most difference first, with how many designs each number is from.

## Plan 2: better raiding strategies

A raid is a set of genes too, the choices a band makes:

| Gene | Choices |
|---|---|
| target | the cheapest way to the nearest loot, the straight way, the stockpiles first, the deepest loot |
| siege | keep bombing the same piece across waves, even one that takes more Bombs than a wave carries (today they give up on it) |
| volley | one Bomb at a time, or all at once round the piece |
| two in one | a spot whose blast hits two pieces first |
| traps | one goes in first to set off a Trap, the others follow |
| side | the nearest side, or scout all round for the side with the fewest Bombs to the loot |
| split | all on one piece, or two groups on two |
| haul | each carries one load home, or as many as the night allows |

The pool: the 10 attacks there are now and 6 made from random genes. 16 raids a run, each against one of the best 4 bases from plan 1
(turned round each run, so every raid meets each base): 16 zones. Scored by items taken a night (most first), then by Bombs spent a
barrel (fewest first). The bottom 4 are dropped and replaced as in plan 1, until the best 4 are the same for 3 runs.

The new genes are new raid code (`raid.cpp`): siege, side, split and haul are not there yet.

## Plan 3: the bases answer the better raids

The best 2 raids of plan 2 each take 8 zones. The pool: the best 8 bases of plan 1 and 8 new ones (each run against one raid, the
next against the other), made for what the raids now do
(if they chip at Gates across waves: stone on the Gate, a second ring; if they scout the weak side: no weak side, loot spread). The
same loop as plan 1, scored against both raids together.

## Plan 4: the raids answer the new bases

The best 4 bases of plan 3, 4 zones each, against 16 raids: the best 8 of plan 2 and 8 new ones. The same loop as plan 2.

## Plan 5: the final version

A round robin: the best 4 bases of plan 3 against the best 4 raids of plan 4, every pairing once (16 zones), run three times with the
zones swapped.

- **The base**: the one whose worst result is best (fewest items lost to the raid that hurt it most), not the best on average: a
  real raider will find a base's weak point.
- **The raid**: the one that takes the most on average.
- Into the game: the base becomes the NPC factions' base plan (`MAP/BLUEPRINT` and the keeper's rules), the raid their raiding plan
  (`raid.cpp`); docs/raid-defense.md records the numbers. Then a last check that a real game's NPC faction, with its own units and
  wood, builds and keeps the base.
