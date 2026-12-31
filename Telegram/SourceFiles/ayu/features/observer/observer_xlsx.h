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

[[nodiscard]] QString WriteExcel(
	const CollectedData &data,
	const Config &config,
	const QString &directory);

[[nodiscard]] QString WriteBlacklistExcel(
	const std::vector<BlacklistEntry> &rows,
	const QString &directory);

} // namespace Ayu::Observer
