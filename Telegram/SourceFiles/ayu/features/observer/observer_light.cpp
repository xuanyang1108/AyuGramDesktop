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

#include <QtGui/QPainterPath>

namespace Ayu::Observer {
namespace {

[[nodiscard]] QColor PillFill(PillKind kind, bool hover) {
	switch (kind) {
	case PillKind::Primary: return hover ? QColor(0x1D, 0x4E, 0xD8) : QColor(0x25, 0x63, 0xEB);
	case PillKind::Green: return QColor(0xEC, 0xFD, 0xF5);
	case PillKind::TabOn: return QColor(0x25, 0x63, 0xEB);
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
	case PillKind::TabOn: return QColor(0xFF, 0xFF, 0xFF);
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
	case PillKind::Green: return QColor(0x6E, 0xE7, 0xB7);
	case PillKind::RowOn: return QColor(0x3B, 0x82, 0xF6);
	case PillKind::TabOff:
	case PillKind::Row:
	case PillKind::Ghost: break;
	}
	return QColor(0xE2, 0xE8, 0xF0);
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

QSize LightPillButton::sizeHint() const {
	const auto metrics = QFontMetrics(font());
	return QSize(
		metrics.horizontalAdvance(text()) + st::observerPadding * 2,
		st::observerPillHeight);
}

void LightPillButton::paintEvent(QPaintEvent *e) {
	Painter p(this);
	PainterHighQualityEnabler hq(p);
	auto path = QPainterPath();
	const auto radius = (_kind == PillKind::TabOn || _kind == PillKind::TabOff)
		? height() / 2.
		: 8.;
	path.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
	p.fillPath(path, PillFill(_kind, underMouse()));
	p.setPen(QPen(PillBorder(_kind), (_kind == PillKind::RowOn) ? 2. : 1.));
	p.drawPath(path);
	p.setPen(PillText(_kind));
	const auto align = (_kind == PillKind::Row || _kind == PillKind::RowOn)
		? (Qt::AlignVCenter | Qt::AlignLeft)
		: Qt::AlignCenter;
	const auto textRect = (_kind == PillKind::Row || _kind == PillKind::RowOn)
		? rect().adjusted(st::observerPadding, 0, -st::observerPadding, 0)
		: rect();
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
	PaintLightSurface(this, QColor(0xFF, 0xFF, 0xFF));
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
