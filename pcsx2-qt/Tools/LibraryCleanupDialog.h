// SPDX-FileCopyrightText: 2026 ArnaSX2 (Ricky Azwan / ARNA-Tech20)
// SPDX-License-Identifier: GPL-3.0+

#pragma once

class QWidget;

/// ArnaSX2: Tools > Clean Up Library. Finds duplicate games, disc images that would be smaller as CHD,
/// and file names that don't say which game they are, and fixes the ones the player ticks.
namespace LibraryCleanupDialog
{
	/// @param rescan called after files were moved or renamed, so the library can refresh.
	void Show(QWidget* parent, void (*rescan)());
}
