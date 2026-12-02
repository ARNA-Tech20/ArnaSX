// SPDX-FileCopyrightText: 2026 ArnaSX2 (Ricky Azwan / ARNA-Tech20)
// SPDX-License-Identifier: GPL-3.0+

#pragma once

#include <QtGui/QPixmap>
#include <QtWidgets/QWidget>

class QLabel;
class QPushButton;
class QToolButton;
class QVariantAnimation;

namespace GameList
{
	struct Entry;
}

/// ArnaSX2 "spotlight" hero shown above the game library, in the style of Lichii:
/// blurred cover art backdrop, a sharp cover card, a large title, chips and a Play button.
class GameHeroWidget final : public QWidget
{
	Q_OBJECT

public:
	explicit GameHeroWidget(QWidget* parent = nullptr);
	~GameHeroWidget() override;

	/// Shows @p entry. Pass nullptr to show the empty state (no games / nothing selected).
	void setEntry(const GameList::Entry* entry, bool library_empty);

	/// Re-reads the cover for the current entry (after cover downloads).
	void reloadCover();

	/// Height the hero wants at the current width.
	static constexpr int PREFERRED_HEIGHT = 232;

	/// ArnaSX2 console layout: the hero fills the space above one row of covers, with a bigger title
	/// and the cover card bottom-aligned at a sensible size.
	void setTall(bool tall);

Q_SIGNALS:
	void playRequested();
	/// ArnaSX2 quick resume: continue from the state saved when the game was last closed.
	void continueRequested();
	void menuRequested(const QPoint& global_pos);
	void addGameDirectoryRequested();

protected:
	void paintEvent(QPaintEvent* event) override;
	void resizeEvent(QResizeEvent* event) override;
	void changeEvent(QEvent* event) override;

private:
	void updateTitleElision();
	void rebuildBackdrop();
	void applyColors();

	QString m_entry_path;
	QString m_cover_path;
	QString m_title_text;

	QPixmap m_cover;    // sharp cover art (original resolution)
	QPixmap m_backdrop; // blurred, pre-scaled backdrop for the current size
	QPixmap m_backdrop_source; // PS4/PS5: the game's own background art (pic1.png), else null = use the cover

	QLabel* m_platform = nullptr;
	QLabel* m_meta = nullptr;
	QLabel* m_title = nullptr;
	QLabel* m_details = nullptr;
	QPushButton* m_play = nullptr;
	QPushButton* m_continue = nullptr;
	QToolButton* m_more = nullptr;
	QPushButton* m_add_dir = nullptr;
	QPushButton* m_settings = nullptr; // PS4/PS5: per-game settings (profile, compatibility, patches)

	QVariantAnimation* m_fade = nullptr;
	bool m_tall = false;
	QRectF cardRect() const;
	qreal m_fade_value = 1.0;
};
