/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace Ayu::InboxSummary {

enum class Kind {
	Skip,
	Private,
	Mention,
	Topic,
};

struct Candidate {
	bool outgoing = false;
	bool service = false;
	bool saved = false;
	bool oneToOne = false;
	bool group = false;
	bool channel = false;
	bool monoforum = false;
	bool forum = false;
	bool mentionsAccount = false;
};

enum class MentionKind {
	Username,
	UserId,
};

struct MentionPiece {
	MentionKind kind = MentionKind::Username;
	std::string username;
	std::uint64_t userId = 0;
};

[[nodiscard]] Kind Classify(const Candidate &candidate);

[[nodiscard]] bool MentionsAccount(
	const std::vector<MentionPiece> &pieces,
	const std::vector<std::string> &usernames,
	std::uint64_t selfId);

} // namespace Ayu::InboxSummary
