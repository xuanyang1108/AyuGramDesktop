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
#include <unordered_set>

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
	void rememberOutputs(const MTPUpdates &updates, std::uint64_t targetPeerId);

	const not_null<Main::Session*> _session;
	std::vector<RuleState> _rules;
	std::unordered_set<OutputKey, OutputKeyHash> _outputs;
	std::deque<OutputKey> _outputOrder;
	base::Timer _timer;
	base::Timer _saveTimer;
	mtpRequestId _requestId = 0;
	int _cursor = 0;
	bool _inPump = false;
	bool _pumpAgain = false;
	rpl::variable<int> _progressRevision = 0;
	rpl::event_stream<> _structure;
	QString _path;

	friend void Start(not_null<Main::Session*> session);

};

void Start(not_null<Main::Session*> session);
void Consider(not_null<HistoryItem*> item);

} // namespace UserRelay
