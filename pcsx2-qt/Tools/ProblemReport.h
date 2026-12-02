// SPDX-FileCopyrightText: 2026 ArnaSX2 (Ricky Azwan / ARNA-Tech20)
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include <QtCore/QString>

class QWidget;

/// ArnaSX2: Help > Report a Problem. Asks what went wrong, gathers version, PC, renderer, game and the
/// end of the log into a text file, and opens a filled-in GitHub issue to attach it to.
namespace ProblemReport
{
	/// @param game_title / @param game_serial the game it is about, if known (PS1 window passes its game).
	void Show(QWidget* parent, const QString& game_title = {}, const QString& game_serial = {});
}
