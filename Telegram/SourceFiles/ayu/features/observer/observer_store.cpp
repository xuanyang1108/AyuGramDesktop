// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/observer/observer_store.h"

#include "ayu/libs/json.hpp"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>

namespace Ayu::Observer {
namespace {

using json = nlohmann::json;

[[nodiscard]] json ReadJson(const QString &path) {
	auto file = QFile(path);
	if (!file.open(QIODevice::ReadOnly)) {
		return json::object();
	}
	try {
		return json::parse(file.readAll().toStdString());
	} catch (...) {
		return json::object();
	}
}

void WriteJson(const QString &path, const json &value) {
	QDir().mkpath(QFileInfo(path).absolutePath());
	auto file = QFile(path);
	if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		return;
	}
	const auto dumped = value.dump(2);
	file.write(dumped.data(), int(dumped.size()));
}

[[nodiscard]] ProxyKind ParseProxyKind(const std::string &value) {
	if (value == "http") {
		return ProxyKind::Http;
	} else if (value == "mtproto") {
		return ProxyKind::Mtproto;
	}
	return ProxyKind::Socks5;
}

[[nodiscard]] std::string ProxyKindName(ProxyKind kind) {
	switch (kind) {
	case ProxyKind::Http: return "http";
	case ProxyKind::Mtproto: return "mtproto";
	case ProxyKind::Socks5: break;
	}
	return "socks5";
}

} // namespace

QString InstanceDir() {
	return cWorkingDir();
}

QString ConfigPath() {
	return InstanceDir() + u"observer.json"_q;
}

QString DataPath() {
	return InstanceDir() + u"observer_data.json"_q;
}

QString ExportDir() {
	return InstanceDir() + u"observer_export"_q;
}

QString BlacklistPath() {
	return InstanceDir() + u"observer_blacklist.json"_q;
}

Config LoadConfigFrom(const QString &path) {
	auto config = Config();
	const auto root = ReadJson(path);
	if (!root.is_object()) {
		return config;
	}
	config.panelOpen = root.value("panelOpen", false);
	config.selectedPeerId = root.value("selectedPeerId", std::int64_t(0));
	config.selectedDate = root.value("selectedDate", std::string());
	if (root.contains("spam") && root["spam"].is_object()) {
		config.spam.enabled = root["spam"].value("enabled", true);
		config.spam.yellowThreshold = root["spam"].value("yellowThreshold", 2);
		config.spam.threshold = root["spam"].value("threshold", 3);
		config.spam.excludeFromCounts = root["spam"].value(
			"excludeFromCounts",
			false);
	}
	if (root.contains("push") && root["push"].is_object()) {
		config.push.enabled = root["push"].value("enabled", false);
		config.push.peerId = root["push"].value("peerId", std::int64_t(0));
		config.push.title = root["push"].value("title", std::string());
		config.push.intervalMinutes = root["push"].value("intervalMinutes", 30);
		config.push.botToken = root["push"].value("botToken", std::string());
		config.push.botUsername = root["push"].value("botUsername", std::string());
		config.push.botTarget = root["push"].value("botTarget", std::string());
	}
	if (root.contains("proxy") && root["proxy"].is_object()) {
		config.proxy.kind = ParseProxyKind(
			root["proxy"].value("kind", std::string("socks5")));
		config.proxy.host = root["proxy"].value("host", std::string());
		config.proxy.port = root["proxy"].value("port", 0);
		config.proxy.user = root["proxy"].value("user", std::string());
		config.proxy.password = root["proxy"].value("password", std::string());
		config.proxy.killSwitch = root["proxy"].value("killSwitch", false);
	}
	if (root.contains("identity") && root["identity"].is_object()) {
		config.identity.deviceModel = root["identity"].value(
			"deviceModel",
			std::string());
		config.identity.systemVersion = root["identity"].value(
			"systemVersion",
			std::string());
		config.identity.langCode = root["identity"].value(
			"langCode",
			std::string("zh-hans"));
	}
	if (root.contains("targets") && root["targets"].is_array()) {
		for (const auto &row : root["targets"]) {
			auto target = TargetToggle();
			target.peerId = row.value("peerId", std::int64_t(0));
			target.kind = (row.value("kind", std::string("group")) == "channel")
				? TargetKind::Channel
				: TargetKind::Group;
			target.title = row.value("title", std::string());
			target.speaker = row.value("speaker", false);
			target.textLog = row.value("textLog", false);
			target.channelLinks = row.value("channelLinks", false);
			target.collect.enabled = row.value("enabled", target.speaker || target.textLog || target.channelLinks);
			target.collect.text = row.value("text", true);
			target.collect.photo = row.value("photo", false);
			target.collect.voice = row.value("voice", false);
			target.collect.video = row.value("video", false);
			target.collect.fileLink = row.value("fileLink", false);
			target.collect.typeOnly = row.value("typeOnly", false);
			if (target.peerId) {
				config.targets.push_back(std::move(target));
			}
		}
	}
	if (config.spam.threshold < 2) {
		config.spam.threshold = 3;
	}
	if (config.push.intervalMinutes <= 0) {
		config.push.intervalMinutes = 30;
	}
	return config;
}

Config LoadConfig() {
	return LoadConfigFrom(ConfigPath());
}

void SaveConfig(const Config &config) {
	auto targets = json::array();
	for (const auto &target : config.targets) {
		targets.push_back({
			{ "peerId", target.peerId },
			{ "kind", target.kind == TargetKind::Channel ? "channel" : "group" },
			{ "title", target.title },
			{ "speaker", target.speaker },
			{ "textLog", target.textLog },
			{ "channelLinks", target.channelLinks },
			{ "enabled", target.collect.enabled },
			{ "text", target.collect.text },
			{ "photo", target.collect.photo },
			{ "voice", target.collect.voice },
			{ "video", target.collect.video },
			{ "fileLink", target.collect.fileLink },
			{ "typeOnly", target.collect.typeOnly },
		});
	}
	const auto root = json{
		{ "panelOpen", config.panelOpen },
		{ "selectedPeerId", config.selectedPeerId },
		{ "selectedDate", config.selectedDate },
		{ "targets", targets },
		{ "spam", {
			{ "enabled", config.spam.enabled },
			{ "yellowThreshold", config.spam.yellowThreshold },
			{ "threshold", config.spam.threshold },
			{ "excludeFromCounts", config.spam.excludeFromCounts },
		} },
		{ "push", {
			{ "enabled", config.push.enabled },
			{ "peerId", config.push.peerId },
			{ "title", config.push.title },
			{ "intervalMinutes", config.push.intervalMinutes },
			{ "botToken", config.push.botToken },
			{ "botUsername", config.push.botUsername },
			{ "botTarget", config.push.botTarget },
		} },
		{ "proxy", {
			{ "kind", ProxyKindName(config.proxy.kind) },
			{ "host", config.proxy.host },
			{ "port", config.proxy.port },
			{ "user", config.proxy.user },
			{ "password", config.proxy.password },
			{ "killSwitch", config.proxy.killSwitch },
		} },
		{ "identity", {
			{ "deviceModel", config.identity.deviceModel },
			{ "systemVersion", config.identity.systemVersion },
			{ "langCode", config.identity.langCode },
		} },
	};
	WriteJson(ConfigPath(), root);
}

CollectedData LoadData() {
	auto data = CollectedData();
	const auto root = ReadJson(DataPath());
	if (!root.is_object()) {
		return data;
	}
	if (root.contains("speakers") && root["speakers"].is_array()) {
		for (const auto &row : root["speakers"]) {
			data.speakers.push_back({
				.date = row.value("date", std::string()),
				.peerId = row.value("peerId", std::int64_t(0)),
				.bareId = row.value("bareId", std::int64_t(0)),
				.groupTitle = row.value("groupTitle", std::string()),
				.userId = row.value("userId", std::int64_t(0)),
				.username = row.value("username", std::string()),
				.displayName = row.value("displayName", std::string()),
				.speakCount = row.value("speakCount", 0),
				.rawSpeakCount = row.value("rawSpeakCount", 0),
				.spamCount = row.value("spamCount", 0),
				.firstSeen = row.value("firstSeen", std::int64_t(0)),
				.lastSpeak = row.value("lastSpeak", std::int64_t(0)),
			});
		}
	}
	if (root.contains("texts") && root["texts"].is_array()) {
		for (const auto &row : root["texts"]) {
			data.texts.push_back({
				.date = row.value("date", std::string()),
				.time = row.value("time", std::string()),
				.peerId = row.value("peerId", std::int64_t(0)),
				.bareId = row.value("bareId", std::int64_t(0)),
				.messageId = row.value("messageId", 0),
				.groupTitle = row.value("groupTitle", std::string()),
				.userId = row.value("userId", std::int64_t(0)),
				.displayName = row.value("displayName", std::string()),
				.username = row.value("username", std::string()),
				.text = row.value("text", std::string()),
				.note = row.value("note", std::string()),
				.mediaPath = row.value("mediaPath", std::string()),
				.spam = row.value("spam", false),
				.repeatIndex = row.value("repeatIndex", 1),
				.timestamp = row.value("timestamp", std::int64_t(0)),
			});
		}
	}
	if (root.contains("channels") && root["channels"].is_array()) {
		for (const auto &row : root["channels"]) {
			data.channels.push_back({
				.date = row.value("date", std::string()),
				.time = row.value("time", std::string()),
				.peerId = row.value("peerId", std::int64_t(0)),
				.bareId = row.value("bareId", std::int64_t(0)),
				.messageId = row.value("messageId", 0),
				.channelTitle = row.value("channelTitle", std::string()),
				.channelUsername = row.value("channelUsername", std::string()),
				.title = row.value("title", std::string()),
				.link = row.value("link", std::string()),
				.note = row.value("note", std::string()),
				.extracted = row.value("extracted", std::string()),
				.views = row.value("views", 0),
				.linkCount = row.value("linkCount", 0),
				.buttonCount = row.value("buttonCount", 0),
				.spam = row.value("spam", false),
				.repeatIndex = row.value("repeatIndex", 1),
				.timestamp = row.value("timestamp", std::int64_t(0)),
			});
		}
	}
	return data;
}

void SaveData(const CollectedData &data) {
	auto speakers = json::array();
	for (const auto &row : data.speakers) {
		speakers.push_back({
			{ "date", row.date },
			{ "peerId", row.peerId },
			{ "bareId", row.bareId },
			{ "groupTitle", row.groupTitle },
			{ "userId", row.userId },
			{ "username", row.username },
			{ "displayName", row.displayName },
			{ "speakCount", row.speakCount },
			{ "rawSpeakCount", row.rawSpeakCount },
			{ "spamCount", row.spamCount },
			{ "firstSeen", row.firstSeen },
			{ "lastSpeak", row.lastSpeak },
		});
	}
	auto texts = json::array();
	for (const auto &row : data.texts) {
		texts.push_back({
			{ "date", row.date },
			{ "time", row.time },
			{ "peerId", row.peerId },
			{ "bareId", row.bareId },
			{ "messageId", row.messageId },
			{ "groupTitle", row.groupTitle },
			{ "userId", row.userId },
			{ "displayName", row.displayName },
			{ "username", row.username },
			{ "text", row.text },
			{ "note", row.note },
			{ "mediaPath", row.mediaPath },
			{ "spam", row.spam },
			{ "repeatIndex", row.repeatIndex },
			{ "timestamp", row.timestamp },
		});
	}
	auto channels = json::array();
	for (const auto &row : data.channels) {
		channels.push_back({
			{ "date", row.date },
			{ "time", row.time },
			{ "peerId", row.peerId },
			{ "bareId", row.bareId },
			{ "messageId", row.messageId },
			{ "channelTitle", row.channelTitle },
			{ "channelUsername", row.channelUsername },
			{ "title", row.title },
			{ "link", row.link },
			{ "note", row.note },
			{ "extracted", row.extracted },
			{ "views", row.views },
			{ "linkCount", row.linkCount },
			{ "buttonCount", row.buttonCount },
			{ "spam", row.spam },
			{ "repeatIndex", row.repeatIndex },
			{ "timestamp", row.timestamp },
		});
	}
	WriteJson(DataPath(), json{
		{ "speakers", speakers },
		{ "texts", texts },
		{ "channels", channels },
	});
}

TargetToggle *FindTarget(Config &config, std::int64_t peerId) {
	for (auto &target : config.targets) {
		if (target.peerId == peerId) {
			return &target;
		}
	}
	return nullptr;
}

const TargetToggle *FindTarget(const Config &config, std::int64_t peerId) {
	for (const auto &target : config.targets) {
		if (target.peerId == peerId) {
			return &target;
		}
	}
	return nullptr;
}

std::vector<BlacklistEntry> LoadBlacklist() {
	auto rows = std::vector<BlacklistEntry>();
	const auto root = ReadJson(BlacklistPath());
	if (!root.is_array()) {
		return rows;
	}
	for (const auto &row : root) {
		rows.push_back({
			.userId = row.value("userId", std::int64_t(0)),
			.displayName = row.value("displayName", std::string()),
			.source = row.value("source", std::string()),
			.addedAt = row.value("addedAt", std::string()),
		});
	}
	return rows;
}

void SaveBlacklist(const std::vector<BlacklistEntry> &rows) {
	auto array = json::array();
	for (const auto &row : rows) {
		array.push_back({
			{ "userId", row.userId },
			{ "displayName", row.displayName },
			{ "source", row.source },
			{ "addedAt", row.addedAt },
		});
	}
	WriteJson(BlacklistPath(), array);
}

} // namespace Ayu::Observer
