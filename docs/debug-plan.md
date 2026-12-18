# Debug plan: what to test and fix next

Written 17 December, after the raid tournament was paused. Every test here follows docs/test-plan.md's rules: at most 3 real
minutes, the scene pre-set so only the behaviour under test has to happen, one line of numbers, and fixes in the real game,
never in test-only code.

## 1. Real NPC factions don't use any of the raid work yet (first)

An audit of the real game (not the Tests scene) found:

- **NPC factions never craft.** No role or rule works a crafting prop (npc_roles.cpp, faction_rules.cpp), so an NPC faction
  never smelts ore and never makes a Bomb. The bomb raiding code (raid.cpp) runs for "NPC units carrying Bombs", and in a
  real game no NPC unit ever carries one.
- **NPC raids are the old kind.** commerce.cpp's raiderSystem sends one hostile unit at a time to grab from the player's
  stores (Raider). It breaks nothing and doesn't use bands, waves, sieges or the attack strategies.
- **NPC bases come only from MAP/BLUEPRINT plans** (npc_builders.cpp). The tournament's designs (base_design.cpp),
  growing from a starter, stone on the outer walls, hardening and trapping breaches, are used only by the raid tests.

Steps, each with its test:

| Step | What | Test (3 min) |
|---|---|---|
| 1a | NPC crafting: a faction with a Forge and a Bomb Machine smelts its ore and keeps a stock of Bombs (Auto-Craft by its citizens, as yours do) | `npc.makes_bombs`: ore in its stockpile, both props built; 2 Bombs made |
| 1b | NPC bomb raids: a faction at war sends a band (RaidUnit, 3 to 6 units, 8 Bombs each, waves) at its enemy's base, in place of a lone Raider once it has Bombs | `npc.bomb_raid`: two factions at war, a house with a barrel; breached and the barrel taken |
| 1c | NPC raid-proof bases: a Faction Rules choice that builds the tournament's best design (now maze2x4H: rooms, stone on the outer walls, breaches hardened and trapped), growing from its starter | `npc.base_starter`: an empty claim; the starter closed in within the time a fresh faction gets |
| 1d | Defenders answer Bombs: a lit Bomb or a planting raider in a claim raises the alarm and guards go for the planter | `alarm.bomber`: a raider planting at a door; guards reach it before the 2nd Bomb |
| 1e | Your units: an Auto-Craft worker at a Bomb Machine and Auto-Haul of Sulfur Ore to a Forge | `bomb.make_worker`: one citizen, ore in a stockpile; a Bomb made with no orders |

## 2. Raid balance (paused)

The last fair generation: raiders broke 15 of 16 bases by day 3. Before it resumes, pick one:
- score how long a base lasts (nights survived, items kept a night), so lasting longer counts;
- fewer Bombs a night (the home stock per night, not per carry).

Open bugs seen in the runs:
- one builder in every set leaves its pen at the first raid (put back with a warning; the cause isn't found);
- the starters of tower, tower_ring and ring3^2 take their upper floors along (about 220 pieces) and don't finish by hour 48;
- a band besieging a Perimeter Gate always uses a corner spot.

## 3. The bomb chain in play

- `bomb.make` (built): the Forge smelts Iron Ore and Sulfur Ore; the Bomb Machine makes a Bomb from 2 Sulfur and 1 Stone.
- Still to check by playing: Ore gives Sulfur Ore 1 time in 4; a Forge fed both ores keeps working through both; the Bomb
  Machine shows in the Build tab with its model and makes Bombs from the Crafting Order panel.

## 4. Item sprites

All 166 items have a painted sprite. Checked by eye on a contact sheet (out/art_preview) and in the Debug Room
(`KOBOLD_CAPTURE=objects`, the items view). A review on 17 December found 46 that came out as grids, bars, rakes, faces
in hoods or the wrong thing; those now start from drawn shapes (tools/item_shapes.py) and were repainted. Known weak
spots: the thinnest weapons (rapier, swords) are small at 64 px because they are drawn on the diagonal.

## 5. The rest of docs/test-plan.md

Steps 2 to 4 there are still not built: needs and daily life, work and economy, building, combat, movement and paths,
claims, player control, saves and editors. Suggested order after section 1 here: combat (fights are what raids lead to),
then movement and paths (stuck units spoil every other test), then saves (Bombs, RaidUnit and KeptBase are not saved:
a save mid-raid drops them).
