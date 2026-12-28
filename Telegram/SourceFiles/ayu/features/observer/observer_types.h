// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace Ayu::Observer {

enum class TargetKind {
	Group,
	Channel,
};

enum class ProxyKind {
	Socks5,
	Http,
	Mtproto,
};

struct TargetToggle {
	std::int64_t peerId = 0;
	TargetKind kind = TargetKind::Group;
	std::string title;
	bool speaker = false;
	bool textLog = false;
	bool channelLinks = false;
};

struct SpeakerRow {
	std::string date;
	std::int64_t peerId = 0;
	std::int64_t bareId = 0;
	std::string groupTitle;
	std::int64_t userId = 0;
	std::string username;
	std::string displayName;
	int speakCount = 0;
	int rawSpeakCount = 0;
	int spamCount = 0;
	std::int64_t firstSeen = 0;
	std::int64_t lastSpeak = 0;
};

struct TextRow {
	std::string date;
	std::string time;
	std::int64_t peerId = 0;
	std::int64_t bareId = 0;
	std::int32_t messageId = 0;
	std::string groupTitle;
	std::int64_t userId = 0;
	std::string displayName;
	std::string username;
	std::string text;
	bool spam = false;
	std::int64_t timestamp = 0;
};

struct ChannelRow {
	std::string date;
	std::string time;
	std::int64_t peerId = 0;
	std::int64_t bareId = 0;
	std::int32_t messageId = 0;
	std::string channelTitle;
	std::string channelUsername;
	std::string title;
	std::string link;
	bool spam = false;
	std::int64_t timestamp = 0;
};

struct SpamHit {
	std::int64_t peerId = 0;
	std::int32_t messageId = 0;
	std::string date;
	std::string time;
	std::string title;
	std::string text;
	int repeats = 0;
};

struct SpamSettings {
	bool enabled = true;
	int threshold = 3;
	bool excludeFromCounts = false;
};

struct PushSettings {
	bool enabled = false;
	std::int64_t peerId = 0;
	std::string title;
	int intervalMinutes = 30;
};

struct ProxySettings {
	ProxyKind kind = ProxyKind::Socks5;
	std::string host;
	int port = 0;
	std::string user;
	std::string password;
	bool killSwitch = false;
};

struct IdentitySettings {
	std::string deviceModel;
	std::string systemVersion;
	std::string langCode = "zh-hans";
};

struct EnvStatus {
	std::string exitIp;
	std::string region;
	std::string deviceModel;
	bool killSwitch = false;
	bool proxyReady = false;
	int latencyMs = -1;
	std::string lastError;
};

struct Config {
	std::vector<TargetToggle> targets;
	SpamSettings spam;
	PushSettings push;
	ProxySettings proxy;
	IdentitySettings identity;
	bool panelOpen = false;
	std::int64_t selectedPeerId = 0;
	std::string selectedDate;
};

struct CollectedData {
	std::vector<SpeakerRow> speakers;
	std::vector<TextRow> texts;
	std::vector<ChannelRow> channels;
	std::vector<SpamHit> spamHits;
};

} // namespace Ayu::Observer
