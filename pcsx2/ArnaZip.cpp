// SPDX-FileCopyrightText: 2026 ArnaSX2 (Ricky Azwan / ARNA-Tech20)
// SPDX-License-Identifier: GPL-3.0+

#include "ArnaZip.h"

#include "common/FileSystem.h"
#include "common/Path.h"
#include "common/StringUtil.h"
#include "common/ZipHelpers.h"

int ArnaZip::ExtractMatching(const std::vector<u8>& zip, const std::string& folder, const std::string& suffix, const std::string& dest_dir)
{
	zip_error_t ze;
	zip_error_init(&ze);
	auto archive = zip_open_buffer_managed(zip.data(), zip.size(), ZIP_RDONLY, 0, &ze);
	zip_error_fini(&ze);
	if (!archive)
		return -1;
	FileSystem::EnsureDirectoryExists(dest_dir.c_str(), true);
	int written = 0;
	const zip_int64_t count = zip_get_num_entries(archive.get(), 0);
	for (zip_int64_t i = 0; i < count; i++)
	{
		const char* name_c = zip_get_name(archive.get(), static_cast<zip_uint64_t>(i), 0);
		if (!name_c)
			continue;
		const std::string_view name(name_c);
		if (name.find(folder) == std::string_view::npos || !StringUtil::EndsWithNoCase(name, suffix))
			continue;
		const std::string_view file = Path::GetFileName(name);
		// Only plain file names: no "..", no separators left after taking the last component.
		if (file.empty() || file == "." || file == ".." || file.find_first_of("/\\:") != std::string_view::npos)
			continue;
		auto zf = zip_fopen_index_managed(archive.get(), static_cast<zip_uint64_t>(i), 0);
		if (!zf)
			continue;
		const std::optional<std::vector<u8>> data = ReadFileInZipToContainer<std::vector<u8>>(zf.get());
		if (!data.has_value() || data->size() > 16 * 1024 * 1024)
			continue;
		if (FileSystem::WriteBinaryFile(Path::Combine(dest_dir, file).c_str(), data->data(), data->size()))
			written++;
	}
	return written;
}
