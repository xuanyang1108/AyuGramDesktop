#pragma once

#include "ayu/features/account_cleaner/cleaner_config.h"
#include "ayu/features/account_cleaner/cleaner_parse.h"
#include "mtproto/sender.h"
#include "base/flat_set.h"
#include "base/timer.h"
#include "data/data_chat_filters.h"
#include "data/data_types.h"

#include <rpl/event_stream.h>
#include <rpl/lifetime.h>

class PeerData;
class HistoryItem;

namespace Main {
class Session;
} // namespace Main

namespace Ayu::AccountCleaner {

enum class ProtectReason {
	None,
	Creator,
	Official,
	FollowTarget,
	Self,
};

struct ScanItem {
	PeerId peerId = PeerId(0);
	QString title;
	QString subtitle;
	ProtectReason protect = ProtectReason::None;
	bool checked = true;
};

struct BotResult {
	PeerId peerId = PeerId(0);
	QString title;
	QString username;
	QString badge;
	bool ok = false;
	bool failed = false;
	double latencySec = 0.;
};

class Engine final {
public:
	explicit Engine(not_null<Main::Session*> session);
	~Engine();

	[[nodiscard]] Config &config();
	void applySharedConfig(const Config &config);
	void persist();

	void scan(bool previewOnly);
	void startCleanup();
	void startCleanupFresh();
	void stop();
	void startBotCheck();
	void setItemChecked(PeerId peerId, bool checked);

	[[nodiscard]] not_null<Main::Session*> session() const;
	[[nodiscard]] rpl::lifetime &lifetime();
	[[nodiscard]] bool running() const;
	[[nodiscard]] const std::vector<ScanItem> &scanItems() const;
	[[nodiscard]] const std::vector<BotResult> &botResults() const;
	[[nodiscard]] int totalDialogs() const;
	[[nodiscard]] int pendingCleanup() const;
	[[nodiscard]] int protectedCount() const;
	[[nodiscard]] int botsTested() const;
	[[nodiscard]] int botsOnline() const;
	[[nodiscard]] int botsFailed() const;
	[[nodiscard]] QString status() const;
	[[nodiscard]] QStringList failedBotHandles() const;
	[[nodiscard]] rpl::producer<> changes() const;

private:
	enum class Step {
		Idle,
		LoadingDialogs,
		Cleanup,
		Follow,
		Folder,
		Archive,
		BotCheck,
		BotWait,
	};

	struct FolderJob {
		QString name;
		Data::ChatFilter::Flags flags;
	};

	void snapshotRun();
	void setStatus(QString text);
	void fire();
	void schedule(Fn<void()> next);
	void scheduleMs(crl::time delay, Fn<void()> next);
	void loadDialogsThen(Fn<void()> next);
	void collectScanItems();
	[[nodiscard]] ProtectReason protectReason(not_null<PeerData*> peer) const;
	[[nodiscard]] bool followListProtects(not_null<PeerData*> peer) const;
	void runCleanupNext();
	void cleanupPeer(not_null<PeerData*> peer, Fn<void(bool)> done);
	void removeDialogNow(not_null<PeerData*> peer);
	void deleteHistoryFully(
		not_null<PeerData*> peer,
		int attempt,
		Fn<void(bool, QString)> done);
	[[nodiscard]] bool stillProtected(not_null<PeerData*> peer) const;
	[[nodiscard]] bool benignLeaveError(const QString &type) const;
	[[nodiscard]] bool archiveEnabledFor(not_null<PeerData*> peer) const;
	[[nodiscard]] bool followedPeer(not_null<PeerData*> peer) const;
	void runFollowNext();
	void followTarget(const ParsedTarget &target, Fn<void(PeerData*)> done);
	void resolveUsername(
		const QString &username,
		Fn<void(PeerData*)> done);
	void joinResolved(not_null<PeerData*> peer, const QString &startParam, Fn<void(PeerData*)> done);
	void importInvite(const QString &hash, Fn<void(PeerData*)> done);
	void checkInvite(const QString &hash, Fn<void(PeerData*)> done);
	void startBot(not_null<PeerData*> peer, const QString &startParam, Fn<void(PeerData*)> done);
	void startFolderOrArchive();
	void saveFolders();
	void saveFolderNext();
	void archiveFollowed();
	void finishCleanup();
	void collectBots(Fn<void()> done);
	void runBotNext();
	void sendBotKeyword(not_null<PeerData*> peer);
	void finishBotWait(bool replied);
	void handleIncoming(not_null<HistoryItem*> item);
	[[nodiscard]] crl::time throttleDelay() const;
	[[nodiscard]] FilterId chooseFilterId() const;
	[[nodiscard]] PeerData *peerFromUpdates(const MTPUpdates &updates) const;

	const not_null<Main::Session*> _session;
	MTP::Sender _api;
	Config _config;
	Config _runConfig;
	std::vector<qint64> _followedPeerIds;
	base::Timer _timer;
	Step _step = Step::Idle;
	bool _previewOnly = false;
	bool _stop = false;
	std::vector<ScanItem> _scanItems;
	std::vector<ParsedTarget> _followQueue;
	std::vector<not_null<PeerData*>> _followedPeers;
	std::vector<FolderJob> _folderJobs;
	base::flat_set<FilterId> _reservedFilterIds;
	std::vector<not_null<PeerData*>> _botQueue;
	std::vector<BotResult> _botResults;
	int _cleanupIndex = 0;
	int _followIndex = 0;
	int _folderIndex = 0;
	int _botIndex = 0;
	int _cleaned = 0;
	int _cleanFailed = 0;
	int _followed = 0;
	int _followFailed = 0;
	crl::time _botSentAt = 0;
	PeerId _waitingBot = PeerId(0);
	QString _status;
	rpl::event_stream<> _changes;
	rpl::lifetime _lifetime;

};

} // namespace Ayu::AccountCleaner
