// SPDX-FileCopyrightText: 2026 ArnaSX2 (Ricky Azwan / ARNA-Tech20)
// SPDX-License-Identifier: GPL-3.0+

#pragma once

// ArnaSX2 PS1 mode: a small libretro host that runs a PS1 engine (PCSX-ReARMed, GPL-2.0-or-later,
// shipped next to ArnaSX2 as a separate library) inside ArnaSX2's own windows. Plain C++ with no
// PCSX2 or UI dependencies, so the Windows (Qt) and Android (JNI) front ends share it.
//
// Threading: Start() creates the run thread, which owns every call into the core. The front end
// reads frames and audio and writes input from its own threads through the thread-safe accessors.

#include <atomic>
#include <condition_variable>
#include <future>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace ArnaPS1
{
	/// PS1 pad buttons, numbered as libretro's RETRO_DEVICE_ID_JOYPAD_* (B = Cross, Y = Square, A = Circle, X = Triangle).
	enum Button : int
	{
		CROSS = 0,
		SQUARE = 1,
		SELECT = 2,
		START = 3,
		UP = 4,
		DOWN = 5,
		LEFT = 6,
		RIGHT = 7,
		CIRCLE = 8,
		TRIANGLE = 9,
		L1 = 10,
		R1 = 11,
		L2 = 12,
		R2 = 13,
		L3 = 14,
		R3 = 15,
		BUTTON_COUNT = 16,
	};

	struct Config
	{
		std::string core_path;   ///< pcsx_rearmed_libretro.dll / .so
		std::string game_path;   ///< .cue/.bin/.chd/.pbp/.iso/.m3u
		std::string system_dir;  ///< where a PS1 BIOS may be (scph*.bin); without one the built-in HLE BIOS is used
		std::string save_dir;    ///< memory cards: <save_dir>/pcsx-card1.mcd, shared by every PS1 game
		std::string state_path;  ///< quick-resume state file; empty to disable
		bool resume = false;     ///< load state_path once the game is running
		/// Every disc of a multi-disc game, in order (Change disc). game_path should be one of them;
		/// empty or one entry for a single-disc game.
		std::vector<std::string> discs;
		/// Where the generated playlist for discs goes (next to the resume state).
		std::string playlist_path;
		std::map<std::string, std::string> options; ///< extra core options, override the defaults
	};

	/// The latest picture, 32-bit 0xFFRRGGBB per pixel, tightly packed.
	struct Frame
	{
		std::vector<uint32_t> pixels;
		int width = 0;
		int height = 0;
		float aspect = 4.0f / 3.0f;
		uint64_t serial = 0; ///< bumps on every new frame
	};

	class Host
	{
	public:
		using LogFn = std::function<void(int level, const char* message)>;

		Host();
		~Host();
		Host(const Host&) = delete;
		Host& operator=(const Host&) = delete;

		/// Loads the core and game on the run thread and starts running. False + @p error on failure.
		bool Start(const Config& config, std::string* error);
		/// Saves the quick-resume state (when configured), unloads and joins the run thread.
		void Stop();
		bool IsRunning() const { return m_running.load(); }

		void SetPaused(bool paused);
		bool IsPaused() const { return m_paused.load(); }
		void SetFastForward(bool on) { m_fast_forward.store(on); }
		void Reset();

		/// Discs: count, the one in the drive (0-based) and swapping (eject, change, close the lid).
		int DiscCount() const { return m_disc_count.load(); }
		int CurrentDisc() const { return m_disc_index.load(); }
		void SwapDisc(int index);

		/// Changes an engine option while running (e.g. resolution); the engine picks it up next frame.
		void SetOption(const std::string& key, const std::string& value);

		/// Queues a save state to @p path; the result arrives through @p done on the run thread.
		void SaveState(const std::string& path, std::function<void(bool)> done = {});
		void LoadState(const std::string& path, std::function<void(bool)> done = {});

		// Input for player 1 and 2 (port 0/1).
		void SetButton(int port, int button, bool pressed);
		/// Analog sticks, -1..1. @p stick 0 = left, 1 = right.
		void SetStick(int port, int stick, float x, float y);

		/// Copies the newest picture if it is newer than @p last_serial. False when nothing new.
		bool GetFrame(Frame* out, uint64_t last_serial);

		/// Fills @p frames stereo frames (interleaved int16); silence when the buffer runs dry.
		void ReadAudio(int16_t* out, size_t frames);
		/// Stereo frames waiting to be read.
		size_t AudioFramesAvailable();
		int SampleRate() const { return m_sample_rate.load(); }
		double FrameRate() const { return m_fps.load(); }
		std::string GameTitle() const;

		static void SetLogger(LogFn fn);

	private:
		struct Core;
		struct Command
		{
			enum class Type { Save, Load, Reset, SwapDisc } type;
			std::string path;
			std::function<void(bool)> done;
			int index = 0;
		};

		void RunThread(Config config, std::promise<std::string>* started);
		bool DoSaveState(const std::string& path);
		bool DoLoadState(const std::string& path);
		void Enqueue(Command cmd);

		// libretro callbacks (static: the API has no user pointer, one Host runs at a time).
		static bool EnvCb(unsigned cmd, void* data);
		static void VideoCb(const void* data, unsigned width, unsigned height, size_t pitch);
		static void AudioSampleCb(int16_t left, int16_t right);
		static size_t AudioBatchCb(const int16_t* data, size_t frames);
		static void InputPollCb();
		static int16_t InputStateCb(unsigned port, unsigned device, unsigned index, unsigned id);
		static void LogCb(int level, const char* fmt, ...);

		void PushAudio(const int16_t* data, size_t frames);

		std::unique_ptr<Core> m_core;
		Config m_config;
		std::thread m_thread;
		std::atomic<bool> m_running{false};
		std::atomic<bool> m_quit{false};
		std::atomic<bool> m_paused{false};
		std::atomic<bool> m_fast_forward{false};
		std::atomic<int> m_sample_rate{44100};
		std::atomic<double> m_fps{59.94};

		std::mutex m_cmd_mutex;
		std::vector<Command> m_commands;
		std::condition_variable m_pause_cv;

		// input
		std::atomic<uint32_t> m_buttons[2] = {};
		std::atomic<int32_t> m_sticks[2][4] = {}; // lx, ly, rx, ry in libretro units (-32768..32767)

		// video
		mutable std::mutex m_frame_mutex;
		Frame m_frame;
		int m_pixel_format = 0; // retro_pixel_format, set by the core
		float m_aspect = 4.0f / 3.0f;

		// audio ring (stereo int16)
		std::mutex m_audio_mutex;
		std::vector<int16_t> m_audio;
		size_t m_audio_read = 0;
		size_t m_audio_fill = 0;

		std::string m_title;

		// disc control (from the engine) and live option changes
		struct DiskControl;
		std::unique_ptr<DiskControl> m_disk;
		std::atomic<int> m_disc_count{1};
		std::atomic<int> m_disc_index{0};
		std::mutex m_option_mutex;
		std::map<std::string, std::string> m_live_options;
		std::atomic<bool> m_options_changed{false};

		static Host* s_active;
	};

	/// The memory card file the core keeps in Config::save_dir (one card shared by all PS1 games).
	inline const char* SharedCardName() { return "pcsx-card1.mcd"; }

	/// True for file names a PS1 game can be loaded from.
	bool IsPS1Extension(const std::string& path);

	/// The disc number in a file name ("Disc 2", "CD2", "disk-3"), or 0 when it has none.
	int DiscNumber(const std::string& file_name);
	/// Files of the same multi-disc set as @p path in its folder (same name once the disc number is
	/// taken out, .cue preferred over .bin), in disc order. Just @p path for a single-disc game.
	std::vector<std::string> FindDiscSet(const std::string& path);
} // namespace ArnaPS1
