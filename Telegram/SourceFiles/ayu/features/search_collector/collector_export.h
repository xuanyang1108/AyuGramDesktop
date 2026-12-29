// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ayu/features/search_collector/collector_types.h"

namespace Ayu::SearchCollect {

[[nodiscard]] QByteArray BuildCsv(const std::vector<ResultRow> &rows);
[[nodiscard]] QByteArray BuildXlsx(
	const std::vector<ResultRow> &rows,
	int latestRunId = 0,
	bool highlightLatest = false,
	const std::vector<CaptchaSkip> &skips = {});
[[nodiscard]] QString ExportFileName(
	const std::vector<ResultRow> &rows,
	const QString &keywordHint = QString(),
	const QString &extension = u".xlsx"_q,
	const QString &accountName = QString(),
	int skipCount = 0);
[[nodiscard]] bool WriteExportFile(
	const QString &path,
	const QByteArray &bytes);

} // namespace Ayu::SearchCollect
