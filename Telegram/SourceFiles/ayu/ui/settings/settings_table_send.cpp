// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/ui/settings/settings_table_send.h"

#include "apiwrap.h"
#include "ayu/features/user_relay/relay_logic.h"
#include "ayu/features/user_relay/table_send.h"
#include "core/application.h"
#include "core/core_settings.h"
#include "core/file_utilities.h"
#include "data/data_chat_participant_status.h"
#include "data/data_peer.h"
#include "data/data_peer_id.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "dialogs/dialogs_indexed_list.h"
#include "dialogs/dialogs_main_list.h"
#include "dialogs/dialogs_row.h"
#include "history/history.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "styles/style_boxes.h"
#include "styles/style_layers.h"
#include "styles/style_settings.h"
#include "styles/style_user_relay.h"
#include "styles/style_widgets.h"
#include "ui/layers/generic_box.h"
#include "ui/painter.h"
#include "ui/qt_object_factory.h"
#include "ui/vertical_list.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/checkbox.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_controller.h"

#include <QtCore/QObject>
#include <QtWidgets/QComboBox>

namespace Settings {
namespace {

[[nodiscard]] QString ReadRemark(UserId userId) {
	const auto key = QByteArray("ayu_account_remark_")
		+ QByteArray::number(qulonglong(userId.bare));
	return QString::fromUtf8(
		Core::App().settings().readPref<QByteArray>(
			std::string_view(key.constData(), key.size())));
}

[[nodiscard]] bool PeerFitsPicker(
		not_null<PeerData*> peer,
		bool allowBroadcast,
		bool requireForwarding,
		bool requireCanPost) {
	const auto group = peer->isChat() || peer->isMegagroup();
	if (!(group || (allowBroadcast && peer->isBroadcast()))) {
		return false;
	}
	if (requireForwarding && !peer->allowsForwarding()) {
		return false;
	}
	if (requireCanPost && peer->amRestricted(ChatRestriction::SendOther)) {
		return false;
	}
	return true;
}

class Card final : public Ui::RpWidget {
public:
	explicit Card(QWidget *parent)
	: RpWidget(parent)
	, _inner(Ui::CreateChild<Ui::VerticalLayout>(this)) {
		_inner->heightValue() | rpl::on_next([=](int height) {
			const auto wanted = height + 24;
			if (width() > 0 && this->height() != wanted) {
				resize(width(), wanted);
			}
		}, _inner->lifetime());
	}

	[[nodiscard]] not_null<Ui::VerticalLayout*> inner() const {
		return _inner;
	}

	void setRunningMark(bool running) {
		_running = running;
		update();
	}

protected:
	int resizeGetHeight(int newWidth) override {
		_inner->resizeToWidth(std::max(newWidth - 24, 1));
		_inner->moveToLeft(12, 12, newWidth);
		return _inner->height() + 24;
	}

	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(QPen(QColor(229, 231, 235), 1));
		p.setBrush(QColor(255, 255, 255));
		p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 12, 12);
		if (_running) {
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(22, 163, 74));
			p.drawRoundedRect(QRect(1, 10, 3, height() - 20), 1, 1);
		}
	}

private:
	Ui::VerticalLayout *_inner = nullptr;
	bool _running = false;
};

class PrimaryButton final : public Ui::AbstractButton {
public:
	PrimaryButton(QWidget *parent, const QString &text)
	: AbstractButton(parent)
	, _text(text) {
		resize(1, 40);
	}

protected:
	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(37, 99, 235));
		p.drawRoundedRect(rect(), 10, 10);
		p.setPen(QColor(255, 255, 255));
		p.setFont(st::semiboldFont);
		p.drawText(rect(), Qt::AlignCenter, _text);
	}

private:
	QString _text;
};

class ColorButton final : public Ui::AbstractButton {
public:
	ColorButton(QWidget *parent, const QString &text, QColor fill)
	: AbstractButton(parent)
	, _text(text)
	, _fill(fill) {
		resize(st::semiboldFont->width(text) + 18, 28);
	}

protected:
	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(Qt::NoPen);
		p.setBrush(_fill);
		p.drawRoundedRect(rect(), 8, 8);
		p.setPen(QColor(255, 255, 255));
		p.setFont(st::semiboldFont);
		p.drawText(rect(), Qt::AlignCenter, _text);
	}

private:
	QString _text;
	QColor _fill;
};

void DownloadTemplate(not_null<Window::Controller*> window) {
	FileDialog::GetWritePath(
		window->widget().get(),
		QString::fromUtf8("下载 4 列模板"),
		QString::fromUtf8("CSV (*.csv)"),
		QString::fromUtf8("聊天表格模板.csv"),
		[=](QString &&path) {
			if (!TableSend::WriteTemplate(path)) {
				return;
			}
		});
}

[[nodiscard]] QString StatusText(const TableSend::ScriptTask &task) {
	const auto done = task.sentCount + task.skippedCount;
	const auto total = int(task.rows.size());
	const auto progress = QString::number(done) + QString::fromUtf8("/") + QString::number(total);
	switch (task.status) {
	case TableSend::TaskStatus::Running:
		return QString::fromUtf8("● 发送中 ") + progress;
	case TableSend::TaskStatus::Paused:
		return QString::fromUtf8("● 已暂停 ") + progress;
	case TableSend::TaskStatus::WaitingSlot:
		return QString::fromUtf8("● 等待时段 ") + progress;
	case TableSend::TaskStatus::Finished:
		return QString::fromUtf8("✓ 已完成 ") + progress;
	case TableSend::TaskStatus::Stopped:
		return QString::fromUtf8("● 已停止 ") + progress;
	case TableSend::TaskStatus::Idle:
		break;
	}
	return QString::fromUtf8("● 待开始 0/") + QString::number(total);
}

} // namespace

void ShowJoinedGroupPicker(
		not_null<Window::Controller*> window,
		Main::Session *session,
		const QString &title,
		bool allowBroadcast,
		bool requireForwarding,
		bool requireCanPost,
		bool closeAfterPick,
		Fn<void(not_null<PeerData*>)> chosen) {
	window->uiShow()->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(title));
		const auto link = box->addRow(object_ptr<Ui::InputField>(
			box,
			st::ayuRelayField,
			Ui::InputField::Mode::SingleLine,
			rpl::single(QString::fromUtf8("@用户名或 t.me 链接"))));
		const auto finish = [=](not_null<PeerData*> peer) {
			chosen(peer);
			if (closeAfterPick) {
				box->closeBox();
			}
		};
		box->addButton(rpl::single(QString::fromUtf8("解析链接")), [=] {
			const auto parsed = UserRelay::ParseGroupLink(
				link->getLastText().trimmed().toStdString());
			if (!parsed.ok || parsed.username.empty()) {
				box->uiShow()->showToast(QString::fromUtf8("请输入 @用户名或 t.me 链接"));
				return;
			}
			const auto username = QString::fromStdString(parsed.username);
			const auto trySession = [=](Main::Session *target) {
				if (!target) {
					return;
				}
				target->api().request(MTPcontacts_ResolveUsername(
					MTP_flags(0),
					MTP_string(username),
					MTP_string()
				)).done([=](const MTPcontacts_ResolvedPeer &result) {
					const auto &data = result.data();
					target->data().processUsers(data.vusers());
					target->data().processChats(data.vchats());
					const auto peer = target->data().peerLoaded(peerFromMTP(data.vpeer()));
					if (!peer || !PeerFitsPicker(peer, allowBroadcast, requireForwarding, requireCanPost)) {
						box->uiShow()->showToast(QString::fromUtf8("这个链接不是可添加的群或频道"));
						return;
					}
					finish(peer);
				}).fail([=](const MTP::Error &) {
					box->uiShow()->showToast(QString::fromUtf8("没能解析这个链接"));
				}).send();
			};
			if (session) {
				trySession(session);
				return;
			}
			for (const auto &account : Core::App().domain().orderedAccounts()) {
				if (account->sessionExists()) {
					trySession(&account->session());
					return;
				}
			}
		});
		auto seen = std::vector<std::uint64_t>();
		const auto addSession = [&](Main::Session *target) {
			if (!target) {
				return;
			}
			for (const auto &row : target->data().chatsList()->indexed()->all()) {
				const auto history = row->history();
				if (!history) {
					continue;
				}
				const auto peer = history->peer;
				if (!PeerFitsPicker(peer, allowBroadcast, requireForwarding, requireCanPost)) {
					continue;
				}
				if (std::find(seen.begin(), seen.end(), peer->id.value) != seen.end()) {
					continue;
				}
				seen.push_back(peer->id.value);
				const auto label = peer->name()
					+ (peer->username().isEmpty()
						? QString()
						: (QString::fromUtf8(" @") + peer->username()));
				box->addRow(object_ptr<Ui::SettingsButton>(
					box,
					rpl::single(label),
					st::defaultSettingsButton)
				)->setClickedCallback([=] {
					finish(peer);
				});
			}
		};
		if (session) {
			addSession(session);
		} else {
			for (const auto &account : Core::App().domain().orderedAccounts()) {
				if (account->sessionExists()) {
					addSession(&account->session());
				}
			}
		}
		box->addButton(rpl::single(QString::fromUtf8("完成")), [=] {
			box->closeBox();
		});
	}));
}

void FillTableSendList(
		not_null<Ui::VerticalLayout*> layout,
		not_null<Window::Controller*> window,
		Fn<void(QString)> openEdit,
		Fn<void(QString)> openLive,
		Fn<void()> refresh) {
	auto &engine = TableSend::Engine::Instance();
	engine.ensureStarted();
	const auto summary = layout->add(
		object_ptr<Ui::RpWidget>(layout));
	summary->resize(1, 28);
	const auto info = Ui::CreateChild<Ui::FlatLabel>(
		summary,
		QString::fromUtf8("共 ")
			+ QString::number(engine.tasks().size())
			+ QString::fromUtf8(" 个表格任务 · ")
			+ QString::number(engine.runningCount())
			+ QString::fromUtf8(" 个运行中"),
		st::defaultFlatLabel);
	const auto download = Ui::CreateChild<Ui::LinkButton>(
		summary,
		QString::fromUtf8("下载 4 列模板"));
	summary->widthValue() | rpl::on_next([=](int width) {
		info->moveToLeft(12, 4, width);
		download->moveToRight(12, 4, width);
	}, summary->lifetime());
	download->setClickedCallback([=] { DownloadTemplate(window); });

	for (const auto &task : engine.tasks()) {
		const auto card = layout->add(
			object_ptr<Card>(layout),
			style::margins(10, 0, 10, 10));
		card->setRunningMark(
			task.status == TableSend::TaskStatus::Running
			|| task.status == TableSend::TaskStatus::WaitingSlot);
		const auto inner = card->inner();
		inner->add(
			object_ptr<Ui::FlatLabel>(
				inner,
				task.name + QString::fromUtf8("    ") + StatusText(task),
				st::defaultFlatLabel),
			style::margins(0, 0, 0, 4));
		auto groups = QString::fromUtf8("目标群：");
		if (task.targets.empty()) {
			groups += QString::fromUtf8("还没选");
		} else {
			for (auto i = 0; i < int(task.targets.size()); ++i) {
				if (i) {
					groups += QString::fromUtf8("、");
				}
				groups += task.targets[i].title;
			}
		}
		inner->add(
			object_ptr<Ui::FlatLabel>(inner, groups, st::defaultFlatLabel),
			style::margins(0, 0, 0, 2));
		auto people = QString::fromUtf8("参与小号：");
		const auto missing = TableSend::MissingRoles(task);
		if (missing > 0) {
			people += QString::fromUtf8("未分配完（还差 ")
				+ QString::number(missing)
				+ QString::fromUtf8(" 个角色）");
		} else {
			auto first = true;
			for (const auto &account : Core::App().domain().orderedAccounts()) {
				if (!account->sessionExists()) {
					continue;
				}
				const auto id = account->session().userId().bare;
				const auto mapped = task.accountRole.find(id);
				if (mapped == task.accountRole.end() || mapped->second.isEmpty()) {
					continue;
				}
				if (!first) {
					people += QString::fromUtf8("、");
				}
				first = false;
				people += account->session().user()->name()
					+ QString::fromUtf8("(")
					+ mapped->second
					+ QString::fromUtf8(")");
			}
			if (task.status == TableSend::TaskStatus::Running) {
				people += QString::fromUtf8(" · 下句 ")
					+ QString::number(task.countdown)
					+ QString::fromUtf8(" 秒后");
			}
		}
		inner->add(
			object_ptr<Ui::FlatLabel>(inner, people, st::defaultFlatLabel),
			style::margins(0, 0, 0, 6));
		const auto actions = inner->add(object_ptr<Ui::RpWidget>(inner));
		actions->resize(1, 32);
		const auto id = task.id;
		const auto running = task.status == TableSend::TaskStatus::Running
			|| task.status == TableSend::TaskStatus::WaitingSlot;
		auto buttons = std::vector<ColorButton*>();
		if (running) {
			buttons.push_back(Ui::CreateChild<ColorButton>(
				actions, QString::fromUtf8("暂停"), QColor(234, 179, 8)));
			buttons.back()->setClickedCallback([=] {
				TableSend::Engine::Instance().pause(id);
				refresh();
			});
		} else {
			buttons.push_back(Ui::CreateChild<ColorButton>(
				actions, QString::fromUtf8("开始"), QColor(22, 163, 74)));
			buttons.back()->setClickedCallback([=] {
				TableSend::Engine::Instance().start(id);
				if (TableSend::Engine::Instance().validate(id).isEmpty()) {
					openLive(id);
				} else {
					refresh();
				}
			});
		}
		if (!task.queue.empty()) {
			buttons.push_back(Ui::CreateChild<ColorButton>(
				actions, QString::fromUtf8("看进度"), QColor(37, 99, 235)));
			buttons.back()->setClickedCallback([=] { openLive(id); });
		}
		buttons.push_back(Ui::CreateChild<ColorButton>(
			actions, QString::fromUtf8("编辑"), QColor(22, 163, 74)));
		buttons.back()->setClickedCallback([=] { openEdit(id); });
		buttons.push_back(Ui::CreateChild<ColorButton>(
			actions, QString::fromUtf8("删除"), QColor(220, 38, 38)));
		buttons.back()->setClickedCallback([=] {
			TableSend::Engine::Instance().removeTask(id);
			refresh();
		});
		actions->widthValue() | rpl::on_next([=](int width) {
			auto right = width;
			for (auto i = int(buttons.size()) - 1; i >= 0; --i) {
				right -= buttons[i]->width();
				buttons[i]->moveToLeft(right, 2, width);
				right -= 6;
			}
		}, actions->lifetime());
	}
	Ui::AddSkip(layout, 8);
}

void FillTableSendEdit(
		not_null<Ui::VerticalLayout*> layout,
		not_null<Window::Controller*> window,
		const QString &taskId,
		Fn<void(QString)> openLive,
		Fn<void()> refresh) {
	auto &engine = TableSend::Engine::Instance();
	auto *task = engine.task(taskId);
	if (!task) {
		return;
	}
	const auto name = layout->add(
		object_ptr<Ui::InputField>(
			layout,
			st::ayuRelayField,
			Ui::InputField::Mode::SingleLine,
			rpl::single(QString::fromUtf8("任务名"))),
		style::margins(12, 10, 12, 8));
	name->setText(task->name);

	const auto groupsCard = layout->add(
		object_ptr<Card>(layout),
		style::margins(10, 0, 10, 10));
	const auto groupsInner = groupsCard->inner();
	groupsInner->add(
		object_ptr<Ui::FlatLabel>(
			groupsInner,
			QString::fromUtf8("① 发到哪些群    可多选 · 已选 ")
				+ QString::number(task->targets.size())
				+ QString::fromUtf8(" 个"),
			st::defaultFlatLabel),
		style::margins(0, 0, 0, 6));
	groupsInner->add(
		object_ptr<Ui::SettingsButton>(
			groupsInner,
			rpl::single(QString::fromUtf8("+ 添加群")),
			st::defaultSettingsButton)
	)->setClickedCallback([=] {
		ShowJoinedGroupPicker(
			window,
			nullptr,
			QString::fromUtf8("选择目标群"),
			true,
			false,
			true,
			false,
			[=](not_null<PeerData*> peer) {
				auto *current = TableSend::Engine::Instance().task(taskId);
				if (!current) {
					return;
				}
				for (const auto &target : current->targets) {
					if (target.peerId == peer->id.value) {
						return;
					}
				}
				auto added = TableSend::TargetGroup();
				added.peerId = peer->id.value;
				added.title = peer->name();
				added.username = peer->username();
				current->targets.push_back(std::move(added));
				TableSend::Engine::Instance().saveTask(*current);
				refresh();
			});
	});
	for (auto index = 0; index < int(task->targets.size()); ++index) {
		const auto title = task->targets[index].title;
		groupsInner->add(
			object_ptr<Ui::SettingsButton>(
				groupsInner,
				rpl::single(title + QString::fromUtf8("    ×")),
				st::defaultSettingsButton)
		)->setClickedCallback([=] {
			auto *current = TableSend::Engine::Instance().task(taskId);
			if (!current || index >= int(current->targets.size())) {
				return;
			}
			current->targets.erase(current->targets.begin() + index);
			TableSend::Engine::Instance().saveTask(*current);
			refresh();
		});
	}

	const auto tableCard = layout->add(
		object_ptr<Card>(layout),
		style::margins(10, 0, 10, 10));
	const auto tableInner = tableCard->inner();
	tableInner->add(
		object_ptr<Ui::FlatLabel>(
			tableInner,
			QString::fromUtf8("② 导入聊天表格（4列）"),
			st::defaultFlatLabel),
		style::margins(0, 0, 0, 6));
	if (task->fileName.isEmpty()) {
		tableInner->add(
			object_ptr<Ui::SettingsButton>(
				tableInner,
				rpl::single(QString::fromUtf8("选择 Excel 或 CSV")),
				st::defaultSettingsButton)
		)->setClickedCallback([=] {
			FileDialog::GetOpenPath(
				window->widget().get(),
				QString::fromUtf8("导入聊天表格"),
				QString::fromUtf8("表格 (*.xlsx *.csv *.tsv)"),
				[=](FileDialog::OpenResult &&result) {
					if (result.paths.isEmpty()) {
						return;
					}
					TableSend::Engine::Instance().importFile(taskId, result.paths.front());
					refresh();
				});
		});
	} else {
		const auto roles = TableSend::TaskRoles(*task);
		tableInner->add(
			object_ptr<Ui::FlatLabel>(
				tableInner,
				task->fileName
					+ QString::fromUtf8("\n共 ")
					+ QString::number(task->rows.size())
					+ QString::fromUtf8(" 句话 · ")
					+ QString::number(roles.size())
					+ QString::fromUtf8(" 个发言人"),
				st::defaultFlatLabel),
			style::margins(0, 0, 0, 4));
		tableInner->add(
			object_ptr<Ui::SettingsButton>(
				tableInner,
				rpl::single(QString::fromUtf8("换一个表")),
				st::defaultSettingsButton)
		)->setClickedCallback([=] {
			FileDialog::GetOpenPath(
				window->widget().get(),
				QString::fromUtf8("导入聊天表格"),
				QString::fromUtf8("表格 (*.xlsx *.csv *.tsv)"),
				[=](FileDialog::OpenResult &&result) {
					if (!result.paths.isEmpty()) {
						TableSend::Engine::Instance().importFile(taskId, result.paths.front());
						refresh();
					}
				});
		});
		tableInner->add(
			object_ptr<Ui::SettingsButton>(
				tableInner,
				rpl::single(QString::fromUtf8("预览内容")),
				st::defaultSettingsButton)
		)->setClickedCallback([=] {
			window->uiShow()->show(Box([=](not_null<Ui::GenericBox*> box) {
				box->setTitle(rpl::single(QString::fromUtf8("预览内容")));
				auto text = QString();
				const auto *current = TableSend::Engine::Instance().task(taskId);
				if (current) {
					auto shown = 0;
					for (const auto &row : current->rows) {
						if (shown++ >= 12) {
							break;
						}
						text += QString::fromUtf8("#")
							+ row.seq
							+ QString::fromUtf8(" ")
							+ row.role
							+ QString::fromUtf8("：")
							+ row.text
							+ QString::fromUtf8("\n");
					}
				}
				box->addRow(object_ptr<Ui::FlatLabel>(box, text, st::boxLabel));
				box->addButton(rpl::single(QString::fromUtf8("关闭")), [=] {
					box->closeBox();
				});
			}));
		});
	}

	const auto roleCard = layout->add(
		object_ptr<Card>(layout),
		style::margins(10, 0, 10, 10));
	const auto roleInner = roleCard->inner();
	auto logged = 0;
	auto mappedCount = 0;
	for (const auto &account : Core::App().domain().orderedAccounts()) {
		if (!account->sessionExists()) {
			continue;
		}
		++logged;
		const auto mapped = task->accountRole.find(account->session().userId().bare);
		if (mapped != task->accountRole.end() && !mapped->second.isEmpty()) {
			++mappedCount;
		}
	}
	roleInner->add(
		object_ptr<Ui::FlatLabel>(
			roleInner,
			QString::fromUtf8("③ 本机小号分配角色    已登 ")
				+ QString::number(logged)
				+ QString::fromUtf8(" 号 · 已配 ")
				+ QString::number(mappedCount)
				+ QString::fromUtf8(" 个"),
			st::defaultFlatLabel),
		style::margins(0, 0, 0, 4));
	roleInner->add(
		object_ptr<Ui::SettingsButton>(
			roleInner,
			rpl::single(QString::fromUtf8("按备注配好")),
			st::defaultSettingsButton)
	)->setClickedCallback([=] {
		TableSend::Engine::Instance().autoMatch(taskId);
		refresh();
	});
	const auto roles = TableSend::TaskRoles(*task);
	for (const auto &account : Core::App().domain().orderedAccounts()) {
		if (!account->sessionExists()) {
			continue;
		}
		const auto session = &account->session();
		const auto accountId = session->userId().bare;
		const auto remark = ReadRemark(session->userId());
		auto line = session->user()->name();
		if (!remark.isEmpty()) {
			line += QString::fromUtf8(" [") + remark + QString::fromUtf8("]");
		}
		auto muted = false;
		for (const auto &target : task->targets) {
			if (!TableSend::AccountMuted(session, target).isEmpty()) {
				muted = true;
				break;
			}
		}
		line += muted ? QString::fromUtf8("  ● 禁言") : QString::fromUtf8("  ● 正常");
		const auto busy = TableSend::Engine::Instance().accountBusyTask(accountId, taskId);
		if (!busy.isEmpty()) {
			line += QString::fromUtf8("  ") + busy + QString::fromUtf8("占用");
		}
		roleInner->add(
			object_ptr<Ui::FlatLabel>(roleInner, line, st::defaultFlatLabel),
			style::margins(0, 4, 0, 2));
		const auto combo = roleInner->add(
			object_ptr<Ui::RpWidget>(roleInner));
		combo->resize(1, 32);
		const auto box = Ui::CreateChild<QComboBox>(combo);
		box->addItem(QString::fromUtf8("不参与"));
		auto selected = 0;
		const auto currentRole = task->accountRole[accountId];
		for (auto i = 0; i < int(roles.size()); ++i) {
			box->addItem(QString::fromUtf8("表里：") + roles[i]);
			if (roles[i] == currentRole) {
				selected = i + 1;
			}
		}
		box->setCurrentIndex(selected);
		combo->widthValue() | rpl::on_next([=](int width) {
			box->setGeometry(0, 0, width, 28);
		}, combo->lifetime());
		QObject::connect(box, QOverload<int>::of(&QComboBox::currentIndexChanged), [=](int index) {
			auto *current = TableSend::Engine::Instance().task(taskId);
			if (!current) {
				return;
			}
			if (index <= 0) {
				current->accountRole[accountId] = QString();
			} else if (index - 1 < int(roles.size())) {
				const auto role = roles[index - 1];
				for (auto &[otherId, otherRole] : current->accountRole) {
					if (otherId != accountId && otherRole == role) {
						otherRole = QString();
					}
				}
				current->accountRole[accountId] = role;
			}
			TableSend::Engine::Instance().saveTask(*current);
		});
	}

	const auto slotCard = layout->add(
		object_ptr<Card>(layout),
		style::margins(10, 0, 10, 10));
	const auto slotInner = slotCard->inner();
	slotInner->add(
		object_ptr<Ui::FlatLabel>(
			slotInner,
			QString::fromUtf8("④ 每句隔多久发（分时段）"),
			st::defaultFlatLabel),
		style::margins(0, 0, 0, 6));
	slotInner->add(
		object_ptr<Ui::SettingsButton>(
			slotInner,
			rpl::single(QString::fromUtf8("+ 添加时段")),
			st::defaultSettingsButton)
	)->setClickedCallback([=] {
		auto *current = TableSend::Engine::Instance().task(taskId);
		if (!current) {
			return;
		}
		current->slots.push_back({
			QString::fromUtf8("09:00"),
			QString::fromUtf8("23:00"),
			8,
			20,
		});
		TableSend::Engine::Instance().saveTask(*current);
		refresh();
	});
	for (auto index = 0; index < int(task->slots.size()); ++index) {
		const auto row = slotInner->add(object_ptr<Ui::RpWidget>(slotInner));
		row->resize(1, 36);
		const auto start = Ui::CreateChild<Ui::InputField>(
			row,
			st::ayuRelayField,
			Ui::InputField::Mode::SingleLine,
			rpl::single(QString::fromUtf8("开始")));
		const auto end = Ui::CreateChild<Ui::InputField>(
			row,
			st::ayuRelayField,
			Ui::InputField::Mode::SingleLine,
			rpl::single(QString::fromUtf8("结束")));
		const auto minSec = Ui::CreateChild<Ui::InputField>(
			row,
			st::ayuRelayField,
			Ui::InputField::Mode::SingleLine,
			rpl::single(QString::fromUtf8("最少")));
		const auto maxSec = Ui::CreateChild<Ui::InputField>(
			row,
			st::ayuRelayField,
			Ui::InputField::Mode::SingleLine,
			rpl::single(QString::fromUtf8("最多")));
		start->setText(task->slots[index].start);
		end->setText(task->slots[index].end);
		minSec->setText(QString::number(task->slots[index].minSec));
		maxSec->setText(QString::number(task->slots[index].maxSec));
		const auto remove = Ui::CreateChild<Ui::LinkButton>(row, QString::fromUtf8("×"));
		row->widthValue() | rpl::on_next([=](int width) {
			start->setGeometry(0, 0, 64, 32);
			end->setGeometry(78, 0, 64, 32);
			minSec->setGeometry(156, 0, 48, 32);
			maxSec->setGeometry(214, 0, 48, 32);
			remove->moveToLeft(std::min(width - 20, 274), 6, width);
		}, row->lifetime());
		const auto saveSlot = [=] {
			auto *current = TableSend::Engine::Instance().task(taskId);
			if (!current || index >= int(current->slots.size())) {
				return;
			}
			current->slots[index].start = start->getLastText().trimmed();
			current->slots[index].end = end->getLastText().trimmed();
			current->slots[index].minSec = minSec->getLastText().toInt();
			current->slots[index].maxSec = maxSec->getLastText().toInt();
			TableSend::Engine::Instance().saveTask(*current);
		};
		start->submits() | rpl::on_next(saveSlot, start->lifetime());
		end->submits() | rpl::on_next(saveSlot, end->lifetime());
		minSec->submits() | rpl::on_next(saveSlot, minSec->lifetime());
		maxSec->submits() | rpl::on_next(saveSlot, maxSec->lifetime());
		remove->setClickedCallback([=] {
			auto *current = TableSend::Engine::Instance().task(taskId);
			if (!current || index >= int(current->slots.size())) {
				return;
			}
			current->slots.erase(current->slots.begin() + index);
			TableSend::Engine::Instance().saveTask(*current);
			refresh();
		});
	}
	const auto reply = slotInner->add(
		object_ptr<Ui::Checkbox>(
			slotInner,
			QString::fromUtf8("表里写了「回复哪句」时，自动引用回复"),
			task->autoReply,
			st::defaultBoxCheckbox),
		style::margins(0, 6, 0, 4));
	reply->checkedChanges() | rpl::on_next([=](bool checked) {
		auto *current = TableSend::Engine::Instance().task(taskId);
		if (!current) {
			return;
		}
		current->autoReply = checked;
		TableSend::Engine::Instance().saveTask(*current);
	}, reply->lifetime());
	const auto skip = slotInner->add(
		object_ptr<Ui::Checkbox>(
			slotInner,
			QString::fromUtf8("某个号被禁言发不出时，自动跳过继续发"),
			task->skipOnMuted,
			st::defaultBoxCheckbox),
		style::margins(0, 0, 0, 4));
	skip->checkedChanges() | rpl::on_next([=](bool checked) {
		auto *current = TableSend::Engine::Instance().task(taskId);
		if (!current) {
			return;
		}
		current->skipOnMuted = checked;
		TableSend::Engine::Instance().saveTask(*current);
	}, skip->lifetime());

	const auto start = layout->add(
		object_ptr<PrimaryButton>(
			layout,
			QString::fromUtf8("保存并开始发送（共 ")
				+ QString::number(task->rows.size())
				+ QString::fromUtf8(" 句）")),
		style::margins(10, 4, 10, 12));
	start->setClickedCallback([=] {
		auto *current = TableSend::Engine::Instance().task(taskId);
		if (!current) {
			return;
		}
		current->name = name->getLastText().trimmed();
		if (current->name.isEmpty()) {
			current->name = QString::fromUtf8("未命名任务");
		}
		TableSend::Engine::Instance().saveTask(*current);
		TableSend::Engine::Instance().start(taskId);
		if (TableSend::Engine::Instance().validate(taskId).isEmpty()) {
			openLive(taskId);
		} else {
			refresh();
		}
	});
}

void FillTableSendLive(
		not_null<Ui::VerticalLayout*> layout,
		not_null<Window::Controller*> window,
		const QString &taskId,
		Fn<void()> refresh) {
	const auto *task = TableSend::Engine::Instance().task(taskId);
	if (!task) {
		return;
	}
	const auto card = layout->add(
		object_ptr<Card>(layout),
		style::margins(10, 10, 10, 10));
	const auto inner = card->inner();
	inner->add(
		object_ptr<Ui::FlatLabel>(
			inner,
			task->name
				+ QString::fromUtf8("（")
				+ QString::number(task->targets.size())
				+ QString::fromUtf8(" 个群）  ")
				+ StatusText(*task),
			st::defaultFlatLabel),
		style::margins(0, 0, 0, 4));
	const auto done = task->sentCount + task->skippedCount;
	inner->add(
		object_ptr<Ui::FlatLabel>(
			inner,
			QString::fromUtf8("已发 ")
				+ QString::number(done)
				+ QString::fromUtf8(" / ")
				+ QString::number(task->rows.size())
				+ QString::fromUtf8(" 句（成功 ")
				+ QString::number(task->sentCount)
				+ QString::fromUtf8(" · 跳过 ")
				+ QString::number(task->skippedCount)
				+ QString::fromUtf8("）  ")
				+ ((task->status == TableSend::TaskStatus::WaitingSlot)
					? (QString::fromUtf8("等待时段 ") + task->waitUntil)
					: (QString::fromUtf8("下句 ")
						+ QString::number(task->countdown)
						+ QString::fromUtf8(" 秒后"))),
			st::defaultFlatLabel),
		style::margins(0, 0, 0, 6));
	const auto paused = task->status == TableSend::TaskStatus::Paused;
	inner->add(
		object_ptr<Ui::SettingsButton>(
			inner,
			rpl::single(paused ? QString::fromUtf8("继续") : QString::fromUtf8("暂停")),
			st::defaultSettingsButton)
	)->setClickedCallback([=] {
		auto &engine = TableSend::Engine::Instance();
		if (paused) {
			engine.resume(taskId);
		} else {
			engine.pause(taskId);
		}
		refresh();
	});
	inner->add(
		object_ptr<Ui::SettingsButton>(
			inner,
			rpl::single(QString::fromUtf8("跳过")),
			st::defaultSettingsButton)
	)->setClickedCallback([=] {
		TableSend::Engine::Instance().skipCurrent(taskId);
		refresh();
	});
	inner->add(
		object_ptr<Ui::SettingsButton>(
			inner,
			rpl::single(QString::fromUtf8("停止")),
			st::defaultSettingsButton)
	)->setClickedCallback([=] {
		TableSend::Engine::Instance().stop(taskId);
		refresh();
	});

	auto index = 0;
	for (const auto &item : task->queue) {
		const auto rowIndex = index++;
		const auto rowCard = layout->add(
			object_ptr<Card>(layout),
			style::margins(10, 0, 10, 8));
		const auto rowInner = rowCard->inner();
		auto title = QString::fromUtf8("#") + item.row.seq + QString::fromUtf8("  ");
		for (const auto &account : Core::App().domain().orderedAccounts()) {
			if (account->sessionExists()
				&& account->session().userId().bare == item.accountId) {
				title += account->session().user()->name();
				break;
			}
		}
		title += QString::fromUtf8("  ") + item.row.role;
		if (item.state == TableSend::RowState::Sent) {
			title += QString::fromUtf8("    ✓ 已发送 ") + item.sentAt;
		} else if (item.state == TableSend::RowState::Error) {
			title += QString::fromUtf8("    × ") + item.error;
		} else if (rowIndex == task->cursor
			&& (task->status == TableSend::TaskStatus::Running
				|| item.state == TableSend::RowState::Countdown)) {
			title += QString::fromUtf8("    ⏳ ")
				+ QString::number(task->countdown)
				+ QString::fromUtf8(" 秒后发送");
		} else {
			title += QString::fromUtf8("    排队中");
		}
		rowInner->add(
			object_ptr<Ui::FlatLabel>(rowInner, title, st::defaultFlatLabel),
			style::margins(0, 0, 0, 2));
		if (!item.row.replySeq.isEmpty()) {
			rowInner->add(
				object_ptr<Ui::FlatLabel>(
					rowInner,
					QString::fromUtf8("↩ 引用回复 #") + item.row.replySeq,
					st::defaultFlatLabel),
				style::margins(0, 0, 0, 2));
		}
		rowInner->add(
			object_ptr<Ui::FlatLabel>(rowInner, item.row.text, st::defaultFlatLabel),
			style::margins(0, 0, 0, 4));
		if (item.state == TableSend::RowState::Error) {
			rowInner->add(
				object_ptr<Ui::SettingsButton>(
					rowInner,
					rpl::single(QString::fromUtf8("换个号重发")),
					st::defaultSettingsButton)
			)->setClickedCallback([=] {
				window->uiShow()->show(Box([=](not_null<Ui::GenericBox*> box) {
					box->setTitle(rpl::single(QString::fromUtf8("换个号重发")));
					for (const auto &account : Core::App().domain().orderedAccounts()) {
						if (!account->sessionExists()) {
							continue;
						}
						const auto id = account->session().userId().bare;
						const auto name = account->session().user()->name();
						box->addRow(object_ptr<Ui::SettingsButton>(
							box,
							rpl::single(name),
							st::defaultSettingsButton)
						)->setClickedCallback([=] {
							TableSend::Engine::Instance().resend(taskId, rowIndex, id);
							box->closeBox();
						});
					}
					box->addButton(rpl::single(QString::fromUtf8("取消")), [=] {
						box->closeBox();
					});
				}));
			});
		} else if (rowIndex == task->cursor
			&& task->status == TableSend::TaskStatus::Running) {
			rowInner->add(
				object_ptr<Ui::SettingsButton>(
					rowInner,
					rpl::single(QString::fromUtf8("马上发这句")),
					st::defaultSettingsButton)
			)->setClickedCallback([=] {
				TableSend::Engine::Instance().sendNow(taskId);
				refresh();
			});
		} else if (item.state == TableSend::RowState::Queued) {
			rowInner->add(
				object_ptr<Ui::SettingsButton>(
					rowInner,
					rpl::single(QString::fromUtf8("从这句开始发")),
					st::defaultSettingsButton)
			)->setClickedCallback([=] {
				TableSend::Engine::Instance().startFrom(taskId, rowIndex);
				refresh();
			});
		}
	}
	Ui::AddSkip(layout, 8);
}

} // namespace Settings
