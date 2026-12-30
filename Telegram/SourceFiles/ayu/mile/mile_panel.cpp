// This file is part of AyuGram Desktop.
#include "ayu/mile/mile_panel.h"

#include "ayu/mile/mile_store.h"

#include "apiwrap.h"
#include "crl/crl_on_main.h"
#include "data/data_changes.h"
#include "data/data_msg_id.h"
#include "data/data_peer.h"
#include "data/data_session.h"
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
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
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
#include <set>

namespace Mile {
namespace {

constexpr auto kAdminBaseUrl = "https://app.mile2026.top";
constexpr auto kAdminHost = "app.mile2026.top";
constexpr auto kEmbedQueryKey = "embed";
constexpr auto kEmbedQueryValue = "desktop";
constexpr auto kChatIdQueryKey = "tgChatId";
constexpr auto kPunishPath = "/members/moderation-center";
constexpr auto kDragEdgeWidth = 8;
constexpr auto kMainMileBotUserId = qint64(9103387566LL);
constexpr auto kMainMileBotUsername = "PCmile_bot";
constexpr auto kAutoLoginCooldownMs = crl::time(30'000);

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

QString NormalizeUsername(const QString &raw) {
	auto clean = raw.trimmed();
	while (clean.startsWith(QLatin1Char('@'))) {
		clean = clean.mid(1);
	}
	return clean;
}

bool IsMainMileBot(qint64 botUserId, const QString &username) {
	if (botUserId == kMainMileBotUserId) {
		return true;
	}
	return NormalizeUsername(username).compare(
		QString::fromLatin1(kMainMileBotUsername),
		Qt::CaseInsensitive) == 0;
}

QString GroupChatIdForPeer(PeerData *peer) {
	if (!peer || (!peer->isChat() && !peer->isMegagroup())) {
		return {};
	}
	return SanitizeChatId(BotChatId(peer));
}

QString BuildEmbeddedPath(PeerData *peer) {
	const auto chatId = GroupChatIdForPeer(peer);
	if (chatId.isEmpty()) {
		return u"/?embed=desktop"_q;
	}
	return u"/?embed=desktop&tgChatId="_q + chatId;
}

QString NormalizeNextPath(const QString &raw, PeerData *peer) {
	const auto trimmed = raw.trimmed();
	if (trimmed.isEmpty()
		|| !trimmed.startsWith(QLatin1Char('/'))
		|| trimmed.startsWith(u"//"_q)
		|| trimmed == u"/login"_q
		|| trimmed.startsWith(u"/login?"_q)
		|| trimmed.startsWith(u"/login/"_q)) {
		return BuildEmbeddedPath(peer);
	}
	return trimmed;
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

QByteArray BuildDesktopAuthInitScript(qulonglong expectedUserId) {
	const auto script = QString::fromUtf8(R"JS(
(function(){
  if (window !== window.top) return;
  if (window.__mileDesktopAuthInit) return;
  window.__mileDesktopAuthInit = true;
  var EXPECTED_UID = '%1';
  var BASE_ORIGIN = 'https://app.mile2026.top';
  var send = function(obj) {
    try {
      if (window.external && window.external.invoke) {
        window.external.invoke(JSON.stringify(obj));
      }
    } catch (e) {}
  };
  var hasBlockedMarker = function() {
    try {
      var params = new URLSearchParams(location.search || '');
      if (params.get('error') === 'DESKTOP_PAID_CLONE_ONLY'
          || params.get('code') === 'DESKTOP_PAID_CLONE_ONLY') {
        return true;
      }
      var el = document.documentElement;
      if (el && el.getAttribute && el.getAttribute('data-mile-auth-blocked') === '1') {
        return true;
      }
      if (document.body && document.body.innerText
          && document.body.innerText.indexOf('DESKTOP_PAID_CLONE_ONLY') !== -1) {
        return true;
      }
    } catch (e) {}
    return false;
  };
  window.MileDesktopAuth = {
    requestLogin: function(nextPath) {
      if (window.__mileLoginRequested) return;
      window.__mileLoginRequested = true;
      send({ type: 'mile_need_login', next: String(nextPath || ''), reason: 'explicit' });
    },
    notifyBlocked: function(code) {
      send({ type: 'mile_auth_blocked', code: String(code || 'DESKTOP_PAID_CLONE_ONLY') });
    }
  };
  var runCheck = function() {
    try {
      if (location.origin !== BASE_ORIGIN) return;
      var path = location.pathname || '/';
      if (path === '/login' || path.indexOf('/login/') === 0) {
        var params = new URLSearchParams(location.search || '');
        if (hasBlockedMarker()) {
          send({ type: 'mile_auth_blocked', code: 'DESKTOP_PAID_CLONE_ONLY' });
          return;
        }
        if (params.get('mile_desktop') === '1') {
          return;
        }
        if (!window.__mileLoginRequested) {
          window.__mileLoginRequested = true;
          send({
            type: 'mile_need_login',
            next: params.get('next') || '',
            reason: 'login_page'
          });
        }
        return;
      }
      if (window.__mileSessionChecked) return;
      window.__mileSessionChecked = true;
      fetch('/api/v1?action=me', { credentials: 'include' }).then(function(res) {
        if (res.status === 401) {
          if (!window.__mileLoginRequested) {
            window.__mileLoginRequested = true;
            send({
              type: 'mile_need_login',
              next: location.pathname + location.search,
              reason: 'http_401'
            });
          }
          return null;
        }
        if (!res.ok) return null;
        return res.json();
      }).then(function(data) {
        if (!data) return;
        if (data.ok === false) {
          if (data.code === 'DESKTOP_PAID_CLONE_ONLY' || data.error === 'DESKTOP_PAID_CLONE_ONLY') {
            send({ type: 'mile_auth_blocked', code: 'DESKTOP_PAID_CLONE_ONLY' });
            return;
          }
          if (!window.__mileLoginRequested) {
            window.__mileLoginRequested = true;
            send({
              type: 'mile_need_login',
              next: location.pathname + location.search,
              reason: 'me_not_ok'
            });
          }
          return;
        }
        var admin = data.admin || data.user || data;
        var uid = admin && (admin.telegramUserId || admin.telegram_user_id || admin.tgUserId);
        if (uid && EXPECTED_UID && String(uid) !== EXPECTED_UID) {
          if (!window.__mileLoginRequested) {
            window.__mileLoginRequested = true;
            send({
              type: 'mile_need_login',
              next: location.pathname + location.search,
              reason: 'uid_mismatch'
            });
          }
        }
      }).catch(function() {});
    } catch (e) {}
  };
  if (document.readyState === 'loading') {
    document.addEventListener('DOMContentLoaded', runCheck, { once: true });
  } else {
    runCheck();
  }
})();
)JS").arg(expectedUserId);
	return script.toUtf8();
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

Panel::~Panel() {
	if (_autoLoginRequestId) {
		_controller->session().api().request(
			base::take(_autoLoginRequestId)).cancel();
	}
}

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
	_autoLoginBlocked = false;
	_lastAutoLoginAt = 0;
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
	const auto accountUserId = qulonglong(_controller->session().userId().bare);
	const auto storageDir = QDir(
		cWorkingDir() + u"tdata/mile_webview_%1"_q.arg(accountUserId)
	).absolutePath();
	QDir().mkpath(storageDir);
	const auto storageToken = u"mile_admin_%1"_q.arg(accountUserId).toUtf8();
	_container->show();
	_webview = std::make_unique<Webview::Window>(
		_container.data(),
		Webview::WindowConfig{
			.opaqueBg = kPanelBg,
			.storageId = Webview::StorageId{
				.path = storageDir,
				.token = storageToken,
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
	raw->setMessageHandler([=](const QJsonDocument &message) {
		crl::on_main(this, [=] {
			handleWebviewMessage(message);
		});
	});
	raw->init(BuildDesktopAuthInitScript(accountUserId));
	if (!_webview) {
		return;
	}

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

void Panel::handleWebviewMessage(const QJsonDocument &message) {
	if (!message.isObject()) {
		return;
	}
	const auto obj = message.object();
	const auto type = obj.value(u"type"_q).toString();
	if (type == u"mile_auth_blocked"_q) {
		_autoLoginBlocked = true;
		_autoLoginInFlight = false;
		if (_autoLoginRequestId) {
			_controller->session().api().request(
				base::take(_autoLoginRequestId)).cancel();
		}
		return;
	}
	if (type == u"mile_need_login"_q) {
		const auto next = obj.value(u"next"_q).toString();
		startAutoLogin(next);
	}
}

void Panel::startAutoLogin(const QString &nextPath) {
	if (!_webview || _autoLoginInFlight || _autoLoginBlocked) {
		return;
	}
	const auto now = crl::now();
	if (_lastAutoLoginAt > 0 && (now - _lastAutoLoginAt) < kAutoLoginCooldownMs) {
		return;
	}
	const auto normalizedNext = NormalizeNextPath(nextPath, _peer);
	auto list = collectAuthBotCandidates();
	if (list.empty()) {
		return;
	}
	auto candidates = std::make_shared<std::vector<AuthBotCandidate>>(
		std::move(list));
	_autoLoginInFlight = true;
	_lastAutoLoginAt = now;
	_lastAutoLoginNext = normalizedNext;
	tryAutoLoginCandidate(std::move(candidates), 0, normalizedNext);
}

std::vector<Panel::AuthBotCandidate> Panel::collectAuthBotCandidates() const {
	std::vector<AuthBotCandidate> list;
	std::set<qint64> seenIds;
	std::set<QString> seenUsernames;

	const auto pushUnique = [&](qint64 userId, const QString &rawUsername, bool isClone) {
		const auto uname = NormalizeUsername(rawUsername);
		const auto unameLower = uname.toLower();
		if (userId <= 0 && unameLower.isEmpty()) {
			return;
		}
		if (userId > 0 && seenIds.count(userId)) {
			return;
		}
		if (!unameLower.isEmpty() && seenUsernames.count(unameLower)) {
			return;
		}
		if (userId > 0) {
			seenIds.insert(userId);
		}
		if (!unameLower.isEmpty()) {
			seenUsernames.insert(unameLower);
		}
		list.push_back(AuthBotCandidate{
			.userId = userId,
			.username = uname,
			.isClone = isClone,
		});
	};

	// Primary: main Mile bot (@PCmile_bot, ID 9103387566).
	pushUnique(
		kMainMileBotUserId,
		QString::fromLatin1(kMainMileBotUsername),
		false);

	// Fallback: locally saved clone bots for this account.
	auto &store = Store::Get(&_controller->session());
	const auto peerKey = _peer ? PeerKey(_peer) : uint64(0);
	if (peerKey) {
		const auto cfg = store.config(peerKey);
		const auto cfgBotId = ExtractBotUserId(cfg.token, cfg.botUserId);
		const auto cfgUname = !cfg.botUsername.trimmed().isEmpty()
			? cfg.botUsername
			: cfg.hostedBotUsername;
		if (!IsMainMileBot(cfgBotId, cfgUname)) {
			pushUnique(cfgBotId, cfgUname, true);
		}
	}
	for (const auto &b : store.availableBotsForSendAs(peerKey)) {
		const auto id = ExtractBotUserId(b.token, b.botUserId);
		if (!IsMainMileBot(id, b.username)) {
			pushUnique(id, b.username, true);
		}
	}
	const auto backend = store.backend();
	for (const auto &b : backend.bots) {
		if (b.isMain) {
			continue;
		}
		const auto id = ExtractBotUserId(b.token, b.botUserId);
		if (!IsMainMileBot(id, b.username)) {
			pushUnique(id, b.username, true);
		}
	}

	return list;
}

void Panel::tryAutoLoginCandidate(
		std::shared_ptr<std::vector<AuthBotCandidate>> candidates,
		size_t index,
		const QString &nextPath) {
	if (!_webview || _autoLoginBlocked || !candidates || index >= candidates->size()) {
		_autoLoginInFlight = false;
		_autoLoginRequestId = 0;
		return;
	}
	const auto &candidate = (*candidates)[index];
	auto &session = _controller->session();
	UserData *botUser = nullptr;
	if (candidate.userId > 0) {
		botUser = session.data().userLoaded(UserId(uint64(candidate.userId)));
	}
	if (!botUser && !candidate.username.isEmpty()) {
		if (const auto peer = session.data().peerByUsername(candidate.username)) {
			botUser = peer->asUser();
		}
	}
	if (botUser) {
		requestSignedWebViewForBot(
			botUser,
			std::move(candidates),
			index,
			nextPath);
		return;
	}
	if (candidate.username.isEmpty()) {
		tryAutoLoginCandidate(std::move(candidates), index + 1, nextPath);
		return;
	}
	const auto cleanUsername = NormalizeUsername(candidate.username);
	_autoLoginRequestId = session.api().request(MTPcontacts_ResolveUsername(
		MTP_flags(0),
		MTP_string(cleanUsername),
		MTP_string()
	)).done(crl::guard(this, [=](const MTPcontacts_ResolvedPeer &result) {
		_autoLoginRequestId = 0;
		if (!_webview || _autoLoginBlocked) {
			_autoLoginInFlight = false;
			return;
		}
		if (result.type() == mtpc_contacts_resolvedPeer) {
			const auto &data = result.c_contacts_resolvedPeer();
			_controller->session().data().processUsers(data.vusers());
			_controller->session().data().processChats(data.vchats());
			if (const auto resolved = _controller->session().data().peerLoaded(
					peerFromMTP(data.vpeer()))) {
				if (const auto user = resolved->asUser()) {
					requestSignedWebViewForBot(
						user,
						candidates,
						index,
						nextPath);
					return;
				}
			}
		}
		tryAutoLoginCandidate(candidates, index + 1, nextPath);
	})).fail(crl::guard(this, [=](const MTP::Error &) {
		_autoLoginRequestId = 0;
		tryAutoLoginCandidate(candidates, index + 1, nextPath);
	})).send();
}

void Panel::requestSignedWebViewForBot(
		not_null<UserData*> botUser,
		std::shared_ptr<std::vector<AuthBotCandidate>> candidates,
		size_t index,
		const QString &nextPath) {
	if (!_webview || _autoLoginBlocked || !candidates || index >= candidates->size()) {
		_autoLoginInFlight = false;
		_autoLoginRequestId = 0;
		return;
	}
	const auto &candidate = (*candidates)[index];
	QUrl target(QString::fromLatin1(kAdminBaseUrl) + u"/login"_q);
	QUrlQuery query;
	query.addQueryItem(u"mile_desktop"_q, u"1"_q);
	query.addQueryItem(
		u"next"_q,
		QString::fromLatin1(QUrl::toPercentEncoding(nextPath)));
	if (candidate.isClone) {
		const auto botId = qulonglong(peerToUser(botUser->id).bare);
		if (botId > 0) {
			query.addQueryItem(u"mile_bot"_q, QString::number(botId));
		}
	}
	target.setQuery(query);
	const auto urlToSign = target.toString(QUrl::FullyEncoded);

	using Flag = MTPmessages_RequestSimpleWebView::Flag;
	_autoLoginRequestId = _controller->session().api().request(
		MTPmessages_RequestSimpleWebView(
			MTP_flags(Flag::f_url),
			botUser->inputUser(),
			MTP_bytes(urlToSign.toUtf8()),
			MTP_string(),
			MTP_dataJSON(MTP_bytes("{}")),
			MTP_string("tdesktop")
		)
	).done(crl::guard(this, [=](const MTPWebViewResult &result) {
		_autoLoginRequestId = 0;
		if (!_webview || _autoLoginBlocked) {
			_autoLoginInFlight = false;
			return;
		}
		const auto signedUrl = qs(result.data().vurl());
		const auto parsed = QUrl(signedUrl);
		if (parsed.isValid()
			&& parsed.scheme() == u"https"_q
			&& parsed.host() == QString::fromLatin1(kAdminHost)) {
			_autoLoginInFlight = false;
			_webview->navigate(signedUrl);
			return;
		}
		tryAutoLoginCandidate(candidates, index + 1, nextPath);
	})).fail(crl::guard(this, [=](const MTP::Error &) {
		_autoLoginRequestId = 0;
		tryAutoLoginCandidate(candidates, index + 1, nextPath);
	})).send();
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
