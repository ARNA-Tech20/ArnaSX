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

	QStringList Folders();
	void SetFolders(const QStringList& folders);

	/// The bundled emulator for @p platform (ps4/ or ps5/ next to ArnaSX2), or empty when missing.
	QString EmulatorPath(Platform platform);
	/// The folder the emulator runs in and keeps its data in. Windows: next to its exe (portable, as
	/// shipped). Linux: ArnaSX2's data folder, because the AppImage's own folder is read-only.
	/// For PS4 the folder holds "user", which makes shadPS4 keep everything there.
	QString WorkingDirectory(Platform platform);
	/// Command-line arguments that start @p game in its emulator.
	QStringList LaunchArguments(const Game& game);
} // namespace NextGenGames
