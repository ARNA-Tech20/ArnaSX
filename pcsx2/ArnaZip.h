// SPDX-FileCopyrightText: 2026 ArnaSX2 (Ricky Azwan / ARNA-Tech20)
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Defs.h"

#include <string>
#include <vector>

/// ArnaSX2: small zip helpers for the frontend (libzip lives in the core).
namespace ArnaZip
{
	/// Writes every file in @p zip whose path contains @p folder (e.g. "/PATCHES/") and ends with
	/// @p suffix (e.g. ".xml") into @p dest_dir, flattened to its file name. Returns the count written,
	/// or -1 when @p zip is not a readable archive.
	int ExtractMatching(const std::vector<u8>& zip, const std::string& folder, const std::string& suffix, const std::string& dest_dir);
} // namespace ArnaZip
