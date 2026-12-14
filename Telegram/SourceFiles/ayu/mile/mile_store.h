// This file is part of AyuGram Desktop.
#pragma once

#include "data/data_peer.h"

#include <QtCore/QString>
#include <QtCore/QStringList>
#include <QtGui/QImage>

#include <vector>

class QMimeData;

namespace Main {
class Session;
} // namespace Main

namespace Mile {

struct MediaRef {
	QString path;
	QString name;
	bool video = false;
	int width = 0;
	int height = 0;
};

struct TextButton {
	QString text;
	QString url;
};

struct NamedText {
	QString name;
	QString text;
	bool enabled = true;
	std::vector<MediaRef> media;
};

struct ScheduleItem {
	QString text;
	int everyMinutes = 60;
	qint64 nextAt = 0;
	bool enabled = true;
	std::vector<MediaRef> media;
};

struct MemberPoints {
	qint64 userId = 0;
	QString name;
	int points = 0;
	qint64 lastCheckin = 0;
};

struct LedgerRow {
	qint64 userId = 0;
	QString name;
	int delta = 0;
	QString reason;
	qint64 at = 0;
};

struct LevelRow {
	QString name;
	int minPoints = 0;
};

struct GroupConfig {
	uint64 peerKey = 0;
	QString chatId;
	QString token;
	QString botName;
	QString botUsername;
	bool bound = false;

	QString startText;
	bool startEnabled = false;
	std::vector<MediaRef> startMedia;
	std::vector<TextButton> startButtons;

	std::vector<NamedText> autoReplies;
	std::vector<MediaRef> autoReplyDraft;
	QString serviceChatId;
	std::vector<MediaRef> serviceMedia;
	QString broadcastText;
	std::vector<MediaRef> broadcastMedia;
	std::vector<NamedText> privateCommands;
	std::vector<NamedText> groupCommands;

	bool verifyEnabled = false;
	bool verifyJoinRequest = false;
	int verifySeconds = 180;
	QString verifyFail;
	bool verifyNeedUsername = false;
	bool verifyNeedPremium = false;
	bool verifyBioNoLink = false;
	QString verifyPrompt;
	QString verifyBanText;
	QString verifyPendingText;

	bool welcomeEnabled = false;
	QString welcomeText;
	std::vector<MediaRef> welcomeMedia;
	std::vector<TextButton> welcomeButtons;
	QString welcomeDeleteAfter;
	QString welcomeDeleteMode;

	std::vector<NamedText> keywords;
	bool filterMedia = false;
	bool filterForward = false;
	bool filterFlood = false;
	QString filterPenalty;
	bool filterDelete = true;
	bool filterAdminExempt = true;
	QString filterNotice;
	std::vector<MediaRef> filterNoticeMedia;

	bool blockLinks = false;
	bool blockForwards = false;
	bool blockMedia = false;
	QString speechPrompt;
	std::vector<MediaRef> speechPromptMedia;

	std::vector<ScheduleItem> schedules;
	std::vector<MediaRef> scheduleDraft;
	bool coldEnabled = false;
	int coldMinutes = 30;
	QString coldText;
	std::vector<MediaRef> coldMedia;

	std::vector<NamedText> rules;

	bool pointsEnabled = false;
	int pointsPerMessage = 1;
	int pointsCheckin = 10;
	std::vector<LevelRow> levels;
	std::vector<MemberPoints> members;
	std::vector<LedgerRow> ledger;

	std::vector<NamedText> archives;
	std::vector<MediaRef> archiveDraft;
	std::vector<NamedText> templates;
	std::vector<NamedText> tags;

	QString topicGroup;
	QString pushChannel;
	bool twoWay = false;
	int botRole = 0;
	QString roleToken[3];
	qint64 botUserId = 0;

	QString dailyActivity;

	QStringList logs;
};

[[nodiscard]] QString BotChatId(not_null<PeerData*> peer);
[[nodiscard]] uint64 PeerKey(not_null<PeerData*> peer);
[[nodiscard]] QString CopyIntoLibrary(const QString &sourcePath);
[[nodiscard]] QString SaveImageToLibrary(const QImage &image, const QString &stem);
[[nodiscard]] QStringList LibraryFiles();
[[nodiscard]] bool IsVideoMediaName(const QString &name);
void SetMediaFile(MediaRef *ref, const QString &path, bool copyIntoLibrary);
[[nodiscard]] bool ExternalDropPossible(const QMimeData *data);
[[nodiscard]] bool TakeExternalDrop(const QMimeData *data, MediaRef *ref);
[[nodiscard]] int AppendDroppedMedia(
	const QMimeData *data,
	std::vector<MediaRef> *files);
[[nodiscard]] bool HasMedia(const std::vector<MediaRef> &files);
[[nodiscard]] QString MediaLabel(const std::vector<MediaRef> &files);

class Store {
public:
	static Store &Get(not_null<Main::Session*> session);
	static Store &Get(uint64 accountId);

	[[nodiscard]] uint64 accountId() const;
	[[nodiscard]] GroupConfig config(uint64 peerKey) const;
	void write(uint64 peerKey, const GroupConfig &config);
	void addLog(uint64 peerKey, const QString &text);
	void noteDay(uint64 peerKey, int messages, int joins, int leaves);
	[[nodiscard]] std::vector<GroupConfig> bound() const;

private:
	explicit Store(uint64 accountId);

	void load();
	void save() const;
	[[nodiscard]] QString path() const;

	uint64 _accountId = 0;
	std::vector<GroupConfig> _groups;

};

} // namespace Mile
