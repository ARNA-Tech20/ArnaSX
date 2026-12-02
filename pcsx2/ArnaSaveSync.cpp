// SPDX-FileCopyrightText: 2026 ArnaSX2 (Ricky Azwan / ARNA-Tech20)
// SPDX-License-Identifier: GPL-3.0+

#include "ArnaSaveSync.h"

#include "Config.h"
#include "Host.h"

#include "common/Console.h"
#include "common/StringUtil.h"

#include "fmt/format.h"

#include <chrono>
#include <ctime>
#include <filesystem>
#include <mutex>
#include <system_error>
#include <unordered_map>

namespace fs = std::filesystem;

namespace
{
	// Drive for desktop and the Android Drive client round times differently; inside this, the copies are the same.
	constexpr auto TOLERANCE = std::chrono::seconds(2);

	std::mutex s_mutex;
	std::string s_last_summary;

	fs::path U8(const std::string& s) { return fs::path(reinterpret_cast<const char8_t*>(s.c_str())); }

	std::string Name(const fs::path& p)
	{
		const std::u8string u = p.filename().u8string();
		return std::string(reinterpret_cast<const char*>(u.data()), u.size());
	}

	/// Plain .ps2 file cards in @p dir, keyed by lower-case name.
	std::unordered_map<std::string, fs::path> Cards(const fs::path& dir)
	{
		std::unordered_map<std::string, fs::path> cards;
		std::error_code ec;
		for (const fs::directory_entry& e : fs::directory_iterator(dir, ec))
		{
			if (!e.is_regular_file(ec))
				continue;
			const std::string name = Name(e.path());
			// .ps2 = PS2 cards, .mcd = the shared PS1 card (pcsx-card1.mcd)
			if (name.size() > 4 && (StringUtil::EndsWithNoCase(name, ".ps2") || StringUtil::EndsWithNoCase(name, ".mcd")))
				cards.emplace(StringUtil::toLower(name), e.path());
		}
		return cards;
	}

	/// Copies @p from over @p to through a temporary file and gives it @p from's time.
	bool CopyWithTime(const fs::path& from, const fs::path& to, std::string* error)
	{
		std::error_code ec;
		const fs::file_time_type when = fs::last_write_time(from, ec);
		const fs::path tmp = fs::path(to).concat(".synctmp");
		if (!ec)
			fs::copy_file(from, tmp, fs::copy_options::overwrite_existing, ec);
		if (!ec)
			fs::rename(tmp, to, ec);
		if (!ec)
			fs::last_write_time(to, when, ec);
		if (ec)
		{
			fs::remove(tmp, ec);
			*error = fmt::format("{}: {}", Name(to), ec.message());
			return false;
		}
		return true;
	}

	ArnaSaveSync::Result Run(bool pull)
	{
		ArnaSaveSync::Result result;
		const std::string folder = ArnaSaveSync::GetFolder();
		if (folder.empty())
			return result;

		std::unique_lock lock(s_mutex);
		const fs::path remote_dir = U8(folder);
		const fs::path local_dir = U8(EmuFolders::MemoryCards);
		std::error_code ec;
		if (!fs::is_directory(remote_dir, ec))
		{
			if (pull || !fs::create_directories(remote_dir, ec))
			{
				result.error = fmt::format("Sync folder not found: {}", folder);
				return result;
			}
		}

		const auto remote = Cards(remote_dir);
		const auto local = Cards(local_dir);
		const auto& from_set = pull ? remote : local;
		const auto& to_set = pull ? local : remote;
		const fs::path& to_dir = pull ? local_dir : remote_dir;

		for (const auto& [key, from] : from_set)
		{
			const fs::file_time_type from_time = fs::last_write_time(from, ec);
			if (ec)
				continue;
			const auto existing = to_set.find(key);
			fs::path to = to_dir / from.filename();
			if (existing != to_set.end())
			{
				to = existing->second; // keep the other side's spelling of the name
				const fs::file_time_type to_time = fs::last_write_time(to, ec);
				if (!ec && from_time <= to_time + TOLERANCE)
					continue;
				if (pull)
					fs::copy_file(to, fs::path(to).concat(".syncbak"), fs::copy_options::overwrite_existing, ec);
			}
			std::string error;
			if (CopyWithTime(from, to, &error))
				(pull ? result.pulled : result.pushed)++;
			else
				result.error = error;
		}
		return result;
	}
} // namespace

std::string ArnaSaveSync::GetFolder()
{
	return Host::GetBaseStringSettingValue("ArnaSX2", "SyncFolder", "");
}

ArnaSaveSync::Result ArnaSaveSync::Pull()
{
	Result r = Run(true);
	Record("pull", r);
	return r;
}

ArnaSaveSync::Result ArnaSaveSync::Push()
{
	Result r = Run(false);
	Record("push", r);
	return r;
}

void ArnaSaveSync::Record(const char* what, const Result& result)
{
	if (GetFolder().empty())
		return;
	char when[32];
	const std::time_t now = std::time(nullptr);
	std::strftime(when, sizeof(when), "%Y-%m-%d %H:%M", std::localtime(&now));
	std::string line = result.error.empty() ?
						   fmt::format("{}  {}: {} card(s)", when, what, result.pulled + result.pushed) :
						   fmt::format("{}  {} failed: {}", when, what, result.error);
	if (result.error.empty())
		Console.WriteLn("(ArnaSaveSync) %s", line.c_str());
	else
		Console.Warning("(ArnaSaveSync) %s", line.c_str());
	std::unique_lock lock(s_mutex);
	s_last_summary = std::move(line);
}

std::string ArnaSaveSync::LastSummary()
{
	std::unique_lock lock(s_mutex);
	return s_last_summary;
}
