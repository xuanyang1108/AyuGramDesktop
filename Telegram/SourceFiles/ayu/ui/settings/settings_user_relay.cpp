// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/ui/settings/settings_user_relay.h"

#include "ayu/features/user_relay/collect_controller.h"
#include "ayu/features/user_relay/relay_controller.h"
#include "base/call_delayed.h"
#include "base/unique_qptr.h"
#include "ayu/ui/settings/settings_main.h"
#include "boxes/peer_list_box.h"
#include "boxes/peer_list_controllers.h"
#include "data/data_forum.h"
#include "data/data_forum_topic.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "dialogs/dialogs_search_from_controllers.h"
#include "main/main_session.h"
#include "settings/settings_builder.h"
#include "settings/settings_common.h"
#include "styles/style_layers.h"
#include "styles/style_menu_icons.h"
#include "styles/style_settings.h"
#include "styles/style_widgets.h"
#include "styles/style_window.h"
#include "ui/layers/generic_box.h"
#include "ui/qt_object_factory.h"
#include "ui/vertical_list.h"
#include "ui/effects/animations.h"
#include "data/data_changes.h"
#include "ui/empty_userpic.h"
#include "ui/painter.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/checkbox.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "ui/widgets/scroll_area.h"
#include "ui/wrap/slide_wrap.h"
#include "ui/wrap/vertical_layout.h"
#include "core/file_utilities.h"
#include "mainwindow.h"
#include "window/window_session_controller.h"

#include <QMouseEvent>
#include <QPainter>

#include <QDateTime>
#include <QDateTimeEdit>
#include <QPalette>
#include <QPointer>
#include <QTimeZone>

#include <algorithm>

namespace Settings {
namespace {

using namespace Builder;
using namespace UserRelay;

[[nodiscard]] QColor PanelBackground() {
	return QColor(228, 242, 232);
}

void UsePanelBackground(not_null<QWidget*> widget) {
	auto palette = widget->palette();
	const auto bg = PanelBackground();
	palette.setColor(QPalette::Window, bg);
	palette.setColor(QPalette::Base, bg);
	widget->setPalette(palette);
	widget->setAutoFillBackground(true);
}

[[nodiscard]] QTimeZone BeijingZone() {
	return QTimeZone(QByteArray("Asia/Shanghai"));
}

[[nodiscard]] QDateTime WallAsLocal(std::int64_t unixTime) {
	const auto zone = BeijingZone();
	const auto real = zone.isValid()
		? QDateTime::fromSecsSinceEpoch(unixTime, zone)
		: QDateTime::fromSecsSinceEpoch(unixTime, Qt::LocalTime);
	return QDateTime(real.date(), real.time(), Qt::LocalTime);
}

[[nodiscard]] std::int64_t WallToUnix(QDate date, QTime time) {
	const auto zone = BeijingZone();
	if (!zone.isValid()) {
		return QDateTime(date, time, Qt::LocalTime).toSecsSinceEpoch();
	}
	return QDateTime(date, time, zone).toSecsSinceEpoch();
}

[[nodiscard]] QString FormatStart(std::int64_t unixTime) {
	return WallAsLocal(unixTime).toString(u"yyyy-MM-dd HH:mm"_q);
}

[[nodiscard]] QString UserLabel(const RuleFields &fields) {
	if (!fields.sourceUserTitle.empty()) {
		return QString::fromStdString(fields.sourceUserTitle);
	} else if (fields.sourceUserId) {
		return QString::number(fields.sourceUserId);
	} else if (!fields.sourceUsername.empty()) {
		return u"@"_q + QString::fromStdString(fields.sourceUsername);
	}
	return u"未选择"_q;
}

[[nodiscard]] QString PeerLabel(const std::string &title) {
	return title.empty() ? u"未选择"_q : QString::fromStdString(title);
}

[[nodiscard]] QString TopicLabel(const RuleFields &fields) {
	if (!fields.targetPeerId) {
		return u"先选择目标群"_q;
	} else if (!fields.targetIsForum) {
		return u"这个群没有话题"_q;
	} else if (!fields.targetTopicId) {
		return u"请选择话题"_q;
	} else if (!fields.targetTopicTitle.empty()) {
		return QString::fromStdString(fields.targetTopicTitle);
	} else if (fields.targetTopicId == Data::ForumTopic::kGeneralId) {
		return u"常规"_q;
	}
	return u"话题 "_q + QString::number(fields.targetTopicId);
}

[[nodiscard]] QString RuleTitle(const RuleFields &fields) {
	auto source = fields.sourceTitle.empty()
		? u"来源群/频道"_q
		: QString::fromStdString(fields.sourceTitle);
	if (fields.sources.size() > 1) {
		source = QString::number(fields.sources.size()) + u" 个来源"_q;
	}
	if (!NeedsSourceUser(fields) && UserLabel(fields) == u"未选择"_q) {
		auto target = fields.targetTitle.empty()
			? u"目标群"_q
			: QString::fromStdString(fields.targetTitle);
		if (fields.targets.size() > 1) {
			target = QString::number(fields.targets.size()) + u" 个目标群"_q;
		}
		auto text = source + u" → "_q + target;
		if (fields.targetIsForum && fields.targetTopicId) {
			text += u" / "_q + TopicLabel(fields);
		}
		return text;
	}
	auto target = fields.targetTitle.empty()
		? u"目标群"_q
		: QString::fromStdString(fields.targetTitle);
	if (fields.targets.size() > 1) {
		target = QString::number(fields.targets.size()) + u" 个目标群"_q;
	}
	auto text = source + u" · "_q + UserLabel(fields) + u" → "_q + target;
	if (fields.targetIsForum && fields.targetTopicId) {
		text += u" / "_q + TopicLabel(fields);
	}
	return text;
}

void ApplyUserText(RuleFields &fields, const QString &raw) {
	auto text = raw.trimmed();
	if (text.startsWith('@')) {
		text = text.mid(1);
	}
	auto numeric = false;
	const auto asId = text.toULongLong(&numeric);
	if (text.isEmpty()) {
		fields.sourceUserId = 0;
		fields.sourceUsername.clear();
		fields.sourceUserTitle.clear();
		return;
	} else if (numeric) {
		if (fields.sourceUserId != asId) {
			fields.sourceUsername.clear();
			fields.sourceUserTitle = text.toStdString();
		}
		fields.sourceUserId = asId;
		return;
	}
	const auto normalized = text.toLower().toStdString();
	if (NormalizeUsername(fields.sourceUsername) != normalized) {
		fields.sourceUserId = 0;
		fields.sourceUserTitle = text.toStdString();
	}
	fields.sourceUsername = normalized;
}

void PickTopic(
		std::shared_ptr<Ui::Show> show,
		not_null<PeerData*> peer,
		Fn<void(not_null<Data::ForumTopic*>)> chosen) {
	const auto forum = peer->forum();
	if (!forum) {
		show->showToast(u"请先打开一次这个群，等话题列表加载出来"_q);
		return;
	}
	forum->requestTopics();
	const auto weak = std::make_shared<base::weak_qptr<Ui::BoxContent>>();
	auto callback = [=](not_null<Data::Thread*> thread) {
		if (const auto topic = thread->asTopic()) {
			if (const auto strong = *weak) {
				strong->closeBox();
			}
			chosen(topic);
		}
	};
	*weak = show->show(Box<PeerListBox>(
		std::make_unique<ChooseTopicBoxController>(
			forum,
			std::move(callback)),
		[=](not_null<PeerListBox*> box) {
			box->setTitle(rpl::single(u"选择话题"_q));
			box->addButton(rpl::single(u"取消"_q), [=] {
				box->closeBox();
			});
		}));
}

class SectionBox final : public Ui::RpWidget {
public:
	SectionBox(QWidget *parent)
	: RpWidget(parent)
	, _inner(Ui::CreateChild<Ui::VerticalLayout>(this)) {
		_inner->heightValue() | rpl::on_next([=](int height) {
			const auto wanted = height + _pad.top() + _pad.bottom();
			if (!_inResize && width() > 0 && this->height() != wanted) {
				resize(width(), wanted);
			}
		}, _inner->lifetime());
	}

	[[nodiscard]] not_null<Ui::VerticalLayout*> inner() const {
		return _inner;
	}

protected:
	int resizeGetHeight(int newWidth) override {
		_inResize = true;
		const auto innerWidth = std::max(
			newWidth - _pad.left() - _pad.right(),
			1);
		_inner->resizeToWidth(innerWidth);
		_inner->moveToLeft(_pad.left(), _pad.top(), newWidth);
		_inResize = false;
		return _pad.top() + _inner->height() + _pad.bottom();
	}

	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(st::shadowFg);
		p.setBrush(PanelBackground());
		p.drawRoundedRect(
			QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5),
			st::boxRadius,
			st::boxRadius);
	}

private:
	const style::margins _pad = style::margins(
		st::boxLittleSkip,
		st::boxLittleSkip,
		st::boxLittleSkip,
		st::boxLittleSkip);
	Ui::VerticalLayout *_inner = nullptr;
	bool _inResize = false;

};

class SideAction final : public Ui::AbstractButton {
public:
	SideAction(QWidget *parent, const QString &text, bool plus)
	: AbstractButton(parent)
	, _text(text)
	, _plus(plus) {
		auto width = st::boxTextFont->width(_text);
		auto height = st::boxTextFont->height;
		if (_plus) {
			width += st::menuIconAdd.width() + st::boxLittleSkip;
			height = std::max(height, st::menuIconAdd.height());
		}
		resize(width, height);
	}

protected:
	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		auto left = 0;
		if (_plus) {
			const auto top = (height() - st::menuIconAdd.height()) / 2;
			st::menuIconAdd.paint(p, left, top, width());
			left += st::menuIconAdd.width() + st::boxLittleSkip;
		}
		p.setFont(st::boxTextFont);
		p.setPen(st::windowFg);
		p.drawTextLeft(
			left,
			(height() - st::boxTextFont->height) / 2,
			width(),
			_text);
	}

private:
	QString _text;
	bool _plus = false;

};

class FieldActionRow final : public Ui::RpWidget {
public:
	FieldActionRow(
		QWidget *parent,
		rpl::producer<QString> placeholder,
		const QString &action,
		bool plus)
	: RpWidget(parent)
	, _field(Ui::CreateChild<Ui::InputField>(
		this,
		st::defaultMultiSelectSearchField,
		Ui::InputField::Mode::SingleLine,
		std::move(placeholder)))
	, _action(Ui::CreateChild<SideAction>(this, action, plus)) {
		_field->heightValue() | rpl::on_next([=](int) {
			if (width() > 0) {
				resizeToWidth(width());
			}
		}, _field->lifetime());
	}

	[[nodiscard]] not_null<Ui::InputField*> field() const {
		return _field;
	}

	void setClickedCallback(Fn<void()> callback) {
		_action->setClickedCallback(std::move(callback));
	}

protected:
	int resizeGetHeight(int newWidth) override {
		const auto gap = st::boxLittleSkip;
		const auto actionWidth = _action->width();
		const auto boxWidth = std::max(newWidth - actionWidth - gap, 1);
		const auto innerWidth = std::max(
			boxWidth - st::boxLittleSkip * 2,
			1);
		_field->resizeToWidth(innerWidth);
		const auto boxHeight = std::max(_field->height(), 1);
		const auto height = std::max(boxHeight, _action->height());
		const auto boxTop = (height - boxHeight) / 2;
		_field->setGeometry(
			st::boxLittleSkip,
			boxTop,
			innerWidth,
			boxHeight);
		_box = QRect(0, boxTop, boxWidth, boxHeight);
		_action->moveToRight(0, (height - _action->height()) / 2, newWidth);
		return height;
	}

	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(Qt::NoPen);
		p.setBrush(st::windowBgOver);
		p.drawRoundedRect(_box, st::boxRadius, st::boxRadius);
	}

private:
	Ui::InputField *_field = nullptr;
	SideAction *_action = nullptr;
	QRect _box;

};

class RemoveButton final : public Ui::AbstractButton {
public:
	explicit RemoveButton(QWidget *parent) : AbstractButton(parent) {
		const auto diameter = st::smallCloseIcon.width() + st::boxLittleSkip;
		resize(diameter, diameter);
	}

protected:
	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(st::windowSubTextFg);
		p.setBrush(Qt::NoBrush);
		const auto inset = float64(st::lineWidth);
		p.drawEllipse(QRectF(rect()).adjusted(inset, inset, -inset, -inset));
		st::smallCloseIcon.paintInCenter(p, rect());
	}

};

class PeerRows final : public Ui::RpWidget {
public:
	struct Row {
		std::uint64_t id = 0;
		QString title;
		bool user = false;
		bool showPhoto = false;
		bool removable = false;
		Fn<void()> onActivate;
		Fn<void()> onRemove;
		Ui::PeerUserpicView view;
	};

	PeerRows(QWidget *parent, not_null<Main::Session*> session)
	: RpWidget(parent)
	, _session(session) {
	}

	void setRows(std::vector<Row> rows) {
		_removes.clear();
		_rows = std::move(rows);
		_watch.destroy();
		for (auto index = 0; index < int(_rows.size()); ++index) {
			const auto &row = _rows[index];
			if (row.removable) {
				auto button = base::make_unique_q<RemoveButton>(this);
				button->setClickedCallback([=] {
					if (index < int(_rows.size()) && _rows[index].onRemove) {
						_rows[index].onRemove();
					}
				});
				button->show();
				_removes.push_back(std::move(button));
			}
			PeerData *peer = nullptr;
			if (row.user && row.id) {
				peer = _session->data().userLoaded(UserId(row.id));
			} else if (!row.user && row.id) {
				peer = _session->data().peerLoaded(
					PeerId(PeerIdHelper{ row.id }));
			}
			if (peer) {
				_session->changes().peerUpdates(
					peer,
					Data::PeerUpdate::Flag::Photo
						| Data::PeerUpdate::Flag::Name
				) | rpl::on_next([=] {
					update();
				}, _watch);
			}
		}
		if (width() > 0) {
			resizeToWidth(width());
		}
		update();
	}

protected:
	int resizeGetHeight(int newWidth) override {
		const auto rowHeight = st::windowFilterSmallItem.height;
		auto removeIndex = 0;
		for (auto index = 0; index < int(_rows.size()); ++index) {
			if (!_rows[index].removable) {
				continue;
			}
			const auto button = _removes[removeIndex].get();
			const auto top = index * rowHeight
				+ (rowHeight - button->height()) / 2;
			button->moveToRight(0, top, newWidth);
			++removeIndex;
		}
		return int(_rows.size()) * rowHeight;
	}

	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		const auto &st = st::windowFilterSmallItem;
		const auto iconLeft = st.photoPosition.x();
		const auto nameLeft = st.namePosition.x();
		p.setFont(st.nameStyle.font);
		auto removeIndex = 0;
		for (auto index = 0; index < int(_rows.size()); ++index) {
			auto &row = _rows[index];
			const auto top = index * st.height;
			if (row.showPhoto) {
				paintPhoto(p, row, iconLeft, top + st.photoPosition.y());
			}
			const auto textLeft = row.showPhoto ? nameLeft : iconLeft;
			const auto limitRight = (row.removable
					&& removeIndex < int(_removes.size()))
				? _removes[removeIndex]->x()
				: width();
			p.setPen(row.showPhoto ? st::contactsNameFg : st::windowSubTextFg);
			p.drawTextLeft(
				textLeft,
				top + st.namePosition.y(),
				width(),
				st.nameStyle.font->elided(
					row.title,
					std::max(limitRight - textLeft, 1)));
			if (row.removable) {
				++removeIndex;
			}
		}
	}

	void mouseReleaseEvent(QMouseEvent *e) override {
		const auto rowHeight = st::windowFilterSmallItem.height;
		if (rowHeight <= 0) {
			return;
		}
		for (const auto &button : _removes) {
			if (button && button->geometry().contains(e->pos())) {
				return;
			}
		}
		const auto index = e->pos().y() / rowHeight;
		if (index >= 0
			&& index < int(_rows.size())
			&& _rows[index].onActivate) {
			_rows[index].onActivate();
		}
	}

private:
	void paintPhoto(Painter &p, Row &row, int x, int y) const {
		const auto size = st::windowFilterSmallItem.photoSize;
		PeerData *peer = nullptr;
		if (row.user && row.id) {
			peer = _session->data().userLoaded(UserId(row.id));
		} else if (!row.user && row.id) {
			peer = _session->data().peerLoaded(PeerId(PeerIdHelper{ row.id }));
		}
		if (peer) {
			peer->paintUserpicLeft(p, row.view, x, y, width(), size);
			return;
		}
		auto empty = Ui::EmptyUserpic(
			Ui::EmptyUserpic::UserpicColor(
				Ui::EmptyUserpic::ColorIndex(row.id)),
			row.title);
		empty.paintCircle(p, x, y, width(), size);
	}

	const not_null<Main::Session*> _session;
	std::vector<Row> _rows;
	std::vector<base::unique_qptr<RemoveButton>> _removes;
	rpl::lifetime _watch;

};

void ResolveGroupLink(
		not_null<Window::SessionController*> controller,
		not_null<Main::Session*> session,
		not_null<QWidget*> guard,
		const QString &text,
		bool allowBroadcast,
		Fn<void(not_null<PeerData*>)> done,
		const QString &reject = QString()) {
	const auto parsed = ParseGroupLink(text.trimmed().toStdString());
	if (!parsed.ok) {
		controller->showToast(allowBroadcast
			? u"群或频道链接无法识别"_q
			: u"群链接无法识别"_q);
		return;
	}
	const auto accept = [=](not_null<PeerData*> peer) {
		const auto group = peer->isChat() || peer->isMegagroup();
		if (group || (allowBroadcast && peer->isBroadcast())) {
			done(peer);
			return;
		}
		if (!reject.isEmpty()) {
			controller->showToast(reject);
			return;
		}
		controller->showToast(allowBroadcast
			? u"请添加群或频道，不是个人用户"_q
			: u"请添加群，不是频道或用户"_q);
	};
	if (parsed.invite) {
		session->api().request(MTPmessages_CheckChatInvite(
			MTP_string(QString::fromStdString(parsed.inviteHash))
		)).done(crl::guard(guard, [=](const MTPChatInvite &result) {
			PeerData *peer = nullptr;
			result.match([&](const MTPDchatInviteAlready &data) {
				peer = session->data().processChat(data.vchat());
			}, [&](const MTPDchatInvitePeek &data) {
				peer = session->data().processChat(data.vchat());
			}, [&](const MTPDchatInvite &) {
				controller->showToast(u"请先加入这个群或频道"_q);
			});
			if (peer) {
				accept(peer);
			}
		})).fail(crl::guard(guard, [=] {
			controller->showToast(u"没能打开这个邀请链接"_q);
		})).send();
		return;
	}
	if (!parsed.username.empty()) {
		session->api().request(MTPcontacts_ResolveUsername(
			MTP_flags(0),
			MTP_string(QString::fromStdString(NormalizeUsername(parsed.username))),
			MTP_string()
		)).done(crl::guard(guard, [=](const MTPcontacts_ResolvedPeer &result) {
			const auto &data = result.data();
			session->data().processUsers(data.vusers());
			session->data().processChats(data.vchats());
			const auto peer = session->data().peerLoaded(peerFromMTP(data.vpeer()));
			if (!peer) {
				controller->showToast(allowBroadcast
					? u"没能打开这个群或频道"_q
					: u"没能打开这个群链接"_q);
				return;
			}
			accept(peer);
		})).fail(crl::guard(guard, [=] {
			controller->showToast(allowBroadcast
				? u"没能打开这个群或频道"_q
				: u"没能打开这个群链接"_q);
		})).send();
		return;
	}
	const auto channelId = peerFromChannel(ChannelId{ parsed.privateId });
	if (const auto peer = session->data().peerLoaded(channelId)) {
		accept(peer);
		return;
	}
	const auto chatId = peerFromChat(ChatId{ parsed.privateId });
	if (const auto peer = session->data().peerLoaded(chatId)) {
		accept(peer);
		return;
	}
	controller->showToast(allowBroadcast
		? u"请先在对话列表里打开过这个群或频道"_q
		: u"请先在对话列表里打开过这个群"_q);
}

void FillEditor(
		not_null<Ui::VerticalLayout*> layout,
		not_null<Window::SessionController*> controller,
		RuleFields fields,
		Fn<void()> prepareSave,
		Fn<void()> saveFailed,
		Fn<void()> afterSave,
		Fn<void(Fn<void(bool)>)> installSave) {
	const auto relay = Controller::TryGet(&controller->session());
	if (!relay) {
		return;
	}
	if (fields.sources.empty() && fields.sourcePeerId) {
		fields.sources.push_back(SourceFields{
			.peerId = fields.sourcePeerId,
			.title = fields.sourceTitle,
			.username = fields.sourceLinkUsername,
			.linkId = fields.sourceLinkId,
		});
	}
	for (auto &source : fields.sources) {
		if (const auto peer = controller->session().data().peerLoaded(
				PeerId(PeerIdHelper{ source.peerId }))) {
			source.broadcast = peer->isBroadcast();
			source.title = peer->name().toStdString();
		}
	}
	if (fields.targets.empty() && fields.targetPeerId) {
		fields.targets.push_back(TargetFields{
			.peerId = fields.targetPeerId,
			.topicId = fields.targetTopicId,
			.isForum = fields.targetIsForum,
			.title = fields.targetTitle,
			.topicTitle = fields.targetTopicTitle,
		});
	}
	if (!fields.startTime) {
		fields.startTime = QDateTime::currentSecsSinceEpoch();
	}
	const auto draft = layout->lifetime().make_state<RuleFields>(std::move(fields));
	const auto startText = layout->lifetime().make_state<rpl::variable<QString>>(
		FormatStart(draft->startTime));
	const auto show = controller->uiShow();
	const auto session = &controller->session();
	const auto sectionPad = style::margins(0, 0, 0, st::boxLittleSkip);
	const auto rowsPad = style::margins(0, st::boxLittleSkip, 0, 0);
	const auto addSection = [=](const QString &title) {
		const auto box = layout->add(
			object_ptr<SectionBox>(layout),
			st::boxRowPadding);
		box->inner()->add(
			object_ptr<Ui::FlatLabel>(
				box->inner(),
				rpl::single(title),
				st::defaultFlatLabel),
			sectionPad);
		return box->inner();
	};

	const auto sourceInner = addSection(u"来源群/频道"_q);
	const auto sourceRow = sourceInner->add(object_ptr<FieldActionRow>(
		sourceInner,
		rpl::single(u"输入群或频道链接"_q),
		u"添加"_q,
		true));
	const auto sourceField = sourceRow->field();
	const auto sourcesHost = sourceInner->add(
		object_ptr<PeerRows>(sourceInner, session),
		rowsPad);
	const auto rebuildSources = layout->lifetime().make_state<Fn<void()>>();
	*rebuildSources = [=] {
		auto rows = std::vector<PeerRows::Row>();
		rows.reserve(draft->sources.size());
		for (auto index = 0; index < int(draft->sources.size()); ++index) {
			const auto title = draft->sources[index].title.empty()
				? u"来源群/频道"_q
				: QString::fromStdString(draft->sources[index].title);
			rows.push_back({
				.id = draft->sources[index].peerId,
				.title = title,
				.showPhoto = true,
				.removable = true,
				.onRemove = [=] {
					if (index < int(draft->sources.size())) {
						draft->sources.erase(draft->sources.begin() + index);
					}
					crl::on_main(layout, [=] { (*rebuildSources)(); });
				},
			});
		}
		sourcesHost->setRows(std::move(rows));
	};
	sourceRow->setClickedCallback([=] {
		ResolveGroupLink(
			controller,
			session,
			layout,
			sourceField->getLastText(),
			true,
			[=](not_null<PeerData*> peer) {
				for (const auto &source : draft->sources) {
					if (source.peerId == peer->id.value) {
						controller->showToast(u"这个来源已经加过了"_q);
						return;
					}
				}
				auto added = SourceFields();
				added.peerId = peer->id.value;
				added.title = peer->name().toStdString();
				added.username = NormalizeUsername(
					peer->username().toStdString());
				added.broadcast = peer->isBroadcast();
				if (peer->isChannel()) {
					added.linkId = peerToChannel(peer->id).bare;
				}
				draft->sources.push_back(std::move(added));
				sourceField->setText(QString());
				(*rebuildSources)();
			});
	});
	(*rebuildSources)();

	AddSkip(layout, st::boxLittleSkip);
	const auto userInner = addSection(u"指定用户"_q);
	const auto userRow = userInner->add(object_ptr<FieldActionRow>(
		userInner,
		rpl::single(u"用户名或数字 ID"_q),
		u"确定"_q,
		false));
	const auto userField = userRow->field();
	const auto userHost = userInner->add(
		object_ptr<PeerRows>(userInner, session),
		rowsPad);
	const auto refreshUser = layout->lifetime().make_state<Fn<void()>>();
	const auto pickUser = [=] {
		const auto sourceId = draft->sources.empty()
			? draft->sourcePeerId
			: draft->sources.front().peerId;
		const auto peer = session->data().peerLoaded(
			PeerId(PeerIdHelper{ sourceId }));
		if (!peer) {
			controller->showToast(u"请先添加来源群/频道"_q);
			return;
		}
		if (peer->isBroadcast()) {
			controller->showToast(u"频道帖子不用指定用户，群来源才需要"_q);
			return;
		}
		const auto holder = std::make_shared<QPointer<Ui::BoxContent>>();
		auto picker = Dialogs::SearchFromBox(
			peer,
			[=](not_null<PeerData*> chosen) {
				const auto user = chosen->asUser();
				if (!user) {
					return;
				}
				draft->sourceUserId = peerToUser(user->id).bare;
				draft->sourceUsername = user->username().toStdString();
				draft->sourceUserTitle = user->name().toStdString();
				userField->setText(QString());
				(*refreshUser)();
				if (const auto opened = holder->data()) {
					opened->closeBox();
				}
			},
			[] {});
		if (!picker) {
			controller->showToast(
				u"这个群的成员列表读不出来，请直接填用户名或 ID"_q);
			return;
		}
		*holder = picker.data();
		show->show(std::move(picker));
	};
	*refreshUser = [=] {
		const auto title = UserLabel(*draft);
		auto rows = std::vector<PeerRows::Row>();
		rows.push_back({
			.id = draft->sourceUserId,
			.title = title,
			.user = true,
			.showPhoto = (title != u"未选择"_q),
			.onActivate = pickUser,
		});
		userHost->setRows(std::move(rows));
	};
	(*refreshUser)();
	userInner->add(
		object_ptr<Ui::FlatLabel>(
			userInner,
			rpl::single(u"群来源只转这个用户。来源全是频道时可以不填。"_q),
			st::boxDividerLabel),
		rowsPad);
	const auto applyTypedUser = [=](bool clearField, bool quiet, Fn<void()> done) {
		const auto typed = userField->getLastText().trimmed();
		const auto previousId = draft->sourceUserId;
		const auto previousUsername = draft->sourceUsername;
		const auto previousTitle = draft->sourceUserTitle;
		if (!typed.isEmpty() || clearField) {
			ApplyUserText(*draft, typed);
		}
		const auto username = NormalizeUsername(draft->sourceUsername);
		const auto finish = [=] {
			if (!quiet && clearField) {
				userField->setText(QString());
				(*refreshUser)();
			}
			if (done) {
				done();
			}
		};
		const auto revert = [=] {
			draft->sourceUserId = previousId;
			draft->sourceUsername = previousUsername;
			draft->sourceUserTitle = previousTitle;
			(*refreshUser)();
		};
		if (quiet || username.empty() || draft->sourceUserId) {
			finish();
			return;
		}
		session->api().request(MTPcontacts_ResolveUsername(
			MTP_flags(0),
			MTP_string(QString::fromStdString(username)),
			MTP_string()
		)).done(crl::guard(layout, [=](const MTPcontacts_ResolvedPeer &result) {
			const auto &data = result.data();
			session->data().processUsers(data.vusers());
			session->data().processChats(data.vchats());
			const auto peer = session->data().peerLoaded(
				peerFromMTP(data.vpeer()));
			const auto user = peer ? peer->asUser() : nullptr;
			if (!user) {
				revert();
				controller->showToast(u"这个用户名不是用户"_q);
				return;
			}
			draft->sourceUserId = peerToUser(user->id).bare;
			draft->sourceUserTitle = user->name().toStdString();
			finish();
		})).fail(crl::guard(layout, [=] {
			controller->showToast(clearField
				? u"没能解析这个用户名"_q
				: u"没能解析这个用户名，将先按用户名匹配"_q);
			finish();
		})).send();
	};
	userRow->setClickedCallback([=] {
		applyTypedUser(true, false, nullptr);
	});

	AddSkip(layout, st::boxLittleSkip);
	const auto targetInner = addSection(u"目标群"_q);
	const auto targetRow = targetInner->add(object_ptr<FieldActionRow>(
		targetInner,
		rpl::single(u"输入群链接"_q),
		u"添加"_q,
		true));
	const auto targetField = targetRow->field();
	const auto targetsHost = targetInner->add(
		object_ptr<PeerRows>(targetInner, session),
		rowsPad);
	const auto rebuildTargets = layout->lifetime().make_state<Fn<void()>>();
	*rebuildTargets = [=] {
		auto rows = std::vector<PeerRows::Row>();
		rows.reserve(draft->targets.size());
		for (auto index = 0; index < int(draft->targets.size()); ++index) {
			const auto &target = draft->targets[index];
			auto name = target.title.empty()
				? u"目标群"_q
				: QString::fromStdString(target.title);
			auto activate = Fn<void()>();
			if (target.isForum) {
				name += u" / "_q;
				if (!target.topicId) {
					name += u"请选择话题"_q;
				} else if (!target.topicTitle.empty()) {
					name += QString::fromStdString(target.topicTitle);
				} else if (target.topicId == Data::ForumTopic::kGeneralId) {
					name += u"常规"_q;
				} else {
					name += u"话题 "_q + QString::number(target.topicId);
				}
				activate = [=] {
					const auto current = draft->targets[index];
					const auto peer = session->data().peerLoaded(
						PeerId(PeerIdHelper{ current.peerId }));
					if (!peer) {
						controller->showToast(u"请先打开一次这个群"_q);
						return;
					}
					PickTopic(show, peer, [=](not_null<Data::ForumTopic*> topic) {
						draft->targets[index].topicId = int(topic->rootId().bare);
						draft->targets[index].topicTitle = topic->isGeneral()
							? std::string("常规")
							: topic->title().toStdString();
						crl::on_main(layout, [=] { (*rebuildTargets)(); });
					});
				};
			}
			rows.push_back({
				.id = target.peerId,
				.title = name,
				.showPhoto = true,
				.removable = true,
				.onActivate = std::move(activate),
				.onRemove = [=] {
					if (index < int(draft->targets.size())) {
						draft->targets.erase(draft->targets.begin() + index);
					}
					crl::on_main(layout, [=] { (*rebuildTargets)(); });
				},
			});
		}
		targetsHost->setRows(std::move(rows));
	};
	targetRow->setClickedCallback([=] {
		ResolveGroupLink(
			controller,
			session,
			layout,
			targetField->getLastText(),
			false,
			[=](not_null<PeerData*> peer) {
				for (const auto &source : draft->sources) {
					if (source.peerId == peer->id.value) {
						controller->showToast(u"来源群/频道不能作为目标群"_q);
						return;
					}
				}
				for (const auto &target : draft->targets) {
					if (target.peerId == peer->id.value) {
						controller->showToast(u"这个目标群已经加过了"_q);
						return;
					}
				}
				auto added = TargetFields();
				added.peerId = peer->id.value;
				added.title = peer->name().toStdString();
				added.isForum = peer->isForum();
				const auto forum = added.isForum;
				draft->targets.push_back(std::move(added));
				targetField->setText(QString());
				if (forum) {
					controller->showToast(u"这个群有话题，请点标签选择话题"_q);
				}
				(*rebuildTargets)();
			});
	});
	(*rebuildTargets)();
	AddSkip(layout, st::boxMediumSkip);

	layout->add(
		object_ptr<Ui::FlatLabel>(
			layout,
			rpl::single(u"开始处"_q),
			st::boxDividerLabel),
		st::boxRowPadding);
	const auto startGroup = std::make_shared<Ui::RadiobuttonGroup>(
		int(draft->startMode));
	layout->add(
		object_ptr<Ui::Radiobutton>(
			layout,
			startGroup,
			int(StartMode::ByTime),
			u"按开始时间"_q,
			st::defaultBoxCheckbox),
		st::boxRowPadding);
	const auto timeWrap = layout->add(
		object_ptr<Ui::SlideWrap<Ui::VerticalLayout>>(
			layout,
			object_ptr<Ui::VerticalLayout>(layout)));
	AddButtonWithIcon(
		timeWrap->entity(),
		startText->value(),
		st::settingsButton,
		{ &st::menuIconSchedule }
	)->setClickedCallback([=] {
		show->show(Box([=](not_null<Ui::GenericBox*> timeBox) {
			timeBox->setTitle(rpl::single(u"开始时间（北京时间）"_q));
			const auto host = timeBox->addRow(
				object_ptr<Ui::FixedHeightWidget>(
					timeBox,
					st::defaultInputField.heightMin));
			const auto edit = Ui::CreateChild<QDateTimeEdit>(host);
			edit->setDisplayFormat(u"yyyy-MM-dd HH:mm"_q);
			edit->setCalendarPopup(true);
			edit->setDateTime(WallAsLocal(draft->startTime));
			host->sizeValue() | rpl::on_next([=](QSize size) {
				edit->setGeometry(QRect(QPoint(), size));
			}, host->lifetime());
			timeBox->addButton(rpl::single(u"确定"_q), [=] {
				const auto picked = edit->dateTime();
				draft->startTime = WallToUnix(picked.date(), picked.time());
				draft->startMode = StartMode::ByTime;
				*startText = FormatStart(draft->startTime);
				timeBox->closeBox();
			});
			timeBox->addButton(rpl::single(u"取消"_q), [=] {
				timeBox->closeBox();
			});
		}));
	});
	layout->add(
		object_ptr<Ui::Radiobutton>(
			layout,
			startGroup,
			int(StartMode::ByMessage),
			u"按指定消息"_q,
			st::defaultBoxCheckbox),
		st::boxRowPadding);
	const auto linkWrap = layout->add(
		object_ptr<Ui::SlideWrap<Ui::VerticalLayout>>(
			layout,
			object_ptr<Ui::VerticalLayout>(layout)));
	const auto linkField = linkWrap->entity()->add(
		object_ptr<Ui::InputField>(
			linkWrap->entity(),
			st::windowFilterNameInput,
			Ui::InputField::Mode::SingleLine,
			rpl::single(u"粘贴消息链接"_q)),
		st::boxRowPadding);
	if (!draft->startMessageLink.empty()) {
		linkField->setText(QString::fromStdString(draft->startMessageLink));
	}
	linkWrap->entity()->add(
		object_ptr<Ui::FlatLabel>(
			linkWrap->entity(),
			rpl::single(u"从这条消息开始转，这条本身也转。"_q),
			st::boxDividerLabel),
		st::boxRowPadding);
	const auto showStart = [=](int value) {
		draft->startMode = StartMode(value);
		timeWrap->toggle(value == int(StartMode::ByTime), anim::type::instant);
		linkWrap->toggle(value == int(StartMode::ByMessage), anim::type::instant);
	};
	showStart(int(draft->startMode));
	startGroup->setChangedCallback(showStart);

	layout->add(
		object_ptr<Ui::FlatLabel>(
			layout,
			rpl::single(u"时间间隔"_q),
			st::boxDividerLabel),
		st::boxRowPadding);
	const auto intervalGroup = std::make_shared<Ui::RadiobuttonGroup>(
		int(draft->intervalMode));
	layout->add(
		object_ptr<Ui::Radiobutton>(
			layout,
			intervalGroup,
			int(IntervalMode::Original),
			u"按发言人原来的间隔"_q,
			st::defaultBoxCheckbox),
		st::boxRowPadding);
	const auto originalWrap = layout->add(
		object_ptr<Ui::SlideWrap<Ui::VerticalLayout>>(
			layout,
			object_ptr<Ui::VerticalLayout>(layout)));
	originalWrap->entity()->add(
		object_ptr<Ui::FlatLabel>(
			originalWrap->entity(),
			rpl::single(u"这个人前后两条发言隔多久，转发时也隔多久。"_q),
			st::boxDividerLabel),
		st::boxRowPadding);
	layout->add(
		object_ptr<Ui::Radiobutton>(
			layout,
			intervalGroup,
			int(IntervalMode::Custom),
			u"自定义时间间隔"_q,
			st::defaultBoxCheckbox),
		st::boxRowPadding);
	const auto customWrap = layout->add(
		object_ptr<Ui::SlideWrap<Ui::VerticalLayout>>(
			layout,
			object_ptr<Ui::VerticalLayout>(layout)));
	const auto secondsField = customWrap->entity()->add(
		object_ptr<Ui::InputField>(
			customWrap->entity(),
			st::windowFilterNameInput,
			Ui::InputField::Mode::SingleLine,
			rpl::single(u"秒数"_q)),
		st::boxRowPadding);
	if (draft->customIntervalSeconds > 0) {
		secondsField->setText(QString::number(draft->customIntervalSeconds));
	}
	customWrap->entity()->add(
		object_ptr<Ui::FlatLabel>(
			customWrap->entity(),
			rpl::single(u"每条之间按这个秒数发送。"_q),
			st::boxDividerLabel),
		st::boxRowPadding);
	const auto showInterval = [=](int value) {
		draft->intervalMode = IntervalMode(value);
		originalWrap->toggle(
			value == int(IntervalMode::Original),
			anim::type::instant);
		customWrap->toggle(
			value == int(IntervalMode::Custom),
			anim::type::instant);
	};
	showInterval(int(draft->intervalMode));
	intervalGroup->setChangedCallback(showInterval);

	const auto keepForward = layout->add(
		object_ptr<Ui::Checkbox>(
			layout,
			u"显示「转发自」"_q,
			draft->sendMode == SendMode::KeepForwardedFrom,
			st::defaultBoxCheckbox),
		st::settingsCheckboxPadding);
	const auto enabled = layout->add(
		object_ptr<Ui::Checkbox>(
			layout,
			u"开启这条规则"_q,
			draft->enabled,
			st::defaultBoxCheckbox),
		st::settingsCheckboxPadding);
	if (draft->id) {
		layout->add(
			object_ptr<Ui::FlatLabel>(
				layout,
				relay->watchProgress(draft->id),
				st::boxDividerLabel),
			st::boxRowPadding);
	}
	const auto commit = [=](bool quiet) {
		if (prepareSave) {
			prepareSave();
		}
		const auto error = relay->saveRule(*draft);
		if (!error.isEmpty()) {
			if (saveFailed) {
				saveFailed();
			}
			if (!quiet) {
				controller->showToast(error);
			}
			return;
		}
		if (quiet) {
			if (saveFailed) {
				saveFailed();
			}
			return;
		}
		controller->showToast(u"已保存"_q);
		if (afterSave) {
			afterSave();
		}
	};
	if (installSave) {
		installSave([=](bool quiet) {
			draft->startMessageLink = linkField
				->getLastText()
				.trimmed()
				.toStdString();
			for (auto &source : draft->sources) {
				const auto peer = session->data().peerLoaded(
					PeerId(PeerIdHelper{ source.peerId }));
				if (!peer) {
					continue;
				}
				source.title = peer->name().toStdString();
				source.username = NormalizeUsername(
					peer->username().toStdString());
				if (peer->isChannel()) {
					source.linkId = peerToChannel(peer->id).bare;
				}
				source.broadcast = peer->isBroadcast();
			}
			auto secondsOk = false;
			const auto seconds = secondsField->getLastText().trimmed().toInt(
				&secondsOk);
			draft->customIntervalSeconds = secondsOk ? seconds : 0;
			draft->sendMode = keepForward->checked()
				? SendMode::KeepForwardedFrom
				: SendMode::HideForwardedFrom;
			draft->enabled = enabled->checked();
			applyTypedUser(false, quiet, [=] { commit(quiet); });
		});
	}
}

void FillCollect(
		not_null<Ui::VerticalLayout*> layout,
		not_null<Window::SessionController*> controller,
		not_null<UserCollect::CollectSettings*> draft,
		Fn<void()> afterSave,
		Fn<void(Fn<void(bool)>)> installSave) {
	const auto collect = UserCollect::Controller::TryGet(&controller->session());
	if (!collect) {
		return;
	}
	const auto session = &controller->session();
	const auto show = controller->uiShow();
	const auto sectionPad = style::margins(0, 0, 0, st::boxLittleSkip);
	const auto rowsPad = style::margins(0, st::boxLittleSkip, 0, 0);
	const auto addSection = [=](const QString &title) {
		const auto box = layout->add(
			object_ptr<SectionBox>(layout),
			st::boxRowPadding);
		box->inner()->add(
			object_ptr<Ui::FlatLabel>(
				box->inner(),
				rpl::single(title),
				st::defaultFlatLabel),
			sectionPad);
		return box->inner();
	};

	const auto groupInner = addSection(u"采集群"_q);
	const auto groupRow = groupInner->add(object_ptr<FieldActionRow>(
		groupInner,
		rpl::single(u"输入群链接"_q),
		u"添加"_q,
		true));
	const auto groupField = groupRow->field();
	const auto groupsHost = groupInner->add(
		object_ptr<PeerRows>(groupInner, session),
		rowsPad);
	const auto rebuildGroups = layout->lifetime().make_state<Fn<void()>>();
	*rebuildGroups = [=] {
		auto rows = std::vector<PeerRows::Row>();
		rows.reserve(draft->groups.size());
		for (auto index = 0; index < int(draft->groups.size()); ++index) {
			const auto title = draft->groups[index].title.empty()
				? u"采集群"_q
				: QString::fromStdString(draft->groups[index].title);
			rows.push_back({
				.id = draft->groups[index].peerId,
				.title = title,
				.showPhoto = true,
				.removable = true,
				.onRemove = [=] {
					if (index < int(draft->groups.size())) {
						draft->groups.erase(draft->groups.begin() + index);
					}
					crl::on_main(layout, [=] { (*rebuildGroups)(); });
				},
			});
		}
		groupsHost->setRows(std::move(rows));
	};
	groupRow->setClickedCallback([=] {
		ResolveGroupLink(
			controller,
			session,
			layout,
			groupField->getLastText(),
			false,
			[=](not_null<PeerData*> peer) {
				for (const auto &group : draft->groups) {
					if (group.peerId == peer->id.value) {
						controller->showToast(u"这个采集群已经加过了"_q);
						return;
					}
				}
				auto added = UserCollect::CollectGroup();
				added.peerId = peer->id.value;
				added.title = peer->name().toStdString();
				added.username = NormalizeUsername(peer->username().toStdString());
				if (peer->isChannel()) {
					added.bareId = peerToChannel(peer->id).bare;
				} else if (peer->isChat()) {
					added.bareId = peerToChat(peer->id).bare;
				}
				draft->groups.push_back(std::move(added));
				groupField->setText(QString());
				(*rebuildGroups)();
			},
			u"请添加群，不采集频道、个人用户或机器人"_q);
	});
	(*rebuildGroups)();

	AddSkip(layout, st::boxLittleSkip);
	const auto pushInner = addSection(u"推送频道"_q);
	const auto pushRow = pushInner->add(object_ptr<FieldActionRow>(
		pushInner,
		rpl::single(u"输入频道或群链接"_q),
		u"确定"_q,
		false));
	const auto pushField = pushRow->field();
	const auto pushHost = pushInner->add(
		object_ptr<PeerRows>(pushInner, session),
		rowsPad);
	const auto refreshPush = layout->lifetime().make_state<Fn<void()>>();
	*refreshPush = [=] {
		auto rows = std::vector<PeerRows::Row>();
		rows.push_back({
			.id = draft->pushPeerId,
			.title = draft->pushTitle.empty()
				? u"未选择"_q
				: QString::fromStdString(draft->pushTitle),
			.showPhoto = draft->pushPeerId != 0,
			.removable = draft->pushPeerId != 0,
			.onRemove = [=] {
				draft->pushPeerId = 0;
				draft->pushTitle.clear();
				crl::on_main(layout, [=] { (*refreshPush)(); });
			},
		});
		pushHost->setRows(std::move(rows));
	};
	pushRow->setClickedCallback([=] {
		ResolveGroupLink(
			controller,
			session,
			layout,
			pushField->getLastText(),
			true,
			[=](not_null<PeerData*> peer) {
				draft->pushPeerId = peer->id.value;
				draft->pushTitle = peer->name().toStdString();
				pushField->setText(QString());
				(*refreshPush)();
			},
			u"请选择群或频道，不是个人用户"_q);
	});
	(*refreshPush)();

	AddSkip(layout, st::boxLittleSkip);
	layout->add(
		object_ptr<Ui::FlatLabel>(
			layout,
			rpl::single(u"起始时间（北京时间）"_q),
			st::boxDividerLabel),
		st::boxRowPadding);
	const auto startText = layout->lifetime().make_state<rpl::variable<QString>>(
		draft->startTime
			? FormatStart(draft->startTime)
			: u"未填写，只采集开启后的新发言"_q);
	AddButtonWithIcon(
		layout,
		startText->value(),
		st::settingsButton,
		{ &st::menuIconSchedule }
	)->setClickedCallback([=] {
		show->show(Box([=](not_null<Ui::GenericBox*> timeBox) {
			timeBox->setTitle(rpl::single(u"起始时间（北京时间）"_q));
			const auto host = timeBox->addRow(
				object_ptr<Ui::FixedHeightWidget>(
					timeBox,
					st::defaultInputField.heightMin));
			const auto edit = Ui::CreateChild<QDateTimeEdit>(host);
			edit->setDisplayFormat(u"yyyy-MM-dd HH:mm"_q);
			edit->setCalendarPopup(true);
			edit->setDateTime(WallAsLocal(
				draft->startTime
					? draft->startTime
					: QDateTime::currentSecsSinceEpoch()));
			host->sizeValue() | rpl::on_next([=](QSize size) {
				edit->setGeometry(QRect(QPoint(), size));
			}, host->lifetime());
			timeBox->addButton(rpl::single(u"确定"_q), [=] {
				const auto picked = edit->dateTime();
				draft->startTime = WallToUnix(picked.date(), picked.time());
				*startText = FormatStart(draft->startTime);
				timeBox->closeBox();
			});
			timeBox->addButton(rpl::single(u"清空"_q), [=] {
				draft->startTime = 0;
				*startText = u"未填写，只采集开启后的新发言"_q;
				timeBox->closeBox();
			});
			timeBox->addButton(rpl::single(u"取消"_q), [=] {
				timeBox->closeBox();
			});
		}));
	});

	layout->add(
		object_ptr<Ui::FlatLabel>(
			layout,
			rpl::single(u"自动推送间隔（分钟）"_q),
			st::boxDividerLabel),
		st::boxRowPadding);
	const auto intervalField = layout->add(
		object_ptr<Ui::InputField>(
			layout,
			st::windowFilterNameInput,
			Ui::InputField::Mode::SingleLine,
			rpl::single(u"分钟，0 表示不自动推送"_q)),
		st::boxRowPadding);
	intervalField->setText(QString::number(draft->pushIntervalMinutes));
	layout->add(
		object_ptr<Ui::FlatLabel>(
			layout,
			rpl::single(u"填 0 就只在点「立即发送到频道」时发送。有新变化才会自动推送。"_q),
			st::boxDividerLabel),
		st::boxRowPadding);

	const auto enabled = layout->add(
		object_ptr<Ui::Checkbox>(
			layout,
			u"启用采集"_q,
			draft->enabled,
			st::defaultBoxCheckbox),
		st::settingsCheckboxPadding);
	layout->add(
		object_ptr<Ui::FlatLabel>(
			layout,
			collect->watchStatus(),
			st::boxDividerLabel),
		st::boxRowPadding);
	layout->add(
		object_ptr<SideAction>(layout, u"立即发送到频道"_q, false),
		st::boxRowPadding
	)->setClickedCallback([=] {
		const auto current = UserCollect::Controller::TryGet(session);
		if (!current) {
			return;
		}
		auto secondsOk = false;
		const auto minutes = intervalField->getLastText().trimmed().toInt(
			&secondsOk);
		draft->pushIntervalMinutes = secondsOk ? minutes : 30;
		draft->enabled = enabled->checked();
		const auto saved = current->save(*draft);
		if (!saved.isEmpty()) {
			controller->showToast(saved);
			return;
		}
		const auto error = current->sendNow();
		if (!error.isEmpty()) {
			controller->showToast(error);
		} else {
			controller->showToast(u"已开始发送到频道"_q);
		}
	});
	layout->add(
		object_ptr<SideAction>(layout, u"打开采集表"_q, false),
		st::boxRowPadding
	)->setClickedCallback([=] {
		if (const auto current = UserCollect::Controller::TryGet(session)) {
			current->openTable();
		}
	});

	if (installSave) {
		installSave([=](bool quiet) {
			auto secondsOk = false;
			const auto minutes = intervalField->getLastText().trimmed().toInt(
				&secondsOk);
			draft->pushIntervalMinutes = secondsOk ? minutes : 30;
			draft->enabled = enabled->checked();
			for (auto &group : draft->groups) {
				if (const auto peer = session->data().peerLoaded(
						PeerId(PeerIdHelper{ group.peerId }))) {
					group.title = peer->name().toStdString();
				}
			}
			const auto current = UserCollect::Controller::TryGet(session);
			if (!current) {
				return;
			}
			const auto error = current->save(*draft);
			if (!error.isEmpty()) {
				if (!quiet) {
					controller->showToast(error);
				}
				return;
			}
			if (!quiet) {
				controller->showToast(u"已保存"_q);
			}
			if (afterSave) {
				afterSave();
			}
		});
	}
}

void EditRuleBox(
		not_null<Ui::GenericBox*> box,
		not_null<Window::SessionController*> controller,
		RuleFields fields) {
	if (!Controller::TryGet(&controller->session())) {
		box->closeBox();
		return;
	}
	box->setTitle(rpl::single(
		fields.id ? u"编辑转发规则"_q : u"添加转发规则"_q));
	const auto save = box->lifetime().make_state<Fn<void(bool)>>();
	FillEditor(
		box->verticalLayout(),
		controller,
		std::move(fields),
		nullptr,
		nullptr,
		[=] {
			base::call_delayed(crl::time(0), box, [=] {
				box->closeBox();
			});
		},
		[=](Fn<void(bool)> callback) { *save = std::move(callback); });
	box->addButton(rpl::single(u"打开记录表"_q), [=] {
		if (const auto relay = Controller::TryGet(&controller->session())) {
			relay->openRecords();
		}
	});
	box->addButton(rpl::single(u"保存"_q), [=] {
		if (*save) {
			(*save)(false);
		}
	});
	box->addButton(rpl::single(u"取消"_q), [=] {
		box->closeBox();
	});
}

class PanelTabs final : public Ui::RpWidget {
public:
	PanelTabs(QWidget *parent, int current, Fn<void(int)> changed)
	: RpWidget(parent)
	, _relay(Ui::CreateChild<SideAction>(this, u"发言转发"_q, false))
	, _collect(Ui::CreateChild<SideAction>(this, u"用户采集"_q, false))
	, _current(current) {
		_relay->setClickedCallback([=] {
			if (_current != 0) {
				changed(0);
			}
		});
		_collect->setClickedCallback([=] {
			if (_current != 1) {
				changed(1);
			}
		});
	}

protected:
	int resizeGetHeight(int newWidth) override {
		_relay->moveToLeft(0, 0, newWidth);
		_collect->moveToLeft(
			_relay->width() + st::boxLittleSkip,
			0,
			newWidth);
		return std::max(_relay->height(), _collect->height());
	}

	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		p.setPen(st::windowActiveTextFg);
		const auto tab = (_current == 0) ? _relay : _collect;
		p.drawLine(
			tab->x(),
			height() - st::lineWidth,
			tab->x() + tab->width(),
			height() - st::lineWidth);
	}

private:
	SideAction *_relay = nullptr;
	SideAction *_collect = nullptr;
	int _current = 0;

};

class PanelHeader final : public Ui::RpWidget {
public:
	PanelHeader(QWidget *parent, const QString &title, Fn<void()> save)
	: RpWidget(parent)
	, _title(Ui::CreateChild<Ui::FlatLabel>(
		this,
		rpl::single(title),
		st::boxTitle))
	, _save(Ui::CreateChild<Ui::RoundButton>(
		this,
		rpl::single(u"保存"_q),
		st::defaultActiveButton)) {
		_save->setFullRadius(true);
		_save->setClickedCallback(std::move(save));
	}

protected:
	int resizeGetHeight(int newWidth) override {
		const auto saveWidth = _save->width();
		const auto titleWidth = std::max(
			newWidth - saveWidth - st::boxLittleSkip,
			1);
		_title->resizeToWidth(titleWidth);
		const auto height = std::max(_title->height(), _save->height());
		_title->moveToLeft(0, (height - _title->height()) / 2);
		_save->moveToRight(0, (height - _save->height()) / 2, newWidth);
		return height;
	}

private:
	Ui::FlatLabel *_title = nullptr;
	Ui::RoundButton *_save = nullptr;

};

class RelaySidePanel final : public Ui::RpWidget {
public:
	RelaySidePanel(
		QWidget *parent,
		not_null<Window::SessionController*> controller);

	void requestSave(bool quiet);
	void closePanel();

protected:
	void paintEvent(QPaintEvent *e) override;
	void resizeEvent(QResizeEvent *e) override;

private:
	void rebuild();
	void scheduleRebuild();

	const not_null<Window::SessionController*> _controller;
	Ui::ScrollArea *_scroll = nullptr;
	Ui::VerticalLayout *_inner = nullptr;
	Fn<void(bool quiet)> _save;
	UserCollect::CollectSettings _collectDraft;
	std::uint64_t _ruleId = 0;
	int _tab = 0;
	bool _creating = false;
	bool _pause = false;
	bool _inSave = false;
	bool _rebuildQueued = false;
	bool _collectDraftReady = false;

};

QPointer<RelaySidePanel> &OpenedRelayPanel() {
	static auto panel = QPointer<RelaySidePanel>();
	return panel;
}

RelaySidePanel::RelaySidePanel(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: RpWidget(parent)
, _controller(controller)
, _scroll(Ui::CreateChild<Ui::ScrollArea>(this, st::defaultScrollArea)) {
	UsePanelBackground(this);
	UsePanelBackground(_scroll);
	UsePanelBackground(_scroll->viewport());
	if (const auto relay = Controller::TryGet(&controller->session())) {
		const auto rules = relay->rules();
		if (!rules.empty()) {
			_ruleId = rules.front().id;
		}
		relay->structureChanges() | rpl::on_next([=] {
			if (_pause || _tab != 0) {
				return;
			}
			crl::on_main(this, [=] { rebuild(); });
		}, lifetime());
	}
	rebuild();
}

void RelaySidePanel::paintEvent(QPaintEvent *e) {
	QPainter(this).fillRect(e->rect(), PanelBackground());
}

void RelaySidePanel::resizeEvent(QResizeEvent *e) {
	_scroll->setGeometry(rect());
	if (_inner) {
		_inner->resizeToWidth(std::max(width(), 1));
	}
	RpWidget::resizeEvent(e);
}

void RelaySidePanel::requestSave(bool quiet) {
	if (_inSave) {
		return;
	}
	_inSave = true;
	const auto save = _save;
	if (save) {
		save(quiet);
	}
	_inSave = false;
}

void RelaySidePanel::scheduleRebuild() {
	// WHY: rebuilding here deletes the save button while its click is still
	// on the stack, and that crashes when a backfill update is in flight.
	if (_rebuildQueued) {
		return;
	}
	_rebuildQueued = true;
	base::call_delayed(crl::time(0), this, [=] {
		_rebuildQueued = false;
		_pause = false;
		_creating = false;
		if (const auto current = Controller::TryGet(&_controller->session())) {
			for (const auto &rule : current->rules()) {
				_ruleId = std::max(_ruleId, rule.id);
			}
		}
		rebuild();
	});
}

void RelaySidePanel::closePanel() {
	_controller->widget()->showRightColumn(nullptr);
}

void RelaySidePanel::rebuild() {
	auto owned = object_ptr<Ui::VerticalLayout>(_scroll);
	const auto layout = owned.data();
	AddSkip(layout);
	layout->add(
		object_ptr<PanelTabs>(layout, _tab, [=](int tab) {
			_tab = tab;
			crl::on_main(this, [=] { rebuild(); });
		}),
		st::boxRowPadding);
	AddSkip(layout, st::boxLittleSkip);
	layout->add(
		object_ptr<PanelHeader>(
			layout,
			(_tab == 0) ? u"发言转发"_q : u"用户采集"_q,
			[=] {
				requestSave(false);
			}),
		st::boxRowPadding);
	AddSkip(layout, st::boxLittleSkip);
	if (_tab == 1) {
		if (!_collectDraftReady) {
			if (const auto collect = UserCollect::Controller::TryGet(
					&_controller->session())) {
				_collectDraft = collect->settings();
			}
			_collectDraftReady = true;
		}
		FillCollect(
			layout,
			_controller,
			&_collectDraft,
			[=] { scheduleRebuild(); },
			[=](Fn<void(bool)> callback) { _save = std::move(callback); });
		AddSkip(layout);
		_inner = _scroll->setOwnedWidget(std::move(owned));
		_inner->resizeToWidth(std::max(width(), st::columnMinimalWidthThird));
		return;
	}
	const auto relay = Controller::TryGet(&_controller->session());
	auto fields = RuleFields();
	if (relay && !_creating) {
		const auto rules = relay->rules();
		if (rules.size() > 1) {
			for (const auto &rule : rules) {
				const auto id = rule.id;
				AddButtonWithIcon(
					layout,
					rpl::single(RuleTitle(rule)),
					st::settingsButton,
					{ &st::menuIconForward }
				)->setClickedCallback([=] {
					_ruleId = id;
					_creating = false;
					crl::on_main(this, [=] { rebuild(); });
				});
			}
		}
		for (const auto &rule : rules) {
			if (!_ruleId || rule.id == _ruleId) {
				fields = rule;
				_ruleId = rule.id;
				break;
			}
		}
	}
	FillEditor(
		layout,
		_controller,
		std::move(fields),
		[=] { _pause = true; },
		[=] { _pause = false; },
		[=] { scheduleRebuild(); },
		[=](Fn<void(bool)> callback) { _save = std::move(callback); });
	AddSkip(layout, st::boxLittleSkip);
	layout->add(
		object_ptr<SideAction>(layout, u"打开记录表"_q, false),
		st::boxRowPadding
	)->setClickedCallback([=] {
		if (const auto current = Controller::TryGet(&_controller->session())) {
			current->openRecords();
		}
	});
	AddSkip(layout);
	_inner = _scroll->setOwnedWidget(std::move(owned));
	_inner->resizeToWidth(std::max(width(), st::columnMinimalWidthThird));
}

const auto kMeta = BuildHelper({
	.id = AyuUserRelay::Id(),
	.parentId = AyuMain::Id(),
	.title = u"发言转发"_q,
	.icon = &st::menuIconForward,
}, [](SectionBuilder &builder) {
	builder.addSkip();
});

} // namespace

rpl::producer<QString> AyuUserRelay::title() {
	return rpl::single(u"发言转发"_q);
}

AyuUserRelay::AyuUserRelay(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: Section(parent, controller)
, _controller(controller) {
	[[maybe_unused]] const auto &registered = kMeta;
	setupContent();
	if (const auto relay = Controller::TryGet(&controller->session())) {
		relay->structureChanges() | rpl::on_next([=] {
			crl::on_main(this, [=] {
				setupContent();
			});
		}, lifetime());
	}
}

void AyuUserRelay::setupContent() {
	delete _content;
	_content = Ui::CreateChild<Ui::VerticalLayout>(this);
	const auto relay = Controller::TryGet(&_controller->session());

	AddSkip(_content);
	AddSubsectionTitle(_content, rpl::single(u"发言转发"_q));
	_content->add(object_ptr<Ui::FlatLabel>(
		_content,
		rpl::single(u"用当前登录的账号，把来源群里某一个用户的发言，或来源频道里的帖子，转发到目标群。可以选多个目标群。群来源只转指定用户的文字、图片、视频、文件、语音、贴纸和相册。频道来源转发该频道的帖子。规则按账号分开保存，默认关闭。"_q),
		st::boxDividerLabel));
	AddButtonWithIcon(
		_content,
		rpl::single(u"在聊天右侧打开"_q),
		st::settingsButton,
		{ &st::menuIconForward }
	)->setClickedCallback([=] {
		OpenAyuUserRelayPanel(_controller);
	});
	AddSkip(_content);

	if (relay) {
		for (const auto &fields : relay->rules()) {
			const auto id = fields.id;
			const auto toggle = _content->add(object_ptr<Ui::Checkbox>(
				_content,
				u"开启"_q,
				fields.enabled,
				st::defaultBoxCheckbox));
			toggle->checkedChanges() | rpl::on_next([=](bool value) {
				if (const auto current = Controller::TryGet(
						&_controller->session())) {
					current->setEnabled(id, value);
				}
			}, toggle->lifetime());
			const auto button = AddButtonWithIcon(
				_content,
				rpl::single(RuleTitle(fields)),
				st::settingsButton,
				{ &st::menuIconForward });
			button->setClickedCallback([=] {
				const auto current = Controller::TryGet(
					&_controller->session());
				if (!current) {
					return;
				}
				for (const auto &rule : current->rules()) {
					if (rule.id == id) {
						const auto copy = rule;
						_controller->show(Box([=](not_null<Ui::GenericBox*> box) {
							EditRuleBox(box, _controller, copy);
						}));
						return;
					}
				}
			});
			_content->add(object_ptr<Ui::FlatLabel>(
				_content,
				relay->watchProgress(id),
				st::boxDividerLabel));
			AddSkip(_content);
		}
	}

	AddButtonWithIcon(
		_content,
		rpl::single(u"添加规则"_q),
		st::settingsButton,
		{ &st::menuIconAdd }
	)->setClickedCallback([=] {
		_controller->show(Box([=](not_null<Ui::GenericBox*> box) {
			EditRuleBox(box, _controller, RuleFields());
		}));
	});
	AddSkip(_content);
	_content->add(object_ptr<Ui::FlatLabel>(
		_content,
		rpl::single(u"来源群/频道不能出现在目标群里。目标群如果开了话题，必须选一个话题，包括「常规」。开始处可以按北京时间，或按一条消息链接。时间间隔可以跟原来的发言间隔，或自己填秒数。禁止转发的群、频道和阅后即焚内容会跳过并记在进度里。"_q),
		st::boxDividerLabel));
	AddSkip(_content);

	Ui::ResizeFitChild(this, _content);
}

void SaveAndCloseAyuUserRelayPanel() {
	const auto panel = OpenedRelayPanel().data();
	if (!panel) {
		return;
	}
	panel->requestSave(true);
	if (const auto still = OpenedRelayPanel().data()) {
		still->closePanel();
	}
}

void OpenAyuUserRelayPanel(not_null<Window::SessionController*> controller) {
	if (OpenedRelayPanel()) {
		controller->widget()->showRightColumn(nullptr);
		return;
	}
	const auto window = controller->widget();
	const auto panelWidth = st::columnMinimalWidthThird;
	const auto fits = window->width() + window->maximalExtendBy()
		>= st::windowMinWidth + panelWidth;
	if (!fits) {
		controller->show(Box([=](not_null<Ui::GenericBox*> box) {
			auto fields = RuleFields();
			if (const auto relay = UserRelay::Controller::TryGet(
					&controller->session())) {
				const auto rules = relay->rules();
				if (!rules.empty()) {
					fields = rules.front();
				}
			}
			EditRuleBox(box, controller, std::move(fields));
		}));
		controller->showToast(u"窗口太窄，改在弹窗里编辑。拉宽窗口后再打开右侧栏。"_q);
		return;
	}
	auto panel = object_ptr<RelaySidePanel>(window, controller);
	panel->setFixedWidth(panelWidth);
	OpenedRelayPanel() = panel.data();
	window->showRightColumn(std::move(panel));
}

} // namespace Settings
