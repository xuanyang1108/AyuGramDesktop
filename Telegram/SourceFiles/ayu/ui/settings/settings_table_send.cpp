// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/ui/settings/settings_table_send.h"

#include "ayu/features/user_relay/table_send.h"
#include "core/application.h"
#include "core/core_settings.h"
#include "core/file_utilities.h"
#include "data/data_peer.h"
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
#include "ui/vertical_list.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/checkbox.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "ui/wrap/vertical_layout.h"
#include "window/window_controller.h"

#include <QtCore/QFileInfo>

namespace Settings {
namespace {

[[nodiscard]] QString ReadRemark(UserId userId) {
	const auto key = QByteArray("ayu_account_remark_")
		+ QByteArray::number(qulonglong(userId.bare));
	return QString::fromUtf8(
		Core::App().settings().readPref<QByteArray>(
			std::string_view(key.constData(), key.size())));
}

void AddCardTitle(
		not_null<Ui::VerticalLayout*> layout,
		const QString &title,
		const QString &hint) {
	layout->add(
		object_ptr<Ui::FlatLabel>(layout, title, st::defaultFlatLabel),
		style::margins(12, 10, 12, 2));
	if (!hint.isEmpty()) {
		layout->add(
			object_ptr<Ui::FlatLabel>(layout, hint, st::defaultFlatLabel),
			style::margins(12, 0, 12, 6));
	}
}

void ChooseTarget(not_null<Window::Controller*> window) {
	window->uiShow()->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(QString::fromUtf8("选择目标群")));
		const auto link = box->addRow(object_ptr<Ui::InputField>(
			box,
			st::ayuRelayField,
			Ui::InputField::Mode::SingleLine,
			rpl::single(QString::fromUtf8("@用户名或 t.me 链接"))));
		box->addButton(rpl::single(QString::fromUtf8("解析链接")), [=] {
			auto text = link->getLastText().trimmed();
			text.replace(QString::fromUtf8("https://t.me/"), QString());
			text.replace(QString::fromUtf8("http://t.me/"), QString());
			if (text.startsWith(QLatin1Char('@'))) {
				text = text.mid(1);
			}
			for (const auto &account : Core::App().domain().orderedAccounts()) {
				if (!account->sessionExists()) {
					continue;
				}
				auto &session = account->session();
				for (const auto &row : session.data().chatsList()->indexed()->all()) {
					const auto history = row->history();
					if (!history) {
						continue;
					}
					const auto peer = history->peer;
					if (!(peer->isChat() || peer->isMegagroup() || peer->isBroadcast())) {
						continue;
					}
					if (peer->username().compare(text, Qt::CaseInsensitive) == 0) {
						auto target = TableSend::Target();
						target.peerId = peer->id.value;
						target.title = peer->name();
						target.username = peer->username();
						TableSend::Engine::Instance().setTarget(std::move(target));
						box->closeBox();
						return;
					}
				}
			}
			box->uiShow()->showToast(QString::fromUtf8("本机已登录账号的对话里没有找到这个群"));
		});
		auto seen = std::vector<std::uint64_t>();
		for (const auto &account : Core::App().domain().orderedAccounts()) {
			if (!account->sessionExists()) {
				continue;
			}
			auto &session = account->session();
			for (const auto &row : session.data().chatsList()->indexed()->all()) {
				const auto history = row->history();
				if (!history) {
					continue;
				}
				const auto peer = history->peer;
				if (!(peer->isChat() || peer->isMegagroup() || peer->isBroadcast())) {
					continue;
				}
				if (std::find(seen.begin(), seen.end(), peer->id.value) != seen.end()) {
					continue;
				}
				seen.push_back(peer->id.value);
				const auto title = peer->name()
					+ (peer->username().isEmpty()
						? QString()
						: (QString::fromUtf8(" @") + peer->username()));
				const auto peerId = peer->id.value;
				const auto username = peer->username();
				const auto name = peer->name();
				box->addRow(object_ptr<Ui::SettingsButton>(
					box,
					rpl::single(title),
					st::defaultSettingsButton)
				)->setClickedCallback([=] {
					auto target = TableSend::Target();
					target.peerId = peerId;
					target.title = name;
					target.username = username;
					TableSend::Engine::Instance().setTarget(std::move(target));
					box->closeBox();
				});
			}
		}
		box->addButton(rpl::single(QString::fromUtf8("取消")), [=] {
			box->closeBox();
		});
	}));
}

void ShowPreview(not_null<Window::Controller*> window) {
	window->uiShow()->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(QString::fromUtf8("表格预览")));
		auto text = QString();
		for (const auto &row : TableSend::Engine::Instance().rows()) {
			text += QString::fromUtf8("#")
				+ row.seq
				+ QString::fromUtf8(" ")
				+ row.role
				+ QString::fromUtf8("：")
				+ row.text
				+ QString::fromUtf8("\n");
		}
		box->addRow(object_ptr<Ui::FlatLabel>(box, text, st::boxLabel));
		box->addButton(rpl::single(QString::fromUtf8("关闭")), [=] {
			box->closeBox();
		});
	}));
}

void ChooseAccount(
		not_null<Window::Controller*> window,
		const QString &role) {
	window->uiShow()->show(Box([=](not_null<Ui::GenericBox*> box) {
		box->setTitle(rpl::single(QString::fromUtf8("选择账号")));
		for (const auto &account : Core::App().domain().orderedAccounts()) {
			if (!account->sessionExists()) {
				continue;
			}
			const auto session = &account->session();
			const auto remark = ReadRemark(session->userId());
			const auto title = session->user()->name()
				+ (remark.isEmpty() ? QString() : (QString::fromUtf8(" [") + remark + QString::fromUtf8("]")));
			const auto id = session->userId().bare;
			box->addRow(object_ptr<Ui::SettingsButton>(
				box,
				rpl::single(title),
				st::defaultSettingsButton)
			)->setClickedCallback([=] {
				TableSend::Engine::Instance().setAccountFor(role, id);
				box->closeBox();
			});
		}
		box->addButton(rpl::single(QString::fromUtf8("取消")), [=] {
			box->closeBox();
		});
	}));
}

} // namespace

void FillTableSendSetup(
		not_null<Ui::VerticalLayout*> layout,
		not_null<Window::Controller*> window,
		Fn<void()> openLive,
		Fn<void()> refresh) {
	auto &engine = TableSend::Engine::Instance();
	engine.ensureStarted();

	AddCardTitle(
		layout,
		QString::fromUtf8("1. 目标群"),
		QString::fromUtf8("所有角色都将发到这个群"));
	const auto targetText = engine.target().title.isEmpty()
		? QString::fromUtf8("还没有选择目标群")
		: (engine.target().title
			+ (engine.target().username.isEmpty()
				? QString()
				: (QString::fromUtf8(" @") + engine.target().username)));
	layout->add(
		object_ptr<Ui::FlatLabel>(layout, targetText, st::defaultFlatLabel),
		style::margins(12, 0, 12, 4));
	layout->add(
		object_ptr<Ui::SettingsButton>(
			layout,
			rpl::single(QString::fromUtf8("更换")),
			st::defaultSettingsButton)
	)->setClickedCallback([=] {
		ChooseTarget(window);
	});

	AddCardTitle(
		layout,
		QString::fromUtf8("2. 导入聊天表格 (Excel / CSV)"),
		QString());
	layout->add(
		object_ptr<Ui::SettingsButton>(
			layout,
			rpl::single(QString::fromUtf8("选择 Excel 或 CSV")),
			st::defaultSettingsButton)
	)->setClickedCallback([=] {
		FileDialog::GetOpenPath(window->widget().get(), QString::fromUtf8("导入聊天表格"), QString::fromUtf8("表格 (*.xlsx *.csv *.tsv)"), [=](FileDialog::OpenResult &&result) {
			if (result.paths.isEmpty()) {
				return;
			}
			TableSend::Engine::Instance().importFile(result.paths.front());
			refresh();
		});
	});
	if (!engine.fileName().isEmpty()) {
		auto roles = engine.roles();
		auto replies = 0;
		for (const auto &row : engine.rows()) {
			if (!row.replySeq.isEmpty()) {
				++replies;
			}
		}
		const auto summary = engine.fileName()
			+ QString::fromUtf8("\n共 ")
			+ QString::number(engine.rows().size())
			+ QString::fromUtf8(" 条发言 · 识别出 ")
			+ QString::number(roles.size())
			+ QString::fromUtf8(" 个角色 · 含 ")
			+ QString::number(replies)
			+ QString::fromUtf8(" 条引用回复");
		layout->add(
			object_ptr<Ui::FlatLabel>(layout, summary, st::defaultFlatLabel),
			style::margins(12, 4, 12, 4));
		layout->add(
			object_ptr<Ui::SettingsButton>(
				layout,
				rpl::single(QString::fromUtf8("重选")),
				st::defaultSettingsButton)
		)->setClickedCallback([=] {
			TableSend::Engine::Instance().clearRows();
			refresh();
		});
		layout->add(
			object_ptr<Ui::SettingsButton>(
				layout,
				rpl::single(QString::fromUtf8("预览")),
				st::defaultSettingsButton)
		)->setClickedCallback([=] { ShowPreview(window); });
	}
	if (!engine.importError().isEmpty()) {
		layout->add(
			object_ptr<Ui::FlatLabel>(
				layout,
				engine.importError(),
				st::defaultFlatLabel),
			style::margins(12, 4, 12, 4));
	}

	AddCardTitle(
		layout,
		QString::fromUtf8("3. 表格角色 → 本机小号配对"),
		QString());
	layout->add(
		object_ptr<Ui::SettingsButton>(
			layout,
			rpl::single(QString::fromUtf8("按备注自动匹配")),
			st::defaultSettingsButton)
	)->setClickedCallback([=] {
		TableSend::Engine::Instance().autoMatchRoles();
		refresh();
	});
	for (const auto &role : engine.roles()) {
		const auto accountId = engine.accountFor(role);
		auto label = role + QString::fromUtf8(" → ");
		Main::Session *mapped = nullptr;
		for (const auto &account : Core::App().domain().orderedAccounts()) {
			if (account->sessionExists()
				&& account->session().userId().bare == accountId) {
				mapped = &account->session();
				break;
			}
		}
		if (mapped) {
			const auto remark = ReadRemark(mapped->userId());
			label += mapped->user()->name();
			if (!remark.isEmpty()) {
				label += QString::fromUtf8(" [") + remark + QString::fromUtf8("]");
			}
			const auto muted = TableSend::AccountMuted(mapped, engine.target());
			label += muted.isEmpty()
				? QString::fromUtf8("  ● 正常")
				: (QString::fromUtf8("  ● ") + muted);
		} else {
			label += QString::fromUtf8("未配对");
		}
		layout->add(
			object_ptr<Ui::SettingsButton>(
				layout,
				rpl::single(label),
				st::defaultSettingsButton)
		)->setClickedCallback([=] { ChooseAccount(window, role); });
	}

	AddCardTitle(layout, QString::fromUtf8("4. 发送节奏"), QString());
	const auto addPace = [&](TableSend::Pace pace, const QString &text) {
		const auto button = layout->add(
			object_ptr<Ui::SettingsButton>(
				layout,
				rpl::single(
					(engine.pace() == pace ? QString::fromUtf8("● ") : QString::fromUtf8("○ "))
					+ text),
				st::defaultSettingsButton));
		button->setClickedCallback([=] {
			TableSend::Engine::Instance().setPace(pace);
			refresh();
		});
	};
	addPace(TableSend::Pace::TableWait, QString::fromUtf8("按表格间隔列"));
	addPace(TableSend::Pace::RandomWait, QString::fromUtf8("统一随机间隔"));
	addPace(TableSend::Pace::Clock, QString::fromUtf8("按指定时间点"));
	layout->add(
		object_ptr<Ui::FlatLabel>(
			layout,
			QString::fromUtf8("兜底随机 ")
				+ QString::number(engine.randomMin())
				+ QString::fromUtf8(" ~ ")
				+ QString::number(engine.randomMax())
				+ QString::fromUtf8(" 秒"),
			st::defaultFlatLabel),
		style::margins(12, 4, 12, 4));

	const auto reply = layout->add(
		object_ptr<Ui::Checkbox>(
			layout,
			QString::fromUtf8("按表格「回复序号」自动引用回复"),
			engine.replyEnabled(),
			st::defaultBoxCheckbox),
		style::margins(12, 4, 12, 4));
	reply->checkedChanges() | rpl::on_next([=](bool checked) {
		TableSend::Engine::Instance().setReplyEnabled(checked);
	}, reply->lifetime());
	const auto skip = layout->add(
		object_ptr<Ui::Checkbox>(
			layout,
			QString::fromUtf8("某号发不出/被禁言时自动跳过不卡死"),
			engine.skipMuted(),
			st::defaultBoxCheckbox),
		style::margins(12, 4, 12, 4));
	skip->checkedChanges() | rpl::on_next([=](bool checked) {
		TableSend::Engine::Instance().setSkipMuted(checked);
	}, skip->lifetime());

	const auto start = layout->add(
		object_ptr<Ui::InputField>(
			layout,
			st::ayuRelayField,
			Ui::InputField::Mode::SingleLine,
			rpl::single(QString::fromUtf8("起始行"))),
		style::margins(12, 4, 12, 8));
	start->setText(QString::number(engine.startRow()));
	start->submits() | rpl::on_next([=] {
		TableSend::Engine::Instance().setStartRow(start->getLastText().toInt());
	}, start->lifetime());

	if (engine.hasQueue()) {
		layout->add(
			object_ptr<Ui::SettingsButton>(
				layout,
				rpl::single(QString::fromUtf8("查看进度 →")),
				st::defaultSettingsButton)
		)->setClickedCallback(openLive);
	}
	const auto count = int(engine.rows().size());
	layout->add(
		object_ptr<Ui::SettingsButton>(
			layout,
			rpl::single(
				QString::fromUtf8("开始按表分号发送 (共 ")
				+ QString::number(count)
				+ QString::fromUtf8(" 条)")),
			st::defaultSettingsButton)
	)->setClickedCallback([=] {
		auto &engine = TableSend::Engine::Instance();
		engine.setStartRow(start->getLastText().toInt());
		engine.start();
		if (engine.running() || engine.hasQueue()) {
			openLive();
		}
	});
	Ui::AddSkip(layout, 12);
}

void FillTableSendLive(
		not_null<Ui::VerticalLayout*> layout,
		not_null<Window::Controller*> window,
		Fn<void()> refresh) {
	auto &engine = TableSend::Engine::Instance();
	const auto status = engine.paused()
		? QString::fromUtf8("已暂停")
		: engine.finished()
		? QString::fromUtf8("已完成")
		: engine.stopped()
		? QString::fromUtf8("已停止")
		: engine.running()
		? (QString::fromUtf8("正在发送: ") + engine.target().title)
		: QString::fromUtf8("尚未开始");
	layout->add(
		object_ptr<Ui::FlatLabel>(layout, status, st::defaultFlatLabel),
		style::margins(12, 10, 12, 4));
	layout->add(
		object_ptr<Ui::FlatLabel>(
			layout,
			QString::fromUtf8("进度: ")
				+ QString::number(engine.successCount() + engine.skipCount())
				+ QString::fromUtf8(" / ")
				+ QString::number(engine.queue().size())
				+ QString::fromUtf8(" 条 (成功 ")
				+ QString::number(engine.successCount())
				+ QString::fromUtf8(" · 跳过 ")
				+ QString::number(engine.skipCount())
				+ QString::fromUtf8(")    下一条倒计时: ")
				+ QString::number(engine.countdown())
				+ QString::fromUtf8(" 秒"),
			st::defaultFlatLabel),
		style::margins(12, 0, 12, 6));
	const auto addControl = [&](const QString &text, Fn<void()> callback) {
		layout->add(
			object_ptr<Ui::SettingsButton>(
				layout,
				rpl::single(text),
				st::defaultSettingsButton)
		)->setClickedCallback(std::move(callback));
	};
	addControl(
		engine.paused() ? QString::fromUtf8("继续") : QString::fromUtf8("暂停"),
		[=] {
			auto &engine = TableSend::Engine::Instance();
			if (engine.paused()) {
				engine.resume();
			} else {
				engine.pause();
			}
			refresh();
		});
	addControl(QString::fromUtf8("跳过本条"), [=] {
		TableSend::Engine::Instance().skipCurrent();
		refresh();
	});
	addControl(QString::fromUtf8("停止"), [=] {
		TableSend::Engine::Instance().stop();
		refresh();
	});

	auto index = 0;
	for (const auto &item : engine.queue()) {
		const auto rowIndex = index++;
		auto text = QString::fromUtf8("#") + item.row.seq + QString::fromUtf8(" ");
		for (const auto &account : Core::App().domain().orderedAccounts()) {
			if (account->sessionExists()
				&& account->session().userId().bare == item.accountId) {
				text += account->session().user()->name();
				const auto remark = ReadRemark(account->session().userId());
				if (!remark.isEmpty()) {
					text += QString::fromUtf8(" [") + remark + QString::fromUtf8("]");
				}
				break;
			}
		}
		if (!item.row.replySeq.isEmpty()) {
			text += QString::fromUtf8("  ↩ 引用回复 #") + item.row.replySeq;
		}
		text += QString::fromUtf8("\n") + item.row.text + QString::fromUtf8("\n");
		if (item.state == TableSend::RowState::Sent) {
			text += QString::fromUtf8("✓ 已发送 · ") + item.sentAt;
		} else if (item.state == TableSend::RowState::Error) {
			text += QString::fromUtf8("✕ ") + item.error;
		} else if (item.state == TableSend::RowState::Countdown
			|| item.state == TableSend::RowState::Sending) {
			text += QString::fromUtf8("⏳ ")
				+ QString::number(engine.countdown())
				+ QString::fromUtf8(" 秒后发送\n间隔: ")
				+ QString::number(item.waitSeconds)
				+ QString::fromUtf8(" 秒 · 后台运行中（切号不中断）");
		} else {
			text += QString::fromUtf8("排队中");
		}
		layout->add(
			object_ptr<Ui::FlatLabel>(layout, text, st::defaultFlatLabel),
			style::margins(12, 8, 12, 2));
		if (item.state == TableSend::RowState::Error) {
			layout->add(
				object_ptr<Ui::SettingsButton>(
					layout,
					rpl::single(QString::fromUtf8("换号重发")),
					st::defaultSettingsButton)
			)->setClickedCallback([=] {
				window->uiShow()->show(Box([=](not_null<Ui::GenericBox*> box) {
					box->setTitle(rpl::single(QString::fromUtf8("换号重发")));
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
							TableSend::Engine::Instance().resend(rowIndex, id);
							box->closeBox();
						});
					}
					box->addButton(rpl::single(QString::fromUtf8("取消")), [=] {
						box->closeBox();
					});
				}));
			});
		} else if (item.state == TableSend::RowState::Countdown
			&& rowIndex == engine.cursor()) {
			layout->add(
				object_ptr<Ui::SettingsButton>(
					layout,
					rpl::single(QString::fromUtf8("立即发送")),
					st::defaultSettingsButton)
			)->setClickedCallback([=] {
				TableSend::Engine::Instance().sendNow();
				refresh();
			});
		} else if (item.state == TableSend::RowState::Queued) {
			layout->add(
				object_ptr<Ui::SettingsButton>(
					layout,
					rpl::single(QString::fromUtf8("从这行开始")),
					st::defaultSettingsButton)
			)->setClickedCallback([=] {
				TableSend::Engine::Instance().startFrom(rowIndex);
				refresh();
			});
		}
	}
	Ui::AddSkip(layout, 12);
}

} // namespace Settings
