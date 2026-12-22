// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/user_relay/collect_controller.h"

#include "ayu/features/user_relay/relay_logic.h"
#include "api/api_common.h"
#include "ayu/libs/json.hpp"
#include "base/call_delayed.h"
#include "core/file_utilities.h"
#include "data/data_chat_participant_status.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "history/history.h"
#include "history/history_item.h"
#include "main/main_session.h"
#include "settings.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QSaveFile>

#include <algorithm>
#include <chrono>
#include <map>

namespace UserCollect {
namespace {

constexpr auto kHistoryPage = 100;
constexpr auto kScanGapMs = 400;

using json = nlohmann::json;

[[nodiscard]] std::int64_t NowMs() {
	return std::chrono::duration_cast<std::chrono::milliseconds>(
		std::chrono::system_clock::now().time_since_epoch()).count();
}

[[nodiscard]] std::int64_t NowSec() {
	return NowMs() / 1000;
}

[[nodiscard]] std::map<Main::Session*, std::unique_ptr<Controller>> &Map() {
	static auto map = std::map<Main::Session*, std::unique_ptr<Controller>>();
	return map;
}

[[nodiscard]] std::uint64_t ReadU64(const json &node, const char *key) {
	if (!node.contains(key) || node[key].is_null()) {
		return 0;
	}
	const auto &value = node[key];
	try {
		if (value.is_string()) {
			return std::stoull(value.get<std::string>());
		} else if (value.is_number_unsigned()) {
			return value.get<std::uint64_t>();
		} else if (value.is_number_integer()) {
			const auto number = value.get<std::int64_t>();
			return (number > 0) ? std::uint64_t(number) : 0;
		}
	} catch (...) {
	}
	return 0;
}

[[nodiscard]] json U64(std::uint64_t value) {
	return std::to_string(value);
}

[[nodiscard]] int FloodSeconds(const QString &type) {
	const auto split = type.lastIndexOf('_');
	if (split < 0) {
		return 0;
	}
	auto ok = false;
	const auto seconds = type.mid(split + 1).toInt(&ok);
	return (ok && seconds > 0) ? seconds : 0;
}

struct HistorySpeak {
	std::uint64_t messageId = 0;
	std::uint64_t userId = 0;
	std::int64_t date = 0;
	bool service = false;
	bool fromUser = false;
	bool bot = false;
	QString username;
	QString displayName;
};

struct ParsedPage {
	std::vector<HistorySpeak> rows;
	bool noMore = false;
	bool recognized = false;
};

[[nodiscard]] HistorySpeak ReadSpeak(
		not_null<Main::Session*> session,
		const MTPMessage &message) {
	auto row = HistorySpeak();
	const MTPDmessage *data = nullptr;
	const MTPDmessageService *service = nullptr;
	if (message.type() == mtpc_message) {
		data = &message.c_message();
		row.messageId = std::uint64_t(data->vid().v);
		row.date = data->vdate().v;
	} else if (message.type() == mtpc_messageService) {
		service = &message.c_messageService();
		row.messageId = std::uint64_t(service->vid().v);
		row.date = service->vdate().v;
		row.service = true;
	} else {
		return row;
	}
	const auto fromId = data ? data->vfrom_id() : service->vfrom_id();
	if (!fromId) {
		return row;
	}
	const auto fromPeer = peerFromMTP(*fromId);
	if (!peerIsUser(fromPeer)) {
		return row;
	}
	const auto userId = peerToUser(fromPeer);
	row.userId = userId.bare;
	if (const auto user = session->data().userLoaded(userId)) {
		row.fromUser = true;
		row.bot = user->isBot();
		row.username = user->username();
		row.displayName = user->name();
	}
	return row;
}

[[nodiscard]] ParsedPage ParsePage(
		not_null<Main::Session*> session,
		const MTPmessages_Messages &result) {
	auto parsed = ParsedPage();
	auto messages = QVector<MTPMessage>();
	const auto consume = [&](const auto &data, bool noMore) {
		session->data().processUsers(data.vusers());
		session->data().processChats(data.vchats());
		messages = data.vmessages().v;
		parsed.noMore = noMore || messages.isEmpty();
		parsed.recognized = true;
	};
	switch (result.type()) {
	case mtpc_messages_messages:
		consume(result.c_messages_messages(), true);
		break;
	case mtpc_messages_messagesSlice:
		consume(result.c_messages_messagesSlice(), false);
		break;
	case mtpc_messages_channelMessages:
		consume(result.c_messages_channelMessages(), false);
		break;
	default:
		return parsed;
	}
	parsed.rows.reserve(messages.size());
	for (const auto &message : messages) {
		auto row = ReadSpeak(session, message);
		if (row.messageId) {
			parsed.rows.push_back(std::move(row));
		}
	}
	return parsed;
}

[[nodiscard]] std::uint64_t BareId(not_null<PeerData*> peer) {
	if (peer->isChannel()) {
		return peerToChannel(peer->id).bare;
	} else if (peer->isChat()) {
		return peerToChat(peer->id).bare;
	}
	return peer->id.value;
}

} // namespace

Controller::Controller(not_null<Main::Session*> session)
: _session(session)
, _timer([=] { pump(); })
, _saveTimer([=] { saveNow(); })
, _csvTimer([=] { writeCsv(); })
, _pushTimer([=] { sendNextChunk(); }) {
	_path = cWorkingDir()
		+ u"tdata/ayu_user_collect_"_q
		+ QString::number(_session->userId().bare)
		+ u".json"_q;
	_csvPath = cWorkingDir() + u"collected_users.csv"_q;
	load();
}

Controller *Controller::TryGet(not_null<Main::Session*> session) {
	const auto it = Map().find(session.get());
	return (it == Map().end()) ? nullptr : it->second.get();
}

void Start(not_null<Main::Session*> session) {
	auto controller = std::make_unique<Controller>(session);
	const auto raw = controller.get();
	Map().emplace(session.get(), std::move(controller));
	session->lifetime().add([session] {
		const auto it = Map().find(session.get());
		if (it == Map().end()) {
			return;
		}
		it->second->shutdown();
		Map().erase(it);
	});
	crl::on_main(session, [=] {
		raw->arm();
	});
}

void Consider(not_null<HistoryItem*> item) {
	if (const auto controller = Controller::TryGet(&item->history()->session())) {
		controller->consider(item);
	}
}

void Controller::shutdown() {
	_timer.cancel();
	_saveTimer.cancel();
	_csvTimer.cancel();
	_pushTimer.cancel();
	if (_requestId) {
		_session->api().request(base::take(_requestId)).cancel();
	}
	saveNow();
	writeCsv();
}

void Controller::arm() {
	pump();
}

CollectSettings Controller::settings() const {
	return _settings;
}

bool Controller::scanning() const {
	if (!_settings.enabled || _settings.startTime <= 0) {
		return false;
	}
	for (const auto &group : _settings.groups) {
		if (!group.scanFinished) {
			return true;
		}
	}
	return false;
}

QString Controller::statusText() const {
	return QString::fromStdString(CollectStatus(
		_settings,
		int(_users.size()),
		scanning(),
		_error.toStdString()));
}

rpl::producer<QString> Controller::watchStatus() const {
	return _revision.value() | rpl::map([=](int) {
		return statusText();
	});
}

QString Controller::save(CollectSettings settings) {
	if (const auto error = ValidateCollect(settings); !error.empty()) {
		return QString::fromStdString(error);
	}
	const auto wasEnabled = _settings.enabled;
	const auto previousStart = _settings.startTime;
	auto previous = _settings.groups;
	_settings.enabled = settings.enabled;
	_settings.startTime = settings.startTime;
	_settings.pushPeerId = settings.pushPeerId;
	_settings.pushTitle = settings.pushTitle;
	_settings.pushIntervalMinutes = settings.pushIntervalMinutes;
	_settings.groups = std::move(settings.groups);
	for (auto &group : _settings.groups) {
		for (const auto &old : previous) {
			if (old.peerId != group.peerId) {
				continue;
			}
			group.scanFinished = old.scanFinished;
			group.scanOffsetId = old.scanOffsetId;
			break;
		}
	}
	if (_settings.enabled && !wasEnabled) {
		_settings.enabledAt = NowSec();
	}
	if (_settings.startTime != previousStart
		|| _settings.groups.size() > previous.size()) {
		for (auto &group : _settings.groups) {
			const auto known = std::ranges::any_of(previous, [&](const CollectGroup &old) {
				return old.peerId == group.peerId;
			});
			if (!known || _settings.startTime != previousStart) {
				group.scanFinished = false;
				group.scanOffsetId = 0;
			}
		}
	}
	if (_settings.startTime <= 0) {
		for (auto &group : _settings.groups) {
			group.scanFinished = true;
			group.scanOffsetId = 0;
		}
	}
	_error.clear();
	_retryAtMs = 0;
	bump();
	saveNow();
	scheduleCsv();
	pump();
	maybeAutoPush();
	return {};
}

QString Controller::sendNow() {
	if (!_settings.pushPeerId) {
		return u"请先选择推送频道"_q;
	}
	const auto peer = _session->data().peerLoaded(
		PeerId(PeerIdHelper{ _settings.pushPeerId }));
	if (!peer) {
		return u"请先打开一次这个推送频道"_q;
	}
	if (!peer->isChat() && !peer->isMegagroup() && !peer->isBroadcast()) {
		return u"请选择可以发言的群或频道"_q;
	}
	if (!Data::CanSendTexts(peer)) {
		return u"这个群或频道现在不能发言"_q;
	}
	queueReport();
	return {};
}

void Controller::consider(not_null<HistoryItem*> item) {
	if (!_settings.enabled
		|| !item->isRegular()
		|| item->isLocal()
		|| item->isSending()
		|| item->isScheduled()) {
		return;
	}
	const auto peer = item->history()->peer;
	if (!peer->isChat() && !peer->isMegagroup()) {
		return;
	}
	const auto from = item->from();
	const auto user = from->asUser();
	auto speak = SpeakView();
	speak.groupId = peer->id.value;
	speak.date = item->date();
	speak.service = item->isService();
	speak.fromUser = user != nullptr;
	speak.bot = user && user->isBot();
	speak.userId = user ? peerToUser(user->id).bare : 0;
	if (!AcceptSpeak(_settings, speak)) {
		return;
	}
	applySpeak(
		peer->id.value,
		BareId(peer),
		std::uint64_t(item->id.bare),
		peer->name(),
		speak.userId,
		user->username(),
		user->name(),
		speak.date,
		NowSec());
}

void Controller::applySpeak(
		std::uint64_t groupId,
		std::uint64_t bareGroupId,
		std::uint64_t messageId,
		const QString &groupTitle,
		std::uint64_t userId,
		const QString &username,
		const QString &displayName,
		std::int64_t date,
		std::int64_t seenAt) {
	if (!messageId) {
		return;
	}
	const auto key = std::make_pair(groupId, messageId);
	const auto countMessage = _counted.insert(key).second;
	auto incoming = CollectedUser();
	incoming.groupId = groupId;
	incoming.bareGroupId = bareGroupId;
	incoming.userId = userId;
	incoming.groupTitle = groupTitle.toStdString();
	incoming.username = UserRelay::NormalizeUsername(username.toStdString());
	incoming.displayName = displayName.toStdString();
	incoming.firstSeen = seenAt;
	incoming.lastSpeak = date;
	if (!RememberSpeak(_users, incoming, countMessage)) {
		return;
	}
	if (countMessage) {
		++_statsRevision;
		_statsDirty = true;
	}
	bump();
	saveSoon();
	scheduleCsv();
	maybeAutoPush();
}

void Controller::pump() {
	maybeAutoPush();
	if (_requestId || !_settings.enabled) {
		return;
	}
	const auto now = NowMs();
	if (_retryAtMs > now) {
		_timer.callOnce(int(std::min<std::int64_t>(_retryAtMs - now, 60 * 60 * 1000)));
		return;
	}
	if (_settings.startTime <= 0) {
		if (_settings.enabled) {
			_timer.callOnce(30 * 1000);
		}
		return;
	}
	for (auto index = 0; index < int(_settings.groups.size()); ++index) {
		auto &group = _settings.groups[index];
		if (group.scanFinished) {
			continue;
		}
		const auto peer = _session->data().peerLoaded(
			PeerId(PeerIdHelper{ group.peerId }));
		if (!peer) {
			_timer.callOnce(2000);
			return;
		}
		_scanIndex = index;
		const auto groupId = group.peerId;
		const auto offsetId = int(group.scanOffsetId);
		_requestId = _session->api().request(MTPmessages_GetHistory(
			peer->input(),
			MTP_int(offsetId),
			MTP_int(0),
			MTP_int(0),
			MTP_int(kHistoryPage),
			MTP_int(0),
			MTP_int(0),
			MTP_long(0)
		)).done(crl::guard(this, [=](const MTPmessages_Messages &result) {
			_requestId = 0;
			const auto loaded = _session->data().peerLoaded(
				PeerId(PeerIdHelper{ groupId }));
			if (!loaded || _scanIndex < 0
				|| _scanIndex >= int(_settings.groups.size())
				|| _settings.groups[_scanIndex].peerId != groupId) {
				pump();
				return;
			}
			auto &current = _settings.groups[_scanIndex];
			const auto page = ParsePage(_session, result);
			if (!page.recognized) {
				_error = u"历史读取失败"_q;
				_retryAtMs = NowMs() + 5000;
				bump();
				saveNow();
				_timer.callOnce(5000);
				return;
			}
			auto oldest = current.scanOffsetId;
			auto sawOlder = page.rows.empty();
			for (const auto &row : page.rows) {
				if (!oldest || row.messageId < oldest) {
					oldest = row.messageId;
				}
				if (row.date < _settings.startTime) {
					sawOlder = true;
					continue;
				}
				auto speak = SpeakView();
				speak.groupId = groupId;
				speak.userId = row.userId;
				speak.date = row.date;
				speak.service = row.service;
				speak.fromUser = row.fromUser;
				speak.bot = row.bot;
				if (!AcceptSpeak(_settings, speak)) {
					continue;
				}
				applySpeak(
					groupId,
					BareId(loaded),
					row.messageId,
					loaded->name(),
					row.userId,
					row.username,
					row.displayName,
					row.date,
					NowSec());
			}
			if (current.scanOffsetId && oldest >= current.scanOffsetId) {
				sawOlder = true;
			}
			current.scanOffsetId = oldest;
			if (sawOlder || page.noMore) {
				current.scanFinished = true;
			}
			_error.clear();
			bump();
			saveNow();
			maybeAutoPush();
			_timer.callOnce(kScanGapMs);
		})).fail(crl::guard(this, [=](const MTP::Error &error) {
			_requestId = 0;
			const auto type = error.type();
			_error = type;
			const auto seconds = FloodSeconds(type);
			_retryAtMs = NowMs() + (seconds ? seconds * 1000 : 5000);
			bump();
			saveNow();
			_timer.callOnce(std::max(seconds, 1) * 1000);
		})).send();
		return;
	}
	if (_settings.enabled) {
		_timer.callOnce(30 * 1000);
	}
}

void Controller::bump() {
	_revision = _revision.current() + 1;
}

void Controller::saveSoon() {
	_saveTimer.callOnce(400);
}

void Controller::scheduleCsv() {
	_csvDirty = true;
	_csvTimer.callOnce(800);
}

void Controller::load() {
	auto file = QFile(_path);
	if (!file.open(QIODevice::ReadOnly)) {
		return;
	}
	try {
		const auto root = json::parse(file.readAll().toStdString());
		_settings.enabled = root.value("enabled", false);
		_settings.startTime = root.value("startTime", std::int64_t(0));
		_settings.enabledAt = root.value("enabledAt", std::int64_t(0));
		_settings.pushPeerId = ReadU64(root, "pushPeerId");
		_settings.pushTitle = root.value("pushTitle", std::string());
		_settings.pushIntervalMinutes = root.value("pushIntervalMinutes", 30);
		_lastPushAt = root.value("lastPushAt", std::int64_t(0));
		_statsRevision = root.value("statsRevision", 0);
		_pushedRevision = root.value("pushedRevision", 0);
		if (root.contains("groups") && root["groups"].is_array()) {
			for (const auto &node : root["groups"]) {
				auto group = CollectGroup();
				group.peerId = ReadU64(node, "peerId");
				group.bareId = ReadU64(node, "bareId");
				group.title = node.value("title", std::string());
				group.username = node.value("username", std::string());
				group.scanFinished = node.value("scanFinished", false);
				group.scanOffsetId = ReadU64(node, "scanOffsetId");
				if (group.peerId) {
					_settings.groups.push_back(std::move(group));
				}
			}
		}
		if (root.contains("users") && root["users"].is_array()) {
			for (const auto &node : root["users"]) {
				auto user = CollectedUser();
				user.groupId = ReadU64(node, "groupId");
				user.bareGroupId = ReadU64(node, "bareGroupId");
				user.userId = ReadU64(node, "userId");
				user.groupTitle = node.value("groupTitle", std::string());
				user.username = node.value("username", std::string());
				user.displayName = node.value("displayName", std::string());
				user.speakCount = node.value("speakCount", std::int64_t(0));
				user.firstSeen = node.value("firstSeen", std::int64_t(0));
				user.lastSpeak = node.value("lastSpeak", std::int64_t(0));
				if (user.groupId && user.userId) {
					_users.push_back(std::move(user));
				}
			}
		}
		if (root.contains("counted") && root["counted"].is_array()) {
			for (const auto &node : root["counted"]) {
				const auto groupId = ReadU64(node, "group");
				const auto messageId = ReadU64(node, "msg");
				if (groupId && messageId) {
					_counted.insert(std::make_pair(groupId, messageId));
				}
			}
		}
	} catch (...) {
		_counted.clear();
		_settings = {};
		_users.clear();
	}
}

void Controller::saveNow() {
	try {
		auto root = json::object();
		root["enabled"] = _settings.enabled;
		root["startTime"] = _settings.startTime;
		root["enabledAt"] = _settings.enabledAt;
		root["pushPeerId"] = U64(_settings.pushPeerId);
		root["pushTitle"] = _settings.pushTitle;
		root["pushIntervalMinutes"] = _settings.pushIntervalMinutes;
		root["lastPushAt"] = _lastPushAt;
		root["statsRevision"] = _statsRevision;
		root["pushedRevision"] = _pushedRevision;
		auto groups = json::array();
		for (const auto &group : _settings.groups) {
			groups.push_back({
				{ "peerId", U64(group.peerId) },
				{ "bareId", U64(group.bareId) },
				{ "title", group.title },
				{ "username", group.username },
				{ "scanFinished", group.scanFinished },
				{ "scanOffsetId", U64(group.scanOffsetId) },
			});
		}
		auto users = json::array();
		for (const auto &user : _users) {
			users.push_back({
				{ "groupId", U64(user.groupId) },
				{ "bareGroupId", U64(user.bareGroupId) },
				{ "userId", U64(user.userId) },
				{ "groupTitle", user.groupTitle },
				{ "username", user.username },
				{ "displayName", user.displayName },
				{ "speakCount", user.speakCount },
				{ "firstSeen", user.firstSeen },
				{ "lastSpeak", user.lastSpeak },
			});
		}
		auto counted = json::array();
		for (const auto &key : _counted) {
			counted.push_back({
				{ "group", U64(key.first) },
				{ "msg", U64(key.second) },
			});
		}
		root["groups"] = std::move(groups);
		root["users"] = std::move(users);
		root["counted"] = std::move(counted);
		QDir().mkpath(QFileInfo(_path).absolutePath());
		auto file = QSaveFile(_path);
		if (!file.open(QIODevice::WriteOnly)) {
			return;
		}
		const auto bytes = QByteArray::fromStdString(root.dump());
		if (file.write(bytes) != bytes.size() || !file.commit()) {
			return;
		}
	} catch (...) {
	}
}

bool Controller::ensureCsv() {
	try {
		QDir().mkpath(QFileInfo(_csvPath).absolutePath());
		auto file = QFile(_csvPath);
		if (file.exists() && file.size() > 0) {
			return true;
		}
		if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
			return false;
		}
		auto bytes = QByteArray("\xEF\xBB\xBF", 3);
		bytes += QByteArray::fromStdString(CollectCsvHeader());
		bytes += '\n';
		return file.write(bytes) == bytes.size();
	} catch (...) {
		return false;
	}
}

void Controller::writeCsv() {
	if (!_csvDirty && QFile::exists(_csvPath)) {
		return;
	}
	try {
		auto bytes = QByteArray("\xEF\xBB\xBF", 3);
		bytes += QByteArray::fromStdString(CollectCsvHeader());
		bytes += '\n';
		for (const auto &user : _users) {
			bytes += QByteArray::fromStdString(FormatCollectRow(user));
			bytes += '\n';
		}
		QDir().mkpath(QFileInfo(_csvPath).absolutePath());
		auto file = QFile(_csvPath);
		if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
			_csvDirty = true;
			_csvTimer.callOnce(2000);
			return;
		}
		if (file.write(bytes) != bytes.size()) {
			_csvDirty = true;
			_csvTimer.callOnce(2000);
			return;
		}
		_csvDirty = false;
	} catch (...) {
		_csvDirty = true;
	}
}

void Controller::maybeAutoPush() {
	if (_settings.pushIntervalMinutes <= 0 || !_settings.pushPeerId) {
		return;
	}
	if (!_statsDirty || _statsRevision == _pushedRevision) {
		return;
	}
	const auto now = NowSec();
	const auto wait = std::int64_t(_settings.pushIntervalMinutes) * 60;
	if (_lastPushAt > 0 && now < _lastPushAt + wait) {
		const auto left = int((_lastPushAt + wait - now) * 1000);
		_timer.callOnce(std::max(left, 1000));
		return;
	}
	if (!_pushQueue.empty()) {
		return;
	}
	queueReport();
}

void Controller::queueReport() {
	const auto stamp = QString::fromStdString(
		UserRelay::FormatBeijingTime(NowSec()));
	const auto report = QString::fromStdString(
		BuildCollectReport(_users, stamp.toStdString()));
	_pushQueue.clear();
	constexpr auto kLimit = 4096;
	auto rest = report;
	while (!rest.isEmpty()) {
		if (rest.size() <= kLimit) {
			_pushQueue.push_back(rest);
			break;
		}
		auto cut = rest.lastIndexOf('\n', kLimit - 1);
		if (cut <= 0) {
			cut = kLimit;
		}
		_pushQueue.push_back(rest.left(cut));
		rest = rest.mid(cut).trimmed();
		if (!rest.isEmpty()) {
			rest.prepend(u"【群发言用户采集汇总】续\n"_q);
		}
	}
	sendNextChunk();
}

void Controller::sendNextChunk() {
	if (_pushQueue.empty()) {
		return;
	}
	const auto peer = _session->data().peerLoaded(
		PeerId(PeerIdHelper{ _settings.pushPeerId }));
	if (!peer || !Data::CanSendTexts(peer)) {
		_error = u"推送频道不能发言"_q;
		_pushQueue.clear();
		bump();
		return;
	}
	const auto text = _pushQueue.front();
	_pushQueue.pop_front();
	auto action = Api::SendAction(_session->data().history(peer));
	action.clearDraft = false;
	auto message = Api::MessageToSend(action);
	message.textWithTags = { text };
	_session->api().sendMessage(std::move(message));
	if (_pushQueue.empty()) {
		_lastPushAt = NowSec();
		_pushedRevision = _statsRevision;
		_statsDirty = false;
		saveSoon();
		return;
	}
	_pushTimer.callOnce(1500);
}

void Controller::openTable() {
	_csvDirty = true;
	writeCsv();
	if (!QFile::exists(_csvPath) && !ensureCsv()) {
		File::ShowInFolder(cWorkingDir());
		return;
	}
	File::Launch(_csvPath);
}

} // namespace UserCollect
