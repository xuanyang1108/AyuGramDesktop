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

class Panel final : public Ui::RpWidget {
public:
	Panel(
		QWidget *parent,
		not_null<Window::SessionController*> controller);
	~Panel();

	void refresh();
	void rebuildSoon();

private:
	void rebuild();
	void showCollectMenu(std::int64_t peerId, QPoint globalPos);
	void showRulesMenu();
	void showBotDialog();
	void jumpTo(std::int64_t peerId, int messageId);

	const not_null<Window::SessionController*> _controller;
	int _page = 0;
	int _previewTab = 0;
	int _proxyTab = 0;

};

} // namespace Ayu::Observer
