// SPDX-FileCopyrightText: 2026 ArnaSX2 (Ricky Azwan / ARNA-Tech20)
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "NextGenGames.h"

#include <QtCore/QDateTime>
#include <QtCore/QString>
#include <QtCore/QStringList>

#include <vector>

/// ArnaSX2: tunes the bundled shadPS4 from the outside, without changing its code.
/// Everything goes into shadPS4's own portable folder (ps4/user next to ArnaSX2):
///  - user/config.json: ArnaSX2's defaults (borderless full screen, shader cache kept between runs, no splash)
///  - user/custom_configs/<TITLE_ID>.json: the game's performance profile
///  - user/patches/ArnaSX2-N/: the game patches the player picked (60 FPS, skip intro, ...), each with a files.json
///  - user/sys_modules, user/fonts: system files imported from the player's own PS4
namespace PS4Tuning
{
	enum class Profile
	{
		Speed,    // fastest: GPU readbacks off, fast shader math
		Balanced, // shadPS4 defaults
		Accurate, // fixes missing effects/flicker in some games: relaxed GPU readbacks, slower
	};

	/// One patch (a <Metadata> entry) from the community patch collections bundled with ArnaSX2.
	struct Patch
	{
		QString key;        // stable id: "<source file>|<name>|<app version>"
		QString source;     // e.g. "ps4_cheats/Bloodborne.xml"
		QString name;       // e.g. "60 FPS"
		QString note;       // the patch's own note, may be empty
		QString author;
		QString app_version; // the game version it was made for
		bool version_free;  // uses pattern ("mask") lines, so it works on any game version
		bool recommended;   // matches the game's version and is a frame-rate / intro / performance patch
	};

	/// shadPS4's portable user folder (<ArnaSX2>/ps4/user), created when missing.
	QString UserDir();

	Profile GetProfile(const QString& title_id);
	void SetProfile(const QString& title_id, Profile profile);
	QString ProfileName(Profile profile);

	bool FullScreen();
	void SetFullScreen(bool on);

	/// Every bundled patch for the game, best matches first. @p app_version is the game's APP_VER.
	std::vector<Patch> PatchesFor(const QString& title_id, const QString& app_version);
	/// The patch keys the player turned on, or the recommended ones when they never chose.
	QStringList EnabledPatches(const QString& title_id, const QString& app_version);
	void SetEnabledPatches(const QString& title_id, const QStringList& keys);

	/// The community patch collections (shadPS4's ps4_cheats and the GoldHEN patch repository) are
	/// downloaded from GitHub into ps4/patch-sources, like shadPS4's own launcher does.
	bool PatchesDownloaded();
	/// True when they are missing or more than two weeks old.
	bool PatchesNeedUpdate();
	/// Downloads both collections (pumps the event loop while it waits). @p summary is for the player.
	bool UpdatePatches(QString* summary);

	/// The system files shadPS4 wants from a real PS4 (libSceNgs2, libSceFont, ... and its fonts).
	bool HasSystemFiles();
	/// Copies every .sprx under @p from into user/sys_modules and the font files into user/fonts.
	/// Returns the number of files copied; @p summary explains the result for the player.
	int ImportSystemFiles(const QString& from, QString* summary);

	/// PS5: the folder ArnaSX2's PS5 engine reads system modules from (--sys-modules-dir). The engine
	/// uses a module from it only for a library it does not implement itself.
	QString PS5SystemModulesDir();
	bool HasPS5SystemFiles();
	/// Copies decrypted system modules (.sprx/.prx/.elf that start with the ELF signature) found under
	/// `from` into PS5SystemModulesDir(). Modules that are still encrypted are counted and left out.
	/// Returns the number copied; `summary` says what happened in a sentence.
	int ImportPS5SystemFiles(const QString& from, QString* summary);
	/// The engine options for the system modules folder: empty when there are none, or when the
	/// bundled engine is not ArnaSX2's own build (the official build stops on an unknown option).
	QStringList PS5SystemModuleArguments(bool arna_engine);

	/// A per-game compatibility switch shown in Game Settings (PS4 and PS5 have different ones).
	struct Option
	{
		const char* key;   // stable id, also the settings key suffix
		const char* label; // short name for the player
		const char* tip;   // when to use it
		bool default_on;
	};
	/// The switches for PS4 (@p ps5 false) or PS5 games on this PC. Defaults depend on the PC:
	/// the Intel fix is on when the CPU is not an AMD one, crash protection is on for PS5 on Windows.
	std::vector<Option> Options(bool ps5);
	bool GetOption(const QString& title_id, bool ps5, const char* key);
	void SetOption(const QString& title_id, const char* key, bool on);
	/// True when this PC's CPU has AMD's SSE4a instructions, like the PS4/PS5's own CPU.
	bool HostCpuIsAmd();

	/// Where ArnaSX2 keeps what the emulator printed during the last run (for crash help and reports).
	QString RunLogPath(bool ps5);
	/// What went wrong according to a run's log, in plain words. `crashed` is false for a clean log.
	struct Diagnosis
	{
		bool crashed = false;
		QString headline; // one line for the player
		QString detail;   // the log's own error line(s)
		QString advice;   // what to try, may be empty
		const char* fix_option = nullptr; // a compatibility switch that addresses it, if there is one
	};
	Diagnosis DiagnoseLog(bool ps5, const QString& log_text);
	/// The last @p max_lines lines of the last PS4/PS5 run (ArnaSX2's capture plus shadPS4's own log).
	QString RunLogTail(bool ps5, int max_lines);

	/// The same three for any console that runs in a bundled engine. For PS3 the tail includes the
	/// engine's own RPCS3.log, for PSP the log ArnaSX2 asks the engine to write (EngineLogPath).
	QString RunLogPath(NextGenGames::Platform platform);
	QString RunLogTail(NextGenGames::Platform platform, int max_lines);

	/// The newest frame capture (Ctrl+F9 in a PS4 or PS5 game) written since @p since, empty when none.
	QString NewestFrameCapture(NextGenGames::Platform platform, const QDateTime& since);
	Diagnosis DiagnoseRun(NextGenGames::Platform platform, const QString& log_text);

	/// What a PS4 or PS5 game asked for that the engine does not support yet. The engine leaves it out
	/// and the game goes on, so this is why parts of a picture can be missing.
	struct SkippedWork
	{
		int shaders = 0;
		int draws = 0;
		int dispatches = 0; // compute work: lighting, effects, moving data around
		int textures = 0;
		int commands = 0; // GPU commands the engine does not know
		int registers = 0; // GPU settings it does not know, only listed
		QStringList lines; // "<what> skipped: <why>", each once

		bool IsEmpty() const { return lines.isEmpty(); }
		/// "2 shaders and 1 draw"
		QString Summary() const;
	};
	SkippedWork FindSkippedWork(const QString& log_text);
	/// The same for the whole log of the run that started at @p since, not only its end.
	SkippedWork RunSkippedWork(NextGenGames::Platform platform, const QDateTime& since);
	/// True when @p work holds something the player has not been told about for this game yet, and
	/// remembers it, so that the same message does not come back after every session.
	bool IsNewSkippedWork(const QString& title_id, const SkippedWork& work);
	/// PSP: the file the engine is told to write its log to (a windowed program prints nothing that
	/// ArnaSX2 could capture). Empty for the other consoles.
	QString EngineLogPath(NextGenGames::Platform platform);
	/// PS3: what the engine's log says about a game that did not start or stopped (exposed for tests).
	Diagnosis DiagnosePS3Log(const QString& log_text);

	/// shadPS4's input_config/default.ini built from ArnaSX2's controller 1 setup (keyboard keys,
	/// controller buttons, stick deadzone). Exposed for tests.
	/// `ps2_classic`: the game is a PS2 Classic. Its PS2 player reads the touchpad's left half as the
	/// PS2 SELECT button and the right half as START, so Select and Start go there instead of to
	/// the touchpad centre and OPTIONS.
	QString ShadPS4InputConfig(bool ps2_classic = false);

	/// KytyPS5 has no settings files; ArnaSX2's choices go on its command line instead:
	/// full screen, shader cache, no splash/notice screens, plus the game's profile.
	QStringList PS5Arguments(const QString& title_id);
	/// The same, for a given CPU kind (exposed for tests).
	QStringList PS5ArgumentsFor(const QString& title_id, bool host_is_amd, bool windows, bool arna_engine = true,
		bool geometry_task_engine = true);

	/// The switch to turn on for a crash whose usual fix (`fix_option`) is already on for this game:
	/// the next step up, or `fix_option` itself when there is none. Null stays null.
	const char* NextFix(const QString& title_id, bool ps5, const char* fix_option);

	/// Writes config.json, the game's profile and its patch set. Call right before starting a PS4 game.
	/// Returns false (with @p error) only when the user folder can't be written.
	bool PrepareLaunch(const QString& title_id, const QString& app_version, QString* error, bool ps2_classic = false);
} // namespace PS4Tuning
