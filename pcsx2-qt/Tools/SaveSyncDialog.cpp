// SPDX-FileCopyrightText: 2026 ArnaSX2 (Ricky Azwan / ARNA-Tech20)
// SPDX-License-Identifier: GPL-3.0+

#include "SaveSyncDialog.h"

#include "pcsx2/ArnaSaveSync.h"
#include "pcsx2/Host.h"
#include "pcsx2/VMManager.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QStorageInfo>
#include <QtWidgets/QDialog>
#include <QtWidgets/QDialogButtonBox>
#include <QtWidgets/QFileDialog>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QMessageBox>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

namespace
{
	QString tr(const char* text) { return QCoreApplication::translate("SaveSyncDialog", text); }

	/// "<drive>/My Drive/ArnaSX2 Sync" when Google Drive for desktop is mounted, else empty.
	QString SuggestFolder()
	{
		for (const QStorageInfo& volume : QStorageInfo::mountedVolumes())
		{
			const QDir root(volume.rootPath());
			for (const QString& name : {QStringLiteral("My Drive"), QStringLiteral("Drive Saya")})
			{
				if (root.exists(name))
					return QDir::toNativeSeparators(root.filePath(name + QStringLiteral("/ArnaSX2 Sync")));
			}
		}
		return {};
	}
} // namespace

void SaveSyncDialog::Show(QWidget* parent)
{
	QDialog dlg(parent);
	dlg.setWindowTitle(tr("Save Sync (Google Drive)"));
	dlg.setMinimumWidth(560);
	QVBoxLayout* root = new QVBoxLayout(&dlg);

	QLabel* intro = new QLabel(tr(
		"Keeps your memory cards the same on this PC and the ArnaSX2 Android app.<br><br>"
		"1. Install <b>Google Drive for desktop</b> and sign in with the same Google account as on your tablet.<br>"
		"2. Pick the <b>ArnaSX2 Sync</b> folder inside <b>My Drive</b> below.<br>"
		"3. On Android: Memory Cards → ☁ → Connect Google Drive.<br><br>"
		"Cards are copied in before a game starts and out after it closes. The newer card wins; "
		"a replaced card is kept as <i>.syncbak</i>. Save states are not synced (they only load in the same emulator version)."),
		&dlg);
	intro->setWordWrap(true);
	root->addWidget(intro);

	QHBoxLayout* row = new QHBoxLayout();
	QLineEdit* folder = new QLineEdit(QString::fromStdString(ArnaSaveSync::GetFolder()), &dlg);
	folder->setPlaceholderText(tr("Sync is off"));
	QPushButton* browse = new QPushButton(tr("Browse..."), &dlg);
	row->addWidget(folder, 1);
	row->addWidget(browse);
	root->addLayout(row);

	QLabel* last = new QLabel(&dlg);
	last->setEnabled(false);
	auto refresh_last = [last]() {
		const std::string s = ArnaSaveSync::LastSummary();
		last->setText(s.empty() ? QString() : tr("Last sync: %1").arg(QString::fromStdString(s)));
	};
	refresh_last();
	root->addWidget(last);

	if (folder->text().isEmpty())
		folder->setText(SuggestFolder());

	QObject::connect(browse, &QPushButton::clicked, &dlg, [&dlg, folder]() {
		const QString dir = QFileDialog::getExistingDirectory(&dlg, tr("Choose the sync folder"),
			folder->text().isEmpty() ? QDir::homePath() : folder->text());
		if (!dir.isEmpty())
			folder->setText(QDir::toNativeSeparators(dir));
	});

	QDialogButtonBox* buttons = new QDialogButtonBox(&dlg);
	QPushButton* save = buttons->addButton(tr("Save && Sync Now"), QDialogButtonBox::AcceptRole);
	QPushButton* off = buttons->addButton(tr("Turn Off"), QDialogButtonBox::DestructiveRole);
	buttons->addButton(QDialogButtonBox::Close);
	root->addWidget(buttons);

	QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
	QObject::connect(off, &QPushButton::clicked, &dlg, [&dlg]() {
		Host::RemoveBaseSettingValue("ArnaSX2", "SyncFolder");
		Host::CommitBaseSettingChanges();
		dlg.accept();
	});
	QObject::connect(save, &QPushButton::clicked, &dlg, [&dlg, folder, refresh_last]() {
		const QString path = folder->text().trimmed();
		if (path.isEmpty())
			return;
		if (!QDir().mkpath(path))
		{
			QMessageBox::critical(&dlg, tr("Save Sync"), tr("Could not create %1.").arg(path));
			return;
		}
		Host::SetBaseStringSettingValue("ArnaSX2", "SyncFolder", QDir::toNativeSeparators(path).toUtf8().constData());
		Host::CommitBaseSettingChanges();
		if (VMManager::HasValidVM())
		{
			QMessageBox::information(&dlg, tr("Save Sync"), tr("Saved. Cards will sync when the running game closes."));
			return;
		}
		// Both ways now: newer cards from Android in, then anything newer here out.
		const ArnaSaveSync::Result in = ArnaSaveSync::Pull();
		const ArnaSaveSync::Result out = ArnaSaveSync::Push();
		refresh_last();
		const std::string error = !in.error.empty() ? in.error : out.error;
		if (!error.empty())
			QMessageBox::warning(&dlg, tr("Save Sync"), QString::fromStdString(error));
		else
			QMessageBox::information(&dlg, tr("Save Sync"),
				tr("Synced: %1 card(s) in, %2 card(s) out.").arg(in.pulled).arg(out.pushed));
	});
	dlg.exec();
}
