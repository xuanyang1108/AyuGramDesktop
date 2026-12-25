// This file is part of AyuGram Desktop.
#pragma once

#include "ayu/mile/mile_store.h"
#include "base/object_ptr.h"
#include "base/unique_qptr.h"
#include "ui/rp_widget.h"
#include "ui/widgets/popup_menu.h"
#include "ui/widgets/scroll_area.h"
#include "ui/wrap/vertical_layout.h"

class PeerData;

namespace Window {
class SessionController;
} // namespace Window

namespace Mile {

class Panel final : public Ui::RpWidget {
public:
	Panel(
		QWidget *parent,
		not_null<Window::SessionController*> controller);

	~Panel();

	void setPeer(PeerData *peer);
	[[nodiscard]] PeerData *peer() const;
	void showPunish(PeerData *peer);
	void goBack();
	void setWidthDrag(Fn<void(int globalX, int phase)> drag);

	class MediaWell;

protected:
	void paintEvent(QPaintEvent *e) override;
	void resizeEvent(QResizeEvent *e) override;

private:
	void rebuild();
	void openPage(int page);
	void refreshAuth();
	void startOneClickLink();
	void syncBackendNow();

	const not_null<Window::SessionController*> _controller;
	PeerData *_peer = nullptr;
	GroupConfig _config;
	int _page = 0;
	bool _sectionOpen[6] = {};
	int _memberTab = 0;
	bool _botKnown = false;
	bool _botOk = false;
	int _authEpoch = 0;
	int _linkPollEpoch = 0;
	Fn<void(int, int)> _widthDrag;

	class Header;
	class DragEdge;
	object_ptr<Header> _header;
	object_ptr<Ui::ScrollArea> _scroll;
	object_ptr<DragEdge> _drag;
	Ui::VerticalLayout *_inner = nullptr;
	base::unique_qptr<Ui::PopupMenu> _menu;

};

} // namespace Mile
