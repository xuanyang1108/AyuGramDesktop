/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "ayu/features/inbox_summary/inbox_summary_rules.h"

#include <cstdlib>
#include <iostream>

namespace {

using Ayu::InboxSummary::Candidate;
using Ayu::InboxSummary::Classify;
using Ayu::InboxSummary::Kind;
using Ayu::InboxSummary::MentionKind;
using Ayu::InboxSummary::MentionPiece;
using Ayu::InboxSummary::MentionsAccount;

int g_failed = 0;

void Expect(bool condition, const char *name) {
	if (!condition) {
		std::cerr << "failed: " << name << '\n';
		++g_failed;
	}
}

Candidate Base() {
	return Candidate();
}

void TestClassify() {
	auto incoming = Base();
	incoming.oneToOne = true;
	Expect(Classify(incoming) == Kind::Private, "private incoming");

	auto outgoing = incoming;
	outgoing.outgoing = true;
	Expect(Classify(outgoing) == Kind::Skip, "private outgoing");

	auto service = incoming;
	service.service = true;
	Expect(Classify(service) == Kind::Skip, "private service");

	auto saved = incoming;
	saved.saved = true;
	saved.oneToOne = false;
	Expect(Classify(saved) == Kind::Skip, "saved messages");

	auto channel = Base();
	channel.channel = true;
	channel.mentionsAccount = true;
	Expect(Classify(channel) == Kind::Skip, "channel even if mentioned");

	auto monoforum = Base();
	monoforum.monoforum = true;
	monoforum.oneToOne = true;
	Expect(Classify(monoforum) == Kind::Skip, "monoforum");

	auto group = Base();
	group.group = true;
	Expect(Classify(group) == Kind::Skip, "group without mention");

	group.mentionsAccount = true;
	Expect(Classify(group) == Kind::Mention, "group mention");

	group.outgoing = true;
	Expect(Classify(group) == Kind::Skip, "own group mention");

	group.outgoing = false;
	group.service = true;
	Expect(Classify(group) == Kind::Skip, "group service mention");

	auto neither = Base();
	neither.mentionsAccount = true;
	Expect(Classify(neither) == Kind::Skip, "unknown peer");

	auto forum = Base();
	forum.forum = true;
	forum.group = true;
	Expect(Classify(forum) == Kind::Topic, "forum without mention");

	forum.mentionsAccount = true;
	Expect(Classify(forum) == Kind::Topic, "forum mention still a topic");

	auto botForum = Base();
	botForum.forum = true;
	botForum.oneToOne = true;
	Expect(Classify(botForum) == Kind::Topic, "bot forum");

	forum.outgoing = true;
	Expect(Classify(forum) == Kind::Skip, "own forum message");
}

void TestMentions() {
	const auto names = std::vector<std::string>{ "AccountA", "alias_a" };
	const auto selfId = std::uint64_t(42);
	const auto username = MentionPiece{
		.kind = MentionKind::Username,
		.username = "@accounta",
	};
	const auto otherName = MentionPiece{
		.kind = MentionKind::Username,
		.username = "someone",
	};
	const auto self = MentionPiece{
		.kind = MentionKind::UserId,
		.userId = selfId,
	};
	const auto otherId = MentionPiece{
		.kind = MentionKind::UserId,
		.userId = 7,
	};
	const auto bareAt = MentionPiece{
		.kind = MentionKind::Username,
		.username = "@",
	};
	Expect(
		MentionsAccount({ username }, names, selfId),
		"username case");
	Expect(
		MentionsAccount({ otherName, self }, names, selfId),
		"user id");
	Expect(
		!MentionsAccount({ otherName, otherId, bareAt }, names, selfId),
		"unrelated");
	Expect(
		MentionsAccount(
			{ MentionPiece{
				.kind = MentionKind::Username,
				.username = "alias_a",
			} },
			names,
			selfId),
		"extra username");
}

} // namespace

int main() {
	TestClassify();
	TestMentions();
	if (g_failed) {
		std::cerr << g_failed << " failed\n";
		return EXIT_FAILURE;
	}
	std::cout << "ok\n";
	return EXIT_SUCCESS;
}
