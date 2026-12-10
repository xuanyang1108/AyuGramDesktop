// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/ui/settings/settings_user_relay.h"

#include "ayu/features/user_relay/relay_controller.h"
#include "base/call_delayed.h"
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
#include "ui/boxes/confirm_box.h"
#include "ui/layers/generic_box.h"
#include "ui/text/text_entity.h"
#include "ui/qt_object_factory.h"
#include "ui/vertical_list.h"
#include "ui/widgets/checkbox.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_session_controller.h"

#include <QDateTime>
#include <QDateTimeEdit>
#include <QPointer>
#include <QTimeZone>

namespace Settings {
namespace {

using namespace Builder;
using namespace UserRelay;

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
	const auto source = fields.sourceTitle.empty()
		? u"来源群"_q
		: QString::fromStdString(fields.sourceTitle);
	const auto target = fields.targetTitle.empty()
		? u"目标群"_q
		: QString::fromStdString(fields.targetTitle);
	auto text = source + u" · "_q + UserLabel(fields) + u" → "_q + target;
	if (fields.targetIsForum && fields.targetTopicId) {
		text += u" / "_q + TopicLabel(fields);
	}
	return text;
}

void FillUserField(not_null<Ui::InputField*> field, const RuleFields &fields) {
	if (!fields.sourceUsername.empty()) {
		field->setText(u"@"_q + QString::fromStdString(fields.sourceUsername));
	} else if (fields.sourceUserId) {
		field->setText(QString::number(fields.sourceUserId));
	}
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

void PickGroup(
		std::shared_ptr<Ui::Show> show,
		not_null<Main::Session*> session,
		Fn<void(not_null<PeerData*>)> chosen,
		const QString &title) {
	const auto weak = std::make_shared<base::weak_qptr<Ui::BoxContent>>();
	auto callback = [=](not_null<Data::Thread*> thread) {
		if (const auto strong = *weak) {
			strong->closeBox();
		}
		chosen(thread->peer());
	};
	auto filter = [](not_null<Data::Thread*> thread) {
		if (thread->asTopic()) {
			return false;
		}
		const auto peer = thread->peer();
		return peer->isChat() || peer->isMegagroup();
	};
	*weak = show->show(Box<PeerListBox>(
		std::make_unique<ChooseRecipientBoxController>(ChooseRecipientArgs{
			.session = session,
			.callback = std::move(callback),
			.filter = std::move(filter),
		}),
		[=](not_null<PeerListBox*> box) {
			box->setTitle(rpl::single(title));
			box->addButton(rpl::single(u"取消"_q), [=] {
				box->closeBox();
			});
		}));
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

void EditRuleBox(
		not_null<Ui::GenericBox*> box,
		not_null<Window::SessionController*> controller,
		RuleFields fields) {
	const auto relay = Controller::TryGet(&controller->session());
	if (!relay) {
		box->closeBox();
		return;
	}
	const auto draft = box->lifetime().make_state<RuleFields>(std::move(fields));
	if (!draft->startTime) {
		draft->startTime = QDateTime::currentSecsSinceEpoch();
	}
	box->setTitle(rpl::single(
		draft->id ? u"编辑转发规则"_q : u"添加转发规则"_q));

	const auto sourceText = box->lifetime().make_state<rpl::variable<QString>>(
		PeerLabel(draft->sourceTitle));
	const auto userText = box->lifetime().make_state<rpl::variable<QString>>(
		UserLabel(*draft));
	const auto targetText = box->lifetime().make_state<rpl::variable<QString>>(
		PeerLabel(draft->targetTitle));
	const auto topicText = box->lifetime().make_state<rpl::variable<QString>>(
		TopicLabel(*draft));
	const auto startText = box->lifetime().make_state<rpl::variable<QString>>(
		FormatStart(draft->startTime));

	const auto show = box->uiShow();
	const auto session = &controller->session();

	box->addRow(
		object_ptr<Ui::FlatLabel>(
			box,
			rpl::single(u"来源群"_q),
			st::boxDividerLabel),
		st::boxRowPadding);
	AddButtonWithIcon(
		box->verticalLayout(),
		sourceText->value(),
		st::settingsButton,
		{ &st::menuIconGroups }
	)->setClickedCallback([=] {
		PickGroup(show, session, [=](not_null<PeerData*> peer) {
			draft->sourcePeerId = peer->id.value;
			draft->sourceTitle = peer->name().toStdString();
			*sourceText = QString::fromStdString(draft->sourceTitle);
		}, u"选择来源群"_q);
	});

	box->addRow(
		object_ptr<Ui::FlatLabel>(
			box,
			rpl::single(u"指定用户"_q),
			st::boxDividerLabel),
		st::boxRowPadding);
	const auto userField = box->addRow(
		object_ptr<Ui::InputField>(
			box,
			st::windowFilterNameInput,
			Ui::InputField::Mode::SingleLine,
			rpl::single(u"用户名或数字 ID"_q)),
		st::boxRowPadding);
	FillUserField(userField, *draft);
	AddButtonWithIcon(
		box->verticalLayout(),
		userText->value(),
		st::settingsButton,
		{ &st::menuIconProfile }
	)->setClickedCallback([=] {
		const auto peer = session->data().peerLoaded(
			PeerId(PeerIdHelper{ draft->sourcePeerId }));
		if (!peer) {
			controller->showToast(u"请先选择来源群"_q);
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
				FillUserField(userField, *draft);
				*userText = UserLabel(*draft);
				if (const auto opened = holder->data()) {
					opened->closeBox();
				}
			},
			[] {});
		if (!picker) {
			controller->showToast(u"这个群的成员列表读不出来，请直接填用户名或 ID"_q);
			return;
		}
		*holder = picker.data();
		show->show(std::move(picker));
	});

	box->addRow(
		object_ptr<Ui::FlatLabel>(
			box,
			rpl::single(u"目标群"_q),
			st::boxDividerLabel),
		st::boxRowPadding);
	AddButtonWithIcon(
		box->verticalLayout(),
		targetText->value(),
		st::settingsButton,
		{ &st::menuIconGroups }
	)->setClickedCallback([=] {
		PickGroup(show, session, [=](not_null<PeerData*> peer) {
			draft->targetPeerId = peer->id.value;
			draft->targetTitle = peer->name().toStdString();
			draft->targetIsForum = peer->isForum();
			draft->targetTopicId = 0;
			draft->targetTopicTitle.clear();
			*targetText = QString::fromStdString(draft->targetTitle);
			*topicText = TopicLabel(*draft);
		}, u"选择目标群"_q);
	});

	const auto topicButton = AddButtonWithIcon(
		box->verticalLayout(),
		topicText->value(),
		st::settingsButton,
		{ &st::menuIconTopics }
	);
	topicButton->setClickedCallback([=] {
		const auto peer = session->data().peerLoaded(
			PeerId(PeerIdHelper{ draft->targetPeerId }));
		if (!peer || !peer->isForum()) {
			controller->showToast(u"目标群没有话题"_q);
			return;
		}
		PickTopic(show, peer, [=](not_null<Data::ForumTopic*> topic) {
			draft->targetTopicId = int(topic->rootId().bare);
			draft->targetTopicTitle = topic->isGeneral()
				? std::string("常规")
				: topic->title().toStdString();
			*topicText = TopicLabel(*draft);
		});
	});

	AddButtonWithIcon(
		box->verticalLayout(),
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
				*startText = FormatStart(draft->startTime);
				timeBox->closeBox();
			});
			timeBox->addButton(rpl::single(u"取消"_q), [=] {
				timeBox->closeBox();
			});
		}));
	});

	const auto keepForward = box->addRow(
		object_ptr<Ui::Checkbox>(
			box,
			u"显示「转发自」"_q,
			draft->sendMode == SendMode::KeepForwardedFrom,
			st::defaultBoxCheckbox),
		st::settingsCheckboxPadding);
	box->addRow(
		object_ptr<Ui::FlatLabel>(
			box,
			rpl::single(u"关闭后，以当前账号自己的消息发到目标群，不显示来源。来源群如果禁止转发，仍然会跳过，不会改成复制。"_q),
			st::boxDividerLabel),
		st::boxRowPadding);
	const auto enabled = box->addRow(
		object_ptr<Ui::Checkbox>(
			box,
			u"开启这条规则"_q,
			draft->enabled,
			st::defaultBoxCheckbox),
		st::settingsCheckboxPadding);
	box->addRow(
		object_ptr<Ui::FlatLabel>(
			box,
			rpl::single(u"开始时间含这一刻。改早了会补上更早的发言，已经转发过的不会再发。改晚了，已经发出的消息会留着，还没发出且早于新时间的则不再发。"_q),
			st::boxDividerLabel),
		st::boxRowPadding);
	if (draft->id) {
		box->addRow(
			object_ptr<Ui::FlatLabel>(
				box,
				relay->watchProgress(draft->id),
				st::boxDividerLabel),
			st::boxRowPadding);
	}

	const auto save = [=] {
		ApplyUserText(*draft, userField->getLastText());
		draft->sendMode = keepForward->checked()
			? SendMode::KeepForwardedFrom
			: SendMode::HideForwardedFrom;
		draft->enabled = enabled->checked();
		const auto username = NormalizeUsername(draft->sourceUsername);
		const auto needsResolve = !username.empty()
			&& !draft->sourceUserId;
		const auto commit = [=] {
			const auto error = relay->saveRule(*draft);
			if (!error.isEmpty()) {
				controller->showToast(error);
				return;
			}
			box->closeBox();
		};
		if (!needsResolve) {
			commit();
			return;
		}
		session->api().request(MTPcontacts_ResolveUsername(
			MTP_flags(0),
			MTP_string(QString::fromStdString(username)),
			MTP_string()
		)).done(crl::guard(box.get(), [=](const MTPcontacts_ResolvedPeer &result) {
			const auto &data = result.data();
			session->data().processUsers(data.vusers());
			session->data().processChats(data.vchats());
			const auto peer = session->data().peerLoaded(
				peerFromMTP(data.vpeer()));
			const auto user = peer ? peer->asUser() : nullptr;
			if (!user) {
				controller->showToast(u"这个用户名不是用户"_q);
				return;
			}
			draft->sourceUserId = peerToUser(user->id).bare;
			draft->sourceUserTitle = user->name().toStdString();
			commit();
		})).fail(crl::guard(box.get(), [=] {
			controller->showToast(u"没能解析这个用户名，将先按用户名匹配"_q);
			commit();
		})).send();
	};
	box->addButton(rpl::single(u"保存"_q), save);
	box->addButton(rpl::single(u"取消"_q), [=] {
		box->closeBox();
	});
	if (draft->id) {
		box->addLeftButton(rpl::single(u"删除"_q), [=] {
			controller->show(Ui::MakeConfirmBox({
				.text = rpl::single(TextWithEntities{
					u"删除这条转发规则？已经发出的消息不会撤回。"_q,
				}),
				.confirmed = [=](Fn<void()> close) {
					relay->deleteRule(draft->id);
					close();
					box->closeBox();
				},
				.confirmText = rpl::single(u"删除"_q),
			}));
		});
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
		rpl::single(u"用当前登录的账号，把来源群里某一个用户的发言转发到目标群。只转这个用户的文字、图片、视频、文件、语音、贴纸和相册。其他群成员的发言不转。规则按账号分开保存，默认关闭。"_q),
		st::boxDividerLabel));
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
		rpl::single(u"来源群和目标群不能是同一个。目标群如果开了话题，必须选一个话题，包括「常规」。禁止转发的群和阅后即焚内容会跳过并记在进度里。"_q),
		st::boxDividerLabel));
	AddSkip(_content);

	Ui::ResizeFitChild(this, _content);
}

} // namespace Settings
