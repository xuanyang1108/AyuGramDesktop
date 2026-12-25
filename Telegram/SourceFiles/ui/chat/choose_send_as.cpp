/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "ui/chat/choose_send_as.h"

#include "ayu/mile/mile_store.h"
#include "ui/widgets/buttons.h"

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

QImage MakeBotSendAsAvatar(const QString &name, int px) {
	QImage img(px, px, QImage::Format_ARGB32_Premultiplied);
	img.fill(Qt::transparent);
	QPainter p(&img);
	p.setRenderHint(QPainter::Antialiasing, true);
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(0x16, 0xA3, 0x4A));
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

class BotSendAsRow final : public Ui::AbstractButton {
public:
	BotSendAsRow(
		QWidget *parent,
		const Mile::SendAsBot &bot,
		bool selected)
	: AbstractButton(parent)
	, _bot(bot)
	, _selected(selected) {
		resize(width(), 52);
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		Painter p(this);
		if (isOver()) {
			p.fillRect(rect(), st::windowBgOver);
		}
		const auto avatarSize = 36;
		const auto left = 18;
		const auto top = (height() - avatarSize) / 2;
		p.setRenderHint(QPainter::Antialiasing, true);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(0x16, 0xA3, 0x4A));
		p.drawEllipse(left, top, avatarSize, avatarSize);
		p.setPen(Qt::white);
		p.setFont(st::semiboldFont);
		const auto ch = _bot.name.isEmpty() ? u"B"_q : _bot.name.left(1);
		p.drawText(QRect(left, top, avatarSize, avatarSize), Qt::AlignCenter, ch);

		const auto textLeft = left + avatarSize + 12;
		const auto textW = std::max(0, width() - textLeft - 42);
		p.setPen(st::windowFg);
		p.setFont(st::semiboldFont);
		p.drawText(
			QRect(textLeft, 7, textW, 20),
			Qt::AlignLeft | Qt::AlignVCenter,
			st::semiboldFont->elided(_bot.name, textW));
		p.setPen(st::windowSubTextFg);
		p.setFont(st::normalFont);
		const auto sub = _bot.username.isEmpty()
			? u"Bot API 机器人身份"_q
			: (u"@"_q + _bot.username + u" · Bot API"_q);
		p.drawText(
			QRect(textLeft, 27, textW, 18),
			Qt::AlignLeft | Qt::AlignVCenter,
			st::normalFont->elided(sub, textW));

		if (_selected) {
			p.setPen(QColor(0x16, 0xA3, 0x4A));
			p.setFont(st::semiboldFont);
			p.drawText(
				QRect(width() - 36, 0, 24, height()),
				Qt::AlignCenter,
				u"✓"_q);
		}
	}

private:
	Mile::SendAsBot _bot;
	bool _selected = false;

};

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
		const auto mileBots = isGroup
			? Mile::Store::Get(session).availableBotsForSendAs(peerKey)
			: std::vector<Mile::SendAsBot>();
		if (list.size() + mileBots.size() < 2) {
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
			if (!mileBots.empty()) {
				const auto selectedTok = Mile::Store::Get(session).selectedSendAsBotToken(peerKey);
				box->addRow(
					object_ptr<Ui::FlatLabel>(
						box,
						u"机器人身份发言（通过 Bot API 发送）"_q,
						st.label),
					style::margins(18, 12, 18, 4));
				for (const auto &bot : mileBots) {
					const auto row = box->addRow(
						object_ptr<BotSendAsRow>(
							box,
							bot,
							bot.token == selectedTok),
						style::margins());
					row->setClickedCallback([=, token = bot.token] {
						Mile::Store::Get(session).setSelectedSendAsBot(peerKey, token);
						box->closeBox();
					});
				}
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
			) | rpl::to_empty));

		auto rights = channel
			? (channel->adminRightsValue() | rpl::to_empty | rpl::type_erased)
			: (rpl::single(rpl::empty) | rpl::type_erased);

		return rpl::combine(
			std::move(updates),
			std::move(rights)
		) | rpl::map([=]() -> rpl::producer<QImage> {
			if (const auto bot = Mile::Store::Get(&peer->session()).selectedSendAsBot(peerKey)) {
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
