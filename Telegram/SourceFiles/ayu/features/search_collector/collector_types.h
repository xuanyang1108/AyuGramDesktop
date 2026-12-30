// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include <QtCore/QString>
#include <QtCore/QByteArray>

#include <array>
#include <optional>
#include <vector>

namespace Ayu::SearchCollect {

constexpr auto kCategoryCount = 8;

enum class Category : uchar {
	Channel,
	Group,
	Video,
	Image,
	Audio,
	Text,
	Bot,
	File,
};

[[nodiscard]] QString CategoryKey(Category category);
[[nodiscard]] QString CategoryLabel(Category category);
[[nodiscard]] std::optional<Category> CategoryFromKey(const QString &key);
[[nodiscard]] std::array<Category, kCategoryCount> AllCategories();

struct BotEntry {
	QString username;
	QString title;
	QString startParam;
	bool enabled = false;
};

struct NotifySettings {
	bool enabled = false;
	QString target;
	QString botToken;
	QString botName;
	QString botUsername;
	QString botAvatarPath;
	qint64 botId = 0;
	bool onFailover = true;
	bool onExhausted = true;
	bool onFinished = true;
	bool sendExcel = true;
};

struct FailedAccount {
	uint64 userId = 0;
	QString reason;
};

struct AccountPrefs {
	uint64 workingUserId = 0;
	std::vector<uint64> backupOrder;
	std::vector<uint64> disabled;
	int floodFailoverSeconds = 60;
	std::vector<FailedAccount> failed;
};

struct Settings {
	std::vector<BotEntry> bots;
	int maxPages = 10;
	bool stopWhenNoNext = true;
	bool clickNext = true;
	bool autoPage = true;
	int pageDelayMin = 3;
	int pageDelayMax = 6;
	int switchDelayMin = 8;
	int switchDelayMax = 15;
	int adminDelayMin = 2;
	int adminDelayMax = 5;
	bool collectAdmins = false;
	bool respectFloodWait = true;
	bool dedupeByLink = true;
	bool filterAds = true;
	int panelWidth = 0;
	QString exportDir;
	std::array<bool, kCategoryCount> categories{};
	AccountPrefs accounts;
	NotifySettings notify;
};

struct CollectionRecord {
	int id = 0;
	qint64 startedAt = 0;
	qint64 finishedAt = 0;
	QString keywords;
	QString bots;
	QString status;
	int groupCount = 0;
	int channelCount = 0;
	int totalCount = 0;
	int skipCount = 0;
	QString skipDetail;
	bool allSkipped = false;
};

struct CaptchaSkip {
	QString keyword;
	QString bot;
	QString reason;
	QString time;
	int runId = 0;
};

struct ResultRow {
	int id = 0;
	int runId = 0;
	QString bot;
	QString keyword;
	QString name;
	QString link;
	QString members;
	QString admins;
	QString adminBots;
	Category type = Category::Channel;
	QString remark;
	QString time;
	uint64 accountId = 0;
};

struct BotStatus {
	QString username;
	QString title;
	QString state;
	QString detail;
};

struct Progress {
	bool running = false;
	bool paused = false;
	bool completed = false;
	bool waitingAccounts = false;
	QString headline;
	QString detail;
	QString accountLine;
	int page = 0;
	int maxPages = 10;
	int collected = 0;
	int kept = 0;
	int skippedDupes = 0;
	int rawGroups = 0;
	int rawChannels = 0;
	int dedupedGroups = 0;
	int dedupedChannels = 0;
	int finalGroups = 0;
	int finalChannels = 0;
	int historyDedupedGroups = 0;
	int historyDedupedChannels = 0;
	bool hasHistoryContext = false;
	int backupsLeft = 0;
	std::array<int, kCategoryCount> byType{};
	std::vector<QString> log;
	std::vector<BotStatus> bots;
	QString keyword;
	QString botTitle;
	QString categoryLabel;
};

enum class AccountBadge {
	Working,
	Standby,
	Failed,
	Disabled,
	Offline,
};

struct AccountRow {
	uint64 userId = 0;
	QString name;
	QString username;
	QString phone;
	bool loggedIn = false;
	bool working = false;
	bool backup = false;
	AccountBadge badge = AccountBadge::Disabled;
	QString reason;
};

[[nodiscard]] Settings DefaultSettings();
[[nodiscard]] QString BadgeLabel(AccountBadge badge);

} // namespace Ayu::SearchCollect
