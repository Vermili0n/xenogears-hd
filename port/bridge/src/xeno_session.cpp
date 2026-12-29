#include "xeno_session.h"
#include "xeno_discs.h"
#include "xeno_pack_zip.h"
#include "xeno_translation.h"

#include "Foundation/Crc32.h"
#include "Foundation/LittleEndian.h"
#include "Foundation/Sha1.h"
#include "Battle/BattleCombatant.h"
#include "Battle/BattleContext.h"
#include "Battle/BattleEnd.h"
#include "Battle/BattleResult.h"
#include "Battle/BattleRuntime.h"
#include "Battle/Show/BattleObjectsFrame.h"
#include "Battle/Show/BattlePresentation.h"
#include "Battle/Show/BattleShowFrame.h"
#include "Battle/Show/BattleShowObjects.h"
#include "Battle/Show/BattleShowTransition.h"
#include "Battling/BattlingDrawing.h"
#include "Battling/BattlingFight.h"
#include "Field/EventInstructionSet.h"
#include "Field/FieldBackdrop.h"
#include "Field/FieldGearDrawing.h"
#include "Field/FieldSpriteModels.h"
#include "Field/FieldMap.h"
#include "Battle/BattleScene.h"
#include "Battle/Show/BattleStageFiles.h"
#include "Formats/Lzss.h"
#include "WorldMap/WorldMapScene.h"
#include "WorldMap/WorldMapTables.h"
#include "WorldMap/WorldMapDrawingTables.h"
#include "Game/BattleGameFiles.h"
#include "Game/BattleGameProgram.h"
#include "Game/BattlingGameProgram.h"
#include "Game/BootNotice.h"
#include "Game/CharacterSkills.h"
#include "Game/ChapterCardDrawing.h"
#include "Game/FieldMovie.h"
#include "Game/MovieProgram.h"
#include "Graphics/Mdec.h"
#include "Menu/MenuGameMenus.h"
#include "Menu/MenuProgram.h"
#include "Menu/MenuResources.h"
#include "Gears/GearCloth.h"
#include "Gears/GearPackets.h"
#include "Graphics/AffineBlend.h"
#include "Graphics/Texture.h"
#include "Menu/MenuDrawing.h"
#include "Field/FieldSprites.h"
#include "Game/FieldProgram.h"
#include "Graphics/Sprite.h"
#include "Graphics/SpriteDrawing.h"
#include "Game/GearPartTables.h"
#include "Game/KernelState.h"
#include "Game/OriginalSave.h"
#include "Game/SaveState.h"
#include "Game/SaveStore.h"
#include "Game/WorldMapProgram.h"
#include "Game/SaveLoad.h"
#include "Game/GameLoop.h"
#include "Game/GamePace.h"
#include "Game/GameSession.h"
#include "Game/GameState.h"
// The core's own layout of the game state's records (a header of its private sources, read only): where a character's and a
// gear's record lie, as every program of the core reads them.
#include "Game/GameStateLayout.h"
#include "Game/PsxRandom.h"
#include "Graphics/BeetleTextureNames.h"
#include "Graphics/TextureRegion.h"
#include "Media/CdImage.h"
#include "Media/DiscAssets.h"
#include "Media/DiscIdentification.h"
#include "Media/DiscModFiles.h"
#include "Media/GameFileIndex.h"
#include "Media/GameLibrary.h"
#include "Media/Iso9660.h"
#include "Media/PsxExecutable.h"
#include "Menu/MenuSaveCards.h"
#include "Menu/MenuStoreHint.h"
#include "Sound/GameSoundSession.h"
#include "Text/MesFontSheet.h"
#include "Text/MesResident.h"
#include "Text/MesText.h"
#include "Text/MessageTable.h"
#include "Sound/UnheardGameSound.h"
#include "Support/NewGameParty.h"
#include "Timing/PsxTiming.h"
#include "Timing/TickClock.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <set>
#include <sstream>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <unordered_set>

using namespace Weltall;

namespace Xeno
{
	namespace
	{
		constexpr float Untextured = 3.0f;
		constexpr float FlagRaw = 1.0f;
		constexpr float FlagSemi = 2.0f;
		constexpr float FlagSemiAll = 4.0f;
		/** The texels wrap in a texture window (C2: the window's offset, then the bits of a texel coordinate it replaces). */
		constexpr float FlagWindow = 8.0f;
		/**
		 * A scenery polygon the PS1 leaves undrawn this frame (the camera does not see it) given to Godot only as a shadow
		 * caster: main.gd's world shader keeps it in the sun's shadow pass and collapses it everywhere else (BuildWorld).
		 */
		constexpr float FlagShadowOnly = 16.0f;
		/** With FlagShadowOnly: its whole model is undrawn (drop bit 1: hidden by its script, or off screen); main.gd keeps it only with shadowcasters=2. */
		constexpr float FlagShadowModel = 32.0f;
		/**
		 * A battle's shadow (the game's black copy of a sprite flattened on the floor), drawn soft: main.gd's world shader
		 * darkens the floor by the share of opaque texels under the pixel, blended (Average's material), not in steps.
		 */
		constexpr float FlagSoftShadow = 64.0f;
		/**
		 * A sprite's piece (PushTextured's bSprite): where it is drawn from VRAM (no pack picture, or a part of it without
		 * one), main.gd's world shader draws the steps of its edges as slopes (vram.gdshaderinc, psx_smooth).
		 */
		constexpr float FlagSmooth = 128.0f;
		/**
		 * A world map terrain triangle of a dynamic cell drawn from VRAM under XENO_WORLD_GROUND (PushWorldChart): its tile's
		 * whole 16 x 16 texels across the cell (one past the last at the far edges), sampled bilinear in main.gd's world
		 * shader with the taps kept within the tile's texels (C2: the tile's first and last texel; a tap past an edge takes
		 * the edge's texel), so neither the atlas neighbours nor the tile's opposite edge (a thin line along the cell's
		 * border, as wrapping drew) shows; the texels, the animations and the palette's cycle and fog row stay VRAM's.
		 */
		constexpr float FlagTileSmooth = 256.0f;

		/**
		 * XENO_FLASH_COUNT=1 (for checks): what draws a colour over the whole screen, counted over the process and printed on
		 * stderr as it ends. Per game frame in battle: the fade layer the frame links, by who started it (an effect's script
		 * or the battle itself), its blend mode and whether its colour is black, and the frames the flashes' rule
		 * (FImpl::FlashShareOf) takes a share of; per 2D layer built for a game frame not built before, outside battle and in
		 * it: each untextured semi-transparent primitive over at least 95 % of its screen, by what runs and blend mode.
		 */
		struct FFlashCount
		{
			bool bOn = std::getenv("XENO_FLASH_COUNT") != nullptr;
			long long Frames = 0, BattleFrames = 0, FadeFrames = 0, RuleFrames = 0, RuleFramesBlack = 0, LayerBuilds = 0;
			/** [an effect's * 4 + mode][black]. */
			std::array<std::array<long long, 2>, 8> Fades{};
			/** "<what runs> mode <m>" -> primitives. */
			std::map<std::string, long long> Layers;

			~FFlashCount()
			{
				if (!bOn)
				{
					return;
				}
				std::fprintf(stderr, "flash count: game frames %lld, battle frames %lld, with the fade layer %lld; the flashes' rule %lld (colour not black) + %lld (black)\n",
					Frames, BattleFrames, FadeFrames, RuleFrames, RuleFramesBlack);
				for (std::size_t Kind = 0; Kind < Fades.size(); ++Kind)
				{
					if (Fades[Kind][0] + Fades[Kind][1] > 0)
					{
						std::fprintf(stderr, "flash count: battle fade %s mode %zu: %lld frames coloured, %lld black\n", Kind >= 4 ? "effect" : "battle", Kind & 3, Fades[Kind][0],
							Fades[Kind][1]);
					}
				}
				std::fprintf(stderr, "flash count: 2D layers built for a new game frame %lld\n", LayerBuilds);
				for (const auto& [What, Count] : Layers)
				{
					std::fprintf(stderr, "flash count: full-screen untextured semi-transparent 2D, %s: %lld\n", What.c_str(), Count);
				}
			}
		};
		FFlashCount FlashCount;

		/**
		 * XENO_PALETTE_COUNT=1 (for checks): an upload drawn again with the same texels under a palette that changed, counted
		 * over the process and printed on stderr as it ends (FImpl::PictureName): by where (program, map) and whether the
		 * picture found as the bridge finds it without the palette hold changed, was lost, was gained or stayed; the
		 * palette's distance over the colours the upload's texels use (the largest channel difference, 5-bit units) as a
		 * histogram; and the pictures the hold kept (per game frame and upload: how many, the largest distance held).
		 * XENO_PALETTE_EVENTS=<file>: each change of picture as a CSV line; XENO_PALETTE_LOG=<file>: every upload's lookup,
		 * once a game frame, as a CSV line.
		 */
		struct FPaletteCount
		{
			bool bOn = std::getenv("XENO_PALETTE_COUNT") != nullptr;
			std::FILE* Events = nullptr;
			std::FILE* Log = nullptr;
			/** "<where>|<changed|lost|gained|same>" -> [largest channel difference 0..31] -> events. */
			std::map<std::string, std::array<long long, 32>> Changes;
			/** "<where>" -> lookups held (a game frame and an upload each), the uploads held, the largest distance held [max, mean x 100]. */
			struct FHeld
			{
				long long Lookups = 0;
				std::set<std::pair<uint32, uint32>> Uploads;
				int LargestMax = 0, LargestMean100 = 0;
				std::array<long long, 32> ByMax{};
			};
			std::map<std::string, FHeld> Held;

			FPaletteCount()
			{
				if (const char* Path = std::getenv("XENO_PALETTE_EVENTS"))
				{
					Events = std::fopen(Path, "w");
					if (Events != nullptr)
					{
						std::fprintf(Events, "frame,where,caller,page_x,page_y,depth,clut_x,clut_y,upload,palette_before,palette_now,name_before,name_now,how_before,how_now,"
							"colours,changed_colours,max,mean,anchor_max,anchor_mean,held,shown\n");
					}
				}
				if (const char* Path = std::getenv("XENO_PALETTE_LOG"))
				{
					Log = std::fopen(Path, "w");
					if (Log != nullptr)
					{
						std::fprintf(Log, "frame,where,caller,page_x,page_y,depth,clut_x,clut_y,upload,palette,reduced,name,how,shown\n");
					}
				}
				bOn = bOn || Events != nullptr || Log != nullptr;
			}

			~FPaletteCount()
			{
				if (Events != nullptr)
				{
					std::fclose(Events);
				}
				if (Log != nullptr)
				{
					std::fclose(Log);
				}
				if (!bOn)
				{
					return;
				}
				for (const auto& [What, Histogram] : Changes)
				{
					long long Total = 0;
					std::string Bins;
					for (std::size_t Max = 0; Max < Histogram.size(); ++Max)
					{
						Total += Histogram[Max];
						if (Histogram[Max] != 0)
						{
							Bins += " " + std::to_string(Max) + ":" + std::to_string(Histogram[Max]);
						}
					}
					std::fprintf(stderr, "palette count: %s %lld; by largest channel difference%s\n", What.c_str(), Total, Bins.c_str());
				}
				for (const auto& [Where, Held] : Held)
				{
					std::string Bins;
					for (std::size_t Max = 0; Max < Held.ByMax.size(); ++Max)
					{
						if (Held.ByMax[Max] != 0)
						{
							Bins += " " + std::to_string(Max) + ":" + std::to_string(Held.ByMax[Max]);
						}
					}
					std::fprintf(stderr, "palette held: %s lookups %lld uploads %zu largest max %d mean %.2f; by largest channel difference%s\n", Where.c_str(),
						Held.Lookups, Held.Uploads.size(), Held.LargestMax, Held.LargestMean100 / 100.0, Bins.c_str());
				}
			}
		};
		FPaletteCount PaletteCount;

		/**
		 * XENO_FRAME_RECORD=<folder> (for a whole-frame redraw of the heroes' sprites): each distinct assembled frame of a
		 * sprite as the game draws it, once, as a line of <folder>/frames.jsonl (FImpl::RecordFrames). A frame is a battle
		 * drawer's sprite parts (EBattleShowDrawer::Sprite, the glyphs left out) or a field character's (its shadow left
		 * out), in the kernel's order (the PS1 draws the first part over the later ones); a frame already in the file (its
		 * key, the line's first field) is not written again, nor one seen before in this process. Read once as the DLL
		 * loads; unset, nothing is looked at.
		 */
		struct FFrameRecord
		{
			std::FILE* File = nullptr;
			std::unordered_set<uint64> Seen;
			long long Looked = 0, Written = 0, Known = 0;

			FFrameRecord()
			{
				const char* Folder = std::getenv("XENO_FRAME_RECORD");
				if (Folder == nullptr || *Folder == 0)
				{
					return;
				}
				std::error_code Error;
				std::filesystem::create_directories(Folder, Error);
				const std::filesystem::path Path = std::filesystem::path(Folder) / "frames.jsonl";
				// The keys of a file from runs before: appended to, never written twice.
				if (std::ifstream Before(Path); Before)
				{
					std::string Line;
					while (std::getline(Before, Line))
					{
						constexpr std::string_view Head = "{\"key\":\"";
						if (Line.size() >= Head.size() + 16 && Line.compare(0, Head.size(), Head) == 0)
						{
							Seen.insert(std::strtoull(Line.substr(Head.size(), 16).c_str(), nullptr, 16));
						}
					}
				}
				Known = static_cast<long long>(Seen.size());
				File = std::fopen(Path.string().c_str(), "ab");
				if (File == nullptr)
				{
					std::fprintf(stderr, "frame record: cannot open %s\n", Path.string().c_str());
				}
			}

			~FFrameRecord()
			{
				if (File == nullptr)
				{
					return;
				}
				std::fclose(File);
				std::fprintf(stderr, "frame record: %lld sprite frames looked at, %lld new written, %lld known before\n", Looked, Written, Known);
			}
		};
		FFrameRecord FrameRecord;

		/** A 64-bit FNV-1a over bytes, continued from Hash. */
		uint64 Fnv64(const void* Data, std::size_t Size, uint64 Hash = 14695981039346656037ull)
		{
			const auto* Bytes = static_cast<const uint8*>(Data);
			for (std::size_t Index = 0; Index < Size; ++Index)
			{
				Hash = (Hash ^ Bytes[Index]) * 1099511628211ull;
			}
			return Hash;
		}

		/** A corner as the shaders take it. */
		struct FCorner
		{
			std::array<float, 3> Pos{};
			std::array<uint8_t, 3> Color{128, 128, 128};
			float U = 0.0f;
			float V = 0.0f;
		};

		/** What a whole primitive shares. */
		struct FLook
		{
			float PageX = 0.0f, PageY = 0.0f, Depth = Untextured, Flags = 0.0f;
			float ClutX = 0.0f, ClutY = 0.0f, Spans = 0.0f;
			std::array<float, 4> Clamp{-1.0f, -1.0f, -1.0f, -1.0f};
			/** Its place in a battle frame's drawing order (0: none, the field's). */
			float Order = 0.0f;
			/** On the 2D layer, the drawing area's rectangle of screen pixels it is drawn inside (left, top, right, bottom); -1: none. */
			std::array<float, 4> Area{-1.0f, -1.0f, -1.0f, -1.0f};
		};

		/** Where a primitive's texels lie in a picture of the pack: picture u = (texel u + AddU) / Wide, likewise v. */
		struct FHdHit
		{
			enum : uint8 { None, Upload, Rect } Kind = None;
			std::string Texture;
			float AddU = 0.0f, AddV = 0.0f, Wide = 1.0f, High = 1.0f;
			/**
			 * A picture found by content (AliasName, RegionAlias): the texels the game draws there and the picture's original
			 * lacked (u | v << 16 in the picture's texels), drawn from VRAM under the picture so it shows no holes there.
			 */
			std::vector<uint32> Added;
			/** Found as the piece padded to whole units (RegionAlias): the piece's own width in texels; 0 otherwise. */
			int PaddedFrom = 0;
		};

		void Push(FMeshBuffers& Mesh, const FCorner& Corner, const std::array<float, 3>& Normal, const FLook& Look)
		{
			Mesh.Pos.insert(Mesh.Pos.end(), Corner.Pos.begin(), Corner.Pos.end());
			Mesh.Normal.insert(Mesh.Normal.end(), Normal.begin(), Normal.end());
			Mesh.Color.insert(Mesh.Color.end(), {Corner.Color[0] / 255.0f, Corner.Color[1] / 255.0f, Corner.Color[2] / 255.0f, 1.0f});
			Mesh.Uv.insert(Mesh.Uv.end(), {Corner.U, Corner.V});
			Mesh.C0.insert(Mesh.C0.end(), {Look.PageX, Look.PageY, Look.Depth, Look.Flags});
			Mesh.C1.insert(Mesh.C1.end(), {Look.ClutX, Look.ClutY, Look.Spans, Look.Order});
			Mesh.C2.insert(Mesh.C2.end(), Look.Clamp.begin(), Look.Clamp.end());
			Mesh.C3.insert(Mesh.C3.end(), Look.Area.begin(), Look.Area.end());
		}

		std::array<float, 3> FaceNormal(const FCorner& A, const FCorner& B, const FCorner& C)
		{
			const float Ux = B.Pos[0] - A.Pos[0], Uy = B.Pos[1] - A.Pos[1], Uz = B.Pos[2] - A.Pos[2];
			const float Vx = C.Pos[0] - A.Pos[0], Vy = C.Pos[1] - A.Pos[1], Vz = C.Pos[2] - A.Pos[2];
			std::array<float, 3> N{Uy * Vz - Uz * Vy, Uz * Vx - Ux * Vz, Ux * Vy - Uy * Vx};
			const float Length = std::sqrt(N[0] * N[0] + N[1] * N[1] + N[2] * N[2]);
			if (Length < 1e-12f)
			{
				return {0.0f, 0.0f, 1.0f};
			}
			return {N[0] / Length, N[1] / Length, N[2] / Length};
		}

		/**
		 * A triangle, or a quad as the GPU draws it: (0, 1, 2) and (1, 3, 2). Each triangle gets its face's normal, or
		 * Facing (a quad kept facing the screen).
		 */
		void PushPrimitive(FMeshBuffers& Mesh, const std::array<FCorner, 4>& Corners, int Count, const FLook& Look, const std::array<float, 3>* Facing = nullptr,
			const std::array<std::array<float, 3>, 4>* CornerNormals = nullptr)
		{
			const auto Triangle = [&](int A, int B, int C) {
				const std::array<float, 3> Normal = Facing != nullptr ? *Facing : FaceNormal(Corners[A], Corners[B], Corners[C]);
				for (int Index : {A, B, C})
				{
					// Each corner its own normal (a ground chart's polygon: the light varies smoothly across its neighbours).
					Push(Mesh, Corners[static_cast<std::size_t>(Index)], CornerNormals != nullptr ? (*CornerNormals)[static_cast<std::size_t>(Index)] : Normal, Look);
				}
			};
			Triangle(0, 1, 2);
			if (Count == 4)
			{
				Triangle(1, 3, 2);
			}
		}

		/** The ground charts' smoothed normals (BuildWorld): faces meeting at a corner within this cosine (about 35 degrees) are averaged. */
		static constexpr float SmoothCrease = 0.82f;

		/** View space (x right, y down, z forward) to Godot's (y up, -z forward), scaled. */
		std::array<float, 3> ToGodot(const std::array<float, 3>& View)
		{
			return {View[0] * ViewScale, -View[1] * ViewScale, -View[2] * ViewScale};
		}

		std::array<float, 3> Apply(const FAffine& Affine, float X, float Y, float Z)
		{
			std::array<float, 3> Out{};
			for (std::size_t Row = 0; Row < 3; ++Row)
			{
				Out[Row] = Affine.M[Row][0] * X + Affine.M[Row][1] * Y + Affine.M[Row][2] * Z + Affine.T[Row];
			}
			return Out;
		}

		EBlend BlendOf(EBlendMode Mode)
		{
			return static_cast<EBlend>(1 + static_cast<int>(Mode));
		}

		void SetPage(FLook& Look, const FTexturePage& Page, const FClutPosition& Clut)
		{
			Look.PageX = static_cast<float>(Page.X);
			Look.PageY = static_cast<float>(Page.Y);
			Look.Depth = static_cast<float>(static_cast<int>(Page.Depth));
			Look.ClutX = static_cast<float>(Clut.X);
			Look.ClutY = static_cast<float>(Clut.Y);
		}

		std::array<uint8_t, 3> ColorOf(const FMdlColor& Color)
		{
			return {Color.R, Color.G, Color.B};
		}

		int TexelsPerUnit(ETextureDepth Depth)
		{
			return Depth == ETextureDepth::Indexed4 ? 4 : Depth == ETextureDepth::Indexed8 ? 2 : 1;
		}

		/** The colour a texel of a page shows through its CLUT (a 15-bit page's own unit); U and V count from the page's corner. */
		uint16 TexelColor(const FVram& Vram, const FTexturePage& Page, const FClutPosition& Clut, int U, int V)
		{
			const int Per = TexelsPerUnit(Page.Depth);
			const int Column = Page.X * Per + U;
			const int Unit = Column >= 0 ? Column / Per : -((-Column + Per - 1) / Per);
			const int Within = Column - Unit * Per;
			const uint16 Word = Vram.TexelAt(Unit, Page.Y + V);
			if (Page.Depth == ETextureDepth::Indexed4)
			{
				return Vram.TexelAt(Clut.X + (Word >> (Within * 4) & 15), Clut.Y);
			}
			if (Page.Depth == ETextureDepth::Indexed8)
			{
				return Vram.TexelAt(Clut.X + (Word >> (Within * 8) & 255), Clut.Y);
			}
			return Word;
		}

		/**
		 * XENO_WHOLE_FRAMES=<folder> (07.12.2026): heroes' frames redrawn whole (tools/whole_frames.py writes them with
		 * <folder>/index.txt, or one such folder per hero inside it), drawn as one picture in place of the frame's pieces,
		 * whose pictures, cut along the game's own grid, show seams. A frame is found by its signature
		 * (WholeFrameSignature); one not in the index is drawn from its pieces as before. Read once as the DLL loads.
		 */
		/** The recolour tables of the whole-frame archives read (tools/pack_frames.py's tables.txt): id -> r g b dr dg db, ... */
		std::unordered_map<int, std::vector<int>>& WholeFrameTables()
		{
			static std::unordered_map<int, std::vector<int>> Tables;
			return Tables;
		}

		/**
		 * A recoloured whole frame's guide (10.12.2026): the frame's own colours, as the game shows them, on each pixel of
		 * the sprite under the picture (its rectangle X0..X1, Y0..Y1, as it shows; two colours a pixel where parts overlap,
		 * 0 none). RecolourWholeFrame then takes a picture's pixel only to a table entry whose colour under this palette is
		 * one the sprite has next to that pixel: by colour alone the lit skin of a forehead was nearer the trousers' tan
		 * than the skin's own entries and took the trousers' shift (Timothy's green palette, map 9: a dark blue patch).
		 */
		struct FWholeFrameGuide
		{
			int X0 = 0, Y0 = 0, X1 = 0, Y1 = 0;
			bool bMirror = false;
			std::vector<std::array<uint16, 2>> Cells;
		};

		/** XENO_RECOLOUR_GUIDE=0: no guides, each pixel by its colour alone (the rule before 10.12.2026), to compare. */
		bool RecolourGuideOn()
		{
			static const bool bOn = [] {
				const char* Value = std::getenv("XENO_RECOLOUR_GUIDE");
				return Value == nullptr || std::strcmp(Value, "0") != 0;
			}();
			return bOn;
		}

		std::mutex& WholeFrameGuideLock()
		{
			static std::mutex Lock;
			return Lock;
		}

		/** Each recoloured picture's guide by its key ("<archive>/<hash>-t<table>.webp"), from the first frame found to show it. */
		std::unordered_map<std::string, std::shared_ptr<const FWholeFrameGuide>>& WholeFrameGuides()
		{
			static std::unordered_map<std::string, std::shared_ptr<const FWholeFrameGuide>> Guides;
			return Guides;
		}

		struct FWholeFrame
		{
			/** The picture's path, and its rectangle in the sprite's own pixels from its feet as it shows. */
			std::string Picture;
			int X0 = 0, Y0 = 0, X1 = 0, Y1 = 0;
			/** Drawn flipped: the frame faces the other way than the picture. */
			bool bMirror = false;
			/** Its folder's number (FWholeFrames::Groups): a hero's pictures are asked for together. */
			int Group = 0;
			/** Bobs smoothly between its frames' heights (FImpl::GlideOf). */
			bool bGlides = false;
		};

		/**
		 * A whole frame with its parts (13.12.2026, tools/frames_trial.py parts.txt): each part's texels whichever way
		 * flipped (PartCanonHash), its rectangle in the sprite's own pixels as the picture shows it, and the flip of its
		 * facing texels that gives the hash. A sprite the game shows moved, or with parts turned or apart (a deathblow's
		 * spin: Rico's showed the old pack's pieces), has no signature in the index and is found by its parts alone.
		 */
		struct FPartsFrame
		{
			struct FPart
			{
				uint64 Hash = 0;
				int X0 = 0, Y0 = 0, X1 = 0, Y1 = 0, Flip = 0;
				float MiddleX = 0.0f, MiddleY = 0.0f;	// bPosed: where the part's middle comes after its turn
			};
			FWholeFrame Whole;
			std::vector<FPart> Parts;
			/**
			 * The picture shows the frame as the game does, its turned parts turned (16.12.2026: Rico's throws turn nearly all of
			 * him, and his pictures were cut into parts with straight edges and turned piece by piece). Such a picture is never
			 * cut: it is laid whole by its parts' middles (PlacePosedFrame).
			 */
			bool bPosed = false;
		};

		struct FWholeFrames
		{
			std::unordered_map<uint64, FWholeFrame> Frames;
			/** The frames by their parts' hashes alone (PartsKey): several where frames share their parts. */
			std::unordered_map<uint64, std::vector<FPartsFrame>> ByParts;
			/** Each folder's pictures, each once. */
			std::vector<std::vector<std::string>> Groups;

			FWholeFrames()
			{
				const char* Folder = std::getenv("XENO_WHOLE_FRAMES");
				if (Folder == nullptr || *Folder == 0)
				{
					return;
				}
				Load(Folder);
			}

			/** The frames of XENO_WHOLE_FRAMES's entries, or of the pack's own (FSession::SetPack: "<pack zip>/xhd_frames"). */
			void Load(const char* Folder)
			{
				// Several folders separated by ';' (08.12.2026: the heroes' frames_heroes before the NPC groups' frames),
				// each read as one was (its own index, then each subfolder's); a signature an earlier folder gave wins.
				// Entries in their order: a folder (its own index, then each subfolder's) or an archive (an entry ending in .zip:
				// tools/pack_frames.py, format 1, read in place); a signature an earlier entry gave wins.
				std::vector<std::pair<std::filesystem::path, bool>> Entries;
				std::error_code Error;
				std::istringstream Roots(Folder);
				for (std::string Root; std::getline(Roots, Root, ';');)
				{
					if (Root.empty())
					{
						continue;
					}
					std::string Inner;
					if (IsPackZipPath(Root) || PackZipOf(Root, Inner) != nullptr)
					{
						Entries.emplace_back(Root, true);
						continue;
					}
					Entries.emplace_back(Root, false);
					for (const auto& Entry : std::filesystem::directory_iterator(Root, Error))
					{
						if (Entry.is_directory(Error))
						{
							Entries.emplace_back(Entry.path(), false);
						}
					}
				}
				for (const auto& [Each, bArchive] : Entries)
				{
					if (bArchive)
					{
						ReadArchive(Each.generic_string());
						continue;
					}
					std::ifstream Index(Each / "index.txt");
					std::unordered_set<std::string> Pictures;
					std::string Line;
					while (std::getline(Index, Line))
					{
						if (Line.empty() || Line[0] == '#')
						{
							continue;
						}
						std::istringstream Fields(Line);
						std::string Signature, Name;
						FWholeFrame Frame;
						int Mirror = 0;
						if (Fields >> Signature >> Name >> Frame.X0 >> Frame.Y0 >> Frame.X1 >> Frame.Y1 >> Mirror)
						{
							Frame.Picture = (Each / Name).generic_string();
							Frame.bMirror = Mirror != 0;
							Frame.Group = static_cast<int>(Groups.size());
							Pictures.insert(Frame.Picture);
							Frames.emplace(std::strtoull(Signature.c_str(), nullptr, 16), std::move(Frame));
						}
					}
					Groups.emplace_back(Pictures.begin(), Pictures.end());
				}
				std::fprintf(stderr, "whole frames: %zu signatures from %s\n", Frames.size(), Folder);
			}

			/**
			 * An archive's index.txt and tables.txt (tools/pack_frames.py, format 1): each signature's picture key
			 * "<archive>/<hash>.webp", "<hash>-t<table>.webp" when a table recolours it (WholeFramePictureEntry). The
			 * archive is registered as a pack zip (its entries read in place by name, as the pack's pictures are). Its
			 * pictures form no group: each is asked for when its frame is first found.
			 */
			void ReadArchive(const std::string& Archive, bool bOver = false)
			{
				// An archive of its own (a .zip: its entries by file name), or the frames' folder of the release's one zip
				// (xhd_frames, already registered as the pack: its entries by whole name).
				std::shared_ptr<const FPackZip> Zip;
				std::string Inner;
				if (Zip = PackZipOf(Archive, Inner); Zip != nullptr)
				{
					Inner += "/";
				}
				else if (const std::string Problem = OpenPackZip(Archive, Zip); !Problem.empty())
				{
					std::fprintf(stderr, "whole frames: %s\n", Problem.c_str());
					return;
				}
				std::vector<uint8_t> Text;
				if (Zip->Read(Inner + "tables.txt", Text))
				{
					std::istringstream Lines(std::string(Text.begin(), Text.end()));
					for (std::string Line; std::getline(Lines, Line);)
					{
						if (Line.empty() || Line[0] == '#')
						{
							continue;
						}
						std::istringstream Fields(Line);
						int Id = 0, Count = 0;
						Fields >> Id >> Count;
						std::vector<int> Table(static_cast<std::size_t>(std::max(Count, 0)) * 6);
						for (int& Value : Table)
						{
							Fields >> Value;
						}
						if (Id > 0 && Fields)
						{
							WholeFrameTables()[Id] = std::move(Table);
						}
					}
				}
				std::size_t Read = 0;
				// A line's optional ninth field names its group (tools/frames_trial.py: a hero's set, as 2709_3): a frame
				// found asks for its group-mates ahead of need (AskLater), so an animation's next frames are loaded before
				// they show (13.12.2026: the first battle's dash showed the old pack's pieces while its pictures loaded).
				// Lines without one share the archive's own group, which asks for nothing.
				const int Plain = static_cast<int>(Groups.size());
				Groups.emplace_back();
				std::unordered_map<std::string, int> Named;
				if (Zip->Read(Inner + "index.txt", Text))
				{
					std::istringstream Lines(std::string(Text.begin(), Text.end()));
					for (std::string Line; std::getline(Lines, Line);)
					{
						if (Line.empty() || Line[0] == '#')
						{
							continue;
						}
						std::istringstream Fields(Line);
						std::string Signature, Name;
						FWholeFrame Frame;
						int Mirror = 0, Table = 0;
						if (Fields >> Signature >> Name >> Frame.X0 >> Frame.Y0 >> Frame.X1 >> Frame.Y1 >> Mirror >> Table)
						{
							// Its own archive: the picture by its file name; the one zip's: by its whole name in xhd_frames.
							std::string Base = Inner.empty() ? Name.substr(Name.find_last_of('/') + 1) : Name;
							if (Table != 0 && Base.size() > 5)
							{
								Base = Base.substr(0, Base.size() - 5) + "-t" + std::to_string(Table) + ".webp";
							}
							Frame.Picture = Archive + "/" + Base;
							Frame.bMirror = Mirror != 0;
							Frame.Group = Plain;
							std::string GroupName;
							if (Fields >> GroupName && !GroupName.empty())
							{
								// The hanging signs of maps 509, 510, 519 and 526: one drawing at eight heights.
								Frame.bGlides = GroupName == "m_sign";
								const auto [At, bNew] = Named.try_emplace(GroupName, static_cast<int>(Groups.size()));
								if (bNew)
								{
									Groups.emplace_back();
								}
								Frame.Group = At->second;
								std::vector<std::string>& Members = Groups[static_cast<std::size_t>(At->second)];
								if (std::find(Members.begin(), Members.end(), Frame.Picture) == Members.end())
								{
									Members.push_back(Frame.Picture);
								}
							}
							// Laid over (SetFramesFix): its signatures win over those read before.
							if (bOver)
							{
								Frames.insert_or_assign(std::strtoull(Signature.c_str(), nullptr, 16), std::move(Frame));
							}
							else
							{
								Frames.emplace(std::strtoull(Signature.c_str(), nullptr, 16), std::move(Frame));
							}
							++Read;
						}
					}
				}
				// parts.txt (tools/frames_trial.py): a frame a line - its parts' key, its picture and rectangle, its group, its
				// parts (FPartsFrame).
				std::size_t ByPartsRead = 0;
				// Laid over (SetFramesFix, 2.1): a key it names gives all of that key's frames in the full pack's order, so the
				// pack's own go; appended after them they lost every tie to the old pictures.
				std::unordered_set<uint64> KeysOver;
				if (Zip->Read(Inner + "parts.txt", Text))
				{
					std::istringstream Lines(std::string(Text.begin(), Text.end()));
					for (std::string Line; std::getline(Lines, Line);)
					{
						if (Line.empty() || Line[0] == '#')
						{
							continue;
						}
						std::istringstream Fields(Line);
						std::string Key, Name, GroupName;
						FPartsFrame Frame;
						int Count = 0;
						if (!(Fields >> Key >> Name >> Frame.Whole.X0 >> Frame.Whole.Y0 >> Frame.Whole.X1 >> Frame.Whole.Y1 >> GroupName >> Count) || Count <= 0 || Count > 256)
						{
							continue;
						}
						Frame.Whole.Picture = Archive + "/" + (Inner.empty() ? Name.substr(Name.find_last_of('/') + 1) : Name);
						const auto Group = Named.find(GroupName);
						Frame.Whole.Group = Group != Named.end() ? Group->second : Plain;
						Frame.Parts.resize(static_cast<std::size_t>(Count));
						for (FPartsFrame::FPart& Part : Frame.Parts)
						{
							std::string Hash;
							Fields >> Hash >> Part.X0 >> Part.Y0 >> Part.X1 >> Part.Y1 >> Part.Flip;
							Part.Hash = std::strtoull(Hash.c_str(), nullptr, 16);
						}
						const bool bRead = static_cast<bool>(Fields);
						std::string Posed;
						if (bRead && Fields >> Posed && Posed == "posed")
						{
							for (FPartsFrame::FPart& Part : Frame.Parts)
							{
								Fields >> Part.MiddleX >> Part.MiddleY;
							}
							Frame.bPosed = static_cast<bool>(Fields);
						}
						if (bRead && Frame.Whole.X1 > Frame.Whole.X0 && Frame.Whole.Y1 > Frame.Whole.Y0)
						{
							const uint64 PartsKey = std::strtoull(Key.c_str(), nullptr, 16);
							std::vector<FPartsFrame>& Same = ByParts[PartsKey];
							if (bOver && KeysOver.insert(PartsKey).second)
							{
								Same.clear();
							}
							Same.push_back(std::move(Frame));
							++ByPartsRead;
						}
					}
				}
				std::fprintf(stderr, "whole frames: archive %s: %zu signatures, %zu groups, %zu tables, %zu frames by parts\n", Archive.c_str(), Read, Named.size(),
					WholeFrameTables().size(), ByPartsRead);
			}
		};
		FWholeFrames WholeFrames;

		using FOwn = std::array<std::array<float, 2>, 4>;

		/**
		 * Each part's corners in the sprite's own space, as the recorder takes them (RecordSpriteFrame): as they are under
		 * the first part's matrix; a part of another anchor group (its own matrix: turned, moved) through its matrix and
		 * back through the first's, to the recorder's hundredths. False when that cannot be done (the first's matrix flat).
		 */
		bool SpriteOwnCorners(const std::vector<const FSpriteQuad*>& Parts, std::vector<FOwn>& Owns)
		{
			Owns.assign(Parts.size(), FOwn{});
			if (Parts.empty())
			{
				return false;
			}
			const FGteMatrix& Base = Parts.front()->Matrix;
			const float A = Base.M[0][0], B = Base.M[0][1], C = Base.M[1][0], D = Base.M[1][1];
			const float Det = A * D - B * C;
			for (std::size_t Number = 0; Number < Parts.size(); ++Number)
			{
				const FSpriteQuad& Quad = *Parts[Number];
				const bool bOwnMatrix = Quad.Matrix.M != Base.M || Quad.Matrix.T != Base.T;
				if (bOwnMatrix && std::abs(Det) <= 1.0f)
				{
					return false;
				}
				for (std::size_t Corner = 0; Corner < 4; ++Corner)
				{
					std::array<float, 2> Own{static_cast<float>(Quad.Corners[Corner][0]), static_cast<float>(Quad.Corners[Corner][1])};
					if (bOwnMatrix)
					{
						const std::array<float, 3> At = ViewPoint(Quad.Matrix, Quad.Corners[Corner]);
						const float X = (At[0] - static_cast<float>(Base.T[0])) * static_cast<float>(FGteMatrix::One);
						const float Y = (At[1] - static_cast<float>(Base.T[1])) * static_cast<float>(FGteMatrix::One);
						Own = {std::nearbyint((D * X - B * Y) / Det * 100.0f) / 100.0f, std::nearbyint((A * Y - C * X) / Det * 100.0f) / 100.0f};
					}
					Owns[Number][Corner] = Own;
				}
			}
			return true;
		}

		/**
		 * A part's texels whichever way it is flipped (13.12.2026): the least of the hashes of its four flips, each as
		 * WholeFrameSignature hashes a part (its size, then its texels, a transparent one all zeros). Flip: the flip of
		 * the texels as they lie in VRAM that gives it (bit 0 across, bit 1 down). tools/frames_trial.py part_canon.
		 */
		uint64 PartCanonHash(const FVram& Vram, const FSpriteQuad& Quad, int& Flip)
		{
			const FTexturePage Page = FTexturePage::FromPortAttribute(Quad.TexturePage);
			const FClutPosition Clut = FClutPosition::FromPortAttribute(Quad.Clut);
			const int FirstU = std::min<int>(Quad.U0, Quad.U1), FirstV = std::min<int>(Quad.V0, Quad.V1);
			const int Wide = std::max(1, std::abs(Quad.U1 - Quad.U0)), High = std::max(1, std::abs(Quad.V1 - Quad.V0));
			const int32 Size[2] = {Wide, High};
			std::vector<uint8> Rgba(static_cast<std::size_t>(Wide * High * 4), 0), Flipped(static_cast<std::size_t>(Wide * High * 4));
			for (int Row = 0; Row < High; ++Row)
			{
				for (int Column = 0; Column < Wide; ++Column)
				{
					const uint16 Colour = TexelColor(Vram, Page, Clut, FirstU + Column, FirstV + Row);
					if (Colour == 0)
					{
						continue;
					}
					uint8* At = &Rgba[static_cast<std::size_t>((Row * Wide + Column) * 4)];
					At[0] = static_cast<uint8>((Colour & 31) * 255 / 31);
					At[1] = static_cast<uint8>((Colour >> 5 & 31) * 255 / 31);
					At[2] = static_cast<uint8>((Colour >> 10 & 31) * 255 / 31);
					At[3] = 255;
				}
			}
			uint64 Least = 0;
			Flip = 0;
			for (int Way = 0; Way < 4; ++Way)
			{
				for (int Row = 0; Row < High; ++Row)
				{
					for (int Column = 0; Column < Wide; ++Column)
					{
						std::memcpy(&Flipped[static_cast<std::size_t>((((Way & 2) != 0 ? High - 1 - Row : Row) * Wide + ((Way & 1) != 0 ? Wide - 1 - Column : Column)) * 4)],
							&Rgba[static_cast<std::size_t>((Row * Wide + Column) * 4)], 4);
					}
				}
				const uint64 Hash = Fnv64(Flipped.data(), Flipped.size(), Fnv64(Size, sizeof(Size)));
				if (Way == 0 || Hash < Least)
				{
					Least = Hash;
					Flip = Way;
				}
			}
			return Least;
		}

		/**
		 * A sprite frame's signature (tools/whole_frames.py's signature): its parts as they show, order aside - each one's
		 * rectangle in the sprite's own pixels (its corners over its own size in texels: a pixel's units) and its texels
		 * as they face (a part whose corners run against its texels along x or y shows them flipped), a transparent texel
		 * (colour 0) all zeros. Unit: the first part's own units per pixel. 0 when the parts are not one frame's (other
		 * matrices, units that differ).
		 */
		uint64 WholeFrameSignature(const FVram& Vram, const std::vector<const FSpriteQuad*>& Parts, float& Unit)
		{
			using FItem = std::tuple<int32, int32, int32, int32, uint64>;
			std::vector<FItem> Items;
			Items.reserve(Parts.size());
			Unit = 0.0f;
			std::vector<uint8> Rgba;
			// A part turned in the sprite's plane (its corners 0-1 not level or 0-2 not upright: Fei's dash, an arm and a leg
			// at an angle, 13.12.2026) is kept apart: the unit is the level parts' (their pixels' units), and a turned part
			// counts by its corners 0 and 3 in those pixels, its corners 1 and 2 and its texels as they lie (no flip)
			// (tools/whole_frames.py record_signature). A frame of level parts only keeps the signature it always had.
			// Each part's corners in the sprite's own space, as the recorder takes them (RecordSpriteFrame): as they are under
			// the first part's matrix; a part of another anchor group (its own matrix: turned, moved) through its matrix and
			// back through the first's, to the recorder's hundredths.
			std::vector<FOwn> Owns;
			if (!SpriteOwnCorners(Parts, Owns))
			{
				return 0;
			}
			const auto IsTurned = [](const FOwn& Own) { return Own[1][1] != Own[0][1] || Own[2][0] != Own[0][0]; };
			bool bAnyTurned = false;
			for (const FOwn& Own : Owns)
			{
				bAnyTurned = bAnyTurned || IsTurned(Own);
			}
			float LevelUnit = 0.0f;
			if (bAnyTurned)
			{
				for (std::size_t Number = 0; Number < Parts.size(); ++Number)
				{
					const FSpriteQuad& Quad = *Parts[Number];
					const int Wide = std::max(1, std::abs(Quad.U1 - Quad.U0));
					if (!IsTurned(Owns[Number]) && Owns[Number][1][0] != Owns[Number][0][0])
					{
						LevelUnit = std::abs(Owns[Number][1][0] - Owns[Number][0][0]) / static_cast<float>(Wide);
						break;
					}
				}
				if (LevelUnit <= 0.0f)
				{
					return 0;
				}
			}
			for (std::size_t Number = 0; Number < Parts.size(); ++Number)
			{
				const FSpriteQuad& Quad = *Parts[Number];
				const FOwn& Own = Owns[Number];
				if (bAnyTurned && IsTurned(Own))
				{
					const FTexturePage Page = FTexturePage::FromPortAttribute(Quad.TexturePage);
					const FClutPosition Clut = FClutPosition::FromPortAttribute(Quad.Clut);
					const int FirstU = std::min<int>(Quad.U0, Quad.U1), FirstV = std::min<int>(Quad.V0, Quad.V1);
					const int Wide = std::max(1, std::abs(Quad.U1 - Quad.U0)), High = std::max(1, std::abs(Quad.V1 - Quad.V0));
					const int32 Size[2] = {Wide, High};
					Rgba.assign(static_cast<std::size_t>(Wide * High * 4), 0);
					for (int Row = 0; Row < High; ++Row)
					{
						for (int Column = 0; Column < Wide; ++Column)
						{
							const uint16 Colour = TexelColor(Vram, Page, Clut, FirstU + Column, FirstV + Row);
							if (Colour == 0)
							{
								continue;
							}
							uint8* At = &Rgba[static_cast<std::size_t>((Row * Wide + Column) * 4)];
							At[0] = static_cast<uint8>((Colour & 31) * 255 / 31);
							At[1] = static_cast<uint8>((Colour >> 5 & 31) * 255 / 31);
							At[2] = static_cast<uint8>((Colour >> 10 & 31) * 255 / 31);
							At[3] = 255;
						}
					}
					const auto Pixel = [LevelUnit](float Value) { return static_cast<int32>(std::nearbyint(Value / LevelUnit)); };
					const int32 Turn[4] = {Pixel(Own[1][0]), Pixel(Own[1][1]), Pixel(Own[2][0]), Pixel(Own[2][1])};
					const uint64 Texels = Fnv64(Turn, sizeof(Turn), Fnv64(Rgba.data(), Rgba.size(), Fnv64(Size, sizeof(Size))));
					Items.emplace_back(Pixel(Own[0][0]), Pixel(Own[0][1]), Pixel(Own[3][0]), Pixel(Own[3][1]), Texels);
					continue;
				}
				float MinX = 1e9f, MinY = 1e9f, MaxX = -1e9f, MaxY = -1e9f;
				for (const auto& Corner : Own)
				{
					MinX = std::min(MinX, Corner[0]);
					MaxX = std::max(MaxX, Corner[0]);
					MinY = std::min(MinY, Corner[1]);
					MaxY = std::max(MaxY, Corner[1]);
				}
				if (MaxX <= MinX || MaxY <= MinY)
				{
					// A piece with no area (all four corners on one line or point: a few of Bart's field frames have
					// three such) shows nothing; it is left out of the signature, as tools/whole_frames.py leaves it
					// out (12.12.2026). Before, such a frame had no signature and was always drawn in pieces.
					continue;
				}
				const FTexturePage Page = FTexturePage::FromPortAttribute(Quad.TexturePage);
				const FClutPosition Clut = FClutPosition::FromPortAttribute(Quad.Clut);
				const int FirstU = std::min<int>(Quad.U0, Quad.U1), FirstV = std::min<int>(Quad.V0, Quad.V1);
				const int Wide = std::max(1, std::abs(Quad.U1 - Quad.U0)), High = std::max(1, std::abs(Quad.V1 - Quad.V0));
				const bool bFlipX = (Own[1][0] - Own[0][0]) * static_cast<float>(Quad.U1 - Quad.U0) < 0.0f;
				const bool bFlipY = (Own[2][1] - Own[0][1]) * static_cast<float>(Quad.V1 - Quad.V0) < 0.0f;
				const int32 Size[2] = {Wide, High};
				Rgba.assign(static_cast<std::size_t>(Wide * High * 4), 0);
				for (int Row = 0; Row < High; ++Row)
				{
					for (int Column = 0; Column < Wide; ++Column)
					{
						const uint16 Colour = TexelColor(Vram, Page, Clut, FirstU + Column, FirstV + Row);
						if (Colour == 0)
						{
							continue;
						}
						uint8* At = &Rgba[static_cast<std::size_t>(((bFlipY ? High - 1 - Row : Row) * Wide + (bFlipX ? Wide - 1 - Column : Column)) * 4)];
						At[0] = static_cast<uint8>((Colour & 31) * 255 / 31);
						At[1] = static_cast<uint8>((Colour >> 5 & 31) * 255 / 31);
						At[2] = static_cast<uint8>((Colour >> 10 & 31) * 255 / 31);
						At[3] = 255;
					}
				}
				const uint64 Texels = Fnv64(Rgba.data(), Rgba.size(), Fnv64(Size, sizeof(Size)));
				const float PartUnit = (MaxX - MinX) / static_cast<float>(Wide);
				if (PartUnit <= 0.0f || (Unit > 0.0f && std::abs(PartUnit - Unit) > Unit * 0.02f))
				{
					return 0;
				}
				Unit = Unit > 0.0f ? Unit : PartUnit;
				if (bAnyTurned && std::abs(PartUnit - LevelUnit) > LevelUnit * 0.02f)
				{
					return 0;
				}
				// Python's round (half to even), as the default rounding mode's nearbyint.
				Items.emplace_back(static_cast<int32>(std::nearbyint(MinX / PartUnit)), static_cast<int32>(std::nearbyint(MinY / PartUnit)),
					static_cast<int32>(std::nearbyint(MaxX / PartUnit)), static_cast<int32>(std::nearbyint(MaxY / PartUnit)), Texels);
			}
			if (Items.empty())
			{
				return 0;
			}
			std::sort(Items.begin(), Items.end());
			std::vector<uint8> Data;
			Data.reserve(4 + Items.size() * 24);
			const auto Put = [&Data](uint64 Value, int Bytes)
			{
				for (int Byte = 0; Byte < Bytes; ++Byte)
				{
					Data.push_back(static_cast<uint8>(Value >> (Byte * 8)));
				}
			};
			Put(Items.size(), 4);
			for (const FItem& Item : Items)
			{
				Put(static_cast<uint32>(std::get<0>(Item)), 4);
				Put(static_cast<uint32>(std::get<1>(Item)), 4);
				Put(static_cast<uint32>(std::get<2>(Item)), 4);
				Put(static_cast<uint32>(std::get<3>(Item)), 4);
				Put(std::get<4>(Item), 8);
			}
			return Fnv64(Data.data(), Data.size());
		}

		/**
		 * A frame's guide (FWholeFrameGuide) over its whole picture's rectangle: its parts laid as WholeFrameSignature
		 * places them (each part's rectangle in the sprite's pixels, its texels as they face), each pixel's colours kept.
		 */
		std::shared_ptr<const FWholeFrameGuide> BuildWholeFrameGuide(const FVram& Vram, const std::vector<const FSpriteQuad*>& Parts, int X0, int Y0, int X1, int Y1, bool bMirror)
		{
			if (X1 <= X0 || Y1 <= Y0)
			{
				return nullptr;
			}
			auto Guide = std::make_shared<FWholeFrameGuide>();
			Guide->X0 = X0;
			Guide->Y0 = Y0;
			Guide->X1 = X1;
			Guide->Y1 = Y1;
			Guide->bMirror = bMirror;
			const int Across = X1 - X0, Down = Y1 - Y0;
			Guide->Cells.assign(static_cast<std::size_t>(Across * Down), {0, 0});
			for (const FSpriteQuad* Part : Parts)
			{
				const FSpriteQuad& Quad = *Part;
				const FTexturePage Page = FTexturePage::FromPortAttribute(Quad.TexturePage);
				const FClutPosition Clut = FClutPosition::FromPortAttribute(Quad.Clut);
				const int FirstU = std::min<int>(Quad.U0, Quad.U1), FirstV = std::min<int>(Quad.V0, Quad.V1);
				const int Wide = std::max(1, std::abs(Quad.U1 - Quad.U0)), High = std::max(1, std::abs(Quad.V1 - Quad.V0));
				const bool bFlipX = (Quad.Corners[1][0] - Quad.Corners[0][0]) * (Quad.U1 - Quad.U0) < 0;
				const bool bFlipY = (Quad.Corners[2][1] - Quad.Corners[0][1]) * (Quad.V1 - Quad.V0) < 0;
				float MinX = 1e9f, MinY = 1e9f, MaxX = -1e9f;
				for (const FGteVector& Corner : Quad.Corners)
				{
					MinX = std::min(MinX, static_cast<float>(Corner[0]));
					MaxX = std::max(MaxX, static_cast<float>(Corner[0]));
					MinY = std::min(MinY, static_cast<float>(Corner[1]));
				}
				const float PartUnit = (MaxX - MinX) / static_cast<float>(Wide);
				if (PartUnit <= 0.0f)
				{
					continue;
				}
				const int Left = static_cast<int>(std::nearbyint(MinX / PartUnit)), Top = static_cast<int>(std::nearbyint(MinY / PartUnit));
				for (int Row = 0; Row < High; ++Row)
				{
					for (int Column = 0; Column < Wide; ++Column)
					{
						const uint16 Colour = TexelColor(Vram, Page, Clut, FirstU + Column, FirstV + Row);
						if (Colour == 0)
						{
							continue;
						}
						const int X = Left + (bFlipX ? Wide - 1 - Column : Column) - X0;
						const int Y = Top + (bFlipY ? High - 1 - Row : Row) - Y0;
						if (X < 0 || Y < 0 || X >= Across || Y >= Down)
						{
							continue;
						}
						std::array<uint16, 2>& Cell = Guide->Cells[static_cast<std::size_t>(Y * Across + X)];
						if (Cell[0] == 0 || Cell[0] == Colour)
						{
							Cell[0] = Colour;
						}
						else
						{
							Cell[1] = Colour;
						}
					}
				}
			}
			return Guide;
		}

		uint64 PackKey(uint32 Upload, uint32 Palette)
		{
			return static_cast<uint64>(Upload) << 32 | Palette;
		}

		/** Surfaces by blend mode and picture: merged wherever they are (the scene), or only one after another (the 2D layer's order). */
		class FCollector
		{
		public:
			FCollector(std::vector<FSurface>& InOut, bool bInRuns) : Out(InOut), bRuns(bInRuns) { Out.clear(); }

			FMeshBuffers& Get(EBlend Blend, const std::string& Texture)
			{
				// VRAM's texels come from the VRAM pushed now; a picture's surface does not sample VRAM.
				const int From = Texture.empty() ? Vram : SceneVram;
				if (bRuns)
				{
					if (Out.empty() || Out.back().Blend != Blend || Out.back().Texture != Texture || Out.back().Vram != From || Out.back().bUnlit != bUnlit
						|| Out.back().Area != Area)
					{
						Out.push_back({Blend, Texture, {}, From, bUnlit, Area});
					}
					return Out.back().Mesh;
				}
				const std::string Key = std::to_string(static_cast<int>(Blend)) + '|' + std::to_string(From) + (bUnlit ? "|u|" : "|l|") + Texture;
				const auto Found = Index.find(Key);
				if (Found != Index.end())
				{
					return Out[Found->second].Mesh;
				}
				Index.emplace(Key, Out.size());
				Out.push_back({Blend, Texture, {}, From, bUnlit});
				return Out.back().Mesh;
			}

			/** Which VRAM (EVramSource) the primitives pushed from now on sample. */
			int Vram = SceneVram;
			/** The primitives pushed from now on are the game's own picture, unlit and behind everything (FSurface::bUnlit). */
			bool bUnlit = false;
			/** The drawing area of the 2D layer's primitives pushed from now on (FSurface::Area; -1: none). */
			std::array<float, 4> Area{-1.0f, -1.0f, -1.0f, -1.0f};

		private:
			std::vector<FSurface>& Out;
			bool bRuns = false;
			std::unordered_map<std::string, std::size_t> Index;
		};

		/** Whether two triangles on the screen overlap by more than Sliver across every separating direction (touching edges do not). */
		bool TrianglesOverlap(const std::array<std::array<float, 2>, 3>& A, const std::array<std::array<float, 2>, 3>& B, float Sliver)
		{
			for (const auto* Edges : {&A, &B})
			{
				for (std::size_t Edge = 0; Edge < 3; ++Edge)
				{
					const std::array<float, 2>& From = (*Edges)[Edge];
					const std::array<float, 2>& To = (*Edges)[(Edge + 1) % 3];
					float Ax = To[1] - From[1], Ay = From[0] - To[0];
					const float Length = std::sqrt(Ax * Ax + Ay * Ay);
					if (Length <= 0.0f)
					{
						continue;
					}
					Ax /= Length;
					Ay /= Length;
					float MinA = 1e30f, MaxA = -1e30f, MinB = 1e30f, MaxB = -1e30f;
					for (std::size_t Corner = 0; Corner < 3; ++Corner)
					{
						const float OnA = A[Corner][0] * Ax + A[Corner][1] * Ay, OnB = B[Corner][0] * Ax + B[Corner][1] * Ay;
						MinA = std::min(MinA, OnA);
						MaxA = std::max(MaxA, OnA);
						MinB = std::min(MinB, OnB);
						MaxB = std::max(MaxB, OnB);
					}
					if (MaxA < MinB + Sliver || MaxB < MinA + Sliver)
					{
						return false;
					}
				}
			}
			return true;
		}

		/**
		 * FieldLaying (BuildWorld): the PS1 draws the field's scene in its order with no depth buffer, so a polygon lying on
		 * one drawn before it (a picture on a wall, a rug on a floor) covers it wholly; through a depth buffer the two fight
		 * along a jagged line where their planes cross. For each drawn polygon in the frame's order (Order), Scale gets the
		 * share of its distance from the eye at which its corners are drawn (scaled toward the eye: the same pixels on the
		 * screen) so that it lies just before every polygon drawn earlier that it lies on: planes within 8 degrees, each of
		 * its corners within 2 % of its distance from that one's (laid) plane, the two overlapping on the screen by more than a
		 * sliver (a pixel of the original's screen; neighbours meeting along an edge do not). 1: none under it.
		 */
		void LaySceneryAll(const std::vector<uint32>& Order, const std::vector<std::array<std::array<float, 3>, 4>>& Corners, const std::vector<uint32>& Counts,
			std::vector<float>& Scale)
		{
			constexpr float Parallel = 0.990f;
			constexpr float Coplanar = 0.02f;
			constexpr float Before = 0.001f;
			constexpr float Sliver = 1.0f / 512.0f;
			static constexpr float Cell = 0.025f;
			static constexpr float Reach = 2.0f;
			static constexpr int32_t Across = static_cast<int32_t>(2.0f * Reach / Cell) + 1;
			struct FLaid
			{
				std::array<float, 3> Normal{};
				float Distance = 0.0f;
				std::array<std::array<float, 2>, 4> Screen{};
				/** Its box on the screen: left, top, right, bottom. */
				std::array<float, 4> Box{};
				uint32 Count = 0;
			};
			std::vector<FLaid> Planes(Corners.size());
			std::vector<uint32> Seen(Corners.size(), 0);
			uint32 Stamp = 0;
			// The screen (from -Reach to Reach both ways, as seen from the eye at distance 1) in cells, each listing the polygons laid so far over it;
			// kept between frames for its storage.
			static thread_local std::vector<std::vector<uint32>> Cells;
			Cells.resize(static_cast<std::size_t>(Across * Across));
			for (std::vector<uint32>& Listed : Cells)
			{
				Listed.clear();
			}
			static constexpr int32_t LargeCells = 1024;
			std::vector<uint32> Large;
			std::vector<uint32> Done;
			const auto CellOf = [](float At) { return std::min(static_cast<int32_t>(std::floor((std::clamp(At, -Reach, Reach) + Reach) / Cell)), Across - 1); };
			const auto Triangles = [](const FLaid& Laid, std::size_t Which) {
				return Which == 0 ? std::array<std::array<float, 2>, 3>{Laid.Screen[0], Laid.Screen[1], Laid.Screen[2]}
								  : std::array<std::array<float, 2>, 3>{Laid.Screen[1], Laid.Screen[3], Laid.Screen[2]};
			};
			for (const uint32 Number : Order)
			{
				if (Number >= Corners.size() || (Counts[Number] != 3 && Counts[Number] != 4))
				{
					continue;
				}
				const std::array<std::array<float, 3>, 4>& At = Corners[Number];
				FLaid Laid;
				Laid.Count = Counts[Number];
				bool bInFront = true;
				float Left = 1e30f, Right = -1e30f, Top = 1e30f, Bottom = -1e30f;
				for (std::size_t Corner = 0; Corner < Laid.Count; ++Corner)
				{
					if (At[Corner][2] < 1.0f)
					{
						bInFront = false;
						break;
					}
					Laid.Screen[Corner] = {At[Corner][0] / At[Corner][2], At[Corner][1] / At[Corner][2]};
					Left = std::min(Left, Laid.Screen[Corner][0]);
					Right = std::max(Right, Laid.Screen[Corner][0]);
					Top = std::min(Top, Laid.Screen[Corner][1]);
					Bottom = std::max(Bottom, Laid.Screen[Corner][1]);
				}
				const std::array<float, 3> U{At[1][0] - At[0][0], At[1][1] - At[0][1], At[1][2] - At[0][2]};
				const std::array<float, 3> V{At[2][0] - At[0][0], At[2][1] - At[0][1], At[2][2] - At[0][2]};
				std::array<float, 3> N{U[1] * V[2] - U[2] * V[1], U[2] * V[0] - U[0] * V[2], U[0] * V[1] - U[1] * V[0]};
				const float Length = std::sqrt(N[0] * N[0] + N[1] * N[1] + N[2] * N[2]);
				if (!bInFront || Length <= 1e-6f || Right < -Reach || Left > Reach || Bottom < -Reach || Top > Reach)
				{
					continue;
				}
				for (float& Axis : N)
				{
					Axis /= Length;
				}
				Laid.Normal = N;
				Laid.Box = {Left, Top, Right, Bottom};
				Laid.Distance = N[0] * At[0][0] + N[1] * At[0][1] + N[2] * At[0][2];
				// The polygons drawn before it that it lies on: the farthest it must come forward is the nearest of their planes.
				float Factor = 1.0f;
				++Stamp;
				const int32_t X0 = CellOf(Left), X1 = CellOf(Right), Y0 = CellOf(Top), Y1 = CellOf(Bottom);
				const auto Consider = [&](uint32 Under)
				{
					if (Seen[Under] == Stamp)
					{
						return;
					}
					Seen[Under] = Stamp;
					const FLaid& Base = Planes[Under];
					if (Base.Box[2] < Left + Sliver || Right < Base.Box[0] + Sliver || Base.Box[3] < Top + Sliver || Bottom < Base.Box[1] + Sliver)
					{
						return;
					}
					if (std::abs(Base.Normal[0] * N[0] + Base.Normal[1] * N[1] + Base.Normal[2] * N[2]) < Parallel)
					{
						return;
					}
					float Needed = 1.0f;
					for (std::size_t Corner = 0; Corner < Laid.Count; ++Corner)
					{
						const float Along = Base.Normal[0] * At[Corner][0] + Base.Normal[1] * At[Corner][1] + Base.Normal[2] * At[Corner][2];
						if (std::abs(Along - Base.Distance) > Coplanar * At[Corner][2] || std::abs(Along) <= 1e-6f)
						{
							return;
						}
						// Where this corner's line of sight meets the plane under it, as a share of the corner's distance.
						Needed = std::min(Needed, Base.Distance / Along);
					}
					// Neighbours in one plane meeting along an edge (two corners in common: a floor's or a wall's tiles) do not lie on
					// each other; most of the candidates are these.
					int Shared = 0;
					for (std::size_t Mine = 0; Mine < Laid.Count; ++Mine)
					{
						for (std::size_t Theirs = 0; Theirs < Base.Count; ++Theirs)
						{
							Shared += std::abs(Laid.Screen[Mine][0] - Base.Screen[Theirs][0]) < 1e-5f && std::abs(Laid.Screen[Mine][1] - Base.Screen[Theirs][1]) < 1e-5f ? 1 : 0;
						}
					}
					if (Shared >= 2)
					{
						return;
					}
					for (std::size_t Mine = 0; Mine < (Laid.Count == 4 ? 2u : 1u); ++Mine)
					{
						for (std::size_t Theirs = 0; Theirs < (Base.Count == 4 ? 2u : 1u); ++Theirs)
						{
							if (TrianglesOverlap(Triangles(Laid, Mine), Triangles(Base, Theirs), Sliver))
							{
								Factor = std::min(Factor, Needed * (1.0f - Before));
								return;
							}
						}
					}
				};
				// A polygon over many cells (a floor near the eye) is not listed in them: it is among the large ones, which every
				// polygon looks at, and it looks at every polygon laid before it.
				const bool bLarge = (X1 - X0 + 1) * (Y1 - Y0 + 1) > LargeCells;
				if (bLarge)
				{
					for (const uint32 Under : Done)
					{
						Consider(Under);
					}
				}
				else
				{
					for (const uint32 Under : Large)
					{
						Consider(Under);
					}
					for (int32_t Y = Y0; Y <= Y1; ++Y)
					{
						for (int32_t X = X0; X <= X1; ++X)
						{
							for (const uint32 Under : Cells[static_cast<std::size_t>(Y * Across + X)])
							{
								Consider(Under);
							}
						}
					}
				}
				Scale[Number] = std::max(Factor, 0.9f);
				Laid.Distance *= Scale[Number];
				Planes[Number] = Laid;
				Done.push_back(Number);
				if (bLarge)
				{
					Large.push_back(Number);
					continue;
				}
				for (int32_t Y = Y0; Y <= Y1; ++Y)
				{
					for (int32_t X = X0; X <= X1; ++X)
					{
						Cells[static_cast<std::size_t>(Y * Across + X)].push_back(Number);
					}
				}
			}
		}

		/** What LayScenery keeps of a polygon that does not change with the frame's order: its plane and its place on the screen. */
		struct FLaidShape
		{
			std::array<float, 3> Normal{};
			float Distance = 0.0f;
			std::array<std::array<float, 2>, 4> Screen{};
			std::array<float, 4> Box{};
			uint32 Count = 0;
			/** Takes part in the laying (LaySceneryAll's own conditions). */
			bool bUsed = false;
		};

		FLaidShape LaidShape(const std::array<std::array<float, 3>, 4>& At, uint32 Count)
		{
			constexpr float Reach = 2.0f;
			FLaidShape Shape;
			if (Count != 3 && Count != 4)
			{
				return Shape;
			}
			Shape.Count = Count;
			float Left = 1e30f, Right = -1e30f, Top = 1e30f, Bottom = -1e30f;
			for (std::size_t Corner = 0; Corner < Count; ++Corner)
			{
				if (At[Corner][2] < 1.0f)
				{
					return Shape;
				}
				Shape.Screen[Corner] = {At[Corner][0] / At[Corner][2], At[Corner][1] / At[Corner][2]};
				Left = std::min(Left, Shape.Screen[Corner][0]);
				Right = std::max(Right, Shape.Screen[Corner][0]);
				Top = std::min(Top, Shape.Screen[Corner][1]);
				Bottom = std::max(Bottom, Shape.Screen[Corner][1]);
			}
			const std::array<float, 3> U{At[1][0] - At[0][0], At[1][1] - At[0][1], At[1][2] - At[0][2]};
			const std::array<float, 3> V{At[2][0] - At[0][0], At[2][1] - At[0][1], At[2][2] - At[0][2]};
			std::array<float, 3> N{U[1] * V[2] - U[2] * V[1], U[2] * V[0] - U[0] * V[2], U[0] * V[1] - U[1] * V[0]};
			const float Length = std::sqrt(N[0] * N[0] + N[1] * N[1] + N[2] * N[2]);
			if (Length <= 1e-6f || Right < -Reach || Left > Reach || Bottom < -Reach || Top > Reach)
			{
				return Shape;
			}
			for (float& Axis : N)
			{
				Axis /= Length;
			}
			Shape.Normal = N;
			Shape.Box = {Left, Top, Right, Bottom};
			Shape.Distance = N[0] * At[0][0] + N[1] * At[0][1] + N[2] * At[0][2];
			Shape.bUsed = true;
			return Shape;
		}

		/** The tests that are the same whichever of the two is drawn first: boxes, parallel planes, no shared edge, overlap. */
		bool LaidMeet(const FLaidShape& A, const FLaidShape& B)
		{
			constexpr float Parallel = 0.990f;
			constexpr float Sliver = 1.0f / 512.0f;
			if (B.Box[2] < A.Box[0] + Sliver || A.Box[2] < B.Box[0] + Sliver || B.Box[3] < A.Box[1] + Sliver || A.Box[3] < B.Box[1] + Sliver
				|| std::abs(B.Normal[0] * A.Normal[0] + B.Normal[1] * A.Normal[1] + B.Normal[2] * A.Normal[2]) < Parallel)
			{
				return false;
			}
			int Shared = 0;
			for (std::size_t Mine = 0; Mine < A.Count; ++Mine)
			{
				for (std::size_t Theirs = 0; Theirs < B.Count; ++Theirs)
				{
					Shared += std::abs(A.Screen[Mine][0] - B.Screen[Theirs][0]) < 1e-5f && std::abs(A.Screen[Mine][1] - B.Screen[Theirs][1]) < 1e-5f ? 1 : 0;
				}
			}
			if (Shared >= 2)
			{
				return false;
			}
			const auto Triangle = [](const FLaidShape& Of, std::size_t Which) {
				return Which == 0 ? std::array<std::array<float, 2>, 3>{Of.Screen[0], Of.Screen[1], Of.Screen[2]}
								  : std::array<std::array<float, 2>, 3>{Of.Screen[1], Of.Screen[3], Of.Screen[2]};
			};
			for (std::size_t Mine = 0; Mine < (A.Count == 4 ? 2u : 1u); ++Mine)
			{
				for (std::size_t Theirs = 0; Theirs < (B.Count == 4 ? 2u : 1u); ++Theirs)
				{
					if (TrianglesOverlap(Triangle(A, Mine), Triangle(B, Theirs), Sliver))
					{
						return true;
					}
				}
			}
			return false;
		}

		/** Whether Top (its corners At) could lie on Base once Base is laid, anywhere from 0.9 to 1 of its distance. */
		bool LaidMayLie(const std::array<std::array<float, 3>, 4>& At, uint32 Count, const FLaidShape& Base)
		{
			const float Low = std::min(Base.Distance, Base.Distance * 0.9f), High = std::max(Base.Distance, Base.Distance * 0.9f);
			for (std::size_t Corner = 0; Corner < Count; ++Corner)
			{
				const float Along = Base.Normal[0] * At[Corner][0] + Base.Normal[1] * At[Corner][1] + Base.Normal[2] * At[Corner][2];
				const float Slack = 0.021f * At[Corner][2];
				if (Along < Low - Slack || Along > High + Slack)
				{
					return false;
				}
			}
			return true;
		}

		/**
		 * LaySceneryAll's answer, to the bit, with less work while the camera stands: a few polygons of a scene move (cloth,
		 * machines) and the frame's order changes, but which polygon can lie on which only changes for those that moved.
		 * So the pairs are kept (Under) and only the moved polygons' pairs are found again. While most corners change (the
		 * camera moves) the whole pass runs as before.
		 */
		void LayScenery(const std::vector<uint32>& Order, const std::vector<std::array<std::array<float, 3>, 4>>& Corners, const std::vector<uint32>& Counts,
			std::vector<float>& Scale)
		{
			constexpr float Coplanar = 0.02f;
			constexpr float Before = 0.001f;
			static thread_local std::vector<uint32> LastOrder, LastCounts;
			static thread_local std::vector<std::array<std::array<float, 3>, 4>> LastCorners;
			static thread_local std::vector<float> LastScale;
			static thread_local std::vector<FLaidShape> Shapes;
			static thread_local std::vector<std::vector<uint32>> Under;
			static thread_local bool bPairs = false;
			static thread_local int Still = 0;
			const std::size_t Total = Corners.size();
			const bool bSameScene = LastCorners.size() == Total && LastCounts.size() == Counts.size();
			std::vector<uint32> Changed;
			std::vector<uint8_t> bChanged(Total, 0);
			for (std::size_t Number = 0; Number < Total; ++Number)
			{
				if (!bSameScene || Counts[Number] != LastCounts[Number] || Corners[Number] != LastCorners[Number])
				{
					Changed.push_back(static_cast<uint32>(Number));
					bChanged[Number] = 1;
				}
			}
			const bool bFew = bSameScene && Changed.size() <= std::max<std::size_t>(32, Total / 20);
			Still = bFew ? Still + 1 : 0;
			const auto Keep = [&]()
			{
				LastOrder = Order;
				LastCounts = Counts;
				LastCorners = Corners;
				LastScale = Scale;
			};
			if (bSameScene && Changed.empty() && Order == LastOrder)
			{
				Scale = LastScale;
				return;
			}
			// Finding every pair costs more than one whole pass: only once the camera has stood for two frames.
			if (!bFew || (!bPairs && Still < 2))
			{
				bPairs = false;
				LaySceneryAll(Order, Corners, Counts, Scale);
				Keep();
				return;
			}
			const auto Pair = [&](uint32 Top, uint32 Base)
			{
				if (LaidMayLie(Corners[Top], Shapes[Top].Count, Shapes[Base]))
				{
					Under[Top].push_back(Base);
				}
			};
			if (!bPairs)
			{
				Shapes.assign(Total, FLaidShape{});
				Under.assign(Total, {});
				std::vector<uint32> Across;
				for (std::size_t Number = 0; Number < Total; ++Number)
				{
					Shapes[Number] = LaidShape(Corners[Number], Counts[Number]);
					if (Shapes[Number].bUsed)
					{
						Across.push_back(static_cast<uint32>(Number));
					}
				}
				// From left to right: each looks only at those starting before its right side.
				std::sort(Across.begin(), Across.end(), [](uint32 A, uint32 B) { return Shapes[A].Box[0] < Shapes[B].Box[0]; });
				for (std::size_t First = 0; First < Across.size(); ++First)
				{
					const uint32 A = Across[First];
					for (std::size_t Second = First + 1; Second < Across.size() && Shapes[Across[Second]].Box[0] <= Shapes[A].Box[2]; ++Second)
					{
						const uint32 B = Across[Second];
						if (LaidMeet(Shapes[A], Shapes[B]))
						{
							Pair(A, B);
							Pair(B, A);
						}
					}
				}
				bPairs = true;
			}
			else if (!Changed.empty())
			{
				for (std::size_t Number = 0; Number < Total; ++Number)
				{
					if (bChanged[Number] != 0)
					{
						Under[Number].clear();
						Shapes[Number] = LaidShape(Corners[Number], Counts[Number]);
					}
					else
					{
						std::erase_if(Under[Number], [&](uint32 Base) { return bChanged[Base] != 0; });
					}
				}
				for (const uint32 A : Changed)
				{
					if (!Shapes[A].bUsed)
					{
						continue;
					}
					for (uint32 B = 0; B < Total; ++B)
					{
						if (B != A && Shapes[B].bUsed && LaidMeet(Shapes[A], Shapes[B]))
						{
							Pair(A, B);
							if (bChanged[B] == 0)
							{
								Pair(B, A);
							}
						}
					}
				}
			}
			// The frame's order: each polygon against those of its pairs drawn before it, at their laid distance.
			std::vector<float> Laid(Total, 0.0f);
			std::vector<uint8_t> bDrawn(Total, 0);
			for (const uint32 Number : Order)
			{
				if (Number >= Total || !Shapes[Number].bUsed)
				{
					continue;
				}
				float Factor = 1.0f;
				for (const uint32 Base : Under[Number])
				{
					if (bDrawn[Base] == 0)
					{
						continue;
					}
					float Needed = 1.0f;
					bool bLies = true;
					for (std::size_t Corner = 0; Corner < Shapes[Number].Count && bLies; ++Corner)
					{
						const std::array<float, 3>& At = Corners[Number][Corner];
						const std::array<float, 3>& Normal = Shapes[Base].Normal;
						const float Along = Normal[0] * At[0] + Normal[1] * At[1] + Normal[2] * At[2];
						bLies = !(std::abs(Along - Laid[Base]) > Coplanar * At[2] || std::abs(Along) <= 1e-6f);
						if (bLies)
						{
							Needed = std::min(Needed, Laid[Base] / Along);
						}
					}
					if (bLies)
					{
						Factor = std::min(Factor, Needed * (1.0f - Before));
					}
				}
				Scale[Number] = std::max(Factor, 0.9f);
				Laid[Number] = Shapes[Number].Distance * Scale[Number];
				bDrawn[Number] = 1;
			}
			Keep();
		}
	}

	void FMeshBuffers::Clear()
	{
		Pos.clear();
		Normal.clear();
		Color.clear();
		Uv.clear();
		C0.clear();
		C1.clear();
		C2.clear();
		C3.clear();
	}

	std::string WholeFramePictureEntry(const std::string& Key, int& Table)
	{
		Table = 0;
		const std::size_t Slash = Key.find_last_of('/');
		const std::size_t Mark = Key.rfind("-t");
		if (Slash == std::string::npos || Mark == std::string::npos || Mark < Slash || Key.size() < 5 || Key.compare(Key.size() - 5, 5, ".webp") != 0)
		{
			return Key;
		}
		Table = std::atoi(Key.c_str() + Mark + 2);
		return Key.substr(0, Mark) + ".webp";
	}

	bool RecolourWholeFrame(const std::string& Key, int Table, uint8_t* Rgba, int Width, int Height)
	{
		const auto Found = WholeFrameTables().find(Table);
		if (Found == WholeFrameTables().end() || Found->second.empty() || Width <= 0 || Height <= 0)
		{
			return false;
		}
		const std::vector<int>& Entries = Found->second;
		const std::size_t Count = Entries.size() / 6;
		std::shared_ptr<const FWholeFrameGuide> Guide;
		{
			const std::lock_guard<std::mutex> Lock(WholeFrameGuideLock());
			const auto Kept = WholeFrameGuides().find(Key);
			if (Kept != WholeFrameGuides().end())
			{
				Guide = Kept->second;
			}
		}
		const auto Distance = [&Entries](const uint8_t* At, std::size_t Entry) {
			const long long R = static_cast<long long>(At[0]) - Entries[Entry * 6];
			const long long G = static_cast<long long>(At[1]) - Entries[Entry * 6 + 1];
			const long long B = static_cast<long long>(At[2]) - Entries[Entry * 6 + 2];
			return R * R + G * G + B * B;
		};
		const int Across = Guide != nullptr ? Guide->X1 - Guide->X0 : 0, Down = Guide != nullptr ? Guide->Y1 - Guide->Y0 : 0;
		if (Guide == nullptr || Across <= 0 || Down <= 0 || Guide->Cells.size() != static_cast<std::size_t>(Across) * static_cast<std::size_t>(Down))
		{
			// By colour alone (no guide): the nearest entry of a colour, once per colour (a frame holds a few dozen); the
			// first on a tie.
			std::unordered_map<uint32, std::size_t> Nearest;
			for (std::size_t Pixel = 0; Pixel < static_cast<std::size_t>(Width) * static_cast<std::size_t>(Height); ++Pixel)
			{
				uint8_t* At = Rgba + Pixel * 4;
				if (At[3] == 0)
				{
					At[0] = At[1] = At[2] = 0;
					continue;
				}
				const uint32 Colour = static_cast<uint32>(At[0]) | static_cast<uint32>(At[1]) << 8 | static_cast<uint32>(At[2]) << 16;
				auto Seen = Nearest.find(Colour);
				if (Seen == Nearest.end())
				{
					std::size_t Best = 0;
					long long BestDistance = -1;
					for (std::size_t Entry = 0; Entry < Count; ++Entry)
					{
						const long long D = Distance(At, Entry);
						if (BestDistance < 0 || D < BestDistance)
						{
							BestDistance = D;
							Best = Entry;
						}
					}
					Seen = Nearest.emplace(Colour, Best).first;
				}
				const int* Shift = &Entries[Seen->second * 6 + 3];
				for (int Channel = 0; Channel < 3; ++Channel)
				{
					At[Channel] = static_cast<uint8_t>(std::clamp(static_cast<int>(At[Channel]) + Shift[Channel], 0, 255));
				}
			}
			return true;
		}
		// With the guide (FWholeFrameGuide): each sprite pixel's entries, those whose colour under this palette is one of
		// its colours.
		std::vector<std::array<int, 4>> CellEntries(Guide->Cells.size(), {-1, -1, -1, -1});
		{
			std::unordered_map<uint16, std::vector<int>> OfColour;
			for (std::size_t Cell = 0; Cell < Guide->Cells.size(); ++Cell)
			{
				std::size_t Kept = 0;
				for (const uint16 Colour : Guide->Cells[Cell])
				{
					if (Colour == 0)
					{
						continue;
					}
					auto Matching = OfColour.find(Colour);
					if (Matching == OfColour.end())
					{
						std::vector<int> List;
						const int R = (Colour & 31) * 255 / 31, G = (Colour >> 5 & 31) * 255 / 31, B = (Colour >> 10 & 31) * 255 / 31;
						for (std::size_t Entry = 0; Entry < Count; ++Entry)
						{
							const int* E = &Entries[Entry * 6];
							if (E[0] + E[3] == R && E[1] + E[4] == G && E[2] + E[5] == B)
							{
								List.push_back(static_cast<int>(Entry));
							}
						}
						Matching = OfColour.emplace(Colour, std::move(List)).first;
					}
					for (const int Entry : Matching->second)
					{
						if (Kept < 4)
						{
							CellEntries[Cell][Kept++] = Entry;
						}
					}
				}
			}
		}
		// Every entry is weighed for every pixel: its colour's distance from the pixel's plus Near times the square of
		// its distance in sprite pixels from where the sprite has it (as far as Reach away; farther counts as Reach + 1),
		// and the pixel takes the entries' shifts blended by exp(-(cost - least) / Soft). Measured on map 9's recoloured
		// frames (out/recolour_guide/tune.py): the entries next to a pixel alone gave the sprite pixels' squares at the
		// edges of their sets; this weighing keeps a lit forehead's skin and runs the shades of a shirt smoothly.
		constexpr int Reach = 3;
		constexpr double Near = 1600.0, Soft = 800.0;
		std::vector<double> Apart(Count), Cost(Count);
		for (int Y = 0; Y < Height; ++Y)
		{
			for (int X = 0; X < Width; ++X)
			{
				uint8_t* At = Rgba + (static_cast<std::size_t>(Y) * static_cast<std::size_t>(Width) + static_cast<std::size_t>(X)) * 4;
				if (At[3] == 0)
				{
					At[0] = At[1] = At[2] = 0;
					continue;
				}
				// The pixel's centre in the sprite's pixels (the picture spans the guide's rectangle; mirrored, it shows flipped).
				double PX = (X + 0.5) * Across / Width;
				const double PY = (Y + 0.5) * Down / Height;
				if (Guide->bMirror)
				{
					PX = Across - PX;
				}
				const int CellX = std::clamp(static_cast<int>(PX), 0, Across - 1), CellY = std::clamp(static_cast<int>(PY), 0, Down - 1);
				std::fill(Apart.begin(), Apart.end(), static_cast<double>(Reach + 1));
				for (int CY = std::max(0, CellY - Reach); CY <= std::min(Down - 1, CellY + Reach); ++CY)
				{
					const double DY = std::max({0.0, CY - PY, PY - (CY + 1)});
					for (int CX = std::max(0, CellX - Reach); CX <= std::min(Across - 1, CellX + Reach); ++CX)
					{
						const std::array<int, 4>& Here = CellEntries[static_cast<std::size_t>(CY) * static_cast<std::size_t>(Across) + static_cast<std::size_t>(CX)];
						if (Here[0] < 0)
						{
							continue;
						}
						const double DX = std::max({0.0, CX - PX, PX - (CX + 1)});
						const double D = std::sqrt(DX * DX + DY * DY);
						for (const int Entry : Here)
						{
							if (Entry >= 0 && D < Apart[static_cast<std::size_t>(Entry)])
							{
								Apart[static_cast<std::size_t>(Entry)] = D;
							}
						}
					}
				}
				double Least = 1e300;
				for (std::size_t Entry = 0; Entry < Count; ++Entry)
				{
					Cost[Entry] = static_cast<double>(Distance(At, Entry)) + Near * Apart[Entry] * Apart[Entry];
					Least = std::min(Least, Cost[Entry]);
				}
				double Sum = 0.0, Shift[3] = {0.0, 0.0, 0.0};
				for (std::size_t Entry = 0; Entry < Count; ++Entry)
				{
					const double Over = (Cost[Entry] - Least) / Soft;
					if (Over > 20.0)
					{
						continue;
					}
					const double Weight = std::exp(-Over);
					Sum += Weight;
					for (int Channel = 0; Channel < 3; ++Channel)
					{
						Shift[Channel] += Weight * Entries[Entry * 6 + 3 + static_cast<std::size_t>(Channel)];
					}
				}
				for (int Channel = 0; Channel < 3; ++Channel)
				{
					const int Moved = static_cast<int>(std::lround(static_cast<double>(At[Channel]) + Shift[Channel] / Sum));
					At[Channel] = static_cast<uint8_t>(std::clamp(Moved, 0, 255));
				}
			}
		}
		return true;
	}

	struct FSession::FImpl
	{
		FGameLibrary Library;

		/**
		 * The release's one zip (tools/pack_all.py, 08.12.2026): the whole frames (xhd_frames/), the battle stages' and
		 * field maps' ground (xhd_ground/battle/, xhd_ground/field/) and the world map's (xhd_world/) taken from the pack
		 * itself where XENO_WHOLE_FRAMES / XENO_GROUND / XENO_WORLD_GROUND is not set (set, even "off", it rules as
		 * before). Once a process. The roots taken are given to the display (PackPartRoots).
		 */
		void TakePackParts(const std::string& ZipPath, const FPackZip& Zip)
		{
			if (bPackPartsTaken)
			{
				return;
			}
			bPackPartsTaken = true;
			// XENO_LOOSE_FALLBACK=1 (play.cmd, play_work.cmd): the variables name the loose folders only for a pack without
			// these parts; a pack that has a part takes it from itself, what was read from the folders dropped.
			static const bool bFallback = std::getenv("XENO_LOOSE_FALLBACK") != nullptr && std::string(std::getenv("XENO_LOOSE_FALLBACK")) == "1";
			const auto Unset = [](const char* Variable) {
				const char* Value = std::getenv(Variable);
				return Value == nullptr || *Value == 0 || bFallback;
			};
			if (bFallback && Zip.HasFile("xhd_frames/index.txt"))
			{
				WholeFrames.Frames.clear();
				WholeFrames.Groups.clear();
			}
			if (bFallback && (Zip.HasFolder("xhd_ground/battle") || Zip.HasFolder("xhd_ground/field")))
			{
				Grounds.Parts.clear();
			}
			if (Unset("XENO_WHOLE_FRAMES") && Zip.HasFile("xhd_frames/index.txt"))
			{
				PackFrames = ZipPath + "/xhd_frames";
				WholeFrames.Load(PackFrames.c_str());
			}
			if (Unset("XENO_GROUND"))
			{
				for (const char* Part : {"xhd_ground/battle", "xhd_ground/field"})
				{
					if (Zip.HasFolder(Part))
					{
						PackGround += (PackGround.empty() ? "" : ";") + ZipPath + "/" + Part;
					}
				}
				if (!PackGround.empty())
				{
					Grounds.Load(PackGround.c_str());
				}
			}
			if (Unset("XENO_WORLD_GROUND") && Zip.HasFolder("xhd_world"))
			{
				PackWorld = WorldCharts.Root = ZipPath + "/xhd_world";
			}
		}
		bool bPackPartsTaken = false;
		std::string PackFrames, PackGround, PackWorld;
		const FIso9660* Disc = nullptr;
		/** A translation's disc opened by itself (Open's TranslationImage), which Disc then is. */
		std::unique_ptr<FIso9660> TranslationDisc;
		/** The asset store giving the translation's glyph widths (FMesFontSheet) to the font the session loads; no files of its own. */
		std::shared_ptr<FDiscAssetStore> TranslationAssets;
		/** "en", or the translation's language. */
		std::string Language;
		/**
		 * The disc the game's sound starts from: Disc (a translation's as the identity the bridge recognized it as,
		 * SoundVouched), or USA disc 1 from the games folder for a translation's with XENO_USA_SOUND=1 (as before).
		 */
		const FIso9660* SoundDisc = nullptr;
		std::optional<FDiscIdentity> SoundVouched;

		/** The game's sound started from SoundDisc, as Open and a state's load start it. */
		TResult<std::unique_ptr<FGameSoundSession>> StartSound() const
		{
			return SoundVouched ? FGameSoundSession::Start(*SoundDisc, *SoundVouched) : FGameSoundSession::Start(*SoundDisc);
		}
		/** The translation's map archives given to the core mended (MendedMapArchives), and whether its windows are the Russian program's. */
		int MendedMaps = 0;
		bool bRussianWindows = false;
		std::unique_ptr<FPsxExecutable> Executable;
		/** The menus the programs run inside themselves; before the loop, which they must outlive. */
		std::unique_ptr<FMenuGameMenus> Menus;
		std::unique_ptr<FGameFileIndex> Index;
		std::unique_ptr<FGameSoundSession> Sound;
		std::unique_ptr<FUnheardGameSound> Unheard;
		/** A listener takes the sound's samples (RenderSound): Step no longer lets the unheard sound pass time. */
		bool bHeard = false;
		/** The listener's latency told the sound (Hear), told again to a sound started afresh (LoadState). */
		int HeardLatency = 0;
		/** The vertical blanks real time brings in play, as Weltall's game screen counts them. */
		FTickClock Vblanks{PsxTiming::FrameSeconds};
		/** The cheats' turbo (SetTurbo, 1 none) and random battles off (the game's setting, kept over every power-on). */
		int Turbo = 1;
		bool bEncountersOff = false;
		/** The battle effects' flashes (SetBattleFlashes): 2 as the game draws them, 1 weak, 0 off. */
		int BattleFlashes = 2;
		/** XENO_FLASH_COUNT: game frames run (AfterFrame), the last one whose 2D layer was counted, and whether this build counts. */
		long long FramesAfter = 0, LayerCountedAt = -1;
		bool bCountLayer = false;
		/**
		 * The game's other disc, taken where the session asked for it (FDiscDrive): its image, boot program and file
		 * index, kept for every session powered on after (a state loaded, a restart); before the session and the loop,
		 * which must not outlive them.
		 */
		struct FAddedDisc
		{
			std::unique_ptr<FIso9660> Disc;
			std::unique_ptr<FPsxExecutable> Executable;
			std::unique_ptr<FGameFileIndex> Index;
			/** As DiscId names the disc played ("rus.disc2", "usa.disc2"), and the image's file. */
			std::string Id;
			std::string File;
		};
		std::array<FAddedDisc, 2> AddedDiscs;
		/**
		 * The voices from another disc (SetVoices): "ja" the undub's, "en" the USA's, empty the disc played's own. The voice
		 * discs Open found for a translation played (FindOriginalDisc), given to every session powered on (AddVoiceDisc),
		 * which reads its movies and battle voices from them; before the session, which must not outlive them.
		 */
		std::string VoiceChoice;
		std::array<FAddedDisc, 2> VoiceDiscs;
		/**
		 * "ja": a Japanese voice disc read through the movie splice (Xeno::FMovieSplice: its movies' pictures the played
		 * disc's of that number, its sound and all else its own), or null where it is read as it is; and why not, for the log.
		 */
		std::array<std::shared_ptr<Xeno::FMovieSplice>, 2> VoiceSplices;
		std::array<std::string, 2> VoiceSpliceWhyNot;
		/** The game's own saves (SetSaveFolder), given to every session powered on; before the session, which must not outlive it. */
		std::unique_ptr<FSaveStore> Saves;
		std::unique_ptr<FGameSession> Session;
		std::unique_ptr<FGameLoop> Loop;
		/**
		 * Session and Loop are another's (Observe): never destroyed here, let go of instead; the menus are that session's
		 * own (FMenuGameMenus, which the story walk's run gives it), the session seen last tells a new game from the same.
		 */
		bool bObserved = false;
		const FMenuGameMenus* ObservedMenus = nullptr;
		const FGameSession* ObservedSession = nullptr;
		/** Kept from Open: Restart powers the console on again with it. */
		std::optional<FDiscIdentity> Identity;
		/**
		 * The disc played, as Weltall names a disc's own files (DiscReleaseId: "usa.disc1"; the Russian translation's
		 * "rus.disc1", as its asset store is named; a patched copy Weltall knows ".patched" after its release's): what the
		 * display keys a movie's replacement by, beside the movie's number (a translation's movie is its own).
		 */
		std::string DiscId;

		/** The disc Open played (0 the first), the games folder, and the translation's image (empty: the USA disc). */
		int PlayedNumber = 0;
		std::string GamesFolder;
		std::string TranslationImage;
		/** The session's drive (IGameDiscDrive): a disc the session was not given is looked for where the player keeps them. */
		class FDiscDrive final : public IGameDiscDrive
		{
		public:
			explicit FDiscDrive(FImpl& InOwner) : Owner(InOwner) {}
			void Seek(int32 Number) override { Owner.SeekDisc(Number); }

		private:
			FImpl& Owner;
		};
		std::unique_ptr<FDiscDrive> Drive;
		/**
		 * A disc the session asked for and did not find (-1 none): the game waits on it (the story's "INSERT DISC 2", a
		 * save of that disc), the display says what to put where, and Step looks again every DiscLookSeconds, so an
		 * image put in meanwhile is taken without the player's confirming first. The folders' entries seen at the last
		 * look (names, sizes, times): unchanged, they are not scanned again.
		 */
		int WantedDisc = -1;
		std::chrono::steady_clock::time_point DiscLookedAt{};
		std::string DiscFoldersSeen;
		static constexpr double DiscLookSeconds = 1.0;

		/** The folders a disc is looked for in: the translation's image's own folder first, then the games folder. */
		std::vector<std::filesystem::path> DiscFolders() const
		{
			std::vector<std::filesystem::path> Folders;
			if (!TranslationImage.empty())
			{
				Folders.push_back(std::filesystem::absolute(std::filesystem::u8path(TranslationImage)).parent_path());
			}
			const std::filesystem::path Games = std::filesystem::absolute(std::filesystem::u8path(GamesFolder));
			std::error_code Error;
			if (Folders.empty() || !std::filesystem::equivalent(Folders[0], Games, Error))
			{
				Folders.push_back(Games);
			}
			return Folders;
		}

		/** A path as UTF-8 (the display's strings are). */
		static std::string Utf8Of(const std::filesystem::path& Path)
		{
			const std::u8string Name = Path.u8string();
			return std::string(Name.begin(), Name.end());
		}

		/** Every entry under the folders by name, size and time: what a scan of them would see. */
		static std::string FolderEntries(const std::vector<std::filesystem::path>& Folders)
		{
			std::string Seen;
			std::error_code Error;
			for (const std::filesystem::path& Folder : Folders)
			{
				for (auto It = std::filesystem::recursive_directory_iterator(Folder, std::filesystem::directory_options::skip_permission_denied, Error);
					 !Error && It != std::filesystem::recursive_directory_iterator(); It.increment(Error))
				{
					std::error_code Quiet;
					Seen += Utf8Of(It->path()) + '|' + std::to_string(It->is_regular_file(Quiet) ? It->file_size(Quiet) : 0) + '|'
						+ std::to_string(static_cast<long long>(It->last_write_time(Quiet).time_since_epoch().count())) + '\n';
				}
			}
			return Seen;
		}

		/** The image File opened as the session reads a disc (as Open opens the translation's): its boot program and index read; an error, or empty. */
		static std::string OpenAddedDisc(const std::filesystem::path& File, FAddedDisc& Out)
		{
			auto Image = FCdImage::Open(File);
			if (!Image)
			{
				return Image.Error().Message;
			}
			return OpenAddedImage(std::move(*Image), Out);
		}

		/** An image opened as the session reads a disc (OpenAddedDisc): its boot program and index read; an error, or empty. */
		static std::string OpenAddedImage(FCdImage Image, FAddedDisc& Out)
		{
			auto Disc = FIso9660::Open(std::move(Image));
			if (!Disc)
			{
				return Disc.Error().Message;
			}
			Out.Disc = std::make_unique<FIso9660>(std::move(*Disc));
			auto Program = ReadBootExecutable(*Out.Disc);
			if (!Program)
			{
				return "its boot program cannot be read";
			}
			auto Read = FGameFileIndex::Read(*Program);
			if (!Read)
			{
				return "its file index cannot be read: " + Read.Error().Message;
			}
			Out.Executable = std::make_unique<FPsxExecutable>(std::move(*Program));
			Out.Index = std::make_unique<FGameFileIndex>(std::move(*Read));
			return {};
		}

		/**
		 * The drive asked for disc Number (IGameDiscDrive::Seek): the one of the kind played, found by content
		 * (SurveyDiscs: the translation's disc of that number, the USA release's), opened, its program and index read
		 * and kept, and given to the session (AddDisc), as Weltall's game screen does (GameLoopScreen.cpp, SeekDisc). The
		 * session reads its files from the first disc, which holds every file; of the second only its movies (FindMovie
		 * over its index, the sectors of its image). Nothing found: wanted, and looked for again from Step.
		 */
		void SeekDisc(int32 Number)
		{
			if (Number < 0 || Number >= static_cast<int32>(AddedDiscs.size()) || Number == PlayedNumber || !Session || bObserved)
			{
				return;
			}
			FAddedDisc& Added = AddedDiscs[static_cast<std::size_t>(Number)];
			if (!Added.Index)
			{
				WantedDisc = Number;
				const std::vector<std::filesystem::path> Folders = DiscFolders();
				std::string Entries = FolderEntries(Folders);
				if (Entries == DiscFoldersSeen)
				{
					return;
				}
				DiscFoldersSeen = std::move(Entries);
				const bool bTranslation = !TranslationImage.empty();
				const Xeno::EDiscKind Kind = bTranslation ? (Number == 0 ? Xeno::EDiscKind::RussianDisc1 : Xeno::EDiscKind::RussianDisc2)
					: (Number == 0 ? Xeno::EDiscKind::UsaDisc1 : Xeno::EDiscKind::UsaDisc2);
				std::filesystem::path File;
				for (const std::filesystem::path& Folder : Folders)
				{
					if (File = Xeno::SurveyDiscs(Folder).First(Kind); !File.empty())
					{
						break;
					}
				}
				if (File.empty())
				{
					return;
				}
				FAddedDisc Opened;
				if (const std::string Why = OpenAddedDisc(File, Opened); !Why.empty())
				{
					std::fprintf(stderr, "xeno: disc %d at %s cannot be used: %s\n", Number + 1, Utf8Of(File).c_str(), Why.c_str());
					return;
				}
				// Named as Open names the disc played (DiscId): the Russian translation's "rus.disc<N>", any other as Weltall
				// knows it (an undub's "usa.undub.disc2", a patched copy's ".patched" after its release's).
				const TResult<FDiscIdentity> Taken = bTranslation ? TResult<FDiscIdentity>(MakeError("the translation's")) : IdentifyDisc(*Opened.Disc);
				Opened.Id = Taken ? std::string(DiscReleaseId(Taken->Release)) + (Taken->bPatched ? ".patched" : "")
					: (bTranslation ? std::string("rus") : std::string("usa")) + ".disc" + std::to_string(Number + 1);
				Opened.File = Utf8Of(File);
				Added = std::move(Opened);
				std::fprintf(stderr, "xeno: disc %d found where the game asked for it: %s\n", Number + 1, Added.File.c_str());
			}
			Session->AddDisc(Number, Added.Disc->Image(), *Added.Index);
			WantedDisc = -1;
			DiscFoldersSeen.clear();
		}

		/** The id of disc Number (0 the first) as DiscId names the disc played; empty for a disc not taken. */
		const std::string& IdOfDisc(int Number) const
		{
			static const std::string None;
			return Number == PlayedNumber ? DiscId : Number >= 0 && Number < static_cast<int>(AddedDiscs.size()) ? AddedDiscs[static_cast<std::size_t>(Number)].Id : None;
		}

		FDrawOptions Options;
		std::string PackFolder;
		/** The pack's pictures by name: 1 a .bc7, 2 a .png (the .png wins, as in the user's core). */
		std::unordered_map<uint64, uint8> Pack;
		std::string PagePackFolder;
		std::unordered_map<uint64, uint8> PagePack;
		/** Scenery regions resolved since the map loaded; the characters' and the 2D layer's every frame. */
		std::unordered_map<uint64, FHdHit> SceneryHits;
		std::unordered_map<uint64, FHdHit> FrameHits;
		/** Lookups take only what FrameHits holds (a battle's shadow, PushViewQuadAt): none of their own. */
		bool bHitsOnly = false;
		int HdUpload = 0, HdRect = 0, HdSplit = 0, FromVram = 0;
		/** Primitives whose picture holds only some of the texels they show (the rest drawn from VRAM); the sprite pieces among them. */
		int HdBeyond = 0, SpriteBeyond = 0, ScreenBeyond = 0;
		/** Semi-transparent primitives drawn from a pack picture with texels that do not blend; a battle's quads that are no sprite's part (glyphs). */
		int KindsPlainDrawn = 0, BattleGlyphs = 0, KindsRimDrawn = 0, KindsRimTexels = 0, KindsRimScenery = 0;
		FReadPicture Reader;
		/** Why regions found no picture (counted once per region resolved): no upload under them, more than one, a name the pack lacks. */
		mutable int MissNoUpload = 0, MissSplit = 0, MissName = 0;
		/** Drawn-rectangle hits by the column tried: a texel before, as given, a texel after. */
		mutable std::array<int, 3> RectHitsByShift{};
		mutable int PageHits = 0;
		mutable std::string MissLog;
		/** Which of the sweep's tallies a primitive that asks for a pack picture goes into (particles go into none). */
		enum class ETally : uint8 { None, Sprite, Screen };
		/** The sweep's tallies (FFrameInfo has what each means): sprites and scenery per BuildWorld, the 2D layer per BuildScreen. */
		int SpritePieces = 0, SpriteHd = 0, SpritePartial = 0, SpriteVram = 0, SpriteNoUpload = 0, SpriteAllInPack = 0, SpriteSplitGaps = 0, WholeFramesDrawn = 0;
		/** The whole frames' folders (FWholeFrames::Groups) whose pictures were asked for. */
		std::unordered_set<int> WholeGroupsAsked;
		/**
		 * The showcase (cheat "showcase:<signature>:<signature>...", 21.12.2026; a debug aid): whole frames stood in rows in the
		 * field's world, to the right of where the party's leader stood when it was asked for and behind, each drawn as the
		 * leader's own picture is (his matrix's turn and scale, his units per pixel, his colour): the redrawn people beside him.
		 * Base, Step and Row are world places; Matrix and the rest are the leader's as last seen.
		 */
		struct FShowcase
		{
			std::vector<uint64> Signatures;
			bool bPlace = false, bPlaced = false, bSeen = false;
			std::array<float, 3> Base{}, Step{}, Row{};
			FGteMatrix Matrix;
			float Unit = 0.0f, Z = 0.0f;
			uint32 ColorCode = 0;
			uint16 TexturePage = 0, Clut = 0;
		} Showcase;
		/** A battle frame's sprite drawers' whole frames (FindBattleWholeFrames): the picture, the parts' units per pixel, drawn yet. */
		std::vector<const FWholeFrame*> BattleWholeFrame;
		std::vector<float> BattleWholeFrameUnit;
		/**
		 * Per drawer: where a posed frame's picture lies (PlacePosedFrame): the view space of a point of the sprite's own pixels,
		 * a row a view axis - the step along X, along Y, and the place of (0, 0). bLaid false: drawn by its rectangle as ever.
		 */
		struct FPosedPlace
		{
			std::array<std::array<float, 3>, 3> Rows{};
			bool bLaid = false;
		};
		std::vector<FPosedPlace> BattlePosedPlace;
		/** Per drawer: the part through whose matrix the whole picture is drawn when it is not the first one's (FindBattlePartsFrame). */
		std::vector<const FSpriteQuad*> BattleWholeFrameAnchor;
		/** Per drawer: drawn whole with its parts' half-transparency (a dash's afterimages), its blend; Opaque otherwise. */
		std::vector<EBlend> BattleWholeFrameBlend;
		std::vector<char> BattleWholeFrameDrawn;
		/**
		 * A battle frame's sprite drawers found by their parts alone (FindBattlePartsFrame, 13.12.2026). One the game only
		 * moved is a whole frame of its own here, its rectangle moved (BattleMovedFrames; BattleWholeFrame points at it).
		 * One with parts turned or apart has each part drawn from the frame's picture: per drawer its frame
		 * (BattlePartsFrame), per quad of the frame's list its corners in the picture (BattlePartUv, BattlePartHas).
		 */
		std::vector<FWholeFrame> BattleMovedFrames;
		std::vector<const FPartsFrame*> BattlePartsFrame;
		std::vector<std::array<float, 8>> BattlePartUv;
		std::vector<char> BattlePartHas;
		/** Signatures of sprites no frame's parts match (a monster's, an effect's): not looked up by parts again. */
		std::unordered_set<uint64> PartsMisses;
		int ScreenTextured = 0, ScreenHd = 0, ScreenNoUpload = 0, ScreenAllInPack = 0;
		/** Sprite pieces and 2D primitives drawn from VRAM (in whole or in part) because their picture is not loaded yet. */
		int SpriteWaiting = 0, ScreenWaiting = 0;
		/** Sprite pieces found by content as the piece padded to whole units (FFrameInfo::SpritePadded). */
		int SpritePadded = 0;
		int SceneryHd = 0, SceneryVram = 0, SceneryHdMixed = 0;
		/** Field scenery polygons laid on one drawn before them, drawn nearer the eye (FFrameInfo::SceneryLaid). */
		int SceneryLaid = 0;
		/** Field scenery corners whose join does not hold this frame, drawn at their own model's place (FFrameInfo::SceneryUnjoined). */
		int SceneryUnjoined = 0;
		/** Field scenery polygons undrawn by the PS1 given to Godot as shadow casters only (BuildWorld, FlagShadowOnly). */
		int SceneryShadowOnly = 0;
		/** The last BuildWorld's triangles that blend (not opaque). */
		int WorldBlended = 0;
		/**
		 * On stderr, XENO_TALLY_LOG=1: each piece not wholly from the pack although every upload under it has a picture (the
		 * lookup's own failing); =2: every piece not wholly from the pack.
		 */
		const int TallyLog = std::getenv("XENO_TALLY_LOG") != nullptr ? std::atoi(std::getenv("XENO_TALLY_LOG")) : 0;
		/** XENO_SPRITE_PALETTES: the (upload, palette) pairs under the sprite pieces drawn, with their CLUT, until TakeSpritePalettes. */
		const bool bLogSpritePalettes = std::getenv("XENO_SPRITE_PALETTES") != nullptr;
		struct FSpritePalette
		{
			int ClutX = 0, ClutY = 0, Depth = 0;
			long long Pieces = 0;
			std::string Colours;
		};
		std::map<uint64, FSpritePalette> SpritePalettes;
		/** The pack's palettes by upload (ClassifySpriteQuad's report), built when first asked for. */
		std::unordered_map<uint32, std::vector<uint32>> PackByUpload;

		void NoteSpritePalettes(const FVram& Vram, const FTexturePage& Page, const FClutPosition& Clut, int MinU, int MinV, int Wide, int High)
		{
			const int Colours = Page.Depth == ETextureDepth::Indexed4 ? 16 : Page.Depth == ETextureDepth::Indexed8 ? 256 : 0;
			for (const FBeetleTexturePart& Part : PartsUnder(Vram, Page, Clut, MinU, MinV, Wide, High))
			{
				FSpritePalette& Entry = SpritePalettes[PackKey(Part.Upload, Part.Palette)];
				if (Entry.Pieces++ == 0)
				{
					Entry.ClutX = Clut.X;
					Entry.ClutY = Clut.Y;
					Entry.Depth = static_cast<int>(Page.Depth);
					for (int Color = 0; Color < Colours; ++Color)
					{
						char Unit[8];
						std::snprintf(Unit, sizeof(Unit), "%04x", Vram.TexelAt(Clut.X + Color, Clut.Y));
						Entry.Colours += Unit;
					}
				}
			}
		}
		/**
		 * On stderr, XENO_DUMP_2D=1: every primitive of a 2D list and every battle quad as it is pushed (corners with their
		 * texels, page, CLUT, blend, drawing area, texel bounds) and the path its texels took (DumpPath: the pack's picture
		 * by upload or by rectangle, cut along uploads, VRAM, waiting for its picture).
		 */
		const bool bDump2D = std::getenv("XENO_DUMP_2D") != nullptr;
		std::string DumpPath;

		/** A drawing not from the pack, noted for a frame report (FrameReport's summary). */
		struct FReportMiss
		{
			/** "sprite", "2D", "other" (particles, effects, world map pieces), "model" (a model's texture: scenery, gears, objects). */
			std::string Kind;
			/** The upload's name as the pack's files are named ("<upload>-<palette>"), a picture's file, or "-" (no upload tracked). */
			std::string Name;
			std::string Why;
			/** The upload's size in VRAM units, its texels per unit, where it lies in VRAM (-1 unknown). */
			int UnitsWide = 0, UnitsHigh = 0, Per = 1, UploadX = -1, UploadY = -1;
			std::string Who;
		};
		/**
		 * F6's frame report being built (FSession::FrameReport): the dumps' lines (XENO_DUMP_2D's, XENO_DUMP_OBJECTS',
		 * XENO_TALLY_LOG=2's, and the field's polygons and sprite pieces) go into Lines instead of stderr, and every drawing
		 * not from the pack is noted. Who: what is being drawn, for the notes (a sprite's actor and frame, a model).
		 */
		struct FFrameReport
		{
			std::string Lines;
			std::vector<FReportMiss> Misses;
			std::string Who;
		};
		FFrameReport* Report = nullptr;

		/**
		 * F6's state to go back to (SetRollingState): the newest quiet moment's (CaptureSaveState: where F5 would save), taken
		 * once RollingEvery frames have run since the last one (then tried every frame until the game is quiet: the try costs
		 * nothing where it is not), or the state F5 saved or a load began from; and every frame since it: its buttons,
		 * vertical blanks, whether the turbo ran it, the cheats used since (which a replay cannot repeat).
		 */
		int RollingEvery = 0;
		std::optional<FSaveState> Rolling;
		std::string RollingFrom;
		std::chrono::steady_clock::time_point RollingAt;
		std::vector<uint16> InputsSince;
		long long VblanksSince = 0;
		int TurboStepsSince = 0, CheatsSince = 0;
		/** The captures' costs (for choosing RollingEvery): tries, captures, their total and longest time; the longest failed try. */
		long long RollingTries = 0, RollingCaptures = 0;
		double RollingUsecTotal = 0.0, RollingUsecLongest = 0.0, RollingTryUsecLongest = 0.0;

		/** The game from State on (captured, saved, loaded): no frames since it yet. */
		void RollFrom(std::optional<FSaveState> State, const char* From)
		{
			Rolling = std::move(State);
			RollingFrom = Rolling ? From : "";
			RollingAt = std::chrono::steady_clock::now();
			InputsSince.clear();
			VblanksSince = 0;
			TurboStepsSince = 0;
			CheatsSince = 0;
		}

		/** A dump's text: into the frame report being built, else onto stderr (the XENO_DUMP_* variables). */
		void Dump(const char* Format, ...) const
		{
			char Text[1024];
			va_list Arguments;
			va_start(Arguments, Format);
			const int Length = std::vsnprintf(Text, sizeof(Text), Format, Arguments);
			va_end(Arguments);
			if (Length < 0)
			{
				return;
			}
			if (Report != nullptr)
			{
				Report->Lines.append(Text, static_cast<std::size_t>(std::min<int>(Length, static_cast<int>(sizeof(Text)) - 1)));
			}
			else
			{
				std::fputs(Text, stderr);
			}
		}
		/** The 2D primitives' and quads' dump: XENO_DUMP_2D, or a frame report. */
		bool Dumping2D() const { return bDump2D || Report != nullptr; }
		/** XENO_TALLY_LOG's level; a frame report takes every piece not wholly from the pack (2). */
		int TallyLevel() const { return Report != nullptr ? 2 : TallyLog; }

		/** For a frame report: an upload under a drawing not from the pack (its first unit in VRAM worked out as LogMiss does). */
		void NoteReportPart(const char* Kind, const FTexturePage& Page, int U0, int V0, const FBeetleTexturePart& Part, const std::string& Why)
		{
			const int Per = TexelsPerUnit(Page.Depth);
			const int FromTexel = U0 + Part.U - Part.FromU;
			FReportMiss Miss;
			Miss.Kind = Kind;
			Miss.Name = BeetleTextureFileName({Part.Upload, Part.Palette});
			Miss.Why = Why;
			Miss.UnitsWide = Part.UploadUnitsWide;
			Miss.UnitsHigh = Part.UploadUnitsHigh;
			Miss.Per = Per;
			Miss.UploadX = Page.X + (FromTexel >= 0 ? FromTexel / Per : -((-FromTexel + Per - 1) / Per));
			Miss.UploadY = Page.Y + V0 + Part.V - Part.FromV;
			Miss.Who = Report->Who;
			Report->Misses.push_back(std::move(Miss));
		}
		/** The pack's palettes of an upload besides the one asked for (built when first asked for, as NoteSpriteMiss does). */
		int OtherPalettes(const FBeetleTexturePart& Part)
		{
			if (PackByUpload.empty())
			{
				for (const auto& [Key, Kind] : Pack)
				{
					PackByUpload[static_cast<uint32>(Key >> 32)].push_back(static_cast<uint32>(Key));
				}
			}
			const auto Found = PackByUpload.find(Part.Upload);
			return Found == PackByUpload.end() ? 0 : static_cast<int>(Found->second.size());
		}
		/**
		 * For a frame report: whose a field character's quad is: its actor and pass, the sprite file the actor's sprite was
		 * made from (a party slot's: the character's set, as the user's layouts name it, <427 + character>_0; or the map's),
		 * and the frame it shows (the core counts from 1, the layouts from 0).
		 */
		static std::string SpriteWho(const FFieldProgram& Field, const FFieldCharacterView& Character)
		{
			const int Actor = static_cast<int>(Character.BlendKey >> 3);
			std::string Who = "actor " + std::to_string(Actor) + " pass " + std::to_string(Character.BlendKey & 7);
			const FFieldSprites& Sprites = Field.Runtime().Sprites();
			const FSprite* Sprite = Sprites.SpriteOf(Actor);
			if (Sprite == nullptr)
			{
				return Who;
			}
			std::string File = "sprite file not known";
			const FEventContext& Context = Field.Runtime().Context();
			for (int Slot = 0; Context.PartySprites != nullptr && Slot < FPartySpriteFiles::Slots; ++Slot)
			{
				if (Sprite->PrimaryFile == &Context.PartySprites->Buffer(Slot))
				{
					const int Number = Context.PartySprites->File(Slot);
					File = "party slot " + std::to_string(Slot) + " file " + std::to_string(Number)
						+ (Number < FPartySpriteFiles::FirstGearFile ? " (set " + std::to_string(427 + Number) + "_0)" : " (a gear's)");
				}
			}
			for (int Slot = 0; Sprites.MapFile(Slot) != nullptr; ++Slot)
			{
				if (Sprite->PrimaryFile == Sprites.MapFile(Slot))
				{
					File = "map sprite file " + std::to_string(Slot);
				}
			}
			if (Sprite->CurrentFile != nullptr && Sprite->CurrentFile != Sprite->PrimaryFile)
			{
				File += ", playing another file's animation";
			}
			return Who + ", " + File + ", frame " + std::to_string(Sprite->Frame) + " (layout frame " + std::to_string(static_cast<int>(Sprite->Frame) - 1) + ")";
		}

		/**
		 * A sprite the field cuts at its wading line (24.12.2026: Fei and Citan in the dark hold, map 60; their whole frames
		 * were passed over and they came in the pack's old pieces): Full takes all its parts uncut, placed as the cut drawing
		 * places them (without the anchor groups), and Line the line in the sprite's own units. False when the pieces drawn
		 * (Cut) are not this sprite's parts cut at that line: another sprite stands in for it, or it has changed since.
		 */
		static bool WadingParts(const FFieldProgram& Field, const FFieldCharacterView& View, const std::vector<const FSpriteQuad*>& Cut,
			std::vector<FSpriteQuad>& Full, float& Line)
		{
			const int32 Actor = static_cast<int32>(View.BlendKey >> 3);
			const FSprite* Sprite = Field.Runtime().Sprites().SpriteOf(Actor);
			const FEventActorState* State = Field.Runtime().Context().StateOf(Actor);
			if (Sprite == nullptr || State == nullptr || Cut.empty())
			{
				return false;
			}
			// A line far below every part cuts nothing.
			constexpr int32 FarLine = 1024;
			Full.clear();
			DrawSpritePartsClipped(*Sprite, Cut.front()->Matrix, Cut.front()->OtIndex, ESpriteClip::KeepAbove, FarLine, Full);
			std::vector<FSpriteQuad> Again;
			DrawSpritePartsClipped(*Sprite, Cut.front()->Matrix, Cut.front()->OtIndex, View.Clip, State->DrawSize, Again);
			if (Again.size() != Cut.size())
			{
				return false;
			}
			for (std::size_t Number = 0; Number < Cut.size(); ++Number)
			{
				const FSpriteQuad& Is = *Cut[Number];
				const FSpriteQuad& Made = Again[Number];
				if (Is.U0 != Made.U0 || Is.U1 != Made.U1 || Is.V0 != Made.V0 || Is.V1 != Made.V1 || Is.TexturePage != Made.TexturePage || Is.Clut != Made.Clut)
				{
					return false;
				}
				for (std::size_t Corner = 0; Corner < 4; ++Corner)
				{
					if (Is.Corners[Corner][0] != Made.Corners[Corner][0] || Is.Corners[Corner][1] != Made.Corners[Corner][1])
					{
						return false;
					}
				}
			}
			Line = static_cast<float>(static_cast<int32>(State->DrawSize) << Sprite->SizeShift());
			return true;
		}

		/** XENO_WITHOUT_T8=1: draws as before the fixes of 13.11 (caption rows, window frames, pictures short of a piece), for comparisons. */
		static bool WithoutTask8()
		{
			static const bool bWithout = std::getenv("XENO_WITHOUT_T8") != nullptr;
			return bWithout;
		}

		/** XENO_WITHOUT_T9=1: a pack picture's rim over a transparent texel drawn plain, as before 13.11 afternoon (for comparisons). */
		static bool WithoutTask9()
		{
			static const bool bWithout = std::getenv("XENO_WITHOUT_T9") != nullptr;
			return bWithout;
		}

		/**
		 * Which texels of a pack picture blend (TexelKinds): the GPU blends a semi-transparent primitive's texel only where
		 * its colour has bit 15 set, and the pack's pictures do not carry that (a BC7's alpha is not the texel's kind as
		 * Beetle's dumps mark it: the battle's command ring's picture has alpha 255 on 82 % of its visible points over
		 * blending texels, a menu window frame's picture alpha 0 on the points it draws over plain ones), so each picture
		 * texel takes the kind of the original texel under it, as Weltall's renderer gives a picture without kinds
		 * (TextureModLibrary.h, bKindsFromAlpha). A transparent texel (colour 0) has no kind: the GPU never draws it. A
		 * picture's rim drawn past the original's edge over it shows the drawn texel beside it and takes that one's kind
		 * (the display looks for the nearest, main.gd PICTURE_KINDS): 0 marks it.
		 * Kept by the picture's key: a pack picture's name is its texels' and CLUT's, so its kinds never change; a "page:"
		 * key is the scene's (forgotten with it).
		 */
		struct FTexelKinds
		{
			int U = 0, V = 0, Width = 0, Height = 0;
			std::vector<uint8> Blends;
			bool bMixed = false, bPlain = false;
		};
		std::unordered_map<std::string, FTexelKinds> KindsOf;
		static constexpr uint8 KindTransparent = 0, KindPlain = 128, KindBlends = 255;

		/** Notes the kinds of the picture Key, which holds Width x Height texels of the page from (U, V) on (page texels). */
		void NoteKinds(const std::string& Key, const FVram& Vram, const FTexturePage& Page, const FClutPosition& Clut, int U, int V, int Width, int Height)
		{
			if (WithoutTask8() || Key.empty() || Width <= 0 || Height <= 0 || Width > 1024 || Height > 1024 || KindsOf.contains(Key))
			{
				return;
			}
			FTexelKinds& Kinds = KindsOf[Key];
			Kinds.U = U;
			Kinds.V = V;
			Kinds.Width = Width;
			Kinds.Height = Height;
			Kinds.Blends.resize(static_cast<std::size_t>(Width * Height));
			bool bBlends = false, bPlain = false;
			for (int Row = 0; Row < Height; ++Row)
			{
				for (int Column = 0; Column < Width; ++Column)
				{
					const uint16 Color = TexelColor(Vram, Page, Clut, U + Column, V + Row);
					const bool bBlending = Color != 0 && (Color & 0x8000) != 0;
					bBlends = bBlends || bBlending;
					bPlain = bPlain || (Color != 0 && !bBlending);
					Kinds.Blends[static_cast<std::size_t>(Row * Width + Column)] =
						bBlending ? KindBlends : Color != 0 || WithoutTask9() ? KindPlain : KindTransparent;
				}
			}
			Kinds.bMixed = bBlends && bPlain;
			Kinds.bPlain = bPlain;
		}

		/**
		 * Counts a semi-transparent primitive drawn from the picture Key whose own texels U0..U1, V0..V1 (page texels,
		 * inclusive) hold a transparent texel with a blending one within two texels among them: the picture's rim there
		 * blends now (main.gd PICTURE_KINDS looks that far), where it was drawn plain.
		 */
		void NoteRim(const std::string& Key, int U0, int V0, int U1, int V1)
		{
			const auto Found = KindsOf.find(Key);
			if (Found == KindsOf.end() || WithoutTask9())
			{
				return;
			}
			const FTexelKinds& Kinds = Found->second;
			const auto KindAt = [&Kinds](int U, int V)
			{
				const int Column = U - Kinds.U, Row = V - Kinds.V;
				return Column < 0 || Row < 0 || Column >= Kinds.Width || Row >= Kinds.Height ? KindTransparent
																							 : Kinds.Blends[static_cast<std::size_t>(Row * Kinds.Width + Column)];
			};
			int Rim = 0;
			for (int V = V0; V <= V1; ++V)
			{
				for (int U = U0; U <= U1; ++U)
				{
					if (KindAt(U, V) != KindTransparent)
					{
						continue;
					}
					bool bNearBlending = false;
					for (int Y = std::max(V0, V - 2); Y <= std::min(V1, V + 2) && !bNearBlending; ++Y)
					{
						for (int X = std::max(U0, U - 2); X <= std::min(U1, U + 2) && !bNearBlending; ++X)
						{
							bNearBlending = KindAt(X, Y) == KindBlends;
						}
					}
					Rim += bNearBlending ? 1 : 0;
				}
			}
			KindsRimDrawn += Rim > 0 ? 1 : 0;
			KindsRimTexels += Rim;
			// A scene's model on a page with pictures laid in (only where a picture of the pack covers the texel can a rim be there).
			KindsRimScenery += Rim > 0 && Key.rfind("page:", 0) == 0 ? 1 : 0;
		}

		/**
		 * NoteKinds, and counts a semi-transparent primitive drawn from the picture whose texels are not all blending (drawn
		 * otherwise than before the kinds were taken from VRAM: all its texels blended then).
		 */
		void NoteSemiPicture(const std::string& Key, const FVram& Vram, const FTexturePage& Page, const FClutPosition& Clut, int U, int V, int Width, int Height)
		{
			NoteKinds(Key, Vram, Page, Clut, U, V, Width, Height);
			const auto Found = KindsOf.find(Key);
			KindsPlainDrawn += Found != KindsOf.end() && Found->second.bPlain ? 1 : 0;
		}

		void DumpCorners(const std::array<FCorner, 4>& Corners, int Count) const
		{
			for (int Corner = 0; Corner < Count; ++Corner)
			{
				const FCorner& At = Corners[static_cast<std::size_t>(Corner)];
				Dump(" (%g,%g uv %g,%g)", At.Pos[0], At.Pos[1], At.U, At.V);
			}
		}

		/**
		 * One line for a piece not wholly from the pack: why (no upload, uploads lacking, all in pack), its page, CLUT and
		 * texels, its corners' places (screen pixels for the 2D layer, Godot's view space for sprites) and each upload under
		 * it: its name, where the upload lies in VRAM (units) and its size.
		 */
		void LogMiss(ETally Tally, const char* How, const FTexturePage& Page, const FClutPosition& Clut, int U0, int V0, int Wide, int High,
			const std::array<FCorner, 4>& Corners, int Count, const std::vector<FBeetleTexturePart>& Parts, int Lacking, const FVram* Vram = nullptr)
		{
			const bool bAllIn = !Parts.empty() && Lacking == 0;
			if (TallyLevel() < 1 || (TallyLevel() < 2 && !bAllIn))
			{
				return;
			}
			const char* Kind = Tally == ETally::Sprite ? "sprite" : Tally == ETally::Screen ? "2D" : "other";
			Dump("miss %s %s %s page %d,%d depth %d clut %d,%d region u %d v %d %dx%d at", Kind, How,
				Parts.empty() ? "no-upload" : bAllIn ? "all-in-pack" : "lacking", Page.X, Page.Y, static_cast<int>(Page.Depth), Clut.X, Clut.Y, U0, V0, Wide,
				High);
			for (int Corner = 0; Corner < Count; ++Corner)
			{
				const FCorner& At = Corners[static_cast<std::size_t>(Corner)];
				Dump(" (%g,%g uv %g,%g)", At.Pos[0], At.Pos[1], At.U, At.V);
			}
			const int Per = TexelsPerUnit(Page.Depth);
			for (const FBeetleTexturePart& Part : Parts)
			{
				// The upload's first unit: the part's first texel in VRAM, less where the part begins in its upload.
				const int FromTexel = U0 + Part.U - Part.FromU;
				const int UploadX = Page.X + (FromTexel >= 0 ? FromTexel / Per : -((-FromTexel + Per - 1) / Per)), UploadY = Page.Y + V0 + Part.V - Part.FromV;
				Dump(" [%s%s upload at %d,%d %dx%d units, part u %d v %d %dx%d]", BeetleTextureFileName({Part.Upload, Part.Palette}).c_str(),
					HasPicture(Part) ? " in-pack" : "", UploadX, UploadY, Part.UploadUnitsWide, Part.UploadUnitsHigh, Part.U, Part.V, Part.Width, Part.Height);
			}
			Dump("\n");
			if (Report == nullptr)
			{
				return;
			}
			// The report's notes: each upload under the piece without its picture (by its name, or found by content), why.
			if (Parts.empty())
			{
				FReportMiss Miss;
				Miss.Kind = Kind;
				Miss.Name = "-";
				Miss.Why = std::string(How) + ": no upload tracked under it (the port's own rows, or written by the CPU)";
				Miss.Who = Report->Who;
				Report->Misses.push_back(std::move(Miss));
				return;
			}
			const uint32 View = PackTextureView(Page, Clut);
			for (const FBeetleTexturePart& Part : Parts)
			{
				const bool bByName = HasPicture(Part);
				const bool bByContent = !bByName && Vram != nullptr && HasPictureThrough(*Vram, View, Part, true);
				if (bAllIn || (!bByName && !bByContent))
				{
					std::string Why = std::string(How) + (bAllIn ? ": every upload under it is in the pack (the lookup's own failing)"
						: ": not in the pack, none found by content");
					if (!bAllIn)
					{
						if (const int Others = OtherPalettes(Part); Others > 0)
						{
							Why += " (the pack has this upload under " + std::to_string(Others) + " other palette" + (Others > 1 ? "s" : "") + ")";
						}
					}
					NoteReportPart(Kind, Page, U0, V0, Part, Why);
				}
			}
		}
		/** Upload names the pack lacks under pieces not wholly from it, until TakeMissingNames. */
		std::set<std::string> MissingNames;
		/** Whether a scenery region on a page with pictures has texels outside the pack's pictures, since the map loaded. */
		std::unordered_map<uint64, bool> SceneryMixed;

		/** Forgets what was worked out for the map in VRAM (a new map, pack, options or game). */
		void ForgetScenery()
		{
			SceneryHits.clear();
			SceneryMixed.clear();
			PageStates.clear();
			PageKeys.clear();
			UsedIndices.clear();
			// The palette hold's anchors are the scene's (SetOptions keeps them: the same scene drawn another way).
			PaletteSeen[0].clear();
			PaletteSeen[1].clear();
		}

		bool HasPicture(const FBeetleTexturePart& Part) const
		{
			return InPack(PackKey(Part.Upload, Part.Palette)) != nullptr || InPack(PackKey(Part.Upload, Part.ReducedPalette)) != nullptr;
		}

		/** HasPicture, a picture found through a palette agreeing on the part's colours counted too (PictureName). */
		bool HasPictureThrough(const FVram& Vram, uint32 View, const FBeetleTexturePart& Part, bool bByContent = false) const
		{
			return PictureName(Vram, View, Part, bByContent) != 0;
		}

		/**
		 * A piece not wholly drawn from the pack, tallied: the names of the uploads under it the pack has no picture of
		 * (by the full CLUT, as the pack names most pictures), no upload under it at all, or every upload under it in the
		 * pack (the lookup's own failing: the region reaches past them or is not cut). Returns the uploads lacking.
		 */
		int TallyMiss(ETally Tally, const std::vector<FBeetleTexturePart>& Parts)
		{
			int Lacking = 0;
			for (const FBeetleTexturePart& Part : Parts)
			{
				if (!HasPicture(Part))
				{
					++Lacking;
					MissingNames.insert(BeetleTextureFileName({Part.Upload, Part.Palette}));
				}
			}
			if (Parts.empty())
			{
				++(Tally == ETally::Sprite ? SpriteNoUpload : ScreenNoUpload);
			}
			else if (Lacking == 0)
			{
				++(Tally == ETally::Sprite ? SpriteAllInPack : ScreenAllInPack);
			}
			if (Tally == ETally::Sprite && bLogSpritePalettes)
			{
				NoteSpriteMiss(Parts, Lacking);
			}
			return Lacking;
		}

		/**
		 * With XENO_SPRITE_PALETTES: a sprite piece not wholly from the pack, by class and the names under it (TakeSpriteMisses):
		 * "a" an upload under it the pack has under no palette, "b" one it has only under other palettes, "c" every upload
		 * under it has its picture (the lookup's own failing), "d" no upload tracked under it, "beyond" a picture holding
		 * fewer texels than the piece shows.
		 */
		std::map<std::pair<std::string, std::string>, long long> SpriteMisses;

		void NoteSpriteMiss(const std::vector<FBeetleTexturePart>& Parts, int Lacking)
		{
			if (PackByUpload.empty())
			{
				for (const auto& [Key, Kind] : Pack)
				{
					PackByUpload[static_cast<uint32>(Key >> 32)].push_back(static_cast<uint32>(Key));
				}
			}
			if (Parts.empty())
			{
				++SpriteMisses[{"d", "-"}];
				return;
			}
			for (const FBeetleTexturePart& Part : Parts)
			{
				const bool bHas = HasPicture(Part);
				if (Lacking > 0 && bHas)
				{
					continue;
				}
				const auto Found = PackByUpload.find(Part.Upload);
				++SpriteMisses[{Lacking == 0 ? "c" : Found != PackByUpload.end() ? "b" : "a", BeetleTextureFileName({Part.Upload, Part.Palette})}];
			}
		}

		/** The parts of uploads under a primitive's texels, as Resolve looks them up (none when they lie outside the page). */
		static std::vector<FBeetleTexturePart> PartsUnder(const FVram& Vram, const FTexturePage& Page, const FClutPosition& Clut, int MinU, int MinV,
			int Wide, int High)
		{
			if (MinU < 0 || MinV < 0 || MinU >= 256 || MinV >= 256)
			{
				return {};
			}
			FTextureRegion Region;
			Region.View = PackTextureView(Page, Clut);
			Region.U = static_cast<uint8>(MinU);
			Region.V = static_cast<uint8>(MinV);
			Region.Width = static_cast<uint16>(std::clamp(Wide, 1, 256 - MinU));
			Region.Height = static_cast<uint16>(std::clamp(High, 1, 256 - MinV));
			return BeetleTextureParts(Vram, Region);
		}

		/** Whether a scenery polygon's texels (MinU..MaxU, MinV..MaxV, last ones included) lie wholly in uploads the pack has pictures of. */
		bool SceneryRegionMixed(const FVram& Vram, const FTexturePage& Page, const FClutPosition& Clut, float MinU, float MinV, float MaxU, float MaxV)
		{
			const int U0 = std::clamp(static_cast<int>(std::floor(MinU)), 0, 255), V0 = std::clamp(static_cast<int>(std::floor(MinV)), 0, 255);
			const int Wide = std::clamp(static_cast<int>(std::ceil(MaxU)) - U0 + 1, 1, 256 - U0);
			const int High = std::clamp(static_cast<int>(std::ceil(MaxV)) - V0 + 1, 1, 256 - V0);
			const uint64 Key = static_cast<uint64>(PackTextureView(Page, Clut)) | static_cast<uint64>(U0) << 32 | static_cast<uint64>(V0) << 40
				| static_cast<uint64>(Wide - 1) << 48 | static_cast<uint64>(High - 1) << 56;
			// The pictures laid in may change with the page's state (an animated palette's): the answer is the state's.
			const uint64 StateKey = Key ^ static_cast<uint64>(PageState(Vram, PackTextureView(Page, Clut))) * 0x9E3779B97F4A7C15ull;
			const auto Found = SceneryMixed.find(StateKey);
			if (Found != SceneryMixed.end())
			{
				return Found->second;
			}
			const std::vector<FBeetleTexturePart> Parts = PartsUnder(Vram, Page, Clut, U0, V0, Wide, High);
			const FCallerScope Caller(PictureCaller, SceneryCaller);
			bool bMixed = Parts.empty();
			int Covered = 0;
			for (const FBeetleTexturePart& Part : Parts)
			{
				bMixed = bMixed || !HasPictureThrough(Vram, PackTextureView(Page, Clut), Part);
				Covered += Part.Width * Part.Height;
			}
			// Texels outside every tracked upload show the page's own (Covered over-counts only where uploads overlap).
			bMixed = bMixed || Covered < Wide * High;
			return SceneryMixed.emplace(StateKey, bMixed).first->second;
		}

		/** Powers the console on with the opened disc and sound, and sets the player's settings the bridge plays with. */
		std::string PowerOn()
		{
			auto Started = FGameSession::PowerOn(Disc->Image(), *Index, *Executable, *Identity, *Sound);
			if (!Started)
			{
				return Started.Error().Message;
			}
			Session = std::move(*Started);
			// The other disc taken before (a state of it loaded, a restart), and the drive that looks for it when it is not.
			for (std::size_t Number = 0; Number < AddedDiscs.size(); ++Number)
			{
				if (AddedDiscs[Number].Index)
				{
					Session->AddDisc(static_cast<int32>(Number), AddedDiscs[Number].Disc->Image(), *AddedDiscs[Number].Index);
				}
			}
			// The voices from another disc (SetVoices, Open found them): its movies and battle voices read from it.
			bool bVoiceDisc = false;
			if (!VoiceChoice.empty())
			{
				const EVoiceLanguage Language = VoiceChoice == "ja" ? EVoiceLanguage::Japanese : EVoiceLanguage::English;
				for (std::size_t Number = 0; Number < VoiceDiscs.size(); ++Number)
				{
					if (VoiceDiscs[Number].Index)
					{
						Session->AddVoiceDisc(Language, static_cast<int32>(Number), VoiceDiscs[Number].Disc->Image(), *VoiceDiscs[Number].Index);
						bVoiceDisc = true;
					}
				}
			}
			if (!Drive)
			{
				Drive = std::make_unique<FDiscDrive>(*this);
			}
			Session->SetDiscDrive(Drive.get());
			WantedDisc = -1;
			// The game's own controls and camera, as the core's tests play; gears as their sprites for now.
			FPlayerSettings Settings = Session->Settings();
			Settings.Controls.bAlwaysRun = false;
			Settings.Controls.bWalkIntoDoors = false;
			Settings.Controls.DoorPause = NoDoorPause;
			Settings.Camera.bSteadyFollow = false;
			Settings.Field.GearModels = EFieldGearModels::Off;
			// XENO_ORIGINAL_CULLING=1 (for comparisons): the original's culling of the field's and the battle's polygons (made for
			// its 320-pixel screen) instead of Weltall's InRange (everything a wider view can show).
			if (std::getenv("XENO_ORIGINAL_CULLING") != nullptr)
			{
				Settings.Field.Culling = EFieldCulling::Original;
			}
			// Sprites' mirrored pieces where the original draws them (up to three texels right of where Weltall's fix puts them):
			// the texture pack was drawn over the original's frames. XENO_ALIGNED=1 keeps Weltall's fix (for comparisons).
			Settings.Fixes.Field.bSpriteFramesAligned = std::getenv("XENO_ALIGNED") != nullptr;
			// The Russian translation's field program: its windows' lines and typing (FEventOptions::bRussianWindows).
			// XENO_USA_WINDOWS=1 keeps the USA program's windows with the Russian text (for comparisons).
			Settings.Fixes.Field.bRussianWindows = bRussianWindows && std::getenv("XENO_USA_WINDOWS") == nullptr;
			// The cheat "random battles off" is Weltall's own balance setting (FGameBalance::Encounters, its menu's "Encounters: None").
			if (bEncountersOff)
			{
				Settings.Balance.Encounters = EEncounterRate::None;
			}
			// The undub's voices: Automatic would be the English, the translation played as USA disc 1 (English voices from
			// the USA's disc are Automatic's already).
			if (bVoiceDisc && VoiceChoice == "ja")
			{
				Settings.VoiceLanguage = EVoiceLanguage::Japanese;
			}
			Session->SetSettings(Settings);
			// The Menu the field (and the title) runs inside itself, as Weltall's game screen gives it (GameLoopScreen.cpp,
			// Start): without it a menu stops the game. No settings kept, no keys: the original's menus.
			Session->SetMenus(Menus.get());
			// The game's own saves, as Weltall's game screen gives them (GameLoopScreen.cpp, Start: SetSaves).
			Session->SetSaves(Saves.get());
			ResetScreens();
			return {};
		}

		/**
		 * Everything worked out from the game that ran before (a state loaded over it): the scenery's caches and pages, the
		 * movie followed, the display's pictures of the screen and the VRAM patched with them. The next frame of the new
		 * game is a new scene (SceneKey), so its pages are built again.
		 */
		/** A gliding figure as last shown: its picture, the height shown and the tick of it. */
		struct FGlide
		{
			std::string Picture;
			float Shown = 0.0f;
			int64_t Tick = 0;
		};
		std::unordered_map<uint32, FGlide> Glides;

		/**
		 * How far below its frame's own height a bobbing figure shows, in its own pixels. The sign over the road (map 509,
		 * 25.12.2026) steps one pixel every second tick, between the ticks the camera moves in, and seemed to tremble; it
		 * goes half a pixel every tick instead, never more than a pixel behind its frame.
		 */
		float GlideOf(uint32 Key, const FWholeFrame& Picture, int64_t Tick)
		{
			constexpr float PerTick = 0.5f, Farthest = 1.5f;
			const float Own = static_cast<float>(Picture.Y0);
			const auto [At, bNew] = Glides.try_emplace(Key, FGlide{Picture.Picture, Own, Tick});
			FGlide& Its = At->second;
			const int64_t Passed = Tick - Its.Tick;
			if (bNew || Its.Picture != Picture.Picture || Passed < 0 || Passed > 4 || std::abs(Own - Its.Shown) > Farthest)
			{
				Its = {Picture.Picture, Own, Tick};
				return 0.0f;
			}
			const float Step = PerTick * static_cast<float>(Passed);
			Its.Shown += std::clamp(Own - Its.Shown, -Step, Step);
			Its.Tick = Tick;
			return Its.Shown - Own;
		}

		void ForgetGame()
		{
			Glides.clear();
			ForgetScenery();
			FrameHits.clear();
			SceneKey = -1;
			ResetScreens();
			ScreenPictures.clear();
			PictureGivenAt.clear();
			PatchedVram.clear();
			PatchedStamp = 0;
			// Another game: F6's state to go back to was the old one's.
			RollFrom(std::nullopt, "");
		}

		const FFieldProgram* Field() const { return Loop ? Loop->Field() : nullptr; }
		const FFieldFrame* Frame() const { return Field() != nullptr ? Field()->LatestFrame() : nullptr; }

		std::string PathOf(uint64 Key, uint8 Kind) const
		{
			char Name[32];
			std::snprintf(Name, sizeof(Name), "%x-%x", static_cast<uint32>(Key >> 32), static_cast<uint32>(Key));
			if (Kind == OverlayKind)
			{
				return OverlayFolder + "/" + Name + ".png";
			}
			return PackFolder + "/" + Name + (Kind == 2 ? ".png" : ".bc7");
		}

		/**
		 * XENO_PACK_OVERLAY=<folder> (07.12.2026): pictures put over the pack's, by the same names (<upload>-<palette>.png):
		 * the scenery's tile atlases repaired (tools/tile_atlas.py), the pack itself untouched. Read with the pack (SetPack).
		 */
		static constexpr uint8 OverlayKind = 3;
		std::string OverlayFolder;

		void AddPackOverlay()
		{
			const char* Folder = std::getenv("XENO_PACK_OVERLAY");
			if (Folder == nullptr || *Folder == 0)
			{
				return;
			}
			OverlayFolder = std::filesystem::path(Folder).generic_string();
			int Count = 0;
			std::error_code Error;
			for (std::filesystem::directory_iterator Entry(std::filesystem::u8path(Folder), Error), End; !Error && Entry != End; Entry.increment(Error))
			{
				if (Entry->path().extension() != ".png")
				{
					continue;
				}
				if (const auto Name = BeetleTextureNameOf(Entry->path().stem().string()))
				{
					Pack[PackKey(Name->Upload, Name->Palette)] = OverlayKind;
					++Count;
				}
			}
			std::fprintf(stderr, "pack overlay: %d pictures from %s\n", Count, Folder);
		}

		const uint8* InPack(uint64 Key) const
		{
			const auto Found = Pack.find(Key);
			return Found != Pack.end() ? &Found->second : nullptr;
		}

		/**
		 * The pack's picture for the texels a primitive shows (MinU, MinV, Wide x High of its page through its CLUT):
		 * as Beetle names them, the upload under them and the CLUT; for a sprite's piece of a 4-bit page, failing that, as
		 * the user's core names a piece drawn from a page loaded in strips, the drawn rectangle's units (one word more to
		 * the right, one row less) and the CLUT.
		 */
		static FTextureRegion WholePage(uint32 View)
		{
			FTextureRegion Region;
			Region.View = View;
			Region.Width = 256;
			Region.Height = 256;
			return Region;
		}

		FHdHit Resolve(const FVram& Vram, const FTexturePage& Page, const FClutPosition& Clut, int MinU, int MinV, int Wide, int High, bool bSprite) const
		{
			FHdHit Hit;
			Wide = std::clamp(Wide, 1, 256 - MinU);
			High = std::clamp(High, 1, 256 - MinV);
			FTextureRegion Region;
			Region.View = PackTextureView(Page, Clut);
			Region.U = static_cast<uint8>(MinU);
			Region.V = static_cast<uint8>(MinV);
			Region.Width = static_cast<uint16>(Wide);
			Region.Height = static_cast<uint16>(High);
			const int Per = TexelsPerUnit(Page.Depth);
			const std::vector<FBeetleTexturePart> Parts = BeetleTextureParts(Vram, Region);
			bool bCovered = false;
			const FCallerScope Caller(PictureCaller, bSprite ? "sprite" : "piece");
			for (const FBeetleTexturePart& Part : Parts)
			{
				if (Part.U != 0 || Part.V != 0 || Part.Width < Wide || Part.Height < High)
				{
					continue; // the primitive's texels reach past this upload
				}
				bCovered = true;
				if (const uint64 Name = PictureName(Vram, Region.View, Part, true))
				{
					if (const uint8* Kind = InPack(Name))
					{
						Hit.Kind = FHdHit::Upload;
						Hit.Texture = PathOf(Name, *Kind);
						if (const auto Alias = AliasFound.find(PackKey(Part.Upload, Part.Palette)); Alias != AliasFound.end() && Alias->second.Key == Name)
						{
							Hit.Added = Alias->second.Added;
						}
						Hit.AddU = static_cast<float>(Part.FromU - MinU);
						Hit.AddV = static_cast<float>(Part.FromV - MinV);
						Hit.Wide = static_cast<float>(Part.UploadUnitsWide * Per);
						Hit.High = static_cast<float>(Part.UploadUnitsHigh);
						if (bSprite)
						{
							AuditPadded(Vram, Page, Clut, MinU, MinV, Wide, High, Hit);
						}
						return Hit;
					}
				}
			}
			++(Parts.empty() ? MissNoUpload : bCovered ? MissName : MissSplit);
			if (bSprite && Page.Y >= FVram::Height)
			{
				// The port's own rows (Weltall's stand-ins: a party member's sprite drawn small for a pilot in a gear) have no
				// uploads Beetle would name: their texels are the member's own frame cells, found by content.
				return RegionAlias(Vram, Page, Clut, MinU, MinV, Wide, High);
			}
			if (!bSprite || Page.Depth != ETextureDepth::Indexed4 || Page.Y >= FVram::Height)
			{
				return Hit;
			}
			if (FHdHit Found = RectHit(Vram, Page, Clut, MinU, MinV, Wide, High); Found.Kind != FHdHit::None)
			{
				++RectHitsByShift[1];
				return Found;
			}
			if (FHdHit Found = RegionAlias(Vram, Page, Clut, MinU, MinV, Wide, High); Found.Kind != FHdHit::None)
			{
				return Found;
			}
			FHdHit Found = PageHit(Vram, Page, Clut);
			if (Found.Kind == FHdHit::None && MissLog.size() < 20000)
			{
				// What lies under a sprite piece left without a picture, for the smoke test.
				char Line[256];
				std::snprintf(Line, sizeof(Line), "miss page %d,%d depth %d clut %d,%d region u %d v %d %dx%d:", Page.X, Page.Y,
					static_cast<int>(Page.Depth), Clut.X, Clut.Y, MinU, MinV, Wide, High);
				MissLog += Line;
				for (const FBeetleTexturePart& Part : Parts)
				{
					std::snprintf(Line, sizeof(Line), " [part u %d v %d %dx%d from %d,%d of %dx%d units, %x-%x%s]", Part.U, Part.V, Part.Width, Part.Height,
						Part.FromU, Part.FromV, Part.UploadUnitsWide, Part.UploadUnitsHigh, Part.Upload, Part.Palette,
						InPack(PackKey(Part.Upload, Part.Palette)) ? " IN PACK" : "");
					MissLog += Line;
				}
				MissLog += "\n";
			}
			return Found;
		}

		/**
		 * XENO_PAD_AUDIT=<file> (checks): a sprite piece found by its own name, narrower than whole units, looked up by
		 * content padded to whole units as if it had no name (RegionAlias's last lookup, the index only, nothing remembered):
		 * a line with the picture by name and where the piece lies in it, and the picture the padded lookup takes - to see
		 * whether that rule names another drawing for pieces whose own picture is known.
		 */
		void AuditPadded(const FVram& Vram, const FTexturePage& Page, const FClutPosition& Clut, int MinU, int MinV, int Wide, int High, const FHdHit& ByName) const
		{
			static std::FILE* Audit = std::getenv("XENO_PAD_AUDIT") != nullptr ? std::fopen(std::getenv("XENO_PAD_AUDIT"), "ab") : nullptr;
			const int Per = TexelsPerUnit(Page.Depth);
			const int PaddedWide = (Wide + Per - 1) / Per * Per;
			if (Audit == nullptr || Per == 1 || PaddedWide == Wide || Page.Y >= FVram::Height || MinU + Wide > 256 || MinV + High > 256)
			{
				return;
			}
			std::vector<uint16> Colours(Per == 4 ? 16 : 256);
			for (std::size_t Colour = 0; Colour < Colours.size(); ++Colour)
			{
				Colours[Colour] = Vram.TexelAt(Clut.X + static_cast<int>(Colour), Clut.Y);
			}
			const uint32 Palette = Crc32OfUnits(Colours);
			std::vector<uint16> Texels(static_cast<std::size_t>(PaddedWide * High), 0);
			int Opaque = 0;
			for (int V = 0; V < High; ++V)
			{
				for (int U = 0; U < Wide; ++U)
				{
					const int PageU = MinU + U;
					const uint16 Word = Vram.TexelAt(Page.X + PageU / Per, Page.Y + MinV + V);
					const uint16 Colour = Per == 4 ? Vram.TexelAt(Clut.X + (Word >> ((PageU & 3) * 4) & 15), Clut.Y)
						: Vram.TexelAt(Clut.X + (Word >> ((PageU & 1) * 8) & 255), Clut.Y);
					Texels[static_cast<std::size_t>(V * PaddedWide + U)] = Colour == 0 ? uint16{0} : static_cast<uint16>(0x8000 | (Colour & 0x7FFF));
					Opaque += Colour != 0 ? 1 : 0;
				}
			}
			const FAliasFound Found = BestInIndex(Palette, Texels, PaddedWide, High);
			if (Found.Key == 0)
			{
				return;
			}
			// view, piece, opaque texels; the picture by name and the piece's place in it; the padded lookup's picture.
			std::fprintf(Audit, "%08x,%d,%d,%d,%d,%d,%s,%g,%g,%g,%g,%s,%d,%d,%d\n", PackTextureView(Page, Clut), MinU, MinV, Wide, High, Opaque,
				ByName.Texture.c_str(), ByName.AddU, ByName.AddV, ByName.Wide, ByName.High,
				BeetleTextureFileName({static_cast<uint32>(Found.Key >> 32), static_cast<uint32>(Found.Key)}).c_str(), PaddedWide, Found.Conflicts, Found.Edges);
			std::fflush(Audit);
		}

		/** The whole page's picture (the page's 256 rows of 64 units and the CLUT's 16 colours), as the user's core names it. */
		FHdHit PageHit(const FVram& Vram, const FTexturePage& Page, const FClutPosition& Clut) const
		{
			FHdHit Hit;
			if (PagePack.empty())
			{
				return Hit;
			}
			std::vector<uint16> Units;
			Units.reserve(64 * 256);
			for (int Y = 0; Y < 256; ++Y)
			{
				for (int X = 0; X < 64; ++X)
				{
					Units.push_back(Vram.At(Page.X + X, Page.Y + Y));
				}
			}
			std::array<uint16, 16> Colors{};
			for (int Color = 0; Color < 16; ++Color)
			{
				Colors[static_cast<std::size_t>(Color)] = Vram.At(Clut.X + Color, Clut.Y);
			}
			const uint64 Key = PackKey(Crc32OfUnits(Units), Crc32OfUnits(Colors));
			const auto Found = PagePack.find(Key);
			if (Found != PagePack.end())
			{
				char Name[32];
				std::snprintf(Name, sizeof(Name), "%x-%x", static_cast<uint32>(Key >> 32), static_cast<uint32>(Key));
				Hit.Kind = FHdHit::Rect;
				Hit.Texture = PagePackFolder + "/" + Name + (Found->second == 2 ? ".png" : ".bc7");
				Hit.Wide = 256.0f;
				Hit.High = 256.0f;
				++PageHits;
			}
			return Hit;
		}

		/** The drawn rectangle's picture for a piece whose first texel column is GameU (npc_rects.py's formula). */
		FHdHit RectHit(const FVram& Vram, const FTexturePage& Page, const FClutPosition& Clut, int GameU, int MinV, int Wide, int High) const
		{
			FHdHit Hit;
			const int X0 = GameU >> 2;
			const int Words = ((GameU + Wide + 1) >> 2) - X0;
			const int Rows = High - 1;
			const uint64 Key = RectKey(Vram, Page, Clut, GameU, MinV, Wide, High);
			if (Key == 0)
			{
				return Hit;
			}
			if (const uint8* Kind = InPack(Key))
			{
				Hit.Kind = FHdHit::Rect;
				Hit.Texture = PathOf(Key, *Kind);
				Hit.AddU = static_cast<float>(-X0 * 4);
				Hit.AddV = static_cast<float>(-MinV);
				Hit.Wide = static_cast<float>(Words * 4);
				Hit.High = static_cast<float>(Rows);
			}
			return Hit;
		}

		/** The drawn rectangle's name (RectHit) as the pack's key, 0 where the piece has none. */
		uint64 RectKey(const FVram& Vram, const FTexturePage& Page, const FClutPosition& Clut, int GameU, int MinV, int Wide, int High) const
		{
			if (GameU < 0)
			{
				return 0;
			}
			const int X0 = GameU >> 2;
			const int Words = ((GameU + Wide + 1) >> 2) - X0;
			const int Rows = High - 1;
			if (Words <= 0 || Rows <= 0)
			{
				return 0;
			}
			std::vector<uint16> Units;
			Units.reserve(static_cast<std::size_t>(Words * Rows));
			for (int Y = 0; Y < Rows; ++Y)
			{
				for (int X = 0; X < Words; ++X)
				{
					Units.push_back(Vram.At(Page.X + X0 + X, Page.Y + MinV + Y));
				}
			}
			std::array<uint16, 16> Colors{};
			for (int Color = 0; Color < 16; ++Color)
			{
				Colors[static_cast<std::size_t>(Color)] = Vram.At(Clut.X + Color, Clut.Y);
			}
			return PackKey(Crc32OfUnits(Units), Crc32OfUnits(Colors));
		}

		/**
		 * Which pictures a texture page through a CLUT has laid in now (PageImage): a hash of each upload part's place and
		 * the picture found for it, 0 for none. A program that animates a palette or texels changes the names of the uploads
		 * under them (Beetle names an upload by its units and the palette as it is), so this is the page's picture's state,
		 * worked out once a frame (PageStates is cleared with each BuildWorld).
		 */
		uint32 PageState(const FVram& Vram, uint32 View)
		{
			const auto Found = PageStates.find(View);
			if (Found != PageStates.end())
			{
				return Found->second;
			}
			uint32 State = 0;
			const FCallerScope Caller(PictureCaller, SceneryCaller);
			for (const FBeetleTexturePart& Part : BeetleTextureParts(Vram, WholePage(View)))
			{
				if (const uint64 Name = PictureName(Vram, View, Part))
				{
					State = (State ^ static_cast<uint32>(Name ^ Name >> 32)) * 16777619u;
					State = (State ^ static_cast<uint32>(Part.U | Part.V << 8 | Part.Width << 16 | (Part.Height & 0xFF) << 24)) * 16777619u;
					State |= 1;
				}
			}
			return PageStates.emplace(View, State).first->second;
		}
		std::unordered_map<uint32, uint32> PageStates;

		/**
		 * Pictures of the pack found through palettes that agree on every colour an upload's texels use: its texels show the
		 * same through each, so a picture made under one is the picture under all (a palette animated in colours an upload
		 * does not use, as the world map's water shimmer in the tail of its fog palettes: the land under every state of
		 * it). Keyed by the upload, the view's depth and those colours (UsedColoursKey); filled as pictures are found by
		 * their own names, so a state is known once a state agreeing with it has been seen with its picture.
		 */
		mutable std::unordered_map<uint64, uint64> SamePalettePictures;
		/** The CLUT indices the texels of an upload's parts under a page use, by upload and texture view (for the scene in VRAM). */
		mutable std::unordered_map<uint64, std::array<uint64, 4>> UsedIndices;

		/** The CLUT indices an upload's texels use through View (UsedIndices), null for a direct page or the port's own rows. */
		const std::array<uint64, 4>* UsedIndicesOf(const FVram& Vram, uint32 View, const FBeetleTexturePart& Part) const
		{
			const FTexturePage Page = TextureViewPage(View);
			if (Page.Depth == ETextureDepth::Direct15 || Page.Y >= FVram::Height)
			{
				return nullptr;
			}
			const uint64 UsedKey = static_cast<uint64>(Part.Upload) << 32 | View;
			auto Found = UsedIndices.find(UsedKey);
			if (Found == UsedIndices.end())
			{
				std::array<uint64, 4> Used{};
				const int Per = TexelsPerUnit(Page.Depth);
				for (const FBeetleTexturePart& Held : BeetleTextureParts(Vram, WholePage(View)))
				{
					if (Held.Upload != Part.Upload)
					{
						continue;
					}
					for (int V = Held.V; V < Held.V + Held.Height && V < 256; ++V)
					{
						for (int U = Held.U; U < Held.U + Held.Width && U < 256; ++U)
						{
							const uint16 Word = Vram.TexelAt(Page.X + U / Per, Page.Y + V);
							const int Index = Per == 2 ? (Word >> ((U & 1) * 8) & 255) : (Word >> ((U & 3) * 4) & 15);
							Used[static_cast<std::size_t>(Index >> 6)] |= 1ull << (Index & 63);
						}
					}
				}
				Found = UsedIndices.emplace(UsedKey, Used).first;
			}
			return &Found->second;
		}

		uint64 UsedColoursKey(const FVram& Vram, uint32 View, const FBeetleTexturePart& Part) const
		{
			const std::array<uint64, 4>* Used = UsedIndicesOf(Vram, View, Part);
			if (Used == nullptr)
			{
				return 0;
			}
			const FTexturePage Page = TextureViewPage(View);
			const FClutPosition Clut = TextureViewClut(View);
			uint64 Hash = 1469598103934665603ull;
			const auto Fold = [&Hash](uint64 Value) { Hash = (Hash ^ Value) * 1099511628211ull; };
			Fold(Part.Upload);
			Fold(static_cast<uint64>(Page.Depth));
			for (int Index = 0; Index < 256; ++Index)
			{
				if (((*Used)[static_cast<std::size_t>(Index >> 6)] >> (Index & 63) & 1) != 0)
				{
					Fold(static_cast<uint64>(Index) << 16 | Vram.TexelAt(Clut.X + Index, Clut.Y));
				}
			}
			return Hash | 1;
		}

		/** The colours an upload's texels use through View, in the order of their CLUT indices (empty where UsedIndicesOf has none). */
		std::vector<uint16> UsedColours(const FVram& Vram, uint32 View, const FBeetleTexturePart& Part) const
		{
			std::vector<uint16> Colours;
			const std::array<uint64, 4>* Used = UsedIndicesOf(Vram, View, Part);
			if (Used == nullptr)
			{
				return Colours;
			}
			const FClutPosition Clut = TextureViewClut(View);
			for (int Index = 0; Index < 256; ++Index)
			{
				if (((*Used)[static_cast<std::size_t>(Index >> 6)] >> (Index & 63) & 1) != 0)
				{
					Colours.push_back(Vram.TexelAt(Clut.X + Index, Clut.Y));
				}
			}
			return Colours;
		}

		/**
		 * How far two palettes lie apart over the colours an upload uses (UsedColours of the same upload and view): the largest
		 * difference of one channel (5-bit units, 0..31) and the mean over every used colour's three channels. A colour
		 * turning transparent (0000h) or back, or changing its semi-transparency bit, is as far as a colour can be (31).
		 */
		struct FPaletteDistance
		{
			int Max = 0;
			double Mean = 0.0;
			int Changed = 0;
		};

		static FPaletteDistance PaletteDistance(const std::vector<uint16>& A, const std::vector<uint16>& B)
		{
			FPaletteDistance Distance;
			if (A.size() != B.size() || A.empty())
			{
				Distance.Max = 31;
				Distance.Mean = 31.0;
				return Distance;
			}
			long long Sum = 0;
			for (std::size_t Colour = 0; Colour < A.size(); ++Colour)
			{
				const uint16 X = A[Colour], Y = B[Colour];
				if (X == Y)
				{
					continue;
				}
				++Distance.Changed;
				if ((X == 0) != (Y == 0) || (X & 0x8000) != (Y & 0x8000))
				{
					Distance.Max = 31;
					Sum += 3 * 31;
					continue;
				}
				for (int Shift = 0; Shift < 15; Shift += 5)
				{
					const int Channel = std::abs((X >> Shift & 31) - (Y >> Shift & 31));
					Distance.Max = std::max(Distance.Max, Channel);
					Sum += Channel;
				}
			}
			Distance.Mean = static_cast<double>(Sum) / static_cast<double>(3 * A.size());
			return Distance;
		}

		/** How a picture was found (PictureNameAsToday): none, by the full palette's name, the reduced palette's, a palette agreeing on the used colours, by content. */
		enum class EFoundBy : uint8
		{
			None,
			Own,
			Reduced,
			SameColours,
			Content
		};
		static const char* FoundByName(EFoundBy By)
		{
			switch (By)
			{
			case EFoundBy::Own: return "own";
			case EFoundBy::Reduced: return "reduced";
			case EFoundBy::SameColours: return "same-colours";
			case EFoundBy::Content: return "content";
			default: return "none";
			}
		}

		/** The pack's picture of an upload's part through View: by its own names, or one found through a palette agreeing on its colours; 0 none. */
		uint64 PictureNameAsToday(const FVram& Vram, uint32 View, const FBeetleTexturePart& Part, bool bByContent, EFoundBy& By) const
		{
			for (const uint32 Palette : {Part.Palette, Part.ReducedPalette})
			{
				if (InPack(PackKey(Part.Upload, Palette)) != nullptr)
				{
					if (const uint64 Same = UsedColoursKey(Vram, View, Part))
					{
						SamePalettePictures.emplace(Same, PackKey(Part.Upload, Palette));
					}
					By = Palette == Part.Palette ? EFoundBy::Own : EFoundBy::Reduced;
					return PackKey(Part.Upload, Palette);
				}
			}
			const uint64 Same = UsedColoursKey(Vram, View, Part);
			const auto Found = Same != 0 ? SamePalettePictures.find(Same) : SamePalettePictures.end();
			if (Found != SamePalettePictures.end())
			{
				By = EFoundBy::SameColours;
				return Found->second;
			}
			const uint64 Name = bByContent ? AliasName(Vram, View, Part) : 0;
			By = Name != 0 ? EFoundBy::Content : EFoundBy::None;
			return Name;
		}

		/**
		 * The palette hold (SetPaletteHold, on by default): per upload drawn through a texture view (its texels and the CLUT's
		 * place), the picture shown and the colours its texels used then - the anchor. When the same texels come again under
		 * a palette whose used colours lie within PaletteHoldMax of the anchor's (largest channel difference, 5-bit units),
		 * the anchor's picture is shown, also where the new palette has none; beyond it the picture is found as before and
		 * becomes the anchor. The distance is always to the anchor, so a fade passes the bound and changes the picture.
		 * Under the anchor's own palette the picture is the one found now. Forgotten with the scene (a new map, battle,
		 * world map scene, a state loaded, another pack); kept over a change of options (F2/F3, F6's plain shot).
		 */
		struct FPaletteSeen
		{
			/** The last palette the upload was looked up under, its used colours, the picture found then (as before the hold), how. */
			uint32 Palette = 0;
			std::vector<uint16> Colours;
			uint64 Name = 0;
			EFoundBy By = EFoundBy::None;
			/** The anchor: its palette, used colours, picture; the game frame it was set. */
			uint32 AnchorPalette = 0;
			std::vector<uint16> AnchorColours;
			uint64 AnchorName = 0;
			long long AnchorFrame = 0;
			/** The last game frame this upload was logged, counted held (XENO_PALETTE_LOG, XENO_PALETTE_COUNT). */
			long long LoggedFrame = -1, HeldFrame = -1;
		};
		/**
		 * By the upload (high 32 bits) and the texture view; [0] the models' polygons (the scenery's pages: the class the hold
		 * keeps pictures for), [1] other lookups by name only, [2] other lookups with pictures found by content (sprite pieces,
		 * 2D: only counted, XENO_PALETTE_COUNT; their pictures are always the ones found now).
		 */
		mutable std::array<std::unordered_map<uint64, FPaletteSeen>, 3> PaletteSeen;
		bool bPaletteHold = std::getenv("XENO_PALHOLD") == nullptr || std::atoi(std::getenv("XENO_PALHOLD")) != 0;
		/**
		 * The hold's bound: the largest channel difference (5-bit units) of a used colour from the anchor's that still holds.
		 * Measured (XENO_PALETTE_COUNT over the story's states and a playthrough's saved states, 150 field maps, the world map's
		 * 144 entries, the arena, a new game, a gear battle): the models' changes of picture fall at 0 (the world map's
		 * water shimmer in CLUT columns the land does not use: the pack's pictures of one upload under several such states
		 * drawn in different manners), 1 (a battle stage's whole palette one unit off for a while: its pictures lost), then 6-12
		 * (the water's own colour cycle, 8 used colours rotating) and 17-28 (a field's palette swapped). 2 lies in the gap.
		 */
		static constexpr int PaletteHoldMax = 2;
		/**
		 * What looks the uploads up now: SceneryCaller for a model's polygon (PushScenery: the scenery, the battle's stage and 3D
		 * objects, gears' models, the world map's terrain and models; the pages built for them) - the only class the palette
		 * hold keeps pictures for; "sprite", "piece" (Resolve), "split" (PushSplit) or "other" for the rest (characters'
		 * pieces, the 2D layer), which always get the picture found now and are only counted (XENO_PALETTE_COUNT).
		 */
		static constexpr const char* SceneryCaller = "scenery";
		mutable const char* PictureCaller = "other";
		/** A picture the hold kept while a frame report is built: "<picture> for <upload>-<palette> ..." -> lookups. */
		mutable std::map<std::string, int> ReportHeld;
		/** Lookups the hold kept since the last BuildWorld began (Info's PaletteHeld). */
		mutable int PaletteHeldLookups = 0;

		struct FCallerScope
		{
			const char*& Slot;
			const char* Before;
			FCallerScope(const char*& InSlot, const char* Now) : Slot(InSlot), Before(InSlot) { Slot = Now; }
			~FCallerScope() { Slot = Before; }
		};

		/** Where the game is, for XENO_PALETTE_COUNT: the program and the field's map or the world map's scene. */
		std::string PaletteWhere() const
		{
			if (RunningMenu() != nullptr)
			{
				return "menu";
			}
			if (Battle() != nullptr)
			{
				return "battle";
			}
			if (Battling() != nullptr)
			{
				return "arena";
			}
			if (const FWorldMapProgram* Map = WorldMap())
			{
				return "world " + std::to_string(Map->Runtime().Context().SceneNumber);
			}
			if (const FFieldProgram* Running = Field())
			{
				return "field " + std::to_string(Running->Runtime().Context().RunningMap);
			}
			return "other";
		}

		/** The pack's picture of an upload's part through View as shown: PictureNameAsToday under the palette hold (FPaletteSeen). */
		uint64 PictureName(const FVram& Vram, uint32 View, const FBeetleTexturePart& Part, bool bByContent = false) const
		{
			EFoundBy By = EFoundBy::None;
			const uint64 Today = PictureNameAsToday(Vram, View, Part, bByContent, By);
			// The hold is the models' polygons' only (PictureCaller): sprite pieces and the 2D layer get the picture found now.
			const bool bScenery = PictureCaller == SceneryCaller;
			const bool bHolds = bPaletteHold && bScenery;
			if (!bHolds && !PaletteCount.bOn)
			{
				return Today;
			}
			const FTexturePage Page = TextureViewPage(View);
			if (Page.Depth == ETextureDepth::Direct15 || Page.Y >= FVram::Height)
			{
				return Today;
			}
			auto& Seen = PaletteSeen[bScenery ? 0 : bByContent ? 2 : 1];
			const uint64 Key = static_cast<uint64>(Part.Upload) << 32 | View;
			auto Found = Seen.find(Key);
			if (Found == Seen.end())
			{
				FPaletteSeen First;
				First.Palette = First.AnchorPalette = Part.Palette;
				First.Colours = UsedColours(Vram, View, Part);
				First.AnchorColours = First.Colours;
				First.Name = First.AnchorName = Today;
				First.By = By;
				First.AnchorFrame = FramesAfter;
				Found = Seen.emplace(Key, std::move(First)).first;
				LogLookup(Found->second, View, Part, Today, By, Today);
				return Today;
			}
			FPaletteSeen& S = Found->second;
			uint64 Shown = Today;
			if (Part.Palette != S.Palette)
			{
				// The same texels under another palette than the last lookup's: counted as found before the hold.
				std::vector<uint16> Colours = UsedColours(Vram, View, Part);
				if (PaletteCount.bOn)
				{
					const FPaletteDistance Step = PaletteDistance(S.Colours, Colours);
					const FPaletteDistance FromAnchor = PaletteDistance(S.AnchorColours, Colours);
					const char* Kind = Today == S.Name ? "same" : Today == 0 ? "lost" : S.Name == 0 ? "gained" : "changed";
					const std::string Where = PaletteWhere();
					++PaletteCount.Changes[Where + "|" + PictureCaller + "|" + Kind][static_cast<std::size_t>(std::clamp(Step.Max, 0, 31))];
					if (PaletteCount.Events != nullptr && Today != S.Name)
					{
						const FClutPosition Clut = TextureViewClut(View);
						const bool bHeld = bHolds && Part.Palette != S.AnchorPalette && FromAnchor.Max <= PaletteHoldMax && S.AnchorName != 0;
						std::fprintf(PaletteCount.Events, "%lld,%s,%s,%d,%d,%d,%d,%d,%08x,%08x,%08x,%016llx,%016llx,%s,%s,%zu,%d,%d,%.3f,%d,%.3f,%d,%016llx\n", FramesAfter,
							Where.c_str(), PictureCaller, Page.X, Page.Y, static_cast<int>(Page.Depth), Clut.X, Clut.Y, Part.Upload, S.Palette, Part.Palette,
							static_cast<unsigned long long>(S.Name), static_cast<unsigned long long>(Today), FoundByName(S.By), FoundByName(By), Colours.size(), Step.Changed,
							Step.Max, Step.Mean, FromAnchor.Max, FromAnchor.Mean, bHeld ? 1 : 0, static_cast<unsigned long long>(bHeld ? S.AnchorName : Today));
					}
				}
				S.Palette = Part.Palette;
				S.Colours = std::move(Colours);
				S.Name = Today;
				S.By = By;
			}
			else if (Today != S.Name)
			{
				// The same palette, a picture found since (by colours or content seen meanwhile).
				S.Name = Today;
				S.By = By;
			}
			if (Part.Palette == S.AnchorPalette)
			{
				// Under the anchor's own palette: the picture found now (as before the hold).
				S.AnchorName = Today;
			}
			else
			{
				const FPaletteDistance FromAnchor = PaletteDistance(S.AnchorColours, S.Colours);
				if (bHolds && FromAnchor.Max <= PaletteHoldMax && S.AnchorName != 0)
				{
					Shown = S.AnchorName;
					if (Shown != Today)
					{
						NoteHeld(S, View, Part, Today, FromAnchor);
					}
				}
				else
				{
					S.AnchorPalette = Part.Palette;
					S.AnchorColours = S.Colours;
					S.AnchorName = Today;
					S.AnchorFrame = FramesAfter;
				}
			}
			LogLookup(S, View, Part, Today, By, Shown);
			return Shown;
		}

		/** XENO_PALETTE_LOG: an upload's lookup, once a game frame. */
		void LogLookup(FPaletteSeen& S, uint32 View, const FBeetleTexturePart& Part, uint64 Today, EFoundBy By, uint64 Shown) const
		{
			if (PaletteCount.Log == nullptr || S.LoggedFrame == FramesAfter)
			{
				return;
			}
			S.LoggedFrame = FramesAfter;
			const FTexturePage Page = TextureViewPage(View);
			const FClutPosition Clut = TextureViewClut(View);
			std::fprintf(PaletteCount.Log, "%lld,%s,%s,%d,%d,%d,%d,%d,%08x,%08x,%08x,%016llx,%s,%016llx\n", FramesAfter, PaletteWhere().c_str(), PictureCaller, Page.X,
				Page.Y, static_cast<int>(Page.Depth), Clut.X, Clut.Y, Part.Upload, Part.Palette, Part.ReducedPalette, static_cast<unsigned long long>(Today),
				FoundByName(By), static_cast<unsigned long long>(Shown));
		}

		/** A picture the hold kept in place of the one found now: counted (XENO_PALETTE_COUNT) and noted in a frame report. */
		void NoteHeld(FPaletteSeen& S, uint32 View, const FBeetleTexturePart& Part, uint64 Today, const FPaletteDistance& Distance) const
		{
			++PaletteHeldLookups;
			if (Report != nullptr)
			{
				const FClutPosition Clut = TextureViewClut(View);
				char Line[320];
				std::snprintf(Line, sizeof(Line), "%x-%x shown for %s (now %s), CLUT %d,%d: used colours %zu, %d changed, largest channel difference %d, mean %.2f "
					"(5-bit units) from the palette %x it was chosen under at game frame %lld", static_cast<uint32>(S.AnchorName >> 32), static_cast<uint32>(S.AnchorName),
					BeetleTextureFileName({Part.Upload, Part.Palette}).c_str(),
					Today != 0 ? (BeetleTextureFileName({static_cast<uint32>(Today >> 32), static_cast<uint32>(Today)}) + " would be shown").c_str() : "no picture: VRAM would be shown",
					Clut.X, Clut.Y, S.Colours.size(), Distance.Changed, Distance.Max, Distance.Mean, S.AnchorPalette, S.AnchorFrame);
				++ReportHeld[Line];
			}
			if (PaletteCount.bOn && S.HeldFrame != FramesAfter)
			{
				S.HeldFrame = FramesAfter;
				FPaletteCount::FHeld& Held = PaletteCount.Held[PaletteWhere() + "|" + PictureCaller];
				++Held.Lookups;
				Held.Uploads.insert({Part.Upload, View});
				Held.LargestMax = std::max(Held.LargestMax, Distance.Max);
				Held.LargestMean100 = std::max(Held.LargestMean100, static_cast<int>(std::lround(Distance.Mean * 100.0)));
				++Held.ByMax[static_cast<std::size_t>(std::clamp(Distance.Max, 0, 31))];
			}
		}

		/**
		 * The pack's pictures whose original texels are known (SetAliasIndex: the user's extracted parts and Beetle's dumps,
		 * tools/sprite_alias_index.py), by size: what an upload the pack has no picture of is compared with, as the user's
		 * own pack session aliases a part the game uploads altered (xeno_sprites/tools/alias_dump_parts.py: same size,
		 * the colours of the texels opaque in both equal, the texels opaque in one only at most max(2, 5 %) of them).
		 */
		struct FAliasEntry
		{
			uint64 Key = 0;
			std::vector<uint16> Texels;
		};
		std::unordered_map<uint32, std::vector<FAliasEntry>> AliasBySize;
		/** What was found for an upload (by its pack key): the picture's key or 0, and how far the best candidate was. */
		struct FAliasFound
		{
			uint64 Key = 0, Best = 0;
			int Conflicts = -1, Edges = -1, Texels = 0;
			/** The texels opaque in the game's copy only (u | v << 16): FHdHit::Added. */
			std::vector<uint32> Added;
		};
		mutable std::unordered_map<uint64, FAliasFound> AliasFound;
		bool bAliasOn = false;
		/** XENO_ALIAS_REPORT=<file>: each upload compared, once, with its best candidate and the measures (appended). */
		std::FILE* AliasReport = nullptr;
		/**
		 * The table of pictures found by content (SetAliasTable): what the index's rule found, as hashes only - an upload's
		 * Beetle name (AliasByUpload, by its pack key) or a region's texels' CRC (AliasByTexels, by MatchByContent's Own) -
		 * and the pack's picture. Asked before the index, so a build without the index finds what was recorded.
		 */
		struct FAliasRow
		{
			uint64 Key = 0;
			uint32 Palette = 0;
			int Wide = 0, High = 0;
			std::vector<uint32> Added;
		};
		std::unordered_map<uint64, FAliasRow> AliasByUpload, AliasByTexels;
		/** SetAliasRecord / XENO_ALIAS_RECORD=<file>: each upload or region compared, once, as a line of the table (appended). */
		std::FILE* AliasRecord = nullptr;

		void UpdateAliasOn()
		{
			bAliasOn = !AliasBySize.empty() || !AliasByUpload.empty() || !AliasByTexels.empty() || AliasRecord != nullptr;
		}

		/** The upload's texels through the view's CLUT: 0 transparent, else 0x8000 | its 15-bit colour (the index's form). */
		bool UploadTexels(const FVram& Vram, uint32 View, const FBeetleTexturePart& Part, int& Wide, int& High, std::vector<uint16>& Out) const
		{
			const FTexturePage Page = TextureViewPage(View);
			if (Page.Y >= FVram::Height)
			{
				return false;
			}
			const FClutPosition Clut = TextureViewClut(View);
			const int Per = TexelsPerUnit(Page.Depth);
			for (const FBeetleTexturePart& Held : BeetleTextureParts(Vram, WholePage(View)))
			{
				if (Held.Upload != Part.Upload || Held.UploadUnitsWide != Part.UploadUnitsWide || Held.UploadUnitsHigh != Part.UploadUnitsHigh)
				{
					continue;
				}
				// Where the upload begins in the page (its part may begin inside it).
				const int U0 = Held.U - Held.FromU, V0 = Held.V - Held.FromV;
				Wide = Part.UploadUnitsWide * Per;
				High = Part.UploadUnitsHigh;
				Out.assign(static_cast<std::size_t>(Wide * High), 0);
				for (int V = 0; V < High; ++V)
				{
					for (int U = 0; U < Wide; ++U)
					{
						const int PageU = U0 + U;
						const uint16 Word = Vram.TexelAt(Page.X + (PageU >= 0 ? PageU / Per : -1), Page.Y + V0 + V);
						const uint16 Colour = Per == 4 ? Vram.TexelAt(Clut.X + (Word >> ((PageU & 3) * 4) & 15), Clut.Y)
							: Per == 2 ? Vram.TexelAt(Clut.X + (Word >> ((PageU & 1) * 8) & 255), Clut.Y) : Word;
						Out[static_cast<std::size_t>(V * Wide + U)] = Colour == 0 ? uint16{0} : static_cast<uint16>(0x8000 | (Colour & 0x7FFF));
					}
				}
				return true;
			}
			return false;
		}

		/**
		 * The picture of a sprite piece's own texels found by content, when neither its upload's names nor its drawn
		 * rectangle's are in the pack (a piece of a sheet uploaded whole or in strips, whose pictures are named by the
		 * pieces' rectangles): the drawn rectangle (RectHit's units) and then the piece's texels exactly, each compared as
		 * AliasName compares an upload. Placed in the picture as RectHit places it. Last, the piece padded on the right with
		 * transparent texels to whole units of its page: a part kept in a cell of whole units (as a disc file stores its
		 * blocks) that the game draws narrower, from a sheet uploaded in strips (a map's own sprite file), is that very
		 * part; the piece is drawn over its share of the part's picture.
		 */
		FHdHit RegionAlias(const FVram& Vram, const FTexturePage& Page, const FClutPosition& Clut, int MinU, int MinV, int Wide, int High) const
		{
			FHdHit Hit;
			if (!bAliasOn || Page.Y >= FVram::Rows)
			{
				return Hit;
			}
			const int Per = TexelsPerUnit(Page.Depth);
			// The palette's name as Beetle's (the CLUT's 16 or 256 colours).
			std::vector<uint16> Colours(Per == 4 ? 16 : Per == 2 ? 256 : 0);
			for (std::size_t Colour = 0; Colour < Colours.size(); ++Colour)
			{
				Colours[Colour] = Vram.TexelAt(Clut.X + static_cast<int>(Colour), Clut.Y);
			}
			const uint32 Palette = Colours.empty() ? 0u : Crc32OfUnits(Colours);
			// The drawn rectangle (whole units, a row less: the user's core's), then the piece's texels as they are.
			const int X0 = MinU / Per;
			const int Words = (MinU + Wide + 1) / Per - X0;
			// The piece's width in whole units of the page (the padded lookup; the same width: none).
			// XENO_WITHOUT_PADDED=1 (comparisons): without the padded lookup, as before it.
			static const bool bWithoutPadded = std::getenv("XENO_WITHOUT_PADDED") != nullptr;
			const int PaddedWide = bWithoutPadded ? Wide : (Wide + Per - 1) / Per * Per;
			const std::array<std::array<int, 4>, 3> Regions{{{X0 * Per, MinV, Words * Per, High - 1}, {MinU, MinV, Wide, High}, {MinU, MinV, PaddedWide, High}}};
			for (std::size_t Which = 0; Which < Regions.size(); ++Which)
			{
				const auto& [U0, V0, RegionWide, RegionHigh] = Regions[Which];
				const bool bPadded = Which == 2;
				// The texels read from VRAM: the region's, the padded one's only the piece's (the rest transparent).
				const int ReadWide = bPadded ? Wide : RegionWide;
				if (RegionWide <= 0 || RegionHigh <= 0 || U0 + ReadWide > 256 || V0 + RegionHigh > 256 || (bPadded && PaddedWide == Wide))
				{
					continue;
				}
				std::vector<uint16> Texels(static_cast<std::size_t>(RegionWide * RegionHigh), 0);
				for (int V = 0; V < RegionHigh; ++V)
				{
					for (int U = 0; U < ReadWide; ++U)
					{
						const int PageU = U0 + U;
						const uint16 Word = Vram.TexelAt(Page.X + PageU / Per, Page.Y + V0 + V);
						const uint16 Colour = Per == 4 ? Vram.TexelAt(Clut.X + (Word >> ((PageU & 3) * 4) & 15), Clut.Y)
							: Per == 2 ? Vram.TexelAt(Clut.X + (Word >> ((PageU & 1) * 8) & 255), Clut.Y) : Word;
						Texels[static_cast<std::size_t>(V * RegionWide + U)] = Colour == 0 ? uint16{0} : static_cast<uint16>(0x8000 | (Colour & 0x7FFF));
					}
				}
				const uint64 Own = static_cast<uint64>(Crc32OfUnits(Texels, Palette)) << 32 | static_cast<uint64>(RegionWide) << 16 | static_cast<uint64>(RegionHigh);
				const char* What = Page.Y >= FVram::Height ? (Which == 0 ? "port-rect" : "port-piece") : (Which == 0 ? "region-rect" : "region-piece");
				const uint64 Key = MatchByContent(Own, Palette, Texels, RegionWide, RegionHigh, What, What);
				if (const uint8* Kind = Key != 0 ? InPack(Key) : nullptr)
				{
					Hit.Kind = FHdHit::Rect;
					Hit.Texture = PathOf(Key, *Kind);
					Hit.AddU = static_cast<float>(-U0);
					Hit.AddV = static_cast<float>(-V0);
					Hit.Wide = static_cast<float>(RegionWide);
					Hit.High = static_cast<float>(RegionHigh);
					Hit.Added = AliasFound[Own].Added;
					Hit.PaddedFrom = bPadded ? Wide : 0;
					return Hit;
				}
			}
			return Hit;
		}

		/**
		 * The index's best picture for these texels (Wide x High, of this palette): the candidate of the same size and palette
		 * with the fewest opaque texels of another colour, then the fewest opaque in one only; taken (Key) when no colour
		 * differs and the texels opaque in one only are at most max(2, 5 %). Nothing remembered or recorded.
		 */
		FAliasFound BestInIndex(uint32 Palette, const std::vector<uint16>& Texels, int Wide, int High) const
		{
			FAliasFound Found;
			Found.Texels = Wide * High;
			const auto Bucket = AliasBySize.find(static_cast<uint32>(Wide) << 16 | static_cast<uint32>(High));
			if (Bucket == AliasBySize.end())
			{
				return Found;
			}
			// The best candidate: fewest opaque texels of another colour, then fewest texels opaque in one only.
			for (const FAliasEntry& Entry : Bucket->second)
			{
				// The user's rule takes a part of the same palette only (alias_dump_parts.py: by (palette, w, h)).
				if (static_cast<uint32>(Entry.Key) != Palette)
				{
					continue;
				}
				int Conflicts = 0, Edges = 0;
				for (std::size_t Texel = 0; Texel < Texels.size() && Conflicts <= Found.Conflicts + 64; ++Texel)
				{
					const uint16 A = Texels[Texel], B = Entry.Texels[Texel];
					if ((A != 0) != (B != 0))
					{
						++Edges;
					}
					else if (A != 0 && A != B)
					{
						// The user's tolerance: 8 of 255 a channel, one step of 31.
						const int Dr = std::abs((A & 31) - (B & 31)), Dg = std::abs((A >> 5 & 31) - (B >> 5 & 31)), Db = std::abs((A >> 10 & 31) - (B >> 10 & 31));
						Conflicts += Dr > 1 || Dg > 1 || Db > 1 ? 1 : 0;
					}
				}
				if (Found.Best == 0 || Conflicts < Found.Conflicts || (Conflicts == Found.Conflicts && Edges < Found.Edges))
				{
					Found.Best = Entry.Key;
					Found.Conflicts = Conflicts;
					Found.Edges = Edges;
				}
			}
			if (Found.Best != 0 && Found.Conflicts == 0 && Found.Edges <= std::max(2, Found.Texels / 20) && InPack(Found.Best) != nullptr)
			{
				Found.Key = Found.Best;
				for (const FAliasEntry& Entry : Bucket->second)
				{
					if (Entry.Key != Found.Key)
					{
						continue;
					}
					for (std::size_t Texel = 0; Texel < Texels.size(); ++Texel)
					{
						if (Texels[Texel] != 0 && Entry.Texels[Texel] == 0)
						{
							Found.Added.push_back(static_cast<uint32>(Texel % static_cast<std::size_t>(Wide)) | static_cast<uint32>(Texel / static_cast<std::size_t>(Wide)) << 16);
						}
					}
					break;
				}
			}
			return Found;
		}

		/**
		 * The picture of these texels, remembered by Own; 0 none: the table's (SetAliasTable) where it has a line for them, else
		 * the index's (AliasName's rule). Kind: "upload" (Own is the upload's pack key) or the region's kind (Own its texels' CRC
		 * and size), as the table's lines name them.
		 */
		uint64 MatchByContent(uint64 Own, uint32 Palette, const std::vector<uint16>& Texels, int Wide, int High, const char* What, const char* Kind) const
		{
			const auto Known = AliasFound.find(Own);
			if (Known != AliasFound.end())
			{
				return Known->second.Key;
			}
			FAliasFound Found;
			Found.Texels = Wide * High;
			const bool bUpload = std::strcmp(Kind, "upload") == 0;
			const auto& Rows = bUpload ? AliasByUpload : AliasByTexels;
			const auto Row = Rows.find(Own);
			if (Row != Rows.end() && Row->second.Wide == Wide && Row->second.High == High && Row->second.Palette == Palette && InPack(Row->second.Key) != nullptr)
			{
				Found.Key = Found.Best = Row->second.Key;
				Found.Conflicts = 0;
				Found.Edges = static_cast<int>(Row->second.Added.size());
				Found.Added = Row->second.Added;
			}
			else
			{
				Found = BestInIndex(Palette, Texels, Wide, High);
			}
			if (AliasReport != nullptr)
			{
				// The texels compared, in the index's form (for the substitution sheets: tools/sprite_alias_sheet.py).
				std::string Hex;
				Hex.reserve(Texels.size() * 4);
				for (const uint16 Texel : Texels)
				{
					char Unit[8];
					std::snprintf(Unit, sizeof(Unit), "%04x", Texel);
					Hex += Unit;
				}
				std::fprintf(AliasReport, "%s %x,%d,%d,%s,%d,%d,%d,%x,%s\n", What, static_cast<uint32>(Own >> 32), Wide, High,
					Found.Best != 0 ? BeetleTextureFileName({static_cast<uint32>(Found.Best >> 32), static_cast<uint32>(Found.Best)}).c_str() : "-",
					Found.Conflicts, Found.Edges, Found.Key != 0 ? 1 : 0, Palette, Wide * High <= 4096 ? Hex.c_str() : "");
				std::fflush(AliasReport);
			}
			if (AliasRecord != nullptr)
			{
				// A line of the table (SetAliasTable's form); "?" where nothing was found, for a person to fill in.
				std::string Added;
				for (const uint32 At : Found.Added)
				{
					char Texel[16];
					std::snprintf(Texel, sizeof(Texel), "%s%u:%u", Added.empty() ? "" : " ", At & 0xFFFF, At >> 16);
					Added += Texel;
				}
				std::fprintf(AliasRecord, "%s,%d,%d,%x,%x,%s,%s\n", bUpload ? "upload" : Kind, Wide, High, static_cast<uint32>(Own >> 32), Palette,
					Found.Key != 0 ? BeetleTextureFileName({static_cast<uint32>(Found.Key >> 32), static_cast<uint32>(Found.Key)}).c_str() : "?", Added.c_str());
				std::fflush(AliasRecord);
			}
			return AliasFound.emplace(Own, Found).first->second.Key;
		}

		uint64 AliasName(const FVram& Vram, uint32 View, const FBeetleTexturePart& Part) const
		{
			if (!bAliasOn)
			{
				return 0;
			}
			const uint64 Own = PackKey(Part.Upload, Part.Palette);
			const auto Known = AliasFound.find(Own);
			if (Known != AliasFound.end())
			{
				return Known->second.Key;
			}
			int Wide = 0, High = 0;
			std::vector<uint16> Texels;
			if (!UploadTexels(Vram, View, Part, Wide, High, Texels))
			{
				return AliasFound.emplace(Own, FAliasFound{}).first->second.Key;
			}
			return MatchByContent(Own, Part.Palette, Texels, Wide, High, BeetleTextureFileName({Part.Upload, Part.Palette}).c_str(), "upload");
		}

		/** Resolve, remembered by region (scenery for the map's life, the rest for the frame). */
		const FHdHit& Cached(std::unordered_map<uint64, FHdHit>& Hits, const FVram& Vram, const FTexturePage& Page, const FClutPosition& Clut, int MinU,
			int MinV, int Wide, int High, bool bSprite)
		{
			const uint64 Key = static_cast<uint64>(PackTextureView(Page, Clut)) | static_cast<uint64>(MinU & 255) << 32
				| static_cast<uint64>(MinV & 255) << 40 | static_cast<uint64>((Wide - 1) & 255) << 48 | static_cast<uint64>((High - 1) & 255) << 56;
			const auto Found = Hits.find(Key);
			if (Found != Hits.end())
			{
				return Found->second;
			}
			if (bHitsOnly)
			{
				// A battle's shadow takes only what its sprite's piece found this frame: its own lookup (on the frames a
				// sprite fades in its shadow is drawn before it is) would leave the lookups by content their misses.
				static const FHdHit None;
				return None;
			}
			return Hits.emplace(Key, Resolve(Vram, Page, Clut, MinU, MinV, Wide, High, bSprite)).first->second;
		}

		/**
		 * Puts a textured primitive into its surface: the pack's picture when it has one, with the corners' texels moved
		 * into it, or VRAM's texels. The corners carry the game's own texel coordinates (for a sprite's piece, PushViewQuad's).
		 */
		void PushTextured(FCollector& Into, std::unordered_map<uint64, FHdHit>& Hits, const FVram& Vram, EBlend Blend, std::array<FCorner, 4> Corners,
			int Count, FLook Look, const FTexturePage& Page, const FClutPosition& Clut, bool bOnePast, bool bSprite, const std::array<float, 3>* Facing,
			ETally Tally = ETally::None, bool bEitherEdge = false)
		{
			float MinU = 1e9f, MinV = 1e9f, MaxU = -1e9f, MaxV = -1e9f;
			for (int Corner = 0; Corner < Count; ++Corner)
			{
				MinU = std::min(MinU, Corners[static_cast<std::size_t>(Corner)].U);
				MinV = std::min(MinV, Corners[static_cast<std::size_t>(Corner)].V);
				MaxU = std::max(MaxU, Corners[static_cast<std::size_t>(Corner)].U);
				MaxV = std::max(MaxV, Corners[static_cast<std::size_t>(Corner)].V);
			}
			const int U0 = static_cast<int>(std::floor(MinU)), V0 = static_cast<int>(std::floor(MinV));
			const int Wide = static_cast<int>(std::ceil(MaxU)) - U0 + (bOnePast ? 0 : 1);
			const int High = static_cast<int>(std::ceil(MaxV)) - V0 + (bOnePast ? 0 : 1);
			if (bSprite && Look.Depth != Untextured && (static_cast<int>(Look.Flags) & static_cast<int>(FlagSmooth)) == 0)
			{
				Look.Flags += FlagSmooth;
			}
			if (bLogSpritePalettes && Tally == ETally::Sprite)
			{
				NoteSpritePalettes(Vram, Page, Clut, U0, V0, Wide, High);
			}
			const FHdHit* Hit = Options.bHd && (Options.bHdSprites || !bSprite) && !Pack.empty() && U0 >= 0 && V0 >= 0 && U0 < 256 && V0 < 256
				? &Cached(Hits, Vram, Page, Clut, U0, V0, Wide, High, bSprite) : nullptr;
			// A 2D primitive without its texel range may end at its last texel (a polygon's corners) or one past it (a sprite's
			// right and bottom edges): the region to the last texel reaches a texel past the upload in the second case, so the
			// one without that texel is tried too. The picture's place does not change (it counts from the region's first
			// texel), and the clamp below then runs to one past the last texel, the far edge of the texels drawn.
			const bool bExclusive = bEitherEdge && !bOnePast;
			const int TallyWide = bExclusive ? std::max(1, Wide - 1) : Wide, TallyHigh = bExclusive ? std::max(1, High - 1) : High;
			if (Hit != nullptr && Hit->Kind == FHdHit::None && bExclusive)
			{
				Hit = &Cached(Hits, Vram, Page, Clut, U0, V0, TallyWide, TallyHigh, bSprite);
			}
			// A picture the display has not loaded yet: VRAM's texels until it has (asked for meanwhile).
			if (Hit != nullptr && Hit->Kind != FHdHit::None && !IsReady(Hit->Texture))
			{
				DumpPath = "waiting";
				if (Report != nullptr)
				{
					FReportMiss Miss;
					Miss.Kind = Tally == ETally::Sprite ? "sprite" : Tally == ETally::Screen ? "2D" : "other";
					Miss.Name = std::filesystem::path(Hit->Texture).filename().string();
					Miss.Why = "waiting: its pack picture was still loading (drawn from VRAM this frame)";
					Miss.Who = Report->Who;
					Report->Misses.push_back(std::move(Miss));
				}
				++FromVram;
				++Waiting;
				if (Tally == ETally::Sprite)
				{
					++SpritePieces;
					++SpriteVram;
					++SpriteWaiting;
				}
				ScreenWaiting += Tally == ETally::Screen ? 1 : 0;
				PushPrimitive(Into.Get(Blend, {}), Corners, Count, Look, Facing);
				return;
			}
			if (Hit == nullptr || Hit->Kind == FHdHit::None)
			{
				// A quad whose texels run along its edges (a sprite's piece, a portrait or window of the 2D layer) can be cut.
				const bool bAxisAligned = Count == 4 && Corners[0].U == Corners[2].U && Corners[1].U == Corners[3].U && Corners[0].V == Corners[1].V
					&& Corners[2].V == Corners[3].V;
				std::vector<FBeetleTexturePart> Drawn;
				bool bGaps = false;
				if (Hit != nullptr && bAxisAligned && !bHitsOnly
					&& PushSplit(Into, Vram, Blend, Corners, Look, Page, Clut, U0, V0, Wide, High, MinU, MinV, MaxU, MaxV, Facing, Drawn, bGaps))
				{
					++HdSplit;
					DumpPath = "split " + std::to_string(Drawn.size()) + (bGaps ? " gaps" : "");
					if (Tally != ETally::None || Report != nullptr)
					{
						// Whole from the pack when every part drawn found its picture.
						const uint32 View = PackTextureView(Page, Clut);
							const bool bWhole =
								std::all_of(Drawn.begin(), Drawn.end(), [&](const FBeetleTexturePart& Part) { return HasPictureThrough(Vram, View, Part, true); });
						if (!bWhole)
						{
							// A frame report notes the untallied too (TallyMiss is the tallies' own, so not for them).
							const int Lacking = Tally != ETally::None ? TallyMiss(Tally, Drawn)
								: static_cast<int>(std::count_if(Drawn.begin(), Drawn.end(), [&](const FBeetleTexturePart& Part) { return !HasPicture(Part); }));
							LogMiss(Tally, "partial", Page, Clut, U0, V0, Wide, High, Corners, Count, Drawn, Lacking, &Vram);
						}
						if (Tally == ETally::Sprite)
						{
							++SpritePieces;
							++(bWhole ? SpriteHd : SpritePartial);
							SpriteSplitGaps += bGaps ? 1 : 0;
							SpriteWaiting += bPartWaiting ? 1 : 0;
						}
						else if (Tally == ETally::Screen)
						{
							ScreenHd += bWhole ? 1 : 0;
							ScreenWaiting += bPartWaiting ? 1 : 0;
						}
					}
					return;
				}
				++FromVram;
				DumpPath = Hit == nullptr ? "vram (no lookup)" : "vram";
				PushPrimitive(Into.Get(Blend, {}), Corners, Count, Look, Facing);
				if (Tally != ETally::None)
				{
					// Uploads under the texels surely drawn (without the edge texel in doubt).
					const std::vector<FBeetleTexturePart> Parts = PartsUnder(Vram, Page, Clut, U0, V0, TallyWide, TallyHigh);
					LogMiss(Tally, "vram", Page, Clut, U0, V0, TallyWide, TallyHigh, Corners, Count, Parts, TallyMiss(Tally, Parts), &Vram);
					if (Tally == ETally::Sprite)
					{
						++SpritePieces;
						++SpriteVram;
					}
				}
				else if (Report != nullptr && Hit != nullptr)
				{
					// A frame report notes the untallied too (particles, effects, the world map's pieces), without the tallies.
					const std::vector<FBeetleTexturePart> Parts = PartsUnder(Vram, Page, Clut, U0, V0, TallyWide, TallyHigh);
					const int Lacking = static_cast<int>(std::count_if(Parts.begin(), Parts.end(), [&](const FBeetleTexturePart& Part) { return !HasPicture(Part); }));
					LogMiss(Tally, "vram", Page, Clut, U0, V0, TallyWide, TallyHigh, Corners, Count, Parts, Lacking, &Vram);
				}
				return;
			}
			++(Hit->Kind == FHdHit::Upload ? HdUpload : HdRect);
			SpritePadded += Tally == ETally::Sprite && Hit->PaddedFrom != 0 ? 1 : 0;
			if (Dumping2D())
			{
				char Text[480];
				std::snprintf(Text, sizeof(Text), "pack-%s %s add %g,%g size %gx%g", Hit->Kind == FHdHit::Upload ? "upload" : "rect", Hit->Texture.c_str(), Hit->AddU,
					Hit->AddV, Hit->Wide, Hit->High);
				DumpPath = Text;
				if (Hit->PaddedFrom != 0)
				{
					// Found by content as the piece padded to whole units (RegionAlias): which part, which size.
					std::snprintf(Text, sizeof(Text), " (found by content in a wider cell: the piece %dx%g texels is the left of the part %gx%g, its picture's left %d/%g)",
						Hit->PaddedFrom, Hit->High, Hit->Wide, Hit->High, Hit->PaddedFrom, Hit->Wide);
					DumpPath += Text;
				}
			}
			// The picture holds the page's texels from (-AddU, -AddV) on, Wide x High of them.
			const float HeldU0 = -Hit->AddU, HeldU1 = Hit->Wide - Hit->AddU, HeldV0 = -Hit->AddV, HeldV1 = Hit->High - Hit->AddV;
			if (Blend != EBlend::Opaque)
			{
				NoteSemiPicture(Hit->Texture, Vram, Page, Clut, static_cast<int>(HeldU0), static_cast<int>(HeldV0), static_cast<int>(Hit->Wide), static_cast<int>(Hit->High));
				NoteRim(Hit->Texture, static_cast<int>(std::floor(MinU)), static_cast<int>(std::floor(MinV)),
					std::max(static_cast<int>(std::floor(MinU)), static_cast<int>(std::ceil(MaxU)) - 1),
					std::max(static_cast<int>(std::floor(MinV)), static_cast<int>(std::ceil(MaxV)) - 1));
			}
			// The texels a primitive shows run from its first coordinate up to its last (the far edge's, MaxU, MaxV, not
			// reached). A picture may hold fewer: a drawn rectangle's picture (RectHit, the user's core's formula) can end a
			// column or two before a piece's last texels, which a clamp would smear or leave as a hole (a stripe down the piece).
			// Each texel comes from where it is: what the picture holds from it, the rest from VRAM, as PushSplit draws
			// texels no picture holds.
			const bool bAxisAligned = Count == 4 && Corners[0].U == Corners[2].U && Corners[1].U == Corners[3].U && Corners[0].V == Corners[1].V
				&& Corners[2].V == Corners[3].V;
			const float Slack = 1e-3f;
			if (!WithoutTask8() && bAxisAligned
				&& (MinU < HeldU0 - Slack || MaxU > HeldU1 + Slack || MinV < HeldV0 - Slack || MaxV > HeldV1 + Slack))
			{
				++HdBeyond;
				DumpPath += " beyond its picture";
				if (Tally == ETally::Sprite)
				{
					++SpritePieces;
					++SpritePartial;
					++SpriteBeyond;
					if (bLogSpritePalettes)
					{
						++SpriteMisses[{"beyond", std::filesystem::path(Hit->Texture).stem().string()}];
					}
				}
				ScreenBeyond += Tally == ETally::Screen ? 1 : 0;
				// The user's core draws such a piece wholly from its picture: a tap past the picture's texels is clamped to
				// them, its edge texel replicated (beetle_src/rhi/shaders_vulkan/hdtextures.h, sample_hd_texture_nearest, its
				// xeno patch: a tap outside the texture's texel rect used to fall back to the native texel - thin native seams
				// along sprite parts' edges). The same here: the shader keeps its taps inside Clamp, the texels the picture
				// holds. XENO_BEYOND_VRAM=1: those texels from VRAM instead (15b99a7's rule, for comparisons).
				const float ClampU0 = std::max(MinU, HeldU0), ClampU1 = std::min(MaxU, HeldU1);
				const float ClampV0 = std::max(MinV, HeldV0), ClampV1 = std::min(MaxV, HeldV1);
				static const bool bBeyondVram = std::getenv("XENO_BEYOND_VRAM") != nullptr;
				if (!bBeyondVram && ClampU0 <= ClampU1 && ClampV0 <= ClampV1)
				{
					PushAdded(Into, *Hit, Blend, Corners, Look, Facing, MinU, MinV, MaxU, MaxV);
					if (Tally == ETally::Sprite)
					{
						--SpritePartial;
						++SpriteHd;
					}
					ScreenHd += Tally == ETally::Screen ? 1 : 0;
					Look.Clamp = {(ClampU0 + Hit->AddU) / Hit->Wide, (ClampV0 + Hit->AddV) / Hit->High, (ClampU1 + Hit->AddU) / Hit->Wide,
						(ClampV1 + Hit->AddV) / Hit->High};
					for (int Corner = 0; Corner < Count; ++Corner)
					{
						FCorner& At = Corners[static_cast<std::size_t>(Corner)];
						At.U = (At.U + Hit->AddU) / Hit->Wide;
						At.V = (At.V + Hit->AddV) / Hit->High;
					}
					PushPrimitive(Into.Get(Blend, Hit->Texture), Corners, Count, Look, Facing);
					return;
				}
				const std::vector<FBand> AcrossU = Bands(MinU, MaxU, HeldU0, HeldU1), AcrossV = Bands(MinV, MaxV, HeldV0, HeldV1);
				for (const FBand& BandV : AcrossV)
				{
					for (const FBand& BandU : AcrossU)
					{
						std::array<FCorner, 4> Quad = SubQuad(Corners, BandU.From, BandU.To, BandV.From, BandV.To);
						if (!BandU.bHeld || !BandV.bHeld)
						{
							PushPrimitive(Into.Get(Blend, {}), Quad, 4, Look, Facing);
							continue;
						}
						FLook InPicture = Look;
						InPicture.Clamp = {(BandU.From + Hit->AddU) / Hit->Wide, (BandV.From + Hit->AddV) / Hit->High, (BandU.To + Hit->AddU) / Hit->Wide,
							(BandV.To + Hit->AddV) / Hit->High};
						for (FCorner& At : Quad)
						{
							At.U = (At.U + Hit->AddU) / Hit->Wide;
							At.V = (At.V + Hit->AddV) / Hit->High;
						}
						PushPrimitive(Into.Get(Blend, Hit->Texture), Quad, 4, InPicture, Facing);
					}
				}
				return;
			}
			if (Tally == ETally::Sprite)
			{
				++SpritePieces;
				++SpriteHd;
			}
			else if (Tally == ETally::Screen)
			{
				++ScreenHd;
			}
			PushAdded(Into, *Hit, Blend, Corners, Look, Facing, MinU, MinV, MaxU, MaxV);
			// The picture holds the piece's neighbours too: the shader keeps its taps inside the piece (as the user's core does).
			Look.Clamp = {(MinU + Hit->AddU) / Hit->Wide, (MinV + Hit->AddV) / Hit->High, (MaxU + Hit->AddU) / Hit->Wide, (MaxV + Hit->AddV) / Hit->High};
			for (int Corner = 0; Corner < Count; ++Corner)
			{
				FCorner& At = Corners[static_cast<std::size_t>(Corner)];
				At.U = (At.U + Hit->AddU) / Hit->Wide;
				At.V = (At.V + Hit->AddV) / Hit->High;
			}
			PushPrimitive(Into.Get(Blend, Hit->Texture), Corners, Count, Look, Facing);
		}

		/**
		 * Under a picture found by content: each texel the game draws that the picture's original lacked (FHdHit::Added),
		 * from VRAM, so the picture shows no hole there (the user's pack session fills such texels in its copies,
		 * alias_dump_parts.py fill_gaps). In the world a hair behind the picture; on the 2D layer before it.
		 */
		void PushAdded(FCollector& Into, const FHdHit& Hit, EBlend Blend, const std::array<FCorner, 4>& Corners, const FLook& Look,
			const std::array<float, 3>* Facing, float MinU, float MinV, float MaxU, float MaxV)
		{
			for (const uint32 At : Hit.Added)
			{
				const float U = static_cast<float>(At & 0xFFFF) - Hit.AddU, V = static_cast<float>(At >> 16) - Hit.AddV;
				const float Ua = std::max(U, MinU), Ub = std::min(U + 1.0f, MaxU), Va = std::max(V, MinV), Vb = std::min(V + 1.0f, MaxV);
				if (Ub <= Ua || Vb <= Va)
				{
					continue;
				}
				std::array<FCorner, 4> Quad = SubQuad(Corners, Ua, Ub, Va, Vb);
				if (Facing != nullptr)
				{
					for (FCorner& Corner : Quad)
					{
						for (float& Axis : Corner.Pos)
						{
							Axis *= 1.0005f;
						}
					}
				}
				PushPrimitive(Into.Get(Blend, {}), Quad, 4, Look, Facing);
			}
		}

		/** A stretch of texel coordinates along one axis, and whether a picture holds its texels. */
		struct FBand
		{
			float From = 0.0f, To = 0.0f;
			bool bHeld = false;
		};

		/**
		 * Low to High cut where a picture's texels (HeldLow to HeldHigh) begin and end: the stretches before, inside and
		 * after. A constant coordinate (Low = High: a piece one texel wide) is one stretch, held or not.
		 */
		static std::vector<FBand> Bands(float Low, float High, float HeldLow, float HeldHigh)
		{
			std::vector<FBand> Out;
			if (High - Low < 1e-6f)
			{
				Out.push_back({Low, High, Low >= HeldLow && Low < HeldHigh});
				return Out;
			}
			const float A = std::clamp(HeldLow, Low, High), B = std::clamp(HeldHigh, Low, High);
			if (A > Low)
			{
				Out.push_back({Low, A, false});
			}
			if (B > A)
			{
				Out.push_back({A, B, true});
			}
			if (High > B)
			{
				Out.push_back({B, High, false});
			}
			return Out;
		}

		/**
		 * The part of an axis-aligned quad (corners 0 and 2 at one u, 1 and 3 at the other; 0 and 1 at one v, 2 and 3 at the
		 * other) whose texel coordinates run from Ua to Ub and Va to Vb: its corners where those coordinates lie on it
		 * (places and colours in proportion), as the GPU interpolates the coordinates across the quad.
		 */
		static std::array<FCorner, 4> SubQuad(const std::array<FCorner, 4>& Corners, float Ua, float Ub, float Va, float Vb)
		{
			const float AlongU = Corners[1].U - Corners[0].U, AlongV = Corners[2].V - Corners[0].V;
			std::array<FCorner, 4> Quad{};
			for (std::size_t Corner = 0; Corner < 4; ++Corner)
			{
				const bool bFar = (Corner & 1) != 0, bLower = (Corner & 2) != 0;
				// Corner 1's side of the quad is the far end of its u's way (down it for a quad mirrored in its texels).
				const float U = (bFar == (AlongU >= 0.0f)) ? Ub : Ua, V = (bLower == (AlongV >= 0.0f)) ? Vb : Va;
				const float S = AlongU != 0.0f ? (U - Corners[0].U) / AlongU : (bFar ? 1.0f : 0.0f);
				const float T = AlongV != 0.0f ? (V - Corners[0].V) / AlongV : (bLower ? 1.0f : 0.0f);
				const std::array<float, 4> Weight{(1 - S) * (1 - T), S * (1 - T), (1 - S) * T, S * T};
				for (std::size_t Axis = 0; Axis < 3; ++Axis)
				{
					float Sum = 0.0f;
					for (std::size_t From = 0; From < 4; ++From)
					{
						Sum += Corners[From].Pos[Axis] * Weight[From];
					}
					Quad[Corner].Pos[Axis] = Sum;
				}
				for (std::size_t Channel = 0; Channel < 3; ++Channel)
				{
					float Sum = 0.0f;
					for (std::size_t From = 0; From < 4; ++From)
					{
						Sum += static_cast<float>(Corners[From].Color[Channel]) * Weight[From];
					}
					Quad[Corner].Color[Channel] = static_cast<uint8_t>(std::clamp(std::lround(Sum), 0L, 255L));
				}
				Quad[Corner].U = U;
				Quad[Corner].V = V;
			}
			return Quad;
		}

		/**
		 * A sprite's piece whose texels lie in more than one upload (an NPC's sprites loaded in strips of rows): cut along
		 * the uploads into quads, each drawn from its upload's picture where the pack has one (VRAM's texels where it has
		 * none), as Beetle takes each texel from the upload it lies in. The corners carry the game's own texel coordinates.
		 * False when the piece lies in one upload or none. Drawn gets the parts drawn; bGaps whether some of the piece's
		 * texels lie in no upload (those are not drawn at all).
		 */
		/** Whether the last PushSplit drew a part from VRAM only because its picture is not loaded yet. */
		bool bPartWaiting = false;

		bool PushSplit(FCollector& Into, const FVram& Vram, EBlend Blend, const std::array<FCorner, 4>& Corners, const FLook& Look, const FTexturePage& Page,
			const FClutPosition& Clut, int U0, int V0, int Wide, int High, float MinU, float MinV, float MaxU, float MaxV, const std::array<float, 3>* Facing,
			std::vector<FBeetleTexturePart>& Drawn, bool& bGaps)
		{
			bPartWaiting = false;
			FTextureRegion Region;
			Region.View = PackTextureView(Page, Clut);
			Region.U = static_cast<uint8>(U0);
			Region.V = static_cast<uint8>(V0);
			Region.Width = static_cast<uint16>(std::clamp(Wide, 1, 256 - U0));
			Region.Height = static_cast<uint16>(std::clamp(High, 1, 256 - V0));
			const std::vector<FBeetleTexturePart> Parts = BeetleTextureParts(Vram, Region);
			const float SpanU = MaxU - MinU, SpanV = MaxV - MinV;
			const float AlongU = Corners[1].U - Corners[0].U, AlongV = Corners[2].V - Corners[0].V;
			// A piece one texel wide (or high) keeps one column (row) for its whole quad once its last texel is its first: it is
			// cut along the other axis only, its constant coordinate kept, and places across it come from the corners' order.
			const bool bFlatU = SpanU < 1.0f || AlongU == 0.0f, bFlatV = SpanV < 1.0f || AlongV == 0.0f;
			if (Parts.size() < 2 || (bFlatU && bFlatV))
			{
				return false;
			}
			const int Per = TexelsPerUnit(Page.Depth);
			// The texels the quad spans (each texel cell inside MinU..MaxU, MinV..MaxV), to see whether the parts cover them all.
			const int FirstU = static_cast<int>(std::floor(MinU)), FirstV = static_cast<int>(std::floor(MinV));
			const int SpanColumns = std::max(1, static_cast<int>(std::ceil(MaxU)) - FirstU), SpanRows = std::max(1, static_cast<int>(std::ceil(MaxV)) - FirstV);
			std::vector<uint8> Covered(static_cast<std::size_t>(SpanColumns * SpanRows), 0);
			for (const FBeetleTexturePart& Part : Parts)
			{
				const float Ua = std::max(MinU, static_cast<float>(U0 + Part.U)), Ub = std::min(MaxU, static_cast<float>(U0 + Part.U + Part.Width));
				const float Va = std::max(MinV, static_cast<float>(V0 + Part.V)), Vb = std::min(MaxV, static_cast<float>(V0 + Part.V + Part.Height));
				// Along a flat axis the part must hold the piece's one column (row); along the other it must overlap the span.
				const bool bHoldsU = bFlatU ? U0 + Part.U <= MinU && MinU < U0 + Part.U + Part.Width : Ub > Ua;
				const bool bHoldsV = bFlatV ? V0 + Part.V <= MinV && MinV < V0 + Part.V + Part.Height : Vb > Va;
				if (!bHoldsU || !bHoldsV)
				{
					continue;
				}
				Drawn.push_back(Part);
				for (int Row = std::max(0, V0 + Part.V - FirstV); Row < std::min(SpanRows, V0 + Part.V + Part.Height - FirstV); ++Row)
				{
					for (int Column = std::max(0, U0 + Part.U - FirstU); Column < std::min(SpanColumns, U0 + Part.U + Part.Width - FirstU); ++Column)
					{
						Covered[static_cast<std::size_t>(Row * SpanColumns + Column)] = 1;
					}
				}
				std::array<FCorner, 4> Quad{};
				for (std::size_t Corner = 0; Corner < 4; ++Corner)
				{
					const bool bRight = (Corner & 1) != 0, bLower = (Corner & 2) != 0;
					const float U = bFlatU ? Corners[Corner & 1].U : bRight ? Ub : Ua, V = bFlatV ? Corners[Corner & 2].V : bLower ? Vb : Va;
					const float S = bFlatU ? (bRight ? 1.0f : 0.0f) : (U - Corners[0].U) / AlongU;
					const float T = bFlatV ? (bLower ? 1.0f : 0.0f) : (V - Corners[0].V) / AlongV;
					for (std::size_t Axis = 0; Axis < 3; ++Axis)
					{
						Quad[Corner].Pos[Axis] = Corners[0].Pos[Axis] * (1 - S) * (1 - T) + Corners[1].Pos[Axis] * S * (1 - T)
							+ Corners[2].Pos[Axis] * (1 - S) * T + Corners[3].Pos[Axis] * S * T;
					}
					Quad[Corner].Color = Corners[0].Color;
					Quad[Corner].U = U;
					Quad[Corner].V = V;
				}
				const FCallerScope Caller(PictureCaller, "split");
				const uint64 Name = PictureName(Vram, Region.View, Part, true);
				const uint8* Kind = Name != 0 ? InPack(Name) : nullptr;
				if (Kind == nullptr || !IsReady(PathOf(Name, *Kind)))
				{
					Waiting += Kind != nullptr ? 1 : 0;
					bPartWaiting = bPartWaiting || Kind != nullptr;
					PushPrimitive(Into.Get(Blend, {}), Quad, 4, Look, Facing);
					continue;
				}
				const float PictureWide = static_cast<float>(Part.UploadUnitsWide * Per), PictureHigh = static_cast<float>(Part.UploadUnitsHigh);
				const float AddU = static_cast<float>(Part.FromU - (U0 + Part.U)), AddV = static_cast<float>(Part.FromV - (V0 + Part.V));
				if (Blend != EBlend::Opaque)
				{
					NoteSemiPicture(PathOf(Name, *Kind), Vram, Page, Clut, U0 + Part.U - Part.FromU, V0 + Part.V - Part.FromV, Part.UploadUnitsWide * Per, Part.UploadUnitsHigh);
					NoteRim(PathOf(Name, *Kind), static_cast<int>(std::floor(Ua)), static_cast<int>(std::floor(Va)),
						std::max(static_cast<int>(std::floor(Ua)), static_cast<int>(std::ceil(Ub)) - 1),
						std::max(static_cast<int>(std::floor(Va)), static_cast<int>(std::ceil(Vb)) - 1));
				}
				FLook InPicture = Look;
				InPicture.Clamp = {(Part.FromU) / PictureWide, (Part.FromV) / PictureHigh, (Part.FromU + Part.Width) / PictureWide,
					(Part.FromV + Part.Height) / PictureHigh};
				for (FCorner& Corner : Quad)
				{
					Corner.U = (Corner.U + AddU) / PictureWide;
					Corner.V = (Corner.V + AddV) / PictureHigh;
				}
				PushPrimitive(Into.Get(Blend, PathOf(Name, *Kind)), Quad, 4, InPicture, Facing);
			}
			bGaps = std::find(Covered.begin(), Covered.end(), uint8{0}) != Covered.end();
			return true;
		}

		/** A page's "page:" key, written once: it was formatted and allocated again for every polygon of the page. */
		std::unordered_map<uint64, std::string> PageKeys;
		const std::string& PageKeyOf(uint32 View, uint32 State)
		{
			std::string& Key = PageKeys[static_cast<uint64>(View) << 32 | State];
			if (Key.empty())
			{
				char Text[32];
				std::snprintf(Text, sizeof(Text), "page:%08x-%08x", View, State);
				Key = Text;
			}
			return Key;
		}

		/**
		 * A polygon of a model laid in a map's or a battle stage's scene: textured from the page with the pack's pictures
		 * laid in (its texels across 0-1, taps kept inside the polygon's texels) where the page has any, else from VRAM.
		 */
		void PushScenery(FCollector& Into, const FVram& Vram, std::array<FCorner, 4> Corners, int Count, FLook Look, bool bTextured,
			const FTexturePage& Page, const FClutPosition& Clut, EBlend Blend, const std::array<std::array<float, 3>, 4>* CornerNormals = nullptr)
		{
			const uint32 PageView = PackTextureView(Page, Clut);
			// Every lookup for a model's polygon (its page's pictures, the report's notes) is the scenery's: the palette hold's class.
			const FCallerScope Caller(PictureCaller, SceneryCaller);
			const bool bPictures = bTextured && Options.bHd && !Pack.empty() && Page.Y < FVram::Height && PageState(Vram, PageView) != 0;
			// The page's picture of the pictures laid in now: each state its own (an animated palette's may change them).
			const std::string& Key = PageKeyOf(PageView, bPictures ? PageState(Vram, PageView) : 0u);
			// XENO_TRACE_PAGES=1 (checks): a line when a model's page with pictures is first drawn, with the build's number.
			static const bool bTracePages = std::getenv("XENO_TRACE_PAGES") != nullptr;
			if (static std::unordered_set<std::string> Traced; bTracePages && bPictures && Traced.insert(Key).second)
			{
				std::fprintf(stderr, "page first drawn: build %d scene %d %s page %d,%d clut %d,%d\n", TracedBuilds, SceneGeneration, Key.c_str(), Page.X, Page.Y, Clut.X, Clut.Y);
			}
			// XENO_DUMP_OBJECTS=1 (checks): each scenery/object polygon drawn onto the 2D layer (a battle's links over its fade
			// or HUD): its page, CLUT, texels, whether the page has pictures, and each upload under its texels with its name.
			static const bool bDumpObjects = std::getenv("XENO_DUMP_OBJECTS") != nullptr;
			// A frame report takes every one (the field's, the world map's, the arena's too), and notes the uploads under it
			// without their picture.
			if (Report != nullptr && bTextured)
			{
				const bool bWaiting = bPictures && !IsReady(Key);
				float MinU = 256.0f, MinV = 256.0f, MaxU = 0.0f, MaxV = 0.0f;
				for (int Corner = 0; Corner < Count; ++Corner)
				{
					MinU = std::min(MinU, Corners[static_cast<std::size_t>(Corner)].U);
					MinV = std::min(MinV, Corners[static_cast<std::size_t>(Corner)].V);
					MaxU = std::max(MaxU, Corners[static_cast<std::size_t>(Corner)].U);
					MaxV = std::max(MaxV, Corners[static_cast<std::size_t>(Corner)].V);
				}
				DumpPath = !Options.bHd || Pack.empty() ? "vram (no pack)" : Page.Y >= FVram::Height ? "vram (the port's rows)"
					: !bPictures ? "vram (no picture of any upload on its page)" : bWaiting ? "vram (waiting for its page)" : std::string("page ") + Key;
				if (Options.bHd && !Pack.empty())
				{
					const int U0 = static_cast<int>(MinU), V0 = static_cast<int>(MinV);
					const std::vector<FBeetleTexturePart> Parts = PartsUnder(Vram, Page, Clut, U0, V0, static_cast<int>(std::ceil(MaxU)) - U0 + 1,
						static_cast<int>(std::ceil(MaxV)) - V0 + 1);
					for (const FBeetleTexturePart& Part : Parts)
					{
						if (PictureName(Vram, PageView, Part) != 0)
						{
							if (bWaiting)
							{
								NoteReportPart("model", Page, U0, V0, Part, "waiting: its page with the pack's pictures was still loading");
							}
							continue;
						}
						std::string Why = bPictures ? "its page has pictures, this upload none: the original's texels scaled up"
							: "no upload on its page has a picture: drawn from VRAM";
						if (const int Others = OtherPalettes(Part); Others > 0)
						{
							Why += " (the pack has this upload under " + std::to_string(Others) + " other palette" + (Others > 1 ? "s" : "") + ")";
						}
						NoteReportPart("model", Page, U0, V0, Part, Why);
					}
					if (Parts.empty() && Page.Y >= FVram::Height)
					{
						FReportMiss Miss;
						Miss.Kind = "model";
						Miss.Name = "-";
						Miss.Why = "texels in the port's own rows of VRAM: no pack name";
						Miss.Who = Report->Who;
						Report->Misses.push_back(std::move(Miss));
					}
				}
			}
			else if (Report != nullptr)
			{
				DumpPath = "untextured";
			}
			if (((bDumpObjects && bBattleDrawing) || Report != nullptr) && bTextured)
			{
				float MinU = 256.0f, MinV = 256.0f, MaxU = 0.0f, MaxV = 0.0f;
				for (int Corner = 0; Corner < Count; ++Corner)
				{
					MinU = std::min(MinU, Corners[static_cast<std::size_t>(Corner)].U);
					MinV = std::min(MinV, Corners[static_cast<std::size_t>(Corner)].V);
					MaxU = std::max(MaxU, Corners[static_cast<std::size_t>(Corner)].U);
					MaxV = std::max(MaxV, Corners[static_cast<std::size_t>(Corner)].V);
				}
				Dump("object %s: corners %d page %d,%d depth %d clut %d,%d uv %g..%g,%g..%g blend %d pictures %d %s:", bBattleToScreen ? "over layers" : "scene", Count, Page.X, Page.Y,
					static_cast<int>(Page.Depth), Clut.X, Clut.Y, MinU, MaxU, MinV, MaxV, static_cast<int>(Blend), bPictures ? 1 : 0, Key.c_str());
				for (const FBeetleTexturePart& Part : PartsUnder(Vram, Page, Clut, static_cast<int>(MinU), static_cast<int>(MinV),
						 static_cast<int>(std::ceil(MaxU)) - static_cast<int>(MinU) + 1, static_cast<int>(std::ceil(MaxV)) - static_cast<int>(MinV) + 1))
				{
					Dump(" [%s at %d,%d %dx%d of %dx%d units%s]", BeetleTextureFileName({Part.Upload, Part.Palette}).c_str(), Part.U, Part.V, Part.Width,
						Part.Height, Part.UploadUnitsWide, Part.UploadUnitsHigh, PictureName(Vram, PageView, Part) != 0 ? " in-pack" : "");
				}
				if (Report != nullptr)
				{
					// The report's own addition: what the polygon is of, and the path its texels took.
					Dump(" (%s) -> %s", Report->Who.c_str(), DumpPath.c_str());
				}
				Dump("\n");
			}
			// From VRAM a polygon samples only its own corners' texels, first to last inclusive (Weltall's reference renderer,
			// FieldSceneMesh.cpp TexelMin/TexelMax, FieldScene.usf PolygonTexel): the PS1 steps its texels in integers inside
			// them, while a GPU's interpolation may land a hair outside (a flat strip at v = 128 read at 127.9999 takes the
			// row above, another texture's). A caller's own range (the world map's pieces) stands; a texture window has none.
			if (bTextured && Look.Clamp[2] < 0.0f && (static_cast<int>(Look.Flags) & static_cast<int>(FlagWindow)) == 0)
			{
				float MinU = 256.0f, MinV = 256.0f, MaxU = 0.0f, MaxV = 0.0f;
				for (int Corner = 0; Corner < Count; ++Corner)
				{
					MinU = std::min(MinU, Corners[static_cast<std::size_t>(Corner)].U);
					MinV = std::min(MinV, Corners[static_cast<std::size_t>(Corner)].V);
					MaxU = std::max(MaxU, Corners[static_cast<std::size_t>(Corner)].U);
					MaxV = std::max(MaxV, Corners[static_cast<std::size_t>(Corner)].V);
				}
				Look.Clamp = {MinU, MinV, MaxU, MaxV};
			}
			// A page the display has not built yet is drawn from VRAM until it has (asked for meanwhile).
			if (bPictures && !IsReady(Key))
			{
				++Waiting;
				++FromVram;
				++SceneryVram;
				PushPrimitive(Into.Get(Blend, {}), Corners, Count, Look, nullptr, CornerNormals);
			}
			else if (bPictures)
			{
				float MinU = 256.0f, MinV = 256.0f, MaxU = 0.0f, MaxV = 0.0f;
				for (int Corner = 0; Corner < Count; ++Corner)
				{
					MinU = std::min(MinU, Corners[static_cast<std::size_t>(Corner)].U);
					MinV = std::min(MinV, Corners[static_cast<std::size_t>(Corner)].V);
					MaxU = std::max(MaxU, Corners[static_cast<std::size_t>(Corner)].U);
					MaxV = std::max(MaxV, Corners[static_cast<std::size_t>(Corner)].V);
				}
				Look.Clamp = {MinU / 256.0f, MinV / 256.0f, MaxU / 256.0f, MaxV / 256.0f};
				++SceneryHd;
				SceneryHdMixed += SceneryRegionMixed(Vram, Page, Clut, MinU, MinV, MaxU, MaxV) ? 1 : 0;
				if (Blend != EBlend::Opaque)
				{
					// The page's picture spans its 256 x 256 texel coordinates (uv / 256).
					NoteSemiPicture(Key, Vram, Page, Clut, 0, 0, 256, 256);
					NoteRim(Key, static_cast<int>(std::floor(MinU)), static_cast<int>(std::floor(MinV)),
						std::max(static_cast<int>(std::floor(MinU)), static_cast<int>(std::ceil(MaxU)) - 1),
						std::max(static_cast<int>(std::floor(MinV)), static_cast<int>(std::ceil(MaxV)) - 1));
				}
				for (FCorner& Corner : Corners)
				{
					Corner.U /= 256.0f;
					Corner.V /= 256.0f;
				}
				++HdUpload;
				PushPrimitive(Into.Get(Blend, Key), Corners, Count, Look, nullptr, CornerNormals);
			}
			else if (bTextured)
			{
				++FromVram;
				++SceneryVram;
				PushPrimitive(Into.Get(Blend, {}), Corners, Count, Look, nullptr, CornerNormals);
			}
			else
			{
				PushPrimitive(Into.Get(Blend, {}), Corners, Count, Look, nullptr, CornerNormals);
			}
		}

		/**
		 * A quad facing the screen whose corners a GTE matrix puts in view space: a sprite's piece or a particle. Weltall gives
		 * a sprite's piece its whole cell, w x h, with texels to one past the last; the game's own UVs end at the last texel,
		 * w - 1 and h - 1, stretched over the cell, and the pack's pictures are made for that (the user's model of a frame,
		 * xeno_sprites/tools/eyepatch_fix/patch_game.py game_part, checked against the game). Nearer gives the piece's place
		 * in depth: cells overlap, and the PS1 draws a sprite's first pieces over its later ones (the model's layouts list
		 * them the other way round and paint the last on top).
		 */
		void PushViewQuad(FCollector& Into, const FVram& Vram, const FGteMatrix& Matrix, const std::array<FGteVector, 4>& Corners,
			const std::array<std::array<int16, 2>, 4>& Texels, uint16 PageAttribute, uint16 ClutAttribute, bool bPortRows, uint32 Color, bool bRaw,
			bool bSemi, bool bSprite, bool bPackPicture = true, float Nearer = 1.0f, const std::array<float, 4>* Pivot = nullptr)
		{
			std::array<std::array<float, 3>, 4> Places{};
			for (std::size_t Corner = 0; Corner < 4; ++Corner)
			{
				Places[Corner] = ToGodot(ViewPoint(Matrix, Corners[Corner]));
				for (float& Axis : Places[Corner])
				{
					Axis *= Nearer;
				}
			}
			PushViewQuadAt(Into, Vram, Places, Texels, PageAttribute, ClutAttribute, bPortRows, Color, bRaw, bSemi, bSprite, bPackPicture, Pivot);
		}

		/** PushViewQuad with its corners already placed (Godot's view space, or the battle's 2D layer's pixels). */
		void PushViewQuadAt(FCollector& Into, const FVram& Vram, const std::array<std::array<float, 3>, 4>& Places,
			std::array<std::array<int16, 2>, 4> Texels, uint16 PageAttribute, uint16 ClutAttribute, bool bPortRows, uint32 Color, bool bRaw,
			bool bSemi, bool bSprite, bool bPackPicture, const std::array<float, 4>* Pivot = nullptr, bool bSoftShadow = false)
		{
			if (bSprite)
			{
				// Corners 0 and 2 hold U0, 1 and 3 U1; 0 and 1 V0, 2 and 3 V1.
				const int Columns = Texels[1][0] - Texels[0][0], Rows = Texels[2][1] - Texels[0][1];
				const int16 LastU = std::max(Texels[0][0], Texels[1][0]), LastV = std::max(Texels[0][1], Texels[2][1]);
				for (auto& Texel : Texels)
				{
					Texel[0] = static_cast<int16>(Texel[0] == LastU && Columns != 0 ? Texel[0] - 1 : Texel[0]);
					Texel[1] = static_cast<int16>(Texel[1] == LastV && Rows != 0 ? Texel[1] - 1 : Texel[1]);
				}
			}
			const FTexturePage Page = bPortRows ? FTexturePage::FromPortAttribute(PageAttribute) : FTexturePage::FromAttribute(PageAttribute);
			const FClutPosition Clut = bPortRows ? FClutPosition::FromPortAttribute(ClutAttribute) : FClutPosition::FromAttribute(ClutAttribute);
			FLook Look;
			SetPage(Look, Page, Clut);
			Look.Flags = (bRaw ? FlagRaw : 0.0f) + (bSemi ? FlagSemi : 0.0f) + (bSoftShadow ? FlagSoftShadow : 0.0f);
			Look.Order = CurrentOrder;
			const EBlend Blend = bSoftShadow ? EBlend::Average : bSemi ? BlendOf(Page.Blend) : EBlend::Opaque;
			if (Pivot != nullptr)
			{
				// A field character's piece: where its character stands (its feet, Godot's view space, w 1), CUSTOM3 for the
				// display's shadow pass (main.gd turns the character to face the sun there). The world's surfaces have no area.
				Look.Area = *Pivot;
			}
			int16 MinU = 255, MinV = 255, MaxU = 0, MaxV = 0;
			for (const auto& Texel : Texels)
			{
				MinU = std::min(MinU, Texel[0]);
				MinV = std::min(MinV, Texel[1]);
				MaxU = std::max(MaxU, Texel[0]);
				MaxV = std::max(MaxV, Texel[1]);
			}
			// A sprite's texels end at the last (above); a particle's far edges lie one past its last texel.
			const int16 Past = bSprite ? 0 : 1;
			Look.Clamp = {static_cast<float>(MinU), static_cast<float>(MinV), static_cast<float>(std::max<int16>(MinU, MaxU - Past)),
				static_cast<float>(std::max<int16>(MinV, MaxV - Past))};
			std::array<FCorner, 4> Quad{};
			for (std::size_t Corner = 0; Corner < 4; ++Corner)
			{
				Quad[Corner].Pos = Places[Corner];
				Quad[Corner].Color = {static_cast<uint8_t>(Color), static_cast<uint8_t>(Color >> 8), static_cast<uint8_t>(Color >> 16)};
				Quad[Corner].U = Texels[Corner][0];
				Quad[Corner].V = Texels[Corner][1];
			}
			// Lit as the ground under it would be: half toward the camera, half up the screen.
			static const std::array<float, 3> Facing{0.0f, 0.5f, 0.866f};
			// A battle is drawn as the game draws it: its shadows are always the game's own.
			if (!bPackPicture && Options.bSoftShadows && !bBattleDrawing)
			{
				// Only where the game's own shadow shows: an actor kept invisible has one of transparent texels.
				const int MidU = (MinU + MaxU) / 2, MidV = (MinV + MaxV) / 2;
				const int Per = TexelsPerUnit(Page.Depth);
				const uint16 Word = Vram.TexelAt(Page.X + MidU / Per, Page.Y + MidV);
				const uint16 Texel = Page.Depth == ETextureDepth::Indexed4 ? Vram.TexelAt(Clut.X + (Word >> ((MidU & 3) * 4) & 15), Clut.Y)
					: Page.Depth == ETextureDepth::Indexed8 ? Vram.TexelAt(Clut.X + (Word >> ((MidU & 1) * 8) & 255), Clut.Y)
					: Word;
				if (Texel == 0)
				{
					return;
				}
				// A soft ellipse across the quad the game lays on the floor.
				Look.Depth = 5.0f;
				for (std::size_t Corner = 0; Corner < 4; ++Corner)
				{
					Quad[Corner].U = (Corner & 1) != 0 ? 1.0f : 0.0f;
					Quad[Corner].V = (Corner & 2) != 0 ? 1.0f : 0.0f;
					// A hair toward the camera, over the floor it lies on (the PS1 draws it after the floor; here depth decides).
					for (float& Axis : Quad[Corner].Pos)
					{
						Axis *= 0.997f;
					}
				}
				PushPrimitive(Into.Get(EBlend::Average, {}), Quad, 4, Look, &Facing);
				return;
			}
			if (!bPackPicture)
			{
				++FromVram;
				PushPrimitive(Into.Get(Blend, {}), Quad, 4, Look, &Facing);
				return;
			}
			// A sprite's texels end at the last one (above), a particle's one past it.
			bHitsOnly = bSoftShadow;
			PushTextured(Into, FrameHits, Vram, Blend, Quad, 4, Look, Page, Clut, !bSprite, bSprite, &Facing,
				bSprite && !bSoftShadow ? ETally::Sprite : ETally::None);
			bHitsOnly = false;
		}

		/**
		 * The 2D layer's primitives (the field's Screen, the battle's HUD, a menu's, the notice's, a card's) pushed in the
		 * list's order: those from First to End, without those of SkippedKey (0: none skipped).
		 */
		void PushDrawList(FCollector& Into, const FVram& Vram, const FDrawList& List, std::size_t First = 0, std::size_t End = SIZE_MAX,
			uint32 SkippedKey = 0, bool bTallied = true)
		{
			End = std::min(End, List.Primitives.size());
			for (std::size_t Index = First; Index < End; ++Index)
			{
				const FDrawPrimitive& Primitive = List.Primitives[Index];
				if (SkippedKey != 0 && Primitive.BlendKey == SkippedKey)
				{
					continue;
				}
				MixScreen(Primitive);
				FLook Look;
				EBlend Blend = EBlend::Opaque;
				const bool bSemi = Primitive.Blend != EDrawBlend::Opaque;
				if (Primitive.Texture)
				{
					SetPage(Look, Primitive.Texture->Page, Primitive.Texture->Clut);
					Blend = bSemi ? BlendOf(Primitive.Texture->Page.Blend) : EBlend::Opaque;
				}
				else if (bSemi)
				{
					Blend = BlendOf(Primitive.UntexturedBlend);
				}
				Look.Flags = (Primitive.bModulate ? 0.0f : FlagRaw) + (bSemi ? FlagSemi : 0.0f)
					+ (Primitive.Blend == EDrawBlend::SemiTransparentAll ? FlagSemiAll : 0.0f);
				Look.Spans = Primitive.bSpansDisplay || bListSpans ? 1.0f : 0.0f;
				// A list of a screen with other lines than the layer's (the world map's 216 under a menu's 224, a card's 224 over
				// the world map's 216): each screen is fitted to the display's height, centred, so its pixels scale about the
				// middle column (ListScale = the layer's lines over the list's). A list whose screen counts more columns across
				// the same width (the arena's winner screen) has them scaled first (ListColumnScale).
				const auto ScaledX = [this](float X) { return ListScale == 1.0f && ListColumnScale == 1.0f ? X : 160.0f + (X * ListColumnScale - 160.0f) * ListScale; };
				const auto ScaledY = [this](float Y) { return Y * ListScale; };
				// The GPU's drawing area (a menu's list window): only the pixels inside it are drawn.
				if (!(Primitive.Clip == WholeDrawingArea))
				{
					const FScreenRect& Clip = Primitive.Clip;
					Look.Area = {ScaledX(static_cast<float>(Clip.X)), ScaledY(static_cast<float>(Clip.Y)), ScaledX(static_cast<float>(Clip.X + Clip.Width)),
						ScaledY(static_cast<float>(Clip.Y + Clip.Height))};
				}
				if (Primitive.Texels)
				{
					Look.Clamp = {static_cast<float>(Primitive.Texels->FirstU), static_cast<float>(Primitive.Texels->FirstV),
						static_cast<float>(Primitive.Texels->LastU), static_cast<float>(Primitive.Texels->LastV)};
				}
				// A primitive spread over the whole display has its corners at the display's corners whatever their places in
				// the list, its texels across it as they lie (DrawList.h, bSpansDisplay; Weltall's DrawListRendering.cpp): here
				// the layer's screen's corners, which the 2D layer spreads across the whole window (main.gd, spans).
				const FScreenSize Layer = ScreenSizeOf(ScreenNow());
				std::array<FCorner, 4> Corners{};
				for (std::size_t Corner = 0; Corner < Primitive.CornerCount; ++Corner)
				{
					const FDrawVertex& Vertex = Primitive.Corners[Corner];
					const FDrawColor& Color = Primitive.bGouraud ? Vertex.Color : Primitive.Corners[0].Color;
					Corners[Corner].Pos = {ScaledX(Vertex.X), ScaledY(Vertex.Y), 0.0f};
					if (Primitive.bSpansDisplay && Primitive.CornerCount == 4)
					{
						Corners[Corner].Pos = {(Corner & 1) != 0 ? static_cast<float>(Layer.Width) : 0.0f, (Corner & 2) != 0 ? static_cast<float>(Layer.Height) : 0.0f, 0.0f};
					}
					else if (bListSpans)
					{
						Corners[Corner].Pos[0] = Vertex.X;
					}
					Corners[Corner].Color = {Color.R, Color.G, Color.B};
					Corners[Corner].U = Vertex.U;
					Corners[Corner].V = Vertex.V;
				}
				// A texture in the port's second VRAM state is drawn from VRAM (not passed on yet): textured, never from the pack.
				// The sweep's tallies are of the game's own 2D layer (not of a card the display draws over it).
				ScreenTextured += Primitive.Texture && bTallied ? 1 : 0;
				if (!Primitive.Texture && bSemi)
				{
					CountFullScreen(static_cast<int>(Primitive.UntexturedBlend) & 3, Corners, Primitive.CornerCount, static_cast<float>(Layer.Width),
						static_cast<float>(Layer.Height));
				}
				Into.Area = Look.Area;
				DumpPath = Primitive.Texture ? "vram (second state)" : "untextured";
				if (Report != nullptr)
				{
					Report->Who = "2D primitive " + std::to_string(Index);
				}
				if (Primitive.Texture && Primitive.Texture->Vram == 0)
				{
					PushTextured(Into, FrameHits, Vram, Blend, Corners, Primitive.CornerCount, Look, Primitive.Texture->Page, Primitive.Texture->Clut,
						Primitive.Texels.has_value(), false, nullptr, bTallied ? ETally::Screen : ETally::None, true);
				}
				else
				{
					PushPrimitive(Into.Get(Blend, {}), Corners, Primitive.CornerCount, Look);
				}
				if (Dumping2D())
				{
					Dump("2d %zu key %08x blend %d semi %d modulate %d", Index, Primitive.BlendKey, static_cast<int>(Blend),
						static_cast<int>(Primitive.Blend), Primitive.bModulate ? 1 : 0);
					if (Primitive.Texture)
					{
						Dump(" page %d,%d depth %d pageblend %d clut %d,%d", Primitive.Texture->Page.X, Primitive.Texture->Page.Y,
							static_cast<int>(Primitive.Texture->Page.Depth), static_cast<int>(Primitive.Texture->Page.Blend), Primitive.Texture->Clut.X,
							Primitive.Texture->Clut.Y);
					}
					if (Primitive.Texels)
					{
						Dump(" texels %d,%d-%d,%d", Primitive.Texels->FirstU, Primitive.Texels->FirstV, Primitive.Texels->LastU,
							Primitive.Texels->LastV);
					}
					if (!(Primitive.Clip == WholeDrawingArea))
					{
						Dump(" clip %d,%d %dx%d", Primitive.Clip.X, Primitive.Clip.Y, Primitive.Clip.Width, Primitive.Clip.Height);
					}
					Dump(" colour %d,%d,%d", Primitive.Corners[0].Color.R, Primitive.Corners[0].Color.G, Primitive.Corners[0].Color.B);
					Dump(" corners");
					for (std::size_t Corner = 0; Corner < Primitive.CornerCount; ++Corner)
					{
						Dump(" (%g,%g uv %g,%g)", Primitive.Corners[Corner].X, Primitive.Corners[Corner].Y, Primitive.Corners[Corner].U,
							Primitive.Corners[Corner].V);
					}
					Dump(" -> %s\n", DumpPath.c_str());
				}
			}
			Into.Area = {-1.0f, -1.0f, -1.0f, -1.0f};
		}

		// ---- The scene's generation: the "page:" textures and the scenery caches belong to one map, or one battle ----

		/** Counts the scenes drawn since the session opened (Info's MapLoads): a new map, a new program, a battle whose setup loads finished. */
		int SceneGeneration = 0;
		int64 SceneKey = -1;

		int TracedBuilds = 0;
		void FollowScene()
		{
			++TracedBuilds;
			if (static const char* Watched = std::getenv("XENO_TRACE_VIEW"); Watched != nullptr && SceneVram() != nullptr)
			{
				static uint32 Last = 0;
				PageStates.clear();
				if (const uint32 Now = PageState(*SceneVram(), static_cast<uint32>(std::strtoul(Watched, nullptr, 16))); Now != Last)
				{
					std::fprintf(stderr, "watched page: build %d scene %d state %08x\n", TracedBuilds, SceneGeneration, Now);
					Last = Now;
				}
			}
			int64 Key = -1;
			if (Loop)
			{
				Key = static_cast<int64>(Loop->ProgramRuns()) << 32;
				if (const FFieldProgram* Running = Field())
				{
					Key |= static_cast<uint32>(Running->Runtime().MapLoads());
				}
				else if (const FBattleGameProgram* Fight = Battle())
				{
					// The stage's textures are all in VRAM once the setup's loads are done.
					Key |= Fight->Presentation().Show.HasStarted() ? 1u : 0u;
				}
				else if (const FWorldMapProgram* Map = WorldMap())
				{
					// The scene's textures are all in VRAM once its start has drawn the first frame.
					Key |= Map->LatestFrame() != nullptr ? 1u : 0u;
				}
				else if (const FBattlingGameProgram* Arena = Battling())
				{
					// The arena's pictures are uploaded as it starts; the two gears' textures as their bout is chosen and
					// loaded (at the start for the field's bouts, after the menus' choice for theirs): a new pair is a new scene.
					Key |= 1u << 16 | static_cast<uint32>(Arena->Gears()[0]) << 8 | Arena->Gears()[1];
				}
			}
			if (Key != SceneKey)
			{
				SceneKey = Key;
				++SceneGeneration;
				ForgetScenery();
				// The pages are the new scene's: the display builds them again.
				ForgetReadyPages();
			}
		}

		// ---- The Battle program's frame. Adapted from Weltall's own renderer (MIT): Source/Weltall/Private/Rendering/
		// BattleFrameDraw.cpp (the links of the frame's order), BattleObjectsDraw.cpp (the stage's and the 3D objects'),
		// Screens/BattleView.cpp (the HUD through FMenuDrawBuilder). Drawn unlit, in the frame's drawing order: each
		// primitive of the scene gets its place in the order (C1's w), which the battle's shader writes as its depth, so the
		// later one covers the earlier as on the PS1 (the reference renderer's painter's order). What the GPU draws over the
		// fade or the HUD goes on the 2D layer in the order's sequence with them. ----

		bool bBattleDrawing = false;
		/** The place in the drawing order the primitives pushed now take (0 on the field and on the 2D layer). */
		float CurrentOrder = 0.0f;
		int OrderCount = 0;
		/** The links go onto the 2D layer (screen pixels of 320 x 224) rather than into the scene (Godot's view space). */
		bool bBattleToScreen = false;
		float BattleDistance = 512.0f, BattleAcross = 0.0f, BattleLower = 0.0f;
		/** The display's columns over the frame's (1 but on the arena's winner screen, whose 640 columns span the 320's width). */
		float BattleColumnScale = 1.0f;
		FMenuDrawBuilder HudBuilder;
		FMenuFrame HudFrame;
		FDrawList HudList;
		std::vector<FFieldBackdropQuad> BackdropQuads;
		/** Nearer than this (view units) a corner is behind the eye or at it: its primitive is not drawn (the GTE's own limit). */
		static constexpr float NearestDepth = 1.0f;

		const FBattleGameProgram* Battle() const { return Loop ? Loop->Battle() : nullptr; }

		/** The battle's frame once its show has begun (before that, the transition: nothing of the battle is drawn yet). */
		const FBattleShowFrame* BattleFrame() const
		{
			const FBattleGameProgram* Fight = Battle();
			if (Fight == nullptr || !Fight->Presentation().HasBegun())
			{
				return nullptr;
			}
			const FBattleShowFrame& Frame = Fight->Presentation().Show.Frame();
			return Frame.Vram != nullptr ? &Frame : nullptr;
		}

		/** VRAM of what is drawn now: the field's, or the battle frame's. */
		const FVram* SceneVram() const
		{
			if (const FFieldProgram* Running = Field())
			{
				return &Running->Drawing().Vram();
			}
			if (const FWorldMapProgram* Map = WorldMap())
			{
				return &Map->Drawing().Vram();
			}
			if (const FBattlingGameProgram* Arena = Battling())
			{
				// The arena's own: its pictures, both gears' textures, the fire, the typed lines (FBattlingGameProgram::Vram).
				return &Arena->Vram();
			}
			const FBattleShowFrame* Frame = BattleFrame();
			return Frame != nullptr ? Frame->Vram : nullptr;
		}

		/** Where the GPU draws the first layer (the fade or the HUD): the scene's links come before it. */
		static std::size_t FirstLayer(const FBattleShowFrame& Frame)
		{
			for (std::size_t Index = 0; Index < Frame.Order.size(); ++Index)
			{
				if (Frame.Order[Index].Kind == EBattleShowLink::Fade || Frame.Order[Index].Kind == EBattleShowLink::Hud)
				{
					return Index;
				}
			}
			return Frame.Order.size();
		}

		void BeginBattleDrawing(const FBattleShowFrame& Frame, bool bToScreen)
		{
			bBattleDrawing = true;
			bBattleToScreen = bToScreen;
			BattleWhole = BattleClipped = BattleBehind = 0;
			BattleWholeFrame.clear();
			if (PartShapes.size() > 4096)
			{
				PartShapes.clear();
			}
			OrderCount = 0;
			CurrentOrder = 0.0f;
			BattleDistance = static_cast<float>(std::max<int32>(Frame.ProjectionDistance, 1));
			// The camera projects about the screen's middle; the battle's centre lies elsewhere (below it): each point moves
			// across and down in proportion to its depth (BattleFrameDraw.cpp, BuildBattleDraw).
			BattleColumnScale = 1.0f;
			BattleAcross = (static_cast<float>(Frame.CentreX) - 160.0f) / BattleDistance;
			BattleLower = (static_cast<float>(Frame.CentreY) - 112.0f) / BattleDistance;
			if (Frame.Vram != nullptr)
			{
				WarmBattleSpriteHits(Frame, *Frame.Vram);
				FindBattleWholeFrames(Frame, *Frame.Vram);
			}
		}

		/**
		 * The pictures of the frame's sprite pieces looked up before anything is drawn, as their own drawing looks them
		 * up (PushViewQuadAt's texels, PushTextured's region): a shadow, drawn before its sprite, takes only what they
		 * found (bHitsOnly). Its own lookup, on the frames a sprite fades in with its shadow drawn and the sprite not,
		 * left the lookups by content a miss the sprite kept (a wolf of the forest in its original pixels).
		 */
		/**
		 * A sprite frame's whole picture (FWholeFrames) when it has one and it is loaded; nullptr otherwise. The first frame
		 * of a folder found asks for all its pictures, so the frames after find theirs loaded. Unit: the parts' own units
		 * per pixel. XENO_WHOLE_LOG=1: each lookup on stderr, Who saying whose.
		 */
		template <typename FWho>
		const FWholeFrame* FindWholeFrame(const FVram& Vram, const std::vector<const FSpriteQuad*>& Parts, float& Unit, FWho Who, uint64* OutSignature = nullptr,
			bool* bOutFound = nullptr)
		{
			const uint64 Signature = WholeFrameSignature(Vram, Parts, Unit);
			const auto Found = Signature != 0 ? WholeFrames.Frames.find(Signature) : WholeFrames.Frames.end();
			const bool bFound = Found != WholeFrames.Frames.end();
			if (OutSignature != nullptr)
			{
				*OutSignature = Signature;
			}
			if (bOutFound != nullptr)
			{
				*bOutFound = bFound;
			}
			if (bFound && RecolourGuideOn() && Found->second.Picture.find("-t") != std::string::npos)
			{
				// A recoloured picture's guide, before its first ask (the loader reads it as it recolours).
				int Table = 0;
				WholeFramePictureEntry(Found->second.Picture, Table);
				if (Table != 0)
				{
					const std::lock_guard<std::mutex> Lock(WholeFrameGuideLock());
					auto& Guides = WholeFrameGuides();
					if (Guides.find(Found->second.Picture) == Guides.end())
					{
						const FWholeFrame& Frame = Found->second;
						Guides.emplace(Frame.Picture, BuildWholeFrameGuide(Vram, Parts, Frame.X0, Frame.Y0, Frame.X1, Frame.Y1, Frame.bMirror));
					}
				}
			}
			// The frame's own picture is asked for now; its group's after it, as the display has room (AskLater).
			const bool bReady = bFound && IsReady(Found->second.Picture);
			if (bFound && WholeGroupsAsked.insert(Found->second.Group).second)
			{
				for (const std::string& Picture : WholeFrames.Groups[static_cast<std::size_t>(Found->second.Group)])
				{
					AskLater(Picture);
				}
			}
			static const bool bLog = std::getenv("XENO_WHOLE_LOG") != nullptr;
			if (bLog)
			{
				std::fprintf(stderr, "whole: frame %lld %s: signature %016llx %s\n", FramesAfter, Who().c_str(), static_cast<unsigned long long>(Signature),
					!bFound ? "not found" : bReady ? "drawn" : "loading");
			}
			return bReady ? &Found->second : nullptr;
		}

		/**
		 * The flat map from a frame's own pixels to view space that lays its parts' middles (Drawn) nearest to where the game has
		 * them (Seen), by least squares; a mirrored sprite comes out as a map that mirrors. Off: the mean distance left, in the
		 * sprite's pixels. False when the middles lie on one line or the map would squash the picture.
		 */
		static bool PlacePosedFrame(const std::vector<std::array<float, 3>>& Seen, const std::vector<std::array<float, 2>>& Drawn, FPosedPlace& Place, float& Off)
		{
			const double Count = static_cast<double>(Seen.size());
			if (Seen.size() < 3 || Drawn.size() != Seen.size())
			{
				return false;
			}
			double MeanX = 0.0, MeanY = 0.0, Mean[3] = {0.0, 0.0, 0.0};
			for (std::size_t Number = 0; Number < Seen.size(); ++Number)
			{
				MeanX += Drawn[Number][0] / Count;
				MeanY += Drawn[Number][1] / Count;
				for (std::size_t Row = 0; Row < 3; ++Row)
				{
					Mean[Row] += Seen[Number][Row] / Count;
				}
			}
			double XX = 0.0, XY = 0.0, YY = 0.0, XV[3] = {0.0, 0.0, 0.0}, YV[3] = {0.0, 0.0, 0.0};
			for (std::size_t Number = 0; Number < Seen.size(); ++Number)
			{
				const double X = Drawn[Number][0] - MeanX, Y = Drawn[Number][1] - MeanY;
				XX += X * X, XY += X * Y, YY += Y * Y;
				for (std::size_t Row = 0; Row < 3; ++Row)
				{
					XV[Row] += X * (Seen[Number][Row] - Mean[Row]);
					YV[Row] += Y * (Seen[Number][Row] - Mean[Row]);
				}
			}
			const double Det = XX * YY - XY * XY;
			if (Det <= 1e-3 * (XX + YY) * (XX + YY))
			{
				return false;
			}
			double AlongX = 0.0, AlongY = 0.0;
			for (std::size_t Row = 0; Row < 3; ++Row)
			{
				const double StepX = (XV[Row] * YY - YV[Row] * XY) / Det, StepY = (YV[Row] * XX - XV[Row] * XY) / Det;
				Place.Rows[Row] = {static_cast<float>(StepX), static_cast<float>(StepY), static_cast<float>(Mean[Row] - StepX * MeanX - StepY * MeanY)};
				AlongX += StepX * StepX;
				AlongY += StepY * StepY;
			}
			AlongX = std::sqrt(AlongX), AlongY = std::sqrt(AlongY);
			const double Scale = (AlongX + AlongY) / 2.0;
			if (Scale <= 1e-6 || std::min(AlongX, AlongY) < 0.6 * std::max(AlongX, AlongY))
			{
				return false;
			}
			double Left = 0.0;
			for (std::size_t Number = 0; Number < Seen.size(); ++Number)
			{
				double Square = 0.0;
				for (std::size_t Row = 0; Row < 3; ++Row)
				{
					const double At = Place.Rows[Row][0] * Drawn[Number][0] + Place.Rows[Row][1] * Drawn[Number][1] + Place.Rows[Row][2] - Seen[Number][Row];
					Square += At * At;
				}
				Left += std::sqrt(Square) / Scale / Count;
			}
			Off = static_cast<float>(Left);
			return true;
		}

		/**
		 * A battle sprite no signature finds, looked up by its parts alone (13.12.2026: Rico's deathblows - the game moves
		 * the sprite's parts off their place for a spin, or turns some by matrices of their own, and no frame of the index
		 * has that signature; they showed as the old pack's pieces). The frame whose parts are these (FWholeFrames::ByParts;
		 * of several, the one laid out most alike). Parts all level and only moved together (or mirrored): the frame's
		 * picture whole, its rectangle moved (BattleMovedFrames). Otherwise each part takes its own rectangle of the
		 * picture, at the corners the game gives it (BattlePartUv). True when a frame was found (its picture may be loading).
		 */
		bool FindBattlePartsFrame(const FVram& Vram, std::size_t Drawer, const std::vector<const FSpriteQuad*>& Parts, const std::vector<std::size_t>& Numbers,
			uint64 Signature)
		{
			if (Signature != 0 && PartsMisses.count(Signature) != 0)
			{
				return false;
			}
			std::vector<FOwn> Owns;
			if (!SpriteOwnCorners(Parts, Owns))
			{
				return false;
			}
			struct FShown
			{
				std::size_t Part = 0;
				uint64 Hash = 0;
				int Flip = 0;
				float MinX = 0.0f, MinY = 0.0f, MaxX = 0.0f, MaxY = 0.0f, Unit = 0.0f;
				bool bLevel = false;
			};
			std::vector<FShown> Shown;
			std::vector<uint64> Hashes;
			for (std::size_t Number = 0; Number < Parts.size(); ++Number)
			{
				const FOwn& Own = Owns[Number];
				const float Area = (Own[1][0] - Own[0][0]) * (Own[2][1] - Own[0][1]) - (Own[1][1] - Own[0][1]) * (Own[2][0] - Own[0][0]);
				if (std::abs(Area) < 1e-3f)
				{
					continue;	// a piece with no area shows nothing (WholeFrameSignature leaves it out too)
				}
				FShown Each;
				Each.Part = Number;
				Each.Hash = PartCanonHash(Vram, *Parts[Number], Each.Flip);
				Each.MinX = std::min(std::min(Own[0][0], Own[1][0]), std::min(Own[2][0], Own[3][0]));
				Each.MaxX = std::max(std::max(Own[0][0], Own[1][0]), std::max(Own[2][0], Own[3][0]));
				Each.MinY = std::min(std::min(Own[0][1], Own[1][1]), std::min(Own[2][1], Own[3][1]));
				Each.MaxY = std::max(std::max(Own[0][1], Own[1][1]), std::max(Own[2][1], Own[3][1]));
				Each.bLevel = Own[1][1] == Own[0][1] && Own[2][0] == Own[0][0];
				const float Wide = static_cast<float>(std::max(1, std::abs(Parts[Number]->U1 - Parts[Number]->U0)));
				Each.Unit = std::hypot(Own[1][0] - Own[0][0], Own[1][1] - Own[0][1]) / Wide;
				Shown.push_back(Each);
				Hashes.push_back(Each.Hash);
			}
			if (Shown.empty())
			{
				return false;
			}
			std::sort(Hashes.begin(), Hashes.end());
			std::vector<uint8> Data;
			Data.reserve(4 + Hashes.size() * 8);
			for (int Byte = 0; Byte < 4; ++Byte)
			{
				Data.push_back(static_cast<uint8>(Hashes.size() >> (Byte * 8)));
			}
			for (const uint64 Hash : Hashes)
			{
				for (int Byte = 0; Byte < 8; ++Byte)
				{
					Data.push_back(static_cast<uint8>(Hash >> (Byte * 8)));
				}
			}
			const auto Found = WholeFrames.ByParts.find(Fnv64(Data.data(), Data.size()));
			float Unit = 0.0f;
			for (const FShown& Each : Shown)
			{
				Unit = Unit > 0.0f ? Unit : Each.bLevel ? Each.Unit : 0.0f;
			}
			Unit = Unit > 0.0f ? Unit : Shown.front().Unit;
			if (Found == WholeFrames.ByParts.end() || Unit <= 0.0f)
			{
				if (Signature != 0)
				{
					if (PartsMisses.size() > 65536)
					{
						PartsMisses.clear();
					}
					PartsMisses.insert(Signature);
				}
				return false;
			}
			// Of the frames drawn in their true pose, the one whose parts' middles lie just as shown: its picture whole.
			const FPartsFrame* Posed = nullptr;
			FPosedPlace PosedPlace;
			float PosedOff = 0.0f;
			for (const FPartsFrame& Candidate : Found->second)
			{
				if (!Candidate.bPosed)
				{
					continue;
				}
				std::vector<std::array<float, 3>> Seen;
				std::vector<std::array<float, 2>> Drawn;
				std::vector<char> Used(Candidate.Parts.size(), 0);
				for (const FShown& Each : Shown)
				{
					for (std::size_t Other = 0; Other < Candidate.Parts.size(); ++Other)
					{
						if (Used[Other] == 0 && Candidate.Parts[Other].Hash == Each.Hash)
						{
							Used[Other] = 1;
							std::array<float, 3> Middle{};
							for (std::size_t Corner = 0; Corner < 4; ++Corner)
							{
								const std::array<float, 3> At = ViewPoint(Parts[Each.Part]->Matrix, Parts[Each.Part]->Corners[Corner]);
								Middle = {Middle[0] + At[0] / 4.0f, Middle[1] + At[1] / 4.0f, Middle[2] + At[2] / 4.0f};
							}
							Seen.push_back(Middle);
							Drawn.push_back({Candidate.Parts[Other].MiddleX, Candidate.Parts[Other].MiddleY});
							break;
						}
					}
				}
				FPosedPlace Place;
				float Off = 0.0f;
				if (Seen.size() == Shown.size() && PlacePosedFrame(Seen, Drawn, Place, Off) && (Posed == nullptr || Off < PosedOff))
				{
					Posed = &Candidate;
					PosedPlace = Place;
					PosedOff = Off;
				}
			}
			bool bAllPosed = true;
			for (const FPartsFrame& Candidate : Found->second)
			{
				bAllPosed = bAllPosed && Candidate.bPosed;
			}
			static constexpr float PosedLimit = 1.5f;	// sprite pixels off, the mean over the parts
			if (Posed != nullptr && (bAllPosed || PosedOff <= PosedLimit))
			{
				const bool bPosedReady = IsReady(Posed->Whole.Picture);
				if (WholeGroupsAsked.insert(Posed->Whole.Group).second)
				{
					for (const std::string& Picture : WholeFrames.Groups[static_cast<std::size_t>(Posed->Whole.Group)])
					{
						AskLater(Picture);
					}
				}
				if (bPosedReady)
				{
					if (Dumping2D())
					{
						char Note[160];
						std::snprintf(Note, sizeof(Note), " [posed: whole by %zu middles, %.2f pixels off; %zu candidates]", Shown.size(), static_cast<double>(PosedOff),
							Found->second.size());
						BattlePartsNote[Drawer] = Note;
					}
					BattleMovedFrames.push_back(Posed->Whole);	// reserved for every drawer: its place stays
					BattleWholeFrame[Drawer] = &BattleMovedFrames.back();
					BattleWholeFrameUnit[Drawer] = Unit;
					BattleWholeFrameAnchor[Drawer] = Parts.front();
					PosedPlace.bLaid = true;
					BattlePosedPlace[Drawer] = PosedPlace;
				}
				return true;
			}
			// Each shown part's part of a frame (the same hash, each once), and how alike the two are laid out: the parts'
			// middles about their mean, as shown and mirrored.
			const FPartsFrame* Best = nullptr;
			std::vector<std::size_t> BestMatch;
			float BestScore = 0.0f;
			for (const FPartsFrame& Candidate : Found->second)
			{
				std::vector<std::size_t> Match(Shown.size(), Candidate.Parts.size());
				std::vector<char> Used(Candidate.Parts.size(), 0);
				bool bAll = !Candidate.bPosed;	// a posed picture does not fit the parts' level boxes
				for (std::size_t Number = 0; Number < Shown.size() && bAll; ++Number)
				{
					for (std::size_t Other = 0; Other < Candidate.Parts.size(); ++Other)
					{
						if (Used[Other] == 0 && Candidate.Parts[Other].Hash == Shown[Number].Hash)
						{
							Used[Other] = 1;
							Match[Number] = Other;
							break;
						}
					}
					bAll = Match[Number] < Candidate.Parts.size();
				}
				if (!bAll)
				{
					continue;
				}
				float MeanX = 0.0f, MeanY = 0.0f, FrameX = 0.0f, FrameY = 0.0f;
				for (std::size_t Number = 0; Number < Shown.size(); ++Number)
				{
					const FPartsFrame::FPart& Part = Candidate.Parts[Match[Number]];
					MeanX += (Shown[Number].MinX + Shown[Number].MaxX) / 2.0f / Unit;
					MeanY += (Shown[Number].MinY + Shown[Number].MaxY) / 2.0f / Unit;
					FrameX += static_cast<float>(Part.X0 + Part.X1) / 2.0f;
					FrameY += static_cast<float>(Part.Y0 + Part.Y1) / 2.0f;
				}
				const float Count = static_cast<float>(Shown.size());
				MeanX /= Count, MeanY /= Count, FrameX /= Count, FrameY /= Count;
				float Plain = 0.0f, Mirrored = 0.0f;
				for (std::size_t Number = 0; Number < Shown.size(); ++Number)
				{
					const FPartsFrame::FPart& Part = Candidate.Parts[Match[Number]];
					const float X = (Shown[Number].MinX + Shown[Number].MaxX) / 2.0f / Unit - MeanX, Y = (Shown[Number].MinY + Shown[Number].MaxY) / 2.0f / Unit - MeanY;
					const float OtherX = static_cast<float>(Part.X0 + Part.X1) / 2.0f - FrameX, OtherY = static_cast<float>(Part.Y0 + Part.Y1) / 2.0f - FrameY;
					Plain += (X - OtherX) * (X - OtherX) + (Y - OtherY) * (Y - OtherY);
					Mirrored += (X + OtherX) * (X + OtherX) + (Y - OtherY) * (Y - OtherY);
				}
				const float Score = std::min(Plain, Mirrored);
				if (Best == nullptr || Score < BestScore)
				{
					Best = &Candidate;
					BestMatch = Match;
					BestScore = Score;
				}
			}
			if (Best == nullptr)
			{
				return false;
			}
			const FWholeFrame& Whole = Best->Whole;
			const bool bReady = IsReady(Whole.Picture);
			if (WholeGroupsAsked.insert(Whole.Group).second)
			{
				for (const std::string& Picture : WholeFrames.Groups[static_cast<std::size_t>(Whole.Group)])
				{
					AskLater(Picture);
				}
			}
			if (!bReady)
			{
				return true;
			}
			// Only moved (or mirrored and moved): every part level, of one unit, and off its place in the frame by one step.
			bool bPlain = true, bMirrored = true;
			int MoveX = 0, MoveY = 0, MirrorX = 0;
			for (std::size_t Number = 0; Number < Shown.size(); ++Number)
			{
				const FShown& Each = Shown[Number];
				const FPartsFrame::FPart& Part = Best->Parts[BestMatch[Number]];
				if (!Each.bLevel || std::abs(Each.Unit - Unit) > Unit * 0.02f)
				{
					bPlain = bMirrored = false;
					break;
				}
				const int X0 = static_cast<int>(std::nearbyint(Each.MinX / Unit)), Y0 = static_cast<int>(std::nearbyint(Each.MinY / Unit));
				const int X1 = static_cast<int>(std::nearbyint(Each.MaxX / Unit)), Y1 = static_cast<int>(std::nearbyint(Each.MaxY / Unit));
				if (Number == 0)
				{
					MoveX = X0 - Part.X0;
					MoveY = Y0 - Part.Y0;
					MirrorX = X0 + Part.X1;
				}
				const bool bSize = X1 - X0 == Part.X1 - Part.X0 && Y1 - Y0 == Part.Y1 - Part.Y0 && Y0 - Part.Y0 == MoveY;
				bPlain = bPlain && bSize && X0 - Part.X0 == MoveX;
				bMirrored = bMirrored && bSize && X0 + Part.X1 == MirrorX;
			}
			if (bPlain || bMirrored)
			{
				FWholeFrame Moved = Whole;
				Moved.X0 = bPlain ? Whole.X0 + MoveX : MirrorX - Whole.X1;
				Moved.X1 = bPlain ? Whole.X1 + MoveX : MirrorX - Whole.X0;
				Moved.Y0 = Whole.Y0 + MoveY;
				Moved.Y1 = Whole.Y1 + MoveY;
				Moved.bMirror = !bPlain;
				if (Dumping2D())
				{
					char Note[256];
					std::snprintf(Note, sizeof(Note), " [every part by one step: %s x %d y %d; the frame %d %d %d %d -> %d %d %d %d; unit %g; %zu candidates]",
						bPlain ? "plain" : "mirrored", bPlain ? MoveX : MirrorX, MoveY, Whole.X0, Whole.Y0, Whole.X1, Whole.Y1, Moved.X0, Moved.Y0, Moved.X1, Moved.Y1,
						static_cast<double>(Unit), Found->second.size());
					BattlePartsNote[Drawer] = Note;
				}
				BattleMovedFrames.push_back(std::move(Moved));	// reserved for every drawer: its place stays
				BattleWholeFrame[Drawer] = &BattleMovedFrames.back();
				BattleWholeFrameUnit[Drawer] = Unit;
				BattleWholeFrameAnchor[Drawer] = Parts.front();	// the space the step was measured in (SpriteOwnCorners)
				return true;
			}
			// Most of the sprite only moved (14.12.2026: Citan with his sword - a deathblow's frame that is no frame of the
			// index: the body's parts stand as in the frame found and only the sword's or an arm's part is turned or apart.
			// Cut part by part out of a picture drawn as one whole, the figure came out in pieces with straight edges - the
			// user: "half the figure is cut off", "there are cuts"). The parts that are level, of the frame's size and off
			// their place by one and the same step: when they hold at least the share below of the parts' area, the picture is
			// drawn whole, moved by that step - the body right, the turned part as the frame found has it.
			// XENO_PARTS_MOSTLY=<share, 0.6>; 0: off (every such frame in pieces, as before).
			{
				static const float MostlyShare = [] {
					const char* Value = std::getenv("XENO_PARTS_MOSTLY");
					return Value != nullptr ? static_cast<float>(std::atof(Value)) : 0.6f;
				}();
				struct FStep
				{
					int X = 0, Y = 0, Mirror = 0;
					float Area = 0.0f, Unit = 0.0f;
					bool bFits = false;
					std::size_t Group = 0;
				};
				// The parts by matrix: each measured by its own corners under its own matrix (a part carried into the first
				// part's space through the flat inverse stands off its place there by what its depth adds).
				std::vector<const FSpriteQuad*> Groups;
				std::vector<FStep> Steps(Shown.size());
				float AllArea = 0.0f;
				for (std::size_t Number = 0; Number < Shown.size(); ++Number)
				{
					const FSpriteQuad& Quad = *Parts[Shown[Number].Part];
					const FPartsFrame::FPart& Part = Best->Parts[BestMatch[Number]];
					FStep& Step = Steps[Number];
					Step.Area = static_cast<float>((Part.X1 - Part.X0) * (Part.Y1 - Part.Y0));
					AllArea += Step.Area;
					Step.Group = Groups.size();
					for (std::size_t Group = 0; Group < Groups.size(); ++Group)
					{
						if (Groups[Group]->Matrix.M == Quad.Matrix.M && Groups[Group]->Matrix.T == Quad.Matrix.T)
						{
							Step.Group = Group;
							break;
						}
					}
					if (Step.Group == Groups.size())
					{
						Groups.push_back(&Quad);
					}
					const float Raw[4][2] = {{static_cast<float>(Quad.Corners[0][0]), static_cast<float>(Quad.Corners[0][1])},
						{static_cast<float>(Quad.Corners[1][0]), static_cast<float>(Quad.Corners[1][1])},
						{static_cast<float>(Quad.Corners[2][0]), static_cast<float>(Quad.Corners[2][1])},
						{static_cast<float>(Quad.Corners[3][0]), static_cast<float>(Quad.Corners[3][1])}};
					if (Raw[1][1] != Raw[0][1] || Raw[2][0] != Raw[0][0])
					{
						continue;	// turned
					}
					const float Wide = static_cast<float>(std::max(1, std::abs(Quad.U1 - Quad.U0)));
					Step.Unit = std::abs(Raw[1][0] - Raw[0][0]) / Wide;
					if (Step.Unit <= 0.0f)
					{
						continue;
					}
					const float MinX = std::min(Raw[0][0], Raw[1][0]), MaxX = std::max(Raw[0][0], Raw[1][0]);
					const float MinY = std::min(Raw[0][1], Raw[2][1]), MaxY = std::max(Raw[0][1], Raw[2][1]);
					const int X0 = static_cast<int>(std::nearbyint(MinX / Step.Unit)), Y0 = static_cast<int>(std::nearbyint(MinY / Step.Unit));
					const int X1 = static_cast<int>(std::nearbyint(MaxX / Step.Unit)), Y1 = static_cast<int>(std::nearbyint(MaxY / Step.Unit));
					if (X1 - X0 != Part.X1 - Part.X0 || Y1 - Y0 != Part.Y1 - Part.Y0)
					{
						continue;
					}
					Step.bFits = true;
					Step.X = X0 - Part.X0;
					Step.Y = Y0 - Part.Y0;
					Step.Mirror = X0 + Part.X1;
				}
				float MostArea = 0.0f, StepUnit = 0.0f;
				int StepX = 0, StepY = 0;
				bool bStepMirrored = false;
				std::size_t StepGroup = 0;
				for (const FStep& Step : Steps)
				{
					if (!Step.bFits)
					{
						continue;
					}
					float PlainArea = 0.0f, MirroredArea = 0.0f;
					for (const FStep& Other : Steps)
					{
						if (Other.bFits && Other.Group == Step.Group && Other.Y == Step.Y && std::abs(Other.Unit - Step.Unit) <= Step.Unit * 0.02f)
						{
							PlainArea += Other.X == Step.X ? Other.Area : 0.0f;
							MirroredArea += Other.Mirror == Step.Mirror ? Other.Area : 0.0f;
						}
					}
					if (PlainArea > MostArea)
					{
						MostArea = PlainArea, StepX = Step.X, StepY = Step.Y, bStepMirrored = false, StepGroup = Step.Group, StepUnit = Step.Unit;
					}
					if (MirroredArea > MostArea)
					{
						MostArea = MirroredArea, StepX = Step.Mirror, StepY = Step.Y, bStepMirrored = true, StepGroup = Step.Group, StepUnit = Step.Unit;
					}
				}
				if (MostlyShare > 0.0f && AllArea > 0.0f && MostArea >= AllArea * MostlyShare)
				{
					FWholeFrame Moved = Whole;
					Moved.X0 = !bStepMirrored ? Whole.X0 + StepX : StepX - Whole.X1;
					Moved.X1 = !bStepMirrored ? Whole.X1 + StepX : StepX - Whole.X0;
					Moved.Y0 = Whole.Y0 + StepY;
					Moved.Y1 = Whole.Y1 + StepY;
					Moved.bMirror = bStepMirrored;
					if (Dumping2D())
					{
						char Note[256];
						std::snprintf(Note, sizeof(Note), " [most parts by one step in their own matrix: %s x %d y %d, share %.2f, group %zu of %zu; the frame %d %d %d %d -> %d %d %d %d; unit %g; parts:",
							bStepMirrored ? "mirrored" : "plain", StepX, StepY, static_cast<double>(MostArea / AllArea), StepGroup, Groups.size(), Whole.X0, Whole.Y0, Whole.X1, Whole.Y1,
							Moved.X0, Moved.Y0, Moved.X1, Moved.Y1, static_cast<double>(StepUnit));
						std::string Text = Note;
						for (std::size_t Number = 0; Number < Steps.size(); ++Number)
						{
							const FPartsFrame::FPart& Part = Best->Parts[BestMatch[Number]];
							std::snprintf(Note, sizeof(Note), " %dx%d %s group %zu x %d mirror %d y %d;", Part.X1 - Part.X0, Part.Y1 - Part.Y0,
								Steps[Number].bFits ? "fits" : "off", Steps[Number].Group, Steps[Number].X, Steps[Number].Mirror, Steps[Number].Y);
							Text += Note;
						}
						BattlePartsNote[Drawer] = Text + "]";
					}
					BattleMovedFrames.push_back(std::move(Moved));	// reserved for every drawer: its place stays
					BattleWholeFrame[Drawer] = &BattleMovedFrames.back();
					BattleWholeFrameUnit[Drawer] = StepUnit;
					BattleWholeFrameAnchor[Drawer] = Groups[StepGroup];
					return true;
				}
			}
			// Each part from its rectangle of the picture. The texels as they lie in VRAM, flipped by Each.Flip, are the hash's;
			// the frame's facing texels flipped by Part.Flip are too: the facing ones are VRAM's flipped by both.
			const float Wide = static_cast<float>(Whole.X1 - Whole.X0), High = static_cast<float>(Whole.Y1 - Whole.Y0);
			for (std::size_t Number = 0; Number < Shown.size(); ++Number)
			{
				const FShown& Each = Shown[Number];
				const FPartsFrame::FPart& Part = Best->Parts[BestMatch[Number]];
				const FSpriteQuad& Quad = *Parts[Each.Part];
				const std::size_t At = Numbers[Each.Part];
				if (At >= BattlePartUv.size())
				{
					continue;
				}
				const int Flip = Each.Flip ^ Part.Flip;
				const int FirstU = std::min<int>(Quad.U0, Quad.U1), FirstV = std::min<int>(Quad.V0, Quad.V1);
				for (std::size_t Corner = 0; Corner < 4; ++Corner)
				{
					const bool bFarU = ((Corner & 1) != 0 ? Quad.U1 : Quad.U0) != FirstU, bFarV = ((Corner & 2) != 0 ? Quad.V1 : Quad.V0) != FirstV;
					const bool bRight = bFarU != ((Flip & 1) != 0), bLow = bFarV != ((Flip & 2) != 0);
					BattlePartUv[At][Corner * 2] = (static_cast<float>(bRight ? Part.X1 : Part.X0) - static_cast<float>(Whole.X0)) / Wide;
					BattlePartUv[At][Corner * 2 + 1] = (static_cast<float>(bLow ? Part.Y1 : Part.Y0) - static_cast<float>(Whole.Y0)) / High;
				}
				BattlePartHas[At] = 1;
			}
			BattlePartsFrame[Drawer] = Best;
			return true;
		}

		/** How each drawer found by its parts was placed, for the report (F6). */
		std::unordered_map<std::size_t, std::string> BattlePartsNote;

		/** A part of a drawer found by its parts (FindBattlePartsFrame) drawn from the frame's picture, at the part's own corners. */
		void AddBattlePartOfFrame(FCollector& Into, const FSpriteQuad& Quad, const std::array<std::array<float, 3>, 4>& Places, std::size_t Drawer, std::size_t Number)
		{
			const FWholeFrame& Picture = BattlePartsFrame[Drawer]->Whole;
			const std::array<float, 8>& Uv = BattlePartUv[Number];
			std::array<FCorner, 4> Out{};
			float MinU = 1.0f, MinV = 1.0f, MaxU = 0.0f, MaxV = 0.0f;
			for (std::size_t Corner = 0; Corner < 4; ++Corner)
			{
				Out[Corner].Pos = Places[Corner];
				Out[Corner].Color = {static_cast<uint8_t>(Quad.ColorCode), static_cast<uint8_t>(Quad.ColorCode >> 8), static_cast<uint8_t>(Quad.ColorCode >> 16)};
				Out[Corner].U = Uv[Corner * 2];
				Out[Corner].V = Uv[Corner * 2 + 1];
				MinU = std::min(MinU, Out[Corner].U);
				MaxU = std::max(MaxU, Out[Corner].U);
				MinV = std::min(MinV, Out[Corner].V);
				MaxV = std::max(MaxV, Out[Corner].V);
			}
			FLook Look;
			SetPage(Look, FTexturePage::FromPortAttribute(Quad.TexturePage), FClutPosition::FromPortAttribute(Quad.Clut));
			Look.Flags = ((Quad.ColorCode >> 24 & 1) != 0 ? FlagRaw : 0.0f) + (BattleWholeFrameBlend[Drawer] != EBlend::Opaque ? FlagSemi : 0.0f);
			Look.Order = CurrentOrder;
			Look.Clamp = {MinU, MinV, MaxU, MaxV};
			static const std::array<float, 3> Facing{0.0f, 0.5f, 0.866f};
			PushPrimitive(Into.Get(BattleWholeFrameBlend[Drawer], Picture.Picture), Out, 4, Look, &Facing);
			if (BattleWholeFrameDrawn[Drawer] == 0)
			{
				BattleWholeFrameDrawn[Drawer] = 1;
				++WholeFramesDrawn;
			}
			if (Dumping2D())
			{
				Dump("whole frame battle drawer %zu: part %zu of %s, picture %g,%g-%g,%g\n", Drawer, Number, Picture.Picture.c_str(), MinU, MinV, MaxU, MaxV);
			}
		}

		/** Each sprite drawer's whole frame for this battle frame (FindWholeFrame; AddBattleQuad draws it). */
		void FindBattleWholeFrames(const FBattleShowFrame& Frame, const FVram& Vram)
		{
			BattleWholeFrame.assign(Frame.Drawers.size(), nullptr);
			BattleWholeFrameUnit.assign(Frame.Drawers.size(), 0.0f);
			BattleWholeFrameAnchor.assign(Frame.Drawers.size(), nullptr);
			BattlePosedPlace.assign(Frame.Drawers.size(), FPosedPlace{});
			BattlePartsNote.clear();
			BattleWholeFrameDrawn.assign(Frame.Drawers.size(), 0);
			BattleWholeFrameBlend.assign(Frame.Drawers.size(), EBlend::Opaque);
			BattleMovedFrames.clear();
			BattleMovedFrames.reserve(Frame.Drawers.size());
			BattlePartsFrame.assign(Frame.Drawers.size(), nullptr);
			BattlePartUv.assign(Frame.Quads.size(), std::array<float, 8>{});
			BattlePartHas.assign(Frame.Quads.size(), 0);
			if (WholeFrames.Frames.empty() || !Options.bHd || !Options.bHdSprites)
			{
				return;
			}
			// The recorder's parts of a drawer (RecordFrames): a sprite drawer's quads with a cell. A drawer whose parts are
			// all half-transparent in one blend (a dash's afterimages, 13.12.2026: Fei's trail showed the old pack's pieces)
			// is drawn whole in that blend; one with opaque and half-transparent parts mixed (a fade, a flash) stays in pieces.
			std::vector<std::vector<const FSpriteQuad*>> Parts(Frame.Drawers.size());
			std::vector<std::vector<std::size_t>> PartNumbers(Frame.Drawers.size());
			std::vector<char> ByParts(Frame.Drawers.size(), 0);
			std::vector<int> Semi(Frame.Drawers.size(), 0), Opaque(Frame.Drawers.size(), 0), PageBlend(Frame.Drawers.size(), -1);
			std::vector<char> OneBlend(Frame.Drawers.size(), 1);
			for (const FBattleShowQuad& Entry : Frame.Quads)
			{
				const FSpriteQuad& Quad = Entry.Quad;
				const bool bPart = WithoutTask8() || Quad.CellV0 != 0 || Quad.CellV1 != 0;
				if (Entry.Drawer < Frame.Drawers.size() && Frame.Drawers[Entry.Drawer].Kind == EBattleShowDrawer::Sprite && bPart)
				{
					Parts[Entry.Drawer].push_back(&Quad);
					PartNumbers[Entry.Drawer].push_back(static_cast<std::size_t>(&Entry - Frame.Quads.data()));
					if ((Quad.ColorCode >> 25 & 1) != 0)
					{
						++Semi[Entry.Drawer];
						const int Blend = static_cast<int>(FTexturePage::FromPortAttribute(Quad.TexturePage).Blend);
						OneBlend[Entry.Drawer] = OneBlend[Entry.Drawer] && (PageBlend[Entry.Drawer] < 0 || PageBlend[Entry.Drawer] == Blend);
						PageBlend[Entry.Drawer] = Blend;
					}
					else
					{
						++Opaque[Entry.Drawer];
					}
				}
			}
			std::vector<char> Plain(Frame.Drawers.size(), 0);
			for (std::size_t Drawer = 0; Drawer < Parts.size(); ++Drawer)
			{
				Plain[Drawer] = Semi[Drawer] == 0 || (Opaque[Drawer] == 0 && OneBlend[Drawer]);
				if (!Parts[Drawer].empty() && Plain[Drawer])
				{
					uint64 Signature = 0;
					bool bFound = false;
					BattleWholeFrame[Drawer] = FindWholeFrame(Vram, Parts[Drawer], BattleWholeFrameUnit[Drawer], [&] { return "battle drawer " + std::to_string(Drawer); },
						&Signature, &bFound);
					if (BattleWholeFrame[Drawer] != nullptr)
					{
						// The frame's rectangle is in the FIRST LISTED part's space (SpriteOwnCorners, the recorder), so the picture
						// goes through that part's matrix, not through the first drawn part's (14.12.2026: sword Citan's frames
						// with the katana or the body in a matrix of its own came out turned the other way and off their place).
						BattleWholeFrameAnchor[Drawer] = Parts[Drawer].front();
					}
					if (!bFound && !WholeFrames.ByParts.empty())
					{
						// No frame of this signature: the game moved the sprite or turned its parts (13.12.2026). By its parts alone.
						ByParts[Drawer] = FindBattlePartsFrame(Vram, Drawer, Parts[Drawer], PartNumbers[Drawer], Signature) ? 1 : 0;
						// XENO_PARTS_LOG=1 (14.12.2026): each such signature once, and how it is drawn - to list the frames that
						// come out in pieces over a whole run, not only on the frames a report was taken.
						static const bool bPartsLog = std::getenv("XENO_PARTS_LOG") != nullptr;
						static std::unordered_set<uint64> PartsLogged;
						const bool bLoading = ByParts[Drawer] != 0 && BattlePartsFrame[Drawer] == nullptr && BattleWholeFrame[Drawer] == nullptr;
						if (bPartsLog && Signature != 0 && !bLoading && PartsLogged.insert(Signature).second)
						{
							std::fprintf(stderr, "parts-frame %016llx %s %s\n", static_cast<unsigned long long>(Signature),
								BattlePartsFrame[Drawer] != nullptr ? "pieces" : ByParts[Drawer] != 0 ? "moved" : "none",
								BattlePartsFrame[Drawer] != nullptr ? BattlePartsFrame[Drawer]->Whole.Picture.c_str()
								: BattleWholeFrame[Drawer] != nullptr ? BattleWholeFrame[Drawer]->Picture.c_str() : "-");
						}
					}
					if (Semi[Drawer] != 0)
					{
						BattleWholeFrameBlend[Drawer] = BlendOf(FTexturePage::FromPortAttribute(Parts[Drawer].front()->TexturePage).Blend);
					}
				}
				if (Dumping2D() && !Parts[Drawer].empty())
				{
					// The report (F6): why a sprite drawer is or is not drawn whole (13.12.2026).
					float Unit = 0.0f;
					const uint64 Signature = WholeFrameSignature(Vram, Parts[Drawer], Unit);
					const auto Found = Signature != 0 ? WholeFrames.Frames.find(Signature) : WholeFrames.Frames.end();
					const char* Why = !Plain[Drawer] ? "opaque and half-transparent parts mixed: in pieces"
						: BattlePartsFrame[Drawer] != nullptr ? "found by its parts, turned or apart: each part from the frame's picture"
						: ByParts[Drawer] != 0 && BattleWholeFrame[Drawer] != nullptr ? "found by its parts, moved whole: drawn"
						: ByParts[Drawer] != 0 ? "found by its parts, its picture loading: in pieces"
						: Signature == 0 ? "no signature (parts of other matrices or units): in pieces"
						: Found == WholeFrames.Frames.end() ? "not found: in pieces"
						: BattleWholeFrame[Drawer] != nullptr ? "drawn" : "its picture loading: in pieces";
					const std::string Shown = BattlePartsFrame[Drawer] != nullptr ? BattlePartsFrame[Drawer]->Whole.Picture
						: BattleWholeFrame[Drawer] != nullptr ? BattleWholeFrame[Drawer]->Picture
						: Found != WholeFrames.Frames.end() ? Found->second.Picture : std::string();
					const auto Note = BattlePartsNote.find(Drawer);
					Dump("whole frame lookup battle drawer %zu: %zu parts%s, signature %016llx, %s%s%s%s\n", Drawer, Parts[Drawer].size(),
						Semi[Drawer] != 0 && Opaque[Drawer] == 0 ? " (all half-transparent)" : "", static_cast<unsigned long long>(Signature), Why, Shown.empty() ? "" : " ",
						Shown.c_str(), ByParts[Drawer] != 0 && Note != BattlePartsNote.end() ? Note->second.c_str() : "");
				}
			}
		}

		/** A drawer's whole frame (FindBattleWholeFrames) drawn at its first part, in the frame's drawing order there. */
		void AddBattleWholeFrame(FCollector& Into, const FSpriteQuad& FirstDrawn, std::size_t Drawer)
		{
			// A frame found by its parts (FindBattlePartsFrame): through the matrix of the parts its place was taken from.
			const FSpriteQuad& First = Drawer < BattleWholeFrameAnchor.size() && BattleWholeFrameAnchor[Drawer] != nullptr ? *BattleWholeFrameAnchor[Drawer] : FirstDrawn;
			const FWholeFrame& Picture = *BattleWholeFrame[Drawer];
			const float Unit = BattleWholeFrameUnit[Drawer];
			const float Z = static_cast<float>(First.Corners[0][2]);
			std::array<std::array<float, 3>, 4> View{};
			for (std::size_t Corner = 0; Corner < 4; ++Corner)
			{
				const float X = static_cast<float>((Corner & 1) != 0 ? Picture.X1 : Picture.X0) * Unit;
				const float Y = static_cast<float>((Corner & 2) != 0 ? Picture.Y1 : Picture.Y0) * Unit;
				for (std::size_t Row = 0; Row < 3; ++Row)
				{
					View[Corner][Row] = (static_cast<float>(First.Matrix.M[Row][0]) * X + static_cast<float>(First.Matrix.M[Row][1]) * Y
						+ static_cast<float>(First.Matrix.M[Row][2]) * Z) / static_cast<float>(FGteMatrix::One) + static_cast<float>(First.Matrix.T[Row]);
				}
			}
			if (Drawer < BattlePosedPlace.size() && BattlePosedPlace[Drawer].bLaid)
			{
				const auto& Rows = BattlePosedPlace[Drawer].Rows;
				for (std::size_t Corner = 0; Corner < 4; ++Corner)
				{
					const float X = static_cast<float>((Corner & 1) != 0 ? Picture.X1 : Picture.X0), Y = static_cast<float>((Corner & 2) != 0 ? Picture.Y1 : Picture.Y0);
					for (std::size_t Row = 0; Row < 3; ++Row)
					{
						View[Corner][Row] = Rows[Row][0] * X + Rows[Row][1] * Y + Rows[Row][2];
					}
				}
			}
			if (!InFront(View, 4))
			{
				return;
			}
			NextOrder();
			std::array<FCorner, 4> Quad{};
			for (std::size_t Corner = 0; Corner < 4; ++Corner)
			{
				Quad[Corner].Pos = BattlePlace(View[Corner]);
				Quad[Corner].Color = {static_cast<uint8_t>(First.ColorCode), static_cast<uint8_t>(First.ColorCode >> 8), static_cast<uint8_t>(First.ColorCode >> 16)};
				Quad[Corner].U = ((Corner & 1) != 0) != Picture.bMirror ? 1.0f : 0.0f;
				Quad[Corner].V = (Corner & 2) != 0 ? 1.0f : 0.0f;
			}
			FLook Look;
			SetPage(Look, FTexturePage::FromPortAttribute(First.TexturePage), FClutPosition::FromPortAttribute(First.Clut));
			Look.Flags = ((First.ColorCode >> 24 & 1) != 0 ? FlagRaw : 0.0f) + (BattleWholeFrameBlend[Drawer] != EBlend::Opaque ? FlagSemi : 0.0f);
			Look.Order = CurrentOrder;
			Look.Clamp = {0.0f, 0.0f, 1.0f, 1.0f};
			static const std::array<float, 3> Facing{0.0f, 0.5f, 0.866f};
			PushPrimitive(Into.Get(BattleWholeFrameBlend[Drawer], Picture.Picture), Quad, 4, Look, &Facing);
			++WholeFramesDrawn;
			if (Dumping2D())
			{
				// its rectangle in sprite pixels and where its corners 0 and 3 stand in view space (14.12.2026: to tell where the
				// game lays Billy's gun, a sprite of its own, against his body's frame)
				Dump("whole frame battle drawer %zu: %s%s; rect %d %d %d %d; view %g %g %g -> %g %g %g\n", Drawer, Picture.Picture.c_str(), Picture.bMirror ? " mirrored" : "",
					Picture.X0, Picture.Y0, Picture.X1, Picture.Y1, static_cast<double>(View[0][0]), static_cast<double>(View[0][1]), static_cast<double>(View[0][2]),
					static_cast<double>(View[3][0]), static_cast<double>(View[3][1]), static_cast<double>(View[3][2]));
			}
		}

		void WarmBattleSpriteHits(const FBattleShowFrame& Frame, const FVram& Vram)
		{
			if (!Options.bHd || !Options.bHdSprites || Pack.empty())
			{
				return;
			}
			for (const FBattleShowQuad& Entry : Frame.Quads)
			{
				const FSpriteQuad& Quad = Entry.Quad;
				const bool bShadow = Entry.Drawer < Frame.Drawers.size() && Frame.Drawers[Entry.Drawer].Kind == EBattleShowDrawer::Shadow;
				const bool bPart = WithoutTask8() || Quad.CellV0 != 0 || Quad.CellV1 != 0;
				if (bShadow || !bPart)
				{
					continue;
				}
				// PushViewQuadAt's texels of a sprite's part (the last one ends it), then PushTextured's region.
				std::array<std::array<int16, 2>, 4> Texels{{{Quad.U0, Quad.V0}, {Quad.U1, Quad.V0}, {Quad.U0, Quad.V1}, {Quad.U1, Quad.V1}}};
				const int Columns = Texels[1][0] - Texels[0][0], Rows = Texels[2][1] - Texels[0][1];
				const int16 LastU = std::max(Texels[0][0], Texels[1][0]), LastV = std::max(Texels[0][1], Texels[2][1]);
				int MinU = 255, MinV = 255, MaxU = 0, MaxV = 0;
				for (auto& Texel : Texels)
				{
					Texel[0] = static_cast<int16>(Texel[0] == LastU && Columns != 0 ? Texel[0] - 1 : Texel[0]);
					Texel[1] = static_cast<int16>(Texel[1] == LastV && Rows != 0 ? Texel[1] - 1 : Texel[1]);
					MinU = std::min<int>(MinU, Texel[0]);
					MinV = std::min<int>(MinV, Texel[1]);
					MaxU = std::max<int>(MaxU, Texel[0]);
					MaxV = std::max<int>(MaxV, Texel[1]);
				}
				if (MinU < 0 || MinV < 0 || MinU >= 256 || MinV >= 256)
				{
					continue;
				}
				const FTexturePage Page = FTexturePage::FromPortAttribute(Quad.TexturePage);
				const FClutPosition Clut = FClutPosition::FromPortAttribute(Quad.Clut);
				Cached(FrameHits, Vram, Page, Clut, MinU, MinV, MaxU - MinU + 1, MaxV - MinV + 1, true);
			}
		}

		void EndBattleDrawing()
		{
			(bBattleToScreen ? ScreenBehind : WorldBehind) = {BattleWhole, BattleClipped, BattleBehind};
			bBattleDrawing = false;
			bBattleToScreen = false;
			CurrentOrder = 0.0f;
		}

		/** A point of the frame's view space where it is drawn: Godot's view space, or the 2D layer's pixels. */
		std::array<float, 3> BattlePlace(const std::array<float, 3>& View) const
		{
			const float X = View[0] * BattleColumnScale + BattleAcross * View[2], Y = View[1] + BattleLower * View[2];
			if (bBattleToScreen)
			{
				return {160.0f + X * BattleDistance / View[2], 112.0f + Y * BattleDistance / View[2], 0.0f};
			}
			return ToGodot({X, Y, View[2]});
		}

		/** The next place in the drawing order: later ones cover earlier ones (from 0.02 up, a step each, at most 0.98). */
		void NextOrder()
		{
			CurrentOrder = bBattleToScreen ? 0.0f : std::min(0.98f, 0.02f + 1e-5f * static_cast<float>(++OrderCount));
		}

		/**
		 * Whether a polygon is drawn: in the scene, unless every corner is behind the eye (the GPU clips the rest at the
		 * eye's plane); on the 2D layer, which has no clipping, only with every corner in front of it.
		 */
		bool InFront(const std::array<std::array<float, 3>, 4>& View, int Count)
		{
			int Behind = 0;
			for (int Corner = 0; Corner < Count; ++Corner)
			{
				Behind += View[static_cast<std::size_t>(Corner)][2] < NearestDepth ? 1 : 0;
			}
			const bool bDrawn = bBattleToScreen ? Behind == 0 : Behind < Count;
			++(bDrawn ? (Behind > 0 ? BattleClipped : BattleWhole) : BattleBehind);
			return bDrawn;
		}
		/** The battle's polygons since BeginBattleDrawing: wholly in front of the eye, partly (clipped by the GPU), not drawn. */
		int BattleWhole = 0, BattleClipped = 0, BattleBehind = 0;
		/** The same for the last BuildWorld and the last BuildScreen. */
		std::array<int, 3> WorldBehind{}, ScreenBehind{};

		static std::array<uint8_t, 3> Rgb(uint32 Color)
		{
			return {static_cast<uint8_t>(Color), static_cast<uint8_t>(Color >> 8), static_cast<uint8_t>(Color >> 16)};
		}

		/** An untextured polygon (flat or a colour a corner), semi-transparent in Mode or opaque. */
		void PushBattleFlat(FCollector& Into, const std::array<std::array<float, 3>, 4>& View, int Count, const std::array<uint32, 4>& Colors, bool bSemi,
			EBlendMode Mode)
		{
			if (!InFront(View, Count))
			{
				return;
			}
			NextOrder();
			FLook Look;
			Look.Flags = bSemi ? FlagSemi : 0.0f;
			Look.Order = CurrentOrder;
			std::array<FCorner, 4> Corners{};
			for (int Corner = 0; Corner < Count; ++Corner)
			{
				const std::size_t At = static_cast<std::size_t>(Corner);
				Corners[At].Pos = BattlePlace(View[At]);
				Corners[At].Color = Rgb(Colors[At]);
			}
			PushPrimitive(Into.Get(bSemi ? BlendOf(Mode) : EBlend::Opaque, {}), Corners, Count, Look);
			if (Dumping2D())
			{
				// Untextured: where on the original's screen (320 x 224) each corner lies, its colour, its place in the order.
				Dump("flat %s semi %d mode %d order %d colour %06x corners", bBattleToScreen ? "screen" : "scene", bSemi ? 1 : 0, static_cast<int>(Mode), OrderCount,
					Colors[0]);
				for (int Corner = 0; Corner < Count; ++Corner)
				{
					Dump(" (%.1f,%.1f z %.0f)", BattleScreenX(View[static_cast<std::size_t>(Corner)]), BattleScreenY(View[static_cast<std::size_t>(Corner)]),
						View[static_cast<std::size_t>(Corner)][2]);
				}
				Dump("\n");
			}
		}

		/** Where a point of the battle's view lies on the original's screen (320 x 224): for the dumps. */
		float BattleScreenX(const std::array<float, 3>& View) const
		{
			return 160.0f + (View[0] * BattleColumnScale + BattleAcross * View[2]) * BattleDistance / View[2];
		}
		float BattleScreenY(const std::array<float, 3>& View) const
		{
			return 112.0f + (View[1] + BattleLower * View[2]) * BattleDistance / View[2];
		}

		/**
		 * A textured polygon through the pack's lookup (PushTextured): its texels end at the last one (bOnePast false; a
		 * region one texel narrower is tried too) or one before the far edge (bOnePast). Pages in the port's rows from VRAM.
		 */
		void PushBattleTextured(FCollector& Into, const FVram& Vram, const std::array<std::array<float, 3>, 4>& View, int Count,
			const std::array<std::array<float, 2>, 4>& Texels, const std::array<uint32, 4>& Colors, const FTexturePage& Page, const FClutPosition& Clut,
			bool bRaw, bool bSemi, bool bOnePast)
		{
			if (!InFront(View, Count))
			{
				return;
			}
			NextOrder();
			FLook Look;
			SetPage(Look, Page, Clut);
			Look.Flags = (bRaw ? FlagRaw : 0.0f) + (bSemi ? FlagSemi : 0.0f);
			Look.Order = CurrentOrder;
			float MinU = 1e9f, MinV = 1e9f, MaxU = -1e9f, MaxV = -1e9f;
			std::array<FCorner, 4> Corners{};
			for (int Corner = 0; Corner < Count; ++Corner)
			{
				const std::size_t At = static_cast<std::size_t>(Corner);
				Corners[At].Pos = BattlePlace(View[At]);
				Corners[At].Color = Rgb(Colors[At]);
				Corners[At].U = Texels[At][0];
				Corners[At].V = Texels[At][1];
				MinU = std::min(MinU, Texels[At][0]);
				MinV = std::min(MinV, Texels[At][1]);
				MaxU = std::max(MaxU, Texels[At][0]);
				MaxV = std::max(MaxV, Texels[At][1]);
			}
			const float Past = bOnePast ? 1.0f : 0.0f;
			Look.Clamp = {MinU, MinV, std::max(MinU, MaxU - Past), std::max(MinV, MaxV - Past)};
			const EBlend Blend = bSemi ? BlendOf(Page.Blend) : EBlend::Opaque;
			if (Page.Y >= FVram::Height)
			{
				++FromVram;
				PushPrimitive(Into.Get(Blend, {}), Corners, Count, Look);
				return;
			}
			PushTextured(Into, FrameHits, Vram, Blend, Corners, Count, Look, Page, Clut, bOnePast, false, nullptr, ETally::None, !bOnePast);
		}

		/** A quad the GTE projects: a sprite's piece (with the pack's lookup), a number's glyph, or a sprite's shadow (BattleFrameDraw.cpp AddQuad). */
		void AddBattleQuad(FCollector& Into, const FBattleShowFrame& Frame, const FVram& Vram, const FBattleShowQuad& Entry)
		{
			const FSpriteQuad& Quad = Entry.Quad;
			const bool bShadow = Entry.Drawer < Frame.Drawers.size() && Frame.Drawers[Entry.Drawer].Kind == EBattleShowDrawer::Shadow;
			std::array<std::array<float, 3>, 4> View{};
			for (std::size_t Corner = 0; Corner < 4; ++Corner)
			{
				View[Corner] = Quad.ViewCorner(Corner);
			}
			if (!InFront(View, 4))
			{
				return;
			}
			if (bShadow)
			{
				// Once projected, the GPU's first two corners of a shadow take their average height on the screen, and the last two theirs.
				for (const std::array<std::size_t, 2>& Edge : {std::array<std::size_t, 2>{0, 1}, std::array<std::size_t, 2>{2, 3}})
				{
					std::array<float, 3>& A = View[Edge[0]];
					std::array<float, 3>& B = View[Edge[1]];
					const float Screen = (A[1] * BattleDistance / A[2] + B[1] * BattleDistance / B[2]) / 2.0f;
					A[1] = Screen * A[2] / BattleDistance;
					B[1] = Screen * B[2] / BattleDistance;
				}
			}
			NextOrder();
			std::array<std::array<float, 3>, 4> Places{};
			for (std::size_t Corner = 0; Corner < 4; ++Corner)
			{
				Places[Corner] = BattlePlace(View[Corner]);
			}
			const std::array<std::array<int16, 2>, 4> Texels{{{Quad.U0, Quad.V0}, {Quad.U1, Quad.V0}, {Quad.U0, Quad.V1}, {Quad.U1, Quad.V1}}};
			DumpPath = "from VRAM (shadow)";
			// Only a sprite's part ends its texels at its last one (the w - 1 rule of PushViewQuad): the kernel's packet of a
			// part does. The HUD sheet's glyphs (the damage numbers, the total and its caption, FBattleShow::AddGlyphs) map
			// their texels edge to edge as their packets hold them, the last texel one before the far edge (Weltall's
			// BattleFrameDraw.cpp AddQuad gives every quad that). A quad that is no part's has no cell (FSpriteQuad::CellV0/V1 0).
			const bool bPart = WithoutTask8() || Quad.CellV0 != 0 || Quad.CellV1 != 0;
			BattleGlyphs += !bPart && !bShadow ? 1 : 0;
			// A drawer drawn as its whole frame (FindBattleWholeFrames): the picture at its first part, the parts not.
			if (!bShadow && bPart && Entry.Drawer < BattleWholeFrame.size() && BattleWholeFrame[Entry.Drawer] != nullptr)
			{
				if (BattleWholeFrameDrawn[Entry.Drawer] == 0)
				{
					BattleWholeFrameDrawn[Entry.Drawer] = 1;
					AddBattleWholeFrame(Into, Quad, Entry.Drawer);
				}
				return;
			}
			// A drawer found by its parts, its parts turned or apart (FindBattlePartsFrame): this part from the frame's picture.
			if (const std::size_t Number = static_cast<std::size_t>(&Entry - Frame.Quads.data());
				!bShadow && bPart && Number < BattlePartHas.size() && BattlePartHas[Number] != 0 && Entry.Drawer < BattlePartsFrame.size()
				&& BattlePartsFrame[Entry.Drawer] != nullptr)
			{
				AddBattlePartOfFrame(Into, Quad, Places, Entry.Drawer, Number);
				return;
			}
			if (Report != nullptr)
			{
				Report->Who = "battle quad, drawer " + std::to_string(Entry.Drawer) + " of kind "
					+ std::to_string(Entry.Drawer < Frame.Drawers.size() ? static_cast<int>(Frame.Drawers[Entry.Drawer].Kind) : -1) + (bPart ? "" : " (a glyph)");
			}
			// A sprite's parts may lie in VRAM's port rows (Id's battle sprite). A shadow is the sprite's own pieces flattened
			// and coloured black by the game, a few lines of the screen high: drawn as it is, its edge is in steps. Here its
			// outline is the HD picture's and it is drawn soft (FlagSoftShadow). XENO_BATTLE_SHADOW_VRAM=1: from VRAM, opaque,
			// as before, for comparisons.
			static const bool bShadowFromVram = std::getenv("XENO_BATTLE_SHADOW_VRAM") != nullptr;
			const bool bSoftShadow = bShadow && !bShadowFromVram;
			PushViewQuadAt(Into, Vram, Places, Texels, Quad.TexturePage, Quad.Clut, true, Quad.ColorCode & 0xFFFFFF, (Quad.ColorCode >> 24 & 1) != 0,
				(Quad.ColorCode >> 25 & 1) != 0, (!bShadow || bSoftShadow) && bPart, !bShadow || bSoftShadow, nullptr, bSoftShadow);
			if (Dumping2D())
			{
				const FTexturePage Page = FTexturePage::FromPortAttribute(Quad.TexturePage);
				const FClutPosition Clut = FClutPosition::FromPortAttribute(Quad.Clut);
				Dump("quad %s drawer %d kind %d code %08x page %d,%d depth %d pageblend %d clut %d,%d uv %d,%d-%d,%d cell v %d-%d corners",
					bBattleToScreen ? "screen" : "scene", Entry.Drawer, Entry.Drawer < Frame.Drawers.size() ? static_cast<int>(Frame.Drawers[Entry.Drawer].Kind) : -1,
					Quad.ColorCode, Page.X, Page.Y, static_cast<int>(Page.Depth), static_cast<int>(Page.Blend), Clut.X, Clut.Y, Quad.U0, Quad.V0, Quad.U1, Quad.V1,
					Quad.CellV0, Quad.CellV1);
				for (const auto& At : Places)
				{
					Dump(" (%g,%g,%g)", At[0], At[1], At[2]);
				}
				Dump(" -> %s\n", DumpPath.c_str());
			}
		}

		/** A target marker's triangle, a colour a corner (AddTriangle). */
		void AddBattleTriangle(FCollector& Into, const FBattleShowTriangle& Triangle)
		{
			std::array<std::array<float, 3>, 4> View{};
			std::array<uint32, 4> Colors{};
			for (std::size_t Corner = 0; Corner < 3; ++Corner)
			{
				View[Corner] = ViewPoint(Triangle.Matrix, Triangle.Corners[Corner]);
				Colors[Corner] = Triangle.ColorCodes[Corner] & 0xFFFFFF;
			}
			PushBattleFlat(Into, View, 3, Colors, (Triangle.ColorCodes[0] >> 24 & 2) != 0, EBlendMode::Average);
		}

		/** A spawned sprite's dot or square: flat on the screen about its place, at its place's depth (AddTile). */
		void AddBattleTile(FCollector& Into, const FBattleShowFrame& Frame, const FBattleShowTile& Tile)
		{
			const std::array<float, 3> Centre = ViewPoint(Frame.View, Tile.Place);
			if (Centre[2] < NearestDepth)
			{
				return;
			}
			const float Pixel = Centre[2] / BattleDistance;
			float Side = Pixel;
			if (!Tile.bDot)
			{
				const FGteVector Along{static_cast<int16>(Tile.Place[0] + Tile.Size), Tile.Place[1], Tile.Place[2]};
				const std::array<float, 3> Edge = ViewPoint(Frame.View, Along);
				if (Edge[2] > 0.0f)
				{
					Side = std::max(std::abs(Edge[0] / Edge[2] - Centre[0] / Centre[2]) * BattleDistance, 1.0f) * Pixel;
				}
			}
			const float Left = Centre[0] + Pixel / 2.0f - Side / 2.0f, Top = Centre[1] + Pixel / 2.0f - Side / 2.0f;
			std::array<std::array<float, 3>, 4> View{};
			for (std::size_t Corner = 0; Corner < 4; ++Corner)
			{
				View[Corner] = {Left + ((Corner & 1) != 0 ? Side : 0.0f), Top + ((Corner & 2) != 0 ? Side : 0.0f), Centre[2]};
			}
			const uint32 Color = Tile.ColorCode & 0xFFFFFF;
			PushBattleFlat(Into, View, 4, {Color, Color, Color, Color}, (Tile.ColorCode >> 25 & 1) != 0, static_cast<EBlendMode>(Tile.Blend & 3));
		}

		/** A spawned sprite's line, a pixel of the original's screen wide, each end at its depth (AddLine). */
		void AddBattleLine(FCollector& Into, const FBattleShowLine& Line)
		{
			const std::array<float, 3> From = ViewPoint(Line.Matrix, Line.Ends[0]), To = ViewPoint(Line.Matrix, Line.Ends[1]);
			if (From[2] < NearestDepth || To[2] < NearestDepth)
			{
				return;
			}
			const float D = BattleDistance;
			const float StartX = From[0] / From[2] * D + 0.5f, StartY = From[1] / From[2] * D + 0.5f;
			const float EndX = To[0] / To[2] * D + 0.5f, EndY = To[1] / To[2] * D + 0.5f;
			float AlongX = EndX - StartX, AlongY = EndY - StartY;
			const float Length = std::sqrt(AlongX * AlongX + AlongY * AlongY);
			if (Length < 1e-6f)
			{
				AlongX = 1.0f;
				AlongY = 0.0f;
			}
			else
			{
				AlongX /= Length;
				AlongY /= Length;
			}
			const float SideX = -AlongY * 0.5f, SideY = AlongX * 0.5f;
			const std::array<std::array<float, 2>, 4> Screen{{{StartX - AlongX * 0.5f - SideX, StartY - AlongY * 0.5f - SideY},
				{StartX - AlongX * 0.5f + SideX, StartY - AlongY * 0.5f + SideY}, {EndX + AlongX * 0.5f - SideX, EndY + AlongY * 0.5f - SideY},
				{EndX + AlongX * 0.5f + SideX, EndY + AlongY * 0.5f + SideY}}};
			const std::array<float, 4> Depths{From[2], From[2], To[2], To[2]};
			std::array<std::array<float, 3>, 4> View{};
			for (std::size_t Corner = 0; Corner < 4; ++Corner)
			{
				View[Corner] = {Screen[Corner][0] * Depths[Corner] / D, Screen[Corner][1] * Depths[Corner] / D, Depths[Corner]};
			}
			const uint32 Color = Line.ColorCode & 0xFFFFFF;
			PushBattleFlat(Into, View, 4, {Color, Color, Color, Color}, (Line.ColorCode >> 25 & 1) != 0,
				Line.Blend >= 0 ? static_cast<EBlendMode>(Line.Blend & 3) : EBlendMode::Average);
		}

		/** A quad placed on the screen (a span of a script's trail), each corner at its end's depth (AddScreenQuad). */
		void AddBattleScreenQuad(FCollector& Into, const FBattleShowFrame& Frame, const FVram& Vram, const FBattleShowScreenQuad& Quad)
		{
			if (Quad.Depths[0] <= 0 || Quad.Depths[1] <= 0)
			{
				return;
			}
			std::array<std::array<float, 3>, 4> View{};
			std::array<std::array<float, 2>, 4> Texels{};
			for (std::size_t Corner = 0; Corner < 4; ++Corner)
			{
				const float Depth = static_cast<float>(Quad.Depths[Corner >> 1]);
				View[Corner] = {static_cast<float>(Quad.Corners[Corner][0] - Frame.CentreX) * Depth / BattleDistance,
					static_cast<float>(Quad.Corners[Corner][1] - Frame.CentreY) * Depth / BattleDistance, Depth};
				Texels[Corner] = {static_cast<float>((Corner & 1) != 0 ? Quad.U1 : Quad.U0), static_cast<float>((Corner & 2) != 0 ? Quad.V1 : Quad.V0)};
			}
			const uint32 Color = Quad.ColorCode & 0xFFFFFF;
			PushBattleTextured(Into, Vram, View, 4, Texels, {Color, Color, Color, Color}, FTexturePage::FromPortAttribute(Quad.TexturePage),
				FClutPosition::FromPortAttribute(Quad.Clut), (Quad.ColorCode >> 24 & 1) != 0, (Quad.ColorCode >> 25 & 1) != 0, true);
		}

		/** A polygon of a model a sprite draws, about its model's own centre on the screen (AddModelPolygon). */
		void AddBattleModelPolygon(FCollector& Into, const FBattleShowFrame& Frame, const FVram& Vram, const FBattleShowModelPolygon& Polygon)
		{
			if (Polygon.Model >= Frame.Models.size())
			{
				return;
			}
			const FBattleShowModel& Model = Frame.Models[Polygon.Model];
			const float Across = static_cast<float>(Model.CentreX - Frame.CentreX) / BattleDistance;
			const float Lower = static_cast<float>(Model.CentreY - Frame.CentreY) / BattleDistance;
			const int Count = Polygon.CornerCount == 4 ? 4 : 3;
			std::array<std::array<float, 3>, 4> View{};
			std::array<std::array<float, 2>, 4> Texels{};
			std::array<uint32, 4> Colors{};
			for (std::size_t Corner = 0; Corner < static_cast<std::size_t>(Count); ++Corner)
			{
				const std::array<float, 3> Point = ViewPoint(Model.Matrix, Polygon.Corners[Corner]);
				View[Corner] = {Point[0] + Across * Point[2], Point[1] + Lower * Point[2], Point[2]};
				Texels[Corner] = {static_cast<float>(Polygon.Uvs[Corner].U), static_cast<float>(Polygon.Uvs[Corner].V)};
				Colors[Corner] = Polygon.ColorCodes[Polygon.bGouraud ? Corner : 0] & 0xFFFFFF;
			}
			const bool bSemi = (Polygon.ColorCodes[0] >> 25 & 1) != 0;
			if (Polygon.bTextured)
			{
				PushBattleTextured(Into, Vram, View, Count, Texels, Colors, FTexturePage::FromAttribute(Polygon.TexturePage),
					FClutPosition::FromAttribute(Polygon.Clut), (Polygon.ColorCodes[0] >> 24 & 1) != 0, bSemi, false);
			}
			else
			{
				PushBattleFlat(Into, View, Count, Colors, bSemi, Polygon.Blend >= 0 ? static_cast<EBlendMode>(Polygon.Blend & 3) : EBlendMode::Average);
			}
		}

		/**
		 * The pages of the battle's 3D objects, asked for once the objects are made and before any of them is shown (AskLater):
		 * a page first asked for as it is drawn shows the original's texels until it is built. The Black Moon Forest's boss is
		 * the case (F6 23.12.2026, Citan in the machine's hatch): its textures lie in VRAM from the battle's start, its 21 pages
		 * were asked for together in the frame that first shows it. Called after the frame's links, so what it draws is asked for
		 * first. At most BattlePagesAhead pages a scene: each is 1024 x 1024.
		 */
		void AskBattlePages(const FVram& Vram)
		{
			const FBattleGameProgram* Fight = Battle();
			if (!bLazy || Fight == nullptr || !Options.bHd || Pack.empty() || !Fight->Presentation().Show.HasStarted())
			{
				return;
			}
			const FBattleObjects& Objects = Fight->Presentation().Show.Objects;
			for (int32 Slot = 0; Slot < FBattleObjects::SlotCount; ++Slot)
			{
				const FBattleObject* Object = Objects.Object(Slot);
				if (Object == nullptr || Object->Packets == nullptr || BattlePacketsAsked[static_cast<std::size_t>(Slot)] == Object->Packets)
				{
					continue;
				}
				BattlePacketsAsked[static_cast<std::size_t>(Slot)] = Object->Packets;
				std::set<std::pair<uint16, uint16>> Views;
				for (const FGearBonePackets& Bone : *Object->Packets)
				{
					for (const FMdlTextureState& Texture : Bone.Textures)
					{
						Views.emplace(Texture.TexturePage, Texture.Clut);
					}
				}
				for (const auto& [PageAttribute, ClutAttribute] : Views)
				{
					const FTexturePage Page = FTexturePage::FromAttribute(PageAttribute);
					const uint32 View = PackTextureView(Page, FClutPosition::FromAttribute(ClutAttribute));
					const uint32 State = Page.Y < FVram::Height ? PageState(Vram, View) : 0u;
					if (State == 0 || BattlePagesAsked >= BattlePagesAhead)
					{
						continue;
					}
					char Key[32];
					std::snprintf(Key, sizeof(Key), "page:%08x-%08x", View, State);
					const std::size_t Before = Prefetch.size();
					AskLater(Key);
					BattlePagesAsked += Prefetch.size() > Before ? 1 : 0;
				}
			}
		}
		static constexpr int BattlePagesAhead = 32;
		int BattlePagesAsked = 0;
		/** The packets last asked for, by slot: an object made again has others. */
		std::array<std::shared_ptr<const std::vector<FGearBonePackets>>, FBattleObjects::SlotCount> BattlePacketsAsked{};

		/** A polygon of the stage's or a 3D object's (a gear's) part, a floor shadow, a cloth's triangle or a trail's quad (BattleObjectsDraw.cpp). */
		void AddBattleObject(FCollector& Into, const FBattleShowFrame& Frame, const FVram& Vram, const FBattleObjectLink& Link)
		{
			const FBattleObjectsFrame& Objects = *Frame.Objects;
			std::array<std::array<float, 3>, 4> View{};
			std::array<FMdlUv, 4> Uvs{};
			std::array<FMdlColor, 4> Colors{};
			int Count = 3;
			bool bGouraud = false;
			uint16 PageAttribute = 0, ClutAttribute = 0;
			bool bPortRows = false;
			uint8 Code = 0;
			bool bModel = false;
			// XENO_GROUND_DUMP (FGroundDump): the model polygon drawn, for its line.
			const FBattleDrawnPart* DumpPart = nullptr;
			const FMdlPrimitive* DumpPrimitive = nullptr;
			int DumpNumber = -1;
			switch (Link.Kind)
			{
			case EBattleObjectDraw::Polygon:
			{
				if (Link.Index >= Objects.Polygons.size())
				{
					return;
				}
				const FBattleDrawnPolygon& Drawn = Objects.Polygons[Link.Index];
				const FBattleDrawnPart& Part = Objects.Parts[Drawn.Part];
				const FMdlPrimitive& Primitive = Part.Part->Primitives[Drawn.Number];
				DumpPart = &Part;
				DumpPrimitive = &Primitive;
				DumpNumber = static_cast<int>(Drawn.Number);
				const FMdlPrimitiveTraits& Traits = Primitive.Traits();
				Count = Traits.Corners;
				for (std::size_t Corner = 0; Corner < Traits.Corners; ++Corner)
				{
					View[Corner] = ViewPoint(Part.Matrix, Part.Part->Vertices[Primitive.Vertices[Corner]]);
				}
				if (Primitive.Type == EMdlPrimitiveType::EnvironmentMappedTriangle)
				{
					std::copy(Drawn.Texels.begin(), Drawn.Texels.end(), Uvs.begin());
				}
				else
				{
					Uvs = Primitive.Uvs;
				}
				Colors = Drawn.Colors;
				bGouraud = Traits.bGouraud;
				if (!Traits.bTextured)
				{
					PageAttribute = 0xFFFF; // untextured
					if (Dumping2D())
					{
						Dump("untextured object slot %d bone %d primitive %d type %d gouraud %d relight %d corners %d colours %02x%02x%02x %02x%02x%02x\n", Part.Slot, Part.Bone,
							Drawn.Number, static_cast<int>(Primitive.Type), Traits.bGouraud ? 1 : 0, static_cast<int>(Part.Packets->Packets[Drawn.Number].Relight),
							Count, Drawn.Colors[0].R, Drawn.Colors[0].G, Drawn.Colors[0].B, Drawn.Colors[1].R, Drawn.Colors[1].G, Drawn.Colors[1].B);
					}
				}
				else
				{
					PageAttribute = Part.Packets->Textures[Drawn.Number].TexturePage;
					ClutAttribute = Part.Packets->Textures[Drawn.Number].Clut;
				}
				bPortRows = Part.bPortRows;
				Code = Part.Packets->Packets[Drawn.Number].Code;
				bModel = true;
				break;
			}
			case EBattleObjectDraw::Shadow:
			{
				if (Link.Index >= Objects.Shadows.size())
				{
					return;
				}
				const FBattleDrawnShadow& Shadow = Objects.Shadows[Link.Index];
				Count = 4;
				for (std::size_t Corner = 0; Corner < 4; ++Corner)
				{
					View[Corner] = ViewPoint(Shadow.Matrix, Shadow.Corners[Corner]);
				}
				using namespace BattleObjectShadow;
				Uvs = {{{FirstTexel, FirstTexel}, {LastTexel, FirstTexel}, {FirstTexel, LastTexel}, {LastTexel, LastTexel}}};
				Colors[0] = Shadow.Colour;
				PageAttribute = TexturePage;
				ClutAttribute = Clut;
				Code = BattleObjectShadow::Code;
				break;
			}
			case EBattleObjectDraw::Cloth:
			{
				if (Link.Index >= Objects.Cloths.size())
				{
					return;
				}
				const FGearDrawnClothTriangle& Triangle = Objects.Cloths[Link.Index];
				const FAffine ClothView = FAffine::From(Objects.View);
				for (std::size_t Corner = 0; Corner < 3; ++Corner)
				{
					const FGteVector& Point = Triangle.Points[Corner];
					const std::array<float, 3> Turned =
						ClothView.Turn({static_cast<float>(Point[0]), static_cast<float>(Point[1]), static_cast<float>(Point[2])});
					View[Corner] = {Turned[0] + ClothView.T[0], Turned[1] + ClothView.T[1], Turned[2] + ClothView.T[2]};
					Uvs[Corner] = Triangle.Uvs[Corner];
					Colors[Corner] = Triangle.Colors[Corner];
				}
				bGouraud = true;
				PageAttribute = Triangle.TexturePage;
				ClutAttribute = Triangle.Clut;
				Code = GearClothCode;
				bModel = true;
				break;
			}
			case EBattleObjectDraw::Trail:
			{
				if (Link.Index >= Objects.Trails.size())
				{
					return;
				}
				const FBattleTrailQuad& Quad = Objects.Trails[Link.Index];
				Count = 4;
				for (std::size_t Corner = 0; Corner < 4; ++Corner)
				{
					const FGteVector& At = Quad.Corners[Corner];
					View[Corner] = Quad.Kind == 0 ? std::array<float, 3>{static_cast<float>(At[0] - Frame.CentreX), static_cast<float>(At[1] - Frame.CentreY),
														static_cast<float>(Frame.ProjectionDistance)}
												  : ViewPoint(Objects.View, At);
				}
				using namespace BattleTrailQuad;
				Uvs = {{{0, Row}, {0, Row}, {LastTexel, Row}, {LastTexel, Row}}};
				Colors[0] = {Quad.Colour[0], Quad.Colour[1], Quad.Colour[2]};
				PageAttribute = TexturePage;
				ClutAttribute = Clut;
				Code = Quad.bSemiTransparent ? SemiTransparentCode : BattleTrailQuad::Code;
				break;
			}
			}
			if (!InFront(View, Count))
			{
				return;
			}
			std::array<uint32, 4> Packed{};
			std::array<std::array<float, 2>, 4> Texels{};
			for (std::size_t Corner = 0; Corner < 4; ++Corner)
			{
				const FMdlColor& Color = Colors[bGouraud ? Corner : 0];
				Packed[Corner] = static_cast<uint32>(Color.R | Color.G << 8 | Color.B << 16);
				Texels[Corner] = {static_cast<float>(Uvs[Corner].U), static_cast<float>(Uvs[Corner].V)};
			}
			const bool bSemi = (Code & 2) != 0, bRaw = (Code & 1) != 0;
			if (PageAttribute == 0xFFFF)
			{
				PushBattleFlat(Into, View, Count, Packed, bSemi, EBlendMode::Average);
				return;
			}
			const FTexturePage Page = bPortRows ? FTexturePage::FromPortAttribute(PageAttribute) : FTexturePage::FromAttribute(PageAttribute);
			const FClutPosition Clut = bPortRows ? FClutPosition::FromPortAttribute(ClutAttribute) : FClutPosition::FromAttribute(ClutAttribute);
			if (!bModel)
			{
				PushBattleTextured(Into, Vram, View, Count, Texels, Packed, Page, Clut, bRaw, bSemi, false);
				return;
			}
			// The stage's and the gears' models as the field's scenery: from the page with the pack's pictures laid in.
			NextOrder();
			const std::string WhoBefore = Report != nullptr ? Report->Who : std::string();
			if (Report != nullptr)
			{
				// Where on the original's screen it lies (the report's "who").
				char Where[160];
				std::snprintf(Where, sizeof(Where), ", order %d, screen (%.0f,%.0f) (%.0f,%.0f) (%.0f,%.0f) (%.0f,%.0f)", OrderCount, BattleScreenX(View[0]), BattleScreenY(View[0]),
					BattleScreenX(View[1]), BattleScreenY(View[1]), BattleScreenX(View[2]), BattleScreenY(View[2]), BattleScreenX(View[Count > 3 ? 3 : 2]),
					BattleScreenY(View[Count > 3 ? 3 : 2]));
				Report->Who += Where;
			}
			FLook Look;
			SetPage(Look, Page, Clut);
			Look.Flags = (bRaw ? FlagRaw : 0.0f) + (bSemi ? FlagSemi : 0.0f);
			Look.Order = CurrentOrder;
			std::array<FCorner, 4> Corners{};
			for (std::size_t Corner = 0; Corner < static_cast<std::size_t>(Count); ++Corner)
			{
				Corners[Corner].Pos = BattlePlace(View[Corner]);
				Corners[Corner].Color = Rgb(Packed[Corner]);
				Corners[Corner].U = Texels[Corner][0];
				Corners[Corner].V = Texels[Corner][1];
			}
			// The ground drawn whole (XENO_GROUND, FGrounds): a floor polygon of a canvas from its own x and z.
			const FGround* Ground = DumpPart != nullptr && !bSemi ? FindGround(*DumpPart, DumpNumber, Vram, Page, Clut) : nullptr;
			if (Ground != nullptr && TexelsCutOut(Vram, Page, Clut, Texels, Count))
			{
				++GroundCutOut;
				Ground = nullptr;
			}
			if (Ground != nullptr && IsReady(Ground->Picture))
			{
				for (std::size_t Corner = 0; Corner < static_cast<std::size_t>(Count); ++Corner)
				{
					const FGteVector& At = DumpPart->Part->Vertices[DumpPrimitive->Vertices[Corner]];
					Corners[Corner].U = (static_cast<float>(At[static_cast<std::size_t>(Ground->AxisU)]) - Ground->X0) * Ground->Density / Ground->Width;
					Corners[Corner].V = (static_cast<float>(At[static_cast<std::size_t>(Ground->AxisV)]) - Ground->Z0) * Ground->Density / Ground->Height;
				}
				FLook OnCanvas = Look;
				OnCanvas.Clamp = {0.0f, 0.0f, 1.0f, 1.0f};
				PushPrimitive(Into.Get(EBlend::Opaque, Ground->Picture), Corners, Count, OnCanvas);
				++SceneryHd;
				++GroundDrawn;
				if (Report != nullptr)
				{
					Report->Who = WhoBefore;
				}
				return;
			}
			PushScenery(Into, Vram, Corners, Count, Look, true, Page, Clut, bSemi ? BlendOf(Page.Blend) : EBlend::Opaque);
			if (Report != nullptr)
			{
				Report->Who = WhoBefore;
			}
			if (!GroundDump.Folder.empty() && DumpPart != nullptr && !bSemi)
			{
				NoteGroundPolygon(Vram, *DumpPart, *DumpPrimitive, DumpNumber, Count, Texels, Page, Clut);
			}
		}

		/**
		 * XENO_GROUND_DUMP=<folder> (07.12.2026, for the ground drawn whole: tools/ground_whole.py): a battle frame's opaque
		 * model polygons from pages with the pack's pictures, a line each (the part's slot and bone, its vertices' hash, the
		 * primitive's number, its corners in the part's own space, its texels, its page's key), and those pages' pictures
		 * (<key>.rgba, side x side RGBA); written (over) once all its pages are loaded, at most every 120 frames.
		 */
		/** XENO_STAGE_TOUR (FSession::Step): the formation records to fight, the battle being fought, its frames. */
		struct FTour
		{
			static constexpr int TourFrames = 900;
			bool bOn = false;
			std::vector<std::pair<std::string, std::vector<uint8>>> Records;
			std::size_t Next = 0;
			/** The show's step last seen (a new battle starts it again), the frames of this battle, the record chained next. */
			long long LastStep = -1;
			int Frames = 0;
			bool bChained = false, bWon = false;
			int Refusals = 0;
			/** Frames since this battle's win was asked for. */
			int SinceChain = 0;
			/** The record being fought (-1: the battle the state leads to) and the one chained after it (-1: none). */
			int Fighting = -1, Pending = -1;
			/** Frames out of battle since the last one. */
			int Outside = 0;
			/**
			 * XENO_TOUR_MANUAL=<folder> (10.12.2026, the battle review): every record in turn, each fought until the player
			 * asks for the next (the cheat tour_next: the battle won, the next one chained), the party three members drawn
			 * at random for each; <folder>/next.txt the record to begin with (written as each begins, past a record the core
			 * stopped on), <folder>/problems.txt a line for each record that went wrong.
			 */
			bool bManual = false;
			std::string Folder;
			std::vector<std::string> Wheres;
			/** The save's own party, kept as the first drawn party replaces it (0xFE: not yet). */
			std::array<uint8, 3> SaveParty{0xFE, 0xFE, 0xFE}, SaveInGear{0, 0, 0};
			/** Parties drawn so far (on foot and in the gears by turns). */
			int Drawn = 0;
			/**
			 * The records the review fights (the user's choice, 10.12.2026: no repeats of the same enemies): each the first
			 * of its scene and kinds of enemies (the record's byte 0 and its eight enemy types, bits 0-6, 7Fh none; how many
			 * of each aside); XENO_TOUR_ALL=1 every record. Shown[K]: record K's place among them, -1 left out.
			 */
			std::vector<int> Shown;
			int ShownCount = 0;

			/** Record K is fought with the save's own party: it stopped once with a drawn one (<folder>/plain.txt). */
			bool Plain(int K) const
			{
				std::ifstream File(std::filesystem::u8path(Folder) / "plain.txt");
				for (int Each = 0; File >> Each;)
				{
					if (Each == K)
					{
						return true;
					}
				}
				return false;
			}
			std::mt19937 Draw{static_cast<uint32>(std::chrono::steady_clock::now().time_since_epoch().count())};

			/** The review's record to begin with next time. */
			void SaveNext(long long K) const
			{
				if (std::FILE* File = std::fopen((std::filesystem::u8path(Folder) / "next.txt").string().c_str(), "wb"))
				{
					std::fprintf(File, "%lld\n", std::clamp<long long>(K, 0, static_cast<long long>(Records.size())));
					std::fclose(File);
				}
			}

			/** A line of the review's problems: the record, its stage and where it is from, what went wrong. */
			void Problem(int K, const std::string& Why) const
			{
				if (std::FILE* File = std::fopen((std::filesystem::u8path(Folder) / "problems.txt").string().c_str(), "ab"))
				{
					const bool bKnown = K >= 0 && static_cast<std::size_t>(K) < Records.size();
					std::fprintf(File, "record %d stage %s %s: %s\n", K, bKnown ? Records[static_cast<std::size_t>(K)].first.c_str() : "-",
						bKnown ? Wheres[static_cast<std::size_t>(K)].c_str() : "-", Why.c_str());
					std::fclose(File);
				}
			}

			FTour()
			{
				const char* Path = std::getenv("XENO_STAGE_TOUR");
				if (Path == nullptr || *Path == 0)
				{
					return;
				}
				std::ifstream File(Path);
				std::string Stage, Where, Hex;
				while (File >> Stage >> Where >> Hex)
				{
					std::vector<uint8> Record;
					for (std::size_t At = 0; At + 1 < Hex.size(); At += 2)
					{
						Record.push_back(static_cast<uint8>(std::strtoul(Hex.substr(At, 2).c_str(), nullptr, 16)));
					}
					if (Record.size() == 0x20)
					{
						Records.emplace_back(Stage, std::move(Record));
						Wheres.push_back(Where);
					}
				}
				bOn = !Records.empty();
				if (const char* Manual = std::getenv("XENO_TOUR_MANUAL"); bOn && Manual != nullptr && *Manual != 0)
				{
					bManual = true;
					Folder = Manual;
					const bool bAll = std::getenv("XENO_TOUR_ALL") != nullptr && std::string(std::getenv("XENO_TOUR_ALL")) == "1";
					// Event battles left out (the user, 10.12.2026: their scenes go on after the win and the review starts
					// again past each): a battle event's script (byte 3) or the event flag (FormationFlags::EventBattle,
					// byte 1); XENO_TOUR_EVENTS=1 keeps them.
					const bool bEvents = std::getenv("XENO_TOUR_EVENTS") != nullptr && std::string(std::getenv("XENO_TOUR_EVENTS")) == "1";
					std::set<std::pair<uint8, std::set<uint8>>> Seen;
					Shown.assign(Records.size(), -1);
					for (std::size_t K = 0; K < Records.size(); ++K)
					{
						const std::vector<uint8>& Record = Records[K].second;
						if (!bEvents && (Record[3] != 0 || (Record[1] & 0x20) != 0))
						{
							continue;
						}
						std::set<uint8> Kinds;
						for (std::size_t At = 7; At < 15; ++At)
						{
							if ((Record[At] & 0x7F) != 0x7F)
							{
								Kinds.insert(static_cast<uint8>(Record[At] & 0x7F));
							}
						}
						if (bAll || Seen.emplace(Record[0], std::move(Kinds)).second)
						{
							Shown[K] = ShownCount++;
						}
					}
					std::error_code Error;
					std::filesystem::create_directories(std::filesystem::u8path(Folder), Error);
					std::ifstream Saved(std::filesystem::u8path(Folder) / "next.txt");
					long long From = 0;
					if (Saved >> From && From > 0 && From < static_cast<long long>(Records.size()))
					{
						Next = static_cast<std::size_t>(From);
					}
				}
				std::fprintf(stderr, "tour: %zu records from %s%s\n", Records.size(), Path, bManual ? (", review from record " + std::to_string(Next)).c_str() : "");
			}
		};
		FTour Tour;

		/** The tour's record K's stage has its dump. */
		bool TourDumped(int K) const
		{
			std::error_code Error;
			return K >= 0 && std::filesystem::exists(std::filesystem::path(GroundDump.Folder) / ("stage" + Tour.Records[static_cast<std::size_t>(K)].first) / "ground.jsonl", Error);
		}

		/** The tour's record K is not to be fought: its stage is dumped, or it was tried and marked (TourMark). */
		bool TourSkips(std::size_t K) const
		{
			if (Tour.bManual)
			{
				// The review: a record whose scene and kinds of enemies an earlier one has (FTour::Shown).
				return K < Tour.Shown.size() && Tour.Shown[K] < 0;
			}
			const std::filesystem::path Stage = std::filesystem::path(GroundDump.Folder) / ("stage" + Tour.Records[K].first);
			std::error_code Error;
			return std::filesystem::exists(Stage / "ground.jsonl", Error) || std::filesystem::exists(Stage / ("failed_" + std::to_string(K) + ".txt"), Error)
				|| std::filesystem::exists(Stage / ("nodump_" + std::to_string(K) + ".txt"), Error);
		}

		/** Marks the tour's record K as tried: <its stage>/<Kind>_<K>.txt with Why. */
		void TourMark(int K, const char* Kind, const std::string& Why)
		{
			if (Tour.bManual)
			{
				// The review: a line of its problems; a record the core stopped on with a drawn party is fought again with the
				// save's own (an event battle may want its own members), one that stopped with it is passed, as is one that
				// did not end or broke the chain (an event battle: its own party would not change that).
				if (K >= 0 && !Tour.Plain(K) && Why.find("stopped") != std::string::npos)
				{
					if (std::FILE* File = std::fopen((std::filesystem::u8path(Tour.Folder) / "plain.txt").string().c_str(), "ab"))
					{
						std::fprintf(File, "%d\n", K);
						std::fclose(File);
					}
					Tour.Problem(K, std::string(Kind) + ": " + Why + " (again with the save's own party)");
					Tour.SaveNext(K);
					return;
				}
				Tour.Problem(K, std::string(Kind) + ": " + Why + " (passed)");
				Tour.SaveNext(K + 1);
				return;
			}
			if (K < 0)
			{
				return;
			}
			const std::filesystem::path Stage = std::filesystem::path(GroundDump.Folder) / ("stage" + Tour.Records[static_cast<std::size_t>(K)].first);
			std::error_code Error;
			std::filesystem::create_directories(Stage, Error);
			if (std::FILE* File = std::fopen((Stage / (std::string(Kind) + "_" + std::to_string(K) + ".txt")).string().c_str(), "wb"))
			{
				std::fprintf(File, "%s\n", Why.c_str());
				std::fclose(File);
			}
		}

		/** The record a stop is put down to: the one fought while it has no dump; the one on its way only when the state's
		 *  own battle led to it (after a record's battle with its dump, the stop may be either's: nobody is marked, the next
		 *  run chains the one on its way straight from the state's battle, which tells - 07.12.2026, eight records were
		 *  marked that had never been fought). */
		void TourBlame(const char* Kind, const std::string& Why)
		{
			if (Tour.Fighting >= 0 && !TourDumped(Tour.Fighting))
			{
				TourMark(Tour.Fighting, Kind, Why);
			}
			else if (Tour.Fighting < 0)
			{
				TourMark(Tour.Pending, Kind, Why);
			}
		}

		struct FGroundDump
		{
			/** The dump's subfolder (the tour's battle), empty for the folder itself. */
			std::string Sub;
			std::string Folder;
			/** Every polygon seen in the process's battles, once (by its part's shape, slot, bone and number). */
			std::map<std::string, std::string> Lines;
			std::set<std::string> Pages;
			/** The pages' files written in this process (folder and key). */
			std::set<std::string> PagesWritten;
			long long WrittenAt = -1000000;
			/** Each polygon's page key as first seen, and the polygons whose page's pictures changed since (animated texels
			 *  or palette): those are left out of the dump - a chart is a still picture. */
			std::map<std::string, std::string> PageOf;
			std::set<std::string> Unstable;
			/** The field's scene the lines are of (SceneGeneration) and its map; -1 none. */
			int FieldScene = -1, FieldMap = -1;
			/** The writes of the lines since they were cleared. */
			int Writes = 0;

			void Clear()
			{
				Writes = 0;
				Lines.clear();
				Pages.clear();
				PageOf.clear();
				Unstable.clear();
				WrittenAt = -1000000;
			}

			FGroundDump()
			{
				if (const char* Path = std::getenv("XENO_GROUND_DUMP"); Path != nullptr && *Path != 0)
				{
					Folder = Path;
					std::error_code Error;
					std::filesystem::create_directories(Folder, Error);
				}
			}
		};
		FGroundDump GroundDump;

		/**
		 * XENO_WORLD_DUMP=<folder> (08.12.2026, for the world map's ground drawn whole: tools/world_ground.py): once per
		 * scene the world map is drawn in, everything its ground is drawn from, into <folder>/scene<NN>_<hash>/ (the hash:
		 * the terrain's words, the used pages' texels and the two level-0 palettes, the rectangles the program animates
		 * left out, so a scene entered at another phase of its animations, or another scene with the same ground, comes
		 * to the same folder and is written once):
		 *   terrain.bin   the vertex words, uint32 little-endian, [block][quadrant][row][column]: blocks row by row
		 *                 (BlocksZ rows of BlocksX, block = z * BlocksX + x, z growing south), quadrants 0 north-west,
		 *                 1 north-east, 2 south-west, 3 south-east, 9 x 9 words each (FWorldMapTerrain::VertexWord; a
		 *                 cell's texture is its north-west corner's word, the ninth row and column only give heights);
		 *   page<P>_index.bin    terrain page P's (TerrainPages[P]) 8-bit texel indices, 256 x 256 bytes, v rows of u;
		 *   page<P>_bank<B>.rgba the page through bank B's level-0 palette (CLUT row 1B0h + 32 B) as the bridge shows it
		 *                 now: BuildPage's picture, 1024 x 1024 RGBA (every pack picture read before it is written);
		 *   fog_rows.bin  the 64 fog palettes' rows (1B0h-1EFh) as VRAM holds them, 64 x 256 uint16 (PS1 15-bit colours);
		 *                 rows 0 and 32 are the two banks' plain palettes;
		 *   vram.bin      the console's VRAM, 512 rows of 1024 uint16;
		 *   anim_palettes.bin, anim_tiles.bin   the scene's sections 7 and 8 (the animations' images) as the disc has them;
		 *   scene.json    the scene, how it was entered, the world's size, the fog colour, the animated rectangles with
		 *                 their frames, and per page and bank its view key and the pack pictures laid into it; written last.
		 */
		struct FWorldDump
		{
			std::string Folder;
			/** The scenes' folders written or found in this process. */
			std::set<std::string> Done;
			/** The entries met (entries.txt's lines), each written once. */
			std::set<std::string> Entries;
			/** The Worldmap program's drawing tables (the fog colour, the animations' rectangles), read at the first dump. */
			std::optional<FWorldMapDrawingTables> Tables;

			FWorldDump()
			{
				if (const char* Path = std::getenv("XENO_WORLD_DUMP"); Path != nullptr && *Path != 0)
				{
					Folder = Path;
					std::error_code Error;
					std::filesystem::create_directories(Folder, Error);
				}
			}
		};
		FWorldDump WorldDump;

		/** The terrain's seven 8-bit texture pages by a vertex word's bits 8-10 (WorldMapDrawing.cpp, TerrainPages). */
		static constexpr std::array<uint16, 8> WorldTerrainPages{0x88, 0x8A, 0x8C, 0x8E, 0x96, 0x98, 0x9A, 0x88};
		/** The terrain's fog palettes' first row, the levels a bank (WorldMapDrawing.cpp, FirstFogRow, FogLevels). */
		static constexpr int WorldFogRow = 0x1B0, WorldFogLevels = 32;

		/** The Worldmap program's drawing tables (the fog colour, the animations' rectangles), read at the first use; null if unreadable. */
		const FWorldMapDrawingTables* WorldTables()
		{
			if (!WorldDump.Tables && !bWorldTablesFailed)
			{
				auto Read = FWorldMapDrawingTables::Read(Disc->Image(), *Index, Identity->Release);
				if (!Read)
				{
					std::fprintf(stderr, "world map: the drawing tables: %s\n", Read.Error().Message.c_str());
					bWorldTablesFailed = true;
					return nullptr;
				}
				WorldDump.Tables = std::move(*Read);
			}
			return WorldDump.Tables ? &*WorldDump.Tables : nullptr;
		}
		bool bWorldTablesFailed = false;

		/** A world map scene's ground as FWorldDump names it: the hash, and (bWords) the vertex words; the pages used, the animations counted. */
		struct FWorldGroundId
		{
			uint64 Hash = 0;
			std::vector<uint32> Words;
			std::vector<int> Pages;
			std::size_t PaletteCount = 0, TileCount = 0;
		};

		/**
		 * The ground's id of the world map's scene now (FWorldDump, tools/world_ground.py: the dump's folder and the charts'
		 * folder are named by it): FNV-1a 64 over the world's size, every vertex word, the used terrain pages' texels and
		 * the two banks' level-0 palettes, the rectangles the scene's animations write left out (so the animations' phase
		 * does not change it).
		 */
		FWorldGroundId WorldGroundOf(const FWorldMapProgram& Map, const FWorldMapDrawingTables& Tables, bool bWords)
		{
			FWorldGroundId Ground;
			const FWorldMapScene& Scene = Map.Runtime().Scene();
			const FWorldMapTerrain& Terrain = Scene.Terrain;
			const FVram& Vram = Map.Drawing().Vram();
			// The animations the scene runs: as many of the program's rectangles as its sections count (StartAnimations).
			const auto Counted = [](const std::vector<uint8>& Section, std::size_t Known) {
				return Section.size() >= 4 ? std::min<std::size_t>(LittleEndian::ReadU32(Section, 0), Known) : std::size_t{0};
			};
			const std::size_t PaletteCount = Ground.PaletteCount = Counted(Scene.AnimatedTexturesA, Tables.PaletteAnimations.size());
			const std::size_t TileCount = Ground.TileCount = Counted(Scene.AnimatedTexturesB, Tables.TileAnimations.size());
			std::vector<FVramRect> Animated;
			for (std::size_t Number = 0; Number < PaletteCount; ++Number)
			{
				Animated.push_back(Tables.PaletteAnimations[Number].Rect);
			}
			for (std::size_t Number = 0; Number < TileCount; ++Number)
			{
				Animated.push_back(Tables.TileAnimations[Number].Rect);
			}
			const auto InAnimated = [&Animated](int X, int Y) {
				return std::any_of(Animated.begin(), Animated.end(),
					[X, Y](const FVramRect& Rect) { return X >= Rect.X && X < Rect.X + Rect.Width && Y >= Rect.Y && Y < Rect.Y + Rect.Height; });
			};
			// The words, the pages the cells use, and the hash (FNV-1a, 64 bits) of all the ground is drawn from.
			uint64 Hash = 14695981039346656037ull;
			const auto Mix = [&Hash](uint64 Value, int Bytes) {
				for (int Byte = 0; Byte < Bytes; ++Byte)
				{
					Hash = (Hash ^ (Value >> (Byte * 8) & 0xFF)) * 1099511628211ull;
				}
			};
			const int Blocks = Terrain.BlockCount();
			Mix(static_cast<uint64>(Terrain.BlocksX()), 4);
			Mix(static_cast<uint64>(Terrain.BlocksZ()), 4);
			std::vector<uint32>& Words = Ground.Words;
			Words.reserve(bWords ? static_cast<std::size_t>(Blocks) * 4 * 81 : 0);
			std::array<bool, 8> Used{};
			for (int Block = 0; Block < Blocks; ++Block)
			{
				for (int Quadrant = 0; Quadrant < 4; ++Quadrant)
				{
					for (int Row = 0; Row < 9; ++Row)
					{
						for (int Column = 0; Column < 9; ++Column)
						{
							const uint32 Word = Terrain.VertexWord(Block, Quadrant, Column, Row);
							if (bWords)
							{
								Words.push_back(Word);
							}
							Mix(Word, 4);
							if (Row < 8 && Column < 8)
							{
								Used[Word >> 8 & 7] = true;
							}
						}
					}
				}
			}
			std::vector<int>& Pages = Ground.Pages;
			for (int Number = 0; Number < 8; ++Number)
			{
				if (!Used[static_cast<std::size_t>(Number)])
				{
					continue;
				}
				Pages.push_back(Number);
				const FTexturePage Page = FTexturePage::FromAttribute(WorldTerrainPages[static_cast<std::size_t>(Number)]);
				Mix(static_cast<uint64>(Number), 1);
				for (int V = 0; V < 256; ++V)
				{
					for (int Unit = 0; Unit < 128; ++Unit)
					{
						Mix(InAnimated(Page.X + Unit, Page.Y + V) ? 0 : Vram.At(Page.X + Unit, Page.Y + V), 2);
					}
				}
			}
			for (int Bank = 0; Bank < 2; ++Bank)
			{
				const int Row = WorldFogRow + Bank * WorldFogLevels;
				for (int Color = 0; Color < 256; ++Color)
				{
					Mix(InAnimated(Color, Row) ? 0 : Vram.At(Color, Row), 2);
				}
			}
			Ground.Hash = Hash;
			return Ground;
		}

		/** XENO_WORLD_DUMP (FWorldDump): the world map's ground of the scene drawn now, once per scene; Owner builds the pages. */
		void DumpWorldGround(const FSession& Owner, const FWorldMapProgram& Map)
		{
			const FWorldMapRuntime& Runtime = Map.Runtime();
			const FWorldMapContext& Context = Runtime.Context();
			const FWorldMapScene& Scene = Runtime.Scene();
			const FWorldMapTerrain& Terrain = Scene.Terrain;
			const FVram& Vram = Map.Drawing().Vram();
			const FWorldMapDrawingTables* TablesRead = WorldTables();
			if (TablesRead == nullptr)
			{
				WorldDump.Folder.clear();
				return;
			}
			const FWorldMapDrawingTables& Tables = *TablesRead;
			const FWorldGroundId Ground = WorldGroundOf(Map, Tables, true);
			const uint64 Hash = Ground.Hash;
			const std::vector<uint32>& Words = Ground.Words;
			const std::vector<int>& Pages = Ground.Pages;
			const std::size_t PaletteCount = Ground.PaletteCount, TileCount = Ground.TileCount;
			char Name[64];
			std::snprintf(Name, sizeof(Name), "scene%02d_%016llx", static_cast<int>(Context.SceneNumber), static_cast<unsigned long long>(Hash));
			const std::filesystem::path Folder = std::filesystem::path(WorldDump.Folder) / Name;
			// Every entry the process meets (the story, the scene, the arrival) and the folder its ground went to, a line once.
			char Entry[160];
			std::snprintf(Entry, sizeof(Entry), "story %d scene %d entrance %d cutscene %d -> %s", static_cast<int>(Session->Game().SavedEventVariable(0)),
				static_cast<int>(Context.SceneNumber), static_cast<int>(Context.Entrance), Runtime.IsCutscene() ? 1 : 0, Name);
			if (WorldDump.Entries.insert(Entry).second)
			{
				if (std::FILE* Out = std::fopen((std::filesystem::path(WorldDump.Folder) / "entries.txt").string().c_str(), "ab"))
				{
					std::fprintf(Out, "%s\n", Entry);
					std::fclose(Out);
				}
			}
			if (!WorldDump.Done.insert(Name).second)
			{
				return;
			}
			std::error_code Error;
			if (std::filesystem::exists(Folder / "scene.json", Error))
			{
				std::fprintf(stderr, "world dump: %s already written\n", Name);
				return;
			}
			std::filesystem::create_directories(Folder, Error);
			const auto Write = [&Folder](const std::string& File, const void* Data, std::size_t Bytes) {
				if (std::FILE* Out = std::fopen((Folder / File).string().c_str(), "wb"))
				{
					std::fwrite(Data, 1, Bytes, Out);
					std::fclose(Out);
				}
			};
			Write("terrain.bin", Words.data(), Words.size() * sizeof(uint32));
			std::vector<uint16> Rows(static_cast<std::size_t>(2 * WorldFogLevels) * 256);
			for (int Row = 0; Row < 2 * WorldFogLevels; ++Row)
			{
				for (int Color = 0; Color < 256; ++Color)
				{
					Rows[static_cast<std::size_t>(Row) * 256 + static_cast<std::size_t>(Color)] = Vram.At(Color, WorldFogRow + Row);
				}
			}
			Write("fog_rows.bin", Rows.data(), Rows.size() * sizeof(uint16));
			std::vector<uint16> Console(static_cast<std::size_t>(FVram::Width) * FVram::Height);
			for (int Y = 0; Y < FVram::Height; ++Y)
			{
				for (int X = 0; X < FVram::Width; ++X)
				{
					Console[static_cast<std::size_t>(Y) * FVram::Width + static_cast<std::size_t>(X)] = Vram.At(X, Y);
				}
			}
			Write("vram.bin", Console.data(), Console.size() * sizeof(uint16));
			Write("anim_palettes.bin", Scene.AnimatedTexturesA.data(), Scene.AnimatedTexturesA.size());
			Write("anim_tiles.bin", Scene.AnimatedTexturesB.data(), Scene.AnimatedTexturesB.size());
			const auto Quoted = [](const std::string& Text) {
				std::string Out = "\"";
				for (const char Letter : Text)
				{
					Out += Letter == '"' || Letter == '\\' ? std::string("\\") + Letter : std::string(1, Letter);
				}
				return Out + "\"";
			};
			const auto RectJson = [](const FWorldMapTextureAnimation& Animation) {
				std::string Out = "{\"x\": " + std::to_string(Animation.Rect.X) + ", \"y\": " + std::to_string(Animation.Rect.Y) + ", \"width\": "
					+ std::to_string(Animation.Rect.Width) + ", \"height\": " + std::to_string(Animation.Rect.Height) + ", \"frames\": [";
				for (std::size_t Frame = 0; Frame < Animation.Frames.size(); ++Frame)
				{
					Out += std::string(Frame != 0 ? ", [" : "[") + std::to_string(Animation.Frames[Frame].Image) + ", " + std::to_string(Animation.Frames[Frame].Passes) + "]";
				}
				return Out + "]}";
			};
			std::string Json = "{\n";
			Json += "  \"scene\": " + std::to_string(Context.SceneNumber) + ",\n";
			Json += "  \"group_header\": " + std::to_string(Scene.GroupHeader) + ",\n";
			Json += "  \"entered\": {\"story\": " + std::to_string(Session->Game().SavedEventVariable(0)) + ", \"entrance\": " + std::to_string(Context.Entrance)
				+ ", \"location\": " + std::to_string(Context.Location) + ", \"travel_mode\": " + std::to_string(Context.TravelMode) + ", \"cutscene\": "
				+ (Runtime.IsCutscene() ? "true" : "false") + ", \"start\": [" + std::to_string(Context.Start.X >> 12) + ", " + std::to_string(Context.Start.Y >> 12)
				+ ", " + std::to_string(Context.Start.Z >> 12) + "], \"frames_after\": " + std::to_string(FramesAfter) + "},\n";
			Json += "  \"hash\": \"" + std::string(Name).substr(8) + "\",\n";
			Json += "  \"blocks_x\": " + std::to_string(Terrain.BlocksX()) + ",\n  \"blocks_z\": " + std::to_string(Terrain.BlocksZ()) + ",\n";
			Json += "  \"fog_color\": [" + std::to_string(Tables.FogColor[0]) + ", " + std::to_string(Tables.FogColor[1]) + ", " + std::to_string(Tables.FogColor[2]) + "],\n";
			Json += "  \"fog_row\": " + std::to_string(WorldFogRow) + ",\n  \"fog_levels\": " + std::to_string(WorldFogLevels) + ",\n";
			Json += "  \"palette_animations\": [";
			for (std::size_t Number = 0; Number < PaletteCount; ++Number)
			{
				Json += (Number != 0 ? ", " : "") + RectJson(Tables.PaletteAnimations[Number]);
			}
			Json += "],\n  \"tile_animations\": [";
			for (std::size_t Number = 0; Number < TileCount; ++Number)
			{
				Json += (Number != 0 ? ", " : "") + RectJson(Tables.TileAnimations[Number]);
			}
			Json += "],\n  \"pages\": [";
			int PictureParts = 0;
			for (std::size_t At = 0; At < Pages.size(); ++At)
			{
				const int Number = Pages[At];
				const uint16 Attribute = WorldTerrainPages[static_cast<std::size_t>(Number)];
				const FTexturePage Page = FTexturePage::FromAttribute(Attribute);
				std::vector<uint8> Indices(256 * 256);
				for (int V = 0; V < 256; ++V)
				{
					for (int U = 0; U < 256; ++U)
					{
						Indices[static_cast<std::size_t>(V) * 256 + static_cast<std::size_t>(U)] = static_cast<uint8>(Vram.At(Page.X + (U >> 1), Page.Y + V) >> ((U & 1) * 8) & 0xFF);
					}
				}
				Write("page" + std::to_string(Number) + "_index.bin", Indices.data(), Indices.size());
				Json += std::string(At != 0 ? ",\n    " : "\n    ") + "{\"page\": " + std::to_string(Number) + ", \"attribute\": " + std::to_string(Attribute)
					+ ", \"x\": " + std::to_string(Page.X) + ", \"y\": " + std::to_string(Page.Y) + ", \"banks\": [";
				for (int Bank = 0; Bank < 2; ++Bank)
				{
					// As PushScenery names and builds it: the page through the bank's level-0 CLUT, the pictures laid in now.
					const FClutPosition Clut = FClutPosition::FromAttribute(static_cast<uint16>((WorldFogRow + Bank * WorldFogLevels) << 6));
					const uint32 View = PackTextureView(Page, Clut);
					const uint32 State = PageState(Vram, View);
					char Key[32];
					std::snprintf(Key, sizeof(Key), "page:%08x-%08x", View, State);
					const FPageJob Job = Owner.PageJob(Key);
					int Side = 0;
					const std::vector<uint8_t> Rgba = FSession::BuildPage(Job, Reader, Side);
					const std::string File = "page" + std::to_string(Number) + "_bank" + std::to_string(Bank) + ".rgba";
					Write(File, Rgba.data(), Rgba.size());
					PictureParts += static_cast<int>(Job.Parts.size());
					Json += std::string(Bank != 0 ? ", " : "") + "{\"bank\": " + std::to_string(Bank) + ", \"clut_row\": " + std::to_string(Clut.Y) + ", \"key\": \"" + Key
						+ "\", \"pictures\": " + (State != 0 ? "true" : "false") + ", \"file\": \"" + File + "\", \"side\": " + std::to_string(Side) + ", \"per\": "
						+ std::to_string(Job.Per) + ", \"parts\": [";
					for (std::size_t Part = 0; Part < Job.Parts.size(); ++Part)
					{
						const FPageJob::FPart& Laid = Job.Parts[Part];
						Json += std::string(Part != 0 ? ", " : "") + "{\"path\": " + Quoted(Laid.Path) + ", \"u\": " + std::to_string(Laid.U) + ", \"v\": "
							+ std::to_string(Laid.V) + ", \"width\": " + std::to_string(Laid.Width) + ", \"height\": " + std::to_string(Laid.Height) + ", \"from_u\": "
							+ std::to_string(Laid.FromU) + ", \"from_v\": " + std::to_string(Laid.FromV) + ", \"units_wide\": " + std::to_string(Laid.UploadUnitsWide)
							+ ", \"units_high\": " + std::to_string(Laid.UploadUnitsHigh) + "}";
					}
					// Every upload under the page, with or without a picture: its texels' and palettes' CRCs (Beetle's
					// names), where it lies, and the picture the bridge found for it (0 none), for a search under other
					// palettes (tools/world_ground.py variants).
					Json += "], \"uploads\": [";
					bool bFirstUpload = true;
					const FCallerScope Caller(PictureCaller, SceneryCaller);
					for (const FBeetleTexturePart& Part : BeetleTextureParts(Vram, WholePage(View)))
					{
						char Line[320];
						std::snprintf(Line, sizeof(Line),
							"%s{\"upload\": \"%08x\", \"palette\": \"%08x\", \"reduced\": \"%08x\", \"u\": %d, \"v\": %d, \"width\": %d, \"height\": %d, "
							"\"from_u\": %d, \"from_v\": %d, \"units_wide\": %d, \"units_high\": %d, \"found\": \"%016llx\"}",
							bFirstUpload ? "" : ", ", Part.Upload, Part.Palette, Part.ReducedPalette, Part.U, Part.V, Part.Width, Part.Height, Part.FromU, Part.FromV,
							Part.UploadUnitsWide, Part.UploadUnitsHigh, static_cast<unsigned long long>(PictureName(Vram, View, Part)));
						Json += Line;
						bFirstUpload = false;
					}
					Json += "]}";
				}
				Json += "]}";
			}
			Json += "\n  ],\n  \"reader\": " + std::string(Reader ? "true" : "false") + "\n}\n";
			Write("scene.json", Json.data(), Json.size());
			std::fprintf(stderr, "world dump: %s: %d x %d blocks, %zu pages, %d pack pictures laid in, %zu palette and %zu tile animations\n", Name,
				Terrain.BlocksX(), Terrain.BlocksZ(), Pages.size(), PictureParts, PaletteCount, TileCount);
			std::fflush(stderr);
		}

		/**
		 * XENO_GROUND=<folder> (07.12.2026): floors drawn whole (tools/ground_whole.py: <folder>/index.txt and its
		 * pictures). A model part known by its vertices' hash, slot and bone; the listed polygons of it drawn from the
		 * canvas at their corners' x and z (the part's own space) instead of their tiles: no seams between the tiles.
		 */
		struct FGround
		{
			std::string Picture;
			/** The axes of the part's space laid on the picture's u and v (tools/ground_whole.py's chart's plane). */
			int AxisU = 0, AxisV = 2;
			float X0 = 0.0f, Z0 = 0.0f, Density = 1.0f, Width = 1.0f, Height = 1.0f;
		};

		/** A part's charts, and which chart each of its polygons (by number) is drawn from. */
		struct FGroundPart
		{
			std::vector<FGround> Charts;
			std::unordered_map<int, int> ChartOf;
			/** A polygon's page (its view << 32 | its pictures' state) as the chart was built from; none: not checked. A
			 *  polygon whose page is in another state now (another palette, a texture the event swapped) is drawn from its
			 *  tiles as before. */
			std::unordered_map<int, uint64> PageOf;
		};

		struct FGrounds
		{
			/** A part's charts as built from each state of its pages met (a field map by day and by night: two); a part
			 *  without pages kept (a battle stage's, built before 07.12.2026 evening) has the one. */
			std::map<std::tuple<uint64, int, int>, std::vector<FGroundPart>> Parts;

			FGrounds()
			{
				const char* Folder = std::getenv("XENO_GROUND");
				if (Folder == nullptr || *Folder == 0)
				{
					return;
				}
				Load(Folder);
			}

			/** The charts of XENO_GROUND's folders, or of the pack's own (FSession::SetPack: "<pack zip>/xhd_ground/battle;...field"). */
			void Load(const char* Folder)
			{
				// Several folders separated by ';' (08.12.2026: ground/ and ground_field/ side by side), each read as one was:
				// its own index and each of its subfolders' (a stage or a map each), in that order; a part an earlier folder
				// gave is not taken again (the same model part serves several stages and maps) unless its pages were in
				// another state.
				std::vector<std::filesystem::path> Folders;
				std::error_code Error;
				std::istringstream Roots(Folder);
				for (std::string Root; std::getline(Roots, Root, ';');)
				{
					if (Root.empty())
					{
						continue;
					}
					const std::size_t First = Folders.size();
					Folders.emplace_back(Root);
					// A folder of the release's one zip (xeno_pack_zip.h's own folders), else one on the disk.
					if (std::vector<std::string> Inside; PackZipSubFolders(Root, Inside))
					{
						for (const std::string& Name : Inside)
						{
							Folders.emplace_back(Root + "/" + Name);
						}
					}
					else
					{
						for (const auto& Entry : std::filesystem::directory_iterator(Root, Error))
						{
							if (Entry.is_directory(Error))
							{
								Folders.push_back(Entry.path());
							}
						}
					}
					std::sort(Folders.begin() + static_cast<std::ptrdiff_t>(First) + 1, Folders.end());
				}
				int Charts = 0;
				for (const std::filesystem::path& Each : Folders)
				{
					std::string Text;
					ReadPackText((Each / "index.txt").generic_string(), Text);
					std::istringstream Index(Text);
					std::string Line;
					std::map<std::tuple<uint64, int, int>, FGroundPart> Here;
					while (std::getline(Index, Line))
					{
						if (Line.empty() || Line[0] == '#')
						{
							continue;
						}
						std::istringstream Fields(Line);
						std::string Shape, Name, Numbers, Pages, Which;
						int Slot = 0, Bone = 0;
						FGround Ground;
						if (Fields >> Shape >> Slot >> Bone >> Name >> Ground.AxisU >> Ground.AxisV >> Ground.X0 >> Ground.Z0 >> Ground.Density >> Ground.Width >> Ground.Height >> Numbers
							&& Ground.AxisU >= 0 && Ground.AxisU < 3 && Ground.AxisV >= 0 && Ground.AxisV < 3)
						{
							const auto Key = std::make_tuple(std::strtoull(Shape.c_str(), nullptr, 16), Slot, Bone);
							Ground.Picture = (Each / Name).generic_string();
							FGroundPart& Part = Here[Key];
							// Two more fields (a field map's charts): the pages' keys "view-state,...", and each number's page among them.
							std::vector<uint64> Keys;
							std::vector<int> KeyOf;
							if (Fields >> Pages >> Which)
							{
								std::istringstream PageList(Pages), WhichList(Which);
								for (std::string Each; std::getline(PageList, Each, ',');)
								{
									const std::size_t Dash = Each.find('-');
									Keys.push_back(Dash == std::string::npos ? 0 : (std::strtoull(Each.substr(0, Dash).c_str(), nullptr, 16) << 32) | std::strtoull(Each.substr(Dash + 1).c_str(), nullptr, 16));
								}
								for (std::string Each; std::getline(WhichList, Each, ',');)
								{
									KeyOf.push_back(std::atoi(Each.c_str()));
								}
							}
							std::istringstream List(Numbers);
							std::size_t Place = 0;
							for (std::string Number; std::getline(List, Number, ','); ++Place)
							{
								Part.ChartOf[std::atoi(Number.c_str())] = static_cast<int>(Part.Charts.size());
								if (Place < KeyOf.size() && KeyOf[Place] >= 0 && static_cast<std::size_t>(KeyOf[Place]) < Keys.size())
								{
									Part.PageOf[std::atoi(Number.c_str())] = Keys[static_cast<std::size_t>(KeyOf[Place])];
								}
							}
							Part.Charts.push_back(std::move(Ground));
						}
					}
					for (auto& [Key, Part] : Here)
					{
						std::vector<FGroundPart>& Variants = Parts[Key];
						if (!Variants.empty() && (Part.PageOf.empty() || std::any_of(Variants.begin(), Variants.end(), [&Part](const FGroundPart& Other) { return Other.PageOf.empty() || Other.PageOf == Part.PageOf; })))
						{
							continue;
						}
						Charts += static_cast<int>(Part.Charts.size());
						Variants.push_back(std::move(Part));
					}
				}
				std::fprintf(stderr, "ground: %d charts of %zu parts from %s\n", Charts, Parts.size(), Folder);
			}
		};
		FGrounds Grounds;
		/** The field's and the battle stage's polygons the last BuildWorld drew from charts. */
		int GroundDrawn = 0;
		/** Each model part's vertices' hash, by the part (a battle's, forgotten as the next one begins). */
		std::unordered_map<const void*, uint64> PartShapes;

		/**
		 * Whether a polygon is a cut-out (leaves, fences, grates; 08.12.2026): its own texels - the rectangle its corners'
		 * texels span in its page, first to last, as the game shows them through its CLUT - hold a transparent texel (0).
		 * Such a polygon is never drawn from a chart nor written to the ground's dump: a chart is opaque, its holes would
		 * show black. Kept per page view, its pictures' state and the rectangle (CutOuts; cleared at 64k answers).
		 */
		bool TexelsCutOut(const FVram& Vram, const FTexturePage& Page, const FClutPosition& Clut, const std::array<std::array<float, 2>, 4>& Texels, int Count)
		{
			// XENO_GROUND_CUTOUT=0 (for measurements): the rule off, every charted polygon from its chart as before.
			static const bool bOff = std::getenv("XENO_GROUND_CUTOUT") != nullptr && std::string(std::getenv("XENO_GROUND_CUTOUT")) == "0";
			if (bOff || Page.Y >= FVram::Height)
			{
				return false;
			}
			int U0 = 255, V0 = 255, U1 = 0, V1 = 0;
			for (int Corner = 0; Corner < Count; ++Corner)
			{
				const std::array<float, 2>& Texel = Texels[static_cast<std::size_t>(Corner)];
				U0 = std::min(U0, std::clamp(static_cast<int>(std::floor(Texel[0])), 0, 255));
				V0 = std::min(V0, std::clamp(static_cast<int>(std::floor(Texel[1])), 0, 255));
				U1 = std::max(U1, std::clamp(static_cast<int>(std::floor(Texel[0])), 0, 255));
				V1 = std::max(V1, std::clamp(static_cast<int>(std::floor(Texel[1])), 0, 255));
			}
			const uint32 View = PackTextureView(Page, Clut);
			const uint64 Key = (static_cast<uint64>(View) * 0x9E3779B97F4A7C15ull ^ static_cast<uint64>(PageState(Vram, View)) << 32)
				^ static_cast<uint64>(U0 | V0 << 8 | U1 << 16 | static_cast<uint32>(V1) << 24);
			if (const auto Found = CutOuts.find(Key); Found != CutOuts.end())
			{
				return Found->second;
			}
			bool bHole = false;
			for (int V = V0; !bHole && V <= V1; ++V)
			{
				for (int U = U0; !bHole && U <= U1; ++U)
				{
					uint16 Texel = 0;
					if (Page.Depth == ETextureDepth::Indexed4)
					{
						const uint16 Word = Vram.TexelAt(Page.X + (U >> 2), Page.Y + V);
						Texel = Vram.TexelAt(Clut.X + (Word >> ((U & 3) * 4) & 15), Clut.Y);
					}
					else if (Page.Depth == ETextureDepth::Indexed8)
					{
						const uint16 Word = Vram.TexelAt(Page.X + (U >> 1), Page.Y + V);
						Texel = Vram.TexelAt(Clut.X + (Word >> ((U & 1) * 8) & 255), Clut.Y);
					}
					else
					{
						Texel = Vram.TexelAt(Page.X + U, Page.Y + V);
					}
					bHole = Texel == 0;
				}
			}
			if (CutOuts.size() > 65536)
			{
				CutOuts.clear();
			}
			CutOuts.emplace(Key, bHole);
			return bHole;
		}
		std::unordered_map<uint64, bool> CutOuts;
		/** The last BuildWorld's polygons that had a chart but were drawn today's way as cut-outs (TexelsCutOut). */
		int GroundCutOut = 0;

		/** The chart a part's polygon is drawn from, if any, its page being as the chart was built from. */
		const FGround* FindGroundOf(uint64 Shape, int Slot, int Bone, int Number, const FVram& Vram, const FTexturePage& Page, const FClutPosition& Clut)
		{
			const auto Found = Grounds.Parts.find(std::make_tuple(Shape, Slot, Bone));
			if (Found == Grounds.Parts.end())
			{
				return nullptr;
			}
			uint64 Now = 0;
			bool bNowKnown = false;
			for (const FGroundPart& Variant : Found->second)
			{
				const auto Chart = Variant.ChartOf.find(Number);
				if (Chart == Variant.ChartOf.end())
				{
					continue;
				}
				if (const auto Built = Variant.PageOf.find(Number); Built != Variant.PageOf.end())
				{
					if (!bNowKnown)
					{
						const uint32 PageView = PackTextureView(Page, Clut);
						Now = Page.Y >= FVram::Height ? 0 : (static_cast<uint64>(PageView) << 32) | static_cast<uint64>(PageState(Vram, PageView));
						bNowKnown = true;
					}
					if (Built->second != Now)
					{
						continue;
					}
				}
				return &Variant.Charts[static_cast<std::size_t>(Chart->second)];
			}
			return nullptr;
		}

		const FGround* FindGround(const FBattleDrawnPart& Part, int Number, const FVram& Vram, const FTexturePage& Page, const FClutPosition& Clut)
		{
			if (Grounds.Parts.empty() || !Options.bHd || Pack.empty())
			{
				return nullptr;
			}
			auto [At, bNew] = PartShapes.try_emplace(Part.Part, 0);
			if (bNew)
			{
				At->second = Fnv64(Part.Part->Vertices.data(), Part.Part->Vertices.size() * sizeof(FGteVector));
			}
			return FindGroundOf(At->second, static_cast<int>(Part.Slot), static_cast<int>(Part.Bone), Number, Vram, Page, Clut);
		}

		/** The field's key of a model part (07.12.2026): its vertices and each primitive's kind, corners and texels (two parts
		 *  of one shape with other textures are two keys); the charts' slot of a field part is FieldGroundSlot. */
		static constexpr int FieldGroundSlot = -1;
		std::unordered_map<const void*, uint64> FieldShapes;
		int FieldShapesScene = -1;

		uint64 FieldShape(const FMdlPart& Part)
		{
			if (FieldShapesScene != SceneGeneration)
			{
				FieldShapesScene = SceneGeneration;
				FieldShapes.clear();
			}
			auto [At, bNew] = FieldShapes.try_emplace(&Part, 0);
			if (bNew)
			{
				uint64 Hash = Fnv64(Part.Vertices.data(), Part.Vertices.size() * sizeof(FGteVector));
				for (const FMdlPrimitive& Primitive : Part.Primitives)
				{
					const uint8 Kind = static_cast<uint8>(Primitive.Type);
					Hash = Fnv64(&Kind, 1, Hash);
					Hash = Fnv64(Primitive.Vertices.data(), sizeof(Primitive.Vertices), Hash);
					for (const FMdlUv& Uv : Primitive.Uvs)
					{
						const uint8 Pair[2] = {Uv.U, Uv.V};
						Hash = Fnv64(Pair, 2, Hash);
					}
				}
				At->second = Hash;
			}
			return At->second;
		}

		/**
		 * A polygon for the dump (XENO_GROUND_DUMP), once by its part's shape, slot, bone and its number; seen again with
		 * its page's pictures in another state, it is unstable and left out of the dump from then on.
		 */
		void NoteGround(const FVram& Vram, const FMdlPart& Part, const FMdlPrimitive& Primitive, uint64 Shape, int Slot, int Bone, int Number, int Count,
			const std::array<std::array<float, 2>, 4>& Texels, const FTexturePage& Page, const FClutPosition& Clut)
		{
			const uint32 PageView = PackTextureView(Page, Clut);
			if (Pack.empty() || Page.Y >= FVram::Height || PageState(Vram, PageView) == 0)
			{
				return;
			}
			// A cut-out (TexelsCutOut: a transparent texel among its own) is never drawn from a chart: not dumped.
			if (TexelsCutOut(Vram, Page, Clut, Texels, Count))
			{
				return;
			}
			char Key[32];
			std::snprintf(Key, sizeof(Key), "page:%08x-%08x", PageView, PageState(Vram, PageView));
			char Text[256];
			std::snprintf(Text, sizeof(Text), "%016llx-%d-%d-%d", static_cast<unsigned long long>(Shape), Slot, Bone, Number);
			if (const auto Seen = GroundDump.PageOf.find(Text); Seen != GroundDump.PageOf.end())
			{
				if (Seen->second != Key)
				{
					GroundDump.Unstable.insert(Text);
				}
				return;
			}
			const std::string Polygon = Text;
			GroundDump.PageOf.emplace(Polygon, Key);
			std::string Line;
			std::snprintf(Text, sizeof(Text), "{\"slot\":%d,\"bone\":%d,\"shape\":\"%016llx\",\"number\":%d,\"page\":\"%s\",\"depth\":%d,\"corners\":[", Slot, Bone,
				static_cast<unsigned long long>(Shape), Number, Key, static_cast<int>(Page.Depth));
			Line += Text;
			for (int Corner = 0; Corner < Count; ++Corner)
			{
				const FGteVector& At = Part.Vertices[Primitive.Vertices[static_cast<std::size_t>(Corner)]];
				std::snprintf(Text, sizeof(Text), "%s[%d,%d,%d,%g,%g]", Corner == 0 ? "" : ",", At[0], At[1], At[2], Texels[static_cast<std::size_t>(Corner)][0],
					Texels[static_cast<std::size_t>(Corner)][1]);
				Line += Text;
			}
			Line += "]}";
			GroundDump.Lines.emplace(Polygon, std::move(Line));
			GroundDump.Pages.insert(Key);
		}

		void NoteGroundPolygon(const FVram& Vram, const FBattleDrawnPart& Part, const FMdlPrimitive& Primitive, int Number, int Count,
			const std::array<std::array<float, 2>, 4>& Texels, const FTexturePage& Page, const FClutPosition& Clut)
		{
			NoteGround(Vram, *Part.Part, Primitive, Fnv64(Part.Part->Vertices.data(), Part.Part->Vertices.size() * sizeof(FGteVector)), static_cast<int>(Part.Slot),
				static_cast<int>(Part.Bone), Number, Count, Texels, Page, Clut);
		}

		/**
		 * A backdrop packet placed far behind where Screen puts it on the screen, raw textured in its window or its own
		 * texels, or a colour band (AddBackdropQuad).
		 */
		void AddBattleBackdropQuad(FCollector& Into, const FBattleShowFrame& Frame, const FVram& Vram, const FFieldBackdropQuad& Quad,
			const std::array<std::array<float, 2>, 4>& Screen, bool bSemi, const std::optional<std::array<int16, 4>>& Window, EBlendMode PageBlend)
		{
			constexpr float Depth = 65536.0f;
			const float Scale = Depth / BattleDistance;
			std::array<std::array<float, 3>, 4> View{};
			std::array<uint32, 4> Colors{};
			std::array<std::array<float, 2>, 4> Texels{};
			for (std::size_t Corner = 0; Corner < 4; ++Corner)
			{
				View[Corner] = {(Screen[Corner][0] - static_cast<float>(Frame.CentreX)) * Scale, (Screen[Corner][1] - static_cast<float>(Frame.CentreY)) * Scale, Depth};
				const std::size_t Tint = Quad.Kind == FFieldBackdropQuad::EKind::Graded ? Corner : 0;
				Colors[Corner] = static_cast<uint32>(Quad.Colors[Tint][0] | Quad.Colors[Tint][1] << 8 | Quad.Colors[Tint][2] << 16);
				Texels[Corner] = {static_cast<float>(Quad.Texels[Corner][0]), static_cast<float>(Quad.Texels[Corner][1])};
			}
			if (Dumping2D())
			{
				Dump("backdrop kind %d semi %d page %04x clut %04x window %s colour %02x%02x%02x screen", static_cast<int>(Quad.Kind), bSemi ? 1 : 0, Quad.TexturePage,
					Quad.Clut, Window ? "yes" : "no", Quad.Colors[0][0], Quad.Colors[0][1], Quad.Colors[0][2]);
				for (std::size_t Corner = 0; Corner < 4; ++Corner)
				{
					Dump(" (%.0f,%.0f uv %.0f,%.0f)", Screen[Corner][0], Screen[Corner][1], Texels[Corner][0], Texels[Corner][1]);
				}
				Dump("\n");
			}
			if (Quad.Kind != FFieldBackdropQuad::EKind::Textured)
			{
				PushBattleFlat(Into, View, 4, Colors, bSemi, PageBlend);
				return;
			}
			const FTexturePage Page = FTexturePage::FromAttribute(Quad.TexturePage);
			const FClutPosition Clut = FClutPosition::FromAttribute(Quad.Clut);
			if (!Window)
			{
				// Raw texels; the packet's texels run to the far column and row themselves.
				PushBattleTextured(Into, Vram, View, 4, Texels, Colors, Page, Clut, true, bSemi, false);
				return;
			}
			// Texels wrapping in a texture window (the floor dome's cells): from VRAM, the window in the shader.
			NextOrder();
			FLook Look;
			SetPage(Look, Page, Clut);
			Look.Flags = FlagRaw + (bSemi ? FlagSemi : 0.0f) + FlagWindow;
			Look.Order = CurrentOrder;
			const std::array<int16, 4>& Rectangle = *Window;
			Look.Clamp = {static_cast<float>(Rectangle[0]), static_cast<float>(Rectangle[1]), static_cast<float>(~(Rectangle[2] - 1) & 0xFF),
				static_cast<float>(~(Rectangle[3] - 1) & 0xFF)};
			std::array<FCorner, 4> Corners{};
			for (std::size_t Corner = 0; Corner < 4; ++Corner)
			{
				Corners[Corner].Pos = BattlePlace(View[Corner]);
				Corners[Corner].Color = Rgb(Colors[Corner]);
				Corners[Corner].U = Texels[Corner][0];
				Corners[Corner].V = Texels[Corner][1];
			}
			++FromVram;
			PushPrimitive(Into.Get(bSemi ? BlendOf(Page.Blend) : EBlend::Opaque, {}), Corners, 4, Look);
		}

		/** The stage's backdrop: the dome's packets, then the panoramas, the second first (AddBackdrop). */
		void AddBattleBackdrop(FCollector& Into, const FBattleShowFrame& Frame, const FVram& Vram)
		{
			// The bands reach a screen's width past either side, for a window wider than the original's screen.
			constexpr int32 Beyond = FieldBackdropWidth;
			std::optional<std::array<int16, 4>> Window;
			EBlendMode PageBlend = EBlendMode::Average;
			for (const FBattleDomePacket& Packet : Frame.Backdrop.Dome)
			{
				if (Packet.bDrawMode)
				{
					Window = Packet.Window[2] != 0 ? std::optional<std::array<int16, 4>>(Packet.Window) : std::nullopt;
					PageBlend = FTexturePage::FromAttribute(Packet.DrawPage).Blend;
					continue;
				}
				const FFieldBackdropQuad& Quad = Packet.Quad;
				std::array<std::array<float, 2>, 4> Screen{};
				for (std::size_t Corner = 0; Corner < 4; ++Corner)
				{
					Screen[Corner] = {static_cast<float>(Quad.Corners[Corner][0]), static_cast<float>(Quad.Corners[Corner][1])};
				}
				if (Quad.Kind == FFieldBackdropQuad::EKind::Textured)
				{
					PageBlend = FTexturePage::FromAttribute(Quad.TexturePage).Blend;
				}
				else
				{
					for (std::size_t Corner = 0; Corner < 4; ++Corner)
					{
						Screen[Corner][0] = Quad.Corners[Corner][0] == 0 ? static_cast<float>(-Beyond) : Screen[Corner][0] + static_cast<float>(Beyond);
					}
				}
				AddBattleBackdropQuad(Into, Frame, Vram, Quad, Screen, Packet.bSemiTransparent, Window, PageBlend);
			}
			for (std::size_t Slot = Frame.Backdrop.Panoramas.size(); Slot-- > 0;)
			{
				DrawFieldBackdrop(Frame.Backdrop.Panoramas[Slot], -Beyond, FieldBackdropWidth + Beyond, BackdropQuads);
				for (const FFieldBackdropQuad& Quad : BackdropQuads)
				{
					std::array<std::array<float, 2>, 4> Screen{};
					for (std::size_t Corner = 0; Corner < 4; ++Corner)
					{
						Screen[Corner] = {static_cast<float>(Quad.Corners[Corner][0]), static_cast<float>(Quad.Corners[Corner][1])};
					}
					AddBattleBackdropQuad(Into, Frame, Vram, Quad, Screen, false, std::nullopt, PageBlend);
				}
			}
		}

		/** One link of the frame's drawing order (not the fade's or the HUD's). */
		void AddBattleLink(FCollector& Into, const FBattleShowFrame& Frame, const FVram& Vram, const FBattleShowLink& Link)
		{
			if (Report != nullptr)
			{
				// What a frame report's notes say the drawing is of (a quad says more for itself).
				Report->Who = "battle link of kind " + std::to_string(static_cast<int>(Link.Kind)) + " #" + std::to_string(Link.Index);
			}
			switch (Link.Kind)
			{
			case EBattleShowLink::Quad:
				if (Link.Index < Frame.Quads.size()) AddBattleQuad(Into, Frame, Vram, Frame.Quads[Link.Index]);
				break;
			case EBattleShowLink::Triangle:
				if (Link.Index < Frame.Triangles.size()) AddBattleTriangle(Into, Frame.Triangles[Link.Index]);
				break;
			case EBattleShowLink::Object:
				if (Frame.Objects != nullptr && Link.Index < Frame.Objects->Links.size()) AddBattleObject(Into, Frame, Vram, Frame.Objects->Links[Link.Index]);
				break;
			case EBattleShowLink::Backdrop:
				AddBattleBackdrop(Into, Frame, Vram);
				break;
			case EBattleShowLink::Tile:
				if (Link.Index < Frame.Tiles.size()) AddBattleTile(Into, Frame, Frame.Tiles[Link.Index]);
				break;
			case EBattleShowLink::Line:
				if (Link.Index < Frame.Lines.size()) AddBattleLine(Into, Frame.Lines[Link.Index]);
				break;
			case EBattleShowLink::ScreenQuad:
				if (Link.Index < Frame.ScreenQuads.size()) AddBattleScreenQuad(Into, Frame, Vram, Frame.ScreenQuads[Link.Index]);
				break;
			case EBattleShowLink::ModelPolygon:
				if (Link.Index < Frame.ModelPolygons.size()) AddBattleModelPolygon(Into, Frame, Vram, Frame.ModelPolygons[Link.Index]);
				break;
			case EBattleShowLink::Fade:
			case EBattleShowLink::Hud:
				break;
			}
		}

		/**
		 * The share of the battle fade's colour drawn. An effect's adding fade - an attack's or an Ether's flash, the whole
		 * screen brightened for a few frames (FBattleShowFade::bFromEffect: its script's command CAh started it, mode 1 add
		 * or 3 add a quarter) - all of it, WeakFlashShare or none, as the player has them (BattleFlashes 2 / 1 / 0); every
		 * other fade (the battle's start from black, an escape, the result, an event's, any subtracting or halving one) all
		 * of it. Which fades: Weltall's own rule for its setting EBattleFlashes (DrawnFadeShare, BattleFrameDraw.cpp).
		 */
		static float FlashShareOf(const FBattleShowFade& Fade, int Level)
		{
			const float Share = DrawnFadeShare(Fade, Level <= 0 ? EBattleFlashes::Off : Level == 1 ? EBattleFlashes::Softer : EBattleFlashes::Original);
			return Share > 0.0f && Share < 1.0f ? WeakFlashShare : Share;
		}
		/**
		 * The weak flashes' share of the colour: a third, picked by eye against a half and a quarter (Weltall's "Softer") on
		 * frames of a hit, a Deathblow and a gear battle (out/flash): at a quarter a hit's flash barely shows on a bright
		 * field, at a half a dark scene still goes grey.
		 */
		static constexpr float WeakFlashShare = 1.0f / 3.0f;

		/** The fade layer: a tile from (-32, -32) to (320, 240), semi-transparent in its mode, over the whole display (BuildBattleFade). */
		void PushBattleFade(FCollector& Into, const FBattleShowFrame& Frame)
		{
			FLook Look;
			Look.Flags = FlagSemi;
			Look.Spans = 1.0f;
			// An effect's flash as the player has them (FlashShareOf; as made: the colour as it is).
			const float Share = FlashShareOf(Frame.Fade, BattleFlashes);
			std::array<uint8_t, 3> Colour{Frame.Fade.Color[0], Frame.Fade.Color[1], Frame.Fade.Color[2]};
			if (Share != 1.0f)
			{
				for (uint8_t& Channel : Colour)
				{
					Channel = static_cast<uint8_t>(std::lround(static_cast<float>(Channel) * Share));
				}
			}
			std::array<FCorner, 4> Corners{};
			for (std::size_t Corner = 0; Corner < 4; ++Corner)
			{
				Corners[Corner].Pos = {(Corner & 1) != 0 ? 320.0f : -32.0f, (Corner & 2) != 0 ? 240.0f : -32.0f, 0.0f};
				Corners[Corner].Color = Colour;
			}
			if (Report != nullptr)
			{
				Report->Who = "battle fade layer";
			}
			PushPrimitive(Into.Get(BlendOf(static_cast<EBlendMode>(Frame.Fade.Mode & 3)), {}), Corners, 4, Look);
			if (Dumping2D())
			{
				Dump("fade mode %d colour %02x%02x%02x effect %d share %g drawn %02x%02x%02x untextured corners (-32,-32)-(320,240)\n", static_cast<int>(Frame.Fade.Mode),
					Frame.Fade.Color[0], Frame.Fade.Color[1], Frame.Fade.Color[2], Frame.Fade.bFromEffect ? 1 : 0, Share, Colour[0], Colour[1], Colour[2]);
			}
		}

		/** The HUD's primitives as a 2D list, as the game draws them (BattleView.cpp: FMenuDrawBuilder, without the player's button pictures). */
		void PushBattleHud(FCollector& Into, const FBattleShowFrame& Frame, const FVram& Vram)
		{
			HudFrame.Primitives.assign(Frame.Hud.Primitives.begin(), Frame.Hud.Primitives.end());
			HudFrame.TextButtons.assign(Frame.Hud.TextButtons.begin(), Frame.Hud.TextButtons.end());
			HudFrame.Number = Frame.Step + 1;
			HudBuilder.Build(HudFrame, nullptr, 1.0f, HudList);
			PushDrawList(Into, Vram, HudList);
		}

		/**
		 * The field's panorama (FFieldFrame::Backdrop) as Weltall's renderer draws it (Rendering/FieldFrameGeometry.cpp,
		 * AddFieldBackdrop): its colour bands and strip over the screen's columns and a screen's width past either side, far
		 * behind anything the field draws, each corner where it projects onto its screen pixel; the strip's texels raw, run
		 * to the far column and row themselves. Unlit, at the far end of the depth (it is the first thing of its table entry).
		 */
		/**
		 * The sprites' spawned children's models (FFieldFrame::SpriteModels): each polygon the original draws (bDrawn), its
		 * corners through its model's matrix (model to view as the GTE drew it), its packet's code, page and CLUT, its
		 * colours (depth-cued in fog: its texels modulated even where the packet draws them raw), as Weltall's renderer
		 * draws them (Source/Weltall/Private/Rendering/FieldSpriteModelDraw.cpp); textured ones as the scenery (pages with
		 * the pack's pictures).
		 */
		void AddFieldSpriteModels(FCollector& Into, const FVram& Vram, const FFieldFrame& Frame)
		{
			const FFieldSpriteModelsFrame& Models = Frame.SpriteModels;
			for (const FFieldSpriteModelPolygon& Polygon : Models.Polygons)
			{
				if (!Polygon.bDrawn || Polygon.Model >= Models.Models.size())
				{
					continue;
				}
				const FMdlPrimitiveTraits Traits = MdlPrimitiveTraits(Polygon.Type);
				const int Count = Polygon.CornerCount == 4 ? 4 : 3;
				std::array<FCorner, 4> Corners{};
				for (std::size_t Corner = 0; Corner < static_cast<std::size_t>(Count); ++Corner)
				{
					Corners[Corner].Pos = ToGodot(ViewPoint(Models.Models[Polygon.Model].Matrix, Polygon.Corners[Corner]));
					Corners[Corner].Color = ColorOf(Polygon.Colors[Traits.bGouraud ? Corner : 0]);
					Corners[Corner].U = Polygon.Uvs[Corner].U;
					Corners[Corner].V = Polygon.Uvs[Corner].V;
				}
				const bool bSemi = (Polygon.Code & 2) != 0;
				const bool bRaw = (Polygon.Code & 1) != 0 && !Polygon.bFogged;
				const FTexturePage Page = FTexturePage::FromAttribute(Polygon.TexturePage);
				const FClutPosition Clut = FClutPosition::FromAttribute(Polygon.Clut);
				FLook Look;
				EBlend Blend = EBlend::Opaque;
				if (Traits.bTextured)
				{
					SetPage(Look, Page, Clut);
					Blend = bSemi ? BlendOf(Page.Blend) : EBlend::Opaque;
				}
				else if (bSemi)
				{
					Blend = EBlend::Average;
				}
				Look.Flags = (bRaw && Traits.bTextured ? FlagRaw : 0.0f) + (bSemi ? FlagSemi : 0.0f);
				if (Report != nullptr)
				{
					Report->Who = "sprite's child model " + std::to_string(Polygon.Model);
				}
				PushScenery(Into, Vram, Corners, Count, Look, Traits.bTextured, Page, Clut, Blend);
			}
		}

		/**
		 * What the field's gears draw (FFieldFrame::Gears): each entry of the frame's Order of kind Gear, as Weltall's renderer
		 * lays them out (Source/Weltall/Private/Rendering/FieldGearDraw.cpp): a bone's part polygon by its object's matrix
		 * (model to view as the GTE drew it, or its fine matrix), its packet's code and texture, the colours the tick lit it
		 * with; a floor shadow as the sprites' blob on a quad of the model's half-sizes; a cloth's triangle in the world
		 * (through the view) or in its placed model's space. Models as the scenery (pages with the pack's pictures), the
		 * shadow as the characters' shadows are (VRAM, subtractive).
		 */
		void AddFieldGears(FCollector& Into, const FVram& Vram, const FFieldFrame& Frame)
		{
			const FFieldGearsFrame& Gears = Frame.Gears;
			if (Gears.Items.size() != Gears.Objects.size())
			{
				return;
			}
			if (Report != nullptr)
			{
				Report->Who = "field gear";
			}
			// Each polygon's item: the layout gives each item its run of polygons.
			std::vector<int> ItemOf(Gears.Polygons.size(), -1);
			for (std::size_t Item = 0; Item < Gears.Items.size(); ++Item)
			{
				const FFieldGearLayoutItem& Laid = Gears.Items[Item];
				for (uint32 Number = 0; Number < Laid.PolygonCount && Laid.FirstPolygon + Number < ItemOf.size(); ++Number)
				{
					ItemOf[Laid.FirstPolygon + Number] = static_cast<int>(Item);
				}
			}
			for (const FFieldDrawItem& Entry : Frame.Order)
			{
				if (Entry.Kind != EFieldDrawKind::Gear)
				{
					continue;
				}
				if (Entry.Gear == EFieldGearDraw::Cloth)
				{
					if (Entry.Index >= Gears.Cloths.size())
					{
						continue;
					}
					const FGearDrawnClothTriangle& Triangle = Gears.Cloths[Entry.Index];
					const auto Space = std::find_if(Gears.ClothSpaces.begin(), Gears.ClothSpaces.end(),
						[&Triangle](const FFieldGearClothSpace& Placed) { return Placed.Slot == Triangle.Slot; });
					std::array<FCorner, 4> Corners{};
					for (std::size_t Corner = 0; Corner < 3; ++Corner)
					{
						const FGteVector& Point = Triangle.Points[Corner];
						const std::array<float, 3> At = Space != Gears.ClothSpaces.end()
							? Apply(Space->Space, Point[0], Point[1], Point[2]) : ViewPoint(Frame.View.View, Point);
						Corners[Corner].Pos = ToGodot(At);
						Corners[Corner].Color = ColorOf(Triangle.Colors[Corner]);
						Corners[Corner].U = Triangle.Uvs[Corner].U;
						Corners[Corner].V = Triangle.Uvs[Corner].V;
					}
					// A cloth's page and CLUT are made from its place: their high y bits are set only for one in the port's rows.
					const FTexturePage Page = FTexturePage::FromPortAttribute(Triangle.TexturePage);
					const FClutPosition Clut = FClutPosition::FromPortAttribute(Triangle.Clut);
					const bool bSemi = (GearClothCode & 2) != 0;
					FLook Look;
					SetPage(Look, Page, Clut);
					Look.Flags = ((GearClothCode & 1) != 0 ? FlagRaw : 0.0f) + (bSemi ? FlagSemi : 0.0f);
					PushScenery(Into, Vram, Corners, 3, Look, true, Page, Clut, bSemi ? BlendOf(Page.Blend) : EBlend::Opaque);
					continue;
				}
				if (Entry.Index >= ItemOf.size() || ItemOf[Entry.Index] < 0)
				{
					continue;
				}
				const FFieldGearLayoutItem& Laid = Gears.Items[static_cast<std::size_t>(ItemOf[Entry.Index])];
				const FFieldGearObject& Object = Gears.Objects[static_cast<std::size_t>(ItemOf[Entry.Index])];
				const FFieldGearPolygon& Polygon = Gears.Polygons[Entry.Index];
				const auto ToView = [&Object](const FGteVector& Point)
				{
					return Object.bFine ? Apply(Object.Fine, Point[0], Point[1], Point[2]) : ViewPoint(Object.Matrix, Point);
				};
				if (Laid.Packets == nullptr)
				{
					// The floor shadow: the sprites' blob on a quad of the model's half-sizes, on its floor (FieldGearShadow).
					using namespace FieldGearShadow;
					const int16 X = Laid.HalfWidth, Z = Laid.HalfDepth;
					const std::array<FGteVector, 4> Quad{{{X, 0, Z}, {static_cast<int16>(-X), 0, Z}, {X, 0, static_cast<int16>(-Z)},
						{static_cast<int16>(-X), 0, static_cast<int16>(-Z)}}};
					std::array<std::array<float, 3>, 4> Places{};
					for (std::size_t Corner = 0; Corner < 4; ++Corner)
					{
						Places[Corner] = ToGodot(ToView(Quad[Corner]));
					}
					const std::array<std::array<int16, 2>, 4> Texels{{{FirstTexel, FirstRow}, {LastTexel, FirstRow}, {FirstTexel, LastRow}, {LastTexel, LastRow}}};
					const FMdlColor& Shade = Polygon.Colors[0];
					PushViewQuadAt(Into, Vram, Places, Texels, TexturePage, Clut, false, static_cast<uint32>(Shade.R | Shade.G << 8 | Shade.B << 16),
						(Code & 1) != 0, (Code & 2) != 0, false, false);
					continue;
				}
				const FMdlPart& Part = *Laid.Part;
				const uint32 Number = Entry.Index - Laid.FirstPolygon;
				if (Number >= Part.Primitives.size())
				{
					continue;
				}
				const FMdlPrimitive& Primitive = Part.Primitives[Number];
				const FMdlPrimitiveTraits& Traits = Primitive.Traits();
				const uint8 Code = Laid.Packets->Packets[Number].Code;
				const FMdlTextureState& Texture = Laid.Packets->Textures[Number];
				std::array<FCorner, 4> Corners{};
				for (std::size_t Corner = 0; Corner < Traits.Corners; ++Corner)
				{
					Corners[Corner].Pos = ToGodot(ToView(Part.Vertices[Primitive.Vertices[Corner]]));
					Corners[Corner].Color = ColorOf(Polygon.Colors[Traits.bGouraud ? Corner : 0]);
					Corners[Corner].U = Primitive.Uvs[Corner].U;
					Corners[Corner].V = Primitive.Uvs[Corner].V;
				}
				const bool bSemi = (Code & 2) != 0;
				const FTexturePage Page = Laid.bPortRows ? FTexturePage::FromPortAttribute(Texture.TexturePage) : FTexturePage::FromAttribute(Texture.TexturePage);
				const FClutPosition Clut = Laid.bPortRows ? FClutPosition::FromPortAttribute(Texture.Clut) : FClutPosition::FromAttribute(Texture.Clut);
				FLook Look;
				EBlend Blend = EBlend::Opaque;
				if (Traits.bTextured)
				{
					SetPage(Look, Page, Clut);
					Blend = bSemi ? BlendOf(Page.Blend) : EBlend::Opaque;
				}
				else if (bSemi)
				{
					// The GPU blends an untextured one by the last textured page's mode, which is not tracked here: average (as the battle's).
					Blend = EBlend::Average;
				}
				Look.Flags = ((Code & 1) != 0 && Traits.bTextured ? FlagRaw : 0.0f) + (bSemi ? FlagSemi : 0.0f);
				PushScenery(Into, Vram, Corners, Traits.Corners, Look, Traits.bTextured, Page, Clut, Blend);
			}
		}

		void AddFieldBackdrop(FCollector& Into, const FVram& Vram, const FFieldFrame& Frame)
		{
			constexpr int32 Beyond = FieldBackdropWidth;
			constexpr float Depth = 65536.0f;
			DrawFieldBackdrop(Frame.Backdrop, -Beyond, FieldBackdropWidth + Beyond, BackdropQuads);
			const float Scale = Depth / static_cast<float>(std::max<uint16>(Frame.View.ProjectionDistance, 1));
			Into.bUnlit = true;
			for (const FFieldBackdropQuad& Quad : BackdropQuads)
			{
				FLook Look;
				std::array<FCorner, 4> Corners{};
				for (std::size_t Corner = 0; Corner < 4; ++Corner)
				{
					Corners[Corner].Pos = ToGodot({static_cast<float>(Quad.Corners[Corner][0] - FieldScreenCenterX) * Scale,
						static_cast<float>(Quad.Corners[Corner][1] - FieldScreenCenterY) * Scale, Depth});
					const std::size_t Tint = Quad.Kind == FFieldBackdropQuad::EKind::Graded ? Corner : 0;
					Corners[Corner].Color = {Quad.Colors[Tint][0], Quad.Colors[Tint][1], Quad.Colors[Tint][2]};
					Corners[Corner].U = Quad.Texels[Corner][0];
					Corners[Corner].V = Quad.Texels[Corner][1];
				}
				if (Quad.Kind != FFieldBackdropQuad::EKind::Textured)
				{
					PushPrimitive(Into.Get(EBlend::Opaque, {}), Corners, 4, Look);
					continue;
				}
				const FTexturePage Page = FTexturePage::FromAttribute(Quad.TexturePage);
				const FClutPosition Clut = FClutPosition::FromAttribute(Quad.Clut);
				SetPage(Look, Page, Clut);
				Look.Flags = FlagRaw;
				const float MinU = std::min(Corners[0].U, Corners[1].U), MaxU = std::max(Corners[0].U, Corners[1].U);
				const float MinV = std::min(Corners[0].V, Corners[2].V), MaxV = std::max(Corners[0].V, Corners[2].V);
				Look.Clamp = {MinU, MinV, std::max(MinU, MaxU - 1.0f), std::max(MinV, MaxV - 1.0f)};
				PushTextured(Into, FrameHits, Vram, EBlend::Opaque, Corners, 4, Look, Page, Clut, true, false, nullptr);
			}
			Into.bUnlit = false;
		}

		// ---- The World Map program's frame. Adapted from Weltall's own renderer (MIT): Source/Weltall/Private/Rendering/
		// WorldMapFrameDraw.cpp (the polygons, already in view space, in the order the GPU draws them; the projection about
		// the 216-line screen's centre, below its middle; the horizon's band cut where its texture window wraps; a one-sided
		// polygon's triangle dropped where it winds away from the eye; an untextured semi-transparent polygon blending as the
		// last textured one set the GPU, ScenePolygonOrder.cpp), Screens/WorldMapView.cpp (the minimap and the windows, the
		// fade over the scene's rows, the program's own fades over a picture). Drawn as the battle is: unlit, each polygon at
		// its place in the order (C1's w), the painter's order of the reference renderer's PaintersOrder. ----

		/** The world map's screen: 320 x 216, its centre below the middle. */
		static constexpr FScreenSize WorldMapScreen{320, 216};
		/** The last BuildWorld's world map polygons by what drew them (EWorldMapLayer), and the one-sided triangles it dropped. */
		std::array<int, 11> MapLayers{};
		int MapPolygons = 0, MapOneSidedDropped = 0;
		/** The key of the picture of the screen before the world map started (the display gives it as it gives the field's). */
		int MapScreenBefore = 0;
		/** The key of the picture of the screen before the battle running now (BattlePictureKey); 0 none. */
		int BattleScreenBefore = 0;
		/** The 2D lists pushed now are of a screen ListScale times as high as the one the layer is laid on (1: the same). */
		float ListScale = 1.0f;

		const FWorldMapProgram* WorldMap() const { return Loop ? Loop->WorldMap() : nullptr; }

		/** The map's latest frame, null before its first. */
		const FWorldMapFrame* MapFrame() const
		{
			const FWorldMapProgram* Map = WorldMap();
			return Map != nullptr ? Map->LatestFrame() : nullptr;
		}

		/** The picture of the screen before the world map started has a key of its own beside the field's counts of pictures. */
		static int MapPictureKey(uint32 ProgramRuns) { return 0x40000000 | static_cast<int>(ProgramRuns & 0xFFFFFF); }

		/**
		 * Lines: the screen the frame's form projects onto (the world map's 216, the arena's 218: main.gd's scene_lines);
		 * ColumnScale: the display's columns over the frame's (the arena's winner screen counts 640 across the same width).
		 */
		void BeginMapDrawing(const FWorldMapFrame& Frame, float Lines = static_cast<float>(WorldMapScreen.Height), float ColumnScale = 1.0f)
		{
			bBattleDrawing = true;
			bBattleToScreen = false;
			BattleWhole = BattleClipped = BattleBehind = 0;
			OrderCount = 0;
			CurrentOrder = 0.0f;
			BattleDistance = static_cast<float>(std::max<int32>(Frame.ProjectionDistance, 1));
			// The camera projects about the middle of the screen's lines (main.gd: scene_lines); the frame's centre lies
			// elsewhere (below the middle): each point moves across and down in proportion to its depth (PlaceWorldMapObjects).
			// Across, the frame's columns are scaled to the display's (its rows' x times ColumnScale, as there).
			BattleColumnScale = ColumnScale;
			BattleAcross = (static_cast<float>(Frame.ScreenCenterX) * ColumnScale - WorldMapScreen.Width / 2.0f) / BattleDistance;
			BattleLower = (static_cast<float>(Frame.ScreenCenterY) - Lines / 2.0f) / BattleDistance;
			MapLayers = {};
			MapPolygons = MapOneSidedDropped = 0;
			MapAnimatedPieces = MapAnimatedHd = 0;
		}

		/** A piece of a polygon as drawn: its corners, their texels, the texels it samples, whether its far edges lie one past them. */
		struct FMapPiece
		{
			std::array<std::array<float, 3>, 4> View{};
			std::array<std::array<float, 2>, 4> Texels{};
			std::array<float, 2> TexelMin{}, TexelMax{};
			bool bOnePast = false;
		};

		/**
		 * A quad whose texels repeat in a texture window across u (the horizon's band): cut where u wraps, each piece sampling
		 * within the window (WindowPieces, unscrolled: a tick's frame as it is). How many pieces.
		 */
		static int MapWindowPieces(const FWorldMapPolygon& Polygon, std::array<FMapPiece, 2>& Pieces)
		{
			const float Width = Polygon.WindowWidth;
			float Wrapped = std::fmod(Polygon.TexCoords[0][0], Width);
			if (Wrapped < 0.0f)
			{
				Wrapped += Width;
			}
			const float Across = Polygon.TexCoords[1][0] - Polygon.TexCoords[0][0];
			if (Across <= 0.0f)
			{
				return 0;
			}
			const float Split = std::clamp((Width - Wrapped) / Across, 0.0f, 1.0f);
			const auto Lerp = [](const std::array<float, 3>& A, const std::array<float, 3>& B, float T) {
				return std::array<float, 3>{A[0] + (B[0] - A[0]) * T, A[1] + (B[1] - A[1]) * T, A[2] + (B[2] - A[2]) * T};
			};
			const std::array<float, 3> Top = Lerp(Polygon.View[0], Polygon.View[1], Split);
			const std::array<float, 3> Bottom = Lerp(Polygon.View[2], Polygon.View[3], Split);
			const float V0 = Polygon.TexCoords[0][1], V1 = Polygon.TexCoords[2][1];
			Pieces[0] = {{Polygon.View[0], Top, Polygon.View[2], Bottom}, {{{Wrapped, V0}, {Width, V0}, {Wrapped, V1}, {Width, V1}}},
				{std::floor(Wrapped), static_cast<float>(Polygon.TexelMin[1])}, {Width - 1.0f, static_cast<float>(Polygon.TexelMax[1])}, true};
			if (Split >= 1.0f)
			{
				return 1;
			}
			const float Rest = Wrapped + Across - Width;
			Pieces[1] = {{Top, Polygon.View[1], Bottom, Polygon.View[3]}, {{{0.0f, V0}, {Rest, V0}, {0.0f, V1}, {Rest, V1}}},
				{0.0f, static_cast<float>(Polygon.TexelMin[1])}, {std::max(Rest - 1.0f, 0.0f), static_cast<float>(Polygon.TexelMax[1])}, true};
			return 2;
		}

		/** The last BuildWorld's scenery pieces whose texels the program animates, and of them those drawn from a picture of the pack. */
		int MapAnimatedPieces = 0, MapAnimatedHd = 0;

		/**
		 * XENO_WORLD_GROUND=<folder> (08.12.2026): the world map's terrain drawn from its ground's charts (tools/world_ground.py;
		 * its docstring's format: <folder>/<ground>/index.txt, a line per block "<row> <column> <picture> <mask> <key>",
		 * pictures under <folder>, a .bc7 beside a .png taken first). The ground is found at a scene's entry by its id
		 * (WorldGroundOf, as the dump named it). A terrain triangle's cell is found from its corners: the frame's view-space
		 * corners turned back through the frame's camera to the drawing's space (whose origin is the camera's target: a
		 * place's whole units less the target's), so world x = target x + x, world z (growing south) = target z - z. The
		 * cell's word must then give exactly the triangle's own page, palette bank and each corner's texels (CellTexels by
		 * the corner's place in the cell, the mirror bits with them); a triangle that does not, a dynamic cell (the block's
		 * mask: animated texels, cycling colours), a block without a chart and a chart still loading go today's way.
		 * Fog: the triangle's level (its CLUT row less 1B0h, 32 a bank) as the palettes mix it (MakeWorldMapFogPalettes:
		 * kept 1 - level / 32 of the colour, the rest the fog colour of the program's tables), given to the display in the
		 * vertex's C3: rgb the fog colour, w -(2 + level) (FLook::Area, -1 everywhere else on the 3D layer); main.gd mixes.
		 */
		struct FWorldCharts
		{
			std::string Root;
			/** The scene the charts are of (its data, its number, the program's run) and its ground ("" none). */
			const void* SceneData = nullptr;
			int SceneNumber = -1, Run = -1;
			std::string Ground;
			int BlocksX = 0, BlocksZ = 0;
			/** A block's chart (empty: none, every cell dynamic) and its dynamic cells, a row's bits each (bit c = column c). */
			struct FBlock
			{
				std::string Picture;
				std::array<uint16, 16> Mask{};
			};
			std::vector<FBlock> Blocks;
			std::array<float, 3> Fog{};
			/** The frame drawn: its camera turned back (view to the drawing's space), its target, and the terrain. */
			std::array<std::array<double, 3>, 3> Back{};
			std::array<double, 3> Shift{};
			int TargetX = 0, TargetZ = 0;
			const FWorldMapTerrain* Terrain = nullptr;
			/** The last BuildWorld's triangles (FFrameInfo::WorldChart*); of the dynamic ones, those drawn from VRAM smooth, and
			 *  of those the flat water cells drawn with a moving neighbour's tile. */
			int Drawn = 0, Dynamic = 0, Failed = 0, Waiting = 0, Smooth = 0, Borrowed = 0;
			/** Whether a tile (a word's page, bank, column and row) is one texel index throughout, by the scene's VRAM. */
			std::unordered_map<uint32, bool> Flat;

			FWorldCharts()
			{
				if (const char* Folder = std::getenv("XENO_WORLD_GROUND"); Folder != nullptr && *Folder != 0 && std::string(Folder) != "off")
				{
					Root = std::filesystem::path(Folder).generic_string();
				}
			}
		};
		FWorldCharts WorldCharts;

		/** A cell's corners' texels (north-west, north-east, south-west, south-east) by its word, u | v << 8 (WorldMapDrawing.cpp, CellTexels). */
		static std::array<uint16, 4> WorldCellTexels(uint32 Word)
		{
			const uint16 Base = static_cast<uint16>((Word >> 12 & 0xF0) | (Word >> 8 & 0xF000));
			constexpr uint16 Right = 0xF;
			constexpr uint16 Down = 0xF00;
			switch (Word >> 13 & 3)
			{
			case 0:
				return {Base, static_cast<uint16>(Base + Right), static_cast<uint16>(Base + Down), static_cast<uint16>(Base + Right + Down)};
			case 1:
				return {static_cast<uint16>(Base + Right), Base, static_cast<uint16>(Base + Right + Down), static_cast<uint16>(Base + Down)};
			case 2:
				return {static_cast<uint16>(Base + Down), static_cast<uint16>(Base + Right + Down), Base, static_cast<uint16>(Base + Right)};
			default:
				return {static_cast<uint16>(Base + Right + Down), static_cast<uint16>(Base + Down), static_cast<uint16>(Base + Right), Base};
			}
		}

		/** Whether a cell's tile (its word's page, column and row) is one 8-bit texel index throughout, in the scene's VRAM. */
		bool WorldTileFlat(const FVram& Vram, uint32 Word)
		{
			const uint32 Key = Word & 0xFF0700;
			const auto Found = WorldCharts.Flat.find(Key);
			if (Found != WorldCharts.Flat.end())
			{
				return Found->second;
			}
			const FTexturePage Page = FTexturePage::FromAttribute(WorldTerrainPages[Word >> 8 & 7]);
			const int U0 = static_cast<int>(Word >> 16 & 15) * 16, V0 = static_cast<int>(Word >> 20 & 15) * 16;
			const uint16 First = Vram.At(Page.X + U0 / 2, Page.Y + V0);
			bool bFlat = (First & 0xFF) == (First >> 8);
			for (int V = 0; bFlat && V < 16; ++V)
			{
				for (int Unit = 0; bFlat && Unit < 8; ++Unit)
				{
					bFlat = Vram.At(Page.X + U0 / 2 + Unit, Page.Y + V0 + V) == First;
				}
			}
			return WorldCharts.Flat.emplace(Key, bFlat).first->second;
		}

		/** XENO_WORLD_GROUND (FWorldCharts): before a world map frame is drawn, its scene's charts (read at a new scene) and its camera. */
		void FollowWorldCharts(const FWorldMapProgram& Map, const FWorldMapFrame& Frame)
		{
			FWorldCharts& Charts = WorldCharts;
			const FWorldMapScene& Scene = Map.Runtime().Scene();
			const int Number = Map.Runtime().Context().SceneNumber;
			if (&Scene != Charts.SceneData || Number != Charts.SceneNumber || MapScreenBefore != Charts.Run)
			{
				Charts.SceneData = &Scene;
				Charts.SceneNumber = Number;
				Charts.Run = MapScreenBefore;
				Charts.Blocks.clear();
				Charts.Ground.clear();
				Charts.Flat.clear();
				const FWorldMapDrawingTables* Tables = WorldTables();
				if (Tables != nullptr)
				{
					const auto Started = std::chrono::steady_clock::now();
					char Name[24];
					std::snprintf(Name, sizeof(Name), "%016llx", static_cast<unsigned long long>(WorldGroundOf(Map, *Tables, false).Hash));
					Charts.Ground = Name;
					Charts.BlocksX = Scene.Terrain.BlocksX();
					Charts.BlocksZ = Scene.Terrain.BlocksZ();
					Charts.Fog = {Tables->FogColor[0] / 255.0f, Tables->FogColor[1] / 255.0f, Tables->FogColor[2] / 255.0f};
					std::string IndexText;
					ReadPackText(Charts.Root + "/" + Name + "/index.txt", IndexText);
					std::istringstream Index(IndexText);
					std::vector<FWorldCharts::FBlock> Blocks(static_cast<std::size_t>(Charts.BlocksX * Charts.BlocksZ));
					int Charted = 0, Lines = 0;
					std::string Line;
					while (std::getline(Index, Line))
					{
						if (Line.empty() || Line[0] == '#')
						{
							continue;
						}
						std::istringstream Fields(Line);
						int Row = -1, Column = -1;
						std::string Picture, Mask;
						if (!(Fields >> Row >> Column >> Picture >> Mask) || Row < 0 || Row >= Charts.BlocksZ || Column < 0 || Column >= Charts.BlocksX || Mask.size() != 64)
						{
							continue;
						}
						++Lines;
						FWorldCharts::FBlock& Block = Blocks[static_cast<std::size_t>(Row * Charts.BlocksX + Column)];
						for (std::size_t CellRow = 0; CellRow < 16; ++CellRow)
						{
							Block.Mask[CellRow] = static_cast<uint16>(std::strtoul(Mask.substr(CellRow * 4, 4).c_str(), nullptr, 16));
						}
						if (Picture != "-")
						{
							std::string Path = Charts.Root + "/" + Picture;
							const std::string Packed = Path.substr(0, Path.size() - 4) + ".bc7";
							std::error_code Error;
							bool bInZip = false;
							const bool bPackedInZip = Path.size() > 4 && PackZipHasFile(Packed, bInZip);
							Block.Picture = bInZip ? (bPackedInZip ? Packed : Path)
								: Path.size() > 4 && std::filesystem::exists(std::filesystem::u8path(Packed), Error) ? Packed : Path;
							++Charted;
						}
					}
					if (Lines == Charts.BlocksX * Charts.BlocksZ)
					{
						Charts.Blocks = std::move(Blocks);
					}
					std::fprintf(stderr, "world ground: scene %d ground %s: %d blocks listed, %d charts%s (%.1f ms)\n", Number, Name, Lines, Charted,
						Charts.Blocks.empty() ? " - not drawn from charts" : "",
						std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - Started).count());
				}
			}
			// The camera turned back: view = M local / 4096 + T, so local = (M / 4096)^-1 (view - T).
			std::array<std::array<double, 3>, 3> M{};
			for (std::size_t Row = 0; Row < 3; ++Row)
			{
				for (std::size_t Column = 0; Column < 3; ++Column)
				{
					M[Row][Column] = Frame.Camera.M[Row][Column] / static_cast<double>(FGteMatrix::One);
				}
				Charts.Shift[Row] = Frame.Camera.T[Row];
			}
			const double Determinant = M[0][0] * (M[1][1] * M[2][2] - M[1][2] * M[2][1]) - M[0][1] * (M[1][0] * M[2][2] - M[1][2] * M[2][0])
				+ M[0][2] * (M[1][0] * M[2][1] - M[1][1] * M[2][0]);
			if (std::abs(Determinant) < 1e-9)
			{
				Charts.Terrain = nullptr;
				return;
			}
			for (std::size_t Row = 0; Row < 3; ++Row)
			{
				for (std::size_t Column = 0; Column < 3; ++Column)
				{
					const std::size_t R1 = (Column + 1) % 3, R2 = (Column + 2) % 3, C1 = (Row + 1) % 3, C2 = (Row + 2) % 3;
					Charts.Back[Row][Column] = (M[R1][C1] * M[R2][C2] - M[R1][C2] * M[R2][C1]) / Determinant;
				}
			}
			Charts.TargetX = Frame.TargetX;
			Charts.TargetZ = Frame.TargetZ;
			Charts.Terrain = &Scene.Terrain;
		}

		/**
		 * A terrain triangle drawn from its block's chart (FWorldCharts), true if it was; false: it goes today's way
		 * (counted as dynamic, failed or waiting).
		 */
		bool PushWorldChart(FCollector& Into, const FVram& Vram, const FWorldMapPolygon& Polygon, const FMapPiece& Piece, const FTexturePage& Page,
			const FClutPosition& TexelClut, std::array<FCorner, 4> Corners, int Count, const FLook& Look, EBlend Blend)
		{
			const std::array<std::array<float, 3>, 4>& View = Piece.View;
			FWorldCharts& Charts = WorldCharts;
			if (Charts.Terrain == nullptr)
			{
				return false;
			}
			if (Count != 3 || Polygon.bPortRows || Blend != EBlend::Opaque || !Polygon.bTextured)
			{
				++Charts.Failed;
				return false;
			}
			// The corners' world places (whole units; x east, z south), and the cell under their middle.
			std::array<double, 3> WorldX{}, WorldZ{};
			double MiddleX = 0.0, MiddleZ = 0.0;
			for (std::size_t Corner = 0; Corner < 3; ++Corner)
			{
				std::array<double, 3> Local{};
				for (std::size_t Row = 0; Row < 3; ++Row)
				{
					for (std::size_t Column = 0; Column < 3; ++Column)
					{
						Local[Row] += Charts.Back[Row][Column] * (View[Corner][Column] - Charts.Shift[Column]);
					}
				}
				WorldX[Corner] = Charts.TargetX + Local[0];
				WorldZ[Corner] = Charts.TargetZ - Local[2];
				MiddleX += WorldX[Corner] / 3.0;
				MiddleZ += WorldZ[Corner] / 3.0;
			}
			constexpr int CellSide = 128;
			const int CellX = static_cast<int>(std::floor(MiddleX / CellSide)), CellZ = static_cast<int>(std::floor(MiddleZ / CellSide));
			// Each corner's place in the cell: 0 or 1 across and down, within a tenth of a cell.
			std::array<int, 3> Across{}, Down{};
			for (std::size_t Corner = 0; Corner < 3; ++Corner)
			{
				const double FractionX = (WorldX[Corner] - CellX * CellSide) / CellSide, FractionZ = (WorldZ[Corner] - CellZ * CellSide) / CellSide;
				Across[Corner] = static_cast<int>(std::lround(FractionX));
				Down[Corner] = static_cast<int>(std::lround(FractionZ));
				if (Across[Corner] < 0 || Across[Corner] > 1 || Down[Corner] < 0 || Down[Corner] > 1 || std::abs(FractionX - Across[Corner]) > 0.1
					|| std::abs(FractionZ - Down[Corner]) > 0.1)
				{
					++Charts.Failed;
					return false;
				}
			}
			const int CellsX = Charts.BlocksX * 16, CellsZ = Charts.BlocksZ * 16;
			const int WrappedX = ((CellX % CellsX) + CellsX) % CellsX, WrappedZ = ((CellZ % CellsZ) + CellsZ) % CellsZ;
			const int BlockNumber = (WrappedZ >> 4) * Charts.BlocksX + (WrappedX >> 4);
			const int InX = WrappedX & 15, InZ = WrappedZ & 15;
			const uint32 Word = Charts.Terrain->VertexWord(BlockNumber, (InZ >= 8 ? 2 : 0) | (InX >= 8 ? 1 : 0), InX & 7, InZ & 7);
			// The check: the word's page, bank and each corner's texels are the triangle's own.
			const FClutPosition Clut = FClutPosition::FromAttribute(Polygon.Clut);
			const int Row = Clut.Y - WorldFogRow;
			bool bSame = Polygon.TexturePage == WorldTerrainPages[Word >> 8 & 7] && Clut.X == 0 && Row >= 0 && Row < 2 * WorldFogLevels
				&& Row / WorldFogLevels == static_cast<int>(Word >> 11 & 1);
			const std::array<uint16, 4> Texels = WorldCellTexels(Word);
			for (std::size_t Corner = 0; bSame && Corner < 3; ++Corner)
			{
				const uint16 Expected = Texels[static_cast<std::size_t>(Across[Corner] + 2 * Down[Corner])];
				bSame = Polygon.U[Corner] == (Expected & 0xFF) && Polygon.V[Corner] == (Expected >> 8);
			}
			if (!bSame)
			{
				++Charts.Failed;
				return false;
			}
			const FWorldCharts::FBlock& Block = Charts.Blocks[static_cast<std::size_t>(BlockNumber)];
			if (Block.Picture.empty() || (Block.Mask[static_cast<std::size_t>(InZ)] >> InX & 1) != 0)
			{
				++Charts.Dynamic;
				// A water cell whose tile is one flat colour (the water's mean: a hard dark square among the waves) beside
				// moving water: drawn as its first moving water neighbour's tile (north, west, south, east), alive with it
				// (tools/world_ground.py marks such a cell dynamic by the same rule, so the land is not blended toward it).
				uint32 Drawn = Word;
				if ((Word & 0x1000) != 0 && WorldTileFlat(Vram, Word))
				{
					constexpr std::array<std::array<int, 2>, 4> Sides{{{0, -1}, {-1, 0}, {0, 1}, {1, 0}}};
					for (const std::array<int, 2>& Side : Sides)
					{
						const int X = (WrappedX + Side[0] + CellsX) % CellsX, Z = (WrappedZ + Side[1] + CellsZ) % CellsZ;
						const int Number = (Z >> 4) * Charts.BlocksX + (X >> 4);
						const uint32 Other = Charts.Terrain->VertexWord(Number, ((Z & 15) >= 8 ? 2 : 0) | ((X & 15) >= 8 ? 1 : 0), X & 7, Z & 7);
						const bool bMoving = (Charts.Blocks[static_cast<std::size_t>(Number)].Mask[static_cast<std::size_t>(Z & 15)] >> (X & 15) & 1) != 0;
						if (bMoving && (Other & 0x1000) != 0 && (Other & 0xF00) == (Word & 0xF00) && !WorldTileFlat(Vram, Other))
						{
							Drawn = Other;
							++Charts.Borrowed;
							break;
						}
					}
				}
				// Where today's path draws it from VRAM (its texels animated, or its page without the pack's pictures): the
				// same texels, palette row and blend, its tile smooth (FlagTileSmooth). A page with pictures: today's way.
				const bool bAnimated = Drawn != Word || TexelsAnimated(Page, Piece);
				const bool bPictures = Options.bHd && !Pack.empty() && Page.Y < FVram::Height && PageState(Vram, PackTextureView(Page, TexelClut)) != 0;
				if (!bAnimated && bPictures)
				{
					return false;
				}
				const int BaseU = static_cast<int>(Drawn >> 12 & 0xF0), BaseV = static_cast<int>(Drawn >> 16 & 0xF0);
				const std::array<uint16, 4> DrawnTexels = WorldCellTexels(Drawn);
				for (std::size_t Corner = 0; Corner < 3; ++Corner)
				{
					const uint16 Texel = DrawnTexels[static_cast<std::size_t>(Across[Corner] + 2 * Down[Corner])];
					Corners[Corner].U = static_cast<float>((Texel & 0xFF) == BaseU + 15 ? BaseU + 16 : BaseU);
					Corners[Corner].V = static_cast<float>((Texel >> 8) == BaseV + 15 ? BaseV + 16 : BaseV);
				}
				FLook Smooth = Look;
				Smooth.Flags += FlagTileSmooth;
				Smooth.Clamp = {static_cast<float>(BaseU), static_cast<float>(BaseV), static_cast<float>(BaseU + 15), static_cast<float>(BaseV + 15)};
				MapAnimatedPieces += bAnimated ? 1 : 0;
				SceneryVram += bAnimated ? 0 : 1;
				++FromVram;
				++Charts.Smooth;
				PushPrimitive(Into.Get(Blend, {}), Corners, Count, Smooth);
				return true;
			}
			if (!IsReady(Block.Picture))
			{
				++Charts.Waiting;
				return false;
			}
			// The whole-tile mapping: the cell is 64 x 64 pixels of the block's 1024 (its sixteenth a side), a corner at its edge.
			for (std::size_t Corner = 0; Corner < 3; ++Corner)
			{
				Corners[Corner].U = static_cast<float>(InX + Across[Corner]) / 16.0f;
				Corners[Corner].V = static_cast<float>(InZ + Down[Corner]) / 16.0f;
			}
			FLook OnChart = Look;
			OnChart.Clamp = {0.0f, 0.0f, 1.0f, 1.0f};
			OnChart.Area = {Charts.Fog[0], Charts.Fog[1], Charts.Fog[2], -2.0f - static_cast<float>(Row % WorldFogLevels)};
			PushPrimitive(Into.Get(EBlend::Opaque, Block.Picture), Corners, Count, OnChart);
			++Charts.Drawn;
			++SceneryHd;
			return true;
		}

		/** Whether a piece's texels lie (partly) in a VRAM rectangle the program's animations have written (MapAnimated). */
		bool TexelsAnimated(const FTexturePage& Page, const FMapPiece& Piece) const
		{
			if (MapAnimated.empty() || Page.Y >= FVram::Height)
			{
				return false;
			}
			const int Per = TexelsPerUnit(Page.Depth);
			const int Left = Page.X + static_cast<int>(Piece.TexelMin[0]) / Per, Right = Page.X + static_cast<int>(Piece.TexelMax[0]) / Per;
			const int Top = Page.Y + static_cast<int>(Piece.TexelMin[1]), Bottom = Page.Y + static_cast<int>(Piece.TexelMax[1]);
			return std::any_of(MapAnimated.begin(), MapAnimated.end(), [&](const FVramRect& Rect) {
				return Rect.X <= Right && Left < Rect.X + Rect.Width && Rect.Y <= Bottom && Top < Rect.Y + Rect.Height;
			});
		}

		/** Whether a triangle (view space: x right, y down, z ahead) winds clockwise on the screen: it faces the eye (FieldScene.usf). */
		static bool FacesEye(const std::array<float, 3>& A, const std::array<float, 3>& B, const std::array<float, 3>& C)
		{
			const std::array<float, 3> Cross{B[1] * C[2] - B[2] * C[1], B[2] * C[0] - B[0] * C[2], B[0] * C[1] - B[1] * C[0]};
			return A[0] * Cross[0] + A[1] * Cross[1] + A[2] * Cross[2] > 0.0f;
		}

		/**
		 * One piece of a world map polygon (Count corners: 3, or a quad's 4) into the scene at the next place in the order:
		 * untextured (flat or a colour a corner), or textured by what drew it: a sprite's part through the pack's lookup
		 * (its packet's texels, which end at the last one, over its whole quad; as the field's sprites), a shadow from VRAM
		 * (the game's own, as the battle's), the terrain, the place models and the gears from the page with the pack's
		 * pictures laid in (as the field's scenery), the rest (trees, clouds, particles, the horizon's band, the arena's
		 * effects) through the pack's lookup by picture.
		 */
		void PushMapPiece(FCollector& Into, const FVram& Vram, const FWorldMapPolygon& Polygon, const FMapPiece& Piece, int Count, EBlendMode UntexturedBlend)
		{
			if (!InFront(Piece.View, Count))
			{
				return;
			}
			NextOrder();
			FLook Look;
			Look.Order = CurrentOrder;
			std::array<FCorner, 4> Corners{};
			for (int Corner = 0; Corner < Count; ++Corner)
			{
				const std::size_t At = static_cast<std::size_t>(Corner);
				const FDrawColor& Color = Polygon.Colors[Polygon.bGouraud ? At : 0];
				Corners[At].Pos = BattlePlace(Piece.View[At]);
				Corners[At].Color = {Color.R, Color.G, Color.B};
				Corners[At].U = Piece.Texels[At][0];
				Corners[At].V = Piece.Texels[At][1];
			}
			if (!Polygon.bTextured)
			{
				Look.Flags = Polygon.bSemiTransparent ? FlagSemi : 0.0f;
				PushPrimitive(Into.Get(Polygon.bSemiTransparent ? BlendOf(UntexturedBlend) : EBlend::Opaque, {}), Corners, Count, Look);
				return;
			}
			// A page and CLUT in VRAM's port rows are read with their high y bits.
			const FTexturePage Page = Polygon.bPortRows ? FTexturePage::FromPortAttribute(Polygon.TexturePage) : FTexturePage::FromAttribute(Polygon.TexturePage);
			const FClutPosition Clut = Polygon.bPortRows ? FClutPosition::FromPortAttribute(Polygon.Clut) : FClutPosition::FromAttribute(Polygon.Clut);
			SetPage(Look, Page, Clut);
			Look.Flags = (Polygon.bRaw ? FlagRaw : 0.0f) + (Polygon.bSemiTransparent ? FlagSemi : 0.0f);
			Look.Clamp = {Piece.TexelMin[0], Piece.TexelMin[1], Piece.TexelMax[0], Piece.TexelMax[1]};
			const EBlend Blend = Polygon.bSemiTransparent ? BlendOf(Page.Blend) : EBlend::Opaque;
			// The ground's charts (XENO_WORLD_GROUND, FWorldCharts): a terrain triangle of a charted cell from its block's chart.
			if (Polygon.Layer == EWorldMapLayer::Terrain && !WorldCharts.Blocks.empty() && PushWorldChart(Into, Vram, Polygon, Piece, Page, Clut, Corners, Count, Look, Blend))
			{
				return;
			}
			switch (Polygon.Layer)
			{
			case EWorldMapLayer::Sprite:
				PushTextured(Into, FrameHits, Vram, Blend, Corners, Count, Look, Page, Clut, Piece.bOnePast, true, nullptr, ETally::Sprite);
				return;
			case EWorldMapLayer::Shadow:
				++FromVram;
				PushPrimitive(Into.Get(Blend, {}), Corners, Count, Look);
				return;
			case EWorldMapLayer::Terrain:
			case EWorldMapLayer::Model:
			case EWorldMapLayer::Gear:
				if (TexelsAnimated(Page, Piece))
				{
					// Texels the program's animations write (the water's tiles): a page's picture would stand still. Looked up
					// upload by upload as Beetle names each frame, the pack has pictures of only some of the frames (measured on
					// the user's save: from 5 % to 83 % of these pieces by the frame), so the water would switch between the
					// pack's look and the original's as it animates; drawn from VRAM, it animates as the original does.
					// XENO_ANIMATED_PACK=1 looks them up (Beetle's way), for comparisons.
					++MapAnimatedPieces;
					static const bool bAnimatedPack = std::getenv("XENO_ANIMATED_PACK") != nullptr;
					if (bAnimatedPack)
					{
						const int Before = FromVram;
						PushTextured(Into, FrameHits, Vram, Blend, Corners, Count, Look, Page, Clut, Piece.bOnePast, false, nullptr, ETally::None, !Piece.bOnePast);
						MapAnimatedHd += FromVram == Before ? 1 : 0;
						return;
					}
					++FromVram;
					PushPrimitive(Into.Get(Blend, {}), Corners, Count, Look);
					return;
				}
				PushScenery(Into, Vram, Corners, Count, Look, true, Page, Clut, Blend);
				return;
			default:
				if (Page.Y >= FVram::Height)
				{
					++FromVram;
					PushPrimitive(Into.Get(Blend, {}), Corners, Count, Look);
					return;
				}
				PushTextured(Into, FrameHits, Vram, Blend, Corners, Count, Look, Page, Clut, Piece.bOnePast, false, nullptr, ETally::None, !Piece.bOnePast);
				return;
			}
		}

		/** A polygon of the frame: its pieces (the band's cut at the window), a one-sided polygon's triangles that face away left out. */
		void AddMapPolygon(FCollector& Into, const FVram& Vram, const FWorldMapPolygon& Polygon, EBlendMode UntexturedBlend)
		{
			++MapPolygons;
			++MapLayers[std::min<std::size_t>(static_cast<std::size_t>(Polygon.Layer), MapLayers.size() - 1)];
			std::array<FMapPiece, 2> Pieces;
			int PieceCount = 1;
			if (Polygon.WindowWidth != 0 && Polygon.CornerCount == 4)
			{
				PieceCount = MapWindowPieces(Polygon, Pieces);
			}
			else
			{
				// The packet's own texels, as the GPU interpolates them across the polygon (a sprite's part's end at its last texel).
				// It samples the texels the frame says it samples (TexelMin to TexelMax, inclusive; the reference renderer's
				// clamp, WorldMapFrameDraw.cpp SetTexels); where the packet's far edge lies past them (the arena's effect
				// sprites run edge to edge, U + size), the far edges are one past the last texel.
				FMapPiece& Piece = Pieces[0];
				Piece.View = Polygon.View;
				Piece.TexelMin = {static_cast<float>(Polygon.TexelMin[0]), static_cast<float>(Polygon.TexelMin[1])};
				Piece.TexelMax = {static_cast<float>(Polygon.TexelMax[0]), static_cast<float>(Polygon.TexelMax[1])};
				Piece.bOnePast = false;
				for (std::size_t Corner = 0; Corner < Polygon.CornerCount && Corner < 4; ++Corner)
				{
					Piece.Texels[Corner] = {static_cast<float>(Polygon.U[Corner]), static_cast<float>(Polygon.V[Corner])};
					Piece.bOnePast = Piece.bOnePast || Piece.Texels[Corner][0] > Piece.TexelMax[0] || Piece.Texels[Corner][1] > Piece.TexelMax[1];
				}
				if (Polygon.Layer == EWorldMapLayer::Sprite && Polygon.CornerCount == 4)
				{
					// A sprite's part: the PS1 shows its own texels, first to last (TexelMin to TexelMax), across its quad, mirrored or
					// not; the packet of a part mirrored on screen starts a column lower only because the GPU, stepping u down,
					// shows each texel a column on (WorldMapDrawing.cpp, DrawWorldMapSprite). As the field's sprites: the last
					// texel at the far edge (corners 1 and 3 far, 2 and 3 low).
					for (std::size_t Corner = 0; Corner < 4; ++Corner)
					{
						Piece.Texels[Corner] = {static_cast<float>((Corner & 1) != 0 ? Polygon.TexelMax[0] : Polygon.TexelMin[0]),
							static_cast<float>((Corner & 2) != 0 ? Polygon.TexelMax[1] : Polygon.TexelMin[1])};
					}
					Piece.TexelMin = {static_cast<float>(Polygon.TexelMin[0]), static_cast<float>(Polygon.TexelMin[1])};
					Piece.TexelMax = {static_cast<float>(Polygon.TexelMax[0]), static_cast<float>(Polygon.TexelMax[1])};
				}
			}
			const int Count = Polygon.CornerCount == 4 ? 4 : 3;
			for (int Index = 0; Index < PieceCount; ++Index)
			{
				const FMapPiece& Piece = Pieces[static_cast<std::size_t>(Index)];
				if (!Polygon.bOneSided)
				{
					PushMapPiece(Into, Vram, Polygon, Piece, Count, UntexturedBlend);
					continue;
				}
				// Its triangles as drawn, (0, 1, 2) and a quad's (1, 3, 2): each only where it faces the eye.
				const bool bFirst = FacesEye(Piece.View[0], Piece.View[1], Piece.View[2]);
				const bool bSecond = Count == 4 && FacesEye(Piece.View[1], Piece.View[3], Piece.View[2]);
				MapOneSidedDropped += (bFirst ? 0 : 1) + (Count == 4 && !bSecond ? 1 : 0);
				if (bFirst && (Count == 3 || bSecond))
				{
					PushMapPiece(Into, Vram, Polygon, Piece, Count, UntexturedBlend);
				}
				else if (bFirst || bSecond)
				{
					// One of a quad's triangles: its corners as a triangle of their own, in the same winding.
					const std::array<std::size_t, 3> Kept = bFirst ? std::array<std::size_t, 3>{0, 1, 2} : std::array<std::size_t, 3>{1, 3, 2};
					FMapPiece Triangle = Piece;
					for (std::size_t Corner = 0; Corner < 3; ++Corner)
					{
						Triangle.View[Corner] = Piece.View[Kept[Corner]];
						Triangle.Texels[Corner] = Piece.Texels[Kept[Corner]];
					}
					PushMapPiece(Into, Vram, Polygon, Triangle, 3, UntexturedBlend);
				}
			}
		}

		/** The frame's polygons in the GPU's order into the scene, projected onto Lines lines, its columns scaled by ColumnScale. */
		/** A world map sprite drawn as one whole picture (FindMapWholeFrames): the picture, its unit, the anchor's matrix and a part's depth. */
		struct FMapWhole
		{
			const FWholeFrame* Picture = nullptr;
			float Unit = 0.0f;
			FGteMatrix Matrix;
			float Z = 0.0f;
			bool bDrawn = false;
		};

		/**
		 * Whole frames on the world map (12.12.2026): the world map draws a sprite's parts as the field does
		 * (WorldMapDrawing.cpp, DrawWorldMapSprite: DrawSpriteParts through the sprite's matrix, which is its anchor's),
		 * so each sprite anchor's parts are turned back into the sprite's own quads - their corners out of view space
		 * through the inverse of the anchor's matrix, their texels as the packet's TexCoords hold them - and looked up
		 * by WholeFrameSignature as the field's are. A sprite with a part half-transparent, in a texture window or of a
		 * finer matrix is drawn from its parts.
		 */
		std::unordered_map<uint16, FMapWhole> FindMapWholeFrames(const FVram& Vram, const FWorldMapFrame& Frame)
		{
			std::unordered_map<uint16, FMapWhole> Found;
			if (WholeFrames.Frames.empty() || !Options.bHd || !Options.bHdSprites)
			{
				return Found;
			}
			std::unordered_map<uint16, std::vector<FSpriteQuad>> Quads;
			std::unordered_set<uint16> Refused;
			for (const FWorldMapPolygon& Polygon : Frame.Polygons)
			{
				if (Polygon.Layer != EWorldMapLayer::Sprite || Polygon.Anchor == FWorldMapPolygon::NoAnchor)
				{
					continue;
				}
				if (Polygon.Anchor >= Frame.Anchors.size() || Polygon.CornerCount != 4 || !Polygon.bTextured || Polygon.bSemiTransparent
					|| Polygon.WindowWidth != 0 || Frame.Anchors[Polygon.Anchor].bFine || Frame.Anchors[Polygon.Anchor].Kind() != EWorldMapAnchorKind::Sprite)
				{
					Refused.insert(Polygon.Anchor);
					continue;
				}
				const FGteMatrix& Matrix = Frame.Anchors[Polygon.Anchor].Matrix;
				// The inverse of the matrix's turn (its entries over One), to take the view corners back to the sprite's own.
				double M[3][3];
				for (int Row = 0; Row < 3; ++Row)
				{
					for (int Column = 0; Column < 3; ++Column)
					{
						M[Row][Column] = static_cast<double>(Matrix.M[Row][Column]) / FGteMatrix::One;
					}
				}
				const double Det = M[0][0] * (M[1][1] * M[2][2] - M[1][2] * M[2][1]) - M[0][1] * (M[1][0] * M[2][2] - M[1][2] * M[2][0])
					+ M[0][2] * (M[1][0] * M[2][1] - M[1][1] * M[2][0]);
				if (std::abs(Det) < 1e-9)
				{
					Refused.insert(Polygon.Anchor);
					continue;
				}
				double Inverse[3][3];
				for (int Row = 0; Row < 3; ++Row)
				{
					for (int Column = 0; Column < 3; ++Column)
					{
						const int R0 = (Column + 1) % 3, R1 = (Column + 2) % 3, C0 = (Row + 1) % 3, C1 = (Row + 2) % 3;
						Inverse[Row][Column] = (M[R0][C0] * M[R1][C1] - M[R0][C1] * M[R1][C0]) / Det;
					}
				}
				FSpriteQuad Quad;
				Quad.Matrix = Matrix;
				for (std::size_t Corner = 0; Corner < 4; ++Corner)
				{
					std::array<double, 3> Moved{};
					for (int Row = 0; Row < 3; ++Row)
					{
						Moved[static_cast<std::size_t>(Row)] = static_cast<double>(Polygon.View[Corner][static_cast<std::size_t>(Row)]) - static_cast<double>(Matrix.T[static_cast<std::size_t>(Row)]);
					}
					for (int Row = 0; Row < 3; ++Row)
					{
						const double Local = Inverse[Row][0] * Moved[0] + Inverse[Row][1] * Moved[1] + Inverse[Row][2] * Moved[2];
						Quad.Corners[Corner][static_cast<std::size_t>(Row)] = static_cast<int16>(std::lround(Local));
					}
				}
				Quad.U0 = static_cast<int16>(std::lround(Polygon.TexCoords[0][0]));
				Quad.U1 = static_cast<int16>(std::lround(Polygon.TexCoords[1][0]));
				Quad.V0 = static_cast<int16>(std::lround(Polygon.TexCoords[0][1]));
				Quad.V1 = static_cast<int16>(std::lround(Polygon.TexCoords[2][1]));
				Quad.TexturePage = Polygon.TexturePage;
				Quad.Clut = Polygon.Clut;
				Quad.ColorCode = (Polygon.bRaw ? 1u << 24 : 0u);
				Quads[Polygon.Anchor].push_back(Quad);
			}
			for (auto& [Anchor, List] : Quads)
			{
				if (Refused.count(Anchor) != 0 || List.empty())
				{
					continue;
				}
				std::vector<const FSpriteQuad*> Parts;
				Parts.reserve(List.size());
				for (const FSpriteQuad& Quad : List)
				{
					Parts.push_back(&Quad);
				}
				float Unit = 0.0f;
				const FWholeFrame* Picture = FindWholeFrame(Vram, Parts, Unit, [&] { return "world map sprite anchor " + std::to_string(Anchor); });
				if (Picture != nullptr)
				{
					Found[Anchor] = {Picture, Unit, List.front().Matrix, static_cast<float>(List.front().Corners[0][2]), false};
				}
			}
			return Found;
		}

		/** A world map sprite's whole picture (FindMapWholeFrames), drawn where its first part is drawn. */
		void PushMapWholeFrame(FCollector& Into, const FWorldMapPolygon& First, const FMapWhole& Whole)
		{
			const FWholeFrame& Picture = *Whole.Picture;
			std::array<std::array<float, 3>, 4> View{};
			for (std::size_t Corner = 0; Corner < 4; ++Corner)
			{
				const float X = static_cast<float>((Corner & 1) != 0 ? Picture.X1 : Picture.X0) * Whole.Unit;
				const float Y = static_cast<float>((Corner & 2) != 0 ? Picture.Y1 : Picture.Y0) * Whole.Unit;
				for (std::size_t Row = 0; Row < 3; ++Row)
				{
					View[Corner][Row] = (static_cast<float>(Whole.Matrix.M[Row][0]) * X + static_cast<float>(Whole.Matrix.M[Row][1]) * Y
						+ static_cast<float>(Whole.Matrix.M[Row][2]) * Whole.Z) / static_cast<float>(FGteMatrix::One) + static_cast<float>(Whole.Matrix.T[Row]);
				}
			}
			if (!InFront(View, 4))
			{
				return;
			}
			NextOrder();
			std::array<FCorner, 4> Quad{};
			for (std::size_t Corner = 0; Corner < 4; ++Corner)
			{
				Quad[Corner].Pos = BattlePlace(View[Corner]);
				Quad[Corner].Color = {First.Colors[0].R, First.Colors[0].G, First.Colors[0].B};
				Quad[Corner].U = ((Corner & 1) != 0) != Picture.bMirror ? 1.0f : 0.0f;
				Quad[Corner].V = (Corner & 2) != 0 ? 1.0f : 0.0f;
			}
			FLook Look;
			const FTexturePage Page = First.bPortRows ? FTexturePage::FromPortAttribute(First.TexturePage) : FTexturePage::FromAttribute(First.TexturePage);
			const FClutPosition Clut = First.bPortRows ? FClutPosition::FromPortAttribute(First.Clut) : FClutPosition::FromAttribute(First.Clut);
			SetPage(Look, Page, Clut);
			Look.Flags = First.bRaw ? FlagRaw : 0.0f;
			Look.Order = CurrentOrder;
			Look.Clamp = {0.0f, 0.0f, 1.0f, 1.0f};
			static const std::array<float, 3> Facing{0.0f, 0.5f, 0.866f};
			PushPrimitive(Into.Get(EBlend::Opaque, Picture.Picture), Quad, 4, Look, &Facing);
			++WholeFramesDrawn;
			if (Dumping2D())
			{
				Dump("whole frame world map sprite: %s%s\n", Picture.Picture.c_str(), Picture.bMirror ? " mirrored" : "");
			}
		}

		void AddMapScene(FCollector& Into, const FVram& Vram, const FWorldMapFrame& Frame, float Lines = static_cast<float>(WorldMapScreen.Height),
			float ColumnScale = 1.0f)
		{
			BeginMapDrawing(Frame, Lines, ColumnScale);
			std::unordered_map<uint16, FMapWhole> Whole = FindMapWholeFrames(Vram, Frame);
			// An untextured semi-transparent polygon blends as the last textured one drawn before it set the GPU.
			EBlendMode Current = EBlendMode::Average;
			for (const FWorldMapPolygon& Polygon : Frame.Polygons)
			{
				if (Polygon.Layer == EWorldMapLayer::Sprite && !Whole.empty())
				{
					const auto At = Whole.find(Polygon.Anchor);
					if (At != Whole.end())
					{
						if (!At->second.bDrawn)
						{
							At->second.bDrawn = true;
							PushMapWholeFrame(Into, Polygon, At->second);
						}
						continue;
					}
				}
				if (Polygon.bTextured)
				{
					Current = (Polygon.bPortRows ? FTexturePage::FromPortAttribute(Polygon.TexturePage) : FTexturePage::FromAttribute(Polygon.TexturePage)).Blend;
				}
				if (Report != nullptr)
				{
					// Terrain, sky, horizon, sprite, model, shadow, billboard, cloud, particle, gear, effect (FFrameInfo::MapLayers).
					Report->Who = "map polygon of layer " + std::to_string(static_cast<int>(Polygon.Layer));
				}
				AddMapPolygon(Into, Vram, Polygon, Current);
			}
			EndBattleDrawing();
		}

		/**
		 * A grey drawn over the whole display, the GPU subtracting it from what lies below (Blend 2) or adding it (1): one of
		 * the program's own fades over its picture (FWorldMapFadeFrame), across the picture's rows.
		 */
		/** XENO_FLASH_COUNT: an untextured semi-transparent 2D primitive over at least 95 % of its screen, counted (FFlashCount). */
		void CountFullScreen(int Mode, const std::array<FCorner, 4>& Corners, std::size_t Count, float Width, float Height)
		{
			if (!bCountLayer)
			{
				return;
			}
			float Left = 1e9f, Top = 1e9f, Right = -1e9f, Bottom = -1e9f;
			for (std::size_t Corner = 0; Corner < Count; ++Corner)
			{
				Left = std::min(Left, Corners[Corner].Pos[0]);
				Right = std::max(Right, Corners[Corner].Pos[0]);
				Top = std::min(Top, Corners[Corner].Pos[1]);
				Bottom = std::max(Bottom, Corners[Corner].Pos[1]);
			}
			const float Covered = std::max(0.0f, std::min(Right, Width) - std::max(Left, 0.0f)) * std::max(0.0f, std::min(Bottom, Height) - std::max(Top, 0.0f));
			if (Covered < 0.95f * Width * Height)
			{
				return;
			}
			const char* What = RunningMenu() != nullptr ? "menu" : Battle() != nullptr ? "battle" : Battling() != nullptr ? "arena" : WorldMap() != nullptr ? "world map"
				: Field() != nullptr ? "field" : "other";
			++FlashCount.Layers[std::string(What) + " mode " + std::to_string(Mode)];
		}

		void PushMapDarkening(FCollector& Into, int32 Level, int32 Blend)
		{
			const uint8 Clamped = static_cast<uint8>(std::clamp(Level, 0, 255));
			FLook Look;
			Look.Flags = FlagSemi;
			Look.Spans = 1.0f;
			std::array<FCorner, 4> Corners{};
			for (std::size_t Corner = 0; Corner < 4; ++Corner)
			{
				Corners[Corner].Pos = {(Corner & 1) != 0 ? static_cast<float>(WorldMapScreen.Width) : 0.0f, (Corner & 2) != 0 ? static_cast<float>(WorldMapScreen.Height) : 0.0f, 0.0f};
				Corners[Corner].Color = {Clamped, Clamped, Clamped};
			}
			Mix(static_cast<uint32>(Clamped) | static_cast<uint32>(Blend) << 8);
			++ScreenPrimitives;
			CountFullScreen(Blend & 3, Corners, 4, static_cast<float>(WorldMapScreen.Width), static_cast<float>(WorldMapScreen.Height));
			PushPrimitive(Into.Get(BlendOf(static_cast<EBlendMode>(Blend & 3)), {}), Corners, 4, Look);
		}

		/** The screen before the world map started, over the whole display, as the display showed it (once it has given it). */
		bool PushMapScreenBefore(FCollector& Into)
		{
			if (ScreenPictures.count(MapScreenBefore) == 0)
			{
				return false;
			}
			FLook Look;
			Look.Spans = 1.0f;
			std::array<FCorner, 4> Corners{};
			for (std::size_t Corner = 0; Corner < 4; ++Corner)
			{
				Corners[Corner].Pos = {(Corner & 1) != 0 ? static_cast<float>(WorldMapScreen.Width) : 0.0f, (Corner & 2) != 0 ? static_cast<float>(WorldMapScreen.Height) : 0.0f, 0.0f};
				Corners[Corner].U = (Corner & 1) != 0 ? 1.0f : 0.0f;
				Corners[Corner].V = (Corner & 2) != 0 ? 1.0f : 0.0f;
			}
			Mix(static_cast<uint32>(MapScreenBefore));
			++ScreenPrimitives;
			PushPrimitive(Into.Get(EBlend::Opaque, "cover:"), Corners, 4, Look);
			return true;
		}

		/** For comparisons: XENO_WITHOUT_T7=1 draws as before 13.11's task 7 (no gears, children's models, battle transition, screen wave). */
		static bool WithoutTask7()
		{
			static const bool bWithout = std::getenv("XENO_WITHOUT_T7") != nullptr;
			return bWithout;
		}

		/** The picture of the screen before a battle has a key of its own beside the field's counts of pictures and the world map's. */
		static int BattlePictureKey(uint32 ProgramRuns) { return 0x20000000 | static_cast<int>(ProgramRuns & 0xFFFFFF); }
		/** The window's size the last picture of the screen was taken at: its game screen is scaled to the height, centred across. */
		int PictureWidth = 0, PictureHeight = 0;

		/**
		 * A battle's opening transition (FBattleRuntime::DefaultTransition / SetupTransition), as Weltall's display draws it
		 * (Source/Weltall/Private/Rendering/BattleTransitionRendering.cpp, Screens/BattleView.cpp): the screen cleared to the
		 * transition's background, then its triangles, far entries first and within an entry the last linked first, each
		 * corner where the transitions' own projection puts it (centre 160, 112, distance 512) and showing the pixel of the
		 * picture of the screen before the battle it names, shaded by its colour (128 leaves it as it is). The default
		 * transition's shards are opaque; a setup's mesh adds (kind 1, 4) or averages (2, 3) over black. Triangles past the
		 * screen's sides are the wings Weltall makes for a wide display. False when there is no transition or no picture.
		 */
		bool PushBattleTransition(FCollector& Into, const FBattleGameProgram& Fight)
		{
			const FBattleRuntime& Runtime = Fight.Runtime();
			const FBattleDefaultTransition* Shatter = Runtime.DefaultTransition();
			const FBattleScreenMesh* Mesh = Runtime.SetupTransition();
			if (Shatter == nullptr && Mesh == nullptr)
			{
				return false;
			}
			struct FDrawn
			{
				std::array<std::array<float, 2>, 3> Corners{};
				std::array<std::array<int32, 2>, 3> Pixels{};
				std::array<uint8, 3> Shades{};
				int32 Entry = -1;
			};
			std::vector<FDrawn> Triangles;
			const auto Project = [](const FGteMatrix& Matrix, const FGteVector& Corner, std::array<float, 2>& Screen)
			{
				const std::array<float, 3> View = ViewPoint(Matrix, Corner);
				const float Scale = static_cast<float>(FBattleShatter::ProjectionDistance) / std::max(View[2], 1.0f);
				Screen = {View[0] * Scale + FBattleShatter::ScreenCentreX, View[1] * Scale + FBattleShatter::ScreenCentreY};
				return View[2] >= 1.0f;
			};
			uint8 Background = 0;
			EBlend Blend = EBlend::Opaque;
			if (Shatter != nullptr)
			{
				const std::size_t Buffer = static_cast<std::size_t>(Shatter->Buffer());
				for (int32 Side = 0; Side < FBattleShatter::Sides; ++Side)
				{
					for (int32 Row = 0; Row < FBattleShatter::Rows; ++Row)
					{
						for (int32 Column = FBattleShatterWings::FirstColumn; Column < FBattleShatterWings::EndColumn; ++Column)
						{
							const bool bWing = Column < 0 || Column >= FBattleShatter::Columns;
							const FBattleScreenShard& Shard = bWing ? Shatter->Wings().Shard(Side, Row, Column) : Shatter->Shatter().Shard(Side, Row, Column);
							FDrawn& Drawn = Triangles.emplace_back();
							Drawn.Pixels = FBattleShatter::PicturePixels(Side, Row, Column);
							const FGteMatrix Matrix = FBattleShatter::DrawMatrix(Shard);
							bool bOnScreen = Shard.Position[2] > FBattleShatter::NearestDrawn;
							for (std::size_t Corner = 0; Corner < 3; ++Corner)
							{
								bOnScreen &= Project(Matrix, FBattleShatter::Corners[static_cast<std::size_t>(Side)][Corner], Drawn.Corners[Corner]);
								Drawn.Shades[Corner] = Shard.Colors[Buffer][0];
							}
							Drawn.Entry = bOnScreen ? FBattleShatter::DrawEntry(Shard, Side) : -1;
						}
					}
				}
				Background = Shatter->Backgrounds()[Buffer][0];
			}
			else
			{
				std::vector<FBattleMeshTriangle> Made;
				Mesh->Draw(Runtime.TransitionBuffer(), -Mesh->WingColumns(), Mesh->Columns() + Mesh->WingColumns(), Made);
				for (const FBattleMeshTriangle& Triangle : Made)
				{
					FDrawn& Drawn = Triangles.emplace_back();
					const FBattleMeshLink Link = Mesh->Link(Triangle);
					bool bOnScreen = Link.bLinked;
					for (std::size_t Corner = 0; Corner < 3; ++Corner)
					{
						bOnScreen &= Project(Triangle.Matrix, Triangle.Corners[Corner], Drawn.Corners[Corner]);
						Drawn.Pixels[Corner] = Triangle.Pixels[Corner];
						Drawn.Shades[Corner] = Triangle.Colors[Corner];
					}
					Drawn.Entry = bOnScreen ? Link.Entry : -1;
				}
				Blend = Mesh->Blend() == EBlendMode::Add ? EBlend::Add : EBlend::Average;
			}
			// The screen cleared to the background, across the whole display.
			{
				FLook Look;
				Look.Spans = 1.0f;
				Look.Depth = 3.0f;
				std::array<FCorner, 4> Corners{};
				for (std::size_t Corner = 0; Corner < 4; ++Corner)
				{
					Corners[Corner].Pos = {(Corner & 1) != 0 ? static_cast<float>(MenuScreenSize.Width) : 0.0f,
						(Corner & 2) != 0 ? static_cast<float>(MenuScreenSize.Height) : 0.0f, 0.0f};
					Corners[Corner].Color = {Background, Background, Background};
				}
				Mix(Background);
				++ScreenPrimitives;
				PushPrimitive(Into.Get(EBlend::Opaque, {}), Corners, 4, Look);
			}
			if (ScreenPictures.count(BattleScreenBefore) == 0 || PictureWidth <= 0 || PictureHeight <= 0)
			{
				return true;
			}
			// The far entries first; within an entry, the triangle linked last.
			std::vector<std::size_t> Order;
			for (std::size_t Index = Triangles.size(); Index-- > 0;)
			{
				if (Triangles[Index].Entry >= 0)
				{
					Order.push_back(Index);
				}
			}
			std::stable_sort(Order.begin(), Order.end(), [&Triangles](std::size_t A, std::size_t B) { return Triangles[A].Entry > Triangles[B].Entry; });
			// The picture is the window as shown: the game screen scaled to its height and centred across.
			const float Scale = static_cast<float>(PictureHeight) / MenuScreenSize.Height;
			FLook Look;
			Look.Flags = Blend != EBlend::Opaque ? FlagSemi : 0.0f;
			FMeshBuffers& Out = Into.Get(Blend, "cover:");
			for (const std::size_t Index : Order)
			{
				const FDrawn& Drawn = Triangles[Index];
				std::array<FCorner, 4> Corners{};
				for (std::size_t Corner = 0; Corner < 3; ++Corner)
				{
					Corners[Corner].Pos = {Drawn.Corners[Corner][0], Drawn.Corners[Corner][1], 0.0f};
					Corners[Corner].Color = {Drawn.Shades[Corner], Drawn.Shades[Corner], Drawn.Shades[Corner]};
					Corners[Corner].U = (PictureWidth * 0.5f + (static_cast<float>(Drawn.Pixels[Corner][0]) - MenuScreenSize.Width * 0.5f) * Scale) / PictureWidth;
					Corners[Corner].V = static_cast<float>(Drawn.Pixels[Corner][1]) / MenuScreenSize.Height;
				}
				Mix(static_cast<uint32>(Drawn.Corners[0][0] * 16.0f) ^ static_cast<uint32>(Drawn.Corners[0][1] * 16.0f) << 12 ^ Drawn.Shades[0]);
				++ScreenPrimitives;
				PushPrimitive(Out, Corners, 3, Look);
			}
			return true;
		}

		/** The frame's 2D lists: the minimap and the windows in the screen's place, then its fade over the scene's rows. */
		void PushMapLayers(FCollector& Into, const FVram& Vram, const FWorldMapFrame& Frame)
		{
			PushDrawList(Into, Vram, Frame.Minimap);
			PushDrawList(Into, Vram, Frame.Windows);
			bListSpans = true;
			PushDrawList(Into, Vram, Frame.Screen);
			bListSpans = false;
		}
		/** The 2D primitives pushed now are drawn across the display's whole width (the world map's fade over the scene's rows). */
		bool bListSpans = false;
		/** The VRAM rectangles the program's texture animations have written since its run began (palettes and tiles). */
		std::vector<FVramRect> MapAnimated;

		/** After a frame of the world map: the rectangles its animations wrote, gathered. */
		void FollowMapAnimations(const FWorldMapProgram& Map)
		{
			for (const FVramImage& Upload : Map.Drawing().AnimatedUploads())
			{
				const auto Same = [&Upload](const FVramRect& Rect) {
					return Rect.X == Upload.Rect.X && Rect.Y == Upload.Rect.Y && Rect.Width == Upload.Rect.Width && Rect.Height == Upload.Rect.Height;
				};
				if (std::none_of(MapAnimated.begin(), MapAnimated.end(), Same))
				{
					MapAnimated.push_back(Upload.Rect);
				}
				AuditAnimatedUpload(Map.Drawing().Vram(), Upload);
			}
		}

		/**
		 * XENO_ANIMATED_AUDIT=<file> (for checks): each world map tile animation's upload as it is made, looked up in the pack
		 * under each terrain page holding it and each fog row's palette (Beetle's names: the upload's units, the palette as
		 * VRAM holds it, or its reduced range); a line per upload seen with a new palette state: the rectangle, the units'
		 * CRC, the page, and how many of the 64 rows have a picture (and which).
		 */
		void AuditAnimatedUpload(const FVram& Vram, const FVramImage& Upload)
		{
			static std::FILE* Audit = [] {
				const char* Path = std::getenv("XENO_ANIMATED_AUDIT");
				return Path != nullptr && *Path != 0 ? std::fopen(Path, "w") : nullptr;
			}();
			if (Audit == nullptr || Pack.empty())
			{
				return;
			}
			const uint32 Units = Crc32OfUnits(Upload.Units);
			for (const uint16 Attribute : WorldTerrainPages)
			{
				const FTexturePage Page = FTexturePage::FromAttribute(Attribute);
				if (Upload.Rect.X < Page.X || Upload.Rect.X >= Page.X + 64 * (1 << static_cast<int>(Page.Depth)) || Upload.Rect.Y < Page.Y || Upload.Rect.Y >= Page.Y + 256)
				{
					continue;
				}
				uint64 Found = 0;
				uint32 PaletteState = 2166136261u;
				int Parts = 0;
				for (int Row = 0; Row < 2 * WorldFogLevels; ++Row)
				{
					const uint32 View = PackTextureView(Page, FClutPosition{0, WorldFogRow + Row});
					for (const FBeetleTexturePart& Part : BeetleTextureParts(Vram, WholePage(View)))
					{
						if (Part.Upload != Units)
						{
							continue;
						}
						Parts += Row == 0 ? 1 : 0;
						PaletteState = (PaletteState ^ Part.Palette) * 16777619u;
						if (InPack(PackKey(Part.Upload, Part.Palette)) != nullptr || InPack(PackKey(Part.Upload, Part.ReducedPalette)) != nullptr)
						{
							Found |= 1ull << Row;
						}
					}
				}
				const uint64 Seen = static_cast<uint64>(Units) << 32 ^ PaletteState ^ static_cast<uint64>(Attribute) << 20;
				if (!AuditedUploads.insert(Seen).second)
				{
					continue;
				}
				std::fprintf(Audit, "%d,%d,%d,%d,%08x,%02x,%d,%d,%016llx\n", Upload.Rect.X, Upload.Rect.Y, Upload.Rect.Width, Upload.Rect.Height, Units,
					Attribute, Parts, std::popcount(Found), static_cast<unsigned long long>(Found));
				std::fflush(Audit);
			}
		}
		std::unordered_set<uint64> AuditedUploads;

		// ---- The Battling program (the gear arena). Its frame is in the world map's form (Battling/BattlingDrawing.h: "the
		// same renderer draws both"), drawn as Weltall's own view of it draws it (MIT): Source/Weltall/Private/Screens/
		// BattlingView.cpp, Capture: the scene through the world map's frame drawing (Rendering/WorldMapFrameDraw.cpp) on
		// the arena's 218 lines, its columns scaled by 320 / the frame's columns, over the frame's clear colour as the GPU
		// fills it; the 2D layer through FMenuDrawBuilder on a screen of the frame's columns by 218 lines, fitted in the
		// display's middle as the world map's; a paused frame's 2D layer over the picture the pause captured. ----

		static constexpr FScreenSize BattlingScreen{static_cast<int16>(FBattlingFrame::ScreenWidth), static_cast<int16>(FBattlingFrame::ScreenHeight)};
		FMenuDrawBuilder ArenaBuilder;
		FMenuFrame ArenaFrame;
		FDrawList ArenaList;
		/** The 2D primitives pushed now are of a screen whose columns are this many of the display's (the winner screen's 640: 1/2). */
		float ListColumnScale = 1.0f;

		const FBattlingGameProgram* Battling() const { return Loop ? Loop->Battling() : nullptr; }

		/** The frame whose scene shows: a paused frame's picture (the frame on the screen as the pause opened), else the latest. */
		const FBattlingFrame* ArenaSceneFrame() const
		{
			const FBattlingGameProgram* Arena = Battling();
			const FBattlingFrame* Latest = Arena != nullptr ? Arena->LatestFrame() : nullptr;
			if (Latest != nullptr && Latest->PictureBlurs > 0 && Arena->PausedPicture() != nullptr)
			{
				return Arena->PausedPicture();
			}
			return Latest;
		}

		/** The display's columns over a frame's: the winner screen's 640 span the bout's 320. */
		static float ArenaColumnScale(const FBattlingFrame& Frame)
		{
			return static_cast<float>(FBattlingFrame::ScreenWidth) / static_cast<float>(std::max<int32>(Frame.Columns, 1));
		}

		/** A frame's 2D layer (FBattlingFrame::Screen) as the view builds it: FMenuDrawBuilder on its own screen, without the player's button pictures. */
		void PushArenaLayer(FCollector& Into, const FVram& Vram, const FBattlingFrame& Frame)
		{
			ArenaFrame.Primitives.assign(Frame.Screen.begin(), Frame.Screen.end());
			ArenaFrame.TextButtons.assign(Frame.TextButtons.begin(), Frame.TextButtons.end());
			ArenaFrame.Number = Frame.Pass + 1;
			ArenaBuilder.Screen = {static_cast<int16>(Frame.Columns), BattlingScreen.Height};
			ArenaBuilder.Build(ArenaFrame, nullptr, 1.0f, ArenaList);
			ListColumnScale = ArenaColumnScale(Frame);
			PushDrawList(Into, Vram, ArenaList);
			ListColumnScale = 1.0f;
		}

		// ---- Pictures the display loads before they are drawn (lazy HD loading) ----

		bool bLazy = false;
		std::unordered_set<std::string> Ready;
		std::set<std::string> Wanted;
		/**
		 * Pictures asked for ahead of need (a whole frame's group, AskLater), in the order asked: the display loads them
		 * after and beside what a frame wants now, so a picture a frame waits on is never queued behind a group of
		 * thousands (13.12.2026: the trial archive is one group of 2067; asked all at once, the first battle's frames
		 * waited seconds in pieces of the old pack).
		 */
		std::vector<std::string> Prefetch;
		std::unordered_set<std::string> Prefetched;
		/** Primitives the last builds drew from VRAM while their picture was loading. */
		int Waiting = 0;

		/** Whether a picture (a pack file's path, a "page:" key) may be drawn now; one that may not is asked for. */
		bool IsReady(const std::string& Key)
		{
			if (!bLazy || Ready.count(Key) != 0)
			{
				return true;
			}
			Wanted.insert(Key);
			return false;
		}

		/** A picture likely wanted soon (a group-mate of a whole frame just found): asked for after the frames' own (TakePrefetchTextures). */
		void AskLater(const std::string& Key)
		{
			if (bLazy && Ready.count(Key) == 0 && Wanted.count(Key) == 0 && Prefetched.insert(Key).second)
			{
				Prefetch.push_back(Key);
			}
		}

		/** How many states of each page's view were built in this scene (PageChangesOften). */
		std::unordered_map<std::string, int> PageStatesAsked;

		void ForgetReadyPages()
		{
			for (auto Entry = Ready.begin(); Entry != Ready.end();)
			{
				Entry = Entry->rfind("page:", 0) == 0 ? Ready.erase(Entry) : std::next(Entry);
			}
			for (auto Entry = Wanted.begin(); Entry != Wanted.end();)
			{
				Entry = Entry->rfind("page:", 0) == 0 ? Wanted.erase(Entry) : std::next(Entry);
			}
			// The pages asked for ahead of need were the scene's before: the new one's are asked for anew.
			std::erase_if(Prefetched, [](const std::string& Key) { return Key.rfind("page:", 0) == 0; });
			std::erase_if(Prefetch, [](const std::string& Key) { return Key.rfind("page:", 0) == 0; });
			BattlePacketsAsked.fill(nullptr);
			BattlePagesAsked = 0;
			PageStatesAsked.clear();
			// A "page:" picture is the scene's: its texels' kinds go with it.
			std::erase_if(KindsOf, [](const auto& Entry) { return Entry.first.rfind("page:", 0) == 0; });
		}

		// ---- The screens beside the field's and the battle's: the menus, the movies, the kernel's notice, the field's picture
		// of the screen, a chapter's card. Which one shows follows Weltall's game screen (Source/Weltall/Private/Screens/
		// GameLoopScreen.cpp, CaptureProgramFrame); each is drawn from the core's frame as its view there draws it:
		// MenuView.cpp (the menu's list through FMenuDrawBuilder over the field's last picture), MovieScreen.h and
		// MoviePictureView.cpp / Rendering/MovieRendering.cpp (the movie's picture, a pixel a screen pixel, at its place),
		// FieldView.cpp and FieldScreenFrame.cpp (the field's movies, its picture of the screen, the screen's pixels in
		// VRAM), ChapterCardView.cpp. (MIT) ----

		FMenuFrame MenuFrame;
		FMenuDrawBuilder MenuBuilder;
		FDrawList MenuList;
		FDrawList NoticeList;
		FChapterCardDrawing CardDrawing;
		FDrawList CardList;
		/** The last BuildScreen drew a chapter's card: the overlay VRAM is its pictures. */
		bool bCardDrawn = false;
		/** The movie picture on screen (the Movie program's or the field's), kept as the display keeps it; a count of pictures followed. */
		std::shared_ptr<const FMdecPicture> MovieShown;
		uint32 MoviePictureSeen = 0;
		int MovieRevision = 0;
		/** The undub's subtitle line over the picture shown, or null (MoviePictureView.cpp, Follow). From thousandwheels-coder's
		 * patch (xenogears-hd issue 6, 07.12.2026). */
		std::shared_ptr<const FMovieSubtitlePicture> MovieSubtitle;
		/** Counts the changes of MovieSubtitle (FFrameInfo::MovieSubtitle): the display fetches the line's picture only then. */
		int MovieSubtitleRevision = 0;
		/** XENO_MOVIE_SUBTITLE_TEST's made-up line (TestSubtitle): kept while its line number and the picture's size hold. */
		std::shared_ptr<const FMovieSubtitlePicture> TestLine;
		int TestLineNumber = -1, TestLineWidth = 0, TestLineHeight = 0;
		/** The field's movie last followed showed full screen (alone, or with the message windows over it). */
		bool bMovieOverScene = false, bMovieOverField = false;
		const FMoviePlayer* MoviePlayerSeen = nullptr;
		/**
		 * Which movie the picture shown is of, as the core names it (the disc's number and the movie's number in its movie
		 * group, FindMovie: the Movie program's request, Kernel().Movie.Number; the field's, FFieldMovieRequest::Movie), and
		 * the frame number its data gives that picture: what a replacement of the movie is keyed and timed by.
		 */
		int MovieDisc = 0, MovieNumber = -1;
		uint32 MovieShownFrame = 0;
		/** The movie playing is read through the movie splice (IsMovieSpliced): the played disc's pictures. */
		bool MovieSpliced = false;

		/**
		 * Whether movie Number of disc Disc (0 the first) plays from a voice disc read through the movie splice and is
		 * spliced there: the session reads that movie from the voice disc (MovieDisc is its image) and FMovieSplice spliced it.
		 */
		bool IsMovieSpliced(int Disc, int Number) const
		{
			if (!Session || Disc < 0 || Disc >= static_cast<int>(VoiceSplices.size()) || !VoiceSplices[static_cast<std::size_t>(Disc)] ||
				!VoiceDiscs[static_cast<std::size_t>(Disc)].Disc)
			{
				return false;
			}
			const TResult<FGameDisc> Movie = Session->MovieDisc();
			return Movie && Movie->Image == &VoiceDiscs[static_cast<std::size_t>(Disc)].Disc->Image() &&
				VoiceSplices[static_cast<std::size_t>(Disc)]->IsSpliced(Number);
		}
		/** The display's pictures of the screen by the field's count of pictures taken: the game screen's 320 x 224 pixels as 15-bit units. */
		std::unordered_map<int, std::vector<uint16>> ScreenPictures;
		std::vector<uint16> PatchedVram;
		uint64 PatchedStamp = 0;
		/** The 2D layer the last BuildScreen made: its primitives and their FNV-1a hash. */
		int ScreenPrimitives = 0;
		uint32 ScreenHash = 2166136261u;

		void ResetScreens()
		{
			MovieShown.reset();
			if (MovieSubtitle)
			{
				MovieSubtitle.reset();
				++MovieSubtitleRevision;
			}
			MoviePictureSeen = 0;
			MoviePlayerSeen = nullptr;
			bMovieOverScene = bMovieOverField = false;
			MovieSpliced = false;
			MovieDisc = 0;
			MovieNumber = -1;
			MovieShownFrame = 0;
		}

		void Mix(uint32 Value)
		{
			for (int Byte = 0; Byte < 4; ++Byte)
			{
				ScreenHash = (ScreenHash ^ (Value >> (Byte * 8) & 0xFF)) * 16777619u;
			}
		}

		void MixScreen(const FDrawPrimitive& Primitive)
		{
			++ScreenPrimitives;
			Mix(Primitive.CornerCount | static_cast<uint32>(Primitive.Blend) << 8 | (Primitive.Texture ? 1u << 16 : 0u));
			for (std::size_t Corner = 0; Corner < Primitive.CornerCount; ++Corner)
			{
				const FDrawVertex& At = Primitive.Corners[Corner];
				Mix(static_cast<uint32>(static_cast<int32>(At.X * 16.0f)) ^ static_cast<uint32>(static_cast<int32>(At.Y * 16.0f)) << 16);
				Mix(static_cast<uint32>(At.U) | static_cast<uint32>(At.V) << 8 | static_cast<uint32>(At.Color.R) << 16 | static_cast<uint32>(At.Color.G) << 24);
			}
		}

		const FMenuProgram* RunningMenu() const
		{
			const FMenuGameMenus* Shown = bObserved ? ObservedMenus : Menus.get();
			return Shown != nullptr && Loop ? Shown->Running() : nullptr;
		}

		/** The movie playing now and its field's view of it (-1: the Movie program's own). */
		const FMoviePlayer* PlayingMovie(int& View) const
		{
			View = -1;
			if (!Loop)
			{
				return nullptr;
			}
			if (const FMovieProgram* Program = Loop->Movie())
			{
				return Program->Player();
			}
			if (const FFieldProgram* Running = Field(); Running != nullptr && Running->Movie() != nullptr)
			{
				View = static_cast<int>(Running->Movie()->View());
				return &Running->Movie()->Player();
			}
			return nullptr;
		}

		/** After each frame of the game: the movie's picture the display shows, as FMoviePictureView and FFieldView follow it. */
		/** What follows each frame of the game: the world map's culling and animations, the screens shown. */
		void AfterFrame();

		/** XENO_FRAME_RECORD (FFrameRecord): the sprites' frames of the game frame just run, the new ones written. */
		void RecordFrames();
		/**
		 * One sprite's frame (its parts in the kernel's order) of a battle drawer (Running null) or a field character
		 * (Running and View given), written when new.
		 */
		void RecordSpriteFrame(const char* Kind, const FVram& Vram, int Index, uint32 BlendKey, const std::vector<const FSpriteQuad*>& Parts,
			const FFieldProgram* Running, const FFieldCharacterView* View);
		/** The battle frame's step or the field frame's tick last recorded (a frame drawn again over game frames is looked at once). */
		long long RecordedBattleStep = -1, RecordedFieldTick = -1;

		/**
		 * XENO_MOVIE_SUBTITLE_TEST's made-up line at a movie frame (FSession::TestSubtitleLine says where and when), or null
		 * in its gaps: a bar of 224 alpha, squares of 8 pixels in white and a colour that goes round with the line's number,
		 * premultiplied as the undub's lines are (MovieSubtitles.h). The same line keeps its picture, as the core's lines do.
		 */
		std::shared_ptr<const FMovieSubtitlePicture> TestSubtitle(uint32 MovieFrame, int32 Width, int32 Height)
		{
			int Number = 0;
			int Rect[4] = {};
			if (!FSession::TestSubtitleLine(MovieFrame, Width, Height, Number, Rect))
			{
				return nullptr;
			}
			if (TestLine && Number == TestLineNumber && Width == TestLineWidth && Height == TestLineHeight)
			{
				return TestLine;
			}
			static constexpr uint8 Colours[3][3] = {{255, 208, 0}, {0, 192, 255}, {255, 64, 160}};
			constexpr uint32 Alpha = 224;
			auto Picture = std::make_shared<FMovieSubtitlePicture>();
			Picture->X = Rect[0];
			Picture->Y = Rect[1];
			Picture->Width = Rect[2];
			Picture->Height = Rect[3];
			Picture->Pixels.resize(static_cast<std::size_t>(Rect[2]) * Rect[3] * 4);
			for (int32 Row = 0; Row < Rect[3]; ++Row)
			{
				for (int32 Column = 0; Column < Rect[2]; ++Column)
				{
					const uint8* Colour = (Row / 8 + Column / 8) % 2 == 0 ? Colours[Number % 3] : nullptr;
					uint8* Out = &Picture->Pixels[(static_cast<std::size_t>(Row) * Rect[2] + Column) * 4];
					for (int Channel = 0; Channel < 3; ++Channel)
					{
						Out[Channel] = static_cast<uint8>(((Colour != nullptr ? Colour[Channel] : 255u) * Alpha + 127) / 255);
					}
					Out[3] = static_cast<uint8>(Alpha);
				}
			}
			TestLine = std::move(Picture);
			TestLineNumber = Number;
			TestLineWidth = Width;
			TestLineHeight = Height;
			return TestLine;
		}

		void FollowScreens()
		{
			if (!Loop)
			{
				return;
			}
			int View = -1;
			const FMoviePlayer* Player = PlayingMovie(View);
			const FFieldProgram* Running = Field();
			// The field's movie frame it ended in still shows its last picture (FieldView.cpp, Follow).
			if (Player == nullptr && Running != nullptr && Running->Runtime().LastFrame() == EFieldFrame::Movie && MovieShown && bMovieOverScene)
			{
				return;
			}
			if (Player != MoviePlayerSeen)
			{
				ResetScreens();
				MoviePlayerSeen = Player;
				if (Player != nullptr)
				{
					MovieDisc = Session->DiscNumber() + 1;
					MovieNumber = Loop->Movie() != nullptr ? static_cast<int>(Session->Kernel().Movie.Number) : static_cast<int>(Running->Movie()->Request().Movie);
					MovieSpliced = IsMovieSpliced(MovieDisc - 1, MovieNumber);
				}
			}
			if (Player == nullptr)
			{
				return;
			}
			bMovieOverScene = View != static_cast<int>(EFieldMovieView::InScene);
			bMovieOverField = View == static_cast<int>(EFieldMovieView::OverField);
			if (Player->Picture() && (Player->PictureNumber() != MoviePictureSeen || Player->Picture() != MovieShown))
			{
				MovieShown = Player->Picture();
				std::shared_ptr<const FMovieSubtitlePicture> Line = Player->Subtitle();
				// XENO_MOVIE_SUBTITLE_TEST=1 (for measuring only: the display's subtitle layer seen without an undub's disc): a
				// made-up line over every movie in place of the disc's own (TestSubtitle). Read at each picture, so a headless
				// check can run a session with it and one without side by side (session_smoke).
				if (std::getenv("XENO_MOVIE_SUBTITLE_TEST") != nullptr)
				{
					Line = TestSubtitle(Player->FrameNumber(), MovieShown->Width, MovieShown->Height);
				}
				// A movie read through the movie splice shows the played disc's pictures, its own subtitles burnt in: no line
				// of the voice disc's (its subtitle table, the undub Weltall knows) over them, so never two (the test's line
				// neither: XENO_MOVIE_SUBTITLE_TEST shows it is held back).
				if (MovieSpliced)
				{
					Line = nullptr;
				}
				if (Line != MovieSubtitle)
				{
					MovieSubtitle = std::move(Line);
					++MovieSubtitleRevision;
				}
				MoviePictureSeen = Player->PictureNumber();
				MovieShownFrame = Player->FrameNumber();
				++MovieRevision;
			}
		}

		/** What the display shows now (GameLoopScreen.cpp, CaptureProgramFrame). */
		EScreenKind ScreenNow() const
		{
			if (!Loop)
			{
				return EScreenKind::Blank;
			}
			if (Loop->Stage() == EGameLoopStage::Boot)
			{
				return Loop->Notice() != nullptr ? EScreenKind::Notice : EScreenKind::Blank;
			}
			if (Loop->Movie() != nullptr)
			{
				return EScreenKind::Movie;
			}
			if (Field() != nullptr)
			{
				if (RunningMenu() != nullptr)
				{
					return EScreenKind::Menu;
				}
				return MovieShown && bMovieOverScene ? EScreenKind::FieldMovie : EScreenKind::Field;
			}
			if (WorldMap() != nullptr)
			{
				return RunningMenu() != nullptr ? EScreenKind::Menu : EScreenKind::WorldMap;
			}
			if (Battle() != nullptr)
			{
				return EScreenKind::Battle;
			}
			if (Battling() != nullptr)
			{
				return EScreenKind::Battling;
			}
			return EScreenKind::Blank;
		}

		/** The screen the 2D layer is laid on: the Movie program's and the notice's are 320 x 240, the world map's 320 x 216, the arena's 320 x 218, the others' 320 x 224. */
		static FScreenSize ScreenSizeOf(EScreenKind Kind)
		{
			return Kind == EScreenKind::Notice ? FBootNotice::ScreenSize : Kind == EScreenKind::Movie ? FScreenSize{320, 240}
				: Kind == EScreenKind::WorldMap ? WorldMapScreen : Kind == EScreenKind::Battling ? BattlingScreen : MenuScreenSize;
		}

		/**
		 * The movie's picture, a pixel a screen pixel from the top left of its place (Placement), as much of it as the
		 * place holds (Rendering/MovieRendering.cpp's ScreenMovie: the Movie program's window shows its top 216 lines 10
		 * lines down a 320 x 240 screen; the field's fills its 320 x 224 screen).
		 */
		void PushMovie(FCollector& Into, const FScreenRect& Placement)
		{
			if (!MovieShown || MovieShown->Width <= 0 || MovieShown->Height <= 0)
			{
				return;
			}
			const float Wide = static_cast<float>(std::min<int32>(MovieShown->Width, Placement.Width));
			const float High = static_cast<float>(std::min<int32>(MovieShown->Height, Placement.Height));
			FLook Look;
			Look.Flags = FlagRaw;
			std::array<FCorner, 4> Corners{};
			for (std::size_t Corner = 0; Corner < 4; ++Corner)
			{
				const bool bRight = (Corner & 1) != 0, bLower = (Corner & 2) != 0;
				Corners[Corner].Pos = {Placement.X + (bRight ? Wide : 0.0f), Placement.Y + (bLower ? High : 0.0f), 0.0f};
				Corners[Corner].U = bRight ? Wide / static_cast<float>(MovieShown->Width) : 0.0f;
				Corners[Corner].V = bLower ? High / static_cast<float>(MovieShown->Height) : 0.0f;
			}
			Mix(static_cast<uint32>(MovieRevision));
			++ScreenPrimitives;
			PushPrimitive(Into.Get(EBlend::Opaque, "movie:"), Corners, 4, Look);
		}

		/**
		 * The field's picture of the screen (FFieldFrameCover, FieldScreenFrame.cpp): the frame shown last when it was
		 * taken, over the whole display, scaled about its centre (4.12), its texels at the cover's brightness; added to
		 * what lies below, or opaque with its black pixels letting it through. Drawn once the display has given the picture.
		 */
		void PushCover(FCollector& Into, const FFieldFrameCover& Cover)
		{
			if (!Cover.bShown || !Cover.bScreen || ScreenPictures.count(Cover.Taken) == 0)
			{
				return;
			}
			const float Scale = static_cast<float>(Cover.Scale) / static_cast<float>(FFieldCover::UnitScale);
			FLook Look;
			Look.Spans = 1.0f;
			Look.Flags = Cover.bAdditive ? FlagSemi : 0.0f;
			const float Half[2] = {MenuScreenSize.Width * 0.5f, MenuScreenSize.Height * 0.5f};
			std::array<FCorner, 4> Corners{};
			for (std::size_t Corner = 0; Corner < 4; ++Corner)
			{
				const float Sx = (Corner & 1) != 0 ? 1.0f : -1.0f, Sy = (Corner & 2) != 0 ? 1.0f : -1.0f;
				Corners[Corner].Pos = {Half[0] + Sx * Half[0] * Scale, Half[1] + Sy * Half[1] * Scale, 0.0f};
				Corners[Corner].Color = {Cover.Brightness, Cover.Brightness, Cover.Brightness};
				Corners[Corner].U = (Corner & 1) != 0 ? 1.0f : 0.0f;
				Corners[Corner].V = (Corner & 2) != 0 ? 1.0f : 0.0f;
			}
			Mix(static_cast<uint32>(Cover.Taken) ^ static_cast<uint32>(Cover.Scale) << 8 ^ Cover.Brightness);
			++ScreenPrimitives;
			PushPrimitive(Into.Get(Cover.bAdditive ? EBlend::Add : EBlend::Opaque, "cover:"), Corners, 4, Look);
		}

		/** The field's frame's 2D layer with its picture of the screen at its place among the primitives, less the primitives of SkippedKey. */
		void PushFieldLayer(FCollector& Into, const FVram& Vram, const FFieldFrame& Frame, std::size_t First, uint32 SkippedKey)
		{
			const std::size_t At = std::max<std::size_t>(First, Frame.Cover.LayerIndex);
			PushDrawList(Into, Vram, Frame.Screen, First, At, SkippedKey);
			PushCover(Into, Frame.Cover);
			PushDrawList(Into, Vram, Frame.Screen, At, SIZE_MAX, SkippedKey);
		}

		/** A chapter's card over the field (ChapterCardView.cpp), from its own pictures (the overlay VRAM). */
		void PushChapterCard(FCollector& Into)
		{
			bCardDrawn = false;
			if (!Session)
			{
				return;
			}
			const std::string Line = Session->ChapterCardLine();
			if (Line.empty() || Session->ChapterCard().Level() <= 0)
			{
				return;
			}
			CardDrawing.Build(Line, Session->ChapterCard().Level(), Session->Text().Font, CardList);
			bCardDrawn = true;
			Into.Vram = EVramSource::OverlayVram;
			PushDrawList(Into, CardDrawing.Pictures(), CardList, 0, SIZE_MAX, 0, false);
			Into.Vram = EVramSource::SceneVram;
		}

		/** The menu's list as MenuView.cpp builds it: its frame through FMenuDrawBuilder. */
		void PushMenu(FCollector& Into, const FMenuProgram& Menu)
		{
			const FMenuFrame& Snapshot = Menu.Snapshot();
			if (Snapshot.Number == 0)
			{
				return;
			}
			MenuFrame.Primitives.assign(Snapshot.Primitives.begin(), Snapshot.Primitives.end());
			// The File screen's hint of the save stores its two cards do not show (the port's eight stores), as MenuView.cpp
			// appends it; nothing while the cards are not shown.
			AddStorePairHint(Snapshot.Stores, Menu.Resources().Sheet(), MenuFrame.Primitives);
			MenuFrame.Layer = Snapshot.Layer;
			MenuFrame.Gear = Snapshot.Gear;
			MenuFrame.Keys = Snapshot.Keys;
			MenuFrame.TextButtons = Snapshot.TextButtons;
			MenuFrame.Number = Snapshot.Number;
			MenuBuilder.Build(MenuFrame, nullptr, 1.0f, MenuList);
			Into.Vram = EVramSource::ScreenVram;
			PushDrawList(Into, Menu.Vram(), MenuList);
			Into.Vram = EVramSource::SceneVram;
		}

		/** The screen's pixels the field copied into VRAM (FFieldFrame::ScreenInVram), from the display's pictures, into a copy of Vram. */
		/** Counts the display's pictures given (SetScreenPicture). */
		uint32 PicturesGiven = 0;
		/** When each was given, by that count: the display keeps the last ScreensKept of them whole (main.gd, SCREENS_KEPT). */
		std::unordered_map<int, uint32> PictureGivenAt;
		static constexpr uint32 ScreensKept = 3;

		/**
		 * The display's own picture of the screen for a polygon whose texels are the screen's pixels the field copied into
		 * VRAM (the frozen room of map 155, 24.12.2026: an event shown inside a picture, in 320 x 224 pixels): its key and
		 * the corners' places in the whole window's picture, and the brightness of the copy. Empty when any corner's texel
		 * lies outside the copy, or the picture is no longer kept: the VRAM's texels are drawn then.
		 */
		std::string ScreenPictureOf(const FFieldFrame& Frame, const FTexturePage& Page, std::array<FCorner, 4>& Corners, std::size_t Count, uint8& Brightness) const
		{
			if (!Options.bHd || Page.Depth != ETextureDepth::Direct15 || PictureWidth <= 0 || PictureHeight <= 0)
			{
				return {};
			}
			for (auto Region = Frame.ScreenInVram.rbegin(); Region != Frame.ScreenInVram.rend(); ++Region)
			{
				const auto Given = PictureGivenAt.find(Region->Taken);
				if (ScreenPictures.count(Region->Taken) == 0 || Given == PictureGivenAt.end() || PicturesGiven - Given->second >= ScreensKept)
				{
					continue;
				}
				const bool bInside = std::all_of(Corners.begin(), Corners.begin() + static_cast<std::ptrdiff_t>(Count), [&](const FCorner& Corner)
				{
					const float X = static_cast<float>(Page.X - Region->Rect.X) + Corner.U, Y = static_cast<float>(Page.Y - Region->Rect.Y) + Corner.V;
					return X >= 0.0f && Y >= 0.0f && X <= static_cast<float>(Region->Rect.Width) && Y <= static_cast<float>(Region->Rect.Height);
				});
				if (!bInside)
				{
					continue;
				}
				// The picture is the window as shown: the game screen scaled to its height and centred across.
				const float Scale = static_cast<float>(PictureHeight) / MenuScreenSize.Height;
				for (std::size_t Corner = 0; Corner < Count; ++Corner)
				{
					const float X = static_cast<float>(Region->ScreenX + Page.X - Region->Rect.X) + Corners[Corner].U;
					const float Y = static_cast<float>(Region->ScreenY + Page.Y - Region->Rect.Y) + Corners[Corner].V;
					Corners[Corner].U = 0.5f + (X - MenuScreenSize.Width * 0.5f) * Scale / static_cast<float>(PictureWidth);
					Corners[Corner].V = Y / static_cast<float>(MenuScreenSize.Height);
				}
				Brightness = Region->Brightness;
				return "screen:" + std::to_string(Region->Taken) + ":";
			}
			return {};
		}

		/** Which screen pixels the field's VRAM holds now (0: none the display has given): the regions, their pictures. */
		uint64 ScreenInVramStamp(const FFieldFrame& Frame) const
		{
			uint64 Stamp = 0;
			for (const FFieldScreenInVram& Region : Frame.ScreenInVram)
			{
				if (ScreenPictures.count(Region.Taken) != 0)
				{
					Stamp = (Stamp ^ (static_cast<uint64>(static_cast<uint16>(Region.Rect.X)) | static_cast<uint64>(static_cast<uint16>(Region.Rect.Y)) << 16
						| static_cast<uint64>(static_cast<uint16>(Region.Rect.Width)) << 32 | static_cast<uint64>(Region.Taken) << 48 | 1)) * 1099511628211ull;
				}
			}
			return Stamp != 0 ? Stamp ^ PicturesGiven : 0;
		}

		const uint16* PatchScreenInVram(const FVram& Vram, const FFieldFrame& Frame)
		{
			const uint64 Regions = ScreenInVramStamp(Frame);
			if (Regions == 0)
			{
				return Vram.AllUnits().data();
			}
			const uint64 Stamp = (static_cast<uint64>(Vram.Lineage()) << 32 ^ Vram.Revision()) * 1099511628211ull ^ Regions;
			if (Stamp == PatchedStamp && PatchedVram.size() == Vram.AllUnits().size())
			{
				return PatchedVram.data();
			}
			PatchedStamp = Stamp;
			PatchedVram.assign(Vram.AllUnits().begin(), Vram.AllUnits().end());
			for (const FFieldScreenInVram& Region : Frame.ScreenInVram)
			{
				const auto Found = ScreenPictures.find(Region.Taken);
				if (Found == ScreenPictures.end())
				{
					continue;
				}
				for (int32 Row = 0; Row < Region.Rect.Height; ++Row)
				{
					for (int32 Column = 0; Column < Region.Rect.Width; ++Column)
					{
						const int32 X = Region.ScreenX + Column, Y = Region.ScreenY + Row;
						uint16 Unit = 0;
						if (X >= 0 && Y >= 0 && X < MenuScreenSize.Width && Y < MenuScreenSize.Height)
						{
							// The pixels as drawn before the copy: at Brightness, 128 as shown.
							const uint16 Pixel = Found->second[static_cast<std::size_t>(Y * MenuScreenSize.Width + X)];
							const auto Channel = [&](int Shift) { return static_cast<uint16>(std::min(31, (Pixel >> Shift & 31) * Region.Brightness / 128)); };
							Unit = static_cast<uint16>(Channel(0) | Channel(5) << 5 | Channel(10) << 10);
						}
						const int32 UnitX = (Region.Rect.X + Column) & (FVram::Width - 1), UnitY = (Region.Rect.Y + Row) & (FVram::Height - 1);
						PatchedVram[static_cast<std::size_t>(UnitY * FVram::Width + UnitX)] = Unit;
					}
				}
			}
			return PatchedVram.data();
		}
	};

	FSession::FSession() : Impl(std::make_unique<FImpl>()) {}
	FSession::~FSession()
	{
		if (Impl && Impl->bObserved)
		{
			(void)Impl->Loop.release();
			(void)Impl->Session.release();
		}
	}

	std::string FSession::Open(const std::string& GamesFolder, const std::string& TranslationImage)
	{
		FImpl& I = *Impl;
		if (TranslationImage.empty())
		{
			I.Library = FGameLibrary::Scan(std::filesystem::u8path(GamesFolder));
			I.Disc = I.Library.Find(EDiscRelease::UsaDisc1);
			if (I.Disc == nullptr)
			{
				// Fallback: the disc 1 SurveyDiscs recognizes (a patched copy, the FR undub) but Find does not return.
				const std::filesystem::path File = Xeno::SurveyDiscs(std::filesystem::u8path(GamesFolder)).First(Xeno::EDiscKind::UsaDisc1);
				if (!File.empty())
				{
					auto Image = FCdImage::Open(File);
					auto Disc = Image ? FIso9660::Open(std::move(*Image)) : TResult<FIso9660>(MakeError("unreadable"));
					if (Disc)
					{
						I.TranslationDisc = std::make_unique<FIso9660>(std::move(*Disc));
						I.Disc = I.TranslationDisc.get();
						std::fprintf(stderr, "xeno: USA disc 1 opened directly: %s\n", FImpl::Utf8Of(File).c_str());
					}
				}
			}
			if (I.Disc == nullptr)
			{
				return "USA disc 1 not found in " + GamesFolder;
			}
		}
		else
		{
			// The library keeps only discs Weltall knows: the translation's is opened by itself (as FGameLibrary::Scan opens one).
			auto Image = FCdImage::Open(std::filesystem::u8path(TranslationImage));
			if (!Image)
			{
				return "translation image: " + Image.Error().Message;
			}
			auto Disc = FIso9660::Open(std::move(*Image));
			if (!Disc)
			{
				return "translation image: " + Disc.Error().Message;
			}
			I.TranslationDisc = std::make_unique<FIso9660>(std::move(*Disc));
			I.Disc = I.TranslationDisc.get();
		}
		auto Executable = ReadBootExecutable(*I.Disc);
		if (!Executable)
		{
			return "boot executable unreadable";
		}
		I.Executable = std::make_unique<FPsxExecutable>(std::move(*Executable));
		I.Menus = std::make_unique<FMenuGameMenus>(*I.Executable);
		auto Index = FGameFileIndex::Read(*I.Executable);
		if (!Index)
		{
			return Index.Error().Message;
		}
		I.Index = std::make_unique<FGameFileIndex>(std::move(*Index));
		// XENO_STAGE_RECORDS=<file> (07.12.2026, the ground drawn whole for every battle stage): every formation of the
		// field maps' and the world map regions' encounter tables, the first one of each stage, a line each:
		// "<stage> <where> <formation record, hex>" (the tour, XENO_STAGE_TOUR, fights them one after another).
		if (const char* RecordsPath = std::getenv("XENO_STAGE_RECORDS"); RecordsPath != nullptr && *RecordsPath != 0)
		{
			std::map<int, std::vector<std::pair<std::string, std::string>>> Stages;
			const auto Take = [&Stages](std::span<const uint8> Table, const std::string& Where)
			{
				for (std::size_t At = 0; At + FBattleFormation::RecordSize <= Table.size(); At += FBattleFormation::RecordSize)
				{
					const std::span<const uint8, FBattleFormation::RecordSize> Record(Table.data() + At, FBattleFormation::RecordSize);
					if (std::all_of(Record.begin(), Record.end(), [](uint8 Byte) { return Byte == 0; }))
					{
						continue;
					}
					const int Stage = FBattleFormation::FromRecord(Record).Stage;
					std::string Hex;
					char Byte[3];
					for (const uint8 Value : Record)
					{
						std::snprintf(Byte, sizeof(Byte), "%02x", Value);
						Hex += Byte;
					}
					// Up to five different formations a stage: one may not be fought as the tour fights it (its event wants
					// a party the tour has not), the next is tried then.
					auto& Known = Stages[Stage];
					if (Known.size() < 5 && std::none_of(Known.begin(), Known.end(), [&Hex](const auto& Entry) { return Entry.second == Hex; }))
					{
						Known.emplace_back(Where + "#" + std::to_string(At / FBattleFormation::RecordSize), Hex);
					}
				}
			};
			for (int32 Map = 0; Map < FieldMapCount; ++Map)
			{
				if (auto Loaded = LoadFieldMap(I.Disc->Image(), *I.Index, Map))
				{
					Take(Loaded->Encounters, "map" + std::to_string(Map));
				}
			}
			for (int32 Group = 0; Group < WorldMapFiles::GroupCount; ++Group)
			{
				const FIndexRecord* Header = I.Index->Find(WorldMapFiles::Directory, WorldMapFiles::Archive(WorldMapFiles::GroupHeader(Group)));
				const auto Packed = Header != nullptr ? ReadFileSectors(I.Disc->Image(), *Header) : TResult<std::vector<uint8>>(MakeError("no header"));
				const auto Archive = Packed ? UnpackLzss(*Packed) : TResult<std::vector<uint8>>(Packed.Error());
				const auto Scene = Archive ? ParseWorldMapArchive(*Archive) : TResult<FWorldMapScene>(Archive.Error());
				for (std::size_t Region = 0; Scene && Region < Scene->Regions.size(); ++Region)
				{
					std::vector<uint8> Table;
					for (const auto& Formation : Scene->Regions[Region].Formations)
					{
						Table.insert(Table.end(), Formation.begin(), Formation.end());
					}
					Take(Table, "world" + std::to_string(Group) + "." + std::to_string(Region));
				}
			}
			if (std::FILE* File = std::fopen(RecordsPath, "wb"))
			{
				for (const auto& [Stage, Entries] : Stages)
				{
					for (const auto& Entry : Entries)
					{
						std::fprintf(File, "%d %s %s\n", Stage, Entry.first.c_str(), Entry.second.c_str());
					}
				}
				std::fclose(File);
			}
			std::fprintf(stderr, "stage records: %zu stages of %d on the disc -> %s\n", Stages.size(), FBattleStageFiles::Count(*I.Index), RecordsPath);
		}
		TResult<FDiscIdentity> Identity = MakeError("no disc");
		if (TranslationImage.empty())
		{
			Identity = IdentifyDisc(*I.Disc);
			I.Language = "en";
		}
		else
		{
			TResult<FTranslation> Translation = RecognizeTranslation(*I.Disc, *I.Executable);
			if (!Translation)
			{
				return Translation.Error().Message;
			}
			Identity = Translation->Identity;
			I.Language = Translation->Language;
			// The widths reach the font as Weltall gives a player's font sheet (Assets/font): through an asset store on the
			// image, which the font's load reads (LoadMesResident: Image.FontSheet()). The store's folder ("assets" beside
			// the image) holds nothing, so every file is the disc's own.
			const std::filesystem::path Assets = std::filesystem::absolute(std::filesystem::u8path(TranslationImage)).parent_path() / "assets";
			auto Store = FDiscAssetStore::Open(Assets, "rus.disc1", I.Disc->Image(), *I.Index);
			if (!Store)
			{
				return "translation's asset store: " + Store.Error().Message;
			}
			I.TranslationAssets = std::move(*Store);
			I.TranslationAssets->SetFontSheet(Translation->Widths);
			I.TranslationAssets->SetEnabled(true);
			I.Disc->Image().SetAssetStore(I.TranslationAssets);
			// The maps the core would refuse (a section longer than its stream), as the console reads them (MendedMapArchives).
			const std::vector<FModFile> Mended = MendedMapArchives(I.Disc->Image(), *I.Index, I.MendedMaps);
			I.Disc->Image().SetModFiles(FDiscModFiles::Make(*I.Index, 1, Mended));
			I.bRussianWindows = true;
			// Under the game's "INSERT DISC 2" while its image is not found, Weltall's English "Not found in Games." would be
			// typed in this font's Latin letters: instead "Диск не найден." in the translation's own codes (its letters
			// 93h-B6h, and the Latin ones it types for look-alike Cyrillic: tools/rus_text.py, RUSSIAN_OWN, LOOKALIKE). The
			// shell's line over the game says where to put the image (main.gd, _follow_disc).
			// Д 95h, и 'u' 51h, с 'c' 3Fh, к 'k' 47h, space 10h, н ACh, е 'e' 41h, а 'a' 3Dh, й A9h, д 'g' 43h, '.' 14h.
			I.Menus->SetDiscNotFoundText({0x95, 0x51, 0x3F, 0x47, 0x10, 0xAC, 0x41, 0x10, 0xAC, 0x3D, 0xA9, 0x43, 0x41, 0xAC, 0x14, 0x00});
		}
		if (!Identity)
		{
			return Identity.Error().Message;
		}
		// The game's sound starts from the disc played. FGameSoundSession::Start(Disc) knows only the discs IdentifyDisc
		// knows; a translation's starts as the identity the bridge recognized it as (Start(Disc, Vouched), xeno-local),
		// its sound files being USA disc 1's byte for byte (the Russian's: banks 1/2-5, effects 4/168, music directory 28,
		// the song table in 1/14 at 3E4DCh; tools/rus_files.py). XENO_USA_SOUND=1: from USA disc 1 in the games folder
		// instead, as before (for comparisons: the same samples).
		I.SoundDisc = I.Disc;
		I.SoundVouched.reset();
		if (!TranslationImage.empty())
		{
			if (const char* UsaSound = std::getenv("XENO_USA_SOUND"); UsaSound != nullptr && std::string(UsaSound) == "1")
			{
				I.Library = FGameLibrary::Scan(std::filesystem::u8path(GamesFolder));
				I.SoundDisc = I.Library.Find(EDiscRelease::UsaDisc1);
				if (I.SoundDisc == nullptr)
				{
					return "USA disc 1 (the translation's sound) not found in " + GamesFolder;
				}
			}
			else
			{
				I.SoundVouched = *Identity;
			}
		}
		auto Sound = I.StartSound();
		if (!Sound)
		{
			return Sound.Error().Message;
		}
		I.Sound = std::move(*Sound);
		I.Unheard = std::make_unique<FUnheardGameSound>(*I.Sound->Sound());
		I.Identity = *Identity;
		I.DiscId = !TranslationImage.empty() ? std::string("rus.disc1") : std::string(DiscReleaseId(Identity->Release)) + (Identity->bPatched ? ".patched" : "");
		// Where the drive looks for the other disc (FImpl::SeekDisc); the translation's recognized disc is its first.
		I.PlayedNumber = !TranslationImage.empty() ? 0 : DiscNumberOfRelease(Identity->Release) - 1;
		I.GamesFolder = GamesFolder;
		I.TranslationImage = TranslationImage;
		// The voices from another disc (SetVoices), for a translation played: discs of those voices where the drive looks
		// for a disc (DiscFolders). "ja": a Japanese voice disc told by its content (FindJapaneseVoiceDisc: the undub
		// Weltall knows, or a disc of the USA release's program whose battle voices are unlike the English ones of the
		// translation played, which are the USA's byte for byte); "en": the USA's own disc, never a patched copy. One not
		// found is no error: the voices stay the disc played's own (VoiceDiscsHeld tells the display).
		if (!I.VoiceChoice.empty() && !TranslationImage.empty())
		{
			const bool bJapanese = I.VoiceChoice == "ja";
			const std::vector<std::filesystem::path> Folders = I.DiscFolders();
			const std::filesystem::path English = std::filesystem::u8path(TranslationImage);
			bool bFound = false;
			for (int Number = 0; Number < static_cast<int>(I.VoiceDiscs.size()); ++Number)
			{
				std::filesystem::path File;
				std::string How;
				for (const std::filesystem::path& Folder : Folders)
				{
					if (bJapanese)
					{
						Xeno::FVoiceDiscFound Found = Xeno::FindJapaneseVoiceDisc(Folder, Number, English);
						File = std::move(Found.File);
						How = std::move(Found.How);
					}
					else
					{
						File = Xeno::FindOriginalDisc(Folder, Number == 0 ? Xeno::EOriginalDisc::UsaDisc1 : Xeno::EOriginalDisc::UsaDisc2);
					}
					if (!File.empty())
					{
						break;
					}
				}
				if (File.empty())
				{
					continue;
				}
				// The Japanese voices over the played disc's movie pictures (its subtitles burnt into them): the voice disc read
				// through the movie splice with the translation's disc of that number (its first the one played; the second
				// found as the drive finds it, SurveyDiscs). Without that disc, or where the splice cannot be made, the voice
				// disc as it is (its own pictures).
				FImpl::FAddedDisc Opened;
				I.VoiceSplices[static_cast<std::size_t>(Number)].reset();
				I.VoiceSpliceWhyNot[static_cast<std::size_t>(Number)].clear();
				if (bJapanese)
				{
					std::filesystem::path Played = Number == 0 ? English : std::filesystem::path();
					for (const std::filesystem::path& Folder : Folders)
					{
						if (Played.empty())
						{
							Played = Xeno::SurveyDiscs(Folder).First(Xeno::EDiscKind::RussianDisc2);
						}
					}
					std::string Why = Played.empty() ? std::string("the translation's disc 2 was not found at the start") : std::string();
					std::shared_ptr<Xeno::FMovieSplice> Splice = Played.empty() ? nullptr : Xeno::FMovieSplice::Make(File, Played, Why);
					if (Splice)
					{
						Why = FImpl::OpenAddedImage(FCdImage(Splice, CdSector::RawSize, 0), Opened);
						Splice = Why.empty() ? Splice : nullptr;
					}
					I.VoiceSplices[static_cast<std::size_t>(Number)] = Splice;
					I.VoiceSpliceWhyNot[static_cast<std::size_t>(Number)] = Why;
				}
				if (!Opened.Index)
				{
					Opened = FImpl::FAddedDisc();
					if (const std::string Why = FImpl::OpenAddedDisc(File, Opened); !Why.empty())
					{
						std::fprintf(stderr, "xeno: voice disc %d at %s cannot be used: %s\n", Number + 1, FImpl::Utf8Of(File).c_str(), Why.c_str());
						continue;
					}
				}
				Opened.File = FImpl::Utf8Of(File);
				I.VoiceDiscs[static_cast<std::size_t>(Number)] = std::move(Opened);
				bFound = true;
				std::fprintf(stderr, "xeno: voice disc %d (%s): %s%s\n", Number + 1, bJapanese ? "Japanese" : "English", I.VoiceDiscs[static_cast<std::size_t>(Number)].File.c_str(),
					How.empty() ? "" : (" (" + How + ")").c_str());
			}
			if (!bFound)
			{
				std::fprintf(stderr, "xeno: no voice disc (%s) found: the voices stay the translation's own\n", bJapanese ? "Japanese" : "English");
			}
		}
		return I.PowerOn();
	}

	void FSession::SetVoices(const std::string& Choice)
	{
		Impl->VoiceChoice = Choice == "ja" || Choice == "en" ? Choice : std::string();
	}

	int FSession::VoiceDiscsHeld() const
	{
		int Held = 0;
		for (const FImpl::FAddedDisc& Voice : Impl->VoiceDiscs)
		{
			Held += Voice.Index ? 1 : 0;
		}
		return Held;
	}

	std::string FSession::VoiceSpliceReport(bool bWait) const
	{
		const FImpl& I = *Impl;
		std::string Report;
		if (I.VoiceChoice != "ja")
		{
			return Report;
		}
		for (std::size_t Number = 0; Number < I.VoiceDiscs.size(); ++Number)
		{
			if (!I.VoiceDiscs[Number].Index)
			{
				continue;
			}
			std::string Line = "voice disc " + std::to_string(Number + 1) + " movies: ";
			if (const std::shared_ptr<Xeno::FMovieSplice>& Splice = I.VoiceSplices[Number])
			{
				std::vector<Xeno::FSplicedMovie> Movies;
				if (!Splice->Results(Movies, bWait))
				{
					return std::string();
				}
				Line += Xeno::FMovieSplice::Summary(Movies);
			}
			else
			{
				Line += "not spliced, the voice disc's own pictures: " + I.VoiceSpliceWhyNot[Number];
			}
			Report += (Report.empty() ? "" : "\n") + Line;
		}
		return Report;
	}

	std::string FSession::Restart()
	{
		FImpl& I = *Impl;
		if (!I.Session || !I.Identity)
		{
			return "not open";
		}
		// The loop and the session read the old game; the scenery caches hold the old VRAM's regions, and a new runtime
		// counts its map loads from the start again, so the map-load check alone would not see the change.
		I.Loop.reset();
		I.Session.reset();
		I.ForgetScenery();
		I.FrameHits.clear();
		I.SceneKey = -1;
		// A sweep judges each map by itself: no picture known from palettes seen on the maps before.
		I.SamePalettePictures.clear();
		return I.PowerOn();
	}

	const std::string& FSession::Language() const
	{
		return Impl->Language;
	}

	std::vector<FSession::FOpenMessage> FSession::OpenMessages() const
	{
		const FImpl& I = *Impl;
		std::vector<FOpenMessage> Open;
		const FFieldProgram* Field = I.Field();
		if (Field == nullptr)
		{
			return Open;
		}
		const FEventContext& Context = Field->Runtime().Context();
		const std::vector<uint8>& Table = Field->Runtime().Map().Messages;
		const TResult<FMessageTable> Parsed = FMessageTable::Parse(Table);
		std::vector<const FFieldMessageWindow*> Windows;
		for (const FFieldMessageWindow& Window : Context.Messages.Windows)
		{
			if (Window.bOpen)
			{
				Windows.push_back(&Window);
			}
		}
		std::sort(Windows.begin(), Windows.end(), [](const FFieldMessageWindow* A, const FFieldMessageWindow* B) { return A->Age < B->Age; });
		for (const FFieldMessageWindow* Window : Windows)
		{
			FOpenMessage Message;
			Message.Map = Context.RunningMap;
			// The frame is the lines' height and 16 pixels more (FieldMessageOpen.cpp, InitWindow).
			Message.Lines = (Window->Rect.Height - 16) / 14;
			Message.bPortrait = Window->bPortrait;
			const std::size_t Size = MesMessageSize(Window->Message);
			Message.Codes.assign(Window->Message.begin(), Window->Message.begin() + static_cast<std::ptrdiff_t>(Size));
			// Its number: the table's message that starts where the window's does.
			for (int32 Index = 0; Parsed && Index < Parsed->Count(); ++Index)
			{
				if (Parsed->String(Index).data() == Window->Message.data())
				{
					Message.Index = Index;
					break;
				}
			}
			Open.push_back(std::move(Message));
		}
		return Open;
	}

	bool FSession::HoldsFieldMap(int Number) const
	{
		const FImpl& I = *Impl;
		return I.Disc != nullptr && I.Index && Weltall::HoldsFieldMap(I.Disc->Image(), *I.Index, Number);
	}

	std::vector<std::string> FSession::TakeMissingNames()
	{
		std::vector<std::string> Names(Impl->MissingNames.begin(), Impl->MissingNames.end());
		Impl->MissingNames.clear();
		return Names;
	}

	FSpritePieceVerdict FSession::ClassifySpriteQuad(const FVram& Vram, const FSpriteQuad& Quad)
	{
		FImpl& I = *Impl;
		// The caller's VRAM changes between calls: nothing worked out over the last one holds (the agreeing palettes' pictures do).
		I.FrameHits.clear();
		I.UsedIndices.clear();
		I.PageStates.clear();
		I.MissingNames.clear();
		const int Hd = I.SpriteHd, Partial = I.SpritePartial, Pieces = I.SpritePieces;
		std::vector<FSurface> Out;
		FCollector Into(Out, true);
		// As BuildWorld pushes a field sprite's piece.
		const std::array<std::array<int16, 2>, 4> Texels{{{Quad.U0, Quad.V0}, {Quad.U1, Quad.V0}, {Quad.U0, Quad.V1}, {Quad.U1, Quad.V1}}};
		std::array<std::array<float, 3>, 4> Places{};
		for (std::size_t Corner = 0; Corner < 4; ++Corner)
		{
			Places[Corner] = ToGodot(ViewPoint(Quad.Matrix, Quad.Corners[Corner]));
		}
		I.PushViewQuadAt(Into, Vram, Places, Texels, Quad.TexturePage, Quad.Clut, true, Quad.ColorCode & 0xFFFFFF, (Quad.ColorCode >> 24 & 1) != 0,
			(Quad.ColorCode >> 25 & 1) != 0, true, true);
		FSpritePieceVerdict Verdict;
		Verdict.Kind = I.SpriteHd > Hd ? 0 : I.SpritePartial > Partial ? 1 : 2;
		if (I.SpritePieces == Pieces)
		{
			Verdict.Kind = -1; // not looked up at all (no pack, or texels outside the page)
		}
		// The texels the lookup took: from the first to the last (PushViewQuadAt's sprite rule).
		const FTexturePage Page = FTexturePage::FromPortAttribute(Quad.TexturePage);
		const FClutPosition Clut = FClutPosition::FromPortAttribute(Quad.Clut);
		const int Columns = Quad.U1 - Quad.U0, Rows = Quad.V1 - Quad.V0;
		const int LastU = std::max(Quad.U0, Quad.U1) - (Columns != 0 ? 1 : 0), LastV = std::max(Quad.V0, Quad.V1) - (Rows != 0 ? 1 : 0);
		const int FirstU = std::min<int>(Quad.U0, Quad.U1), FirstV = std::min<int>(Quad.V0, Quad.V1);
		Verdict.PageX = Page.X;
		Verdict.PageY = Page.Y;
		Verdict.Depth = static_cast<int>(Page.Depth);
		Verdict.ClutX = Clut.X;
		Verdict.ClutY = Clut.Y;
		Verdict.U = FirstU;
		Verdict.V = FirstV;
		Verdict.Width = std::max(1, LastU - FirstU + 1);
		Verdict.Height = std::max(1, LastV - FirstV + 1);
		Verdict.Texels = Verdict.Width * Verdict.Height;
		// Each stretch drawn: its corners 0 and 3 (PushPrimitive's triangles 0 1 2 and 1 3 2) in the piece's quad.
		const auto Along = [&](const float* Pos, std::size_t Edge)
		{
			float Dot = 0.0f, Length = 0.0f;
			for (std::size_t Axis = 0; Axis < 3; ++Axis)
			{
				const float E = Places[Edge][Axis] - Places[0][Axis];
				Dot += (Pos[Axis] - Places[0][Axis]) * E;
				Length += E * E;
			}
			return Length > 0.0f ? Dot / Length : 0.0f;
		};
		for (const FSurface& Surface : Out)
		{
			const FMeshBuffers& Mesh = Surface.Mesh;
			for (std::size_t First = 0; First + 6 <= Mesh.Vertices(); First += 6)
			{
				FSpritePieceDraw Draw;
				Draw.Texture = Surface.Texture;
				const float* P0 = &Mesh.Pos[First * 3];
				const float* P3 = &Mesh.Pos[(First + 4) * 3];
				Draw.Cell = {Along(P0, 1), Along(P0, 2), Along(P3, 1), Along(P3, 2)};
				Draw.Source = {Mesh.Uv[First * 2], Mesh.Uv[First * 2 + 1], Mesh.Uv[(First + 4) * 2], Mesh.Uv[(First + 4) * 2 + 1]};
				if (Draw.Texture.empty())
				{
					Verdict.TexelsFromVram += std::fabs(Draw.Cell[2] - Draw.Cell[0]) * std::fabs(Draw.Cell[3] - Draw.Cell[1]) * Verdict.Texels;
				}
				Verdict.Draws.push_back(std::move(Draw));
			}
		}
		// What the lookup tried: the uploads under the texels (their own names, the reduced palette's, a palette agreeing
		// on their colours), the other palettes the pack has each under, the drawn rectangle's name.
		if (I.PackByUpload.empty())
		{
			for (const auto& [Key, Kind] : I.Pack)
			{
				I.PackByUpload[static_cast<uint32>(Key >> 32)].push_back(static_cast<uint32>(Key));
			}
		}
		const uint32 View = PackTextureView(Page, Clut);
		const std::vector<FBeetleTexturePart> Parts = I.PartsUnder(Vram, Page, Clut, FirstU, FirstV, Verdict.Width, Verdict.Height);
		bool bAllHave = !Parts.empty(), bOtherPalettes = false;
		for (const FBeetleTexturePart& Part : Parts)
		{
			Verdict.Names.push_back({Part.Upload, Part.Palette});
			const bool bOwn = I.InPack(PackKey(Part.Upload, Part.Palette)) != nullptr;
			const bool bReduced = I.InPack(PackKey(Part.Upload, Part.ReducedPalette)) != nullptr;
			const uint64 Through = I.PictureName(Vram, View, Part, true);
			const bool bCovers = Part.U == 0 && Part.V == 0 && Part.Width >= Verdict.Width && Part.Height >= Verdict.Height;
			char Line[256];
			std::snprintf(Line, sizeof(Line), "%s[%s at %d,%d %dx%d of %dx%d units%s: own %d reduced %x:%d through %s", Verdict.Tried.empty() ? "" : " ",
				BeetleTextureFileName({Part.Upload, Part.Palette}).c_str(), Part.U, Part.V, Part.Width, Part.Height, Part.UploadUnitsWide, Part.UploadUnitsHigh,
				bCovers ? ", covers" : "", bOwn ? 1 : 0, Part.ReducedPalette, bReduced ? 1 : 0,
				Through != 0 && !bOwn && !bReduced ? BeetleTextureFileName({static_cast<uint32>(Through >> 32), static_cast<uint32>(Through)}).c_str() : "-");
			Verdict.Tried += Line;
			std::string Others;
			const auto Found = I.PackByUpload.find(Part.Upload);
			if (Found != I.PackByUpload.end())
			{
				for (const uint32 Palette : Found->second)
				{
					if (Palette != Part.Palette && Palette != Part.ReducedPalette)
					{
						char Name[16];
						std::snprintf(Name, sizeof(Name), "%s%x", Others.empty() ? "" : "/", Palette);
						Others += Name;
					}
				}
			}
			Verdict.Tried += " others " + (Others.empty() ? std::string("-") : Others) + "]";
			const bool bHas = bOwn || bReduced || Through != 0;
			bAllHave = bAllHave && bHas;
			bOtherPalettes = bOtherPalettes || (!bHas && !Others.empty());
		}
		bool bRect = false;
		if (Page.Depth == ETextureDepth::Indexed4)
		{
			const uint64 Rect = I.RectKey(Vram, Page, Clut, FirstU, FirstV, Verdict.Width, Verdict.Height);
			bRect = Rect != 0 && I.InPack(Rect) != nullptr;
			Verdict.Tried += " rect " + (Rect != 0 ? BeetleTextureFileName({static_cast<uint32>(Rect >> 32), static_cast<uint32>(Rect)}) : std::string("-"))
				+ (bRect ? " in pack" : " absent");
		}
		if (Verdict.Kind > 0)
		{
			Verdict.Miss = Parts.empty() ? "d" : bAllHave || bRect ? "c" : bOtherPalettes ? "b" : "a";
		}
		return Verdict;
	}

	std::string FSession::DebugActorPieces(int Actor)
	{
		FImpl& I = *Impl;
		const FFieldFrame* Frame = I.Field() != nullptr ? I.Frame() : nullptr;
		if (Frame == nullptr)
		{
			return {};
		}
		const FVram& Vram = I.Field()->Drawing().Vram();
		std::string Out;
		for (const FFieldCharacterQuad& Character : Frame->Quads)
		{
			if (Character.Character >= Frame->Characters.size() || static_cast<int>(Frame->Characters[Character.Character].BlendKey >> 3) != Actor
				|| Frame->Characters[Character.Character].bOnFloor)
			{
				continue;
			}
			const FSpriteQuad& Quad = Character.Quad;
			const FSpritePieceVerdict Verdict = ClassifySpriteQuad(Vram, Quad);
			const std::array<float, 3> C0 = ViewPoint(FGteMatrix::Identity(), Quad.Corners[0]), C3 = ViewPoint(FGteMatrix::Identity(), Quad.Corners[3]);
			char Head[400];
			std::snprintf(Head, sizeof(Head),
				"{\"actor\":%d,\"x0\":%g,\"y0\":%g,\"x1\":%g,\"y1\":%g,\"u\":%d,\"v\":%d,\"w\":%d,\"h\":%d,\"page\":[%d,%d,%d],\"clut\":[%d,%d],\"kind\":%d,\"miss\":\"%s\",\"texels\":\"",
				Actor, C0[0], C0[1], C3[0], C3[1], Verdict.U, Verdict.V, Verdict.Width, Verdict.Height, Verdict.PageX, Verdict.PageY, Verdict.Depth, Verdict.ClutX,
				Verdict.ClutY, Verdict.Kind, Verdict.Miss.c_str());
			Out += Head;
			// The texels shown, first to last, through the CLUT (alpha 0 for colour 0).
			const int Per = TexelsPerUnit(static_cast<ETextureDepth>(Verdict.Depth));
			for (int V = Verdict.V; V < Verdict.V + Verdict.Height; ++V)
			{
				for (int U = Verdict.U; U < Verdict.U + Verdict.Width; ++U)
				{
					const uint16 Word = Vram.TexelAt(Verdict.PageX + U / Per, Verdict.PageY + V);
					const uint16 Colour = Per == 4 ? Vram.TexelAt(Verdict.ClutX + (Word >> ((U & 3) * 4) & 15), Verdict.ClutY)
						: Per == 2 ? Vram.TexelAt(Verdict.ClutX + (Word >> ((U & 1) * 8) & 255), Verdict.ClutY) : Word;
					char Texel[12];
					std::snprintf(Texel, sizeof(Texel), "%02x%02x%02x%02x", (Colour & 31) * 255 / 31, (Colour >> 5 & 31) * 255 / 31, (Colour >> 10 & 31) * 255 / 31,
						Colour == 0 ? 0 : 255);
					Out += Texel;
				}
			}
			Out += "\",\"draws\":[";
			for (std::size_t Draw = 0; Draw < Verdict.Draws.size(); ++Draw)
			{
				const FSpritePieceDraw& D = Verdict.Draws[Draw];
				std::string Path = D.Texture;
				std::replace(Path.begin(), Path.end(), '\\', '/');
				char Body[160];
				std::snprintf(Body, sizeof(Body), "\",\"cell\":[%g,%g,%g,%g],\"src\":[%g,%g,%g,%g]}", D.Cell[0], D.Cell[1], D.Cell[2], D.Cell[3], D.Source[0],
					D.Source[1], D.Source[2], D.Source[3]);
				Out += std::string(Draw ? "," : "") + "{\"t\":\"" + Path + Body;
			}
			std::string Tried = Verdict.Tried;
			std::replace(Tried.begin(), Tried.end(), '"', '\'');
			Out += "],\"tried\":\"" + Tried + "\"}\n";
		}
		return Out;
	}

	std::string FSession::SetAliasIndex(const std::string& Path)
	{
		FImpl& I = *Impl;
		I.AliasBySize.clear();
		I.AliasFound.clear();
		I.UpdateAliasOn();
		if (Path.empty())
		{
			return {};
		}
		std::ifstream File(std::filesystem::u8path(Path), std::ios::binary);
		char Magic[4] = {};
		uint32 Version = 0, Count = 0;
		File.read(Magic, 4);
		File.read(reinterpret_cast<char*>(&Version), 4);
		File.read(reinterpret_cast<char*>(&Count), 4);
		if (!File || std::string(Magic, 4) != "XALI" || Version != 1)
		{
			return "not an alias index: " + Path;
		}
		for (uint32 Entry = 0; Entry < Count; ++Entry)
		{
			uint32 Upload = 0, Palette = 0;
			uint16 Wide = 0, High = 0;
			File.read(reinterpret_cast<char*>(&Upload), 4);
			File.read(reinterpret_cast<char*>(&Palette), 4);
			File.read(reinterpret_cast<char*>(&Wide), 2);
			File.read(reinterpret_cast<char*>(&High), 2);
			FImpl::FAliasEntry Alias;
			Alias.Key = PackKey(Upload, Palette);
			Alias.Texels.resize(static_cast<std::size_t>(Wide) * High);
			File.read(reinterpret_cast<char*>(Alias.Texels.data()), static_cast<std::streamsize>(Alias.Texels.size() * 2));
			if (!File)
			{
				I.AliasBySize.clear();
				I.UpdateAliasOn();
				return "alias index cut short: " + Path;
			}
			I.AliasBySize[static_cast<uint32>(Wide) << 16 | High].push_back(std::move(Alias));
		}
		I.UpdateAliasOn();
		if (const char* Report = std::getenv("XENO_ALIAS_REPORT"); Report != nullptr && I.AliasReport == nullptr)
		{
			I.AliasReport = std::fopen(Report, "ab");
		}
		return {};
	}

	std::string FSession::SetAliasTable(const std::string& Path)
	{
		FImpl& I = *Impl;
		I.AliasByUpload.clear();
		I.AliasByTexels.clear();
		I.AliasFound.clear();
		I.UpdateAliasOn();
		if (Path.empty())
		{
			return {};
		}
		std::ifstream File(std::filesystem::u8path(Path), std::ios::binary);
		if (!File)
		{
			return "alias table unreadable: " + Path;
		}
		// "kind,width,height,hash,palette,picture[,added]" a line; '#' begins a comment; a picture "?" is a line to fill in.
		std::string Line, FirstBad;
		int Number = 0, Bad = 0;
		while (std::getline(File, Line))
		{
			++Number;
			if (const std::size_t Hash = Line.find('#'); Hash != std::string::npos)
			{
				Line.erase(Hash);
			}
			while (!Line.empty() && (Line.back() == '\r' || Line.back() == ' ' || Line.back() == '\t'))
			{
				Line.pop_back();
			}
			if (Line.find_first_not_of(" \t") == std::string::npos)
			{
				continue;
			}
			std::vector<std::string> Fields;
			for (std::size_t From = 0;;)
			{
				const std::size_t Comma = Line.find(',', From);
				std::string Field = Line.substr(From, Comma == std::string::npos ? std::string::npos : Comma - From);
				const std::size_t First = Field.find_first_not_of(" \t"), Last = Field.find_last_not_of(" \t");
				Fields.push_back(First == std::string::npos ? std::string() : Field.substr(First, Last - First + 1));
				if (Comma == std::string::npos)
				{
					break;
				}
				From = Comma + 1;
			}
			const auto Hex = [](const std::string& Text, uint32& Value) {
				char* End = nullptr;
				Value = static_cast<uint32>(std::strtoul(Text.c_str(), &End, 16));
				return !Text.empty() && Text.size() <= 8 && End != nullptr && *End == '\0';
			};
			uint32 Hashed = 0, Palette = 0;
			const int Wide = Fields.size() >= 6 ? std::atoi(Fields[1].c_str()) : 0, High = Fields.size() >= 6 ? std::atoi(Fields[2].c_str()) : 0;
			const std::optional<FBeetleTextureName> Picture = Fields.size() >= 6 ? BeetleTextureNameOf(Fields[5]) : std::nullopt;
			const bool bUpload = !Fields.empty() && Fields[0] == "upload";
			const bool bKind = bUpload || (!Fields.empty() && (Fields[0] == "region-rect" || Fields[0] == "region-piece" || Fields[0] == "port-rect" || Fields[0] == "port-piece"));
			if (Fields.size() >= 6 && Fields[5] == "?")
			{
				continue;
			}
			if (Fields.size() < 6 || Fields.size() > 7 || !bKind || Wide < 1 || Wide > 256 || High < 1 || High > 256 || !Hex(Fields[3], Hashed) || !Hex(Fields[4], Palette)
				|| !Picture)
			{
				++Bad;
				FirstBad = FirstBad.empty() ? std::to_string(Number) : FirstBad;
				continue;
			}
			FImpl::FAliasRow Row;
			Row.Key = PackKey(Picture->Upload, Picture->Palette);
			Row.Palette = Palette;
			Row.Wide = Wide;
			Row.High = High;
			bool bAddedRead = true;
			if (Fields.size() == 7)
			{
				// The texels the game draws that the picture's original lacked: "u:v" separated by spaces.
				for (std::size_t From = 0; From < Fields[6].size();)
				{
					const std::size_t Space = std::min(Fields[6].find(' ', From), Fields[6].size());
					const std::string Texel = Fields[6].substr(From, Space - From);
					From = Space + 1;
					if (Texel.empty())
					{
						continue;
					}
					const std::size_t Colon = Texel.find(':');
					const int U = Colon != std::string::npos ? std::atoi(Texel.substr(0, Colon).c_str()) : -1;
					const int V = Colon != std::string::npos ? std::atoi(Texel.substr(Colon + 1).c_str()) : -1;
					if (U < 0 || U >= Wide || V < 0 || V >= High)
					{
						bAddedRead = false;
						break;
					}
					Row.Added.push_back(static_cast<uint32>(U) | static_cast<uint32>(V) << 16);
				}
			}
			if (!bAddedRead)
			{
				++Bad;
				FirstBad = FirstBad.empty() ? std::to_string(Number) : FirstBad;
				continue;
			}
			// An upload by its Beetle name (its units' CRC and the palette's); a region by its texels' CRC and size (RegionAlias's Own).
			const uint64 Key = bUpload ? PackKey(Hashed, Palette) : static_cast<uint64>(Hashed) << 32 | static_cast<uint64>(Wide) << 16 | static_cast<uint64>(High);
			(bUpload ? I.AliasByUpload : I.AliasByTexels)[Key] = std::move(Row);
		}
		I.UpdateAliasOn();
		return Bad == 0 ? std::string() : "alias table " + Path + ": " + std::to_string(Bad) + " lines not understood (the first: line " + FirstBad + ")";
	}

	int FSession::AliasTableRows() const
	{
		return static_cast<int>(Impl->AliasByUpload.size() + Impl->AliasByTexels.size());
	}

	std::string FSession::SetAliasRecord(const std::string& Path)
	{
		FImpl& I = *Impl;
		if (I.AliasRecord != nullptr)
		{
			std::fclose(I.AliasRecord);
			I.AliasRecord = nullptr;
		}
		I.AliasFound.clear();
		if (!Path.empty())
		{
			std::error_code SizeError;
			const bool bNew = !std::filesystem::exists(std::filesystem::u8path(Path)) || std::filesystem::file_size(std::filesystem::u8path(Path), SizeError) == 0;
#ifdef _WIN32
			I.AliasRecord = _wfopen(std::filesystem::u8path(Path).c_str(), L"ab");
#else
			I.AliasRecord = std::fopen(Path.c_str(), "ab");
#endif
			if (I.AliasRecord == nullptr)
			{
				I.UpdateAliasOn();
				return "alias record unwritable: " + Path;
			}
			if (bNew)
			{
				std::fprintf(I.AliasRecord, "# kind,width,height,hash,palette,picture,added - recorded by the bridge (FSession::SetAliasRecord); picture '?': none found\n");
			}
		}
		I.UpdateAliasOn();
		return {};
	}

	void FSession::ForgetSamePalettes()
	{
		Impl->SamePalettePictures.clear();
	}

	std::string FSession::TakeSpriteMisses()
	{
		std::string Out;
		for (const auto& [Key, Count] : Impl->SpriteMisses)
		{
			Out += Key.first + "," + Key.second + "," + std::to_string(Count) + "\n";
		}
		Impl->SpriteMisses.clear();
		return Out;
	}

	std::string FSession::TakeSpritePalettes()
	{
		std::string Out;
		for (const auto& [Key, Entry] : Impl->SpritePalettes)
		{
			char Line[96];
			std::snprintf(Line, sizeof(Line), "%x,%x,%d,%d,%d,%lld,", static_cast<uint32>(Key >> 32), static_cast<uint32>(Key), Entry.ClutX, Entry.ClutY,
				Entry.Depth, Entry.Pieces);
			Out += Line + Entry.Colours + "\n";
		}
		Impl->SpritePalettes.clear();
		return Out;
	}

	std::string FSession::PackFramesText(const std::string& Name) const
	{
		std::string Inner;
		std::vector<uint8_t> Text;
		const std::shared_ptr<const FPackZip> Zip = Impl->PackFrames.empty() ? nullptr : PackZipOf(Impl->PackFrames, Inner);
		if (Zip == nullptr || !Zip->Read(Inner + "/" + Name, Text))
		{
			return {};
		}
		return std::string(Text.begin(), Text.end());
	}

	std::array<std::string, 3> FSession::PackPartRoots() const
	{
		return {Impl->PackFrames, Impl->PackGround, Impl->PackWorld};
	}

	std::string FSession::SetFramesFix(const std::string& Path)
	{
		std::error_code Error;
		if (!std::filesystem::is_regular_file(std::filesystem::u8path(Path), Error))
		{
			return "no frames fix at " + Path;
		}
		WholeFrames.ReadArchive(Path, true);
		return {};
	}

	std::string FSession::SetPack(const std::string& Folder)
	{
		FImpl& I = *Impl;
		I.Pack.clear();
		I.PackByUpload.clear();
		I.AliasFound.clear();
		I.ForgetScenery();
		I.PackFolder = Folder;
		// XENO_ALIAS=<index> (headless tools): pictures found by content for uploads the pack has no name for (SetAliasIndex);
		// XENO_ALIAS_TABLE=<csv>: the table of them (SetAliasTable); XENO_ALIAS_RECORD=<csv>: each lookup written as its line.
		if (const char* Alias = std::getenv("XENO_ALIAS"); Alias != nullptr && I.AliasBySize.empty())
		{
			if (const std::string Error = SetAliasIndex(Alias); !Error.empty())
			{
				std::fprintf(stderr, "alias: %s\n", Error.c_str());
			}
		}
		if (const char* Table = std::getenv("XENO_ALIAS_TABLE"); Table != nullptr && I.AliasByUpload.empty() && I.AliasByTexels.empty())
		{
			if (const std::string Error = SetAliasTable(Table); !Error.empty())
			{
				std::fprintf(stderr, "alias: %s\n", Error.c_str());
			}
		}
		if (const char* Record = std::getenv("XENO_ALIAS_RECORD"); Record != nullptr && I.AliasRecord == nullptr)
		{
			if (const std::string Error = SetAliasRecord(Record); !Error.empty())
			{
				std::fprintf(stderr, "alias: %s\n", Error.c_str());
			}
		}
		if (IsPackZipPath(Folder))
		{
			// The pack in one zip, read in place (xeno_pack_zip.h): its pictures are looked up by name, none is unpacked.
			std::shared_ptr<const FPackZip> Zip;
			if (const std::string ZipError = OpenPackZip(Folder, Zip); !ZipError.empty())
			{
				return ZipError;
			}
			Zip->ForEachName([&I](const std::string& File) {
				const std::size_t Dot = File.rfind('.');
				const std::string Extension = File.substr(Dot);
				const uint8 Kind = Extension == ".png" ? 2 : 1;
				if (const auto Name = BeetleTextureNameOf(File.substr(0, Dot)))
				{
					uint8& Have = I.Pack[PackKey(Name->Upload, Name->Palette)];
					Have = std::max(Have, Kind);
				}
			});
			if (Zip->SkippedEntries() > 0)
			{
				std::fprintf(stderr, "pack zip: %d pictures are not stored (compressed): they are left out\n", Zip->SkippedEntries());
			}
			I.AddPackOverlay();
			I.TakePackParts(Folder, *Zip);
			return {};
		}
		std::error_code Error;
		for (std::filesystem::directory_iterator Entry(std::filesystem::u8path(Folder), Error), End; !Error && Entry != End; Entry.increment(Error))
		{
			const std::filesystem::path& Path = Entry->path();
			const std::string Extension = Path.extension().string();
			const uint8 Kind = Extension == ".png" ? 2 : Extension == ".bc7" ? 1 : 0;
			if (Kind == 0)
			{
				continue;
			}
			if (const auto Name = BeetleTextureNameOf(Path.stem().string()))
			{
				uint8& Have = I.Pack[PackKey(Name->Upload, Name->Palette)];
				Have = std::max(Have, Kind);
			}
		}
		I.AddPackOverlay();
		return Error ? "pack unreadable: " + Error.message() : std::string{};
	}

	void FSession::SetPictureReader(FReadPicture Reader)
	{
		Impl->Reader = std::move(Reader);
	}

	std::vector<uint8_t> FSession::PageImage(const std::string& Key, int& Size) const
	{
		return BuildPage(PageJob(Key), Impl->Reader, Size);
	}

	bool FSession::TexelsCutOut(uint32_t View, int U0, int V0, int U1, int V1)
	{
		const FVram* Vram = Impl->SceneVram();
		if (Vram == nullptr)
		{
			return false;
		}
		const std::array<std::array<float, 2>, 4> Texels{{{static_cast<float>(U0), static_cast<float>(V0)}, {static_cast<float>(U1), static_cast<float>(V1)}}};
		return Impl->TexelsCutOut(*Vram, TextureViewPage(View), TextureViewClut(View), Texels, 2);
	}

	FPageJob FSession::PageJob(const std::string& Key) const
	{
		const FImpl& I = *Impl;
		FPageJob Job;
		Job.Texels.assign(256 * 256 * 4, 0);
		const FVram* SceneVram = I.SceneVram();
		if (SceneVram == nullptr || Key.size() < 5)
		{
			return Job;
		}
		const uint32 View = static_cast<uint32>(std::strtoul(Key.c_str() + 5, nullptr, 16));
		const FTexturePage Page = TextureViewPage(View);
		const FClutPosition Clut = TextureViewClut(View);
		const FVram& Vram = *SceneVram;
		// The page's own texels through its CLUT.
		for (int V = 0; V < 256; ++V)
		{
			for (int U = 0; U < 256; ++U)
			{
				uint16 Texel = 0;
				if (Page.Depth == ETextureDepth::Indexed4)
				{
					const uint16 Word = Vram.TexelAt(Page.X + (U >> 2), Page.Y + V);
					Texel = Vram.TexelAt(Clut.X + (Word >> ((U & 3) * 4) & 15), Clut.Y);
				}
				else if (Page.Depth == ETextureDepth::Indexed8)
				{
					const uint16 Word = Vram.TexelAt(Page.X + (U >> 1), Page.Y + V);
					Texel = Vram.TexelAt(Clut.X + (Word >> ((U & 1) * 8) & 255), Clut.Y);
				}
				else
				{
					Texel = Vram.TexelAt(Page.X + U, Page.Y + V);
				}
				uint8_t* Pixel = &Job.Texels[(static_cast<std::size_t>(V) * 256 + U) * 4];
				if (Texel != 0)
				{
					Pixel[0] = static_cast<uint8_t>((Texel & 31) * 255 / 31);
					Pixel[1] = static_cast<uint8_t>((Texel >> 5 & 31) * 255 / 31);
					Pixel[2] = static_cast<uint8_t>((Texel >> 10 & 31) * 255 / 31);
					Pixel[3] = 255;
				}
			}
		}
		// Each upload the pack has a picture of.
		Job.Per = TexelsPerUnit(Page.Depth);
		const FImpl::FCallerScope Caller(I.PictureCaller, FImpl::SceneryCaller);
		for (const FBeetleTexturePart& Part : BeetleTextureParts(Vram, FImpl::WholePage(View)))
		{
			const uint64 Name = I.PictureName(Vram, View, Part);
			const uint8* Kind = Name != 0 ? I.InPack(Name) : nullptr;
			if (Kind == nullptr)
			{
				continue;
			}
			Job.Parts.push_back({I.PathOf(Name, *Kind), Part.U, Part.V, Part.Width, Part.Height, Part.FromU, Part.FromV, Part.UploadUnitsWide,
				Part.UploadUnitsHigh});
		}
		return Job;
	}

	bool FSession::PageChangesOften(const std::string& Key)
	{
		// "page:<view>-<state>": the view alone counts its states (map 378's moving surface: 256 of each of two pages).
		return ++Impl->PageStatesAsked[Key.substr(0, Key.rfind('-'))] > PageStatesKeptWhole;
	}

	std::vector<uint8_t> FSession::BuildPage(const FPageJob& Job, const FReadPicture& Reader, int& Size)
	{
		Size = 256 * PageScale;
		std::vector<uint8_t> Out(static_cast<std::size_t>(Size) * Size * 4, 0);
		const auto Put = [&](int X, int Y, const uint8_t* Rgb, bool bVisible) {
			uint8_t* Pixel = &Out[(static_cast<std::size_t>(Y) * Size + X) * 4];
			Pixel[0] = bVisible ? Rgb[0] : 0;
			Pixel[1] = bVisible ? Rgb[1] : 0;
			Pixel[2] = bVisible ? Rgb[2] : 0;
			Pixel[3] = bVisible ? 255 : 0;
		};
		// The page's own texels, each PageScale square.
		if (Job.Texels.size() == 256 * 256 * 4)
		{
			for (int V = 0; V < 256; ++V)
			{
				for (int U = 0; U < 256; ++U)
				{
					const uint8_t* Texel = &Job.Texels[(static_cast<std::size_t>(V) * 256 + U) * 4];
					for (int Y = 0; Y < PageScale; ++Y)
					{
						for (int X = 0; X < PageScale; ++X)
						{
							Put(U * PageScale + X, V * PageScale + Y, Texel, Texel[3] != 0);
						}
					}
				}
			}
		}
		if (!Reader)
		{
			return Out;
		}
		// Each upload the pack has a picture of, as Beetle scales it: whole picture units per upload unit and rows per row.
		const int Per = Job.Per;
		std::vector<uint8_t> Picture;
		for (const FPageJob::FPart& Part : Job.Parts)
		{
			int Width = 0, Height = 0;
			if (!Reader(Part.Path, Picture, Width, Height))
			{
				continue;
			}
			const int PerUnit = Width / std::max<int>(1, Part.UploadUnitsWide);
			const int PerRow = Height / std::max<int>(1, Part.UploadUnitsHigh);
			if (PerUnit == 0 || PerRow == 0)
			{
				continue;
			}
			const double ScaleU = static_cast<double>(PerUnit) / Per;
			for (int Y = 0; Y < Part.Height * PageScale; ++Y)
			{
				const int From = std::min(Height - 1, static_cast<int>((Part.FromV + (Y + 0.5) / PageScale) * PerRow));
				for (int X = 0; X < Part.Width * PageScale; ++X)
				{
					const int Across = std::min(Width - 1, static_cast<int>((Part.FromU + (X + 0.5) / PageScale) * ScaleU));
					const uint8_t* Source = &Picture[(static_cast<std::size_t>(From) * Width + Across) * 4];
					const int ToX = Part.U * PageScale + X, ToY = Part.V * PageScale + Y;
					if (ToX < Size && ToY < Size)
					{
						// The pack's rule: only (0, 0, 0, 0) is transparent.
						Put(ToX, ToY, Source, (Source[0] | Source[1] | Source[2] | Source[3]) != 0);
					}
				}
			}
		}
		return Out;
	}

	void FSession::SetLazyTextures(bool bLazy)
	{
		Impl->bLazy = bLazy;
	}

	void FSession::ForgetTexture(const std::string& Key)
	{
		Impl->Ready.erase(Key);
		Impl->Wanted.erase(Key);
	}

	void FSession::MarkTextureReady(const std::string& Key)
	{
		Impl->Ready.insert(Key);
		Impl->Wanted.erase(Key);
	}

	void FSession::ForgetReadyPages()
	{
		Impl->ForgetReadyPages();
	}

	std::vector<uint8_t> FSession::TexelKinds(const std::string& Key, int& Width, int& Height) const
	{
		const auto Found = Impl->KindsOf.find(Key);
		if (Found == Impl->KindsOf.end())
		{
			Width = Height = 0;
			return {};
		}
		Width = Found->second.Width;
		Height = Found->second.Height;
		return Found->second.Blends;
	}

	bool FSession::TexelKindsMixed(const std::string& Key) const
	{
		const auto Found = Impl->KindsOf.find(Key);
		return Found != Impl->KindsOf.end() && Found->second.bMixed;
	}

	std::vector<std::string> FSession::TakeWantedTextures()
	{
		std::vector<std::string> Out(Impl->Wanted.begin(), Impl->Wanted.end());
		Impl->Wanted.clear();
		return Out;
	}

	bool FSession::PageCurrent(const std::string& Key)
	{
		const FVram* SceneVram = Impl->SceneVram();
		const std::size_t Dash = Key.find('-');
		if (SceneVram == nullptr || Key.rfind("page:", 0) != 0 || Dash == std::string::npos)
		{
			return false;
		}
		const uint32 View = static_cast<uint32>(std::strtoul(Key.c_str() + 5, nullptr, 16));
		Impl->PageStates.erase(View);
		return Impl->PageState(*SceneVram, View) == static_cast<uint32>(std::strtoul(Key.c_str() + Dash + 1, nullptr, 16));
	}

	std::vector<std::string> FSession::TakePrefetchTextures()
	{
		std::vector<std::string> Out;
		Out.reserve(Impl->Prefetch.size());
		for (std::string& Key : Impl->Prefetch)
		{
			if (Impl->Ready.count(Key) == 0)
			{
				Out.push_back(std::move(Key));
			}
		}
		Impl->Prefetch.clear();
		return Out;
	}

	std::string FSession::SetPagePack(const std::string& Folder)
	{
		FImpl& I = *Impl;
		I.PagePack.clear();
		I.PagePackFolder = Folder;
		if (IsPackZipPath(Folder))
		{
			std::shared_ptr<const FPackZip> Zip;
			if (const std::string ZipError = OpenPackZip(Folder, Zip); !ZipError.empty())
			{
				return ZipError;
			}
			Zip->ForEachName([&I](const std::string& File) {
				const std::size_t Dot = File.rfind('.');
				const uint8 Kind = File.compare(Dot, std::string::npos, ".png") == 0 ? 2 : 1;
				if (const auto Name = BeetleTextureNameOf(File.substr(0, Dot)))
				{
					uint8& Have = I.PagePack[PackKey(Name->Upload, Name->Palette)];
					Have = std::max(Have, Kind);
				}
			});
			return {};
		}
		std::error_code Error;
		for (std::filesystem::directory_iterator Entry(std::filesystem::u8path(Folder), Error), End; !Error && Entry != End; Entry.increment(Error))
		{
			const std::string Extension = Entry->path().extension().string();
			const uint8 Kind = Extension == ".png" ? 2 : Extension == ".bc7" ? 1 : 0;
			if (const auto Name = Kind != 0 ? BeetleTextureNameOf(Entry->path().stem().string()) : std::nullopt)
			{
				uint8& Have = I.PagePack[PackKey(Name->Upload, Name->Palette)];
				Have = std::max(Have, Kind);
			}
		}
		return Error ? "page pack unreadable: " + Error.message() : std::string{};
	}

	int FSession::PackPictures() const
	{
		return static_cast<int>(Impl->Pack.size());
	}

	void FSession::SetOptions(const FDrawOptions& Options)
	{
		Impl->Options = Options;
		// The palette hold's anchors outlive a change of options: the scene is the same, drawn with or without the pack.
		auto Anchors = std::move(Impl->PaletteSeen);
		Impl->ForgetScenery();
		Impl->PaletteSeen = std::move(Anchors);
	}

	std::string FSession::EnterField(int Number)
	{
		FImpl& I = *Impl;
		if (!I.Session)
		{
			return "not open";
		}
		if (!Testing::CopyNewGameParty(I.Disc->Image(), *I.Index, I.Session->Game()))
		{
			return "new-game party file missing";
		}
		auto Loop = FGameLoop::EnterField(*I.Session, static_cast<uint16>(Number));
		if (!Loop)
		{
			return Loop.Error().Message;
		}
		I.Loop = std::move(*Loop);
		I.ResetScreens();
		I.RollFrom(std::nullopt, "");
		return {};
	}

	std::string FSession::EnterFieldKeeping(int Number)
	{
		FImpl& I = *Impl;
		if (!I.Session)
		{
			return "not open";
		}
		auto Loop = FGameLoop::EnterField(*I.Session, static_cast<uint16>(Number));
		if (!Loop)
		{
			return Loop.Error().Message;
		}
		I.Loop = std::move(*Loop);
		I.ForgetGame();
		return {};
	}

	std::string FSession::EnterWorldMap(int Story, int Scene, int Entrance)
	{
		FImpl& I = *Impl;
		if (!I.Session)
		{
			return "not open";
		}
		if (!Testing::CopyNewGameParty(I.Disc->Image(), *I.Index, I.Session->Game()))
		{
			return "new-game party file missing";
		}
		// The world map's places are numbered from 400h; the story's progress is the first saved event variable.
		constexpr uint16 FirstWorldMapPlace = 0x400;
		FGameState& Game = I.Session->Game();
		Game.SetSavedEventVariable(0, static_cast<uint16>(Story));
		Game.SetWorldMapPlace(FirstWorldMapPlace, static_cast<uint16>(Entrance), 0, static_cast<uint16>(Scene));
		auto Loop = FGameLoop::EnterWorldMap(*I.Session);
		if (!Loop)
		{
			return Loop.Error().Message;
		}
		I.Loop = std::move(*Loop);
		I.ResetScreens();
		I.RollFrom(std::nullopt, "");
		return {};
	}

	std::vector<int> FSession::WorldMapArrivals() const
	{
		std::vector<int> Ids;
		if (const FWorldMapProgram* Map = Impl->WorldMap())
		{
			for (const FWorldMapEntrance& Arrival : Map->Runtime().Scene().Entrances)
			{
				Ids.push_back(Arrival.Id);
			}
		}
		return Ids;
	}

	std::string FSession::AskBattling(const std::array<int, 6>& Parameters)
	{
		FImpl& I = *Impl;
		FFieldProgram* Running = I.Loop ? I.Loop->Field() : nullptr;
		if (Running == nullptr)
		{
			return "no field runs";
		}
		// As FE BF leaves the field's requests (EventOpsPrograms.cpp, StartBattling).
		FEventRequests& Requests = Running->Runtime().Context().Requests;
		for (std::size_t Byte = 0; Byte < Parameters.size(); ++Byte)
		{
			Requests.BattlingParameters[Byte] = static_cast<uint8>(Parameters[Byte]);
		}
		Requests.bLeavingField = true;
		Requests.bBattling = true;
		++I.CheatsSince;
		return {};
	}

	std::string FSession::AskFieldMovie(int Number, int EndFrame)
	{
		FImpl& I = *Impl;
		FFieldProgram* Running = I.Loop ? I.Loop->Field() : nullptr;
		if (Running == nullptr)
		{
			return "no field runs";
		}
		// As FE 60 of kind 2 leaves the request (full screen, 24-bit colour), skippable.
		constexpr uint16 FullScreenTrueColour = 2;
		constexpr int16 ScreenWidth = 0x140;
		constexpr int16 PictureHeight = 0x100;
		constexpr int16 LowerBuffer = 0x100;
		FEventContext& Context = Running->Runtime().Context();
		FFieldMovieRequest& Movie = Context.Requests.Movie;
		Movie = {};
		Movie.Movie = static_cast<uint16>(Number);
		Movie.StartFrame = 1;
		Movie.EndFrame = static_cast<uint16>(EndFrame);
		Movie.Flags = FFieldMovieRequest::Skippable;
		Movie.Kind = FullScreenTrueColour;
		Movie.Width = ScreenWidth;
		Movie.Height = PictureHeight;
		Movie.Buffers = {0, 0, 0, LowerBuffer};
		Movie.bTrueColour = true;
		Context.MovieView = EFieldMovieView::FullScreen;
		Context.Requests.bMovie = true;
		++I.CheatsSince;
		return {};
	}

	std::string FSession::DebugBattlingSites(int First, int Last) const
	{
		const FImpl& I = *Impl;
		if (!I.Session)
		{
			return "not open\n";
		}
		std::string Out;
		char Line[256];
		constexpr uint8 StartBattling = 0xBF;
		for (int Map = std::max(First, 0); Map <= std::min(Last, FieldMapCount - 1); ++Map)
		{
			auto Archive = LoadFieldArchive(I.Disc->Image(), *I.Index, Map);
			if (!Archive)
			{
				continue;
			}
			const std::vector<uint8>& Code = Archive->Section(EFieldSection::EventScripts);
			for (std::size_t At = 0; At + 1 < Code.size(); ++At)
			{
				if (Code[At] != EventOpcode::ExtendedPrefix || Code[At + 1] != StartBattling)
				{
					continue;
				}
				const std::optional<FEventInstruction> Read = ReadEventInstruction(Code, At);
				if (!Read || Read->Shape == nullptr || Read->Operands == nullptr || Read->Operands->Count != 6)
				{
					continue;
				}
				std::snprintf(Line, sizeof(Line), "map %d at %zu:", Map, At);
				Out += Line;
				for (int Operand = 0; Operand < 6; ++Operand)
				{
					const int32 Value = Read->Values[static_cast<std::size_t>(Operand)];
					// A Value operand: a constant of 15 bits where bit 15 is set, else a variable's address.
					if ((Value & 0x8000) != 0)
					{
						std::snprintf(Line, sizeof(Line), " %d", Value & 0x7FFF);
					}
					else
					{
						std::snprintf(Line, sizeof(Line), " v%04x", Value & 0xFFFF);
					}
					Out += Line;
				}
				Out += "\n";
			}
		}
		return Out;
	}

	std::string FSession::PowerOn()
	{
		FImpl& I = *Impl;
		if (!I.Session)
		{
			return "not open";
		}
		auto Loop = FGameLoop::PowerOn(*I.Session, *I.Executable);
		if (!Loop)
		{
			return Loop.Error().Message;
		}
		I.Loop = std::move(*Loop);
		I.ResetScreens();
		I.RollFrom(std::nullopt, "");
		return {};
	}

	std::string FSession::LoadCard(const std::string& CardPath, int Slot, std::string& Listing)
	{
		FImpl& I = *Impl;
		if (!I.Session)
		{
			return "not open";
		}
		std::ifstream File(std::filesystem::u8path(CardPath), std::ios::binary);
		const std::vector<uint8> Bytes((std::istreambuf_iterator<char>(File)), std::istreambuf_iterator<char>());
		auto Saves = ReadCardImageSaves(Bytes);
		if (!Saves)
		{
			return Saves.Error().Message;
		}
		char Line[160];
		for (std::size_t Save = 0; Save < Saves->size(); ++Save)
		{
			const FOriginalSave& Found = (*Saves)[Save];
			const auto Party = Found.Party();
			std::snprintf(Line, sizeof(Line), "%zu: story %u, played %u s, party %u %u %u\n", Save, Found.StoryProgress(), Found.PlayTime(), Party[0],
				Party[1], Party[2]);
			Listing += Line;
		}
		if (Slot < 0)
		{
			return {};
		}
		if (static_cast<std::size_t>(Slot) >= Saves->size())
		{
			return "no save " + std::to_string(Slot) + " on the card";
		}
		const auto Tables = FGearPartTables::Load(I.Disc->Image(), *I.Index);
		if (!Tables)
		{
			return Tables.Error().Message;
		}
		auto Loaded = LoadOriginalSave((*Saves)[static_cast<std::size_t>(Slot)], I.Session->Game(), *Tables, I.Session->Text().NameTables);
		if (!Loaded)
		{
			return Loaded.Error().Message;
		}
		FGameState& Game = I.Session->Game();
		Game = std::move(*Loaded);
		// As the game's own load leaves it (Tests/Support/StorySweepExplore.cpp): the party by the save point.
		constexpr int32 LoadedEntrance = 0x2A;
		constexpr uint8 LoadedResult = 2;
		constexpr uint16 PlaceMapBits = 0x3FFF;
		const bool bWorldMap = LoadedGameProgram(Game) == EGameProgram::WorldMap;
		if (!bWorldMap)
		{
			Game.SetFieldEntrance(Game.SavedEventVariable(LoadedEntrance));
		}
		Game.ProgramResult = LoadedResult;
		auto Loop = bWorldMap ? FGameLoop::EnterWorldMap(*I.Session) : FGameLoop::EnterField(*I.Session, static_cast<uint16>(Game.Place() & PlaceMapBits));
		if (!Loop)
		{
			return Loop.Error().Message;
		}
		I.Loop = std::move(*Loop);
		I.ResetScreens();
		I.RollFrom(std::nullopt, "");
		return {};
	}

	std::string FSession::SaveState(const std::string& Path)
	{
		FImpl& I = *Impl;
		if (!I.Loop)
		{
			return "no game running";
		}
		auto Captured = CaptureSaveState(*I.Loop, *I.Session);
		if (!Captured)
		{
			return Captured.Error().Message;
		}
		if (!*Captured)
		{
			return "not now: only where the player has control";
		}
		const std::vector<uint8> Bytes = WriteSaveState(**Captured);
		std::ofstream File(std::filesystem::u8path(Path), std::ios::binary);
		File.write(reinterpret_cast<const char*>(Bytes.data()), static_cast<std::streamsize>(Bytes.size()));
		// F6's state to go back to from now on (the game goes on from this moment unbroken).
		I.RollFrom(std::move(*Captured), "F5's state");
		return File ? std::string{} : "cannot write " + Path;
	}

	std::string FSession::LoadState(const std::string& Path)
	{
		FImpl& I = *Impl;
		if (!I.Session)
		{
			return "not open";
		}
		std::ifstream File(std::filesystem::u8path(Path), std::ios::binary);
		const std::vector<uint8> Bytes((std::istreambuf_iterator<char>(File)), std::istreambuf_iterator<char>());
		ESaveStateFault Fault = ESaveStateFault::NotAState;
		const auto State = ReadSaveState(Bytes, Fault);
		if (!State)
		{
			return Fault == ESaveStateFault::OtherVersion ? "a state of another version" : Fault == ESaveStateFault::Damaged ? "a damaged state" : "not a state";
		}
		// A state of the other disc: the drive looks for it (FImpl::SeekDisc) and keeps it for the session powered on below.
		const int Waited = I.WantedDisc;
		if (!I.Session->HasDisc(State->Kernel.Disc))
		{
			// The game does not wait on it for this: the line says what is missing, the game goes on as it was.
			I.WantedDisc = Waited;
			return "a state of disc " + std::to_string(State->Kernel.Disc + 1) + ", whose image is not where the game looks";
		}
		if (I.Loop)
		{
			// A game runs: as Weltall's Start, the loop and the session go, the sound starts afresh (nothing of the old
			// game's sound is left to be heard), and the console powers on again before it takes the state.
			I.Loop.reset();
			I.Session.reset();
			I.Unheard.reset();
			I.Sound.reset();
			auto Sound = I.StartSound();
			if (!Sound)
			{
				return Sound.Error().Message;
			}
			I.Sound = std::move(*Sound);
			I.Unheard = std::make_unique<FUnheardGameSound>(*I.Sound->Sound());
			if (I.bHeard)
			{
				I.Sound->Sound()->SetHeard(static_cast<uint32>(std::max(I.HeardLatency, 0)));
			}
			I.ForgetGame();
			if (std::string Error = I.PowerOn(); !Error.empty())
			{
				return Error;
			}
		}
		auto Loop = LoadSaveState(*I.Session, *State);
		if (!Loop)
		{
			// The console that held the state runs nothing: it powers on afresh, as a reset starts it (GameLoopScreenStates.cpp).
			std::string Why = Loop.Error().Message;
			I.Session.reset();
			I.ForgetGame();
			if (I.PowerOn().empty())
			{
				if (auto Started = FGameLoop::PowerOn(*I.Session, *I.Executable))
				{
					I.Loop = std::move(*Started);
				}
			}
			return Why;
		}
		I.Loop = std::move(*Loop);
		I.ResetScreens();
		// F6's state to go back to: the one loaded (the game goes on from it).
		I.RollFrom(*State, "the state loaded");
		return {};
	}

	std::string FSession::SetSaveFolder(const std::string& Folder)
	{
		FImpl& I = *Impl;
		std::error_code Error;
		std::filesystem::create_directories(std::filesystem::u8path(Folder), Error);
		if (Error)
		{
			return "cannot make " + Folder + ": " + Error.message();
		}
		auto Store = std::make_unique<FSaveStore>(std::filesystem::u8path(Folder));
		if (I.Session)
		{
			I.Session->SetSaves(Store.get());
		}
		I.Saves = std::move(Store);
		return {};
	}

	std::string FSession::AddViewInput(float Turn, float Tilt, float Zoom, bool bReset)
	{
		FImpl& I = *Impl;
		if (!I.Loop)
		{
			return "no game running";
		}
		FFieldViewInput Input;
		Input.Turn = Turn;
		Input.Tilt = Tilt;
		Input.Zoom = Zoom;
		Input.bReset = bReset;
		// As Weltall's game screen passes it (GameLoopScreen.cpp, AddViewInput): the field's, else the world map's; each
		// program leaves it out where its view does not move (a menu, a movie, the map's scenes).
		if (FFieldProgram* Running = I.Loop->Field())
		{
			Running->AddViewInput(Input);
			return {};
		}
		if (FWorldMapProgram* Map = I.Loop->WorldMap())
		{
			Map->AddViewInput(Input);
			return {};
		}
		return "no field or world map runs";
	}

	FViewState FSession::ViewState() const
	{
		const FImpl& I = *Impl;
		FViewState Out;
		if (!I.Loop)
		{
			return Out;
		}
		if (const FFieldProgram* Running = I.Loop->Field())
		{
			Out.Program = "field";
			const FFieldPlayerCamera& View = Running->PlayerView();
			if (const FFieldFrame* Latest = Running->LatestFrame())
			{
				Out.bShown = true;
				Out.Zoom = Latest->ShownOffsets.Zoom;
				Out.Tilt = Latest->ShownOffsets.Tilt;
				Out.Turn = Latest->ShownOffsets.Turn;
			}
			Out.bGameView = View.ShownView().bGameView;
			Out.Weight = View.Weight();
			const FFieldCameraOffsets& Set = I.Session->Settings().Camera;
			Out.SetZoom = Set.Zoom;
			Out.SetTilt = Set.Tilt;
			Out.SetTurn = Set.Turn;
		}
		else if (const FWorldMapProgram* Map = I.Loop->WorldMap())
		{
			Out.Program = "world map";
			if (const FWorldMapFrame* Latest = Map->LatestFrame())
			{
				Out.bShown = true;
				Out.Zoom = Latest->ShownOffsets.Zoom;
				Out.Tilt = Latest->ShownOffsets.Tilt;
				Out.Turn = Latest->ShownOffsets.Turn;
				Out.bGameView = Latest->ShownOffsets == FWorldMapCameraOffsets{};
			}
			const FWorldMapCameraOffsets& Set = I.Session->Settings().WorldMapCamera;
			Out.SetZoom = Set.Zoom;
			Out.SetTilt = Set.Tilt;
			Out.SetTurn = Set.Turn;
		}
		return Out;
	}

	std::string FSession::Step(uint16_t Buttons, uint8_t StickX, uint8_t StickY, bool bAnalog, uint16_t StickButtons)
	{
		FImpl& I = *Impl;
		if (!I.Loop)
		{
			return "no game running";
		}
		FPadState Held;
		Held.Buttons = Buttons;
		Held.StickButtons = static_cast<uint16>(StickButtons & Buttons);
		Held.StickX = StickX;
		Held.StickY = StickY;
		Held.bAnalog = bAnalog;
		// Analog movement (2.1): the stick alone steering, a firm push runs and a lighter one walks (the core's Always run:
		// FAnalogStick::RunTilt). The run button held, the d-pad or the keys: the game's own rule, the button runs.
		if (FFieldProgram* Running = I.Loop->Field())
		{
			constexpr uint16_t Directions = 0x00F0, Circle = 0x2000;
			const uint16_t Steering = Buttons & Directions;
			Running->Runtime().SetAlwaysRun(bAnalog && Steering != 0 && (StickButtons & Directions) == Steering && (Buttons & Circle) == 0);
		}
		const std::vector<FPadState> PerVblank(static_cast<std::size_t>(I.Loop->VblanksPerFrame()), Held);
		// Exactly one consumer passes the sound's time: unheard, the frame's own (the run stays the same however fast it
		// goes); heard, the listener as it takes the samples (RenderSound).
		if (!I.bHeard)
		{
			I.Unheard->Advance(PsxTiming::FrameSeconds * static_cast<double>(PerVblank.size()));
		}
		auto Error = I.Loop->Frame(PerVblank);
		I.AfterFrame();
		if (Error)
		{
			// The tour's process ends at the core's stop (its driver, out/whole_frames/stage_tour.py, starts the next one):
			// the record at fault is marked as not fought, so the next run takes the stage's next formation.
			if (I.Tour.bOn)
			{
				I.TourBlame("failed", Error->Message);
				std::fprintf(stderr, "tour: the core stopped (%s): exit\n", Error->Message.c_str());
				std::fflush(stderr);
				std::_Exit(3);
			}
			return Error->Message;
		}
		// XENO_STAGE_TOUR=<records> (07.12.2026, the ground drawn whole for every stage): as a battle begins, the next
		// record's battle is chained (the kernel starts it straight after this one, however this one ends); the battle is
		// won as F4 wins it once its ground is dumped (XENO_GROUND_DUMP, a folder per battle) and 600 frames have shown
		// the stage, or after TourFrames; the script's Cross takes the results on.
		// Out of battle for 600 frames after a battle (the chain broke: a lost battle's title, an event's way back to the
		// field): the process ends, the record at fault marked, for the driver to start the next run.
		if (I.Tour.bOn && I.Tour.LastStep >= 0)
		{
			I.Tour.Outside = I.Loop->Battle() != nullptr ? 0 : I.Tour.Outside + 1;
			if (I.Tour.Outside >= (I.Tour.bManual ? 240 : 600))
			{
				I.TourBlame("failed", "the chain broke: no battle followed");
				std::fprintf(stderr, "tour: no battle for 600 frames: exit\n");
				std::fflush(stderr);
				std::_Exit(5);
			}
		}
		if (I.Tour.bOn && I.Loop->Battle() != nullptr && I.BattleFrame() != nullptr)
		{
			// A new battle: its show's step starts again (a chained battle's program may take the last one's address).
			const long long Step = static_cast<long long>(I.BattleFrame()->Step);
			const bool bNew = Step < I.Tour.LastStep || I.Tour.LastStep < 0;
			I.Tour.LastStep = Step;
			if (bNew)
			{
				// The battle before left no dump: its record is marked, the stage's next formation is taken later.
				if (!I.Tour.bManual && I.Tour.Fighting >= 0 && !I.TourDumped(I.Tour.Fighting))
				{
					I.TourMark(I.Tour.Fighting, "nodump", "the battle ended without a dump");
				}
				I.Tour.Fighting = I.Tour.Pending;
				I.Tour.Pending = -1;
				// The next record: of another stage than this battle's, not dumped, not tried (the review: the next one).
				for (std::size_t K = I.Tour.Next; K < I.Tour.Records.size(); ++K)
				{
					if (!I.TourSkips(K) && (I.Tour.bManual || I.Tour.Fighting < 0 || I.Tour.Records[K].first != I.Tour.Records[static_cast<std::size_t>(I.Tour.Fighting)].first))
					{
						I.Tour.Pending = static_cast<int>(K);
						break;
					}
				}
				FKernelState& Kernel = I.Session->Kernel();
				if (I.Tour.Pending >= 0)
				{
					const std::vector<uint8>& Record = I.Tour.Records[static_cast<std::size_t>(I.Tour.Pending)].second;
					std::copy(Record.begin(), Record.end(), Kernel.Formations.begin());
					Kernel.ChainedBattle = 1;
					Kernel.BattleKind = 0;
					I.Tour.Next = static_cast<std::size_t>(I.Tour.Pending) + 1;
				}
				if (I.Tour.bManual)
				{
					// The review: the chained battle's party, three of the characters who have joined (the battle takes only
					// those: BattleSetup.cpp's ChooseParty, joined and in the menu) drawn at random; the battle reads the party
					// as it begins. Next time the review begins at this battle.
					FGameState& Game = I.Session->Game();
					const uint16 Joined = static_cast<uint16>(Game.JoinedCharacters() & Game.MenuCharacters() & 0x7FF);
					std::vector<uint8> Members;
					for (int Character = 0; Character < FGameState::CharacterCount; ++Character)
					{
						if ((Joined & (1u << Character)) != 0)
						{
							Members.push_back(static_cast<uint8>(Character));
						}
					}
					std::shuffle(Members.begin(), Members.end(), I.Tour.Draw);
					// XENO_TOUR_HERO=<character number> (0 Fei, 1 Elly, 2 Citan, 3 Bart, ...): that character first in every
					// party when it has joined, the other two drawn as before (to look at one hero's frames).
					if (const char* Hero = std::getenv("XENO_TOUR_HERO"); Hero != nullptr && *Hero != 0)
					{
						const auto Wanted = std::find(Members.begin(), Members.end(), static_cast<uint8>(std::atoi(Hero)));
						if (Wanted != Members.end())
						{
							std::rotate(Members.begin(), Wanted, Wanted + 1);
						}
					}
					std::array<uint8, 3> Party{0xFF, 0xFF, 0xFF};
					for (std::size_t Slot = 0; Slot < Party.size() && Slot < Members.size(); ++Slot)
					{
						Party[Slot] = Members[Slot];
					}
					// XENO_TOUR_KEEP_PARTY=1, or a record already retried (plain.txt): the save's own party.
					static const bool bKeep = std::getenv("XENO_TOUR_KEEP_PARTY") != nullptr && std::string(std::getenv("XENO_TOUR_KEEP_PARTY")) == "1";
					// On foot (the party's in-gear bytes, which the battle reads as it sets the party up: BattleSetup.cpp; the
					// user's choice, 10.12.2026); XENO_TOUR_GEARS=1: on foot and in the gears by turns.
					static const bool bGears = std::getenv("XENO_TOUR_GEARS") != nullptr && std::string(std::getenv("XENO_TOUR_GEARS")) == "1";
					const uint8 InGear = static_cast<uint8>(bGears ? ++I.Tour.Drawn % 2 : 0);
					if (I.Tour.Pending >= 0 && !Members.empty() && !bKeep && !I.Tour.Plain(I.Tour.Pending))
					{
						if (I.Tour.SaveParty[0] == 0xFE)
						{
							I.Tour.SaveParty = Game.Party();
							for (int Slot = 0; Slot < 3; ++Slot)
							{
								I.Tour.SaveInGear[static_cast<std::size_t>(Slot)] = Game.PartySlotInGear(Slot);
							}
						}
						Game.SetParty(Party);
						for (int Slot = 0; Slot < 3; ++Slot)
						{
							Game.SetPartySlotInGear(Slot, InGear);
						}
					}
					else if (I.Tour.SaveParty[0] != 0xFE)
					{
						Game.SetParty(I.Tour.SaveParty);
						for (int Slot = 0; Slot < 3; ++Slot)
						{
							Game.SetPartySlotInGear(Slot, I.Tour.SaveInGear[static_cast<std::size_t>(Slot)]);
						}
						Party = I.Tour.SaveParty;
					}
					I.Tour.SaveNext(I.Tour.Fighting >= 0 ? I.Tour.Fighting : I.Tour.Pending);
					std::fprintf(stderr, "tour: review: %zu characters to draw from; next battle's party %d %d %d %s\n", Members.size(), Party[0], Party[1], Party[2],
						InGear != 0 ? "in the gears" : "on foot");
				}
				// For the driver: the records fought and on its way (a hang is one of theirs).
				if (std::FILE* File = I.Tour.bManual ? nullptr : std::fopen((std::filesystem::path(I.GroundDump.Folder) / "current.txt").string().c_str(), "wb"))
				{
					std::fprintf(File, "%d %d\n", I.Tour.Fighting, I.Tour.Pending);
					std::fclose(File);
				}
				if (I.Tour.bManual && I.Tour.bChained)
				{
					std::fprintf(stderr, "tour: review: the battle before ended %d frames after its win\n", I.Tour.SinceChain);
				}
				I.Tour.Frames = 0;
				I.Tour.bChained = false;
				I.Tour.bWon = false;
				I.Tour.Refusals = 0;
				I.Tour.SinceChain = 0;
				I.GroundDump.Clear();
				I.GroundDump.Sub = I.Tour.Fighting < 0 ? "first" : "stage" + I.Tour.Records[static_cast<std::size_t>(I.Tour.Fighting)].first;
				std::fprintf(stderr, "tour: battle %s (record %d), next record %d of %zu\n", I.GroundDump.Sub.c_str(), I.Tour.Fighting, I.Tour.Pending, I.Tour.Records.size());
			}
			++I.Tour.Frames;
			// The party kept at full HP (a lost battle goes back to the title and ends the chain).
			{
				FBattleContext& Context = const_cast<FBattleContext&>(I.Loop->Battle()->Runtime().Context());
				for (std::size_t Slot = 0; Slot < FBattleContext::PartySlotCount; ++Slot)
				{
					FBattleCombatant& Member = Context.Combatants[Slot];
					if (Member.MaxHp > 0)
					{
						Member.Hp = Member.MaxHp;
					}
					if (Member.GearPart.MaxHp > 0)
					{
						Member.GearPart.Hp = Member.GearPart.MaxHp;
					}
				}
			}
			const bool bDumped = I.GroundDump.WrittenAt > I.FramesAfter - I.Tour.Frames;
			// The battle the state leads to (no record's) is left at once; a record's after 600 frames with its dump
			// written (the camera has shown the stage round), or after TourFrames without one.
			// The review: a record's battle waits for the player (tour_next).
			const bool bDue = I.Tour.Fighting < 0 ? I.Tour.Frames >= 90
				: !I.Tour.bManual && ((bDumped && I.Tour.Frames >= 600) || I.Tour.Frames >= FImpl::FTour::TourFrames);
			// A battle that goes on after its win (an event keeps an enemy acting with no HP): its end set won 300 frames
			// on, and 900 frames on the process ends, for the driver to start the next run past this stage.
			if (I.Tour.bChained)
			{
				++I.Tour.SinceChain;
				// The review sooner (10.12.2026: a won battle ends 39-134 frames after its win, its results taken on by
				// Cross; an event battle's scene goes on, and the player waited 15 s at each).
				const int GoesOn = I.Tour.bManual ? 240 : 300, Stops = I.Tour.bManual ? 360 : 900;
				if (I.Tour.SinceChain == GoesOn || (!I.Tour.bManual && I.Tour.SinceChain == 600))
				{
					const_cast<FBattleContext&>(I.Loop->Battle()->Runtime().Context()).End = BattleEnd::Won;
					std::fprintf(stderr, "tour: the battle goes on %d frames after its win: its end set won\n", I.Tour.SinceChain);
				}
				if (I.Tour.SinceChain >= Stops)
				{
					if (!I.TourDumped(I.Tour.Fighting))
					{
						I.TourMark(I.Tour.Fighting, "nodump", "the battle did not end and left no dump");
					}
					std::fprintf(stderr, "tour: the battle does not end: exit\n");
					std::fflush(stderr);
					std::_Exit(4);
				}
			}
			// The win asked for again every 60 frames until the battle takes it (an enemy may still be acting).
			if (I.Tour.bChained && !I.Tour.bWon && I.Tour.Frames % 60 == 0)
			{
				const std::string Won = Cheat("win");
				I.Tour.bWon = Won.empty() || Won.find("already decided") != std::string::npos;
			}
			if (!I.Tour.bChained && bDue)
			{
				if (I.Tour.Fighting >= 0 && !bDumped && !I.TourDumped(I.Tour.Fighting))
				{
					I.TourMark(I.Tour.Fighting, "nodump", "no ground dumped in its frames");
				}
				if (I.Tour.Pending < 0)
				{
					std::fprintf(stderr, "tour: done, no record left\n");
					std::fflush(stderr);
					std::_Exit(0);
				}
				I.Tour.bChained = true;
				const std::string Won = Cheat("win");
				I.Tour.bWon = Won.empty() || Won.find("already decided") != std::string::npos;
				std::fprintf(stderr, "tour: %s after %d frames%s\n", bDumped ? "dumped" : "not dumped", I.Tour.Frames, Won.empty() ? "" : (", win: " + Won).c_str());
			}
		}
		// A disc the game waits on is looked for again now and then (the game itself asks only as the player confirms):
		// found, the session has it, and the player's next confirmation goes on with it.
		if (I.WantedDisc >= 0 && std::chrono::duration<double>(std::chrono::steady_clock::now() - I.DiscLookedAt).count() >= FImpl::DiscLookSeconds)
		{
			I.DiscLookedAt = std::chrono::steady_clock::now();
			if (I.Session->HasDisc(I.WantedDisc))
			{
				I.WantedDisc = -1;
			}
		}
		I.InputsSince.push_back(Buttons);
		I.VblanksSince += static_cast<long long>(PerVblank.size());
		I.TurboStepsSince += GamePace() > 1 ? 1 : 0;
		if (I.RollingEvery > 0 && static_cast<long long>(I.InputsSince.size()) >= I.RollingEvery)
		{
			// F6's state to go back to, taken anew once RollingEvery frames have run since it; where the game is not quiet the
			// try finds so at once, and is made again the next frame (story_walk.cpp's rolling state, RollingEvery).
			const auto Started = std::chrono::steady_clock::now();
			auto Captured = CaptureSaveState(*I.Loop, *I.Session);
			const double Usec = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - Started).count();
			++I.RollingTries;
			if (Captured && *Captured)
			{
				++I.RollingCaptures;
				I.RollingUsecTotal += Usec;
				I.RollingUsecLongest = std::max(I.RollingUsecLongest, Usec);
				I.RollFrom(std::move(*Captured), "a quiet moment");
			}
			else
			{
				I.RollingTryUsecLongest = std::max(I.RollingTryUsecLongest, Usec);
			}
		}
		return {};
	}

	void FSession::SetRollingState(int Every)
	{
		Impl->RollingEvery = std::max(Every, 0);
	}

	FRollingStats FSession::RollingStats() const
	{
		const FImpl& I = *Impl;
		return {I.RollingEvery, I.RollingTries, I.RollingCaptures, I.RollingUsecTotal, I.RollingUsecLongest, I.RollingTryUsecLongest};
	}

	FReportState FSession::WriteReportState(const std::string& Path)
	{
		FImpl& I = *Impl;
		FReportState Out;
		if (!I.Loop || !I.Session)
		{
			Out.Error = "no game running";
			return Out;
		}
		// The game now, where it is quiet (taken on copies: the game plays on); else the newest state taken before.
		const FSaveState* Written = nullptr;
		auto Captured = CaptureSaveState(*I.Loop, *I.Session);
		if (Captured && *Captured)
		{
			Written = &**Captured;
			Out.Source = "now";
		}
		else
		{
			Out.Error = !Captured ? Captured.Error().Message : "not now: only where the player has control";
			if (I.Rolling)
			{
				Written = &*I.Rolling;
				Out.Source = I.RollingFrom;
				Out.Inputs = I.InputsSince;
				Out.Vblanks = I.VblanksSince;
				Out.TurboFrames = I.TurboStepsSince;
				Out.Cheats = I.CheatsSince;
				Out.Seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - I.RollingAt).count();
			}
		}
		if (Written == nullptr)
		{
			Out.Error += "; no state taken since the game began (no quiet moment yet, F5 not pressed, no state loaded)";
			return Out;
		}
		const std::vector<uint8> Bytes = WriteSaveState(*Written);
		std::ofstream File(std::filesystem::u8path(Path), std::ios::binary);
		File.write(reinterpret_cast<const char*>(Bytes.data()), static_cast<std::streamsize>(Bytes.size()));
		if (!File)
		{
			Out.Error = "cannot write " + Path;
			Out.Source.clear();
		}
		return Out;
	}

	std::string FSession::FrameReport()
	{
		FImpl& I = *Impl;
		FImpl::FFrameReport Report;
		std::vector<FSurface> World, Screen;
		Report.Lines = "== The world (the scene: scenery, models, sprites, particles; a battle's, the world map's, the arena's scene)\n";
		I.ReportHeld.clear();
		I.Report = &Report;
		BuildWorld(World);
		I.Report->Lines += "== The 2D layer\n";
		I.Report->Who.clear();
		BuildScreen(Screen);
		I.Report = nullptr;

		// The notes by kind, name and why: how many drawings, the upload's size and place, whose (a few).
		struct FGroup
		{
			const FImpl::FReportMiss* First = nullptr;
			int Count = 0;
			std::set<std::string> Whos;
		};
		std::map<std::tuple<int, std::string, std::string>, FGroup> Groups;
		const std::array<const char*, 4> Kinds{"sprite", "2D", "model", "other"};
		for (const FImpl::FReportMiss& Miss : Report.Misses)
		{
			const int Kind = static_cast<int>(std::find(Kinds.begin(), Kinds.end(), Miss.Kind) - Kinds.begin());
			FGroup& Group = Groups[{Kind, Miss.Name, Miss.Why}];
			Group.First = Group.First != nullptr ? Group.First : &Miss;
			++Group.Count;
			Group.Whos.insert(Miss.Who);
		}
		std::string Out = "== Drawn not from the pack (this frame, built again for the report)\n";
		if (!I.Options.bHd || I.Pack.empty())
		{
			Out += "The pack is off (F3) or not read: everything is drawn from VRAM, the list below is every upload drawn.\n";
		}
		else if (!I.Options.bHdSprites)
		{
			Out += "F3 is on \"scenery only\": the sprites' pieces are drawn from VRAM on purpose, each listed below.\n";
		}
		const FFrameInfo Shown = Info();
		char Line[512];
		std::snprintf(Line, sizeof(Line),
			"Sprite pieces %d: wholly from the pack %d, partly %d, from VRAM %d (waiting for a picture %d). 2D textured %d, from the pack %d (waiting %d). "
			"Scenery polygons from pages with pictures %d (partly over uploads without one %d), from VRAM %d.\n",
			Shown.SpritePieces, Shown.SpriteHd, Shown.SpritePartial, Shown.SpriteVram, Shown.SpriteWaiting, Shown.ScreenTextured, Shown.ScreenHd,
			Shown.ScreenWaiting, Shown.SceneryHd, Shown.SceneryHdMixed, Shown.SceneryVram);
		Out += Line;
		const std::array<const char*, 4> Titles{"-- Sprite pieces (a battle's quads among them)", "-- 2D primitives", "-- Models' textures (scenery, gears, objects; figures drawn on models among them)",
			"-- Other (particles, effects, the world map's pieces)"};
		std::set<std::string> Lacking;
		for (int Kind = 0; Kind < static_cast<int>(Kinds.size()); ++Kind)
		{
			std::vector<std::pair<const std::tuple<int, std::string, std::string>*, const FGroup*>> Rows;
			for (const auto& [Key, Group] : Groups)
			{
				if (std::get<0>(Key) == Kind)
				{
					Rows.push_back({&Key, &Group});
				}
			}
			std::snprintf(Line, sizeof(Line), "%s: %zu name(s)\n", Titles[static_cast<std::size_t>(Kind)], Rows.size());
			Out += Line;
			std::stable_sort(Rows.begin(), Rows.end(), [](const auto& A, const auto& B) { return A.second->Count > B.second->Count; });
			for (const auto& [Key, Group] : Rows)
			{
				const FImpl::FReportMiss& Miss = *Group->First;
				Out += "  " + std::get<1>(*Key);
				if (Miss.UnitsWide > 0)
				{
					std::snprintf(Line, sizeof(Line), "  %dx%d units (%dx%d texels) at VRAM %d,%d", Miss.UnitsWide, Miss.UnitsHigh, Miss.UnitsWide * Miss.Per,
						Miss.UnitsHigh, Miss.UploadX, Miss.UploadY);
					Out += Line;
				}
				Out += "  drawn " + std::to_string(Group->Count) + "x  " + std::get<2>(*Key) + "\n    by: ";
				int Listed = 0;
				for (const std::string& Who : Group->Whos)
				{
					if (Listed++ == 4)
					{
						Out += "; and " + std::to_string(Group->Whos.size() - 4) + " more";
						break;
					}
					Out += (Listed > 1 ? "; " : "") + (Who.empty() ? std::string("-") : Who);
				}
				Out += "\n";
				const std::string& Why = std::get<2>(*Key);
				if (std::get<1>(*Key) != "-" && (Why.find("not in the pack") != std::string::npos || Why.find("this upload none") != std::string::npos
						|| Why.find("no upload on its page") != std::string::npos))
				{
					Lacking.insert(std::get<1>(*Key));
				}
			}
		}
		Out += "-- Names the pack lacks (no picture by this name, none found by content), one a line: " + std::to_string(Lacking.size()) + "\n";
		for (const std::string& Name : Lacking)
		{
			Out += Name + "\n";
		}
		// The palette hold (SetPaletteHold): pictures shown in place of the one the palette drawn now names, and why.
		std::snprintf(Line, sizeof(Line), "== Pictures kept by the palette hold (palhold %s, bound: largest channel difference %d of 31): %zu\n",
			I.bPaletteHold ? "on" : "off", FImpl::PaletteHoldMax, I.ReportHeld.size());
		Out += Line;
		for (const auto& [Held, Count] : I.ReportHeld)
		{
			Out += "  " + Held + "  (" + std::to_string(Count) + " lookups)\n";
		}
		I.ReportHeld.clear();
		Out += "== What the frame holds that the bridge leaves undrawn or draws by a stand-in (classes with a count)\n";
		for (const FUnhandled& Class : Unhandled())
		{
			if (Class.Count != 0)
			{
				Out += std::string("  ") + Class.Name + " " + std::to_string(Class.Count) + "\n";
			}
		}
		Out += "== Every primitive of the frame (the lines of XENO_DUMP_2D, XENO_DUMP_OBJECTS, XENO_TALLY_LOG=2; the field's polygons and sprite pieces)\n";
		Out += Report.Lines;
		return Out;
	}

	void FSession::FImpl::AfterFrame()
	{
		FImpl& I = *this;
		++I.FramesAfter;
		if (FrameRecord.File != nullptr)
		{
			I.RecordFrames();
		}
		if (FlashCount.bOn)
		{
			++FlashCount.Frames;
			if (const FBattleShowFrame* Frame = I.BattleFrame())
			{
				++FlashCount.BattleFrames;
				if (std::any_of(Frame->Order.begin(), Frame->Order.end(), [](const FBattleShowLink& Link) { return Link.Kind == EBattleShowLink::Fade; }))
				{
					const bool bBlack = Frame->Fade.Color[0] == 0 && Frame->Fade.Color[1] == 0 && Frame->Fade.Color[2] == 0;
					++FlashCount.FadeFrames;
					++FlashCount.Fades[(Frame->Fade.bFromEffect ? 4u : 0u) + (Frame->Fade.Mode & 3u)][bBlack ? 1 : 0];
					if (FlashShareOf(Frame->Fade, 0) < 1.0f)
					{
						++(bBlack ? FlashCount.RuleFramesBlack : FlashCount.RuleFrames);
					}
				}
			}
		}
		// A battle's transition breaks the picture of the screen before it (BattleView.cpp, Follow: taken as the program starts).
		I.BattleScreenBefore = I.Loop->Battle() != nullptr ? FImpl::BattlePictureKey(I.Loop->ProgramRuns()) : 0;
		if (FWorldMapProgram* Map = I.Loop->WorldMap())
		{
			// As Weltall's game screen runs the world map (GameLoopScreen.cpp, GameLoopWorldMapCulling): everything a view of
			// any width shows within the original's reach (the display's window is wider than 320), from its next tick on.
			Map->SetCulling(EWorldMapCulling::InRange);
			// A new run of the program fades the screen before it: the display gives that picture under a key of its own.
			const int Key = FImpl::MapPictureKey(I.Loop->ProgramRuns());
			if (Key != I.MapScreenBefore)
			{
				I.MapScreenBefore = Key;
				I.MapAnimated.clear();
			}
			I.FollowMapAnimations(*Map);
		}
		else if (I.Loop->Battling() != nullptr)
		{
			// The arena's frame is drawn by the world map's path: the rectangles a world map's animations wrote are not its.
			I.MapAnimated.clear();
		}
		I.FollowScreens();
	}

	void FSession::FImpl::RecordFrames()
	{
		FImpl& I = *this;
		if (const FBattleShowFrame* Battle = I.BattleFrame())
		{
			if (static_cast<long long>(Battle->Step) == I.RecordedBattleStep)
			{
				return;
			}
			I.RecordedBattleStep = Battle->Step;
			I.RecordedFieldTick = -1;
			// Each sprite drawer's parts (AddBattleQuad's rule: a glyph's quad has no cell); shadows, numbers and the rest left out.
			std::map<uint16, std::vector<const FSpriteQuad*>> Drawers;
			for (const FBattleShowQuad& Entry : Battle->Quads)
			{
				const FSpriteQuad& Quad = Entry.Quad;
				const bool bPart = WithoutTask8() || Quad.CellV0 != 0 || Quad.CellV1 != 0;
				if (Entry.Drawer < Battle->Drawers.size() && Battle->Drawers[Entry.Drawer].Kind == EBattleShowDrawer::Sprite && bPart)
				{
					Drawers[Entry.Drawer].push_back(&Quad);
				}
			}
			for (const auto& [Drawer, Parts] : Drawers)
			{
				I.RecordSpriteFrame("battle", *Battle->Vram, Drawer, Battle->Drawers[Drawer].BlendKey, Parts, nullptr, nullptr);
			}
			return;
		}
		I.RecordedBattleStep = -1;
		const FFieldProgram* Running = I.Field();
		const FFieldFrame* Frame = I.Frame();
		if (Running == nullptr || Frame == nullptr || !Frame->bSceneDrawn || static_cast<long long>(Frame->Tick) == I.RecordedFieldTick)
		{
			return;
		}
		// A frame of the map before (BuildWorld's test): its parts' texels are no longer in VRAM.
		const FFieldScene& Scene = Running->Drawing().Scene();
		if (Frame->Scenery.Polygons.size() != Scene.Polygons.size() || Frame->Scenery.Objects.size() != Scene.Objects.size())
		{
			return;
		}
		I.RecordedFieldTick = Frame->Tick;
		// Each character's sprite parts; a shadow (bOnFloor, BuildWorld's rule) left out.
		std::map<uint16, std::vector<const FSpriteQuad*>> Characters;
		for (const FFieldCharacterQuad& Quad : Frame->Quads)
		{
			if (Quad.Character < Frame->Characters.size() && !Frame->Characters[Quad.Character].bOnFloor)
			{
				Characters[Quad.Character].push_back(&Quad.Quad);
			}
		}
		for (const auto& [Index, Parts] : Characters)
		{
			I.RecordSpriteFrame("field", Running->Drawing().Vram(), Index, Frame->Characters[Index].BlendKey, Parts, Running, &Frame->Characters[Index]);
		}
	}

	void FSession::FImpl::RecordSpriteFrame(const char* Kind, const FVram& Vram, int Index, uint32 BlendKey, const std::vector<const FSpriteQuad*>& Parts,
		const FFieldProgram* Running, const FFieldCharacterView* View)
	{
		++FrameRecord.Looked;
		if (Parts.empty())
		{
			return;
		}
		// Each part's corners in the sprite's own space: as they are under the first part's matrix; a part of another
		// anchor group (its own matrix: turned, moved) through its matrix and back through the first's (x and y).
		const FGteMatrix& Base = Parts.front()->Matrix;
		const float A = Base.M[0][0], B = Base.M[0][1], C = Base.M[1][0], D = Base.M[1][1];
		const float Det = A * D - B * C;
		struct FPart
		{
			FTexturePage Page;
			FClutPosition Clut;
			int FirstU = 0, FirstV = 0, Wide = 1, High = 1;
			uint32 Palette = 0;
			bool bOwnMatrix = false;
			std::array<std::array<float, 2>, 4> Own{};
			std::vector<uint8> Rgba;
		};
		std::vector<FPart> Data(Parts.size());
		const uint32 Count = static_cast<uint32>(Parts.size());
		uint64 Key = Fnv64(&Count, sizeof(Count));
		for (std::size_t Number = 0; Number < Parts.size(); ++Number)
		{
			const FSpriteQuad& Quad = *Parts[Number];
			FPart& Part = Data[Number];
			Part.Page = FTexturePage::FromPortAttribute(Quad.TexturePage);
			Part.Clut = FClutPosition::FromPortAttribute(Quad.Clut);
			// The texels shown, first to last (a part's texels end one before U1 and V1: PushViewQuadAt's sprite rule).
			Part.FirstU = std::min<int>(Quad.U0, Quad.U1);
			Part.FirstV = std::min<int>(Quad.V0, Quad.V1);
			Part.Wide = std::max(1, std::abs(Quad.U1 - Quad.U0));
			Part.High = std::max(1, std::abs(Quad.V1 - Quad.V0));
			Part.Rgba.reserve(static_cast<std::size_t>(Part.Wide * Part.High * 4));
			for (int V = Part.FirstV; V < Part.FirstV + Part.High; ++V)
			{
				for (int U = Part.FirstU; U < Part.FirstU + Part.Wide; ++U)
				{
					const uint16 Colour = TexelColor(Vram, Part.Page, Part.Clut, U, V);
					Part.Rgba.push_back(static_cast<uint8>((Colour & 31) * 255 / 31));
					Part.Rgba.push_back(static_cast<uint8>((Colour >> 5 & 31) * 255 / 31));
					Part.Rgba.push_back(static_cast<uint8>((Colour >> 10 & 31) * 255 / 31));
					Part.Rgba.push_back(Colour == 0 ? 0 : 255);
				}
			}
			Part.bOwnMatrix = Quad.Matrix.M != Base.M || Quad.Matrix.T != Base.T;
			for (std::size_t Corner = 0; Corner < 4; ++Corner)
			{
				Part.Own[Corner] = {static_cast<float>(Quad.Corners[Corner][0]), static_cast<float>(Quad.Corners[Corner][1])};
				if (Part.bOwnMatrix && std::abs(Det) > 1.0f)
				{
					const std::array<float, 3> At = ViewPoint(Quad.Matrix, Quad.Corners[Corner]);
					const float X = (At[0] - static_cast<float>(Base.T[0])) * static_cast<float>(FGteMatrix::One);
					const float Y = (At[1] - static_cast<float>(Base.T[1])) * static_cast<float>(FGteMatrix::One);
					Part.Own[Corner] = {(D * X - B * Y) / Det, (A * Y - C * X) / Det};
				}
			}
			// The key: the corners from the first part's first corner (half units), the texels' size and the texels.
			std::array<int32, 10> Shape{};
			for (std::size_t Corner = 0; Corner < 4; ++Corner)
			{
				Shape[Corner * 2] = static_cast<int32>(std::lround((Part.Own[Corner][0] - Data[0].Own[0][0]) * 2.0f));
				Shape[Corner * 2 + 1] = static_cast<int32>(std::lround((Part.Own[Corner][1] - Data[0].Own[0][1]) * 2.0f));
			}
			Shape[8] = (Quad.U1 - Quad.U0) * 65536 + (Quad.V1 - Quad.V0);
			Shape[9] = Part.Wide * 65536 + Part.High;
			Key = Fnv64(Shape.data(), sizeof(Shape), Key);
			Key = Fnv64(Part.Rgba.data(), Part.Rgba.size(), Key);
		}
		if (!FrameRecord.Seen.insert(Key).second)
		{
			return;
		}
		++FrameRecord.Written;
		static const char Digits[] = "0123456789abcdef";
		const auto Escaped = [](const std::string& Text)
		{
			std::string Out;
			for (const char Character : Text)
			{
				if (Character == '"' || Character == '\\')
				{
					Out += '\\';
				}
				Out += static_cast<unsigned char>(Character) < 32 ? ' ' : Character;
			}
			return Out;
		};
		char Text[512];
		std::string Line;
		std::snprintf(Text, sizeof(Text), "{\"key\":\"%016llx\",\"kind\":\"%s\",\"where\":\"%s\",\"frame\":%lld,", static_cast<unsigned long long>(Key), Kind,
			Escaped(PaletteWhere()).c_str(), FramesAfter);
		Line += Text;
		if (View != nullptr)
		{
			std::snprintf(Text, sizeof(Text), "\"character\":%d,\"actor\":%u,\"pass\":%u,\"clip\":%d,\"who\":\"%s\",", Index, BlendKey >> 3, BlendKey & 7,
				static_cast<int>(View->Clip), Escaped(SpriteWho(*Running, *View)).c_str());
		}
		else
		{
			std::snprintf(Text, sizeof(Text), "\"drawer\":%d,", Index);
		}
		Line += Text;
		std::snprintf(Text, sizeof(Text), "\"blend_key\":%u,\"matrix\":[%d,%d,%d,%d,%d,%d,%d,%d,%d],\"palettes\":[", BlendKey, Base.M[0][0], Base.M[0][1],
			Base.M[0][2], Base.M[1][0], Base.M[1][1], Base.M[1][2], Base.M[2][0], Base.M[2][1], Base.M[2][2]);
		Line += Text;
		// The palettes' CRCs (the CLUT's 16 or 256 colours, RegionAlias's Palette), each once.
		std::vector<uint32> Palettes;
		for (FPart& Part : Data)
		{
			const int Per = TexelsPerUnit(Part.Page.Depth);
			std::vector<uint16> Colours(Per == 4 ? 16 : Per == 2 ? 256 : 0);
			for (std::size_t Colour = 0; Colour < Colours.size(); ++Colour)
			{
				Colours[Colour] = Vram.TexelAt(Part.Clut.X + static_cast<int>(Colour), Part.Clut.Y);
			}
			Part.Palette = Colours.empty() ? 0u : Crc32OfUnits(Colours);
			if (std::find(Palettes.begin(), Palettes.end(), Part.Palette) == Palettes.end())
			{
				std::snprintf(Text, sizeof(Text), "%s\"%08x\"", Palettes.empty() ? "" : ",", Part.Palette);
				Line += Text;
				Palettes.push_back(Part.Palette);
			}
		}
		Line += "],\"parts\":[";
		for (std::size_t Number = 0; Number < Parts.size(); ++Number)
		{
			const FSpriteQuad& Quad = *Parts[Number];
			const FPart& Part = Data[Number];
			const auto& Q = Quad.Corners;
			std::snprintf(Text, sizeof(Text),
				"%s{\"corners\":[[%d,%d],[%d,%d],[%d,%d],[%d,%d]],\"own\":[[%.2f,%.2f],[%.2f,%.2f],[%.2f,%.2f],[%.2f,%.2f]],\"own_matrix\":%d,"
				"\"u0\":%d,\"u1\":%d,\"v0\":%d,\"v1\":%d,\"cell_v0\":%d,\"cell_v1\":%d,\"page\":[%d,%d],\"depth\":%d,\"page_blend\":%d,\"clut\":[%d,%d],"
				"\"code\":\"%08x\",\"raw\":%d,\"semi\":%d,\"ot\":%d,\"palette\":\"%08x\",\"names\":[",
				Number == 0 ? "" : ",", Q[0][0], Q[0][1], Q[1][0], Q[1][1], Q[2][0], Q[2][1], Q[3][0], Q[3][1], Part.Own[0][0], Part.Own[0][1], Part.Own[1][0],
				Part.Own[1][1], Part.Own[2][0], Part.Own[2][1], Part.Own[3][0], Part.Own[3][1], Part.bOwnMatrix ? 1 : 0, Quad.U0, Quad.U1, Quad.V0, Quad.V1,
				Quad.CellV0, Quad.CellV1, Part.Page.X, Part.Page.Y, static_cast<int>(Part.Page.Depth), static_cast<int>(Part.Page.Blend), Part.Clut.X,
				Part.Clut.Y, Quad.ColorCode, static_cast<int>(Quad.ColorCode >> 24 & 1), static_cast<int>(Quad.ColorCode >> 25 & 1), Quad.OtIndex,
				Part.Palette);
			Line += Text;
			// The Beetle names of the uploads under the texels (the frame report's), console rows only.
			if (Part.Page.Y < FVram::Height)
			{
				bool bFirst = true;
				for (const FBeetleTexturePart& Upload : PartsUnder(Vram, Part.Page, Part.Clut, Part.FirstU, Part.FirstV, Part.Wide, Part.High))
				{
					Line += (bFirst ? "\"" : ",\"") + BeetleTextureFileName({Upload.Upload, Upload.Palette}) + "\"";
					bFirst = false;
				}
			}
			std::snprintf(Text, sizeof(Text), "],\"tu\":%d,\"tv\":%d,\"w\":%d,\"h\":%d,\"texels\":\"", Part.FirstU, Part.FirstV, Part.Wide, Part.High);
			Line += Text;
			Line.reserve(Line.size() + Part.Rgba.size() * 2 + 8);
			for (const uint8 Byte : Part.Rgba)
			{
				Line += Digits[Byte >> 4];
				Line += Digits[Byte & 15];
			}
			Line += "\"}";
		}
		Line += "]}\n";
		std::fwrite(Line.data(), 1, Line.size(), FrameRecord.File);
		std::fflush(FrameRecord.File);
	}

	namespace
	{
		/**
		 * The classes of what a frame holds that BuildWorld and BuildScreen leave undrawn or draw by a stand-in, in the order
		 * Unhandled gives them: each named after the core's field or link it reads, with what the bridge does with it.
		 */
		constexpr std::array<const char*, 28> UnhandledClasses{
			"blank_screen", // a program runs and nothing is drawn: no screen kind for it (the debug menu; the Battling arena until 14.11)
			"battling_program", // the Battling arena's frames (in the world map's frame form): drawn since 14.11 (AddMapScene, PushArenaLayer), counted for checks
			"battling_unframed", // the arena runs and has drawn no frame yet: nothing drawn (black, as Weltall's view before its first frame)
			"battling_pause_blur", // a paused frame's picture (PictureBlurs): drawn without its blurs (the 2D layer over it as the game draws it)
			"battling_trails", // the menus' demonstration (bTrails): each frame over a cleared screen, not over the one before dimmed
			"battling_scene_blended", // semi-transparent triangles of the arena's scene (effects, shadows): blended in linear light in a float buffer
			"battle_transition", // the battle's opening transition (DefaultTransition / SetupTransition): drawn since 13.11 (PushBattleTransition), counted for checks
			"battle_unbegun", // the battle runs, its show not begun and no transition: nothing drawn
			"battle_screen_wave", // the battle's screen wave (FBattleShow::ScreenWave running): the screen drawn without its waving
			"battle_scene_blended", // semi-transparent triangles of the battle's scene: blended in Godot's linear float buffer, not as the PS1's 8 bits
			"battle_tiles", // tiles, lines, screen quads, model polygons, cloths, trails of a battle frame: code carried over, never seen drawn
			"field_gears", // a gear's model the field draws (Order entries of kind Gear): drawn since 13.11 (AddFieldGears), counted for checks
			"field_sprite_models", // a spawned child's model (Order entries of kind SpriteModel): drawn since 13.11 (AddFieldSpriteModels), counted for checks
			"field_scrolled_models", // placed models whose texture coordinates the scripts scroll (ScrolledModels, U or V not 0): drawn scrolled since 25.12.2026, counted for checks
			"field_screen_wave", // the field's screen wave (bScreenWave): drawn since 13.11 (ScreenWave, main.gd), counted for checks
			"field_draw_clip", // the scene clipped to a part of the screen (DrawClip not the whole 320 x 224): drawn unclipped
			"field_cover_from_vram", // the picture of the screen drawn from VRAM's picture area (Cover shown, not bScreen): not drawn
			"field_frame_of_map_before", // a frame of the map before (its scenery is not the scene's): nothing of the world drawn
			"field_order_by_depth", // the field's entries drawn through the depth buffer, not in the frame's Order (the PS1's painter's order)
			"world_soft_blend", // semi-transparent triangles of the field's and the world map's scene: blended in linear light in a float buffer
			"map_waver", // the world map's screen waver (WaverShifts not 0): drawn without it
			"map_gear_or_arena", // world map polygons of the Gear or Effect layer (a gear's model, the arena's effects): drawn as polygons, never checked
			"menu_gear_shop_model", // the gear shop's model under its menu (FMenuProgram::GearModel): not drawn
			"button_glyphs", // the player's button pictures in message text (TextButtons): the game's own glyphs drawn
			"sprites_from_vram", // sprite pieces not wholly from the pack (SpritePartial + SpriteVram of the last BuildWorld)
			"screen_2d_from_vram", // textured 2D primitives not from the pack (ScreenTextured - ScreenHd of the last BuildScreen)
			"scenery_from_vram", // scenery polygons from VRAM, or on a page partly outside the pack's pictures (SceneryVram + SceneryHdMixed)
			"waiting_textures", // primitives drawn from VRAM while their picture loads (lazy textures; 0 headless)
		};
	}

	std::vector<float> FSession::ScreenWave() const
	{
		const FImpl& I = *Impl;
		std::vector<float> Out;
		const FFieldFrame* Frame = I.Field() != nullptr && I.ScreenNow() == EScreenKind::Field ? I.Frame() : nullptr;
		if (Frame == nullptr || FImpl::WithoutTask7() || !Frame->bScreenWave || Frame->WideWave.size() != static_cast<std::size_t>(FFieldScreenWave::WideColumns * FFieldScreenWave::Rows))
		{
			return Out;
		}
		// The wide grid (FFieldScreenWave::BuildWideCells): columns from WideMargin left of the screen's first, 16 pixels each.
		constexpr int32 Cell = FFieldScreenWave::CellSize;
		for (int32 Row = 0; Row < FFieldScreenWave::Rows; ++Row)
		{
			for (int32 Column = 0; Column < FFieldScreenWave::WideColumns; ++Column)
			{
				const FFieldScreenWaveCell& Waved = Frame->WideWave[static_cast<std::size_t>(Row * FFieldScreenWave::WideColumns + Column)];
				const int32 Left = (Column - FFieldScreenWave::WideMargin) * Cell, Top = Row * Cell;
				for (std::size_t Corner = 0; Corner < 4; ++Corner)
				{
					Out.insert(Out.end(), {static_cast<float>(Waved.Corners[Corner][0]), static_cast<float>(Waved.Corners[Corner][1]),
						static_cast<float>(Left + ((Corner & 1) != 0 ? Cell : 0)), static_cast<float>(Top + ((Corner & 2) != 0 ? Cell : 0))});
				}
			}
		}
		return Out;
	}

	std::vector<const char*> FSession::UnhandledNames()
	{
		return {UnhandledClasses.begin(), UnhandledClasses.end()};
	}

	std::vector<FUnhandled> FSession::Unhandled() const
	{
		const FImpl& I = *Impl;
		std::array<int, UnhandledClasses.size()> Counts{};
		const auto Count = [&](const char* Name, int By)
		{
			for (std::size_t Index = 0; Index < UnhandledClasses.size(); ++Index)
			{
				if (std::string_view(UnhandledClasses[Index]) == Name)
				{
					Counts[Index] += By;
					return;
				}
			}
		};
		if (I.Loop && I.Loop->Stage() == EGameLoopStage::Program)
		{
			if (I.ScreenNow() == EScreenKind::Blank)
			{
				Count("blank_screen", 1);
			}
			if (const FBattlingGameProgram* Arena = I.Battling())
			{
				const FBattlingFrame* Latest = Arena->LatestFrame();
				Count("battling_program", 1);
				Count("battling_unframed", Latest == nullptr ? 1 : 0);
				Count("battling_pause_blur", Latest != nullptr && Latest->PictureBlurs > 0 ? 1 : 0);
				Count("battling_trails", Latest != nullptr && Latest->bTrails ? 1 : 0);
				Count("battling_scene_blended", I.WorldBlended);
				Count("button_glyphs", Latest != nullptr ? static_cast<int>(Latest->TextButtons.size()) : 0);
			}
			if (const FBattleGameProgram* Fight = I.Battle())
			{
				const bool bBegun = Fight->Presentation().HasBegun();
				if (Fight->Runtime().IsInTransition() && (Fight->Runtime().DefaultTransition() != nullptr || Fight->Runtime().SetupTransition() != nullptr))
				{
					Count("battle_transition", 1);
				}
				else if (!bBegun)
				{
					Count("battle_unbegun", 1);
				}
				if (bBegun && Fight->Presentation().Show.ScreenWave().IsRunning())
				{
					Count("battle_screen_wave", 1);
				}
				if (const FBattleShowFrame* Frame = I.BattleFrame())
				{
					int Rare = static_cast<int>(Frame->Tiles.size() + Frame->Lines.size() + Frame->ScreenQuads.size() + Frame->ModelPolygons.size());
					if (Frame->Objects != nullptr)
					{
						Rare += static_cast<int>(Frame->Objects->Cloths.size() + Frame->Objects->Trails.size());
					}
					Count("battle_tiles", Rare);
					Count("battle_scene_blended", I.WorldBlended);
				}
			}
			if (const FFieldProgram* Field = I.Field())
			{
				if (const FFieldFrame* Frame = I.Frame())
				{
					int Gears = 0, Children = 0;
					for (const FFieldDrawItem& Item : Frame->Order)
					{
						Gears += Item.Kind == EFieldDrawKind::Gear ? 1 : 0;
						Children += Item.Kind == EFieldDrawKind::SpriteModel ? 1 : 0;
					}
					Count("field_gears", Gears);
					Count("field_sprite_models", Children);
					Count("field_scrolled_models", static_cast<int>(std::count_if(Frame->ScrolledModels.begin(), Frame->ScrolledModels.end(),
						[](const FFieldScrolledModel& Model) { return Model.U != 0 || Model.V != 0; })));
					Count("field_screen_wave", Frame->bScreenWave && Frame->bSceneDrawn ? 1 : 0);
					const bool bWhole = Frame->DrawClip.X <= 0 && Frame->DrawClip.Y <= 0 && Frame->DrawClip.Width >= FFieldScreenWave::ScreenWidth
						&& Frame->DrawClip.Height >= FFieldScreenWave::ScreenHeight;
					Count("field_draw_clip", !bWhole && Frame->bSceneDrawn ? 1 : 0);
					Count("field_cover_from_vram", Frame->Cover.bShown && !Frame->Cover.bScreen ? 1 : 0);
					const FFieldScene& Scene = Field->Drawing().Scene();
					const bool bBefore = Frame->Scenery.Polygons.size() != Scene.Polygons.size() || Frame->Scenery.Objects.size() != Scene.Objects.size();
					Count("field_frame_of_map_before", bBefore && Frame->bSceneDrawn ? 1 : 0);
					if (Frame->bSceneDrawn && !bBefore)
					{
						Count("field_order_by_depth", static_cast<int>(Frame->Order.size()));
					}
					Count("button_glyphs", static_cast<int>(Frame->TextButtons.size()));
				}
				Count("world_soft_blend", I.WorldBlended);
			}
			if (const FWorldMapProgram* Map = I.WorldMap())
			{
				if (const FWorldMapFrame* Frame = Map->LatestFrame())
				{
					Count("map_waver", std::any_of(Frame->WaverShifts.begin(), Frame->WaverShifts.end(), [](int16 Shift) { return Shift != 0; }) ? 1 : 0);
					Count("map_gear_or_arena", static_cast<int>(std::count_if(Frame->Polygons.begin(), Frame->Polygons.end(), [](const FWorldMapPolygon& Polygon)
						{ return Polygon.Layer == EWorldMapLayer::Gear || Polygon.Layer == EWorldMapLayer::Effect; })));
				}
				Count("world_soft_blend", I.WorldBlended);
			}
			if (const FMenuProgram* Menu = I.RunningMenu())
			{
				Count("menu_gear_shop_model", Menu->GearModel() != nullptr ? 1 : 0);
			}
		}
		Count("sprites_from_vram", I.SpritePartial + I.SpriteVram);
		Count("screen_2d_from_vram", I.ScreenTextured - I.ScreenHd);
		Count("scenery_from_vram", I.SceneryVram + I.SceneryHdMixed);
		Count("waiting_textures", I.Waiting);
		std::vector<FUnhandled> Out;
		for (std::size_t Index = 0; Index < UnhandledClasses.size(); ++Index)
		{
			Out.push_back({UnhandledClasses[Index], Counts[Index]});
		}
		return Out;
	}

	void FSession::Observe(FGameSession* Session, FGameLoop* Loop)
	{
		FImpl& I = *Impl;
		if (I.bObserved)
		{
			(void)I.Loop.release();
			(void)I.Session.release();
		}
		else
		{
			I.Loop.reset();
			I.Session.reset();
		}
		I.bObserved = Session != nullptr && Loop != nullptr;
		if (!I.bObserved)
		{
			I.ObservedMenus = nullptr;
			I.ObservedSession = nullptr;
			I.ForgetGame();
			return;
		}
		// The story walk's run gives its sessions Weltall's FMenuGameMenus (StorySweepRun.cpp, Begin): no RTTI, so a static cast.
		I.ObservedMenus = static_cast<const FMenuGameMenus*>(Session->Menus());
		if (Session != I.ObservedSession)
		{
			// A new game powered on (the run begins anew from a state): nothing drawn from the one before holds.
			I.ObservedSession = Session;
			I.ForgetGame();
		}
		I.Session.reset(Session);
		I.Loop.reset(Loop);
		I.AfterFrame();
	}

	int FSession::VblanksPerFrame() const
	{
		return Impl->Loop ? Impl->Loop->VblanksPerFrame() : 2;
	}

	double FSession::VblankSeconds()
	{
		return PsxTiming::FrameSeconds;
	}

	int FSession::VblanksDue(double Seconds)
	{
		// As Weltall's game screen runs a fast-forward (GameLoopScreen.cpp, Update): the session told the pace (the play time
		// and the pads' repeat count the player's own time alone), the clock bringing that many times the vertical blanks.
		const int Pace = GamePace();
		if (Impl->Session)
		{
			Impl->Session->SetPace(Pace);
		}
		return Impl->Vblanks.Advance(Seconds, Pace);
	}

	int FSession::SoundRate()
	{
		return IGameSound::SampleRate;
	}

	int FSession::SoundLeadFrames()
	{
		return static_cast<int>(std::ceil(FTickClock::MaxTicksPerAdvance * PsxTiming::FrameSeconds * IGameSound::SampleRate));
	}

	std::string FSession::Hear(int LatencyFrames)
	{
		FImpl& I = *Impl;
		if (!I.Sound)
		{
			return "not open";
		}
		I.bHeard = true;
		I.HeardLatency = LatencyFrames;
		// As Weltall's UGameSoundSubsystem::Start tells the core (Source/Weltall/Private/Audio/GameSoundSubsystem.cpp): what
		// waits on the heard sound (a movie's pictures) follows it from now on.
		I.Sound->Sound()->SetHeard(static_cast<uint32>(std::max(LatencyFrames, 0)));
		return {};
	}

	bool FSession::Heard() const
	{
		return Impl->bHeard;
	}

	bool FSession::RenderSound(int16_t* Stereo, int Frames)
	{
		FImpl& I = *Impl;
		if (!I.bHeard || !I.Sound || Frames <= 0)
		{
			return false;
		}
		// The samples as Weltall's UGameSoundWave::OnGeneratePCMAudio takes them: the driver's interrupts run among them as
		// they fall due (FGameSoundSystem::Render).
		I.Sound->Sound()->Render(std::span<int16>(reinterpret_cast<int16*>(Stereo), static_cast<std::size_t>(Frames) * 2));
		return true;
	}

	std::array<int, 3> FSession::SoundingVoices() const
	{
		std::array<int, 3> ByKind{};
		const FImpl& I = *Impl;
		if (!I.Sound)
		{
			return ByKind;
		}
		const FLockedGameSound Locked = I.Sound->Sound()->Lock();
		for (int32 Voice = 0; Voice < FSpu::VoiceCount; ++Voice)
		{
			// The voice's envelope level (its register 0Ch).
			constexpr uint32 LevelRegister = 0x0C;
			if (Locked.Spu().Read(static_cast<uint32>(Voice) * 16 + LevelRegister) != 0)
			{
				++ByKind[static_cast<std::size_t>(Locked.Driver().VoiceKind(Voice))];
			}
		}
		return ByKind;
	}

	FFrameInfo FSession::Info() const
	{
		FFrameInfo Info;
		const FImpl& I = *Impl;
		if (I.Tour.bManual)
		{
			Info.bTourManual = true;
			// Cross only once the battle's win is asked for (the state's own after 90 frames, a record's on Space): tapped
			// in the battle itself it started the party's attack, and the next battle began over its playback.
			Info.bTourSkip = I.Tour.bChained;
			// The battle's place among those the review fights (FTour::Shown), and their number.
			Info.TourRecord = I.Tour.Fighting >= 0 && static_cast<std::size_t>(I.Tour.Fighting) < I.Tour.Shown.size() ? I.Tour.Shown[static_cast<std::size_t>(I.Tour.Fighting)] : -1;
			Info.TourRecords = I.Tour.ShownCount;
			if (I.Tour.Fighting >= 0)
			{
				const std::size_t K = static_cast<std::size_t>(I.Tour.Fighting);
				Info.TourWhere = "stage " + I.Tour.Records[K].first + ", " + I.Tour.Wheres[K];
			}
		}
		Info.PaletteHeld = I.PaletteHeldLookups;
		Info.HdUpload = I.HdUpload;
		Info.HdRect = I.HdRect;
		Info.HdSplit = I.HdSplit;
		Info.HdBeyond = I.HdBeyond;
		Info.SpriteBeyond = I.SpriteBeyond;
		Info.ScreenBeyond = I.ScreenBeyond;
		Info.KindsPlainDrawn = I.KindsPlainDrawn;
		Info.KindsRimDrawn = I.KindsRimDrawn;
		Info.KindsRimTexels = I.KindsRimTexels;
		Info.KindsRimScenery = I.KindsRimScenery;
		Info.BattleGlyphs = I.BattleGlyphs;
		Info.FromVram = I.FromVram;
		Info.MissNoUpload = I.MissNoUpload;
		Info.MissSplit = I.MissSplit;
		Info.MissName = I.MissName;
		Info.RectHitsByShift = I.RectHitsByShift;
		Info.PageHits = I.PageHits;
		Info.MapLoads = I.SceneGeneration;
		Info.SpritePieces = I.SpritePieces;
		Info.SpriteHd = I.SpriteHd;
		Info.WholeFrames = I.WholeFramesDrawn;
		Info.GroundDrawn = I.GroundDrawn;
		Info.GroundCutOut = I.GroundCutOut;
		Info.WorldChartDrawn = I.WorldCharts.Drawn;
		Info.WorldChartDynamic = I.WorldCharts.Dynamic;
		Info.WorldChartFailed = I.WorldCharts.Failed;
		Info.WorldChartWaiting = I.WorldCharts.Waiting;
		Info.WorldChartSmooth = I.WorldCharts.Smooth;
		Info.SpritePartial = I.SpritePartial;
		Info.SpriteVram = I.SpriteVram;
		Info.SpriteNoUpload = I.SpriteNoUpload;
		Info.SpriteAllInPack = I.SpriteAllInPack;
		Info.SpriteSplitGaps = I.SpriteSplitGaps;
		Info.ScreenTextured = I.ScreenTextured;
		Info.ScreenHd = I.ScreenHd;
		Info.SpriteWaiting = I.SpriteWaiting;
		Info.SpritePadded = I.SpritePadded;
		Info.ScreenWaiting = I.ScreenWaiting;
		Info.ScreenNoUpload = I.ScreenNoUpload;
		Info.ScreenAllInPack = I.ScreenAllInPack;
		Info.SceneryHd = I.SceneryHd;
		Info.SceneryVram = I.SceneryVram;
		Info.SceneryHdMixed = I.SceneryHdMixed;
		Info.SceneryLaid = I.SceneryLaid;
		Info.SceneryUnjoined = I.SceneryUnjoined;
		Info.ScreenPrimitives = I.ScreenPrimitives;
		Info.ScreenHash = I.ScreenHash;
		Info.Waiting = I.Waiting;
		if (!I.Loop)
		{
			return Info;
		}
		Info.Program = static_cast<int>(I.Loop->Program());
		Info.Stage = static_cast<int>(I.Loop->Stage());
		if (I.Session)
		{
			Info.Story = I.Session->Game().SavedEventVariable(0);
		}
		Info.Screen = I.ScreenNow();
		const FScreenSize Size = FImpl::ScreenSizeOf(Info.Screen);
		Info.ScreenWidth = Size.Width;
		Info.ScreenHeight = Size.Height;
		if (const FMenuProgram* Menu = I.RunningMenu())
		{
			Info.MenuMode = static_cast<int>(I.Session->Kernel().MenuMode);
			Info.MenuNumber = Menu->Snapshot().Number;
			Info.MenuPrimitives = static_cast<int>(Menu->Snapshot().Primitives.size());
		}
		int View = -1;
		if (const FMoviePlayer* Player = I.PlayingMovie(View))
		{
			Info.MovieFrame = static_cast<int>(Player->FrameNumber());
			Info.MovieView = View;
		}
		Info.MoviePicture = I.MovieShown ? I.MovieRevision : 0;
		Info.MovieDisc = I.MovieShown ? I.MovieDisc : 0;
		Info.MovieNumber = I.MovieShown ? I.MovieNumber : -1;
		Info.MovieSubtitle = I.MovieShown && I.MovieSubtitle ? I.MovieSubtitleRevision : 0;
		// The disc in the drive as the movie started, which keys the display's replacements; its sectors are read from the
		// voice disc of that number where the session holds one (SetVoices, FGameSession::MovieDisc), from this disc otherwise.
		Info.MovieSource = I.MovieShown ? I.IdOfDisc(I.MovieDisc - 1) : std::string();
		if (I.Session)
		{
			const int Drive = I.Session->DiscNumber();
			Info.DriveDisc = Drive + 1;
			Info.DriveDiscId = I.IdOfDisc(Drive);
			if (Drive == I.PlayedNumber)
			{
				Info.DriveDiscFile = !I.TranslationImage.empty() ? I.TranslationImage : I.Identity ? FImpl::Utf8Of(I.Library.FileOf(I.Identity->Release)) : std::string();
			}
			else if (Drive >= 0 && Drive < static_cast<int>(I.AddedDiscs.size()))
			{
				Info.DriveDiscFile = I.AddedDiscs[static_cast<std::size_t>(Drive)].File;
			}
		}
		Info.DiscsHeld = I.Session ? 1 << I.PlayedNumber : 0;
		for (std::size_t Number = 0; Number < I.AddedDiscs.size(); ++Number)
		{
			Info.DiscsHeld |= I.AddedDiscs[Number].Index ? 1 << Number : 0;
		}
		if (I.WantedDisc >= 0)
		{
			Info.DiscWanted = I.WantedDisc + 1;
			Info.DiscWantedKind = I.TranslationImage.empty() ? "usa" : "rus";
			const std::vector<std::filesystem::path> Folders = I.DiscFolders();
			Info.DiscWantedFolder = Folders.empty() ? std::string() : FImpl::Utf8Of(Folders[0]);
		}
		Info.MovieShownFrame = I.MovieShown ? static_cast<int>(I.MovieShownFrame) : 0;
		Info.MovieWidth = I.MovieShown ? I.MovieShown->Width : 0;
		Info.MovieHeight = I.MovieShown ? I.MovieShown->Height : 0;
		if (I.Session)
		{
			Info.CardLevel = I.Session->ChapterCardLine().empty() ? 0 : I.Session->ChapterCard().Level();
		}
		if (const FFieldProgram* Field = I.Field())
		{
			const FEventContext& Context = Field->Runtime().Context();
			Info.bField = true;
			Info.bPlayerControlled = Context.bPlayerControlled;
			Info.bMenuLocked = Context.bMenuLocked;
			if (const FFieldFrame* Latest = I.Frame())
			{
				Info.bCover = Latest->Cover.bShown;
				Info.bCoverScreen = Latest->Cover.bScreen;
				Info.CoverTaken = Latest->Cover.Taken;
				Info.ScreenInVram = static_cast<int>(Latest->ScreenInVram.size());
			}
			Info.Map = Context.RunningMap;
			Info.bRunning = Context.bFieldRunning;
			Info.Leader = Context.PartyActors[0];
			if (Info.Leader >= 0 && static_cast<std::size_t>(Info.Leader) < Context.Actors.size())
			{
				const auto& Position = Context.Actors[static_cast<std::size_t>(Info.Leader)].Position;
				Info.LeaderPosition = {Position[0], Position[1], Position[2]};
				// ActorSprite is the runtime's own non-const lookup; it only finds the sprite.
				if (const FSprite* Sprite = const_cast<FFieldSprites&>(Field->Runtime().Sprites()).ActorSprite(Info.Leader))
				{
					Info.LeaderFrame = Sprite->Frame;
				}
			}
			Info.bMessageOpen = std::any_of(Context.Messages.Windows.begin(), Context.Messages.Windows.end(),
				[](const FFieldMessageWindow& Window) { return Window.bOpen; });
			if (const FFieldFrame* Frame = I.Frame())
			{
				Info.bSceneDrawn = Frame->bSceneDrawn;
				Info.Tick = static_cast<int>(Frame->Tick);
				Info.Characters = static_cast<int>(Frame->Characters.size());
				Info.Background = {Frame->Background.R, Frame->Background.G, Frame->Background.B};
				Info.ProjectionDistance = static_cast<float>(std::max<uint16>(Frame->View.ProjectionDistance, 1));
			}
		}
		else if (const FWorldMapProgram* Map = I.WorldMap())
		{
			// The world map is drawn as the battle is: as the PS1 draws it, in its frame's order, no light of the port's.
			const FWorldMapContext& Context = Map->Runtime().Context();
			Info.bWorldMap = true;
			Info.bUnlit = true;
			Info.SceneLines = FImpl::WorldMapScreen.Height;
			Info.WorldScene = Context.SceneNumber;
			Info.TravelMode = Context.TravelMode;
			Info.MapPlace = Context.Place;
			Info.CameraYaw = Context.CameraYaw;
			Info.bPlayerControlled = Map->TicksMap() && Map->Runtime().CouldOpenMenu();
			// Where the party (or what it rides) stands, in whole units (the context keeps 20.12).
			Info.LeaderPosition = {Context.Controlled.X >> 12, Context.Controlled.Y >> 12, Context.Controlled.Z >> 12};
			Info.MapPolygons = I.MapPolygons;
			Info.MapOneSidedDropped = I.MapOneSidedDropped;
			Info.MapAnimatedPieces = I.MapAnimatedPieces;
			Info.MapAnimatedHd = I.MapAnimatedHd;
			Info.MapLayers = I.MapLayers;
			Info.FadeLevel = Map->ScreenFade().Picture == FWorldMapScreenFade::EPicture::None ? -1 : Map->ScreenFade().Level;
			if (Map->ScreenFade().Picture == FWorldMapScreenFade::EPicture::ScreenBefore)
			{
				// The display gives the picture it shows now under this key (main.gd, as for the field's picture of the screen).
				Info.CoverTaken = I.MapScreenBefore;
			}
			if (const FWorldMapFrame* Frame = Map->LatestFrame())
			{
				Info.bSceneDrawn = true;
				Info.Tick = static_cast<int>(Frame->Tick);
				Info.ProjectionDistance = static_cast<float>(std::max<int32>(Frame->ProjectionDistance, 1));
			}
		}
		else if (I.Battle() != nullptr)
		{
			// The battle is drawn as the PS1 draws it: no light of the port's, the game's own shadows.
			Info.bBattle = true;
			Info.bUnlit = true;
			if (I.Battle()->Runtime().IsInTransition())
			{
				Info.CoverTaken = I.BattleScreenBefore;
			}
			Info.ScreenWidth = MenuScreenSize.Width;
			Info.ScreenHeight = MenuScreenSize.Height;
			if (const FBattleShowFrame* Frame = I.BattleFrame())
			{
				Info.bSceneDrawn = Frame->bStageDrawn;
				Info.BattleStep = static_cast<int>(Frame->Step);
				Info.Tick = static_cast<int>(Frame->Step);
				Info.ProjectionDistance = static_cast<float>(std::max<int32>(Frame->ProjectionDistance, 1));
				if (Frame->bCleared)
				{
					Info.Background = {FilledChannel(Frame->ClearColor[0]), FilledChannel(Frame->ClearColor[1]), FilledChannel(Frame->ClearColor[2])};
				}
				const std::size_t Layer = FImpl::FirstLayer(*Frame);
				Info.SceneLinks = static_cast<int>(Layer);
				Info.OverLinks = static_cast<int>(Frame->Order.size() - Layer);
				if (std::any_of(Frame->Order.begin(), Frame->Order.end(), [](const FBattleShowLink& Link) { return Link.Kind == EBattleShowLink::Fade; }))
				{
					Info.FadeLinked = 1;
					Info.FadeMode = Frame->Fade.Mode;
					Info.FadeColour = {Frame->Fade.Color[0], Frame->Fade.Color[1], Frame->Fade.Color[2]};
					Info.bFadeFromEffect = Frame->Fade.bFromEffect;
					Info.FlashShare = FImpl::FlashShareOf(Frame->Fade, I.BattleFlashes);
				}
				Info.HudPrimitives = static_cast<int>(Frame->Hud.Primitives.size());
				// FNV-1a over what the HUD draws and where: a window opened, a cursor moved, a gauge filled.
				uint32 Hash = 2166136261u;
				const auto Mix = [&Hash](uint32 Value) {
					for (int Byte = 0; Byte < 4; ++Byte)
					{
						Hash = (Hash ^ (Value >> (Byte * 8) & 0xFF)) * 16777619u;
					}
				};
				for (const FMenuPrimitive& Primitive : Frame->Hud.Primitives)
				{
					Mix(Primitive.Code);
					for (const FMenuCorner& Corner : Primitive.Corners)
					{
						Mix(static_cast<uint16>(Corner.X) | static_cast<uint32>(static_cast<uint16>(Corner.Y)) << 16);
						Mix(Corner.U | Corner.V << 8);
					}
				}
				Info.HudHash = Hash;
			}
		}
		else if (const FBattlingGameProgram* Arena = I.Battling())
		{
			// The arena is drawn as the world map is: its frame in the same form, unlit, in its order, on its own 218 lines.
			const FBattlingFight& Fight = Arena->Fight();
			Info.bBattling = true;
			Info.bUnlit = true;
			Info.SceneLines = FImpl::BattlingScreen.Height;
			Info.ArenaStage = static_cast<int>(Arena->Stage());
			Info.ArenaState = Fight.State;
			Info.ArenaRound = Fight.Round;
			Info.ArenaWinner = Fight.Winner;
			Info.ArenaResult = Fight.Result;
			for (std::size_t Side = 0; Side < 2; ++Side)
			{
				const FBattlingFighter& Fighter = Fight.Fighters[Side];
				Info.ArenaGears[Side] = Arena->Gears()[Side];
				Info.ArenaHp[Side] = Fighter.Hp;
				Info.ArenaMaxHp[Side] = Fighter.MaxHp;
				Info.ArenaPositions[Side] = {Fighter.Position[0], Fighter.Position[1], Fighter.Position[2]};
			}
			if (const FBattlingFrame* Latest = Arena->LatestFrame())
			{
				Info.Tick = static_cast<int>(Latest->Pass);
				Info.ArenaColumns = Latest->Columns;
				Info.ArenaBlurs = Latest->PictureBlurs;
				Info.bArenaTrails = Latest->bTrails;
			}
			if (const FBattlingFrame* Shown = I.ArenaSceneFrame())
			{
				Info.bSceneDrawn = !Shown->Scene.Polygons.empty();
				Info.ProjectionDistance = static_cast<float>(std::max<int32>(Shown->Scene.ProjectionDistance, 1));
				// The clear colour as the GPU fills the screen with it (BattlingView.cpp, BattlingClearColor).
				Info.Background = {FilledChannel(Shown->Clear.R), FilledChannel(Shown->Clear.G), FilledChannel(Shown->Clear.B)};
			}
			Info.MapPolygons = I.MapPolygons;
			Info.MapOneSidedDropped = I.MapOneSidedDropped;
			Info.MapLayers = I.MapLayers;
		}
		return Info;
	}

	std::string FSession::DebugArena() const
	{
		const FImpl& I = *Impl;
		const FBattlingFrame* Shown = I.ArenaSceneFrame();
		if (Shown == nullptr)
		{
			return "no arena frame\n";
		}
		const FWorldMapFrame& Scene = Shown->Scene;
		const float Distance = static_cast<float>(std::max<int32>(Scene.ProjectionDistance, 1));
		const float Lines = static_cast<float>(FImpl::BattlingScreen.Height);
		const float ColumnScale = FImpl::ArenaColumnScale(*Shown);
		// As BeginMapDrawing places a point and main.gd's camera (fov from scene_lines) projects it onto the 320 x 218 screen.
		const float Across = (static_cast<float>(Scene.ScreenCenterX) * ColumnScale - 160.0f) / Distance;
		const float Lower = (static_cast<float>(Scene.ScreenCenterY) - Lines / 2.0f) / Distance;
		std::array<double, 11> Sum{}, Largest{}, SumX{}, SumY{};
		std::array<int, 11> Corners{}, Far{}, Saturated{};
		for (const FWorldMapPolygon& Polygon : Scene.Polygons)
		{
			// The sky's view corners reach past the screen's sides (its ScreenX keep the screen's corners): not compared.
			if (Polygon.Layer == EWorldMapLayer::Sky)
			{
				continue;
			}
			const std::size_t Layer = std::min<std::size_t>(static_cast<std::size_t>(Polygon.Layer), 10);
			for (std::size_t Corner = 0; Corner < Polygon.CornerCount && Corner < 4; ++Corner)
			{
				const std::array<float, 3>& View = Polygon.View[Corner];
				if (View[2] < 1.0f)
				{
					continue;
				}
				// The GTE saturates its screen coordinates at -1024..1023: a corner projected past them is not comparable.
				if (std::abs(Polygon.ScreenX[Corner]) >= 1023 || std::abs(Polygon.ScreenY[Corner]) >= 1023)
				{
					++Saturated[Layer];
					continue;
				}
				// Nearer than half the projection distance the GTE's divide saturates (its quotient capped at 2): its pixel is not the projection.
				if (View[2] * 2.0f < Distance)
				{
					++Saturated[Layer];
					continue;
				}
				const float X = 160.0f + (View[0] * ColumnScale + Across * View[2]) * Distance / View[2];
				const float Y = Lines / 2.0f + (View[1] + Lower * View[2]) * Distance / View[2];
				const double Dx = X - Polygon.ScreenX[Corner] * ColumnScale, Dy = Y - Polygon.ScreenY[Corner];
				const double Off = std::hypot(Dx, Dy);
				Sum[Layer] += Off;
				SumX[Layer] += Dx;
				SumY[Layer] += Dy;
				Far[Layer] += Off > 2.0 ? 1 : 0;
				Largest[Layer] = std::max(Largest[Layer], Off);
				++Corners[Layer];
			}
		}
		std::string Out;
		char Line[200];
		std::snprintf(Line, sizeof(Line), "arena frame: centre %d,%d distance %d columns %d polygons %zu\n", Scene.ScreenCenterX, Scene.ScreenCenterY, Scene.ProjectionDistance,
			Shown->Columns, Scene.Polygons.size());
		Out += Line;
		static constexpr std::array<const char*, 11> Names{"terrain", "sky", "horizon", "sprite", "model", "shadow", "tree", "cloud", "particle", "gear", "effect"};
		for (std::size_t Layer = 0; Layer < Names.size(); ++Layer)
		{
			if (Corners[Layer] > 0)
			{
				std::snprintf(Line, sizeof(Line), "  %s: %d corners (%d saturated), placed vs the GTE's pixel: mean %.3f (x %+.3f, y %+.3f), over 2 px %d, largest %.3f\n",
					Names[Layer], Corners[Layer], Saturated[Layer], Sum[Layer] / Corners[Layer], SumX[Layer] / Corners[Layer], SumY[Layer] / Corners[Layer], Far[Layer],
					Largest[Layer]);
				Out += Line;
			}
		}
		return Out;
	}

	std::string FSession::DebugBattle() const
	{
		const FImpl& I = *Impl;
		const FBattleGameProgram* Fight = I.Battle();
		if (Fight == nullptr)
		{
			return "no battle\n";
		}
		const FBattleShowFrame* Frame = I.BattleFrame();
		char Line[512];
		std::snprintf(Line, sizeof(Line), "battle: begun %d started %d paused %d fault %d in-transition %d\n", Fight->Presentation().HasBegun(),
			Fight->Presentation().Show.HasStarted(), Fight->Presentation().IsPaused(), static_cast<int>(Fight->Presentation().Fault()),
			Fight->Runtime().IsInTransition());
		std::string Out = Line;
		if (Frame == nullptr)
		{
			return Out;
		}
		std::array<int, 10> Kinds{};
		for (const FBattleShowLink& Link : Frame->Order)
		{
			++Kinds[std::min<std::size_t>(static_cast<std::size_t>(Link.Kind), Kinds.size() - 1)];
		}
		std::array<int, 4> ObjectKinds{};
		int Stage = 0;
		if (Frame->Objects != nullptr)
		{
			for (const FBattleObjectLink& Link : Frame->Objects->Links)
			{
				++ObjectKinds[static_cast<std::size_t>(Link.Kind) & 3];
				if (Link.Kind == EBattleObjectDraw::Polygon && Link.Index < Frame->Objects->Polygons.size())
				{
					Stage += Frame->Objects->Parts[Frame->Objects->Polygons[Link.Index].Part].Slot == FBattleObjects::StageSlot ? 1 : 0;
				}
			}
		}
		std::snprintf(Line, sizeof(Line),
			"frame step %u view distance %d centre %d,%d stage %d cleared %d clear %d,%d,%d vram rev %u\n"
			"order %zu: quad %d tri %d fade %d hud %d object %d backdrop %d tile %d line %d screenquad %d modelpoly %d; first layer at %zu\n"
			"objects links: polygon %d (stage %d) shadow %d cloth %d trail %d; backdrop dome packets %zu\n"
			"hud primitives %zu, fade mode %d colour %d,%d,%d\n",
			Frame->Step, Frame->ProjectionDistance, Frame->CentreX, Frame->CentreY, Frame->bStageDrawn, Frame->bCleared, Frame->ClearColor[0],
			Frame->ClearColor[1], Frame->ClearColor[2], Frame->VramRevision, Frame->Order.size(), Kinds[0], Kinds[1], Kinds[2], Kinds[3], Kinds[4],
			Kinds[5], Kinds[6], Kinds[7], Kinds[8], Kinds[9], FImpl::FirstLayer(*Frame), ObjectKinds[0], Stage, ObjectKinds[1], ObjectKinds[2],
			ObjectKinds[3], Frame->Backdrop.Dome.size(), Frame->Hud.Primitives.size(), Frame->Fade.Mode, Frame->Fade.Color[0], Frame->Fade.Color[1],
			Frame->Fade.Color[2]);
		Out += Line;
		std::array<int, 11> Drawers{};
		for (const FBattleShowQuad& Quad : Frame->Quads)
		{
			if (Quad.Drawer < Frame->Drawers.size())
			{
				++Drawers[std::min<std::size_t>(static_cast<std::size_t>(Frame->Drawers[Quad.Drawer].Kind), Drawers.size() - 1)];
			}
		}
		std::snprintf(Line, sizeof(Line), "quads by drawer: sprite %d shadow %d number %d totalburst %d total %d marker %d tile %d line %d trail %d model %d extension %d\n",
			Drawers[0], Drawers[1], Drawers[2], Drawers[3], Drawers[4], Drawers[5], Drawers[6], Drawers[7], Drawers[8], Drawers[9], Drawers[10]);
		Out += Line;
		// The order in runs of one kind: kind (Q quad, T triangle, F fade, H HUD, O object, B backdrop, t tile, l line, S screen quad, M model
		// polygon), its first and last table entry, how many.
		std::snprintf(Line, sizeof(Line), "polygons in front / clipped at the eye / behind it: scene %d %d %d, 2D layer %d %d %d\n", I.WorldBehind[0],
			I.WorldBehind[1], I.WorldBehind[2], I.ScreenBehind[0], I.ScreenBehind[1], I.ScreenBehind[2]);
		Out += Line;
		Out += "order runs:";
		static const char KindLetters[] = "QTFHOBtlSM";
		for (std::size_t Index = 0; Index < Frame->Order.size();)
		{
			std::size_t End = Index;
			while (End < Frame->Order.size() && Frame->Order[End].Kind == Frame->Order[Index].Kind)
			{
				++End;
			}
			std::snprintf(Line, sizeof(Line), " %c@%d..%d x%zu", KindLetters[std::min<std::size_t>(static_cast<std::size_t>(Frame->Order[Index].Kind), 9)],
				Frame->Order[Index].Entry, Frame->Order[End - 1].Entry, End - Index);
			Out += Line;
			Index = End;
		}
		Out += "\n";
		return Out;
	}

	std::string FSession::DebugCharacters() const
	{
		const FImpl& I = *Impl;
		const FFieldFrame* Frame = I.Field() != nullptr ? I.Frame() : nullptr;
		if (Frame == nullptr)
		{
			return "no field frame\n";
		}
		const FVram& Vram = I.Field()->Drawing().Vram();
		const FEventContext& Context = I.Field()->Runtime().Context();
		std::string Out;
		char Line[512];
		for (std::size_t Number = 0; Number < Frame->Characters.size(); ++Number)
		{
			const FFieldCharacterView& Character = Frame->Characters[Number];
			const uint32 Actor = Character.BlendKey >> 3;
			int Quads = 0, Opaque = 0, Texels = 0;
			uint32 Codes = 0;
			std::string First;
			for (const FFieldCharacterQuad& Quad : Frame->Quads)
			{
				if (Quad.Character != Number)
				{
					continue;
				}
				++Quads;
				Codes |= Quad.Quad.ColorCode;
				const FTexturePage Page = FTexturePage::FromPortAttribute(Quad.Quad.TexturePage);
				const FClutPosition Clut = FClutPosition::FromPortAttribute(Quad.Quad.Clut);
				const int Per = TexelsPerUnit(Page.Depth);
				for (int V = std::min(Quad.Quad.V0, Quad.Quad.V1); V < std::max(Quad.Quad.V0, Quad.Quad.V1); ++V)
				{
					for (int U = std::min(Quad.Quad.U0, Quad.Quad.U1); U < std::max(Quad.Quad.U0, Quad.Quad.U1); ++U)
					{
						const uint16 Unit = Vram.At(Page.X + U / Per, (Page.Y + V) & 1023);
						const int Index = Per == 4 ? (Unit >> ((U & 3) * 4)) & 15 : Per == 2 ? (Unit >> ((U & 1) * 8)) & 255 : -1;
						const uint16 Colour = Index < 0 ? Unit : Vram.At(Clut.X + Index, Clut.Y & 1023);
						++Texels;
						Opaque += Colour != 0 ? 1 : 0;
					}
				}
				if (First.empty())
				{
					char Text[160];
					std::snprintf(Text, sizeof(Text), "page %d,%d d%d clut %d,%d uv %d..%d,%d..%d colour %06x", Page.X, Page.Y, static_cast<int>(Page.Depth), Clut.X,
						Clut.Y, Quad.Quad.U0, Quad.Quad.U1, Quad.Quad.V0, Quad.Quad.V1, Quad.Quad.ColorCode & 0xFFFFFF);
					First = Text;
				}
			}
			uint32 Flags0 = 0, Flags1 = 0;
			if (const FEventActorState* State = Context.StateOf(static_cast<int32>(Actor)))
			{
				Flags0 = State->Flags0;
				Flags1 = State->Flags1;
			}
			std::snprintf(Line, sizeof(Line), "char %zu actor %u pass %u floor %d world (%d,%d,%d) clip %d quads %d codes %08x texels %d opaque %d flags0 %08x flags1 %08x | %s\n",
				Number, Actor, Character.BlendKey & 7, Character.bOnFloor, Character.World[0], Character.World[1], Character.World[2],
				static_cast<int>(Character.Clip), Quads, Codes, Texels, Opaque, Flags0, Flags1, First.c_str());
			Out += Line;
			// A shadow: where the painter's order puts it, and the scenery drawn after it over its centre (which hides it on the PS1).
			for (std::size_t QuadNumber = 0; Character.bOnFloor && QuadNumber < Frame->Quads.size(); ++QuadNumber)
			{
				if (Frame->Quads[QuadNumber].Character != Number)
				{
					continue;
				}
				std::size_t At = SIZE_MAX;
				for (std::size_t Entry = 0; Entry < Frame->Order.size(); ++Entry)
				{
					if (Frame->Order[Entry].Kind == EFieldDrawKind::Character && Frame->Order[Entry].Index == QuadNumber)
					{
						At = Entry;
					}
				}
				std::array<float, 3> Centre{};
				for (std::size_t Corner = 0; Corner < 4; ++Corner)
				{
					const std::array<float, 3> Corner3 = Frame->Quads[QuadNumber].Quad.ViewCorner(Corner);
					for (std::size_t Axis = 0; Axis < 3; ++Axis)
					{
						Centre[Axis] += Corner3[Axis] / 4.0f;
					}
				}
				const float Distance = static_cast<float>(std::max<uint16>(Frame->View.ProjectionDistance, 1));
				const float Sx = FieldScreenCenterX + Centre[0] * Distance / std::max(Centre[2], 1.0f);
				const float Sy = FieldScreenCenterY + Centre[1] * Distance / std::max(Centre[2], 1.0f);
				const auto Inside = [&](const FFieldPolygonView& View, int A, int B, int C)
				{
					const auto Side = [&](int P, int Q)
					{
						return (View.ScreenX[Q] - View.ScreenX[P]) * (Sy - View.ScreenY[P]) - (View.ScreenY[Q] - View.ScreenY[P]) * (Sx - View.ScreenX[P]);
					};
					// A triangle the GPU draws: not flat, no corner at the GTE's saturated limits.
					for (const int Corner : {A, B, C})
					{
						if (View.ScreenX[Corner] <= -1024 || View.ScreenX[Corner] >= 1023 || View.ScreenY[Corner] <= -1024 || View.ScreenY[Corner] >= 1023)
						{
							return false;
						}
					}
					const float Area = static_cast<float>((View.ScreenX[B] - View.ScreenX[A]) * (View.ScreenY[C] - View.ScreenY[A])
						- (View.ScreenY[B] - View.ScreenY[A]) * (View.ScreenX[C] - View.ScreenX[A]));
					if (std::abs(Area) < 1.0f)
					{
						return false;
					}
					const float D0 = Side(A, B), D1 = Side(B, C), D2 = Side(C, A);
					return (D0 >= 0 && D1 >= 0 && D2 >= 0) || (D0 <= 0 && D1 <= 0 && D2 <= 0);
				};
				int Before = 0, After = 0;
				const FFieldScene& Scene = I.Field()->Drawing().Scene();
				for (std::size_t Entry = 0; Entry < Frame->Order.size(); ++Entry)
				{
					const FFieldDrawItem& Item = Frame->Order[Entry];
					if (Item.Kind != EFieldDrawKind::Scenery || Item.Index >= Frame->Scenery.Polygons.size())
					{
						continue;
					}
					const FFieldPolygonView& View = Frame->Scenery.Polygons[Item.Index];
					if (!View.bDrawn)
					{
						continue;
					}
					const FFieldScenePolygon& Polygon = Scene.Polygons[Item.Index];
					const bool bQuad = Scene.PartOf(Scene.Objects[Polygon.Object]).Primitives[Polygon.Primitive].Traits().Corners == 4;
					if (Inside(View, 0, 1, 2) || (bQuad && Inside(View, 1, 3, 2)))
					{
						(Entry < At ? Before : After) += 1;
						if (Entry > At && After <= 4)
						{
							std::snprintf(Line, sizeof(Line), "    after: order %zu polygon %u object %u bucket %u corners (%d,%d) (%d,%d) (%d,%d) (%d,%d)\n", Entry, Item.Index,
								Polygon.Object, View.Bucket, View.ScreenX[0], View.ScreenY[0], View.ScreenX[1], View.ScreenY[1], View.ScreenX[2], View.ScreenY[2],
								View.ScreenX[3], View.ScreenY[3]);
							Out += Line;
						}
					}
				}
				std::snprintf(Line, sizeof(Line), "  shadow quad %zu at order %zu of %zu, screen (%.0f,%.0f), view z %.0f; scenery over its centre: before %d, after %d\n",
					QuadNumber, At, Frame->Order.size(), Sx, Sy, Centre[2], Before, After);
				Out += Line;
			}
		}
		return Out;
	}

	std::string FSession::DebugMap() const
	{
		const FImpl& I = *Impl;
		const FWorldMapProgram* Map = I.WorldMap();
		const FWorldMapFrame* Frame = I.MapFrame();
		if (Map == nullptr || Frame == nullptr)
		{
			return "no world map frame\n";
		}
		const FVram& Vram = Map->Drawing().Vram();
		const auto Overlaps = [](const FVramRect& Rect, int X, int Y, int Wide, int High) {
			return Rect.X < X + Wide && X < Rect.X + Rect.Width && Rect.Y < Y + High && Y < Rect.Y + Rect.Height;
		};
		std::string Out;
		char Line[256];
		// The scene's place and notice records (whole units), for finding a way into a place.
		const FWorldMapScene& Scene = Map->Runtime().Scene();
		for (std::size_t List = 0; List < Scene.TriggerLists.size(); ++List)
		{
			if (!Scene.TriggerLists[List])
			{
				continue;
			}
			for (const FWorldMapTrigger& Record : *Scene.TriggerLists[List])
			{
				std::snprintf(Line, sizeof(Line), "record list %zu: x %d z %d %dx%d map %d scene %d name %d kind %d\n", List, Record.X, Record.Z, Record.Width,
					Record.Height, Record.Map, Record.Scene, Record.Name, Record.Kind);
				Out += Line;
			}
		}
		for (const FVramRect& Rect : I.MapAnimated)
		{
			std::snprintf(Line, sizeof(Line), "animated rect %d,%d %dx%d\n", Rect.X, Rect.Y, Rect.Width, Rect.Height);
			Out += Line;
		}
		// The textured polygons by layer and texture view: their page, CLUT, whether the page has pack pictures now and as
		// cached since the scene began, whether animations write into its texels or its CLUT's row.
		std::map<std::pair<int, uint32>, int> Views;
		for (const FWorldMapPolygon& Polygon : Frame->Polygons)
		{
			if (!Polygon.bTextured)
			{
				continue;
			}
			const FTexturePage Page = Polygon.bPortRows ? FTexturePage::FromPortAttribute(Polygon.TexturePage) : FTexturePage::FromAttribute(Polygon.TexturePage);
			const FClutPosition Clut = Polygon.bPortRows ? FClutPosition::FromPortAttribute(Polygon.Clut) : FClutPosition::FromAttribute(Polygon.Clut);
			++Views[{static_cast<int>(Polygon.Layer), PackTextureView(Page, Clut)}];
		}
		for (const auto& [Key, Count] : Views)
		{
			const uint32 View = Key.second;
			const FTextureRegion Whole = FImpl::WholePage(View);
			bool bNow = false;
			for (const FBeetleTexturePart& Part : BeetleTextureParts(Vram, Whole))
			{
				bNow = bNow || I.InPack(PackKey(Part.Upload, Part.Palette)) != nullptr || I.InPack(PackKey(Part.Upload, Part.ReducedPalette)) != nullptr;
			}
			const FTexturePage Page = TextureViewPage(View);
			const FClutPosition Clut = TextureViewClut(View);
			const int Units = 64 * (1 << static_cast<int>(Page.Depth));
			bool bTexelsAnimated = false, bClutAnimated = false;
			for (const FVramRect& Rect : I.MapAnimated)
			{
				bTexelsAnimated = bTexelsAnimated || Overlaps(Rect, Page.X, Page.Y, Units, 256);
				bClutAnimated = bClutAnimated || Overlaps(Rect, Clut.X, Clut.Y, Page.Depth == ETextureDepth::Indexed4 ? 16 : 256, 1);
			}
			std::snprintf(Line, sizeof(Line), "layer %d page %d,%d depth %d clut %d,%d: %d polygons, pictures now %d (or through an agreeing palette) %d, texels animated %d, clut animated %d\n",
				Key.first, Page.X, Page.Y, static_cast<int>(Page.Depth), Clut.X, Clut.Y, Count, bNow, static_cast<int>(const_cast<FImpl&>(I).PageState(Vram, View) != 0),
				bTexelsAnimated, bClutAnimated);
			Out += Line;
			if (std::getenv("XENO_MAP_PARTS") != nullptr && Count >= 100)
			{
				// The uploads under the page: where in it, their names, which palette's picture the pack has.
				for (const FBeetleTexturePart& Part : BeetleTextureParts(Vram, Whole))
				{
					// The indices the part's texels use, at or past 240 (the palettes' animated tail).
					std::string High;
					const int Per = TexelsPerUnit(Page.Depth);
					std::array<bool, 256> Used{};
					for (int V = Part.V; V < Part.V + Part.Height; ++V)
					{
						for (int U = Part.U; U < Part.U + Part.Width; ++U)
						{
							const uint16 Word = Vram.TexelAt(Page.X + U / Per, Page.Y + V);
							const int Index = Per == 2 ? (Word >> ((U & 1) * 8) & 255) : Per == 4 ? (Word >> ((U & 3) * 4) & 15) : 0;
							Used[static_cast<std::size_t>(Index)] = true;
						}
					}
					for (int Index = 240; Index < 256; ++Index)
					{
						High += Used[static_cast<std::size_t>(Index)] ? std::to_string(Index) + " " : "";
					}
					std::snprintf(Line, sizeof(Line), "    part u %d v %d %dx%d %08x-%08x %s / reduced %08x %s; uses %s\n", Part.U, Part.V, Part.Width, Part.Height,
						Part.Upload, Part.Palette, I.InPack(PackKey(Part.Upload, Part.Palette)) ? "IN" : "-", Part.ReducedPalette,
						I.InPack(PackKey(Part.Upload, Part.ReducedPalette)) ? "IN" : "-", High.c_str());
					Out += Line;
				}
			}
		}
		return Out;
	}

	const uint16_t* FSession::Vram() const
	{
		const FVram* Vram = Impl->SceneVram();
		return Vram != nullptr ? Vram->AllUnits().data() : nullptr;
	}

	int FSession::VramRows() const
	{
		return FVram::Rows;
	}

	void FSession::BuildWorld(std::vector<FSurface>& Out)
	{
		FImpl& I = *Impl;
		I.bCountLayer = false;
		I.PaletteHeldLookups = 0;
		// For checks (Unhandled): the triangles of the scene that blend, however BuildWorld returns.
		struct FBlendedCount
		{
			const std::vector<FSurface>& Out;
			int& Blended;
			~FBlendedCount()
			{
				Blended = 0;
				for (const FSurface& Surface : Out)
				{
					Blended += Surface.Blend != EBlend::Opaque ? static_cast<int>(Surface.Mesh.Vertices() / 3) : 0;
				}
			}
		} BlendedCount{Out, I.WorldBlended};
		FCollector Into(Out, false);
		// XENO_GROUND_DUMP (FGroundDump): the lines noted so far (the unstable ones left out) and their pages, once the pages
		// are all loaded, at most every 120 frames; a line to stderr at each write.
		const auto WriteGroundDump = [&I, this]()
		{
			if (I.GroundDump.Folder.empty() || I.GroundDump.Lines.empty() || I.FramesAfter - I.GroundDump.WrittenAt < 120
				|| !std::all_of(I.GroundDump.Pages.begin(), I.GroundDump.Pages.end(), [&I](const std::string& Key) { return I.IsReady(Key); }))
			{
				return;
			}
			I.GroundDump.WrittenAt = I.FramesAfter;
			const std::filesystem::path Folder = I.GroundDump.Sub.empty() ? std::filesystem::path(I.GroundDump.Folder)
																		   : std::filesystem::path(I.GroundDump.Folder) / I.GroundDump.Sub;
			std::error_code Made;
			std::filesystem::create_directories(Folder, Made);
			if (std::FILE* File = std::fopen((Folder / "ground.jsonl").string().c_str(), "wb"))
			{
				for (const auto& [Polygon, Line] : I.GroundDump.Lines)
				{
					if (!I.GroundDump.Unstable.contains(Polygon))
					{
						std::fprintf(File, "%s\n", Line.c_str());
					}
				}
				std::fclose(File);
			}
			for (const std::string& Key : I.GroundDump.Pages)
			{
				// A page is written once (its key names its pictures' state): building and writing them all at every
				// dump held the game for seconds on a slow disc.
				std::string Name = Key;
				std::replace(Name.begin(), Name.end(), ':', '_');
				if (!I.GroundDump.PagesWritten.insert((Folder / Name).string()).second)
				{
					continue;
				}
				int Side = 0;
				const std::vector<uint8_t> Rgba = BuildPage(PageJob(Key), I.Reader, Side);
				if (std::FILE* File = std::fopen((Folder / (Name + "_" + std::to_string(Side) + ".rgba")).string().c_str(), "wb"))
				{
					std::fwrite(Rgba.data(), 1, Rgba.size(), File);
					std::fclose(File);
				}
			}
			++I.GroundDump.Writes;
			std::fprintf(stderr, "ground dump: %s write %d: %zu polygons, %zu unstable, %zu pages\n", I.GroundDump.Sub.c_str(), I.GroundDump.Writes,
				I.GroundDump.Lines.size(), I.GroundDump.Unstable.size(), I.GroundDump.Pages.size());
			std::fflush(stderr);
		};
		I.HdUpload = I.HdRect = I.HdSplit = I.FromVram = 0;
		I.HdBeyond = I.SpriteBeyond = I.KindsPlainDrawn = I.BattleGlyphs = I.KindsRimDrawn = I.KindsRimTexels = I.KindsRimScenery = 0;
		I.SpritePieces = I.SpriteHd = I.SpritePartial = I.SpriteVram = I.SpriteNoUpload = I.SpriteAllInPack = I.SpriteSplitGaps = I.WholeFramesDrawn = 0;
		I.SpriteWaiting = 0;
		I.SpritePadded = 0;
		I.SceneryHd = I.SceneryVram = I.SceneryHdMixed = I.SceneryLaid = I.SceneryUnjoined = I.SceneryShadowOnly = 0;
		I.GroundDrawn = 0;
		I.GroundCutOut = 0;
		I.WorldCharts.Drawn = I.WorldCharts.Dynamic = I.WorldCharts.Failed = I.WorldCharts.Waiting = I.WorldCharts.Smooth = I.WorldCharts.Borrowed = 0;
		I.Waiting = 0;
		I.FrameHits.clear();
		I.PageStates.clear();
		if (const FBattleShowFrame* Battle = I.BattleFrame())
		{
			// The links the GPU draws before the first layer (the fade or the HUD), each at its place in the order.
			I.FollowScene();
			I.BeginBattleDrawing(*Battle, false);
			const std::size_t Layer = FImpl::FirstLayer(*Battle);
			for (std::size_t Index = 0; Index < Layer; ++Index)
			{
				I.AddBattleLink(Into, *Battle, *Battle->Vram, Battle->Order[Index]);
			}
			I.EndBattleDrawing();
			I.AskBattlePages(*Battle->Vram);
			if (I.GroundDump.FieldScene != -1)
			{
				// The lines noted so far are a field map's: a battle's dump starts empty.
				I.GroundDump.FieldScene = -1;
				I.GroundDump.Clear();
				I.GroundDump.Sub.clear();
			}
			WriteGroundDump();
			return;
		}
		if (const FWorldMapProgram* Map = I.WorldMap())
		{
			// The map's latest frame: its own, under a fade of its latest frame, or standing still under the menu
			// (WorldMapView.cpp, Capture / CaptureStill); nothing during the fade of the screen before it (that picture is the 2D layer's).
			const FWorldMapFrame* Latest = Map->LatestFrame();
			if (Latest != nullptr && (I.RunningMenu() != nullptr || Map->ScreenFade().Picture != FWorldMapScreenFade::EPicture::ScreenBefore))
			{
				I.FollowScene();
				if (!I.WorldCharts.Root.empty())
				{
					I.FollowWorldCharts(*Map, *Latest);
				}
				I.AddMapScene(Into, Map->Drawing().Vram(), *Latest);
				// Only the world map's own frame: the arena draws by the same path, and the terrain may be gone by then.
				I.WorldCharts.Terrain = nullptr;
			}
			if (!I.WorldDump.Folder.empty() && Latest != nullptr)
			{
				I.DumpWorldGround(*this, *Map);
			}
			return;
		}
		if (const FBattlingGameProgram* Arena = I.Battling())
		{
			// The arena's scene (BattlingView.cpp, Capture): the latest frame's, or a paused frame's picture; the menus' and
			// the versus screen's frames have none (their 2D layer over the clear colour).
			if (const FBattlingFrame* Shown = I.ArenaSceneFrame(); Shown != nullptr && !Shown->Scene.Polygons.empty())
			{
				I.FollowScene();
				I.AddMapScene(Into, Arena->Vram(), Shown->Scene, static_cast<float>(FImpl::BattlingScreen.Height), FImpl::ArenaColumnScale(*Shown));
			}
			return;
		}
		const FFieldProgram* Field = I.Field();
		const FFieldFrame* Frame = I.Frame();
		if (Frame == nullptr || !Frame->bSceneDrawn)
		{
			return;
		}
		// A movie full screen is drawn instead of the scene (FieldScreenFrame.cpp); the gear shop's menu draws no picture under it (MenuView.cpp).
		const EScreenKind ShownNow = I.ScreenNow();
		const FMenuProgram* Menu = I.RunningMenu();
		if (ShownNow == EScreenKind::FieldMovie || (ShownNow == EScreenKind::Menu && Menu != nullptr && Menu->GearModel() != nullptr))
		{
			return;
		}
		const FFieldScene& Scene = Field->Drawing().Scene();
		const FVram& Vram = Field->Drawing().Vram();
		const FFieldSceneFrame& Scenery = Frame->Scenery;
		if (Scenery.Polygons.size() != Scene.Polygons.size() || Scenery.Objects.size() != Scene.Objects.size())
		{
			return; // a frame of the map before (a map change): the scene is the new map's
		}
		I.FollowScene();
		if (Frame->Backdrop.bShown)
		{
			I.AddFieldBackdrop(Into, Vram, *Frame);
		}

		// The vertices MIMe animations moved this tick, by object.
		std::vector<const FFieldMovedModel*> Moved(Scene.Objects.size(), nullptr);
		for (const FFieldMovedModel& Model : Frame->MovedModels)
		{
			if (Model.Object < Moved.size())
			{
				Moved[Model.Object] = &Model;
			}
		}
		// The models whose texture coordinates the scripts scroll (ScrollModelUV: most doors and gates open so, their picture
		// sliding out of its frame): every corner samples ((u + U) mod 256, (v + V) mod 256), as Weltall's renderer draws them
		// (FieldFrameGeometry.cpp, AddFieldChangedModels). XENO_WITHOUT_SCROLL=1 (for comparisons): as before 25.12.2026.
		std::vector<FMdlUv> Scrolls(Scene.Objects.size(), FMdlUv{0, 0});
		static const bool bWithoutScroll = std::getenv("XENO_WITHOUT_SCROLL") != nullptr;
		for (const FFieldScrolledModel& Model : Frame->ScrolledModels)
		{
			if (Model.Object < Scrolls.size() && !bWithoutScroll)
			{
				Scrolls[Model.Object] = FMdlUv{Model.U, Model.V};
			}
		}
		const auto ScrolledUv = [&Scrolls](uint32 Object, const FMdlUv& Own) {
			return FMdlUv{static_cast<uint8>(Own.U + Scrolls[Object].U), static_cast<uint8>(Own.V + Scrolls[Object].V)};
		};

		// For a frame report: each polygon's place in the GPU's order, and the polygons left undrawn by why.
		std::vector<int> OrderOf;
		std::array<float, 4> Depths{};
		if (I.Report != nullptr)
		{
			OrderOf.assign(Scene.Polygons.size(), -1);
			for (std::size_t Place = 0; Place < Scenery.DrawOrder.size(); ++Place)
			{
				if (Scenery.DrawOrder[Place] < OrderOf.size())
				{
					OrderOf[Scenery.DrawOrder[Place]] = static_cast<int>(Place);
				}
			}
			std::map<int, int> Undrawn;
			for (const FFieldPolygonView& View : Scenery.Polygons)
			{
				Undrawn[View.bDrawn ? -1 : View.Dropped] += 1;
			}
			I.Dump("field scene: %zu polygons, %zu objects, %zu in the GPU's order; drawn %d; undrawn by drop bits (1 model hidden or off screen, 4 off "
				"screen, 8 back face, 16 zero depth, 32 beyond the far bucket):", Scene.Polygons.size(), Scene.Objects.size(), Scenery.DrawOrder.size(),
				Undrawn.count(-1) != 0 ? Undrawn[-1] : 0);
			for (const auto& [Bits, Polygons] : Undrawn)
			{
				if (Bits >= 0)
				{
					I.Dump(" %d: %d", Bits, Polygons);
				}
			}
			I.Dump("\nThe PS1 draws the scene in the order above (far bucket first) without a depth buffer; the port draws the polygons drawn here "
				"two-sided through a depth buffer (z: view units, larger is farther).\n");
		}
		// Each drawn polygon's corners in view space (x right, y down, z forward, the eye at the origin).
		const auto PlaceCorners = [&](std::size_t Number, std::array<std::array<float, 3>, 4>& Out) -> uint32
		{
			const FFieldScenePolygon& Polygon = Scene.Polygons[Number];
			const FMdlPart& Part = Scene.PartOf(Scene.Objects[Polygon.Object]);
			const FMdlPrimitive& Primitive = Part.Primitives[Polygon.Primitive];
			const FAffine& Exact = Scenery.Objects[Polygon.Object].Exact;
			const FFieldMovedModel* MovedHere = Moved[Polygon.Object];
			const uint32 Count = Primitive.Traits().Corners;
			for (std::size_t Corner = 0; Corner < Count; ++Corner)
			{
				const uint16 Vertex = Primitive.Vertices[Corner];
				// A join (FieldSceneJoins.h) holds only while both models stand as the map's data places them (Weltall's renderer,
				// FieldFrameGeometry.cpp FJoinsHeld): once a script moves either, the corner is its own model's again (two
				// moving motorbikes of one map otherwise draw a polygon stretched from one to the other).
				const FFieldSceneJoin* Join = Scene.JoinOf(Polygon.Object, Vertex);
				const bool bJoinHolds = Join != nullptr && Scenery.Objects[Polygon.Object].bAsBuilt && Scenery.Objects[Join->Anchor].bAsBuilt;
				if (Join != nullptr && !bJoinHolds)
				{
					++I.SceneryUnjoined;
					if (I.Report != nullptr)
					{
						I.Dump("unjoined: polygon %zu object %u vertex %u: its join to object %u does not hold (as built: %d, %d)\n", Number,
							static_cast<unsigned>(Polygon.Object), static_cast<unsigned>(Vertex), static_cast<unsigned>(Join->Anchor),
							Scenery.Objects[Polygon.Object].bAsBuilt ? 1 : 0, Scenery.Objects[Join->Anchor].bAsBuilt ? 1 : 0);
					}
				}
				if (bJoinHolds)
				{
					Out[Corner] = Apply(Scenery.Objects[Join->Anchor].Exact, Join->Point[0], Join->Point[1], Join->Point[2]);
				}
				else
				{
					const FGteVector& Local = MovedHere != nullptr && Vertex < MovedHere->Count ? Frame->Vertices[MovedHere->First + Vertex]
						: Part.Vertices[Vertex];
					Out[Corner] = Apply(Exact, Local[0], Local[1], Local[2]);
				}
			}
			return Count;
		};
		std::vector<std::array<std::array<float, 3>, 4>> Placed(Scene.Polygons.size());
		std::vector<uint32> PlacedCount(Scene.Polygons.size(), 0);
		for (std::size_t Number = 0; Number < Scene.Polygons.size(); ++Number)
		{
			if (Scenery.Polygons[Number].bDrawn)
			{
				PlacedCount[Number] = PlaceCorners(Number, Placed[Number]);
			}
		}
		// The PS1 draws the scene in its order without a depth buffer: a polygon lying on one it drew before (a picture on a
		// wall, a rug on a floor, a sign on a door) covers it wholly. Through the depth buffer two such polygons fight (they
		// meet along a jagged line where their planes cross). So each drawn polygon that lies on an earlier one in the
		// frame's order is moved nearer the eye along its lines of sight (scaled toward the eye: the same pixels on the
		// screen), just past that one's plane (FieldLaying): the depth buffer then gives the PS1's order.
		std::vector<float> LaidScale(Scene.Polygons.size(), 1.0f);
		if (std::getenv("XENO_WITHOUT_LAYING") == nullptr)
		{
			LayScenery(Scenery.DrawOrder, Placed, PlacedCount, LaidScale);
		}
		// The ground drawn whole (XENO_GROUND) and lit (08.12.2026): with each polygon's own face normal the light steps at
		// every polygon edge of a floor that is not flat - thin lines across a chart whose picture runs on unbroken. Each
		// corner of a chart's polygon takes the mean of the faces meeting at its place (the drawn polygons sharing the
		// place in view space) that lie within SmoothCrease of its own face, sides aligned; a crease (a wall on a floor)
		// stays sharp.
		std::unordered_map<uint64, std::vector<std::array<float, 3>>> FacesAt;
		const auto PlaceKey = [](const std::array<float, 3>& At) {
			const auto Step = [](float Value) { return static_cast<uint64>(static_cast<int64>(std::llround(Value * 64.0f)) & 0x1FFFFF); };
			return Step(At[0]) | Step(At[1]) << 21 | Step(At[2]) << 42;
		};
		const auto PlacedNormal = [&Placed](std::size_t Number) {
			FCorner A, B, C;
			A.Pos = ToGodot(Placed[Number][0]);
			B.Pos = ToGodot(Placed[Number][1]);
			C.Pos = ToGodot(Placed[Number][2]);
			return FaceNormal(A, B, C);
		};
		// Each corner's normal: the mean of the faces at its place within SmoothCrease of the polygon's own.
		const auto SmoothedNormals = [&](std::size_t Number, std::size_t Count) {
			std::array<std::array<float, 3>, 4> Smooth{};
			const std::array<float, 3> Own = PlacedNormal(Number);
			for (std::size_t Corner = 0; Corner < Count; ++Corner)
			{
				std::array<float, 3> Sum{};
				const auto Found = FacesAt.find(PlaceKey(Placed[Number][Corner]));
				for (const std::array<float, 3>& Face : Found != FacesAt.end() ? Found->second : std::vector<std::array<float, 3>>{Own})
				{
					const float Along = Face[0] * Own[0] + Face[1] * Own[1] + Face[2] * Own[2];
					if (std::abs(Along) >= SmoothCrease)
					{
						const float Side = Along < 0.0f ? -1.0f : 1.0f;
						for (std::size_t Axis = 0; Axis < 3; ++Axis)
						{
							Sum[Axis] += Side * Face[Axis];
						}
					}
				}
				const float Length = std::sqrt(Sum[0] * Sum[0] + Sum[1] * Sum[1] + Sum[2] * Sum[2]);
				Smooth[Corner] = Length > 1e-6f ? std::array<float, 3>{Sum[0] / Length, Sum[1] / Length, Sum[2] / Length} : Own;
			}
			return Smooth;
		};
		if (!I.Grounds.Parts.empty())
		{
			for (std::size_t Number = 0; Number < Scene.Polygons.size(); ++Number)
			{
				if (PlacedCount[Number] >= 3)
				{
					const std::array<float, 3> Normal = PlacedNormal(Number);
					for (uint32 Corner = 0; Corner < PlacedCount[Number]; ++Corner)
					{
						FacesAt[PlaceKey(Placed[Number][Corner])].push_back(Normal);
					}
				}
			}
		}
		std::map<std::array<int, 4>, std::array<float, 2>> ScreenCorners;
		for (std::size_t Number = 0; Number < Scene.Polygons.size(); ++Number)
		{
			const FFieldPolygonView& View = Scenery.Polygons[Number];
			if (!View.bDrawn)
			{
				continue;
			}
			const FFieldScenePolygon& Polygon = Scene.Polygons[Number];
			const FFieldSceneObject& Object = Scene.Objects[Polygon.Object];
			const FMdlPart& Part = Scene.PartOf(Object);
			const FMdlPrimitive& Primitive = Part.Primitives[Polygon.Primitive];
			const FMdlPrimitiveTraits& Traits = Primitive.Traits();

			FLook Look;
			const bool bSemi = (Polygon.Packet.Code & 2) != 0;
			const bool bRaw = (Polygon.Packet.Code & 1) != 0 && !View.bFogged;
			Look.Flags = (bRaw ? FlagRaw : 0.0f) + (bSemi ? FlagSemi : 0.0f);
			EBlend Blend = EBlend::Opaque;
			if (Traits.bTextured)
			{
				SetPage(Look, Polygon.Page, Polygon.Clut);
				Blend = bSemi ? BlendOf(Polygon.Page.Blend) : EBlend::Opaque;
			}
			else if (bSemi)
			{
				Blend = BlendOf(View.UntexturedBlend);
			}

			std::array<FCorner, 4> Corners{};
			const float Laid = LaidScale[Number];
			I.SceneryLaid += Laid < 1.0f ? 1 : 0;
			for (std::size_t Corner = 0; Corner < Traits.Corners; ++Corner)
			{
				const std::array<float, 3>& At = Placed[Number][Corner];
				Corners[Corner].Pos = ToGodot({At[0] * Laid, At[1] * Laid, At[2] * Laid});
				Corners[Corner].Color = ColorOf(View.Colors[Traits.bGouraud ? Corner : 0]);
				const FMdlUv Uv = ScrolledUv(Polygon.Object, Primitive.Uvs[Corner]);
				Corners[Corner].U = Uv.U;
				Corners[Corner].V = Uv.V;
				Depths[Corner] = At[2];
			}
			if (I.Report != nullptr)
			{
				I.Report->Who = "scenery object " + std::to_string(Polygon.Object);
			}
			// The ground drawn whole (XENO_GROUND, FGrounds; the field's 07.12.2026): an opaque textured polygon of a chart is
			// drawn from the chart's picture at its corners' places in the part's own space (as built: a MIMe's moved
			// vertices keep their texels), while its page is in the state the chart was built from.
			// (A scrolled model's texels are not the chart's: drawn from its page.)
			bool bFromChart = false;
			const bool bScrolled = Scrolls[Polygon.Object].U != 0 || Scrolls[Polygon.Object].V != 0;
			if (!bScrolled && Traits.bTextured && !bSemi && !I.Grounds.Parts.empty() && I.Options.bHd && !I.Pack.empty())
			{
				const auto* Ground = I.FindGroundOf(I.FieldShape(Part), FImpl::FieldGroundSlot, 0, static_cast<int>(Polygon.Primitive), Vram, Polygon.Page, Polygon.Clut);
				if (Ground != nullptr)
				{
					std::array<std::array<float, 2>, 4> Texels{};
					for (std::size_t Corner = 0; Corner < Traits.Corners; ++Corner)
					{
						Texels[Corner] = {static_cast<float>(Primitive.Uvs[Corner].U), static_cast<float>(Primitive.Uvs[Corner].V)};
					}
					if (I.TexelsCutOut(Vram, Polygon.Page, Polygon.Clut, Texels, static_cast<int>(Traits.Corners)))
					{
						++I.GroundCutOut;
						Ground = nullptr;
					}
				}
				if (Ground != nullptr && I.IsReady(Ground->Picture))
				{
					for (std::size_t Corner = 0; Corner < Traits.Corners; ++Corner)
					{
						const FGteVector& AsBuilt = Part.Vertices[Primitive.Vertices[Corner]];
						Corners[Corner].U = (static_cast<float>(AsBuilt[static_cast<std::size_t>(Ground->AxisU)]) - Ground->X0) * Ground->Density / Ground->Width;
						Corners[Corner].V = (static_cast<float>(AsBuilt[static_cast<std::size_t>(Ground->AxisV)]) - Ground->Z0) * Ground->Density / Ground->Height;
					}
					FLook OnCanvas = Look;
					OnCanvas.Clamp = {0.0f, 0.0f, 1.0f, 1.0f};
					static const bool bFacets = std::getenv("XENO_GROUND_FACETS") != nullptr;
					const std::array<std::array<float, 3>, 4> Smooth = SmoothedNormals(Number, Traits.Corners);
					PushPrimitive(Into.Get(EBlend::Opaque, Ground->Picture), Corners, static_cast<int>(Traits.Corners), OnCanvas, nullptr, bFacets ? nullptr : &Smooth);
					++I.SceneryHd;
					++I.GroundDrawn;
					bFromChart = true;
					if (I.Report != nullptr)
					{
						I.DumpPath = "chart " + Ground->Picture;
					}
				}
			}
			if (!bFromChart && Traits.bTextured && !bSemi && !Frame->ScreenInVram.empty())
			{
				std::array<FCorner, 4> OnScreen = Corners;
				uint8 Brightness = 128;
				if (const std::string Shown = I.ScreenPictureOf(*Frame, Polygon.Page, OnScreen, Traits.Corners, Brightness); !Shown.empty())
				{
					// The game cuts the picture into halves whose texels miss one at the cut (159 beside 160): a corner two
					// polygons share takes the first one's place, so the window's finer picture shows no break there.
					for (std::size_t Corner = 0; Corner < Traits.Corners; ++Corner)
					{
						const FGteVector& At = Part.Vertices[Primitive.Vertices[Corner]];
						const auto [Shared, bNew] = ScreenCorners.try_emplace({static_cast<int>(Polygon.Object), At[0], At[1], At[2]}, std::array<float, 2>{OnScreen[Corner].U, OnScreen[Corner].V});
						if (!bNew && std::abs(Shared->second[0] - OnScreen[Corner].U) * MenuScreenSize.Width < 2.0f && std::abs(Shared->second[1] - OnScreen[Corner].V) * MenuScreenSize.Height < 2.0f)
						{
							OnScreen[Corner].U = Shared->second[0];
							OnScreen[Corner].V = Shared->second[1];
						}
					}
					FLook OnPicture = Look;
					OnPicture.Clamp = {0.0f, 0.0f, 1.0f, 1.0f};
					if (Brightness != 128)
					{
						OnPicture.Flags = 0.0f;
						for (std::size_t Corner = 0; Corner < Traits.Corners; ++Corner)
						{
							for (std::size_t Channel = 0; Channel < 3; ++Channel)
							{
								const int Own = bRaw ? 128 : OnScreen[Corner].Color[Channel];
								OnScreen[Corner].Color[Channel] = static_cast<uint8_t>(std::min(255, Own * Brightness / 128));
							}
						}
					}
					PushPrimitive(Into.Get(EBlend::Opaque, Shown), OnScreen, static_cast<int>(Traits.Corners), OnPicture);
					++I.SceneryHd;
					bFromChart = true;
					if (I.Report != nullptr)
					{
						I.DumpPath = "the window's picture " + Shown;
						for (std::size_t Corner = 0; Corner < Traits.Corners; ++Corner)
						{
							I.DumpPath += " (" + std::to_string(OnScreen[Corner].U) + "," + std::to_string(OnScreen[Corner].V) + ")";
						}
					}
				}
			}
			if (!bFromChart)
			{
				// A polygon of a part that has ground charts but drawn from its page (a cut-out, a polygon left out of the
				// charts): its corners' normals smoothed as the charts' are, so no step of light shows along its edges.
				static const bool bFacets = std::getenv("XENO_GROUND_FACETS") != nullptr;
				const bool bSmooth = !bFacets && Traits.bTextured && !I.Grounds.Parts.empty() && PlacedCount[Number] >= 3
					&& I.Grounds.Parts.contains(std::make_tuple(I.FieldShape(Part), FImpl::FieldGroundSlot, 0));
				const std::array<std::array<float, 3>, 4> Smooth = bSmooth ? SmoothedNormals(Number, Traits.Corners) : std::array<std::array<float, 3>, 4>{};
				I.PushScenery(Into, Vram, Corners, Traits.Corners, Look, Traits.bTextured, Polygon.Page, Polygon.Clut, Blend, bSmooth ? &Smooth : nullptr);
			}
			if (I.Report != nullptr)
			{
				// A frame report's line per polygon: where the PS1 draws it (its place in the GPU's order, its ordering-table
				// bucket), its depth in view units at each corner, the drops the original's rules would make, its packet, its
				// texels, the path they took (the "object" line before it has its uploads).
				I.Dump("polygon %zu object %u primitive %u order %d of %zu bucket %u drop %u code %02x corners %u textured %d gouraud %d fogged %d blend %d",
					Number, static_cast<unsigned>(Polygon.Object), static_cast<unsigned>(Polygon.Primitive), OrderOf[Number], Scenery.DrawOrder.size(),
					static_cast<unsigned>(View.Bucket), static_cast<unsigned>(View.Dropped), static_cast<unsigned>(Polygon.Packet.Code),
					static_cast<unsigned>(Traits.Corners), Traits.bTextured ? 1 : 0, Traits.bGouraud ? 1 : 0, View.bFogged ? 1 : 0, static_cast<int>(Blend));
				if (Laid < 1.0f)
				{
					// Laid on a polygon drawn before it: its corners at this share of their distance from the eye.
					I.Dump(" laid %.5f", Laid);
				}
				if (Traits.bTextured)
				{
					I.Dump(" page %d,%d depth %d pageblend %d clut %d,%d", Polygon.Page.X, Polygon.Page.Y, static_cast<int>(Polygon.Page.Depth),
						static_cast<int>(Polygon.Page.Blend), Polygon.Clut.X, Polygon.Clut.Y);
				}
				I.Dump(" z");
				for (std::size_t Corner = 0; Corner < Traits.Corners; ++Corner)
				{
					I.Dump(" %.0f", Depths[Corner]);
				}
				I.Dump(" screen");
				for (std::size_t Corner = 0; Corner < Traits.Corners; ++Corner)
				{
					I.Dump(" (%d,%d uv %d,%d)", View.ScreenX[Corner], View.ScreenY[Corner], ScrolledUv(Polygon.Object, Primitive.Uvs[Corner]).U, ScrolledUv(Polygon.Object, Primitive.Uvs[Corner]).V);
				}
				I.Dump("%s -> %s\n", bScrolled ? " scrolled" : "", I.DumpPath.c_str());
			}
		}

		// XENO_GROUND_DUMP on the field (07.12.2026): every textured opaque polygon of the map's scene, drawn this frame or
		// not, noted each frame (a page whose pictures change marks its polygons unstable), into <folder>/map<N>.
		if (!I.GroundDump.Folder.empty() && !I.Tour.bOn)
		{
			if (I.GroundDump.FieldScene != I.SceneGeneration)
			{
				I.GroundDump.FieldScene = I.SceneGeneration;
				I.GroundDump.Clear();
				I.GroundDump.FieldMap = static_cast<int>(Field->Runtime().Context().RunningMap);
				I.GroundDump.Sub = "map" + std::to_string(I.GroundDump.FieldMap);
			}
			// XENO_GROUND_WHY=1 (for checks): every 300 frames, why the scene's polygons are or are not noted for the dump.
			static const bool bWhy = std::getenv("XENO_GROUND_WHY") != nullptr;
			std::array<int, 6> Why{};
			for (const FFieldScenePolygon& Polygon : Scene.Polygons)
			{
				const FMdlPart& Part = Scene.PartOf(Scene.Objects[Polygon.Object]);
				const FMdlPrimitive& Primitive = Part.Primitives[Polygon.Primitive];
				const FMdlPrimitiveTraits& Traits = Primitive.Traits();
				if (!Traits.bTextured || (Polygon.Packet.Code & 2) != 0)
				{
					++Why[Traits.bTextured ? 1 : 0];
					continue;
				}
				std::array<std::array<float, 2>, 4> Texels{};
				for (std::size_t Corner = 0; Corner < Traits.Corners; ++Corner)
				{
					Texels[Corner] = {static_cast<float>(Primitive.Uvs[Corner].U), static_cast<float>(Primitive.Uvs[Corner].V)};
				}
				if (bWhy)
				{
					const uint32 View = PackTextureView(Polygon.Page, Polygon.Clut);
					if (I.Pack.empty() || Polygon.Page.Y >= FVram::Height || I.PageState(Vram, View) == 0)
					{
						++Why[2];
					}
					else if (I.TexelsCutOut(Vram, Polygon.Page, Polygon.Clut, Texels, static_cast<int>(Traits.Corners)))
					{
						++Why[3];
					}
					else
					{
						++Why[4];
					}
				}
				I.NoteGround(Vram, Part, Primitive, I.FieldShape(Part), FImpl::FieldGroundSlot, 0, static_cast<int>(Polygon.Primitive), static_cast<int>(Traits.Corners), Texels,
					Polygon.Page, Polygon.Clut);
			}
			if (bWhy && I.FramesAfter % 300 == 0)
			{
				const int Ready = static_cast<int>(std::count_if(I.GroundDump.Pages.begin(), I.GroundDump.Pages.end(), [&I](const std::string& Key) { return I.IsReady(Key); }));
				std::fprintf(stderr, "ground why: map %d: polygons %zu untextured %d semi-transparent %d no pictures %d cut-out %d noted %d; lines %zu unstable %zu pages %zu ready %d writes %d\n",
					I.GroundDump.FieldMap, Scene.Polygons.size(), Why[0], Why[1], Why[2], Why[3], Why[4], I.GroundDump.Lines.size(), I.GroundDump.Unstable.size(),
					I.GroundDump.Pages.size(), Ready, I.GroundDump.Writes);
				std::fflush(stderr);
			}
			WriteGroundDump();
		}

		// Shadow casters (the port's, not the PS1's): the scene's opaque polygons the original leaves undrawn this frame
		// because the camera does not see them (off screen, a back face, at or behind the eye, past the far bucket) still
		// stand where the sun sees them. Left out, a building's walls and roof cast their shadow or not as the camera turns.
		// They go with FlagShadowOnly (main.gd keeps them in the sun's shadow pass only), at their place as built (never
		// laid: LayScenery takes the drawn polygons alone), and a polygon of a model undrawn as a whole (drop bit 1) with
		// FlagShadowModel too. Not in a frame report (its text lists what the PS1 draws). XENO_NO_SHADOW_CASTERS=1: none.
		static const bool bNoShadowCasters = std::getenv("XENO_NO_SHADOW_CASTERS") != nullptr;
		if (!bNoShadowCasters && I.Report == nullptr)
		{
			for (std::size_t Number = 0; Number < Scene.Polygons.size(); ++Number)
			{
				const FFieldPolygonView& View = Scenery.Polygons[Number];
				if (View.bDrawn)
				{
					continue;
				}
				const FFieldScenePolygon& Polygon = Scene.Polygons[Number];
				if ((Polygon.Packet.Code & 2) != 0)
				{
					continue; // semi-transparent: Godot casts no shadow from a blending surface
				}
				const FMdlPart& Part = Scene.PartOf(Scene.Objects[Polygon.Object]);
				const FMdlPrimitive& Primitive = Part.Primitives[Polygon.Primitive];
				const FMdlPrimitiveTraits& Traits = Primitive.Traits();
				std::array<std::array<float, 3>, 4> At{};
				if (PlaceCorners(Number, At) != Traits.Corners)
				{
					continue;
				}
				FLook Look;
				const bool bRaw = (Polygon.Packet.Code & 1) != 0;
				Look.Flags = (bRaw ? FlagRaw : 0.0f) + FlagShadowOnly + ((View.Dropped & 1) != 0 ? FlagShadowModel : 0.0f);
				if (Traits.bTextured)
				{
					SetPage(Look, Polygon.Page, Polygon.Clut);
				}
				std::array<FCorner, 4> Corners{};
				for (std::size_t Corner = 0; Corner < Traits.Corners; ++Corner)
				{
					Corners[Corner].Pos = ToGodot({At[Corner][0], At[Corner][1], At[Corner][2]});
					Corners[Corner].Color = ColorOf(View.Colors[Traits.bGouraud ? Corner : 0]);
					const FMdlUv Uv = ScrolledUv(Polygon.Object, Primitive.Uvs[Corner]);
					Corners[Corner].U = Uv.U;
					Corners[Corner].V = Uv.V;
				}
				I.PushScenery(Into, Vram, Corners, Traits.Corners, Look, Traits.bTextured, Polygon.Page, Polygon.Clut, EBlend::Opaque);
				++I.SceneryShadowOnly;
			}
		}

		// The characters' sprites and shadows: quads already in view space. A character's key is its actor << 3 and its pass
		// (FieldFrameCapture.cpp); soft shadows go only under actors drawn this frame, not under ones kept invisible.
		constexpr uint32 KeyShift = 3;
		std::vector<uint32> Shown;
		for (const FFieldCharacterView& Character : Frame->Characters)
		{
			if (!Character.bOnFloor)
			{
				Shown.push_back(Character.BlendKey >> KeyShift);
			}
		}
		// A sprite stands up facing the screen, so its lower rows reach under the floor its feet are on; the PS1 draws it after
		// the floor, here depth decides. Drawn 3 % nearer the camera along the line of sight, it stays where it is on screen;
		// each quad a hair nearer than the next, as the PS1 draws a sprite's first pieces over its later ones (their cells
		// overlap where a mirrored piece keeps its whole cell).
		const std::size_t QuadCount = Frame->Quads.size();
		// Each character's feet in Godot's view space, where it stands (not Nearer): its pieces' lowest point, midway
		// between their left and right, at their mean depth; w 1 marks it. The display's shadow pass turns the character's
		// pieces about it to face the sun, so its shadow keeps the sprite's width whatever the camera's angle.
		std::vector<std::array<float, 4>> Feet(Frame->Characters.size(), std::array<float, 4>{0.0f, 0.0f, 0.0f, -1.0f});
		{
			std::vector<std::array<float, 5>> Bounds(Frame->Characters.size(), std::array<float, 5>{1e30f, -1e30f, 1e30f, 0.0f, 0.0f});
			for (const FFieldCharacterQuad& Character : Frame->Quads)
			{
				if (Character.Character >= Frame->Characters.size() || Frame->Characters[Character.Character].bOnFloor)
				{
					continue;
				}
				std::array<float, 5>& Box = Bounds[Character.Character];
				for (std::size_t Corner = 0; Corner < 4; ++Corner)
				{
					const std::array<float, 3> At = ToGodot(ViewPoint(Character.Quad.Matrix, Character.Quad.Corners[Corner]));
					Box[0] = std::min(Box[0], At[0]);
					Box[1] = std::max(Box[1], At[0]);
					Box[2] = std::min(Box[2], At[1]);
					Box[3] += At[2];
					Box[4] += 1.0f;
				}
			}
			for (std::size_t Index = 0; Index < Bounds.size(); ++Index)
			{
				if (Bounds[Index][4] > 0.0f)
				{
					Feet[Index] = {(Bounds[Index][0] + Bounds[Index][1]) * 0.5f, Bounds[Index][2], Bounds[Index][3] / Bounds[Index][4], 1.0f};
				}
			}
		}
		// Whole frames (XENO_WHOLE_FRAMES, WholeFrameSignature): a character whose frame has one is drawn as that picture
		// where its first piece is drawn, its pieces not; one whose picture is still loading, from its pieces. One whose
		// pieces are all half-transparent in one blend (map 243, 24.12.2026: the child Fei as an apparition came in the old
		// pack's pieces) is drawn whole in that blend, or plainly where its CLUT's colours do not blend; one with both kinds
		// of pieces or of colours stays in pieces, as in a battle (FindBattleWholeFrames). One cut by a wading line is found by its parts uncut (WadingParts) and its picture shown up to the line.
		std::vector<const FWholeFrame*> Whole(Frame->Characters.size(), nullptr);
		std::vector<float> WholeUnit(Frame->Characters.size(), 0.0f);
		std::vector<float> WholeLine(Frame->Characters.size(), 0.0f);
		std::vector<EBlend> WholeBlend(Frame->Characters.size(), EBlend::Opaque);
		if (!WholeFrames.Frames.empty() && I.Options.bHd && I.Options.bHdSprites)
		{
			std::vector<std::vector<const FSpriteQuad*>> Parts(Frame->Characters.size());
			for (const FFieldCharacterQuad& Character : Frame->Quads)
			{
				if (Character.Character < Frame->Characters.size())
				{
					Parts[Character.Character].push_back(&Character.Quad);
				}
			}
			// The one way a character's pieces are drawn, or nothing: Opaque or their blend.
			const auto OneWay = [&Vram](const std::vector<const FSpriteQuad*>& Pieces, EBlend& Way)
			{
				std::size_t Semi = 0;
				for (const FSpriteQuad* Piece : Pieces)
				{
					Semi += Piece->ColorCode >> 25 & 1;
				}
				Way = EBlend::Opaque;
				if (Semi == 0)
				{
					return true;
				}
				const FTexturePage Its = FTexturePage::FromPortAttribute(Pieces.front()->TexturePage);
				if (Semi != Pieces.size())
				{
					return false;
				}
				bool bBlends = false, bDoesNot = false;
				for (const FSpriteQuad* Piece : Pieces)
				{
					const FTexturePage Page = FTexturePage::FromPortAttribute(Piece->TexturePage);
					const FClutPosition Clut = FClutPosition::FromPortAttribute(Piece->Clut);
					if (Page.Blend != Its.Blend)
					{
						return false;
					}
					for (int V = std::min<int>(Piece->V0, Piece->V1); V < std::max<int>(Piece->V0, Piece->V1); ++V)
					{
						for (int U = std::min<int>(Piece->U0, Piece->U1); U < std::max<int>(Piece->U0, Piece->U1); ++U)
						{
							const uint16 Colour = TexelColor(Vram, Page, Clut, U, V);
							bBlends = bBlends || (Colour & 0x8000) != 0;
							bDoesNot = bDoesNot || (Colour != 0 && (Colour & 0x8000) == 0);
						}
					}
				}
				if (bBlends)
				{
					Way = BlendOf(Its.Blend);
				}
				return !(bBlends && bDoesNot);
			};
			for (std::size_t Index = 0; Index < Parts.size(); ++Index)
			{
				const FFieldCharacterView& View = Frame->Characters[Index];
				if (Parts[Index].empty() || View.bOnFloor || !OneWay(Parts[Index], WholeBlend[Index]))
				{
					continue;
				}
				std::vector<FSpriteQuad> Uncut;
				if (View.Clip != ESpriteClip::None)
				{
					if (!FImpl::WadingParts(*Field, View, Parts[Index], Uncut, WholeLine[Index]))
					{
						continue;
					}
					Parts[Index].clear();
					for (const FSpriteQuad& Part : Uncut)
					{
						Parts[Index].push_back(&Part);
					}
				}
				Whole[Index] = I.FindWholeFrame(Vram, Parts[Index], WholeUnit[Index], [&] { return I.SpriteWho(*Field, View); });
			}
		}
		// The whole figures in the game's order, far to near, each at its first piece: a figure's place depends on those
		// drawn before it (PlacedAt, the depth it is drawn at). The other pieces keep their turns.
		std::vector<std::size_t> FirstOf(Frame->Characters.size(), QuadCount), Visit(QuadCount), Turns;
		std::vector<float> PlacedAt(Frame->Characters.size(), 0.0f);
		for (std::size_t Number = 0; Number < QuadCount; ++Number)
		{
			const std::size_t Index = Frame->Quads[Number].Character;
			Visit[Number] = Number;
			if (Index < Whole.size() && Whole[Index] != nullptr && FirstOf[Index] == QuadCount)
			{
				FirstOf[Index] = Number;
				Turns.push_back(Number);
			}
		}
		{
			std::vector<std::size_t> Sorted = Turns;
			std::stable_sort(Sorted.begin(), Sorted.end(), [&](std::size_t A, std::size_t B)
			{
				const FSpriteQuad &One = Frame->Quads[A].Quad, &Two = Frame->Quads[B].Quad;
				return One.OtIndex != Two.OtIndex ? One.OtIndex > Two.OtIndex : One.Matrix.T[2] > Two.Matrix.T[2];
			});
			for (std::size_t Turn = 0; Turn < Turns.size(); ++Turn)
			{
				Visit[Turns[Turn]] = Sorted[Turn];
			}
		}
		for (const std::size_t Number : Visit)
		{
			const FFieldCharacterQuad& Character = Frame->Quads[Number];
			if (Character.Character < Whole.size() && Whole[Character.Character] != nullptr)
			{
				const std::size_t Index = Character.Character;
				const FWholeFrame& Picture = *Whole[Index];
				++I.SpritePieces;
				++I.SpriteHd;
				if (Number != FirstOf[Index])
				{
					continue;
				}
				// The picture's rectangle in the sprite's own units, through its matrix (ViewPoint's, in floats), as near as
				// its first piece; its corners as a piece's: top left, top right, bottom left, bottom right.
				const FSpriteQuad& First = Character.Quad;
				const float Unit = WholeUnit[Index];
				const float Z = static_cast<float>(First.Corners[0][2]);
				float Nearer = 0.97f - 1e-5f * static_cast<float>(QuadCount - Number);
				// Its rows that show, in its own pixels: all, or those on the wading line's kept side.
				float Top = static_cast<float>(Picture.Y0), Bottom = static_cast<float>(Picture.Y1);
				if (Frame->Characters[Index].Clip == ESpriteClip::KeepAbove)
				{
					Bottom = std::min(Bottom, WholeLine[Index] / Unit);
				}
				else if (Frame->Characters[Index].Clip == ESpriteClip::KeepBelow)
				{
					Top = std::max(Top, WholeLine[Index] / Unit);
				}
				if (Bottom <= Top)
				{
					continue;
				}
				const float High = static_cast<float>(Picture.Y1 - Picture.Y0);
				// A pose that hangs far below its feet (Elly crouching by the fire, map 25: 17 pixels) meets the floor before
				// it nearer than those 3 % and lost its boots (23.12.2026): as near as its lowest corners need over a level
				// floor through its feet. The place told to the shadow pass with the feet (w, 1 = the usual 3 %).
				// With the player's camera nearer than the game's, any pose whose rows go below its feet: at zoom 0.526 the floor
				// cut the soles of standing Fei, Bart and Citan, 6 and 7 rows below (27.12.2026). At the game's distance the rule
				// stays at 8 rows: there it would move figures nobody saw cut (24 of 178 in 40 F6 states).
				const float LowRows = Frame->ShownOffsets.Zoom < 0.98f ? 0.0f : 8.0f;
				float FeetMark = 1.0f;
				if (Bottom > LowRows)
				{
					const FGteMatrix& Eye = Frame->View.View;
					const auto Height = [&](float X, float Y)
					{
						float Sum = 0.0f;
						for (std::size_t Row = 0; Row < 3; ++Row)
						{
							Sum += static_cast<float>(Eye.M[Row][1]) * ((static_cast<float>(First.Matrix.M[Row][0]) * X + static_cast<float>(First.Matrix.M[Row][1]) * Y
								+ static_cast<float>(First.Matrix.M[Row][2]) * Z) / static_cast<float>(FGteMatrix::One) + static_cast<float>(First.Matrix.T[Row]));
						}
						return Sum;
					};
					const float Floor = Height(0.0f, 0.0f);
					const float Low = std::max(Height(static_cast<float>(Picture.X0) * Unit, Bottom * Unit),
						Height(static_cast<float>(Picture.X1) * Unit, Bottom * Unit));
					if (Floor > 0.0f && Low > Floor)
					{
						float Needed = std::max(Floor / Low - 0.01f, 0.90f);
						if (Needed < Nearer)
						{
							// Not past what the game draws over it and what stands above the floor: the bar of the Yggdrasil's
							// mess hides the legs of those sitting behind it (map 75, 24.12.2026). The ground in front of a
							// low pose is drawn over it too (Elly's fire), so what lies near her feet's level does not count.
							constexpr float FloorRows = 6.0f;
							const float Above = Height(0.0f, -FloorRows * Unit);
							constexpr int32 Columns = 8, Lines = 12;
							std::array<std::array<float, 3>, (Columns + 1) * (Lines + 1)> Points{};
							std::array<float, 4> Box{1e30f, -1e30f, 1e30f, -1e30f};
							for (std::size_t Point = 0; Point < Points.size(); ++Point)
							{
								const float X = (static_cast<float>(Picture.X0) + static_cast<float>(Picture.X1 - Picture.X0) * static_cast<float>(Point % (Columns + 1)) / Columns) * Unit;
								const float Y = (Top + (Bottom - Top) * static_cast<float>(Point / (Columns + 1)) / Lines) * Unit;
								for (std::size_t Row = 0; Row < 3; ++Row)
								{
									Points[Point][Row] = (static_cast<float>(First.Matrix.M[Row][0]) * X + static_cast<float>(First.Matrix.M[Row][1]) * Y
										+ static_cast<float>(First.Matrix.M[Row][2]) * Z) / static_cast<float>(FGteMatrix::One) + static_cast<float>(First.Matrix.T[Row]);
								}
								if (Points[Point][2] > 1.0f)
								{
									const float Across = Points[Point][0] / Points[Point][2], Down = Points[Point][1] / Points[Point][2];
									Box = {std::min(Box[0], Across), std::max(Box[1], Across), std::min(Box[2], Down), std::max(Box[3], Down)};
								}
							}
							for (std::size_t Number2 = 0; Number2 < Placed.size(); ++Number2)
							{
								if (PlacedCount[Number2] < 3 || static_cast<int32>(Scenery.Polygons[Number2].Bucket) >= First.OtIndex)
								{
									continue;
								}
								const std::array<std::array<float, 3>, 4>& At = Placed[Number2];
								std::array<float, 4> Its{1e30f, -1e30f, 1e30f, -1e30f};
								bool bAhead = true;
								for (uint32 Corner = 0; Corner < PlacedCount[Number2]; ++Corner)
								{
									bAhead = bAhead && At[Corner][2] > 1.0f;
									const float Across = At[Corner][0] / At[Corner][2], Down = At[Corner][1] / At[Corner][2];
									Its = {std::min(Its[0], Across), std::max(Its[1], Across), std::min(Its[2], Down), std::max(Its[3], Down)};
								}
								if (!bAhead || Its[0] > Box[1] || Its[1] < Box[0] || Its[2] > Box[3] || Its[3] < Box[2])
								{
									continue;
								}
								const auto Cross = [](const std::array<float, 3>& A, const std::array<float, 3>& B)
								{ return std::array<float, 3>{A[1] * B[2] - A[2] * B[1], A[2] * B[0] - A[0] * B[2], A[0] * B[1] - A[1] * B[0]}; };
								const auto Dot = [](const std::array<float, 3>& A, const std::array<float, 3>& B) { return A[0] * B[0] + A[1] * B[1] + A[2] * B[2]; };
								for (std::size_t Half = 0; Half + 3 <= PlacedCount[Number2]; ++Half)
								{
									// Where the eye's line through a point of the figure meets the triangle, as a share of the way to it.
									const std::array<float, 3>&A = At[Half], &B = At[Half + 1], &C = At[Half + 2];
									const std::array<float, 3> BC = Cross(B, C), CA = Cross(C, A), AB = Cross(A, B);
									const float Volume = Dot(A, BC);
									for (const std::array<float, 3>& Point : Points)
									{
										const float U = Dot(Point, BC), V = Dot(Point, CA), W = Dot(Point, AB);
										if (Volume == 0.0f || !((U >= 0.0f && V >= 0.0f && W >= 0.0f) || (U <= 0.0f && V <= 0.0f && W <= 0.0f)) || U + V + W == 0.0f)
										{
											continue;
										}
										const float Share = Volume / (U + V + W);
										if (Share >= 1.0f || Share + 0.002f <= Needed)
										{
											continue;
										}
										float Level = 0.0f;
										for (std::size_t Row = 0; Row < 3; ++Row)
										{
											Level += static_cast<float>(Eye.M[Row][1]) * Point[Row] * Share;
										}
										if (Level < Above)
										{
											Needed = Share + 0.002f;
										}
									}
								}
							}
						}
						if (Needed < Nearer)
						{
							Nearer = Needed;
							FeetMark = Needed;
						}
					}
				}
				// What the game draws before the figure lies under it, whatever its depth: the headrest of a gear's seat leans
				// over the pilot (map 186, 24.12.2026: Fei without a head). The figure comes as near as passes it, but not past
				// what the game draws after it, scenery or another figure, where that hides it now. As above, what lies near
				// the level of its feet does not count.
				{
					constexpr float NearestShare = 0.90f, UpRows = 6.0f;
					constexpr int32 Across9 = 9, Down25 = 25;
					const FGteMatrix& Eye = Frame->View.View;
					const auto PlaceOf = [&](float X, float Y)
					{
						std::array<float, 3> At{};
						for (std::size_t Row = 0; Row < 3; ++Row)
						{
							At[Row] = (static_cast<float>(First.Matrix.M[Row][0]) * X + static_cast<float>(First.Matrix.M[Row][1]) * Y
								+ static_cast<float>(First.Matrix.M[Row][2]) * Z) / static_cast<float>(FGteMatrix::One) + static_cast<float>(First.Matrix.T[Row]);
						}
						return At;
					};
					const auto LevelOf = [&](const std::array<float, 3>& At, float Share)
					{ return Share * (static_cast<float>(Eye.M[0][1]) * At[0] + static_cast<float>(Eye.M[1][1]) * At[1] + static_cast<float>(Eye.M[2][1]) * At[2]); };
					const float Above = LevelOf(PlaceOf(0.0f, -UpRows * Unit), 1.0f);
					std::array<std::array<float, 3>, Across9 * Down25> Points{};
					std::array<float, 4> Box{1e30f, -1e30f, 1e30f, -1e30f};
					bool bBefore = true;
					float Depth = 0.0f;
					const auto Widen = [](std::array<float, 4>& Into4, const std::array<float, 3>& At)
					{
						const float Across = At[0] / At[2], Down = At[1] / At[2];
						Into4 = {std::min(Into4[0], Across), std::max(Into4[1], Across), std::min(Into4[2], Down), std::max(Into4[3], Down)};
					};
					for (std::size_t Point = 0; Point < Points.size(); ++Point)
					{
						Points[Point] = PlaceOf((static_cast<float>(Picture.X0) + static_cast<float>(Picture.X1 - Picture.X0) * static_cast<float>(Point % Across9) / (Across9 - 1)) * Unit,
							(Top + (Bottom - Top) * static_cast<float>(Point / Across9) / (Down25 - 1)) * Unit);
						bBefore = bBefore && Points[Point][2] > 1.0f;
						if (bBefore)
						{
							Widen(Box, Points[Point]);
							Depth = std::max(Depth, Points[Point][2]);
						}
					}
					const auto Apart = [&Box](const std::array<float, 4>& Its) { return Its[0] > Box[1] || Its[1] < Box[0] || Its[2] > Box[3] || Its[3] < Box[2]; };
					// The shares of the way to the figure's points at which the polygons drawn before it (or after it) meet the lines of sight.
					const auto EachShare = [&](bool bEarlier, const auto& Take)
					{
						for (std::size_t Number2 = 0; Number2 < Placed.size(); ++Number2)
						{
							const int32 Its = static_cast<int32>(Scenery.Polygons[Number2].Bucket);
							if (PlacedCount[Number2] < 3 || (bEarlier ? Its <= First.OtIndex : Its >= First.OtIndex))
							{
								continue;
							}
							const std::array<std::array<float, 3>, 4>& At = Placed[Number2];
							std::array<float, 4> Around{1e30f, -1e30f, 1e30f, -1e30f};
							float Closest = 1e30f;
							for (uint32 Corner = 0; Corner < PlacedCount[Number2]; ++Corner)
							{
								Closest = std::min(Closest, At[Corner][2]);
								if (Closest > 1.0f)
								{
									Widen(Around, At[Corner]);
								}
							}
							if (Closest <= 1.0f || Closest * LaidScale[Number2] >= Depth || Apart(Around))
							{
								continue;
							}
							const auto Cross = [](const std::array<float, 3>& A, const std::array<float, 3>& B)
							{ return std::array<float, 3>{A[1] * B[2] - A[2] * B[1], A[2] * B[0] - A[0] * B[2], A[0] * B[1] - A[1] * B[0]}; };
							const auto Dot = [](const std::array<float, 3>& A, const std::array<float, 3>& B) { return A[0] * B[0] + A[1] * B[1] + A[2] * B[2]; };
							for (std::size_t Half = 0; Half + 3 <= PlacedCount[Number2]; ++Half)
							{
								const std::array<float, 3>&A = At[Half], &B = At[Half + 1], &C = At[Half + 2];
								const std::array<float, 3> BC = Cross(B, C), CA = Cross(C, A), AB = Cross(A, B);
								const float Volume = Dot(A, BC);
								for (const std::array<float, 3>& Point : Points)
								{
									const float U = Dot(Point, BC), V = Dot(Point, CA), W = Dot(Point, AB);
									if (Volume == 0.0f || !((U >= 0.0f && V >= 0.0f && W >= 0.0f) || (U <= 0.0f && V <= 0.0f && W <= 0.0f)) || U + V + W == 0.0f)
									{
										continue;
									}
									const float Share = Volume / (U + V + W);
									Take(Share * LaidScale[Number2], LevelOf(Point, Share) < Above);
								}
							}
						}
					};
					float Past = Nearer;
					if (bBefore)
					{
						EachShare(true, [&](float Share, bool bHigh) { if (bHigh && Share > NearestShare && Share - 0.004f < Past) { Past = std::max(Share - 0.004f, NearestShare); } });
					}
					if (Past < Nearer)
					{
						float Kept = 0.0f;
						EachShare(false, [&](float Share, bool bHigh) { if (bHigh && Share < Nearer && Share + 0.002f > Kept) { Kept = Share + 0.002f; } });
						std::vector<std::array<float, 4>> Around(Frame->Characters.size(), std::array<float, 4>{1e30f, -1e30f, 1e30f, -1e30f});
						std::vector<float> Its(Frame->Characters.size(), 1e30f);
						for (const FFieldCharacterQuad& Other : Frame->Quads)
						{
							if (Other.Character == Index || Other.Character >= Around.size() || Frame->Characters[Other.Character].bOnFloor || Other.Quad.OtIndex > First.OtIndex)
							{
								continue;
							}
							for (std::size_t Corner = 0; Corner < 4; ++Corner)
							{
								const auto At = ViewPoint(Other.Quad.Matrix, Other.Quad.Corners[Corner]);
								const std::array<float, 3> There{static_cast<float>(At[0]), static_cast<float>(At[1]), static_cast<float>(At[2])};
								if (There[2] > 1.0f)
								{
									Widen(Around[Other.Character], There);
									Its[Other.Character] = std::min(Its[Other.Character], There[2]);
								}
							}
						}
						for (std::size_t Other = 0; Other < Around.size(); ++Other)
						{
							if (Its[Other] < Depth && !Apart(Around[Other]))
							{
								Kept = std::max(Kept, 0.97f * Its[Other] / Depth + 0.002f);
							}
						}
						Past = std::max(Past, Kept);
						if (Past < Nearer)
						{
							Nearer = Past;
							FeetMark = Past;
						}
					}
					// Nor past what the game draws after it within those usual 3 %: with a far camera they are more than a table
					// or a chair's back (map 162, 24.12.2026: officers and Elly before the table they sit behind). It goes back
					// towards where it stands, but not behind the floor, what the game draws before it or a figure drawn before it.
					if (bBefore && FeetMark == 1.0f)
					{
						float Behind = 0.0f;
						EachShare(false, [&](float Share, bool bHigh)
						{
							if (bHigh && Share < 1.0f && Share > Nearer - 0.002f)
							{
								Behind = std::max(Behind, Share + std::min(0.002f, 0.5f * (1.0f - Share)));
							}
						});
						if (Behind > Nearer)
						{
							float Under = 0.9999f;
							const auto Limit = [&](float Share) { if (Share > Nearer) { Under = std::min(Under, Share - 0.001f); } };
							EachShare(true, [&](float Share, bool) { Limit(Share); });
							EachShare(false, [&](float Share, bool bHigh) { if (!bHigh) { Limit(Share); } });
							std::vector<std::array<float, 4>> Around(Frame->Characters.size(), std::array<float, 4>{1e30f, -1e30f, 1e30f, -1e30f});
							std::vector<float> Its(Frame->Characters.size(), 1e30f);
							for (const FFieldCharacterQuad& Other : Frame->Quads)
							{
								if (Other.Character == Index || Other.Character >= Around.size() || Frame->Characters[Other.Character].bOnFloor || Other.Quad.OtIndex < First.OtIndex)
								{
									continue;
								}
								for (std::size_t Corner = 0; Corner < 4; ++Corner)
								{
									const auto At = ViewPoint(Other.Quad.Matrix, Other.Quad.Corners[Corner]);
									const std::array<float, 3> There{static_cast<float>(At[0]), static_cast<float>(At[1]), static_cast<float>(At[2])};
									if (There[2] > 1.0f && (Other.Quad.OtIndex > First.OtIndex || There[2] > Depth))
									{
										Widen(Around[Other.Character], There);
										Its[Other.Character] = std::min(Its[Other.Character], There[2]);
									}
								}
							}
							for (std::size_t Other = 0; Other < Around.size(); ++Other)
							{
								if (Its[Other] < 1e30f && !Apart(Around[Other]))
								{
									Under = std::min(Under, (PlacedAt[Other] > 0.0f ? PlacedAt[Other] : 0.97f * Its[Other]) / Depth - 0.0005f);
								}
							}
							const float Back = std::min(Behind, Under) - 2e-6f * static_cast<float>(QuadCount - Number);
							if (Back > Nearer)
							{
								Nearer = Back;
								FeetMark = Back;
							}
						}
					}
					PlacedAt[Index] = Nearer * Depth;
				}
				std::array<FCorner, 4> Quad{};
				const float Glide = Picture.bGlides ? I.GlideOf(Frame->Characters[Index].BlendKey, Picture, static_cast<int64_t>(Frame->Tick)) : 0.0f;
				for (std::size_t Corner = 0; Corner < 4; ++Corner)
				{
					const float X = static_cast<float>((Corner & 1) != 0 ? Picture.X1 : Picture.X0) * Unit;
					const float Y = (((Corner & 2) != 0 ? Bottom : Top) + Glide) * Unit;
					std::array<float, 3> At{};
					for (std::size_t Row = 0; Row < 3; ++Row)
					{
						At[Row] = (static_cast<float>(First.Matrix.M[Row][0]) * X + static_cast<float>(First.Matrix.M[Row][1]) * Y
							+ static_cast<float>(First.Matrix.M[Row][2]) * Z) / static_cast<float>(FGteMatrix::One) + static_cast<float>(First.Matrix.T[Row]);
					}
					Quad[Corner].Pos = ToGodot(At);
					for (float& Axis : Quad[Corner].Pos)
					{
						Axis *= Nearer;
					}
					Quad[Corner].Color = {static_cast<uint8_t>(First.ColorCode), static_cast<uint8_t>(First.ColorCode >> 8), static_cast<uint8_t>(First.ColorCode >> 16)};
					Quad[Corner].U = ((Corner & 1) != 0) != Picture.bMirror ? 1.0f : 0.0f;
					Quad[Corner].V = (((Corner & 2) != 0 ? Bottom : Top) - static_cast<float>(Picture.Y0)) / High;
				}
				FLook Look;
				SetPage(Look, FTexturePage::FromPortAttribute(First.TexturePage), FClutPosition::FromPortAttribute(First.Clut));
				// A blending figure (a hologram, map 509, 25.12.2026) says so to the display too: without the flag it was drawn opaque.
				Look.Flags = ((First.ColorCode >> 24 & 1) != 0 ? FlagRaw : 0.0f) + (WholeBlend[Index] != EBlend::Opaque ? FlagSemi : 0.0f);
				Look.Order = I.CurrentOrder;
				Look.Clamp = {0.0f, 0.0f, 1.0f, 1.0f};
				if (Feet[Index][3] > 0.0f)
				{
					Look.Area = Feet[Index];
					Look.Area[3] = FeetMark;
				}
				static const std::array<float, 3> Facing{0.0f, 0.5f, 0.866f};
				PushPrimitive(Into.Get(WholeBlend[Index], Picture.Picture), Quad, 4, Look, &Facing);
				++I.WholeFramesDrawn;
				if (I.Report != nullptr)
				{
					I.Report->Who = I.SpriteWho(*Field, Frame->Characters[Index]);
					I.Dump("whole frame %s: %s%s, blend %d, nearer %.3f, rows %.1f to %.1f of %d to %d, bucket %d, corners", I.Report->Who.c_str(), Picture.Picture.c_str(), Picture.bMirror ? " mirrored" : "",
						static_cast<int>(WholeBlend[Index]), static_cast<double>(Nearer), static_cast<double>(Top), static_cast<double>(Bottom), Picture.Y0, Picture.Y1, static_cast<int>(First.OtIndex));
					for (const FCorner& Corner : Quad)
					{
						I.Dump(" (%.5f,%.5f,%.5f)", static_cast<double>(Corner.Pos[0]), static_cast<double>(Corner.Pos[1]), static_cast<double>(Corner.Pos[2]));
					}
					I.Dump(" flags %d\n", static_cast<int>(Look.Flags));
				}
				continue;
			}
			// XENO_ORDER=reverse flips which pieces lie on top, for comparisons.
			static const bool bReverse = std::getenv("XENO_ORDER") != nullptr;
			const float Nearer = 0.97f - 1e-5f * static_cast<float>(bReverse ? Number + 1 : QuadCount - Number);
			const bool bShadow = Character.Character < Frame->Characters.size() && Frame->Characters[Character.Character].bOnFloor;
			if (bShadow && !I.Options.bOriginalShadows)
			{
				continue;
			}
			if (bShadow && I.Options.bSoftShadows
				&& std::find(Shown.begin(), Shown.end(), Frame->Characters[Character.Character].BlendKey >> KeyShift) == Shown.end())
			{
				continue;
			}
			const FSpriteQuad& Quad = Character.Quad;
			const std::array<std::array<int16, 2>, 4> Texels{{{Quad.U0, Quad.V0}, {Quad.U1, Quad.V0}, {Quad.U0, Quad.V1}, {Quad.U1, Quad.V1}}};
			if (I.Report != nullptr)
			{
				I.Report->Who = Character.Character < Frame->Characters.size() ? I.SpriteWho(*Field, Frame->Characters[Character.Character]) : "a character";
				I.DumpPath = "from VRAM (shadow)";
			}
			I.PushViewQuad(Into, Vram, Quad.Matrix, Quad.Corners, Texels, Quad.TexturePage, Quad.Clut, true, Quad.ColorCode & 0xFFFFFF,
				(Quad.ColorCode >> 24 & 1) != 0, (Quad.ColorCode >> 25 & 1) != 0, !bShadow, !bShadow, bShadow ? 1.0f : Nearer,
				!bShadow && Character.Character < Feet.size() && Feet[Character.Character][3] > 0.0f ? &Feet[Character.Character] : nullptr);
			if (I.Report != nullptr)
			{
				// A frame report's line per sprite piece (as XENO_DUMP_2D's battle quads): whose, its texels, the path they took.
				const FTexturePage Page = FTexturePage::FromPortAttribute(Quad.TexturePage);
				const FClutPosition Clut = FClutPosition::FromPortAttribute(Quad.Clut);
				I.Dump("piece %zu %s%s code %08x page %d,%d depth %d pageblend %d clut %d,%d uv %d,%d-%d,%d cell v %d-%d corners", Number, I.Report->Who.c_str(),
					bShadow ? " shadow" : "", Quad.ColorCode, Page.X, Page.Y, static_cast<int>(Page.Depth), static_cast<int>(Page.Blend), Clut.X, Clut.Y, Quad.U0,
					Quad.V0, Quad.U1, Quad.V1, Quad.CellV0, Quad.CellV1);
				for (std::size_t Corner = 0; Corner < 4; ++Corner)
				{
					const std::array<float, 3> At = ViewPoint(Quad.Matrix, Quad.Corners[Corner]);
					I.Dump(" (%g,%g,%g)", At[0], At[1], At[2]);
				}
				I.Dump(" -> %s\n", I.DumpPath.c_str());
			}
		}
		// The showcase (FImpl::FShowcase): the leader is the sprite made from the party's first file, drawn whole this frame.
		if (!I.Showcase.Signatures.empty())
		{
			FImpl::FShowcase& Show = I.Showcase;
			const FEventContext& Context = Field->Runtime().Context();
			const FFieldSprites& Sprites = Field->Runtime().Sprites();
			const FFieldCharacterQuad* Leader = nullptr;
			float LeaderUnit = 0.0f;
			for (const FFieldCharacterQuad& Character : Frame->Quads)
			{
				if (Character.Character >= Frame->Characters.size() || Whole[Character.Character] == nullptr)
				{
					continue;
				}
				const FFieldCharacterView& View = Frame->Characters[Character.Character];
				const FSprite* Sprite = View.bOnFloor ? nullptr : Sprites.SpriteOf(static_cast<int>(View.BlendKey >> KeyShift));
				if (Sprite != nullptr && Context.PartySprites != nullptr && Sprite->PrimaryFile == &Context.PartySprites->Buffer(0))
				{
					Leader = &Character;
					LeaderUnit = WholeUnit[Character.Character];
					break;
				}
			}
			// World to view (FFieldView::View) and back, in floats.
			const FGteMatrix& ViewMatrix = Frame->View.View;
			double A[3][3], Back[3][3];
			for (int Row = 0; Row < 3; ++Row)
			{
				for (int Column = 0; Column < 3; ++Column)
				{
					A[Row][Column] = static_cast<double>(ViewMatrix.M[Row][Column]) / FGteMatrix::One;
				}
			}
			const double Det = A[0][0] * (A[1][1] * A[2][2] - A[1][2] * A[2][1]) - A[0][1] * (A[1][0] * A[2][2] - A[1][2] * A[2][0])
				+ A[0][2] * (A[1][0] * A[2][1] - A[1][1] * A[2][0]);
			const bool bTurns = std::abs(Det) > 1e-9;
			for (int Row = 0; bTurns && Row < 3; ++Row)
			{
				for (int Column = 0; Column < 3; ++Column)
				{
					const int R0 = (Column + 1) % 3, R1 = (Column + 2) % 3, C0 = (Row + 1) % 3, C1 = (Row + 2) % 3;
					Back[Row][Column] = (A[R0][C0] * A[R1][C1] - A[R0][C1] * A[R1][C0]) / Det;
				}
			}
			if (Leader != nullptr)
			{
				Show.Matrix = Leader->Quad.Matrix;
				Show.Unit = LeaderUnit;
				Show.Z = static_cast<float>(Leader->Quad.Corners[0][2]);
				Show.ColorCode = Leader->Quad.ColorCode;
				Show.TexturePage = Leader->Quad.TexturePage;
				Show.Clut = Leader->Quad.Clut;
				Show.bSeen = true;
				if (Show.bPlace && bTurns)
				{
					// Where he stands, in the world; a step of 28 of his pixels to the right of the screen, a row 140 behind (far enough for the row in front not to hide it),
					// both kept level (the world's second axis is its height).
					const double Scale = std::sqrt(static_cast<double>(Show.Matrix.M[0][0]) * Show.Matrix.M[0][0] + static_cast<double>(Show.Matrix.M[1][0]) * Show.Matrix.M[1][0]
						+ static_cast<double>(Show.Matrix.M[2][0]) * Show.Matrix.M[2][0]) / FGteMatrix::One * static_cast<double>(Show.Unit);
					const double Here[3] = {static_cast<double>(Show.Matrix.T[0] - ViewMatrix.T[0]), static_cast<double>(Show.Matrix.T[1] - ViewMatrix.T[1]),
						static_cast<double>(Show.Matrix.T[2] - ViewMatrix.T[2])};
					for (int Row = 0; Row < 3; ++Row)
					{
						Show.Base[static_cast<std::size_t>(Row)] = static_cast<float>(Back[Row][0] * Here[0] + Back[Row][1] * Here[1] + Back[Row][2] * Here[2]);
						Show.Step[static_cast<std::size_t>(Row)] = static_cast<float>(Back[Row][0] * 28.0 * Scale);
						Show.Row[static_cast<std::size_t>(Row)] = static_cast<float>(Back[Row][2] * 140.0 * Scale);
					}
					const float StepLong = std::sqrt(Show.Step[0] * Show.Step[0] + Show.Step[1] * Show.Step[1] + Show.Step[2] * Show.Step[2]);
					const float RowLong = std::sqrt(Show.Row[0] * Show.Row[0] + Show.Row[1] * Show.Row[1] + Show.Row[2] * Show.Row[2]);
					Show.Step[1] = Show.Row[1] = 0.0f;
					const float StepLevel = std::sqrt(Show.Step[0] * Show.Step[0] + Show.Step[2] * Show.Step[2]);
					const float RowLevel = std::sqrt(Show.Row[0] * Show.Row[0] + Show.Row[2] * Show.Row[2]);
					for (std::size_t Axis = 0; Axis < 3; Axis += 2)
					{
						Show.Step[Axis] *= StepLevel > 1e-6f ? StepLong / StepLevel : 0.0f;
						Show.Row[Axis] *= RowLevel > 1e-6f ? RowLong / RowLevel : 0.0f;
					}
					Show.bPlace = false;
					Show.bPlaced = true;
					std::fprintf(stderr, "showcase: %zu pictures placed at the world's %g %g %g, a step %g %g %g, a row %g %g %g\n", Show.Signatures.size(),
						Show.Base[0], Show.Base[1], Show.Base[2], Show.Step[0], Show.Step[1], Show.Step[2], Show.Row[0], Show.Row[1], Show.Row[2]);
				}
			}
			constexpr std::size_t PerRow = 8;
			for (std::size_t Number = 0; Show.bPlaced && Show.bSeen && Number < Show.Signatures.size(); ++Number)
			{
				const auto Found = WholeFrames.Frames.find(Show.Signatures[Number]);
				if (Found == WholeFrames.Frames.end() || Found->second.Picture.find("-t") != std::string::npos || !I.IsReady(Found->second.Picture))
				{
					continue;	// not in the archive, recoloured by a table (its guide comes from the sprite's own parts), or loading
				}
				const FWholeFrame& Picture = Found->second;
				const float Along = static_cast<float>(Number % PerRow + 1), Behind = static_cast<float>(Number / PerRow);
				double Place[3], Origin[3];
				for (std::size_t Axis = 0; Axis < 3; ++Axis)
				{
					Place[Axis] = static_cast<double>(Show.Base[Axis] + Show.Step[Axis] * Along + Show.Row[Axis] * Behind);
				}
				for (int Row = 0; Row < 3; ++Row)
				{
					Origin[Row] = A[Row][0] * Place[0] + A[Row][1] * Place[1] + A[Row][2] * Place[2] + static_cast<double>(ViewMatrix.T[Row]);
				}
				if (Origin[2] < 16.0)
				{
					continue;	// behind the camera
				}
				std::array<FCorner, 4> Quad{};
				for (std::size_t Corner = 0; Corner < 4; ++Corner)
				{
					const float X = static_cast<float>((Corner & 1) != 0 ? Picture.X1 : Picture.X0) * Show.Unit;
					const float Y = static_cast<float>((Corner & 2) != 0 ? Picture.Y1 : Picture.Y0) * Show.Unit;
					std::array<float, 3> At{};
					for (std::size_t Row = 0; Row < 3; ++Row)
					{
						At[Row] = (static_cast<float>(Show.Matrix.M[Row][0]) * X + static_cast<float>(Show.Matrix.M[Row][1]) * Y
							+ static_cast<float>(Show.Matrix.M[Row][2]) * Show.Z) / static_cast<float>(FGteMatrix::One) + static_cast<float>(Origin[Row]);
					}
					Quad[Corner].Pos = ToGodot(At);
					for (float& Axis : Quad[Corner].Pos)
					{
						Axis *= 0.97f;
					}
					Quad[Corner].Color = {static_cast<uint8_t>(Show.ColorCode), static_cast<uint8_t>(Show.ColorCode >> 8), static_cast<uint8_t>(Show.ColorCode >> 16)};
					Quad[Corner].U = ((Corner & 1) != 0) != Picture.bMirror ? 1.0f : 0.0f;
					Quad[Corner].V = (Corner & 2) != 0 ? 1.0f : 0.0f;
				}
				FLook Look;
				SetPage(Look, FTexturePage::FromPortAttribute(Show.TexturePage), FClutPosition::FromPortAttribute(Show.Clut));
				Look.Flags = (Show.ColorCode >> 24 & 1) != 0 ? FlagRaw : 0.0f;
				Look.Order = I.CurrentOrder;
				Look.Clamp = {0.0f, 0.0f, 1.0f, 1.0f};
				static const std::array<float, 3> Facing{0.0f, 0.5f, 0.866f};
				PushPrimitive(Into.Get(EBlend::Opaque, Picture.Picture), Quad, 4, Look, &Facing);
			}
		}
		if (I.Report != nullptr)
		{
			I.Report->Who = "a field particle";
		}
		for (const FFieldParticleQuad& Particle : Frame->Particles)
		{
			const uint32 Color = Particle.Color[0] | Particle.Color[1] << 8 | static_cast<uint32>(Particle.Color[2]) << 16;
			I.PushViewQuad(Into, Vram, Particle.Matrix, Particle.Corners, Particle.Texels, Particle.TexturePage, Particle.Clut, false, Color, false, true,
				false);
		}
		// What the GPU draws besides: the gears' models and the sprites' children's models (FFieldFrame::Order's Gear and SpriteModel entries).
		if (!FImpl::WithoutTask7())
		{
			I.AddFieldGears(Into, Vram, *Frame);
			I.AddFieldSpriteModels(Into, Vram, *Frame);
		}
	}

	void FSession::BuildScreen(std::vector<FSurface>& Out)
	{
		FImpl& I = *Impl;
		FCollector Into(Out, true);
		// XENO_FLASH_COUNT: each game frame's 2D layer counted once (a frame built again, for its pictures or a report, is not).
		I.bCountLayer = FlashCount.bOn && I.FramesAfter != I.LayerCountedAt;
		if (I.bCountLayer)
		{
			I.LayerCountedAt = I.FramesAfter;
			++FlashCount.LayerBuilds;
		}
		I.ScreenTextured = I.ScreenHd = I.ScreenNoUpload = I.ScreenAllInPack = 0;
		I.ScreenWaiting = 0;
		I.ScreenBeyond = 0;
		I.ScreenPrimitives = 0;
		I.ScreenHash = 2166136261u;
		I.bCardDrawn = false;
		const EScreenKind Shown = I.ScreenNow();
		if (Shown == EScreenKind::Notice)
		{
			// The kernel's notice: its sprites over its own VRAM on a 320 x 240 screen (FBootNotice::DrawList).
			const FBootNotice& Notice = *I.Loop->Notice();
			Notice.DrawList(I.NoticeList);
			Into.Vram = EVramSource::ScreenVram;
			I.PushDrawList(Into, Notice.Vram(), I.NoticeList);
			return;
		}
		if (Shown == EScreenKind::Movie)
		{
			// The Movie program's window: the picture's top 216 lines, 10 lines down a 320 x 240 screen (MovieScreen.h).
			I.PushMovie(Into, {0, 10, 320, 216});
			return;
		}
		if (const FBattleGameProgram* Fight = I.Battle(); Fight != nullptr && !FImpl::WithoutTask7() && I.PushBattleTransition(Into, *Fight))
		{
			return;
		}
		if (const FBattleShowFrame* Battle = I.BattleFrame())
		{
			// What the GPU draws from the first layer on, in the order's sequence: the fade, the HUD, and the links between
			// and after them (numbers over the fade) projected onto the 2D layer.
			const FVram& Vram = *Battle->Vram;
			I.BeginBattleDrawing(*Battle, true);
			for (std::size_t Index = FImpl::FirstLayer(*Battle); Index < Battle->Order.size(); ++Index)
			{
				const FBattleShowLink& Link = Battle->Order[Index];
				if (Link.Kind == EBattleShowLink::Fade)
				{
					I.PushBattleFade(Into, *Battle);
				}
				else if (Link.Kind == EBattleShowLink::Hud)
				{
					I.PushBattleHud(Into, *Battle, Vram);
				}
				else
				{
					I.AddBattleLink(Into, *Battle, Vram, Link);
				}
			}
			I.EndBattleDrawing();
			return;
		}
		if (const FWorldMapProgram* Map = I.WorldMap())
		{
			// As WorldMapView.cpp and GameLoopScreen.cpp show the program: a menu over the map's latest frame standing still
			// (its lists fitted to the menu's 224 lines); the fade of the screen before over that picture; the map's frame
			// with its minimap, windows and fade, under a fade of its own frame; a chapter's card over it.
			const FVram& Vram = Map->Drawing().Vram();
			const FWorldMapFrame* Latest = Map->LatestFrame();
			const FWorldMapScreenFade& Fade = Map->ScreenFade();
			if (const FMenuProgram* Menu = I.RunningMenu())
			{
				if (Latest != nullptr)
				{
					I.ListScale = static_cast<float>(MenuScreenSize.Height) / FImpl::WorldMapScreen.Height;
					I.PushMapLayers(Into, Vram, *Latest);
					I.ListScale = 1.0f;
				}
				I.PushMenu(Into, *Menu);
				return;
			}
			if (Fade.Picture == FWorldMapScreenFade::EPicture::ScreenBefore)
			{
				if (I.PushMapScreenBefore(Into) && Fade.Level >= 0)
				{
					I.PushMapDarkening(Into, Fade.Level, Fade.Blend);
				}
				return;
			}
			if (Latest != nullptr)
			{
				I.PushMapLayers(Into, Vram, *Latest);
				if (Fade.Picture == FWorldMapScreenFade::EPicture::LatestFrame && Fade.Level >= 0)
				{
					I.PushMapDarkening(Into, Fade.Level, Fade.Blend);
				}
			}
			I.ListScale = static_cast<float>(FImpl::WorldMapScreen.Height) / ChapterCardScreen.Height;
			I.PushChapterCard(Into);
			I.ListScale = 1.0f;
			return;
		}
		if (const FBattlingGameProgram* Arena = I.Battling())
		{
			// The arena's 2D layer (BattlingView.cpp, AddPasses): a paused frame's over the picture the pause captured (that
			// picture's own layer under it), else the latest frame's: the labels and the HUD over the scene, or the menus' and
			// the versus screen's over the fire.
			const FBattlingFrame* Latest = Arena->LatestFrame();
			if (Latest == nullptr)
			{
				return;
			}
			const FBattlingFrame* Shown = I.ArenaSceneFrame();
			if (Shown != nullptr && Shown != Latest)
			{
				I.PushArenaLayer(Into, Arena->Vram(), *Shown);
			}
			I.PushArenaLayer(Into, Arena->Vram(), *Latest);
			return;
		}
		const FFieldProgram* Field = I.Field();
		const FFieldFrame* Frame = I.Frame();
		if (Frame == nullptr)
		{
			return;
		}
		const FVram& Vram = Field->Drawing().Vram();
		if (Shown == EScreenKind::FieldMovie)
		{
			// The field's movie fills its 320 x 224 screen; over the field, the message windows as the frame drew them (FieldView.cpp, Fill).
			I.PushMovie(Into, {0, 0, static_cast<int16>(MenuScreenSize.Width), static_cast<int16>(MenuScreenSize.Height)});
			if (I.bMovieOverField)
			{
				I.PushDrawList(Into, Vram, Frame->Screen);
			}
			return;
		}
		if (Shown == EScreenKind::Menu)
		{
			// The menu over the field's last picture standing still: its 2D layer without the menu's shade (the menu shades it
			// itself), the picture of the screen at its place, then the menu's list (FieldView.cpp CaptureStill, MenuView.cpp).
			const FMenuProgram& Menu = *I.RunningMenu();
			if (Menu.GearModel() == nullptr)
			{
				I.PushFieldLayer(Into, Vram, *Frame, 0, FFieldMenuShade::BlendKey);
			}
			I.PushMenu(Into, Menu);
			return;
		}
		I.PushFieldLayer(Into, Vram, *Frame, 0, 0);
		I.PushChapterCard(Into);
	}

	const uint16_t* FSession::VramOf(int Source)
	{
		FImpl& I = *Impl;
		if (Source == ScreenVram)
		{
			if (const FMenuProgram* Menu = I.RunningMenu(); Menu != nullptr && (I.Field() != nullptr || I.WorldMap() != nullptr))
			{
				return Menu->Vram().AllUnits().data();
			}
			if (I.Loop && I.Loop->Stage() == EGameLoopStage::Boot && I.Loop->Notice() != nullptr)
			{
				return I.Loop->Notice()->Vram().AllUnits().data();
			}
			return nullptr;
		}
		if (Source == OverlayVram)
		{
			return I.bCardDrawn ? I.CardDrawing.Pictures().AllUnits().data() : nullptr;
		}
		const FVram* Scene = I.SceneVram();
		if (Scene == nullptr)
		{
			return nullptr;
		}
		const FFieldFrame* Frame = I.Field() != nullptr ? I.Frame() : nullptr;
		return Frame != nullptr && !Frame->ScreenInVram.empty() ? I.PatchScreenInVram(*Scene, *Frame) : Scene->AllUnits().data();
	}

	uint64_t FSession::VramStamp(int Source) const
	{
		const FImpl& I = *Impl;
		const FVram* Vram = nullptr;
		uint64_t Extra = 0;
		if (Source == ScreenVram)
		{
			if (const FMenuProgram* Menu = I.RunningMenu(); Menu != nullptr && (I.Field() != nullptr || I.WorldMap() != nullptr))
			{
				Vram = &Menu->Vram();
			}
			else if (I.Loop && I.Loop->Stage() == EGameLoopStage::Boot && I.Loop->Notice() != nullptr)
			{
				Vram = &I.Loop->Notice()->Vram();
			}
		}
		else if (Source == OverlayVram)
		{
			Vram = I.bCardDrawn ? &I.CardDrawing.Pictures() : nullptr;
		}
		else
		{
			Vram = I.SceneVram();
			const FFieldFrame* Frame = I.Field() != nullptr ? I.Frame() : nullptr;
			if (Frame != nullptr && !Frame->ScreenInVram.empty())
			{
				Extra = I.ScreenInVramStamp(*Frame);
			}
		}
		if (Vram == nullptr)
		{
			return 0;
		}
		// Which VRAM (its address too: a menu's or a notice's own lineage may start over) and how many uploads it has taken.
		return ((static_cast<uint64_t>(Vram->Lineage()) << 32 | Vram->Revision()) ^ reinterpret_cast<uintptr_t>(Vram) * 31) ^ Extra;
	}

	void FSession::SetScreenPicture(int Taken, const uint8_t* Rgba, int Width, int Height)
	{
		FImpl& I = *Impl;
		if (Rgba == nullptr || Width <= 0 || Height <= 0)
		{
			return;
		}
		// The game screen in the window as the 2D layer places it: scaled to the window's height, centred across.
		std::vector<uint16>& Units = I.ScreenPictures[Taken];
		Units.assign(static_cast<std::size_t>(MenuScreenSize.Width) * MenuScreenSize.Height, 0);
		const double Scale = static_cast<double>(Height) / MenuScreenSize.Height;
		for (int Y = 0; Y < MenuScreenSize.Height; ++Y)
		{
			const int FromY = std::clamp(static_cast<int>((Y + 0.5) * Scale), 0, Height - 1);
			for (int X = 0; X < MenuScreenSize.Width; ++X)
			{
				const int FromX = std::clamp(static_cast<int>(Width * 0.5 + (X + 0.5 - MenuScreenSize.Width * 0.5) * Scale), 0, Width - 1);
				const uint8_t* Pixel = &Rgba[(static_cast<std::size_t>(FromY) * Width + FromX) * 4];
				Units[static_cast<std::size_t>(Y * MenuScreenSize.Width + X)] = static_cast<uint16>(Pixel[0] >> 3 | (Pixel[1] >> 3) << 5 | (Pixel[2] >> 3) << 10);
			}
		}
		// Only the pictures still held in VRAM, and the newest, are kept.
		const FFieldFrame* Frame = I.Field() != nullptr ? I.Frame() : nullptr;
		for (auto Kept = I.ScreenPictures.begin(); Kept != I.ScreenPictures.end();)
		{
			const int Key = Kept->first;
			const bool bHeld = Frame != nullptr
				&& std::any_of(Frame->ScreenInVram.begin(), Frame->ScreenInVram.end(), [Key](const FFieldScreenInVram& Region) { return Region.Taken == Key; });
			Kept = Key == Taken || bHeld ? std::next(Kept) : I.ScreenPictures.erase(Kept);
		}
		I.PatchedStamp = 0;
		++I.PicturesGiven;
		I.PictureGivenAt[Taken] = I.PicturesGiven;
		I.PictureWidth = Width;
		I.PictureHeight = Height;
	}

	bool FSession::MovieImage(std::vector<uint8_t>& Rgba, int& Width, int& Height) const
	{
		const FImpl& I = *Impl;
		if (!I.MovieShown || I.MovieShown->Width <= 0 || I.MovieShown->Height <= 0)
		{
			return false;
		}
		Width = I.MovieShown->Width;
		Height = I.MovieShown->Height;
		// As the MDEC converts it (BT.601, each chroma sample over 2 x 2 pixels, saturated).
		const std::vector<uint8> Rgb = ToRgb24(*I.MovieShown);
		Rgba.resize(static_cast<std::size_t>(Width) * Height * 4);
		for (std::size_t Pixel = 0; Pixel < static_cast<std::size_t>(Width) * Height && Pixel * 3 + 2 < Rgb.size(); ++Pixel)
		{
			Rgba[Pixel * 4] = Rgb[Pixel * 3];
			Rgba[Pixel * 4 + 1] = Rgb[Pixel * 3 + 1];
			Rgba[Pixel * 4 + 2] = Rgb[Pixel * 3 + 2];
			Rgba[Pixel * 4 + 3] = 255;
		}
		// The subtitle line is not in it: it is its own layer (MovieSubtitleImage), over the replacement video too.
		return true;
	}

	bool FSession::MovieSubtitleImage(std::vector<uint8_t>& Rgba, int& Width, int& Height) const
	{
		const FImpl& I = *Impl;
		const FMovieSubtitlePicture* Line = I.MovieSubtitle.get();
		if (Line == nullptr || !I.MovieShown || I.MovieShown->Width <= 0 || I.MovieShown->Height <= 0)
		{
			return false;
		}
		Width = I.MovieShown->Width;
		Height = I.MovieShown->Height;
		// Transparent (0, 0, 0, 0 is nothing over the picture, premultiplied), the line's pixels where it lies in the
		// movie's picture: its colour already multiplied by its alpha (MovieSubtitles.h). (From thousandwheels-coder's patch,
		// xenogears-hd issue 6, which blended it into the picture here.)
		Rgba.assign(static_cast<std::size_t>(Width) * Height * 4, 0);
		for (int32 Row = std::max<int32>(0, -Line->Y); Row < Line->Height && Line->Y + Row < Height; ++Row)
		{
			for (int32 Column = std::max<int32>(0, -Line->X); Column < Line->Width && Line->X + Column < Width; ++Column)
			{
				const uint8* From = &Line->Pixels[(static_cast<std::size_t>(Row) * Line->Width + Column) * 4];
				std::memcpy(&Rgba[(static_cast<std::size_t>(Line->Y + Row) * Width + Line->X + Column) * 4], From, 4);
			}
		}
		return true;
	}

	bool FSession::TestSubtitleLine(uint32_t MovieFrame, int Width, int Height, int& Line, int (&Rect)[4])
	{
		constexpr uint32_t Period = 60, First = 10, End = 50;
		if (MovieFrame % Period < First || MovieFrame % Period >= End || Width <= 64 || Height < 48)
		{
			return false;
		}
		Line = static_cast<int>(MovieFrame / Period);
		Rect[0] = 32;
		Rect[1] = Height - 48;
		Rect[2] = Width - 64;
		Rect[3] = 32;
		return true;
	}

	std::string FSession::DebugPlacements(int Count) const
	{
		std::string Out = Impl->MissLog;
		const FFieldFrame* Frame = Impl->Frame();
		if (Frame == nullptr)
		{
			return Out;
		}
		const FFieldScene& Scene = Impl->Field()->Drawing().Scene();
		const FAffine View = FAffine::From(Frame->View.View);
		char Line[256];
		for (std::size_t Object = 0; Object < Scene.Objects.size() && static_cast<int>(Object) < Count; ++Object)
		{
			const auto& Own = Frame->Scenery.Objects[Object].Exact.T;
			const auto& World = Frame->SceneryWorld[Object];
			const auto Through = Apply(View, static_cast<float>(World[0]), static_cast<float>(World[1]), static_cast<float>(World[2]));
			std::snprintf(Line, sizeof(Line), "obj %2zu model %2u actor %3u world (%6d %6d %6d) exact.T (%8.0f %8.0f %8.0f) view*world (%8.0f %8.0f %8.0f)\n",
				Object, Scene.Objects[Object].Model, Scene.Objects[Object].Actor, World[0], World[1], World[2], Own[0], Own[1], Own[2], Through[0],
				Through[1], Through[2]);
			Out += Line;
		}
		return Out;
	}

	std::array<float, 12> FSession::ViewTransform() const
	{
		std::array<float, 12> Out{1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
		const FFieldFrame* Frame = Impl->Frame();
		const FBattleShowFrame* Battle = Impl->BattleFrame();
		if (Frame == nullptr && Battle == nullptr)
		{
			return Out;
		}
		const FAffine View = Frame == nullptr ? FAffine::From(Battle->View) : Frame->bUnrounded ? Frame->UnroundedView : FAffine::From(Frame->View.View);
		// Godot = F * View with F = diag(1, -1, -1); the world keeps its own axes (y down) under it.
		const float Flip[3] = {1.0f, -1.0f, -1.0f};
		for (std::size_t Row = 0; Row < 3; ++Row)
		{
			for (std::size_t Column = 0; Column < 3; ++Column)
			{
				Out[Row * 3 + Column] = Flip[Row] * View.M[Row][Column] * ViewScale;
			}
			Out[9 + Row] = Flip[Row] * View.T[Row] * ViewScale;
		}
		return Out;
	}

	// The cheat panel. Every change goes through the game's own state (FGameState's typed members, the core's layout of its
	// records) and, where the game has one, its own routine; nothing is written that the game would not write itself.

	namespace
	{
		/** The name tables of the inventory's lists (as the menus name them: MenuShopList.cpp, MenuMainEquipList.cpp, MenuGearShopGoods.cpp). */
		constexpr std::array<int32, FGameState::InventoryListCount> ItemNameTables{22, 23, 17, 51, 50};
		/** The story flags' bit 15 (BattleResult.cpp, NormalExpRules): a member takes its share of EXP whole in both pools. */
		constexpr uint16 NormalExpRules = 0x8000;
		/** The most gold the game keeps (the field's AddGold, the battle's rewards). */
		constexpr uint32 MostGold = 9999999;
		/** The most of an item a slot holds (the field's GiveItem). */
		constexpr int MostOfAnItem = 99;
		constexpr uint8 MostLevel = 99;
		/** A combatant's status bit the battle's damage sets as it fells it (BattleResults.cpp, ApplyBattleResults). */
		constexpr uint16 KnockedOutStatus = 0x8000;
		/** The battle's share of a member's EXP between the pools, as the battle sets it for every member (BattlePartyStart.cpp, InitMember). */
		constexpr uint8 MemberExpShare = 5;
		constexpr uint8 NoGear = 0xFF;

		std::string Lowered(std::string Text)
		{
			for (char& C : Text)
			{
				C = static_cast<char>(std::tolower(static_cast<unsigned char>(C)));
			}
			return Text;
		}

		/** Codes of the game's text (a name table's entry, a name in the state) as text, its end code and what follows dropped. */
		std::string TextOf(std::span<const uint8> Codes)
		{
			std::string Text = MesTextOfCodes(Codes);
			while (!Text.empty() && (Text.back() == ' ' || Text.back() == '\n'))
			{
				Text.pop_back();
			}
			return Text;
		}

		/**
		 * A character's record as the battle reads it (FBattleCombatant::FromRecord over the record and its gear's, as a
		 * combatant's record is laid out: the character's 0xA4 bytes, then the gear's).
		 */
		FBattleCombatant CombatantOf(const FGameState& State, uint8 Character)
		{
			static_assert(GameStateLayout::CharacterSize == FBattleCombatant::CharacterRecordSize);
			std::array<uint8, FBattleCombatant::RecordSize> Record{};
			const std::span<const uint8> Block = State.Block();
			const std::size_t At = GameStateLayout::CharacterOffset(Character);
			std::copy_n(Block.begin() + static_cast<std::ptrdiff_t>(At), GameStateLayout::CharacterSize, Record.begin());
			const uint8 Gear = Record[GameStateLayout::Character::Gear];
			if (Gear < GameStateLayout::GearCount)
			{
				const std::size_t GearAt = GameStateLayout::GearOffset(Gear);
				std::copy_n(Block.begin() + static_cast<std::ptrdiff_t>(GearAt), GameStateLayout::GearSize, Record.begin() + FBattleCombatant::CharacterRecordSize);
			}
			return FBattleCombatant::FromRecord(Record);
		}

		/**
		 * EXP given as a won battle gives it, by the game's own routine (GiveBattleRewards, BattleResult.cpp): a battle of the
		 * members (NoCharacter for an empty slot) with one enemy felled that was worth Total. The routine does the rest as
		 * every won battle: the members share it (each its share in both pools under the normal rules, else half in each),
		 * every other character takes a reserve's three quarters of a third, the levels gained grow the stats by the disc's
		 * growth table, the skills a battle learns by level are learned, the AP per turn rises, the members' HP and EP are
		 * written back. The battle's context is one of no battle, holding what the routine reads: the members as their records
		 * are (no gear: the write-back of a gear's HP and fuel is left out), the rules' options of the player's settings, the
		 * rewards at the original's rate, random draws of a generator of its own (the game's own sequence is left as it was).
		 */
		std::string GiveExpAsBattle(FGameSession& Session, const std::array<uint8, FBattleContext::PartySlotCount>& Members, uint32 Total)
		{
			FGameState& State = Session.Game();
			const std::unique_ptr<FBattleContext> Context = std::make_unique<FBattleContext>();
			FPsxRandom Random(State.PlayTime() * 0x9E3779B9u + Total);
			Context->GameState = &State;
			Context->Random = &Random;
			Context->RuleOptions = Session.Settings().Fixes.BattleRules;
			uint8 First = FBattleContext::NoCharacter;
			for (const uint8 Character : Members)
			{
				First = First == FBattleContext::NoCharacter && Character < FGameState::CharacterCount ? Character : First;
			}
			if (First == FBattleContext::NoCharacter)
			{
				return "nobody to give EXP to";
			}
			for (std::size_t Slot = 0; Slot < Members.size(); ++Slot)
			{
				FBattleCombatant& Member = Context->Combatants[Slot];
				const uint8 Character = Members[Slot];
				if (Character >= FGameState::CharacterCount)
				{
					// An empty slot: as felled, so nothing is learned for it; its character (read by the Infinity attacks' levels) the first member's.
					Member.Character = First;
					Member.Status = KnockedOutStatus;
					continue;
				}
				Member = CombatantOf(State, Character);
				Member.Character = Character;
				Member.Status = 0;
				Member.BattleFlags = 0;
				Member.Gear = NoGear;
				Member.ExpShare = MemberExpShare;
				Member.EtherExpShare = MemberExpShare;
				Context->PartyCharacters[Slot] = Character;
				Context->InBattle[Slot] = true;
			}
			FBattleCombatant& Foe = Context->Combatants[FBattleContext::PartySlotCount];
			Foe.Status = KnockedOutStatus;
			Foe.ExpReward = Total;
			Context->InBattle[FBattleContext::PartySlotCount] = true;
			GiveBattleRewards(*Context, Session.BattleFiles().Growth);
			return Context->Fault == EBattleFault::None ? std::string{} : "the battle's result faulted";
		}

		/** The battle's end teaches Chu-Chu and Maria no Deathblows (BattleResult.cpp, LearnSkills: "Id > Maria || Id < ChuChu"). */
		constexpr uint8 ChuChuCharacter = 7;
		constexpr uint8 MariaCharacter = 8;
		/** A Deathblow's 7 thresholds (one a basic-attack counter) and its level in the growth table (BattleResult.cpp, Growth). */
		constexpr int DeathblowCounterCount = 7;
		constexpr std::size_t DeathblowLevelsAt = 0x100;
		/** The story flags' bit 14: the 7-AP tier open (BattleResult.cpp, LateTier). */
		constexpr uint16 UpperTierOpen = 0x4000;

		uint16 SkillsWord(const FGameState& State, uint8 Character, std::size_t Field)
		{
			return LittleEndian::ReadU16(State.Block(), GameStateLayout::LearnedSkillsOffsetOf(Character) + Field);
		}

		/** A character's Deathblows as the Skills screen lists them: every number its name table names (MenuMainSkills.cpp, DrawDeathblows). */
		std::vector<FCheatDeathblow> DeathblowsOf(const FGameSession& Session, uint8 Character)
		{
			std::vector<FCheatDeathblow> Out;
			const FGameState& State = Session.Game();
			const std::span<const uint8> Growth = Session.BattleFiles().Growth.Bytes();
			const std::size_t Record = static_cast<std::size_t>(Character) * CharacterSkills::GrowthRecordSize;
			for (int Number = 0; Number < CharacterSkills::DeathblowCount; ++Number)
			{
				FCheatDeathblow Deathblow;
				Deathblow.Number = Number;
				Deathblow.Name = TextOf(Session.Text().NameTables.String(Character, Number));
				if (Deathblow.Name.empty())
				{
					continue;
				}
				Deathblow.bLearned = IsDeathblowLearned(State, Character, Number);
				const std::size_t LevelAt = Record + DeathblowLevelsAt + static_cast<std::size_t>(Number);
				Deathblow.Level = LevelAt < Growth.size() ? Growth[LevelAt] : 0;
				Deathblow.Percent = static_cast<int>(DeathblowPercent(State, Character, Number, Growth));
				Deathblow.bUpperTier = Number >= CharacterSkills::FirstUpperTier;
				Deathblow.bTierOpen = !Deathblow.bUpperTier || (State.StoryFlags() & UpperTierOpen) != 0;
				// The pattern whose Fierce press finishes it (BattlePartyAttack.cpp, MatchPattern / PatternDeathblow): 0 Fierce, 2 Weak, 3 Strong.
				const FBattleProgramTables& Program = Session.BattleFiles().Program;
				for (int Pattern = 0; Pattern < FBattleProgramTables::PatternCount && Character < FBattleProgramTables::DeathblowListCount; ++Pattern)
				{
					if (Program.Deathblows[Character][static_cast<std::size_t>(Pattern)] != Number)
					{
						continue;
					}
					for (const uint8 Press : Program.Patterns[static_cast<std::size_t>(Pattern)])
					{
						Deathblow.Buttons += Press == 0 ? "F" : Press == 2 ? "W" : Press == 3 ? "S" : "";
					}
					Deathblow.Buttons += "F";
					break;
				}
				Out.push_back(std::move(Deathblow));
			}
			return Out;
		}

		/**
		 * Every Deathblow the battle's end would teach the character now, by the game's own routine (GiveBattleRewards ->
		 * LearnSkills -> LearnDeathblow, BattleResult.cpp), as if the character had practised each of its basic attacks as far as
		 * the growth table asks: the character stands in a party slot of a battle won against nobody, its counters raised to
		 * the highest threshold of its Deathblows. The routine learns one Deathblow a battle (the first not yet learned whose
		 * level and thresholds are reached; none past the first whose level is too high; the 7-AP tier only once the story
		 * opens it), so the battle is repeated until it learns no more. With it come what that end works out from the learned
		 * skills: the gear Deathblows they unlock, the first ability the level reaches, the AP per turn a step. The character is
		 * in no party slot of the battle's own (its EXP is a reserve's share of nothing, 0; its record is not written back), so its
		 * EXP, HP, EP and practice counters are left as they are. Returns how many it learned.
		 */
		int LearnDeathblowsAsBattle(FGameSession& Session, uint8 Character, std::string& Error)
		{
			FGameState& State = Session.Game();
			const std::span<const uint8> Growth = Session.BattleFiles().Growth.Bytes();
			FBattleCombatant Practised = CombatantOf(State, Character);
			const std::size_t Record = static_cast<std::size_t>(Character) * CharacterSkills::GrowthRecordSize;
			for (int Number = 0; Number < CharacterSkills::DeathblowCount; ++Number)
			{
				for (int Counter = 0; Counter < DeathblowCounterCount; ++Counter)
				{
					const std::size_t At = Record + static_cast<std::size_t>(Number * DeathblowCounterCount + Counter) * 2;
					const uint16 Threshold = At + 2 <= Growth.size() ? LittleEndian::ReadU16(Growth, At) : uint16{0};
					uint16& Value = Practised.DeathblowCounters[static_cast<std::size_t>(Counter)];
					Value = std::max(Value, Threshold);
				}
			}
			Practised.Character = Character;
			Practised.Status = 0;
			Practised.BattleFlags = 0;
			Practised.Gear = NoGear;
			int Learned = 0;
			for (int Battle = 0; Battle < CharacterSkills::DeathblowCount; ++Battle)
			{
				const uint16 Before = SkillsWord(State, Character, GameStateLayout::Skills::Deathblows);
				const std::unique_ptr<FBattleContext> Context = std::make_unique<FBattleContext>();
				FPsxRandom Random(State.PlayTime() * 0x9E3779B9u + static_cast<uint32>(Battle));
				Context->GameState = &State;
				Context->Random = &Random;
				Context->RuleOptions = Session.Settings().Fixes.BattleRules;
				Context->Combatants[0] = Practised;
				for (std::size_t Slot = 1; Slot < FBattleContext::PartySlotCount; ++Slot)
				{
					// The other slots as felled (nothing learned for them), their character the same (the Infinity attacks' levels).
					Context->Combatants[Slot].Character = Character;
					Context->Combatants[Slot].Status = KnockedOutStatus;
				}
				GiveBattleRewards(*Context, Session.BattleFiles().Growth);
				if (Context->Fault != EBattleFault::None)
				{
					Error = "the battle's result faulted";
					return Learned;
				}
				const uint16 After = SkillsWord(State, Character, GameStateLayout::Skills::Deathblows);
				if (After == Before)
				{
					break;
				}
				Learned += std::popcount(static_cast<uint16>(After & ~Before));
			}
			return Learned;
		}

		/** A number from text; false when it is none. */
		bool NumberOf(const std::string& Text, int64_t& Value)
		{
			if (Text.empty())
			{
				return false;
			}
			char* End = nullptr;
			Value = std::strtoll(Text.c_str(), &End, 10);
			return End != nullptr && *End == '\0';
		}
	}

	FCheatState FSession::CheatState() const
	{
		const FImpl& I = *Impl;
		FCheatState Out;
		Out.bEncountersOff = I.bEncountersOff;
		Out.Turbo = I.Turbo;
		if (!I.Session || !I.Loop || I.bObserved)
		{
			return Out;
		}
		const FGameState& State = I.Session->Game();
		Out.Program = static_cast<int>(I.Loop->Program());
		const bool bProgram = I.Loop->Stage() == EGameLoopStage::Program;
		Out.bCanEdit = bProgram && (I.Loop->Program() == EGameProgram::Field || I.Loop->Program() == EGameProgram::WorldMap);
		Out.bInBattle = bProgram && IsBattleFought(*I.Loop);
		if (Out.bInBattle)
		{
			const FBattleContext& Context = I.Loop->Battle()->Runtime().Context();
			for (std::size_t Slot = FBattleContext::PartySlotCount; Slot < FBattleContext::SlotCount; ++Slot)
			{
				const bool bShown = Context.InBattle[Slot] && Context.Slots[Slot].Presence == 0 && !Context.Escaped[Slot - FBattleContext::PartySlotCount];
				const uint16 Status = Context.Slots[Slot].InGear != 0 ? Context.Combatants[Slot].GearPart.Status : Context.Combatants[Slot].Status;
				Out.EnemiesLeft += bShown && (Status & 0xC000) == 0 ? 1 : 0;
			}
			Out.bCanWin = Context.End == BattleEnd::Running && Out.EnemiesLeft > 0;
			Out.Acting = Context.Party.Actor;
			Out.MenuState = Context.Party.MenuState;
			Out.MenuDepth = Context.Party.Depth;
			{
				const FBattleEventWork& Event = Context.Event;
				const std::size_t Self = Event.Run.Actor;
				int Code = -1, At = -1, Wait = 0;
				if (Self < Event.Records.size() && Event.Records[Self].Running < Event.Records[Self].Pcs.size())
				{
					At = Event.Records[Self].Pcs[Event.Records[Self].Running];
					Wait = Event.Records[Self].WaitCount;
					const std::size_t Offset = Event.CodeOffset + static_cast<std::size_t>(At);
					Code = Offset < Event.Script.size() ? Event.Script[Offset] : -1;
				}
				char Line[256];
				std::snprintf(Line, sizeof(Line), "end %d story %d done %d ended %d actors %d; turn %d pc %d actor %d; script routine %d pc %d actor %d at %x code %02x wait %d message %d key %d; event %d played %d",
					static_cast<int>(Context.End), Context.bEventBattle ? 1 : 0, Event.bDone ? 1 : 0, Event.Requests.bEndedBattle ? 1 : 0, static_cast<int>(Event.ActorCount),
					Context.Turn.bRunning ? 1 : 0, static_cast<int>(Context.Turn.Pc), static_cast<int>(Context.TurnActor), static_cast<int>(Event.Run.Routine), static_cast<int>(Event.Run.Pc),
					static_cast<int>(Self), At, Code & 0xFF, Wait, Event.bMessageShown ? 1 : 0, Event.bKeyWait ? 1 : 0, static_cast<int>(Context.Party.Event), Context.bActionsPlayed ? 1 : 0);
				Out.Where = Line;
			}
			Out.Buttons = Context.Party.ButtonCount;
			Out.ApLeft = Context.Party.ApLeft;
			for (std::size_t Slot = FBattleContext::PartySlotCount; Slot < FBattleContext::SlotCount; ++Slot)
			{
				const FBattleCombatant& Enemy = Context.Combatants[Slot];
				Out.EnemyHp.push_back(!Context.InBattle[Slot] ? -1 : Context.Slots[Slot].InGear != 0 ? static_cast<int>(Enemy.GearPart.Hp) : static_cast<int>(Enemy.Hp));
			}
		}
		Out.Gold = State.Gold();
		for (const uint8 Character : State.Party())
		{
			if (Character >= FGameState::CharacterCount)
			{
				continue;
			}
			const FBattleCombatant Record = CombatantOf(State, Character);
			FCheatHero Hero;
			Hero.Character = Character;
			Hero.Name = TextOf(State.Name(Character));
			Hero.Level = Record.Level;
			Hero.EtherLevel = Record.EtherLevel;
			Hero.Exp = Record.Exp;
			Hero.EtherExp = Record.EtherExp;
			Hero.ExpToNext = Record.ExpToNext;
			Hero.EtherExpToNext = Record.EtherExpToNext;
			Hero.Hp = Record.Hp;
			Hero.MaxHp = Record.MaxHp;
			Hero.Ep = Record.Ep;
			Hero.MaxEp = Record.MaxEp;
			Hero.Attack = Record.Attack;
			Hero.Defense = Record.Defense;
			Hero.Agility = Record.Agility;
			Hero.Ether = Record.Ether;
			Hero.EtherDefense = Record.EtherDefense;
			Hero.Hit = Record.Hit;
			Hero.Evade = Record.Evade;
			Hero.Deathblows = DeathblowsOf(*I.Session, Character);
			Hero.GearDeathblows = SkillsWord(State, Character, GameStateLayout::Skills::GearDeathblows);
			Hero.ApPerTurn = State.Block()[GameStateLayout::LearnedSkillsOffsetOf(Character) + GameStateLayout::Skills::ApPerTurn];
			if (Record.Gear < GameStateLayout::GearCount)
			{
				Hero.Gear = Record.Gear;
				Hero.GearName = TextOf(State.Name(FGameState::CharacterCount + Record.Gear));
				Hero.GearHp = State.GearHp(Record.Gear).value_or(0);
				Hero.GearMaxHp = State.GearMaxHp(Record.Gear).value_or(0);
				Hero.Fuel = Record.GearPart.Fuel;
				Hero.MaxFuel = Record.GearPart.MaxFuel;
			}
			Out.Party.push_back(std::move(Hero));
		}
		Out.Items = CheatItems(0, true);
		return Out;
	}

	std::vector<FCheatItem> FSession::CheatItems(int List, bool bHeldOnly) const
	{
		const FImpl& I = *Impl;
		std::vector<FCheatItem> Out;
		if (!I.Session || List < 0 || List >= FGameState::InventoryListCount)
		{
			return Out;
		}
		FGameState& State = I.Session->Game();
		const std::span<uint8> Counts = State.InventoryCounts(List);
		const std::span<uint8> Items = State.InventoryItems(List);
		const FMesNameTables& Names = I.Session->Text().NameTables;
		const auto HeldOf = [&](int Id) {
			int Held = 0;
			for (std::size_t Slot = 0; Slot < Counts.size(); ++Slot)
			{
				Held += Items[Slot] == Id ? Counts[Slot] : 0;
			}
			return Held;
		};
		if (bHeldOnly)
		{
			for (std::size_t Slot = 0; Slot < Counts.size(); ++Slot)
			{
				if (Counts[Slot] != 0 && Items[Slot] != 0 && Items[Slot] != FGameState::EmptySlot)
				{
					Out.push_back({Items[Slot], TextOf(Names.String(ItemNameTables[static_cast<std::size_t>(List)], Items[Slot])), Counts[Slot]});
				}
			}
			return Out;
		}
		// Every number the disc's name table names (0 is "none" in every list, FFh an emptied slot).
		for (int Id = 1; Id < 0xFF; ++Id)
		{
			std::string Name = TextOf(Names.String(ItemNameTables[static_cast<std::size_t>(List)], Id));
			if (!Name.empty())
			{
				Out.push_back({Id, std::move(Name), HeldOf(Id)});
			}
		}
		return Out;
	}

	std::string FSession::Cheat(const std::string& Command)
	{
		FImpl& I = *Impl;
		std::vector<std::string> Words;
		for (std::size_t From = 0; From <= Command.size();)
		{
			const std::size_t To = std::min(Command.find(':', From), Command.size());
			Words.push_back(Lowered(Command.substr(From, To - From)));
			From = To + 1;
		}
		const std::string& Verb = Words[0];
		const auto Word = [&](std::size_t At) { return At < Words.size() ? Words[At] : std::string{}; };
		if (Verb == "turbo")
		{
			int64_t Rate = 1;
			if (!NumberOf(Word(1), Rate))
			{
				return "turbo:N";
			}
			SetTurbo(static_cast<int>(Rate));
			return {};
		}
		if (Verb == "showcase")
		{
			// Not a cheat: nothing of the game changes, pictures are drawn into the scene. No signature: off.
			I.Showcase = {};
			for (std::size_t At = 1; At < Words.size(); ++At)
			{
				const unsigned long long Signature = std::strtoull(Words[At].c_str(), nullptr, 16);
				if (Signature != 0)
				{
					I.Showcase.Signatures.push_back(static_cast<uint64>(Signature));
				}
			}
			I.Showcase.bPlace = !I.Showcase.Signatures.empty();
			return {};
		}
		if (!I.Session || !I.Loop || I.bObserved)
		{
			return "no game running";
		}
		// A replay from F6's state cannot repeat a cheat: counted (asked for, done or not) for the report to say so.
		++I.CheatsSince;
		FGameSession& Session = *I.Session;
		FGameState& State = Session.Game();
		if (Verb == "encounters")
		{
			// Weltall's own setting (its menu's Encounters: None): the field and the world map follow it from their next tick.
			I.bEncountersOff = Word(1) == "0" || Word(1) == "off";
			FPlayerSettings Settings = Session.Settings();
			Settings.Balance.Encounters = I.bEncountersOff ? EEncounterRate::None : EEncounterRate::Original;
			Session.SetSettings(Settings);
			return {};
		}
		if (Verb == "tour_next")
		{
			// The battle review (XENO_TOUR_MANUAL): this battle won as F4 wins it; the next record's battle is already
			// chained (FImpl::FTour), and the tour asks for the win again until the battle takes it.
			if (!I.Tour.bManual)
			{
				return "not in the battle review";
			}
			if (I.Tour.Fighting < 0 || I.Tour.bChained)
			{
				return "the next battle is on its way";
			}
			const std::string Won = Cheat("win");
			if (!Won.empty() && Won.find("already decided") == std::string::npos && Won.find("goes on") == std::string::npos)
			{
				return Won;
			}
			I.Tour.bChained = true;
			I.Tour.bWon = Won.empty() || Won.find("already decided") != std::string::npos;
			I.Tour.SinceChain = 0;
			return I.Tour.Pending < 0 ? "the last record: the review ends after this battle" : std::string{};
		}
		const FCheatState Now = CheatState();
		if (Verb == "win")
		{
			if (!Now.bCanWin)
			{
				return Now.bInBattle ? "the battle's end is already decided" : "not in a battle";
			}
			// Not over an open list, a target's choice or Billy's ammunition window (25.12.2026, DEBUG.md 20): the game itself
			// never ends a battle there. A list then takes no press any more (each reads as Over) and stays for good; the
			// ammunition's work is freed while its window is still the list shown, and the HUD stops the game (ListNotMade).
			// The shell closes the menu (Cancel) and asks again.
			if (const auto& Menu = I.Loop->Battle()->Runtime().Context().Party; true)
			{
				bool bOpen = Menu.bAmmunitionShown || Menu.ListWindow != 0;
				// The attack mode too (on foot 5 and 100, in a gear 19h and 65h): its playback has begun, and only Cancel or the
				// attack carried out ends it (25.12.2026, DEBUG.md 23: Chu-Chu's story battle never ended).
				bOpen = bOpen || (Menu.Depth > 0 && (Menu.MenuState == 5 || Menu.MenuState == 100 || Menu.MenuState == 0x19 || Menu.MenuState == 0x65));
				for (std::size_t At = 0; At < Menu.Depth && At < Menu.Routines.size(); ++At)
				{
					const EBattlePartyRoutine Routine = Menu.Routines[At].Routine;
					bOpen = bOpen || (Routine >= EBattlePartyRoutine::ItemMenu && Routine <= EBattlePartyRoutine::StartAttack);
				}
				if (bOpen)
				{
					return "a battle menu is open";
				}
			}
			// The core gives the battle's context read-only; it is the program's own (not const), written as the battle's damage
			// writes a felled enemy (ApplyBattleResults: HP 0, the knocked-out bit; a gear's part likewise and the pilot's bit),
			// then the game's own end check (CheckBattleEnd) finds the battle won. The game then plays its victory: the rewards
			// (GiveBattleRewards: the enemies' EXP, gold and drops), the result screen, the return.
			FBattleContext& Context = const_cast<FBattleContext&>(I.Loop->Battle()->Runtime().Context());
			for (std::size_t Slot = FBattleContext::PartySlotCount; Slot < FBattleContext::SlotCount; ++Slot)
			{
				if (!Context.InBattle[Slot] || Context.Slots[Slot].Presence != 0 || Context.Escaped[Slot - FBattleContext::PartySlotCount])
				{
					continue;
				}
				FBattleCombatant& Enemy = Context.Combatants[Slot];
				if (Context.Slots[Slot].InGear != 0)
				{
					Enemy.GearPart.Hp = 0;
					Enemy.GearPart.Status |= KnockedOutStatus;
				}
				else
				{
					Enemy.Hp = 0;
				}
				Enemy.Status |= KnockedOutStatus;
			}
			CheckBattleEnd(Context);
			return Context.End == BattleEnd::Won ? std::string{} : "the battle goes on (an enemy reacts while knocked out)";
		}
		if (!Now.bCanEdit)
		{
			return "only on the field or the world map";
		}
		const auto HeroOf = [&](const std::string& Name) -> int {
			int64_t Number = -1;
			if (NumberOf(Name, Number))
			{
				return Number >= 0 && Number < FGameState::CharacterCount ? static_cast<int>(Number) : -1;
			}
			for (int Character = 0; Character < FGameState::CharacterCount; ++Character)
			{
				if (Lowered(TextOf(State.Name(Character))) == Name)
				{
					return Character;
				}
			}
			return -1;
		};
		if (Verb == "party")
		{
			// party:<hero>:<hero>:<hero> (14.12.2026: to look at any hero in a battle from any save - the user has none with
			// Elly in the party): the three slots' characters, each a name as the game shows it or a number (0 Fei, 1 Elly,
			// 2 Citan, 3 Bart, 4 Billy, 5 Rico, 6 Emeralda, 7 Chu-Chu, 8 Maria); "-" or nothing keeps a slot's character.
			// All on foot. The next battle is set up with them; the field's own figures change as a map loads.
			std::array<uint8, 3> Party = State.Party();
			for (std::size_t Slot = 0; Slot < 3; ++Slot)
			{
				const std::string Name = Word(Slot + 1);
				if (Name.empty() || Name == "-")
				{
					continue;
				}
				const int Hero = HeroOf(Name);
				if (Hero < 0)
				{
					return "party:<hero>:<hero>:<hero> (a name as the game shows it, or a number 0-8; - keeps the slot)";
				}
				Party[Slot] = static_cast<uint8>(Hero);
			}
			for (std::size_t Slot = 0; Slot < 3; ++Slot)
			{
				for (std::size_t Other = Slot + 1; Other < 3; ++Other)
				{
					if (Party[Slot] < FGameState::CharacterCount && Party[Slot] == Party[Other])
					{
						return "party: one character in two slots";
					}
				}
			}
			// A battle takes of the party only who has joined and is offered by the menus (BattleSetup.cpp, ChooseParty):
			// both marks are set for the three, or a hero the story has not brought yet is left out of the battle.
			uint16 Marks = 0;
			for (const uint8 Character : Party)
			{
				Marks |= Character < FGameState::CharacterCount ? static_cast<uint16>(1u << Character) : 0;
			}
			State.SetJoinedCharacters(static_cast<uint16>(State.JoinedCharacters() | Marks));
			State.SetMenuCharacters(static_cast<uint16>(State.MenuCharacters() | Marks));
			State.SetParty(Party);
			for (int Slot = 0; Slot < 3; ++Slot)
			{
				State.SetPartySlotInGear(Slot, 0);
			}
			if (FFieldProgram* Running = I.Loop ? I.Loop->Field() : nullptr)
			{
				// The field keeps the party itself and writes it into the game's state every frame
				// (FieldFrameVariables.cpp, UpdateFieldFrameVariables): without this the next frame put the old party back.
				Running->Runtime().Context().PartyCharacters = Party;
			}
			return {};
		}
		int64_t Amount = 0;
		if (Verb == "money" || Verb == "money+")
		{
			if (!NumberOf(Word(1), Amount) || Amount < 0)
			{
				return Verb + ":N";
			}
			// The game's gold, capped where the game caps it.
			const int64_t Gold = Verb == "money" ? Amount : static_cast<int64_t>(State.Gold()) + Amount;
			State.SetGold(static_cast<uint32>(std::min<int64_t>(Gold, MostGold)));
			return {};
		}
		if (Verb == "exp" || Verb == "level")
		{
			if (!NumberOf(Word(2), Amount) || Amount <= 0)
			{
				return Verb + ":<hero>:N";
			}
			if (Verb == "exp" && Word(1) == "party")
			{
				// The party's battle: the members share it as the game shares a battle's EXP.
				std::array<uint8, FBattleContext::PartySlotCount> Members{};
				const std::array<uint8, 3> Party = State.Party();
				for (std::size_t Slot = 0; Slot < Members.size(); ++Slot)
				{
					Members[Slot] = Party[Slot] < FGameState::CharacterCount ? Party[Slot] : FBattleContext::NoCharacter;
				}
				return GiveExpAsBattle(Session, Members, static_cast<uint32>(std::min<int64_t>(Amount, 0x7FFFFFFF)));
			}
			const int Hero = HeroOf(Word(1));
			if (Hero < 0)
			{
				return "no such hero: " + Word(1);
			}
			const std::array<uint8, FBattleContext::PartySlotCount> Alone{static_cast<uint8>(Hero), FBattleContext::NoCharacter, FBattleContext::NoCharacter};
			if (Verb == "exp")
			{
				// The hero's battle alone: the whole of it the hero's.
				return GiveExpAsBattle(Session, Alone, static_cast<uint32>(std::min<int64_t>(Amount, 0x7FFFFFFF)));
			}
			// A level at a time: the hero alone in a battle worth what the record says is left to the next level (twice that
			// where the rules share EXP between the pools).
			for (int64_t Level = 0; Level < Amount; ++Level)
			{
				const FBattleCombatant Before = CombatantOf(State, static_cast<uint8>(Hero));
				if (Before.Level >= MostLevel)
				{
					return Level == 0 ? "already at the last level" : std::string{};
				}
				const uint32 Left = std::max<uint32>(Before.ExpToNext, 1);
				const uint32 Total = (State.StoryFlags() & NormalExpRules) != 0 ? Left : Left * 2;
				if (std::string Error = GiveExpAsBattle(Session, Alone, Total); !Error.empty())
				{
					return Error;
				}
				if (CombatantOf(State, static_cast<uint8>(Hero)).Level <= Before.Level)
				{
					return "the level did not rise";
				}
			}
			return {};
		}
		if (Verb == "fill")
		{
			// HP and EP back to their highest, as the field's FE DB (RestoreCharacter) does it.
			for (const uint8 Character : State.Party())
			{
				if (Character >= FGameState::CharacterCount || (Word(1) != "party" && HeroOf(Word(1)) != Character))
				{
					continue;
				}
				using EPoints = FGameState::ECharacterPoints;
				State.SetCharacterPoints(Character, EPoints::Hp, State.CharacterPoints(Character, EPoints::MaxHp));
				State.SetCharacterPoints(Character, EPoints::Ep, State.CharacterPoints(Character, EPoints::MaxEp));
			}
			return {};
		}
		if (Verb == "deathblows")
		{
			// Every Deathblow the game's own learning routine teaches the character now (LearnDeathblowsAsBattle says how).
			std::string Error;
			int Learned = 0;
			bool bAny = false;
			for (const uint8 Character : State.Party())
			{
				if (Character >= FGameState::CharacterCount || (Word(1) != "party" && HeroOf(Word(1)) != Character))
				{
					continue;
				}
				bAny = true;
				if (Character == ChuChuCharacter || Character == MariaCharacter)
				{
					continue;
				}
				Learned += LearnDeathblowsAsBattle(Session, Character, Error);
				if (!Error.empty())
				{
					return Error;
				}
			}
			return !bAny ? "no such hero in the party: " + Word(1) : Learned == 0 ? "nothing more to learn now" : std::string{};
		}
		if (Verb == "gears")
		{
			// Every gear's HP and fuel to their highest: the game's own routine (the field's FE A4, FGameState::RestoreGears).
			State.RestoreGears();
			return {};
		}
		if (Verb == "item")
		{
			int64_t List = 0, Id = 0, Count = 0;
			if (!NumberOf(Word(1), List) || !NumberOf(Word(2), Id) || !NumberOf(Word(3), Count) || List < 0 || List >= FGameState::InventoryListCount || Id < 1
				|| Id >= 0xFF || Count < 0)
			{
				return "item:<list 0-4>:<id>:<count>";
			}
			// As the field's GiveItem (8C) finds a place: the slot holding the item, else the first free one (a full list takes
			// nothing); at most 99. None left: the slot emptied as the game's TakeItem leaves it (its item FFh).
			const std::span<uint8> Counts = State.InventoryCounts(static_cast<int32>(List));
			const std::span<uint8> Items = State.InventoryItems(static_cast<int32>(List));
			std::ptrdiff_t Slot = -1;
			for (std::size_t At = 0; At < Counts.size() && Slot < 0; ++At)
			{
				Slot = Items[At] == Id && Counts[At] != 0 ? static_cast<std::ptrdiff_t>(At) : -1;
			}
			if (Slot < 0 && Count == 0)
			{
				return {};
			}
			for (std::size_t At = 0; At < Counts.size() && Slot < 0; ++At)
			{
				Slot = Counts[At] == 0 || Items[At] == 0 ? static_cast<std::ptrdiff_t>(At) : -1;
			}
			if (Slot < 0)
			{
				return "the list is full";
			}
			Items[static_cast<std::size_t>(Slot)] = Count == 0 ? FGameState::EmptySlot : static_cast<uint8>(Id);
			Counts[static_cast<std::size_t>(Slot)] = static_cast<uint8>(std::min<int64_t>(Count, MostOfAnItem));
			return {};
		}
		return "unknown cheat: " + Command;
	}

	void FSession::SetTurbo(int Rate)
	{
		Impl->Turbo = std::clamp(Rate, 1, 8);
	}

	int FSession::GamePace() const
	{
		const FImpl& I = *Impl;
		if (I.Turbo <= 1 || !I.Session || !I.Loop)
		{
			return 1;
		}
		// Where Weltall's own fast-forward runs (GamePace.cpp): a battle being fought, or the field or the world map ticking
		// (not paused, not in a menu or its shade, not the title); movies, menus and the result screen keep the game's pace.
		FPlayerSettings Settings = I.Session->Settings();
		Settings.Balance.bExplorationFastForward = true;
		return IsBattleFought(*I.Loop) || CanFastForwardExploration(*I.Loop, Settings) ? I.Turbo : 1;
	}

	int FSession::ProgramRuns() const
	{
		return Impl->Loop ? Impl->Loop->ProgramRuns() : 0;
	}

	void FSession::SetPaletteHold(bool bOn)
	{
		Impl->bPaletteHold = bOn;
	}

	bool FSession::PaletteHold() const
	{
		return Impl->bPaletteHold;
	}

	void FSession::SetBattleFlashes(int Level)
	{
		Impl->BattleFlashes = std::clamp(Level, 0, 2);
	}

	int FSession::BattleFlashes() const
	{
		return Impl->BattleFlashes;
	}
}
