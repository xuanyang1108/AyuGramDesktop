// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ayu/features/user_relay/relay_logic.h"
#include "apiwrap.h"
#include "base/timer.h"
#include "base/weak_ptr.h"
#include "rpl/event_stream.h"
#include "rpl/variable.h"

#include <QtCore/QString>

#include <deque>
#include <map>
#include <unordered_set>
#include <utility>

class HistoryItem;

namespace Main {
class Session;
} // namespace Main

namespace UserRelay {

class Controller final : public base::has_weak_ptr {
public:
	explicit Controller(not_null<Main::Session*> session);

	[[nodiscard]] static Controller *TryGet(not_null<Main::Session*> session);

	void shutdown();
	void consider(not_null<HistoryItem*> item);

	[[nodiscard]] std::vector<RuleFields> rules() const;
	[[nodiscard]] QString progressText(std::uint64_t id) const;
	[[nodiscard]] rpl::producer<> structureChanges() const;
	[[nodiscard]] rpl::producer<QString> watchProgress(std::uint64_t id) const;

	[[nodiscard]] QString saveRule(RuleFields fields);
	void deleteRule(std::uint64_t id);
	void setEnabled(std::uint64_t id, bool enabled);
	void setAccountEnabled(bool enabled);
	[[nodiscard]] bool accountEnabled() const;
	[[nodiscard]] bool accountConfigured() const;
	[[nodiscard]] QString accountStatus() const;
	[[nodiscard]] QString accountRoute() const;
	void ensureRunning();
	void openRecords();
	[[nodiscard]] QString recordsPath() const;

private:
	struct OutputKey {
		std::uint64_t peerId = 0;
		std::uint64_t messageId = 0;

		friend bool operator==(OutputKey, OutputKey) = default;
	};
	struct OutputKeyHash {
		std::size_t operator()(OutputKey key) const noexcept {
			return std::hash<std::uint64_t>{}(key.peerId)
				^ (std::hash<std::uint64_t>{}(key.messageId) << 1);
		}
	};

	void arm();
	void load();
	void saveSoon();
	void saveNow();
	void pump();
	void bumpProgress();
	void bumpStructure();
	[[nodiscard]] RuleState *find(std::uint64_t id);
	[[nodiscard]] const RuleState *find(std::uint64_t id) const;
	void rememberOutput(OutputKey key);
	[[nodiscard]] std::vector<std::uint64_t> rememberOutputs(
		const MTPUpdates &updates,
		std::uint64_t targetPeerId);
	void refreshSourceKinds();
	void rememberHint(
		std::uint64_t peerId,
		std::uint64_t messageId,
		QString sourceTitle,
		QString sender,
		QString summary);
	void writeRecord(
		const RuleState &state,
		int targetIndex,
		std::uint64_t sourcePeerId,
		std::uint64_t messageId,
		std::uint64_t forwardedId,
		const QString &status);
	void writeSkips(const RuleState &state, const std::vector<SkipEvent> &skips);
	[[nodiscard]] bool ensureRecordsFile();

	const not_null<Main::Session*> _session;
	std::vector<RuleState> _rules;
	std::unordered_set<OutputKey, OutputKeyHash> _outputs;
	std::deque<OutputKey> _outputOrder;
	base::Timer _timer;
	base::Timer _saveTimer;
	base::Timer _keepAlive;
	mtpRequestId _requestId = 0;
	int _cursor = 0;
	bool _inPump = false;
	bool _pumpAgain = false;
	rpl::variable<int> _progressRevision = 0;
	rpl::event_stream<> _structure;
	struct RecordHint {
		QString sourceTitle;
		QString sender;
		QString summary;
	};

	QString _path;
	QString _recordsPath;
	std::map<std::pair<std::uint64_t, std::uint64_t>, RecordHint> _hints;

	friend void Start(not_null<Main::Session*> session);

};

void Start(not_null<Main::Session*> session);
void Consider(not_null<HistoryItem*> item);

} // namespace UserRelay
