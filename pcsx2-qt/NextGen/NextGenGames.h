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
	};

	/// Reads a PS4 param.sfo: TITLE and TITLE_ID. Nullopt when it is not one.
	std::optional<std::pair<QString, QString>> ParseParamSfo(const QByteArray& data);
	/// Reads a PS5 param.json: the default language's titleName and titleId.
	std::optional<std::pair<QString, QString>> ParseParamJson(const QByteArray& data);

	/// A game folder (eboot.bin + sce_sys/param.sfo or param.json), or nullopt.
	std::optional<Game> ReadGameDir(const QString& dir);
	/// Every game folder under @p roots (searched three levels deep).
	std::vector<Game> Scan(const QStringList& roots);

	QStringList Folders();
	void SetFolders(const QStringList& folders);

	/// The bundled emulator for @p platform (ps4/ or ps5/ next to ArnaSX2), or empty when missing.
	QString EmulatorPath(Platform platform);
	/// Command-line arguments that start @p game in its emulator.
	QStringList LaunchArguments(const Game& game);
} // namespace NextGenGames
