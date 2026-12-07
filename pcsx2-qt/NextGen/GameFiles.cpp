// SPDX-FileCopyrightText: 2026 ArnaSX2 (Ricky Azwan / ARNA-Tech20)
// SPDX-License-Identifier: GPL-3.0+

#include "GameFiles.h"
#include "NextGenGames.h"

#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QtEndian>

#include <algorithm>
#include <cstring>

namespace
{
	// Nothing ArnaSX2 wants from a game file is bigger than this (a PIC1.PNG is well under 1 MB).
	constexpr quint32 MAX_READ = 4 * 1024 * 1024;
	constexpr quint32 MAX_SFO = 64 * 1024;
	constexpr quint32 MAX_DIRECTORY = 512 * 1024;
	constexpr quint32 SECTOR = 2048;

	quint32 LE32(const QByteArray& d, qsizetype at) { return qFromLittleEndian<quint32>(d.constData() + at); }
	quint64 LE64(const QByteArray& d, qsizetype at) { return qFromLittleEndian<quint64>(d.constData() + at); }

	// ---------------------------------------------------------------------------------------------
	// DEFLATE (RFC 1951), written for ArnaSX2. Small and bounds-checked rather than fast: it only
	// ever unpacks a handful of 2 KB blocks per game.
	// ---------------------------------------------------------------------------------------------
	struct BitReader
	{
		const uchar* p;
		const uchar* end;
		quint32 hold = 0;
		int bits = 0;
		bool starved = false; // asked for more bits than the data has

		quint32 take(int n) // n <= 16
		{
			while (bits < n)
			{
				if (p == end)
				{
					starved = true;
					return 0;
				}
				hold |= static_cast<quint32>(*p++) << bits;
				bits += 8;
			}
			const quint32 v = hold & ((1u << n) - 1u);
			hold >>= n;
			bits -= n;
			return v;
		}
	};

	struct Huffman
	{
		quint16 count[16];   // number of codes of each length
		quint16 symbol[288]; // symbols ordered by code
	};

	/// False when the code lengths describe more codes than can exist.
	bool BuildHuffman(Huffman& h, const quint8* lengths, int n)
	{
		std::fill(std::begin(h.count), std::end(h.count), quint16(0));
		for (int i = 0; i < n; i++)
			h.count[lengths[i]]++;
		int left = 1;
		for (int len = 1; len < 16; len++)
		{
			left <<= 1;
			left -= h.count[len];
			if (left < 0)
				return false;
		}
		quint16 offset[16];
		offset[1] = 0;
		for (int len = 1; len < 15; len++)
			offset[len + 1] = static_cast<quint16>(offset[len] + h.count[len]);
		for (int s = 0; s < n; s++)
		{
			if (lengths[s] != 0)
				h.symbol[offset[lengths[s]]++] = static_cast<quint16>(s);
		}
		return true;
	}

	/// The next symbol, or -1 when the bits match no code or the data ran out.
	int DecodeSymbol(BitReader& br, const Huffman& h)
	{
		int code = 0, first = 0, index = 0;
		for (int len = 1; len < 16; len++)
		{
			code |= static_cast<int>(br.take(1));
			if (br.starved)
				return -1;
			const int count = h.count[len];
			if (code - count < first)
				return h.symbol[index + (code - first)];
			index += count;
			first += count;
			first <<= 1;
			code <<= 1;
		}
		return -1;
	}

	bool InflateBlock(BitReader& br, const Huffman& lit, const Huffman& dist, qsizetype max_out, QByteArray* out)
	{
		static const quint16 len_base[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
		static const quint8 len_extra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
		static const quint16 dist_base[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
		static const quint8 dist_extra[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
		for (;;)
		{
			int sym = DecodeSymbol(br, lit);
			if (sym < 0)
				return false;
			if (sym < 256)
			{
				if (out->size() >= max_out)
					return false;
				out->append(static_cast<char>(sym));
				continue;
			}
			if (sym == 256)
				return true;
			sym -= 257;
			if (sym >= 29)
				return false;
			const qsizetype length = len_base[sym] + static_cast<qsizetype>(br.take(len_extra[sym]));
			const int dsym = DecodeSymbol(br, dist);
			if (dsym < 0 || dsym >= 30)
				return false;
			const qsizetype distance = dist_base[dsym] + static_cast<qsizetype>(br.take(dist_extra[dsym]));
			if (br.starved || distance > out->size() || length > max_out - out->size())
				return false;
			// Byte by byte: a copy may overlap what it is writing (that is how runs are stored).
			for (qsizetype i = 0; i < length; i++)
				out->append(out->at(out->size() - distance));
		}
	}

	// ---------------------------------------------------------------------------------------------
	// A disc image read by position, whether it is a plain .iso or a .cso.
	// ---------------------------------------------------------------------------------------------
	class Image
	{
	public:
		bool open(const QString& path)
		{
			m_file.setFileName(path);
			if (!m_file.open(QIODevice::ReadOnly))
				return false;
			m_size = static_cast<quint64>(m_file.size());
			const QByteArray head = m_file.read(24);
			if (head.size() == 24 && head.startsWith("CISO"))
			{
				// magic, header size, unpacked size (u64), block size, version, index shift, 2 unused.
				m_total = LE64(head, 8);
				m_block = LE32(head, 16);
				m_version = static_cast<uchar>(head[20]);
				m_shift = static_cast<uchar>(head[21]);
				if (m_version > 2 || m_block < 512 || m_block > (1u << 20) || (m_block & (m_block - 1)) != 0 || m_shift > 16 || m_total == 0 ||
					m_total > (1ull << 40))
					return false;
				const quint64 blocks = (m_total + m_block - 1) / m_block;
				if (24 + (blocks + 1) * 4 > m_size)
					return false; // the index table is cut short
				m_cso = true;
			}
			else
			{
				m_total = m_size;
			}
			return true;
		}

		bool read(quint64 offset, quint32 length, QByteArray* out)
		{
			out->clear();
			if (length == 0 || length > MAX_READ || offset > m_total || length > m_total - offset)
				return false;
			if (!m_cso)
			{
				if (!m_file.seek(static_cast<qint64>(offset)))
					return false;
				*out = m_file.read(length);
				return out->size() == static_cast<qsizetype>(length);
			}
			while (out->size() < static_cast<qsizetype>(length))
			{
				const quint64 pos = offset + static_cast<quint64>(out->size());
				const quint64 block = pos / m_block;
				const qsizetype within = static_cast<qsizetype>(pos % m_block);
				if (!loadBlock(block) || within >= m_data.size())
					return false;
				const qsizetype n = std::min<qsizetype>(static_cast<qsizetype>(length) - out->size(), m_data.size() - within);
				out->append(m_data.constData() + within, n);
			}
			return true;
		}

	private:
		bool loadBlock(quint64 block)
		{
			if (m_have_block && block == m_loaded)
				return true;
			m_have_block = false;
			if (!m_file.seek(static_cast<qint64>(24 + block * 4)))
				return false;
			const QByteArray idx = m_file.read(8);
			if (idx.size() != 8)
				return false;
			const quint32 a = LE32(idx, 0), b = LE32(idx, 4);
			const quint64 start = static_cast<quint64>(a & 0x7FFFFFFFu) << m_shift;
			const quint64 stop = static_cast<quint64>(b & 0x7FFFFFFFu) << m_shift;
			// A packed block is never much bigger than an unpacked one.
			if (stop <= start || stop > m_size || stop - start > static_cast<quint64>(m_block) * 2 + 64)
				return false;
			if (!m_file.seek(static_cast<qint64>(start)))
				return false;
			const QByteArray raw = m_file.read(static_cast<qint64>(stop - start));
			if (raw.size() != static_cast<qsizetype>(stop - start))
				return false;
			const bool flag = (a & 0x80000000u) != 0;
			const qsizetype block_size = static_cast<qsizetype>(m_block);
			bool ok = false;
			if (m_version <= 1)
			{
				// Version 1: the flag marks a block stored as it is.
				if (flag)
				{
					m_data = raw.left(block_size);
					ok = true;
				}
				else
				{
					ok = GameFiles::Inflate(raw, block_size, &m_data);
				}
			}
			else
			{
				// Version 2: the flag marks LZ4; a block as long as an unpacked one is stored as it is.
				if (flag)
					ok = GameFiles::Lz4Block(raw, block_size, &m_data);
				else if (raw.size() >= block_size)
				{
					m_data = raw.left(block_size);
					ok = true;
				}
				else
					ok = GameFiles::Inflate(raw, block_size, &m_data);
			}
			if (!ok || m_data.isEmpty())
				return false;
			m_loaded = block;
			m_have_block = true;
			return true;
		}

		QFile m_file;
		quint64 m_size = 0;  // bytes in the file
		quint64 m_total = 0; // bytes in the disc image it holds
		quint32 m_block = SECTOR;
		int m_version = 0;
		int m_shift = 0;
		bool m_cso = false;
		bool m_have_block = false;
		quint64 m_loaded = 0;
		QByteArray m_data;
	};

	// ---------------------------------------------------------------------------------------------
	// ISO 9660: just enough to find a file by name in a folder.
	// ---------------------------------------------------------------------------------------------
	struct Extent
	{
		quint32 lba = 0;
		quint32 size = 0;
		bool dir = false;
	};

	bool RootDirectory(Image& img, Extent* root)
	{
		// Volume descriptors start at sector 16; the primary one has type 1, the list ends with type 255.
		QByteArray d;
		for (quint32 sector = 16; sector < 32; sector++)
		{
			if (!img.read(static_cast<quint64>(sector) * SECTOR, SECTOR, &d) || std::memcmp(d.constData() + 1, "CD001", 5) != 0)
				return false;
			const uchar type = static_cast<uchar>(d[0]);
			if (type == 255)
				return false;
			if (type != 1)
				continue;
			// The root folder's own entry sits at byte 156 of the descriptor.
			root->lba = LE32(d, 156 + 2);
			root->size = LE32(d, 156 + 10);
			root->dir = true;
			return true;
		}
		return false;
	}

	bool FindEntry(Image& img, const Extent& dir, const char* name, Extent* found)
	{
		if (!dir.dir || dir.size == 0 || dir.size > MAX_DIRECTORY)
			return false;
		QByteArray data;
		if (!img.read(static_cast<quint64>(dir.lba) * SECTOR, dir.size, &data))
			return false;
		qsizetype pos = 0;
		while (pos < data.size())
		{
			const qsizetype len = static_cast<uchar>(data[pos]);
			if (len == 0)
			{
				// Entries never cross a sector; a zero means the rest of this sector is unused.
				pos = (pos / SECTOR + 1) * SECTOR;
				continue;
			}
			if (len < 34 || pos + len > data.size())
				return false;
			const qsizetype name_len = static_cast<uchar>(data[pos + 32]);
			if (33 + name_len > len)
				return false;
			QByteArray entry = data.mid(pos + 33, name_len);
			if (const qsizetype semi = entry.indexOf(';'); semi >= 0)
				entry.truncate(semi); // "PARAM.SFO;1"
			while (entry.endsWith('.'))
				entry.chop(1);
			if (entry.compare(name, Qt::CaseInsensitive) == 0)
			{
				found->lba = LE32(data, pos + 2);
				found->size = LE32(data, pos + 10);
				found->dir = (static_cast<uchar>(data[pos + 25]) & 2) != 0;
				return true;
			}
			pos += len;
		}
		return false;
	}

	QByteArray ReadFileIn(Image& img, const Extent& dir, const char* name, quint32 max_size)
	{
		Extent file;
		QByteArray data;
		if (!FindEntry(img, dir, name, &file) || file.dir || file.size == 0 || file.size > max_size)
			return {};
		if (!img.read(static_cast<quint64>(file.lba) * SECTOR, file.size, &data))
			return {};
		return data;
	}

	bool IsPng(const QByteArray& d) { return d.startsWith("\x89PNG\r\n\x1a\n"); }
	bool IsSfo(const QByteArray& d) { return d.size() >= 20 && d.startsWith(QByteArray("\0PSF", 4)); }

	QString OneLine(QString s)
	{
		// Some games put line breaks in their title.
		s.replace(QLatin1Char('\r'), QLatin1Char(' ')).replace(QLatin1Char('\n'), QLatin1Char(' '));
		return s.simplified();
	}

	GameFiles::Info ReadImage(const QString& path, bool want_art)
	{
		GameFiles::Info info;
		Image img;
		Extent root, game;
		if (!img.open(path) || !RootDirectory(img, &root))
			return info;
		GameFiles::Kind kind = GameFiles::Kind::None;
		if (FindEntry(img, root, "PSP_GAME", &game) && game.dir)
			kind = GameFiles::Kind::PSP;
		else if (FindEntry(img, root, "PS3_GAME", &game) && game.dir)
			kind = GameFiles::Kind::PS3;
		else
			return info;

		const QByteArray sfo = ReadFileIn(img, game, "PARAM.SFO", MAX_SFO);
		if (IsSfo(sfo))
		{
			info.title = OneLine(NextGenGames::SfoString(sfo, "TITLE"));
			info.title_id = NextGenGames::SfoString(sfo, kind == GameFiles::Kind::PSP ? "DISC_ID" : "TITLE_ID").trimmed().toUpper();
			info.category = NextGenGames::SfoString(sfo, "CATEGORY").trimmed();
		}
		else if (kind == GameFiles::Kind::PSP)
		{
			// A PSP disc always has a readable PARAM.SFO; without one this is not something to list.
			return info;
		}
		// A PS3 disc image whose PARAM.SFO cannot be read is still a PS3 game: the image is one that
		// is still locked, and the PS3 engine explains what it needs when the game is started.
		info.kind = kind;
		if (want_art)
		{
			QByteArray pic = ReadFileIn(img, game, "ICON0.PNG", MAX_READ);
			if (IsPng(pic))
				info.icon = pic;
			pic = ReadFileIn(img, game, "PIC1.PNG", MAX_READ);
			if (IsPng(pic))
				info.backdrop = pic;
		}
		return info;
	}

	GameFiles::Info ReadPbp(const QString& path, bool want_art)
	{
		GameFiles::Info info;
		QFile f(path);
		if (!f.open(QIODevice::ReadOnly))
			return info;
		const quint64 size = static_cast<quint64>(f.size());
		// "\0PBP", version, then where each of the eight parts starts:
		// PARAM.SFO, ICON0.PNG, ICON1.PMF, PIC0.PNG, PIC1.PNG, SND0.AT3, DATA.PSP, DATA.PSAR.
		const QByteArray head = f.read(40);
		if (head.size() != 40 || !head.startsWith(QByteArray("\0PBP", 4)))
			return info;
		quint64 part[9];
		for (int i = 0; i < 8; i++)
			part[i] = LE32(head, 8 + i * 4);
		part[8] = size;
		if (part[0] < 40)
			return info;
		for (int i = 0; i < 8; i++)
		{
			if (part[i] > part[i + 1])
				return info;
		}
		const auto read_part = [&](int i, quint32 max_size) -> QByteArray {
			const quint64 len = part[i + 1] - part[i];
			if (len == 0 || len > max_size || !f.seek(static_cast<qint64>(part[i])))
				return {};
			const QByteArray d = f.read(static_cast<qint64>(len));
			return d.size() == static_cast<qsizetype>(len) ? d : QByteArray();
		};
		const QByteArray sfo = read_part(0, MAX_SFO);
		if (!IsSfo(sfo))
			return info;
		info.title = OneLine(NextGenGames::SfoString(sfo, "TITLE"));
		info.title_id = NextGenGames::SfoString(sfo, "DISC_ID").trimmed().toUpper();
		info.category = NextGenGames::SfoString(sfo, "CATEGORY").trimmed();
		// "ME" is a PS1 game in PSP packaging. The PSP engine cannot play those, so it is not listed.
		if (info.category.compare(QLatin1String("ME"), Qt::CaseInsensitive) == 0)
			return info;
		info.kind = GameFiles::Kind::PSP;
		if (want_art)
		{
			QByteArray pic = read_part(1, MAX_READ);
			if (IsPng(pic))
				info.icon = pic;
			pic = read_part(4, MAX_READ);
			if (IsPng(pic))
				info.backdrop = pic;
		}
		return info;
	}
} // namespace

bool GameFiles::Inflate(const QByteArray& in, qsizetype max_out, QByteArray* out)
{
	out->clear();
	if (max_out <= 0)
		return false;
	BitReader br{reinterpret_cast<const uchar*>(in.constData()), reinterpret_cast<const uchar*>(in.constData()) + in.size()};
	for (;;)
	{
		const bool last = br.take(1) != 0;
		const quint32 type = br.take(2);
		if (br.starved)
			return false;
		if (type == 0)
		{
			// Stored: skip to the next whole byte, then a length and its complement.
			br.take(br.bits & 7);
			const quint32 len = br.take(16);
			const quint32 nlen = br.take(16);
			if (br.starved || (len ^ 0xFFFFu) != nlen || static_cast<qsizetype>(len) > max_out - out->size())
				return false;
			for (quint32 i = 0; i < len; i++)
			{
				const quint32 byte = br.take(8);
				if (br.starved)
					return false;
				out->append(static_cast<char>(byte));
			}
		}
		else if (type == 1)
		{
			// The fixed codes every DEFLATE reader knows.
			quint8 lengths[288];
			int i = 0;
			for (; i < 144; i++)
				lengths[i] = 8;
			for (; i < 256; i++)
				lengths[i] = 9;
			for (; i < 280; i++)
				lengths[i] = 7;
			for (; i < 288; i++)
				lengths[i] = 8;
			Huffman lit, dist;
			BuildHuffman(lit, lengths, 288);
			quint8 dl[30];
			std::fill(std::begin(dl), std::end(dl), quint8(5));
			BuildHuffman(dist, dl, 30);
			if (!InflateBlock(br, lit, dist, max_out, out))
				return false;
		}
		else if (type == 2)
		{
			// The block brings its own codes, themselves packed with a third code.
			const int nlit = static_cast<int>(br.take(5)) + 257;
			const int ndist = static_cast<int>(br.take(5)) + 1;
			const int ncode = static_cast<int>(br.take(4)) + 4;
			if (br.starved || nlit > 286 || ndist > 30)
				return false;
			static const quint8 order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
			quint8 lengths[288 + 32] = {};
			for (int i = 0; i < ncode; i++)
				lengths[order[i]] = static_cast<quint8>(br.take(3));
			if (br.starved)
				return false;
			Huffman code;
			if (!BuildHuffman(code, lengths, 19))
				return false;
			std::fill(std::begin(lengths), std::end(lengths), quint8(0));
			int index = 0;
			while (index < nlit + ndist)
			{
				const int sym = DecodeSymbol(br, code);
				if (sym < 0)
					return false;
				if (sym < 16)
				{
					lengths[index++] = static_cast<quint8>(sym);
					continue;
				}
				quint8 value = 0;
				int repeat = 0;
				if (sym == 16)
				{
					if (index == 0)
						return false; // nothing to repeat
					value = lengths[index - 1];
					repeat = 3 + static_cast<int>(br.take(2));
				}
				else if (sym == 17)
					repeat = 3 + static_cast<int>(br.take(3));
				else
					repeat = 11 + static_cast<int>(br.take(7));
				if (br.starved || index + repeat > nlit + ndist)
					return false;
				while (repeat-- > 0)
					lengths[index++] = value;
			}
			if (lengths[256] == 0)
				return false; // no way to end the block
			Huffman lit, dist;
			if (!BuildHuffman(lit, lengths, nlit) || !BuildHuffman(dist, lengths + nlit, ndist))
				return false;
			if (!InflateBlock(br, lit, dist, max_out, out))
				return false;
		}
		else
		{
			return false;
		}
		if (last)
			return true;
	}
}

bool GameFiles::Lz4Block(const QByteArray& in, qsizetype max_out, QByteArray* out)
{
	out->clear();
	if (max_out <= 0)
		return false;
	const uchar* p = reinterpret_cast<const uchar*>(in.constData());
	const uchar* const end = p + in.size();
	const auto extend = [&](qsizetype* n) {
		// A length of 15 continues in the following bytes, each adding up to 255.
		for (;;)
		{
			if (p == end)
				return false;
			const uchar b = *p++;
			*n += b;
			if (b != 255)
				return true;
		}
	};
	while (p < end)
	{
		const uchar token = *p++;
		qsizetype literals = token >> 4;
		if (literals == 15 && !extend(&literals))
			return false;
		if (literals > end - p || literals > max_out - out->size())
			return false;
		out->append(reinterpret_cast<const char*>(p), literals);
		p += literals;
		// The block is full (a .cso pads its packed blocks) or the data ends with literals.
		if (out->size() == max_out || p == end)
			return true;
		if (end - p < 2)
			return false;
		const qsizetype offset = p[0] | (p[1] << 8);
		p += 2;
		qsizetype match = token & 15;
		if (match == 15 && !extend(&match))
			return false;
		match += 4;
		if (offset == 0 || offset > out->size() || match > max_out - out->size())
			return false;
		for (qsizetype i = 0; i < match; i++)
			out->append(out->at(out->size() - offset));
		if (out->size() == max_out)
			return true;
	}
	return true;
}

bool GameFiles::HasKnownSuffix(const QString& path)
{
	return path.endsWith(QLatin1String(".iso"), Qt::CaseInsensitive) || path.endsWith(QLatin1String(".cso"), Qt::CaseInsensitive) ||
		   path.endsWith(QLatin1String(".pbp"), Qt::CaseInsensitive);
}

GameFiles::Info GameFiles::Read(const QString& path, bool want_art)
{
	if (path.endsWith(QLatin1String(".pbp"), Qt::CaseInsensitive))
		return ReadPbp(path, want_art);
	if (path.endsWith(QLatin1String(".iso"), Qt::CaseInsensitive) || path.endsWith(QLatin1String(".cso"), Qt::CaseInsensitive))
		return ReadImage(path, want_art);
	return {};
}
