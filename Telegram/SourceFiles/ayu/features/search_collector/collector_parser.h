// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ayu/features/search_collector/collector_types.h"

#include <optional>
#include <vector>

class HistoryItem;

namespace Ayu::SearchCollect {

struct ParsedRow {
	QString name;
	QString link;
	QString members;
	QString remark;
	std::optional<Category> category;
};

struct MarkupButton {
	int row = 0;
	int column = 0;
	QString text;
	QByteArray data;
	QString url;
	uint64 iconId = 0;
	bool callback = false;
	bool urlButton = false;
};

struct CategoryHit {
	Category category;
	int row = 0;
	int column = 0;
	QByteArray data;
	QString text;
};

[[nodiscard]] QString NormalizeLink(const QString &link);
[[nodiscard]] bool IsTelegramLink(const QString &link);
[[nodiscard]] QString MessageFingerprint(not_null<HistoryItem*> item);
[[nodiscard]] std::vector<MarkupButton> ReadButtons(
	not_null<HistoryItem*> item);
[[nodiscard]] std::vector<CategoryHit> FindCategoryButtons(
	const std::vector<MarkupButton> &buttons);
[[nodiscard]] std::optional<MarkupButton> FindNextButton(
	const std::vector<MarkupButton> &buttons,
	int currentPage = 0,
	const QString &messageText = QString());
[[nodiscard]] std::optional<MarkupButton> FindHomeButton(
	const std::vector<MarkupButton> &buttons);
[[nodiscard]] std::vector<ParsedRow> ParseResultMessage(
	not_null<HistoryItem*> item,
	const QString &botUsername,
	bool filterAds,
	std::optional<Category> activeCategory = std::nullopt);
[[nodiscard]] bool HasActiveCategoryMark(
	const std::vector<MarkupButton> &buttons);
[[nodiscard]] bool MessageHasResultLinks(not_null<HistoryItem*> item);

struct CaptchaSolve {
	bool captcha = false;
	bool solved = false;
	int left = 0;
	int right = 0;
	QString op;
	int answer = 0;
	MarkupButton button;
};
[[nodiscard]] CaptchaSolve SolveCaptcha(not_null<HistoryItem*> item);

struct UrlVerify {
	bool found = false;
	QString bot;
	QString param;
};
[[nodiscard]] UrlVerify FindUrlVerify(not_null<HistoryItem*> item);
[[nodiscard]] std::optional<MarkupButton> FindConfirmButton(
	const std::vector<MarkupButton> &buttons);

} // namespace Ayu::SearchCollect
