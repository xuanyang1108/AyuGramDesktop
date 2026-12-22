// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ayu/features/user_relay/collect_logic.h"
#include "apiwrap.h"
#include "base/timer.h"
#include "base/weak_ptr.h"
#include "rpl/event_stream.h"
#include "rpl/variable.h"

#include <QtCore/QString>

#include <deque>
#include <set>
#include <utility>

class HistoryItem;

namespace Main {
class Session;
} // namespace Main

namespace UserCollect {

class Controller final : public base::has_weak_ptr {
public:
	explicit Controller(not_null<Main::Session*> session);

	[[nodiscard]] static Controller *TryGet(not_null<Main::Session*> session);

	void shutdown();
	void consider(not_null<HistoryItem*> item);

	[[nodiscard]] CollectSettings settings() const;
	[[nodiscard]] QString statusText() const;
	[[nodiscard]] rpl::producer<QString> watchStatus() const;
	[[nodiscard]] QString save(CollectSettings settings);
	[[nodiscard]] QString sendNow();
	void openTable();

private:
	void arm();
	void load();
	void saveSoon();
	void saveNow();
	void pump();
	void bump();
	void scheduleCsv();
	void writeCsv();
	[[nodiscard]] bool ensureCsv();
	[[nodiscard]] bool scanning() const;
	void applySpeak(
		std::uint64_t groupId,
		std::uint64_t bareGroupId,
		std::uint64_t messageId,
		const QString &groupTitle,
		std::uint64_t userId,
		const QString &username,
		const QString &displayName,
		std::int64_t date,
		std::int64_t seenAt);
	void maybeAutoPush();
	void queueReport();
	void sendNextChunk();

	const not_null<Main::Session*> _session;
	CollectSettings _settings;
	std::vector<CollectedUser> _users;
	base::Timer _timer;
	base::Timer _saveTimer;
	base::Timer _csvTimer;
	base::Timer _pushTimer;
	mtpRequestId _requestId = 0;
	int _scanIndex = 0;
	bool _csvDirty = false;
	bool _statsDirty = false;
	std::int64_t _retryAtMs = 0;
	std::int64_t _lastPushAt = 0;
	int _statsRevision = 0;
	int _pushedRevision = 0;
	std::set<std::pair<std::uint64_t, std::uint64_t>> _counted;
	std::deque<QString> _pushQueue;
	QString _error;
	QString _path;
	QString _csvPath;
	rpl::variable<int> _revision = 0;

	friend void Start(not_null<Main::Session*> session);

};

void Start(not_null<Main::Session*> session);
void Consider(not_null<HistoryItem*> item);

} // namespace UserCollect
