// SPDX-FileCopyrightText: 2026 ArnaSX2 (Ricky Azwan / ARNA-Tech20)
// SPDX-License-Identifier: GPL-3.0+

#pragma once

class QWidget;

/// ArnaSX2: checks github.com/ARNA-Tech20/ArnaSX2 for a newer v1.0.N release and installs it
/// (Windows: download the matching zip, unpack it over this folder once ArnaSX2 has closed, restart).
namespace ArnaUpdater
{
	/// The v1.0.N number this build was published as, or 0 for a local build.
	int CurrentBuildNumber();

	/// @param user_requested show "you're up to date" and errors, and ignore a skipped version.
	void Check(QWidget* parent, bool user_requested);
}
