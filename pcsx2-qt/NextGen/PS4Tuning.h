// SPDX-FileCopyrightText: 2026 ArnaSX2 (Ricky Azwan / ARNA-Tech20)
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include <QtCore/QString>
#include <QtCore/QStringList>

#include <vector>

/// ArnaSX2: tunes the bundled shadPS4 from the outside, without changing its code.
/// Everything goes into shadPS4's own portable folder (ps4/user next to ArnaSX2):
///  - user/config.json: ArnaSX2's defaults (borderless full screen, shader cache kept between runs, no splash)
///  - user/custom_configs/<TITLE_ID>.json: the game's performance profile
///  - user/patches/ArnaSX2-N/: the game patches the player picked (60 FPS, skip intro, ...), each with a files.json
///  - user/sys_modules, user/fonts: system files imported from the player's own PS4
namespace PS4Tuning
{
	enum class Profile
	{
		Speed,    // fastest: GPU readbacks off, fast shader math
		Balanced, // shadPS4 defaults
		Accurate, // fixes missing effects/flicker in some games: relaxed GPU readbacks, slower
	};

	/// One patch (a <Metadata> entry) from the community patch collections bundled with ArnaSX2.
	struct Patch
	{
		QString key;        // stable id: "<source file>|<name>|<app version>"
		QString source;     // e.g. "ps4_cheats/Bloodborne.xml"
		QString name;       // e.g. "60 FPS"
		QString note;       // the patch's own note, may be empty
		QString author;
		QString app_version; // the game version it was made for
		bool version_free;  // uses pattern ("mask") lines, so it works on any game version
		bool recommended;   // matches the game's version and is a frame-rate / intro / performance patch
	};

	/// shadPS4's portable user folder (<ArnaSX2>/ps4/user), created when missing.
	QString UserDir();

	Profile GetProfile(const QString& title_id);
	void SetProfile(const QString& title_id, Profile profile);
	QString ProfileName(Profile profile);

	bool FullScreen();
	void SetFullScreen(bool on);

	/// Every bundled patch for the game, best matches first. @p app_version is the game's APP_VER.
	std::vector<Patch> PatchesFor(const QString& title_id, const QString& app_version);
	/// The patch keys the player turned on, or the recommended ones when they never chose.
	QStringList EnabledPatches(const QString& title_id, const QString& app_version);
	void SetEnabledPatches(const QString& title_id, const QStringList& keys);

	/// The community patch collections (shadPS4's ps4_cheats and the GoldHEN patch repository) are
	/// downloaded from GitHub into ps4/patch-sources, like shadPS4's own launcher does.
	bool PatchesDownloaded();
	/// True when they are missing or more than two weeks old.
	bool PatchesNeedUpdate();
	/// Downloads both collections (pumps the event loop while it waits). @p summary is for the player.
	bool UpdatePatches(QString* summary);

	/// The system files shadPS4 wants from a real PS4 (libSceNgs2, libSceFont, ... and its fonts).
	bool HasSystemFiles();
	/// Copies every .sprx under @p from into user/sys_modules and the font files into user/fonts.
	/// Returns the number of files copied; @p summary explains the result for the player.
	int ImportSystemFiles(const QString& from, QString* summary);

	/// shadPS4's input_config/default.ini built from ArnaSX2's controller 1 setup (keyboard keys,
	/// controller buttons, stick deadzone). Exposed for tests.
	QString ShadPS4InputConfig();

	/// KytyPS5 has no settings files; ArnaSX2's choices go on its command line instead:
	/// full screen, shader cache, no splash/notice screens, plus the game's profile.
	QStringList PS5Arguments(const QString& title_id);

	/// Writes config.json, the game's profile and its patch set. Call right before starting a PS4 game.
	/// Returns false (with @p error) only when the user folder can't be written.
	bool PrepareLaunch(const QString& title_id, const QString& app_version, QString* error);
} // namespace PS4Tuning
