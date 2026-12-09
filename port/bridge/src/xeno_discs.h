// The player's disc images in a folder, found by their content (not their names): which of them the game plays, and
// why the others are not played. Weltall headers here: only the bridge's .cpp files include it.
#pragma once

#include "Foundation/ByteSource.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace Xeno
{
	/** What a disc image holds, as the bridge plays it. */
	enum class EDiscKind
	{
		/** Xenogears' USA release, disc 1 (or a patched copy Weltall knows, FGameLibrary): the English game. */
		UsaDisc1,
		/** The USA release's disc 2: its movies, once the story reaches it (the session's disc drive takes it then). */
		UsaDisc2,
		/** The Russian translation's disc 1 (RecognizeTranslation): the Russian game, its sound its own. */
		RussianDisc1,
		/** The Russian translation's disc 2 (the boot program's code measured on the user's copy): its movies, as the USA's. */
		RussianDisc2,
		/** Anything else: Note says what and why it is not played. */
		Other,
	};

	struct FFoundDisc
	{
		std::filesystem::path File;
		EDiscKind Kind = EDiscKind::Other;
		/** For Other: why it is not played, Weltall's words (FGameLibrary's notes) or the bridge's. */
		std::string Note;
	};

	struct FDiscSurvey
	{
		/** Every image found (a .cue stands for the files it names), in the order found. */
		std::vector<FFoundDisc> Discs;

		/** The first image of that kind, or an empty path. */
		std::filesystem::path First(EDiscKind Kind) const;
	};

	/**
	 * Every disc image in Folder and its subfolders as Weltall's library scans them (FGameLibrary::Scan: .cue sheets,
	 * .chd, and .bin/.iso/.img no sheet names; a disc recognized by its boot program's hash, whatever the file is
	 * called; images cut short, of other games or releases, or of kinds the core does not read, noted), and among the
	 * images it does not know, the Russian translation's discs (RecognizeTranslation's rule: the boot program's code).
	 */
	FDiscSurvey SurveyDiscs(const std::filesystem::path& Folder);

	/** One image (a .cue, .chd, .bin, .iso or .img) by itself, as SurveyDiscs would take it. */
	FFoundDisc ClassifyImage(const std::filesystem::path& File);

	/** An original release's disc a voice disc must be (FindOriginalDisc): the USA's (English voices) or the undub's (Japanese). */
	enum class EOriginalDisc
	{
		UsaDisc1,
		UsaDisc2,
		UndubDisc1,
		UndubDisc2,
	};

	/**
	 * The first image in Folder and its subfolders (as SurveyDiscs looks: .cue sheets first, the files they name not
	 * again, hidden ones left out) that is that release's original disc: IdentifyDisc's release, and not patched (the
	 * French translation's discs with the Japanese voices identify as the undub's, patched), whole, and a raw image (a
	 * cooked one keeps no sound for the movies). Empty: none.
	 */
	std::filesystem::path FindOriginalDisc(const std::filesystem::path& Folder, EOriginalDisc Disc);

	/**
	 * One disc's voices beside another's, by what the core reads from a voice disc (FGameSession::VoiceDisc, MovieDisc,
	 * FollowVoiceLanguage) and what of it is voice: the movies' sound (the XA audio sectors of the movies of directory
	 * 25, FindMovie; the n-th audio sector of each movie beside the other disc's n-th, the picture's sectors left out:
	 * a translation's movie may carry its subtitles burned into the picture over the same sound), and the battles'
	 * recorded voices (the sound banks of the party's attack files in directory 45, FBattleSpriteFile::HoldsVoices,
	 * and the battle events' voice banks, FBattleEventFiles::ReadVoiceBank), each disc's files found by its own index.
	 */
	struct FVoiceComparison
	{
		int MovieSounds = 0;
		int MovieSoundsDiffering = 0;
		int BattleVoices = 0;
		int BattleVoicesDiffering = 0;
		/** Empty, or why the two cannot be compared (an image unreadable, cooked, without the files). */
		std::string Error;
	};

	/**
	 * Disc's voices beside Other's (FVoiceComparison): at most MovieSoundsEach audio sectors of each movie (0: all of
	 * them, below 0: the movies left out); Details, where given, gets a line for each movie and bank.
	 */
	FVoiceComparison CompareVoices(const std::filesystem::path& Disc, const std::filesystem::path& Other, int MovieSoundsEach,
		std::vector<std::string>* Details = nullptr);

	/** A Japanese voice disc found (FindJapaneseVoiceDisc): the image (empty: none), and how it was told for one. */
	struct FVoiceDiscFound
	{
		std::filesystem::path File;
		std::string How;
	};

	/**
	 * The first image in Folder and its subfolders (looked at as FindOriginalDisc looks: raw, whole) that is a Japanese
	 * voice disc of number Number (0 the first), told by its content, never by its name: the undub Weltall knows (its
	 * UndubDisc1/2, not patched), else a disc of that number with the USA release's program (IdentifyDisc: UsaDisc1/2,
	 * patched or not, the Japanese commands or not: an undub Weltall has no hash of) whose battle voices are not the
	 * English ones, most of its banks unlike those of English, an image known to hold the English voices (the
	 * translation played). The movies' sound is not compared: the Russian translation's movies were made again, their
	 * sound sectors unlike the USA's over the same English voices (CompareVoices: 10,007 of 13,567 on disc 1). A
	 * translation with the English voices (its battle voices the USA's) is never taken.
	 */
	FVoiceDiscFound FindJapaneseVoiceDisc(const std::filesystem::path& Folder, int Number, const std::filesystem::path& English);

	/** What FMovieSplice made of one movie of the voice disc's movie group. */
	struct FSplicedMovie
	{
		int Number = 0;
		uint32_t Sectors = 0;
		/** Its pictures the played disc's, its sound the voice disc's. */
		bool bSpliced = false;
		/** Spliced: the sectors where one disc has sound and the other not (each read from the disc whose sector the reader passes over). */
		uint32_t Unlike = 0;
		/** Not spliced: why. */
		std::string Why;
	};

	/**
	 * The voice disc's image with the played disc's movie pictures (voices=ja): its bytes the voice disc's (the file
	 * system, the file index, the battle voices), but in a movie of its movie group (directory 25, FindMovie) found at the
	 * same place and of the same length on both discs, each sector chosen by what the core's movie reader (FMovieStream)
	 * makes of it on both, told by its header: a picture's part of the played disc from the played disc, else a sound
	 * sector of the voice disc from the voice disc, else the played disc's sector unless that is sound (then the voice
	 * disc's, which the reader passes over, or where that is a picture's part, the played disc's sound sector with its
	 * sound bit cleared, which the reader passes over too). So the movie's pictures are the played disc's (a translation's
	 * subtitles burnt into them) and its sound the voice disc's, both whole, wherever their sound sectors lie alike, and
	 * also where one disc has a sound sector the other has not (UNDUB 2.0 against the Russian translation: 1 to 4 such
	 * sectors near the end of 9 of the 29 movies). A movie where the voice disc's sound lies on a picture's part of the
	 * played disc is not spliced: the voice disc's whole, as without a splice. (Tried and dropped, by FMovieStream's reading:
	 * the end of the movie from the voice disc from a picture both begin at the same sector, which in movie 5 of UNDUB 2.0
	 * lay at sector 990 of 6168; the end from the played disc after the first unlike sector, which put up to 0.8 s of the
	 * played disc's sound, at -30 dBFS where the voice disc's is silent, at the movie's end.) The movies' sectors are
	 * looked at on a worker of its own (both images opened again for it) from Make on, in order; a read of a movie's
	 * sectors waits for that movie.
	 */
	class FMovieSplice final : public Weltall::IByteSource
	{
	public:
		/** Both images opened (raw ones, with a movie group each): the splice, or null and why not in Error. */
		static std::shared_ptr<FMovieSplice> Make(const std::filesystem::path& Voice, const std::filesystem::path& Played, std::string& Error);
		~FMovieSplice() override;
		FMovieSplice(const FMovieSplice&) = delete;
		FMovieSplice& operator=(const FMovieSplice&) = delete;

		uint64_t Size() const override;
		bool Read(uint64_t Offset, std::span<uint8_t> Destination) const override;

		/** Whether the voice disc's movie Number plays the played disc's pictures (waits for its look). */
		bool IsSpliced(int Number) const;
		/** Every movie's outcome once all are looked at (Wait: until then; otherwise false while looking). */
		bool Results(std::vector<FSplicedMovie>& Out, bool bWait) const;
		/** The outcome in a line: how many movies spliced, and each not spliced (or spliced short) with its reason. */
		static std::string Summary(const std::vector<FSplicedMovie>& Movies);

	private:
		struct FState;
		FMovieSplice();
		std::unique_ptr<FState> State;
	};
}
