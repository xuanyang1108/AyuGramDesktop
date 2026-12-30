// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ayu/features/search_collector/collector_types.h"

namespace Ayu::SearchCollect {

[[nodiscard]] QString StorageDir();
[[nodiscard]] Settings LoadSettings();
void SaveSettings(const Settings &settings);
struct SavedCollector {
	std::vector<CollectionRecord> records;
	std::vector<ResultRow> items;
	std::vector<CaptchaSkip> skips;
};

void MigrateLegacyCollector(uint64 fallbackUserId);
[[nodiscard]] SavedCollector LoadCollector(uint64 userId);
void SaveCollector(uint64 userId, const SavedCollector &saved);
[[nodiscard]] bool BotStarted(
	uint64 userId,
	const QString &username,
	const QString &startParam);
void MarkBotStarted(
	uint64 userId,
	const QString &username,
	const QString &startParam);

} // namespace Ayu::SearchCollect
