// SPDX-FileCopyrightText: 2026 ArnaSX2 (Ricky Azwan / ARNA-Tech20)
// SPDX-License-Identifier: GPL-3.0+

#include "LibraryCleanupDialog.h"
#include "ChdConvertDialog.h"

#include "pcsx2/GameList.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QLocale>
#include <QtWidgets/QDialog>
#include <QtWidgets/QDialogButtonBox>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QHeaderView>
#include <QtWidgets/QLabel>
#include <QtWidgets/QMessageBox>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QTabWidget>
#include <QtWidgets/QTreeWidget>
#include <QtWidgets/QVBoxLayout>

#include <map>
#include <vector>

namespace
{
	QString tr(const char* text, const char* disambiguation = nullptr, int n = -1)
	{
		return QCoreApplication::translate("LibraryCleanupDialog", text, disambiguation, n);
	}

	struct Game
	{
		QString path;
		QString title;
		QString serial;
		u32 crc = 0;
		qint64 size = 0;
		GameList::EntryType type;
	};

	std::vector<Game> Snapshot()
	{
		std::vector<Game> games;
		auto lock = GameList::GetLock();
		for (u32 i = 0; i < GameList::GetEntryCount(); i++)
		{
			const GameList::Entry* e = GameList::GetEntryByIndex(i);
			if (!e || !e->IsDisc())
				continue;
			games.push_back({QString::fromStdString(e->path), QString::fromStdString(e->GetTitle()),
				QString::fromStdString(e->serial), e->crc, static_cast<qint64>(e->total_size), e->type});
		}
		return games;
	}

	QString Size(qint64 bytes) { return QLocale().formattedDataSize(bytes); }

	/// "Title [SLUS-12345].ext", without characters Windows does not allow in names.
	QString CleanName(const Game& g)
	{
		QString t = g.title;
		static const QString bad = QStringLiteral("<>:\"/\\|?*");
		for (QChar& c : t)
		{
			if (bad.contains(c) || c.unicode() < 32)
				c = QLatin1Char(' ');
		}
		t = t.simplified();
		if (!g.serial.isEmpty())
			t += QStringLiteral(" [%1]").arg(g.serial);
		return t + QLatin1Char('.') + QFileInfo(g.path).suffix().toLower();
	}

	bool SingleFileImage(const QString& path)
	{
		const QString ext = QFileInfo(path).suffix().toLower();
		return ext == QLatin1String("iso") || ext == QLatin1String("chd") || ext == QLatin1String("cso") ||
			   ext == QLatin1String("zso") || ext == QLatin1String("gz");
	}

	QTreeWidget* MakeTree(QWidget* parent, const QStringList& headers)
	{
		QTreeWidget* tree = new QTreeWidget(parent);
		tree->setHeaderLabels(headers);
		tree->setRootIsDecorated(false);
		tree->setAlternatingRowColors(true);
		tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
		for (int i = 1; i < headers.size(); i++)
			tree->header()->setSectionResizeMode(i, QHeaderView::ResizeToContents);
		return tree;
	}

	QStringList Checked(QTreeWidget* tree)
	{
		QStringList paths;
		for (int i = 0; i < tree->topLevelItemCount(); i++)
		{
			QTreeWidgetItem* item = tree->topLevelItem(i);
			if (item->checkState(0) == Qt::Checked)
				paths << item->data(0, Qt::UserRole).toString();
		}
		return paths;
	}
} // namespace

void LibraryCleanupDialog::Show(QWidget* parent, void (*rescan)())
{
	const std::vector<Game> games = Snapshot();

	QDialog dlg(parent);
	dlg.setWindowTitle(tr("Clean Up Library"));
	dlg.resize(860, 560);
	QVBoxLayout* root = new QVBoxLayout(&dlg);
	QTabWidget* tabs = new QTabWidget(&dlg);
	root->addWidget(tabs);

	// --- Shrink to CHD ---
	QWidget* chd_page = new QWidget(tabs);
	QVBoxLayout* chd_layout = new QVBoxLayout(chd_page);
	chd_layout->addWidget(new QLabel(tr("These discs are stored uncompressed. As CHD they usually take 30-60% less space and load "
										"faster from SD cards and USB drives. Games play the same."), chd_page));
	QTreeWidget* chd_tree = MakeTree(chd_page, {tr("Game"), tr("Size"), tr("File")});
	qint64 chd_total = 0;
	for (const Game& g : games)
	{
		QString source = g.path;
		const QString ext = QFileInfo(g.path).suffix().toLower();
		if (ext == QLatin1String("bin") || ext == QLatin1String("img"))
		{
			const QString cue = QFileInfo(g.path).dir().filePath(QFileInfo(g.path).completeBaseName() + QStringLiteral(".cue"));
			if (!QFile::exists(cue))
				continue; // a lone .bin without its .cue cannot be converted safely
			source = cue;
		}
		else if (ext != QLatin1String("iso"))
		{
			continue;
		}
		QTreeWidgetItem* item = new QTreeWidgetItem(chd_tree, {g.title, Size(g.size), QDir::toNativeSeparators(source)});
		item->setData(0, Qt::UserRole, source);
		item->setCheckState(0, Qt::Checked);
		chd_total += g.size;
	}
	chd_layout->addWidget(chd_tree, 1);
	QPushButton* chd_button = new QPushButton(tr("Convert Ticked to CHD..."), chd_page);
	chd_button->setEnabled(chd_tree->topLevelItemCount() > 0);
	chd_layout->addWidget(chd_button, 0, Qt::AlignRight);
	tabs->addTab(chd_page, tr("Shrink to CHD (%1)").arg(chd_tree->topLevelItemCount()));
	QObject::connect(chd_button, &QPushButton::clicked, &dlg, [&dlg, chd_tree]() {
		const QStringList files = Checked(chd_tree);
		if (files.isEmpty())
			return;
		if (ChdConvertDialog::chdmanPath().isEmpty())
		{
			QMessageBox::critical(&dlg, tr("Clean Up Library"), tr("chdman is missing; reinstall ArnaSX2 from its GitHub release."));
			return;
		}
		ChdConvertDialog* conv = new ChdConvertDialog(&dlg);
		conv->setAttribute(Qt::WA_DeleteOnClose);
		conv->addPaths(files);
		conv->open();
	});

	// --- Duplicates ---
	QWidget* dup_page = new QWidget(tabs);
	QVBoxLayout* dup_layout = new QVBoxLayout(dup_page);
	dup_layout->addWidget(new QLabel(tr("The same game (same serial and checksum) is in your library more than once. Tick the copies "
										"to remove; the first copy of each game is left unticked. Removed files go to the Recycle Bin."),
		dup_page));
	QTreeWidget* dup_tree = MakeTree(dup_page, {tr("Game"), tr("Size"), tr("File")});
	std::map<std::pair<QString, u32>, std::vector<const Game*>> groups;
	for (const Game& g : games)
	{
		if (!g.serial.isEmpty() && g.crc != 0)
			groups[{g.serial, g.crc}].push_back(&g);
	}
	int dup_count = 0;
	for (const auto& [key, list] : groups)
	{
		if (list.size() < 2)
			continue;
		for (size_t i = 0; i < list.size(); i++)
		{
			QTreeWidgetItem* item = new QTreeWidgetItem(dup_tree, {list[i]->title, Size(list[i]->size), QDir::toNativeSeparators(list[i]->path)});
			item->setData(0, Qt::UserRole, list[i]->path);
			item->setCheckState(0, i == 0 ? Qt::Unchecked : Qt::Checked);
			dup_count += (i > 0);
		}
	}
	dup_layout->addWidget(dup_tree, 1);
	QPushButton* dup_button = new QPushButton(tr("Move Ticked to Recycle Bin"), dup_page);
	dup_button->setEnabled(dup_count > 0);
	dup_layout->addWidget(dup_button, 0, Qt::AlignRight);
	tabs->addTab(dup_page, tr("Duplicates (%1)").arg(dup_count));
	QObject::connect(dup_button, &QPushButton::clicked, &dlg, [&dlg, dup_tree, rescan]() {
		const QStringList files = Checked(dup_tree);
		if (files.isEmpty() ||
			QMessageBox::question(&dlg, tr("Clean Up Library"), tr("Move %n file(s) to the Recycle Bin?", "", files.size())) != QMessageBox::Yes)
			return;
		int moved = 0;
		for (const QString& f : files)
			moved += QFile::moveToTrash(f) ? 1 : 0;
		QMessageBox::information(&dlg, tr("Clean Up Library"), tr("Moved %1 of %2 file(s) to the Recycle Bin.").arg(moved).arg(files.size()));
		if (moved > 0 && rescan)
			rescan();
		dlg.accept();
	});

	// --- File names ---
	QWidget* name_page = new QWidget(tabs);
	QVBoxLayout* name_layout = new QVBoxLayout(name_page);
	name_layout->addWidget(new QLabel(tr("These files are named differently from the game inside. Renaming them to the game's name "
										 "and serial makes them easy to find on your SD card. Play time, covers and saves are kept."),
		name_page));
	QTreeWidget* name_tree = MakeTree(name_page, {tr("New name"), tr("Current name")});
	for (const Game& g : games)
	{
		if (!SingleFileImage(g.path) || g.title.isEmpty())
			continue;
		const QString clean = CleanName(g);
		if (QFileInfo(g.path).fileName() == clean)
			continue;
		QTreeWidgetItem* item = new QTreeWidgetItem(name_tree, {clean, QFileInfo(g.path).fileName()});
		item->setData(0, Qt::UserRole, g.path);
		item->setData(1, Qt::UserRole, clean);
		item->setCheckState(0, Qt::Unchecked);
	}
	name_layout->addWidget(name_tree, 1);
	QPushButton* name_button = new QPushButton(tr("Rename Ticked"), name_page);
	name_button->setEnabled(name_tree->topLevelItemCount() > 0);
	name_layout->addWidget(name_button, 0, Qt::AlignRight);
	tabs->addTab(name_page, tr("File Names (%1)").arg(name_tree->topLevelItemCount()));
	QObject::connect(name_button, &QPushButton::clicked, &dlg, [&dlg, name_tree, rescan]() {
		int renamed = 0, tried = 0;
		for (int i = 0; i < name_tree->topLevelItemCount(); i++)
		{
			QTreeWidgetItem* item = name_tree->topLevelItem(i);
			if (item->checkState(0) != Qt::Checked)
				continue;
			tried++;
			const QString from = item->data(0, Qt::UserRole).toString();
			const QString to = QFileInfo(from).dir().filePath(item->data(1, Qt::UserRole).toString());
			if (!QFile::exists(to) && QFile::rename(from, to))
				renamed++;
		}
		if (tried == 0)
			return;
		QMessageBox::information(&dlg, tr("Clean Up Library"), tr("Renamed %1 of %2 file(s).").arg(renamed).arg(tried));
		if (renamed > 0 && rescan)
			rescan();
		dlg.accept();
	});

	QLabel* summary = new QLabel(tr("%1 games checked. Converting the ticked discs could save roughly %2.")
									 .arg(games.size())
									 .arg(Size(chd_total * 2 / 5)),
		&dlg);
	summary->setEnabled(false);
	root->addWidget(summary);
	QDialogButtonBox* close = new QDialogButtonBox(QDialogButtonBox::Close, &dlg);
	QObject::connect(close, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
	root->addWidget(close);
	dlg.exec();
}
