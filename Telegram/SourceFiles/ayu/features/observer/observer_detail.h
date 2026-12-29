// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ui/rp_widget.h"

namespace Window {
class SessionController;
} // namespace Window

namespace Ayu::Observer {

class DetailPanel final : public Ui::RpWidget {
public:
	DetailPanel(
		QWidget *parent,
		not_null<Window::SessionController*> controller);

	void showPeer(std::int64_t peerId);
	void refresh();

protected:
	void paintEvent(QPaintEvent *e) override;

private:
	void rebuild();

	const not_null<Window::SessionController*> _controller;
	std::int64_t _peerId = 0;
	int _tab = 0;
	std::int64_t _onlyUser = 0;
	QString _linkFilter;
	int _linkKind = 0;

};

} // namespace Ayu::Observer
