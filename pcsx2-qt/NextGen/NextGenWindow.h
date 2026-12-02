// SPDX-FileCopyrightText: 2026 ArnaSX2 (Ricky Azwan / ARNA-Tech20)
// SPDX-License-Identifier: GPL-3.0+

#pragma once

class QString;
class QWidget;

/// ArnaSX2: the PS4 & PS5 library window (Tools > PS4 && PS5 Games, or Ctrl+4).
namespace NextGenWindow
{
	void Show(QWidget* parent);
	/// Starts the PS4/PS5 game in @p game_dir in its emulator (one at a time), and records its play time.
	void Play(QWidget* parent, const QString& game_dir);
	/// Performance profile (and, for PS4, patches) for the game in @p game_dir.
	void ShowGameSettings(QWidget* parent, const QString& game_dir);
	/// Lists PS4/PS5 games from the PS4 & PS5 game folders in the main library too.
	void RegisterWithGameList();
}
