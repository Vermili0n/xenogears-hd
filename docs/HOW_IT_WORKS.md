# How the port works

Three layers, each in its own folder of `port/`:

```
Weltall core (C++, MIT, not in this repo)   the game itself: field, battle, world map, arena, menus, movies, sound
        |   frames as data (polygons, sprite quads, 2D draw lists, VRAM), PCM sound
bridge  (port/bridge, C++, GDExtension)    turns a core frame into flat vertex/index buffers, finds HD pictures
        |   ArrayMesh data, texture names, info() dictionary
shell   (port/game, Godot 4.7.2, GDScript) draws, lights, plays sound, reads input, loads the HD pictures
```

## The core

Weltall (<https://github.com/Roman215/Weltall>, v1.0.3) runs the game from the disc image and hands out each frame as
data instead of drawing it: the camera (GTE matrices), every placed model with its per-frame vertex colours, sprite
pieces of characters (`Quads`: matrix, corners, UV, texture page, CLUT), particles, the 2D layer (`FDrawList` in
320 x 224 screen pixels, with PS1 blend modes) and the whole VRAM (1024 x 512). Sound is pulled as PCM
(`FGameSoundSystem::Render`). The port does not change game logic; its four patches to Weltall only add switches the
bridge needs (see BUILD.md).

## The bridge (`bridge/src`)

- `xeno_session.*` - the core's frames -> plain buffers, without Godot headers. The world is built in view space
  (the Godot camera stays at the origin and the core moves the world): scene polygons, model vertices with their
  animation (MIMe) and joints, sprite pieces, particles. The battle, the world map and the gear arena are drawn in
  the PS1 painter's order ("as is"); the field uses a depth buffer.
- **Scene joins**: Weltall joins the seams of a map's scenery - a vertex of one placed model is drawn at a point of
  another, so that pieces the map's data leaves a hair apart meet. A join holds only while both models stand as the
  map's data places them (Weltall's `IsAsBuilt`; its own renderer does the same); once a script moves either model,
  the corner is its own model's again. The port used to apply every join in every frame: one model placed twice close
  together (two motorbikes) drew a thin polygon stretched from one to the other once a cutscene drove them apart.
  `info.scenery_unjoined` counts the corners let go; F6's `frame.txt` lists them.
- `xeno_core.*` - the `XenoCore` class GDScript talks to: `open`, `step(buttons)`, `info()`, `fill_world`,
  `fill_screen`, `vram`, save states, cheats, `frame_report`.
- `xeno_discs.*`, `xeno_translation.*` - find disc images by content (Weltall's library scan; the Russian fan
  translation is recognised by a hash of its boot program's code) and adapt the core to the translation: its
  narrow Cyrillic letter widths are read from its own program code, and 77 map archives whose header claims one byte
  more than the stream holds are mended in memory. The translation's text and font are read from its disc as they
  are. What this repository holds about the translation: the character-code table of `tools/rus_text.py` (which
  code is which Cyrillic letter, for reading text dumps) and, in `xeno_session.cpp`, the port's own line
  "Диск не найден." ("Disc not found.") written in the translation's character codes.
- `xeno_check.cpp` - the start-up check of the mod's batch file (which images are there, in which language the game
  will run).
- The other `.cpp` files are headless tools for measuring: map sweeps, sound to WAV, sprite coverage, story walks.

## The shell (`game/main.gd`)

One scene, one script. It steps the core once per game frame (tempo from `VblanksPerFrame`), fills the meshes,
draws the 2D layer on a canvas blended in 8-bit PS1 colour arithmetic (checked against Weltall's reference blending,
`tools/blend_check.py`), adds a sun with shadow maps, ambient light and SSAO on the field (F2 toggles), and feeds the
core's PCM into an `AudioStreamGenerator` with about four vblanks of buffer. The whole VRAM is one texture; 4/8/15-bit
pages and CLUTs are decoded in the shader (`game/shaders/vram.gdshaderinc`).

Sun shadows (from issue #6, by thousandwheels-coder). The characters' sprites are drawn 3 % nearer the camera than
where they stand, so the floor never covers their feet; in the sun's shadow pass they go back to their place and turn
to face the sun about their feet (the bridge passes each character's feet in `CUSTOM3`), so the shadow starts at the
feet and keeps the sprite's width. Scenery polygons the PS1 leaves undrawn (off screen, back faces) are still sent as
shadow casters only (flag 16, 32 for a whole undrawn model) and kept in the shadow pass alone, so walls and roofs keep
their shadows as the camera turns. `spriteshadow=0` and `shadowcasters=0` restore the old behaviour; `shadowcasters=2`
also keeps whole undrawn models (a model hidden by its script could then cast a shadow).

The pack read from its zip (from issue #6, by thousandwheels-coder; `bridge/src/xeno_pack_zip.h`). A pack path ending in
`.zip` is read in place: the zip's central directory (zip64 too) gives each picture's name, offset and size, and a
picture is read with one seek. Only stored entries are used (the published zip is stored; `tools/make_pack_zip.py`
makes one from a folder). `main.gd` takes a `pack` folder with files in it first, then `pack.zip`, then
`XenogearsHD_pack.zip` beside `Play.cmd`.

A battle's shadows are the game's own: its sprites' pieces flattened on the floor and coloured black, a few lines of the
screen high. Drawn from the original texels their edge was in steps; now each takes its piece's pack picture and is drawn
soft (flag 64): the floor is darkened by the share of the picture's opaque texels under the pixel. A shadow is drawn
before its sprite and takes only the picture its sprite's piece found that frame (the pieces are looked up first,
`WarmBattleSpriteHits`): its own lookup, on the frames a sprite fades in, left the lookups by content a miss. `battleshadow=`
sets how dark (1, black, by default); `XENO_BATTLE_SHADOW_VRAM=1` draws them from VRAM as before.

A sprite's piece the pack has no picture for is drawn from VRAM with the steps of its edges as slopes (flag 128,
`psx_smooth` in `vram.gdshaderinc`): Scale2x's rule made continuous, the colours the texels' own. `pixelsmooth=0` draws
square texels.

Keys: F2 light, F3 HD pack, F5 save state, F9 load newest state, F6 frame report, F7 brighten dark places,
F8 battle flashes (as in the game / weak / off), F1 cheat panel, Tab fast-forward, F11 full screen. Every command-line argument is listed at the top of `main.gd`.

## How an HD picture is found

The HD pack is a Beetle-PSX-HD-style texture replacement pack: one file per VRAM upload, named
`<crc32 of the upload's 16-bit words>-<crc32 of its 16-colour palette>` (`.bc7` - a small header plus zlib-packed
BC7 blocks - or `.png`; PNG wins when both exist). The core already computes these names
(`BeetleTextureParts`, `BeetleTextureFileName`), so the port looks up exactly the names the emulator would.

- **Scenery** (models, ground): for every texture page + CLUT pair that has pictures, the bridge composes a 1024 x 1024
  RGBA page: the original texels scaled 4x, with every upload that has a pack file laid over it. Polygons then sample
  that page. Reason: many polygons span several uploads, so "one file per polygon" missed most of them.
- **Sprites and the 2D layer**: one picture per piece. First the upload's own name; for 4-bit sprites, if that
  fails, the name of the "drawn rectangle" (the words the piece is drawn from, hashed like an upload); a piece lying
  across several uploads is cut and each part takes its own picture. A piece wider than its picture repeats the
  picture's edge texel instead of falling back to VRAM.
- **By content**: when no name matches, two sources are asked, in this order.
  1. The table `data/sprite_alias_table.csv` (`SetAliasTable`, published): one line per substitution - what the game
     draws, as hashes (an upload's Beetle name, or the CRC-32 of a rectangle's or piece's texels through its palette),
     its size and palette, the pack picture to draw, and the few texels the game draws that the picture's original
     lacks. It holds no texels of the game. It was recorded from the index on the author's runs (every field map from a
     new game and from one story point, about a hundred of his saves through the whole game, every frame of the party's
     sprites), so it only knows what was met there.
  2. The index `sprite_alias_index.bin` (`SetAliasIndex`, not published: it holds the original texels): the texels of
     the upload (or rectangle, or piece) are compared with the original texels behind every pack picture of the same
     size and palette. A candidate is accepted when the texels opaque in both have the same colour within 8/255 per
     channel and at most max(2, 5 %) texels are opaque in only one of them.

  This catches pieces the game alters slightly before upload and Weltall's own stand-in pilot sprites. Texels the game
  draws but the original lacked are drawn from VRAM under the picture. `alias_record=<file>` writes every lookup as a
  table line (`?` where nothing was found), so a line can be added by hand.
  To add one: start the game from a command prompt as `Play.cmd alias_record=record.csv` (the file appears in the
  build's folder), take a line with `?` from it, put the name of a pack file in place of `?` and add the line to the
  table. The table's header says what each column is.

  Measured on the author's runs with the table's first 146 lines (it has 210 now): on the maps from a new game the
  sprite pieces left in pixels go from 1653 to 507, in his saves from 6931 to 1980, and 2163 of 2170 hero frames are
  fully HD (2093 without the table). In places the table was not made from it finds less: in a check on places left
  out of it, about two thirds of what the index finds. So small pilots in gears and some frames of Billy, Rico,
  Emeralda and Chuchu may stay in pixels where the author did not pass.
- **Pieces in a wider cell**: a sheet the game uploads in strips (a map's own sprite file) draws some parts in a cell
  narrower than the one they are kept in on the disc: the piece is the left of the part, and the part is the piece's
  width rounded up to whole 16-bit units of its page, transparent in the columns beyond. Neither the strip's name nor
  the piece's exact texels are then in the pack or in the index. So a sprite piece is also looked up, last, as itself
  padded on the right with transparent texels to whole units. The key is the same as an exact piece's, so the index
  and the table's `region-piece` lines answer it, and the piece is drawn over its share of the part's picture.
  Lookups of equal size come first and keep their pictures; among equal candidates the index's order decides. The
  table grew from 146 to 210 lines (lookups recorded this way, and others met on more runs). F6 names such a piece
  "found by content in a wider cell"; `XENO_WITHOUT_PADDED=1` switches the rule off for comparisons. Known risk: a
  few parts are drawn differently in different pictures of the pack, and a lookup by content can take the other one.
- **Palette hold** (`palhold=1|0`, on by default): a pack name carries the CRC of the whole palette, every colour of
  it, whether the upload's texels use it or not. The world map animates its water by rewriting the last 8 entries of
  two CLUT rows, entries the land's uploads never use: the land keeps its colours, but its name changes with each state
  of the water's cycle, and the pack has pictures of the land under several of those states, drawn in different
  manners. So about once a second the land switched for a few frames to another, differently drawn HD picture. The
  rule: when a model's texture comes again with the same texels under a palette whose colours used by those texels lie
  within 2 of 31 (the largest difference of one 5-bit channel) of the palette its picture was chosen under, that
  picture stays, also where the new palette has none; beyond the bound the picture is looked up anew and the distance
  is counted from there, so a fade passes the bound and changes the picture. Only models' textures (scenery, the
  world map's land and models, battle stages, gears) are held; characters' sprite pieces and the 2D layer always get
  the picture their palette names. The bound is measured: counting every such change of picture over the story's
  states, a playthrough's saved states, all 730 field maps, the world map's entries, the arena and battles, the
  models' changes fall at 0 (the land) and 1 (a battle stage dimmed by one step), then at 6-12 (the water's own colour
  cycle) and 17-28 (a field's palette really swapped); nothing lies between 1 and 6. In practice it holds pictures
  on the world map (always at distance 0) and for a few frames of a battle stage being dimmed. `palhold=0`
  switches it off (every lookup as before); F6's `frame.txt` lists the pictures kept and what they stand in for.
  Left as it is: the world map's water still alternates between HD and original pixels, as the pack has pictures for
  3 of the 5 states of its colour cycle (holding it would freeze the cycle).
- **Loading**: pictures load on worker threads. Scenery pages show the original texels until they are ready. Sprite and
  2D pictures new in a frame are loaded with priority and the frame waits for them for up to about 17 ms
  ("lazy sync", as the author's emulator setting did), so animation frames do not flash low-resolution.
- **Polygons drawn from VRAM** keep to their own corners' texels: a model's polygon on a page without pictures, or
  whose page is still loading, samples only from its corners' first to last texel, inclusive (Weltall's reference
  renderer clamps field polygons the same way). The PS1 steps its texels in whole numbers inside the corners; a GPU's
  interpolation may land a hair outside - a flat strip at v = 128 read at 127.9999 - and read the row above, another
  texture's, which showed on some GPUs as white-and-black noise on the top of a wall. A caller's own range (the world
  map's pieces) stands; a texture window has none.

What the pack does not have is drawn from the original VRAM texels (scaled), never left blank.

## Whole frames (1.9)

A sprite's frame is many small quads cut along the game's grid; the pack's pictures of them meet at seams. The bridge
recognises a frame by its signature - its parts as they show, each part's rectangle in the sprite's own pixels and its
texels as they face, transparent ones blank (`WholeFrameSignature`, FNV-64; `tools/whole_frames.py` computes the same) -
and draws the frame as one picture where one is known for that signature; an unknown frame stays in pieces.
`XENO_WHOLE_FRAMES` names folders (`<folder>/index.txt`: `<signature> <picture> <x0> <y0> <x1> <y1> <mirror>`) or an
archive; earlier entries win. The pictures were drawn per sprite set (`tools/whole_compose.py` and the sprite campaign);
a set shown under another palette is the same picture recoloured (`tools/whole_palettes.py`).

The archive (`tools/pack_frames.py`, format 1): a stored zip; `p/<hash>.webp` lossless pictures, every transparent pixel
(0, 0, 0, 0); `index.txt` a signature a line with one more field, the recolour table (0 none); `tables.txt` the tables
(`<id> <n>` then n times `r g b dr dg db`). Recolour, integers only: each pixel with alpha over 0 takes the shift of its
nearest table colour (squared RGB distance, the first on a tie), clamped to 0..255; alpha 0 stays (0, 0, 0, 0). The bridge
reads the WebP and recolours it on a worker thread (`RecolourWholeFrame`); a picture is one texture per (picture, table).

Since 2.0 a line of `index.txt` may end with the name of its figure's group: a figure drawn has all its pictures loaded
and kept, so none of the old pieces show as it starts to move. `parts.txt` finds a frame by its parts alone, when the game
turns them or moves them apart (Deathblows, throws): `<parts key> <picture> <x0> <y0> <x1> <y1> <group> <parts>` and per part
`<hash> <x0> <y0> <x1> <y1> <flip>`. The shell reads the groups through the bridge (`pack_frames_text`).

## The ground drawn whole (1.9)

The pack upscaled each texture upload alone, so tiles show their borders on the floors. `XENO_GROUND_DUMP` writes a
scene's opaque textured polygons and the pack's pictures of their pages; `tools/ground_whole.py` cuts each model part's
polygons into charts (one facing, joined through shared edges), lays each tile on the chart's plane continued by mirroring
inside its own texels, and blends the tiles with a Laplacian pyramid - within groups of polygons whose shared edges look
alike on both sides, so a made border (a door, a well's lid) stays sharp. Polygons with transparent texels (leaves,
grates) and polygons that overlap others in the chart's plane are left to their pages (`ground_unoverlap.py` for charts
already sewn). Charts go on sheets of at most 2048 pixels, packed as XBC7 (`tools/to_xbc7.gd`); `index.txt` per stage or
map: `<shape> <slot> <bone> <sheet> <axis u> <axis v> <u0> <v0> <pixels per unit> <width> <height> <numbers> [<pages>
<which>]`. The bridge draws a polygon from its chart while its page is in the state the chart was sewn from
(`XENO_GROUND`); corner normals are smoothed within 35 degrees so the light shows no steps between the chart's faces.

The world map (`XENO_WORLD_GROUND`, `tools/world_ground.py`): charts per terrain block of 16 x 16 cells, named by the
ground's hash; cells whose tiles animate (the sea) stay drawn from VRAM, bilinear within their tile; the fog is mixed by
the triangle's level as the game's palettes do. Its charts carry mip levels and are sampled anisotropically.

## The one pack zip (1.9)

`tools/pack_all.py` writes the release's `XenogearsHD_pack.zip`: every entry stored, zip64. `pack/<upload>-<palette>.bc7`
are the pack's pictures as before; `xhd_frames/` the whole frames' archive; `xhd_ground/battle/<stage>/`,
`xhd_ground/field/<map>/` and `xhd_world/<ground>/` the ground (sheets and index.txt; the field sheets' BC7 blocks far
from every polygon are zeroed, as nothing samples them). The bridge's zip reader keeps names under `xhd_` by their whole
name; when the pack is such a zip and `XENO_WHOLE_FRAMES` / `XENO_GROUND` / `XENO_WORLD_GROUND` are not set, the frames
and the ground are taken from it (`FImpl::TakePackParts`). An older build reads the same zip as a plain pack.

## F6: the frame report

F6 (in any program, cutscenes included) pauses the game and writes a folder into `reports/` (mod) or
`out/frame_reports/` (development tree):

- `shot.png` - the frame as shown; `shot_plain.png` - the same frame without the pack and the light;
- `frame.txt` - settings, the core's `info()`, open message windows, the party; then the bridge's report: every
  piece drawn **not** from the pack, grouped (sprite pieces, 2D, model textures, the rest), with its pack name,
  size, VRAM place, why it was not found (no file, still loading, page without pictures, lookup miss) and who drew it
  (actor, sprite set and frame, model); at the end the list of names the pack lacks; then every primitive of the
  frame (draw order, depth, corners, UVs);
- `state.state` and `inputs.txt` - the last quiet save state and the buttons since, so `script_file=inputs.txt`
  replays the way to that frame headless or in the window.

Limits: the replay loads the state as the field returning from a battle, so things counted from the map's entry tick
(rotating save-point signs, map animations) may differ; turbo and cheats used after the state are not replayed.

## The working rule: fix a class, not a scene

Every defect report was traced to a rule that holds for all scenes (the data of the core, the emulator's behaviour,
the pack's naming), and fixed as that rule, then measured over all maps / the whole story walk, not by eye on one
scene. Examples: sprite pieces drawn on their full cell with UVs to the last texel (from the pack author's own model
of how the game draws a frame); per-piece depth steps so earlier pieces stay on top as on the PS1; flat details lying
on a wall or floor (pictures, carpets, signs) pushed 0.1 % towards the eye when they lie on a polygon drawn earlier
(the PS1 orders them by its ordering table, the port by a depth buffer). Changes were checked with
`tools/regress.py` (pixel comparisons against reference shots, a sweep of all 730 field maps, a live 20 s run for
sound underruns).

## Known open places

Taken from the author's working notes at the end of the playthrough. "Not verified" means the author did not see it
in the game.

- **Battle panel black block** (one warehouse battle): the black quads are flat polygons of the battle scene itself
  in the core's data, drawn in their PS1 order; not compared with an emulator by eye, not changed.
- **Battle flashes** (F8, `flash=2|1|0`): the full-screen flash of a blow or a Deathblow is the battle frame's fade layer,
  one untextured tile over the screen that adds its colour, started by the effect's script. The bridge draws such a
  layer with all of its colour, a third or none (Weltall's own rule for its battle flashes setting, `DrawnFadeShare`);
  the battle's own fades and every darkening stay. Measured: with `flash=2` the picture equals the build before it
  pixel for pixel; the rule acts in battle only.
- **Dark scenes**: the port's unlit frame matches the core's picture; the game itself is that dark. F7 adds an
  optional brightening curve (off / weak / stronger). Night scenes with the added sun light still cast sun shadows.
- **Two reported scenes were not reproduced** from the nearest saves: partly low-resolution Bart in a red-lit cockpit
  cutscene, and odd shadows of a motorcycle in a night desert. Both need an F6 report taken on the spot.
- **Pack gaps left open**: a story character's texture that does not come from the map files; a gear set where the
  model drew a pilot instead of the gear on 6-7 frames; a set where the HD redraw dressed a character; pink fringe on
  13 gears (prepared, not applied by the author's choice); the item-list font of gear battles and the gauge of foot
  battles; one field particle; three battle sets painted in two palettes; further "0 x 0 piece" cases.
  Several recently added sets (newly painted NPCs, a few battle sets) were checked only on preview sheets - not
  verified in the game.
- **Not drawn in the gear arena**: the blur of the pause picture, the menu's motion trails, frame blending between
  passes; the gear's shadow square darkens its lower half (the battle and arena scenes are blended in linear light).
- **Seams**: thin light lines between scenery polygons/pages are visible with the HD pack.
- **Light indoors** mostly darkens: interiors have their lighting painted into the textures.
- **USA disc 2** was never tried (the playthrough used the Russian translation's two discs; the USA disc 1 far less).
  Only movie 13 (the opening) has an HD replacement.
- **Platforms**: tested on one PC. Direct3D 12 and OpenGL 3.3 start (Godot falls back when Vulkan is missing), but
  their picture was not compared. `--headless --import` exits with code 139 after a successful import (not
  investigated).
