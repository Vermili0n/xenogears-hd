// Every FE 5E (a sprite's blend) in the scripts of every field map of a disc: map, actor, the scripts that reach it, its value,
// and whether the actor's first script runs onto it with no test before it. Usage: blend_sweep <image .cue/.bin> [map to disassemble]
#include "Field/EventAssembly.h"
#include "Field/EventInstructionSet.h"
#include "Field/EventScripts.h"
#include "Field/FieldMap.h"
#include "Media/CdImage.h"
#include "Media/GameFileIndex.h"
#include "Media/Iso9660.h"
#include "Media/PsxExecutable.h"
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <set>
// The rule itself (EntranceBlend), which is the core's own and not exported.
#include "Field/FieldReturn.cpp"
using namespace Weltall;
int main(int Argc, char** Argv)
{
	auto Image = FCdImage::Open(std::filesystem::u8path(Argv[1]));
	if (!Image) { return 1; }
	auto Disc = FIso9660::Open(std::move(*Image));
	if (!Disc) { return 2; }
	auto Executable = ReadBootExecutable(*Disc);
	if (!Executable) { return 3; }
	auto Index = FGameFileIndex::Read(*Executable);
	if (!Index) { return 4; }
	int Read = 0, Failed = 0;
	for (int32 Number = 0; Number < 800; ++Number)
	{
		const auto Map = LoadFieldMap(Disc->Image(), *Index, Number);
		if (!Map) { ++Failed; continue; }
		const auto Scripts = FEventScripts::Parse(Map->EventScripts);
		if (!Scripts) { ++Failed; continue; }
		++Read;
		if (Argc > 2 && std::atoi(Argv[2]) == Number)
		{
			std::fputs(DisassembleEventScripts(*Scripts).c_str(), stdout);
		}
		const std::span<const uint8> Code(Scripts->Code(), Scripts->CodeSize());
		for (int32 Actor = 0; Actor < Scripts->ActorCount(); ++Actor)
		{
			if (const int32 Blend = EntranceBlend(*Scripts, Actor); Blend != 0)
			{
				std::printf("map %d actor %d given back blend %d\n", Number, Actor, Blend);
			}
			std::set<std::size_t> Straight;
			std::size_t At = Scripts->EntryPoint(Actor, 0);
			for (int Step = 0; Step < 4000 && At != 0; ++Step)
			{
				const auto Its = ReadEventInstruction(Code, At);
				if (!Its || !Straight.insert(At).second || Its->Shape->bEndsThread || Its->Shape->Opcode == EventOpcode::If) { break; }
				At += Its->Length;
			}
			for (const uint16 Offset : FollowEventThreads(*Scripts, Actor).Reached)
			{
				const auto Its = ReadEventInstruction(Code, Offset);
				if (Its && Its->Shape->Opcode == 0xFE5E)
				{
					std::printf("map %d actor %d offset %04X value %04X %s\n", Number, Actor, Offset, static_cast<unsigned>(Its->Values[0]) & 0xFFFF, Straight.count(Offset) != 0 ? "first" : "later");
				}
			}
		}
	}
	std::printf("maps read %d failed %d\n", Read, Failed);
	return 0;
}
