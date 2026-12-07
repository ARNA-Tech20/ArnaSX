// SPDX-FileCopyrightText: 2026 ArnaSX2 (Ricky Azwan / ARNA-Tech20)
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include <QtCore/QByteArray>
#include <QtCore/QString>

/// ArnaSX2: reads what the library needs to know from PSP and PS3 game files without starting an
/// engine: which console the file is for, the game's name and ID, and its pictures.
///
/// Handles disc images (.iso), compressed disc images (.cso, versions 1 and 2) and PSP packages
/// (.pbp). Everything read from a file is treated as untrusted: every offset and size is checked
/// against the file before it is used, and nothing larger than a few megabytes is ever read.
namespace GameFiles
{
	enum class Kind
	{
		None, // not a PSP or PS3 game (a PS1/PS2 disc, a video disc, a damaged file, ...)
		PSP,
		PS3,
	};

	struct Info
	{
		Kind kind = Kind::None;
		QString title;      // PARAM.SFO TITLE; empty when the file does not say
		QString title_id;   // PSP: DISC_ID (ULUS10041). PS3: TITLE_ID (BLUS30443)
		QString category;   // PARAM.SFO CATEGORY as written (PSP: UG disc, MG/EG package, ME a PS1 game)
		QByteArray icon;     // ICON0.PNG, when asked for and present
		QByteArray backdrop; // PIC1.PNG, when asked for and present
	};

	/// Reads `path` (.iso, .cso or .pbp). With `want_art` false the pictures are not read.
	Info Read(const QString& path, bool want_art);

	/// True for the file name endings Read() understands.
	bool HasKnownSuffix(const QString& path);

	/// Unpacks raw DEFLATE data (no zlib or gzip wrapper), as stored in a .cso block. Fails when the
	/// data is damaged or would unpack to more than `max_out` bytes. Exposed for tests.
	bool Inflate(const QByteArray& in, qsizetype max_out, QByteArray* out);
	/// Unpacks one LZ4 block (no frame), as stored in a version 2 .cso. Exposed for tests.
	bool Lz4Block(const QByteArray& in, qsizetype max_out, QByteArray* out);
} // namespace GameFiles
