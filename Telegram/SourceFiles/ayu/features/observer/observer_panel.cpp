// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/observer/observer_panel.h"

#include "ayu/features/observer/observer_controller.h"
#include "ayu/features/observer/observer_env.h"
#include "ayu/features/observer/observer_light.h"
#include "ayu/features/observer/observer_logic.h"
#include "ayu/features/observer/observer_store.h"
#include "ayu/features/observer/observer_window.h"
#include "core/file_utilities.h"
#include "data/data_msg_id.h"
#include "data/data_peer.h"
#include "data/data_peer_id.h"
#include "data/data_session.h"
#include "main/main_session.h"
#include "styles/style_observer.h"
#include "ui/painter.h"
#include "window/window_session_controller.h"

#include <array>
#include <set>

#include <QtCore/QDate>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainterPath>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QFrame>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QVBoxLayout>

namespace Ayu::Observer {
namespace {

const auto kInk = QColor(0x0F, 0x17, 0x2A);
const auto kMuted = QColor(0x64, 0x74, 0x8B);
const auto kSecondary = QColor(0x47, 0x55, 0x69);
const auto kPanel = QColor(0xF4, 0xF6, 0xFA);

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
	return parts.isEmpty() ? u"仅默认项 v"_q : (parts.join(u"·"_q) + u" v"_q);
}

[[nodiscard]] QString DateLabel(const std::string &date) {
	const auto parsed = QDate::fromString(
		QString::fromStdString(date),
		u"yyyy-MM-dd"_q);
	return parsed.isValid()
		? (parsed.toString(u"MM.dd"_q) + u"日 v"_q)
		: u"日期 v"_q;
}

class HeaderBar final : public Ui::RpWidget {
public:
	explicit HeaderBar(QWidget *parent) : RpWidget(parent) {
		PaintLightSurface(this, QColor(0xFF, 0xFF, 0xFF));
		setFixedHeight(st::observerHeaderHeight);
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		Painter p(this);
		p.fillRect(rect(), QColor(0xFF, 0xFF, 0xFF));
		p.fillRect(0, height() - 1, width(), 1, QColor(0xE2, 0xE8, 0xF0));
	}
};

class StatusBar final : public Ui::RpWidget {
public:
	StatusBar(QWidget *parent, const QString &left, const QString &right)
	: RpWidget(parent)
	, _left(left)
	, _right(right) {
		setFixedHeight(st::observerStatusHeight);
		setAutoFillBackground(false);
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		Painter p(this);
		PainterHighQualityEnabler hq(p);
		auto path = QPainterPath();
		path.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
		p.fillPath(path, QColor(0xEC, 0xFD, 0xF5));
		p.setPen(QPen(QColor(0xA7, 0xF3, 0xD0), 1.));
		p.drawPath(path);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(0x10, 0xB9, 0x81));
		p.drawEllipse(QRect(10, (height() - 8) / 2, 8, 8));
		p.setPen(QColor(0x06, 0x5F, 0x46));
		p.drawText(rect().adjusted(24, 0, -10, 0), Qt::AlignVCenter | Qt::AlignLeft, _left);
		p.drawText(rect().adjusted(10, 0, -10, 0), Qt::AlignVCenter | Qt::AlignRight, _right);
	}

private:
	QString _left;
	QString _right;
};

class KpiTile final : public Ui::RpWidget {
public:
	KpiTile(
		QWidget *parent,
		const QString &name,
		const QString &value,
		QColor fill,
		QColor border,
		QColor text)
	: RpWidget(parent)
	, _name(name)
	, _value(value)
	, _fill(fill)
	, _border(border)
	, _text(text) {
		setMinimumHeight(st::observerRowHeight + st::observerPadding);
		setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		Painter p(this);
		PainterHighQualityEnabler hq(p);
		auto path = QPainterPath();
		path.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
		p.fillPath(path, _fill);
		p.setPen(QPen(_border, 1.));
		p.drawPath(path);
		p.setPen(kMuted);
		p.drawText(rect().adjusted(8, 6, -8, 0), Qt::AlignTop | Qt::AlignLeft, _name);
		auto font = p.font();
		font.setBold(true);
		p.setFont(font);
		p.setPen(_text);
		p.drawText(rect().adjusted(8, 0, -8, -6), Qt::AlignBottom | Qt::AlignLeft, _value);
	}

private:
	QString _name;
	QString _value;
	QColor _fill;
	QColor _border;
	QColor _text;
};

class PreviewRow final : public Ui::RpWidget {
public:
	PreviewRow(
		QWidget *parent,
		const QString &speaker,
		const QString &id,
		const QString &time,
		const QString &content,
		int tone)
	: RpWidget(parent)
	, _speaker(speaker)
	, _id(id)
	, _time(time)
	, _content(content)
	, _tone(tone) {
		setFixedHeight(st::observerRowHeight);
		setCursor(Qt::PointingHandCursor);
	}

	void setClicked(Fn<void()> callback) {
		_clicked = std::move(callback);
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		Painter p(this);
		const auto fill = (_tone >= 3)
			? QColor(0xFE, 0xE2, 0xE2)
			: (_tone == 2)
			? QColor(0xFE, 0xF9, 0xC3)
			: QColor(0xFF, 0xFF, 0xFF);
		const auto text = (_tone >= 3)
			? QColor(0xB9, 0x1C, 0x1C)
			: (_tone == 2)
			? QColor(0xA1, 0x62, 0x07)
			: kInk;
		p.fillRect(rect(), fill);
		p.setPen(text);
		const auto speakerWidth = width() / 5;
		const auto idWidth = width() / 5;
		const auto timeWidth = width() / 6;
		p.drawText(QRect(8, 0, speakerWidth, height()), Qt::AlignVCenter | Qt::AlignLeft, _speaker);
		p.drawText(QRect(8 + speakerWidth, 0, idWidth, height()), Qt::AlignVCenter | Qt::AlignLeft, _id);
		p.drawText(QRect(8 + speakerWidth + idWidth, 0, timeWidth, height()), Qt::AlignVCenter | Qt::AlignLeft, _time);
		p.drawText(
			QRect(8 + speakerWidth + idWidth + timeWidth, 0, width() - speakerWidth - idWidth - timeWidth - 12, height()),
			Qt::AlignVCenter | Qt::AlignLeft,
			_content);
	}

	void mousePressEvent(QMouseEvent *e) override {
		if (_clicked) {
			_clicked();
		}
	}

private:
	QString _speaker;
	QString _id;
	QString _time;
	QString _content;
	int _tone = 0;
	Fn<void()> _clicked;
};

class PreviewHeader final : public Ui::RpWidget {
public:
	explicit PreviewHeader(QWidget *parent) : RpWidget(parent) {
		setFixedHeight(st::observerTabHeight);
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		Painter p(this);
		p.fillRect(rect(), QColor(0xF8, 0xFA, 0xFC));
		p.setPen(kMuted);
		const auto speakerWidth = width() / 5;
		const auto idWidth = width() / 5;
		const auto timeWidth = width() / 6;
		p.drawText(QRect(8, 0, speakerWidth, height()), Qt::AlignVCenter | Qt::AlignLeft, u"发言人"_q);
		p.drawText(QRect(8 + speakerWidth, 0, idWidth, height()), Qt::AlignVCenter | Qt::AlignLeft, u"ID"_q);
		p.drawText(QRect(8 + speakerWidth + idWidth, 0, timeWidth, height()), Qt::AlignVCenter | Qt::AlignLeft, u"时间"_q);
		p.drawText(
			QRect(8 + speakerWidth + idWidth + timeWidth, 0, width() - speakerWidth - idWidth - timeWidth - 12, height()),
			Qt::AlignVCenter | Qt::AlignLeft,
			u"内容"_q);
	}
};

} // namespace

Panel::Panel(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: RpWidget(parent)
, _controller(controller) {
	PaintLightSurface(this, kPanel);
	Controller::Get(&_controller->session()).changes(
	) | rpl::on_next([=] {
		rebuildSoon();
	}, lifetime());
	rebuild();
}

Panel::~Panel() = default;

void Panel::paintEvent(QPaintEvent *e) {
	Painter p(this);
	p.fillRect(rect(), kPanel);
}

void Panel::refresh() {
	Controller::Get(&_controller->session()).syncTargets();
	rebuild();
}

void Panel::rebuildSoon() {
	QMetaObject::invokeMethod(this, [=] {
		rebuild();
	}, Qt::QueuedConnection);
}

void Panel::clearChildren() {
	const auto children = findChildren<QWidget*>(
		QString(),
		Qt::FindDirectChildrenOnly);
	for (const auto child : children) {
		delete child;
	}
	delete layout();
}

void Panel::rebuild() {
	clearChildren();
	const auto controller = &Controller::Get(&_controller->session());
	const auto root = new QVBoxLayout(this);
	root->setContentsMargins(0, 0, 0, 0);
	root->setSpacing(0);

	const auto header = new HeaderBar(this);
	const auto headerLayout = new QHBoxLayout(header);
	headerLayout->setContentsMargins(
		st::observerPadding,
		0,
		st::observerPadding,
		0);
	headerLayout->addWidget(new LightLabel(header, u"观察工具"_q, kInk, true));
	const auto collectTab = new LightPillButton(
		header,
		u"采集管理"_q,
		_page == 0 ? PillKind::TabOn : PillKind::TabOff);
	const auto envTab = new LightPillButton(
		header,
		u"环境隔离"_q,
		_page == 1 ? PillKind::TabOn : PillKind::TabOff);
	headerLayout->addWidget(collectTab);
	headerLayout->addWidget(envTab);
	headerLayout->addStretch();
	const auto close = new LightPillButton(header, u"收起 ×"_q, PillKind::Ghost);
	headerLayout->addWidget(close);
	root->addWidget(header);
	connect(collectTab, &QAbstractButton::clicked, this, [=] {
		_page = 0;
		rebuildSoon();
	});
	connect(envTab, &QAbstractButton::clicked, this, [=] {
		_page = 1;
		rebuildSoon();
	});
	connect(close, &QAbstractButton::clicked, this, [=] {
		SetPanelOpen(_controller, false);
	});

	const auto scroll = new QScrollArea(this);
	scroll->setWidgetResizable(true);
	scroll->setFrameShape(QFrame::NoFrame);
	PaintLightSurface(scroll, kPanel);
	PaintLightSurface(scroll->viewport(), kPanel);
	const auto body = new Ui::RpWidget(scroll);
	PaintLightSurface(body, kPanel);
	body->paintRequest() | rpl::on_next([=] {
		Painter p(body);
		p.fillRect(body->rect(), kPanel);
	}, body->lifetime());
	const auto column = new QVBoxLayout(body);
	column->setContentsMargins(
		st::observerPadding,
		st::observerPadding,
		st::observerPadding,
		st::observerPadding);
	column->setSpacing(st::observerPadding);
	scroll->setWidget(body);
	root->addWidget(scroll, 1);

	if (_page == 1) {
		const auto proxy = CurrentProxy();
		const auto status = CurrentStatus();
		const auto card = new LightCard(body);
		const auto box = new QVBoxLayout(card);
		box->setContentsMargins(12, 10, 12, 10);
		const auto head = new QHBoxLayout();
		head->addWidget(new LightLabel(card, u"① 独立代理强绑 & 禁直连防漏"_q, kInk, true));
		head->addStretch();
		head->addWidget(new LightLabel(
			card,
			(proxy.host.empty() || proxy.port <= 0)
				? u"未启用（本机直连）"_q
				: (status.latencyMs >= 0
					? (u"已连接 · "_q + QString::number(status.latencyMs) + u"ms"_q)
					: u"未核验"_q),
			kMuted));
		box->addLayout(head);
		const auto tabs = new QHBoxLayout();
		const auto names = std::array{ u"SOCKS5"_q, u"HTTP"_q, u"MTProto"_q };
		for (auto i = 0; i != 3; ++i) {
			const auto tab = new LightPillButton(
				card,
				names[i],
				_proxyTab == i ? PillKind::Green : PillKind::Ghost);
			tabs->addWidget(tab);
			connect(tab, &QAbstractButton::clicked, this, [=] {
				_proxyTab = i;
				rebuildSoon();
			});
		}
		box->addLayout(tabs);
		const auto host = MakeLightField(card, u"代理服务器 IP / 域名"_q);
		host->setText(QString::fromStdString(proxy.host));
		const auto port = MakeLightField(card, u"端口"_q);
		if (proxy.port) {
			port->setText(QString::number(proxy.port));
		}
		const auto user = MakeLightField(card, u"代理账号（可选）"_q);
		user->setText(QString::fromStdString(proxy.user));
		const auto password = MakeLightField(card, u"代理密码（可选）"_q);
		password->setText(QString::fromStdString(proxy.password));
		password->setEchoMode(QLineEdit::Password);
		const auto row1 = new QHBoxLayout();
		row1->addWidget(host, 3);
		row1->addWidget(port, 1);
		box->addLayout(row1);
		const auto row2 = new QHBoxLayout();
		row2->addWidget(user);
		row2->addWidget(password);
		box->addLayout(row2);
		const auto killRow = new QHBoxLayout();
		killRow->addWidget(new LightLabel(
			card,
			u"代理断开时强制断网（严禁回退本机直连）"_q,
			kInk));
		killRow->addStretch();
		const auto kill = new LightToggleSwitch(card, true);
		kill->setChecked(proxy.killSwitch);
		killRow->addWidget(kill);
		box->addLayout(killRow);
		box->addWidget(new LightLabel(
			card,
			u"同时屏蔽系统代理串流，确保本窗口只走上方专属出口"_q,
			kSecondary));
		const auto checkRow = new QHBoxLayout();
		checkRow->addWidget(new LightLabel(
			card,
			u"核验出口："_q
				+ (status.exitIp.empty()
					? u"尚未核验"_q
					: QString::fromStdString(status.exitIp + " · " + status.region)),
			kSecondary));
		checkRow->addStretch();
		const auto check = new LightPillButton(card, u"重新测速核验"_q, PillKind::Ghost);
		checkRow->addWidget(check);
		box->addLayout(checkRow);
		column->addWidget(card);
		const auto saveProxy = [=] {
			auto next = CurrentProxy();
			next.kind = (_proxyTab == 1)
				? ProxyKind::Http
				: (_proxyTab == 2)
				? ProxyKind::Mtproto
				: ProxyKind::Socks5;
			next.host = host->text().trimmed().toStdString();
			next.port = port->text().toInt();
			next.user = user->text().toStdString();
			next.password = password->text().toStdString();
			next.killSwitch = kill->isChecked();
			SaveProxy(next);
		};
		connect(kill, &QAbstractButton::toggled, this, [=](bool) { saveProxy(); });
		connect(check, &QAbstractButton::clicked, this, [=] {
			saveProxy();
			CheckProxy([=](EnvStatus) { rebuildSoon(); });
		});

		const auto identity = CurrentIdentity();
		const auto idCard = new LightCard(body);
		const auto idBox = new QVBoxLayout(idCard);
		idBox->setContentsMargins(12, 10, 12, 10);
		idBox->addWidget(new LightLabel(idCard, u"② 虚拟电脑身份伪装"_q, kInk, true));
		const auto device = MakeLightField(idCard, u"虚拟设备型号 (device_model)"_q);
		device->setText(QString::fromStdString(identity.deviceModel));
		const auto system = MakeLightField(idCard, u"虚拟系统版本 (system_version)"_q);
		system->setText(QString::fromStdString(identity.systemVersion));
		const auto lang = MakeLightField(idCard, u"客户端语言 (lang_code)"_q);
		lang->setText(QString::fromStdString(identity.langCode));
		const auto bind = MakeLightField(idCard, u"身份绑定策略"_q);
		bind->setText(u"永久固定到当前目录"_q);
		bind->setReadOnly(true);
		const auto idRow1 = new QHBoxLayout();
		idRow1->addWidget(device);
		idRow1->addWidget(system);
		idBox->addLayout(idRow1);
		const auto idRow2 = new QHBoxLayout();
		idRow2->addWidget(lang);
		idRow2->addWidget(bind);
		idBox->addLayout(idRow2);
		const auto idButtons = new QHBoxLayout();
		const auto random = new LightPillButton(idCard, u"随机生成一套虚拟电脑"_q, PillKind::Ghost);
		const auto saveId = new LightPillButton(idCard, u"保存虚拟身份"_q, PillKind::Primary);
		idButtons->addWidget(random);
		idButtons->addWidget(saveId);
		idBox->addLayout(idButtons);
		idBox->addWidget(new LightLabel(
			idCard,
			u"说明：新登录或重新登录时生效，并永久固定到当前目录。"_q,
			kMuted));
		column->addWidget(idCard);
		connect(random, &QAbstractButton::clicked, this, [=] {
			const auto next = RandomIdentity();
			device->setText(QString::fromStdString(next.deviceModel));
			system->setText(QString::fromStdString(next.systemVersion));
			lang->setText(u"zh-hans"_q);
		});
		connect(saveId, &QAbstractButton::clicked, this, [=] {
			auto next = CurrentIdentity();
			next.deviceModel = device->text().trimmed().toStdString();
			next.systemVersion = system->text().trimmed().toStdString();
			next.langCode = lang->text().trimmed().toStdString();
			SaveIdentity(next);
			_controller->showToast(u"虚拟身份已保存"_q);
		});

		const auto iso = new LightCard(body);
		const auto isoBox = new QVBoxLayout(iso);
		isoBox->setContentsMargins(12, 10, 12, 10);
		const auto isoHead = new QHBoxLayout();
		isoHead->addWidget(new LightLabel(iso, u"③ 当前多开目录隔离状态"_q, kInk, true));
		isoHead->addStretch();
		isoHead->addWidget(new LightLabel(iso, u"一文件夹 = 一台虚拟电脑"_q, QColor(0x04, 0x78, 0x57)));
		isoBox->addLayout(isoHead);
		isoBox->addWidget(new LightLabel(iso, InstancePathLabel(), kSecondary));
		isoBox->addWidget(new LightLabel(
			iso,
			u"✓ 独立 tdata 会话    ✓ 独立导出目录    ✓ 不共享缓存与配置"_q,
			QColor(0x04, 0x78, 0x57)));
		const auto isoButtons = new QHBoxLayout();
		const auto clone = new LightPillButton(
			iso,
			u"一键克隆新多开目录（自动生成 Account_02）"_q,
			PillKind::Green);
		const auto open = new LightPillButton(iso, u"打开目录"_q, PillKind::Ghost);
		isoButtons->addWidget(clone, 1);
		isoButtons->addWidget(open);
		isoBox->addLayout(isoButtons);
		column->addWidget(iso);
		connect(clone, &QAbstractButton::clicked, this, [=] {
			const auto path = CloneInstance();
			_controller->showToast(path.isEmpty()
				? u"克隆失败"_q
				: (u"已生成 "_q + path));
		});
		connect(open, &QAbstractButton::clicked, this, [=] {
			File::ShowInFolder(InstancePathLabel());
		});
		column->addStretch();
		return;
	}

	const auto status = CurrentStatus();
	column->addWidget(new StatusBar(
		body,
		u"出口 "_q
			+ (status.exitIp.empty()
				? u"未核验"_q
				: QString::fromStdString(status.exitIp))
			+ u" · "_q
			+ QString::fromStdString(status.deviceModel.empty()
				? "本机默认"
				: status.deviceModel),
		status.killSwitch ? u"禁直连已锁"_q : u"未锁定"_q));

	const auto targets = controller->visibleTargets();
	const auto targetCard = new LightCard(body);
	const auto targetBox = new QVBoxLayout(targetCard);
	targetBox->setContentsMargins(12, 10, 12, 10);
	const auto targetHead = new QHBoxLayout();
	targetHead->addWidget(new LightLabel(
		targetCard,
		u"① 采集目标  默认必采发言人/ID/时间"_q,
		kInk,
		true));
	targetHead->addStretch();
	targetHead->addWidget(new LightLabel(
		targetCard,
		u"已同步 "_q + QString::number(targets.size()) + u" 个目标"_q,
		QColor(0x1D, 0x4E, 0xD8)));
	targetBox->addLayout(targetHead);
	for (const auto &target : targets) {
		const auto row = new QHBoxLayout();
		const auto pick = new LightPillButton(
			targetCard,
			(target.kind == TargetKind::Channel ? u"频  "_q : u"群  "_q)
				+ QString::fromStdString(target.title),
			target.peerId == controller->config().selectedPeerId
				? PillKind::RowOn
				: PillKind::Row);
		pick->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
		const auto menu = new LightPillButton(
			targetCard,
			CollectLabel(target.collect),
			PillKind::Ghost);
		const auto toggle = new LightToggleSwitch(targetCard);
		toggle->setChecked(target.collect.enabled);
		row->addWidget(pick, 1);
		row->addWidget(menu);
		row->addWidget(toggle);
		targetBox->addLayout(row);
		connect(pick, &QAbstractButton::clicked, this, [=] {
			controller->selectPeer(target.peerId);
		});
		connect(menu, &QAbstractButton::clicked, this, [=] {
			showCollectMenu(
				target.peerId,
				menu->mapToGlobal(QPoint(0, menu->height())));
		});
		connect(toggle, &QAbstractButton::toggled, this, [=](bool on) {
			controller->setCollectEnabled(target.peerId, on);
		});
	}
	column->addWidget(targetCard);

	const auto selected = FindTarget(
		controller->config(),
		controller->config().selectedPeerId);
	const auto texts = controller->previewTexts();
	auto yellowPeople = std::set<std::int64_t>();
	auto redPeople = std::set<std::int64_t>();
	auto yellowCount = 0;
	auto redCount = 0;
	for (const auto &row : texts) {
		if (row.repeatIndex == controller->config().spam.yellowThreshold) {
			++yellowCount;
			yellowPeople.insert(row.userId);
		} else if (row.repeatIndex >= controller->config().spam.threshold) {
			++redCount;
			redPeople.insert(row.userId);
		}
	}
	const auto kpi = new LightCard(body);
	const auto kpiBox = new QVBoxLayout(kpi);
	kpiBox->setContentsMargins(12, 10, 12, 10);
	const auto kpiHead = new QHBoxLayout();
	kpiHead->addWidget(new LightLabel(
		kpi,
		u"② 今日数据总览  "_q
			+ (selected ? QString::fromStdString(selected->title) : QString())
			+ u" · "_q
			+ DateLabel(controller->config().selectedDate),
		kInk,
		true));
	kpiHead->addStretch();
	const auto rules = new LightPillButton(
		kpi,
		u"规则："_q
			+ QString::number(controller->config().spam.yellowThreshold)
			+ u"黄/"_q
			+ QString::number(controller->config().spam.threshold)
			+ u"红 v"_q,
		PillKind::Ghost);
	kpiHead->addWidget(rules);
	kpiBox->addLayout(kpiHead);
	const auto tiles = new QHBoxLayout();
	tiles->addWidget(new KpiTile(
		kpi,
		u"发言人数"_q,
		QString::number(controller->previewSpeakers().size()),
		QColor(0xEF, 0xF6, 0xFF),
		QColor(0xBF, 0xDB, 0xFE),
		QColor(0x1D, 0x4E, 0xD8)));
	tiles->addWidget(new KpiTile(
		kpi,
		u"消息总数"_q,
		QString::number(texts.size()),
		QColor(0xF8, 0xFA, 0xFC),
		QColor(0xE2, 0xE8, 0xF0),
		kInk));
	const auto yellowTile = new KpiTile(
		kpi,
		u"重复消息("_q
			+ QString::number(controller->config().spam.yellowThreshold)
			+ u"次)"_q,
		QString::number(yellowPeople.size())
			+ u"人/"_q
			+ QString::number(yellowCount)
			+ u"条"_q,
		QColor(0xFE, 0xF9, 0xC3),
		QColor(0xFD, 0xE0, 0x47),
		QColor(0xA1, 0x62, 0x07));
	const auto redTile = new KpiTile(
		kpi,
		u"高频消息(≥"_q
			+ QString::number(controller->config().spam.threshold)
			+ u")"_q,
		QString::number(redPeople.size())
			+ u"人/"_q
			+ QString::number(redCount)
			+ u"条"_q,
		QColor(0xFE, 0xE2, 0xE2),
		QColor(0xFC, 0xA5, 0xA5),
		QColor(0xB9, 0x1C, 0x1C));
	yellowTile->setCursor(Qt::PointingHandCursor);
	redTile->setCursor(Qt::PointingHandCursor);
	tiles->addWidget(yellowTile);
	tiles->addWidget(redTile);
	kpiBox->addLayout(tiles);
	column->addWidget(kpi);
	connect(rules, &QAbstractButton::clicked, this, [=] { showRulesMenu(); });

	const auto preview = new LightCard(body);
	const auto previewBox = new QVBoxLayout(preview);
	previewBox->setContentsMargins(12, 10, 12, 10);
	const auto previewHead = new QHBoxLayout();
	const auto live = new LightPillButton(
		preview,
		u"实时发言记录"_q,
		_previewTab == 0 ? PillKind::TabOn : PillKind::TabOff);
	const auto stats = new LightPillButton(
		preview,
		u"发言人统计"_q,
		_previewTab == 1 ? PillKind::TabOn : PillKind::TabOff);
	const auto spam = new LightPillButton(
		preview,
		u"重复/高频("_q + QString::number(controller->spamCountForSelected()) + ')',
		_previewTab == 2 ? PillKind::TabOn : PillKind::TabOff);
	previewHead->addWidget(live);
	previewHead->addWidget(stats);
	previewHead->addWidget(spam);
	previewHead->addStretch();
	const auto backfill = new LightPillButton(preview, u"补采今日"_q, PillKind::Ghost);
	const auto date = new LightPillButton(
		preview,
		DateLabel(controller->config().selectedDate),
		PillKind::Ghost);
	previewHead->addWidget(backfill);
	previewHead->addWidget(date);
	previewBox->addLayout(previewHead);
	connect(live, &QAbstractButton::clicked, this, [=] { _previewTab = 0; rebuildSoon(); });
	connect(stats, &QAbstractButton::clicked, this, [=] { _previewTab = 1; rebuildSoon(); });
	connect(spam, &QAbstractButton::clicked, this, [=] { _previewTab = 2; rebuildSoon(); });
	connect(backfill, &QAbstractButton::clicked, this, [=] { controller->backfillToday(); });
	connect(date, &QAbstractButton::clicked, this, [=] {
		auto parsed = QDate::fromString(
			QString::fromStdString(controller->config().selectedDate),
			u"yyyy-MM-dd"_q);
		if (!parsed.isValid()) {
			parsed = QDate::currentDate();
		}
		controller->setDate(parsed.addDays(-1).toString(u"yyyy-MM-dd"_q));
	});
	if (_previewTab == 1) {
		previewBox->addWidget(new LightLabel(preview, u"发言人    ID    条数    最近发言"_q, kMuted));
		for (const auto &row : controller->previewSpeakers()) {
			previewBox->addWidget(new LightLabel(
				preview,
				QString::fromStdString(row.displayName)
					+ u"    "_q
					+ QString::number(row.userId)
					+ u"    "_q
					+ QString::number(row.speakCount)
					+ u"    "_q
					+ BeijingTime(row.lastSpeak),
				kInk));
		}
	} else {
		previewBox->addWidget(new PreviewHeader(preview));
		for (const auto &row : texts) {
			if (_previewTab == 2 && !row.spam) {
				continue;
			}
			const auto tone = (row.repeatIndex >= controller->config().spam.threshold)
				? 3
				: (row.repeatIndex >= controller->config().spam.yellowThreshold ? 2 : 0);
			const auto line = new PreviewRow(
				preview,
				QString::fromStdString(row.displayName),
				QString::number(row.userId),
				QString::fromStdString(row.time),
				QString::fromStdString(row.text),
				tone);
			previewBox->addWidget(line);
			line->setClicked([=] {
				jumpTo(row.peerId, row.messageId);
			});
		}
	}
	column->addWidget(preview);

	const auto push = new LightCard(body);
	const auto pushBox = new QVBoxLayout(push);
	pushBox->setContentsMargins(12, 10, 12, 10);
	const auto pushHead = new QHBoxLayout();
	pushHead->addWidget(new LightLabel(push, u"④ 定时自动推送"_q, kInk, true));
	const auto pushToggle = new LightToggleSwitch(push);
	pushToggle->setChecked(controller->config().push.enabled);
	pushHead->addWidget(pushToggle);
	pushHead->addStretch();
	pushHead->addWidget(new LightLabel(
		push,
		controller->config().push.botToken.empty()
			? u"未绑定机器人"_q
			: u"机器人已绑 · 走窗口代理"_q,
		controller->config().push.botToken.empty()
			? kMuted
			: QColor(0x04, 0x78, 0x57)));
	pushHead->addWidget(new LightLabel(push, controller->pushStatusText(), QColor(0x1D, 0x4E, 0xD8)));
	pushBox->addLayout(pushHead);
	const auto pushRow = new QHBoxLayout();
	const auto bindBot = new LightPillButton(
		push,
		controller->config().push.botUsername.empty()
			? u"绑定机器人"_q
			: (u"绑定机器人 @"_q
				+ QString::fromStdString(controller->config().push.botUsername)),
		PillKind::Green);
	const auto channel = new LightPillButton(
		push,
		controller->config().push.title.empty()
			? u"频道：未选择 v"_q
			: (u"频道："_q
				+ QString::fromStdString(controller->config().push.title)
				+ u" v"_q),
		PillKind::Ghost);
	const auto freq = new LightPillButton(
		push,
		u"每 "_q
			+ QString::number(controller->config().push.intervalMinutes)
			+ u" 分钟 v"_q,
		PillKind::Ghost);
	pushRow->addWidget(bindBot);
	pushRow->addWidget(channel, 1);
	pushRow->addWidget(freq);
	pushBox->addLayout(pushRow);
	const auto actions = new QHBoxLayout();
	const auto once = new LightPillButton(push, u"立即推送一次"_q, PillKind::Green);
	const auto excel = new LightPillButton(push, u"导出 Excel (.xlsx)"_q, PillKind::Primary);
	const auto openDir = new LightPillButton(push, u"打开目录"_q, PillKind::Ghost);
	actions->addWidget(once);
	actions->addWidget(excel, 1);
	actions->addWidget(openDir);
	pushBox->addLayout(actions);
	column->addWidget(push);
	column->addStretch();
	connect(pushToggle, &QAbstractButton::toggled, this, [=](bool on) {
		controller->setPushEnabled(on);
	});
	connect(bindBot, &QAbstractButton::clicked, this, [=] { showBotDialog(); });
	connect(channel, &QAbstractButton::clicked, this, [=] { showChannelPicker(); });
	connect(freq, &QAbstractButton::clicked, this, [=] {
		const auto current = controller->config().push.intervalMinutes;
		controller->setPushInterval(current == 15 ? 30 : current == 30 ? 60 : 15);
	});
	connect(once, &QAbstractButton::clicked, this, [=] { controller->pushNow(); });
	connect(excel, &QAbstractButton::clicked, this, [=] {
		const auto path = controller->exportExcel();
		_controller->showToast(path.isEmpty()
			? u"导出失败"_q
			: (u"已导出 "_q + path));
	});
	connect(openDir, &QAbstractButton::clicked, this, [=] {
		controller->openExportDir();
	});
}

void Panel::showCollectMenu(std::int64_t peerId, QPoint globalPos) {
	const auto controller = &Controller::Get(&_controller->session());
	const auto target = FindTarget(controller->config(), peerId);
	if (!target) {
		return;
	}
	const auto flags = target->collect;
	const auto dialog = new LightDialog(this);
	dialog->setWindowTitle(u"采集项"_q);
	const auto box = new QVBoxLayout(dialog);
	box->addWidget(new LightLabel(dialog, u"默认必采：发言人 / ID / 时间"_q, kInk, true));
	const auto addCheck = [&](const QString &text, bool checked) {
		const auto item = new QCheckBox(text, dialog);
		item->setChecked(checked);
		auto palette = item->palette();
		palette.setColor(QPalette::WindowText, kInk);
		palette.setColor(QPalette::Window, QColor(0xFF, 0xFF, 0xFF));
		item->setPalette(palette);
		item->setAutoFillBackground(false);
		box->addWidget(item);
		return item;
	};
	const auto text = addCheck(u"文字"_q, flags.text);
	const auto photo = addCheck(u"图片"_q, flags.photo);
	const auto voice = addCheck(u"语音"_q, flags.voice);
	const auto video = addCheck(u"视频"_q, flags.video);
	const auto file = addCheck(u"文件 / 链接"_q, flags.fileLink);
	const auto typeOnly = addCheck(u"仅记类型不存原文件"_q, flags.typeOnly);
	const auto buttons = new QHBoxLayout();
	const auto all = new LightPillButton(dialog, u"全选"_q, PillKind::Ghost);
	const auto ok = new LightPillButton(dialog, u"确定"_q, PillKind::Primary);
	buttons->addWidget(all);
	buttons->addWidget(ok);
	box->addLayout(buttons);
	connect(all, &QAbstractButton::clicked, dialog, [=] {
		text->setChecked(true);
		photo->setChecked(true);
		voice->setChecked(true);
		video->setChecked(true);
		file->setChecked(true);
	});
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

void Panel::showRulesMenu() {
	const auto controller = &Controller::Get(&_controller->session());
	const auto dialog = new LightDialog(this);
	dialog->setWindowTitle(u"重复规则"_q);
	const auto box = new QVBoxLayout(dialog);
	const auto yellow = MakeLightField(dialog, u"黄色重复阈值"_q);
	yellow->setText(QString::number(controller->config().spam.yellowThreshold));
	const auto red = MakeLightField(dialog, u"红色高频阈值"_q);
	red->setText(QString::number(controller->config().spam.threshold));
	const auto excludeRow = new QHBoxLayout();
	excludeRow->addWidget(new LightLabel(dialog, u"不计入发言条数"_q, kInk));
	excludeRow->addStretch();
	const auto exclude = new LightToggleSwitch(dialog);
	exclude->setChecked(controller->config().spam.excludeFromCounts);
	excludeRow->addWidget(exclude);
	box->addWidget(new LightLabel(dialog, u"黄色重复阈值"_q, kSecondary));
	box->addWidget(yellow);
	box->addWidget(new LightLabel(dialog, u"红色高频阈值"_q, kSecondary));
	box->addWidget(red);
	box->addLayout(excludeRow);
	const auto ok = new LightPillButton(dialog, u"确定"_q, PillKind::Primary);
	box->addWidget(ok);
	connect(ok, &QAbstractButton::clicked, dialog, [=] {
		controller->setYellowThreshold(yellow->text().toInt());
		controller->setSpamThreshold(red->text().toInt());
		controller->setExcludeSpam(exclude->isChecked());
		dialog->accept();
	});
	dialog->exec();
	dialog->deleteLater();
}

void Panel::showBotDialog() {
	const auto controller = &Controller::Get(&_controller->session());
	const auto dialog = new LightDialog(this);
	dialog->setWindowTitle(u"绑定机器人"_q);
	const auto box = new QVBoxLayout(dialog);
	box->addWidget(new LightLabel(dialog, u"Bot Token"_q, kInk, true));
	const auto token = MakeLightField(dialog, u"Bot Token"_q);
	token->setText(QString::fromStdString(controller->config().push.botToken));
	token->setEchoMode(QLineEdit::Password);
	box->addWidget(token);
	box->addWidget(new LightLabel(
		dialog,
		controller->config().push.title.empty()
			? u"测试会发到卡片④当前选择的目标频道"_q
			: (u"测试目标："_q + QString::fromStdString(controller->config().push.title)),
		kSecondary));
	const auto test = new LightPillButton(dialog, u"保存并测试"_q, PillKind::Primary);
	box->addWidget(test);
	connect(test, &QAbstractButton::clicked, dialog, [=] {
		controller->setBotToken(token->text());
		controller->testBotPush([=](QString result) {
			_controller->showToast(result);
		});
	});
	dialog->exec();
	dialog->deleteLater();
}

void Panel::showChannelPicker() {
	const auto controller = &Controller::Get(&_controller->session());
	const auto dialog = new LightDialog(this);
	dialog->setWindowTitle(u"选择目标频道"_q);
	const auto box = new QVBoxLayout(dialog);
	box->addWidget(new LightLabel(dialog, u"从已加入的频道中选择"_q, kInk, true));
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
			const auto peer = _controller->session().data().peerLoaded(
				PeerId(PeerIdHelper(std::uint64_t(target.peerId))));
			if (peer) {
				controller->setPushPeer(peer);
			}
			dialog->accept();
		});
	}
	box->addWidget(new LightLabel(dialog, u"或直接输入频道 ID / @username"_q, kSecondary));
	const auto custom = MakeLightField(dialog, u"频道 ID / @username"_q);
	custom->setText(QString::fromStdString(controller->config().push.botTarget));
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

void Panel::jumpTo(std::int64_t peerId, int messageId) {
	const auto peer = _controller->session().data().peerLoaded(
		PeerId(PeerIdHelper(std::uint64_t(peerId))));
	if (!peer) {
		return;
	}
	_controller->showPeerHistory(
		peer,
		Window::SectionShow::Way::ClearStack,
		MsgId(messageId));
}

} // namespace Ayu::Observer
