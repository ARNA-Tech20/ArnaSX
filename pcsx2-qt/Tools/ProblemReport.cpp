// SPDX-FileCopyrightText: 2026 ArnaSX2 (Ricky Azwan / ARNA-Tech20)
// SPDX-License-Identifier: GPL-3.0+

#include "ProblemReport.h"

#include "NextGen/NextGenGames.h"
#include "NextGen/PS4Tuning.h"
#include "ArnaUpdater.h"
#include "QtUtils.h"

#include "pcsx2/BuildVersion.h"
#include "pcsx2/Config.h"
#include "pcsx2/GameList.h"
#include "pcsx2/Host.h"
#include "pcsx2/VMManager.h"

#include "common/FileSystem.h"
#include "common/Path.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QStandardPaths>
#include <QtCore/QSysInfo>
#include <QtCore/QUrl>
#include <QtCore/QUrlQuery>
#include <QtGui/QClipboard>
#include <QtGui/QDesktopServices>
#include <QtGui/QGuiApplication>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QDialog>
#include <QtWidgets/QDialogButtonBox>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QMessageBox>
#include <QtWidgets/QPlainTextEdit>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

#include <ctime>

namespace
{
	QString tr(const char* text) { return QCoreApplication::translate("ProblemReport", text); }

	constexpr const char* ISSUES_URL = "https://github.com/ARNA-Tech20/ArnaSX/issues/new";

	QString LogTail(int max_lines)
	{
		const std::string path = Path::Combine(EmuFolders::Logs, "emulog.txt");
		QFile f(QString::fromStdString(path));
		if (!f.open(QIODevice::ReadOnly))
			return tr("(no log file at %1)").arg(QString::fromStdString(path));
		const qint64 keep = 256 * 1024;
		if (f.size() > keep)
			f.seek(f.size() - keep);
		const QStringList lines = QString::fromUtf8(f.readAll()).split(QLatin1Char('\n'));
		return lines.mid(std::max<qsizetype>(0, lines.size() - max_lines)).join(QLatin1Char('\n'));
	}

	/// The game the report is about: the one running, else the one played last.
	void CurrentGame(QString* title, QString* serial)
	{
		if (VMManager::HasValidVM())
		{
			*title = QString::fromStdString(VMManager::GetTitle(true));
			*serial = QString::fromStdString(VMManager::GetDiscSerial());
			return;
		}
		auto lock = GameList::GetLock();
		std::time_t newest = 0;
		for (u32 i = 0; i < GameList::GetEntryCount(); i++)
		{
			const GameList::Entry* e = GameList::GetEntryByIndex(i);
			if (e && e->last_played_time > newest)
			{
				newest = e->last_played_time;
				*title = QString::fromStdString(e->GetTitle());
				*serial = QString::fromStdString(e->serial);
			}
		}
	}
} // namespace

void ProblemReport::Show(QWidget* parent, const QString& game_title, const QString& game_serial)
{
	QString title = game_title, serial = game_serial;
	if (title.isEmpty())
		CurrentGame(&title, &serial);

	QDialog dlg(parent);
	dlg.setWindowTitle(tr("Report a Problem"));
	dlg.resize(560, 420);
	QVBoxLayout* root = new QVBoxLayout(&dlg);
	QLabel* intro = new QLabel(tr("Tell us what went wrong. ArnaSX adds your version, PC, graphics settings and the end of "
								  "its log, saves it all as a file, and opens a GitHub issue for you to attach it to."),
		&dlg);
	intro->setWordWrap(true);
	root->addWidget(intro);

	QFormLayout* form = new QFormLayout();
	QLineEdit* game = new QLineEdit(serial.isEmpty() ? title : QStringLiteral("%1 (%2)").arg(title, serial), &dlg);
	game->setPlaceholderText(tr("Game title (and serial)"));
	QComboBox* kind = new QComboBox(&dlg);
	kind->addItems({tr("Crash or freeze"), tr("Graphics look wrong"), tr("Slow / stuttering"), tr("Sound problem"),
		tr("Controller problem"), tr("Save or memory card problem"), tr("Something else")});
	QPlainTextEdit* what = new QPlainTextEdit(&dlg);
	what->setPlaceholderText(tr("What happened, and what were you doing just before?"));
	form->addRow(tr("Game"), game);
	form->addRow(tr("Problem"), kind);
	form->addRow(tr("Details"), what);
	root->addLayout(form, 1);

	QDialogButtonBox* buttons = new QDialogButtonBox(&dlg);
	QPushButton* send = buttons->addButton(tr("Create Report"), QDialogButtonBox::AcceptRole);
	buttons->addButton(QDialogButtonBox::Cancel);
	root->addWidget(buttons);
	QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
	QObject::connect(send, &QPushButton::clicked, &dlg, &QDialog::accept);
	if (dlg.exec() != QDialog::Accepted)
		return;

	const int build = ArnaUpdater::CurrentBuildNumber();
	const QString version = build > 0 ? QStringLiteral("v1.0.%1").arg(build) : QStringLiteral("local build (%1)").arg(QLatin1String(BuildVersion::GitRev));
#if _M_SSE >= 0x501
	const QString cpu_build = QStringLiteral("AVX2");
#else
	const QString cpu_build = QStringLiteral("SSE4");
#endif
	const QString renderer = QString::fromUtf8(Pcsx2Config::GSOptions::GetRendererName(EmuConfig.GS.Renderer));
	const QString facts = QStringLiteral(
		"| | |\n|---|---|\n| Game | %1 |\n| Problem | %2 |\n| ArnaSX | %3 (%4) |\n| PC | %5, %6 |\n| Renderer | %7, %8x resolution |\n")
							  .arg(game->text().isEmpty() ? QStringLiteral("-") : game->text(), kind->currentText(), version, cpu_build,
								  QSysInfo::prettyProductName(), QSysInfo::currentCpuArchitecture(), renderer)
							  .arg(EmuConfig.GS.UpscaleMultiplier);

	const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmm"));
	QString dir = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
	if (dir.isEmpty() || !QDir(dir).exists())
		dir = QString::fromStdString(EmuFolders::Logs);
	const QString file_path = QDir(dir).filePath(QStringLiteral("ArnaSX-report-%1.txt").arg(stamp));
	QFile out(file_path);
	if (out.open(QIODevice::WriteOnly | QIODevice::Truncate))
	{
		out.write(QStringLiteral("ArnaSX problem report %1\n\n%2\nWhat happened:\n%3\n\n---- end of emulog.txt ----\n%4\n")
					  .arg(stamp, facts, what->toPlainText(), LogTail(400))
					  .toUtf8());
		// PS4/PS5 games run in their own emulators; their last run's output names the exact error.
		out.write(QStringLiteral("\nCPU: %1\n").arg(PS4Tuning::HostCpuIsAmd() ? QStringLiteral("AMD (has SSE4a)") : QStringLiteral("not AMD (no SSE4a)")).toUtf8());
		{
			QFile unpack(QDir(NextGenGames::WorkingDirectory(NextGenGames::Platform::PS4)).filePath(QStringLiteral("arnasx2-unpack.log")));
			if (unpack.open(QIODevice::ReadOnly))
				out.write(QStringLiteral("\n---- last .pkg unpack ----\n%1\n").arg(QString::fromUtf8(unpack.read(16384))).toUtf8());
		}
		for (const NextGenGames::Platform platform :
			{NextGenGames::Platform::PS4, NextGenGames::Platform::PS5, NextGenGames::Platform::PS3, NextGenGames::Platform::PSP})
		{
			const QString tail = PS4Tuning::RunLogTail(platform, 300);
			if (!tail.isEmpty())
				out.write(QStringLiteral("\n---- last %1 run ----\n%2\n").arg(NextGenGames::EngineName(platform), tail).toUtf8());
			// The reasons are listed when they first come up, which can be long before the end of the log.
			const PS4Tuning::SkippedWork skipped = PS4Tuning::RunSkippedWork(platform, {});
			if (!skipped.IsEmpty())
			{
				out.write(QStringLiteral("\n---- left out by the %1 ----\n%2\n")
							  .arg(NextGenGames::EngineName(platform), skipped.lines.join(QLatin1Char('\n')))
							  .toUtf8());
			}
		}
		out.close();
	}

	const QString body = QStringLiteral("**What happened**\n%1\n\n%2\n**Report file**\nPlease drag **%3** (saved on your %4) into this box before submitting.\n")
							 .arg(what->toPlainText().isEmpty() ? tr("(not written)") : what->toPlainText(), facts,
								 QFileInfo(file_path).fileName(), dir == QStandardPaths::writableLocation(QStandardPaths::DesktopLocation) ? tr("Desktop") : QDir::toNativeSeparators(dir));
	QUrl url(QString::fromLatin1(ISSUES_URL));
	QUrlQuery q;
	q.addQueryItem(QStringLiteral("title"),
		QStringLiteral("[%1] %2").arg(game->text().isEmpty() ? tr("General") : game->text(), kind->currentText()));
	q.addQueryItem(QStringLiteral("body"), body.left(6000));
	url.setQuery(q);
	QGuiApplication::clipboard()->setText(body);
	QDesktopServices::openUrl(url);
	QMessageBox::information(parent, tr("Report a Problem"),
		tr("The report was saved as:\n%1\n\nA GitHub issue is opening in your browser. Attach that file and press "
		   "Submit. (You need a free GitHub account; the text is also on your clipboard.)")
			.arg(QDir::toNativeSeparators(file_path)));
}
