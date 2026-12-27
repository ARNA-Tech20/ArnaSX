// SPDX-FileCopyrightText: 2026 ArnaSX2 (Ricky Azwan / ARNA-Tech20)
// SPDX-License-Identifier: GPL-3.0+

#include "NextGenWindow.h"
#include "NextGenGames.h"
#include "PS4Tuning.h"

#include "Tools/ProblemReport.h"

#include "QtHost.h"
#include "QtUtils.h"

#include "pcsx2/Config.h"
#include "pcsx2/GameList.h"
#include "pcsx2/Host.h"
#include "pcsx2/VMManager.h"

#include "MainWindow.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QElapsedTimer>
#include <QtCore/QPointer>
#include <QtCore/QProcess>
#include <QtCore/QRegularExpression>
#include <QtCore/QStorageInfo>
#include <QtCore/QProcessEnvironment>
#include <QtCore/QTimer>
#include <QtCore/QUrl>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtWidgets/QApplication>
#include <QtWidgets/QButtonGroup>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QDialog>
#include <QtWidgets/QDialogButtonBox>
#include <QtWidgets/QFileDialog>
#include <QtWidgets/QRadioButton>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QListWidget>
#include <QtWidgets/QMenu>
#include <QtWidgets/QMessageBox>
#include <QtWidgets/QProgressDialog>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <cstring>
#include <ctime>
#include <mutex>

#ifdef _WIN32
#include "common/RedtapeWindows.h"
#else
#include <csignal>
#endif

using namespace NextGenGames;

namespace
{
	QString tr(const char* text) { return QCoreApplication::translate("NextGenWindow", text); }

	bool PidRunning(qint64 pid)
	{
#ifdef _WIN32
		HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(pid));
		if (!h)
			return false;
		const bool running = WaitForSingleObject(h, 0) == WAIT_TIMEOUT;
		CloseHandle(h);
		return running;
#else
		return ::kill(static_cast<pid_t>(pid), 0) == 0;
#endif
	}

	/// The big area above the row: the game's own background art, title and buttons.
	class Spotlight final : public QWidget
	{
	public:
		explicit Spotlight(QWidget* parent) : QWidget(parent) { setMinimumHeight(260); }
		void setGame(const Game* g)
		{
			m_backdrop = g && !g->backdrop.isEmpty() ? QPixmap(g->backdrop) : QPixmap();
			m_icon = g && !g->icon.isEmpty() ? QPixmap(g->icon) : QPixmap();
			update();
		}

	protected:
		void paintEvent(QPaintEvent*) override
		{
			QPainter p(this);
			p.setRenderHint(QPainter::SmoothPixmapTransform);
			p.fillRect(rect(), QColor(7, 8, 15));
			const QPixmap& art = !m_backdrop.isNull() ? m_backdrop : m_icon;
			if (!art.isNull())
			{
				const QPixmap scaled = art.scaled(size(), Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
				p.setOpacity(m_backdrop.isNull() ? 0.25 : 0.6);
				p.drawPixmap((width() - scaled.width()) / 2, (height() - scaled.height()) / 2, scaled);
				p.setOpacity(1.0);
			}
			QLinearGradient side(0, 0, width(), 0);
			side.setColorAt(0.0, QColor(7, 8, 15, 235));
			side.setColorAt(0.6, QColor(7, 8, 15, 120));
			side.setColorAt(1.0, QColor(7, 8, 15, 40));
			p.fillRect(rect(), side);
			QLinearGradient bottom(0, 0, 0, height());
			bottom.setColorAt(0.55, QColor(7, 8, 15, 0));
			bottom.setColorAt(1.0, QColor(7, 8, 15, 255));
			p.fillRect(rect(), bottom);
		}

	private:
		QPixmap m_backdrop, m_icon;
	};

	void ShowEngineSettings(QWidget* parent, Platform platform);

	/// Per-game tuning for a PS4 game: performance profile and community patches.
	void ShowGameSettingsFor(QWidget* parent, const Game& g)
	{
		if (g.platform == Platform::PS3 || g.platform == Platform::PSP)
		{
			ShowEngineSettings(parent, g.platform);
			return;
		}
		const bool ps4 = g.platform == Platform::PS4;
		if (ps4 && !PS4Tuning::PatchesDownloaded())
		{
			QString summary;
			QApplication::setOverrideCursor(Qt::WaitCursor);
			PS4Tuning::UpdatePatches(&summary);
			QApplication::restoreOverrideCursor();
		}
		QDialog dlg(parent);
		dlg.setWindowTitle(tr("%1 — Game Settings").arg(g.title));
		dlg.resize(640, ps4 ? 700 : 520);
		QVBoxLayout* root = new QVBoxLayout(&dlg);

		QLabel* perf = new QLabel(tr("<b>Performance</b>"), &dlg);
		root->addWidget(perf);
		QButtonGroup* group = new QButtonGroup(&dlg);
		const PS4Tuning::Profile current = PS4Tuning::GetProfile(g.title_id);
		const struct
		{
			PS4Tuning::Profile p;
			const char* text;
		} profiles[] = {
			{PS4Tuning::Profile::Speed, "Speed: fastest. Try this first on a weaker PC."},
			{PS4Tuning::Profile::Balanced, "Balanced: the emulator's normal settings (recommended)."},
			{PS4Tuning::Profile::Accurate, "Fix Glitches: use when effects are missing or the picture flickers. Slower."},
		};
		for (const auto& pr : profiles)
		{
			QRadioButton* rb = new QRadioButton(tr(pr.text), &dlg);
			rb->setChecked(pr.p == current);
			group->addButton(rb, static_cast<int>(pr.p));
			root->addWidget(rb);
		}

		// Compatibility switches: what helps when a game crashes or looks wrong.
		const std::vector<PS4Tuning::Option> options = PS4Tuning::Options(!ps4);
		std::vector<QCheckBox*> option_boxes;
		if (!options.empty())
		{
			root->addSpacing(10);
			root->addWidget(new QLabel(tr("<b>Compatibility</b> — try these when the game crashes or looks wrong"), &dlg));
			for (const PS4Tuning::Option& o : options)
			{
				QCheckBox* cb = new QCheckBox(tr(o.label) + (o.default_on ? tr("  (recommended on this PC)") : QString()), &dlg);
				cb->setToolTip(tr(o.tip));
				cb->setChecked(PS4Tuning::GetOption(g.title_id, !ps4, o.key));
				root->addWidget(cb);
				option_boxes.push_back(cb);
			}
		}

		root->addSpacing(10);
		const std::vector<PS4Tuning::Patch> patches = ps4 ? PS4Tuning::PatchesFor(g.title_id, g.app_version) : std::vector<PS4Tuning::Patch>();
		QLabel* ph = new QLabel(tr("<b>Game patches</b> — your game version: %1").arg(g.app_version.isEmpty() ? tr("unknown") : g.app_version), &dlg);
		ph->setVisible(ps4);
		root->addWidget(ph);
		QLabel* hint = new QLabel(!ps4 ? tr("Game patches are only available for PS4 games.") : patches.empty() ?
									  tr("No community patches exist for this game yet.") :
									  tr("Ticked by ArnaSX: frame-rate, skip-intro and performance patches made for your game version. "
										 "Patches for another version usually do nothing or can crash the game."),
			&dlg);
		hint->setWordWrap(true);
		hint->setStyleSheet(QStringLiteral("color: palette(mid);"));
		root->addWidget(hint);

		QScrollArea* scroll = new QScrollArea(&dlg);
		scroll->setWidgetResizable(true);
		QWidget* list = new QWidget(scroll);
		QVBoxLayout* ll = new QVBoxLayout(list);
		std::vector<std::pair<QCheckBox*, QString>> boxes;
		const QStringList on = PS4Tuning::EnabledPatches(g.title_id, g.app_version);
		for (const PS4Tuning::Patch& p : patches)
		{
			QString label = p.name;
			if (p.version_free)
				label += tr("  (any version)");
			else if (!p.app_version.isEmpty() && p.app_version != g.app_version)
				label += tr("  (for v%1)").arg(p.app_version);
			if (p.recommended)
				label += tr("  ★");
			QCheckBox* cb = new QCheckBox(label, list);
			cb->setChecked(on.contains(p.key));
			QString tip = p.note;
			if (!p.author.isEmpty())
				tip += (tip.isEmpty() ? QString() : QStringLiteral("\n")) + tr("By %1 · %2").arg(p.author, p.source);
			cb->setToolTip(tip);
			ll->addWidget(cb);
			boxes.emplace_back(cb, p.key);
		}
		ll->addStretch(1);
		scroll->setWidget(list);
		root->addWidget(scroll, 1);
		scroll->setVisible(ps4);
		if (!ps4)
			root->addStretch(1);

		QDialogButtonBox* bb = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel | QDialogButtonBox::RestoreDefaults, &dlg);
		root->addWidget(bb);
		QObject::connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
		QObject::connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
		QObject::connect(bb->button(QDialogButtonBox::RestoreDefaults), &QPushButton::clicked, &dlg, [&]() {
			group->button(static_cast<int>(PS4Tuning::Profile::Balanced))->setChecked(true);
			for (size_t i = 0; i < boxes.size(); i++)
				boxes[i].first->setChecked(patches[i].recommended);
			for (size_t i = 0; i < option_boxes.size(); i++)
				option_boxes[i]->setChecked(options[i].default_on);
		});
		if (dlg.exec() != QDialog::Accepted)
			return;
		PS4Tuning::SetProfile(g.title_id, static_cast<PS4Tuning::Profile>(group->checkedId()));
		for (size_t i = 0; i < option_boxes.size(); i++)
			PS4Tuning::SetOption(g.title_id, options[i].key, option_boxes[i]->isChecked());
		QStringList keys;
		for (const auto& [cb, key] : boxes)
		{
			if (cb->isChecked())
				keys << key;
		}
		if (ps4)
			PS4Tuning::SetEnabledPatches(g.title_id, keys);
	}

	/// The one game that may run in a bundled engine at a time, shared by the main library and the
	/// PS Hub window.
	struct Running
	{
		qint64 pid = 0;
		QString title_id, title, dir;
		Platform platform = Platform::PS4;
		QElapsedTimer time;
		QDateTime started;
		QTimer* poll = nullptr;
	};
	Running s_running;
	std::mutex s_packages_lock;
	QStringList s_packages; // .pkg files seen in the game folders at the last library refresh
	bool s_ps5_warned = false;

	/// shadPS4/KytyPS5 must not inherit the library paths of ArnaSX2's AppImage (its Qt would load ours).
	QProcessEnvironment CleanEnvironment()
	{
		QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
#ifndef _WIN32
		if (env.contains(QStringLiteral("APPIMAGE")))
		{
			for (const char* var : {"LD_LIBRARY_PATH", "LD_PRELOAD", "QT_PLUGIN_PATH", "QT_QPA_PLATFORM_PLUGIN_PATH", "APPDIR", "APPIMAGE",
					 "ARGV0", "OWD", "PYTHONHOME", "PYTHONPATH", "GSETTINGS_SCHEMA_DIR", "XDG_DATA_DIRS"})
				env.remove(QString::fromLatin1(var));
		}
#endif
		return env;
	}

	/// The player pressed Ctrl+F9 during the game: point at the file, which is what a report about a
	/// broken picture needs.
	void OfferFrameCapture()
	{
		const QString file = PS4Tuning::NewestFrameCapture(s_running.platform, s_running.started);
		if (file.isEmpty())
			return;
		QMessageBox box(g_main_window);
		box.setIcon(QMessageBox::Information);
		box.setWindowTitle(tr("Frame capture"));
		box.setText(tr("A frame capture of %1 was saved.").arg(s_running.title));
		box.setInformativeText(tr("It lists what the graphics card did in three frames, with small pictures of each step, so a broken "
								  "picture can be traced to its cause. It holds no game files. Send this file with your report:\n\n%1")
				.arg(QDir::toNativeSeparators(file)));
		QPushButton* show = box.addButton(tr("Show File"), QMessageBox::AcceptRole);
		box.addButton(QMessageBox::Close);
		box.exec();
		if (box.clickedButton() == show)
			QtUtils::ShowInFileExplorer(g_main_window, QFileInfo(file));
	}

	/// The engine left out something the game wanted drawn: say so once, since the only other sign is
	/// a picture with parts missing.
	void ExplainSkippedWork(const PS4Tuning::SkippedWork& skipped)
	{
		QMessageBox box(g_main_window);
		box.setIcon(QMessageBox::Information);
		box.setWindowTitle(tr("Parts of the picture were left out"));
		box.setText(tr("%1 asked for something the %2 cannot do yet, so it was left out: %3.")
				.arg(s_running.title, NextGenGames::EngineName(s_running.platform), skipped.Summary()));
		box.setInformativeText(tr("The game went on, but black tiles, missing objects or missing effects can come from this. It is not "
								  "a fault in your PC. Sending a report helps to get it added; when you see the problem, press Ctrl+F9 "
								  "in the game first and attach the file that makes.\n\n"
								  "This message comes back for this game only when something new is left out."));
		box.setDetailedText(skipped.lines.join(QLatin1Char('\n')));
		QPushButton* report = box.addButton(tr("Report a Problem"), QMessageBox::ActionRole);
		QPushButton* log = box.addButton(tr("Open Log"), QMessageBox::ActionRole);
		QPushButton* close = box.addButton(QMessageBox::Close);
		box.setDefaultButton(close);
		box.setEscapeButton(close);
		const Platform platform = s_running.platform;
		const QString title = s_running.title, title_id = s_running.title_id;
		box.exec();
		if (box.clickedButton() == report)
			ProblemReport::Show(g_main_window, title, title_id);
		else if (box.clickedButton() == log)
			QtUtils::OpenURL(g_main_window, QUrl::fromLocalFile(PS4Tuning::RunLogPath(platform)));
	}

	void PollRunning()
	{
		if (s_running.pid <= 0 || PidRunning(s_running.pid))
			return;
		const qint64 secs = s_running.time.elapsed() / 1000;
		// Play time and the daily log for Play Statistics, under the game's title ID.
		if (secs > 5 && !s_running.title_id.isEmpty())
			GameList::AddPlayedTimeForSerial(s_running.title_id.toStdString(), std::time(nullptr), static_cast<std::time_t>(secs));
		s_running.pid = 0;
		if (s_running.poll)
			s_running.poll->stop();
		if (g_main_window)
			g_main_window->refreshGameList(false, false); // shows the new play time in the main library

		// When the emulator's own output shows it stopped on an error, say what it was in plain words
		// and offer the next step, instead of the game just vanishing.
		const PS4Tuning::Diagnosis why = PS4Tuning::DiagnoseRun(s_running.platform, PS4Tuning::RunLogTail(s_running.platform, 400));
		const PS4Tuning::SkippedWork skipped = PS4Tuning::RunSkippedWork(s_running.platform, s_running.started);
		const bool explain_skipped = PS4Tuning::IsNewSkippedWork(s_running.title_id, skipped);
		if (!why.crashed)
		{
			OfferFrameCapture();
			if (explain_skipped)
				ExplainSkippedWork(skipped);
			return;
		}
		// When one of the game's compatibility switches addresses this error and it is off, turn it on,
		// so trying again is the only thing left to do.
		// When the first switch is already on and the crash is the same, the next one up is tried.
		// (PS4 and PS5 only: the PS3 and PSP engines keep their settings themselves.)
		QString advice = why.advice;
		const bool ps5 = s_running.platform == Platform::PS5;
		const bool has_switches = s_running.platform == Platform::PS4 || ps5;
		const char* const fix = has_switches ? PS4Tuning::NextFix(s_running.title_id, ps5, why.fix_option) : nullptr;
		if (fix && !PS4Tuning::GetOption(s_running.title_id, ps5, fix))
		{
			PS4Tuning::SetOption(s_running.title_id, fix, true);
			for (const PS4Tuning::Option& o : PS4Tuning::Options(ps5))
			{
				if (std::strcmp(o.key, fix) == 0)
					advice = tr("ArnaSX has switched on \"%1\" for this game. Start it again.\n\n").arg(tr(o.label)) + advice;
			}
		}
		QMessageBox box(g_main_window);
		box.setIcon(QMessageBox::Warning);
		box.setWindowTitle(tr("%1 stopped").arg(s_running.title));
		box.setText(why.headline);
		box.setInformativeText(advice);
		box.setDetailedText(skipped.IsEmpty() ? why.detail :
												why.detail + tr("\n\nLeft out earlier because the engine cannot do it yet:\n") +
													skipped.lines.join(QLatin1Char('\n')));
		QPushButton* settings = box.addButton(tr("Game Settings"), QMessageBox::ActionRole);
		QPushButton* firmware = (s_running.platform == Platform::PS3 && why.headline.contains(QLatin1String("system software"))) ?
									box.addButton(tr("Install PS3 System Software"), QMessageBox::AcceptRole) :
									nullptr;
		QPushButton* report = box.addButton(tr("Report a Problem"), QMessageBox::ActionRole);
		box.addButton(QMessageBox::Close);
		box.exec();
		const QString dir = s_running.dir;
		OfferFrameCapture();
		if (firmware && box.clickedButton() == firmware)
			NextGenWindow::InstallPS3Firmware(g_main_window);
		else if (box.clickedButton() == settings)
			NextGenWindow::ShowGameSettings(g_main_window, dir);
		else if (box.clickedButton() == report)
			ProblemReport::Show(g_main_window, s_running.title, s_running.title_id);
	}

	class NextGenLibrary final : public QWidget
	{
	public:
		explicit NextGenLibrary(QWidget* parent) : QWidget(nullptr)
		{
			Q_UNUSED(parent);
			// Kept when closed (hidden), so a game started from it still gets its play time recorded.
			setWindowTitle(tr("PS Hub — ArnaSX"));
			setWindowIcon(QtHost::GetAppIcon());
			resize(1180, 760);
			setStyleSheet(QStringLiteral(
				"QWidget#ngRoot { background: #07080F; color: white; }"
				"QLabel { color: white; background: transparent; }"
				"QListWidget { background: transparent; border: none; color: white; }"
				"QListWidget::item { border-radius: 14px; padding: 6px; }"
				"QListWidget::item:selected { background: rgba(79,139,255,0.35); border: 2px solid #7FB2FF; }"
				"QPushButton#ngPrimary { background: #4F8BFF; color: white; border: none; border-radius: 24px; padding: 12px 30px; font-size: 16px; font-weight: 700; }"
				"QPushButton#ngSecondary, QToolButton#ngSecondary { background: rgba(255,255,255,0.12); color: white; border: 1px solid rgba(255,255,255,0.18); border-radius: 22px; padding: 10px 20px; }"));
			setObjectName(QStringLiteral("ngRoot"));

			QVBoxLayout* root = new QVBoxLayout(this);
			root->setContentsMargins(0, 0, 0, 0);
			root->setSpacing(0);

			m_spot = new Spotlight(this);
			QVBoxLayout* spot = new QVBoxLayout(m_spot);
			spot->setContentsMargins(44, 28, 44, 20);
			QHBoxLayout* top = new QHBoxLayout();
			QLabel* heading = new QLabel(tr("PS3 · PS4 · PS5 · PSP"), m_spot);
			heading->setStyleSheet(QStringLiteral("font-size: 15px; font-weight: 700; color: rgba(255,255,255,0.7);"));
			top->addWidget(heading);
			top->addStretch(1);
			QToolButton* folders = new QToolButton(m_spot);
			folders->setObjectName(QStringLiteral("ngSecondary"));
			folders->setText(tr("Game Folders"));
			folders->setPopupMode(QToolButton::InstantPopup);
			m_folder_menu = new QMenu(folders);
			folders->setMenu(m_folder_menu);
			top->addWidget(folders);
			spot->addLayout(top);
			spot->addStretch(1);
			m_chip = new QLabel(m_spot);
			spot->addWidget(m_chip, 0, Qt::AlignLeft);
			m_title = new QLabel(m_spot);
			m_title->setWordWrap(true);
			m_title->setStyleSheet(QStringLiteral("font-size: 42px; font-weight: 900;"));
			spot->addWidget(m_title);
			m_meta = new QLabel(m_spot);
			m_meta->setStyleSheet(QStringLiteral("font-size: 15px; color: #B8C0E0;"));
			spot->addWidget(m_meta);
			QHBoxLayout* buttons = new QHBoxLayout();
			buttons->setSpacing(12);
			m_play = new QPushButton(tr("▶  Play"), m_spot);
			m_play->setObjectName(QStringLiteral("ngPrimary"));
			m_open = new QPushButton(tr("Open Folder"), m_spot);
			m_open->setObjectName(QStringLiteral("ngSecondary"));
			m_tune = new QPushButton(tr("Game Settings"), m_spot);
			m_tune->setObjectName(QStringLiteral("ngSecondary"));
			buttons->addWidget(m_play);
			buttons->addWidget(m_tune);
			buttons->addWidget(m_open);
			buttons->addStretch(1);
			spot->addSpacing(14);
			spot->addLayout(buttons);
			root->addWidget(m_spot, 1);

			m_row_label = new QLabel(this);
			m_row_label->setStyleSheet(QStringLiteral("font-size: 14px; font-weight: 600; color: rgba(255,255,255,0.75); padding: 0 0 4px 44px;"));
			root->addWidget(m_row_label);
			m_row = new QListWidget(this);
			m_row->setViewMode(QListView::IconMode);
			m_row->setFlow(QListView::LeftToRight);
			m_row->setWrapping(false);
			m_row->setMovement(QListView::Static);
			m_row->setIconSize(QSize(170, 170));
			m_row->setGridSize(QSize(200, 236));
			m_row->setFixedHeight(256);
			m_row->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
			m_row->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
			m_row->setStyleSheet(QStringLiteral("QListWidget { padding-left: 36px; padding-right: 36px; }"));
			m_row->setWordWrap(true);
			root->addWidget(m_row);

			connect(m_row, &QListWidget::currentRowChanged, this, [this](int) { showSelected(); });
			connect(m_row, &QListWidget::itemActivated, this, [this](QListWidgetItem*) { play(); });
			connect(m_play, &QPushButton::clicked, this, [this]() { play(); });
			connect(m_open, &QPushButton::clicked, this, [this]() {
				// A game that is one file: open the folder it is in, not the file itself.
				if (const Game* g = selected())
					QtUtils::OpenURL(this, QUrl::fromLocalFile(g->is_file ? QFileInfo(g->dir).absolutePath() : g->dir));
			});
			connect(m_tune, &QPushButton::clicked, this, [this]() {
				if (const Game* g = selected())
				{
					ShowGameSettingsFor(this, *g);
					showSelected();
				}
			});
			connect(m_folder_menu, &QMenu::aboutToShow, this, [this]() { buildFolderMenu(); });

			rescan();
		}

	private:
		const Game* selected() const
		{
			const int row = m_row->currentRow();
			return row >= 0 && row < static_cast<int>(m_games.size()) ? &m_games[static_cast<size_t>(row)] : nullptr;
		}

		void rescan()
		{
			m_games = Scan(Folders());
			m_row->clear();
			for (const Game& g : m_games)
			{
				QListWidgetItem* item = new QListWidgetItem(g.title, m_row);
				QPixmap icon = g.icon.isEmpty() ? QPixmap() : QPixmap(g.icon);
				if (icon.isNull())
				{
					icon = QPixmap(170, 170);
					icon.fill(QColor(30, 34, 56));
				}
				item->setIcon(QIcon(icon));
				item->setToolTip(QStringLiteral("%1 — %2").arg(g.title, g.title_id));
			}
			const auto count = [this](Platform p) {
				return static_cast<int>(std::count_if(m_games.begin(), m_games.end(), [p](const Game& g) { return g.platform == p; }));
			};
			m_row_label->setText(tr("PS3: %1   ·   PS4: %2   ·   PS5: %3   ·   PSP: %4")
									 .arg(count(Platform::PS3))
									 .arg(count(Platform::PS4))
									 .arg(count(Platform::PS5))
									 .arg(count(Platform::PSP)));
			if (!m_games.empty())
				m_row->setCurrentRow(0);
			showSelected();
		}

		void showSelected()
		{
			const Game* g = selected();
			m_spot->setGame(g);
			m_play->setVisible(g != nullptr);
			m_open->setVisible(g != nullptr);
			m_chip->setVisible(g != nullptr);
			m_tune->setVisible(g != nullptr);
			if (!g)
			{
				m_title->setText(Folders().isEmpty() ? tr("Add your PS3, PS4, PS5 and PSP games") : tr("No PS3, PS4, PS5 or PSP games found"));
				m_meta->setText(tr("Use Game Folders to pick the folder with your games. A PS4 or PS5 game is a folder with eboot.bin and "
								   "sce_sys inside; a PS3 game is a folder with PS3_GAME inside or a disc image; a PSP game is an .iso, "
								   ".cso or .pbp file. Use games from your own discs and consoles."));
				return;
			}
			const bool ps5 = g->platform == Platform::PS5;
			m_chip->setText(ps5 ? tr("PS5 · EXPERIMENTAL") : ConsoleName(g->platform));
			const char* chip_colour = "#4F8BFF";
			if (ps5)
				chip_colour = "#E07A1F";
			else if (g->platform == Platform::PS3)
				chip_colour = "#8A5CF6";
			else if (g->platform == Platform::PSP)
				chip_colour = "#1FA37A";
			m_chip->setStyleSheet(QStringLiteral("background: %1; border-radius: 8px; padding: 4px 10px; font-weight: 700;").arg(QLatin1String(chip_colour)));
			m_title->setText(g->title);
			m_play->setText(s_running.pid > 0 && s_running.title_id == g->title_id ? tr("Running…") : tr("▶  Play"));
			QString meta = QStringLiteral("%1   ·   %2").arg(g->title_id, ps5 ? tr("Runs in ArnaSX's PS5 engine (KytyPS5; early: many games do not work yet)") :
																				 tr("Runs in ArnaSX's %1").arg(EngineName(g->platform)));
			if (g->platform == Platform::PS3)
			{
				if (!PS3FirmwareInstalled())
					meta += tr("\n⚠ PS3 system software not installed yet: no PS3 game starts without it (Game Folders > Install PS3 System Software).");
			}
			else if (g->platform == Platform::PSP)
			{
				// Nothing to add: the PSP engine needs no system files.
			}
			else if (ps5)
				meta += QStringLiteral("   ·   %1").arg(PS4Tuning::ProfileName(PS4Tuning::GetProfile(g->title_id)));
			else
			{
				const QStringList on = PS4Tuning::EnabledPatches(g->title_id, g->app_version);
				meta += QStringLiteral("   ·   %1").arg(PS4Tuning::ProfileName(PS4Tuning::GetProfile(g->title_id)));
				if (!on.isEmpty())
					meta += tr("   ·   %n patch(es) on", nullptr, static_cast<int>(on.size()));
				if (!PS4Tuning::HasSystemFiles())
					meta += tr("\n⚠ PS4 system files not imported yet: many games need them (Game Folders > Import PS4 System Files).");
			}
			if (ps5 || g->platform == Platform::PS4)
				meta += tr("\nBroken picture? Press Ctrl+F9 in the game once: ArnaSX saves a frame capture to send with a report.");
			m_meta->setText(meta);
		}

		void buildFolderMenu()
		{
			m_folder_menu->clear();
			m_folder_menu->addAction(tr("Add Folder..."), this, [this]() {
				const QString dir = QFileDialog::getExistingDirectory(this, tr("Folder with PS3, PS4, PS5 or PSP games"));
				if (dir.isEmpty())
					return;
				QStringList f = Folders();
				if (!f.contains(dir))
					f << QDir::toNativeSeparators(dir);
				SetFolders(f);
				rescan();
				if (g_main_window)
					g_main_window->refreshGameList(false, false);
			});
			m_folder_menu->addAction(tr("Scan Again"), this, [this]() { rescan(); });
			const QStringList f = Folders();
			if (!f.isEmpty())
			{
				m_folder_menu->addSeparator();
				QMenu* remove = m_folder_menu->addMenu(tr("Remove Folder"));
				for (const QString& dir : f)
				{
					remove->addAction(dir, this, [this, dir]() {
						QStringList now = Folders();
						now.removeAll(dir);
						SetFolders(now);
						rescan();
						if (g_main_window)
							g_main_window->refreshGameList(false, false);
					});
				}
			}
			m_folder_menu->addSeparator();
			m_folder_menu->addAction(tr("Import PS4 System Files..."), this, [this]() {
				const QString dir = QFileDialog::getExistingDirectory(this, tr("Folder with the system files dumped from your PS4"));
				if (dir.isEmpty())
					return;
				QString summary;
				PS4Tuning::ImportSystemFiles(dir, &summary);
				QMessageBox::information(this, windowTitle(), summary);
				showSelected();
			});
			m_folder_menu->addAction(tr("Update PS4 Game Patches"), this, [this]() {
				QString summary;
				QApplication::setOverrideCursor(Qt::WaitCursor);
				PS4Tuning::UpdatePatches(&summary);
				QApplication::restoreOverrideCursor();
				QMessageBox::information(this, windowTitle(), summary);
				showSelected();
			});
			QAction* fs = m_folder_menu->addAction(tr("PS4 Games Start in Full Screen"));
			fs->setCheckable(true);
			fs->setChecked(PS4Tuning::FullScreen());
			connect(fs, &QAction::toggled, this, [](bool on) { PS4Tuning::SetFullScreen(on); });
			m_folder_menu->addAction(tr("Open PS4 Emulator Folder"), this, [this]() {
				QtUtils::OpenURL(this, QUrl::fromLocalFile(WorkingDirectory(Platform::PS4)));
			});
			m_folder_menu->addSeparator();
			m_folder_menu->addAction(tr("Install PS3 System Software..."), this, [this]() {
				NextGenWindow::InstallPS3Firmware(this);
				showSelected();
			});
			m_folder_menu->addAction(tr("Open PS3 Engine (settings, controllers)"), this, [this]() { NextGenWindow::OpenPS3Engine(this); });
			m_folder_menu->addAction(tr("Open PSP Engine (settings, controllers)"), this, [this]() { NextGenWindow::OpenPSPEngine(this); });
		}

		void play()
		{
			if (const Game* g = selected())
				NextGenWindow::Play(this, g->dir);
		}

		std::vector<Game> m_games;
		Spotlight* m_spot = nullptr;
		QLabel* m_chip = nullptr;
		QLabel* m_title = nullptr;
		QLabel* m_meta = nullptr;
		QLabel* m_row_label = nullptr;
		QPushButton* m_play = nullptr;
		QPushButton* m_open = nullptr;
		QPushButton* m_tune = nullptr;
		QMenu* m_folder_menu = nullptr;
		QListWidget* m_row = nullptr;
	};

	QPointer<NextGenLibrary> s_window;
} // namespace

bool NextGenWindow::IsGameFolder(const QString& path)
{
	return ReadGame(path).has_value();
}

void NextGenWindow::Play(QWidget* parent, const QString& game_dir)
{
	const QString caption = QStringLiteral("ArnaSX");
	const std::optional<Game> found = ReadGame(game_dir);
	if (!found)
	{
		QMessageBox::critical(parent, caption,
			QFileInfo(game_dir).isFile() ? tr("%1 is not a PSP game or a PS3 disc image that ArnaSX can read.").arg(game_dir) :
										   tr("%1 is not a PS3, PS4 or PS5 game folder (its game files are missing).").arg(game_dir));
		return;
	}
	const Game& g = *found;
	if (s_running.pid > 0 && PidRunning(s_running.pid))
	{
		QMessageBox::information(parent, caption, tr("%1 is still running. Close it first.").arg(s_running.title));
		return;
	}
	const QString exe = EmulatorPath(g.platform);
	if (exe.isEmpty())
	{
		QMessageBox::critical(parent, caption, tr("ArnaSX's %1 is missing. Reinstall ArnaSX from its GitHub release.").arg(EngineName(g.platform)));
		return;
	}
	if (g.platform == Platform::PS3)
	{
		if (!PS3FirmwareInstalled())
		{
			QMessageBox box(QMessageBox::Information, caption, tr("The PS3 system software is not installed yet."), QMessageBox::NoButton, parent);
			box.setInformativeText(tr("No PS3 game starts without the console's system software. It is installed once, from a file you "
									  "download from the console maker's own website."));
			QPushButton* install = box.addButton(tr("Install Now"), QMessageBox::AcceptRole);
			// Kept as a way through in case the software is installed somewhere ArnaSX2 did not look.
			QPushButton* anyway = box.addButton(tr("Start Anyway"), QMessageBox::ActionRole);
			box.addButton(QMessageBox::Cancel);
			box.setDefaultButton(install);
			box.exec();
			if (box.clickedButton() == install)
			{
				InstallPS3Firmware(parent);
				return;
			}
			if (box.clickedButton() != anyway)
				return;
		}
		else if (!Host::GetBaseBoolSettingValue("ArnaSX2", "PS3FirstStartNotice", false))
		{
			Host::SetBaseBoolSettingValue("ArnaSX2", "PS3FirstStartNotice", true);
			Host::CommitBaseSettingChanges();
			QMessageBox::information(parent, caption,
				tr("The first start of each PS3 game takes several minutes: the PS3 engine translates the game's program for your PC "
				   "first and shows its progress. Later starts are quick.\n\nNot every PS3 game runs yet."));
		}
	}
	if (g.platform == Platform::PS5 && !s_ps5_warned)
	{
		s_ps5_warned = true;
		if (QMessageBox::question(parent, caption,
				tr("PS5 emulation is at an early stage: most games will not start or will be very slow, even on a "
				   "strong PC. Try anyway?")) != QMessageBox::Yes)
			return;
	}
	if (g.platform == Platform::PS4)
	{
		if (PS4Tuning::PatchesNeedUpdate())
		{
			// Quietly, at most every two weeks; a failure just keeps the last set.
			QString ignored;
			QApplication::setOverrideCursor(Qt::WaitCursor);
			PS4Tuning::UpdatePatches(&ignored);
			QApplication::restoreOverrideCursor();
		}
		QString error;
		if (!PS4Tuning::PrepareLaunch(g.title_id, g.app_version, &error, !NextGenGames::PS2ClassicDiscs(g.dir).isEmpty()))
			QMessageBox::warning(parent, caption, tr("Starting without ArnaSX's tuning: %1").arg(error));
	}
	if (VMManager::HasValidVM())
		QMessageBox::information(parent, caption, tr("A PS2 game is running too; close it for the best speed."));

	QProcess proc;
	proc.setProgram(exe);
	// PS4 takes full screen from its settings file and PS5 from PS5Arguments; PS3 and PSP on the command line.
	QStringList args = LaunchArguments(g, PS4Tuning::FullScreen(), PS4Tuning::EngineLogPath(g.platform));
	if (g.platform == Platform::PS5)
		args = PS4Tuning::PS5Arguments(g.title_id) + args; // flags before --game
	proc.setArguments(args);
	proc.setWorkingDirectory(WorkingDirectory(g.platform));
	proc.setProcessEnvironment(CleanEnvironment());
	// Keep what the emulator prints: it names the exact error when a game stops. Both streams append to
	// one fresh file (append keeps the two from overwriting each other).
	const QString log = PS4Tuning::RunLogPath(g.platform);
	if (!log.isEmpty())
	{
		QFile fresh(log);
		if (fresh.open(QIODevice::WriteOnly | QIODevice::Truncate))
		{
			fresh.write(QStringLiteral("ArnaSX run of %1 [%2]\n%3 %4\n\n").arg(g.title, g.title_id, exe, args.join(QLatin1Char(' '))).toUtf8());
			fresh.close();
			proc.setStandardOutputFile(log, QIODevice::Append);
			proc.setStandardErrorFile(log, QIODevice::Append);
		}
	}
	qint64 pid = 0;
	if (!proc.startDetached(&pid) || pid <= 0)
	{
		QMessageBox::critical(parent, caption, tr("Could not start %1.").arg(exe));
		return;
	}
	s_running.pid = pid;
	s_running.title_id = g.title_id;
	s_running.title = g.title;
	s_running.dir = g.dir;
	s_running.platform = g.platform;
	s_running.time.start();
	s_running.started = QDateTime::currentDateTime();
	if (!s_running.poll)
	{
		s_running.poll = new QTimer(qApp);
		QObject::connect(s_running.poll, &QTimer::timeout, qApp, []() { PollRunning(); });
	}
	s_running.poll->start(3000);
}

void NextGenWindow::ShowGameSettings(QWidget* parent, const QString& game_dir)
{
	if (const std::optional<Game> g = ReadGame(game_dir))
		ShowGameSettingsFor(parent, *g);
}

namespace
{
	/// Starts a console's engine with its own window and `args`. False (after telling the player) when it cannot.
	bool StartEngineWindow(QWidget* parent, Platform platform, const QStringList& args)
	{
		const QString caption = QStringLiteral("ArnaSX");
		if (s_running.pid > 0 && PidRunning(s_running.pid))
		{
			QMessageBox::information(parent, caption, tr("%1 is still running. Close it first.").arg(s_running.title));
			return false;
		}
		const QString exe = EmulatorPath(platform);
		if (exe.isEmpty())
		{
			QMessageBox::critical(parent, caption, tr("ArnaSX's %1 is missing. Reinstall ArnaSX from its GitHub release.").arg(EngineName(platform)));
			return false;
		}
		QProcess proc;
		proc.setProgram(exe);
		proc.setArguments(args);
		proc.setWorkingDirectory(WorkingDirectory(platform));
		proc.setProcessEnvironment(CleanEnvironment());
		if (!proc.startDetached())
		{
			QMessageBox::critical(parent, caption, tr("Could not start %1.").arg(exe));
			return false;
		}
		return true;
	}

	/// PS3 and PSP games are set up in their engine's own window: say so and offer to open it.
	void ShowEngineSettings(QWidget* parent, Platform platform)
	{
		const bool ps3 = platform == Platform::PS3;
		QMessageBox box(QMessageBox::Information, QStringLiteral("ArnaSX"),
			ps3 ? tr("PS3 games are set up in the PS3 engine's own window.") : tr("PSP games are set up in the PSP engine's own window."),
			QMessageBox::NoButton, parent);
		box.setInformativeText(ps3 ?
			tr("Controllers are under Pads, graphics and speed under Configuration. For settings that apply to one game only, "
			   "right-click the game in that window and choose Create Custom Configuration.\n\nGames you add in ArnaSX also "
			   "appear there once they have been started.") :
			tr("Open the engine and choose Settings: Graphics for resolution and speed, Controls for your controller or keyboard. "
			   "While a game is running, press Esc for the engine's menu (save states, settings for this game)."));
		QPushButton* open = box.addButton(ps3 ? tr("Open PS3 Engine") : tr("Open PSP Engine"), QMessageBox::AcceptRole);
		QPushButton* firmware = ps3 ? box.addButton(tr("Install PS3 System Software..."), QMessageBox::ActionRole) : nullptr;
		box.addButton(QMessageBox::Close);
		box.exec();
		if (box.clickedButton() == open)
			StartEngineWindow(parent, platform, {});
		else if (firmware && box.clickedButton() == firmware)
			NextGenWindow::InstallPS3Firmware(parent);
	}
} // namespace

void NextGenWindow::OpenPS3Engine(QWidget* parent)
{
	StartEngineWindow(parent, Platform::PS3, {});
}

void NextGenWindow::OpenPSPEngine(QWidget* parent)
{
	StartEngineWindow(parent, Platform::PSP, {});
}

void NextGenWindow::ShowEngines(QWidget* parent)
{
	// Each engine folder holds a note the build wrote: which build was bundled, its licence and source.
	const QDir app(QString::fromStdString(EmuFolders::AppRoot));
	const auto note = [&app](const char* file) {
		QFile f(app.filePath(QLatin1String(file)));
		if (!f.open(QIODevice::ReadOnly))
			return tr("not included in this copy of ArnaSX");
		return QString::fromUtf8(f.read(2048)).simplified();
	};
	QString text;
	text += tr("<p><b>PS2</b>: ArnaSX's own core, built on PCSX2 (GPL-3.0 or later).</p>");
	text += tr("<p><b>PS1</b>: %1</p>").arg(note("ps1/pcsx_rearmed-license.txt").toHtmlEscaped());
	text += tr("<p><b>PS3</b>: %1</p>").arg(note("ps3/ArnaSX2-bundled-license.txt").toHtmlEscaped());
	text += tr("<p><b>PS4</b>: %1</p>").arg(note("ps4/ArnaSX2-bundled-license.txt").toHtmlEscaped());
	text += tr("<p><b>PS5</b>: %1</p>").arg(note("ps5/ArnaSX2-bundled-license.txt").toHtmlEscaped());
	text += tr("<p><b>PSP</b>: %1</p>").arg(note("psp/ArnaSX2-bundled-license.txt").toHtmlEscaped());
	QMessageBox box(QMessageBox::Information, tr("Engines in ArnaSX"),
		tr("ArnaSX is one library and one set of menus for six consoles. Each console's games run in an engine made by "
		   "the open-source project named below, bundled under that project's own licence."),
		QMessageBox::Close, parent);
	box.setTextFormat(Qt::RichText);
	box.setInformativeText(text);
	box.exec();
}

void NextGenWindow::InstallPS3Firmware(QWidget* parent)
{
	const bool installed = PS3FirmwareInstalled();
	for (;;)
	{
		QMessageBox box(parent);
		box.setIcon(QMessageBox::Question);
		box.setWindowTitle(tr("PS3 system software"));
		box.setText(installed ? tr("The PS3 system software is installed. You can install a newer one over it.") :
								tr("PS3 games need the console's system software, installed once."));
		box.setInformativeText(tr(
			"ArnaSX does not include it. It is a free download from the console maker's own website.\n\n"
			"1. Press Get the File and download the PS3 update file (PS3UPDAT.PUP, about 200 MB).\n"
			"2. Press Choose File and pick the PS3UPDAT.PUP you downloaded.\n"
			"3. The PS3 engine opens and installs it, which takes a few minutes. Close the PS3 engine when it says it has finished."));
		QPushButton* get = box.addButton(tr("Get the File"), QMessageBox::ActionRole);
		QPushButton* choose = box.addButton(tr("Choose File..."), QMessageBox::AcceptRole);
		box.addButton(QMessageBox::Cancel);
		box.exec();
		if (box.clickedButton() == get)
		{
			QtUtils::OpenURL(parent, QUrl(QStringLiteral("https://www.playstation.com/support/hardware/ps3/system-software/")));
			continue; // back to the same question once the browser is open
		}
		if (box.clickedButton() != choose)
			return;
		const QString file = QFileDialog::getOpenFileName(parent, tr("Choose the PS3 update file"), QString(), tr("PS3 update file (*.PUP *.pup);;All files (*)"));
		if (file.isEmpty())
			continue;
		// A PS3 update file starts with the letters SCEUF.
		QFile head(file);
		const QByteArray magic = head.open(QIODevice::ReadOnly) ? head.read(8) : QByteArray();
		if (magic != QByteArray("SCEUF\0\0\0", 8))
		{
			QMessageBox::warning(parent, tr("PS3 system software"), tr("%1 is not a PS3 update file. Download PS3UPDAT.PUP again: the download may be incomplete.").arg(QFileInfo(file).fileName()));
			continue;
		}
		StartEngineWindow(parent, Platform::PS3, {QStringLiteral("--installfw"), QDir::toNativeSeparators(file)});
		return;
	}
}

QStringList NextGenWindow::Packages()
{
	std::lock_guard lock(s_packages_lock);
	return s_packages;
}

void NextGenWindow::ShowPackageHelp(QWidget* parent)
{
	const QStringList packages = Packages();
	QMessageBox box(parent);
	box.setIcon(QMessageBox::Information);
	box.setWindowTitle(tr("PS4 and PS5 .pkg files"));
	box.setText(packages.isEmpty() ? tr("No .pkg files were found in your game folders.") :
									 QCoreApplication::translate("NextGenWindow", "%n .pkg file(s) in your game folders cannot be played as they are.", nullptr, static_cast<int>(packages.size())));
	box.setInformativeText(tr(
		"A .pkg is a packed installer. The PS4 and PS5 engines only run a game that has been unpacked into a folder "
		"(with eboot.bin and a sce_sys folder inside).\n\n"
		"Press Unpack Now and ArnaSX runs a PKG extractor tool on each file, puts the game (or its update) in the right "
		"folder and adds it to your library. ArnaSX does not include the tool itself: you add one the first time.\n\n"
		"This works for PS4 .pkg files. PS5 games must already be in folder form."));
	if (!packages.isEmpty())
		box.setDetailedText(packages.join(QLatin1Char('\n')));
	QPushButton* unpack = packages.isEmpty() ? nullptr : box.addButton(tr("Unpack Now"), QMessageBox::AcceptRole);
	QPushButton* open = packages.isEmpty() ? nullptr : box.addButton(tr("Open Folder"), QMessageBox::ActionRole);
	box.addButton(QMessageBox::Close);
	box.exec();
	if (unpack && box.clickedButton() == unpack)
	{
		UnpackPackages(parent);
		return;
	}
	if (open && box.clickedButton() == open)
		QtUtils::OpenURL(parent, QUrl::fromLocalFile(QFileInfo(packages.first()).absolutePath()));
}

namespace
{
	constexpr const char* PKG_TOOL_PAGE = "https://github.com/AzaharPlus/shadPS4Plus/releases";

	/// The PKG extractor tool the player added (ArnaSX2 does not include one), or empty.
	QString PkgTool()
	{
		const QString tool = QString::fromStdString(Host::GetBaseStringSettingValue("ArnaSX2", "PkgExtractorTool", ""));
		return (!tool.isEmpty() && QFileInfo(tool).isFile()) ? tool : QString();
	}

	/// Asks for the tool once. Returns its path, or empty when the player cancels.
	QString AskForPkgTool(QWidget* parent)
	{
		for (;;)
		{
			QMessageBox box(parent);
			box.setIcon(QMessageBox::Question);
			box.setWindowTitle(tr("PKG extractor tool"));
			box.setText(tr("To unpack .pkg files, ArnaSX needs a PKG extractor tool that you add once."));
			box.setInformativeText(tr(
				"ArnaSX does not include one. A tool that works the way ArnaSX expects is pkg_extractor from the shadPS4Plus "
				"project (any tool run as: tool <file.pkg> <output folder> will do).\n\n"
				"1. Press Get the Tool and download the PKG extractor for Windows.\n"
				"2. Unzip it somewhere it can stay.\n"
				"3. Press Choose Tool File and pick pkg_extractor.exe."));
			QPushButton* get = box.addButton(tr("Get the Tool"), QMessageBox::ActionRole);
			QPushButton* choose = box.addButton(tr("Choose Tool File..."), QMessageBox::AcceptRole);
			box.addButton(QMessageBox::Cancel);
			box.exec();
			if (box.clickedButton() == get)
			{
				QtUtils::OpenURL(parent, QUrl(QString::fromLatin1(PKG_TOOL_PAGE)));
				continue; // back to the same question once the browser is open
			}
			if (box.clickedButton() != choose)
				return {};
			const QString file = QFileDialog::getOpenFileName(parent, tr("Choose the PKG extractor tool"), QString(),
#ifdef _WIN32
				tr("Programs (*.exe);;All files (*)"));
#else
				tr("All files (*)"));
#endif
			if (file.isEmpty())
				continue;
			Host::SetBaseStringSettingValue("ArnaSX2", "PkgExtractorTool", QDir::toNativeSeparators(file).toStdString().c_str());
			Host::CommitBaseSettingChanges();
			return file;
		}
	}

	/// Runs the tool on one .pkg and puts the result where shadPS4 looks for it. Returns a line for the summary.
	QString UnpackOne(QWidget* parent, const QString& tool, const QString& pkg, bool* cancelled)
	{
		const QFileInfo pkg_info(pkg);
		const QString name = pkg_info.fileName();
		const QString games_dir = pkg_info.absolutePath();
		const QStorageInfo storage(games_dir);
		// Unpacked content is about as big as the .pkg itself.
		if (storage.isValid() && storage.bytesAvailable() < pkg_info.size() + pkg_info.size() / 10)
			return tr("✗ %1: not enough free space (%2 GB needed, %3 GB free)")
				.arg(name)
				.arg(QString::number(pkg_info.size() * 1.1 / 1073741824.0, 'f', 1), QString::number(storage.bytesAvailable() / 1073741824.0, 'f', 1));

		// A PS4 package starts with the bytes 7F 'C' 'N' 'T'. Anything else (a PS5 package, a renamed
		// archive, a broken download) is something no PS4 extractor can open.
		{
			QFile head(pkg);
			QByteArray magic;
			if (head.open(QIODevice::ReadOnly))
				magic = head.read(4);
			if (magic != QByteArray("\x7f" "CNT", 4))
				return tr("✗ %1: this is not a PS4 package. PS5 packages cannot be unpacked; a PS5 game has to be in folder form already.").arg(name);
		}
		// Folders that exist now, to spot output a tool puts next to the .pkg or next to itself instead
		// of where it was told.
		const auto folders_in = [](const QString& dir) {
			return QDir(dir).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
		};
		const QString tool_dir = QFileInfo(tool).absolutePath();
		const QStringList before_games = folders_in(games_dir);
		const QStringList before_tool = folders_in(tool_dir);

		const QString work = QDir(games_dir).filePath(QLatin1String(UNPACK_FOLDER_PREFIX) + pkg_info.completeBaseName());
		QDir(work).removeRecursively(); // only ever ArnaSX2's own leftover from a cancelled run
		// The library as it is before unpacking. Taken now, so that the game about to be unpacked into
		// the work folder can never be mistaken for one that is "already in your library".
		QStringList roots = Folders();
		roots << games_dir;
		const std::vector<Game> existing = Scan(roots);
		QDir().mkpath(work);

		QProcess proc;
		proc.setProcessChannelMode(QProcess::MergedChannels);
		proc.setWorkingDirectory(QFileInfo(tool).absolutePath());
		proc.start(tool, {QDir::toNativeSeparators(pkg), QDir::toNativeSeparators(work)});
		QProgressDialog progress(tr("Unpacking %1...\nBig games take several minutes.").arg(name), tr("Cancel"), 0, 0, parent);
		progress.setWindowTitle(tr("Unpack .pkg"));
		progress.setWindowModality(Qt::WindowModal);
		progress.setMinimumDuration(0);
		QByteArray output;
		if (!proc.waitForStarted(10000))
		{
			QDir(work).removeRecursively();
			return tr("✗ %1: the tool could not be started (%2)").arg(name, proc.errorString());
		}
		while (proc.state() != QProcess::NotRunning)
		{
			QApplication::processEvents(QEventLoop::AllEvents, 100);
			proc.waitForFinished(100);
			output += proc.readAll();
			if (output.size() > 64 * 1024)
				output = output.right(32 * 1024);
			if (progress.wasCanceled())
			{
				proc.kill();
				proc.waitForFinished(5000);
				QDir(work).removeRecursively();
				*cancelled = true;
				return tr("✗ %1: cancelled").arg(name);
			}
		}
		output += proc.readAll();
		progress.close();

		const auto fail = [&](const QString& why) {
			QDir(work).removeRecursively();
			// The tool repeats "Extracting file N of M" with carriage returns; keep the real messages.
			QStringList said;
			for (const QString& line : QString::fromLocal8Bit(output).split(QRegularExpression(QStringLiteral("[\\r\\n]+")), Qt::SkipEmptyParts))
			{
				if (!line.contains(QLatin1String("Extracting file")) && !line.trimmed().isEmpty())
					said << line.trimmed();
			}
			const QString tail = said.mid(std::max<qsizetype>(0, said.size() - 4)).join(QStringLiteral(" | ")).right(400);
			return tr("✗ %1: %2").arg(name, why) + (tail.isEmpty() ? QString() : tr("\n    The tool said: ") + tail);
		};
		std::optional<Unpacked> content = FindUnpacked(work);
		if (!content)
		{
			// Some tools ignore the output folder: look at folders that appeared next to the .pkg or the tool.
			for (const auto& [dir, before] : {std::pair{games_dir, before_games}, std::pair{tool_dir, before_tool}})
			{
				for (const QString& sub : folders_in(dir))
				{
					if (!content && !before.contains(sub) && !sub.startsWith(QLatin1String(UNPACK_FOLDER_PREFIX)))
						content = FindUnpacked(QDir(dir).filePath(sub));
				}
			}
		}
		if (!content)
		{
			// Say why in plain words when the tool's own message is one ArnaSX2 knows.
			const QString said = QString::fromLocal8Bit(output);
			if (said.contains(QLatin1String("doesn't appear to be a valid PKG"), Qt::CaseInsensitive))
				return fail(tr("the tool says this is not a valid PS4 package (the download may be broken or incomplete)"));
			if (said.contains(QLatin1String("Cannot open PKG"), Qt::CaseInsensitive) || said.contains(QLatin1String("Cannot extract PKG"), Qt::CaseInsensitive))
				return fail(tr("the tool could not read this package. Packages bought from the PlayStation Store are locked to the "
							   "console and cannot be unpacked on a PC; only packages dumped from your own console in unlocked form can"));
			return fail(proc.exitCode() != 0 ? tr("the tool reported an error (code %1)").arg(proc.exitCode()) :
											   tr("the tool finished but produced no game files. If a window opened instead, this tool "
												  "does not work from the command line: use pkg_extractor (Change Tool)"));
		}
		QString reason;
		const QString target = PlacementFor(*content, games_dir, existing, &reason);
		if (target.isEmpty())
			return fail(reason);
		// A tool that wrote straight into the games folder may already have put it in the right place.
		const bool in_place = QDir::cleanPath(content->dir).compare(QDir::cleanPath(target), Qt::CaseInsensitive) == 0;
		if (!in_place && !QDir().rename(content->dir, target))
			return fail(tr("could not move it to %1").arg(QDir::toNativeSeparators(target)));
		QDir(work).removeRecursively(); // what is left of the tool's wrapper folders
		return tr("✓ %1 → %2").arg(name, QFileInfo(target).fileName());
	}
} // namespace

void NextGenWindow::UnpackPackages(QWidget* parent)
{
	const QStringList packages = Packages();
	if (packages.isEmpty())
	{
		QMessageBox::information(parent, tr("Unpack .pkg"), tr("No .pkg files were found in your game folders. Put them in a game folder and press F5."));
		return;
	}
	if (s_running.pid > 0 && PidRunning(s_running.pid))
	{
		QMessageBox::information(parent, tr("Unpack .pkg"), tr("Close the running game first."));
		return;
	}
	QString tool = PkgTool();
	if (tool.isEmpty())
		tool = AskForPkgTool(parent);
	if (tool.isEmpty())
		return;
	QStringList summary;
	bool cancelled = false;
	for (const QString& pkg : packages)
	{
		summary << UnpackOne(parent, tool, pkg, &cancelled);
		if (cancelled)
			break;
	}
	if (g_main_window)
		g_main_window->refreshGameList(false, false);
	const int ok = static_cast<int>(std::count_if(summary.begin(), summary.end(), [](const QString& line) { return line.startsWith(QStringLiteral("✓")); }));
	const int total = static_cast<int>(summary.size());
	QMessageBox box(ok == 0 ? QMessageBox::Warning : QMessageBox::Information, tr("Unpack .pkg"),
		ok == 0 ? tr("Nothing could be unpacked. The reason for each file is below.") :
				  tr("%1 of %2 unpacked. Unpacked games are in your library under PS4.").arg(ok).arg(total),
		QMessageBox::Ok, parent);
	box.setInformativeText(summary.join(QStringLiteral("\n\n")) +
						   (ok > 0 ? tr("\n\nThe .pkg files are left where they were. Once a game plays, you can delete its .pkg to free space.") : QString()));
	// Kept for Report a Problem.
	{
		QFile log(QDir(WorkingDirectory(Platform::PS4)).filePath(QStringLiteral("arnasx2-unpack.log")));
		if (log.open(QIODevice::WriteOnly | QIODevice::Truncate))
			log.write(summary.join(QStringLiteral("\n\n")).toUtf8());
	}
	QPushButton* change = box.addButton(tr("Change Tool..."), QMessageBox::ActionRole);
	box.exec();
	if (box.clickedButton() == change)
		AskForPkgTool(parent);
}

void NextGenWindow::ImportPS4SystemFiles(QWidget* parent)
{
	const QString dir = QFileDialog::getExistingDirectory(parent, tr("Folder with the system files dumped from your PS4"));
	if (dir.isEmpty())
		return;
	QString summary;
	PS4Tuning::ImportSystemFiles(dir, &summary);
	QMessageBox::information(parent, QStringLiteral("ArnaSX"), summary);
}

QString NextGenWindow::PS2ClassicDiscToPlay(QWidget* parent, const QString& game_dir, const QString& title, bool* cancelled)
{
	*cancelled = false;
	const QStringList discs = NextGenGames::PS2ClassicDiscs(game_dir);
	if (discs.isEmpty())
		return {};

	// Said once for each game folder; after that the PS2 engine simply starts.
	const std::string key = "PS2ClassicNotice_" + QString::number(qHash(QDir::cleanPath(game_dir).toLower())).toStdString();
	if (Host::GetBaseBoolSettingValue("ArnaSX2", key.c_str(), false))
		return discs.first();

	QMessageBox box(QMessageBox::Information, QStringLiteral("ArnaSX"),
		tr("%1 is a PS2 game in PS4 packaging.").arg(title), QMessageBox::NoButton, parent);
	box.setInformativeText(tr("The PS4 version is the PS2 disc inside the console maker's own PS2 player, and the PS4 engine cannot run "
							  "that player: it stops at the controller guide screen. ArnaSX will play the PS2 disc from this game with "
							  "its PS2 engine instead.\n\nSaves made this way are PS2 memory card saves."));
	QPushButton* ps2 = box.addButton(tr("Play with PS2 Engine"), QMessageBox::AcceptRole);
	QPushButton* ps4 = box.addButton(tr("Try PS4 Engine Anyway"), QMessageBox::ActionRole);
	box.addButton(QMessageBox::Cancel);
	box.setDefaultButton(ps2);
	box.exec();
	if (box.clickedButton() == ps4)
		return {};
	if (box.clickedButton() != ps2)
	{
		*cancelled = true;
		return {};
	}
	Host::SetBaseBoolSettingValue("ArnaSX2", key.c_str(), true);
	Host::CommitBaseSettingChanges();
	return discs.first();
}

void NextGenWindow::ImportPS5SystemFiles(QWidget* parent)
{
	if (!NextGenGames::EngineSupportsOption(NextGenGames::Platform::PS5, "--sys-modules-dir"))
	{
		QMessageBox::information(parent, QStringLiteral("ArnaSX"),
			tr("The PS5 engine in this copy of ArnaSX cannot use system modules yet. Update ArnaSX to get the newer PS5 engine."));
		return;
	}
	const QString dir = QFileDialog::getExistingDirectory(parent, tr("Folder with the system modules dumped from your PS5"));
	if (dir.isEmpty())
		return;
	QString summary;
	QApplication::setOverrideCursor(Qt::WaitCursor);
	const int copied = PS4Tuning::ImportPS5SystemFiles(dir, &summary);
	QApplication::restoreOverrideCursor();
	if (copied > 0)
		summary += tr("\n\nThe PS5 engine uses one of these only for a system library it does not have itself, so games that already "
					  "work are not changed. This is new and has not been tried with real games yet.");
	QMessageBox::information(parent, QStringLiteral("ArnaSX"), summary);
}

void NextGenWindow::UpdatePS4Patches(QWidget* parent)
{
	QString summary;
	QApplication::setOverrideCursor(Qt::WaitCursor);
	PS4Tuning::UpdatePatches(&summary);
	QApplication::restoreOverrideCursor();
	QMessageBox::information(parent, QStringLiteral("ArnaSX"), summary);
}

void NextGenWindow::RegisterWithGameList()
{
	GameList::SetExtraEntryProvider([]() {
		std::vector<GameList::Entry> out;
		// PS3/PS4/PS5/PSP games are looked for in the PS Hub folders and in the library's own game
		// folders, so one "Add Game Folder" covers every console.
		QStringList roots = Folders();
		for (const char* key : {"Paths", "RecursivePaths"})
		{
			for (const std::string& dir : Host::GetBaseStringListSetting("GameList", key))
				roots << QString::fromStdString(dir);
		}
		roots.removeDuplicates();
		{
			// Remembered for the library's ".pkg files" notice (this runs on the refresh thread).
			QStringList packages = FindPackages(roots);
			std::lock_guard lock(s_packages_lock);
			s_packages = std::move(packages);
		}
		for (const Game& g : Scan(roots))
		{
			GameList::Entry e;
			switch (g.platform)
			{
				case Platform::PS3:
					e.type = GameList::EntryType::PS3Game;
					break;
				case Platform::PS4:
					e.type = GameList::EntryType::PS4Game;
					break;
				case Platform::PS5:
					e.type = GameList::EntryType::PS5Game;
					break;
				case Platform::PSP:
				default:
					e.type = GameList::EntryType::PSPGame;
					break;
			}
			e.region = GameList::Region::Other;
			e.path = QDir::toNativeSeparators(g.dir).toStdString();
			e.serial = g.title_id.toStdString();
			e.title = g.title.toStdString();
			e.compatibility_rating = GameList::CompatibilityRating::Unknown;
			out.push_back(std::move(e));
		}
		return out;
	});
}

void NextGenWindow::Show(QWidget* parent)
{
	if (!s_window)
		s_window = new NextGenLibrary(parent);
	s_window->show();
	s_window->raise();
	s_window->activateWindow();
}
