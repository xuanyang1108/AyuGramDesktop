// This file is part of AyuGram Desktop.
#include "ayu/mile/mile_panel.h"

#include "ayu/mile/mile_store.h"

#include "data/data_changes.h"
#include "data/data_msg_id.h"
#include "data/data_peer.h"
#include "data/data_user.h"
#include "main/main_session.h"
#include "settings.h"
#include "styles/style_info.h"
#include "styles/style_widgets.h"
#include "styles/style_window.h"
#include "ui/painter.h"
#include "ui/widgets/buttons.h"
#include "webview/webview_embed.h"
#include "webview/webview_interface.h"
#include "window/window_session_controller.h"

#include <QtCore/QDir>
#include <QtCore/QList>
#include <QtCore/QPair>
#include <QtCore/QPointer>
#include <QtCore/QUrl>
#include <QtCore/QUrlQuery>
#include <QtGui/QCursor>
#include <QtGui/QDesktopServices>
#include <QtGui/QFontMetrics>
#include <QtGui/QHideEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QShowEvent>

#include <algorithm>

namespace Mile {
namespace {

constexpr auto kAdminBaseUrl = "https://app.mile2026.top";
constexpr auto kEmbedQueryKey = "embed";
constexpr auto kEmbedQueryValue = "desktop";
constexpr auto kChatIdQueryKey = "tgChatId";
constexpr auto kPunishPath = "/members/moderation-center";
constexpr auto kDragEdgeWidth = 8;

const QColor kPanelBg(0xEF, 0xF5, 0xF2);
const QColor kAccentGreen(0x2E, 0x6F, 0x5B);
const QColor kAccentGreenHover(0x24, 0x59, 0x49);
const QColor kBtnBg(255, 255, 255);
const QColor kBtnHover(0xF3, 0xF8, 0xF5);
const QColor kBtnBorder(0xD9, 0xE6, 0xE0);
const QColor kSubtleText(0x6B, 0x72, 0x80);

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

QString GroupChatIdForPeer(PeerData *peer) {
	if (!peer || (!peer->isChat() && !peer->isMegagroup())) {
		return {};
	}
	return SanitizeChatId(BotChatId(peer));
}

QString BuildEmbeddedUrl(
		PeerData *peer,
		const QString &path = u"/"_q,
		const QList<QPair<QString, QString>> &extraQuery = {}) {
	QUrl url(QString::fromLatin1(kAdminBaseUrl) + path);
	QUrlQuery query;
	query.addQueryItem(
		QString::fromLatin1(kEmbedQueryKey),
		QString::fromLatin1(kEmbedQueryValue));
	const auto chatId = GroupChatIdForPeer(peer);
	if (!chatId.isEmpty()) {
		query.addQueryItem(QString::fromLatin1(kChatIdQueryKey), chatId);
	}
	for (const auto &[k, v] : extraQuery) {
		if (!v.isEmpty()) {
			query.addQueryItem(
				k,
				QString::fromLatin1(QUrl::toPercentEncoding(v)));
		}
	}
	url.setQuery(query);
	return url.toString(QUrl::FullyEncoded);
}

QString BuildBrowserUrl(PeerData *peer) {
	QUrl url(QString::fromLatin1(kAdminBaseUrl) + u"/"_q);
	const auto chatId = GroupChatIdForPeer(peer);
	if (!chatId.isEmpty()) {
		QUrlQuery query;
		query.addQueryItem(QString::fromLatin1(kChatIdQueryKey), chatId);
		url.setQuery(query);
	}
	return url.toString(QUrl::FullyEncoded);
}

class ToolButton final : public Ui::AbstractButton {
public:
	ToolButton(QWidget *parent, const QString &label, int widthPx, bool accent = false)
	: AbstractButton(parent)
	, _label(label)
	, _accent(accent) {
		resize(style::ConvertScale(widthPx), style::ConvertScale(28));
		setCursor(style::cur_pointer);
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		Painter p(this);
		p.setRenderHint(QPainter::Antialiasing, true);
		const auto r = rect().adjusted(0, 0, -1, -1);
		const auto radius = style::ConvertScale(7);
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
		auto f = st::normalFont->f;
		f.setPixelSize(std::max(1, style::ConvertScale(12)));
		p.setFont(f);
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
	, _reload(this, u"刷新"_q, 48, false)
	, _browser(this, u"登录网页后台"_q, 98, true) {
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

	[[nodiscard]] rpl::producer<> reloadClicks() const {
		return _reloadClicks.events();
	}
	[[nodiscard]] rpl::producer<> browserClicks() const {
		return _browserClicks.events();
	}

protected:
	void resizeEvent(QResizeEvent *e) override {
		const auto gap = style::ConvertScale(6);
		const auto rightPad = style::ConvertScale(12);
		auto x = width() - rightPad;
		const auto place = [&](not_null<ToolButton*> btn) {
			x -= btn->width();
			btn->move(x, (height() - btn->height()) / 2);
			x -= gap;
		};
		place(_browser.data());
		place(_reload.data());
		_buttonsLeft = x;
		RpWidget::resizeEvent(e);
	}

	void paintEvent(QPaintEvent *e) override {
		Painter p(this);
		p.fillRect(rect(), st::topBarBg);
		p.fillRect(0, 0, st::lineWidth, height(), st::shadowFg);
		p.fillRect(0, height() - st::lineWidth, width(), st::lineWidth, st::shadowFg);

		const auto leftPad = style::ConvertScale(12);
		const auto photoSize = style::ConvertScale(32);
		const auto textRight = std::max(leftPad, _buttonsLeft - style::ConvertScale(8));
		const auto syncText = u"同步自网页后台"_q;

		auto syncFont = st::normalFont->f;
		syncFont.setPixelSize(std::max(1, style::ConvertScale(11)));
		const auto syncMetrics = QFontMetrics(syncFont);
		const auto syncW = syncMetrics.horizontalAdvance(syncText);
		const auto syncGap = style::ConvertScale(8);

		auto textLeft = leftPad;
		QString title = u"弥勒群管理后台"_q;
		if (_peer) {
			const auto photoTop = (height() - photoSize) / 2;
			_peer->paintUserpic(p, _userpic, leftPad, photoTop, photoSize);
			textLeft = leftPad + photoSize + style::ConvertScale(10);
			title = _peer->name();
		}

		const auto availWidth = std::max(0, textRight - textLeft);
		if (availWidth <= 0) {
			return;
		}

		const auto minNameW = style::ConvertScale(48);
		const auto showSync = (availWidth >= syncW + syncGap + minNameW);
		const auto maxNameW = showSync ? (availWidth - syncW - syncGap) : availWidth;
		const auto elidedName = st::semiboldFont->elided(title, maxNameW);
		const auto actualNameW = std::min(maxNameW, st::semiboldFont->width(elidedName));

		p.setPen(st::windowBoldFg);
		p.setFont(st::semiboldFont);
		p.drawText(
			QRect(textLeft, 0, actualNameW + style::ConvertScale(2), height()),
			Qt::AlignVCenter | Qt::AlignLeft,
			elidedName);

		if (showSync) {
			const auto syncLeft = textLeft + actualNameW + syncGap;
			const auto syncAvail = std::max(0, textRight - syncLeft);
			if (syncAvail > 0) {
				p.setPen(kSubtleText);
				p.setFont(syncFont);
				p.drawText(
					QRect(syncLeft, 0, syncAvail, height()),
					Qt::AlignVCenter | Qt::AlignLeft,
					syncText);
			}
		}
	}

private:
	const not_null<Window::SessionController*> _controller;
	PeerData *_peer = nullptr;
	Ui::PeerUserpicView _userpic;
	object_ptr<ToolButton> _reload;
	object_ptr<ToolButton> _browser;
	int _buttonsLeft = 0;
	rpl::event_stream<> _reloadClicks;
	rpl::event_stream<> _browserClicks;
	rpl::lifetime _watch;

};

class Panel::Fallback final : public Ui::RpWidget {
public:
	explicit Fallback(QWidget *parent)
	: RpWidget(parent)
	, _openBtn(this, u"登录网页后台"_q, 168, true) {
		_openBtn->resize(style::ConvertScale(168), style::ConvertScale(36));
		_openBtn->setClickedCallback([=] {
			if (openBrowser) {
				openBrowser();
			}
		});
	}

	Fn<void()> openBrowser;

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
			p.fillRect(width() - 3, 0, 3, height(), QColor(0x2E, 0x6F, 0x5B, 140));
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
	_fallback->openBrowser = [=] { openInBrowser(); };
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
	_pendingUrl.clear();
	_header->showPeer(peer);
	if (isVisible()) {
		ensureWebview();
		navigateForCurrentPeer(false);
	}
}

PeerData *Panel::peer() const {
	return _peer;
}

void Panel::showPunish(
		PeerData *peer,
		UserData *targetUser,
		MsgId messageId,
		const QString &targetName) {
	if (peer) {
		_peer = peer;
		_header->showPeer(peer);
	}
	if (GroupChatIdForPeer(_peer).isEmpty()) {
		return;
	}
	_lastSyncedChatId.clear();
	QList<QPair<QString, QString>> query = {
		{ u"tab"_q, u"records"_q },
		{ u"action"_q, u"ban"_q },
	};
	if (targetUser) {
		const auto userId = peerToUser(targetUser->id).bare;
		if (userId) {
			query.append({
				u"targetUserId"_q,
				QString::number(qulonglong(userId)),
			});
		}
	}
	if (IsServerMsgId(messageId)) {
		query.append({
			u"messageId"_q,
			QString::number(qlonglong(messageId.bare)),
		});
	}
	if (!targetName.isEmpty()) {
		query.append({ u"targetName"_q, targetName });
	}
	const auto targetUrl = BuildEmbeddedUrl(
		_peer,
		QString::fromLatin1(kPunishPath),
		query);
	_lastNavigatedChatId = GroupChatIdForPeer(_peer);
	if (_webview) {
		_webview->navigate(targetUrl);
	} else {
		_pendingUrl = targetUrl;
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
	QDesktopServices::openUrl(QUrl(BuildBrowserUrl(_peer)));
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
	const auto storageDir = QDir(cWorkingDir() + u"tdata/mile_webview"_q).absolutePath();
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

	if (!_pendingUrl.isEmpty()) {
		const auto url = _pendingUrl;
		_pendingUrl.clear();
		raw->navigate(url);
	} else {
		_lastNavigatedChatId = GroupChatIdForPeer(_peer);
		raw->navigate(BuildEmbeddedUrl(_peer));
	}
}

void Panel::navigateForCurrentPeer(bool force) {
	if (!_webview) {
		return;
	}
	const auto chatId = GroupChatIdForPeer(_peer);
	if (chatId.isEmpty()) {
		if (force && !_lastNavigatedChatId.isEmpty()) {
			_lastNavigatedChatId.clear();
			_lastSyncedChatId.clear();
			_webview->navigate(BuildEmbeddedUrl(nullptr));
		}
		return;
	}
	if (!force && chatId == _lastNavigatedChatId) {
		syncGroupInWebview(false);
		return;
	}
	_lastNavigatedChatId = chatId;
	_lastSyncedChatId.clear();
	_webview->navigate(BuildEmbeddedUrl(_peer));
}

void Panel::syncGroupInWebview(bool force) {
	if (!_webview || !_webviewReady || !_peer) {
		return;
	}
	const auto chatId = GroupChatIdForPeer(_peer);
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
	const auto headerH = st::topBarHeight;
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
	navigateForCurrentPeer(false);
}

void Panel::hideEvent(QHideEvent *e) {
	if (_webview && _webview->widget()) {
		_webview->widget()->hide();
	}
	_container->hide();
	RpWidget::hideEvent(e);
}

} // namespace Mile
