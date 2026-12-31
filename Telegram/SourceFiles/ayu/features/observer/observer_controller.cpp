// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/observer/observer_controller.h"

#include "ayu/features/observer/observer_logic.h"
#include "ayu/features/observer/observer_store.h"
#include "ayu/features/observer/observer_xlsx.h"
#include "ayu/features/observer/observer_env.h"
#include "api/api_common.h"
#include "apiwrap.h"
#include "base/timer.h"
#include "base/unixtime.h"
#include "core/file_utilities.h"
#include "data/data_channel.h"
#include "data/data_chat.h"
#include "data/data_chat_participant_status.h"
#include "data/data_document.h"
#include "data/data_file_origin.h"
#include "data/data_photo.h"
#include "data/data_photo_media.h"
#include "history/history_item_components.h"
#include "history/history_item_reply_markup.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "dialogs/dialogs_indexed_list.h"
#include "dialogs/dialogs_main_list.h"
#include "history/history.h"
#include "history/history_item.h"
#include "history/view/history_view_element.h"
#include "main/main_session.h"

#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QUrl>
#include <QtCore/QUrlQuery>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkProxy>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

#include <QtCore/QDir>
#include <QtCore/QFile>

#include <algorithm>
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
	_blacklist = LoadBlacklist();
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

	if (!target->collect.enabled
		&& !target->speaker
		&& !target->textLog
		&& !target->channelLinks) {
		return;
	}
	if (IsCollectibleGroup(peer)) {
		collectSpeaker(item);
		collectText(item, extractText(item));
	} else if (IsCollectibleChannel(peer)) {
		collectChannel(item, extractText(item));
		collectText(item, extractText(item));
	}
}

void Controller::syncTargets() {
	auto next = std::vector<TargetToggle>();
	auto seen = std::set<std::int64_t>();
	const auto addPeer = [&](not_null<PeerData*> peer) {
		if (!IsCollectibleGroup(peer) && !IsCollectibleChannel(peer)) {
			return;
		}
		if (const auto chat = peer->asChat()) {
			if (!chat->amIn()) {
				return;
			}
		} else if (const auto channel = peer->asChannel()) {
			if (!channel->amIn()) {
				return;
			}
		}
		const auto key = PeerKey(peer);
		if (!seen.insert(key).second) {
			return;
		}
		auto target = TargetToggle();
		target.peerId = key;
		target.kind = IsCollectibleChannel(peer)
			? TargetKind::Channel
			: TargetKind::Group;
		target.title = peer->name().toStdString();
		if (const auto old = FindTarget(_config, target.peerId)) {
			target.speaker = old->speaker;
			target.textLog = old->textLog;
			target.channelLinks = old->channelLinks;
			target.collect = old->collect;
		}
		next.push_back(std::move(target));
	};
	const auto scan = [&](Dialogs::MainList *list) {
		if (!list) {
			return;
		}
		for (const auto &row : list->indexed()->all()) {
			if (const auto history = row->history()) {
				addPeer(history->peer);
			}
		}
	};
	scan(_session->data().chatsList());
	_session->data().enumerateGroups(addPeer);
	_session->data().enumerateBroadcasts([&](not_null<ChannelData*> channel) {
		addPeer(channel);
	});
	if (next.empty() && !_config.targets.empty()
		&& !_session->data().chatsListLoaded(nullptr)) {
		return;
	}
	_config.targets = std::move(next);
	if (!_config.selectedPeerId && !_config.targets.empty()) {
		_config.selectedPeerId = _config.targets.front().peerId;
	}
	saveSoon();
	bump();
}

void Controller::backfillToday() {
	_config.selectedDate = TodayBeijing().toStdString();
	saveSoon();
	backfillSelected();
	bump();
}

void Controller::backfillPeer(std::int64_t peerId) {
	_config.selectedPeerId = peerId;
	_config.selectedDate = TodayBeijing().toStdString();
	saveSoon();
	backfillSelected();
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

void Controller::setCollectEnabled(std::int64_t peerId, bool enabled) {
	if (const auto target = FindTarget(_config, peerId)) {
		target->collect.enabled = enabled;
		target->speaker = enabled;
		target->textLog = enabled;
		target->channelLinks = enabled;
		saveSoon();
		if (enabled) {
			selectPeer(peerId);
			backfillSelected();
		}
		bump();
	}
}

void Controller::setCollectFlags(std::int64_t peerId, CollectFlags flags) {
	if (const auto target = FindTarget(_config, peerId)) {
		flags.enabled = target->collect.enabled;
		target->collect = flags;
		saveSoon();
		bump();
	}
}

void Controller::setYellowThreshold(int threshold) {
	_config.spam.yellowThreshold = std::max(threshold, 2);
	RecountSpam(_data, _config.spam);
	saveSoon();
	bump();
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
	if (!peer->username().isEmpty()) {
		_config.push.botTarget = ('@' + peer->username()).toStdString();
	} else if (peer->isChannel()) {
		_config.push.botTarget = QString::number(
			-(1000000000000LL + BareId(peer))).toStdString();
	} else {
		_config.push.botTarget = QString::number(BareId(peer)).toStdString();
	}
	saveSoon();
	bump();
}

void Controller::setPushTarget(const QString &target) {
	_config.push.peerId = 0;
	_config.push.title = target.trimmed().toStdString();
	_config.push.botTarget = target.trimmed().toStdString();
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

QString Controller::exportExcel() {
	return WriteExcel(_data, _config, ExportDir());
}

void Controller::setBotToken(const QString &token) {
	_config.push.botToken = token.trimmed().toStdString();
	saveSoon();
	bump();
}

void Controller::testBotPush(Fn<void(QString)> done) {
	const auto token = QString::fromStdString(_config.push.botToken);
	const auto target = QString::fromStdString(
		_config.push.botTarget.empty()
			? _config.push.title
			: _config.push.botTarget);
	if (token.isEmpty() || target.isEmpty()) {
		done(u"请先填写 Bot Token，并在卡片④选择目标频道"_q);
		return;
	}
	const auto manager = new QNetworkAccessManager();
	const auto proxy = CurrentProxy();
	if (!proxy.host.empty() && proxy.port > 0) {
		auto network = QNetworkProxy();
		network.setType(proxy.kind == ProxyKind::Http
			? QNetworkProxy::HttpProxy
			: QNetworkProxy::Socks5Proxy);
		network.setHostName(QString::fromStdString(proxy.host));
		network.setPort(quint16(proxy.port));
		network.setUser(QString::fromStdString(proxy.user));
		network.setPassword(QString::fromStdString(proxy.password));
		manager->setProxy(network);
	}
	auto url = QUrl(u"https://api.telegram.org/bot"_q + token + u"/sendMessage"_q);
	auto query = QUrlQuery();
	query.addQueryItem(u"chat_id"_q, target);
	query.addQueryItem(u"text"_q, u"观察工具测试推送"_q);
	url.setQuery(query);
	const auto reply = manager->get(QNetworkRequest(url));
	QObject::connect(reply, &QNetworkReply::finished, [=] {
		const auto body = reply->readAll();
		const auto ok = reply->error() == QNetworkReply::NoError;
		reply->deleteLater();
		manager->deleteLater();
		done(ok ? u"测试推送成功"_q : QString::fromUtf8(body));
	});
}

void Controller::openExportDir() {
	QDir().mkpath(ExportDir());
	File::ShowInFolder(ExportDir());
}

void Controller::pushNow() {
	if (!_config.push.botToken.empty()) {
		testBotPush([](QString) {});
		return;
	}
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
			&& row.date == _config.selectedDate
			&& !blacklisted(row.userId)) {
			result.push_back(row);
		}
	}
	return result;
}

std::vector<TextRow> Controller::previewTexts() const {
	auto result = std::vector<TextRow>();
	for (const auto &row : _data.texts) {
		if (row.peerId == _config.selectedPeerId
			&& row.date == _config.selectedDate
			&& !blacklisted(row.userId)) {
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
		return true;
	}
	const auto from = item->from();
	if (from->isUser() || from->isChannel() || from->isChat()) {
		return true;
	}
	return false;
}

QString Controller::extractText(not_null<HistoryItem*> item) const {
	return NormalizeText(item->originalText().text);
}

void Controller::collectSpeaker(not_null<HistoryItem*> item) {
	if (!acceptSpeaker(item)) {
		return;
	}
	const auto peer = item->history()->peer;
	const auto from = item->from();
	const auto user = from->asUser();
	const auto userId = user
		? std::int64_t(user->id.value)
		: BareId(from);
	auto display = from->name();
	if (user && user->isBot()) {
		display += u" [机器人]"_q;
	} else if (item->displayHiddenSenderInfo()) {
		display = item->displayHiddenSenderInfo()->name;
	}
	const auto date = BeijingDate(item->date()).toStdString();
	for (auto &row : _data.speakers) {
		if (row.peerId == PeerKey(peer)
			&& row.userId == userId
			&& row.date == date) {
			++row.rawSpeakCount;
			row.speakCount = row.rawSpeakCount;
			row.lastSpeak = item->date();
			row.username = from->username().toStdString();
			row.displayName = display.toStdString();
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
		.userId = userId,
		.username = from->username().toStdString(),
		.displayName = display.toStdString(),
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
	const auto peer = item->history()->peer;
	const auto target = FindTarget(_config, PeerKey(peer));
	const auto flags = target ? target->collect : CollectFlags();
	const auto from = item->from();
	const auto user = from->asUser();
	for (const auto &row : _data.texts) {
		if (row.peerId == PeerKey(peer)
			&& row.messageId == std::int32_t(item->id.bare)) {
			return;
		}
	}
	auto note = QString();
	auto display = from->name();
	auto userId = user ? std::int64_t(user->id.value) : BareId(from);
	if (user && user->isBot()) {
		note = u"[机器人]"_q;
		display += u" [机器人]"_q;
	} else if (item->displayHiddenSenderInfo()) {
		note = u"[匿名]"_q;
		display = item->displayHiddenSenderInfo()->name;
		userId = BareId(peer);
	} else if (from->isChannel() && from != peer) {
		note = u"[马甲]"_q;
		userId = BareId(from);
	}
	auto content = QString();
	auto mediaPath = QString();
	const auto media = item->media();
	const auto caption = text;
	if (media) {
		if (const auto photo = media->photo()) {
			if (flags.photo || flags.enabled) {
				const auto name = u"media/%1.jpg"_q.arg(item->id.bare);
				mediaPath = name;
				if (!flags.typeOnly) {
					QDir().mkpath(ExportDir() + u"/media"_q);
					photo->load(Data::PhotoSize::Large, item->fullId());
					const auto view = photo->createMediaView();
					if (view && view->loaded()) {
						view->saveToFile(ExportDir() + '/' + name);
					}
				}
				content = flags.typeOnly
					? (u"[图片]｜"_q + caption)
					: (u"[图片] "_q + name + u"｜"_q + caption);
			}
		} else if (const auto document = media->document()) {
			const auto voice = document->isVoiceMessage();
			const auto video = document->isVideoFile();
			if ((voice && (flags.voice || flags.enabled))
				|| (video && (flags.video || flags.enabled))
				|| (!voice && !video && (flags.fileLink || flags.enabled))) {
				const auto file = document->filename().isEmpty()
					? (QString::number(item->id.bare) + u".bin"_q)
					: document->filename();
				mediaPath = u"media/"_q + file;
				if (!flags.typeOnly) {
					QDir().mkpath(ExportDir() + u"/media"_q);
					document->save(
						item->fullId(),
						ExportDir() + '/' + mediaPath);
				}
				if (voice) {
					content = flags.typeOnly
						? u"[语音]｜"_q + caption
						: (u"[语音] "_q + mediaPath);
				} else if (video) {
					content = flags.typeOnly
						? (u"[视频]｜"_q + caption)
						: (u"[视频] "_q + mediaPath + u"｜"_q + caption);
				} else {
					content = flags.typeOnly
						? (u"[文件]｜"_q + caption)
						: (u"[文件] "_q + mediaPath);
				}
			}
		}
	}
	if (content.isEmpty()) {
		if (!flags.text && !flags.enabled && text.isEmpty()) {
			return;
		}
		content = text;
	}
	if (const auto markup = item->inlineReplyMarkup()) {
		auto buttons = QStringList();
		for (const auto &row : markup->data.rows) {
			for (const auto &button : row) {
				if (button.type == HistoryMessageMarkupButton::Type::Url) {
					buttons.push_back(
						button.text
						+ '('
						+ QString::fromUtf8(button.data)
						+ ')');
				} else {
					buttons.push_back(button.text);
				}
			}
		}
		if (!buttons.isEmpty()) {
			content += u" [按钮] "_q + buttons.join(u" | "_q);
		}
	}
	if (content.isEmpty() && note.isEmpty() && !flags.enabled) {
		return;
	}
	_data.texts.push_back({
		.date = BeijingDate(item->date()).toStdString(),
		.time = BeijingTime(item->date()).toStdString(),
		.peerId = PeerKey(peer),
		.bareId = BareId(peer),
		.messageId = std::int32_t(item->id.bare),
		.groupTitle = peer->name().toStdString(),
		.userId = userId,
		.displayName = display.toStdString(),
		.username = from->username().toStdString(),
		.text = content.toStdString(),
		.note = note.toStdString(),
		.mediaPath = mediaPath.toStdString(),
		.spam = false,
		.repeatIndex = 1,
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
	auto extracted = QStringList();
	auto links = 0;
	auto buttons = 0;
	auto rest = text;
	while (true) {
		const auto http = rest.indexOf(u"http"_q);
		const auto at = rest.indexOf(u'@');
		const auto tme = rest.indexOf(u"t.me/"_q);
		auto pos = -1;
		if (http >= 0) {
			pos = http;
		}
		if (tme >= 0 && (pos < 0 || tme < pos)) {
			pos = tme;
		}
		if (at >= 0 && (pos < 0 || at < pos)) {
			pos = at;
		}
		if (pos < 0) {
			break;
		}
		auto end = pos;
		while (end < rest.size() && !rest[end].isSpace()) {
			++end;
		}
		extracted.push_back(rest.mid(pos, end - pos));
		++links;
		rest = rest.mid(end);
	}
	if (const auto markup = item->inlineReplyMarkup()) {
		for (const auto &row : markup->data.rows) {
			for (const auto &button : row) {
				++buttons;
				if (button.type == HistoryMessageMarkupButton::Type::Url) {
					extracted.push_back(
						button.text + '(' + QString::fromUtf8(button.data) + ')');
				} else {
					extracted.push_back(button.text);
				}
			}
		}
	}
	auto channelRow = ChannelRow();
	channelRow.date = BeijingDate(item->date()).toStdString();
	channelRow.time = BeijingTime(item->date()).toStdString();
	channelRow.peerId = PeerKey(peer);
	channelRow.bareId = BareId(peer);
	channelRow.messageId = std::int32_t(item->id.bare);
	channelRow.channelTitle = peer->name().toStdString();
	channelRow.channelUsername = peer->username().toStdString();
	channelRow.title = snippet.toStdString();
	channelRow.link = ChannelPostLink(
		peer->username(),
		BareId(peer),
		std::int32_t(item->id.bare)).toStdString();
	channelRow.extracted = extracted.join(u" | "_q).toStdString();
	channelRow.views = item->viewsCount();
	channelRow.linkCount = links;
	channelRow.buttonCount = buttons;
	channelRow.timestamp = item->date();
	_data.channels.push_back(std::move(channelRow));
	RecountSpam(_data, _config.spam);
	saveSoon();
	bump();
}

bool Controller::blacklisted(std::int64_t userId) const {
	for (const auto &row : _blacklist) {
		if (row.userId == userId) {
			return true;
		}
	}
	return false;
}

const std::vector<BlacklistEntry> &Controller::blacklist() const {
	return _blacklist;
}

void Controller::addBlacklist(
		std::int64_t userId,
		const QString &name,
		const QString &source) {
	if (!userId || blacklisted(userId)) {
		return;
	}
	_blacklist.push_back({
		.userId = userId,
		.displayName = name.toStdString(),
		.source = source.toStdString(),
		.addedAt = BeijingStamp(base::unixtime::now()).toStdString(),
	});
	SaveBlacklist(_blacklist);
	bump();
}

void Controller::removeBlacklist(std::int64_t userId) {
	_blacklist.erase(
		std::remove_if(_blacklist.begin(), _blacklist.end(), [&](const BlacklistEntry &row) {
			return row.userId == userId;
		}),
		_blacklist.end());
	SaveBlacklist(_blacklist);
	bump();
}

QString Controller::exportExcelSplit() {
	auto last = QString();
	for (const auto &target : _config.targets) {
		if (!target.collect.enabled) {
			continue;
		}
		auto copy = _config;
		copy.selectedPeerId = target.peerId;
		last = WriteExcel(_data, copy, ExportDir());
	}
	return last.isEmpty() ? ExportDir() : last;
}

QString Controller::exportExcelCombined() {
	auto copy = _config;
	copy.selectedPeerId = 0;
	return WriteExcel(_data, copy, ExportDir());
}

QString Controller::exportBlacklist() {
	return WriteBlacklistExcel(_blacklist, ExportDir());
}

QString Controller::exportChannelLinks(std::int64_t peerId) {
	auto copy = _config;
	copy.selectedPeerId = peerId;
	return WriteExcel(_data, copy, ExportDir());
}

void Start(not_null<Main::Session*> session) {
	Controller::Get(session);
}

void NotifyNewMessage(not_null<HistoryItem*> item) {
	Controller::Get(&item->history()->peer->session()).consider(item);
}

} // namespace Ayu::Observer
