# Debug Room

The Debug Room is a set of test scenes for checking the game's graphics (lighting, models, shaders) quickly, without
starting a new game. Open it with **Debug Room** on the title screen. The code is in
[src/app_debug_room.cpp](../src/app_debug_room.cpp).

Every scene is on flat ground, with no water or hills. In all but Combat the game does not run: nothing moves, works,
fights, eats or grows, and time stands still unless you turn on the clock. Everything stays exactly as it was set out.
Combat is a live scene: the game runs there from Start to Pause, up to 8 times as fast. The camera, selection and HUD
work as they do in a game, and the Build tab can still place things. The Debug Room is never saved.

## The panel

The panel in the top-left corner has:

| Control | What it does |
| --- | --- |
| Scene buttons | Rebuild the room as that scene. The scene you are in is lit. |
| `-` Time `+` | Move the hour back or forward by one. |
| Dawn, Noon, Dusk, Night | Jump to 6:12, 12:00, 18:36 or 23:00. |
| Next View (V) | Move the camera to the scene's next spot, close enough to see detail (the counter shows which spot of how many). **V** goes forward, **Shift+V** back. Each scene starts on its first spot. |
| Run Clock | Let time pass at one game hour every 4 real seconds, to watch dusk and dawn go by. Click again to stop it. |
| Hide Menus (F1) | Show only the world: no panels, no unit names, no text. F1, or a left or right click, brings the menus back. The camera keys, the wheel and the middle mouse button still work. |
| Squads, Beasts, Three Sides, Bows, War | Combat only: set out that fight (see below). |
| Start / Pause (Space) | Combat only: run the game, or stop it. The first Start sends your units at the nearest foe. |
| Reset (F5) | Combat only: set the fight out again exactly as before (the same seed), to run it again. |
| x1, x2, x4, x8 | Combat only: how fast the game runs. Click to go to the next speed. |
| Side lines | Combat only: each side's units still standing, how long the fight has run, and when it was decided. |
| Exit | Go back to the title screen. |
| `-` / `+` in the title bar | Fold the panel up, or open it again. |

You can switch from any scene to any other with the scene buttons; the clock keeps running if it was on.

Keys: **V** and **Shift+V** go to the next or previous spot. **F1** hides or shows the menus. **Page Up** and **Page Down**
move the hour by one. In Combat, **Space** starts or pauses, and **F5** resets. **Esc** leaves, unless you are placing something from the Build tab, in which case it cancels that
first.

## The scenes

Each scene is set out to fill one camera view, edge to edge, with everything big enough to judge. For each view (a
spot) the camera is put there first, at the same slant the player sees the game from. Then the places are laid out in
rows across the picture (`viewRows` in the code):

- each row is one step further back on the ground than the one before it, so things never touch;
- each row holds as many things, one step apart, as fit across the picture from margin to margin. Rows further back
  cover more ground, so they hold more;
- the rows stop where the things in the next one would reach above the top of the picture.

This gives the same margin on every side, with no empty corners or bands. The camera then moves as close as it can
while there are still places for everything. Things go in from the middle of the picture outwards, the biggest first
(after any that a scene keeps in the middle), so tall props stand clear of the edges. Anything that does not fit goes
on to a new view beside it.

Two other layouts were tried and measured against this one on the Light Test's 89 things:

| Layout | Things in one view | Height on screen |
| --- | --- | --- |
| A square grid on the ground | 89, in a diamond with empty corners and a 390 px empty band at the bottom | 70–89 px |
| Cells even on the screen | 60 (the rest needed a second view) | 66–85 px |
| Rows (used) | 89, filling the picture | 97–120 px |
**Every Object** (noon). Three views side by side:

- `props`: one of every prop, except building pieces and wall decorations, which are in Buildings;
- `characters`: five units in the middle (the last one holding a torch), with every beast round them;
- `items`: one of every item, lying on the ground.

**Light Test** (night). Everything that gives light, at different distances from each other, in one view (`rings`):

- in the middle, a Campfire with four units round it, two of them holding torches, then every other prop with a fire
  (Altar, Standing Torch, Forge, Stove);
- round them, Standing Torches, units with and without torches, and Barrels;
- out to the edges, every small prop, with a Standing Torch, a unit or a torch-carrying unit among them now and then.
  Big and tall props (towers, the Airship) are left out, because they would stand in front of the lights; they are in
  Every Object.

Lights and lit things stand at every distance from each other. There are 28 lights in all, just under the most the
renderer lights at once (`MAX_POINT_LIGHTS`).

A second view, `walls`, has the smallest saved Building Blueprint at least 3 by 3, built finished, with Wall Torches on
its outer walls. Off to one side are a unit and a Boulder lit by the moon alone.
**Characters** (noon). Twelve units, every other one holding a torch, and every beast, in one view (`all`). Use it to
check models, skins and poses.

**Buildings** (noon). Every saved Building Blueprint, built finished with Wall Torches on their outer walls, the biggest
in the middle (`all`). South of them stands the building catalog (`building_designs.h`): 72 buildings in rows, a purpose a row
(Cottage, Barracks, Kitchen, Great Hall, Storehouse, Vault, Workshop, Guardhouse) and a shape a column (Box, L, T, U, Cross, Round,
Oval, Twin, Compound), built finished with their furniture, a view for each row (`catalog_cottage` to `catalog_guardhouse`). A catalog plan
saved in `MAP/BLUEPRINT` (`catalog write`) is shown as saved, so a hand-edited one shows its edits. An Altar of yours on the west
side claims the whole room, as in the Building Blueprints editor, because foundations go down only on your own claimed land.

**Combat** (noon, live). Groups of fighters on open ground, with rings of Prisoner Cages round the arena, out of
everyone's reach, with room for every fighter. Five set-ups:

| Set-up | Key | Who fights |
| --- | --- | --- |
| Squads | `squads` | 6 of your units against 6 of the NPC faction most hostile to yours |
| Beasts | `beasts` | 6 of your units against 5 Wolves and a Bear |
| Three Sides | `three` | your 6, that faction's 6, and the beasts, in a triangle |
| Bows | `bows` | your 6 with short bows and 60 arrows each, against that faction's 6 with melee weapons, further off |
| War | `war` | 64 units of every faction (yours and all 15 others, 1,024 in all) in a ring: a stress test. `KOBOLD_WAR_UNITS` sets another number per faction (1 to 256) |

Every faction is at war with every other here (the `EveryoneAtWar` world resource), and every fighter starts the same:
the strongest item each gear slot takes, the starting stats and full health. Rules the scene adds, so fights end and
can be judged:

- **Cages.** Rings of Prisoner Cages stand outside the arena, with room for every fighter. A fighter knocked out is
  locked straight into a free cage, by the side that downed it, and is out of the fight.
- **Your units.** In a game you send your units at the next foe yourself; they only pick a new one next to them by
  themselves. Here, any of yours with nobody to fight (or waiting with every place round its target taken) is sent at
  the nearest foe, as you would do. The NPC factions are left to the game's own AI (`assist on` would send theirs too;
  it is off by default, so the room never hides what the AI does).
- **Decided.** A fight is decided once no two sides still standing are hostile to each other, or once only one side
  has had units active (moving or striking) for 10 seconds.

These rules run in each simulation step, so a fight plays out the same at any speed, and Reset or `replay` repeats it
exactly.

The panel is in sections: **Scene** (the scene list, four rows that scroll with the wheel as scenes are added), **Fight** in a live scene (set-ups, Start/Pause, Reset, Speed, and each side's units standing, `name: standing/brought`, scrolling when they do not all fit), and **Time and view** (the hour, Run Clock, Next View, Hide Menus), which folds with its heading and starts folded in a live scene. The `?` beside the fold button shows the help. A stopped fight shows a banner at the top of the screen: "Fight over at … s" with who is left standing, or "Paused at … s", so a stopped fight never looks frozen.

The panel shows three charts on the right while a fight runs: each side's units still standing (not down, caged or
dead), each side's units active (not idle over a second), both in the faction's colour, and the frame rate, with a
line at 60 and, against their own scale, all units active, idle, and active with a task (a target or an order). A
white line marks the first time the frame rate is back at 60 after falling under it, with those counts then. Chart
backgrounds are see-through so the fight shows under them. Speed x8 measures the simulation catching up; read the
frame rate at x1. The side lines in the panel are the charts' legend.

**Fixes go into the game.** The Combat room finds what the AI does wrong; the fixes go into the simulation
(`combat.cpp`, `steering.cpp`), so real games get them. Never fix a fight in room-only code. Found and fixed this way:
a walk left by a behavior that kept a fighter from closing in, fighters chasing a far target while a foe stood next to
them, fighters jammed behind the front line on a blocked attack slot, the last of each side standing out of each
other's notice (battle sight), and units at the back of a fighting group never joining in (a battle spreads).

### Tests

Short test cases, each set out exactly (pieces built, units placed with their roles, timers aged) so only the thing
under test has to happen; checked once a game second and stopped as soon as it passes or can no longer pass, with a cap
in game seconds and a hard cap of 3 real minutes (`app_debug_tests.cpp`; the plan for every area of the game is
`docs/test-plan.md`). Run them on the control channel: `test list`, `test felling.chop`, `test felling` (an area) or
`test all`, answered with one PASS/FAIL line a case and written to `control/tests.txt`; or `Test-Kobold felling`
from `tools/kobold_control.ps1`. Each line ends with the NPC sanity watch's count. `test <name> <seconds>` stops each
case (failed, with how far it got) once it has run that many real seconds. While a test runs the channel holds every
other command back until the test answers, except two answered at once: `progress` (the case, its game hours of its
whole, its pace, about how long it has to go and the case's note so far) and `shot` (a picture of the screen as it is).

The raid tests (`raid.defense`, `raid.attack`, `raid.tunnel`, `raid.city`) show how far they are over the world: the
day, the pace, about how long they have to go, and a bar across the run's days, over their graph. **Stats only** (F3,
or `stats on` before the test) draws no world and gives the frame to the simulation: the heading from the first frame,
then the sets' graph and table, or for `raid.tunnel` and `raid.city` the share of barrels and items taken and doors
broken by game hour, and their figures (bombs planted, what the carriers are doing, Wagon loads home, the target).

The **NPC sanity watch** runs in every live scene: an NPC unit whose village is on alarm, or that has a foe near it, and
that goes on for 5 game seconds with something else (in a bed or seat, working a prop, a task other than Rescue or Deal
With Downed; a guard or soldier standing idle in an alarm; a citizen not hiding in one) is flagged with what it was
doing. `sanity` on the control channel lists them.

### Dialogue

Every diplomat line, through the real banner. Nothing stands on the ground; every faction is given its diplomat. Set-ups:
**Events** (each event's two versions, between NPC factions), **With you** (you call in the first version, are called in the second),
**Story** (every Story Mode mission's lines) and **Replays** (the events marked "(Replay)"). On the scene's first frame every line of the
set-up is checked: is its text there (a missing key shows its own name), and does it fit the card (wrapped at the card's real width,
at the window's size and language). The counts come up as a notice. `report` lists each line that is cut off or missing. **Start** plays them
all in order (nothing is let go from the queue here); Pause holds the banner, Speed hurries it (each line still types out first to last
over 1.5 s of banner time). Switch the language in Settings, then Reset, to check the Chinese lines.

### The Debug View (F4)

In any game and in the Debug Room, F4 opens a scrolled list of switches at the right for what the game keeps behind the scenes:
the tile grid, chunk borders (64 tiles), the navigation regions, claim borders in each faction's color, #ids over units and beasts,
props, and items on the ground, walking paths (blue: the waypoints a unit has left; green: a squad's), fight lines (red: whom it fights; orange: whom it was
sent at), what each unit is doing, health numbers, a box at the top left describing what is under the cursor, and the frame rate with
the draw times. All off turns them all off. F4 or Esc closes the list; the switches stay on while it is shut. They all go off again on
leaving the game: a new, loaded or restarted game, the Debug Room opened, or the title screen and its menus (pausing and Settings keep
them). `debugview` and `showids` set them from the console or the control channel.
### Custom, and the console

For one-off tests, with no new code: a scene you fill yourself. **Playground** opens on two camps (yours to the west, an NPC
faction's to the east, each with an Altar, beds, stores holding plenty and 4 units), a Wheelbarrow by your units, and trees and
boulders between; **Blank** is flat ground with nothing on it. Every faction has its diplomat in both. Start runs the game as it is: nobody
is sent at anyone and nothing is decided.

Put things on it, and change anything in it, with these commands, on the control channel or in the **console** (`~`, in the Debug Room; in a game too while Debug
logging is on). In the console, `here` stands for the ground under the pointer.

**Who** a command acts on: `this` is the thing under the cursor and `these` everything under it (in the console; on the control channel,
after `hover x y`); `#id` names anything in the world (a unit, a beast, a prop, a pile on the ground; `ids` lists them), a
unit's or beast's name, `sel` (your selected units), `mine` (all of yours), `npc` (the camp next door's) or `all` (every living thing).
`help` lists every command by group; `help <command>` or `help <group>` (spawn, objects, world, room, look) gives the syntax.

| Command | What it does |
| --- | --- |
| `put unit <mine\|npc\|faction id> <x z\|here> [count] [hp=N%] [name=X] [item=id:n,id:n] [gear=id,id] [attack=who] [god]` | Units of that faction in rows, with health, a name (numbered when many), things in the pack, gear worn, someone to go for, unhurtable |
| `put mob <key> <x z\|here> [count] [hp=N%] [attack=who] [god]` | Beasts by their key in `data/mobs.txt` |
| `put prop <key> <x z\|here> [mine\|npc\|none\|faction id] [count=n] [rot=degrees] [spacing=tiles] [item=id:n,...]` | Finished props by their key in `data/props.txt` (`Bed`, `Barrel`, `Wagon` ...), in a square, turned; `item=` fills a store |
| `put item <number\|tag> <count> <x z\|here> [piles=n]` | Items on the ground, in one pile or several |
| `put plan <name> <x z\|here>` | A catalog building or a saved Building Blueprint, built finished (`_` for spaces) |
| `what` | Everything under the cursor in full: #id, what and whose it is, its state, task, health, what it holds and wears |
| `ids [kind] [x z\|here] [r]` | A list with details (whose, state, health, task, what it pushes or carries, a store's fill): kind is all, units, mine, npc, mobs, dead, down, props, stores, unbuilt, items, a prop or beast key (`Barrel`, `wolf`), `item=<number\|tag>` or `faction=<id>`; within r tiles (8) of a spot, else nearest the camera first. `ids this` / `ids these`: under the cursor |
| `showids [on\|off\|units\|props\|items\|all]`, `debugview [open\|close\|off\|<switch> [on\|off]]` | The Debug View's switches (F4, below), from a command |
| `inv <who>` | A unit's pack, gear and needs; a store's or crafting prop's slots; a pile's count |
| `give <who> <item> [count] [output]`, `take <who> <item\|all> [count] [output]` | Into or out of a pack or a store (`output`: a crafting prop's output); `take` also shrinks a pile on the ground |
| `equip <who> <item> [head\|torso\|main\|off\|legs\|feet\|acc1\|acc2]`, `unequip <who> <slot\|all> [delete]` | Gear put on (what it pushes off goes to the pack) or taken off to the pack, or deleted |
| `tp <who> <x z\|here>` | Moved there at once: units, beasts, props and piles |
| `kill <who>`, `down <who>`, `heal <who>`, `remove <who>` | Dead (a corpse, as a fight leaves), knocked out, healed and fed (the knocked out get up), or gone |
| `select <who>`, `needs <who> <hp\|hunger\|rested\|comfort> <value\|N%>`, `god <who> [off]` | Selected (then `walkto`); one need set; can't be hurt (a blow does nothing, it never stays down) |
| `finish [x z\|here] [r]` | Every unfinished building done at once, or those within r (12 if not given) of a spot |
| `war\|peace\|ally <faction id\|npc>`, `war all`, `peace all`, `war off`, `rep <faction> [-100..100]` | Your standing with a faction, or every faction at war or peace with every other, and back |
| `time <hour> [day n]` | The hour, in any game |
| `label <who> [red] <text>` | A floating label over a unit, as the game shows for what it gathers or loses |
| `say <event> [caller] [responder]` | A diplomat event (raid, hostile, allied, trade, rescue, attack, kill, trespass, damage, caged) through the banner |
| `custom lines`, `custom clear` | What has been done (done again on Reset), or forget it and set the scene out again |
| `custom save <name>`, `custom load <name>` | Keep the set-up as `control/custom/<name>.txt` beside the game, and open it again in a later run |

`put`, `label` and every command that changed something (give, take, equip, tp, kill, war ...) are remembered, so Reset sets out the
same scene (the same steps give the same #ids); `say`, `select`, `time` and the looking commands are not. The console also runs the rest of
the control channel's commands (`room`, `hour`, `lookat`, `look`, `units`, `report`, `near` ...), except those that wait or end the game
(`run`, `test`, `shot`, `quit`, `replay`). Up and Down bring back earlier commands; Page Up and Page Down scroll; Esc or `~` close it.

### Siege

Eight NPC factions build bases side by side on flat ground, at peace with each other (`EveryoneAtPeace`), each with a
camp kit whose stockpiles hold 3,000 of each material and 64 units, every one with a Long Bow and 150 arrows. Each
faction builds by a technique of its own, set through its Faction Rules:

| Technique | Build order | Fortified | Military |
| --- | --- | --- | --- |
| `walls-first` (the game's default) | Perimeter first | 23% | 10% |
| `walls-guards` | Perimeter first | 50% | 10% |
| `walls-all-hands` | Perimeter first | 80% | 0% |
| `walls-soldiers` | Perimeter first | 23% | 30% |
| `balanced` | Balanced | 23% | 10% |
| `balanced-guards` | Balanced | 50% | 10% |
| `base-first` | Base first | 23% | 10% |
| `base-soldiers` | Base first | 23% | 30% |

Set-ups: `mixed` (every technique once, turned one place round the ring each round, so no technique keeps the same
spot), or all `walls`, `balanced` or `base`, or `trees`: `mixed` in a wood of 100 trees round each Altar, out past its
Perimeter. Every game hour each faction marks with an X (`FellMark`, `felling.h`) every tree and stump in its claim but
one it keeps to harvest, and the builders mark whatever stands where a piece goes; its citizens' Clear Junk chops a
marked tree down to a Stump (dropping logs) and clears the Stump, and a piece is laid once its ground is free. A stump
left standing grows back into a tree after 24 game hours. The report adds each faction's trees and stumps, and how many
are marked. Units keep their usual days: sleep, meals and free
time. The auto speed is x16 the whole time.

Once four factions have had a secure Perimeter (a whole ring, built, with a Gate), a boss is sent at every faction's
Altar from outside its claim (a safety net calls it after eight game days). The siege is decided for each faction when
its boss is down or its Altar is lost, and called as held after 600 game seconds.

These are game rules (`siege.cpp`, `building.cpp`, `combat.cpp`), not room rules:

- **Besieging.** A boss sent at an Altar marches straight at it and smashes any wall, gate or door in its way. It
  fights only those right beside it, then strikes the Altar once there.
- **Altars.** An Altar has a structure (`AltarStructure`) that only bosses damage. It lasts `ALTAR_HOLD_SECONDS` (30)
  of one boss's strikes.
- **Walls.** A boss breaks a Perimeter Wall or Gate in `BOSS_WALL_SECONDS` (120) of strikes, however strong the piece, and any other building piece (a house's wall, door, window) in `BOSS_PIECE_SECONDS` (12).
  A piece being smashed does not mend.
- **Offerings.** A fallen boss, its items taken, carried into an Altar's fire makes the Altar stronger. Each one adds
  another first structure's worth and heals it by as much, up to `ALTAR_MOST_STRENGTH` (10) times its first. Any
  faction's unit can do it by carrying the corpse to its own Altar. An NPC faction sends its nearest free unit for each
  boss fallen in or near its claim. The Siege runs 120 game seconds past the decision so offerings can be seen; the
  table's altar column shows the strength (`x2`).- **Archers on walls.** An archer shoots between floors, so units on a Perimeter's walkway hit foes on the ground.
- **Boss strength.** `BossTuning` (`BOSS_HEALTH`, `BOSS_DAMAGE` in `combat.h`) multiplies every boss's health and
  damage. The Siege balances it: a boss that usually takes the Altar is made weaker, and one that usually falls is
  made stronger.

`siege` gives the table: each faction's technique, when its Perimeter was first secure, its pieces built and laid, its
units, its boss's health and nearest approach, the Altar's structure, the walls it lost, its units downed in the
siege, and the result. `events` gives the timeline (Perimeters secure or exposed, the bosses coming, Altars struck,
bosses down, Altars lost).
### The idle recorder and the AI test

While a fight runs, a fighter that neither moves nor strikes for over a second, while a foe still stands, is recorded
with why it seems to stand: busy with something else, waiting for a path, a target out of reach that it does not close
in on, waiting its turn (every attack slot round its target taken), no foe within notice range, and so on, with its
orders, target, slot and nearest foe. Each case is described again when it reaches 10 seconds.

The **War AI test**: run `war` with `assist off`. It **fails** if any fighter stood idle 10 seconds or more while a
valid target was left. `idle` gives PASS or FAIL, a summary by reason, and the longest cases; `scores` gives each
faction's knockouts, losses, damage and idle time, worst first, and the worst units with why they stood. Find the
worst, `replay` to when it went wrong, `look` at the unit, fix the game's AI, and run it again. `Test-KoboldWar` in
`tools/kobold_control.ps1` runs the test in one go.

## The control channel

With `KOBOLD_CONTROL` set before the game starts, a script can drive the running game without clicking or reading
pictures ([src/app_control.cpp](../src/app_control.cpp)). `1` uses the folder `control/` beside the exe; any other
value is the folder to use. The game empties `control/out.txt` and writes `ready` there. Each line appended to
`control/in.txt` is then one command. The game answers each in `out.txt` with a line `> <command>`, then the answer,
then a line holding only `.`. A command that waits for something (`run`, `shot`) holds back those after it until it
has answered.

| Command | What it does |
| --- | --- |
| `room <scene> [set-up]` | Open a scene (`objects`, `light`, `characters`, `buildings`, `combat`), and for Combat a set-up |
| `start`, `pause`, `reset` | Combat's Start, Pause and Reset |
| `speed <n>` | Run n times as fast (1 to 16) |
| `run <seconds>` | Start, and answer with the report once that many more game seconds have run or the fight is decided (it is paused then) |
| `report` | Each side: brought, standing, downed, caged, dead, and how many stand idle with a foe in reach. Then whether, when, how and for whom it was decided |
| `idle [n]` | The idle recorder: PASS or FAIL, each reason with its cases and seconds, the n longest cases; every case in `control/idle.txt` |
| `scores [n]` | Each faction's knockouts dealt, losses, damage and idle time, worst first; then the n worst units and why they stood idle |
| `history [s]` | Each side's standing/active units and the frame rate every s game seconds, the lowest frame rate, and from when and at how many active units it was back at 60 |
| `replay <seconds>` | The same fight again from the start, exactly, run to that time and paused |
| `look <#id\|name>` | The camera on that unit, close up; in the Debug Room also a spot V steps round. Works in a game too (the `builds` report's work spots line names a worker to look at) |
| `lookat <x> <z> [distance] [pitch] [yaw]` | The Debug Room camera on a tile (20 tiles away if not given), as a spot V steps round. On a building, the floors over the one looked at are cut away, as in a game, so its ground floor shows. In a game it puts the camera there and holds it, tilted by `pitch` and turned by `yaw` (radians; 0.75 and 0.8 if not given) (`key Q` steps the floor view down to see inside a building) |
| `siege [health x\|damage x\|boss k\|round n]` | The Siege's table; or its bosses' health or damage multiplier (kept across Reset), boss kind (Gorlicorn, Griffin, Manticore), or round |
| `events [n]` | The Siege's last n events |
| `assist on\|off` | `on` also sends idle NPC fighters at the nearest foe; off (the default) leaves them to the game's AI |
| `units` | Every unit and beast: side, state, health, place, whom it fights and how far off, its orders |
| `hour <h>`, `view <n>`, `menus on\|off` | The hour, the camera on spot n, the menus |
| `shot <name>` | Save `screenshots/<name>.png`, and answer with its path (answered at once while a test runs, too) |
| `overflow [words]` | The text overflow check. On the title screen it steps through every start menu, in a game (playing or paused) through every in-game window, tab and panel, and answers `overflow WxH language: N screens, N texts, N problems` with one line per problem: text that runs out of its box or button, sits under a button, is cut off at the side of its list, overlaps other text, runs off the window, loses its last lines, or is cut too short to read. Windows the game needs a prop for (craft, research, store filter, stall) are skipped unless one is placed. With words it checks only the matching steps and leaves the last one on screen for a `shot` |
| `progress` | While a test runs (answered at once): how far it is, its pace, about how long it has to go, and its note so far |
| `click <x> <y>` | A left click at that window pixel (as a real mouse would), to try buttons and tabs; read the pixel off a `shot` |
| `rclick <x> <y>` | A right click at that window pixel, as `click`: a context menu, an item menu, a move |
| `type <text>` | Types the text into the game window (an SDL text-input event), as into the Raid Mode town field |
| `hover <x> <y>` / `hover off` | The game takes the pointer to be at that window pixel (the real one stays put), to show tooltips and aim the wheel; `off` gives the real pointer back |
| `wheel <x> <y> <n>` | n turns of the mouse wheel at that pixel (negative: down); for a panel that checks the pointer, `hover` there first |
| `language <id>` | Switches the language for this run only, by its file id (`language_en`, `language_zh-CN`); the settings file is not written |
| `infopanel` | The Information panel's tab, whether it is folded, whether the Diplomats window is open, its tabs' and buttons' centres (the Speed tab's too), the game speed, and the camera and the unit it follows |
| `freeplay [n] [party]` | (`party`: stops at the party screen, to check its DEMO play button.) Starts a Freeplay game on the n-th map of the list (0 first) with a random set-up, the Outpost and its party, as the menus would with nothing changed |
| `rule <word>=<value> ...` | Your faction's rules as save words, as the Faction tab's Settings would set them (`rule demo=citizens`: DEMO play, Non-military; `off`, `all`) |
| `land setup\|menu\|push\|give\|plant\|setdown\|road\|prospect\|research\|skip\|info ...` | The land work (src/land_work.h) on your first unit: setup gives it the tools and puts a Wheelbarrow, Boulder, Ore, Tree, Spent Dragon Crystal and Sulfur Deposit round it; menu picks a right-click action off a prop (fell, digup, load, feed, unload, digroad, use); prospect puts a Shovel in its hand and prospects; research opens the tree or researches a node by key; info lists the unit, the props near it, roads dug, Mounds, Ore and Sulfur nodes and planted trees by faction |
| `land ladder [climb]` / `land npc [unplant]` / `land setup bare` | ladder: a finished, roofed 5x5 house beside the unit (doors of wood, stone and iron) gets a Ladder inside; reports whether the roof tile over it went (no debris) and whether the next storey can be built; climb then sends the unit up onto the roof beside the hole (`where` gives its storey). npc: runs the daily roads and hourly replanting now (unplant first makes every tree no one's). setup bare: no tools, to try work by hand |
| `land steward [run] [widgets N] [bombs N] [item <id> <n>] [spend] [barrow] [show]` | The NPC steward (src/npc_steward.h) for every NPC faction: widgets, bombs and item put that many in each faction's first store; spend runs out its Ore and Sulfur deposits; barrow gives it a Wheelbarrow by its Altar; run makes the steward pass now; show puts a Sulfur and a Bomb Stockpile beside your first unit and gives it Sulfur and Bombs. Reports per faction: war and bombers, benches (done+pending and the order), what the stockpiles and Forges hold, Sulfur, ingots, arrows, Bombs, tools made, research, the errands done and why hauls ended |
| `land unaltar` / `land altar` | unaltar: your faction loses its Altar (as a level that gives it none). altar: where your Altar is, how far from the middle of your units, and your claims. With DEMO play on, the next hour sets up an Altar again (npc_steward.cpp) |
| `genhash [style|all] [seed] [size]` / `gensheet <name> [seed] [size]` | genhash: a hash of the generator's heights for each style (3 seeds by default), to prove a generator change leaves old maps the same. gensheet: the previews of the styles made by math, 4 to a row, as screenshots/<name>.png |
| `worldgen [style] [paint]` / `genmake <name>` / `genpaint` / `freeplay <map name>` / `walkto <x> <z>` / `where` | World Generation opened on a style (says where its preview and brushes are, to click), its map written as MAP/<name>.map, what is painted, a Freeplay game on a map by its name, your units sent walking, and your first unit's tile |
| `groundview <map name>` | A World Generation map's ground alone, as an empty level (no units, buildings or trees) at noon with the menus hidden, to look at the ground with `lookat`, `hour` and `shot` |
| `groundtest` | The ground test map, empty at noon with the menus hidden: every pair of ground types side by side in 24-tile squares from (16, 16) (the row's type on the left: grass, forest, sand, desert, beach, snow, rock, gravel, clay, arid soil), strips at x 280 to 500 where grass, sand and snow run through their kinds in order (from z 16, 83 and 150), and grass then beach going into the sea from z 250 |
| `gamespeed <n>` | The Information panel's Speed (1, 2, 4 or 8), unpaused |
| `builds` | The resource nodes on the whole map by kind, then each faction with an Altar: its claim's radius, its Perimeter (0 nothing said yet, 1 whole, 2 open) and the props it owns, most first; what its base needs next and why (units, beds under a roof, stores used, the rooms it has), the most buildings it may have, the pieces its repairs laid again, and its buildings from plans with their material and stage (or done); its blueprints waiting (Perimeter ones too), trees marked to fell, wood and stone in its stores, its units by role, who sleeps in a bed or on the ground, what its citizens are doing and why their building tasks wait (the `BehaviorWait` number); its ghosts and blueprints (supplied of needed, stage, floor, place); its defences (Watchtowers built and manned, Guard Posts, the Fortified's gate, post and tower duties, how often it tried to arm a tower guard and could pay, and the Wood Logs in its stores); and, while its village is on alarm, the foes keeping it on. Last, a `work spots` line for every faction: units working a prop, how many stand in it, how many are on or off the spot beside it they hold, how many found none free or have none, the nearest and furthest any stands from its prop's middle, and how many walk to a spot. To see how NPC factions build in a real game, and where workers stand |
| `logcount [text]` | How many of the game log's messages hold the text, and the last four of them in full with where each happened; with no text, the five said most, each with whose it was and where the last one happened |
| `cityhash [seed]` | The raid town's plan for a seed (7 if not given) as a fingerprint: its name, pieces, doors, floors, barrels and upper floor tiles that would fall (0 if every floor is held up), and a hash of every piece and of its roads, boulders and trees, to see whether a change to `designBuilding` changed the town |
| `catalog [write \| show <n\|name>]` | The 72 catalog buildings (`building_designs.h`), a line each: size, storeys, pieces, doors (and how many `connectRooms` had to add), pillars, floor tiles that would fall, and its furniture. `catalog write` also writes each as a plan file in `MAP/BLUEPRINT` beside the exe (`Catalog L Cottage.blueprint`, ...) and reloads the plan list. `catalog show` draws one (by number or name, e.g. `Twin Storehouse`) as a text map, storey by storey: `#` wall, `D` door, `H` ladder, `^` the opening a ladder comes up through, `*` floor lit by a Wall Torch, and a letter for each piece of furniture (a key under the maps names them) |
| `near <x> <z> [r]` | The ground r tiles round a tile (3 if not given): a small map (`#` no one can stand there, `.` open, `U` a unit on an open tile, `!` one on a closed tile), then every prop there with its owner and whether it is a blueprint |
| `key <name>` | Press and let go a key in the game window, by its SDL name (`M` opens the world map) |
| `story <n> [demo\|play] [speed]` | Starts Story Mode mission n on its baked map; with `demo` the DEMO-NPC plays it (docs/story-mode-plan.md). `speed` runs it that many times real time (1 to 16), for tests only. Needs no Debug Room scene |
| `raid [town] [empty\|watch\|awake] [12\|24\|48] [titans]` | Starts a Raid Mode raid as its screen would: on that town (7 if not given), with those defenders and that many game hours (`titans`: Titan Invasion on; `raidreport` then adds a TITANS line: sent, up, fighting, town stores, walls and doors, each titan's place, target and what it fights). Answers as `raidreport` |
| `dungeon [new\|portal\|near treasure\|near door\|demo [on\|off]\|back\|report]` | Dungeon Mode (docs/dungeon-mode.md): with nothing after it, opens the saved Dungeon Lobby (or makes one); `new` makes a new Lobby; `portal` goes through the Portal at once; `near` puts your character beside the treasure or the first door; `demo` turns DEMO play on or off; `back` presses the end window's Back button; `report` says where things stand (rooms, doors, torches, loot, score). |
| `raidground [w h]` | The raid town's ground round its way in as text (`.` grass, `#` road, `o` rock, `W` the way in, `H` the raiders' home), 40 by 30 tiles if not given |
| `raidreport` | The raid in one line (town, defenders, hours, running or OVER, game hours left, score, Bombs left, raiders and defenders down); then the raiders and the Wagons they pull, the Raider Barrel's slots, home and the nearest locked door and barrel, what was brought home, and the end window's place |
| `storyreport` | The mission's state in one line (goal, time at x1, hour, WON or FAILED and why), then each of your units (where, what it is doing, what it carries) and each tagged unit or prop |
| `save <name>` / `load <name>` | Saves the game to, or loads it from, `saves/<name>.sav`, as the Save and Load windows do |
| `quit` | Close the game |

[tools/kobold_control.ps1](../tools/kobold_control.ps1) does the file handling from PowerShell:

```powershell
. .\tools\kobold_control.ps1
Start-KoboldGame
Send-Kobold 'room combat squads'
Send-Kobold 'speed 8'
Send-Kobold 'run 180'
Send-Kobold 'quit'
```

Measured with the Release build: each small set-up is decided in 20 to 120 game seconds (3 to 15 real seconds at x8).
The War's 1,024 units are decided in about 210 to 270 game seconds, about 35 real seconds at x8.

## Taking pictures of a scene

Set `KOBOLD_CAPTURE` to a scene's key (`objects`, `light`, `characters` or `buildings`) before starting the game. It
opens that scene, takes a few screenshots and quits. They are saved as `screenshots/capture_<scene>_<view>.png` beside
the exe:

- each spot once, at the scene's own hour (named by the spot);
- the Light Test's first spot again at dusk and at noon, and the Characters' at night, for the torches;
- `<spot>_horizon`: the first spot from low down, nearly level, looking across to the horizon (sky, fog, how far things
  show);
- `menus`: one picture with the menus, panels and unit names on, to check them over the scene.

That is 3 to 6 pictures a scene. All but `menus` show only the world: no menus, panels, unit names or text. Any other
value of `KOBOLD_CAPTURE` photographs a new game instead (see [src/app_capture.cpp](../src/app_capture.cpp)).

```powershell
$env:KOBOLD_CAPTURE = 'light'; .\koboldsurvival.exe
```

Each run also writes `screenshots/layout_<scene>.txt`. It has one line per view: how many things, the empty margin on
each side of the picture, how tall the smallest and largest thing stand on screen, and the camera distance. Use it to
check a layout change without opening the pictures.

## Adding a scene

1. Add it to `DebugScene`, `DEBUG_SCENE_KEYS` and `DEBUG_SCENE_LABELS` in `app_debug_room.cpp`.
2. Add its label key to both language files, next to the other `UILABEL_DEBUG_*` keys.
3. Set it out in `buildDebugScene`. List the things as `Thing`s (a prop, a unit with or without a torch, a beast, an
   item or a blueprint) and hand them to `setOut(name, things, step, farthest, tall, head)`:
   - `step` is how far apart they stand;
   - `farthest` is the farthest the camera may go;
   - `tall` is how high they reach;
   - `head` is how many of the first things keep the middle.

   It places the camera, lays out the view, adds its spot, and goes on to more views if needed. Set `hour`. The captures
   are worked out from the spots, so keep them few.
4. A scene that runs (like Combat) goes in `sceneIsLive`. List its sides in `debugRoom.sides` for the report.
5. Add it to this file.

## Dungeon Pieces

The dungeon generator's own pieces (makeDungeonPieces in dungeon.cpp) side by side, with a unit at the start of each walk through them and the doors locked: each walker carries a key for every door near its way and the run's Bombs. Start sends them; each that gets there within 120 s passes. Set-ups: **Room Pairs** (128 pairs of rooms of every kind joined by a passage), **3- and 4-Way** (64 meetings, a room or corridors in the middle), **Special Rooms** (64: the throne room as a dead end, lava, pit and pillared rooms between two others, the treasure hall with and without its ring, the start chamber, a door corridor with a dead end). The control command walks [all] reports how many got there and each that failed, went in circles or was noticed stuck. A failure is a generator bug: fix it in dungeon.cpp, so real dungeons get the fix.
