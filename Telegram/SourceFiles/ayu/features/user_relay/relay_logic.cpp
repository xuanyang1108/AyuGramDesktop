// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/user_relay/relay_logic.h"

#include <algorithm>
#include <cctype>

namespace UserRelay {
namespace {

[[nodiscard]] bool LessPending(const PendingItem &left, const PendingItem &right) {
	if (left.date != right.date) {
		return left.date < right.date;
	}
	return left.messageId < right.messageId;
}

[[nodiscard]] bool IsHandled(const RuleState &state, std::uint64_t messageId) {
	return state.handled.contains(messageId);
}

void RememberSkip(RuleState &state, std::uint64_t messageId, SkipReason reason) {
	if (!state.handled.insert(messageId).second) {
		return;
	}
	++state.skippedCount;
	if (reason == SkipReason::ProtectedContent) {
		state.lastError = "禁止转发";
	} else if (reason == SkipReason::ViewOnce) {
		state.lastError = "阅后即焚";
	}
}

[[nodiscard]] MessageView AsMessage(
		const RuleFields &fields,
		const HistoryRow &row) {
	return MessageView{
		.peerId = fields.sourcePeerId,
		.fromUserId = row.fromUserId,
		.fromUsername = row.fromUsername,
		.date = row.date,
		.messageId = row.messageId,
		.groupedId = row.groupedId,
		.service = row.service,
		.noForwards = row.noForwards,
		.viewOnce = row.viewOnce,
		.ownOutput = false,
	};
}

void QueueAccepted(
		RuleState &state,
		const MessageView &message,
		bool live,
		std::int64_t nowMs,
		int &queued) {
	if (AlreadyQueued(state, message.messageId)) {
		return;
	}
	InsertPending(state, PendingItem{
		.messageId = message.messageId,
		.date = message.date,
		.groupedId = message.groupedId,
		.live = live,
		.queuedAtMs = live ? nowMs : 0,
	});
	++queued;
}

} // namespace

std::string NormalizeUsername(std::string username) {
	while (!username.empty() && std::isspace(static_cast<unsigned char>(username.front()))) {
		username.erase(username.begin());
	}
	while (!username.empty() && std::isspace(static_cast<unsigned char>(username.back()))) {
		username.pop_back();
	}
	if (!username.empty() && username.front() == '@') {
		username.erase(username.begin());
	}
	std::transform(
		username.begin(),
		username.end(),
		username.begin(),
		[](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
	return username;
}

bool SameSourceUser(const RuleFields &left, const RuleFields &right) {
	const auto leftName = NormalizeUsername(left.sourceUsername);
	const auto rightName = NormalizeUsername(right.sourceUsername);
	if (left.sourceUserId
		&& right.sourceUserId
		&& left.sourceUserId != right.sourceUserId) {
		return false;
	}
	if (!leftName.empty() && !rightName.empty() && leftName != rightName) {
		return false;
	}
	if (left.sourceUserId && right.sourceUserId) {
		return true;
	}
	if (!leftName.empty() && !rightName.empty()) {
		return true;
	}
	return left.sourceUserId == right.sourceUserId && leftName == rightName;
}

std::string Validate(const RuleFields &fields) {
	if (!fields.sourcePeerId || !fields.targetPeerId) {
		return "请选择来源群和目标群";
	}
	if (fields.sourcePeerId == fields.targetPeerId) {
		return "来源群和目标群不能是同一个";
	}
	if (!fields.sourceUserId && NormalizeUsername(fields.sourceUsername).empty()) {
		return "请指定要转发的用户";
	}
	if (fields.targetIsForum && !fields.targetTopicId) {
		return "目标群开了话题，请选择一个话题";
	}
	return {};
}

Decision Decide(
		const RuleFields &fields,
		const MessageView &message,
		bool alreadyHandled) {
	const auto rejected = [&](SkipReason reason) {
		return Decision{ false, reason, fields.sendMode };
	};
	if (fields.sourcePeerId && fields.sourcePeerId == fields.targetPeerId) {
		return rejected(SkipReason::SamePeer);
	}
	if (!fields.enabled) {
		return rejected(SkipReason::Disabled);
	}
	if (message.peerId != fields.sourcePeerId) {
		return rejected(SkipReason::SourceMismatch);
	}
	if (message.ownOutput) {
		return rejected(SkipReason::OwnOutput);
	}
	const auto username = NormalizeUsername(message.fromUsername);
	const auto wanted = NormalizeUsername(fields.sourceUsername);
	const auto userOk = fields.sourceUserId
		? (message.fromUserId == fields.sourceUserId)
		: (!wanted.empty() && username == wanted);
	if (!userOk) {
		return rejected(SkipReason::UserMismatch);
	}
	if (message.date < fields.startTime) {
		return rejected(SkipReason::BeforeStart);
	}
	if (message.service) {
		return rejected(SkipReason::Service);
	}
	if (message.noForwards) {
		return rejected(SkipReason::ProtectedContent);
	}
	if (message.viewOnce) {
		return rejected(SkipReason::ViewOnce);
	}
	if (alreadyHandled) {
		return rejected(SkipReason::Duplicate);
	}
	return Decision{ true, SkipReason::Accept, fields.sendMode };
}

bool AlreadyQueued(const RuleState &state, std::uint64_t messageId) {
	if (IsHandled(state, messageId)) {
		return true;
	}
	const auto same = [&](const PendingItem &item) {
		return item.messageId == messageId;
	};
	return std::ranges::any_of(state.pending, same)
		|| std::ranges::any_of(state.inFlight, same);
}

void InsertPending(RuleState &state, PendingItem item) {
	const auto at = std::lower_bound(
		state.pending.begin(),
		state.pending.end(),
		item,
		LessPending);
	state.pending.insert(at, std::move(item));
}

bool EnqueueLive(
		RuleState &state,
		const MessageView &message,
		std::int64_t nowMs) {
	// WHY: history pages walk newest to oldest, so a message that arrives
	// after the first page is never fetched again and must stay queued.
	const auto followLive = state.fields.enabled
		|| state.scanFinished
		|| state.scanOffsetId != 0;
	if (!followLive) {
		return false;
	}
	auto fields = state.fields;
	fields.enabled = true;
	const auto decision = Decide(
		fields,
		message,
		AlreadyQueued(state, message.messageId));
	if (!decision.accept) {
		if (decision.reason == SkipReason::ProtectedContent
			|| decision.reason == SkipReason::ViewOnce) {
			RememberSkip(state, message.messageId, decision.reason);
		}
		return false;
	}
	auto queued = 0;
	QueueAccepted(state, message, true, nowMs, queued);
	return queued > 0;
}

PageResult ApplyHistoryPage(
		RuleState &state,
		const std::vector<HistoryRow> &newestFirst,
		bool noMorePages) {
	auto result = PageResult();
	if (newestFirst.empty()) {
		state.scanFinished = true;
		result.scanFinished = true;
		return result;
	}
	auto oldest = newestFirst.front().messageId;
	auto sawOlder = false;
	for (const auto &row : newestFirst) {
		oldest = std::min(oldest, row.messageId);
		if (row.date < state.fields.startTime) {
			sawOlder = true;
			continue;
		}
		const auto message = AsMessage(state.fields, row);
		const auto decision = Decide(
			state.fields,
			message,
			AlreadyQueued(state, message.messageId));
		if (decision.reason == SkipReason::ProtectedContent
			|| decision.reason == SkipReason::ViewOnce) {
			const auto before = state.skippedCount;
			RememberSkip(state, message.messageId, decision.reason);
			result.skipped += int(state.skippedCount - before);
			continue;
		}
		if (!decision.accept) {
			continue;
		}
		QueueAccepted(state, message, false, 0, result.queued);
	}
	if (state.scanOffsetId && oldest >= state.scanOffsetId) {
		sawOlder = true;
		noMorePages = true;
	}
	state.scanOffsetId = oldest;
	if (sawOlder || noMorePages) {
		state.scanFinished = true;
	}
	result.scanFinished = state.scanFinished;
	return result;
}

Step TakeStep(RuleState &state, std::int64_t nowMs) {
	auto step = Step();
	if (!state.fields.enabled || !state.inFlight.empty()) {
		return step;
	}
	if (state.retryAtMs > nowMs) {
		step.kind = StepKind::Wait;
		step.waitMs = int(std::min<std::int64_t>(
			state.retryAtMs - nowMs,
			60 * 60 * 1000));
		return step;
	}
	if (!state.scanFinished) {
		step.kind = StepKind::Scan;
		return step;
	}
	if (state.pending.empty()) {
		return step;
	}
	const auto held = [&](const PendingItem &item) {
		return item.live && (nowMs - item.queuedAtMs < kLiveHoldMs);
	};
	const auto &first = state.pending.front();
	if (held(first)) {
		step.kind = StepKind::Wait;
		step.waitMs = int(kLiveHoldMs - (nowMs - first.queuedAtMs));
		return step;
	}
	auto count = std::size_t(1);
	if (first.groupedId) {
		while (count < state.pending.size()
			&& count < 10
			&& state.pending[count].groupedId == first.groupedId) {
			if (held(state.pending[count])) {
				step.kind = StepKind::Wait;
				step.waitMs = int(
					kLiveHoldMs - (nowMs - state.pending[count].queuedAtMs));
				return step;
			}
			++count;
		}
	}
	step.kind = StepKind::Send;
	step.batch.mode = state.fields.sendMode;
	step.batch.ids.reserve(count);
	for (auto index = std::size_t(0); index < count; ++index) {
		auto item = state.pending.front();
		state.pending.erase(state.pending.begin());
		state.handled.insert(item.messageId);
		step.batch.ids.push_back(item.messageId);
		state.inFlight.push_back(std::move(item));
	}
	return step;
}

void UndoTake(RuleState &state) {
	for (auto &item : state.inFlight) {
		state.handled.erase(item.messageId);
		InsertPending(state, std::move(item));
	}
	state.inFlight.clear();
}

void CompleteSuccess(RuleState &state) {
	state.forwardedCount += std::int64_t(state.inFlight.size());
	state.inFlight.clear();
	if (state.lastError == "禁止转发" || state.lastError == "阅后即焚") {
		return;
	}
	state.lastError.clear();
}

void CompleteFlood(RuleState &state, int waitSeconds, std::int64_t nowMs) {
	const auto waitMs = std::max(waitSeconds, 1) * 1000;
	state.paceMs = std::min(10000, std::max(state.paceMs, waitMs));
	state.retryAtMs = nowMs + state.paceMs;
	for (auto &item : state.inFlight) {
		item.live = false;
		InsertPending(state, std::move(item));
	}
	state.inFlight.clear();
}

void CompleteFailure(RuleState &state, std::string error) {
	state.skippedCount += std::int64_t(state.inFlight.size());
	state.inFlight.clear();
	state.lastError = std::move(error);
}

void ChangeStartTime(RuleState &state, std::int64_t newStart) {
	const auto previous = state.fields.startTime;
	if (newStart == previous) {
		return;
	}
	state.fields.startTime = newStart;
	if (newStart > previous) {
		std::erase_if(state.pending, [&](const PendingItem &item) {
			return item.date < newStart;
		});
		return;
	}
	state.scanFinished = false;
	state.scanOffsetId = 0;
}

void ResetProgress(RuleState &state) {
	state.scanFinished = false;
	state.scanOffsetId = 0;
	state.pending.clear();
	state.inFlight.clear();
	state.handled.clear();
	state.forwardedCount = 0;
	state.skippedCount = 0;
	state.lastError.clear();
	state.retryAtMs = 0;
	state.paceMs = kDefaultPaceMs;
}

void ApplyFields(RuleState &state, const RuleFields &next) {
	const auto identityChanged = state.fields.sourcePeerId != next.sourcePeerId
		|| state.fields.targetPeerId != next.targetPeerId
		|| !SameSourceUser(state.fields, next);
	const auto previousStart = state.fields.startTime;
	if (identityChanged) {
		ResetProgress(state);
		state.fields = next;
		return;
	}
	if (previousStart != next.startTime) {
		ChangeStartTime(state, next.startTime);
	}
	const auto startTime = state.fields.startTime;
	state.fields = next;
	state.fields.startTime = startTime;
}

bool DropQueued(RuleState &state, std::uint64_t messageId) {
	const auto before = state.pending.size();
	std::erase_if(state.pending, [&](const PendingItem &item) {
		return item.messageId == messageId;
	});
	return state.pending.size() != before;
}

bool CaughtUp(const RuleState &state) {
	return state.fields.enabled
		&& state.scanFinished
		&& state.pending.empty()
		&& state.inFlight.empty();
}

std::string ProgressText(const RuleState &state) {
	const auto count = std::to_string(state.forwardedCount);
	auto text = std::string();
	if (!state.fields.enabled) {
		text = "未开启";
	} else if (!state.scanFinished) {
		text = "正在读取历史，已转发 "
			+ count
			+ " 条，排队 "
			+ std::to_string(state.pending.size())
			+ " 条";
	} else if (!state.pending.empty() || !state.inFlight.empty()) {
		text = "补转中，已转发 "
			+ count
			+ " 条，剩余 "
			+ std::to_string(state.pending.size() + state.inFlight.size())
			+ " 条";
	} else {
		text = "已补完，已转发 " + count + " 条";
	}
	if (state.skippedCount > 0) {
		text += "，跳过 " + std::to_string(state.skippedCount) + " 条";
	}
	if (!state.lastError.empty() && state.fields.enabled) {
		text += "（" + state.lastError + "）";
	}
	return text;
}

} // namespace UserRelay
