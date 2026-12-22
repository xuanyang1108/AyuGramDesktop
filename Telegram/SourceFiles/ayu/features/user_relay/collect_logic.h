// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace UserCollect {

struct CollectGroup {
	std::uint64_t peerId = 0;
	std::uint64_t bareId = 0;
	std::string title;
	std::string username;
	bool scanFinished = false;
	std::uint64_t scanOffsetId = 0;
};

struct CollectedUser {
	std::uint64_t groupId = 0;
	std::uint64_t bareGroupId = 0;
	std::uint64_t userId = 0;
	std::string groupTitle;
	std::string username;
	std::string displayName;
	std::int64_t speakCount = 0;
	std::int64_t firstSeen = 0;
	std::int64_t lastSpeak = 0;
};

struct CollectSettings {
	bool enabled = false;
	std::int64_t startTime = 0;
	std::int64_t enabledAt = 0;
	std::uint64_t pushPeerId = 0;
	std::string pushTitle;
	int pushIntervalMinutes = 30;
	std::vector<CollectGroup> groups;
};

struct SpeakView {
	std::uint64_t groupId = 0;
	std::uint64_t userId = 0;
	std::int64_t date = 0;
	bool service = false;
	bool fromUser = false;
	bool bot = false;
};

[[nodiscard]] std::string ValidateCollect(const CollectSettings &settings);
[[nodiscard]] bool ListedGroup(
	const CollectSettings &settings,
	std::uint64_t groupId);
[[nodiscard]] bool AcceptSpeak(
	const CollectSettings &settings,
	const SpeakView &speak);
[[nodiscard]] bool RememberSpeak(
	std::vector<CollectedUser> &users,
	const CollectedUser &incoming,
	bool countMessage);
[[nodiscard]] std::string CollectCsvHeader();
[[nodiscard]] std::string FormatCollectRow(const CollectedUser &user);
[[nodiscard]] std::string BuildCollectReport(
	const std::vector<CollectedUser> &users,
	const std::string &beijingTime);
[[nodiscard]] std::string CollectStatus(
	const CollectSettings &settings,
	int collected,
	bool scanning,
	const std::string &error);

} // namespace UserCollect
