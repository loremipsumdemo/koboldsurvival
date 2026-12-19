# MAP

Maps you make in **World Generation** (on the title screen) are saved here as `<name>.map`.
A `.map` file is a small text recipe (seed, style and generator settings), not the terrain itself;
the game rebuilds the ground from it when the map is opened.

Its `style` line names the kind of ground: `valley`, `archipelago`, `cavern`, `galaxy`, `void`, `caldera`, `dungeon`, `delta`,
`mesa`, `craters`, `fjords`, `plateaus`, `atoll` or `pass` (none: the Overworld). A map painted in World Generation's Paint tab has a
`paint` line: a 128 x 128 grid over the whole map, as runs of `<kind>*<count>` joined by dots, row by row from the north-west corner
(kind 0 nothing, 1 land, 2 water, 3 mountain, 4 forest, 5 hall wall).

The game ships with no map: New Game offers to make one from the default settings if this folder has none.
Any `.map` file here shows up in New Game's map choice and in World Generation's Existing Maps.
The game keeps the nicknames you give maps (the pencil beside a map in those lists) in `nicknames.txt` here: a line a map, its file name,
a tab, then the nickname. A nickname only changes how a map is shown, never its name or file.

Levels made for these maps go in [LEVEL](LEVEL).

Plans for the buildings other factions build go in [BLUEPRINT](BLUEPRINT).

Scenarios made in Add Custom Scenario (how a new game starts) go in [SCENARIO](SCENARIO).
