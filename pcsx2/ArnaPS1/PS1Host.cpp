// SPDX-FileCopyrightText: 2026 ArnaSX2 (Ricky Azwan / ARNA-Tech20)
// SPDX-License-Identifier: GPL-3.0+

#include "PS1Host.h"
#include "libretro.h"

#include <algorithm>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <future>
#include <regex>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace ArnaPS1
{
	namespace
	{
		Host::LogFn s_logger;

		void Log(int level, const char* fmt, ...)
		{
			char buf[1024];
			va_list ap;
			va_start(ap, fmt);
			std::vsnprintf(buf, sizeof(buf), fmt, ap);
			va_end(ap);
			if (s_logger)
				s_logger(level, buf);
			else
				std::fprintf(stderr, "[ArnaPS1] %s\n", buf);
		}

		constexpr unsigned DEVICE_DUALSHOCK = RETRO_DEVICE_SUBCLASS(RETRO_DEVICE_ANALOG, 1);
		constexpr size_t AUDIO_RING_FRAMES = 8192; // ~185 ms at 44.1 kHz

		std::string ToLower(std::string s)
		{
			std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			return s;
		}
	} // namespace

	Host* Host::s_active = nullptr;

	struct Host::DiskControl
	{
		retro_disk_control_ext_callback cb = {};
		bool ext = false;
	};

	namespace
	{
		const std::regex& DiscMarker()
		{
			static const std::regex re(R"((?:^|[^A-Za-z0-9])(?:disc|disk|cd)\s*[._-]?\s*(\d{1,2})(?![0-9]))", std::regex::icase);
			return re;
		}

		std::string StemOf(const std::string& name)
		{
			const size_t dot = name.find_last_of('.');
			return dot == std::string::npos ? name : name.substr(0, dot);
		}

		/// Lower-case name with the disc number taken out, or empty when the name has no disc number.
		std::string DiscFamily(const std::string& file_name)
		{
			const std::string stem = StemOf(file_name);
			if (!std::regex_search(stem, DiscMarker()))
				return {};
			std::string key;
			bool space = false;
			for (char ch : std::regex_replace(stem, DiscMarker(), " "))
			{
				if (std::isalnum(static_cast<unsigned char>(ch)))
				{
					if (space && !key.empty())
						key.push_back(' ');
					key.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
					space = false;
				}
				else
					space = true;
			}
			return key;
		}
	} // namespace

	int DiscNumber(const std::string& file_name)
	{
		std::smatch m;
		const std::string stem = StemOf(file_name);
		if (!std::regex_search(stem, m, DiscMarker()))
			return 0;
		return std::atoi(m[1].str().c_str());
	}

	std::vector<std::string> FindDiscSet(const std::string& path)
	{
		namespace fs = std::filesystem;
		const fs::path p = fs::path(reinterpret_cast<const char8_t*>(path.c_str()));
		auto u8 = [](const fs::path& x) { const auto s = x.u8string(); return std::string(s.begin(), s.end()); };
		const std::string family = DiscFamily(u8(p.filename()));
		if (family.empty())
			return {path};
		std::map<int, std::string> by_disc;
		std::error_code ec;
		for (const auto& e : fs::directory_iterator(p.parent_path(), ec))
		{
			if (!e.is_regular_file(ec))
				continue;
			const std::string name = u8(e.path().filename());
			const std::string ext = ToLower(name.substr(name.find_last_of('.') + 1));
			if (ext != "cue" && ext != "chd" && ext != "pbp" && ext != "iso" && ext != "bin" && ext != "img")
				continue;
			if (DiscFamily(name) != family)
				continue;
			const int n = DiscNumber(name);
			auto it = by_disc.find(n);
			// One file per disc: the .cue wins over its .bin, any image wins over nothing.
			if (it == by_disc.end() || ext == "cue")
				by_disc[n] = u8(e.path());
		}
		std::vector<std::string> out;
		for (auto& [n, f] : by_disc)
			out.push_back(f);
		return out.size() > 1 ? out : std::vector<std::string>{path};
	}

	void Host::SwapDisc(int index)
	{
		Command c{Command::Type::SwapDisc, {}, {}};
		c.index = index;
		Enqueue(std::move(c));
	}

	void Host::SetOption(const std::string& key, const std::string& value)
	{
		std::unique_lock lock(m_option_mutex);
		m_live_options[key] = value;
		m_options_changed = true;
	}

	struct Host::Core
	{
#ifdef _WIN32
		HMODULE lib = nullptr;
#else
		void* lib = nullptr;
#endif
		void (*set_environment)(retro_environment_t) = nullptr;
		void (*set_video_refresh)(retro_video_refresh_t) = nullptr;
		void (*set_audio_sample)(retro_audio_sample_t) = nullptr;
		void (*set_audio_sample_batch)(retro_audio_sample_batch_t) = nullptr;
		void (*set_input_poll)(retro_input_poll_t) = nullptr;
		void (*set_input_state)(retro_input_state_t) = nullptr;
		void (*init)() = nullptr;
		void (*deinit)() = nullptr;
		void (*get_system_info)(retro_system_info*) = nullptr;
		void (*get_system_av_info)(retro_system_av_info*) = nullptr;
		void (*set_controller_port_device)(unsigned, unsigned) = nullptr;
		void (*reset)() = nullptr;
		void (*run)() = nullptr;
		size_t (*serialize_size)() = nullptr;
		bool (*serialize)(void*, size_t) = nullptr;
		bool (*unserialize)(const void*, size_t) = nullptr;
		bool (*load_game)(const retro_game_info*) = nullptr;
		void (*unload_game)() = nullptr;
		bool inited = false;
		bool game_loaded = false;

		void* Sym(const char* name)
		{
#ifdef _WIN32
			return reinterpret_cast<void*>(GetProcAddress(lib, name));
#else
			return dlsym(lib, name);
#endif
		}

		bool Open(const std::string& path, std::string* error)
		{
#ifdef _WIN32
			const int len = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, nullptr, 0);
			std::wstring wpath(static_cast<size_t>(std::max(len, 1)), L'\0');
			MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, wpath.data(), len);
			lib = LoadLibraryW(wpath.c_str());
#else
			lib = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
#endif
			if (!lib)
			{
#ifdef _WIN32
				*error = "Could not load the PS1 engine (" + path + ").";
#else
				const char* why = dlerror();
				*error = "Could not load the PS1 engine: " + std::string(why ? why : path);
#endif
				return false;
			}
#define ARNA_SYM(field, name)                                                       \
	field = reinterpret_cast<decltype(field)>(Sym(name));                           \
	if (!field)                                                                     \
	{                                                                               \
		*error = std::string("The PS1 engine is missing ") + name + ".";            \
		return false;                                                               \
	}
			ARNA_SYM(set_environment, "retro_set_environment");
			ARNA_SYM(set_video_refresh, "retro_set_video_refresh");
			ARNA_SYM(set_audio_sample, "retro_set_audio_sample");
			ARNA_SYM(set_audio_sample_batch, "retro_set_audio_sample_batch");
			ARNA_SYM(set_input_poll, "retro_set_input_poll");
			ARNA_SYM(set_input_state, "retro_set_input_state");
			ARNA_SYM(init, "retro_init");
			ARNA_SYM(deinit, "retro_deinit");
			ARNA_SYM(get_system_info, "retro_get_system_info");
			ARNA_SYM(get_system_av_info, "retro_get_system_av_info");
			ARNA_SYM(set_controller_port_device, "retro_set_controller_port_device");
			ARNA_SYM(reset, "retro_reset");
			ARNA_SYM(run, "retro_run");
			ARNA_SYM(serialize_size, "retro_serialize_size");
			ARNA_SYM(serialize, "retro_serialize");
			ARNA_SYM(unserialize, "retro_unserialize");
			ARNA_SYM(load_game, "retro_load_game");
			ARNA_SYM(unload_game, "retro_unload_game");
#undef ARNA_SYM
			return true;
		}

		~Core()
		{
			if (game_loaded && unload_game)
				unload_game();
			if (inited && deinit)
				deinit();
			if (lib)
			{
#ifdef _WIN32
				FreeLibrary(lib);
#else
				dlclose(lib);
#endif
			}
		}
	};

	bool IsPS1Extension(const std::string& path)
	{
		const size_t dot = path.find_last_of('.');
		if (dot == std::string::npos)
			return false;
		const std::string ext = ToLower(path.substr(dot + 1));
		return ext == "cue" || ext == "bin" || ext == "img" || ext == "chd" || ext == "pbp" || ext == "iso" ||
			   ext == "m3u" || ext == "mdf" || ext == "toc" || ext == "cbn" || ext == "exe";
	}

	void Host::SetLogger(LogFn fn) { s_logger = std::move(fn); }

	Host::Host() { m_audio.resize(AUDIO_RING_FRAMES * 2); }

	Host::~Host() { Stop(); }

	bool Host::Start(const Config& config, std::string* error)
	{
		Stop();
		if (s_active)
		{
			*error = "A PS1 game is already running.";
			return false;
		}
		m_config = config;
		m_quit = false;
		m_paused = false;
		m_audio_read = m_audio_fill = 0;
		{
			std::unique_lock lock(m_frame_mutex);
			m_frame = Frame();
		}
		for (auto& b : m_buttons)
			b = 0;
		for (auto& port : m_sticks)
			for (auto& axis : port)
				axis = 0;

		std::promise<std::string> started;
		std::future<std::string> result = started.get_future();
		s_active = this;
		m_thread = std::thread(&Host::RunThread, this, config, &started);
		const std::string err = result.get();
		if (!err.empty())
		{
			m_thread.join();
			s_active = nullptr;
			*error = err;
			return false;
		}
		return true;
	}

	void Host::Stop()
	{
		if (!m_thread.joinable())
			return;
		m_quit = true;
		m_pause_cv.notify_all();
		m_thread.join();
		s_active = nullptr;
	}

	void Host::SetPaused(bool paused)
	{
		m_paused = paused;
		m_pause_cv.notify_all();
	}

	void Host::Reset() { Enqueue({Command::Type::Reset, {}, {}}); }
	void Host::SaveState(const std::string& path, std::function<void(bool)> done) { Enqueue({Command::Type::Save, path, std::move(done)}); }
	void Host::LoadState(const std::string& path, std::function<void(bool)> done) { Enqueue({Command::Type::Load, path, std::move(done)}); }

	void Host::Enqueue(Command cmd)
	{
		{
			std::unique_lock lock(m_cmd_mutex);
			m_commands.push_back(std::move(cmd));
		}
		m_pause_cv.notify_all();
	}

	void Host::SetButton(int port, int button, bool pressed)
	{
		if (port < 0 || port > 1 || button < 0 || button >= BUTTON_COUNT)
			return;
		if (pressed)
			m_buttons[port].fetch_or(1u << button);
		else
			m_buttons[port].fetch_and(~(1u << button));
	}

	void Host::SetStick(int port, int stick, float x, float y)
	{
		if (port < 0 || port > 1 || stick < 0 || stick > 1)
			return;
		auto conv = [](float v) { return static_cast<int32_t>(std::clamp(v, -1.0f, 1.0f) * 32767.0f); };
		m_sticks[port][stick * 2 + 0] = conv(x);
		m_sticks[port][stick * 2 + 1] = conv(y);
	}

	bool Host::GetFrame(Frame* out, uint64_t last_serial)
	{
		std::unique_lock lock(m_frame_mutex);
		if (m_frame.serial == last_serial || m_frame.width == 0)
			return false;
		*out = m_frame;
		return true;
	}

	std::string Host::GameTitle() const { return m_title; }

	void Host::ReadAudio(int16_t* out, size_t frames)
	{
		std::unique_lock lock(m_audio_mutex);
		const size_t have = std::min(frames, m_audio_fill);
		for (size_t i = 0; i < have; i++)
		{
			out[i * 2 + 0] = m_audio[m_audio_read * 2 + 0];
			out[i * 2 + 1] = m_audio[m_audio_read * 2 + 1];
			m_audio_read = (m_audio_read + 1) % AUDIO_RING_FRAMES;
		}
		m_audio_fill -= have;
		std::memset(out + have * 2, 0, (frames - have) * 2 * sizeof(int16_t));
	}

	size_t Host::AudioFramesAvailable()
	{
		std::unique_lock lock(m_audio_mutex);
		return m_audio_fill;
	}

	void Host::PushAudio(const int16_t* data, size_t frames)
	{
		if (m_fast_forward.load())
			return; // fast-forward plays silent rather than chipmunked
		std::unique_lock lock(m_audio_mutex);
		for (size_t i = 0; i < frames; i++)
		{
			if (m_audio_fill == AUDIO_RING_FRAMES)
			{
				// The reader fell behind: drop the oldest frame to keep latency bounded.
				m_audio_read = (m_audio_read + 1) % AUDIO_RING_FRAMES;
				m_audio_fill--;
			}
			const size_t write = (m_audio_read + m_audio_fill) % AUDIO_RING_FRAMES;
			m_audio[write * 2 + 0] = data[i * 2 + 0];
			m_audio[write * 2 + 1] = data[i * 2 + 1];
			m_audio_fill++;
		}
	}

	bool Host::DoSaveState(const std::string& path)
	{
		const size_t size = m_core->serialize_size();
		if (size == 0)
			return false;
		std::vector<uint8_t> data(size);
		if (!m_core->serialize(data.data(), size))
			return false;
		const std::string tmp = path + ".tmp";
		{
			std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
			if (!f.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(size)))
				return false;
		}
		std::remove(path.c_str());
		return std::rename(tmp.c_str(), path.c_str()) == 0;
	}

	bool Host::DoLoadState(const std::string& path)
	{
		std::ifstream f(path, std::ios::binary);
		if (!f)
			return false;
		std::vector<uint8_t> data((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
		return !data.empty() && m_core->unserialize(data.data(), data.size());
	}

	void Host::RunThread(Config config, std::promise<std::string>* started)
	{
		m_core = std::make_unique<Core>();
		m_disk = std::make_unique<DiskControl>();
		{
			std::unique_lock lock(m_option_mutex);
			m_live_options.clear();
			m_options_changed = false;
		}
		std::string error;
		if (!m_core->Open(config.core_path, &error))
		{
			m_core.reset();
			started->set_value(error);
			return;
		}

		m_core->set_environment(&Host::EnvCb);
		m_core->set_video_refresh(&Host::VideoCb);
		m_core->set_audio_sample(&Host::AudioSampleCb);
		m_core->set_audio_sample_batch(&Host::AudioBatchCb);
		m_core->set_input_poll(&Host::InputPollCb);
		m_core->set_input_state(&Host::InputStateCb);
		m_core->init();
		m_core->inited = true;

		retro_system_info sys = {};
		m_core->get_system_info(&sys);
		Log(1, "Engine: %s %s", sys.library_name ? sys.library_name : "?", sys.library_version ? sys.library_version : "");

		// A multi-disc game loads as a playlist of all its discs, starting on the one picked.
		std::string load_path = config.game_path;
		int initial_disc = 0;
		if (config.discs.size() > 1 && !config.playlist_path.empty())
		{
			std::ofstream m3u(config.playlist_path, std::ios::trunc);
			for (size_t i = 0; i < config.discs.size(); i++)
			{
				m3u << config.discs[i] << "\n";
				if (config.discs[i] == config.game_path)
					initial_disc = static_cast<int>(i);
			}
			if (m3u.good())
			{
				m3u.close();
				load_path = config.playlist_path;
				if (m_disk && m_disk->ext && m_disk->cb.set_initial_image)
					m_disk->cb.set_initial_image(static_cast<unsigned>(initial_disc), config.discs[initial_disc].c_str());
			}
		}

		retro_game_info game = {};
		game.path = load_path.c_str();
		std::vector<uint8_t> blob;
		if (!sys.need_fullpath)
		{
			std::ifstream f(config.game_path, std::ios::binary);
			blob.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
			game.data = blob.data();
			game.size = blob.size();
		}
		if (!m_core->load_game(&game))
		{
			m_core.reset();
			started->set_value("This PS1 game could not be loaded. Check that the .cue file and its .bin files are together.");
			return;
		}
		m_core->game_loaded = true;
		if (m_disk && m_disk->cb.get_num_images)
		{
			m_disc_count = std::max(1, static_cast<int>(m_disk->cb.get_num_images()));
			m_disc_index = m_disk->cb.get_image_index ? static_cast<int>(m_disk->cb.get_image_index()) : 0;
		}
		m_core->set_controller_port_device(0, DEVICE_DUALSHOCK);
		m_core->set_controller_port_device(1, DEVICE_DUALSHOCK);

		retro_system_av_info av = {};
		m_core->get_system_av_info(&av);
		m_fps = av.timing.fps > 1.0 ? av.timing.fps : 59.94;
		m_sample_rate = av.timing.sample_rate > 1.0 ? static_cast<int>(av.timing.sample_rate + 0.5) : 44100;
		m_aspect = av.geometry.aspect_ratio > 0.0f ? av.geometry.aspect_ratio : 4.0f / 3.0f;

		{
			const size_t slash = config.game_path.find_last_of("/\\");
			std::string name = config.game_path.substr(slash == std::string::npos ? 0 : slash + 1);
			const size_t dot = name.find_last_of('.');
			m_title = dot == std::string::npos ? name : name.substr(0, dot);
		}

		m_running = true;
		started->set_value({});

		bool resumed = false;
		using clock = std::chrono::steady_clock;
		auto next = clock::now();
		while (!m_quit.load())
		{
			std::vector<Command> commands;
			{
				std::unique_lock lock(m_cmd_mutex);
				commands.swap(m_commands);
			}
			for (Command& cmd : commands)
			{
				bool ok = true;
				switch (cmd.type)
				{
					case Command::Type::Save: ok = DoSaveState(cmd.path); break;
					case Command::Type::Load: ok = DoLoadState(cmd.path); break;
					case Command::Type::Reset: m_core->reset(); break;
					case Command::Type::SwapDisc:
						ok = m_disk && m_disk->cb.set_eject_state && m_disk->cb.set_image_index &&
							 m_disk->cb.set_eject_state(true) && m_disk->cb.set_image_index(static_cast<unsigned>(cmd.index)) &&
							 m_disk->cb.set_eject_state(false);
						if (ok)
							m_disc_index = cmd.index;
						Log(1, "Disc %d %s", cmd.index + 1, ok ? "inserted" : "could not be inserted");
						break;
				}
				if (cmd.done)
					cmd.done(ok);
			}

			if (m_paused.load())
			{
				std::unique_lock lock(m_cmd_mutex);
				m_pause_cv.wait_for(lock, std::chrono::milliseconds(50));
				next = clock::now();
				continue;
			}

			m_core->run();

			// The quick-resume state can only load once the core has run a frame.
			if (!resumed)
			{
				resumed = true;
				if (config.resume && !config.state_path.empty())
					Log(1, "Quick resume: %s", DoLoadState(config.state_path) ? "loaded" : "no state, starting fresh");
			}

			const double fps = m_fps.load();
			const auto frame_time = std::chrono::duration_cast<clock::duration>(
				std::chrono::duration<double>(1.0 / (m_fast_forward.load() ? fps * 3.0 : fps)));
			next += frame_time;
			const auto now = clock::now();
			if (next > now)
				std::this_thread::sleep_until(next);
			else if (now - next > std::chrono::milliseconds(200))
				next = now; // fell far behind (a slow frame or the window was dragged): don't race to catch up
		}

		if (!config.state_path.empty())
			Log(1, "Quick resume state %s", DoSaveState(config.state_path) ? "saved" : "NOT saved");
		m_running = false;
		m_core.reset(); // unload_game writes the memory card, then deinit
	}

	bool Host::EnvCb(unsigned cmd, void* data)
	{
		Host* h = s_active;
		if (!h)
			return false;
		switch (cmd)
		{
			case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
				*static_cast<const char**>(data) = h->m_config.system_dir.c_str();
				return true;
			case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
				*static_cast<const char**>(data) = h->m_config.save_dir.c_str();
				return true;
			case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
			{
				const auto fmt = *static_cast<const retro_pixel_format*>(data);
				if (fmt != RETRO_PIXEL_FORMAT_RGB565 && fmt != RETRO_PIXEL_FORMAT_XRGB8888 && fmt != RETRO_PIXEL_FORMAT_0RGB1555)
					return false;
				h->m_pixel_format = fmt;
				return true;
			}
			case RETRO_ENVIRONMENT_GET_VARIABLE:
			{
				auto* var = static_cast<retro_variable*>(data);
				if (!var->key)
					return false;
				static const std::map<std::string, std::string> defaults = {
					{"pcsx_rearmed_memcard1", "shared"}, // one PS1 card for every game, like a real console
					{"pcsx_rearmed_memcard2", "none"},
					{"pcsx_rearmed_bios", "auto"}, // a BIOS in system_dir if there is one, else the built-in HLE BIOS
					{"pcsx_rearmed_show_bios_bootlogo", "disabled"},
					{"pcsx_rearmed_rgb32_output", "enabled"},
					{"pcsx_rearmed_drc", "enabled"},
				};
				{
					std::unique_lock lock(h->m_option_mutex);
					if (auto live = h->m_live_options.find(var->key); live != h->m_live_options.end())
					{
						var->value = live->second.c_str(); // stable: entries are only replaced between frames
						return true;
					}
				}
				if (auto it = h->m_config.options.find(var->key); it != h->m_config.options.end())
					var->value = it->second.c_str();
				else if (auto def = defaults.find(var->key); def != defaults.end())
					var->value = def->second.c_str();
				else
					return false; // the core keeps its own default
				return true;
			}
			case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
				*static_cast<bool*>(data) = h->m_options_changed.exchange(false);
				return true;
			case RETRO_ENVIRONMENT_SET_DISK_CONTROL_EXT_INTERFACE:
				if (h->m_disk)
				{
					h->m_disk->cb = *static_cast<const retro_disk_control_ext_callback*>(data);
					h->m_disk->ext = true;
				}
				return true;
			case RETRO_ENVIRONMENT_SET_DISK_CONTROL_INTERFACE:
				if (h->m_disk && !h->m_disk->ext)
					std::memcpy(&h->m_disk->cb, data, sizeof(retro_disk_control_callback));
				return true;
			case RETRO_ENVIRONMENT_GET_DISK_CONTROL_INTERFACE_VERSION:
				*static_cast<unsigned*>(data) = 1;
				return true;
			case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION:
				*static_cast<unsigned*>(data) = 0; // legacy SET_VARIABLES is enough: we answer GET_VARIABLE ourselves
				return true;
			case RETRO_ENVIRONMENT_SET_VARIABLES:
			case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS:
			case RETRO_ENVIRONMENT_SET_CONTROLLER_INFO:
			case RETRO_ENVIRONMENT_SET_MEMORY_MAPS:
			case RETRO_ENVIRONMENT_SET_PERFORMANCE_LEVEL:
			case RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME:
			case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_DISPLAY:
			case RETRO_ENVIRONMENT_SET_SERIALIZATION_QUIRKS:
			case RETRO_ENVIRONMENT_SET_SUBSYSTEM_INFO:
				return true;
			case RETRO_ENVIRONMENT_GET_CAN_DUPE:
				*static_cast<bool*>(data) = true;
				return true;
			case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS:
				return true;
			case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
				static_cast<retro_log_callback*>(data)->log = reinterpret_cast<retro_log_printf_t>(&Host::LogCb);
				return true;
			case RETRO_ENVIRONMENT_GET_LANGUAGE:
				*static_cast<unsigned*>(data) = RETRO_LANGUAGE_ENGLISH;
				return true;
			case RETRO_ENVIRONMENT_SET_GEOMETRY:
			{
				const auto* geo = static_cast<const retro_game_geometry*>(data);
				if (geo->aspect_ratio > 0.0f)
					h->m_aspect = geo->aspect_ratio;
				return true;
			}
			case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO:
			{
				const auto* av = static_cast<const retro_system_av_info*>(data);
				if (av->timing.fps > 1.0)
					h->m_fps = av->timing.fps;
				if (av->timing.sample_rate > 1.0)
					h->m_sample_rate = static_cast<int>(av->timing.sample_rate + 0.5);
				if (av->geometry.aspect_ratio > 0.0f)
					h->m_aspect = av->geometry.aspect_ratio;
				return true;
			}
			default:
				return false;
		}
	}

	void Host::VideoCb(const void* data, unsigned width, unsigned height, size_t pitch)
	{
		Host* h = s_active;
		if (!h || !data || width == 0 || height == 0)
			return; // NULL = duplicate of the previous frame
		std::unique_lock lock(h->m_frame_mutex);
		Frame& f = h->m_frame;
		f.width = static_cast<int>(width);
		f.height = static_cast<int>(height);
		f.aspect = h->m_aspect;
		f.pixels.resize(static_cast<size_t>(width) * height);
		const auto* src = static_cast<const uint8_t*>(data);
		for (unsigned y = 0; y < height; y++)
		{
			uint32_t* out = f.pixels.data() + static_cast<size_t>(y) * width;
			const uint8_t* row = src + y * pitch;
			switch (h->m_pixel_format)
			{
				case RETRO_PIXEL_FORMAT_XRGB8888:
				{
					const auto* in = reinterpret_cast<const uint32_t*>(row);
					for (unsigned x = 0; x < width; x++)
						out[x] = 0xFF000000u | (in[x] & 0x00FFFFFFu);
					break;
				}
				case RETRO_PIXEL_FORMAT_RGB565:
				{
					const auto* in = reinterpret_cast<const uint16_t*>(row);
					for (unsigned x = 0; x < width; x++)
					{
						const uint32_t p = in[x];
						const uint32_t r = (p >> 11) & 0x1F, g = (p >> 5) & 0x3F, b = p & 0x1F;
						out[x] = 0xFF000000u | (((r << 3) | (r >> 2)) << 16) | (((g << 2) | (g >> 4)) << 8) | ((b << 3) | (b >> 2));
					}
					break;
				}
				default: // 0RGB1555
				{
					const auto* in = reinterpret_cast<const uint16_t*>(row);
					for (unsigned x = 0; x < width; x++)
					{
						const uint32_t p = in[x];
						const uint32_t r = (p >> 10) & 0x1F, g = (p >> 5) & 0x1F, b = p & 0x1F;
						out[x] = 0xFF000000u | (((r << 3) | (r >> 2)) << 16) | (((g << 3) | (g >> 2)) << 8) | ((b << 3) | (b >> 2));
					}
					break;
				}
			}
		}
		f.serial++;
	}

	void Host::AudioSampleCb(int16_t left, int16_t right)
	{
		if (Host* h = s_active)
		{
			const int16_t frame[2] = {left, right};
			h->PushAudio(frame, 1);
		}
	}

	size_t Host::AudioBatchCb(const int16_t* data, size_t frames)
	{
		if (Host* h = s_active)
			h->PushAudio(data, frames);
		return frames;
	}

	void Host::InputPollCb() {}

	int16_t Host::InputStateCb(unsigned port, unsigned device, unsigned index, unsigned id)
	{
		Host* h = s_active;
		if (!h || port > 1)
			return 0;
		const unsigned base = device & RETRO_DEVICE_MASK;
		if (base == RETRO_DEVICE_JOYPAD)
		{
			const uint32_t mask = h->m_buttons[port].load();
			if (id == RETRO_DEVICE_ID_JOYPAD_MASK)
				return static_cast<int16_t>(mask & 0xFFFF);
			return (id < BUTTON_COUNT && (mask & (1u << id))) ? 1 : 0;
		}
		if (base == RETRO_DEVICE_ANALOG && index <= RETRO_DEVICE_INDEX_ANALOG_RIGHT && id <= RETRO_DEVICE_ID_ANALOG_Y)
			return static_cast<int16_t>(h->m_sticks[port][index * 2 + id].load());
		return 0;
	}

	void Host::LogCb(int level, const char* fmt, ...)
	{
		char buf[1024];
		va_list ap;
		va_start(ap, fmt);
		std::vsnprintf(buf, sizeof(buf), fmt, ap);
		va_end(ap);
		size_t n = std::strlen(buf);
		while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r'))
			buf[--n] = 0;
		Log(level, "%s", buf);
	}
} // namespace ArnaPS1
