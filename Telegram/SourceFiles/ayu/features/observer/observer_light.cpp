// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/observer/observer_light.h"

#include "styles/style_observer.h"
#include "ui/painter.h"
#include "window/themes/window_theme.h"

#include <algorithm>
#include <cmath>

#include <QtGui/QLinearGradient>
#include <QtGui/QPainterPath>
#include <QtGui/QPixmap>

namespace Ayu::Observer {
namespace {

[[nodiscard]] QColor PillFill(PillKind kind, bool hover) {
	switch (kind) {
	case PillKind::Primary: return hover ? QColor(0x1D, 0x4E, 0xD8) : QColor(0x25, 0x63, 0xEB);
	case PillKind::Green: return QColor(0xEC, 0xFD, 0xF5);
	case PillKind::TabOn: return QColor(0x25, 0x63, 0xEB);
	case PillKind::TabOnGreen: return QColor(0x05, 0x96, 0x69);
	case PillKind::TabOff: return QColor(0xF1, 0xF5, 0xF9);
	case PillKind::Row: return QColor(0xF8, 0xFA, 0xFC);
	case PillKind::RowOn: return QColor(0xEF, 0xF6, 0xFF);
	case PillKind::Ghost: break;
	}
	return hover ? QColor(0xE2, 0xE8, 0xF0) : QColor(0xF8, 0xFA, 0xFC);
}

[[nodiscard]] QColor PillText(PillKind kind) {
	switch (kind) {
	case PillKind::Primary:
	case PillKind::TabOn:
	case PillKind::TabOnGreen: return QColor(0xFF, 0xFF, 0xFF);
	case PillKind::Green: return QColor(0x04, 0x78, 0x57);
	case PillKind::TabOff: return QColor(0x47, 0x55, 0x69);
	case PillKind::RowOn: return QColor(0x1E, 0x3A, 0x8A);
	case PillKind::Row:
	case PillKind::Ghost: break;
	}
	return QColor(0x33, 0x41, 0x55);
}

[[nodiscard]] QColor PillBorder(PillKind kind) {
	switch (kind) {
	case PillKind::Primary:
	case PillKind::TabOn: return QColor(0x25, 0x63, 0xEB);
	case PillKind::TabOnGreen: return QColor(0x05, 0x96, 0x69);
	case PillKind::Green: return QColor(0x6E, 0xE7, 0xB7);
	case PillKind::RowOn: return QColor(0x3B, 0x82, 0xF6);
	case PillKind::TabOff:
	case PillKind::Row:
	case PillKind::Ghost: break;
	}
	return QColor(0xE2, 0xE8, 0xF0);
}

void PaintKindGlyph(
		QPainter &p,
		const QRectF &rect,
		PillGlyph glyph,
		QColor color) {
	p.setPen(Qt::NoPen);
	p.setBrush(color);
	const auto x = rect.x();
	const auto y = rect.y();
	const auto s = rect.width() / 18.;
	if (glyph == PillGlyph::Channel) {
		auto horn = QPainterPath();
		horn.moveTo(x + 3 * s, y + 7 * s);
		horn.lineTo(x + 11 * s, y + 3 * s);
		horn.lineTo(x + 11 * s, y + 15 * s);
		horn.lineTo(x + 3 * s, y + 11 * s);
		horn.closeSubpath();
		p.drawPath(horn);
		p.drawRoundedRect(QRectF(x + 11 * s, y + 6 * s, 4 * s, 6 * s), s, s);
	} else if (glyph == PillGlyph::Group) {
		p.drawEllipse(QRectF(x + 2 * s, y + 3 * s, 7 * s, 7 * s));
		p.drawEllipse(QRectF(x + 9 * s, y + 3 * s, 7 * s, 7 * s));
		p.drawEllipse(QRectF(x + 1 * s, y + 11 * s, 8 * s, 6 * s));
		p.drawEllipse(QRectF(x + 9 * s, y + 11 * s, 8 * s, 6 * s));
	}
}

[[nodiscard]] const QPixmap &ObserverWallpaper() {
	static auto pixmap = QPixmap();
	static auto loaded = false;
	if (!loaded) {
		loaded = true;
		pixmap.load(u":/gui/art/observer_admin_bg.jpg"_q);
	}
	return pixmap;
}

} // namespace

void PaintLightSurface(QWidget *widget, QColor color) {
	widget->setAutoFillBackground(true);
	auto palette = widget->palette();
	palette.setColor(QPalette::Window, color);
	palette.setColor(QPalette::Base, color);
	palette.setColor(QPalette::WindowText, QColor(0x0F, 0x17, 0x2A));
	palette.setColor(QPalette::Text, QColor(0x0F, 0x17, 0x2A));
	widget->setPalette(palette);
}

void PaintChatWallpaper(QPainter &p, const QRect &rect) {
	const auto background = Window::Theme::Background();
	const auto &image = background->prepared();
	if (image.isNull()) {
		p.fillRect(rect, QColor(0xD7, 0xE6, 0xC8));
		return;
	}
	if (background->tile()) {
		const auto &tile = background->preparedForTiled().isNull()
			? image
			: background->preparedForTiled();
		p.drawTiledPixmap(rect, QPixmap::fromImage(tile));
		return;
	}
	p.drawImage(rect, image);
}

void MakeObserverTransparent(QWidget *widget) {
	widget->setAutoFillBackground(false);
	widget->setAttribute(Qt::WA_NoSystemBackground, true);
	auto palette = widget->palette();
	palette.setColor(QPalette::Window, Qt::transparent);
	palette.setColor(QPalette::Base, Qt::transparent);
	widget->setPalette(palette);
}

void PaintObserverWallpaper(QPainter &p, const QRect &rect) {
	const auto &source = ObserverWallpaper();
	if (source.isNull() || rect.isEmpty()) {
		auto gradient = QLinearGradient(rect.topLeft(), rect.bottomRight());
		gradient.setColorAt(0, QColor(0xD8, 0xEE, 0xF8));
		gradient.setColorAt(0.5, QColor(0xB2, 0xDC, 0xEE));
		gradient.setColorAt(1, QColor(0x99, 0xCE, 0xD8));
		p.fillRect(rect, gradient);
		return;
	}
	const auto dpr = p.device() ? p.device()->devicePixelRatioF() : 1.;
	const auto target = QSize(
		std::max(1, int(std::ceil(rect.width() * dpr))),
		std::max(1, int(std::ceil(rect.height() * dpr))));
	static auto cachedSize = QSize();
	static auto cachedRatio = 0.;
	static auto cached = QPixmap();
	if (cached.isNull() || cachedSize != target || cachedRatio != dpr) {
		cached = source.scaled(
			target,
			Qt::KeepAspectRatioByExpanding,
			Qt::SmoothTransformation);
		cached.setDevicePixelRatio(dpr);
		cachedSize = target;
		cachedRatio = dpr;
	}
	const auto drawWidth = int(std::ceil(cached.width() / dpr));
	const auto drawHeight = int(std::ceil(cached.height() / dpr));
	p.save();
	p.setClipRect(rect);
	p.drawPixmap(
		rect.x() + (rect.width() - drawWidth) / 2,
		rect.y() + (rect.height() - drawHeight) / 2,
		cached);
	p.restore();
}

void StyleLightField(QLineEdit *field) {
	field->setAutoFillBackground(true);
	auto palette = field->palette();
	palette.setColor(QPalette::Base, QColor(0xF8, 0xFA, 0xFC));
	palette.setColor(QPalette::Window, QColor(0xF8, 0xFA, 0xFC));
	palette.setColor(QPalette::Text, QColor(0x0F, 0x17, 0x2A));
	palette.setColor(QPalette::PlaceholderText, QColor(0x94, 0xA3, 0xB8));
	field->setPalette(palette);
	field->setStyleSheet(u"QLineEdit { background: #F8FAFC; border: 1px solid #CBD5E1; border-radius: 7px; color: #0F172A; padding: 6px 10px; } QLineEdit::placeholder { color: #94A3B8; }"_q);
	field->setMinimumHeight(st::observerFieldHeight);
}

QLineEdit *MakeLightField(QWidget *parent, const QString &placeholder) {
	const auto field = new QLineEdit(parent);
	field->setPlaceholderText(placeholder);
	StyleLightField(field);
	return field;
}

ObserverSearch::ObserverSearch(QWidget *parent, const QString &placeholder)
: RpWidget(parent) {
	setFixedHeight(st::observerFieldHeight);
	MakeObserverTransparent(this);
	setAttribute(Qt::WA_TranslucentBackground);
	_field = new QLineEdit(this);
	_field->setPlaceholderText(placeholder);
	_field->setFrame(false);
	_field->setAutoFillBackground(false);
	_field->setAttribute(Qt::WA_TranslucentBackground);
	_field->setAttribute(Qt::WA_NoSystemBackground);
	_field->setAttribute(Qt::WA_OpaquePaintEvent, false);
	auto palette = _field->palette();
	palette.setColor(QPalette::Base, Qt::transparent);
	palette.setColor(QPalette::Text, QColor(0x0F, 0x17, 0x2A));
	palette.setColor(QPalette::PlaceholderText, QColor(0x94, 0xA3, 0xB8));
	_field->setPalette(palette);
	_field->setStyleSheet(u"QLineEdit { background: transparent; border: none; color: #0F172A; } QLineEdit::placeholder { color: #94A3B8; }"_q);
}

QLineEdit *ObserverSearch::field() const {
	return _field;
}

void ObserverSearch::setPlaceholderText(const QString &placeholder) {
	_field->setPlaceholderText(placeholder);
}

void ObserverSearch::resizeEvent(QResizeEvent *e) {
	_field->setGeometry(
		st::observerSearchInset,
		4,
		std::max(0, width() - st::observerSearchInset - st::observerPadding - 8),
		height() - 8);
}

void ObserverSearch::paintEvent(QPaintEvent *e) {
	Painter p(this);
	PainterHighQualityEnabler hq(p);
	p.setCompositionMode(QPainter::CompositionMode_Source);
	p.fillRect(rect(), Qt::transparent);
	p.setCompositionMode(QPainter::CompositionMode_SourceOver);
	auto path = QPainterPath();
	path.addRoundedRect(QRectF(rect()).adjusted(1., 1., -1., -1.), 8, 8);
	p.fillPath(path, QColor(0xFF, 0xFF, 0xFF));
	p.setPen(QPen(QColor(0xD5, 0xE5, 0xF2), 1.));
	p.drawPath(path);
	const auto icon = st::observerSearchIcon;
	const auto left = (st::observerSearchInset - icon) / 2;
	const auto top = (height() - icon) / 2;
	p.setPen(QPen(QColor(0x64, 0x74, 0x8B), 1.6));
	p.setBrush(Qt::NoBrush);
	p.drawEllipse(QRectF(left, top, icon - 4, icon - 4));
	p.drawLine(
		QPointF(left + icon - 5, top + icon - 5),
		QPointF(left + icon - 1, top + icon - 1));
}

LightLabel::LightLabel(
	QWidget *parent,
	const QString &text,
	QColor color,
	bool bold)
: RpWidget(parent)
, _text(text)
, _color(color)
, _bold(bold) {
	setAutoFillBackground(false);
	setAttribute(Qt::WA_TranslucentBackground);
	auto palette = this->palette();
	palette.setColor(QPalette::WindowText, color);
	setPalette(palette);
}

void LightLabel::setText(const QString &text) {
	_text = text;
	updateGeometry();
	update();
}

QString LightLabel::text() const {
	return _text;
}

QSize LightLabel::sizeHint() const {
	auto font = this->font();
	font.setBold(_bold);
	const auto metrics = QFontMetrics(font);
	return QSize(metrics.horizontalAdvance(_text) + 2, metrics.height() + 4);
}

void LightLabel::paintEvent(QPaintEvent *e) {
	Painter p(this);
	auto font = p.font();
	font.setBold(_bold);
	p.setFont(font);
	p.setPen(_color);
	p.drawText(rect(), Qt::AlignVCenter | Qt::AlignLeft, _text);
}

LightPillButton::LightPillButton(
	QWidget *parent,
	const QString &text,
	PillKind kind)
: QAbstractButton(parent)
, _kind(kind) {
	setLabel(text);
	setCursor(Qt::PointingHandCursor);
	setAutoFillBackground(false);
	setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
}

void LightPillButton::setKind(PillKind kind) {
	_kind = kind;
	update();
}

void LightPillButton::setLabel(const QString &text) {
	setText(text);
	updateGeometry();
	update();
}

void LightPillButton::setGlyph(PillGlyph glyph) {
	_glyph = glyph;
	updateGeometry();
	update();
}

QSize LightPillButton::sizeHint() const {
	const auto metrics = QFontMetrics(font());
	const auto glyph = (_glyph == PillGlyph::None)
		? 0
		: (st::observerGlyphSize + st::observerGlyphGap);
	return QSize(
		metrics.horizontalAdvance(text()) + st::observerPadding * 2 + glyph,
		st::observerPillHeight);
}

void LightPillButton::paintEvent(QPaintEvent *e) {
	Painter p(this);
	PainterHighQualityEnabler hq(p);
	auto path = QPainterPath();
	const auto tab = (_kind == PillKind::TabOn
		|| _kind == PillKind::TabOnGreen
		|| _kind == PillKind::TabOff);
	const auto radius = tab ? height() / 2. : 8.;
	path.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
	p.fillPath(path, PillFill(_kind, underMouse()));
	p.setPen(QPen(PillBorder(_kind), (_kind == PillKind::RowOn) ? 2. : 1.));
	p.drawPath(path);
	auto textRect = rect();
	if (_glyph != PillGlyph::None) {
		const auto glyph = QRectF(
			st::observerPadding,
			(height() - st::observerGlyphSize) / 2.,
			st::observerGlyphSize,
			st::observerGlyphSize);
		PaintKindGlyph(p, glyph, _glyph, PillText(_kind));
		textRect.adjust(
			st::observerPadding + st::observerGlyphSize + st::observerGlyphGap,
			0,
			-st::observerPadding,
			0);
		p.setPen(PillText(_kind));
		p.drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft, text());
		return;
	}
	p.setPen(PillText(_kind));
	const auto align = (_kind == PillKind::Row || _kind == PillKind::RowOn)
		? (Qt::AlignVCenter | Qt::AlignLeft)
		: Qt::AlignCenter;
	if (_kind == PillKind::Row || _kind == PillKind::RowOn) {
		textRect.adjust(st::observerPadding, 0, -st::observerPadding, 0);
	}
	p.drawText(textRect, align, text());
}

LightToggleSwitch::LightToggleSwitch(QWidget *parent, bool green)
: QAbstractButton(parent)
, _green(green) {
	setCheckable(true);
	setCursor(Qt::PointingHandCursor);
	setFixedSize(st::observerSwitchWidth, st::observerSwitchHeight);
}

QSize LightToggleSwitch::sizeHint() const {
	return QSize(st::observerSwitchWidth, st::observerSwitchHeight);
}

void LightToggleSwitch::paintEvent(QPaintEvent *e) {
	Painter p(this);
	PainterHighQualityEnabler hq(p);
	const auto on = isChecked();
	const auto fill = on
		? (_green ? QColor(0x05, 0x96, 0x69) : QColor(0x25, 0x63, 0xEB))
		: QColor(0xCB, 0xD5, 0xE1);
	p.setPen(Qt::NoPen);
	p.setBrush(fill);
	p.drawRoundedRect(rect(), height() / 2., height() / 2.);
	const auto knob = st::observerSwitchKnob;
	const auto y = (height() - knob) / 2;
	const auto x = on ? (width() - knob - y) : y;
	p.setBrush(QColor(0xFF, 0xFF, 0xFF));
	p.drawEllipse(QRect(x, y, knob, knob));
}

LightCard::LightCard(QWidget *parent, QColor border)
: RpWidget(parent)
, _border(border) {
	MakeObserverTransparent(this);
}

LightHeader::LightHeader(QWidget *parent)
: RpWidget(parent) {
	setFixedHeight(st::observerHeaderHeight);
	setAutoFillBackground(false);
	setAttribute(Qt::WA_OpaquePaintEvent);
}

void LightHeader::paintEvent(QPaintEvent *e) {
	Painter p(this);
	p.fillRect(rect(), QColor(0xFF, 0xFF, 0xFF));
	p.fillRect(
		QRect(0, height() - 1, width(), 1),
		QColor(0xE5, 0xE7, 0xEB));
}

void LightCard::paintEvent(QPaintEvent *e) {
	Painter p(this);
	PainterHighQualityEnabler hq(p);
	auto path = QPainterPath();
	path.addRoundedRect(
		QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5),
		st::observerCardRadius,
		st::observerCardRadius);
	p.fillPath(path, QColor(0xFF, 0xFF, 0xFF));
	p.setPen(QPen(_border, 1.));
	p.drawPath(path);
}

LightDialog::LightDialog(QWidget *parent)
: QDialog(parent) {
	PaintLightSurface(this, QColor(0xFF, 0xFF, 0xFF));
}

void LightDialog::paintEvent(QPaintEvent *e) {
	Painter p(this);
	p.fillRect(rect(), QColor(0xFF, 0xFF, 0xFF));
}

} // namespace Ayu::Observer
