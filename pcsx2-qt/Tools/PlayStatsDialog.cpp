// SPDX-FileCopyrightText: 2026 ArnaSX2 (Ricky Azwan / ARNA-Tech20)
// SPDX-License-Identifier: GPL-3.0+

#include "PlayStatsDialog.h"

#include "pcsx2/Config.h"
#include "pcsx2/GameList.h"

#include "common/FileSystem.h"
#include "common/Path.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDate>
#include <QtCore/QDateTime>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtWidgets/QDialog>
#include <QtWidgets/QDialogButtonBox>
#include <QtWidgets/QFrame>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QHeaderView>
#include <QtWidgets/QLabel>
#include <QtWidgets/QTableWidget>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <map>
#include <sstream>
#include <unordered_map>
#include <vector>

namespace
{
	QString tr(const char* text) { return QCoreApplication::translate("PlayStatsDialog", text); }

	QString Hours(u64 seconds)
	{
		const u64 h = seconds / 3600;
		const u64 m = (seconds % 3600) / 60;
		return h > 0 ? QStringLiteral("%1h %2m").arg(h).arg(m) : QStringLiteral("%1m").arg(m);
	}

	/// Seconds per local day, from playlog.dat ("YYYY-MM-DD serial seconds" per session).
	std::map<QDate, u64> ReadPlayLog()
	{
		std::map<QDate, u64> days;
		const std::optional<std::string> text =
			FileSystem::ReadFileToString(Path::Combine(EmuFolders::Settings, "playlog.dat").c_str());
		if (!text.has_value())
			return days;
		std::istringstream in(text.value());
		std::string day, serial;
		u64 secs = 0;
		while (in >> day >> serial >> secs)
		{
			const QDate date = QDate::fromString(QString::fromStdString(day), Qt::ISODate);
			if (date.isValid() && secs < 7 * 86400)
				days[date] += secs;
		}
		return days;
	}

	class DailyChart final : public QWidget
	{
	public:
		DailyChart(std::vector<std::pair<QDate, u64>> days, QWidget* parent)
			: QWidget(parent)
			, m_days(std::move(days))
		{
			setMinimumHeight(170);
		}

	protected:
		void paintEvent(QPaintEvent*) override
		{
			QPainter p(this);
			p.setRenderHint(QPainter::Antialiasing);
			const QColor accent = palette().color(QPalette::Highlight);
			const QColor dim = palette().color(QPalette::Mid);
			const int label_h = fontMetrics().height() + 4;
			const int n = static_cast<int>(m_days.size());
			if (n == 0)
				return;
			u64 max = 3600;
			for (const auto& [d, s] : m_days)
				max = std::max(max, s);
			const qreal gap = 6;
			const qreal bar_w = (width() - gap * (n - 1)) / n;
			const qreal area_h = height() - label_h;
			for (int i = 0; i < n; i++)
			{
				const auto& [date, secs] = m_days[static_cast<size_t>(i)];
				const qreal x = i * (bar_w + gap);
				const qreal h = secs > 0 ? std::max<qreal>(4.0, area_h * static_cast<qreal>(secs) / max) : 2.0;
				QPainterPath path;
				path.addRoundedRect(QRectF(x, area_h - h, bar_w, h), 4, 4);
				p.fillPath(path, secs > 0 ? accent : dim);
				p.setPen(palette().color(QPalette::PlaceholderText));
				p.drawText(QRectF(x - 4, area_h + 2, bar_w + 8, label_h), Qt::AlignHCenter | Qt::AlignTop,
					QString::number(date.day()));
			}
		}

	private:
		std::vector<std::pair<QDate, u64>> m_days;
	};

	QFrame* Tile(const QString& value, const QString& label, QWidget* parent)
	{
		QFrame* f = new QFrame(parent);
		f->setFrameShape(QFrame::StyledPanel);
		QVBoxLayout* l = new QVBoxLayout(f);
		QLabel* v = new QLabel(value, f);
		QFont big = v->font();
		big.setPointSizeF(big.pointSizeF() * 1.6);
		big.setBold(true);
		v->setFont(big);
		QLabel* t = new QLabel(label, f);
		t->setEnabled(false);
		l->addWidget(v);
		l->addWidget(t);
		return f;
	}
} // namespace

void PlayStatsDialog::Show(QWidget* parent)
{
	struct GameStat
	{
		QString title;
		u64 seconds;
		std::time_t last;
	};
	std::unordered_map<std::string, GameStat> by_serial;
	{
		auto lock = GameList::GetLock();
		const u32 count = GameList::GetEntryCount();
		for (u32 i = 0; i < count; i++)
		{
			const GameList::Entry* e = GameList::GetEntryByIndex(i);
			if (!e || e->serial.empty() || e->total_played_time <= 0)
				continue;
			by_serial.try_emplace(e->serial, GameStat{QString::fromStdString(e->GetTitle()),
												 static_cast<u64>(e->total_played_time), e->last_played_time});
		}
	}
	std::vector<GameStat> games;
	u64 total = 0;
	for (auto& [serial, g] : by_serial)
	{
		total += g.seconds;
		games.push_back(g);
	}
	std::sort(games.begin(), games.end(), [](const GameStat& a, const GameStat& b) { return a.seconds > b.seconds; });

	const std::map<QDate, u64> log = ReadPlayLog();
	const QDate today = QDate::currentDate();
	u64 last7 = 0, last30 = 0;
	std::vector<std::pair<QDate, u64>> chart;
	for (int back = 29; back >= 0; back--)
	{
		const QDate d = today.addDays(-back);
		const auto it = log.find(d);
		const u64 s = it != log.end() ? it->second : 0;
		last30 += s;
		if (back < 7)
			last7 += s;
		if (back < 14)
			chart.emplace_back(d, s);
	}

	QDialog dlg(parent);
	dlg.setWindowTitle(tr("Play Statistics"));
	dlg.resize(640, 620);
	QVBoxLayout* root = new QVBoxLayout(&dlg);

	QGridLayout* tiles = new QGridLayout();
	tiles->addWidget(Tile(Hours(total), tr("All time"), &dlg), 0, 0);
	tiles->addWidget(Tile(Hours(last7), tr("Last 7 days"), &dlg), 0, 1);
	tiles->addWidget(Tile(Hours(last30), tr("Last 30 days"), &dlg), 0, 2);
	tiles->addWidget(Tile(QString::number(games.size()), tr("Games played"), &dlg), 0, 3);
	root->addLayout(tiles);

	QLabel* chart_title = new QLabel(tr("<b>Last 14 days</b>"), &dlg);
	root->addWidget(chart_title);
	root->addWidget(new DailyChart(std::move(chart), &dlg));
	if (log.empty())
	{
		QLabel* note = new QLabel(tr("The daily chart starts counting from this version of ArnaSX2."), &dlg);
		note->setEnabled(false);
		root->addWidget(note);
	}

	root->addWidget(new QLabel(tr("<b>Most played</b>"), &dlg));
	QTableWidget* table = new QTableWidget(static_cast<int>(std::min<size_t>(games.size(), 15)), 3, &dlg);
	table->setHorizontalHeaderLabels({tr("Game"), tr("Played"), tr("Last played")});
	table->verticalHeader()->setVisible(true);
	table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
	table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
	table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
	table->setEditTriggers(QAbstractItemView::NoEditTriggers);
	table->setSelectionMode(QAbstractItemView::NoSelection);
	for (int row = 0; row < table->rowCount(); row++)
	{
		const GameStat& g = games[static_cast<size_t>(row)];
		table->setItem(row, 0, new QTableWidgetItem(g.title));
		table->setItem(row, 1, new QTableWidgetItem(Hours(g.seconds)));
		table->setItem(row, 2, new QTableWidgetItem(g.last > 0 ? QDateTime::fromSecsSinceEpoch(g.last).toString(QStringLiteral("yyyy-MM-dd")) : QString()));
	}
	root->addWidget(table, 1);

	QDialogButtonBox* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dlg);
	QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
	root->addWidget(buttons);
	dlg.exec();
}
