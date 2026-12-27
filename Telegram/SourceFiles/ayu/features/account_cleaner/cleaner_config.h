#pragma once

#include <QString>
#include <vector>

namespace Ayu::AccountCleaner {

enum class BotScope {
	AllBots,
	TargetList,
	Folder,
};

struct Config {
	QString followTargets;
	QString folderName;
	bool autoFolder = true;
	QString botKeyword;
	int botTimeoutSec = 8;
	double botIntervalSec = 1.5;
	BotScope botScope = BotScope::AllBots;
	std::vector<qint64> followedPeerIds;
};

[[nodiscard]] QString Zh(const char *utf8);
[[nodiscard]] Config LoadConfig();
void SaveConfig(const Config &config);

} // namespace Ayu::AccountCleaner
