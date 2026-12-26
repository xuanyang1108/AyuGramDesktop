// This file is part of AyuGram Desktop.
#include "ayu/mile/mile_panel.h"

#include "ayu/mile/mile_store.h"

#include "data/data_changes.h"
#include "data/data_peer.h"
#include "main/main_session.h"
#include "settings.h"
#include "styles/style_widgets.h"
#include "styles/style_window.h"
#include "ui/painter.h"
#include "ui/widgets/buttons.h"
#include "webview/webview_embed.h"
#include "webview/webview_interface.h"
#include "window/window_session_controller.h"

#include <QtCore/QDir>
#include <QtCore/QPointer>
#include <QtCore/QUrl>
#include <QtGui/QCursor>
#include <QtGui/QDesktopServices>
#include <QtGui/QHideEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QShowEvent>

#include <algorithm>

namespace Mile {
namespace {

constexpr auto kAdminBaseUrl = "https://app.mile2026.top";
constexpr auto kToolbarHeight = 40;
constexpr auto kDragEdgeWidth = 8;

const QColor kPanelBg(230, 238, 232);
const QColor kAccentGreen(0x16, 0xA3, 0x4A);
const QColor kAccentGreenHover(0x15, 0x80, 0x3D);
const QColor kBtnBg(255, 255, 255, 195);
const QColor kBtnHover(255, 255, 255, 245);
const QColor kBtnBorder(0xC6, 0xD6, 0xCA);

QString SanitizeChatId(const QString &raw) {
	QString out;
	out.reserve(raw.size());
	for (const auto ch : raw) {
		if (ch.isDigit() || ch == QLatin1Char('-')) {
			out.append(ch);
		}
	}
	return out;
}

class ToolButton final : public Ui::AbstractButton {
public:
	ToolButton(QWidget *parent, const QString &label, int widthPx, bool accent = false)
	: AbstractButton(parent)
	, _label(label)
	, _accent(accent) {
		resize(style::ConvertScale(widthPx), style::ConvertScale(26));
		setCursor(style::cur_pointer);
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		Painter p(this);
		p.setRenderHint(QPainter::Antialiasing, true);
		const auto r = rect().adjusted(0, 0, -1, -1);
		const auto radius = style::ConvertScale(6);
		if (_accent) {
			p.setPen(Qt::NoPen);
			p.setBrush(isOver() ? kAccentGreenHover : kAccentGreen);
			p.drawRoundedRect(r, radius, radius);
			p.setPen(Qt::white);
		} else {
			p.setPen(QPen(kBtnBorder, 1));
			p.setBrush(isOver() ? kBtnHover : kBtnBg);
			p.drawRoundedRect(r, radius, radius);
			p.setPen(QColor(0x1F, 0x29, 0x37));
		}
		p.setFont(st::normalFont);
		p.drawText(rect(), Qt::AlignCenter, _label);
	}

private:
	QString _label;
	bool _accent = false;

};

} // namespace

class Panel::Header final : public Ui::RpWidget {
public:
	Header(QWidget *parent, not_null<Window::SessionController*> controller)
	: RpWidget(parent)
	, _controller(controller)
	, _back(this, u"←"_q, 28)
	, _reload(this, u"↻"_q, 28)
	, _browser(this, u"浏览器"_q, 54) {
		_back->setClickedCallback([=] { _backClicks.fire({}); });
		_reload->setClickedCallback([=] { _reloadClicks.fire({}); });
		_browser->setClickedCallback([=] { _browserClicks.fire({}); });
	}

	void showPeer(PeerData *peer) {
		_peer = peer;
		_watch.destroy();
		if (peer) {
			_controller->session().downloaderTaskFinished(
			) | rpl::on_next([=] { update(); }, _watch);
			using Flag = Data::PeerUpdate::Flag;
			_controller->session().changes().peerUpdates(
				Flag::Name | Flag::Photo
			) | rpl::filter([=](const Data::PeerUpdate &update) {
				return update.peer == _peer;
			}) | rpl::on_next([=] {
				update();
			}, _watch);
		}
		update();
	}

	[[nodiscard]] rpl::producer<> backClicks() const {
		return _backClicks.events();
	}
	[[nodiscard]] rpl::producer<> reloadClicks() const {
		return _reloadClicks.events();
	}
	[[nodiscard]] rpl::producer<> browserClicks() const {
		return _browserClicks.events();
	}

protected:
	void resizeEvent(QResizeEvent *e) override {
		const auto gap = style::ConvertScale(5);
		const auto rightPad = style::ConvertScale(10);
		auto x = width() - rightPad;
		const auto place = [&](not_null<ToolButton*> btn) {
			x -= btn->width();
			btn->move(x, (height() - btn->height()) / 2);
			x -= gap;
		};
		place(_browser.data());
		place(_reload.data());
		place(_back.data());
		_buttonsLeft = x;
		RpWidget::resizeEvent(e);
	}

	void paintEvent(QPaintEvent *e) override {
		Painter p(this);
		p.fillRect(rect(), kPanelBg);
		p.fillRect(0, 0, st::lineWidth, height(), st::shadowFg);
		p.fillRect(0, height() - st::lineWidth, width(), st::lineWidth, st::shadowFg);

		const auto leftPad = style::ConvertScale(10);
		const auto photoSize = style::ConvertScale(26);
		const auto textRight = std::max(leftPad, _buttonsLeft - style::ConvertScale(6));

		if (!_peer) {
			p.setPen(QColor(0x1F, 0x29, 0x37));
			p.setFont(st::semiboldFont);
			p.drawText(
				QRect(leftPad, 0, std::max(0, textRight - leftPad), height()),
				Qt::AlignVCenter | Qt::AlignLeft,
				st::semiboldFont->elided(u"弥勒群管理后台"_q, std::max(0, textRight - leftPad)));
			return;
		}

		const auto photoTop = (height() - photoSize) / 2;
		_peer->paintUserpic(p, _userpic, leftPad, photoTop, photoSize);

		const auto textLeft = leftPad + photoSize + style::ConvertScale(8);
		const auto textWidth = std::max(0, textRight - textLeft);
		p.setPen(QColor(0x11, 0x18, 0x27));
		p.setFont(st::semiboldFont);
		p.drawText(
			QRect(textLeft, 0, textWidth, height()),
			Qt::AlignVCenter | Qt::AlignLeft,
			st::semiboldFont->elided(_peer->name(), textWidth));
	}

private:
	const not_null<Window::SessionController*> _controller;
	PeerData *_peer = nullptr;
	Ui::PeerUserpicView _userpic;
	object_ptr<ToolButton> _back;
	object_ptr<ToolButton> _reload;
	object_ptr<ToolButton> _browser;
	int _buttonsLeft = 0;
	rpl::event_stream<> _backClicks;
	rpl::event_stream<> _reloadClicks;
	rpl::event_stream<> _browserClicks;
	rpl::lifetime _watch;

};

class Panel::Fallback final : public Ui::RpWidget {
public:
	explicit Fallback(QWidget *parent)
	: RpWidget(parent)
	, _openBtn(this, u"一键打开网页后台"_q, 168, true) {
		_openBtn->resize(style::ConvertScale(168), style::ConvertScale(36));
		_openBtn->setClickedCallback([=] {
			QDesktopServices::openUrl(QUrl(QString::fromLatin1(kAdminBaseUrl) + u"/"_q));
		});
	}

	void setMessage(const QString &message) {
		_message = message;
		update();
	}

protected:
	void resizeEvent(QResizeEvent *e) override {
		_openBtn->move(
			(width() - _openBtn->width()) / 2,
			height() / 2 + style::ConvertScale(24));
		RpWidget::resizeEvent(e);
	}

	void paintEvent(QPaintEvent *e) override {
		Painter p(this);
		p.fillRect(rect(), kPanelBg);
		p.fillRect(0, 0, st::lineWidth, height(), st::shadowFg);

		const auto pad = style::ConvertScale(24);
		const auto cardW = std::max(0, width() - pad * 2);
		p.setPen(QColor(0x11, 0x18, 0x27));
		p.setFont(st::semiboldFont);
		p.drawText(
			QRect(pad, height() / 2 - style::ConvertScale(64), cardW, style::ConvertScale(28)),
			Qt::AlignCenter,
			u"弥勒网页后台"_q);

		p.setPen(QColor(0x4B, 0x55, 0x63));
		p.setFont(st::normalFont);
		p.drawText(
			QRect(pad, height() / 2 - style::ConvertScale(34), cardW, style::ConvertScale(48)),
			Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap,
			_message);
	}

private:
	QString _message;
	object_ptr<ToolButton> _openBtn;

};

class Panel::DragEdge final : public Ui::RpWidget {
public:
	explicit DragEdge(QWidget *parent)
	: RpWidget(parent) {
		setCursor(Qt::SizeHorCursor);
		setMouseTracking(true);
	}

	Fn<void(int, int)> drag;

protected:
	void paintEvent(QPaintEvent *e) override {
		if (_pressed) {
			Painter p(this);
			p.fillRect(width() - 3, 0, 3, height(), QColor(0x16, 0xA3, 0x4A, 140));
		}
	}
	void mousePressEvent(QMouseEvent *e) override {
		if (e->button() == Qt::LeftButton) {
			_pressed = true;
			update();
			if (drag) {
				drag(QCursor::pos().x(), 1);
			}
			e->accept();
		}
	}
	void mouseMoveEvent(QMouseEvent *e) override {
		if (_pressed && (e->buttons() & Qt::LeftButton) && drag) {
			drag(QCursor::pos().x(), 0);
			e->accept();
		}
	}
	void mouseReleaseEvent(QMouseEvent *e) override {
		if (e->button() == Qt::LeftButton && _pressed) {
			_pressed = false;
			update();
			if (drag) {
				drag(QCursor::pos().x(), -1);
			}
			e->accept();
		}
	}

private:
	bool _pressed = false;

};

Panel::Panel(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: RpWidget(parent)
, _controller(controller)
, _header(this, controller)
, _container(this)
, _fallback(this)
, _drag(this) {
	_fallback->hide();
	_header->backClicks(
	) | rpl::on_next([=] {
		goBack();
	}, lifetime());
	_header->reloadClicks(
	) | rpl::on_next([=] {
		reloadPage();
	}, lifetime());
	_header->browserClicks(
	) | rpl::on_next([=] {
		openInBrowser();
	}, lifetime());
	_drag->drag = [=](int globalX, int phase) {
		if (_widthDrag) {
			_widthDrag(globalX, phase);
		}
	};
	updateLayout();
}

Panel::~Panel() = default;

void Panel::setPeer(PeerData *peer) {
	if (peer == _peer) {
		_header->showPeer(peer);
		return;
	}
	_peer = peer;
	_header->showPeer(peer);
	if (isVisible()) {
		ensureWebview();
		syncGroupInWebview(false);
	}
}

PeerData *Panel::peer() const {
	return _peer;
}

void Panel::showPunish(PeerData *peer) {
	if (peer) {
		_peer = peer;
		_header->showPeer(peer);
	}
	_lastSyncedChatId.clear();
	const auto targetUrl = QString::fromLatin1(kAdminBaseUrl) + u"/members"_q;
	if (_webview) {
		_webview->navigate(targetUrl);
	} else {
		_pendingRoute = u"/members"_q;
		if (isVisible()) {
			ensureWebview();
		}
	}
}

void Panel::goBack() {
	if (_webview) {
		_webview->eval("window.history.back();");
	}
}

void Panel::setWidthDrag(Fn<void(int globalX, int phase)> drag) {
	_widthDrag = std::move(drag);
}

void Panel::reloadPage() {
	if (_webview) {
		_webview->eval("window.location.reload();");
	} else if (_fallbackShown) {
		_fallbackShown = false;
		_fallback->hide();
		ensureWebview();
	}
}

void Panel::openInBrowser() {
	QDesktopServices::openUrl(QUrl(QString::fromLatin1(kAdminBaseUrl) + u"/"_q));
}

void Panel::ensureWebview() {
	if (_webview || _fallbackShown) {
		return;
	}
	const auto available = Webview::Availability();
	if (available.error != Webview::Available::Error::None) {
		showFallback(u"当前系统缺少 Microsoft Edge WebView2 运行时，无法在右侧直接内嵌网页后台。"_q);
		return;
	}
	const auto storageDir = cWorkingDir() + u"tdata/mile_webview"_q;
	QDir().mkpath(storageDir);
	_container->show();
	_webview = std::make_unique<Webview::Window>(
		_container.data(),
		Webview::WindowConfig{
			.opaqueBg = kPanelBg,
			.storageId = Webview::StorageId{
				.path = storageDir,
				.token = QByteArrayLiteral("mile_admin"),
			},
		});
	if (!_webview || !_webview->widget()) {
		_webview = nullptr;
		showFallback(u"内嵌网页后台初始化失败，请点击下方按钮在浏览器中打开。"_q);
		return;
	}

	const auto guard = QPointer<Panel>(this);
	const auto raw = _webview.get();
	QObject::connect(raw->widget(), &QObject::destroyed, this, [=] {
		if (!guard || guard->_webview.get() != raw) {
			return;
		}
		guard->_webview = nullptr;
		guard->_webviewReady = false;
		guard->showFallback(u"内嵌网页后台进程已退出，请点击右上角刷新或直接用浏览器打开。"_q);
	});

	raw->setNavigationStartHandler([=](const QString &uri, bool newWindow) {
		if (newWindow) {
			QDesktopServices::openUrl(QUrl(uri));
			return false;
		}
		return true;
	});
	raw->setNavigationDoneHandler([=](bool success) {
		if (!guard) {
			return;
		}
		guard->_webviewReady = true;
		if (success) {
			guard->syncGroupInWebview(true);
		}
	});

	updateLayout();
	raw->widget()->show();
	_drag->raise();

	const auto route = _pendingRoute.isEmpty() ? u"/"_q : _pendingRoute;
	_pendingRoute.clear();
	raw->navigate(QString::fromLatin1(kAdminBaseUrl) + route);
}

void Panel::syncGroupInWebview(bool force) {
	if (!_webview || !_webviewReady || !_peer) {
		return;
	}
	if (!_peer->isChat() && !_peer->isMegagroup()) {
		return;
	}
	const auto chatId = SanitizeChatId(BotChatId(_peer));
	if (chatId.isEmpty() || (!force && chatId == _lastSyncedChatId)) {
		return;
	}
	_lastSyncedChatId = chatId;

	const auto script = QString::fromUtf8(R"JS(
(async function(targetChatId){
  try {
    if (location.pathname.indexOf('/login') === 0) return;
    if (window.__mileSyncedChatId === targetChatId) return;
    const res = await fetch('/api/v1?action=groups', { credentials: 'same-origin' });
    if (!res.ok) return;
    const data = await res.json();
    if (!data || !data.ok || !Array.isArray(data.groups)) return;
    const stripped = targetChatId.replace(/^-100/, '');
    const g = data.groups.find(function(x){
      const cid = String(x.chatId || x.chat_id || '');
      return cid === targetChatId || ('-100' + cid) === targetChatId || cid === stripped;
    });
    if (!g || !g.id) return;
    window.__mileSyncedChatId = targetChatId;
    const cur = (document.cookie.match(/(?:^|; )qun_group=([^;]*)/) || [])[1] || '';
    if (decodeURIComponent(cur) === String(g.id)) return;
    document.cookie = 'qun_group=' + encodeURIComponent(String(g.id)) + '; path=/; max-age=2592000; SameSite=Lax';
    try {
      const meRes = await fetch('/api/v1?action=me', { credentials: 'same-origin' });
      const me = meRes.ok ? await meRes.json() : null;
      if (me && me.csrfToken) {
        await fetch('/api/v1', {
          method: 'POST',
          credentials: 'same-origin',
          headers: { 'content-type': 'application/json', 'x-csrf-token': me.csrfToken },
          body: JSON.stringify({ action: 'select_group', input: { groupId: g.id, chatId: g.chatId || targetChatId } })
        }).catch(function(){});
      }
    } catch (e) {}
    if (sessionStorage.getItem('__mileReloadedFor') !== String(g.id)) {
      sessionStorage.setItem('__mileReloadedFor', String(g.id));
      location.reload();
    }
  } catch (e) {}
})('%1');
)JS").arg(chatId);
	_webview->eval(script.toUtf8());
}

void Panel::showFallback(const QString &message) {
	_fallbackShown = true;
	_container->hide();
	_fallback->setMessage(message);
	_fallback->show();
	updateLayout();
	_drag->raise();
}

void Panel::updateLayout() {
	const auto headerH = style::ConvertScale(kToolbarHeight);
	const auto dragW = style::ConvertScale(kDragEdgeWidth);
	_header->setGeometry(0, 0, width(), headerH);
	const auto bodyRect = QRect(
		st::lineWidth,
		headerH,
		std::max(0, width() - st::lineWidth - dragW),
		std::max(0, height() - headerH));
	_container->setGeometry(bodyRect);
	_fallback->setGeometry(bodyRect);
	if (_webview && _webview->widget()) {
		_webview->widget()->setGeometry(_container->rect());
	}
	_drag->setGeometry(std::max(0, width() - dragW), 0, dragW, height());
	_drag->raise();
}

void Panel::paintEvent(QPaintEvent *e) {
	Painter p(this);
	p.fillRect(rect(), kPanelBg);
	p.fillRect(0, 0, st::lineWidth, height(), st::shadowFg);
}

void Panel::resizeEvent(QResizeEvent *e) {
	updateLayout();
	RpWidget::resizeEvent(e);
}

void Panel::showEvent(QShowEvent *e) {
	RpWidget::showEvent(e);
	ensureWebview();
	if (!_fallbackShown) {
		_container->show();
		if (_webview && _webview->widget()) {
			_webview->widget()->show();
		}
	}
	updateLayout();
	syncGroupInWebview(false);
}

void Panel::hideEvent(QHideEvent *e) {
	if (_webview && _webview->widget()) {
		_webview->widget()->hide();
	}
	_container->hide();
	RpWidget::hideEvent(e);
}

} // namespace Mile
