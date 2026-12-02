// SPDX-FileCopyrightText: 2026 ArnaSX2 (Ricky Azwan / ARNA-Tech20)
// SPDX-License-Identifier: GPL-3.0+

#include "PS1Window.h"

#include "QtHost.h"
#include "QtUtils.h"

#include "pcsx2/ArnaSaveSync.h"
#include "pcsx2/Config.h"
#include "pcsx2/GameList.h"
#include "pcsx2/Host.h"
#include "pcsx2/Host/AudioStream.h"
#include "pcsx2/Input/InputManager.h"
#include "pcsx2/SIO/Pad/Pad.h"
#include "pcsx2/SIO/Pad/PadBase.h"
#include "pcsx2/SIO/Pad/PadDualshock2.h"
#include "pcsx2/VMManager.h"

#include "common/Console.h"
#include "common/Error.h"
#include "common/FileSystem.h"
#include "common/Path.h"
#include "common/StringUtil.h"

#include <QtCore/QCoreApplication>
#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtGui/QCloseEvent>
#include <QtGui/QKeyEvent>
#include <QtGui/QPainter>
#include <QtWidgets/QMessageBox>

#include <chrono>
#include <cstring>
#include <ctime>
#include <vector>

namespace
{
	QPointer<PS1Window> s_window;

	QString tr(const char* text) { return QCoreApplication::translate("PS1Window", text); }

	std::string CorePath()
	{
#ifdef _WIN32
		static constexpr const char* name = "pcsx_rearmed_libretro.dll";
#elif defined(__APPLE__)
		static constexpr const char* name = "pcsx_rearmed_libretro.dylib";
#else
		static constexpr const char* name = "pcsx_rearmed_libretro.so";
#endif
		return Path::Combine(Path::Combine(EmuFolders::AppRoot, "ps1"), name);
	}

	/// A .bin with a .cue next to it plays through the .cue, so CD audio tracks are found too.
	std::string PreferCue(const std::string& path)
	{
		if (!StringUtil::EndsWithNoCase(path, ".bin") && !StringUtil::EndsWithNoCase(path, ".img"))
			return path;
		const std::string same_stem = std::string(Path::ReplaceExtension(path, "cue"));
		if (FileSystem::FileExists(same_stem.c_str()))
			return same_stem;
		const std::string bin_name(Path::GetFileName(path));
		const QDir dir(QString::fromStdString(std::string(Path::GetDirectory(path))));
		for (const QFileInfo& cue : dir.entryInfoList({QStringLiteral("*.cue")}, QDir::Files))
		{
			const std::optional<std::string> text = FileSystem::ReadFileToString(cue.absoluteFilePath().toUtf8().constData());
			if (text.has_value() && StringUtil::toLower(text.value()).find(StringUtil::toLower(bin_name)) != std::string::npos)
				return cue.absoluteFilePath().toStdString();
		}
		return path;
	}

	constexpr std::pair<int, int> PAD_MAP[] = {
		{PadDualshock2::Inputs::PAD_CROSS, ArnaPS1::CROSS},
		{PadDualshock2::Inputs::PAD_CIRCLE, ArnaPS1::CIRCLE},
		{PadDualshock2::Inputs::PAD_SQUARE, ArnaPS1::SQUARE},
		{PadDualshock2::Inputs::PAD_TRIANGLE, ArnaPS1::TRIANGLE},
		{PadDualshock2::Inputs::PAD_UP, ArnaPS1::UP},
		{PadDualshock2::Inputs::PAD_DOWN, ArnaPS1::DOWN},
		{PadDualshock2::Inputs::PAD_LEFT, ArnaPS1::LEFT},
		{PadDualshock2::Inputs::PAD_RIGHT, ArnaPS1::RIGHT},
		{PadDualshock2::Inputs::PAD_L1, ArnaPS1::L1},
		{PadDualshock2::Inputs::PAD_R1, ArnaPS1::R1},
		{PadDualshock2::Inputs::PAD_L2, ArnaPS1::L2},
		{PadDualshock2::Inputs::PAD_R2, ArnaPS1::R2},
		{PadDualshock2::Inputs::PAD_L3, ArnaPS1::L3},
		{PadDualshock2::Inputs::PAD_R3, ArnaPS1::R3},
		{PadDualshock2::Inputs::PAD_SELECT, ArnaPS1::SELECT},
		{PadDualshock2::Inputs::PAD_START, ArnaPS1::START},
	};
} // namespace

std::string PS1Window::ResumeStatePath(const std::string& serial, const std::string& path)
{
	std::string key = serial.empty() ? std::string(Path::GetFileTitle(path)) : serial;
	for (char& c : key)
	{
		if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|')
			c = '_';
	}
	return Path::Combine(Path::Combine(EmuFolders::Savestates, "PS1"), key + ".resume");
}

bool PS1Window::HasResumeState(const std::string& serial, const std::string& path)
{
	return FileSystem::FileExists(ResumeStatePath(serial, path).c_str());
}

bool PS1Window::IsOpen() { return !s_window.isNull(); }

void PS1Window::BringToFront()
{
	if (s_window)
	{
		s_window->showNormal();
		s_window->raise();
		s_window->activateWindow();
	}
}

bool PS1Window::Launch(QWidget* parent, const std::string& path, const std::string& serial, const QString& title, bool resume)
{
	if (s_window)
	{
		BringToFront();
		return false;
	}
	if (VMManager::HasValidVM())
	{
		QMessageBox::information(parent, tr("PS1"), tr("Close the PS2 game first, then start the PS1 game."));
		return false;
	}
	const std::string core = CorePath();
	if (!FileSystem::FileExists(core.c_str()))
	{
		QMessageBox::critical(parent, tr("PS1"),
			tr("The PS1 engine is missing:\n%1\n\nReinstall ArnaSX2 from its GitHub release to get it back.")
				.arg(QString::fromStdString(core)));
		return false;
	}

	ArnaPS1::Config config;
	config.core_path = core;
	config.game_path = PreferCue(path);
	config.system_dir = EmuFolders::Bios;        // a PS1 BIOS (scph*.bin) here is used; otherwise the built-in one
	config.save_dir = EmuFolders::MemoryCards;   // pcsx-card1.mcd sits beside the PS2 cards and syncs with them
	config.state_path = ResumeStatePath(serial, path);
	config.resume = resume && FileSystem::FileExists(config.state_path.c_str());
	FileSystem::EnsureDirectoryExists(std::string(Path::GetDirectory(config.state_path)).c_str(), true);

	// Newer memory cards from the Android build (Google Drive sync folder) before the card opens.
	ArnaSaveSync::Pull();

	PS1Window* window = new PS1Window(serial, title);
	QString error;
	if (!window->start(config, &error))
	{
		delete window;
		QMessageBox::critical(parent, tr("PS1"), error);
		return false;
	}
	s_window = window;
	window->show();
	window->activateWindow();
	return true;
}

PS1Window::PS1Window(std::string serial, const QString& title)
	: QWidget(nullptr)
	, m_serial(std::move(serial))
	, m_title(title)
{
	setAttribute(Qt::WA_DeleteOnClose);
	setAttribute(Qt::WA_OpaquePaintEvent);
	setWindowTitle(tr("%1 — ArnaSX2 PS1").arg(title));
	setWindowIcon(QtHost::GetAppIcon());
	setFocusPolicy(Qt::StrongFocus);
	resize(960, 720);
	setMinimumSize(320, 240);

	m_timer = new QTimer(this);
	m_timer->setTimerType(Qt::PreciseTimer);
	connect(m_timer, &QTimer::timeout, this, &PS1Window::onTick);
}

bool PS1Window::start(const ArnaPS1::Config& config, QString* error)
{
	ArnaPS1::Host::SetLogger([](int level, const char* msg) {
		if (level >= 3)
			Console.Error("(PS1) %s", msg);
		else if (level == 2)
			Console.Warning("(PS1) %s", msg);
		else
			Console.WriteLn("(PS1) %s", msg);
	});

	std::string err;
	if (!m_host.Start(config, &err))
	{
		*error = QString::fromStdString(err);
		return false;
	}

	Error audio_error;
	m_audio = AudioStream::CreateStream(EmuConfig.SPU2.Backend, static_cast<u32>(m_host.SampleRate()),
		EmuConfig.SPU2.StreamParameters, EmuConfig.SPU2.DriverName.c_str(), EmuConfig.SPU2.DeviceName.c_str(), false, &audio_error);
	if (!m_audio)
	{
		Console.Warning("(PS1) No audio: %s", audio_error.GetDescription().c_str());
	}
	else
	{
		m_audio->SetOutputVolume(EmuConfig.SPU2.StandardVolume);
		m_audio_thread = std::thread(&PS1Window::audioThread, this);
	}

	// Controllers are read through PS2 Port 1's mapping; poll them quickly while PS1 runs.
	QMetaObject::invokeMethod(g_emu_thread, [] { g_emu_thread->setFastControllerPolling(true); }, Qt::QueuedConnection);

	m_played.start();
	m_timer->start(8);
	return true;
}

PS1Window::~PS1Window()
{
	m_timer->stop();
	m_host.Stop(); // writes the quick-resume state and the memory card
	ArnaSaveSync::Push();
	m_audio_quit = true;
	if (m_audio_thread.joinable())
		m_audio_thread.join();
	m_audio.reset();
	if (g_emu_thread)
		QMetaObject::invokeMethod(g_emu_thread, [] { g_emu_thread->setFastControllerPolling(false); }, Qt::QueuedConnection);

	// Play time and "last played" for the library, statistics and spotlight.
	const qint64 seconds = m_played.isValid() ? m_played.elapsed() / 1000 : 0;
	if (!m_serial.empty() && seconds > 0)
		GameList::AddPlayedTimeForSerial(m_serial, std::time(nullptr), static_cast<std::time_t>(seconds));
}

void PS1Window::audioThread()
{
	using AS = AudioStream;
	std::vector<int16_t> in(AS::CHUNK_SIZE * 2);
	std::vector<AS::SampleType> out(AS::CHUNK_SIZE * 2);
	while (!m_audio_quit.load())
	{
		const u32 space = m_audio->GetBufferSize() - m_audio->GetBufferedFramesRelaxed();
		if (m_host.AudioFramesAvailable() < AS::CHUNK_SIZE || space <= AS::CHUNK_SIZE * 2)
		{
			std::this_thread::sleep_for(std::chrono::milliseconds(2));
			continue;
		}
		m_host.ReadAudio(in.data(), AS::CHUNK_SIZE);
		for (size_t i = 0; i < in.size(); i++)
			out[i] = static_cast<float>(in[i]) * (1.0f / 32768.0f);
		m_audio->WriteChunk(out.data());
	}
}

void PS1Window::onTick()
{
	pollPad();

	ArnaPS1::Frame frame;
	if (!m_host.GetFrame(&frame, m_frame_serial))
		return;
	m_frame_serial = frame.serial;
	m_aspect = frame.aspect;
	if (m_image.width() != frame.width || m_image.height() != frame.height)
		m_image = QImage(frame.width, frame.height, QImage::Format_RGB32);
	std::memcpy(m_image.bits(), frame.pixels.data(), frame.pixels.size() * sizeof(uint32_t));
	update();
}

void PS1Window::pollPad()
{
	PadBase* pad = Pad::GetPad(0);
	if (!pad || pad->GetType() == Pad::ControllerType::NotConnected)
		return;
	for (const auto& [ps2, ps1] : PAD_MAP)
		m_host.SetButton(0, ps1, pad->GetRawInput(static_cast<u32>(ps2)) > 0);
	const auto [lx, ly] = pad->GetRawLeftAnalog();
	const auto [rx, ry] = pad->GetRawRightAnalog();
	auto axis = [](u8 v) { return (static_cast<float>(v) - 127.5f) / 127.5f; };
	m_host.SetStick(0, 0, axis(lx), axis(ly));
	m_host.SetStick(0, 1, axis(rx), axis(ry));
}

void PS1Window::paintEvent(QPaintEvent*)
{
	QPainter p(this);
	p.fillRect(rect(), Qt::black);
	if (m_image.isNull())
		return;
	QRectF target(rect());
	const qreal widget_aspect = target.width() / std::max<qreal>(1.0, target.height());
	if (widget_aspect > m_aspect)
	{
		const qreal w = target.height() * m_aspect;
		target = QRectF((width() - w) / 2.0, 0, w, height());
	}
	else
	{
		const qreal h = target.width() / m_aspect;
		target = QRectF(0, (height() - h) / 2.0, width(), h);
	}
	p.setRenderHint(QPainter::SmoothPixmapTransform);
	p.drawImage(target, m_image);
	if (m_host.IsPaused())
	{
		p.setPen(Qt::white);
		p.drawText(rect().adjusted(0, 12, 0, 0), Qt::AlignHCenter | Qt::AlignTop, tr("Paused (P to continue)"));
	}
}

void PS1Window::forwardKey(QKeyEvent* event, bool pressed)
{
	if (event->isAutoRepeat())
		return;
	const u32 key = QtUtils::KeyEventToCode(event);
	Host::RunOnCPUThread([key, pressed]() {
		InputManager::InvokeEvents(InputManager::MakeHostKeyboardKey(key), static_cast<float>(pressed));
	});
}

void PS1Window::keyPressEvent(QKeyEvent* event)
{
	if (!event->isAutoRepeat())
	{
		switch (event->key())
		{
			case Qt::Key_Escape:
				close();
				return;
			case Qt::Key_F11:
				isFullScreen() ? showNormal() : showFullScreen();
				return;
			case Qt::Key_P:
				m_host.SetPaused(!m_host.IsPaused());
				update();
				return;
			case Qt::Key_Tab:
				m_host.SetFastForward(true);
				return;
			case Qt::Key_F1:
				m_host.Reset();
				return;
			default:
				break;
		}
	}
	forwardKey(event, true);
}

void PS1Window::keyReleaseEvent(QKeyEvent* event)
{
	if (event->key() == Qt::Key_Tab && !event->isAutoRepeat())
	{
		m_host.SetFastForward(false);
		return;
	}
	forwardKey(event, false);
}

void PS1Window::mouseDoubleClickEvent(QMouseEvent*)
{
	isFullScreen() ? showNormal() : showFullScreen();
}

void PS1Window::changeEvent(QEvent* event)
{
	// Minimised: pause, like a PS2 game does when its window is hidden.
	if (event->type() == QEvent::WindowStateChange)
		m_host.SetPaused(isMinimized());
	QWidget::changeEvent(event);
}

void PS1Window::closeEvent(QCloseEvent* event)
{
	event->accept();
}
