/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "ui/chat/choose_send_as.h"

#include "ayu/mile/mile_bot.h"
#include "ayu/mile/mile_store.h"
#include "styles/style_boxes.h"
#include "styles/style_layers.h"
#include "styles/style_widgets.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/checkbox.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"

#include <QtCore/QJsonObject>
#include <QtCore/QPointer>
#include <QtCore/QTimer>

#include "boxes/peer_list_box.h"
#include "data/data_group_call.h"
#include "data/data_peer.h"
#include "data/data_channel.h"
#include "data/data_peer_values.h"
#include "history/history.h"
#include "ui/controls/send_as_button.h"
#include "ui/text/text_utilities.h"
#include "ui/painter.h"
#include "window/window_session_controller.h"
#include "main/main_session.h"
#include "main/session/send_as_peers.h"
#include "lang/lang_keys.h"
#include "settings/sections/settings_premium.h"
#include "styles/style_calls.h"
#include "styles/style_chat_helpers.h"

namespace Ui {
namespace {

class Row final : public PeerListRow {
public:
	explicit Row(const Main::SendAsPeer &sendAsPeer);

	int paintNameIconGetWidth(
		Painter &p,
		Fn<void()> repaint,
		crl::time now,
		int nameLeft,
		int nameTop,
		int nameWidth,
		int availableWidth,
		int outerWidth,
		bool selected) override;

private:
	bool _premiumRequired = false;

};

class ListController final : public PeerListController {
public:
	ListController(
		std::vector<Main::SendAsPeer> list,
		not_null<PeerData*> selected);

	Main::Session &session() const override;
	void prepare() override;
	void rowClicked(not_null<PeerListRow*> row) override;

	[[nodiscard]] rpl::producer<not_null<PeerData*>> clicked() const;

private:
	std::unique_ptr<Row> createRow(const Main::SendAsPeer &sendAsPeer);

	std::vector<Main::SendAsPeer> _list;
	not_null<PeerData*> _selected;
	rpl::event_stream<not_null<PeerData*>> _clicked;

};

Row::Row(const Main::SendAsPeer &sendAsPeer)
: PeerListRow(sendAsPeer.peer)
, _premiumRequired(sendAsPeer.premiumRequired) {
}

int Row::paintNameIconGetWidth(
		Painter &p,
		Fn<void()> repaint,
		crl::time now,
		int nameLeft,
		int nameTop,
		int nameWidth,
		int availableWidth,
		int outerWidth,
		bool selected) {
	if (_premiumRequired && !peer()->session().premium()) {
		const auto &icon = st::emojiPremiumRequired;
		availableWidth -= icon.width();
		const auto x = nameLeft + std::min(nameWidth, availableWidth);
		icon.paint(p, x, nameTop, outerWidth);
		return icon.width();
	}
	return PeerListRow::paintNameIconGetWidth(
		p,
		std::move(repaint),
		now,
		nameLeft,
		nameTop,
		nameWidth,
		availableWidth,
		outerWidth,
		selected);
}

ListController::ListController(
	std::vector<Main::SendAsPeer> list,
	not_null<PeerData*> selected)
: PeerListController()
, _list(std::move(list))
, _selected(selected) {
	Data::AmPremiumValue(
		&selected->session()
	) | rpl::skip(1) | rpl::on_next([=] {
		const auto count = delegate()->peerListFullRowsCount();
		for (auto i = 0; i != count; ++i) {
			delegate()->peerListUpdateRow(
				delegate()->peerListRowAt(i));
		}
	}, lifetime());
}

Main::Session &ListController::session() const {
	return _selected->session();
}

std::unique_ptr<Row> ListController::createRow(
		const Main::SendAsPeer &sendAsPeer) {
	auto result = std::make_unique<Row>(sendAsPeer);
	if (sendAsPeer.peer->isSelf()) {
		result->setCustomStatus(
			tr::lng_group_call_join_as_personal(tr::now));
	} else if (sendAsPeer.peer->isMegagroup()) {
		result->setCustomStatus(tr::lng_send_as_anonymous_admin(tr::now));
	} else if (const auto channel = sendAsPeer.peer->asChannel()) {
		result->setCustomStatus(tr::lng_chat_status_subscribers(
			tr::now,
			lt_count,
			channel->membersCount()));
	}
	return result;
}

void ListController::prepare() {
	delegate()->peerListSetSearchMode(PeerListSearchMode::Disabled);
	for (const auto &sendAsPeer : _list) {
		auto row = createRow(sendAsPeer);
		const auto raw = row.get();
		delegate()->peerListAppendRow(std::move(row));
		if (sendAsPeer.peer == _selected) {
			delegate()->peerListSetRowChecked(raw, true);
			raw->finishCheckedAnimation();
		}
	}
	delegate()->peerListRefreshRows();
}

void ListController::rowClicked(not_null<PeerListRow*> row) {
	const auto peer = row->peer();
	if (peer == _selected) {
		return;
	}
	_clicked.fire_copy(peer);
}

rpl::producer<not_null<PeerData*>> ListController::clicked() const {
	return _clicked.events();
}

} // namespace

void ChooseSendAsBox(
		not_null<GenericBox*> box,
		const style::ChooseSendAs &st,
		std::vector<Main::SendAsPeer> list,
		not_null<PeerData*> chosen,
		Fn<bool(not_null<PeerData*>)> done) {
	Expects(ranges::contains(list, chosen, &Main::SendAsPeer::peer));
	Expects(done != nullptr);

	box->setWidth(st::groupCallJoinAsWidth);
	box->setTitle(tr::lng_send_as_title());
	box->addRow(object_ptr<Ui::FlatLabel>(
		box,
		tr::lng_group_call_join_as_about(),
		st.label));

	auto &lifetime = box->lifetime();
	const auto delegate = lifetime.make_state<
		PeerListContentDelegateSimple
	>();
	const auto controller = lifetime.make_state<ListController>(
		list,
		chosen);
	controller->setStyleOverrides(&st.list, nullptr);

	controller->clicked(
	) | rpl::on_next([=](not_null<PeerData*> peer) {
		const auto weak = base::make_weak(box);
		if (done(peer) && weak) {
			box->closeBox();
		}
	}, box->lifetime());

	const auto content = box->addRow(
		object_ptr<PeerListContent>(box, controller),
		style::margins());
	delegate->setContent(content);
	controller->setDelegate(delegate);
	box->addButton(tr::lng_box_done(), [=] { box->closeBox(); });
}

namespace {

QColor BotAvatarColor(const QString &seed) {
	static const QColor kPalette[] = {
		QColor(0x3B, 0x82, 0xF6),
		QColor(0x16, 0xA3, 0x4A),
		QColor(0xF9, 0x73, 0x16),
		QColor(0x8B, 0x5C, 0xF6),
		QColor(0x0D, 0x94, 0x88),
	};
	auto hash = uint(0);
	for (const auto ch : seed) {
		hash = hash * 33u + uint(ch.unicode());
	}
	return kPalette[hash % 5];
}

QImage MakeBotSendAsAvatar(const QString &name, int px) {
	QImage img(px, px, QImage::Format_ARGB32_Premultiplied);
	img.fill(Qt::transparent);
	QPainter p(&img);
	p.setRenderHint(QPainter::Antialiasing, true);
	p.setPen(Qt::NoPen);
	p.setBrush(BotAvatarColor(name));
	p.drawEllipse(0, 0, px, px);
	p.setPen(Qt::white);
	QFont f;
	f.setPixelSize(std::max(10, px * 45 / 100));
	f.setBold(true);
	p.setFont(f);
	const auto ch = name.trimmed().isEmpty() ? u"B"_q : name.trimmed().left(1);
	p.drawText(QRect(0, 0, px, px), Qt::AlignCenter, ch);
	return img;
}

class BotSectionHeader final : public Ui::RpWidget {
public:
	BotSectionHeader(QWidget *parent, int count)
	: RpWidget(parent)
	, _count(count) {
		resize(width(), 34);
	}

	void setCount(int count) {
		_count = count;
		update();
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		Painter p(this);
		p.fillRect(18, 0, std::max(0, width() - 36), st::lineWidth, st::shadowFg);
		p.setFont(st::normalFont);
		p.setPen(st::windowSubTextFg);
		p.drawText(
			QRect(18, 8, std::max(0, width() - 100), 22),
			Qt::AlignLeft | Qt::AlignVCenter,
			u"发言机器人 · 每个群独立绑定"_q);
		p.drawText(
			QRect(width() - 88, 8, 70, 22),
			Qt::AlignRight | Qt::AlignVCenter,
			u"共 %1 个"_q.arg(_count));
	}

private:
	int _count = 0;

};

class BotDeleteButton final : public Ui::AbstractButton {
public:
	explicit BotDeleteButton(QWidget *parent)
	: AbstractButton(parent) {
		resize(28, 28);
		setCursor(style::cur_pointer);
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		Painter p(this);
		p.setRenderHint(QPainter::Antialiasing, true);
		if (isOver()) {
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(0xFE, 0xE2, 0xE2));
			p.drawEllipse(2, 2, width() - 4, height() - 4);
			p.setPen(QColor(0xDC, 0x26, 0x26));
		} else {
			p.setPen(QColor(0x94, 0xA3, 0xB8));
		}
		p.setFont(st::semiboldFont);
		p.drawText(rect(), Qt::AlignCenter, u"×"_q);
	}

};

class BotSendAsRow final : public Ui::AbstractButton {
public:
	BotSendAsRow(
		QWidget *parent,
		not_null<Main::Session*> session,
		const Mile::SendAsBot &bot,
		bool selected,
		const QString &otherGroupTitle,
		Fn<void()> onDelete)
	: AbstractButton(parent)
	, _session(session)
	, _bot(bot)
	, _selected(selected)
	, _otherGroupTitle(otherGroupTitle)
	, _delete(this) {
		resize(width(), 56);
		_delete->setClickedCallback(std::move(onDelete));
		auto &store = Mile::Store::Get(_session);
		store.ensureBotAvatar(_bot);
		store.botAvatarChanges(
		) | rpl::on_next([=](qint64) {
			update();
		}, lifetime());
	}

protected:
	void resizeEvent(QResizeEvent *e) override {
		_delete->moveToRight(10, (height() - _delete->height()) / 2);
		AbstractButton::resizeEvent(e);
	}

	void paintEvent(QPaintEvent *e) override {
		Painter p(this);
		p.setRenderHint(QPainter::Antialiasing, true);
		if (isOver()) {
			p.fillRect(rect(), st::windowBgOver);
		}
		const auto avatarSize = 36;
		const auto left = 18;
		const auto top = (height() - avatarSize) / 2;
		const auto color = BotAvatarColor(_bot.name + _bot.username);
		if (_selected) {
			p.setPen(QPen(QColor(0x3B, 0x82, 0xF6), 2));
			p.setBrush(Qt::NoBrush);
			p.drawEllipse(left - 3, top - 3, avatarSize + 6, avatarSize + 6);
		}
		const auto botId = Mile::ExtractBotUserId(_bot.token, _bot.botUserId);
		const auto dpr = style::DevicePixelRatio();
		auto avatarImg = Mile::Store::Get(_session).botAvatar(botId, avatarSize * dpr);
		if (!avatarImg.isNull()) {
			avatarImg.setDevicePixelRatio(dpr);
			p.drawImage(left, top, avatarImg);
		} else {
			p.setPen(Qt::NoPen);
			p.setBrush(color);
			p.drawEllipse(left, top, avatarSize, avatarSize);
			p.setPen(Qt::white);
			p.setFont(st::semiboldFont);
			const auto ch = _bot.name.isEmpty() ? u"B"_q : _bot.name.left(1);
			p.drawText(QRect(left, top, avatarSize, avatarSize), Qt::AlignCenter, ch);
		}

		QString badgeText;
		QColor badgeBg;
		QColor badgeFg;
		if (_selected) {
			badgeText = u"本群已绑"_q;
			badgeBg = QColor(0xD1, 0xFA, 0xE5);
			badgeFg = QColor(0x16, 0xA3, 0x4A);
		} else if (!_otherGroupTitle.isEmpty()) {
			const auto shortTitle = (_otherGroupTitle.size() > 5)
				? (_otherGroupTitle.left(5) + u"…"_q)
				: _otherGroupTitle;
			badgeText = u"已绑: "_q + shortTitle;
			badgeBg = QColor(0xF1, 0xF5, 0xF9);
			badgeFg = QColor(0x64, 0x74, 0x8B);
		} else {
			badgeText = u"未绑群"_q;
			badgeBg = QColor(0xF1, 0xF5, 0xF9);
			badgeFg = QColor(0x94, 0xA3, 0xB8);
		}
		p.setFont(st::normalFont);
		const auto badgeW = std::min(110, st::normalFont->width(badgeText) + 16);
		const auto badgeH = 22;
		const auto badgeRight = width() - 44;
		const auto badgeLeft = std::max(left + avatarSize + 60, badgeRight - badgeW);
		const auto badgeRect = QRect(badgeLeft, (height() - badgeH) / 2, badgeRight - badgeLeft, badgeH);
		p.setPen(Qt::NoPen);
		p.setBrush(badgeBg);
		p.drawRoundedRect(badgeRect, badgeH / 2, badgeH / 2);
		p.setPen(badgeFg);
		p.drawText(badgeRect, Qt::AlignCenter, st::normalFont->elided(badgeText, badgeRect.width() - 8));

		const auto textLeft = left + avatarSize + 12;
		const auto textW = std::max(0, badgeLeft - textLeft - 8);
		p.setPen(_selected ? QColor(0x25, 0x63, 0xEB) : st::windowFg->c);
		p.setFont(st::semiboldFont);
		p.drawText(
			QRect(textLeft, 9, textW, 20),
			Qt::AlignLeft | Qt::AlignVCenter,
			st::semiboldFont->elided(_bot.name, textW));
		p.setPen(st::windowSubTextFg);
		p.setFont(st::normalFont);
		const auto sub = _bot.username.isEmpty()
			? u"Bot API 机器人"_q
			: (u"@"_q + _bot.username);
		p.drawText(
			QRect(textLeft, 29, textW, 18),
			Qt::AlignLeft | Qt::AlignVCenter,
			st::normalFont->elided(sub, textW));
	}

private:
	not_null<Main::Session*> _session;
	Mile::SendAsBot _bot;
	bool _selected = false;
	QString _otherGroupTitle;
	object_ptr<BotDeleteButton> _delete;

};

class AddBotRow final : public Ui::AbstractButton {
public:
	explicit AddBotRow(QWidget *parent)
	: AbstractButton(parent) {
		resize(width(), 50);
		setCursor(style::cur_pointer);
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		Painter p(this);
		p.setRenderHint(QPainter::Antialiasing, true);
		if (isOver()) {
			p.fillRect(rect(), st::windowBgOver);
		}
		const auto iconSize = 32;
		const auto left = 20;
		const auto top = (height() - iconSize) / 2;
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(0xEB, 0xF5, 0xFF));
		p.drawEllipse(left, top, iconSize, iconSize);
		p.setPen(QColor(0x25, 0x63, 0xEB));
		p.setFont(st::semiboldFont);
		p.drawText(QRect(left, top, iconSize, iconSize), Qt::AlignCenter, u"+"_q);

		const auto textLeft = left + iconSize + 14;
		p.setPen(QColor(0x25, 0x63, 0xEB));
		p.setFont(st::semiboldFont);
		p.drawText(
			QRect(textLeft, 0, std::max(0, width() - textLeft - 18), height()),
			Qt::AlignLeft | Qt::AlignVCenter,
			u"添加新机器人（粘贴 Token）"_q);
	}

};

void ShowAddSendAsBotBox(
		std::shared_ptr<ChatHelpers::Show> show,
		not_null<Main::Session*> session,
		uint64 peerKey,
		const QString &groupTitle) {
	show->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setWidth(st::boxWidth);
		box->setTitle(rpl::single(u"添加发言机器人"_q));

		box->addRow(
			object_ptr<Ui::FlatLabel>(
				box,
				rpl::single(u"Bot Token"_q),
				st::boxDividerLabel),
			style::margins(22, 6, 22, 4));

		const auto tokenField = box->addRow(
			object_ptr<Ui::InputField>(
				box,
				st::defaultInputField,
				rpl::single(u"粘贴 BotFather 发给你的 Token"_q),
				QString()),
			style::margins(22, 0, 22, 8));

		const auto statusLabel = box->addRow(
			object_ptr<Ui::FlatLabel>(
				box,
				rpl::single(u"粘贴 Token 后自动识别机器人，或直接点击「保存并绑定」"_q),
				st::boxDividerLabel),
			style::margins(22, 0, 22, 10));

		const auto bindCheck = box->addRow(
			object_ptr<Ui::Checkbox>(
				box,
				u"绑定到当前群「%1」并立即切换"_q.arg(groupTitle),
				true,
				st::defaultBoxCheckbox),
			style::margins(22, 2, 22, 10));
		bindCheck->setAllowTextLines();

		box->addRow(
			object_ptr<Ui::FlatLabel>(
				box,
				rpl::single(u"每个群独立记住绑定的机器人，切换群聊自动切换，互不干扰；支持文字、回复、图片、视频及 50MB 内文件。"_q),
				st::boxDividerLabel),
			style::margins(22, 0, 22, 8));

		const auto previewEpoch = std::make_shared<int>(0);
		const auto busy = std::make_shared<bool>(false);
		const auto boxGuard = QPointer<Ui::GenericBox>(box.get());
		const auto fieldGuard = QPointer<Ui::InputField>(tokenField);
		const auto statusGuard = QPointer<Ui::FlatLabel>(statusLabel);
		const auto checkGuard = QPointer<Ui::Checkbox>(bindCheck);

		const auto timer = new QTimer(box.get());
		timer->setSingleShot(true);
		timer->setInterval(450);
		QObject::connect(timer, &QTimer::timeout, box.get(), [=] {
			if (!boxGuard || !fieldGuard || !statusGuard) {
				return;
			}
			const auto tok = fieldGuard->getLastText().trimmed();
			if (!tok.contains(QLatin1Char(':')) || tok.size() < 20) {
				return;
			}
			const auto myEpoch = ++(*previewEpoch);
			statusGuard->setText(u"正在识别机器人…"_q);
			Mile::Runtime::Call(
				tok,
				u"getMe"_q,
				QJsonObject(),
				[=](QJsonObject result, QString error) {
					if (!boxGuard || !statusGuard || myEpoch != *previewEpoch) {
						return;
					}
					if (!error.isEmpty()) {
						statusGuard->setText(u"识别失败："_q + error);
						return;
					}
					const auto name = result.value(u"first_name"_q).toString().trimmed();
					const auto uname = result.value(u"username"_q).toString().trimmed();
					statusGuard->setText(uname.isEmpty()
						? u"✓ 已识别机器人："_q + name
						: u"✓ 已识别机器人：%1 (@%2)"_q.arg(name, uname));
				});
		});

		tokenField->changes(
		) | rpl::on_next([=] {
			if (timer) {
				timer->start();
			}
		}, box->lifetime());

		box->addButton(rpl::single(u"保存并绑定"_q), [=] {
			if (!boxGuard || !fieldGuard || !statusGuard || *busy) {
				return;
			}
			const auto tok = fieldGuard->getLastText().trimmed();
			if (!tok.contains(QLatin1Char(':')) || tok.size() < 20) {
				statusGuard->setText(u"Token 格式不正确，请粘贴完整的 BotFather Token"_q);
				return;
			}
			*busy = true;
			statusGuard->setText(u"正在验证并保存机器人…"_q);
			const auto bindNow = checkGuard ? checkGuard->checked() : true;
			Mile::Runtime::Call(
				tok,
				u"getMe"_q,
				QJsonObject(),
				[=](QJsonObject result, QString error) {
					*busy = false;
					if (!error.isEmpty()) {
						if (statusGuard) {
							statusGuard->setText(u"验证失败："_q + error);
						}
						show->showToast(u"验证失败："_q + error);
						return;
					}
					Mile::SendAsBot bot;
					bot.token = tok;
					bot.name = result.value(u"first_name"_q).toString().trimmed();
					bot.username = result.value(u"username"_q).toString().trimmed();
					bot.botUserId = qint64(result.value(u"id"_q).toDouble());
					if (bot.name.isEmpty()) {
						bot.name = bot.username.isEmpty() ? u"机器人"_q : (u"@"_q + bot.username);
					}
					auto &store = Mile::Store::Get(session);
					store.addSavedBot(bot);
					if (bindNow) {
						store.setSelectedSendAsBot(peerKey, bot.token, groupTitle);
						show->showToast(u"已绑定并切换为机器人："_q + bot.name);
					} else {
						show->showToast(u"已添加到机器人库："_q + bot.name);
					}
					if (boxGuard) {
						boxGuard->closeBox();
					}
				});
		});
		box->addButton(tr::lng_cancel(), [=] {
			if (boxGuard) {
				boxGuard->closeBox();
			}
		});
		box->setFocusCallback([=] {
			if (fieldGuard) {
				fieldGuard->setFocusFast();
			}
		});
	}));
}

} // namespace

void SetupSendAsButton(
		not_null<SendAsButton*> button,
		const style::ChooseSendAs &st,
		rpl::producer<PeerData*> active,
		std::shared_ptr<ChatHelpers::Show> show) {
	using namespace rpl::mappers;
	const auto current = button->lifetime().make_state<
		rpl::variable<PeerData*>
	>(std::move(active));
	button->setClickedCallback([=, &st] {
		const auto peer = current->current();
		if (!peer) {
			return;
		}
		const auto key = Main::SendAsKey{ peer, Main::SendAsType::Message };
		const auto session = &peer->session();
		const auto &list = session->sendAsPeers().list(key);
		const auto isGroup = peer->isChat() || peer->isMegagroup();
		const auto peerKey = Mile::PeerKey(peer);
		const auto groupTitle = peer->name();
		const auto mileBots = isGroup
			? Mile::Store::Get(session).availableBotsForSendAs(peerKey)
			: std::vector<Mile::SendAsBot>();
		if (!isGroup && list.size() < 2) {
			return;
		}
		const auto done = [=](not_null<PeerData*> sendAs) {
			const auto i = ranges::find(
				list,
				sendAs,
				&Main::SendAsPeer::peer);
			if (i != end(list)
				&& i->premiumRequired
				&& !sendAs->session().premium()) {
				Settings::ShowPremiumPromoToast(
					show,
					tr::lng_send_as_premium_required(
						tr::now,
						lt_link,
						tr::link(
							tr::bold(
								tr::lng_send_as_premium_required_link(
									tr::now))),
						tr::marked),
					u"send_as"_q);
				return false;
			}
			Mile::Store::Get(session).setSelectedSendAsBot(peerKey, {});
			if (peer->isChannel() && list.size() >= 2) {
				session->sendAsPeers().saveChosen(peer, sendAs);
			}
			return true;
		};
		show->show(Box([=, &st](not_null<Ui::GenericBox*> box) {
			Ui::ChooseSendAsBox(
				box,
				st,
				list,
				session->sendAsPeers().resolveChosen(peer),
				done);
			if (isGroup) {
				const auto &store = Mile::Store::Get(session);
				const auto selectedTok = store.selectedSendAsBotToken(peerKey);
				const auto countState = std::make_shared<int>(int(mileBots.size()));
				const auto header = box->addRow(
					object_ptr<BotSectionHeader>(box, *countState),
					style::margins(0, 8, 0, 2));
				const auto headerGuard = QPointer<BotSectionHeader>(header);
				const auto boxGuard = QPointer<Ui::GenericBox>(box.get());
				for (const auto &bot : mileBots) {
					const auto otherGroup = (bot.token == selectedTok)
						? QString()
						: store.boundGroupTitleForBot(bot.token, peerKey);
					const auto rowPtr = std::make_shared<QPointer<BotSendAsRow>>();
					const auto row = box->addRow(
						object_ptr<BotSendAsRow>(
							box,
							session,
							bot,
							bot.token == selectedTok,
							otherGroup,
							[=, token = bot.token, botName = bot.name] {
								Mile::Store::Get(session).removeSavedBot(token);
								if (*rowPtr) {
									(*rowPtr)->hide();
								}
								if (*countState > 0) {
									--(*countState);
								}
								if (headerGuard) {
									headerGuard->setCount(*countState);
								}
								show->showToast(u"已删除机器人："_q + botName);
							}),
						style::margins());
					*rowPtr = row;
					row->setClickedCallback([=, token = bot.token] {
						Mile::Store::Get(session).setSelectedSendAsBot(
							peerKey,
							token,
							groupTitle);
						if (boxGuard) {
							boxGuard->closeBox();
						}
					});
				}
				const auto addRow = box->addRow(
					object_ptr<AddBotRow>(box),
					style::margins(0, 2, 0, 4));
				addRow->setClickedCallback([=] {
					if (boxGuard) {
						boxGuard->closeBox();
					}
					ShowAddSendAsBotBox(show, session, peerKey, groupTitle);
				});
			}
		}));
	});

	const auto size = st.button.size;
	auto userpic = current->value(
	) | rpl::filter([=](PeerData *peer) {
		return peer && (peer->isChannel() || peer->isChat());
	}) | rpl::map([=](not_null<PeerData*> peer) {
		const auto channel = peer->asChannel();
		const auto peerKey = Mile::PeerKey(peer);

		auto updates = rpl::single(
			rpl::empty
		) | rpl::then(rpl::merge(
			peer->session().sendAsPeers().updated(
			) | rpl::filter(
				_1 == Main::SendAsKey(peer, Main::SendAsType::Message)
			) | rpl::to_empty,
			Mile::Store::Get(&peer->session()).sendAsBotChanges(
			) | rpl::to_empty,
			Mile::Store::Get(&peer->session()).botAvatarChanges(
			) | rpl::to_empty));

		auto rights = channel
			? (channel->adminRightsValue() | rpl::to_empty | rpl::type_erased)
			: (rpl::single(rpl::empty) | rpl::type_erased);

		return rpl::combine(
			std::move(updates),
			std::move(rights)
		) | rpl::map([=]() -> rpl::producer<QImage> {
			if (const auto bot = Mile::Store::Get(&peer->session()).selectedSendAsBot(peerKey)) {
				auto &store = Mile::Store::Get(&peer->session());
				store.ensureBotAvatar(*bot);
				const auto botId = Mile::ExtractBotUserId(bot->token, bot->botUserId);
				auto img = store.botAvatar(botId, size * style::DevicePixelRatio());
				if (!img.isNull()) {
					return rpl::single(std::move(img));
				}
				return rpl::single(MakeBotSendAsAvatar(
					bot->name,
					size * style::DevicePixelRatio()));
			}
			const auto chosen = peer->session().sendAsPeers().resolveChosen(peer);
			return Data::PeerUserpicImageValue(
				chosen,
				size * style::DevicePixelRatio());
		}) | rpl::flatten_latest();
	}) | rpl::flatten_latest();

	std::move(
		userpic
	) | rpl::on_next([=](QImage &&userpic) {
		button->setUserpic(std::move(userpic));
	}, button->lifetime());
}

void SetupSendAsButton(
		not_null<SendAsButton*> button,
		const style::ChooseSendAs &st,
		std::shared_ptr<Data::GroupCall> videoStream,
		std::shared_ptr<ChatHelpers::Show> show) {
	const auto peer = videoStream->peer();
	const auto type = Main::SendAsType::VideoStream;
	const auto key = Main::SendAsKey{ peer, type };
	button->setClickedCallback([=, &st] {
		const auto session = &peer->session();
		const auto &list = session->sendAsPeers().list(key);
		if (list.size() < 2) {
			return;
		}
		const auto done = [=](not_null<PeerData*> sendAs) {
			videoStream->saveSendAs(sendAs);
			return true;
		};
		show->show(Box(
			Ui::ChooseSendAsBox,
			st,
			list,
			videoStream->resolveSendAs(),
			done));
	});

	const auto size = st.button.size;
	auto userpic = videoStream->sendAsValue(
	) | rpl::distinct_until_changed(
	) | rpl::map([=](not_null<PeerData*> chosen) {
		return Data::PeerUserpicImageValue(
			chosen,
			size * style::DevicePixelRatio());
	}) | rpl::flatten_latest();

	std::move(
		userpic
	) | rpl::on_next([=](QImage &&userpic) {
		button->setUserpic(std::move(userpic));
	}, button->lifetime());
}

void SetupSendAsButton(
		not_null<SendAsButton*> button,
		const style::ChooseSendAs &st,
		not_null<Window::SessionController*> window) {
	auto active = window->activeChatValue(
	) | rpl::map([=](Dialogs::Key key) {
		return key.history() ? key.history()->peer.get() : nullptr;
	});
	SetupSendAsButton(button, st, std::move(active), window->uiShow());
}

} // namespace Ui
