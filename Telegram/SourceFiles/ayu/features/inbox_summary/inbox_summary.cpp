/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "ayu/features/inbox_summary/inbox_summary.h"

#include "ayu/features/channel_log/channel_log.h"
#include "ayu/features/inbox_summary/inbox_summary_rules.h"
#include "base/flat_set.h"
#include "base/weak_ptr.h"
#include "core/application.h"
#include "data/data_changes.h"
#include "data/data_channel.h"
#include "data/data_folder.h"
#include "data/data_forum.h"
#include "data/data_forum_topic.h"
#include "data/data_histories.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "dialogs/dialogs_main_list.h"
#include "history/history.h"
#include "history/history_item.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "ui/text/text_entity.h"
#include "ui/text/text_utilities.h"

#include <QtCore/QDataStream>
#include <QtCore/QFile>

#include <algorithm>

namespace Ayu::InboxSummary {
namespace {

constexpr auto kMaxEntries = 300;

[[nodiscard]] std::vector<MentionPiece> PiecesFor(
		not_null<HistoryItem*> item) {
	auto result = std::vector<MentionPiece>();
	const auto &text = item->originalText();
	for (const auto &entity : text.entities) {
		if (entity.type() == EntityType::MentionName) {
			const auto fields = TextUtilities::MentionNameDataToFields(
				entity.data());
			if (fields.userId) {
				result.push_back({
					.kind = MentionKind::UserId,
					.userId = fields.userId,
				});
			}
		} else if (entity.type() == EntityType::Mention
			&& entity.validForText(text.text.size())) {
			result.push_back({
				.kind = MentionKind::Username,
				.username = text.text.mid(
					entity.offset(),
					entity.length()).toStdString(),
			});
		}
	}
	return result;
}

[[nodiscard]] Candidate CandidateFor(not_null<HistoryItem*> item) {
	const auto history = item->history();
	const auto peer = history->peer;
	const auto channel = peer->asChannel();
	auto candidate = Candidate();
	candidate.outgoing = item->out();
	candidate.service = item->isService();
	candidate.saved = peer->isSelf();
	candidate.oneToOne = peer->asUser() && !candidate.saved;
	candidate.channel = channel && channel->isBroadcast();
	candidate.monoforum = channel && channel->isMonoforum();
	candidate.forum = peer->isForum()
		&& !candidate.monoforum
		&& !candidate.channel
		&& !candidate.saved;
	candidate.group = !candidate.oneToOne
		&& !candidate.channel
		&& !candidate.monoforum
		&& (peer->asChat()
			|| (channel
				&& (channel->isMegagroup() || channel->isGigagroup())));
	// WHY: Telegram's mentioned flag is also set for replies, but this
	// list should show a group message only when it @mentions the account.
	if (candidate.group && !candidate.outgoing && !candidate.service) {
		auto names = std::vector<std::string>();
		const auto self = history->session().user();
		names.reserve(self->usernames().size());
		for (const auto &name : self->usernames()) {
			names.push_back(name.toStdString());
		}
		candidate.mentionsAccount = MentionsAccount(
			PiecesFor(item),
			names,
			history->session().userId().bare);
	}
	return candidate;
}

void SyncHead(Entry &entry) {
	std::sort(
		entry.messages.begin(),
		entry.messages.end(),
		[](const TrackedMessage &a, const TrackedMessage &b) {
			if (a.date != b.date) {
				return a.date > b.date;
			}
			return a.id > b.id;
		});
	entry.msgId = entry.messages.front().id;
	entry.date = entry.messages.front().date;
	entry.unread = int(entry.messages.size());
}

[[nodiscard]] bool MessagesReadOnServer(
		not_null<History*> history,
		const Entry &entry) {
	auto unresolved = false;
	for (const auto &message : entry.messages) {
		if (const auto item = history->session().data().message(
				FullMsgId(history->peer->id, message.id))) {
			if (item->unread(item->notificationThread())) {
				return false;
			}
		} else if (!entry.topic && history->inboxReadTillKnown()) {
			if (message.id > history->inboxReadTillId()) {
				return false;
			}
		} else {
			unresolved = true;
		}
	}
	if (!unresolved && !entry.messages.empty()) {
		return true;
	}
	return history->unreadCountKnown() && (history->unreadCount() <= 0);
}

[[nodiscard]] QString PreviewText(not_null<HistoryItem*> item) {
	return item->notificationText().text.simplified();
}

[[nodiscard]] QString FilePath() {
	return cWorkingDir() + u"tdata/ayu_inbox_unread"_q;
}

} // namespace

Store &Store::instance() {
	static auto *const store = new Store();
	return *store;
}

Store::Store() {
	load();
	syncAccounts();
	Core::App().domain().accountsChanges(
	) | rpl::on_next([=] {
		syncAccounts();
	}, _lifetime);
	Ayu::ChannelLog::Start();
}

const std::vector<Entry> &Store::entries() const {
	return _entries;
}

rpl::producer<> Store::changes() const {
	return _changes.events();
}

void Store::syncAccounts() {
	auto alive = base::flat_set<Main::Account*>();
	for (const auto &[index, account] : Core::App().domain().accounts()) {
		alive.emplace(account.get());
		if (!_watchedAccounts.emplace(account.get()).second) {
			continue;
		}
		account->sessionValue(
		) | rpl::on_next([=](Main::Session *session) {
			if (session) {
				watchSession(session);
			}
		}, _lifetime);
	}
	for (auto i = _watchedAccounts.begin(); i != _watchedAccounts.end();) {
		if (alive.find(*i) == alive.end()) {
			i = _watchedAccounts.erase(i);
		} else {
			++i;
		}
	}
}

void Store::watchSession(not_null<Main::Session*> session) {
	const auto sessionId = session->uniqueId();
	if (!_watchedSessions.emplace(sessionId).second) {
		return;
	}
	session->data().newItemAdded(
	) | rpl::on_next([=](not_null<HistoryItem*> item) {
		ingest(item);
	}, session->lifetime());
	session->data().itemRemoved(
	) | rpl::on_next([=](not_null<const HistoryItem*> item) {
		remove(sessionId, item->fullId());
	}, session->lifetime());
	session->data().itemDataChanges(
	) | rpl::on_next([=](not_null<HistoryItem*> item) {
		refresh(item);
	}, session->lifetime());
	session->data().chatsListLoadedEvents(
	) | rpl::on_next([=](Data::Folder*) {
		backfillTopicGroups(session);
		noteSessionReads(session);
	}, session->lifetime());
	session->changes().historyUpdates(
		Data::HistoryUpdate::Flag::UnreadView
	) | rpl::on_next([=](const Data::HistoryUpdate &update) {
		noteReadElsewhere(update.history);
	}, session->lifetime());
	session->changes().topicUpdates(
		Data::TopicUpdate::Flag::UnreadView
	) | rpl::on_next([=](const Data::TopicUpdate &update) {
		noteReadElsewhere(update.topic->history());
	}, session->lifetime());
	if (session->data().chatsListLoaded()) {
		backfillTopicGroups(session);
		noteSessionReads(session);
	}
	session->lifetime().add([=] {
		_watchedSessions.remove(sessionId);
	});
}

void Store::ingest(not_null<HistoryItem*> item) {
	if (!item->isRegular()) {
		return;
	}
	const auto kind = Classify(CandidateFor(item));
	if (kind == Kind::Skip) {
		return;
	}
	const auto history = item->history();
	if (!item->unread(item->notificationThread())) {
		return;
	}
	const auto sessionId = history->session().uniqueId();
	const auto peerId = history->peer->id;
	auto row = std::find_if(
		_entries.begin(),
		_entries.end(),
		[&](const Entry &entry) {
			return entry.sessionId == sessionId && entry.peerId == peerId;
		});
	if (row == _entries.end()) {
		_entries.push_back({
			.sessionId = sessionId,
			.peerId = peerId,
			.mention = (kind == Kind::Mention),
			.topic = (kind == Kind::Topic),
		});
		row = _entries.end() - 1;
	}
	const auto message = std::find_if(
		row->messages.begin(),
		row->messages.end(),
		[&](const TrackedMessage &tracked) {
			return tracked.id == item->id;
		});
	if (message == row->messages.end()) {
		row->messages.push_back({
			item->id,
			item->date(),
			PreviewText(item),
		});
	} else {
		message->date = item->date();
		message->preview = PreviewText(item);
	}
	row->readElsewhere = false;
	SyncHead(*row);
	sortEntries();
	trimMessages();
	scheduleNotify();
}

void Store::remove(uint64 sessionId, FullMsgId id) {
	const auto row = std::find_if(
		_entries.begin(),
		_entries.end(),
		[&](const Entry &entry) {
			return entry.sessionId == sessionId && entry.peerId == id.peer;
		});
	if (row == _entries.end()) {
		return;
	}
	const auto message = std::find_if(
		row->messages.begin(),
		row->messages.end(),
		[&](const TrackedMessage &tracked) {
			return tracked.id == id.msg;
		});
	if (message == row->messages.end()) {
		return;
	}
	row->messages.erase(message);
	if (row->messages.empty()) {
		_entries.erase(row);
	} else {
		SyncHead(*row);
		sortEntries();
	}
	scheduleNotify();
}

void Store::refresh(not_null<HistoryItem*> item) {
	const auto sessionId = item->history()->session().uniqueId();
	const auto id = item->fullId();
	const auto row = std::find_if(
		_entries.begin(),
		_entries.end(),
		[&](const Entry &entry) {
			return entry.sessionId == sessionId && entry.peerId == id.peer;
		});
	if (row == _entries.end()) {
		return;
	}
	const auto message = std::find_if(
		row->messages.begin(),
		row->messages.end(),
		[&](const TrackedMessage &tracked) {
			return tracked.id == id.msg;
		});
	if (message == row->messages.end()) {
		return;
	}
	message->date = item->date();
	message->preview = PreviewText(item);
	SyncHead(*row);
	sortEntries();
	scheduleNotify();
}

void Store::noteReadElsewhere(not_null<History*> history) {
	// WHY: a read on another client clears the server unread count, but
	// this list keeps the row. The count badge turns green instead.
	const auto sessionId = history->session().uniqueId();
	const auto peerId = history->peer->id;
	const auto row = std::find_if(
		_entries.begin(),
		_entries.end(),
		[&](const Entry &entry) {
			return entry.sessionId == sessionId && entry.peerId == peerId;
		});
	if (row == _entries.end()) {
		return;
	}
	const auto read = MessagesReadOnServer(history, *row);
	if (row->readElsewhere == read) {
		return;
	}
	row->readElsewhere = read;
	scheduleNotify();
}

void Store::noteSessionReads(not_null<Main::Session*> session) {
	const auto sessionId = session->uniqueId();
	for (const auto &entry : _entries) {
		if (entry.sessionId != sessionId) {
			continue;
		}
		if (const auto history = session->data().historyLoaded(entry.peerId)) {
			noteReadElsewhere(history);
		}
	}
}

void Store::markReadHere(not_null<History*> history) {
	// WHY: another client reading must not clear this list. Only a read
	// that this AyuGram window itself performs removes the row.
	const auto sessionId = history->session().uniqueId();
	const auto peerValue = history->peer->id.value;
	_readHere.emplace(sessionId, peerValue);
	const auto row = std::find_if(
		_entries.begin(),
		_entries.end(),
		[&](const Entry &entry) {
			return entry.sessionId == sessionId
				&& entry.peerId.value == peerValue;
		});
	if (row == _entries.end()) {
		return;
	}
	_entries.erase(row);
	scheduleNotify();
}

void Store::considerTopicHistory(not_null<History*> history) {
	const auto peer = history->peer;
	if (!peer->isForum() || peer->isMonoforum() || peer->isBroadcast()) {
		return;
	}
	const auto sessionId = history->session().uniqueId();
	const auto key = std::pair<uint64, uint64>(sessionId, peer->id.value);
	if (_readHere.find(key) != _readHere.end()) {
		return;
	}
	const auto unread = history->unreadCount();
	if (history->unreadCountKnown() && unread <= 0) {
		return;
	}
	if (const auto forum = peer->forum()) {
		for (const auto &topic : forum->recentTopics()) {
			if (const auto item = topic->lastMessage()) {
				ingest(item);
			}
		}
	}
	if (const auto item = history->lastMessage()) {
		ingest(item);
	}
	const auto tracked = std::find_if(
		_entries.begin(),
		_entries.end(),
		[&](const Entry &entry) {
			return entry.sessionId == sessionId
				&& entry.peerId == peer->id;
		});
	if (tracked != _entries.end() || unread <= 0) {
		return;
	}
	if (!_backfillRequested.emplace(key).second) {
		return;
	}
	history->session().data().histories().requestDialogEntry(history, [=] {
		considerTopicHistory(history);
	});
}

void Store::backfillTopicGroups(not_null<Main::Session*> session) {
	const auto collect = [&](not_null<Dialogs::MainList*> list) {
		for (const auto &row : list->indexed()->all()) {
			if (const auto history = row->history()) {
				considerTopicHistory(history);
			} else if (const auto topic = row->topic()) {
				considerTopicHistory(topic->history());
			}
		}
	};
	collect(session->data().chatsList());
	if (const auto folder = session->data().folderLoaded(Data::Folder::kId)) {
		collect(folder->chatsList());
	}
}

void Store::load() {
	QFile file(FilePath());
	if (!file.open(QIODevice::ReadOnly)) {
		return;
	}
	QDataStream stream(&file);
	stream.setVersion(QDataStream::Qt_5_15);
	auto version = qint32(0);
	auto count = qint32(0);
	stream >> version >> count;
	if ((version != 1 && version != 2) || count < 0 || count > kMaxEntries) {
		return;
	}
	_loading = true;
	_entries.clear();
	_entries.reserve(count);
	for (auto i = 0; i != count; ++i) {
		auto sessionId = quint64(0);
		auto peerValue = quint64(0);
		auto topic = false;
		auto mention = false;
		auto messages = qint32(0);
		stream >> sessionId >> peerValue >> topic >> mention >> messages;
		if (stream.status() != QDataStream::Ok
			|| messages < 0
			|| messages > kMaxEntries) {
			_entries.clear();
			break;
		}
		auto entry = Entry();
		entry.sessionId = sessionId;
			entry.peerId = PeerId(uint64(peerValue));
		entry.topic = topic;
		entry.mention = mention;
		entry.messages.reserve(messages);
		for (auto j = 0; j != messages; ++j) {
			auto id = qint64(0);
			auto date = qint32(0);
			auto preview = QString();
			stream >> id >> date >> preview;
			entry.messages.push_back({
				MsgId(id),
				TimeId(date),
				preview,
			});
		}
		if (version == 2) {
			auto readElsewhere = false;
			stream >> readElsewhere;
			entry.readElsewhere = readElsewhere;
		}
		if (stream.status() != QDataStream::Ok) {
			_entries.clear();
			break;
		}
		if (entry.messages.empty()) {
			continue;
		}
		SyncHead(entry);
		_entries.push_back(std::move(entry));
	}
	sortEntries();
	trimMessages();
	_loading = false;
}

void Store::save() const {
	if (_loading) {
		return;
	}
	QFile file(FilePath());
	if (!file.open(QIODevice::WriteOnly)) {
		return;
	}
	QDataStream stream(&file);
	stream.setVersion(QDataStream::Qt_5_15);
	stream << qint32(2) << qint32(_entries.size());
	for (const auto &entry : _entries) {
		stream
			<< quint64(entry.sessionId)
			<< quint64(entry.peerId.value)
			<< entry.topic
			<< entry.mention
			<< qint32(entry.messages.size());
		for (const auto &message : entry.messages) {
			stream
				<< qint64(message.id.bare)
				<< qint32(message.date)
				<< message.preview;
		}
		stream << entry.readElsewhere;
	}
}

void Store::sortEntries() {
	std::sort(
		_entries.begin(),
		_entries.end(),
		[](const Entry &a, const Entry &b) {
			if (a.date != b.date) {
				return a.date > b.date;
			}
			return a.msgId > b.msgId;
		});
}

void Store::trimMessages() {
	auto count = 0;
	for (const auto &entry : _entries) {
		count += int(entry.messages.size());
	}
	while (count > kMaxEntries && !_entries.empty()) {
		auto &oldest = _entries.back();
		if (oldest.messages.empty()) {
			_entries.pop_back();
			continue;
		}
		oldest.messages.pop_back();
		--count;
		if (oldest.messages.empty()) {
			_entries.pop_back();
		} else {
			SyncHead(oldest);
		}
	}
}

void Store::scheduleNotify() {
	save();
	if (_notifyScheduled) {
		return;
	}
	_notifyScheduled = true;
	const auto weak = base::make_weak(this);
	crl::on_main([=] {
		if (!weak) {
			return;
		}
		_notifyScheduled = false;
		_changes.fire({});
	});
}

} // namespace Ayu::InboxSummary
