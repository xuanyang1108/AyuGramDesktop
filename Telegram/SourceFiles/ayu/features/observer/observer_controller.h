// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ayu/features/observer/observer_types.h"
#include "base/timer.h"
#include "base/weak_ptr.h"
#include "mtproto/sender.h"
#include "rpl/event_stream.h"
#include "rpl/lifetime.h"

#include <deque>
#include <set>

class HistoryItem;
class PeerData;

namespace Main {
class Session;
} // namespace Main

namespace Ayu::Observer {

class Controller final : public base::has_weak_ptr {
public:
	static Controller &Get(not_null<Main::Session*> session);
	[[nodiscard]] static Controller *TryGet(not_null<Main::Session*> session);

	void consider(not_null<HistoryItem*> item);
	void syncTargets();
	void backfillSelected();
	void backfillToday();
	void backfillPeer(std::int64_t peerId);

	[[nodiscard]] const Config &config() const;
	[[nodiscard]] const CollectedData &data() const;
	[[nodiscard]] rpl::producer<> changes() const;
	[[nodiscard]] std::vector<TargetToggle> visibleTargets() const;

	void selectPeer(std::int64_t peerId);
	void setDate(const QString &date);
	void setSpeaker(std::int64_t peerId, bool enabled);
	void setTextLog(std::int64_t peerId, bool enabled);
	void setChannelLinks(std::int64_t peerId, bool enabled);
	void setCollectEnabled(std::int64_t peerId, bool enabled);
	void setCollectFlags(std::int64_t peerId, CollectFlags flags);
	void setSpamEnabled(bool enabled);
	void setSpamThreshold(int threshold);
	void setYellowThreshold(int threshold);
	void setExcludeSpam(bool enabled);
	void setPushEnabled(bool enabled);
	void setPushPeer(not_null<PeerData*> peer);
	void setPushTarget(const QString &target);
	void setPushInterval(int minutes);
	void setPanelOpen(bool open);

	[[nodiscard]] QString exportCsv();
	[[nodiscard]] QString exportExcel();
	[[nodiscard]] QString exportExcelSplit();
	[[nodiscard]] QString exportExcelCombined();
	[[nodiscard]] QString exportBlacklist();
	[[nodiscard]] QString exportChannelLinks(std::int64_t peerId);
	void openExportDir();
	void pushNow();
	void setBotToken(const QString &token);
	void testBotPush(Fn<void(QString)> done);

	[[nodiscard]] std::vector<SpeakerRow> previewSpeakers() const;
	[[nodiscard]] std::vector<TextRow> previewTexts() const;
	[[nodiscard]] std::vector<ChannelRow> previewChannels() const;
	[[nodiscard]] std::vector<SpamHit> previewSpam() const;
	[[nodiscard]] int spamCountForSelected() const;
	[[nodiscard]] QString pushStatusText() const;
	[[nodiscard]] bool blacklisted(std::int64_t userId) const;
	[[nodiscard]] const std::vector<BlacklistEntry> &blacklist() const;
	void addBlacklist(std::int64_t userId, const QString &name, const QString &source);
	void removeBlacklist(std::int64_t userId);

private:
	explicit Controller(not_null<Main::Session*> session);

	void saveSoon();
	void saveNow();
	void bump();
	void maybePush();
	void sendNextChunk();
	void requestHistory(not_null<PeerData*> peer, int offsetId);
	[[nodiscard]] bool acceptSpeaker(not_null<HistoryItem*> item) const;
	[[nodiscard]] QString extractText(not_null<HistoryItem*> item) const;
	void collectSpeaker(not_null<HistoryItem*> item);
	void collectText(not_null<HistoryItem*> item, const QString &text);
	void collectChannel(not_null<HistoryItem*> item, const QString &text);

	const not_null<Main::Session*> _session;
	Config _config;
	CollectedData _data;
	std::vector<BlacklistEntry> _blacklist;
	MTP::Sender _api;
	base::Timer _saveTimer;
	base::Timer _pushTimer;
	base::Timer _chunkTimer;
	rpl::event_stream<> _changes;
	rpl::lifetime _lifetime;
	std::deque<QString> _pushQueue;
	int _revision = 0;
	int _pushedRevision = 0;
	std::int64_t _lastPushAt = 0;
	mtpRequestId _historyRequest = 0;
	std::set<std::pair<std::int64_t, std::int32_t>> _seen;

};

void Start(not_null<Main::Session*> session);
void NotifyNewMessage(not_null<HistoryItem*> item);

} // namespace Ayu::Observer
