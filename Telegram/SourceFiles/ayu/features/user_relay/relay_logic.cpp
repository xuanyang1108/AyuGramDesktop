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

[[nodiscard]] std::uint64_t SeenKey(
		std::uint64_t sourcePeerId,
		std::uint64_t messageId) {
	return sourcePeerId ^ (messageId * 0x9E3779B97F4A7C15ULL);
}

void MarkSeen(TargetState &target, std::uint64_t sourcePeerId, std::uint64_t messageId) {
	target.handled.insert(messageId);
	if (sourcePeerId) {
		target.handledSources.insert(SeenKey(sourcePeerId, messageId));
	}
}

bool RememberSkip(
		TargetState &target,
		std::uint64_t sourcePeerId,
		std::uint64_t messageId,
		SkipReason reason) {
	if (sourcePeerId
		&& target.handledSources.contains(SeenKey(sourcePeerId, messageId))) {
		return false;
	}
	if (!sourcePeerId && IsHandled(target, messageId)) {
		return false;
	}
	MarkSeen(target, sourcePeerId, messageId);
	++target.skippedCount;
	if (reason == SkipReason::ProtectedContent) {
		target.lastError = "禁止转发";
	} else if (reason == SkipReason::ViewOnce) {
		target.lastError = "阅后即焚";
	}
	return true;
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
	if (AlreadyQueued(target, message.peerId, message.messageId)) {
		return;
	}
	InsertPending(target, PendingItem{
		.sourcePeerId = message.peerId,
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
	if (target.lastSentAtMs
		&& !target.pending.empty()
		&& !target.pending.front().live) {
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
	return fields.startTime && item.date < fields.startTime;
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

[[nodiscard]] bool Digits(const std::string &text, std::uint64_t &value);
[[nodiscard]] std::string TrimCopy(std::string text);

[[nodiscard]] bool LooksLikeUsername(const std::string &text) {
	if (text.size() < 4) {
		return false;
	}
	for (const auto ch : text) {
		const auto ok = (ch >= '0' && ch <= '9')
			|| (ch >= 'A' && ch <= 'Z')
			|| (ch >= 'a' && ch <= 'z')
			|| ch == '_';
		if (!ok) {
			return false;
		}
	}
	return true;
}

[[nodiscard]] bool InviteHash(const std::string &text, std::string &hash) {
	if (text.size() < 2) {
		return false;
	}
	for (const auto ch : text) {
		const auto ok = (ch >= '0' && ch <= '9')
			|| (ch >= 'A' && ch <= 'Z')
			|| (ch >= 'a' && ch <= 'z')
			|| ch == '_'
			|| ch == '-'
			|| ch == '.';
		if (!ok) {
			return false;
		}
	}
	hash = text;
	return true;
}

[[nodiscard]] bool ParseBarePeer(
		std::string text,
		ParsedGroupLink &parsed) {
	text = TrimCopy(std::move(text));
	if (text.size() > 4
		&& text[0] == '-'
		&& text[1] == '1'
		&& text[2] == '0'
		&& text[3] == '0') {
		text.erase(0, 4);
	}
	if (!Digits(text, parsed.privateId)) {
		return false;
	}
	parsed.privateLink = true;
	parsed.ok = true;
	return true;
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

ParsedGroupLink ParseGroupLink(std::string text) {
	const auto asMessage = ParseMessageLink(text);
	if (asMessage.ok) {
		return ParsedGroupLink{
			.ok = true,
			.privateLink = asMessage.privateLink,
			.username = asMessage.username,
			.privateId = asMessage.privateId,
		};
	}
	auto parsed = ParsedGroupLink();
	text = TrimCopy(std::move(text));
	const auto query = text.find('?');
	if (query != std::string::npos) {
		text.resize(query);
	}
	if (text.empty()) {
		return parsed;
	}
	if (ParseBarePeer(text, parsed)) {
		return parsed;
	}
	if (text.front() == '@') {
		parsed.username = text.substr(1);
		parsed.ok = LooksLikeUsername(NormalizeUsername(parsed.username));
		return parsed;
	}
	if (text.front() == '+') {
		parsed.invite = InviteHash(text.substr(1), parsed.inviteHash);
		parsed.ok = parsed.invite;
		return parsed;
	}
	auto lower = text;
	std::transform(
		lower.begin(),
		lower.end(),
		lower.begin(),
		[](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
	const auto tme = lower.find("t.me/");
	const auto telegram = lower.find("telegram.me/");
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
		if (LooksLikeUsername(text)) {
			parsed.username = text;
			parsed.ok = true;
		} else if (NormalizeUsername(text).rfind("joinchat/", 0) == 0) {
			parsed.invite = InviteHash(text.substr(9), parsed.inviteHash);
			parsed.ok = parsed.invite;
		}
		return parsed;
	}
	auto path = text.substr(host + hostLength);
	auto parts = std::vector<std::string>();
	auto current = std::string();
	for (const auto ch : path) {
		if (ch == '/') {
			if (!current.empty()) {
				parts.push_back(std::move(current));
				current.clear();
			}
		} else {
			current.push_back(ch);
		}
	}
	if (!current.empty()) {
		parts.push_back(std::move(current));
	}
	if (!parts.empty() && NormalizeUsername(parts.front()) == "s") {
		parts.erase(parts.begin());
	}
	if (parts.empty()) {
		return parsed;
	}
	if (!parts.front().empty() && parts.front().front() == '+') {
		parsed.invite = InviteHash(parts.front().substr(1), parsed.inviteHash);
		parsed.ok = parsed.invite;
		return parsed;
	}
	if (NormalizeUsername(parts.front()) == "joinchat") {
		if (parts.size() < 2) {
			return parsed;
		}
		parsed.invite = InviteHash(parts[1], parsed.inviteHash);
		parsed.ok = parsed.invite;
		return parsed;
	}
	if (NormalizeUsername(parts.front()) == "c") {
		if (parts.size() < 2 || !Digits(parts[1], parsed.privateId)) {
			return parsed;
		}
		parsed.privateLink = true;
		parsed.ok = true;
		return parsed;
	}
	parsed.username = parts.front();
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

void MirrorSources(RuleFields &fields) {
	if (fields.sources.empty() && fields.sourcePeerId) {
		fields.sources.push_back(SourceFields{
			.peerId = fields.sourcePeerId,
			.title = fields.sourceTitle,
			.username = fields.sourceLinkUsername,
			.linkId = fields.sourceLinkId,
		});
	}
	if (fields.sources.empty()) {
		fields.sourcePeerId = 0;
		fields.sourceTitle.clear();
		return;
	}
	const auto &first = fields.sources.front();
	fields.sourcePeerId = first.peerId;
	if (!first.title.empty()) {
		fields.sourceTitle = first.title;
	}
	if (!first.username.empty()) {
		fields.sourceLinkUsername = first.username;
	}
	if (first.linkId) {
		fields.sourceLinkId = first.linkId;
	}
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
	for (auto &source : fields.sources) {
		source.username = NormalizeUsername(source.username);
	}
	MirrorSources(fields);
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
		auto matched = std::uint64_t(0);
		for (const auto &source : fields.sources) {
			if (parsed.privateLink) {
				if (source.linkId && source.linkId == parsed.privateId) {
					matched = source.peerId;
				}
			} else if (!source.username.empty()
				&& source.username == NormalizeUsername(parsed.username)) {
				matched = source.peerId;
			}
		}
		if (!matched) {
			return "这条链接不是来源群/频道里的消息";
		}
		fields.startSourcePeerId = matched;
	}
	if (fields.intervalMode == IntervalMode::Custom
		&& fields.customIntervalSeconds <= 0) {
		return "请填写时间间隔的秒数";
	}
	MirrorSources(fields);
	MirrorTargets(fields);
	return Validate(fields);
}

std::string Validate(const RuleFields &fields) {
	if (fields.sources.empty() && !fields.sourcePeerId) {
		return "请添加来源群/频道";
	}
	if (fields.targets.empty()) {
		return "请选择目标群";
	}
	if (NeedsSourceUser(fields)
		&& !fields.sourceUserId
		&& NormalizeUsername(fields.sourceUsername).empty()) {
		return "请指定要转发的用户";
	}
	auto seen = std::vector<TargetFields>();
	for (const auto &target : fields.targets) {
		if (!target.peerId) {
			return "请选择目标群";
		}
		if (target.peerId == fields.sourcePeerId) {
			return "来源群/频道和目标群不能是同一个";
		}
		for (const auto &source : fields.sources) {
			if (source.peerId && source.peerId == target.peerId) {
				return "来源群/频道和目标群不能是同一个";
			}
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
	for (const auto &source : fields.sources) {
		for (const auto &target : fields.targets) {
			if (source.peerId && source.peerId == target.peerId) {
				return rejected(SkipReason::SamePeer);
			}
		}
	}
	for (const auto &target : fields.targets) {
		if (fields.sourcePeerId && fields.sourcePeerId == target.peerId) {
			return rejected(SkipReason::SamePeer);
		}
	}
	if (!fields.enabled) {
		return rejected(SkipReason::Disabled);
	}
	const auto listedSource = [&] {
		if (fields.sources.empty()) {
			return message.peerId == fields.sourcePeerId;
		}
		for (const auto &source : fields.sources) {
			if (source.peerId == message.peerId) {
				return true;
			}
		}
		return false;
	}();
	if (!listedSource) {
		return rejected(SkipReason::SourceMismatch);
	}
	if (message.ownOutput) {
		return rejected(SkipReason::OwnOutput);
	}
	if (!SourceIsBroadcast(fields, message.peerId)) {
		const auto username = NormalizeUsername(message.fromUsername);
		const auto wanted = NormalizeUsername(fields.sourceUsername);
		const auto userOk = fields.sourceUserId
			? (message.fromUserId == fields.sourceUserId)
			: (!wanted.empty() && username == wanted);
		if (!userOk) {
			return rejected(SkipReason::UserMismatch);
		}
	}
	const auto boundToMessage = fields.startMode == StartMode::ByMessage
		&& (!fields.startSourcePeerId
			|| message.peerId == fields.startSourcePeerId
			|| fields.sources.size() <= 1);
	if (boundToMessage) {
		if (!fields.startMessageId || message.messageId < fields.startMessageId) {
			return rejected(SkipReason::BeforeStart);
		}
	} else if (fields.startTime && message.date < fields.startTime) {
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

bool AlreadyQueued(
		const TargetState &target,
		std::uint64_t sourcePeerId,
		std::uint64_t messageId) {
	const auto same = [&](const PendingItem &item) {
		if (item.messageId != messageId) {
			return false;
		}
		if (!sourcePeerId || !item.sourcePeerId) {
			return true;
		}
		return item.sourcePeerId == sourcePeerId;
	};
	if (std::ranges::any_of(target.pending, same)
		|| std::ranges::any_of(target.inFlight, same)) {
		return true;
	}
	if (sourcePeerId && target.handledSources.contains(SeenKey(sourcePeerId, messageId))) {
		return true;
	}
	if (!sourcePeerId && IsHandled(target, messageId)) {
		return true;
	}
	return IsHandled(target, messageId) && target.handledSources.empty();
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
		std::int64_t nowMs,
		std::vector<SkipEvent> *skips) {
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
	auto targetIndex = 0;
	for (auto &target : state.targets) {
		const auto decision = Decide(
			fields,
			message,
			AlreadyQueued(target, message.peerId, message.messageId));
		if (decision.reason == SkipReason::ProtectedContent
			|| decision.reason == SkipReason::ViewOnce) {
			if (RememberSkip(
					target,
					message.peerId,
					message.messageId,
					decision.reason)) {
				changed = true;
				if (skips) {
					skips->push_back(SkipEvent{
						.sourcePeerId = message.peerId,
						.messageId = message.messageId,
						.targetIndex = targetIndex,
						.reason = decision.reason,
					});
				}
			}
			++targetIndex;
			continue;
		}
		if (!decision.accept) {
			++targetIndex;
			continue;
		}
		auto queued = 0;
		QueueAccepted(target, message, true, nowMs, queued);
		changed = changed || queued > 0;
		++targetIndex;
	}
	return changed;
}

void SyncSources(RuleState &state) {
	MirrorSources(state.fields);
	auto next = std::vector<SourceState>();
	next.reserve(state.fields.sources.size());
	for (const auto &wanted : state.fields.sources) {
		auto found = false;
		for (auto &existing : state.sources) {
			if (existing.fields.peerId != wanted.peerId) {
				continue;
			}
			existing.fields = wanted;
			next.push_back(std::move(existing));
			found = true;
			break;
		}
		if (!found) {
			auto created = SourceState();
			created.fields = wanted;
			next.push_back(std::move(created));
		}
	}
	state.sources = std::move(next);
}

PageResult ApplyHistoryPage(
		RuleState &state,
		int sourceIndex,
		const std::vector<HistoryRow> &newestFirst,
		bool noMorePages) {
	auto result = PageResult();
	SyncSources(state);
	SyncTargets(state);
	if (state.sources.empty()) {
		state.scanFinished = true;
		result.scanFinished = true;
		return result;
	}
	if (sourceIndex < 0 || sourceIndex >= int(state.sources.size())) {
		sourceIndex = 0;
	}
	auto &source = state.sources[sourceIndex];
	const auto boundToMessage = state.fields.startMode == StartMode::ByMessage
		&& (state.fields.startSourcePeerId == 0
			|| state.fields.startSourcePeerId == source.fields.peerId
			|| state.sources.size() <= 1);
	if (newestFirst.empty()) {
		source.scanFinished = true;
		state.scanFinished = std::ranges::all_of(
			state.sources,
			[](const SourceState &item) { return item.scanFinished; });
		result.scanFinished = state.scanFinished;
		return result;
	}
	auto oldest = newestFirst.front().messageId;
	auto sawOlder = false;
	for (const auto &row : newestFirst) {
		oldest = std::min(oldest, row.messageId);
		const auto olderThanStart = boundToMessage
			? (state.fields.startMode == StartMode::ByMessage
				? (state.fields.startMessageId
					&& row.messageId < state.fields.startMessageId)
				: row.date < state.fields.startTime)
			: (state.fields.startTime && row.date < state.fields.startTime);
		if (olderThanStart) {
			sawOlder = true;
			continue;
		}
		auto message = AsMessage(state.fields, row);
		message.peerId = source.fields.peerId;
		auto targetIndex = 0;
		for (auto &target : state.targets) {
			const auto decision = Decide(
				state.fields,
				message,
				AlreadyQueued(target, message.peerId, message.messageId));
			if (decision.reason == SkipReason::ProtectedContent
				|| decision.reason == SkipReason::ViewOnce) {
				if (RememberSkip(
						target,
						message.peerId,
						message.messageId,
						decision.reason)) {
					++result.skipped;
					result.skips.push_back(SkipEvent{
						.sourcePeerId = message.peerId,
						.messageId = message.messageId,
						.targetIndex = targetIndex,
						.reason = decision.reason,
					});
				}
				++targetIndex;
				continue;
			}
			if (!decision.accept) {
				++targetIndex;
				continue;
			}
			QueueAccepted(target, message, false, 0, result.queued);
			++targetIndex;
		}
	}
	if (source.scanOffsetId && oldest >= source.scanOffsetId) {
		sawOlder = true;
		noMorePages = true;
	}
	source.scanOffsetId = oldest;
	state.scanOffsetId = oldest;
	if (sawOlder || noMorePages) {
		source.scanFinished = true;
	}
	state.scanFinished = std::ranges::all_of(
		state.sources,
		[](const SourceState &item) { return item.scanFinished; });
	result.scanFinished = state.scanFinished;
	return result;
}

PageResult ApplyHistoryPage(
		RuleState &state,
		const std::vector<HistoryRow> &newestFirst,
		bool noMorePages) {
	return ApplyHistoryPage(state, 0, newestFirst, noMorePages);
}

Step TakeStep(RuleState &state, std::int64_t nowMs) {
	auto step = Step();
	SyncSources(state);
	SyncTargets(state);
	if (!state.fields.enabled) {
		return step;
	}
	for (const auto &target : state.targets) {
		if (!target.inFlight.empty()) {
			return step;
		}
	}
	if (state.fields.startMode == StartMode::Sync) {
		state.scanFinished = true;
		for (auto &source : state.sources) {
			source.scanFinished = true;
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
		for (auto index = 0; index < int(state.sources.size()); ++index) {
			if (state.sources[index].scanFinished) {
				continue;
			}
			step.kind = StepKind::Scan;
			step.sourceIndex = index;
			step.sourcePeerId = state.sources[index].fields.peerId;
			return step;
		}
		state.scanFinished = true;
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
				&& target.pending[count].groupedId == first.groupedId
			&& target.pending[count].sourcePeerId == first.sourcePeerId) {
				++count;
			}
		}
		step.kind = StepKind::Send;
		step.sourcePeerId = first.sourcePeerId;
		step.targetIndex = index;
		step.batch.mode = state.fields.sendMode;
		step.batch.ids.reserve(count);
		for (auto taken = std::size_t(0); taken < count; ++taken) {
			auto item = target.pending.front();
			target.pending.erase(target.pending.begin());
			MarkSeen(target, item.sourcePeerId, item.messageId);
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
		if (item.sourcePeerId) {
			target.handledSources.erase(SeenKey(item.sourcePeerId, item.messageId));
		}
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
	SyncSources(state);
	for (auto &source : state.sources) {
		source.scanFinished = false;
		source.scanOffsetId = 0;
	}
	SyncTargets(state);
	for (auto &target : state.targets) {
		target.pending.clear();
		target.inFlight.clear();
		target.handled.clear();
		target.handledSources.clear();
		target.forwardedCount = 0;
		target.skippedCount = 0;
		target.lastError.clear();
		target.retryAtMs = 0;
		target.lastSentAtMs = 0;
		target.lastSentDate = 0;
	}
}

void MarkSyncReady(RuleState &state) {
	if (state.fields.startMode != StartMode::Sync) {
		return;
	}
	state.scanFinished = true;
	state.scanOffsetId = 0;
	for (auto &source : state.sources) {
		source.scanFinished = true;
		source.scanOffsetId = 0;
	}
}

void ApplyFields(RuleState &state, const RuleFields &next) {
	const auto startChanged = state.fields.startMode != next.startMode
		|| state.fields.startTime != next.startTime
		|| state.fields.startMessageId != next.startMessageId
		|| state.fields.startMessageLink != next.startMessageLink;
	const auto identityChanged = state.fields.sourcePeerId != next.sourcePeerId
		|| !SameSourceUser(state.fields, next);
	if (identityChanged) {
		state.fields = next;
		ResetProgress(state);
		MarkSyncReady(state);
		return;
	}
	if (startChanged) {
		state.fields = next;
		MirrorSources(state.fields);
		MirrorTargets(state.fields);
		state.scanFinished = false;
		state.scanOffsetId = 0;
		state.lastError.clear();
		state.retryAtMs = 0;
		SyncSources(state);
		for (auto &source : state.sources) {
			source.scanFinished = false;
			source.scanOffsetId = 0;
		}
		SyncTargets(state);
		for (auto &target : state.targets) {
			target.pending.clear();
			target.retryAtMs = 0;
		}
		MarkSyncReady(state);
		return;
	}
	auto previous = state.fields;
	MirrorSources(previous);
	const auto previousTargets = previous.targets.empty() && previous.targetPeerId
		? std::vector<TargetFields>{ LegacyTarget(previous) }
		: previous.targets;
	state.fields = next;
	MirrorSources(state.fields);
	MirrorTargets(state.fields);
	const auto sourcesAdded = state.fields.sources.size() > previous.sources.size();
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
	SyncSources(state);
	if (StartsEarlier(previous, state.fields) || added || sourcesAdded) {
		for (auto &source : state.sources) {
			source.scanFinished = false;
			source.scanOffsetId = 0;
		}
		state.scanFinished = false;
		state.scanOffsetId = 0;
	}
	if (previous.intervalMode != state.fields.intervalMode
		|| previous.customIntervalSeconds != state.fields.customIntervalSeconds) {
		for (auto &target : state.targets) {
			target.retryAtMs = 0;
		}
	}
	MarkSyncReady(state);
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
	const auto counts = "已转发 "
		+ count
		+ " 条，跳过 "
		+ std::to_string(skipped)
		+ " 条";
	if (!state.fields.enabled) {
		text = "已保存，尚未开启 · 打开右上角开关即开始转发";
	} else if (state.fields.startMode == StartMode::Sync) {
		text = "当前模式：同步转发 · 运行中（" + counts + "）";
	} else {
		auto start = std::string();
		if (state.fields.startMode == StartMode::ByMessage) {
			start = state.fields.startMessageLink.empty()
				? ("#" + std::to_string(state.fields.startMessageId))
				: state.fields.startMessageLink;
		} else {
			start = FormatBeijingTime(state.fields.startTime) + "（北京时间）";
		}
		text = "当前起点："
			+ start
			+ " · "
			+ ((!state.scanFinished || waiting) ? "补发中" : "已补完，同步中")
			+ "（"
			+ counts
			+ "）";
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

bool SourceIsBroadcast(const RuleFields &fields, std::uint64_t peerId) {
	if (fields.sources.empty()) {
		return false;
	}
	for (const auto &source : fields.sources) {
		if (source.peerId == peerId) {
			return source.broadcast;
		}
	}
	return false;
}

bool NeedsSourceUser(const RuleFields &fields) {
	if (fields.sources.empty()) {
		return true;
	}
	for (const auto &source : fields.sources) {
		if (!source.broadcast) {
			return true;
		}
	}
	return false;
}

std::string EscapeCsv(std::string text) {
	const auto quote = text.find_first_of(",\"\r\n") != std::string::npos;
	if (!quote) {
		return text;
	}
	auto escaped = std::string("\"");
	for (const auto ch : text) {
		if (ch == '"') {
			escaped += "\"\"";
		} else {
			escaped.push_back(ch);
		}
	}
	escaped.push_back('"');
	return escaped;
}

std::string FormatBeijingTime(std::int64_t unixSeconds) {
	auto seconds = unixSeconds + 8 * 3600;
	if (seconds < 0) {
		seconds = 0;
	}
	const auto days = seconds / 86400;
	auto remain = seconds % 86400;
	const auto hour = int(remain / 3600);
	remain %= 3600;
	const auto minute = int(remain / 60);
	const auto second = int(remain % 60);
	auto z = days + 719468;
	const auto era = (z >= 0 ? z : z - 146096) / 146097;
	const auto doe = std::uint64_t(z - era * 146097);
	const auto yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
	auto year = int(yoe) + int(era) * 400;
	const auto doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
	const auto mp = (5 * doy + 2) / 153;
	const auto day = int(doy - (153 * mp + 2) / 5 + 1);
	const auto month = int(mp + (mp < 10 ? 3 : -9));
	year += (month <= 2);
	const auto pad = [](int value, int width) {
		auto text = std::to_string(value);
		while (int(text.size()) < width) {
			text.insert(text.begin(), '0');
		}
		return text;
	};
	return pad(year, 4)
		+ "-"
		+ pad(month, 2)
		+ "-"
		+ pad(day, 2)
		+ " "
		+ pad(hour, 2)
		+ ":"
		+ pad(minute, 2)
		+ ":"
		+ pad(second, 2);
}

std::string RecordsCsvHeader() {
	return "转发时间,执行账号,来源群/频道,发件人,目标群,转发内容,原消息链接,转发后链接,状态";
}

std::string FormatRecordCsv(const RecordFields &fields) {
	return EscapeCsv(fields.time)
		+ ","
		+ EscapeCsv(fields.account)
		+ ","
		+ EscapeCsv(fields.source)
		+ ","
		+ EscapeCsv(fields.sender)
		+ ","
		+ EscapeCsv(fields.target)
		+ ","
		+ EscapeCsv(fields.content)
		+ ","
		+ EscapeCsv(fields.sourceLink)
		+ ","
		+ EscapeCsv(fields.targetLink)
		+ ","
		+ EscapeCsv(fields.status);
}

std::string MakeMessageLink(
		const std::string &username,
		std::uint64_t linkId,
		std::uint64_t messageId) {
	if (!messageId) {
		return {};
	}
	const auto name = NormalizeUsername(username);
	if (!name.empty()) {
		return "https://t.me/" + name + "/" + std::to_string(messageId);
	}
	if (linkId) {
		return "https://t.me/c/"
			+ std::to_string(linkId)
			+ "/"
			+ std::to_string(messageId);
	}
	return {};
}

} // namespace UserRelay
