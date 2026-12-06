// SPDX-FileCopyrightText: 2026 ArnaSX2 (Ricky Azwan / ARNA-Tech20)
// SPDX-License-Identifier: GPL-3.0+

#include "NextGenGames.h"

#include "pcsx2/Config.h"
#include "pcsx2/Host.h"

#include <QtCore/QDateTime>
#include <QtCore/QHash>
#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QRegularExpression>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QtEndian>

#include <functional>
#include <set>

namespace NextGenGames
{
	static void ForEachSfoString(const QByteArray& data, const std::function<void(const QByteArray&, const QString&)>& fn);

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

	std::optional<Game> ReadGameDir(const QString& dir)
	{
		const QDir d(dir);
		if (!d.exists(QStringLiteral("eboot.bin")))
			return std::nullopt;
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
		const QDir dir(QDir(QString::fromStdString(EmuFolders::AppRoot)).filePath(platform == Platform::PS4 ? QStringLiteral("ps4") : QStringLiteral("ps5")));
		// The exact name has changed between releases, so look for it.
		const QStringList wanted = platform == Platform::PS4 ? QStringList{QStringLiteral("shadps4")} : QStringList{QStringLiteral("kyty_emulator"), QStringLiteral("kytyps5"), QStringLiteral("kyty")};
		QDirIterator it(dir.absolutePath(), {QStringLiteral("*.exe"), QStringLiteral("*")}, QDir::Files | QDir::Executable, QDirIterator::Subdirectories);
		QString best;
		while (it.hasNext())
		{
			const QFileInfo fi(it.next());
			const QString base = fi.completeBaseName().toLower();
			if (base.contains(QStringLiteral("updater")) || base.contains(QStringLiteral("launcher")))
				continue;
			for (int rank = 0; rank < wanted.size(); rank++)
			{
				if (base == wanted[rank] || (rank == wanted.size() - 1 && base.startsWith(wanted[rank])))
				{
					if (best.isEmpty() || rank == 0)
						best = fi.absoluteFilePath();
				}
			}
		}
		return best;
	}

	bool EngineHasArnaFixes(Platform platform)
	{
		// Written by the build when it bundles the engine; names which build it took.
		QFile note(QDir(QDir(QString::fromStdString(EmuFolders::AppRoot)).filePath(platform == Platform::PS4 ? QStringLiteral("ps4") : QStringLiteral("ps5")))
					   .filePath(QStringLiteral("ArnaSX2-bundled-license.txt")));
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
		dir = QDir(QString::fromStdString(EmuFolders::DataRoot)).filePath(platform == Platform::PS4 ? QStringLiteral("ps4") : QStringLiteral("ps5"));
#endif
		if (platform == Platform::PS4)
			QDir().mkpath(QDir(dir).filePath(QStringLiteral("user")));
		else
			QDir().mkpath(dir);
		return dir;
	}

	QStringList LaunchArguments(const Game& game)
	{
		if (game.platform == Platform::PS4)
			return {QStringLiteral("-g"), game.dir};
		return {QStringLiteral("--game"), game.dir};
	}
} // namespace NextGenGames
