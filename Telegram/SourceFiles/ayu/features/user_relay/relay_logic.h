// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include <cstdint>
#include <string>
#include <unordered_set>
#include <vector>

namespace UserRelay {

constexpr auto kDefaultPaceMs = 1200;
constexpr auto kLiveHoldMs = 1500;
constexpr auto kScanGapMs = 400;

enum class SendMode : std::uint8_t {
	KeepForwardedFrom = 0,
	HideForwardedFrom = 1,
};

enum class SkipReason : std::uint8_t {
	Accept = 0,
	Disabled,
	SourceMismatch,
	UserMismatch,
	BeforeStart,
	Duplicate,
	SamePeer,
	OwnOutput,
	ProtectedContent,
	ViewOnce,
	Service,
};

enum class StepKind : std::uint8_t {
	Idle = 0,
	Scan,
	Wait,
	Send,
};

struct RuleFields {
	std::uint64_t id = 0;
	std::uint64_t sourcePeerId = 0;
	std::uint64_t sourceUserId = 0;
	std::string sourceUsername;
	std::uint64_t targetPeerId = 0;
	std::int32_t targetTopicId = 0;
	bool targetIsForum = false;
	bool enabled = false;
	std::int64_t startTime = 0;
	SendMode sendMode = SendMode::KeepForwardedFrom;
	std::string sourceTitle;
	std::string sourceUserTitle;
	std::string targetTitle;
	std::string targetTopicTitle;
};

struct MessageView {
	std::uint64_t peerId = 0;
	std::uint64_t fromUserId = 0;
	std::string fromUsername;
	std::int64_t date = 0;
	std::uint64_t messageId = 0;
	std::uint64_t groupedId = 0;
	bool service = false;
	bool noForwards = false;
	bool viewOnce = false;
	bool ownOutput = false;
};

struct HistoryRow {
	std::uint64_t fromUserId = 0;
	std::string fromUsername;
	std::int64_t date = 0;
	std::uint64_t messageId = 0;
	std::uint64_t groupedId = 0;
	bool service = false;
	bool noForwards = false;
	bool viewOnce = false;
};

struct Decision {
	bool accept = false;
	SkipReason reason = SkipReason::Accept;
	SendMode sendMode = SendMode::KeepForwardedFrom;
};

struct PendingItem {
	std::uint64_t messageId = 0;
	std::int64_t date = 0;
	std::uint64_t groupedId = 0;
	bool live = false;
	std::int64_t queuedAtMs = 0;
};

struct RuleState {
	RuleFields fields;
	bool scanFinished = false;
	std::uint64_t scanOffsetId = 0;
	std::vector<PendingItem> pending;
	std::vector<PendingItem> inFlight;
	std::unordered_set<std::uint64_t> handled;
	std::int64_t forwardedCount = 0;
	std::int64_t skippedCount = 0;
	std::string lastError;
	std::int64_t retryAtMs = 0;
	int paceMs = kDefaultPaceMs;
};

struct PageResult {
	int queued = 0;
	int skipped = 0;
	bool scanFinished = false;
};

struct SendBatch {
	std::vector<std::uint64_t> ids;
	SendMode mode = SendMode::KeepForwardedFrom;
};

struct Step {
	StepKind kind = StepKind::Idle;
	int waitMs = 0;
	SendBatch batch;
};

[[nodiscard]] std::string NormalizeUsername(std::string username);
[[nodiscard]] bool SameSourceUser(
	const RuleFields &left,
	const RuleFields &right);
[[nodiscard]] std::string Validate(const RuleFields &fields);
[[nodiscard]] Decision Decide(
	const RuleFields &fields,
	const MessageView &message,
	bool alreadyHandled);

[[nodiscard]] bool AlreadyQueued(const RuleState &state, std::uint64_t messageId);
void InsertPending(RuleState &state, PendingItem item);
bool EnqueueLive(RuleState &state, const MessageView &message, std::int64_t nowMs);
PageResult ApplyHistoryPage(
	RuleState &state,
	const std::vector<HistoryRow> &newestFirst,
	bool noMorePages);

[[nodiscard]] Step TakeStep(RuleState &state, std::int64_t nowMs);
void UndoTake(RuleState &state);
void CompleteSuccess(RuleState &state);
void CompleteFlood(RuleState &state, int waitSeconds, std::int64_t nowMs);
void CompleteFailure(RuleState &state, std::string error);
void ChangeStartTime(RuleState &state, std::int64_t newStart);
void ApplyFields(RuleState &state, const RuleFields &next);
void ResetProgress(RuleState &state);
bool DropQueued(RuleState &state, std::uint64_t messageId);

[[nodiscard]] bool CaughtUp(const RuleState &state);
[[nodiscard]] std::string ProgressText(const RuleState &state);

} // namespace UserRelay
