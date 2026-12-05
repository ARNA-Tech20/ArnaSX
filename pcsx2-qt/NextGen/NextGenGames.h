// SPDX-FileCopyrightText: 2026 ArnaSX2 (Ricky Azwan / ARNA-Tech20)
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include <QtCore/QString>
#include <QtCore/QStringList>

#include <optional>
#include <vector>

/// ArnaSX2: PS4 and PS5 games, run by the bundled shadPS4 (PS4) and KytyPS5 (PS5, experimental) on PC.
namespace NextGenGames
{
	enum class Platform { PS4, PS5 };

	struct Game
	{
		Platform platform;
		QString title;
		QString title_id; // CUSA12345 / PPSA01234
		QString dir;      // the folder holding eboot.bin
		QString icon;     // sce_sys/icon0.png, if there is one
		QString backdrop; // sce_sys/pic1.png or pic0.png, if there is one
		QString app_version; // PS4: APP_VER (from the -UPDATE folder when there is one), e.g. "01.09"
	};

	/// One UTF-8 string from a PS4 param.sfo (e.g. "APP_VER"), or empty.
	QString SfoString(const QByteArray& data, const char* key);

	/// Reads a PS4 param.sfo: TITLE and TITLE_ID. Nullopt when it is not one.
	std::optional<std::pair<QString, QString>> ParseParamSfo(const QByteArray& data);
	/// Reads a PS5 param.json: the default language's titleName and titleId.
	std::optional<std::pair<QString, QString>> ParseParamJson(const QByteArray& data);

	/// A game folder (eboot.bin + sce_sys/param.sfo or param.json), or nullopt.
	std::optional<Game> ReadGameDir(const QString& dir);
	/// Every game folder under @p roots (searched three levels deep).
	std::vector<Game> Scan(const QStringList& roots);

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
	/// Command-line arguments that start @p game in its emulator.
	QStringList LaunchArguments(const Game& game);
} // namespace NextGenGames
