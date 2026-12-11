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

constexpr auto kMaxWaitMs = 60 * 60 * 1000;

[[nodiscard]] bool LessPending(const PendingItem &left, const PendingItem &right) {
	if (left.date != right.date) {
		return left.date < right.date;
	}
	return left.messageId < right.messageId;
}

[[nodiscard]] bool IsHandled(const TargetState &target, std::uint64_t messageId) {
	return target.handled.contains(messageId);
}

void RememberSkip(TargetState &target, std::uint64_t messageId, SkipReason reason) {
	if (!target.handled.insert(messageId).second) {
		return;
	}
	++target.skippedCount;
	if (reason == SkipReason::ProtectedContent) {
		target.lastError = "禁止转发";
	} else if (reason == SkipReason::ViewOnce) {
		target.lastError = "阅后即焚";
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
		TargetState &target,
		const MessageView &message,
		bool live,
		std::int64_t nowMs,
		int &queued) {
	if (AlreadyQueued(target, message.messageId)) {
		return;
	}
	InsertPending(target, PendingItem{
		.messageId = message.messageId,
		.date = message.date,
		.groupedId = message.groupedId,
		.live = live,
		.queuedAtMs = live ? nowMs : 0,
	});
	++queued;
}

[[nodiscard]] TargetFields LegacyTarget(const RuleFields &fields) {
	return TargetFields{
		.peerId = fields.targetPeerId,
		.topicId = fields.targetTopicId,
		.isForum = fields.targetIsForum,
		.title = fields.targetTitle,
		.topicTitle = fields.targetTopicTitle,
	};
}

[[nodiscard]] bool SameTarget(const TargetFields &left, const TargetFields &right) {
	return left.peerId == right.peerId && left.topicId == right.topicId;
}

[[nodiscard]] bool PastStart(const RuleFields &fields, const HistoryRow &row) {
	if (fields.startMode == StartMode::ByMessage) {
		return fields.startMessageId && row.messageId < fields.startMessageId;
	}
	return row.date < fields.startTime;
}

[[nodiscard]] bool StartsLater(const RuleFields &previous, const RuleFields &next) {
	if (previous.startMode != next.startMode) {
		return false;
	}
	if (next.startMode == StartMode::ByMessage) {
		return next.startMessageId > previous.startMessageId;
	}
	return next.startTime > previous.startTime;
}

[[nodiscard]] bool StartsEarlier(const RuleFields &previous, const RuleFields &next) {
	if (previous.startMode != next.startMode) {
		return true;
	}
	if (next.startMode == StartMode::ByMessage) {
		return next.startMessageId < previous.startMessageId;
	}
	return next.startTime < previous.startTime;
}

[[nodiscard]] std::int64_t GapMs(
		const RuleFields &fields,
		std::int64_t lastDate,
		std::int64_t nextDate) {
	if (fields.intervalMode == IntervalMode::Custom) {
		return std::int64_t(std::max(fields.customIntervalSeconds, 0)) * 1000;
	}
	if (lastDate <= 0) {
		return 0;
	}
	return std::max<std::int64_t>(0, nextDate - lastDate) * 1000;
}

[[nodiscard]] std::int64_t DueMs(const TargetState &target, const RuleFields &fields) {
	auto due = target.retryAtMs;
	if (target.lastSentAtMs && !target.pending.empty()) {
		const auto intervalDue = target.lastSentAtMs + GapMs(
			fields,
			target.lastSentDate,
			target.pending.front().date);
		due = std::max(due, intervalDue);
	}
	return due;
}

[[nodiscard]] bool BeforeBoundary(
		const RuleFields &fields,
		const PendingItem &item) {
	if (fields.startMode == StartMode::ByMessage) {
		return fields.startMessageId && item.messageId < fields.startMessageId;
	}
	return item.date < fields.startTime;
}

void SyncTargets(RuleState &state) {
	MirrorTargets(state.fields);
	auto next = std::vector<TargetState>();
	next.reserve(state.fields.targets.size());
	for (const auto &wanted : state.fields.targets) {
		auto found = false;
		for (auto &existing : state.targets) {
			if (!SameTarget(existing.fields, wanted)) {
				continue;
			}
			existing.fields = wanted;
			next.push_back(std::move(existing));
			found = true;
			break;
		}
		if (!found) {
			auto created = TargetState();
			created.fields = wanted;
			next.push_back(std::move(created));
		}
	}
	state.targets = std::move(next);
}

[[nodiscard]] bool TargetWasAdded(
		const std::vector<TargetFields> &previous,
		const std::vector<TargetFields> &next) {
	for (const auto &wanted : next) {
		const auto same = [&](const TargetFields &fields) {
			return SameTarget(fields, wanted);
		};
		if (!std::ranges::any_of(previous, same)) {
			return true;
		}
	}
	return false;
}

[[nodiscard]] bool Digits(const std::string &text, std::uint64_t &value) {
	if (text.empty()) {
		return false;
	}
	auto parsed = std::uint64_t(0);
	for (const auto ch : text) {
		if (ch < '0' || ch > '9') {
			return false;
		}
		parsed = parsed * 10 + std::uint64_t(ch - '0');
	}
	if (!parsed) {
		return false;
	}
	value = parsed;
	return true;
}

[[nodiscard]] std::string TrimCopy(std::string text) {
	while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) {
		text.erase(text.begin());
	}
	while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) {
		text.pop_back();
	}
	return text;
}

} // namespace

std::string NormalizeUsername(std::string username) {
	username = TrimCopy(std::move(username));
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

ParsedMessageLink ParseMessageLink(std::string text) {
	auto parsed = ParsedMessageLink();
	text = TrimCopy(std::move(text));
	const auto hash = text.find('#');
	if (hash != std::string::npos) {
		text.resize(hash);
	}
	const auto query = text.find('?');
	if (query != std::string::npos) {
		text.resize(query);
	}
	auto lower = text;
	std::transform(
		lower.begin(),
		lower.end(),
		lower.begin(),
		[](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
	const auto telegram = lower.find("telegram.me/");
	const auto tme = lower.find("t.me/");
	auto host = std::string::npos;
	auto hostLength = std::size_t(0);
	if (telegram != std::string::npos
		&& (tme == std::string::npos || telegram <= tme)) {
		host = telegram;
		hostLength = std::string("telegram.me/").size();
	} else if (tme != std::string::npos) {
		host = tme;
		hostLength = std::string("t.me/").size();
	}
	if (host == std::string::npos) {
		return parsed;
	}
	auto path = text.substr(host + hostLength);
	auto parts = std::vector<std::string>();
	auto current = std::string();
	for (const auto ch : path) {
		if (ch == '/') {
			if (!current.empty()) {
				parts.push_back(current);
				current.clear();
			}
		} else {
			current.push_back(ch);
		}
	}
	if (!current.empty()) {
		parts.push_back(current);
	}
	if (!parts.empty() && NormalizeUsername(parts.front()) == "s") {
		parts.erase(parts.begin());
	}
	if (parts.size() < 2) {
		return parsed;
	}
	const auto takeMessage = [&](std::size_t index) {
		return Digits(parts[index], parsed.messageId);
	};
	if (NormalizeUsername(parts.front()) == "c") {
		if (parts.size() != 3 && parts.size() != 4) {
			return parsed;
		}
		if (!Digits(parts[1], parsed.privateId)) {
			return parsed;
		}
		parsed.privateLink = true;
		if (parts.size() == 4) {
			auto topic = std::uint64_t(0);
			if (!Digits(parts[2], topic) || !takeMessage(3)) {
				return parsed;
			}
			parsed.topicId = std::int32_t(topic);
		} else if (!takeMessage(2)) {
			return parsed;
		}
		parsed.ok = true;
		return parsed;
	}
	if (parts.size() != 2 && parts.size() != 3) {
		return parsed;
	}
	parsed.username = parts.front();
	if (parts.size() == 3) {
		auto topic = std::uint64_t(0);
		if (!Digits(parts[1], topic) || !takeMessage(2)) {
			return parsed;
		}
		parsed.topicId = std::int32_t(topic);
	} else if (!takeMessage(1)) {
		return parsed;
	}
	parsed.ok = !NormalizeUsername(parsed.username).empty();
	return parsed;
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

bool TargetsOverlap(const RuleFields &left, const RuleFields &right) {
	if (left.sourcePeerId != right.sourcePeerId || !SameSourceUser(left, right)) {
		return false;
	}
	for (const auto &one : left.targets) {
		for (const auto &other : right.targets) {
			if (SameTarget(one, other)) {
				return true;
			}
		}
	}
	return false;
}

void MirrorTargets(RuleFields &fields) {
	if (fields.targets.empty() && fields.targetPeerId) {
		fields.targets.push_back(LegacyTarget(fields));
	}
	if (fields.targets.empty()) {
		fields.targetPeerId = 0;
		fields.targetTopicId = 0;
		fields.targetIsForum = false;
		fields.targetTitle.clear();
		fields.targetTopicTitle.clear();
		return;
	}
	const auto &first = fields.targets.front();
	fields.targetPeerId = first.peerId;
	fields.targetTopicId = first.topicId;
	fields.targetIsForum = first.isForum;
	fields.targetTitle = first.title;
	fields.targetTopicTitle = first.topicTitle;
}

std::string PrepareRule(RuleFields &fields) {
	fields.sourceUsername = NormalizeUsername(fields.sourceUsername);
	fields.sourceLinkUsername = NormalizeUsername(fields.sourceLinkUsername);
	for (auto &target : fields.targets) {
		if (!target.isForum) {
			target.topicId = 0;
			target.topicTitle.clear();
		}
	}
	if (fields.startMode == StartMode::ByMessage) {
		const auto parsed = ParseMessageLink(fields.startMessageLink);
		if (!parsed.ok) {
			return "消息链接无法识别";
		}
		fields.startMessageId = parsed.messageId;
		if (fields.sourceLinkUsername.empty() && !fields.sourceLinkId) {
			return "请先打开一次来源群，再粘贴消息链接";
		}
		if (parsed.privateLink) {
			if (!fields.sourceLinkId || parsed.privateId != fields.sourceLinkId) {
				return "这条链接不是来源群里的消息";
			}
		} else if (NormalizeUsername(parsed.username) != fields.sourceLinkUsername) {
			return "这条链接不是来源群里的消息";
		}
	}
	if (fields.intervalMode == IntervalMode::Custom
		&& fields.customIntervalSeconds <= 0) {
		return "请填写时间间隔的秒数";
	}
	MirrorTargets(fields);
	return Validate(fields);
}

std::string Validate(const RuleFields &fields) {
	if (!fields.sourcePeerId) {
		return "请选择来源群";
	}
	if (fields.targets.empty()) {
		return "请选择目标群";
	}
	if (!fields.sourceUserId && NormalizeUsername(fields.sourceUsername).empty()) {
		return "请指定要转发的用户";
	}
	auto seen = std::vector<TargetFields>();
	for (const auto &target : fields.targets) {
		if (!target.peerId) {
			return "请选择目标群";
		}
		if (target.peerId == fields.sourcePeerId) {
			return "来源群和目标群不能是同一个";
		}
		if (target.isForum && !target.topicId) {
			return "目标群开了话题，请选择一个话题";
		}
		for (const auto &other : seen) {
			if (SameTarget(other, target)) {
				return "目标群重复了";
			}
		}
		seen.push_back(target);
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
	for (const auto &target : fields.targets) {
		if (fields.sourcePeerId && fields.sourcePeerId == target.peerId) {
			return rejected(SkipReason::SamePeer);
		}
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
	if (fields.startMode == StartMode::ByMessage) {
		if (!fields.startMessageId || message.messageId < fields.startMessageId) {
			return rejected(SkipReason::BeforeStart);
		}
	} else if (message.date < fields.startTime) {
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

bool AlreadyQueued(const TargetState &target, std::uint64_t messageId) {
	if (IsHandled(target, messageId)) {
		return true;
	}
	const auto same = [&](const PendingItem &item) {
		return item.messageId == messageId;
	};
	return std::ranges::any_of(target.pending, same)
		|| std::ranges::any_of(target.inFlight, same);
}

void InsertPending(TargetState &target, PendingItem item) {
	const auto at = std::lower_bound(
		target.pending.begin(),
		target.pending.end(),
		item,
		LessPending);
	target.pending.insert(at, std::move(item));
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
	SyncTargets(state);
	auto fields = state.fields;
	fields.enabled = true;
	auto changed = false;
	for (auto &target : state.targets) {
		const auto decision = Decide(
			fields,
			message,
			AlreadyQueued(target, message.messageId));
		if (decision.reason == SkipReason::ProtectedContent
			|| decision.reason == SkipReason::ViewOnce) {
			const auto before = target.skippedCount;
			RememberSkip(target, message.messageId, decision.reason);
			changed = changed || target.skippedCount != before;
			continue;
		}
		if (!decision.accept) {
			continue;
		}
		auto queued = 0;
		QueueAccepted(target, message, true, nowMs, queued);
		changed = changed || queued > 0;
	}
	return changed;
}

PageResult ApplyHistoryPage(
		RuleState &state,
		const std::vector<HistoryRow> &newestFirst,
		bool noMorePages) {
	auto result = PageResult();
	SyncTargets(state);
	if (newestFirst.empty()) {
		state.scanFinished = true;
		result.scanFinished = true;
		return result;
	}
	auto oldest = newestFirst.front().messageId;
	auto sawOlder = false;
	for (const auto &row : newestFirst) {
		oldest = std::min(oldest, row.messageId);
		if (PastStart(state.fields, row)) {
			sawOlder = true;
			continue;
		}
		const auto message = AsMessage(state.fields, row);
		for (auto &target : state.targets) {
			const auto decision = Decide(
				state.fields,
				message,
				AlreadyQueued(target, message.messageId));
			if (decision.reason == SkipReason::ProtectedContent
				|| decision.reason == SkipReason::ViewOnce) {
				const auto before = target.skippedCount;
				RememberSkip(target, message.messageId, decision.reason);
				result.skipped += int(target.skippedCount - before);
				continue;
			}
			if (!decision.accept) {
				continue;
			}
			QueueAccepted(target, message, false, 0, result.queued);
		}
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
	SyncTargets(state);
	if (!state.fields.enabled) {
		return step;
	}
	for (const auto &target : state.targets) {
		if (!target.inFlight.empty()) {
			return step;
		}
	}
	if (!state.scanFinished) {
		if (state.retryAtMs > nowMs) {
			step.kind = StepKind::Wait;
			step.waitMs = int(std::min<std::int64_t>(
				state.retryAtMs - nowMs,
				kMaxWaitMs));
			return step;
		}
		step.kind = StepKind::Scan;
		return step;
	}
	auto bestWait = std::int64_t(-1);
	for (auto index = 0; index < int(state.targets.size()); ++index) {
		auto &target = state.targets[index];
		if (target.pending.empty()) {
			continue;
		}
		const auto due = DueMs(target, state.fields);
		if (due > nowMs) {
			const auto wait = due - nowMs;
			if (bestWait < 0 || wait < bestWait) {
				bestWait = wait;
			}
			continue;
		}
		const auto &first = target.pending.front();
		auto count = std::size_t(1);
		if (first.groupedId) {
			while (count < target.pending.size()
				&& count < 10
				&& target.pending[count].groupedId == first.groupedId) {
				++count;
			}
		}
		step.kind = StepKind::Send;
		step.targetIndex = index;
		step.batch.mode = state.fields.sendMode;
		step.batch.ids.reserve(count);
		for (auto taken = std::size_t(0); taken < count; ++taken) {
			auto item = target.pending.front();
			target.pending.erase(target.pending.begin());
			target.handled.insert(item.messageId);
			step.batch.ids.push_back(item.messageId);
			target.inFlight.push_back(std::move(item));
		}
		return step;
	}
	if (bestWait >= 0) {
		step.kind = StepKind::Wait;
		step.waitMs = int(std::min<std::int64_t>(bestWait, kMaxWaitMs));
	}
	return step;
}

void UndoTake(RuleState &state, int targetIndex) {
	if (targetIndex < 0 || targetIndex >= int(state.targets.size())) {
		return;
	}
	auto &target = state.targets[targetIndex];
	for (auto &item : target.inFlight) {
		target.handled.erase(item.messageId);
		InsertPending(target, std::move(item));
	}
	target.inFlight.clear();
}

void CompleteSuccess(RuleState &state, int targetIndex, std::int64_t nowMs) {
	if (targetIndex < 0 || targetIndex >= int(state.targets.size())) {
		return;
	}
	auto &target = state.targets[targetIndex];
	const auto sentDate = target.inFlight.empty()
		? target.lastSentDate
		: target.inFlight.back().date;
	target.forwardedCount += std::int64_t(target.inFlight.size());
	target.inFlight.clear();
	if (nowMs > 0) {
		target.lastSentAtMs = nowMs;
	}
	target.lastSentDate = sentDate;
	target.retryAtMs = 0;
	if (target.lastError == "禁止转发" || target.lastError == "阅后即焚") {
		return;
	}
	target.lastError.clear();
}

void CompleteFlood(
		RuleState &state,
		int targetIndex,
		int waitSeconds,
		std::int64_t nowMs) {
	if (targetIndex < 0 || targetIndex >= int(state.targets.size())) {
		return;
	}
	auto &target = state.targets[targetIndex];
	target.retryAtMs = nowMs + std::int64_t(std::max(waitSeconds, 1)) * 1000;
	for (auto &item : target.inFlight) {
		item.live = false;
		InsertPending(target, std::move(item));
	}
	target.inFlight.clear();
}

void CompleteFailure(RuleState &state, int targetIndex, std::string error) {
	if (targetIndex < 0 || targetIndex >= int(state.targets.size())) {
		return;
	}
	auto &target = state.targets[targetIndex];
	target.skippedCount += std::int64_t(target.inFlight.size());
	target.inFlight.clear();
	target.lastError = std::move(error);
}

void ResetProgress(RuleState &state) {
	state.scanFinished = false;
	state.scanOffsetId = 0;
	state.lastError.clear();
	state.retryAtMs = 0;
	SyncTargets(state);
	for (auto &target : state.targets) {
		target.pending.clear();
		target.inFlight.clear();
		target.handled.clear();
		target.forwardedCount = 0;
		target.skippedCount = 0;
		target.lastError.clear();
		target.retryAtMs = 0;
		target.lastSentAtMs = 0;
		target.lastSentDate = 0;
	}
}

void ApplyFields(RuleState &state, const RuleFields &next) {
	const auto identityChanged = state.fields.sourcePeerId != next.sourcePeerId
		|| !SameSourceUser(state.fields, next);
	if (identityChanged) {
		state.fields = next;
		ResetProgress(state);
		return;
	}
	const auto previous = state.fields;
	const auto previousTargets = previous.targets.empty() && previous.targetPeerId
		? std::vector<TargetFields>{ LegacyTarget(previous) }
		: previous.targets;
	state.fields = next;
	MirrorTargets(state.fields);
	const auto added = TargetWasAdded(previousTargets, state.fields.targets);
	SyncTargets(state);
	if (StartsLater(previous, state.fields)
		|| previous.startMode != state.fields.startMode) {
		for (auto &target : state.targets) {
			std::erase_if(target.pending, [&](const PendingItem &item) {
				return BeforeBoundary(state.fields, item);
			});
		}
	}
	if (StartsEarlier(previous, state.fields) || added) {
		state.scanFinished = false;
		state.scanOffsetId = 0;
	}
	if (previous.intervalMode != state.fields.intervalMode
		|| previous.customIntervalSeconds != state.fields.customIntervalSeconds) {
		for (auto &target : state.targets) {
			target.retryAtMs = 0;
		}
	}
}

bool DropQueued(RuleState &state, std::uint64_t messageId) {
	auto removed = false;
	for (auto &target : state.targets) {
		const auto before = target.pending.size();
		std::erase_if(target.pending, [&](const PendingItem &item) {
			return item.messageId == messageId;
		});
		removed = removed || target.pending.size() != before;
	}
	return removed;
}

bool CaughtUp(const RuleState &state) {
	if (!state.fields.enabled || !state.scanFinished) {
		return false;
	}
	for (const auto &target : state.targets) {
		if (!target.pending.empty() || !target.inFlight.empty()) {
			return false;
		}
	}
	return !state.targets.empty();
}

std::string ProgressText(const RuleState &state) {
	auto forwarded = std::int64_t(0);
	auto skipped = std::int64_t(0);
	auto waiting = std::size_t(0);
	for (const auto &target : state.targets) {
		forwarded += target.forwardedCount;
		skipped += target.skippedCount;
		waiting += target.pending.size() + target.inFlight.size();
	}
	const auto count = std::to_string(forwarded);
	auto text = std::string();
	if (!state.fields.enabled) {
		text = "未开启";
	} else if (!state.scanFinished) {
		text = "正在读取历史，已转发 "
			+ count
			+ " 条，排队 "
			+ std::to_string(waiting)
			+ " 条";
	} else if (waiting) {
		text = "补转中，已转发 "
			+ count
			+ " 条，剩余 "
			+ std::to_string(waiting)
			+ " 条";
	} else {
		text = "已补完，已转发 " + count + " 条";
	}
	if (state.targets.size() > 1) {
		text += "，" + std::to_string(state.targets.size()) + " 个目标群";
	}
	if (skipped > 0) {
		text += "，跳过 " + std::to_string(skipped) + " 条";
	}
	if (!state.lastError.empty() && state.fields.enabled) {
		text += "（" + state.lastError + "）";
	}
	for (const auto &target : state.targets) {
		if (target.lastError.empty() || !state.fields.enabled) {
			continue;
		}
		const auto title = target.fields.title.empty()
			? std::to_string(target.fields.peerId)
			: target.fields.title;
		text += "（" + title + " " + target.lastError + "）";
	}
	return text;
}

} // namespace UserRelay
