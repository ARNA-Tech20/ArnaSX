// SPDX-FileCopyrightText: 2026 ArnaSX2 (Ricky Azwan / ARNA-Tech20)
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include "pcsx2/ArnaPS1/PS1Host.h"

#include <QtCore/QElapsedTimer>
#include <QtGui/QImage>
#include <QtWidgets/QWidget>

#include <atomic>
#include <memory>
#include <string>
#include <thread>

class AudioStream;
class QTimer;

/// ArnaSX2 PS1 mode on Windows/Linux: one window running a PS1 game through ArnaPS1::Host.
/// Pad 1 uses the same controller mapping as PS2 games (Settings > Controllers > Port 1).
class PS1Window final : public QWidget
{
public:
	/// Starts @p path (a PS1 disc image). @p resume continues from the state saved when it was last closed.
	/// Returns false (after telling the user why) when it cannot start.
	static bool Launch(QWidget* parent, const std::string& path, const std::string& serial, const QString& title, bool resume);
	static bool IsOpen();
	static void BringToFront();

	/// The quick-resume state file for a PS1 game, and whether it exists.
	static std::string ResumeStatePath(const std::string& serial, const std::string& path);
	static bool HasResumeState(const std::string& serial, const std::string& path);

	~PS1Window() override;

protected:
	void paintEvent(QPaintEvent* event) override;
	void keyPressEvent(QKeyEvent* event) override;
	void keyReleaseEvent(QKeyEvent* event) override;
	void mouseDoubleClickEvent(QMouseEvent* event) override;
	void contextMenuEvent(QContextMenuEvent* event) override;
	void closeEvent(QCloseEvent* event) override;
	void changeEvent(QEvent* event) override;

private:
	PS1Window(std::string serial, const QString& title);
	bool start(const ArnaPS1::Config& config, QString* error);
	void onTick();
	void pollPad();
	void audioThread();
	void forwardKey(QKeyEvent* event, bool pressed);
	std::string slotPath(int slot) const;
	void saveSlot();
	void loadSlot();
	void osd(const QString& text);

	ArnaPS1::Host m_host;
	std::string m_serial;
	QTimer* m_timer = nullptr;
	QImage m_image;
	uint64_t m_frame_serial = 0;
	float m_aspect = 4.0f / 3.0f;

	std::unique_ptr<AudioStream> m_audio;
	std::thread m_audio_thread;
	std::atomic<bool> m_audio_quit{false};

	QElapsedTimer m_played;
	QString m_title;
	std::string m_state_base; // .../PS1/<game>, slot files add ".slotN"
	int m_slot = 1;
	QString m_osd;
	QElapsedTimer m_osd_timer;
};
