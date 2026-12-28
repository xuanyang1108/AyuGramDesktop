#include "ayu/features/account_cleaner/cleaner_panel.h"

#include "ayu/features/account_cleaner/cleaner_config.h"
#include "ayu/features/account_cleaner/cleaner_engine.h"
#include "ayu/features/account_cleaner/cleaner_layout.h"
#include "ayu/features/account_cleaner/cleaner_parse.h"
#include "ayu/features/account_cleaner/cleaner_registry.h"
#include "core/application.h"
#include "data/data_user.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"

#include <QtCore/QSignalBlocker>
#include <QtGui/QClipboard>
#include <QtGui/QGuiApplication>
#include <QtWidgets/QAbstractSpinBox>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QFrame>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QPlainTextEdit>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QSpinBox>
#include <QtWidgets/QStyle>
#include <QtWidgets/QVBoxLayout>
#include <QtWidgets/QWheelEvent>

namespace Ayu::AccountCleaner {
namespace {

[[nodiscard]] QString PanelStyle() {
	return QString::fromUtf8(
		"QWidget#cleanerRoot { background: #e6eee8; color: #1c3328; }"
		"QFrame#card { background: #ffffff; border: 1px solid #d6e0da; border-radius: 12px; }"
		"QLabel#title { font-size: 16px; font-weight: 600; color: #1c3328; }"
		"QLabel#muted, QLabel#hint { color: #6d7f74; }"
		"QLabel#hint { font-size: 11px; }"
		"QLabel#section { font-size: 13px; font-weight: 600; color: #1c3328; }"
		"QPushButton#tab { background: #ffffff; border: 1px solid #d6e0da; border-radius: 8px; padding: 6px 8px; color: #1c3328; }"
		"QPushButton#tab:checked { background: #2e7d5a; color: white; border-color: #2e7d5a; }"
		"QPushButton#primary { background: #2e7d5a; color: white; border: none; border-radius: 8px; padding: 8px 12px; font-weight: 600; }"
		"QPushButton#stop { background: #b42318; color: white; border: none; border-radius: 8px; padding: 8px 12px; font-weight: 600; }"
		"QPushButton#ghost { background: #ffffff; color: #2e7d5a; border: 1px solid #d6e0da; border-radius: 8px; padding: 8px 12px; }"
		"QPushButton#close { background: #ffffff; color: #1c3328; border: 1px solid #d6e0da; border-radius: 8px; padding: 4px 10px; }"
		"QPlainTextEdit, QLineEdit, QSpinBox { background: white; border: 1px solid #d6e0da; border-radius: 8px; padding: 4px; color: #1c3328; }"
		"QCheckBox { color: #1c3328; spacing: 6px; }"
		"QScrollArea { background: #e6eee8; border: none; }"
		"QLabel#chipAll { background: #eef2f0; color: #6d7f74; border-radius: 8px; padding: 2px 6px; }"
		"QLabel#chipOk { background: #e7f3ec; color: #2e7d5a; border-radius: 8px; padding: 2px 6px; }"
		"QLabel#chipBad { background: #fde8e6; color: #b42318; border-radius: 8px; padding: 2px 6px; }"
		"QLabel#pill { background: #e7f3ec; color: #2e7d5a; border-radius: 8px; padding: 2px 8px; }"
		"QLabel#badgeGroup { background: #56c656; color: white; border-radius: 10px; min-width: 20px; max-width: 20px; min-height: 20px; max-height: 20px; }"
		"QLabel#badgeChannel { background: #f28c38; color: white; border-radius: 10px; min-width: 20px; max-width: 20px; min-height: 20px; max-height: 20px; }"
		"QLabel#badgeBot { background: #ee5a7b; color: white; border-radius: 10px; min-width: 20px; max-width: 20px; min-height: 20px; max-height: 20px; }");
}

[[nodiscard]] QString ProtectBadge(ProtectReason reason) {
	switch (reason) {
	case ProtectReason::Creator: return Zh("所有者·保护");
	case ProtectReason::Official: return Zh("官方·保护");
	case ProtectReason::FollowTarget: return Zh("目标名单");
	case ProtectReason::Self: return Zh("自己·保护");
	case ProtectReason::None: break;
	}
	return QString();
}

class NoWheelSpinBox final : public QSpinBox {
public:
	explicit NoWheelSpinBox(QWidget *parent)
	: QSpinBox(parent) {
		setButtonSymbols(QAbstractSpinBox::NoButtons);
		setFocusPolicy(Qt::StrongFocus);
	}

protected:
	void wheelEvent(QWheelEvent *e) override {
		e->ignore();
	}

};

[[nodiscard]] QLabel *Hint(QWidget *parent, const QString &text) {
	const auto label = new QLabel(text, parent);
	label->setObjectName(u"hint"_q);
	label->setWordWrap(true);
	return label;
}

} // namespace

Panel::Panel(QWidget *parent, not_null<Main::Session*> session)
: RpWidget(parent)
, _session(session)
, _engine(&Registry::Instance().engine(session)) {
	setup();
}

Engine &Panel::engine() const {
	return *_engine;
}

void Panel::setSession(not_null<Main::Session*> session) {
	if (_session == session && _engine) {
		refreshAccount();
		refresh();
		return;
	}
	if (_engine && Registry::Instance().find(_session) == _engine) {
		persistFromUi();
	}
	_session = session;
	_engine = &Registry::Instance().engine(session);
	bindEngine();
	loadFieldsFromConfig();
	refreshAccount();
	refresh();
}

Panel::~Panel() = default;

void Panel::paintEvent(QPaintEvent *e) {
	QWidget::paintEvent(e);
}

void Panel::resizeEvent(QResizeEvent *e) {
	RpWidget::resizeEvent(e);
}

QFrame *Panel::makeCard(QWidget *parent) {
	const auto card = new QFrame(parent);
	card->setObjectName(u"card"_q);
	const auto layout = new QVBoxLayout(card);
	layout->setContentsMargins(10, 10, 10, 10);
	layout->setSpacing(8);
	return card;
}

QLabel *Panel::makeChip(QWidget *parent, const QString &text, const QString &kind) {
	const auto chip = new QLabel(text, parent);
	chip->setObjectName(kind);
	chip->setAlignment(Qt::AlignCenter);
	return chip;
}

void Panel::setup() {
	setObjectName(u"cleanerRoot"_q);
	setStyleSheet(PanelStyle());
	setAttribute(Qt::WA_StyledBackground, true);

	const auto root = new QVBoxLayout(this);
	root->setContentsMargins(12, 10, 12, 10);
	root->setSpacing(8);

	const auto header = new QHBoxLayout();
	header->setSpacing(8);
	const auto titles = new QVBoxLayout();
	titles->setSpacing(2);
	_title = new QLabel(Zh("账号整理"), this);
	_title->setObjectName(u"title"_q);
	_account = new QLabel(this);
	_account->setObjectName(u"muted"_q);
	titles->addWidget(_title);
	titles->addWidget(_account);
	header->addLayout(titles, 1);
	_runPill = makeChip(this, Zh("运行中 0/0"), u"pill"_q);
	_stopAll = new QPushButton(Zh("全部停止"), this);
	_stopAll->setObjectName(u"ghost"_q);
	_stopAll->setCursor(Qt::PointingHandCursor);
	_close = new QPushButton(u"×"_q, this);
	_close->setObjectName(u"close"_q);
	_close->setCursor(Qt::PointingHandCursor);
	header->addWidget(_runPill, 0, Qt::AlignTop);
	header->addWidget(_stopAll, 0, Qt::AlignTop);
	header->addWidget(_close, 0, Qt::AlignTop);
	root->addLayout(header);

	const auto tabs = new QHBoxLayout();
	tabs->setSpacing(8);
	_tabCleanup = new QPushButton(Zh("账号整理"), this);
	_tabBots = new QPushButton(Zh("机器人测活"), this);
	for (const auto tab : { _tabCleanup, _tabBots }) {
		tab->setObjectName(u"tab"_q);
		tab->setCheckable(true);
		tab->setCursor(Qt::PointingHandCursor);
		tabs->addWidget(tab, 1);
	}
	root->addLayout(tabs);

	const auto scroll = new QScrollArea(this);
	scroll->setWidgetResizable(true);
	scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	scroll->setFrameShape(QFrame::NoFrame);
	const auto scrollBody = new QWidget(scroll);
	scrollBody->setObjectName(u"cleanerRoot"_q);
	const auto scrollLayout = new QVBoxLayout(scrollBody);
	scrollLayout->setContentsMargins(0, 0, 0, 0);
	scrollLayout->setSpacing(8);

	_cleanupPage = new QWidget(scrollBody);
	const auto cleanupLayout = new QVBoxLayout(_cleanupPage);
	cleanupLayout->setContentsMargins(0, 0, 0, 0);
	cleanupLayout->setSpacing(8);

	const auto scanCard = makeCard(_cleanupPage);
	auto *scanLayout = qobject_cast<QVBoxLayout*>(scanCard->layout());
	auto *scanTitle = new QLabel(Zh("清理无用群 / 频道 / 对话"), scanCard);
	scanTitle->setObjectName(u"section"_q);
	scanLayout->addWidget(scanTitle);
	const auto stats = new QHBoxLayout();
	_statAll = makeChip(scanCard, Zh("全部 0"), u"chipAll"_q);
	_statPending = makeChip(scanCard, Zh("待清理 0"), u"chipOk"_q);
	_statProtected = makeChip(scanCard, Zh("受保护 0"), u"chipOk"_q);
	stats->addWidget(_statAll);
	stats->addWidget(_statPending);
	stats->addWidget(_statProtected);
	stats->addStretch();
	scanLayout->addLayout(stats);
	scanLayout->addWidget(Hint(
		scanCard,
		Zh("所有者群/频道、官方通知 777000、收藏夹和目标名单不会删除。")));
	const auto previewScroll = new QScrollArea(scanCard);
	previewScroll->setWidgetResizable(true);
	previewScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	previewScroll->setMinimumHeight(140);
	previewScroll->setMaximumHeight(180);
	const auto previewBody = new QWidget(previewScroll);
	_cleanupList = new QVBoxLayout(previewBody);
	_cleanupList->setContentsMargins(0, 0, 0, 0);
	_cleanupList->setSpacing(4);
	_cleanupList->addStretch();
	previewScroll->setWidget(previewBody);
	scanLayout->addWidget(previewScroll);
	cleanupLayout->addWidget(scanCard);

	const auto followCard = makeCard(_cleanupPage);
	auto *followLayout = qobject_cast<QVBoxLayout*>(followCard->layout());
	auto *followTitle = new QLabel(Zh("关注咱们的群、频道与机器人"), followCard);
	followTitle->setObjectName(u"section"_q);
	followLayout->addWidget(followTitle);
	_follow = new QPlainTextEdit(followCard);
	_follow->setPlaceholderText(Zh(
		"每行一条：@用户名、公开链接、私密邀请链接，以及 ?start= 参数"));
	_follow->setMinimumHeight(96);
	followLayout->addWidget(_follow);
	_parsed = makeChip(followCard, Zh("已识别：群 0 · 频道 0 · 机器人 0"), u"chipOk"_q);
	followLayout->addWidget(_parsed, 0, Qt::AlignLeft);
	cleanupLayout->addWidget(followCard);

	const auto folderCard = makeCard(_cleanupPage);
	auto *folderLayout = qobject_cast<QVBoxLayout*>(folderCard->layout());
	auto *folderTitle = new QLabel(Zh("原生类型文件夹 + 归档"), folderCard);
	folderTitle->setObjectName(u"section"_q);
	folderLayout->addWidget(folderTitle);
	folderLayout->addWidget(Hint(folderCard, Zh("按聊天类型自动包含")));

	const auto addFolderRow = [&](
			const QString &badgeName,
			const QString &badgeText,
			const QString &typeLabel,
			QLineEdit *&field,
			QCheckBox *&folderOn,
			QCheckBox *&archiveOn,
			const QString &placeholder) {
		const auto row = new QHBoxLayout();
		row->setSpacing(6);
		const auto badge = new QLabel(badgeText, folderCard);
		badge->setObjectName(badgeName);
		badge->setAlignment(Qt::AlignCenter);
		field = new QLineEdit(folderCard);
		field->setPlaceholderText(placeholder);
		const auto type = new QLabel(typeLabel, folderCard);
		type->setObjectName(u"muted"_q);
		folderOn = new QCheckBox(Zh("建文件夹"), folderCard);
		archiveOn = new QCheckBox(Zh("归档"), folderCard);
		folderOn->setChecked(true);
		archiveOn->setChecked(true);
		row->addWidget(badge);
		row->addWidget(field, 1);
		row->addWidget(type);
		row->addWidget(folderOn);
		row->addWidget(archiveOn);
		folderLayout->addLayout(row);
	};
	addFolderRow(
		u"badgeGroup"_q,
		Zh("群"),
		Zh("聊天类型：群组"),
		_groupFolder,
		_groupFolderOn,
		_groupArchiveOn,
		Zh("群组"));
	addFolderRow(
		u"badgeChannel"_q,
		Zh("频"),
		Zh("聊天类型：频道"),
		_channelFolder,
		_channelFolderOn,
		_channelArchiveOn,
		Zh("频道"));
	addFolderRow(
		u"badgeBot"_q,
		Zh("机"),
		Zh("聊天类型：机器人"),
		_botFolder,
		_botFolderOn,
		_botArchiveOn,
		Zh("机器人"));
	folderLayout->addWidget(Hint(
		folderCard,
		Zh("按 Telegram 原生「聊天类型」建文件夹（不排除已归档），归档后主列表清爽、文件夹内仍完整显示")));
	cleanupLayout->addWidget(folderCard);
	cleanupLayout->addStretch();
	scrollLayout->addWidget(_cleanupPage);

	_botPage = new QWidget(scrollBody);
	const auto botLayout = new QVBoxLayout(_botPage);
	botLayout->setContentsMargins(0, 0, 0, 0);
	botLayout->setSpacing(8);

	const auto paramCard = makeCard(_botPage);
	auto *paramLayout = qobject_cast<QVBoxLayout*>(paramCard->layout());
	auto *paramTitle = new QLabel(Zh("测活参数"), paramCard);
	paramTitle->setObjectName(u"section"_q);
	paramLayout->addWidget(paramTitle);
	_keyword = new QLineEdit(paramCard);
	_keyword->setPlaceholderText(Zh("测试"));
	paramLayout->addWidget(_keyword);
	const auto numbers = new QHBoxLayout();
	_timeout = new NoWheelSpinBox(paramCard);
	_interval = new NoWheelSpinBox(paramCard);
	_timeout->setRange(1, 120);
	_interval->setRange(1, 60);
	numbers->addWidget(new QLabel(Zh("超时(秒)"), paramCard));
	numbers->addWidget(_timeout, 1);
	numbers->addWidget(new QLabel(Zh("间隔(秒)"), paramCard));
	numbers->addWidget(_interval, 1);
	paramLayout->addLayout(numbers);
	const auto scopes = new QHBoxLayout();
	_scopeAll = new QPushButton(Zh("全部机器人"), paramCard);
	_scopeTargets = new QPushButton(Zh("目标名单机器人"), paramCard);
	_scopeFolder = new QPushButton(Zh("机器人文件夹"), paramCard);
	for (const auto scope : { _scopeAll, _scopeTargets, _scopeFolder }) {
		scope->setObjectName(u"tab"_q);
		scope->setCheckable(true);
		scope->setCursor(Qt::PointingHandCursor);
		scopes->addWidget(scope, 1);
	}
	paramLayout->addLayout(scopes);
	botLayout->addWidget(paramCard);

	const auto resultCard = makeCard(_botPage);
	auto *resultLayout = qobject_cast<QVBoxLayout*>(resultCard->layout());
	auto *resultTitle = new QLabel(Zh("测活结果"), resultCard);
	resultTitle->setObjectName(u"section"_q);
	resultLayout->addWidget(resultTitle);
	const auto botStats = new QHBoxLayout();
	_botTested = makeChip(resultCard, Zh("已测 0"), u"chipAll"_q);
	_botOnline = makeChip(resultCard, Zh("正常 0"), u"chipOk"_q);
	_botFailed = makeChip(resultCard, Zh("无回复或异常 0"), u"chipBad"_q);
	botStats->addWidget(_botTested);
	botStats->addWidget(_botOnline);
	botStats->addWidget(_botFailed);
	botStats->addStretch();
	resultLayout->addLayout(botStats);
	const auto botScroll = new QScrollArea(resultCard);
	botScroll->setWidgetResizable(true);
	botScroll->setMinimumHeight(140);
	botScroll->setMaximumHeight(220);
	const auto botBody = new QWidget(botScroll);
	_botList = new QVBoxLayout(botBody);
	_botList->setContentsMargins(0, 0, 0, 0);
	_botList->setSpacing(4);
	_botList->addStretch();
	botScroll->setWidget(botBody);
	resultLayout->addWidget(botScroll);
	botLayout->addWidget(resultCard);
	botLayout->addStretch();
	scrollLayout->addWidget(_botPage);
	scrollLayout->addStretch();
	scroll->setWidget(scrollBody);
	root->addWidget(scroll, 1);

	_status = new QLabel(Zh("就绪：可先扫描预览，再一键开始整理"), this);
	_status->setObjectName(u"hint"_q);
	_status->setWordWrap(true);
	root->addWidget(_status);

	const auto row1 = new QHBoxLayout();
	_preview = new QPushButton(Zh("扫描预览"), this);
	_copy = new QPushButton(Zh("复制异常名单"), this);
	_start = new QPushButton(Zh("一键开始整理"), this);
	_preview->setObjectName(u"ghost"_q);
	_copy->setObjectName(u"ghost"_q);
	_start->setObjectName(u"primary"_q);
	row1->addWidget(_preview, 1);
	row1->addWidget(_copy, 1);
	row1->addWidget(_start, 1);
	root->addLayout(row1);

	_startAll = new QPushButton(Zh("全部账号一起整理"), this);
	_startAll->setObjectName(u"ghost"_q);
	root->addWidget(_startAll);

	connect(_close, &QPushButton::clicked, this, [] {
		SetPanelOpen(false);
	});
	connect(_stopAll, &QPushButton::clicked, this, [] {
		Registry::Instance().stopAll();
	});
	connect(_tabCleanup, &QPushButton::clicked, this, [=] { showTab(0); });
	connect(_tabBots, &QPushButton::clicked, this, [=] { showTab(1); });
	connect(_follow, &QPlainTextEdit::textChanged, this, [=] {
		if (_loadingFields) {
			return;
		}
		persistFromUi();
		rebuildParseHints();
	});
	const auto persist = [=] {
		if (!_loadingFields) {
			persistFromUi();
		}
	};
	connect(_groupFolder, &QLineEdit::textChanged, this, persist);
	connect(_channelFolder, &QLineEdit::textChanged, this, persist);
	connect(_botFolder, &QLineEdit::textChanged, this, persist);
	connect(_keyword, &QLineEdit::textChanged, this, persist);
	connect(_groupFolderOn, &QCheckBox::toggled, this, persist);
	connect(_groupArchiveOn, &QCheckBox::toggled, this, persist);
	connect(_channelFolderOn, &QCheckBox::toggled, this, persist);
	connect(_channelArchiveOn, &QCheckBox::toggled, this, persist);
	connect(_botFolderOn, &QCheckBox::toggled, this, persist);
	connect(_botArchiveOn, &QCheckBox::toggled, this, persist);
	connect(_timeout, qOverload<int>(&QSpinBox::valueChanged), this, persist);
	connect(_interval, qOverload<int>(&QSpinBox::valueChanged), this, persist);
	connect(_scopeAll, &QPushButton::clicked, this, [=] {
		if (!_engine || Registry::Instance().find(_session) != _engine) {
			return;
		}
		engine().config().botScope = BotScope::AllBots;
		persistFromUi();
		syncScopeButtons();
	});
	connect(_scopeTargets, &QPushButton::clicked, this, [=] {
		if (!_engine || Registry::Instance().find(_session) != _engine) {
			return;
		}
		engine().config().botScope = BotScope::TargetList;
		persistFromUi();
		syncScopeButtons();
	});
	connect(_scopeFolder, &QPushButton::clicked, this, [=] {
		if (!_engine || Registry::Instance().find(_session) != _engine) {
			return;
		}
		engine().config().botScope = BotScope::Folder;
		persistFromUi();
		syncScopeButtons();
	});
	connect(_preview, &QPushButton::clicked, this, [=] {
		if (!_engine || Registry::Instance().find(_session) != _engine) {
			return;
		}
		persistFromUi();
		engine().scan(true);
	});
	connect(_start, &QPushButton::clicked, this, [=] {
		if (!_engine || Registry::Instance().find(_session) != _engine) {
			return;
		}
		persistFromUi();
		if (engine().running()) {
			engine().stop();
			return;
		}
		if (_tab == 1) {
			engine().startBotCheck();
		} else {
			engine().startCleanup();
		}
	});
	connect(_startAll, &QPushButton::clicked, this, [=] {
		persistFromUi();
		if (_tab == 1) {
			Registry::Instance().startAllBotCheck();
		} else {
			Registry::Instance().startAllCleanup();
		}
	});
	connect(_copy, &QPushButton::clicked, this, [=] {
		if (!_engine || Registry::Instance().find(_session) != _engine) {
			return;
		}
		QGuiApplication::clipboard()->setText(
			engine().failedBotHandles().join(QChar('\n')));
	});

	Registry::Instance().changes() | rpl::on_next([=] {
		if (_engine && Registry::Instance().find(_session) != _engine) {
			_engineLifetime.destroy();
			_engine = nullptr;
			return;
		}
		refresh();
	}, _lifetime);
	bindEngine();
	loadFieldsFromConfig();
	showTab(0);
	refreshAccount();
	refresh();
}

void Panel::bindEngine() {
	_engineLifetime.destroy();
	if (!_engine) {
		return;
	}
	engine().changes() | rpl::on_next([=] {
		refresh();
	}, _engineLifetime);
}

void Panel::loadFieldsFromConfig() {
	if (!_engine) {
		return;
	}
	_loadingFields = true;
	const auto &cfg = engine().config();
	_follow->setPlainText(cfg.followTargets);
	_groupFolder->setText(cfg.groupFolderName);
	_channelFolder->setText(cfg.channelFolderName);
	_botFolder->setText(cfg.botFolderName);
	_groupFolderOn->setChecked(cfg.groupFolderEnabled);
	_groupArchiveOn->setChecked(cfg.groupArchiveEnabled);
	_channelFolderOn->setChecked(cfg.channelFolderEnabled);
	_channelArchiveOn->setChecked(cfg.channelArchiveEnabled);
	_botFolderOn->setChecked(cfg.botFolderEnabled);
	_botArchiveOn->setChecked(cfg.botArchiveEnabled);
	_keyword->setText(cfg.botKeyword);
	_timeout->setValue(cfg.botTimeoutSec);
	_interval->setValue(std::max(1, int(cfg.botIntervalSec + 0.5)));
	_loadingFields = false;
	rebuildParseHints();
	syncScopeButtons();
}

void Panel::refreshAccount() {
	const auto user = _session->user();
	_account->setText(Zh("当前号：@%1 · ID %2")
		.arg(user->username().isEmpty() ? user->name() : user->username())
		.arg(QString::number(user->id.value)));
	_runPill->setText(Zh("运行中 %1/%2")
		.arg(Registry::Instance().runningCount())
		.arg(Registry::Instance().loggedInCount()));
	_stopAll->setVisible(Registry::Instance().runningCount() > 0);
}

void Panel::persistFromUi() {
	if (!_engine || Registry::Instance().find(_session) != _engine) {
		return;
	}
	auto &cfg = engine().config();
	cfg.followTargets = _follow->toPlainText();
	const auto nameOr = [](QLineEdit *field, const QString &fallback) {
		const auto value = field->text().trimmed();
		return value.isEmpty() ? fallback : value;
	};
	cfg.groupFolderName = nameOr(_groupFolder, Zh("群组"));
	cfg.channelFolderName = nameOr(_channelFolder, Zh("频道"));
	cfg.botFolderName = nameOr(_botFolder, Zh("机器人"));
	cfg.groupFolderEnabled = _groupFolderOn->isChecked();
	cfg.groupArchiveEnabled = _groupArchiveOn->isChecked();
	cfg.channelFolderEnabled = _channelFolderOn->isChecked();
	cfg.channelArchiveEnabled = _channelArchiveOn->isChecked();
	cfg.botFolderEnabled = _botFolderOn->isChecked();
	cfg.botArchiveEnabled = _botArchiveOn->isChecked();
	cfg.autoFolder = cfg.groupFolderEnabled
		|| cfg.channelFolderEnabled
		|| cfg.botFolderEnabled;
	cfg.autoArchive = cfg.groupArchiveEnabled
		|| cfg.channelArchiveEnabled
		|| cfg.botArchiveEnabled;
	cfg.botKeyword = _keyword->text();
	cfg.botTimeoutSec = std::max(1, _timeout->value());
	cfg.botIntervalSec = std::max(0.3, double(_interval->value()));
	engine().persist();
	for (const auto &[index, account] : Core::App().domain().accounts()) {
		if (!account->sessionExists()) {
			continue;
		}
		Registry::Instance().engine(&account->session()).applySharedConfig(cfg);
	}
}

void Panel::rebuildParseHints() {
	auto groups = 0;
	auto channels = 0;
	auto bots = 0;
	for (const auto &target : ParseTargetList(_follow->toPlainText())) {
		if (target.kind == TargetKind::Invalid) {
			continue;
		}
		if (target.kind == TargetKind::BotStart
			|| target.badge.contains(Zh("机器人"))) {
			++bots;
		} else if (target.badge.contains(Zh("邀请"))
			|| target.badge.contains(Zh("群"))) {
			++groups;
		} else {
			++channels;
		}
	}
	_parsed->setText(Zh("已识别：群 %1 · 频道 %2 · 机器人 %3")
		.arg(groups)
		.arg(channels)
		.arg(bots));
}

void Panel::rebuildCleanupList() {
	while (_cleanupList->count() > 1) {
		const auto item = _cleanupList->takeAt(0);
		if (item->widget()) {
			item->widget()->deleteLater();
		}
		delete item;
	}
	if (!_engine) {
		return;
	}
	for (const auto &item : engine().scanItems()) {
		const auto row = new QWidget(_cleanupList->parentWidget());
		const auto layout = new QHBoxLayout(row);
		layout->setContentsMargins(0, 0, 0, 0);
		layout->setSpacing(6);
		if (item.protect == ProtectReason::None) {
			const auto check = new QCheckBox(item.title, row);
			check->setChecked(item.checked);
			const auto peerId = item.peerId;
			connect(check, &QCheckBox::toggled, this, [=](bool checked) {
				if (_engine && Registry::Instance().find(_session) == _engine) {
					engine().setItemChecked(peerId, checked);
				}
			});
			layout->addWidget(check, 1);
		} else {
			auto *label = new QLabel(item.title, row);
			layout->addWidget(label, 1);
		}
		const auto handle = new QLabel(item.subtitle, row);
		handle->setObjectName(u"muted"_q);
		layout->addWidget(handle);
		const auto badge = makeChip(
			row,
			item.protect == ProtectReason::None
				? item.subtitle.section(u"  "_q, 0, 0)
				: ProtectBadge(item.protect),
			item.protect == ProtectReason::None ? u"chipAll"_q : u"chipOk"_q);
		layout->addWidget(badge);
		_cleanupList->insertWidget(_cleanupList->count() - 1, row);
	}
}

void Panel::rebuildBotList() {
	while (_botList->count() > 1) {
		const auto item = _botList->takeAt(0);
		if (item->widget()) {
			item->widget()->deleteLater();
		}
		delete item;
	}
	if (!_engine) {
		return;
	}
	for (const auto &item : engine().botResults()) {
		const auto row = new QWidget(_botList->parentWidget());
		const auto layout = new QHBoxLayout(row);
		layout->setContentsMargins(0, 0, 0, 0);
		auto *name = new QLabel(
			item.title
				+ (item.username.isEmpty()
					? QString()
					: (u"  @"_q + item.username)),
			row);
		layout->addWidget(name, 1);
		layout->addWidget(makeChip(
			row,
			item.badge,
			item.failed ? u"chipBad"_q : u"chipOk"_q));
		_botList->insertWidget(_botList->count() - 1, row);
	}
}

void Panel::showTab(int tab) {
	_tab = tab;
	_cleanupPage->setVisible(tab == 0);
	_botPage->setVisible(tab == 1);
	_tabCleanup->setChecked(tab == 0);
	_tabBots->setChecked(tab == 1);
	_preview->setVisible(tab == 0);
	_copy->setVisible(tab == 1);
	refresh();
}

void Panel::syncScopeButtons() {
	if (!_engine) {
		return;
	}
	const auto scope = engine().config().botScope;
	_scopeAll->setChecked(scope == BotScope::AllBots);
	_scopeTargets->setChecked(scope == BotScope::TargetList);
	_scopeFolder->setChecked(scope == BotScope::Folder);
}

void Panel::refresh() {
	if (!_engine || Registry::Instance().find(_session) != _engine) {
		return;
	}
	refreshAccount();
	_statAll->setText(Zh("全部 %1").arg(engine().totalDialogs()));
	_statPending->setText(Zh("待清理 %1").arg(engine().pendingCleanup()));
	_statProtected->setText(Zh("受保护 %1").arg(engine().protectedCount()));
	_botTested->setText(Zh("已测 %1").arg(engine().botsTested()));
	_botOnline->setText(Zh("正常 %1").arg(engine().botsOnline()));
	_botFailed->setText(Zh("无回复或异常 %1").arg(engine().botsFailed()));
	_status->setText(engine().status().isEmpty()
		? Zh("就绪：可先扫描预览，再一键开始整理")
		: engine().status());
	const auto running = engine().running();
	_start->setObjectName(running ? u"stop"_q : u"primary"_q);
	_start->style()->unpolish(_start);
	_start->style()->polish(_start);
	if (_tab == 1) {
		_start->setText(running ? Zh("停止") : Zh("开始测活"));
		_startAll->setText(Zh("全部账号一起测活"));
	} else {
		_start->setText(running ? Zh("停止") : Zh("一键开始整理"));
		_startAll->setText(Zh("全部账号一起整理"));
	}
	if (_tab == 0) {
		rebuildCleanupList();
	} else {
		rebuildBotList();
	}
	syncScopeButtons();
}

} // namespace Ayu::AccountCleaner
