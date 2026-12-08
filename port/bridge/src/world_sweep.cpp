// The world map entered directly, headless: each era of disc 1 at every arrival of its playable scene, and each cutscene
// scene, as Weltall's sorting audit enters them (Tests/Tools/SortingAudit.cpp: EraStarts, the playable scene 1; its world
// map run: the story at the era's first value, the place 400h at the arrival). Per entry: power on again, enter, run the
// frames with no buttons, build the world and the 2D layer after every 30th frame and after the last; one CSV row: the
// core's error (if it stopped), the program at the end, the polygons by layer, the pack's tallies (sums over the builds).
// Usage: world_sweep <Games folder> <pack folder|-> <out.csv> [frames=150]
// XENO_TRANSLATION=<image>: the translation's disc (FSession::Open).
// XENO_WORLD_DUMP=<folder>: each scene's ground written once (the session's FWorldDump, for tools/world_ground.py); the
// pack's pictures are then read here (XBC7 inflated and decoded, as the bridge's own reader does) so the dumped pages
// are the pictures the bridge shows. Frames 30 are enough (the dump is taken at the first build).

#include "xeno_session.h"
#include "xeno_pack_zip.h"
#include "../third_party/bc7decomp/bc7decomp.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

namespace
{
	/** The builds: every 30th frame and the last (XENO_BUILD_EVERY=<n>: every n-th instead, for the palette counts' finer steps). */
	const int BuildEvery = std::getenv("XENO_BUILD_EVERY") != nullptr && std::atoi(std::getenv("XENO_BUILD_EVERY")) > 0 ? std::atoi(std::getenv("XENO_BUILD_EVERY")) : 30;
	/** The story values eras 1 to 8 begin at (SortingAudit.cpp, EraStarts); era 8 plays on disc 2, which is not here. */
	constexpr std::array<int, 7> EraStarts = {24, 54, 135, 149, 186, 198, 204};
	constexpr int PlayableScene = 1;
	/** The world map's cutscene scenes (FWorldMapRuntime: 8-18). */
	constexpr int FirstCutscene = 8, LastCutscene = 18;

	std::string Field(const std::string& Text)
	{
		std::string Out = "\"";
		for (const char Letter : Text)
		{
			Out += Letter == '"' ? std::string("\"\"") : Letter == '\n' || Letter == '\r' ? std::string(" ") : std::string(1, Letter);
		}
		return Out + "\"";
	}

	struct FEntry
	{
		std::string Place;
		int Story = 0, Scene = 0, Entrance = 0;
	};

	/**
	 * A zlib stream inflated (RFC 1950 and 1951: stored, fixed and dynamic Huffman blocks), as zlib's puff reads it: the
	 * Huffman codes decoded a bit at a time. Without Godot the headless tools have no inflate of their own.
	 */
	class FInflate
	{
	public:
		static bool Run(const uint8_t* In, std::size_t Size, std::vector<uint8_t>& Out)
		{
			// The zlib header: deflate, no preset dictionary.
			if (Size < 2 || (In[0] & 0x0F) != 8 || (In[1] & 0x20) != 0)
			{
				return false;
			}
			FInflate State(In + 2, Size - 2, Out);
			int Last = 0;
			do
			{
				Last = State.Bits(1);
				const int Type = State.Bits(2);
				const bool bDone = Type == 0 ? State.Stored() : Type == 1 ? State.Fixed() : Type == 2 ? State.Dynamic() : false;
				if (!bDone || State.bBroken)
				{
					return false;
				}
			} while (Last == 0);
			return true;
		}

	private:
		struct FHuffman
		{
			std::array<int16_t, 16> Count{};
			std::array<int16_t, 288> Symbol{};
		};

		FInflate(const uint8_t* InBytes, std::size_t InSize, std::vector<uint8_t>& InOut) : Bytes(InBytes), Size(InSize), Out(InOut) {}

		int Bits(int Need)
		{
			uint32_t Value = Buffer;
			while (Count < Need)
			{
				if (At >= Size)
				{
					bBroken = true;
					return 0;
				}
				Value |= static_cast<uint32_t>(Bytes[At++]) << Count;
				Count += 8;
			}
			Buffer = Value >> Need;
			Count -= Need;
			return static_cast<int>(Value & ((1u << Need) - 1));
		}

		bool Stored()
		{
			Buffer = 0;
			Count = 0;
			if (At + 4 > Size)
			{
				return false;
			}
			const unsigned Length = Bytes[At] | Bytes[At + 1] << 8;
			const unsigned Complement = Bytes[At + 2] | Bytes[At + 3] << 8;
			At += 4;
			if (Length != (~Complement & 0xFFFF) || At + Length > Size)
			{
				return false;
			}
			Out.insert(Out.end(), Bytes + At, Bytes + At + Length);
			At += Length;
			return true;
		}

		static void Build(FHuffman& Code, const int16_t* Lengths, int Symbols)
		{
			Code.Count.fill(0);
			for (int Symbol = 0; Symbol < Symbols; ++Symbol)
			{
				++Code.Count[static_cast<std::size_t>(Lengths[Symbol])];
			}
			std::array<int16_t, 16> Offsets{};
			for (std::size_t Length = 1; Length < 15; ++Length)
			{
				Offsets[Length + 1] = static_cast<int16_t>(Offsets[Length] + Code.Count[Length]);
			}
			for (int Symbol = 0; Symbol < Symbols; ++Symbol)
			{
				if (Lengths[Symbol] != 0)
				{
					Code.Symbol[static_cast<std::size_t>(Offsets[static_cast<std::size_t>(Lengths[Symbol])]++)] = static_cast<int16_t>(Symbol);
				}
			}
		}

		int Decode(const FHuffman& Code)
		{
			int Value = 0, First = 0, Index = 0;
			for (std::size_t Length = 1; Length < 16; ++Length)
			{
				Value |= Bits(1);
				const int InLength = Code.Count[Length];
				if (Value - InLength < First)
				{
					return Code.Symbol[static_cast<std::size_t>(Index + (Value - First))];
				}
				Index += InLength;
				First += InLength;
				First <<= 1;
				Value <<= 1;
				if (bBroken)
				{
					return -1;
				}
			}
			bBroken = true;
			return -1;
		}

		bool Codes(const FHuffman& Lengths, const FHuffman& Distances)
		{
			static constexpr int16_t LengthBase[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
			static constexpr int16_t LengthExtra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
			static constexpr int16_t DistanceBase[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073,
				4097, 6145, 8193, 12289, 16385, 24577};
			static constexpr int16_t DistanceExtra[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
			for (;;)
			{
				int Symbol = Decode(Lengths);
				if (Symbol < 0)
				{
					return false;
				}
				if (Symbol < 256)
				{
					Out.push_back(static_cast<uint8_t>(Symbol));
					continue;
				}
				if (Symbol == 256)
				{
					return true;
				}
				Symbol -= 257;
				if (Symbol >= 29)
				{
					return false;
				}
				const int Length = LengthBase[Symbol] + Bits(LengthExtra[Symbol]);
				const int Far = Decode(Distances);
				if (Far < 0 || Far >= 30)
				{
					return false;
				}
				const std::size_t Distance = static_cast<std::size_t>(DistanceBase[Far] + Bits(DistanceExtra[Far]));
				if (Distance > Out.size() || bBroken)
				{
					return false;
				}
				for (int Copied = 0; Copied < Length; ++Copied)
				{
					Out.push_back(Out[Out.size() - Distance]);
				}
			}
		}

		bool Fixed()
		{
			std::array<int16_t, 320> Lengths{};
			for (int Symbol = 0; Symbol < 288; ++Symbol)
			{
				Lengths[static_cast<std::size_t>(Symbol)] = static_cast<int16_t>(Symbol < 144 ? 8 : Symbol < 256 ? 9 : Symbol < 280 ? 7 : 8);
			}
			FHuffman Literal, Distance;
			Build(Literal, Lengths.data(), 288);
			for (std::size_t Symbol = 0; Symbol < 30; ++Symbol)
			{
				Lengths[Symbol] = 5;
			}
			Build(Distance, Lengths.data(), 30);
			return Codes(Literal, Distance);
		}

		bool Dynamic()
		{
			static constexpr int Order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
			const int Literals = Bits(5) + 257, Distances = Bits(5) + 1, CodeLengths = Bits(4) + 4;
			if (Literals > 286 || Distances > 30)
			{
				return false;
			}
			std::array<int16_t, 320> Lengths{};
			for (int Index = 0; Index < CodeLengths; ++Index)
			{
				Lengths[static_cast<std::size_t>(Order[Index])] = static_cast<int16_t>(Bits(3));
			}
			FHuffman LengthCode;
			Build(LengthCode, Lengths.data(), 19);
			int Index = 0;
			while (Index < Literals + Distances)
			{
				int Symbol = Decode(LengthCode);
				if (Symbol < 0)
				{
					return false;
				}
				if (Symbol < 16)
				{
					Lengths[static_cast<std::size_t>(Index++)] = static_cast<int16_t>(Symbol);
					continue;
				}
				int16_t Repeated = 0;
				int Times = 0;
				if (Symbol == 16)
				{
					if (Index == 0)
					{
						return false;
					}
					Repeated = Lengths[static_cast<std::size_t>(Index - 1)];
					Times = 3 + Bits(2);
				}
				else
				{
					Times = Symbol == 17 ? 3 + Bits(3) : 11 + Bits(7);
				}
				if (Index + Times > Literals + Distances)
				{
					return false;
				}
				while (Times-- > 0)
				{
					Lengths[static_cast<std::size_t>(Index++)] = Repeated;
				}
			}
			FHuffman Literal, Distance;
			Build(Literal, Lengths.data(), Literals);
			Build(Distance, Lengths.data() + Literals, Distances);
			return Codes(Literal, Distance);
		}

		const uint8_t* Bytes;
		std::size_t Size;
		std::size_t At = 0;
		uint32_t Buffer = 0;
		int Count = 0;
		std::vector<uint8_t>& Out;
		bool bBroken = false;
	};

	/** The pictures the dump's pages asked for, and those that could not be read. */
	int PicturesRead = 0, PicturesFailed = 0;

	/** A pack picture from the pack's zip: XBC7 (32 bytes: magic, version, width, height, levels, -, raw size, flags; bit 0 zlib), level 0. */
	bool ReadPackPicture(const std::string& Path, std::vector<uint8_t>& Rgba, int& Width, int& Height)
	{
		std::vector<uint8_t> Data;
		bool bInZip = false;
		const auto U32 = [&Data](std::size_t At) { return static_cast<uint32_t>(Data[At] | Data[At + 1] << 8 | Data[At + 2] << 16 | Data[At + 3] << 24); };
		if (!Xeno::ReadPackZipFile(Path, Data, bInZip) || Data.size() < 32 || std::memcmp(Data.data(), "XBC7", 4) != 0)
		{
			++PicturesFailed;
			std::fprintf(stderr, "picture unreadable: %s\n", Path.c_str());
			return false;
		}
		Width = static_cast<int>(U32(8));
		Height = static_cast<int>(U32(12));
		std::vector<uint8_t> Raw;
		if ((U32(28) & 1) != 0)
		{
			Raw.reserve(U32(24));
			if (!FInflate::Run(Data.data() + 32, Data.size() - 32, Raw))
			{
				++PicturesFailed;
				std::fprintf(stderr, "picture not inflated: %s\n", Path.c_str());
				return false;
			}
		}
		else
		{
			Raw.assign(Data.begin() + 32, Data.end());
		}
		const int BlocksWide = (Width + 3) / 4, BlocksHigh = (Height + 3) / 4;
		if (Raw.size() < static_cast<std::size_t>(BlocksWide) * BlocksHigh * 16)
		{
			++PicturesFailed;
			return false;
		}
		Rgba.assign(static_cast<std::size_t>(Width) * Height * 4, 0);
		bc7decomp::color_rgba Block[16];
		for (int By = 0; By < BlocksHigh; ++By)
		{
			for (int Bx = 0; Bx < BlocksWide; ++Bx)
			{
				bc7decomp::unpack_bc7(Raw.data() + (static_cast<std::size_t>(By) * BlocksWide + Bx) * 16, Block);
				for (int Texel = 0; Texel < 16; ++Texel)
				{
					const int X = Bx * 4 + (Texel & 3), Y = By * 4 + (Texel >> 2);
					if (X < Width && Y < Height)
					{
						std::memcpy(&Rgba[(static_cast<std::size_t>(Y) * Width + X) * 4], Block[Texel].m_comps, 4);
					}
				}
			}
		}
		++PicturesRead;
		return true;
	}
}

int main(int Argc, char** Argv)
{
	if (Argc < 4)
	{
		std::fprintf(stderr, "usage: world_sweep <Games folder> <pack folder|-> <out.csv> [frames=150]\n");
		return 2;
	}
	const int Frames = Argc > 4 ? std::atoi(Argv[4]) : 150;
	Xeno::FSession Session;
	const char* Translation = std::getenv("XENO_TRANSLATION");
	const std::string Opened = Session.Open(Argv[1], Translation != nullptr ? Translation : "");
	if (!Opened.empty())
	{
		std::fprintf(stderr, "open: %s\n", Opened.c_str());
		return 1;
	}
	if (std::getenv("XENO_WORLD_DUMP") != nullptr)
	{
		Session.SetPictureReader(ReadPackPicture);
	}
	if (std::string(Argv[2]) != "-")
	{
		const std::string Pack = Session.SetPack(Argv[2]);
		std::printf("pack: '%s' %d pictures\n", Pack.c_str(), Session.PackPictures());
	}
	// The eras' arrivals, read from each era's playable scene as it is entered.
	std::vector<FEntry> Entries;
	for (std::size_t Era = 0; Era < EraStarts.size(); ++Era)
	{
		Session.Restart();
		const std::string Entered = Session.EnterWorldMap(EraStarts[Era], PlayableScene, 0);
		const std::vector<int> Arrivals = Session.WorldMapArrivals();
		std::printf("era %zu story %d: '%s', %zu arrivals\n", Era + 1, EraStarts[Era], Entered.c_str(), Arrivals.size());
		for (const int Arrival : Arrivals)
		{
			Entries.push_back({"w" + std::to_string(Era + 1) + "." + std::to_string(Arrival), EraStarts[Era], PlayableScene, Arrival});
		}
		if (Arrivals.empty())
		{
			Entries.push_back({"w" + std::to_string(Era + 1) + ".-", EraStarts[Era], PlayableScene, 0});
		}
	}
	for (int Scene = FirstCutscene; Scene <= LastCutscene; ++Scene)
	{
		Entries.push_back({"c" + std::to_string(Scene), EraStarts[0], Scene, 0});
	}
	std::ofstream Out(Argv[3]);
	Out << "place,story,scene,entrance,enter_error,stopped_at,error,program_end,world_map_frames,polygons,terrain,sky,horizon,sprite,model,shadow,tree,cloud,"
		   "particle,gear,effect,one_sided_dropped,sprite_pieces,sprite_hd,scenery_hd,scenery_vram,animated,animated_hd,screen_textured,screen_hd,"
		   "x,y,z,builds\n";
	int Failed = 0;
	for (const FEntry& Entry : Entries)
	{
		Session.Restart();
		const std::string Entered = Session.EnterWorldMap(Entry.Story, Entry.Scene, Entry.Entrance);
		std::string Error;
		int StoppedAt = -1, MapFrames = 0, Builds = 0;
		std::array<long long, 11> Layers{};
		long long Polygons = 0, Dropped = 0, SpritePieces = 0, SpriteHd = 0, SceneryHd = 0, SceneryVram = 0, Animated = 0, AnimatedHd = 0;
		long long ScreenTextured = 0, ScreenHd = 0;
		// XENO_WORLD_GROUND: the terrain's triangles by the charts' path (FFrameInfo::WorldChart*), and the builds' time.
		long long ChartDrawn = 0, ChartDynamic = 0, ChartFailed = 0, ChartWaiting = 0;
		double BuildMs = 0.0;
		std::vector<Xeno::FSurface> World, Screen;
		Xeno::FFrameInfo Last;
		for (int Frame = 0; Entered.empty() && Frame < Frames; ++Frame)
		{
			Error = Session.Step(0, 128, 128, false);
			if (!Error.empty())
			{
				StoppedAt = Frame + 1;
				break;
			}
			Last = Session.Info();
			MapFrames += Last.bWorldMap && Last.bSceneDrawn ? 1 : 0;
			if ((Frame + 1) % BuildEvery == 0 || Frame + 1 == Frames)
			{
				const auto BuildStarted = std::chrono::steady_clock::now();
				Session.BuildWorld(World);
				BuildMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - BuildStarted).count();
				Session.BuildScreen(Screen);
				const Xeno::FFrameInfo Built = Session.Info();
				ChartDrawn += Built.WorldChartDrawn;
				ChartDynamic += Built.WorldChartDynamic;
				ChartFailed += Built.WorldChartFailed;
				ChartWaiting += Built.WorldChartWaiting;
				++Builds;
				Polygons += Built.MapPolygons;
				for (std::size_t Layer = 0; Layer < Layers.size(); ++Layer)
				{
					Layers[Layer] += Built.MapLayers[Layer];
				}
				Dropped += Built.MapOneSidedDropped;
				SpritePieces += Built.SpritePieces;
				SpriteHd += Built.SpriteHd;
				SceneryHd += Built.SceneryHd;
				SceneryVram += Built.SceneryVram;
				Animated += Built.MapAnimatedPieces;
				AnimatedHd += Built.MapAnimatedHd;
				ScreenTextured += Built.ScreenTextured;
				ScreenHd += Built.ScreenHd;
			}
		}
		Failed += !Entered.empty() || !Error.empty() ? 1 : 0;
		Out << Entry.Place << ',' << Entry.Story << ',' << Entry.Scene << ',' << Entry.Entrance << ',' << Field(Entered) << ',' << StoppedAt << ','
			<< Field(Error) << ',' << Last.Program << ',' << MapFrames << ',' << Polygons;
		for (const long long Count : Layers)
		{
			Out << ',' << Count;
		}
		Out << ',' << Dropped << ',' << SpritePieces << ',' << SpriteHd << ',' << SceneryHd << ',' << SceneryVram << ',' << Animated << ',' << AnimatedHd << ','
			<< ScreenTextured << ',' << ScreenHd << ',' << Last.LeaderPosition[0] << ',' << Last.LeaderPosition[1] << ',' << Last.LeaderPosition[2] << ',' << Builds
			<< '\n';
		Out.flush();
		std::printf("%s: enter '%s', %s%s, program %d, map frames %d, polygons %lld, terrain %lld; charts %lld, dynamic %lld, failed %lld, waiting %lld; "
					"world built %.2f ms on average\n", Entry.Place.c_str(), Entered.c_str(), Error.empty() ? "ran" : "stopped: ", Error.c_str(), Last.Program,
			MapFrames, Polygons, Layers[0], ChartDrawn, ChartDynamic, ChartFailed, ChartWaiting, Builds > 0 ? BuildMs / Builds : 0.0);
	}
	std::printf("entries %zu, failed %d\n", Entries.size(), Failed);
	if (std::getenv("XENO_WORLD_DUMP") != nullptr)
	{
		std::printf("world dump: pictures read %d, unreadable %d\n", PicturesRead, PicturesFailed);
	}
	return 0;
}
