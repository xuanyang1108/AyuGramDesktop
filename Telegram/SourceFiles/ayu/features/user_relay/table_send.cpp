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
#include <QtCore/QSaveFile>
#include <QtCore/QTextCodec>
#include <QtCore/QTime>
#include <QtCore/QXmlStreamReader>

#include "base/zlib_help.h"

#include <algorithm>

namespace TableSend {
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
		8 * 1024 * 1024);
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
		row.wait = Cell(cells, 4);
		rows.push_back(std::move(row));
	}
	return rows;
}

[[nodiscard]] std::optional<int> ParseWaitSeconds(const QString &text) {
	auto ok = false;
	const auto value = text.trimmed().toInt(&ok);
	if (ok && value >= 0) {
		return value;
	}
	return std::nullopt;
}

[[nodiscard]] std::optional<int> SecondsUntilClock(const QString &text) {
	const auto parts = text.trimmed().split(QLatin1Char(':'));
	if (parts.size() != 2 && parts.size() != 3) {
		return std::nullopt;
	}
	auto okHour = false;
	auto okMinute = false;
	auto okSecond = true;
	const auto hour = parts[0].toInt(&okHour);
	const auto minute = parts[1].toInt(&okMinute);
	const auto second = (parts.size() == 3) ? parts[2].toInt(&okSecond) : 0;
	if (!okHour || !okMinute || !okSecond) {
		return std::nullopt;
	}
	const auto now = QDateTime::currentDateTime();
	auto target = QDateTime(now.date(), QTime(hour, minute, second));
	if (!target.isValid() || target <= now) {
		return std::nullopt;
	}
	return int(now.secsTo(target));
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

} // namespace

Engine &Engine::Instance() {
	static auto engine = Engine();
	return engine;
}

Engine::Engine()
: _timer([=] { pump(); }) {
}

void Engine::ensureStarted() {
	load();
}

const Target &Engine::target() const {
	return _target;
}

void Engine::setTarget(Target target) {
	_target = std::move(target);
	save();
	bump();
}

const std::vector<Row> &Engine::rows() const {
	return _rows;
}

QString Engine::fileName() const {
	return _fileName;
}

QString Engine::importError() const {
	return _importError;
}

bool Engine::importFile(const QString &path) {
	_importError.clear();
	auto file = QFile(path);
	if (!file.open(QIODevice::ReadOnly)) {
		_importError = QString::fromUtf8("打不开这个文件");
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
			_importError = QString::fromUtf8("这个 Excel 里没有可读取的工作表");
			return false;
		}
		table = ParseSheet(sheet, shared);
	} else {
		const auto separator = (suffix == QStringLiteral("tsv"))
			? QLatin1Char('\t')
			: QLatin1Char(',');
		table = ParseCsv(DecodeBytes(bytes), separator);
	}
	_rows = RowsFromTable(table);
	_fileName = QFileInfo(path).fileName();
	if (_rows.empty()) {
		_importError = QString::fromUtf8("表格里没有可发送的发言");
		return false;
	}
	autoMatchRoles();
	save();
	bump();
	return true;
}

void Engine::clearRows() {
	_rows.clear();
	_fileName.clear();
	bump();
}

std::vector<QString> Engine::roles() const {
	auto result = std::vector<QString>();
	for (const auto &row : _rows) {
		if (row.role.isEmpty()) {
			continue;
		}
		if (std::find(result.begin(), result.end(), row.role) == result.end()) {
			result.push_back(row.role);
		}
	}
	return result;
}

std::uint64_t Engine::accountFor(const QString &role) const {
	const auto i = _roles.find(role);
	return (i == _roles.end()) ? 0 : i->second;
}

void Engine::setAccountFor(const QString &role, std::uint64_t accountId) {
	_roles[role] = accountId;
	save();
	bump();
}

void Engine::autoMatchRoles() {
	for (const auto &role : roles()) {
		if (accountFor(role)) {
			continue;
		}
		std::uint64_t exact = 0;
		std::uint64_t partial = 0;
		for (const auto &account : Core::App().domain().orderedAccounts()) {
			if (!account->sessionExists()) {
				continue;
			}
			const auto &session = account->session();
			const auto remark = ReadRemark(session.userId());
			const auto name = session.user()->name();
			if (remark == role || name == role) {
				exact = session.userId().bare;
				break;
			}
			if (!partial
				&& ((!remark.isEmpty() && remark.contains(role))
					|| name.contains(role)
					|| role.contains(name))) {
				partial = session.userId().bare;
			}
		}
		if (exact || partial) {
			_roles[role] = exact ? exact : partial;
		}
	}
	save();
	bump();
}

Pace Engine::pace() const {
	return _pace;
}

void Engine::setPace(Pace pace) {
	_pace = pace;
	save();
	bump();
}

int Engine::randomMin() const {
	return _randomMin;
}

int Engine::randomMax() const {
	return _randomMax;
}

void Engine::setRandomRange(int minimum, int maximum) {
	_randomMin = std::max(0, minimum);
	_randomMax = std::max(_randomMin, maximum);
	save();
	bump();
}

bool Engine::replyEnabled() const {
	return _replyEnabled;
}

void Engine::setReplyEnabled(bool enabled) {
	_replyEnabled = enabled;
	save();
}

bool Engine::skipMuted() const {
	return _skipMuted;
}

void Engine::setSkipMuted(bool enabled) {
	_skipMuted = enabled;
	save();
}

int Engine::startRow() const {
	return _startRow;
}

void Engine::setStartRow(int row) {
	_startRow = std::max(1, row);
	save();
}

bool Engine::running() const {
	return _running;
}

bool Engine::paused() const {
	return _paused;
}

bool Engine::finished() const {
	return _finished;
}

bool Engine::stopped() const {
	return _stopped;
}

bool Engine::hasQueue() const {
	return !_queue.empty();
}

const std::vector<QueueItem> &Engine::queue() const {
	return _queue;
}

int Engine::cursor() const {
	return _cursor;
}

int Engine::countdown() const {
	return _countdown;
}

int Engine::successCount() const {
	auto count = 0;
	for (const auto &item : _queue) {
		if (item.state == RowState::Sent) {
			++count;
		}
	}
	return count;
}

int Engine::skipCount() const {
	auto count = 0;
	for (const auto &item : _queue) {
		if (item.state == RowState::Error) {
			++count;
		}
	}
	return count;
}

QString Engine::validate() const {
	if (!_target.peerId) {
		return QString::fromUtf8("请先选择目标群");
	} else if (_rows.empty()) {
		return QString::fromUtf8("请先导入聊天表格");
	}
	for (const auto &role : roles()) {
		if (!accountFor(role)) {
			return QString::fromUtf8("还有角色没有配到本机账号");
		}
	}
	return QString();
}

void Engine::start() {
	const auto error = validate();
	if (!error.isEmpty()) {
		_importError = error;
		bump();
		return;
	}
	_queue.clear();
	_sentIds.clear();
	for (const auto &row : _rows) {
		auto item = QueueItem();
		item.row = row;
		item.accountId = accountFor(row.role);
		_queue.push_back(std::move(item));
	}
	_cursor = std::min(std::max(_startRow - 1, 0), int(_queue.size()));
	_running = true;
	_paused = false;
	_finished = false;
	_stopped = false;
	_sending = false;
	pump();
}

void Engine::pause() {
	if (!_running) {
		return;
	}
	_paused = true;
	_timer.cancel();
	bump();
}

void Engine::resume() {
	if (!_running || !_paused) {
		return;
	}
	_paused = false;
	pump();
}

void Engine::skipCurrent() {
	if (!_running || _cursor < 0 || _cursor >= int(_queue.size())) {
		return;
	}
	_timer.cancel();
	_sending = false;
	finishRow(_cursor, false, QString::fromUtf8("已手动跳过"), 0);
}

void Engine::stop() {
	_timer.cancel();
	_running = false;
	_paused = false;
	_stopped = true;
	_sending = false;
	_countdown = 0;
	bump();
}

void Engine::sendNow() {
	if (!_running || _paused || _sending) {
		return;
	}
	_timer.cancel();
	_countdown = 0;
	if (_cursor >= 0 && _cursor < int(_queue.size())) {
		sendIndex(_cursor, _queue[_cursor].accountId, true);
	}
}

void Engine::startFrom(int index) {
	if (index < 0 || index >= int(_queue.size())) {
		return;
	}
	_timer.cancel();
	_cursor = index;
	_running = true;
	_paused = false;
	_finished = false;
	_stopped = false;
	_sending = false;
	pump();
}

void Engine::resend(int index, std::uint64_t accountId) {
	if (index < 0 || index >= int(_queue.size()) || !accountId) {
		return;
	}
	sendIndex(index, accountId, false);
}

void Engine::pump() {
	if (!_running || _paused || _sending) {
		bump();
		return;
	}
	if (_cursor >= int(_queue.size())) {
		_running = false;
		_finished = true;
		_countdown = 0;
		bump();
		return;
	}
	auto &item = _queue[_cursor];
	if (item.state == RowState::Sent) {
		++_cursor;
		pump();
		return;
	}
	const auto wait = delayFor(item);
	item.waitSeconds = wait;
	item.state = RowState::Countdown;
	schedule(wait);
}

void Engine::schedule(int seconds) {
	_countdown = std::max(seconds, 0);
	bump();
	if (_countdown <= 0) {
		sendIndex(_cursor, _queue[_cursor].accountId, true);
		return;
	}
	_timer.setCallback([=] {
		if (!_running || _paused || _sending) {
			return;
		}
		if (_countdown > 1) {
			--_countdown;
			bump();
			_timer.callOnce(1000);
			return;
		}
		_countdown = 0;
		if (_cursor >= 0 && _cursor < int(_queue.size())) {
			sendIndex(_cursor, _queue[_cursor].accountId, true);
		}
	});
	_timer.callOnce(1000);
}

void Engine::sendIndex(int index, std::uint64_t accountId, bool advance) {
	if (index < 0 || index >= int(_queue.size()) || _sending) {
		return;
	}
	auto &item = _queue[index];
	item.accountId = accountId;
	item.state = RowState::Sending;
	_sending = true;
	bump();

	const auto session = sessionFor(accountId);
	if (!session) {
		_sending = false;
		finishRow(index, false, QString::fromUtf8("这个账号当前没有登录"), 0);
		return;
	}
	auto *peer = session->data().peerLoaded(PeerId(_target.peerId));
	if (!peer && !_target.username.isEmpty()) {
		session->api().request(MTPcontacts_ResolveUsername(
			MTP_flags(0),
			MTP_string(_target.username),
			MTP_string()
		)).done([=](const MTPcontacts_ResolvedPeer &result) {
			const auto &data = result.data();
			session->data().processUsers(data.vusers());
			session->data().processChats(data.vchats());
			_sending = false;
			if (!session->data().peerLoaded(PeerId(_target.peerId))
				&& !session->data().peerLoaded(peerFromMTP(data.vpeer()))) {
				finishRow(
					index,
					false,
					QString::fromUtf8("该号未加入目标群或群已私密"),
					0);
				return;
			}
			if (!session->data().peerLoaded(PeerId(_target.peerId))) {
				finishRow(
					index,
					false,
					QString::fromUtf8("该号未加入目标群或群已私密"),
					0);
				return;
			}
			sendIndex(index, accountId, advance);
		}).fail([=](const MTP::Error &) {
			_sending = false;
			finishRow(
				index,
				false,
				QString::fromUtf8("该号未加入目标群或群已私密"),
				0);
		}).send();
		return;
	}
	if (!peer) {
		_sending = false;
		finishRow(
			index,
			false,
			QString::fromUtf8("该号未加入目标群或群已私密"),
			0);
		return;
	}
	if (peer->amRestricted(ChatRestriction::SendOther)) {
		if (_skipMuted && advance) {
			_sending = false;
			finishRow(
				index,
				false,
				QString::fromUtf8("该号在目标群被禁言（已自动跳过）"),
				0);
			return;
		}
	}

	using Flag = MTPmessages_SendMessage::Flag;
	auto flags = MTPmessages_SendMessage::Flags(Flag::f_no_webpage);
	auto reply = MTPInputReplyTo();
	if (_replyEnabled && !item.row.replySeq.isEmpty()) {
		const auto found = _sentIds.find(item.row.replySeq);
		if (found != _sentIds.end() && found->second) {
			flags |= Flag::f_reply_to;
			reply = MTP_inputReplyToMessage(
				MTP_flags(0),
				MTP_int(int(found->second)),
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
	const auto randomId = base::RandomValue<uint64>();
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
		const auto messageId = MessageIdFromUpdates(result, _target.peerId);
		_sending = false;
		finishRow(index, true, QString(), messageId);
		if (!advance) {
			bump();
		}
	}).fail([=](const MTP::Error &error) {
		_sending = false;
		if (index < 0 || index >= int(_queue.size())) {
			return;
		}
		auto &current = _queue[index];
		const auto type = error.type();
		if (UserRelay::RpcWaitError(type)) {
			current.state = RowState::Countdown;
			current.error = UserRelay::TranslateRpcError(type);
			schedule(std::max(UserRelay::RpcWaitSeconds(type), 1));
			return;
		}
		auto text = UserRelay::TranslateRpcError(type);
		if (_skipMuted && advance) {
			text += QString::fromUtf8("（已自动跳过）");
			finishRow(index, false, text, 0);
			return;
		}
		current.state = RowState::Error;
		current.error = text;
		_running = false;
		_paused = true;
		bump();
	}).send();
}

void Engine::finishRow(
		int index,
		bool ok,
		const QString &error,
		std::int64_t messageId) {
	if (index < 0 || index >= int(_queue.size())) {
		return;
	}
	auto &item = _queue[index];
	if (ok) {
		item.state = RowState::Sent;
		item.error.clear();
		item.messageId = messageId;
		item.sentAt = QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss"));
		if (messageId) {
			_sentIds[item.row.seq] = messageId;
		}
	} else {
		item.state = RowState::Error;
		item.error = error;
	}
	if (index == _cursor) {
		++_cursor;
		if (_running && !_paused) {
			pump();
			return;
		}
	}
	bump();
}

int Engine::delayFor(const QueueItem &item) const {
	const auto randomWait = [&] {
		const auto span = std::max(_randomMax - _randomMin, 0);
		return _randomMin + (span ? int(base::RandomIndex(span + 1)) : 0);
	};
	if (_pace == Pace::RandomWait) {
		return randomWait();
	} else if (_pace == Pace::Clock) {
		if (const auto seconds = SecondsUntilClock(item.row.wait)) {
			return *seconds;
		}
		return randomWait();
	}
	if (const auto seconds = ParseWaitSeconds(item.row.wait)) {
		return *seconds;
	}
	return randomWait();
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

rpl::producer<> Engine::changes() const {
	return _changes.events();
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
	_target.peerId = parsed.value("peerId", std::uint64_t(0));
	_target.title = QString::fromStdString(parsed.value("title", std::string()));
	_target.username = QString::fromStdString(parsed.value("username", std::string()));
	_pace = Pace(parsed.value("pace", 0));
	_randomMin = parsed.value("randomMin", 8);
	_randomMax = parsed.value("randomMax", 20);
	_replyEnabled = parsed.value("replyEnabled", true);
	_skipMuted = parsed.value("skipMuted", true);
	_startRow = parsed.value("startRow", 1);
	if (parsed.contains("roles") && parsed["roles"].is_object()) {
		for (const auto &[role, id] : parsed["roles"].items()) {
			_roles[QString::fromStdString(role)] = id.get<std::uint64_t>();
		}
	}
}

void Engine::save() const {
	auto roles = json::object();
	for (const auto &[role, id] : _roles) {
		roles[role.toStdString()] = id;
	}
	const auto body = json{
		{ "peerId", _target.peerId },
		{ "title", _target.title.toStdString() },
		{ "username", _target.username.toStdString() },
		{ "pace", int(_pace) },
		{ "randomMin", _randomMin },
		{ "randomMax", _randomMax },
		{ "replyEnabled", _replyEnabled },
		{ "skipMuted", _skipMuted },
		{ "startRow", _startRow },
		{ "roles", roles },
	};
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
		"序号,角色/账号备注,发言内容,回复序号,等待秒数\n"
		"1,角色1,大家好，我先说两句。,,3\n"
		"2,角色2,收到，我接着补充。,1,5\n"
		"3,朵儿,这条按等待秒数稍后再发。,2,8\n").toUtf8();
	file.write(text);
	return file.commit();
}

QString AccountMuted(Main::Session *session, const Target &target) {
	if (!session || !target.peerId) {
		return QString();
	}
	const auto peer = session->data().peerLoaded(PeerId(target.peerId));
	if (!peer) {
		return QString::fromUtf8("该号未加入目标群或群已私密");
	}
	if (peer->amRestricted(ChatRestriction::SendOther)) {
		return QString::fromUtf8("该号在目标群被禁言/封禁");
	}
	return QString();
}

} // namespace TableSend
