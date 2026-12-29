// This file is part of AyuGram Desktop.
#pragma once

#include "base/object_ptr.h"
#include "data/data_msg_id.h"
#include "ui/rp_widget.h"

#include <QtCore/QString>

#include <memory>

class PeerData;
class UserData;

namespace Webview {
class Window;
} // namespace Webview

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
	void showPunish(
			PeerData *peer,
			UserData *targetUser = nullptr,
			MsgId messageId = MsgId(),
			const QString &targetName = QString());
	void goBack();
	void setWidthDrag(Fn<void(int globalX, int phase)> drag);

protected:
	void paintEvent(QPaintEvent *e) override;
	void resizeEvent(QResizeEvent *e) override;
	void showEvent(QShowEvent *e) override;
	void hideEvent(QHideEvent *e) override;

private:
	void ensureWebview();
	void updateLayout();
	void reloadPage();
	void openInBrowser();
	void navigateForCurrentPeer(bool force);
	void syncGroupInWebview(bool force);
	void showFallback(const QString &message);

	const not_null<Window::SessionController*> _controller;
	PeerData *_peer = nullptr;
	QString _lastNavigatedChatId;
	QString _lastSyncedChatId;
	QString _pendingUrl;
	bool _webviewReady = false;
	bool _fallbackShown = false;
	Fn<void(int, int)> _widthDrag;

	class Header;
	class DragEdge;
	class Fallback;
	object_ptr<Header> _header;
	object_ptr<Ui::RpWidget> _container;
	object_ptr<Fallback> _fallback;
	object_ptr<DragEdge> _drag;
	std::unique_ptr<Webview::Window> _webview;

};

} // namespace Mile
