// SPDX-FileCopyrightText: 2026 ArnaSX2 (Ricky Azwan / ARNA-Tech20)
// SPDX-License-Identifier: GPL-3.0+

#include "PS1Window.h"

#include "QtHost.h"
#include "QtUtils.h"
#include "Tools/ProblemReport.h"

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
#include <QtGui/QContextMenuEvent>
#include <QtWidgets/QApplication>
#include <QtWidgets/QMenu>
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
	// Every disc of a multi-disc game, so Change Disc works; start on the disc that was picked.
	config.discs = ArnaPS1::FindDiscSet(config.game_path);
	if (config.discs.size() > 1)
	{
		const int wanted = ArnaPS1::DiscNumber(std::string(Path::GetFileName(config.game_path)));
		for (const std::string& d : config.discs)
		{
			if (ArnaPS1::DiscNumber(std::string(Path::GetFileName(d))) == wanted)
				config.game_path = d;
		}
		config.playlist_path = Path::ReplaceExtension(ResumeStatePath(serial, path), "m3u");
	}
	config.system_dir = EmuFolders::Bios;        // a PS1 BIOS (scph*.bin) here is used; otherwise the built-in one
	config.save_dir = EmuFolders::MemoryCards;   // pcsx-card1.mcd sits beside the PS2 cards and syncs with them
	config.state_path = ResumeStatePath(serial, path);
	config.resume = resume && FileSystem::FileExists(config.state_path.c_str());
	FileSystem::EnsureDirectoryExists(std::string(Path::GetDirectory(config.state_path)).c_str(), true);

	// Newer memory cards from the Android build (Google Drive sync folder) before the card opens.
	ArnaSaveSync::Pull();

	PS1Window* window = new PS1Window(serial, title);
	window->m_state_base = std::string(Path::ReplaceExtension(config.state_path, ""));
	if (!window->m_state_base.empty() && window->m_state_base.back() == '.')
		window->m_state_base.pop_back();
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
	const std::string picture = Host::GetBaseStringSettingValue("ArnaSX2", "PS1Picture", "smooth");
	if (Host::GetBaseBoolSettingValue("ArnaSX2", "PS1Stretch", false))
		target = QRectF(rect());
	else if (picture != "smooth")
	{
		// Sharp pixels: the largest whole-number scale that fits, so every PS1 pixel is the same size.
		const int k = std::max(1, std::min(width() / std::max(1, m_image.width()), height() / std::max(1, m_image.height())));
		if (k >= 2)
		{
			const qreal w = m_image.width() * k * (m_aspect / (static_cast<qreal>(m_image.width()) / m_image.height()));
			const qreal h = m_image.height() * k;
			if (w <= width())
				target = QRectF((width() - w) / 2.0, (height() - h) / 2.0, w, h);
		}
	}
	p.setRenderHint(QPainter::SmoothPixmapTransform, picture == "smooth");
	p.drawImage(target, m_image);
	if (picture == "scanlines")
	{
		// Dark line under every PS1 line, like an old CRT TV.
		const qreal step = target.height() / std::max(1, m_image.height());
		if (step >= 2.0)
		{
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(0, 0, 0, 90));
			for (qreal y = target.top() + step / 2.0; y < target.bottom(); y += step)
				p.drawRect(QRectF(target.left(), y, target.width(), step / 2.0));
		}
	}
	if (!m_osd.isEmpty() && m_osd_timer.isValid() && m_osd_timer.elapsed() < 2500)
	{
		QFont f = p.font();
		f.setPointSizeF(f.pointSizeF() * 1.3);
		f.setBold(true);
		p.setFont(f);
		const QRect box = p.fontMetrics().boundingRect(m_osd).adjusted(-14, -8, 14, 8).translated(20, 20 + p.fontMetrics().ascent());
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(0, 0, 0, 170));
		p.drawRoundedRect(box, 10, 10);
		p.setPen(Qt::white);
		p.drawText(box, Qt::AlignCenter, m_osd);
	}
	if (m_host.IsPaused())
	{
		p.setPen(Qt::white);
		p.drawText(rect().adjusted(0, 12, 0, 0), Qt::AlignHCenter | Qt::AlignTop,
			tr("Paused (P to continue, right-click for the menu)"));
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
				saveSlot();
				return;
			case Qt::Key_F2:
				m_slot = m_slot % 5 + 1;
				osd(tr("Save slot %1").arg(m_slot));
				return;
			case Qt::Key_F3:
				loadSlot();
				return;
			case Qt::Key_F4:
				if (m_host.DiscCount() > 1)
				{
					const int next = (m_host.CurrentDisc() + 1) % m_host.DiscCount();
					m_host.SwapDisc(next);
					osd(tr("Disc %1 of %2").arg(next + 1).arg(m_host.DiscCount()));
				}
				return;
			case Qt::Key_R:
				if (event->modifiers() & Qt::ControlModifier)
				{
					m_host.Reset();
					osd(tr("Reset"));
					return;
				}
				break;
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

std::string PS1Window::slotPath(int slot) const
{
	return m_state_base + ".slot" + std::to_string(slot);
}

void PS1Window::osd(const QString& text)
{
	m_osd = text;
	m_osd_timer.start();
	update();
	QTimer::singleShot(2600, this, [this]() { update(); });
}

void PS1Window::saveSlot()
{
	const int slot = m_slot;
	QPointer<PS1Window> self(this);
	m_host.SaveState(slotPath(slot), [self, slot](bool ok) {
		QMetaObject::invokeMethod(qApp, [self, slot, ok]() {
			if (self)
				self->osd(ok ? tr("Saved to slot %1").arg(slot) : tr("Could not save slot %1").arg(slot));
		});
	});
}

void PS1Window::loadSlot()
{
	const int slot = m_slot;
	if (!FileSystem::FileExists(slotPath(slot).c_str()))
	{
		osd(tr("Slot %1 is empty").arg(slot));
		return;
	}
	QPointer<PS1Window> self(this);
	m_host.LoadState(slotPath(slot), [self, slot](bool ok) {
		QMetaObject::invokeMethod(qApp, [self, slot, ok]() {
			if (self)
				self->osd(ok ? tr("Loaded slot %1").arg(slot) : tr("Could not load slot %1").arg(slot));
		});
	});
}

void PS1Window::contextMenuEvent(QContextMenuEvent* event)
{
	QMenu menu(this);
	QMenu* save = menu.addMenu(tr("Save State"));
	QMenu* load = menu.addMenu(tr("Load State"));
	for (int s = 1; s <= 5; s++)
	{
		const bool used = FileSystem::FileExists(slotPath(s).c_str());
		const QString label = tr("Slot %1%2").arg(s).arg(used ? QString() : tr(" (empty)"));
		save->addAction(label, this, [this, s]() { m_slot = s; saveSlot(); });
		QAction* l = load->addAction(label, this, [this, s]() { m_slot = s; loadSlot(); });
		l->setEnabled(used);
	}
	if (m_host.DiscCount() > 1)
	{
		QMenu* discs = menu.addMenu(tr("Change Disc"));
		for (int d = 0; d < m_host.DiscCount(); d++)
		{
			QAction* a = discs->addAction(tr("Disc %1").arg(d + 1), this, [this, d]() {
				m_host.SwapDisc(d);
				osd(tr("Disc %1 of %2").arg(d + 1).arg(m_host.DiscCount()));
			});
			a->setCheckable(true);
			a->setChecked(d == m_host.CurrentDisc());
		}
	}
	QMenu* picture = menu.addMenu(tr("Picture"));
	const std::string current = Host::GetBaseStringSettingValue("ArnaSX2", "PS1Picture", "smooth");
	for (const auto& [key, label] : {std::pair<const char*, QString>{"smooth", tr("Smooth")}, {"sharp", tr("Sharp Pixels")},
			 {"scanlines", tr("CRT Scanlines")}})
	{
		QAction* a = picture->addAction(label, this, [this, key = std::string(key)]() {
			Host::SetBaseStringSettingValue("ArnaSX2", "PS1Picture", key.c_str());
			Host::CommitBaseSettingChanges();
			update();
		});
		a->setCheckable(true);
		a->setChecked(current == key);
	}
	picture->addSeparator();
	QAction* stretch = picture->addAction(tr("Stretch to Window"), this, [this](bool on) {
		Host::SetBaseBoolSettingValue("ArnaSX2", "PS1Stretch", on);
		Host::CommitBaseSettingChanges();
		update();
	});
	stretch->setCheckable(true);
	stretch->setChecked(Host::GetBaseBoolSettingValue("ArnaSX2", "PS1Stretch", false));
	menu.addSeparator();
	menu.addAction(m_host.IsPaused() ? tr("Resume\tP") : tr("Pause\tP"), this, [this]() { m_host.SetPaused(!m_host.IsPaused()); update(); });
	menu.addAction(isFullScreen() ? tr("Leave Fullscreen\tF11") : tr("Fullscreen\tF11"), this,
		[this]() { isFullScreen() ? showNormal() : showFullScreen(); });
	menu.addAction(tr("Reset\tCtrl+R"), this, [this]() { m_host.Reset(); osd(tr("Reset")); });
	menu.addAction(tr("Report a Problem..."), this, [this]() {
		m_host.SetPaused(true);
		ProblemReport::Show(this, m_title, QString::fromStdString(m_serial));
		m_host.SetPaused(false);
	});
	menu.addSeparator();
	menu.addAction(tr("Save && Quit\tEsc"), this, &QWidget::close);
	menu.exec(event->globalPos());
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
