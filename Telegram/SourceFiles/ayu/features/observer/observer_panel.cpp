// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/observer/observer_panel.h"

#include "ayu/features/observer/observer_controller.h"
#include "ayu/features/observer/observer_env.h"
#include "ayu/features/observer/observer_logic.h"
#include "ayu/features/observer/observer_store.h"
#include "ayu/features/observer/observer_window.h"
#include "boxes/peer_list_box.h"
#include "boxes/peer_list_controllers.h"
#include "data/data_chat_participant_status.h"
#include "data/data_peer.h"
#include "history/history.h"
#include "main/main_session.h"
#include "styles/style_observer.h"
#include "styles/style_widgets.h"
#include "ui/painter.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/fields/input_field.h"
#include "window/window_session_controller.h"

#include <QtGui/QMouseEvent>

#include <array>

namespace Ayu::Observer {
namespace {

class ChannelPickController final : public ChatsListBoxController {
public:
	ChannelPickController(
		not_null<Main::Session*> session,
		Fn<void(not_null<PeerData*>)> chosen)
	: ChatsListBoxController(session)
	, _session(session)
	, _chosen(std::move(chosen)) {
	}

	void rowClicked(not_null<PeerListRow*> row) override {
		_chosen(row->peer());
	}

	[[nodiscard]] Main::Session &session() const override {
		return *_session;
	}

protected:
	std::unique_ptr<Row> createRow(not_null<History*> history) override {
		const auto peer = history->peer;
		if (!Data::CanSendTexts(peer)) {
			return nullptr;
		}
		return std::make_unique<Row>(history);
	}
	void prepareViewHook() override {
		delegate()->peerListSetTitle(rpl::single(u"选择推送目标"_q));
	}

private:
	const not_null<Main::Session*> _session;
	Fn<void(not_null<PeerData*>)> _chosen;

};

[[nodiscard]] QRect SwitchRect(int right, int top, int index) {
	const auto width = st::observerSwitchWidth;
	const auto height = st::observerSwitchHeight;
	const auto x = right - (index + 1) * (width + st::observerPadding);
	return QRect(x, top, width, height);
}

void PaintSwitch(Painter &p, QRect rect, bool on) {
	p.setPen(Qt::NoPen);
	p.setBrush(on ? st::activeButtonBg->c : st::windowBgOver->c);
	p.drawRoundedRect(rect, rect.height() / 2, rect.height() / 2);
	const auto knob = rect.height() - 4;
	const auto x = on ? (rect.right() - knob - 2) : (rect.left() + 2);
	p.setBrush(st::windowFg->c);
	p.drawEllipse(QRect(x, rect.top() + 2, knob, knob));
}

} // namespace

Panel::Panel(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: RpWidget(parent)
, _controller(controller)
, _threshold(this, st::defaultInputField, rpl::single(u"阈值"_q), u"3"_q)
, _interval(this, st::defaultInputField, rpl::single(u"分钟"_q), u"30"_q)
, _host(this, st::defaultInputField, rpl::single(u"代理服务器 IP / 域名"_q))
, _port(this, st::defaultInputField, rpl::single(u"端口"_q))
, _user(this, st::defaultInputField, rpl::single(u"代理账号（可选）"_q))
, _password(
	this,
	st::defaultInputField,
	rpl::single(u"代理密码（可选）"_q))
, _device(this, st::defaultInputField, rpl::single(u"虚拟设备型号"_q))
, _system(this, st::defaultInputField, rpl::single(u"虚拟系统版本"_q))
, _lang(this, st::defaultInputField, rpl::single(u"客户端语言"_q), u"zh-hans"_q)
, _close(this, rpl::single(u"收起 ×"_q), st::defaultActiveButton) {
	setAttribute(Qt::WA_OpaquePaintEvent);
	_close->setClickedCallback([=] {
		SetPanelOpen(_controller, false);
	});
	_threshold->submits() | rpl::on_next([=] {
		Controller::Get(&_controller->session()).setSpamThreshold(
			_threshold->getLastText().toInt());
	}, lifetime());
	_interval->submits() | rpl::on_next([=] {
		Controller::Get(&_controller->session()).setPushInterval(
			_interval->getLastText().toInt());
	}, lifetime());

	const auto &config = Controller::Get(&_controller->session()).config();
	_threshold->setText(QString::number(config.spam.threshold));
	_interval->setText(QString::number(config.push.intervalMinutes));
	const auto proxy = CurrentProxy();
	_host->setText(QString::fromStdString(proxy.host));
	_port->setText(proxy.port ? QString::number(proxy.port) : QString());
	_user->setText(QString::fromStdString(proxy.user));
	_password->setText(QString::fromStdString(proxy.password));
	_proxyTab = int(proxy.kind);
	const auto identity = CurrentIdentity();
	_device->setText(QString::fromStdString(identity.deviceModel));
	_system->setText(QString::fromStdString(identity.systemVersion));
	_lang->setText(QString::fromStdString(
		identity.langCode.empty() ? "zh-hans" : identity.langCode));

	Controller::Get(&_controller->session()).changes(
	) | rpl::on_next([=] {
		update();
	}, lifetime());
}

Panel::~Panel() = default;

void Panel::paintEvent(QPaintEvent *e) {
	auto p = Painter(this);
	p.fillRect(rect(), st::windowBg);
	p.fillRect(QRect(0, 0, width(), st::observerHeaderHeight), st::windowBgOver);
	p.setPen(st::windowFg);
	p.setFont(st::semiboldFont);
	p.drawText(
		QRect(st::observerPadding, 0, width(), st::observerHeaderHeight),
		u"观察工具管理页"_q);

	const auto collect = QRect(150, 8, 72, 26);
	const auto env = QRect(226, 8, 88, 26);
	p.setPen(Qt::NoPen);
	p.setBrush(_page == 0 ? st::activeButtonBg->c : st::windowBgRipple->c);
	p.drawRoundedRect(collect, 6, 6);
	p.setBrush(_page == 1 ? st::activeButtonBg->c : st::windowBgRipple->c);
	p.drawRoundedRect(env, 6, 6);
	p.setPen(st::windowFg);
	p.setFont(st::normalFont);
	p.drawText(collect, Qt::AlignCenter, u"采集管理"_q);
	p.drawText(env, Qt::AlignCenter, u"🛡 环境隔离"_q);

	if (_page == 0) {
		paintCollect(p);
	} else {
		paintEnv(p);
	}
}

void Panel::paintCollect(Painter &p) {
	auto &controller = Controller::Get(&_controller->session());
	const auto status = CurrentStatus();
	auto y = st::observerHeaderHeight;
	p.fillRect(
		QRect(0, y, width(), st::observerStatusHeight),
		st::windowBgOver);
	p.setPen(st::windowSubTextFg);
	const auto ip = status.exitIp.empty()
		? u"出口 IP 未核验"_q
		: (QString::fromStdString(status.exitIp)
			+ ' '
			+ QString::fromStdString(status.region));
	p.drawText(
		QRect(st::observerPadding, y, width() - 20, st::observerStatusHeight),
		Qt::AlignVCenter,
		ip);
	if (status.killSwitch) {
		p.setPen(st::windowActiveTextFg);
		p.drawText(
			QRect(width() - 210, y, 90, st::observerStatusHeight),
			Qt::AlignVCenter | Qt::AlignRight,
			u"禁直连已锁"_q);
	}
	p.setPen(st::windowSubTextFg);
	p.drawText(
		QRect(width() - 116, y, 106, st::observerStatusHeight),
		Qt::AlignVCenter | Qt::AlignRight,
		QString::fromStdString(status.deviceModel.empty()
			? "本机默认"
			: status.deviceModel));
	y += st::observerStatusHeight + st::observerPadding;

	p.setPen(st::windowFg);
	p.setFont(st::semiboldFont);
	p.drawText(st::observerPadding, y + 14, u"采集目标（左列表自动同步）"_q);
	y += 24;
	const auto targets = controller.visibleTargets();
	for (const auto &target : targets) {
		const auto row = QRect(8, y, width() - 16, st::observerRowHeight);
		const auto selected = (target.peerId == controller.config().selectedPeerId);
		p.setPen(Qt::NoPen);
		p.setBrush(selected ? st::activeButtonBg->c : st::windowBgOver->c);
		p.drawRoundedRect(row, 8, 8);
		p.setPen(st::windowFg);
		p.setFont(st::semiboldFont);
		p.drawText(
			row.adjusted(10, 4, -120, -20),
			QString::fromStdString(target.title));
		p.setPen(st::windowSubTextFg);
		p.setFont(st::normalFont);
		p.drawText(
			row.adjusted(10, 22, -120, -4),
			target.kind == TargetKind::Channel ? u"频道"_q : u"群组"_q);
		if (target.kind == TargetKind::Group) {
			PaintSwitch(p, SwitchRect(row.right() - 8, row.top() + 14, 1), target.speaker);
			PaintSwitch(p, SwitchRect(row.right() - 8, row.top() + 14, 0), target.textLog);
			p.setPen(st::windowSubTextFg);
			p.drawText(
				SwitchRect(row.right() - 8, row.top() + 2, 1).adjusted(0, -12, 0, 0),
				Qt::AlignCenter,
				u"发言人"_q);
			p.drawText(
				SwitchRect(row.right() - 8, row.top() + 2, 0).adjusted(0, -12, 0, 0),
				Qt::AlignCenter,
				u"文字记录"_q);
		} else {
			PaintSwitch(
				p,
				SwitchRect(row.right() - 8, row.top() + 14, 0),
				target.channelLinks);
			p.setPen(st::windowSubTextFg);
			p.drawText(
				SwitchRect(row.right() - 8, row.top() + 2, 0).adjusted(-10, -12, 10, 0),
				Qt::AlignCenter,
				u"链接采集"_q);
		}
		y += st::observerRowHeight + 6;
	}

	y += 6;
	p.setPen(st::windowFg);
	p.setFont(st::semiboldFont);
	p.drawText(st::observerPadding, y + 14, u"高频重复检测"_q);
	p.setFont(st::normalFont);
	p.setPen(st::windowSubTextFg);
	p.drawText(
		st::observerPadding,
		y + 32,
		u"先记录并标出，已发现 "_q
			+ QString::number(controller.spamCountForSelected())
			+ u" 条"_q);
	const auto exclude = QRect(width() - 150, y + 8, 140, 24);
	p.setPen(Qt::NoPen);
	p.setBrush(controller.config().spam.excludeFromCounts
		? st::activeButtonBg->c
		: st::windowBgOver->c);
	p.drawRoundedRect(exclude, 6, 6);
	p.setPen(st::windowFg);
	p.drawText(exclude, Qt::AlignCenter, u"不计入发言条数"_q);
	y += 44;

	const auto selected = FindTarget(
		controller.config(),
		controller.config().selectedPeerId);
	const auto channel = selected && selected->kind == TargetKind::Channel;
	const auto tabs = channel
		? std::vector<QString>{
			u"频道内容链接表"_q,
			u"高频标出("_q + QString::number(controller.spamCountForSelected()) + ')' }
		: std::vector<QString>{
			u"发言人统计"_q,
			u"文字聊天记录"_q,
			u"高频标出("_q + QString::number(controller.spamCountForSelected()) + ')' };
	auto tabX = st::observerPadding;
	for (auto i = 0; i != int(tabs.size()); ++i) {
		const auto tab = QRect(tabX, y, 110, st::observerTabHeight);
		p.setPen(Qt::NoPen);
		p.setBrush(_previewTab == i ? st::activeButtonBg->c : st::windowBgOver->c);
		p.drawRoundedRect(tab, 6, 6);
		p.setPen(st::windowFg);
		p.drawText(tab, Qt::AlignCenter, tabs[i]);
		tabX += 116;
	}
	p.setPen(st::windowSubTextFg);
	p.drawText(
		QRect(width() - 110, y, 100, st::observerTabHeight),
		Qt::AlignVCenter | Qt::AlignRight,
		QString::fromStdString(controller.config().selectedDate));
	y += st::observerTabHeight + 6;

	const auto preview = QRect(8, y, width() - 16, st::observerPreviewHeight);
	p.setPen(Qt::NoPen);
	p.setBrush(st::windowBgOver->c);
	p.drawRoundedRect(preview, 8, 8);
	p.setPen(st::windowFg);
	auto lineY = preview.top() + 18;
	if (!channel && _previewTab == 0) {
		p.drawText(preview.left() + 8, lineY, u"用户ID  显示名  用户名  条数  高频  最近"_q);
		lineY += 16;
		for (const auto &row : controller.previewSpeakers()) {
			if (lineY > preview.bottom() - 8) {
				break;
			}
			p.drawText(
				preview.left() + 8,
				lineY,
				QString::number(row.userId) + "  "
					+ QString::fromStdString(row.displayName) + "  "
					+ QString::fromStdString(row.username) + "  "
					+ QString::number(row.speakCount) + "  "
					+ QString::number(row.spamCount) + "  "
					+ BeijingTime(row.lastSpeak));
			lineY += 16;
		}
	} else if (!channel && _previewTab == 1) {
		for (const auto &row : controller.previewTexts()) {
			if (lineY > preview.bottom() - 8) {
				break;
			}
			p.drawText(
				QRect(preview.left() + 8, lineY - 12, preview.width() - 16, 16),
				Qt::AlignLeft | Qt::AlignVCenter,
				QString::fromStdString(row.time) + "  "
					+ QString::fromStdString(row.displayName) + "  "
					+ QString::fromStdString(row.text));
			lineY += 16;
		}
	} else if (channel && _previewTab == 0) {
		for (const auto &row : controller.previewChannels()) {
			if (lineY > preview.bottom() - 8) {
				break;
			}
			p.drawText(
				preview.left() + 8,
				lineY,
				QString::fromStdString(row.time) + "  "
					+ QString::fromStdString(row.title));
			lineY += 16;
		}
	} else {
		for (const auto &row : controller.previewSpam()) {
			if (lineY > preview.bottom() - 8) {
				break;
			}
			p.drawText(
				preview.left() + 8,
				lineY,
				QString::fromStdString(row.time) + "  ×"
					+ QString::number(row.repeats) + "  "
					+ QString::fromStdString(row.text));
			lineY += 16;
		}
	}
	y += st::observerPreviewHeight + 8;

	p.setPen(st::windowFg);
	p.setFont(st::semiboldFont);
	p.drawText(st::observerPadding, y + 14, u"定时自动推送到指定频道"_q);
	const auto pushToggle = QRect(width() - 52, y + 2, 34, 18);
	PaintSwitch(p, pushToggle, controller.config().push.enabled);
	y += 24;
	p.setFont(st::normalFont);
	p.setPen(st::windowSubTextFg);
	p.drawText(
		st::observerPadding,
		y + 14,
		controller.config().push.title.empty()
			? u"目标频道：未选择（点击选择）"_q
			: (u"目标频道："_q
				+ QString::fromStdString(controller.config().push.title)));
	y += 24;
	const auto pushNow = QRect(8, y, 110, st::observerButtonHeight);
	const auto exportCsv = QRect(124, y, 110, st::observerButtonHeight);
	const auto openDir = QRect(240, y, 90, st::observerButtonHeight);
	p.setPen(Qt::NoPen);
	p.setBrush(st::activeButtonBg->c);
	p.drawRoundedRect(pushNow, 6, 6);
	p.setBrush(st::windowBgOver->c);
	p.drawRoundedRect(exportCsv, 6, 6);
	p.drawRoundedRect(openDir, 6, 6);
	p.setPen(st::windowFg);
	p.drawText(pushNow, Qt::AlignCenter, u"立即推送一次"_q);
	p.drawText(exportCsv, Qt::AlignCenter, u"导出完整 CSV"_q);
	p.drawText(openDir, Qt::AlignCenter, u"打开目录"_q);
}

void Panel::paintEnv(Painter &p) {
	auto y = st::observerHeaderHeight + st::observerPadding;
	p.setPen(st::windowFg);
	p.setFont(st::semiboldFont);
	p.drawText(st::observerPadding, y + 14, u"独立代理绑定 & 禁直连防漏"_q);
	y += 28;
	const auto tabs = std::array{ u"SOCKS5"_q, u"HTTP"_q, u"MTProto"_q };
	for (auto i = 0; i != 3; ++i) {
		const auto tab = QRect(8 + i * 80, y, 74, 24);
		p.setPen(Qt::NoPen);
		p.setBrush(_proxyTab == i ? st::activeButtonBg->c : st::windowBgOver->c);
		p.drawRoundedRect(tab, 6, 6);
		p.setPen(st::windowFg);
		p.drawText(tab, Qt::AlignCenter, tabs[i]);
	}
	y += 150;
	const auto kill = QRect(8, y, width() - 16, 36);
	p.setPen(Qt::NoPen);
	p.setBrush(st::windowBgOver->c);
	p.drawRoundedRect(kill, 8, 8);
	p.setPen(st::windowFg);
	p.drawText(kill.adjusted(10, 0, -50, 0), Qt::AlignVCenter, u"代理断开时强制断网（严禁回退本机直连）"_q);
	PaintSwitch(
		p,
		QRect(kill.right() - 44, kill.top() + 9, 34, 18),
		CurrentProxy().killSwitch);
	y += 44;
	const auto status = CurrentStatus();
	p.setPen(st::windowSubTextFg);
	p.drawText(
		st::observerPadding,
		y + 14,
		u"当前核验出口："_q
			+ (status.exitIp.empty()
				? u"尚未核验"_q
				: QString::fromStdString(status.exitIp + " · " + status.region)));
	const auto check = QRect(width() - 120, y, 110, 24);
	p.setPen(Qt::NoPen);
	p.setBrush(st::activeButtonBg->c);
	p.drawRoundedRect(check, 6, 6);
	p.setPen(st::windowFg);
	p.drawText(check, Qt::AlignCenter, u"重新测速核验"_q);
	y += 40;

	p.setFont(st::semiboldFont);
	p.drawText(st::observerPadding, y + 14, u"虚拟电脑身份伪装"_q);
	y += 130;
	p.setFont(st::normalFont);
	p.setPen(st::windowSubTextFg);
	p.drawText(
		QRect(st::observerPadding, y, width() - 20, 36),
		u"说明：Telegram 桌面端本身不上报网卡 MAC/硬盘号；上述虚拟电脑名在新登录或重新登录时注册。"_q);
	const auto random = QRect(8, y + 40, 230, 28);
	const auto saveId = QRect(246, y + 40, 120, 28);
	p.setPen(Qt::NoPen);
	p.setBrush(st::windowBgOver->c);
	p.drawRoundedRect(random, 6, 6);
	p.setBrush(st::activeButtonBg->c);
	p.drawRoundedRect(saveId, 6, 6);
	p.setPen(st::windowFg);
	p.drawText(random, Qt::AlignCenter, u"🎲 随机生成一套新虚拟电脑"_q);
	p.drawText(saveId, Qt::AlignCenter, u"保存虚拟身份"_q);
	y += 84;

	p.setFont(st::semiboldFont);
	p.drawText(st::observerPadding, y + 14, u"当前多开目录隔离状态"_q);
	p.setFont(st::normalFont);
	p.setPen(st::windowSubTextFg);
	p.drawText(st::observerPadding, y + 34, InstancePathLabel());
	p.drawText(
		st::observerPadding,
		y + 52,
		u"独立 tdata · 独立导出 CSV · 不共享缓存"_q);
	const auto clone = QRect(8, y + 64, width() - 16, 32);
	p.setPen(Qt::NoPen);
	p.setBrush(st::activeButtonBg->c);
	p.drawRoundedRect(clone, 8, 8);
	p.setPen(st::windowFg);
	p.drawText(clone, Qt::AlignCenter, u"➕ 一键克隆新多开目录"_q);
}

void Panel::resizeEvent(QResizeEvent *e) {
	layoutChildren();
}

void Panel::layoutChildren() {
	_close->moveToRight(8, 7);
	_close->resize(72, 28);
	const auto collect = (_page == 0);
	_threshold->setVisible(collect);
	_interval->setVisible(collect);
	_host->setVisible(!collect);
	_port->setVisible(!collect);
	_user->setVisible(!collect);
	_password->setVisible(!collect);
	_device->setVisible(!collect);
	_system->setVisible(!collect);
	_lang->setVisible(!collect);
	if (collect) {
		auto y = st::observerHeaderHeight
			+ st::observerStatusHeight
			+ st::observerPadding
			+ 24;
		const auto count = int(Controller::Get(
			&_controller->session()).visibleTargets().size());
		y += count * (st::observerRowHeight + 6) + 6;
		_threshold->setGeometry(200, y + 8, 60, st::observerFieldHeight);
		_interval->setGeometry(
			width() - 200,
			height() - 70,
			70,
			st::observerFieldHeight);
	} else {
		_host->setGeometry(8, 96, 300, st::observerFieldHeight);
		_port->setGeometry(316, 96, 80, st::observerFieldHeight);
		_user->setGeometry(8, 130, 190, st::observerFieldHeight);
		_password->setGeometry(206, 130, 190, st::observerFieldHeight);
		_device->setGeometry(8, 300, 230, st::observerFieldHeight);
		_system->setGeometry(246, 300, 150, st::observerFieldHeight);
		_lang->setGeometry(8, 334, 150, st::observerFieldHeight);
	}
}

void Panel::mousePressEvent(QMouseEvent *e) {
	const auto pos = e->pos();
	if (QRect(150, 8, 72, 26).contains(pos)) {
		_page = 0;
		layoutChildren();
		update();
		return;
	} else if (QRect(226, 8, 88, 26).contains(pos)) {
		_page = 1;
		layoutChildren();
		update();
		return;
	}
	auto &controller = Controller::Get(&_controller->session());
	if (_page == 1) {
		if (QRect(8, 70, 74, 24).contains(pos)) {
			_proxyTab = 0;
		} else if (QRect(88, 70, 74, 24).contains(pos)) {
			_proxyTab = 1;
		} else if (QRect(168, 70, 74, 24).contains(pos)) {
			_proxyTab = 2;
		} else if (pos.y() >= 250 && pos.y() <= 286) {
			saveProxyFromFields();
			auto proxy = CurrentProxy();
			proxy.killSwitch = !proxy.killSwitch;
			SaveProxy(proxy);
		} else if (QRect(width() - 120, 294, 110, 24).contains(pos)) {
			saveProxyFromFields();
			CheckProxy([=](EnvStatus) { update(); });
		} else if (pos.y() >= 470 && pos.y() <= 500 && pos.x() < 240) {
			const auto identity = RandomIdentity();
			_device->setText(QString::fromStdString(identity.deviceModel));
			_system->setText(QString::fromStdString(identity.systemVersion));
			_lang->setText(u"zh-hans"_q);
		} else if (pos.y() >= 470 && pos.y() <= 500 && pos.x() >= 240) {
			saveIdentityFromFields();
		} else if (pos.y() > height() - 80) {
			const auto path = CloneInstance();
			_controller->showToast(path.isEmpty()
				? u"克隆失败"_q
				: (u"已生成 "_q + path));
		}
		update();
		return;
	}

	auto y = st::observerHeaderHeight + st::observerStatusHeight + st::observerPadding + 24;
	for (const auto &target : controller.visibleTargets()) {
		const auto row = QRect(8, y, width() - 16, st::observerRowHeight);
		if (row.contains(pos)) {
			controller.selectPeer(target.peerId);
			if (target.kind == TargetKind::Group) {
				if (SwitchRect(row.right() - 8, row.top() + 14, 1).contains(pos)) {
					controller.setSpeaker(target.peerId, !target.speaker);
				} else if (SwitchRect(row.right() - 8, row.top() + 14, 0).contains(pos)) {
					controller.setTextLog(target.peerId, !target.textLog);
				}
			} else if (SwitchRect(row.right() - 8, row.top() + 14, 0).contains(pos)) {
				controller.setChannelLinks(target.peerId, !target.channelLinks);
			}
			_previewTab = 0;
			update();
			return;
		}
		y += st::observerRowHeight + 6;
	}
	y += 6;
	if (QRect(width() - 150, y + 8, 140, 24).contains(pos)) {
		controller.setExcludeSpam(!controller.config().spam.excludeFromCounts);
		update();
		return;
	}
	y += 44;
	if (pos.y() >= y && pos.y() <= y + st::observerTabHeight) {
		_previewTab = std::max(0, (pos.x() - st::observerPadding) / 116);
		update();
		return;
	}
	y += st::observerTabHeight + 6 + st::observerPreviewHeight + 8;
	if (QRect(width() - 52, y + 2, 34, 18).contains(pos)) {
		controller.setPushEnabled(!controller.config().push.enabled);
		update();
		return;
	}
	y += 24;
	if (pos.y() >= y && pos.y() <= y + 20) {
		pickPushTarget();
		return;
	}
	y += 24;
	if (QRect(8, y, 110, st::observerButtonHeight).contains(pos)) {
		controller.pushNow();
	} else if (QRect(124, y, 110, st::observerButtonHeight).contains(pos)) {
		const auto exported = controller.exportCsv();
		_controller->showToast(exported.isEmpty()
			? u"导出失败"_q
			: (u"已导出 UTF-8 BOM CSV："_q + exported));
	} else if (QRect(240, y, 90, st::observerButtonHeight).contains(pos)) {
		controller.openExportDir();
	}
	update();
}

void Panel::pickPushTarget() {
	const auto weak = std::make_shared<base::weak_qptr<PeerListBox>>();
	auto picker = std::make_unique<ChannelPickController>(
		&_controller->session(),
		[=](not_null<PeerData*> peer) {
			Controller::Get(&_controller->session()).setPushPeer(peer);
			if (const auto box = weak->get()) {
				box->closeBox();
			}
			update();
		});
	_controller->show(Box<PeerListBox>(
		std::unique_ptr<PeerListController>(std::move(picker)),
		[=](not_null<PeerListBox*> box) {
			*weak = box;
		}));
}

void Panel::saveProxyFromFields() {
	auto proxy = CurrentProxy();
	proxy.kind = (_proxyTab == 1)
		? ProxyKind::Http
		: (_proxyTab == 2)
		? ProxyKind::Mtproto
		: ProxyKind::Socks5;
	proxy.host = _host->getLastText().trimmed().toStdString();
	proxy.port = _port->getLastText().toInt();
	proxy.user = _user->getLastText().toStdString();
	proxy.password = _password->getLastText().toStdString();
	SaveProxy(proxy);
}

void Panel::saveIdentityFromFields() {
	auto identity = CurrentIdentity();
	identity.deviceModel = _device->getLastText().trimmed().toStdString();
	identity.systemVersion = _system->getLastText().trimmed().toStdString();
	identity.langCode = _lang->getLastText().trimmed().toStdString();
	SaveIdentity(identity);
	_controller->showToast(u"虚拟身份已保存，新登录或重新登录后生效"_q);
}

void Panel::rebuild() {
	update();
}

} // namespace Ayu::Observer
