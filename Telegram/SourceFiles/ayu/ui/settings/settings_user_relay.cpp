// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/ui/settings/settings_user_relay.h"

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
		not_null<bool*> enabledFlag,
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
	if (!fields.id && draft->startMode == StartMode::ByTime) {
		draft->startMode = StartMode::Sync;
	}

	const auto startInner = addSection(u"开始位置"_q);
	const auto pills = startInner->add(
		object_ptr<Ui::RpWidget>(startInner));
	const auto syncPill = Ui::CreateChild<SideAction>(pills, u"同步转发"_q, false);
	const auto timePill = Ui::CreateChild<SideAction>(pills, u"自定义时间"_q, false);
	const auto linkPill = Ui::CreateChild<SideAction>(pills, u"指定消息"_q, false);
	pills->resize(1, std::max(syncPill->height(), 1));
	pills->widthValue() | rpl::on_next([=](int width) {
		syncPill->moveToLeft(0, 0, width);
		timePill->moveToLeft(syncPill->width() + st::boxLittleSkip, 0, width);
		linkPill->moveToLeft(
			syncPill->width() + timePill->width() + st::boxLittleSkip * 2,
			0,
			width);
	}, pills->lifetime());

	const auto syncWrap = startInner->add(
		object_ptr<Ui::SlideWrap<Ui::FlatLabel>>(
			startInner,
			object_ptr<Ui::FlatLabel>(
				startInner,
				rpl::single(u"不补发历史记录，打开右上角「开启」后来一条立刻转一条。"_q),
				st::boxDividerLabel)),
		rowsPad);
	const auto timeWrap = startInner->add(
		object_ptr<Ui::SlideWrap<Ui::VerticalLayout>>(
			startInner,
			object_ptr<Ui::VerticalLayout>(startInner)));
	const auto dateField = timeWrap->entity()->add(
		object_ptr<Ui::InputField>(
			timeWrap->entity(),
			st::windowFilterNameInput,
			Ui::InputField::Mode::SingleLine,
			rpl::single(u"YYYY-MM-DD"_q)));
	const auto clockField = timeWrap->entity()->add(
		object_ptr<Ui::InputField>(
			timeWrap->entity(),
			st::windowFilterNameInput,
			Ui::InputField::Mode::SingleLine,
			rpl::single(u"HH:MM"_q)));
	timeWrap->entity()->add(
		object_ptr<Ui::FlatLabel>(
			timeWrap->entity(),
			rpl::single(u"北京时间"_q),
			st::boxDividerLabel));
	const auto timePreview = timeWrap->entity()->add(
		object_ptr<Ui::FlatLabel>(
			timeWrap->entity(),
			rpl::single(QString()),
			st::boxDividerLabel));
	const auto linkWrap = startInner->add(
		object_ptr<Ui::SlideWrap<Ui::VerticalLayout>>(
			startInner,
			object_ptr<Ui::VerticalLayout>(startInner)));
	const auto linkRow = linkWrap->entity()->add(object_ptr<FieldActionRow>(
		linkWrap->entity(),
		rpl::single(u"https://t.me/..."_q),
		u"解析"_q,
		false));
	const auto linkField = linkRow->field();
	const auto linkPreview = linkWrap->entity()->add(
		object_ptr<Ui::FlatLabel>(
			linkWrap->entity(),
			rpl::single(QString()),
			st::boxDividerLabel));
	if (!draft->startMessageLink.empty()) {
		linkField->setText(QString::fromStdString(draft->startMessageLink));
	}
	const auto shown = WallAsLocal(draft->startTime
		? draft->startTime
		: QDateTime::currentSecsSinceEpoch());
	dateField->setText(shown.date().toString(u"yyyy-MM-dd"_q));
	clockField->setText(shown.time().toString(u"HH:mm"_q));

	const auto parseDateTime = [=](std::int64_t &unix) {
		const auto dateText = dateField->getLastText().trimmed();
		const auto timeText = clockField->getLastText().trimmed();
		auto date = QDate::fromString(dateText, u"yyyy-MM-dd"_q);
		if (!date.isValid()) {
			date = QDate::fromString(dateText, u"yyyy/M/d"_q);
		}
		auto time = QTime::fromString(timeText, u"HH:mm"_q);
		if (!time.isValid()) {
			time = QTime::fromString(timeText, u"H:mm"_q);
		}
		if (dateText.isEmpty() && timeText.isEmpty()) {
			unix = QDateTime::currentSecsSinceEpoch();
			return true;
		}
		if (!date.isValid() || !time.isValid()) {
			return false;
		}
		unix = WallToUnix(date, time);
		if (draft->startTime
			&& FormatStart(draft->startTime) == FormatStart(unix)) {
			unix = draft->startTime;
		}
		return true;
	};
	const auto refreshTimePreview = [=] {
		auto unix = std::int64_t(0);
		if (!parseDateTime(unix)) {
			timePreview->setText(u"日期或时间无法识别"_q);
			return;
		}
		draft->startTime = unix;
		timePreview->setText(
			u"生效起点："_q
			+ FormatStart(unix)
			+ u"（北京时间），补完历史后自动无缝转入实时同步。"_q);
	};
	const auto linkPreviewText = linkWrap->lifetime().make_state<QString>();
	const auto refreshLinkPreview = [=] {
		const auto parsed = ParseMessageLink(
			linkField->getLastText().trimmed().toStdString());
		if (!parsed.ok) {
			*linkPreviewText = u"消息链接无法识别"_q;
			linkPreview->setText(*linkPreviewText);
			return false;
		}
		auto name = QString();
		for (const auto &source : draft->sources) {
			const auto matched = parsed.privateLink
				? (source.linkId && source.linkId == parsed.privateId)
				: (!source.username.empty()
					&& source.username == NormalizeUsername(parsed.username));
			if (matched) {
				name = source.title.empty()
					? QString::fromStdString(source.username)
					: QString::fromStdString(source.title);
				break;
			}
		}
		if (name.isEmpty()) {
			*linkPreviewText = u"这条链接不是已添加的来源群/频道"_q;
			linkPreview->setText(*linkPreviewText);
			return false;
		}
		*linkPreviewText = u"已定位："_q
			+ name
			+ u" · #"_q
			+ QString::number(parsed.messageId);
		linkPreview->setText(*linkPreviewText);
		return true;
	};
	dateField->changes() | rpl::on_next([=] { refreshTimePreview(); }, dateField->lifetime());
	clockField->changes() | rpl::on_next([=] { refreshTimePreview(); }, clockField->lifetime());
	linkRow->setClickedCallback([=] { refreshLinkPreview(); });

	const auto intervalCard = layout->add(
		object_ptr<Ui::SlideWrap<SectionBox>>(
			layout,
			object_ptr<SectionBox>(layout)),
		st::boxRowPadding);
	const auto intervalInner = intervalCard->entity()->inner();
	intervalInner->add(
		object_ptr<Ui::FlatLabel>(
			intervalInner,
			rpl::single(u"时间间隔"_q),
			st::defaultFlatLabel),
		sectionPad);
	const auto intervalGroup = std::make_shared<Ui::RadiobuttonGroup>(
		int(draft->intervalMode));
	intervalInner->add(
		object_ptr<Ui::Radiobutton>(
			intervalInner,
			intervalGroup,
			int(IntervalMode::Original),
			u"按原间隔"_q,
			st::defaultBoxCheckbox),
		st::boxRowPadding);
	intervalInner->add(
		object_ptr<Ui::FlatLabel>(
			intervalInner,
			rpl::single(u"按原发言时间差依次转发"_q),
			st::boxDividerLabel),
		st::boxRowPadding);
	intervalInner->add(
		object_ptr<Ui::Radiobutton>(
			intervalInner,
			intervalGroup,
			int(IntervalMode::Custom),
			u"固定间隔"_q,
			st::defaultBoxCheckbox),
		st::boxRowPadding);
	const auto paceHost = intervalInner->add(object_ptr<Ui::RpWidget>(intervalInner));
	const auto pace3 = Ui::CreateChild<SideAction>(paceHost, u"3 秒"_q, false);
	const auto pace10 = Ui::CreateChild<SideAction>(paceHost, u"10 秒"_q, false);
	const auto pace30 = Ui::CreateChild<SideAction>(paceHost, u"30 秒"_q, false);
	const auto paceCustom = Ui::CreateChild<SideAction>(paceHost, u"自定义"_q, false);
	paceHost->resize(1, std::max(pace3->height(), 1));
	paceHost->widthValue() | rpl::on_next([=](int width) {
		pace3->moveToLeft(0, 0, width);
		pace10->moveToLeft(pace3->width() + st::boxLittleSkip, 0, width);
		pace30->moveToLeft(
			pace3->width() + pace10->width() + st::boxLittleSkip * 2,
			0,
			width);
		paceCustom->moveToLeft(
			pace3->width() + pace10->width() + pace30->width() + st::boxLittleSkip * 3,
			0,
			width);
	}, paceHost->lifetime());
	const auto customWrap = intervalInner->add(
		object_ptr<Ui::SlideWrap<Ui::VerticalLayout>>(
			intervalInner,
			object_ptr<Ui::VerticalLayout>(intervalInner)));
	const auto secondsField = customWrap->entity()->add(
		object_ptr<Ui::InputField>(
			customWrap->entity(),
			st::windowFilterNameInput,
			Ui::InputField::Mode::SingleLine,
			rpl::single(u"每隔几秒转发一条"_q)));
	if (draft->customIntervalSeconds > 0) {
		secondsField->setText(QString::number(draft->customIntervalSeconds));
	}
	const auto customPicked = layout->lifetime().make_state<bool>(
		draft->intervalMode == IntervalMode::Custom
			&& draft->customIntervalSeconds != 3
			&& draft->customIntervalSeconds != 10
			&& draft->customIntervalSeconds != 30);
	const auto showCustom = [=] {
		customWrap->toggle(*customPicked, anim::type::instant);
	};
	const auto choosePace = [=](int seconds, bool custom) {
		draft->intervalMode = IntervalMode::Custom;
		intervalGroup->setValue(int(IntervalMode::Custom));
		*customPicked = custom;
		if (!custom) {
			draft->customIntervalSeconds = seconds;
			secondsField->setText(QString::number(seconds));
		}
		showCustom();
	};
	pace3->setClickedCallback([=] { choosePace(3, false); });
	pace10->setClickedCallback([=] { choosePace(10, false); });
	pace30->setClickedCallback([=] { choosePace(30, false); });
	paceCustom->setClickedCallback([=] { choosePace(0, true); });
	intervalGroup->setChangedCallback([=](int value) {
		draft->intervalMode = IntervalMode(value);
		if (draft->intervalMode == IntervalMode::Original) {
			*customPicked = false;
		}
		showCustom();
	});
	showCustom();

	const auto showStart = [=](StartMode mode) {
		draft->startMode = mode;
		syncWrap->toggle(mode == StartMode::Sync, anim::type::instant);
		timeWrap->toggle(mode == StartMode::ByTime, anim::type::instant);
		linkWrap->toggle(mode == StartMode::ByMessage, anim::type::instant);
		intervalCard->toggle(mode != StartMode::Sync, anim::type::instant);
		if (mode == StartMode::ByTime) {
			refreshTimePreview();
		} else if (mode == StartMode::ByMessage
			&& !linkField->getLastText().trimmed().isEmpty()) {
			refreshLinkPreview();
		}
	};
	syncPill->setClickedCallback([=] { showStart(StartMode::Sync); });
	timePill->setClickedCallback([=] { showStart(StartMode::ByTime); });
	linkPill->setClickedCallback([=] { showStart(StartMode::ByMessage); });
	showStart(draft->startMode);

	const auto keepForward = layout->add(
		object_ptr<Ui::Checkbox>(
			layout,
			u"显示「转发自」"_q,
			draft->sendMode == SendMode::KeepForwardedFrom,
			st::defaultBoxCheckbox),
		st::settingsCheckboxPadding);
	const auto saveButton = layout->add(
		object_ptr<Ui::RoundButton>(
			layout,
			rpl::single(u"保存这条规则"_q),
			st::defaultActiveButton),
		st::boxRowPadding);
	saveButton->setFullRadius(true);
	if (draft->id) {
		layout->add(
			object_ptr<Ui::FlatLabel>(
				layout,
				relay->watchProgress(draft->id),
				st::boxDividerLabel),
			st::boxRowPadding);
	} else {
		layout->add(
			object_ptr<Ui::FlatLabel>(
				layout,
				rpl::single(u"已保存，尚未开启 · 打开右上角开关即开始转发"_q),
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
	const auto gatherAndSave = [=](bool quiet) {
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
		if (draft->startMode == StartMode::ByTime) {
			auto unix = std::int64_t(0);
			if (!parseDateTime(unix)) {
				if (saveFailed) {
					saveFailed();
				}
				if (!quiet) {
					controller->showToast(u"日期或时间无法识别"_q);
				}
				return;
			}
			draft->startTime = unix;
		} else if (draft->startMode == StartMode::ByMessage) {
			if (!refreshLinkPreview()) {
				if (saveFailed) {
					saveFailed();
				}
				if (!quiet) {
					controller->showToast(*linkPreviewText);
				}
				return;
			}
		}
		if (draft->intervalMode == IntervalMode::Custom) {
			auto secondsOk = false;
			const auto seconds = secondsField->getLastText().trimmed().toInt(
				&secondsOk);
			draft->customIntervalSeconds = secondsOk ? seconds : 0;
		}
		draft->sendMode = keepForward->checked()
			? SendMode::KeepForwardedFrom
			: SendMode::HideForwardedFrom;
		draft->enabled = *enabledFlag;
		applyTypedUser(false, quiet, [=] { commit(quiet); });
	};
	saveButton->setClickedCallback([=] { gatherAndSave(false); });
	if (installSave) {
		installSave([=](bool quiet) { gatherAndSave(quiet); });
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
	const auto enabledFlag = box->lifetime().make_state<bool>(fields.enabled);
	FillEditor(
		box->verticalLayout(),
		controller,
		std::move(fields),
		enabledFlag,
		nullptr,
		nullptr,
		[=] {
			base::call_delayed(crl::time(0), box, [=] {
				box->closeBox();
			});
		},
		[=](Fn<void(bool)> callback) { *save = std::move(callback); });
	box->addButton(rpl::single(u"保存"_q), [=] {
		if (*save) {
			(*save)(false);
		}
	});
	box->addButton(rpl::single(u"取消"_q), [=] {
		box->closeBox();
	});
}

class EnableSwitch final : public Ui::AbstractButton {
public:
	EnableSwitch(QWidget *parent, bool enabled)
	: AbstractButton(parent)
	, _enabled(enabled) {
		resize(st::boxTextFont->width(u"未开启"_q) + st::boxLittleSkip * 4, st::boxTextFont->height + st::boxLittleSkip);
	}

	void setEnabledState(bool enabled) {
		_enabled = enabled;
		update();
	}

	[[nodiscard]] bool enabledState() const {
		return _enabled;
	}

protected:
	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(Qt::NoPen);
		p.setBrush(_enabled ? QColor(76, 175, 80) : QColor(180, 180, 180));
		p.drawRoundedRect(QRectF(rect()), height() / 2., height() / 2.);
		p.setPen(Qt::white);
		p.setFont(st::boxTextFont);
		p.drawText(rect(), Qt::AlignCenter, _enabled ? u"开启"_q : u"未开启"_q);
	}

private:
	bool _enabled = false;

};

class PanelHeader final : public Ui::RpWidget {
public:
	PanelHeader(QWidget *parent, bool enabled, Fn<void(bool)> toggle)
	: RpWidget(parent)
	, _title(Ui::CreateChild<Ui::FlatLabel>(
		this,
		rpl::single(u"发言转发"_q),
		st::boxTitle))
	, _toggle(Ui::CreateChild<EnableSwitch>(this, enabled)) {
		_toggle->setClickedCallback([=] {
			toggle(!_toggle->enabledState());
		});
	}

	void setEnabledState(bool enabled) {
		_toggle->setEnabledState(enabled);
	}

protected:
	int resizeGetHeight(int newWidth) override {
		const auto toggleWidth = _toggle->width();
		const auto titleWidth = std::max(
			newWidth - toggleWidth - st::boxLittleSkip,
			1);
		_title->resizeToWidth(titleWidth);
		const auto height = std::max(_title->height(), _toggle->height());
		_title->moveToLeft(0, (height - _title->height()) / 2, newWidth);
		_toggle->moveToRight(0, (height - _toggle->height()) / 2, newWidth);
		return height;
	}

private:
	Ui::FlatLabel *_title = nullptr;
	EnableSwitch *_toggle = nullptr;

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
	PanelHeader *_header = nullptr;
	Fn<void(bool quiet)> _save;
	std::uint64_t _ruleId = 0;
	bool _enabled = false;
	bool _creating = false;
	bool _pause = false;
	bool _inSave = false;
	bool _rebuildQueued = false;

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
			if (_pause) {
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
	const auto headerHeight = _header ? _header->height() : 0;
	if (_header) {
		_header->setGeometry(
			st::boxRowPadding.left(),
			st::boxLittleSkip,
			std::max(width() - st::boxRowPadding.left() - st::boxRowPadding.right(), 1),
			_header->height());
	}
	_scroll->setGeometry(0, headerHeight + st::boxLittleSkip * 2, width(), std::max(height() - headerHeight - st::boxLittleSkip * 2, 1));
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
	const auto relay = Controller::TryGet(&_controller->session());
	auto fields = RuleFields();
	if (relay && !_creating) {
		const auto rules = relay->rules();
		for (const auto &rule : rules) {
			if (!_ruleId || rule.id == _ruleId) {
				fields = rule;
				_ruleId = rule.id;
				break;
			}
		}
	}
	_enabled = fields.enabled;
	if (!_header) {
		_header = Ui::CreateChild<PanelHeader>(this, _enabled, [=](bool enabled) {
			_enabled = enabled;
			if (_header) {
				_header->setEnabledState(enabled);
			}
			requestSave(false);
		});
		_header->show();
	} else {
		_header->setEnabledState(_enabled);
	}
	auto owned = object_ptr<Ui::VerticalLayout>(_scroll);
	const auto layout = owned.data();
	AddSkip(layout);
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
	}
	FillEditor(
		layout,
		_controller,
		std::move(fields),
		&_enabled,
		[=] { _pause = true; },
		[=] {
			_pause = false;
			if (const auto current = Controller::TryGet(&_controller->session())) {
				for (const auto &rule : current->rules()) {
					if (rule.id == _ruleId) {
						_enabled = rule.enabled;
						break;
					}
				}
			}
			if (_header) {
				_header->setEnabledState(_enabled);
			}
		},
		[=] { scheduleRebuild(); },
		[=](Fn<void(bool)> callback) { _save = std::move(callback); });
	AddSkip(layout);
	_inner = _scroll->setOwnedWidget(std::move(owned));
	_inner->resizeToWidth(std::max(width(), st::columnMinimalWidthThird));
	if (_header) {
		_header->resizeToWidth(std::max(
			width() - st::boxRowPadding.left() - st::boxRowPadding.right(),
			1));
	}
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
