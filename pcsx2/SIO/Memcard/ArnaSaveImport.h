// SPDX-FileCopyrightText: 2026 ArnaSX2 (Ricky Azwan / ARNA-Tech20)
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "common/Pcsx2Types.h"

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

class Error;

/// ArnaSX2: imports PS2 save files downloaded from the internet into a memory card.
/// Formats: EMS (.psu), Action Replay MAX (.max, LZARI) and CodeBreaker (.cbs, RC4 + zlib).
/// Format details follow mymc / mymcplusplus (GPL-3.0). Needs proper testing with real downloaded saves.
namespace ArnaSaveImport
{
	struct SaveFile
	{
		std::string name;
		std::vector<u8> data;
	};

	struct SaveData
	{
		std::string format;   // "psu", "max" or "cbs"
		std::string dir_name; // the save directory on the card, e.g. "BASLUS-20448-0000D"
		std::vector<SaveFile> files;

		u64 TotalBytes() const;
	};

	/// Parses a save file held in memory. Pure function: no file system access.
	std::optional<SaveData> ParseSave(std::span<const u8> bytes, Error* error);

	/// True for a name that is safe to create inside a memory card folder
	/// (no path separators, no "..", no characters Windows rejects, 1-31 characters).
	bool IsSafeName(std::string_view name);

	/// LZARI (Okumura) decoder as used by MAX Drive. Returns nullopt on corrupt input.
	std::optional<std::vector<u8>> LzariDecode(std::span<const u8> src, size_t out_length);

	/// Imports @p save into the memory card at @p card_path (a .ps2 file card or a folder card).
	/// A file card is backed up to "<card>.bak" first. Refuses when the save already exists on the card
	/// unless @p overwrite. The card must not be in use by a running game.
	bool ImportIntoCard(const std::string& card_path, const SaveData& save, bool overwrite, Error* error);

	/// Reads @p save_path, parses it and imports it. @p out_dir_name receives the save's directory name.
	bool ImportFileIntoCard(const std::string& card_path, const std::string& save_path, bool overwrite,
		std::string* out_dir_name, Error* error);

	/// True when the card at @p card_path already holds a save directory called @p dir_name.
	bool CardHasSave(const std::string& card_path, const std::string& dir_name);
} // namespace ArnaSaveImport
