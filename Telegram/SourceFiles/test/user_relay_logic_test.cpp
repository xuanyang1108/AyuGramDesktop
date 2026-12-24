// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/user_relay/relay_logic.h"

#include <iostream>
#include <string>

namespace {
using namespace UserRelay;

int gFailures = 0;

void Expect(bool ok, const char *what) {
	if (ok) {
		return;
	}
	std::cerr << "FAIL " << what << '\n';
	++gFailures;
}

RuleFields BaseRule() {
	auto fields = RuleFields();
	fields.id = 1;
	fields.sourcePeerId = 100;
	fields.sourceUserId = 7;
	fields.targetPeerId = 200;
	fields.enabled = true;
	fields.startTime = 1'000;
	fields.sendMode = SendMode::KeepForwardedFrom;
	fields.targets.push_back(TargetFields{
		.peerId = 200,
		.topicId = 0,
		.isForum = false,
		.title = {},
		.topicTitle = {},
	});
	return fields;
}

TargetState &Only(RuleState &state) {
	Expect(!state.targets.empty(), "target exists");
	return state.targets.front();
}

MessageView Message(std::uint64_t id, std::uint64_t user, std::int64_t date) {
	auto message = MessageView();
	message.peerId = 100;
	message.fromUserId = user;
	message.date = date;
	message.messageId = id;
	return message;
}

HistoryRow Row(
		std::uint64_t id,
		std::uint64_t user,
		std::int64_t date,
		std::uint64_t grouped = 0) {
	auto row = HistoryRow();
	row.messageId = id;
	row.fromUserId = user;
	row.date = date;
	row.groupedId = grouped;
	return row;
}

void TestUserAndSource() {
	const auto fields = BaseRule();
	const auto other = Decide(fields, Message(1, 8, 1'000), false);
	Expect(!other.accept && other.reason == SkipReason::UserMismatch, "other user");
	const auto match = Decide(fields, Message(2, 7, 1'000), false);
	Expect(match.accept && match.sendMode == SendMode::KeepForwardedFrom, "matching user");

	auto byName = fields;
	byName.sourceUserId = 0;
	byName.sourceUsername = "@Alice";
	auto named = Message(3, 9, 1'500);
	named.fromUsername = "aLiCe";
	const auto nameHit = Decide(byName, named, false);
	Expect(nameHit.accept, "username case");
	named.fromUsername = "bob";
	Expect(
		Decide(byName, named, false).reason == SkipReason::UserMismatch,
		"other username");

	auto withId = byName;
	withId.sourceUserId = 7;
	named.fromUsername = "alice";
	named.fromUserId = 9;
	Expect(
		Decide(withId, named, false).reason == SkipReason::UserMismatch,
		"id wins over username");

	auto wrongChat = Message(4, 7, 1'500);
	wrongChat.peerId = 101;
	Expect(
		Decide(fields, wrongChat, false).reason == SkipReason::SourceMismatch,
		"source chat");
}

void TestStartTime() {
	const auto fields = BaseRule();
	Expect(Decide(fields, Message(1, 7, 1'000), false).accept, "start inclusive");
	Expect(
		Decide(fields, Message(2, 7, 999), false).reason == SkipReason::BeforeStart,
		"before start");
}

void TestLoopsAndRestrictions() {
	auto fields = BaseRule();
	fields.targetPeerId = fields.sourcePeerId;
	Expect(
		Decide(fields, Message(1, 7, 1'500), false).reason == SkipReason::SamePeer,
		"same peer");

	fields = BaseRule();
	auto own = Message(5, 7, 1'500);
	own.ownOutput = true;
	Expect(Decide(fields, own, false).reason == SkipReason::OwnOutput, "own output");

	auto again = Message(6, 7, 1'500);
	Expect(Decide(fields, again, true).reason == SkipReason::Duplicate, "duplicate");

	auto protectedMessage = Message(7, 7, 1'500);
	protectedMessage.noForwards = true;
	auto hidden = fields;
	hidden.sendMode = SendMode::HideForwardedFrom;
	const auto kept = Decide(fields, protectedMessage, false);
	const auto copied = Decide(hidden, protectedMessage, false);
	Expect(
		!kept.accept && kept.reason == SkipReason::ProtectedContent,
		"protected keep");
	Expect(
		!copied.accept && copied.reason == SkipReason::ProtectedContent,
		"protected copy");

	auto viewOnce = Message(8, 7, 1'500);
	viewOnce.viewOnce = true;
	Expect(
		Decide(hidden, viewOnce, false).reason == SkipReason::ViewOnce,
		"view once copy");
	Expect(
		Decide(fields, viewOnce, false).reason == SkipReason::ViewOnce,
		"view once keep");

	const auto hiddenOk = Decide(hidden, Message(9, 7, 1'500), false);
	Expect(
		hiddenOk.accept && hiddenOk.sendMode == SendMode::HideForwardedFrom,
		"hide mode accepted");
	const auto keepOk = Decide(fields, Message(10, 7, 1'500), false);
	Expect(
		keepOk.accept && keepOk.sendMode == SendMode::KeepForwardedFrom,
		"keep mode accepted");
}

void TestHistoryLiveAndProgress() {
	auto state = RuleState();
	state.fields = BaseRule();
	const auto page = std::vector<HistoryRow>{
		Row(30, 7, 1'300),
		Row(20, 8, 1'200),
		Row(10, 7, 1'000, 55),
		Row(9, 7, 999),
	};
	const auto applied = ApplyHistoryPage(state, page, false);
	Expect(applied.queued == 2, "history queued matching user");
	Expect(state.scanFinished, "scan stops at start");
	Expect(Only(state).pending.size() == 2, "pending size");
	Expect(Only(state).pending[0].messageId == 10, "oldest first");
	Expect(Only(state).pending[1].messageId == 30, "newer second");

	const auto again = ApplyHistoryPage(state, page, false);
	Expect(again.queued == 0, "same page does not duplicate");
	Expect(Only(state).pending.size() == 2, "pending unchanged");

	auto liveOld = Message(10, 7, 1'000);
	Expect(!EnqueueLive(state, liveOld, 5'000), "live duplicate of history");
	Expect(Only(state).pending.size() == 2, "live did not append");

	auto liveNew = Message(40, 7, 1'400);
	Expect(EnqueueLive(state, liveNew, 5'000), "live during backfill queued");
	Expect(Only(state).pending.back().messageId == 40, "live waits behind history");

	auto step = TakeStep(state, 5'000);
	Expect(step.kind == StepKind::Send, "send after scan");
	Expect(step.batch.ids.size() == 1 && step.batch.ids[0] == 10, "oldest sends first");
	Expect(step.batch.mode == SendMode::KeepForwardedFrom, "batch keeps mode");

	CompleteFlood(state, 0, 3, 5'000);
	Expect(Only(state).forwardedCount == 0, "flood does not count");
	Expect(Only(state).pending.front().messageId == 10, "flood returns same message");
	auto duringWait = TakeStep(state, 5'100);
	Expect(duringWait.kind == StepKind::Wait, "wait out the flood");
	auto retried = TakeStep(state, Only(state).retryAtMs);
	Expect(retried.batch.ids.size() == 1 && retried.batch.ids[0] == 10, "retry once");
	CompleteSuccess(state, 0, 0);
	Expect(Only(state).forwardedCount == 1, "one success");

	auto second = TakeStep(state, 20'000);
	Expect(second.batch.ids.size() == 1 && second.batch.ids[0] == 30, "next history");
	CompleteSuccess(state, 0, 0);
	auto third = TakeStep(state, 20'000);
	Expect(third.batch.ids.size() == 1 && third.batch.ids[0] == 40, "live after history");
	CompleteSuccess(state, 0, 0);
	Expect(Only(state).forwardedCount == 3, "history and live all sent");
	Expect(TakeStep(state, 20'000).kind == StepKind::Idle, "not sent twice");
	Expect(CaughtUp(state), "caught up");
	Expect(ProgressText(state).find("已补完，同步中") != std::string::npos, "progress done");
}

void TestAlbumAndProtectedSkip() {
	auto state = RuleState();
	state.fields = BaseRule();
	state.fields.sendMode = SendMode::HideForwardedFrom;
	auto rows = std::vector<HistoryRow>{
		Row(3, 7, 1'100, 9),
		Row(2, 7, 1'100, 9),
		Row(1, 7, 1'100),
	};
	rows[2].noForwards = true;
	ApplyHistoryPage(state, rows, true);
	Expect(Only(state).skippedCount == 1, "protected counted");
	Expect(Only(state).handled.contains(1), "protected handled");
	auto step = TakeStep(state, 10'000);
	Expect(step.kind == StepKind::Send, "album ready");
	Expect(step.batch.ids.size() == 2, "album is one batch");
	Expect(step.batch.mode == SendMode::HideForwardedFrom, "album uses hide mode");
	Expect(step.batch.ids[0] == 2 && step.batch.ids[1] == 3, "album order");
	CompleteFailure(state, 0, "CHAT_FORWARDS_RESTRICTED");
	Expect(Only(state).forwardedCount == 0, "failure is not forwarded");
	Expect(Only(state).skippedCount == 3, "failure counted");
	auto retry = TakeStep(state, 20'000);
	Expect(retry.kind == StepKind::Idle, "permanent failure is not retried");
}

void TestStartTimeEditAndLiveHold() {
	auto state = RuleState();
	state.fields = BaseRule();
	ApplyHistoryPage(state, {
		Row(50, 7, 2'000),
		Row(40, 7, 1'500),
		Row(30, 7, 1'200),
	}, true);
	auto sent = TakeStep(state, 10'000);
	CompleteSuccess(state, 0, 0);
	Expect(sent.batch.ids[0] == 30, "sent oldest");

	auto edited = state.fields;
	edited.startTime = 1'600;
	ApplyFields(state, edited);
	Expect(!state.scanFinished && state.scanOffsetId == 0, "changed start rescans");
	Expect(Only(state).pending.empty(), "changed start clears the old queue");
	Expect(Only(state).forwardedCount == 1, "already sent stays sent");
	Expect(Only(state).handled.contains(30), "sent id remembered");
	ApplyHistoryPage(state, {
		Row(50, 7, 2'000),
		Row(40, 7, 1'500),
		Row(30, 7, 1'200),
	}, true);
	Expect(Only(state).pending.size() == 1 && Only(state).pending[0].messageId == 50, "later start queues only newer rows");

	edited.startTime = 500;
	ApplyFields(state, edited);
	Expect(!state.scanFinished, "earlier start rescans");
	Expect(state.scanOffsetId == 0, "rescan from the top");
	ApplyHistoryPage(state, {
		Row(50, 7, 2'000),
		Row(40, 7, 1'500),
		Row(30, 7, 1'200),
		Row(15, 7, 800),
		Row(14, 7, 400),
	}, true);
	Expect(Only(state).pending.size() == 3, "gap and remaining rows are queued");
	Expect(Only(state).pending[0].messageId == 15, "earlier message queued");
	Expect(Only(state).pending[1].messageId == 40, "unsent row comes back once");
	Expect(Only(state).forwardedCount == 1, "rescan does not resend");

	auto live = Message(60, 7, 3'000);
	live.groupedId = 77;
	EnqueueLive(state, live, 30'000);
	Expect(Only(state).pending.front().messageId != 60, "history still first");
	while (Only(state).pending.size() > 1) {
		auto next = TakeStep(state, 30'000);
		Expect(next.kind == StepKind::Send, "drain history before live");
		Expect(!next.batch.ids.empty() && next.batch.ids[0] != 60, "live stays last");
		CompleteSuccess(state, 0, 0);
	}
	auto released = TakeStep(state, 30'000);
	Expect(
		released.kind == StepKind::Send && released.batch.ids[0] == 60,
		"live sends when the chosen interval is already due");
}

void TestPausedLiveQueue() {
	auto state = RuleState();
	state.fields = BaseRule();
	state.fields.enabled = false;
	Expect(!EnqueueLive(state, Message(1, 7, 1'500), 1'000), "off before scan");

	state.scanOffsetId = 80;
	Expect(EnqueueLive(state, Message(2, 7, 1'500), 1'000), "paused mid-scan queues");
	Expect(TakeStep(state, 2'000).kind == StepKind::Idle, "paused does not send");
	state.fields.enabled = true;
	auto step = TakeStep(state, 2'000);
	Expect(step.kind == StepKind::Scan, "unfinished scan still comes first");

	state.scanFinished = true;
	state.fields.enabled = false;
	Expect(EnqueueLive(state, Message(3, 7, 1'600), 3'000), "paused after scan queues");
	state.fields.enabled = true;
	auto resumed = TakeStep(state, 3'000 + kLiveHoldMs);
	Expect(
		resumed.kind == StepKind::Send && resumed.batch.ids[0] == 2,
		"older paused message sends first");
}

void TestDisabledAndValidation() {
	auto fields = BaseRule();
	fields.enabled = false;
	Expect(Decide(fields, Message(1, 7, 1'500), false).reason == SkipReason::Disabled, "disabled");
	fields.enabled = true;
	fields.targets[0].isForum = true;
	fields.targets[0].topicId = 0;
	Expect(!Validate(fields).empty(), "forum needs a topic");
	fields.targets[0].topicId = 1;
	Expect(Validate(fields).empty(), "general topic is an explicit choice");
	fields.targets[0].peerId = fields.sourcePeerId;
	Expect(!Validate(fields).empty(), "validate same peer");
}

void TestMessageLinks() {
	const auto pub = ParseMessageLink("https://t.me/TeaGroup/321");
	Expect(pub.ok && !pub.privateLink && pub.messageId == 321, "public link");
	Expect(NormalizeUsername(pub.username) == "teagroup", "public username");

	const auto preview = ParseMessageLink("https://t.me/s/TeaGroup/8?single");
	Expect(preview.ok && preview.messageId == 8, "preview link");

	const auto priv = ParseMessageLink("https://t.me/c/1234567890/55");
	Expect(priv.ok && priv.privateLink && priv.privateId == 1234567890 && priv.messageId == 55, "private link");

	const auto topic = ParseMessageLink("https://telegram.me/TeaGroup/99/321/");
	Expect(topic.ok && topic.topicId == 99 && topic.messageId == 321, "public topic link");

	const auto privTopic = ParseMessageLink("http://t.me/c/42/7/9");
	Expect(privTopic.ok && privTopic.privateId == 42 && privTopic.topicId == 7 && privTopic.messageId == 9, "private topic link");

	Expect(!ParseMessageLink("https://example.com/1").ok, "other host");
	Expect(!ParseMessageLink("https://t.me/TeaGroup").ok, "missing message");
	const auto group = ParseGroupLink("https://t.me/TeaGroup");
	Expect(group.ok && NormalizeUsername(group.username) == "teagroup", "group username link");
	const auto privateGroup = ParseGroupLink("https://t.me/c/99");
	Expect(privateGroup.ok && privateGroup.privateLink && privateGroup.privateId == 99, "private group link");
	const auto fromMessage = ParseGroupLink("https://t.me/TeaGroup/321");
	Expect(fromMessage.ok && NormalizeUsername(fromMessage.username) == "teagroup", "group from message link");

	auto fields = BaseRule();
	fields.sourceLinkUsername = "teagroup";
	fields.sourceLinkId = 1234567890;
	fields.startMode = StartMode::ByMessage;
	fields.startMessageLink = "https://t.me/Other/321";
	Expect(PrepareRule(fields).find("不是来源群") != std::string::npos, "wrong public group");
	fields.startMessageLink = "https://t.me/TeaGroup/321";
	Expect(PrepareRule(fields).empty(), "matching public group");
	Expect(fields.startMessageId == 321, "link stores message id");
	fields.startMessageLink = "https://t.me/c/99/5";
	Expect(!PrepareRule(fields).empty(), "wrong private group");
	fields.startMessageLink = "https://t.me/c/1234567890/55";
	Expect(PrepareRule(fields).empty(), "matching private group");

	fields.startMessageId = 20;
	fields.enabled = true;
	auto other = Message(20, 8, 5'000);
	Expect(Decide(fields, other, false).reason == SkipReason::UserMismatch, "anchor from someone else");
	auto next = Message(21, 7, 5'100);
	Expect(Decide(fields, next, false).accept, "next message by the user");
	auto itself = Message(20, 7, 4'900);
	Expect(Decide(fields, itself, false).accept, "anchor included when it is the user");
	auto older = Message(19, 7, 9'000);
	Expect(Decide(fields, older, false).reason == SkipReason::BeforeStart, "id before the anchor");

	auto state = RuleState();
	state.fields = fields;
	state.fields.startTime = 0;
	ApplyHistoryPage(state, {
		Row(30, 7, 100),
		Row(20, 8, 90),
		Row(19, 7, 80),
	}, false);
	Expect(state.scanFinished, "scan stops at the anchor");
	Expect(Only(state).pending.size() == 1 && Only(state).pending[0].messageId == 30, "only the user after the anchor");
}

void TestIntervals() {
	auto state = RuleState();
	state.fields = BaseRule();
	state.fields.intervalMode = IntervalMode::Original;
	state.fields.startTime = 1'000;
	ApplyHistoryPage(state, {
		Row(3, 7, 1'020),
		Row(2, 7, 1'005),
		Row(1, 7, 1'000),
	}, true);
	const auto firstAt = std::int64_t(10'000'000);
	auto first = TakeStep(state, firstAt);
	Expect(first.kind == StepKind::Send && first.batch.ids[0] == 1, "first message sends immediately");
	CompleteSuccess(state, 0, firstAt);
	auto early = TakeStep(state, firstAt + 4'000);
	Expect(early.kind == StepKind::Wait, "original gap is five seconds");
	auto second = TakeStep(state, firstAt + 5'000);
	Expect(second.kind == StepKind::Send && second.batch.ids[0] == 2, "second follows the original gap");
	CompleteSuccess(state, 0, firstAt + 5'000);
	auto thirdEarly = TakeStep(state, firstAt + 5'000 + 14'000);
	Expect(thirdEarly.kind == StepKind::Wait, "next original gap is fifteen seconds");
	auto third = TakeStep(state, firstAt + 5'000 + 15'000);
	Expect(third.kind == StepKind::Send && third.batch.ids[0] == 3, "third follows its own gap");

	auto custom = RuleState();
	custom.fields = BaseRule();
	custom.fields.intervalMode = IntervalMode::Custom;
	custom.fields.customIntervalSeconds = 2;
	ApplyHistoryPage(custom, {
		Row(2, 7, 9'000),
		Row(1, 7, 1'000),
	}, true);
	const auto customAt = std::int64_t(50'000);
	Expect(TakeStep(custom, customAt).batch.ids[0] == 1, "custom mode still sends the first now");
	CompleteSuccess(custom, 0, customAt);
	Expect(TakeStep(custom, customAt + 1'000).kind == StepKind::Wait, "custom gap");
	Expect(TakeStep(custom, customAt + 2'000).batch.ids[0] == 2, "custom gap elapsed");

	auto closed = RuleState();
	closed.fields = BaseRule();
	closed.fields.intervalMode = IntervalMode::Original;
	ApplyHistoryPage(closed, {
		Row(2, 7, 1'100),
		Row(1, 7, 1'000),
	}, true);
	Expect(TakeStep(closed, 1'000).batch.ids[0] == 1, "send before close");
	CompleteSuccess(closed, 0, 1'000);
	Expect(Only(closed).pending.size() == 1, "unsent message stays queued");
	auto resumed = TakeStep(closed, 1'000 + 200'000);
	Expect(resumed.kind == StepKind::Send && resumed.batch.ids[0] == 2, "overdue message is sent, not dropped");
}

void TestSeveralTargets() {
	auto state = RuleState();
	state.fields = BaseRule();
	state.fields.targets.push_back(TargetFields{
		.peerId = 300,
		.topicId = 0,
		.isForum = false,
		.title = "second",
		.topicTitle = {},
	});
	ApplyHistoryPage(state, { Row(5, 7, 1'500) }, true);
	Expect(state.targets.size() == 2, "two target states");
	Expect(state.targets[0].pending.size() == 1 && state.targets[1].pending.size() == 1, "both queues get the message");

	auto first = TakeStep(state, 10'000);
	Expect(first.targetIndex == 0 && first.batch.ids[0] == 5, "first target sends");
	CompleteFlood(state, 0, 30, 10'000);
	Expect(state.targets[0].pending.size() == 1, "flooded target keeps the message");
	Expect(state.targets[1].pending.size() == 1, "other target was not touched");
	auto second = TakeStep(state, 10'100);
	Expect(second.targetIndex == 1 && second.batch.ids[0] == 5, "other target sends during the flood");
	CompleteSuccess(state, 1, 10'100);
	Expect(state.targets[1].pending.empty(), "second target finished");
	Expect(state.targets[0].forwardedCount == 0, "flooded target did not count a success");
	auto blocked = TakeStep(state, 10'200);
	Expect(blocked.kind == StepKind::Wait, "flooded target is still waiting");
	auto retried = TakeStep(state, state.targets[0].retryAtMs);
	Expect(retried.targetIndex == 0 && retried.batch.ids[0] == 5, "flooded target retries the same message");
	CompleteFailure(state, 0, "CHAT_WRITE_FORBIDDEN");
	Expect(state.targets[0].pending.empty(), "failed target does not keep retrying");
	Expect(state.targets[1].forwardedCount == 1, "success on the other target stays");
	Expect(TakeStep(state, state.targets[0].retryAtMs + 1).kind == StepKind::Idle, "no duplicate send");

	auto edited = state.fields;
	edited.targets.pop_back();
	ApplyFields(state, edited);
	Expect(state.targets.size() == 1 && state.targets[0].fields.peerId == 200, "removed target drops its progress");

	state.targets[0].inFlight.push_back(PendingItem{
		.sourcePeerId = 100,
		.messageId = 9,
	});
	auto duringSend = state.fields;
	duringSend.intervalMode = IntervalMode::Custom;
	duringSend.customIntervalSeconds = 60;
	ApplyFields(state, duringSend);
	Expect(
		state.targets[0].inFlight.size() == 1
			&& state.targets[0].inFlight[0].messageId == 9,
		"saving during a forward keeps that forward");

	auto legacy = RuleState();
	legacy.fields = BaseRule();
	legacy.fields.targets.clear();
	legacy.fields.targetPeerId = 200;
	legacy.fields.targetTitle = "old";
	ApplyHistoryPage(legacy, { Row(4, 7, 1'200) }, true);
	Expect(legacy.targets.size() == 1 && legacy.targets[0].fields.peerId == 200, "old single target still queues");
	Expect(legacy.targets[0].pending.size() == 1 && legacy.targets[0].pending[0].messageId == 4, "legacy target receives the message");
	Expect(legacy.fields.targetTitle == "old", "legacy title stays on the first target");
}

RuleFields ChannelRule() {
	auto fields = BaseRule();
	fields.sourceUserId = 0;
	fields.sourceUsername.clear();
	fields.sources.push_back(SourceFields{
		.peerId = 100,
		.title = "news",
		.username = "newschannel",
		.linkId = 100,
		.broadcast = true,
	});
	fields.sourcePeerId = 100;
	return fields;
}

void TestBroadcastChannels() {
	auto channel = ChannelRule();
	Expect(Validate(channel).empty(), "channel-only rule needs no user");
	auto post = Message(4, 0, 1'500);
	Expect(Decide(channel, post, false).accept, "channel post without user id");
	auto signedPost = Message(5, 99, 1'500);
	Expect(Decide(channel, signedPost, false).accept, "signed channel post");

	auto mixed = ChannelRule();
	mixed.sources.push_back(SourceFields{
		.peerId = 101,
		.title = "group",
		.username = "group",
		.linkId = 101,
		.broadcast = false,
	});
	Expect(!Validate(mixed).empty(), "mixed sources still need a user");
	mixed.sourceUserId = 7;
	Expect(Validate(mixed).empty(), "mixed sources accept a user");
	auto groupHit = Message(6, 7, 1'500);
	groupHit.peerId = 101;
	Expect(Decide(mixed, groupHit, false).accept, "group still matches the user");
	auto groupMiss = Message(7, 8, 1'500);
	groupMiss.peerId = 101;
	Expect(
		Decide(mixed, groupMiss, false).reason == SkipReason::UserMismatch,
		"group still rejects other users");
	auto channelPost = Message(8, 0, 1'500);
	Expect(Decide(mixed, channelPost, false).accept, "mixed channel ignores user");

	auto hidden = channel;
	hidden.sendMode = SendMode::HideForwardedFrom;
	auto protectedPost = Message(9, 0, 1'500);
	protectedPost.noForwards = true;
	Expect(
		Decide(hidden, protectedPost, false).reason == SkipReason::ProtectedContent,
		"protected channel is not copied");

	auto state = RuleState();
	state.fields = channel;
	auto row = Row(11, 0, 1'500);
	const auto applied = ApplyHistoryPage(state, { row }, true);
	Expect(applied.queued == 1, "channel history queues the post");
	auto live = Message(12, 0, 1'600);
	Expect(EnqueueLive(state, live, 2'000), "channel live post queues");

	auto skips = RuleState();
	skips.fields = channel;
	auto blocked = Row(13, 0, 1'500);
	blocked.noForwards = true;
	const auto skipped = ApplyHistoryPage(skips, { blocked }, true);
	Expect(skipped.skipped == 1 && skipped.skips.size() == 1, "protected skip is recorded");
	Expect(skipped.skips.front().reason == SkipReason::ProtectedContent, "skip reason");

	auto linked = channel;
	linked.startMode = StartMode::ByMessage;
	linked.startMessageLink = "https://t.me/newschannel/321";
	Expect(PrepareRule(linked).empty(), "channel message link");
	Expect(linked.startMessageId == 321, "channel link stores message id");
	auto before = Message(320, 0, 9'000);
	Expect(
		Decide(linked, before, false).reason == SkipReason::BeforeStart,
		"channel link start");
	auto at = Message(321, 0, 1);
	Expect(Decide(linked, at, false).accept, "channel anchor included");

	const auto atName = ParseGroupLink("@NewsChannel");
	Expect(atName.ok && NormalizeUsername(atName.username) == "newschannel", "at username");
	const auto bare = ParseGroupLink("NewsChannel");
	Expect(bare.ok && NormalizeUsername(bare.username) == "newschannel", "bare username");
	const auto id = ParseGroupLink("123456");
	Expect(id.ok && id.privateLink && id.privateId == 123456, "numeric id");
	const auto botId = ParseGroupLink("-100123456");
	Expect(botId.ok && botId.privateId == 123456, "bot api channel id");
	const auto invite = ParseGroupLink("https://t.me/+AbC_d-1");
	Expect(invite.ok && invite.invite && invite.inviteHash == "AbC_d-1", "invite link");
	const auto join = ParseGroupLink("https://t.me/joinchat/AbC_d-1");
	Expect(join.ok && join.invite && join.inviteHash == "AbC_d-1", "joinchat link");
}

void TestRecordsCsv() {
	Expect(EscapeCsv("plain") == "plain", "plain csv");
	Expect(EscapeCsv("a,b") == "\"a,b\"", "comma csv");
	Expect(EscapeCsv("say \"hi\"") == "\"say \"\"hi\"\"\"", "quote csv");
	Expect(EscapeCsv("a\nb") == "\"a\nb\"", "newline csv");
	Expect(
		FormatBeijingTime(1'700'000'000) == "2023-11-15 06:13:20",
		"beijing time");
	Expect(
		RecordsCsvHeader().find("转发时间") == 0,
		"chinese header");
	Expect(
		MakeMessageLink("NewsChannel", 0, 9) == "https://t.me/newschannel/9",
		"public message link");
	Expect(
		MakeMessageLink("", 55, 9) == "https://t.me/c/55/9",
		"private message link");
	const auto line = FormatRecordCsv(RecordFields{
		.time = "2023-11-15 06:13:20",
		.account = "me / 1",
		.source = "频道,一",
		.sender = "频道,一",
		.target = "目标",
		.content = "[图片]",
		.sourceLink = "https://t.me/c/55/9",
		.targetLink = {},
		.status = "已转发",
	});
	Expect(line.find("\"频道,一\"") != std::string::npos, "record escapes comma");
}

} // namespace

int main() {
	TestUserAndSource();
	TestStartTime();
	TestLoopsAndRestrictions();
	TestHistoryLiveAndProgress();
	TestAlbumAndProtectedSkip();
	TestStartTimeEditAndLiveHold();
	TestPausedLiveQueue();
	TestDisabledAndValidation();
	TestMessageLinks();
	TestIntervals();
	TestSeveralTargets();
	TestBroadcastChannels();
	TestRecordsCsv();
	if (gFailures) {
		std::cerr << gFailures << " failed\n";
		return 1;
	}
	std::cout << "user relay logic tests passed\n";
	return 0;
}
