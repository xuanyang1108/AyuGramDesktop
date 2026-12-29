#pragma once

#include <QString>
#include <vector>

namespace Ayu::AccountCleaner {

enum class TargetKind {
	Invalid,
	Username,
	Invite,
	BotStart,
};

struct ParsedTarget {
	QString raw;
	TargetKind kind = TargetKind::Invalid;
	QString username;
	QString inviteHash;
	QString startParam;
	QString badge;
};

[[nodiscard]] ParsedTarget ParseTargetLine(const QString &line);
[[nodiscard]] std::vector<ParsedTarget> ParseTargetList(const QString &text);
[[nodiscard]] QString NormalizeUsername(QString value);

} // namespace Ayu::AccountCleaner
