// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/account_cleaner/cleaner_panel.h"

#include "ayu/features/account_cleaner/cleaner_config.h"
#include "ayu/features/account_cleaner/cleaner_engine.h"
#include "ayu/features/account_cleaner/cleaner_parse.h"
#include "ayu/features/account_cleaner/cleaner_registry.h"
#include "core/application.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"

#include <QtCore/QSignalBlocker>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QFrame>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QPlainTextEdit>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QSizePolicy>
#include <QtWidgets/QStyle>
#include <QtWidgets/QVBoxLayout>

namespace Ayu::AccountCleaner {
namespace {

[[nodiscard]] QString PanelStyle() {
	return QString::fromUtf8(
		"QWidget#cleanerRoot { background: transparent; color: #1c3328; }"
		"QFrame#card { background-color: rgba(255, 255, 255, 245); border: 1px solid rgba(25, 95, 115, 26); border-radius: 12px; }"
		"QWidget#cleanerFooter { background-color: rgba(255, 255, 255, 245); border: 1px solid rgba(25, 95, 115, 26); border-radius: 12px; }"
		"QLabel#section { font-size: 13px; font-weight: 600; color: #1c3328; }"
		"QLabel#muted, QLabel#hint { color: #6d7f74; }"
		"QLabel#hint { font-size: 11px; }"
		"QPushButton#primary { background: #2e7d5a; color: white; border: none; border-radius: 8px; padding: 8px 12px; font-weight: 600; }"
		"QPushButton#stop { background: #b42318; color: white; border: none; border-radius: 8px; padding: 8px 12px; font-weight: 600; }"
		"QPushButton#ghost { background: #ffffff; color: #2e7d5a; border: 1px solid #d6e0da; border-radius: 8px; padding: 8px 12px; }"
		"QPlainTextEdit, QLineEdit { background: white; border: 1px solid #d6e0da; border-radius: 8px; padding: 4px; color: #1c3328; }"
		"QCheckBox { color: #1c3328; spacing: 6px; }"
		"QScrollArea { background: transparent; border: none; }"
		"QLabel#chipAll { background: #eef2f0; color: #6d7f74; border-radius: 8px; padding: 4px 8px; }"
		"QLabel#chipOk { background: #e7f3ec; color: #2e7d5a; border-radius: 8px; padding: 4px 8px; }"
		"QLabel#chipBad { background: #fde8e6; color: #b42318; border-radius: 8px; padding: 4px 8px; }");
}

[[nodiscard]] QString ProtectBadge(ProtectReason reason) {
	switch (reason) {
	case ProtectReason::Creator: return Zh("所有者群/频道不删");
	case ProtectReason::Official: return Zh("官方通知 777000");
	case ProtectReason::FollowTarget: return Zh("跳过下方目标");
	case ProtectReason::Self: return Zh("自己·保护");
	case ProtectReason::None: break;
	}
	return QString();
}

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
	Registry::Instance().start();
	setup();
}

Engine &Panel::engine() const {
	return *_engine;
}

void Panel::setSession(not_null<Main::Session*> session) {
	if (_session == session && _engine) {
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
	refresh();
}

Panel::~Panel() = default;

void Panel::paintEvent(QPaintEvent *e) {
	QWidget::paintEvent(e);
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
	chip->setWordWrap(true);
	return chip;
}

void Panel::setup() {
	setObjectName(u"cleanerRoot"_q);
	setStyleSheet(PanelStyle());
	setAttribute(Qt::WA_StyledBackground, true);
	setAttribute(Qt::WA_TranslucentBackground);
	setAutoFillBackground(false);

	const auto root = new QVBoxLayout(this);
	root->setContentsMargins(0, 0, 0, 0);
	root->setSpacing(8);

	const auto scroll = new QScrollArea(this);
	scroll->setWidgetResizable(true);
	scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	scroll->setFrameShape(QFrame::NoFrame);
	scroll->setAttribute(Qt::WA_TranslucentBackground);
	scroll->viewport()->setAutoFillBackground(false);
	scroll->viewport()->setAttribute(Qt::WA_TranslucentBackground);
	scroll->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
	const auto scrollBody = new QWidget(scroll);
	scrollBody->setObjectName(u"cleanerRoot"_q);
	scrollBody->setAttribute(Qt::WA_TranslucentBackground);
	scrollBody->setAutoFillBackground(false);
	const auto scrollLayout = new QVBoxLayout(scrollBody);
	scrollLayout->setContentsMargins(0, 0, 0, 0);
	scrollLayout->setSpacing(8);

	const auto scanCard = makeCard(scrollBody);
	auto *scanLayout = qobject_cast<QVBoxLayout*>(scanCard->layout());
	auto *scanTitle = new QLabel(Zh("1 · 清理无用群 / 频道 / 对话"), scanCard);
	scanTitle->setObjectName(u"section"_q);
	scanLayout->addWidget(scanTitle);
	const auto stats = new QHBoxLayout();
	_statAll = makeChip(scanCard, Zh("全部对话 0"), u"chipAll"_q);
	_statPending = makeChip(scanCard, Zh("待清理 0"), u"chipOk"_q);
	_statProtected = makeChip(scanCard, Zh("受保护跳过 0"), u"chipOk"_q);
	stats->addWidget(_statAll, 1);
	stats->addWidget(_statPending, 1);
	stats->addWidget(_statProtected, 1);
	scanLayout->addLayout(stats);
	const auto badges = new QHBoxLayout();
	badges->addWidget(makeChip(scanCard, Zh("所有者群/频道不删"), u"chipOk"_q));
	badges->addWidget(makeChip(scanCard, Zh("官方通知 777000"), u"chipOk"_q));
	badges->addWidget(makeChip(scanCard, Zh("跳过下方目标"), u"chipOk"_q));
	scanLayout->addLayout(badges);
	const auto previewScroll = new QScrollArea(scanCard);
	previewScroll->setWidgetResizable(true);
	previewScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	previewScroll->setMinimumHeight(140);
	previewScroll->setMaximumHeight(180);
	previewScroll->viewport()->setAutoFillBackground(false);
	const auto previewBody = new QWidget(previewScroll);
	_cleanupList = new QVBoxLayout(previewBody);
	_cleanupList->setContentsMargins(0, 0, 0, 0);
	_cleanupList->setSpacing(4);
	_cleanupList->addStretch();
	previewScroll->setWidget(previewBody);
	scanLayout->addWidget(previewScroll);
	_localOnly = new QCheckBox(Zh("仅本地删除（不退群）"), scanCard);
	_clearCache = new QCheckBox(Zh("清理后自动清缓存"), scanCard);
	_keepRemarks = new QCheckBox(Zh("保留账号备注"), scanCard);
	_keepRemarks->setChecked(true);
	scanLayout->addWidget(_localOnly);
	scanLayout->addWidget(_clearCache);
	scanLayout->addWidget(_keepRemarks);
	scrollLayout->addWidget(scanCard);

	const auto followCard = makeCard(scrollBody);
	auto *followLayout = qobject_cast<QVBoxLayout*>(followCard->layout());
	auto *followTitle = new QLabel(Zh("2 · 关注咱们的频道与机器人"), followCard);
	followTitle->setObjectName(u"section"_q);
	followLayout->addWidget(followTitle);
	_follow = new QPlainTextEdit(followCard);
	_follow->setPlaceholderText(Zh(
		"每行一条：@用户名、公开链接、私密邀请链接 t.me/+...，以及 ?start= 机器人链接"));
	_follow->setMinimumHeight(96);
	followLayout->addWidget(_follow);
	_parsed = makeChip(followCard, Zh("已识别：群 0 · 频道 0 · 机器人 0"), u"chipOk"_q);
	followLayout->addWidget(_parsed, 0, Qt::AlignLeft);
	scrollLayout->addWidget(followCard);

	const auto folderCard = makeCard(scrollBody);
	auto *folderLayout = qobject_cast<QVBoxLayout*>(folderCard->layout());
	auto *folderTitle = new QLabel(Zh("3 · 归入统一分组文件夹 & 原生分类"), folderCard);
	folderTitle->setObjectName(u"section"_q);
	folderLayout->addWidget(folderTitle);
	_folderName = new QLineEdit(folderCard);
	_folderName->setPlaceholderText(Zh("目标文件夹名称，没有则新建"));
	folderLayout->addWidget(_folderName);
	_folderOn = new QCheckBox(Zh("按原生聊天类型归入文件夹"), folderCard);
	_archiveOn = new QCheckBox(Zh("归档未使用的对话"), folderCard);
	_folderOn->setChecked(true);
	_archiveOn->setChecked(true);
	folderLayout->addWidget(_folderOn);
	folderLayout->addWidget(_archiveOn);
	folderLayout->addWidget(Hint(
		folderCard,
		Zh("会创建或更新群组、频道、机器人三个原生分类文件夹，并把未使用对话归档。")));
	scrollLayout->addWidget(folderCard);
	scroll->setWidget(scrollBody);
	root->addWidget(scroll, 1);

	const auto footer = new QWidget(this);
	footer->setObjectName(u"cleanerFooter"_q);
	const auto footerLayout = new QVBoxLayout(footer);
	footerLayout->setContentsMargins(10, 8, 10, 8);
	footerLayout->setSpacing(8);
	_status = new QLabel(Zh("就绪：可先扫描预览，再一键开始整理。操作间隔会自动放慢，避免频繁限制。"), footer);
	_status->setObjectName(u"hint"_q);
	_status->setWordWrap(true);
	footerLayout->addWidget(_status);

	const auto actions = new QHBoxLayout();
	_preview = new QPushButton(Zh("仅扫描预览"), footer);
	_start = new QPushButton(Zh("▶ 一键开始整理"), footer);
	_preview->setObjectName(u"ghost"_q);
	_start->setObjectName(u"primary"_q);
	actions->addWidget(_preview, 1);
	actions->addWidget(_start, 1);
	footerLayout->addLayout(actions);
	root->addWidget(footer, 0);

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
	connect(_folderName, &QLineEdit::textChanged, this, persist);
	connect(_folderOn, &QCheckBox::toggled, this, persist);
	connect(_archiveOn, &QCheckBox::toggled, this, persist);
	connect(_localOnly, &QCheckBox::toggled, this, persist);
	connect(_clearCache, &QCheckBox::toggled, this, persist);
	connect(_keepRemarks, &QCheckBox::toggled, this, persist);
	connect(_preview, &QPushButton::clicked, this, [=] { scanPreview(); });
	connect(_start, &QPushButton::clicked, this, [=] {
		if (!_engine || Registry::Instance().find(_session) != _engine) {
			return;
		}
		persistFromUi();
		if (engine().running()) {
			engine().stop();
			return;
		}
		engine().startCleanup();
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
	refresh();
}

void Panel::scanPreview() {
	if (!_engine || Registry::Instance().find(_session) != _engine) {
		return;
	}
	persistFromUi();
	engine().scan(true);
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
	_folderName->setText(cfg.groupFolderName);
	_folderOn->setChecked(cfg.groupFolderEnabled
		|| cfg.channelFolderEnabled
		|| cfg.botFolderEnabled);
	_archiveOn->setChecked(cfg.groupArchiveEnabled
		|| cfg.channelArchiveEnabled
		|| cfg.botArchiveEnabled);
	_localOnly->setChecked(cfg.localOnlyDelete);
	_clearCache->setChecked(cfg.clearCacheAfter);
	_keepRemarks->setChecked(cfg.keepRemarks);
	_loadingFields = false;
	rebuildParseHints();
}

void Panel::persistFromUi() {
	if (!_engine || Registry::Instance().find(_session) != _engine) {
		return;
	}
	auto &cfg = engine().config();
	cfg.followTargets = _follow->toPlainText();
	const auto folder = _folderName->text().trimmed();
	cfg.groupFolderName = folder.isEmpty() ? Zh("群组") : folder;
	cfg.channelFolderName = folder.isEmpty() ? Zh("频道") : folder;
	cfg.botFolderName = folder.isEmpty() ? Zh("机器人") : folder;
	cfg.groupFolderEnabled = _folderOn->isChecked();
	cfg.channelFolderEnabled = _folderOn->isChecked();
	cfg.botFolderEnabled = _folderOn->isChecked();
	cfg.groupArchiveEnabled = _archiveOn->isChecked();
	cfg.channelArchiveEnabled = _archiveOn->isChecked();
	cfg.botArchiveEnabled = _archiveOn->isChecked();
	cfg.autoFolder = _folderOn->isChecked();
	cfg.autoArchive = _archiveOn->isChecked();
	cfg.localOnlyDelete = _localOnly->isChecked();
	cfg.clearCacheAfter = _clearCache->isChecked();
	cfg.keepRemarks = _keepRemarks->isChecked();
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
			layout->addWidget(new QLabel(item.title, row), 1);
		}
		layout->addWidget(makeChip(
			row,
			item.protect == ProtectReason::None
				? Zh("将清理")
				: ProtectBadge(item.protect),
			item.protect == ProtectReason::None ? u"chipBad"_q : u"chipOk"_q));
		_cleanupList->insertWidget(_cleanupList->count() - 1, row);
	}
}

void Panel::refresh() {
	if (!_engine || Registry::Instance().find(_session) != _engine) {
		return;
	}
	_statAll->setText(Zh("全部对话 %1").arg(engine().totalDialogs()));
	_statPending->setText(Zh("待清理 %1").arg(engine().pendingCleanup()));
	_statProtected->setText(Zh("受保护跳过 %1").arg(engine().protectedCount()));
	_status->setText(engine().status().isEmpty()
		? Zh("就绪：可先扫描预览，再一键开始整理。操作间隔会自动放慢，避免频繁限制。")
		: engine().status());
	const auto running = engine().running();
	_start->setObjectName(running ? u"stop"_q : u"primary"_q);
	_start->style()->unpolish(_start);
	_start->style()->polish(_start);
	_start->setText(running ? Zh("停止") : Zh("▶ 一键开始整理"));
	rebuildCleanupList();
}

} // namespace Ayu::AccountCleaner
