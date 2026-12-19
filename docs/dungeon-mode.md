# Dungeon Mode

Chosen from the title screen. You play one character, between a home that keeps and a dungeon that never does.

## The Dungeon Lobby

- A round meadow of radius `DUNGEON_LOBBY_RADIUS` (32 tiles) floating in the dark, lit from above: grass, a small pool with trees round
  it, a campfire with benches, the Hoard, some storage for show, the House, the Frayed Bazaar with a fountain before it, a fenced pen with a gate and four sheep, flowers, torches,
  24 white marble pillars round the rim, and the Portal near the north edge (`dungeonLobbySource`, `App::makeDungeonLobby`). The
  fixed pieces' tiles are in `dungeon.h` (the House's, the Bazaar's, the fountain's and the fence's tiles are unwalkable ground, so the sheep stay in).
- The sky is a starry galaxy down to the horizon and pitch black under it (`MapTheme::skyBlackBelow`), with no clouds; its trees are
  always in midsummer leaf (`MapTheme::treeDay`). Rocks float in the void round the meadow, bobbing and turning slowly (the props.txt
  flag `float_bob`).
- You always start by the campfire, between it and the Altar. `DUNGEON_LOBBY_LAYOUT` is bumped whenever the Lobby's fixed pieces
  change: a Lobby saved with an older layout is made again, keeping your character, scores and the Hoard's contents.
- The whole meadow is your claim: an Altar at its middle, which never fades there (`claimDecaySystem` skips Dungeon Mode). Build what
  you like on it.
- It is an ordinary save, `saves/dungeon_lobby.sav` (map source `dungeon`, stem `lobby`), with a `dungeon` line for `DungeonState`
  (mission, best score, total score, dungeons cleared, layout). Written when you go through the Portal and when you come back.
- **The Hoard** holds what you bring back: each of its 1,000 slots takes up to 1,000,000,000 of an item (props.txt's `hoard:N` flag,
  `Storage::stackMost`). The other storage there is only for show.
- **The Portal**: a floating silver mirror of cyan light with sparkles rising off it. Stand at it for `DUNGEON_PORTAL_SECONDS` and it
  takes you to the next dungeon, with every unit of yours in the Lobby: the first is the party's leader, the others follow it.
- **The House** (prop `DungeonHouse`; its button on the bar, or a right-click on it) keeps spare units out of the world: Store puts one
  in, Take Out brings it out by the door, Dismiss lets it go for `DUNGEON_DISMISS_GOLD` gold, its pack going to the Hoard. It holds
  `DUNGEON_HOUSE_MOST` (256); one unit always stays out. Kept units are saved with the Lobby (`housed` on their unit line,
  `DungeonHouseRoll`).
- **The Frayed Bazaar** by the way to the Portal, and **the Frayed Merchant** beside it (made again on every visit, never saved): talk
  to him to trade Escape Feathers, Bombs of every kind, Dungeon Keys and herbs for gold. His model (`data/model/unit/merchant.glb`,
  unit model 3) was made from his picture with the image-to-3D studio (a T-pose drawing, TRELLIS.2, a SkinTokens rig); besides
  idle, walk, run, attack and consume it has idle_look, idle_jingle and idle_stomp, which he plays now and then while standing.
  He carries a crooked staff with a brass lantern in his right hand and a coin bag in his left, low-poly parts fixed to his hand
  bones; the rig was trimmed from 46 bones to 32 (finger tips folded into the hands), the most the game poses.

## A dungeon

- `makeDungeon(mission, seed)` (`dungeon.cpp`), a new random seed every run: `DUNGEON_SIZE` (256) tiles each way, a 16 by 16 grid of
  cells of 16 with a room of varied shape (a base and up to three wings) in most of them, joined by 3-wide corridors (a walk through
  the grid, the pieces it left stitched on, and a few extra loops), a round treasure hall at the middle, and the way in dug from an
  edge.
- The walls are the ground itself: rock rising to `DUNGEON_WALL_HEIGHT` (a door's height) on unwalkable tiles, under the abyss sky
  (no sun, moon or stars). Wall torches hang on the rock; glowing mushrooms grow along the corridors, each a faint cyan light.
- Some corridors are closed by a wall line across them: a locked Wood Door between two stone wall pieces, and a stone block on the
  rock at each end so no gap shows (props `DungeonStoneWall`, `DungeonStoneBlock`, drawn with the stone building texture through
  the `stone_surface` flag). Dungeon Keys lie about: any key opens any door (walk up to it). Each run brings `DUNGEON_BOMBS` (10)
  Bombs; four break a door.
- Loot lies everywhere, rooms and corridors: gold most often, more each mission. Walking over it picks it up. With no room, the
  stack worth least (never Bombs, keys, Escape Feathers or gold) is put back down if what is picked up is worth more; a load that
  slows its carrier by more than half sheds what is worth least for its weight (`App::partyPickUp`).
- Rooms vary: **lava rooms** (the Lava ground, glowing rocks; unwalkable), **sunken pits** (`DUNGEON_PIT_DEPTH` deep, bones and wild
  animals), and one **throne room** whose boss (a Gorlicorn, Griffin or Manticore) drops a heap of Bombs of every kind when it falls.
  Bats, snakes and wolves (boars and bears later on) wait in the plain rooms; wagons and wheelbarrows stand about.
- **The lost**: a few units wait in rooms; walk any of the party up to one and it joins, following the leader.
- **Leaving**: an **Escape Feather** (`DUNGEON_ESCAPE_FEATHERS` come with each treasure; the Merchant sells them) takes the party
  home at once with all it found. **Forfeit** (click it twice) and a party all down go home with nothing found. Every way home heals
  the party.
- **The treasure** at the middle ends the mission. The score is the loot's worth, plus the treasure's (`dungeonTreasureWorth`: more
  each mission), plus a quick bonus (`dungeonQuickBonus`: all of the treasure's worth within a minute, none after ten). The end
  window lists what you found and the treasure's Bombs and Escape Feather; Back to the Lobby puts everything you carry, and the treasure's gold, into the Hoard.
- A dungeon is never saved: leaving one loses it, and your Lobby is as you left it.

## DEMO play

The Demo button under the bar (or the control command `dungeon demo`) lets the game play, running, at x4 when it takes over: in the Lobby it walks to the Portal; in a
dungeon it goes for loot close by, else the lost, else the treasure (keeping clear of the boss until the party is four strong), on the shortest way through the dungeon's tiles, opening a locked door on the
way with a key or blowing it with Bombs from the tile before it; the party turns on foes that come near, the leader waits for
anyone left behind, and with every pack full it uses an Escape Feather; after the treasure it goes back to the Lobby by itself. The camera
follows your character (`App::dungeonDemo`).