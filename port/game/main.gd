extends Node3D
## The game drawn from WeltallCore's frames: the scene in view space under a fixed camera (the core moves the world),
## the 2D layer over it at 320 x 224 scaled to the window's height, on the canvas, blended as the PS1 blends (_flat_shader).
## Textures: the user's Beetle texture pack where it has
## pictures (the scenery's pages with the pack's pictures laid in, sprites' and the 2D layer's pictures as they are),
## the PS1's VRAM elsewhere. Light: a sun with shadows (the characters' sprites cast theirs), ambient light, SSAO.
##
## Command line (after --): map=4 | boot=1 | card=<memory card image> slot=<N>  games=<folder> pack=<folder> hd=1 light=1
##   sprites=0 (F3's "scenery only": the pack's pictures everywhere but on the sprites; else the player's last choice of F3)
##   root=<folder> (what relative locations are under; by default the xeno_port folder: games weltall/Games, saves
##   out/saves/game, states out/states, alias_index out/alias/sprite_alias_index.bin, alias_table
##   data/sprite_alias_table.csv, movies out/movies)
##   lang=ru|en|auto (auto: the discs in the games folder found by content, the Russian translation's disc 1 first)
##   ui=ru|en (the shell's own lines - the F1 panel, the notes, the window's title - in Russian or English for this run;
##   else the player's choice on the F1 panel, else Russian where the translation plays or Windows is Russian, _choose_ui)
##   rus=<image> (lang=ru: the translation's image, games_ru/xenogears_rus_xz.CUE)  alias_index=<file>  movies=<folder>
##   (disc 2 is taken by the bridge where the game asks for it, found by content: the translation's disc 2 in the folder
##   of rus= and then in games=, the USA's in games=; while it is missing a line over the game says where, _follow_disc)
##   voices=ja|en (with the translation: the movies' and battles' voices from the undub's discs or the USA's, where disc 2 is looked for)
##   sun=<energy> ambient=<energy>  dark=0|1|2 (F7's brightening of dark places: off, weak, stronger; else the player's
##   last choice, weak at first; scripted runs: weak unless given)
##   flash=2|1|0 (F8: the battle effects' full-screen flashes as in the game, weak, off; else the player's last choice, as
##   in the game at first; scripted runs: as in the game unless given)  flashlog=1 (for checks: a line whenever a battle
##   frame's fade layer changes)
##   ff=<frames> ff_script=<frames:buttons,...> (played undrawn before the script) script=<frames:buttons,...> shot=<png> log=1  sound=0  quit_after=<seconds>  states=<folder>  notes=1
##   saves=<folder> (the game's own saves elsewhere than out/saves/game, for checks)
##   at=<seconds>:save|load|hold=<buttons>|snap,... (live play, for checks: F5 or F9 pressed, buttons held from then on,
##   the window's shot into shot_dir=<folder>, by default out/shots/live)
##   hdsync=0 (the pack's own pictures drawn from VRAM until loaded, as before), hdlog=<csv> (the HD loading, per frame and picture)
##   palhold=1|0 (the palette hold, on by default: the same texels drawn again under a palette whose used colours barely
##   changed keep the pack's picture chosen before, FSession::SetPaletteHold; 0 looks each palette's picture up anew, as
##   before the hold, for comparisons)
##   alias=0 (no pictures found by content for uploads the pack has no name of: the table data/sprite_alias_table.csv,
##   then the index out/alias/sprite_alias_index.bin)  alias_table=<csv>  alias_record=<csv> (each lookup by content
##   written as a line of the table, the picture found or "?")
##   state=<file> map=<N> (that map entered from the state's point of the story, for checks)
##   world=0 / layer=0 (the 2D layer alone / the frame without it); the blend checks' layer_runs=, flat_f=, clear=,
##   checks=, as_blend= (tools/blend_check.py)
##   spriteshadow=0 (the characters' sprites' sun shadows as the quads give them, for comparisons; default: the shadow starts at the feet)
##   shadowcasters=0|1|2 (the scenery's undrawn polygons still cast the sun's shadow: none, those alone (default), whole models too)
##   battleshadow=<0..1> (a battle's shadows, the game's black copies of its sprites on the floor, drawn soft from the
##   pack: how dark; 1 black as the game's, the default)  pixelsmooth=0 (a sprite's pieces without a pack picture in square
##   texels, as before; default: their steps as slopes)  shadow_size= shadow_filter= shadow_blur= shadow_splits=
##   shadow_distance= (the sun's shadow map, Godot's defaults and 40)
## A new game is map=4; ff=8000 plays the opening through with Cross to Fei's room (map 14). boot=1 starts the console as
## a player does: the kernel's notice, the opening movie, the title (New Game from there).
## Every screen is drawn from the core's frames: the field, the battle, the world map (its 216-line screen: the camera's
## height follows info.scene_lines), the gear arena (Battling: its frame in the world map's form on 218 lines), the menus
## (over the field's or the world map's last picture), the movies (the Movie program's and the field's), the boot notice,
## the field's picture of the screen, a chapter's card. For checks a script's @arena=<from>.<kind>.<gear>.<gear>.<wins>.<level>
## has the running field ask for the arena with those six bytes (as the field's FE BF does; map=15 as Weltall's audit);
## @movie=<number>.<end frame> has it ask for that movie of the disc in the drive full screen (as FE 60 does).
## The pack's pictures load on worker threads: the scenery's pages are drawn from VRAM (the original's texels) until one
## is ready and switch to it once it is uploaded (uploads take at most TEXTURE_BUDGET_USEC of a rendered frame); the
## pack's own pictures (sprites, the 2D layer) are loaded on the frame that first draws them (hd_sync).
## The live game (no script, no shot) is heard unless sound=0; quit_after=<s> ends it after that long and prints one line
## (seconds, game frames, sound frames pushed, generator underruns). Scripted runs keep the sound unheard (deterministic).
## paced=1 with a script: its frames at the game's own pace and heard, for recordings with the engine's Movie Maker
## (Godot --write-movie <file>.avi --fixed-fps 60 ... -- paced=1 script=...; _play_paced says how).
## A script plays exactly one game frame per Godot frame, then saves the shot and quits; buttons are names joined
## by "+" (up, down, left, right, cross, circle, square, triangle, start, select, l1, r1, l2, r2) or "none", "~" after
## them taps them every other frame. A step can
## also be an action between frames: @save (F5), @load (F9), @snap (a shot now: <shot>_<n>.png, after the pictures load).
## F5 saves a state into out/states (states=<folder> elsewhere), F9 loads the newest there; the game's own saves (the
## File screen, the title's Continue) are kept in out/saves/game.
## F6 (a script's @report, at= report) makes a report of the frame shown at any moment, cutscenes too: a folder in
## out/frame_reports (reports=<folder> elsewhere) with the shot, the shot without the pack and the light, frame.txt (what is
## drawn not from the pack, every primitive), state.state and inputs.txt (script_file=<inputs.txt> plays that state's way
## to the frame again); _frame_report says how.
## Cheats (for running through the game quickly; off unless asked for): F1 opens the cheat panel (the game paused: the
## party's levels, HP/EP and deathblows, money, items, gears, random battles, turbo), Tab held runs the game at 4 times its pace where
## Weltall's own fast-forward runs (a battle, the field, the world map), F4 wins the battle being fought. On the command
## line: encounters=0 (random battles off), turbo=<2|4> (always that pace, live play); in a script @cheat=<cheat> (as
## core.cheat: money:N, exp:fei:N, level:fei:K, fill:party, deathblows:fei|party, gears, item:<list>:<id>:<count>, win, encounters:0) and
## @panel / @panel=<tab> (the panel shown or hidden, for shots), @ui=ru|en (the shell's language from then on, not kept);
## in at=: turbo<N>, panel, ui (the panel's language button pressed: the other language, kept).
## Controls (the F1 panel's fourth tab, _build_controls_tab): each of the pad's 14 buttons on a key and a gamepad button
## of the player's choice, the left stick's analog movement and dead zone, the core's free view (Weltall's player camera,
## FFieldProgram::AddViewInput) by the mouse (the right button held turns, the wheel zooms, the middle button resets) and
## the right stick; kept in user://settings.cfg [controls], never read by runs with a script, a shot or quit_after (the
## built-in keys KEYS / JOY / RAW_PAD). A script's @view=<turn>:<tilt>:<zoom> (degrees, degrees, halvings: positive
## nearer) or @view=reset gives the view the same input, @viewlog prints the view shown, @stick=<x>:<y> passes a left
## stick with the script's directions (its analog movement; @stick=off ends it); at= input=<event> plays a key,
## a gamepad's or the mouse's event through Godot's input as a hand would (_test_input), at= quit ends a live run.
## Recordings of the Deathblows: a script's @auto=<heroes>[;calm=N][;report=N+N] plays a battle's turns (_start_auto),
## battlelog=1 prints the party's command menu as it changes; with paced=1 paced_from= / paced_until= (game frames) record
## a stretch of it (out/video/record_all.py).

const PAD := {
	"select": 0, "l3": 1, "r3": 2, "start": 3, "up": 4, "right": 5, "down": 6, "left": 7, "l2": 8, "r2": 9,
	"l1": 10, "r1": 11, "triangle": 12, "circle": 13, "cross": 14, "square": 15,
}
const KEYS := {
	KEY_UP: "up", KEY_DOWN: "down", KEY_LEFT: "left", KEY_RIGHT: "right",
	KEY_X: "cross", KEY_Z: "circle", KEY_A: "square", KEY_S: "triangle",
	KEY_ENTER: "start", KEY_BACKSPACE: "select", KEY_Q: "l1", KEY_W: "r1", KEY_E: "l2", KEY_R: "r2",
}
const JOY := {
	JOY_BUTTON_A: "cross", JOY_BUTTON_B: "circle", JOY_BUTTON_X: "square", JOY_BUTTON_Y: "triangle",
	JOY_BUTTON_START: "start", JOY_BUTTON_BACK: "select", JOY_BUTTON_LEFT_SHOULDER: "l1", JOY_BUTTON_RIGHT_SHOULDER: "r1",
	JOY_BUTTON_LEFT_STICK: "l3", JOY_BUTTON_RIGHT_STICK: "r3",
	JOY_BUTTON_DPAD_UP: "up", JOY_BUTTON_DPAD_DOWN: "down", JOY_BUTTON_DPAD_LEFT: "left", JOY_BUTTON_DPAD_RIGHT: "right",
}
## The HD pack's folder, under root= unless absolute; pack=<folder> on the command line for another place (for example
## RetroArch's system/Xenogears (USA)-texture-replacements). Missing or empty: the game runs without HD and says so.
const PACK := "pack"
const PACK_ZIP_PUBLISHED := "XenogearsHD_pack.zip"
## The Russian translation's disc 1, a copy of the player's own in a folder git ignores (lang=ru, the default).
const RUSSIAN_DISC := "games_ru/xenogears_rus_xz.CUE"
## A gamepad Godot's database does not know reports its buttons as they are numbered on the pad. The user's Microntek /
## DragonRise USB Joystick (USB 0079:0006) is PlayStation-shaped: buttons 1-4 triangle, circle, cross, square, then L1, R1,
## L2, R2, Select, Start (SDL's gamecontrollerdb maps that kind so). Its pad and stick come as directions either way.
const RAW_PAD := {0: "triangle", 1: "circle", 2: "cross", 3: "square", 4: "l1", 5: "r1", 6: "l2", 7: "r2", 8: "select", 9: "start"}
const RAW_DIRECTIONS := {JOY_BUTTON_DPAD_UP: "up", JOY_BUTTON_DPAD_DOWN: "down", JOY_BUTTON_DPAD_LEFT: "left", JOY_BUTTON_DPAD_RIGHT: "right"}
## The pad's buttons the Controls tab rebinds, in its order, and their names there (L3 and R3 stay on the sticks' presses).
const PAD_ORDER := ["up", "down", "left", "right", "cross", "circle", "square", "triangle", "start", "select", "l1", "r1", "l2", "r2"]
const PAD_NAMES := {"up": "Вверх", "down": "Вниз", "left": "Влево", "right": "Вправо", "cross": "Крест", "circle": "Круг", "square": "Квадрат",
	"triangle": "Треугольник", "start": "Start", "select": "Select", "l1": "L1", "r1": "R1", "l2": "L2", "r2": "R2"}
## A gamepad binding from this on is an axis pushed past half (a trigger): AXIS_BINDING + the axis.
const AXIS_BINDING := 1000
## The buttons of a gamepad Godot's database knows, as its (Xbox) layout names them.
const KNOWN_PAD_NAMES := {JOY_BUTTON_A: "A", JOY_BUTTON_B: "B", JOY_BUTTON_X: "X", JOY_BUTTON_Y: "Y", JOY_BUTTON_BACK: "Back", JOY_BUTTON_GUIDE: "Guide",
	JOY_BUTTON_START: "Start", JOY_BUTTON_LEFT_STICK: "L3", JOY_BUTTON_RIGHT_STICK: "R3", JOY_BUTTON_LEFT_SHOULDER: "LB", JOY_BUTTON_RIGHT_SHOULDER: "RB",
	JOY_BUTTON_DPAD_UP: "D-pad Up", JOY_BUTTON_DPAD_DOWN: "D-pad Down", JOY_BUTTON_DPAD_LEFT: "D-pad Left", JOY_BUTTON_DPAD_RIGHT: "D-pad Right"}
## The keys the shell keeps for itself (_unhandled_key_input: F1-F9, F11, Esc closing the panel, Space in the battle
## review; Tab held for the turbo in _process): never a pad button's.
const RESERVED_KEYS := [KEY_F1, KEY_F2, KEY_F3, KEY_F4, KEY_F5, KEY_F6, KEY_F7, KEY_F8, KEY_F9, KEY_F11, KEY_ESCAPE, KEY_TAB, KEY_SPACE]
## The left stick's push that holds a direction, unless the player set another.
const STICK_DEAD_ZONE := 0.5
## The view's input as Weltall's defaults give it (ControlBindings.cpp, PadActions.cpp): the mouse turns 0.585 degrees a
## count at the middle of ten sensitivity levels (each four levels a tripling), a wheel notch zooms an eighth of a halving;
## the right stick turns 180 degrees and zooms one halving a second pushed all the way (each four levels a doubling),
## its axial dead zone 0.2.
const VIEW_DEGREES_PER_COUNT := 0.585
const VIEW_ZOOM_PER_NOTCH := 0.125
const VIEW_TURN_PER_SECOND := 180.0
const VIEW_ZOOM_PER_SECOND := 1.0
const VIEW_STICK_DEAD_ZONE := 0.2
const VIEW_LEVEL_DEFAULT := 5
# render_mode and alpha per blend mode (xeno_session.h EBlend): opaque, B/2+F/2, B+F, B-F, B+F/4.
const BLENDS := [
	["", ""],
	["blend_mix, depth_draw_never", "ALPHA = semi ? 0.5 : 1.0;"],
	["blend_add, depth_draw_never", "ALPHA = 1.0;"],
	["blend_sub, depth_draw_never", "ALPHA = 1.0;"],
	["blend_add, depth_draw_never", "ALPHA = semi ? 0.25 : 1.0;"],
]
## The shaders' kind of a pack picture's point (after their kinds uniform) where its primitive is semi-transparent: 1
## blends, 0.5 plain, 0 not drawn. Each point takes the kind of the original texel it shows (FSession::TexelKinds: 1
## blends, 0.5 plain, 0 transparent; white, no kinds noted: all blend). A transparent texel has none: the GPU never draws
## it. But a picture drawn larger than the original draws its shapes' rims past their texels' edges, over transparent
## texels (measured: up to two texels out): such a point shows the drawn texel nearest to it (distance from the point to
## the texel's square, among the primitive's own texels within two), and is drawn as that one is. None that near: the point
## shows nothing the primitive draws (another shape's rim reaching in), and is not drawn, as the GPU draws nothing there.
## Before, such points were all plain (as Weltall's renderer draws a picture without kinds over a transparent texel,
## TextureReplacements.ush): the rim of a blending shape stayed opaque, black where the shape faded out (colour 0, add).
const PICTURE_KINDS := """
float picture_kind(vec2 at, vec4 bounds) {
	ivec2 size = textureSize(kinds, 0);
	vec2 p = at * vec2(size);
	ivec2 under = clamp(ivec2(floor(p)), ivec2(0), size - 1);
	float kind = texelFetch(kinds, under, 0).r;
	if (kind > 0.25) {
		return kind;
	}
	ivec2 lowest = ivec2(0);
	ivec2 highest = size - 1;
	if (bounds.z >= 0.0) {
		lowest = clamp(ivec2(floor(min(bounds.xy, bounds.zw) * vec2(size) + 0.001)), ivec2(0), size - 1);
		highest = clamp(ivec2(ceil(max(bounds.xy, bounds.zw) * vec2(size) - 0.001)) - 1, lowest, size - 1);
	}
	vec2 f = p - vec2(under);
	float nearest = 1e9;
	kind = 0.0;
	for (int y = -2; y <= 2; y++) {
		for (int x = -2; x <= 2; x++) {
			ivec2 cell = under + ivec2(x, y);
			if (any(lessThan(cell, lowest)) || any(greaterThan(cell, highest))) {
				continue;
			}
			float k = texelFetch(kinds, cell, 0).r;
			if (k < 0.25) {
				continue;
			}
			vec2 d = max(max(vec2(float(x), float(y)) - f, f - vec2(float(x + 1), float(y + 1))), vec2(0.0));
			float d2 = dot(d, d);
			if (d2 < nearest) {
				nearest = d2;
				kind = k;
			}
		}
	}
	return kind;
}
"""
## The shaders' inset of a "page:" (after their hd uniform; from_page: the picture is one): the pack's pictures laid into a
## texture page, a polygon's texels a rectangle of it. The pack's pictures are upscaled a whole upload at a time, so where
## a polygon's texels end inside one (a tile's edge) the first line of HD texels leans to what lies beyond it, and the
## polygon's edge, which the taps clamp to, showed it as a thin line of the neighbour's colour (light lines along the
## ground's tiles). Measured on Lahan's pages (2319 polygons' rectangles): that line leans to the outside by about a
## quarter at the median, the next one no more than the texture's own run. So the taps keep one HD texel further in, along
## an axis the polygon spans at least 4 of the page's texels (16 HD): on a narrower one that line is more than a sixteenth
## of it, and leaving it out flattened its shading (a pipe's face 1 texel tall lost its gradient). (The page's mip levels
## also average a polygon's texels with its neighbours' near the edge; lowering the level there took the lines' lift on
## Lahan from 9.6 to 6.7 of 255 more, but visibly sharpened bands inside polygons seen very obliquely: not done.)
const PAGE_INSET := """
uniform bool from_page = false;
uniform bool page_mip_inset = true;
// The inset in HD texels along u and v, per polygon (worked out by the vertex shader: page_inset).
varying flat vec2 inset;
vec2 page_inset(vec4 bounds) {
	return from_page ? step(vec2(16.0), abs(bounds.zw - bounds.xy) * vec2(textureSize(hd, 0))) : vec2(0.0);
}
"""
## Which way the sunlight travels, in the game's world axes (y down): about 40 degrees up; with the game's usual camera,
## from the top left of the screen, so shadows fall to the lower right.
const SUN_TRAVELS := Vector3(0.9, 0.85, -0.5)
## The time of a rendered frame (its game frames, its build, its uploads) within which loaded pictures go up to the GPU:
## uploads start only while the frame so far is within it, and stop once it is spent (the first may run past it: a page
## with its mipmaps takes up to ~40 ms). Far under the sound's lead (4 vertical blanks, 67 ms), so loading never starves
## the sound; a frame that stepped and built the game uploads nothing, the frames between game frames do.
const TEXTURE_BUDGET_USEC := 4000
## The frame's VRAMs (xeno_session.h EVramSource): the scene's, the 2D layer's own (a menu's, the notice's), the overlay's.
const VRAM_SOURCES := 3

var core := XenoCore.new()
var world_mesh := ArrayMesh.new()
## The 2D layer: drawn on the canvas over the finished 3D picture (Godot's 2D target: 8 bits a channel, values as
## displayed, every blend clamped), one canvas mesh per run, in the list's order (_flat_shader says why).
var flat_layer: CanvasLayer
var flat_meshes: Array = []
## The field's screen wave (core.screen_wave): the 3D picture drawn again through the wave's grid, under the 2D layer.
var wave_node: MeshInstance2D
var wave_mesh := ArrayMesh.new()
## Per run: the node drawing it, and a second over it for a subtracting run (its texels that do not blend).
var flat_nodes: Array = []
var flat_warm: Array = []
## For the blend checks (tools/blend_check.py): layer_runs=<k> draws only the 2D layer's first k runs; flat_f=<k> draws
## run k alone, its blending pixels as their F, opaque (the rest discarded); clear=<r>,<g>,<b> (0-255) the clear colour.
var layer_runs := -1
var flat_f := -1
var clear_override := Color(-1, -1, -1)
var last_runs: Array = []
## checks=<k>+<k>...: after the shot, for each of those runs four more of the same frame (<shot>_r<k>_B/R/Fb/Fw.png):
## the runs before it, the runs up to it, it alone as F over black and over white (tools/blend_check.py reads them).
var check_runs: Array = []
## as_blend=<from>:<to> (checks only): runs of one blend mode drawn in another, for a mode the game has not drawn yet.
var blend_remap := [-1, -1]
var world_node: MeshInstance3D
var camera: Camera3D
var environment: Environment
var sun: DirectionalLight3D
var vram_texture: ImageTexture
## Each VRAM source's texture (the scene's is vram_texture) and the stamp of what was uploaded into it.
var vram_textures: Array = []
var vram_stamps: Array = []
## Pictures loading on worker threads: key -> [job, task, scene generation when asked]; keys whose picture could not be read.
var loading := {}
var failed := {}
## Pictures asked for ahead of need (a whole frame's group-mates, core.prefetch_textures), in the order asked, and those of
## them loading now: a few at a time at low priority, so a picture a frame waits on goes ahead of them (13.12.2026).
var prefetch_queue: Array = []
var prefetch_loading := {}
const PREFETCH_AT_ONCE := 8
## Past the frame's time (_load_pictures_now) the pictures the workers have already built still go up for this long, the
## first always (23.12.2026: on a slow PC every frame was past its time, nothing went up, and Fei ran in the old pack's
## pieces for seconds, DEBUG.md 1). Sprites' pictures only: the scenery's pages (up to ~40 ms each) keep the old rule.
const LATE_PICTURES_USEC := 2000
## The whole frames' groups (index.txt's ninth field: one figure's set), read beside the bridge's own (_read_figure_groups):
## a figure drawn keeps ALL its pictures (23.12.2026, DEBUG.md 1: Fei stood for some maps, his run was dropped, and each
## first step showed the old pack's pieces), and a figure whose pictures were dropped has them loaded again together (the
## bridge asks for a group ahead of need only once a session).
var figure_group := {}
var figure_mates := {}
var figures_asked := {}
var uploads_total := 0
var upload_usec_longest := 0
## The pack's own pictures (sprites' pieces, the 2D layer's, particles': not the "page:" textures of the scenery) are
## loaded on the frame that first draws them, as the user's core does with its HD caching "Lazy (synchronous)"
## (beetle_src/rhi/rhi_tt.c, get_hd_texture_index: every unbound combo of a draw dispatched to the IO pool, then the bind
## waits for its own; HD_TEXTURE_CACHE.md, "Pooled Lazy-sync"): all of a frame's new ones are built at once on the
## workers ahead of the scenery's pages, the frame waits for them (live play: while its process stays within a quarter of
## the sound's lead, process_started) and is built again with them. hdsync=0 draws VRAM's texels until they are ready
## (the earlier rule, for comparisons). A picture once loaded stays for the session (textures is never thinned for them).
var hd_sync := true
## alias=0: no pictures found by content (FSession::SetAliasIndex, SetAliasTable) - only the pack's own names, for comparisons.
## alias_index=<file>: the index elsewhere (the mod folder's data\). alias_table=<csv>: the table of what the index found,
## hashes only (data/sprite_alias_table.csv, asked first; a build without the index has only it). alias_record=<csv>:
## each lookup by content written as a line of the table (SetAliasRecord; off unless given).
const ALIAS_INDEX := "out/alias/sprite_alias_index.bin"
const ALIAS_TABLE := "data/sprite_alias_table.csv"
## Whole frames laid over the pack's (tools/frames_fix.py, 10.12.2026: Elly's forest copy with her hair whole), read
## after the pack when the bridge has set_frames_fix.
## 1.9.2 shipped data/frames_fix.zip, made for the 1.9 pack: left in a folder 2.0 was unpacked over, it would lay old
## pictures over the new pack, so the name is another one since 2.0 (none is shipped with it).
const FRAMES_FIX := "data/frames_fix_2.zip"
var alias_on := true
var alias_index := ""
var alias_table := ""
var alias_record := ""
## What finds pictures by content in this run (_read_pack), for the frame report's settings line.
var alias_found := "none"
## root=<folder>: what relative locations on the command line are under (by default the xeno_port folder, _from_root).
var root_folder := ""
## A script, a shot or a timed run: nobody to read a message in the window (_fail_in_window quits instead).
var unattended := false
## The game could not start and says why in the window (_fail_in_window); closing it ends the process with code 2.
var failed_to_start := false
## The pack's folder was missing or empty: the original's pictures, said once the game runs.
var pack_missing := false
## The pack in use gives no whole frames and no ground (1.8's unpacked folder or zip, or the one zip unpacked) and no
## XENO_* variable gives them: a line says so once, as the game starts (_read_pack).
var pack_old := false
## The pack in use is 1.9's, without the characters redrawn for 2.0: a line says so once.
var pack_before_2 := false
## voices=ja with the translation, and no Japanese voice disc found (core.voice_discs_held 0): the voices stay English,
## and a line says where the undub's discs go, once, as the game starts.
var voices_missing := false
## voices=ja with a voice disc held: the movie splice's outcome (core.voice_splice_report: how many movies play the
## translation's pictures over the undub's sound, which not and why) goes into the log once known, looked for each second.
var splice_report_due := false
var splice_report_at := 0
## The movies' replacements (_follow_movie): movies=<folder>, in it <disc>/<NN>.ogv as the bridge names the movie
## (info.movie_source, e.g. usa.disc1; info.movie_number, the movie's number in its disc's movie group, two digits) and
## beside it <NN>.txt, the video's time for the movie's frames ("offset=<s>", "rate=<x>": video time = offset + rate x
## (frame - 1) / 15; "video=<file>", from the sidecar's folder, where the movie plays another movie's video and has no
## .ogv of its own). The video is drawn in the movie picture's place, scaled to it (the video is the picture's 320 x 224
## at its own aspect); everything else stays the game's: its sound (the SPU's CD input), when the movie starts, ends or
## is skipped, the 2D layer over a field's movie. No file for a movie: the core's MDEC picture, as before.
const MOVIES := "out/movies"
var movies_folder := ""
var movie_video: VideoStreamPlayer
## The movie showing ("<source>/<NN>", "" none) and whether its replacement plays (its key then), the replacement's line,
## the movie frame shown last and when it changed (usec), and the measured drift (|video - line|, seconds) for the log.
var movie_key := ""
var movie_target := ""
var movie_replaced := false
var movie_offset := 0.0
var movie_rate := 1.0
var movie_frame_seen := 0
var movie_frame_at := 0
var movie_drift_worst := 0.0
var movie_drift_sum := 0.0
var movie_drift_count := 0
var movie_seeks := 0
var movie_catch_ups := 0
## Video time is held to the core's movie frame within this (2 frames of a 30 fps video): ahead, the video waits;
## behind, it plays faster until it is back (_sync_movie); more than MOVIE_SEEK_BEHIND behind, it seeks.
const MOVIE_TOLERANCE := 2.0 / 30.0
const MOVIE_SEEK_BEHIND := 3.0
## hdlog=<csv> (for checks): a line per built frame (its pictures waiting, sprite pieces from VRAM, loads), and at the end
## <csv>.keys.csv: each picture's key, kind, when it was first wanted and when it was ready (game frames and ms).
var hd_log: FileAccess
var hd_wanted_at := {}
var hd_ready_at := {}
var hd_sync_usec_longest := 0
var hd_sync_loaded := 0
## When the live _process began (usec): a frame waits for its new pictures only while the process stays within a quarter
## of the sound's lead (the rest is the frame's own work and its drawing), so a burst of new pictures (a map's first frames)
## never starves the sound; the pictures past that load on the workers and the frame draws VRAM's texels for them meanwhile.
var process_started := 0
var hd_sync_deferred := 0
## The shaders' warm-up (_warm_up): its mesh, and the rendered frames left before the game starts.
const WARM_FRAMES := 3
var warm_instance: MeshInstance3D
var warm_frames := 0
## gap_ms=<n> (for checks): process gaps longer than this are printed too, not only those longer than the sound's lead.
var gap_report_usec := 0
## The last live _process: its game frames and build, its uploads (usec), for the stall lines.
var last_build_usec := 0
var last_upload_usec := 0
## The screen the 2D layer is laid on (320 x 224, or 320 x 240 for the Movie program and the notice).
var screen_size := Vector2i(320, 224)
## The movie picture and the field's picture of the screen last taken into their textures.
var movie_shown := -1
## The subtitle line over the movie in its texture "movie_subtitle:" (info.movie_subtitle, 0: none shows): drawn over
## the movie's picture or its replacement video with the movie's own mesh (_show_flat).
var movie_subtitle_shown := 0
var cover_taken := 0
var lit := true
var hd := true
## F3 goes round all HD -> scenery only -> off: "scenery only" keeps the pack's pictures for the scenery, models, portraits
## and HUD and draws the sprites (the characters, a battle's figures) in their original texels (FDrawOptions::bHdSprites).
## Kept in user://settings.cfg when F3 is pressed (display/hd: 2 all, 1 scenery only, 0 off); hd=0|1 and sprites=0|1 on the
## command line override it; runs with a script, a shot or quit_after take those or all HD, never the player's saved choice.
var hd_sprites := true
const HD_NAMES := ["выкл", "окружение", "вкл"]
var blob := true
## The characters' sprites are drawn 3 % nearer the camera than where they stand (xeno_session.cpp, BuildWorld: Nearer =
## 0.97), so the floor never covers their lower rows; on screen nothing moves, but in 3D their feet float in front of the
## floor and the sun's shadow of them starts beside the feet. In the sun's shadow pass the sprites' pieces (the only
## quads with the normal Facing, PushViewQuadAt) go back to where they stand: their shadow starts at their feet.
## The bridge also gives each piece its character's feet (CUSTOM3): there the character turns to face the sun, so its
## shadow keeps the sprite's width at every angle of the camera.
## spriteshadow=0: as before, for comparisons.
const SPRITE_NEARER := 0.97
var sprite_shadow_fix := true
## The scenery's polygons the PS1 leaves undrawn this frame (the camera does not see them: off screen, a back face) still
## cast the sun's shadow: the bridge gives them flagged (xeno_session.cpp, BuildWorld: FlagShadowOnly 16, and 32 where
## their whole model is undrawn, hidden by its script or off screen) and the world shader keeps them in the sun's shadow
## pass only, collapsed everywhere else. Without them a building's walls and roof cast their shadow or not as the camera
## turns. shadowcasters=1 (the default): the polygons undrawn alone; 2: whole models too (a model its script hides would
## cast a ghost's shadow); 0: none, as before.
var shadow_casters := 1
## A battle's shadows (the game's black copies of its sprites flattened on the floor) drawn soft: how dark at most, the
## share of the floor's light taken away in linear light (battleshadow=; the game's own is all of it, opaque, in steps;
## the bridge's XENO_BATTLE_SHADOW_VRAM=1 draws them so, for comparisons).
var battle_shadow_alpha := 1.0
## A sprite's pieces the pack has no picture for, drawn from VRAM: the steps of their edges as slopes (vram.gdshaderinc,
## psx_smooth); pixelsmooth=0: square texels, as before.
var pixel_smooth := true
## F7, the shell's brightening of dark places (the game's own picture is that dark: its night textures and colours, measured
## out/fix_1115/C): over the whole game picture (the 3D scene and the game's 2D layer; not the shell's own lines), a curve
## of the brightest channel, y + s * y * (1 - y)^8, the colour kept: the shadows rise (24/255 -> 40 at "слабо", 57 at
## "сильнее"; 77 -> 84 / 90), from the middle up nothing to see (128 -> 129 / 129), white and black stay. Levels off / weak / stronger; weak unless the
## player chose another (kept in user://settings.cfg, only when F7 is pressed). dark=0|1|2 on the command line overrides it;
## runs with a script, a shot or quit_after take dark= or "weak", never the player's saved choice.
const DARK_STRENGTHS := [0.0, 1.5, 3.0]
const DARK_NAMES := ["выкл", "слабо", "сильнее"]
const SETTINGS_FILE := "user://settings.cfg"
var dark_level := 1
var dark_layer: CanvasLayer
## F8, the battle effects' flashes: the whole screen brightened for a few frames as an attack or an Ether lands. Measured
## (out/flash): the battle frame's fade layer, an untextured tile over the whole screen adding a colour (white or near it,
## mode 1 add or 3 add a quarter), started by an effect's script (FBattleShowFade::bFromEffect). The bridge draws its colour
## whole, at a share or not at all (FSession::SetBattleFlashes: the rule Weltall's own setting EBattleFlashes uses);
## every other fade (the battle's start, an escape, an event, any darkening, fades outside battle) stays as the game draws
## it. Levels: 2 as in the game (the default), 1 weak, 0 off; kept in user://settings.cfg when F8 is pressed, flash= on the
## command line overrides it; runs with a script, a shot or quit_after take flash= or 2, never the player's saved choice.
const FLASH_NAMES := ["выкл", "слабо", "как в игре"]
var flash_level := 2
var flash_log := false
var last_fade := PackedInt32Array()
## buttonlog=<file> (for checks): each scripted game frame's buttons, @auto's included, written at the end as a script
## (_script_of) - the same frames replayed by any build of the shell, with @snap where wanted.
var button_log := ""
var buttons_run := PackedInt32Array()
var pack_path := PACK
var pack_read := false
var shaders := {}
var materials := {}
var textures := {}
var page_loads := -1
## The scenes' own pictures (07.12.2026): the ground's charts (XENO_GROUND) and the whole frames (XENO_WHOLE_FRAMES)
## are large and many, each drawn in few scenes; kept for good they fill the video memory (a 4 GB card within some maps).
## Each one's scene count (page_loads) when last drawn; one not drawn for SCENE_PICTURES_KEPT scenes is dropped at a new
## scene, and the bridge asks for it again when it is needed (forget_texture).
const SCENE_PICTURES_KEPT := 2
## What the pictures from the pack take of the video memory (24.12.2026, DEBUG.md 19): the driver, refused memory 68 times
## in a row, took the game down with it. Every picture loaded is counted (picture_bytes) with the game frame that drew it
## last (picture_drawn). Over pictures_limit those drawn longest ago are dropped, but none drawn within PICTURES_FRESH
## game frames; a refusal, or one upload as slow as PICTURES_SLOW_USEC (the driver moving memory about: 0.6-0.9 s each in
## the seconds before that crash), drops all not drawn within PICTURES_FRESH_TIGHT frames, a refusal also lowers the limit
## to 3/4 of what was held and asks for no picture for PICTURES_PAUSE_USEC (the original's texels are drawn meanwhile).
## The bridge asks for a dropped picture again when it is drawn (forget_texture). vram_limit=<MB>, vram_refuse=<n> (the
## n-th picture refused once, for checks), vram_log=1.
const PICTURES_LIMIT_MB := 800
const PICTURES_LEAST_MB := 256
const PICTURES_FRESH := 300
const PICTURES_FRESH_TIGHT := 30
const PICTURES_SLOW_USEC := 250000
const PICTURES_PAUSE_USEC := 1000000
var pictures_limit := PICTURES_LIMIT_MB * 1048576
var picture_bytes := {}
var picture_drawn := {}
var pictures_held := 0
## The win cheat waiting for the battle's menu to close: frames waited, -1 none (_close_menu_to_win).
const WIN_CLOSE_FRAMES := 600
var win_pending := -1
var pictures_most := 0
var pictures_tight := ""
var pictures_paused_until := 0
var pictures_check_at := 0
var pictures_refused := 0
var pictures_noted_at := 0
var pictures_refuse_at := 0
var pictures_made := 0
var pictures_log := false
## scene_kept=<n> (checks): SCENE_PICTURES_KEPT for this run (0: what the scene before drew and this one not yet is dropped).
var scene_pictures_kept := SCENE_PICTURES_KEPT
var scene_picture_roots: Array[String] = []
var scene_pictures := {}
## The world map's ground charts (XENO_WORLD_GROUND, 08.12.2026): the world map is one scene however far one flies, so
## its charts are dropped by the game frames since they were last drawn: one not drawn for WORLD_CHARTS_KEPT frames (20 s
## at 30 frames a second; the drawn reach is 5 x 5 blocks, 9 x 9 at twice the reach) is dropped, and the bridge asks for
## it again when it is needed. Their pictures carry mipmaps and no transparency (alpha_any off).
const WORLD_CHARTS_KEPT := 600
var world_ground_root := ""
var world_charts := {}
var world_charts_most := 0
var world_charts_report_at := 0
## chartsaniso=0 (for comparisons): the world map's charts sampled as other pictures are (trilinear), not anisotropic.
## pagemip=0 (for comparisons): the pages' polygons sampled up to their edge whatever mipmap is read, as before 22.12.2026.
var page_mip_inset := true
var charts_anisotropic := true
## gpu_ms=1: the GPU time per frame, summed until the next shot.
var gpu_measure := false
var gpu_ms_sum := 0.0
var gpu_ms_frames := 0
## Live play: vertical blanks due and not yet run in a frame (the core's FTickClock counts them from real time).
var vblanks_due := 0
var script_steps: Array = []
var shot_path := ""
## shot_now=1: the shot as the frame stands, without waiting for the pictures still loading.
var shot_now := false
var save_state_path := ""
## Where F5 saves states and F9 loads the newest of them.
var states_folder := ""
## F6's frame reports (_frame_report): reports=<folder>, by default out/frame_reports; one being made (the game stands).
var reports_folder := ""
var reporting := false
## The disc played, as the report names it (the translation's image, or the games folder's USA disc).
var disc_played := ""
## F6 goes back to the newest state the bridge took at a quiet moment (where F5 could save) once this many game frames
## had run since the last (core.set_rolling_state). Every frame: measured live (map 316, 20 s, 564 captures) a capture
## takes 11 us on average, 54 us at most, a try where the game is not quiet under 5 us - nothing beside a 33 ms frame,
## and the state is then the last quiet frame before a cutscene.
const ROLLING_EVERY := 1
## The shell's own short notes (F5, F9): a label over everything, hidden when its time is up. Shown in live play, or with notes=1.
var note: Label
var note_until := 0
## The layer of the shell's own lines (the notes, the disc's line): hidden while F6 takes its shots (_frame_report), so a
## report's pictures hold the game's picture alone.
var shell_layer: CanvasLayer
var notes_shown := true
## A disc the game waits on that the bridge has not found (info.disc_wanted): a line under the notes saying which image
## to put where, for as long as it is missing (_follow_disc); the disc it was about.
var disc_note: Label
var disc_noted := 0
var disc_note_of: Array = []
## A scripted @snap: shots taken so far, and one being taken (the script waits for it).
var snaps := 0
var snapping := false
var log_frames := false
var battle_log := false
var last_turn := ""
## @auto (_start_auto): on; the Deathblows left per party slot ([name, buttons]) and the heroes' names; the turn's phase,
## frames in it, frames the ring has stood, the acting slot, the Deathblow being done, its next button, the buttons the
## game had taken, a button being held (frames left, which); calm= and report= (frames).
var auto_active := false
var auto_queue := {}
var auto_names := {}
var auto_phase := ""
var auto_count := 0
var auto_calm_seen := 0
var auto_actor := -1
var auto_blow: Array = []
var auto_index := 0
var auto_taken := 0
var auto_hold := 0
var auto_hold_button := ""
var auto_calm := 60
var auto_report: Array = []
## target= of @auto: the directions pressed in the attack mode to move the target cursor, those still to press this turn,
## whether a turn was aimed, and the enemy (cheat state's enemy_hp index) the aimed turn hit (-1 not known yet).
var auto_target := ""
var auto_aim := ""
var auto_aimed := false
var auto_target_enemy := -1
var auto_until := -1
## The Deathblow buttons as the cheat state writes them (Weak, Strong, Fierce) and the frames between two presses.
const AUTO_BUTTONS := {"W": "triangle", "S": "square", "F": "cross"}
const AUTO_GAP := 12
## target='s letters: the pad's directions (the game's own: world quarters, BattleTargets.cpp FindTargetInDirection).
const AUTO_AIM := {"R": "right", "D": "down", "L": "left", "U": "up"}
var frames_run := 0
## The heard sound (live play): the generator, its playback, its ring's room when empty, how far ahead the sound is made.
var want_sound := false
## paced=1: a script played at the game's own pace with its sound heard, for the engine's Movie Maker (_play_paced).
var paced := false
## The paced run's sound lead: two rendered frames of a 60 fps recording and a margin for the mixer's resampling, so the
## sound is heard about a frame after the picture that made it (the live lead, 4 vertical blanks, would be 50 ms late).
const PACED_LEAD_FRAMES := 2 * 735 + 64
## paced_from= / paced_until= (game frames): the paced part of the script; before it the frames run undrawn, PACED_WARP a
## rendered frame (warping), after it the run ends.
const PACED_WARP := 400
var paced_from := 0
var paced_until := -1
var warping := false
var sound_player: AudioStreamPlayer
var sound_playback: AudioStreamGeneratorPlayback
var sound_room := 0
var sound_lead := 0
var sound_pushed := 0
## Underruns of the playbacks before this one (a state loaded starts the playback anew).
var skips_before := 0
## quit_after: the live run's length, when it began (usec), game frames stepped in it, the longest wait between two
## _process calls (usec).
var quit_after := 0.0
## at=: the live run's timed presses of F5 / F9, [usec after the start, action], soonest first.
var live_actions: Array = []
## at=<s>:hold=<buttons> (for checks): buttons held in live play as if pressed.
var live_hold := 0
## The battle review (battle_review.cmd, 10.12.2026; the bridge's XENO_STAGE_TOUR with XENO_TOUR_MANUAL): every battle
## of the tour's records in turn, Space the next one; review_intro=<file> (steps as script= reads them) played as held
## buttons until the first battle begins, Cross tapped while the bridge says the results are on (info.tour_skip).
var review := false
var review_intro: Array = []
var review_record := -2
var review_taps := 0
var live_started := 0
var live_frames := 0
## at=<s>:snap (live play, for checks): where the window's shots go (shot_dir=, by default out/shots/live).
var live_shot_dir := ""
## The program, map and screen last drawn ("program/map/screen"), printed when they change.
var last_place := ""
## The live shots being encoded on workers: waited for before quitting (an unwaited task at exit crashes the engine).
var live_shot_tasks: Array = []
## pads=0: the gamepads are not read (live checks).
var pads_read := true
## At the end of the live run's first second: [usec, game frames, sound frames pushed, underruns].
var first_second: Array = []
var longest_gap := 0
var last_process := 0
## The cheat panel (F1): its layer, whether it is open (the game stands), its controls by name.
var cheat_layer: CanvasLayer
var cheat_open := false
var cheat_ui := {}
## The controls (_load_controls): each pad button's key, its gamepad binding on a pad Godot's database knows and on one it
## does not (a button, or AXIS_BINDING + an axis), and where they came from.
var key_of := {}
var pad_of := {}
var raw_pad_of := {}
var controls_from := "built-in"
## The left stick: its heading and push passed to the core (analog movement) or only its directions; the push that holds
## a direction. What _held read of it for the step: [x, y, the directions only it holds], and whether it is passed.
var analog_move := false
var stick_dead_zone := STICK_DEAD_ZONE
var stick_now := [128, 128, 0]
var analog_now := false
## A script's stick (@stick=): [x, y] passed with its directions, or empty.
var script_stick := []
## The bridge takes the stick's directions and the view's input (a build before them: buttons alone, no free view).
var bridge_view := false
## The free view by the mouse and the right stick (off unless the player turns it on), its sensitivity level (1-10), the
## input gathered since the last frame, the right button held, how many inputs the core was given.
var mouse_camera := false
var view_level := VIEW_LEVEL_DEFAULT
var view_turn := 0.0
var view_zoom := 0.0
var view_reset := false
var view_dragging := false
var view_inputs := 0
## The Controls tab waiting for a press: {"kind": "key" or "pad", "name": the pad button}, or empty.
var capture := {}
## Turbo: turbo=<N> (or at= turbo<N>) always runs N times the game's pace, Tab held TURBO_KEY_RATE; the rate the bridge has.
const TURBO_KEY_RATE := 4
var turbo_always := 1
## spar=1 (14.12.2026): an endless battle to look at the heroes' frames - while a battle goes on, every 20 game
## frames the party's HP and EP are made full and every enemy standing gets 30000 HP (the cheats battlefill, enemyhp).
var spar := false
var turbo_rate := 1
## The inventory's lists as the bridge numbers them (FSession::CheatItems).
const ITEM_LISTS := ["Предметы", "Оружие", "Аксессуары", "Оружие гиров", "Части гиров"]
## The shell's own lines in English (the game's text is the disc's): each Russian line of the shell, as the code has it,
## and its English, the terms as the USA disc has them. _t gives a line in the shell's language (ui_lang); a line with
## %-substitutions is looked up whole, before the %; a line missing here stays Russian (tools/ui_text_check.py lists those).
const UI_EN := {
	# The levels of F7 and F8, the window's title.
	"выкл": "off",
	"вкл": "on",
	"слабо": "weak",
	"сильнее": "stronger",
	"как в игре": "as in the game",
	"окружение": "scenery",
	"HD-текстуры (F3): все": "HD textures (F3): all",
	"HD-текстуры (F3): только окружение, персонажи в исходных пикселях": "HD textures (F3): scenery only, the characters in their original pixels",
	"HD-текстуры (F3): выкл": "HD textures (F3): off",
	"Xenogears (Godot)   текст: %s   F2 свет: %s   F3 HD: %s   F7 тёмное: %s   F8 вспышки: %s   F11 экран": "Xenogears (Godot)   text: %s   F2 light: %s   F3 HD: %s   F7 dark places: %s   F8 flashes: %s   F11 full screen",
	"Xenogears (Godot): игра не запустилась": "Xenogears (Godot): the game could not start",
	# The game that could not start.
	"В папке с образами нет диска 1 Xenogears: ни русского перевода, ни американского (USA).\n%s\n\nПоложите туда образ (BIN+CUE или CHD) и запустите игру снова. Подробнее — в ПРОЧТИ.txt.": "There is no Xenogears disc 1 in the disc images folder: neither the Russian translation's nor the American (USA) one.\n%s\n\nPut a disc image there (BIN+CUE or CHD) and start the game again. More in READ_FIRST.txt.",
	"Игра не запустилась: ": "The game could not start: ",
	"\n\n(Закройте это окно.)": "\n\n(Close this window.)",
	# The notes.
	"HD-текстур нет (папка pack): игра идёт с оригинальной графикой PlayStation": "No HD textures (the pack folder): the game runs with the original PlayStation graphics",
	"Этот HD-пак от версии 1.9: персонажи в нём старые. Скачайте XenogearsHD_pack.zip версии 2.0 и положите вместо него": "This HD pack is from version 1.9: its characters are the old ones. Download the XenogearsHD_pack.zip of 2.0 and put it in its place",
	"Этот HD-пак старый или распакованный: персонажи остаются кусками, на земле видны швы. Положите новый XenogearsHD_pack.zip рядом с Play.cmd и не распаковывайте его": "This HD pack is the old one or unpacked: characters stay in pieces and the ground has seams. Put the new XenogearsHD_pack.zip next to Play.cmd and do not unpack it",
	"Японская озвучка: в папке Games нет дисков undub, голоса остаются английскими. Положите диски undub (BIN+CUE или CHD) рядом с русскими": "Japanese voices: no undub disc found in Games, the voices stay English. Put the undub's discs (BIN+CUE or CHD) next to the Russian ones",
	"Диск %d найден — нажмите «подтвердить» (X), и игра пойдёт дальше": "Disc %d found: press Confirm (X) and the game goes on",
	"Видеопамять кончилась: сохранитесь (F5) и закройте лишние программы, например браузер": "The video memory ran out: save (F5) and close other programs, a browser for one",
	"русского перевода": "of the Russian translation",
	"Нужен диск %d %s: положите его образ (BIN+CUE или CHD, имя любое) в папку\n%s — игра найдёт его сама": "Disc %d %s is needed: put its image (BIN+CUE or CHD, any name) into the folder\n%s and the game will find it by itself",
	"Бой выигран (F4)": "Battle won (F4)",
	"Победа (F4) сейчас недоступна: ": "Win (F4) not available now: ",
	"Сохранено: ": "Saved: ",
	"Не сохранено: сейчас нельзя (только когда герой в вашей власти)": "Not saved: not now (only while you control the hero)",
	"Не сохранено: ": "Not saved: ",
	"Не загружено: в %s нет сохранений (F5)": "Not loaded: no states in %s (F5)",
	"Не загружено: ": "Not loaded: ",
	"Загружено: ": "Loaded: ",
	"Отчёт о кадре: ": "Frame report: ",
	"Тёмные места светлее (F7): ": "Dark places brighter (F7): ",
	"Вспышки в бою (F8): ": "Battle flashes (F8): ",
	" (не запомнено: ошибка %d)": " (not remembered: error %d)",
	"Язык интерфейса: русский": "Interface language: English",
	# The cheats' reasons (_cheat_why).
	"сейчас не бой": "not in a battle now",
	"открыто меню боя": "a battle menu is open",
	"исход боя уже решён (сюжетный бой ведёт сценарий)": "the battle's outcome is already decided (a story battle follows its script)",
	"только на поле и на карте мира": "only on the field and the world map",
	"уже последний уровень": "already at the last level",
	"список полон": "the list is full",
	"сейчас учить больше нечего: следующий приём требует уровня или открывается сюжетом": "nothing to learn now: the next Deathblow needs a higher level or opens with the story",
	# The cheat panel (F1).
	"Язык / Language: русский": "Language / Язык: English",
	"Читы — F1 или Esc: закрыть. Пока панель открыта, игра на паузе.": "Cheats: F1 or Esc to close. The game is paused while the panel is open.",
	"Всё, что изменено здесь, попадает в сохранения, сделанные после (File в меню игры, F5).": "Whatever is changed here goes into the saves made afterwards (File in the game's menu, F5).",
	"Партия и деньги": "Party and money",
	"Быстрая игра": "Fast play",
	"Предметы": "Items",
	"Все приёмы всей партии": "Party: all Deathblows",
	"Уровень, опыт и приёмы (deathblows) даёт правило самой игры, как за выигранный бой: статы растут по таблицам диска; приём учится, только если уровень героя не ниже нужного, 7-AP приёмы — когда их откроет сюжет; за опыт остальные персонажи получают четверть, как запасные.": "Levels, EXP and Deathblows come by the game's own rule, as for a battle won: stats grow by the disc's tables; a Deathblow is learned only at the level it needs, the 7-AP ones once the story opens them; of the EXP the other characters get a quarter, as the reserve does.",
	"Установить": "Set",
	"Гиры: HP и топливо полностью": "Gears: full HP and Fuel",
	"Случайные бои выключены (настройка самого Weltall «Encounters: None»)": "Random battles off (Weltall's own setting \"Encounters: None\")",
	"Скорость игры:": "Game speed:",
	"обычная (Tab — ×4, пока держишь)": "normal (Tab held: ×4)",
	"всегда ×2": "always ×2",
	"всегда ×4": "always ×4",
	"Ускоряется там же, где ускоряет сам Weltall: бой, поле (и сценки на нём), карта мира; ролики, меню и экран итогов боя идут как есть. Звук идёт в своём темпе: музыка не ускоряется, звуки игры звучат чаще.": "Faster where Weltall's own fast-forward works: battles, the field (and its scenes), the world map; movies, menus and the battle results run as they are. The sound keeps its pace: the music is not faster, the game's sounds come more often.",
	"Победить в бою (F4)": "Win the battle (F4)",
	"Победа — по правилам самой игры: враги падают, игра сама даёт опыт, деньги и находки и показывает итоги. В сюжетном бою исход ведёт сценарий.": "The win follows the game's own rules: the enemies fall, the game gives its EXP, G and items and shows the results. In a story battle the script decides the outcome.",
	"Оружие": "Weapons",
	"Аксессуары": "Accessories",
	"Оружие гиров": "Gear weapons",
	"Части гиров": "Gear parts",
	"Сколько:": "Count:",
	"Названия — из таблиц диска (на обоих дисках английские). Предмет кладётся, как его кладёт сама игра: в ячейку с ним или в первую свободную, не больше 99.": "The names are the disc's (English on both discs). An item is put where the game itself puts it: into its own slot or the first free one, 99 at most.",
	"Сейчас менять нельзя: уровни, приёмы, HP/EP, деньги, предметы и гиры меняются только на поле и на карте мира (в бою у партии свои копии, итоги боя перепишут их).": "Nothing can be changed now: levels, Deathblows, HP/EP, money, items and Gears change only on the field and the world map (in battle the party has its own copies, the battle's results would overwrite them).",
	"%s — уровень %d (эфирный %d)\nопыт %d, до следующего %d · эфирный опыт %d, до следующего %d\nHP %d/%d   EP %d/%d   атака %d, защита %d, ловкость %d, эфир %d, эф. защита %d, точность %d, уклонение %d": "%s: level %d (Ether level %d)\nEXP %d, next level in %d · Ether EXP %d, next in %d\nHP %d/%d   EP %d/%d   Attack %d, Defense %d, Agility %d, Ether %d, Ether Def %d, Hit %d, Evade %d",
	"+1 уровень": "+1 level",
	"+10 уровней": "+10 levels",
	"+10 000 опыта": "+10 000 EXP",
	"HP и EP полностью": "Full HP and EP",
	"Выучить все приёмы": "Learn all Deathblows",
	"Не сделано: ": "Not done: ",
	"%s: HP %d/%d, топливо %d/%d": "%s: HP %d/%d, Fuel %d/%d",
	"Партии нет (игра ещё не началась).": "No party (the game has not started yet).",
	"Деньги: %d G": "Money: %d G",
	"Гиры партии: ": "The party's Gears: ",
	"у партии сейчас нет гиров": "the party has no Gears now",
	"Бой: врагов на ногах %d": "Battle: enemies standing %d",
	"Исход боя уже решён": "The battle's outcome is decided",
	"Сейчас не бой": "Not in a battle now",
	"Сейчас менять нельзя: только на поле и на карте мира.": "Nothing can be changed now: only on the field and the world map.",
	"В сумке (предметы): ": "In the bag (items): ",
	"пусто": "empty",
	"приёмы: %d из %d": "Deathblows: %d of %d",
	"приёмов у героя нет (бой их не учит)": "no Deathblows for this hero (battles teach none)",
	"%s — с ур. %d": "%s at level %d",
	"; следующий: ": "; next: ",
	"; ещё %d (7 AP) откроет сюжет": "; %d more (7 AP) open with the story",
	"; AP за ход %d": "; AP per turn %d",
	"%s (есть %d)": "%s (have %d)",
	# The Controls tab (F1).
	"Управление": "Controls",
	"Вверх": "Up",
	"Вниз": "Down",
	"Влево": "Left",
	"Вправо": "Right",
	"Крест": "Cross",
	"Круг": "Circle",
	"Квадрат": "Square",
	"Треугольник": "Triangle",
	"Кнопка PlayStation": "PlayStation button",
	"Клавиша": "Key",
	"Геймпад": "Gamepad",
	"нажмите…": "press…",
	"кнопка %d": "button %d",
	"ось %d": "axis %d",
	"%s: нажмите клавишу (Esc — отмена)": "%s: press a key (Esc to cancel)",
	"%s: нажмите кнопку или курок геймпада (Esc — отмена)": "%s: press a gamepad button or trigger (Esc to cancel)",
	"Отменено": "Cancelled",
	"Клавиша %s занята оболочкой (F1–F9, F11, Esc, Tab, пробел): выберите другую": "The key %s is the shell's own (F1-F9, F11, Esc, Tab, Space): choose another",
	"%s: клавиша %s": "%s: key %s",
	"%s: клавиша %s; она была у кнопки «%s», та получила %s": "%s: key %s; it was the %s button's, which now has %s",
	"%s: геймпад %s": "%s: gamepad %s",
	"%s: геймпад %s; это было у кнопки «%s», та получила %s": "%s: gamepad %s; it was the %s button's, which now has %s",
	"Клавиши F1–F9, F11, Esc, Tab и пробел заняты оболочкой. Клавиша или кнопка, уже занятая другой кнопкой, меняется с ней местами.": "F1-F9, F11, Esc, Tab and Space are the shell's own keys. A key or button another button has changes places with it.",
	"Аналоговое движение левым стиком (скорость по наклону, как у DualShock)": "Analog movement with the left stick (the speed by how far it is pushed, as a DualShock)",
	"Мёртвая зона стика:": "Stick dead zone:",
	"Наклон левого стика, с которого он нажимает стрелку (меньше — герой трогается от лёгкого наклона).": "How far the left stick is pushed before it holds a direction (lower: the hero starts at a lighter push).",
	"Камера мышью и правым стиком": "Camera with the mouse and the right stick",
	"Правая кнопка мыши зажата — поворот, колесо — ближе и дальше, средняя кнопка — вид как был; правый стик — поворот и приближение, R3 — вид как был. На поле и на карте мира, пока герой в ваших руках (в бою, в меню и в роликах — вид самой игры). Стрелки поворачиваются вместе с видом.": "Right mouse button held: turn; the wheel: nearer and farther; the middle button: the view back; the right stick turns and zooms, R3 puts the view back. On the field and the world map while the hero is in your hands (battles, menus and movies keep the game's own view). The directions turn with the view.",
	"Чувствительность камеры:": "Camera sensitivity:",
	"Всё по умолчанию": "Everything to defaults",
	"Управление возвращено по умолчанию": "Controls back to their defaults",
	"Геймпад: %s": "Gamepad: %s",
	"Геймпад: %s (его нет в базе Godot: кнопки по номерам)": "Gamepad: %s (not in Godot's database: buttons by number)",
	"Геймпад не подключён: показаны кнопки геймпада из базы Godot (раскладка Xbox)": "No gamepad connected: the buttons shown are a gamepad's Godot knows (Xbox layout)",
}
## The shell's language, "ru" or "en" (_choose_ui), and where it came from (the frame report's settings line).
var ui_lang := "ru"
var ui_from := ""
## The window's title last set (printed when it changes).
var title_shown := ""


func _ready() -> void:
	for variable in ["XENO_GROUND", "XENO_WHOLE_FRAMES"]:
		# XENO_GROUND may give several folders separated by ';' (the bridge reads each).
		for root in OS.get_environment(variable).replace("\\", "/").split(";", false):
			if root.length() > 3:
				scene_picture_roots.append(root)
	charts_anisotropic = OS.get_cmdline_user_args().find("chartsaniso=0") < 0
	page_mip_inset = OS.get_cmdline_user_args().find("pagemip=0") < 0
	var world_root := OS.get_environment("XENO_WORLD_GROUND").replace("\\", "/")
	if world_root.length() > 3:
		world_ground_root = world_root
	var args := {}
	for arg in OS.get_cmdline_user_args():
		var pair := arg.split("=", true, 1)
		args[pair[0]] = pair[1] if pair.size() > 1 else "1"
	unattended = args.has("script") or args.has("script_file") or args.has("shot") or args.has("quit_after") or args.has("story_shots")
	# Every relative location on the command line is under one root: root=<folder>, by default the xeno_port folder (the
	# development tree); the mod folder's batch gives its own (games, pack, saves, states, alias_index, movies under it).
	if args.has("root"):
		root_folder = String(args["root"]).replace("\\", "/").rstrip("/")
	var games := _from_root(args.get("games", "weltall/Games"))
	# The game's text: lang=ru (the default) plays the Russian translation's disc 1 (rus=<.cue/.bin>; its own text, font,
	# pictures and sound), lang=en the USA disc as it is; lang=auto finds the discs in the games folder by their content
	# (core.survey_discs: whatever the files are called): the translation's disc 1 if it is there, else USA disc 1.
	var lang: String = args.get("lang", "ru")
	var translation := ""
	if lang == "auto":
		var survey: Dictionary = core.survey_discs(games)
		print("xeno: discs in ", games, ": ", survey)
		translation = survey.get("russian_disc_1", "")
		if translation.is_empty() and String(survey.get("usa_disc_1", "")).is_empty():
			# No disc open: the shell's language by Windows' alone.
			_choose_ui(args, "")
			_fail_in_window(_t("В папке с образами нет диска 1 Xenogears: ни русского перевода, ни американского (USA).\n%s\n\nПоложите туда образ (BIN+CUE или CHD) и запустите игру снова. Подробнее — в ПРОЧТИ.txt.") % games.replace("/", "\\"))
			return
	elif lang == "ru":
		translation = _from_root(args.get("rus", RUSSIAN_DISC))
		if not FileAccess.file_exists(translation):
			push_warning("xeno: no Russian disc at " + translation + ": the USA text plays")
			translation = ""
	# voices=ja|en: a translation's text with another disc's voices (the movies' and the battles'): the undub's Japanese or
	# the USA's English, found where disc 2 is looked for (FSession::SetVoices); not found, the translation's own. A
	# build of the bridge without set_voices plays as before.
	if args.has("voices") and core.has_method("set_voices"):
		core.set_voices(String(args["voices"]))
	var error := core.open(games, translation)
	print("xeno: language ", core.language())
	if args.has("voices") and core.has_method("voice_discs_held") and error.is_empty() and not translation.is_empty():
		var held: int = core.voice_discs_held()
		print("xeno: voices=%s: voice discs found %d" % [args["voices"], held])
		voices_missing = held == 0 and String(args["voices"]) == "ja"
		splice_report_due = held > 0 and String(args["voices"]) == "ja" and core.has_method("voice_splice_report")
	_choose_ui(args, core.language())
	disc_played = translation if not translation.is_empty() else "USA disc 1 in " + games
	hd = args.get("hd", "1") == "1"
	hd_sprites = args.get("sprites", "1") != "0"
	if not args.has("hd") and not args.has("sprites") and not unattended:
		var kept := ConfigFile.new()
		if kept.load(SETTINGS_FILE) == OK:
			var level := clampi(int(kept.get_value("display", "hd", 2)), 0, HD_NAMES.size() - 1)
			hd = level > 0
			hd_sprites = level == 2
	lit = args.get("light", "1") == "1"
	# gpu_ms=1 (for checks): the GPU's time per frame measured; its mean over the frames since the last shot printed with each shot.
	if args.get("gpu_ms", "0") == "1":
		gpu_measure = true
		RenderingServer.viewport_set_measure_render_time(get_viewport().get_viewport_rid(), true)
	blob = args.get("blob", "1") == "1"
	sprite_shadow_fix = args.get("spriteshadow", "1") != "0"
	shadow_casters = clampi(int(args.get("shadowcasters", "1")), 0, 2)
	battle_shadow_alpha = clampf(float(args.get("battleshadow", "1.0")), 0.0, 1.0)
	pixel_smooth = args.get("pixelsmooth", "1") != "0"
	pack_path = _from_root(args.get("pack", PACK))
	alias_on = args.get("alias", "1") != "0"
	alias_index = _from_root(args.get("alias_index", ALIAS_INDEX))
	alias_table = _from_root(args.get("alias_table", ALIAS_TABLE))
	scene_pictures_kept = int(args.get("scene_kept", SCENE_PICTURES_KEPT))
	pictures_limit = maxi(int(args.get("vram_limit", PICTURES_LIMIT_MB)), 1) * 1048576
	pictures_refuse_at = int(args.get("vram_refuse", 0))
	pictures_log = args.has("vram_log")
	review = not OS.get_environment("XENO_TOUR_MANUAL").is_empty() and not OS.get_environment("XENO_STAGE_TOUR").is_empty()
	if review and args.has("review_intro"):
		var intro_text := FileAccess.get_file_as_string(_from_root(args["review_intro"])).strip_edges().replace("\r", "").replace("\n", ",")
		for step in intro_text.split(",", false):
			if not step.begins_with("@"):
				var part := step.split(":")
				review_intro.append([int(part[0]), _buttons_of(part[1] if part.size() > 1 else "none")])
	alias_record = _from_root(args["alias_record"]) if args.has("alias_record") else ""
	movies_folder = _from_root(args.get("movies", MOVIES))
	if error.is_empty() and hd:
		# No pack (its folder missing or unreadable): the game plays with the original's pictures, and says so.
		var pack_error := _read_pack()
		if not pack_error.is_empty():
			push_warning("xeno: " + pack_error + ": the original's pictures")
			hd = false
			pack_missing = true
		elif core.has_method("pack_part_roots"):
			# A pack without the whole frames and the ground (and no variable naming them): it is an old or unpacked one.
			var parts: Dictionary = core.pack_part_roots()
			pack_old = (String(parts["frames"]) + String(parts["ground"])).is_empty() and OS.get_environment("XENO_WHOLE_FRAMES").is_empty() \
				and OS.get_environment("XENO_GROUND").is_empty()
			# 1.9's pack: its whole frames name no figures' groups (2.0's do).
			pack_before_2 = not pack_old and core.has_method("pack_frames_text") and not String(parts["frames"]).is_empty() \
				and OS.get_environment("XENO_WHOLE_FRAMES").is_empty() and figure_group.is_empty()
	core.set_options(hd, blob or not lit, lit, hd_sprites)
	print("xeno: hd %s, sprites from the pack %s" % [hd, hd_sprites])
	if error.is_empty():
		# The game's own saves (the File screen's, the title's Continue), never the user's memory card copies.
		# saves=<folder> (for checks): another store than the player's.
		var saves_error := core.set_save_folder(_from_root(args.get("saves", "out/saves/game")))
		if not saves_error.is_empty():
			push_error("xeno: saves: " + saves_error)
	states_folder = _from_root(args.get("states", "out/states"))
	reports_folder = _from_root(args.get("reports", "out/frame_reports"))
	# F6's state to go back to: taken at quiet moments as the game plays (scripts too: their @report has one).
	# rolling=<N> (for checks): another spacing, 0 none.
	core.set_rolling_state(int(args.get("rolling", str(ROLLING_EVERY))))
	# Pictures are drawn once the display has loaded them; until then the original's texels from VRAM.
	core.set_lazy_textures(true)
	for source in VRAM_SOURCES:
		var blank := Image.create_empty(1024, core.vram_rows(), false, Image.FORMAT_RG8)
		vram_textures.append(ImageTexture.create_from_image(blank))
		vram_stamps.append(-1)
	vram_texture = vram_textures[0]
	if error.is_empty() and args.get("boot", "0") == "1":
		# The console powered on: the kernel's notice, the opening movie, the title.
		error = core.power_on()
	elif error.is_empty() and args.has("card"):
		# A save of a memory card image: card=<file> lists them, card=<file> slot=N goes on from one.
		var slot := int(args.get("slot", "-1"))
		error = core.load_card(_from_root(args["card"]), slot)
		if slot < 0:
			print(error)
			set_process(false)
			get_tree().quit()
			return
	elif error.is_empty() and args.has("state"):
		# A save state the game made (F5): state=<file>, relative to the xeno_port folder.
		error = core.load_state(_from_root(args["state"]))
		# state=<file> map=<N> (for checks): that map entered from the loaded game's point of the story.
		# map=keep (battle_spar.cmd, 14.12.2026): the state as it was saved, though play.cmd always passes a map before it.
		if error.is_empty() and args.has("map") and String(args["map"]).is_valid_int():
			error = core.enter_field_keeping(int(args["map"]))
	elif error.is_empty() and args.has("worldmap"):
		# worldmap=<story>:<scene>:<arrival> (for checks): the world map entered directly, as world_sweep enters it.
		var parts := String(args["worldmap"]).split(":")
		error = core.enter_world_map(int(parts[0]), int(parts[1]) if parts.size() > 1 else 1, int(parts[2]) if parts.size() > 2 else 0)
	elif error.is_empty():
		error = core.enter_field(int(args.get("map", "4")))
	if not error.is_empty():
		push_error("xeno: " + error)
		_fail_in_window(_t("Игра не запустилась: ") + error)
		return
	# encounters=0: random battles off from the start (Weltall's own setting, kept over F9 and the title).
	if args.get("encounters", "1") == "0":
		_cheat("encounters:0")
	# cheat=<cheat>[,<cheat>...] (14.12.2026): cheats done as the game starts, in live play too; e.g.
	# cheat=party:1:0:5,deathblows:party puts Elly, Fei and Rico in the party (0 Fei, 1 Elly, 2 Citan, 3 Bart, 4 Billy,
	# 5 Rico, 6 Emeralda, 7 Chu-Chu, 8 Maria) - the user had no save with Elly in a battle.
	for one in String(args.get("cheat", "")).split(",", false):
		_cheat(one)
	spar = args.get("spar", "0") != "0"
	turbo_always = clampi(int(args.get("turbo", "1")), 1, 8)
	# Fast-forward without drawing, Cross pressed every other frame: a new game (map 4) reaches its first control.
	for frame in int(args.get("ff", "0")):
		error = core.step(1 << PAD.cross if frame % 2 == 0 else 0, 128, 128, false)
		if not error.is_empty():
			push_error("xeno: fast-forward frame %d: %s" % [frame, error])
			break
	# ff_script=<frames:buttons,...> (for recordings): those frames played the same way, undrawn and unheard, before the
	# script (a long walk to a random battle not recorded; buttons as script= has them, no actions).
	for step in String(args.get("ff_script", "")).split(",", false):
		var part := step.split(":")
		var held := _buttons_of(part[1] if part.size() > 1 else "none")
		for frame in int(part[0]):
			# "~" taps on the frames a script taps them (its step's frames left even).
			var buttons := held & 0xFFFF if not (held & (1 << 16)) or (int(part[0]) - frame) % 2 == 0 else 0
			error = core.step(buttons, 128, 128, false)
			if not error.is_empty():
				push_error("xeno: ff_script frame %d: %s" % [frame, error])
				break
	print("xeno: after fast-forward: ", core.info())
	shot_path = args.get("shot", "")
	shot_now = args.get("shot_now", "0") == "1"
	# With a script: savestate=<file> saves the game as F5 does once the script has run (for checks).
	save_state_path = _from_root(args["savestate"]) if args.has("savestate") else ""
	log_frames = args.has("log")
	battle_log = args.get("battlelog", "0") == "1"
	hd_sync = args.get("hdsync", "1") != "0"
	if args.has("hdlog"):
		hd_log = FileAccess.open(_from_root(args["hdlog"]), FileAccess.WRITE)
		hd_log.store_line("usec,game_frame,pass,waiting,sprite_pieces,sprite_hd,sprite_partial,sprite_vram,sprite_waiting,screen_textured,screen_hd,screen_waiting,loading_pages,loading_pictures,sync_loaded,sync_usec")
	# script_file=<file>: the script read from a file (an F6 report's inputs.txt), its lines joined by commas.
	var script_text: String = args.get("script", "")
	if args.has("script_file"):
		script_text = FileAccess.get_file_as_string(_from_root(args["script_file"])).strip_edges().replace("\r", "").replace("\n", ",")
	for step in script_text.split(",", false):
		if step.begins_with("@"):
			script_steps.append([0, 0, step.substr(1)])
			continue
		var part := step.split(":")
		script_steps.append([int(part[0]), _buttons_of(part[1] if part.size() > 1 else "none")])
	# story_shots=<folder> (for checks): every save state of the folder in name order (story_only=<text>: those whose names
	# hold it) loaded in turn, story_frames=N frames played with no buttons, then a shot <shot_dir>/<state's name>.png
	# once its pictures have loaded.
	if args.has("story_shots"):
		var folder := _from_root(args["story_shots"])
		var out_dir := _from_root(args.get("shot_dir", "out/shots/task7/story"))
		DirAccess.make_dir_recursive_absolute(out_dir)
		var names := DirAccess.get_files_at(folder)
		names.sort()
		var only: String = args.get("story_only", "")
		for name in names:
			if not name.ends_with(".state") or (not only.is_empty() and not name.contains(only)):
				continue
			script_steps.append([0, 0, "state=" + folder.path_join(name)])
			script_steps.append([int(args.get("story_frames", "120")), 0])
			script_steps.append([0, 0, "snapto=" + out_dir.path_join(name.get_basename() + ".png")])
		if shot_path.is_empty():
			shot_path = out_dir.path_join("_end.png")

	camera = Camera3D.new()
	camera.keep_aspect = Camera3D.KEEP_HEIGHT
	camera.near = 0.02
	camera.far = 400.0
	add_child(camera)
	environment = Environment.new()
	environment.background_mode = Environment.BG_COLOR
	environment.tonemap_mode = Environment.TONE_MAPPER_LINEAR
	environment.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	environment.ambient_light_color = Color(1, 1, 1)
	environment.ambient_light_energy = float(args.get("ambient", "0.55"))
	environment.ssao_enabled = lit
	environment.ssao_radius = 0.35
	environment.ssao_intensity = 1.6
	sun = DirectionalLight3D.new()
	sun.light_energy = float(args.get("sun", "0.75"))
	sun.shadow_enabled = true
	sun.shadow_bias = 0.03
	sun.shadow_normal_bias = 1.0
	sun.directional_shadow_max_distance = float(args.get("shadow_distance", "40"))
	# The sun's shadow map, for tuning (Godot's defaults): shadow_size=<atlas side> (4096), shadow_filter=0..5 (hard ..
	# ultra soft; 2), shadow_blur= (1.0), shadow_splits=1|2|4 (4), shadow_distance= above (40).
	RenderingServer.directional_shadow_atlas_set_size(int(args.get("shadow_size", "4096")), true)
	RenderingServer.directional_soft_shadow_filter_set_quality(int(args.get("shadow_filter", "2")))
	sun.shadow_blur = float(args.get("shadow_blur", "1.0"))
	match args.get("shadow_splits", "4"):
		"1":
			sun.directional_shadow_mode = DirectionalLight3D.SHADOW_ORTHOGONAL
		"2":
			sun.directional_shadow_mode = DirectionalLight3D.SHADOW_PARALLEL_2_SPLITS
	sun.visible = lit
	add_child(sun)
	_show_title()
	_log_pads()
	Input.joy_connection_changed.connect(_log_pads)
	var world_environment := WorldEnvironment.new()
	world_environment.environment = environment
	add_child(world_environment)

	var world := MeshInstance3D.new()
	world.mesh = world_mesh
	# world=0 (for checks): the 2D layer alone, over the clear colour.
	world.visible = args.get("world", "1") == "1"
	add_child(world)
	world_node = world
	flat_layer = CanvasLayer.new()
	flat_layer.layer = 1
	# layer=0 (for checks): the frame without its 2D layer.
	flat_layer.visible = args.get("layer", "1") == "1"
	layer_runs = int(args.get("layer_runs", "-1"))
	if args.has("as_blend"):
		var modes: PackedStringArray = String(args["as_blend"]).split(":")
		blend_remap = [int(modes[0]), int(modes[1])]
	for run in String(args.get("checks", "")).split("+", false):
		check_runs.append(int(run))
	flat_f = int(args.get("flat_f", "-1"))
	if args.has("clear"):
		var rgb: PackedStringArray = String(args["clear"]).split(",")
		clear_override = Color8(int(rgb[0]), int(rgb[1]), int(rgb[2]))
	add_child(flat_layer)
	# F7's brightening of dark places: over the game's 3D picture and its 2D layer, under the cheat panel and the notes.
	var dark_from := "default"
	if args.has("dark"):
		dark_level = clampi(int(args["dark"]), 0, DARK_STRENGTHS.size() - 1)
		dark_from = "dark="
	elif not unattended:
		var settings := ConfigFile.new()
		if settings.load(SETTINGS_FILE) == OK:
			dark_level = clampi(int(settings.get_value("display", "dark", dark_level)), 0, DARK_STRENGTHS.size() - 1)
			dark_from = SETTINGS_FILE
	print("xeno: dark places brightened %d (%s, from %s)" % [dark_level, DARK_NAMES[dark_level], dark_from])
	dark_layer = CanvasLayer.new()
	dark_layer.layer = 2
	var dark_rect := ColorRect.new()
	dark_rect.set_anchors_preset(Control.PRESET_FULL_RECT)
	dark_rect.mouse_filter = Control.MOUSE_FILTER_IGNORE
	var dark_material := ShaderMaterial.new()
	dark_material.shader = _dark_shader()
	dark_rect.material = dark_material
	dark_layer.add_child(dark_rect)
	add_child(dark_layer)
	_apply_dark()
	# F8's battle flashes (the bridge draws them, FSession::SetBattleFlashes).
	var flash_from := "default"
	if args.has("flash"):
		flash_level = clampi(int(args["flash"]), 0, FLASH_NAMES.size() - 1)
		flash_from = "flash="
	elif not unattended:
		var kept := ConfigFile.new()
		if kept.load(SETTINGS_FILE) == OK:
			flash_level = clampi(int(kept.get_value("display", "flash", flash_level)), 0, FLASH_NAMES.size() - 1)
			flash_from = SETTINGS_FILE
	core.set_battle_flashes(flash_level)
	flash_log = args.get("flashlog", "0") == "1"
	button_log = _from_root(args["buttonlog"]) if args.has("buttonlog") else ""
	print("xeno: battle flashes %d (%s, from %s)" % [flash_level, FLASH_NAMES[flash_level], flash_from])
	# The palette hold (FSession::SetPaletteHold): on unless palhold=0 (for comparisons; no key, not kept).
	core.set_palette_hold(args.get("palhold", "1") != "0")
	print("xeno: palette hold %s" % ("on" if core.palette_hold() else "off (palhold=0)"))
	# The screen wave's layer: over the 3D picture, under the 2D layer (the wave takes the scene alone, FieldSceneRendering.cpp).
	var wave_layer := CanvasLayer.new()
	wave_layer.layer = 0
	wave_node = MeshInstance2D.new()
	wave_node.mesh = wave_mesh
	var wave_material := ShaderMaterial.new()
	wave_material.shader = _wave_shader()
	wave_node.material = wave_material
	wave_node.visible = false
	wave_layer.add_child(wave_node)
	add_child(wave_layer)
	quit_after = float(args.get("quit_after", "0"))
	live_shot_dir = _from_root(args.get("shot_dir", "out/shots/live"))
	for timed in String(args.get("at", "")).split(",", false):
		# The action keeps its own colons (input=key:65:1).
		var pair := timed.split(":", true, 1)
		live_actions.append([int(float(pair[0]) * 1e6), pair[1] if pair.size() > 1 else ""])
	gap_report_usec = int(float(args.get("gap_ms", "0")) * 1000.0)
	# paced=1 (recordings with the engine's Movie Maker, --write-movie): the script's frames run at the game's own pace
	# (_play_paced), heard; without it a script plays a game frame per rendered frame, unheard.
	paced = args.get("paced", "0") == "1" and not script_steps.is_empty()
	paced_from = int(args.get("paced_from", "0"))
	paced_until = int(args.get("paced_until", "-1"))
	want_sound = (paced or (script_steps.is_empty() and shot_path.is_empty())) and args.get("sound", "1") != "0"
	# pads=0 (live checks): the gamepads are not read (a stray press would skip a movie being measured).
	pads_read = args.get("pads", "1") != "0"
	notes_shown = (script_steps.is_empty() and shot_path.is_empty()) or args.get("notes", "0") == "1"
	var layer := CanvasLayer.new()
	layer.layer = 100
	add_child(layer)
	shell_layer = layer
	note = Label.new()
	note.position = Vector2(16, 12)
	note.add_theme_font_size_override("font_size", 22)
	note.add_theme_color_override("font_color", Color(1, 1, 0.85))
	note.add_theme_color_override("font_outline_color", Color(0, 0, 0))
	note.add_theme_constant_override("outline_size", 6)
	note.visible = false
	layer.add_child(note)
	disc_note = note.duplicate()
	disc_note.position = Vector2(16, 48)
	layer.add_child(disc_note)
	bridge_view = core.has_method("add_view_input")
	_load_controls()
	_build_cheat_panel()
	_warm_up()


## Every shader the drawing can use (each layer, source and blend mode) drawn once before the game's clock and sound
## start: Godot compiles a shader's pipelines the first time it draws it, which stalled the first frames of a map or a
## battle by up to a quarter of a second. One triangle each in front of the camera, every pixel discarded (blank VRAM,
## a transparent picture), shadows cast; WARM_FRAMES rendered frames, then it goes.
func _warm_up() -> void:
	textures["warm:"] = ImageTexture.create_from_image(Image.create_empty(1, 1, false, Image.FORMAT_RGBA8))
	var mesh := ArrayMesh.new()
	var made: Array = []
	for layer in ["world", "battle"]:
		for texture in ["", "warm:"]:
			for blend in BLENDS.size():
				var arrays := []
				arrays.resize(Mesh.ARRAY_MAX)
				arrays[Mesh.ARRAY_VERTEX] = PackedVector3Array([Vector3(-0.1, -0.1, -1.0), Vector3(0.1, -0.1, -1.0), Vector3(0.0, 0.1, -1.0)])
				arrays[Mesh.ARRAY_NORMAL] = PackedVector3Array([Vector3(0, 0, 1), Vector3(0, 0, 1), Vector3(0, 0, 1)])
				arrays[Mesh.ARRAY_COLOR] = PackedColorArray([Color(0.5, 0.5, 0.5), Color(0.5, 0.5, 0.5), Color(0.5, 0.5, 0.5)])
				arrays[Mesh.ARRAY_TEX_UV] = PackedVector2Array([Vector2.ZERO, Vector2.ZERO, Vector2.ZERO])
				# Page (0, 0) 4-bit of blank VRAM: every texel transparent; a battle's order 0.5; no texel range, no drawing area.
				var c0 := PackedFloat32Array([0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0])
				var c1 := PackedFloat32Array([0, 0, 0, 0.5, 0, 0, 0, 0.5, 0, 0, 0, 0.5])
				var c2 := PackedFloat32Array([-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1])
				arrays[Mesh.ARRAY_CUSTOM0] = c0
				arrays[Mesh.ARRAY_CUSTOM1] = c1
				arrays[Mesh.ARRAY_CUSTOM2] = c2
				arrays[Mesh.ARRAY_CUSTOM3] = c2
				var format := (Mesh.ARRAY_CUSTOM_RGBA_FLOAT << Mesh.ARRAY_FORMAT_CUSTOM0_SHIFT) | (Mesh.ARRAY_CUSTOM_RGBA_FLOAT << Mesh.ARRAY_FORMAT_CUSTOM1_SHIFT) \
					| (Mesh.ARRAY_CUSTOM_RGBA_FLOAT << Mesh.ARRAY_FORMAT_CUSTOM2_SHIFT) | (Mesh.ARRAY_CUSTOM_RGBA_FLOAT << Mesh.ARRAY_FORMAT_CUSTOM3_SHIFT)
				mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays, [], {}, format)
				made.append(_material(layer, blend, texture, 0, 0))
	for surface in made.size():
		mesh.surface_set_material(surface, made[surface])
	warm_instance = MeshInstance3D.new()
	warm_instance.mesh = mesh
	add_child(warm_instance)
	# The 2D layer's shaders: a triangle each on the canvas, every pixel discarded the same way.
	var flat_mesh := ArrayMesh.new()
	var flat_arrays := []
	flat_arrays.resize(Mesh.ARRAY_MAX)
	flat_arrays[Mesh.ARRAY_VERTEX] = PackedVector2Array([Vector2(0, 0), Vector2(8, 0), Vector2(0, 8)])
	flat_arrays[Mesh.ARRAY_COLOR] = PackedColorArray([Color(0.5, 0.5, 0.5), Color(0.5, 0.5, 0.5), Color(0.5, 0.5, 0.5)])
	flat_arrays[Mesh.ARRAY_TEX_UV] = PackedVector2Array([Vector2.ZERO, Vector2.ZERO, Vector2.ZERO])
	flat_arrays[Mesh.ARRAY_CUSTOM0] = PackedFloat32Array([0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0])
	flat_arrays[Mesh.ARRAY_CUSTOM1] = PackedFloat32Array([-1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1])
	flat_mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, flat_arrays, [], {}, (Mesh.ARRAY_CUSTOM_RGBA_FLOAT << Mesh.ARRAY_FORMAT_CUSTOM0_SHIFT) \
		| (Mesh.ARRAY_CUSTOM_RGBA_FLOAT << Mesh.ARRAY_FORMAT_CUSTOM1_SHIFT) | Mesh.ARRAY_FLAG_USE_2D_VERTICES)
	for texture in ["", "warm:"]:
		for blend in BLENDS.size():
			for part in (2 if blend == 3 else 1):
				var node := MeshInstance2D.new()
				node.mesh = flat_mesh
				node.material = _flat_material(blend, texture, -1, 0, part)
				flat_layer.add_child(node)
				flat_warm.append(node)
	warm_frames = WARM_FRAMES


## The live game heard, as Weltall's UGameSoundSubsystem plays it (Source/Weltall/Private/Audio/GameSoundSubsystem.cpp):
## one output for the whole game, the core's own 44,100 Hz stereo, made as the device takes it. Here the main thread
## makes it right after the frames it steps, keeping it core.sound_lead_frames() ahead of the device: the time of the
## longest stall the game's clock rides through (4 vertical blanks), so a stall the game takes in its stride the sound
## does too, and after a longer one both drop the same time and stay in step.
func _start_sound() -> void:
	sound_lead = PACED_LEAD_FRAMES if paced else core.sound_lead_frames()
	var generator := AudioStreamGenerator.new()
	generator.mix_rate_mode = AudioStreamGenerator.MIX_RATE_CUSTOM
	generator.mix_rate = core.sound_rate()
	# Godot rounds the ring up to a power of two: room for the lead and more.
	generator.buffer_length = float(sound_lead) / core.sound_rate()
	sound_player = AudioStreamPlayer.new()
	sound_player.stream = generator
	add_child(sound_player)
	sound_player.play()
	sound_playback = sound_player.get_stream_playback()
	sound_room = sound_playback.get_frames_available()
	var error := core.hear(sound_lead)
	if not error.is_empty():
		push_error("xeno: sound: " + error)
	_feed_sound()
	print("xeno: sound heard, %d Hz, made %d frames (%.1f ms) ahead, ring %d frames" % [core.sound_rate(), sound_lead, sound_lead * 1000.0 / core.sound_rate(), sound_room])


## The generator's underruns in this run, every playback's.
func _skips() -> int:
	return skips_before + (sound_playback.get_skips() if sound_playback != null else 0)


## The sound made up to its lead over what the device has taken.
func _feed_sound() -> void:
	if sound_playback == null:
		return
	var want := sound_lead - (sound_room - sound_playback.get_frames_available())
	if want > 0:
		sound_playback.push_buffer(core.render_sound(want))
		sound_pushed += want


func _process(delta: float) -> void:
	if gpu_measure:
		gpu_ms_sum += RenderingServer.viewport_get_measured_render_time_gpu(get_viewport().get_viewport_rid())
		gpu_ms_frames += 1
	if note != null and note.visible and Time.get_ticks_msec() >= note_until:
		note.visible = false
	if splice_report_due and Time.get_ticks_msec() >= splice_report_at:
		# The movie splice looks at the voice disc's movies on a worker: its outcome into the log once it is known.
		splice_report_at = Time.get_ticks_msec() + 1000
		var report: String = core.voice_splice_report()
		if not report.is_empty():
			splice_report_due = false
			for line in report.split("\n"):
				print("xeno: ", line)
	if warm_frames > 0:
		# The shaders are being compiled (_warm_up): the game has not started yet.
		warm_frames -= 1
		if warm_frames == 0:
			warm_instance.queue_free()
			warm_instance = null
			for node in flat_warm:
				node.queue_free()
			flat_warm.clear()
		return
	if paced:
		_play_paced(delta)
		return
	if not script_steps.is_empty() or not shot_path.is_empty():
		_play_script()
		return
	var now := Time.get_ticks_usec()
	if reporting:
		# F6's report is being made: the game stands as under the cheat panel (no frames, no time let through to its
		# clock, the sound paused where it is); the wait is not a stall of the game's.
		_sync_movie(true)
		last_process = now
		return
	process_started = now
	if live_started == 0:
		# The live game begins: its clock and its sound start together.
		live_started = now
		if want_sound:
			_start_sound()
		# The start's notes, one under another (a single note line): the pack's, the voices'.
		var start_notes: Array[String] = []
		var start_ms := 0
		if pack_missing:
			start_notes.append(_t("HD-текстур нет (папка pack): игра идёт с оригинальной графикой PlayStation"))
			start_ms = 10000
		elif pack_old:
			start_notes.append(_t("Этот HD-пак старый или распакованный: персонажи остаются кусками, на земле видны швы. Положите новый XenogearsHD_pack.zip рядом с Play.cmd и не распаковывайте его"))
			start_ms = 12000
		elif pack_before_2:
			start_notes.append(_t("Этот HD-пак от версии 1.9: персонажи в нём старые. Скачайте XenogearsHD_pack.zip версии 2.0 и положите вместо него"))
			start_ms = 12000
		if voices_missing:
			start_notes.append(_t("Японская озвучка: в папке Games нет дисков undub, голоса остаются английскими. Положите диски undub (BIN+CUE или CHD) рядом с русскими"))
			start_ms = maxi(start_ms, 12000)
		if not start_notes.is_empty():
			_show_note("\n".join(start_notes))
			note_until = Time.get_ticks_msec() + start_ms
	elif last_process > 0:
		longest_gap = maxi(longest_gap, now - last_process)
		# A wait longer than the sound's lead: the device ran out of sound (and the game's clock dropped the time).
		if sound_playback != null and ((now - last_process) * core.sound_rate() > sound_lead * 1000000 or (gap_report_usec > 0 and now - last_process > gap_report_usec)):
			print("xeno: stall %.1f ms before frame %d (the process before: frames and build %.1f ms, uploads %.1f ms)" % [(now - last_process) / 1000.0, frames_run, last_build_usec / 1000.0, last_upload_usec / 1000.0])
	last_process = now
	if not live_actions.is_empty() and now - live_started >= live_actions[0][0]:
		var action: String = live_actions.pop_front()[1]
		if action == "save":
			_save_state()
		elif action == "load":
			_load_latest_state()
		elif action == "panel":
			_toggle_cheat_panel()
		elif action == "report":
			_frame_report()
		elif action == "review_next":
			# Space in the battle review (for checks).
			print("xeno: review next: '%s'" % core.cheat("tour_next"))
		elif action == "dark":
			# F7 pressed (for checks: the level kept for the next start).
			_next_dark()
		elif action == "flash":
			# F8 pressed (for checks: the level kept for the next start).
			_next_flash()
		elif action == "hd":
			# F3 pressed (for checks: the look kept for the next start).
			_next_hd()
		elif action == "ui":
			# The F1 panel's language button pressed (for checks: the language kept for the next start).
			_set_ui("en" if ui_lang == "ru" else "ru", true)
		elif action.begins_with("hold="):
			# Buttons held from now on as a player holds them (for checks of live play: a run, a walk); hold=none lets go.
			live_hold = _buttons_of(action.substr(5))
		elif action == "snap":
			# The window as it is now (live play, for checks): <shot_dir>/live_<ms>.png, with the movie's frame in the log.
			DirAccess.make_dir_recursive_absolute(live_shot_dir)
			var path := live_shot_dir.path_join("live_%06d.png" % ((now - live_started) / 1000))
			# Encoded on a worker: the sound's lead (67 ms) is shorter than a PNG of the window takes.
			var shot := get_viewport().get_texture().get_image()
			live_shot_tasks.append(WorkerThreadPool.add_task(func() -> void: shot.save_png(path), false, "xeno live shot"))
			var shown := core.info()
			print("xeno: snap %s at %.3f s: program %d, map %d, screen %d, movie %s %d frame %d, video %.3f s" % [path, (now - live_started) / 1e6, shown.get("program", -1),
				shown.get("map", -1), shown.get("screen", -1), shown.get("movie_source", ""), shown.get("movie_number", -1), shown.get("movie_shown_frame", 0),
				movie_video.stream_position if movie_replaced else -1.0])
		elif action.begins_with("turbo"):
			turbo_always = clampi(int(action.substr(5)), 1, 8)
			print("xeno: turbo %d at %.3f s, game frames %d, sound frames pushed %d, underruns %d" % [turbo_always, (now - live_started) / 1e6, live_frames, sound_pushed, _skips()])
		elif action.begins_with("input="):
			# A hand's input for checks of live play: a key, a gamepad's or the mouse's event through Godot's input.
			_test_input(action.substr(6))
		elif action == "viewlog":
			_log_view("at %.3f s, game frame %d" % [(now - live_started) / 1e6, live_frames])
		elif action.begins_with("panel="):
			# The panel opened on a tab (for checks: 3 the Controls tab).
			_toggle_cheat_panel(int(action.substr(6)))
		elif action.begins_with("capture="):
			# For checks: a button of the Controls tab pressed (capture=key:<pad button> or capture=pad:<pad button>).
			var parts := action.substr(8).split(":")
			_start_capture(parts[0], parts[1])
		elif action == "quit":
			# For checks of live play (quit_after would make the run unattended: the player's settings unread).
			print("xeno: quit at %.3f s, game frames %d" % [(now - live_started) / 1e6, live_frames])
			set_process(false)
			_finish_loading()
			get_tree().quit()
			return
	if cheat_open:
		# The cheat panel is open: the game stands (no frames, no sound made, the clock lets no time through: the playback
		# is paused and goes on from where it stood when the panel closes); only the pictures go on loading.
		_sync_movie(true)
		_pump_textures(TEXTURE_BUDGET_USEC, now)
		return
	_sync_movie(false)
	# Turbo (Tab held, or turbo=): the bridge runs the game that many times its pace where Weltall's fast-forward would.
	var turbo := maxi(turbo_always, TURBO_KEY_RATE if Input.is_physical_key_pressed(KEY_TAB) else 1)
	if turbo != turbo_rate:
		turbo_rate = turbo
		core.cheat("turbo:%d" % turbo)
	# Real time brings vertical blanks as Weltall's game screen counts them (FTickClock: after a stall at most 4 at once,
	# the rest dropped); a frame runs once it has its vertical blanks (GameLoopScreen.cpp, FGameLoopScreen::Update).
	vblanks_due += core.vblanks_due(delta)
	_feed_view(delta)
	var pace := core.game_pace()
	var runs := core.program_runs()
	var stepped := false
	while is_processing() and vblanks_due >= core.vblanks_per_frame():
		vblanks_due -= core.vblanks_per_frame()
		_step(_review_buttons(_held()) if review else _held(), true)
		live_frames += 1
		stepped = true
		# As Weltall's game screen: the extra frames of a fast-forward never spill into another program or a stretch
		# that runs at the game's own pace (GameLoopScreen.cpp, Update).
		if pace > 1 and (core.program_runs() != runs or core.game_pace() == 1):
			vblanks_due = 0
			break
	if stepped:
		_refresh()
	_feed_sound()
	last_build_usec = Time.get_ticks_usec() - now
	# Pictures loaded meanwhile go up to the GPU within the frame's budget; the next build draws them.
	_pump_textures(TEXTURE_BUDGET_USEC, now)
	var fed := Time.get_ticks_usec()
	if first_second.is_empty() and fed - live_started >= 1000000:
		# The first second (the map's pages are built in it: the frame stalls) apart, for the steady figures.
		first_second = [fed, live_frames, sound_pushed, _skips()]
	if quit_after > 0.0 and fed - live_started >= int(quit_after * 1e6):
		if first_second.is_empty():
			first_second = [live_started, 0, 0, 0]
		var rate: float = core.sound_rate()
		var seconds := (fed - live_started) / 1e6
		var skips := _skips()
		var steady: float = (fed - first_second[0]) / 1e6
		var steady_pushed: int = sound_pushed - first_second[2]
		print("xeno: quit_after %.3f s, game frames %d, sound frames pushed %d (rate x seconds %d, %+.2f %%), underruns %d; after the first second: %.3f s, game frames %d, pushed %d (rate x seconds %d, %+.2f %%), underruns %d; longest process gap %.1f ms; pictures uploaded %d (longest frame's uploads %.1f ms), still loading %d, failed %d; loaded on the frame drawing them %d (longest wait %.1f ms), left to the workers past the frame's time %d" % [
			seconds, live_frames, sound_pushed, int(rate * seconds), 100.0 * (sound_pushed / (rate * seconds) - 1.0), skips,
			steady, live_frames - first_second[1], steady_pushed, int(rate * steady), 100.0 * (steady_pushed / (rate * steady) - 1.0), skips - first_second[3],
			longest_gap / 1000.0, uploads_total, upload_usec_longest / 1000.0, loading.size(), failed.size(), hd_sync_loaded, hd_sync_usec_longest / 1000.0, hd_sync_deferred])
		print("xeno: rolling state (F6) ", core.rolling_stats())
		set_process(false)
		_finish_loading()
		get_tree().quit()


## paced=1: the script played as live play runs the game (for the engine's Movie Maker, --write-movie <file> with its fixed
## frame rate): each rendered frame's time brings vertical blanks (core.vblanks_due, as _process does), a script frame runs
## once a game frame's are due, and the sound is made right after up to its lead (PACED_LEAD_FRAMES) over what the
## recording's mixer has taken - the Movie Maker mixes exactly a frame's time of sound per rendered frame, so the picture
## and the sound keep together however slowly the frames are rendered. @snap and @report stop the game's frames while the
## sound plays on: not for recordings.
func _play_paced(delta: float) -> void:
	if snapping or reporting:
		return
	if frames_run < paced_from:
		# paced_from=<game frame>: the script's frames before it run undrawn and unheard, PACED_WARP a rendered frame (the
		# recording's first seconds then hold the warp; the log says where the paced part begins).
		warping = true
		for i in PACED_WARP:
			if frames_run >= paced_from or not is_processing() or snapping or reporting:
				break
			_play_script()
		warping = false
		_refresh()
		_pump_textures(TEXTURE_BUDGET_USEC, -1)
		return
	if live_started == 0:
		live_started = Time.get_ticks_usec()
		if want_sound:
			_start_sound()
		print("xeno: paced script from game frame %d at rendered frame %d, %d game frames to play, sound %s" % [frames_run,
			Engine.get_process_frames(), _script_frames(), "heard" if want_sound else "off"])
	vblanks_due += core.vblanks_due(delta)
	while is_processing() and not snapping and not reporting and vblanks_due >= core.vblanks_per_frame():
		vblanks_due -= core.vblanks_per_frame()
		if script_steps.is_empty() or (paced_until >= 0 and frames_run >= paced_until):
			print("xeno: paced end: rendered frames %d, game frames %d, sound frames pushed %d (%.3f s), underruns %d" % [
				Engine.get_process_frames(), frames_run, sound_pushed, sound_pushed / float(core.sound_rate()), _skips()])
			if not script_steps.is_empty():
				# paced_until=<game frame>: the recording ends there (the rest of the script unplayed).
				script_steps.clear()
				auto_active = false
		_play_script()
		live_frames += 1
	_feed_sound()


## The game frames a script still has to play.
func _script_frames() -> int:
	var total := 0
	for step in script_steps:
		total += int(step[0]) if step.size() == 2 else 0
	return total


func _play_script() -> void:
	if snapping or reporting:
		return
	while not auto_active and not script_steps.is_empty() and script_steps[0].size() > 2:
		# An action between frames.
		var action: String = script_steps.pop_front()[2]
		match action:
			"save":
				_save_state()
			"load":
				_load_latest_state()
			"snap":
				snaps += 1
				_snap(shot_path.get_basename() + "_%d.png" % snaps)
				return
			"report":
				# F6 pressed (the script waits for the report).
				_frame_report()
				return
			_:
				if action.begins_with("state="):
					# Another save state over the game running, as F9 loads one.
					_load_state_file(_from_root(action.substr(6)))
				elif action.begins_with("snapto="):
					_snap(_from_root(action.substr(7)))
					return
				elif action.begins_with("auto="):
					# For recordings: the battle's turns played by _auto_buttons (every learned Deathblow of the heroes named).
					_start_auto(action.substr(5))
				elif action.begins_with("cheat="):
					# A cheat as the panel does it (core.cheat), the panel's state printed after it.
					_cheat(action.substr(6))
				elif action.begins_with("arena="):
					# For checks: the running field asks for the Battling arena with FE BF's six bytes, dot-separated
					# (from.kind.gear.gear.wins.level), as Weltall's arena audit asks (core.ask_battling).
					var bytes := PackedInt32Array()
					for part in action.substr(6).split("."):
						bytes.append(int(part))
					print("xeno: arena asked %s: '%s'" % [action.substr(6), core.ask_battling(bytes)])
				elif action.begins_with("movie="):
					# For checks: the running field asks for a movie of the disc in the drive full screen, as FE 60 does:
					# @movie=<number>.<end frame> (core.ask_field_movie).
					var parts := action.substr(6).split(".")
					print("xeno: movie asked %s: '%s'" % [action.substr(6), core.ask_field_movie(int(parts[0]), int(parts[1]) if parts.size() > 1 else 1)])
				elif action.begins_with("map="):
					# For checks: that map entered from the running game's point of the story (as state= map= does at the start).
					var entered := core.enter_field_keeping(int(action.substr(4)))
					print("xeno: map %s entered: '%s'" % [action.substr(4), entered])
					_forget_game()
				elif action.begins_with("dark="):
					# F7's level for the shots after it (not kept): @dark=0|1|2.
					dark_level = clampi(int(action.substr(5)), 0, DARK_STRENGTHS.size() - 1)
					_apply_dark()
				elif action.begins_with("flash="):
					# F8's level for the frames after it (not kept): @flash=0|1|2.
					flash_level = clampi(int(action.substr(6)), 0, FLASH_NAMES.size() - 1)
					core.set_battle_flashes(flash_level)
					_show_title()
				elif action.begins_with("ui="):
					# The shell's language for what follows (not kept): @ui=ru|en.
					_set_ui("en" if action.substr(3) == "en" else "ru", false)
				elif action.begins_with("view="):
					# For checks: the player's view moved as the mouse moves it (core.add_view_input, applied at the next
					# frame): @view=<turn>:<tilt>:<zoom> (degrees, degrees, halvings: positive nearer), @view=reset.
					if not bridge_view:
						push_error("xeno: @view: this bridge has no add_view_input")
					elif action == "view=reset":
						print("xeno: view reset: '%s'" % core.add_view_input(0.0, 0.0, 0.0, true))
					else:
						var parts := action.substr(5).split(":")
						var moved := [float(parts[0]), float(parts[1]) if parts.size() > 1 else 0.0, float(parts[2]) if parts.size() > 2 else 0.0]
						print("xeno: view input %s: '%s'" % [moved, core.add_view_input(moved[0], moved[1], moved[2], false)])
				elif action == "viewlog":
					_log_view("frame %d" % frames_run)
				elif action.begins_with("stick="):
					# For checks of analog movement: @stick=<x>:<y> (0..255, 128 the centre) passed with the script's
					# directions as the stick's from then on, @stick=off the buttons alone again.
					var parts := action.substr(6).split(":")
					script_stick = [] if parts[0] == "off" or not bridge_view else [clampi(int(parts[0]), 0, 255), clampi(int(parts[1]), 0, 255)]
					print("xeno: script stick %s, leader at %s" % [script_stick, core.info().get("leader_position")])
				elif action == "panel" or action.begins_with("panel="):
					# The cheat panel shown or hidden (for shots), on a tab: @panel=<0-3>.
					_toggle_cheat_panel(int(action.substr(6)) if action.begins_with("panel=") else -1)
				else:
					push_error("xeno: unknown script action @" + action)
	if auto_active:
		_step(_auto_buttons())
		if not warping:
			_refresh()
			_pump_textures(TEXTURE_BUDGET_USEC, -1)
		return
	if script_steps.is_empty():
		_save_shot_and_quit()
		return
	var buttons: int = script_steps[0][1]
	if buttons & (1 << 16):
		buttons = buttons & 0xFFFF if script_steps[0][0] % 2 == 0 else 0
	_step(buttons)
	script_steps[0][0] -= 1
	if script_steps[0][0] <= 0:
		script_steps.pop_front()
		print("xeno: after step: ", core.info())
	if not warping:
		_refresh()
		_pump_textures(TEXTURE_BUDGET_USEC, -1)


## The win cheat asked for over a battle menu: Cancel tapped (2 frames of 8) until the menu is closed, then the battle won.
## The buttons of this frame. Given up after WIN_CLOSE_FRAMES (a menu that Cancel does not close).
func _close_menu_to_win() -> int:
	var error := core.cheat("win")
	if error == "a battle menu is open" and win_pending < WIN_CLOSE_FRAMES:
		win_pending += 1
		return 1 << PAD.circle if win_pending % 8 in [1, 2] else 0
	print("xeno: win after the menu closed: %d frames, '%s'" % [win_pending, error])
	win_pending = -1
	if not error.is_empty():
		_show_note(_t("Победа (F4) сейчас недоступна: ") + _cheat_why(error))
	return 0


## A game frame with the buttons held; live play passes the left stick with them where analog movement is on (_held); a
## script's @stick=<x>:<y> passes that stick, its directions held as the stick's alone (for checks of analog movement).
func _step(buttons: int, live := false) -> void:
	var error := ""
	if win_pending >= 0:
		buttons = _close_menu_to_win()
		live = false
	if live and analog_now:
		error = core.step(buttons, stick_now[0], stick_now[1], true, stick_now[2])
	elif not live and not script_stick.is_empty():
		error = core.step(buttons, script_stick[0], script_stick[1], true, buttons & (1 << PAD.up | 1 << PAD.down | 1 << PAD.left | 1 << PAD.right))
	else:
		error = core.step(buttons, 128, 128, false)
	frames_run += 1
	if spar and frames_run % 20 == 0 and core.cheat_state().get("can_win", false):
		core.cheat("battlefill")
		core.cheat("enemyhp:30000")
	if not button_log.is_empty():
		buttons_run.append(buttons)
	if not error.is_empty():
		push_error("xeno: frame %d: %s" % [frames_run, error])
		set_process(false)
		# The game has stopped: nothing makes its sound any more.
		if sound_player != null:
			sound_player.stop()
			sound_playback = null
	elif log_frames:
		print("xeno: ", frames_run, " ", core.info())
	if flash_log:
		# flashlog=1 (for checks): the battle frame's fade layer [linked, mode, r, g, b, an effect's], a line when it changes.
		var info: Dictionary = core.info()
		var fade: PackedInt32Array = info.get("battle_fade", PackedInt32Array())
		if fade != last_fade:
			print("xeno: fade %d %s share %s program %d" % [frames_run, fade, info.get("battle_flash_share", 1.0), int(info.get("program", -1))])
			last_fade = fade
	if battle_log:
		# battlelog=1 (for recordings' scripts): the party's command menu in a battle, a line when it changes.
		var turn := _battle_turn()
		if turn != last_turn:
			print("xeno: turn %d %s" % [frames_run, turn])
			last_turn = turn


## A script's @auto=<heroes>[;calm=<frames>][;report=<frames>] (for recordings of the Deathblows): from then on the
## battle's turns are played here, a game frame at a time, until every learned Deathblow (the cheat state's list, the
## game's own buttons: W triangle, S square, F cross) of the heroes named (party, or names joined by "+") has been done
## once, in the list's order, each on its hero's own turn. A turn: the command ring up with Attack under the cursor for
## calm= frames (60 unless given), every enemy given 30000 HP (the cheat enemyhp: no Deathblow ends the battle; the party
## is kept at its highest HP and EP every frame, battlefill), Attack confirmed, the buttons pressed one at a time as the
## game takes them; the turn then plays to its end. A hero with none left guards. report=<n>[+<n>...]: F6 reports that
## many frames after a Deathblow's last press (its animation). Each turn's frames are printed ("xeno: auto ..."), for
## cutting the recording.
## target=<letters> (R, D, L, U: the pad's directions): another enemy than the game's own choice is hit. On the first
## Deathblow turn the letters are pressed in the attack mode before the first button, AUTO_GAP frames apart (the cursor
## until=<slot> (15.12.2026, for a hero who does not act first: Maria): the turns are played as said (a hero with no
## Deathblow queued guards) until that party slot's command ring is up; the script then goes on from there.
## moves from the battle's first default, the first enemy slot); at every turn's end the game aims each slot at the enemy
## with the lowest HP (AimBattleSlot), and as enemyhp gives them all the same HP as a turn starts, that is the enemy the
## turn before hit: later turns start on the aimed enemy with no presses. Each turn checks it by the cheat state's HP
## ("xeno: auto target ..."); a turn found starting elsewhere is printed, not aimed again.
func _start_auto(text: String) -> void:
	var parts := text.split(";")
	var named: PackedStringArray = parts[0].to_lower().split("+")
	auto_calm = 60
	auto_report = []
	auto_target = ""
	auto_aimed = false
	auto_target_enemy = -1
	auto_until = -1
	for part in parts.slice(1):
		var pair := part.split("=")
		if pair[0] == "calm":
			auto_calm = int(pair[1])
		elif pair[0] == "target":
			auto_target = pair[1].to_upper()
			for letter in auto_target:
				if not AUTO_AIM.has(letter):
					push_error("xeno: @auto target= takes R, D, L, U: " + pair[1])
					auto_target = ""
					break
		elif pair[0] == "until":
			auto_until = int(pair[1])
		elif pair[0] == "report":
			for at in pair[1].split("+"):
				auto_report.append(int(at))
	var state: Dictionary = core.cheat_state()
	auto_queue = {}
	var party: Array = state.get("party", [])
	for slot in party.size():
		var hero: Dictionary = party[slot]
		if parts[0] != "party" and not named.has(String(hero.name).to_lower()):
			continue
		var blows: Array = []
		for blow in hero.deathblows:
			if blow[2] and blow[5] and not String(blow[6]).is_empty():
				blows.append([String(blow[1]), String(blow[6])])
		auto_queue[slot] = blows
		print("xeno: auto plan slot %d %s: %s" % [slot, hero.name, blows])
		auto_names[slot] = String(hero.name)
	auto_active = true
	auto_phase = "ring"
	auto_count = 0
	auto_calm_seen = 0


func _auto_press(button: String) -> int:
	auto_hold = 2
	auto_hold_button = button
	auto_count = 0
	return 1 << PAD[button]


func _auto_log(what: String) -> void:
	print("xeno: auto %s slot %d %s %s %s frame %d rendered %d" % [what, auto_actor, auto_names.get(auto_actor, "?"), auto_blow[0] if auto_blow.size() > 0 else "-",
		auto_blow[1] if auto_blow.size() > 1 else "-", frames_run, Engine.get_process_frames()])


## target= on a Deathblow turn's start (before enemyhp evens the HP): the enemy the cursor will start on is the one with the
## lowest HP, the first of them in slot order (BattleTargets.cpp PickBattleDefaultTarget); the first turn is aimed, the
## turn after learns the enemy it hit, the later ones are checked against it.
func _auto_aim_turn(enemy_hp: Array) -> void:
	var lowest := -1
	for index in enemy_hp.size():
		if int(enemy_hp[index]) >= 0 and (lowest < 0 or int(enemy_hp[index]) < int(enemy_hp[lowest])):
			lowest = index
	auto_aim = ""
	if not auto_aimed:
		auto_aimed = true
		auto_aim = auto_target
		print("xeno: auto target %s pressed from enemy %d, frame %d" % [auto_target, lowest, frames_run])
		return
	if auto_target_enemy < 0:
		auto_target_enemy = lowest
		print("xeno: auto target enemy %d (hit by the aimed turn), frame %d" % [lowest, frames_run])
	elif lowest != auto_target_enemy:
		print("xeno: auto target WARNING: slot %d starts on enemy %d, not %d (not aimed), frame %d" % [auto_actor, lowest, auto_target_enemy, frames_run])


## The next of target='s directions pressed (auto_aim, a letter a press).
func _auto_aim_press() -> int:
	var letter := auto_aim[0]
	auto_aim = auto_aim.substr(1)
	_auto_log("aim " + letter)
	return _auto_press(AUTO_AIM[letter])


## The buttons of the next game frame under @auto (_start_auto says how).
func _auto_buttons() -> int:
	# The party kept at its highest HP and EP every frame (the enemies, long-lived at 30000 HP, would fell it otherwise).
	core.cheat("battlefill")
	if auto_hold > 0:
		auto_hold -= 1
		return 1 << PAD[auto_hold_button]
	var state: Dictionary = core.cheat_state()
	auto_count += 1
	var left := 0
	for slot in auto_queue:
		left += auto_queue[slot].size()
	if not state.get("in_battle", false):
		print("xeno: auto ended: the battle is over, Deathblows left %d, frame %d" % [left, frames_run])
		auto_active = false
		return 0
	var acting := int(state.acting)
	var ring := int(state.menu_depth) == 1 and int(state.menu_state) == 1
	match auto_phase:
		"ring":
			auto_calm_seen = auto_calm_seen + 1 if ring else 0
			if auto_calm_seen < auto_calm:
				return 0
			auto_actor = acting
			auto_calm_seen = 0
			if auto_until >= 0 and acting == auto_until:
				# until=: that slot's ring is up - the script goes on from here (the turns before it were guarded).
				print("xeno: auto until: slot %d has the ring, frame %d" % [acting, frames_run])
				auto_active = false
				return 0
			var queue: Array = auto_queue.get(acting, [])
			if queue.is_empty():
				if left == 0 and auto_until < 0:
					print("xeno: auto finished, frame %d rendered %d" % [frames_run, Engine.get_process_frames()])
					auto_active = false
					return 0
				auto_blow = []
				_auto_log("guard")
				auto_phase = "guard"
				return _auto_press("left")
			auto_blow = queue.pop_front()
			if not auto_target.is_empty():
				_auto_aim_turn(state.get("enemy_hp", []))
			_cheat("enemyhp:30000")
			_auto_log("start")
			auto_phase = "confirm"
			return _auto_press("square")
		"aim":
			if auto_count >= AUTO_GAP and int(state.menu_state) == 5 and int(state.menu_depth) == 1:
				if not auto_aim.is_empty():
					return _auto_aim_press()
				auto_index = 0
				auto_taken = int(state.buttons)
				auto_phase = "press"
				return _auto_press(AUTO_BUTTONS[auto_blow[1][0]])
		"guard":
			if int(state.menu_state) == 3 and int(state.menu_depth) == 1:
				auto_phase = "turn"
				return _auto_press("square")
			if auto_count > 60:
				return _auto_press("left")
		"confirm":
			if int(state.menu_state) == 5 and int(state.menu_depth) == 1 and auto_count > 6:
				if not auto_aim.is_empty():
					# target=: the cursor moved first (the attack mode takes the directions until the first hit locks it).
					auto_phase = "aim"
					return _auto_aim_press()
				auto_index = 0
				auto_taken = int(state.buttons)
				auto_phase = "press"
				return _auto_press(AUTO_BUTTONS[auto_blow[1][0]])
			if auto_count > 90:
				# The confirm was not taken: again.
				return _auto_press("square")
		"press":
			if int(state.buttons) > auto_taken:
				auto_taken = int(state.buttons)
				auto_index += 1
				auto_count = 0
				if auto_index >= String(auto_blow[1]).length():
					_auto_log("pressed")
					auto_phase = "blow"
				else:
					auto_phase = "gap"
			elif auto_count > 45:
				return _auto_press(AUTO_BUTTONS[auto_blow[1][auto_index]])
		"gap":
			if auto_count >= AUTO_GAP and int(state.menu_depth) == 1:
				auto_phase = "press"
				return _auto_press(AUTO_BUTTONS[auto_blow[1][auto_index]])
		"blow":
			if auto_report.has(auto_count):
				_auto_log("report")
				_frame_report()
			if acting != auto_actor or int(state.menu_depth) == 0:
				_auto_log("done")
				auto_phase = "ring"
		"turn":
			if acting != auto_actor or int(state.menu_depth) == 0:
				auto_phase = "ring"
	return 0


## The party's command menu in a battle as core.cheat_state() has it: acting slot, menu state and depth, attack buttons
## taken, AP left ("" outside a battle).
func _battle_turn() -> String:
	var state: Dictionary = core.cheat_state()
	if not state.get("in_battle", false):
		return ""
	return "acting=%d menu=%d depth=%d buttons=%d ap=%d enemies=%d hp=%s" % [state.acting, state.menu_state, state.menu_depth, state.buttons, state.ap_left, state.enemies_left, state.get("enemy_hp", [])]


func _save_shot_and_quit() -> void:
	set_process(false)
	if not button_log.is_empty():
		var written := FileAccess.open(button_log, FileAccess.WRITE)
		if written != null:
			written.store_string(_script_of(buttons_run))
			written.close()
		print("xeno: buttonlog %s, %d frames" % [button_log, buttons_run.size()])
	# The shot shows the pack's pictures as the game would once they have loaded: the game waits (no frame steps) while
	# the frame is built again until no picture it asks for is still loading. shot_now=1 takes it at once instead.
	var waited := 0
	while not shot_now and waited < 1200:
		_pump_textures(1000000000)
		_refresh()
		_pump_textures(1000000000)
		if loading.is_empty() and int(core.info().waiting) == 0:
			break
		if loading.is_empty() and _only_failed_waiting():
			break
		waited += 1
		await get_tree().process_frame
	if waited > 0:
		print("xeno: shot waited %d frames for %d pictures (failed %d)" % [waited, uploads_total, failed.size()])
	await RenderingServer.frame_post_draw
	await RenderingServer.frame_post_draw
	get_viewport().get_texture().get_image().save_png(shot_path)
	if not save_state_path.is_empty():
		print("xeno: save state '", core.save_state(save_state_path), "'")
	print("xeno: shot ", shot_path, " ", core.info())
	# The video memory at the shot (for checks: what the pictures held take).
	if gpu_measure:
		print("xeno: shot gpu: %.2f ms a frame over %d frames" % [gpu_ms_sum / maxi(gpu_ms_frames, 1), gpu_ms_frames])
		gpu_ms_sum = 0.0
		gpu_ms_frames = 0
	print("xeno: shot memory: textures %.0f MB, video %.0f MB, %d pictures held" % [Performance.get_monitor(Performance.RENDER_TEXTURE_MEM_USED) / 1048576.0,
		Performance.get_monitor(Performance.RENDER_VIDEO_MEM_USED) / 1048576.0, textures.size()])
	# The field's open message windows as the core holds them (map, number in its table, codes), to check against the disc.
	for message in core.open_messages():
		print("xeno: message map %d index %d codes %s" % [message.map, message.index, PackedByteArray(message.codes).hex_encode()])
	# The 2D layer's runs as drawn: [blend, picture, VRAM source, unlit, drawing area, two passes] each.
	print("xeno: flat runs ", var_to_str(last_runs).replace("\n", " "))
	for run in check_runs:
		for variant in ["B", "R", "Fb", "Fw"]:
			layer_runs = run if variant == "B" else run + 1 if variant == "R" else -1
			flat_f = run if variant.begins_with("F") else -1
			world_node.visible = not variant.begins_with("F")
			clear_override = Color(0, 0, 0) if variant == "Fb" else Color(1, 1, 1) if variant == "Fw" else Color(-1, -1, -1)
			_refresh()
			await RenderingServer.frame_post_draw
			await RenderingServer.frame_post_draw
			get_viewport().get_texture().get_image().save_png(shot_path.get_basename() + "_r%d_%s.png" % [run, variant])
		print("xeno: checked run ", run)
	_finish_loading()
	get_tree().quit()


## A shot of the frame as it stands, once the pictures it asks for have loaded (as the final shot waits); the script waits.
func _snap(path: String) -> void:
	snapping = true
	var waited := 0
	while not shot_now and waited < 1200:
		_pump_textures(1000000000)
		_refresh()
		_pump_textures(1000000000)
		if loading.is_empty() and (int(core.info().waiting) == 0 or _only_failed_waiting()):
			break
		waited += 1
		await get_tree().process_frame
	await RenderingServer.frame_post_draw
	await RenderingServer.frame_post_draw
	get_viewport().get_texture().get_image().save_png(path)
	print("xeno: snap ", path, " ", core.info())
	snapping = false


## Whether the pictures still drawn from VRAM are only those that could not be read (they will never load).
func _only_failed_waiting() -> bool:
	return not failed.is_empty() and loading.is_empty() and core.wanted_textures().size() == 0


## The pictures loaded on worker threads: those the bridge asked for start loading; those built go up to the GPU while the
## frame's budget lasts (at least one), and the bridge is told they are ready. A page built for a scene before the current
## one is dropped.
func _pump_textures(budget_usec: int, frame_started: int = -1) -> void:
	for key in core.wanted_textures():
		_start_picture(key)
	_pump_prefetch()
	last_upload_usec = 0
	if loading.is_empty():
		return
	var started := Time.get_ticks_usec()
	# The frame's budget counts from its start (its game frames and build), or from now. Past it only figures' pictures
	# (small) go up, for LATE_PICTURES_USEC: a frame slow every time would else never take one loaded ahead.
	var since := frame_started if frame_started >= 0 else started
	var late := started - since >= budget_usec
	if late:
		since = started
		budget_usec = LATE_PICTURES_USEC
	var uploaded := 0
	for key in loading.keys():
		if late and not figure_group.has(key):
			continue
		var entry: Array = loading[key]
		if not WorkerThreadPool.is_task_completed(entry[1]):
			continue
		WorkerThreadPool.wait_for_task_completion(entry[1])
		var image: Image = core.take_built(entry[0])
		loading.erase(key)
		var ahead := prefetch_loading.has(key)
		prefetch_loading.erase(key)
		if String(key).begins_with("page:") and entry[2] != page_loads:
			continue
		if image == null or image.has_meta("failed"):
			failed[key] = true
			continue
		if not _keep_picture(key, image):
			continue
		core.mark_texture_ready(key)
		_note_ready(key)
		# Loaded ahead of need: counted as this scene's, so it is dropped like the others if it is never drawn.
		if ahead:
			_touch_scene_picture(key)
		uploaded += 1
		if Time.get_ticks_usec() - since >= budget_usec:
			break
	if uploaded > 0:
		uploads_total += uploaded
		last_upload_usec = Time.get_ticks_usec() - started
		upload_usec_longest = maxi(upload_usec_longest, last_upload_usec)


## A picture the bridge asked for starts building on a worker (unless it is loaded, loading or could not be read). Ahead:
## asked for ahead of need (prefetch), built at low priority and counted in prefetch_loading.
func _start_picture(key: String, ahead: bool = false) -> void:
	if not ahead and figure_group.has(key) and not figures_asked.has(figure_group[key]):
		# A figure drawn for the first time, or again after its pictures were dropped: all of them, before the others.
		figures_asked[figure_group[key]] = true
		var mates: Array = figure_mates[figure_group[key]].duplicate()
		mates.append_array(prefetch_queue)
		prefetch_queue = mates
	if hd_log != null and not ahead and not hd_wanted_at.has(key):
		hd_wanted_at[key] = [frames_run, Time.get_ticks_usec()]
	if textures.has(key) or loading.has(key) or failed.has(key):
		return
	if pictures_paused_until > 0:
		# The video memory was refused a moment ago: nothing is asked of it until the pause is over.
		if Time.get_ticks_usec() < pictures_paused_until:
			core.forget_texture(key)
			return
		pictures_paused_until = 0
	var job := core.texture_job(key)
	# The pack's own pictures (small, waited for by the frame drawing them, hd_sync) go ahead of the scenery's pages.
	var task := WorkerThreadPool.add_task(core.build_job.bind(job), hd_sync and not ahead and not key.begins_with("page:"), "xeno picture")
	loading[key] = [job, task, page_loads]
	if ahead:
		prefetch_loading[key] = true


## The pictures asked for ahead of need, a few at a time (PREFETCH_AT_ONCE): one a frame asks for meanwhile starts at
## once and at high priority (_start_picture), and the queue skips it when its turn comes.
func _pump_prefetch() -> void:
	prefetch_queue.append_array(core.prefetch_textures())
	while prefetch_loading.size() < PREFETCH_AT_ONCE and not prefetch_queue.is_empty():
		var key: String = prefetch_queue.pop_front()
		if textures.has(key) or loading.has(key) or failed.has(key):
			continue
		# A model's page asked for ahead (a battle's 3D objects): not once VRAM holds something else under it.
		if key.begins_with("page:") and not core.page_current(key):
			continue
		_start_picture(key, true)


## A picture's texture made and counted; false when the video memory was refused (the bridge will ask for it again).
func _keep_picture(key: String, image: Image) -> bool:
	pictures_made += 1
	var refused := pictures_paused_until > 0 and Time.get_ticks_usec() < pictures_paused_until
	var texture: ImageTexture = null
	if not refused:
		var started := Time.get_ticks_usec()
		texture = ImageTexture.create_from_image(image)
		refused = texture == null or (pictures_refuse_at > 0 and pictures_made == pictures_refuse_at) \
			or (RenderingServer.get_rendering_device() != null and not RenderingServer.texture_get_rd_texture(texture.get_rid()).is_valid())
		if refused:
			pictures_refused += 1
			pictures_limit = maxi(mini(pictures_limit, pictures_held / 4 * 3), PICTURES_LEAST_MB * 1048576)
			pictures_paused_until = Time.get_ticks_usec() + PICTURES_PAUSE_USEC
			pictures_tight = "refused"
			print("xeno: video memory refused (%d times), %d MB of pictures held, the limit now %d MB" % [pictures_refused, pictures_held >> 20, pictures_limit >> 20])
			if pictures_noted_at == 0 or Time.get_ticks_msec() - pictures_noted_at > 60000:
				pictures_noted_at = Time.get_ticks_msec()
				_show_note(_t("Видеопамять кончилась: сохранитесь (F5) и закройте лишние программы, например браузер"))
		elif Time.get_ticks_usec() - started >= PICTURES_SLOW_USEC and pictures_tight.is_empty() and frames_run >= pictures_check_at:
			pictures_tight = "slow upload"
	if refused:
		core.forget_texture(key)
		return false
	_uncount_picture(key)
	textures[key] = texture
	picture_bytes[key] = image.get_data_size()
	picture_drawn[key] = frames_run
	pictures_held += picture_bytes[key]
	pictures_most = maxi(pictures_most, pictures_held)
	return true


func _uncount_picture(key: String) -> void:
	pictures_held -= int(picture_bytes.get(key, 0))
	picture_bytes.erase(key)
	picture_drawn.erase(key)


## Before a frame is built: the pictures drawn longest ago dropped while they are over the limit, or all but the latest
## when the video memory is tight (pictures_tight). The bridge then builds the frame knowing they are gone.
func _trim_pictures() -> void:
	if pictures_tight.is_empty() and (pictures_held <= pictures_limit or frames_run < pictures_check_at):
		return
	pictures_check_at = frames_run + 30
	var tight := pictures_tight
	pictures_tight = ""
	var fresh := PICTURES_FRESH if tight.is_empty() else PICTURES_FRESH_TIGHT
	var target := pictures_limit / 5 * 4 if tight.is_empty() else 0
	var old: Array = picture_drawn.keys().filter(func(key): return frames_run - int(picture_drawn[key]) > fresh)
	old.sort_custom(func(a, b): return picture_drawn[a] < picture_drawn[b])
	var held := pictures_held
	var dropped := {}
	for key in old:
		if pictures_held <= target:
			break
		dropped[key] = true
		_uncount_picture(key)
		textures.erase(key)
		scene_pictures.erase(key)
		world_charts.erase(key)
		core.forget_texture(key)
	if dropped.is_empty():
		return
	for key in materials.keys():
		if dropped.has(String(key).get_slice("|", 2)):
			materials.erase(key)
	# A figure none of whose pictures is left is asked for whole again when it is next drawn.
	var left := {}
	for key in picture_bytes:
		if figure_group.has(key):
			left[figure_group[key]] = true
	for key in dropped:
		if figure_group.has(key) and not left.has(figure_group[key]):
			figures_asked.erase(figure_group[key])
	print("xeno: %d pictures dropped (%s), %d MB -> %d MB held, %d pictures left" % [dropped.size(), tight if not tight.is_empty() else "over %d MB" % (pictures_limit >> 20),
		held >> 20, pictures_held >> 20, picture_bytes.size()])


func _note_ready(key: String) -> void:
	if hd_log != null and not hd_ready_at.has(key):
		hd_ready_at[key] = [frames_run, Time.get_ticks_usec()]


## The pack's own pictures the frame just built asked for, loaded now (hd_sync): every one is dispatched to the workers,
## then each is waited for, uploaded and marked ready; the scenery's pages go on loading as before. True when any was
## loaded (the frame is then built again with them).
func _load_pictures_now() -> bool:
	var now: Array = []
	for key in core.wanted_textures():
		_start_picture(key)
		if not String(key).begins_with("page:") and loading.has(key):
			# A figure's whole frame first: it is what stands for all its pieces.
			if figure_group.has(key):
				now.push_front(key)
			else:
				now.append(key)
	if now.is_empty():
		return false
	var started := Time.get_ticks_usec()
	# Live play waits within a quarter of the sound's lead from the process's start; scripted runs wait for all.
	var until := process_started + sound_lead * 250000 / core.sound_rate() if script_steps.is_empty() and sound_lead > 0 else 0
	# A figure's whole frame is waited for within half of the lead (33 ms of 67): a set's first frame (Elly's run, 2403_0,
	# 23.12.2026, DEBUG.md 1) is asked for only as it shows, and a quarter had often passed by then.
	var until_figure := process_started + sound_lead * 500000 / core.sound_rate() if until > 0 else 0
	var loaded := false
	var late_started := 0
	for key in now:
		var entry: Array = loading[key]
		var late := until > 0 and Time.get_ticks_usec() >= (until_figure if figure_group.has(key) else until)
		if late:
			# Past the frame's time: one already built goes up all the same (LATE_PICTURES_USEC), for the next build to
			# draw (this frame is not built again for it); the rest as the workers finish them, VRAM's texels meanwhile.
			var late_now := Time.get_ticks_usec()
			if not WorkerThreadPool.is_task_completed(entry[1]) or (late_started > 0 and late_now - late_started >= LATE_PICTURES_USEC):
				hd_sync_deferred += 1
				continue
			if late_started == 0:
				late_started = late_now
		WorkerThreadPool.wait_for_task_completion(entry[1])
		var image: Image = core.take_built(entry[0])
		loading.erase(key)
		prefetch_loading.erase(key)
		if image == null or image.has_meta("failed"):
			failed[key] = true
			continue
		if not _keep_picture(key, image):
			continue
		core.mark_texture_ready(key)
		_note_ready(key)
		hd_sync_loaded += 1
		if late:
			# Counted as this scene's (as one loaded ahead is), so it is dropped like the others if it is never drawn.
			_touch_scene_picture(key)
		else:
			loaded = true
	var spent := Time.get_ticks_usec() - started
	hd_sync_usec_longest = maxi(hd_sync_usec_longest, spent)
	last_upload_usec += spent
	return loaded


func _log_hd(pass_number: int, loaded: int, spent: int) -> void:
	if hd_log == null:
		return
	var info := core.info()
	var pages := 0
	for key in loading.keys():
		pages += 1 if String(key).begins_with("page:") else 0
	hd_log.store_line("%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d" % [Time.get_ticks_usec(), frames_run, pass_number,
		int(info.get("waiting", 0)), int(info.get("sprite_pieces", 0)), int(info.get("sprite_hd", 0)), int(info.get("sprite_partial", 0)),
		int(info.get("sprite_vram", 0)), int(info.get("sprite_waiting", 0)), int(info.get("screen_textured", 0)), int(info.get("screen_hd", 0)),
		int(info.get("screen_waiting", 0)), pages, loading.size() - pages, loaded, spent])


func _close_hd_log() -> void:
	if hd_log == null:
		return
	var path := hd_log.get_path_absolute()
	hd_log.close()
	var keys := FileAccess.open(path + ".keys.csv", FileAccess.WRITE)
	keys.store_line("key,kind,wanted_frame,wanted_usec,ready_frame,ready_usec,frames,ms")
	for key in hd_wanted_at.keys():
		var wanted: Array = hd_wanted_at[key]
		var ready: Array = hd_ready_at.get(key, [-1, -1])
		var kind := "page" if String(key).begins_with("page:") else "picture"
		keys.store_line("%s,%s,%d,%d,%d,%d,%d,%.1f" % [key, kind, wanted[0], wanted[1], ready[0], ready[1], ready[0] - wanted[0] if ready[0] >= 0 else -1,
			(ready[1] - wanted[1]) / 1000.0 if ready[0] >= 0 else -1.0])
	keys.close()
	hd_log = null


## Every worker's picture finished (before quitting: they call into the core).
func _finish_loading() -> void:
	_close_hd_log()
	for task in live_shot_tasks:
		WorkerThreadPool.wait_for_task_completion(task)
	live_shot_tasks.clear()
	for key in loading.keys():
		WorkerThreadPool.wait_for_task_completion(loading[key][1])
		core.take_built(loading[key][0])
	loading.clear()


## The battle review's buttons for this frame (review): the intro's first, then the player's, with Cross tapped (a frame
## in six) while the bridge takes the results on to the next battle (info.tour_skip: a battle's win asked for).
func _review_buttons(held: int) -> int:
	var info := core.info()
	if not review_intro.is_empty():
		# The intro (a walk on the world map until an encounter) stops as the first battle begins.
		if info.get("battle", false):
			review_intro.clear()
			return held
		var buttons: int = review_intro[0][1]
		review_intro[0][0] -= 1
		if review_intro[0][0] <= 0:
			review_intro.pop_front()
		return held | buttons
	if info.get("tour_skip", false):
		review_taps += 1
		if review_taps % 6 == 0:
			held |= 1 << PAD.cross
	return held


## The battle review's line as each battle of a record begins: which, of how many, where from, the keys.
func _review_note(info: Dictionary) -> void:
	var record: int = info.get("tour_record", -1)
	if record == review_record:
		return
	review_record = record
	if record < 0:
		_show_note(_t("Просмотр боёв: первый бой ведёт сохранение, дальше по пробелу"))
		return
	_show_note(_t("Бой %d из %d (%s). Пробел — следующий, F6 — отчёт") % [record + 1, int(info.get("tour_records", 0)), String(info.get("tour_where", ""))])


func _refresh() -> void:
	var info := core.info()
	if review:
		_review_note(info)
	var place := "%d/%d/%d" % [info.get("program", -1), info.get("map", -1), info.get("screen", -1)]
	if place != last_place:
		# Where the game is (program, map, screen) whenever it changes, with the game frame and the live run's time.
		last_place = place
		print("xeno: now program %s at game frame %d, %.3f s" % [place, frames_run, (Time.get_ticks_usec() - live_started) / 1e6 if live_started > 0 else 0.0])
		print("xeno: pictures %d, %d MB held (at most %d, limit %d), textures %.0f MB, video memory %.0f MB" % [picture_bytes.size(), pictures_held >> 20, pictures_most >> 20, pictures_limit >> 20,
			Performance.get_monitor(Performance.RENDER_TEXTURE_MEM_USED) / 1048576.0, Performance.get_monitor(Performance.RENDER_VIDEO_MEM_USED) / 1048576.0])
		if pictures_log:
			var kinds := {}
			for key in picture_bytes:
				var kind := "page" if String(key).begins_with("page:") else "scene" if scene_pictures.has(key) else "chart" if world_charts.has(key) else "other"
				kinds[kind] = int(kinds.get(kind, 0)) + int(picture_bytes[key])
				kinds[kind + "_n"] = int(kinds.get(kind + "_n", 0)) + 1
			print("xeno: kinds ", kinds)
	_follow_pictures(info)
	_trim_pictures()
	var started := Time.get_ticks_usec()
	# A battle is drawn as the PS1 draws it: unlit, in its frame's drawing order (the bridge says so, info.unlit).
	var unlit: bool = info.get("unlit", false)
	sun.visible = lit and not unlit
	environment.ssao_enabled = lit and not unlit
	var surfaces := core.fill_world(world_mesh)
	_log_hd(0, 0, 0)
	if hd_sync:
		# The pack's own pictures this frame asked for, loaded now; the frame built again with them.
		var loaded_before := hd_sync_loaded
		var sync_started := Time.get_ticks_usec()
		if _load_pictures_now():
			surfaces = core.fill_world(world_mesh)
			_log_hd(1, hd_sync_loaded - loaded_before, Time.get_ticks_usec() - sync_started)
	info = core.info()
	if info.map_loads != page_loads:
		# A new scene: its pages are other textures under the same keys (the bridge forgot them as ready itself).
		page_loads = info.map_loads
		prefetch_queue = prefetch_queue.filter(func(key): return not String(key).begins_with("page:"))
		for key in textures.keys():
			if String(key).begins_with("page:"):
				textures.erase(key)
				_uncount_picture(key)
		var dropped := {}
		# What this frame draws is kept (10.12.2026): the world was built above with the bridge's pictures ready, so a
		# picture last drawn scenes ago and drawn again now (Fei standing, map 49) was dropped under it, and its material
		# made without a texture stayed a grey box.
		for surface in surfaces:
			_touch_scene_picture(String(surface[1]))
		# A figure any picture of which was drawn lately keeps all of them (figure_group).
		var live := {}
		for key in scene_pictures.keys():
			if figure_group.has(key) and page_loads - int(scene_pictures[key]) <= scene_pictures_kept:
				live[figure_group[key]] = true
		for key in scene_pictures.keys():
			if page_loads - int(scene_pictures[key]) > scene_pictures_kept:
				if figure_group.has(key):
					if live.has(figure_group[key]):
						continue
					figures_asked.erase(figure_group[key])
				dropped[key] = true
				scene_pictures.erase(key)
				textures.erase(key)
				_uncount_picture(key)
				core.forget_texture(key)
		if not dropped.is_empty():
			print("xeno: %d scene pictures dropped (not drawn for %d scenes), %d kept" % [dropped.size(), scene_pictures_kept, scene_pictures.size()])
		for key in materials.keys():
			if String(key).contains("page:") or dropped.has(String(key).get_slice("|", 2)):
				materials.erase(key)
	for surface in surfaces.size():
		# The game's own picture (the field's panorama) is drawn as the battle's scene is: unlit, in its order (behind all).
		var flat: bool = unlit or surfaces[surface][3]
		world_mesh.surface_set_material(surface, _material("battle" if flat else "world", surfaces[surface][0], surfaces[surface][1], 0, surfaces[surface][2]))
	if not world_charts.is_empty():
		_drop_world_charts()
	_show_wave(core.screen_wave())
	var runs := core.fill_flat(flat_meshes)
	if hd_sync and _load_pictures_now():
		runs = core.fill_flat(flat_meshes)
	info = core.info()
	if info.screen_size != screen_size:
		screen_size = info.screen_size
		for key in materials.keys():
			if String(key).begins_with("flat|"):
				materials[key].set_shader_parameter("screen", Vector2(screen_size))
	_show_flat(runs)
	# Each VRAM the surfaces sample, sent again only when it has changed.
	for source in VRAM_SOURCES:
		var stamp: int = core.vram_stamp(source)
		if stamp != 0 and stamp != vram_stamps[source]:
			vram_stamps[source] = stamp
			vram_textures[source].update(Image.create_from_data(1024, core.vram_rows(), false, Image.FORMAT_RG8, core.vram_of(source)))
	var spent := Time.get_ticks_usec() - started
	if spent > 30000:
		print("xeno: frame %d built in %d ms" % [frames_run, spent / 1000])
	# The camera's height is the screen's lines the scene is projected for: the field's and the battle's 224, the world map's 216.
	camera.fov = rad_to_deg(2.0 * atan(float(info.get("scene_lines", 224)) * 0.5 / float(info.projection_distance)))
	environment.background_color = info.background if clear_override.r < 0.0 else clear_override
	if lit:
		var view := core.view_transform()
		var travels := (view.basis * SUN_TRAVELS).normalized()
		var up := (view.basis * Vector3(0, 0, 1)).normalized()
		# A frame without a view (a map change's, a movie's: its matrix is zero) leaves the sun where it was.
		if not travels.is_zero_approx() and not up.is_zero_approx() and not travels.cross(up).is_zero_approx():
			sun.basis = Basis.looking_at(travels, up)


## The field's screen wave as Weltall's renderer draws it (Rendering/FieldSceneRendering.cpp, the wave pass): the scene
## drawn so far drawn again through the wave's wide grid, each cell's corners where the wave puts them showing the screen
## where the cell lies unwaved. Toward the window's left and right edges the sway eases off over two cells, so the grid
## meets them (Weltall's Eased); the cells tile the window, so nothing is cleared first.
func _show_wave(cells: PackedFloat32Array) -> void:
	wave_mesh.clear_surfaces()
	wave_node.visible = not cells.is_empty()
	if cells.is_empty():
		return
	var vertices := PackedVector2Array()
	var shown := PackedVector2Array()
	for cell in cells.size() / 16:
		for corner in [0, 1, 2, 1, 3, 2]:
			var at: int = cell * 16 + corner * 4
			vertices.append(Vector2(cells[at], cells[at + 1]))
			shown.append(Vector2(cells[at + 2], cells[at + 3]))
	var arrays := []
	arrays.resize(Mesh.ARRAY_MAX)
	arrays[Mesh.ARRAY_VERTEX] = vertices
	arrays[Mesh.ARRAY_TEX_UV] = shown
	wave_mesh.add_surface_from_arrays(Mesh.PRIMITIVE_TRIANGLES, arrays, [], {}, Mesh.ARRAY_FLAG_USE_2D_VERTICES)


func _wave_shader() -> Shader:
	var shader := Shader.new()
	shader.code = """shader_type canvas_item;
render_mode unshaded, blend_disabled;
uniform sampler2D screen_tex : hint_screen_texture, filter_linear;
// The 320 x 224 screen the corners are in pixels of.
uniform vec2 screen = vec2(320.0, 224.0);
varying vec2 shown_uv;

void vertex() {
	// The window in canvas pixels, the screen scaled to its height and centred (as the 2D layer places it).
	vec2 size = 2.0 / abs(vec2(SCREEN_MATRIX[0][0], SCREEN_MATRIX[1][1]));
	float scale = size.y / screen.y;
	vec2 shown = UV;
	float half_visible = size.x / scale * 0.5;
	float eased = clamp(min(shown.x - (screen.x * 0.5 - half_visible), (screen.x * 0.5 + half_visible) - shown.x) / 32.0, 0.0, 1.0);
	vec2 at = shown + (VERTEX - shown) * eased;
	VERTEX = vec2(size.x * 0.5 + (at.x - screen.x * 0.5) * scale, at.y * scale);
	shown_uv = vec2(size.x * 0.5 + (shown.x - screen.x * 0.5) * scale, shown.y * scale) / size;
}

void fragment() {
	COLOR = vec4(texture(screen_tex, shown_uv).rgb, 1.0);
}
"""
	return shader


## The pictures the core's frame shows beside VRAM and the pack: the movie's picture on screen, and the field's picture
## of the screen, which is the frame the window showed last when the field took it (FieldView.cpp, TakePicture).
func _follow_pictures(info: Dictionary) -> void:
	var taken: int = info.get("cover_taken", 0)
	if taken != cover_taken:
		cover_taken = taken
		if taken > 0:
			var shown := get_viewport().get_texture().get_image()
			if shown != null:
				var whole := core.take_screen_picture(shown, taken)
				_set_texture("cover:", whole)
				_keep_screen(taken, whole)
	var picture: int = info.get("movie_picture", 0)
	if picture != movie_shown:
		movie_shown = picture
		var movie := core.movie_image()
		if movie != null:
			_set_texture("movie:", movie)
	# The undub's subtitle line, its own layer over the movie (the bridge keeps it out of movie_image): fetched only as
	# it changes, none (0) as the movie ends or a state is loaded.
	var line: int = info.get("movie_subtitle", 0)
	if line != movie_subtitle_shown:
		movie_subtitle_shown = line
		if line != 0:
			var subtitle := core.movie_subtitle_image()
			if subtitle != null:
				_set_texture("movie_subtitle:", subtitle)
			else:
				movie_subtitle_shown = 0
	_follow_movie(info)
	_follow_disc(info)


## The window's last pictures of the screen, each under its own key: a map may draw the screen the field copied into VRAM
## (map 155's frozen room, 24.12.2026) after a newer one was taken for a fade. As many as the bridge counts on
## (xeno_session.cpp, ScreensKept).
const SCREENS_KEPT := 3
var screens_kept: Array[String] = []
func _keep_screen(taken: int, image: Image) -> void:
	var key := "screen:%d:" % taken
	screens_kept.erase(key)
	screens_kept.append(key)
	_set_texture(key, image)
	while screens_kept.size() > SCREENS_KEPT:
		_drop_picture(screens_kept.pop_front())


func _drop_picture(key: String) -> void:
	textures.erase(key)
	for material_key in materials.keys():
		if String(material_key).contains(key):
			materials.erase(material_key)


## The game asks for a disc the bridge has not found (the story's "INSERT DISC 2", a save of the other disc): a line over
## the game says which image to put where, until the bridge finds it there (it looks every second, the player need not
## confirm first); then a note that the game goes on once the player confirms.
func _follow_disc(info: Dictionary) -> void:
	var wanted: int = info.get("disc_wanted", 0)
	if wanted == disc_noted:
		return
	if wanted == 0:
		disc_note.visible = false
		# Found, or no longer asked for (another game loaded).
		if int(info.get("discs_held", 0)) & (1 << (disc_noted - 1)):
			print("xeno: disc %d found" % disc_noted)
			_show_note(_t("Диск %d найден — нажмите «подтвердить» (X), и игра пойдёт дальше") % disc_noted)
	else:
		var folder: String = String(info.get("disc_wanted_folder", "")).replace("/", "\\")
		disc_note_of = [wanted, info.get("disc_wanted_kind", "") == "rus", folder]
		_say_disc_wanted()
		print("xeno: disc %d wanted in %s" % [wanted, folder])
		disc_note.visible = notes_shown
	disc_noted = wanted


## The line of the disc wanted (disc_note_of: its number, whether the translation's, the folder) in the shell's language.
func _say_disc_wanted() -> void:
	if disc_note_of.is_empty():
		return
	var release := _t("русского перевода") if disc_note_of[1] else "(USA)"
	disc_note.text = _t("Нужен диск %d %s: положите его образ (BIN+CUE или CHD, имя любое) в папку\n%s — игра найдёт его сама") % [disc_note_of[0], release, disc_note_of[2]]


## The movie showing replaced by its video when movies/<source>/<NN>.ogv is there (MOVIES says how it is named and timed):
## the video's frame follows the core's movie frame (info.movie_shown_frame), so the core keeps deciding when the movie
## starts, ends, pauses (the cheat panel, a stall) or is skipped, and its sound is the game's. The video plays on by
## itself between pictures; where it runs ahead of the movie by more than MOVIE_TOLERANCE it waits, where it falls behind
## by more it plays faster until it is back (_sync_movie).
func _follow_movie(info: Dictionary) -> void:
	var number: int = info.get("movie_number", -1)
	var source: String = info.get("movie_source", "")
	var key := "" if number < 0 or source.is_empty() else "%s/%02d" % [source, number]
	if key != movie_target:
		_stop_movie_video()
		movie_target = key
		if not key.is_empty():
			_start_movie_video(key)
	if not movie_replaced:
		return
	var frame: int = info.get("movie_shown_frame", 0)
	if frame != movie_frame_seen:
		movie_frame_seen = frame
		movie_frame_at = Time.get_ticks_usec()
	_sync_movie(false)


## The replacement video held to the movie frame last shown (_follow_movie), every rendered frame of live play; stopped
## outright while the game stands (the cheat panel).
func _sync_movie(standing: bool) -> void:
	if not movie_replaced or movie_video == null:
		return
	if standing:
		movie_video.paused = true
		return
	if movie_frame_seen <= 0:
		# No picture of the movie yet: the video waits at its start.
		movie_video.paused = true
		return
	var now := Time.get_ticks_usec()
	# The movie's time: its frame's, plus the time that frame has shown (at most its 1/15 s).
	var movie_time := (movie_frame_seen - 1) / 15.0 + minf((now - movie_frame_at) / 1e6, 1.0 / 15.0)
	var target := movie_offset + movie_rate * movie_time
	var drift := movie_video.stream_position - target
	movie_drift_worst = maxf(movie_drift_worst, absf(drift))
	movie_drift_sum += absf(drift)
	movie_drift_count += 1
	movie_video.speed_scale = 1.0
	if drift > MOVIE_TOLERANCE:
		# Ahead (the game stood, or the video jumped after a stall): it waits for the movie.
		movie_video.paused = true
	elif drift < -MOVIE_SEEK_BEHIND:
		# Far behind (a movie entered past its start): a seek, which Godot's Theora player does slowly (100-200 ms on
		# this movie) and from the nearest key frame on (the encoding puts one every second): it is the exception.
		movie_video.stream_position = target
		movie_video.paused = false
		movie_seeks += 1
		print("xeno: movie %s: video sought to %.3f s (it was %.3f s behind)" % [movie_key, target, -drift])
	elif drift < -MOVIE_TOLERANCE:
		# Behind: it catches up by playing faster (decoding every frame, so its picture stays whole), at most 4 times.
		movie_video.speed_scale = clampf(1.0 - drift * 4.0, 1.0, 4.0)
		movie_video.paused = false
		movie_catch_ups += 1
	else:
		movie_video.paused = false


func _start_movie_video(key: String) -> void:
	var path := movies_folder.path_join(key + ".ogv")
	movie_offset = 0.0
	movie_rate = 1.0
	# The sidecar <NN>.txt: the video's timing, and "video=<file>" (from the sidecar's folder) where this movie plays
	# another movie's video (a translation's disc showing the video made for the original's same movie).
	var sidecar := FileAccess.get_file_as_string(path.get_basename() + ".txt")
	for line in sidecar.split("\n", false):
		var pair := line.strip_edges().split("=", true, 1)
		if pair.size() == 2 and pair[0] == "offset":
			movie_offset = float(pair[1])
		elif pair.size() == 2 and pair[0] == "rate":
			movie_rate = float(pair[1])
		elif pair.size() == 2 and pair[0] == "video" and not FileAccess.file_exists(path):
			path = path.get_base_dir().path_join(pair[1].strip_edges()).simplify_path()
	if not FileAccess.file_exists(path):
		print("xeno: movie %s: no replacement (%s), the game's picture" % [key, path])
		return
	var stream := VideoStreamTheora.new()
	stream.file = path
	if movie_video == null:
		movie_video = VideoStreamPlayer.new()
		# Drawn by the 2D layer in the movie picture's place (_show_flat), not by itself: transparent, out of the way.
		movie_video.modulate = Color(1, 1, 1, 0)
		movie_video.size = Vector2(2, 2)
		movie_video.volume_db = -80.0
		add_child(movie_video)
	movie_video.stream = stream
	movie_video.play()
	movie_key = key
	movie_replaced = true
	movie_frame_seen = 0
	movie_drift_worst = 0.0
	movie_drift_sum = 0.0
	movie_drift_count = 0
	movie_seeks = 0
	movie_catch_ups = 0
	textures["movie_video:"] = movie_video.get_video_texture()
	for material_key in materials.keys():
		if String(material_key).contains("movie_video:"):
			materials.erase(material_key)
	print("xeno: movie %s: replaced by %s (offset %.4f s, rate %.6f)" % [key, path, movie_offset, movie_rate])


func _stop_movie_video() -> void:
	if movie_replaced and movie_video != null:
		print("xeno: movie %s: video stopped at %.3f s (movie frame %d); drift |video - movie| mean %.1f ms, worst %.1f ms over %d checks; catching up %d checks, seeks %d" % [movie_key,
			movie_video.stream_position, movie_frame_seen, 1000.0 * movie_drift_sum / maxi(movie_drift_count, 1), 1000.0 * movie_drift_worst, movie_drift_count, movie_catch_ups, movie_seeks])
		movie_video.stop()
	textures.erase("movie_video:")
	movie_key = ""
	movie_replaced = false


## A texture the display makes itself, updated in place while its size holds.
func _set_texture(key: String, image: Image) -> void:
	if image == null:
		return
	var texture: ImageTexture = textures.get(key)
	if texture != null and texture.get_size() == Vector2(image.get_size()) and texture.get_format() == image.get_format():
		texture.update(image)
		return
	textures[key] = ImageTexture.create_from_image(image)
	for material_key in materials.keys():
		if String(material_key).contains(key):
			materials.erase(material_key)


## F2 the light, F3 the texture pack, F11 full screen: the looks compared in play. F1 the cheat panel, F4 the battle won.
func _unhandled_key_input(event: InputEvent) -> void:
	if not event.is_pressed() or event.is_echo():
		return
	var key := (event as InputEventKey).physical_keycode
	if key == KEY_F1 or (cheat_open and key == KEY_ESCAPE):
		_toggle_cheat_panel()
		get_viewport().set_input_as_handled()
		return
	if cheat_open and key != KEY_F11:
		# While the panel is open the game stands: F4, F5, F9 wait for it to close.
		return
	if review and key == KEY_SPACE:
		# The battle review: this battle won, the next record's one follows (the results taken on by Cross taps).
		var next: String = core.cheat("tour_next")
		_show_note(_t("Следующий бой…") if next.is_empty() else _t("Пробел: ") + next)
		return
	match key:
		KEY_F4:
			var error := _cheat("win")
			_show_note(_t("Бой выигран (F4)") if error.is_empty() else _t("Победа (F4) сейчас недоступна: ") + _cheat_why(error))
		KEY_F2:
			lit = not lit
			_apply_options()
		KEY_F3:
			_next_hd()
		KEY_F5:
			_save_state()
		KEY_F6:
			_frame_report()
		KEY_F7:
			_next_dark()
		KEY_F8:
			_next_flash()
		KEY_F9:
			_load_latest_state()
		KEY_F11:
			var full := DisplayServer.window_get_mode() == DisplayServer.WINDOW_MODE_FULLSCREEN
			DisplayServer.window_set_mode(DisplayServer.WINDOW_MODE_WINDOWED if full else DisplayServer.WINDOW_MODE_FULLSCREEN)


## F5: the game now as a save state in the states folder (only where the player has control, as the core allows).
func _save_state() -> void:
	DirAccess.make_dir_recursive_absolute(states_folder)
	# Named by the time, to the millisecond: the newest sorts last.
	var stamp := Time.get_datetime_string_from_system().replace(":", "-") + "-%03d" % (Time.get_ticks_msec() % 1000)
	var path := states_folder.path_join(stamp + ".state")
	var error := core.save_state(path)
	print("xeno: F5 ", path if error.is_empty() else error, " ", core.info())
	if error.is_empty():
		_show_note(_t("Сохранено: ") + path.get_file())
	elif error.begins_with("not now"):
		_show_note(_t("Не сохранено: сейчас нельзя (только когда герой в вашей власти)"))
	else:
		_show_note(_t("Не сохранено: ") + error)


## F9: the newest save state in the states folder loaded over the game running, at any moment. The bridge starts the
## sound and the console afresh and forgets what it worked out from the old game (FSession::LoadState); here the
## display forgets its own: the VRAM uploads, the movie's and the screen's pictures, the vertical blanks due, the sound
## already queued for the device. The pages of the new scene load as a map change loads them (map_loads changes).
func _load_latest_state() -> void:
	var newest := ""
	var newest_time := -1
	var dir := DirAccess.open(states_folder)
	if dir != null:
		for name in dir.get_files():
			if not name.ends_with(".state"):
				continue
			var path := states_folder.path_join(name)
			var time := FileAccess.get_modified_time(path)
			if time > newest_time or (time == newest_time and path > newest):
				newest_time = time
				newest = path
	if newest.is_empty():
		_show_note(_t("Не загружено: в %s нет сохранений (F5)") % states_folder)
		return
	_load_state_file(newest)


## A save state file loaded over the game running, as F9 loads the newest (the script's @state=<file>, the story shots).
func _load_state_file(newest: String) -> void:
	var load_started := Time.get_ticks_usec()
	var error := core.load_state(newest)
	var load_usec := Time.get_ticks_usec() - load_started
	print("xeno: F9 ", newest, " '", error, "' in %.1f ms " % (load_usec / 1000.0), core.info())
	if error in ["not a state", "a state of another version", "a damaged state", "a state of another disc"]:
		# The file was refused before anything was replaced: the game runs on as it was.
		_show_note(_t("Не загружено: ") + newest.get_file() + ": " + error)
		return
	# Otherwise the console was powered on afresh: with the state, or (it could not be entered) from the start.
	_forget_game()
	if not is_processing():
		# The game had stopped on a core error: the one loaded (or the console powered on afresh) runs.
		set_process(true)
		if want_sound and sound_player != null and sound_playback == null:
			sound_player.play()
			sound_playback = sound_player.get_stream_playback()
			sound_room = sound_playback.get_frames_available()
	if error.is_empty():
		_show_note(_t("Загружено: ") + newest.get_file())
	else:
		_show_note(_t("Не загружено: ") + newest.get_file() + ": " + error)
	_refresh()


## What the display drew from the game before a state was loaded: forgotten, so nothing of it shows or sounds again.
func _forget_game() -> void:
	win_pending = -1
	_stop_movie_video()
	movie_target = ""
	for source in VRAM_SOURCES:
		vram_stamps[source] = -1
	cover_taken = 0
	movie_shown = -1
	movie_subtitle_shown = 0
	while not screens_kept.is_empty():
		_drop_picture(screens_kept.pop_back())
	for key in ["movie:", "movie_subtitle:", "cover:"]:
		textures.erase(key)
		for material_key in materials.keys():
			if String(material_key).contains(key):
				materials.erase(material_key)
	vblanks_due = 0
	if sound_playback != null:
		# The old game's sound still queued for the device is dropped (a playing generator's ring cannot be cleared: the
		# playback starts anew, empty); the new game's fills the lead again.
		skips_before += sound_playback.get_skips()
		sound_player.stop()
		sound_player.play()
		sound_playback = sound_player.get_stream_playback()
		sound_room = sound_playback.get_frames_available()
		_feed_sound()


## A short note of the shell's (F5, F9) over the picture for a few seconds.
func _show_note(text: String) -> void:
	print("xeno: note ", text)
	if not notes_shown:
		return
	note.text = text
	# Wrapped to the window's width (a long line, the old pack's, ran off a small window's edge).
	note.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	note.size = Vector2(get_viewport().get_visible_rect().size.x - 32.0, 0.0)
	note.visible = true
	note_until = Time.get_ticks_msec() + 3000


## F6: a report of the frame shown, for a defect seen anywhere (a cutscene without control too) to be looked into without
## playing there again. A folder <reports>/<date-time to the ms>/:
## - shot.png: the window as the player sees it now (the frame rendered last; pictures still loading are not waited for,
##   frame.txt says how many);
## - shot_plain.png: the same frame without the pack and the light (F3, F2), both then set back as they were;
## - frame.txt: the time, the build, the disc, the settings, core.info(), the open message windows, the party; then the
##   bridge's text of the frame (core.frame_report: what is drawn not from the pack, every primitive);
## - state.state: the game now where F5 could save it, else the newest state the bridge took (core.set_rolling_state);
## - inputs.txt: the script that plays the way from that state to this frame (script_file=<it>: @state=, then each frame's
##   buttons).
## The game takes no step meanwhile (as under the cheat panel: no frames, no time let through, the sound paused).
func _frame_report() -> void:
	if reporting or failed_to_start:
		return
	reporting = true
	var started := Time.get_ticks_usec()
	var sound_was_paused := sound_player == null or sound_player.stream_paused
	if not sound_was_paused:
		sound_player.stream_paused = true
	var before: Dictionary = core.info()
	var frames_before := frames_run
	var stamp := Time.get_datetime_string_from_system().replace(":", "-") + "-%03d" % (Time.get_ticks_msec() % 1000)
	var folder := reports_folder.path_join(stamp)
	DirAccess.make_dir_recursive_absolute(folder)
	# The shell's own lines (a note such as the last report's "Отчёт о кадре: ...", the disc's line) are not the game's:
	# hidden for both shots and drawn again without them (the game stands meanwhile: same frame), shown again after.
	var shell_shown := shell_layer.visible and (note.visible or disc_note.visible)
	if shell_shown:
		shell_layer.visible = false
		await RenderingServer.frame_post_draw
		await RenderingServer.frame_post_draw
	# The window as shown: the frame rendered last, as it is (its pictures still loading too).
	var shot := get_viewport().get_texture().get_image()
	var still_loading := loading.size()
	var shot_usec := Time.get_ticks_usec() - started
	# The bridge builds the frame again (no step) into text; then the state to go back to.
	var text_started := Time.get_ticks_usec()
	var frame_text := core.frame_report()
	var text_usec := Time.get_ticks_usec() - text_started
	var state_started := Time.get_ticks_usec()
	var state_path := folder.path_join("state.state")
	var state: Dictionary = core.write_report_state(state_path)
	var state_usec := Time.get_ticks_usec() - state_started
	# The pictures are encoded on workers (a PNG of the window takes ~0.3 s), waited for before quitting.
	var shot_file := folder.path_join("shot.png")
	live_shot_tasks.append(WorkerThreadPool.add_task(func() -> void: shot.save_png(shot_file), false, "xeno report shot"))
	# The same frame without the pack and the light: switched off as F3 and F2 do, drawn, the window taken, set back.
	var plain_started := Time.get_ticks_usec()
	var hd_was := hd
	var lit_was := lit
	var dark_was := dark_level
	var plain := shot
	if hd or lit or dark_level > 0:
		# The game's own picture: F7's brightening off too.
		hd = false
		lit = false
		dark_level = 0
		_apply_dark()
		_apply_options()
		await RenderingServer.frame_post_draw
		await RenderingServer.frame_post_draw
		plain = get_viewport().get_texture().get_image()
		hd = hd_was
		lit = lit_was
		dark_level = dark_was
		_apply_dark()
		_apply_options()
	var plain_file := folder.path_join("shot_plain.png")
	live_shot_tasks.append(WorkerThreadPool.add_task(func() -> void: plain.save_png(plain_file), false, "xeno report plain shot"))
	var plain_usec := Time.get_ticks_usec() - plain_started
	if shell_shown:
		shell_layer.visible = true
	var after: Dictionary = core.info()
	# The game must not have moved: the same frames run, tick, place and pictures of its frame.
	var unchanged := frames_run == frames_before
	for key in ["program", "map", "tick", "leader_position", "leader_frame", "battle_step", "hud_hash", "menu_number", "movie_frame", "story"]:
		unchanged = unchanged and str(before.get(key)) == str(after.get(key))
	var inputs: PackedInt32Array = state.get("inputs", PackedInt32Array())
	var runs := _script_of(inputs)
	var source: String = state.get("source", "")
	var replay := ""
	if not source.is_empty():
		replay = "@state=" + _under_root(state_path) + ("," + runs if not runs.is_empty() else "")
		var inputs_file := FileAccess.open(folder.path_join("inputs.txt"), FileAccess.WRITE)
		inputs_file.store_string(replay + "\n")
		inputs_file.close()
	var lines := PackedStringArray()
	lines.append("Xenogears frame report %s" % stamp)
	lines.append("time: %s (game frames run in this session %d, live seconds %.3f)" % [Time.get_datetime_string_from_system(), frames_run, (Time.get_ticks_usec() - live_started) / 1e6 if live_started > 0 else 0.0])
	lines.append("build: %s" % _build_commit())
	lines.append("text: %s, disc: %s" % [core.language(), disc_played])
	# The disc in the drive (the second once the story or a save of it took it) and one the game waits on, if any.
	lines.append("drive: disc %d (%s, %s)%s" % [int(before.get("drive_disc", 0)), before.get("drive_disc_id", ""), String(before.get("drive_disc_file", "")).replace("/", "\\"),
		"; waiting on disc %d, not found in %s" % [int(before.get("disc_wanted", 0)), before.get("disc_wanted_folder", "")] if int(before.get("disc_wanted", 0)) > 0 else ""])
	lines.append("settings: hd %s, sprites from the pack %s (F3 %s; pack %s, %d pictures, by content %s), light %s, dark places brightened %d (%s, F7), battle flashes %d (%s, F8), turbo %d (Tab adds x%d), hd_sync %s, palette hold %s, shell language %s (from %s)" % [hd, hd_sprites, HD_NAMES[_hd_level()], pack_path, core.pack_pictures(), alias_found if alias_on else "off", lit,
		dark_level, DARK_NAMES[dark_level], flash_level, FLASH_NAMES[flash_level], turbo_rate, TURBO_KEY_RATE, hd_sync, "on" if core.palette_hold() else "off (palhold=0)", ui_lang, ui_from])
	lines.append("view: %s" % _view_line())
	lines.append("controls: %s" % _controls_line())
	lines.append("shot.png: the window as shown, %d x %d; pictures still loading %d, primitives drawn from VRAM while their picture loads %d (info.waiting)" % [shot.get_width(), shot.get_height(), still_loading, int(before.get("waiting", 0))])
	lines.append("shot_plain.png: %s" % ("the same frame with the pack, the light and the brightening of dark places off (F3, F2, F7), set back after" if hd_was or lit_was or dark_was > 0 else "the pack and the light were off already: the same picture"))
	if source.is_empty():
		lines.append("state.state: none written: %s" % state.get("error", ""))
	elif source == "now":
		lines.append("state.state: the game at this frame (the player has control: as F5 saves it); inputs.txt: the state alone")
	else:
		lines.append("state.state: the newest state taken before this frame (%s; now: %s); since it %d game frames, %d vertical blanks (%.2f s of game time), %.2f s of real time; frames the turbo ran %d, cheats asked for %d" % [source, state.get("error", ""), inputs.size(), int(state.get("vblanks", 0)), int(state.get("vblanks", 0)) * core.vblank_seconds(), float(state.get("seconds", 0.0)), int(state.get("turbo_frames", 0)), int(state.get("cheats", 0))])
		lines.append("inputs.txt: the way from it, as script= reads it: Godot --path game -- lang=%s \"script_file=%s\" (add ,@report or a shot= to look at the end); a state loads as the field comes back from a battle (its map entered again), so the replay may not land on the same frame" % [core.language(), _under_root(folder.path_join("inputs.txt"))])
	lines.append("the game during the report: %s (frames run %d -> %d; tick %s -> %s)" % ["unchanged" if unchanged else "CHANGED", frames_before, frames_run, before.get("tick"), after.get("tick")])
	lines.append("report took: shot %.1f ms, text %.1f ms, state %.1f ms, plain shot %.1f ms (the PNGs encoded on workers after); all %.1f ms" % [shot_usec / 1000.0, text_usec / 1000.0, state_usec / 1000.0, plain_usec / 1000.0, (Time.get_ticks_usec() - started) / 1000.0])
	lines.append("rolling state: %s" % core.rolling_stats())
	lines.append("")
	lines.append("== core.info()")
	var keys := before.keys()
	keys.sort()
	for key in keys:
		lines.append("%s: %s" % [key, before[key]])
	lines.append("")
	lines.append("== Message windows open (frontmost first)")
	for message in core.open_messages():
		lines.append("map %d index %d lines %d portrait %s codes %s" % [message.map, message.index, message.lines, message.portrait, PackedByteArray(message.codes).hex_encode()])
	lines.append("")
	lines.append("== The party")
	var party: Dictionary = core.cheat_state()
	lines.append("program %s, gold %s, random battles off %s, can edit %s, in battle %s" % [party.get("program"), party.get("gold"), party.get("encounters_off"), party.get("can_edit"), party.get("in_battle")])
	for hero in party.get("party", []):
		lines.append("%s (character %s): level %s, HP %s/%s, EP %s/%s, gear %s HP %s/%s, deathblows %s/%s" % [hero.name, hero.id, hero.level, hero.hp, hero.max_hp, hero.ep, hero.max_ep, hero.gear_name, hero.gear_hp, hero.gear_max_hp, hero.deathblows_learned, hero.deathblows_total])
	lines.append("")
	var file := FileAccess.open(folder.path_join("frame.txt"), FileAccess.WRITE)
	file.store_string("\n".join(lines) + "\n" + frame_text)
	file.close()
	if not sound_was_paused and sound_player != null:
		sound_player.stream_paused = false
	last_process = Time.get_ticks_usec()
	reporting = false
	print("xeno: F6 %s in %.1f ms (shot %.1f, text %.1f, state %.1f, plain %.1f): state %s, %d frames since it, game %s, still loading %d; %s" % [folder, (Time.get_ticks_usec() - started) / 1000.0, shot_usec / 1000.0, text_usec / 1000.0, state_usec / 1000.0, plain_usec / 1000.0, source if not source.is_empty() else "none (" + String(state.get("error", "")) + ")", inputs.size(), "unchanged" if unchanged else "CHANGED", still_loading, core.info()])
	_show_note(_t("Отчёт о кадре: ") + folder)


## Each frame's buttons as script= reads them: runs of the same buttons, "<frames>:<button>+<button>" or "<frames>:none";
## buttons tapped every other frame (pressed, let go, ...) as "<frames>:<buttons>~", which presses them on the run's
## first frame and every other one after it (_play_script).
func _script_of(inputs: PackedInt32Array) -> String:
	var runs := PackedStringArray()
	var at := 0
	while at < inputs.size():
		var pressed := inputs[at]
		var taps := 0
		while pressed != 0 and at + 2 * taps + 1 < inputs.size() and inputs[at + 2 * taps] == pressed and inputs[at + 2 * taps + 1] == 0:
			taps += 1
		var count := 1
		if taps >= 2:
			count = 2 * taps
		else:
			while at + count < inputs.size() and inputs[at + count] == pressed:
				count += 1
		var names := PackedStringArray()
		for name in PAD:
			if pressed & (1 << PAD[name]):
				names.append(name)
		runs.append("%d:%s%s" % [count, "+".join(names) if not names.is_empty() else "none", "~" if taps >= 2 else ""])
		at += count
	return ",".join(runs)


## A path under the root as the command line gives it (relative), else as it is.
func _under_root(path: String) -> String:
	var base := (root_folder if not root_folder.is_empty() else ProjectSettings.globalize_path("res://").path_join("..")).simplify_path()
	path = path.simplify_path()
	if path.begins_with(base + "/"):
		return path.substr(base.length() + 1)
	return path


## The commit the development tree is at (its .git, read as it lies), or why not known (the mod folder has none).
func _build_commit() -> String:
	var git := _from_root(".git")
	var head := FileAccess.get_file_as_string(git.path_join("HEAD")).strip_edges()
	if head.is_empty():
		return "not known (no .git under the root)"
	if not head.begins_with("ref: "):
		return head
	var ref := head.substr(5)
	var commit := FileAccess.get_file_as_string(git.path_join(ref)).strip_edges()
	if commit.is_empty():
		# A packed ref: its line in packed-refs.
		for line in FileAccess.get_file_as_string(git.path_join("packed-refs")).split("\n"):
			if line.ends_with(" " + ref):
				commit = line.get_slice(" ", 0)
	return "%s %s (the development tree's commit)" % [ref.get_file(), commit if not commit.is_empty() else "?"]


## A path given on the command line: as it is when absolute, else under the root (root=, by default the xeno_port folder).
func _from_root(path: String) -> String:
	path = path.replace("\\", "/")
	if path.is_absolute_path():
		return path
	var base := root_folder if not root_folder.is_empty() else ProjectSettings.globalize_path("res://").path_join("..")
	return base.path_join(path).simplify_path()


## The game could not start (no disc, an image the core refuses): said in the window, in plain words, until the player
## closes it (the process then ends with code 2, which the mod's batch knows as "said already"). Unattended runs (a
## script, a shot, quit_after) end at once with code 1, as before.
func _fail_in_window(text: String) -> void:
	push_error("xeno: " + text)
	set_process(false)
	if unattended:
		get_tree().quit(1)
		return
	get_tree().auto_accept_quit = false
	var layer := CanvasLayer.new()
	layer.layer = 100
	add_child(layer)
	var back := ColorRect.new()
	back.color = Color(0.05, 0.05, 0.08)
	back.set_anchors_preset(Control.PRESET_FULL_RECT)
	layer.add_child(back)
	var label := Label.new()
	label.text = text + _t("\n\n(Закройте это окно.)")
	label.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	label.set_anchors_preset(Control.PRESET_FULL_RECT)
	label.offset_left = 48
	label.offset_top = 48
	label.offset_right = -48
	label.offset_bottom = -48
	label.add_theme_font_size_override("font_size", 24)
	layer.add_child(label)
	_set_title(_t("Xenogears (Godot): игра не запустилась"))
	failed_to_start = true


func _notification(what: int) -> void:
	if what == NOTIFICATION_WM_CLOSE_REQUEST and failed_to_start:
		get_tree().quit(2)
	elif what == NOTIFICATION_APPLICATION_FOCUS_OUT:
		# The right button's release goes to another window: the drag ends here.
		view_dragging = false


## The pack as one zip, read in place (no 385,000 files to unpack): pack=<file>.zip, or <pack>.zip beside where the folder
## goes (pack.zip next to Play.cmd), or the published XenogearsHD_pack.zip there as it was downloaded. Stored, not compressed,
## as that file is (tools/make_pack_zip.py makes one). "" when there is none, or when the pack folder has files: the pack
## unpacked comes first (and the pictures one edits there as .png beside the pack's own), whatever zip lies beside it.
func _pack_zip() -> String:
	if pack_path.to_lower().ends_with(".zip"):
		return pack_path if FileAccess.file_exists(pack_path) else ""
	if _has_files(pack_path):
		return ""
	# The zip inside the pack folder (1.9: the one pack zip put into pack\ as it is).
	var inside := pack_path.path_join(PACK_ZIP_PUBLISHED)
	if FileAccess.file_exists(inside):
		return inside
	var zipped := pack_path + ".zip"
	if FileAccess.file_exists(zipped):
		return zipped
	var published := pack_path.get_base_dir().path_join(PACK_ZIP_PUBLISHED)
	return published if FileAccess.file_exists(published) else ""


## Whether a folder holds a file (the first entry that is not a folder is enough: the pack's has 385,000); a zip in it
## does not count (the pack zip put into the pack folder).
func _has_files(folder: String) -> bool:
	var dir := DirAccess.open(folder)
	if dir == null:
		return false
	dir.list_dir_begin()
	var name := dir.get_next()
	while not name.is_empty():
		if not dir.current_is_dir() and not name.to_lower().ends_with(".zip"):
			dir.list_dir_end()
			return true
		name = dir.get_next()
	dir.list_dir_end()
	return false


## The release's frames fix (FRAMES_FIX) over the whole frames the bridge took from the pack zip; its pictures are
## the scene's own as the pack's frames are.
func _read_frames_fix() -> void:
	if not core.has_method("set_frames_fix") or String(core.pack_part_roots()["frames"]).is_empty():
		return
	for file in [FRAMES_FIX]:
		var path := _from_root(file)
		if not FileAccess.file_exists(path):
			continue
		var error: String = core.set_frames_fix(path)
		if not error.is_empty():
			push_warning("xeno: " + error)
			continue
		scene_picture_roots.append(path)
		_read_figure_groups(path)
		print("xeno: whole frames fix read: ", path)


## Which figure each whole frame of an archive belongs to (figure_group, figure_mates); a recoloured picture (a table) is
## left to the bridge.
func _read_figure_groups(path: String) -> void:
	var started := Time.get_ticks_msec()
	var text := ""
	# The pack zip's own frames (2.0) through the bridge, which has the zip open; their pictures' names keep the "p/".
	var in_pack: bool = core.has_method("pack_frames_text") and path == String(core.pack_part_roots()["frames"])
	if in_pack:
		text = core.pack_frames_text("index.txt")
	else:
		var zip := ZIPReader.new()
		if zip.open(path) != OK:
			return
		text = zip.read_file("index.txt").get_string_from_utf8()
		zip.close()
	for line in text.split("\n", false):
		var fields := line.strip_edges().split(" ", false)
		if line.begins_with("#") or fields.size() < 9 or fields[7] != "0":
			continue
		var key: String = path + "/" + (fields[1] if in_pack else fields[1].get_file())
		if figure_group.has(key):
			continue
		var group: String = path + "|" + fields[8]
		figure_group[key] = group
		if not figure_mates.has(group):
			figure_mates[group] = []
		figure_mates[group].append(key)
	print("xeno: figures' groups: %d pictures, %d figures, %d ms" % [figure_group.size(), figure_mates.size(), Time.get_ticks_msec() - started])


func _read_pack() -> String:
	var started := Time.get_ticks_msec()
	var error := ""
	pack_read = false
	var zipped := _pack_zip()
	# 1.9: the one pack zip (it holds the whole frames and the ground) wins over an unpacked pack folder beside it: a
	# player who puts the new zip next to 1.8's folder gets all of it. A zip without those parts (1.8's) changes nothing.
	var opened := false
	if zipped.is_empty() and not pack_path.to_lower().ends_with(".zip") and core.has_method("pack_part_roots"):
		for candidate in [pack_path.path_join(PACK_ZIP_PUBLISHED), pack_path.get_base_dir().path_join(PACK_ZIP_PUBLISHED), pack_path + ".zip"]:
			if not FileAccess.file_exists(candidate) or not core.set_pack(candidate).is_empty() or core.pack_pictures() <= 0:
				continue
			var parts: Dictionary = core.pack_part_roots()
			if not (String(parts["frames"]) + String(parts["ground"])).is_empty():
				zipped = candidate
				opened = true
				print("xeno: the pack zip ", candidate, " holds the whole frames and the ground: it is read, not the unpacked folder")
			break
	if not zipped.is_empty():
		error = "" if opened else core.set_pack(zipped)
		pack_read = error.is_empty() and core.pack_pictures() > 0
		if error.is_empty() and not pack_read:
			error = "no pictures in the pack zip " + zipped
		if pack_read:
			pack_path = zipped
			print("xeno: HD pack read in place from the zip ", zipped)
			# The release's one zip (tools/pack_all.py) may hold the whole frames and the ground too: what the bridge took
			# from it (no XENO_* variable set) is the scene's own pictures (dropped when not drawn) as the folders were.
			if core.has_method("pack_part_roots"):
				var roots: Dictionary = core.pack_part_roots()
				for root in (String(roots["frames"]) + ";" + String(roots["ground"])).split(";", false):
					scene_picture_roots.append(root)
				if not String(roots["world"]).is_empty():
					world_ground_root = String(roots["world"])
				if not (String(roots["frames"]) + String(roots["ground"]) + String(roots["world"])).is_empty():
					print("xeno: from the pack zip: whole frames '%s', ground '%s', world map ground '%s'" % [roots["frames"], roots["ground"], roots["world"]])
				if not String(roots["frames"]).is_empty():
					_read_figure_groups(String(roots["frames"]))
				_read_frames_fix()
		else:
			push_warning("xeno: pack zip unusable (" + error + "), trying the pack folder")
	if not pack_read:
		if not DirAccess.dir_exists_absolute(pack_path):
			return error if not error.is_empty() else "no pack folder at " + pack_path
		error = core.set_pack(pack_path)
		pack_read = error.is_empty() and core.pack_pictures() > 0
		if error.is_empty() and not pack_read:
			error = "no pictures in the pack folder " + pack_path
	# The pictures the pack holds under other names, found by content: the table (alias_table=, by default
	# data/sprite_alias_table.csv; hashes only, tools/sprite_alias_table.py), then the index (alias_index=, by default
	# out/alias, tools/sprite_alias_index.py; not published: it holds the game's texels); alias=0: off.
	var by_content := []
	if pack_read and alias_on:
		if FileAccess.file_exists(alias_table):
			var table: String = core.set_alias_table(alias_table)
			if not table.is_empty():
				push_warning("xeno: " + table)
			by_content.append("table %d lines" % core.alias_table_rows())
		if FileAccess.file_exists(alias_index):
			var alias: String = core.set_alias_index(alias_index)
			if alias.is_empty():
				by_content.append("index")
			else:
				push_warning("xeno: " + alias)
		if not alias_record.is_empty():
			var record: String = core.set_alias_record(alias_record)
			if not record.is_empty():
				push_warning("xeno: " + record)
	alias_found = ", ".join(by_content) if not by_content.is_empty() else "none"
	print("xeno: pack %d pictures in %d ms, pictures by content: %s" % [core.pack_pictures(), Time.get_ticks_msec() - started, alias_found])
	return error


## Light and pack switched: the shaders are made anew (whether they take light is in their code), the frame drawn again.
func _apply_options() -> void:
	core.set_options(hd, blob or not lit, lit, hd_sprites)
	shaders.clear()
	materials.clear()
	var unlit: bool = core.info().get("unlit", false)
	sun.visible = lit and not unlit
	environment.ssao_enabled = lit and not unlit
	_show_title()
	_refresh()


func _show_title() -> void:
	_set_title(_t("Xenogears (Godot)   текст: %s   F2 свет: %s   F3 HD: %s   F7 тёмное: %s   F8 вспышки: %s   F11 экран") % [core.language().to_upper(),
		_t("вкл" if lit else "выкл"), _t(HD_NAMES[_hd_level()]), _t(DARK_NAMES[dark_level]), _t(FLASH_NAMES[flash_level])])


## The window's title, printed when it changes (for checks of the shell's language).
func _set_title(title: String) -> void:
	DisplayServer.window_set_title(title)
	if title != title_shown:
		title_shown = title
		print("xeno: title ", title)


## The shell's language (UI_EN): ui=ru|en on the command line; else the player's choice on the F1 panel (user://settings.cfg,
## written only when its button is pressed; runs with a script, a shot or quit_after never read it, as F7's and F8's);
## else Russian where the Russian translation plays (disc "ru", core.language()) or Windows' own language is Russian,
## English otherwise. disc "": no disc open yet (the window saying there is none), Windows' language alone.
func _choose_ui(args: Dictionary, disc: String) -> void:
	var windows := OS.get_locale_language()
	var kept := ConfigFile.new()
	if String(args.get("ui", "")) in ["ru", "en"]:
		ui_lang = args["ui"]
		ui_from = "ui="
	elif not unattended and kept.load(SETTINGS_FILE) == OK and String(kept.get_value("display", "ui", "")) in ["ru", "en"]:
		ui_lang = kept.get_value("display", "ui")
		ui_from = SETTINGS_FILE
	else:
		ui_lang = "ru" if disc == "ru" or windows == "ru" else "en"
		ui_from = "the rule: disc %s, Windows %s" % [disc if not disc.is_empty() else "not open", windows]
	print("xeno: ui language %s (from %s)" % [ui_lang, ui_from])


## A line of the shell in its language: the Russian as the code has it, or its English (UI_EN); a line not there stays Russian.
func _t(text: String) -> String:
	return UI_EN.get(text, text) if ui_lang == "en" else text


## The shell's language switched (the F1 panel's button, at= ui; @ui= for scripts, not kept): the panel's lines, the
## window's title and the disc's line at once, the notes from the next one on.
func _set_ui(lang: String, keep: bool) -> void:
	ui_lang = lang
	if cheat_layer != null:
		_relabel(cheat_layer)
		if cheat_open:
			_fill_cheat_panel()
	_say_disc_wanted()
	_show_title()
	var error := OK
	if keep:
		ui_from = SETTINGS_FILE
		var settings := ConfigFile.new()
		settings.load(SETTINGS_FILE)
		settings.set_value("display", "ui", ui_lang)
		error = settings.save(SETTINGS_FILE)
	else:
		ui_from = "@ui="
	print("xeno: ui language %s (from %s)" % [ui_lang, ui_from])
	if keep:
		_show_note(_t("Язык интерфейса: русский") + ("" if error == OK else _t(" (не запомнено: ошибка %d)") % error))


## The panel's fixed lines in the shell's language: each control keeps its Russian in its meta (_ui_text), a tab bar its tabs',
## a list its items'.
func _relabel(node: Node) -> void:
	if node.has_meta("ui_ru"):
		node.set("text", _t(node.get_meta("ui_ru")))
	if node.has_meta("ui_ru_items"):
		var items: Array = node.get_meta("ui_ru_items")
		for index in items.size():
			node.call("set_tab_title" if node is TabContainer else "set_item_text", index, _t(items[index]))
	for child in node.get_children():
		_relabel(child)


## A control's fixed line set in the shell's language, its Russian kept for _relabel.
func _ui_text(control: Control, text: String) -> void:
	control.set_meta("ui_ru", text)
	control.set("text", _t(text))


## F7's level onto its layer (off: the layer hidden, no screen copy made).
func _apply_dark() -> void:
	if dark_layer == null:
		return
	var rect: ColorRect = dark_layer.get_child(0)
	rect.visible = dark_level > 0
	(rect.material as ShaderMaterial).set_shader_parameter("strength", DARK_STRENGTHS[dark_level])
	_show_title()


## F7: the next level, kept for the next start.
func _next_dark() -> void:
	dark_level = (dark_level + 1) % DARK_STRENGTHS.size()
	_apply_dark()
	var settings := ConfigFile.new()
	settings.load(SETTINGS_FILE)
	settings.set_value("display", "dark", dark_level)
	var error := settings.save(SETTINGS_FILE)
	_show_note(_t("Тёмные места светлее (F7): ") + _t(DARK_NAMES[dark_level]) + ("" if error == OK else _t(" (не запомнено: ошибка %d)") % error))


## F3's level: 2 all HD, 1 scenery only (the sprites in their original texels), 0 off.
func _hd_level() -> int:
	return 0 if not hd else 2 if hd_sprites else 1


## F3: all HD -> scenery only -> off -> all HD, kept for the next start.
func _next_hd() -> void:
	var level := (_hd_level() + HD_NAMES.size() - 1) % HD_NAMES.size()
	hd = level > 0
	hd_sprites = level == 2
	if hd and not pack_read:
		_read_pack()
	_apply_options()
	var settings := ConfigFile.new()
	settings.load(SETTINGS_FILE)
	settings.set_value("display", "hd", level)
	var error := settings.save(SETTINGS_FILE)
	var notes := ["HD-текстуры (F3): выкл", "HD-текстуры (F3): только окружение, персонажи в исходных пикселях", "HD-текстуры (F3): все"]
	_show_note(_t(notes[level]) + ("" if error == OK else _t(" (не запомнено: ошибка %d)") % error))


## F8: the battle flashes' next level (as in the game -> weak -> off -> as in the game), kept for the next start.
func _next_flash() -> void:
	flash_level = (flash_level + FLASH_NAMES.size() - 1) % FLASH_NAMES.size()
	core.set_battle_flashes(flash_level)
	_show_title()
	var settings := ConfigFile.new()
	settings.load(SETTINGS_FILE)
	settings.set_value("display", "flash", flash_level)
	var error := settings.save(SETTINGS_FILE)
	_show_note(_t("Вспышки в бою (F8): ") + _t(FLASH_NAMES[flash_level]) + ("" if error == OK else _t(" (не запомнено: ошибка %d)") % error))


## The brightening of dark places over what is drawn under it (the screen's copy): the brightest channel y lifted to
## y + s * y * (1 - y)^8 and the colour scaled with it (its hue kept). The curve rises from 0 and reaches 1 at 1 and never
## falls (s up to 3: its slope 1 + s (1 - y)^7 (1 - 9y) stays above 0.48), so no colour passes white and black stays black.
func _dark_shader() -> Shader:
	var shader := Shader.new()
	shader.code = """shader_type canvas_item;
render_mode blend_disabled;
uniform sampler2D screen : hint_screen_texture, filter_nearest;
uniform float strength = 0.0;
void fragment() {
	vec3 c = texture(screen, SCREEN_UV).rgb;
	float y = max(c.r, max(c.g, c.b));
	float lifted = y + strength * y * pow(1.0 - y, 8.0);
	COLOR = vec4(y > 0.0 ? c * (lifted / y) : c, 1.0);
}
"""
	return shader


func _input(event: InputEvent) -> void:
	# Gamepads in the log (%APPDATA%/Godot/app_userdata/Xeno Port/logs): what each button and stick reports, to map them.
	if event is InputEventJoypadButton and event.pressed:
		print("xeno: pad %d button %d" % [event.device, event.button_index])
	elif event is InputEventJoypadMotion and absf(event.axis_value) > 0.5:
		print("xeno: pad %d axis %d %.2f" % [event.device, event.axis, event.axis_value])
	# The Controls tab waiting for a press takes it before the panel's own controls do (Godot's ui_* actions would move the
	# focus or press a button with it).
	if cheat_open and not capture.is_empty():
		if _capture_event(event):
			get_viewport().set_input_as_handled()
		return
	_view_event(event)


## The mouse's and R3's part of the free view (_feed_view hands it to the core): the right button held turns by the
## mouse's horizontal moves, the wheel zooms (forward nearer), the middle button or R3 puts the view back. Nothing is
## captured: the cursor stays the player's (a drag past the screen's edge turns no further).
func _view_event(event: InputEvent) -> void:
	if not mouse_camera or unattended or cheat_open:
		view_dragging = false
		return
	if event is InputEventMouseButton:
		match event.button_index:
			MOUSE_BUTTON_RIGHT:
				view_dragging = event.pressed
			MOUSE_BUTTON_MIDDLE:
				view_reset = view_reset or event.pressed
			MOUSE_BUTTON_WHEEL_UP, MOUSE_BUTTON_WHEEL_DOWN:
				if event.pressed:
					# A smooth wheel or a touchpad gives its notches' share (factor); a plain wheel 0, a whole notch.
					var notches: float = event.factor if event.factor > 0.0 else 1.0
					view_zoom += VIEW_ZOOM_PER_NOTCH * notches * (1.0 if event.button_index == MOUSE_BUTTON_WHEEL_UP else -1.0)
	elif event is InputEventMouseMotion and view_dragging:
		view_turn += event.relative.x * VIEW_DEGREES_PER_COUNT * pow(3.0, (view_level - VIEW_LEVEL_DEFAULT) / 4.0)
	elif event is InputEventJoypadButton and event.pressed and event.button_index == JOY_BUTTON_RIGHT_STICK and Input.is_joy_known(event.device):
		view_reset = true


## The view's input gathered since the last frame (and the right stick's for this one) given to the core where the player's
## view moves: live play, the panel closed, the field or the world map shown (not a battle, a menu, a movie; the core
## itself leaves out the field's menu and movies and a scene that has the camera). Elsewhere it is dropped.
func _feed_view(delta: float) -> void:
	if not mouse_camera or not bridge_view:
		view_turn = 0.0
		view_zoom = 0.0
		view_reset = false
		return
	var rate := pow(2.0, (view_level - VIEW_LEVEL_DEFAULT) / 4.0)
	for device in (Input.get_connected_joypads() if pads_read else []):
		if not Input.is_joy_known(device):
			continue
		# The right stick, its axial dead zone left out and the rest stretched to a full push (Unreal's dead zone modifier).
		for axis in [JOY_AXIS_RIGHT_X, JOY_AXIS_RIGHT_Y]:
			var value := Input.get_joy_axis(device, axis)
			var push := signf(value) * clampf((absf(value) - VIEW_STICK_DEAD_ZONE) / (1.0 - VIEW_STICK_DEAD_ZONE), 0.0, 1.0)
			if axis == JOY_AXIS_RIGHT_X:
				view_turn += push * VIEW_TURN_PER_SECOND * rate * delta
			else:
				# Pushed up (negative in Godot) farther, as Weltall's "-Gamepad_RightY".
				view_zoom += push * VIEW_ZOOM_PER_SECOND * delta
	if view_turn == 0.0 and view_zoom == 0.0 and not view_reset:
		return
	var screen := int(core.info().get("screen", 0))
	# EScreenKind: 1 the field, 7 the world map.
	if screen == 1 or screen == 7:
		var error := core.add_view_input(view_turn, 0.0, view_zoom, view_reset)
		view_inputs += 1
		if view_reset or not error.is_empty():
			print("xeno: view input turn %.2f zoom %.3f reset %s: '%s'" % [view_turn, view_zoom, view_reset, error])
	view_turn = 0.0
	view_zoom = 0.0
	view_reset = false


## The view as the last frame showed it, a line for the log (@viewlog, at= viewlog).
func _log_view(when: String) -> void:
	print("xeno: view %s: %s" % [when, _view_line()])


## The view's line of F6's frame.txt and the log: the offsets the last frame was shown with and the player's set ones.
func _view_line() -> String:
	if not bridge_view:
		return "unknown (this bridge has no view_state)"
	var view: Dictionary = core.view_state()
	if String(view.program).is_empty():
		return "no field or world map runs (the game's own view)"
	return "%s, shown zoom %.3f tilt %.2f turn %.2f (the game's own view %s, the player's offsets shown at %.2f); set zoom %.3f tilt %.2f turn %.2f; mouse camera %s (sensitivity %d), inputs given %d" % [
		view.program, view.zoom, view.tilt, view.turn, view.game_view, view.weight, view.set_zoom, view.set_tilt, view.set_turn,
		"on" if mouse_camera else "off", view_level, view_inputs]


## The controls' line of F6's frame.txt: the keys and gamepad buttons that differ from the built-in ones, the stick.
func _controls_line() -> String:
	var changed := PackedStringArray()
	var keys := {}
	var pads := {}
	var raws := {}
	_default_tables(keys, pads, raws)
	for name in PAD_ORDER:
		if key_of[name] != keys[name]:
			changed.append("%s key %s" % [name, OS.get_keycode_string(key_of[name])])
		if pad_of[name] != pads[name]:
			changed.append("%s pad %s" % [name, _pad_text(pad_of[name], true, true)])
		if raw_pad_of[name] != raws[name]:
			changed.append("%s raw pad %s" % [name, _pad_text(raw_pad_of[name], false, true)])
	return "from %s; %s; analog movement %s, stick dead zone %.2f" % [controls_from, "built-in" if changed.is_empty() else ", ".join(changed),
		"on" if analog_move else "off", stick_dead_zone]


## For checks of live play (at= input=...): an event through Godot's input as a hand makes it (the panel, the capture, the
## held keys, the mouse camera all see it): key:<physical keycode>:1|0, pad:<button>:1|0 and axis:<axis>:<value> (device
## 0), mouse:<button>:1|0 (1 left, 2 right, 3 middle, 4 wheel up, 5 wheel down), move:<dx>:<dy>.
func _test_input(spec: String) -> void:
	var part := spec.split(":")
	var event: InputEvent
	match part[0]:
		"key":
			var key := InputEventKey.new()
			key.physical_keycode = int(part[1]) as Key
			key.keycode = key.physical_keycode
			key.pressed = part[2] == "1"
			event = key
		"pad":
			var button := InputEventJoypadButton.new()
			button.button_index = int(part[1]) as JoyButton
			button.pressed = part[2] == "1"
			event = button
		"axis":
			var motion := InputEventJoypadMotion.new()
			motion.axis = int(part[1]) as JoyAxis
			motion.axis_value = float(part[2])
			event = motion
		"mouse":
			var click := InputEventMouseButton.new()
			click.button_index = int(part[1]) as MouseButton
			click.pressed = part[2] == "1"
			click.position = get_viewport().get_visible_rect().size / 2.0
			event = click
		"move":
			var move := InputEventMouseMotion.new()
			move.relative = Vector2(float(part[1]), float(part[2]))
			move.position = get_viewport().get_visible_rect().size / 2.0
			event = move
		_:
			push_error("xeno: at= input: unknown event " + spec)
			return
	print("xeno: input %s" % spec)
	Input.parse_input_event(event)


func _log_pads(_device := 0, _connected := true) -> void:
	for device in Input.get_connected_joypads():
		print("xeno: pad %d: %s (%s) mapped=%s" % [device, Input.get_joy_name(device), Input.get_joy_guid(device), Input.is_joy_known(device)])
	if cheat_open:
		_fill_controls()


## The buttons held: the keys bound to them, every gamepad's buttons (by the bindings of a pad Godot's database knows or of
## one it does not), their left sticks as the directions past the dead zone. With analog movement the stick's heading and
## push and the directions only it holds go to the step too (stick_now): the core walks by them where no other direction
## is held (FSession::Step).
func _held() -> int:
	var held := live_hold
	for name in key_of:
		if Input.is_physical_key_pressed(key_of[name]):
			held |= 1 << PAD[name]
	var from_stick := 0
	var stick := Vector2.ZERO
	var pads: Array = Input.get_connected_joypads() if pads_read else []
	for device in pads:
		var known := Input.is_joy_known(device)
		var table: Dictionary = pad_of if known else raw_pad_of
		for name in table:
			if _pad_binding_held(device, table[name]):
				held |= 1 << PAD[name]
		if known:
			for button in [JOY_BUTTON_LEFT_STICK, JOY_BUTTON_RIGHT_STICK]:
				if Input.is_joy_button_pressed(device, button):
					held |= 1 << PAD[JOY[button]]
		var axes := Vector2(Input.get_joy_axis(device, JOY_AXIS_LEFT_X), Input.get_joy_axis(device, JOY_AXIS_LEFT_Y))
		var directions := 0
		if axes.x < -stick_dead_zone: directions |= 1 << PAD.left
		if axes.x > stick_dead_zone: directions |= 1 << PAD.right
		if axes.y < -stick_dead_zone: directions |= 1 << PAD.up
		if axes.y > stick_dead_zone: directions |= 1 << PAD.down
		if directions != 0 and from_stick == 0:
			stick = axes
		from_stick |= directions
	analog_now = analog_move and bridge_view and not pads.is_empty()
	if analog_now:
		# As a DualShock in analog mode reports it: 0 left (top) .. 0x80 centre .. 0xFF right (bottom).
		stick_now = [clampi(floori(128.0 + stick.x * 128.0), 0, 255), clampi(floori(128.0 + stick.y * 128.0), 0, 255), from_stick & ~held]
	return held | from_stick


## Whether a gamepad binding is held: a button pressed, or an axis (a trigger) pushed past half.
func _pad_binding_held(device: int, binding: int) -> bool:
	if binding >= AXIS_BINDING:
		return Input.get_joy_axis(device, (binding - AXIS_BINDING) as JoyAxis) > 0.5
	return binding >= 0 and Input.is_joy_button_pressed(device, binding as JoyButton)


## The built-in bindings (KEYS, JOY with the triggers as L2 and R2, RAW_PAD and RAW_DIRECTIONS) by pad button name.
func _default_tables(keys: Dictionary, pads: Dictionary, raws: Dictionary) -> void:
	for key in KEYS:
		keys[KEYS[key]] = key
	for button in JOY:
		if PAD_ORDER.has(JOY[button]):
			pads[JOY[button]] = button
	pads["l2"] = AXIS_BINDING + JOY_AXIS_TRIGGER_LEFT
	pads["r2"] = AXIS_BINDING + JOY_AXIS_TRIGGER_RIGHT
	for table in [RAW_PAD, RAW_DIRECTIONS]:
		for button in table:
			raws[table[button]] = button


## The controls the player chose (user://settings.cfg [controls], written by the Controls tab), else the built-in ones;
## runs with a script, a shot or quit_after keep the built-in ones (their inputs and pictures stay as recorded). A table
## that names a reserved key, a pad button twice or misses one (the file edited by hand) is left at the built-in one.
func _load_controls() -> void:
	key_of.clear()
	pad_of.clear()
	raw_pad_of.clear()
	_default_tables(key_of, pad_of, raw_pad_of)
	controls_from = "built-in (unattended run)" if unattended else "built-in"
	var kept := ConfigFile.new()
	if unattended or kept.load(SETTINGS_FILE) != OK or not kept.has_section("controls"):
		print("xeno: controls %s" % _controls_line())
		return
	controls_from = SETTINGS_FILE
	for entry in [["key_", key_of, true], ["pad_", pad_of, false], ["rawpad_", raw_pad_of, false]]:
		var table: Dictionary = entry[1]
		var read := {}
		for name in PAD_ORDER:
			read[name] = int(kept.get_value("controls", entry[0] + name, table[name]))
		var values := read.values()
		var bad := values.size() != PAD_ORDER.size()
		for value in values:
			bad = bad or values.count(value) > 1 or (entry[2] and (value in RESERVED_KEYS or value <= 0)) or (not entry[2] and value < 0)
		if bad:
			push_warning("xeno: %s %s*: a reserved key, a binding twice or none: the built-in ones" % [SETTINGS_FILE, entry[0]])
		else:
			table.merge(read, true)
	analog_move = bool(kept.get_value("controls", "analog", false))
	stick_dead_zone = clampf(float(kept.get_value("controls", "dead_zone", STICK_DEAD_ZONE)), 0.2, 0.9)
	mouse_camera = bool(kept.get_value("controls", "mouse_camera", false))
	view_level = clampi(int(kept.get_value("controls", "sensitivity", VIEW_LEVEL_DEFAULT)), 1, 10)
	print("xeno: controls %s; mouse camera %s (sensitivity %d)" % [_controls_line(), "on" if mouse_camera else "off", view_level])


## The controls kept as they are now (every change of the tab); a run with a script never writes the player's file.
func _save_controls() -> void:
	if unattended:
		print("xeno: controls not kept (a run with a script): %s" % _controls_line())
		return
	var settings := ConfigFile.new()
	settings.load(SETTINGS_FILE)
	for name in PAD_ORDER:
		settings.set_value("controls", "key_" + name, key_of[name])
		settings.set_value("controls", "pad_" + name, pad_of[name])
		settings.set_value("controls", "rawpad_" + name, raw_pad_of[name])
	settings.set_value("controls", "analog", analog_move)
	settings.set_value("controls", "dead_zone", stick_dead_zone)
	settings.set_value("controls", "mouse_camera", mouse_camera)
	settings.set_value("controls", "sensitivity", view_level)
	var error := settings.save(SETTINGS_FILE)
	controls_from = SETTINGS_FILE
	print("xeno: controls kept (error %d): %s; mouse camera %s (sensitivity %d)" % [error, _controls_line(), "on" if mouse_camera else "off", view_level])
	if error != OK:
		_controls_note(_t(" (не запомнено: ошибка %d)") % error)


func _buttons_of(names: String) -> int:
	var held := 0
	# A trailing "~" (in a script): the buttons pressed every other frame, as a player taps them (bit 16 marks it).
	if names.ends_with("~"):
		held |= 1 << 16
		names = names.trim_suffix("~")
	for name in names.split("+", false):
		if PAD.has(name):
			held |= 1 << PAD[name]
	return held


## The 2D layer's runs on their canvas nodes, in order: each run's mesh with its material (blend mode, picture, VRAM,
## drawing area). A subtracting piece whose texels may not all blend (the bridge cut it to one primitive) takes two
## nodes, as Weltall's renderer draws it: its plain texels, then its blending ones subtracted. The movie's run takes the
## second node while a subtitle line shows: the same mesh again with the line's picture (the movie picture's size,
## premultiplied), so the line sits on the game's picture or the replacement video alike. Nodes past the runs hide.
func _show_flat(runs: Array) -> void:
	if blend_remap[0] >= 0:
		for entry in runs:
			if entry[0] == blend_remap[0]:
				entry[0] = blend_remap[1]
	last_runs = runs
	# A movie's replacement video, once it shows a picture, drawn in the movie picture's place (_follow_movie).
	if movie_replaced:
		var video: Texture2D = textures.get("movie_video:")
		if video != null and video.get_width() > 0 and movie_video.stream_position > 0.0:
			for entry in runs:
				if entry[1] == "movie:":
					entry[1] = "movie_video:"
	var subtitled := movie_subtitle_shown != 0 and textures.has("movie_subtitle:")
	while flat_nodes.size() < runs.size():
		var pair := [MeshInstance2D.new(), MeshInstance2D.new()]
		for node in pair:
			flat_layer.add_child(node)
		flat_nodes.append(pair)
	for run in flat_nodes.size():
		var pair: Array = flat_nodes[run]
		if run >= runs.size() or (layer_runs >= 0 and run >= layer_runs) or (flat_f >= 0 and run != flat_f):
			pair[0].visible = false
			pair[1].visible = false
			continue
		var entry: Array = runs[run]
		var blend: int = entry[0]
		var two_passes: bool = blend == 3 and entry[5]
		# The movie's picture (or its video) with a subtitle line over it: the line on the second node.
		var under_line: bool = subtitled and not two_passes and (entry[1] == "movie:" or entry[1] == "movie_video:")
		for slot in 2:
			var node: MeshInstance2D = pair[slot]
			node.visible = slot == 0 or two_passes or under_line
			if not node.visible:
				continue
			node.mesh = flat_meshes[run]
			# Part 1 (the plain texels) goes first where there are two passes.
			var part := (1 - slot) if two_passes else 0
			var texture: String = entry[1]
			if under_line and slot == 1:
				texture = "movie_subtitle:"
				part = 8
			if flat_f == run:
				# The check's F: the run's blending pixels, opaque, once.
				node.visible = slot == 0
				part = 9
				texture = entry[1]
			var material := _flat_material(blend, texture, run, entry[2], part)
			if material.get_meta("area", Vector4.ZERO) != entry[4]:
				material.set_meta("area", entry[4])
				material.set_shader_parameter("area", entry[4])
			node.material = material


## A run's material on the 2D layer: its blend mode, its texture (VRAM, a pack picture, the movie's or the screen's
## picture), which VRAM, the part of a subtracting piece (0 its blending texels, 1 the others). Each run its own (its
## drawing area is a uniform).
func _flat_material(blend: int, texture: String, run: int, vram_source: int, part: int) -> ShaderMaterial:
	_touch_scene_picture(texture)
	var key := "flat|%d|%s|%d|%d|%d" % [blend, texture, run, vram_source, part]
	if materials.has(key):
		return materials[key]
	var source := "vram" if texture.is_empty() else "hd"
	var keep := source == "vram" or _texture(texture) != null
	var material := ShaderMaterial.new()
	material.shader = _flat_shader(source, blend, part)
	material.set_shader_parameter("vram", vram_textures[clampi(vram_source, 0, VRAM_SOURCES - 1)])
	material.set_shader_parameter("screen", Vector2(screen_size))
	if source == "hd":
		material.set_shader_parameter("hd", _texture(texture))
		material.set_shader_parameter("alpha_any", texture.ends_with(".bc7") or texture.ends_with(".png") or texture.ends_with(".webp"))
		material.set_shader_parameter("from_page", texture.begins_with("page:"))
		_set_kinds(material, blend, texture)
	if keep:
		materials[key] = material
	return material


## The 2D layer's shader: everything the game draws flat composed as the PS1's GPU composes it, in its own colour
## space. The canvas target holds the finished 3D picture as displayed (after the tone map, gamma-encoded, 8 bits a
## channel; use_hdr_2d off) and the runs blend into it there, so every blend is of the values as stored and its result
## clamps to 0..1, as the GPU's B/2+F/2, B+F, B-F, B+F/4 clamp to 0..31 (an add after a subtract starts from 0, never
## below). Weltall's own renderer composes the field alike (Rendering/FieldSceneRendering.cpp: an 8-bit B8G8R8A8 target,
## the same blend states). F is as its draw-list shader makes it (Shaders/Private/ScreenDrawList.usf): a texel times the
## colour / 128, clamped (a VRAM texel's 5 bits, a pack picture's 8); an untextured primitive its colour. (The GPU also
## truncates F to 5 bits, dithered where it dithers: under one step of 31.) A semi-transparent primitive's texels that
## do not blend (bit 15 clear) are opaque: average, add and add-a-quarter do both in one pass with premultiplied alpha
## (plain: F, 1; blending: F/2, 0.5 / F, 0 / F/4, 0); subtract cannot, so such a piece is drawn twice, its plain texels
## (part 1), then its blending ones subtracted (part 0). Part 8 is the movie's subtitle line over the movie's run: its
## picture as it is (premultiplied: colour x alpha, alpha), blended over what lies below.
func _flat_shader(source: String, blend: int, part: int) -> Shader:
	var key := "flat|%s|%d|%d" % [source, blend, part]
	if shaders.has(key):
		return shaders[key]
	var mode: String = ["blend_mix", "blend_premul_alpha", "blend_premul_alpha", "blend_sub" if part == 0 else "blend_mix", "blend_premul_alpha"][blend]
	var output: String = [
		"COLOR = vec4(rgb, 1.0);",
		"COLOR = semi ? vec4(rgb * 0.5, 0.5) : vec4(rgb, 1.0);",
		"COLOR = semi ? vec4(rgb, 0.0) : vec4(rgb, 1.0);",
		("if (!semi) {\n\t\tdiscard;\n\t}\n\tCOLOR = vec4(rgb, 1.0);" if part == 0 else "if (semi) {\n\t\tdiscard;\n\t}\n\tCOLOR = vec4(rgb, 1.0);"),
		"COLOR = semi ? vec4(rgb * 0.25, 0.0) : vec4(rgb, 1.0);",
	][blend]
	if part == 9:
		# The blend check's F (flat_f): the blending pixels as they are, opaque.
		mode = "blend_mix"
		output = "if (!semi) {\n\t\tdiscard;\n\t}\n\tCOLOR = vec4(rgb, 1.0);"
	var texel := ""
	if part == 8:
		# The subtitle line (movie_subtitle_image): sampled at the movie's own texels, nothing where it is transparent.
		mode = "blend_premul_alpha"
		texel = """vec4 subtitle = texture(hd, UV);
	if (subtitle.a <= 0.0) {
		discard;
	}
	rgb = subtitle.rgb;
	if ((flags & 1) == 0) {
		// Dimmed with the movie's picture, as a line the undub draws into the picture is (the colour / 128, never above 1).
		rgb *= min(c8 / 128.0, vec3(1.0));
	}
	semi = false;"""
		output = "COLOR = vec4(rgb, subtitle.a);"
	elif source == "vram":
		texel = """bool blends;
	// Untextured: the colour; textured: the texel (5 bits as stored) times the colour / 128, clamped.
	if (!psx_texel(UV, COLOR.rgb, rgb, blends)) {
		discard;
	}
	semi = blends && (flags & 2) != 0;"""
	else:
		texel = """vec2 at = UV;
	if (texels.z >= 0.0) {
		// Taps kept inside the piece's own texels: its picture holds its neighbours too. On a page one texel further in
		// where the polygon is wide enough (PAGE_INSET).
		vec2 half_texel = (0.5 + inset) / vec2(textureSize(hd, 0));
		vec2 low = min(texels.xy, texels.zw) + half_texel;
		vec2 high = max(texels.xy, texels.zw) - half_texel;
		at = clamp(at, min(low, high), max(low, high));
	}
	if (alpha_any) {
		// A pack picture: only (0, 0, 0, 0) is transparent; the four texels mixed by hand, the transparent ones left
		// out, the pixel drawn where the visible ones weigh at least half (no dark fringe).
		vec2 size = vec2(textureSize(hd, 0));
		vec2 p = at * size - 0.5;
		ivec2 first = ivec2(floor(p));
		vec2 f = fract(p);
		ivec2 lowest = ivec2(0);
		ivec2 highest = ivec2(size) - 1;
		if (texels.z >= 0.0) {
			lowest = ivec2(floor(min(texels.xy, texels.zw) * size + 0.001));
			highest = max(lowest, ivec2(ceil(max(texels.xy, texels.zw) * size - 0.001)) - 1);
		}
		vec3 sum = vec3(0.0);
		float cover = 0.0;
		for (int tap = 0; tap < 4; tap++) {
			ivec2 offset = ivec2(tap & 1, tap >> 1);
			vec4 t = texelFetch(hd, clamp(first + offset, lowest, highest), 0);
			float weight = (offset.x == 1 ? f.x : 1.0 - f.x) * (offset.y == 1 ? f.y : 1.0 - f.y);
			if (t.r + t.g + t.b + t.a > 0.002) {
				sum += t.rgb * weight;
				cover += weight;
			}
		}
		if (cover < 0.5) {
			discard;
		}
		rgb = sum / cover;
	} else {
		vec4 c = texture(hd, at);
		if (c.a <= 0.5) {
			discard;
		}
		rgb = c.rgb / max(c.a, 0.001);
	}
	if ((flags & 1) == 0) {
		// Modulated as the GPU modulates, by the colour / 128, clamped; the picture's 8 bits kept.
		rgb = min(rgb * c8 / 128.0, vec3(1.0));
	}
	// Which texels blend is the original texel's kind under the picture's (its colour's bit 15; kinds, from the bridge).
	semi = false;
	if ((flags & 2) != 0) {
		float kind = picture_kind(at, texels);
		if (kind < 0.25) {
			discard;
		}
		semi = kind > 0.75;
	}"""
	var code := """shader_type canvas_item;
render_mode unshaded, %s;
#include "res://shaders/vram.gdshaderinc"
// The pack's pictures as stored (no colour hint: the 2D target keeps values as displayed).
uniform sampler2D hd : filter_linear_mipmap, repeat_disable;
uniform bool alpha_any = false;
// Over the picture, the original texels' kinds where the primitive is semi-transparent; white: all of them blend.
uniform sampler2D kinds : hint_default_white, filter_nearest, repeat_disable;
%s
// The screen the layer is laid on (320 x 224, or 320 x 240), and the run's drawing area in its pixels (left, top,
// right, bottom; none where right <= left).
uniform vec2 screen = vec2(320.0, 224.0);
uniform vec4 area = vec4(-1.0);
varying flat vec4 area_px;

void vertex() {
	// CUSTOM0 packs C0 and C1 (xeno_core.cpp, AddFlatSurface): page x + 1024 page y, clut x + 1024 clut y,
	// depth + 8 flags, spans the display; CUSTOM1 is C2.
	float page_y = floor(CUSTOM0.x / 1024.0);
	float clut_y = floor(CUSTOM0.y / 1024.0);
	float flag_bits = floor(CUSTOM0.z / 8.0);
	look = vec4(CUSTOM0.x - page_y * 1024.0, page_y, CUSTOM0.z - flag_bits * 8.0, flag_bits);
	clut = vec4(CUSTOM0.y - clut_y * 1024.0, clut_y, CUSTOM0.w, 0.0);
	texels = CUSTOM1;
	inset = page_inset(texels);
	// The window in canvas pixels (the canvas maps them to clip space by SCREEN_MATRIX): the screen scaled to its
	// height and centred, or spread across its whole width for what spans the display.
	vec2 size = 2.0 / abs(vec2(SCREEN_MATRIX[0][0], SCREEN_MATRIX[1][1]));
	float scale = size.y / screen.y;
	vec2 at = clut.z > 0.5 ? vec2(VERTEX.x / screen.x * size.x, VERTEX.y * scale) : vec2(size.x * 0.5 + (VERTEX.x - screen.x * 0.5) * scale, VERTEX.y * scale);
	area_px = (area.z > area.x && clut.z < 0.5)
		? vec4(size.x * 0.5 + (area.x - screen.x * 0.5) * scale, area.y * scale, size.x * 0.5 + (area.z - screen.x * 0.5) * scale, area.w * scale)
		: vec4(-1e9, -1e9, 1e9, 1e9);
	VERTEX = at;
}

void fragment() {
	if (FRAGCOORD.x < area_px.x || FRAGCOORD.y < area_px.y || FRAGCOORD.x >= area_px.z || FRAGCOORD.y >= area_px.w) {
		discard;
	}
	int depth = int(look.z + 0.5);
	int flags = int(look.w + 0.5);
	vec3 c8 = floor(COLOR.rgb * 255.0 + 0.5);
	vec3 rgb;
	bool semi;
	%s
	%s
}
""" % [mode, PICTURE_KINDS + PAGE_INSET, texel, output]
	var shader := Shader.new()
	shader.code = code
	shaders[key] = shader
	return shader


## A surface's material: where it is drawn, its blend mode, its texture (VRAM, a pack picture, a page with them laid in).
func _material(layer: String, blend: int, texture: String, _run: int, vram_source: int = 0) -> ShaderMaterial:
	_touch_scene_picture(texture)
	var key := "%s|%d|%s|%d|%d" % [layer, blend, texture, 0, vram_source]
	if materials.has(key):
		return materials[key]
	var source := "vram" if texture.is_empty() else "hd"
	# A picture's material is kept only with its picture: made while the picture is missing (dropped, not loaded yet) it
	# is made again next frame instead of staying without a texture (a grey box).
	var keep := source == "vram" or _texture(texture) != null
	var material := ShaderMaterial.new()
	material.shader = _shader(layer, source, blend)
	material.set_shader_parameter("vram", vram_textures[clampi(vram_source, 0, VRAM_SOURCES - 1)])
	if source == "hd":
		material.set_shader_parameter("hd", _texture(texture))
		# A pack picture: only (0, 0, 0, 0) is transparent; the pages, the movie and the screen's picture carry alpha.
		material.set_shader_parameter("alpha_any", (texture.ends_with(".bc7") or texture.ends_with(".png") or texture.ends_with(".webp"))
			and not (world_ground_root != "" and texture.begins_with(world_ground_root)))
		if world_ground_root != "" and texture.begins_with(world_ground_root) and charts_anisotropic:
			material.set_shader_parameter("hd_aniso", _texture(texture))
			material.set_shader_parameter("anisotropic", true)
		material.set_shader_parameter("from_page", texture.begins_with("page:"))
		material.set_shader_parameter("page_mip_inset", page_mip_inset)
		_set_kinds(material, blend, texture)
	if blend != 0:
		# The scene's blending surfaces after its opaque ones, sorted among themselves (the 2D layer is the canvas's, after them all).
		material.render_priority = -128
	if keep:
		materials[key] = material
	return material


## A semi-transparent surface's picture: which of its texels blend, the original texels' kinds under it (the bridge
## works them out from VRAM, XenoCore.texel_kinds); without them every texel blends (the movie's, the screen's picture).
func _set_kinds(material: ShaderMaterial, blend: int, texture: String) -> void:
	if blend == 0:
		return
	var kinds: Image = core.texel_kinds(texture)
	if kinds != null:
		material.set_shader_parameter("kinds", ImageTexture.create_from_image(kinds))


## A picture the bridge draws a surface from: it only does so once the picture has loaded (_pump_textures) or the display
## made it (the movie's, the screen's picture), so it is always here.
func _texture(key: String) -> Texture2D:
	return textures.get(key)


## The world map's charts not drawn for WORLD_CHARTS_KEPT game frames dropped (their textures and materials; the bridge
## forgets them as ready and asks again when one is drawn).
func _drop_world_charts() -> void:
	world_charts_most = maxi(world_charts_most, world_charts.size())
	if frames_run >= world_charts_report_at:
		# Every 300 game frames: the charts held and the video memory the textures take (for checks).
		world_charts_report_at = frames_run + 300
		print("xeno: world charts held %d (at most %d), textures %.0f MB, video memory %.0f MB at game frame %d" % [world_charts.size(), world_charts_most,
			Performance.get_monitor(Performance.RENDER_TEXTURE_MEM_USED) / 1048576.0, Performance.get_monitor(Performance.RENDER_VIDEO_MEM_USED) / 1048576.0, frames_run])
	var dropped := {}
	for key in world_charts.keys():
		if frames_run - int(world_charts[key]) > WORLD_CHARTS_KEPT:
			dropped[key] = true
	if dropped.is_empty():
		return
	for key in dropped:
		world_charts.erase(key)
		textures.erase(key)
		_uncount_picture(key)
		core.forget_texture(key)
	for key in materials.keys():
		if dropped.has(String(key).get_slice("|", 2)):
			materials.erase(key)
	print("xeno: %d world charts dropped (not drawn for %d frames), %d kept, %d at most" % [dropped.size(), WORLD_CHARTS_KEPT, world_charts.size(), world_charts_most])


## A scene's own picture (scene_pictures) is noted as drawn in this scene.
func _touch_scene_picture(key: String) -> void:
	if picture_drawn.has(key):
		picture_drawn[key] = frames_run
	if key.is_empty() or key.begins_with("page:"):
		return
	if world_ground_root != "" and key.begins_with(world_ground_root):
		world_charts[key] = frames_run
		return
	if scene_pictures.has(key):
		scene_pictures[key] = page_loads
		return
	for root in scene_picture_roots:
		if key.begins_with(root):
			scene_pictures[key] = page_loads
			return


func _shader(layer: String, source: String, blend: int) -> Shader:
	var key := "%s|%s|%d" % [layer, source, blend]
	if shaders.has(key):
		return shaders[key]
	var mode: String = BLENDS[blend][0]
	var alpha: String = BLENDS[blend][1]
	var modes := "cull_disabled"
	var vertex := "look = CUSTOM0;\n\tclut = CUSTOM1;\n\ttexels = CUSTOM2;\n\tinset = page_inset(texels);\n\tworld_fog = CUSTOM3;"
	# A shadow caster only (flags 16, 32: shadow_casters says why): kept in the sun's shadow pass (an orthographic
	# projection) as its level allows, a point (nothing drawn) elsewhere; its flags then as any polygon's.
	vertex += """
	int caster = int(look.w + 0.5);
	if ((caster & 16) != 0) {
		bool kept = PROJECTION_MATRIX[3][3] > 0.5 && (%d >= 2 || ((caster & 32) == 0 && %d >= 1));
		if (!kept) {
			VERTEX = vec3(0.0);
		}
		look.w = float(caster & 15);
	}""" % [shadow_casters, shadow_casters]
	if layer == "battle":
		# A battle's scene, unlit, in its frame's drawing order: each primitive's place in the order (CUSTOM1.w, later
		# more) is its depth, so the later covers the earlier as on the PS1 (Godot's depth runs from 1 near to 0 far).
		modes += ", unshaded"
		modes += (", " + mode) if mode != "" else ""
		vertex += """
	POSITION = PROJECTION_MATRIX * (MODELVIEW_MATRIX * vec4(VERTEX, 1.0));
	POSITION.z = clut.w * POSITION.w;"""
	else:
		if sprite_shadow_fix:
			# The sun's shadow pass (an orthographic projection; the camera's is a perspective one): a sprite's piece (its
			# normal is PushViewQuadAt's Facing, (0, 0.5, 0.866)) goes back from SPRITE_NEARER to where it stands, along the
			# line from the camera (at the origin of the view space the scene is built in), so its shadow starts at its feet.
			# The bridge gives each piece its character's feet in CUSTOM3 (w 1, xeno_session.cpp BuildWorld): there the
			# character is also turned about the screen's vertical through its feet to face the sun (whose camera looks along
			# its -Z: INV_VIEW_MATRIX's Z points back to it), so its shadow keeps the sprite's width at every angle of the
			# camera. A bridge without the feet: the pieces only go back, as before.
			vertex += """
	if (PROJECTION_MATRIX[3][3] > 0.5 && (CUSTOM3.w > 0.5 || (abs(NORMAL.x) < 0.02 && abs(NORMAL.y - 0.5) < 0.02 && abs(NORMAL.z - 0.866) < 0.02))) {
		// CUSTOM3.w below 1: a low pose's own nearness (the bridge's FeetMark).
		VERTEX /= CUSTOM3.w > 0.5 && CUSTOM3.w < 0.99995 ? CUSTOM3.w : %s;
		vec2 toward = INV_VIEW_MATRIX[2].xz;
		if (CUSTOM3.w > 0.5 && dot(toward, toward) > 1e-4) {
			toward = normalize(toward);
			vec3 facing = vec3(toward.x, 0.0, toward.y);
			vec3 across = vec3(toward.y, 0.0, -toward.x);
			vec3 from_feet = VERTEX - CUSTOM3.xyz;
			VERTEX = CUSTOM3.xyz + vec3(0.0, from_feet.y, 0.0) + from_feet.x * across + from_feet.z * facing;
			NORMAL = facing;
		}
	}""" % str(SPRITE_NEARER)
		# Light on what is opaque; what blends (windows, the compass, effects) stays as the game draws it.
		modes += ", diffuse_lambert, specular_disabled" if lit and blend == 0 else ", unshaded"
		modes += (", " + mode) if mode != "" else ""
	var fragment := ""
	if source == "vram":
		# A sprite's piece the pack has no picture for (flag 128, the bridge's FlagSmooth): its steps as slopes
		# (psx_smooth), unless pixelsmooth=0.
		fragment = """vec3 rgb;
	bool blends;
	vec2 at = %s && (int(look.w + 0.5) & 128) != 0 ? psx_smooth(UV) : UV;
	if ((int(look.w + 0.5) & 256) != 0) {
		// A world map dynamic cell under XENO_WORLD_GROUND (the bridge's FlagTileSmooth): its tile bilinear, the taps
		// kept within the tile's own texels (C2), each through VRAM and its palette row as the GPU reads it.
		rgb = psx_tile_bilinear(UV, COLOR.rgb);
		blends = false;
	} else if (!psx_texel(at, COLOR.rgb, rgb, blends)) {
		discard;
	}
	bool semi = blends && (int(look.w + 0.5) & 2) != 0;""" % ("true" if pixel_smooth else "false")
		fragment += """
	ALBEDO = srgb_to_linear(rgb);"""
	else:
		fragment = """vec2 at = UV;
	if (texels.z >= 0.0) {
		// Taps kept inside the piece's (or polygon's) own texels: its picture holds its neighbours too. On a page one
		// texel further in where the polygon is wide enough (PAGE_INSET).
		vec2 half_texel = (0.5 + inset) / vec2(textureSize(hd, 0));
		if (from_page && page_mip_inset) {
			// Drawn smaller than its picture, a page is read from its mipmaps, whose texels span several of its own: a tap
			// half such a texel from the edge took the neighbouring tile's colour, a dotted light line along the polygons'
			// joints. The inset grows with the mipmap read, up to a quarter of the polygon's own texels.
			vec2 whole = vec2(textureSize(hd, 0));
			vec2 along = dFdx(UV) * whole;
			vec2 down = dFdy(UV) * whole;
			float span = exp2(ceil(max(0.5 * log2(max(max(dot(along, along), dot(down, down)), 1.0)), 0.0)));
			half_texel = max(half_texel, min(vec2(0.5 * span) + inset, 0.25 * abs(texels.zw - texels.xy) * whole) / whole);
		}
		vec2 low = min(texels.xy, texels.zw) + half_texel;
		vec2 high = max(texels.xy, texels.zw) - half_texel;
		at = clamp(at, min(low, high), max(low, high));
	}
	vec3 rgb;
	if (alpha_any) {
		// A pack picture: only (0, 0, 0, 0) is transparent, and a plain linear tap would mix that black into the piece's
		// edge (a dark fringe; in a small window a whole row of the screen can land on it). So the four texels are mixed
		// by hand, the transparent ones left out, and the pixel drawn where the visible ones weigh at least half.
		vec2 size = vec2(textureSize(hd, 0));
		vec2 p = at * size - 0.5;
		ivec2 first = ivec2(floor(p));
		vec2 f = fract(p);
		ivec2 lowest = ivec2(0);
		ivec2 highest = ivec2(size) - 1;
		if (texels.z >= 0.0) {
			lowest = ivec2(floor(min(texels.xy, texels.zw) * size + 0.001));
			highest = max(lowest, ivec2(ceil(max(texels.xy, texels.zw) * size - 0.001)) - 1);
		}
		vec3 sum = vec3(0.0);
		float cover = 0.0;
		for (int tap = 0; tap < 4; tap++) {
			ivec2 offset = ivec2(tap & 1, tap >> 1);
			vec4 t = texelFetch(hd, clamp(first + offset, lowest, highest), 0);
			float weight = (offset.x == 1 ? f.x : 1.0 - f.x) * (offset.y == 1 ? f.y : 1.0 - f.y);
			if (t.r + t.g + t.b + t.a > 0.002) {
				sum += t.rgb * weight;
				cover += weight;
			}
		}
		if (cover < 0.5) {
			discard;
		}
		rgb = sum / cover;
	} else {
		vec4 c = anisotropic ? texture(hd_aniso, at) : texture(hd, at);
		if (c.a <= 0.5) {
			discard;
		}
		rgb = c.rgb / max(c.a, 0.001);
	}
	int flags = int(look.w + 0.5);
	if ((flags & 1) == 0) {
		// The PS1 modulates in its own (gamma) space: the factor's power carries it into linear light.
		rgb = min(rgb * pow(COLOR.rgb * (255.0 / 128.0), vec3(2.2)), vec3(1.0));
	}
	// Which texels blend is the original texel's kind under the picture's (its colour's bit 15; kinds, from the bridge).
	bool semi = false;
	if ((flags & 2) != 0) {
		float kind = picture_kind(at, texels);
		if (kind < 0.25) {
			discard;
		}
		semi = kind > 0.75;
	}
	if (world_fog.w < -1.5) {
		// A world map chart's triangle (XENO_WORLD_GROUND): its fog level (w = -(2 + level)) as the palettes' rows mix
		// it (MakeWorldMapFogPalettes: kept 1 - level / 32), in the PS1's own (gamma) space, toward the scene's fog colour.
		rgb = srgb_to_linear(mix(linear_to_srgb(rgb), world_fog.rgb, (-world_fog.w - 2.0) / 32.0));
	}
	ALBEDO = rgb;"""
	var body := """%s
	// Both sides of the PS1's polygons are drawn: light the side the camera sees (VERTEX is in view space).
	if (dot(NORMAL, -VERTEX) < 0.0) {
		NORMAL = -NORMAL;
	}
	%s""" % [fragment, alpha]
	if source == "vram" and layer == "world" and blend == 1:
		# The characters' shadows drawn soft (depth 5): dark, fading out to the quad's ellipse.
		body = """if (int(look.z + 0.5) == 5) {
		float d = length(UV * 2.0 - 1.0);
		if (d > 1.0) {
			discard;
		}
		ALBEDO = vec3(0.0);
		// Blending is in linear light: 0.8 here darkens the floor on screen by about half.
		// As strong as the game's own: it takes its colour away from the floor (128 = all of it), none for a hidden actor's.
		float strength = clamp(max(COLOR.r, max(COLOR.g, COLOR.b)) * (255.0 / 128.0), 0.0, 1.0);
		ALPHA = 0.8 * strength * pow(1.0 - d * d, 0.6);
	} else {
		%s
	}""" % body
	if (layer == "world" or layer == "battle") and blend == 1:
		# A battle's shadow (flag 64, the bridge's FlagSoftShadow): the game's black copy of a sprite flattened to a few
		# lines of the screen, its edge in steps when drawn opaque. Drawn soft: the floor darkened by the share of the
		# picture's opaque texels over the pixel's footprint (4 x 4 taps across it, inside the piece's own texels); from
		# VRAM (a piece the pack lacks) as dark, its edge as the texels give it.
		var soft := """vec3 rgb;
	bool blends;
	if (!psx_texel(UV, COLOR.rgb, rgb, blends)) {
		discard;
	}
	ALBEDO = vec3(0.0);
	ALPHA = %.3f;""" % battle_shadow_alpha
		if source != "vram":
			soft = """vec2 size = vec2(textureSize(hd, 0));
	vec2 p = UV * size;
	vec2 reach = max(fwidth(p), vec2(1.0));
	ivec2 lowest = ivec2(0);
	ivec2 highest = ivec2(size) - 1;
	if (texels.z >= 0.0) {
		lowest = ivec2(floor(min(texels.xy, texels.zw) * size + 0.001));
		highest = max(lowest, ivec2(ceil(max(texels.xy, texels.zw) * size - 0.001)) - 1);
	}
	float cover = 0.0;
	for (int y = 0; y < 4; y++) {
		for (int x = 0; x < 4; x++) {
			vec2 q = p + (vec2(float(x), float(y)) - 1.5) / 4.0 * reach;
			vec4 t = texelFetch(hd, clamp(ivec2(floor(q)), lowest, highest), 0);
			cover += t.r + t.g + t.b + t.a > 0.002 ? 1.0 / 16.0 : 0.0;
		}
	}
	if (cover <= 0.0) {
		discard;
	}
	ALBEDO = vec3(0.0);
	ALPHA = %.3f * cover;""" % battle_shadow_alpha
		body = """if ((int(look.w + 0.5) & 64) != 0) {
		%s
	} else {
		%s
	}""" % [soft, body]
	var code := """shader_type spatial;
render_mode %s;
#include "res://shaders/vram.gdshaderinc"
uniform sampler2D hd : source_color, filter_linear_mipmap, repeat_disable;
uniform bool alpha_any = false;
// The world map's ground charts (XENO_WORLD_GROUND), seen at a grazing angle: the same picture through an anisotropic
// sampler, so the far ground keeps its detail along the line of sight instead of a band of blur moving with the camera.
uniform sampler2D hd_aniso : source_color, filter_linear_mipmap_anisotropic, repeat_disable;
uniform bool anisotropic = false;
// Over the picture, the original texels' kinds where the primitive is semi-transparent; white: all of them blend.
uniform sampler2D kinds : hint_default_white, filter_nearest, repeat_disable;
// A world map chart's triangle's fog (XENO_WORLD_GROUND): the fog colour and -(2 + level); w -1 or more: none.
varying flat vec4 world_fog;
vec3 linear_to_srgb(vec3 c) {
	return mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(0.0031308, c));
}
// A tile's texels bilinear at uv (texels), the four taps kept within its first..last texels (C2): a tap past the edge
// takes the edge's texel (wrapped to the opposite edge, as it was, it drew that edge's colour as a thin line along every
// border of a dynamic cell, the surf's foam brightest). Modulated as psx_texel modulates (a transparent texel counts as
// black: the terrain has none).
vec3 psx_tile_bilinear(vec2 uv, vec3 color) {
	ivec2 low = ivec2(texels.xy);
	ivec2 size = ivec2(texels.zw) - low + 1;
	vec2 p = uv - 0.5;
	ivec2 e = ivec2(floor(p));
	vec2 f = p - vec2(e);
	vec3 sum = vec3(0.0);
	for (int tap = 0; tap < 4; tap++) {
		ivec2 offset = ivec2(tap & 1, tap >> 1);
		ivec2 t = clamp(e + offset, low, low + size - 1);
		uint texel = psx_unit(t);
		vec3 c = vec3(float(texel & 31u), float((texel >> 5u) & 31u), float((texel >> 10u) & 31u)) / 31.0;
		sum += c * (offset.x == 1 ? f.x : 1.0 - f.x) * (offset.y == 1 ? f.y : 1.0 - f.y);
	}
	if ((int(look.w + 0.5) & 1) == 0) {
		sum = min(sum * color * (255.0 / 128.0), vec3(1.0));
	}
	return sum;
}
%s
void vertex() {
	%s
}
void fragment() {
	%s
}
""" % [modes, PICTURE_KINDS + PAGE_INSET, vertex, body]
	var shader := Shader.new()
	shader.code = code
	shaders[key] = shader
	return shader


## A cheat (core.cheat: FSession::Cheat says how each acts on the game); the panel's state printed after it, the panel
## filled again. Returns the bridge's answer: empty, or why it was not done.
func _cheat(command: String) -> String:
	var error := core.cheat(command)
	if command == "win" and error == "a battle menu is open":
		# The battle must not end over an open list or Billy's ammunition window (DEBUG.md 20): _step closes it first.
		if win_pending < 0:
			win_pending = 0
		error = ""
	print("xeno: cheat %s '%s' %s" % [command, error, core.cheat_state()])
	if cheat_open:
		_fill_cheat_panel()
	return error


## The bridge's reasons in the shell's language for the panel and the notes.
func _cheat_why(error: String) -> String:
	match error:
		"not in a battle":
			return _t("сейчас не бой")
		"the battle's end is already decided":
			return _t("исход боя уже решён (сюжетный бой ведёт сценарий)")
		"only on the field or the world map":
			return _t("только на поле и на карте мира")
		"already at the last level":
			return _t("уже последний уровень")
		"the list is full":
			return _t("список полон")
		"a battle menu is open":
			return _t("открыто меню боя")
		"nothing more to learn now":
			return _t("сейчас учить больше нечего: следующий приём требует уровня или открывается сюжетом")
	return error


## F1: the panel opened (the game stands: no frames, its sound paused where it is) or closed (the game and its sound go
## on from where they stood: nothing queued while it was open, so nothing stale plays). Tab: 0 party, 1 fast run, 2 items,
## 3 controls.
func _toggle_cheat_panel(tab := -1) -> void:
	cheat_open = not cheat_open if tab < 0 else true
	cheat_layer.visible = cheat_open
	# A press the Controls tab waited for is not taken once it closes; the mouse's drag ends.
	capture = {}
	view_dragging = false
	if cheat_ui.has("controls_note"):
		cheat_ui.controls_note.text = ""
	if sound_player != null:
		sound_player.stream_paused = cheat_open
	if cheat_open:
		if tab >= 0:
			cheat_ui.tabs.current_tab = tab
		_fill_cheat_panel()
		var first: Control = cheat_ui.tabs.get_tab_bar()
		first.grab_focus()
	else:
		var focused := get_viewport().gui_get_focus_owner()
		if focused != null:
			focused.release_focus()
		if turbo_rate != 1 and turbo_always == 1:
			turbo_rate = 1
			core.cheat("turbo:1")
	print("xeno: cheat panel %s, game frames %d, underruns %d" % ["open" if cheat_open else "closed", live_frames, _skips()])


## The panel's controls: plain Godot controls on a layer over the game, readable at 1280 x 720 and full screen (fixed
## sizes, centred), each usable with the mouse and with the keyboard (Tab / arrows to move, Enter or Space to press).
func _build_cheat_panel() -> void:
	cheat_layer = CanvasLayer.new()
	cheat_layer.layer = 90
	cheat_layer.visible = false
	add_child(cheat_layer)
	var dim := ColorRect.new()
	dim.color = Color(0, 0, 0, 0.55)
	dim.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	cheat_layer.add_child(dim)
	var center := CenterContainer.new()
	center.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)
	cheat_layer.add_child(center)
	var panel := PanelContainer.new()
	panel.custom_minimum_size = Vector2(1180, 640)
	var style := StyleBoxFlat.new()
	style.bg_color = Color(0.07, 0.08, 0.11, 0.97)
	style.set_corner_radius_all(8)
	style.set_content_margin_all(16)
	panel.add_theme_stylebox_override("panel", style)
	var look := Theme.new()
	look.default_font_size = 18
	# Buttons that read as buttons on the dark panel, the keyboard's focus outlined in yellow.
	for kind in ["Button", "OptionButton"]:
		for state in ["normal", "hover", "pressed", "disabled", "focus"]:
			var face := StyleBoxFlat.new()
			face.set_corner_radius_all(4)
			face.content_margin_left = 10
			face.content_margin_right = 10
			face.content_margin_top = 4
			face.content_margin_bottom = 4
			face.bg_color = {"normal": Color(0.2, 0.23, 0.33), "hover": Color(0.28, 0.32, 0.46), "pressed": Color(0.14, 0.16, 0.24),
				"disabled": Color(0.12, 0.13, 0.17), "focus": Color(0, 0, 0, 0)}[state]
			face.draw_center = state != "focus"
			face.set_border_width_all(2 if state == "focus" else 1)
			face.border_color = Color(1.0, 0.85, 0.35) if state == "focus" else Color(0.38, 0.43, 0.58)
			look.set_stylebox(state, kind, face)
		look.set_color("font_disabled_color", kind, Color(0.45, 0.47, 0.52))
	panel.theme = look
	center.add_child(panel)
	var box := VBoxContainer.new()
	box.add_theme_constant_override("separation", 8)
	panel.add_child(box)
	# The title, and at its right the shell's language (the other one when pressed, kept): its line in both languages, its
	# face no taller than the title's line, so the panel under it lies as it did before the button.
	var head := HBoxContainer.new()
	box.add_child(head)
	var title := Label.new()
	_ui_text(title, "Читы — F1 или Esc: закрыть. Пока панель открыта, игра на паузе.")
	title.add_theme_font_size_override("font_size", 22)
	title.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	head.add_child(title)
	var language := _cheat_button(head, "Язык / Language: русский", func(): _set_ui("en" if ui_lang == "ru" else "ru", true))
	language.add_theme_font_size_override("font_size", 16)
	for state in ["normal", "hover", "pressed", "disabled", "focus"]:
		var face := look.get_stylebox(state, "Button").duplicate() as StyleBoxFlat
		face.content_margin_top = 1
		face.content_margin_bottom = 1
		language.add_theme_stylebox_override(state, face)
	language.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	cheat_ui.language = language
	box.add_child(_cheat_label("Всё, что изменено здесь, попадает в сохранения, сделанные после (File в меню игры, F5).", Color(0.75, 0.85, 1.0), 1140))
	var tabs := TabContainer.new()
	tabs.size_flags_vertical = Control.SIZE_EXPAND_FILL
	box.add_child(tabs)
	cheat_ui.tabs = tabs

	# The party: each member's level, EXP, HP/EP; the money; the gears.
	var party := VBoxContainer.new()
	party.add_theme_constant_override("separation", 8)
	tabs.add_child(party)
	cheat_ui.party_note = _cheat_label("", Color(1.0, 0.8, 0.5), 1140)
	party.add_child(cheat_ui.party_note)
	# Up to three heroes of five lines each: they scroll where the panel is too short for them.
	var heroes_scroll := ScrollContainer.new()
	heroes_scroll.custom_minimum_size.y = 300
	heroes_scroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	heroes_scroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	heroes_scroll.follow_focus = true
	party.add_child(heroes_scroll)
	cheat_ui.heroes = VBoxContainer.new()
	cheat_ui.heroes.add_theme_constant_override("separation", 6)
	heroes_scroll.add_child(cheat_ui.heroes)
	var party_wide := HBoxContainer.new()
	party_wide.add_theme_constant_override("separation", 10)
	party.add_child(party_wide)
	cheat_ui.deathblows_party = _cheat_button(party_wide, "Все приёмы всей партии", func():
		var error := _cheat("deathblows:party")
		if not error.is_empty():
			_show_note(_t("Не сделано: ") + _cheat_why(error)))
	cheat_ui.deathblows_party.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	party_wide.add_child(_cheat_label("Уровень, опыт и приёмы (deathblows) даёт правило самой игры, как за выигранный бой: статы растут по таблицам диска; приём учится, только если уровень героя не ниже нужного, 7-AP приёмы — когда их откроет сюжет; за опыт остальные персонажи получают четверть, как запасные.", Color(0.7, 0.7, 0.75), 900))
	var money := HBoxContainer.new()
	money.add_theme_constant_override("separation", 10)
	party.add_child(money)
	cheat_ui.money_label = _cheat_label("", Color(1, 1, 1))
	cheat_ui.money_label.custom_minimum_size.x = 260
	money.add_child(cheat_ui.money_label)
	var money_spin := SpinBox.new()
	money_spin.max_value = 9999999
	money_spin.custom_minimum_size.x = 180
	money.add_child(money_spin)
	cheat_ui.money_spin = money_spin
	cheat_ui.money_set = _cheat_button(money, "Установить", func(): _cheat("money:%d" % int(money_spin.value)))
	cheat_ui.money_add = _cheat_button(money, "+10 000", func(): _cheat("money+:10000"))
	var gears := HBoxContainer.new()
	gears.add_theme_constant_override("separation", 10)
	party.add_child(gears)
	cheat_ui.gears_label = _cheat_label("", Color(1, 1, 1), 760)
	gears.add_child(cheat_ui.gears_label)
	cheat_ui.gears = _cheat_button(gears, "Гиры: HP и топливо полностью", func(): _cheat("gears"))

	# The fast run: random battles, turbo, the battle won.
	var fast := VBoxContainer.new()
	fast.add_theme_constant_override("separation", 10)
	tabs.add_child(fast)
	var encounters := CheckButton.new()
	_ui_text(encounters, "Случайные бои выключены (настройка самого Weltall «Encounters: None»)")
	encounters.toggled.connect(func(on: bool): _cheat("encounters:%d" % (0 if on else 1)))
	fast.add_child(encounters)
	cheat_ui.encounters = encounters
	var speed := HBoxContainer.new()
	speed.add_theme_constant_override("separation", 10)
	fast.add_child(speed)
	speed.add_child(_cheat_label("Скорость игры:", Color(1, 1, 1)))
	var turbo := OptionButton.new()
	turbo.set_meta("ui_ru_items", ["обычная (Tab — ×4, пока держишь)", "всегда ×2", "всегда ×4"])
	for text in turbo.get_meta("ui_ru_items"):
		turbo.add_item(_t(text))
	turbo.item_selected.connect(func(index: int): turbo_always = [1, 2, 4][index])
	speed.add_child(turbo)
	cheat_ui.turbo = turbo
	fast.add_child(_cheat_label("Ускоряется там же, где ускоряет сам Weltall: бой, поле (и сценки на нём), карта мира; ролики, меню и экран итогов боя идут как есть. Звук идёт в своём темпе: музыка не ускоряется, звуки игры звучат чаще.", Color(0.7, 0.7, 0.75), 1140))
	var win := HBoxContainer.new()
	win.add_theme_constant_override("separation", 10)
	fast.add_child(win)
	cheat_ui.win = _cheat_button(win, "Победить в бою (F4)", func(): _cheat("win"))
	cheat_ui.win_label = _cheat_label("", Color(1.0, 0.8, 0.5))
	win.add_child(cheat_ui.win_label)
	fast.add_child(_cheat_label("Победа — по правилам самой игры: враги падают, игра сама даёт опыт, деньги и находки и показывает итоги. В сюжетном бою исход ведёт сценарий.", Color(0.7, 0.7, 0.75), 1140))

	# The items: any entry of the disc's lists, its count set.
	var items := VBoxContainer.new()
	items.add_theme_constant_override("separation", 10)
	tabs.add_child(items)
	tabs.set_meta("ui_ru_items", ["Партия и деньги", "Быстрая игра", "Предметы"])
	_relabel(tabs)
	cheat_ui.items_note = _cheat_label("", Color(1.0, 0.8, 0.5), 1140)
	items.add_child(cheat_ui.items_note)
	var pick := HBoxContainer.new()
	pick.add_theme_constant_override("separation", 10)
	items.add_child(pick)
	var kind := OptionButton.new()
	kind.set_meta("ui_ru_items", ITEM_LISTS)
	for text in ITEM_LISTS:
		kind.add_item(_t(text))
	pick.add_child(kind)
	cheat_ui.item_kind = kind
	var item := OptionButton.new()
	item.custom_minimum_size.x = 420
	item.fit_to_longest_item = false
	pick.add_child(item)
	cheat_ui.item = item
	pick.add_child(_cheat_label("Сколько:", Color(1, 1, 1)))
	var count := SpinBox.new()
	count.max_value = 99
	pick.add_child(count)
	cheat_ui.item_count = count
	cheat_ui.item_set = _cheat_button(pick, "Установить", func():
		if item.selected >= 0:
			_cheat("item:%d:%d:%d" % [kind.selected, item.get_item_id(item.selected), int(count.value)]))
	kind.item_selected.connect(func(_index: int): _fill_cheat_items())
	item.item_selected.connect(func(index: int): count.value = item.get_item_metadata(index))
	items.add_child(_cheat_label("Названия — из таблиц диска (на обоих дисках английские). Предмет кладётся, как его кладёт сама игра: в ячейку с ним или в первую свободную, не больше 99.", Color(0.7, 0.7, 0.75), 1140))
	cheat_ui.items_held = _cheat_label("", Color(0.85, 0.85, 0.9), 1140)
	items.add_child(cheat_ui.items_held)
	_build_controls_tab(tabs)


## The Controls tab: each of the pad's 14 buttons with its key and its gamepad button (pressed: the next key or gamepad
## press taken for it, _capture_event), the left stick's analog movement and dead zone, the free view's switch and
## sensitivity; every change kept at once (_save_controls).
func _build_controls_tab(tabs: TabContainer) -> void:
	var page := HBoxContainer.new()
	page.add_theme_constant_override("separation", 24)
	tabs.add_child(page)
	tabs.set_meta("ui_ru_items", ["Партия и деньги", "Быстрая игра", "Предметы", "Управление"])
	_relabel(tabs)
	# The buttons scroll where the panel is too short for the 14 rows.
	var scroll := ScrollContainer.new()
	scroll.custom_minimum_size = Vector2(560, 0)
	scroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	scroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	scroll.follow_focus = true
	page.add_child(scroll)
	var grid := GridContainer.new()
	grid.columns = 3
	grid.add_theme_constant_override("h_separation", 12)
	grid.add_theme_constant_override("v_separation", 3)
	scroll.add_child(grid)
	for text in ["Кнопка PlayStation", "Клавиша", "Геймпад"]:
		grid.add_child(_cheat_label(text, Color(0.75, 0.85, 1.0)))
	cheat_ui.key_buttons = {}
	cheat_ui.pad_buttons = {}
	for name in PAD_ORDER:
		var label := _cheat_label(PAD_NAMES[name], Color(1, 1, 1))
		label.custom_minimum_size.x = 170
		grid.add_child(label)
		for kind in ["key", "pad"]:
			# Their faces are filled from the bindings (_fill_controls), not relabelled.
			var button := Button.new()
			button.custom_minimum_size.x = 170
			button.add_theme_font_size_override("font_size", 16)
			button.pressed.connect(func(): _start_capture(kind, name))
			grid.add_child(button)
			cheat_ui[kind + "_buttons"][name] = button
	# The options beside them, scrolling too where the window is small; the reset first, always in sight.
	var side_scroll := ScrollContainer.new()
	side_scroll.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	side_scroll.size_flags_vertical = Control.SIZE_EXPAND_FILL
	side_scroll.horizontal_scroll_mode = ScrollContainer.SCROLL_MODE_DISABLED
	side_scroll.follow_focus = true
	page.add_child(side_scroll)
	var side := VBoxContainer.new()
	side.add_theme_constant_override("separation", 6)
	side.size_flags_horizontal = Control.SIZE_EXPAND_FILL
	side_scroll.add_child(side)
	var reset := _cheat_button(side, "Всё по умолчанию", func():
		capture = {}
		key_of.clear()
		pad_of.clear()
		raw_pad_of.clear()
		_default_tables(key_of, pad_of, raw_pad_of)
		analog_move = false
		stick_dead_zone = STICK_DEAD_ZONE
		mouse_camera = false
		view_dragging = false
		view_level = VIEW_LEVEL_DEFAULT
		_save_controls()
		_fill_controls()
		_controls_note(_t("Управление возвращено по умолчанию")))
	reset.size_flags_horizontal = Control.SIZE_SHRINK_BEGIN
	cheat_ui.controls_note = _cheat_label("", Color(1.0, 0.85, 0.35), 520)
	side.add_child(cheat_ui.controls_note)
	side.add_child(_controls_help("Клавиши F1–F9, F11, Esc, Tab и пробел заняты оболочкой. Клавиша или кнопка, уже занятая другой кнопкой, меняется с ней местами."))
	cheat_ui.pad_label = _controls_help("")
	side.add_child(cheat_ui.pad_label)
	var analog := CheckButton.new()
	_ui_text(analog, "Аналоговое движение левым стиком (скорость по наклону, как у DualShock)")
	analog.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
	analog.custom_minimum_size.x = 520
	analog.toggled.connect(func(on: bool):
		analog_move = on
		_save_controls())
	side.add_child(analog)
	cheat_ui.analog = analog
	cheat_ui.dead_zone = _controls_slider(side, "Мёртвая зона стика:", 0.2, 0.9, 0.05, func(value: float):
		stick_dead_zone = value
		_save_controls())
	side.add_child(_controls_help("Наклон левого стика, с которого он нажимает стрелку (меньше — герой трогается от лёгкого наклона)."))
	var camera_switch := CheckButton.new()
	_ui_text(camera_switch, "Камера мышью и правым стиком")
	camera_switch.toggled.connect(func(on: bool):
		mouse_camera = on
		view_dragging = false
		_save_controls())
	side.add_child(camera_switch)
	cheat_ui.mouse_camera = camera_switch
	cheat_ui.sensitivity = _controls_slider(side, "Чувствительность камеры:", 1, 10, 1, func(value: float):
		view_level = int(value)
		_save_controls())
	side.add_child(_controls_help("Правая кнопка мыши зажата — поворот, колесо — ближе и дальше, средняя кнопка — вид как был; правый стик — поворот и приближение, R3 — вид как был. На поле и на карте мира, пока герой в ваших руках (в бою, в меню и в роликах — вид самой игры). Стрелки поворачиваются вместе с видом."))


## A grey line of help on the Controls tab, a size smaller than the panel's ("": one filled later).
func _controls_help(text: String) -> Label:
	var label := _cheat_label(text, Color(0.7, 0.7, 0.75), 520)
	label.add_theme_font_size_override("font_size", 16)
	return label


## A slider of the Controls tab with its name and its value beside it; returns the slider (its value label as meta).
func _controls_slider(parent: Control, text: String, low: float, high: float, step: float, changed: Callable) -> HSlider:
	var row := HBoxContainer.new()
	row.add_theme_constant_override("separation", 10)
	parent.add_child(row)
	var label := _cheat_label(text, Color(1, 1, 1))
	label.custom_minimum_size.x = 250
	row.add_child(label)
	var slider := HSlider.new()
	slider.min_value = low
	slider.max_value = high
	slider.step = step
	slider.custom_minimum_size = Vector2(200, 24)
	slider.size_flags_vertical = Control.SIZE_SHRINK_CENTER
	row.add_child(slider)
	var shown := Label.new()
	shown.custom_minimum_size.x = 50
	row.add_child(shown)
	slider.set_meta("shown", shown)
	slider.set_meta("format", "%d" if step >= 1.0 else "%.2f")
	slider.value_changed.connect(func(value: float):
		shown.text = slider.get_meta("format") % value
		changed.call(value))
	return slider


## The Controls tab filled from the bindings: each button's key and gamepad binding (of the first gamepad connected: a pad
## Godot's database knows, or one it does not), the one waiting for a press marked, the switches and sliders.
func _fill_controls() -> void:
	if not cheat_ui.has("key_buttons"):
		return
	var pads: Array = Input.get_connected_joypads() if pads_read else []
	var known: bool = pads.is_empty() or Input.is_joy_known(pads[0])
	var table: Dictionary = pad_of if known else raw_pad_of
	for name in PAD_ORDER:
		var waiting: String = capture.get("kind", "") if capture.get("name", "") == name else ""
		cheat_ui.key_buttons[name].text = _t("нажмите…") if waiting == "key" else OS.get_keycode_string(key_of[name])
		cheat_ui.pad_buttons[name].text = _t("нажмите…") if waiting == "pad" else _pad_text(table[name], known)
	if pads.is_empty():
		cheat_ui.pad_label.text = _t("Геймпад не подключён: показаны кнопки геймпада из базы Godot (раскладка Xbox)")
	else:
		cheat_ui.pad_label.text = (_t("Геймпад: %s") if known else _t("Геймпад: %s (его нет в базе Godot: кнопки по номерам)")) % Input.get_joy_name(pads[0])
	cheat_ui.analog.set_pressed_no_signal(analog_move)
	cheat_ui.mouse_camera.set_pressed_no_signal(mouse_camera)
	for entry in [[cheat_ui.dead_zone, stick_dead_zone], [cheat_ui.sensitivity, view_level]]:
		var slider: HSlider = entry[0]
		slider.set_value_no_signal(entry[1])
		slider.get_meta("shown").text = slider.get_meta("format") % slider.value


## A gamepad binding as the tab shows it: a known pad's button by its layout's name, a trigger, else by its number (in
## English for the log and the frame report).
func _pad_text(binding: int, known: bool, english := false) -> String:
	var button_line: String = "button %d" if english else _t("кнопка %d")
	if binding >= AXIS_BINDING:
		var axis := binding - AXIS_BINDING
		if known and axis == JOY_AXIS_TRIGGER_LEFT:
			return "LT"
		if known and axis == JOY_AXIS_TRIGGER_RIGHT:
			return "RT"
		return ("axis %d" if english else _t("ось %d")) % axis
	if known or RAW_DIRECTIONS.has(binding):
		return KNOWN_PAD_NAMES.get(binding, button_line % binding)
	# An unknown pad's buttons are printed on it from 1.
	return button_line % (binding + 1)


## A line under the tab's title (what the last press did), printed too.
func _controls_note(text: String) -> void:
	print("xeno: controls note ", text)
	if cheat_ui.has("controls_note"):
		cheat_ui.controls_note.text = text


## A button of the tab pressed: the next key (or gamepad press) is taken for that pad button.
func _start_capture(kind: String, name: String) -> void:
	capture = {"kind": kind, "name": name}
	_fill_controls()
	_controls_note((_t("%s: нажмите клавишу (Esc — отмена)") if kind == "key" else _t("%s: нажмите кнопку или курок геймпада (Esc — отмена)")) % _t(PAD_NAMES[name]))


## An event while the tab waits for a press: Esc cancels; a key (waiting for a key), a gamepad button or a trigger pushed
## past half (waiting for the gamepad) is bound. Returns whether the event is the tab's (kept from the panel's controls):
## every key and gamepad event while it waits, the mouse's not.
func _capture_event(event: InputEvent) -> bool:
	var name: String = capture.name
	if event is InputEventKey:
		if not event.pressed or event.echo:
			return true
		var key: int = event.physical_keycode
		if key == KEY_ESCAPE:
			capture = {}
			_fill_controls()
			_controls_note(_t("Отменено"))
		elif capture.kind == "key":
			_bind_key(name, key)
		return true
	if event is InputEventJoypadButton:
		if capture.kind == "pad" and event.pressed:
			_bind_pad(name, event.button_index, Input.is_joy_known(event.device))
		return true
	if event is InputEventJoypadMotion:
		var known := Input.is_joy_known(event.device)
		# A trigger (any axis but the left stick's on a pad Godot does not know); the sticks are the directions.
		var trigger: bool = event.axis in [JOY_AXIS_TRIGGER_LEFT, JOY_AXIS_TRIGGER_RIGHT] if known else event.axis > JOY_AXIS_LEFT_Y
		if capture.kind == "pad" and trigger and event.axis_value > 0.6:
			_bind_pad(name, AXIS_BINDING + event.axis, known)
		return true
	return false


## A key bound to a pad button: a reserved one refused; one another button had changes places with this one's.
func _bind_key(name: String, key: int) -> void:
	capture = {}
	if key in RESERVED_KEYS or key == KEY_NONE:
		_fill_controls()
		_controls_note(_t("Клавиша %s занята оболочкой (F1–F9, F11, Esc, Tab, пробел): выберите другую") % OS.get_keycode_string(key))
		return
	var other: Variant = key_of.find_key(key)
	var note := _t("%s: клавиша %s") % [_t(PAD_NAMES[name]), OS.get_keycode_string(key)]
	if other != null and other != name:
		key_of[other] = key_of[name]
		note = _t("%s: клавиша %s; она была у кнопки «%s», та получила %s") % [_t(PAD_NAMES[name]), OS.get_keycode_string(key), _t(PAD_NAMES[other]), OS.get_keycode_string(key_of[other])]
	key_of[name] = key
	_save_controls()
	_fill_controls()
	_controls_note(note)


## A gamepad press bound to a pad button, in the table of its kind of pad; one another button had changes places.
func _bind_pad(name: String, binding: int, known: bool) -> void:
	capture = {}
	var table: Dictionary = pad_of if known else raw_pad_of
	var other: Variant = table.find_key(binding)
	var note := _t("%s: геймпад %s") % [_t(PAD_NAMES[name]), _pad_text(binding, known)]
	if other != null and other != name:
		table[other] = table[name]
		note = _t("%s: геймпад %s; это было у кнопки «%s», та получила %s") % [_t(PAD_NAMES[name]), _pad_text(binding, known), _t(PAD_NAMES[other]), _pad_text(table[other], known)]
	table[name] = binding
	_save_controls()
	_fill_controls()
	_controls_note(note)


## A label of the panel (its text in Russian, shown in the shell's language; "": one filled later); with a width, wrapped
## within it.
func _cheat_label(text: String, color: Color, width := 0) -> Label:
	var label := Label.new()
	if not text.is_empty():
		_ui_text(label, text)
	label.add_theme_color_override("font_color", color)
	if width > 0:
		label.autowrap_mode = TextServer.AUTOWRAP_WORD_SMART
		label.custom_minimum_size.x = width
	return label


func _cheat_button(parent: Control, text: String, pressed: Callable) -> Button:
	var button := Button.new()
	_ui_text(button, text)
	button.pressed.connect(pressed)
	parent.add_child(button)
	return button


## The panel filled from the game as it is now (core.cheat_state): what cannot be done here and now is greyed out.
func _fill_cheat_panel() -> void:
	var state := core.cheat_state()
	var edit: bool = state.can_edit
	cheat_ui.party_note.text = "" if edit else _t("Сейчас менять нельзя: уровни, приёмы, HP/EP, деньги, предметы и гиры меняются только на поле и на карте мира (в бою у партии свои копии, итоги боя перепишут их).")
	cheat_ui.party_note.visible = not edit
	# A hero's button with the keyboard's focus keeps it over the rows built anew (by its place among them).
	var focused := get_viewport().gui_get_focus_owner()
	var focus_at := -1
	var old_buttons: Array = cheat_ui.get("hero_buttons", [])
	if focused != null:
		focus_at = old_buttons.find(focused)
	cheat_ui.hero_buttons = []
	for child in cheat_ui.heroes.get_children():
		cheat_ui.heroes.remove_child(child)
		child.queue_free()
	var gears := PackedStringArray()
	for hero in state.party:
		var row := HBoxContainer.new()
		row.add_theme_constant_override("separation", 10)
		cheat_ui.heroes.add_child(row)
		var info := _cheat_label("", Color(1, 1, 1), 660)
		info.text = _t("%s — уровень %d (эфирный %d)\nопыт %d, до следующего %d · эфирный опыт %d, до следующего %d\nHP %d/%d   EP %d/%d   атака %d, защита %d, ловкость %d, эфир %d, эф. защита %d, точность %d, уклонение %d") % [
			hero.name, hero.level, hero.ether_level, hero.exp, hero.exp_next, hero.ether_exp, hero.ether_next, hero.hp, hero.max_hp, hero.ep, hero.max_ep,
			hero.attack, hero.defense, hero.agility, hero.ether, hero.ether_defense, hero.hit, hero.evade] + "\n" + _deathblows_line(hero)
		row.add_child(info)
		var buttons := GridContainer.new()
		buttons.columns = 2
		row.add_child(buttons)
		var id: int = hero.id
		for entry in [["+1 уровень", "level:%d:1" % id], ["+10 уровней", "level:%d:10" % id], ["+10 000 опыта", "exp:%d:10000" % id], ["HP и EP полностью", "fill:%d" % id], ["Выучить все приёмы", "deathblows:%d" % id]]:
			var command: String = entry[1]
			var button := _cheat_button(buttons, entry[0], func():
				var error := _cheat(command)
				if not error.is_empty():
					_show_note(_t("Не сделано: ") + _cheat_why(error)))
			button.disabled = not edit
			cheat_ui.hero_buttons.append(button)
		if hero.gear >= 0:
			gears.append(_t("%s: HP %d/%d, топливо %d/%d") % [hero.gear_name, hero.gear_hp, hero.gear_max_hp, hero.fuel, hero.max_fuel])
	if focus_at >= 0 and focus_at < cheat_ui.hero_buttons.size():
		cheat_ui.hero_buttons[focus_at].grab_focus.call_deferred()
	if state.party.is_empty():
		cheat_ui.heroes.add_child(_cheat_label("Партии нет (игра ещё не началась).", Color(0.8, 0.8, 0.8)))
	cheat_ui.deathblows_party.disabled = not edit or state.party.is_empty()
	cheat_ui.money_label.text = _t("Деньги: %d G") % state.gold
	cheat_ui.money_spin.value = state.gold
	for control in [cheat_ui.money_spin, cheat_ui.money_set, cheat_ui.money_add, cheat_ui.gears, cheat_ui.item_kind, cheat_ui.item, cheat_ui.item_count, cheat_ui.item_set]:
		if control is SpinBox:
			control.editable = edit
		else:
			control.disabled = not edit
	cheat_ui.gears_label.text = _t("Гиры партии: ") + (", ".join(gears) if not gears.is_empty() else _t("у партии сейчас нет гиров")) + "."
	cheat_ui.encounters.set_pressed_no_signal(state.encounters_off)
	cheat_ui.turbo.selected = {1: 0, 2: 1, 4: 2}.get(turbo_always, 0)
	cheat_ui.win.disabled = not state.can_win
	cheat_ui.win_label.text = (_t("Бой: врагов на ногах %d") % state.enemies_left) if state.can_win else _t("Исход боя уже решён" if state.in_battle else "Сейчас не бой")
	cheat_ui.items_note.text = "" if edit else _t("Сейчас менять нельзя: только на поле и на карте мира.")
	cheat_ui.items_note.visible = not edit
	_fill_cheat_items()
	var held := PackedStringArray()
	for entry in state.items:
		held.append("%s ×%d" % [entry[1], entry[2]])
	cheat_ui.items_held.text = _t("В сумке (предметы): ") + (", ".join(held) if not held.is_empty() else _t("пусто"))
	_fill_controls()


## A hero's Deathblows in a line: how many of its list are learned, the next the game's routine would teach and the level it
## asks, how many the story has yet to open (the 7-AP tier).
func _deathblows_line(hero: Dictionary) -> String:
	var line := _t("приёмы: %d из %d") % [hero.deathblows_learned, hero.deathblows_total]
	if hero.deathblows_total == 0:
		return _t("приёмов у героя нет (бой их не учит)")
	var next := ""
	var closed := 0
	for entry in hero.deathblows:
		if entry[2]:
			continue
		if not entry[5]:
			closed += 1
		elif next.is_empty():
			next = _t("%s — с ур. %d") % [entry[1], entry[3]]
	if not next.is_empty():
		line += _t("; следующий: ") + next
	if closed > 0:
		line += _t("; ещё %d (7 AP) откроет сюжет") % closed
	return line + _t("; AP за ход %d") % hero.ap


## The item list of the chosen kind: every entry the disc names, how many are held (the count's spin box starts there).
func _fill_cheat_items() -> void:
	var item: OptionButton = cheat_ui.item
	var keep := item.get_item_id(item.selected) if item.selected >= 0 else -1
	item.clear()
	for entry in core.cheat_items(cheat_ui.item_kind.selected):
		item.add_item(_t("%s (есть %d)") % [entry[1], entry[2]], entry[0])
		item.set_item_metadata(item.item_count - 1, entry[2])
	if item.item_count > 0:
		var index := maxi(item.get_item_index(keep), 0) if keep >= 0 else 0
		item.select(index)
		cheat_ui.item_count.value = item.get_item_metadata(index)


func _exit_tree() -> void:
	_close_hd_log()
