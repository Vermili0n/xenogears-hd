#include "xeno_discs.h"

#include "xeno_translation.h"

#include "Battle/BattleProgram.h"
#include "Battle/Show/BattleEventFiles.h"
#include "Battle/Show/BattleSpriteFiles.h"
#include "Formats/StrVideo.h"
#include "Foundation/HiddenFiles.h"
#include "Media/CdImage.h"
#include "Media/CueSheet.h"
#include "Media/DiscIdentification.h"
#include "Media/GameFileIndex.h"
#include "Media/GameLibrary.h"
#include "Media/GameMovies.h"
#include "Media/Iso9660.h"
#include "Media/PsxExecutable.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <condition_variable>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <sstream>
#include <string_view>
#include <thread>
#include <utility>

using namespace Weltall;

namespace Xeno
{
	namespace
	{
		/**
		 * The Russian translation's disc 2 (the user's xenogears_rus_xz2), its boot program's code hashed as
		 * RecognizeTranslation hashes disc 1's (BootCodeSha1), measured on the user's copy 13.11.2026.
		 */
		constexpr std::string_view RussianDisc2CodeSha1 = "fc330b2c67889e9c22311c4645d5b2e589cda7b0";
		/** The same with the Japanese voices ("FULL UNDUB", Ver.1.1), measured on the user's copy 16.12.2026 (issues 9, 10). */
		constexpr std::string_view RussianUndubDisc2CodeSha1 = "36b63cf98297c1beb9b9c9f7c2c821a28d69061b";

		std::string LowerExtension(const std::filesystem::path& Path)
		{
			std::string Extension = Path.extension().string();
			std::transform(Extension.begin(), Extension.end(), Extension.begin(), [](char C) { return static_cast<char>(std::tolower(static_cast<unsigned char>(C))); });
			return Extension;
		}

		bool IsDiscImage(const std::filesystem::path& Path)
		{
			const std::string Extension = LowerExtension(Path);
			return Extension == ".cue" || Extension == ".bin" || Extension == ".iso" || Extension == ".img" || Extension == ".chd";
		}

		/**
		 * Whether the image holds every file of the game's disc, as FGameLibrary::Scan checks the discs it knows
		 * (GameLibrary.cpp, HoldsEveryFile): one still being copied, or a rip cut short, ends early.
		 */
		bool HoldsEveryFile(const FIso9660& Disc, const FGameFileIndex& Index)
		{
			uint64 End = 0;
			for (const FIsoEntry& Entry : Disc.Entries())
			{
				End = std::max(End, static_cast<uint64>(Entry.Lba) + Entry.SectorCount());
			}
			for (const FIndexRecord& Record : Index.Records())
			{
				if (Record.IsFile())
				{
					End = std::max(End, Record.Lba + (static_cast<uint64>(Record.Size) + CdSector::Form1DataSize - 1) / CdSector::Form1DataSize);
				}
			}
			if (End > Disc.Image().SectorCount())
			{
				return false;
			}
			if (!Disc.Image().IsRaw() || End == 0)
			{
				return true;
			}
			const TResult<FCdSectorHeader> Last = Disc.Image().ReadHeader(static_cast<uint32>(End - 1));
			return Last && Last->Mode != 0;
		}

		/** An image Weltall's identification does not know: the Russian translation's discs, or why it is not played. */
		FFoundDisc ClassifyUnknown(const std::filesystem::path& File, const FIso9660& Disc)
		{
			FFoundDisc Found{File, EDiscKind::Other, {}};
			const TResult<std::string> Boot = FindBootExecutable(Disc);
			if (!Boot)
			{
				Found.Note = "Not a PlayStation disc.";
				return Found;
			}
			const TResult<FPsxExecutable> Executable = ReadBootExecutable(Disc);
			if (!Executable)
			{
				Found.Note = "Its boot program (" + *Boot + ") cannot be read.";
				return Found;
			}
			if (const TResult<FTranslation> Translation = RecognizeTranslation(Disc, *Executable))
			{
				const TResult<FGameFileIndex> Index = FGameFileIndex::Read(*Executable);
				if (!Index || !HoldsEveryFile(Disc, *Index))
				{
					Found.Note = "The Russian translation's disc 1, but it ends too soon: still being copied, or a rip cut short.";
					return Found;
				}
				Found.Kind = EDiscKind::RussianDisc1;
				return Found;
			}
			const std::string Code = BootCodeSha1(Disc);
			if (Code == RussianDisc2CodeSha1 || Code == RussianUndubDisc2CodeSha1)
			{
				// Its movies are read once the story reaches it, perhaps while the image is still being copied in: whole first.
				const TResult<FGameFileIndex> Index = FGameFileIndex::Read(*Executable);
				if (!Index || !HoldsEveryFile(Disc, *Index))
				{
					Found.Note = "The Russian translation's disc 2, but it ends too soon: still being copied, or a rip cut short.";
					return Found;
				}
				Found.Kind = EDiscKind::RussianDisc2;
				return Found;
			}
			if (*Boot == "SLUS_006.64" || *Boot == "SLUS_006.69")
			{
				Found.Note = "A USA disc of Xenogears, but changed (patched, or damaged in the rip).";
			}
			else if (*Boot == "SLPS_011.60" || *Boot == "SLPS_011.61")
			{
				Found.Note = "A Japanese disc of Xenogears: the game plays the USA release.";
			}
			else
			{
				Found.Note = "Not a disc of Xenogears' USA release (its program is " + *Boot + (Code.empty() ? "" : ", code " + Code) + ").";
			}
			return Found;
		}

		EDiscKind KindOfRelease(EDiscRelease Release)
		{
			// The undub's discs (and the French translation's with the Japanese voices) play as the USA's: the same game, the
			// movies' sound and subtitles their own (FGameSession, VoiceDisc and MovieSubtitles). Patch by
			// thousandwheels-coder (issue 6, 07.12.2026). The USA's come first in a survey (FGameLibrary's releases in
			// EDiscRelease's order), so a folder with both plays the USA's as before.
			if (Release == EDiscRelease::UsaDisc1 || Release == EDiscRelease::UndubDisc1)
			{
				return EDiscKind::UsaDisc1;
			}
			if (Release == EDiscRelease::UsaDisc2 || Release == EDiscRelease::UndubDisc2)
			{
				return EDiscKind::UsaDisc2;
			}
			return EDiscKind::Other;
		}
	}

	std::filesystem::path FDiscSurvey::First(EDiscKind Kind) const
	{
		for (const FFoundDisc& Disc : Discs)
		{
			if (Disc.Kind == Kind)
			{
				return Disc.File;
			}
		}
		return {};
	}

	FFoundDisc ClassifyImage(const std::filesystem::path& File)
	{
		FFoundDisc Found{File, EDiscKind::Other, {}};
		if (!IsDiscImage(File))
		{
			Found.Note = "Not a disc image the game reads (BIN/CUE, CHD, ISO, IMG).";
			return Found;
		}
		auto Image = FCdImage::Open(File);
		if (!Image)
		{
			Found.Note = "Cannot be read: " + Image.Error().Message + ".";
			return Found;
		}
		auto Disc = FIso9660::Open(std::move(*Image));
		if (!Disc)
		{
			Found.Note = "Not a CD's image the game can read.";
			return Found;
		}
		if (const TResult<FDiscIdentity> Identity = IdentifyDisc(*Disc))
		{
			Found.Kind = KindOfRelease(Identity->Release);
			if (Found.Kind == EDiscKind::Other)
			{
				Found.Note = std::string(Identity->Title) + ": the game plays the USA release.";
			}
			return Found;
		}
		return ClassifyUnknown(File, *Disc);
	}

	FDiscSurvey SurveyDiscs(const std::filesystem::path& Folder)
	{
		FDiscSurvey Survey;
		const FGameLibrary Library = FGameLibrary::Scan(Folder);
		for (const EDiscRelease Release : Library.Releases())
		{
			FFoundDisc Found{Library.FileOf(Release), KindOfRelease(Release), {}};
			if (Found.Kind == EDiscKind::Other)
			{
				Found.Note = std::string(DiscReleaseId(Release)) + ": the game plays the USA release.";
			}
			Survey.Discs.push_back(std::move(Found));
		}
		for (const FLibraryNote& Note : Library.Notes())
		{
			if (Note.bPlays)
			{
				// A disc the library keeps after all (a patched copy, an image without the movies' sound): listed above.
				continue;
			}
			// What the library does not know may be the Russian translation's: looked at again by its own rule.
			if (IsDiscImage(Note.File) &&
				(Note.Text.rfind("Not a disc of Xenogears' USA release", 0) == 0 || Note.Text.rfind("A USA disc of Xenogears, but changed", 0) == 0))
			{
				auto Image = FCdImage::Open(Note.File);
				auto Disc = Image ? FIso9660::Open(std::move(*Image)) : TResult<FIso9660>(MakeError("unreadable"));
				if (Disc)
				{
					Survey.Discs.push_back(ClassifyUnknown(Note.File, *Disc));
					continue;
				}
			}
			Survey.Discs.push_back({Note.File, EDiscKind::Other, Note.Text});
		}
		return Survey;
	}

	namespace
	{
		/**
		 * The first image in Folder and its subfolders, as FGameLibrary::Scan takes them (hidden ones left out, sheets
		 * first, the files a sheet names not again), that is raw (a cooked one keeps no sound for the movies), a disc
		 * IdentifyDisc knows, whole (HoldsEveryFile), and that Accept takes (given the image and its identity). Empty: none.
		 */
		std::filesystem::path FirstWholeImage(const std::filesystem::path& Folder,
			const std::function<bool(const std::filesystem::path&, const FDiscIdentity&)>& Accept)
		{
			std::vector<std::filesystem::path> Candidates;
			std::error_code Error;
			for (auto Entry = std::filesystem::recursive_directory_iterator(Folder, std::filesystem::directory_options::skip_permission_denied, Error);
				 !Error && Entry != std::filesystem::recursive_directory_iterator(); Entry.increment(Error))
			{
				if (IsHiddenFile(Entry->path()))
				{
					Entry.disable_recursion_pending();
					continue;
				}
				std::error_code Quiet;
				if (Entry->is_regular_file(Quiet) && IsDiscImage(Entry->path()))
				{
					Candidates.push_back(Entry->path());
				}
			}
			const auto IsSheet = [](const std::filesystem::path& Path) { return LowerExtension(Path) == ".cue"; };
			std::sort(Candidates.begin(), Candidates.end(), [&IsSheet](const std::filesystem::path& A, const std::filesystem::path& B) {
				return IsSheet(A) != IsSheet(B) ? IsSheet(A) : A < B;
			});
			std::set<std::filesystem::path> SheetFiles;
			for (const std::filesystem::path& Path : Candidates)
			{
				if (IsSheet(Path))
				{
					std::ifstream Stream(Path, std::ios::binary);
					std::ostringstream Text;
					Text << Stream.rdbuf();
					if (const TResult<std::vector<FCueTrack>> Tracks = ParseCueSheet(Text.str(), Path.parent_path()))
					{
						for (const FCueTrack& Track : *Tracks)
						{
							SheetFiles.insert(Track.File.lexically_normal());
						}
					}
				}
				else if (SheetFiles.contains(Path.lexically_normal()))
				{
					continue;
				}
				auto Image = FCdImage::Open(Path);
				if (!Image || !Image->IsRaw())
				{
					continue;
				}
				auto Opened = FIso9660::Open(std::move(*Image));
				if (!Opened)
				{
					continue;
				}
				const TResult<FDiscIdentity> Identity = IdentifyDisc(*Opened);
				if (!Identity)
				{
					continue;
				}
				const TResult<FPsxExecutable> Executable = ReadBootExecutable(*Opened);
				const TResult<FGameFileIndex> Index = Executable ? FGameFileIndex::Read(*Executable) : TResult<FGameFileIndex>(MakeError("no program"));
				if (Index && HoldsEveryFile(*Opened, *Index) && Accept(Path, *Identity))
				{
					return Path;
				}
			}
			return {};
		}
	}

	std::filesystem::path FindOriginalDisc(const std::filesystem::path& Folder, EOriginalDisc Disc)
	{
		EDiscRelease Wanted = EDiscRelease::UndubDisc2;
		switch (Disc)
		{
		case EOriginalDisc::UsaDisc1: Wanted = EDiscRelease::UsaDisc1; break;
		case EOriginalDisc::UsaDisc2: Wanted = EDiscRelease::UsaDisc2; break;
		case EOriginalDisc::UndubDisc1: Wanted = EDiscRelease::UndubDisc1; break;
		case EOriginalDisc::UndubDisc2: Wanted = EDiscRelease::UndubDisc2; break;
		}
		return FirstWholeImage(Folder, [Wanted](const std::filesystem::path&, const FDiscIdentity& Identity) { return Identity.Release == Wanted && !Identity.bPatched; });
	}

	FVoiceDiscFound FindJapaneseVoiceDisc(const std::filesystem::path& Folder, int Number, const std::filesystem::path& English)
	{
		FVoiceDiscFound Found;
		const EDiscRelease Undub = Number == 0 ? EDiscRelease::UndubDisc1 : EDiscRelease::UndubDisc2;
		const EDiscRelease Usa = Number == 0 ? EDiscRelease::UsaDisc1 : EDiscRelease::UsaDisc2;
		Found.File = FirstWholeImage(Folder, [Undub](const std::filesystem::path&, const FDiscIdentity& Identity) { return Identity.Release == Undub && !Identity.bPatched; });
		if (!Found.File.empty())
		{
			Found.How = "the undub Weltall knows";
			return Found;
		}
		Found.File = FirstWholeImage(Folder, [&](const std::filesystem::path& Path, const FDiscIdentity& Identity) {
			if (Identity.Release != Usa)
			{
				return false;
			}
			const FVoiceComparison Compared = CompareVoices(Path, English, -1);
			if (!Compared.Error.empty() || Compared.BattleVoices == 0 || 2 * Compared.BattleVoicesDiffering <= Compared.BattleVoices)
			{
				return false;
			}
			Found.How = std::string(Identity.Title) + ", its battle voices unlike the English ones in " + std::to_string(Compared.BattleVoicesDiffering) + " banks of " +
				std::to_string(Compared.BattleVoices);
			return true;
		});
		if (Found.File.empty())
		{
			Found.How.clear();
		}
		return Found;
	}

	namespace
	{
		/** A disc opened for its voices: the image, its own file index. */
		struct FVoiceSource
		{
			std::unique_ptr<FIso9660> Disc;
			std::unique_ptr<FGameFileIndex> Index;
		};

		std::string OpenVoiceSource(const std::filesystem::path& File, FVoiceSource& Out)
		{
			auto Image = FCdImage::Open(File);
			if (!Image)
			{
				return Image.Error().Message;
			}
			if (!Image->IsRaw())
			{
				return "a cooked image, without the movies' sound";
			}
			auto Disc = FIso9660::Open(std::move(*Image));
			if (!Disc)
			{
				return Disc.Error().Message;
			}
			const TResult<FPsxExecutable> Program = ReadBootExecutable(*Disc);
			if (!Program)
			{
				return "its boot program cannot be read";
			}
			auto Index = FGameFileIndex::Read(*Program);
			if (!Index)
			{
				return "its file index cannot be read: " + Index.Error().Message;
			}
			Out.Disc = std::make_unique<FIso9660>(std::move(*Disc));
			Out.Index = std::make_unique<FGameFileIndex>(std::move(*Index));
			return {};
		}

		/** The movie's XA audio sectors in order, each hashed (FNV-1a over its user data): at most Most of them (0: all). */
		std::vector<uint64> MovieSoundOf(const FCdImage& Image, const FMovieLocation& Movie, int Most)
		{
			std::vector<uint64> Sounds;
			for (uint32 Sector = 0; Sector < Movie.SectorCount && (Most <= 0 || static_cast<int>(Sounds.size()) < Most); ++Sector)
			{
				const TResult<FCdSectorHeader> Header = Image.ReadHeader(Movie.FirstLba + Sector);
				if (!Header || Header->Mode != 2 || (Header->Submode & CdSector::SubmodeAudio) == 0)
				{
					continue;
				}
				const TResult<std::vector<uint8>> Data = Image.ReadUserData(Movie.FirstLba + Sector);
				if (!Data)
				{
					continue;
				}
				uint64 Hash = 1469598103934665603ull;
				for (const uint8 Byte : std::span<const uint8>(*Data).first(std::min<std::size_t>(Data->size(), 2304)))
				{
					Hash = (Hash ^ Byte) * 1099511628211ull;
				}
				Sounds.push_back(Hash);
			}
			return Sounds;
		}

		/** The battles' recorded voices of a disc in a fixed order (attack files' banks, then the events' voice banks), each named; a bank not read is empty. */
		std::vector<std::pair<std::string, std::vector<uint8>>> BattleVoicesOf(const FVoiceSource& Source, std::string& Error)
		{
			std::vector<std::pair<std::string, std::vector<uint8>>> Voices;
			const FCdImage& Image = Source.Disc->Image();
			const TResult<FBattleSpriteFiles> Sprites = FBattleSpriteFiles::Load(Image, *Source.Index);
			if (!Sprites)
			{
				Error = "battle files: " + Sprites.Error().Message;
				return Voices;
			}
			for (int32 Character = 0; Character < FBattleSpriteFiles::CharacterCount; ++Character)
			{
				const TResult<FBattleSpriteFile> Attacks = Sprites->ReadAttacks(Character);
				if (!Attacks)
				{
					Voices.emplace_back("character " + std::to_string(Character) + " attacks", std::vector<uint8>());
					continue;
				}
				int Bank = 0;
				for (const FBattleSpriteSection& Section : Attacks->Sections())
				{
					if (Section.Kind == EBattleSpriteSectionKind::SoundBank)
					{
						const std::span<const uint8> Bytes = Attacks->Sprite().From(Section.Offset).first(std::min<std::size_t>(Section.Size, Attacks->Sprite().From(Section.Offset).size()));
						Voices.emplace_back("character " + std::to_string(Character) + " attacks bank " + std::to_string(Bank++), std::vector<uint8>(Bytes.begin(), Bytes.end()));
					}
				}
			}
			const TResult<FBattleProgramTables> Tables = FBattleProgramTables::Load(Image, *Source.Index);
			if (!Tables)
			{
				Error = "battle program: " + Tables.Error().Message;
				return Voices;
			}
			const TResult<FBattleEventFiles> Events = FBattleEventFiles::Load(Image, *Source.Index, Tables->VoiceSets);
			if (!Events)
			{
				Error = "battle events: " + Events.Error().Message;
				return Voices;
			}
			for (int32 Set = 0; Set < FBattleProgramTables::VoiceSetCount; ++Set)
			{
				TResult<std::vector<uint8>> Bank = Events->ReadVoiceBank(Set, 0);
				Voices.emplace_back("event voice set " + std::to_string(Set) + " bank 0", Bank ? std::move(*Bank) : std::vector<uint8>());
			}
			return Voices;
		}
	}

	namespace
	{
		/** A raw Mode 2 sector's subheader submode byte, and its copy (sync 12, header 4, then file, channel, submode, coding twice). */
		constexpr std::size_t SubmodeOffset = 18;
		constexpr std::size_t SubmodeCopyOffset = 22;
	}

	struct FMovieSplice::FState
	{
		struct FMovie
		{
			uint32 FirstLba = 0;
			uint32 Sectors = 0;
			/** At the same place and of the same length on the played disc. */
			bool bPlaced = false;
			/** Looked at by the worker: Outcome and From hold. */
			bool bLooked = false;
			/** Spliced: by sector, which disc it is read from (ESource). */
			std::vector<uint8> From;
			FSplicedMovie Outcome;
		};
		std::filesystem::path VoicePath, PlayedPath;
		std::optional<FCdImage> Voice, Played;
		std::vector<FMovie> Movies;
		/** Each movie's first sector and its count, as Make found them (never written again: read without the lock). */
		std::vector<std::pair<uint32, uint32>> Ranges;
		mutable std::mutex Lock;
		mutable std::condition_variable LookedAt;
		/** The images Read reads (the worker reads its own). */
		mutable std::mutex ReadLock;
		std::atomic<bool> bStop{false};
		std::thread Worker;

		/** What a movie's sector is to the core's movie reader (FMovieStream): sound, a picture's part, or neither (passed over). */
		enum class EKind
		{
			Unread,
			Sound,
			Picture,
			Other,
		};

		/** Where a spliced movie's sector is read from: the voice disc, the played disc, or the played disc's sound sector made one the reader passes over. */
		enum ESource : uint8
		{
			FromVoice,
			FromPlayed,
			PlayedMuted,
		};

		static EKind KindOf(const FCdImage& Image, uint32 Lba)
		{
			const TResult<FCdSectorHeader> Header = Image.ReadHeader(Lba);
			if (!Header)
			{
				return EKind::Unread;
			}
			if (Header->IsForm2())
			{
				// FMovieStream plays a Form 2 sector with the audio bit, and passes over any other Form 2 sector.
				return (Header->Submode & CdSector::SubmodeAudio) != 0 ? EKind::Sound : EKind::Other;
			}
			// Any other sector goes to the pictures, which take it only with a picture sector's header (ParseStrSector).
			const TResult<std::vector<uint8>> Data = Image.ReadUserData(Lba);
			if (!Data)
			{
				return EKind::Unread;
			}
			return ParseStrSector(*Data) ? EKind::Picture : EKind::Other;
		}

		/**
		 * The worker: every movie looked at in order, each published as it is done. Each sector of a movie placed alike: a
		 * picture's part of the played disc is taken from it; else a sound sector of the voice disc from it; else the
		 * played disc's sector, unless that is sound: then the voice disc's, which the reader passes over, or where that is
		 * a picture's part (which would break the played disc's picture being put together), the played disc's sound
		 * sector with its sound bit cleared (PlayedMuted: a Form 2 sector the reader passes over). The voice disc's sound
		 * where the played disc has a picture's part cannot be had both ways: such a movie is not spliced.
		 */
		void Look()
		{
			auto VoiceImage = FCdImage::Open(VoicePath);
			auto PlayedImage = FCdImage::Open(PlayedPath);
			for (std::size_t Number = 0; Number < Movies.size(); ++Number)
			{
				FMovie Looked = Movies[Number];
				Looked.Outcome.Number = static_cast<int>(Number);
				Looked.Outcome.Sectors = Looked.Sectors;
				if (!VoiceImage || !PlayedImage)
				{
					Looked.Outcome.Why = "the images could not be opened again";
				}
				else if (!Looked.bPlaced)
				{
					Looked.Outcome.Why = "not at the same place or of the same length on the played disc";
				}
				else
				{
					std::vector<uint8> From(Looked.Sectors, FromVoice);
					uint32 Clashes = 0, FirstClash = 0, Unlike = 0;
					for (uint32 Sector = 0; Sector < Looked.Sectors && !bStop; ++Sector)
					{
						const EKind V = KindOf(*VoiceImage, Looked.FirstLba + Sector);
						const EKind P = KindOf(*PlayedImage, Looked.FirstLba + Sector);
						const bool bClash = V == EKind::Unread || P == EKind::Unread || (V == EKind::Sound && P == EKind::Picture);
						if (bClash)
						{
							FirstClash = Clashes++ == 0 ? Sector : FirstClash;
							continue;
						}
						Unlike += (V == EKind::Sound) != (P == EKind::Sound) ? 1 : 0;
						From[Sector] = P == EKind::Picture || (V != EKind::Sound && P != EKind::Sound) ? FromPlayed
							: P == EKind::Sound && V == EKind::Picture ? PlayedMuted : FromVoice;
					}
					if (bStop)
					{
						Looked.Outcome.Why = "not looked at";
					}
					else if (Clashes > 0)
					{
						Looked.Outcome.Why = std::to_string(Clashes) + " sectors where the voice disc's sound lies on the played disc's picture (the first at sector " +
							std::to_string(FirstClash) + ")";
					}
					else
					{
						Looked.Outcome.bSpliced = true;
						Looked.Outcome.Unlike = Unlike;
						Looked.From = std::move(From);
					}
				}
				Looked.bLooked = true;
				{
					const std::lock_guard<std::mutex> Guard(Lock);
					Movies[Number] = std::move(Looked);
				}
				LookedAt.notify_all();
			}
		}

		/** The movie whose sectors hold Lba, waited for until looked at; null outside every movie. */
		const FMovie* MovieAt(uint32 Lba) const
		{
			for (std::size_t Number = 0; Number < Ranges.size(); ++Number)
			{
				if (Lba >= Ranges[Number].first && Lba < Ranges[Number].first + Ranges[Number].second)
				{
					const FMovie& Movie = Movies[Number];
					std::unique_lock<std::mutex> Guard(Lock);
					LookedAt.wait(Guard, [&Movie] { return Movie.bLooked; });
					return &Movie;
				}
			}
			return nullptr;
		}
	};

	FMovieSplice::FMovieSplice() : State(std::make_unique<FState>())
	{
	}

	FMovieSplice::~FMovieSplice()
	{
		State->bStop = true;
		if (State->Worker.joinable())
		{
			State->Worker.join();
		}
	}

	std::shared_ptr<FMovieSplice> FMovieSplice::Make(const std::filesystem::path& Voice, const std::filesystem::path& Played, std::string& Error)
	{
		std::shared_ptr<FMovieSplice> Splice(new FMovieSplice());
		FState& S = *Splice->State;
		std::array<std::optional<FGameFileIndex>, 2> Indexes;
		for (int Which = 0; Which < 2; ++Which)
		{
			const std::filesystem::path& File = Which == 0 ? Voice : Played;
			auto Image = FCdImage::Open(File);
			if (!Image || !Image->IsRaw())
			{
				Error = (Which == 0 ? "the voice disc: " : "the played disc: ") + (Image ? std::string("a cooked image") : Image.Error().Message);
				return nullptr;
			}
			auto Disc = FIso9660::Open(*Image);
			const TResult<FPsxExecutable> Program = Disc ? ReadBootExecutable(*Disc) : TResult<FPsxExecutable>(MakeError("no file system"));
			auto Index = Program ? FGameFileIndex::Read(*Program) : TResult<FGameFileIndex>(Program.Error());
			if (!Index)
			{
				Error = (Which == 0 ? "the voice disc: " : "the played disc: ") + Index.Error().Message;
				return nullptr;
			}
			Indexes[static_cast<std::size_t>(Which)] = std::move(*Index);
			(Which == 0 ? S.Voice : S.Played) = std::move(*Image);
		}
		for (int32 Number = 0; const std::optional<FMovieLocation> Movie = FindMovie(*Indexes[0], Number); ++Number)
		{
			const std::optional<FMovieLocation> Other = FindMovie(*Indexes[1], Number);
			FState::FMovie Entry;
			Entry.FirstLba = Movie->FirstLba;
			Entry.Sectors = Movie->SectorCount;
			Entry.bPlaced = Other && Other->FirstLba == Movie->FirstLba && Other->SectorCount == Movie->SectorCount &&
				Movie->FirstLba + Movie->SectorCount <= std::min(S.Voice->SectorCount(), S.Played->SectorCount());
			S.Ranges.emplace_back(Entry.FirstLba, Entry.Sectors);
			S.Movies.push_back(std::move(Entry));
		}
		if (S.Movies.empty())
		{
			Error = "the voice disc has no movies";
			return nullptr;
		}
		S.VoicePath = Voice;
		S.PlayedPath = Played;
		S.Worker = std::thread([&S] { S.Look(); });
		return Splice;
	}

	uint64_t FMovieSplice::Size() const
	{
		return static_cast<uint64_t>(State->Voice->SectorCount()) * CdSector::RawSize;
	}

	bool FMovieSplice::Read(uint64_t Offset, std::span<uint8_t> Destination) const
	{
		const FState& S = *State;
		std::size_t Done = 0;
		while (Done < Destination.size())
		{
			const uint64 At = Offset + Done;
			const uint32 Lba = static_cast<uint32>(At / CdSector::RawSize);
			const std::size_t Within = static_cast<std::size_t>(At % CdSector::RawSize);
			const std::size_t Take = std::min<std::size_t>(CdSector::RawSize - Within, Destination.size() - Done);
			uint8 From = FState::FromVoice;
			if (const FState::FMovie* Movie = S.MovieAt(Lba))
			{
				From = Movie->Outcome.bSpliced ? Movie->From[Lba - Movie->FirstLba] : FState::FromVoice;
			}
			TResult<std::vector<uint8>> Bytes = MakeError("unread");
			{
				const std::lock_guard<std::mutex> Guard(S.ReadLock);
				Bytes = (From == FState::FromVoice ? *S.Voice : *S.Played).ReadSourceSector(Lba);
			}
			if (!Bytes || Bytes->size() < Within + Take)
			{
				return false;
			}
			if (From == FState::PlayedMuted && Bytes->size() > SubmodeCopyOffset)
			{
				// The sound bit cleared in the subheader's submode and its copy.
				(*Bytes)[SubmodeOffset] &= static_cast<uint8>(~CdSector::SubmodeAudio);
				(*Bytes)[SubmodeCopyOffset] &= static_cast<uint8>(~CdSector::SubmodeAudio);
			}
			std::copy_n(Bytes->begin() + static_cast<std::ptrdiff_t>(Within), Take, Destination.begin() + static_cast<std::ptrdiff_t>(Done));
			Done += Take;
		}
		return true;
	}

	bool FMovieSplice::IsSpliced(int Number) const
	{
		const FState& S = *State;
		if (Number < 0 || Number >= static_cast<int>(S.Movies.size()))
		{
			return false;
		}
		const FState::FMovie& Movie = S.Movies[static_cast<std::size_t>(Number)];
		std::unique_lock<std::mutex> Guard(S.Lock);
		S.LookedAt.wait(Guard, [&Movie] { return Movie.bLooked; });
		return Movie.Outcome.bSpliced;
	}

	bool FMovieSplice::Results(std::vector<FSplicedMovie>& Out, bool bWait) const
	{
		const FState& S = *State;
		std::unique_lock<std::mutex> Guard(S.Lock);
		const auto AllLooked = [&S] { return std::all_of(S.Movies.begin(), S.Movies.end(), [](const FState::FMovie& Movie) { return Movie.bLooked; }); };
		if (bWait)
		{
			S.LookedAt.wait(Guard, AllLooked);
		}
		else if (!AllLooked())
		{
			return false;
		}
		Out.clear();
		for (const FState::FMovie& Movie : S.Movies)
		{
			Out.push_back(Movie.Outcome);
		}
		return true;
	}

	std::string FMovieSplice::Summary(const std::vector<FSplicedMovie>& Movies)
	{
		int Spliced = 0;
		std::string Unlike, Not;
		for (const FSplicedMovie& Movie : Movies)
		{
			if (Movie.bSpliced)
			{
				++Spliced;
				if (Movie.Unlike > 0)
				{
					Unlike += (Unlike.empty() ? "" : ", ") + std::to_string(Movie.Number) + " (" + std::to_string(Movie.Unlike) + ")";
				}
			}
			else
			{
				Not += (Not.empty() ? "" : "; ") + std::to_string(Movie.Number) + " (" + Movie.Why + ")";
			}
		}
		return std::to_string(Spliced) + " of " + std::to_string(Movies.size()) + " movies spliced" +
			(Unlike.empty() ? std::string() : " (sound sectors placed otherwise, each passed over in the disc without it: " + Unlike + ")") +
			"; not spliced (the voice disc's pictures): " + (Not.empty() ? std::string("none") : Not);
	}

	FVoiceComparison CompareVoices(const std::filesystem::path& Disc, const std::filesystem::path& Other, int MovieSoundsEach, std::vector<std::string>* Details)
	{
		FVoiceComparison Result;
		FVoiceSource A;
		FVoiceSource B;
		if (const std::string Why = OpenVoiceSource(Disc, A); !Why.empty())
		{
			Result.Error = Why;
			return Result;
		}
		if (const std::string Why = OpenVoiceSource(Other, B); !Why.empty())
		{
			Result.Error = "the other disc: " + Why;
			return Result;
		}
		for (int32 Number = 0; MovieSoundsEach >= 0; ++Number)
		{
			const std::optional<FMovieLocation> MovieA = FindMovie(*A.Index, Number);
			const std::optional<FMovieLocation> MovieB = FindMovie(*B.Index, Number);
			if (!MovieA || !MovieB)
			{
				break;
			}
			const std::vector<uint64> SoundA = MovieSoundOf(A.Disc->Image(), *MovieA, MovieSoundsEach);
			const std::vector<uint64> SoundB = MovieSoundOf(B.Disc->Image(), *MovieB, MovieSoundsEach);
			const std::size_t Both = std::min(SoundA.size(), SoundB.size());
			int Differing = static_cast<int>(std::max(SoundA.size(), SoundB.size()) - Both);
			for (std::size_t Sound = 0; Sound < Both; ++Sound)
			{
				Differing += SoundA[Sound] != SoundB[Sound] ? 1 : 0;
			}
			const int Compared = static_cast<int>(std::max(SoundA.size(), SoundB.size()));
			Result.MovieSounds += Compared;
			Result.MovieSoundsDiffering += Differing;
			if (Details != nullptr)
			{
				Details->push_back("movie " + std::to_string(Number) + ": audio sectors " + std::to_string(SoundA.size()) + " / " + std::to_string(SoundB.size()) +
					", differing " + std::to_string(Differing));
			}
		}
		std::string Error;
		const auto VoicesA = BattleVoicesOf(A, Error);
		const auto VoicesB = BattleVoicesOf(B, Error);
		if (!Error.empty())
		{
			Result.Error = Error;
		}
		for (std::size_t Bank = 0; Bank < std::min(VoicesA.size(), VoicesB.size()); ++Bank)
		{
			if (VoicesA[Bank].second.empty() && VoicesB[Bank].second.empty())
			{
				continue;
			}
			const bool bDiffering = VoicesA[Bank].first != VoicesB[Bank].first || VoicesA[Bank].second != VoicesB[Bank].second;
			++Result.BattleVoices;
			Result.BattleVoicesDiffering += bDiffering ? 1 : 0;
			if (Details != nullptr)
			{
				Details->push_back(VoicesA[Bank].first + ": " + std::to_string(VoicesA[Bank].second.size()) + " / " + std::to_string(VoicesB[Bank].second.size()) +
					" bytes" + (bDiffering ? ", differing" : ", the same"));
			}
		}
		const std::size_t Unpaired = std::max(VoicesA.size(), VoicesB.size()) - std::min(VoicesA.size(), VoicesB.size());
		Result.BattleVoices += static_cast<int>(Unpaired);
		Result.BattleVoicesDiffering += static_cast<int>(Unpaired);
		return Result;
	}
}
