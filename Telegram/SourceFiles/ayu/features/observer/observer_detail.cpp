// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/observer/observer_detail.h"

#include "ayu/features/observer/observer_controller.h"
#include "ayu/features/observer/observer_light.h"
#include "ayu/features/observer/observer_store.h"
#include "ayu/features/observer/observer_window.h"
#include "data/data_msg_id.h"
#include "data/data_peer.h"
#include "data/data_peer_id.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "dialogs/dialogs_key.h"
#include "history/history.h"
#include "main/main_session.h"
#include "ui/painter.h"
#include "window/window_session_controller.h"

#include <algorithm>
#include <array>

#include <QtCore/QDate>
#include <QtGui/QClipboard>
#include <QtGui/QCursor>
#include <QtGui/QGuiApplication>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QFrame>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QMenu>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QVBoxLayout>

namespace Ayu::Observer {
namespace {

[[nodiscard]] QString ViewsText(int views) {
	if (views >= 1000) {
		return QString::number(views / 1000., 'f', 1) + u"K"_q;
	}
	return QString::number(views);
}

} // namespace

DetailPanel::DetailPanel(
	QWidget *parent,
	not_null<Window::SessionController*> controller)
: RpWidget(parent)
, _controller(controller) {
	Controller::Get(&_controller->session()).changes(
	) | rpl::on_next([=] {
		if (isVisible()) {
			refresh();
		}
	}, lifetime());
}

void DetailPanel::paintEvent(QPaintEvent *e) {
	Painter p(this);
	PaintChatWallpaper(p, rect());
}

void DetailPanel::showPeer(std::int64_t peerId) {
	_peerId = peerId;
	_tab = 0;
	_onlyUser = 0;
	Controller::Get(&_controller->session()).selectPeer(peerId);
	rebuild();
}

void DetailPanel::refresh() {
	rebuild();
}

void DetailPanel::rebuild() {
	const auto children = findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly);
	for (const auto child : children) {
		delete child;
	}
	delete layout();
	const auto controller = &Controller::Get(&_controller->session());
	controller->selectPeer(_peerId);
	const auto target = FindTarget(controller->config(), _peerId);
	const auto channel = target && target->kind == TargetKind::Channel;
	const auto root = new QVBoxLayout(this);
	root->setContentsMargins(10, 8, 10, 10);
	const auto header = new QHBoxLayout();
	header->addWidget(new LightLabel(
		this,
		(target ? QString::fromStdString(target->title) : QString())
			+ (channel ? u" · 频道详情"_q : u" · 群详情"_q),
		QColor(0x0F, 0x17, 0x2A),
		true));
	header->addStretch();
	const auto close = new LightPillButton(this, u"关闭 ×"_q, PillKind::Ghost);
	header->addWidget(close);
	root->addLayout(header);
	connect(close, &QAbstractButton::clicked, this, [=] { CloseDetail(); });

	const auto texts = controller->previewTexts();
	const auto posts = controller->previewChannels();
	auto yellow = 0;
	auto red = 0;
	auto linked = 0;
	if (channel) {
		for (const auto &row : posts) {
			if (row.repeatIndex == controller->config().spam.yellowThreshold) {
				++yellow;
			} else if (row.repeatIndex >= controller->config().spam.threshold) {
				++red;
			}
			if (row.linkCount || row.buttonCount) {
				++linked;
			}
		}
	} else {
		for (const auto &row : texts) {
			if (row.repeatIndex == controller->config().spam.yellowThreshold) {
				++yellow;
			} else if (row.repeatIndex >= controller->config().spam.threshold) {
				++red;
			}
		}
	}
	const auto kpi = new QHBoxLayout();
	const auto addKpi = [&](const QString &name, const QString &value) {
		const auto card = new LightCard(this);
		const auto box = new QVBoxLayout(card);
		box->addWidget(new LightLabel(card, name, QColor(0x64, 0x74, 0x8B)));
		box->addWidget(new LightLabel(card, value, QColor(0x0F, 0x17, 0x2A), true));
		kpi->addWidget(card);
	};
	if (channel) {
		addKpi(u"今日发文数"_q, QString::number(posts.size()));
		addKpi(u"含链接/按钮帖"_q, QString::number(linked));
		addKpi(u"重复发文(2次)"_q, QString::number(yellow));
		addKpi(u"高频重发(≥3)"_q, QString::number(red));
	} else {
		addKpi(u"今日发言人"_q, QString::number(controller->previewSpeakers().size()));
		addKpi(u"今日总发言"_q, QString::number(texts.size()));
		addKpi(u"重复发言(2次)"_q, QString::number(yellow));
		addKpi(u"高频刷屏(≥3)"_q, QString::number(red));
	}
	root->addLayout(kpi);
	root->addWidget(new LightLabel(
		this,
		u"规则: "_q
			+ QString::number(controller->config().spam.yellowThreshold)
			+ u"黄/"_q
			+ QString::number(controller->config().spam.threshold)
			+ u"红"_q,
		QColor(0x47, 0x55, 0x69)));

	const auto tabs = new QHBoxLayout();
	const auto names = channel
		? std::array{ u"频道帖子记录"_q, u"链接与按钮汇总"_q, u"重复/高频"_q, u"补采今日"_q, u"日期切换"_q }
		: std::array{ u"发言明细"_q, u"发言人排行"_q, u"重复/高频"_q, u"补采今日"_q, u"日期切换"_q };
	for (auto i = 0; i != 5; ++i) {
		const auto tab = new LightPillButton(
			this,
			names[i],
			_tab == i ? PillKind::TabOn : PillKind::TabOff);
		tabs->addWidget(tab);
		connect(tab, &QAbstractButton::clicked, this, [=] {
			if (i == 3) {
				controller->backfillPeer(_peerId);
				return;
			}
			if (i == 4) {
				auto parsed = QDate::fromString(
					QString::fromStdString(controller->config().selectedDate),
					u"yyyy-MM-dd"_q);
				if (!parsed.isValid()) {
					parsed = QDate::currentDate();
				}
				controller->setDate(parsed.addDays(-1).toString(u"yyyy-MM-dd"_q));
				return;
			}
			_tab = i;
			rebuild();
		});
	}
	root->addLayout(tabs);
	if (_onlyUser) {
		const auto reset = new LightPillButton(this, u"只看此人 · 清除"_q, PillKind::RowOn);
		root->addWidget(reset);
		connect(reset, &QAbstractButton::clicked, this, [=] {
			_onlyUser = 0;
			rebuild();
		});
	}

	const auto scroll = new QScrollArea(this);
	scroll->setWidgetResizable(true);
	scroll->setFrameShape(QFrame::NoFrame);
	const auto body = new QWidget(scroll);
	const auto column = new QVBoxLayout(body);
	scroll->setWidget(body);
	root->addWidget(scroll, 1);

	if (!channel && _tab == 1) {
		auto rank = 1;
		auto speakers = controller->previewSpeakers();
		std::sort(speakers.begin(), speakers.end(), [](const SpeakerRow &a, const SpeakerRow &b) {
			return a.speakCount > b.speakCount;
		});
		for (const auto &row : speakers) {
			column->addWidget(new LightLabel(
				body,
				QString::number(rank++)
					+ u"  "_q
					+ QString::fromStdString(row.displayName)
					+ u"  "_q
					+ QString::number(row.userId)
					+ u"  "_q
					+ QString::number(row.speakCount),
				QColor(0x0F, 0x17, 0x2A)));
		}
	} else if (channel && _tab == 1) {
		column->addWidget(new LightLabel(body, u"链接与按钮汇总"_q, QColor(0x0F, 0x17, 0x2A), true));
		const auto copyAll = new LightPillButton(body, u"一键复制全部链接"_q, PillKind::Ghost);
		const auto exportLinks = new LightPillButton(body, u"导出链接表 (.xlsx)"_q, PillKind::Primary);
		column->addWidget(copyAll);
		column->addWidget(exportLinks);
		auto all = QStringList();
		for (const auto &row : posts) {
			if (!row.extracted.empty()) {
				all.push_back(QString::fromStdString(row.extracted));
			}
		}
		connect(copyAll, &QAbstractButton::clicked, this, [=] {
			QGuiApplication::clipboard()->setText(all.join('\n'));
		});
		connect(exportLinks, &QAbstractButton::clicked, this, [=] {
			controller->exportChannelLinks(_peerId);
		});
		for (const auto &row : posts) {
			if (row.extracted.empty()) {
				continue;
			}
			const auto line = new LightPillButton(
				body,
				QString::fromStdString(row.extracted),
				PillKind::Row);
			column->addWidget(line);
			connect(line, &QAbstractButton::clicked, this, [=] {
				const auto peer = _controller->session().data().peerLoaded(
					PeerId(PeerIdHelper(std::uint64_t(_peerId))));
				if (peer) {
					_controller->showPeerHistory(peer, Window::SectionShow::Way::ClearStack, MsgId(row.messageId));
				}
			});
		}
	} else if (channel) {
		for (const auto &row : posts) {
			if (_tab == 2 && !row.spam) {
				continue;
			}
			const auto line = new LightPillButton(
				body,
				QString::fromStdString(row.time)
					+ u"  "_q
					+ ViewsText(row.views)
					+ u"  "_q
					+ QString::fromStdString(row.title)
					+ u"  "_q
					+ QString::number(row.linkCount)
					+ u"链·"_q
					+ QString::number(row.buttonCount)
					+ u"钮"_q,
				row.repeatIndex >= controller->config().spam.threshold
					? PillKind::RowOn
					: PillKind::Row);
			column->addWidget(line);
			connect(line, &QAbstractButton::clicked, this, [=] {
				const auto peer = _controller->session().data().peerLoaded(
					PeerId(PeerIdHelper(std::uint64_t(_peerId))));
				if (peer) {
					_controller->showPeerHistory(peer, Window::SectionShow::Way::ClearStack, MsgId(row.messageId));
				}
			});
			line->setContextMenuPolicy(Qt::CustomContextMenu);
			connect(line, &QWidget::customContextMenuRequested, this, [=] {
				QMenu menu(this);
				menu.addAction(u"跳转到左侧该条原帖"_q, [=] {
					const auto peer = _controller->session().data().peerLoaded(
						PeerId(PeerIdHelper(std::uint64_t(_peerId))));
					if (peer) {
						_controller->showPeerHistory(peer, Window::SectionShow::Way::ClearStack, MsgId(row.messageId));
					}
				});
				menu.addAction(u"拷贝帖子链接 (t.me/...)"_q, [=] {
					QGuiApplication::clipboard()->setText(QString::fromStdString(row.link));
				});
				menu.addAction(u"复制本帖正文内容"_q, [=] {
					QGuiApplication::clipboard()->setText(QString::fromStdString(row.title));
				});
				menu.addAction(u"复制本帖全部提取链接/按钮"_q, [=] {
					QGuiApplication::clipboard()->setText(QString::fromStdString(row.extracted));
				});
				menu.addAction(u"复制本帖全部 @用户名"_q, [=] {
					QGuiApplication::clipboard()->setText(QString::fromStdString(row.extracted));
				});
				menu.exec(QCursor::pos());
			});
		}
	} else {
		auto checked = std::make_shared<std::vector<std::pair<std::int64_t, QString>>>();
		if (_tab == 2) {
			const auto all = new QCheckBox(u"全选"_q, body);
			column->addWidget(all);
			const auto bulk = new LightPillButton(body, u"一键加入黑名单"_q, PillKind::Primary);
			column->addWidget(bulk);
			connect(bulk, &QAbstractButton::clicked, this, [=] {
				for (const auto &item : *checked) {
					controller->addBlacklist(item.first, item.second, u"重复/高频"_q);
				}
				rebuild();
			});
			connect(all, &QCheckBox::toggled, this, [=](bool) {});
		}
		for (const auto &row : texts) {
			if (_tab == 2 && !row.spam) {
				continue;
			}
			if (_onlyUser && row.userId != _onlyUser) {
				continue;
			}
			const auto line = new LightPillButton(
				body,
				QString::fromStdString(row.time)
					+ u"  "_q
					+ QString::fromStdString(row.displayName)
					+ u" "_q
					+ QString::number(row.userId)
					+ u"  "_q
					+ QString::fromStdString(row.text),
				PillKind::Row);
			column->addWidget(line);
			connect(line, &QAbstractButton::clicked, this, [=] {
				const auto peer = _controller->session().data().peerLoaded(
					PeerId(PeerIdHelper(std::uint64_t(_peerId))));
				if (peer) {
					_controller->showPeerHistory(peer, Window::SectionShow::Way::ClearStack, MsgId(row.messageId));
				}
			});
			line->setContextMenuPolicy(Qt::CustomContextMenu);
			connect(line, &QWidget::customContextMenuRequested, this, [=] {
				QMenu menu(this);
				menu.addAction(u"该用户的其他消息（原生）"_q, [=] {
					const auto peer = _controller->session().data().peerLoaded(
						PeerId(PeerIdHelper(std::uint64_t(_peerId))));
					const auto user = _controller->session().data().userLoaded(UserId(row.userId));
					if (peer) {
						_controller->searchInChat(
							_controller->session().data().history(peer),
							user);
					}
				});
				menu.addAction(u"跳转到该条发言"_q, [=] {
					const auto peer = _controller->session().data().peerLoaded(
						PeerId(PeerIdHelper(std::uint64_t(_peerId))));
					if (peer) {
						_controller->showPeerHistory(peer, Window::SectionShow::Way::ClearStack, MsgId(row.messageId));
					}
				});
				menu.addAction(u"打开用户资料"_q, [=] {
					if (const auto user = _controller->session().data().userLoaded(UserId(row.userId))) {
						_controller->showPeerInfo(user);
					}
				});
				menu.addAction(u"只看此人今日记录"_q, [=] {
					_onlyUser = row.userId;
					rebuild();
				});
				menu.addAction(u"复制用户 ID / 复制内容"_q, [=] {
					QGuiApplication::clipboard()->setText(
						QString::number(row.userId) + '\n' + QString::fromStdString(row.text));
				});
				menu.addAction(u"加入黑名单（不计入统计）"_q, [=] {
					controller->addBlacklist(
						row.userId,
						QString::fromStdString(row.displayName),
						QString::fromStdString(row.groupTitle));
				});
				menu.exec(QCursor::pos());
			});
			if (_tab == 2) {
				connect(line, &QAbstractButton::clicked, this, [=] {
					checked->push_back({ row.userId, QString::fromStdString(row.displayName) });
				});
			}
		}
	}
	column->addStretch();
}

} // namespace Ayu::Observer
