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
#include "styles/style_controller.h"
#include "ui/painter.h"
#include "window/window_session_controller.h"

#include <algorithm>
#include <array>
#include <map>
#include <set>

#include <QtCore/QDate>
#include <QtCore/QPoint>
#include <QtGui/QClipboard>
#include <QtGui/QCursor>
#include <QtGui/QGuiApplication>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QLineEdit>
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
	setAutoFillBackground(false);
	setAttribute(Qt::WA_NoSystemBackground);
	setAttribute(Qt::WA_OpaquePaintEvent);
	watchSession();
}

Window::SessionController *DetailPanel::controller() const {
	return _controller;
}

void DetailPanel::watchSession() {
	_sessionLifetime.destroy();
	if (!_controller) {
		return;
	}
	Controller::Get(&_controller->session()).changes(
	) | rpl::on_next([=] {
		if (isVisible()) {
			scheduleRebuild();
		}
	}, _sessionLifetime);
}

void DetailPanel::rebind(not_null<Window::SessionController*> controller) {
	_controller = controller;
	clearPeer();
	watchSession();
}

void DetailPanel::clearPeer() {
	_peerId = 0;
	_tab = 0;
	_onlyUser = 0;
	_linkFilter.clear();
	_linkKind = 0;
}

void DetailPanel::paintEvent(QPaintEvent *e) {
	Painter p(this);
	PaintObserverWallpaper(p, rect());
}

void DetailPanel::showPeer(std::int64_t peerId) {
	_peerId = peerId;
	_tab = 0;
	_onlyUser = 0;
	_linkFilter.clear();
	_linkKind = 0;
	if (const auto live = controller()) {
		auto &observer = Controller::Get(&live->session());
		if (observer.config().selectedPeerId != peerId) {
			observer.selectPeer(peerId);
		}
	}
	scheduleRebuild();
}

void DetailPanel::refresh() {
	scheduleRebuild();
}

void DetailPanel::scheduleRebuild() {
	if (_rebuildScheduled) {
		return;
	}
	_rebuildScheduled = true;
	crl::on_main(this, [=] {
		_rebuildScheduled = false;
		if (_controller && _peerId) {
			rebuild();
		}
	});
}

void DetailPanel::rebuild() {
	const auto children = findChildren<QWidget*>(QString(), Qt::FindDirectChildrenOnly);
	for (const auto child : children) {
		child->hide();
		child->setParent(nullptr);
		child->deleteLater();
	}
	delete layout();
	const auto live = controller();
	if (!live || !_peerId) {
		return;
	}
	const auto observer = &Controller::Get(&live->session());
	const auto target = FindTarget(observer->config(), _peerId);
	const auto channel = target && target->kind == TargetKind::Channel;
	const auto root = new QVBoxLayout(this);
	root->setContentsMargins(0, 0, 0, 0);
	root->setSpacing(0);
	const auto headerBar = new LightHeader(this);
	const auto header = new QHBoxLayout(headerBar);
	header->setContentsMargins(
		st::observerPadding,
		0,
		st::observerPadding,
		0);
	header->addWidget(new LightLabel(
		headerBar,
		(target ? QString::fromStdString(target->title) : QString())
			+ (channel ? u" · 频道详情"_q : u" · 群详情"_q),
		QColor(0x11, 0x18, 0x27),
		true));
	header->addStretch();
	const auto close = new LightPillButton(headerBar, u"关闭 ×"_q, PillKind::Ghost);
	header->addWidget(close);
	root->addWidget(headerBar);
	connect(close, &QAbstractButton::clicked, this, [=] { CloseDetail(); });

	const auto bodyHost = new QWidget(this);
	MakeObserverTransparent(bodyHost);
	const auto bodyLayout = new QVBoxLayout(bodyHost);
	bodyLayout->setContentsMargins(
		st::observerPadding,
		st::observerPadding,
		st::observerPadding,
		st::observerPadding);
	root->addWidget(bodyHost, 1);

	const auto texts = observer->previewTexts();
	const auto posts = observer->previewChannels();
	auto yellow = 0;
	auto red = 0;
	auto linked = 0;
	if (channel) {
		for (const auto &row : posts) {
			if (row.repeatIndex == observer->config().spam.yellowThreshold) {
				++yellow;
			} else if (row.repeatIndex >= observer->config().spam.threshold) {
				++red;
			}
			if (row.linkCount || row.buttonCount) {
				++linked;
			}
		}
	} else {
		for (const auto &row : texts) {
			if (row.repeatIndex == observer->config().spam.yellowThreshold) {
				++yellow;
			} else if (row.repeatIndex >= observer->config().spam.threshold) {
				++red;
			}
		}
	}
	const auto kpi = new QHBoxLayout();
	const auto addKpi = [&](const QString &name, const QString &value) {
		const auto card = new LightCard(bodyHost);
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
		addKpi(u"今日发言人"_q, QString::number(observer->previewSpeakers().size()));
		addKpi(u"今日总发言"_q, QString::number(texts.size()));
		addKpi(u"重复发言(2次)"_q, QString::number(yellow));
		addKpi(u"高频刷屏(≥3)"_q, QString::number(red));
	}
	bodyLayout->addLayout(kpi);
	bodyLayout->addWidget(new LightLabel(
		bodyHost,
		u"规则: "_q
			+ QString::number(observer->config().spam.yellowThreshold)
			+ u"黄/"_q
			+ QString::number(observer->config().spam.threshold)
			+ u"红"_q,
		QColor(0x47, 0x55, 0x69)));

	const auto tabs = new QHBoxLayout();
	const auto names = channel
		? std::array{ u"频道帖子记录"_q, u"链接与按钮汇总"_q, u"重复/高频"_q, u"补采今日"_q, u"日期切换"_q }
		: std::array{ u"发言明细"_q, u"发言人排行"_q, u"重复/高频"_q, u"补采今日"_q, u"日期切换"_q };
	for (auto i = 0; i != 5; ++i) {
		auto label = QString(names[i]);
		if (i == 4) {
			const auto parsed = QDate::fromString(
				QString::fromStdString(observer->config().selectedDate),
				u"yyyy-MM-dd"_q);
			label = (parsed.isValid() ? parsed.toString(u"MM.dd"_q) : u"日期"_q) + u"日 v"_q;
		}
		const auto tab = new LightPillButton(
			bodyHost,
			label,
			_tab == i ? PillKind::TabOn : PillKind::TabOff);
		tabs->addWidget(tab);
		connect(tab, &QAbstractButton::clicked, this, [=] {
			if (i == 3) {
				observer->backfillPeer(_peerId);
				return;
			}
			if (i == 4) {
				QMenu menu(this);
				auto dates = std::set<QString>();
				const auto today = QDate::currentDate();
				for (auto day = 0; day != 14; ++day) {
					dates.insert(today.addDays(-day).toString(u"yyyy-MM-dd"_q));
				}
				for (const auto &row : observer->data().texts) {
					dates.insert(QString::fromStdString(row.date));
				}
				for (const auto &row : observer->data().channels) {
					dates.insert(QString::fromStdString(row.date));
				}
				auto ordered = std::vector<QString>(dates.begin(), dates.end());
				std::sort(ordered.begin(), ordered.end(), std::greater<QString>());
				for (const auto &date : ordered) {
					const auto parsed = QDate::fromString(date, u"yyyy-MM-dd"_q);
					menu.addAction(
						parsed.isValid()
							? (parsed.toString(u"MM.dd"_q) + u"日"_q)
							: date,
						[=] { observer->setDate(date); });
				}
				menu.exec(tab->mapToGlobal(QPoint(0, tab->height())));
				return;
			}
			_tab = i;
			scheduleRebuild();
		});
	}
	bodyLayout->addLayout(tabs);
	if (_onlyUser) {
		const auto reset = new LightPillButton(bodyHost, u"只看此人 · 清除"_q, PillKind::RowOn);
		bodyLayout->addWidget(reset);
		connect(reset, &QAbstractButton::clicked, this, [=] {
			_onlyUser = 0;
			scheduleRebuild();
		});
	}

	const auto scroll = new QScrollArea(bodyHost);
	scroll->setWidgetResizable(true);
	scroll->setFrameShape(QFrame::NoFrame);
	MakeObserverTransparent(scroll);
	MakeObserverTransparent(scroll->viewport());
	const auto body = new QWidget(scroll);
	MakeObserverTransparent(body);
	const auto column = new QVBoxLayout(body);
	scroll->setWidget(body);
	MakeObserverTransparent(body);
	MakeObserverTransparent(scroll->viewport());
	bodyLayout->addWidget(scroll, 1);

	if (!channel && _tab == 1) {
		auto rank = 1;
		auto speakers = observer->previewSpeakers();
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
		struct LinkItem {
			int kind = 0;
			QString badge;
			QString text;
			QString url;
			int count = 0;
			int messageId = 0;
		};
		auto items = std::map<QString, LinkItem>();
		const auto classify = [](const QString &raw) {
			auto item = LinkItem();
			item.text = raw;
			item.url = raw;
			const auto open = raw.indexOf('(');
			const auto close = raw.lastIndexOf(')');
			if (open > 0 && close > open) {
				item.text = raw.left(open);
				item.url = raw.mid(open + 1, close - open - 1);
			}
			const auto lower = item.url.toLower();
			if (item.url.startsWith('@') || raw.startsWith('@')) {
				item.kind = 3;
				item.badge = u"@号"_q;
			} else if (lower.contains(u"bot"_q)) {
				item.kind = 2;
				item.badge = u"机器"_q;
			} else if (open > 0) {
				item.kind = 4;
				item.badge = u"按钮"_q;
			} else if (lower.contains(u"t.me/"_q)) {
				item.kind = 1;
				item.badge = lower.contains(u"joinchat"_q) || lower.contains(u"/+"_q)
					? u"群链"_q
					: u"频道"_q;
			} else {
				item.kind = 4;
				item.badge = u"外链"_q;
			}
			return item;
		};
		for (const auto &row : posts) {
			const auto parts = QString::fromStdString(row.extracted).split(u" | "_q, Qt::SkipEmptyParts);
			for (const auto &part : parts) {
				auto item = classify(part.trimmed());
				const auto key = item.url.isEmpty() ? item.text : item.url;
				auto &stored = items[key];
				if (!stored.count) {
					stored = item;
					stored.messageId = row.messageId;
				}
				++stored.count;
			}
		}
		auto counts = std::array<int, 5>{ int(items.size()), 0, 0, 0, 0 };
		for (const auto &[key, item] : items) {
			if (item.kind >= 1 && item.kind <= 4) {
				++counts[item.kind];
			}
		}
		const auto filters = new QHBoxLayout();
		const auto filterNames = std::array{
			u"全部("_q + QString::number(counts[0]) + ')',
			u"群/频道链("_q + QString::number(counts[1]) + ')',
			u"机器人("_q + QString::number(counts[2]) + ')',
			u"@用户名("_q + QString::number(counts[3]) + ')',
			u"按钮外链("_q + QString::number(counts[4]) + ')',
		};
		for (auto i = 0; i != 5; ++i) {
			const auto pill = new LightPillButton(
				body,
				filterNames[i],
				_linkKind == i ? PillKind::TabOn : PillKind::TabOff);
			filters->addWidget(pill);
			connect(pill, &QAbstractButton::clicked, this, [=] {
				_linkKind = i;
				scheduleRebuild();
			});
		}
		column->addLayout(filters);
		const auto search = MakeLightField(body, u"筛选链接 / 按钮文字 / @..."_q);
		search->setText(_linkFilter);
		column->addWidget(search);
		connect(search, &QLineEdit::editingFinished, this, [=] {
			_linkFilter = search->text();
			scheduleRebuild();
		});
		const auto copyAll = new LightPillButton(body, u"一键复制全部链接"_q, PillKind::Ghost);
		const auto exportLinks = new LightPillButton(body, u"导出链接表 (.xlsx)"_q, PillKind::Primary);
		column->addWidget(copyAll);
		column->addWidget(exportLinks);
		auto visible = QStringList();
		for (const auto &[key, item] : items) {
			if (_linkKind && item.kind != _linkKind) {
				continue;
			}
			if (!_linkFilter.isEmpty()
				&& !item.text.contains(_linkFilter, Qt::CaseInsensitive)
				&& !item.url.contains(_linkFilter, Qt::CaseInsensitive)) {
				continue;
			}
			visible.push_back(item.url.isEmpty() ? item.text : item.url);
			const auto line = new QWidget(body);
			MakeObserverTransparent(line);
			const auto rowLayout = new QHBoxLayout(line);
			rowLayout->setContentsMargins(0, 0, 0, 0);
			rowLayout->addWidget(new LightLabel(line, item.badge, QColor(0x1D, 0x4E, 0xD8), true));
			rowLayout->addWidget(new LightLabel(
				line,
				item.text + u"  "_q + item.url + u"  "_q + QString::number(item.count) + u"次"_q,
				QColor(0x0F, 0x17, 0x2A)), 1);
			const auto jump = new LightPillButton(line, u"跳原帖"_q, PillKind::Ghost);
			rowLayout->addWidget(jump);
			column->addWidget(line);
			connect(jump, &QAbstractButton::clicked, this, [=] {
				if (!_controller) {
					return;
				}
				const auto peer = _controller->session().data().peerLoaded(
					PeerId(PeerIdHelper(std::uint64_t(_peerId))));
				if (peer) {
					_controller->showPeerHistory(
						peer,
						Window::SectionShow::Way::ClearStack,
						MsgId(item.messageId));
				}
			});
		}
		connect(copyAll, &QAbstractButton::clicked, this, [=] {
			QGuiApplication::clipboard()->setText(visible.join('\n'));
		});
		connect(exportLinks, &QAbstractButton::clicked, this, [=] {
			observer->exportChannelLinks(_peerId);
		});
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
				row.repeatIndex >= observer->config().spam.threshold
					? PillKind::RowOn
					: PillKind::Row);
			column->addWidget(line);
			connect(line, &QAbstractButton::clicked, this, [=] {
				if (!_controller) {
					return;
				}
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
					if (!_controller) {
						return;
					}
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
					auto names = QStringList();
					const auto source = QString::fromStdString(row.title + " " + row.extracted);
					auto from = 0;
					while (true) {
						const auto at = source.indexOf('@', from);
						if (at < 0) {
							break;
						}
						auto end = at + 1;
						while (end < source.size()
							&& (source[end].isLetterOrNumber() || source[end] == '_')) {
							++end;
						}
						if (end > at + 1) {
							names.push_back(source.mid(at, end - at));
						}
						from = end;
					}
					QGuiApplication::clipboard()->setText(names.join('\n'));
				});
				menu.exec(QCursor::pos());
			});
		}
	} else {
		auto checks = std::make_shared<std::vector<QCheckBox*>>();
		if (_tab == 2) {
			const auto all = new QCheckBox(u"全选"_q, body);
			column->addWidget(all);
			const auto bulk = new LightPillButton(body, u"一键加入黑名单"_q, PillKind::Primary);
			column->addWidget(bulk);
			connect(all, &QCheckBox::toggled, this, [=](bool on) {
				for (const auto box : *checks) {
					box->setChecked(on);
				}
			});
			connect(bulk, &QAbstractButton::clicked, this, [=] {
				for (const auto box : *checks) {
					if (box->isChecked()) {
						observer->addBlacklist(
							box->property("userId").toLongLong(),
							box->property("userName").toString(),
							u"重复/高频"_q);
					}
				}
				scheduleRebuild();
			});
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
				if (!_controller) {
					return;
				}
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
					if (!_controller) {
						return;
					}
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
					if (!_controller) {
						return;
					}
					const auto peer = _controller->session().data().peerLoaded(
						PeerId(PeerIdHelper(std::uint64_t(_peerId))));
					if (peer) {
						_controller->showPeerHistory(peer, Window::SectionShow::Way::ClearStack, MsgId(row.messageId));
					}
				});
				menu.addAction(u"打开用户资料"_q, [=] {
					if (!_controller) {
						return;
					}
					if (const auto user = _controller->session().data().userLoaded(UserId(row.userId))) {
						_controller->showPeerInfo(user);
					}
				});
				menu.addAction(u"只看此人今日记录"_q, [=] {
					_onlyUser = row.userId;
					scheduleRebuild();
				});
				menu.addAction(u"复制用户 ID / 复制内容"_q, [=] {
					QGuiApplication::clipboard()->setText(
						QString::number(row.userId) + '\n' + QString::fromStdString(row.text));
				});
				menu.addAction(u"加入黑名单（不计入统计）"_q, [=] {
					observer->addBlacklist(
						row.userId,
						QString::fromStdString(row.displayName),
						QString::fromStdString(row.groupTitle));
				});
				menu.exec(QCursor::pos());
			});
			if (_tab == 2) {
				const auto box = new QCheckBox(body);
				box->setProperty("userId", qlonglong(row.userId));
				box->setProperty("userName", QString::fromStdString(row.displayName));
				checks->push_back(box);
				column->addWidget(box);
			}
		}
	}
	column->addStretch();
}

} // namespace Ayu::Observer
