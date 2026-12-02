// SPDX-FileCopyrightText: 2026 ArnaSX2 (Ricky Azwan / ARNA-Tech20)
// SPDX-License-Identifier: GPL-3.0+

#include "SaveImportAction.h"

#include "pcsx2/Config.h"
#include "pcsx2/Host.h"
#include "pcsx2/SIO/Memcard/ArnaSaveImport.h"
#include "pcsx2/VMManager.h"

#include "common/Error.h"
#include "common/FileSystem.h"
#include "common/Path.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtGui/QGuiApplication>
#include <QtWidgets/QApplication>
#include <QtWidgets/QFileDialog>
#include <QtWidgets/QInputDialog>
#include <QtWidgets/QMessageBox>

namespace
{
	QString tr(const char* text) { return QCoreApplication::translate("SaveImportAction", text); }

	QStringList ListCards()
	{
		QStringList cards;
		const QDir dir(QString::fromStdString(EmuFolders::MemoryCards));
		for (const QFileInfo& fi : dir.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name))
		{
			if (fi.isDir() || fi.suffix().compare(QStringLiteral("ps2"), Qt::CaseInsensitive) == 0)
				cards.append(fi.fileName());
		}
		return cards;
	}
} // namespace

void SaveImportAction::Run(QWidget* parent)
{
	if (VMManager::HasValidVM())
	{
		QMessageBox::information(parent, tr("Import PS2 Save"), tr("Close the running game first, then import the save."));
		return;
	}

	const QString save_path = QFileDialog::getOpenFileName(parent, tr("Select a PS2 Save"), QString(),
		tr("PS2 Saves (*.psu *.max *.cbs);;All Files (*.*)"));
	if (save_path.isEmpty())
		return;

	// Read and parse first, so a bad file is reported before asking anything else.
	std::optional<std::vector<u8>> bytes = FileSystem::ReadBinaryFile(save_path.toUtf8().constData());
	Error error;
	std::optional<ArnaSaveImport::SaveData> save;
	if (bytes.has_value())
		save = ArnaSaveImport::ParseSave(bytes.value(), &error);
	else
		Error::SetStringView(&error, "Could not read the save file.");
	if (!save.has_value())
	{
		QMessageBox::critical(parent, tr("Import PS2 Save"),
			tr("This file could not be read as a PS2 save:\n%1").arg(QString::fromStdString(error.GetDescription())));
		return;
	}

	const QStringList cards = ListCards();
	if (cards.isEmpty())
	{
		QMessageBox::information(parent, tr("Import PS2 Save"),
			tr("No memory cards found. Start any game once so ArnaSX2 creates one, then try again."));
		return;
	}
	const QString slot1 = QString::fromStdString(Host::GetBaseStringSettingValue("MemoryCards", "Slot1_Filename", "Mcd001.ps2"));
	bool ok = false;
	const QString card = QInputDialog::getItem(parent, tr("Import PS2 Save"),
		tr("Save \"%1\" (%2 files). Import it into which memory card?")
			.arg(QString::fromStdString(save->dir_name))
			.arg(save->files.size()),
		cards, std::max<qsizetype>(0, cards.indexOf(slot1)), false, &ok);
	if (!ok || card.isEmpty())
		return;

	const std::string card_path = Path::Combine(EmuFolders::MemoryCards, card.toStdString());

	QGuiApplication::setOverrideCursor(Qt::WaitCursor);
	const bool exists = ArnaSaveImport::CardHasSave(card_path, save->dir_name);
	QGuiApplication::restoreOverrideCursor();
	if (exists &&
		QMessageBox::question(parent, tr("Import PS2 Save"),
			tr("\"%1\" is already on %2. Replace it with the imported save?")
				.arg(QString::fromStdString(save->dir_name))
				.arg(card)) != QMessageBox::Yes)
	{
		return;
	}

	QGuiApplication::setOverrideCursor(Qt::WaitCursor);
	Error import_error;
	const bool imported = ArnaSaveImport::ImportIntoCard(card_path, save.value(), exists, &import_error);
	QGuiApplication::restoreOverrideCursor();

	if (!imported)
	{
		QMessageBox::critical(parent, tr("Import PS2 Save"),
			tr("The save was not imported:\n%1").arg(QString::fromStdString(import_error.GetDescription())));
		return;
	}

	const bool file_card = !FileSystem::DirectoryExists(card_path.c_str());
	QMessageBox::information(parent, tr("Import PS2 Save"),
		file_card ? tr("Imported \"%1\" into %2.\n\nThe previous card was kept as %2.bak.")
						.arg(QString::fromStdString(save->dir_name))
						.arg(card) :
					tr("Imported \"%1\" into %2.").arg(QString::fromStdString(save->dir_name)).arg(card));
}
