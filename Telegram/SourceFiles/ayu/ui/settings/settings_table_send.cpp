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
		auto border = QColor(0x1F, 0x5A, 0x66, 26);
		auto bar = QColor();
		if (_tone == CardTone::ErrorRed) {
			border = QColor(254, 202, 202);
			bar = QColor(220, 38, 38);
		} else if (_tone == CardTone::ActiveBlue) {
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

class WrapLine final : public Ui::RpWidget {
public:
	WrapLine(QWidget *parent, const QString &text)
	: RpWidget(parent)
	, _text(text) {
		resize(1, 20);
	}

	void setText(const QString &text) {
		_text = text;
		if (width() > 0) {
			resize(width(), resizeGetHeight(width()));
		}
		update();
	}

protected:
	int resizeGetHeight(int newWidth) override {
		const auto bounds = QFontMetrics(st::normalFont).boundingRect(
			QRect(0, 0, std::max(newWidth, 1), 4000),
			Qt::TextWordWrap,
			_text);
		return std::max(bounds.height() + 4, 20);
	}

	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		p.setFont(st::normalFont);
		p.setPen(QColor(107, 114, 128));
		p.drawText(rect(), Qt::TextWordWrap, _text);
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

[[nodiscard]] QString GroupedNumber(int value) {
	auto text = QString::number(value);
	for (auto i = text.size() - 3; i > 0; i -= 3) {
		text.insert(i, QLatin1Char(','));
	}
	return text;
}

class StatTile final : public Ui::RpWidget {
public:
	StatTile(QWidget *parent, const QString &label, const QString &value, QColor color)
	: RpWidget(parent)
	, _label(label)
	, _value(value)
	, _color(color) {
		resize(1, 64);
	}

protected:
	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(QPen(QColor(0x1F, 0x5A, 0x66, 26), 1));
		p.setBrush(QColor(255, 255, 255));
		p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 10, 10);
		p.setPen(QColor(107, 114, 128));
		p.setFont(st::normalFont);
		p.drawText(QRect(8, 8, width() - 16, 18), Qt::AlignLeft | Qt::AlignVCenter, _label);
		p.setPen(_color);
		p.setFont(st::semiboldFont);
		p.drawText(QRect(8, 28, width() - 16, 28), Qt::AlignLeft | Qt::AlignVCenter, _value);
	}

private:
	QString _label;
	QString _value;
	QColor _color;
};

class StatGrid final : public Ui::RpWidget {
public:
	StatGrid(QWidget *parent, int total, int sent, int skipped, int left)
	: RpWidget(parent) {
		resize(1, 64);
		_tiles[0] = Ui::CreateChild<StatTile>(this, QString::fromUtf8("总句数"), GroupedNumber(total), QColor(17, 24, 39));
		_tiles[1] = Ui::CreateChild<StatTile>(this, QString::fromUtf8("已成功"), GroupedNumber(sent), QColor(22, 163, 74));
		_tiles[2] = Ui::CreateChild<StatTile>(this, QString::fromUtf8("已跳过"), GroupedNumber(skipped), QColor(234, 88, 12));
		_tiles[3] = Ui::CreateChild<StatTile>(this, QString::fromUtf8("剩余待发"), GroupedNumber(left), QColor(37, 99, 235));
		for (auto *tile : _tiles) {
			tile->show();
		}
	}

protected:
	int resizeGetHeight(int newWidth) override {
		const auto gap = 8;
		const auto tile = std::max((newWidth - gap * 3) / 4, 40);
		for (auto i = 0; i < 4; ++i) {
			_tiles[i]->setGeometry(i * (tile + gap), 0, tile, 64);
		}
		return 64;
	}

private:
	StatTile *_tiles[4] = { nullptr, nullptr, nullptr, nullptr };
};

class MiniBar final : public Ui::RpWidget {
public:
	MiniBar(QWidget *parent, int value, int total)
	: RpWidget(parent)
	, _value(value)
	, _total(std::max(total, 0)) {
		resize(64, 8);
	}

protected:
	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(229, 231, 235));
		p.drawRoundedRect(rect(), 4, 4);
		if (_total > 0 && _value > 0) {
			const auto width = std::max(4, this->width() * std::min(_value, _total) / _total);
			p.setBrush(QColor(22, 163, 74));
			p.drawRoundedRect(QRect(0, 0, width, height()), 4, 4);
		}
	}

private:
	int _value = 0;
	int _total = 0;
};

class AccountStatRow final : public Ui::RpWidget {
public:
	AccountStatRow(
		QWidget *parent,
		const QString &name,
		const QString &role,
		int sent,
		int skipped,
		int sentTotal,
		const QString &status,
		QColor statusColor,
		const QString &skipReason)
	: RpWidget(parent)
	, _name(name)
	, _role(role)
	, _sent(sent)
	, _skipped(skipped)
	, _status(status)
	, _statusColor(statusColor)
	, _skipReason(skipReason)
	, _bar(Ui::CreateChild<MiniBar>(this, sent, sentTotal)) {
		resize(1, 28);
		_bar->show();
	}

protected:
	int resizeGetHeight(int newWidth) override {
		_bar->setGeometry(std::max(newWidth - 150, 180), 10, 64, 8);
		return 28;
	}

	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		p.setFont(st::semiboldFont);
		p.setPen(QColor(17, 24, 39));
		const auto title = _role.isEmpty()
			? _name
			: (_name + QString::fromUtf8(" (") + _role + QString::fromUtf8(")"));
		const auto sentX = std::max(width() - 220, 120);
		const auto tagWidth = _skipReason.isEmpty()
			? 0
			: (st::normalFont->width(_skipReason) + 12);
		const auto titleLimit = std::max(
			sentX - 8 - (_skipReason.isEmpty() ? 0 : (tagWidth + 6)),
			40);
		const auto shown = Elide(title, st::semiboldFont, titleLimit);
		p.drawText(0, 19, shown);
		if (!_skipReason.isEmpty()) {
			const auto tagX = st::semiboldFont->width(shown) + 6;
			const auto tag = QRect(tagX, 5, tagWidth, 18);
			p.setPen(Qt::NoPen);
			p.setBrush(QColor(254, 226, 226));
			auto hq = PainterHighQualityEnabler(p);
			p.drawRoundedRect(tag, 6, 6);
			p.setPen(QColor(220, 38, 38));
			p.setFont(st::normalFont);
			p.drawText(tag, Qt::AlignCenter, _skipReason);
			p.setFont(st::semiboldFont);
		}
		p.setPen(QColor(22, 163, 74));
		p.drawText(std::max(width() - 220, 120), 19, QString::number(_sent));
		p.setPen(_skipped ? QColor(234, 88, 12) : QColor(107, 114, 128));
		p.drawText(std::max(width() - 180, 150), 19, QString::number(_skipped));
		p.setPen(_statusColor);
		p.setFont(st::normalFont);
		p.drawText(width() - st::normalFont->width(_status), 19, _status);
	}

private:
	QString _name;
	QString _role;
	int _sent = 0;
	int _skipped = 0;
	QString _status;
	QColor _statusColor;
	QString _skipReason;
	MiniBar *_bar = nullptr;
};

class TaskPill final : public Ui::AbstractButton {
public:
	TaskPill(QWidget *parent, const QString &text, bool current, bool running)
	: AbstractButton(parent)
	, _text(text)
	, _current(current)
	, _running(running) {
		resize(st::normalFont->width(text) + 22, 26);
	}

protected:
	void paintEvent(QPaintEvent *) override {
		auto p = Painter(this);
		auto hq = PainterHighQualityEnabler(p);
		p.setPen(QPen(_current ? QColor(22, 163, 74) : QColor(209, 213, 219), 1));
		p.setBrush(_current ? QColor(22, 163, 74) : QColor(255, 255, 255));
		p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 13, 13);
		p.setPen(Qt::NoPen);
		p.setBrush(_current ? QColor(255, 255, 255) : (_running ? QColor(22, 163, 74) : QColor(156, 163, 175)));
		p.drawEllipse(QRect(8, 9, 8, 8));
		p.setPen(_current ? QColor(255, 255, 255) : QColor(55, 65, 81));
		p.setFont(st::normalFont);
		p.drawText(QRect(20, 0, width() - 24, height()), Qt::AlignVCenter | Qt::AlignLeft, _text);
	}

private:
	QString _text;
	bool _current = false;
	bool _running = false;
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
		WrapLine *line = nullptr;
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
		auto people = QString();
		auto assignedPreview = 0;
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
			assignedPreview = assigned;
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
		people = QString::fromUtf8("参与小号（共 ")
			+ QString::number(assignedPreview)
			+ QString::fromUtf8(" 个）：")
			+ people;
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
			object_ptr<WrapLine>(inner, people),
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
		buttons.push_back(Ui::CreateChild<SoftPillButton>(
			actions, QString::fromUtf8("查看进度"), PillTone::Blue));
		buttons.back()->setClickedCallback([=] {
			TableSend::Engine::Instance().ensureQueue(id);
			openLive(id);
		});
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
		Fn<void(QString)> openLive,
		Fn<void()> refresh) {
	auto &engine = TableSend::Engine::Instance();
	engine.ensureQueue(taskId);
	const auto *task = engine.task(taskId);
	if (!task) {
		return;
	}
	if (engine.tasks().size() >= 2) {
		const auto pills = layout->add(
			object_ptr<Ui::RpWidget>(layout),
			style::margins(10, 8, 10, 4));
		auto buttons = std::vector<TaskPill*>();
		auto width = 0;
		for (const auto &item : engine.tasks()) {
			const auto total = std::max(int(item.rows.size()), 1);
			const auto done = item.sentCount + item.skippedCount;
			auto label = item.name + QString::fromUtf8(" ");
			if (item.status == TableSend::TaskStatus::Idle) {
				label += QString::fromUtf8("待开始");
			} else {
				label += QString::number(done * 100 / total) + QString::fromUtf8("%");
			}
			const auto running = item.status == TableSend::TaskStatus::Running
				|| item.status == TableSend::TaskStatus::WaitingSlot;
			const auto pill = Ui::CreateChild<TaskPill>(
				pills,
				label,
				item.id == taskId,
				running);
			const auto id = item.id;
			pill->setClickedCallback([=] { openLive(id); });
			pill->show();
			buttons.push_back(pill);
			width += pill->width() + 6;
		}
		pills->resize(std::max(width, 1), 30);
		auto left = 0;
		for (auto *pill : buttons) {
			pill->moveToLeft(left, 2, std::max(width, 1));
			left += pill->width() + 6;
		}
	}

	const auto card = layout->add(
		object_ptr<Card>(layout),
		style::margins(10, 8, 10, 10));
	const auto inner = card->inner();
	const auto header = inner->add(object_ptr<LiveHeader>(inner, *task));
	header->onPause([=] {
		auto &currentEngine = TableSend::Engine::Instance();
		const auto *current = currentEngine.task(taskId);
		if (current && current->status == TableSend::TaskStatus::Paused) {
			currentEngine.resume(taskId);
		} else {
			currentEngine.pause(taskId);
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
	const auto total = int(task->rows.size());
	const auto done = task->sentCount + task->skippedCount;
	bar->setProgress(done, total);
	const auto meta = inner->add(object_ptr<Ui::RpWidget>(inner));
	meta->resize(1, 20);
	const auto percent = total
		? QString::number(done * 100.0 / total, 'f', 1)
		: QString::fromUtf8("0.0");
	const auto leftText = QString::fromUtf8("总进度 ")
		+ percent
		+ QString::fromUtf8("%（已处理 ")
		+ QString::number(done)
		+ QString::fromUtf8(" / ")
		+ QString::number(total)
		+ QString::fromUtf8(" 句）");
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

	layout->add(
		object_ptr<StatGrid>(
			layout,
			total,
			task->sentCount,
			task->skippedCount,
			std::max(total - done, 0)),
		style::margins(10, 0, 10, 10));

	const auto nextCard = layout->add(
		object_ptr<Card>(layout),
		style::margins(10, 0, 10, 10));
	nextCard->setTone(CardTone::ActiveBlue);
	const auto nextInner = nextCard->inner();
	const auto finished = task->queue.empty()
		|| task->cursor < 0
		|| task->cursor >= int(task->queue.size());
	auto nextTitle = QString::fromUtf8("全部句子已处理完成");
	auto nextBody = QString();
	auto nextWait = QString();
	if (!finished) {
		const auto &item = task->queue[task->cursor];
		auto accountName = QString::fromUtf8("未分配");
		for (const auto &account : Core::App().domain().orderedAccounts()) {
			if (account->sessionExists()
				&& account->session().userId().bare == item.accountId) {
				accountName = account->session().user()->name();
				break;
			}
		}
		nextTitle = QString::fromUtf8("下一句：#")
			+ item.row.seq
			+ QString::fromUtf8(" · ")
			+ accountName
			+ QString::fromUtf8("（表里：")
			+ item.row.role
			+ QString::fromUtf8("）");
		nextBody = QString::fromUtf8("「") + item.row.text + QString::fromUtf8("」");
		nextWait = QString::fromUtf8("⏳ ")
			+ QString::number(task->countdown)
			+ QString::fromUtf8(" 秒后发送");
	}
	const auto nextHead = nextInner->add(object_ptr<Ui::RpWidget>(nextInner));
	nextHead->resize(1, 22);
	const auto nextTitleLabel = Ui::CreateChild<Ui::FlatLabel>(
		nextHead,
		nextTitle,
		st::defaultFlatLabel);
	nextTitleLabel->setTextColorOverride(QColor(37, 99, 235));
	const auto nextWaitLabel = Ui::CreateChild<Ui::FlatLabel>(
		nextHead,
		nextWait,
		st::defaultFlatLabel);
	nextWaitLabel->setTextColorOverride(QColor(37, 99, 235));
	nextHead->widthValue() | rpl::on_next([=](int width) {
		nextTitleLabel->moveToLeft(0, 0, width);
		nextWaitLabel->moveToRight(0, 0, width);
	}, nextHead->lifetime());
	if (!nextBody.isEmpty()) {
		nextInner->add(
			object_ptr<GrayLine>(nextInner, nextBody),
			style::margins(0, 4, 0, 0));
	}
	const auto jumpRow = nextInner->add(
		object_ptr<Ui::RpWidget>(nextInner),
		style::margins(0, 6, 0, 0));
	jumpRow->resize(1, 28);
	const auto jumpLabel = Ui::CreateChild<Ui::FlatLabel>(
		jumpRow,
		QString::fromUtf8("从第"),
		st::defaultFlatLabel);
	const auto jumpField = Ui::CreateChild<QLineEdit>(jumpRow);
	StyleLine(jumpField);
	jumpField->setFixedWidth(56);
	const auto jumpTail = Ui::CreateChild<Ui::FlatLabel>(
		jumpRow,
		QString::fromUtf8("句开始"),
		st::defaultFlatLabel);
	const auto jumpButton = Ui::CreateChild<SoftPillButton>(
		jumpRow,
		QString::fromUtf8("跳转"),
		PillTone::Blue);
	const auto sendButton = Ui::CreateChild<SoftPillButton>(
		jumpRow,
		QString::fromUtf8("马上发这句"),
		PillTone::Blue);
	jumpRow->widthValue() | rpl::on_next([=](int width) {
		jumpLabel->moveToLeft(0, 4, width);
		jumpField->setGeometry(jumpLabel->width() + 6, 1, 56, 26);
		jumpTail->moveToLeft(jumpLabel->width() + 68, 4, width);
		sendButton->moveToRight(0, 1, width);
		jumpButton->moveToRight(sendButton->width() + 6, 1, width);
	}, jumpRow->lifetime());
	jumpButton->setClickedCallback([=] {
		const auto *current = TableSend::Engine::Instance().task(taskId);
		if (!current) {
			return;
		}
		const auto typed = jumpField->text().trimmed();
		auto index = typed.toInt() - 1;
		if (index < 0 || index >= int(current->queue.size())) {
			index = -1;
			for (auto i = 0; i < int(current->queue.size()); ++i) {
				if (current->queue[i].row.seq == typed) {
					index = i;
					break;
				}
			}
		}
		if (index < 0) {
			window->uiShow()->showToast(QString::fromUtf8("请输入有效的句号"));
			return;
		}
		TableSend::Engine::Instance().startFrom(taskId, index);
		refresh();
	});
	sendButton->setClickedCallback([=] {
		TableSend::Engine::Instance().sendNow(taskId);
		refresh();
	});

	const auto stats = layout->add(
		object_ptr<Card>(layout),
		style::margins(10, 0, 10, 10));
	const auto statsInner = stats->inner();
	const auto statsHead = statsInner->add(object_ptr<Ui::RpWidget>(statsInner));
	statsHead->resize(1, 22);
	const auto statsTitle = Ui::CreateChild<Ui::FlatLabel>(
		statsHead,
		QString::fromUtf8("各小号发送数据统计"),
		st::defaultFlatLabel);
	const auto statsHint = Ui::CreateChild<Ui::FlatLabel>(
		statsHead,
		QString::fromUtf8("实时刷新 · 无列表负担"),
		st::defaultFlatLabel);
	statsHint->setTextColorOverride(QColor(107, 114, 128));
	statsHead->widthValue() | rpl::on_next([=](int width) {
		statsTitle->moveToLeft(0, 0, width);
		statsHint->moveToRight(0, 0, width);
	}, statsHead->lifetime());
	statsInner->add(
		object_ptr<GrayLine>(
			statsInner,
			QString::fromUtf8("小号（角色）    已发    跳过    占比    状态")),
		style::margins(0, 6, 0, 0));
	const auto sentTotal = std::max(task->sentCount, 1);
	for (const auto &account : Core::App().domain().orderedAccounts()) {
		if (!account->sessionExists()) {
			continue;
		}
		const auto accountId = account->session().userId().bare;
		const auto mapped = task->accountRole.find(accountId);
		if (mapped == task->accountRole.end() || mapped->second.isEmpty()) {
			continue;
		}
		auto muted = false;
		for (const auto &target : task->targets) {
			if (!TableSend::AccountMuted(&account->session(), target).isEmpty()) {
				muted = true;
				break;
			}
		}
		const auto skipReason = task->lastSkipReasonByAccount.value(accountId);
		auto status = QString::fromUtf8("● 正常");
		auto statusColor = QColor(22, 163, 74);
		if (muted || skipReason == QString::fromUtf8("被禁言")) {
			status = QString::fromUtf8("● 禁言");
			statusColor = QColor(220, 38, 38);
		} else if (!skipReason.isEmpty()) {
			status = QString::fromUtf8("● 异常");
			statusColor = QColor(220, 38, 38);
		}
		statsInner->add(
			object_ptr<AccountStatRow>(
				statsInner,
				account->session().user()->name(),
				mapped->second,
				task->sentByAccount.value(accountId),
				task->skippedByAccount.value(accountId),
				sentTotal,
				status,
				statusColor,
				skipReason),
			style::margins(0, 4, 0, 0));
	}
	statsInner->add(
		object_ptr<AccountStatRow>(
			statsInner,
			QString::fromUtf8("未分配角色"),
			QString(),
			0,
			task->skippedUnassigned,
			sentTotal,
			QString::fromUtf8("自动跳过"),
			QColor(107, 114, 128),
			QString()),
		style::margins(0, 4, 0, 0));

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
		if (!finished) {
			nextWaitLabel->setText(
				QString::fromUtf8("⏳ ")
					+ QString::number(current->countdown)
					+ QString::fromUtf8(" 秒后发送"));
			nextWaitLabel->resizeToWidth(nextWaitLabel->textMaxWidth());
			if (nextHead->width() > 0) {
				nextWaitLabel->moveToRight(0, 0, nextHead->width());
			}
		}
	}, layout->lifetime());
	Ui::AddSkip(layout, 8);
}

} // namespace Settings
