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
	return fields;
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
	Expect(state.pending.size() == 2, "pending size");
	Expect(state.pending[0].messageId == 10, "oldest first");
	Expect(state.pending[1].messageId == 30, "newer second");

	const auto again = ApplyHistoryPage(state, page, false);
	Expect(again.queued == 0, "same page does not duplicate");
	Expect(state.pending.size() == 2, "pending unchanged");

	auto liveOld = Message(10, 7, 1'000);
	Expect(!EnqueueLive(state, liveOld, 5'000), "live duplicate of history");
	Expect(state.pending.size() == 2, "live did not append");

	auto liveNew = Message(40, 7, 1'400);
	Expect(EnqueueLive(state, liveNew, 5'000), "live during backfill queued");
	Expect(state.pending.back().messageId == 40, "live waits behind history");

	auto step = TakeStep(state, 5'000);
	Expect(step.kind == StepKind::Send, "send after scan");
	Expect(step.batch.ids.size() == 1 && step.batch.ids[0] == 10, "oldest sends first");
	Expect(step.batch.mode == SendMode::KeepForwardedFrom, "batch keeps mode");

	CompleteFlood(state, 3, 5'000);
	Expect(state.forwardedCount == 0, "flood does not count");
	Expect(state.pending.front().messageId == 10, "flood returns same message");
	auto duringWait = TakeStep(state, 5'100);
	Expect(duringWait.kind == StepKind::Wait, "wait out the flood");
	auto retried = TakeStep(state, state.retryAtMs);
	Expect(retried.batch.ids.size() == 1 && retried.batch.ids[0] == 10, "retry once");
	CompleteSuccess(state);
	Expect(state.forwardedCount == 1, "one success");

	auto second = TakeStep(state, 20'000);
	Expect(second.batch.ids.size() == 1 && second.batch.ids[0] == 30, "next history");
	CompleteSuccess(state);
	auto third = TakeStep(state, 20'000);
	Expect(third.batch.ids.size() == 1 && third.batch.ids[0] == 40, "live after history");
	CompleteSuccess(state);
	Expect(state.forwardedCount == 3, "history and live all sent");
	Expect(TakeStep(state, 20'000).kind == StepKind::Idle, "not sent twice");
	Expect(CaughtUp(state), "caught up");
	Expect(ProgressText(state).find("已补完") != std::string::npos, "progress done");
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
	Expect(state.skippedCount == 1, "protected counted");
	Expect(state.handled.contains(1), "protected handled");
	auto step = TakeStep(state, 10'000);
	Expect(step.kind == StepKind::Send, "album ready");
	Expect(step.batch.ids.size() == 2, "album is one batch");
	Expect(step.batch.mode == SendMode::HideForwardedFrom, "album uses hide mode");
	Expect(step.batch.ids[0] == 2 && step.batch.ids[1] == 3, "album order");
	CompleteFailure(state, "CHAT_FORWARDS_RESTRICTED");
	Expect(state.forwardedCount == 0, "failure is not forwarded");
	Expect(state.skippedCount == 3, "failure counted");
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
	CompleteSuccess(state);
	Expect(sent.batch.ids[0] == 30, "sent oldest");

	auto edited = state.fields;
	edited.startTime = 1'600;
	ApplyFields(state, edited);
	Expect(state.pending.size() == 1 && state.pending[0].messageId == 50, "later start drops unsent older rows");
	Expect(state.forwardedCount == 1, "already sent stays sent");
	Expect(state.handled.contains(30), "sent id remembered");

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
	Expect(state.pending.size() == 3, "gap and remaining rows are queued");
	Expect(state.pending[0].messageId == 15, "earlier message queued");
	Expect(state.pending[1].messageId == 40, "dropped row comes back once");
	Expect(state.forwardedCount == 1, "rescan does not resend");

	auto live = Message(60, 7, 3'000);
	live.groupedId = 77;
	EnqueueLive(state, live, 30'000);
	Expect(state.pending.front().messageId != 60, "history still first");
	while (state.pending.size() > 1) {
		auto next = TakeStep(state, 30'000);
		Expect(next.kind == StepKind::Send, "drain history before live");
		Expect(!next.batch.ids.empty() && next.batch.ids[0] != 60, "live stays last");
		CompleteSuccess(state);
	}
	auto waiting = TakeStep(state, 30'100);
	Expect(waiting.kind == StepKind::Wait, "fresh live message is held");
	auto released = TakeStep(state, 30'000 + kLiveHoldMs);
	Expect(
		released.kind == StepKind::Send && released.batch.ids[0] == 60,
		"live sends after hold");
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
	fields.targetIsForum = true;
	fields.targetTopicId = 0;
	Expect(!Validate(fields).empty(), "forum needs a topic");
	fields.targetTopicId = 1;
	Expect(Validate(fields).empty(), "general topic is an explicit choice");
	fields.targetPeerId = fields.sourcePeerId;
	Expect(!Validate(fields).empty(), "validate same peer");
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
	if (gFailures) {
		std::cerr << gFailures << " failed\n";
		return 1;
	}
	std::cout << "user relay logic tests passed\n";
	return 0;
}
