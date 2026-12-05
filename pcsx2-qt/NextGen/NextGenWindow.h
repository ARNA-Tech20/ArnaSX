// SPDX-FileCopyrightText: 2026 ArnaSX2 (Ricky Azwan / ARNA-Tech20)
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include <QtCore/QStringList>

class QString;
class QWidget;

/// ArnaSX2: the PS4 & PS5 library window (Tools > PS4 && PS5 Games, or Ctrl+4).
namespace NextGenWindow
{
	void Show(QWidget* parent);
	/// Starts the PS4/PS5 game in @p game_dir in its emulator (one at a time), and records its play time.
	void Play(QWidget* parent, const QString& game_dir);

	/// True when `path` is the folder of a PS4 or PS5 game (what a game shortcut passes on the command line).
	bool IsGameFolder(const QString& path);
	/// Performance profile (and, for PS4, patches) for the game in @p game_dir.
	void ShowGameSettings(QWidget* parent, const QString& game_dir);
	/// Copies the player's own PS4 system files (from a folder they pick) to where shadPS4 needs them.
	void ImportPS4SystemFiles(QWidget* parent);
	void ImportPS5SystemFiles(QWidget* parent);

	/// For a PS4 game that is a PS2 Classic: the PS2 disc ArnaSX2's PS2 engine should play instead of
	/// handing the game to the PS4 engine. Empty for any other game, or when the user chose the PS4
	/// engine in the notice (shown the first time for each game). `cancelled` is set when the user
	/// backed out, and then nothing should start.
	QString PS2ClassicDiscToPlay(QWidget* parent, const QString& game_dir, const QString& title, bool* cancelled);
	/// Downloads the newest community game patches for PS4 games.
	void UpdatePS4Patches(QWidget* parent);
	/// The .pkg files found in the game folders at the last library refresh (they need unpacking).
	QStringList Packages();
	/// Unpacks every .pkg in the game folders with the PKG extractor tool the player added, and places
	/// the results (games, updates) where the PS4 engine finds them.
	void UnpackPackages(QWidget* parent);
	/// Explains why .pkg files do not show as games and what to do with them.
	void ShowPackageHelp(QWidget* parent);
	/// Lists PS4/PS5 games from the PS4 & PS5 game folders in the main library too.
	void RegisterWithGameList();
}
