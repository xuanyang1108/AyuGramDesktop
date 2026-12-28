// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/observer/observer_controller.h"

#include "ayu/features/observer/observer_logic.h"
#include "ayu/features/observer/observer_store.h"
#include "api/api_common.h"
#include "apiwrap.h"
#include "base/timer.h"
#include "base/unixtime.h"
#include "core/file_utilities.h"
#include "data/data_channel.h"
#include "data/data_chat_participant_status.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "dialogs/dialogs_indexed_list.h"
#include "dialogs/dialogs_main_list.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/view/history_view_element.h"
#include "main/main_session.h"

#include <QtCore/QDir>
#include <QtCore/QFile>

#include <deque>
#include <map>
#include <set>

namespace Ayu::Observer {
namespace {

constexpr auto kAnonymousBotId = UserId(1087968824);
constexpr auto kSaveDelay = crl::time(800);
constexpr auto kHistoryLimit = 100;

[[nodiscard]] std::map<Main::Session*, std::unique_ptr<Controller>> &Map() {
	static auto result = std::map<Main::Session*, std::unique_ptr<Controller>>();
	return result;
}

[[nodiscard]] std::int64_t PeerKey(not_null<PeerData*> peer) {
	return std::int64_t(peer->id.value);
}

[[nodiscard]] std::int64_t BareId(not_null<PeerData*> peer) {
	if (peer->isChannel()) {
		return std::int64_t(peerToChannel(peer->id).bare);
	} else if (peer->isChat()) {
		return std::int64_t(peerToChat(peer->id).bare);
	}
	return std::int64_t(peer->id.value);
}

[[nodiscard]] bool IsCollectibleGroup(not_null<PeerData*> peer) {
	return peer->isChat() || peer->isMegagroup();
}

[[nodiscard]] bool IsCollectibleChannel(not_null<PeerData*> peer) {
	return peer->isBroadcast();
}

} // namespace

Controller &Controller::Get(not_null<Main::Session*> session) {
	auto &slot = Map()[session];
	if (!slot) {
		slot = std::unique_ptr<Controller>(new Controller(session));
		session->lifetime().add([session] {
			Map().erase(session);
		});
	}
	return *slot;
}

Controller *Controller::TryGet(not_null<Main::Session*> session) {
	const auto it = Map().find(session);
	return (it == Map().end()) ? nullptr : it->second.get();
}

Controller::Controller(not_null<Main::Session*> session)
: _session(session)
, _api(&session->mtp())
, _saveTimer([=] { saveNow(); })
, _pushTimer([=] { maybePush(); })
, _chunkTimer([=] { sendNextChunk(); }) {
	_config = LoadConfig();
	_data = LoadData();
	if (_config.selectedDate.empty()) {
		_config.selectedDate = TodayBeijing().toStdString();
	}
	RecountSpam(_data, _config.spam);
	_session->data().newItemAdded(
	) | rpl::on_next([=](not_null<HistoryItem*> item) {
		consider(item);
	}, _lifetime);
	_session->data().chatsListChanges(
	) | rpl::on_next([=](Data::Folder *) {
		syncTargets();
	}, _lifetime);
	_session->data().chatsListLoadedEvents(
	) | rpl::on_next([=](Data::Folder *) {
		syncTargets();
	}, _lifetime);
	syncTargets();
	_pushTimer.callEach(15 * crl::time(1000));
}

void Controller::consider(not_null<HistoryItem*> item) {
	if (!item->isRegular() || item->isService()) {
		return;
	}
	const auto peer = item->history()->peer;
	const auto key = PeerKey(peer);
	const auto target = FindTarget(_config, key);
	if (!target) {
		return;
	}
	const auto seenKey = std::make_pair(key, std::int32_t(item->id.bare));
	if (_seen.contains(seenKey)) {
		return;
	}
	_seen.insert(seenKey);

	if (IsCollectibleGroup(peer)) {
		if (target->speaker) {
			collectSpeaker(item);
		}
		if (target->textLog) {
			const auto text = extractText(item);
			if (!text.isEmpty()) {
				collectText(item, text);
			}
		}
	} else if (IsCollectibleChannel(peer) && target->channelLinks) {
		collectChannel(item, extractText(item));
	}
}

void Controller::syncTargets() {
	auto next = std::vector<TargetToggle>();
	const auto list = _session->data().chatsList()->indexed();
	for (const auto &row : list->all()) {
		const auto history = row->history();
		if (!history) {
			continue;
		}
		const auto peer = history->peer;
		if (!IsCollectibleGroup(peer) && !IsCollectibleChannel(peer)) {
			continue;
		}
		auto target = TargetToggle();
		target.peerId = PeerKey(peer);
		target.kind = IsCollectibleChannel(peer)
			? TargetKind::Channel
			: TargetKind::Group;
		target.title = peer->name().toStdString();
		if (const auto old = FindTarget(_config, target.peerId)) {
			target.speaker = old->speaker;
			target.textLog = old->textLog;
			target.channelLinks = old->channelLinks;
		}
		next.push_back(std::move(target));
	}
	_config.targets = std::move(next);
	if (!_config.selectedPeerId && !_config.targets.empty()) {
		_config.selectedPeerId = _config.targets.front().peerId;
	}
	saveSoon();
	bump();
}

void Controller::backfillSelected() {
	const auto peer = _session->data().peerLoaded(
		PeerId(PeerIdHelper(std::uint64_t(_config.selectedPeerId))));
	if (!peer) {
		return;
	}
	requestHistory(peer, 0);
}

void Controller::requestHistory(not_null<PeerData*> peer, int offsetId) {
	if (_historyRequest) {
		return;
	}
	_historyRequest = _api.request(MTPmessages_GetHistory(
		peer->input(),
		MTP_int(offsetId),
		MTP_int(0),
		MTP_int(0),
		MTP_int(kHistoryLimit),
		MTP_int(0),
		MTP_int(0),
		MTP_long(0)
	)).done(crl::guard(this, [=](const MTPmessages_Messages &result) {
		_historyRequest = 0;
		auto oldest = 0;
		auto reached = false;
		const auto selected = QString::fromStdString(_config.selectedDate);
		const auto handle = [&](const MTPVector<MTPMessage> &messages) {
			_session->data().processMessages(messages, NewMessageType::Existing);
			for (const auto &message : messages.v) {
				auto date = TimeId(0);
				auto id = 0;
				message.match([&](const MTPDmessage &data) {
					date = data.vdate().v;
					id = data.vid().v;
				}, [&](const MTPDmessageService &data) {
					date = data.vdate().v;
					id = data.vid().v;
				}, [&](const MTPDmessageEmpty &) {
				});
				if (id && (!oldest || id < oldest)) {
					oldest = id;
				}
				if (date && BeijingDate(date) < selected) {
					reached = true;
				}
			}
		};
		result.match([&](const MTPDmessages_messages &data) {
			_session->data().processUsers(data.vusers());
			_session->data().processChats(data.vchats());
			handle(data.vmessages());
		}, [&](const MTPDmessages_messagesSlice &data) {
			_session->data().processUsers(data.vusers());
			_session->data().processChats(data.vchats());
			handle(data.vmessages());
		}, [&](const MTPDmessages_channelMessages &data) {
			_session->data().processUsers(data.vusers());
			_session->data().processChats(data.vchats());
			handle(data.vmessages());
		}, [&](const MTPDmessages_messagesNotModified &) {
		});
		const auto history = _session->data().history(peer);
		for (const auto &block : history->blocks) {
			for (const auto &view : block->messages) {
				consider(view->data());
			}
		}
		if (!reached && oldest > 0) {
			requestHistory(peer, oldest);
		} else {
			bump();
		}
	})).fail(crl::guard(this, [=](const MTP::Error &) {
		_historyRequest = 0;
	})).send();
}

const Config &Controller::config() const {
	return _config;
}

const CollectedData &Controller::data() const {
	return _data;
}

rpl::producer<> Controller::changes() const {
	return _changes.events();
}

std::vector<TargetToggle> Controller::visibleTargets() const {
	return _config.targets;
}

void Controller::selectPeer(std::int64_t peerId) {
	_config.selectedPeerId = peerId;
	saveSoon();
	bump();
}

void Controller::setDate(const QString &date) {
	_config.selectedDate = date.toStdString();
	saveSoon();
	backfillSelected();
	bump();
}

void Controller::setSpeaker(std::int64_t peerId, bool enabled) {
	if (const auto target = FindTarget(_config, peerId)) {
		target->speaker = enabled;
		saveSoon();
		bump();
	}
}

void Controller::setTextLog(std::int64_t peerId, bool enabled) {
	if (const auto target = FindTarget(_config, peerId)) {
		target->textLog = enabled;
		saveSoon();
		if (enabled) {
			backfillSelected();
		}
		bump();
	}
}

void Controller::setChannelLinks(std::int64_t peerId, bool enabled) {
	if (const auto target = FindTarget(_config, peerId)) {
		target->channelLinks = enabled;
		saveSoon();
		if (enabled) {
			backfillSelected();
		}
		bump();
	}
}

void Controller::setSpamEnabled(bool enabled) {
	_config.spam.enabled = enabled;
	RecountSpam(_data, _config.spam);
	saveSoon();
	bump();
}

void Controller::setSpamThreshold(int threshold) {
	_config.spam.threshold = std::max(threshold, 2);
	RecountSpam(_data, _config.spam);
	saveSoon();
	bump();
}

void Controller::setExcludeSpam(bool enabled) {
	_config.spam.excludeFromCounts = enabled;
	RecountSpam(_data, _config.spam);
	saveSoon();
	bump();
}

void Controller::setPushEnabled(bool enabled) {
	_config.push.enabled = enabled;
	saveSoon();
	bump();
}

void Controller::setPushPeer(not_null<PeerData*> peer) {
	_config.push.peerId = PeerKey(peer);
	_config.push.title = peer->name().toStdString();
	saveSoon();
	bump();
}

void Controller::setPushInterval(int minutes) {
	_config.push.intervalMinutes = std::max(minutes, 1);
	saveSoon();
	bump();
}

void Controller::setPanelOpen(bool open) {
	_config.panelOpen = open;
	saveSoon();
}

QString Controller::exportCsv() {
	QDir().mkpath(ExportDir());
	const auto stamp = TodayBeijing();
	const auto write = [&](const QString &name, const QString &body) {
		auto file = QFile(ExportDir() + '/' + name);
		if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
			return false;
		}
		const auto bytes = WithUtf8Bom(body);
		return file.write(bytes) == bytes.size();
	};
	write(u"speaker_"_q + stamp + u".csv"_q, SpeakerCsv(_data.speakers));
	write(u"group_text_"_q + stamp + u".csv"_q, TextCsv(_data.texts));
	write(u"channel_links_"_q + stamp + u".csv"_q, ChannelCsv(_data.channels));
	return ExportDir();
}

void Controller::openExportDir() {
	QDir().mkpath(ExportDir());
	File::ShowInFolder(ExportDir());
}

void Controller::pushNow() {
	if (!_config.push.peerId) {
		return;
	}
	const auto report = BuildPushReport(_data, BeijingStamp(base::unixtime::now()));
	_pushQueue.clear();
	for (const auto &chunk : SplitTelegramText(report)) {
		_pushQueue.push_back(chunk);
	}
	sendNextChunk();
}

std::vector<SpeakerRow> Controller::previewSpeakers() const {
	auto result = std::vector<SpeakerRow>();
	for (const auto &row : _data.speakers) {
		if (row.peerId == _config.selectedPeerId
			&& row.date == _config.selectedDate) {
			result.push_back(row);
		}
	}
	return result;
}

std::vector<TextRow> Controller::previewTexts() const {
	auto result = std::vector<TextRow>();
	for (const auto &row : _data.texts) {
		if (row.peerId == _config.selectedPeerId
			&& row.date == _config.selectedDate) {
			result.push_back(row);
		}
	}
	return result;
}

std::vector<ChannelRow> Controller::previewChannels() const {
	auto result = std::vector<ChannelRow>();
	for (const auto &row : _data.channels) {
		if (row.peerId == _config.selectedPeerId
			&& row.date == _config.selectedDate) {
			result.push_back(row);
		}
	}
	return result;
}

std::vector<SpamHit> Controller::previewSpam() const {
	auto result = std::vector<SpamHit>();
	for (const auto &row : _data.spamHits) {
		if (row.peerId == _config.selectedPeerId
			&& row.date == _config.selectedDate) {
			result.push_back(row);
		}
	}
	return result;
}

int Controller::spamCountForSelected() const {
	return int(previewSpam().size());
}

QString Controller::pushStatusText() const {
	if (!_config.push.enabled) {
		return u"未开启"_q;
	}
	if (_lastPushAt <= 0) {
		return u"有变化才推 · 等待首次"_q;
	}
	const auto next = _lastPushAt
		+ std::int64_t(_config.push.intervalMinutes) * 60;
	return u"有变化才推 · 下次 "_q + BeijingTime(next);
}

void Controller::saveSoon() {
	_saveTimer.callOnce(kSaveDelay);
}

void Controller::saveNow() {
	SaveConfig(_config);
	SaveData(_data);
}

void Controller::bump() {
	++_revision;
	_changes.fire({});
}

void Controller::maybePush() {
	if (!_config.push.enabled || !_config.push.peerId) {
		return;
	}
	if (_revision == _pushedRevision) {
		return;
	}
	const auto now = std::int64_t(base::unixtime::now());
	const auto wait = std::int64_t(_config.push.intervalMinutes) * 60;
	if (_lastPushAt > 0 && now < _lastPushAt + wait) {
		return;
	}
	pushNow();
}

void Controller::sendNextChunk() {
	if (_pushQueue.empty()) {
		return;
	}
	const auto peer = _session->data().peerLoaded(
		PeerId(PeerIdHelper(std::uint64_t(_config.push.peerId))));
	if (!peer || !Data::CanSendTexts(peer)) {
		_pushQueue.clear();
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
		_lastPushAt = base::unixtime::now();
		_pushedRevision = _revision;
		saveSoon();
		return;
	}
	_chunkTimer.callOnce(1500);
}

bool Controller::acceptSpeaker(not_null<HistoryItem*> item) const {
	if (item->displayHiddenSenderInfo()) {
		return false;
	}
	const auto from = item->from();
	if (!from->isUser()) {
		return false;
	}
	const auto user = from->asUser();
	if (!user || user->isBot() || user->id == kAnonymousBotId) {
		return false;
	}
	return true;
}

QString Controller::extractText(not_null<HistoryItem*> item) const {
	return NormalizeText(item->originalText().text);
}

void Controller::collectSpeaker(not_null<HistoryItem*> item) {
	if (!acceptSpeaker(item)) {
		return;
	}
	const auto peer = item->history()->peer;
	const auto user = item->from()->asUser();
	const auto date = BeijingDate(item->date()).toStdString();
	for (auto &row : _data.speakers) {
		if (row.peerId == PeerKey(peer)
			&& row.userId == std::int64_t(user->id.value)
			&& row.date == date) {
			++row.rawSpeakCount;
			row.speakCount = row.rawSpeakCount;
			row.lastSpeak = item->date();
			row.username = user->username().toStdString();
			row.displayName = user->name().toStdString();
			RecountSpam(_data, _config.spam);
			saveSoon();
			bump();
			return;
		}
	}
	_data.speakers.push_back({
		.date = date,
		.peerId = PeerKey(peer),
		.bareId = BareId(peer),
		.groupTitle = peer->name().toStdString(),
		.userId = std::int64_t(user->id.value),
		.username = user->username().toStdString(),
		.displayName = user->name().toStdString(),
		.speakCount = 1,
		.rawSpeakCount = 1,
		.spamCount = 0,
		.firstSeen = item->date(),
		.lastSpeak = item->date(),
	});
	RecountSpam(_data, _config.spam);
	saveSoon();
	bump();
}

void Controller::collectText(not_null<HistoryItem*> item, const QString &text) {
	if (!acceptSpeaker(item) && item->from()->isUser()) {
		if (const auto user = item->from()->asUser()) {
			if (user->isBot()) {
				return;
			}
		}
	}
	const auto peer = item->history()->peer;
	const auto from = item->from();
	const auto user = from->asUser();
	for (const auto &row : _data.texts) {
		if (row.peerId == PeerKey(peer)
			&& row.messageId == std::int32_t(item->id.bare)) {
			return;
		}
	}
	_data.texts.push_back({
		.date = BeijingDate(item->date()).toStdString(),
		.time = BeijingTime(item->date()).toStdString(),
		.peerId = PeerKey(peer),
		.bareId = BareId(peer),
		.messageId = std::int32_t(item->id.bare),
		.groupTitle = peer->name().toStdString(),
		.userId = user ? std::int64_t(user->id.value) : 0,
		.displayName = from->name().toStdString(),
		.username = from->username().toStdString(),
		.text = text.toStdString(),
		.spam = false,
		.timestamp = item->date(),
	});
	RecountSpam(_data, _config.spam);
	saveSoon();
	bump();
}

void Controller::collectChannel(
		not_null<HistoryItem*> item,
		const QString &text) {
	const auto peer = item->history()->peer;
	for (const auto &row : _data.channels) {
		if (row.peerId == PeerKey(peer)
			&& row.messageId == std::int32_t(item->id.bare)) {
			return;
		}
	}
	const auto snippet = FirstLineSnippet(
		text.isEmpty() ? u"无文字内容"_q : text);
	_data.channels.push_back({
		.date = BeijingDate(item->date()).toStdString(),
		.time = BeijingTime(item->date()).toStdString(),
		.peerId = PeerKey(peer),
		.bareId = BareId(peer),
		.messageId = std::int32_t(item->id.bare),
		.channelTitle = peer->name().toStdString(),
		.channelUsername = peer->username().toStdString(),
		.title = snippet.toStdString(),
		.link = ChannelPostLink(
			peer->username(),
			BareId(peer),
			std::int32_t(item->id.bare)).toStdString(),
		.spam = false,
		.timestamp = item->date(),
	});
	RecountSpam(_data, _config.spam);
	saveSoon();
	bump();
}

void Start(not_null<Main::Session*> session) {
	Controller::Get(session);
}

void NotifyNewMessage(not_null<HistoryItem*> item) {
	Controller::Get(&item->history()->peer->session()).consider(item);
}

} // namespace Ayu::Observer
