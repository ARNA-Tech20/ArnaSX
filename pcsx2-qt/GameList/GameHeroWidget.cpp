// SPDX-FileCopyrightText: 2026 ArnaSX2 (Ricky Azwan / ARNA-Tech20)
// SPDX-License-Identifier: GPL-3.0+

#include "NextGen/NextGenWindow.h"
#include "NextGen/PS4Tuning.h"
#include "GameHeroWidget.h"

#include "pcsx2/GameList.h"
#include "pcsx2/VMManager.h"
#include "PS1/PS1Window.h"

#include "common/FileSystem.h"
#include "common/Path.h"

#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QDir>
#include <QtCore/QDateTime>
#include <QtCore/QEvent>
#include <QtCore/QLocale>
#include <QtCore/QVariantAnimation>
#include <QtGui/QImage>
#include <QtGui/QLinearGradient>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QResizeEvent>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QToolButton>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace
{
	constexpr int CORNER_RADIUS = 20;
	constexpr int COVER_MARGIN = 18;

	/// Cheap, good-looking blur: shrink hard, then scale back up with smoothing (twice).
	QImage BlurredBackdrop(const QImage& source, const QSize& target)
	{
		if (source.isNull() || target.isEmpty())
			return {};

		const QImage cropped = source.scaled(target, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
		const QRect crop_rect((cropped.width() - target.width()) / 2, (cropped.height() - target.height()) / 2,
			target.width(), target.height());
		QImage img = cropped.copy(crop_rect);
		for (int pass = 0; pass < 2; pass++)
		{
			const QSize tiny(std::max(1, img.width() / 24), std::max(1, img.height() / 24));
			img = img.scaled(tiny, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
					  .scaled(target, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
		}
		return img;
	}

	QString PlatformLabel(GameList::EntryType type)
	{
		switch (type)
		{
			case GameList::EntryType::PS1Disc:
				return QStringLiteral("PS1");
			case GameList::EntryType::ELF:
				return QStringLiteral("ELF");
			case GameList::EntryType::PS4Game:
				return QStringLiteral("PS4");
			case GameList::EntryType::PS5Game:
				return QStringLiteral("PS5 · EXPERIMENTAL");
			case GameList::EntryType::PS3Game:
				return QStringLiteral("PS3");
			case GameList::EntryType::PSPGame:
				return QStringLiteral("PSP");
			case GameList::EntryType::PS2Disc:
			default:
				return QStringLiteral("PS2");
		}
	}
} // namespace

GameHeroWidget::GameHeroWidget(QWidget* parent)
	: QWidget(parent)
{
	setObjectName(QStringLiteral("arnaHero"));
	setAttribute(Qt::WA_StyledBackground, false);
	setMinimumHeight(PREFERRED_HEIGHT);
	setMaximumHeight(PREFERRED_HEIGHT);
	setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

	m_platform = new QLabel(this);
	m_platform->setObjectName(QStringLiteral("arnaHeroPlatform"));
	m_platform->setAlignment(Qt::AlignCenter);
	m_platform->setFixedHeight(24);

	m_meta = new QLabel(this);
	m_meta->setObjectName(QStringLiteral("arnaHeroMeta"));

	m_title = new QLabel(this);
	m_title->setObjectName(QStringLiteral("arnaHeroTitle"));
	m_title->setTextFormat(Qt::PlainText);
	m_title->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	QFont title_font = m_title->font();
	title_font.setPixelSize(32);
	title_font.setWeight(QFont::DemiBold);
	m_title->setFont(title_font);

	m_details = new QLabel(this);
	m_details->setObjectName(QStringLiteral("arnaHeroDetails"));

	m_play = new QPushButton(tr("Play"), this);
	m_play->setObjectName(QStringLiteral("arnaHeroPlay"));
	m_play->setIcon(QIcon::fromTheme(QStringLiteral("play-line")));
	m_play->setCursor(Qt::PointingHandCursor);
	m_play->setMinimumSize(132, 44);
	m_play->setDefault(false);
	connect(m_play, &QPushButton::clicked, this, &GameHeroWidget::playRequested);

	m_continue = new QPushButton(tr("Continue"), this);
	m_continue->setObjectName(QStringLiteral("arnaHeroPlay"));
	m_continue->setIcon(QIcon::fromTheme(QStringLiteral("play-line")));
	m_continue->setCursor(Qt::PointingHandCursor);
	m_continue->setMinimumSize(132, 44);
	m_continue->setToolTip(tr("Carry on from where you closed the game"));
	connect(m_continue, &QPushButton::clicked, this, &GameHeroWidget::continueRequested);

	m_more = new QToolButton(this);
	m_more->setObjectName(QStringLiteral("arnaHeroMore"));
	m_more->setText(QStringLiteral("⋯")); // ⋯
	m_more->setToolTip(tr("More options"));
	m_more->setCursor(Qt::PointingHandCursor);
	m_more->setFixedSize(44, 44);
	connect(m_more, &QToolButton::clicked, this,
		[this]() { emit menuRequested(m_more->mapToGlobal(QPoint(0, m_more->height() + 4))); });

	m_add_dir = new QPushButton(tr("Add Game Folder"), this);
	m_add_dir->setObjectName(QStringLiteral("arnaHeroPlay"));
	m_add_dir->setIcon(QIcon::fromTheme(QStringLiteral("folder-add-line")));
	m_add_dir->setCursor(Qt::PointingHandCursor);
	m_add_dir->setMinimumSize(170, 44);
	connect(m_add_dir, &QPushButton::clicked, this, &GameHeroWidget::addGameDirectoryRequested);

	m_settings = new QPushButton(tr("Game Settings"), this);
	m_settings->setObjectName(QStringLiteral("arnaHeroSecondary"));
	m_settings->setCursor(Qt::PointingHandCursor);
	m_settings->setMinimumSize(150, 44);
	m_settings->setToolTip(tr("Speed, compatibility fixes and patches for this game"));
	m_settings->setVisible(false);
	connect(m_settings, &QPushButton::clicked, this, [this]() {
		if (!m_entry_path.isEmpty())
			NextGenWindow::ShowGameSettings(window(), m_entry_path);
	});

	QHBoxLayout* chips = new QHBoxLayout();
	chips->setSpacing(10);
	chips->addWidget(m_platform);
	chips->addWidget(m_meta);
	chips->addStretch(1);

	QHBoxLayout* buttons = new QHBoxLayout();
	buttons->setSpacing(10);
	buttons->addWidget(m_continue);
	buttons->addWidget(m_play);
	buttons->addWidget(m_add_dir);
	buttons->addWidget(m_settings);
	buttons->addWidget(m_more);
	buttons->addStretch(1);

	QVBoxLayout* text = new QVBoxLayout();
	text->setSpacing(6);
	text->addStretch(1);
	text->addLayout(chips);
	text->addWidget(m_title);
	text->addWidget(m_details);
	text->addSpacing(10);
	text->addLayout(buttons);

	QHBoxLayout* root = new QHBoxLayout(this);
	// Left margin leaves room for the cover card painted in paintEvent().
	root->setContentsMargins(0, 22, 28, 22);
	root->addLayout(text, 1);

	m_fade = new QVariantAnimation(this);
	m_fade->setDuration(220);
	m_fade->setStartValue(0.0);
	m_fade->setEndValue(1.0);
	m_fade->setEasingCurve(QEasingCurve::OutCubic);
	connect(m_fade, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
		m_fade_value = v.toReal();
		update();
	});

	applyColors();
	setEntry(nullptr, true);
}

GameHeroWidget::~GameHeroWidget() = default;

void GameHeroWidget::setEntry(const GameList::Entry* entry, bool library_empty)
{
	const bool has_entry = (entry != nullptr);
	m_play->setVisible(has_entry);
	m_continue->setVisible(false);
	m_more->setVisible(has_entry);
	m_settings->setVisible(has_entry && entry->IsNextGen());
	m_add_dir->setVisible(!has_entry && library_empty);
	m_platform->setVisible(has_entry);

	if (!has_entry)
	{
		m_entry_path.clear();
		m_cover_path.clear();
		m_cover = QPixmap();
		m_backdrop = QPixmap();
		m_meta->setText(library_empty ? tr("Your library is empty") : QString());
		m_backdrop_source = QPixmap();
		m_title_text = library_empty ? tr("Add your PlayStation games to get started") : tr("Pick a game");
		m_details->setText(library_empty ?
							   tr("One library for PS1, PS2, PS3, PS4, PS5 and PSP. Add the folder that holds your games and ArnaSX sorts them by console.") :
							   QString());
		updateTitleElision();
		update();
		return;
	}

	const QString path = QString::fromStdString(entry->path);
	const bool same_entry = (path == m_entry_path);
	m_entry_path = path;

	m_platform->setText(PlatformLabel(entry->type));
	m_platform->setFixedWidth(m_platform->fontMetrics().horizontalAdvance(m_platform->text()) + 22);

	QStringList meta;
	meta.append(QString::fromUtf8(GameList::RegionToString(entry->region, true)));
	if (!entry->serial.empty())
		meta.append(QString::fromStdString(entry->serial));
	if (entry->compatibility_rating != GameList::CompatibilityRating::Unknown)
		meta.append(QString::fromUtf8(GameList::EntryCompatibilityRatingToString(entry->compatibility_rating, true)));
	m_meta->setText(meta.join(QStringLiteral("  •  ")));

	m_title_text = QString::fromStdString(entry->GetTitle());
	updateTitleElision();

	// Quick resume: "Continue" when the game was closed with a resume state, and Play then starts it fresh.
	// PS4/PS5 emulators have no save states, so there is never a Continue for them.
	const bool can_resume = entry->IsNextGen() ? false : (entry->type == GameList::EntryType::PS1Disc) ?
								PS1Window::HasResumeState(entry->serial, entry->path) :
								(!entry->serial.empty() &&
									FileSystem::FileExists(VMManager::GetSaveStateFileName(entry->serial.c_str(), entry->crc, -1).c_str()));
	m_continue->setVisible(can_resume);
	m_play->setText(can_resume ? tr("Restart") : tr("Play"));

	QStringList details;
	if (entry->total_played_time > 0)
		details.append(tr("Played %1").arg(QString::fromStdString(GameList::FormatTimespan(entry->total_played_time, true))));
	else
		details.append(tr("Not played yet"));
	if (entry->last_played_time > 0)
		details.append(tr("Last played %1").arg(QLocale().toString(
			QDateTime::fromSecsSinceEpoch(static_cast<qint64>(entry->last_played_time)).date(), QLocale::ShortFormat)));
	if (entry->is_favorite)
		details.append(tr("★ Favourite"));
	if (entry->type == GameList::EntryType::PS4Game && !PS4Tuning::HasSystemFiles())
		details.append(tr("⚠ Import your PS4 system files first (PS Hub menu)"));
	if (entry->type == GameList::EntryType::PS3Game && !NextGenGames::PS3FirmwareInstalled())
		details.append(tr("⚠ Install the PS3 system software first (PS Hub menu)"));
	m_details->setText(details.join(QStringLiteral("   ")));

	const QString cover_path = QString::fromStdString(GameList::GetCoverImagePathForEntry(entry));
	if (!same_entry || cover_path != m_cover_path)
	{
		m_cover_path = cover_path;
		m_cover = cover_path.isEmpty() ? QPixmap() : QPixmap(cover_path);
		// Games for the bundled engines bring their own wide background picture: a file in the game's
		// folder, or for a game that is one file the copy ArnaSX2 keeps in its cache folder.
		m_backdrop_source = QPixmap();
		if (entry->IsNextGen())
		{
			if (QFileInfo(path).isDir())
			{
				for (const char* pic : {"sce_sys/pic1.png", "sce_sys/pic0.png", "PS3_GAME/PIC1.PNG", "PIC1.PNG"})
				{
					const QString p = QDir(path).filePath(QLatin1String(pic));
					if (m_backdrop_source.isNull() && QFile::exists(p))
						m_backdrop_source = QPixmap(p);
				}
			}
			else
			{
				const QString p = NextGenGames::ArtCachePath(path, "pic1");
				if (QFile::exists(p))
					m_backdrop_source = QPixmap(p);
			}
		}
		rebuildBackdrop();
		m_fade->stop();
		m_fade->start();
	}

	update();
}

void GameHeroWidget::reloadCover()
{
	if (m_entry_path.isEmpty())
		return;

	m_cover_path.clear();
	auto lock = GameList::GetLock();
	const GameList::Entry* entry = GameList::GetEntryForPath(m_entry_path.toUtf8().constData());
	if (entry)
		setEntry(entry, false);
}

void GameHeroWidget::rebuildBackdrop()
{
	const QPixmap& source = m_backdrop_source.isNull() ? m_cover : m_backdrop_source;
	if (source.isNull() || width() <= 0 || height() <= 0)
	{
		m_backdrop = QPixmap();
		return;
	}

	const qreal dpr = devicePixelRatioF();
	const QSize px_size(static_cast<int>(width() * dpr), static_cast<int>(height() * dpr));
	QPixmap pm = QPixmap::fromImage(BlurredBackdrop(source.toImage(), px_size));
	pm.setDevicePixelRatio(dpr);
	m_backdrop = pm;
}

void GameHeroWidget::updateTitleElision()
{
	const int available = std::max(80, m_title->width());
	m_title->setText(m_title->fontMetrics().elidedText(m_title_text, Qt::ElideRight, available));
	m_title->setToolTip(m_title_text);
}

void GameHeroWidget::applyColors()
{
	// Text colours come from the palette so the hero follows every theme; ArnaSX2 Night styles it further via QSS.
	const QPalette pal = palette();
	QPalette title_pal = m_title->palette();
	title_pal.setColor(QPalette::WindowText, pal.color(QPalette::WindowText));
	m_title->setPalette(title_pal);
}

void GameHeroWidget::changeEvent(QEvent* event)
{
	QWidget::changeEvent(event);
	if (event->type() == QEvent::PaletteChange || event->type() == QEvent::StyleChange)
		applyColors();
	if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange)
		updateTitleElision();
}

QRectF GameHeroWidget::cardRect() const
{
	// Cover card: PS2 covers are roughly 5:7 portrait. In the console layout it stays a sensible size
	// and sits at the bottom, next to the title, instead of filling the whole tall hero.
	int card_h = height() - COVER_MARGIN * 2;
	if (m_tall)
		card_h = std::min(card_h, std::max(200, height() / 2));
	const int card_w = static_cast<int>(std::round(card_h * 0.72));
	const qreal top = m_tall ? height() - COVER_MARGIN - card_h : COVER_MARGIN;
	return QRectF(COVER_MARGIN + (m_tall ? 18 : 0), top, card_w, card_h);
}

void GameHeroWidget::setTall(bool tall)
{
	if (m_tall == tall)
		return;
	m_tall = tall;
	setMinimumHeight(PREFERRED_HEIGHT);
	setMaximumHeight(tall ? QWIDGETSIZE_MAX : PREFERRED_HEIGHT);
	setSizePolicy(QSizePolicy::Preferred, tall ? QSizePolicy::Expanding : QSizePolicy::Fixed);
	if (!tall)
	{
		QFont f = m_title->font();
		f.setPixelSize(32);
		f.setWeight(QFont::DemiBold);
		m_title->setFont(f);
	}
	QResizeEvent ev(size(), size());
	resizeEvent(&ev);
	update();
}

void GameHeroWidget::resizeEvent(QResizeEvent* event)
{
	QWidget::resizeEvent(event);

	const QRectF card = cardRect();
	if (QHBoxLayout* root = qobject_cast<QHBoxLayout*>(layout()))
		root->setContentsMargins(static_cast<int>(card.right()) + 26, 22, 28, 22);
	if (m_tall)
	{
		// Console layout: the title grows with the window.
		QFont f = m_title->font();
		f.setPixelSize(std::clamp(height() / 9, 32, 60));
		f.setWeight(QFont::Black);
		m_title->setFont(f);
		updateTitleElision();
	}

	rebuildBackdrop();
	updateTitleElision();
}

void GameHeroWidget::paintEvent(QPaintEvent* event)
{
	Q_UNUSED(event);

	QPainter p(this);
	p.setRenderHint(QPainter::Antialiasing, true);
	p.setRenderHint(QPainter::SmoothPixmapTransform, true);

	const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
	QPainterPath clip;
	clip.addRoundedRect(r, CORNER_RADIUS, CORNER_RADIUS);

	const QPalette pal = palette();
	const QColor base = pal.color(QPalette::Base);
	const QColor window = pal.color(QPalette::Window);
	const QColor accent = pal.color(QPalette::Highlight);

	p.save();
	p.setClipPath(clip);

	// 1) Backdrop: blurred cover, or an accent-tinted gradient when there is no cover.
	if (!m_backdrop.isNull())
	{
		p.setOpacity(0.55 + 0.45 * m_fade_value);
		p.drawPixmap(rect(), m_backdrop);
		p.setOpacity(1.0);
	}
	else
	{
		QLinearGradient g(r.topLeft(), r.bottomRight());
		QColor a = accent;
		a.setAlpha(70);
		g.setColorAt(0.0, a);
		g.setColorAt(1.0, base);
		p.fillRect(r, g);
	}

	// 2) Readability scrim: solid on the left/bottom, fading out to the right.
	QLinearGradient scrim(r.topLeft(), r.topRight());
	QColor s0 = window;
	s0.setAlpha(235);
	QColor s1 = window;
	s1.setAlpha(170);
	QColor s2 = window;
	s2.setAlpha(60);
	scrim.setColorAt(0.0, s0);
	scrim.setColorAt(0.55, s1);
	scrim.setColorAt(1.0, s2);
	p.fillRect(r, scrim);

	QLinearGradient bottom(r.topLeft(), r.bottomLeft());
	QColor b0 = window;
	b0.setAlpha(0);
	QColor b1 = window;
	b1.setAlpha(160);
	bottom.setColorAt(0.5, b0);
	bottom.setColorAt(1.0, b1);
	p.fillRect(r, bottom);
	p.restore();

	// 3) Cover card with a soft shadow.
	const QRectF card = cardRect();

	for (int i = 6; i > 0; i--)
	{
		QColor shadow(0, 0, 0, 14);
		p.setPen(Qt::NoPen);
		p.setBrush(shadow);
		p.drawRoundedRect(card.adjusted(-i, -i + 3, i, i + 3), 12 + i, 12 + i);
	}

	QPainterPath card_path;
	card_path.addRoundedRect(card, 12, 12);
	p.save();
	p.setClipPath(card_path);
	if (!m_cover.isNull())
	{
		const QPixmap scaled = m_cover.scaled((card.size() * devicePixelRatioF()).toSize(), Qt::KeepAspectRatioByExpanding,
			Qt::SmoothTransformation);
		const QSizeF logical = QSizeF(scaled.size()) / devicePixelRatioF();
		const QPointF top_left(card.center().x() - logical.width() / 2.0, card.center().y() - logical.height() / 2.0);
		p.setOpacity(0.3 + 0.7 * m_fade_value);
		p.drawPixmap(QRectF(top_left, logical), scaled, QRectF(QPointF(0, 0), QSizeF(scaled.size())));
		p.setOpacity(1.0);
	}
	else
	{
		QLinearGradient cg(card.topLeft(), card.bottomRight());
		cg.setColorAt(0.0, pal.color(QPalette::Button));
		cg.setColorAt(1.0, base);
		p.fillRect(card, cg);
		p.setPen(pal.color(QPalette::PlaceholderText));
		QFont f = font();
		f.setPixelSize(38);
		f.setWeight(QFont::Bold);
		p.setFont(f);
		p.drawText(card, Qt::AlignCenter, m_entry_path.isEmpty() ? QStringLiteral("+") : QStringLiteral("PS2"));
	}
	p.restore();

	p.setPen(QPen(QColor(255, 255, 255, 28), 1.0));
	p.setBrush(Qt::NoBrush);
	p.drawPath(card_path);

	// 4) Hairline border around the hero.
	p.setPen(QPen(QColor(255, 255, 255, 18), 1.0));
	p.drawPath(clip);
}

#include "moc_GameHeroWidget.cpp"
