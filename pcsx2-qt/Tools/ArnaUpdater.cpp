// SPDX-FileCopyrightText: 2026 ArnaSX2 (Ricky Azwan / ARNA-Tech20)
// SPDX-License-Identifier: GPL-3.0+

#include "ArnaUpdater.h"

#include "MainWindow.h"
#include "QtHost.h"
#include "QtProgressCallback.h"
#include "QtUtils.h"

#include "pcsx2/Config.h"
#include "pcsx2/Host.h"
#include "pcsx2/VMManager.h"

#include "common/FileSystem.h"
#include "common/HTTPDownloader.h"
#include "common/Path.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QUrl>
#include <QtCore/QStorageInfo>
#include <QtCore/QStandardPaths>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QProcess>
#include <QtCore/QRegularExpression>
#include <QtWidgets/QApplication>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QMessageBox>

#include <optional>

#if __has_include("ArnaBuildInfo.h")
#include "ArnaBuildInfo.h" // written by CI: #define ARNA_BUILD_NUMBER <run number>
#endif
#ifndef ARNA_BUILD_NUMBER
#define ARNA_BUILD_NUMBER 0
#endif

namespace
{
	constexpr const char* RELEASES_URL = "https://api.github.com/repos/ARNA-Tech20/ArnaSX2/releases?per_page=15";

	// The program was called ArnaSX2 up to v1.0.45. Releases still carry zips under that name for
	// those copies' updaters (see "Package zips" in windows_build_matrix.yml); this one asks for the
	// new name.
#if _M_SSE >= 0x501
	constexpr const char* ASSET_NAME = "ArnaSX-windows-x64.zip";
#else
	constexpr const char* ASSET_NAME = "ArnaSX-windows-x64-sse4.zip";
#endif

	QString tr(const char* text) { return QCoreApplication::translate("ArnaUpdater", text); }

	struct Release
	{
		int number = 0;
		QString tag;
		QString notes;
		QString download_url;
		qint64 size = 0;
	};

	/// Runs a request and pumps the event loop until it finishes.
	std::optional<std::vector<u8>> Fetch(const std::string& url, ProgressCallback* progress, s32* status_out)
	{
		std::unique_ptr<HTTPDownloader> http = HTTPDownloader::Create(Host::GetHTTPUserAgent());
		if (!http)
			return std::nullopt;
		http->SetTimeout(progress ? 600.0f : 15.0f);
		std::optional<std::vector<u8>> result;
		http->CreateRequest(url, [&](s32 status, const std::string&, std::vector<u8> data) {
			*status_out = status;
			if (status == HTTPDownloader::HTTP_STATUS_OK)
				result = std::move(data);
		}, progress);
		while (http->HasAnyRequests())
		{
			QApplication::processEvents(QEventLoop::AllEvents, 10);
			http->PollRequests();
		}
		return result;
	}

	std::optional<Release> NewestRelease(QString* error)
	{
		s32 status = 0;
		const std::optional<std::vector<u8>> body = Fetch(RELEASES_URL, nullptr, &status);
		if (!body.has_value())
		{
			*error = tr("Could not reach GitHub (status %1).").arg(status);
			return std::nullopt;
		}
		const QJsonDocument doc = QJsonDocument::fromJson(QByteArray(reinterpret_cast<const char*>(body->data()), body->size()));
		static const QRegularExpression tag_re(QStringLiteral("^v1\\.0\\.(\\d+)$"));
		std::optional<Release> best;
		for (const QJsonValue& value : doc.array())
		{
			const QJsonObject rel = value.toObject();
			if (rel.value(QStringLiteral("draft")).toBool() || rel.value(QStringLiteral("prerelease")).toBool())
				continue;
			const QRegularExpressionMatch m = tag_re.match(rel.value(QStringLiteral("tag_name")).toString());
			if (!m.hasMatch())
				continue;
			Release r;
			r.number = m.captured(1).toInt();
			r.tag = m.captured(0);
			r.notes = rel.value(QStringLiteral("body")).toString();
			for (const QJsonValue& a : rel.value(QStringLiteral("assets")).toArray())
			{
				const QJsonObject asset = a.toObject();
				if (asset.value(QStringLiteral("name")).toString() == QLatin1String(ASSET_NAME))
				{
					r.download_url = asset.value(QStringLiteral("browser_download_url")).toString();
					r.size = asset.value(QStringLiteral("size")).toInteger();
				}
			}
			if (!r.download_url.isEmpty() && (!best || r.number > best->number))
				best = r;
		}
		if (!best)
			*error = tr("No ArnaSX release was found.");
		return best;
	}

#ifdef _WIN32
	/// Writes a PowerShell script that waits for this process to exit, unpacks the zip over the
	/// install folder (user files are not in the zip, so they are kept) and starts the program again.
	bool StartInstaller(const QString& zip_path, QString* error)
	{
		const QString app_dir = QDir::toNativeSeparators(QCoreApplication::applicationDirPath());
		const QString exe = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
		const QString script_path = QDir::toNativeSeparators(QDir::temp().filePath(QStringLiteral("arnasx2-update.ps1")));
		const QString pid = QString::number(QCoreApplication::applicationPid());
		auto quote = [](QString s) { return QStringLiteral("'") + s.replace(QStringLiteral("'"), QStringLiteral("''")) + QStringLiteral("'"); };

		// needs proper testing on a non-portable install in Program Files (needs write access there).
		const QString script = QStringLiteral(
			"$ErrorActionPreference = 'Stop'\r\n"
			"try { Wait-Process -Id %1 -Timeout 60 -ErrorAction SilentlyContinue } catch {}\r\n"
			"Start-Sleep -Milliseconds 500\r\n"
			"$zip = %2; $dest = %3; $tmp = Join-Path (Split-Path -Parent $zip) 'arnasx2-update'\r\n"
			"try {\r\n"
			"  if (Test-Path $tmp) { Remove-Item $tmp -Recurse -Force }\r\n"
			"  Expand-Archive -LiteralPath $zip -DestinationPath $tmp -Force\r\n"
			"  $src = Join-Path $tmp 'ArnaSX'\r\n"
			"  if (-not (Test-Path $src)) { $src = Join-Path $tmp 'ArnaSX2' }\r\n"
			"  if (-not (Test-Path $src)) { $src = $tmp }\r\n"
			"  Copy-Item -Path (Join-Path $src '*') -Destination $dest -Recurse -Force\r\n"
			// A copy that was installed as ArnaSX2 keeps ArnaSX2.exe, and its shortcuts point at it.
			// The zip only brings ArnaSX.exe, so the program under its old name (and the one this
			// update was started from, whatever it is called) is refreshed from it.
			"  $new = Join-Path $dest 'ArnaSX.exe'\r\n"
			"  if (Test-Path -LiteralPath $new) {\r\n"
			"    foreach ($old in @(%4, (Join-Path $dest 'ArnaSX2.exe'))) {\r\n"
			"      if ((Test-Path -LiteralPath $old) -and ((Split-Path -Leaf $old) -ne 'ArnaSX.exe')) { Copy-Item -LiteralPath $new -Destination $old -Force }\r\n"
			"    }\r\n"
			"  }\r\n"
			"} catch {\r\n"
			"  Add-Type -AssemblyName PresentationFramework\r\n"
			"  [System.Windows.MessageBox]::Show(\"ArnaSX update failed: $($_.Exception.Message)\", 'ArnaSX') | Out-Null\r\n"
			"}\r\n"
			"Remove-Item $tmp -Recurse -Force -ErrorAction SilentlyContinue\r\n"
			"Remove-Item $zip -Force -ErrorAction SilentlyContinue\r\n"
			"Start-Process -FilePath %4\r\n")
								   .arg(pid, quote(QDir::toNativeSeparators(zip_path)), quote(app_dir), quote(exe));

		QFile f(script_path);
		if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate) || f.write(script.toUtf8()) < 0)
		{
			*error = tr("Could not write the update script.");
			return false;
		}
		f.close();
		if (!QProcess::startDetached(QStringLiteral("powershell.exe"),
				{QStringLiteral("-NoProfile"), QStringLiteral("-ExecutionPolicy"), QStringLiteral("Bypass"),
					QStringLiteral("-WindowStyle"), QStringLiteral("Hidden"), QStringLiteral("-File"), script_path}))
		{
			*error = tr("Could not start the installer.");
			return false;
		}
		return true;
	}
#endif

#ifdef _WIN32
	/// Saves the downloaded update where there is room for it and its unpacked copy (about four times
	/// its size), trying the temp folder first. Returns the file's path, or empty with the real reasons
	/// in @p error (a full C: drive is the usual one).
	QString SaveDownload(const std::vector<u8>& zip, const QString& file_name, QString* error)
	{
		const qint64 size = static_cast<qint64>(zip.size());
		const qint64 needed = size * 4;
		QStringList dirs{QDir::tempPath(), QString::fromStdString(EmuFolders::Cache),
			QStandardPaths::writableLocation(QStandardPaths::DownloadLocation), QCoreApplication::applicationDirPath()};
		dirs.removeAll(QString());
		dirs.removeDuplicates();
		QStringList problems;
		for (const QString& dir : dirs)
		{
			QDir().mkpath(dir);
			const QStorageInfo storage(dir);
			if (storage.isValid() && storage.bytesAvailable() < needed)
			{
				problems << tr("%1: only %2 MB free, about %3 MB needed")
								.arg(QDir::toNativeSeparators(dir))
								.arg(storage.bytesAvailable() / (1024 * 1024))
								.arg(needed / (1024 * 1024));
				continue;
			}
			const QString path = QDir(dir).filePath(file_name);
			QFile::remove(path);
			QFile f(path);
			if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
			{
				problems << QStringLiteral("%1: %2").arg(QDir::toNativeSeparators(dir), f.errorString());
				continue;
			}
			qint64 done = 0;
			while (done < size)
			{
				const qint64 n = f.write(reinterpret_cast<const char*>(zip.data()) + done, std::min<qint64>(size - done, 8 * 1024 * 1024));
				if (n <= 0)
					break;
				done += n;
			}
			const bool ok = (done == size) && f.flush();
			const QString why = f.errorString();
			f.close();
			if (ok)
				return path;
			QFile::remove(path);
			problems << QStringLiteral("%1: %2").arg(QDir::toNativeSeparators(dir), why);
		}
		*error = problems.join(QLatin1Char('\n'));
		return {};
	}
#endif

	void Install(QWidget* parent, const Release& rel)
	{
#ifdef _WIN32
		if (VMManager::HasValidVM())
		{
			QMessageBox::information(parent, tr("ArnaSX Update"), tr("Close the running game first, then try again."));
			return;
		}
		QtModalProgressCallback progress(parent);
		progress.SetTitle(tr("ArnaSX Update").toUtf8().constData());
		progress.SetStatusText(tr("Downloading %1...").arg(rel.tag).toUtf8().constData());
		progress.SetCancellable(true);
		s32 status = 0;
		const std::optional<std::vector<u8>> zip = Fetch(rel.download_url.toStdString(), &progress, &status);
		if (!zip.has_value() || zip->size() < 1024 * 1024)
		{
			if (status != HTTPDownloader::HTTP_STATUS_CANCELLED)
				QMessageBox::critical(parent, tr("ArnaSX Update"), tr("Download failed (status %1).").arg(status));
			return;
		}
		QString save_error;
		const QString zip_path = SaveDownload(*zip, QStringLiteral("ArnaSX-%1.zip").arg(rel.tag), &save_error);
		if (zip_path.isEmpty())
		{
			// Say why (usually a full drive), and offer the download page so the update is still reachable.
			QMessageBox box(QMessageBox::Critical, tr("ArnaSX Update"),
				tr("The update was downloaded but could not be saved. Free up some disk space and try again."), QMessageBox::Close, parent);
			box.setInformativeText(save_error);
			QPushButton* page = box.addButton(tr("Open Download Page"), QMessageBox::ActionRole);
			box.exec();
			if (box.clickedButton() == page)
				QtUtils::OpenURL(parent, QUrl(QStringLiteral("https://github.com/ARNA-Tech20/ArnaSX2/releases/tag/") + rel.tag));
			return;
		}
		QString error;
		if (!StartInstaller(zip_path, &error))
		{
			QMessageBox::critical(parent, tr("ArnaSX Update"), error);
			return;
		}
		QMetaObject::invokeMethod(g_main_window, "requestExit", Qt::QueuedConnection, Q_ARG(bool, false));
#else
		QtUtils::OpenURL(parent, QUrl(QStringLiteral("https://github.com/ARNA-Tech20/ArnaSX2/releases/tag/") + rel.tag));
#endif
	}
} // namespace

int ArnaUpdater::CurrentBuildNumber()
{
	return ARNA_BUILD_NUMBER;
}

void ArnaUpdater::Check(QWidget* parent, bool user_requested)
{
	const int current = CurrentBuildNumber();
	if (current == 0 && !user_requested)
		return; // a local build has no release number to compare

	QString error;
	const std::optional<Release> newest = NewestRelease(&error);
	if (!newest.has_value())
	{
		if (user_requested)
			QMessageBox::warning(parent, tr("ArnaSX Update"), error);
		return;
	}
	if (newest->number <= current)
	{
		if (user_requested)
			QMessageBox::information(parent, tr("ArnaSX Update"), tr("You have the newest version (v1.0.%1).").arg(current));
		return;
	}
	if (!user_requested && Host::GetBaseIntSettingValue("ArnaSX2", "SkippedUpdate", 0) >= newest->number)
		return;

	QMessageBox box(parent);
	box.setWindowTitle(tr("ArnaSX Update"));
	box.setIcon(QMessageBox::Information);
	box.setText(tr("<b>ArnaSX %1 is available.</b><br>You have %2.<br><br>Install it now? ArnaSX will close, update and start again. "
				   "Your settings, memory cards and save states are kept.")
					.arg(newest->tag)
					.arg(current > 0 ? QStringLiteral("v1.0.%1").arg(current) : tr("a local build")));
	box.setDetailedText(newest->notes);
	QPushButton* install = box.addButton(tr("Install now"), QMessageBox::AcceptRole);
	QPushButton* skip = box.addButton(tr("Skip this version"), QMessageBox::DestructiveRole);
	box.addButton(tr("Later"), QMessageBox::RejectRole);
	box.setDefaultButton(install);
	box.exec();
	if (box.clickedButton() == install)
	{
		Install(parent, newest.value());
	}
	else if (box.clickedButton() == skip)
	{
		Host::SetBaseIntSettingValue("ArnaSX2", "SkippedUpdate", newest->number);
		Host::CommitBaseSettingChanges();
	}
}
