// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/user_relay/table_send.h"

#include "api/api_common.h"
#include "apiwrap.h"
#include "ayu/features/user_relay/relay_errors.h"
#include "ayu/libs/json.hpp"
#include "base/random.h"
#include "base/timer.h"
#include "core/application.h"
#include "core/core_settings.h"
#include "data/data_chat_participant_status.h"
#include "data/data_peer.h"
#include "data/data_peer_id.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "settings.h"

#include <QtCore/QDateTime>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QHash>
#include <QtCore/QSaveFile>
#include <QtCore/QSet>
#include <QtCore/QTextCodec>
#include <QtCore/QTime>
#include <QtCore/QUuid>
#include <QtCore/QXmlStreamReader>

#include "base/zlib_help.h"

#include <algorithm>

namespace TableSend {

class TaskTimer {
public:
	base::Timer timer;
};

namespace {

using json = nlohmann::json;

[[nodiscard]] QString Path() {
	return cWorkingDir() + u"tdata/ayu_table_send.json"_q;
}

[[nodiscard]] QString ReadRemark(UserId userId) {
	const auto key = QByteArray("ayu_account_remark_")
		+ QByteArray::number(qulonglong(userId.bare));
	return QString::fromUtf8(
		Core::App().settings().readPref<QByteArray>(
			std::string_view(key.constData(), key.size())));
}

[[nodiscard]] QString DecodeBytes(const QByteArray &bytes) {
	auto data = bytes;
	if (data.startsWith("\xEF\xBB\xBF")) {
		return QString::fromUtf8(data.mid(3));
	}
	auto *utf8 = QTextCodec::codecForName("UTF-8");
	auto state = QTextCodec::ConverterState();
	const auto text = utf8
		? utf8->toUnicode(data.constData(), data.size(), &state)
		: QString::fromUtf8(data);
	if (state.invalidChars == 0) {
		return text;
	}
	auto *gbk = QTextCodec::codecForName("GB18030");
	if (!gbk) {
		gbk = QTextCodec::codecForName("GBK");
	}
	return gbk ? gbk->toUnicode(data) : QString::fromLocal8Bit(data);
}

[[nodiscard]] std::vector<QStringList> ParseCsv(const QString &text, QChar separator) {
	auto rows = std::vector<QStringList>();
	auto row = QStringList();
	auto cell = QString();
	auto quoted = false;
	for (auto i = 0; i < text.size(); ++i) {
		const auto ch = text.at(i);
		if (quoted) {
			if (ch == QLatin1Char('"')) {
				if (i + 1 < text.size() && text.at(i + 1) == QLatin1Char('"')) {
					cell += QLatin1Char('"');
					++i;
				} else {
					quoted = false;
				}
			} else {
				cell += ch;
			}
			continue;
		}
		if (ch == QLatin1Char('"')) {
			quoted = true;
		} else if (ch == separator) {
			row.push_back(cell.trimmed());
			cell.clear();
		} else if (ch == QLatin1Char('\n') || ch == QLatin1Char('\r')) {
			if (ch == QLatin1Char('\r')
				&& i + 1 < text.size()
				&& text.at(i + 1) == QLatin1Char('\n')) {
				++i;
			}
			row.push_back(cell.trimmed());
			cell.clear();
			if (!(row.size() == 1 && row.front().isEmpty())) {
				rows.push_back(row);
			}
			row.clear();
		} else {
			cell += ch;
		}
	}
	if (!cell.isEmpty() || !row.isEmpty()) {
		row.push_back(cell.trimmed());
		rows.push_back(row);
	}
	return rows;
}

[[nodiscard]] int ColumnIndex(const QString &ref) {
	auto index = 0;
	for (const auto ch : ref) {
		if (!ch.isLetter()) {
			break;
		}
		index = index * 26 + (ch.toUpper().unicode() - QLatin1Char('A').unicode() + 1);
	}
	return index - 1;
}

[[nodiscard]] QString ReadZipEntry(zlib::FileToRead &zip, const char *name) {
	const auto bytes = zip.readFileContent(
		name,
		zlib::kCaseInsensitive,
		256 * 1024 * 1024);
	return QString::fromUtf8(bytes);
}

[[nodiscard]] std::vector<QString> ParseSharedStrings(const QString &xml) {
	auto result = std::vector<QString>();
	auto reader = QXmlStreamReader(xml);
	auto current = QString();
	auto inItem = false;
	while (!reader.atEnd()) {
		reader.readNext();
		if (reader.isStartElement() && reader.name() == QStringLiteral("si")) {
			inItem = true;
			current.clear();
		} else if (inItem && reader.isStartElement() && reader.name() == QStringLiteral("t")) {
			current += reader.readElementText();
		} else if (reader.isEndElement() && reader.name() == QStringLiteral("si")) {
			result.push_back(current);
			inItem = false;
		}
	}
	return result;
}

[[nodiscard]] std::vector<QStringList> ParseSheet(
		const QString &xml,
		const std::vector<QString> &shared) {
	auto rows = std::vector<QStringList>();
	auto reader = QXmlStreamReader(xml);
	auto row = QStringList();
	auto cell = QString();
	auto column = 0;
	auto type = QString();
	while (!reader.atEnd()) {
		reader.readNext();
		if (reader.isStartElement() && reader.name() == QStringLiteral("row")) {
			row.clear();
		} else if (reader.isStartElement() && reader.name() == QStringLiteral("c")) {
			column = ColumnIndex(reader.attributes().value(QStringLiteral("r")).toString());
			type = reader.attributes().value(QStringLiteral("t")).toString();
			cell.clear();
		} else if (reader.isStartElement()
			&& (reader.name() == QStringLiteral("v")
				|| reader.name() == QStringLiteral("t"))) {
			cell += reader.readElementText();
		} else if (reader.isEndElement() && reader.name() == QStringLiteral("c")) {
			if (type == QStringLiteral("s")) {
				auto ok = false;
				const auto index = cell.toInt(&ok);
				if (ok && index >= 0 && index < int(shared.size())) {
					cell = shared[index];
				}
			}
			if (column >= 0) {
				while (row.size() <= column) {
					row.push_back(QString());
				}
				row[column] = cell.trimmed();
			}
		} else if (reader.isEndElement() && reader.name() == QStringLiteral("row")) {
			if (!row.isEmpty()) {
				rows.push_back(row);
			}
		}
	}
	return rows;
}

[[nodiscard]] bool HeaderRow(const QStringList &row) {
	const auto joined = row.join(QString());
	return joined.contains(QString::fromUtf8("序号"))
		|| joined.contains(QString::fromUtf8("谁来说"))
		|| joined.contains(QString::fromUtf8("角色"))
		|| joined.contains(QString::fromUtf8("发言"))
		|| joined.contains(QString::fromUtf8("内容"));
}

[[nodiscard]] QString Cell(const QStringList &row, int index) {
	return (index >= 0 && index < row.size()) ? row.at(index) : QString();
}

[[nodiscard]] std::vector<Row> RowsFromTable(const std::vector<QStringList> &table) {
	auto rows = std::vector<Row>();
	auto start = 0;
	if (!table.empty() && HeaderRow(table.front())) {
		start = 1;
	}
	rows.reserve(table.size() > size_t(start) ? table.size() - size_t(start) : 0);
	auto index = 0;
	for (auto i = start; i < int(table.size()); ++i) {
		const auto &cells = table[i];
		const auto text = Cell(cells, 2);
		if (text.isEmpty()) {
			continue;
		}
		++index;
		auto row = Row();
		row.seq = Cell(cells, 0);
		if (row.seq.isEmpty()) {
			row.seq = QString::number(index);
		}
		row.role = Cell(cells, 1);
		row.text = text;
		row.replySeq = Cell(cells, 3);
		rows.push_back(std::move(row));
	}
	return rows;
}

[[nodiscard]] int MinutesOf(const QString &text) {
	const auto parts = text.trimmed().split(QLatin1Char(':'));
	if (parts.size() < 2) {
		return -1;
	}
	auto okHour = false;
	auto okMinute = false;
	const auto hour = parts[0].toInt(&okHour);
	const auto minute = parts[1].toInt(&okMinute);
	if (!okHour || !okMinute || hour < 0 || hour > 23 || minute < 0 || minute > 59) {
		return -1;
	}
	return hour * 60 + minute;
}

[[nodiscard]] bool SlotContains(const TimeSlot &slot, int now) {
	const auto start = MinutesOf(slot.start);
	const auto end = MinutesOf(slot.end);
	if (start < 0 || end < 0) {
		return false;
	}
	if (start == end) {
		return true;
	}
	if (start < end) {
		return now >= start && now < end;
	}
	return now >= start || now < end;
}

[[nodiscard]] const TimeSlot *ActiveSlot(const ScriptTask &task, int now) {
	for (const auto &slot : task.slots) {
		if (SlotContains(slot, now)) {
			return &slot;
		}
	}
	return nullptr;
}

[[nodiscard]] int SecondsUntilNextSlot(const ScriptTask &task, int now) {
	auto best = -1;
	for (const auto &slot : task.slots) {
		const auto start = MinutesOf(slot.start);
		if (start < 0) {
			continue;
		}
		auto delta = start - now;
		if (delta <= 0) {
			delta += 24 * 60;
		}
		if (best < 0 || delta < best) {
			best = delta;
		}
	}
	if (best < 0) {
		return 60;
	}
	const auto seconds = best * 60 - QTime::currentTime().second();
	return std::max(seconds, 1);
}

[[nodiscard]] QString NextSlotStart(const ScriptTask &task, int now) {
	auto best = -1;
	auto text = QString();
	for (const auto &slot : task.slots) {
		const auto start = MinutesOf(slot.start);
		if (start < 0) {
			continue;
		}
		auto delta = start - now;
		if (delta <= 0) {
			delta += 24 * 60;
		}
		if (best < 0 || delta < best) {
			best = delta;
			text = slot.start;
		}
	}
	return text;
}

[[nodiscard]] int RandomBetween(int minimum, int maximum) {
	const auto low = std::max(minimum, 0);
	const auto high = std::max(maximum, low);
	const auto span = high - low;
	return low + (span ? int(base::RandomIndex(span + 1)) : 0);
}

[[nodiscard]] QString GroupKey(std::uint64_t peerId) {
	return QString::number(qulonglong(peerId));
}

[[nodiscard]] std::int64_t MessageIdFromUpdates(
		const MTPUpdates &updates,
		std::uint64_t peerId) {
	auto found = std::int64_t(0);
	const auto take = [&](const MTPMessage &message) {
		if (message.type() != mtpc_message) {
			return;
		}
		const auto &data = message.c_message();
		if (peerFromMTP(data.vpeer_id()).value == peerId) {
			found = data.vid().v;
		}
	};
	updates.match([&](const MTPDupdates &data) {
		for (const auto &update : data.vupdates().v) {
			update.match([&](const MTPDupdateNewMessage &item) {
				take(item.vmessage());
			}, [&](const MTPDupdateNewChannelMessage &item) {
				take(item.vmessage());
			}, [](const auto &) {
			});
		}
	}, [&](const MTPDupdatesCombined &data) {
		for (const auto &update : data.vupdates().v) {
			update.match([&](const MTPDupdateNewMessage &item) {
				take(item.vmessage());
			}, [&](const MTPDupdateNewChannelMessage &item) {
				take(item.vmessage());
			}, [](const auto &) {
			});
		}
	}, [](const auto &) {
	});
	return found;
}

[[nodiscard]] std::vector<TimeSlot> DefaultSlots() {
	auto slots = std::vector<TimeSlot>();
	slots.push_back({ QString::fromUtf8("09:00"), QString::fromUtf8("23:00"), 8, 20 });
	slots.push_back({ QString::fromUtf8("00:00"), QString::fromUtf8("09:00"), 60, 180 });
	return slots;
}

void FillRoles(ScriptTask &task) {
	task.roles.clear();
	auto seen = QSet<QString>();
	task.roles.reserve(16);
	for (const auto &row : task.rows) {
		if (row.role.isEmpty() || seen.contains(row.role)) {
			continue;
		}
		seen.insert(row.role);
		task.roles.push_back(row.role);
	}
}

[[nodiscard]] bool ReadTableFile(
		const QString &path,
		std::vector<Row> &rows,
		QString &error) {
	auto file = QFile(path);
	if (!file.open(QIODevice::ReadOnly)) {
		error = QString::fromUtf8("打不开这个文件");
		return false;
	}
	const auto bytes = file.readAll();
	auto table = std::vector<QStringList>();
	const auto suffix = QFileInfo(path).suffix().toLower();
	if (suffix == QStringLiteral("xlsx")) {
		auto zip = zlib::FileToRead(bytes);
		const auto shared = ParseSharedStrings(
			ReadZipEntry(zip, "xl/sharedStrings.xml"));
		const auto sheet = ReadZipEntry(zip, "xl/worksheets/sheet1.xml");
		if (sheet.isEmpty()) {
			error = QString::fromUtf8("这个 Excel 里没有可读取的工作表");
			return false;
		}
		table = ParseSheet(sheet, shared);
	} else {
		const auto separator = (suffix == QStringLiteral("tsv"))
			? QLatin1Char('\t')
			: QLatin1Char(',');
		table = ParseCsv(DecodeBytes(bytes), separator);
	}
	rows = RowsFromTable(table);
	if (rows.empty()) {
		error = QString::fromUtf8("表格里没有可发送的内容");
		return false;
	}
	return true;
}

} // namespace

Engine &Engine::Instance() {
	static auto engine = Engine();
	return engine;
}

Engine::Engine() = default;

Engine::~Engine() = default;

void Engine::ensureStarted() {
	if (!_loaded) {
		load();
		_loaded = true;
	}
}

const std::vector<ScriptTask> &Engine::tasks() const {
	return _tasks;
}

ScriptTask *Engine::task(const QString &id) {
	for (auto &item : _tasks) {
		if (item.id == id) {
			return &item;
		}
	}
	return nullptr;
}

const ScriptTask *Engine::task(const QString &id) const {
	for (const auto &item : _tasks) {
		if (item.id == id) {
			return &item;
		}
	}
	return nullptr;
}

QString Engine::createTask() {
	ensureStarted();
	auto task = ScriptTask();
	task.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
	task.name = QString::fromUtf8("未命名任务");
	task.slots = DefaultSlots();
	_tasks.push_back(std::move(task));
	save();
	bump();
	return _tasks.back().id;
}

void Engine::removeTask(const QString &id) {
	stop(id);
	_tasks.erase(std::remove_if(_tasks.begin(), _tasks.end(), [&](const ScriptTask &task) {
		return task.id == id;
	}), _tasks.end());
	_timers.erase(id);
	_pending.erase(id);
	save();
	bump();
}

void Engine::saveTask(const ScriptTask &task) {
	if (auto *current = this->task(task.id)) {
		current->name = task.name;
		current->targets = task.targets;
		current->excelPath = task.excelPath;
		current->fileName = task.fileName;
		current->accountRole = task.accountRole;
		current->slots = task.slots;
		current->autoReply = task.autoReply;
		current->skipOnMuted = task.skipOnMuted;
		if (current->rows.empty() && !task.rows.empty()) {
			current->rows = task.rows;
			current->roles = task.roles;
		}
		rebuildRoleIndex(*current);
	}
	save();
	bump();
}

QString Engine::importError() const {
	return _importError;
}

bool Engine::importFile(const QString &id, const QString &path) {
	_importError.clear();
	auto *task = this->task(id);
	if (!task) {
		_importError = QString::fromUtf8("找不到这个任务");
		return false;
	}
	auto rows = std::vector<Row>();
	if (!ReadTableFile(path, rows, _importError)) {
		return false;
	}
	task->rows = std::move(rows);
	FillRoles(*task);
	const auto suffix = QFileInfo(path).suffix().toLower();
	const auto stored = cWorkingDir()
		+ u"tdata/ayu_table_"_q
		+ id
		+ u"."_q
		+ (suffix.isEmpty() ? u"csv"_q : suffix);
	if (QFileInfo(path).absoluteFilePath() != QFileInfo(stored).absoluteFilePath()) {
		QFile::remove(stored);
		if (!QFile::copy(path, stored)) {
			task->excelPath = path;
		} else {
			task->excelPath = stored;
		}
	} else {
		task->excelPath = path;
	}
	task->fileName = QFileInfo(path).fileName();
	task->queue.clear();
	task->sentIds.clear();
	task->cursor = 0;
	task->sentCount = 0;
	task->skippedCount = 0;
	clearAccountStats(*task);
	task->status = TaskStatus::Idle;
	if (task->name.isEmpty() || task->name == QString::fromUtf8("未命名任务")) {
		task->name = QFileInfo(path).completeBaseName();
	}
	autoMatch(id);
	save();
	bump();
	return true;
}

void Engine::autoMatch(const QString &id) {
	auto *task = this->task(id);
	if (!task) {
		return;
	}
	if (task->roles.empty() && !task->rows.empty()) {
		FillRoles(*task);
	}
	rebuildRoleIndex(*task);
	for (const auto &account : Core::App().domain().orderedAccounts()) {
		if (!account->sessionExists()) {
			continue;
		}
		const auto &session = account->session();
		const auto accountId = session.userId().bare;
		if (!task->accountRole[accountId].isEmpty()) {
			continue;
		}
		const auto remark = ReadRemark(session.userId());
		const auto name = session.user()->name();
		for (const auto &role : task->roles) {
			if (task->roleAccount.contains(role)) {
				continue;
			}
			if (remark == role || name == role
				|| (!remark.isEmpty() && remark.contains(role))
				|| name.contains(role)) {
				task->accountRole[accountId] = role;
				task->roleAccount.insert(role, accountId);
				break;
			}
		}
	}
	save();
	bump();
}

QString Engine::validate(const QString &id) const {
	const auto *task = this->task(id);
	if (!task) {
		return QString::fromUtf8("找不到这个任务");
	} else if (task->targets.empty()) {
		return QString::fromUtf8("请先添加至少 1 个目标群");
	} else if (task->rows.empty()) {
		return QString::fromUtf8("请先导入聊天表格");
	} else if (task->slots.empty()) {
		return QString::fromUtf8("请至少留一个发送时段");
	}
	auto assigned = 0;
	for (const auto &[accountId, role] : task->accountRole) {
		if (!role.isEmpty()) {
			++assigned;
		}
	}
	if (!assigned) {
		return QString::fromUtf8("请至少给 1 个小号分配表格角色");
	}
	auto sendable = 0;
	for (const auto &row : task->rows) {
		if (accountForRole(*task, row.role)) {
			++sendable;
			break;
		}
	}
	if (!sendable) {
		return QString::fromUtf8("当前分配的小号在表格里没有对应的发言行");
	}
	return QString();
}

void Engine::start(const QString &id) {
	auto *task = this->task(id);
	if (!task) {
		return;
	}
	const auto error = validate(id);
	if (!error.isEmpty()) {
		_importError = error;
		bump();
		return;
	}
	rebuildRoleIndex(*task);
	const auto resume = task->queue.size() == task->rows.size()
		&& !task->rows.empty()
		&& task->cursor > 0
		&& task->cursor < int(task->queue.size())
		&& task->status != TaskStatus::Finished;
	if (!resume) {
		rebuildQueue(*task);
		task->sentIds.clear();
		task->cursor = 0;
		task->sentCount = 0;
		task->skippedCount = 0;
		clearAccountStats(*task);
	} else {
		for (auto &item : task->queue) {
			if (item.state == RowState::Queued || item.state == RowState::Countdown) {
				item.accountId = accountForRole(*task, item.row.role);
			}
		}
	}
	task->status = TaskStatus::Running;
	_pending[id] = 0;
	save();
	pump(id);
}

void Engine::pause(const QString &id) {
	auto *task = this->task(id);
	if (!task || (task->status != TaskStatus::Running && task->status != TaskStatus::WaitingSlot)) {
		return;
	}
	task->status = TaskStatus::Paused;
	if (const auto timer = _timers.find(id); timer != _timers.end()) {
		timer->second->timer.cancel();
	}
	save();
	bump();
}

void Engine::resume(const QString &id) {
	auto *task = this->task(id);
	if (!task || task->status != TaskStatus::Paused) {
		return;
	}
	task->status = TaskStatus::Running;
	pump(id);
}

void Engine::stop(const QString &id) {
	auto *task = this->task(id);
	if (!task) {
		return;
	}
	if (const auto timer = _timers.find(id); timer != _timers.end()) {
		timer->second->timer.cancel();
	}
	if (task->status == TaskStatus::Running
		|| task->status == TaskStatus::Paused
		|| task->status == TaskStatus::WaitingSlot) {
		task->status = TaskStatus::Stopped;
	}
	task->countdown = 0;
	_pending[id] = 0;
	save();
	bump();
}

void Engine::skipCurrent(const QString &id) {
	auto *task = this->task(id);
	if (!task || task->cursor < 0 || task->cursor >= int(task->queue.size())) {
		return;
	}
	if (const auto timer = _timers.find(id); timer != _timers.end()) {
		timer->second->timer.cancel();
	}
	_pending[id] = 0;
	auto &item = task->queue[task->cursor];
	if (item.state != RowState::Error) {
		++task->skippedCount;
		noteSkip(*task, item.accountId);
	}
	item.state = RowState::Error;
	item.error = QString::fromUtf8("已手动跳过");
	++task->cursor;
	if (task->status == TaskStatus::Running || task->status == TaskStatus::WaitingSlot) {
		pump(id);
	} else {
		save();
		bump();
	}
}

void Engine::sendNow(const QString &id) {
	auto *task = this->task(id);
	if (!task || task->status != TaskStatus::Running || _pending[id] > 0) {
		return;
	}
	if (const auto timer = _timers.find(id); timer != _timers.end()) {
		timer->second->timer.cancel();
	}
	task->countdown = 0;
	if (task->cursor >= 0 && task->cursor < int(task->queue.size())) {
		sendRow(id, task->cursor, task->queue[task->cursor].accountId, true);
	}
}

void Engine::startFrom(const QString &id, int index) {
	auto *task = this->task(id);
	if (!task) {
		return;
	}
	ensureQueue(id);
	task = this->task(id);
	if (!task || index < 0 || index >= int(task->queue.size())) {
		return;
	}
	task->cursor = index;
	recountAccountStats(*task);
	task->status = TaskStatus::Running;
	pump(id);
}

void Engine::ensureQueue(const QString &id) {
	auto *task = this->task(id);
	if (!task || task->rows.empty()) {
		return;
	}
	if (task->queue.size() != task->rows.size()) {
		rebuildQueue(*task);
		recountAccountStats(*task);
	}
}

void Engine::resend(const QString &id, int index, std::uint64_t accountId) {
	auto *task = this->task(id);
	if (!task || index < 0 || index >= int(task->queue.size()) || !accountId) {
		return;
	}
	sendRow(id, index, accountId, false);
}

int Engine::runningCount() const {
	auto count = 0;
	for (const auto &task : _tasks) {
		if (task.status == TaskStatus::Running || task.status == TaskStatus::WaitingSlot) {
			++count;
		}
	}
	return count;
}

bool Engine::accountSending(std::uint64_t accountId) const {
	for (const auto &task : _tasks) {
		if (task.status != TaskStatus::Running && task.status != TaskStatus::WaitingSlot) {
			continue;
		}
		const auto i = task.accountRole.find(accountId);
		if (i != task.accountRole.end() && !i->second.isEmpty()) {
			return true;
		}
	}
	return false;
}

QString Engine::accountBusyTask(
		std::uint64_t accountId,
		const QString &exceptId) const {
	for (const auto &task : _tasks) {
		if (task.id == exceptId) {
			continue;
		}
		if (task.status != TaskStatus::Running && task.status != TaskStatus::WaitingSlot) {
			continue;
		}
		const auto i = task.accountRole.find(accountId);
		if (i != task.accountRole.end() && !i->second.isEmpty()) {
			return task.name;
		}
	}
	return QString();
}

rpl::producer<> Engine::changes() const {
	return _changes.events();
}

rpl::producer<> Engine::countdownTicks() const {
	return _ticks.events();
}

void Engine::pump(const QString &id) {
	auto *task = this->task(id);
	if (!task || (task->status != TaskStatus::Running && task->status != TaskStatus::WaitingSlot)) {
		bump();
		return;
	}
	if (_pending[id] > 0) {
		return;
	}
	if (task->cursor >= int(task->queue.size())) {
		task->status = TaskStatus::Finished;
		task->countdown = 0;
		save();
		bump();
		return;
	}
	const auto now = QTime::currentTime();
	const auto minutes = now.hour() * 60 + now.minute();
	const auto slot = ActiveSlot(*task, minutes);
	if (!slot) {
		task->status = TaskStatus::WaitingSlot;
		task->waitUntil = NextSlotStart(*task, minutes);
		task->slotNote = QString::fromUtf8("等待时段 ") + task->waitUntil;
		task->countdown = SecondsUntilNextSlot(*task, minutes);
		schedule(id, 1);
		bump();
		return;
	}
	task->status = TaskStatus::Running;
	task->waitUntil.clear();
	task->slotNote = slot->start
		+ QString::fromUtf8(" ~ ")
		+ slot->end
		+ QString::fromUtf8(" 随机 ")
		+ QString::number(slot->minSec)
		+ QString::fromUtf8(" ~ ")
		+ QString::number(slot->maxSec)
		+ QString::fromUtf8(" 秒");
	auto skipped = false;
	while (task->cursor < int(task->queue.size())) {
		auto &item = task->queue[task->cursor];
		item.accountId = accountForRole(*task, item.row.role);
		if (item.accountId) {
			break;
		}
		if (item.state != RowState::Error) {
			++task->skippedCount;
			noteSkip(*task, 0);
		}
		item.state = RowState::Error;
		item.error = QString::fromUtf8("未分配小号（已跳过）");
		++task->cursor;
		skipped = true;
	}
	if (task->cursor >= int(task->queue.size())) {
		task->status = TaskStatus::Finished;
		task->countdown = 0;
		save();
		bump();
		return;
	}
	if (skipped) {
		save();
	}
	auto &item = task->queue[task->cursor];
	item.state = RowState::Countdown;
	schedule(id, RandomBetween(slot->minSec, slot->maxSec));
}

void Engine::schedule(const QString &id, int seconds) {
	auto *task = this->task(id);
	if (!task) {
		return;
	}
	task->countdown = std::max(seconds, 0);
	auto &holder = _timers[id];
	if (!holder) {
		holder = std::make_unique<TaskTimer>();
	}
	holder->timer.setCallback([=] {
		auto *current = this->task(id);
		if (!current) {
			return;
		}
		if (current->status == TaskStatus::WaitingSlot) {
			if (current->countdown > 1) {
				--current->countdown;
				tick();
				if (const auto timer = _timers.find(id); timer != _timers.end()) {
					timer->second->timer.callOnce(1000);
				}
				return;
			}
			current->countdown = 0;
			pump(id);
			return;
		}
		if (current->status != TaskStatus::Running || _pending[id] > 0) {
			return;
		}
		if (current->countdown > 1) {
			--current->countdown;
			tick();
			if (const auto timer = _timers.find(id); timer != _timers.end()) {
				timer->second->timer.callOnce(1000);
			}
			return;
		}
		current->countdown = 0;
		if (current->cursor >= 0 && current->cursor < int(current->queue.size())) {
			sendRow(
				id,
				current->cursor,
				current->queue[current->cursor].accountId,
				true);
		}
	});
	bump();
	if (task->countdown <= 0 && task->status == TaskStatus::Running) {
		sendRow(id, task->cursor, task->queue[task->cursor].accountId, true);
		return;
	}
	holder->timer.callOnce(1000);
}

void Engine::sendRow(
		const QString &id,
		int index,
		std::uint64_t accountId,
		bool advance) {
	auto *task = this->task(id);
	if (!task || index < 0 || index >= int(task->queue.size())) {
		return;
	}
	auto &item = task->queue[index];
	item.accountId = accountId;
	item.state = RowState::Sending;
	item.error.clear();
	if (item.groups.empty()) {
		for (const auto &target : task->targets) {
			auto group = GroupResult();
			group.peerId = target.peerId;
			item.groups.push_back(group);
		}
	}
	_pending[id] = int(item.groups.size());
	bump();
	for (auto groupIndex = 0; groupIndex < int(item.groups.size()); ++groupIndex) {
		sendGroup(id, index, groupIndex, accountId, advance);
	}
}

void Engine::sendGroup(
		const QString &id,
		int index,
		int groupIndex,
		std::uint64_t accountId,
		bool advance) {
	auto *task = this->task(id);
	if (!task || index < 0 || index >= int(task->queue.size())) {
		return;
	}
	auto &item = task->queue[index];
	if (groupIndex < 0 || groupIndex >= int(item.groups.size())) {
		return;
	}
	auto &group = item.groups[groupIndex];
	group.state = RowState::Sending;
	const auto session = sessionFor(accountId);
	if (!session) {
		finishGroup(id, index, groupIndex, false, QString::fromUtf8("这个账号当前没有登录"), 0, advance);
		return;
	}
	const TargetGroup *target = nullptr;
	for (const auto &entry : task->targets) {
		if (entry.peerId == group.peerId) {
			target = &entry;
			break;
		}
	}
	auto *peer = session->data().peerLoaded(PeerId(group.peerId));
	if (!peer && target && !target->username.isEmpty()) {
		session->api().request(MTPcontacts_ResolveUsername(
			MTP_flags(0),
			MTP_string(target->username),
			MTP_string()
		)).done([=](const MTPcontacts_ResolvedPeer &result) {
			const auto &data = result.data();
			session->data().processUsers(data.vusers());
			session->data().processChats(data.vchats());
			if (!session->data().peerLoaded(PeerId(group.peerId))) {
				finishGroup(
					id,
					index,
					groupIndex,
					false,
					QString::fromUtf8("该号未加入目标群或群已私密"),
					0,
					advance);
				return;
			}
			sendGroup(id, index, groupIndex, accountId, advance);
		}).fail([=](const MTP::Error &) {
			finishGroup(
				id,
				index,
				groupIndex,
				false,
				QString::fromUtf8("该号未加入目标群或群已私密"),
				0,
				advance);
		}).send();
		return;
	}
	if (!peer) {
		finishGroup(
			id,
			index,
			groupIndex,
			false,
			QString::fromUtf8("该号未加入目标群或群已私密"),
			0,
			advance);
		return;
	}
	if (peer->amRestricted(ChatRestriction::SendOther) && task->skipOnMuted) {
		finishGroup(
			id,
			index,
			groupIndex,
			false,
			QString::fromUtf8("被禁言（已跳过）"),
			0,
			advance);
		return;
	}

	using Flag = MTPmessages_SendMessage::Flag;
	auto flags = MTPmessages_SendMessage::Flags(Flag::f_no_webpage);
	auto reply = MTPInputReplyTo();
	if (task->autoReply && !item.row.replySeq.isEmpty()) {
		const auto groupIds = task->sentIds.constFind(GroupKey(group.peerId));
		if (groupIds != task->sentIds.cend()) {
			const auto found = groupIds->constFind(item.row.replySeq);
			if (found != groupIds->cend() && found.value()) {
				flags |= Flag::f_reply_to;
				reply = MTP_inputReplyToMessage(
					MTP_flags(0),
					MTP_int(int(found.value())),
					MTP_int(0),
					MTPInputPeer(),
					MTP_string(QString()),
					MTPVector<MTPMessageEntity>(),
					MTP_int(0),
					MTPInputPeer(),
					MTP_int(0),
					MTP_bytes(QByteArray()));
			}
		}
	}
	const auto randomId = base::RandomValue<uint64>();
	const auto peerId = group.peerId;
	session->api().request(MTPmessages_SendMessage(
		MTP_flags(flags),
		peer->input(),
		reply,
		MTP_string(item.row.text),
		MTP_long(randomId),
		MTPReplyMarkup(),
		MTPVector<MTPMessageEntity>(),
		MTP_int(0),
		MTP_int(0),
		MTP_inputPeerEmpty(),
		MTPInputQuickReplyShortcut(),
		MTP_long(0),
		MTP_long(0),
		Api::SuggestToMTP(SuggestOptions()),
		MTPInputRichMessage()
	)).done([=](const MTPUpdates &result) {
		session->api().applyUpdates(result);
		finishGroup(
			id,
			index,
			groupIndex,
			true,
			QString(),
			MessageIdFromUpdates(result, peerId),
			advance);
	}).fail([=](const MTP::Error &error) {
		const auto type = error.type();
		if (UserRelay::RpcWaitError(type)) {
			auto *current = this->task(id);
			if (current && index < int(current->queue.size())) {
				current->queue[index].groups[groupIndex].error = UserRelay::TranslateRpcError(type);
			}
			const auto wait = std::max(UserRelay::RpcWaitSeconds(type), 1);
			auto &holder = _timers[id];
			if (!holder) {
				holder = std::make_unique<TaskTimer>();
			}
			holder->timer.setCallback([=] {
				sendGroup(id, index, groupIndex, accountId, advance);
			});
			holder->timer.callOnce(wait * 1000);
			bump();
			return;
		}
		auto text = UserRelay::TranslateRpcError(type);
		if (task->skipOnMuted) {
			text += QString::fromUtf8("（已跳过）");
		}
		finishGroup(id, index, groupIndex, false, text, 0, advance);
	}).send();
}

[[nodiscard]] QString ShortSkipReason(const QString &rawError);

void Engine::finishGroup(
		const QString &id,
		int index,
		int groupIndex,
		bool ok,
		const QString &error,
		std::int64_t messageId,
		bool advance) {
	auto *task = this->task(id);
	if (!task || index < 0 || index >= int(task->queue.size())) {
		return;
	}
	auto &item = task->queue[index];
	if (groupIndex < 0 || groupIndex >= int(item.groups.size())) {
		return;
	}
	auto &group = item.groups[groupIndex];
	if (group.state == RowState::Sent || group.state == RowState::Error) {
		return;
	}
	if (ok) {
		group.state = RowState::Sent;
		group.error.clear();
		group.messageId = messageId;
		group.sentAt = QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss"));
		if (messageId) {
			task->sentIds[GroupKey(group.peerId)][item.row.seq] = messageId;
		}
	} else {
		group.state = RowState::Error;
		group.error = error;
	}
	auto pending = _pending[id] - 1;
	_pending[id] = std::max(pending, 0);
	if (_pending[id] > 0) {
		bump();
		return;
	}
	auto anySent = false;
	auto firstError = QString();
	auto sentAt = QString();
	for (const auto &result : item.groups) {
		if (result.state == RowState::Sent) {
			anySent = true;
			sentAt = result.sentAt;
		} else if (firstError.isEmpty()) {
			firstError = result.error;
		}
	}
	const auto previous = item.state;
	if (anySent && firstError.isEmpty()) {
		item.state = RowState::Sent;
		item.sentAt = sentAt;
		item.error.clear();
	} else if (anySent) {
		item.state = RowState::Sent;
		item.sentAt = sentAt;
		item.error = firstError;
	} else {
		item.state = RowState::Error;
		item.error = firstError.isEmpty()
			? QString::fromUtf8("这句没有发出去")
			: firstError;
	}
	if (previous == RowState::Sent || previous == RowState::Error) {
		undoResult(*task, QueueItem{ item.row, previous, item.error, item.sentAt, item.accountId, item.groups });
	}
	if (previous == RowState::Sent) {
		--task->sentCount;
	} else if (previous == RowState::Error) {
		--task->skippedCount;
	}
	if (item.state == RowState::Sent) {
		++task->sentCount;
		noteSent(*task, item.accountId);
		if (item.accountId) {
			task->lastSkipReasonByAccount.remove(item.accountId);
		}
	} else {
		++task->skippedCount;
		noteSkip(*task, item.accountId);
		if (item.accountId) {
			const auto reason = ShortSkipReason(item.error);
			if (!reason.isEmpty()) {
				task->lastSkipReasonByAccount[item.accountId] = reason;
			}
		}
	}
	task->sentCount = std::max(task->sentCount, 0);
	task->skippedCount = std::max(task->skippedCount, 0);
	if (advance && index == task->cursor) {
		++task->cursor;
		save();
		if (task->status == TaskStatus::Running || task->status == TaskStatus::WaitingSlot) {
			pump(id);
			return;
		}
	}
	save();
	bump();
}

std::uint64_t Engine::accountForRole(
		const ScriptTask &task,
		const QString &role) const {
	const auto found = task.roleAccount.constFind(role);
	if (found != task.roleAccount.cend()) {
		return found.value();
	}
	for (const auto &[accountId, mapped] : task.accountRole) {
		if (mapped == role) {
			return accountId;
		}
	}
	return 0;
}

Main::Session *Engine::sessionFor(std::uint64_t accountId) const {
	for (const auto &account : Core::App().domain().orderedAccounts()) {
		if (account->sessionExists()
			&& account->session().userId().bare == accountId) {
			return &account->session();
		}
	}
	return nullptr;
}

void Engine::bump() {
	_changes.fire({});
}

void Engine::tick() {
	_ticks.fire({});
}

void Engine::rebuildRoleIndex(ScriptTask &task) {
	task.roleAccount.clear();
	for (const auto &[accountId, role] : task.accountRole) {
		if (!role.isEmpty()) {
			task.roleAccount.insert(role, accountId);
		}
	}
}

[[nodiscard]] QString ShortSkipReason(const QString &rawError) {
	if (rawError.contains(QString::fromUtf8("已手动跳过"))) {
		return QString();
	} else if (rawError.contains(QString::fromUtf8("没有登录"))
		|| rawError.contains(QString::fromUtf8("未登录"))) {
		return QString::fromUtf8("未登录");
	} else if (rawError.contains(QString::fromUtf8("未加入目标群"))
		|| rawError.contains(QString::fromUtf8("私密"))
		|| rawError.contains(QStringLiteral("USER_NOT_PARTICIPANT"))
		|| rawError.contains(QStringLiteral("CHANNEL_PRIVATE"))) {
		return QString::fromUtf8("未进群");
	} else if (rawError.contains(QString::fromUtf8("禁言"))
		|| rawError.contains(QStringLiteral("CHAT_WRITE_FORBIDDEN"))
		|| rawError.contains(QStringLiteral("USER_BANNED_IN_CHANNEL"))
		|| rawError.contains(QStringLiteral("CHAT_SEND_PLAIN_FORBIDDEN"))) {
		return QString::fromUtf8("被禁言");
	}
	return QString::fromUtf8("发送受限");
}

void Engine::clearAccountStats(ScriptTask &task) {
	task.sentByAccount.clear();
	task.skippedByAccount.clear();
	task.lastSkipReasonByAccount.clear();
	task.skippedUnassigned = 0;
}

void Engine::noteSent(ScriptTask &task, std::uint64_t accountId) {
	if (accountId) {
		task.sentByAccount[accountId] = task.sentByAccount.value(accountId) + 1;
	}
}

void Engine::noteSkip(ScriptTask &task, std::uint64_t accountId) {
	if (accountId) {
		task.skippedByAccount[accountId] = task.skippedByAccount.value(accountId) + 1;
	} else {
		++task.skippedUnassigned;
	}
}

void Engine::undoResult(ScriptTask &task, const QueueItem &item) {
	if (item.state == RowState::Sent && item.accountId) {
		task.sentByAccount[item.accountId] = std::max(
			task.sentByAccount.value(item.accountId) - 1,
			0);
	} else if (item.state == RowState::Error) {
		if (item.accountId) {
			task.skippedByAccount[item.accountId] = std::max(
				task.skippedByAccount.value(item.accountId) - 1,
				0);
		} else {
			task.skippedUnassigned = std::max(task.skippedUnassigned - 1, 0);
		}
	}
}

void Engine::recountAccountStats(ScriptTask &task) {
	clearAccountStats(task);
	task.sentCount = 0;
	task.skippedCount = 0;
	for (const auto &item : task.queue) {
		if (item.state == RowState::Sent) {
			++task.sentCount;
			noteSent(task, item.accountId);
		} else if (item.state == RowState::Error) {
			++task.skippedCount;
			noteSkip(task, item.accountId);
		}
	}
}

void Engine::rebuildQueue(ScriptTask &task) {
	rebuildRoleIndex(task);
	task.queue.clear();
	task.queue.reserve(task.rows.size());
	for (const auto &row : task.rows) {
		auto item = QueueItem();
		item.row = row;
		item.accountId = accountForRole(task, row.role);
		task.queue.push_back(std::move(item));
	}
}

void Engine::load() {
	auto file = QFile(Path());
	if (!file.open(QIODevice::ReadOnly)) {
		return;
	}
	const auto parsed = json::parse(file.readAll().toStdString(), nullptr, false);
	if (!parsed.is_object()) {
		return;
	}
	if (parsed.contains("tasks") && parsed["tasks"].is_array()) {
		for (const auto &entry : parsed["tasks"]) {
			if (!entry.is_object()) {
				continue;
			}
			auto task = ScriptTask();
			task.id = QString::fromStdString(entry.value("id", std::string()));
			task.name = QString::fromStdString(entry.value("name", std::string()));
			task.excelPath = QString::fromStdString(entry.value(
				"filePath",
				entry.value("excelPath", std::string())));
			task.fileName = QString::fromStdString(entry.value("fileName", std::string()));
			task.autoReply = entry.value("autoReply", true);
			task.skipOnMuted = entry.value("skipOnMuted", true);
			task.cursor = entry.value("cursor", 0);
			task.sentCount = entry.value("sentCount", 0);
			task.skippedCount = entry.value("skippedCount", 0);
			task.skippedUnassigned = entry.value("skippedUnassigned", 0);
			if (entry.contains("sentByAccount") && entry["sentByAccount"].is_object()) {
				for (const auto &[key, value] : entry["sentByAccount"].items()) {
					task.sentByAccount.insert(
						QString::fromStdString(key).toULongLong(),
						value.get<int>());
				}
			}
			if (entry.contains("skippedByAccount") && entry["skippedByAccount"].is_object()) {
				for (const auto &[key, value] : entry["skippedByAccount"].items()) {
					task.skippedByAccount.insert(
						QString::fromStdString(key).toULongLong(),
						value.get<int>());
				}
			}
			if (entry.contains("lastSkipReasonByAccount")
				&& entry["lastSkipReasonByAccount"].is_object()) {
				for (const auto &[key, value] : entry["lastSkipReasonByAccount"].items()) {
					task.lastSkipReasonByAccount.insert(
						QString::fromStdString(key).toULongLong(),
						QString::fromStdString(value.get<std::string>()));
				}
			}
			if (entry.contains("targets") && entry["targets"].is_array()) {
				for (const auto &target : entry["targets"]) {
					auto group = TargetGroup();
					group.peerId = target.value("peerId", std::uint64_t(0));
					group.title = QString::fromStdString(target.value("title", std::string()));
					group.username = QString::fromStdString(target.value("username", std::string()));
					task.targets.push_back(std::move(group));
				}
			}
			auto loadedRows = false;
			if (!task.excelPath.isEmpty() && QFileInfo::exists(task.excelPath)) {
				auto error = QString();
				loadedRows = ReadTableFile(task.excelPath, task.rows, error);
			}
			if (!loadedRows && entry.contains("rows") && entry["rows"].is_array()) {
				task.rows.reserve(entry["rows"].size());
				for (const auto &row : entry["rows"]) {
					auto item = Row();
					item.seq = QString::fromStdString(row.value("seq", std::string()));
					item.role = QString::fromStdString(row.value("role", std::string()));
					item.text = QString::fromStdString(row.value("text", std::string()));
					item.replySeq = QString::fromStdString(row.value("replySeq", std::string()));
					task.rows.push_back(std::move(item));
				}
			}
			if (entry.contains("slots") && entry["slots"].is_array()) {
				for (const auto &slot : entry["slots"]) {
					auto item = TimeSlot();
					item.start = QString::fromStdString(slot.value("start", std::string()));
					item.end = QString::fromStdString(slot.value("end", std::string()));
					item.minSec = slot.value("minSec", 8);
					item.maxSec = slot.value("maxSec", 20);
					task.slots.push_back(std::move(item));
				}
			}
			if (task.slots.empty()) {
				task.slots = DefaultSlots();
			}
			if (entry.contains("roles") && entry["roles"].is_object()) {
				for (const auto &[key, value] : entry["roles"].items()) {
					task.accountRole[QString::fromStdString(key).toULongLong()] =
						QString::fromStdString(value.get<std::string>());
				}
			}
			if (task.id.isEmpty()) {
				task.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
			}
			FillRoles(task);
			rebuildRoleIndex(task);
			if (!task.rows.empty()) {
				rebuildQueue(task);
				if (task.cursor < 0) {
					task.cursor = 0;
				}
				if (task.cursor > int(task.queue.size())) {
					task.cursor = int(task.queue.size());
				}
				for (auto i = 0; i < task.cursor && i < int(task.queue.size()); ++i) {
					task.queue[i].state = RowState::Sent;
				}
				if (task.cursor > 0 && task.cursor < int(task.queue.size())) {
					task.status = TaskStatus::Paused;
				} else if (task.cursor >= int(task.queue.size()) && !task.queue.empty()) {
					task.status = TaskStatus::Finished;
				}
			}
			_tasks.push_back(std::move(task));
		}
		return;
	}
	if (parsed.contains("peerId")) {
		auto task = ScriptTask();
		task.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
		task.name = QString::fromUtf8("以前的表格任务");
		auto group = TargetGroup();
		group.peerId = parsed.value("peerId", std::uint64_t(0));
		group.title = QString::fromStdString(parsed.value("title", std::string()));
		group.username = QString::fromStdString(parsed.value("username", std::string()));
		if (group.peerId) {
			task.targets.push_back(std::move(group));
		}
		task.slots = DefaultSlots();
		task.autoReply = parsed.value("replyEnabled", true);
		task.skipOnMuted = parsed.value("skipMuted", true);
		_tasks.push_back(std::move(task));
	}
}

void Engine::save() const {
	auto tasks = json::array();
	for (const auto &task : _tasks) {
		auto targets = json::array();
		for (const auto &target : task.targets) {
			targets.push_back({
				{ "peerId", target.peerId },
				{ "title", target.title.toStdString() },
				{ "username", target.username.toStdString() },
			});
		}
		auto slots = json::array();
		for (const auto &slot : task.slots) {
			slots.push_back({
				{ "start", slot.start.toStdString() },
				{ "end", slot.end.toStdString() },
				{ "minSec", slot.minSec },
				{ "maxSec", slot.maxSec },
			});
		}
		auto roles = json::object();
		for (const auto &[accountId, role] : task.accountRole) {
			roles[QString::number(qulonglong(accountId)).toStdString()] = role.toStdString();
		}
		auto sentByAccount = json::object();
		for (auto i = task.sentByAccount.cbegin(); i != task.sentByAccount.cend(); ++i) {
			sentByAccount[QString::number(qulonglong(i.key())).toStdString()] = i.value();
		}
		auto skippedByAccount = json::object();
		for (auto i = task.skippedByAccount.cbegin(); i != task.skippedByAccount.cend(); ++i) {
			skippedByAccount[QString::number(qulonglong(i.key())).toStdString()] = i.value();
		}
		auto lastSkipReasonByAccount = json::object();
		for (auto i = task.lastSkipReasonByAccount.cbegin(); i != task.lastSkipReasonByAccount.cend(); ++i) {
			lastSkipReasonByAccount[QString::number(qulonglong(i.key())).toStdString()] =
				i.value().toStdString();
		}
		tasks.push_back({
			{ "id", task.id.toStdString() },
			{ "name", task.name.toStdString() },
			{ "filePath", task.excelPath.toStdString() },
			{ "excelPath", task.excelPath.toStdString() },
			{ "fileName", task.fileName.toStdString() },
			{ "autoReply", task.autoReply },
			{ "skipOnMuted", task.skipOnMuted },
			{ "cursor", task.cursor },
			{ "sentCount", task.sentCount },
			{ "skippedCount", task.skippedCount },
			{ "skippedUnassigned", task.skippedUnassigned },
			{ "sentByAccount", sentByAccount },
			{ "skippedByAccount", skippedByAccount },
			{ "lastSkipReasonByAccount", lastSkipReasonByAccount },
			{ "targets", targets },
			{ "slots", slots },
			{ "roles", roles },
		});
	}
	const auto body = json{ { "tasks", tasks } };
	auto file = QSaveFile(Path());
	if (!file.open(QIODevice::WriteOnly)) {
		return;
	}
	const auto text = body.dump();
	file.write(text.data(), int(text.size()));
	file.commit();
}

bool WriteTemplate(const QString &path) {
	auto file = QSaveFile(path);
	if (!file.open(QIODevice::WriteOnly)) {
		return false;
	}
	auto text = QByteArray("\xEF\xBB\xBF");
	text += QString::fromUtf8(
		"序号,谁来说,发什么内容,回复哪句(选填)\n"
		"1,1,大家好，我先说两句。,\n"
		"2,2,收到，我接着补充。,1\n"
		"3,朵儿,这句回复上一句。,2\n").toUtf8();
	file.write(text);
	return file.commit();
}

QString AccountMuted(Main::Session *session, const TargetGroup &target) {
	if (!session || !target.peerId) {
		return QString();
	}
	const auto peer = session->data().peerLoaded(PeerId(target.peerId));
	if (!peer) {
		return QString();
	}
	if (peer->amRestricted(ChatRestriction::SendOther)) {
		return QString::fromUtf8("禁言");
	}
	return QString();
}

std::vector<QString> TaskRoles(const ScriptTask &task) {
	if (!task.roles.empty() || task.rows.empty()) {
		return task.roles;
	}
	auto result = std::vector<QString>();
	auto seen = QSet<QString>();
	for (const auto &row : task.rows) {
		if (row.role.isEmpty() || seen.contains(row.role)) {
			continue;
		}
		seen.insert(row.role);
		result.push_back(row.role);
	}
	return result;
}

int MissingRoles(const ScriptTask &task) {
	auto missing = 0;
	for (const auto &role : TaskRoles(task)) {
		if (!task.roleAccount.contains(role)) {
			auto found = false;
			for (const auto &[accountId, mapped] : task.accountRole) {
				if (mapped == role) {
					found = true;
					break;
				}
			}
			if (!found) {
				++missing;
			}
		}
	}
	return missing;
}

} // namespace TableSend
