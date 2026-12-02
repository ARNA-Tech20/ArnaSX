// SPDX-FileCopyrightText: 2026 ArnaSX2 (Ricky Azwan / ARNA-Tech20)
// SPDX-License-Identifier: GPL-3.0+

#include "NextGenWindow.h"
#include "NextGenGames.h"

#include "QtHost.h"
#include "QtUtils.h"

#include "pcsx2/GameList.h"
#include "pcsx2/VMManager.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QElapsedTimer>
#include <QtCore/QPointer>
#include <QtCore/QProcess>
#include <QtCore/QTimer>
#include <QtCore/QUrl>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtWidgets/QFileDialog>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QListWidget>
#include <QtWidgets/QMenu>
#include <QtWidgets/QMessageBox>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>

#include <ctime>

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

	class NextGenLibrary final : public QWidget
	{
	public:
		explicit NextGenLibrary(QWidget* parent) : QWidget(nullptr)
		{
			Q_UNUSED(parent);
			// Kept when closed (hidden), so a game started from it still gets its play time recorded.
			setWindowTitle(tr("PS4 & PS5 — ArnaSX2"));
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
			QLabel* heading = new QLabel(tr("PS4 & PS5"), m_spot);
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
			buttons->addWidget(m_play);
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
				if (const Game* g = selected())
					QtUtils::OpenURL(this, QUrl::fromLocalFile(g->dir));
			});
			connect(m_folder_menu, &QMenu::aboutToShow, this, [this]() { buildFolderMenu(); });

			m_poll = new QTimer(this);
			connect(m_poll, &QTimer::timeout, this, [this]() { pollRunning(); });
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
			const int ps4 = static_cast<int>(std::count_if(m_games.begin(), m_games.end(), [](const Game& g) { return g.platform == Platform::PS4; }));
			m_row_label->setText(tr("PS4: %1   ·   PS5: %2").arg(ps4).arg(static_cast<int>(m_games.size()) - ps4));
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
			if (!g)
			{
				m_title->setText(Folders().isEmpty() ? tr("Add your PS4 and PS5 games") : tr("No PS4 or PS5 games found"));
				m_meta->setText(tr("Use Game Folders to pick the folder with your game dumps. Each game is a folder with eboot.bin and "
								   "sce_sys inside. Dump games from your own console."));
				return;
			}
			const bool ps5 = g->platform == Platform::PS5;
			m_chip->setText(ps5 ? tr("PS5 · EXPERIMENTAL") : tr("PS4"));
			m_chip->setStyleSheet(QStringLiteral("background: %1; border-radius: 8px; padding: 4px 10px; font-weight: 700;")
									  .arg(ps5 ? QStringLiteral("#E07A1F") : QStringLiteral("#4F8BFF")));
			m_title->setText(g->title);
			m_meta->setText(QStringLiteral("%1   ·   %2").arg(g->title_id, ps5 ? tr("Runs in KytyPS5 (early: many games do not work yet)") : tr("Runs in shadPS4")));
		}

		void buildFolderMenu()
		{
			m_folder_menu->clear();
			m_folder_menu->addAction(tr("Add Folder..."), this, [this]() {
				const QString dir = QFileDialog::getExistingDirectory(this, tr("Folder with PS4 / PS5 games"));
				if (dir.isEmpty())
					return;
				QStringList f = Folders();
				if (!f.contains(dir))
					f << QDir::toNativeSeparators(dir);
				SetFolders(f);
				rescan();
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
					});
				}
			}
			m_folder_menu->addSeparator();
			m_folder_menu->addAction(tr("Open PS4 Emulator Folder (system files)"), this, [this]() {
				QtUtils::OpenURL(this, QUrl::fromLocalFile(QDir(QString::fromStdString(EmuFolders::AppRoot)).filePath(QStringLiteral("ps4"))));
			});
		}

		void play()
		{
			const Game* g = selected();
			if (!g)
				return;
			if (m_running_pid > 0)
			{
				QMessageBox::information(this, windowTitle(), tr("%1 is still running. Close it first.").arg(m_running_title));
				return;
			}
			const QString exe = EmulatorPath(g->platform);
			if (exe.isEmpty())
			{
				QMessageBox::critical(this, windowTitle(), tr("The %1 emulator is missing. Reinstall ArnaSX2 from its GitHub release.")
															  .arg(g->platform == Platform::PS4 ? QStringLiteral("PS4 (shadPS4)") : QStringLiteral("PS5 (KytyPS5)")));
				return;
			}
			if (g->platform == Platform::PS5 && !m_ps5_warned)
			{
				m_ps5_warned = true;
				if (QMessageBox::question(this, windowTitle(),
						tr("PS5 emulation is at an early stage: most games will not start or will be very slow, even on a "
						   "strong PC. Try anyway?")) != QMessageBox::Yes)
					return;
			}
			if (VMManager::HasValidVM())
				QMessageBox::information(this, windowTitle(), tr("A PS2 game is running too; close it for the best speed."));
			qint64 pid = 0;
			if (!QProcess::startDetached(exe, LaunchArguments(*g), QFileInfo(exe).absolutePath(), &pid) || pid <= 0)
			{
				QMessageBox::critical(this, windowTitle(), tr("Could not start %1.").arg(exe));
				return;
			}
			m_running_pid = pid;
			m_running_id = g->title_id;
			m_running_title = g->title;
			m_running_time.start();
			m_play->setText(tr("Running…"));
			m_poll->start(3000);
		}

		void pollRunning()
		{
			if (m_running_pid <= 0 || PidRunning(m_running_pid))
				return;
			const qint64 secs = m_running_time.elapsed() / 1000;
			// Play time and the daily log for Play Statistics, under the game's title ID.
			if (secs > 5 && !m_running_id.isEmpty())
				GameList::AddPlayedTimeForSerial(m_running_id.toStdString(), std::time(nullptr), static_cast<std::time_t>(secs));
			m_running_pid = 0;
			m_poll->stop();
			m_play->setText(tr("▶  Play"));
		}

		std::vector<Game> m_games;
		Spotlight* m_spot = nullptr;
		QLabel* m_chip = nullptr;
		QLabel* m_title = nullptr;
		QLabel* m_meta = nullptr;
		QLabel* m_row_label = nullptr;
		QPushButton* m_play = nullptr;
		QPushButton* m_open = nullptr;
		QMenu* m_folder_menu = nullptr;
		QListWidget* m_row = nullptr;
		QTimer* m_poll = nullptr;
		qint64 m_running_pid = 0;
		QString m_running_id, m_running_title;
		QElapsedTimer m_running_time;
		bool m_ps5_warned = false;
	};

	QPointer<NextGenLibrary> s_window;
} // namespace

void NextGenWindow::Show(QWidget* parent)
{
	if (!s_window)
		s_window = new NextGenLibrary(parent);
	s_window->show();
	s_window->raise();
	s_window->activateWindow();
}
