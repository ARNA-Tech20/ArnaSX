// SPDX-FileCopyrightText: 2026 ArnaSX2 (Ricky Azwan / ARNA-Tech20)
// SPDX-License-Identifier: GPL-3.0+

#include "NextGenGames.h"
#include "GameFiles.h"

#include "pcsx2/Config.h"
#include "pcsx2/Host.h"

#include <QtCore/QDateTime>
#include <QtCore/QHash>
#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QRegularExpression>
#include <QtCore/QSaveFile>
#include <QtCore/QStandardPaths>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QtEndian>

#include <functional>
#include <mutex>
#include <set>

namespace NextGenGames
{
	static void ForEachSfoString(const QByteArray& data, const std::function<void(const QByteArray&, const QString&)>& fn);

	QString ConsoleName(Platform platform)
	{
		switch (platform)
		{
			case Platform::PS3:
				return QStringLiteral("PS3");
			case Platform::PS4:
				return QStringLiteral("PS4");
			case Platform::PS5:
				return QStringLiteral("PS5");
			case Platform::PSP:
			default:
				return QStringLiteral("PSP");
		}
	}

	QString EngineName(Platform platform)
	{
		// The engines are other projects' work, bundled under their own licences: their names stay.
		switch (platform)
		{
			case Platform::PS3:
				return QStringLiteral("PS3 engine (RPCS3)");
			case Platform::PS4:
				return QStringLiteral("PS4 engine (shadPS4)");
			case Platform::PS5:
				return QStringLiteral("PS5 engine (KytyPS5)");
			case Platform::PSP:
			default:
				return QStringLiteral("PSP engine (PPSSPP)");
		}
	}

	/// The folder next to ArnaSX2 that holds a console's engine.
	static QString EngineFolder(Platform platform)
	{
		switch (platform)
		{
			case Platform::PS3:
				return QStringLiteral("ps3");
			case Platform::PS4:
				return QStringLiteral("ps4");
			case Platform::PS5:
				return QStringLiteral("ps5");
			case Platform::PSP:
			default:
				return QStringLiteral("psp");
		}
	}

	std::optional<std::pair<QString, QString>> ParseParamSfo(const QByteArray& data)
	{
		if (data.size() < 20 || data.left(4) != QByteArray("\0PSF", 4))
			return std::nullopt;
		QString title, title_id;
		ForEachSfoString(data, [&](const QByteArray& key, const QString& value) {
			if (key == "TITLE")
				title = value;
			else if (key == "TITLE_ID")
				title_id = value;
		});
		if (title.isEmpty() && title_id.isEmpty())
			return std::nullopt;
		return std::make_pair(title.isEmpty() ? title_id : title, title_id);
	}

	QString SfoString(const QByteArray& data, const char* key)
	{
		QString out;
		ForEachSfoString(data, [&](const QByteArray& k, const QString& value) {
			if (k == key)
				out = value;
		});
		return out;
	}

	static void ForEachSfoString(const QByteArray& data, const std::function<void(const QByteArray&, const QString&)>& fn)
	{
		// Header: "\0PSF", version, key table offset, data table offset, entry count (little-endian u32s).
		if (data.size() < 20 || data.left(4) != QByteArray("\0PSF", 4))
			return;
		auto u32 = [&data](qsizetype off) { return qFromLittleEndian<quint32>(data.constData() + off); };
		auto u16 = [&data](qsizetype off) { return qFromLittleEndian<quint16>(data.constData() + off); };
		const quint32 key_table = u32(8), data_table = u32(12), count = u32(16);
		if (count > 4096 || 20 + static_cast<qsizetype>(count) * 16 > data.size())
			return;
		for (quint32 i = 0; i < count; i++)
		{
			const qsizetype e = 20 + static_cast<qsizetype>(i) * 16;
			const qsizetype key_off = static_cast<qsizetype>(key_table) + u16(e);
			const quint16 fmt = u16(e + 2);
			const quint32 len = u32(e + 4);
			const qsizetype data_off = static_cast<qsizetype>(data_table) + u32(e + 12);
			if (key_off >= data.size() || data_off + len > static_cast<quint32>(data.size()))
				continue;
			const QByteArray key(data.constData() + key_off);
			if (fmt != 0x0204 && fmt != 0x0004) // UTF-8 strings only
				continue;
			QByteArray value = data.mid(data_off, len);
			const qsizetype nul = value.indexOf('\0');
			if (nul >= 0)
				value.truncate(nul);
			fn(key, QString::fromUtf8(value));
		}
	}

	std::optional<std::pair<QString, QString>> ParseParamJson(const QByteArray& data)
	{
		const QJsonObject root = QJsonDocument::fromJson(data).object();
		if (root.isEmpty())
			return std::nullopt;
		const QString id = root.value(QStringLiteral("titleId")).toString();
		const QJsonObject loc = root.value(QStringLiteral("localizedParameters")).toObject();
		const QString lang = loc.value(QStringLiteral("defaultLanguage")).toString(QStringLiteral("en-US"));
		QString title = loc.value(lang).toObject().value(QStringLiteral("titleName")).toString();
		if (title.isEmpty())
			title = loc.value(QStringLiteral("en-US")).toObject().value(QStringLiteral("titleName")).toString();
		if (title.isEmpty() && id.isEmpty())
			return std::nullopt;
		return std::make_pair(title.isEmpty() ? id : title, id);
	}

	static QByteArray ReadAll(const QString& path)
	{
		QFile f(path);
		return f.open(QIODevice::ReadOnly) ? f.read(4 * 1024 * 1024) : QByteArray();
	}

	/// A PS3 game folder: a disc copy keeps everything under PS3_GAME, an installed game has the same
	/// files at the top of its folder.
	static std::optional<Game> ReadPS3Dir(const QDir& d)
	{
		for (const char* base : {"PS3_GAME/", ""})
		{
			const QString sfo_path = d.filePath(QLatin1String(base) + QStringLiteral("PARAM.SFO"));
			if (!QFileInfo::exists(sfo_path) || !d.exists(QLatin1String(base) + QStringLiteral("USRDIR/EBOOT.BIN")))
				continue;
			const QByteArray sfo = ReadAll(sfo_path);
			const QString id = SfoString(sfo, "TITLE_ID").trimmed().toUpper();
			// "GD" is the data of an update or add-on that belongs to a game elsewhere; "SD" a save.
			// Neither starts on its own.
			const QString category = SfoString(sfo, "CATEGORY").trimmed().toUpper();
			if (id.isEmpty() || category == QLatin1String("GD") || category == QLatin1String("SD"))
				return std::nullopt;
			Game g;
			g.platform = Platform::PS3;
			g.title_id = id;
			g.title = SfoString(sfo, "TITLE").simplified();
			if (g.title.isEmpty())
				g.title = id;
			g.app_version = SfoString(sfo, "APP_VER");
			g.dir = QDir::toNativeSeparators(d.absolutePath());
			const QString icon = d.filePath(QLatin1String(base) + QStringLiteral("ICON0.PNG"));
			if (QFileInfo::exists(icon))
				g.icon = icon;
			const QString pic = d.filePath(QLatin1String(base) + QStringLiteral("PIC1.PNG"));
			if (QFileInfo::exists(pic))
				g.backdrop = pic;
			return g;
		}
		return std::nullopt;
	}

	std::optional<Game> ReadGameDir(const QString& dir)
	{
		const QDir d(dir);
		if (!d.exists(QStringLiteral("eboot.bin")))
			return ReadPS3Dir(d);
		Game g;
		if (d.exists(QStringLiteral("sce_sys/param.json")))
		{
			const auto p = ParseParamJson(ReadAll(d.filePath(QStringLiteral("sce_sys/param.json"))));
			if (!p)
				return std::nullopt;
			g.platform = Platform::PS5;
			g.title = p->first;
			g.title_id = p->second;
		}
		else if (d.exists(QStringLiteral("sce_sys/param.sfo")))
		{
			const QByteArray sfo = ReadAll(d.filePath(QStringLiteral("sce_sys/param.sfo")));
			const auto p = ParseParamSfo(sfo);
			if (!p)
				return std::nullopt;
			g.platform = Platform::PS4;
			g.title = p->first;
			g.title_id = p->second;
			g.app_version = SfoString(sfo, "APP_VER");
			// shadPS4 runs an installed update from "<game>-UPDATE" (or "-patch") next to the game.
			for (const char* suffix : {"-UPDATE", "-patch"})
			{
				const QString upd = d.absolutePath() + QLatin1String(suffix) + QStringLiteral("/sce_sys/param.sfo");
				if (QFileInfo::exists(upd))
				{
					const QString v = SfoString(ReadAll(upd), "APP_VER");
					if (!v.isEmpty())
						g.app_version = v;
					break;
				}
			}
		}
		else
		{
			return std::nullopt;
		}
		g.dir = QDir::toNativeSeparators(d.absolutePath());
		if (d.exists(QStringLiteral("sce_sys/icon0.png")))
			g.icon = d.filePath(QStringLiteral("sce_sys/icon0.png"));
		for (const char* pic : {"sce_sys/pic1.png", "sce_sys/pic0.png"})
		{
			if (g.backdrop.isEmpty() && d.exists(QLatin1String(pic)))
				g.backdrop = d.filePath(QLatin1String(pic));
		}
		return g;
	}

	/// FNV-1a, 64 bits: the same answer on every system and in every version, unlike qHash.
	static quint64 Fnv64(const QByteArray& bytes)
	{
		quint64 h = 14695981039346656037ull;
		for (const char c : bytes)
		{
			h ^= static_cast<uchar>(c);
			h *= 1099511628211ull;
		}
		return h;
	}

	QString ArtCachePath(const QString& game_path, const char* which)
	{
		// Named after the path as the library stores it (native separators, UTF-8). The same sum is
		// made in GameList::GetCoverImagePathForEntry.
		const quint64 h = Fnv64(QDir::toNativeSeparators(game_path).toUtf8());
		const QDir cache(QString::fromStdString(EmuFolders::Cache));
		return cache.filePath(QStringLiteral("arnasx2-art/%1-%2.png").arg(static_cast<qulonglong>(h), 16, 16, QLatin1Char('0')).arg(QLatin1String(which)));
	}

	std::optional<Game> ReadGameFile(const QString& file)
	{
		if (!GameFiles::HasKnownSuffix(file))
			return std::nullopt;
		const QFileInfo fi(file);
		if (!fi.isFile() || fi.size() < 40)
			return std::nullopt;
		const QString path = QDir::toNativeSeparators(fi.absoluteFilePath());

		// The library is scanned again and again; a file is only opened again when it has changed.
		// Most .iso files in a library are PS2 discs, and "not ours" is remembered just the same.
		static std::mutex lock;
		static QHash<QString, std::optional<Game>> known;
		const QString key = QStringLiteral("%1|%2|%3").arg(path).arg(fi.size()).arg(fi.lastModified().toMSecsSinceEpoch());
		{
			std::lock_guard guard(lock);
			if (const auto it = known.constFind(key); it != known.constEnd())
				return it.value();
		}

		std::optional<Game> result;
		const QString icon_path = ArtCachePath(path, "icon0");
		const QString pic_path = ArtCachePath(path, "pic1");
		// Pictures are copied out once, and again when the game file is newer than the copy.
		const QFileInfo icon_info(icon_path);
		const bool want_art = !icon_info.exists() || icon_info.lastModified() < fi.lastModified();
		const GameFiles::Info info = GameFiles::Read(path, want_art);
		if (info.kind != GameFiles::Kind::None)
		{
			Game g;
			g.platform = info.kind == GameFiles::Kind::PSP ? Platform::PSP : Platform::PS3;
			g.is_file = true;
			g.dir = path;
			g.title = info.title.isEmpty() ? fi.completeBaseName() : info.title;
			// Play time and per-game settings are kept under the ID; a file that does not give one gets
			// a stand-in made from its name, so two such files do not share theirs.
			g.title_id = !info.title_id.isEmpty() ? info.title_id :
													QStringLiteral("%1-%2").arg(ConsoleName(g.platform)).arg(static_cast<qulonglong>(Fnv64(fi.fileName().toLower().toUtf8()) & 0xFFFFFFFFull), 8, 16, QLatin1Char('0')).toUpper();
			if (want_art)
			{
				QDir().mkpath(QFileInfo(icon_path).absolutePath());
				const auto save = [](const QString& to, const QByteArray& data) {
					if (data.isEmpty())
					{
						QFile::remove(to); // the game has no such picture (any more)
						return;
					}
					// Written under another name and renamed when complete: the library draws covers on
					// another thread and must never see half a picture.
					QSaveFile out(to);
					if (out.open(QIODevice::WriteOnly) && out.write(data) == data.size())
						out.commit();
				};
				save(icon_path, info.icon);
				save(pic_path, info.backdrop);
			}
			if (QFileInfo::exists(icon_path))
				g.icon = icon_path;
			if (QFileInfo::exists(pic_path))
				g.backdrop = pic_path;
			result = std::move(g);
		}
		std::lock_guard guard(lock);
		known.insert(key, result);
		return result;
	}

	std::optional<Game> ReadGame(const QString& path)
	{
		if (path.isEmpty())
			return std::nullopt;
		const QFileInfo fi(path);
		if (fi.isDir())
			return ReadGameDir(path);
		if (fi.isFile())
			return ReadGameFile(path);
		return std::nullopt;
	}

	std::vector<Game> Scan(const QStringList& roots)
	{
		std::vector<Game> games;
		std::set<QString> seen;
		for (const QString& root : roots)
		{
			// A root may itself be a game, or hold games up to three folders down (Games/PS4/CUSA12345).
			QStringList level{root};
			for (int depth = 0; depth <= 3 && !level.isEmpty(); depth++)
			{
				QStringList next;
				for (const QString& dir : level)
				{
					// "<game>-UPDATE", "-patch" and "-mods" folders belong to the game next to them.
					if (dir.endsWith(QStringLiteral("-UPDATE"), Qt::CaseInsensitive) || dir.endsWith(QStringLiteral("-patch"), Qt::CaseInsensitive) ||
						dir.endsWith(QStringLiteral("-mods"), Qt::CaseInsensitive))
						continue;
					// A package being unpacked is not a game in the library yet.
					if (QFileInfo(dir).fileName().startsWith(QLatin1String(UNPACK_FOLDER_PREFIX)))
						continue;
					if (auto g = ReadGameDir(dir))
					{
						if (seen.insert(QDir(dir).absolutePath().toLower()).second)
							games.push_back(*g);
						continue; // do not look inside a game
					}
					// PSP games and PS3 disc images are single files.
					for (const QFileInfo& fi : QDir(dir).entryInfoList({QStringLiteral("*.iso"), QStringLiteral("*.cso"), QStringLiteral("*.pbp")}, QDir::Files))
					{
						if (auto g = ReadGameFile(fi.absoluteFilePath()))
						{
							if (seen.insert(fi.absoluteFilePath().toLower()).second)
								games.push_back(*g);
						}
					}
					for (const QFileInfo& sub : QDir(dir).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
						next << sub.absoluteFilePath();
				}
				level = next;
			}
		}
		std::sort(games.begin(), games.end(), [](const Game& a, const Game& b) { return a.title.localeAwareCompare(b.title) < 0; });
		return games;
	}

	QStringList FindPackages(const QStringList& roots)
	{
		QStringList found;
		for (const QString& root : roots)
		{
			QStringList level{root};
			for (int depth = 0; depth <= 3 && !level.isEmpty(); depth++)
			{
				QStringList next;
				for (const QString& dir : level)
				{
					const QDir d(dir);
					if (d.exists(QStringLiteral("eboot.bin")))
						continue; // an unpacked game; nothing to report inside it
					for (const QFileInfo& fi : d.entryInfoList({QStringLiteral("*.pkg")}, QDir::Files))
					{
						if (fi.size() > 1024 * 1024) // not a stray tiny file
							found << QDir::toNativeSeparators(fi.absoluteFilePath());
					}
					for (const QFileInfo& sub : d.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
						next << sub.absoluteFilePath();
				}
				level = next;
			}
		}
		found.removeDuplicates();
		found.sort(Qt::CaseInsensitive);
		return found;
	}

	std::optional<Unpacked> FindUnpacked(const QString& root)
	{
		QStringList level{root};
		for (int depth = 0; depth <= 3 && !level.isEmpty(); depth++)
		{
			QStringList next;
			for (const QString& dir : level)
			{
				const QDir d(dir);
				const QString sfo_path = d.filePath(QStringLiteral("sce_sys/param.sfo"));
				if (QFileInfo::exists(sfo_path))
				{
					const QByteArray sfo = ReadAll(sfo_path);
					Unpacked u;
					u.dir = d.absolutePath();
					u.title_id = SfoString(sfo, "TITLE_ID").trimmed().toUpper();
					u.category = SfoString(sfo, "CATEGORY").trimmed().toLower();
					u.has_eboot = d.exists(QStringLiteral("eboot.bin"));
					if (!u.title_id.isEmpty())
						return u;
				}
				for (const QFileInfo& sub : d.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot))
					next << sub.absoluteFilePath();
			}
			level = next;
		}
		return std::nullopt;
	}

	QString PlacementFor(const Unpacked& content, const QString& games_dir, const std::vector<Game>& existing, QString* reason)
	{
		// Title IDs become folder names: keep to what a title ID can hold.
		static const QRegularExpression valid(QStringLiteral("^[A-Z0-9]{4,16}$"));
		if (!valid.match(content.title_id).hasMatch())
		{
			*reason = QStringLiteral("its title ID could not be read");
			return {};
		}
		const QDir games(games_dir);
		if (content.category.startsWith(QLatin1String("ac")))
		{
			*reason = QStringLiteral("it is an add-on (DLC), which ArnaSX2 does not place yet");
			return {};
		}
		if (content.category.startsWith(QLatin1String("gp")))
		{
			// An update sits next to its game as "<game folder>-UPDATE".
			QString base = games.filePath(content.title_id);
			for (const Game& g : existing)
			{
				if (g.platform == Platform::PS4 && g.title_id.compare(content.title_id, Qt::CaseInsensitive) == 0)
					base = QDir::fromNativeSeparators(g.dir);
			}
			const QString target = base + QStringLiteral("-UPDATE");
			if (QFileInfo::exists(target))
			{
				*reason = QStringLiteral("an update is already unpacked for this game");
				return {};
			}
			return target;
		}
		if (!content.has_eboot)
		{
			*reason = QStringLiteral("there is no game program (eboot.bin) in it");
			return {};
		}
		for (const Game& g : existing)
		{
			if (g.platform == Platform::PS4 && g.title_id.compare(content.title_id, Qt::CaseInsensitive) == 0)
			{
				*reason = QStringLiteral("this game is already in your library");
				return {};
			}
		}
		const QString target = games.filePath(content.title_id);
		if (QFileInfo::exists(target))
		{
			*reason = QStringLiteral("a folder named %1 already exists").arg(content.title_id);
			return {};
		}
		return target;
	}

	QStringList Folders()
	{
		QStringList out;
		for (const std::string& f : Host::GetBaseStringListSetting("ArnaSX2", "NextGenFolders"))
			out << QString::fromStdString(f);
		return out;
	}

	void SetFolders(const QStringList& folders)
	{
		std::vector<std::string> list;
		for (const QString& f : folders)
			list.push_back(f.toStdString());
		Host::SetBaseStringListSettingValue("ArnaSX2", "NextGenFolders", list);
		Host::CommitBaseSettingChanges();
	}

	QString EmulatorPath(Platform platform)
	{
		const QDir dir(QDir(QString::fromStdString(EmuFolders::AppRoot)).filePath(EngineFolder(platform)));
		// The exact name has changed between releases, so look for it. The last name also matches as the
		// start of a longer one (a Linux AppImage carries its version in its name).
		QStringList wanted;
		switch (platform)
		{
			case Platform::PS3:
				wanted = QStringList{QStringLiteral("rpcs3")};
				break;
			case Platform::PS4:
				wanted = QStringList{QStringLiteral("shadps4")};
				break;
			case Platform::PS5:
				wanted = QStringList{QStringLiteral("kyty_emulator"), QStringLiteral("kytyps5"), QStringLiteral("kyty")};
				break;
			case Platform::PSP:
				wanted = QStringList{QStringLiteral("ppssppwindows64"), QStringLiteral("ppsspp")};
				break;
		}
		// Remembered for as long as the file is still there. Looking for it means listing the engine's
		// folder, and on Windows that folder also holds the engine's own data (installed games, shader
		// and program caches), which can be tens of thousands of files.
		static std::mutex lock;
		static QHash<int, QString> known;
		{
			std::lock_guard guard(lock);
			const auto it = known.constFind(static_cast<int>(platform));
			if (it != known.constEnd() && QFileInfo(it.value()).isFile())
				return it.value();
		}
		const auto find = [&](QDirIterator::IteratorFlags flags) {
			QDirIterator it(dir.absolutePath(), {QStringLiteral("*.exe"), QStringLiteral("*")}, QDir::Files | QDir::Executable, flags);
			QString best;
			int best_score = -1;
			while (it.hasNext())
			{
				const QFileInfo fi(it.next());
				const QString base = fi.completeBaseName().toLower();
				if (base.contains(QStringLiteral("updater")) || base.contains(QStringLiteral("launcher")))
					continue;
				for (int rank = 0; rank < wanted.size(); rank++)
				{
					// An earlier name in the list beats a later one, and the exact name beats a longer one.
					const bool exact = base == wanted[rank];
					if (!exact && !(rank == wanted.size() - 1 && base.startsWith(wanted[rank])))
						continue;
					const int score = rank * 2 + (exact ? 0 : 1);
					if (best_score < 0 || score < best_score)
					{
						best = fi.absoluteFilePath();
						best_score = score;
					}
				}
			}
			return best;
		};
		// Every bundled engine has its program at the top of its folder; deeper is only a fallback.
		QString best = find(QDirIterator::NoIteratorFlags);
		if (best.isEmpty())
			best = find(QDirIterator::Subdirectories);
		if (!best.isEmpty())
		{
			std::lock_guard guard(lock);
			known.insert(static_cast<int>(platform), best);
		}
		return best;
	}

	bool EngineHasArnaFixes(Platform platform)
	{
		// Written by the build when it bundles the engine; names which build it took.
		QFile note(QDir(QDir(QString::fromStdString(EmuFolders::AppRoot)).filePath(EngineFolder(platform))).filePath(QStringLiteral("ArnaSX2-bundled-license.txt")));
		return note.open(QIODevice::ReadOnly) && note.read(4096).contains("ArnaSX2 fixes");
	}

	QStringList PS2ClassicDiscs(const QString& game_dir)
	{
		QStringList discs;
		const QDir game(game_dir);
		if (!game.exists(QStringLiteral("eboot.bin")))
			return discs;
		// A PS2 disc is never this small; anything smaller is a placeholder.
		constexpr qint64 smallest = 8 * 1024 * 1024;
		const auto add_from = [&discs](const QDir& dir) {
			for (const QFileInfo& fi : dir.entryInfoList({QStringLiteral("*.iso")}, QDir::Files, QDir::Name | QDir::IgnoreCase))
			{
				// Native separators: the PS2 engine opens files through a "\\?\" path on Windows, where a
				// forward slash is not a separator, so "C:/Games/x.iso" would be reported as missing.
				if (fi.size() >= smallest)
					discs << QDir::toNativeSeparators(fi.absoluteFilePath());
			}
		};
		// The game folder itself, then each folder directly inside it (image/, or one named after the
		// PS2 game). Not deeper: the player's own data folders are large and hold no discs.
		add_from(game);
		for (const QFileInfo& sub : game.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::IgnoreCase))
			add_from(QDir(sub.absoluteFilePath()));
		return discs;
	}

	bool FileContainsText(const QString& path, const QByteArray& text)
	{
		QFile file(path);
		if (text.isEmpty() || !file.open(QIODevice::ReadOnly))
			return false;
		// Read in pieces, keeping the end of each piece so text across a boundary is still found.
		QByteArray window;
		while (!file.atEnd())
		{
			window += file.read(1 << 20);
			if (window.contains(text))
				return true;
			window = window.right(text.size() - 1);
		}
		return false;
	}

	bool EngineSupportsOption(Platform platform, const char* option)
	{
		const QString exe = EmulatorPath(platform);
		if (exe.isEmpty())
			return false;
		// Remembered per program file (path, size and date), so the file is read once per engine build.
		const QFileInfo fi(exe);
		const QString key = QStringLiteral("%1|%2|%3|%4").arg(exe).arg(fi.size()).arg(fi.lastModified().toMSecsSinceEpoch()).arg(QLatin1String(option));
		static QHash<QString, bool> known;
		if (const auto it = known.constFind(key); it != known.constEnd())
			return it.value();
		const bool found = FileContainsText(exe, QByteArray(option));
		known.insert(key, found);
		return found;
	}

	QString WorkingDirectory(Platform platform)
	{
		QString dir;
#ifdef _WIN32
		const QString exe = EmulatorPath(platform);
		if (exe.isEmpty())
			return {};
		dir = QFileInfo(exe).absolutePath();
#else
		dir = QDir(QString::fromStdString(EmuFolders::DataRoot)).filePath(EngineFolder(platform));
#endif
		if (platform == Platform::PS4)
			QDir().mkpath(QDir(dir).filePath(QStringLiteral("user")));
		else
			QDir().mkpath(dir);
		return dir;
	}

	bool PS3FirmwareInstalled()
	{
		// The PS3 engine keeps the installed system software under dev_flash in its data folder:
		// next to the program on Windows, in the user's configuration folder elsewhere.
		QStringList data_dirs;
#ifdef _WIN32
		const QString exe = EmulatorPath(Platform::PS3);
		if (!exe.isEmpty())
		{
			const QDir exe_dir(QFileInfo(exe).absolutePath());
			data_dirs << exe_dir.filePath(QStringLiteral("portable")) << exe_dir.absolutePath();
		}
#else
		data_dirs << QDir(QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)).filePath(QStringLiteral("rpcs3"));
#endif
		for (const QString& dir : data_dirs)
		{
			if (QFileInfo::exists(QDir(dir).filePath(QStringLiteral("dev_flash/sys/external/liblv2.sprx"))))
				return true;
		}
		return false;
	}

	QStringList LaunchArguments(const Game& game, bool full_screen, const QString& engine_log)
	{
		QStringList args;
		switch (game.platform)
		{
			case Platform::PS4:
				return {QStringLiteral("-g"), game.dir};
			case Platform::PS3:
				// No library window of the engine's own: the game opens straight away, and closing its
				// window ends the engine.
				args << QStringLiteral("--no-gui");
				if (full_screen)
					args << QStringLiteral("--fullscreen");
				args << game.dir;
				return args;
			case Platform::PSP:
				if (full_screen)
					args << QStringLiteral("--fullscreen");
				// "Exit" in the engine's pause menu (Esc) closes the engine and returns to ArnaSX2,
				// instead of leaving the player in the engine's own game list.
				args << QStringLiteral("--pause-menu-exit");
				if (!engine_log.isEmpty())
					args << QStringLiteral("--log=") + QDir::toNativeSeparators(engine_log);
				args << game.dir;
				return args;
			case Platform::PS5:
			default:
				return {QStringLiteral("--game"), game.dir};
		}
	}
} // namespace NextGenGames
