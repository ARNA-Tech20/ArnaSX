// SPDX-FileCopyrightText: 2026 ArnaSX2 (Ricky Azwan / ARNA-Tech20)
// SPDX-License-Identifier: GPL-3.0+

#include "ChdConvertDialog.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QRegularExpression>
#include <QtGui/QCloseEvent>
#include <QtWidgets/QAbstractItemView>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QFileDialog>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QListWidget>
#include <QtWidgets/QMessageBox>
#include <QtWidgets/QProgressBar>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

ChdConvertDialog::ChdConvertDialog(QWidget* parent)
	: QDialog(parent)
{
	setWindowTitle(tr("Convert to CHD"));
	setMinimumSize(560, 420);

	QLabel* intro = new QLabel(
		tr("CHD files are 30-60% smaller than ISO/BIN and play the same. Smaller games load into RAM more often, "
		   "so they run smoother from an SD card or USB drive. The new .chd is saved next to the original."),
		this);
	intro->setWordWrap(true);

	m_files = new QListWidget(this);
	m_files->setSelectionMode(QAbstractItemView::ExtendedSelection);

	m_add = new QPushButton(tr("Add Files..."), this);
	m_remove = new QPushButton(tr("Remove"), this);
	QHBoxLayout* list_buttons = new QHBoxLayout();
	list_buttons->addWidget(m_add);
	list_buttons->addWidget(m_remove);
	list_buttons->addStretch(1);

	m_delete_originals = new QCheckBox(tr("Delete the original files after a successful conversion"), this);
	m_delete_originals->setChecked(false);

	m_status = new QLabel(tr("Add .iso or .cue files to start."), this);
	m_status->setWordWrap(true);
	m_file_progress = new QProgressBar(this);
	m_file_progress->setRange(0, 1000);
	m_file_progress->setValue(0);
	m_total_progress = new QProgressBar(this);
	m_total_progress->setRange(0, 1);
	m_total_progress->setValue(0);
	m_total_progress->setFormat(tr("%v of %m files"));

	m_start = new QPushButton(tr("Convert"), this);
	m_start->setDefault(true);
	m_close = new QPushButton(tr("Close"), this);
	QHBoxLayout* buttons = new QHBoxLayout();
	buttons->addStretch(1);
	buttons->addWidget(m_start);
	buttons->addWidget(m_close);

	QVBoxLayout* root = new QVBoxLayout(this);
	root->setSpacing(10);
	root->addWidget(intro);
	root->addWidget(m_files, 1);
	root->addLayout(list_buttons);
	root->addWidget(m_delete_originals);
	root->addWidget(m_status);
	root->addWidget(m_file_progress);
	root->addWidget(m_total_progress);
	root->addLayout(buttons);

	connect(m_add, &QPushButton::clicked, this, &ChdConvertDialog::addFiles);
	connect(m_remove, &QPushButton::clicked, this, &ChdConvertDialog::removeSelected);
	connect(m_start, &QPushButton::clicked, this, [this]() {
		if (m_process)
			cancel();
		else
			startConversion();
	});
	connect(m_close, &QPushButton::clicked, this, &QDialog::close);

	if (chdmanPath().isEmpty())
	{
		m_status->setText(tr("chdman was not found next to ArnaSX2. Download the full ArnaSX2 zip from the Releases page."));
		m_start->setEnabled(false);
		m_add->setEnabled(false);
	}
}

ChdConvertDialog::~ChdConvertDialog()
{
	if (m_process)
	{
		m_process->kill();
		m_process->waitForFinished(3000);
	}
}

QString ChdConvertDialog::chdmanPath()
{
	const QDir dir(QCoreApplication::applicationDirPath());
#ifdef _WIN32
	const QString path = dir.filePath(QStringLiteral("chdman.exe"));
#else
	const QString path = dir.filePath(QStringLiteral("chdman"));
#endif
	return QFileInfo::exists(path) ? path : QString();
}

QString ChdConvertDialog::outputPathFor(const QString& input)
{
	const QFileInfo fi(input);
	return fi.dir().filePath(fi.completeBaseName() + QStringLiteral(".chd"));
}

void ChdConvertDialog::addFiles()
{
	const QStringList files = QFileDialog::getOpenFileNames(this, tr("Select Disc Images"), QString(),
		tr("Disc Images (*.iso *.cue *.gdi);;All Files (*.*)"));
	for (const QString& file : files)
	{
		if (m_files->findItems(QDir::toNativeSeparators(file), Qt::MatchExactly).isEmpty())
			m_files->addItem(QDir::toNativeSeparators(file));
	}
	if (!m_process)
		m_status->setText(tr("%n file(s) ready to convert.", "", m_files->count()));
}

void ChdConvertDialog::addPaths(const QStringList& files)
{
	for (const QString& file : files)
	{
		if (m_files->findItems(QDir::toNativeSeparators(file), Qt::MatchExactly).isEmpty())
			m_files->addItem(QDir::toNativeSeparators(file));
	}
	if (!m_process)
		m_status->setText(tr("%n file(s) ready to convert.", "", m_files->count()));
}

void ChdConvertDialog::removeSelected()
{
	if (m_process)
		return;
	qDeleteAll(m_files->selectedItems());
}

void ChdConvertDialog::setRunning(bool running)
{
	m_add->setEnabled(!running);
	m_remove->setEnabled(!running);
	m_delete_originals->setEnabled(!running);
	m_start->setText(running ? tr("Cancel") : tr("Convert"));
}

void ChdConvertDialog::startConversion()
{
	m_queue.clear();
	for (int i = 0; i < m_files->count(); i++)
		m_queue.append(QDir::fromNativeSeparators(m_files->item(i)->text()));
	if (m_queue.isEmpty())
		return;

	if (m_delete_originals->isChecked() &&
		QMessageBox::question(this, tr("Delete Originals"),
			tr("The original .iso / .bin files will be deleted after each successful conversion. Continue?")) !=
			QMessageBox::Yes)
	{
		return;
	}

	m_total = static_cast<int>(m_queue.size());
	m_done = 0;
	m_failed = 0;
	m_cancelled = false;
	m_total_progress->setRange(0, m_total);
	m_total_progress->setValue(0);
	setRunning(true);
	startNext();
}

void ChdConvertDialog::startNext()
{
	if (m_queue.isEmpty() || m_cancelled)
	{
		setRunning(false);
		m_file_progress->setValue(m_cancelled ? 0 : 1000);
		const int ok = m_done - m_failed;
		m_status->setText(m_cancelled ? tr("Cancelled. %1 converted, %2 failed.").arg(ok).arg(m_failed) :
										tr("Finished. %1 converted, %2 failed.").arg(ok).arg(m_failed));
		if (ok > 0)
			emit conversionsFinished();
		return;
	}

	m_current_input = m_queue.takeFirst();
	m_current_output = outputPathFor(m_current_input);
	m_output_buffer.clear();
	m_file_progress->setValue(0);

	if (QFileInfo::exists(m_current_output))
	{
		m_status->setText(tr("Skipped (already exists): %1").arg(QFileInfo(m_current_output).fileName()));
		m_done++;
		m_total_progress->setValue(m_done);
		startNext();
		return;
	}

	// PS2 DVD images use createdvd; CD images (CUE/BIN, GDI) use createcd.
	const QString ext = QFileInfo(m_current_input).suffix().toLower();
	const bool is_cd = (ext == QStringLiteral("cue") || ext == QStringLiteral("gdi"));
	const QStringList args = {is_cd ? QStringLiteral("createcd") : QStringLiteral("createdvd"), QStringLiteral("-i"),
		QDir::toNativeSeparators(m_current_input), QStringLiteral("-o"), QDir::toNativeSeparators(m_current_output)};

	m_status->setText(tr("Converting %1 (%2 of %3)...")
						  .arg(QFileInfo(m_current_input).fileName())
						  .arg(m_done + 1)
						  .arg(m_total));

	m_process = new QProcess(this);
	m_process->setProcessChannelMode(QProcess::MergedChannels);
	connect(m_process, &QProcess::readyReadStandardOutput, this, &ChdConvertDialog::onProcessOutput);
	connect(m_process, &QProcess::finished, this, &ChdConvertDialog::onProcessFinished);
	m_process->start(chdmanPath(), args);
}

void ChdConvertDialog::onProcessOutput()
{
	if (!m_process)
		return;

	m_output_buffer += QString::fromLocal8Bit(m_process->readAllStandardOutput());
	// chdman prints "Compressing, 42.3% complete... (ratio=55.1%)" with carriage returns.
	static const QRegularExpression re(QStringLiteral("([0-9]+(?:\\.[0-9]+)?)% complete"));
	QRegularExpressionMatchIterator it = re.globalMatch(m_output_buffer);
	double last = -1.0;
	while (it.hasNext())
		last = it.next().captured(1).toDouble();
	if (last >= 0.0)
		m_file_progress->setValue(static_cast<int>(last * 10.0));
	if (m_output_buffer.size() > 4096)
		m_output_buffer = m_output_buffer.right(1024);
}

void ChdConvertDialog::onProcessFinished(int exit_code, QProcess::ExitStatus status)
{
	const bool ok = (!m_cancelled && status == QProcess::NormalExit && exit_code == 0 && QFileInfo::exists(m_current_output));
	m_process->deleteLater();
	m_process = nullptr;

	m_done++;
	m_total_progress->setValue(m_done);

	if (!ok)
	{
		m_failed++;
		QFile::remove(m_current_output); // never leave a half-written .chd behind
		if (!m_cancelled)
			m_status->setText(tr("Failed: %1").arg(QFileInfo(m_current_input).fileName()));
	}
	else if (m_delete_originals->isChecked())
	{
		const QFileInfo in(m_current_input);
		if (in.suffix().compare(QStringLiteral("cue"), Qt::CaseInsensitive) == 0)
		{
			// Remove the .bin tracks the cue sheet references, then the cue itself.
			QFile cue(m_current_input);
			if (cue.open(QIODevice::ReadOnly | QIODevice::Text))
			{
				static const QRegularExpression file_re(QStringLiteral("FILE\\s+\"([^\"]+)\""));
				const QString text = QString::fromUtf8(cue.readAll());
				cue.close();
				QRegularExpressionMatchIterator it = file_re.globalMatch(text);
				while (it.hasNext())
					QFile::remove(in.dir().filePath(it.next().captured(1)));
			}
		}
		QFile::remove(m_current_input);
	}

	startNext();
}

void ChdConvertDialog::cancel()
{
	m_cancelled = true;
	m_queue.clear();
	if (m_process)
		m_process->kill();
}

void ChdConvertDialog::closeEvent(QCloseEvent* event)
{
	if (m_process)
	{
		if (QMessageBox::question(this, tr("Cancel Conversion"), tr("A conversion is running. Cancel it and close?")) !=
			QMessageBox::Yes)
		{
			event->ignore();
			return;
		}
		cancel();
	}
	QDialog::closeEvent(event);
}

#include "moc_ChdConvertDialog.cpp"
