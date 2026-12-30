// This file is part of AyuGram Desktop.
#pragma once

#include "data/data_peer.h"

#include <QtCore/QString>
#include <QtCore/QStringList>
#include <QtGui/QImage>

#include <map>
#include <optional>
#include <set>
#include <vector>
#include "rpl/event_stream.h"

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

struct BackendBot {
	QString id;
	QString name;
	QString username;
	QString status;
	bool isMain = false;
	int groupCount = 0;
	QString token;
	qint64 botUserId = 0;
};

struct BackendGroup {
	QString id;
	QString chatId;
	QString title;
	QString botId;
	QString botName;
	QString botUsername;
};

struct BackendConfig {
	bool linked = false;
	QString baseUrl = u"https://app.mile2026.top"_q;
	QString sessionCookie;
	QString csrfToken;
	QString adminName;
	QString adminRole;
	qint64 adminTelegramId = 0;
	QString manualKey;
	std::vector<BackendBot> bots;
	std::vector<BackendGroup> groups;
};

struct SendAsBot {
	QString token;
	QString name;
	QString username;
	qint64 botUserId = 0;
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

	QString hostedBotId;
	QString hostedGroupId;
	QString hostedBotName;
	QString hostedBotUsername;
	bool hostedLinked = false;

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
[[nodiscard]] qint64 ExtractBotUserId(const QString &token, qint64 knownId = 0);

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

	[[nodiscard]] BackendConfig backend() const;
	void setBackend(const BackendConfig &backend);

	[[nodiscard]] std::vector<SendAsBot> availableBotsForSendAs(uint64 peerKey) const;
	void addSavedBot(const SendAsBot &bot);
	void removeSavedBot(const QString &token);
	[[nodiscard]] QString boundGroupTitleForBot(const QString &token, uint64 excludePeerKey = 0) const;
	void setSelectedSendAsBot(uint64 peerKey, const QString &token, const QString &groupTitle = {});
	[[nodiscard]] QString selectedSendAsBotToken(uint64 peerKey) const;
	[[nodiscard]] std::optional<SendAsBot> selectedSendAsBot(uint64 peerKey) const;
	[[nodiscard]] rpl::producer<uint64> sendAsBotChanges() const;

	[[nodiscard]] bool isSavedBotUserId(uint64 bareUserId) const;
	[[nodiscard]] QImage botAvatar(qint64 botUserId, int sizePx) const;
	void ensureBotAvatar(const SendAsBot &bot);
	[[nodiscard]] rpl::producer<qint64> botAvatarChanges() const;

private:
	explicit Store(uint64 accountId);

	void load();
	void save() const;
	void rebuildSavedBotUserIds();
	void onBotAvatarDownloaded(qint64 botUserId, QImage image);
	[[nodiscard]] QString path() const;

	uint64 _accountId = 0;
	std::vector<GroupConfig> _groups;
	BackendConfig _backend;
	std::vector<SendAsBot> _savedBots;
	std::map<uint64, QString> _sendAsBots;
	std::map<uint64, QString> _sendAsGroupTitles;
	rpl::event_stream<uint64> _sendAsBotChanges;
	std::set<uint64> _savedBotUserIds;
	mutable std::map<qint64, QImage> _botAvatars;
	mutable std::set<qint64> _botAvatarFetching;
	mutable std::set<qint64> _botAvatarChecked;
	rpl::event_stream<qint64> _botAvatarChanges;

};

} // namespace Mile
