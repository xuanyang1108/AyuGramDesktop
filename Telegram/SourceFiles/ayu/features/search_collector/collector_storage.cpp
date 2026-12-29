// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/search_collector/collector_storage.h"

#include "ayu/libs/json.hpp"
#include "ayu/libs/json_ext.hpp"

#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QStringList>

namespace Ayu::SearchCollect {
namespace {

using Json = nlohmann::json;

[[nodiscard]] QString ConfigPath() {
	return StorageDir() + u"/config.json"_q;
}

[[nodiscard]] QString ResultsPath() {
	return StorageDir() + u"/results.json"_q;
}

bool WriteJson(const QString &path, const Json &json) {
	QDir().mkpath(StorageDir());
	auto file = QFile(path);
	if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		return false;
	}
	const auto bytes = QByteArray::fromStdString(json.dump(2));
	return file.write(bytes) == bytes.size();
}

[[nodiscard]] Json ReadJson(const QString &path) {
	auto file = QFile(path);
	if (!file.open(QIODevice::ReadOnly)) {
		return Json::object();
	}
	try {
		return Json::parse(file.readAll().toStdString());
	} catch (...) {
		return Json::object();
	}
}

[[nodiscard]] std::vector<uint64> ReadIds(const Json &json, const char *key) {
	auto result = std::vector<uint64>();
	if (!json.contains(key) || !json[key].is_array()) {
		return result;
	}
	for (const auto &item : json[key]) {
		if (item.is_number_unsigned() || item.is_number_integer()) {
			result.push_back(item.get<uint64>());
		}
	}
	return result;
}

} // namespace

QString StorageDir() {
	return cWorkingDir() + u"tdata/ayu_search_collector"_q;
}

Settings LoadSettings() {
	auto result = DefaultSettings();
	const auto json = ReadJson(ConfigPath());
	if (!json.is_object() || json.empty()) {
		return result;
	}
	try {
	if (json.contains("bots") && json["bots"].is_array()) {
		auto bots = std::vector<BotEntry>();
		for (const auto &item : json["bots"]) {
			if (!item.is_object()) {
				continue;
			}
			auto bot = BotEntry();
			bot.username = QString::fromStdString(
				item.value("username", std::string()));
			bot.title = QString::fromStdString(
				item.value("title", std::string()));
			bot.enabled = item.value("enabled", false);
			bot.startParam = QString::fromStdString(
				item.value("startParam", std::string()));
			bots.push_back(std::move(bot));
		}
		if (!bots.empty()) {
			result.bots = std::move(bots);
		}
	}
	for (auto &bot : result.bots) {
		if (bot.title == u"海搜"_q && bot.username.isEmpty()) {
			bot.username = u"haisou"_q;
		}
	}
	result.maxPages = json.value("maxPages", result.maxPages);
	result.stopWhenNoNext = json.value(
		"stopWhenNoNext",
		result.stopWhenNoNext);
	result.clickNext = json.value("clickNext", result.clickNext);
	result.autoPage = json.value("autoPage", result.autoPage);
	result.pageDelayMin = json.value("pageDelayMin", result.pageDelayMin);
	result.pageDelayMax = json.value("pageDelayMax", result.pageDelayMax);
	result.switchDelayMin = json.value(
		"switchDelayMin",
		json.value("botDelayMin", result.switchDelayMin));
	result.switchDelayMax = json.value(
		"switchDelayMax",
		json.value("botDelayMax", result.switchDelayMax));
	result.adminDelayMin = json.value("adminDelayMin", result.adminDelayMin);
	result.adminDelayMax = json.value("adminDelayMax", result.adminDelayMax);
	result.collectAdmins = json.value("collectAdmins", result.collectAdmins);
	result.respectFloodWait = json.value(
		"respectFloodWait",
		result.respectFloodWait);
	result.dedupeByLink = json.value("dedupeByLink", result.dedupeByLink);
	result.filterAds = json.value("filterAds", result.filterAds);
	result.panelWidth = json.value("panelWidth", result.panelWidth);
	result.exportDir = QString::fromStdString(
		json.value("exportDir", std::string()));
	if (json.contains("categories") && json["categories"].is_object()) {
		const auto &categories = json["categories"];
		for (auto i = 0; i < kCategoryCount; ++i) {
			const auto key = CategoryKey(AllCategories()[i]).toStdString();
			result.categories[i] = categories.value(
				key,
				result.categories[i]);
		}
	}
	const auto accounts = json.contains("accounts")
		? json["accounts"]
		: Json::object();
	result.accounts.workingUserId = accounts.value(
		"workingUserId",
		uint64(0));
	result.accounts.backupOrder = ReadIds(accounts, "backupOrder");
	result.accounts.disabled = ReadIds(accounts, "disabled");
	result.accounts.floodFailoverSeconds = accounts.value(
		"floodFailoverSeconds",
		result.accounts.floodFailoverSeconds);
	if (accounts.contains("failed") && accounts["failed"].is_array()) {
		for (const auto &item : accounts["failed"]) {
			if (!item.is_object()) {
				continue;
			}
			result.accounts.failed.push_back({
				item.value("userId", uint64(0)),
				QString::fromStdString(item.value("reason", std::string())),
			});
		}
	}
	if (json.contains("notify") && json["notify"].is_object()) {
		const auto &notify = json["notify"];
		result.notify.enabled = notify.value("enabled", false);
		result.notify.target = QString::fromStdString(
			notify.value("target", std::string()));
		result.notify.botToken = QString::fromStdString(
			notify.value("botToken", std::string()));
		result.notify.botName = QString::fromStdString(
			notify.value("botName", std::string()));
		result.notify.botUsername = QString::fromStdString(
			notify.value("botUsername", std::string()));
		result.notify.botAvatarPath = QString::fromStdString(
			notify.value("botAvatarPath", std::string()));
		result.notify.botId = notify.value("botId", qint64(0));
		result.notify.onFailover = notify.value("onFailover", true);
		result.notify.onExhausted = notify.value("onExhausted", true);
		result.notify.onFinished = notify.value("onFinished", true);
		result.notify.sendExcel = notify.value("sendExcel", true);
	}
	} catch (...) {
		return DefaultSettings();
	}
	return result;
}

void SaveSettings(const Settings &settings) {
	auto bots = Json::array();
	for (const auto &bot : settings.bots) {
		bots.push_back({
			{ "username", bot.username.toStdString() },
			{ "title", bot.title.toStdString() },
			{ "enabled", bot.enabled },
			{ "startParam", bot.startParam.toStdString() },
		});
	}
	auto categories = Json::object();
	for (auto i = 0; i < kCategoryCount; ++i) {
		categories[CategoryKey(AllCategories()[i]).toStdString()]
			= settings.categories[i];
	}
	auto failed = Json::array();
	for (const auto &item : settings.accounts.failed) {
		failed.push_back({
			{ "userId", item.userId },
			{ "reason", item.reason.toStdString() },
		});
	}
	const auto json = Json{
		{ "version", 1 },
		{ "bots", std::move(bots) },
		{ "maxPages", settings.maxPages },
		{ "stopWhenNoNext", settings.stopWhenNoNext },
		{ "clickNext", settings.clickNext },
		{ "autoPage", settings.autoPage },
		{ "pageDelayMin", settings.pageDelayMin },
		{ "pageDelayMax", settings.pageDelayMax },
		{ "switchDelayMin", settings.switchDelayMin },
		{ "switchDelayMax", settings.switchDelayMax },
		{ "adminDelayMin", settings.adminDelayMin },
		{ "adminDelayMax", settings.adminDelayMax },
		{ "collectAdmins", settings.collectAdmins },
		{ "respectFloodWait", settings.respectFloodWait },
		{ "dedupeByLink", settings.dedupeByLink },
		{ "filterAds", settings.filterAds },
		{ "panelWidth", settings.panelWidth },
		{ "exportDir", settings.exportDir.toStdString() },
		{ "categories", std::move(categories) },
		{ "accounts", {
			{ "workingUserId", settings.accounts.workingUserId },
			{ "backupOrder", settings.accounts.backupOrder },
			{ "disabled", settings.accounts.disabled },
			{ "floodFailoverSeconds", settings.accounts.floodFailoverSeconds },
			{ "failed", std::move(failed) },
		} },
		{ "notify", {
			{ "enabled", settings.notify.enabled },
			{ "target", settings.notify.target.toStdString() },
			{ "botToken", settings.notify.botToken.toStdString() },
			{ "botName", settings.notify.botName.toStdString() },
			{ "botUsername", settings.notify.botUsername.toStdString() },
			{ "botAvatarPath", settings.notify.botAvatarPath.toStdString() },
			{ "botId", settings.notify.botId },
			{ "onFailover", settings.notify.onFailover },
			{ "onExhausted", settings.notify.onExhausted },
			{ "onFinished", settings.notify.onFinished },
			{ "sendExcel", settings.notify.sendExcel },
		} },
	};
	WriteJson(ConfigPath(), json);
}

void RecountRecord(
		CollectionRecord &record,
		const std::vector<ResultRow> &items) {
	record.groupCount = 0;
	record.channelCount = 0;
	record.totalCount = 0;
	for (const auto &row : items) {
		if (row.runId != record.id) {
			continue;
		}
		++record.totalCount;
		if (row.type == Category::Group) {
			++record.groupCount;
		} else if (row.type == Category::Channel) {
			++record.channelCount;
		}
	}
}

[[nodiscard]] QString AccountDir(uint64 userId) {
	return StorageDir()
		+ u"/accounts/"_q
		+ QString::number(userId);
}

[[nodiscard]] QString AccountResultsPath(uint64 userId) {
	return AccountDir(userId) + u"/results.json"_q;
}

[[nodiscard]] QString StartedPath(uint64 userId) {
	return AccountDir(userId) + u"/started.json"_q;
}

void MigrateLegacyCollector(uint64 fallbackUserId) {
	const auto legacy = ResultsPath();
	if (!QFile::exists(legacy) || !fallbackUserId) {
		return;
	}
	const auto target = AccountResultsPath(fallbackUserId);
	if (!QFile::exists(target)) {
		QDir().mkpath(AccountDir(fallbackUserId));
		QFile::copy(legacy, target);
	}
	QFile::rename(legacy, legacy + u".migrated"_q);
}

SavedCollector LoadCollector(uint64 userId) {
	auto result = SavedCollector();
	const auto json = ReadJson(AccountResultsPath(userId));
	if (json.contains("records") && json["records"].is_array()) {
		for (const auto &item : json["records"]) {
			if (!item.is_object()) {
				continue;
			}
			auto record = CollectionRecord();
			record.id = item.value("id", 0);
			record.startedAt = item.value("startedAt", qint64(0));
			record.finishedAt = item.value("finishedAt", qint64(0));
			record.keywords = QString::fromStdString(
				item.value("keywords", std::string()));
			record.bots = QString::fromStdString(
				item.value("bots", std::string()));
			record.status = QString::fromStdString(
				item.value("status", std::string()));
			result.records.push_back(std::move(record));
		}
	}
	if (json.contains("skips") && json["skips"].is_array()) {
		for (const auto &item : json["skips"]) {
			if (!item.is_object()) {
				continue;
			}
			auto skip = CaptchaSkip();
			skip.keyword = QString::fromStdString(
				item.value("keyword", std::string()));
			skip.bot = QString::fromStdString(item.value("bot", std::string()));
			skip.reason = QString::fromStdString(
				item.value("reason", std::string()));
			skip.time = QString::fromStdString(item.value("time", std::string()));
			skip.runId = item.value("runId", 0);
			result.skips.push_back(std::move(skip));
		}
	}
	if (!json.contains("items") || !json["items"].is_array()) {
		return result;
	}
	for (const auto &item : json["items"]) {
		if (!item.is_object()) {
			continue;
		}
		auto row = ResultRow();
		row.id = item.value("id", 0);
		row.runId = item.value("runId", 0);
		row.bot = QString::fromStdString(item.value("bot", std::string()));
		row.keyword = QString::fromStdString(
			item.value("keyword", std::string()));
		row.name = QString::fromStdString(item.value("name", std::string()));
		row.link = QString::fromStdString(item.value("link", std::string()));
		row.members = QString::fromStdString(
			item.value("members", std::string()));
		row.admins = QString::fromStdString(
			item.value("admins", std::string()));
		row.adminBots = QString::fromStdString(
			item.value("adminBots", std::string()));
		row.remark = QString::fromStdString(
			item.value("remark", std::string()));
		row.time = QString::fromStdString(item.value("time", std::string()));
		row.accountId = item.value("accountId", uint64(0));
		const auto type = CategoryFromKey(QString::fromStdString(
			item.value("type", std::string("channel"))));
		row.type = type.value_or(Category::Channel);
		result.items.push_back(std::move(row));
	}
	auto legacy = false;
	for (const auto &row : result.items) {
		if (row.runId <= 0) {
			legacy = true;
			break;
		}
	}
	if (legacy) {
		auto record = CollectionRecord();
		record.id = 1;
		for (const auto &existing : result.records) {
			record.id = std::max(record.id, existing.id + 1);
		}
		auto bots = QStringList();
		for (auto &row : result.items) {
			if (row.runId > 0) {
				continue;
			}
			row.runId = record.id;
			const auto bot = row.bot.startsWith(u'@')
				? row.bot
				: (u"@"_q + row.bot);
			if (!row.bot.isEmpty() && !bots.contains(bot)) {
				bots.push_back(bot);
			}
		}
		record.keywords = u"历史采集记录"_q;
		record.bots = bots.join(u", "_q);
		record.status = u"已完成"_q;
		record.startedAt = QDateTime::currentSecsSinceEpoch();
		record.finishedAt = record.startedAt;
		result.records.push_back(std::move(record));
	}
	for (auto &record : result.records) {
		if (record.status == u"采集中"_q) {
			record.status = u"已停止"_q;
			if (!record.finishedAt) {
				record.finishedAt = QDateTime::currentSecsSinceEpoch();
			}
		}
		RecountRecord(record, result.items);
	}
	if (legacy) {
		SaveCollector(userId, result);
	}
	return result;
}

void SaveCollector(uint64 userId, const SavedCollector &saved) {
	auto records = Json::array();
	for (const auto &record : saved.records) {
		records.push_back({
			{ "id", record.id },
			{ "startedAt", record.startedAt },
			{ "finishedAt", record.finishedAt },
			{ "keywords", record.keywords.toStdString() },
			{ "bots", record.bots.toStdString() },
			{ "status", record.status.toStdString() },
			{ "groupCount", record.groupCount },
			{ "channelCount", record.channelCount },
			{ "totalCount", record.totalCount },
		});
	}
	auto items = Json::array();
	for (const auto &row : saved.items) {
		items.push_back({
			{ "id", row.id },
			{ "runId", row.runId },
			{ "bot", row.bot.toStdString() },
			{ "keyword", row.keyword.toStdString() },
			{ "name", row.name.toStdString() },
			{ "link", row.link.toStdString() },
			{ "members", row.members.toStdString() },
			{ "admins", row.admins.toStdString() },
			{ "adminBots", row.adminBots.toStdString() },
			{ "remark", row.remark.toStdString() },
			{ "type", CategoryKey(row.type).toStdString() },
			{ "time", row.time.toStdString() },
			{ "accountId", row.accountId },
		});
	}
	auto skips = Json::array();
	for (const auto &skip : saved.skips) {
		skips.push_back({
			{ "keyword", skip.keyword.toStdString() },
			{ "bot", skip.bot.toStdString() },
			{ "reason", skip.reason.toStdString() },
			{ "time", skip.time.toStdString() },
			{ "runId", skip.runId },
		});
	}
	QDir().mkpath(AccountDir(userId));
	WriteJson(AccountResultsPath(userId), Json{
		{ "records", std::move(records) },
		{ "items", std::move(items) },
		{ "skips", std::move(skips) },
	});
}

[[nodiscard]] QString StartedKey(
		const QString &username,
		const QString &startParam) {
	return username.trimmed().toLower() + u"|"_q + startParam;
}

bool BotStarted(
		uint64 userId,
		const QString &username,
		const QString &startParam) {
	const auto json = ReadJson(StartedPath(userId));
	if (!json.contains("bots") || !json["bots"].is_array()) {
		return false;
	}
	const auto key = StartedKey(username, startParam).toStdString();
	for (const auto &item : json["bots"]) {
		if (item.is_string() && item.get<std::string>() == key) {
			return true;
		}
	}
	return false;
}

void MarkBotStarted(
		uint64 userId,
		const QString &username,
		const QString &startParam) {
	auto json = ReadJson(StartedPath(userId));
	auto bots = Json::array();
	if (json.contains("bots") && json["bots"].is_array()) {
		bots = json["bots"];
	}
	const auto key = StartedKey(username, startParam).toStdString();
	for (const auto &item : bots) {
		if (item.is_string() && item.get<std::string>() == key) {
			return;
		}
	}
	bots.push_back(key);
	QDir().mkpath(AccountDir(userId));
	WriteJson(StartedPath(userId), Json{ { "bots", std::move(bots) } });
}

} // namespace Ayu::SearchCollect
