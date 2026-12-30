// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/ui/settings/settings_user_relay.h"

#include "ayu/features/user_relay/relay_controller.h"
#include "ayu/features/user_relay/table_send.h"
#include "ayu/ui/settings/settings_table_send.h"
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
#include "styles/style_user_relay.h"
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
#include "window/window_controller.h"
#include "window/window_session_controller.h"
#include "core/application.h"
#include "core/core_settings.h"
#include "main/main_account.h"
#include "main/main_domain.h"

#include <QImage>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>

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
	return QColor(0xD8, 0xEE, 0xF0);
}

void UsePanelBackground(not_null<QWidget*> widget) {
	widget->setAutoFillBackground(false);
}

void PaintRelayWallpaper(QPainter &p, QRect rect, qreal ratio) {
	p.fillRect(rect, PanelBackground());
	if (rect.isEmpty()) {
		return;
	}
	struct Cache {
		QSize size;
		qreal ratio = 0;
		QPixmap pixmap;
	};
	static auto cache = Cache();
	const auto pixel = QSize(
		std::max(qRound(rect.width() * ratio), 1),
		std::max(qRound(rect.height() * ratio), 1));
	if (cache.pixmap.isNull() || cache.size != pixel || cache.ratio != ratio) {
		const auto image = QImage(u":/gui/art/relay_admin_bg.jpg"_q);
		if (!image.isNull()) {
			auto scaled = image.scaled(
				pixel,
				Qt::KeepAspectRatioByExpanding,
				Qt::SmoothTransformation);
			const auto x = std::max((scaled.width() - pixel.width()) / 2, 0);
			const auto y = std::max((scaled.height() - pixel.height()) / 2, 0);
			cache.pixmap = QPixmap::fromImage(scaled.copy(
				x,
				y,
				pixel.width(),
				pixel.height()));
			cache.pixmap.setDevicePixelRatio(ratio);
			cache.size = pixel;
			cache.ratio = ratio;
		}
	}
	if (!cache.pixmap.isNull()) {
		p.drawPixmap(rect.topLeft(), cache.pixmap);
	}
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
		p.setPen(QPen(QColor(0x1F, 0x5A, 0x66, 26), 1));
		p.setBrush(QColor(255, 255, 255));
		p.drawRoundedRect(
			QRectF(rect()).adjusted(0.75, 0.75, -0.75, -0.75),
			st::ayuRelayCardRadius,
			st::ayuRelayCardRadius);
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
		auto width = st::semiboldFont->width(_text) + st::ayuRelayPillPadding * 2;
		if (_plus) {
			width += st::menuIconAdd.width() + st::boxLittleSkip;
		}
		resize(width, plus ? std::max(st::ayuRelayPillHeight, st::menuIconAdd.height()) : st::ayuRelayPillHeight);
	}

	void setActive(bool active) {
		if (_active == active) {
			return;
		}
		_active = active;
		update();
	}

protected:
	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		const auto radius = height() / 2.;
		if (_plus) {
			p.setPen(Qt::NoPen);
			p.setBrush(isOver() ? QColor(226, 232, 240) : QColor(241, 245, 249));
		} else if (_active) {
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(37, 99, 235));
		} else {
			p.setPen(QPen(QColor(209, 213, 219), 1));
			p.setBrush(QColor(255, 255, 255));
		}
		p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), radius, radius);
		auto left = st::ayuRelayPillPadding;
		if (_plus) {
			const auto top = (height() - st::menuIconAdd.height()) / 2;
			st::menuIconAdd.paint(p, left, top, width());
			left += st::menuIconAdd.width() + st::boxLittleSkip;
		}
		p.setFont(_active ? st::semiboldFont : st::normalFont);
		p.setPen(_active && !_plus ? QColor(255, 255, 255) : QColor(55, 65, 81));
		p.drawText(
			QRect(left, 0, width() - left - st::ayuRelayPillPadding, height()),
			Qt::AlignVCenter | Qt::AlignLeft,
			_text);
	}

private:
	QString _text;
	bool _plus = false;
	bool _active = false;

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
		st::ayuRelayField,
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

class DateTimeRow final : public Ui::RpWidget {
public:
	explicit DateTimeRow(QWidget *parent)
	: RpWidget(parent)
	, _date(Ui::CreateChild<Ui::InputField>(
		this,
		st::ayuRelayField,
		Ui::InputField::Mode::SingleLine,
		rpl::single(u"YYYY-MM-DD"_q)))
	, _clock(Ui::CreateChild<Ui::InputField>(
		this,
		st::ayuRelayField,
		Ui::InputField::Mode::SingleLine,
		rpl::single(u"HH:MM"_q)))
	, _zone(Ui::CreateChild<Ui::FlatLabel>(
		this,
		rpl::single(u"北京时间"_q),
		st::boxDividerLabel)) {
		resize(1, st::ayuRelayInputHeight);
	}

	[[nodiscard]] not_null<Ui::InputField*> date() const {
		return _date;
	}

	[[nodiscard]] not_null<Ui::InputField*> clock() const {
		return _clock;
	}

protected:
	int resizeGetHeight(int newWidth) override {
		const auto gap = st::ayuRelayPillGap;
		const auto zoneWidth = _zone->width();
		const auto dateWidth = std::max(
			(newWidth - zoneWidth - gap * 2) * 48 / 78,
			1);
		const auto clockWidth = std::max(
			newWidth - zoneWidth - gap * 2 - dateWidth,
			1);
		_date->setGeometry(0, 0, dateWidth, st::ayuRelayInputHeight);
		_clock->setGeometry(
			dateWidth + gap,
			0,
			clockWidth,
			st::ayuRelayInputHeight);
		_zone->moveToLeft(
			dateWidth + gap + clockWidth + gap,
			(st::ayuRelayInputHeight - _zone->height()) / 2,
			newWidth);
		return st::ayuRelayInputHeight;
	}

private:
	Ui::InputField *_date = nullptr;
	Ui::InputField *_clock = nullptr;
	Ui::FlatLabel *_zone = nullptr;

};

class SaveRuleButton final : public Ui::AbstractButton {
public:
	explicit SaveRuleButton(QWidget *parent)
	: AbstractButton(parent) {
		resize(1, st::ayuRelaySaveHeight);
	}

protected:
	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(Qt::NoPen);
		p.setBrush(isOver() ? QColor(30, 150, 240) : QColor(29, 155, 240));
		p.drawRoundedRect(rect(), 9, 9);
		p.setPen(QColor(255, 255, 255));
		p.setFont(st::semiboldFont);
		p.drawText(rect(), Qt::AlignCenter, u"保存这条规则"_q);
	}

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

void ToastOn(
		not_null<Window::Controller*> window,
		const QString &text) {
	if (const auto controller = window->sessionController()) {
		controller->showToast(text);
	}
}

void ResolveGroupLink(
		not_null<Window::Controller*> window,
		not_null<Main::Session*> session,
		not_null<QWidget*> guard,
		const QString &text,
		bool allowBroadcast,
		Fn<void(not_null<PeerData*>)> done,
		const QString &reject = QString()) {
	const auto parsed = ParseGroupLink(text.trimmed().toStdString());
	if (!parsed.ok) {
		ToastOn(window, allowBroadcast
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
			ToastOn(window, reject);
			return;
		}
		ToastOn(window, allowBroadcast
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
				ToastOn(window, u"请先加入这个群或频道"_q);
			});
			if (peer) {
				accept(peer);
			}
		})).fail(crl::guard(guard, [=] {
			ToastOn(window, u"没能打开这个邀请链接"_q);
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
				ToastOn(window, allowBroadcast
					? u"没能打开这个群或频道"_q
					: u"没能打开这个群链接"_q);
				return;
			}
			accept(peer);
		})).fail(crl::guard(guard, [=] {
			ToastOn(window, allowBroadcast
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
	ToastOn(window, allowBroadcast
		? u"请先在对话列表里打开过这个群或频道"_q
		: u"请先在对话列表里打开过这个群"_q);
}

void FillEditor(
		not_null<Ui::VerticalLayout*> layout,
		not_null<Window::Controller*> window,
		not_null<Main::Session*> session,
		RuleFields fields,
		not_null<bool*> enabledFlag,
		Fn<void()> prepareSave,
		Fn<void()> saveFailed,
		Fn<void()> afterSave,
		Fn<void(Fn<void(bool)>)> installSave) {
	const auto relay = Controller::TryGet(session);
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
		if (const auto peer = session->data().peerLoaded(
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
	const auto show = window->sessionController()
		? window->sessionController()->uiShow()
		: nullptr;
	if (!show) {
		return;
	}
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
	const auto addSource = [=](not_null<PeerData*> peer) {
				for (const auto &source : draft->sources) {
					if (source.peerId == peer->id.value) {
						ToastOn(window, u"这个来源已经加过了"_q);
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
	};
	sourceRow->setClickedCallback([=] {
		const auto typed = sourceField->getLastText().trimmed();
		if (typed.isEmpty()) {
			ShowJoinedGroupPicker(
				window,
				session,
				u"选择来源群/频道"_q,
				true,
				true,
				false,
				true,
				addSource);
			return;
		}
		ResolveGroupLink(window, session, layout, typed, true, addSource);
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
			ToastOn(window, u"请先添加来源群/频道"_q);
			return;
		}
		if (peer->isBroadcast()) {
			ToastOn(window, u"频道帖子不用指定用户，群来源才需要"_q);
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
			ToastOn(window, 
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
				ToastOn(window, u"这个用户名不是用户"_q);
				return;
			}
			draft->sourceUserId = peerToUser(user->id).bare;
			draft->sourceUserTitle = user->name().toStdString();
			finish();
		})).fail(crl::guard(layout, [=] {
			ToastOn(window, clearField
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
						ToastOn(window, u"请先打开一次这个群"_q);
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
	const auto addTarget = [=](not_null<PeerData*> peer) {
				for (const auto &source : draft->sources) {
					if (source.peerId == peer->id.value) {
						ToastOn(window, u"来源群/频道不能作为目标群"_q);
						return;
					}
				}
				for (const auto &target : draft->targets) {
					if (target.peerId == peer->id.value) {
						ToastOn(window, u"这个目标群已经加过了"_q);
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
					ToastOn(window, u"这个群有话题，请点标签选择话题"_q);
				}
				(*rebuildTargets)();
	};
	targetRow->setClickedCallback([=] {
		const auto typed = targetField->getLastText().trimmed();
		if (typed.isEmpty()) {
			ShowJoinedGroupPicker(
				window,
				session,
				u"选择目标群"_q,
				false,
				false,
				true,
				true,
				addTarget);
			return;
		}
		ResolveGroupLink(window, session, layout, typed, false, addTarget);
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
	const auto dateRow = timeWrap->entity()->add(
		object_ptr<DateTimeRow>(timeWrap->entity()));
	const auto dateField = dateRow->date();
	const auto clockField = dateRow->clock();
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
			st::ayuRelayField,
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
	const auto refreshPace = [=] {
		const auto custom = *customPicked;
		const auto seconds = draft->customIntervalSeconds;
		pace3->setActive(!custom && seconds == 3);
		pace10->setActive(!custom && seconds == 10);
		pace30->setActive(!custom && seconds == 30);
		paceCustom->setActive(custom);
	};
	const auto choosePace = [=](int seconds, bool custom) {
		draft->intervalMode = IntervalMode::Custom;
		intervalGroup->setValue(int(IntervalMode::Custom));
		*customPicked = custom;
		if (!custom) {
			draft->customIntervalSeconds = seconds;
			secondsField->setText(QString::number(seconds));
		}
		refreshPace();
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
	refreshPace();
	showCustom();

	const auto showStart = [=](StartMode mode) {
		draft->startMode = mode;
		syncWrap->toggle(mode == StartMode::Sync, anim::type::instant);
		timeWrap->toggle(mode == StartMode::ByTime, anim::type::instant);
		linkWrap->toggle(mode == StartMode::ByMessage, anim::type::instant);
		intervalCard->toggle(mode != StartMode::Sync, anim::type::instant);
		syncPill->setActive(mode == StartMode::Sync);
		timePill->setActive(mode == StartMode::ByTime);
		linkPill->setActive(mode == StartMode::ByMessage);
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
		object_ptr<SaveRuleButton>(layout),
		st::boxRowPadding);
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
				ToastOn(window, error);
			}
			return;
		}
		if (quiet) {
			if (saveFailed) {
				saveFailed();
			}
			return;
		}
		ToastOn(window, u"已保存"_q);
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
					ToastOn(window, u"日期或时间无法识别"_q);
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
					ToastOn(window, *linkPreviewText);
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
		&controller->window(),
		&controller->session(),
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
		resize(st::ayuRelayToggleWidth, st::ayuRelayToggleHeight);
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
		p.setBrush(_enabled ? QColor(34, 197, 94) : QColor(203, 213, 225));
		p.drawRoundedRect(rect(), height() / 2., height() / 2.);
		const auto knob = st::ayuRelayToggleKnob;
		const auto pad = (height() - knob) / 2;
		const auto left = _enabled ? (width() - knob - pad) : pad;
		p.setBrush(QColor(255, 255, 255));
		p.drawEllipse(QRect(left, pad, knob, knob));
	}

private:
	bool _enabled = false;

};

class ManageHeader final : public Ui::RpWidget {
public:
	ManageHeader(QWidget *parent)
	: RpWidget(parent)
	, _all(Ui::CreateChild<SideAction>(this, u"全部账号"_q, false))
	, _rules(Ui::CreateChild<SideAction>(this, u"规则设置"_q, false))
	, _table(Ui::CreateChild<SideAction>(this, u"表格发送"_q, false))
	, _enableAll(Ui::CreateChild<SideAction>(this, u"全部开启"_q, false))
	, _pauseAll(Ui::CreateChild<SideAction>(this, u"全部暂停"_q, false))
	, _back(Ui::CreateChild<SideAction>(this, u"← 返回全部账号"_q, false))
	, _template(Ui::CreateChild<SideAction>(this, u"+ 新建任务"_q, false))
	, _returnSetup(Ui::CreateChild<SideAction>(this, u"← 任务列表"_q, false)) {
		resize(1, st::ayuRelayHeaderHeight);
		_all->show();
		_rules->hide();
		_table->show();
		_enableAll->show();
		_pauseAll->show();
		_back->show();
		_template->show();
		_returnSetup->show();
	}

	void setTab(int tab, int tablePage) {
		_tab = tab;
		_live = tablePage != 0;
		_all->setActive(tab == 0 || tab == 1);
		_rules->setActive(false);
		_table->setActive(tab == 2);
		_enableAll->setVisible(tab == 0);
		_pauseAll->setVisible(tab == 0);
		_back->setVisible(tab == 1);
		_template->setVisible(tab == 2 && tablePage == 0);
		_template->setActive(tab == 2 && tablePage == 0);
		_returnSetup->setVisible(tab == 2 && tablePage != 0);
		resizeToWidth(width());
		update();
	}

	void setRulesTab(bool rules) {
		setTab(rules ? 1 : 0, 0);
	}

	void onAll(Fn<void()> callback) { _all->setClickedCallback(std::move(callback)); }
	void onRules(Fn<void()> callback) { _rules->setClickedCallback(std::move(callback)); }
	void onTable(Fn<void()> callback) { _table->setClickedCallback(std::move(callback)); }
	void onEnableAll(Fn<void()> callback) { _enableAll->setClickedCallback(std::move(callback)); }
	void onPauseAll(Fn<void()> callback) { _pauseAll->setClickedCallback(std::move(callback)); }
	void onBack(Fn<void()> callback) { _back->setClickedCallback(std::move(callback)); }
	void onTemplate(Fn<void()> callback) { _template->setClickedCallback(std::move(callback)); }
	void onReturnSetup(Fn<void()> callback) { _returnSetup->setClickedCallback(std::move(callback)); }

protected:
	int resizeGetHeight(int newWidth) override {
		const auto top = (st::ayuRelayHeaderHeight - _all->height()) / 2;
		_all->moveToLeft(12, top, newWidth);
		_table->moveToLeft(12 + _all->width() + 6, top, newWidth);
		if (_tab == 1) {
			_back->moveToRight(12, top, newWidth);
		} else if (_tab == 2 && _live) {
			_returnSetup->moveToRight(12, top, newWidth);
		} else if (_tab == 2) {
			_template->moveToRight(12, top, newWidth);
		} else {
			_pauseAll->moveToRight(12, top, newWidth);
			_enableAll->moveToRight(12 + _pauseAll->width() + 6, top, newWidth);
		}
		return st::ayuRelayHeaderHeight;
	}

	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		p.fillRect(rect(), QColor(255, 255, 255, 240));
		p.fillRect(0, height() - 1, width(), 1, QColor(0x1F, 0x5A, 0x66, 40));
		const auto track = QRect(
			8,
			(height() - _all->height() - 8) / 2,
			_all->width() + _table->width() + 14,
			_all->height() + 8);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(194, 224, 200));
		auto hq = PainterHighQualityEnabler(p);
		p.drawRoundedRect(track, track.height() / 2., track.height() / 2.);
	}

private:
	SideAction *_all = nullptr;
	SideAction *_rules = nullptr;
	SideAction *_table = nullptr;
	SideAction *_enableAll = nullptr;
	SideAction *_pauseAll = nullptr;
	SideAction *_back = nullptr;
	SideAction *_template = nullptr;
	SideAction *_returnSetup = nullptr;
	int _tab = 0;
	bool _live = false;
	bool _rulesTab = false;

};

class RelayManagePanel;

QPointer<RelayManagePanel> &OpenedManagePanel() {
	static auto panel = QPointer<RelayManagePanel>();
	return panel;
}

[[nodiscard]] QString AccountRemark(UserId userId) {
	const auto key = QByteArray("ayu_account_remark_")
		+ QByteArray::number(qulonglong(userId.bare));
	return QString::fromUtf8(Core::App().settings().readPref<QByteArray>(
		std::string_view(key.constData(), key.size())));
}

class AccountCard final : public Ui::RpWidget {
public:
	AccountCard(
		QWidget *parent,
		not_null<Main::Session*> session,
		bool current,
		Fn<void(bool)> toggle,
		Fn<void()> settings)
	: RpWidget(parent)
	, _session(session)
	, _current(current)
	, _toggle(Ui::CreateChild<EnableSwitch>(
		this,
		Controller::TryGet(session) && Controller::TryGet(session)->accountEnabled()))
	, _settings(Ui::CreateChild<SideAction>(
		this,
		(Controller::TryGet(session) && Controller::TryGet(session)->accountConfigured())
			? u"设置"_q
			: u"去配置"_q,
		false)) {
		_toggle->setClickedCallback([=] {
			toggle(!_toggle->enabledState());
		});
		_settings->setClickedCallback(std::move(settings));
		_toggle->show();
		_settings->show();
		resize(1, 108);
	}

protected:
	int resizeGetHeight(int newWidth) override {
		_toggle->moveToRight(12, 16, newWidth);
		_settings->moveToRight(12, 72, newWidth);
		return 108;
	}

	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		const auto relay = Controller::TryGet(_session);
		const auto enabled = relay && relay->accountEnabled();
		const auto configured = relay && relay->accountConfigured();
		const auto status = relay ? relay->accountStatus() : u"尚未配置转发规则"_q;
		const auto error = enabled
			&& (status.contains(u"禁止"_q)
				|| status.contains(u"失败"_q)
				|| status.contains(u"无法"_q));
		p.setPen(QPen(QColor(0x1F, 0x5A, 0x66, 26), 1));
		p.setBrush(QColor(255, 255, 255));
		p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 12, 12);
		p.setPen(Qt::NoPen);
		p.setBrush(!configured || !enabled
			? QColor(203, 213, 225)
			: error
			? QColor(239, 68, 68)
			: QColor(34, 197, 94));
		p.drawRoundedRect(QRect(1, 10, 4, height() - 20), 2, 2);

		const auto user = _session->user();
		user->paintUserpicLeft(p, _view, 16, 14, width(), 36);
		p.setPen(QColor(15, 23, 42));
		p.setFont(st::semiboldFont);
		p.drawText(60, 28, user->name());
		const auto remark = AccountRemark(_session->userId());
		auto nameRight = 60 + st::semiboldFont->width(user->name()) + 6;
		if (!remark.isEmpty()) {
			const auto badge = remark.simplified();
			const auto badgeWidth = st::normalFont->width(badge) + 12;
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(241, 245, 249));
			p.drawRoundedRect(QRect(nameRight, 14, badgeWidth, 18), 9, 9);
			p.setPen(QColor(71, 85, 105));
			p.setFont(st::normalFont);
			p.drawText(QRect(nameRight, 14, badgeWidth, 18), Qt::AlignCenter, badge);
			nameRight += badgeWidth + 6;
		}
		if (_current) {
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(219, 234, 254));
			p.drawRoundedRect(QRect(nameRight, 14, 58, 18), 9, 9);
			p.setPen(QColor(37, 99, 235));
			p.setFont(st::normalFont);
			p.drawText(QRect(nameRight, 14, 58, 18), Qt::AlignCenter, u"当前窗口"_q);
		}
		p.setPen(QColor(100, 116, 139));
		p.setFont(st::normalFont);
		p.drawText(60, 48, relay ? relay->accountRoute() : u"尚未配置转发规则"_q);
		p.fillRect(16, 62, width() - 32, 1, QColor(241, 245, 249));
		p.setBrush(!enabled
			? QColor(148, 163, 184)
			: error
			? QColor(239, 68, 68)
			: QColor(34, 197, 94));
		p.setPen(Qt::NoPen);
		p.drawEllipse(QRect(16, 78, 8, 8));
		p.setPen(error ? QColor(220, 38, 38) : QColor(71, 85, 105));
		p.drawText(30, 88, status);
	}

private:
	const not_null<Main::Session*> _session;
	bool _current = false;
	EnableSwitch *_toggle = nullptr;
	SideAction *_settings = nullptr;
	Ui::PeerUserpicView _view;

};

class RelayManagePanel final : public Ui::RpWidget {
public:
	RelayManagePanel(
		QWidget *parent,
		not_null<Window::Controller*> window)
	: RpWidget(parent)
	, _window(window)
	, _header(Ui::CreateChild<ManageHeader>(this))
	, _summary(Ui::CreateChild<Ui::RpWidget>(this))
	, _scroll(Ui::CreateChild<Ui::ScrollArea>(this, st::defaultScrollArea)) {
		setFixedWidth(st::ayuRelayPanelWidth);
		UsePanelBackground(this);
		UsePanelBackground(_scroll);
		UsePanelBackground(_scroll->viewport());
		_header->show();
		_summary->show();
		_header->onAll([=] { showOverview(); });
		_header->onRules([=] {});
		_header->onTable([=] { showTableList(); });
		_header->onBack([=] { showOverview(); });
		_header->onEnableAll([=] { setAllEnabled(true); });
		_header->onPauseAll([=] { setAllEnabled(false); });
		_header->onReturnSetup([=] { showTableList(); });
		_header->onTemplate([=] {
			const auto id = TableSend::Engine::Instance().createTask();
			showTableEdit(id);
		});
		TableSend::Engine::Instance().changes(
		) | rpl::on_next([=] {
			if (_tableTab && _tablePage != 1) {
				base::call_delayed(crl::time(0), this, [=] {
					if (_tablePage == 2) {
						showTableLive(_tableTaskId);
					} else {
						showTableList();
					}
				});
			}
		}, lifetime());
		_summary->paintRequest() | rpl::on_next([=] {
			paintSummary();
		}, _summary->lifetime());
		Core::App().domain().accountsChanges(
		) | rpl::on_next([=] {
			if (_rulesTab && _editSession) {
				auto alive = false;
				for (const auto &account : Core::App().domain().orderedAccounts()) {
					if (account->sessionExists()
						&& &account->session() == _editSession) {
						alive = true;
						break;
					}
				}
				if (!alive) {
					_editSession = nullptr;
					showOverview();
					return;
				}
			}
			if (!_rulesTab) {
				showOverview();
			}
		}, lifetime());
		showOverview();
	}

	void requestSave(bool quiet) {
		if (_save) {
			_save(quiet);
		}
	}

	void closePanel() {
		_window->widget()->showRightColumn(nullptr);
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		auto p = QPainter(this);
		PaintRelayWallpaper(p, e->rect(), devicePixelRatioF());
	}

	void resizeEvent(QResizeEvent *e) override {
		updateControls();
		RpWidget::resizeEvent(e);
	}

	void updateControls() {
		_header->setGeometry(0, 0, width(), st::ayuRelayHeaderHeight);
		const auto summaryHeight = (_rulesTab || _tableTab) ? 0 : st::ayuRelaySummaryHeight;
		_summary->setVisible(!_rulesTab && !_tableTab);
		_summary->setGeometry(0, st::ayuRelayHeaderHeight, width(), summaryHeight);
		const auto top = st::ayuRelayHeaderHeight + summaryHeight;
		_scroll->setGeometry(0, top, width(), std::max(height() - top, 1));
		if (_inner) {
			_inner->setAutoFillBackground(false);
			_inner->resizeToWidth(std::max(width(), 1));
		}
	}

private:
	void paintSummary() {
		auto p = Painter(_summary);
		p.fillRect(_summary->rect(), QColor(255, 255, 255, 240));
		auto logged = 0;
		auto running = 0;
		for (const auto &account : Core::App().domain().orderedAccounts()) {
			if (!account->sessionExists()) {
				continue;
			}
			++logged;
			if (const auto relay = Controller::TryGet(&account->session())) {
				if (relay->accountEnabled()) {
					++running;
				}
			}
		}
		p.setFont(st::semiboldFont);
		p.setPen(QColor(22, 101, 52));
		p.drawText(
			12,
			24,
			u"正在后台转发："_q
				+ QString::number(running)
				+ u" 个账号 / 共 "_q
				+ QString::number(logged)
				+ u" 个已登录"_q);
		p.setFont(st::normalFont);
		p.setPen(QColor(71, 85, 105));
		const auto hint = u"切号不中断 · 独立运行"_q;
		p.drawText(
			_summary->width() - 12 - st::normalFont->width(hint),
			24,
			hint);
	}

	void restoreScroll(int top) {
		base::call_delayed(crl::time(0), this, [=] {
			_scroll->scrollToY(top);
		});
	}

	void showTableList() {
		const auto top = (_tableTab && _tablePage == 0) ? _scroll->scrollTop() : 0;
		_rulesTab = false;
		_tableTab = true;
		_tablePage = 0;
		_save = nullptr;
		_header->setTab(2, 0);
		auto owned = object_ptr<Ui::VerticalLayout>(_scroll);
		FillTableSendList(
			owned.data(),
			_window,
			[=](QString id) { showTableEdit(id); },
			[=](QString id) { showTableLive(id); },
			[=] { showTableList(); });
		_inner = _scroll->setOwnedWidget(std::move(owned));
		_inner->resizeToWidth(std::max(width(), 1));
		updateControls();
		restoreScroll(top);
	}

	void showTableEdit(const QString &id) {
		const auto top = (_tableTab && _tablePage == 1 && _tableTaskId == id)
			? _scroll->scrollTop()
			: 0;
		_rulesTab = false;
		_tableTab = true;
		_tablePage = 1;
		_tableTaskId = id;
		_save = nullptr;
		_header->setTab(2, 1);
		auto owned = object_ptr<Ui::VerticalLayout>(_scroll);
		FillTableSendEdit(
			owned.data(),
			_window,
			id,
			[=](QString liveId) { showTableLive(liveId); },
			[=] { showTableEdit(id); });
		_inner = _scroll->setOwnedWidget(std::move(owned));
		_inner->resizeToWidth(std::max(width(), 1));
		updateControls();
		restoreScroll(top);
	}

	void showTableLive(const QString &id) {
		const auto top = (_tableTab && _tablePage == 2 && _tableTaskId == id)
			? _scroll->scrollTop()
			: 0;
		_rulesTab = false;
		_tableTab = true;
		_tablePage = 2;
		_tableTaskId = id;
		_save = nullptr;
		_header->setTab(2, 2);
		auto owned = object_ptr<Ui::VerticalLayout>(_scroll);
		FillTableSendLive(
			owned.data(),
			_window,
			id,
			[=](QString liveId) { showTableLive(liveId); },
			[=] { showTableLive(id); });
		_inner = _scroll->setOwnedWidget(std::move(owned));
		_inner->resizeToWidth(std::max(width(), 1));
		updateControls();
		restoreScroll(top);
	}

	void setAllEnabled(bool enabled) {
		for (const auto &account : Core::App().domain().orderedAccounts()) {
			if (!account->sessionExists()) {
				continue;
			}
			if (const auto relay = Controller::TryGet(&account->session())) {
				relay->setAccountEnabled(enabled);
			}
		}
		base::call_delayed(crl::time(0), this, [=] {
			showOverview();
		});
	}

	void showOverview() {
		const auto top = (!_rulesTab && !_tableTab)
			? _scroll->scrollTop()
			: (_rulesTab ? _overviewScroll : 0);
		_rulesTab = false;
		_tableTab = false;
		_save = nullptr;
		_header->setTab(0, 0);
		auto owned = object_ptr<Ui::VerticalLayout>(_scroll);
		const auto layout = owned.data();
		AddSkip(layout, 8);
		const auto active = Core::App().domain().active().maybeSession();
		for (const auto &account : Core::App().domain().orderedAccounts()) {
			if (!account->sessionExists()) {
				continue;
			}
			const auto session = &account->session();
			layout->add(
				object_ptr<AccountCard>(
					layout,
					session,
					active == session,
					[=](bool enabled) {
						if (const auto relay = Controller::TryGet(session)) {
							relay->setAccountEnabled(enabled);
						}
						base::call_delayed(crl::time(0), this, [=] {
							showOverview();
						});
					},
					[=] {
						base::call_delayed(crl::time(0), this, [=] {
							showRules(session);
						});
					}),
				style::margins(10, 0, 10, 8));
		}
		AddSkip(layout, 8);
		_inner = _scroll->setOwnedWidget(std::move(owned));
		_inner->resizeToWidth(std::max(width(), 1));
		_summary->update();
		resizeToWidth(width());
		updateControls();
		restoreScroll(top);
	}

	void showRules(Main::Session *session) {
		if (!session) {
			if (const auto controller = _window->sessionController()) {
				session = &controller->session();
			}
		}
		if (!session) {
			return;
		}
		if (!_rulesTab && !_tableTab) {
			_overviewScroll = _scroll->scrollTop();
		}
		_rulesTab = true;
		_tableTab = false;
		_editSession = session;
		_header->setTab(1, 0);
		auto fields = RuleFields();
		if (const auto relay = Controller::TryGet(session)) {
			const auto rules = relay->rules();
			if (!rules.empty()) {
				fields = rules.front();
			}
		}
		_enabled = fields.enabled;
		auto owned = object_ptr<Ui::VerticalLayout>(_scroll);
		const auto layout = owned.data();
		const auto headerRow = layout->add(
			object_ptr<Ui::RpWidget>(layout),
			style::margins(12, 10, 12, 8));
		headerRow->resize(1, 28);
		const auto headerLabel = Ui::CreateChild<Ui::FlatLabel>(
			headerRow,
			u"正在编辑："_q
				+ session->user()->name()
				+ (AccountRemark(session->userId()).isEmpty()
					? QString()
					: (u" ["_q + AccountRemark(session->userId()) + u"]"_q)),
			st::defaultFlatLabel);
		const auto toggle = Ui::CreateChild<EnableSwitch>(headerRow, _enabled);
		const auto toggleText = Ui::CreateChild<Ui::FlatLabel>(
			headerRow,
			_enabled ? u"已开启"_q : u"已关闭"_q,
			st::defaultFlatLabel);
		headerRow->widthValue() | rpl::on_next([=](int width) {
			toggle->setGeometry(
				width - st::ayuRelayToggleWidth,
				2,
				st::ayuRelayToggleWidth,
				st::ayuRelayToggleHeight);
			toggleText->moveToLeft(
				width - st::ayuRelayToggleWidth - 8 - toggleText->width(),
				4,
				width);
			headerLabel->moveToLeft(0, 4, width);
		}, headerRow->lifetime());
		toggle->setClickedCallback([=] {
			_enabled = !_enabled;
			toggle->setEnabledState(_enabled);
			toggleText->setText(_enabled ? u"已开启"_q : u"已关闭"_q);
			base::call_delayed(crl::time(0), this, [=] {
				requestSave(false);
			});
		});
		FillEditor(
			layout,
			_window,
			session,
			std::move(fields),
			&_enabled,
			nullptr,
			nullptr,
			[=] {
				base::call_delayed(crl::time(0), this, [=] {
					showRules(session);
				});
			},
			[=](Fn<void(bool)> callback) { _save = std::move(callback); });
		AddSkip(layout);
		_inner = _scroll->setOwnedWidget(std::move(owned));
		_inner->resizeToWidth(std::max(width(), 1));
		updateControls();
	}

	const not_null<Window::Controller*> _window;
	ManageHeader *_header = nullptr;
	Ui::RpWidget *_summary = nullptr;
	Ui::ScrollArea *_scroll = nullptr;
	Ui::VerticalLayout *_inner = nullptr;
	Main::Session *_editSession = nullptr;
	Fn<void(bool quiet)> _save;
	bool _rulesTab = false;
	bool _tableTab = false;
	int _tablePage = 0;
	QString _tableTaskId;
	bool _enabled = false;
	int _overviewScroll = 0;

};

QPointer<RelayManagePanel> &OpenedRelayPanel() {
	static auto panel = QPointer<RelayManagePanel>();
	return panel;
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


void SaveAyuUserRelayPanel() {
	if (const auto panel = OpenedRelayPanel().data()) {
		panel->requestSave(true);
	}
}

void SaveAndCloseAyuUserRelayPanel() {
	SaveAyuUserRelayPanel();
	if (const auto panel = OpenedRelayPanel().data()) {
		panel->closePanel();
	}
}

void ToggleAyuUserRelayPanel(not_null<Window::SessionController*> controller) {
	if (OpenedRelayPanel()) {
		SaveAyuUserRelayPanel();
		controller->widget()->showRightColumn(nullptr);
		return;
	}
	OpenAyuUserRelayPanel(controller);
}

bool AyuUserRelayPanelOpen() {
	return OpenedRelayPanel() != nullptr;
}

void OpenAyuUserRelayPanel(not_null<Window::SessionController*> controller) {
	if (OpenedRelayPanel()) {
		controller->widget()->showRightColumn(nullptr);
		return;
	}
	const auto window = controller->widget();
	auto panel = object_ptr<RelayManagePanel>(window, &controller->window());
	OpenedRelayPanel() = panel.data();
	window->showRightColumn(std::move(panel));
}

} // namespace Settings
