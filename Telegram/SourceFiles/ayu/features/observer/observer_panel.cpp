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
#include "core/file_utilities.h"
#include "data/data_peer.h"
#include "data/data_peer_id.h"
#include "data/data_msg_id.h"
#include "data/data_session.h"
#include "main/main_session.h"
#include "window/window_session_controller.h"

#include <set>

#include <QtCore/QDate>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QDialog>
#include <QtWidgets/QFrame>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QVBoxLayout>

namespace Ayu::Observer {
namespace {

[[nodiscard]] QString PanelStyle() {
	return uR"(
QWidget#observerPanel { background: #F4F6FA; color: #0F172A; }
QFrame#card { background: #FFFFFF; border: 1px solid #E2E8F0; border-radius: 10px; }
QFrame#status { background: #ECFDF5; border: 1px solid #86EFAC; border-radius: 10px; }
QLabel#title { color: #0F172A; font-weight: 600; }
QLabel#muted { color: #64748B; }
QLabel#secondary { color: #475569; }
QLineEdit { background: #F8FAFC; border: 1px solid #CBD5E1; border-radius: 7px; color: #0F172A; padding: 6px 10px; }
QLineEdit::placeholder { color: #94A3B8; }
QPushButton { background: #F1F5F9; color: #334155; border: 1px solid #E2E8F0; border-radius: 8px; padding: 6px 10px; }
QPushButton#primary { background: #2563EB; color: #FFFFFF; border: none; }
QPushButton#green { background: #16A34A; color: #FFFFFF; border: none; }
QPushButton#tabOn { background: #2563EB; color: #FFFFFF; border: none; border-radius: 14px; }
QPushButton#tabOff { background: #F1F5F9; color: #475569; border: none; border-radius: 14px; }
QPushButton#row { background: #FFFFFF; border: 1px solid #E2E8F0; border-radius: 8px; text-align: left; padding: 8px; }
QPushButton#rowOn { background: #EFF6FF; border: 1px solid #3B82F6; border-radius: 8px; text-align: left; padding: 8px; }
QCheckBox { color: #0F172A; }
)"_q;
}

[[nodiscard]] QPushButton *MakeButton(
		QWidget *parent,
		const QString &text,
		const QString &role = QString()) {
	const auto button = new QPushButton(text, parent);
	if (!role.isEmpty()) {
		button->setObjectName(role);
	}
	button->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed);
	return button;
}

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

} // namespace

Panel::Panel(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: RpWidget(parent)
, _controller(controller) {
	setObjectName(u"observerPanel"_q);
	setStyleSheet(PanelStyle());
	Controller::Get(&_controller->session()).changes(
	) | rpl::on_next([=] {
		rebuildSoon();
	}, lifetime());
	rebuild();
}

Panel::~Panel() = default;

void Panel::refresh() {
	Controller::Get(&_controller->session()).syncTargets();
	rebuild();
}

void Panel::rebuildSoon() {
	QMetaObject::invokeMethod(this, [=] {
		rebuild();
	}, Qt::QueuedConnection);
}

void Panel::rebuild() {
	if (const auto old = layout()) {
		QLayoutItem *item = nullptr;
		while ((item = old->takeAt(0)) != nullptr) {
			delete item->widget();
			delete item;
		}
		delete old;
	}
	const auto controller = &Controller::Get(&_controller->session());
	const auto root = new QVBoxLayout(this);
	root->setContentsMargins(10, 8, 10, 10);
	root->setSpacing(8);

	const auto header = new QHBoxLayout();
	const auto title = new QLabel(u"观察工具"_q, this);
	title->setObjectName(u"title"_q);
	header->addWidget(title);
	const auto collectTab = MakeButton(
		this,
		u"采集管理"_q,
		_page == 0 ? u"tabOn"_q : u"tabOff"_q);
	const auto envTab = MakeButton(
		this,
		u"环境隔离"_q,
		_page == 1 ? u"tabOn"_q : u"tabOff"_q);
	header->addWidget(collectTab);
	header->addWidget(envTab);
	header->addStretch();
	const auto close = MakeButton(this, u"收起 ×"_q);
	header->addWidget(close);
	root->addLayout(header);
	connect(collectTab, &QPushButton::clicked, this, [=] {
		_page = 0;
		rebuildSoon();
	});
	connect(envTab, &QPushButton::clicked, this, [=] {
		_page = 1;
		rebuildSoon();
	});
	connect(close, &QPushButton::clicked, this, [=] {
		SetPanelOpen(_controller, false);
	});

	const auto scroll = new QScrollArea(this);
	scroll->setWidgetResizable(true);
	scroll->setFrameShape(QFrame::NoFrame);
	scroll->setStyleSheet(u"QScrollArea { background: transparent; }"_q);
	const auto body = new QWidget(scroll);
	body->setStyleSheet(u"background: transparent;"_q);
	const auto column = new QVBoxLayout(body);
	column->setContentsMargins(0, 0, 0, 0);
	column->setSpacing(8);
	scroll->setWidget(body);
	root->addWidget(scroll, 1);

	if (_page == 1) {
		const auto proxy = CurrentProxy();
		const auto status = CurrentStatus();
		const auto card = new QFrame(body);
		card->setObjectName(u"card"_q);
		const auto box = new QVBoxLayout(card);
		const auto head = new QHBoxLayout();
		head->addWidget(new QLabel(u"① 独立代理强绑 & 禁直连防漏"_q, card));
		head->addStretch();
		const auto pill = new QLabel(
			(proxy.host.empty() || proxy.port <= 0)
				? u"未启用（本机直连）"_q
				: (status.latencyMs >= 0
					? (u"已连接 · "_q + QString::number(status.latencyMs) + u"ms"_q)
					: u"未核验"_q),
			card);
		pill->setObjectName(u"muted"_q);
		head->addWidget(pill);
		box->addLayout(head);
		const auto tabs = new QHBoxLayout();
		const auto names = std::array{ u"SOCKS5"_q, u"HTTP"_q, u"MTProto"_q };
		for (auto i = 0; i != 3; ++i) {
			const auto tab = MakeButton(
				card,
				names[i],
				_proxyTab == i ? u"green"_q : QString());
			tabs->addWidget(tab);
			connect(tab, &QPushButton::clicked, this, [=] {
				_proxyTab = i;
				rebuildSoon();
			});
		}
		box->addLayout(tabs);
		const auto host = new QLineEdit(QString::fromStdString(proxy.host), card);
		host->setPlaceholderText(u"代理服务器 IP / 域名"_q);
		const auto port = new QLineEdit(
			proxy.port ? QString::number(proxy.port) : QString(),
			card);
		port->setPlaceholderText(u"端口"_q);
		const auto user = new QLineEdit(QString::fromStdString(proxy.user), card);
		user->setPlaceholderText(u"代理账号（可选）"_q);
		const auto password = new QLineEdit(
			QString::fromStdString(proxy.password),
			card);
		password->setPlaceholderText(u"代理密码（可选）"_q);
		password->setEchoMode(QLineEdit::Password);
		const auto row1 = new QHBoxLayout();
		row1->addWidget(host, 3);
		row1->addWidget(port, 1);
		box->addLayout(row1);
		const auto row2 = new QHBoxLayout();
		row2->addWidget(user);
		row2->addWidget(password);
		box->addLayout(row2);
		const auto kill = new QCheckBox(
			u"代理断开时强制断网（严禁回退本机直连）"_q,
			card);
		kill->setChecked(proxy.killSwitch);
		box->addWidget(kill);
		box->addWidget(new QLabel(
			u"同时屏蔽系统代理串流，确保本窗口只走上方专属出口"_q,
			card));
		const auto checkRow = new QHBoxLayout();
		checkRow->addWidget(new QLabel(
			u"核验出口："_q
				+ (status.exitIp.empty()
					? u"尚未核验"_q
					: QString::fromStdString(status.exitIp + " · " + status.region)),
			card));
		checkRow->addStretch();
		const auto check = MakeButton(card, u"重新测速核验"_q);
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
		connect(kill, &QCheckBox::toggled, this, [=](bool) { saveProxy(); });
		connect(check, &QPushButton::clicked, this, [=] {
			saveProxy();
			CheckProxy([=](EnvStatus) { rebuildSoon(); });
		});

		const auto identity = CurrentIdentity();
		const auto idCard = new QFrame(body);
		idCard->setObjectName(u"card"_q);
		const auto idBox = new QVBoxLayout(idCard);
		idBox->addWidget(new QLabel(u"② 虚拟电脑身份伪装"_q, idCard));
		const auto device = new QLineEdit(
			QString::fromStdString(identity.deviceModel),
			idCard);
		device->setPlaceholderText(u"虚拟设备型号 (device_model)"_q);
		const auto system = new QLineEdit(
			QString::fromStdString(identity.systemVersion),
			idCard);
		system->setPlaceholderText(u"虚拟系统版本 (system_version)"_q);
		const auto lang = new QLineEdit(
			QString::fromStdString(identity.langCode),
			idCard);
		lang->setPlaceholderText(u"客户端语言 (lang_code)"_q);
		const auto bind = new QLineEdit(u"永久固定到当前目录"_q, idCard);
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
		const auto random = MakeButton(idCard, u"随机生成一套虚拟电脑"_q);
		const auto saveId = MakeButton(idCard, u"保存虚拟身份"_q, u"primary"_q);
		idButtons->addWidget(random);
		idButtons->addWidget(saveId);
		idBox->addLayout(idButtons);
		idBox->addWidget(new QLabel(
			u"说明：新登录或重新登录时生效，并永久固定到当前目录。"_q,
			idCard));
		column->addWidget(idCard);
		connect(random, &QPushButton::clicked, this, [=] {
			const auto next = RandomIdentity();
			device->setText(QString::fromStdString(next.deviceModel));
			system->setText(QString::fromStdString(next.systemVersion));
			lang->setText(u"zh-hans"_q);
		});
		connect(saveId, &QPushButton::clicked, this, [=] {
			auto next = CurrentIdentity();
			next.deviceModel = device->text().trimmed().toStdString();
			next.systemVersion = system->text().trimmed().toStdString();
			next.langCode = lang->text().trimmed().toStdString();
			SaveIdentity(next);
			_controller->showToast(u"虚拟身份已保存"_q);
		});

		const auto iso = new QFrame(body);
		iso->setObjectName(u"card"_q);
		const auto isoBox = new QVBoxLayout(iso);
		const auto isoHead = new QHBoxLayout();
		isoHead->addWidget(new QLabel(u"③ 当前多开目录隔离状态"_q, iso));
		isoHead->addStretch();
		isoHead->addWidget(new QLabel(u"一文件夹 = 一台虚拟电脑"_q, iso));
		isoBox->addLayout(isoHead);
		isoBox->addWidget(new QLabel(InstancePathLabel(), iso));
		isoBox->addWidget(new QLabel(
			u"✓ 独立 tdata 会话    ✓ 独立导出 CSV 目录    ✓ 不共享缓存与配置"_q,
			iso));
		const auto isoButtons = new QHBoxLayout();
		const auto clone = MakeButton(
			iso,
			u"一键克隆新多开目录（自动生成 Account_02）"_q,
			u"green"_q);
		const auto open = MakeButton(iso, u"打开目录"_q);
		isoButtons->addWidget(clone, 1);
		isoButtons->addWidget(open);
		isoBox->addLayout(isoButtons);
		column->addWidget(iso);
		connect(clone, &QPushButton::clicked, this, [=] {
			const auto path = CloneInstance();
			_controller->showToast(path.isEmpty()
				? u"克隆失败"_q
				: (u"已生成 "_q + path));
		});
		connect(open, &QPushButton::clicked, this, [=] {
			File::ShowInFolder(InstancePathLabel());
		});
		column->addStretch();
		return;
	}

	const auto status = CurrentStatus();
	const auto proxy = CurrentProxy();
	const auto statusBar = new QFrame(body);
	statusBar->setObjectName(u"status"_q);
	const auto statusLayout = new QHBoxLayout(statusBar);
	statusLayout->addWidget(new QLabel(
		u"出口 "_q
			+ (status.exitIp.empty()
				? u"未核验"_q
				: QString::fromStdString(status.exitIp))
			+ u" · "_q
			+ QString::fromStdString(status.deviceModel.empty()
				? "本机默认"
				: status.deviceModel),
		statusBar));
	statusLayout->addStretch();
	statusLayout->addWidget(new QLabel(
		status.killSwitch ? u"禁直连已锁"_q : u"未锁定"_q,
		statusBar));
	column->addWidget(statusBar);

	const auto targets = controller->visibleTargets();
	const auto targetCard = new QFrame(body);
	targetCard->setObjectName(u"card"_q);
	const auto targetBox = new QVBoxLayout(targetCard);
	const auto targetHead = new QHBoxLayout();
	targetHead->addWidget(new QLabel(
		u"① 采集目标  默认必采发言人/ID/时间"_q,
		targetCard));
	targetHead->addStretch();
	targetHead->addWidget(new QLabel(
		u"已同步 "_q + QString::number(targets.size()) + u" 个目标"_q,
		targetCard));
	targetBox->addLayout(targetHead);
	for (const auto &target : targets) {
		const auto row = new QHBoxLayout();
		const auto pick = MakeButton(
			targetCard,
			(target.kind == TargetKind::Channel ? u"频  "_q : u"群  "_q)
				+ QString::fromStdString(target.title),
			target.peerId == controller->config().selectedPeerId
				? u"rowOn"_q
				: u"row"_q);
		pick->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
		const auto menu = MakeButton(targetCard, CollectLabel(target.collect));
		const auto toggle = new QCheckBox(targetCard);
		toggle->setChecked(target.collect.enabled);
		row->addWidget(pick, 1);
		row->addWidget(menu);
		row->addWidget(toggle);
		targetBox->addLayout(row);
		connect(pick, &QPushButton::clicked, this, [=] {
			controller->selectPeer(target.peerId);
		});
		connect(menu, &QPushButton::clicked, this, [=] {
			showCollectMenu(target.peerId, menu->mapToGlobal(QPoint(0, menu->height())));
		});
		connect(toggle, &QCheckBox::toggled, this, [=](bool on) {
			controller->setCollectEnabled(target.peerId, on);
		});
	}
	column->addWidget(targetCard);

	const auto selected = FindTarget(
		controller->config(),
		controller->config().selectedPeerId);
	const auto texts = controller->previewTexts();
	auto speakers = 0;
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
	speakers = int(controller->previewSpeakers().size());
	const auto kpi = new QFrame(body);
	kpi->setObjectName(u"card"_q);
	const auto kpiBox = new QVBoxLayout(kpi);
	const auto kpiHead = new QHBoxLayout();
	kpiHead->addWidget(new QLabel(
		u"② 今日数据总览  "_q
			+ (selected ? QString::fromStdString(selected->title) : QString())
			+ u" · "_q
			+ DateLabel(controller->config().selectedDate),
		kpi));
	kpiHead->addStretch();
	const auto rules = MakeButton(
		kpi,
		u"规则："_q
			+ QString::number(controller->config().spam.yellowThreshold)
			+ u"黄/"_q
			+ QString::number(controller->config().spam.threshold)
			+ u"红 v"_q);
	kpiHead->addWidget(rules);
	kpiBox->addLayout(kpiHead);
	const auto tiles = new QHBoxLayout();
	const auto addTile = [&](const QString &name, const QString &value) {
		const auto tile = new QFrame(kpi);
		tile->setObjectName(u"card"_q);
		const auto tileBox = new QVBoxLayout(tile);
		tileBox->addWidget(new QLabel(name, tile));
		const auto number = new QLabel(value, tile);
		number->setObjectName(u"title"_q);
		tileBox->addWidget(number);
		tiles->addWidget(tile, 1);
		return tile;
	};
	addTile(u"发言人数"_q, QString::number(speakers));
	addTile(u"消息总数"_q, QString::number(texts.size()));
	const auto yellowTile = addTile(
		u"重复消息("_q
			+ QString::number(controller->config().spam.yellowThreshold)
			+ u"次)"_q,
		QString::number(yellowPeople.size())
			+ u"人/"_q
			+ QString::number(yellowCount)
			+ u"条"_q);
	const auto redTile = addTile(
		u"高频消息(≥"_q
			+ QString::number(controller->config().spam.threshold)
			+ u")"_q,
		QString::number(redPeople.size())
			+ u"人/"_q
			+ QString::number(redCount)
			+ u"条"_q);
	yellowTile->setCursor(Qt::PointingHandCursor);
	redTile->setCursor(Qt::PointingHandCursor);
	kpiBox->addLayout(tiles);
	column->addWidget(kpi);
	connect(rules, &QPushButton::clicked, this, [=] { showRulesMenu(); });

	const auto preview = new QFrame(body);
	preview->setObjectName(u"card"_q);
	const auto previewBox = new QVBoxLayout(preview);
	const auto previewHead = new QHBoxLayout();
	const auto live = MakeButton(
		preview,
		u"实时发言记录"_q,
		_previewTab == 0 ? u"tabOn"_q : u"tabOff"_q);
	const auto stats = MakeButton(
		preview,
		u"发言人统计"_q,
		_previewTab == 1 ? u"tabOn"_q : u"tabOff"_q);
	const auto spam = MakeButton(
		preview,
		u"重复/高频("_q + QString::number(controller->spamCountForSelected()) + ')' ,
		_previewTab == 2 ? u"tabOn"_q : u"tabOff"_q);
	previewHead->addWidget(live);
	previewHead->addWidget(stats);
	previewHead->addWidget(spam);
	previewHead->addStretch();
	const auto backfill = MakeButton(preview, u"补采今日"_q);
	const auto date = MakeButton(preview, DateLabel(controller->config().selectedDate));
	previewHead->addWidget(backfill);
	previewHead->addWidget(date);
	previewBox->addLayout(previewHead);
	connect(live, &QPushButton::clicked, this, [=] { _previewTab = 0; rebuildSoon(); });
	connect(stats, &QPushButton::clicked, this, [=] { _previewTab = 1; rebuildSoon(); });
	connect(spam, &QPushButton::clicked, this, [=] { _previewTab = 2; rebuildSoon(); });
	connect(backfill, &QPushButton::clicked, this, [=] { controller->backfillToday(); });
	connect(date, &QPushButton::clicked, this, [=] {
		auto parsed = QDate::fromString(
			QString::fromStdString(controller->config().selectedDate),
			u"yyyy-MM-dd"_q);
		if (!parsed.isValid()) {
			parsed = QDate::currentDate();
		}
		controller->setDate(parsed.addDays(-1).toString(u"yyyy-MM-dd"_q));
	});
	if (_previewTab == 1) {
		previewBox->addWidget(new QLabel(u"发言人    ID    条数    最近发言"_q, preview));
		for (const auto &row : controller->previewSpeakers()) {
			previewBox->addWidget(new QLabel(
				QString::fromStdString(row.displayName)
					+ u"    "_q
					+ QString::number(row.userId)
					+ u"    "_q
					+ QString::number(row.speakCount)
					+ u"    "_q
					+ BeijingTime(row.lastSpeak),
				preview));
		}
	} else {
		previewBox->addWidget(new QLabel(
			u"发言人    ID    时间    内容"_q,
			preview));
		for (const auto &row : texts) {
			if (_previewTab == 2 && !row.spam) {
				continue;
			}
			const auto line = MakeButton(
				preview,
				QString::fromStdString(row.displayName)
					+ u"   "_q
					+ QString::number(row.userId)
					+ u"   "_q
					+ QString::fromStdString(row.time)
					+ u"   "_q
					+ QString::fromStdString(row.text),
				u"row"_q);
			line->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
			if (row.repeatIndex >= controller->config().spam.threshold) {
				line->setStyleSheet(u"background:#FEE2E2; color:#B91C1C; text-align:left;"_q);
			} else if (row.repeatIndex >= controller->config().spam.yellowThreshold) {
				line->setStyleSheet(u"background:#FEF9C3; color:#A16207; text-align:left;"_q);
			}
			previewBox->addWidget(line);
			connect(line, &QPushButton::clicked, this, [=] {
				jumpTo(row.peerId, row.messageId);
			});
		}
	}
	column->addWidget(preview);

	const auto push = new QFrame(body);
	push->setObjectName(u"card"_q);
	const auto pushBox = new QVBoxLayout(push);
	const auto pushHead = new QHBoxLayout();
	pushHead->addWidget(new QLabel(u"④ 定时自动推送"_q, push));
	const auto pushToggle = new QCheckBox(push);
	pushToggle->setChecked(controller->config().push.enabled);
	pushHead->addWidget(pushToggle);
	pushHead->addStretch();
	pushHead->addWidget(new QLabel(
		controller->config().push.botToken.empty()
			? u"未绑定机器人"_q
			: u"机器人已绑 · 走窗口代理"_q,
		push));
	pushHead->addWidget(new QLabel(controller->pushStatusText(), push));
	pushBox->addLayout(pushHead);
	const auto pushRow = new QHBoxLayout();
	const auto bindBot = MakeButton(
		push,
		controller->config().push.botUsername.empty()
			? u"绑定机器人"_q
			: (u"绑定机器人 @"_q
				+ QString::fromStdString(controller->config().push.botUsername)),
		u"green"_q);
	const auto channel = MakeButton(
		push,
		controller->config().push.title.empty()
			? u"频道：未选择 v"_q
			: (u"频道："_q
				+ QString::fromStdString(controller->config().push.title)
				+ u" v"_q));
	const auto freq = MakeButton(
		push,
		u"每 "_q
			+ QString::number(controller->config().push.intervalMinutes)
			+ u" 分钟 v"_q);
	pushRow->addWidget(bindBot);
	pushRow->addWidget(channel, 1);
	pushRow->addWidget(freq);
	pushBox->addLayout(pushRow);
	const auto actions = new QHBoxLayout();
	const auto once = MakeButton(push, u"立即推送一次"_q);
	const auto excel = MakeButton(push, u"导出 Excel (.xlsx)"_q, u"primary"_q);
	const auto openDir = MakeButton(push, u"打开目录"_q);
	actions->addWidget(once);
	actions->addWidget(excel, 1);
	actions->addWidget(openDir);
	pushBox->addLayout(actions);
	column->addWidget(push);
	column->addStretch();
	connect(pushToggle, &QCheckBox::toggled, this, [=](bool on) {
		controller->setPushEnabled(on);
	});
	connect(bindBot, &QPushButton::clicked, this, [=] { showBotDialog(); });
	connect(channel, &QPushButton::clicked, this, [=] {
		if (!targets.empty()) {
			controller->setPushPeer(_controller->session().data().peer(
				PeerId(PeerIdHelper(std::uint64_t(targets.front().peerId)))));
		}
	});
	connect(freq, &QPushButton::clicked, this, [=] {
		const auto current = controller->config().push.intervalMinutes;
		controller->setPushInterval(current == 15 ? 30 : current == 30 ? 60 : 15);
	});
	connect(once, &QPushButton::clicked, this, [=] { controller->pushNow(); });
	connect(excel, &QPushButton::clicked, this, [=] {
		const auto path = controller->exportExcel();
		_controller->showToast(path.isEmpty()
			? u"导出失败"_q
			: (u"已导出 "_q + path));
	});
	connect(openDir, &QPushButton::clicked, this, [=] {
		controller->openExportDir();
	});
}

void Panel::showCollectMenu(std::int64_t peerId, QPoint globalPos) {
	const auto controller = &Controller::Get(&_controller->session());
	const auto target = FindTarget(controller->config(), peerId);
	if (!target) {
		return;
	}
	auto flags = target->collect;
	const auto dialog = new QDialog(this);
	dialog->setWindowTitle(u"采集项"_q);
	dialog->setStyleSheet(PanelStyle() + u"QDialog { background:#FFFFFF; }"_q);
	const auto box = new QVBoxLayout(dialog);
	box->addWidget(new QLabel(u"默认必采：发言人 / ID / 时间"_q, dialog));
	const auto text = new QCheckBox(u"文字"_q, dialog);
	const auto photo = new QCheckBox(u"图片"_q, dialog);
	const auto voice = new QCheckBox(u"语音"_q, dialog);
	const auto video = new QCheckBox(u"视频"_q, dialog);
	const auto file = new QCheckBox(u"文件 / 链接"_q, dialog);
	const auto typeOnly = new QCheckBox(u"仅记类型不存原文件"_q, dialog);
	text->setChecked(flags.text);
	photo->setChecked(flags.photo);
	voice->setChecked(flags.voice);
	video->setChecked(flags.video);
	file->setChecked(flags.fileLink);
	typeOnly->setChecked(flags.typeOnly);
	box->addWidget(text);
	box->addWidget(photo);
	box->addWidget(voice);
	box->addWidget(video);
	box->addWidget(file);
	box->addWidget(typeOnly);
	const auto buttons = new QHBoxLayout();
	const auto all = MakeButton(dialog, u"全选"_q);
	const auto ok = MakeButton(dialog, u"确定"_q, u"primary"_q);
	buttons->addWidget(all);
	buttons->addWidget(ok);
	box->addLayout(buttons);
	connect(all, &QPushButton::clicked, dialog, [=] {
		text->setChecked(true);
		photo->setChecked(true);
		voice->setChecked(true);
		video->setChecked(true);
		file->setChecked(true);
	});
	connect(ok, &QPushButton::clicked, dialog, [=] {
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
	const auto dialog = new QDialog(this);
	dialog->setWindowTitle(u"重复规则"_q);
	dialog->setStyleSheet(PanelStyle() + u"QDialog { background:#FFFFFF; }"_q);
	const auto box = new QVBoxLayout(dialog);
	const auto yellow = new QLineEdit(
		QString::number(controller->config().spam.yellowThreshold),
		dialog);
	const auto red = new QLineEdit(
		QString::number(controller->config().spam.threshold),
		dialog);
	const auto exclude = new QCheckBox(u"不计入发言条数"_q, dialog);
	exclude->setChecked(controller->config().spam.excludeFromCounts);
	box->addWidget(new QLabel(u"黄色重复阈值"_q, dialog));
	box->addWidget(yellow);
	box->addWidget(new QLabel(u"红色高频阈值"_q, dialog));
	box->addWidget(red);
	box->addWidget(exclude);
	const auto ok = MakeButton(dialog, u"确定"_q, u"primary"_q);
	box->addWidget(ok);
	connect(ok, &QPushButton::clicked, dialog, [=] {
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
	const auto dialog = new QDialog(this);
	dialog->setWindowTitle(u"绑定机器人"_q);
	dialog->setStyleSheet(PanelStyle() + u"QDialog { background:#FFFFFF; }"_q);
	const auto box = new QVBoxLayout(dialog);
	const auto token = new QLineEdit(
		QString::fromStdString(controller->config().push.botToken),
		dialog);
	token->setPlaceholderText(u"Bot Token"_q);
	token->setEchoMode(QLineEdit::Password);
	const auto target = new QLineEdit(
		QString::fromStdString(controller->config().push.botTarget),
		dialog);
	target->setPlaceholderText(u"目标频道 ID / @username"_q);
	box->addWidget(token);
	box->addWidget(target);
	const auto test = MakeButton(dialog, u"测试推送"_q, u"primary"_q);
	box->addWidget(test);
	connect(test, &QPushButton::clicked, dialog, [=] {
		controller->setBot(token->text(), target->text());
		controller->testBotPush([=](QString result) {
			_controller->showToast(result);
		});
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
	_controller->showPeerHistory(peer, Window::SectionShow::Way::ClearStack, MsgId(messageId));
}

} // namespace Ayu::Observer
