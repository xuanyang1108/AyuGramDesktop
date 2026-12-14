/*
This file is part of Telegram Desktop,
the official desktop application for the Telegram messaging service.

For license and copyright information please follow this link:
https://github.com/telegramdesktop/tdesktop/blob/master/LEGAL
*/
#include "ayu/features/inbox_summary/inbox_summary_rules.h"

#include <cctype>

namespace Ayu::InboxSummary {

Kind Classify(const Candidate &candidate) {
	if (candidate.outgoing
		|| candidate.service
		|| candidate.saved
		|| candidate.channel
		|| candidate.monoforum) {
		return Kind::Skip;
	}
	if (candidate.forum) {
		return Kind::Topic;
	}
	if (candidate.oneToOne) {
		return Kind::Private;
	}
	if (candidate.group && candidate.mentionsAccount) {
		return Kind::Mention;
	}
	return Kind::Skip;
}

bool MentionsAccount(
		const std::vector<MentionPiece> &pieces,
		const std::vector<std::string> &usernames,
		std::uint64_t selfId) {
	const auto sameName = [](const std::string &left, const std::string &right) {
		if (left.size() != right.size()) {
			return false;
		}
		for (auto i = std::size_t(0); i != left.size(); ++i) {
			const auto a = std::tolower(static_cast<unsigned char>(left[i]));
			const auto b = std::tolower(static_cast<unsigned char>(right[i]));
			if (a != b) {
				return false;
			}
		}
		return true;
	};
	for (const auto &piece : pieces) {
		if (piece.kind == MentionKind::UserId) {
			if (piece.userId && piece.userId == selfId) {
				return true;
			}
			continue;
		}
		auto name = piece.username;
		if (!name.empty() && name.front() == '@') {
			name.erase(name.begin());
		}
		if (name.empty()) {
			continue;
		}
		for (const auto &username : usernames) {
			if (sameName(name, username)) {
				return true;
			}
		}
	}
	return false;
}

} // namespace Ayu::InboxSummary
