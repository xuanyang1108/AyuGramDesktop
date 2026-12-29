// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ui/rp_widget.h"

#include <QtWidgets/QAbstractButton>
#include <QtWidgets/QDialog>
#include <QtGui/QPainter>
#include <QtWidgets/QLineEdit>

namespace Ayu::Observer {

enum class PillKind {
	Ghost,
	Primary,
	Green,
	TabOn,
	TabOff,
	Row,
	RowOn,
};

class LightLabel final : public Ui::RpWidget {
public:
	LightLabel(QWidget *parent, const QString &text, QColor color, bool bold = false);

	void setText(const QString &text);
	[[nodiscard]] QString text() const;

protected:
	void paintEvent(QPaintEvent *e) override;
	QSize sizeHint() const override;

private:
	QString _text;
	QColor _color;
	bool _bold = false;

};

class LightPillButton final : public QAbstractButton {
public:
	LightPillButton(QWidget *parent, const QString &text, PillKind kind);

	void setKind(PillKind kind);
	void setLabel(const QString &text);

protected:
	void paintEvent(QPaintEvent *e) override;
	QSize sizeHint() const override;

private:
	PillKind _kind = PillKind::Ghost;

};

class LightToggleSwitch final : public QAbstractButton {
public:
	explicit LightToggleSwitch(QWidget *parent, bool green = false);

protected:
	void paintEvent(QPaintEvent *e) override;
	QSize sizeHint() const override;

private:
	bool _green = false;

};

class LightCard final : public Ui::RpWidget {
public:
	explicit LightCard(QWidget *parent, QColor border = QColor(0xE2, 0xE8, 0xF0));

protected:
	void paintEvent(QPaintEvent *e) override;

private:
	QColor _border;

};

class LightDialog : public QDialog {
public:
	explicit LightDialog(QWidget *parent);

protected:
	void paintEvent(QPaintEvent *e) override;

};

void PaintLightSurface(QWidget *widget, QColor color);
void PaintChatWallpaper(QPainter &p, const QRect &rect);
void StyleLightField(QLineEdit *field);
[[nodiscard]] QLineEdit *MakeLightField(QWidget *parent, const QString &placeholder);

} // namespace Ayu::Observer
