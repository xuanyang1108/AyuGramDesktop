/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "ayu/features/inbox_summary/inbox_summary_panel.h"

#include "ayu/features/channel_log/channel_log.h"
#include "ayu/features/inbox_summary/inbox_summary.h"
#include "base/unixtime.h"
#include "core/application.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "history/history.h"
#include "history/history_item.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include <crl/crl_on_main.h>
#include "mainwidget.h"
#include "ui/painter.h"
#include "ui/ui_utility.h"
#include "ui/unread_badge_paint.h"
#include "ui/userpic_view.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/scroll_area.h"
#include "ui/text/format_values.h"
#include "window/window_controller.h"
#include "window/window_session_controller.h"
#include "styles/style_ayu_styles.h"
#include "styles/style_dialogs.h"
#include "styles/style_widgets.h"

#include <QtGui/QMouseEvent>

#include <algorithm>

namespace Ayu::InboxSummary {
namespace {

[[nodiscard]] Main::Session *SessionById(uint64 sessionId) {
	for (const auto &[index, account] : Core::App().domain().accounts()) {
		if (const auto session = account->maybeSession()) {
			if (session->uniqueId() == sessionId) {
				return session;
			}
		}
	}
	return nullptr;
}

[[nodiscard]] QString PreviewOf(not_null<HistoryItem*> item) {
	return item->notificationText().text.simplified();
}

const auto kColumnBg = QColor(228, 242, 232);
const auto kColumnBgOver = QColor(214, 232, 218);
const auto kReadElsewhereBg = QColor(46, 168, 82);

} // namespace

class Panel::Rows : public Ui::RpWidget {
public:
	Rows(QWidget *parent, not_null<Window::Controller*> window)
	: RpWidget(parent)
	, _window(window) {
		setMouseTracking(true);
		Store::instance().changes(
		) | rpl::on_next([=] {
			reload();
		}, lifetime());
		reload();
	}

	void setViewportHeight(int height) {
		_viewportHeight = std::max(height, 0);
		applyHeight();
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		Painter p(this);
		p.fillRect(e->rect(), kColumnBg);
		if (Core::App().passcodeLocked()) {
			paintNote(p, u"已锁定"_q);
			return;
		}
		if (_rows.empty()) {
			paintNote(p, u"暂无未读信息"_q);
			return;
		}
		const auto rowHeight = st::defaultDialogRow.height;
		const auto from = std::max(e->rect().top() / rowHeight, 0);
		const auto till = std::min(
			(e->rect().bottom() / rowHeight) + 1,
			int(_rows.size()));
		for (auto index = from; index < till; ++index) {
			paintRow(p, index, index * rowHeight, rowHeight);
		}
	}
	void mouseMoveEvent(QMouseEvent *e) override {
		setHover(rowAt(e->pos().y()));
	}
	void mousePressEvent(QMouseEvent *e) override {
		_pressed = (e->button() == Qt::LeftButton)
			? rowAt(e->pos().y())
			: -1;
	}
	void mouseReleaseEvent(QMouseEvent *e) override {
		const auto row = rowAt(e->pos().y());
		if (e->button() == Qt::LeftButton
			&& row >= 0
			&& row == _pressed) {
			open(row);
		}
		_pressed = -1;
	}
	void leaveEventHook(QEvent *e) override {
		setHover(-1);
		RpWidget::leaveEventHook(e);
	}

private:
	void reload() {
		const auto rows = Store::instance().entries();
		if (_userpics.size() != rows.size()) {
			_userpics.resize(rows.size());
		}
		for (auto i = 0; i < int(rows.size()); ++i) {
			const auto same = (i < int(_rows.size())
				&& _rows[i].sessionId == rows[i].sessionId
				&& _rows[i].peerId == rows[i].peerId);
			if (!same) {
				_userpics[i] = Ui::PeerUserpicView();
			}
		}
		_rows = rows;
		if (_hover >= int(_rows.size())) {
			_hover = -1;
		}
		if (_pressed >= int(_rows.size())) {
			_pressed = -1;
		}
		applyHeight();
		update();
	}
	void applyHeight() {
		const auto content = int(_rows.size()) * st::defaultDialogRow.height;
		resize(width(), std::max(content, _viewportHeight));
	}
	[[nodiscard]] int rowAt(int y) const {
		if (Core::App().passcodeLocked() || _rows.empty()) {
			return -1;
		}
		const auto rowHeight = st::defaultDialogRow.height;
		if (rowHeight <= 0) {
			return -1;
		}
		const auto index = y / rowHeight;
		if (index < 0 || index >= int(_rows.size())) {
			return -1;
		}
		return index;
	}
	void setHover(int index) {
		if (_hover == index) {
			return;
		}
		_hover = index;
		update();
	}
	void paintNote(Painter &p, const QString &text) {
		p.setPen(st::windowSubTextFg);
		p.setFont(st::dialogsTextFont);
		p.drawText(
			rect(),
			Qt::AlignCenter,
			text);
	}
	void paintRow(Painter &p, int index, int top, int rowHeight) {
		const auto &row = _rows[index];
		const auto session = SessionById(row.sessionId);
		const auto peer = session
			? session->data().peerLoaded(row.peerId)
			: nullptr;
		const auto item = session
			? session->data().message(FullMsgId(row.peerId, row.msgId))
			: nullptr;
		const auto title = peer ? peer->name() : QString();
		const auto preview = item
			? PreviewOf(item)
			: (row.messages.empty()
				? QString()
				: row.messages.front().preview);
		const auto accountName = session
			? session->user()->name()
			: QString();
		const auto timeText = Ui::FormatDialogsDate(
			base::unixtime::parse(row.date));
		const auto rowRect = QRect(0, top, width(), rowHeight);
		p.fillRect(
			rowRect,
			(index == _hover) ? kColumnBgOver : kColumnBg);
		if (peer) {
			peer->paintUserpicLeft(
				p,
				_userpics[index],
				st::defaultDialogRow.padding.left(),
				top + st::defaultDialogRow.padding.top(),
				width(),
				st::defaultDialogRow.photoSize);
		}
		const auto padRight = st::defaultDialogRow.padding.right();
		const auto rightLimit = width() - padRight;
		const auto nameLeft = st::defaultDialogRow.nameLeft;
		const auto nameTop = top + st::defaultDialogRow.nameTop;
		const auto tagText = row.topic
			? u"话题"_q
			: (row.mention ? u"@我"_q : u"私聊"_q);
		const auto tagTextWidth = st::inboxSummaryTagFont->width(tagText);
		const auto tagWidth = tagTextWidth
			+ (st::inboxSummaryTagPadX * 2);
		const auto tagHeight = st::inboxSummaryTagFont->height
			+ (st::inboxSummaryTagPadY * 2);
		const auto timeWidth = st::dialogsDateFont->width(timeText);
		const auto timeLeft = rightLimit - timeWidth;
		auto badgeStyle = Ui::UnreadBadgeStyle();
		badgeStyle.align = style::al_left;
		const auto badgeText = (row.unread > 0)
			? QString::number(row.unread)
			: QString();
		const auto badgeSize = badgeText.isEmpty()
			? QSize()
			: Ui::CountUnreadBadgeSize(badgeText, badgeStyle);
		const auto badgeExtra = badgeText.isEmpty()
			? 0
			: (st::inboxSummaryBadgeSkip + badgeSize.width());
		auto nameAvailable = timeLeft
			- st::dialogsDateSkip
			- nameLeft
			- st::inboxSummaryTagSkip
			- tagWidth
			- badgeExtra;
		if (nameAvailable < 0) {
			nameAvailable = 0;
		}
		const auto name = st::semiboldFont->elided(title, nameAvailable);
		const auto nameWidth = st::semiboldFont->width(name);
		p.setPen(st::dialogsNameFg);
		p.setFont(st::semiboldFont);
		p.drawText(
			nameLeft,
			nameTop + st::semiboldFont->ascent,
			name);
		const auto tagLeft = nameLeft + nameWidth + st::inboxSummaryTagSkip;
		const auto tagTop = nameTop
			+ ((st::semiboldFont->height - tagHeight) / 2);
		const auto tagRect = QRect(tagLeft, tagTop, tagWidth, tagHeight);
		{
			PainterHighQualityEnabler hq(p);
			p.setPen(Qt::NoPen);
			p.setBrush((row.topic
				? st::inboxSummaryTopicTagBg
				: row.mention
				? st::inboxSummaryMentionTagBg
				: st::inboxSummaryPrivateTagBg)->c);
			p.drawRoundedRect(tagRect, tagHeight / 2., tagHeight / 2.);
		}
		p.setPen(row.topic
			? st::inboxSummaryTopicTagFg
			: row.mention
			? st::inboxSummaryMentionTagFg
			: st::inboxSummaryPrivateTagFg);
		p.setFont(st::inboxSummaryTagFont);
		p.drawText(
			tagRect.x() + st::inboxSummaryTagPadX,
			tagRect.y()
				+ st::inboxSummaryTagPadY
				+ st::inboxSummaryTagFont->ascent,
			tagText);
		if (!badgeText.isEmpty()) {
			const auto badgeLeft = tagRect.right()
				+ st::inboxSummaryBadgeSkip;
			const auto badgeTop = nameTop
				+ ((st::semiboldFont->height - badgeSize.height()) / 2);
			if (row.readElsewhere) {
				PainterHighQualityEnabler hq(p);
				p.setPen(Qt::NoPen);
				p.setBrush(kReadElsewhereBg);
				const auto badgeRect = QRect(
					badgeLeft,
					badgeTop,
					badgeSize.width(),
					badgeSize.height());
				p.drawRoundedRect(
					badgeRect,
					badgeSize.height() / 2.,
					badgeSize.height() / 2.);
				p.setPen(st::dialogsUnreadFg);
				p.setFont(badgeStyle.font);
				const auto textWidth = badgeStyle.font->width(badgeText);
				p.drawText(
					badgeRect.x() + ((badgeRect.width() - textWidth) / 2),
					badgeRect.y()
						+ ((badgeRect.height() - badgeStyle.font->height) / 2)
						+ badgeStyle.font->ascent,
					badgeText);
			} else {
				Ui::PaintUnreadBadge(
					p,
					badgeText,
					badgeLeft,
					badgeTop,
					badgeStyle);
			}
		}
		p.setPen(st::dialogsDateFg);
		p.setFont(st::dialogsDateFont);
		p.drawText(
			timeLeft,
			nameTop + st::semiboldFont->height - st::normalFont->descent,
			timeText);

		const auto textLeft = st::defaultDialogRow.textLeft;
		const auto textTop = top + st::defaultDialogRow.textTop;
		const auto prefix = u"收到账号"_q;
		const auto prefixWidth = st::dialogsTextFont->width(prefix);
		const auto accountRoom = std::max((rightLimit - textLeft) / 2, 0);
		const auto account = st::dialogsTextFont->elided(
			accountName,
			std::max(
				accountRoom - prefixWidth - st::inboxSummaryAccountGap,
				0));
		const auto accountWidth = st::dialogsTextFont->width(account);
		const auto blockWidth = prefixWidth
			+ st::inboxSummaryAccountGap
			+ accountWidth;
		const auto blockLeft = rightLimit - blockWidth;
		auto previewRoom = blockLeft - st::inboxSummaryAccountSkip - textLeft;
		if (previewRoom < 0) {
			previewRoom = 0;
		}
		const auto previewText = st::dialogsTextFont->elided(
			preview,
			previewRoom);
		const auto textBaseline = textTop + st::dialogsTextFont->ascent;
		p.setPen(st::dialogsTextFg);
		p.setFont(st::dialogsTextFont);
		p.drawText(textLeft, textBaseline, previewText);
		p.setPen(st::windowSubTextFg);
		p.drawText(blockLeft, textBaseline, prefix);
		p.setPen(st::windowBoldFg);
		p.drawText(
			blockLeft + prefixWidth + st::inboxSummaryAccountGap,
			textBaseline,
			account);
		p.fillRect(
			nameLeft,
			top + rowHeight - st::lineWidth,
			std::max(rightLimit - nameLeft, 0),
			st::lineWidth,
			st::shadowFg);
	}
	void open(int index) {
		if (Core::App().passcodeLocked()) {
			return;
		}
		if (index < 0 || index >= int(_rows.size())) {
			return;
		}
		const auto row = _rows[index];
		const auto session = SessionById(row.sessionId);
		if (!session) {
			return;
		}
		const auto account = &session->account();
		const auto peerId = row.peerId;
		const auto msgId = row.msgId;
		const auto window = _window;
		// WHY: the window can still show 雪儿 while the app-wide active
		// account is already 小辣椒. domain().activate then returns
		// without changing this window, so the dialog never opens.
		if (&window->account() != account) {
			window->showAccount(account);
		}
		Core::App().domain().activate(account);
		crl::on_main(window->widget(), [=] {
			if (&window->account() != account) {
				window->showAccount(account);
			}
			const auto controller = window->sessionController();
			if (!controller || &controller->session().account() != account) {
				return;
			}
			auto params = Window::SectionShow(
				Window::SectionShow::Way::ClearStack,
				anim::type::instant);
			params.preferCurrentWindow = true;
			if (const auto item = controller->session().data().message(
					FullMsgId(peerId, msgId))) {
				controller->content()->showMessage(item, params);
			} else {
				controller->showPeerHistory(peerId, params, msgId);
			}
			controller->window().hideSettingsAndLayer();
			controller->window().activate();
		});
	}

	const not_null<Window::Controller*> _window;
	std::vector<Entry> _rows;
	std::vector<Ui::PeerUserpicView> _userpics;
	int _viewportHeight = 0;
	int _hover = -1;
	int _pressed = -1;

};

Panel::Panel(QWidget *parent, not_null<Window::Controller*> window)
: RpWidget(parent)
, _window(window)
, _scroll(this, st::defaultScrollArea) {
	setFocusPolicy(Qt::NoFocus);
	_scroll->show();
	_rows = _scroll->setOwnedWidget(object_ptr<Rows>(this, _window));
	_log = Ui::CreateChild<Ui::LinkButton>(
		this,
		u"频道记录"_q,
		st::defaultLinkButton);
	_log->setClickedCallback([=] {
		if (!Core::App().passcodeLocked()) {
			Ayu::ChannelLog::ShowSettings(_window);
		}
	});
	_log->show();

	style::PaletteChanged(
	) | rpl::on_next([=] {
		update();
		_rows->update();
	}, lifetime());
	Core::App().passcodeLockValue(
	) | rpl::on_next([=](bool locked) {
		_rows->update();
		_log->setVisible(!locked);
	}, lifetime());
}

Panel::~Panel() = default;

int Panel::headerHeight() const {
	return st::inboxSummaryTitleTop
		+ st::inboxSummaryTitleFont->height
		+ st::inboxSummaryTitleBottom;
}

void Panel::layoutList() {
	const auto header = headerHeight();
	const auto listHeight = std::max(height() - header, 0);
	_scroll->setGeometry(0, header, width(), listHeight);
	_rows->setViewportHeight(listHeight);
	_rows->resize(width(), std::max(_rows->height(), listHeight));
	_log->moveToRight(
		st::inboxChannelLogRight,
		st::inboxSummaryTitleTop);
}

void Panel::resizeEvent(QResizeEvent *e) {
	layoutList();
}

void Panel::paintEvent(QPaintEvent *e) {
	Painter p(this);
	p.fillRect(e->rect(), kColumnBg);
	p.fillRect(0, 0, st::lineWidth, height(), st::shadowFg);
	p.setPen(st::windowBoldFg);
	p.setFont(st::inboxSummaryTitleFont);
	p.drawText(
		st::inboxSummaryTitleLeft,
		st::inboxSummaryTitleTop + st::inboxSummaryTitleFont->ascent,
		u"未读信息"_q);
	const auto header = headerHeight();
	p.fillRect(
		0,
		header - st::lineWidth,
		width(),
		st::lineWidth,
		st::shadowFg);
}

} // namespace Ayu::InboxSummary
