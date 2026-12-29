// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ayu/features/search_collector/collector_notify.h"
#include "ayu/features/search_collector/collector_parser.h"
#include "ayu/features/search_collector/collector_types.h"
#include "base/timer.h"
#include "base/weak_ptr.h"
#include "mtproto/sender.h"

class HistoryItem;
class PeerData;

namespace Main {
class Account;
class Session;
} // namespace Main

namespace Window {
class SessionController;
} // namespace Window

namespace Ayu::SearchCollect {

class Service;

class AccountJob final : public base::has_weak_ptr {
public:
	AccountJob(uint64 userId, not_null<Service*> owner);

	[[nodiscard]] uint64 userId() const {
		return _ownerUserId;
	}
	[[nodiscard]] Settings &settings();
	[[nodiscard]] const Settings &settings() const;
	void saveSettings();
	void resetSettings();

	[[nodiscard]] const std::vector<ResultRow> &results() const {
		return _results;
	}
	[[nodiscard]] const std::vector<CollectionRecord> &records() const {
		return _records;
	}
	[[nodiscard]] std::vector<ResultRow> resultsForRun(int runId) const;
	[[nodiscard]] std::vector<ResultRow> resultsForKeyword(
		const QString &keyword) const;
	[[nodiscard]] std::vector<CollectionRecord> keywordRecords() const;
	[[nodiscard]] std::vector<CaptchaSkip> skipsForKeyword(
		const QString &keyword) const;
	void setExportDir(const QString &path);
	void exportFinishedKeywords();
	void clearResults();
	void deleteRecord(int runId);
	void deleteKeyword(const QString &keyword);

	[[nodiscard]] const Progress &progress() const {
		return _progress;
	}
	[[nodiscard]] rpl::producer<> updates() const {
		return _updates.events();
	}
	[[nodiscard]] bool running() const {
		return _running;
	}
	[[nodiscard]] bool paused() const {
		return _paused;
	}
	[[nodiscard]] bool busy() const {
		return _running || _paused;
	}
	[[nodiscard]] uint64 workerId() const {
		return _activeUserId;
	}
	[[nodiscard]] QString statusLabel() const;

	[[nodiscard]] std::vector<AccountRow> accountRows() const;
	void setWorkingAccount(uint64 userId);
	void setBackupEnabled(uint64 userId, bool enabled);
	void moveBackup(uint64 userId, int delta);
	void clearAccountFailure(uint64 userId);
	void clearAllFailures();

	void setKeepChatVisible(bool keep);
	void rememberWindow(not_null<Window::SessionController*> controller);
	void backfillAdmins(int runId = 0);
	void start(
		not_null<Window::SessionController*> controller,
		const QString &keywords);
	void pause();
	void resume();
	void stop();
	void sendTest(Fn<void(bool ok, const QString &detail)> done);

private:
	enum class Phase {
		Idle,
		ResolveBot,
		SendKeyword,
		WaitReply,
		ClickCategory,
		WaitCategory,
		ClickNext,
		WaitPage,
		FetchAdmin,
		Finished,
	};

	struct Bind {
		explicit Bind(not_null<Main::Session*> session);
		const not_null<Main::Session*> session;
		MTP::Sender api;
		rpl::lifetime lifetime;

	};

	void log(const QString &line);
	void publish();
	void arm(crl::time delay, Fn<void()> action);
	void onTimer();
	void onQuiet();
	void enter(Phase phase);
	void bindSession(not_null<Main::Session*> session);
	void dropPeer();
	[[nodiscard]] Main::Account *accountFor(uint64 userId) const;
	[[nodiscard]] std::vector<not_null<Main::Account*>> healthyAccounts() const;
	[[nodiscard]] int healthyBackups() const;
	[[nodiscard]] QString accountLabel(uint64 userId) const;
	[[nodiscard]] QString checkpointText() const;
	[[nodiscard]] bool failed(uint64 userId) const;
	[[nodiscard]] bool disabled(uint64 userId) const;
	void rememberFailure(uint64 userId, const QString &reason);
	void failover(const QString &reason, const QString &code);
	void failoverNow(const QString &reason, const QString &code);
	void switchTo(not_null<Main::Account*> account, Phase next);
	void notice(
		bool enabled,
		Main::Session *session,
		const QString &text);
	void revealPeer();
	void checkSentFailed();
	void onMessage(not_null<HistoryItem*> item);
	void adoptReply(not_null<HistoryItem*> item);
	void resolveBot();
	void beginBotSearch();
	void sendKeyword();
	void clickCategory();
	void afterCategorySettle();
	void clickNext();
	void afterPageSettle();
	void collectPage(bool fromCategory);
	void finishCategory();
	void finishBotKeyword(bool counted = true);
	void handleCaptcha(not_null<HistoryItem*> item);
	void afterCaptchaClick();
	void skipCaptcha();
	void beginUrlVerify(const UrlVerify &verify);
	void finishUrlVerify(bool ok);
	void noteCaptchaSkip(const QString &reason);
	void advanceCategory();
	void resetHomeNav();
	[[nodiscard]] bool searchReplyReady() const;
	void finishRun(bool completed);
	void enqueueAdmins(int fromIndex);
	void fetchNextAdmin();
	void continueAfterAdmins();
	void applyAdmins(int index, const QString &humans, const QString &bots);
	void loadAdmins(int index, not_null<PeerData*> peer);
	void noteHiddenAdmins(int index, not_null<PeerData*> peer, const QString &status);
	void handleApiFail(const QString &type, Phase retry);
	[[nodiscard]] int randomDelay(int minSeconds, int maxSeconds) const;
	void rebuildLinkIndex();
	void persist();
	void recountRecords();
	void finishCurrentRecord(const QString &status);
	void noteBotKeywordDone();
	void noteSearchStageDone();
	void sendFinishedExcel(Main::Session *session);
	void noteTypeCount(Category type, bool kept, bool duplicate);
	[[nodiscard]] CollectionRecord *currentRecord();
	void countRunItems(
		const QString &bot,
		const QString &keyword,
		int &groups,
		int &channels) const;

	not_null<Service*> _owner;
	uint64 _ownerUserId = 0;
	std::vector<CollectionRecord> _records;
	std::vector<ResultRow> _results;
	int _nextRunId = 0;
	int _currentRunId = 0;
	int _countRunId = 0;
	bool _searchStageLogged = false;
	std::vector<QString> _finishedBots;
	std::vector<QString> _captchaSkippedBots;
	std::vector<CaptchaSkip> _skips;
	QHash<QString, int> _captchaStreak;
	QHash<QString, QStringList> _botSkippedKeywords;
	QHash<QString, int> _botDoneKeywords;
	int _captchaTries = 0;
	bool _captchaPending = false;
	bool _urlVerify = false;
	QString _verifyBot;
	QString _verifyParam;
	PeerId _searchPeerId = 0;
	PeerId _verifyPeerId = 0;
	QSet<QString> _links;
	QSet<QString> _historyLinks;
	int _nextId = 0;
	Progress _progress;
	rpl::event_stream<> _updates;
	Notifier _notifier;

	bool _running = false;
	bool _paused = false;
	bool _keepChat = true;
	bool _failoverQueued = false;
	bool _lockedResult = false;
	bool _categoryChanged = false;
	bool _plainCatalog = false;
	bool _returningHome = false;
	bool _triedHomeForCategory = false;
	int _settleRetries = 0;
	Phase _phase = Phase::Idle;
	base::weak_ptr<Window::SessionController> _controller;
	std::unique_ptr<Bind> _bind;
	rpl::lifetime _switchLifetime;

	std::vector<QString> _keywords;
	std::vector<BotEntry> _bots;
	std::vector<Category> _categories;
	int _botIndex = 0;
	int _keywordIndex = 0;
	int _categoryIndex = 0;
	int _page = 0;
	uint64 _activeUserId = 0;
	PeerId _peerId = 0;
	MsgId _sentId;
	MsgId _resultId;
	TimeId _sentAt = 0;
	QString _fingerprint;
	QString _categoryData;
	mtpRequestId _requestId = 0;
	Fn<void()> _onTimer;
	base::Timer _timer;
	base::Timer _quiet;
	crl::time _startedAt = 0;
	int _botsQueried = 0;
	bool _adminOnly = false;
	Phase _afterAdmins = Phase::Idle;
	std::vector<int> _adminQueue;

};

class Service final : public base::has_weak_ptr {
public:
	static Service &Instance();

	[[nodiscard]] Settings &settings() {
		return _settings;
	}
	[[nodiscard]] const Settings &settings() const {
		return _settings;
	}
	void saveSettings();
	void resetSettings();

	void selectAccount(uint64 userId);
	[[nodiscard]] uint64 selectedAccount() const {
		return _selectedUserId;
	}
	[[nodiscard]] AccountJob &job(uint64 userId);
	[[nodiscard]] AccountJob &selectedJob();
	[[nodiscard]] bool accountIdle(uint64 userId) const;
	[[nodiscard]] QString accountStatus(uint64 userId) const;

	[[nodiscard]] const std::vector<ResultRow> &results() const;
	[[nodiscard]] const std::vector<CollectionRecord> &records() const;
	[[nodiscard]] std::vector<ResultRow> resultsForKeyword(
		const QString &keyword) const;
	[[nodiscard]] std::vector<CollectionRecord> keywordRecords() const;
	[[nodiscard]] std::vector<CaptchaSkip> skipsForKeyword(
		const QString &keyword) const;
	void setExportDir(const QString &path);
	void clearResults();
	void deleteKeyword(const QString &keyword);

	[[nodiscard]] const Progress &progress() const;
	[[nodiscard]] rpl::producer<> updates() const {
		return _updates.events();
	}
	void noteJobUpdate();
	[[nodiscard]] bool running() const;

	[[nodiscard]] std::vector<AccountRow> accountRows() const;
	void setWorkingAccount(uint64 userId);
	void setBackupEnabled(uint64 userId, bool enabled);
	void moveBackup(uint64 userId, int delta);
	void clearAccountFailure(uint64 userId);
	void clearAllFailures();

	void setKeepChatVisible(bool keep);
	void rememberWindow(not_null<Window::SessionController*> controller);
	void start(
		not_null<Window::SessionController*> controller,
		const QString &keywords);
	void pause();
	void resume();
	void stop();
	void sendTest(Fn<void(bool ok, const QString &detail)> done);
	void bindNotifyBot(Fn<void(bool ok, const QString &detail)> done);

	[[nodiscard]] Main::Account *accountFor(uint64 userId) const;
	[[nodiscard]] QString accountLabel(uint64 userId) const;
	[[nodiscard]] QString exportAccountName() const;

private:
	Service();

	Settings _settings;
	uint64 _selectedUserId = 0;
	std::vector<std::unique_ptr<AccountJob>> _jobs;
	rpl::event_stream<> _updates;
	Progress _emptyProgress;
	std::vector<ResultRow> _emptyResults;
	std::vector<CollectionRecord> _emptyRecords;
};

} // namespace Ayu::SearchCollect
