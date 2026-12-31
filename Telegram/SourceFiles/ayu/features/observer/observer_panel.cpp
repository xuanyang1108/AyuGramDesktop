// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/observer/observer_panel.h"

#include "ayu/features/observer/observer_controller.h"
#include "ayu/features/observer/observer_light.h"
#include "ayu/features/observer/observer_store.h"
#include "ayu/features/observer/observer_window.h"
#include "core/application.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "styles/style_observer.h"
#include "ui/painter.h"
#include "window/window_session_controller.h"

#include <QtGui/QFontMetrics>
#include <QtGui/QPainterPath>

#include "data/data_peer.h"
#include "data/data_peer_id.h"
#include "data/data_session.h"
#include "data/data_user.h"

#include <QtCore/QPoint>
#include <QtWidgets/QAbstractButton>
#include <QtWidgets/QFrame>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QScrollBar>
#include <QtWidgets/QVBoxLayout>

namespace Ayu::Observer {
namespace {

[[nodiscard]] QString CollectLabel(const CollectFlags &flags) {
	auto parts = QStringList();
	if (flags.text) {
		parts.push_back(u"文字"_q);
	}
	if (flags.photo) {
		parts.push_back(u"图"_q);
	}
	if (flags.voice) {
		parts.push_back(u"语音"_q);
	}
	if (flags.video) {
		parts.push_back(u"视频"_q);
	}
	if (flags.fileLink) {
		parts.push_back(u"文件"_q);
	}
	return parts.isEmpty() ? u"采集项 v"_q : (parts.join(u"·"_q) + u" v"_q);
}

class KindIcon final : public Ui::RpWidget {
public:
	KindIcon(QWidget *parent, bool channel)
	: RpWidget(parent)
	, _channel(channel) {
		setFixedSize(18, 18);
		MakeObserverTransparent(this);
	}

	void setActive(bool active) {
		_active = active;
		update();
	}

	void setChannel(bool channel) {
		_channel = channel;
		update();
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		Painter p(this);
		PainterHighQualityEnabler hq(p);
		const auto color = !_active
			? QColor(0x64, 0x74, 0x8B)
			: (_channel ? QColor(0x05, 0x96, 0x69) : QColor(0x25, 0x63, 0xEB));
		p.setPen(Qt::NoPen);
		p.setBrush(color);
		if (_channel) {
			auto horn = QPainterPath();
			horn.moveTo(3, 7);
			horn.lineTo(11, 3);
			horn.lineTo(11, 15);
			horn.lineTo(3, 11);
			horn.closeSubpath();
			p.drawPath(horn);
			p.drawRoundedRect(QRectF(11, 6, 4, 6), 1, 1);
		} else {
			p.drawEllipse(QRectF(2, 3, 7, 7));
			p.drawEllipse(QRectF(9, 3, 7, 7));
			p.drawEllipse(QRectF(1, 11, 8, 6));
			p.drawEllipse(QRectF(9, 11, 8, 6));
		}
	}

private:
	bool _channel = false;
	bool _active = false;
};

class CountBadge final : public Ui::RpWidget {
public:
	explicit CountBadge(QWidget *parent)
	: RpWidget(parent) {
		setAttribute(Qt::WA_TransparentForMouseEvents);
		MakeObserverTransparent(this);
	}

	void setText(const QString &text) {
		_text = text;
		update();
	}

	void setHot(bool hot) {
		_hot = hot;
		update();
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		Painter p(this);
		PainterHighQualityEnabler hq(p);
		auto path = QPainterPath();
		path.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
		p.fillPath(path, _hot ? QColor(0xEF, 0xF6, 0xFF) : QColor(0xF1, 0xF5, 0xF9));
		p.setPen(_hot ? QColor(0x25, 0x63, 0xEB) : QColor(0x94, 0xA3, 0xB8));
		p.drawText(rect(), Qt::AlignCenter, _text);
	}

private:
	QString _text;
	bool _hot = false;

};

class TargetRow final : public Ui::RpWidget {
public:
	TargetRow(QWidget *parent, std::int64_t peerId)
	: RpWidget(parent)
	, _peerId(peerId) {
		setFixedHeight(42);
		MakeObserverTransparent(this);
		_icon = new KindIcon(this, false);
		_name = new LightPillButton(this, QString(), PillKind::Row);
		_count = new CountBadge(this);
		_collect = new LightPillButton(this, u"采集项 v"_q, PillKind::Ghost);
		_toggle = new LightToggleSwitch(this);
		_detail = new LightPillButton(this, u"详情 ›"_q, PillKind::Ghost);
	}

	void apply(
			const TargetToggle &target,
			bool selected,
			bool detailOpen,
			int observed) {
		_icon->setChannel(target.kind == TargetKind::Channel);
		_icon->setActive(target.collect.enabled);
		_name->setKind(selected ? PillKind::RowOn : PillKind::Row);
		_channel = target.kind == TargetKind::Channel;
		_collect->setLabel(CollectLabel(target.collect));
		_toggle->setChecked(target.collect.enabled);
		_detail->setKind(detailOpen ? PillKind::RowOn : PillKind::Ghost);
		_title = QString::fromStdString(target.title);
		_observed = observed;
		refreshName();
	}

	[[nodiscard]] std::int64_t peerId() const {
		return _peerId;
	}
	[[nodiscard]] QString title() const {
		return _title;
	}
	[[nodiscard]] LightPillButton *nameButton() const { return _name; }
	[[nodiscard]] LightPillButton *collectButton() const { return _collect; }
	[[nodiscard]] LightToggleSwitch *toggle() const { return _toggle; }
	[[nodiscard]] LightPillButton *detailButton() const { return _detail; }

protected:
	void resizeEvent(QResizeEvent *e) override {
		_detail->setGeometry(width() - 72, 6, 66, 30);
		_toggle->move(width() - 112, 12);
		_collect->setGeometry(width() - 210, 6, 92, 30);
		_icon->move(4, 12);
		_name->setGeometry(24, 4, width() - 242, 34);
		refreshName();
	}

private:
	void refreshName() {
		const auto badge = QString::number(_observed) + u"条"_q;
		const auto badgeWidth = QFontMetrics(font()).horizontalAdvance(badge) + 16;
		const auto available = std::max(24, _name->width() - badgeWidth - 18);
		_name->setLabel(QFontMetrics(_name->font()).elidedText(
			_title,
			Qt::ElideRight,
			available));
		_count->setText(badge);
		_count->setHot(_observed > 0);
		_count->setGeometry(
			_name->x() + _name->width() - badgeWidth - 6,
			_name->y() + 7,
			badgeWidth,
			20);
		_count->raise();
	}

	std::int64_t _peerId = 0;
	QString _title;
	int _observed = 0;
	KindIcon *_icon = nullptr;
	bool _channel = false;
	LightPillButton *_name = nullptr;
	CountBadge *_count = nullptr;
	LightPillButton *_collect = nullptr;
	LightToggleSwitch *_toggle = nullptr;
	LightPillButton *_detail = nullptr;
};

[[nodiscard]] bool AccountCollecting(not_null<Main::Account*> account) {
	if (!account->sessionExists()) {
		return false;
	}
	const auto controller = Controller::TryGet(&account->session());
	if (!controller) {
		return false;
	}
	for (const auto &target : controller->config().targets) {
		if (target.collect.enabled) {
			return true;
		}
	}
	return false;
}

[[nodiscard]] int PeerObserved(const Controller *controller, std::int64_t peerId, bool channel) {
	if (!controller) {
		return 0;
	}
	auto count = 0;
	if (channel) {
		for (const auto &row : controller->data().channels) {
			if (row.peerId == peerId) {
				++count;
			}
		}
	} else {
		for (const auto &row : controller->data().texts) {
			if (row.peerId == peerId) {
				++count;
			}
		}
	}
	return count;
}

[[nodiscard]] int AccountObserved(not_null<Main::Account*> account) {
	if (!account->sessionExists()) {
		return 0;
	}
	const auto controller = Controller::TryGet(&account->session());
	if (!controller) {
		return 0;
	}
	return int(controller->data().texts.size() + controller->data().channels.size());
}

class AccountChip final : public QAbstractButton {
public:
	AccountChip(QWidget *parent, not_null<Main::Account*> account)
	: QAbstractButton(parent)
	, _account(account) {
		setCursor(Qt::PointingHandCursor);
		setFixedHeight(st::observerAccountButtonHeight);
		refresh(nullptr);
	}

	void refresh(Main::Account *shown) {
		_active = shown && (shown == _account.get());
		_collecting = AccountCollecting(_account);
		_observed = AccountObserved(_account);
		if (_account->sessionExists()) {
			_name = _account->session().user()->name();
		} else {
			_name = u"未登录"_q;
		}
		update();
	}

	[[nodiscard]] not_null<Main::Account*> account() const {
		return _account;
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		Painter p(this);
		PainterHighQualityEnabler hq(p);
		auto path = QPainterPath();
		path.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
		p.fillPath(path, _active ? QColor(0xF0, 0xF7, 0xFF) : QColor(0xFF, 0xFF, 0xFF));
		p.setPen(QPen(_active ? QColor(0x25, 0x63, 0xEB) : QColor(0xE5, 0xE7, 0xEB), _active ? 2. : 1.));
		p.drawPath(path);
		const auto badge = QRect(8, 8, 18, 18);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(0x25, 0x63, 0xEB));
		p.drawEllipse(badge);
		p.setPen(QColor(0xFF, 0xFF, 0xFF));
		p.drawText(badge, Qt::AlignCenter, _name.isEmpty() ? u"?"_q : _name.left(1));
		p.setPen(QColor(0x11, 0x18, 0x27));
		const auto name = QFontMetrics(font()).elidedText(_name, Qt::ElideRight, width() - 34);
		p.drawText(QRect(30, 6, width() - 36, 20), Qt::AlignVCenter | Qt::AlignLeft, name);
		p.setPen(_collecting ? QColor(0x25, 0x63, 0xEB) : QColor(0x64, 0x74, 0x8B));
		p.drawText(
			QRect(8, 28, width() - 52, 18),
			Qt::AlignVCenter | Qt::AlignLeft,
			_collecting ? u"● 采集中"_q : u"● 空闲"_q);
		const auto countText = QString::number(_observed) + u"条"_q;
		const auto countWidth = QFontMetrics(font()).horizontalAdvance(countText) + 10;
		const auto countRect = QRect(width() - countWidth - 6, 28, countWidth, 16);
		auto countPath = QPainterPath();
		countPath.addRoundedRect(QRectF(countRect), 7, 7);
		p.fillPath(
			countPath,
			_observed > 0 ? QColor(0xDB, 0xEA, 0xFE) : QColor(0xF1, 0xF5, 0xF9));
		p.setPen(_observed > 0 ? QColor(0x1D, 0x4E, 0xD8) : QColor(0x94, 0xA3, 0xB8));
		p.drawText(countRect, Qt::AlignCenter, countText);
	}

private:
	const not_null<Main::Account*> _account;
	QString _name;
	int _observed = 0;
	bool _active = false;
	bool _collecting = false;

};

} // namespace

Panel::Panel(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: RpWidget(parent)
, _controller(controller) {
	setAutoFillBackground(false);
	setAttribute(Qt::WA_NoSystemBackground);
	setAttribute(Qt::WA_OpaquePaintEvent);
	build();
	watchSession();
}

Window::SessionController *Panel::controller() const {
	return _controller;
}

void Panel::watchSession() {
	_sessionLifetime.destroy();
	if (!_controller) {
		return;
	}
	Controller::Get(&_controller->session()).changes(
	) | rpl::on_next([=] {
		scheduleSync();
	}, _sessionLifetime);
}

void Panel::rebind(not_null<Window::SessionController*> controller) {
	_controller = controller;
	watchSession();
	refresh();
}

void Panel::scheduleSync() {
	if (_syncScheduled) {
		return;
	}
	_syncScheduled = true;
	crl::on_main(this, [=] {
		_syncScheduled = false;
		if (_controller) {
			syncRows();
		}
	});
}

Panel::~Panel() = default;

void Panel::paintEvent(QPaintEvent *e) {
	Painter p(this);
	PaintObserverWallpaper(p, rect());
}

void Panel::refresh() {
	if (!_controller) {
		return;
	}
	Controller::Get(&_controller->session()).syncTargets();
	syncRows();
}

void Panel::rebuildSoon() {
	scheduleSync();
}

void Panel::build() {
	const auto root = new QVBoxLayout(this);
	root->setContentsMargins(0, 0, 0, 0);
	root->setSpacing(0);
	const auto headerBar = new LightHeader(this);
	const auto header = new QHBoxLayout(headerBar);
	header->setContentsMargins(
		st::observerPadding,
		0,
		st::observerPadding,
		0);
	header->addWidget(new LightLabel(headerBar, u"观察工具"_q, QColor(0x11, 0x18, 0x27), true));
	_collectTab = new LightPillButton(headerBar, u"采集管理"_q, PillKind::TabOn);
	_pushTab = new LightPillButton(headerBar, u"推送管理"_q, PillKind::TabOff);
	_blackTab = new LightPillButton(headerBar, u"黑名单"_q, PillKind::TabOff);
	header->addWidget(_collectTab);
	header->addWidget(_pushTab);
	header->addWidget(_blackTab);
	header->addStretch();
	const auto close = new LightPillButton(headerBar, u"收起 ×"_q, PillKind::Ghost);
	header->addWidget(close);
	root->addWidget(headerBar);
	connect(_collectTab, &QAbstractButton::clicked, this, [=] { showPage(0); });
	connect(_pushTab, &QAbstractButton::clicked, this, [=] { showPage(1); });
	connect(_blackTab, &QAbstractButton::clicked, this, [=] { showPage(2); });
	connect(close, &QAbstractButton::clicked, this, [=] {
		if (const auto live = controller()) {
			SetPanelOpen(live, false);
		}
	});

	const auto body = new QWidget(this);
	MakeObserverTransparent(body);
	const auto bodyLayout = new QVBoxLayout(body);
	bodyLayout->setContentsMargins(
		st::observerPadding,
		st::observerPadding,
		st::observerPadding,
		st::observerPadding);
	root->addWidget(body, 1);

	_accountsCard = new LightCard(body, QColor(0xE2, 0xED, 0xF5));
	const auto accountsBox = new QVBoxLayout(_accountsCard);
	accountsBox->setContentsMargins(10, 8, 10, 8);
	const auto accountsHead = new QHBoxLayout();
	_accountsTitle = new LightLabel(
		_accountsCard,
		u"账号切换（一行 5 个，超 5 个自动换行）"_q,
		QColor(0x11, 0x18, 0x27),
		true);
	_accountsSummary = new LightLabel(_accountsCard, QString(), QColor(0x47, 0x55, 0x69));
	accountsHead->addWidget(_accountsTitle, 1);
	accountsHead->addWidget(_accountsSummary);
	accountsBox->addLayout(accountsHead);
	_accountsGrid = new QWidget(_accountsCard);
	MakeObserverTransparent(_accountsGrid);
	_accountsLayout = new QGridLayout(_accountsGrid);
	_accountsLayout->setContentsMargins(0, 0, 0, 0);
	_accountsLayout->setHorizontalSpacing(6);
	_accountsLayout->setVerticalSpacing(6);
	accountsBox->addWidget(_accountsGrid);
	bodyLayout->addWidget(_accountsCard);

	_collectPage = new QWidget(body);
	MakeObserverTransparent(_collectPage);
	const auto collectLayout = new QVBoxLayout(_collectPage);
	collectLayout->setContentsMargins(0, 0, 0, 0);
	const auto filters = new QHBoxLayout();
	filters->setSpacing(0);
	_groupTab = new LightPillButton(_collectPage, u"群"_q, PillKind::TabOn);
	_channelTab = new LightPillButton(_collectPage, u"频道"_q, PillKind::TabOff);
	_groupTab->setGlyph(PillGlyph::Group);
	_channelTab->setGlyph(PillGlyph::Channel);
	filters->addWidget(_groupTab);
	filters->addSpacing(st::observerFilterGap);
	filters->addWidget(_channelTab);
	filters->addSpacing(st::observerSearchGap);
	_search = new ObserverSearch(_collectPage, u"搜索群名称..."_q);
	filters->addWidget(_search, 1);
	collectLayout->addLayout(filters);
	connect(_groupTab, &QAbstractButton::clicked, this, [=] {
		_channelMode = false;
		_search->setPlaceholderText(u"搜索群名称..."_q);
		syncRows();
	});
	connect(_channelTab, &QAbstractButton::clicked, this, [=] {
		_channelMode = true;
		_search->setPlaceholderText(u"搜索频道名称..."_q);
		syncRows();
	});
	connect(_search->field(), &QLineEdit::textChanged, this, [=](const QString &) {
		applyFilter();
	});
	_scroll = new QScrollArea(_collectPage);
	_scroll->setWidgetResizable(true);
	_scroll->setFrameShape(QFrame::NoFrame);
	MakeObserverTransparent(_scroll);
	MakeObserverTransparent(_scroll->viewport());
	_list = new QWidget(_scroll);
	MakeObserverTransparent(_list);
	_listLayout = new QVBoxLayout(_list);
	_listLayout->setContentsMargins(0, 0, 0, 0);
	_scroll->setWidget(_list);
	MakeObserverTransparent(_list);
	MakeObserverTransparent(_scroll->viewport());
	collectLayout->addWidget(_scroll, 1);
	bodyLayout->addWidget(_collectPage, 1);

	_pushPage = new QWidget(body);
	MakeObserverTransparent(_pushPage);
	const auto pushLayout = new QVBoxLayout(_pushPage);
	pushLayout->setContentsMargins(0, 0, 0, 0);
	const auto pushCard = new LightCard(_pushPage);
	const auto pushBox = new QVBoxLayout(pushCard);
	const auto pushHead = new QHBoxLayout();
	pushHead->addWidget(new LightLabel(pushCard, u"定时自动推送"_q, QColor(0x0F, 0x17, 0x2A), true));
	_pushToggle = new LightToggleSwitch(pushCard);
	pushHead->addWidget(_pushToggle);
	pushBox->addLayout(pushHead);
	_bindBot = new LightPillButton(pushCard, u"绑定机器人"_q, PillKind::Green);
	_channel = new LightPillButton(pushCard, u"频道：未选择 v"_q, PillKind::Ghost);
	_freq = new LightPillButton(pushCard, u"每 30 分钟 v"_q, PillKind::Ghost);
	_testPush = new LightPillButton(pushCard, u"立即测试推送"_q, PillKind::Green);
	pushBox->addWidget(_bindBot);
	pushBox->addWidget(_channel);
	pushBox->addWidget(_freq);
	pushBox->addWidget(_testPush);
	pushLayout->addWidget(pushCard);
	const auto exportCard = new LightCard(_pushPage);
	const auto exportBox = new QVBoxLayout(exportCard);
	exportBox->addWidget(new LightLabel(exportCard, u"本地表格导出"_q, QColor(0x0F, 0x17, 0x2A), true));
	_split = new LightPillButton(exportCard, u"按群/频道分开导出 (.xlsx)"_q, PillKind::Primary);
	_combined = new LightPillButton(exportCard, u"整体汇总导出 (.xlsx)"_q, PillKind::Primary);
	_openDir = new LightPillButton(exportCard, u"打开导出目录"_q, PillKind::Ghost);
	exportBox->addWidget(_split);
	exportBox->addWidget(_combined);
	exportBox->addWidget(_openDir);
	pushLayout->addWidget(exportCard);
	pushLayout->addStretch();
	bodyLayout->addWidget(_pushPage, 1);
	_pushPage->hide();

	_blackPage = new QWidget(body);
	MakeObserverTransparent(_blackPage);
	const auto blackLayout = new QVBoxLayout(_blackPage);
	blackLayout->setContentsMargins(0, 0, 0, 0);
	_blackCount = new LightLabel(_blackPage, u"黑名单 (0)"_q, QColor(0x0F, 0x17, 0x2A), true);
	blackLayout->addWidget(_blackCount);
	_blackSearch = MakeLightField(_blackPage, u"搜索显示名或用户 ID"_q);
	blackLayout->addWidget(_blackSearch);
	_exportBlack = new LightPillButton(_blackPage, u"导出黑名单 (.xlsx)"_q, PillKind::Primary);
	blackLayout->addWidget(_exportBlack);
	_blackList = new QWidget(_blackPage);
	MakeObserverTransparent(_blackList);
	_blackLayout = new QVBoxLayout(_blackList);
	blackLayout->addWidget(_blackList, 1);
	bodyLayout->addWidget(_blackPage, 1);
	_blackPage->hide();

	connect(_pushToggle, &QAbstractButton::toggled, this, [=](bool on) {
		if (const auto live = controller()) {
			Controller::Get(&live->session()).setPushEnabled(on);
		}
	});
	connect(_bindBot, &QAbstractButton::clicked, this, [=] { showBotDialog(); });
	connect(_channel, &QAbstractButton::clicked, this, [=] { showChannelPicker(); });
	connect(_freq, &QAbstractButton::clicked, this, [=] {
		if (const auto live = controller()) {
			auto &observer = Controller::Get(&live->session());
			const auto current = observer.config().push.intervalMinutes;
			observer.setPushInterval(current == 15 ? 30 : current == 30 ? 60 : 15);
		}
	});
	connect(_testPush, &QAbstractButton::clicked, this, [=] {
		if (const auto live = controller()) {
			Controller::Get(&live->session()).pushNow();
		}
	});
	connect(_split, &QAbstractButton::clicked, this, [=] {
		if (const auto live = controller()) {
			live->showToast(Controller::Get(&live->session()).exportExcelSplit());
		}
	});
	connect(_combined, &QAbstractButton::clicked, this, [=] {
		if (const auto live = controller()) {
			live->showToast(Controller::Get(&live->session()).exportExcelCombined());
		}
	});
	connect(_openDir, &QAbstractButton::clicked, this, [=] {
		if (const auto live = controller()) {
			Controller::Get(&live->session()).openExportDir();
		}
	});
	connect(_exportBlack, &QAbstractButton::clicked, this, [=] {
		if (const auto live = controller()) {
			live->showToast(Controller::Get(&live->session()).exportBlacklist());
		}
	});
	connect(_blackSearch, &QLineEdit::textChanged, this, [=](const QString &) {
		syncBlacklist();
	});
	syncRows();
}

void Panel::showPage(int page) {
	_page = page;
	_collectPage->setVisible(page == 0);
	_pushPage->setVisible(page == 1);
	_blackPage->setVisible(page == 2);
	_accountsCard->setVisible(page == 0);
	_collectTab->setKind(page == 0 ? PillKind::TabOn : PillKind::TabOff);
	_pushTab->setKind(page == 1 ? PillKind::TabOn : PillKind::TabOff);
	_blackTab->setKind(page == 2 ? PillKind::TabOn : PillKind::TabOff);
	syncRows();
}

void Panel::syncAccounts() {
	_accountsLifetime.destroy();
	const auto children = _accountsGrid->findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly);
	for (const auto child : children) {
		child->hide();
		child->setParent(nullptr);
		child->deleteLater();
	}
	const auto live = controller();
	const auto shown = live ? &live->session().account() : nullptr;
	auto count = 0;
	auto collecting = 0;
	auto index = 0;
	for (const auto &[accountIndex, account] : Core::App().domain().accounts()) {
		if (!account->sessionExists()) {
			continue;
		}
		++count;
		if (AccountCollecting(not_null<Main::Account*>(account.get()))) {
			++collecting;
		}
		const auto chip = new AccountChip(
			_accountsGrid,
			not_null<Main::Account*>(account.get()));
		chip->refresh(shown);
		_accountsLayout->addWidget(chip, index / 5, index % 5);
		++index;
		connect(chip, &QAbstractButton::clicked, this, [=] {
			const auto current = controller();
			if (chip->account() != &Core::App().domain().active()
				|| (current && chip->account() != &current->session().account())) {
				Core::App().domain().activate(chip->account());
			}
		});
		if (const auto observer = Controller::TryGet(&account->session())) {
			observer->changes(
			) | rpl::on_next([=] {
				scheduleSync();
			}, _accountsLifetime);
		}
	}
	for (auto column = 0; column != 5; ++column) {
		_accountsLayout->setColumnStretch(column, 1);
	}
	_accountsSummary->setText(
		u"共 "_q + QString::number(count)
			+ u" 号："_q + QString::number(collecting)
			+ u" 采集中 / "_q + QString::number(count - collecting)
			+ u" 空闲"_q);
}

void Panel::syncRows() {
	const auto live = controller();
	if (!live) {
		return;
	}
	syncAccounts();
	const auto controller = &Controller::Get(&live->session());
	const auto targets = controller->visibleTargets();
	auto groups = 0;
	auto channels = 0;
	for (const auto &target : targets) {
		if (target.kind == TargetKind::Channel) {
			++channels;
		} else {
			++groups;
		}
	}
	_groupTab->setLabel(u"群 ("_q + QString::number(groups) + ')');
	_channelTab->setLabel(u"频道 ("_q + QString::number(channels) + ')');
	_groupTab->setKind(_channelMode ? PillKind::TabOff : PillKind::TabOn);
	_channelTab->setKind(_channelMode ? PillKind::TabOnGreen : PillKind::TabOff);
	_pushToggle->setChecked(controller->config().push.enabled);
	_channel->setLabel(controller->config().push.title.empty()
		? u"频道：未选择 v"_q
		: (u"频道："_q + QString::fromStdString(controller->config().push.title) + u" v"_q));
	_freq->setLabel(
		u"每 "_q + QString::number(controller->config().push.intervalMinutes) + u" 分钟 v"_q);

	auto same = int(_rows.size()) == int(targets.size());
	if (same) {
		for (auto i = 0; i != int(targets.size()); ++i) {
			if (static_cast<TargetRow*>(_rows[i])->peerId() != targets[i].peerId) {
				same = false;
				break;
			}
		}
	}
	if (!same) {
		for (const auto row : _rows) {
			row->hide();
			row->setParent(nullptr);
			row->deleteLater();
		}
		_rows.clear();
		for (const auto &target : targets) {
			const auto row = new TargetRow(_list, target.peerId);
			_listLayout->addWidget(row);
			_rows.push_back(row);
			connect(row->nameButton(), &QAbstractButton::clicked, this, [=] {
				controller->selectPeer(target.peerId);
			});
			connect(row->collectButton(), &QAbstractButton::clicked, this, [=] {
				showCollectMenu(
					target.peerId,
					row->collectButton()->mapToGlobal(QPoint(0, row->collectButton()->height())));
			});
			connect(row->toggle(), &QAbstractButton::toggled, this, [=](bool on) {
				controller->setCollectEnabled(target.peerId, on);
			});
			connect(row->detailButton(), &QAbstractButton::clicked, this, [=] {
				OpenDetail(target.peerId);
			});
		}
	}
	for (auto i = 0; i != int(targets.size()) && i != int(_rows.size()); ++i) {
		const auto row = static_cast<TargetRow*>(_rows[i]);
		row->toggle()->blockSignals(true);
		row->apply(
			targets[i],
			targets[i].peerId == controller->config().selectedPeerId,
			DetailOpen() && DetailPeer() == targets[i].peerId,
			PeerObserved(
				controller,
				targets[i].peerId,
				targets[i].kind == TargetKind::Channel));
		row->toggle()->blockSignals(false);
	}
	applyFilter();
	syncBlacklist();
}

void Panel::applyFilter() {
	const auto live = controller();
	if (!live) {
		return;
	}
	const auto query = _search->field()->text().trimmed();
	for (const auto row : _rows) {
		const auto item = static_cast<TargetRow*>(row);
		const auto target = FindTarget(
			Controller::Get(&live->session()).config(),
			item->peerId());
		const auto channel = target && target->kind == TargetKind::Channel;
		const auto visible = (channel == _channelMode)
			&& (query.isEmpty() || item->title().contains(query, Qt::CaseInsensitive));
		row->setVisible(visible);
	}
}

void Panel::syncBlacklist() {
	const auto live = controller();
	if (!live) {
		return;
	}
	const auto children = _blackList->findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly);
	for (const auto child : children) {
		child->hide();
		child->setParent(nullptr);
		child->deleteLater();
	}
	auto &controller = Controller::Get(&live->session());
	const auto query = _blackSearch->text().trimmed();
	auto shown = 0;
	for (const auto &row : controller.blacklist()) {
		const auto name = QString::fromStdString(row.displayName);
		const auto id = QString::number(row.userId);
		if (!query.isEmpty()
			&& !name.contains(query, Qt::CaseInsensitive)
			&& !id.contains(query)) {
			continue;
		}
		++shown;
		const auto line = new QWidget(_blackList);
		MakeObserverTransparent(line);
		const auto layout = new QHBoxLayout(line);
		layout->addWidget(new LightLabel(
			line,
			name + u"  "_q + id + u"  "_q + QString::fromStdString(row.source),
			QColor(0x0F, 0x17, 0x2A)));
		const auto remove = new LightPillButton(line, u"移出"_q, PillKind::Ghost);
		layout->addWidget(remove);
		_blackLayout->addWidget(line);
		connect(remove, &QAbstractButton::clicked, this, [=, &controller] {
			controller.removeBlacklist(row.userId);
		});
	}
	_blackCount->setText(u"黑名单 ("_q + QString::number(controller.blacklist().size()) + ')');
}

void Panel::showCollectMenu(std::int64_t peerId, QPoint globalPos) {
	const auto live = controller();
	if (!live) {
		return;
	}
	const auto controller = &Controller::Get(&live->session());
	const auto target = FindTarget(controller->config(), peerId);
	if (!target) {
		return;
	}
	const auto flags = target->collect;
	const auto dialog = new LightDialog(this);
	dialog->setWindowTitle(u"采集项"_q);
	const auto box = new QVBoxLayout(dialog);
	box->addWidget(new LightLabel(dialog, u"默认必采：发言人 / ID / 时间"_q, QColor(0x0F, 0x17, 0x2A), true));
	const auto add = [&](const QString &text, bool checked) {
		const auto item = new LightToggleSwitch(dialog);
		item->setChecked(checked);
		const auto row = new QHBoxLayout();
		row->addWidget(new LightLabel(dialog, text, QColor(0x0F, 0x17, 0x2A)));
		row->addStretch();
		row->addWidget(item);
		box->addLayout(row);
		return item;
	};
	const auto text = add(u"文字"_q, flags.text);
	const auto photo = add(u"图片"_q, flags.photo);
	const auto voice = add(u"语音"_q, flags.voice);
	const auto video = add(u"视频"_q, flags.video);
	const auto file = add(u"文件 / 链接"_q, flags.fileLink);
	const auto typeOnly = add(u"仅记类型不存原文件"_q, flags.typeOnly);
	const auto ok = new LightPillButton(dialog, u"确定"_q, PillKind::Primary);
	box->addWidget(ok);
	connect(ok, &QAbstractButton::clicked, dialog, [=] {
		auto next = CollectFlags();
		next.text = text->isChecked();
		next.photo = photo->isChecked();
		next.voice = voice->isChecked();
		next.video = video->isChecked();
		next.fileLink = file->isChecked();
		next.typeOnly = typeOnly->isChecked();
		controller->setCollectFlags(peerId, next);
		dialog->accept();
	});
	dialog->move(globalPos);
	dialog->exec();
	dialog->deleteLater();
}

void Panel::showBotDialog() {
	const auto live = controller();
	if (!live) {
		return;
	}
	const auto controller = &Controller::Get(&live->session());
	const auto dialog = new LightDialog(this);
	dialog->setWindowTitle(u"绑定机器人"_q);
	const auto box = new QVBoxLayout(dialog);
	const auto token = MakeLightField(dialog, u"Bot Token"_q);
	token->setText(QString::fromStdString(controller->config().push.botToken));
	token->setEchoMode(QLineEdit::Password);
	box->addWidget(token);
	const auto test = new LightPillButton(dialog, u"保存并测试"_q, PillKind::Primary);
	box->addWidget(test);
	connect(test, &QAbstractButton::clicked, dialog, [=] {
		controller->setBotToken(token->text());
		controller->testBotPush(crl::guard(this, [=](QString result) {
			if (const auto current = this->controller()) {
				current->showToast(result);
			}
		}));
	});
	dialog->exec();
	dialog->deleteLater();
}

void Panel::showChannelPicker() {
	const auto live = controller();
	if (!live) {
		return;
	}
	const auto controller = &Controller::Get(&live->session());
	const auto dialog = new LightDialog(this);
	dialog->setWindowTitle(u"选择目标频道"_q);
	const auto box = new QVBoxLayout(dialog);
	for (const auto &target : controller->visibleTargets()) {
		if (target.kind != TargetKind::Channel) {
			continue;
		}
		const auto pick = new LightPillButton(
			dialog,
			QString::fromStdString(target.title),
			PillKind::Row);
		box->addWidget(pick);
		connect(pick, &QAbstractButton::clicked, dialog, [=] {
			const auto peer = live->session().data().peerLoaded(
				PeerId(PeerIdHelper(std::uint64_t(target.peerId))));
			if (peer) {
				controller->setPushPeer(peer);
			}
			dialog->accept();
		});
	}
	const auto custom = MakeLightField(dialog, u"频道 ID / @username"_q);
	box->addWidget(custom);
	const auto ok = new LightPillButton(dialog, u"使用这个频道"_q, PillKind::Primary);
	box->addWidget(ok);
	connect(ok, &QAbstractButton::clicked, dialog, [=] {
		if (!custom->text().trimmed().isEmpty()) {
			controller->setPushTarget(custom->text());
		}
		dialog->accept();
	});
	dialog->exec();
	dialog->deleteLater();
}

} // namespace Ayu::Observer
