// SPDX-FileCopyrightText: 2026 ArnaSX2 (Ricky Azwan / ARNA-Tech20)
// SPDX-License-Identifier: GPL-3.0+
//
// Save formats and the LZARI decoder follow mymc by Ross Ridge and mymcplusplus (GPL-3.0).

#include "ArnaSaveImport.h"

#include "common/Error.h"

#include <zlib.h>

#include <algorithm>
#include <array>
#include <cstring>

#ifndef ARNA_SAVEIMPORT_STANDALONE_TEST
#include "SIO/Memcard/MemoryCardFile.h"
#include "SIO/Memcard/MemoryCardFolder.h"
#include "VMManager.h"

#include "common/Console.h"
#include "common/FileSystem.h"
#include "common/Path.h"
#endif

namespace
{
	constexpr size_t DIRENT_SIZE = 512;

	constexpr u16 DF_FILE = 0x0010;
	constexpr u16 DF_DIR = 0x0020;
	constexpr u16 DF_EXISTS = 0x8000;

	u16 ReadU16(const u8* p) { return static_cast<u16>(p[0] | (p[1] << 8)); }
	u32 ReadU32(const u8* p) { return static_cast<u32>(p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<u32>(p[3]) << 24)); }

	std::string ZeroTerminated(const u8* p, size_t max_len)
	{
		size_t len = 0;
		while (len < max_len && p[len] != 0)
			len++;
		return std::string(reinterpret_cast<const char*>(p), len);
	}

	bool ModeIsDir(u16 mode) { return (mode & (DF_FILE | DF_DIR | DF_EXISTS)) == (DF_DIR | DF_EXISTS); }
	bool ModeIsFile(u16 mode) { return (mode & (DF_FILE | DF_DIR | DF_EXISTS)) == (DF_FILE | DF_EXISTS); }

	size_t RoundUp(size_t v, size_t align) { return (v + align - 1) / align * align; }

	bool Fail(Error* error, std::string_view msg)
	{
		Error::SetStringView(error, msg);
		return false;
	}

	bool ValidateNames(const ArnaSaveImport::SaveData& save, Error* error)
	{
		if (!ArnaSaveImport::IsSafeName(save.dir_name))
			return Fail(error, "The save's folder name is not valid.");
		if (save.files.empty())
			return Fail(error, "The save file contains no files.");
		for (const ArnaSaveImport::SaveFile& f : save.files)
		{
			if (!ArnaSaveImport::IsSafeName(f.name))
				return Fail(error, "The save contains a file with an invalid name.");
		}
		return true;
	}

	// ---------------------------------------------------------------- EMS (.psu)
	std::optional<ArnaSaveImport::SaveData> ParsePsu(std::span<const u8> b, Error* error)
	{
		if (b.size() < DIRENT_SIZE * 3)
		{
			Error::SetStringView(error, "The .psu file is too short.");
			return std::nullopt;
		}

		const u8* dir = b.data();
		const u16 dir_mode = ReadU16(dir);
		const u32 entries = ReadU32(dir + 4);
		if (!ModeIsDir(dir_mode) || entries < 2 || !ModeIsDir(ReadU16(dir + DIRENT_SIZE)) ||
			!ModeIsDir(ReadU16(dir + DIRENT_SIZE * 2)))
		{
			Error::SetStringView(error, "Not an EMS (.psu) save file.");
			return std::nullopt;
		}

		ArnaSaveImport::SaveData save;
		save.format = "psu";
		save.dir_name = ZeroTerminated(dir + 64, 448);

		size_t off = DIRENT_SIZE * 3;
		for (u32 i = 0; i < entries - 2; i++)
		{
			if (b.size() - off < DIRENT_SIZE)
			{
				Error::SetStringView(error, "The .psu file ends early.");
				return std::nullopt;
			}
			const u8* ent = b.data() + off;
			if (!ModeIsFile(ReadU16(ent)))
			{
				Error::SetStringView(error, "The .psu save contains a sub-folder, which PS2 saves do not use.");
				return std::nullopt;
			}
			const u32 len = ReadU32(ent + 4);
			off += DIRENT_SIZE;
			if (b.size() - off < len)
			{
				Error::SetStringView(error, "The .psu file ends early.");
				return std::nullopt;
			}
			ArnaSaveImport::SaveFile f;
			f.name = ZeroTerminated(ent + 64, 448);
			f.data.assign(b.begin() + off, b.begin() + off + len);
			save.files.push_back(std::move(f));
			off += RoundUp(len, 1024);
			if (off > b.size())
				off = b.size(); // the last file's padding may be cut short
		}
		return save;
	}

	// ---------------------------------------------------------------- MAX Drive (.max)
	constexpr char MAX_MAGIC[] = "Ps2PowerSave";
	constexpr size_t MAX_HEADER = 0x5C;

	std::optional<ArnaSaveImport::SaveData> ParseMax(std::span<const u8> b, Error* error)
	{
		if (b.size() < MAX_HEADER || std::memcmp(b.data(), MAX_MAGIC, 12) != 0)
		{
			Error::SetStringView(error, "Not a MAX Drive (.max) save file.");
			return std::nullopt;
		}

		const u32 clen = ReadU32(b.data() + 80);
		const u32 file_count = ReadU32(b.data() + 84);
		const u32 length = ReadU32(b.data() + 88);
		if (length == 0 || length > 16 * 1024 * 1024 || file_count == 0 || file_count > 4096)
		{
			Error::SetStringView(error, "The .max save header is not valid.");
			return std::nullopt;
		}

		// Some saves store the uncompressed size in clen; then the rest of the file is the payload.
		std::span<const u8> payload = b.subspan(MAX_HEADER);
		if (clen != length)
		{
			if (clen < 4 || payload.size() < clen - 4)
			{
				Error::SetStringView(error, "The .max file ends early.");
				return std::nullopt;
			}
			payload = payload.first(clen - 4);
		}

		std::optional<std::vector<u8>> raw = ArnaSaveImport::LzariDecode(payload, length);
		if (!raw.has_value())
		{
			Error::SetStringView(error, "The .max save could not be decompressed (corrupt file).");
			return std::nullopt;
		}

		ArnaSaveImport::SaveData save;
		save.format = "max";
		save.dir_name = ZeroTerminated(b.data() + 16, 32);

		const std::vector<u8>& s = raw.value();
		size_t off = 0;
		for (u32 i = 0; i < file_count; i++)
		{
			if (s.size() - off < 36)
			{
				Error::SetStringView(error, "The .max save ends early.");
				return std::nullopt;
			}
			const u32 len = ReadU32(s.data() + off);
			ArnaSaveImport::SaveFile f;
			f.name = ZeroTerminated(s.data() + off + 4, 32);
			off += 36;
			if (s.size() - off < len)
			{
				Error::SetStringView(error, "The .max save ends early.");
				return std::nullopt;
			}
			f.data.assign(s.begin() + off, s.begin() + off + len);
			save.files.push_back(std::move(f));
			off += len;
			off = RoundUp(off + 8, 16) - 8;
			if (off > s.size())
				off = s.size();
		}
		return save;
	}

	// ---------------------------------------------------------------- CodeBreaker (.cbs)
	constexpr std::array<u8, 256> CBS_RC4_S = {
		0x5f, 0x1f, 0x85, 0x6f, 0x31, 0xaa, 0x3b, 0x18, 0x21, 0xb9, 0xce, 0x1c, 0x07, 0x4c, 0x9c, 0xb4,
		0x81, 0xb8, 0xef, 0x98, 0x59, 0xae, 0xf9, 0x26, 0xe3, 0x80, 0xa3, 0x29, 0x2d, 0x73, 0x51, 0x62,
		0x7c, 0x64, 0x46, 0xf4, 0x34, 0x1a, 0xf6, 0xe1, 0xba, 0x3a, 0x0d, 0x82, 0x79, 0x0a, 0x5c, 0x16,
		0x71, 0x49, 0x8e, 0xac, 0x8c, 0x9f, 0x35, 0x19, 0x45, 0x94, 0x3f, 0x56, 0x0c, 0x91, 0x00, 0x0b,
		0xd7, 0xb0, 0xdd, 0x39, 0x66, 0xa1, 0x76, 0x52, 0x13, 0x57, 0xf3, 0xbb, 0x4e, 0xe5, 0xdc, 0xf0,
		0x65, 0x84, 0xb2, 0xd6, 0xdf, 0x15, 0x3c, 0x63, 0x1d, 0x89, 0x14, 0xbd, 0xd2, 0x36, 0xfe, 0xb1,
		0xca, 0x8b, 0xa4, 0xc6, 0x9e, 0x67, 0x47, 0x37, 0x42, 0x6d, 0x6a, 0x03, 0x92, 0x70, 0x05, 0x7d,
		0x96, 0x2f, 0x40, 0x90, 0xc4, 0xf1, 0x3e, 0x3d, 0x01, 0xf7, 0x68, 0x1e, 0xc3, 0xfc, 0x72, 0xb5,
		0x54, 0xcf, 0xe7, 0x41, 0xe4, 0x4d, 0x83, 0x55, 0x12, 0x22, 0x09, 0x78, 0xfa, 0xde, 0xa7, 0x06,
		0x08, 0x23, 0xbf, 0x0f, 0xcc, 0xc1, 0x97, 0x61, 0xc5, 0x4a, 0xe6, 0xa0, 0x11, 0xc2, 0xea, 0x74,
		0x02, 0x87, 0xd5, 0xd1, 0x9d, 0xb7, 0x7e, 0x38, 0x60, 0x53, 0x95, 0x8d, 0x25, 0x77, 0x10, 0x5e,
		0x9b, 0x7f, 0xd8, 0x6e, 0xda, 0xa2, 0x2e, 0x20, 0x4f, 0xcd, 0x8f, 0xcb, 0xbe, 0x5a, 0xe0, 0xed,
		0x2c, 0x9a, 0xd4, 0xe2, 0xaf, 0xd0, 0xa9, 0xe8, 0xad, 0x7a, 0xbc, 0xa8, 0xf2, 0xee, 0xeb, 0xf5,
		0xa6, 0x99, 0x28, 0x24, 0x6c, 0x2b, 0x75, 0x5d, 0xf8, 0xd3, 0x86, 0x17, 0xfb, 0xc0, 0x7b, 0xb3,
		0x58, 0xdb, 0xc7, 0x4b, 0xff, 0x04, 0x50, 0xe9, 0x88, 0x69, 0xc9, 0x2a, 0xab, 0xfd, 0x5b, 0x1b,
		0x8a, 0xd9, 0xec, 0x27, 0x44, 0x0e, 0x33, 0xc8, 0x6b, 0x93, 0x32, 0x48, 0xb6, 0x30, 0x43, 0xa5};

	void Rc4Crypt(std::vector<u8>& t)
	{
		std::array<u8, 256> s = CBS_RC4_S;
		u32 j = 0;
		for (size_t ii = 0; ii < t.size(); ii++)
		{
			const u32 i = static_cast<u32>((ii + 1) % 256);
			j = (j + s[i]) % 256;
			std::swap(s[i], s[j]);
			t[ii] ^= s[(s[i] + s[j]) % 256];
		}
	}

	std::optional<ArnaSaveImport::SaveData> ParseCbs(std::span<const u8> b, Error* error)
	{
		if (b.size() < 12 || std::memcmp(b.data(), "CFU\0", 4) != 0)
		{
			Error::SetStringView(error, "Not a CodeBreaker (.cbs) save file.");
			return std::nullopt;
		}
		const u32 hlen = ReadU32(b.data() + 8);
		if (hlen < 92 + 32 || b.size() < hlen)
		{
			Error::SetStringView(error, "The .cbs header is not valid.");
			return std::nullopt;
		}
		const u32 dlen = ReadU32(b.data() + 12);
		const u32 flen = ReadU32(b.data() + 16);
		if (dlen == 0 || dlen > 16 * 1024 * 1024)
		{
			Error::SetStringView(error, "The .cbs header is not valid.");
			return std::nullopt;
		}

		// flen is either the whole file's length or only the compressed body's.
		const size_t avail = b.size() - hlen;
		const size_t body_len = std::min<size_t>(avail, flen);
		if (body_len != flen && body_len != static_cast<size_t>(flen) - hlen)
		{
			Error::SetStringView(error, "The .cbs file ends early.");
			return std::nullopt;
		}
		std::vector<u8> body(b.begin() + hlen, b.begin() + hlen + body_len);
		Rc4Crypt(body);

		std::vector<u8> out(dlen);
		z_stream zs = {};
		if (inflateInit(&zs) != Z_OK)
		{
			Error::SetStringView(error, "Could not start zlib.");
			return std::nullopt;
		}
		zs.next_in = body.data();
		zs.avail_in = static_cast<uInt>(body.size());
		zs.next_out = out.data();
		zs.avail_out = static_cast<uInt>(out.size());
		const int zr = inflate(&zs, Z_FINISH);
		const size_t produced = out.size() - zs.avail_out;
		inflateEnd(&zs);
		if (zr != Z_STREAM_END && zr != Z_OK && zr != Z_BUF_ERROR)
		{
			Error::SetStringView(error, "The .cbs save could not be decompressed (corrupt file).");
			return std::nullopt;
		}
		out.resize(produced);

		ArnaSaveImport::SaveData save;
		save.format = "cbs";
		save.dir_name = ZeroTerminated(b.data() + 20, 32);

		size_t off = 0;
		while (off < out.size())
		{
			if (out.size() - off < 64)
			{
				Error::SetStringView(error, "The .cbs save ends early.");
				return std::nullopt;
			}
			const u8* h = out.data() + off;
			const u32 size = ReadU32(h + 16);
			const u16 mode = ReadU16(h + 20);
			if (!ModeIsFile(mode))
			{
				Error::SetStringView(error, "The .cbs save contains a sub-folder, which PS2 saves do not use.");
				return std::nullopt;
			}
			ArnaSaveImport::SaveFile f;
			f.name = ZeroTerminated(h + 32, 32);
			off += 64;
			if (out.size() - off < size)
			{
				Error::SetStringView(error, "The .cbs save ends early.");
				return std::nullopt;
			}
			f.data.assign(out.begin() + off, out.begin() + off + size);
			save.files.push_back(std::move(f));
			off += size;
		}
		return save;
	}

	// ---------------------------------------------------------------- LZARI (Okumura)
	class LzariDecoder
	{
	public:
		static constexpr int HIST_LEN = 4096;
		static constexpr int MIN_MATCH_LEN = 3;
		static constexpr int MAX_MATCH_LEN = 60;
		static constexpr s64 QUADRANT1 = 1 << 15;
		static constexpr s64 QUADRANT2 = QUADRANT1 * 2;
		static constexpr s64 QUADRANT3 = QUADRANT1 * 3;
		static constexpr s64 QUADRANT4 = QUADRANT1 * 4;
		static constexpr s64 MAX_CUM = QUADRANT1 - 1;
		static constexpr int MAX_CHAR = 256 + MAX_MATCH_LEN - MIN_MATCH_LEN + 1;

		explicit LzariDecoder(std::span<const u8> src)
			: m_src(src)
		{
			for (int i = 0; i <= MAX_CHAR; i++)
				m_sym_cum[i] = i;
			m_symbol_to_char[0] = 0;
			for (int i = 1; i <= MAX_CHAR; i++)
				m_symbol_to_char[i] = i - 1;
			m_sym_freq[0] = 0;
			for (int i = 1; i <= MAX_CHAR; i++)
				m_sym_freq[i] = 1;
			m_position_cum[HIST_LEN] = 0;
			s64 a = 0;
			for (int i = HIST_LEN; i > 0; i--)
			{
				a += 10000 / (200 + i);
				m_position_cum[i - 1] = a;
			}
		}

		bool Decode(std::vector<u8>& out, size_t out_length)
		{
			out.assign(out_length, 0);
			m_code = 0;
			for (int i = 0; i < 17; i++)
				m_code = m_code * 2 + NextBit();

			std::array<u8, HIST_LEN> history;
			std::fill(history.begin(), history.begin() + (HIST_LEN - MAX_MATCH_LEN), 0x20);
			std::fill(history.begin() + (HIST_LEN - MAX_MATCH_LEN), history.end(), 0);
			int hist_pos = HIST_LEN - MAX_MATCH_LEN;

			size_t outpos = 0;
			while (outpos < out_length)
			{
				int ch;
				if (!DecodeChar(&ch))
					return false;
				if (ch >= 0x100)
				{
					int pos;
					if (!DecodePosition(&pos))
						return false;
					const int length = ch - 0x100 + MIN_MATCH_LEN;
					const int base = ((hist_pos - pos - 1) % HIST_LEN + HIST_LEN) % HIST_LEN;
					for (int off = 0; off < length && outpos < out_length; off++)
					{
						const u8 c = history[(base + off) % HIST_LEN];
						out[outpos++] = c;
						history[hist_pos] = c;
						hist_pos = (hist_pos + 1) % HIST_LEN;
					}
				}
				else
				{
					out[outpos++] = static_cast<u8>(ch);
					history[hist_pos] = static_cast<u8>(ch);
					hist_pos = (hist_pos + 1) % HIST_LEN;
				}
			}
			return true;
		}

	private:
		s64 NextBit()
		{
			// MSB first; zero bits past the end, like the reference's 32 padding bits.
			const size_t byte = m_bitpos >> 3;
			s64 bit = 0;
			if (byte < m_src.size())
				bit = (m_src[byte] >> (7 - (m_bitpos & 7))) & 1;
			m_bitpos++;
			return bit;
		}

		void Normalize()
		{
			for (;;)
			{
				if (m_low < QUADRANT2)
				{
					if (m_low < QUADRANT1 || m_high > QUADRANT3)
					{
						if (m_high > QUADRANT2)
							break;
					}
					else
					{
						m_low -= QUADRANT1;
						m_code -= QUADRANT1;
						m_high -= QUADRANT1;
					}
				}
				else
				{
					m_low -= QUADRANT2;
					m_code -= QUADRANT2;
					m_high -= QUADRANT2;
				}
				m_low *= 2;
				m_high *= 2;
				m_code = m_code * 2 + NextBit();
			}
		}

		bool DecodeChar(int* out_char)
		{
			const s64 range = m_high - m_low;
			const s64 max_cum_freq = m_sym_cum[MAX_CHAR];
			if (range <= 0 || max_cum_freq <= 0)
				return false;
			const s64 n = ((m_code - m_low + 1) * max_cum_freq - 1) / range;
			// bisect_right(sym_cum, n, lo=1): first index >= 1 whose value is > n.
			int lo = 1, hi = MAX_CHAR + 1;
			while (lo < hi)
			{
				const int mid = (lo + hi) / 2;
				if (n < m_sym_cum[mid])
					hi = mid;
				else
					lo = mid + 1;
			}
			const int i = lo;
			if (i < 1 || i > MAX_CHAR)
				return false;
			m_high = m_low + m_sym_cum[i] * range / max_cum_freq;
			m_low += m_sym_cum[i - 1] * range / max_cum_freq;
			const int symbol = MAX_CHAR + 1 - i;
			Normalize();
			*out_char = m_symbol_to_char[symbol];
			UpdateModel(symbol);
			return true;
		}

		void UpdateModel(int symbol)
		{
			if (m_sym_cum[MAX_CHAR] >= MAX_CUM)
			{
				s64 c = 0;
				for (int i = MAX_CHAR; i > 0; i--)
				{
					m_sym_cum[MAX_CHAR - i] = c;
					const s64 a = (m_sym_freq[i] + 1) / 2;
					m_sym_freq[i] = a;
					c += a;
				}
				m_sym_cum[MAX_CHAR] = c;
			}
			const s64 freq = m_sym_freq[symbol];
			int new_symbol = symbol;
			while (m_sym_freq[new_symbol - 1] == freq)
				new_symbol--;
			if (new_symbol != symbol)
				std::swap(m_symbol_to_char[new_symbol], m_symbol_to_char[symbol]);
			m_sym_freq[new_symbol] = freq + 1;
			for (int i = MAX_CHAR - new_symbol + 1; i <= MAX_CHAR; i++)
				m_sym_cum[i]++;
		}

		bool DecodePosition(int* out_pos)
		{
			const s64 range = m_high - m_low;
			const s64 max_cum = m_position_cum[0];
			if (range <= 0)
				return false;
			const s64 x = ((m_code - m_low + 1) * max_cum - 1) / range;
			// search(): position_cum is decreasing; find the boundary as the reference does.
			int c = 1, s = HIST_LEN;
			for (;;)
			{
				const int a = (s + c) / 2;
				if (m_position_cum[a] <= x)
					s = a;
				else
					c = a + 1;
				if (c >= s)
					break;
			}
			const int pos = c - 1;
			if (pos < 0 || pos >= HIST_LEN)
				return false;
			m_high = m_low + m_position_cum[pos] * range / max_cum;
			m_low += m_position_cum[pos + 1] * range / max_cum;
			Normalize();
			*out_pos = pos;
			return true;
		}

		std::span<const u8> m_src;
		size_t m_bitpos = 0;
		s64 m_high = QUADRANT4;
		s64 m_low = 0;
		s64 m_code = 0;
		std::array<s64, MAX_CHAR + 1> m_sym_cum{};
		std::array<s64, MAX_CHAR + 1> m_sym_freq{};
		std::array<int, MAX_CHAR + 1> m_symbol_to_char{};
		std::array<s64, HIST_LEN + 1> m_position_cum{};
	};
} // namespace

u64 ArnaSaveImport::SaveData::TotalBytes() const
{
	u64 total = 0;
	for (const SaveFile& f : files)
		total += f.data.size();
	return total;
}

bool ArnaSaveImport::IsSafeName(std::string_view name)
{
	if (name.empty() || name.size() > 31 || name == "." || name == "..")
		return false;
	if (name.back() == ' ' || name.back() == '.')
		return false; // Windows strips these, which would rename the entry
	for (const char ch : name)
	{
		const unsigned char c = static_cast<unsigned char>(ch);
		if (c < 0x20 || c == 0x7f || c >= 0x80)
			return false;
		if (std::strchr("/\\:*?\"<>|", ch) != nullptr)
			return false;
	}
	if (name.starts_with("_pcsx2_"))
		return false; // reserved by folder memory cards
	return true;
}

std::optional<std::vector<u8>> ArnaSaveImport::LzariDecode(std::span<const u8> src, size_t out_length)
{
	LzariDecoder dec(src);
	std::vector<u8> out;
	if (!dec.Decode(out, out_length))
		return std::nullopt;
	return out;
}

std::optional<ArnaSaveImport::SaveData> ArnaSaveImport::ParseSave(std::span<const u8> bytes, Error* error)
{
	std::optional<SaveData> save;
	if (bytes.size() >= 12 && std::memcmp(bytes.data(), MAX_MAGIC, 12) == 0)
		save = ParseMax(bytes, error);
	else if (bytes.size() >= 4 && std::memcmp(bytes.data(), "CFU\0", 4) == 0)
		save = ParseCbs(bytes, error);
	else
		save = ParsePsu(bytes, error);

	if (save.has_value() && !ValidateNames(save.value(), error))
		return std::nullopt;
	return save;
}

#ifndef ARNA_SAVEIMPORT_STANDALONE_TEST

namespace
{
	Pcsx2Config::McdOptions FolderConfig()
	{
		Pcsx2Config::McdOptions config;
		config.Enabled = true;
		config.Type = MemoryCardType::Folder;
		return config;
	}

	// File card bytes -> folder card at @p folder (the same two-pass conversion as Settings > Convert).
	bool FileCardToFolder(std::vector<u8> card, const std::string& folder, Error* error)
	{
		FileMcd_InsertECC(card); // MemCard PRO / SD2PSX style cards come without ECC
		if (card.size() != static_cast<size_t>(FolderMemoryCard::TotalSizeRaw))
			return Fail(error, "Only standard 8 MB memory cards can receive imported saves.");

		const Pcsx2Config::McdOptions config = FolderConfig();
		for (int pass = 0; pass < 2; pass++)
		{
			const bool simulate = (pass == 0);
			FolderMemoryCard mc;
			mc.Open(folder, config, 0, false, "", simulate);
			for (size_t address = 0; address < card.size(); address += FolderMemoryCard::PageSizeRaw)
				mc.Save(card.data() + address, static_cast<u32>(address), FolderMemoryCard::PageSizeRaw);
			mc.Close();
		}
		return true;
	}

	// Folder card at @p folder -> 8 MB file card bytes.
	std::vector<u8> FolderToFileCard(const std::string& folder)
	{
		const Pcsx2Config::McdOptions config = FolderConfig();
		FolderMemoryCard mc;
		mc.Open(folder, config, (8 * 1024 * 1024) / FolderMemoryCard::ClusterSize, false, "");
		const size_t capacity = static_cast<size_t>(mc.GetSizeInClusters()) * FolderMemoryCard::ClusterSizeRaw;
		std::vector<u8> out(capacity);
		for (size_t address = 0; address < capacity; address += FolderMemoryCard::PageSizeRaw)
			mc.Read(out.data() + address, static_cast<u32>(address), FolderMemoryCard::PageSizeRaw);
		mc.Close(false);
		return out;
	}

	bool WriteSaveDir(const std::string& folder_card, const ArnaSaveImport::SaveData& save, Error* error)
	{
		const std::string dir = Path::Combine(folder_card, save.dir_name);
		if (FileSystem::DirectoryExists(dir.c_str()) && !FileSystem::RecursiveDeleteDirectory(dir.c_str()))
			return Fail(error, "Could not replace the existing save on the card.");
		if (!FileSystem::CreateDirectoryPath(dir.c_str(), false, error))
			return false;
		for (const ArnaSaveImport::SaveFile& f : save.files)
		{
			const std::string path = Path::Combine(dir, f.name);
			if (!FileSystem::WriteBinaryFile(path.c_str(), f.data.data(), f.data.size()))
				return Fail(error, "Could not write the save's files.");
		}
		return true;
	}

	bool SaveDirMatches(const std::string& folder_card, const ArnaSaveImport::SaveData& save)
	{
		const std::string dir = Path::Combine(folder_card, save.dir_name);
		if (!FileSystem::DirectoryExists(dir.c_str()))
			return false;
		for (const ArnaSaveImport::SaveFile& f : save.files)
		{
			const std::string path = Path::Combine(dir, f.name);
			const s64 size = FileSystem::GetPathFileSize(path.c_str());
			if (size < 0 || static_cast<u64>(size) != f.data.size())
				return false;
		}
		return true;
	}

	struct TempDir
	{
		std::string path;
		explicit TempDir(std::string p)
			: path(std::move(p))
		{
			if (FileSystem::DirectoryExists(path.c_str()))
				FileSystem::RecursiveDeleteDirectory(path.c_str());
		}
		~TempDir()
		{
			if (FileSystem::DirectoryExists(path.c_str()))
				FileSystem::RecursiveDeleteDirectory(path.c_str());
		}
	};
} // namespace

bool ArnaSaveImport::CardHasSave(const std::string& card_path, const std::string& dir_name)
{
	if (!IsSafeName(dir_name))
		return false;
	if (FileSystem::DirectoryExists(card_path.c_str()))
		return FileSystem::DirectoryExists(Path::Combine(card_path, dir_name).c_str());

	std::optional<std::vector<u8>> card = FileSystem::ReadBinaryFile(card_path.c_str());
	if (!card.has_value())
		return false;
	TempDir tmp(card_path + ".arnacheck.tmp");
	if (!FileCardToFolder(std::move(card.value()), tmp.path, nullptr))
		return false;
	return FileSystem::DirectoryExists(Path::Combine(tmp.path, dir_name).c_str());
}

bool ArnaSaveImport::ImportIntoCard(const std::string& card_path, const SaveData& save, bool overwrite, Error* error)
{
	if (VMManager::HasValidVM())
		return Fail(error, "Close the running game before importing a save.");
	if (!ValidateNames(save, error))
		return false;

	// Folder card: the save is a plain sub-folder.
	if (FileSystem::DirectoryExists(card_path.c_str()))
	{
		if (!overwrite && FileSystem::DirectoryExists(Path::Combine(card_path, save.dir_name).c_str()))
			return Fail(error, "This save is already on the card.");
		return WriteSaveDir(card_path, save, error);
	}

	// File card: file -> temporary folder, add the save, folder -> file, verify, then replace with a backup.
	std::optional<std::vector<u8>> card = FileSystem::ReadBinaryFile(card_path.c_str());
	if (!card.has_value())
		return Fail(error, "Could not read the memory card.");

	TempDir work(card_path + ".arnaimport.tmp");
	if (!FileCardToFolder(std::move(card.value()), work.path, error))
		return false;
	if (!overwrite && FileSystem::DirectoryExists(Path::Combine(work.path, save.dir_name).c_str()))
		return Fail(error, "This save is already on the card.");
	if (!WriteSaveDir(work.path, save, error))
		return false;

	std::vector<u8> new_card = FolderToFileCard(work.path);

	// Verify: a full card makes FolderMemoryCard skip files quietly, so read the result back.
	{
		TempDir verify(card_path + ".arnaverify.tmp");
		if (!FileCardToFolder(new_card, verify.path, error))
			return false;
		if (!SaveDirMatches(verify.path, save))
			return Fail(error, "Not enough free space on the memory card for this save.");
	}

	const std::string backup = card_path + ".bak";
	const std::string staged = card_path + ".new";
	if (!FileSystem::CopyFilePath(card_path.c_str(), backup.c_str(), true))
		return Fail(error, "Could not back up the memory card; nothing was changed.");
	if (!FileSystem::WriteBinaryFile(staged.c_str(), new_card.data(), new_card.size()))
		return Fail(error, "Could not write the updated memory card; nothing was changed.");
	if (!FileSystem::RenamePath(staged.c_str(), card_path.c_str(), error))
	{
		FileSystem::DeleteFilePath(staged.c_str());
		return false;
	}

	Console.WriteLnFmt("ArnaSX2: imported save {} ({} files, {} bytes) into {}", save.dir_name, save.files.size(),
		save.TotalBytes(), card_path);
	return true;
}

bool ArnaSaveImport::ImportFileIntoCard(const std::string& card_path, const std::string& save_path, bool overwrite,
	std::string* out_dir_name, Error* error)
{
	std::optional<std::vector<u8>> bytes = FileSystem::ReadBinaryFile(save_path.c_str());
	if (!bytes.has_value())
		return Fail(error, "Could not read the save file.");
	if (bytes->size() > 64 * 1024 * 1024)
		return Fail(error, "The save file is too large.");

	std::optional<SaveData> save = ParseSave(bytes.value(), error);
	if (!save.has_value())
		return false;
	if (out_dir_name)
		*out_dir_name = save->dir_name;
	return ImportIntoCard(card_path, save.value(), overwrite, error);
}

#endif
