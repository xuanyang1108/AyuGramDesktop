// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ayu/features/observer/observer_types.h"

#include <QtCore/QString>

namespace Ayu::Observer {

[[nodiscard]] QString BeijingDate(std::int64_t timestamp);
[[nodiscard]] QString BeijingTime(std::int64_t timestamp);
[[nodiscard]] QString BeijingStamp(std::int64_t timestamp);
[[nodiscard]] QString TodayBeijing();

[[nodiscard]] QString NormalizeText(const QString &text);
[[nodiscard]] bool HighlySimilar(const QString &left, const QString &right);
[[nodiscard]] QString FirstLineSnippet(const QString &text, int limit = 80);
[[nodiscard]] QString ChannelPostLink(
	const QString &username,
	std::int64_t bareId,
	std::int32_t messageId);

[[nodiscard]] QString EscapeCsv(const QString &value);
[[nodiscard]] QByteArray WithUtf8Bom(const QString &body);

[[nodiscard]] QString SpeakerCsv(const std::vector<SpeakerRow> &rows);
[[nodiscard]] QString TextCsv(const std::vector<TextRow> &rows);
[[nodiscard]] QString ChannelCsv(const std::vector<ChannelRow> &rows);

[[nodiscard]] std::vector<QString> SplitTelegramText(
	const QString &text,
	int limit = 4096);

[[nodiscard]] QString BuildPushReport(
	const CollectedData &data,
	const QString &stamp);

void RecountSpam(
	CollectedData &data,
	const SpamSettings &settings);

} // namespace Ayu::Observer
