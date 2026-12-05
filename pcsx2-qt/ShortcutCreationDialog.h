// SPDX-FileCopyrightText: 2002-2026 PCSX2 Dev Team
// SPDX-License-Identifier: GPL-3.0+

#pragma once
#include "ui_ShortcutCreationDialog.h"

#include <QtWidgets/QDialog>

class ShortcutCreationDialog final : public QDialog
{
	Q_OBJECT

public:
	/// `cover_path`: the game's cover picture, used as the shortcut's icon unless the user picks another.
	ShortcutCreationDialog(QWidget* parent, const QString& title, const QString& path, const QString& cover_path = {});
	~ShortcutCreationDialog() = default;

protected:
	const QString m_title;
	const QString m_path;

private:
	Ui::ShortcutCreationDialog m_ui;
};
