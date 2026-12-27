// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/user_relay/relay_controller.h"

#include "ayu/features/user_relay/relay_errors.h"

#include "api/api_common.h"
#include "ayu/libs/json.hpp"
#include "base/algorithm.h"
#include "base/call_delayed.h"
#include "base/random.h"
#include "data/business/data_shortcut_messages.h"
#include "core/file_utilities.h"
#include "data/data_document.h"
#include "data/data_forum_topic.h"
#include "data/data_media_types.h"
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

namespace UserRelay {
namespace {

constexpr auto kOutputCap = 10000;
constexpr auto kHistoryPage = 100;

using json = nlohmann::json;

[[nodiscard]] std::int64_t NowMs() {
	return std::chrono::duration_cast<std::chrono::milliseconds>(
		std::chrono::system_clock::now().time_since_epoch()).count();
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

[[nodiscard]] PendingItem ReadPending(const json &node) {
	return PendingItem{
		.sourcePeerId = ReadU64(node, "source"),
		.messageId = ReadU64(node, "id"),
		.date = node.value("date", std::int64_t(0)),
		.groupedId = ReadU64(node, "group"),
		.live = false,
		.queuedAtMs = 0,
	};
}

[[nodiscard]] json WritePending(const PendingItem &item) {
	return json{
		{ "source", U64(item.sourcePeerId) },
		{ "id", U64(item.messageId) },
		{ "date", item.date },
		{ "group", U64(item.groupedId) },
	};
}

[[nodiscard]] bool ViewOnceMedia(const MTPMessageMedia &media) {
	if (media.type() == mtpc_messageMediaPhoto) {
		return media.c_messageMediaPhoto().vttl_seconds().value_or_empty() > 0;
	} else if (media.type() == mtpc_messageMediaDocument) {
		const auto &data = media.c_messageMediaDocument();
		return data.vttl_seconds().value_or_empty() > 0;
	}
	return false;
}

[[nodiscard]] QString ClipSummary(QString text) {
	if (text.size() > 300) {
		text = text.left(300);
	}
	return text;
}

[[nodiscard]] QString DocumentLabel(not_null<DocumentData*> document) {
	if (document->sticker()) {
		return u"[贴纸]"_q;
	} else if (document->isVoiceMessage()) {
		return u"[语音]"_q;
	} else if (document->isAnimation()) {
		return u"[GIF]"_q;
	} else if (document->isVideoFile()) {
		return u"[视频]"_q;
	}
	return u"[文件]"_q;
}

[[nodiscard]] QString MediaLabel(const MTPMessageMedia &media) {
	if (media.type() == mtpc_messageMediaPhoto) {
		return u"[图片]"_q;
	} else if (media.type() != mtpc_messageMediaDocument) {
		return {};
	}
	const auto &data = media.c_messageMediaDocument();
	if (data.is_voice() || data.is_round()) {
		return data.is_voice() ? u"[语音]"_q : u"[视频]"_q;
	} else if (data.is_video()) {
		return u"[视频]"_q;
	}
	const auto document = data.vdocument();
	if (!document || document->type() != mtpc_document) {
		return u"[文件]"_q;
	}
	auto sticker = false;
	auto animated = false;
	auto voice = false;
	auto video = false;
	for (const auto &attribute : document->c_document().vattributes().v) {
		switch (attribute.type()) {
		case mtpc_documentAttributeSticker:
			sticker = true;
			break;
		case mtpc_documentAttributeAnimated:
			animated = true;
			break;
		case mtpc_documentAttributeAudio:
			voice = voice || attribute.c_documentAttributeAudio().is_voice();
			break;
		case mtpc_documentAttributeVideo:
			video = true;
			break;
		default:
			break;
		}
	}
	if (sticker) {
		return u"[贴纸]"_q;
	} else if (voice) {
		return u"[语音]"_q;
	} else if (animated) {
		return u"[GIF]"_q;
	} else if (video) {
		return u"[视频]"_q;
	}
	return u"[文件]"_q;
}

[[nodiscard]] QString JoinSummary(const QString &label, const QString &text) {
	if (label.isEmpty()) {
		return ClipSummary(text);
	} else if (text.trimmed().isEmpty()) {
		return label;
	}
	return ClipSummary(label + u" "_q + text);
}

[[nodiscard]] QString ItemSummary(not_null<HistoryItem*> item) {
	const auto text = item->originalText().text;
	const auto media = item->media();
	if (!media) {
		return ClipSummary(text);
	} else if (media->photo()) {
		return JoinSummary(u"[图片]"_q, text);
	} else if (const auto document = media->document()) {
		return JoinSummary(DocumentLabel(document), text);
	}
	return ClipSummary(text);
}

[[nodiscard]] QString ItemSender(not_null<HistoryItem*> item) {
	return item->from()->name();
}

[[nodiscard]] HistoryRow ReadRow(
		not_null<Main::Session*> session,
		not_null<PeerData*> peer,
		const MTPMessage &message) {
	if (message.type() != mtpc_message) {
		return {};
	}
	const auto &data = message.c_message();
	auto row = HistoryRow();
	row.messageId = std::uint64_t(data.vid().v);
	row.date = data.vdate().v;
	row.service = false;
	row.noForwards = !peer->allowsForwarding() || data.is_noforwards();
	if (const auto fromId = data.vfrom_id()) {
		const auto fromPeer = peerFromMTP(*fromId);
		if (peerIsUser(fromPeer)) {
			const auto userId = peerToUser(fromPeer);
			row.fromUserId = userId.bare;
			if (const auto user = session->data().userLoaded(userId)) {
				row.fromUsername = user->username().toStdString();
			}
		}
	}
	if (const auto groupedId = data.vgrouped_id()) {
		row.groupedId = std::uint64_t(groupedId->v);
	}
	if (const auto media = data.vmedia()) {
		row.viewOnce = ViewOnceMedia(*media);
	}
	return row;
}

struct ParsedHint {
	std::uint64_t messageId = 0;
	QString sender;
	QString summary;
};

struct ParsedPage {
	std::vector<HistoryRow> rows;
	std::vector<ParsedHint> hints;
	bool noMore = false;
	bool recognized = false;
};

[[nodiscard]] ParsedHint ReadHint(
		not_null<Main::Session*> session,
		not_null<PeerData*> peer,
		const MTPMessage &message) {
	auto hint = ParsedHint();
	if (message.type() != mtpc_message) {
		return hint;
	}
	const auto &data = message.c_message();
	hint.messageId = std::uint64_t(data.vid().v);
	hint.sender = peer->name();
	if (const auto fromId = data.vfrom_id()) {
		const auto fromPeer = peerFromMTP(*fromId);
		if (const auto from = session->data().peerLoaded(fromPeer)) {
			hint.sender = from->name();
		}
	}
	const auto text = qs(data.vmessage());
	if (const auto media = data.vmedia()) {
		hint.summary = JoinSummary(MediaLabel(*media), text);
	} else {
		hint.summary = ClipSummary(text);
	}
	return hint;
}

[[nodiscard]] ParsedPage ParsePage(
		not_null<Main::Session*> session,
		not_null<PeerData*> peer,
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
		if (message.type() == mtpc_messageService) {
			const auto &data = message.c_messageService();
			if (!data.vid().v) {
				continue;
			}
			auto row = HistoryRow();
			row.messageId = std::uint64_t(data.vid().v);
			row.date = data.vdate().v;
			row.service = true;
			if (const auto fromId = data.vfrom_id()) {
				const auto fromPeer = peerFromMTP(*fromId);
				if (peerIsUser(fromPeer)) {
					row.fromUserId = peerToUser(fromPeer).bare;
				}
			}
			parsed.rows.push_back(std::move(row));
			continue;
		}
		auto row = ReadRow(session, peer, message);
		if (row.messageId) {
			parsed.hints.push_back(ReadHint(session, peer, message));
			parsed.rows.push_back(std::move(row));
		}
	}
	return parsed;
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

void ReadTargetProgress(TargetState &target, const json &node) {
	const auto append = [&](const json &list) {
		if (!list.is_array()) {
			return;
		}
		for (const auto &itemNode : list) {
			auto item = ReadPending(itemNode);
			if (item.messageId && !AlreadyQueued(target, item.sourcePeerId, item.messageId)) {
				InsertPending(target, item);
			}
		}
	};
	if (node.contains("pending")) {
		append(node["pending"]);
	}
	if (node.contains("inFlight")) {
		append(node["inFlight"]);
	}
	if (node.contains("handled") && node["handled"].is_array()) {
		for (const auto &idNode : node["handled"]) {
			auto wrapped = json{ { "id", idNode } };
			const auto id = ReadU64(wrapped, "id");
			if (id) {
				target.handled.insert(id);
			}
		}
	}
	target.forwardedCount = node.value("forwardedCount", std::int64_t(0));
	target.skippedCount = node.value("skippedCount", std::int64_t(0));
	target.lastError = node.value("lastError", std::string());
	target.retryAtMs = node.value("retryAtMs", std::int64_t(0));
	target.lastSentAtMs = node.value("lastSentAtMs", std::int64_t(0));
	target.lastSentDate = node.value("lastSentDate", std::int64_t(0));
}

[[nodiscard]] json WriteTarget(const TargetState &target) {
	auto pending = json::array();
	for (const auto &item : target.pending) {
		pending.push_back(WritePending(item));
	}
	auto inFlight = json::array();
	for (const auto &item : target.inFlight) {
		inFlight.push_back(WritePending(item));
	}
	auto handled = json::array();
	for (const auto id : target.handled) {
		handled.push_back(U64(id));
	}
	const auto &fields = target.fields;
	return json{
		{ "peerId", U64(fields.peerId) },
		{ "topicId", fields.topicId },
		{ "isForum", fields.isForum },
		{ "title", fields.title },
		{ "topicTitle", fields.topicTitle },
		{ "pending", std::move(pending) },
		{ "inFlight", std::move(inFlight) },
		{ "handled", std::move(handled) },
		{ "forwardedCount", target.forwardedCount },
		{ "skippedCount", target.skippedCount },
		{ "lastError", target.lastError },
		{ "retryAtMs", target.retryAtMs },
		{ "lastSentAtMs", target.lastSentAtMs },
		{ "lastSentDate", target.lastSentDate },
	};
}

} // namespace

Controller::Controller(not_null<Main::Session*> session)
: _session(session)
, _timer([=] { pump(); })
, _saveTimer([=] { saveNow(); })
, _keepAlive([=] { ensureRunning(); }) {
	_path = cWorkingDir()
		+ u"tdata/ayu_user_relay_"_q
		+ QString::number(_session->userId().bare)
		+ u".json"_q;
	_recordsPath = cWorkingDir() + u"relay_records.csv"_q;
	load();
	refreshSourceKinds();
	_keepAlive.callEach(crl::time(5000));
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
	_keepAlive.cancel();
	if (_requestId) {
		_session->api().request(base::take(_requestId)).cancel();
	}
	saveNow();
}

void Controller::arm() {
	pump();
}

std::vector<RuleFields> Controller::rules() const {
	auto result = std::vector<RuleFields>();
	result.reserve(_rules.size());
	for (const auto &state : _rules) {
		result.push_back(state.fields);
	}
	return result;
}

QString Controller::progressText(std::uint64_t id) const {
	const auto state = find(id);
	if (!state) {
		return {};
	}
	return QString::fromStdString(ProgressText(*state));
}

rpl::producer<> Controller::structureChanges() const {
	return _structure.events();
}

rpl::producer<QString> Controller::watchProgress(std::uint64_t id) const {
	return _progressRevision.value() | rpl::map([=](int) {
		return progressText(id);
	});
}

QString Controller::saveRule(RuleFields fields) {
	refreshSourceKinds();
	for (auto &source : fields.sources) {
		if (const auto peer = _session->data().peerLoaded(
				PeerId(PeerIdHelper{ source.peerId }))) {
			source.broadcast = peer->isBroadcast();
		}
	}
	if (const auto error = PrepareRule(fields); !error.empty()) {
		return QString::fromStdString(error);
	}
	for (const auto &state : _rules) {
		auto existing = state.fields;
		MirrorTargets(existing);
		if (state.fields.id != fields.id && TargetsOverlap(existing, fields)) {
			return u"已经有一条相同的规则"_q;
		}
	}
	auto turnedOn = fields.enabled;
	if (!fields.id) {
		auto nextId = std::uint64_t(0);
		for (const auto &state : _rules) {
			nextId = std::max(nextId, state.fields.id);
		}
		fields.id = nextId + 1;
		auto created = RuleState();
		created.fields = std::move(fields);
		_rules.push_back(std::move(created));
	} else if (const auto state = find(fields.id)) {
		turnedOn = fields.enabled && !state->fields.enabled;
		ApplyFields(*state, fields);
	} else {
		return u"这条规则已经不在了"_q;
	}
	if (const auto state = find(fields.id)) {
		if (state->fields.startMode == StartMode::Sync) {
			if (turnedOn) {
				state->fields.startTime = NowMs() / 1000;
				ResetProgress(*state);
			}
			state->scanFinished = true;
			for (auto &source : state->sources) {
				source.scanFinished = true;
			}
		}
		if (!state->fields.enabled) {
			for (auto index = 0; index < int(state->targets.size()); ++index) {
				if (!state->targets[index].inFlight.empty()) {
					UndoTake(*state, index);
				}
			}
			if (!accountEnabled()) {
				_timer.cancel();
				if (_requestId) {
					_session->api().request(base::take(_requestId)).cancel();
				}
			}
		}
	}
	bumpStructure();
	saveNow();
	if (const auto state = find(fields.id); state && state->fields.enabled) {
		pump();
	}
	return {};
}

void Controller::deleteRule(std::uint64_t id) {
	std::erase_if(_rules, [&](const RuleState &state) {
		return state.fields.id == id;
	});
	bumpStructure();
	saveNow();
}

void Controller::setEnabled(std::uint64_t id, bool enabled) {
	const auto state = find(id);
	if (!state || state->fields.enabled == enabled) {
		return;
	}
	state->fields.enabled = enabled;
	if (enabled && state->fields.startMode == StartMode::Sync) {
		state->fields.startTime = NowMs() / 1000;
		ResetProgress(*state);
		state->scanFinished = true;
		for (auto &source : state->sources) {
			source.scanFinished = true;
		}
	}
	if (!enabled) {
		for (auto index = 0; index < int(state->targets.size()); ++index) {
			if (!state->targets[index].inFlight.empty()) {
				UndoTake(*state, index);
			}
		}
		if (!accountEnabled()) {
			_timer.cancel();
			if (_requestId) {
				_session->api().request(base::take(_requestId)).cancel();
			}
		}
	}
	bumpProgress();
	saveNow();
	if (enabled) {
		pump();
	}
}

bool Controller::accountEnabled() const {
	for (const auto &state : _rules) {
		if (state.fields.enabled) {
			return true;
		}
	}
	return false;
}

bool Controller::accountConfigured() const {
	return !_rules.empty();
}

void Controller::setAccountEnabled(bool enabled) {
	if (_rules.empty()) {
		return;
	}
	setEnabled(_rules.front().fields.id, enabled);
}

QString Controller::accountRoute() const {
	if (_rules.empty()) {
		return u"尚未配置转发规则"_q;
	}
	const auto &fields = _rules.front().fields;
	auto source = fields.sourceTitle.empty()
		? u"来源群/频道"_q
		: QString::fromStdString(fields.sourceTitle);
	if (fields.sources.size() > 1) {
		source = QString::number(fields.sources.size()) + u" 个来源"_q;
	}
	auto target = fields.targetTitle.empty()
		? u"目标群"_q
		: QString::fromStdString(fields.targetTitle);
	if (fields.targets.size() > 1) {
		target = QString::number(fields.targets.size()) + u" 个目标群"_q;
	}
	return source + u" → "_q + target;
}

QString Controller::accountStatus() const {
	if (_rules.empty()) {
		return u"尚未配置转发规则"_q;
	}
	const auto &state = _rules.front();
	if (!state.fields.enabled) {
		return u"已暂停"_q;
	}
	const auto shown = [](const std::string &error) {
		const auto text = QString::fromStdString(error);
		auto code = !text.isEmpty();
		for (const auto ch : text) {
			if (!ch.isUpper() && !ch.isDigit() && ch != QLatin1Char('_')) {
				code = false;
				break;
			}
		}
		return code ? TranslateRpcError(text) : text;
	};
	if (!state.lastError.empty()) {
		return shown(state.lastError);
	}
	for (const auto &target : state.targets) {
		if (!target.lastError.empty()) {
			return shown(target.lastError);
		}
	}
	auto forwarded = std::int64_t(0);
	for (const auto &target : state.targets) {
		forwarded += target.forwardedCount;
	}
	auto mode = (state.fields.startMode == StartMode::Sync)
		? u"同步转发"_q
		: u"补发后同步"_q;
	auto user = QString();
	if (!state.fields.sourceUserTitle.empty()) {
		user = u" · 指定用户 "_q
			+ QString::fromStdString(state.fields.sourceUserTitle);
	} else if (state.fields.sourceUserId) {
		user = u" · 指定用户 "_q
			+ QString::number(state.fields.sourceUserId);
	}
	return mode
		+ user
		+ u" · 已转 "_q
		+ QString::number(forwarded)
		+ u" 条"_q;
}

void Controller::ensureRunning() {
	if (!accountEnabled() || _requestId || _inPump) {
		return;
	}
	pump();
}

void Controller::consider(not_null<HistoryItem*> item) {
	if (_rules.empty()
		|| !item->isRegular()
		|| item->isLocal()
		|| item->isSending()
		|| item->isScheduled()) {
		return;
	}
	const auto peer = item->history()->peer;
	auto message = MessageView();
	message.peerId = peer->id.value;
	message.messageId = std::uint64_t(item->id.bare);
	message.date = item->date();
	message.service = item->isService();
	message.ownOutput = _outputs.contains(OutputKey{
		message.peerId,
		message.messageId,
	});
	message.noForwards = !peer->allowsForwarding() || item->isAyuNoForwards();
	message.groupedId = item->groupId().raw();
	if (const auto from = item->from(); peerIsUser(from->id)) {
		const auto userId = peerToUser(from->id);
		message.fromUserId = userId.bare;
		message.fromUsername = from->username().toStdString();
	}
	if (const auto media = item->media()) {
		message.viewOnce = media->ttlSeconds() > 0;
	}
	rememberHint(
		message.peerId,
		message.messageId,
		peer->name(),
		ItemSender(item),
		ItemSummary(item));
	refreshSourceKinds();
	auto changed = false;
	const auto now = NowMs();
	for (auto &state : _rules) {
		auto skips = std::vector<SkipEvent>();
		if (EnqueueLive(state, message, now, &skips)) {
			changed = true;
		}
		if (!skips.empty()) {
			writeSkips(state, skips);
			changed = true;
		}
	}
	if (!changed) {
		return;
	}
	bumpProgress();
	saveSoon();
	pump();
}

RuleState *Controller::find(std::uint64_t id) {
	const auto it = std::ranges::find(
		_rules,
		id,
		[](const RuleState &state) { return state.fields.id; });
	return (it == _rules.end()) ? nullptr : &*it;
}

const RuleState *Controller::find(std::uint64_t id) const {
	const auto it = std::ranges::find(
		_rules,
		id,
		[](const RuleState &state) { return state.fields.id; });
	return (it == _rules.end()) ? nullptr : &*it;
}

void Controller::rememberOutput(OutputKey key) {
	if (!_outputs.insert(key).second) {
		return;
	}
	_outputOrder.push_back(key);
	while (int(_outputOrder.size()) > kOutputCap) {
		_outputs.erase(_outputOrder.front());
		_outputOrder.pop_front();
	}
}

std::vector<std::uint64_t> Controller::rememberOutputs(
		const MTPUpdates &updates,
		std::uint64_t targetPeerId) {
	auto forwarded = std::vector<std::uint64_t>();
	const auto takeMessage = [&](const MTPMessage &message) {
		auto peerId = PeerId();
		auto msgId = std::uint64_t(0);
		if (message.type() == mtpc_message) {
			const auto &data = message.c_message();
			peerId = peerFromMTP(data.vpeer_id());
			msgId = std::uint64_t(data.vid().v);
		} else if (message.type() == mtpc_messageService) {
			const auto &data = message.c_messageService();
			peerId = peerFromMTP(data.vpeer_id());
			msgId = std::uint64_t(data.vid().v);
		} else {
			return;
		}
		if (!msgId || peerId.value != targetPeerId) {
			return;
		}
		rememberOutput(OutputKey{ peerId.value, msgId });
		forwarded.push_back(msgId);
		for (auto &state : _rules) {
			if (state.fields.sourcePeerId == peerId.value) {
				DropQueued(state, msgId);
			}
		}
	};
	const auto takeUpdate = [&](const MTPUpdate &update) {
		if (update.type() == mtpc_updateNewMessage) {
			takeMessage(update.c_updateNewMessage().vmessage());
		} else if (update.type() == mtpc_updateNewChannelMessage) {
			takeMessage(update.c_updateNewChannelMessage().vmessage());
		}
	};
	if (updates.type() == mtpc_updates) {
		for (const auto &update : updates.c_updates().vupdates().v) {
			takeUpdate(update);
		}
	} else if (updates.type() == mtpc_updatesCombined) {
		const auto &data = updates.c_updatesCombined();
		for (const auto &update : data.vupdates().v) {
			takeUpdate(update);
		}
	} else if (updates.type() == mtpc_updateShort) {
		takeUpdate(updates.c_updateShort().vupdate());
	} else if (updates.type() == mtpc_updateShortChatMessage) {
		const auto &data = updates.c_updateShortChatMessage();
		const auto peerId = peerFromChat(ChatId(data.vchat_id().v)).value;
		const auto msgId = std::uint64_t(data.vid().v);
		if (msgId && peerId == targetPeerId) {
			rememberOutput(OutputKey{ peerId, msgId });
			forwarded.push_back(msgId);
			for (auto &state : _rules) {
				if (state.fields.sourcePeerId == peerId) {
					DropQueued(state, msgId);
				}
			}
		}
	}
	return forwarded;
}

void Controller::pump() {
	if (_inPump) {
		_pumpAgain = true;
		return;
	}
	if (_requestId || _rules.empty()) {
		return;
	}
	_inPump = true;
	const auto leave = [&] {
		_inPump = false;
		if (_pumpAgain) {
			_pumpAgain = false;
			pump();
		}
	};
	const auto now = NowMs();
	auto waitMs = 0;
	const auto count = int(_rules.size());
	for (auto step = 0; step != count; ++step) {
		const auto index = (_cursor + step) % count;
		auto &state = _rules[index];
		const auto action = TakeStep(state, now);
		if (action.kind == StepKind::Wait) {
			const auto delay = std::max(action.waitMs, 1);
			waitMs = waitMs ? std::min(waitMs, delay) : delay;
			continue;
		} else if (action.kind == StepKind::Idle) {
			continue;
		}
		const auto sourceIndex = (action.sourceIndex >= 0
			&& action.sourceIndex < int(state.sources.size()))
			? action.sourceIndex
			: 0;
		const auto sourceId = state.sources.empty()
			? state.fields.sourcePeerId
			: state.sources[sourceIndex].fields.peerId;
		const auto source = _session->data().peerLoaded(
			PeerId(PeerIdHelper{ sourceId }));
		if (action.kind == StepKind::Scan) {
			if (!source) {
				waitMs = waitMs ? std::min(waitMs, 2000) : 2000;
				continue;
			}
			refreshSourceKinds();
			_cursor = (index + 1) % count;
			const auto ruleId = state.fields.id;
			const auto scanSourceId = sourceId;
			const auto offsetId = int(state.sources.empty()
				? state.scanOffsetId
				: state.sources[sourceIndex].scanOffsetId);
			_requestId = _session->api().request(MTPmessages_GetHistory(
				source->input(),
				MTP_int(offsetId),
				MTP_int(0),
				MTP_int(0),
				MTP_int(kHistoryPage),
				MTP_int(0),
				MTP_int(0),
				MTP_long(0)
			)).done(crl::guard(this, [=](const MTPmessages_Messages &result) {
				_requestId = 0;
				const auto rule = find(ruleId);
				const auto loaded = _session->data().peerLoaded(
					PeerId(PeerIdHelper{ scanSourceId }));
				if (rule && loaded) {
					const auto page = ParsePage(_session, loaded, result);
					if (!page.recognized) {
						rule->lastError = "历史读取失败";
						rule->retryAtMs = NowMs() + 5000;
					} else {
						for (const auto &hint : page.hints) {
							rememberHint(
								scanSourceId,
								hint.messageId,
								loaded->name(),
								hint.sender,
								hint.summary);
						}
						refreshSourceKinds();
						const auto applied = ApplyHistoryPage(
							*rule,
							sourceIndex,
							page.rows,
							page.noMore);
						writeSkips(*rule, applied.skips);
					}
					bumpProgress();
					saveNow();
				}
				_timer.callOnce(kScanGapMs);
			})).fail(crl::guard(this, [=](const MTP::Error &error) {
				_requestId = 0;
				if (const auto rule = find(ruleId)) {
					const auto type = error.type();
					rule->lastError = type.toStdString();
					const auto seconds = FloodSeconds(type);
					rule->retryAtMs = NowMs() + (seconds ? seconds * 1000 : 5000);
					bumpProgress();
					saveNow();
					_timer.callOnce(std::max(seconds, 1) * 1000);
				}
			})).send();
			leave();
			return;
		}
		if (action.targetIndex < 0
			|| action.targetIndex >= int(state.targets.size())) {
			continue;
		}
		const auto targetFields = state.targets[action.targetIndex].fields;
		const auto forwardFromId = action.sourcePeerId
			? action.sourcePeerId
			: sourceId;
		const auto forwardFrom = _session->data().peerLoaded(
			PeerId(PeerIdHelper{ forwardFromId }));
		if (!forwardFrom) {
			UndoTake(state, action.targetIndex);
			waitMs = waitMs ? std::min(waitMs, 2000) : 2000;
			continue;
		}
		if (!forwardFrom->allowsForwarding()) {
			const auto blocked = state.targets[action.targetIndex].inFlight;
			for (const auto &item : blocked) {
				writeRecord(
					state,
					action.targetIndex,
					item.sourcePeerId,
					item.messageId,
					0,
					u"跳过（禁止转发）"_q);
			}
			CompleteFailure(state, action.targetIndex, "禁止转发");
			bumpProgress();
			saveNow();
			_timer.callOnce(1);
			leave();
			return;
		}
		const auto targetPeer = _session->data().peerLoaded(
			PeerId(PeerIdHelper{ targetFields.peerId }));
		if (!targetPeer) {
			UndoTake(state, action.targetIndex);
			waitMs = waitMs ? std::min(waitMs, 2000) : 2000;
			continue;
		}
		_cursor = (index + 1) % count;
		const auto ruleId = state.fields.id;
		const auto targetIndex = action.targetIndex;
		const auto targetPeerId = targetFields.peerId;
		auto ids = QVector<MTPint>();
		auto randomIds = QVector<MTPlong>();
		ids.reserve(int(action.batch.ids.size()));
		randomIds.reserve(int(action.batch.ids.size()));
		for (const auto id : action.batch.ids) {
			ids.push_back(MTP_int(int(id)));
			randomIds.push_back(MTP_long(base::RandomValue<std::uint64_t>()));
		}
		using Flag = MTPmessages_ForwardMessages::Flag;
		const auto hideAuthor = action.batch.mode
			== SendMode::HideForwardedFrom;
		const auto topicRoot = targetFields.topicId;
		const auto useTopic = targetFields.isForum
			&& topicRoot
			&& topicRoot != Data::ForumTopic::kGeneralId;
		const auto flags = Flag(0)
			| (hideAuthor ? Flag::f_drop_author : Flag(0))
			| (useTopic ? Flag::f_top_msg_id : Flag(0));
		const auto topMsgId = useTopic ? topicRoot : 0;
		_requestId = _session->api().request(MTPmessages_ForwardMessages(
			MTP_flags(flags),
			forwardFrom->input(),
			MTP_vector<MTPint>(ids),
			MTP_vector<MTPlong>(randomIds),
			targetPeer->input(),
			MTP_int(topMsgId),
			MTPInputReplyTo(),
			MTP_int(0),
			MTP_int(0),
			MTP_inputPeerEmpty(),
			Data::ShortcutIdToMTP(_session, 0),
			MTP_long(0),
			MTPint(),
			MTP_long(0),
			Api::SuggestToMTP(SuggestOptions())
		)).done(crl::guard(this, [=](const MTPUpdates &result) {
			const auto forwarded = rememberOutputs(result, targetPeerId);
			_session->api().applyUpdates(result);
			_requestId = 0;
			const auto rule = find(ruleId);
			if (rule) {
				const auto sent = (targetIndex >= 0
					&& targetIndex < int(rule->targets.size()))
					? rule->targets[targetIndex].inFlight
					: std::vector<PendingItem>();
				CompleteSuccess(*rule, targetIndex, NowMs());
				for (auto i = 0; i < int(sent.size()); ++i) {
					const auto forwardedId = (i < int(forwarded.size()))
						? forwarded[i]
						: std::uint64_t(0);
					writeRecord(
						*rule,
						targetIndex,
						sent[i].sourcePeerId,
						sent[i].messageId,
						forwardedId,
						u"已转发"_q);
				}
				bumpProgress();
				saveNow();
				_timer.callOnce(1);
			} else {
				pump();
			}
		})).fail(crl::guard(this, [=](const MTP::Error &error) {
			_requestId = 0;
			const auto rule = find(ruleId);
			if (!rule) {
				pump();
				return;
			}
			const auto type = error.type();
			const auto seconds = FloodSeconds(type);
			const auto flood = type.startsWith(u"FLOOD_WAIT_"_q)
				|| type.startsWith(u"FLOOD_PREMIUM_WAIT_"_q)
				|| type.startsWith(u"SLOWMODE_WAIT_"_q);
			const auto permanent = type == u"CHAT_FORWARDS_RESTRICTED"_q
				|| type == u"CHAT_WRITE_FORBIDDEN"_q
				|| type == u"USER_BANNED_IN_CHANNEL"_q
				|| type == u"TOPIC_CLOSED"_q
				|| type == u"MESSAGE_ID_INVALID"_q
				|| type == u"CHAT_ADMIN_REQUIRED"_q
				|| type.startsWith(u"CHAT_SEND_"_q);
			const auto sent = (targetIndex >= 0
				&& targetIndex < int(rule->targets.size()))
				? rule->targets[targetIndex].inFlight
				: std::vector<PendingItem>();
			if (flood) {
				CompleteFlood(*rule, targetIndex, std::max(seconds, 1), NowMs());
			} else if (permanent) {
				CompleteFailure(
					*rule,
					targetIndex,
					TranslateRpcError(type).toStdString());
				const auto status = (type == u"CHAT_FORWARDS_RESTRICTED"_q)
					? u"跳过（禁止转发）"_q
					: TranslateRpcError(type);
				for (const auto &item : sent) {
					writeRecord(
						*rule,
						targetIndex,
						item.sourcePeerId,
						item.messageId,
						0,
						status);
				}
			} else {
				CompleteFlood(*rule, targetIndex, std::max(seconds, 5), NowMs());
			}
			bumpProgress();
			saveNow();
			_timer.callOnce(1);
		})).send();
		leave();
		return;
	}
	if (waitMs > 0) {
		_timer.callOnce(waitMs);
	}
	leave();
}

void Controller::bumpProgress() {
	_progressRevision = _progressRevision.current() + 1;
}

void Controller::bumpStructure() {
	bumpProgress();
	_structure.fire({});
}

void Controller::saveSoon() {
	_saveTimer.callOnce(400);
}

void Controller::load() {
	auto file = QFile(_path);
	if (!file.open(QIODevice::ReadOnly)) {
		return;
	}
	try {
		const auto root = json::parse(file.readAll().toStdString());
		if (root.contains("outputs") && root["outputs"].is_array()) {
			for (const auto &node : root["outputs"]) {
				rememberOutput(OutputKey{
					ReadU64(node, "peer"),
					ReadU64(node, "msg"),
				});
			}
		}
		if (!root.contains("rules") || !root["rules"].is_array()) {
			return;
		}
		for (const auto &node : root["rules"]) {
			auto state = RuleState();
			auto &fields = state.fields;
			fields.id = ReadU64(node, "id");
			fields.sourcePeerId = ReadU64(node, "sourcePeerId");
			fields.sourceUserId = ReadU64(node, "sourceUserId");
			fields.sourceUsername = node.value("sourceUsername", std::string());
			fields.targetPeerId = ReadU64(node, "targetPeerId");
			fields.targetTopicId = node.value("targetTopicId", 0);
			fields.targetIsForum = node.value("targetIsForum", false);
			fields.enabled = node.value("enabled", false);
			fields.startMode = (node.value("startMode", 0) == int(StartMode::ByMessage))
				? StartMode::ByMessage
				: (node.value("startMode", 0) == int(StartMode::Sync))
				? StartMode::Sync
				: StartMode::ByTime;
			fields.startTime = node.value("startTime", std::int64_t(0));
			fields.startMessageId = ReadU64(node, "startMessageId");
			fields.startMessageLink = node.value("startMessageLink", std::string());
			fields.startSourcePeerId = ReadU64(node, "startSourcePeerId");
			fields.sourceLinkId = ReadU64(node, "sourceLinkId");
			fields.sourceLinkUsername = node.value("sourceLinkUsername", std::string());
			fields.intervalMode = (node.value("intervalMode", 0) == int(IntervalMode::Custom))
				? IntervalMode::Custom
				: IntervalMode::Original;
			fields.customIntervalSeconds = node.value("customIntervalSeconds", 0);
			fields.sendMode = node.value("sendMode", 0)
				? SendMode::HideForwardedFrom
				: SendMode::KeepForwardedFrom;
			fields.sourceTitle = node.value("sourceTitle", std::string());
			fields.sourceUserTitle = node.value("sourceUserTitle", std::string());
			fields.targetTitle = node.value("targetTitle", std::string());
			fields.targetTopicTitle = node.value("targetTopicTitle", std::string());
			state.scanFinished = node.value("scanFinished", false);
			state.scanOffsetId = ReadU64(node, "scanOffsetId");
			state.lastError = node.value("lastError", std::string());
			state.retryAtMs = node.value("retryAtMs", std::int64_t(0));
			if (node.contains("sources") && node["sources"].is_array()) {
				for (const auto &sourceNode : node["sources"]) {
					auto source = SourceState();
					source.fields.peerId = ReadU64(sourceNode, "peerId");
					source.fields.title = sourceNode.value("title", std::string());
					source.fields.username = sourceNode.value("username", std::string());
					source.fields.linkId = ReadU64(sourceNode, "linkId");
					source.fields.broadcast = sourceNode.value("broadcast", false);
					source.scanFinished = sourceNode.value("scanFinished", false);
					source.scanOffsetId = ReadU64(sourceNode, "scanOffsetId");
					if (source.fields.peerId) {
						state.sources.push_back(std::move(source));
					}
				}
			}
			if (state.sources.empty() && fields.sourcePeerId) {
				auto source = SourceState();
				source.fields.peerId = fields.sourcePeerId;
				source.fields.title = fields.sourceTitle;
				source.fields.username = fields.sourceLinkUsername;
				source.fields.linkId = fields.sourceLinkId;
				source.scanFinished = node.value("scanFinished", false);
				source.scanOffsetId = ReadU64(node, "scanOffsetId");
				state.sources.push_back(std::move(source));
			}
			for (const auto &source : state.sources) {
				fields.sources.push_back(source.fields);
			}
			const auto storedTargets = node.contains("targets")
				&& node["targets"].is_array()
				&& !node["targets"].empty();
			if (storedTargets) {
				for (const auto &targetNode : node["targets"]) {
					auto target = TargetState();
					target.fields.peerId = ReadU64(targetNode, "peerId");
					target.fields.topicId = targetNode.value("topicId", 0);
					target.fields.isForum = targetNode.value("isForum", false);
					target.fields.title = targetNode.value("title", std::string());
					target.fields.topicTitle = targetNode.value("topicTitle", std::string());
					ReadTargetProgress(target, targetNode);
					if (target.fields.peerId) {
						state.targets.push_back(std::move(target));
					}
				}
			} else if (fields.targetPeerId) {
				auto target = TargetState();
				target.fields.peerId = fields.targetPeerId;
				target.fields.topicId = fields.targetTopicId;
				target.fields.isForum = fields.targetIsForum;
				target.fields.title = fields.targetTitle;
				target.fields.topicTitle = fields.targetTopicTitle;
				ReadTargetProgress(target, node);
				state.targets.push_back(std::move(target));
			}
			for (const auto &target : state.targets) {
				fields.targets.push_back(target.fields);
			}
			MirrorSources(fields);
			MirrorTargets(fields);
			const auto fallbackSource = fields.sourcePeerId;
			for (auto &target : state.targets) {
				for (auto &item : target.pending) {
					if (!item.sourcePeerId) {
						item.sourcePeerId = fallbackSource;
					}
				}
				for (auto &item : target.inFlight) {
					if (!item.sourcePeerId) {
						item.sourcePeerId = fallbackSource;
					}
				}
			}
			if (fields.id) {
				_rules.push_back(std::move(state));
			}
		}
	} catch (...) {
		_rules.clear();
		_outputs.clear();
		_outputOrder.clear();
	}
}

void Controller::saveNow() {
	try {
	refreshSourceKinds();
	auto root = json::object();
	root["version"] = 1;
	auto outputs = json::array();
	for (const auto &key : _outputOrder) {
		outputs.push_back({
			{ "peer", U64(key.peerId) },
			{ "msg", U64(key.messageId) },
		});
	}
	root["outputs"] = std::move(outputs);
	auto rules = json::array();
	for (const auto &state : _rules) {
		const auto &fields = state.fields;
		auto sources = json::array();
		for (const auto &source : state.sources) {
			sources.push_back({
				{ "peerId", U64(source.fields.peerId) },
				{ "title", source.fields.title },
				{ "username", source.fields.username },
				{ "linkId", U64(source.fields.linkId) },
				{ "broadcast", source.fields.broadcast },
				{ "scanFinished", source.scanFinished },
				{ "scanOffsetId", U64(source.scanOffsetId) },
			});
		}
		auto targets = json::array();
		for (const auto &target : state.targets) {
			targets.push_back(WriteTarget(target));
		}
		rules.push_back({
			{ "id", U64(fields.id) },
			{ "sourcePeerId", U64(fields.sourcePeerId) },
			{ "sourceUserId", U64(fields.sourceUserId) },
			{ "sourceUsername", fields.sourceUsername },
			{ "targetPeerId", U64(fields.targetPeerId) },
			{ "targetTopicId", fields.targetTopicId },
			{ "targetIsForum", fields.targetIsForum },
			{ "enabled", fields.enabled },
			{ "startMode", int(fields.startMode) },
			{ "startTime", fields.startTime },
			{ "startMessageId", U64(fields.startMessageId) },
			{ "startMessageLink", fields.startMessageLink },
			{ "startSourcePeerId", U64(fields.startSourcePeerId) },
			{ "sourceLinkId", U64(fields.sourceLinkId) },
			{ "sourceLinkUsername", fields.sourceLinkUsername },
			{ "intervalMode", int(fields.intervalMode) },
			{ "customIntervalSeconds", fields.customIntervalSeconds },
			{ "sendMode", int(fields.sendMode) },
			{ "sourceTitle", fields.sourceTitle },
			{ "sourceUserTitle", fields.sourceUserTitle },
			{ "targetTitle", fields.targetTitle },
			{ "targetTopicTitle", fields.targetTopicTitle },
			{ "scanFinished", state.scanFinished },
			{ "scanOffsetId", U64(state.scanOffsetId) },
			{ "lastError", state.lastError },
			{ "retryAtMs", state.retryAtMs },
			{ "sources", std::move(sources) },
			{ "targets", std::move(targets) },
		});
	}
	root["rules"] = std::move(rules);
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

void Controller::refreshSourceKinds() {
	for (auto &state : _rules) {
		for (auto &source : state.sources) {
			if (const auto peer = _session->data().peerLoaded(
					PeerId(PeerIdHelper{ source.fields.peerId }))) {
				source.fields.broadcast = peer->isBroadcast();
			}
		}
		for (auto &source : state.fields.sources) {
			if (const auto peer = _session->data().peerLoaded(
					PeerId(PeerIdHelper{ source.peerId }))) {
				source.broadcast = peer->isBroadcast();
			}
		}
	}
}

void Controller::rememberHint(
		std::uint64_t peerId,
		std::uint64_t messageId,
		QString sourceTitle,
		QString sender,
		QString summary) {
	if (!peerId || !messageId) {
		return;
	}
	_hints[std::make_pair(peerId, messageId)] = RecordHint{
		std::move(sourceTitle),
		std::move(sender),
		std::move(summary),
	};
	while (_hints.size() > 4000) {
		_hints.erase(_hints.begin());
	}
}

QString Controller::recordsPath() const {
	return _recordsPath;
}

bool Controller::ensureRecordsFile() {
	try {
		QDir().mkpath(QFileInfo(_recordsPath).absolutePath());
		auto file = QFile(_recordsPath);
		if (file.exists() && file.size() > 0) {
			return true;
		}
		if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
			return false;
		}
		auto bytes = QByteArray("\xEF\xBB\xBF", 3);
		bytes += QByteArray::fromStdString(RecordsCsvHeader());
		bytes += '\n';
		return file.write(bytes) == bytes.size();
	} catch (...) {
		return false;
	}
}

void Controller::writeRecord(
		const RuleState &state,
		int targetIndex,
		std::uint64_t sourcePeerId,
		std::uint64_t messageId,
		std::uint64_t forwardedId,
		const QString &status) {
	try {
		if (!ensureRecordsFile()) {
			return;
		}
		auto sourceTitle = QString();
		auto sourceUsername = std::string();
		auto sourceLinkId = std::uint64_t(0);
		for (const auto &source : state.fields.sources) {
			if (source.peerId == sourcePeerId) {
				sourceTitle = QString::fromStdString(source.title);
				sourceUsername = source.username;
				sourceLinkId = source.linkId;
				break;
			}
		}
		if (sourceTitle.isEmpty()) {
			sourceTitle = QString::fromStdString(state.fields.sourceTitle);
		}
		auto sender = sourceTitle;
		auto summary = QString();
		const auto hint = _hints.find(std::make_pair(sourcePeerId, messageId));
		if (hint != _hints.end()) {
			if (!hint->second.sourceTitle.isEmpty()) {
				sourceTitle = hint->second.sourceTitle;
			}
			if (!hint->second.sender.isEmpty()) {
				sender = hint->second.sender;
			}
			summary = hint->second.summary;
		} else if (const auto item = _session->data().message(
				PeerId(PeerIdHelper{ sourcePeerId }),
				MsgId(messageId))) {
			sender = ItemSender(item);
			summary = ItemSummary(item);
			sourceTitle = item->history()->peer->name();
		}
		auto targetTitle = QString();
		auto targetUsername = std::string();
		auto targetLinkId = std::uint64_t(0);
		if (targetIndex >= 0 && targetIndex < int(state.targets.size())) {
			const auto &target = state.targets[targetIndex].fields;
			targetTitle = QString::fromStdString(target.title);
			if (const auto peer = _session->data().peerLoaded(
					PeerId(PeerIdHelper{ target.peerId }))) {
				targetTitle = peer->name();
				targetUsername = NormalizeUsername(
					peer->username().toStdString());
				if (peer->isChannel()) {
					targetLinkId = peerToChannel(peer->id).bare;
				}
			}
		}
		if (const auto peer = _session->data().peerLoaded(
				PeerId(PeerIdHelper{ sourcePeerId }))) {
			sourceTitle = peer->name();
			sourceUsername = NormalizeUsername(peer->username().toStdString());
			if (peer->isChannel()) {
				sourceLinkId = peerToChannel(peer->id).bare;
			}
		}
		const auto account = _session->user()->name()
			+ u" / "_q
			+ QString::number(_session->userId().bare);
		const auto line = FormatRecordCsv(RecordFields{
			.time = FormatBeijingTime(NowMs() / 1000),
			.account = account.toStdString(),
			.source = sourceTitle.toStdString(),
			.sender = sender.toStdString(),
			.target = targetTitle.toStdString(),
			.content = summary.toStdString(),
			.sourceLink = MakeMessageLink(
				sourceUsername,
				sourceLinkId,
				messageId),
			.targetLink = MakeMessageLink(
				targetUsername,
				targetLinkId,
				forwardedId),
			.status = status.toStdString(),
		});
		auto file = QFile(_recordsPath);
		if (!file.open(QIODevice::WriteOnly | QIODevice::Append)) {
			return;
		}
		auto bytes = QByteArray::fromStdString(line);
		bytes += '\n';
		if (file.write(bytes) != bytes.size()) {
			return;
		}
	} catch (...) {
	}
}

void Controller::writeSkips(
		const RuleState &state,
		const std::vector<SkipEvent> &skips) {
	for (const auto &skip : skips) {
		const auto status = (skip.reason == SkipReason::ViewOnce)
			? u"跳过（阅后即焚）"_q
			: u"跳过（禁止转发）"_q;
		writeRecord(
			state,
			skip.targetIndex,
			skip.sourcePeerId,
			skip.messageId,
			0,
			status);
	}
}

void Controller::openRecords() {
	if (!ensureRecordsFile()) {
		File::ShowInFolder(cWorkingDir());
		return;
	}
	File::Launch(_recordsPath);
}

} // namespace UserRelay
