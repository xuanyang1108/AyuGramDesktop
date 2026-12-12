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
#include "ui/effects/animations.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/checkbox.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "ui/widgets/scroll_area.h"
#include "ui/wrap/slide_wrap.h"
#include "ui/wrap/vertical_layout.h"
#include "mainwindow.h"
#include "window/window_session_controller.h"

#include <QPainter>

#include <QDateTime>
#include <QDateTimeEdit>
#include <QPointer>
#include <QTimeZone>

#include <algorithm>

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
	auto source = fields.sourceTitle.empty()
		? u"来源群"_q
		: QString::fromStdString(fields.sourceTitle);
	if (fields.sources.size() > 1) {
		source = QString::number(fields.sources.size()) + u" 个来源群"_q;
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

class RowList final : public Ui::VerticalLayout {
public:
	using VerticalLayout::VerticalLayout;

	void clearRows() {
		while (count()) {
			delete widgetAt(0);
		}
	}

};

void ResolveGroupLink(
		not_null<Window::SessionController*> controller,
		not_null<Main::Session*> session,
		not_null<QWidget*> guard,
		const QString &text,
		Fn<void(not_null<PeerData*>)> done) {
	const auto parsed = ParseGroupLink(text.trimmed().toStdString());
	if (!parsed.ok) {
		controller->showToast(u"群链接无法识别"_q);
		return;
	}
	const auto accept = [=](not_null<PeerData*> peer) {
		if (!peer->isChat() && !peer->isMegagroup()) {
			controller->showToast(u"请添加群，不是频道或用户"_q);
			return;
		}
		done(peer);
	};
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
				controller->showToast(u"没能打开这个群链接"_q);
				return;
			}
			accept(peer);
		})).fail(crl::guard(guard, [=] {
			controller->showToast(u"没能打开这个群链接"_q);
		})).send();
		return;
	}
	const auto peerId = peerFromChannel(ChannelId{ parsed.privateId });
	if (const auto peer = session->data().peerLoaded(peerId)) {
		accept(peer);
		return;
	}
	controller->showToast(u"请先在对话列表里打开过这个群"_q);
}

void FillEditor(
		not_null<Ui::VerticalLayout*> layout,
		not_null<Window::SessionController*> controller,
		RuleFields fields,
		Fn<void()> prepareSave,
		Fn<void()> saveFailed,
		Fn<void()> afterSave) {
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
	const auto userText = layout->lifetime().make_state<rpl::variable<QString>>(
		UserLabel(*draft));
	const auto startText = layout->lifetime().make_state<rpl::variable<QString>>(
		FormatStart(draft->startTime));
	const auto show = controller->uiShow();
	const auto session = &controller->session();

	layout->add(
		object_ptr<Ui::FlatLabel>(
			layout,
			rpl::single(u"来源群"_q),
			st::boxDividerLabel),
		st::boxRowPadding);
	const auto sourceField = layout->add(
		object_ptr<Ui::InputField>(
			layout,
			st::windowFilterNameInput,
			Ui::InputField::Mode::SingleLine,
			rpl::single(u"输入群链接"_q)),
		st::boxRowPadding);
	const auto sourcesHost = layout->add(object_ptr<RowList>(layout));
	const auto rebuildSources = layout->lifetime().make_state<Fn<void()>>();
	*rebuildSources = [=] {
		sourcesHost->clearRows();
		for (auto index = 0; index < int(draft->sources.size()); ++index) {
			const auto title = draft->sources[index].title.empty()
				? u"来源群"_q
				: QString::fromStdString(draft->sources[index].title);
			AddButtonWithIcon(
				sourcesHost,
				rpl::single(title),
				st::settingsButton,
				{ &st::menuIconGroups }
			)->setClickedCallback([=] {
				if (index < int(draft->sources.size())) {
					draft->sources.erase(draft->sources.begin() + index);
				}
				crl::on_main(layout, [=] { (*rebuildSources)(); });
			});
		}
	};
	const auto addSource = [=] {
		ResolveGroupLink(controller, session, layout, sourceField->getLastText(), [=](
				not_null<PeerData*> peer) {
			for (const auto &source : draft->sources) {
				if (source.peerId == peer->id.value) {
					controller->showToast(u"这个来源群已经加过了"_q);
					return;
				}
			}
			auto added = SourceFields();
			added.peerId = peer->id.value;
			added.title = peer->name().toStdString();
			added.username = NormalizeUsername(peer->username().toStdString());
			if (peer->isChannel()) {
				added.linkId = peerToChannel(peer->id).bare;
			}
			draft->sources.push_back(std::move(added));
			sourceField->setText(QString());
			(*rebuildSources)();
		});
	};
	AddButtonWithIcon(
		layout,
		rpl::single(u"添加"_q),
		st::settingsButton,
		{ &st::menuIconAdd }
	)->setClickedCallback(addSource);
	(*rebuildSources)();

	layout->add(
		object_ptr<Ui::FlatLabel>(
			layout,
			rpl::single(u"指定用户"_q),
			st::boxDividerLabel),
		st::boxRowPadding);
	const auto userField = layout->add(
		object_ptr<Ui::InputField>(
			layout,
			st::windowFilterNameInput,
			Ui::InputField::Mode::SingleLine,
			rpl::single(u"用户名或数字 ID"_q)),
		st::boxRowPadding);
	FillUserField(userField, *draft);
	AddButtonWithIcon(
		layout,
		userText->value(),
		st::settingsButton,
		{ &st::menuIconProfile }
	)->setClickedCallback([=] {
		const auto sourceId = draft->sources.empty()
			? draft->sourcePeerId
			: draft->sources.front().peerId;
		const auto peer = session->data().peerLoaded(
			PeerId(PeerIdHelper{ sourceId }));
		if (!peer) {
			controller->showToast(u"请先添加来源群"_q);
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

	layout->add(
		object_ptr<Ui::FlatLabel>(
			layout,
			rpl::single(u"目标群"_q),
			st::boxDividerLabel),
		st::boxRowPadding);
	const auto targetField = layout->add(
		object_ptr<Ui::InputField>(
			layout,
			st::windowFilterNameInput,
			Ui::InputField::Mode::SingleLine,
			rpl::single(u"输入群链接"_q)),
		st::boxRowPadding);
	const auto targetsHost = layout->add(object_ptr<RowList>(layout));
	const auto rebuildTargets = layout->lifetime().make_state<Fn<void()>>();
	*rebuildTargets = [=] {
		targetsHost->clearRows();
		for (auto index = 0; index < int(draft->targets.size()); ++index) {
			const auto &target = draft->targets[index];
			auto name = target.title.empty()
				? u"目标群"_q
				: QString::fromStdString(target.title);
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
			}
			AddButtonWithIcon(
				targetsHost,
				rpl::single(name),
				st::settingsButton,
				{ &st::menuIconGroups }
			)->setClickedCallback([=] {
				const auto current = draft->targets[index];
				if (!current.isForum) {
					return;
				}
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
			});
			AddButtonWithIcon(
				targetsHost,
				rpl::single(u"移除这个目标群"_q),
				st::settingsButton,
				{ &st::menuIconCancel }
			)->setClickedCallback([=] {
				if (index < int(draft->targets.size())) {
					draft->targets.erase(draft->targets.begin() + index);
				}
				crl::on_main(layout, [=] { (*rebuildTargets)(); });
			});
		}
	};
	AddButtonWithIcon(
		layout,
		rpl::single(u"添加"_q),
		st::settingsButton,
		{ &st::menuIconAdd }
	)->setClickedCallback([=] {
		ResolveGroupLink(controller, session, layout, targetField->getLastText(), [=](
				not_null<PeerData*> peer) {
			for (const auto &source : draft->sources) {
				if (source.peerId == peer->id.value) {
					controller->showToast(u"来源群不能作为目标群"_q);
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
	const auto save = layout->add(
		object_ptr<Ui::RoundButton>(
			layout,
			rpl::single(u"保存"_q),
			st::defaultActiveButton),
		st::boxRowPadding);
	save->setFullRadius(true);
	layout->widthValue() | rpl::on_next([=](int width) {
		save->resizeToWidth(std::max(
			width - st::boxRowPadding.left() - st::boxRowPadding.right(),
			1));
	}, save->lifetime());
	save->setClickedCallback([=] {
		ApplyUserText(*draft, userField->getLastText());
		draft->startMessageLink = linkField->getLastText().trimmed().toStdString();
		for (auto &source : draft->sources) {
			const auto peer = session->data().peerLoaded(
				PeerId(PeerIdHelper{ source.peerId }));
			if (!peer) {
				continue;
			}
			source.title = peer->name().toStdString();
			source.username = NormalizeUsername(peer->username().toStdString());
			if (peer->isChannel()) {
				source.linkId = peerToChannel(peer->id).bare;
			}
		}
		auto secondsOk = false;
		const auto seconds = secondsField->getLastText().trimmed().toInt(&secondsOk);
		draft->customIntervalSeconds = secondsOk ? seconds : 0;
		draft->sendMode = keepForward->checked()
			? SendMode::KeepForwardedFrom
			: SendMode::HideForwardedFrom;
		draft->enabled = enabled->checked();
		const auto username = NormalizeUsername(draft->sourceUsername);
		const auto needsResolve = !username.empty() && !draft->sourceUserId;
		const auto commit = [=] {
			if (prepareSave) {
				prepareSave();
			}
			const auto error = relay->saveRule(*draft);
			if (!error.isEmpty()) {
				if (saveFailed) {
					saveFailed();
				}
				controller->showToast(error);
				return;
			}
			controller->showToast(u"已保存"_q);
			if (afterSave) {
				afterSave();
			}
		};
		if (!needsResolve) {
			commit();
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
				controller->showToast(u"这个用户名不是用户"_q);
				return;
			}
			draft->sourceUserId = peerToUser(user->id).bare;
			draft->sourceUserTitle = user->name().toStdString();
			commit();
		})).fail(crl::guard(layout, [=] {
			controller->showToast(u"没能解析这个用户名，将先按用户名匹配"_q);
			commit();
		})).send();
	});
	if (draft->id) {
		AddButtonWithIcon(
			layout,
			rpl::single(u"删除这条规则"_q),
			st::settingsButton,
			{ &st::menuIconDelete }
		)->setClickedCallback([=] {
			controller->show(Ui::MakeConfirmBox({
				.text = rpl::single(TextWithEntities{
					u"删除这条转发规则？已经发出的消息不会撤回。"_q,
				}),
				.confirmed = [=](Fn<void()> close) {
					relay->deleteRule(draft->id);
					close();
					controller->showToast(u"已删除"_q);
					if (afterSave) {
						afterSave();
					}
				},
				.confirmText = rpl::single(u"删除"_q),
			}));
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
	FillEditor(
		box->verticalLayout(),
		controller,
		std::move(fields),
		nullptr,
		nullptr,
		[=] { box->closeBox(); });
}

class RelaySidePanel final : public Ui::RpWidget {
public:
	RelaySidePanel(
		QWidget *parent,
		not_null<Window::SessionController*> controller);

protected:
	void paintEvent(QPaintEvent *e) override;
	void resizeEvent(QResizeEvent *e) override;

private:
	void rebuild();

	const not_null<Window::SessionController*> _controller;
	Ui::ScrollArea *_scroll = nullptr;
	Ui::VerticalLayout *_inner = nullptr;
	std::uint64_t _ruleId = 0;
	bool _creating = false;
	bool _pause = false;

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
	QPainter(this).fillRect(e->rect(), st::boxBg);
}

void RelaySidePanel::resizeEvent(QResizeEvent *e) {
	_scroll->setGeometry(rect());
	if (_inner) {
		_inner->resizeToWidth(std::max(width(), 1));
	}
	RpWidget::resizeEvent(e);
}

void RelaySidePanel::rebuild() {
	auto owned = object_ptr<Ui::VerticalLayout>(_scroll);
	const auto layout = owned.data();
	AddSkip(layout);
	AddSubsectionTitle(layout, rpl::single(u"发言转发"_q));
	AddButtonWithIcon(
		layout,
		rpl::single(u"关闭这一栏"_q),
		st::settingsButton,
		{ &st::menuIconCancel }
	)->setClickedCallback([=] {
		_controller->widget()->showRightColumn(nullptr);
	});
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
		[=] {
			_pause = false;
			_creating = false;
			if (const auto current = Controller::TryGet(&_controller->session())) {
				for (const auto &rule : current->rules()) {
					_ruleId = std::max(_ruleId, rule.id);
				}
			}
			crl::on_main(this, [=] { rebuild(); });
		});
	if (relay && !relay->rules().empty()) {
		AddButtonWithIcon(
			layout,
			rpl::single(u"添加另一条规则"_q),
			st::settingsButton,
			{ &st::menuIconAdd }
		)->setClickedCallback([=] {
			_creating = true;
			_ruleId = 0;
			crl::on_main(this, [=] { rebuild(); });
		});
	}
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
		rpl::single(u"用当前登录的账号，把来源群里某一个用户的发言转发到目标群。可以选多个目标群。只转这个用户的文字、图片、视频、文件、语音、贴纸和相册。其他群成员的发言不转。规则按账号分开保存，默认关闭。"_q),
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
		rpl::single(u"来源群不能出现在目标群里。目标群如果开了话题，必须选一个话题，包括「常规」。开始处可以按北京时间，或按一条消息链接。时间间隔可以跟原来的发言间隔，或自己填秒数。禁止转发的群和阅后即焚内容会跳过并记在进度里。"_q),
		st::boxDividerLabel));
	AddSkip(_content);

	Ui::ResizeFitChild(this, _content);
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
