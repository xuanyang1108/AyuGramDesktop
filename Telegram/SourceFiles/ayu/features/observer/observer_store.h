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

[[nodiscard]] QString InstanceDir();
[[nodiscard]] QString ConfigPath();
[[nodiscard]] QString DataPath();
[[nodiscard]] QString ExportDir();
[[nodiscard]] QString BlacklistPath();

[[nodiscard]] Config LoadConfig();
void SaveConfig(const Config &config);
[[nodiscard]] Config LoadConfigFrom(const QString &path);

[[nodiscard]] CollectedData LoadData();
void SaveData(const CollectedData &data);

[[nodiscard]] std::vector<BlacklistEntry> LoadBlacklist();
void SaveBlacklist(const std::vector<BlacklistEntry> &rows);

[[nodiscard]] TargetToggle *FindTarget(Config &config, std::int64_t peerId);
[[nodiscard]] const TargetToggle *FindTarget(
	const Config &config,
	std::int64_t peerId);

} // namespace Ayu::Observer
