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
#include "styles/style_observer.h"
#include "ui/painter.h"
#include "window/window_session_controller.h"

#include <algorithm>
#include <array>
#include <functional>
#include <map>
#include <set>
#include <vector>

#include <QtCore/QDate>
#include <QtCore/QPoint>
#include <QtGui/QClipboard>
#include <QtGui/QCursor>
#include <QtGui/QFontMetrics>
#include <QtGui/QGuiApplication>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainterPath>
#include <QtWidgets/QAbstractButton>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QDialog>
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

class FillButton final : public QAbstractButton {
public:
	FillButton(
		QWidget *parent,
		const QString &text,
		QColor fill,
		QColor hover,
		QColor ink = QColor(0xFF, 0xFF, 0xFF))
	: QAbstractButton(parent)
	, _fill(fill)
	, _hover(hover)
	, _ink(ink) {
		setText(text);
		setCursor(Qt::PointingHandCursor);
		setFixedHeight(28);
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		Painter p(this);
		PainterHighQualityEnabler hq(p);
		auto path = QPainterPath();
		path.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
		p.fillPath(path, underMouse() ? _hover : _fill);
		p.setPen(_ink);
		p.drawText(rect(), Qt::AlignCenter, text());
	}

private:
	QColor _fill;
	QColor _hover;
	QColor _ink;

};

class TableCard final : public QWidget {
public:
	explicit TableCard(QWidget *parent)
	: QWidget(parent) {
		setAutoFillBackground(false);
		setAttribute(Qt::WA_NoSystemBackground);
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		Painter p(this);
		PainterHighQualityEnabler hq(p);
		auto path = QPainterPath();
		path.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 12, 12);
		p.fillPath(path, QColor(0xFF, 0xFF, 0xFF));
		p.setPen(QPen(QColor(0xDC, 0xEB, 0xF5), 1.));
		p.drawPath(path);
	}

};

struct TableCell {
	QString text;
	int width = 0;
	QColor color = QColor(0x0F, 0x17, 0x2A);
	bool bold = false;
	bool pill = false;
	QColor pillFill;
	QColor pillText;
	int rank = 0;
};

class TableLine final : public Ui::RpWidget {
public:
	TableLine(QWidget *parent, std::vector<TableCell> cells, QColor fill, bool header)
	: RpWidget(parent)
	, _cells(std::move(cells))
	, _fill(fill)
	, _header(header) {
		setFixedHeight(header ? 32 : 36);
		MakeObserverTransparent(this);
	}

	void setCheck(QCheckBox *box) {
		_box = box;
		if (_box) {
			_box->setParent(this);
			_box->show();
		}
	}

	void setActivated(std::function<void()> callback) {
		_activated = std::move(callback);
	}

protected:
	void mouseReleaseEvent(QMouseEvent *e) override {
		if (_activated && e->button() == Qt::LeftButton && rect().contains(e->pos())) {
			_activated();
		}
		RpWidget::mouseReleaseEvent(e);
	}

	void resizeEvent(QResizeEvent *e) override {
		if (_box) {
			_box->setGeometry(8, 8, 20, 20);
		}
	}

	void paintEvent(QPaintEvent *e) override {
		Painter p(this);
		PainterHighQualityEnabler hq(p);
		p.fillRect(rect(), _fill);
		if (!_header) {
			p.setPen(QColor(0xF1, 0xF5, 0xF9));
			p.drawLine(0, height() - 1, width(), height() - 1);
		}
		auto x = _box ? 32 : 8;
		auto stretch = 0;
		auto fixed = x + 8;
		for (const auto &cell : _cells) {
			if (cell.width > 0) {
				fixed += cell.width;
			} else {
				++stretch;
			}
		}
		const auto extra = std::max(0, width() - fixed);
		const auto share = stretch ? (extra / stretch) : 0;
		for (const auto &cell : _cells) {
			const auto w = cell.width > 0 ? cell.width : share;
			const auto area = QRect(x, 0, w, height());
			if (cell.rank > 0) {
				const auto badge = QRect(x + 4, (height() - 20) / 2, 20, 20);
				p.setPen(Qt::NoPen);
				p.setBrush(cell.rank == 1
					? QColor(0xF5, 0x9E, 0x0B)
					: cell.rank == 2
					? QColor(0x94, 0xA3, 0xB8)
					: cell.rank == 3
					? QColor(0xD9, 0x77, 0x06)
					: QColor(0xCB, 0xD5, 0xE1));
				p.drawEllipse(badge);
				p.setPen(QColor(0xFF, 0xFF, 0xFF));
				p.drawText(badge, Qt::AlignCenter, cell.text);
			} else if (cell.pill) {
				const auto metrics = QFontMetrics(font());
				const auto pillWidth = std::min(w - 8, metrics.horizontalAdvance(cell.text) + 12);
				const auto pill = QRect(x + w - pillWidth - 4, (height() - 20) / 2, pillWidth, 20);
				auto path = QPainterPath();
				path.addRoundedRect(QRectF(pill), 8, 8);
				p.fillPath(path, cell.pillFill);
				p.setPen(cell.pillText);
				p.drawText(pill, Qt::AlignCenter, cell.text);
			} else {
				auto font = p.font();
				font.setBold(cell.bold || _header);
				p.setFont(font);
				p.setPen(_header ? QColor(0x64, 0x74, 0x8B) : cell.color);
				const auto text = QFontMetrics(font).elidedText(
					cell.text,
					Qt::ElideRight,
					std::max(0, w - 8));
				p.drawText(area.adjusted(4, 0, -4, 0), Qt::AlignVCenter | Qt::AlignLeft, text);
			}
			x += w;
		}
	}

private:
	std::vector<TableCell> _cells;
	QColor _fill;
	bool _header = false;
	QCheckBox *_box = nullptr;
	std::function<void()> _activated;

};

void ShowSpeakerMessages(
		QWidget *parent,
		not_null<Controller*> observer,
		std::int64_t peerId,
		std::int64_t userId,
		const QString &name,
		const QString &group,
		const QString &date) {
	auto rows = std::vector<TextRow>();
	for (const auto &row : observer->data().texts) {
		if (row.peerId == peerId
			&& row.userId == userId
			&& row.date == observer->config().selectedDate) {
			rows.push_back(row);
		}
	}
	const auto dialog = new LightDialog(parent ? parent->window() : nullptr);
	dialog->setAttribute(Qt::WA_DeleteOnClose);
	dialog->setWindowTitle(name + u" · 当日发言记录（"_q + QString::number(rows.size()) + u"条）"_q);
	dialog->resize(460, 520);
	PaintLightSurface(dialog, QColor(0xF8, 0xFA, 0xFC));
	const auto root = new QVBoxLayout(dialog);
	root->addWidget(new LightLabel(
		dialog,
		name + u" · 当日发言记录（"_q + QString::number(rows.size()) + u"条）"_q,
		QColor(0x0F, 0x17, 0x2A),
		true));
	root->addWidget(new LightLabel(
		dialog,
		u"用户 ID："_q + QString::number(userId) + u" · 群："_q + group + u" · "_q + date,
		QColor(0x64, 0x74, 0x8B)));
	const auto scroll = new QScrollArea(dialog);
	scroll->setWidgetResizable(true);
	scroll->setFrameShape(QFrame::NoFrame);
	const auto body = new QWidget(scroll);
	const auto column = new QVBoxLayout(body);
	auto all = QStringList();
	for (const auto &row : rows) {
		const auto card = new LightCard(body);
		const auto box = new QVBoxLayout(card);
		const auto top = new QHBoxLayout();
		top->addWidget(new LightLabel(card, QString::fromStdString(row.time), QColor(0x64, 0x74, 0x8B)));
		top->addStretch();
		const auto copy = new LightPillButton(card, u"复制"_q, PillKind::Ghost);
		top->addWidget(copy);
		box->addLayout(top);
		const auto text = QString::fromStdString(row.text);
		box->addWidget(new LightLabel(card, text, QColor(0x0F, 0x17, 0x2A)));
		column->addWidget(card);
		all.push_back(QString::fromStdString(row.time) + u"  "_q + text);
		QObject::connect(copy, &QAbstractButton::clicked, dialog, [=] {
			QGuiApplication::clipboard()->setText(text);
		});
	}
	column->addStretch();
	scroll->setWidget(body);
	root->addWidget(scroll, 1);
	const auto footer = new QHBoxLayout();
	const auto copyAll = new FillButton(dialog, u"复制全部消息"_q, QColor(0x25, 0x63, 0xEB), QColor(0x1D, 0x4E, 0xD8));
	const auto black = new FillButton(
		dialog,
		u"加入黑名单"_q,
		QColor(0xFE, 0xE2, 0xE2),
		QColor(0xFE, 0xCA, 0xCA),
		QColor(0xDC, 0x26, 0x26));
	const auto close = new LightPillButton(dialog, u"关闭"_q, PillKind::Ghost);
	footer->addWidget(copyAll);
	footer->addWidget(black);
	footer->addStretch();
	footer->addWidget(close);
	root->addLayout(footer);
	QObject::connect(copyAll, &QAbstractButton::clicked, dialog, [=] {
		QGuiApplication::clipboard()->setText(all.join('\n'));
	});
	QObject::connect(black, &QAbstractButton::clicked, dialog, [=] {
		observer->addBlacklist(userId, name, group);
		dialog->close();
	});
	QObject::connect(close, &QAbstractButton::clicked, dialog, [=] {
		dialog->close();
	});
	dialog->show();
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
	_checkedUsers.clear();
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
	_checkedUsers.clear();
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
		? std::vector<QString>{ u"频道帖子记录"_q, u"链接与按钮汇总"_q, u"重复/高频"_q, u"补采今日"_q, u"日期切换"_q }
		: std::vector<QString>{ u"发言人排行"_q, u"重复/高频"_q, u"补采今日"_q, u"日期切换"_q };
	const auto backfillIndex = channel ? 3 : 2;
	const auto dateIndex = channel ? 4 : 3;
	for (auto i = 0; i != int(names.size()); ++i) {
		auto label = names[i];
		if (i == dateIndex) {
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
			if (i == backfillIndex) {
				observer->backfillPeer(_peerId);
				return;
			}
			if (i == dateIndex) {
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
	tabs->addStretch();
	const auto exportButton = new FillButton(
		bodyHost,
		u"导出 .xlsx"_q,
		QColor(0x16, 0xA3, 0x4A),
		QColor(0x15, 0x80, 0x3D));
	exportButton->setFixedWidth(96);
	tabs->addWidget(exportButton);
	connect(exportButton, &QAbstractButton::clicked, this, [=] {
		if (observer->config().selectedPeerId != _peerId) {
			observer->selectPeer(_peerId);
		}
		const auto path = observer->exportExcel();
		live->showToast(path.isEmpty() ? u"导出失败"_q : (u"已导出 "_q + path));
		observer->openExportDir();
	});
	bodyLayout->addLayout(tabs);

	const auto card = new TableCard(bodyHost);
	const auto cardLayout = new QVBoxLayout(card);
	cardLayout->setContentsMargins(1, 1, 1, 1);
	cardLayout->setSpacing(0);
	const auto scroll = new QScrollArea(card);
	scroll->setWidgetResizable(true);
	scroll->setFrameShape(QFrame::NoFrame);
	MakeObserverTransparent(scroll);
	MakeObserverTransparent(scroll->viewport());
	const auto body = new QWidget(scroll);
	MakeObserverTransparent(body);
	const auto column = new QVBoxLayout(body);
	column->setContentsMargins(0, 0, 0, 0);
	column->setSpacing(0);
	scroll->setWidget(body);

	const auto jump = [=](std::int32_t messageId) {
		if (!_controller) {
			return;
		}
		const auto peer = _controller->session().data().peerLoaded(
			PeerId(PeerIdHelper(std::uint64_t(_peerId))));
		if (peer) {
			_controller->showPeerHistory(
				peer,
				Window::SectionShow::Way::ClearStack,
				MsgId(messageId));
		}
	};
	const auto speakerMenu = [=](
			std::int64_t userId,
			const QString &name,
			const QString &group,
			int count) {
		QMenu menu(this);
		menu.addAction(
			u"查看 TA 发的消息 ("_q + QString::number(count) + u"条)"_q,
			[=] {
				ShowSpeakerMessages(
					this,
					observer,
					_peerId,
					userId,
					name,
					group,
					QString::fromStdString(observer->config().selectedDate));
			});
		menu.addAction(u"复制用户 ID"_q, [=] {
			QGuiApplication::clipboard()->setText(QString::number(userId));
		});
		menu.addAction(u"复制发言人昵称"_q, [=] {
			QGuiApplication::clipboard()->setText(name);
		});
		menu.addAction(u"定位到群聊"_q, [=] {
			if (!_controller) {
				return;
			}
			const auto peer = _controller->session().data().peerLoaded(
				PeerId(PeerIdHelper(std::uint64_t(_peerId))));
			if (peer) {
				_controller->showPeerHistory(peer);
			}
		});
		menu.addAction(u"加入黑名单（不计入统计）"_q, [=] {
			observer->addBlacklist(userId, name, group);
		});
		menu.exec(QCursor::pos());
	};
	const auto tintFor = [&](int count) {
		if (count >= observer->config().spam.threshold) {
			return QColor(0xFE, 0xF2, 0xF2);
		} else if (count >= observer->config().spam.yellowThreshold) {
			return QColor(0xFF, 0xFB, 0xEB);
		}
		return QColor(0xFF, 0xFF, 0xFF);
	};
	const auto pillFor = [&](int count, TableCell &cell) {
		cell.pill = true;
		if (count >= observer->config().spam.threshold) {
			cell.pillFill = QColor(0xFE, 0xE2, 0xE2);
			cell.pillText = QColor(0xDC, 0x26, 0x26);
		} else if (count >= observer->config().spam.yellowThreshold) {
			cell.pillFill = QColor(0xFE, 0xF3, 0xC7);
			cell.pillText = QColor(0xD9, 0x77, 0x06);
		} else {
			cell.pillFill = QColor(0xF1, 0xF5, 0xF9);
			cell.pillText = QColor(0x47, 0x55, 0x69);
		}
	};

	if (!channel && _tab == 0) {
		cardLayout->addWidget(new TableLine(
			card,
			{
				TableCell{ u"排名"_q, 48 },
				TableCell{ u"发言人"_q, 0 },
				TableCell{ u"用户 ID"_q, 110 },
				TableCell{ u"发言次数"_q, 72 },
			},
			QColor(0xF8, 0xFA, 0xFC),
			true));
		auto rank = 1;
		auto speakers = observer->previewSpeakers();
		std::sort(speakers.begin(), speakers.end(), [](const SpeakerRow &a, const SpeakerRow &b) {
			return a.speakCount > b.speakCount;
		});
		for (const auto &row : speakers) {
			auto countCell = TableCell{ QString::number(row.speakCount) + u"次"_q, 72 };
			pillFor(row.speakCount, countCell);
			const auto line = new TableLine(
				body,
				{
					TableCell{ QString::number(rank), 48, QColor(0x0F, 0x17, 0x2A), false, false, {}, {}, rank },
					TableCell{ QString::fromStdString(row.displayName), 0, QColor(0x0F, 0x17, 0x2A), true },
					TableCell{ QString::number(row.userId), 110 },
					countCell,
				},
				tintFor(row.speakCount),
				false);
			++rank;
			column->addWidget(line);
			line->setCursor(Qt::PointingHandCursor);
			line->setContextMenuPolicy(Qt::CustomContextMenu);
			connect(line, &QWidget::customContextMenuRequested, this, [=] {
				speakerMenu(
					row.userId,
					QString::fromStdString(row.displayName),
					QString::fromStdString(row.groupTitle),
					row.speakCount);
			});
		}
	} else if (!channel && _tab == 1) {
		struct RepeatSpeaker {
			std::int64_t userId = 0;
			QString name;
			QString group;
			int count = 0;
		};
		auto grouped = std::map<std::int64_t, RepeatSpeaker>();
		for (const auto &row : texts) {
			if (row.repeatIndex < observer->config().spam.yellowThreshold) {
				continue;
			}
			auto &item = grouped[row.userId];
			item.userId = row.userId;
			item.name = QString::fromStdString(row.displayName);
			item.group = QString::fromStdString(row.groupTitle);
			++item.count;
		}
		auto speakers = std::vector<RepeatSpeaker>();
		for (const auto &[id, item] : grouped) {
			if (item.count >= 2) {
				speakers.push_back(item);
			}
		}
		std::sort(speakers.begin(), speakers.end(), [](const RepeatSpeaker &a, const RepeatSpeaker &b) {
			return a.count > b.count;
		});
		const auto bar = new LightCard(bodyHost);
		const auto barLayout = new QHBoxLayout(bar);
		const auto all = new QCheckBox(
			u"全选（共 "_q
				+ QString::number(speakers.size())
				+ u" 人，已勾 "_q
				+ QString::number(int(_checkedUsers.size()))
				+ u" 人）"_q,
			bar);
		const auto bulk = new FillButton(
			bar,
			u"一键加入黑名单 ("_q + QString::number(int(_checkedUsers.size())) + ')',
			QColor(0xDC, 0x26, 0x26),
			QColor(0xB9, 0x1C, 0x1C));
		barLayout->addWidget(all);
		barLayout->addStretch();
		barLayout->addWidget(bulk);
		bodyLayout->addWidget(bar);
		cardLayout->addWidget(new TableLine(
			card,
			{
				TableCell{ QString(), 32 },
				TableCell{ u"发言人"_q, 0 },
				TableCell{ u"用户 ID"_q, 110 },
				TableCell{ u"重复条数"_q, 80 },
			},
			QColor(0xF8, 0xFA, 0xFC),
			true));
		auto boxes = std::make_shared<std::vector<QCheckBox*>>();
		const auto refreshBar = [=] {
			all->setText(
				u"全选（共 "_q
					+ QString::number(speakers.size())
					+ u" 人，已勾 "_q
					+ QString::number(int(_checkedUsers.size()))
					+ u" 人）"_q);
			bulk->setText(
				u"一键加入黑名单 ("_q
					+ QString::number(int(_checkedUsers.size()))
					+ ')');
		};
		for (const auto &row : speakers) {
			auto countCell = TableCell{ u"重复 "_q + QString::number(row.count) + u" 条"_q, 80 };
			pillFor(row.count, countCell);
			const auto line = new TableLine(
				body,
				{
					TableCell{ QString(), 32 },
					TableCell{ row.name, 0, QColor(0x0F, 0x17, 0x2A), true },
					TableCell{ QString::number(row.userId), 110 },
					countCell,
				},
				tintFor(row.count),
				false);
			const auto box = new QCheckBox(line);
			box->setChecked(_checkedUsers.count(row.userId) > 0);
			line->setCheck(box);
			boxes->push_back(box);
			column->addWidget(line);
			connect(box, &QCheckBox::toggled, this, [=](bool on) {
				if (on) {
					_checkedUsers.insert(row.userId);
				} else {
					_checkedUsers.erase(row.userId);
				}
				refreshBar();
			});
			line->setContextMenuPolicy(Qt::CustomContextMenu);
			connect(line, &QWidget::customContextMenuRequested, this, [=] {
				speakerMenu(row.userId, row.name, row.group, row.count);
			});
		}
		connect(all, &QCheckBox::toggled, this, [=](bool on) {
			for (const auto box : *boxes) {
				box->setChecked(on);
			}
		});
		connect(bulk, &QAbstractButton::clicked, this, [=] {
			for (const auto &row : speakers) {
				if (_checkedUsers.count(row.userId)) {
					observer->addBlacklist(row.userId, row.name, u"重复/高频"_q);
				}
			}
			_checkedUsers.clear();
			scheduleRebuild();
		});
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
				bodyHost,
				filterNames[i],
				_linkKind == i ? PillKind::TabOn : PillKind::TabOff);
			filters->addWidget(pill);
			connect(pill, &QAbstractButton::clicked, this, [=] {
				_linkKind = i;
				scheduleRebuild();
			});
		}
		bodyLayout->addLayout(filters);
		const auto search = MakeLightField(bodyHost, u"筛选链接 / 按钮文字 / @..."_q);
		search->setText(_linkFilter);
		bodyLayout->addWidget(search);
		connect(search, &QLineEdit::editingFinished, this, [=] {
			_linkFilter = search->text();
			scheduleRebuild();
		});
		const auto actions = new QHBoxLayout();
		const auto copyAll = new LightPillButton(bodyHost, u"复制全部"_q, PillKind::Ghost);
		const auto exportLinks = new FillButton(
			bodyHost,
			u"导出 .xlsx"_q,
			QColor(0x16, 0xA3, 0x4A),
			QColor(0x15, 0x80, 0x3D));
		actions->addWidget(copyAll);
		actions->addStretch();
		actions->addWidget(exportLinks);
		bodyLayout->addLayout(actions);
		cardLayout->addWidget(new TableLine(
			card,
			{
				TableCell{ u"类型"_q, 56 },
				TableCell{ u"提取链接 / 按钮目标"_q, 0 },
				TableCell{ u"出现"_q, 56 },
			},
			QColor(0xF8, 0xFA, 0xFC),
			true));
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
			const auto line = new TableLine(
				body,
				{
					TableCell{ item.badge, 56, QColor(0x1D, 0x4E, 0xD8), true },
					TableCell{ item.url.isEmpty() ? item.text : item.url, 0 },
					TableCell{ QString::number(item.count), 56 },
				},
				QColor(0xFF, 0xFF, 0xFF),
				false);
			column->addWidget(line);
			line->setCursor(Qt::PointingHandCursor);
			line->setActivated([=] { jump(item.messageId); });
		}
		connect(copyAll, &QAbstractButton::clicked, this, [=] {
			QGuiApplication::clipboard()->setText(visible.join('\n'));
		});
		connect(exportLinks, &QAbstractButton::clicked, this, [=] {
			const auto path = observer->exportChannelLinks(_peerId);
			live->showToast(path.isEmpty() ? u"导出失败"_q : (u"已导出 "_q + path));
			observer->openExportDir();
		});
	} else if (channel) {
		cardLayout->addWidget(new TableLine(
			card,
			{
				TableCell{ u"时间"_q, 56 },
				TableCell{ u"帖子正文摘要"_q, 0 },
				TableCell{ u"浏览"_q, 52 },
				TableCell{ u"链接/标记"_q, 72 },
			},
			QColor(0xF8, 0xFA, 0xFC),
			true));
		for (const auto &row : posts) {
			if (_tab == 2 && !row.spam) {
				continue;
			}
			const auto line = new TableLine(
				body,
				{
					TableCell{ QString::fromStdString(row.time), 56 },
					TableCell{ QString::fromStdString(row.title), 0, QColor(0x0F, 0x17, 0x2A), true },
					TableCell{ ViewsText(row.views), 52 },
					TableCell{
						QString::number(row.linkCount)
							+ u"链·"_q
							+ QString::number(row.buttonCount)
							+ u"钮"_q,
						72 },
				},
				tintFor(row.repeatIndex),
				false);
			column->addWidget(line);
			line->setCursor(Qt::PointingHandCursor);
			line->setActivated([=] { jump(row.messageId); });
			line->setContextMenuPolicy(Qt::CustomContextMenu);
			connect(line, &QWidget::customContextMenuRequested, this, [=] {
				QMenu menu(this);
				menu.addAction(u"跳转到左侧该条原帖"_q, [=] { jump(row.messageId); });
				menu.addAction(u"拷贝帖子链接 (t.me/...)"_q, [=] {
					QGuiApplication::clipboard()->setText(QString::fromStdString(row.link));
				});
				menu.addAction(u"复制本帖正文内容"_q, [=] {
					QGuiApplication::clipboard()->setText(QString::fromStdString(row.title));
				});
				menu.addAction(u"复制本帖全部提取链接/按钮"_q, [=] {
					QGuiApplication::clipboard()->setText(QString::fromStdString(row.extracted));
				});
				menu.exec(QCursor::pos());
			});
		}
	}
	column->addStretch();
	cardLayout->addWidget(scroll, 1);
	bodyLayout->addWidget(card, 1);
}
} // namespace Ayu::Observer
