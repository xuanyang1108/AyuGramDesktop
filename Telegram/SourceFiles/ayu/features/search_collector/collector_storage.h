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
[[nodiscard]] std::vector<ResultRow> LoadResults();
void SaveResults(const std::vector<ResultRow> &results);

} // namespace Ayu::SearchCollect
