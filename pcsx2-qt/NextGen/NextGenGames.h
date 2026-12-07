// SPDX-FileCopyrightText: 2026 ArnaSX2 (Ricky Azwan / ARNA-Tech20)
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include <QtCore/QString>
#include <QtCore/QStringList>

#include <optional>
#include <vector>

/// ArnaSX2: the consoles that run in an engine bundled next to ArnaSX2 instead of in its own PS2 core:
/// PS3 (RPCS3), PS4 (shadPS4), PS5 (KytyPS5, experimental) and PSP (PPSSPP).
namespace NextGenGames
{
	enum class Platform { PS4, PS5, PS3, PSP };

	struct Game
	{
		Platform platform;
		QString title;
		QString title_id; // CUSA12345 / PPSA01234 / BLUS30443 / ULUS10041
		QString dir;      // what the engine is started with: the game's folder, or for a PSP game or a
		                  // PS3 disc image the file itself (.iso, .cso, .pbp)
		bool is_file = false; // `dir` is a file
		QString icon;     // the game's own icon picture, if there is one
		QString backdrop; // the game's own wide background picture, if there is one
		QString app_version; // PS4: APP_VER (from the -UPDATE folder when there is one), e.g. "01.09"
	};

	/// "PS3", "PS4", "PS5", "PSP".
	QString ConsoleName(Platform platform);
	/// What ArnaSX2 calls the engine, with the project it is built on: "PS3 engine (RPCS3)".
	QString EngineName(Platform platform);

	/// One UTF-8 string from a PS4 param.sfo (e.g. "APP_VER"), or empty.
	QString SfoString(const QByteArray& data, const char* key);

	/// Reads a PS4 param.sfo: TITLE and TITLE_ID. Nullopt when it is not one.
	std::optional<std::pair<QString, QString>> ParseParamSfo(const QByteArray& data);
	/// Reads a PS5 param.json: the default language's titleName and titleId.
	std::optional<std::pair<QString, QString>> ParseParamJson(const QByteArray& data);

	/// A game folder, or nullopt: PS4 (eboot.bin + sce_sys/param.sfo), PS5 (eboot.bin + sce_sys/param.json)
	/// or PS3 (a disc folder with PS3_GAME/PARAM.SFO, or an installed game with PARAM.SFO and USRDIR/EBOOT.BIN).
	std::optional<Game> ReadGameDir(const QString& dir);
	/// A game file, or nullopt: a PSP game (.iso, .cso, .pbp) or a PS3 disc image (.iso). The answer is
	/// remembered for as long as the file's size and date stay the same, and the game's pictures are
	/// copied out of the file once, into ArnaSX2's cache folder.
	std::optional<Game> ReadGameFile(const QString& file);
	/// Either of the two above, by what `path` is.
	std::optional<Game> ReadGame(const QString& path);
	/// Every game under @p roots (searched three levels deep).
	std::vector<Game> Scan(const QStringList& roots);

	/// Where the picture copied out of a game file is kept: `which` is "icon0" or "pic1". The core's
	/// cover lookup (GameList::GetCoverImagePathForEntry) builds the same name, so keep the two in step.
	QString ArtCachePath(const QString& game_path, const char* which);

	/// PS3: true once the console's system software has been installed into the PS3 engine. No PS3 game
	/// starts without it.
	bool PS3FirmwareInstalled();

	/// PS4/PS5 .pkg installer files under @p roots (same depth as Scan). The engines cannot run these:
	/// a game has to be unpacked into a folder first, which ArnaSX2 does not do.
	QStringList FindPackages(const QStringList& roots);

	/// What a PKG extractor tool left in a folder: the content folder (the one holding sce_sys/param.sfo),
	/// found up to three levels down whatever layout the tool uses.
	struct Unpacked
	{
		QString dir;
		QString title_id;
		QString category; // param.sfo CATEGORY: "gd" game, "gp" update (patch), "ac" add-on
		bool has_eboot = false;
	};
	std::optional<Unpacked> FindUnpacked(const QString& root);
	/// Where unpacked content belongs under @p games_dir so shadPS4 finds it: a game in "<TITLE_ID>",
	/// an update in "<its game's folder>-UPDATE". Empty with @p reason when it should not be placed
	/// (already there, an add-on, nothing playable).
	QString PlacementFor(const Unpacked& content, const QString& games_dir, const std::vector<Game>& existing, QString* reason);

	QStringList Folders();
	void SetFolders(const QStringList& folders);

	/// The bundled emulator for @p platform (ps4/ or ps5/ next to ArnaSX2), or empty when missing.
	/// Start of the name of the folder a .pkg is unpacked into before the game is moved into place.
	/// The library scan skips these.
	inline constexpr char UNPACK_FOLDER_PREFIX[] = "_arnasx2_unpacking_";

	/// A "PS2 Classic" for PS4 is a PS2 game inside the console maker's own PS2 player: the game folder
	/// holds the PS2 disc as an .iso file. Older ones keep it as image/disc01.iso (disc02.iso... for
	/// more discs); newer ones in a folder named after the PS2 game, such as
	/// "SLUS21292#v1.00/SLUS21292#v1.00.iso". Returns the disc images in order, or nothing when the
	/// folder is an ordinary PS4 game (those do not carry .iso files).
	QStringList PS2ClassicDiscs(const QString& game_dir);

	QString EmulatorPath(Platform platform);

	/// True when the bundled engine is ArnaSX2's own build (it has options the official build does
	/// not know, and an unknown option stops the engine).
	bool EngineHasArnaFixes(Platform platform);

	/// True when the bundled engine knows this command-line option (its text is in the engine's
	/// program file). An engine stops on an option it does not know, so ask before passing a newer one.
	bool EngineSupportsOption(Platform platform, const char* option);
	/// The same test for any program file.
	bool FileContainsText(const QString& path, const QByteArray& text);
	/// The folder the emulator runs in and keeps its data in. Windows: next to its exe (portable, as
	/// shipped). Linux: ArnaSX2's data folder, because the AppImage's own folder is read-only.
	/// For PS4 the folder holds "user", which makes shadPS4 keep everything there.
	QString WorkingDirectory(Platform platform);
	/// Command-line arguments that start @p game in its emulator. `full_screen` and `engine_log` matter
	/// for PS3 and PSP only: the PS4 engine reads full screen from its settings file, the PS5 engine
	/// gets it with its other options, and both print their log where ArnaSX2 captures it.
	QStringList LaunchArguments(const Game& game, bool full_screen = false, const QString& engine_log = QString());
} // namespace NextGenGames
