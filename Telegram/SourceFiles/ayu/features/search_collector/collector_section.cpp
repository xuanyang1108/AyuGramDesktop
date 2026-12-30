// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/search_collector/collector_section.h"

#include "ayu/features/search_collector/collector_export.h"
#include "ayu/features/search_collector/collector_service.h"
#include "ayu/features/account_cleaner/cleaner_panel.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "core/application.h"
#include "core/core_settings.h"
#include "core/file_utilities.h"
#include "data/data_user.h"
#include "ui/layers/layer_widget.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "ui/painter.h"
#include "window/section_memento.h"
#include "window/section_widget.h"
#include "styles/style_ayu_styles.h"
#include "window/main_window.h"
#include "window/window_controller.h"
#include "window/window_session_controller.h"

#include <QtCore/QDateTime>
#include <QtCore/QRegularExpression>

#include <optional>
#include <QtCore/QPointer>
#include <QtCore/QTimer>
#include <QtGui/QFontMetrics>
#include <QtGui/QImage>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>
#include <QtGui/QPixmap>
#include <QtWidgets/QGraphicsDropShadowEffect>
#include <QtGui/QTextCursor>
#include <QtGui/QWheelEvent>
#include <QtWidgets/QFileDialog>
#include <QtWidgets/QAbstractItemView>
#include <QtWidgets/QAbstractSpinBox>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QFrame>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QHeaderView>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QListWidget>
#include <QtWidgets/QMenu>
#include <QtWidgets/QPlainTextEdit>
#include <QtWidgets/QProgressBar>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QSizePolicy>
#include <QtWidgets/QSpinBox>
#include <QtWidgets/QStackedWidget>
#include <QtWidgets/QTableWidget>
#include <QtWidgets/QVBoxLayout>

namespace Ayu::SearchCollect {
namespace {

class Panel;
QPointer<Panel> ShownPanel;

constexpr auto kPageSize = 16;

[[nodiscard]] QString PanelStyle() {
	return QString::fromLatin1(
		"QWidget#collectRoot { background: transparent; color: #1c3328; }"
		"QFrame#card { background-color: rgba(255, 255, 255, 245); border: 1px solid rgba(25, 95, 115, 26); border-radius: 12px; }"
		"QWidget#moduleBar, QWidget#accountStrip { background-color: rgba(255, 255, 255, 245); border: 1px solid rgba(25, 95, 115, 26); border-radius: 12px; }"
		"QLabel#title { font-size: 16px; font-weight: 600; color: #1c3328; }"
		"QLabel#muted, QLabel#hint { color: #6d7f74; }"
		"QLabel#hint { font-size: 11px; }"
		"QLabel#step { color: #2e7d5a; }"
		"QPushButton#tab { background: #ffffff; border: 1px solid #d6e0da; border-radius: 8px; padding: 6px 8px; color: #1c3328; }"
		"QPushButton#tab:checked { background: #2e7d5a; color: white; border-color: #2e7d5a; }"
		"QPushButton#primary { background: #2e7d5a; color: white; border: none; border-radius: 8px; padding: 8px 12px; font-weight: 600; }"
		"QPushButton#primary:disabled { background: #9bb5a8; }"
		"QPushButton#ghost { background: #ffffff; color: #2e7d5a; border: 1px solid #d6e0da; border-radius: 8px; padding: 8px 12px; }"
		"QPushButton#danger { background: #ffffff; color: #b42318; border: 1px solid #e7c1bc; border-radius: 8px; padding: 8px 12px; }"
		"QPushButton#rowExport { background: #1f6e43; color: white; border: none; border-radius: 6px; padding: 2px 8px; font-weight: 600; }"
		"QPlainTextEdit, QLineEdit, QSpinBox, QComboBox { background: white; border: 1px solid #d6e0da; border-radius: 8px; padding: 4px; color: #1c3328; }"
		"QCheckBox { color: #1c3328; spacing: 6px; }"
		"QTableWidget { background: white; border: 1px solid #d6e0da; gridline-color: #e6eee8; }"
		"QHeaderView::section { background: #f4f8f6; color: #4e6358; border: none; padding: 6px; }"
		"QProgressBar { border: none; background: #d6e0da; border-radius: 5px; min-height: 10px; max-height: 10px; }"
		"QProgressBar::chunk { background: #2e7d5a; border-radius: 5px; }"
		"QLabel#badgeWork { background: #2e7d5a; color: white; border-radius: 8px; padding: 2px 6px; }"
		"QLabel#badgeWait { background: #e7f3ec; color: #2e7d5a; border-radius: 8px; padding: 2px 6px; }"
		"QLabel#badgeBad { background: #fde8e6; color: #b42318; border-radius: 8px; padding: 2px 6px; }"
		"QLabel#badgeOff { background: #eef2f0; color: #6d7f74; border-radius: 8px; padding: 2px 6px; }");
}

[[nodiscard]] QString BadgeName(AccountBadge badge) {
	switch (badge) {
	case AccountBadge::Working: return u"badgeWork"_q;
	case AccountBadge::Standby: return u"badgeWait"_q;
	case AccountBadge::Failed: return u"badgeBad"_q;
	case AccountBadge::Disabled:
	case AccountBadge::Offline: return u"badgeOff"_q;
	}
	return u"badgeOff"_q;
}

QFrame *MakeCard(QWidget *parent) {
	const auto card = new QFrame(parent);
	card->setObjectName(u"card"_q);
	return card;
}

struct ParsedBotInput {
	QString username;
	QString startParam;
};

[[nodiscard]] std::optional<ParsedBotInput> ParseBotInput(QString text) {
	text = text.trimmed();
	if (text.isEmpty()) {
		return std::nullopt;
	}
	auto startParam = QString();
	const auto marker = text.indexOf(u"?start="_q, 0, Qt::CaseInsensitive);
	if (marker >= 0) {
		startParam = text.mid(marker + 7);
		const auto amp = startParam.indexOf(u'&');
		if (amp >= 0) {
			startParam = startParam.left(amp);
		}
		text = text.left(marker);
	}
	while (text.endsWith(u'/')) {
		text.chop(1);
	}
	auto username = text;
	const auto slash = username.lastIndexOf(u'/');
	if (slash >= 0) {
		username = username.mid(slash + 1);
	}
	if (username.startsWith(u'@')) {
		username.remove(0, 1);
	}
	username = username.trimmed();
	if (username.isEmpty()
		|| username.contains(u' ')
		|| username.contains(u'.')) {
		return std::nullopt;
	}
	return ParsedBotInput{ username, startParam.trimmed() };
}

QLabel *MakeHint(QWidget *parent, const QString &text) {
	const auto label = new QLabel(text, parent);
	label->setObjectName(u"hint"_q);
	label->setWordWrap(true);
	return label;
}

class NoWheelSpinBox final : public QSpinBox {
public:
	explicit NoWheelSpinBox(QWidget *parent)
	: QSpinBox(parent) {
		setButtonSymbols(QAbstractSpinBox::NoButtons);
		setFocusPolicy(Qt::StrongFocus);
		setMinimumWidth(64);
		setMaximumWidth(120);
	}

protected:
	void wheelEvent(QWheelEvent *e) override {
		e->ignore();
	}

};

class NoWheelButton final : public QPushButton {
public:
	explicit NoWheelButton(QWidget *parent)
	: QPushButton(parent) {
	}

protected:
	void wheelEvent(QWheelEvent *e) override {
		e->ignore();
	}
};

[[nodiscard]] QColor AvatarFill(uint64 userId) {
	static const QColor colors[] = {
		QColor(0x2E, 0x7D, 0x5A),
		QColor(0x3B, 0x82, 0xC4),
		QColor(0x7C, 0x6B, 0xC4),
		QColor(0x2A, 0x9D, 0x8F),
		QColor(0xC4, 0x6B, 0x8A),
		QColor(0xD0, 0x7A, 0x3A),
		QColor(0x5B, 0x7C, 0x99),
		QColor(0x6B, 0x8F, 0x71),
	};
	return colors[userId % 8];
}

[[nodiscard]] QString StatusPillText(const QString &status) {
	return status.isEmpty() ? u"空闲"_q : status;
}

void StatusPillColors(const QString &status, QColor &bg, QColor &fg) {
	if (status == u"采集中"_q) {
		bg = QColor(0xE6, 0xF2, 0xFF);
		fg = QColor(0x1A, 0x73, 0xE8);
	} else if (status == u"已完成"_q) {
		bg = QColor(0xE6, 0xF6, 0xEC);
		fg = QColor(0x1E, 0x8E, 0x3E);
	} else if (status == u"跳验证"_q || status == u"已暂停"_q) {
		bg = QColor(0xFF, 0xF4, 0xE5);
		fg = QColor(0xB4, 0x53, 0x09);
	} else {
		bg = QColor(0xF0, 0xF3, 0xF5);
		fg = QColor(0x68, 0x79, 0x82);
	}
}

[[nodiscard]] PeerData *PeerForAccount(uint64 userId) {
	for (const auto account : Core::App().domain().orderedAccounts()) {
		if (account->sessionExists()
			&& account->session().userId().bare == userId) {
			return account->session().user();
		}
	}
	return nullptr;
}

void PaintAccountAvatar(
		QPainter &p,
		uint64 userId,
		const QString &name,
		const QRect &rect) {
	p.save();
	p.setRenderHint(QPainter::Antialiasing);
	QPainterPath clip;
	clip.addEllipse(rect);
	p.setClipPath(clip);
	if (const auto peer = PeerForAccount(userId)) {
		auto view = peer->createUserpicView();
		peer->paintUserpic(p, view, rect.x(), rect.y(), rect.width());
	} else {
		p.fillPath(clip, AvatarFill(userId));
		p.setPen(Qt::white);
		auto font = p.font();
		font.setBold(true);
		font.setPixelSize(std::max(11, rect.height() / 2));
		p.setFont(font);
		p.drawText(rect, Qt::AlignCenter, name.left(1).toUpper());
	}
	p.restore();
}

class AccountPickButton final : public QPushButton {
public:
	explicit AccountPickButton(QWidget *parent)
	: QPushButton(parent) {
		setCursor(Qt::PointingHandCursor);
		setFixedHeight(34);
		setMinimumWidth(168);
	}

	void setAccount(uint64 userId, const QString &name, const QString &status) {
		_userId = userId;
		_name = name;
		_status = StatusPillText(status);
		updateGeometry();
		update();
	}

	[[nodiscard]] QSize sizeHint() const override {
		const auto metrics = QFontMetrics(font());
		const auto nameWidth = std::min(140, metrics.horizontalAdvance(_name));
		return QSize(28 + 8 + nameWidth + 10 + 8 + metrics.horizontalAdvance(_status) + 18 + 24, 34);
	}

protected:
	void wheelEvent(QWheelEvent *e) override {
		e->ignore();
	}

	void paintEvent(QPaintEvent *) override {
		Painter p(this);
		p.setRenderHint(QPainter::Antialiasing);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(0xFF, 0xFF, 0xFF));
		p.drawRoundedRect(rect().adjusted(0, 0, -1, -1), 17, 17);
		p.setPen(QColor(0xD5, 0xE8, 0xEE));
		p.setBrush(Qt::NoBrush);
		p.drawRoundedRect(rect().adjusted(0, 0, -1, -1), 17, 17);
		PaintAccountAvatar(p, _userId, _name, QRect(6, 3, 28, 28));
		auto font = p.font();
		font.setPixelSize(13);
		font.setBold(true);
		p.setFont(font);
		p.setPen(QColor(0x1E, 0x2E, 0x35));
		const auto metrics = QFontMetrics(font);
		const auto name = metrics.elidedText(_name, Qt::ElideRight, 140);
		p.drawText(QRect(40, 0, metrics.horizontalAdvance(name) + 2, height()), Qt::AlignVCenter, name);
		QColor bg;
		QColor fg;
		StatusPillColors(_status, bg, fg);
		const auto statusWidth = metrics.horizontalAdvance(_status) + 16;
		const auto statusRect = QRect(44 + metrics.horizontalAdvance(name), 8, statusWidth, 18);
		p.setPen(Qt::NoPen);
		p.setBrush(bg);
		p.drawRoundedRect(statusRect, 9, 9);
		p.setBrush(fg);
		p.drawEllipse(QPoint(statusRect.left() + 8, statusRect.center().y()), 3, 3);
		font.setBold(false);
		font.setPixelSize(11);
		p.setFont(font);
		p.setPen(fg);
		p.drawText(statusRect.adjusted(14, 0, -4, 0), Qt::AlignVCenter, _status);
		p.setPen(QColor(0x7C, 0x92, 0x9B));
		p.drawText(QRect(width() - 18, 0, 14, height()), Qt::AlignCenter, u"▾"_q);
	}

private:
	uint64 _userId = 0;
	QString _name;
	QString _status = u"空闲"_q;
};

QSpinBox *MakeSpin(QWidget *parent, int value) {
	const auto box = new NoWheelSpinBox(parent);
	box->setRange(0, 999999);
	box->setValue(std::max(0, value));
	return box;
}

QScrollArea *MakeScroll(QWidget *parent) {
	const auto scroll = new QScrollArea(parent);
	scroll->setWidgetResizable(true);
	scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	scroll->setFrameShape(QFrame::NoFrame);
	scroll->setStyleSheet(u"QScrollArea { background: transparent; border: none; }"_q);
	scroll->setAttribute(Qt::WA_TranslucentBackground);
	scroll->viewport()->setAutoFillBackground(false);
	scroll->viewport()->setAttribute(Qt::WA_TranslucentBackground);
	return scroll;
}

class Panel final : public Window::SectionWidget {
public:
	Panel(
		QWidget *parent,
		not_null<Window::SessionController*> controller,
		int tab,
		bool wide,
		Window::Column column);
	~Panel();

	Dialogs::RowDescriptor activeChat() const override {
		return {};
	}
	bool showInternal(
		not_null<Window::SectionMemento*> memento,
		const Window::SectionShow &params) override;
	std::shared_ptr<Window::SectionMemento> createMemento() override;
	rpl::producer<> removeRequests() const override {
		return _remove.events();
	}
	bool floatPlayerHandleWheelEvent(QEvent *) override {
		return false;
	}
	QRect floatPlayerAvailableRect() override {
		return mapToGlobal(rect());
	}

	void showTab(int tab);
	void requestClose();
	void syncAccount();

protected:
	void resizeEvent(QResizeEvent *e) override;
	void paintEvent(QPaintEvent *e) override;

private:
	void build();
	QWidget *buildTask();
	QWidget *buildProgress();
	QWidget *buildResults();
	QWidget *buildSettings();
	void refresh();
	void refillTable();
	void refillAccounts();
	void refillBotChecks();
	void refillAccountStrip();
	void openAccountMenu();
	void showModule(int module);
	void syncCleanerSession();
	void refreshNotifyCard(bool fetch);
	void paintNotifyAvatar(const QString &path, const QString &name);
	[[nodiscard]] std::vector<CollectionRecord> filteredRecords() const;
	void exportRows(const std::vector<ResultRow> &rows, bool asXlsx, const QString &keyword);
	void showRecordMenu(const QPoint &pos);

	const Window::Column _column;
	int _tab = 0;
	int _module = 0;
	bool _wide = false;
	QWidget *_root = nullptr;
	QWidget *_collectBody = nullptr;
	QStackedWidget *_moduleStack = nullptr;
	QStackedWidget *_stack = nullptr;
	QPushButton *_moduleCollect = nullptr;
	QPushButton *_moduleClean = nullptr;
	QPushButton *_rescan = nullptr;
	Ayu::AccountCleaner::Panel *_cleaner = nullptr;
	QVector<QPushButton*> _tabs;
	QPlainTextEdit *_keywords = nullptr;
	QLabel *_accountChip = nullptr;
	QWidget *_accountStrip = nullptr;
	AccountPickButton *_accountPick = nullptr;
	QLabel *_accountSummary = nullptr;
	QPointer<QFrame> _accountPopup;
	QString _accountStripStamp;
	QPixmap _panelBackground;
	QSize _panelBackgroundSize;
	rpl::lifetime _accountWatch;
	QPushButton *_expand = nullptr;
	QLabel *_step = nullptr;
	QLabel *_headline = nullptr;
	QLabel *_detail = nullptr;
	QLabel *_accountLine = nullptr;
	QLabel *_collected = nullptr;
	QLabel *_kept = nullptr;
	QLabel *_types = nullptr;
	QLabel *_keptHint = nullptr;
	QLabel *_typesHint = nullptr;
	QLabel *_typesCaption = nullptr;
	QLabel *_exportHint = nullptr;
	QProgressBar *_bar = nullptr;
	QPlainTextEdit *_log = nullptr;
	QWidget *_botStates = nullptr;
	QVBoxLayout *_botStatesLayout = nullptr;
	QString _botStatesStamp;
	QLineEdit *_notifyToken = nullptr;
	QWidget *_notifyCard = nullptr;
	QLabel *_notifyAvatar = nullptr;
	QLabel *_notifyName = nullptr;
	QLabel *_notifyUser = nullptr;
	QLabel *_notifyBadge = nullptr;
	QLabel *_notifyEmpty = nullptr;
	QTableWidget *_table = nullptr;
	QLineEdit *_filterText = nullptr;
	QLabel *_pageLabel = nullptr;
	QWidget *_accountHost = nullptr;
	QVBoxLayout *_accountLayout = nullptr;
	QWidget *_botChecks = nullptr;
	QVBoxLayout *_botChecksLayout = nullptr;
	QString _botChecksStamp;
	int _resultPage = 0;
	int _tableStamp = -1;
	int _logCount = 0;
	rpl::event_stream<> _remove;

};

class Memento final : public Window::SectionMemento {
public:
	Memento(int tab, bool wide)
	: _tab(tab)
	, _wide(wide) {
	}

	object_ptr<Window::SectionWidget> createWidget(
			QWidget *parent,
			not_null<Window::SessionController*> controller,
			Window::Column column,
			const QRect &geometry) override {
		auto result = object_ptr<Panel>(
			parent,
			controller,
			_tab,
			_wide,
			column);
		result->setGeometry(geometry);
		return result;
	}

	int tab() const {
		return _tab;
	}

private:
	int _tab = 0;
	bool _wide = false;

};

Panel::Panel(
	QWidget *parent,
	not_null<Window::SessionController*> controller,
	int tab,
	bool wide,
	Window::Column column)
: SectionWidget(parent, controller)
, _column(column)
, _tab(tab)
, _wide(wide) {
	Service::Instance().rememberWindow(controller);
	Service::Instance().setKeepChatVisible(true);
	controller->window().sessionControllerChanges(
	) | rpl::on_next([=](Window::SessionController *next) {
		if (next) {
			RebindPanel(next);
		}
	}, lifetime());
	Core::App().domain().activeChanges(
	) | rpl::on_next([=](not_null<Main::Account*> account) {
		if (account->sessionExists()) {
			Service::Instance().selectAccount(
				account->session().userId().bare);
			_accountStripStamp.clear();
			_tableStamp = -1;
			refresh();
		}
	}, lifetime());
	const auto watchAccounts = [=] {
		_accountWatch.destroy();
		for (const auto account : Core::App().domain().orderedAccounts()) {
			account->sessionValue(
			) | rpl::on_next([=](Main::Session *session) {
				if (session && _root) {
					_accountStripStamp.clear();
					refresh();
				}
			}, _accountWatch);
		}
		if (_root) {
			_accountStripStamp.clear();
			refresh();
		}
	};
	Core::App().domain().accountsChanges(
	) | rpl::on_next(watchAccounts, lifetime());
	watchAccounts();
	build();
	ShownPanel = this;
	Service::Instance().updates(
	) | rpl::on_next([=] {
		refresh();
	}, lifetime());
	refresh();
	showTab(_tab);
}

Panel::~Panel() {
	if (ShownPanel == this) {
		ShownPanel = nullptr;
	}
}

void Panel::resizeEvent(QResizeEvent *e) {
	SectionWidget::resizeEvent(e);
	if (_root) {
		_root->setGeometry(rect());
	}
}

void Panel::paintEvent(QPaintEvent *e) {
	if (animatingShow()) {
		SectionWidget::paintEvent(e);
		return;
	}
	if (_panelBackground.isNull() || _panelBackgroundSize != size()) {
		static const auto source = QImage(u":/gui/art/ayu/admin_bg.jpg"_q);
		const auto scaled = source.scaled(
			size(),
			Qt::KeepAspectRatioByExpanding,
			Qt::SmoothTransformation);
		const auto x = std::max(0, (scaled.width() - width()) / 2);
		const auto y = std::max(0, (scaled.height() - height()) / 2);
		_panelBackground = QPixmap::fromImage(scaled.copy(
			x,
			y,
			std::min(width(), scaled.width()),
			std::min(height(), scaled.height())));
		_panelBackgroundSize = size();
	}
	Painter p(this);
	if (_panelBackground.isNull()) {
		p.fillRect(e->rect(), QColor(0xD7, 0xEE, 0xF2));
	} else {
		p.drawPixmap(0, 0, _panelBackground);
	}
}

void Panel::requestClose() {
	_remove.fire({});
}

void Panel::showTab(int tab) {
	_tab = std::clamp(tab, 0, 3);
	if (_stack) {
		_stack->setCurrentIndex(_tab);
	}
	for (auto i = 0; i < _tabs.size(); ++i) {
		_tabs[i]->setChecked(i == _tab);
	}
	if (_step) {
		const auto steps = QStringList{
			u"1 · 输入关键词，选择搜索机器人和结果类型"_q,
			u"2 · 自动搜索、翻页，并在需要时切换备用号"_q,
			u"3 · 搜索结果、群管理员与管理机器人"_q,
			u"4 · 机器人、间隔、账号池和通知频道"_q,
		};
		_step->setText(steps[_tab]);
	}
	if (_tab == 3) {
		refillAccounts();
		refreshNotifyCard(!Service::Instance().settings().notify.botToken.trimmed().isEmpty());
	}
}

bool Panel::showInternal(
		not_null<Window::SectionMemento*> memento,
		const Window::SectionShow &) {
	const auto current = dynamic_cast<Memento*>(memento.get());
	if (!current) {
		return false;
	}
	showTab(current->tab());
	return true;
}

std::shared_ptr<Window::SectionMemento> Panel::createMemento() {
	return std::make_shared<Memento>(_tab, _wide);
}

void Panel::build() {
	_root = new QWidget(this);
	_root->setObjectName(u"collectRoot"_q);
	_root->setStyleSheet(PanelStyle());
	_root->setAttribute(Qt::WA_StyledBackground, true);
	_root->setAttribute(Qt::WA_TranslucentBackground);
	_root->setAutoFillBackground(false);
	const auto layout = new QVBoxLayout(_root);
	layout->setContentsMargins(12, 10, 12, 10);
	layout->setSpacing(8);

	const auto headerHost = new QWidget(_root);
	headerHost->setObjectName(u"moduleBar"_q);
	const auto header = new QHBoxLayout(headerHost);
	header->setContentsMargins(8, 6, 8, 6);
	_moduleClean = new QPushButton(u"🧹 账号整理"_q, headerHost);
	_moduleCollect = new QPushButton(u"🔍 搜索采集"_q, headerHost);
	for (const auto button : { _moduleClean, _moduleCollect }) {
		button->setObjectName(u"tab"_q);
		button->setCheckable(true);
		button->setCursor(Qt::PointingHandCursor);
		header->addWidget(button);
	}
	_moduleCollect->connect(_moduleCollect, &QPushButton::clicked, this, [=](bool) {
		showModule(0);
	});
	_moduleClean->connect(_moduleClean, &QPushButton::clicked, this, [=](bool) {
		showModule(1);
	});
	header->addStretch(1);
	_accountChip = new QLabel(headerHost);
	_accountChip->setObjectName(u"muted"_q);
	_accountChip->hide();
	_rescan = new QPushButton(u"重新扫描"_q, headerHost);
	_rescan->setObjectName(u"ghost"_q);
	_rescan->connect(_rescan, &QPushButton::clicked, this, [=](bool) {
		if (_cleaner) {
			_cleaner->scanPreview();
		}
	});
	header->addWidget(_rescan);
	_expand = new QPushButton(u"放大"_q, _root);
	_expand->setObjectName(u"ghost"_q);
	_expand->connect(_expand, &QPushButton::clicked, this, [=](bool) {
		SetPanelExpanded(!PanelExpanded());
		_expand->setText(PanelExpanded() ? u"还原"_q : u"放大"_q);
		setFixedWidth(PanelPreferredWidth());
		controller()->window().widget()->recountGeometryConstraints();
	});
	header->addWidget(_expand);
	const auto close = new QPushButton(u"关闭"_q, _root);
	close->setObjectName(u"ghost"_q);
	close->connect(close, &QPushButton::clicked, this, [=](bool) {
		ClosePanel(controller());
	});
	header->addWidget(close);
	layout->addWidget(headerHost);

	_accountStrip = new QWidget(_root);
	_accountStrip->setObjectName(u"accountStrip"_q);
	const auto accountRow = new QHBoxLayout(_accountStrip);
	accountRow->setContentsMargins(8, 6, 8, 6);
	accountRow->setSpacing(8);
	_accountPick = new AccountPickButton(_accountStrip);
	_accountPick->setObjectName(u"accountPick"_q);
	_accountPick->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
	_accountPick->connect(_accountPick, &QPushButton::clicked, this, [=](bool) {
		openAccountMenu();
	});
	accountRow->addWidget(_accountPick, 0);
	_accountSummary = new QLabel(_accountStrip);
	_accountSummary->setObjectName(u"muted"_q);
	_accountSummary->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
	accountRow->addWidget(_accountSummary, 1);
	layout->addWidget(_accountStrip);

	_collectBody = new QWidget(_root);
	_collectBody->setAttribute(Qt::WA_TranslucentBackground);
	_collectBody->setAutoFillBackground(false);
	const auto collectLayout = new QVBoxLayout(_collectBody);
	collectLayout->setContentsMargins(0, 0, 0, 0);
	collectLayout->setSpacing(8);
	_step = new QLabel(_collectBody);
	_step->setObjectName(u"step"_q);
	_step->setWordWrap(true);
	collectLayout->addWidget(_step);

	const auto tabs = new QHBoxLayout();
	const auto names = QStringList{
		u"① 任务"_q,
		u"② 进度"_q,
		u"③ 结果"_q,
		u"④ 设置"_q,
	};
	for (auto i = 0; i < names.size(); ++i) {
		const auto button = new QPushButton(names[i], _collectBody);
		button->setObjectName(u"tab"_q);
		button->setCheckable(true);
		button->connect(button, &QPushButton::clicked, this, [=](bool) {
			showTab(i);
		});
		_tabs.push_back(button);
		tabs->addWidget(button);
	}
	collectLayout->addLayout(tabs);

	_stack = new QStackedWidget(_collectBody);
	_stack->setAttribute(Qt::WA_TranslucentBackground);
	_stack->setAutoFillBackground(false);
	_stack->addWidget(buildTask());
	_stack->addWidget(buildProgress());
	_stack->addWidget(buildResults());
	_stack->addWidget(buildSettings());
	collectLayout->addWidget(_stack, 1);
	_moduleStack = new QStackedWidget(_root);
	_moduleStack->setAttribute(Qt::WA_TranslucentBackground);
	_moduleStack->setAutoFillBackground(false);
	_moduleStack->addWidget(_collectBody);
	_cleaner = new Ayu::AccountCleaner::Panel(_moduleStack, &controller()->session());
	_moduleStack->addWidget(_cleaner);
	layout->addWidget(_moduleStack, 1);
	showModule(0);
}

void Panel::showModule(int module) {
	_module = module;
	if (_moduleCollect) {
		_moduleCollect->setChecked(module == 0);
	}
	if (_moduleClean) {
		_moduleClean->setChecked(module == 1);
	}
	if (_moduleStack) {
		_moduleStack->setCurrentIndex(module == 1 ? 1 : 0);
	}
	if (_rescan) {
		_rescan->setVisible(module == 1);
	}
}

void Panel::syncCleanerSession() {
	if (!_cleaner) {
		return;
	}
	const auto userId = Service::Instance().selectedAccount();
	for (const auto account : Core::App().domain().orderedAccounts()) {
		if (account->sessionExists()
			&& account->session().userId().bare == userId) {
			_cleaner->setSession(&account->session());
			return;
		}
	}
}

QWidget *Panel::buildTask() {
	const auto page = new QWidget();
	page->setAttribute(Qt::WA_TranslucentBackground);
	page->setAutoFillBackground(false);
	const auto scroll = MakeScroll(page);
	const auto host = new QWidget();
	host->setAttribute(Qt::WA_TranslucentBackground);
	host->setAutoFillBackground(false);
	const auto layout = new QVBoxLayout(host);
	layout->setContentsMargins(2, 2, 2, 2);
	layout->setSpacing(8);

	const auto keywordCard = MakeCard(host);
	const auto keywordLayout = new QVBoxLayout(keywordCard);
	keywordLayout->addWidget(new QLabel(u"关键词"_q, keywordCard));
	_keywords = new QPlainTextEdit(keywordCard);
	_keywords->setPlaceholderText(u"一行一个，按顺序搜索"_q);
	_keywords->setFixedHeight(88);
	keywordLayout->addWidget(_keywords);
	layout->addWidget(keywordCard);

	const auto typeCard = MakeCard(host);
	const auto typeLayout = new QVBoxLayout(typeCard);
	typeLayout->addWidget(new QLabel(u"结果类型"_q, typeCard));
	auto &settings = Service::Instance().settings();
	const auto typeGrid = new QGridLayout();
	const auto categories = AllCategories();
	for (auto i = 0; i < int(categories.size()); ++i) {
		const auto box = new QCheckBox(CategoryLabel(categories[i]), typeCard);
		box->setChecked(settings.categories[i]);
		box->connect(box, &QCheckBox::toggled, this, [=](bool checked) {
			Service::Instance().settings().categories[i] = checked;
			Service::Instance().saveSettings();
		});
		typeGrid->addWidget(box, i / 4, i % 4);
	}
	typeLayout->addLayout(typeGrid);
	const auto admins = new QCheckBox(
		u"采集群管理员与管理机器人"_q,
		typeCard);
	admins->setChecked(settings.collectAdmins);
	admins->connect(admins, &QCheckBox::toggled, this, [=](bool checked) {
		Service::Instance().settings().collectAdmins = checked;
		Service::Instance().saveSettings();
	});
	typeLayout->addWidget(admins);
	const auto autoPage = new QCheckBox(u"自动翻页"_q, typeCard);
	autoPage->setChecked(settings.autoPage);
	autoPage->connect(autoPage, &QCheckBox::toggled, this, [=](bool checked) {
		Service::Instance().settings().autoPage = checked;
		Service::Instance().saveSettings();
	});
	const auto dedupe = new QCheckBox(u"按链接去重"_q, typeCard);
	dedupe->setChecked(settings.dedupeByLink);
	dedupe->connect(dedupe, &QCheckBox::toggled, this, [=](bool checked) {
		Service::Instance().settings().dedupeByLink = checked;
		Service::Instance().saveSettings();
	});
	typeLayout->addWidget(autoPage);
	typeLayout->addWidget(dedupe);
	layout->addWidget(typeCard);

	const auto botCard = MakeCard(host);
	const auto botLayout = new QVBoxLayout(botCard);
	botLayout->addWidget(new QLabel(u"搜索机器人"_q, botCard));
	_botChecks = new QWidget(botCard);
	_botChecksLayout = new QVBoxLayout(_botChecks);
	_botChecksLayout->setContentsMargins(0, 0, 0, 0);
	botLayout->addWidget(_botChecks);
	layout->addWidget(botCard);
	refillBotChecks();

	const auto start = new QPushButton(u"开始搜索"_q, host);
	start->setObjectName(u"primary"_q);
	start->connect(start, &QPushButton::clicked, this, [=](bool) {
		Service::Instance().start(controller(), _keywords->toPlainText());
		showTab(1);
	});
	layout->addWidget(start);
	layout->addStretch(1);
	scroll->setWidget(host);
	const auto outer = new QVBoxLayout(page);
	outer->setContentsMargins(0, 0, 0, 0);
	outer->addWidget(scroll);
	return page;
}

QWidget *Panel::buildProgress() {
	const auto page = new QWidget();
	page->setAttribute(Qt::WA_TranslucentBackground);
	page->setAutoFillBackground(false);
	const auto scroll = MakeScroll(page);
	const auto host = new QWidget();
	host->setAttribute(Qt::WA_TranslucentBackground);
	host->setAutoFillBackground(false);
	const auto layout = new QVBoxLayout(host);
	layout->setContentsMargins(2, 2, 2, 2);
	layout->setSpacing(8);

	const auto status = MakeCard(host);
	const auto statusLayout = new QVBoxLayout(status);
	_headline = new QLabel(status);
	_headline->setWordWrap(true);
	_detail = new QLabel(status);
	_detail->setObjectName(u"muted"_q);
	_detail->setWordWrap(true);
	_accountLine = new QLabel(status);
	_accountLine->setWordWrap(true);
	_bar = new QProgressBar(status);
	_bar->setTextVisible(false);
	statusLayout->addWidget(_headline);
	statusLayout->addWidget(_detail);
	statusLayout->addWidget(_accountLine);
	statusLayout->addWidget(_bar);
	layout->addWidget(status);

	const auto counts = new QHBoxLayout();
	const auto addCount = [&](QLabel **label, QLabel **captionOut, const QString &name) {
		const auto card = MakeCard(host);
		const auto inner = new QVBoxLayout(card);
		const auto caption = new QLabel(name, card);
		caption->setObjectName(u"muted"_q);
		if (captionOut) {
			*captionOut = caption;
		}
		*label = new QLabel(u"0"_q, card);
		inner->addWidget(caption);
		inner->addWidget(*label);
		counts->addWidget(card);
		return inner;
	};
	addCount(&_collected, nullptr, u"已采集 群/频道"_q);
	const auto keptInner = addCount(&_kept, nullptr, u"去重去除 群/频道"_q);
	_keptHint = new QLabel(keptInner->parentWidget());
	_keptHint->setObjectName(u"muted"_q);
	_keptHint->hide();
	keptInner->addWidget(_keptHint);
	const auto typesInner = addCount(&_types, &_typesCaption, u"最终结果 群/频道"_q);
	_typesHint = new QLabel(typesInner->parentWidget());
	_typesHint->setObjectName(u"muted"_q);
	_typesHint->hide();
	typesInner->addWidget(_typesHint);
	layout->addLayout(counts);

	const auto logCard = MakeCard(host);
	const auto logLayout = new QVBoxLayout(logCard);
	logLayout->addWidget(new QLabel(u"实时采集日志"_q, logCard));
	_log = new QPlainTextEdit(logCard);
	_log->setReadOnly(true);
	_log->setFixedHeight(140);
	logLayout->addWidget(_log);
	layout->addWidget(logCard);

	const auto bots = MakeCard(host);
	const auto botsLayout = new QVBoxLayout(bots);
	botsLayout->addWidget(new QLabel(u"各机器人状态"_q, bots));
	_botStates = new QWidget(bots);
	_botStatesLayout = new QVBoxLayout(_botStates);
	_botStatesLayout->setContentsMargins(0, 0, 0, 0);
	_botStatesLayout->setSpacing(4);
	botsLayout->addWidget(_botStates);
	layout->addWidget(bots);

	const auto actions = new QHBoxLayout();
	const auto pause = new QPushButton(u"暂停 / 继续"_q, host);
	pause->setObjectName(u"ghost"_q);
	pause->connect(pause, &QPushButton::clicked, this, [=](bool) {
		auto &service = Service::Instance();
		if (!service.running()) {
			return;
		} else if (service.progress().paused) {
			service.resume();
		} else {
			service.pause();
		}
	});
	const auto stop = new QPushButton(u"停止"_q, host);
	stop->setObjectName(u"danger"_q);
	stop->connect(stop, &QPushButton::clicked, this, [=](bool) {
		Service::Instance().stop();
	});
	const auto results = new QPushButton(u"查看结果"_q, host);
	results->setObjectName(u"primary"_q);
	results->connect(results, &QPushButton::clicked, this, [=](bool) {
		showTab(2);
	});
	actions->addWidget(pause);
	actions->addWidget(stop);
	actions->addWidget(results);
	layout->addLayout(actions);
	layout->addStretch(1);
	scroll->setWidget(host);
	const auto outer = new QVBoxLayout(page);
	outer->setContentsMargins(0, 0, 0, 0);
	outer->addWidget(scroll);
	return page;
}

std::vector<CollectionRecord> Panel::filteredRecords() const {
	auto records = std::vector<CollectionRecord>();
	const auto text = _filterText
		? _filterText->text().trimmed().toLower()
		: QString();
	for (const auto &record : Service::Instance().keywordRecords()) {
		if (!text.isEmpty()
			&& !record.keywords.toLower().contains(text)
			&& !record.bots.toLower().contains(text)) {
			continue;
		}
		records.push_back(record);
	}
	return records;
}

void Panel::exportRows(
		const std::vector<ResultRow> &rows,
		bool asXlsx,
		const QString &keyword) {
	const auto name = ExportFileName(
		rows,
		keyword,
		asXlsx ? u".xlsx"_q : u".csv"_q,
		Service::Instance().exportAccountName(),
		keyword.trimmed().isEmpty()
			? 0
			: int(Service::Instance().skipsForKeyword(keyword).size()));
	FileDialog::GetWritePath(
		this,
		asXlsx ? u"导出 Excel"_q : u"导出 CSV"_q,
		asXlsx ? u"Excel (*.xlsx)"_q : u"CSV (*.csv)"_q,
		name,
		[=](QString &&path) {
			if (path.isEmpty()) {
				return;
			}
			const auto bytes = asXlsx
				? BuildXlsx(
					rows,
					0,
					false,
					Service::Instance().skipsForKeyword(keyword))
				: BuildCsv(rows);
			if (!WriteExportFile(path, bytes)) {
				return;
			}
		});
}

void Panel::showRecordMenu(const QPoint &pos) {
	if (!_table) {
		return;
	}
	const auto row = _table->rowAt(pos.y());
	if (row < 0) {
		return;
	}
	_table->selectRow(row);
	const auto item = _table->item(row, 0);
	const auto keyword = item ? item->data(Qt::UserRole).toString() : QString();
	if (keyword.isEmpty()) {
		return;
	}
	auto menu = QMenu(this);
	menu.addAction(u"导出 Excel"_q, this, [=] {
		exportRows(
			Service::Instance().resultsForKeyword(keyword),
			true,
			keyword);
	});
	menu.addAction(u"导出 CSV"_q, this, [=] {
		exportRows(
			Service::Instance().resultsForKeyword(keyword),
			false,
			keyword);
	});
	menu.addAction(u"删除该记录"_q, this, [=] {
		Service::Instance().deleteKeyword(keyword);
	});
	menu.exec(_table->viewport()->mapToGlobal(pos));
}

void Panel::refillTable() {
	if (!_table) {
		return;
	}
	const auto selected = (_table->currentRow() >= 0 && _table->item(_table->currentRow(), 0))
		? _table->item(_table->currentRow(), 0)->data(Qt::UserRole).toString()
		: QString();
	const auto records = filteredRecords();
	const auto pages = std::max(
		1,
		(int(records.size()) + kPageSize - 1) / kPageSize);
	_resultPage = std::clamp(_resultPage, 0, pages - 1);
	_table->setRowCount(0);
	const auto begin = _resultPage * kPageSize;
	const auto end = std::min(int(records.size()), begin + kPageSize);
	for (auto i = begin; i < end; ++i) {
		const auto &record = records[i];
		const auto index = _table->rowCount();
		_table->insertRow(index);
		_table->setRowHeight(index, st::collectRecordRowHeight);
		const auto when = QDateTime::fromSecsSinceEpoch(record.startedAt)
			.toLocalTime()
			.toString(u"MM-dd HH:mm"_q);
		const auto time = new QTableWidgetItem(when);
		time->setData(Qt::UserRole, record.keywords);
		time->setToolTip(record.status);
		_table->setItem(index, 0, time);
		const auto updated = record.status.contains(u"更新"_q);
		const auto badge = new QLabel(record.status, _table);
		badge->setAlignment(Qt::AlignCenter);
		badge->setWordWrap(true);
		if (record.allSkipped) {
			badge->setStyleSheet(
				u"background:#FDE8D0; color:#9A3412; border-radius:8px; padding:2px 6px;"_q);
		} else if (record.skipCount > 0) {
			badge->setStyleSheet(
				u"background:#FFF6E8; color:#B45309; border-radius:8px; padding:2px 6px;"_q);
		} else {
			badge->setStyleSheet(updated
				? u"background:#E8F5EE; color:#1A7A4A; border-radius:8px; padding:2px 6px;"_q
				: u"background:#EBF2FC; color:#2663C4; border-radius:8px; padding:2px 6px;"_q);
		}
		if (!record.skipDetail.isEmpty()) {
			badge->setToolTip(record.skipDetail);
		}
		_table->setCellWidget(index, 1, badge);
		const auto keywords = new QTableWidgetItem(record.keywords);
		keywords->setToolTip(record.skipDetail.isEmpty()
			? record.keywords
			: record.skipDetail);
		_table->setItem(index, 2, keywords);
		const auto bots = new QTableWidgetItem(record.bots);
		bots->setToolTip(record.bots);
		_table->setItem(index, 3, bots);
		const auto groups = new QTableWidgetItem(
			QString::number(record.groupCount));
		groups->setTextAlignment(Qt::AlignCenter);
		_table->setItem(index, 4, groups);
		const auto channels = new QTableWidgetItem(
			QString::number(record.channelCount));
		channels->setTextAlignment(Qt::AlignCenter);
		_table->setItem(index, 5, channels);
		const auto host = new QWidget(_table);
		const auto rowLayout = new QHBoxLayout(host);
		rowLayout->setContentsMargins(4, 4, 4, 4);
		const auto exportButton = new QPushButton(u"导出"_q, host);
		exportButton->setObjectName(u"rowExport"_q);
		exportButton->setFixedHeight(st::collectRecordExportHeight);
		const auto keyword = record.keywords;
		exportButton->connect(exportButton, &QPushButton::clicked, this, [=](bool) {
			exportRows(
				Service::Instance().resultsForKeyword(keyword),
				true,
				keyword);
		});
		rowLayout->addWidget(exportButton);
		_table->setCellWidget(index, 6, host);
		if (record.keywords == selected) {
			_table->selectRow(index);
		}
	}
	if (_pageLabel) {
		_pageLabel->setText(u"%1 / %2 · 共 %3 条记录"_q
			.arg(_resultPage + 1)
			.arg(pages)
			.arg(records.size()));
	}
}

QWidget *Panel::buildResults() {
	const auto page = new QWidget();
	page->setAttribute(Qt::WA_TranslucentBackground);
	page->setAutoFillBackground(false);
	const auto layout = new QVBoxLayout(page);
	layout->setContentsMargins(2, 2, 2, 2);
	layout->setSpacing(8);
	const auto filters = new QHBoxLayout();
	_filterText = new QLineEdit(page);
	_filterText->setPlaceholderText(u"搜索关键词或来源..."_q);
	_filterText->setMinimumWidth(0);
	QObject::connect(_filterText, &QLineEdit::textChanged, this, [=](const QString &) {
		_resultPage = 0;
		_tableStamp = -1;
		refillTable();
	});
	filters->addWidget(_filterText, 1);
	layout->addLayout(filters);

	const auto actions = new QHBoxLayout();
	const auto excel = new QPushButton(u"导出全部 Excel"_q, page);
	excel->setObjectName(u"primary"_q);
	excel->connect(excel, &QPushButton::clicked, this, [=](bool) {
		exportRows(Service::Instance().results(), true, QString());
	});
	const auto clear = new QPushButton(u"清空记录"_q, page);
	clear->setObjectName(u"danger"_q);
	clear->connect(clear, &QPushButton::clicked, this, [=](bool) {
		Service::Instance().clearResults();
	});
	const auto folder = new QPushButton(u"导出文件夹"_q, page);
	folder->setObjectName(u"ghost"_q);
	folder->connect(folder, &QPushButton::clicked, this, [=](bool) {
		const auto path = QFileDialog::getExistingDirectory(
			this,
			u"选择自动保存目录"_q,
			Service::Instance().settings().exportDir);
		if (path.isEmpty()) {
			return;
		}
		Service::Instance().setExportDir(path);
		refresh();
	});
	actions->addWidget(excel, 1);
	actions->addWidget(folder, 1);
	actions->addWidget(clear, 1);
	layout->addLayout(actions);
	_exportHint = new QLabel(page);
	_exportHint->setObjectName(u"hint"_q);
	_exportHint->setWordWrap(true);
	layout->addWidget(_exportHint);

	_table = new QTableWidget(page);
	_table->setColumnCount(7);
	_table->setHorizontalHeaderLabels({
		u"时间"_q,
		u"状态"_q,
		u"关键词"_q,
		u"来源"_q,
		u"群"_q,
		u"频道"_q,
		u"导出"_q,
	});
	_table->horizontalHeader()->setStretchLastSection(false);
	_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Fixed);
	_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
	_table->setColumnWidth(0, st::collectRecordTimeWidth);
	_table->setColumnWidth(1, st::collectRecordStatusWidth);
	_table->setColumnWidth(3, st::collectRecordSourceWidth);
	_table->setColumnWidth(4, st::collectRecordGroupWidth);
	_table->setColumnWidth(5, st::collectRecordChannelWidth);
	_table->setColumnWidth(6, st::collectRecordExportWidth);
	_table->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	_table->setContextMenuPolicy(Qt::CustomContextMenu);
	_table->connect(
		_table,
		&QTableWidget::customContextMenuRequested,
		this,
		[=](const QPoint &pos) { showRecordMenu(pos); });
	_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
	_table->setSelectionBehavior(QAbstractItemView::SelectRows);
	_table->verticalHeader()->setVisible(false);
	layout->addWidget(_table, 1);

	const auto pager = new QHBoxLayout();
	const auto prev = new QPushButton(u"上一页"_q, page);
	prev->setObjectName(u"ghost"_q);
	const auto next = new QPushButton(u"下一页"_q, page);
	next->setObjectName(u"ghost"_q);
	_pageLabel = new QLabel(page);
	prev->connect(prev, &QPushButton::clicked, this, [=](bool) {
		--_resultPage;
		refillTable();
	});
	next->connect(next, &QPushButton::clicked, this, [=](bool) {
		++_resultPage;
		refillTable();
	});
	pager->addStretch(1);
	pager->addWidget(prev);
	pager->addWidget(_pageLabel);
	pager->addWidget(next);
	layout->addLayout(pager);
	return page;
}

void Panel::refillAccounts() {
	if (!_accountLayout) {
		return;
	}
	while (auto *item = _accountLayout->takeAt(0)) {
		if (auto *widget = item->widget()) {
			widget->deleteLater();
		}
		delete item;
	}
	auto &service = Service::Instance();
	for (const auto &row : service.accountRows()) {
		const auto line = new QWidget(_accountHost);
		const auto layout = new QHBoxLayout(line);
		layout->setContentsMargins(0, 0, 0, 0);
		auto caption = row.name;
		if (!row.username.isEmpty()) {
			caption += u" @"_q + row.username;
		}
		caption += u" · "_q + QString::number(row.userId);
		const auto name = new QLabel(caption, line);
		name->setMinimumWidth(0);
		name->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
		name->setToolTip(caption);
		layout->addWidget(name, 1);
		const auto badge = new QLabel(BadgeLabel(row.badge), line);
		badge->setObjectName(BadgeName(row.badge));
		layout->addWidget(badge);
		const auto working = new QPushButton(u"设为工作号"_q, line);
		working->setObjectName(u"ghost"_q);
		working->setEnabled(!row.working);
		working->connect(working, &QPushButton::clicked, this, [=](bool) {
			Service::Instance().setWorkingAccount(row.userId);
			QTimer::singleShot(0, this, [=] { refillAccounts(); });
		});
		layout->addWidget(working);
		if (!row.working) {
			const auto backup = new QCheckBox(u"备用"_q, line);
			backup->setChecked(row.backup);
			backup->connect(backup, &QCheckBox::toggled, this, [=](bool checked) {
				Service::Instance().setBackupEnabled(row.userId, checked);
				QTimer::singleShot(0, this, [=] { refillAccounts(); });
			});
			layout->addWidget(backup);
			const auto up = new QPushButton(u"↑"_q, line);
			up->setObjectName(u"ghost"_q);
			up->setFixedWidth(26);
			up->setStyleSheet(u"padding: 2px;"_q);
			up->connect(up, &QPushButton::clicked, this, [=](bool) {
				Service::Instance().moveBackup(row.userId, -1);
				QTimer::singleShot(0, this, [=] { refillAccounts(); });
			});
			const auto down = new QPushButton(u"↓"_q, line);
			down->setObjectName(u"ghost"_q);
			down->setFixedWidth(26);
			down->setStyleSheet(u"padding: 2px;"_q);
			down->connect(down, &QPushButton::clicked, this, [=](bool) {
				Service::Instance().moveBackup(row.userId, 1);
				QTimer::singleShot(0, this, [=] { refillAccounts(); });
			});
			layout->addWidget(up);
			layout->addWidget(down);
		}
		if (row.badge == AccountBadge::Failed) {
			const auto clear = new QPushButton(u"恢复"_q, line);
			clear->setObjectName(u"ghost"_q);
			clear->connect(clear, &QPushButton::clicked, this, [=](bool) {
				Service::Instance().clearAccountFailure(row.userId);
				QTimer::singleShot(0, this, [=] { refillAccounts(); });
			});
			layout->addWidget(clear);
		}
		_accountLayout->addWidget(line);
	}
}

QWidget *Panel::buildSettings() {
	const auto page = new QWidget();
	page->setAttribute(Qt::WA_TranslucentBackground);
	page->setAutoFillBackground(false);
	const auto scroll = MakeScroll(page);
	const auto host = new QWidget();
	host->setAttribute(Qt::WA_TranslucentBackground);
	host->setAutoFillBackground(false);
	const auto layout = new QVBoxLayout(host);
	layout->setContentsMargins(2, 2, 2, 2);
	layout->setSpacing(8);
	auto &settings = Service::Instance().settings();

	const auto timing = MakeCard(host);
	const auto timingLayout = new QVBoxLayout(timing);
	timingLayout->addWidget(new QLabel(u"间隔与页数（可随意填写）"_q, timing));
	const auto addRange = [&](
			const QString &title,
			const QString &hint,
			int *minValue,
			int *maxValue) {
		timingLayout->addWidget(new QLabel(title, timing));
		const auto row = new QHBoxLayout();
		const auto minBox = MakeSpin(timing, *minValue);
		const auto maxBox = MakeSpin(timing, *maxValue);
		row->addWidget(new QLabel(u"最小秒"_q, timing));
		row->addWidget(minBox);
		row->addWidget(new QLabel(u"最大秒"_q, timing));
		row->addWidget(maxBox);
		row->addStretch(1);
		timingLayout->addLayout(row);
		timingLayout->addWidget(MakeHint(timing, hint));
		const auto save = [=] {
			*minValue = minBox->value();
			*maxValue = maxBox->value();
			Service::Instance().saveSettings();
		};
		QObject::connect(
			minBox,
			qOverload<int>(&QSpinBox::valueChanged),
			this,
			[=](int) { save(); });
		QObject::connect(
			maxBox,
			qOverload<int>(&QSpinBox::valueChanged),
			this,
			[=](int) { save(); });
	};
	addRange(
		u"翻页间隔"_q,
		u"建议 3–6 秒，过短可能增加风控风险，具体时间由你决定"_q,
		&settings.pageDelayMin,
		&settings.pageDelayMax);
	addRange(
		u"切换分类 / 机器人间隔"_q,
		u"建议 8–15 秒，过短可能增加风控风险，具体时间由你决定"_q,
		&settings.switchDelayMin,
		&settings.switchDelayMax);
	addRange(
		u"管理员 / 管理机器人请求间隔"_q,
		u"建议 2–5 秒，过短可能增加风控风险，具体时间由你决定"_q,
		&settings.adminDelayMin,
		&settings.adminDelayMax);
	timingLayout->addWidget(new QLabel(u"每个分类最多页数"_q, timing));
	const auto pages = MakeSpin(timing, settings.maxPages);
	timingLayout->addWidget(pages);
	timingLayout->addWidget(MakeHint(
		timing,
		u"建议 10 页。填 0 时只保留第一页，不再点击下一页"_q));
	QObject::connect(
		pages,
		qOverload<int>(&QSpinBox::valueChanged),
		this,
		[=](int value) {
		Service::Instance().settings().maxPages = value;
		Service::Instance().saveSettings();
	});
	timingLayout->addWidget(new QLabel(u"FLOOD_WAIT 自动切号阈值（秒）"_q, timing));
	const auto flood = MakeSpin(
		timing,
		settings.accounts.floodFailoverSeconds);
	timingLayout->addWidget(flood);
	timingLayout->addWidget(MakeHint(
		timing,
		u"建议 60 秒。等待超过该秒数就切换备用号；填 0 表示一遇到频控就切号。不会限制你能填的数字"_q));
	QObject::connect(
		flood,
		qOverload<int>(&QSpinBox::valueChanged),
		this,
		[=](int value) {
		Service::Instance().settings().accounts.floodFailoverSeconds = value;
		Service::Instance().saveSettings();
	});
	const auto respect = new QCheckBox(
		u"短于阈值的 FLOOD_WAIT 先等待再继续"_q,
		timing);
	respect->setChecked(settings.respectFloodWait);
	respect->connect(respect, &QCheckBox::toggled, this, [=](bool checked) {
		Service::Instance().settings().respectFloodWait = checked;
		Service::Instance().saveSettings();
	});
	const auto clickNext = new QCheckBox(u"通过点击「下一页」翻页"_q, timing);
	clickNext->setChecked(settings.clickNext);
	clickNext->connect(clickNext, &QCheckBox::toggled, this, [=](bool checked) {
		Service::Instance().settings().clickNext = checked;
		Service::Instance().saveSettings();
	});
	const auto stop = new QCheckBox(u"没有下一页时停止该分类"_q, timing);
	stop->setChecked(settings.stopWhenNoNext);
	stop->connect(stop, &QCheckBox::toggled, this, [=](bool checked) {
		Service::Instance().settings().stopWhenNoNext = checked;
		Service::Instance().saveSettings();
	});
	const auto ads = new QCheckBox(u"广告标成「广告」，热搜不采集"_q, timing);
	ads->setChecked(settings.filterAds);
	ads->connect(ads, &QCheckBox::toggled, this, [=](bool checked) {
		Service::Instance().settings().filterAds = checked;
		Service::Instance().saveSettings();
	});
	timingLayout->addWidget(respect);
	timingLayout->addWidget(clickNext);
	timingLayout->addWidget(stop);
	timingLayout->addWidget(ads);
	layout->addWidget(timing);

	const auto accounts = MakeCard(host);
	const auto accountsLayout = new QVBoxLayout(accounts);
	accountsLayout->addWidget(new QLabel(u"工作号与备用号"_q, accounts));
	accountsLayout->addWidget(MakeHint(
		accounts,
		u"工作号优先使用。它被冻结、封禁、掉线或长时间频控后，按顺序切换备用号，已采集的结果会保留。"_q));
	_accountHost = new QWidget(accounts);
	_accountLayout = new QVBoxLayout(_accountHost);
	_accountLayout->setContentsMargins(0, 0, 0, 0);
	accountsLayout->addWidget(_accountHost);
	const auto clearFailed = new QPushButton(u"清除全部异常标记"_q, accounts);
	clearFailed->setObjectName(u"ghost"_q);
	clearFailed->connect(clearFailed, &QPushButton::clicked, this, [=](bool) {
		Service::Instance().clearAllFailures();
		refillAccounts();
	});
	accountsLayout->addWidget(clearFailed);
	layout->addWidget(accounts);

	const auto notify = MakeCard(host);
	const auto notifyLayout = new QVBoxLayout(notify);
	notifyLayout->addWidget(new QLabel(u"通知频道"_q, notify));
	const auto enabled = new QCheckBox(u"启用通知"_q, notify);
	enabled->setChecked(settings.notify.enabled);
	enabled->connect(enabled, &QCheckBox::toggled, this, [=](bool checked) {
		Service::Instance().settings().notify.enabled = checked;
		Service::Instance().saveSettings();
	});
	notifyLayout->addWidget(enabled);
	const auto target = new QLineEdit(settings.notify.target, notify);
	target->setPlaceholderText(u"@channel、t.me/... 或 -100..."_q);
	target->connect(target, &QLineEdit::editingFinished, this, [=] {
		Service::Instance().settings().notify.target = target->text().trimmed();
		Service::Instance().saveSettings();
	});
	notifyLayout->addWidget(target);
	const auto tokenRow = new QHBoxLayout();
	_notifyToken = new QLineEdit(settings.notify.botToken, notify);
	_notifyToken->setEchoMode(QLineEdit::Password);
	_notifyToken->setPlaceholderText(u"可选 Bot Token。留空则用健康账号直接发送"_q);
	_notifyToken->setMinimumWidth(0);
	_notifyToken->connect(_notifyToken, &QLineEdit::editingFinished, this, [=] {
		Service::Instance().settings().notify.botToken = _notifyToken->text().trimmed();
		Service::Instance().saveSettings();
	});
	const auto bind = new QPushButton(u"绑定"_q, notify);
	bind->setObjectName(u"primary"_q);
	bind->setFixedWidth(64);
	bind->connect(bind, &QPushButton::clicked, this, [=](bool) {
		Service::Instance().settings().notify.botToken = _notifyToken->text().trimmed();
		Service::Instance().saveSettings();
		refreshNotifyCard(true);
	});
	tokenRow->addWidget(_notifyToken, 1);
	tokenRow->addWidget(bind);
	notifyLayout->addLayout(tokenRow);
	notifyLayout->addWidget(MakeHint(
		notify,
		u"Token 只写在本机 tdata 配置里。填写后，即使工作号和备用号都不可用，通知仍可通过 Bot API 发出。"_q));
	_notifyEmpty = new QLabel(u"未绑定通知机器人"_q, notify);
	_notifyEmpty->setObjectName(u"muted"_q);
	notifyLayout->addWidget(_notifyEmpty);
	_notifyCard = new QWidget(notify);
	_notifyCard->setObjectName(u"notifyCard"_q);
	_notifyCard->setStyleSheet(
		u"QWidget#notifyCard { background: #F4F9F6; border: 1px solid #D2E3D9; border-radius: 8px; }"_q);
	const auto cardRow = new QHBoxLayout(_notifyCard);
	cardRow->setContentsMargins(8, 8, 8, 8);
	_notifyAvatar = new QLabel(_notifyCard);
	_notifyAvatar->setFixedSize(28, 28);
	_notifyAvatar->setAlignment(Qt::AlignCenter);
	const auto names = new QVBoxLayout();
	_notifyName = new QLabel(_notifyCard);
	_notifyName->setStyleSheet(u"font-weight: 600; border: none; background: transparent;"_q);
	_notifyUser = new QLabel(_notifyCard);
	_notifyUser->setObjectName(u"muted"_q);
	names->addWidget(_notifyName);
	names->addWidget(_notifyUser);
	_notifyBadge = new QLabel(_notifyCard);
	cardRow->addWidget(_notifyAvatar);
	cardRow->addLayout(names, 1);
	cardRow->addWidget(_notifyBadge);
	notifyLayout->addWidget(_notifyCard);
	refreshNotifyCard(!settings.notify.botToken.trimmed().isEmpty());
	const auto toggles = new QVBoxLayout();
	const auto addToggle = [&](const QString &text, bool *field) {
		const auto box = new QCheckBox(text, notify);
		box->setChecked(*field);
		box->connect(box, &QCheckBox::toggled, this, [=](bool checked) {
			*field = checked;
			Service::Instance().saveSettings();
		});
		toggles->addWidget(box);
	};
	addToggle(u"工作号冻结/异常自动切号"_q, &settings.notify.onFailover);
	addToggle(u"备用号全部耗尽（任务暂停）"_q, &settings.notify.onExhausted);
	addToggle(u"任务完成汇总"_q, &settings.notify.onFinished);
	addToggle(u"采集完成后自动发送结果表格（Excel）"_q, &settings.notify.sendExcel);
	notifyLayout->addLayout(toggles);
	const auto test = new QPushButton(u"发送测试通知"_q, notify);
	test->setObjectName(u"primary"_q);
	const auto testResult = new QLabel(notify);
	testResult->setObjectName(u"muted"_q);
	testResult->setWordWrap(true);
	test->connect(test, &QPushButton::clicked, this, [=](bool) {
		testResult->setText(u"正在发送…"_q);
		Service::Instance().sendTest([=](bool ok, const QString &detail) {
			testResult->setText(detail.isEmpty()
				? (ok ? u"已发送"_q : u"发送失败"_q)
				: detail);
		});
	});
	notifyLayout->addWidget(test);
	notifyLayout->addWidget(testResult);
	layout->addWidget(notify);

	const auto bots = MakeCard(host);
	const auto botsLayout = new QVBoxLayout(bots);
	botsLayout->addWidget(new QLabel(u"机器人列表"_q, bots));
	const auto editor = new QWidget(bots);
	const auto editorLayout = new QVBoxLayout(editor);
	editorLayout->setContentsMargins(0, 0, 0, 0);
	const auto fillBots = std::make_shared<Fn<void()>>();
	*fillBots = [=] {
		while (auto *item = editorLayout->takeAt(0)) {
			if (auto *widget = item->widget()) {
				widget->deleteLater();
			}
			delete item;
		}
		auto &list = Service::Instance().settings().bots;
		for (auto i = 0; i < int(list.size()); ++i) {
			const auto line = new QWidget(editor);
			const auto row = new QHBoxLayout(line);
			row->setContentsMargins(0, 0, 0, 0);
			const auto name = new QLineEdit(list[i].title, line);
			name->setMinimumWidth(0);
			const auto shown = list[i].startParam.isEmpty()
				? list[i].username
				: (list[i].username + u"  ?start="_q + list[i].startParam);
			const auto user = new QLineEdit(shown, line);
			user->setMinimumWidth(0);
			user->setPlaceholderText(u"用户名或 t.me 链接"_q);
			user->setToolTip(list[i].startParam.isEmpty()
				? QString()
				: (u"已保存启动参数 "_q + list[i].startParam));
			const auto enabled = new QCheckBox(u"启用"_q, line);
			enabled->setChecked(list[i].enabled);
			const auto saveBot = [=] {
				auto &botsNow = Service::Instance().settings().bots;
				if (i >= int(botsNow.size())) {
					return;
				}
				botsNow[i].title = name->text().trimmed();
				if (const auto parsed = ParseBotInput(user->text())) {
					botsNow[i].username = parsed->username;
					if (!parsed->startParam.isEmpty()) {
						botsNow[i].startParam = parsed->startParam;
					}
				} else {
					botsNow[i].username = user->text().trimmed().remove(u'@');
				}
				botsNow[i].enabled = enabled->isChecked()
					&& !botsNow[i].username.isEmpty();
				Service::Instance().saveSettings();
			};
			name->connect(name, &QLineEdit::editingFinished, this, saveBot);
			user->connect(user, &QLineEdit::editingFinished, this, saveBot);
			enabled->connect(enabled, &QCheckBox::toggled, this, saveBot);
			const auto remove = new QPushButton(u"删除"_q, line);
			remove->setObjectName(u"danger"_q);
			remove->connect(remove, &QPushButton::clicked, this, [=](bool) {
				auto &botsNow = Service::Instance().settings().bots;
				if (i < int(botsNow.size())) {
					botsNow.erase(botsNow.begin() + i);
					Service::Instance().saveSettings();
					(*fillBots)();
				}
			});
			row->addWidget(name, 1);
			row->addWidget(user, 1);
			row->addWidget(enabled);
			row->addWidget(remove);
			editorLayout->addWidget(line);
		}
	};
	(*fillBots)();
	botsLayout->addWidget(editor);
	const auto addRow = new QHBoxLayout();
	const auto addUser = new QPlainTextEdit(bots);
	addUser->setPlaceholderText(
		u"添加 @username 或 t.me/... 链接（支持 ?start=）"_q);
	addUser->setFixedHeight(64);
	addUser->setMinimumWidth(0);
	const auto add = new QPushButton(u"添加"_q, bots);
	add->setObjectName(u"primary"_q);
	add->connect(add, &QPushButton::clicked, this, [=](bool) {
		auto &botsNow = Service::Instance().settings().bots;
		const auto lines = addUser->toPlainText().split(
			QRegularExpression(u"[\\r\\n]+"_q),
			Qt::SkipEmptyParts);
		for (const auto &line : lines) {
			const auto parsed = ParseBotInput(line);
			if (!parsed) {
				continue;
			}
			auto found = false;
			for (auto &bot : botsNow) {
				if (bot.username.compare(
						parsed->username,
						Qt::CaseInsensitive) == 0) {
					if (!parsed->startParam.isEmpty()) {
						bot.startParam = parsed->startParam;
					}
					found = true;
					break;
				}
			}
			if (!found) {
				botsNow.push_back({
					parsed->username,
					parsed->username,
					parsed->startParam,
					true,
				});
			}
		}
		Service::Instance().saveSettings();
		addUser->clear();
		(*fillBots)();
	});
	addRow->addWidget(addUser, 1);
	addRow->addWidget(add);
	botsLayout->addLayout(addRow);
	layout->addWidget(bots);
	layout->addWidget(MakeHint(
		host,
		u"设置保存在 tdata/ayu_search_collector。间隔和页数没有下限，按你填的数字执行。"_q));
	layout->addStretch(1);
	scroll->setWidget(host);
	const auto outer = new QVBoxLayout(page);
	outer->setContentsMargins(0, 0, 0, 0);
	outer->addWidget(scroll);
	refillAccounts();
	return page;
}

void Panel::refillBotChecks() {
	if (!_botChecksLayout) {
		return;
	}
	auto stamp = QString();
	for (const auto &bot : Service::Instance().settings().bots) {
		stamp += bot.title + u'\n' + bot.username + u'\n'
			+ (bot.enabled ? u'1' : u'0') + u'\n';
	}
	if (stamp == _botChecksStamp) {
		return;
	}
	_botChecksStamp = stamp;
	while (auto *item = _botChecksLayout->takeAt(0)) {
		if (auto *widget = item->widget()) {
			widget->deleteLater();
		}
		delete item;
	}
	const auto &bots = Service::Instance().settings().bots;
	for (auto i = 0; i < int(bots.size()); ++i) {
		const auto line = new QWidget(_botChecks);
		const auto row = new QHBoxLayout(line);
		row->setContentsMargins(0, 0, 0, 0);
		const auto box = new QCheckBox(line);
		const auto &bot = bots[i];
		const auto title = bot.title.isEmpty() ? bot.username : bot.title;
		box->setText(bot.username.isEmpty()
			? (title + u" · 待提供用户名"_q)
			: (title + u" @"_q + bot.username));
		box->setChecked(bot.enabled && !bot.username.isEmpty());
		box->setEnabled(!bot.username.isEmpty());
		box->connect(box, &QCheckBox::toggled, this, [=](bool checked) {
			auto &now = Service::Instance().settings().bots;
			if (i < int(now.size())) {
				now[i].enabled = checked;
				Service::Instance().saveSettings();
			}
		});
		row->addWidget(box, 1);
		if (bot.username == u"kuai"_q || bot.username == u"haisou"_q) {
			const auto badge = new QLabel(
				bot.username == u"kuai"_q ? u"本次测试"_q : u"可勾选"_q,
				line);
			badge->setObjectName(u"badgeWork"_q);
			row->addWidget(badge);
		}
		_botChecksLayout->addWidget(line);
	}
}

void Panel::syncAccount() {
	refresh();
	syncCleanerSession();
}

void Panel::refillAccountStrip() {
	if (!_accountPick || !_accountSummary) {
		return;
	}
	const auto rows = Service::Instance().accountRows();
	auto stamp = QString();
	auto collecting = 0;
	auto finished = 0;
	auto paused = 0;
	auto idle = 0;
	auto selectedName = QString();
	auto selectedStatus = u"空闲"_q;
	for (const auto &row : rows) {
		const auto status = Service::Instance().accountStatus(row.userId);
		stamp += QString::number(row.userId)
			+ row.name
			+ status
			+ QString::number(Service::Instance().selectedAccount());
		if (status == u"采集中"_q) {
			++collecting;
		} else if (status == u"已完成"_q) {
			++finished;
		} else if (status == u"已暂停"_q) {
			++paused;
		} else {
			++idle;
		}
		if (row.userId == Service::Instance().selectedAccount()) {
			selectedName = row.name;
			selectedStatus = status;
		}
	}
	if (stamp == _accountStripStamp) {
		return;
	}
	_accountStripStamp = stamp;
	if (selectedName.isEmpty() && !rows.empty()) {
		selectedName = rows.front().name;
		selectedStatus = Service::Instance().accountStatus(rows.front().userId);
	}
	if (selectedName.isEmpty()) {
		selectedName = u"未选择账号"_q;
	}
	_accountPick->setAccount(
		Service::Instance().selectedAccount(),
		selectedName,
		selectedStatus);
	auto parts = QStringList();
	if (collecting) {
		parts.push_back(QString::number(collecting) + u" 采集中"_q);
	}
	if (finished) {
		parts.push_back(QString::number(finished) + u" 已完成"_q);
	}
	if (paused) {
		parts.push_back(QString::number(paused) + u" 已暂停"_q);
	}
	if (idle) {
		parts.push_back(QString::number(idle) + u" 空闲"_q);
	}
	_accountSummary->setText(
		u"共 %1 号"_q.arg(rows.size())
		+ (parts.isEmpty() ? QString() : u"：%1"_q.arg(parts.join(u" / "_q))));
}

void Panel::openAccountMenu() {
	if (_accountPopup) {
		_accountPopup->close();
		_accountPopup = nullptr;
		return;
	}
	const auto popup = new QFrame(nullptr, Qt::Popup | Qt::FramelessWindowHint);
	popup->setAttribute(Qt::WA_DeleteOnClose);
	popup->setAttribute(Qt::WA_TranslucentBackground);
	popup->setFixedWidth(296);
	const auto shadow = new QGraphicsDropShadowEffect(popup);
	shadow->setBlurRadius(24);
	shadow->setOffset(0, 6);
	shadow->setColor(QColor(20, 50, 60, 40));
	popup->setGraphicsEffect(shadow);
	const auto card = new QFrame(popup);
	card->setObjectName(u"accountPopup"_q);
	card->setStyleSheet(
		u"QFrame#accountPopup { background: #FFFFFF; border: 1px solid #D5E8EE; border-radius: 14px; }"_q);
	const auto outer = new QVBoxLayout(popup);
	outer->setContentsMargins(8, 8, 8, 12);
	outer->addWidget(card);
	const auto layout = new QVBoxLayout(card);
	layout->setContentsMargins(8, 8, 8, 8);
	layout->setSpacing(6);
	const auto rows = Service::Instance().accountRows();
	const auto header = new QHBoxLayout();
	const auto title = new QLabel(u"切换账号"_q, card);
	title->setStyleSheet(u"color: #7C929B; font-size: 11px; background: transparent;"_q);
	const auto count = new QLabel(u"共 %1 个账号"_q.arg(rows.size()), card);
	count->setStyleSheet(u"color: #7C929B; font-size: 11px; background: transparent;"_q);
	header->addWidget(title);
	header->addStretch(1);
	header->addWidget(count);
	layout->addLayout(header);
	const auto divider = new QFrame(card);
	divider->setFixedHeight(1);
	divider->setStyleSheet(u"background: #EEF4F6; border: none;"_q);
	layout->addWidget(divider);
	const auto list = new QListWidget(card);
	list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	list->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
	list->setFrameShape(QFrame::NoFrame);
	list->setStyleSheet(
		u"QListWidget { background: transparent; border: none; outline: none; }"
		"QListWidget::item { border: none; border-radius: 10px; }"
		"QListWidget::item:hover { background: #F2F8FA; }"
		"QListWidget::item:selected { background: #EBF6FA; }"
		"QScrollBar:vertical { width: 5px; background: transparent; margin: 2px 1px 2px 0; }"
		"QScrollBar::handle:vertical { background: #C5D9E0; border-radius: 2px; min-height: 24px; }"
		"QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }"
		"QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }"_q);
	const auto selected = Service::Instance().selectedAccount();
	for (const auto &row : rows) {
		const auto status = StatusPillText(Service::Instance().accountStatus(row.userId));
		const auto active = (row.userId == selected);
		const auto item = new QListWidgetItem(list);
		item->setData(Qt::UserRole, QVariant::fromValue(qulonglong(row.userId)));
		const auto line = new QWidget(list);
		line->setStyleSheet(active
			? u"background: #EBF6FA; border-radius: 10px;"_q
			: u"background: transparent;"_q);
		const auto lineLayout = new QHBoxLayout(line);
		lineLayout->setContentsMargins(8, 0, 10, 0);
		lineLayout->setSpacing(8);
		const auto avatar = new QLabel(line);
		avatar->setFixedSize(28, 28);
		auto avatarImage = QPixmap(28, 28);
		avatarImage.fill(Qt::transparent);
		{
			QPainter painter(&avatarImage);
			PaintAccountAvatar(painter, row.userId, row.name, QRect(0, 0, 28, 28));
		}
		avatar->setPixmap(avatarImage);
		const auto name = new QLabel(line);
		name->setStyleSheet(active
			? u"color: #1E2E35; font-size: 13px; font-weight: 600; background: transparent;"_q
			: u"color: #1E2E35; font-size: 13px; background: transparent;"_q);
		const auto nameMetrics = QFontMetrics(name->font());
		name->setText((active ? u"✓ "_q : QString())
			+ nameMetrics.elidedText(row.name, Qt::ElideRight, active ? 118 : 132));
		QColor bg;
		QColor fg;
		StatusPillColors(status, bg, fg);
		const auto badge = new QLabel(status, line);
		badge->setAlignment(Qt::AlignCenter);
		badge->setStyleSheet(
			u"background: %1; color: %2; border-radius: 9px; padding: 2px 8px; font-size: 11px;"_q
				.arg(bg.name(), fg.name()));
		lineLayout->addWidget(avatar, 0);
		lineLayout->addWidget(name, 1);
		lineLayout->addWidget(badge, 0);
		item->setSizeHint(QSize(264, 44));
		list->setItemWidget(item, line);
		if (active) {
			list->setCurrentItem(item);
		}
	}
	const auto visible = std::min(7, std::max(1, int(rows.size())));
	list->setFixedHeight(std::min(300, visible * 44 + 4));
	layout->addWidget(list);
	list->connect(list, &QListWidget::itemClicked, this, [=](QListWidgetItem *item) {
		const auto userId = item->data(Qt::UserRole).toULongLong();
		Service::Instance().selectAccount(userId);
		_accountStripStamp.clear();
		_tableStamp = -1;
		popup->close();
		refresh();
		syncCleanerSession();
	});
	popup->adjustSize();
	const auto origin = _accountPick->mapToGlobal(QPoint(0, _accountPick->height() + 4));
	popup->move(origin);
	popup->show();
	_accountPopup = popup;
}

void Panel::paintNotifyAvatar(const QString &path, const QString &name) {
	if (!_notifyAvatar) {
		return;
	}
	auto pixmap = QPixmap(28, 28);
	pixmap.fill(Qt::transparent);
	QPainter p(&pixmap);
	p.setRenderHint(QPainter::Antialiasing);
	QPainterPath clip;
	clip.addEllipse(0, 0, 28, 28);
	p.setClipPath(clip);
	const auto image = QPixmap(path);
	if (!path.isEmpty() && !image.isNull()) {
		p.drawPixmap(0, 0, 28, 28, image);
	} else {
		p.fillPath(clip, QColor(0x27, 0x72, 0x4C));
		p.setPen(Qt::white);
		p.drawText(QRect(0, 0, 28, 28), Qt::AlignCenter, name.left(1));
	}
	_notifyAvatar->setPixmap(pixmap);
}

void Panel::refreshNotifyCard(bool fetch) {
	if (!_notifyCard || !_notifyEmpty) {
		return;
	}
	const auto &notify = Service::Instance().settings().notify;
	const auto token = notify.botToken.trimmed();
	if (token.isEmpty()) {
		_notifyCard->hide();
		_notifyEmpty->setText(u"未绑定通知机器人"_q);
		_notifyEmpty->show();
		return;
	}
	if (!notify.botName.isEmpty() || !notify.botUsername.isEmpty()) {
		_notifyEmpty->hide();
		_notifyCard->show();
		_notifyName->setText(notify.botName.isEmpty()
			? notify.botUsername
			: notify.botName);
		_notifyUser->setText(notify.botUsername.isEmpty()
			? QString()
			: (u"@"_q + notify.botUsername));
		_notifyBadge->setText(u"● 已绑定"_q);
		_notifyBadge->setStyleSheet(
			u"background: #E1F3E8; color: #1A6B41; border-radius: 8px; padding: 2px 8px;"_q);
		paintNotifyAvatar(notify.botAvatarPath, _notifyName->text());
	}
	if (!fetch) {
		return;
	}
	_notifyEmpty->hide();
	_notifyCard->show();
	_notifyBadge->setText(u"绑定中"_q);
	Service::Instance().bindNotifyBot(crl::guard(this, [=](
			bool ok,
			const QString &detail) {
		if (!ok) {
			_notifyEmpty->hide();
			_notifyCard->show();
			_notifyName->setText(u"通知机器人"_q);
			_notifyUser->setText(detail);
			_notifyBadge->setText(u"Token 无效"_q);
			_notifyBadge->setStyleSheet(
				u"background: #fde8e6; color: #b42318; border-radius: 8px; padding: 2px 8px;"_q);
			paintNotifyAvatar(QString(), u"!"_q);
			return;
		}
		refreshNotifyCard(false);
	}));
}

void Panel::refresh() {
	refillAccountStrip();
	syncCleanerSession();
	if (_accountChip) {
		const auto session = controller()->window().maybeSession();
		if (!session) {
			_accountChip->setText(u"账号未登录"_q);
		} else {
			const auto user = session->user();
			auto text = u"账号已登录 · "_q + user->name();
			if (const auto username = user->username(); !username.isEmpty()) {
				text += u" @"_q + username;
			}
			_accountChip->setText(text);
		}
	}
	const auto &progress = Service::Instance().progress();
	if (_headline) {
		_headline->setText(progress.headline.isEmpty()
			? u"等待开始"_q
			: progress.headline);
		_headline->setStyleSheet(progress.completed
			? u"color: #1f6e43; font-weight: 700;"_q
			: QString());
	}
	if (_detail) {
		_detail->setText(progress.detail);
	}
	if (_accountLine) {
		_accountLine->setText(progress.accountLine);
	}
	if (_bar) {
		if (progress.completed) {
			_bar->setMaximum(100);
			_bar->setValue(100);
			_bar->setStyleSheet(
				u"QProgressBar::chunk { background: #1f6e43; }"_q);
		} else {
			const auto cap = std::max(1, progress.maxPages);
			_bar->setMaximum(cap);
			_bar->setValue(std::clamp(progress.page, 0, cap));
			_bar->setStyleSheet(QString());
		}
	}
	if (_collected) {
		_collected->setText(u"%1 / %2"_q
			.arg(progress.rawGroups)
			.arg(progress.rawChannels));
	}
	if (_kept) {
		_kept->setText(u"%1 / %2"_q
			.arg(progress.dedupedGroups)
			.arg(progress.dedupedChannels));
	}
	if (_keptHint) {
		const auto show = progress.historyDedupedGroups > 0
			|| progress.historyDedupedChannels > 0;
		_keptHint->setVisible(show);
		_keptHint->setText(u"含历史对照 %1 / %2"_q
			.arg(progress.historyDedupedGroups)
			.arg(progress.historyDedupedChannels));
		_keptHint->setStyleSheet(u"color: #b26a00;"_q);
	}
	if (_typesCaption) {
		_typesCaption->setText(progress.hasHistoryContext
			? u"去重后新增 群/频道"_q
			: u"最终结果 群/频道"_q);
	}
	if (_types) {
		_types->setText(u"%1 / %2"_q
			.arg(progress.finalGroups)
			.arg(progress.finalChannels));
		_types->setStyleSheet(progress.hasHistoryContext
			? u"color: #1a7a4a;"_q
			: QString());
	}
	if (_typesHint) {
		_typesHint->setVisible(progress.hasHistoryContext);
		_typesHint->setText(u"与历史对照后新增"_q);
		_typesHint->setStyleSheet(u"color: #1a7a4a;"_q);
	}
	if (_exportHint) {
		const auto dir = Service::Instance().settings().exportDir.trimmed();
		_exportHint->setText(dir.isEmpty()
			? u"自动保存目录：未设置（点击「导出文件夹」选择后，每次采集完成将自动保存 Excel）"_q
			: (u"自动保存目录："_q
				+ dir
				+ u"（采集完成后自动导出 Excel 到此目录）"_q));
	}
	if (_log && int(progress.log.size()) != _logCount) {
		_logCount = int(progress.log.size());
		auto logText = QString();
		for (const auto &line : progress.log) {
			if (!logText.isEmpty()) {
				logText += u'\n';
			}
			logText += line;
		}
		_log->setPlainText(logText);
		_log->moveCursor(QTextCursor::End);
	}
	refillBotChecks();
	if (_botStatesLayout) {
		auto stamp = QString();
		for (const auto &bot : progress.bots) {
			stamp += bot.state + bot.username + bot.detail;
		}
		if (stamp != _botStatesStamp) {
			_botStatesStamp = stamp;
			while (auto *item = _botStatesLayout->takeAt(0)) {
				if (auto *widget = item->widget()) {
					widget->deleteLater();
				}
				delete item;
			}
			if (progress.bots.empty()) {
				_botStatesLayout->addWidget(new QLabel(u"还没有开始"_q, _botStates));
			}
			for (const auto &bot : progress.bots) {
				auto text = (bot.state == u"✅"_q || bot.state == u"⚠️"_q)
					? (bot.state + u" @"_q + bot.username)
					: (bot.state + u" @"_q + bot.username);
				if (!bot.detail.isEmpty()) {
					text += u" · "_q + bot.detail;
				}
				const auto row = new QLabel(text, _botStates);
				row->setWordWrap(true);
				if (bot.state == u"⚠️"_q) {
					row->setStyleSheet(
						u"background: #FFF6E8; color: #B45309; border-radius: 6px; padding: 4px 6px;"_q);
				} else if (bot.state == u"进行中"_q || bot.state == u"已暂停"_q) {
					row->setStyleSheet(
						u"background: #ECF8F2; color: #166534; border-radius: 6px; padding: 4px 6px;"_q);
				} else if (bot.state == u"✅"_q) {
					row->setStyleSheet(u"color: #166534; padding: 2px 0;"_q);
				} else {
					row->setStyleSheet(u"color: #6d7f74; padding: 2px 0;"_q);
				}
				_botStatesLayout->addWidget(row);
			}
		}
	}
	auto stamp = int(Service::Instance().records().size())
		+ int(Service::Instance().results().size());
	for (const auto &record : Service::Instance().records()) {
		stamp += record.groupCount + record.channelCount + record.status.size();
	}
	if (_table && stamp != _tableStamp) {
		_tableStamp = stamp;
		refillTable();
	}
}

} // namespace

namespace {

bool ColumnRequested = false;
bool Expanded = false;

} // namespace

void ClosePanel(not_null<Window::SessionController*> controller) {
	if (!ShownPanel) {
		return;
	}
	ShownPanel = nullptr;
	Expanded = false;
	ColumnRequested = false;
	controller->window().widget()->showRightColumn(nullptr);
}

void RebindPanel(not_null<Window::SessionController*> controller) {
	if (!ShownPanel) {
		return;
	}
	ShownPanel->setController(controller);
	ShownPanel->syncAccount();
}

void ShowPanel(
		not_null<Window::SessionController*> controller,
		int tab,
		bool wide,
		bool toggle) {
	if (toggle && ShownPanel) {
		ClosePanel(controller);
		return;
	}
	if (ShownPanel) {
		ShownPanel->showTab(tab);
		return;
	}
	Expanded = wide;
	ColumnRequested = true;
	auto panel = object_ptr<Panel>(
		controller->window().widget()->bodyWidget(),
		controller,
		tab,
		wide,
		Window::Column::Third);
	panel->setFixedWidth(PanelPreferredWidth());
	controller->window().widget()->showRightColumn(std::move(panel));
}

bool IsPanel(QWidget *widget) {
	return widget && (dynamic_cast<Panel*>(widget) != nullptr);
}

bool PanelShown() {
	return ShownPanel != nullptr;
}

bool PanelColumnActive() {
	return false;
}

bool PanelExpanded() {
	return Expanded;
}

int PanelPreferredWidth() {
	return Expanded
		? st::collectPanelExpandedWidth
		: st::collectPanelWidth;
}

void RememberPanelWidth(int width) {
	Service::Instance().settings().panelWidth = std::max(
		width,
		st::collectPanelMinWidth);
	Service::Instance().saveSettings();
}

void SetPanelExpanded(bool expanded) {
	Expanded = expanded;
}

} // namespace Ayu::SearchCollect
