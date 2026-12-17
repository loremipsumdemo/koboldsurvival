# Debug Room

The Debug Room is a set of test scenes for checking the game's graphics (lighting, models, shaders) quickly, without
starting a new game. Open it with **Debug Room** on the title screen. The code is in
[src/app_debug_room.cpp](../src/app_debug_room.cpp).

Every scene is on flat ground, with no water or hills, and the game does not run there. Nothing moves, works, fights,
eats or grows, and time stands still unless you turn on the clock. Everything stays exactly as it was set out. The
camera, selection and HUD work as they do in a game, and the Build tab can still place things.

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
| Exit | Go back to the title screen. |
| `-` / `+` in the title bar | Fold the panel up, or open it again. |

You can switch from any scene to any other with the scene buttons; the clock keeps running if it was on.

Keys: **V** and **Shift+V** go to the next or previous spot. **F1** hides or shows the menus. **Page Up** and **Page Down**
move the hour by one. **Esc** leaves, unless you are placing something from the Build tab, in which case it cancels that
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
in the middle (`all`).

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
4. Add it to this file.
