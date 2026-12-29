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

#include <map>
#include <memory>
#include <utility>
#include <vector>
#include <QtGui/QFontMetrics>
#include <QtGui/QResizeEvent>
#include <QtWidgets/QComboBox>
#include <QtWidgets/QLineEdit>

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

[[nodiscard]] QColor AvatarColor(int index) {
	static const QColor colors[] = {
		QColor(249, 115, 22),
		QColor(37, 99, 235),
		QColor(147, 51, 234),
		QColor(22, 163, 74),
	};
	return colors[index % 4];
}

[[nodiscard]] QString FirstChar(const QString &text) {
	return text.isEmpty() ? QString::fromUtf8("群") : text.left(1);
}

[[nodiscard]] QString Elide(const QString &text, const QFont &font, int width) {
	return QFontMetrics(font).elidedText(text, Qt::ElideRight, std::max(width, 8));
}

enum class CardTone {
	Normal,
	RunningGreen,
	ErrorRed,
	ActiveBlue,
};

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

	void setTone(CardTone tone) {
		_tone = tone;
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
		auto fill = QColor(255, 255, 255);
		auto border = QColor(229, 231, 235);
		auto bar = QColor();
		if (_tone == CardTone::ErrorRed) {
			fill = QColor(254, 242, 242);
			border = QColor(254, 202, 202);
			bar = QColor(220, 38, 38);
		} else if (_tone == CardTone::ActiveBlue) {
			fill = QColor(239, 246, 255);
			border = QColor(191, 219, 254);
			bar = QColor(37, 99, 235);
		} else if (_tone == CardTone::RunningGreen) {
			bar = QColor(22, 163, 74);
		}
		p.setPen(QPen(border, 1));
		p.setBrush(fill);
		p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 12, 12);
		if (bar.isValid()) {
			p.setPen(Qt::NoPen);
			p.setBrush(bar);
			p.drawRoundedRect(QRect(1, 10, 3, height() - 20), 1, 1);
		}
	}

private:
	Ui::VerticalLayout *_inner = nullptr;
	CardTone _tone = CardTone::Normal;
};

class TextLink final : public Ui::AbstractButton {
public:
	TextLink(QWidget *parent, const QString &text)
	: AbstractButton(parent)
	, _text(text) {
		resize(st::normalFont->width(text) + 4, 22);
	}

protected:
	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		p.setFont(st::normalFont);
		p.setPen(isOver() ? QColor(29, 78, 216) : QColor(37, 99, 235));
		p.drawText(rect(), Qt::AlignVCenter | Qt::AlignRight, _text);
		if (isOver()) {
			const auto width = st::normalFont->width(_text);
			p.drawLine(this->width() - width, height() - 3, this->width(), height() - 3);
		}
	}

private:
	QString _text;
};

class CardHeaderRow final : public Ui::RpWidget {
public:
	CardHeaderRow(
		QWidget *parent,
		const QString &number,
		const QString &title,
		const QString &subtitle,
		const QString &action)
	: RpWidget(parent)
	, _number(number)
	, _title(title)
	, _subtitle(subtitle)
	, _action(action.isEmpty() ? nullptr : Ui::CreateChild<TextLink>(this, action)) {
		resize(1, 26);
		if (_action) {
			_action->show();
		}
	}

	void setActionCallback(Fn<void()> callback) {
		if (_action) {
			_action->setClickedCallback(std::move(callback));
		}
	}

protected:
	int resizeGetHeight(int newWidth) override {
		if (_action) {
			_action->moveToRight(0, 2, newWidth);
		}
		return 26;
	}

	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(22, 163, 74));
		p.drawEllipse(QRect(0, 3, 20, 20));
		p.setPen(QColor(255, 255, 255));
		p.setFont(st::semiboldFont);
		p.drawText(QRect(0, 3, 20, 20), Qt::AlignCenter, _number);
		p.setPen(QColor(17, 24, 39));
		p.drawText(28, 18, _title);
		if (!_subtitle.isEmpty()) {
			p.setPen(QColor(107, 114, 128));
			p.setFont(st::normalFont);
			p.drawText(28 + st::semiboldFont->width(_title) + 8, 18, _subtitle);
		}
	}

private:
	QString _number;
	QString _title;
	QString _subtitle;
	TextLink *_action = nullptr;
};

enum class PillTone {
	Yellow,
	Blue,
	Green,
	Red,
	Gray,
};

class SoftPillButton final : public Ui::AbstractButton {
public:
	SoftPillButton(QWidget *parent, const QString &text, PillTone tone)
	: AbstractButton(parent)
	, _text(text)
	, _tone(tone) {
		resize(st::normalFont->width(text) + 18, 26);
	}

protected:
	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		auto fill = QColor(249, 250, 251);
		auto border = QColor(209, 213, 219);
		auto ink = QColor(55, 65, 81);
		if (_tone == PillTone::Yellow) {
			fill = QColor(254, 249, 195);
			border = QColor(253, 224, 71);
			ink = QColor(161, 98, 7);
		} else if (_tone == PillTone::Blue) {
			fill = QColor(219, 234, 254);
			border = QColor(147, 197, 253);
			ink = QColor(29, 78, 216);
		} else if (_tone == PillTone::Green) {
			fill = QColor(220, 252, 231);
			border = QColor(134, 239, 172);
			ink = QColor(21, 128, 61);
		} else if (_tone == PillTone::Red) {
			fill = QColor(254, 226, 226);
			border = QColor(252, 165, 165);
			ink = QColor(185, 28, 28);
		}
		p.setPen(QPen(border, 1));
		p.setBrush(fill);
		p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 7, 7);
		p.setPen(ink);
		p.setFont(st::normalFont);
		p.drawText(rect(), Qt::AlignCenter, _text);
	}

private:
	QString _text;
	PillTone _tone = PillTone::Gray;
};

class ProgressBarWidget final : public Ui::RpWidget {
public:
	explicit ProgressBarWidget(QWidget *parent)
	: RpWidget(parent) {
		resize(1, 6);
	}

	void setProgress(int done, int total) {
		_done = done;
		_total = std::max(total, 0);
		update();
	}

protected:
	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(229, 231, 235));
		p.drawRoundedRect(rect(), 3, 3);
		if (_total > 0 && _done > 0) {
			const auto width = std::max(6, this->width() * std::min(_done, _total) / _total);
			p.setBrush(QColor(22, 163, 74));
			p.drawRoundedRect(QRect(0, 0, width, height()), 3, 3);
		}
	}

private:
	int _done = 0;
	int _total = 0;
};

class PrimaryButton final : public Ui::AbstractButton {
public:
	PrimaryButton(QWidget *parent, const QString &text)
	: AbstractButton(parent)
	, _text(text) {
		resize(1, 42);
	}

protected:
	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(Qt::NoPen);
		p.setBrush(isOver() ? QColor(29, 78, 216) : QColor(37, 99, 235));
		p.drawRoundedRect(rect(), 10, 10);
		p.setPen(QColor(255, 255, 255));
		p.setFont(st::semiboldFont);
		p.drawText(rect(), Qt::AlignCenter, _text);
	}

private:
	QString _text;
};

[[nodiscard]] QString ComboStyle(bool assigned) {
	if (assigned) {
		return QString::fromUtf8(
			"QComboBox { background: #EFF6FF; color: #1D4ED8; border: 1px solid #93C5FD;"
			" border-radius: 8px; padding: 3px 22px 3px 10px; font-size: 12px; font-weight: 600; }"
			"QComboBox:hover { border-color: #2563EB; }"
			"QComboBox::drop-down { border: none; width: 20px; }"
			"QComboBox QAbstractItemView { background: #FFFFFF; color: #111827;"
			" border: 1px solid #D1D5DB; selection-background-color: #EFF6FF;"
			" selection-color: #1D4ED8; outline: none; }");
	}
	return QString::fromUtf8(
		"QComboBox { background: #FFFFFF; color: #6B7280; border: 1px solid #D1D5DB;"
		" border-radius: 8px; padding: 3px 22px 3px 10px; font-size: 12px; }"
		"QComboBox:hover { border-color: #2563EB; }"
		"QComboBox::drop-down { border: none; width: 20px; }"
		"QComboBox QAbstractItemView { background: #FFFFFF; color: #111827;"
		" border: 1px solid #D1D5DB; selection-background-color: #EFF6FF;"
		" selection-color: #1D4ED8; outline: none; }");
}

[[nodiscard]] QString LineStyle() {
	return QString::fromUtf8(
		"QLineEdit { background: #FFFFFF; color: #111827; border: 1px solid #D1D5DB;"
		" border-radius: 6px; padding: 2px 6px; font-size: 12px; }"
		"QLineEdit:focus { border-color: #2563EB; }");
}

void StyleLine(not_null<QLineEdit*> edit) {
	edit->setStyleSheet(LineStyle());
	edit->setAlignment(Qt::AlignCenter);
	edit->setFixedHeight(26);
}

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

void PickTable(
		not_null<Window::Controller*> window,
		const QString &taskId,
		Fn<void()> refresh) {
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

[[nodiscard]] QColor StatusColor(TableSend::TaskStatus status) {
	switch (status) {
	case TableSend::TaskStatus::Running:
	case TableSend::TaskStatus::Finished:
		return QColor(22, 163, 74);
	case TableSend::TaskStatus::Paused:
		return QColor(202, 138, 4);
	case TableSend::TaskStatus::WaitingSlot:
		return QColor(37, 99, 235);
	case TableSend::TaskStatus::Stopped:
	case TableSend::TaskStatus::Idle:
		break;
	}
	return QColor(107, 114, 128);
}

class TaskSummaryRow final : public Ui::RpWidget {
public:
	TaskSummaryRow(QWidget *parent, const TableSend::ScriptTask &task)
	: RpWidget(parent)
	, _name(task.name)
	, _status(StatusText(task))
	, _color(StatusColor(task.status)) {
		resize(1, 22);
	}

protected:
	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		p.setFont(st::semiboldFont);
		p.setPen(_color);
		const auto statusWidth = st::semiboldFont->width(_status);
		p.drawText(width() - statusWidth, 16, _status);
		p.setPen(QColor(17, 24, 39));
		p.drawText(0, 16, Elide(_name, st::semiboldFont, width() - statusWidth - 8));
	}

private:
	QString _name;
	QString _status;
	QColor _color;
};

class GrayLine final : public Ui::RpWidget {
public:
	GrayLine(QWidget *parent, const QString &text)
	: RpWidget(parent)
	, _text(text) {
		resize(1, 20);
	}

	void setText(const QString &text) {
		_text = text;
		update();
	}

protected:
	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		p.setFont(st::normalFont);
		p.setPen(QColor(107, 114, 128));
		p.drawText(0, 15, Elide(_text, st::normalFont, width()));
	}

private:
	QString _text;
};

class GroupRow final : public Ui::RpWidget {
public:
	GroupRow(QWidget *parent, const QString &title, int index)
	: RpWidget(parent)
	, _title(title)
	, _index(index)
	, _remove(Ui::CreateChild<TextLink>(this, QString::fromUtf8("×"))) {
		resize(1, 36);
		_remove->show();
	}

	void setRemoveCallback(Fn<void()> callback) {
		_remove->setClickedCallback(std::move(callback));
	}

protected:
	int resizeGetHeight(int newWidth) override {
		_remove->moveToRight(8, 7, newWidth);
		return 36;
	}

	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(QPen(QColor(229, 231, 235), 1));
		p.setBrush(QColor(249, 250, 251));
		p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
		p.setPen(Qt::NoPen);
		p.setBrush(AvatarColor(_index));
		p.drawEllipse(QRect(8, 6, 24, 24));
		p.setPen(QColor(255, 255, 255));
		p.setFont(st::semiboldFont);
		p.drawText(QRect(8, 6, 24, 24), Qt::AlignCenter, FirstChar(_title));
		p.setPen(QColor(17, 24, 39));
		p.drawText(40, 23, Elide(_title, st::semiboldFont, width() - 72));
	}

private:
	QString _title;
	int _index = 0;
	TextLink *_remove = nullptr;
};

class ImportBox final : public Ui::RpWidget {
public:
	ImportBox(
		QWidget *parent,
		const QString &fileName,
		const QString &summary,
		const QString &action)
	: RpWidget(parent)
	, _fileName(fileName)
	, _summary(summary)
	, _action(Ui::CreateChild<SoftPillButton>(this, action, PillTone::Gray)) {
		resize(1, 56);
		_action->show();
	}

	void setActionCallback(Fn<void()> callback) {
		_action->setClickedCallback(std::move(callback));
	}

protected:
	int resizeGetHeight(int newWidth) override {
		_action->moveToRight(10, 15, newWidth);
		return 56;
	}

	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(QPen(QColor(134, 239, 172), 1, Qt::DashLine));
		p.setBrush(QColor(240, 253, 244));
		p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 10, 10);
		if (_fileName.isEmpty()) {
			p.setPen(QColor(55, 65, 81));
			p.setFont(st::normalFont);
			p.drawText(12, 33, QString::fromUtf8("点击右侧选择 .xlsx / .csv 聊天表格"));
		} else {
			p.setPen(QColor(17, 24, 39));
			p.setFont(st::semiboldFont);
			p.drawText(12, 24, Elide(_fileName, st::semiboldFont, width() - _action->width() - 28));
			p.setPen(QColor(107, 114, 128));
			p.setFont(st::normalFont);
			p.drawText(12, 42, _summary);
		}
	}

private:
	QString _fileName;
	QString _summary;
	SoftPillButton *_action = nullptr;
};

class AccountRow final : public Ui::RpWidget {
public:
	AccountRow(
		QWidget *parent,
		const QString &name,
		const QString &remark,
		bool muted,
		const QString &busy,
		int index)
	: RpWidget(parent)
	, _name(name)
	, _remark(remark)
	, _muted(muted)
	, _busy(busy)
	, _index(index)
	, _combo(Ui::CreateChild<QComboBox>(this)) {
		resize(1, 40);
		_combo->show();
	}

	[[nodiscard]] QComboBox *combo() const {
		return _combo;
	}

protected:
	int resizeGetHeight(int newWidth) override {
		placeCombo(newWidth);
		return 40;
	}

	void resizeEvent(QResizeEvent *e) override {
		RpWidget::resizeEvent(e);
		placeCombo(width());
	}

	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(QPen(QColor(243, 244, 246), 1));
		p.setBrush(QColor(249, 250, 251));
		p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
		p.setPen(Qt::NoPen);
		p.setBrush(AvatarColor(_index));
		p.drawEllipse(QRect(8, 8, 24, 24));
		p.setPen(QColor(255, 255, 255));
		p.setFont(st::semiboldFont);
		p.drawText(QRect(8, 8, 24, 24), Qt::AlignCenter, FirstChar(_name));
		auto left = 40;
		const auto limit = width() - 128 - 18;
		p.setPen(QColor(17, 24, 39));
		const auto name = Elide(_name, st::semiboldFont, std::max(limit - left, 24));
		p.drawText(left, 25, name);
		left += st::semiboldFont->width(name) + 6;
		if (!_remark.isEmpty() && left < limit) {
			p.setPen(QColor(107, 114, 128));
			p.setFont(st::normalFont);
			const auto remark = Elide(_remark, st::normalFont, limit - left);
			p.drawText(left, 25, remark);
			left += st::normalFont->width(remark) + 6;
		}
		p.setFont(st::normalFont);
		p.setPen(_muted ? QColor(220, 38, 38) : QColor(22, 163, 74));
		const auto status = _muted ? QString::fromUtf8("●禁言") : QString::fromUtf8("●正常");
		if (left + st::normalFont->width(status) < limit) {
			p.drawText(left, 25, status);
			left += st::normalFont->width(status) + 6;
		}
		if (!_busy.isEmpty() && left < limit) {
			const auto badge = Elide(_busy, st::normalFont, limit - left);
			const auto badgeWidth = st::normalFont->width(badge) + 10;
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(254, 243, 199));
			p.drawRoundedRect(QRect(left, 10, badgeWidth, 20), 8, 8);
			p.setPen(QColor(180, 83, 9));
			p.drawText(QRect(left, 10, badgeWidth, 20), Qt::AlignCenter, badge);
		}
	}

private:
	void placeCombo(int newWidth) {
		constexpr auto kComboWidth = 128;
		constexpr auto kComboHeight = 28;
		const auto x = std::max(0, newWidth - kComboWidth - 8);
		const auto y = (height() - kComboHeight) / 2;
		_combo->setFixedSize(kComboWidth, kComboHeight);
		_combo->setGeometry(x, y, kComboWidth, kComboHeight);
	}

	QString _name;
	QString _remark;
	bool _muted = false;
	QString _busy;
	int _index = 0;
	QComboBox *_combo = nullptr;
};

class SlotRow final : public Ui::RpWidget {
public:
	SlotRow(QWidget *parent, const TableSend::TimeSlot &slot)
	: RpWidget(parent)
	, _start(Ui::CreateChild<QLineEdit>(this))
	, _end(Ui::CreateChild<QLineEdit>(this))
	, _min(Ui::CreateChild<QLineEdit>(this))
	, _max(Ui::CreateChild<QLineEdit>(this))
	, _remove(Ui::CreateChild<TextLink>(this, QString::fromUtf8("×"))) {
		resize(1, 38);
		StyleLine(_start);
		StyleLine(_end);
		StyleLine(_min);
		StyleLine(_max);
		_start->setText(slot.start);
		_end->setText(slot.end);
		_min->setText(QString::number(slot.minSec));
		_max->setText(QString::number(slot.maxSec));
		_start->show();
		_end->show();
		_min->show();
		_max->show();
		_remove->show();
	}

	[[nodiscard]] QLineEdit *start() const { return _start; }
	[[nodiscard]] QLineEdit *end() const { return _end; }
	[[nodiscard]] QLineEdit *minSec() const { return _min; }
	[[nodiscard]] QLineEdit *maxSec() const { return _max; }

	void setRemoveCallback(Fn<void()> callback) {
		_remove->setClickedCallback(std::move(callback));
	}

protected:
	int resizeGetHeight(int newWidth) override {
		_start->setGeometry(8, 6, 54, 26);
		_end->setGeometry(78, 6, 54, 26);
		_min->setGeometry(176, 6, 44, 26);
		_max->setGeometry(236, 6, 44, 26);
		_remove->moveToRight(8, 8, newWidth);
		return 38;
	}

	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(QPen(QColor(229, 231, 235), 1));
		p.setBrush(QColor(249, 250, 251));
		p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
		p.setPen(QColor(55, 65, 81));
		p.setFont(st::normalFont);
		p.drawText(64, 24, QString::fromUtf8("~"));
		p.drawText(140, 24, QString::fromUtf8("随机"));
		p.drawText(222, 24, QString::fromUtf8("~"));
		p.drawText(284, 24, QString::fromUtf8("秒"));
	}

private:
	QLineEdit *_start = nullptr;
	QLineEdit *_end = nullptr;
	QLineEdit *_min = nullptr;
	QLineEdit *_max = nullptr;
	TextLink *_remove = nullptr;
};

class LiveHeader final : public Ui::RpWidget {
public:
	LiveHeader(QWidget *parent, const TableSend::ScriptTask &task)
	: RpWidget(parent)
	, _title(task.name
		+ QString::fromUtf8(" (")
		+ QString::number(task.targets.size())
		+ QString::fromUtf8(" 个群)"))
	, _paused(task.status == TableSend::TaskStatus::Paused)
	, _pause(Ui::CreateChild<SoftPillButton>(
		this,
		_paused ? QString::fromUtf8("继续") : QString::fromUtf8("暂停"),
		_paused ? PillTone::Green : PillTone::Yellow))
	, _skip(Ui::CreateChild<SoftPillButton>(this, QString::fromUtf8("跳过"), PillTone::Gray))
	, _stop(Ui::CreateChild<SoftPillButton>(this, QString::fromUtf8("停止"), PillTone::Red)) {
		resize(1, 28);
		_pause->show();
		_skip->show();
		_stop->show();
	}

	void onPause(Fn<void()> callback) { _pause->setClickedCallback(std::move(callback)); }
	void onSkip(Fn<void()> callback) { _skip->setClickedCallback(std::move(callback)); }
	void onStop(Fn<void()> callback) { _stop->setClickedCallback(std::move(callback)); }

protected:
	int resizeGetHeight(int newWidth) override {
		_stop->moveToRight(0, 1, newWidth);
		_skip->moveToRight(_stop->width() + 6, 1, newWidth);
		_pause->moveToRight(_stop->width() + _skip->width() + 12, 1, newWidth);
		return 28;
	}

	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(22, 163, 74));
		p.drawEllipse(QRect(0, 9, 10, 10));
		p.setPen(QColor(17, 24, 39));
		p.setFont(st::semiboldFont);
		p.drawText(16, 19, Elide(_title, st::semiboldFont, width() - 180));
	}

private:
	QString _title;
	bool _paused = false;
	SoftPillButton *_pause = nullptr;
	SoftPillButton *_skip = nullptr;
	SoftPillButton *_stop = nullptr;
};

class SentenceHead final : public Ui::RpWidget {
public:
	SentenceHead(
		QWidget *parent,
		const QString &seq,
		const QString &name,
		const QString &role,
		const QString &status,
		QColor statusColor,
		int index)
	: RpWidget(parent)
	, _seq(seq)
	, _name(name)
	, _role(role)
	, _status(status)
	, _statusColor(statusColor)
	, _index(index) {
		resize(1, 24);
	}

	void setStatus(const QString &status, QColor color) {
		_status = status;
		_statusColor = color;
		update();
	}

protected:
	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.setFont(st::normalFont);
		p.setPen(_statusColor);
		const auto statusWidth = st::normalFont->width(_status);
		p.drawText(width() - statusWidth, 17, _status);
		p.setPen(QColor(17, 24, 39));
		p.setFont(st::semiboldFont);
		p.drawText(0, 17, _seq);
		auto left = st::semiboldFont->width(_seq) + 6;
		p.setPen(Qt::NoPen);
		p.setBrush(AvatarColor(_index));
		p.drawEllipse(QRect(left, 3, 18, 18));
		p.setPen(QColor(255, 255, 255));
		p.drawText(QRect(left, 3, 18, 18), Qt::AlignCenter, FirstChar(_name));
		left += 24;
		p.setPen(QColor(17, 24, 39));
		p.drawText(left, 17, Elide(_name, st::semiboldFont, width() - statusWidth - left - 70));
		left += st::semiboldFont->width(_name) + 6;
		if (!_role.isEmpty()) {
			const auto badge = st::normalFont->width(_role) + 10;
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(243, 244, 246));
			p.drawRoundedRect(QRect(left, 3, badge, 18), 8, 8);
			p.setPen(QColor(75, 85, 99));
			p.setFont(st::normalFont);
			p.drawText(QRect(left, 3, badge, 18), Qt::AlignCenter, _role);
		}
	}

private:
	QString _seq;
	QString _name;
	QString _role;
	QString _status;
	QColor _statusColor;
	int _index = 0;
};

class ReplyBadge final : public Ui::RpWidget {
public:
	ReplyBadge(QWidget *parent, const QString &text)
	: RpWidget(parent)
	, _text(text) {
		resize(st::normalFont->width(text) + 12, 20);
	}

protected:
	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(219, 234, 254));
		p.drawRoundedRect(rect(), 8, 8);
		p.setPen(QColor(29, 78, 216));
		p.setFont(st::normalFont);
		p.drawText(rect(), Qt::AlignCenter, _text);
	}

private:
	QString _text;
};

struct LivePageState {
	bool followCursor = true;
	int pageStart = 0;
};

[[nodiscard]] std::map<QString, LivePageState> &LivePages() {
	static auto pages = std::map<QString, LivePageState>();
	return pages;
}

class PagerBar final : public Ui::RpWidget {
public:
	PagerBar(QWidget *parent, const QString &text)
	: RpWidget(parent)
	, _text(text)
	, _prev(Ui::CreateChild<SoftPillButton>(this, QString::fromUtf8("上一页"), PillTone::Gray))
	, _back(Ui::CreateChild<SoftPillButton>(this, QString::fromUtf8("回到当前句"), PillTone::Blue))
	, _next(Ui::CreateChild<SoftPillButton>(this, QString::fromUtf8("下一页"), PillTone::Gray)) {
		resize(1, 32);
		_prev->show();
		_back->show();
		_next->show();
	}

	void onPrev(Fn<void()> callback) { _prev->setClickedCallback(std::move(callback)); }
	void onBack(Fn<void()> callback) { _back->setClickedCallback(std::move(callback)); }
	void onNext(Fn<void()> callback) { _next->setClickedCallback(std::move(callback)); }

protected:
	int resizeGetHeight(int newWidth) override {
		_next->moveToRight(0, 3, newWidth);
		_back->moveToRight(_next->width() + 6, 3, newWidth);
		_prev->moveToRight(_next->width() + _back->width() + 12, 3, newWidth);
		return 32;
	}

	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		p.setFont(st::normalFont);
		p.setPen(QColor(107, 114, 128));
		const auto limit = width() - _prev->width() - _back->width() - _next->width() - 24;
		p.drawText(0, 21, Elide(_text, st::normalFont, std::max(limit, 8)));
	}

private:
	QString _text;
	SoftPillButton *_prev = nullptr;
	SoftPillButton *_back = nullptr;
	SoftPillButton *_next = nullptr;

};

class BodyText final : public Ui::RpWidget {
public:
	BodyText(QWidget *parent, const QString &text)
	: RpWidget(parent)
	, _text(text) {
		resize(1, 22);
	}

protected:
	int resizeGetHeight(int newWidth) override {
		const auto bounds = QFontMetrics(st::normalFont).boundingRect(
			QRect(0, 0, std::max(newWidth, 1), 400),
			Qt::TextWordWrap,
			_text);
		return std::max(bounds.height() + 4, 22);
	}

	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		p.setPen(QColor(17, 24, 39));
		p.setFont(st::normalFont);
		p.drawText(rect(), Qt::TextWordWrap, _text);
	}

private:
	QString _text;
};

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
	const auto summary = layout->add(object_ptr<Ui::RpWidget>(layout));
	summary->resize(1, 28);
	const auto info = Ui::CreateChild<Ui::FlatLabel>(
		summary,
		QString::fromUtf8("共 ")
			+ QString::number(engine.tasks().size())
			+ QString::fromUtf8(" 个表格任务 · ")
			+ QString::number(engine.runningCount())
			+ QString::fromUtf8(" 个运行中"),
		st::defaultFlatLabel);
	info->setTextColorOverride(QColor(107, 114, 128));
	const auto download = Ui::CreateChild<TextLink>(
		summary,
		QString::fromUtf8("下载 4 列模板"));
	summary->widthValue() | rpl::on_next([=](int width) {
		info->moveToLeft(12, 4, width);
		download->moveToRight(12, 3, width);
	}, summary->lifetime());
	download->setClickedCallback([=] { DownloadTemplate(window); });

	struct CountdownLine {
		QString id;
		QString base;
		GrayLine *line = nullptr;
	};
	auto countdownLines = std::make_shared<std::vector<CountdownLine>>();
	for (const auto &task : engine.tasks()) {
		const auto card = layout->add(
			object_ptr<Card>(layout),
			style::margins(10, 0, 10, 10));
		const auto running = task.status == TableSend::TaskStatus::Running
			|| task.status == TableSend::TaskStatus::WaitingSlot;
		card->setTone(running ? CardTone::RunningGreen : CardTone::Normal);
		const auto inner = card->inner();
		inner->add(object_ptr<TaskSummaryRow>(inner, task));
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
		inner->add(object_ptr<GrayLine>(inner, groups), style::margins(0, 4, 0, 0));
		auto people = QString::fromUtf8("参与小号：");
		const auto missing = TableSend::MissingRoles(task);
		{
			auto first = true;
			auto assigned = 0;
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
				++assigned;
				people += account->session().user()->name()
					+ QString::fromUtf8("(")
					+ mapped->second
					+ QString::fromUtf8(")");
			}
			if (!assigned) {
				people += QString::fromUtf8("还没分配");
			} else if (missing > 0) {
				people += QString::fromUtf8(" · 其余角色将跳过");
			}
			if (task.status == TableSend::TaskStatus::Running) {
				people += QString::fromUtf8(" · 下句 ")
					+ QString::number(task.countdown)
					+ QString::fromUtf8(" 秒后");
			}
		}
		auto peopleBase = people;
		if (task.status == TableSend::TaskStatus::Running) {
			const auto suffix = QString::fromUtf8(" · 下句 ")
				+ QString::number(task.countdown)
				+ QString::fromUtf8(" 秒后");
			if (peopleBase.endsWith(suffix)) {
				peopleBase.chop(suffix.size());
			}
		}
		const auto peopleLine = inner->add(
			object_ptr<GrayLine>(inner, people),
			style::margins(0, 2, 0, 6));
		if (task.status == TableSend::TaskStatus::Running) {
			countdownLines->push_back({ task.id, peopleBase, peopleLine });
		}
		const auto bar = inner->add(object_ptr<ProgressBarWidget>(inner));
		bar->setProgress(task.sentCount + task.skippedCount, int(task.rows.size()));
		const auto actions = inner->add(
			object_ptr<Ui::RpWidget>(inner),
			style::margins(0, 8, 0, 0));
		actions->resize(1, 28);
		const auto id = task.id;
		auto buttons = std::vector<SoftPillButton*>();
		if (running) {
			buttons.push_back(Ui::CreateChild<SoftPillButton>(
				actions, QString::fromUtf8("暂停"), PillTone::Yellow));
			buttons.back()->setClickedCallback([=] {
				TableSend::Engine::Instance().pause(id);
				refresh();
			});
		} else {
			buttons.push_back(Ui::CreateChild<SoftPillButton>(
				actions, QString::fromUtf8("开始"), PillTone::Green));
			buttons.back()->setClickedCallback([=] {
				const auto err = TableSend::Engine::Instance().validate(id);
				if (!err.isEmpty()) {
					window->uiShow()->showToast(err);
					return;
				}
				TableSend::Engine::Instance().start(id);
				openLive(id);
			});
		}
		if (!task.queue.empty()) {
			buttons.push_back(Ui::CreateChild<SoftPillButton>(
				actions, QString::fromUtf8("看进度"), PillTone::Blue));
			buttons.back()->setClickedCallback([=] { openLive(id); });
		}
		buttons.push_back(Ui::CreateChild<SoftPillButton>(
			actions, QString::fromUtf8("编辑"), PillTone::Green));
		buttons.back()->setClickedCallback([=] { openEdit(id); });
		buttons.push_back(Ui::CreateChild<SoftPillButton>(
			actions, QString::fromUtf8("删除"), PillTone::Red));
		buttons.back()->setClickedCallback([=] {
			TableSend::Engine::Instance().removeTask(id);
			refresh();
		});
		actions->widthValue() | rpl::on_next([=](int width) {
			auto right = width;
			for (auto i = int(buttons.size()) - 1; i >= 0; --i) {
				right -= buttons[i]->width();
				buttons[i]->moveToLeft(right, 1, width);
				right -= 6;
			}
		}, actions->lifetime());
	}
	engine.countdownTicks() | rpl::on_next([=] {
		for (const auto &entry : *countdownLines) {
			const auto *current = TableSend::Engine::Instance().task(entry.id);
			if (!current || !entry.line) {
				continue;
			}
			entry.line->setText(entry.base
				+ QString::fromUtf8(" · 下句 ")
				+ QString::number(current->countdown)
				+ QString::fromUtf8(" 秒后"));
		}
	}, layout->lifetime());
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

	const auto nameRow = layout->add(
		object_ptr<Ui::RpWidget>(layout),
		style::margins(12, 10, 12, 8));
	nameRow->resize(1, 30);
	const auto nameLabel = Ui::CreateChild<Ui::FlatLabel>(
		nameRow,
		QString::fromUtf8("任务名"),
		st::defaultFlatLabel);
	nameLabel->setTextColorOverride(QColor(107, 114, 128));
	const auto name = Ui::CreateChild<QLineEdit>(nameRow);
	StyleLine(name);
	name->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
	name->setText(task->name);
	nameRow->widthValue() | rpl::on_next([=](int width) {
		nameLabel->moveToLeft(0, 6, width);
		name->setGeometry(56, 2, std::max(width - 56, 40), 26);
	}, nameRow->lifetime());
	QObject::connect(name, &QLineEdit::textChanged, [=](const QString &text) {
		auto *current = TableSend::Engine::Instance().task(taskId);
		if (!current) {
			return;
		}
		current->name = text.trimmed().isEmpty()
			? QString::fromUtf8("未命名任务")
			: text.trimmed();
		TableSend::Engine::Instance().saveTask(*current);
	});

	const auto groupsCard = layout->add(
		object_ptr<Card>(layout),
		style::margins(10, 0, 10, 10));
	const auto groupsInner = groupsCard->inner();
	const auto groupsHeader = groupsInner->add(object_ptr<CardHeaderRow>(
		groupsInner,
		QString::fromUtf8("1"),
		QString::fromUtf8("发到哪些群"),
		QString::fromUtf8("可多选 · 已选 ")
			+ QString::number(task->targets.size())
			+ QString::fromUtf8(" 个"),
		QString::fromUtf8("+ 添加群")));
	groupsHeader->setActionCallback([=] {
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
	if (task->targets.empty()) {
		groupsInner->add(
			object_ptr<GrayLine>(
				groupsInner,
				QString::fromUtf8("还没选目标群，点右上角「+ 添加群」选择")),
			style::margins(0, 8, 0, 0));
	}
	for (auto index = 0; index < int(task->targets.size()); ++index) {
		const auto row = groupsInner->add(
			object_ptr<GroupRow>(groupsInner, task->targets[index].title, index),
			style::margins(0, 6, 0, 0));
		row->setRemoveCallback([=] {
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
	const auto tableHeader = tableInner->add(object_ptr<CardHeaderRow>(
		tableInner,
		QString::fromUtf8("2"),
		QString::fromUtf8("导入聊天表格（4列）"),
		QString(),
		task->fileName.isEmpty() ? QString() : QString::fromUtf8("预览内容")));
	tableHeader->setActionCallback([=] {
		window->uiShow()->show(Box([=](not_null<Ui::GenericBox*> box) {
			box->setTitle(rpl::single(QString::fromUtf8("预览内容")));
			auto text = QString();
			const auto *current = TableSend::Engine::Instance().task(taskId);
			if (current) {
				auto shown = 0;
				for (const auto &row : current->rows) {
					if (shown++ >= 20) {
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
	const auto roles = TableSend::TaskRoles(*task);
	const auto importBox = tableInner->add(
		object_ptr<ImportBox>(
			tableInner,
			task->fileName,
			QString::fromUtf8("共 ")
				+ QString::number(task->rows.size())
				+ QString::fromUtf8(" 句话 · ")
				+ QString::number(roles.size())
				+ QString::fromUtf8(" 个发言人"),
			task->fileName.isEmpty()
				? QString::fromUtf8("选择表格")
				: QString::fromUtf8("换一个表")),
		style::margins(0, 8, 0, 0));
	importBox->setActionCallback([=] { PickTable(window, taskId, refresh); });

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
	const auto roleHeader = roleInner->add(object_ptr<CardHeaderRow>(
		roleInner,
		QString::fromUtf8("3"),
		QString::fromUtf8("本机小号分配角色"),
		QString::fromUtf8("已登 ")
			+ QString::number(logged)
			+ QString::fromUtf8(" 号 · 已配 ")
			+ QString::number(mappedCount)
			+ QString::fromUtf8(" 个"),
		QString::fromUtf8("按备注配好")));
	roleHeader->setActionCallback([=] {
		TableSend::Engine::Instance().autoMatch(taskId);
		refresh();
	});

	auto combos = std::make_shared<std::map<std::uint64_t, QComboBox*>>();
	auto accountIndex = 0;
	for (const auto &account : Core::App().domain().orderedAccounts()) {
		if (!account->sessionExists()) {
			continue;
		}
		const auto session = &account->session();
		const auto accountId = session->userId().bare;
		auto muted = false;
		for (const auto &target : task->targets) {
			if (!TableSend::AccountMuted(session, target).isEmpty()) {
				muted = true;
				break;
			}
		}
		const auto busy = TableSend::Engine::Instance().accountBusyTask(accountId, taskId);
		const auto row = roleInner->add(
			object_ptr<AccountRow>(
				roleInner,
				session->user()->name(),
				ReadRemark(session->userId()),
				muted,
				busy.isEmpty() ? QString() : (busy + QString::fromUtf8("占用")),
				accountIndex++),
			style::margins(0, 6, 0, 0));
		auto *combo = row->combo();
		combo->addItem(QString::fromUtf8("不参与"));
		auto selected = 0;
		const auto currentRole = task->accountRole[accountId];
		for (auto i = 0; i < int(roles.size()); ++i) {
			combo->addItem(QString::fromUtf8("表里：") + roles[i]);
			if (roles[i] == currentRole) {
				selected = i + 1;
			}
		}
		combo->setCurrentIndex(selected);
		combo->setStyleSheet(ComboStyle(selected > 0));
		(*combos)[accountId] = combo;
		QObject::connect(combo, QOverload<int>::of(&QComboBox::currentIndexChanged), [=](int index) {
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
						const auto other = combos->find(otherId);
						if (other != combos->end() && other->second) {
							const auto blocked = other->second->blockSignals(true);
							other->second->setCurrentIndex(0);
							other->second->setStyleSheet(ComboStyle(false));
							other->second->blockSignals(blocked);
						}
					}
				}
				current->accountRole[accountId] = role;
			}
			combo->setStyleSheet(ComboStyle(index > 0));
			TableSend::Engine::Instance().saveTask(*current);
		});
	}

	const auto slotCard = layout->add(
		object_ptr<Card>(layout),
		style::margins(10, 0, 10, 10));
	const auto slotInner = slotCard->inner();
	const auto slotHeader = slotInner->add(object_ptr<CardHeaderRow>(
		slotInner,
		QString::fromUtf8("4"),
		QString::fromUtf8("每句隔多久发（分时段）"),
		QString(),
		QString::fromUtf8("+ 添加时段")));
	slotHeader->setActionCallback([=] {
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
		const auto row = slotInner->add(
			object_ptr<SlotRow>(slotInner, task->slots[index]),
			style::margins(0, 6, 0, 0));
		const auto saveSlot = [=] {
			auto *current = TableSend::Engine::Instance().task(taskId);
			if (!current || index >= int(current->slots.size())) {
				return;
			}
			current->slots[index].start = row->start()->text().trimmed();
			current->slots[index].end = row->end()->text().trimmed();
			current->slots[index].minSec = row->minSec()->text().toInt();
			current->slots[index].maxSec = row->maxSec()->text().toInt();
			TableSend::Engine::Instance().saveTask(*current);
		};
		QObject::connect(row->start(), &QLineEdit::editingFinished, saveSlot);
		QObject::connect(row->end(), &QLineEdit::editingFinished, saveSlot);
		QObject::connect(row->minSec(), &QLineEdit::editingFinished, saveSlot);
		QObject::connect(row->maxSec(), &QLineEdit::editingFinished, saveSlot);
		QObject::connect(row->start(), &QLineEdit::textChanged, saveSlot);
		QObject::connect(row->end(), &QLineEdit::textChanged, saveSlot);
		QObject::connect(row->minSec(), &QLineEdit::textChanged, saveSlot);
		QObject::connect(row->maxSec(), &QLineEdit::textChanged, saveSlot);
		row->setRemoveCallback([=] {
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
		style::margins(0, 8, 0, 4));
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
		style::margins(0, 0, 0, 0));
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
		current->name = name->text().trimmed();
		if (current->name.isEmpty()) {
			current->name = QString::fromUtf8("未命名任务");
		}
		TableSend::Engine::Instance().saveTask(*current);
		const auto err = TableSend::Engine::Instance().validate(taskId);
		if (!err.isEmpty()) {
			window->uiShow()->showToast(err);
			return;
		}
		TableSend::Engine::Instance().start(taskId);
		openLive(taskId);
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
	const auto header = inner->add(object_ptr<LiveHeader>(inner, *task));
	header->onPause([=] {
		auto &engine = TableSend::Engine::Instance();
		const auto *current = engine.task(taskId);
		if (current && current->status == TableSend::TaskStatus::Paused) {
			engine.resume(taskId);
		} else {
			engine.pause(taskId);
		}
		refresh();
	});
	header->onSkip([=] {
		TableSend::Engine::Instance().skipCurrent(taskId);
		refresh();
	});
	header->onStop([=] {
		TableSend::Engine::Instance().stop(taskId);
		refresh();
	});
	const auto bar = inner->add(
		object_ptr<ProgressBarWidget>(inner),
		style::margins(0, 8, 0, 6));
	bar->setProgress(task->sentCount + task->skippedCount, int(task->rows.size()));
	const auto meta = inner->add(object_ptr<Ui::RpWidget>(inner));
	meta->resize(1, 20);
	const auto done = task->sentCount + task->skippedCount;
	const auto leftText = QString::fromUtf8("已发 ")
		+ QString::number(done)
		+ QString::fromUtf8(" / ")
		+ QString::number(task->rows.size())
		+ QString::fromUtf8(" 句（成功 ")
		+ QString::number(task->sentCount)
		+ QString::fromUtf8(" · 跳过 ")
		+ QString::number(task->skippedCount)
		+ QString::fromUtf8("）");
	const auto rightText = (task->status == TableSend::TaskStatus::WaitingSlot)
		? (QString::fromUtf8("等待时段 ") + task->waitUntil)
		: (QString::fromUtf8("下句 ")
			+ QString::number(task->countdown)
			+ QString::fromUtf8(" 秒后"));
	const auto left = Ui::CreateChild<Ui::FlatLabel>(meta, leftText, st::defaultFlatLabel);
	left->setTextColorOverride(QColor(107, 114, 128));
	const auto right = Ui::CreateChild<Ui::FlatLabel>(meta, rightText, st::defaultFlatLabel);
	right->setTextColorOverride(QColor(37, 99, 235));
	meta->widthValue() | rpl::on_next([=](int width) {
		left->moveToLeft(0, 0, width);
		right->moveToRight(0, 0, width);
	}, meta->lifetime());

	const auto total = int(task->queue.size());
	auto &page = LivePages()[taskId];
	auto start = page.pageStart;
	if (page.followCursor) {
		start = std::max(0, task->cursor - 5);
		if (start + 30 > total) {
			start = std::max(0, total - 30);
		}
	} else {
		start = std::max(0, std::min(start, std::max(total - 1, 0)));
	}
	page.pageStart = start;
	const auto end = std::min(total, start + 30);
	const auto pagerText = QString::fromUtf8("显示第 ")
		+ QString::number(total ? start + 1 : 0)
		+ QString::fromUtf8(" ~ ")
		+ QString::number(end)
		+ QString::fromUtf8(" 句 / 共 ")
		+ QString::number(total)
		+ QString::fromUtf8(" 句");
	const auto pager = layout->add(
		object_ptr<PagerBar>(layout, pagerText),
		style::margins(12, 0, 12, 8));
	pager->onPrev([=] {
		auto &state = LivePages()[taskId];
		state.followCursor = false;
		state.pageStart = std::max(0, state.pageStart - 30);
		refresh();
	});
	pager->onBack([=] {
		LivePages()[taskId].followCursor = true;
		refresh();
	});
	pager->onNext([=] {
		auto &state = LivePages()[taskId];
		const auto *current = TableSend::Engine::Instance().task(taskId);
		const auto count = current ? int(current->queue.size()) : 0;
		state.followCursor = false;
		state.pageStart = std::min(std::max(count - 30, 0), state.pageStart + 30);
		refresh();
	});

	SentenceHead *activeHead = nullptr;
	for (auto rowIndex = start; rowIndex < end; ++rowIndex) {
		const auto &item = task->queue[rowIndex];
		const auto rowCard = layout->add(
			object_ptr<Card>(layout),
			style::margins(10, 0, 10, 8));
		const auto active = rowIndex == task->cursor
			&& (task->status == TableSend::TaskStatus::Running
				|| item.state == TableSend::RowState::Countdown
				|| item.state == TableSend::RowState::Sending);
		if (item.state == TableSend::RowState::Sent) {
			rowCard->setTone(CardTone::RunningGreen);
		} else if (item.state == TableSend::RowState::Error) {
			rowCard->setTone(CardTone::ErrorRed);
		} else if (active) {
			rowCard->setTone(CardTone::ActiveBlue);
		}
		const auto rowInner = rowCard->inner();
		auto accountName = QString::fromUtf8("未分配");
		for (const auto &account : Core::App().domain().orderedAccounts()) {
			if (account->sessionExists()
				&& account->session().userId().bare == item.accountId) {
				accountName = account->session().user()->name();
				break;
			}
		}
		auto status = QString::fromUtf8("排队中");
		auto statusColor = QColor(107, 114, 128);
		if (item.state == TableSend::RowState::Sent) {
			status = QString::fromUtf8("✓ 已发送 ") + item.sentAt;
			statusColor = QColor(22, 163, 74);
		} else if (item.state == TableSend::RowState::Error) {
			status = QString::fromUtf8("× ") + item.error;
			statusColor = QColor(220, 38, 38);
		} else if (active) {
			status = QString::fromUtf8("⏳ ")
				+ QString::number(task->countdown)
				+ QString::fromUtf8(" 秒后发送");
			statusColor = QColor(37, 99, 235);
		}
		const auto head = rowInner->add(object_ptr<SentenceHead>(
			rowInner,
			QString::fromUtf8("#") + item.row.seq,
			accountName,
			item.row.role,
			status,
			statusColor,
			rowIndex));
		if (active) {
			activeHead = head;
		}
		if (!item.row.replySeq.isEmpty()) {
			rowInner->add(
				object_ptr<ReplyBadge>(
					rowInner,
					QString::fromUtf8("↩ 引用回复 #") + item.row.replySeq),
				style::margins(0, 4, 0, 0));
		}
		rowInner->add(
			object_ptr<BodyText>(rowInner, item.row.text),
			style::margins(0, 4, 0, 0));
		if (item.state == TableSend::RowState::Error
			|| active
			|| item.state == TableSend::RowState::Queued) {
			const auto actionRow = rowInner->add(
				object_ptr<Ui::RpWidget>(rowInner),
				style::margins(0, 4, 0, 0));
			actionRow->resize(1, 22);
			auto label = QString::fromUtf8("从这句开始发");
			if (item.state == TableSend::RowState::Error) {
				label = QString::fromUtf8("换个号重发");
			} else if (active) {
				label = QString::fromUtf8("马上发这句");
			}
			const auto action = Ui::CreateChild<TextLink>(actionRow, label);
			actionRow->widthValue() | rpl::on_next([=](int width) {
				action->moveToRight(0, 0, width);
			}, actionRow->lifetime());
			if (item.state == TableSend::RowState::Error) {
				action->setClickedCallback([=] {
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
			} else if (active) {
				action->setClickedCallback([=] {
					TableSend::Engine::Instance().sendNow(taskId);
					refresh();
				});
			} else {
				action->setClickedCallback([=] {
					TableSend::Engine::Instance().startFrom(taskId, rowIndex);
					refresh();
				});
			}
		}
	}
	TableSend::Engine::Instance().countdownTicks() | rpl::on_next([=] {
		const auto *current = TableSend::Engine::Instance().task(taskId);
		if (!current) {
			return;
		}
		const auto text = (current->status == TableSend::TaskStatus::WaitingSlot)
			? (QString::fromUtf8("等待时段 ") + current->waitUntil)
			: (QString::fromUtf8("下句 ")
				+ QString::number(current->countdown)
				+ QString::fromUtf8(" 秒后"));
		right->setText(text);
		right->resizeToWidth(right->textMaxWidth());
		if (meta->width() > 0) {
			right->moveToRight(0, 0, meta->width());
		}
		if (activeHead) {
			activeHead->setStatus(
				QString::fromUtf8("⏳ ")
					+ QString::number(current->countdown)
					+ QString::fromUtf8(" 秒后发送"),
				QColor(37, 99, 235));
		}
	}, layout->lifetime());
	Ui::AddSkip(layout, 8);
}

} // namespace Settings
