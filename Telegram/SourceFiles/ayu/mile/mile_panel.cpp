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
#include <QtGui/QDragEnterEvent>
#include <QtGui/QDropEvent>
#include <QtGui/QImage>
#include <QtGui/QImageReader>
#include <QtGui/QPainterPath>
#include <QtWidgets/QFileDialog>

#include <algorithm>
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
	Templates,
};

struct Host {
	not_null<Window::SessionController*> controller;
	PeerData *peer = nullptr;
	GroupConfig *config = nullptr;
	not_null<Ui::VerticalLayout*> inner;
	std::function<void()> save;
	std::function<void()> refresh;
	base::unique_qptr<Ui::PopupMenu> *menu = nullptr;

};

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
	case Page::Bind: return u"绑定机器人"_q;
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
	case Page::Schedule: return u"定时消息"_q;
	case Page::Cold: return u"冷场提醒"_q;
	case Page::Rules: return u"自动规则"_q;
	case Page::GroupCommands: return u"全部群组命令"_q;
	case Page::Stats: return u"统计报表"_q;
	case Page::PointRules: return u"积分规则"_q;
	case Page::Levels: return u"积分等级"_q;
	case Page::Play: return u"积分玩法"_q;
	case Page::Buy: return u"购买积分"_q;
	case Page::Ledger: return u"积分台账"_q;
	case Page::Archives: return u"档案模板"_q;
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
		Host &host,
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
	const auto button = host.inner->add(object_ptr<Ui::SettingsButton>(
		host.inner,
		rpl::single(title + u" · "_q + label),
		st::settingsButtonNoIcon));
	button->setClickedCallback([=, &host] {
		if (!host.menu) {
			return;
		}
		*host.menu = base::make_unique_q<Ui::PopupMenu>(
			button,
			st::popupMenuWithIcons);
		for (const auto &option : options) {
			(*host.menu)->addAction(option.second, [=] {
				*value = option.first;
				host.refresh();
			});
		}
		(*host.menu)->popup(button->mapToGlobal(
			QPoint(0, button->height())));
	});
}

void EditNamed(
		Host &host,
		std::vector<NamedText> *rows,
		const QString &nameHolder,
		const QString &textHolder) {
	auto index = 0;
	for (const auto &row : *rows) {
		const auto caption = row.text.isEmpty()
			? row.name
			: (row.name + u" → "_q + row.text);
		AddNav(host.inner, caption, [=, &host] {
			if (index >= 0 && index < int(rows->size())) {
				rows->erase(rows->begin() + index);
				host.refresh();
			}
		});
		++index;
	}
	const auto name = AddLine(host.inner, nameHolder, QString());
	const auto text = textHolder.isEmpty()
		? nullptr
		: AddLine(host.inner, textHolder, QString()).get();
	AddPrimary(host.inner, u"添加"_q, [=, &host] {
		const auto title = name->getLastText().trimmed();
		if (title.isEmpty()) {
			return;
		}
		rows->push_back({
			.name = title,
			.text = text ? text->getLastText().trimmed() : QString(),
			.enabled = true,
		});
		host.refresh();
	});
	AddNote(host.inner, u"点一条即可删除。"_q);
}

void EditButtons(
		Host &host,
		std::vector<TextButton> *rows,
		const QString &textHolder,
		const QString &urlHolder) {
	auto index = 0;
	for (const auto &row : *rows) {
		const auto caption = row.url.isEmpty()
			? row.text
			: (row.text + u" → "_q + row.url);
		AddNav(host.inner, caption, [=, &host] {
			if (index >= 0 && index < int(rows->size())) {
				rows->erase(rows->begin() + index);
				host.refresh();
			}
		});
		++index;
	}
	const auto text = AddLine(host.inner, textHolder, QString());
	const auto url = urlHolder.isEmpty()
		? nullptr
		: AddLine(host.inner, urlHolder, QString()).get();
	AddPrimary(host.inner, u"添加"_q, [=, &host] {
		const auto title = text->getLastText().trimmed();
		if (title.isEmpty()) {
			return;
		}
		rows->push_back({
			.text = title,
			.url = url ? url->getLastText().trimmed() : QString(),
		});
		host.refresh();
	});
	AddNote(host.inner, u"点一条即可删除。"_q);
}

bool EnsurePeer(Host &host) {
	if (host.peer) {
		return true;
	}
	host.controller->showToast(u"先打开一个群，再点管理按钮"_q);
	return false;
}

bool EnsureBound(Host &host) {
	if (!EnsurePeer(host)) {
		return false;
	}
	if (host.config->bound && !host.config->token.isEmpty()) {
		return true;
	}
	host.controller->showToast(u"请先给这个群绑定机器人"_q);
	return false;
}

void FillBind(Host &host) {
	const auto bound = host.config->bound && !host.config->token.isEmpty();
	host.inner->add(
		object_ptr<Ui::FlatLabel>(
			host.inner,
			rpl::single(u"当前状态"_q),
			st::boxDividerLabel),
		st::boxRowPadding);
	host.inner->add(
		object_ptr<Ui::FlatLabel>(
			host.inner,
			rpl::single(bound ? u"已绑定"_q : u"未绑定"_q),
			st::boxTitle),
		st::boxRowPadding);
	const auto token = AddLine(
		host.inner,
		u"粘贴 BotFather 发给你的 Token"_q,
		bound ? host.config->token : QString());
	auto shown = bound
		? (host.config->botName
			+ (host.config->botUsername.isEmpty()
				? QString()
				: (u"  @"_q + host.config->botUsername)))
		: u"机器人名称和用户名"_q;
	AddLine(host.inner, u"绑定后显示"_q, shown)->setDisabled(true);
	AddNote(
		host.inner,
		u"每个群绑定自己的机器人。需要机器人身份才能完成的功能，由这个机器人执行。可以在这里更换或解除绑定。"_q);
	AddPrimary(host.inner, u"绑定"_q, [=, &host] {
		if (!EnsurePeer(host)) {
			return;
		}
		const auto value = token->getLastText().trimmed();
		if (!value.contains(QLatin1Char(':'))) {
			host.controller->showToast(u"Token 格式不对"_q);
			return;
		}
		host.controller->showToast(u"正在验证 Token"_q);
		Runtime::Call(
			value,
			u"getMe"_q,
			QJsonObject(),
			[=, &host](QJsonObject result, QString error) {
				if (!error.isEmpty()) {
					host.controller->showToast(error);
					return;
				}
				host.config->token = value;
				host.config->bound = true;
				host.config->botName = result.value(u"first_name"_q).toString();
				host.config->botUsername = result.value(u"username"_q).toString();
				host.save();
				host.refresh();
			});
	});
	const auto unbind = host.inner->add(
		object_ptr<Ui::RoundButton>(
			host.inner,
			rpl::single(u"解除绑定"_q),
			st::defaultBoxButton),
		st::boxRowPadding);
	unbind->setFullWidth(
		st::columnMinimalWidthThird
			- st::boxRowPadding.left()
			- st::boxRowPadding.right());
	unbind->setClickedCallback([=, &host] {
		host.config->bound = false;
		host.config->token.clear();
		host.config->botName.clear();
		host.config->botUsername.clear();
		host.save();
		host.refresh();
	});
}

void FillApiList(Host &host, const QString &method, const QString &empty) {
	if (!EnsureBound(host)) {
		return;
	}
	const auto inner = host.inner.get();
	auto guard = QPointer<Ui::VerticalLayout>(inner);
	const auto token = host.config->token;
	const auto chatId = host.config->chatId;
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
	[[nodiscard]] rpl::producer<> backClicks() const;

protected:
	void paintEvent(QPaintEvent *e) override;
	void resizeEvent(QResizeEvent *e) override;

private:
	const not_null<Window::SessionController*> _controller;
	object_ptr<Ui::IconButton> _back;
	PeerData *_peer = nullptr;
	QString _title;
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

rpl::producer<> Panel::Header::backClicks() const {
	return _backClicks.events();
}

void Panel::Header::resizeEvent(QResizeEvent *e) {
	_back->moveToLeft(0, (height() - _back->height()) / 2);
	RpWidget::resizeEvent(e);
}

void Panel::Header::paintEvent(QPaintEvent *e) {
	Painter p(this);
	p.fillRect(rect(), st::windowBg);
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
	p.setPen(st::windowSubTextFg);
	p.setFont(st::normalFont);
	const auto line = st::normalFont->height;
	p.drawText(
		left,
		st::mileHeaderPhotoTop + st::semiboldFont->height,
		textWidth,
		line,
		Qt::AlignLeft | Qt::AlignVCenter,
		MembersText(_peer));
	p.drawText(
		left,
		st::mileHeaderPhotoTop + st::semiboldFont->height + line,
		textWidth,
		line,
		Qt::AlignLeft | Qt::AlignVCenter,
		u"ID: "_q + BotChatId(_peer));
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

void AddMediaPicker(Host &host, std::vector<MediaRef> *media) {
	const auto well = host.inner->add(object_ptr<Panel::MediaWell>(
		host.inner,
		host.controller,
		media));
	const auto local = host.inner->add(
		object_ptr<Ui::RoundButton>(
			host.inner,
			rpl::single(u"本地上传"_q),
			st::defaultBoxButton),
		st::boxRowPadding);
	local->setClickedCallback([=, &host] {
		const auto paths = QFileDialog::getOpenFileNames(
			host.inner,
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
	AddNav(host.inner, u"通过 Telegram 上传"_q, [&] {
		host.controller->showToast(
			u"从 Telegram 或微信把照片或视频拖到上面的区域"_q);
	});
	const auto library = host.inner->add(object_ptr<Ui::SettingsButton>(
		host.inner,
		rpl::single(u"素材库"_q),
		st::settingsButtonNoIcon));
	library->setClickedCallback([=, &host] {
		if (!host.menu) {
			return;
		}
		*host.menu = base::make_unique_q<Ui::PopupMenu>(
			library,
			st::popupMenuWithIcons);
		const auto files = LibraryFiles();
		if (files.isEmpty()) {
			(*host.menu)->addAction(u"素材库是空的"_q, [] {});
		}
		for (const auto &file : files) {
			(*host.menu)->addAction(QFileInfo(file).fileName(), [=] {
				auto ref = MediaRef();
				SetMediaFile(&ref, file, false);
				if (!ref.path.isEmpty()) {
					media->push_back(std::move(ref));
				}
				well->reload();
			});
		}
		(*host.menu)->popup(library->mapToGlobal(
			QPoint(0, library->height())));
	});
}

void FillStart(Host &host) {
	AddToggle(host.inner, u"启用"_q, &host.config->startEnabled);
	AddNote(host.inner, u"当前未启用时，保存不会自动打开开关。"_q);
	const auto text = AddText(
		host.inner,
		u"消息内容"_q,
		host.config->startText);
	AddMediaPicker(host, &host.config->startMedia);
	EditButtons(
		host,
		&host.config->startButtons,
		u"按钮文字"_q,
		u"按钮链接，可留空"_q);
	AddPrimary(host.inner, u"保存启动消息"_q, [=, &host] {
		host.config->startText = text->getLastText();
		host.save();
	});
}

void FillWelcome(Host &host) {
	AddToggle(host.inner, u"开启欢迎"_q, &host.config->welcomeEnabled);
	AddNote(host.inner, u"可用 {用户名字} {用户名} {ID}"_q);
	const auto text = AddText(
		host.inner,
		u"消息内容"_q,
		host.config->welcomeText);
	AddMediaPicker(host, &host.config->welcomeMedia);
	AddChoice(host, u"定时删除"_q, &host.config->welcomeDeleteAfter, {
		{ u"off"_q, u"关闭"_q },
		{ u"60"_q, u"1 分钟"_q },
		{ u"300"_q, u"5 分钟"_q },
		{ u"3600"_q, u"1 小时"_q },
	});
	AddChoice(host, u"删除方式"_q, &host.config->welcomeDeleteMode, {
		{ u"none"_q, u"不删除"_q },
		{ u"delete"_q, u"到时删除"_q },
	});
	AddPrimary(host.inner, u"保存欢迎"_q, [=, &host] {
		host.config->welcomeText = text->getLastText();
		host.save();
	});
}

void FillVerify(Host &host) {
	AddToggle(host.inner, u"入群验证"_q, &host.config->verifyEnabled);
	AddToggle(host.inner, u"入群申请验证"_q, &host.config->verifyJoinRequest);
	AddNote(
		host.inner,
		u"按钮确认：新成员先被禁言，点确认后解除。超时按失败方式处理。入群申请会检查用户名、Premium 和简介链接。"_q);
	const auto seconds = AddLine(
		host.inner,
		u"验证时间（秒）"_q,
		QString::number(host.config->verifySeconds));
	AddChoice(host, u"验证失败处理方式"_q, &host.config->verifyFail, {
		{ u"kick"_q, u"移出"_q },
		{ u"mute"_q, u"禁言"_q },
		{ u"ban"_q, u"封禁"_q },
	});
	AddToggle(host.inner, u"用户必须有用户名"_q, &host.config->verifyNeedUsername);
	AddToggle(
		host.inner,
		u"必须是 Telegram Premium 会员"_q,
		&host.config->verifyNeedPremium);
	AddToggle(
		host.inner,
		u"用户简介没有链接"_q,
		&host.config->verifyBioNoLink);
	const auto prompt = AddText(
		host.inner,
		u"验证提示"_q,
		host.config->verifyPrompt);
	const auto banText = AddLine(
		host.inner,
		u"封禁处罚消息"_q,
		host.config->verifyBanText);
	const auto pending = AddLine(
		host.inner,
		u"处罚未完成提示"_q,
		host.config->verifyPendingText);
	AddPrimary(host.inner, u"保存验证设置"_q, [=, &host] {
		host.config->verifySeconds = std::max(15, seconds->getLastText().toInt());
		host.config->verifyPrompt = prompt->getLastText();
		host.config->verifyBanText = banText->getLastText();
		host.config->verifyPendingText = pending->getLastText();
		host.save();
	});
}

void FillFilters(Host &host) {
	AddNote(
		host.inner,
		u"可增、删除，每条单独开关。关键词按字面包含或完全匹配。未添加并打开之前，不会过滤任何消息。"_q);
	EditNamed(host, &host.config->keywords, u"关键词"_q, u"equals 表示完全匹配，留空则包含"_q);
	AddToggle(host.inner, u"媒体过滤"_q, &host.config->filterMedia);
	AddToggle(host.inner, u"转发过滤"_q, &host.config->filterForward);
	AddToggle(host.inner, u"刷屏过滤"_q, &host.config->filterFlood);
	AddChoice(host, u"处罚"_q, &host.config->filterPenalty, {
		{ u"none"_q, u"不处罚"_q },
		{ u"mute"_q, u"禁言"_q },
		{ u"ban"_q, u"封禁"_q },
	});
	AddToggle(host.inner, u"同时删除该条消息"_q, &host.config->filterDelete);
	AddToggle(host.inner, u"管理员豁免"_q, &host.config->filterAdminExempt);
	AddNote(host.inner, u"刷屏、转发或关键词命中后，可以把下面的提示发到群里。"_q);
	const auto notice = AddText(
		host.inner,
		u"过滤提示"_q,
		host.config->filterNotice);
	AddMediaPicker(host, &host.config->filterNoticeMedia);
	AddPrimary(host.inner, u"保存设置"_q, [=, &host] {
		host.config->filterNotice = notice->getLastText();
		host.save();
	});
}

void FillSimpleText(
		Host &host,
		QString *value,
		const QString &placeholder,
		const QString &saveLabel) {
	const auto field = AddText(host.inner, placeholder, *value);
	AddPrimary(host.inner, saveLabel, [=, &host] {
		*value = field->getLastText();
		host.save();
	});
}

void FillMembers(Host &host) {
	if (!EnsureBound(host)) {
		return;
	}
	const auto userId = AddLine(host.inner, u"用户 ID"_q, QString());
	const auto act = [&](const QString &label, const QString &method, bool ban) {
		AddPrimary(host.inner, label, [=, &host] {
			const auto id = userId->getLastText().trimmed().toLongLong();
			if (!id) {
				host.controller->showToast(u"填写用户 ID"_q);
				return;
			}
			auto args = QJsonObject{
				{ u"chat_id"_q, host.config->chatId },
				{ u"user_id"_q, double(id) },
			};
			if (method == u"restrictChatMember"_q) {
				args.insert(u"permissions"_q, QJsonObject{
					{ u"can_send_messages"_q, !ban },
				});
			}
			Runtime::Call(
				host.config->token,
				method,
				args,
				[=](QJsonObject, QString error) {
					host.controller->showToast(
						error.isEmpty() ? u"已提交给机器人"_q : error);
				});
		});
	};
	act(u"禁言"_q, u"restrictChatMember"_q, true);
	act(u"解除禁言"_q, u"restrictChatMember"_q, false);
	act(u"踢出"_q, u"banChatMember"_q, true);
	act(u"解除封禁"_q, u"unbanChatMember"_q, false);
	AddNote(host.inner, u"踢出后如需允许再次加入，再点解除封禁。"_q);
}

void FillBroadcast(Host &host) {
	const auto text = AddText(
		host.inner,
		u"消息内容"_q,
		host.config->broadcastText);
	AddMediaPicker(host, &host.config->broadcastMedia);
	const auto target = AddLine(
		host.inner,
		u"用户 ID，留空则发到本群"_q,
		QString());
	AddPrimary(host.inner, u"发送"_q, [=, &host] {
		if (!EnsureBound(host)) {
			return;
		}
		const auto body = text->getLastText().trimmed();
		if (body.isEmpty() && !HasMedia(host.config->broadcastMedia)) {
			return;
		}
		host.config->broadcastText = body;
		host.save();
		const auto custom = target->getLastText().trimmed();
		Runtime::Send(
			host.config->token,
			custom.isEmpty() ? host.config->chatId : custom,
			body,
			host.config->broadcastMedia,
			[=](QString error) {
				host.controller->showToast(
					error.isEmpty() ? u"已发送"_q : error);
			});
	});
}

void FillCommands(Host &host, std::vector<NamedText> *rows, const QString &scope) {
	EditNamed(host, rows, u"命令，不含斜杠"_q, u"说明"_q);
	AddPrimary(host.inner, u"写入机器人"_q, [=, &host] {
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
			host.config->token,
			u"setMyCommands"_q,
			QJsonObject{
				{ u"commands"_q, commands },
				{ u"scope"_q, QJsonObject{ { u"type"_q, scope } } },
			},
			[=](QJsonObject, QString error) {
				host.save();
				host.controller->showToast(
					error.isEmpty() ? u"命令已写入"_q : error);
			});
	});
}

void FillLogs(Host &host) {
	if (host.config->logs.isEmpty()) {
		AddNote(host.inner, u"还没有操作记录。"_q);
		return;
	}
	for (auto i = host.config->logs.rbegin(); i != host.config->logs.rend(); ++i) {
		AddNote(host.inner, *i);
	}
}

void FillStats(Host &host) {
	auto welcome = 0;
	auto verify = 0;
	auto filter = 0;
	auto points = 0;
	for (const auto &line : host.config->logs) {
		if (line.contains(u"欢迎"_q)) {
			++welcome;
		} else if (line.contains(u"验证"_q)) {
			++verify;
		} else if (line.contains(u"过滤"_q)) {
			++filter;
		} else if (line.contains(u"签到"_q) || line.contains(u"定时"_q)) {
			++points;
		}
	}
	AddNote(host.inner, u"欢迎 %1"_q.arg(welcome));
	AddNote(host.inner, u"验证 %1"_q.arg(verify));
	AddNote(host.inner, u"过滤 %1"_q.arg(filter));
	AddNote(host.inner, u"签到或定时 %1"_q.arg(points));
	AddNote(host.inner, u"积分成员 %1"_q.arg(host.config->members.size()));
	AddNote(
		host.inner,
		u"这些数字来自本机记录，只统计这个客户端开着时机器人做过的事。"_q);
}

void FillLevels(Host &host) {
	auto index = 0;
	for (const auto &level : host.config->levels) {
		AddNav(
			host.inner,
			level.name + u" · "_q + QString::number(level.minPoints),
			[=, &host] {
				if (index < int(host.config->levels.size())) {
					host.config->levels.erase(host.config->levels.begin() + index);
					host.refresh();
				}
			});
		++index;
	}
	const auto name = AddLine(host.inner, u"等级名称"_q, QString());
	const auto minPoints = AddLine(host.inner, u"所需积分"_q, QString());
	AddPrimary(host.inner, u"添加等级"_q, [=, &host] {
		const auto title = name->getLastText().trimmed();
		if (title.isEmpty()) {
			return;
		}
		host.config->levels.push_back({
			.name = title,
			.minPoints = minPoints->getLastText().toInt(),
		});
		host.refresh();
	});
	AddPrimary(host.inner, u"保存"_q, [&] { host.save(); });
}

void FillBuy(Host &host) {
	const auto userId = AddLine(host.inner, u"用户 ID"_q, QString());
	const auto amount = AddLine(host.inner, u"积分数量"_q, QString());
	const auto note = AddLine(host.inner, u"备注"_q, u"购买"_q);
	AddNote(
		host.inner,
		u"这里把一笔积分记到台账。收款仍在群外完成，客户端不处理支付。"_q);
	AddPrimary(host.inner, u"记入台账"_q, [=, &host] {
		const auto id = userId->getLastText().trimmed().toLongLong();
		const auto delta = amount->getLastText().trimmed().toInt();
		if (!id || !delta) {
			host.controller->showToast(u"填写用户 ID 和数量"_q);
			return;
		}
		auto found = false;
		for (auto &member : host.config->members) {
			if (member.userId == id) {
				member.points += delta;
				found = true;
				break;
			}
		}
		if (!found) {
			host.config->members.push_back({
				.userId = id,
				.points = delta,
			});
		}
		host.config->ledger.push_back({
			.userId = id,
			.delta = delta,
			.reason = note->getLastText().trimmed(),
			.at = QDateTime::currentSecsSinceEpoch(),
		});
		host.save();
	});
}

void FillLedger(Host &host) {
	if (host.config->ledger.empty()) {
		AddNote(host.inner, u"还没有积分记录。"_q);
		return;
	}
	for (auto i = host.config->ledger.rbegin(); i != host.config->ledger.rend(); ++i) {
		AddNote(
			host.inner,
			QString::number(i->userId)
				+ u" "_q
				+ i->name
				+ u" "_q
				+ QString::number(i->delta)
				+ u" "_q
				+ i->reason);
	}
}

void FillArchives(Host &host) {
	AddNote(
		host.inner,
		u"模板列表 %1，启用 %2"_q
			.arg(host.config->archives.size())
			.arg(std::count_if(
				host.config->archives.begin(),
				host.config->archives.end(),
				[](const NamedText &row) { return row.enabled; })));
	auto index = 0;
	for (auto &row : host.config->archives) {
		const auto title = MediaLabel(row.media).isEmpty()
			? row.name
			: (row.name + u" ["_q + MediaLabel(row.media) + u"]"_q);
		AddToggle(host.inner, title, &row.enabled);
		AddNav(host.inner, u"删除 "_q + row.name, [=, &host] {
			if (index < int(host.config->archives.size())) {
				host.config->archives.erase(host.config->archives.begin() + index);
				host.refresh();
			}
		});
		++index;
	}
	const auto name = AddLine(host.inner, u"模板名称"_q, QString());
	const auto body = AddText(host.inner, u"自助认证、轮播、搜索说明"_q, QString());
	AddMediaPicker(host, &host.config->archiveDraft);
	AddPrimary(host.inner, u"新增模板"_q, [=, &host] {
		const auto title = name->getLastText().trimmed();
		if (title.isEmpty()) {
			return;
		}
		host.config->archives.push_back({
			.name = title,
			.text = body->getLastText(),
			.enabled = true,
			.media = host.config->archiveDraft,
		});
		host.config->archiveDraft = {};
		host.save();
		host.refresh();
	});
}

void FillPage(Host &host, Page page) {
	switch (page) {
	case Page::Bind:
		FillBind(host);
		break;
	case Page::BotAdmins:
	case Page::Admins:
		FillApiList(
			host,
			u"getChatAdministrators"_q,
			u"没有查到管理员。"_q);
		break;
	case Page::BotRights:
		if (EnsureBound(host)) {
			AddNote(host.inner, u"正在查询这个机器人在本群的身份…"_q);
			Runtime::Call(
				host.config->token,
				u"getMe"_q,
				QJsonObject(),
				[=, &host](QJsonObject me, QString error) {
					if (!error.isEmpty()) {
						host.controller->showToast(error);
						return;
					}
					Runtime::Call(
						host.config->token,
						u"getChatMember"_q,
						QJsonObject{
							{ u"chat_id"_q, host.config->chatId },
							{ u"user_id"_q, me.value(u"id"_q).toDouble() },
						},
						[=](QJsonObject result, QString memberError) {
							host.controller->showToast(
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
		for (const auto &row : host.config->autoReplies) {
			const auto label = row.name
				+ u" → "_q
				+ row.text
				+ (MediaLabel(row.media).isEmpty()
					? QString()
					: (u" ["_q + MediaLabel(row.media) + u"]"_q));
			AddNav(host.inner, label, [=, &host] {
				if (index < int(host.config->autoReplies.size())) {
					host.config->autoReplies.erase(
						host.config->autoReplies.begin() + index);
					host.refresh();
				}
			});
			++index;
		}
		const auto keyword = AddLine(host.inner, u"关键词"_q, QString());
		const auto reply = AddText(host.inner, u"回复内容"_q, QString());
		AddMediaPicker(host, &host.config->autoReplyDraft);
		AddPrimary(host.inner, u"添加"_q, [=, &host] {
			const auto word = keyword->getLastText().trimmed();
			if (word.isEmpty()) {
				return;
			}
			host.config->autoReplies.push_back({
				.name = word,
				.text = reply->getLastText(),
				.enabled = true,
				.media = host.config->autoReplyDraft,
			});
			host.config->autoReplyDraft = {};
			host.save();
			host.refresh();
		});
	} break;
	case Page::Service: {
		const auto chat = AddLine(
			host.inner,
			u"客服群 ID，私聊会转发到这里"_q,
			host.config->serviceChatId);
		AddNote(
			host.inner,
			u"转发到客服群时带上这块媒体。这不是远程控制客服版本的后台。"_q);
		AddMediaPicker(host, &host.config->serviceMedia);
		AddPrimary(host.inner, u"保存"_q, [=, &host] {
			host.config->serviceChatId = chat->getLastText().trimmed();
			host.save();
		});
	} break;
	case Page::Broadcast:
		FillBroadcast(host);
		break;
	case Page::PrivateCommands:
		FillCommands(
			host,
			&host.config->privateCommands,
			u"all_private_chats"_q);
		break;
	case Page::GroupCommands:
		FillCommands(
			host,
			&host.config->groupCommands,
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
		EditNamed(host, &host.config->tags, u"标签名"_q, u"用户 ID，用逗号分隔"_q);
		AddPrimary(host.inner, u"保存"_q, [&] { host.save(); });
		break;
	case Page::Speech: {
		AddToggle(host.inner, u"禁止链接"_q, &host.config->blockLinks);
		AddToggle(host.inner, u"禁止转发"_q, &host.config->blockForwards);
		AddToggle(host.inner, u"禁止媒体"_q, &host.config->blockMedia);
		AddNote(
			host.inner,
			u"命中后删除该消息，并把下面的限制提示发到群里。"_q);
		const auto prompt = AddText(
			host.inner,
			u"限制提示"_q,
			host.config->speechPrompt);
		AddMediaPicker(host, &host.config->speechPromptMedia);
		AddPrimary(host.inner, u"保存"_q, [=, &host] {
			host.config->speechPrompt = prompt->getLastText();
			host.save();
		});
	} break;
	case Page::Filters:
		FillFilters(host);
		break;
	case Page::Schedule: {
		auto index = 0;
		for (const auto &item : host.config->schedules) {
			AddNav(
				host.inner,
				item.text
					+ u" · "_q
					+ QString::number(item.everyMinutes)
					+ u" 分钟"_q
					+ (MediaLabel(item.media).isEmpty()
						? QString()
						: (u" ["_q + MediaLabel(item.media) + u"]"_q)),
				[=, &host] {
					if (index < int(host.config->schedules.size())) {
						host.config->schedules.erase(
							host.config->schedules.begin() + index);
						host.refresh();
					}
				});
			++index;
		}
		const auto text = AddText(host.inner, u"消息内容"_q, QString());
		const auto minutes = AddLine(host.inner, u"间隔分钟"_q, u"60"_q);
		AddMediaPicker(host, &host.config->scheduleDraft);
		AddPrimary(host.inner, u"添加"_q, [=, &host] {
			const auto body = text->getLastText().trimmed();
			if (body.isEmpty() && !HasMedia(host.config->scheduleDraft)) {
				return;
			}
			host.config->schedules.push_back({
				.text = body,
				.everyMinutes = std::max(1, minutes->getLastText().toInt()),
				.enabled = true,
				.media = host.config->scheduleDraft,
			});
			host.config->scheduleDraft = {};
			host.save();
			host.refresh();
		});
	} break;
	case Page::Cold: {
		AddToggle(host.inner, u"开启冷场提醒"_q, &host.config->coldEnabled);
		const auto minutes = AddLine(
			host.inner,
			u"安静多少分钟后提醒"_q,
			QString::number(host.config->coldMinutes));
		const auto text = AddText(host.inner, u"提醒内容"_q, host.config->coldText);
		AddMediaPicker(host, &host.config->coldMedia);
		AddPrimary(host.inner, u"保存"_q, [=, &host] {
			host.config->coldMinutes = std::max(1, minutes->getLastText().toInt());
			host.config->coldText = text->getLastText();
			host.save();
		});
	} break;
	case Page::Rules:
		EditNamed(host, &host.config->rules, u"关键词"_q, u"equals 表示完全匹配"_q);
		AddPrimary(host.inner, u"保存"_q, [&] { host.save(); });
		break;
	case Page::Stats:
		FillStats(host);
		break;
	case Page::PointRules: {
		AddToggle(host.inner, u"开启积分"_q, &host.config->pointsEnabled);
		const auto perMessage = AddLine(
			host.inner,
			u"每条发言积分"_q,
			QString::number(host.config->pointsPerMessage));
		const auto checkin = AddLine(
			host.inner,
			u"签到积分"_q,
			QString::number(host.config->pointsCheckin));
		AddPrimary(host.inner, u"保存"_q, [=, &host] {
			host.config->pointsPerMessage = perMessage->getLastText().toInt();
			host.config->pointsCheckin = checkin->getLastText().toInt();
			host.save();
		});
	} break;
	case Page::Levels:
		FillLevels(host);
		break;
	case Page::Play:
		AddNote(
			host.inner,
			u"成员在群里发送 /checkin 或 /签到，每天一次。发言按积分规则加分。"_q);
		AddPrimary(host.inner, u"保存"_q, [&] { host.save(); });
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
			&host.config->templates,
			u"模板名称"_q,
			u"模板内容"_q);
		AddPrimary(host.inner, u"保存"_q, [&] { host.save(); });
		break;
	case Page::Home:
		break;
	}
}

} // namespace

class GroupTitle final : public Ui::RpWidget {
public:
	GroupTitle(QWidget *parent, const QString &title, const QColor &dot)
	: RpWidget(parent)
	, _title(title)
	, _dot(dot) {
		setFixedHeight(st::mileGroupTitleHeight);
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		Painter p(this);
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(Qt::NoPen);
		p.setBrush(_dot);
		const auto dot = st::mileDotSize;
		p.drawEllipse(
			st::mileHeaderPhotoLeft,
			(height() - dot) / 2,
			dot,
			dot);
		p.setPen(st::windowSubTextFg);
		p.setFont(st::semiboldFont);
		const auto left = st::mileHeaderPhotoLeft + dot + st::mileHeaderTextGap;
		p.drawText(
			left,
			0,
			width() - left - st::mileHeaderPhotoLeft,
			height(),
			Qt::AlignVCenter | Qt::AlignLeft,
			_title);
	}

private:
	QString _title;
	QColor _dot;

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
		p.setBrush(isOver() ? st::lightButtonBgOver : st::lightButtonBg);
		p.drawRoundedRect(
			rect(),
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


Panel::~Panel() = default;

Panel::Panel(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: RpWidget(parent)
, _controller(controller)
, _header(this, controller)
, _scroll(this, st::defaultSolidScroll) {
	_header->backClicks(
	) | rpl::on_next([=] {
		openPage(int(Page::Home));
	}, lifetime());
	_inner = _scroll->setOwnedWidget(
		object_ptr<Ui::VerticalLayout>(_scroll.data()));
	rebuild();
}

void Panel::setPeer(PeerData *peer) {
	if (peer == _peer) {
		_header->showPeer(peer);
		return;
	}
	_peer = peer;
	_page = int(Page::Home);
	if (peer) {
		_config = Store::Get(&_controller->session()).config(PeerKey(peer));
		_config.peerKey = PeerKey(peer);
		_config.chatId = BotChatId(peer);
	} else {
		_config = GroupConfig();
	}
	_header->showPeer(peer);
	rebuild();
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
	}
	openPage(int(Page::Punish));
}

PeerData *Panel::peer() const {
	return _peer;
}

void Panel::paintEvent(QPaintEvent *e) {
	Painter p(this);
	p.fillRect(e->rect(), st::windowBg);
}

void Panel::resizeEvent(QResizeEvent *e) {
	const auto bar = (_page == int(Page::Home))
		? st::mileHeaderHeight
		: st::milePageBarHeight;
	_header->setGeometry(0, 0, width(), bar);
	_scroll->setGeometry(0, bar, width(), std::max(0, height() - bar));
	if (_inner) {
		_inner->resizeToWidth(width());
	}
	RpWidget::resizeEvent(e);
}

void Panel::openPage(int page) {
	_page = page;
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
	const auto hostState = _inner->lifetime().make_state<Host>(Host{
		.controller = _controller,
		.peer = _peer,
		.config = &_config,
		.inner = _inner,
		.save = [=] {
			if (_peer) {
				_config.peerKey = PeerKey(_peer);
				_config.chatId = BotChatId(_peer);
			}
			if (!_config.peerKey) {
				return;
			}
			auto &store = Store::Get(&_controller->session());
			store.write(_config.peerKey, _config);
			Runtime::Sync(store.accountId());
			_controller->showToast(u"已保存"_q);
		},
		.refresh = [=] {
			QTimer::singleShot(0, this, [=] { openPage(_page); });
		},
		.menu = &_menu,
	});
	Host &host = *hostState;
	if (page == Page::Home) {
		struct Row {
			QString title;
			Page page;
		};
		struct Section {
			QString title;
			QColor dot;
			std::vector<Row> rows;
		};
		const auto sections = std::vector<Section>{
			{
				u"机器人管理"_q,
				QColor(0x3B, 0x82, 0xF6),
				{
					{ u"绑定机器人"_q, Page::Bind },
					{ u"机器人管理员"_q, Page::BotAdmins },
					{ u"机器人群/频道权限"_q, Page::BotRights },
					{ u"机器人操作记录"_q, Page::Log },
					{ u"机器人 Start 消息"_q, Page::Start },
					{ u"机器人自动回复"_q, Page::AutoReply },
					{ u"机器人客服组"_q, Page::Service },
					{ u"主动消息"_q, Page::Broadcast },
					{ u"私聊命令"_q, Page::PrivateCommands },
				},
			},
			{
				u"群成员管理"_q,
				QColor(0x22, 0xC5, 0x5E),
				{
					{ u"入群验证"_q, Page::Verify },
					{ u"进群欢迎"_q, Page::Welcome },
					{ u"成员管理"_q, Page::Members },
					{ u"群组管理员列表"_q, Page::Admins },
					{ u"成员标签"_q, Page::Tags },
					{ u"处罚中心"_q, Page::Punish },
				},
			},
			{
				u"群消息管理"_q,
				QColor(0xF5, 0x9E, 0x0B),
				{
					{ u"发言限制"_q, Page::Speech },
					{ u"过滤管理"_q, Page::Filters },
					{ u"定时消息"_q, Page::Schedule },
					{ u"冷场提醒"_q, Page::Cold },
					{ u"自动规则"_q, Page::Rules },
					{ u"全部群组命令"_q, Page::GroupCommands },
					{ u"统计报表"_q, Page::Stats },
				},
			},
			{
				u"群积分管理"_q,
				QColor(0xA8, 0x55, 0xF7),
				{
					{ u"积分规则"_q, Page::PointRules },
					{ u"积分等级"_q, Page::Levels },
					{ u"积分玩法"_q, Page::Play },
					{ u"购买积分"_q, Page::Buy },
					{ u"积分台账"_q, Page::Ledger },
				},
			},
			{
				u"群内容管理"_q,
				QColor(0x14, 0xB8, 0xA6),
				{
					{ u"档案模板"_q, Page::Archives },
					{ u"已有内容模板"_q, Page::Templates },
				},
			},
		};
		for (const auto &section : sections) {
			_inner->add(object_ptr<GroupTitle>(
				_inner,
				section.title,
				section.dot));
			auto pairs = std::vector<std::pair<QString, Page>>();
			pairs.reserve(section.rows.size());
			for (const auto &row : section.rows) {
				pairs.push_back({ row.title, row.page });
			}
			AddButtonRows(_inner, pairs, [=](Page next) {
				const auto page = int(next);
				QTimer::singleShot(0, this, [=] { openPage(page); });
			});
		}
	} else {
		FillPage(host, page);
	}
	if (width() > 0) {
		const auto bar = (page == Page::Home)
			? st::mileHeaderHeight
			: st::milePageBarHeight;
		_header->setGeometry(0, 0, width(), bar);
		_scroll->setGeometry(0, bar, width(), std::max(0, height() - bar));
		_inner->resizeToWidth(width());
	}
}

} // namespace Mile
