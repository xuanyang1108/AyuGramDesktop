/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include "base/flat_set.h"
#include "base/weak_ptr.h"
#include "data/data_msg_id.h"

#include <rpl/event_stream.h>
#include <rpl/lifetime.h>
#include <rpl/producer.h>

#include <vector>

class History;
class HistoryItem;

namespace Main {
class Account;
class Session;
} // namespace Main

namespace Ayu::InboxSummary {

struct TrackedMessage {
	MsgId id = 0;
	TimeId date = 0;
};

struct Entry {
	uint64 sessionId = 0;
	PeerId peerId = 0;
	MsgId msgId = 0;
	TimeId date = 0;
	int unread = 0;
	bool mention = false;
	std::vector<TrackedMessage> messages;
};

class Store final : public base::has_weak_ptr {
public:
	static Store &instance();

	[[nodiscard]] const std::vector<Entry> &entries() const;
	[[nodiscard]] rpl::producer<> changes() const;

private:
	Store();

	void syncAccounts();
	void watchSession(not_null<Main::Session*> session);
	void ingest(not_null<HistoryItem*> item);
	void remove(uint64 sessionId, FullMsgId id);
	void dropSession(uint64 sessionId);
	void refresh(not_null<HistoryItem*> item);
	void recheckUnread(
		uint64 sessionId,
		not_null<History*> history,
		MsgId edited = {});
	void sortEntries();
	void trimMessages();
	void scheduleNotify();

	std::vector<Entry> _entries;
	base::flat_set<Main::Account*> _watchedAccounts;
	base::flat_set<uint64> _watchedSessions;
	rpl::event_stream<> _changes;
	rpl::lifetime _lifetime;
	bool _notifyScheduled = false;

};

} // namespace Ayu::InboxSummary
