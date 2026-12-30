#include "ayu/features/account_cleaner/cleaner_config.h"

#include "settings.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QStringList>

namespace Ayu::AccountCleaner {
namespace {

[[nodiscard]] QString ConfigPath() {
	return cWorkingDir() + u"tdata/ayu_account_cleaner.json"_q;
}

[[nodiscard]] bool ReadFlag(
		const QJsonObject &obj,
		const QString &key,
		bool fallback) {
	return obj.contains(key) ? obj.value(key).toBool(fallback) : fallback;
}

} // namespace

QString Zh(const char *utf8) {
	return QString::fromUtf8(utf8);
}

Config LoadConfig() {
	auto result = Config{
		.groupFolderName = Zh("群组"),
		.channelFolderName = Zh("频道"),
		.botFolderName = Zh("机器人"),
		.botKeyword = Zh("测试"),
	};
	auto file = QFile(ConfigPath());
	if (!file.open(QIODevice::ReadOnly)) {
		return result;
	}
	const auto doc = QJsonDocument::fromJson(file.readAll());
	if (!doc.isObject()) {
		return result;
	}
	const auto obj = doc.object();
	result.followTargets = obj.value(u"followTargets"_q).toString();
	if (obj.contains(u"followLists"_q) && obj.value(u"followLists"_q).isArray()) {
		for (const auto &value : obj.value(u"followLists"_q).toArray()) {
			const auto item = value.toObject();
			auto list = FollowList();
			list.id = item.value(u"id"_q).toInt();
			list.name = item.value(u"name"_q).toString();
			list.enabled = item.value(u"enabled"_q).toBool(true);
			list.linksText = item.value(u"linksText"_q).toString();
			list.expanded = item.value(u"expanded"_q).toBool(false);
			if (list.id <= 0) {
				list.id = int(result.followLists.size()) + 1;
			}
			if (list.name.trimmed().isEmpty()) {
				list.name = Zh("未命名名单");
			}
			result.followLists.push_back(std::move(list));
		}
	}
	if (result.followLists.empty() && !result.followTargets.trimmed().isEmpty()) {
		result.followLists.push_back({
			.id = 1,
			.name = Zh("默认关注名单"),
			.enabled = true,
			.linksText = result.followTargets,
			.expanded = false,
		});
	}
	SyncFollowTargets(result);
	const auto readName = [&](const QString &key, const QString &fallback) {
		const auto value = obj.value(key).toString().trimmed();
		return value.isEmpty() ? fallback : value;
	};
	result.groupFolderName = readName(u"groupFolderName"_q, result.groupFolderName);
	result.channelFolderName = readName(
		u"channelFolderName"_q,
		result.channelFolderName);
	result.botFolderName = readName(u"botFolderName"_q, result.botFolderName);
	const auto legacyFolder = ReadFlag(obj, u"autoFolder"_q, true);
	const auto legacyArchive = ReadFlag(obj, u"autoArchive"_q, true);
	result.groupFolderEnabled = ReadFlag(
		obj,
		u"groupFolderEnabled"_q,
		legacyFolder);
	result.channelFolderEnabled = ReadFlag(
		obj,
		u"channelFolderEnabled"_q,
		legacyFolder);
	result.botFolderEnabled = ReadFlag(obj, u"botFolderEnabled"_q, legacyFolder);
	result.groupArchiveEnabled = ReadFlag(
		obj,
		u"groupArchiveEnabled"_q,
		legacyArchive);
	result.channelArchiveEnabled = ReadFlag(
		obj,
		u"channelArchiveEnabled"_q,
		legacyArchive);
	result.botArchiveEnabled = ReadFlag(
		obj,
		u"botArchiveEnabled"_q,
		legacyArchive);
	result.localOnlyDelete = ReadFlag(obj, u"localOnlyDelete"_q, false);
	result.clearCacheAfter = ReadFlag(obj, u"clearCacheAfter"_q, false);
	result.keepRemarks = ReadFlag(obj, u"keepRemarks"_q, true);
	result.autoFolder = result.groupFolderEnabled
		|| result.channelFolderEnabled
		|| result.botFolderEnabled;
	result.autoArchive = result.groupArchiveEnabled
		|| result.channelArchiveEnabled
		|| result.botArchiveEnabled;
	const auto keyword = obj.value(u"botKeyword"_q).toString();
	if (!keyword.isEmpty()) {
		result.botKeyword = keyword;
	}
	result.botTimeoutSec = obj.value(u"botTimeoutSec"_q).toInt(8);
	if (result.botTimeoutSec < 1) {
		result.botTimeoutSec = 8;
	}
	result.botIntervalSec = obj.value(u"botIntervalSec"_q).toDouble(1.5);
	if (result.botIntervalSec < 0.3) {
		result.botIntervalSec = 1.5;
	}
	const auto scope = obj.value(u"botScope"_q).toString();
	if (scope == u"targets"_q) {
		result.botScope = BotScope::TargetList;
	} else if (scope == u"folder"_q) {
		result.botScope = BotScope::Folder;
	}
	return result;
}

void SyncFollowTargets(Config &config) {
	auto parts = QStringList();
	for (const auto &list : config.followLists) {
		if (list.enabled && !list.linksText.trimmed().isEmpty()) {
			parts.push_back(list.linksText.trimmed());
		}
	}
	config.followTargets = parts.join(u'\n');
}

void SaveConfig(const Config &config) {
	auto stored = config;
	SyncFollowTargets(stored);
	QDir().mkpath(cWorkingDir() + u"tdata"_q);
	auto obj = QJsonObject();
	{
		auto file = QFile(ConfigPath());
		if (file.open(QIODevice::ReadOnly)) {
			const auto doc = QJsonDocument::fromJson(file.readAll());
			if (doc.isObject()) {
				obj = doc.object();
			}
		}
	}
	obj.insert(u"followTargets"_q, stored.followTargets);
	auto lists = QJsonArray();
	for (const auto &list : stored.followLists) {
		lists.push_back(QJsonObject{
			{ u"id"_q, list.id },
			{ u"name"_q, list.name },
			{ u"enabled"_q, list.enabled },
			{ u"linksText"_q, list.linksText },
			{ u"expanded"_q, list.expanded },
		});
	}
	obj.insert(u"followLists"_q, lists);
	obj.insert(u"groupFolderName"_q, config.groupFolderName);
	obj.insert(u"channelFolderName"_q, config.channelFolderName);
	obj.insert(u"botFolderName"_q, config.botFolderName);
	obj.insert(u"groupFolderEnabled"_q, config.groupFolderEnabled);
	obj.insert(u"groupArchiveEnabled"_q, config.groupArchiveEnabled);
	obj.insert(u"channelFolderEnabled"_q, config.channelFolderEnabled);
	obj.insert(u"channelArchiveEnabled"_q, config.channelArchiveEnabled);
	obj.insert(u"botFolderEnabled"_q, config.botFolderEnabled);
	obj.insert(u"botArchiveEnabled"_q, config.botArchiveEnabled);
	obj.insert(u"localOnlyDelete"_q, config.localOnlyDelete);
	obj.insert(u"clearCacheAfter"_q, config.clearCacheAfter);
	obj.insert(u"keepRemarks"_q, config.keepRemarks);
	obj.insert(
		u"autoFolder"_q,
		config.groupFolderEnabled
			|| config.channelFolderEnabled
			|| config.botFolderEnabled);
	obj.insert(
		u"autoArchive"_q,
		config.groupArchiveEnabled
			|| config.channelArchiveEnabled
			|| config.botArchiveEnabled);
	obj.insert(u"botKeyword"_q, config.botKeyword);
	obj.insert(u"botTimeoutSec"_q, config.botTimeoutSec);
	obj.insert(u"botIntervalSec"_q, config.botIntervalSec);
	obj.insert(
		u"botScope"_q,
		(config.botScope == BotScope::TargetList)
			? u"targets"_q
			: (config.botScope == BotScope::Folder)
			? u"folder"_q
			: u"all"_q);
	auto file = QFile(ConfigPath());
	if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		return;
	}
	file.write(QJsonDocument(obj).toJson(QJsonDocument::Indented));
}

std::vector<qint64> LoadFollowedPeerIds(qint64 userId) {
	auto result = std::vector<qint64>();
	auto file = QFile(ConfigPath());
	if (!file.open(QIODevice::ReadOnly)) {
		return result;
	}
	const auto doc = QJsonDocument::fromJson(file.readAll());
	if (!doc.isObject()) {
		return result;
	}
	const auto map = doc.object().value(u"followedByAccount"_q).toObject();
	for (const auto &value : map.value(QString::number(userId)).toArray()) {
		result.push_back(qint64(value.toDouble()));
	}
	return result;
}

void SaveFollowedPeerIds(qint64 userId, const std::vector<qint64> &ids) {
	QDir().mkpath(cWorkingDir() + u"tdata"_q);
	auto obj = QJsonObject();
	{
		auto file = QFile(ConfigPath());
		if (file.open(QIODevice::ReadOnly)) {
			const auto doc = QJsonDocument::fromJson(file.readAll());
			if (doc.isObject()) {
				obj = doc.object();
			}
		}
	}
	auto map = obj.value(u"followedByAccount"_q).toObject();
	auto array = QJsonArray();
	for (const auto id : ids) {
		array.append(id);
	}
	map.insert(QString::number(userId), array);
	obj.insert(u"followedByAccount"_q, map);
	auto file = QFile(ConfigPath());
	if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		return;
	}
	file.write(QJsonDocument(obj).toJson(QJsonDocument::Indented));
}

} // namespace Ayu::AccountCleaner
