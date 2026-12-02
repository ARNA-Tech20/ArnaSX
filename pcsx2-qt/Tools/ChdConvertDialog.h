// SPDX-FileCopyrightText: 2026 ArnaSX2 (Ricky Azwan / ARNA-Tech20)
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include <QtCore/QProcess>
#include <QtCore/QStringList>
#include <QtWidgets/QDialog>

class QCheckBox;
class QLabel;
class QListWidget;
class QProgressBar;
class QPushButton;

/// ArnaSX2: converts ISO / CUE+BIN disc images to CHD with the bundled MAME chdman.
/// CHD files are 30-60% smaller, so more games fit in RAM (precache) and less is read from SD/USB storage.
/// Needs proper testing with multi-track CUE sheets and very large DVD9 images.
class ChdConvertDialog final : public QDialog
{
	Q_OBJECT

public:
	explicit ChdConvertDialog(QWidget* parent = nullptr);
	~ChdConvertDialog() override;

	/// Path to chdman next to the executable, or empty if it is not bundled.
	static QString chdmanPath();

	/// Queues files picked elsewhere (Library Cleanup).
	void addPaths(const QStringList& files);

Q_SIGNALS:
	/// Emitted after at least one file converted, so the game list can rescan.
	void conversionsFinished();

protected:
	void closeEvent(QCloseEvent* event) override;

private:
	void addFiles();
	void removeSelected();
	void startConversion();
	void startNext();
	void onProcessOutput();
	void onProcessFinished(int exit_code, QProcess::ExitStatus status);
	void cancel();
	void setRunning(bool running);
	static QString outputPathFor(const QString& input);

	QListWidget* m_files = nullptr;
	QLabel* m_status = nullptr;
	QProgressBar* m_file_progress = nullptr;
	QProgressBar* m_total_progress = nullptr;
	QCheckBox* m_delete_originals = nullptr;
	QPushButton* m_add = nullptr;
	QPushButton* m_remove = nullptr;
	QPushButton* m_start = nullptr;
	QPushButton* m_close = nullptr;

	QProcess* m_process = nullptr;
	QStringList m_queue;
	QString m_current_input;
	QString m_current_output;
	QString m_output_buffer;
	int m_done = 0;
	int m_failed = 0;
	int m_total = 0;
	bool m_cancelled = false;
};
