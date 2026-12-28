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
#include "core/file_utilities.h"
#include "data/data_chat_participant_status.h"
#include "data/data_peer.h"
#include "history/history.h"
#include "main/main_session.h"
#include "styles/style_observer.h"
#include "styles/style_widgets.h"
#include "ui/painter.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/fields/password_input.h"
#include "window/window_session_controller.h"

#include <QtCore/QDate>
#include <QtGui/QMouseEvent>
#include <QtGui/QWheelEvent>

#include <algorithm>
#include <array>

namespace Ayu::Observer {
namespace {

const auto kBg = QColor(0x0c, 0x14, 0x22);
const auto kCard = QColor(0x12, 0x1c, 0x2e);
const auto kCardAlt = QColor(0x16, 0x24, 0x38);
const auto kLine = QColor(0x2a, 0x3b, 0x55);
const auto kText = QColor(0xe8, 0xee, 0xf7);
const auto kMuted = QColor(0x8e, 0xa0, 0xb8);
const auto kBlue = QColor(0x3d, 0x8b, 0xfd);
const auto kBlueSoft = QColor(0x1b, 0x3d, 0x6e);
const auto kGreen = QColor(0x2e, 0xc4, 0x7a);
const auto kGreenSoft = QColor(0x14, 0x3a, 0x2c);
const auto kAmber = QColor(0xd7, 0xa1, 0x3c);
const auto kAmberSoft = QColor(0x3a, 0x2c, 0x14);
const auto kOff = QColor(0x3a, 0x48, 0x5c);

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

struct CollectLayout {
	QRect status;
	QRect targetsCard;
	std::vector<QRect> targetRows;
	QRect spamCard;
	QRect spamToggle;
	QRect excludeToggle;
	QRect threshold;
	std::vector<QRect> previewTabs;
	QRect dateChip;
	QRect preview;
	QRect pushCard;
	QRect pushToggle;
	QRect pushTarget;
	QRect pushInterval;
	QRect pushNow;
	QRect exportCsv;
	QRect openDir;
	int contentHeight = 0;
};

struct EnvLayout {
	QRect proxyCard;
	std::array<QRect, 3> proxyTabs;
	QRect host;
	QRect port;
	QRect user;
	QRect password;
	QRect killRow;
	QRect killToggle;
	QRect check;
	QRect identityCard;
	QRect device;
	QRect system;
	QRect lang;
	QRect bind;
	QRect random;
	QRect saveIdentity;
	QRect isolateCard;
	QRect clone;
	QRect openDir;
	int contentHeight = 0;
};

[[nodiscard]] QString ProtocolName(ProxyKind kind) {
	switch (kind) {
	case ProxyKind::Http: return u"HTTP"_q;
	case ProxyKind::Mtproto: return u"MTProto"_q;
	case ProxyKind::Socks5: return u"SOCKS5"_q;
	}
	return u"SOCKS5"_q;
}

[[nodiscard]] QString DateChip(const std::string &date) {
	const auto parsed = QDate::fromString(
		QString::fromStdString(date),
		u"yyyy-MM-dd"_q);
	if (!parsed.isValid()) {
		return u"日期 ▾"_q;
	}
	return parsed.toString(u"MM.dd"_q) + u"日 ▾"_q;
}

void PaintSwitch(Painter &p, QRect rect, bool on) {
	p.setPen(Qt::NoPen);
	p.setBrush(on ? kGreen : kOff);
	p.drawRoundedRect(rect, rect.height() / 2, rect.height() / 2);
	const auto knob = rect.height() - 4;
	const auto x = on ? (rect.right() - knob - 2) : (rect.left() + 2);
	p.setBrush(Qt::white);
	p.drawEllipse(QRect(x, rect.top() + 2, knob, knob));
}

void PaintCard(Painter &p, QRect rect, QColor border) {
	p.setPen(QPen(border, 1));
	p.setBrush(kCard);
	p.drawRoundedRect(rect, st::observerCardRadius, st::observerCardRadius);
}

void PaintBadge(Painter &p, QRect rect, const QString &text, QColor bg, QColor fg) {
	p.setPen(Qt::NoPen);
	p.setBrush(bg);
	p.drawRoundedRect(rect, rect.height() / 2, rect.height() / 2);
	p.setPen(fg);
	p.drawText(rect, Qt::AlignCenter, text);
}

[[nodiscard]] CollectLayout BuildCollectLayout(
		int width,
		int targetCount,
		bool channel) {
	auto layout = CollectLayout();
	const auto pad = st::observerPadding;
	auto y = st::observerHeaderHeight + pad;
	layout.status = QRect(pad, y, width - 2 * pad, st::observerStatusHeight);
	y += st::observerStatusHeight + pad;

	const auto rowsHeight = std::max(targetCount, 1) * (st::observerRowHeight + 6);
	layout.targetsCard = QRect(pad, y, width - 2 * pad, 36 + rowsHeight + 8);
	auto rowY = y + 36;
	for (auto i = 0; i != targetCount; ++i) {
		layout.targetRows.push_back(QRect(
			pad + 8,
			rowY,
			width - 2 * pad - 16,
			st::observerRowHeight));
		rowY += st::observerRowHeight + 6;
	}
	y += layout.targetsCard.height() + pad;

	layout.spamCard = QRect(pad, y, width - 2 * pad, 78);
	layout.spamToggle = QRect(
		layout.spamCard.right() - 86,
		y + 10,
		st::observerSwitchWidth,
		st::observerSwitchHeight);
	layout.threshold = QRect(pad + 78, y + 42, 36, 24);
	layout.excludeToggle = QRect(
		layout.spamCard.right() - 48,
		y + 44,
		st::observerSwitchWidth,
		st::observerSwitchHeight);
	y += layout.spamCard.height() + pad;

	const auto tabCount = channel ? 2 : 3;
	auto tabX = pad;
	for (auto i = 0; i != tabCount; ++i) {
		const auto tabWidth = channel ? 150 : 118;
		layout.previewTabs.push_back(QRect(
			tabX,
			y,
			tabWidth,
			st::observerTabHeight));
		tabX += tabWidth + 6;
	}
	layout.dateChip = QRect(width - pad - 92, y, 92, st::observerTabHeight);
	y += st::observerTabHeight + 6;
	layout.preview = QRect(pad, y, width - 2 * pad, st::observerPreviewHeight);
	y += st::observerPreviewHeight + pad;

	layout.pushCard = QRect(pad, y, width - 2 * pad, 118);
	layout.pushToggle = QRect(
		layout.pushCard.left() + 168,
		y + 10,
		st::observerSwitchWidth,
		st::observerSwitchHeight);
	layout.pushTarget = QRect(pad + 8, y + 40, 250, 28);
	layout.pushInterval = QRect(pad + 266, y + 40, 140, 28);
	layout.pushNow = QRect(pad + 8, y + 78, 118, st::observerButtonHeight);
	layout.exportCsv = QRect(pad + 132, y + 78, 210, st::observerButtonHeight);
	layout.openDir = QRect(pad + 348, y + 78, 122, st::observerButtonHeight);
	y += layout.pushCard.height() + pad;
	layout.contentHeight = y;
	return layout;
}

[[nodiscard]] EnvLayout BuildEnvLayout(int width) {
	auto layout = EnvLayout();
	const auto pad = st::observerPadding;
	auto y = st::observerHeaderHeight + pad;
	layout.proxyCard = QRect(pad, y, width - 2 * pad, 286);
	for (auto i = 0; i != 3; ++i) {
		layout.proxyTabs[i] = QRect(pad + 8 + i * 154, y + 36, 146, 28);
	}
	layout.host = QRect(pad + 8, y + 92, 300, st::observerFieldHeight);
	layout.port = QRect(pad + 316, y + 92, width - 2 * pad - 324, st::observerFieldHeight);
	layout.user = QRect(pad + 8, y + 146, 228, st::observerFieldHeight);
	layout.password = QRect(pad + 244, y + 146, width - 2 * pad - 252, st::observerFieldHeight);
	layout.killRow = QRect(pad + 8, y + 184, width - 2 * pad - 16, 52);
	layout.killToggle = QRect(
		layout.killRow.right() - 46,
		layout.killRow.top() + 16,
		st::observerSwitchWidth,
		st::observerSwitchHeight);
	layout.check = QRect(
		layout.proxyCard.right() - 118,
		layout.proxyCard.bottom() - 34,
		110,
		26);
	y += layout.proxyCard.height() + pad;

	layout.identityCard = QRect(pad, y, width - 2 * pad, 214);
	layout.device = QRect(pad + 8, y + 58, 228, st::observerFieldHeight);
	layout.system = QRect(pad + 244, y + 58, width - 2 * pad - 252, st::observerFieldHeight);
	layout.lang = QRect(pad + 8, y + 112, 228, st::observerFieldHeight);
	layout.bind = QRect(pad + 244, y + 112, width - 2 * pad - 252, st::observerFieldHeight);
	layout.random = QRect(pad + 8, y + 152, 250, 30);
	layout.saveIdentity = QRect(pad + 266, y + 152, width - 2 * pad - 274, 30);
	y += layout.identityCard.height() + pad;

	layout.isolateCard = QRect(pad, y, width - 2 * pad, 148);
	layout.clone = QRect(pad + 8, y + 104, width - 2 * pad - 130, 32);
	layout.openDir = QRect(width - pad - 114, y + 104, 106, 32);
	y += layout.isolateCard.height() + pad;
	layout.contentHeight = y;
	return layout;
}

} // namespace

Panel::Panel(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: RpWidget(parent)
, _controller(controller)
, _threshold(this, st::defaultInputField, rpl::single(u"3"_q), u"3"_q)
, _host(this, st::defaultInputField, rpl::single(u"代理服务器 IP / 域名"_q))
, _port(this, st::defaultInputField, rpl::single(u"端口"_q))
, _user(this, st::defaultInputField, rpl::single(u"代理账号（可选）"_q))
, _password(
	this,
	st::defaultInputField,
	rpl::single(u"代理密码（可选）"_q))
, _device(this, st::defaultInputField, rpl::single(u"虚拟设备型号 (device_model)"_q))
, _system(this, st::defaultInputField, rpl::single(u"虚拟系统版本 (system_version)"_q))
, _lang(this, st::defaultInputField, rpl::single(u"客户端语言 (lang_code)"_q), u"zh-hans"_q) {
	setAttribute(Qt::WA_OpaquePaintEvent);
	_threshold->submits() | rpl::on_next([=] {
		Controller::Get(&_controller->session()).setSpamThreshold(
			_threshold->getLastText().toInt());
	}, lifetime());

	const auto &config = Controller::Get(&_controller->session()).config();
	_threshold->setText(QString::number(config.spam.threshold));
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
		layoutChildren();
		update();
	}, lifetime());
}

Panel::~Panel() = default;

void Panel::paintEvent(QPaintEvent *e) {
	auto p = Painter(this);
	p.fillRect(rect(), kBg);
	p.fillRect(QRect(0, 0, width(), st::observerHeaderHeight), kCard);
	p.setPen(kText);
	p.setFont(st::semiboldFont);
	p.drawText(
		QRect(st::observerPadding, 0, 150, st::observerHeaderHeight),
		Qt::AlignVCenter,
		u"观察工具管理页"_q);

	const auto collect = QRect(158, 8, 84, 28);
	const auto env = QRect(248, 8, 108, 28);
	p.setPen(Qt::NoPen);
	p.setBrush(_page == 0 ? kBlue : kCardAlt);
	p.drawRoundedRect(collect, 14, 14);
	p.setBrush(_page == 1 ? kGreenSoft : kCardAlt);
	p.drawRoundedRect(env, 14, 14);
	p.setPen(_page == 0 ? Qt::white : kMuted);
	p.setFont(st::normalFont);
	p.drawText(collect, Qt::AlignCenter, u"采集管理"_q);
	p.setPen(_page == 1 ? kGreen : kMuted);
	p.drawText(env, Qt::AlignCenter, u"🛡 环境隔离"_q);
	p.setPen(kMuted);
	p.drawText(
		QRect(width() - 78, 0, 68, st::observerHeaderHeight),
		Qt::AlignVCenter | Qt::AlignRight,
		u"收起 ×"_q);

	p.save();
	p.translate(0, -_scroll);
	if (_page == 0) {
		paintCollect(p);
	} else {
		paintEnv(p);
	}
	p.restore();
}

void Panel::paintCollect(Painter &p) {
	auto &controller = Controller::Get(&_controller->session());
	const auto targets = controller.visibleTargets();
	const auto selected = FindTarget(
		controller.config(),
		controller.config().selectedPeerId);
	const auto channel = selected && selected->kind == TargetKind::Channel;
	const auto layout = BuildCollectLayout(width(), int(targets.size()), channel);
	const auto status = CurrentStatus();
	const auto proxy = CurrentProxy();

	PaintCard(p, layout.status, kGreen);
	p.setPen(Qt::NoPen);
	p.setBrush(kGreen);
	p.drawEllipse(QRect(layout.status.left() + 10, layout.status.top() + 12, 8, 8));
	p.setPen(kText);
	p.setFont(st::normalFont);
	const auto ip = status.exitIp.empty()
		? u"出口 IP 未核验"_q
		: QString::fromStdString(status.exitIp);
	const auto region = status.region.empty()
		? QString()
		: (u" ("_q + QString::fromStdString(status.region) + ' ' + ProtocolName(proxy.kind) + ')');
	const auto device = QString::fromStdString(
		status.deviceModel.empty() ? "本机默认" : status.deviceModel);
	p.drawText(
		layout.status.adjusted(24, 0, -110, 0),
		Qt::AlignVCenter,
		ip + region + u"  |  "_q + device);
	if (status.killSwitch) {
		PaintBadge(
			p,
			QRect(layout.status.right() - 96, layout.status.top() + 6, 86, 20),
			u"禁直连已锁"_q,
			kGreenSoft,
			kGreen);
	}

	PaintCard(p, layout.targetsCard, kLine);
	p.setPen(kAmber);
	p.setFont(st::semiboldFont);
	p.drawText(
		layout.targetsCard.adjusted(12, 8, -90, 0),
		Qt::AlignTop,
		u"① 采集目标（左列表自动同步 · 群双独立开关）"_q);
	PaintBadge(
		p,
		QRect(layout.targetsCard.right() - 78, layout.targetsCard.top() + 8, 66, 20),
		u"共 "_q + QString::number(targets.size()) + u" 个目标"_q,
		kBlueSoft,
		kBlue);
	for (auto i = 0; i != int(targets.size()); ++i) {
		const auto &target = targets[i];
		const auto row = layout.targetRows[i];
		const auto chosen = (target.peerId == controller.config().selectedPeerId);
		p.setPen(QPen(chosen ? kBlue : kLine, chosen ? 2 : 1));
		p.setBrush(chosen ? kBlueSoft : kCardAlt);
		p.drawRoundedRect(row, 8, 8);
		const auto tag = QRect(row.left() + 8, row.top() + 11, 36, 20);
		PaintBadge(
			p,
			tag,
			target.kind == TargetKind::Channel ? u"频道"_q : u"群"_q,
			target.kind == TargetKind::Channel ? kAmberSoft : kBlueSoft,
			target.kind == TargetKind::Channel ? kAmber : kBlue);
		p.setPen(kText);
		p.setFont(st::semiboldFont);
		p.drawText(
			QRect(row.left() + 50, row.top(), row.width() - 180, row.height()),
			Qt::AlignVCenter,
			QString::fromStdString(target.title));
		if (target.kind == TargetKind::Group) {
			p.setPen(kMuted);
			p.setFont(st::normalFont);
			p.drawText(
				QRect(row.right() - 128, row.top() + 2, 52, 16),
				Qt::AlignCenter,
				u"发言人"_q);
			p.drawText(
				QRect(row.right() - 64, row.top() + 2, 56, 16),
				Qt::AlignCenter,
				u"文字记录"_q);
			PaintSwitch(
				p,
				QRect(row.right() - 120, row.top() + 18, st::observerSwitchWidth, st::observerSwitchHeight),
				target.speaker);
			PaintSwitch(
				p,
				QRect(row.right() - 54, row.top() + 18, st::observerSwitchWidth, st::observerSwitchHeight),
				target.textLog);
		} else {
			p.setPen(kMuted);
			p.setFont(st::normalFont);
			p.drawText(
				QRect(row.right() - 70, row.top() + 2, 62, 16),
				Qt::AlignCenter,
				u"链接采集"_q);
			PaintSwitch(
				p,
				QRect(row.right() - 54, row.top() + 18, st::observerSwitchWidth, st::observerSwitchHeight),
				target.channelLinks);
		}
	}

	PaintCard(p, layout.spamCard, kAmber);
	p.setPen(kAmber);
	p.setFont(st::semiboldFont);
	p.drawText(
		layout.spamCard.adjusted(12, 8, -120, 0),
		Qt::AlignTop,
		u"② 高频重复检测"_q);
	PaintSwitch(p, layout.spamToggle, controller.config().spam.enabled);
	PaintBadge(
		p,
		QRect(layout.spamCard.right() - 168, layout.spamCard.top() + 8, 118, 20),
		u"先记录并标出 · 已发现 "_q
			+ QString::number(controller.spamCountForSelected())
			+ u" 条"_q,
		kAmberSoft,
		kAmber);
	p.setPen(kMuted);
	p.setFont(st::normalFont);
	p.drawText(
		layout.spamCard.adjusted(12, 44, 0, 0),
		Qt::AlignTop,
		u"重复 ≥"_q);
	p.drawText(
		layout.spamCard.adjusted(118, 44, 0, 0),
		Qt::AlignTop,
		u"次  标为高频垃圾"_q);
	p.drawText(
		QRect(layout.spamCard.left() + 12, layout.spamCard.top() + 44, 280, 24),
		Qt::AlignVCenter | Qt::AlignRight,
		u"暂计入并单列标出（可随时切不计入）"_q);
	PaintSwitch(p, layout.excludeToggle, controller.config().spam.excludeFromCounts);
	p.setPen(kText);
	p.drawText(
		QRect(layout.excludeToggle.left() - 118, layout.excludeToggle.top() - 2, 112, 22),
		Qt::AlignVCenter | Qt::AlignRight,
		u"不计入发言条数"_q);

	const auto tabs = channel
		? std::vector<QString>{
			u"频道内容链接表"_q,
			u"高频标出("_q + QString::number(controller.spamCountForSelected()) + ')' }
		: std::vector<QString>{
			u"发言人统计"_q,
			u"文字聊天记录"_q,
			u"高频标出("_q + QString::number(controller.spamCountForSelected()) + ')' };
	for (auto i = 0; i != int(tabs.size()); ++i) {
		const auto tab = layout.previewTabs[i];
		p.setPen(Qt::NoPen);
		p.setBrush(_previewTab == i ? kBlue : kCardAlt);
		p.drawRoundedRect(tab, 8, 8);
		p.setPen(_previewTab == i ? Qt::white : kMuted);
		p.drawText(tab, Qt::AlignCenter, tabs[i]);
	}
	p.setPen(kText);
	p.drawText(layout.dateChip, Qt::AlignVCenter | Qt::AlignRight, DateChip(controller.config().selectedDate));

	PaintCard(p, layout.preview, kLine);
	p.setFont(st::normalFont);
	auto lineY = layout.preview.top() + 22;
	if (!channel && _previewTab == 0) {
		p.setPen(kMuted);
		p.drawText(layout.preview.left() + 10, lineY, u"用户 ID"_q);
		p.drawText(layout.preview.left() + 118, lineY, u"显示名 / 用户名"_q);
		p.drawText(layout.preview.left() + 268, lineY, u"总条数"_q);
		p.drawText(layout.preview.left() + 338, lineY, u"高频标出"_q);
		p.drawText(layout.preview.right() - 62, lineY, u"最近发言"_q);
		lineY += 18;
		for (const auto &row : controller.previewSpeakers()) {
			if (lineY > layout.preview.bottom() - 8) {
				break;
			}
			p.setPen(kText);
			p.drawText(layout.preview.left() + 10, lineY, QString::number(row.userId));
			const auto name = QString::fromStdString(row.displayName)
				+ (row.username.empty()
					? QString()
					: (u"  @"_q + QString::fromStdString(row.username)));
			p.drawText(layout.preview.left() + 118, lineY, name);
			PaintBadge(
				p,
				QRect(layout.preview.left() + 262, lineY - 14, 52, 18),
				QString::number(row.speakCount) + u" 条"_q,
				kGreenSoft,
				kGreen);
			if (row.spamCount > 0) {
				PaintBadge(
					p,
					QRect(layout.preview.left() + 332, lineY - 14, 64, 18),
					u"重复 "_q + QString::number(row.spamCount),
					kAmberSoft,
					kAmber);
			} else {
				p.setPen(kMuted);
				p.drawText(layout.preview.left() + 348, lineY, u"0"_q);
			}
			p.setPen(kMuted);
			p.drawText(layout.preview.right() - 52, lineY, BeijingTime(row.lastSpeak));
			lineY += 22;
		}
	} else if (!channel && _previewTab == 1) {
		for (const auto &row : controller.previewTexts()) {
			if (lineY > layout.preview.bottom() - 8) {
				break;
			}
			p.setPen(row.spam ? kAmber : kText);
			p.drawText(
				QRect(layout.preview.left() + 8, lineY - 14, layout.preview.width() - 16, 18),
				Qt::AlignLeft | Qt::AlignVCenter,
				QString::fromStdString(row.time) + "  "
					+ QString::fromStdString(row.displayName) + "  "
					+ QString::fromStdString(row.text));
			lineY += 20;
		}
	} else if (channel && _previewTab == 0) {
		for (const auto &row : controller.previewChannels()) {
			if (lineY > layout.preview.bottom() - 8) {
				break;
			}
			p.setPen(kText);
			p.drawText(
				layout.preview.left() + 8,
				lineY,
				QString::fromStdString(row.time) + "  "
					+ QString::fromStdString(row.title));
			lineY += 20;
		}
	} else {
		for (const auto &row : controller.previewSpam()) {
			if (lineY > layout.preview.bottom() - 8) {
				break;
			}
			p.setPen(kAmber);
			p.drawText(
				layout.preview.left() + 8,
				lineY,
				QString::fromStdString(row.time) + "  ×"
					+ QString::number(row.repeats) + "  "
					+ QString::fromStdString(row.text));
			lineY += 20;
		}
	}

	PaintCard(p, layout.pushCard, kBlue);
	p.setPen(kBlue);
	p.setFont(st::semiboldFont);
	p.drawText(
		layout.pushCard.adjusted(12, 8, 0, 0),
		Qt::AlignTop,
		u"④ 定时自动推送到指定频道"_q);
	PaintSwitch(p, layout.pushToggle, controller.config().push.enabled);
	PaintBadge(
		p,
		QRect(layout.pushCard.right() - 168, layout.pushCard.top() + 8, 156, 20),
		controller.pushStatusText(),
		kGreenSoft,
		kGreen);
	p.setPen(Qt::NoPen);
	p.setBrush(kCardAlt);
	p.drawRoundedRect(layout.pushTarget, 6, 6);
	p.drawRoundedRect(layout.pushInterval, 6, 6);
	p.setPen(kText);
	p.setFont(st::normalFont);
	p.drawText(
		layout.pushTarget.adjusted(8, 0, -8, 0),
		Qt::AlignVCenter,
		controller.config().push.title.empty()
			? u"目标频道：未选择 ▾"_q
			: (u"目标频道："_q
				+ QString::fromStdString(controller.config().push.title)
				+ u" ▾"_q));
	p.drawText(
		layout.pushInterval,
		Qt::AlignCenter,
		u"频率：每 "_q
			+ QString::number(controller.config().push.intervalMinutes)
			+ u" 分钟 ▾"_q);
	p.setPen(Qt::NoPen);
	p.setBrush(kGreenSoft);
	p.drawRoundedRect(layout.pushNow, 6, 6);
	p.setBrush(kBlue);
	p.drawRoundedRect(layout.exportCsv, 6, 6);
	p.setBrush(kCardAlt);
	p.drawRoundedRect(layout.openDir, 6, 6);
	p.setPen(kGreen);
	p.drawText(layout.pushNow, Qt::AlignCenter, u"立即推送一次"_q);
	p.setPen(Qt::white);
	p.drawText(layout.exportCsv, Qt::AlignCenter, u"导出完整 CSV"_q);
	p.setPen(kText);
	p.drawText(layout.openDir, Qt::AlignCenter, u"打开目录"_q);
}

void Panel::paintEnv(Painter &p) {
	const auto layout = BuildEnvLayout(width());
	const auto status = CurrentStatus();
	const auto proxy = CurrentProxy();

	PaintCard(p, layout.proxyCard, kGreen);
	p.setPen(kGreen);
	p.setFont(st::semiboldFont);
	p.drawText(
		layout.proxyCard.adjusted(12, 8, -90, 0),
		Qt::AlignTop,
		u"① 独立代理强绑 & 禁直连防漏"_q);
	PaintBadge(
		p,
		QRect(layout.proxyCard.right() - 86, layout.proxyCard.top() + 8, 74, 20),
		u"已连接 · "_q + (status.latencyMs >= 0
			? (QString::number(status.latencyMs) + u"ms"_q)
			: u"--"_q),
		kGreenSoft,
		kGreen);
	const auto names = std::array{ u"SOCKS5"_q, u"HTTP"_q, u"MTProto"_q };
	for (auto i = 0; i != 3; ++i) {
		p.setPen(Qt::NoPen);
		p.setBrush(_proxyTab == i ? kGreenSoft : kCardAlt);
		p.drawRoundedRect(layout.proxyTabs[i], 8, 8);
		p.setPen(_proxyTab == i ? kGreen : kMuted);
		p.setFont(st::normalFont);
		p.drawText(layout.proxyTabs[i], Qt::AlignCenter, names[i]);
	}
	p.setPen(kMuted);
	p.drawText(layout.host.translated(0, -16), u"代理服务器 IP / 域名"_q);
	p.drawText(layout.port.translated(0, -16), u"端口"_q);
	p.drawText(layout.user.translated(0, -16), u"代理账号（可选）"_q);
	p.drawText(layout.password.translated(0, -16), u"代理密码（可选）"_q);

	p.setPen(QPen(kGreen, 1));
	p.setBrush(kGreenSoft);
	p.drawRoundedRect(layout.killRow, 8, 8);
	p.setPen(kGreen);
	p.setFont(st::semiboldFont);
	p.drawText(
		layout.killRow.adjusted(10, 6, -56, -22),
		Qt::AlignVCenter,
		u"🔒 代理断开时强制断网（严禁回退本机直连）"_q);
	p.setPen(kMuted);
	p.setFont(st::normalFont);
	p.drawText(
		layout.killRow.adjusted(10, 26, -56, -4),
		Qt::AlignVCenter,
		u"同时屏蔽系统 Clash 代理串流，确保本窗口只走上方专属出口"_q);
	PaintSwitch(p, layout.killToggle, proxy.killSwitch);

	p.setPen(kMuted);
	p.drawText(
		QRect(layout.proxyCard.left() + 12, layout.check.top(), 300, layout.check.height()),
		Qt::AlignVCenter,
		u"当前核验出口："_q
			+ (status.exitIp.empty()
				? u"尚未核验"_q
				: QString::fromStdString(status.exitIp + " · " + status.region)));
	p.setPen(Qt::NoPen);
	p.setBrush(kCardAlt);
	p.drawRoundedRect(layout.check, 6, 6);
	p.setPen(kText);
	p.drawText(layout.check, Qt::AlignCenter, u"重新测速核验"_q);

	PaintCard(p, layout.identityCard, kLine);
	p.setPen(kAmber);
	p.setFont(st::semiboldFont);
	p.drawText(
		layout.identityCard.adjusted(12, 8, -110, 0),
		Qt::AlignTop,
		u"② 虚拟电脑身份伪装（防多开设备关联）"_q);
	PaintBadge(
		p,
		QRect(layout.identityCard.right() - 108, layout.identityCard.top() + 8, 96, 20),
		u"源码级自定义"_q,
		kBlueSoft,
		kBlue);
	p.setPen(kMuted);
	p.setFont(st::normalFont);
	p.drawText(layout.device.translated(0, -16), u"虚拟设备型号 (device_model)"_q);
	p.drawText(layout.system.translated(0, -16), u"虚拟系统版本 (system_version)"_q);
	p.drawText(layout.lang.translated(0, -16), u"客户端语言 (lang_code)"_q);
	p.drawText(layout.bind.translated(0, -16), u"身份绑定策略"_q);
	p.setPen(QPen(kLine, 1));
	p.setBrush(kCardAlt);
	p.drawRoundedRect(layout.bind, 6, 6);
	p.setPen(kText);
	p.drawText(layout.bind, Qt::AlignCenter, u"永久固定到当前目录"_q);
	p.setPen(Qt::NoPen);
	p.setBrush(kCardAlt);
	p.drawRoundedRect(layout.random, 6, 6);
	p.setBrush(kBlue);
	p.drawRoundedRect(layout.saveIdentity, 6, 6);
	p.setPen(kText);
	p.drawText(layout.random, Qt::AlignCenter, u"🎲 随机生成一套新虚拟电脑"_q);
	p.setPen(Qt::white);
	p.drawText(layout.saveIdentity, Qt::AlignCenter, u"保存虚拟身份"_q);
	p.setPen(kMuted);
	p.drawText(
		QRect(layout.identityCard.left() + 10, layout.identityCard.bottom() - 28, layout.identityCard.width() - 20, 22),
		Qt::AlignVCenter,
		u"说明：新登录或重新登录时生效，并永久固定到当前目录。"_q);

	PaintCard(p, layout.isolateCard, kLine);
	p.setPen(kAmber);
	p.setFont(st::semiboldFont);
	p.drawText(
		layout.isolateCard.adjusted(12, 8, -120, 0),
		Qt::AlignTop,
		u"③ 当前多开目录隔离状态"_q);
	PaintBadge(
		p,
		QRect(layout.isolateCard.right() - 148, layout.isolateCard.top() + 8, 136, 20),
		u"一文件夹 = 一台虚拟电脑"_q,
		kGreenSoft,
		kGreen);
	p.setPen(Qt::NoPen);
	p.setBrush(kCardAlt);
	const auto pathRect = QRect(
		layout.isolateCard.left() + 10,
		layout.isolateCard.top() + 36,
		layout.isolateCard.width() - 20,
		28);
	p.drawRoundedRect(pathRect, 6, 6);
	p.setPen(kText);
	p.setFont(st::normalFont);
	p.drawText(pathRect.adjusted(8, 0, -80, 0), Qt::AlignVCenter, InstancePathLabel());
	PaintBadge(
		p,
		QRect(pathRect.right() - 76, pathRect.top() + 4, 68, 20),
		u"独立运行中"_q,
		kGreenSoft,
		kGreen);
	PaintBadge(p, QRect(pathRect.left(), pathRect.bottom() + 8, 108, 20), u"✓ 独立 tdata 会话"_q, kGreenSoft, kGreen);
	PaintBadge(p, QRect(pathRect.left() + 114, pathRect.bottom() + 8, 118, 20), u"✓ 独立导出 CSV 目录"_q, kGreenSoft, kGreen);
	PaintBadge(p, QRect(pathRect.left() + 238, pathRect.bottom() + 8, 118, 20), u"✓ 不共享缓存与配置"_q, kGreenSoft, kGreen);
	p.setPen(Qt::NoPen);
	p.setBrush(kGreen);
	p.drawRoundedRect(layout.clone, 8, 8);
	p.setBrush(kCardAlt);
	p.drawRoundedRect(layout.openDir, 8, 8);
	p.setPen(Qt::white);
	p.drawText(layout.clone, Qt::AlignCenter, u"➕ 一键克隆新多开目录（自动生成 Account_02）"_q);
	p.setPen(kText);
	p.drawText(layout.openDir, Qt::AlignCenter, u"打开目录"_q);
}

void Panel::resizeEvent(QResizeEvent *e) {
	layoutChildren();
}

void Panel::wheelEvent(QWheelEvent *e) {
	const auto delta = e->angleDelta().y();
	const auto selected = FindTarget(
		Controller::Get(&_controller->session()).config(),
		Controller::Get(&_controller->session()).config().selectedPeerId);
	const auto channel = selected && selected->kind == TargetKind::Channel;
	const auto content = (_page == 0)
		? BuildCollectLayout(
			width(),
			int(Controller::Get(&_controller->session()).visibleTargets().size()),
			channel).contentHeight
		: BuildEnvLayout(width()).contentHeight;
	const auto maxScroll = std::max(0, content - height());
	_scroll = std::clamp(_scroll - delta / 4, 0, maxScroll);
	layoutChildren();
	update();
}

void Panel::layoutChildren() {
	const auto collect = (_page == 0);
	_threshold->setVisible(collect);
	_host->setVisible(!collect);
	_port->setVisible(!collect);
	_user->setVisible(!collect);
	_password->setVisible(!collect);
	_device->setVisible(!collect);
	_system->setVisible(!collect);
	_lang->setVisible(!collect);
	if (collect) {
		const auto selected = FindTarget(
			Controller::Get(&_controller->session()).config(),
			Controller::Get(&_controller->session()).config().selectedPeerId);
		const auto channel = selected && selected->kind == TargetKind::Channel;
		const auto layout = BuildCollectLayout(
			width(),
			int(Controller::Get(&_controller->session()).visibleTargets().size()),
			channel);
		_threshold->setGeometry(layout.threshold.translated(0, -_scroll));
	} else {
		const auto layout = BuildEnvLayout(width());
		_host->setGeometry(layout.host.translated(0, -_scroll));
		_port->setGeometry(layout.port.translated(0, -_scroll));
		_user->setGeometry(layout.user.translated(0, -_scroll));
		_password->setGeometry(layout.password.translated(0, -_scroll));
		_device->setGeometry(layout.device.translated(0, -_scroll));
		_system->setGeometry(layout.system.translated(0, -_scroll));
		_lang->setGeometry(layout.lang.translated(0, -_scroll));
	}
}

void Panel::mousePressEvent(QMouseEvent *e) {
	const auto pos = e->pos();
	if (QRect(158, 8, 84, 28).contains(pos)) {
		_page = 0;
		_scroll = 0;
		layoutChildren();
		update();
		return;
	} else if (QRect(248, 8, 108, 28).contains(pos)) {
		_page = 1;
		_scroll = 0;
		layoutChildren();
		update();
		return;
	} else if (QRect(width() - 78, 0, 70, st::observerHeaderHeight).contains(pos)) {
		SetPanelOpen(_controller, false);
		return;
	}

	const auto contentPos = pos + QPoint(0, _scroll);
	auto &controller = Controller::Get(&_controller->session());
	if (_page == 1) {
		const auto layout = BuildEnvLayout(width());
		if (layout.proxyTabs[0].contains(contentPos)) {
			_proxyTab = 0;
		} else if (layout.proxyTabs[1].contains(contentPos)) {
			_proxyTab = 1;
		} else if (layout.proxyTabs[2].contains(contentPos)) {
			_proxyTab = 2;
		} else if (layout.killRow.contains(contentPos)) {
			saveProxyFromFields();
			auto proxy = CurrentProxy();
			proxy.killSwitch = !proxy.killSwitch;
			SaveProxy(proxy);
		} else if (layout.check.contains(contentPos)) {
			saveProxyFromFields();
			CheckProxy([=](EnvStatus) { update(); });
		} else if (layout.random.contains(contentPos)) {
			const auto identity = RandomIdentity();
			_device->setText(QString::fromStdString(identity.deviceModel));
			_system->setText(QString::fromStdString(identity.systemVersion));
			_lang->setText(u"zh-hans"_q);
		} else if (layout.saveIdentity.contains(contentPos)) {
			saveIdentityFromFields();
		} else if (layout.clone.contains(contentPos)) {
			const auto path = CloneInstance();
			_controller->showToast(path.isEmpty()
				? u"克隆失败"_q
				: (u"已生成 "_q + path));
		} else if (layout.openDir.contains(contentPos)) {
			File::ShowInFolder(InstancePathLabel());
		} else {
			saveProxyFromFields();
		}
		layoutChildren();
		update();
		return;
	}

	const auto selected = FindTarget(
		controller.config(),
		controller.config().selectedPeerId);
	const auto channel = selected && selected->kind == TargetKind::Channel;
	const auto targets = controller.visibleTargets();
	const auto layout = BuildCollectLayout(width(), int(targets.size()), channel);
	for (auto i = 0; i != int(targets.size()); ++i) {
		const auto &target = targets[i];
		const auto row = layout.targetRows[i];
		if (!row.contains(contentPos)) {
			continue;
		}
		controller.selectPeer(target.peerId);
		if (target.kind == TargetKind::Group) {
			const auto speaker = QRect(
				row.right() - 120,
				row.top() + 18,
				st::observerSwitchWidth,
				st::observerSwitchHeight);
			const auto textLog = QRect(
				row.right() - 54,
				row.top() + 18,
				st::observerSwitchWidth,
				st::observerSwitchHeight);
			if (speaker.contains(contentPos)) {
				controller.setSpeaker(target.peerId, !target.speaker);
			} else if (textLog.contains(contentPos)) {
				controller.setTextLog(target.peerId, !target.textLog);
			}
		} else {
			const auto links = QRect(
				row.right() - 54,
				row.top() + 18,
				st::observerSwitchWidth,
				st::observerSwitchHeight);
			if (links.contains(contentPos)) {
				controller.setChannelLinks(target.peerId, !target.channelLinks);
			}
		}
		_previewTab = 0;
		layoutChildren();
		update();
		return;
	}
	if (layout.spamToggle.contains(contentPos)) {
		controller.setSpamEnabled(!controller.config().spam.enabled);
	} else if (layout.excludeToggle.contains(contentPos)) {
		controller.setExcludeSpam(!controller.config().spam.excludeFromCounts);
	} else if (layout.dateChip.contains(contentPos)) {
		shiftDate(-1);
	} else if (layout.pushToggle.contains(contentPos)) {
		controller.setPushEnabled(!controller.config().push.enabled);
	} else if (layout.pushTarget.contains(contentPos)) {
		pickPushTarget();
	} else if (layout.pushInterval.contains(contentPos)) {
		const auto current = controller.config().push.intervalMinutes;
		controller.setPushInterval(current == 15 ? 30 : current == 30 ? 60 : 15);
	} else if (layout.pushNow.contains(contentPos)) {
		controller.pushNow();
	} else if (layout.exportCsv.contains(contentPos)) {
		const auto exported = controller.exportCsv();
		_controller->showToast(exported.isEmpty()
			? u"导出失败"_q
			: (u"已导出 UTF-8 BOM CSV："_q + exported));
	} else if (layout.openDir.contains(contentPos)) {
		controller.openExportDir();
	} else {
		for (auto i = 0; i != int(layout.previewTabs.size()); ++i) {
			if (layout.previewTabs[i].contains(contentPos)) {
				_previewTab = i;
				break;
			}
		}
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

void Panel::shiftDate(int days) {
	auto &controller = Controller::Get(&_controller->session());
	auto date = QDate::fromString(
		QString::fromStdString(controller.config().selectedDate),
		u"yyyy-MM-dd"_q);
	if (!date.isValid()) {
		date = QDate::fromString(TodayBeijing(), u"yyyy-MM-dd"_q);
	}
	controller.setDate(date.addDays(days).toString(u"yyyy-MM-dd"_q));
}

} // namespace Ayu::Observer
