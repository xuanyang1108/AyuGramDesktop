/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/object_ptr.h"
#include "ui/rp_widget.h"

namespace Ui {
class LinkButton;
class ScrollArea;
} // namespace Ui

namespace Window {
class Controller;
} // namespace Window

namespace Ayu::InboxSummary {

class Panel final : public Ui::RpWidget {
public:
	Panel(QWidget *parent, not_null<Window::Controller*> window);
	~Panel();

protected:
	void paintEvent(QPaintEvent *e) override;
	void resizeEvent(QResizeEvent *e) override;

private:
	[[nodiscard]] int headerHeight() const;
	void layoutList();

	const not_null<Window::Controller*> _window;
	object_ptr<Ui::ScrollArea> _scroll;
	class Rows;
	Rows *_rows = nullptr;
	Ui::LinkButton *_log = nullptr;

};

} // namespace Ayu::InboxSummary
