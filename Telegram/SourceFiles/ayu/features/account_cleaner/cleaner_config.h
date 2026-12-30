#pragma once

#include <QString>
#include <vector>

namespace Ayu::AccountCleaner {

enum class BotScope {
	AllBots,
	TargetList,
	Folder,
};

struct FollowList {
	int id = 0;
	QString name;
	bool enabled = true;
	QString linksText;
	bool expanded = false;
};

struct Config {
	QString followTargets;
	std::vector<FollowList> followLists;
	QString groupFolderName;
	QString channelFolderName;
	QString botFolderName;
	bool groupFolderEnabled = true;
	bool groupArchiveEnabled = true;
	bool channelFolderEnabled = true;
	bool channelArchiveEnabled = true;
	bool botFolderEnabled = true;
	bool botArchiveEnabled = true;
	bool autoFolder = true;
	bool autoArchive = true;
	bool localOnlyDelete = false;
	bool clearCacheAfter = false;
	bool keepRemarks = true;
	QString botKeyword;
	int botTimeoutSec = 8;
	double botIntervalSec = 1.5;
	BotScope botScope = BotScope::AllBots;
};

[[nodiscard]] QString Zh(const char *utf8);
[[nodiscard]] Config LoadConfig();
void SaveConfig(const Config &config);
void SyncFollowTargets(Config &config);
[[nodiscard]] std::vector<qint64> LoadFollowedPeerIds(qint64 userId);
void SaveFollowedPeerIds(qint64 userId, const std::vector<qint64> &ids);

} // namespace Ayu::AccountCleaner
