#include "ayu/features/account_cleaner/cleaner_panel.h"

#include "ayu/features/account_cleaner/cleaner_config.h"
#include "ayu/features/account_cleaner/cleaner_engine.h"
#include "ayu/features/account_cleaner/cleaner_layout.h"
#include "ayu/features/account_cleaner/cleaner_parse.h"
#include "ayu/features/account_cleaner/cleaner_registry.h"
#include "data/data_user.h"
#include "core/application.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "styles/style_ayu_styles.h"
#include "styles/style_boxes.h"
#include "styles/style_widgets.h"
#include "ui/painter.h"
#include "ui/ui_utility.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/checkbox.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "ui/widgets/scroll_area.h"
#include "ui/wrap/vertical_layout.h"

#include <QtGui/QClipboard>
#include <QtGui/QGuiApplication>

namespace Ayu::AccountCleaner {
namespace {

[[nodiscard]] QString ProtectBadge(ProtectReason reason) {
	switch (reason) {
	case ProtectReason::Creator: return Zh("所有者·不删");
	case ProtectReason::Official: return Zh("官方·保留");
	case ProtectReason::FollowTarget: return Zh("目标名单");
	case ProtectReason::Self: return Zh("自己·保留");
	case ProtectReason::None: break;
	}
	return QString();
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
	refreshAccount();
	refresh();
}

Panel::~Panel() = default;

void Panel::paintEvent(QPaintEvent *e) {
	auto p = QPainter(this);
	p.fillRect(e->rect(), st::windowBg);
	p.fillRect(0, 0, st::lineWidth, height(), st::shadowFg);
}

void Panel::resizeEvent(QResizeEvent *e) {
	updateGeometry();
}

void Panel::setup() {
	resize(PanelWidth(), height());

	_header.create(this);
	_tabs.create(this);
	_scroll.create(this, st::defaultScrollArea);
	_footer.create(this);

	const auto title = Ui::CreateChild<Ui::FlatLabel>(
		_header.data(),
		rpl::single(Zh("账号整理工具箱")),
		st::accountCleanerTitle);
	title->move(st::accountCleanerPad, st::accountCleanerPad);

	const auto account = Ui::CreateChild<Ui::FlatLabel>(
		_header.data(),
		rpl::single(QString()),
		st::accountCleanerMeta);
	account->setObjectName(u"accountLabel"_q);
	account->move(st::accountCleanerPad, st::accountCleanerPad + title->height() + 4);

	const auto summary = Ui::CreateChild<Ui::FlatLabel>(
		_header.data(),
		rpl::single(QString()),
		st::accountCleanerMeta);
	summary->setObjectName(u"runSummary"_q);
	summary->move(st::accountCleanerPad, st::accountCleanerPad + title->height() + 24);

	const auto stopAll = Ui::CreateChild<Ui::RoundButton>(
		_header.data(),
		rpl::single(Zh("全部停止")),
		st::accountCleanerGhostButton);
	stopAll->setObjectName(u"btnStopAll"_q);
	stopAll->setClickedCallback([] {
		Registry::Instance().stopAll();
	});

	const auto close = Ui::CreateChild<Ui::RoundButton>(
		_header.data(),
		rpl::single(u"×"_q),
		st::accountCleanerGhostButton);
	close->setClickedCallback([] {
		SetPanelOpen(false);
	});

	const auto tabCleanup = Ui::CreateChild<Ui::RoundButton>(
		_tabs.data(),
		rpl::single(Zh("账号整理")),
		st::accountCleanerTabActive);
	const auto tabBots = Ui::CreateChild<Ui::RoundButton>(
		_tabs.data(),
		rpl::single(Zh("机器人测活")),
		st::accountCleanerTab);
	tabCleanup->setClickedCallback([=] { showTab(0); });
	tabBots->setClickedCallback([=] { showTab(1); });

	const auto inner = _scroll->setOwnedWidget(
		object_ptr<Ui::RpWidget>(_scroll.data()));
	_cleanupPage.create(inner);
	_botPage.create(inner);
	_cleanupPage->show();
	_botPage->hide();

	const auto &cfg = engine().config();

	const auto scanTitle = Ui::CreateChild<Ui::FlatLabel>(
		_cleanupPage.data(),
		rpl::single(Zh("清理无用群 / 频道 / 对话")),
		st::accountCleanerSection);
	scanTitle->setObjectName(u"cleanerScanTitle"_q);

	const auto stats = Ui::CreateChild<Ui::FlatLabel>(
		_cleanupPage.data(),
		rpl::single(Zh("全部对话 0    待清理 0    受保护跳过 0")),
		st::accountCleanerMeta);
	stats->setObjectName(u"cleanerStats"_q);

	const auto list = Ui::CreateChild<Ui::VerticalLayout>(_cleanupPage.data());
	list->setObjectName(u"cleanerList"_q);

	const auto followTitle = Ui::CreateChild<Ui::FlatLabel>(
		_cleanupPage.data(),
		rpl::single(Zh("关注咱们的群、频道与机器人")),
		st::accountCleanerSection);
	followTitle->setObjectName(u"cleanerFollowTitle"_q);

	const auto follow = Ui::CreateChild<Ui::InputField>(
		_cleanupPage.data(),
		st::accountCleanerMultiInput,
		Ui::InputField::Mode::MultiLine,
		rpl::single(Zh("每行一条：@用户名、公开链接、私密邀请链接，以及 ?start= 参数")));
	follow->setObjectName(u"cleanerFollow"_q);
	follow->setText(cfg.followTargets);

	const auto hints = Ui::CreateChild<Ui::FlatLabel>(
		_cleanupPage.data(),
		rpl::single(QString()),
		st::accountCleanerMeta);
	hints->setObjectName(u"cleanerHints"_q);

	const auto folderTitle = Ui::CreateChild<Ui::FlatLabel>(
		_cleanupPage.data(),
		rpl::single(Zh("按群、频道、机器人分文件夹")),
		st::accountCleanerSection);
	folderTitle->setObjectName(u"cleanerFolderTitle"_q);

	const auto folderRow = Ui::CreateChild<Ui::RpWidget>(_cleanupPage.data());
	folderRow->setObjectName(u"cleanerFolderRow"_q);
	const auto groupFolder = Ui::CreateChild<Ui::InputField>(
		folderRow,
		st::defaultInputField,
		Ui::InputField::Mode::SingleLine,
		rpl::single(Zh("群")));
	groupFolder->setObjectName(u"cleanerGroupFolder"_q);
	groupFolder->setText(cfg.groupFolderName);
	const auto channelFolder = Ui::CreateChild<Ui::InputField>(
		folderRow,
		st::defaultInputField,
		Ui::InputField::Mode::SingleLine,
		rpl::single(Zh("频道")));
	channelFolder->setObjectName(u"cleanerChannelFolder"_q);
	channelFolder->setText(cfg.channelFolderName);
	const auto botFolder = Ui::CreateChild<Ui::InputField>(
		folderRow,
		st::defaultInputField,
		Ui::InputField::Mode::SingleLine,
		rpl::single(Zh("机器人")));
	botFolder->setObjectName(u"cleanerBotFolder"_q);
	botFolder->setText(cfg.botFolderName);

	const auto autoFolder = Ui::CreateChild<Ui::Checkbox>(
		_cleanupPage.data(),
		Zh("按 群/频道/机器人 自动分 3 个文件夹"),
		cfg.autoFolder,
		st::defaultCheckbox);
	autoFolder->setObjectName(u"cleanerAutoFolder"_q);

	const auto autoArchive = Ui::CreateChild<Ui::Checkbox>(
		_cleanupPage.data(),
		Zh("关注后自动归档"),
		cfg.autoArchive,
		st::defaultCheckbox);
	autoArchive->setObjectName(u"cleanerAutoArchive"_q);

	follow->changes() | rpl::on_next([=] {
		persistFromUi();
		rebuildParseHints();
	}, _lifetime);
	groupFolder->changes() | rpl::on_next([=] { persistFromUi(); }, _lifetime);
	channelFolder->changes() | rpl::on_next([=] { persistFromUi(); }, _lifetime);
	botFolder->changes() | rpl::on_next([=] { persistFromUi(); }, _lifetime);
	autoFolder->checkedChanges() | rpl::on_next([=](bool) {
		persistFromUi();
	}, _lifetime);
	autoArchive->checkedChanges() | rpl::on_next([=](bool) {
		persistFromUi();
	}, _lifetime);

	const auto scopeAll = Ui::CreateChild<Ui::RoundButton>(
		_botPage.data(),
		rpl::single(Zh("当前号全部机器人")),
		st::accountCleanerTabActive);
	const auto scopeTargets = Ui::CreateChild<Ui::RoundButton>(
		_botPage.data(),
		rpl::single(Zh("仅目标名单")),
		st::accountCleanerTab);
	const auto scopeFolder = Ui::CreateChild<Ui::RoundButton>(
		_botPage.data(),
		rpl::single(Zh("指定文件夹内")),
		st::accountCleanerTab);
	scopeAll->setObjectName(u"scopeAll"_q);
	scopeTargets->setObjectName(u"scopeTargets"_q);
	scopeFolder->setObjectName(u"scopeFolder"_q);
	scopeAll->setClickedCallback([=] {
		if (!_engine || Registry::Instance().find(_session) != _engine) {
			return;
		}
		engine().config().botScope = BotScope::AllBots;
		persistFromUi();
	});
	scopeTargets->setClickedCallback([=] {
		if (!_engine || Registry::Instance().find(_session) != _engine) {
			return;
		}
		engine().config().botScope = BotScope::TargetList;
		persistFromUi();
	});
	scopeFolder->setClickedCallback([=] {
		if (!_engine || Registry::Instance().find(_session) != _engine) {
			return;
		}
		engine().config().botScope = BotScope::Folder;
		persistFromUi();
	});

	const auto keyword = Ui::CreateChild<Ui::InputField>(
		_botPage.data(),
		st::defaultInputField,
		Ui::InputField::Mode::SingleLine,
		rpl::single(Zh("测试")));
	keyword->setObjectName(u"botKeyword"_q);
	keyword->setText(cfg.botKeyword);

	const auto timeout = Ui::CreateChild<Ui::InputField>(
		_botPage.data(),
		st::defaultInputField,
		Ui::InputField::Mode::SingleLine,
		rpl::single(Zh("等待回复超时")));
	timeout->setObjectName(u"botTimeout"_q);
	timeout->setText(QString::number(cfg.botTimeoutSec));

	const auto interval = Ui::CreateChild<Ui::InputField>(
		_botPage.data(),
		st::defaultInputField,
		Ui::InputField::Mode::SingleLine,
		rpl::single(Zh("发送间隔")));
	interval->setObjectName(u"botInterval"_q);
	interval->setText(QString::number(cfg.botIntervalSec));

	keyword->changes() | rpl::on_next([=] { persistFromUi(); }, _lifetime);
	timeout->changes() | rpl::on_next([=] { persistFromUi(); }, _lifetime);
	interval->changes() | rpl::on_next([=] { persistFromUi(); }, _lifetime);

	const auto botStats = Ui::CreateChild<Ui::FlatLabel>(
		_botPage.data(),
		rpl::single(Zh("已测机器人 0    在线正常 0    无回复或异常 0")),
		st::accountCleanerMeta);
	botStats->setObjectName(u"botStats"_q);

	const auto botList = Ui::CreateChild<Ui::VerticalLayout>(_botPage.data());
	botList->setObjectName(u"botList"_q);

	const auto status = Ui::CreateChild<Ui::FlatLabel>(
		_footer.data(),
		rpl::single(Zh("就绪：可先扫描预览，再一键开始整理")),
		st::accountCleanerMeta);
	status->setObjectName(u"cleanerStatus"_q);

	const auto preview = Ui::CreateChild<Ui::RoundButton>(
		_footer.data(),
		rpl::single(Zh("仅扫描预览")),
		st::accountCleanerGhostButton);
	preview->setObjectName(u"btnPreview"_q);
	preview->setClickedCallback([=] {
		if (!_engine || Registry::Instance().find(_session) != _engine) {
			return;
		}
		persistFromUi();
		engine().scan(true);
	});

	const auto start = Ui::CreateChild<Ui::RoundButton>(
		_footer.data(),
		rpl::single(Zh("一键开始整理")),
		st::accountCleanerPrimaryButton);
	start->setObjectName(u"btnStart"_q);
	start->setClickedCallback([=] {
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

	const auto startAll = Ui::CreateChild<Ui::RoundButton>(
		_footer.data(),
		rpl::single(Zh("全部账号一起整理")),
		st::accountCleanerGhostButton);
	startAll->setObjectName(u"btnStartAll"_q);
	startAll->setClickedCallback([=] {
		persistFromUi();
		if (_tab == 1) {
			Registry::Instance().startAllBotCheck();
		} else {
			Registry::Instance().startAllCleanup();
		}
	});

	const auto copyFailed = Ui::CreateChild<Ui::RoundButton>(
		_footer.data(),
		rpl::single(Zh("复制异常名单")),
		st::accountCleanerGhostButton);
	copyFailed->setObjectName(u"btnCopy"_q);
	copyFailed->setClickedCallback([=] {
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

	_header->resize(PanelWidth(), st::accountCleanerHeaderHeight);
	_tabs->resize(PanelWidth(), st::accountCleanerTabHeight);
	close->moveToRight(st::accountCleanerPad, st::accountCleanerPad);
	stopAll->moveToRight(st::accountCleanerPad, 52);
	tabCleanup->move(st::accountCleanerPad, 6);
	tabBots->move(st::accountCleanerPad + tabCleanup->width() + 8, 6);

	rebuildParseHints();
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

void Panel::refreshAccount() {
	const auto user = _session->user();
	if (const auto account = _header->findChild<Ui::FlatLabel*>(u"accountLabel"_q)) {
		account->setText(Zh("当前号：@%1  ·  ID %2")
			.arg(user->username().isEmpty() ? user->name() : user->username())
			.arg(QString::number(user->id.value)));
	}
	if (const auto summary = _header->findChild<Ui::FlatLabel*>(u"runSummary"_q)) {
		summary->setText(Zh("运行中账号: %1/%2")
			.arg(Registry::Instance().runningCount())
			.arg(Registry::Instance().loggedInCount()));
	}
}

void Panel::persistFromUi() {
	if (!_engine || Registry::Instance().find(_session) != _engine) {
		return;
	}
	auto &cfg = engine().config();
	if (const auto follow = _cleanupPage->findChild<Ui::InputField*>(u"cleanerFollow"_q)) {
		cfg.followTargets = follow->getLastText();
	}
	const auto readFolderName = [&](const QString &objectName, const QString &fallback) {
		if (const auto field = _cleanupPage->findChild<Ui::InputField*>(objectName)) {
			const auto value = field->getLastText().trimmed();
			return value.isEmpty() ? fallback : value;
		}
		return fallback;
	};
	cfg.groupFolderName = readFolderName(u"cleanerGroupFolder"_q, Zh("群"));
	cfg.channelFolderName = readFolderName(u"cleanerChannelFolder"_q, Zh("频道"));
	cfg.botFolderName = readFolderName(u"cleanerBotFolder"_q, Zh("机器人"));
	if (const auto autoFolder = _cleanupPage->findChild<Ui::Checkbox*>(u"cleanerAutoFolder"_q)) {
		cfg.autoFolder = autoFolder->checked();
	}
	if (const auto autoArchive = _cleanupPage->findChild<Ui::Checkbox*>(u"cleanerAutoArchive"_q)) {
		cfg.autoArchive = autoArchive->checked();
	}
	if (const auto keyword = _botPage->findChild<Ui::InputField*>(u"botKeyword"_q)) {
		cfg.botKeyword = keyword->getLastText();
	}
	if (const auto timeout = _botPage->findChild<Ui::InputField*>(u"botTimeout"_q)) {
		cfg.botTimeoutSec = std::max(1, timeout->getLastText().toInt());
	}
	if (const auto interval = _botPage->findChild<Ui::InputField*>(u"botInterval"_q)) {
		cfg.botIntervalSec = std::max(0.3, interval->getLastText().toDouble());
	}
	engine().persist();
	for (const auto &[index, account] : Core::App().domain().accounts()) {
		if (!account->sessionExists()) {
			continue;
		}
		Registry::Instance().engine(&account->session()).applySharedConfig(cfg);
	}
}

void Panel::rebuildParseHints() {
	const auto hints = _cleanupPage->findChild<Ui::FlatLabel*>(u"cleanerHints"_q);
	const auto follow = _cleanupPage->findChild<Ui::InputField*>(u"cleanerFollow"_q);
	if (!hints || !follow) {
		return;
	}
	auto lines = QStringList();
	for (const auto &target : ParseTargetList(follow->getLastText())) {
		lines.push_back(target.raw + u"  ·  "_q + target.badge);
	}
	hints->setText(lines.isEmpty()
		? Zh("每行一条：自动识别 @用户名、公开链接、私密邀请链接，以及 ?start= 参数")
		: lines.join(QChar('\n')));
}

void Panel::rebuildCleanupList() {
	const auto list = _cleanupPage->findChild<Ui::VerticalLayout*>(u"cleanerList"_q);
	if (!list) {
		return;
	}
	list->clear();
	for (const auto &item : engine().scanItems()) {
		const auto row = list->add(object_ptr<Ui::RpWidget>(list));
		row->resize(PanelWidth() - 2 * st::accountCleanerPad, st::accountCleanerRowHeight);
		if (item.protect == ProtectReason::None) {
			const auto check = Ui::CreateChild<Ui::Checkbox>(
				row,
				item.title + u"  "_q + item.subtitle,
				item.checked,
				st::defaultCheckbox);
			check->move(0, 6);
			check->checkedChanges() | rpl::on_next([=, id = item.peerId](bool checked) {
				engine().setItemChecked(id, checked);
			}, row->lifetime());
		} else {
			const auto label = Ui::CreateChild<Ui::FlatLabel>(
				row,
				rpl::single(item.title + u"  "_q + item.subtitle
					+ u"  "_q + ProtectBadge(item.protect)),
				st::accountCleanerMeta);
			label->move(0, 8);
		}
	}
}

void Panel::rebuildBotList() {
	const auto list = _botPage->findChild<Ui::VerticalLayout*>(u"botList"_q);
	if (!list) {
		return;
	}
	list->clear();
	for (const auto &item : engine().botResults()) {
		const auto row = list->add(object_ptr<Ui::RpWidget>(list));
		row->resize(PanelWidth() - 2 * st::accountCleanerPad, st::accountCleanerRowHeight);
		const auto label = Ui::CreateChild<Ui::FlatLabel>(
			row,
			rpl::single(item.title
				+ (item.username.isEmpty() ? QString() : (u"  @"_q + item.username))
				+ u"    "_q + item.badge),
			st::accountCleanerMeta);
		label->move(0, 8);
	}
}

void Panel::showTab(int tab) {
	_tab = tab;
	_cleanupPage->setVisible(tab == 0);
	_botPage->setVisible(tab == 1);
	updateGeometry();
	refresh();
}

void Panel::refresh() {
	if (!_engine || Registry::Instance().find(_session) != _engine) {
		return;
	}
	refreshAccount();
	if (const auto stats = _cleanupPage->findChild<Ui::FlatLabel*>(u"cleanerStats"_q)) {
		stats->setText(Zh("全部对话 %1    待清理 %2    受保护跳过 %3")
			.arg(engine().totalDialogs())
			.arg(engine().pendingCleanup())
			.arg(engine().protectedCount()));
	}
	if (const auto botStats = _botPage->findChild<Ui::FlatLabel*>(u"botStats"_q)) {
		botStats->setText(Zh("已测机器人 %1    在线正常 %2    无回复或异常 %3")
			.arg(engine().botsTested())
			.arg(engine().botsOnline())
			.arg(engine().botsFailed()));
	}
	if (const auto status = _footer->findChild<Ui::FlatLabel*>(u"cleanerStatus"_q)) {
		status->setText(engine().status().isEmpty()
			? Zh("就绪：可先扫描预览，再一键开始整理")
			: engine().status());
	}
	if (const auto start = _footer->findChild<Ui::RoundButton*>(u"btnStart"_q)) {
		if (_tab == 1) {
			start->setText(rpl::single(
				engine().running() ? Zh("停止") : Zh("一键发送测活")));
		} else {
			start->setText(rpl::single(
				engine().running() ? Zh("停止") : Zh("一键开始整理")));
		}
	}
	if (const auto startAll = _footer->findChild<Ui::RoundButton*>(u"btnStartAll"_q)) {
		startAll->setText(rpl::single((_tab == 1)
			? Zh("全部账号一起测活")
			: Zh("全部账号一起整理")));
	}
	if (_tab == 0) {
		rebuildCleanupList();
	} else {
		rebuildBotList();
	}
	updateGeometry();
}

void Panel::updateGeometry() {
	const auto w = width();
	const auto headerH = st::accountCleanerHeaderHeight;
	const auto tabH = st::accountCleanerTabHeight;
	const auto footerH = st::accountCleanerFooterHeight;
	_header->setGeometry(0, 0, w, headerH);
	_tabs->setGeometry(0, headerH, w, tabH);
	_footer->setGeometry(0, height() - footerH, w, footerH);
	_scroll->setGeometry(0, headerH + tabH, w, height() - headerH - tabH - footerH);

	const auto innerW = w;
	const auto pad = st::accountCleanerPad;
	auto y = 8;
	const auto place = [&](QWidget *widget, int height) {
		if (!widget) {
			return;
		}
		widget->setGeometry(pad, y, innerW - 2 * pad, height);
		y += height + 8;
	};

	if (_tab == 0) {
		place(_cleanupPage->findChild<Ui::FlatLabel*>(u"cleanerScanTitle"_q), 22);
		place(_cleanupPage->findChild<Ui::FlatLabel*>(u"cleanerStats"_q), 22);
		if (const auto list = _cleanupPage->findChild<Ui::VerticalLayout*>(u"cleanerList"_q)) {
			const auto listH = std::max(
				st::accountCleanerRowHeight,
				list->count() * st::accountCleanerRowHeight);
			place(list, listH);
		}
		place(_cleanupPage->findChild<Ui::FlatLabel*>(u"cleanerFollowTitle"_q), 22);
		if (const auto follow = _cleanupPage->findChild<Ui::InputField*>(u"cleanerFollow"_q)) {
			place(follow, st::accountCleanerFollowHeight);
		}
		if (const auto hints = _cleanupPage->findChild<Ui::FlatLabel*>(u"cleanerHints"_q)) {
			hints->resizeToWidth(innerW - 2 * pad);
			place(hints, std::max(36, hints->height()));
		}
		place(_cleanupPage->findChild<Ui::FlatLabel*>(u"cleanerFolderTitle"_q), 22);
		if (const auto row = _cleanupPage->findChild<Ui::RpWidget*>(u"cleanerFolderRow"_q)) {
			const auto gap = st::accountCleanerFolderGap;
			const auto rowW = innerW - 2 * pad;
			const auto fieldW = (rowW - 2 * gap) / 3;
			const auto group = row->findChild<Ui::InputField*>(u"cleanerGroupFolder"_q);
			const auto fieldH = group
				? group->height()
				: st::accountCleanerFolderRowHeight;
			place(row, fieldH);
			if (group) {
				group->setGeometry(0, 0, fieldW, fieldH);
			}
			if (const auto channel = row->findChild<Ui::InputField*>(u"cleanerChannelFolder"_q)) {
				channel->setGeometry(fieldW + gap, 0, fieldW, fieldH);
			}
			if (const auto bot = row->findChild<Ui::InputField*>(u"cleanerBotFolder"_q)) {
				bot->setGeometry(2 * (fieldW + gap), 0, fieldW, fieldH);
			}
		}
		if (const auto autoFolder = _cleanupPage->findChild<Ui::Checkbox*>(u"cleanerAutoFolder"_q)) {
			place(autoFolder, autoFolder->height());
		}
		if (const auto autoArchive = _cleanupPage->findChild<Ui::Checkbox*>(u"cleanerAutoArchive"_q)) {
			place(autoArchive, autoArchive->height());
		}
		_cleanupPage->setGeometry(0, 0, innerW, y + 8);
		if (const auto inner = _scroll->widget()) {
			inner->resize(innerW, y + 8);
		}
	} else {
		if (const auto all = _botPage->findChild<Ui::RoundButton*>(u"scopeAll"_q)) {
			all->move(pad, 8);
		}
		if (const auto targets = _botPage->findChild<Ui::RoundButton*>(u"scopeTargets"_q)) {
			targets->move(pad + 130, 8);
		}
		if (const auto folder = _botPage->findChild<Ui::RoundButton*>(u"scopeFolder"_q)) {
			folder->move(pad + 230, 8);
		}
		y = 48;
		place(_botPage->findChild<Ui::InputField*>(u"botKeyword"_q), 36);
		place(_botPage->findChild<Ui::InputField*>(u"botTimeout"_q), 36);
		place(_botPage->findChild<Ui::InputField*>(u"botInterval"_q), 36);
		place(_botPage->findChild<Ui::FlatLabel*>(u"botStats"_q), 22);
		if (const auto list = _botPage->findChild<Ui::VerticalLayout*>(u"botList"_q)) {
			const auto listH = std::max(
				st::accountCleanerRowHeight,
				list->count() * st::accountCleanerRowHeight);
			place(list, listH);
		}
		_botPage->setGeometry(0, 0, innerW, y + 8);
		if (const auto inner = _scroll->widget()) {
			inner->resize(innerW, y + 8);
		}
	}

	if (const auto status = _footer->findChild<Ui::FlatLabel*>(u"cleanerStatus"_q)) {
		status->setGeometry(pad, 6, w - 2 * pad, 32);
	}
	const auto preview = _footer->findChild<Ui::RoundButton*>(u"btnPreview"_q);
	const auto start = _footer->findChild<Ui::RoundButton*>(u"btnStart"_q);
	const auto copy = _footer->findChild<Ui::RoundButton*>(u"btnCopy"_q);
	const auto startAll = _footer->findChild<Ui::RoundButton*>(u"btnStartAll"_q);
	if (preview && start && copy && startAll) {
		preview->setVisible(_tab == 0);
		copy->setVisible(_tab == 1);
		const auto by = 40;
		if (_tab == 0) {
			preview->move(pad, by);
			start->move(w - pad - start->width(), by);
		} else {
			copy->move(pad, by);
			start->move(w - pad - start->width(), by);
		}
		startAll->move(pad, 80);
	}
	if (const auto stopAll = _header->findChild<Ui::RoundButton*>(u"btnStopAll"_q)) {
		stopAll->setVisible(Registry::Instance().runningCount() > 0);
		stopAll->moveToRight(st::accountCleanerPad, 52);
	}
}

} // namespace Ayu::AccountCleaner
