// This file is part of AyuGram Desktop.
#include "ayu/mile/mile_panel.h"

#include "ayu/mile/mile_bot.h"

#include "data/data_changes.h"
#include "data/data_channel.h"
#include "data/data_chat.h"
#include "data/data_document.h"
#include "data/data_file_origin.h"
#include "data/data_photo.h"
#include "data/data_photo_media.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "history/history_item.h"
#include "main/main_session.h"
#include "settings.h"
#include "styles/style_ayu_styles.h"
#include "styles/style_boxes.h"
#include "styles/style_info.h"
#include "styles/style_layers.h"
#include "styles/style_settings.h"
#include "styles/style_widgets.h"
#include "styles/style_window.h"
#include "ui/chat/attach/attach_prepare.h"
#include "ui/grouped_layout.h"
#include "ui/painter.h"
#include "media/clip/media_clip_reader.h"
#include "ui/vertical_list.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/checkbox.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "window/window_session_controller.h"

#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonObject>
#include <QtCore/QPointer>
#include <QtCore/QUrl>
#include <QtGui/QDesktopServices>
#include <QtGui/QDragEnterEvent>
#include <QtGui/QDropEvent>
#include <QtGui/QImage>
#include <QtGui/QImageReader>
#include <QtGui/QCursor>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainterPath>
#include <QtWidgets/QFileDialog>

#include <algorithm>
#include <memory>
#include <array>
#include <variant>

#include <QtCore/QTimer>

namespace Mile {
namespace {

enum class Page {
	Home,
	Bind,
	BotAdmins,
	BotRights,
	Log,
	PrivateHub,
	Start,
	AutoReply,
	Service,
	Broadcast,
	PrivateCommands,
	Verify,
	Welcome,
	Members,
	Admins,
	Tags,
	Punish,
	Speech,
	Filters,
	Schedule,
	Cold,
	Rules,
	GroupCommands,
	Stats,
	PointRules,
	Levels,
	Play,
	Buy,
	Ledger,
	Archives,
	Push,
	Templates,
	BackendLink,
	CloneCreate,
};

struct Host {
	QPointer<Panel> panel;
	not_null<Window::SessionController*> controller;
	PeerData *peer = nullptr;
	GroupConfig *config = nullptr;
	not_null<Ui::VerticalLayout*> inner;
	std::function<void()> save;
	std::function<void()> refresh;
	std::function<void(int)> openPage;
	std::function<void()> startOneClickLink;
	std::function<void()> syncBackend;
	base::unique_qptr<Ui::PopupMenu> *menu = nullptr;
	int *memberTab = nullptr;

};

using HostPtr = std::shared_ptr<Host>;

QString MembersText(not_null<PeerData*> peer) {
	auto count = 0;
	if (const auto channel = peer->asChannel()) {
		count = channel->membersCount();
	} else if (const auto chat = peer->asChat()) {
		count = std::max(chat->count, 0);
	}
	auto text = QString::number(count);
	for (auto i = int(text.size()) - 3; i > 0; i -= 3) {
		text.insert(i, QLatin1Char(','));
	}
	return text + u" 位成员"_q;
}

QString PageTitle(Page page) {
	switch (page) {
	case Page::Bind: return u"关联 / 克隆机器人"_q;
	case Page::BackendLink: return u"手动关联弥勒后台"_q;
	case Page::CloneCreate: return u"新建克隆机器人"_q;
	case Page::BotAdmins: return u"机器人管理员"_q;
	case Page::BotRights: return u"机器人群/频道权限"_q;
	case Page::Log: return u"机器人操作记录"_q;
	case Page::PrivateHub: return u"私信管理"_q;
	case Page::Start: return u"机器人 Start 消息"_q;
	case Page::AutoReply: return u"机器人自动回复"_q;
	case Page::Service: return u"机器人客服组"_q;
	case Page::Broadcast: return u"主动消息"_q;
	case Page::PrivateCommands: return u"私聊命令"_q;
	case Page::Verify: return u"入群验证"_q;
	case Page::Welcome: return u"进群欢迎"_q;
	case Page::Members: return u"成员管理"_q;
	case Page::Admins: return u"群组管理员列表"_q;
	case Page::Tags: return u"成员标签"_q;
	case Page::Punish: return u"处罚中心"_q;
	case Page::Speech: return u"发言限制"_q;
	case Page::Filters: return u"过滤管理"_q;
	case Page::Schedule: return u"广告轮播 / 定时消息"_q;
	case Page::Cold: return u"冷场提醒"_q;
	case Page::Rules: return u"自动规则"_q;
	case Page::GroupCommands: return u"群组命令"_q;
	case Page::Stats: return u"统计报表"_q;
	case Page::Push: return u"推送记录"_q;
	case Page::PointRules: return u"积分规则"_q;
	case Page::Levels: return u"积分等级"_q;
	case Page::Play: return u"积分玩法"_q;
	case Page::Buy: return u"购买积分"_q;
	case Page::Ledger: return u"积分台账"_q;
	case Page::Archives: return u"档案模板 / 老师上下榜"_q;
	case Page::Templates: return u"已有内容模板"_q;
	case Page::Home: return QString();
	}
	return QString();
}

void AddNote(not_null<Ui::VerticalLayout*> inner, const QString &text) {
	inner->add(
		object_ptr<Ui::FlatLabel>(
			inner,
			rpl::single(text),
			st::boxDividerLabel),
		st::boxRowPadding);
}

not_null<Ui::InputField*> AddLine(
		not_null<Ui::VerticalLayout*> inner,
		const QString &placeholder,
		const QString &value) {
	return inner->add(
		object_ptr<Ui::InputField>(
			inner,
			st::defaultInputField,
			rpl::single(placeholder),
			value),
		st::boxRowPadding);
}

not_null<Ui::InputField*> AddText(
		not_null<Ui::VerticalLayout*> inner,
		const QString &placeholder,
		const QString &value) {
	const auto field = inner->add(
		object_ptr<Ui::InputField>(
			inner,
			st::defaultInputField,
			Ui::InputField::Mode::MultiLine,
			rpl::single(placeholder),
			value),
		st::boxRowPadding);
	field->setMinimumHeight(st::mileFieldHeight);
	return field;
}

not_null<Ui::SettingsButton*> AddToggle(
		not_null<Ui::VerticalLayout*> inner,
		const QString &title,
		bool *flag) {
	const auto value = inner->lifetime().make_state<rpl::variable<bool>>(*flag);
	const auto button = inner->add(object_ptr<Ui::SettingsButton>(
		inner,
		rpl::single(title),
		st::settingsButtonNoIcon));
	button->toggleOn(value->value());
	button->setClickedCallback([=] {
		*flag = !*flag;
		*value = *flag;
	});
	return button;
}

not_null<Ui::RoundButton*> AddPrimary(
		not_null<Ui::VerticalLayout*> inner,
		const QString &title,
		std::function<void()> handler) {
	const auto button = inner->add(
		object_ptr<Ui::RoundButton>(
			inner,
			rpl::single(title),
			st::defaultActiveButton),
		st::boxRowPadding);
	button->setFullWidth(
		st::columnMinimalWidthThird
			- st::boxRowPadding.left()
			- st::boxRowPadding.right());
	button->setClickedCallback(std::move(handler));
	return button;
}

void AddNav(
		not_null<Ui::VerticalLayout*> inner,
		const QString &title,
		std::function<void()> handler) {
	const auto button = inner->add(object_ptr<Ui::SettingsButton>(
		inner,
		rpl::single(title),
		st::settingsButtonNoIcon));
	button->setClickedCallback(std::move(handler));
}

void AddChoice(
		const HostPtr &host,
		const QString &title,
		QString *value,
		const std::vector<std::pair<QString, QString>> &options) {
	const auto label = [&] {
		for (const auto &option : options) {
			if (option.first == *value) {
				return option.second;
			}
		}
		return options.empty() ? QString() : options.front().second;
	}();
	const auto button = host->inner->add(object_ptr<Ui::SettingsButton>(
		host->inner,
		rpl::single(title + u" · "_q + label),
		st::settingsButtonNoIcon));
	button->setClickedCallback([=] {
		if (!host->menu) {
			return;
		}
		*host->menu = base::make_unique_q<Ui::PopupMenu>(
			button,
			st::popupMenuWithIcons);
		for (const auto &option : options) {
			(*host->menu)->addAction(option.second, [=] {
				*value = option.first;
				host->refresh();
			});
		}
		(*host->menu)->popup(button->mapToGlobal(
			QPoint(0, button->height())));
	});
}

void EditNamed(
		const HostPtr &host,
		std::vector<NamedText> *rows,
		const QString &nameHolder,
		const QString &textHolder) {
	auto index = 0;
	for (const auto &row : *rows) {
		const auto caption = row.text.isEmpty()
			? row.name
			: (row.name + u" → "_q + row.text);
		AddNav(host->inner, caption, [=] {
			if (index >= 0 && index < int(rows->size())) {
				rows->erase(rows->begin() + index);
				host->refresh();
			}
		});
		++index;
	}
	const auto name = AddLine(host->inner, nameHolder, QString());
	const auto text = textHolder.isEmpty()
		? nullptr
		: AddLine(host->inner, textHolder, QString()).get();
	AddPrimary(host->inner, u"添加"_q, [=] {
		const auto title = name->getLastText().trimmed();
		if (title.isEmpty()) {
			return;
		}
		rows->push_back({
			.name = title,
			.text = text ? text->getLastText().trimmed() : QString(),
			.enabled = true,
		});
		host->refresh();
	});
	AddNote(host->inner, u"点一条即可删除。"_q);
}

void EditButtons(
		const HostPtr &host,
		std::vector<TextButton> *rows,
		const QString &textHolder,
		const QString &urlHolder) {
	auto index = 0;
	for (const auto &row : *rows) {
		const auto caption = row.url.isEmpty()
			? row.text
			: (row.text + u" → "_q + row.url);
		AddNav(host->inner, caption, [=] {
			if (index >= 0 && index < int(rows->size())) {
				rows->erase(rows->begin() + index);
				host->refresh();
			}
		});
		++index;
	}
	const auto text = AddLine(host->inner, textHolder, QString());
	const auto url = urlHolder.isEmpty()
		? nullptr
		: AddLine(host->inner, urlHolder, QString()).get();
	AddPrimary(host->inner, u"添加"_q, [=] {
		const auto title = text->getLastText().trimmed();
		if (title.isEmpty()) {
			return;
		}
		rows->push_back({
			.text = title,
			.url = url ? url->getLastText().trimmed() : QString(),
		});
		host->refresh();
	});
	AddNote(host->inner, u"点一条即可删除。"_q);
}

bool EnsurePeer(const HostPtr &host) {
	if (host->peer) {
		return true;
	}
	host->controller->showToast(u"先打开一个群，再点管理按钮"_q);
	return false;
}

QString EffectiveBotToken(const HostPtr &host) {
	if (!host || !host->panel) {
		return {};
	}
	if (host->peer) {
		if (const auto bot = Store::Get(&host->controller->session())
				.selectedSendAsBot(PeerKey(host->peer))) {
			if (!bot->token.trimmed().isEmpty()) {
				return bot->token.trimmed();
			}
		}
	}
	if (host->config && !host->config->token.trimmed().isEmpty()) {
		return host->config->token.trimmed();
	}
	return {};
}

bool EnsureBound(const HostPtr &host) {
	if (!EnsurePeer(host)) {
		return false;
	}
	if (!EffectiveBotToken(host).isEmpty()) {
		return true;
	}
	host->controller->showToast(u"请先在左下角「以哪个身份发送消息」绑定本群机器人"_q);
	return false;
}

class GreenActionButton final : public Ui::AbstractButton {
public:
	GreenActionButton(
		QWidget *parent,
		const QString &label,
		bool primary,
		bool danger = false)
	: AbstractButton(parent)
	, _label(label)
	, _primary(primary)
	, _danger(danger) {
		resize(width(), 38);
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		Painter p(this);
		p.setRenderHint(QPainter::Antialiasing, true);
		const auto r = rect().adjusted(1, 1, -1, -1);
		if (_primary) {
			p.setPen(Qt::NoPen);
			p.setBrush(isOver() ? QColor(0x15, 0x80, 0x3D) : QColor(0x16, 0xA3, 0x4A));
			p.drawRoundedRect(r, 10, 10);
			p.setPen(Qt::white);
		} else if (_danger) {
			p.setPen(QPen(QColor(0xFC, 0xA5, 0xA5), 1));
			p.setBrush(isOver() ? QColor(0xFE, 0xE2, 0xE2) : QColor(0xFF, 0xFF, 0xFF));
			p.drawRoundedRect(r, 10, 10);
			p.setPen(QColor(0xDC, 0x26, 0x26));
		} else {
			p.setPen(QPen(QColor(0xD1, 0xD5, 0xDB), 1));
			p.setBrush(isOver() ? QColor(0xF3, 0xF4, 0xF6) : QColor(0xFF, 0xFF, 0xFF));
			p.drawRoundedRect(r, 10, 10);
			p.setPen(QColor(0x1F, 0x29, 0x37));
		}
		p.setFont(st::semiboldFont);
		p.drawText(r, Qt::AlignCenter, _label);
	}

private:
	QString _label;
	bool _primary = true;
	bool _danger = false;

};

class HostedStatusStrip final : public Ui::AbstractButton {
public:
	HostedStatusStrip(
		QWidget *parent,
		const QString &title,
		const QString &subtitle,
		const QString &pillText,
		bool active)
	: AbstractButton(parent)
	, _title(title)
	, _subtitle(subtitle)
	, _pillText(pillText)
	, _active(active) {
		resize(width(), 58);
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		Painter p(this);
		p.setRenderHint(QPainter::Antialiasing, true);
		const auto card = rect().adjusted(12, 4, -12, -4);
		p.setPen(Qt::NoPen);
		p.setBrush(isOver() ? QColor(0xF8, 0xFA, 0xFC) : QColor(0xFF, 0xFF, 0xFF));
		p.drawRoundedRect(card, 12, 12);

		const auto avSize = 34;
		const auto avX = card.left() + 10;
		const auto avY = card.top() + (card.height() - avSize) / 2;
		p.setBrush(_active ? QColor(0xF5, 0x9E, 0x0B) : QColor(0x9C, 0xA3, 0xAF));
		p.drawEllipse(avX, avY, avSize, avSize);
		p.setPen(Qt::white);
		p.setFont(st::semiboldFont);
		const auto initial = _title.trimmed().isEmpty() ? u"弥"_q : _title.trimmed().left(1);
		p.drawText(QRect(avX, avY, avSize, avSize), Qt::AlignCenter, initial);

		const auto pillW = std::max(46, st::semiboldFont->width(_pillText) + 18);
		const auto pillH = 26;
		const auto pillRect = QRect(
			card.right() - 10 - pillW,
			card.top() + (card.height() - pillH) / 2,
			pillW,
			pillH);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(0xD1, 0xFA, 0xE5));
		p.drawRoundedRect(pillRect, 13, 13);
		p.setPen(QColor(0x16, 0xA3, 0x4A));
		p.setFont(st::semiboldFont);
		p.drawText(pillRect, Qt::AlignCenter, _pillText);

		const auto tx = avX + avSize + 10;
		const auto tw = std::max(0, pillRect.left() - tx - 8);
		p.setPen(QColor(0x11, 0x18, 0x27));
		p.setFont(st::semiboldFont);
		p.drawText(
			QRect(tx, card.top() + 8, tw, 18),
			Qt::AlignLeft | Qt::AlignVCenter,
			st::semiboldFont->elided(_title, tw));
		p.setPen(_active ? QColor(0x16, 0xA3, 0x4A) : QColor(0x6B, 0x72, 0x80));
		p.setFont(st::normalFont);
		p.drawText(
			QRect(tx, card.top() + 27, tw, 16),
			Qt::AlignLeft | Qt::AlignVCenter,
			st::normalFont->elided(_subtitle, tw));
	}

private:
	QString _title;
	QString _subtitle;
	QString _pillText;
	bool _active = true;

};

class BotSwitchRow final : public Ui::AbstractButton {
public:
	BotSwitchRow(
		QWidget *parent,
		const QString &name,
		const QString &badge,
		const QString &sub,
		const QString &actionLabel,
		bool isCurrent,
		bool isMain,
		bool isDanger = false)
	: AbstractButton(parent)
	, _name(name)
	, _badge(badge)
	, _sub(sub)
	, _actionLabel(actionLabel)
	, _isCurrent(isCurrent)
	, _isMain(isMain)
	, _isDanger(isDanger) {
		resize(width(), 60);
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		Painter p(this);
		p.setRenderHint(QPainter::Antialiasing, true);
		const auto card = rect().adjusted(12, 3, -12, -3);
		p.setPen(Qt::NoPen);
		p.setBrush(isOver() ? QColor(0xF8, 0xFA, 0xFC) : QColor(0xFF, 0xFF, 0xFF));
		p.drawRoundedRect(card, 12, 12);

		const auto avSize = 36;
		const auto avX = card.left() + 10;
		const auto avY = card.top() + (card.height() - avSize) / 2;
		p.setBrush(_isMain ? QColor(0xF5, 0x9E, 0x0B) : QColor(0x64, 0x74, 0x8B));
		p.drawEllipse(avX, avY, avSize, avSize);
		p.setPen(Qt::white);
		p.setFont(st::semiboldFont);
		const auto ch = _name.trimmed().isEmpty() ? u"机"_q : _name.trimmed().left(1);
		p.drawText(QRect(avX, avY, avSize, avSize), Qt::AlignCenter, ch);

		const auto btnW = std::max(54, st::semiboldFont->width(_actionLabel) + 20);
		const auto btnH = 28;
		const auto btnRect = QRect(
			card.right() - 10 - btnW,
			card.top() + (card.height() - btnH) / 2,
			btnW,
			btnH);
		if (_isCurrent) {
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(0xD1, 0xFA, 0xE5));
			p.drawRoundedRect(btnRect, 14, 14);
			p.setPen(QColor(0x16, 0xA3, 0x4A));
		} else if (_isDanger) {
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(0xFE, 0xE2, 0xE2));
			p.drawRoundedRect(btnRect, 14, 14);
			p.setPen(QColor(0xDC, 0x26, 0x26));
		} else {
			p.setPen(QPen(QColor(0x16, 0xA3, 0x4A), 1));
			p.setBrush(QColor(0xFF, 0xFF, 0xFF));
			p.drawRoundedRect(btnRect, 14, 14);
			p.setPen(QColor(0x16, 0xA3, 0x4A));
		}
		p.setFont(st::semiboldFont);
		p.drawText(btnRect, Qt::AlignCenter, _actionLabel);

		const auto tx = avX + avSize + 10;
		const auto maxW = std::max(0, btnRect.left() - tx - 8);
		const auto badgeW = _badge.isEmpty() ? 0 : (st::normalFont->width(_badge) + 12);
		const auto nameW = std::min(st::semiboldFont->width(_name), std::max(0, maxW - badgeW - 6));
		p.setPen(QColor(0x11, 0x18, 0x27));
		p.setFont(st::semiboldFont);
		p.drawText(
			QRect(tx, card.top() + 8, nameW, 18),
			Qt::AlignLeft | Qt::AlignVCenter,
			st::semiboldFont->elided(_name, nameW));
		if (!_badge.isEmpty() && nameW + badgeW + 4 <= maxW) {
			const auto br = QRect(tx + nameW + 6, card.top() + 9, badgeW, 17);
			p.setPen(Qt::NoPen);
			p.setBrush(_isMain ? QColor(0xD1, 0xFA, 0xE5) : QColor(0xE5, 0xE7, 0xEB));
			p.drawRoundedRect(br, 8, 8);
			p.setPen(_isMain ? QColor(0x16, 0xA3, 0x4A) : QColor(0x4B, 0x55, 0x63));
			p.setFont(st::normalFont);
			p.drawText(br, Qt::AlignCenter, _badge);
		}
		p.setPen(QColor(0x6B, 0x72, 0x80));
		p.setFont(st::normalFont);
		p.drawText(
			QRect(tx, card.top() + 29, maxW, 16),
			Qt::AlignLeft | Qt::AlignVCenter,
			st::normalFont->elided(_sub, maxW));
	}

private:
	QString _name;
	QString _badge;
	QString _sub;
	QString _actionLabel;
	bool _isCurrent = false;
	bool _isMain = false;
	bool _isDanger = false;

};

std::optional<BackendBot> ResolveCurrentHostedBot(
		const BackendConfig &backend,
		const GroupConfig &config) {
	if (!backend.linked) {
		return std::nullopt;
	}
	// 1. Explicit hostedBotId on this group
	if (config.hostedLinked && !config.hostedBotId.isEmpty()) {
		for (const auto &b : backend.bots) {
			if (b.id == config.hostedBotId) {
				return b;
			}
		}
	}
	// 2. Auto-match from backend.groups by Telegram chatId
	if (!config.chatId.isEmpty()) {
		for (const auto &g : backend.groups) {
			if (g.chatId == config.chatId && !g.botId.isEmpty()) {
				for (const auto &b : backend.bots) {
					if (b.id == g.botId) {
						return b;
					}
				}
				return BackendBot{
					.id = g.botId,
					.name = g.botName.isEmpty() ? u"弥勒托管机器人"_q : g.botName,
					.username = g.botUsername,
					.status = u"active"_q,
				};
			}
		}
	}
	// 3. Fallback to main bot if present
	for (const auto &b : backend.bots) {
		if (b.isMain && b.status != u"disabled"_q) {
			return b;
		}
	}
	if (!backend.bots.empty()) {
		return backend.bots.front();
	}
	return std::nullopt;
}

void FillBind(const HostPtr &host) {
	auto &store = Store::Get(&host->controller->session());
	const auto backend = store.backend();
	const auto matched = ResolveCurrentHostedBot(backend, *host->config);

	host->inner->add(
		object_ptr<Ui::FlatLabel>(
			host->inner,
			rpl::single(u"当前群托管机器人"_q),
			st::boxDividerLabel),
		QMargins(14, 12, 14, 4));

	if (backend.linked && matched) {
		const auto name = matched->name.isEmpty() ? u"弥勒主机器人"_q : matched->name;
		const auto user = matched->username.isEmpty()
			? QString()
			: (u"@"_q + matched->username);
		host->inner->add(object_ptr<HostedStatusStrip>(
			host->inner,
			name + (user.isEmpty() ? QString() : (u" "_q + user)),
			u"● 弥勒服务器运行中 · 24h 在线 · 实时同步"_q,
			u"同步"_q,
			true))->setClickedCallback([=] {
			if (host->syncBackend) {
				host->syncBackend();
			}
		});
		const auto syncBtn = host->inner->add(
			object_ptr<GreenActionButton>(host->inner, u"立即同步"_q, true),
			QMargins(14, 6, 14, 4));
		syncBtn->setClickedCallback([=] {
			if (host->syncBackend) {
				host->syncBackend();
			}
		});
		const auto unlinkGroup = host->inner->add(
			object_ptr<GreenActionButton>(host->inner, u"解除本群关联"_q, false),
			QMargins(14, 4, 14, 8));
		unlinkGroup->setClickedCallback([=] {
			host->config->hostedLinked = false;
			host->config->hostedBotId.clear();
			host->config->hostedGroupId.clear();
			host->config->hostedBotName.clear();
			host->config->hostedBotUsername.clear();
			host->save();
			host->refresh();
		});
	} else {
		AddNote(
			host->inner,
			backend.linked
				? u"当前群尚未匹配到弥勒托管机器人，可在下方一键切换或新建克隆。"_q
				: u"尚未关联弥勒助手后台。关联后即可共享网页后台数据并 24 小时由服务器运行机器人。"_q);
		if (!backend.linked) {
			const auto linkBtn = host->inner->add(
				object_ptr<GreenActionButton>(host->inner, u"关联弥勒助手后台"_q, true),
				QMargins(14, 4, 14, 8));
			linkBtn->setClickedCallback([=] {
				if (host->openPage) {
					host->openPage(int(Page::BackendLink));
				}
			});
		}
	}

	if (backend.linked) {
		host->inner->add(
			object_ptr<Ui::FlatLabel>(
				host->inner,
				rpl::single(u"可切换的机器人（按账号权限）"_q),
				st::boxDividerLabel),
			QMargins(14, 10, 14, 4));
		for (const auto &b : backend.bots) {
			if (b.status == u"disabled"_q) {
				continue;
			}
			const auto isCurrent = matched && (matched->id == b.id);
			const auto badge = b.isMain ? u"主机器人"_q : u"克隆"_q;
			auto sub = b.username.isEmpty() ? QString() : (u"@"_q + b.username);
			if (!b.isMain) {
				if (!sub.isEmpty()) sub += u" · "_q;
				sub += u"运行中 · 管 %1 个群"_q.arg(b.groupCount);
			}
			const auto row = host->inner->add(object_ptr<BotSwitchRow>(
				host->inner,
				b.name.isEmpty() ? u"弥勒机器人"_q : b.name,
				badge,
				sub,
				isCurrent ? u"当前使用"_q : u"切换"_q,
				isCurrent,
				b.isMain));
			if (!isCurrent) {
				row->setClickedCallback([=] {
					if (!EnsurePeer(host)) {
						return;
					}
					const auto chatId = BotChatId(host->peer);
					auto existingGroupId = host->config->hostedGroupId;
					if (existingGroupId.isEmpty()) {
						for (const auto &g : backend.groups) {
							if (g.chatId == chatId) {
								existingGroupId = g.id;
								break;
							}
						}
					}
					host->controller->showToast(u"正在切换本群托管机器人…"_q);
					BackendClient::BindGroupBot(
						backend.baseUrl,
						backend.sessionCookie,
						backend.csrfToken,
						existingGroupId,
						chatId,
						host->peer->name(),
						b.id,
						[=](QString gid, QString err) {
							if (!host->panel) {
								return;
							}
							if (!err.isEmpty()) {
								host->controller->showToast(u"切换失败："_q + err);
								return;
							}
							host->config->hostedLinked = true;
							host->config->hostedBotId = b.id;
							host->config->hostedGroupId = gid;
							host->config->hostedBotName = b.name;
							host->config->hostedBotUsername = b.username;
							if (!b.token.isEmpty()) {
								host->config->token = b.token;
								host->config->bound = true;
								host->config->botName = b.name;
								host->config->botUsername = b.username;
							}
							host->save();
							host->controller->showToast(u"已切换为 "_q + b.name);
							if (host->syncBackend) {
								host->syncBackend();
							} else {
								host->refresh();
							}
						});
				});
			}
		}
		const auto createBtn = host->inner->add(
			object_ptr<GreenActionButton>(host->inner, u"+ 新建克隆机器人"_q, true),
			QMargins(14, 10, 14, 4));
		createBtn->setClickedCallback([=] {
			if (host->openPage) {
				host->openPage(int(Page::CloneCreate));
			}
		});
		AddNote(host->inner, u"克隆主登录时，仅显示自己名下的克隆机器人与群"_q);
	}

	// Local token / backend account settings fallback
	host->inner->add(
		object_ptr<Ui::FlatLabel>(
			host->inner,
			rpl::single(u"本地 Token 绑定（可选 · 用于直接以机器人发言）"_q),
			st::boxDividerLabel),
		QMargins(14, 12, 14, 4));
	const auto bound = host->config->bound && !host->config->token.isEmpty();
	const auto token = AddLine(
		host->inner,
		u"粘贴 BotFather 发给你的 Token"_q,
		bound ? host->config->token : QString());
	AddPrimary(host->inner, u"保存本地 Token"_q, [=] {
		if (!EnsurePeer(host)) {
			return;
		}
		const auto value = token->getLastText().trimmed();
		if (!value.contains(QLatin1Char(':'))) {
			host->controller->showToast(u"Token 格式不对"_q);
			return;
		}
		host->controller->showToast(u"正在验证 Token"_q);
		Runtime::Call(
			value,
			u"getMe"_q,
			QJsonObject(),
			[=](QJsonObject result, QString error) {
				if (!host->panel) {
					return;
				}
				if (!error.isEmpty()) {
					host->controller->showToast(error);
					return;
				}
				host->config->token = value;
				host->config->bound = true;
				host->config->botName = result.value(u"first_name"_q).toString();
				host->config->botUsername = result.value(u"username"_q).toString();
				host->config->botUserId = qint64(result.value(u"id"_q).toDouble());
				host->save();
				host->refresh();
			});
	});
	const auto cfgBtn = host->inner->add(
		object_ptr<GreenActionButton>(
			host->inner,
			backend.linked ? u"弥勒后台账号与地址设置"_q : u"手动填入后台地址与密钥"_q,
			false),
		QMargins(14, 6, 14, 12));
	cfgBtn->setClickedCallback([=] {
		if (host->openPage) {
			host->openPage(int(Page::BackendLink));
		}
	});
}

void FillCloneCreate(const HostPtr &host) {
	auto &store = Store::Get(&host->controller->session());
	const auto backend = store.backend();
	const auto self = host->controller->session().user();

	AddNote(
		host->inner,
		u"提交后由弥勒服务器接管运行，不占用本机资源；拉进群后在左侧点开群即可直接管理。"_q);

	host->inner->add(
		object_ptr<Ui::FlatLabel>(
			host->inner,
			rpl::single(u"克隆备注名称（选填）"_q),
			st::boxDividerLabel),
		QMargins(14, 8, 14, 0));
	const auto noteField = AddLine(host->inner, u"例如：大同专用助手"_q, {});

	host->inner->add(
		object_ptr<Ui::FlatLabel>(
			host->inner,
			rpl::single(u"Bot Token"_q),
			st::boxDividerLabel),
		QMargins(14, 8, 14, 0));
	const auto tokenField = AddLine(host->inner, u"从 @BotFather 获取后粘贴到这里"_q, {});

	host->inner->add(
		object_ptr<Ui::FlatLabel>(
			host->inner,
			rpl::single(u"归属管理员"_q),
			st::boxDividerLabel),
		QMargins(14, 8, 14, 0));
	const auto ownerText = (backend.adminName.isEmpty() ? self->name() : backend.adminName)
		+ u" · ID "_q
		+ QString::number(backend.adminTelegramId ? backend.adminTelegramId : qint64(host->controller->session().userId().bare))
		+ u"（随弥勒后台权限隔离）"_q;
	AddLine(host->inner, u"归属管理员"_q, ownerText)->setDisabled(true);

	const auto autoLink = host->inner->lifetime().make_state<bool>(true);
	const auto groupLabel = host->peer
		? (u"创建后自动关联到当前群（"_q + host->peer->name() + u"）"_q)
		: u"创建后自动关联到当前群"_q;
	AddToggle(host->inner, groupLabel, autoLink);

	const auto submit = host->inner->add(
		object_ptr<GreenActionButton>(host->inner, u"提交到弥勒后台并启动"_q, true),
		QMargins(14, 10, 14, 8));
	submit->setClickedCallback([=] {
		const auto tok = tokenField->getLastText().trimmed();
		if (!tok.contains(QLatin1Char(':'))) {
			host->controller->showToast(u"请输入正确的 Bot Token"_q);
			return;
		}
		if (!backend.linked) {
			host->controller->showToast(u"请先关联弥勒助手后台"_q);
			return;
		}
		const auto note = noteField->getLastText().trimmed();
		host->controller->showToast(u"正在验证并提交到弥勒后台…"_q);
		Runtime::Call(
			tok,
			u"getMe"_q,
			QJsonObject(),
			[=](QJsonObject me, QString meErr) {
				if (!host->panel) {
					return;
				}
				if (!meErr.isEmpty()) {
					host->controller->showToast(u"Token 校验失败："_q + meErr);
					return;
				}
				const auto botName = note.isEmpty()
					? me.value(u"first_name"_q).toString()
					: note;
				const auto botUsername = me.value(u"username"_q).toString();
				const auto botUserId = qint64(me.value(u"id"_q).toDouble());
				BackendClient::CreateCloneBot(
					backend.baseUrl,
					backend.sessionCookie,
					backend.csrfToken,
					botName,
					tok,
					[=](QString botId, QString err) {
						if (!host->panel) {
							return;
						}
						if (!err.isEmpty()) {
							host->controller->showToast(u"提交失败："_q + err);
							return;
						}
						auto &st = Store::Get(&host->controller->session());
						auto bcfg = st.backend();
						bcfg.bots.push_back(BackendBot{
							.id = botId,
							.name = botName,
							.username = botUsername,
							.status = u"active"_q,
							.isMain = false,
							.groupCount = (*autoLink && host->peer) ? 1 : 0,
							.token = tok,
							.botUserId = botUserId,
						});
						st.setBackend(bcfg);
						if (*autoLink && host->peer && !botId.isEmpty()) {
							const auto chatId = BotChatId(host->peer);
							BackendClient::BindGroupBot(
								bcfg.baseUrl,
								bcfg.sessionCookie,
								bcfg.csrfToken,
								host->config->hostedGroupId,
								chatId,
								host->peer->name(),
								botId,
								[=](QString gid, QString) {
									host->config->hostedLinked = true;
									host->config->hostedBotId = botId;
									host->config->hostedGroupId = gid;
									host->config->hostedBotName = botName;
									host->config->hostedBotUsername = botUsername;
									host->config->token = tok;
									host->config->bound = true;
									host->config->botName = botName;
									host->config->botUsername = botUsername;
									host->config->botUserId = botUserId;
									host->save();
									host->controller->showToast(u"克隆机器人已提交并关联本群"_q);
									if (host->openPage) {
										host->openPage(int(Page::Bind));
									}
								});
						} else {
							host->controller->showToast(u"克隆机器人已提交到弥勒后台"_q);
							if (host->openPage) {
								host->openPage(int(Page::Bind));
							}
						}
					});
			});
	});

	// Existing hosted clones with Stop Hosting button
	auto hasClones = false;
	for (const auto &b : backend.bots) {
		if (!b.isMain && b.status != u"disabled"_q) {
			if (!hasClones) {
				hasClones = true;
				host->inner->add(
					object_ptr<Ui::FlatLabel>(
						host->inner,
						rpl::single(u"已托管克隆"_q),
						st::boxDividerLabel),
					QMargins(14, 12, 14, 4));
			}
			const auto sub = u"● 服务器运行中 · 已管 %1 群"_q.arg(b.groupCount);
			const auto row = host->inner->add(object_ptr<BotSwitchRow>(
				host->inner,
				b.name + (b.username.isEmpty() ? QString() : (u" @"_q + b.username)),
				QString(),
				sub,
				u"停止托管"_q,
				false,
				false,
				true));
			row->setClickedCallback([=] {
				host->controller->showToast(u"正在停止托管…"_q);
				BackendClient::DisableCloneBot(
					backend.baseUrl,
					backend.sessionCookie,
					backend.csrfToken,
					b.id,
					[=](QString err) {
						if (!err.isEmpty()) {
							host->controller->showToast(u"停止失败："_q + err);
							return;
						}
						host->controller->showToast(u"已停止托管 "_q + b.name);
						if (host->syncBackend) {
							host->syncBackend();
						} else {
							host->refresh();
						}
					});
			});
		}
	}
}

void FillBackendLink(const HostPtr &host) {
	auto &store = Store::Get(&host->controller->session());
	const auto backend = store.backend();

	AddNote(
		host->inner,
		u"填写弥勒助手后台地址后，可用后台账号密码登录，或直接粘贴浏览器中的 qun_session 会话密钥关联。"_q);

	host->inner->add(
		object_ptr<Ui::FlatLabel>(
			host->inner,
			rpl::single(u"弥勒后台地址"_q),
			st::boxDividerLabel),
		QMargins(14, 6, 14, 0));
	const auto urlField = AddLine(
		host->inner,
		u"https://app.mile2026.top"_q,
		backend.baseUrl.isEmpty() ? u"https://app.mile2026.top"_q : backend.baseUrl);

	host->inner->add(
		object_ptr<Ui::FlatLabel>(
			host->inner,
			rpl::single(u"方式一：后台邮箱与密码登录"_q),
			st::boxDividerLabel),
		QMargins(14, 12, 14, 0));
	const auto emailField = AddLine(host->inner, u"管理员邮箱"_q, backend.manualKey);
	const auto passField = AddLine(host->inner, u"管理员密码"_q, {});
	const auto loginBtn = host->inner->add(
		object_ptr<GreenActionButton>(host->inner, u"登录并关联弥勒后台"_q, true),
		QMargins(14, 8, 14, 4));
	loginBtn->setClickedCallback([=] {
		const auto url = urlField->getLastText().trimmed();
		const auto email = emailField->getLastText().trimmed();
		const auto pass = passField->getLastText();
		if (email.isEmpty() || pass.isEmpty()) {
			host->controller->showToast(u"请填写邮箱和密码"_q);
			return;
		}
		host->controller->showToast(u"正在登录弥勒后台…"_q);
		BackendClient::LoginWithPassword(
			url,
			email,
			pass,
			[=](QString cookie, QString csrf, QJsonObject admin, QString err) {
				if (!host->panel) {
					return;
				}
				if (!err.isEmpty()) {
					host->controller->showToast(u"登录失败："_q + err);
					return;
				}
				auto &st = Store::Get(&host->controller->session());
				auto cfg = st.backend();
				cfg.linked = true;
				cfg.baseUrl = url.isEmpty() ? u"https://app.mile2026.top"_q : url;
				cfg.sessionCookie = cookie;
				cfg.csrfToken = csrf;
				cfg.manualKey = email;
				cfg.adminName = admin.value(u"displayName"_q).toString();
				cfg.adminRole = admin.value(u"role"_q).toString();
				cfg.adminTelegramId = admin.value(u"telegramUserId"_q).toString().toLongLong();
				st.setBackend(cfg);
				host->controller->showToast(u"已关联弥勒后台"_q);
				if (host->syncBackend) {
					host->syncBackend();
				}
				if (host->openPage) {
					host->openPage(int(Page::Home));
				}
			});
	});

	host->inner->add(
		object_ptr<Ui::FlatLabel>(
			host->inner,
			rpl::single(u"方式二：会话密钥（qun_session）直连"_q),
			st::boxDividerLabel),
		QMargins(14, 12, 14, 0));
	const auto keyField = AddLine(
		host->inner,
		u"粘贴 qun_session 值或完整 Cookie"_q,
		backend.sessionCookie);
	const auto keyBtn = host->inner->add(
		object_ptr<GreenActionButton>(host->inner, u"验证密钥并关联"_q, false),
		QMargins(14, 8, 14, 4));
	keyBtn->setClickedCallback([=] {
		const auto url = urlField->getLastText().trimmed();
		const auto key = keyField->getLastText().trimmed();
		if (key.isEmpty()) {
			host->controller->showToast(u"请输入会话密钥"_q);
			return;
		}
		host->controller->showToast(u"正在验证弥勒后台会话…"_q);
		BackendClient::VerifySession(
			url,
			key,
			[=](QString csrf, QJsonObject admin, QString err) {
				if (!host->panel) {
					return;
				}
				if (!err.isEmpty()) {
					host->controller->showToast(u"验证失败："_q + err);
					return;
				}
				auto &st = Store::Get(&host->controller->session());
				auto cfg = st.backend();
				cfg.linked = true;
				cfg.baseUrl = url.isEmpty() ? u"https://app.mile2026.top"_q : url;
				cfg.sessionCookie = key;
				cfg.csrfToken = csrf;
				cfg.adminName = admin.value(u"displayName"_q).toString();
				cfg.adminRole = admin.value(u"role"_q).toString();
				cfg.adminTelegramId = admin.value(u"telegramUserId"_q).toString().toLongLong();
				st.setBackend(cfg);
				host->controller->showToast(u"已关联弥勒后台"_q);
				if (host->syncBackend) {
					host->syncBackend();
				}
				if (host->openPage) {
					host->openPage(int(Page::Home));
				}
			});
	});

	if (backend.linked) {
		const auto logoutBtn = host->inner->add(
			object_ptr<GreenActionButton>(host->inner, u"退出弥勒后台关联"_q, false, true),
			QMargins(14, 14, 14, 12));
		logoutBtn->setClickedCallback([=] {
			auto &st = Store::Get(&host->controller->session());
			auto cfg = st.backend();
			cfg.linked = false;
			cfg.sessionCookie.clear();
			cfg.csrfToken.clear();
			cfg.bots.clear();
			cfg.groups.clear();
			st.setBackend(cfg);
			host->controller->showToast(u"已解除弥勒后台关联"_q);
			if (host->openPage) {
				host->openPage(int(Page::Home));
			}
		});
	}
}

void FillApiList(const HostPtr &host, const QString &method, const QString &empty) {
	if (!EnsureBound(host)) {
		return;
	}
	const auto inner = host->inner.get();
	auto guard = QPointer<Ui::VerticalLayout>(inner);
	const auto token = EffectiveBotToken(host);
	const auto chatId = host->config->chatId;
	AddNote(inner, u"正在向绑定的机器人查询…"_q);
	Runtime::Call(
		token,
		method,
		QJsonObject{ { u"chat_id"_q, chatId } },
		[=](QJsonObject result, QString error) {
			if (!guard) {
				return;
			}
			if (!error.isEmpty()) {
				AddNote(guard.data(), error);
				guard->resizeToWidth(guard->width());
				return;
			}
			const auto list = result.value(u"list"_q).toArray();
			if (list.isEmpty() && result.isEmpty()) {
				AddNote(guard.data(), empty);
			}
			if (method == u"getChatMember"_q || !result.contains(u"list"_q)) {
				const auto status = result.value(u"status"_q).toString();
				const auto user = result.value(u"user"_q).toObject();
				const auto name = user.value(u"first_name"_q).toString();
				AddNote(
					guard.data(),
					(status.isEmpty() ? empty : (name + u" · "_q + status)));
			}
			for (const auto &value : list) {
				const auto object = value.toObject();
				const auto user = object.value(u"user"_q).toObject();
				const auto name = user.value(u"first_name"_q).toString();
				const auto username = user.value(u"username"_q).toString();
				const auto status = object.value(u"status"_q).toString();
				AddNote(
					guard.data(),
					name
						+ (username.isEmpty() ? QString() : u" @"_q + username)
						+ u" · "_q
						+ status);
			}
			if (list.isEmpty() && result.contains(u"list"_q)) {
				AddNote(guard.data(), empty);
			}
			guard->resizeToWidth(guard->width());
		});
}

} // namespace

class Panel::MediaWell final : public Ui::RpWidget {
public:
	MediaWell(
		QWidget *parent,
		not_null<Window::SessionController*> controller,
		std::vector<MediaRef> *files);

	void reload();

protected:
	void paintEvent(QPaintEvent *e) override;
	void dragEnterEvent(QDragEnterEvent *e) override;
	void dragMoveEvent(QDragMoveEvent *e) override;
	void dropEvent(QDropEvent *e) override;
	void resizeEvent(QResizeEvent *e) override;

private:
	struct Frame {
		QString path;
		QImage image;
		bool video = false;
		QSize size;
	};

	void appendPath(const QString &path, bool video);
	void takeItem(not_null<HistoryItem*> item);
	void refreshFrames();
	void relayout();
	bool acceptMime(const QMimeData *data) const;
	[[nodiscard]] QImage frameFor(const MediaRef &file) const;

	const not_null<Window::SessionController*> _controller;
	std::vector<MediaRef> *_files = nullptr;
	std::vector<Frame> _frames;
	QString _waitingPath;
	bool _waitingVideo = false;
	std::shared_ptr<Data::PhotoMedia> _waitingView;
	rpl::lifetime _wait;

};

class Panel::Header final : public Ui::RpWidget {
public:
	Header(QWidget *parent, not_null<Window::SessionController*> controller);

	void showPeer(PeerData *peer);
	void showTitle(const QString &title);
	void setAuth(bool accountOk, bool botKnown, bool botOk, bool backendLinked, const QString &sendAsBotName = {});
	[[nodiscard]] rpl::producer<> backClicks() const;

protected:
	void paintEvent(QPaintEvent *e) override;
	void resizeEvent(QResizeEvent *e) override;

private:
	const not_null<Window::SessionController*> _controller;
	object_ptr<Ui::IconButton> _back;
	PeerData *_peer = nullptr;
	QString _title;
	bool _accountOk = false;
	bool _botKnown = false;
	bool _botOk = false;
	bool _backendLinked = false;
	QString _sendAsBotName;
	Ui::PeerUserpicView _userpic;
	rpl::event_stream<> _backClicks;
	rpl::lifetime _watch;

};

Panel::Header::Header(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: RpWidget(parent)
, _controller(controller)
, _back(this, st::historyTopBarBack) {
	_back->setClickedCallback([=] { _backClicks.fire({}); });
	_back->hide();
}

void Panel::Header::showPeer(PeerData *peer) {
	_peer = peer;
	_title.clear();
	_back->hide();
	_watch.destroy();
	if (peer) {
		_controller->session().downloaderTaskFinished(
		) | rpl::on_next([=] { update(); }, _watch);
		using Flag = Data::PeerUpdate::Flag;
		_controller->session().changes().peerUpdates(
			Flag::Name | Flag::Members | Flag::Photo
		) | rpl::filter([=](const Data::PeerUpdate &update) {
			return update.peer == _peer;
		}) | rpl::on_next([=] {
			update();
		}, _watch);
	}
	update();
}

void Panel::Header::showTitle(const QString &title) {
	_title = title;
	_back->show();
	update();
}

void Panel::Header::setAuth(bool accountOk, bool botKnown, bool botOk, bool backendLinked, const QString &sendAsBotName) {
	_accountOk = accountOk;
	_botKnown = botKnown;
	_botOk = botOk;
	_backendLinked = backendLinked;
	_sendAsBotName = sendAsBotName.trimmed();
	update();
}

rpl::producer<> Panel::Header::backClicks() const {
	return _backClicks.events();
}

void Panel::Header::resizeEvent(QResizeEvent *e) {
	_back->moveToLeft(0, (height() - _back->height()) / 2);
	RpWidget::resizeEvent(e);
}

void Panel::Header::paintEvent(QPaintEvent *e) {
	Painter p(this);
	p.fillRect(rect(), QColor(230, 238, 232));
	p.fillRect(0, 0, st::lineWidth, height(), st::shadowFg);
	if (!_title.isEmpty()) {
		p.setPen(st::windowFg);
		p.setFont(st::semiboldFont);
		p.drawText(
			_back->width(),
			0,
			width() - _back->width() - st::mileHeaderPhotoLeft,
			height(),
			Qt::AlignVCenter | Qt::AlignLeft,
			_title);
		return;
	}
	if (!_peer) {
		p.setPen(st::windowSubTextFg);
		p.setFont(st::normalFont);
		p.drawText(
			rect().marginsRemoved(QMargins(
				st::mileHeaderPhotoLeft,
				0,
				st::mileHeaderPhotoLeft,
				0)),
			Qt::AlignVCenter | Qt::AlignLeft,
			u"打开群聊后点管理"_q);
		return;
	}
	_peer->paintUserpic(
		p,
		_userpic,
		st::mileHeaderPhotoLeft,
		st::mileHeaderPhotoTop,
		st::mileHeaderPhotoSize);
	const auto left = st::mileHeaderPhotoLeft
		+ st::mileHeaderPhotoSize
		+ st::mileHeaderTextGap;
	const auto textWidth = width() - left - st::mileHeaderPhotoLeft;
	p.setPen(st::windowFg);
	p.setFont(st::semiboldFont);
	p.drawText(
		left,
		st::mileHeaderPhotoTop,
		textWidth,
		st::semiboldFont->height,
		Qt::AlignLeft | Qt::AlignVCenter,
		st::semiboldFont->elided(_peer->name(), textWidth));
	const auto badgeTop = st::mileHeaderPhotoTop + st::semiboldFont->height + 6;
	const auto badgeHeight = st::normalFont->height + 8;
	auto badgeLeft = left;
	auto badgeY = badgeTop;
	const auto paintBadge = [&](const QString &label, bool ok) {
		p.setFont(st::normalFont);
		const auto textWidth = st::normalFont->width(label) + 16;
		if (badgeLeft > left && badgeLeft + textWidth > width() - 8) {
			badgeLeft = left;
			badgeY += badgeHeight + 4;
		}
		const auto rect = QRect(badgeLeft, badgeY, textWidth, badgeHeight);
		p.setPen(Qt::NoPen);
		p.setBrush(ok ? QColor(0xD1, 0xFA, 0xE5) : QColor(0xE5, 0xE7, 0xEB));
		p.drawRoundedRect(rect, badgeHeight / 2, badgeHeight / 2);
		p.setPen(ok ? QColor(0x16, 0xA3, 0x4A) : QColor(0x6B, 0x72, 0x80));
		p.drawText(rect, Qt::AlignCenter, label);
		badgeLeft += textWidth + 6;
	};
	paintBadge(
		_accountOk ? u"账号 已授权"_q : u"账号 未授权"_q,
		_accountOk);
	paintBadge(
		_backendLinked ? u"后台 已关联"_q : u"后台 未关联"_q,
		_backendLinked);
	if (!_sendAsBotName.isEmpty()) {
		const auto shortBot = (_sendAsBotName.size() > 8)
			? (_sendAsBotName.left(8) + u"…"_q)
			: _sendAsBotName;
		badgeLeft = left;
		badgeY += badgeHeight + 4;
		paintBadge(u"已绑: "_q + shortBot, true);
	}
}

Panel::MediaWell::MediaWell(
	QWidget *parent,
	not_null<Window::SessionController*> controller,
	std::vector<MediaRef> *files)
: RpWidget(parent)
, _controller(controller)
, _files(files) {
	setAcceptDrops(true);
	_controller->session().downloaderTaskFinished(
	) | rpl::on_next([=] {
		if (!_waitingPath.isEmpty() && QFile::exists(_waitingPath)) {
			appendPath(_waitingPath, _waitingVideo);
			_waitingPath.clear();
		} else if (_waitingView) {
			const auto dest = cWorkingDir()
				+ u"mile/media/"_q
				+ QString::number(QDateTime::currentMSecsSinceEpoch())
				+ u"_photo.png"_q;
			QDir().mkpath(cWorkingDir() + u"mile/media/"_q);
			if (_waitingView->saveToFile(dest)) {
				appendPath(dest, false);
				_waitingView = nullptr;
			}
		}
	}, _wait);
	reload();
}

void Panel::MediaWell::reload() {
	refreshFrames();
	relayout();
	update();
}

bool Panel::MediaWell::acceptMime(const QMimeData *data) const {
	return data
		&& (data->hasFormat(u"application/x-td-forward"_q)
			|| ExternalDropPossible(data));
}

void Panel::MediaWell::dragEnterEvent(QDragEnterEvent *e) {
	if (acceptMime(e->mimeData())) {
		e->acceptProposedAction();
	}
}

void Panel::MediaWell::dragMoveEvent(QDragMoveEvent *e) {
	if (acceptMime(e->mimeData())) {
		e->acceptProposedAction();
	}
}

QImage Panel::MediaWell::frameFor(const MediaRef &file) const {
	if (file.path.isEmpty() || !QFile::exists(file.path)) {
		return {};
	}
	if (!file.video) {
		auto image = QImage(file.path);
		if (image.width() > 800 || image.height() > 800) {
			image = image.scaled(
				800,
				800,
				Qt::KeepAspectRatio,
				Qt::SmoothTransformation);
		}
		return image;
	}
	const auto prepared = Media::Clip::PrepareForSending(file.path, QByteArray());
	if (const auto video = std::get_if<Ui::PreparedFileInformation::Video>(
			&prepared.media)) {
		return video->thumbnail;
	}
	return {};
}

void Panel::MediaWell::appendPath(const QString &path, bool video) {
	if (!_files || path.isEmpty()) {
		return;
	}
	auto ref = MediaRef();
	SetMediaFile(&ref, path, false);
	ref.video = video || ref.video;
	const auto image = frameFor(ref);
	if (!image.isNull()) {
		ref.width = image.width();
		ref.height = image.height();
	}
	_files->push_back(ref);
	reload();
}

void Panel::MediaWell::refreshFrames() {
	_frames.clear();
	if (!_files) {
		return;
	}
	_frames.reserve(_files->size());
	for (auto &file : *_files) {
		auto image = frameFor(file);
		if (!image.isNull() && (file.width <= 0 || file.height <= 0)) {
			file.width = image.width();
			file.height = image.height();
		}
		_frames.push_back({
			.path = file.path,
			.image = std::move(image),
			.video = file.video,
			.size = QSize(
				(file.width > 0) ? file.width : 4,
				(file.height > 0) ? file.height : 3),
		});
	}
}

void Panel::MediaWell::relayout() {
	const auto pad = st::mileHeaderPhotoLeft;
	const auto inner = std::max(width() - pad * 2, st::mileButtonHeight);
	auto height = st::milePreviewMin;
	if (!_frames.empty()) {
		height = 0;
		for (auto offset = 0; offset < int(_frames.size()); offset += 10) {
			const auto count = std::min(10, int(_frames.size()) - offset);
			auto sizes = std::vector<QSize>();
			sizes.reserve(count);
			for (auto i = 0; i < count; ++i) {
				const auto size = _frames[offset + i].size;
				sizes.push_back(size.isEmpty() ? QSize(4, 3) : size);
			}
			const auto layout = Ui::LayoutMediaGroup(
				sizes,
				inner,
				std::max(inner / 2, 1),
				st::mileAlbumSpacing);
			auto groupHeight = 0;
			for (const auto &item : layout) {
				groupHeight = std::max(
					groupHeight,
					item.geometry.y() + item.geometry.height());
			}
			height += groupHeight + st::mileAlbumSpacing;
		}
		if (_frames.size() == 1) {
			height += st::mileNameLine;
		}
		height += pad;
	}
	setFixedHeight(std::max(height, st::milePreviewMin));
}

void Panel::MediaWell::takeItem(not_null<HistoryItem*> item) {
	const auto media = item->media();
	if (!media) {
		_controller->showToast(u"只能拖入照片或视频"_q);
		return;
	}
	const auto origin = Data::FileOrigin(item->fullId());
	if (const auto document = media->document()) {
		const auto video = document->isVideoFile()
			|| document->isAnimation()
			|| document->isVideoMessage();
		if (!video && !document->isImage()) {
			_controller->showToast(u"只能拖入照片或视频"_q);
			return;
		}
		const auto existing = document->filepath(true);
		if (!existing.isEmpty()) {
			appendPath(CopyIntoLibrary(existing), video);
			return;
		}
		const auto dest = cWorkingDir()
			+ u"mile/media/"_q
			+ QString::number(QDateTime::currentMSecsSinceEpoch())
			+ u"_"_q
			+ (document->filename().isEmpty()
				? (video ? u"video.mp4"_q : u"photo.jpg"_q)
				: document->filename());
		QDir().mkpath(cWorkingDir() + u"mile/media/"_q);
		document->save(origin, dest);
		_waitingPath = dest;
		_waitingVideo = video;
		_controller->showToast(u"正在从 Telegram 下载"_q);
		return;
	}
	if (const auto photo = media->photo()) {
		_waitingView = photo->createMediaView();
		const auto dest = cWorkingDir()
			+ u"mile/media/"_q
			+ QString::number(QDateTime::currentMSecsSinceEpoch())
			+ u"_photo.png"_q;
		QDir().mkpath(cWorkingDir() + u"mile/media/"_q);
		if (_waitingView->saveToFile(dest)) {
			appendPath(dest, false);
			_waitingView = nullptr;
			return;
		}
		photo->load(origin);
		_controller->showToast(u"正在从 Telegram 下载"_q);
		return;
	}
	_controller->showToast(u"只能拖入照片或视频"_q);
}

void Panel::MediaWell::resizeEvent(QResizeEvent *e) {
	RpWidget::resizeEvent(e);
	if (e->oldSize().width() != width()) {
		relayout();
	}
}

void Panel::MediaWell::dropEvent(QDropEvent *e) {
	const auto data = e->mimeData();
	if (!data || !_files) {
		return;
	}
	e->acceptProposedAction();
	auto added = 0;
	if (data->hasFormat(u"application/x-td-forward"_q)) {
		const auto ids = _controller->session().data().takeMimeForwardIds();
		for (const auto &id : ids) {
			if (const auto item = _controller->session().data().message(id)) {
				const auto before = _files ? int(_files->size()) : 0;
				takeItem(item);
				added += _files ? int(_files->size()) - before : 0;
			}
		}
	} else {
		added += AppendDroppedMedia(data, _files);
	}
	if (!added) {
		_controller->showToast(u"只能拖入照片或视频"_q);
		return;
	}
	reload();
}

void Panel::MediaWell::paintEvent(QPaintEvent *e) {
	Painter p(this);
	auto hq = PainterHighQualityEnabler(p);
	const auto pad = st::mileHeaderPhotoLeft;
	p.setPen(Qt::NoPen);
	p.setBrush(st::windowBgOver);
	p.drawRoundedRect(rect(), st::mileButtonRadius, st::mileButtonRadius);
	if (_frames.empty()) {
		p.setPen(st::windowSubTextFg);
		p.setFont(st::normalFont);
		p.drawText(
			rect().marginsRemoved(QMargins(pad, 0, pad, 0)),
			Qt::AlignCenter,
			u"把照片或视频拖到这里，可以来自 Telegram 或微信"_q);
		return;
	}
	auto top = pad / 2;
	const auto inner = std::max(width() - pad * 2, 1);
	for (auto offset = 0; offset < int(_frames.size()); offset += 10) {
		const auto count = std::min(10, int(_frames.size()) - offset);
		auto sizes = std::vector<QSize>();
		sizes.reserve(count);
		for (auto i = 0; i < count; ++i) {
			const auto size = _frames[offset + i].size;
			sizes.push_back(size.isEmpty() ? QSize(4, 3) : size);
		}
		const auto layout = Ui::LayoutMediaGroup(
			sizes,
			inner,
			std::max(inner / 2, 1),
			st::mileAlbumSpacing);
		for (auto i = 0; i < count; ++i) {
			const auto rect = layout[i].geometry.translated(pad, top);
			const auto &frame = _frames[offset + i];
			p.setBrush(st::windowBg);
			p.setPen(Qt::NoPen);
			p.drawRect(rect);
			if (!frame.image.isNull()) {
				const auto scaled = frame.image.scaled(
					rect.size(),
					Qt::KeepAspectRatioByExpanding,
					Qt::SmoothTransformation);
				const auto source = QRect(
					(scaled.width() - rect.width()) / 2,
					(scaled.height() - rect.height()) / 2,
					rect.width(),
					rect.height());
				p.drawImage(rect, scaled, source);
			}
			if (frame.video) {
				const auto side = st::milePlaySize;
				const auto mark = QRect(
					rect.x() + (rect.width() - side) / 2,
					rect.y() + (rect.height() - side) / 2,
					side,
					side);
				p.setBrush(st::toastBg);
				p.drawEllipse(mark);
				auto triangle = QPainterPath();
				const auto inset = side / 3;
				triangle.moveTo(mark.left() + inset, mark.top() + inset / 2);
				triangle.lineTo(mark.right() - inset / 2, mark.center().y());
				triangle.lineTo(mark.left() + inset, mark.bottom() - inset / 2);
				triangle.closeSubpath();
				p.setBrush(st::toastFg);
				p.drawPath(triangle);
			}
		}
		auto groupHeight = 0;
		for (const auto &item : layout) {
			groupHeight = std::max(
				groupHeight,
				item.geometry.y() + item.geometry.height());
		}
		top += groupHeight + st::mileAlbumSpacing;
	}
	if (_frames.size() == 1 && _files && !_files->empty()) {
		p.setPen(st::windowSubTextFg);
		p.setFont(st::normalFont);
		p.drawText(
			QRect(pad, height() - st::mileNameLine, width() - pad * 2, st::mileNameLine),
			Qt::AlignCenter,
			st::normalFont->elided(
				_files->front().name,
				width() - pad * 2));
	}
}

namespace {

void AddMediaPicker(const HostPtr &host, std::vector<MediaRef> *media) {
	const auto well = host->inner->add(object_ptr<Panel::MediaWell>(
		host->inner,
		host->controller,
		media));
	const auto local = host->inner->add(
		object_ptr<Ui::RoundButton>(
			host->inner,
			rpl::single(u"本地上传"_q),
			st::defaultBoxButton),
		st::boxRowPadding);
	local->setClickedCallback([=] {
		const auto paths = QFileDialog::getOpenFileNames(
			host->inner,
			u"本地上传"_q,
			QString(),
			u"照片和视频 (*.jpg *.jpeg *.png *.gif *.webp *.bmp *.mp4 *.mov *.webm *.mkv *.avi)"_q);
		for (const auto &path : paths) {
			auto ref = MediaRef();
			SetMediaFile(&ref, path, true);
			if (!ref.path.isEmpty()) {
				media->push_back(std::move(ref));
			}
		}
		well->reload();
	});
	AddNav(host->inner, u"通过 Telegram 上传"_q, [=] {
		if (host->panel) {
			host->controller->showToast(
				u"从 Telegram 或微信把照片或视频拖到上面的区域"_q);
		}
	});
	const auto library = host->inner->add(object_ptr<Ui::SettingsButton>(
		host->inner,
		rpl::single(u"素材库"_q),
		st::settingsButtonNoIcon));
	library->setClickedCallback([=] {
		if (!host->menu) {
			return;
		}
		*host->menu = base::make_unique_q<Ui::PopupMenu>(
			library,
			st::popupMenuWithIcons);
		const auto files = LibraryFiles();
		if (files.isEmpty()) {
			(*host->menu)->addAction(u"素材库是空的"_q, [] {});
		}
		for (const auto &file : files) {
			(*host->menu)->addAction(QFileInfo(file).fileName(), [=] {
				auto ref = MediaRef();
				SetMediaFile(&ref, file, false);
				if (!ref.path.isEmpty()) {
					media->push_back(std::move(ref));
				}
				well->reload();
			});
		}
		(*host->menu)->popup(library->mapToGlobal(
			QPoint(0, library->height())));
	});
}

void FillStart(const HostPtr &host) {
	AddToggle(host->inner, u"启用"_q, &host->config->startEnabled);
	AddNote(host->inner, u"当前未启用时，保存不会自动打开开关。"_q);
	const auto text = AddText(
		host->inner,
		u"消息内容"_q,
		host->config->startText);
	AddMediaPicker(host, &host->config->startMedia);
	EditButtons(
		host,
		&host->config->startButtons,
		u"按钮文字"_q,
		u"按钮链接，可留空"_q);
	AddPrimary(host->inner, u"保存启动消息"_q, [=] {
		host->config->startText = text->getLastText();
		host->save();
	});
}

void FillWelcome(const HostPtr &host) {
	AddToggle(host->inner, u"开启欢迎"_q, &host->config->welcomeEnabled);
	AddNote(host->inner, u"可用 {用户名字} {用户名} {ID}"_q);
	const auto text = AddText(
		host->inner,
		u"消息内容"_q,
		host->config->welcomeText);
	AddMediaPicker(host, &host->config->welcomeMedia);
	AddChoice(host, u"定时删除"_q, &host->config->welcomeDeleteAfter, {
		{ u"off"_q, u"关闭"_q },
		{ u"60"_q, u"1 分钟"_q },
		{ u"300"_q, u"5 分钟"_q },
		{ u"3600"_q, u"1 小时"_q },
	});
	AddChoice(host, u"删除方式"_q, &host->config->welcomeDeleteMode, {
		{ u"none"_q, u"不删除"_q },
		{ u"delete"_q, u"到时删除"_q },
	});
	AddPrimary(host->inner, u"保存欢迎"_q, [=] {
		host->config->welcomeText = text->getLastText();
		host->save();
	});
}

void FillVerify(const HostPtr &host) {
	AddToggle(host->inner, u"入群验证"_q, &host->config->verifyEnabled);
	AddToggle(host->inner, u"入群申请验证"_q, &host->config->verifyJoinRequest);
	AddNote(
		host->inner,
		u"按钮确认：新成员先被禁言，点确认后解除。超时按失败方式处理。入群申请会检查用户名、Premium 和简介链接。"_q);
	const auto seconds = AddLine(
		host->inner,
		u"验证时间（秒）"_q,
		QString::number(host->config->verifySeconds));
	AddChoice(host, u"验证失败处理方式"_q, &host->config->verifyFail, {
		{ u"kick"_q, u"移出"_q },
		{ u"mute"_q, u"禁言"_q },
		{ u"ban"_q, u"封禁"_q },
	});
	AddToggle(host->inner, u"用户必须有用户名"_q, &host->config->verifyNeedUsername);
	AddToggle(
		host->inner,
		u"必须是 Telegram Premium 会员"_q,
		&host->config->verifyNeedPremium);
	AddToggle(
		host->inner,
		u"用户简介没有链接"_q,
		&host->config->verifyBioNoLink);
	const auto prompt = AddText(
		host->inner,
		u"验证提示"_q,
		host->config->verifyPrompt);
	const auto banText = AddLine(
		host->inner,
		u"封禁处罚消息"_q,
		host->config->verifyBanText);
	const auto pending = AddLine(
		host->inner,
		u"处罚未完成提示"_q,
		host->config->verifyPendingText);
	AddPrimary(host->inner, u"保存验证设置"_q, [=] {
		host->config->verifySeconds = std::max(15, seconds->getLastText().toInt());
		host->config->verifyPrompt = prompt->getLastText();
		host->config->verifyBanText = banText->getLastText();
		host->config->verifyPendingText = pending->getLastText();
		host->save();
	});
}

void FillFilters(const HostPtr &host) {
	AddNote(
		host->inner,
		u"可增、删除，每条单独开关。关键词按字面包含或完全匹配。未添加并打开之前，不会过滤任何消息。"_q);
	EditNamed(host, &host->config->keywords, u"关键词"_q, u"equals 表示完全匹配，留空则包含"_q);
	AddToggle(host->inner, u"媒体过滤"_q, &host->config->filterMedia);
	AddToggle(host->inner, u"转发过滤"_q, &host->config->filterForward);
	AddToggle(host->inner, u"刷屏过滤"_q, &host->config->filterFlood);
	AddChoice(host, u"处罚"_q, &host->config->filterPenalty, {
		{ u"none"_q, u"不处罚"_q },
		{ u"mute"_q, u"禁言"_q },
		{ u"ban"_q, u"封禁"_q },
	});
	AddToggle(host->inner, u"同时删除该条消息"_q, &host->config->filterDelete);
	AddToggle(host->inner, u"管理员豁免"_q, &host->config->filterAdminExempt);
	AddNote(host->inner, u"刷屏、转发或关键词命中后，可以把下面的提示发到群里。"_q);
	const auto notice = AddText(
		host->inner,
		u"过滤提示"_q,
		host->config->filterNotice);
	AddMediaPicker(host, &host->config->filterNoticeMedia);
	AddPrimary(host->inner, u"保存设置"_q, [=] {
		host->config->filterNotice = notice->getLastText();
		host->save();
	});
}

void FillSimpleText(
		const HostPtr &host,
		QString *value,
		const QString &placeholder,
		const QString &saveLabel) {
	const auto field = AddText(host->inner, placeholder, *value);
	AddPrimary(host->inner, saveLabel, [=] {
		*value = field->getLastText();
		host->save();
	});
}

class CapsuleRow final : public Ui::RpWidget {
public:
	CapsuleRow(
		QWidget *parent,
		std::vector<QString> titles,
		int current,
		Fn<void(int)> click)
	: RpWidget(parent)
	, _titles(std::move(titles))
	, _current(current)
	, _click(std::move(click)) {
		setFixedHeight(st::mileButtonHeight + 8);
		setCursor(style::cur_pointer);
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		Painter p(this);
		auto hq = PainterHighQualityEnabler(p);
		const auto count = int(_titles.size());
		if (!count) {
			return;
		}
		const auto gap = st::mileButtonGap;
		const auto inner = std::max(
			0,
			width() - st::mileHeaderPhotoLeft * 2 - gap * (count - 1));
		const auto each = inner / count;
		auto left = st::mileHeaderPhotoLeft;
		p.setFont(st::normalFont);
		for (auto i = 0; i < count; ++i) {
			const auto rect = QRect(left, 4, each, height() - 8);
			const auto on = (i == _current);
			p.setBrush(on ? QColor(0x16, 0xA3, 0x4A) : QColor(255, 255, 255));
			if (on) {
				p.setPen(Qt::NoPen);
			} else {
				p.setPen(QColor(214, 224, 218));
			}
			p.drawRoundedRect(rect, rect.height() / 2, rect.height() / 2);
			if (on) {
				p.setPen(QColor(255, 255, 255));
			} else {
				p.setPen(st::windowFg);
			}
			p.drawText(
				rect,
				Qt::AlignCenter,
				st::normalFont->elided(_titles[i], std::max(0, rect.width() - 8)));
			left += each + gap;
		}
	}
	void mousePressEvent(QMouseEvent *e) override {
		const auto count = int(_titles.size());
		if (!count || !_click || e->button() != Qt::LeftButton) {
			return;
		}
		const auto inner = width() - st::mileHeaderPhotoLeft * 2;
		const auto x = e->pos().x() - st::mileHeaderPhotoLeft;
		if (x < 0 || x >= inner) {
			return;
		}
		_click(std::min(count - 1, x * count / std::max(inner, 1)));
	}

private:
	std::vector<QString> _titles;
	int _current = 0;
	Fn<void(int)> _click;

};

void FillMembers(const HostPtr &host) {
	const auto tab = host->memberTab ? *host->memberTab : 0;
	host->inner->add(object_ptr<CapsuleRow>(
		host->inner,
		std::vector<QString>{
			u"普通成员"_q,
			u"管理员"_q,
			u"成员标签"_q,
		},
		tab,
		[=](int index) {
			if (host->memberTab) {
				*host->memberTab = index;
			}
			QTimer::singleShot(0, host->inner, [=] { host->refresh(); });
		}));
	if (tab == 2) {
		EditNamed(host, &host->config->tags, u"标签名"_q, u"用户 ID，用逗号分隔"_q);
		AddPrimary(host->inner, u"保存"_q, [=] { if (host->panel && host->save) { host->save(); } });
		AddNote(host->inner, u"标签只属于当前群，用来给观察到的成员做标记。"_q);
		return;
	}
	if (tab == 1) {
		FillApiList(
			host,
			u"getChatAdministrators"_q,
			u"没有查到管理员。"_q);
		return;
	}
	if (!EnsureBound(host)) {
		return;
	}
	const auto userId = AddLine(host->inner, u"用户 ID"_q, QString());
	const auto act = [&](const QString &label, const QString &method, bool ban) {
		AddPrimary(host->inner, label, [=] {
			const auto id = userId->getLastText().trimmed().toLongLong();
			if (!id) {
				host->controller->showToast(u"填写用户 ID"_q);
				return;
			}
			auto args = QJsonObject{
				{ u"chat_id"_q, host->config->chatId },
				{ u"user_id"_q, double(id) },
			};
			if (method == u"restrictChatMember"_q) {
				args.insert(u"permissions"_q, QJsonObject{
					{ u"can_send_messages"_q, !ban },
				});
			}
			const auto tok = EffectiveBotToken(host);
			if (tok.isEmpty()) {
				host->controller->showToast(u"请先绑定本群机器人"_q);
				return;
			}
			Runtime::Call(
				tok,
				method,
				args,
				[=](QJsonObject, QString error) {
					host->controller->showToast(
						error.isEmpty() ? u"已提交给机器人"_q : error);
				});
		});
	};
	act(u"禁言"_q, u"restrictChatMember"_q, true);
	act(u"解除禁言"_q, u"restrictChatMember"_q, false);
	act(u"踢出"_q, u"banChatMember"_q, true);
	act(u"解除封禁"_q, u"unbanChatMember"_q, false);
	AddNote(host->inner, u"踢出后如需允许再次加入，再点解除封禁。"_q);
}

void FillBroadcast(const HostPtr &host) {
	const auto text = AddText(
		host->inner,
		u"消息内容"_q,
		host->config->broadcastText);
	AddMediaPicker(host, &host->config->broadcastMedia);
	const auto target = AddLine(
		host->inner,
		u"用户 ID，留空则发到本群"_q,
		QString());
	AddPrimary(host->inner, u"发送"_q, [=] {
		if (!EnsureBound(host)) {
			return;
		}
		const auto body = text->getLastText().trimmed();
		if (body.isEmpty() && !HasMedia(host->config->broadcastMedia)) {
			return;
		}
		host->config->broadcastText = body;
		host->save();
		const auto custom = target->getLastText().trimmed();
		Runtime::Send(
			host->config->token,
			custom.isEmpty() ? host->config->chatId : custom,
			body,
			host->config->broadcastMedia,
			[=](QString error) {
				if (error.isEmpty()) {
					const auto snippet = body.left(24);
					Store::Get(&host->controller->session()).addLog(
						host->config->peerKey,
						u"推送 "_q + snippet);
				}
				host->controller->showToast(
					error.isEmpty() ? u"已发送"_q : error);
			});
	});
}

void FillCommands(const HostPtr &host, std::vector<NamedText> *rows, const QString &scope) {
	EditNamed(host, rows, u"命令，不含斜杠"_q, u"说明"_q);
	AddPrimary(host->inner, u"写入机器人"_q, [=] {
		if (!EnsureBound(host)) {
			return;
		}
		auto commands = QJsonArray();
		for (const auto &row : *rows) {
			if (row.name.trimmed().isEmpty()) {
				continue;
			}
			commands.append(QJsonObject{
				{ u"command"_q, row.name.trimmed() },
				{ u"description"_q, row.text.trimmed().isEmpty()
					? row.name.trimmed()
					: row.text.trimmed() },
			});
		}
		Runtime::Call(
			host->config->token,
			u"setMyCommands"_q,
			QJsonObject{
				{ u"commands"_q, commands },
				{ u"scope"_q, QJsonObject{ { u"type"_q, scope } } },
			},
			[=](QJsonObject, QString error) {
				host->save();
				host->controller->showToast(
					error.isEmpty() ? u"命令已写入"_q : error);
			});
	});
}

void FillLogs(const HostPtr &host) {
	if (host->config->logs.isEmpty()) {
		AddNote(host->inner, u"还没有操作记录。"_q);
		return;
	}
	for (auto i = host->config->logs.rbegin(); i != host->config->logs.rend(); ++i) {
		AddNote(host->inner, *i);
	}
}

class StatBoard final : public Ui::RpWidget {
public:
	StatBoard(
		QWidget *parent,
		int messages,
		int joins,
		int leaves,
		std::vector<int> bars)
	: RpWidget(parent)
	, _messages(messages)
	, _joins(joins)
	, _leaves(leaves)
	, _bars(std::move(bars)) {
		setFixedHeight(
			st::mileHeaderPhotoLeft
				+ (st::mileStatCardHeight + st::mileButtonGap) * 2
				+ st::mileStatChartHeight
				+ st::mileHeaderPhotoLeft);
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		Painter p(this);
		auto hq = PainterHighQualityEnabler(p);
		const auto pad = st::mileHeaderPhotoLeft;
		const auto gap = st::mileButtonGap;
		const auto cardW = std::max(1, (width() - pad * 2 - gap) / 2);
		const auto cardH = st::mileStatCardHeight;
		const auto cards = std::array<std::pair<QString, QString>, 4>{{
			{ u"今日消息"_q, QString::number(_messages) },
			{ u"入群"_q, QString::number(_joins) },
			{ u"退群"_q, QString::number(_leaves) },
			{ u"净增长"_q, (_joins >= _leaves)
				? (u"+"_q + QString::number(_joins - _leaves))
				: QString::number(_joins - _leaves) },
		}};
		p.setFont(st::normalFont);
		for (auto i = 0; i < 4; ++i) {
			const auto col = i % 2;
			const auto row = i / 2;
			const auto rect = QRect(
				pad + col * (cardW + gap),
				pad + row * (cardH + gap),
				cardW,
				cardH);
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(255, 255, 255));
			p.drawRoundedRect(rect, st::mileButtonRadius, st::mileButtonRadius);
			p.setPen(st::windowSubTextFg);
			p.drawText(
				rect.adjusted(10, 8, -10, 0),
				Qt::AlignLeft | Qt::AlignTop,
				cards[i].first);
			p.setPen(st::windowFg);
			p.setFont(st::semiboldFont);
			p.drawText(
				rect.adjusted(10, 0, -10, -8),
				Qt::AlignLeft | Qt::AlignBottom,
				cards[i].second);
			p.setFont(st::normalFont);
		}
		const auto chart = QRect(
			pad,
			pad + 2 * (cardH + gap),
			std::max(1, width() - pad * 2),
			st::mileStatChartHeight);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(255, 255, 255));
		p.drawRoundedRect(chart, st::mileButtonRadius, st::mileButtonRadius);
		p.setPen(st::windowFg);
		p.setFont(st::semiboldFont);
		p.drawText(
			chart.adjusted(10, 8, -10, 0),
			Qt::AlignLeft | Qt::AlignTop,
			u"近 7 日活跃"_q);
		const auto count = int(_bars.size());
		auto peak = 1;
		for (const auto value : _bars) {
			peak = std::max(peak, value);
		}
		const auto plot = chart.adjusted(12, 36, -12, -12);
		const auto slot = count ? (plot.width() / count) : 0;
		p.setBrush(QColor(0x16, 0xA3, 0x4A));
		for (auto i = 0; i < count; ++i) {
			const auto barH = std::max(2, plot.height() * _bars[i] / peak);
			const auto barW = std::max(4, slot - 8);
			p.drawRoundedRect(
				QRect(
					plot.left() + i * slot + (slot - barW) / 2,
					plot.bottom() - barH,
					barW,
					barH),
				3,
				3);
		}
	}

private:
	int _messages = 0;
	int _joins = 0;
	int _leaves = 0;
	std::vector<int> _bars;

};

void FillStats(const HostPtr &host) {
	const auto stored = Store::Get(&host->controller->session()).config(
		host->config->peerKey);
	const auto countOn = [&](const QString &day, int index) {
		for (const auto &part : stored.dailyActivity.split(';', Qt::SkipEmptyParts)) {
			const auto bits = part.split(':');
			if (bits.size() >= 4 && bits[0] == day) {
				return bits[index].toInt();
			}
		}
		return 0;
	};
	const auto today = QDate::currentDate();
	const auto key = today.toString(u"MM-dd"_q);
	const auto messages = countOn(key, 1);
	const auto joins = countOn(key, 2);
	const auto leaves = countOn(key, 3);
	auto bars = std::vector<int>();
	bars.reserve(7);
	for (auto i = 6; i >= 0; --i) {
		bars.push_back(countOn(today.addDays(-i).toString(u"MM-dd"_q), 1));
	}
	host->inner->add(object_ptr<StatBoard>(
		host->inner,
		messages,
		joins,
		leaves,
		std::move(bars)));
	AddNote(
		host->inner,
		u"数字来自这台电脑上开着的客户端：今日消息是机器人看到的群消息，入群和退群按进群、离群事件累计。关掉客户端的那段时间不会记进来。"_q);
}

void FillPush(const HostPtr &host) {
	AddNote(host->inner, u"推送历史"_q);
	auto shown = 0;
	const auto stored = Store::Get(&host->controller->session()).config(
		host->config->peerKey);
	for (auto i = stored.logs.rbegin(); i != stored.logs.rend(); ++i) {
		if (!i->contains(u"推送"_q)
			&& !i->contains(u"定时"_q)
			&& !i->contains(u"主动"_q)) {
			continue;
		}
		AddNote(host->inner, *i + u" · 已发送"_q);
		++shown;
	}
	for (const auto &item : host->config->schedules) {
		if (item.text.trimmed().isEmpty() && !HasMedia(item.media)) {
			continue;
		}
		const auto when = item.nextAt
			? QDateTime::fromSecsSinceEpoch(item.nextAt).toString(u"MM-dd HH:mm"_q)
			: u"未排期"_q;
		AddNote(
			host->inner,
			item.text.left(24) + u" · "_q + when + (item.enabled
				? u" · 已排期"_q
				: u" · 已停用"_q));
		++shown;
	}
	if (!shown) {
		AddNote(host->inner, u"还没有推送记录。主动消息和定时消息发出后会出现在这里。"_q);
	}
}

void FillBotAdmins(const HostPtr &host) {
	const auto role = std::clamp(host->config->botRole, 0, 2);
	host->config->botRole = role;
	const auto tokenField = host->inner->lifetime().make_state<Ui::InputField*>(nullptr);
	host->inner->add(object_ptr<CapsuleRow>(
		host->inner,
		std::vector<QString>{
			u"成员管理机器人"_q,
			u"消息管理机器人"_q,
			u"内容管理机器人"_q,
		},
		role,
		[=](int index) {
			if (*tokenField) {
				host->config->roleToken[role] = (*tokenField)->getLastText().trimmed();
			}
			host->config->botRole = index;
			QTimer::singleShot(0, host->inner, [=] { host->refresh(); });
		}));
	const auto token = AddLine(
		host->inner,
		u"粘贴机器人 token"_q,
		host->config->roleToken[role]);
	*tokenField = token;
	AddPrimary(host->inner, u"确定添加"_q, [=] {
		const auto value = token->getLastText().trimmed();
		if (value.isEmpty()) {
			host->controller->showToast(u"先粘贴机器人 token"_q);
			return;
		}
		host->config->roleToken[role] = value;
		host->config->token = value;
		host->config->bound = true;
		Runtime::Call(value, u"getMe"_q, QJsonObject(), [=](QJsonObject me, QString error) {
			if (!error.isEmpty()) {
				host->controller->showToast(error);
				return;
			}
			host->config->botUserId = qint64(me.value(u"id"_q).toDouble());
			host->config->botName = me.value(u"first_name"_q).toString();
			host->config->botUsername = me.value(u"username"_q).toString();
			host->save();
			host->refresh();
		});
	});
	if (!host->config->botName.isEmpty() || host->config->botUserId) {
		AddNote(
			host->inner,
			host->config->botName
				+ u" "_q
				+ QString::number(host->config->botUserId)
				+ (host->config->botUsername.isEmpty()
					? QString()
					: (u" @"_q + host->config->botUsername)));
	}
	const auto topic = AddLine(
		host->inner,
		u"绑定哪个话题群"_q,
		host->config->topicGroup);
	const auto channel = AddLine(
		host->inner,
		u"绑定哪个推送频道"_q,
		host->config->pushChannel);
	AddToggle(host->inner, u"双向聊天"_q, &host->config->twoWay);
	AddPrimary(host->inner, u"保存"_q, [=] {
		const auto value = token->getLastText().trimmed();
		host->config->roleToken[role] = value;
		if (!value.isEmpty()) {
			host->config->token = value;
			host->config->bound = true;
		}
		host->config->topicGroup = topic->getLastText().trimmed();
		host->config->pushChannel = channel->getLastText().trimmed();
		host->save();
		host->controller->showToast(u"已保存"_q);
	});
}

void FillLevels(const HostPtr &host) {
	auto index = 0;
	for (const auto &level : host->config->levels) {
		AddNav(
			host->inner,
			level.name + u" · "_q + QString::number(level.minPoints),
			[=] {
				if (index < int(host->config->levels.size())) {
					host->config->levels.erase(host->config->levels.begin() + index);
					host->refresh();
				}
			});
		++index;
	}
	const auto name = AddLine(host->inner, u"等级名称"_q, QString());
	const auto minPoints = AddLine(host->inner, u"所需积分"_q, QString());
	AddPrimary(host->inner, u"添加等级"_q, [=] {
		const auto title = name->getLastText().trimmed();
		if (title.isEmpty()) {
			return;
		}
		host->config->levels.push_back({
			.name = title,
			.minPoints = minPoints->getLastText().toInt(),
		});
		host->refresh();
	});
	AddPrimary(host->inner, u"保存"_q, [=] { if (host->panel && host->save) { host->save(); } });
}

void FillBuy(const HostPtr &host) {
	const auto userId = AddLine(host->inner, u"用户 ID"_q, QString());
	const auto amount = AddLine(host->inner, u"积分数量"_q, QString());
	const auto note = AddLine(host->inner, u"备注"_q, u"购买"_q);
	AddNote(
		host->inner,
		u"这里把一笔积分记到台账。收款仍在群外完成，客户端不处理支付。"_q);
	AddPrimary(host->inner, u"记入台账"_q, [=] {
		const auto id = userId->getLastText().trimmed().toLongLong();
		const auto delta = amount->getLastText().trimmed().toInt();
		if (!id || !delta) {
			host->controller->showToast(u"填写用户 ID 和数量"_q);
			return;
		}
		auto found = false;
		for (auto &member : host->config->members) {
			if (member.userId == id) {
				member.points += delta;
				found = true;
				break;
			}
		}
		if (!found) {
			host->config->members.push_back({
				.userId = id,
				.points = delta,
			});
		}
		host->config->ledger.push_back({
			.userId = id,
			.delta = delta,
			.reason = note->getLastText().trimmed(),
			.at = QDateTime::currentSecsSinceEpoch(),
		});
		host->save();
	});
}

void FillLedger(const HostPtr &host) {
	if (host->config->ledger.empty()) {
		AddNote(host->inner, u"还没有积分记录。"_q);
		return;
	}
	for (auto i = host->config->ledger.rbegin(); i != host->config->ledger.rend(); ++i) {
		AddNote(
			host->inner,
			QString::number(i->userId)
				+ u" "_q
				+ i->name
				+ u" "_q
				+ QString::number(i->delta)
				+ u" "_q
				+ i->reason);
	}
}

void FillArchives(const HostPtr &host) {
	AddNote(
		host->inner,
		u"模板列表 %1，启用 %2"_q
			.arg(host->config->archives.size())
			.arg(std::count_if(
				host->config->archives.begin(),
				host->config->archives.end(),
				[](const NamedText &row) { return row.enabled; })));
	auto index = 0;
	for (auto &row : host->config->archives) {
		const auto title = MediaLabel(row.media).isEmpty()
			? row.name
			: (row.name + u" ["_q + MediaLabel(row.media) + u"]"_q);
		AddToggle(host->inner, title, &row.enabled);
		AddNav(host->inner, u"删除 "_q + row.name, [=] {
			if (index < int(host->config->archives.size())) {
				host->config->archives.erase(host->config->archives.begin() + index);
				host->refresh();
			}
		});
		++index;
	}
	const auto name = AddLine(host->inner, u"模板名称"_q, QString());
	const auto body = AddText(host->inner, u"自助认证、轮播、搜索说明"_q, QString());
	AddMediaPicker(host, &host->config->archiveDraft);
	AddPrimary(host->inner, u"新增模板"_q, [=] {
		const auto title = name->getLastText().trimmed();
		if (title.isEmpty()) {
			return;
		}
		host->config->archives.push_back({
			.name = title,
			.text = body->getLastText(),
			.enabled = true,
			.media = host->config->archiveDraft,
		});
		host->config->archiveDraft = {};
		host->save();
		host->refresh();
	});
}

void FillPage(const HostPtr &host, Page page) {
	switch (page) {
	case Page::Bind:
		FillBind(host);
		break;
	case Page::BackendLink:
		FillBackendLink(host);
		break;
	case Page::CloneCreate:
		FillCloneCreate(host);
		break;
	case Page::BotAdmins:
		FillBotAdmins(host);
		break;
	case Page::Admins:
		FillApiList(
			host,
			u"getChatAdministrators"_q,
			u"没有查到管理员。"_q);
		break;
	case Page::BotRights:
		if (EnsureBound(host)) {
			AddNote(host->inner, u"正在查询这个机器人在本群的身份…"_q);
			Runtime::Call(
				host->config->token,
				u"getMe"_q,
				QJsonObject(),
				[=](QJsonObject me, QString error) {
					if (!error.isEmpty()) {
						host->controller->showToast(error);
						return;
					}
					Runtime::Call(
						host->config->token,
						u"getChatMember"_q,
						QJsonObject{
							{ u"chat_id"_q, host->config->chatId },
							{ u"user_id"_q, me.value(u"id"_q).toDouble() },
						},
						[=](QJsonObject result, QString memberError) {
							host->controller->showToast(
								memberError.isEmpty()
									? (u"机器人身份 "_q
										+ result.value(u"status"_q).toString())
									: memberError);
						});
				});
		}
		break;
	case Page::Log:
	case Page::Punish:
		FillLogs(host);
		if (page == Page::Punish) {
			FillMembers(host);
		}
		break;
	case Page::PrivateHub:
		break;
	case Page::Start:
		FillStart(host);
		break;
	case Page::AutoReply: {
		auto index = 0;
		for (const auto &row : host->config->autoReplies) {
			const auto label = row.name
				+ u" → "_q
				+ row.text
				+ (MediaLabel(row.media).isEmpty()
					? QString()
					: (u" ["_q + MediaLabel(row.media) + u"]"_q));
			AddNav(host->inner, label, [=] {
				if (index < int(host->config->autoReplies.size())) {
					host->config->autoReplies.erase(
						host->config->autoReplies.begin() + index);
					host->refresh();
				}
			});
			++index;
		}
		const auto keyword = AddLine(host->inner, u"关键词"_q, QString());
		const auto reply = AddText(host->inner, u"回复内容"_q, QString());
		AddMediaPicker(host, &host->config->autoReplyDraft);
		AddPrimary(host->inner, u"添加"_q, [=] {
			const auto word = keyword->getLastText().trimmed();
			if (word.isEmpty()) {
				return;
			}
			host->config->autoReplies.push_back({
				.name = word,
				.text = reply->getLastText(),
				.enabled = true,
				.media = host->config->autoReplyDraft,
			});
			host->config->autoReplyDraft = {};
			host->save();
			host->refresh();
		});
	} break;
	case Page::Service: {
		const auto chat = AddLine(
			host->inner,
			u"客服群 ID，私聊会转发到这里"_q,
			host->config->serviceChatId);
		AddNote(
			host->inner,
			u"转发到客服群时带上这块媒体。这不是远程控制客服版本的后台。"_q);
		AddMediaPicker(host, &host->config->serviceMedia);
		AddPrimary(host->inner, u"保存"_q, [=] {
			host->config->serviceChatId = chat->getLastText().trimmed();
			host->save();
		});
	} break;
	case Page::Broadcast:
		FillBroadcast(host);
		break;
	case Page::PrivateCommands:
		FillCommands(
			host,
			&host->config->privateCommands,
			u"all_private_chats"_q);
		break;
	case Page::GroupCommands:
		FillCommands(
			host,
			&host->config->groupCommands,
			u"all_group_chats"_q);
		break;
	case Page::Verify:
		FillVerify(host);
		break;
	case Page::Welcome:
		FillWelcome(host);
		break;
	case Page::Members:
		FillMembers(host);
		break;
	case Page::Tags:
		EditNamed(host, &host->config->tags, u"标签名"_q, u"用户 ID，用逗号分隔"_q);
		AddPrimary(host->inner, u"保存"_q, [=] { if (host->panel && host->save) { host->save(); } });
		break;
	case Page::Speech: {
		AddToggle(host->inner, u"禁止链接"_q, &host->config->blockLinks);
		AddToggle(host->inner, u"禁止转发"_q, &host->config->blockForwards);
		AddToggle(host->inner, u"禁止媒体"_q, &host->config->blockMedia);
		AddNote(
			host->inner,
			u"命中后删除该消息，并把下面的限制提示发到群里。"_q);
		const auto prompt = AddText(
			host->inner,
			u"限制提示"_q,
			host->config->speechPrompt);
		AddMediaPicker(host, &host->config->speechPromptMedia);
		AddPrimary(host->inner, u"保存"_q, [=] {
			host->config->speechPrompt = prompt->getLastText();
			host->save();
		});
	} break;
	case Page::Filters:
		FillFilters(host);
		break;
	case Page::Schedule: {
		auto index = 0;
		for (const auto &item : host->config->schedules) {
			AddNav(
				host->inner,
				item.text
					+ u" · "_q
					+ QString::number(item.everyMinutes)
					+ u" 分钟"_q
					+ (MediaLabel(item.media).isEmpty()
						? QString()
						: (u" ["_q + MediaLabel(item.media) + u"]"_q)),
				[=] {
					if (index < int(host->config->schedules.size())) {
						host->config->schedules.erase(
							host->config->schedules.begin() + index);
						host->refresh();
					}
				});
			++index;
		}
		const auto text = AddText(host->inner, u"消息内容"_q, QString());
		const auto minutes = AddLine(host->inner, u"间隔分钟"_q, u"60"_q);
		AddMediaPicker(host, &host->config->scheduleDraft);
		AddPrimary(host->inner, u"添加"_q, [=] {
			const auto body = text->getLastText().trimmed();
			if (body.isEmpty() && !HasMedia(host->config->scheduleDraft)) {
				return;
			}
			host->config->schedules.push_back({
				.text = body,
				.everyMinutes = std::max(1, minutes->getLastText().toInt()),
				.enabled = true,
				.media = host->config->scheduleDraft,
			});
			host->config->scheduleDraft = {};
			host->save();
			host->refresh();
		});
	} break;
	case Page::Cold: {
		AddToggle(host->inner, u"开启冷场提醒"_q, &host->config->coldEnabled);
		const auto minutes = AddLine(
			host->inner,
			u"安静多少分钟后提醒"_q,
			QString::number(host->config->coldMinutes));
		const auto text = AddText(host->inner, u"提醒内容"_q, host->config->coldText);
		AddMediaPicker(host, &host->config->coldMedia);
		AddPrimary(host->inner, u"保存"_q, [=] {
			host->config->coldMinutes = std::max(1, minutes->getLastText().toInt());
			host->config->coldText = text->getLastText();
			host->save();
		});
	} break;
	case Page::Rules:
		EditNamed(host, &host->config->rules, u"关键词"_q, u"equals 表示完全匹配"_q);
		AddPrimary(host->inner, u"保存"_q, [=] { if (host->panel && host->save) { host->save(); } });
		break;
	case Page::Stats:
		FillStats(host);
		break;
	case Page::Push:
		FillPush(host);
		break;
	case Page::PointRules: {
		AddToggle(host->inner, u"开启积分"_q, &host->config->pointsEnabled);
		const auto perMessage = AddLine(
			host->inner,
			u"每条发言积分"_q,
			QString::number(host->config->pointsPerMessage));
		const auto checkin = AddLine(
			host->inner,
			u"签到积分"_q,
			QString::number(host->config->pointsCheckin));
		AddPrimary(host->inner, u"保存"_q, [=] {
			host->config->pointsPerMessage = perMessage->getLastText().toInt();
			host->config->pointsCheckin = checkin->getLastText().toInt();
			host->save();
		});
	} break;
	case Page::Levels:
		FillLevels(host);
		break;
	case Page::Play:
		AddNote(
			host->inner,
			u"成员在群里发送 /checkin 或 /签到，每天一次。发言按积分规则加分。"_q);
		AddPrimary(host->inner, u"保存"_q, [=] { if (host->panel && host->save) { host->save(); } });
		break;
	case Page::Buy:
		FillBuy(host);
		break;
	case Page::Ledger:
		FillLedger(host);
		break;
	case Page::Archives:
		FillArchives(host);
		break;
	case Page::Templates:
		EditNamed(
			host,
			&host->config->templates,
			u"模板名称"_q,
			u"模板内容"_q);
		AddPrimary(host->inner, u"保存"_q, [=] { if (host->panel && host->save) { host->save(); } });
		break;
	case Page::Home:
		break;
	}
}

} // namespace

class GroupTitle final : public Ui::AbstractButton {
public:
	GroupTitle(
		QWidget *parent,
		const QString &title,
		const QColor &dot,
		bool open)
	: AbstractButton(parent)
	, _title(title)
	, _dot(dot)
	, _open(open) {
		setFixedHeight(st::mileGroupTitleHeight);
		setCursor(style::cur_pointer);
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		Painter p(this);
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(Qt::NoPen);
		p.setBrush(isOver() ? QColor(255, 255, 255) : QColor(255, 255, 255, 180));
		const auto box = rect().marginsRemoved(QMargins(
			st::mileHeaderPhotoLeft,
			2,
			st::mileHeaderPhotoLeft,
			2));
		p.drawRoundedRect(box, st::mileButtonRadius, st::mileButtonRadius);
		p.setBrush(_dot);
		const auto dot = st::mileDotSize;
		p.drawEllipse(
			box.left() + 10,
			box.top() + (box.height() - dot) / 2,
			dot,
			dot);
		p.setPen(st::windowFg);
		p.setFont(st::semiboldFont);
		const auto left = box.left() + 10 + dot + st::mileHeaderTextGap;
		p.drawText(
			left,
			box.top(),
			box.width() - (left - box.left()) - 28,
			box.height(),
			Qt::AlignVCenter | Qt::AlignLeft,
			_title);
		p.setPen(st::windowSubTextFg);
		p.drawText(
			box.right() - 24,
			box.top(),
			20,
			box.height(),
			Qt::AlignCenter,
			_open ? u"▾"_q : u"▸"_q);
	}

private:
	QString _title;
	QColor _dot;
	bool _open = false;

};

class MileButton final : public Ui::AbstractButton {
public:
	MileButton(QWidget *parent, const QString &text, Fn<void()> click)
	: AbstractButton(parent)
	, _text(text) {
		setClickedCallback(std::move(click));
		setCursor(style::cur_pointer);
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		Painter p(this);
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(Qt::NoPen);
		p.setBrush(isOver() ? QColor(245, 250, 247) : QColor(255, 255, 255));
		p.setPen(QColor(214, 224, 218));
		p.drawRoundedRect(
			rect().marginsRemoved(QMargins(0, 0, 1, 1)),
			st::mileButtonRadius,
			st::mileButtonRadius);
		p.setPen(st::windowFg);
		p.setFont(st::semiboldFont);
		p.drawText(rect(), Qt::AlignCenter, st::semiboldFont->elided(
			_text,
			width() - st::mileButtonGap * 2));
	}

private:
	QString _text;

};

void AddButtonRows(
		not_null<Ui::VerticalLayout*> inner,
		const std::vector<std::pair<QString, Page>> &rows,
		Fn<void(Page)> open) {
	for (auto i = 0; i < int(rows.size()); i += 2) {
		const auto alone = (i + 1 >= int(rows.size()));
		const auto row = inner->add(object_ptr<Ui::RpWidget>(inner));
		row->setFixedHeight(st::mileButtonHeight + st::mileButtonGap);
		const auto leftPage = rows[i].second;
		const auto left = new MileButton(row, rows[i].first, [=] {
			open(leftPage);
		});
		const auto right = alone
			? nullptr
			: new MileButton(row, rows[i + 1].first, [=] {
				open(rows[i + 1].second);
			});
		left->show();
		if (right) {
			right->show();
		}
		row->sizeValue(
		) | rpl::on_next([=](QSize size) {
			const auto pad = st::mileHeaderPhotoLeft;
			const auto gap = st::mileButtonGap;
			const auto height = st::mileButtonHeight;
			const auto innerWidth = std::max(0, size.width() - pad * 2);
			if (!right) {
				left->setGeometry(pad, 0, innerWidth, height);
				return;
			}
			const auto width = (innerWidth - gap) / 2;
			left->setGeometry(pad, 0, width, height);
			right->setGeometry(
				pad + width + gap,
				0,
				innerWidth - width - gap,
				height);
		}, row->lifetime());
	}
}


class FeatureEntryRow final : public Ui::AbstractButton {
public:
	FeatureEntryRow(
		QWidget *parent,
		const QString &title,
		const QString &subtitle,
		const QString &glyph,
		const QColor &badgeBg,
		const QColor &badgeFg,
		bool showDivider)
	: AbstractButton(parent)
	, _title(title)
	, _subtitle(subtitle)
	, _glyph(glyph)
	, _badgeBg(badgeBg)
	, _badgeFg(badgeFg)
	, _showDivider(showDivider) {
		resize(width(), 64);
		setCursor(style::cur_pointer);
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		Painter p(this);
		p.setRenderHint(QPainter::Antialiasing, true);
		if (isOver()) {
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(0xF5, 0xF8, 0xF6));
			p.drawRoundedRect(rect().adjusted(6, 4, -6, -4), 10, 10);
		}
		const auto iconSize = 36;
		const auto iconLeft = 14;
		const auto iconTop = (height() - iconSize) / 2;
		p.setPen(Qt::NoPen);
		p.setBrush(_badgeBg);
		p.drawRoundedRect(iconLeft, iconTop, iconSize, iconSize, 10, 10);
		p.setPen(_badgeFg);
		p.setFont(st::semiboldFont);
		p.drawText(QRect(iconLeft, iconTop, iconSize, iconSize), Qt::AlignCenter, _glyph);

		const auto textLeft = iconLeft + iconSize + 12;
		const auto textW = std::max(0, width() - textLeft - 28);
		p.setPen(QColor(0x11, 0x18, 0x27));
		p.setFont(st::semiboldFont);
		p.drawText(
			QRect(textLeft, 12, textW, 20),
			Qt::AlignLeft | Qt::AlignVCenter,
			st::semiboldFont->elided(_title, textW));
		p.setPen(QColor(0x6B, 0x72, 0x80));
		p.setFont(st::normalFont);
		p.drawText(
			QRect(textLeft, 34, textW, 18),
			Qt::AlignLeft | Qt::AlignVCenter,
			st::normalFont->elided(_subtitle, textW));

		p.setPen(QColor(0x9C, 0xA3, 0xAF));
		p.setFont(st::semiboldFont);
		p.drawText(QRect(width() - 26, 0, 18, height()), Qt::AlignCenter, u"›"_q);

		if (_showDivider) {
			p.fillRect(textLeft, height() - st::lineWidth, std::max(0, width() - textLeft - 14), st::lineWidth, QColor(0xEB, 0xF0, 0xEC));
		}
	}

private:
	QString _title;
	QString _subtitle;
	QString _glyph;
	QColor _badgeBg;
	QColor _badgeFg;
	bool _showDivider = false;

};

class WebPortalButton final : public Ui::AbstractButton {
public:
	explicit WebPortalButton(QWidget *parent)
	: AbstractButton(parent) {
		resize(width(), 48);
		setCursor(style::cur_pointer);
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		Painter p(this);
		p.setRenderHint(QPainter::Antialiasing, true);
		const auto box = rect().adjusted(12, 2, -12, -2);
		p.setPen(QPen(QColor(0xD1, 0xFA, 0xE5), 1));
		p.setBrush(isOver() ? QColor(0xF0, 0xFD, 0xF4) : QColor(0xFF, 0xFF, 0xFF));
		p.drawRoundedRect(box, 12, 12);

		const auto dotSize = 24;
		const auto dotLeft = box.left() + 12;
		const auto dotTop = box.top() + (box.height() - dotSize) / 2;
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(0xDC, 0xFC, 0xE7));
		p.drawEllipse(dotLeft, dotTop, dotSize, dotSize);
		p.setPen(QColor(0x16, 0xA3, 0x4A));
		p.setFont(st::semiboldFont);
		p.drawText(QRect(dotLeft, dotTop, dotSize, dotSize), Qt::AlignCenter, u"网"_q);

		const auto rightText = u"app.mile2026.top ›"_q;
		p.setFont(st::normalFont);
		const auto rightW = st::normalFont->width(rightText) + 8;
		const auto textLeft = dotLeft + dotSize + 10;
		const auto titleW = std::max(0, box.right() - rightW - textLeft - 12);
		p.setPen(QColor(0x16, 0x65, 0x34));
		p.setFont(st::semiboldFont);
		p.drawText(
			QRect(textLeft, box.top(), titleW, box.height()),
			Qt::AlignLeft | Qt::AlignVCenter,
			st::semiboldFont->elided(u"一键打开网页后台"_q, titleW));
		p.setPen(QColor(0x6B, 0x72, 0x80));
		p.setFont(st::normalFont);
		p.drawText(
			QRect(box.right() - rightW - 10, box.top(), rightW, box.height()),
			Qt::AlignRight | Qt::AlignVCenter,
			rightText);
	}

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
			p.fillRect(width() - 3, 0, 3, height(), QColor(0x16, 0xA3, 0x4A, 140));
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

Panel::~Panel() = default;

Panel::Panel(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: RpWidget(parent)
, _controller(controller)
, _header(this, controller)
, _scroll(this, st::defaultSolidScroll)
, _drag(this) {
	_header->backClicks(
	) | rpl::on_next([=] {
		goBack();
	}, lifetime());
	Store::Get(&_controller->session()).sendAsBotChanges(
	) | rpl::on_next([=](uint64) {
		refreshAuth();
	}, lifetime());
	_drag->drag = [=](int globalX, int phase) {
		if (_widthDrag) {
			_widthDrag(globalX, phase);
		}
	};
	_inner = _scroll->setOwnedWidget(
		object_ptr<Ui::VerticalLayout>(_scroll.data()));
	if (const auto viewport = _scroll->viewport()) {
		viewport->setAutoFillBackground(true);
		auto palette = viewport->palette();
		palette.setColor(QPalette::Window, QColor(230, 238, 232));
		viewport->setPalette(palette);
	}
	rebuild();
}

void Panel::setPeer(PeerData *peer) {
	if (peer == _peer) {
		_header->showPeer(peer);
		return;
	}
	_peer = peer;
	_page = int(Page::Home);
	for (auto &open : _sectionOpen) {
		open = false;
	}
	_memberTab = 0;
	if (peer) {
		_config = Store::Get(&_controller->session()).config(PeerKey(peer));
		_config.peerKey = PeerKey(peer);
		_config.chatId = BotChatId(peer);
	} else {
		_config = GroupConfig();
	}
	_header->showPeer(peer);
	refreshAuth();
	rebuild();
}

void Panel::goBack() {
	if (_page == int(Page::Home)) {
		return;
	}
	openPage(int(Page::Home));
}

void Panel::setWidthDrag(Fn<void(int globalX, int phase)> drag) {
	_widthDrag = std::move(drag);
}

void Panel::showPunish(PeerData *peer) {
	if (!peer) {
		return;
	}
	if (peer != _peer) {
		_peer = peer;
		_config = Store::Get(&_controller->session()).config(PeerKey(peer));
		_config.peerKey = PeerKey(peer);
		_config.chatId = BotChatId(peer);
		for (auto &open : _sectionOpen) {
			open = false;
		}
		_header->showPeer(peer);
		refreshAuth();
	}
	_sectionOpen[1] = true;
	openPage(int(Page::Punish));
}

void Panel::refreshAuth() {
	auto accountOk = false;
	if (const auto channel = _peer ? _peer->asChannel() : nullptr) {
		accountOk = channel->amCreator() || channel->hasAdminRights();
	} else if (const auto chat = _peer ? _peer->asChat() : nullptr) {
		accountOk = chat->amCreator() || chat->hasAdminRights();
	}
	const auto backend = Store::Get(&_controller->session()).backend();
	const auto matched = ResolveCurrentHostedBot(backend, _config);
	_botKnown = backend.linked && matched.has_value();
	_botOk = _botKnown && (matched->status != u"disabled"_q);
	const auto sendAsBot = _peer
		? Store::Get(&_controller->session()).selectedSendAsBot(PeerKey(_peer))
		: std::nullopt;
	const auto sendAsName = sendAsBot ? sendAsBot->name : QString();
	_header->setAuth(accountOk, _botKnown, _botOk, backend.linked, sendAsName);
	if (!_peer || !_config.bound || _config.token.isEmpty()) {
		return;
	}
	const auto token = _config.token;
	const auto chatId = _config.chatId;
	const auto epoch = ++_authEpoch;
	const auto guard = QPointer<Panel>(this);
	Runtime::Call(token, u"getMe"_q, QJsonObject(), [=](QJsonObject me, QString error) {
		if (!guard || epoch != _authEpoch) {
			return;
		}
		if (error.isEmpty()) {
			_config.botUserId = qint64(me.value(u"id"_q).toDouble());
			if (_config.botName.isEmpty()) {
				_config.botName = me.value(u"first_name"_q).toString();
			}
			if (_config.botUsername.isEmpty()) {
				_config.botUsername = me.value(u"username"_q).toString();
			}
		}
		const auto userId = _config.botUserId;
		if (!userId) {
			_botKnown = true;
			_header->setAuth(accountOk, true, false, Store::Get(&_controller->session()).backend().linked, sendAsName);
			return;
		}
		Runtime::Call(
			token,
			u"getChatMember"_q,
			QJsonObject{
				{ u"chat_id"_q, chatId },
				{ u"user_id"_q, double(userId) },
			},
			[=](QJsonObject result, QString memberError) {
				if (!guard || epoch != _authEpoch) {
					return;
				}
				const auto status = result.value(u"status"_q).toString();
				_botKnown = true;
				_botOk = memberError.isEmpty()
					&& (status == u"administrator"_q || status == u"creator"_q);
				_header->setAuth(accountOk, _botKnown, _botOk, Store::Get(&_controller->session()).backend().linked, sendAsName);
			});
	});
}

void Panel::startOneClickLink() {
	auto &store = Store::Get(&_controller->session());
	const auto backend = store.backend();
	const auto baseUrl = backend.baseUrl.isEmpty()
		? u"https://app.mile2026.top"_q
		: backend.baseUrl;
	const auto epoch = ++_linkPollEpoch;
	const auto guard = QPointer<Panel>(this);
	_controller->showToast(u"正在向你的 Telegram 发送弥勒后台确认消息…"_q);
	BackendClient::StartTelegramLoginPush(
		baseUrl,
		[=](QString chalCookie, QString csrf, bool alreadySent, QString err) {
			if (!guard || epoch != _linkPollEpoch) {
				return;
			}
			if (!err.isEmpty()) {
				_controller->showToast(u"一键关联失败（可点下方手动关联）："_q + err);
				return;
			}
			if (alreadySent) {
				_controller->showToast(u"确认消息已发送到你的 Telegram，请点击确认"_q);
				return;
			}
			_controller->showToast(u"请在 Telegram 机器人消息里点击「确认登录」"_q);
			const auto poll = std::make_shared<std::function<void(int)>>();
			*poll = [=](int attempts) {
				if (!guard || epoch != _linkPollEpoch || attempts <= 0) {
					return;
				}
				QTimer::singleShot(2000, guard.data(), [=] {
					if (!guard || epoch != _linkPollEpoch) {
						return;
					}
					BackendClient::PollTelegramLoginStatus(
						baseUrl,
						chalCookie,
						csrf,
						[=](QString status, QString pollErr) {
							if (!guard || epoch != _linkPollEpoch) {
								return;
							}
							if (!pollErr.isEmpty()) {
								return;
							}
							if (status == u"approved"_q) {
								BackendClient::RedeemTelegramLogin(
									baseUrl,
									chalCookie,
									csrf,
									[=](QString sessCookie, QString csrfToken, QJsonObject admin, QString redeemErr) {
										if (!guard) return;
										if (!redeemErr.isEmpty()) {
											_controller->showToast(u"关联兑换失败："_q + redeemErr);
											return;
										}
										auto &st = Store::Get(&_controller->session());
										auto cfg = st.backend();
										cfg.linked = true;
										cfg.baseUrl = baseUrl;
										cfg.sessionCookie = sessCookie;
										cfg.csrfToken = csrfToken;
										cfg.adminName = admin.value(u"displayName"_q).toString();
										cfg.adminRole = admin.value(u"role"_q).toString();
										cfg.adminTelegramId = admin.value(u"telegramUserId"_q).toString().toLongLong();
										st.setBackend(cfg);
										_controller->showToast(u"弥勒后台已关联"_q);
										syncBackendNow();
									});
							} else if (status == u"pending"_q || status.isEmpty()) {
								(*poll)(attempts - 1);
							} else {
								_controller->showToast(u"登录确认已取消或过期"_q);
							}
						});
				});
			};
			(*poll)(30);
		});
}

void Panel::syncBackendNow() {
	auto &store = Store::Get(&_controller->session());
	const auto backend = store.backend();
	if (!backend.linked) {
		return;
	}
	const auto guard = QPointer<Panel>(this);
	BackendClient::FetchBotsAndGroups(
		backend.baseUrl,
		backend.sessionCookie,
		backend.csrfToken,
		[=](std::vector<BackendBot> bots, std::vector<BackendGroup> groups, QString err) {
			if (!guard) return;
			if (!err.isEmpty()) {
				_controller->showToast(u"同步弥勒后台失败："_q + err);
				return;
			}
			auto &st = Store::Get(&_controller->session());
			auto cfg = st.backend();
			// Preserve any locally-stored tokens for cloned bots
			for (auto &nb : bots) {
				for (const auto &old : cfg.bots) {
					if (old.id == nb.id && !old.token.isEmpty()) {
						nb.token = old.token;
						nb.botUserId = old.botUserId;
						break;
					}
				}
			}
			cfg.bots = std::move(bots);
			cfg.groups = std::move(groups);
			st.setBackend(cfg);
			refreshAuth();
			rebuild();
		});
}

PeerData *Panel::peer() const {
	return _peer;
}

void Panel::paintEvent(QPaintEvent *e) {
	Painter p(this);
	p.fillRect(e->rect(), QColor(230, 238, 232));
}

void Panel::resizeEvent(QResizeEvent *e) {
	const auto bar = (_page == int(Page::Home))
		? st::mileHeaderHeight
		: st::milePageBarHeight;
	_header->setGeometry(0, 0, width(), bar);
	_scroll->setGeometry(0, bar, width(), std::max(0, height() - bar));
	if (_drag) {
		const auto grip = st::mileDragWidth;
		_drag->setGeometry(std::max(0, width() - grip), 0, grip, height());
		_drag->raise();
	}
	if (_inner) {
		_inner->resizeToWidth(width());
	}
	RpWidget::resizeEvent(e);
}

void Panel::openPage(int page) {
	_page = page;
	if (page == int(Page::Home)) {
		refreshAuth();
	}
	rebuild();
}

void Panel::rebuild() {
	if (_inner) {
		_scroll->takeWidget<Ui::VerticalLayout>().destroy();
	}
	_inner = _scroll->setOwnedWidget(
		object_ptr<Ui::VerticalLayout>(_scroll.data()));
	const auto page = Page(_page);
	if (page == Page::Home) {
		_header->showPeer(_peer);
	} else {
		_header->showTitle(PageTitle(page));
	}
	const auto guard = QPointer<Panel>(this);
	const auto host = std::make_shared<Host>(Host{
		.panel = guard,
		.controller = _controller,
		.peer = _peer,
		.config = &_config,
		.inner = _inner,
		.save = [=] {
			if (!guard) {
				return;
			}
			if (guard->_peer) {
				guard->_config.peerKey = PeerKey(guard->_peer);
				guard->_config.chatId = BotChatId(guard->_peer);
			}
			if (!guard->_config.peerKey) {
				return;
			}
			auto &store = Store::Get(&guard->_controller->session());
			store.write(guard->_config.peerKey, guard->_config);
			Runtime::Sync(store.accountId());
			guard->_controller->showToast(u"已保存"_q);
		},
		.refresh = [=] {
			if (!guard) {
				return;
			}
			QTimer::singleShot(0, guard.data(), [=] {
				if (guard) {
					guard->openPage(guard->_page);
				}
			});
		},
		.openPage = [=](int next) {
			if (!guard) {
				return;
			}
			QTimer::singleShot(0, guard.data(), [=] {
				if (guard) {
					guard->openPage(next);
				}
			});
		},
		.startOneClickLink = [=] {
			if (guard) {
				guard->startOneClickLink();
			}
		},
		.syncBackend = [=] {
			if (guard) {
				guard->syncBackendNow();
			}
		},
		.menu = &_menu,
		.memberTab = &_memberTab,
	});
	if (page == Page::Home) {
		const auto backend = Store::Get(&_controller->session()).backend();
		if (!backend.linked) {
			const auto card = _inner->add(
				object_ptr<Ui::VerticalLayout>(_inner),
				QMargins(12, 8, 12, 6));
			card->paintRequest() | rpl::on_next([=](QRect) {
				Painter p(card);
				p.setRenderHint(QPainter::Antialiasing, true);
				p.setPen(Qt::NoPen);
				p.setBrush(QColor(0xFF, 0xFF, 0xFF));
				p.drawRoundedRect(card->rect(), 14, 14);
			}, card->lifetime());
			card->add(
				object_ptr<Ui::FlatLabel>(
					card,
					rpl::single(u"关联弥勒助手后台"_q),
					st::boxTitle),
				QMargins(14, 14, 14, 4));
			card->add(
				object_ptr<Ui::FlatLabel>(
					card,
					rpl::single(u"关联后与弥勒网页后台共用一套数据，机器人由服务器 24 小时运行，关掉电脑也不停。"_q),
					st::boxDividerLabel),
				QMargins(14, 0, 14, 10));
			const auto oneClick = card->add(
				object_ptr<GreenActionButton>(card, u"用当前账号一键关联"_q, true),
				QMargins(14, 0, 14, 8));
			oneClick->setClickedCallback([=] {
				if (guard) {
					guard->startOneClickLink();
				}
			});
			const auto manualBtn = card->add(
				object_ptr<GreenActionButton>(card, u"手动填入后台地址与密钥"_q, false),
				QMargins(14, 0, 14, 14));
			manualBtn->setClickedCallback([=] {
				if (guard) {
					QTimer::singleShot(0, guard.data(), [=] {
						if (guard) {
							guard->openPage(int(Page::BackendLink));
						}
					});
				}
			});
		} else {
			const auto matched = ResolveCurrentHostedBot(backend, _config);
			const auto title = matched
				? ((matched->name.isEmpty() ? u"弥勒主机器人"_q : matched->name)
					+ (matched->username.isEmpty() ? QString() : (u" @"_q + matched->username)))
				: u"弥勒后台已同步"_q;
			const auto sub = matched
				? u"● 服务器运行中 · 实时同步"_q
				: u"点击右侧可管理后台连接与托管机器人"_q;
			const auto strip = _inner->add(object_ptr<HostedStatusStrip>(
				_inner,
				title,
				sub,
				u"设置"_q,
				true));
			strip->setClickedCallback([=] {
				if (guard) {
					QTimer::singleShot(0, guard.data(), [=] {
						if (guard) {
							guard->openPage(int(Page::Bind));
						}
					});
				}
			});
		}

		// Streamlined 常用群管 card: ONLY the 3 high-frequency practical modules
		const auto featuresCard = _inner->add(
			object_ptr<Ui::VerticalLayout>(_inner),
			QMargins(12, 8, 12, 8));
		featuresCard->paintRequest() | rpl::on_next([=](QRect) {
			Painter p(featuresCard);
			p.setRenderHint(QPainter::Antialiasing, true);
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(0xFF, 0xFF, 0xFF));
			p.drawRoundedRect(featuresCard->rect(), 14, 14);
		}, featuresCard->lifetime());

		featuresCard->add(
			object_ptr<Ui::FlatLabel>(
				featuresCard,
				rpl::single(u"常用群管（同步弥勒后台）"_q),
				st::boxDividerLabel),
			QMargins(14, 12, 14, 4));

		struct FeatureItem {
			QString title;
			QString subtitle;
			QString glyph;
			QColor bg;
			QColor fg;
			Page page;
		};
		const auto items = std::vector<FeatureItem>{
			{
				u"处罚中心"_q,
				u"封禁 / 禁言 / 解封 · 删除并封禁直跳"_q,
				u"罚"_q,
				QColor(0xFE, 0xE2, 0xE2),
				QColor(0xDC, 0x26, 0x26),
				Page::Punish,
			},
			{
				u"广告轮播 / 定时消息"_q,
				u"支持直接拖入图片、视频"_q,
				u"广"_q,
				QColor(0xFF, 0xED, 0xD5),
				QColor(0xEA, 0x58, 0x0C),
				Page::Schedule,
			},
			{
				u"档案模板 / 老师上下榜"_q,
				u"在岗状态、上榜资料管理"_q,
				u"档"_q,
				QColor(0xDC, 0xFC, 0xE7),
				QColor(0x16, 0xA3, 0x4A),
				Page::Archives,
			},
		};
		for (auto i = 0; i < int(items.size()); ++i) {
			const auto &item = items[i];
			const auto row = featuresCard->add(object_ptr<FeatureEntryRow>(
				featuresCard,
				item.title,
				item.subtitle,
				item.glyph,
				item.bg,
				item.fg,
				i + 1 < int(items.size())));
			const auto targetPage = int(item.page);
			row->setClickedCallback([=] {
				if (guard) {
					QTimer::singleShot(0, guard.data(), [=] {
						if (guard) {
							guard->openPage(targetPage);
						}
					});
				}
			});
		}

		// Prominent bottom button: 一键打开网页后台 -> https://app.mile2026.top/
		const auto portalBtn = _inner->add(
			object_ptr<WebPortalButton>(_inner),
			QMargins(0, 4, 0, 14));
		portalBtn->setClickedCallback([=] {
			QDesktopServices::openUrl(QUrl(u"https://app.mile2026.top/"_q));
		});
	} else {
		FillPage(host, page);
	}
	if (width() > 0) {
		const auto bar = (page == Page::Home)
			? st::mileHeaderHeight
			: st::milePageBarHeight;
		_header->setGeometry(0, 0, width(), bar);
		_scroll->setGeometry(0, bar, width(), std::max(0, height() - bar));
		if (_drag) {
			const auto grip = st::mileDragWidth;
			_drag->setGeometry(std::max(0, width() - grip), 0, grip, height());
			_drag->raise();
		}
		_inner->resizeToWidth(width());
	}
}

} // namespace Mile
