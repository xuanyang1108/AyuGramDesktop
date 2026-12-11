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
#include "data/data_channel.h"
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

[[nodiscard]] bool SameMessage(const Entry &entry, const Entry &other) {
	return entry.sessionId == other.sessionId
		&& entry.peerId == other.peerId
		&& entry.msgId == other.msgId;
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
	auto entry = Entry{
		.sessionId = history->session().uniqueId(),
		.peerId = history->peer->id,
		.msgId = item->id,
		.date = item->date(),
		.mention = (kind == Kind::Mention),
	};
	const auto existing = std::find_if(
		_entries.begin(),
		_entries.end(),
		[&](const Entry &row) { return SameMessage(row, entry); });
	if (existing != _entries.end()) {
		existing->mention = entry.mention;
		existing->date = entry.date;
		scheduleNotify();
		return;
	}
	const auto place = std::find_if(
		_entries.begin(),
		_entries.end(),
		[&](const Entry &row) {
			if (row.date != entry.date) {
				return row.date < entry.date;
			}
			return row.msgId < entry.msgId;
		});
	_entries.insert(place, entry);
	if (int(_entries.size()) > kMaxEntries) {
		_entries.pop_back();
	}
	scheduleNotify();
}

void Store::remove(uint64 sessionId, FullMsgId id) {
	const auto row = std::find_if(
		_entries.begin(),
		_entries.end(),
		[&](const Entry &entry) {
			return entry.sessionId == sessionId
				&& entry.peerId == id.peer
				&& entry.msgId == id.msg;
		});
	if (row == _entries.end()) {
		return;
	}
	_entries.erase(row);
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
	const auto sessionId = item->history()->session().uniqueId();
	const auto id = item->fullId();
	const auto row = std::find_if(
		_entries.begin(),
		_entries.end(),
		[&](const Entry &entry) {
			return entry.sessionId == sessionId
				&& entry.peerId == id.peer
				&& entry.msgId == id.msg;
		});
	if (row != _entries.end()) {
		scheduleNotify();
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
