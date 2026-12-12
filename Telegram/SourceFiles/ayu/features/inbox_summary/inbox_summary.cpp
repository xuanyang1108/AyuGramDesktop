/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "ayu/features/inbox_summary/inbox_summary.h"

#include "ayu/features/inbox_summary/inbox_summary_rules.h"
#include "base/flat_set.h"
#include "base/weak_ptr.h"
#include "core/application.h"
#include "data/data_changes.h"
#include "data/data_channel.h"
#include "data/data_forum_topic.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "history/history.h"
#include "history/history_item.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "ui/text/text_entity.h"
#include "ui/text/text_utilities.h"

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

[[nodiscard]] bool StillUnread(
		not_null<History*> history,
		MsgId id) {
	const auto item = history->session().data().message(
		FullMsgId(history->peer->id, id));
	return item && item->unread(item->notificationThread());
}

} // namespace

Store &Store::instance() {
	static auto *const store = new Store();
	return *store;
}

Store::Store() {
	syncAccounts();
	Core::App().domain().accountsChanges(
	) | rpl::on_next([=] {
		syncAccounts();
	}, _lifetime);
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
	// WHY: reading a chat updates the history, not each message.
	session->changes().historyUpdates(
		Data::HistoryUpdate::Flag::UnreadView
	) | rpl::on_next([=](const Data::HistoryUpdate &update) {
		recheckUnread(sessionId, update.history);
	}, session->lifetime());
	session->changes().topicUpdates(
		Data::TopicUpdate::Flag::UnreadView
	) | rpl::on_next([=](const Data::TopicUpdate &update) {
		recheckUnread(sessionId, update.topic->history());
	}, session->lifetime());
	session->lifetime().add([=] {
		_watchedSessions.remove(sessionId);
		dropSession(sessionId);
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
		row->messages.push_back({ item->id, item->date() });
	} else {
		message->date = item->date();
	}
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

void Store::dropSession(uint64 sessionId) {
	const auto before = _entries.size();
	_entries.erase(
		std::remove_if(
			_entries.begin(),
			_entries.end(),
			[&](const Entry &entry) {
				return entry.sessionId == sessionId;
			}),
		_entries.end());
	if (_entries.size() != before) {
		scheduleNotify();
	}
}

void Store::refresh(not_null<HistoryItem*> item) {
	recheckUnread(
		item->history()->session().uniqueId(),
		item->history(),
		item->id);
}

void Store::recheckUnread(
		uint64 sessionId,
		not_null<History*> history,
		MsgId edited) {
	const auto row = std::find_if(
		_entries.begin(),
		_entries.end(),
		[&](const Entry &entry) {
			return entry.sessionId == sessionId
				&& entry.peerId == history->peer->id;
		});
	if (row == _entries.end()) {
		return;
	}
	const auto before = row->messages.size();
	const auto editedTracked = edited
		&& std::any_of(
			row->messages.begin(),
			row->messages.end(),
			[&](const TrackedMessage &message) {
				return message.id == edited;
			});
	row->messages.erase(
		std::remove_if(
			row->messages.begin(),
			row->messages.end(),
			[&](const TrackedMessage &message) {
				return !StillUnread(history, message.id);
			}),
		row->messages.end());
	if (row->messages.empty()) {
		_entries.erase(row);
		scheduleNotify();
		return;
	}
	if (row->messages.size() != before) {
		SyncHead(*row);
		sortEntries();
		scheduleNotify();
		return;
	}
	if (editedTracked) {
		scheduleNotify();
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
