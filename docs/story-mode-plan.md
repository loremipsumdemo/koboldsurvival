# Story Mode plan

Status (17 December): built and playing. Title > Story Mode lists the missions (each unlocked by winning the one before,
best time kept in `story.txt` in the user-files folder); a mission runs on its own baked map, with its goals and clock at the
top left, its Diplomat lines in the banner, and a won or failed window. Saves keep a mission (map source `story`, a `story`
line and `storytag` lines, save version 20). Every mission is beaten by its DEMO-NPC (Watch Demo, or the control file's
`story <n> demo`), which plays it with the same orders a player gives.

How it is made:

- `data/story/mission_<n>.txt`: the mission, read by `src/story.cpp` (every line kind is documented in `src/story.h`).
- `data/story/map_<n>.txt`: its map, baked by `tools/make_story_maps.py` (each map drawn by hand there: a theme, not a
  seed), read by `src/story_map.cpp`.
- `tools/story_text/*.txt`: the story text in English and Simplified Chinese, put into the language files by
  `tools/story_text.py`.
- `src/app_story.cpp`: the mission list, the start, the goals on screen and the end window.

Missions as built (DEMO-NPC times at x4, par in brackets):

| # | Title | Play | Map | Goals | Demo |
|---|---|---|---|---|---|
| 1 | What the Herbalist Keeps | Jade | Fen clearing in a forest ring, a stream with one ford | stock 8 logs, build a Bed, carry the downed Verdant scout to it | 1:21 (2:30) |
| 2 | No Quarter | Garnet | The Greywater: a wide river with one gravel ford, Verdant's post on a rise | down 4 guards, loot their 4 Daggers, bring 3 raiders home | 2:22 (2:40) |
| 3 | The Wall Holds | Thicket | Briar Hollow: a cliff-ringed bowl with a west gate and an east gap | build 2 Guard Posts, down 2 arriving Garnet waves, hold to 11:00 | 2:00 (2:30) |
| 4 | Terms | Jade | The Grey Moor: peat pools, scree, a ring of standing stones | talk with Thicket's envoy, build a Prisoner Cage, down the captain and 2 guards, cage the captain | 1:36 (3:00) |
| 5 | Ash and Horn | Ember | Redwall Canyon: cliffs and scree, a dry wash, an oasis spring | build an Ammo Bench, craft 20 Wood Arrows into the quiver barrel, bring down 4 wolves, reach the spring | 3:31 (4:00) |
| 6 | Whiteveil | Solar | Whiteveil: a snow pass between pine slopes | bring down 2 bears, light a Campfire, lay a Bedroll, carry the downed elder to it | 1:43 (3:00) |
| 7 | The Amber Road | Dawn | The Amber Road: farm fields, hedgerows, a wooded ridge | buy 6 Healing Herbs from a trader, down 3 Umber bandits who arrive later, get home | 1:50 (3:00) |
| 8 | Salvage | Tidal | The Shoals: islands joined by sandbars | take 50 gold from a wreck, bring down 3 snakes, take 8 Iron Ingots from a sunken hold, get home | 1:51 (3:00) |
| 9 | Triage | Dawn | Ashford Meadow: a river, a burnt hamlet, woods to the west | light a Campfire, lay 4 Bedrolls, carry Solar's 4 wounded to them before wolves come | 1:35 (3:00) |
| 10 | The Reckoning | Verdant | Garnet's Hold: red badlands, a cliff-ringed plateau with one road up | talk with Thicket's envoy, down all 5 of the Hold, carry the warlord to the Prisoner Cage | 1:21 (4:00) |

Units can arrive later in a mission (`unit ... at=<hour> go=<x>,<z> gear=<item>+<item>`), as Mission 3's raid does. Each
map's script checks that the camp can walk to every goal (`must_connect`) before it bakes. `down <tag>` units stay down
for the whole mission (beds included); `keep <tag>` units stay down once beaten.

The plan below was written first; where the missions differ from it, the mission files are what is played.

## What it is

Four short missions, played in order, each a small story about how the colored factions stand with one another. There is
no one faction you play for the whole of Story Mode: each mission is locked to one faction (its color, Diplomat and rules),
and its story is told between that faction and two or three specific others. The next mission can put you on the other
side: Mission 2 has you play the faction that was the threat in Mission 1.

**Only the mission's factions exist in it.** A mission's world holds the factions its story names and no others: no camps,
units, Diplomats or Reputation rows for the other twelve, so nothing on the map or in the panels is there that the story
does not need. A faction the story talks about but never meets on the map is present as a voice only: its Diplomat
speaks, it has no camp and no units. (Mob factions, the wildlife, stay only where a mission places animals.) Everything
the player sees (the Reputation tab, the Diplomats window, the Diplomat banner) lists only these.

| | On the map | Voice only |
|---|---|---|
| 1 | Jade (you), Verdant (the downed scout) | Garnet |
| 2 | Garnet (you), Verdant (the watch post) | Jade, Thicket |
| 3 | Thicket (you), Garnet (the raiders), Umber (two spearmen, on the bonus) | none |
| 4 | Tidal (you), Garnet (the camp and its cages), Amber (the stall), Jade (the 3 caged herbalists) | none |

Each mission uses more of the game than the one before and gets harder:

| | Faction you play (Diplomat) | Story with | Features it teaches | Speedrun | First play |
|---|---|---|---|---|---|
| 1 | Jade (Thistle Fen) | Verdant, Garnet | select, move, harvest, haul, build, cook, rescue | ~2:00 | ~4:30 |
| 2 | Garnet (Rook Ashfang) | Verdant, Jade | squads, formations, attack orders, bows, gear, loot and carry | ~2:30 | ~5:00 |
| 3 | Thicket (Maelis Briar) | Garnet, Umber | blueprints, walls and gate, crafting, roles and guards, the alarm, Bombs | ~2:45 | ~5:00 |
| 4 | Tidal (Elian Tide) | Garnet, Jade, Amber | trade at a stall, the Forge and Bomb Machine, breaching, freeing the caged, wagons | ~3:00 | ~5:30 |

Targets: **under 3 real minutes** at a speedrun pace (knowing the route, no mistakes), **about 5 minutes** for a regular
player on a first try. Both are checked before a mission ships (see Checking the pace).

## Why these factions

Their rules in `data/factions.txt`, their Diplomats' natures in the language files and their places on the color loop
(neighbors +100, the far side -100) already give each a voice and a side:

- **Jade** (107, Thistle Fen, "a gentle herbalist who remembers every kindness"): carries the downed out of its land.
  Neighbors of Verdant and Tidal, so friends with both.
- **Garnet** (114, Rook Ashfang, "a thrill-seeking duelist who lives for danger"): `downed=finish_off take=everything
  trade=nobody`. The far side of Verdant, and an enemy of Jade and Thicket.
- **Verdant** (106, Fenn Willow, dream mage): `recruit=both aid=anyone gates=open`, open and soft. Easy prey for Garnet.
- **Thicket** (105, Maelis Briar, "a fiercely protective heart"): `perimeter_first gates=shut`. Garnet's enemy, Umber's
  neighbor.
- **Umber** (104, Garrik Stone, a disciplined captain): Thicket's neighbor and ally, who offers help in Mission 3.
- **Tidal** (108, Elian Tide, "a dependable recordkeeper who never breaks a promise"): Jade's neighbor and ally.
- **Amber** (102, Orin Quill, scholar): `markup=20`, a trader on the road in Mission 4.

## The story

One thread runs through the four: a Garnet raid, what it costs, and who answers it.

### Mission 1: "What the Herbalist Keeps" (Jade)

A Verdant scout lies downed at the edge of Jade's land after a Garnet ambush. Thistle Fen has a small camp of 4 citizens.
- **Goals, in order:** gather 8 logs → build a Campfire → cook 3 meals → build a Bed → carry the Verdant scout to the Bed
  (Rescue) before nightfall.
- **Limits:** 4 units, a 64 x 64 clearing, 15:00 to 20:00 (the scout bleeds out at dark: fail).
- **Talk:** opens with Thistle and Fenn Willow (the scout's Diplomat) by the banner. When the scout wakes, Fenn thanks Jade,
  and Rook Ashfang cuts in from off-map: Garnet saw who sheltered its quarry.
- **Teaches:** selecting units, move orders, Auto-Harvest, hauling to a store, laying and supplying a blueprint, a cooking
  order, the Rescue order.

### Mission 2: "No Quarter" (Garnet)

The other side. Rook Ashfang wants Verdant to pay for hiding behind Jade, and wants Jade to watch.
- **Goals:** form a squad of 5 → equip the two archers with Short Bows from the camp rack → take Verdant's watch post (down
  its 6 guards) → take 5 items from its store → bring them home over the line before dawn.
- **Limits:** 5 fighters against 6 weaker ones with one archer tower; losing 3 units fails it. A small strip map with a
  river ford, so formation and approach matter.
- **Talk:** Rook taunts Fenn at the start. Thistle Fen speaks once your units cross into Verdant's land ("You were warned
  what kindness costs, Rook"). On the way home Maelis Briar of Thicket notices Garnet's band passing near: the hook for
  Mission 3.
- **Teaches:** squads, formations, attack-move, bows and ammunition, gear slots, downed units (Garnet finishes them off:
  the player sees the faction rule act), carrying loot.

### Mission 3: "The Wall Holds" (Thicket)

Garnet's band turns on Thicket next, and this time it brings Bombs.
- **Goals:** close the 5 gaps in the Perimeter and build the Gate → craft 20 arrows at the Workbench → set 2 guards to the
  walls (roles) → survive Garnet's raid at 22:00 (2 waves of 3 bombers) with the Altar standing and at most 2 barrels lost.
- **Limits:** 6 units, stock for exactly the gaps plus a little, the raid comes at a fixed hour.
- **Talk:** Maelis and Rook trade threats. Garrik Stone of Umber offers 2 spearmen if the wall is finished by 20:00 (a
  bonus goal: they arrive to help). Whether the bonus is met changes the final exchange.
- **Teaches:** blueprints, walls and gates, crafting orders, guard roles, the village alarm, what Bombs do to doors and walls.
- **Needs from the sim:** a real NPC bomb raid. Today only the test scenes raid with Bombs (debug-plan section 1). The
  mission can start the raid itself (Garnet units given `RaidUnit` and Bombs, as the raid tests do) until NPC bomb raids
  (debug-plan 1b) exist; then it uses those.

### Mission 4: "Elian Keeps a Promise" (Tidal)

Garnet caged 3 Jade herbalists after Mission 2. Elian Tide promised Thistle Fen to bring them home.
- **Goals:** buy Sulfur at Amber's roadside stall (Amber's markup: count your coin) → smelt at the Forge, make 2 Bombs at
  the Bomb Machine → breach Garnet's gate → free the 3 caged Jade units → bring them home on the Wagon.
- **Limits:** 5 units, a fixed purse, Garnet's guards patrol on a schedule (timing, not a stand-up fight), the camp alarms
  if a bomber is seen.
- **Talk:** Elian and Thistle at the start; Orin Quill haggles at the stall; Rook at the breach. The end ties the four
  together: Thistle thanks Tidal, Rook's last line depends on whether any Garnet unit was killed or only caged.
- **Teaches:** trade, the bomb chain, planting a Bomb, prisoner cages, the Wagon.

## What has to be built

1. **Missions as data.** `data/story/mission_<n>.txt`, one per mission: the map (a small flat or generated map, 128 x 128
   at most), its `.level` (placements), the faction you play (`setPlayerSlot`), a scenario (units, rules, stock, standing),
   the start hour, the goals, the fail rules and the dialogue lines. Text is language keys (`STORY_1_...`), in every language
   file.
2. **Goals and fails** (sim side, `story.cpp`, a `StoryState` world resource, looked at once a game second, deterministic):
   kinds `have_item <key> <n>` (in stores), `built <prop> <n>`, `crafted <item> <n>`, `rescued <tag>`, `downed_of <faction>
   <n>`, `carried_home <n>`, `freed <tag> <n>`, `alive <tag>`, `prop_standing <tag>`, `before_hour <h>`, `units_left <n>`,
   `survive_until <h>`. Goals unlock in order; a bonus goal can run alongside. Units and props a goal names are tagged in the
   level file.
3. **Story dialogue.** The Diplomat Dialogue banner already shows a call and response between two Diplomats
   (app_diplomat.cpp). Story lines are queued through it with the mission's own text: on start,
   on each goal done, on fail, and on cues (first unit downed, alarm, crossing into a claim). Story lines always show,
   whatever the Diplomat Dialogue setting, and the usual event and idle chatter is off in missions, so only the story speaks.
4. **Only the mission's factions.** A mission lists its factions (on the map, or voice only). World set-up creates just
   those: no camps or units for the rest, and the Reputation tab, Diplomats window and banner skip any faction the mission
   does not list. The color loop still sets how the listed ones stand with each other, unless the mission file overrides a
   pair.
5. **Mission flow and screens.** Title > Story Mode: four mission cards (locked until the one before is won, best time
   shown), a short brief with both Diplomats' portraits, the goal list on the HUD (what to do now, ticked when done), a mission
   clock, a win screen (time, best, next mission) and a fail screen (why, retry). Progress and best times go in
   `settings.cfg` or a `story.cfg` in the user-files folder.
6. **Mission scripting hooks** the goals need: start a raid band at an hour, open a stall with set stock, arrive allies on a
   bonus, put the downed scout down. Kept as small named actions in the mission file, carried out by the sim.

## Checking the pace

- **Speedrun route per mission:** a control script (`KOBOLD_CONTROL`) issues the optimal orders through the same functions
  the input calls, and reports the finish time in real seconds at x1. Each mission must finish under 3:00 with margin
  (aim for 2:00 to 2:45).
- **First play:** a real play test with mouse and keyboard, not knowing the route, each mission once. It should come in
  around 5 minutes. If it runs long, cut a goal or shrink the map; never by speeding up the clock.
- Both follow the test rules (docs/test-plan.md): one game copy, one line of numbers per run.

## Order of work

1. The goal system and the mission file, with Mission 1 only. Then the speedrun script for it and one first play.
2. The Story Mode screens, progress and best times.
3. Missions 2 to 4, one at a time, each with its route script and a first play before the next.
4. All story text in English and Simplified Chinese (`tools/sort_language.py`).

## Open questions

- **Game speed:** can the player speed up time in a mission? The plan assumes x1 to x3 allowed and the clock counting real
  time. Fixing it at x1 makes the 3-minute target tighter.
- **Failing:** restart the whole mission, or from the last goal reached?
- **Diplomat pictures:** the 16 portraits exist (data/profile/diplomat); story missions may want an expression or two more each.
