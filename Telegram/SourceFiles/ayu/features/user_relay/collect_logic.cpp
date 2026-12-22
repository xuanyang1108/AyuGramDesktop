// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/user_relay/collect_logic.h"

#include "ayu/features/user_relay/relay_logic.h"

#include <algorithm>

namespace UserCollect {

std::string ValidateCollect(const CollectSettings &settings) {
	if (settings.groups.empty()) {
		return "请添加采集群";
	}
	for (const auto &group : settings.groups) {
		if (!group.peerId) {
			return "请添加采集群";
		}
	}
	if (settings.pushIntervalMinutes < 0) {
		return "自动推送间隔不能是负数";
	}
	return {};
}

bool ListedGroup(const CollectSettings &settings, std::uint64_t groupId) {
	for (const auto &group : settings.groups) {
		if (group.peerId == groupId) {
			return true;
		}
	}
	return false;
}

bool AcceptSpeak(const CollectSettings &settings, const SpeakView &speak) {
	if (!settings.enabled || !ListedGroup(settings, speak.groupId)) {
		return false;
	}
	if (speak.service || !speak.fromUser || speak.bot || !speak.userId) {
		return false;
	}
	if (settings.startTime > 0) {
		return speak.date >= settings.startTime;
	}
	return settings.enabledAt > 0 && speak.date >= settings.enabledAt;
}

bool RememberSpeak(
		std::vector<CollectedUser> &users,
		const CollectedUser &incoming,
		bool countMessage) {
	if (!incoming.groupId || !incoming.userId) {
		return false;
	}
	for (auto &user : users) {
		if (user.groupId != incoming.groupId || user.userId != incoming.userId) {
			continue;
		}
		auto changed = false;
		if (countMessage) {
			++user.speakCount;
			changed = true;
		}
		if (!incoming.groupTitle.empty() && user.groupTitle != incoming.groupTitle) {
			user.groupTitle = incoming.groupTitle;
			changed = true;
		}
		if (user.username != incoming.username) {
			user.username = incoming.username;
			changed = true;
		}
		if (!incoming.displayName.empty()
			&& user.displayName != incoming.displayName) {
			user.displayName = incoming.displayName;
			changed = true;
		}
		if (incoming.bareGroupId && user.bareGroupId != incoming.bareGroupId) {
			user.bareGroupId = incoming.bareGroupId;
			changed = true;
		}
		if (incoming.lastSpeak > user.lastSpeak) {
			user.lastSpeak = incoming.lastSpeak;
			changed = true;
		}
		if (incoming.firstSeen > 0
			&& (user.firstSeen <= 0 || incoming.firstSeen < user.firstSeen)) {
			user.firstSeen = incoming.firstSeen;
			changed = true;
		}
		return changed;
	}
	auto created = incoming;
	created.speakCount = countMessage ? 1 : 0;
	users.push_back(std::move(created));
	return true;
}

std::string CollectCsvHeader() {
	return "群名称,群ID,用户ID,用户名,显示名称,发言条数,首次采集时间,最近发言时间";
}

std::string FormatCollectRow(const CollectedUser &user) {
	const auto bare = user.bareGroupId ? user.bareGroupId : user.groupId;
	const auto name = user.username.empty()
		? std::string()
		: ("@" + user.username);
	return UserRelay::EscapeCsv(user.groupTitle)
		+ ","
		+ UserRelay::EscapeCsv(std::to_string(bare))
		+ ","
		+ UserRelay::EscapeCsv(std::to_string(user.userId))
		+ ","
		+ UserRelay::EscapeCsv(name)
		+ ","
		+ UserRelay::EscapeCsv(user.displayName)
		+ ","
		+ UserRelay::EscapeCsv(std::to_string(user.speakCount))
		+ ","
		+ UserRelay::EscapeCsv(UserRelay::FormatBeijingTime(user.firstSeen))
		+ ","
		+ UserRelay::EscapeCsv(UserRelay::FormatBeijingTime(user.lastSpeak));
}

std::string BuildCollectReport(
		const std::vector<CollectedUser> &users,
		const std::string &beijingTime) {
	auto ordered = users;
	std::sort(ordered.begin(), ordered.end(), [](const auto &left, const auto &right) {
		if (left.groupTitle != right.groupTitle) {
			return left.groupTitle < right.groupTitle;
		}
		if (left.groupId != right.groupId) {
			return left.groupId < right.groupId;
		}
		if (left.speakCount != right.speakCount) {
			return left.speakCount > right.speakCount;
		}
		return left.userId < right.userId;
	});
	auto text = std::string("【群发言用户采集汇总】 ") + beijingTime + "\n";
	auto currentGroup = std::uint64_t(0);
	for (const auto &user : ordered) {
		if (user.groupId != currentGroup) {
			currentGroup = user.groupId;
			text += "\n群：";
			text += user.groupTitle.empty()
				? std::to_string(user.bareGroupId ? user.bareGroupId : user.groupId)
				: user.groupTitle;
			text += "\n";
		}
		text += std::to_string(user.userId);
		text += " ";
		text += user.username.empty() ? "无用户名" : ("@" + user.username);
		text += " ";
		text += user.displayName.empty() ? "无显示名称" : user.displayName;
		text += " 发言总数（";
		text += std::to_string(user.speakCount);
		text += " 条）\n";
	}
	if (ordered.empty()) {
		text += "\n还没有采集到发言用户\n";
	}
	return text;
}

std::string CollectStatus(
		const CollectSettings &settings,
		int collected,
		bool scanning,
		const std::string &error) {
	auto text = std::string();
	if (!settings.enabled) {
		text = "未开启";
	} else if (scanning) {
		text = "正在回溯历史";
	} else {
		text = "正在采集";
	}
	text += "，已采集 " + std::to_string(collected) + " 人";
	if (!error.empty() && settings.enabled) {
		text += "（" + error + "）";
	}
	return text;
}

} // namespace UserCollect
