#include "ayu/features/account_cleaner/cleaner_engine.h"

#include "api/api_chat_invite.h"
#include "api/api_common.h"
#include "apiwrap.h"
#include "base/random.h"
#include "base/unixtime.h"
#include "core/application.h"
#include "data/data_channel.h"
#include "data/data_chat.h"
#include "data/data_chat_filters.h"
#include "data/data_folder.h"
#include "data/data_peer.h"
#include "data/data_peer_id.h"
#include "data/data_session.h"
#include "storage/cache/storage_cache_database.h"
#include "data/data_user.h"
#include "dialogs/dialogs_indexed_list.h"
#include "dialogs/dialogs_main_list.h"
#include "dialogs/dialogs_row.h"
#include "history/history.h"
#include "history/history_item.h"
#include "main/main_session.h"

#include <algorithm>

#include <QtCore/QRandomGenerator>
#include <QtCore/QVector>

namespace Ayu::AccountCleaner {
namespace {

constexpr auto kOfficialId = UserId(777000);

[[nodiscard]] QString PeerTitle(not_null<PeerData*> peer) {
	return peer->name();
}

[[nodiscard]] QString PeerKindLabel(not_null<PeerData*> peer) {
	if (peer->isSelf()) {
		return Zh("私聊");
	} else if (peer->isBot()) {
		return Zh("机器人");
	} else if (peer->isUser()) {
		return Zh("私聊");
	} else if (const auto channel = peer->asChannel()) {
		return channel->isMegagroup() ? Zh("群组") : Zh("频道");
	}
	return Zh("群组");
}

} // namespace

Engine::Engine(not_null<Main::Session*> session)
: _session(session)
, _api(&session->mtp())
, _config(LoadConfig())
, _runConfig(_config)
, _followedPeerIds(LoadFollowedPeerIds(qint64(session->userId().bare)))
, _timer([=] { fire(); }) {
}

Engine::~Engine() {
	_stop = true;
	_timer.cancel();
	persist();
}

Config &Engine::config() {
	return _config;
}

void Engine::applySharedConfig(const Config &config) {
	_config.followTargets = config.followTargets;
	_config.followLists = config.followLists;
	_config.groupFolderName = config.groupFolderName;
	_config.channelFolderName = config.channelFolderName;
	_config.botFolderName = config.botFolderName;
	_config.groupFolderEnabled = config.groupFolderEnabled;
	_config.groupArchiveEnabled = config.groupArchiveEnabled;
	_config.channelFolderEnabled = config.channelFolderEnabled;
	_config.channelArchiveEnabled = config.channelArchiveEnabled;
	_config.botFolderEnabled = config.botFolderEnabled;
	_config.botArchiveEnabled = config.botArchiveEnabled;
	_config.autoFolder = config.groupFolderEnabled
		|| config.channelFolderEnabled
		|| config.botFolderEnabled;
	_config.autoArchive = config.groupArchiveEnabled
		|| config.channelArchiveEnabled
		|| config.botArchiveEnabled;
	_config.botKeyword = config.botKeyword;
	_config.botTimeoutSec = config.botTimeoutSec;
	_config.botIntervalSec = config.botIntervalSec;
	_config.botScope = config.botScope;
	_config.localOnlyDelete = config.localOnlyDelete;
	_config.clearCacheAfter = config.clearCacheAfter;
	_config.keepRemarks = config.keepRemarks;
}

void Engine::persist() {
	SaveConfig(_config);
	SaveFollowedPeerIds(qint64(_session->userId().bare), _followedPeerIds);
}

void Engine::snapshotRun() {
	_runConfig = LoadConfig();
	applySharedConfig(_runConfig);
}

not_null<Main::Session*> Engine::session() const {
	return _session;
}

rpl::lifetime &Engine::lifetime() {
	return _lifetime;
}

bool Engine::running() const {
	return _step != Step::Idle;
}

const std::vector<ScanItem> &Engine::scanItems() const {
	return _scanItems;
}

int Engine::totalDialogs() const {
	return int(_scanItems.size());
}

int Engine::pendingCleanup() const {
	auto result = 0;
	for (const auto &item : _scanItems) {
		if (item.protect == ProtectReason::None && item.checked) {
			++result;
		}
	}
	return result;
}

int Engine::protectedCount() const {
	auto result = 0;
	for (const auto &item : _scanItems) {
		if (item.protect != ProtectReason::None) {
			++result;
		}
	}
	return result;
}

QString Engine::status() const {
	return _status;
}

rpl::producer<> Engine::changes() const {
	return _changes.events();
}

void Engine::setStatus(QString text) {
	_status = std::move(text);
	_changes.fire({});
}

void Engine::fire() {
	_changes.fire({});
}

void Engine::schedule(Fn<void()> next) {
	scheduleMs(throttleDelay(), std::move(next));
}

void Engine::scheduleMs(crl::time delay, Fn<void()> next) {
	_timer.cancel();
	_timer.setCallback([=, next = std::move(next)]() mutable {
		if (_stop) {
			_step = Step::Idle;
			setStatus(Zh("已停止"));
			return;
		}
		next();
	});
	_timer.callOnce(delay);
}

crl::time Engine::throttleDelay() const {
	const auto ms = 1500 + QRandomGenerator::global()->bounded(1501);
	return crl::time(ms);
}

void Engine::stop() {
	_stop = true;
	_timer.cancel();
	_step = Step::Idle;
	setStatus(Zh("已停止"));
}

void Engine::setItemChecked(PeerId peerId, bool checked) {
	for (auto &item : _scanItems) {
		if (item.peerId == peerId && item.protect == ProtectReason::None) {
			item.checked = checked;
			_changes.fire({});
			return;
		}
	}
}

ProtectReason Engine::protectReason(not_null<PeerData*> peer) const {
	if (peer->isSelf()) {
		return ProtectReason::Self;
	}
	if (peer->isNotificationsUser()
		|| (peer->isUser() && peerToUser(peer->id) == kOfficialId)) {
		return ProtectReason::Official;
	}
	if (const auto chat = peer->asChat(); chat && chat->amCreator()) {
		return ProtectReason::Creator;
	}
	if (const auto channel = peer->asChannel(); channel && channel->amCreator()) {
		return ProtectReason::Creator;
	}
	if (followListProtects(peer)) {
		return ProtectReason::FollowTarget;
	}
	for (const auto id : _followedPeerIds) {
		if (qint64(peer->id.value) == id) {
			return ProtectReason::FollowTarget;
		}
	}
	return ProtectReason::None;
}

bool Engine::followListProtects(not_null<PeerData*> peer) const {
	const auto username = NormalizeUsername(peer->username());
	if (username.isEmpty()) {
		return false;
	}
	for (const auto &target : ParseTargetList(_runConfig.followTargets)) {
		if (!target.username.isEmpty()
			&& NormalizeUsername(target.username) == username) {
			return true;
		}
	}
	return false;
}

void Engine::loadDialogsThen(Fn<void()> next) {
	_step = Step::LoadingDialogs;
	setStatus(Zh("正在加载全部对话…"));
	_session->api().requestDialogs(nullptr);
	const auto folder = _session->data().folder(Data::Folder::kId);
	_session->api().requestDialogs(folder);

	const auto poll = std::make_shared<Fn<void()>>();
	*poll = [=] {
		if (_stop) {
			_step = Step::Idle;
			setStatus(Zh("已停止"));
			return;
		}
		const auto mainLoaded = _session->data().chatsList()->loaded();
		const auto archive = _session->data().folderLoaded(Data::Folder::kId);
		const auto archiveLoaded = !archive || archive->chatsList()->loaded();
		if (!mainLoaded || (archive && !archiveLoaded)) {
			_session->api().requestMoreDialogsIfNeeded();
		}
		if (mainLoaded && archiveLoaded) {
			next();
			return;
		}
		scheduleMs(400, *poll);
	};
	scheduleMs(400, *poll);
}

void Engine::collectScanItems() {
	_scanItems.clear();
	auto seen = base::flat_set<PeerId>();
	const auto collect = [&](not_null<Dialogs::MainList*> list) {
		for (const auto &row : list->indexed()->all()) {
			const auto history = row->history();
			if (!history) {
				continue;
			}
			const auto peer = history->peer;
			if (!seen.emplace(peer->id).second) {
				continue;
			}
			const auto protect = protectReason(peer);
			auto item = ScanItem{
				.peerId = peer->id,
				.title = PeerTitle(peer),
				.subtitle = PeerKindLabel(peer),
				.protect = protect,
				.checked = (protect == ProtectReason::None),
			};
			if (!peer->username().isEmpty()) {
				item.subtitle += u"  @"_q + peer->username();
			}
			_scanItems.push_back(std::move(item));
		}
	};
	collect(_session->data().chatsList());
	if (const auto folder = _session->data().folderLoaded(Data::Folder::kId)) {
		collect(folder->chatsList());
	}
}

void Engine::scan(bool previewOnly) {
	if (running()) {
		return;
	}
	_stop = false;
	_previewOnly = previewOnly;
	snapshotRun();
	persist();
	loadDialogsThen([=] {
		collectScanItems();
		_step = Step::Idle;
		setStatus(Zh("扫描完成：%1 项，待清理 %2 项，受保护 %3 项")
			.arg(totalDialogs())
			.arg(pendingCleanup())
			.arg(protectedCount()));
		if (!_previewOnly) {
			startCleanup();
		}
	});
}

void Engine::startCleanupFresh() {
	if (running()) {
		return;
	}
	_scanItems.clear();
	scan(false);
}

void Engine::startCleanup() {
	if (running() && _step != Step::Idle) {
		return;
	}
	if (_scanItems.empty()) {
		scan(false);
		return;
	}
	_stop = false;
	_cleaned = 0;
	_cleanFailed = 0;
	_cleanupIndex = 0;
	_followed = 0;
	_followFailed = 0;
	_followedPeers.clear();
	_runConfig = LoadConfig();
	applySharedConfig(_runConfig);
	_followQueue = ParseTargetList(_runConfig.followTargets);
	_followIndex = 0;
	_step = Step::Cleanup;
	setStatus(Zh("开始清理无用群/频道/对话…"));
	runCleanupNext();
}

void Engine::runCleanupNext() {
	if (_stop) {
		_step = Step::Idle;
		setStatus(Zh("已停止"));
		return;
	}
	while (_cleanupIndex < int(_scanItems.size())) {
		const auto &item = _scanItems[_cleanupIndex];
		++_cleanupIndex;
		if (item.protect != ProtectReason::None || !item.checked) {
			continue;
		}
		const auto peer = _session->data().peerLoaded(item.peerId);
		if (!peer) {
			continue;
		}
		setStatus(Zh("正在清理：%1（%2/%3）")
			.arg(item.title)
			.arg(_cleanupIndex)
			.arg(int(_scanItems.size())));
		cleanupPeer(peer, [=](bool ok) {
			if (ok) {
				++_cleaned;
			} else {
				++_cleanFailed;
			}
			schedule([=] { runCleanupNext(); });
		});
		return;
	}
	_step = Step::Follow;
	persist();
	setStatus(Zh("清理完成，开始关注目标频道与机器人…"));
	schedule([=] { runFollowNext(); });
}

bool Engine::stillProtected(not_null<PeerData*> peer) const {
	return protectReason(peer) != ProtectReason::None;
}

bool Engine::benignLeaveError(const QString &type) const {
	return (type == u"USER_NOT_PARTICIPANT"_q)
		|| (type == u"CHANNEL_PRIVATE"_q);
}

bool Engine::followedPeer(not_null<PeerData*> peer) const {
	const auto id = qint64(peer->id.value);
	if (std::find(_followedPeerIds.begin(), _followedPeerIds.end(), id)
		!= _followedPeerIds.end()) {
		return true;
	}
	for (const auto &followed : _followedPeers) {
		if (followed->id == peer->id) {
			return true;
		}
	}
	return followListProtects(peer);
}

bool Engine::archiveEnabledFor(not_null<PeerData*> peer) const {
	if (const auto user = peer->asUser(); user && user->isBot()) {
		return _runConfig.botArchiveEnabled;
	} else if (peer->isChat()
		|| (peer->asChannel() && peer->asChannel()->isMegagroup())) {
		return _runConfig.groupArchiveEnabled;
	} else if (peer->asChannel() && !peer->asChannel()->isMegagroup()) {
		return _runConfig.channelArchiveEnabled;
	}
	return false;
}

void Engine::removeDialogNow(not_null<PeerData*> peer) {
	Core::App().closeChatFromWindows(peer);
	_session->data().deleteConversationLocally(peer);
	if (const auto history = _session->data().historyLoaded(peer)) {
		history->clear(peer->isChannel()
			? History::ClearType::Unload
			: History::ClearType::DeleteChat);
	}
}

void Engine::deleteHistoryFully(
		not_null<PeerData*> peer,
		int attempt,
		Fn<void(bool, QString)> done) {
	if (attempt > 40) {
		done(false, Zh("删除历史超过重试次数"));
		return;
	}
	if (const auto channel = peer->asChannel()) {
		_api.request(MTPchannels_DeleteHistory(
			MTP_flags(MTPchannels_DeleteHistory::Flag(0)),
			channel->inputChannel(),
			MTP_int(0)
		)).done([=](const MTPUpdates &result) {
			_session->api().applyUpdates(result);
			done(true, QString());
		}).fail([=](const MTP::Error &error) {
			done(benignLeaveError(error.type()), error.type());
		}).handleFloodErrors().send();
		return;
	}
	_api.request(MTPmessages_DeleteHistory(
		MTP_flags(MTPmessages_DeleteHistory::Flag(0)),
		peer->input(),
		MTP_int(0),
		MTPint(),
		MTPint()
	)).done([=](const MTPmessages_AffectedHistory &affected) {
		const auto offset = _session->api().applyAffectedHistory(peer, affected);
		if (offset > 0) {
			deleteHistoryFully(peer, attempt + 1, std::move(done));
			return;
		}
		done(true, QString());
	}).fail([=](const MTP::Error &error) {
		done(false, error.type());
	}).handleFloodErrors().send();
}

void Engine::cleanupPeer(not_null<PeerData*> peer, Fn<void(bool)> done) {
	if (stillProtected(peer)) {
		done(true);
		return;
	}
	if (const auto channel = peer->asChannel(); channel && channel->amCreator()) {
		done(true);
		return;
	}
	if (const auto chat = peer->asChat(); chat && chat->amCreator()) {
		done(true);
		return;
	}
	removeDialogNow(peer);
	const auto finish = [=](bool ok, const QString &error) {
		removeDialogNow(peer);
		if (!ok && !error.isEmpty()) {
			setStatus(Zh("清理失败：%1（%2）").arg(peer->name(), error));
		}
		done(ok);
	};
	const auto deleteThenFinish = [=] {
		deleteHistoryFully(peer, 0, finish);
	};
	if (_runConfig.localOnlyDelete) {
		deleteThenFinish();
		return;
	}
	if (const auto channel = peer->asChannel()) {
		_api.request(MTPchannels_LeaveChannel(
			channel->inputChannel()
		)).done([=](const MTPUpdates &result) {
			_session->api().applyUpdates(result);
			deleteThenFinish();
		}).fail([=](const MTP::Error &error) {
			if (benignLeaveError(error.type())) {
				deleteThenFinish();
				return;
			}
			finish(false, error.type());
		}).handleFloodErrors().send();
		return;
	}
	if (const auto chat = peer->asChat()) {
		_api.request(MTPmessages_DeleteChatUser(
			MTP_flags(0),
			chat->inputChat(),
			_session->user()->inputUser()
		)).done([=](const MTPUpdates &result) {
			_session->api().applyUpdates(result);
			deleteThenFinish();
		}).fail([=](const MTP::Error &error) {
			if (benignLeaveError(error.type())) {
				deleteThenFinish();
				return;
			}
			finish(false, error.type());
		}).handleFloodErrors().send();
		return;
	}
	if (const auto user = peer->asUser(); user && user->isBot()) {
		_api.request(MTPcontacts_Block(
			MTP_flags(0),
			peer->input()
		)).done([=] {
			user->setIsBlocked(true);
			deleteThenFinish();
		}).fail([=](const MTP::Error &) {
			deleteThenFinish();
		}).handleFloodErrors().send();
		return;
	}
	deleteThenFinish();
}

void Engine::runFollowNext() {
	if (_stop) {
		_step = Step::Idle;
		setStatus(Zh("已停止"));
		return;
	}
	if (_followIndex >= int(_followQueue.size())) {
		persist();
		startFolderOrArchive();
		return;
	}
	const auto target = _followQueue[_followIndex++];
	setStatus(Zh("正在关注：%1").arg(target.raw));
	followTarget(target, [=](PeerData *peer) {
		if (peer) {
			++_followed;
			_followedPeers.push_back(not_null<PeerData*>(peer));
			const auto id = qint64(peer->id.value);
			if (std::find(
					_followedPeerIds.begin(),
					_followedPeerIds.end(),
					id) == _followedPeerIds.end()) {
				_followedPeerIds.push_back(id);
			}
		} else {
			++_followFailed;
		}
		schedule([=] { runFollowNext(); });
	});
}

void Engine::followTarget(const ParsedTarget &target, Fn<void(PeerData*)> done) {
	if (target.kind == TargetKind::Invite) {
		importInvite(target.inviteHash, std::move(done));
		return;
	}
	if (target.username.isEmpty()) {
		done(nullptr);
		return;
	}
	resolveUsername(target.username, [=](PeerData *peer) {
		if (!peer) {
			done(nullptr);
			return;
		}
		joinResolved(peer, target.startParam, done);
	});
}

void Engine::resolveUsername(
		const QString &username,
		Fn<void(PeerData*)> done) {
	if (const auto peer = _session->data().peerByUsername(username)) {
		done(peer);
		return;
	}
	_api.request(MTPcontacts_ResolveUsername(
		MTP_flags(0),
		MTP_string(username),
		MTP_string()
	)).done([=](const MTPcontacts_ResolvedPeer &result) {
		result.match([&](const MTPDcontacts_resolvedPeer &data) {
			_session->data().processUsers(data.vusers());
			_session->data().processChats(data.vchats());
			if (const auto peerId = peerFromMTP(data.vpeer())) {
				done(_session->data().peer(peerId));
				return;
			}
			done(nullptr);
		});
	}).fail([=](const MTP::Error &) {
		done(nullptr);
	}).handleFloodErrors().send();
}

void Engine::joinResolved(
		not_null<PeerData*> peer,
		const QString &startParam,
		Fn<void(PeerData*)> done) {
	if (peer->isBot() || !startParam.isEmpty()) {
		startBot(peer, startParam, std::move(done));
		return;
	}
	if (const auto channel = peer->asChannel()) {
		if (channel->amIn()) {
			done(peer);
			return;
		}
		_api.request(MTPchannels_JoinChannel(
			channel->inputChannel()
		)).done([=](const MTPmessages_ChatInviteJoinResult &result) {
			result.match([&](const MTPDmessages_chatInviteJoinResultOk &data) {
				_session->api().applyUpdates(data.vupdates());
			}, [&](const auto &) {
			});
			done(peer);
		}).fail([=](const MTP::Error &error) {
			if (error.type() == u"USER_ALREADY_PARTICIPANT"_q) {
				done(peer);
			} else {
				done(nullptr);
			}
		}).handleFloodErrors().send();
		return;
	}
	done(peer);
}

void Engine::startBot(
		not_null<PeerData*> peer,
		const QString &startParam,
		Fn<void(PeerData*)> done) {
	const auto user = peer->asUser();
	if (!user || !user->isBot()) {
		done(peer);
		return;
	}
	if (startParam.isEmpty()) {
		using Flag = MTPmessages_SendMessage::Flag;
		_api.request(MTPmessages_SendMessage(
			MTP_flags(Flag(0)),
			peer->input(),
			MTPInputReplyTo(),
			MTP_string(u"/start"_q),
			MTP_long(base::RandomValue<uint64>()),
			MTPReplyMarkup(),
			MTPVector<MTPMessageEntity>(),
			MTPint(),
			MTPint(),
			MTP_inputPeerEmpty(),
			MTPInputQuickReplyShortcut(),
			MTP_long(0),
			MTP_long(0),
			Api::SuggestToMTP({}),
			MTPInputRichMessage()
		)).done([=](const MTPUpdates &result) {
			_session->api().applyUpdates(result);
			done(peer);
		}).fail([=](const MTP::Error &) {
			done(peer);
		}).handleFloodErrors().send();
		return;
	}
	_api.request(MTPmessages_StartBot(
		user->inputUser(),
		MTP_inputPeerEmpty(),
		MTP_long(base::RandomValue<uint64>()),
		MTP_string(startParam)
	)).done([=](const MTPUpdates &result) {
		_session->api().applyUpdates(result);
		done(peer);
	}).fail([=](const MTP::Error &) {
		done(nullptr);
	}).handleFloodErrors().send();
}

void Engine::importInvite(const QString &hash, Fn<void(PeerData*)> done) {
	_api.request(MTPmessages_ImportChatInvite(
		MTP_string(hash)
	)).done([=](const MTPmessages_ChatInviteJoinResult &result) {
		result.match([&](const MTPDmessages_chatInviteJoinResultOk &data) {
			_session->api().applyUpdates(data.vupdates());
			done(peerFromUpdates(data.vupdates()));
		}, [&](const auto &) {
			done(nullptr);
		});
	}).fail([=](const MTP::Error &error) {
		if (error.type() == u"USER_ALREADY_PARTICIPANT"_q) {
			checkInvite(hash, done);
		} else {
			done(nullptr);
		}
	}).handleFloodErrors().send();
}

void Engine::checkInvite(const QString &hash, Fn<void(PeerData*)> done) {
	_api.request(MTPmessages_CheckChatInvite(
		MTP_string(hash)
	)).done([=](const MTPChatInvite &result) {
		result.match([&](const MTPDchatInviteAlready &data) {
			done(_session->data().processChat(data.vchat()));
		}, [&](const MTPDchatInvitePeek &data) {
			done(_session->data().processChat(data.vchat()));
		}, [&](const auto &) {
			done(nullptr);
		});
	}).fail([=](const MTP::Error &) {
		done(nullptr);
	}).handleFloodErrors().send();
}

PeerData *Engine::peerFromUpdates(const MTPUpdates &updates) const {
	auto peerId = PeerId(0);
	const auto take = [&](const MTPVector<MTPChat> &chats) {
		if (chats.v.isEmpty()) {
			return;
		}
		peerId = chats.v[0].match([](const MTPDchat &data) {
			return peerFromChat(data.vid().v);
		}, [](const MTPDchannel &data) {
			return peerFromChannel(data.vid().v);
		}, [](const auto &) {
			return PeerId(0);
		});
	};
	updates.match([&](const MTPDupdates &data) {
		take(data.vchats());
	}, [&](const MTPDupdatesCombined &data) {
		take(data.vchats());
	}, [&](const auto &) {
	});
	return peerId ? _session->data().peerLoaded(peerId) : nullptr;
}

FilterId Engine::chooseFilterId() const {
	const auto &list = _session->data().chatsFilters().list();
	auto id = FilterId(1);
	const auto used = [&](FilterId value) {
		return _reservedFilterIds.contains(value)
			|| ranges::contains(list, value, &Data::ChatFilter::id);
	};
	do {
		++id;
	} while (used(id));
	return id;
}

void Engine::startFolderOrArchive() {
	if (_runConfig.groupFolderEnabled
		|| _runConfig.channelFolderEnabled
		|| _runConfig.botFolderEnabled) {
		_step = Step::Folder;
		setStatus(Zh("正在按聊天类型保存文件夹…"));
		schedule([=] { saveFolders(); });
		return;
	}
	if (_runConfig.groupArchiveEnabled
		|| _runConfig.channelArchiveEnabled
		|| _runConfig.botArchiveEnabled) {
		_step = Step::Archive;
		setStatus(Zh("正在按类型归档…"));
		schedule([=] { archiveFollowed(); });
		return;
	}
	finishCleanup();
}

void Engine::saveFolders() {
	if (!_session->data().chatsFilters().loaded()) {
		_session->data().chatsFilters().load();
		scheduleMs(600, [=] { saveFolders(); });
		return;
	}
	_folderJobs.clear();
	_reservedFilterIds.clear();
	_folderIndex = 0;
	if (_runConfig.groupFolderEnabled && !_runConfig.groupFolderName.isEmpty()) {
		_folderJobs.push_back(FolderJob{
			_runConfig.groupFolderName,
			Data::ChatFilter::Flag::Groups,
		});
	}
	if (_runConfig.channelFolderEnabled
		&& !_runConfig.channelFolderName.isEmpty()) {
		_folderJobs.push_back(FolderJob{
			_runConfig.channelFolderName,
			Data::ChatFilter::Flag::Channels,
		});
	}
	if (_runConfig.botFolderEnabled && !_runConfig.botFolderName.isEmpty()) {
		_folderJobs.push_back(FolderJob{
			_runConfig.botFolderName,
			Data::ChatFilter::Flag::Bots,
		});
	}
	saveFolderNext();
}

void Engine::saveFolderNext() {
	if (_stop) {
		_step = Step::Idle;
		setStatus(Zh("已停止"));
		return;
	}
	if (_folderIndex >= int(_folderJobs.size())) {
		if (_runConfig.groupArchiveEnabled
			|| _runConfig.channelArchiveEnabled
			|| _runConfig.botArchiveEnabled) {
			_step = Step::Archive;
			setStatus(Zh("正在按类型归档…"));
			schedule([=] { archiveFollowed(); });
			return;
		}
		finishCleanup();
		return;
	}
	const auto &job = _folderJobs[_folderIndex];
	auto existingId = FilterId(0);
	auto iconEmoji = QString();
	auto colorIndex = std::optional<uint8>();
	auto pinned = std::vector<not_null<History*>>();
	auto never = base::flat_set<not_null<History*>>();
	const auto typeMask = Data::ChatFilter::Flag::Contacts
		| Data::ChatFilter::Flag::NonContacts
		| Data::ChatFilter::Flag::Groups
		| Data::ChatFilter::Flag::Channels
		| Data::ChatFilter::Flag::Bots;
	const auto take = [&](const Data::ChatFilter &filter) {
		existingId = filter.id();
		iconEmoji = filter.iconEmoji();
		colorIndex = filter.colorIndex();
		pinned = filter.pinned();
		never = filter.never();
	};
	for (const auto &filter : _session->data().chatsFilters().list()) {
		if (filter.id() && filter.titleText().text == job.name) {
			take(filter);
			break;
		}
	}
	if (!existingId) {
		for (const auto &filter : _session->data().chatsFilters().list()) {
			if (filter.id() && ((filter.flags() & typeMask) == job.flags)) {
				take(filter);
				break;
			}
		}
	}
	auto flags = job.flags;
	flags &= ~Data::ChatFilter::Flag::NoArchived;
	const auto id = existingId ? existingId : chooseFilterId();
	_reservedFilterIds.emplace(id);
	auto title = Data::ChatFilterTitle{ TextWithEntities{ job.name } };
	auto filter = Data::ChatFilter(
		id,
		std::move(title),
		iconEmoji,
		colorIndex,
		flags,
		base::flat_set<not_null<History*>>(),
		std::move(pinned),
		std::move(never));
	const auto tl = filter.tl();
	_session->data().chatsFilters().set(filter);
	setStatus(Zh("正在保存文件夹「%1」…").arg(job.name));
	_api.request(MTPmessages_UpdateDialogFilter(
		MTP_flags(MTPmessages_UpdateDialogFilter::Flag::f_filter),
		MTP_int(id),
		tl
	)).done([=] {
		++_folderIndex;
		schedule([=] { saveFolderNext(); });
	}).fail([=](const MTP::Error &) {
		++_folderIndex;
		schedule([=] { saveFolderNext(); });
	}).handleFloodErrors().send();
}

void Engine::archiveFollowed() {
	if (_stop) {
		_step = Step::Idle;
		setStatus(Zh("已停止"));
		return;
	}
	auto peers = QVector<MTPInputFolderPeer>();
	auto chosen = std::vector<not_null<PeerData*>>();
	auto seen = base::flat_set<PeerId>();
	const auto consider = [&](not_null<PeerData*> peer) {
		if (!seen.emplace(peer->id).second || !archiveEnabledFor(peer)) {
			return;
		}
		if (peer->isSelf()
			|| peer->isNotificationsUser()
			|| (peer->isUser() && peerToUser(peer->id) == kOfficialId)) {
			return;
		}
		const auto creator = (peer->asChat() && peer->asChat()->amCreator())
			|| (peer->asChannel() && peer->asChannel()->amCreator());
		if (creator && !followedPeer(peer)) {
			return;
		}
		chosen.push_back(peer);
		peers.push_back(MTP_inputFolderPeer(
			peer->input(),
			MTP_int(Data::Folder::kId)));
	};
	for (const auto &peer : _followedPeers) {
		consider(peer);
	}
	const auto collect = [&](not_null<Dialogs::MainList*> list) {
		for (const auto &row : list->indexed()->all()) {
			if (const auto history = row->history()) {
				consider(history->peer);
			}
		}
	};
	collect(_session->data().chatsList());
	if (const auto folder = _session->data().folderLoaded(Data::Folder::kId)) {
		collect(folder->chatsList());
	}
	if (peers.isEmpty()) {
		finishCleanup();
		return;
	}
	_api.request(MTPfolders_EditPeerFolders(
		MTP_vector<MTPInputFolderPeer>(peers)
	)).done([=](const MTPUpdates &result) {
		_session->api().applyUpdates(result);
		for (const auto &peer : chosen) {
			_session->data().history(peer)->setFolder(
				_session->data().folder(Data::Folder::kId));
		}
		finishCleanup();
	}).fail([=](const MTP::Error &) {
		finishCleanup();
	}).handleFloodErrors().send();
}

void Engine::finishCleanup() {
	_step = Step::Idle;
	if (_runConfig.clearCacheAfter) {
		_session->data().cache().clear();
		_session->data().cacheBigFile().clear();
	}
	setStatus(Zh("整理完成：清理 %1 项，清理失败 %2 项，关注成功 %3 项，关注失败 %4 项")
		.arg(_cleaned)
		.arg(_cleanFailed)
		.arg(_followed)
		.arg(_followFailed));
}

} // namespace Ayu::AccountCleaner
