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

enum class StartMode : std::uint8_t {
	ByTime = 0,
	ByMessage = 1,
	Sync = 2,
};

enum class IntervalMode : std::uint8_t {
	Original = 0,
	Custom = 1,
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

struct SourceFields {
	std::uint64_t peerId = 0;
	std::string title;
	std::string username;
	std::uint64_t linkId = 0;
	bool broadcast = false;
};

struct TargetFields {
	std::uint64_t peerId = 0;
	std::int32_t topicId = 0;
	bool isForum = false;
	std::string title;
	std::string topicTitle;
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
	StartMode startMode = StartMode::ByTime;
	std::int64_t startTime = 0;
	std::uint64_t startMessageId = 0;
	std::string startMessageLink;
	std::uint64_t sourceLinkId = 0;
	std::string sourceLinkUsername;
	IntervalMode intervalMode = IntervalMode::Original;
	int customIntervalSeconds = 0;
	SendMode sendMode = SendMode::KeepForwardedFrom;
	std::string sourceTitle;
	std::string sourceUserTitle;
	std::string targetTitle;
	std::string targetTopicTitle;
	std::uint64_t startSourcePeerId = 0;
	std::vector<SourceFields> sources;
	std::vector<TargetFields> targets;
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

struct ParsedMessageLink {
	bool ok = false;
	bool privateLink = false;
	std::string username;
	std::uint64_t privateId = 0;
	std::uint64_t messageId = 0;
	std::int32_t topicId = 0;
};

struct ParsedGroupLink {
	bool ok = false;
	bool privateLink = false;
	bool invite = false;
	std::string username;
	std::string inviteHash;
	std::uint64_t privateId = 0;
};

struct Decision {
	bool accept = false;
	SkipReason reason = SkipReason::Accept;
	SendMode sendMode = SendMode::KeepForwardedFrom;
};

struct PendingItem {
	std::uint64_t sourcePeerId = 0;
	std::uint64_t messageId = 0;
	std::int64_t date = 0;
	std::uint64_t groupedId = 0;
	bool live = false;
	std::int64_t queuedAtMs = 0;
};

struct SourceState {
	SourceFields fields;
	bool scanFinished = false;
	std::uint64_t scanOffsetId = 0;
};

struct TargetState {
	TargetFields fields;
	std::vector<PendingItem> pending;
	std::vector<PendingItem> inFlight;
	std::unordered_set<std::uint64_t> handled;
	std::unordered_set<std::uint64_t> handledSources;
	std::int64_t forwardedCount = 0;
	std::int64_t skippedCount = 0;
	std::string lastError;
	std::int64_t retryAtMs = 0;
	std::int64_t lastSentAtMs = 0;
	std::int64_t lastSentDate = 0;
};

struct RuleState {
	RuleFields fields;
	bool scanFinished = false;
	std::uint64_t scanOffsetId = 0;
	std::vector<SourceState> sources;
	std::vector<TargetState> targets;
	std::string lastError;
	std::int64_t retryAtMs = 0;
};

struct SkipEvent {
	std::uint64_t sourcePeerId = 0;
	std::uint64_t messageId = 0;
	int targetIndex = 0;
	SkipReason reason = SkipReason::Accept;
};

struct PageResult {
	int queued = 0;
	int skipped = 0;
	bool scanFinished = false;
	std::vector<SkipEvent> skips;
};

struct RecordFields {
	std::string time;
	std::string account;
	std::string source;
	std::string sender;
	std::string target;
	std::string content;
	std::string sourceLink;
	std::string targetLink;
	std::string status;
};

struct SendBatch {
	std::vector<std::uint64_t> ids;
	SendMode mode = SendMode::KeepForwardedFrom;
};

struct Step {
	StepKind kind = StepKind::Idle;
	int waitMs = 0;
	int sourceIndex = 0;
	std::uint64_t sourcePeerId = 0;
	int targetIndex = -1;
	SendBatch batch;
};

[[nodiscard]] std::string NormalizeUsername(std::string username);
[[nodiscard]] ParsedMessageLink ParseMessageLink(std::string text);
[[nodiscard]] ParsedGroupLink ParseGroupLink(std::string text);
[[nodiscard]] bool SameSourceUser(
	const RuleFields &left,
	const RuleFields &right);
[[nodiscard]] bool TargetsOverlap(
	const RuleFields &left,
	const RuleFields &right);
void MirrorSources(RuleFields &fields);
void MirrorTargets(RuleFields &fields);
[[nodiscard]] std::string PrepareRule(RuleFields &fields);
[[nodiscard]] std::string Validate(const RuleFields &fields);
[[nodiscard]] Decision Decide(
	const RuleFields &fields,
	const MessageView &message,
	bool alreadyHandled);

[[nodiscard]] bool AlreadyQueued(
	const TargetState &target,
	std::uint64_t sourcePeerId,
	std::uint64_t messageId);
void InsertPending(TargetState &target, PendingItem item);
bool EnqueueLive(
	RuleState &state,
	const MessageView &message,
	std::int64_t nowMs,
	std::vector<SkipEvent> *skips = nullptr);
PageResult ApplyHistoryPage(
	RuleState &state,
	int sourceIndex,
	const std::vector<HistoryRow> &newestFirst,
	bool noMorePages);
PageResult ApplyHistoryPage(
	RuleState &state,
	const std::vector<HistoryRow> &newestFirst,
	bool noMorePages);

[[nodiscard]] Step TakeStep(RuleState &state, std::int64_t nowMs);
void UndoTake(RuleState &state, int targetIndex);
void CompleteSuccess(RuleState &state, int targetIndex, std::int64_t nowMs);
void CompleteFlood(
	RuleState &state,
	int targetIndex,
	int waitSeconds,
	std::int64_t nowMs);
void CompleteFailure(RuleState &state, int targetIndex, std::string error);
void ApplyFields(RuleState &state, const RuleFields &next);
void ResetProgress(RuleState &state);
bool DropQueued(RuleState &state, std::uint64_t messageId);

[[nodiscard]] bool CaughtUp(const RuleState &state);
[[nodiscard]] std::string ProgressText(const RuleState &state);
[[nodiscard]] bool SourceIsBroadcast(
	const RuleFields &fields,
	std::uint64_t peerId);
[[nodiscard]] bool NeedsSourceUser(const RuleFields &fields);
[[nodiscard]] std::string EscapeCsv(std::string text);
[[nodiscard]] std::string FormatBeijingTime(std::int64_t unixSeconds);
[[nodiscard]] std::string RecordsCsvHeader();
[[nodiscard]] std::string FormatRecordCsv(const RecordFields &fields);
[[nodiscard]] std::string MakeMessageLink(
	const std::string &username,
	std::uint64_t linkId,
	std::uint64_t messageId);

} // namespace UserRelay
