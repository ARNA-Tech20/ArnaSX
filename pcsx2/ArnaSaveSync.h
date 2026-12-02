// SPDX-FileCopyrightText: 2026 ArnaSX2 (Ricky Azwan / ARNA-Tech20)
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include <string>

/// ArnaSX2: keeps memory cards (.ps2 file cards and the shared PS1 card, pcsx-card1.mcd) in step with the Android build through a sync folder,
/// normally "ArnaSX2 Sync" inside Google Drive for desktop (e.g. G:\My Drive\ArnaSX2 Sync).
/// Per card name (case-insensitive) the newer copy wins: pulled before a game boots, pushed after it
/// shuts down. A local card that gets replaced is kept first as "<name>.syncbak".
namespace ArnaSaveSync
{
	struct Result
	{
		int pulled = 0;
		int pushed = 0;
		std::string error;
	};

	/// The configured folder ([ArnaSX2] SyncFolder), or empty when sync is off.
	std::string GetFolder();

	Result Pull();
	Result Push();

	/// Logs and stores a one-line summary for the settings dialog.
	void Record(const char* what, const Result& result);
	std::string LastSummary();
}
