# Xenogears HD

A fan mod: Xenogears (PlayStation, 1998) in high resolution, with redrawn characters.

There are no game images here and there never will be — you need an image of your own disc. Xenogears belongs to Square Enix. This is a free fan work with no connection to the rights holder.

Русская версия: [README.ru.md](README.ru.md)

![Xenogears HD: a scene in the game](docs/img/screenshot_party_2.1.png)

## Video

[![Xenogears HD: Original, Version 1, Version 2.0](https://img.youtube.com/vi/1IULImtodIY/maxresdefault.jpg)](https://www.youtube.com/watch?v=1IULImtodIY)

[Original, Version 1, Version 2.0](https://www.youtube.com/watch?v=1IULImtodIY): six scenes of the game, each shown as the original, then the first version, then 2.0 (1.5 minutes)

## How to run it

### Step 1. Download the build

Open the [Releases](../../releases) page. In the top release, in the **Assets** list, download `XenogearsHD_portable_nopack.zip` (90 MB). You do not need "Source code".

Unpack the archive anywhere. A folder named `XenogearsHD` appears — that is the game.

### Step 2. Download the HD pack

Download `XenogearsHD_pack.zip` (18.6 GB): [direct link](https://pub-7ca2f046a4e84bbf8186e1c2ee412ace.r2.dev/v2.1/XenogearsHD_pack.zip), or the mirror on [Google Drive](https://drive.google.com/drive/folders/1wATdKORHMvlJCTB3GWHqCixVP2y-ybcJ?usp=sharing) (Drive stops downloads for a day when a file is downloaded too often). It is not on GitHub: it is too big.

Since 1.9 the pack is one archive with everything in it: the HD pictures, the characters' and monsters' frames redrawn whole, and the ground of the field, the battles and the world map without seams. **Do not unpack it.** Put `XenogearsHD_pack.zip` as it is into the `XenogearsHD` folder from step 1, next to `Play.cmd` (or into its `pack` folder). The game reads it in place: no unpacking, no waiting on the first run. Keep the game and the pack on an SSD: the pictures are read while you play, and from a hard disk the game can stutter badly.

```
XenogearsHD\
    Play.cmd                <- starts the game
    Games\                  <- your disc image goes here (step 3)
    XenogearsHD_pack.zip    <- the HD pack, as downloaded
    ...
```

**If you have the HD pack of 2.0, you do not need to download it again.** Take the program of 2.1 (step 1) and the patch [`frames_fix_2.zip`](https://pub-7ca2f046a4e84bbf8186e1c2ee412ace.r2.dev/v2.1/frames_fix_2.zip) (110 MB). Put the patch as it is, not unpacked, into the `data` folder inside `XenogearsHD`; the pack of 2.0 stays where it is. The result is the same as with the new pack. The new pack does not need the patch.

**You play in Atlas, or want to update the pack 2.0 itself?** Take the [update (67 MB)](https://pub-7ca2f046a4e84bbf8186e1c2ee412ace.r2.dev/v2.1/XenogearsHD_pack_update_2.0_to_2.1.zip) instead of the patch: unpack it, close the game and drag `XenogearsHD_pack.zip` onto `UPDATE.cmd` (Windows). The pack becomes 2.1; the patch is then not needed.

**If you have a pack older than 2.0** (1.9 and before): download the new one and put it in place of the old file. A `pack` folder unpacked for 1.8 is left unused; you may delete it to free the disk. Do not unpack the new archive: unpacked, it has no whole frames and no ground (characters in pieces, seams on the ground), and the game says so with a line over the picture.

**If you prefer the characters of the first version:** 1.9.2 is still available. Take the program from the [1.9.2 release](https://github.com/Vermili0n/xenogears-hd/releases/tag/1.9.2) and its own HD pack, `XenogearsHD_pack.zip` (18.5 GB): [direct link](https://pub-7ca2f046a4e84bbf8186e1c2ee412ace.r2.dev/v1.9/XenogearsHD_pack.zip). Keep it in a separate folder from 2.1: both packs have the same file name.

SHA-256 of the archive: `d6d884c644fb789274dcb9e44748b30eccd5822e3de3624d9108899e3cabb98c`

### Step 3. Add your disc image

Put an image of your own disc 1 into the `Games` folder (BIN + CUE or CHD). Disc 2 goes there too; it is needed at the end of the first one.

### Step 4. Run `Play.cmd`

You need Windows 10 or 11 and a video card with Vulkan or DirectX 12. Nothing has to be installed. The keys are below; the rest is in `README.txt` inside the build. Building from source: [docs/BUILD.md](docs/BUILD.md).

## New in 2.1

- **Fei redrawn once more,** in one style through walking, running, battles and scenes. New frames also for Citan (battles, with and without the sword), Elly's battle stance, Bart, Kim and the grown Abel.
- **Fixed:** the soles of the shoes are no longer cut by the floor when the camera is near.
- **A little faster on heavy maps:** two changes by thousandwheels-coder ([issue #18](https://github.com/Vermili0n/xenogears-hd/issues/18)).
- **Running with the stick:** a light push walks, a firm one runs. Off by default: F1 → Controls → Analog movement ([issue #16](https://github.com/Vermili0n/xenogears-hd/issues/16)).
- **A small patch instead of the whole pack** for those who have the pack of 2.0: see step 2.

## New in 2.0

- **Redrawn characters.** The party, the story's characters, NPCs, the enemies fought on foot and the gears' sprites. (The 3D gears of the gear battles are the game's own models, as before.)
- **Your own controls.** F1 → Controls: every button of the pad on a key and a gamepad button of your choice, walking and running by how far the stick is pushed, the stick's dead zone.
- **The camera with the mouse.** Off by default, turned on in F1 → Controls: hold the right button to turn, the wheel zooms, the middle button puts the view back; the right stick does the same. On the field and the world map, while you control the hero.
- **Fixed:** doors and gates open on the screen; people sit at tables and in chairs, not on top of them; Deathblows, dashes and thrown figures are drawn as whole pictures; holograms are see-through; hanging signs sway smoothly; lines between the ground's tiles seen from afar are gone; the old pictures no longer flash by as a character starts to run; the game keeps within the video memory instead of crashing; the F4 cheat in a battle's menu and the F6 report no longer freeze it.
- **The Russian translation with Japanese voices** (the FULL UNDUB discs, Ver. 1.1) starts now; asked for by ustal060718-coder ([issue #9](https://github.com/Vermili0n/xenogears-hd/issues/9)) and alexandrage ([issue #10](https://github.com/Vermili0n/xenogears-hd/issues/10)). The controls and the mouse camera were asked for by Erridian ([issue #11](https://github.com/Vermili0n/xenogears-hd/issues/11)).
- **A new HD pack: download it again.** The 1.9 pack does not have the new drawings.

## New in 1.9.2

- Bug fixes: recoloured characters without patches on faces and clothes, no grey boxes after a map change, Elly's hair and the soldiers' faces in battle fixed. The HD pack is the same as 1.9's.

## New in 1.9.1

- **Japanese voices from the common undub.** `Play.cmd voices=ja` now finds the most common undub ("UNDUB 2.0") by what is on the disc: a disc of the American program whose battle voices are not the English ones. Before, it was skipped and the voices stayed English without a word (reported by [SumikaKagami](https://github.com/SumikaKagami) in [issue #6](https://github.com/Vermili0n/xenogears-hd/issues/6)).
- **The movies keep the Russian text.** With `voices=ja` every movie plays the Russian disc's picture, with its subtitles burned in, over the undub's Japanese sound.
- **A line when no undub is found.** If `voices=ja` finds no Japanese voice disc in `Games`, a line over the game says so.
- The HD pack is the same as 1.9's: no new download.

## New in 1.9

- **Whole frames.** The characters, crowds, monsters and gears are drawn from frames redrawn whole, instead of pieces cut along the game's grid: no seams inside a sprite. 45,176 of the 47,889 sprite frames the game has have such a picture.
- **The ground without seams.** The floors and walls of the field maps and battle stages, and the land of the world map, are drawn from pictures sewn of the pack's tiles, so the borders between tiles are gone. Hand-made borders (a door, a well's lid) stay sharp.
- **One archive.** The pack, the whole frames and the ground are one zip that the game reads in place (see step 2).
- **Japanese or English voices with the Russian text.** `Play.cmd voices=ja` takes the movies' and battles' voices from the undub's discs (put them into `Games` next to the Russian ones), `voices=en` from the American discs. Since 1.9.1 the common "UNDUB 2.0" is found by its content, the undub Weltall knows by name as before (a patch by thousandwheels-coder; we have tested UNDUB 2.0, not that one). The movies keep the Russian picture with its subtitles over the Japanese sound. If no undub is found, the game says so.
- **Movie subtitles as their own layer**, drawn over the HD video as well as over the game's own movie picture.

## Android

There is a native Android port, made and maintained by [thousandwheels-coder](https://github.com/thousandwheels-coder): [xenogears-hd-android](https://github.com/thousandwheels-coder/xenogears-hd-android). It is an arm64 APK with on-screen touch controls, it reads the HD pack straight from its zip and has a compass for ultra-wide screens. You need an arm64 phone with 8 GB of RAM or more. As here, no game files are included: you bring your own disc image.

Download it from [that repository's Releases](https://github.com/thousandwheels-coder/xenogears-hd-android/releases); the setup steps are in its `android/README_ANDROID.md`. I do not build or test the Android version myself, so questions about it are best asked there.

The same author also makes a version for the **Steam Frame** headset: it runs on the headset itself, without a PC, and shows the game in stereo 3D. It is a pre-release for now; look for the tags with `steamframe` on [the same Releases page](https://github.com/thousandwheels-coder/xenogears-hd-android/releases).

## HD movies

The game's movies can be replaced by HD ones too. [Nicleox](https://github.com/Nicleox) made a tool for it: [xenogears-hd-fmv](https://github.com/Nicleox/xenogears-hd-fmv). It takes the 29 movies of both discs from your own disc images, upscales them 4 times (1280×896) and writes them where the game looks for replacement movies; the game then plays them in step with its own movie, and the movie subtitles, on the discs that have them, are drawn over them. By its author's numbers it takes about 40 minutes on an RTX 4090 laptop and about 830 MB of disk. As here, no game files are in that repository: the movies are made from your own discs.

The steps are in that repository's README. I have not run the tool myself, so questions about it are best asked there ([issue #8](https://github.com/Vermili0n/xenogears-hd/issues/8) is where it was announced).

## Controls

| Key | What it does |
|---|---|
| Arrows | move |
| X / Z / A / S | cross / circle / square / triangle |
| Enter / Backspace | Start / Select |
| Q, W / E, R | L1, R1 / L2, R2 |
| Tab (hold) | the game runs 4 times faster |
| F1 | cheat panel |
| F2 | light and shadows on / off |
| F3 | HD textures: all / scenery only (the characters in their original pixels) / off |
| F4 | win the current battle |
| F5 / F9 | quick save / quick load |
| F6 | frame report (a screenshot, the frame's data and a save in the `reports` folder) |
| F7 | dark places brighter: off / weak / stronger |
| F8 | battle flashes: as in the game / weak / off |
| F11 | full screen / window |

A gamepad works: A / B / X / Y are cross / circle / square / triangle, LB / RB are L1 / R1, the triggers are L2 / R2, Start / Back are Start / Select.

These are the keys the game starts with. The **Controls** tab of the F1 panel puts each button on another key or gamepad button, and turns on the camera with the mouse and the right stick: hold the right button to turn, the wheel zooms, the middle button (R3) puts the view back.

The mod's own lines — the F1 panel, the notes over the game, the black window that checks the discs before the start — are in English or Russian; the game's text is the one on your disc. The language is chosen by itself: Russian with the Russian disc or a Russian Windows, English otherwise. The **Language / Язык** button on the F1 panel switches it in the game, and the game remembers the choice; from a command prompt, `Play.cmd ui=en` or `Play.cmd ui=ru` sets it for that run.

## Why I did this

I first met Xenogears as a teenager, and the depth of its story struck me. I can't say I have played many JRPGs, but I consider this game's story one of the best in the genre.

Back then I didn't care about the graphics. Now, with AI tools around, I thought: why not try to give the game a second wind. I think something came of it. It is not perfect — it never could be.

As a test I played the game through, from the start to the credits. And I enjoyed it: it was a pleasure to watch familiar characters drawn in more detail.

## Thank you to the author of Weltall

This mod is not an emulator. The game runs on top of the open-source core [Weltall](https://github.com/Roman215/Weltall), which re-implements the logic of Xenogears. The core is not my work. Without it none of this would exist, and I want to say so at the top rather than in small print at the bottom.

Thanks to [switchtengoku-ux](https://github.com/switchtengoku-ux) for the idea behind the whole frames of 1.9, a sprite's frame redrawn whole and shown in place of the game's pieces, and for showing in their own redraw of the characters what is possible and how it should be done: without that there would be no redrawn characters in 2.0 ([issue #2](https://github.com/Vermili0n/xenogears-hd/issues/2)). The drawings and the code here are our own.

Thanks to the Godot team as well: the shell is built on it.

Thanks to [thousandwheels-coder](https://github.com/thousandwheels-coder) for the sun shadow fixes (characters' shadows start at their feet, walls and roofs keep their shadows as the camera turns) and for the reader that plays the HD pack straight from its zip, both sent in [issue #6](https://github.com/Vermili0n/xenogears-hd/issues/6), for the patches that recognise the undub's discs and draw the movie subtitles over the HD video (issues [#6](https://github.com/Vermili0n/xenogears-hd/issues/6) and [#7](https://github.com/Vermili0n/xenogears-hd/issues/7)), and for the [Android port](https://github.com/thousandwheels-coder/xenogears-hd-android). Thanks to [Hyunkoz](https://github.com/Hyunkoz) for reporting the movie subtitles missing on the undub's discs ([issue #7](https://github.com/Vermili0n/xenogears-hd/issues/7)), to [Nicleox](https://github.com/Nicleox) for the work on the HD movies ([issue #8](https://github.com/Vermili0n/xenogears-hd/issues/8)) and to [SumikaKagami](https://github.com/SumikaKagami) for asking for the Japanese voices.

## What is here

- **The port.** A Godot shell and a bridge to the Weltall core, with our patches to the core.
- **The HD texture pack.** Redrawn sprites of the heroes, story characters, townspeople, gears and enemies, portraits, interface elements; improved scene textures. It began as a texture pack for RetroArch (the Beetle PSX HW core); in its present form (`.bc7` files) the stock core does not read it — see `sprites/bc7`.
- **The sources of everything.** The port, the checking tools and the whole pipeline the sprites were drawn with.

The scene textures come from a pack I bought several years ago from a private person; I no longer remember the author's name. If you recognise your work, write to me and I will credit you.

## What works

- The game can be played to the end, both discs.
- 3D scenes at screen resolution, sprites and interface from the HD pack, optional light and shadows.
- The language is the one on your disc: the American release and the Russian fan translation are supported.
- Quick saves, turbo, a cheat panel, brightening of dark scenes, battle flashes that can be weakened or turned off — the keys are in [Controls](#controls).
- The F6 key makes a "frame report": a screenshot, the data of that frame and a save in one folder. Most of the bugs were found with this tool, and it is the handy way to report new ones.

## What did not work out

Plainly:

- Not everything was redrawn well. Bart, for one, turned out to be hard: his trousers are wider than in the official art.
- Some sprites may be off in colour: the same character can come out in slightly different shades from frame to frame.
- A few characters and scenes stay in their original pixels or keep the older drawings, and most objects are not redrawn.
- I played the game through on the new drawings, both discs, and fixed what I saw. Not every townsperson and side scene was looked at. If somewhere a character is in pieces, the ground has a seam or a black patch shows, press F6 there and attach the report folder to an issue.
- Some sprite frames cannot be built whole from the disc's data and are drawn in pieces.
- The sea's surf on the world map stays soft: the pack has no full set of its animated tiles.
- The sun's shadows keep hard edges.
- Text that is part of pictures (menus, the battle ring, the title) is in English.
- I played the game on the Russian translation's discs. The American discs were played far less, and the second American disc was not tried at all.
- The "find by content" index is not published: it holds the game's own sprite data. In its place there is a table of names, `data/sprite_alias_table.csv` (210 lines of hashes and file names of the pack; the figures below are of its first 146). It was recorded from the index on my runs: every map from a new game and from one point of the story, about a hundred of my saves through the whole game, every frame of the party's sprites. There it gives the same picture as the index: on the maps from a new game, sprite pieces left in pixels go from 1653 to 507, in my saves from 6931 to 1980, and 2163 of 2170 hero frames are fully HD (2093 without it). In places the table was not made from it finds less: in a check on places left out of it, about two thirds of what the index finds. So small pilots in gears and some frames of Billy, Rico, Emeralda and Chuchu may stay in pixels where I did not pass. To add a line: start the game from a command prompt as `Play.cmd alias_record=record.csv` (the file appears in the build's folder), take a line with `?` from it, put the name of a pack file in place of `?` and add the line to the table. The table's header says what each column is.
- It was tested on one computer.

I have neither the strength nor the wish to keep improving it. That is why I am publishing everything as it is, sources included. What to fix and whether to fix it is for each of you to decide; the rough spots we know of are noted in [docs/HOW_IT_WORKS.md](docs/HOW_IT_WORKS.md).

## How it was made, and what AI has to do with it

I have nothing to hide: the main work was done by AI.

1. ChatGPT redrew the character art from the old originals.
2. From that art Nano Banana drew reference sheets of the characters.
3. On those and on the original sprites I trained a model of my own.
4. That model drew all the frames up to version 1.9. For 2.0 the characters were redrawn by an OpenAI image model, sheet by sheet, from the original sprites, posed dummies and the approved look of each character; what it got wrong was measured against the sprite and drawn again.
5. The lion's share of the rest — the port, the tools, the pipeline, the bug hunting — was done by Claude. I wrote the instructions and looked for bugs and drawing flaws together with it.

More about the pipeline: [docs/SPRITES.md](docs/SPRITES.md).

## What it cost

I did not keep exact count. Up to 1.9 it was roughly 500 dollars and two weeks of my time, I think; the redrawing for 2.0 came on top of that. A lot of that time went into finding the approach: how best to set it all up, from the RetroArch emulator to a port on Godot.

## Working with the sprites

- **To find a picture:** press F6 in the game. The frame report's `frame.txt` names the pack file of every sprite piece and interface element on the screen.
- **To look at it and change it:** `sprites/bc7/bc7_to_png.py` turns a pack file into a PNG. Edit it and put the PNG beside the original in the `pack` folder — the port takes a `.png` over a `.bc7` of the same name. Nothing has to be rebuilt.
- **To redraw whole characters:** the scripts in `sprites/` are the pipeline we used, as it is. They need your own extraction from your disc and your own model: the original sprites, the reference sheets and the trained weights are not published.

More: [sprites/bc7/README.md](sprites/bc7/README.md), [docs/SPRITES.md](docs/SPRITES.md).

## If you want to take it further

I hope this inspires someone, and perhaps you will make this game even better — I will only be glad.

And if what I have done dismays you, I ask your forgiveness.

Enjoy!

Verm

## Buy me a coffee

The mod is free and will stay free. If you would like to thank the author, a coffee is welcome:

USDT or TRX (Tron, TRC20): TKunB8DypdsH9s5CGaCTtTwGidbffz4iNH

## Rights

The code in this repository is under the MIT license (see `LICENSE`), except where `THIRD_PARTY.md` says otherwise; third-party parts and their licenses are listed there. Xenogears belongs to Square Enix. Neither the repository nor the build contains any files of the game.
