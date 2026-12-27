// SPDX-FileCopyrightText: 2026 ArnaSX2 (Ricky Azwan / ARNA-Tech20)
// SPDX-License-Identifier: GPL-3.0+

#include "PS4Tuning.h"
#include "NextGenGames.h"

#include "pcsx2/ArnaZip.h"
#include "pcsx2/Host.h"

#include "common/HTTPDownloader.h"

#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QRegularExpression>
#include <QtCore/QStandardPaths>
#include <QtCore/QSaveFile>
#include <QtCore/QXmlStreamReader>
#include <QtWidgets/QApplication>

#ifdef _MSC_VER
#include <intrin.h>
#elif defined(__x86_64__) || defined(__i386__)
#include <cpuid.h>
#endif

#include <algorithm>
#include <cstring>
#include <map>
#include <mutex>
#include <optional>

namespace PS4Tuning
{
	namespace
	{
		constexpr const char* SECTION = "ArnaSX2";
		const QString NO_PATCHES = QStringLiteral("__none__");

		/// Where shadPS4 runs and keeps its "user" folder (see NextGenGames::WorkingDirectory).
		QString PS4Root()
		{
			if (NextGenGames::EmulatorPath(NextGenGames::Platform::PS4).isEmpty())
				return {};
			return NextGenGames::WorkingDirectory(NextGenGames::Platform::PS4);
		}

		QJsonObject ReadJson(const QString& path)
		{
			QFile f(path);
			if (!f.open(QIODevice::ReadOnly))
				return {};
			return QJsonDocument::fromJson(f.readAll()).object();
		}

		bool WriteFile(const QString& path, const QByteArray& data)
		{
			QDir().mkpath(QFileInfo(path).absolutePath());
			QSaveFile f(path);
			if (!f.open(QIODevice::WriteOnly))
				return false;
			f.write(data);
			return f.commit();
		}

		/// Sets @p values inside @p section of the JSON file, keeping every other key (shadPS4 does the same).
		bool MergeJson(const QString& path, const std::map<QString, QJsonObject>& sections)
		{
			QJsonObject root = ReadJson(path);
			for (const auto& [name, values] : sections)
			{
				QJsonObject s = root.value(name).toObject();
				for (auto it = values.begin(); it != values.end(); ++it)
					s.insert(it.key(), it.value());
				root.insert(name, s);
			}
			return WriteFile(path, QJsonDocument(root).toJson(QJsonDocument::Indented));
		}

		// ---- patch collections -------------------------------------------------------------------

		struct PatchFile
		{
			QString path;     // absolute path of the bundled xml
			QString source;   // "<collection>/<file>"
			QStringList ids;  // TitleID list
			struct Entry
			{
				QString name, note, author, app_version, app_elf;
				bool version_free = false;
			};
			std::vector<Entry> entries;
		};

		bool ParsePatchFile(const QString& path, PatchFile* out)
		{
			QFile f(path);
			if (!f.open(QIODevice::ReadOnly))
				return false;
			QXmlStreamReader xml(&f);
			PatchFile::Entry* current = nullptr;
			while (!xml.atEnd())
			{
				// readNext(), not readNextStartElement(): the latter reports "premature end" after the root closes.
				if (xml.readNext() != QXmlStreamReader::StartElement)
					continue;
				const QStringView n = xml.name();
				if (n == QLatin1String("ID"))
				{
					out->ids << xml.readElementText().trimmed().toUpper();
				}
				else if (n == QLatin1String("Metadata"))
				{
					const QXmlStreamAttributes a = xml.attributes();
					out->entries.push_back({a.value(QLatin1String("Name")).toString(), a.value(QLatin1String("Note")).toString(),
						a.value(QLatin1String("Author")).toString(), a.value(QLatin1String("AppVer")).toString(),
						a.value(QLatin1String("AppElf")).toString(), false});
					current = &out->entries.back();
				}
				else if (n == QLatin1String("Line") && current)
				{
					const QStringView type = xml.attributes().value(QLatin1String("Type"));
					if (type == QLatin1String("mask") || type == QLatin1String("mask_jump32"))
						current->version_free = true;
				}
			}
			return !xml.hasError() && !out->ids.isEmpty() && !out->entries.empty();
		}

		QString PatchSourcesDir()
		{
			const QString root = PS4Root();
			return root.isEmpty() ? QString() : QDir(root).filePath(QStringLiteral("patch-sources"));
		}

		struct Collection
		{
			const char* name;   // folder under patch-sources
			const char* url;    // GitHub zip of the default branch
			const char* folder; // where the xml files are inside the zip
		};
		constexpr Collection COLLECTIONS[] = {
			{"ps4_cheats", "https://codeload.github.com/shadps4-emu/ps4_cheats/zip/refs/heads/main", "/PATCHES/"},
			{"GoldHEN", "https://codeload.github.com/GoldHEN/GoldHEN_Patch_Repository/zip/refs/heads/main", "/patches/xml/"},
		};

		std::mutex s_index_lock;
		std::vector<PatchFile> s_index;
		bool s_index_built = false;

		/// All bundled patch files (ps4/patch-sources/<collection>/**.xml), parsed once per run.
		const std::vector<PatchFile>& Index()
		{
			std::lock_guard lock(s_index_lock);
			if (s_index_built)
				return s_index;
			s_index_built = true;
			const QString root = PatchSourcesDir();
			if (root.isEmpty() || !QDir(root).exists())
				return s_index;
			QDirIterator it(root, {QStringLiteral("*.xml")}, QDir::Files, QDirIterator::Subdirectories);
			while (it.hasNext())
			{
				PatchFile pf;
				pf.path = it.next();
				pf.source = QDir(root).relativeFilePath(pf.path);
				if (ParsePatchFile(pf.path, &pf))
					s_index.push_back(std::move(pf));
			}
			// shadPS4's own collection first: its patches are made and checked with shadPS4.
			std::stable_sort(s_index.begin(), s_index.end(), [](const PatchFile& a, const PatchFile& b) {
				const auto rank = [](const PatchFile& f) { return f.source.startsWith(QLatin1String("ps4_cheats")) ? 0 : 1; };
				return rank(a) != rank(b) ? rank(a) < rank(b) : a.source < b.source;
			});
			return s_index;
		}

		QString Key(const PatchFile& f, const PatchFile::Entry& e) { return f.source + QLatin1Char('|') + e.name + QLatin1Char('|') + e.app_version; }

		/// Which kind of recommended patch a name is: 1 frame rate, 2 intro skip, 3 performance, 0 none.
		/// Only one patch per kind is recommended: two 60 FPS patches from different authors fight each other.
		int RecommendedKind(const QString& name)
		{
			static const QRegularExpression fps(QStringLiteral(R"(\b60\s*fps|fps\s*unlock|unlock(ed)?\s*(fps|frame))"), QRegularExpression::CaseInsensitiveOption);
			static const QRegularExpression intro(QStringLiteral(R"(skip\s*(the\s*)?intro)"), QRegularExpression::CaseInsensitiveOption);
			static const QRegularExpression perf(QStringLiteral(R"(performance)"), QRegularExpression::CaseInsensitiveOption);
			if (fps.match(name).hasMatch())
				return 1;
			if (intro.match(name).hasMatch())
				return 2;
			if (perf.match(name).hasMatch())
				return 3;
			return 0;
		}

		/// The xml text of @p f with isEnabled="true|false" set on each <Metadata> entry.
		std::optional<QByteArray> WithEnabled(const PatchFile& f, const std::vector<bool>& enabled)
		{
			QFile in(f.path);
			if (!in.open(QIODevice::ReadOnly))
				return std::nullopt;
			QString text = QString::fromUtf8(in.readAll());
			// Comments could hold "<Metadata" too; drop them so the textual edit lines up with the parsed entries.
			static const QRegularExpression comment(QStringLiteral("<!--.*?-->"), QRegularExpression::DotMatchesEverythingOption);
			text.remove(comment);
			static const QRegularExpression tag(QStringLiteral(R"(<Metadata\b[^>]*>)"));
			static const QRegularExpression old_attr(QStringLiteral(R"(\s+isEnabled\s*=\s*"[^"]*")"));
			QString out;
			qsizetype pos = 0;
			size_t index = 0;
			auto it = tag.globalMatch(text);
			while (it.hasNext())
			{
				const QRegularExpressionMatch m = it.next();
				if (index >= enabled.size())
					return std::nullopt; // the file doesn't look like what was parsed; leave it out
				QString t = m.captured(0);
				t.remove(old_attr);
				t.insert(QStringLiteral("<Metadata").size(), enabled[index] ? QStringLiteral(" isEnabled=\"true\"") : QStringLiteral(" isEnabled=\"false\""));
				out += text.mid(pos, m.capturedStart() - pos) + t;
				pos = m.capturedEnd();
				index++;
			}
			if (index != enabled.size())
				return std::nullopt;
			out += text.mid(pos);
			return out.toUtf8();
		}
	} // namespace

	QString UserDir()
	{
		const QString root = PS4Root();
		if (root.isEmpty())
			return {};
		const QString dir = QDir(root).filePath(QStringLiteral("user"));
		QDir().mkpath(dir);
		return dir;
	}

	Profile GetProfile(const QString& title_id)
	{
		const std::string v = Host::GetBaseStringSettingValue(SECTION, ("PS4Profile_" + title_id.toStdString()).c_str(), "Balanced");
		return v == "Speed" ? Profile::Speed : v == "Accurate" ? Profile::Accurate : Profile::Balanced;
	}

	void SetProfile(const QString& title_id, Profile profile)
	{
		const char* v = profile == Profile::Speed ? "Speed" : profile == Profile::Accurate ? "Accurate" : "Balanced";
		Host::SetBaseStringSettingValue(SECTION, ("PS4Profile_" + title_id.toStdString()).c_str(), v);
		Host::CommitBaseSettingChanges();
	}

	QString ProfileName(Profile profile)
	{
		switch (profile)
		{
			case Profile::Speed: return QStringLiteral("Speed");
			case Profile::Accurate: return QStringLiteral("Fix Glitches");
			default: return QStringLiteral("Balanced");
		}
	}

	bool FullScreen() { return Host::GetBaseBoolSettingValue(SECTION, "PS4FullScreen", true); }

	void SetFullScreen(bool on)
	{
		Host::SetBaseBoolSettingValue(SECTION, "PS4FullScreen", on);
		Host::CommitBaseSettingChanges();
	}

	std::vector<Patch> PatchesFor(const QString& title_id, const QString& app_version)
	{
		std::vector<Patch> out;
		const QString id = title_id.toUpper();
		bool kind_taken[4] = {};
		for (const PatchFile& f : Index())
		{
			if (!f.ids.contains(id))
				continue;
			for (const PatchFile::Entry& e : f.entries)
			{
				if (!e.app_elf.isEmpty() && e.app_elf != QLatin1String("eboot.bin"))
					continue; // shadPS4 only patches eboot.bin from ArnaSX2's launch
				const bool fits = e.version_free || e.app_version.isEmpty() || e.app_version == app_version;
				const int kind = fits ? RecommendedKind(e.name) : 0;
				const bool recommended = kind != 0 && !kind_taken[kind];
				if (recommended)
					kind_taken[kind] = true;
				out.push_back({Key(f, e), f.source, e.name, e.note, e.author, e.app_version, e.version_free, recommended});
			}
		}
		// Recommended first, then the ones for this game version, then the rest.
		std::stable_sort(out.begin(), out.end(), [&app_version](const Patch& a, const Patch& b) {
			const auto rank = [&app_version](const Patch& p) { return p.recommended ? 0 : (p.version_free || p.app_version == app_version) ? 1 : 2; };
			return rank(a) < rank(b);
		});
		return out;
	}

	QStringList EnabledPatches(const QString& title_id, const QString& app_version)
	{
		const std::vector<std::string> saved = Host::GetBaseStringListSetting(SECTION, ("PS4Patches_" + title_id.toStdString()).c_str());
		if (!saved.empty())
		{
			QStringList keys;
			for (const std::string& k : saved)
			{
				if (QString::fromStdString(k) != NO_PATCHES)
					keys << QString::fromStdString(k);
			}
			return keys;
		}
		QStringList keys;
		for (const Patch& p : PatchesFor(title_id, app_version))
		{
			if (p.recommended)
				keys << p.key;
		}
		return keys;
	}

	void SetEnabledPatches(const QString& title_id, const QStringList& keys)
	{
		std::vector<std::string> v;
		for (const QString& k : keys)
			v.push_back(k.toStdString());
		if (v.empty())
			v.push_back(NO_PATCHES.toStdString()); // "none" is a choice too, unlike "never chose"
		Host::SetBaseStringListSettingValue(SECTION, ("PS4Patches_" + title_id.toStdString()).c_str(), v);
		Host::CommitBaseSettingChanges();
	}

	bool PatchesDownloaded()
	{
		const QString dir = PatchSourcesDir();
		return !dir.isEmpty() && QFileInfo::exists(QDir(dir).filePath(QStringLiteral("updated.txt")));
	}

	bool PatchesNeedUpdate()
	{
		const QFileInfo stamp(QDir(PatchSourcesDir()).filePath(QStringLiteral("updated.txt")));
		return !stamp.exists() || stamp.lastModified().daysTo(QDateTime::currentDateTime()) >= 14;
	}

	bool UpdatePatches(QString* summary)
	{
		const QString dir = PatchSourcesDir();
		if (dir.isEmpty())
		{
			*summary = QStringLiteral("The PS4 emulator is missing.");
			return false;
		}
		std::unique_ptr<HTTPDownloader> http = HTTPDownloader::Create(Host::GetHTTPUserAgent());
		if (!http)
		{
			*summary = QStringLiteral("Could not start a download.");
			return false;
		}
		http->SetTimeout(60.0f);
		QStringList done, failed;
		for (const Collection& c : COLLECTIONS)
		{
			http->CreateRequest(c.url, [&done, &failed, &dir, c](s32 status, const std::string&, std::vector<u8> data) {
				const QString target = QDir(dir).filePath(QString::fromLatin1(c.name));
				if (status != HTTPDownloader::HTTP_STATUS_OK)
				{
					failed << QString::fromLatin1(c.name);
					return;
				}
				// Unpack into a fresh folder and only then replace the old one, so a bad download keeps the last good set.
				const QString fresh = target + QStringLiteral(".new");
				QDir(fresh).removeRecursively();
				const int n = ArnaZip::ExtractMatching(data, c.folder, ".xml", fresh.toStdString());
				if (n <= 0)
				{
					QDir(fresh).removeRecursively();
					failed << QString::fromLatin1(c.name);
					return;
				}
				QDir(target).removeRecursively();
				QDir().rename(fresh, target);
				done << QStringLiteral("%1 (%2 games)").arg(QString::fromLatin1(c.name)).arg(n);
			});
		}
		while (http->HasAnyRequests())
		{
			QApplication::processEvents(QEventLoop::AllEvents, 10);
			http->PollRequests();
		}
		if (!done.isEmpty())
		{
			QFile stamp(QDir(dir).filePath(QStringLiteral("updated.txt")));
			if (stamp.open(QIODevice::WriteOnly | QIODevice::Truncate))
				stamp.write(QDateTime::currentDateTimeUtc().toString(Qt::ISODate).toUtf8());
			std::lock_guard lock(s_index_lock);
			s_index.clear();
			s_index_built = false;
		}
		*summary = done.isEmpty() ? QStringLiteral("Could not download game patches. Check your internet connection.") :
									QStringLiteral("Game patches updated: %1.%2")
										.arg(done.join(QStringLiteral(", ")))
										.arg(failed.isEmpty() ? QString() : QStringLiteral(" Failed: %1.").arg(failed.join(QStringLiteral(", "))));
		return !done.isEmpty();
	}

	bool HasSystemFiles()
	{
		const QString dir = UserDir();
		if (dir.isEmpty())
			return false;
		return !QDir(QDir(dir).filePath(QStringLiteral("sys_modules"))).entryList({QStringLiteral("*.sprx")}, QDir::Files).isEmpty();
	}

	int ImportSystemFiles(const QString& from, QString* summary)
	{
		const QString user = UserDir();
		if (user.isEmpty())
		{
			*summary = QStringLiteral("The PS4 emulator is missing, so there is nowhere to put the files.");
			return 0;
		}
		const QDir modules(QDir(user).filePath(QStringLiteral("sys_modules")));
		const QDir fonts(QDir(user).filePath(QStringLiteral("fonts")));
		QDir().mkpath(modules.absolutePath());
		QDir().mkpath(fonts.absolutePath());
		int sprx = 0, font = 0, failed = 0;
		QDirIterator it(from, QDir::Files, QDirIterator::Subdirectories);
		while (it.hasNext())
		{
			const QFileInfo fi(it.next());
			const QString ext = fi.suffix().toLower();
			const bool is_module = ext == QLatin1String("sprx");
			const bool is_font = (ext == QLatin1String("otf") || ext == QLatin1String("ttf") || ext == QLatin1String("ttc")) &&
								 fi.absolutePath().contains(QStringLiteral("font"), Qt::CaseInsensitive);
			if (!is_module && !is_font)
				continue;
			const QString dest = (is_module ? modules : fonts).filePath(fi.fileName());
			QFile::remove(dest);
			if (QFile::copy(fi.absoluteFilePath(), dest))
				(is_module ? sprx : font)++;
			else
				failed++;
		}
		if (sprx == 0 && font == 0)
			*summary = QStringLiteral("No PS4 system files (.sprx) were found in that folder. Pick the folder you dumped from your PS4's "
									  "system (it holds files like libSceNgs2.sprx).");
		else
			*summary = QStringLiteral("Copied %1 system modules and %2 fonts.%3")
						   .arg(sprx)
						   .arg(font)
						   .arg(failed ? QStringLiteral(" %1 files could not be copied.").arg(failed) : QString());
		return sprx + font;
	}

	QString PS5SystemModulesDir()
	{
		const QString dir = NextGenGames::WorkingDirectory(NextGenGames::Platform::PS5);
		return dir.isEmpty() ? QString() : QDir(dir).filePath(QStringLiteral("sys_modules"));
	}

	namespace
	{
		const QStringList PS5_MODULE_FILTERS{QStringLiteral("*.sprx"), QStringLiteral("*.prx"), QStringLiteral("*.elf")};

		/// A decrypted module starts with the ELF signature. One copied straight off the console is
		/// still encrypted and starts with something else; the engine cannot load that.
		bool IsDecryptedModule(const QString& path)
		{
			QFile file(path);
			return file.open(QIODevice::ReadOnly) && file.read(4) == QByteArray("\x7f" "ELF", 4);
		}
	} // namespace

	bool HasPS5SystemFiles()
	{
		const QString dir = PS5SystemModulesDir();
		return !dir.isEmpty() && !QDir(dir).entryList(PS5_MODULE_FILTERS, QDir::Files).isEmpty();
	}

	int ImportPS5SystemFiles(const QString& from, QString* summary)
	{
		const QString dest_dir = PS5SystemModulesDir();
		if (dest_dir.isEmpty())
		{
			*summary = QStringLiteral("The PS5 emulator is missing, so there is nowhere to put the files.");
			return 0;
		}
		QDir().mkpath(dest_dir);
		int copied = 0, encrypted = 0, failed = 0;
		QDirIterator it(from, PS5_MODULE_FILTERS, QDir::Files, QDirIterator::Subdirectories);
		while (it.hasNext())
		{
			const QFileInfo fi(it.next());
			// Not the folder being filled, if it sits under the one picked.
			if (QDir::cleanPath(fi.absolutePath()).compare(QDir::cleanPath(dest_dir), Qt::CaseInsensitive) == 0)
				continue;
			if (!IsDecryptedModule(fi.absoluteFilePath()))
			{
				encrypted++;
				continue;
			}
			const QString dest = QDir(dest_dir).filePath(fi.fileName());
			QFile::remove(dest);
			if (QFile::copy(fi.absoluteFilePath(), dest))
				copied++;
			else
				failed++;
		}
		if (copied == 0 && encrypted == 0 && failed == 0)
			*summary = QStringLiteral("No PS5 system modules (.sprx or .prx) were found in that folder. Pick the folder with the "
									  "system modules dumped from your own PS5.");
		else
			*summary = QStringLiteral("Copied %1 system modules.%2%3")
						   .arg(copied)
						   .arg(encrypted ? QStringLiteral(" Left out because still encrypted: %1 (the PS5 engine needs "
														   "decrypted modules).")
												.arg(encrypted) :
											QString())
						   .arg(failed ? QStringLiteral(" %1 files could not be copied.").arg(failed) : QString());
		return copied;
	}

	QStringList PS5SystemModuleArguments(bool arna_engine)
	{
		if (!arna_engine || !HasPS5SystemFiles())
			return {};
		return {QStringLiteral("--sys-modules-dir"), QDir::toNativeSeparators(PS5SystemModulesDir())};
	}

	namespace
	{
		/// PCSX2 pad binding -> shadPS4 output names (one binding can feed two outputs for sticks).
		struct PadOutput
		{
			const char* pcsx2;
			const char* shad;
		};
		constexpr PadOutput PAD_OUTPUTS[] = {
			{"Up", "pad_up"}, {"Down", "pad_down"}, {"Left", "pad_left"}, {"Right", "pad_right"},
			{"Triangle", "triangle"}, {"Circle", "circle"}, {"Cross", "cross"}, {"Square", "square"},
			{"Select", "touchpad_center"}, {"Start", "options"},
			{"L1", "l1"}, {"L2", "l2"}, {"L3", "l3"}, {"R1", "r1"}, {"R2", "r2"}, {"R3", "r3"},
			{"LUp", "axis_left_y_minus"}, {"LDown", "axis_left_y_plus"}, {"LLeft", "axis_left_x_minus"}, {"LRight", "axis_left_x_plus"},
			{"RUp", "axis_right_y_minus"}, {"RDown", "axis_right_y_plus"}, {"RLeft", "axis_right_x_minus"}, {"RRight", "axis_right_x_plus"},
		};

		/// "Keyboard/Return" -> "enter". Empty when shadPS4 has no name for the key.
		QString KeyboardName(QString key)
		{
			bool keypad = false;
			if (key.startsWith(QLatin1String("Numpad")))
			{
				keypad = true;
				key = key.mid(6);
			}
			if (keypad)
			{
				if (key.size() == 1 && key[0].isDigit())
					return QStringLiteral("kp") + key;
				static const std::map<QString, QString> kp = {{QStringLiteral("Plus"), QStringLiteral("kpplus")},
					{QStringLiteral("Minus"), QStringLiteral("kpminus")}, {QStringLiteral("Asterisk"), QStringLiteral("kpasterisk")},
					{QStringLiteral("Slash"), QStringLiteral("kpslash")}, {QStringLiteral("Period"), QStringLiteral("kpperiod")},
					{QStringLiteral("Enter"), QStringLiteral("kpenter")}, {QStringLiteral("Return"), QStringLiteral("kpenter")}};
				const auto it = kp.find(key);
				return it != kp.end() ? it->second : QString();
			}
			if (key.size() == 1 && key[0].isLetterOrNumber())
				return key.toLower();
			if (key.size() >= 2 && key[0] == QLatin1Char('F') && key.mid(1).toInt() >= 1 && key.mid(1).toInt() <= 12)
				return key.toLower();
			static const std::map<QString, QString> named = {
				{QStringLiteral("Up"), QStringLiteral("up")}, {QStringLiteral("Down"), QStringLiteral("down")},
				{QStringLiteral("Left"), QStringLiteral("left")}, {QStringLiteral("Right"), QStringLiteral("right")},
				{QStringLiteral("Return"), QStringLiteral("enter")}, {QStringLiteral("Enter"), QStringLiteral("enter")},
				{QStringLiteral("Space"), QStringLiteral("space")}, {QStringLiteral("Escape"), QStringLiteral("escape")},
				{QStringLiteral("Backspace"), QStringLiteral("backspace")}, {QStringLiteral("Tab"), QStringLiteral("tab")},
				{QStringLiteral("Shift"), QStringLiteral("lshift")}, {QStringLiteral("Control"), QStringLiteral("lctrl")},
				{QStringLiteral("Alt"), QStringLiteral("lalt")}, {QStringLiteral("Insert"), QStringLiteral("insert")},
				{QStringLiteral("Delete"), QStringLiteral("delete")}, {QStringLiteral("Home"), QStringLiteral("home")},
				{QStringLiteral("End"), QStringLiteral("end")}, {QStringLiteral("PageUp"), QStringLiteral("pgup")},
				{QStringLiteral("PageDown"), QStringLiteral("pgdown")}, {QStringLiteral("CapsLock"), QStringLiteral("capslock")},
				{QStringLiteral("Comma"), QStringLiteral("comma")}, {QStringLiteral("Period"), QStringLiteral("period")},
				{QStringLiteral("Slash"), QStringLiteral("slash")}, {QStringLiteral("Backslash"), QStringLiteral("backslash")},
				{QStringLiteral("Semicolon"), QStringLiteral("semicolon")}, {QStringLiteral("Apostrophe"), QStringLiteral("apostrophe")},
				{QStringLiteral("BracketLeft"), QStringLiteral("lbracket")}, {QStringLiteral("BracketRight"), QStringLiteral("rbracket")},
				{QStringLiteral("Minus"), QStringLiteral("minus")}, {QStringLiteral("Equal"), QStringLiteral("equals")},
				{QStringLiteral("QuoteLeft"), QStringLiteral("grave")},
			};
			const auto it = named.find(key);
			return it != named.end() ? it->second : QString();
		}

		/// "SDL-0/FaceSouth" -> "cross"; "SDL-0/+LeftTrigger" -> "l2"; "SDL-0/-LeftY" -> "axis_left_y". Empty if unknown.
		QString ControllerName(QString input, bool* is_axis)
		{
			*is_axis = false;
			QChar sign;
			if (input.startsWith(QLatin1Char('+')) || input.startsWith(QLatin1Char('-')))
			{
				sign = input[0];
				input = input.mid(1);
			}
			static const std::map<QString, QString> buttons = {
				{QStringLiteral("FaceSouth"), QStringLiteral("cross")}, {QStringLiteral("FaceEast"), QStringLiteral("circle")},
				{QStringLiteral("FaceWest"), QStringLiteral("square")}, {QStringLiteral("FaceNorth"), QStringLiteral("triangle")},
				{QStringLiteral("A"), QStringLiteral("cross")}, {QStringLiteral("B"), QStringLiteral("circle")},
				{QStringLiteral("X"), QStringLiteral("square")}, {QStringLiteral("Y"), QStringLiteral("triangle")},
				{QStringLiteral("Back"), QStringLiteral("back")}, {QStringLiteral("Start"), QStringLiteral("options")},
				{QStringLiteral("LeftStick"), QStringLiteral("l3")}, {QStringLiteral("RightStick"), QStringLiteral("r3")},
				{QStringLiteral("LeftShoulder"), QStringLiteral("l1")}, {QStringLiteral("RightShoulder"), QStringLiteral("r1")},
				{QStringLiteral("DPadUp"), QStringLiteral("pad_up")}, {QStringLiteral("DPadDown"), QStringLiteral("pad_down")},
				{QStringLiteral("DPadLeft"), QStringLiteral("pad_left")}, {QStringLiteral("DPadRight"), QStringLiteral("pad_right")},
				{QStringLiteral("Touchpad"), QStringLiteral("touchpad_center")},
				{QStringLiteral("LeftTrigger"), QStringLiteral("l2")}, {QStringLiteral("RightTrigger"), QStringLiteral("r2")},
			};
			static const std::map<QString, QString> axes = {
				{QStringLiteral("LeftX"), QStringLiteral("axis_left_x")}, {QStringLiteral("LeftY"), QStringLiteral("axis_left_y")},
				{QStringLiteral("RightX"), QStringLiteral("axis_right_x")}, {QStringLiteral("RightY"), QStringLiteral("axis_right_y")},
			};
			if (const auto it = axes.find(input); it != axes.end())
			{
				*is_axis = true;
				return it->second;
			}
			const auto it = buttons.find(input);
			return it != buttons.end() ? it->second : QString();
		}
	} // namespace

	QString ShadPS4InputConfig(bool ps2_classic)
	{
		QStringList kb, pad;
		for (const PadOutput& out : PAD_OUTPUTS)
		{
			for (const std::string& raw : Host::GetBaseStringListSetting("Pad1", out.pcsx2))
			{
				const QString binding = QString::fromStdString(raw).trimmed();
				if (binding.contains(QLatin1Char('&')))
					continue; // chords (A & B) have no shadPS4 equivalent for one output
				const qsizetype slash = binding.indexOf(QLatin1Char('/'));
				if (slash < 0)
					continue;
				const QString source = binding.left(slash);
				const QString input = binding.mid(slash + 1);
				QString target = QString::fromLatin1(out.shad);
				if (ps2_classic && std::strcmp(out.pcsx2, "Select") == 0)
					target = QStringLiteral("touchpad_left");
				else if (ps2_classic && std::strcmp(out.pcsx2, "Start") == 0)
					target = QStringLiteral("touchpad_right");
				if (source == QLatin1String("Keyboard"))
				{
					const QString key = KeyboardName(input);
					if (!key.isEmpty())
						kb << QStringLiteral("%1 = %2").arg(target, key);
				}
				else if (source.startsWith(QLatin1String("SDL-")) || source.startsWith(QLatin1String("XInput-")) ||
						 source.startsWith(QLatin1String("DInput-")))
				{
					bool is_axis = false;
					const QString name = ControllerName(input, &is_axis);
					if (name.isEmpty())
						continue;
					if (is_axis)
					{
						// Stick halves (LUp = -LeftY ...) become one whole axis on the shadPS4 side, so only
						// same-direction moves carry over (a stick swapped left<->right does; X<->Y does not).
						// Inverted halves are not carried over. Needs proper testing with real pads.
						if (!target.startsWith(QLatin1String("axis_")))
							continue;
						const QString out_axis = target.left(target.lastIndexOf(QLatin1Char('_')));
						if (out_axis.right(2) == name.right(2))
							pad << QStringLiteral("%1 = %2").arg(out_axis, name);
					}
					else
					{
						pad << QStringLiteral("%1 = %2").arg(target, name);
					}
				}
			}
		}
		pad.removeDuplicates();
		kb.removeDuplicates();
		// Anything ArnaSX2 has no controller binding for keeps shadPS4's standard one, so a controller
		// always works fully even with an unusual (or empty) ArnaSX2 setup.
		const auto has = [&pad](const QString& out) {
			return std::any_of(pad.begin(), pad.end(), [&out](const QString& line) { return line.startsWith(out + QStringLiteral(" =")); });
		};
		for (const char* standard : {"pad_up", "pad_down", "pad_left", "pad_right", "triangle", "circle", "cross", "square", "options",
				 "l1", "l2", "l3", "r1", "r2", "r3", "axis_left_x", "axis_left_y", "axis_right_x", "axis_right_y"})
		{
			const QString out = QString::fromLatin1(standard);
			// For a PS2 Classic the Start button is the PS2's START (touchpad right), not OPTIONS: one
			// button doing both would open the player's menu on every press.
			if (ps2_classic && out == QLatin1String("options"))
				continue;
			if (!has(out))
				pad << QStringLiteral("%1 = %1").arg(out);
		}
		if (ps2_classic)
		{
			if (!has(QStringLiteral("touchpad_left")))
				pad << QStringLiteral("touchpad_left = back");
			if (!has(QStringLiteral("touchpad_right")))
				pad << QStringLiteral("touchpad_right = options");
		}
		else if (!has(QStringLiteral("touchpad_center")))
			pad << QStringLiteral("touchpad_center = back");
		const float dz = std::clamp(Host::GetBaseFloatSettingValue("Pad1", "Deadzone", 0.0f), 0.0f, 0.9f);
		const int dz_value = std::clamp(static_cast<int>(dz * 127.0f), 1, 127);
		QString ini = QStringLiteral("# ArnaSX2: written from your ArnaSX controller 1 setup each time a PS4 game starts.\n"
									 "# Delete this first line to keep your own changes.\n\n# Keyboard bindings\n");
		ini += kb.join(QLatin1Char('\n')) + QStringLiteral("\n\n# Controller bindings\n") + pad.join(QLatin1Char('\n'));
		ini += QStringLiteral("\n\nanalog_deadzone = leftjoystick, %1, 127\nanalog_deadzone = rightjoystick, %1, 127\n").arg(dz_value);
		return ini;
	}

	bool HostCpuIsAmd()
	{
		// CPUID 0x80000001 ECX bit 6: SSE4a, which only AMD CPUs have. PS4 and PS5 games are built for
		// an AMD CPU and may use it; on other CPUs the emulators have to patch or trap those instructions.
		static const bool amd = []() {
#if defined(_M_X86) || defined(__x86_64__) || defined(_M_X64)
#ifdef _MSC_VER
			int r[4] = {};
			__cpuid(r, static_cast<int>(0x80000000u));
			if (static_cast<unsigned>(r[0]) < 0x80000001u)
				return false;
			__cpuid(r, static_cast<int>(0x80000001u));
			return (r[2] & (1 << 6)) != 0;
#else
			unsigned a = 0, b = 0, c = 0, d = 0;
			if (!__get_cpuid(0x80000001u, &a, &b, &c, &d))
				return false;
			return (c & (1u << 6)) != 0;
#endif
#else
			return false;
#endif
		}();
		return amd;
	}

	static bool IsWindowsHost()
	{
#ifdef _WIN32
		return true;
#else
		return false;
#endif
	}

	static std::vector<Option> OptionsFor(bool ps5, bool host_is_amd, bool windows)
	{
		std::vector<Option> o;
		if (ps5)
		{
			o.push_back({"IntelFix", "Intel CPU fix",
				"PS5 games are made for an AMD CPU. On an Intel CPU this rewrites the AMD-only instructions so the game "
				"does not crash on them. Ticked for you when your CPU is not AMD.",
				!host_is_amd});
			if (windows)
				o.push_back({"CrashGuard", "Crash protection (Windows)",
					"Protects a small area of memory games rely on that Windows otherwise overwrites. Prevents random "
					"crashes in some games; costs a little speed.",
					true});
			o.push_back({"SafeGraphics", "Safe graphics (for graphics driver crashes)",
				"Use when the screen goes black and the graphics driver restarts (on AMD cards the AMD Bug Report Tool "
				"appears). Sends work to the graphics card in smaller pieces and waits for the screen. Slower.",
				false});
			o.push_back({"BasicGraphics", "Basic graphics features (if Safe graphics was not enough)",
				"Stops the PS5 engine using the newer, optional features of your graphics card and uses its simpler "
				"methods instead. Try it with Safe graphics when the graphics driver still crashes. Slower, and a few "
				"effects can look different: anything a game draws with a geometry shader (often particles, grass or "
				"trails) is left out.",
				false});
			o.push_back({"GeometryTask", "Draw geometry effects another way (new, for AMD cards)",
				"Brings back what a game draws with a geometry shader (black squares on cars, missing grass or "
				"particles) by running that work in a separate step the AMD driver handles. Works with or without "
				"Basic graphics. New: if the graphics driver crashes with it, untick it.",
				false});
			o.push_back({"AccurateTextures", "Accurate textures",
				"Fixes missing textures and wrong transparency in some games. Slower.", false});
			o.push_back({"HiddenObjects", "Hide what should be hidden",
				"Fixes lights or objects showing through walls. Costs some speed.", false});
			o.push_back({"FixSpeed", "Fix game running too fast", "Runs the game clock at the PS5's own rate.", false});
			o.push_back({"Psn", "Pretend to be signed in to PSN",
				"For games that stop at a sign-in or network check. Nothing is sent online.", false});
			o.push_back({"PlayGo", "Game says it is still installing",
				"Tells the game all of its data is already installed.", false});
		}
		else if (windows)
		{
			o.push_back({"CrashGuard", "Crash protection (Windows)",
				"Protects a small area of memory games rely on that Windows otherwise overwrites. Try it when a game "
				"crashes at random; costs a little speed.",
				false});
		}
		return o;
	}

	std::vector<Option> Options(bool ps5) { return OptionsFor(ps5, HostCpuIsAmd(), IsWindowsHost()); }

	static std::string OptionKey(const QString& title_id, const char* key)
	{
		return "NextGenOpt_" + std::string(key) + "_" + title_id.toStdString();
	}

	static bool GetOptionWith(const QString& title_id, const std::vector<Option>& options, const char* key)
	{
		for (const Option& o : options)
		{
			if (std::strcmp(o.key, key) == 0)
				return Host::GetBaseBoolSettingValue(SECTION, OptionKey(title_id, key).c_str(), o.default_on);
		}
		return false; // not offered on this PC
	}

	bool GetOption(const QString& title_id, bool ps5, const char* key) { return GetOptionWith(title_id, Options(ps5), key); }

	void SetOption(const QString& title_id, const char* key, bool on)
	{
		Host::SetBaseBoolSettingValue(SECTION, OptionKey(title_id, key).c_str(), on);
		Host::CommitBaseSettingChanges();
	}

	QStringList PS5Arguments(const QString& title_id)
	{
		// Newer options go only to an engine that knows them: an engine stops on one it does not know.
		using NextGenGames::EngineSupportsOption;
		using NextGenGames::Platform;
		return PS5ArgumentsFor(title_id, HostCpuIsAmd(), IsWindowsHost(), EngineSupportsOption(Platform::PS5, "--basic-gpu-features"),
				   EngineSupportsOption(Platform::PS5, "--geometry-task")) +
			   PS5SystemModuleArguments(EngineSupportsOption(Platform::PS5, "--sys-modules-dir"));
	}

	const char* NextFix(const QString& title_id, bool ps5, const char* fix_option)
	{
		// Graphics driver crashes: Safe graphics first, then Basic graphics features on top of it.
		if (ps5 && fix_option && std::strcmp(fix_option, "SafeGraphics") == 0 && GetOption(title_id, true, "SafeGraphics"))
			return "BasicGraphics";
		return fix_option;
	}

	QStringList PS5ArgumentsFor(const QString& title_id, bool host_is_amd, bool windows, bool arna_engine, bool geometry_task_engine)
	{
		const std::vector<Option> options = OptionsFor(true, host_is_amd, windows);
		const auto on = [&](const char* key) { return GetOptionWith(title_id, options, key); };
		// Flags of the pinned KytyPS5 build (see its --help); an unknown flag stops it, so keep this in step.
		// No --skip-notice-screen: a real PS5 shows a game's notices on first start, and games are tested
		// that way, so ArnaSX2 keeps the console's behaviour.
		QStringList args{QStringLiteral("--shader-cache"), QStringLiteral("--no-splash"), QStringLiteral("--hide-cursor")};
		if (FullScreen())
			args << QStringLiteral("--fullscreen");
		switch (GetProfile(title_id))
		{
			case Profile::Speed:
				args << QStringLiteral("--relaxed-shader-float");
				break;
			case Profile::Accurate:
				args << QStringLiteral("--readback-linear-images") << QStringLiteral("--readback-tiled-images");
				break;
			default:
				break;
		}
		// Compatibility switches (names from the KytyPS5 launcher: "Intel CPU compatibility",
		// "Windows SysV red zone crash protection", ...). Needs proper testing per game.
		if (on("IntelFix"))
			args << QStringLiteral("--amd-cpu");
		if (windows && on("CrashGuard"))
			args << QStringLiteral("--redzone");
		if (on("SafeGraphics"))
		{
			// Smaller submissions give the driver less to choke on in one go (a long one is what trips the
			// driver's timeout), and Fifo is the present mode every driver handles. 128 is a starting value.
			// Needs proper testing on AMD cards.
			args << QStringLiteral("--flush-draws") << QStringLiteral("128") << QStringLiteral("--present-mode") << QStringLiteral("Fifo");
		}
		// An option of ArnaSX2's own engine build only; the official build stops on an option it does not know.
		if (arna_engine && on("BasicGraphics"))
			args << QStringLiteral("--basic-gpu-features");
		// Only an engine from 69941f3 on knows it.
		if (geometry_task_engine && on("GeometryTask"))
			args << QStringLiteral("--geometry-task");
		if (on("AccurateTextures"))
			args << QStringLiteral("--sync-raw-image-buffers");
		if (on("HiddenObjects"))
			args << QStringLiteral("--occlusion-queries");
		if (on("FixSpeed"))
			args << QStringLiteral("--guest-tsc");
		if (on("Psn"))
			args << QStringLiteral("--emulate-psn");
		if (on("PlayGo"))
			args << QStringLiteral("--playgo-hack");
		return args;
	}

	QString RunLogPath(NextGenGames::Platform platform)
	{
		const QString dir = NextGenGames::WorkingDirectory(platform);
		return dir.isEmpty() ? QString() : QDir(dir).filePath(QStringLiteral("arnasx2-last-run.log"));
	}

	QString RunLogPath(bool ps5)
	{
		return RunLogPath(ps5 ? NextGenGames::Platform::PS5 : NextGenGames::Platform::PS4);
	}

	QString EngineLogPath(NextGenGames::Platform platform)
	{
		if (platform != NextGenGames::Platform::PSP)
			return {};
		const QString dir = NextGenGames::WorkingDirectory(platform);
		return dir.isEmpty() ? QString() : QDir(dir).filePath(QStringLiteral("arnasx2-engine.log"));
	}

	static QString FileTail(const QString& path, int max_lines)
	{
		QFile f(path);
		if (path.isEmpty() || !f.open(QIODevice::ReadOnly))
			return {};
		const qint64 keep = 256 * 1024;
		if (f.size() > keep)
			f.seek(f.size() - keep);
		const QStringList lines = QString::fromUtf8(f.readAll()).split(QLatin1Char('\n'));
		return lines.mid(std::max<qsizetype>(0, lines.size() - max_lines)).join(QLatin1Char('\n'));
	}

	QString NewestFrameCapture(NextGenGames::Platform platform, const QDateTime& since)
	{
		QDir dir;
		QStringList filter;
		if (platform == NextGenGames::Platform::PS5)
		{
			dir.setPath(QDir(NextGenGames::WorkingDirectory(platform)).filePath(QStringLiteral("_FrameCapture")));
			filter << QStringLiteral("*.zip");
		}
		else if (platform == NextGenGames::Platform::PS4)
		{
			dir.setPath(QDir(UserDir()).filePath(QStringLiteral("captures")));
			filter << QStringLiteral("frame_*.zip");
		}
		else
		{
			return {};
		}
		const QFileInfoList files = dir.entryInfoList(filter, QDir::Files, QDir::Time); // newest first
		return (files.isEmpty() || files.first().lastModified() < since) ? QString() : files.first().absoluteFilePath();
	}

	QString SkippedWork::Summary() const
	{
		QStringList parts;
		const auto add = [&parts](int count, const char* one, const char* many) {
			if (count > 0)
				parts << QStringLiteral("%1 %2").arg(count).arg(QLatin1String(count == 1 ? one : many));
		};
		add(shaders, "shader", "shaders");
		add(draws, "kind of drawing", "kinds of drawing");
		add(dispatches, "kind of effect or calculation", "kinds of effect or calculation");
		add(textures, "texture", "textures");
		add(commands, "graphics command", "graphics commands");
		if (parts.size() < 2)
			return parts.join(QString());
		const QString last = parts.takeLast();
		return parts.join(QStringLiteral(", ")) + QStringLiteral(" and ") + last;
	}

	SkippedWork FindSkippedWork(const QString& log_text)
	{
		// Only the engines' own wording counts: other lines of the log use the word "skipped" as well.
		static const QRegularExpression skipped(QStringLiteral(
			"\\b((?:[a-z]+ shader 0x[0-9a-f]+(?: \\(permutation\\))?|"
			"(?:Indexed draw|Indirect draw|Draw)(?: with vertex shader [^:]*)?|"
			"(?:Indirect dispatch|Dispatch)(?: of (?:the program at|shader) 0x[0-9a-f]+)?|"
			"Texture of an image heap|"
			"GPU command(?: \\w+)? \\(?0x[0-9a-f]+\\)?|GPU register \\w+ 0x[0-9a-f]+)) skipped: ([^\\x1b\\r\\n]*)"));
		SkippedWork work;
		for (const QStringView line : QStringView(log_text).split(QLatin1Char('\n')))
		{
			if (!line.contains(QLatin1String(" skipped: ")))
				continue;
			const QRegularExpressionMatch m = skipped.match(line.toString());
			if (!m.hasMatch())
				continue;
			const QString what = m.captured(1);
			const QString text = QStringLiteral("%1 skipped: %2").arg(what, m.captured(2).trimmed());
			if (work.lines.contains(text))
				continue;
			work.lines << text;
			if (what.startsWith(QLatin1String("GPU command")))
				work.commands++;
			else if (what.startsWith(QLatin1String("GPU register")))
				work.registers++;
			else if (what.startsWith(QLatin1String("Texture")))
				work.textures++;
			else if (what.contains(QLatin1String("ispatch")))
				work.dispatches++;
			else if (what.startsWith(QLatin1String("Draw")) || what.startsWith(QLatin1String("Ind")))
				work.draws++;
			else
				work.shaders++;
		}
		return work;
	}

	SkippedWork RunSkippedWork(NextGenGames::Platform platform, const QDateTime& since)
	{
		if (platform != NextGenGames::Platform::PS4 && platform != NextGenGames::Platform::PS5)
			return {};
		QStringList paths{RunLogPath(platform)};
		if (platform == NextGenGames::Platform::PS4)
			paths << QDir(UserDir()).filePath(QStringLiteral("log/shad_log.txt"));
		QByteArray found;
		for (const QString& path : paths)
		{
			QFile file(path);
			// One second of grace: some file systems keep whole or even seconds only.
			if (path.isEmpty() || (since.isValid() && QFileInfo(path).lastModified() < since.addSecs(-2)) || !file.open(QIODevice::ReadOnly))
				continue;
			// The reasons are listed once, when they first come up, which can be long before the end.
			constexpr qint64 MAX_READ = 256 * 1024 * 1024;
			while (!file.atEnd() && file.pos() < MAX_READ)
			{
				const QByteArray line = file.readLine(64 * 1024);
				if (line.isEmpty())
					break;
				if (line.contains(" skipped: "))
					found += line.endsWith('\n') ? line : line + '\n';
			}
		}
		return FindSkippedWork(QString::fromUtf8(found));
	}

	bool IsNewSkippedWork(const QString& title_id, const SkippedWork& work)
	{
		// An unknown register often does not change the picture. It is listed, but not worth a message.
		if (work.shaders + work.draws + work.dispatches + work.textures + work.commands == 0)
			return false;
		const std::string key = "SkippedWork_" + title_id.toStdString();
		QStringList known = QString::fromStdString(Host::GetBaseStringSettingValue(SECTION, key.c_str(), "")).split(QLatin1Char(','), Qt::SkipEmptyParts);
		bool changed = false;
		for (const QString& line : work.lines)
		{
			// Addresses differ from run to run; the reason and the kind of work do not.
			static const QRegularExpression address(QStringLiteral("(the program at|header|value) 0x[0-9a-f]+"));
			const QByteArray text = QString(line).replace(address, QStringLiteral("a program")).toUtf8();
			const QString id = QString::number(qChecksum(text), 16) + QString::number(text.size(), 16);
			if (known.contains(id))
				continue;
			known << id;
			changed = true;
		}
		if (!changed)
			return false;
		constexpr qsizetype MAX_KNOWN = 512;
		if (known.size() > MAX_KNOWN)
			known = known.mid(known.size() - MAX_KNOWN);
		Host::SetBaseStringSettingValue(SECTION, key.c_str(), known.join(QLatin1Char(',')).toStdString().c_str());
		Host::CommitBaseSettingChanges();
		return true;
	}

	QString RunLogTail(NextGenGames::Platform platform, int max_lines)
	{
		QString out = FileTail(RunLogPath(platform), max_lines);
		if (platform == NextGenGames::Platform::PS4)
		{
			// shadPS4 keeps its real log in user/log/shad_log.txt; its console output is only part of it.
			const QString shad = FileTail(QDir(UserDir()).filePath(QStringLiteral("log/shad_log.txt")), max_lines);
			if (!shad.isEmpty())
				out += QStringLiteral("\n---- shad_log.txt ----\n") + shad;
		}
		else if (platform == NextGenGames::Platform::PS3)
		{
			// The PS3 engine writes RPCS3.log afresh on every start: in "log" next to the program on
			// Windows, in the user's cache folder elsewhere.
#ifdef _WIN32
			const QString log = QDir(NextGenGames::WorkingDirectory(platform)).filePath(QStringLiteral("log/RPCS3.log"));
#else
			const QString log = QDir(QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation)).filePath(QStringLiteral("rpcs3/RPCS3.log"));
#endif
			const QString tail = FileTail(log, max_lines);
			if (!tail.isEmpty())
				out += QStringLiteral("\n---- RPCS3.log ----\n") + tail;
		}
		else if (platform == NextGenGames::Platform::PSP)
		{
			const QString tail = FileTail(EngineLogPath(platform), max_lines);
			if (!tail.isEmpty())
				out += QStringLiteral("\n---- engine log ----\n") + tail;
		}
		return out;
	}

	QString RunLogTail(bool ps5, int max_lines)
	{
		return RunLogTail(ps5 ? NextGenGames::Platform::PS5 : NextGenGames::Platform::PS4, max_lines);
	}

	Diagnosis DiagnosePS3Log(const QString& log_text)
	{
		Diagnosis d;
		const QStringList lines = log_text.split(QLatin1Char('\n'));
		// A game that could not be started: the engine names the reason on one line.
		static const QRegularExpression boot(QStringLiteral("Booting '.*' (?:with cli argument )?failed: reason: (.+)$"));
		for (qsizetype i = lines.size() - 1; i >= 0; i--)
		{
			const QRegularExpressionMatch m = boot.match(lines[i].trimmed());
			if (!m.hasMatch())
				continue;
			const QString reason = m.captured(1).trimmed();
			d.crashed = true;
			d.detail = lines[i].trimmed();
			if (reason.startsWith(QLatin1String("Firmware is missing")))
			{
				d.headline = QStringLiteral("The PS3 system software is not installed yet.");
				d.advice = QStringLiteral("No PS3 game starts without it. In the PS Hub menu choose Install PS3 System Software and pick the "
										  "PS3UPDAT.PUP file from the console maker's own website.");
			}
			else if (reason.startsWith(QLatin1String("Firmware is too old")))
			{
				d.headline = QStringLiteral("This game needs newer PS3 system software than the one installed.");
				d.advice = QStringLiteral("Download the newest PS3UPDAT.PUP from the console maker's own website and install it again from the "
										  "PS Hub menu (Install PS3 System Software).");
			}
			else if (reason.contains(QLatin1String("decryption key for the disc")))
			{
				d.headline = QStringLiteral("This PS3 disc image is still locked.");
				d.advice = QStringLiteral("A copy of a PS3 disc is locked with that disc's own key. The PS3 engine opens it when the key file made "
										  "while dumping your disc sits next to the image with the same name (Game.iso and Game.dkey). ArnaSX "
										  "does not supply keys.");
			}
			else if (reason.startsWith(QLatin1String("Failed to decrypt content")))
			{
				d.headline = QStringLiteral("This PS3 game is locked to a PlayStation account.");
				d.advice = QStringLiteral("Games bought from the PlayStation Store need the licence from your own console. Add it in the PS3 engine "
										  "(PS Hub menu > Open PS3 Engine). ArnaSX does not supply licences.");
			}
			else if (reason.startsWith(QLatin1String("Invalid")) || reason.startsWith(QLatin1String("Nothing to boot")))
			{
				d.headline = QStringLiteral("The PS3 engine could not find a complete game here.");
				d.advice = QStringLiteral("A PS3 game is a folder with PS3_GAME inside (PARAM.SFO and USRDIR/EBOOT.BIN), or an installed game "
										  "folder with PARAM.SFO and USRDIR. Check that the copy finished and nothing is missing.");
			}
			else
			{
				d.headline = QStringLiteral("The PS3 engine could not start this game: %1.").arg(reason);
				d.advice = QStringLiteral("Open the PS3 engine from the PS Hub menu to see its own message, or send a report.");
			}
			return d;
		}
		// A game that stopped while running: the engine marks what ended it as fatal ("·F ").
		for (qsizetype i = lines.size() - 1; i >= 0; i--)
		{
			const QString line = lines[i].trimmed();
			if (!line.startsWith(QStringLiteral("\u00B7F ")))
				continue;
			d.crashed = true;
			d.headline = QStringLiteral("The PS3 engine stopped the game on an error.");
			d.detail = line;
			d.advice = QStringLiteral("Not every PS3 game runs yet, and some need their own settings. The PS3 engine's settings for one game are "
									  "in its own window (PS Hub menu > Open PS3 Engine, then right-click the game). If it still stops, send a "
									  "report: the log names the exact error.");
			return d;
		}
		return d;
	}

	Diagnosis DiagnoseRun(NextGenGames::Platform platform, const QString& log_text)
	{
		switch (platform)
		{
			case NextGenGames::Platform::PS4:
				return DiagnoseLog(false, log_text);
			case NextGenGames::Platform::PS5:
				return DiagnoseLog(true, log_text);
			case NextGenGames::Platform::PS3:
				return DiagnosePS3Log(log_text);
			case NextGenGames::Platform::PSP:
			default:
				// The PSP engine shows its own message when a game cannot run; its log has no line that
				// reliably means "crashed", so nothing is claimed here.
				return {};
		}
	}

	Diagnosis DiagnoseLog(bool ps5, const QString& log_text)
	{
		Diagnosis d;
		// The engines leave out a draw or dispatch they cannot do and name the reason ("... skipped: ...").
		// The game went on after those lines, so whatever they quote is not why it stopped.
		QStringList lines = log_text.split(QLatin1Char('\n'));
		lines.removeIf([](const QString& line) { return line.contains(QLatin1String(" skipped: ")); });
		const auto find_last = [&lines](const QString& needle) {
			for (qsizetype i = lines.size() - 1; i >= 0; i--)
			{
				if (lines[i].contains(needle, Qt::CaseInsensitive))
					return i;
			}
			return static_cast<qsizetype>(-1);
		};
		const auto context = [&lines](qsizetype at, int count) {
			QStringList out;
			for (qsizetype i = at; i < lines.size() && out.size() < count; i++)
			{
				if (!lines[i].trimmed().isEmpty())
					out << lines[i].trimmed();
			}
			return out.join(QLatin1Char('\n'));
		};
		const QString engine = ps5 ? QStringLiteral("PS5") : QStringLiteral("PS4");

		// The graphics card first: its errors usually cause whatever else is logged after them.
		struct Marker
		{
			const char* text; // the emulators print Vulkan results both ways: VK_ERROR_DEVICE_LOST and ErrorDeviceLost
			const char* text2;
			const char* headline;
			const char* advice;
			const char* fix;
		};
		static const Marker gpu[] = {
			{"ERROR_DEVICE_LOST", "ErrorDeviceLost", "The graphics driver crashed while the game was running.",
				"Update your graphics driver (AMD, NVIDIA or Intel) to the newest version. In Game Settings, Safe graphics makes the "
				"game easier on the driver.",
				"SafeGraphics"},
			{"ERROR_OUT_OF_DEVICE_MEMORY", "ErrorOutOfDeviceMemory", "The graphics card ran out of memory.",
				"Close other programs and games first. This game may need a graphics card with more memory.", nullptr},
			{"ERROR_OUT_OF_HOST_MEMORY", "ErrorOutOfHostMemory", "The PC ran out of memory.", "Close other programs first.", nullptr},
			{"ERROR_INCOMPATIBLE_DRIVER", "ErrorIncompatibleDriver", "The graphics driver is too old for this emulator.",
				"Update your graphics driver.", nullptr},
			{"No suitable Vulkan", "No suitable Vulkan", "No graphics card that supports Vulkan was found.", "Update your graphics driver.", nullptr},
		};
		// ArnaSX's PS5 engine build ends a failure report with how much memory Windows had left to hand out
		// (RAM plus paging file), and says when that was nearly none. Running out of it makes whatever asked
		// next fail, usually the graphics driver, so it is checked before the graphics errors it causes.
		if (ps5)
		{
			static const QRegularExpression left_of(QStringLiteral(R"(Windows has (\d+) MB left to hand out of (\d+) MB)"));
			qsizetype at = find_last(QStringLiteral("Host memory is nearly used up"));
			if (at < 0)
				at = find_last(QStringLiteral("Windows could not provide"));
			if (at >= 0)
			{
				QString numbers;
				for (qsizetype i = std::max<qsizetype>(0, at - 2); i < lines.size() && i <= at + 2; i++)
				{
					const QRegularExpressionMatch m = left_of.match(lines[i]);
					if (m.hasMatch())
						numbers = QStringLiteral(" (%1 MB left of %2 MB)").arg(m.captured(1), m.captured(2));
				}
				qsizetype from = find_last(QStringLiteral("--- Fatal Error ---"));
				if (from < 0)
					from = find_last(QStringLiteral("--- Error ---"));
				return {true, QStringLiteral("Windows ran out of memory to give the game%1.").arg(numbers),
					context(from >= 0 && from < at ? from : std::max<qsizetype>(0, at - 2), 6),
					QStringLiteral("This is the PC's memory (RAM plus the Windows paging file), not a fault in the game. Close other "
								   "programs first; browsers and launchers hold a lot. If the paging file was set to a small fixed size, "
								   "set it back to \"System managed size\" (Windows Settings > System > About > Advanced system settings > "
								   "Performance > Advanced > Virtual memory), restart the PC and try again. No game setting changes this."),
					nullptr};
			}
		}
		// ArnaSX2's PS5 engine build says how full the graphics card's memory was when its driver gave up
		// ("Memory heap 0 (graphics card): 7900 MB used of 8000 MB"). A full card is a different problem
		// from a driver that crashed with room to spare, and no setting fixes it.
		if (const qsizetype lost = find_last(QStringLiteral("--- Graphics device lost ---")); lost >= 0)
		{
			static const QRegularExpression heap(QStringLiteral(R"(\(graphics card\): (\d+) MB used of (\d+) MB)"));
			QString gpu_name;
			qint64 used = 0, budget = 0;
			QString driver_says;
			for (qsizetype i = lost + 1; i < lines.size() && i < lost + 16; i++)
			{
				if (lines[i].startsWith(QLatin1String("Driver fault: ")) && !lines[i].contains(QLatin1String("does not report")) &&
					!lines[i].contains(QLatin1String("not available")))
					driver_says = lines[i].mid(14).trimmed();
				if (lines[i].startsWith(QLatin1String("GPU: ")))
					gpu_name = lines[i].mid(5).section(QLatin1String(" (vendor"), 0, 0).trimmed();
				const QRegularExpressionMatch m = heap.match(lines[i]);
				if (m.hasMatch())
				{
					used += m.captured(1).toLongLong();
					budget += m.captured(2).toLongLong();
				}
			}
			const QString detail = context(lost, 12);
			if (budget > 0 && used * 100 >= budget * 90)
				return {true, QStringLiteral("Your graphics card ran out of memory (%1 of %2 MB used).").arg(used).arg(budget), detail,
					QStringLiteral("This game needs more graphics memory than %1 has. Close every other program (browsers use graphics "
								   "memory too) and try again. If it still happens, this PC cannot run this game in the PS5 engine yet.")
						.arg(gpu_name.isEmpty() ? QStringLiteral("this card") : gpu_name),
					nullptr};
			return {true,
				QStringLiteral("The graphics driver stopped responding (%1, %2 of %3 MB of its memory in use).")
					.arg(gpu_name.isEmpty() ? QStringLiteral("graphics card") : gpu_name)
					.arg(used)
					.arg(budget),
				detail,
				(driver_says.isEmpty() ? QString() : QStringLiteral("The driver's own explanation: %1\n\n").arg(driver_says)) +
					QStringLiteral("The card had memory to spare, so its driver crashed or took too long. Update the graphics driver. In Game "
								   "Settings, Safe graphics and then Basic graphics features make the game easier on the driver. If it "
								   "still happens with both ticked, send a report with the whole log: its last lines name the shaders "
								   "the game had just built, which is where a fix in the PS5 engine starts."),
				ps5 ? "SafeGraphics" : nullptr};
		}
		for (const Marker& m : gpu)
		{
			qsizetype at = find_last(QString::fromLatin1(m.text));
			if (at < 0)
				at = find_last(QString::fromLatin1(m.text2));
			if (at >= 0)
				return {true, QString::fromLatin1(m.headline), context(at, 2), QString::fromLatin1(m.advice), ps5 ? m.fix : nullptr};
		}

		if (ps5)
		{
			qsizetype at = find_last(QStringLiteral("cannot safely trap"));
			if (at >= 0)
				return {true, QStringLiteral("The game used an AMD-only CPU instruction in a way the PS5 engine cannot handle on this CPU yet."),
					context(at, 2), QStringLiteral("In Game Settings, tick Intel CPU fix and Crash protection. If both are already on, untick Intel CPU fix and try once more; if it still stops, send a report.")};
			// A graphics command the engine has no handler for. ArnaSX2's engine build prints the words
			// around it ("--- Unknown graphics command ---"), which is what a fix needs.
			at = find_last(QStringLiteral("unknown op"));
			if (at >= 0)
			{
				const qsizetype dump = find_last(QStringLiteral("--- Unknown graphics command ---"));
				return {true, QStringLiteral("The game sent a graphics command the PS5 engine does not know yet."),
					dump >= 0 ? context(dump, 30) : context(at, 3),
					QStringLiteral("No setting fixes this one; the PS5 engine has to learn the command. Send a report: it shows the command "
								   "and what came before it.")};
			}
			at = find_last(QStringLiteral("--- Fatal Error ---"));
			if (at >= 0)
			{
				const QString text = context(at + 1, 4);
				if (text.contains(QStringLiteral("Not implemented"), Qt::CaseInsensitive))
					return {true, QStringLiteral("The game needs a console feature the PS5 engine does not have yet."), text,
						QStringLiteral("Settings cannot fix this one. Send a report: the line above says exactly what to add.")};
				return {true, QStringLiteral("The PS5 engine stopped on an error."), text,
					QStringLiteral("Try Fix Glitches in Game Settings. If it still stops, send a report.")};
			}
			at = find_last(QStringLiteral("--- Guest fault context ---"));
			if (at >= 0)
			{
				// The engine counts the AMD-only instructions it had to run without having prepared for them.
				// Each of those can overwrite a few of the game's own values on Windows, so a crash after
				// any of them is not something a setting can fix.
				static const QString marker = QStringLiteral("instruction traps the loader had not prepared for:");
				const qsizetype traps_at = find_last(marker);
				if (traps_at > at)
				{
					const QString& line = lines[traps_at];
					if (line.mid(line.indexOf(marker) + marker.size()).trimmed().toULongLong() > 0)
						return {true, QStringLiteral("The game crashed after running AMD-only instructions the PS5 engine was not prepared for."),
							context(at, 3),
							QStringLiteral("No setting fixes this one. Send a report: the log names each place, which is what a fix needs.")};
				}
				return {true, QStringLiteral("The game itself crashed (it read or ran memory it should not have)."), context(at, 3),
					QStringLiteral("In Game Settings, tick Crash protection, and Intel CPU fix if your CPU is not AMD. If it still crashes, send a report.")};
			}
		}
		else
		{
			static const char* fatal[] = {"Assertion Failed", "Unreachable code", "<Critical>", "Unhandled exception", "Access violation"};
			for (const char* needle : fatal)
			{
				const qsizetype at = find_last(QString::fromLatin1(needle));
				if (at < 0)
					continue;
				const QString text = context(at, 3);
				if (text.contains(QStringLiteral("sys_modules"), Qt::CaseInsensitive) || text.contains(QStringLiteral(".sprx"), Qt::CaseInsensitive))
					return {true, QStringLiteral("The game needs a PS4 system file that is missing."), text,
						QStringLiteral("Import your PS4 system files (PS4 & PS5 menu > Import PS4 System Files).")};
				return {true, QStringLiteral("The PS4 engine stopped on an error."), text,
					QStringLiteral("Try Fix Glitches in Game Settings, and untick game patches made for another game version. If it still stops, send a report.")};
			}
			// ArnaSX2's PS4 engine writes what every part of the game was waiting for when new frames stop
			// coming. Only a report at the end of the log counts: the game was still frozen when it was closed.
			const qsizetype end = find_last(QStringLiteral("--- End of freeze report"));
			if (end >= 0 && lines.size() - end <= 60)
			{
				qsizetype at = end;
				while (at > 0 && !lines[at].contains(QStringLiteral("--- Freeze report")))
					at--;
				return {true, QStringLiteral("The game froze: it stopped drawing new frames."), context(at, 14),
					QStringLiteral("No setting is known to fix a freeze. Send a report: the log now lists what each part of the game "
								   "was waiting for, which is what a fix needs.")};
			}
		}
		Q_UNUSED(engine);
		return d;
	}

	bool PrepareLaunch(const QString& title_id, const QString& app_version, QString* error, bool ps2_classic)
	{
		const QString user = UserDir();
		if (user.isEmpty())
		{
			*error = QStringLiteral("The PS4 emulator is missing.");
			return false;
		}

		// 1. ArnaSX2's defaults. Full screen is borderless ("Windowed" mode + full_screen), and the shader
		//    cache is kept on disk so stutter from shader building only happens the first time.
		std::map<QString, QJsonObject> global;
		global[QStringLiteral("General")] = QJsonObject{{QStringLiteral("show_splash"), false}};
		global[QStringLiteral("GPU")] = QJsonObject{{QStringLiteral("full_screen"), FullScreen()},
			{QStringLiteral("full_screen_mode"), QStringLiteral("Windowed")}, {QStringLiteral("present_mode"), QStringLiteral("Mailbox")}};
		global[QStringLiteral("Vulkan")] = QJsonObject{{QStringLiteral("pipeline_cache_enabled"), true}, {QStringLiteral("pipeline_cache_archived"), true}};
		if (!MergeJson(QDir(user).filePath(QStringLiteral("config.json")), global))
		{
			*error = QStringLiteral("Could not write %1.").arg(QDir(user).filePath(QStringLiteral("config.json")));
			return false;
		}

		// Controller: ArnaSX2's controller 1 setup, unless the player edited the file themselves (marker removed).
		// One shared file for every game ("use_unified_input_config", shadPS4's default, kept on).
		{
			const QString input = QDir(user).filePath(QStringLiteral("input_config/default.ini"));
			QFile existing(input);
			bool ours = !existing.exists();
			if (!ours && existing.open(QIODevice::ReadOnly))
				ours = existing.readLine().startsWith("# ArnaSX2:");
			if (ours)
				WriteFile(input, ShadPS4InputConfig(ps2_classic).toUtf8());
			MergeJson(QDir(user).filePath(QStringLiteral("config.json")),
				{{QStringLiteral("Input"), QJsonObject{{QStringLiteral("use_unified_input_config"), true}}}});
		}

		// 2. The game's profile, as a shadPS4 per-game override file. Needs proper testing per game:
		//    readbacks fix missing effects in some titles but cost speed in all of them.
		const Profile profile = GetProfile(title_id);
		QJsonObject gpu{
			{QStringLiteral("readbacks_mode"), profile == Profile::Accurate ? 1 : 0}, // 0 Disabled, 1 Relaxed
			{QStringLiteral("readback_linear_images_enabled"), profile == Profile::Accurate},
			{QStringLiteral("fast_shader_math"), profile == Profile::Speed},
		};
		// "Windows Guest Red Zone Protection" in shadPS4's own settings; off unless the player ticks it.
		const QJsonObject general{{QStringLiteral("redzone_patches"), GetOption(title_id, false, "CrashGuard")}};
		MergeJson(QDir(user).filePath(QStringLiteral("custom_configs/%1.json").arg(title_id)),
			{{QStringLiteral("GPU"), gpu}, {QStringLiteral("General"), general}});

		// 3. Patches: shadPS4 looks in every folder under user/patches for a files.json and applies the first
		//    file in it that lists the game. ArnaSX2 writes one folder per patch file it uses ("ArnaSX2-1",
		//    "ArnaSX2-2", ...) so patches from several files all apply, each entry switched on or off.
		const QDir patch_root(QDir(user).filePath(QStringLiteral("patches")));
		QDir().mkpath(patch_root.absolutePath());
		for (const QString& old : patch_root.entryList({QStringLiteral("ArnaSX2*")}, QDir::Dirs | QDir::NoDotAndDotDot))
			QDir(patch_root.filePath(old)).removeRecursively();
		const QStringList on = EnabledPatches(title_id, app_version);
		const QString id = title_id.toUpper();
		int folder = 0;
		for (const PatchFile& f : Index())
		{
			if (!f.ids.contains(id))
				continue;
			std::vector<bool> enabled;
			bool any = false;
			for (const PatchFile::Entry& e : f.entries)
			{
				enabled.push_back(on.contains(Key(f, e)));
				any = any || enabled.back();
			}
			if (!any)
				continue;
			const auto data = WithEnabled(f, enabled);
			if (!data)
				continue;
			const QDir dir(patch_root.filePath(QStringLiteral("ArnaSX2-%1").arg(++folder)));
			const QString name = QFileInfo(f.path).fileName();
			QJsonObject files;
			files.insert(name, QJsonArray::fromStringList(f.ids));
			if (!WriteFile(dir.filePath(name), *data) || !WriteFile(dir.filePath(QStringLiteral("files.json")), QJsonDocument(files).toJson()))
				QDir(dir).removeRecursively();
		}
		return true;
	}
} // namespace PS4Tuning
