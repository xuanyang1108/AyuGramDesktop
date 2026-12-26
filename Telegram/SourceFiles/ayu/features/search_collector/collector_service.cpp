// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/search_collector/collector_service.h"

#include "ayu/features/search_collector/collector_export.h"
#include "ayu/features/search_collector/collector_parser.h"
#include "ayu/features/search_collector/collector_section.h"
#include "ayu/features/search_collector/collector_storage.h"
#include "api/api_chat_participants.h"
#include "api/api_common.h"
#include "apiwrap.h"
#include "base/unixtime.h"
#include "core/application.h"
#include "data/data_changes.h"
#include "data/data_channel.h"
#include "data/data_chat.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "history/history.h"
#include "history/history_item.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "mtproto/mtproto_response.h"
#include "window/window_controller.h"
#include "window/window_session_controller.h"

#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QPointer>
#include <QtCore/QStringList>
#include <QtCore/QRandomGenerator>
#include <QtCore/QRegularExpression>
#include <QtCore/QHash>
#include <QtCore/QSet>

#include <algorithm>

namespace Ayu::SearchCollect {
namespace {

constexpr auto kReplyWait = crl::time(45000);
constexpr auto kSettle = crl::time(1800);
constexpr auto kSettleRetries = 2;

struct Failure {
	bool fatal = false;
	QString reason;
	int floodSeconds = 0;
};

[[nodiscard]] int FloodSeconds(const QString &type) {
	for (const auto prefix : { u"FLOOD_WAIT_"_q, u"FLOOD_PREMIUM_WAIT_"_q }) {
		if (type.startsWith(prefix)) {
			return type.mid(prefix.size()).toInt();
		}
	}
	return 0;
}

[[nodiscard]] Failure Classify(const QString &type, int threshold) {
	auto result = Failure();
	const auto upper = type.toUpper();
	if (upper.contains(u"FROZEN"_q)) {
		result.fatal = true;
		result.reason = u"冻结"_q;
	} else if (upper == u"USER_DEACTIVATED_BAN"_q
		|| upper == u"USER_DEACTIVATED"_q) {
		result.fatal = true;
		result.reason = u"封禁"_q;
	} else if (upper == u"AUTH_KEY_UNREGISTERED"_q
		|| upper == u"SESSION_REVOKED"_q
		|| upper == u"SESSION_EXPIRED"_q
		|| upper == u"AUTH_KEY_INVALID"_q) {
		result.fatal = true;
		result.reason = u"掉线"_q;
	} else if (upper == u"PEER_FLOOD"_q) {
		result.fatal = true;
		result.reason = u"频控"_q;
	} else if (upper == u"USER_BANNED_IN_CHANNEL"_q
		|| upper == u"CHAT_WRITE_FORBIDDEN"_q
		|| upper == u"USER_RESTRICTED"_q) {
		result.fatal = true;
		result.reason = u"受限"_q;
	} else if (const auto seconds = FloodSeconds(type)) {
		result.floodSeconds = seconds;
		if (seconds > std::max(0, threshold)) {
			result.fatal = true;
			result.reason = u"频控"_q;
		}
	}
	return result;
}

[[nodiscard]] bool HiddenParticipants(const QString &type) {
	return type == u"CHAT_ADMIN_REQUIRED"_q
		|| type == u"CHANNEL_PRIVATE"_q
		|| type == u"USER_NOT_PARTICIPANT"_q
		|| type == u"PARTICIPANTS_HIDDEN"_q
		|| type == u"CHAT_FORBIDDEN"_q;
}

[[nodiscard]] QString CleanUsername(QString username) {
	username = username.trimmed();
	if (username.startsWith(u'@')) {
		username.remove(0, 1);
	}
	return username;
}

[[nodiscard]] std::vector<QString> KeywordsFrom(const QString &text) {
	auto result = std::vector<QString>();
	for (auto line : text.split(u'\n')) {
		line = line.trimmed();
		if (!line.isEmpty()) {
			result.push_back(line);
		}
	}
	return result;
}

struct LinkTarget {
	QString username;
	QString invite;
	ChannelId channelId = 0;
};

[[nodiscard]] LinkTarget ParseCollectLink(const QString &link) {
	auto path = NormalizeLink(link);
	if (path.startsWith(u"https://"_q)) {
		path = path.mid(8);
	}
	if (path.startsWith(u"t.me/"_q)) {
		path = path.mid(5);
	}
	auto target = LinkTarget();
	if (path.startsWith(u"+"_q)) {
		target.invite = path.mid(1);
	} else if (path.startsWith(u"joinchat/"_q)) {
		target.invite = path.mid(9);
	} else if (path.startsWith(u"c/"_q)) {
		target.channelId = ChannelId(path.mid(2).section(u'/', 0, 0).toULongLong());
	} else {
		target.username = path.section(u'/', 0, 0);
	}
	return target;
}

[[nodiscard]] QString IdText(not_null<UserData*> user) {
	return QString::number(peerToUser(user->id).bare);
}

[[nodiscard]] QString PersonText(
		not_null<UserData*> user,
		const QString &rank) {
	auto text = user->name() + u"("_q;
	const auto username = user->username();
	if (!username.isEmpty()) {
		text += u"@"_q + username + u", "_q;
	}
	text += IdText(user);
	if (!rank.isEmpty()) {
		text += u", "_q + rank;
	}
	text += u")"_q;
	return text;
}

[[nodiscard]] QString AboutMentions(const QString &about) {
	static const QRegularExpression kUser(
		u"@[A-Za-z][A-Za-z0-9_]{3,31}"_q);
	auto found = QStringList();
	auto match = kUser.globalMatch(about);
	while (match.hasNext()) {
		const auto name = match.next().captured();
		if (!found.contains(name, Qt::CaseInsensitive)) {
			found.push_back(name);
		}
	}
	if (found.isEmpty()) {
		return u"管理员列表隐藏/不可见"_q;
	}
	return u"管理员列表隐藏/不可见；简介提及: "_q + found.join(u' ');
}

[[nodiscard]] QString ElapsedText(crl::time started) {
	const auto seconds = int((crl::now() - started) / 1000);
	if (seconds < 60) {
		return u"%1 秒"_q.arg(seconds);
	}
	return u"%1 分 %2 秒"_q.arg(seconds / 60).arg(seconds % 60);
}

} // namespace

Service::Bind::Bind(not_null<Main::Session*> session)
: session(session)
, api(&session->mtp()) {
}

Service &Service::Instance() {
	static auto service = Service();
	return service;
}

Service::Service()
: _settings(LoadSettings()) {
	const auto saved = LoadCollector();
	_records = saved.records;
	_results = saved.items;
	_timer.setCallback([=] { onTimer(); });
	_quiet.setCallback([=] { onQuiet(); });
	rebuildLinkIndex();
	for (const auto &row : _results) {
		_nextId = std::max(_nextId, row.id);
	}
	for (const auto &record : _records) {
		_nextRunId = std::max(_nextRunId, record.id);
	}
}

void Service::persist() {
	recountRecords();
	SaveCollector({ _records, _results });
}

void Service::recountRecords() {
	for (auto &record : _records) {
		record.groupCount = 0;
		record.channelCount = 0;
		record.totalCount = 0;
		for (const auto &row : _results) {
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
}

CollectionRecord *Service::currentRecord() {
	for (auto &record : _records) {
		if (record.id == _currentRunId) {
			return &record;
		}
	}
	return nullptr;
}

void Service::finishCurrentRecord(const QString &status) {
	if (const auto record = currentRecord()) {
		record->status = status;
		record->finishedAt = QDateTime::currentSecsSinceEpoch();
	}
	_currentRunId = 0;
}

std::vector<ResultRow> Service::resultsForRun(int runId) const {
	auto rows = std::vector<ResultRow>();
	for (const auto &row : _results) {
		if (row.runId == runId) {
			rows.push_back(row);
		}
	}
	return rows;
}

std::vector<ResultRow> Service::resultsForKeyword(const QString &keyword) const {
	auto rows = std::vector<ResultRow>();
	const auto key = keyword.trimmed();
	for (const auto &row : _results) {
		if (row.keyword.trimmed().compare(key, Qt::CaseInsensitive) == 0) {
			rows.push_back(row);
		}
	}
	return rows;
}

std::vector<CollectionRecord> Service::keywordRecords() const {
	struct Bucket {
		CollectionRecord record;
		QSet<int> runs;
		QStringList bots;
	};
	auto order = QStringList();
	auto buckets = QHash<QString, Bucket>();
	for (const auto &row : _results) {
		const auto key = row.keyword.trimmed().toLower();
		if (key.isEmpty()) {
			continue;
		}
		if (!buckets.contains(key)) {
			order.push_back(key);
			buckets[key].record.keywords = row.keyword.trimmed();
		}
		auto &bucket = buckets[key];
		bucket.runs.insert(row.runId);
		const auto bot = row.bot.trimmed();
		if (!bot.isEmpty() && !bucket.bots.contains(bot, Qt::CaseInsensitive)) {
			bucket.bots.push_back(bot);
		}
		if (row.type == Category::Group) {
			++bucket.record.groupCount;
		} else if (row.type == Category::Channel) {
			++bucket.record.channelCount;
		}
		++bucket.record.totalCount;
		bucket.record.id = std::max(bucket.record.id, row.runId);
	}
	for (const auto &record : _records) {
		for (const auto &part : record.keywords.split(u'、', Qt::SkipEmptyParts)) {
			const auto key = part.trimmed().toLower();
			if (!buckets.contains(key)) {
				continue;
			}
			auto &bucket = buckets[key];
			if (record.startedAt >= bucket.record.startedAt) {
				bucket.record.startedAt = record.startedAt;
				bucket.record.finishedAt = record.finishedAt;
				bucket.record.id = std::max(bucket.record.id, record.id);
			}
		}
	}
	auto result = std::vector<CollectionRecord>();
	for (auto i = order.size() - 1; i >= 0; --i) {
		auto &bucket = buckets[order[i]];
		bucket.record.bots = bucket.bots.join(u", "_q);
		bucket.record.status = (bucket.runs.size() > 1)
			? u"更新"_q
			: u"首采"_q;
		result.push_back(bucket.record);
	}
	std::sort(result.begin(), result.end(), [](const auto &a, const auto &b) {
		return a.startedAt > b.startedAt;
	});
	return result;
}

void Service::setExportDir(const QString &path) {
	_settings.exportDir = path.trimmed();
	saveSettings();
}

void Service::exportFinishedKeywords() {
	const auto dirPath = _settings.exportDir.trimmed();
	if (dirPath.isEmpty()) {
		return;
	}
	if (!QDir().mkpath(dirPath)) {
		log(u"无法创建自动保存目录"_q);
		return;
	}
	auto seen = QSet<QString>();
	for (const auto &keyword : _keywords) {
		const auto key = keyword.trimmed().toLower();
		if (key.isEmpty() || seen.contains(key)) {
			continue;
		}
		seen.insert(key);
		const auto rows = resultsForKeyword(keyword);
		if (rows.empty()) {
			continue;
		}
		auto latest = 0;
		auto runs = QSet<int>();
		for (const auto &row : rows) {
			runs.insert(row.runId);
			latest = std::max(latest, row.runId);
		}
		const auto name = ExportFileName(rows, keyword);
		const auto path = QDir(dirPath).filePath(name);
		if (WriteExportFile(
				path,
				BuildXlsx(rows, latest, runs.size() > 1))) {
			log(u"已自动保存 "_q + path);
		} else {
			log(u"自动保存失败："_q + path);
		}
	}
}

void Service::deleteKeyword(const QString &keyword) {
	const auto key = keyword.trimmed();
	_results.erase(
		std::remove_if(_results.begin(), _results.end(), [&](const ResultRow &row) {
			return row.keyword.trimmed().compare(key, Qt::CaseInsensitive) == 0;
		}),
		_results.end());
	rebuildLinkIndex();
	persist();
	publish();
}

void Service::deleteRecord(int runId) {
	_results.erase(
		std::remove_if(_results.begin(), _results.end(), [&](const ResultRow &row) {
			return row.runId == runId;
		}),
		_results.end());
	_records.erase(
		std::remove_if(
			_records.begin(),
			_records.end(),
			[&](const CollectionRecord &record) {
				return record.id == runId;
			}),
		_records.end());
	rebuildLinkIndex();
	persist();
	publish();
}

void Service::saveSettings() {
	SaveSettings(_settings);
	publish();
}

void Service::resetSettings() {
	const auto accounts = _settings.accounts;
	const auto notify = _settings.notify;
	_settings = DefaultSettings();
	_settings.accounts = accounts;
	_settings.notify = notify;
	saveSettings();
}

void Service::clearResults() {
	_results.clear();
	_records.clear();
	_links.clear();
	_nextId = 0;
	_nextRunId = 0;
	_currentRunId = 0;
	_progress.collected = 0;
	_progress.kept = 0;
	_progress.skippedDupes = 0;
	_progress.rawGroups = 0;
	_progress.rawChannels = 0;
	_progress.dedupedGroups = 0;
	_progress.dedupedChannels = 0;
	_progress.finalGroups = 0;
	_progress.finalChannels = 0;
	_progress.historyDedupedGroups = 0;
	_progress.historyDedupedChannels = 0;
	_progress.hasHistoryContext = false;
	_progress.byType = {};
	_plainCatalog = false;
	persist();
	publish();
}

void Service::rebuildLinkIndex() {
	_links.clear();
	for (const auto &row : _results) {
		_links.insert(NormalizeLink(row.link));
	}
}

void Service::setKeepChatVisible(bool keep) {
	_keepChat = keep;
}

void Service::rememberWindow(not_null<Window::SessionController*> controller) {
	_controller = controller;
}

void Service::log(const QString &line) {
	const auto stamp = QDateTime::currentDateTime().toString(u"HH:mm:ss"_q);
	_progress.log.push_back(stamp + u"  "_q + line);
	if (_progress.log.size() > 400) {
		_progress.log.erase(
			_progress.log.begin(),
			_progress.log.begin() + 80);
	}
}

void Service::publish() {
	_progress.running = _running;
	_progress.paused = _paused;
	_progress.maxPages = std::max(0, _settings.maxPages);
	_progress.page = _page;
	_progress.backupsLeft = healthyBackups();
	_progress.accountLine = _activeUserId
		? u"当前工作号：%1 · 备用号剩余 %2 个"_q
			.arg(accountLabel(_activeUserId))
			.arg(_progress.backupsLeft)
		: u"当前工作号：未选择"_q;
	if (_keywordIndex >= 0 && _keywordIndex < _keywords.size()) {
		_progress.keyword = _keywords[_keywordIndex];
	}
	if (_botIndex >= 0 && _botIndex < int(_bots.size())) {
		_progress.botTitle = _bots[_botIndex].title.isEmpty()
			? _bots[_botIndex].username
			: _bots[_botIndex].title;
	}
	if (_categoryIndex >= 0 && _categoryIndex < int(_categories.size())) {
		_progress.categoryLabel = CategoryLabel(_categories[_categoryIndex]);
	}
	_progress.bots.clear();
	for (auto i = 0; i < int(_bots.size()); ++i) {
		auto status = BotStatus();
		status.username = _bots[i].username;
		status.title = _bots[i].title;
		const auto finished = ranges::contains(
			_finishedBots,
			_bots[i].username);
		if (finished || (!_running && _progress.completed)) {
			auto groups = 0;
			auto channels = 0;
			countRunItems(_bots[i].username, QString(), groups, channels);
			status.state = u"✅"_q;
			status.detail = _progress.hasHistoryContext
				? u"已完成（去重后新增 群 %1 / 频道 %2）"_q
					.arg(groups)
					.arg(channels)
				: u"已完成（群 %1 / 频道 %2）"_q
					.arg(groups)
					.arg(channels);
		} else if (i == _botIndex && _running) {
			status.state = _paused ? u"已暂停"_q : u"进行中"_q;
			status.detail = _progress.keyword;
		} else {
			status.state = u"待加入"_q;
		}
		_progress.bots.push_back(std::move(status));
	}
	_updates.fire({});
}

void Service::arm(crl::time delay, Fn<void()> action) {
	if (!_running || _paused) {
		_onTimer = std::move(action);
		return;
	}
	if (delay <= 0) {
		crl::on_main([
			weak = base::make_weak(this),
			action = std::move(action)
		] {
			if (!weak || !weak->_running || weak->_paused) {
				return;
			}
			action();
		});
		return;
	}
	_onTimer = std::move(action);
	_timer.callOnce(delay);
}

void Service::onTimer() {
	if (!_running || _paused) {
		return;
	}
	auto action = std::move(_onTimer);
	_onTimer = nullptr;
	if (action) {
		action();
	}
}

void Service::onQuiet() {
	if (!_running || _paused) {
		return;
	}
	if (_phase == Phase::WaitReply) {
		if (!searchReplyReady()) {
			return;
		}
		enter(Phase::ClickCategory);
	} else if (_phase == Phase::WaitCategory) {
		afterCategorySettle();
	} else if (_phase == Phase::WaitPage) {
		afterPageSettle();
	}
}

bool Service::searchReplyReady() const {
	if (!_bind || !_resultId || !_peerId) {
		return false;
	}
	const auto item = _bind->session->data().message(
		FullMsgId(_peerId, _resultId));
	if (!item) {
		return false;
	}
	const auto text = item->originalText().text;
	if (text.contains(u"人机验证"_q) || text.contains(u"请点击下方按钮"_q)) {
		return false;
	}
	const auto buttons = ReadButtons(item);
	if (!FindCategoryButtons(buttons).empty()
		|| FindNextButton(buttons, _page, text)
		|| MessageHasResultLinks(item)) {
		return true;
	}
	for (const auto &line : text.split(u'\n')) {
		const auto trimmed = line.trimmed();
		if (trimmed.startsWith(u"📢"_q)
			|| trimmed.startsWith(u"📣"_q)
			|| trimmed.startsWith(u"👥"_q)
			|| trimmed.startsWith(u"👤"_q)
			|| trimmed.startsWith(u"🎬"_q)
			|| trimmed.startsWith(u"🎥"_q)
			|| trimmed.startsWith(u"🖼"_q)
			|| trimmed.startsWith(u"📷"_q)
			|| trimmed.startsWith(u"🎧"_q)
			|| trimmed.startsWith(u"🎵"_q)
			|| trimmed.startsWith(u"💬"_q)
			|| trimmed.startsWith(u"📝"_q)
			|| trimmed.startsWith(u"🤖"_q)
			|| trimmed.startsWith(u"📁"_q)
			|| trimmed.startsWith(u"📄"_q)
			|| trimmed.startsWith(u"🗂"_q)) {
			return true;
		}
	}
	return false;
}

int Service::randomDelay(int minSeconds, int maxSeconds) const {
	auto minValue = minSeconds;
	auto maxValue = maxSeconds;
	if (maxValue < minValue) {
		std::swap(minValue, maxValue);
	}
	if (minValue < 0) {
		minValue = 0;
	}
	if (maxValue < 0) {
		maxValue = 0;
	}
	if (minValue == maxValue) {
		return minValue;
	}
	return minValue + int(QRandomGenerator::global()->bounded(
		maxValue - minValue + 1));
}

Main::Account *Service::accountFor(uint64 userId) const {
	if (!Core::App().domain().started()) {
		return nullptr;
	}
	for (const auto account : Core::App().domain().orderedAccounts()) {
		if (account->sessionExists()
			&& account->session().userId().bare == userId) {
			return account.get();
		}
	}
	return nullptr;
}

bool Service::failed(uint64 userId) const {
	for (const auto &item : _settings.accounts.failed) {
		if (item.userId == userId) {
			return true;
		}
	}
	return false;
}

bool Service::disabled(uint64 userId) const {
	return ranges::contains(_settings.accounts.disabled, userId);
}

std::vector<not_null<Main::Account*>> Service::healthyAccounts() const {
	auto result = std::vector<not_null<Main::Account*>>();
	const auto push = [&](uint64 userId) {
		if (!userId || failed(userId) || disabled(userId)) {
			return;
		}
		const auto account = accountFor(userId);
		if (!account || !account->sessionExists()) {
			return;
		}
		if (account->session().frozen()) {
			return;
		}
		for (const auto existing : result) {
			if (static_cast<Main::Account*>(existing) == account) {
				return;
			}
		}
		result.push_back(account);
	};
	push(_settings.accounts.workingUserId);
	for (const auto id : _settings.accounts.backupOrder) {
		push(id);
	}
	if (Core::App().domain().started()) {
		for (const auto account : Core::App().domain().orderedAccounts()) {
			if (account->sessionExists()) {
				push(account->session().userId().bare);
			}
		}
	}
	return result;
}

int Service::healthyBackups() const {
	auto count = 0;
	for (const auto account : healthyAccounts()) {
		if (account->session().userId().bare != _activeUserId) {
			++count;
		}
	}
	return count;
}

QString Service::accountLabel(uint64 userId) const {
	if (const auto account = accountFor(userId)) {
		const auto user = account->session().user();
		auto text = user->name();
		if (const auto username = user->username(); !username.isEmpty()) {
			text += u" (@"_q + username + u")"_q;
		}
		return text;
	}
	return QString::number(userId);
}

QString Service::checkpointText() const {
	const auto keyword = _progress.keyword.isEmpty()
		? u"-"_q
		: _progress.keyword;
	const auto bot = (_botIndex >= 0 && _botIndex < int(_bots.size()))
		? _bots[_botIndex].username
		: u"-"_q;
	const auto category = _progress.categoryLabel.isEmpty()
		? u"-"_q
		: _progress.categoryLabel;
	return u"关键词「%1」· @%2 · %3 · 第 %4 页"_q
		.arg(keyword)
		.arg(bot)
		.arg(category)
		.arg(std::max(1, _page));
}

void Service::rememberFailure(uint64 userId, const QString &reason) {
	for (auto &item : _settings.accounts.failed) {
		if (item.userId == userId) {
			item.reason = reason;
			saveSettings();
			return;
		}
	}
	_settings.accounts.failed.push_back({ userId, reason });
	saveSettings();
}

std::vector<AccountRow> Service::accountRows() const {
	auto rows = std::vector<AccountRow>();
	auto seen = QSet<uint64>();
	const auto pushAccount = [&](not_null<Main::Account*> account) {
		if (!account->sessionExists()) {
			return;
		}
		const auto user = account->session().user();
		const auto userId = peerToUser(user->id).bare;
		if (seen.contains(userId)) {
			return;
		}
		seen.insert(userId);
		auto row = AccountRow();
		row.userId = userId;
		row.name = user->name();
		row.username = user->username();
		row.phone = user->phone();
		row.loggedIn = true;
		row.working = (userId == _settings.accounts.workingUserId);
		row.backup = !row.working && !disabled(userId);
		if (failed(userId)) {
			row.badge = AccountBadge::Failed;
			for (const auto &item : _settings.accounts.failed) {
				if (item.userId == userId) {
					row.reason = item.reason;
				}
			}
		} else if (!row.loggedIn) {
			row.badge = AccountBadge::Offline;
		} else if (disabled(userId)) {
			row.badge = AccountBadge::Disabled;
		} else if (_running && userId == _activeUserId) {
			row.badge = AccountBadge::Working;
		} else {
			row.badge = AccountBadge::Standby;
		}
		rows.push_back(std::move(row));
	};
	if (Core::App().domain().started()) {
		for (const auto account : Core::App().domain().orderedAccounts()) {
			pushAccount(account);
		}
	}
	return rows;
}

void Service::setWorkingAccount(uint64 userId) {
	_settings.accounts.workingUserId = userId;
	_settings.accounts.disabled.erase(
		ranges::remove(_settings.accounts.disabled, userId),
		_settings.accounts.disabled.end());
	_settings.accounts.backupOrder.erase(
		ranges::remove(_settings.accounts.backupOrder, userId),
		_settings.accounts.backupOrder.end());
	saveSettings();
}

void Service::setBackupEnabled(uint64 userId, bool enabled) {
	if (userId == _settings.accounts.workingUserId) {
		return;
	}
	auto &disabled = _settings.accounts.disabled;
	auto &order = _settings.accounts.backupOrder;
	disabled.erase(ranges::remove(disabled, userId), disabled.end());
	if (!enabled) {
		disabled.push_back(userId);
		order.erase(ranges::remove(order, userId), order.end());
	} else if (!ranges::contains(order, userId)) {
		order.push_back(userId);
	}
	saveSettings();
}

void Service::moveBackup(uint64 userId, int delta) {
	auto &order = _settings.accounts.backupOrder;
	const auto it = ranges::find(order, userId);
	if (it == order.end()) {
		return;
	}
	const auto index = int(it - order.begin());
	const auto next = index + delta;
	if (next < 0 || next >= int(order.size())) {
		return;
	}
	std::swap(order[index], order[next]);
	saveSettings();
}

void Service::clearAccountFailure(uint64 userId) {
	auto &failed = _settings.accounts.failed;
	failed.erase(
		ranges::remove(
			failed,
			userId,
			&FailedAccount::userId),
		failed.end());
	saveSettings();
}

void Service::clearAllFailures() {
	_settings.accounts.failed.clear();
	saveSettings();
}

void Service::notice(
		bool enabled,
		Main::Session *session,
		const QString &text) {
	if (!_settings.notify.enabled || !enabled) {
		return;
	}
	_notifier.send(_settings, session, text, [=](bool ok, const QString &detail) {
		log(ok ? u"通知已发送"_q : detail);
		publish();
	});
}

void Service::bindSession(not_null<Main::Session*> session) {
	_bind = std::make_unique<Bind>(session);
	_activeUserId = session->userId().bare;
	session->changes().messageUpdates(
		Data::MessageUpdate::Flag::NewAdded
		| Data::MessageUpdate::Flag::Edited
		| Data::MessageUpdate::Flag::ReplyMarkup
	) | rpl::on_next([=](const Data::MessageUpdate &update) {
		onMessage(update.item);
	}, _bind->lifetime);
	session->account().sessionChanges(
	) | rpl::on_next([=](Main::Session *current) {
		if (!current && _running && _activeUserId == session->userId().bare) {
			failover(u"掉线"_q, u"SESSION"_q);
		}
	}, _bind->lifetime);
}

void Service::dropPeer() {
	if (_bind && _requestId) {
		_bind->api.request(base::take(_requestId)).cancel();
	}
	_peerId = 0;
	_sentId = 0;
	_resultId = 0;
	_lockedResult = false;
	_fingerprint.clear();
}

void Service::failover(const QString &reason, const QString &code) {
	if (_failoverQueued || !_running) {
		return;
	}
	_failoverQueued = true;
	const auto weak = base::make_weak(this);
	crl::on_main([=] {
		if (weak) {
			weak->failoverNow(reason, code);
		}
	});
}

void Service::failoverNow(const QString &reason, const QString &code) {
	_failoverQueued = false;
	if (!_running) {
		return;
	}
	const auto failedId = _activeUserId;
	const auto detail = reason + u" ("_q + code + u")"_q;
	rememberFailure(failedId, detail);
	log(u"工作号异常：%1 %2"_q.arg(accountLabel(failedId)).arg(detail));
	dropPeer();
	_bind = nullptr;
	const auto next = [&]() -> Main::Account* {
		for (const auto account : healthyAccounts()) {
			if (account->session().userId().bare != failedId) {
				return account.get();
			}
		}
		return nullptr;
	}();
	if (!next) {
		_paused = true;
		_progress.paused = true;
		_progress.waitingAccounts = true;
		_progress.headline = u"备用号已用尽，任务已暂停"_q;
		log(u"没有健康的备用号，已暂停。补充账号后点继续"_q);
		notice(
			_settings.notify.onExhausted,
			nullptr,
			u"【搜索采集】备用号已用尽，任务已暂停\n已安全保存 %1 条结果（去重后 %2）\n请补充或更换账号后点击继续\n进度：%3"_q
				.arg(_progress.collected)
				.arg(_progress.kept)
				.arg(checkpointText()));
		publish();
		return;
	}
	const auto left = [&] {
		auto count = 0;
		for (const auto account : healthyAccounts()) {
			const auto id = account->session().userId().bare;
			if (id != failedId && id != next->session().userId().bare) {
				++count;
			}
		}
		return count;
	}();
	log(u"切换到备用号 %1"_q.arg(accountLabel(next->session().userId().bare)));
	notice(
		_settings.notify.onFailover,
		&next->session(),
		u"【搜索采集】工作号已切换\n失败账号：%1\n原因：%2\n已切换到：%3\n剩余备用号：%4\n进度：%5"_q
			.arg(accountLabel(failedId))
			.arg(detail)
			.arg(accountLabel(next->session().userId().bare))
			.arg(left)
			.arg(checkpointText()));
	const auto nextPhase = (_phase == Phase::FetchAdmin || _adminOnly)
		? Phase::FetchAdmin
		: (_peerId ? Phase::SendKeyword : Phase::ResolveBot);
	switchTo(next, nextPhase == Phase::FetchAdmin
		? Phase::FetchAdmin
		: Phase::ResolveBot);
}

void Service::switchTo(not_null<Main::Account*> account, Phase next) {
	auto *window = Core::App().activePrimaryWindow();
	const auto target = account->sessionExists()
		? account->session().userId().bare
		: 0;
	if (!target) {
		failover(u"掉线"_q, u"NO_SESSION"_q);
		return;
	}
	const auto same = window
		&& window->maybeSession()
		&& window->maybeSession()->userId().bare == target;
	if (!window || same) {
		if (const auto controller = window
			? window->sessionController()
			: _controller.get()) {
			_controller = controller;
		}
		bindSession(&account->session());
		enter(next);
		return;
	}
	_switchLifetime.destroy();
	window->sessionControllerChanges(
	) | rpl::filter([=](Window::SessionController *controller) {
		return controller
			&& controller->session().userId().bare == target;
	}) | rpl::take(1) | rpl::on_next([=](Window::SessionController *controller) {
		_controller = controller;
		bindSession(&controller->session());
		RebindPanel(controller);
		enter(next);
	}, _switchLifetime);
	const auto widget = QPointer<QWidget>(window->widget());
	crl::on_main(window->widget(), [=] {
		if (!widget) {
			return;
		}
		window->showAccount(account);
	});
}

void Service::enter(Phase phase) {
	if (!_running) {
		return;
	}
	_phase = phase;
	if (_paused) {
		publish();
		return;
	}
	if (_bind && _bind->session->frozen()) {
		failover(u"冻结"_q, u"FROZEN"_q);
		return;
	}
	_timer.cancel();
	_quiet.cancel();
	switch (phase) {
	case Phase::ResolveBot:
		resolveBot();
		break;
	case Phase::SendKeyword:
		sendKeyword();
		break;
	case Phase::WaitReply:
	case Phase::WaitCategory:
	case Phase::WaitPage:
		arm(kReplyWait, [=] {
			if ((phase == Phase::WaitReply) && !searchReplyReady()) {
				log(u"等待机器人回复超时，换下一个机器人"_q);
				finishBotKeyword();
				return;
			}
			checkSentFailed();
			onQuiet();
		});
		break;
	case Phase::ClickCategory:
		clickCategory();
		break;
	case Phase::ClickNext:
		clickNext();
		break;
	case Phase::FetchAdmin:
		fetchNextAdmin();
		break;
	case Phase::Finished:
		finishRun(true);
		break;
	case Phase::Idle:
		break;
	}
	publish();
}

void Service::checkSentFailed() {
	if (!_bind || !_sentId || !_peerId) {
		return;
	}
	const auto item = _bind->session->data().message(
		FullMsgId(_peerId, _sentId));
	if (item && item->hasFailed()) {
		failover(u"发送失败"_q, u"SEND_FAIL"_q);
	}
}

void Service::revealPeer() {
	if (!_keepChat || !_controller || !_peerId || !_bind) {
		return;
	}
	if (_controller->session().userId().bare != _activeUserId) {
		return;
	}
	if (const auto peer = _bind->session->data().peerLoaded(_peerId)) {
		_controller->showPeerHistory(
			peer,
			Window::SectionShow(
				Window::SectionShow::Way::ClearStack,
				anim::type::instant,
				anim::activation::background));
	}
}

void Service::onMessage(not_null<HistoryItem*> item) {
	if (!_running || !_peerId || item->history()->peer->id != _peerId) {
		return;
	}
	if (item->out()) {
		if (item->id == _sentId) {
			checkSentFailed();
		}
		return;
	}
	if (!item->isRegular()) {
		return;
	}
	const auto waiting = (_phase == Phase::WaitReply)
		|| (_phase == Phase::WaitCategory)
		|| (_phase == Phase::WaitPage);
	if (!waiting) {
		return;
	}
	if (_phase == Phase::WaitReply) {
		if (item->date() + 2 < _sentAt) {
			return;
		}
		const auto text = item->originalText().text;
		if (text.contains(u"人机验证"_q)
			|| text.contains(u"请点击下方按钮"_q)) {
			return;
		}
		const auto buttons = ReadButtons(item);
		const auto useful = !FindCategoryButtons(buttons).empty()
			|| FindNextButton(buttons, _page, text).has_value()
			|| MessageHasResultLinks(item);
		if (_lockedResult && item->id != _resultId && !useful) {
			return;
		}
		if (!_resultId || useful || item->id == _resultId) {
			_resultId = item->id;
			if (useful) {
				_lockedResult = true;
			}
		}
	} else if (item->id != _resultId) {
		return;
	}
	_quiet.callOnce(kSettle);
}

void Service::resolveBot() {
	if (_keywordIndex >= int(_keywords.size())) {
		enter(Phase::Finished);
		return;
	}
	if (_botIndex >= int(_bots.size())) {
		finishBotKeyword();
		return;
	}
	if (!_bind) {
		failover(u"掉线"_q, u"NO_SESSION"_q);
		return;
	}
	const auto username = CleanUsername(_bots[_botIndex].username);
	_progress.headline = u"@%1 准备搜索"_q.arg(username);
	log(u"解析 @%1"_q.arg(username));
	publish();
	const auto session = _bind->session;
	const auto adopt = [=](not_null<PeerData*> peer) {
		const auto user = peer->asUser();
		if (!user || !user->isBot()) {
			log(u"@%1 不是机器人，跳过"_q.arg(username));
			finishBotKeyword();
			return;
		}
		_peerId = peer->id;
		++_botsQueried;
		revealPeer();
		enter(Phase::SendKeyword);
	};
	if (const auto peer = session->data().peerByUsername(username)) {
		crl::on_main([=] { adopt(peer); });
		return;
	}
	using Flag = MTPcontacts_ResolveUsername::Flag;
	_requestId = _bind->api.request(MTPcontacts_ResolveUsername(
		MTP_flags(Flag()),
		MTP_string(username),
		MTP_string(QString())
	)).done([=](const MTPcontacts_ResolvedPeer &result) {
		_requestId = 0;
		result.match([&](const MTPDcontacts_resolvedPeer &data) {
			session->data().processUsers(data.vusers());
			session->data().processChats(data.vchats());
			const auto peerId = peerFromMTP(data.vpeer());
			if (const auto peer = session->data().peerLoaded(peerId)) {
				adopt(peer);
			} else {
				log(u"没有找到 @%1"_q.arg(username));
				finishBotKeyword();
			}
		});
	}).fail([=](const MTP::Error &error) {
		_requestId = 0;
		handleApiFail(error.type(), Phase::ResolveBot);
	}).send();
}

void Service::sendKeyword() {
	if (_keywordIndex >= int(_keywords.size())) {
		enter(Phase::Finished);
		return;
	}
	if (_botIndex >= int(_bots.size())) {
		finishBotKeyword();
		return;
	}
	if (!_bind || !_peerId) {
		enter(Phase::ResolveBot);
		return;
	}
	const auto peer = _bind->session->data().peerLoaded(_peerId);
	if (!peer) {
		enter(Phase::ResolveBot);
		return;
	}
	const auto keyword = _keywords[_keywordIndex];
	_progress.headline = u"@%1 正在搜索「%2」"_q
		.arg(_bots[_botIndex].username)
		.arg(keyword);
	_page = 0;
	_categoryChanged = false;
	_plainCatalog = false;
	resetHomeNav();
	_settleRetries = 0;
	_resultId = 0;
	_lockedResult = false;
	_fingerprint.clear();
	log(u"发送关键词「%1」"_q.arg(keyword));
	const auto history = _bind->session->data().history(peer);
	const auto before = history->lastMessage();
	const auto beforeId = before ? before->id : MsgId();
	auto action = Api::SendAction(history);
	action.clearDraft = false;
	auto message = Api::MessageToSend(std::move(action));
	message.textWithTags = { keyword };
	_sentAt = base::unixtime::now();
	_bind->session->api().sendMessage(std::move(message));
	if (const auto sent = history->lastMessage()) {
		if (sent->id != beforeId) {
			_sentId = sent->id;
		}
	}
	enter(Phase::WaitReply);
}

void Service::clickCategory() {
	if (!_bind || !_resultId) {
		log(u"没有可翻页的回复，换下一个机器人"_q);
		finishBotKeyword();
		return;
	}
	if (_categoryIndex >= int(_categories.size())) {
		finishBotKeyword();
		return;
	}
	const auto item = _bind->session->data().message(
		FullMsgId(_peerId, _resultId));
	if (!item) {
		finishBotKeyword();
		return;
	}
	const auto category = _categories[_categoryIndex];
	const auto markup = ReadButtons(item);
	const auto buttons = FindCategoryButtons(markup);
	const CategoryHit *hit = nullptr;
	for (const auto &button : buttons) {
		if (button.category == category) {
			hit = &button;
			break;
		}
	}
	const auto scrapeCurrent = [&] {
		_page = 1;
		collectPage(true);
	};
	if (hit && hit->text.contains(u"✅"_q)) {
		log(u"「%1」已是当前分类，直接采集本页"_q.arg(CategoryLabel(category)));
		scrapeCurrent();
		return;
	}
	if (!hit) {
		if (!_triedHomeForCategory) {
			if (const auto home = FindHomeButton(markup)) {
				_triedHomeForCategory = true;
				_returningHome = true;
				_fingerprint = MessageFingerprint(item);
				_settleRetries = 0;
				log(u"点击「首页」返回分类栏"_q);
				_requestId = _bind->api.request(MTPmessages_GetBotCallbackAnswer(
					MTP_flags(MTPmessages_GetBotCallbackAnswer::Flag::f_data),
					item->history()->peer->input(),
					MTP_int(item->id),
					MTP_bytes(home->data),
					MTP_inputCheckPasswordEmpty()
				)).done([=](const MTPmessages_BotCallbackAnswer &) {
					_requestId = 0;
				}).fail([=](const MTP::Error &error) {
					_requestId = 0;
					handleApiFail(error.type(), Phase::ClickCategory);
				}).send();
				enter(Phase::WaitCategory);
				return;
			}
		}
		const auto hasLinks = MessageHasResultLinks(item);
		if (buttons.empty() && hasLinks) {
			if (_plainCatalog) {
				finishBotKeyword();
				return;
			}
			_plainCatalog = true;
			log(u"没有分类按钮，直接采集当前结果页"_q);
			scrapeCurrent();
			return;
		}
		if (HasActiveCategoryMark(markup) && hasLinks) {
			log(u"当前分类已展开，直接采集本页"_q);
			scrapeCurrent();
			return;
		}
		log(u"没有找到「%1」按钮，跳过该分类"_q.arg(CategoryLabel(category)));
		advanceCategory();
		enter(Phase::ClickCategory);
		return;
	}
	_categoryData = QString::fromUtf8(hit->data);
	_fingerprint = MessageFingerprint(item);
	_settleRetries = 0;
	log(u"点击分类「%1」"_q.arg(CategoryLabel(category)));
	_requestId = _bind->api.request(MTPmessages_GetBotCallbackAnswer(
		MTP_flags(MTPmessages_GetBotCallbackAnswer::Flag::f_data),
		item->history()->peer->input(),
		MTP_int(item->id),
		MTP_bytes(hit->data),
		MTP_inputCheckPasswordEmpty()
	)).done([=](const MTPmessages_BotCallbackAnswer &) {
		_requestId = 0;
	}).fail([=](const MTP::Error &error) {
		_requestId = 0;
		handleApiFail(error.type(), Phase::ClickCategory);
	}).send();
	enter(Phase::WaitCategory);
}

void Service::afterCategorySettle() {
	if (!_bind) {
		return;
	}
	const auto item = _bind->session->data().message(
		FullMsgId(_peerId, _resultId));
	if (!item) {
		_returningHome = false;
		advanceCategory();
		enter(Phase::ClickCategory);
		return;
	}
	const auto fingerprint = MessageFingerprint(item);
	if (_returningHome) {
		if (fingerprint == _fingerprint && _settleRetries < kSettleRetries) {
			++_settleRetries;
			log(u"首页还没刷新，继续等待"_q);
			_quiet.callOnce(kSettle);
			return;
		}
		_returningHome = false;
		_settleRetries = 0;
		_fingerprint = fingerprint;
		enter(Phase::ClickCategory);
		return;
	}
	if (fingerprint == _fingerprint) {
		if (_settleRetries < kSettleRetries) {
			++_settleRetries;
			log(u"分类结果还没刷新，继续等待"_q);
			_quiet.callOnce(kSettle);
			return;
		}
		if (MessageHasResultLinks(item)) {
			log(u"分类已是当前页，直接采集"_q);
			_settleRetries = 0;
			_page = 1;
			collectPage(true);
			return;
		}
		if (_categoryChanged) {
			log(u"分类没有刷新，跳过"_q);
			advanceCategory();
			const auto seconds = randomDelay(
				_settings.switchDelayMin,
				_settings.switchDelayMax);
			arm(crl::time(seconds) * 1000, [=] { enter(Phase::ClickCategory); });
			return;
		}
	}
	_settleRetries = 0;
	_categoryChanged = _categoryChanged || (fingerprint != _fingerprint);
	_fingerprint = fingerprint;
	_page = 1;
	collectPage(true);
}

void Service::clickNext() {
	if (!_bind || !_resultId) {
		finishCategory();
		return;
	}
	const auto item = _bind->session->data().message(
		FullMsgId(_peerId, _resultId));
	if (!item) {
		finishCategory();
		return;
	}
	const auto next = FindNextButton(
		ReadButtons(item),
		_page,
		item->originalText().text);
	if (!next || !_settings.autoPage || !_settings.clickNext) {
		log(_plainCatalog
			? u"没有下一页，结束当前机器人"_q
			: u"没有下一页，换下一个分类"_q);
		if (_plainCatalog) {
			finishBotKeyword();
			return;
		}
		advanceCategory();
		const auto seconds = randomDelay(
			_settings.switchDelayMin,
			_settings.switchDelayMax);
		arm(crl::time(seconds) * 1000, [=] { enter(Phase::ClickCategory); });
		return;
	}
	if (_settings.stopWhenNoNext && next->data.isEmpty()) {
		advanceCategory();
		enter(Phase::ClickCategory);
		return;
	}
	_fingerprint = MessageFingerprint(item);
	_settleRetries = 0;
	log(u"点击下一页（第 %1 页）"_q.arg(_page + 1));
	_requestId = _bind->api.request(MTPmessages_GetBotCallbackAnswer(
		MTP_flags(MTPmessages_GetBotCallbackAnswer::Flag::f_data),
		item->history()->peer->input(),
		MTP_int(item->id),
		MTP_bytes(next->data),
		MTP_inputCheckPasswordEmpty()
	)).done([=](const MTPmessages_BotCallbackAnswer &) {
		_requestId = 0;
	}).fail([=](const MTP::Error &error) {
		_requestId = 0;
		handleApiFail(error.type(), Phase::ClickNext);
	}).send();
	enter(Phase::WaitPage);
}

void Service::afterPageSettle() {
	if (!_bind) {
		return;
	}
	const auto item = _bind->session->data().message(
		FullMsgId(_peerId, _resultId));
	if (!item) {
		finishCategory();
		return;
	}
	const auto fingerprint = MessageFingerprint(item);
	if (fingerprint == _fingerprint) {
		if (_settleRetries < kSettleRetries) {
			++_settleRetries;
			log(u"下一页还没刷新，继续等待"_q);
			_quiet.callOnce(kSettle);
			return;
		}
		log(u"内容没有变化，停止该分类"_q);
		advanceCategory();
		const auto seconds = randomDelay(
			_settings.switchDelayMin,
			_settings.switchDelayMax);
		arm(crl::time(seconds) * 1000, [=] { enter(Phase::ClickCategory); });
		return;
	}
	_settleRetries = 0;
	_fingerprint = fingerprint;
	++_page;
	collectPage(false);
}

void Service::collectPage(bool fromCategory) {
	if (!_bind || !_resultId) {
		return;
	}
	const auto item = _bind->session->data().message(
		FullMsgId(_peerId, _resultId));
	if (!item || _categoryIndex >= int(_categories.size())) {
		return;
	}
	const auto category = _categories[_categoryIndex];
	const auto before = int(_results.size());
	const auto rows = ParseResultMessage(
		item,
		_bots[_botIndex].username,
		_settings.filterAds,
		_plainCatalog ? std::optional<Category>() : category);
	auto added = 0;
	auto pageHistoryDupes = 0;
	for (const auto &row : rows) {
		const auto rowCategory = row.category.value_or(category);
		if (row.remark.isEmpty()
			&& row.category
			&& !_settings.categories[int(*row.category)]) {
			continue;
		}
		if (!_plainCatalog
			&& row.remark.isEmpty()
			&& row.category
			&& *row.category != category) {
			continue;
		}
		++_progress.collected;
		noteTypeCount(rowCategory, false, false);
		const auto key = NormalizeLink(row.link);
		if (_settings.dedupeByLink && _links.contains(key)) {
			if (!row.remark.isEmpty()) {
				for (auto &stored : _results) {
					if (NormalizeLink(stored.link) == key
						&& stored.remark.isEmpty()) {
						stored.remark = row.remark;
					}
				}
			}
			++_progress.skippedDupes;
			noteTypeCount(rowCategory, false, true);
			if (_historyLinks.contains(key)) {
				++pageHistoryDupes;
				if (rowCategory == Category::Group) {
					++_progress.historyDedupedGroups;
				} else if (rowCategory == Category::Channel) {
					++_progress.historyDedupedChannels;
				}
			}
			continue;
		}
		_links.insert(key);
		auto stored = ResultRow();
		stored.id = ++_nextId;
		stored.runId = _currentRunId;
		stored.bot = _bots[_botIndex].username;
		stored.keyword = _keywords[_keywordIndex];
		stored.name = row.name;
		stored.link = key;
		stored.members = row.members;
		stored.type = rowCategory;
		stored.remark = row.remark;
		stored.time = QDateTime::currentDateTime().toString(u"HH:mm:ss"_q);
		stored.accountId = _activeUserId;
		_results.push_back(std::move(stored));
		++_progress.kept;
		++_progress.byType[int(rowCategory)];
		noteTypeCount(rowCategory, true, false);
		++added;
	}
	persist();
	if (pageHistoryDupes > 0) {
		log(u"第 %1 页解析 %2 条（含历史对照去重 %3 条，新增 %4 条）"_q
			.arg(_page)
			.arg(rows.size())
			.arg(pageHistoryDupes)
			.arg(added));
	} else {
		log(u"第 %1 页解析 %2 条，新增 %3 条"_q
			.arg(_page)
			.arg(rows.size())
			.arg(added));
	}
	enqueueAdmins(before);
	const auto pageCap = std::max(0, _settings.maxPages);
	const auto more = fromCategory
		|| (_page < pageCap);
	auto next = Phase::ClickCategory;
	auto delaySeconds = randomDelay(
		_settings.switchDelayMin,
		_settings.switchDelayMax);
	if (more
		&& _settings.autoPage
		&& _settings.clickNext
		&& _page < pageCap) {
		next = Phase::ClickNext;
		delaySeconds = randomDelay(
			_settings.pageDelayMin,
			_settings.pageDelayMax);
		_progress.detail = u"下一页将在 %1 秒后（间隔 %2–%3 秒）"_q
			.arg(delaySeconds)
			.arg(_settings.pageDelayMin)
			.arg(_settings.pageDelayMax);
	} else if (_plainCatalog) {
		_categoryIndex = int(_categories.size());
		_progress.detail = u"无分类页采集完成"_q;
	} else {
		advanceCategory();
		_progress.detail = u"切换分类将在 %1 秒后"_q.arg(delaySeconds);
	}
	if (!_adminQueue.empty()) {
		_afterAdmins = next;
		_progress.detail = u"先补采管理员，间隔 %1–%2 秒"_q
			.arg(_settings.adminDelayMin)
			.arg(_settings.adminDelayMax);
		publish();
		enter(Phase::FetchAdmin);
		return;
	}
	publish();
	arm(crl::time(delaySeconds) * 1000, [=] {
		if (next == Phase::ClickCategory
			&& _categoryIndex >= int(_categories.size())) {
			finishBotKeyword();
			return;
		}
		enter(next);
	});
}

void Service::finishCategory() {
	_resultId = 0;
	_lockedResult = false;
	if (_categoryIndex >= int(_categories.size())) {
		finishBotKeyword();
		return;
	}
	enter(Phase::ClickCategory);
}

void Service::noteTypeCount(Category type, bool kept, bool duplicate) {
	if (type == Category::Group) {
		if (duplicate) {
			++_progress.dedupedGroups;
		} else if (kept) {
			++_progress.finalGroups;
		} else {
			++_progress.rawGroups;
		}
	} else if (type == Category::Channel) {
		if (duplicate) {
			++_progress.dedupedChannels;
		} else if (kept) {
			++_progress.finalChannels;
		} else {
			++_progress.rawChannels;
		}
	}
}

void Service::countRunItems(
		const QString &bot,
		const QString &keyword,
		int &groups,
		int &channels) const {
	groups = 0;
	channels = 0;
	for (const auto &row : _results) {
		if (_countRunId && row.runId != _countRunId) {
			continue;
		}
		if (!bot.isEmpty()
			&& row.bot.compare(bot, Qt::CaseInsensitive) != 0) {
			continue;
		}
		if (!keyword.isEmpty() && row.keyword != keyword) {
			continue;
		}
		if (row.type == Category::Group) {
			++groups;
		} else if (row.type == Category::Channel) {
			++channels;
		}
	}
}

void Service::noteBotKeywordDone() {
	if (_botIndex < 0
		|| _botIndex >= int(_bots.size())
		|| _keywordIndex < 0
		|| _keywordIndex >= int(_keywords.size())) {
		return;
	}
	auto groups = 0;
	auto channels = 0;
	countRunItems(
		_bots[_botIndex].username,
		_keywords[_keywordIndex],
		groups,
		channels);
	log(u"✅ @%1「%2」搜索完成（群 %3 / 频道 %4）"_q
		.arg(_bots[_botIndex].username)
		.arg(_keywords[_keywordIndex])
		.arg(groups)
		.arg(channels));
	if (_keywordIndex + 1 >= int(_keywords.size())
		&& !ranges::contains(_finishedBots, _bots[_botIndex].username)) {
		_finishedBots.push_back(_bots[_botIndex].username);
	}
}

void Service::noteSearchStageDone() {
	if (_searchStageLogged) {
		return;
	}
	_searchStageLogged = true;
	auto groups = 0;
	auto channels = 0;
	countRunItems(QString(), QString(), groups, channels);
	log(u"✅ 搜索采集全部完成（共 %1 群 / %2 频道）"_q
		.arg(groups)
		.arg(channels));
}

void Service::resetHomeNav() {
	_returningHome = false;
	_triedHomeForCategory = false;
}

void Service::advanceCategory() {
	++_categoryIndex;
	resetHomeNav();
}

void Service::finishBotKeyword() {
	noteBotKeywordDone();
	dropPeer();
	_categoryIndex = 0;
	resetHomeNav();
	_page = 0;
	++_botIndex;
	if (_botIndex < int(_bots.size())) {
		const auto seconds = randomDelay(
			_settings.switchDelayMin,
			_settings.switchDelayMax);
		_progress.detail = u"切换机器人将在 %1 秒后"_q.arg(seconds);
		log(_progress.detail);
		publish();
		arm(crl::time(seconds) * 1000, [=] { enter(Phase::ResolveBot); });
		return;
	}
	++_keywordIndex;
	_botIndex = 0;
	if (_keywordIndex >= int(_keywords.size())) {
		noteSearchStageDone();
		enter(Phase::Finished);
		return;
	}
	log(u"关键词「%1」已完成，开始下一个关键词"_q.arg(
		_keywords[_keywordIndex - 1]));
	const auto seconds = randomDelay(
		_settings.switchDelayMin,
		_settings.switchDelayMax);
	arm(crl::time(seconds) * 1000, [=] { enter(Phase::ResolveBot); });
}

void Service::enqueueAdmins(int fromIndex) {
	if (!_settings.collectAdmins && !_adminOnly) {
		return;
	}
	for (auto i = std::max(0, fromIndex); i < int(_results.size()); ++i) {
		const auto &row = _results[i];
		if (row.type != Category::Group || !row.admins.isEmpty()) {
			continue;
		}
		if (!ranges::contains(_adminQueue, i)) {
			_adminQueue.push_back(i);
		}
	}
}

void Service::applyAdmins(
		int index,
		const QString &humans,
		const QString &bots) {
	if (index < 0 || index >= int(_results.size())) {
		return;
	}
	_results[index].admins = humans;
	_results[index].adminBots = bots;
	persist();
	if (!_adminQueue.empty() && _adminQueue.front() == index) {
		_adminQueue.erase(_adminQueue.begin());
	}
	log(u"已写入群管理员：%1"_q.arg(_results[index].name));
	const auto seconds = randomDelay(
		_settings.adminDelayMin,
		_settings.adminDelayMax);
	_progress.detail = u"下一条管理员将在 %1 秒后"_q.arg(seconds);
	publish();
	arm(crl::time(seconds) * 1000, [=] { enter(Phase::FetchAdmin); });
}

void Service::noteHiddenAdmins(
		int index,
		not_null<PeerData*> peer,
		const QString &status) {
	const auto about = peer->about();
	auto text = status.isEmpty()
		? AboutMentions(about)
		: status;
	if (!about.isEmpty() && !text.contains(u"简介提及"_q)) {
		const auto mentions = AboutMentions(about);
		if (mentions.contains(u"简介提及"_q)) {
			text = status + mentions.mid(mentions.indexOf(u"；"_q));
		}
	}
	applyAdmins(index, text, QString());
}

void Service::loadAdmins(int index, not_null<PeerData*> peer) {
	if (!_bind) {
		return;
	}
	const auto session = _bind->session;
	const auto finishUsers = [=](
			const std::vector<Api::ChatParticipant> &list) {
		auto humans = QStringList();
		auto bots = QStringList();
		for (const auto &participant : list) {
			if (!participant.isCreatorOrAdmin() || !participant.isUser()) {
				continue;
			}
			const auto user = session->data().userLoaded(participant.userId());
			if (!user) {
				continue;
			}
			if (user->isBot()) {
				bots.push_back(PersonText(user, participant.rank()));
			} else if (participant.isCreator()) {
				humans.push_back(u"群主: "_q
					+ PersonText(user, participant.rank()));
			} else {
				humans.push_back(u"管理员: "_q
					+ PersonText(user, participant.rank()));
			}
		}
		if (humans.isEmpty() && bots.isEmpty()) {
			noteHiddenAdmins(index, peer, u"管理员列表隐藏/不可见"_q);
			return;
		}
		applyAdmins(index, humans.join(u" | "_q), bots.join(u" | "_q));
	};
	if (const auto channel = peer->asChannel()) {
		_requestId = _bind->api.request(MTPchannels_GetParticipants(
			channel->inputChannel(),
			MTP_channelParticipantsAdmins(),
			MTP_int(0),
			MTP_int(200),
			MTP_long(0)
		)).done([=](const MTPchannels_ChannelParticipants &result) {
			_requestId = 0;
			auto parsed = false;
			result.match([&](const MTPDchannels_channelParticipants &data) {
				session->data().processUsers(data.vusers());
				session->data().processChats(data.vchats());
				finishUsers(Api::ChatParticipants::Parse(channel, data).list);
				parsed = true;
			}, [&](const MTPDchannels_channelParticipantsNotModified &) {
			});
			if (!parsed) {
				noteHiddenAdmins(index, peer, u"管理员列表隐藏/不可见"_q);
			}
		}).fail([=](const MTP::Error &error) {
			_requestId = 0;
			if (HiddenParticipants(error.type())) {
				_requestId = _bind->api.request(MTPchannels_GetFullChannel(
					channel->inputChannel()
				)).done([=](const MTPmessages_ChatFull &result) {
					_requestId = 0;
					result.match([&](const MTPDmessages_chatFull &data) {
						session->data().processUsers(data.vusers());
						session->data().processChats(data.vchats());
						data.vfull_chat().match([&](const MTPDchannelFull &full) {
							peer->setAbout(qs(full.vabout()));
						}, [](const auto &) {
						});
					});
					noteHiddenAdmins(index, peer, u"管理员列表隐藏/不可见"_q);
				}).fail([=](const MTP::Error &fullError) {
					_requestId = 0;
					handleApiFail(fullError.type(), Phase::FetchAdmin);
				}).send();
				return;
			}
			handleApiFail(error.type(), Phase::FetchAdmin);
		}).send();
		return;
	}
	if (const auto chat = peer->asChat()) {
		_requestId = _bind->api.request(MTPmessages_GetFullChat(
			chat->inputChat()
		)).done([=](const MTPmessages_ChatFull &result) {
			_requestId = 0;
			result.match([&](const MTPDmessages_chatFull &data) {
				session->data().processUsers(data.vusers());
				session->data().processChats(data.vchats());
				auto list = std::vector<Api::ChatParticipant>();
				auto hidden = false;
				data.vfull_chat().match([&](const MTPDchatFull &full) {
					peer->setAbout(qs(full.vabout()));
					full.vparticipants().match([&](const MTPDchatParticipantsForbidden &) {
						hidden = true;
					}, [&](const MTPDchatParticipants &participants) {
						for (const auto &item : participants.vparticipants().v) {
							item.match([&](const MTPDchatParticipantCreator &part) {
								list.push_back(Api::ChatParticipant(
									Api::ChatParticipant::Type::Creator,
									peerFromUser(part.vuser_id()),
									UserId(),
									ChatRestrictionsInfo(),
									ChatAdminRightsInfo(),
									false,
									qs(part.vrank().value_or_empty())));
							}, [&](const MTPDchatParticipantAdmin &part) {
								list.push_back(Api::ChatParticipant(
									Api::ChatParticipant::Type::Admin,
									peerFromUser(part.vuser_id()),
									UserId(part.vinviter_id()),
									ChatRestrictionsInfo(),
									ChatAdminRightsInfo(),
									false,
									qs(part.vrank().value_or_empty())));
							}, [](const MTPDchatParticipant &) {
							});
						}
					});
				}, [](const auto &) {
				});
				if (hidden) {
					noteHiddenAdmins(index, peer, u"管理员列表隐藏/不可见"_q);
				} else {
					finishUsers(list);
				}
			});
		}).fail([=](const MTP::Error &error) {
			_requestId = 0;
			if (HiddenParticipants(error.type())) {
				noteHiddenAdmins(index, peer, u"管理员列表隐藏/不可见"_q);
			} else {
				handleApiFail(error.type(), Phase::FetchAdmin);
			}
		}).send();
		return;
	}
	applyAdmins(index, u"不是群组"_q, QString());
}

void Service::fetchNextAdmin() {
	if (!_running) {
		return;
	}
	if (_adminQueue.empty()) {
		continueAfterAdmins();
		return;
	}
	if (!_bind) {
		failover(u"掉线"_q, u"NO_SESSION"_q);
		return;
	}
	const auto index = _adminQueue.front();
	if (index < 0 || index >= int(_results.size())) {
		_adminQueue.erase(_adminQueue.begin());
		enter(Phase::FetchAdmin);
		return;
	}
	const auto link = _results[index].link;
	_progress.headline = u"补采管理员：%1"_q.arg(_results[index].name);
	publish();
	const auto session = _bind->session;
	const auto target = ParseCollectLink(link);
	const auto accept = [=](not_null<PeerData*> peer) {
		if (peer->isUser()) {
			applyAdmins(index, u"不是群组"_q, QString());
			return;
		}
		loadAdmins(index, peer);
	};
	if (target.channelId) {
		if (const auto channel = session->data().channelLoaded(target.channelId)) {
			accept(channel);
		} else {
			applyAdmins(index, u"管理员列表隐藏/不可见"_q, QString());
		}
		return;
	}
	if (!target.invite.isEmpty()) {
		session->api().checkChatInvite(
			target.invite,
			[=](const MTPChatInvite &invite) {
				invite.match([&](const MTPDchatInviteAlready &data) {
					if (const auto chat = session->data().processChat(data.vchat())) {
						accept(chat);
					} else {
						applyAdmins(index, u"管理员列表隐藏/不可见"_q, QString());
					}
				}, [&](const MTPDchatInvitePeek &data) {
					if (const auto chat = session->data().processChat(data.vchat())) {
						accept(chat);
					} else {
						applyAdmins(index, u"管理员列表隐藏/不可见"_q, QString());
					}
				}, [&](const MTPDchatInvite &) {
					applyAdmins(
						index,
						u"邀请链接未加入，无法查看管理员"_q,
						QString());
				});
			},
			[=](const MTP::Error &error) {
				handleApiFail(error.type(), Phase::FetchAdmin);
			});
		return;
	}
	if (target.username.isEmpty()) {
		applyAdmins(index, u"链接无法解析"_q, QString());
		return;
	}
	if (const auto peer = session->data().peerByUsername(target.username)) {
		accept(peer);
		return;
	}
	using Flag = MTPcontacts_ResolveUsername::Flag;
	_requestId = _bind->api.request(MTPcontacts_ResolveUsername(
		MTP_flags(Flag()),
		MTP_string(target.username),
		MTP_string(QString())
	)).done([=](const MTPcontacts_ResolvedPeer &result) {
		_requestId = 0;
		result.match([&](const MTPDcontacts_resolvedPeer &data) {
			session->data().processUsers(data.vusers());
			session->data().processChats(data.vchats());
			const auto peerId = peerFromMTP(data.vpeer());
			if (const auto peer = session->data().peerLoaded(peerId)) {
				accept(peer);
			} else {
				applyAdmins(index, u"链接无法解析"_q, QString());
			}
		});
	}).fail([=](const MTP::Error &error) {
		_requestId = 0;
		handleApiFail(error.type(), Phase::FetchAdmin);
	}).send();
}

void Service::continueAfterAdmins() {
	if (_adminOnly) {
		_adminOnly = false;
		finishRun(true);
		return;
	}
	const auto next = _afterAdmins;
	_afterAdmins = Phase::Idle;
	if (next == Phase::ClickCategory
		&& _categoryIndex >= int(_categories.size())) {
		finishBotKeyword();
		return;
	}
	if (next == Phase::Idle || next == Phase::Finished) {
		enter(Phase::Finished);
		return;
	}
	enter(next);
}

void Service::handleApiFail(const QString &type, Phase retry) {
	const auto failure = Classify(
		type,
		_settings.accounts.floodFailoverSeconds);
	if (failure.fatal) {
		failover(failure.reason, type);
		return;
	}
	if (failure.floodSeconds > 0) {
		if (_settings.respectFloodWait) {
			log(u"FLOOD_WAIT %1 秒，等待后继续"_q.arg(failure.floodSeconds));
			_progress.detail = u"频控等待 %1 秒"_q.arg(failure.floodSeconds);
			publish();
			arm(crl::time(failure.floodSeconds + 1) * 1000, [=] { enter(retry); });
		} else {
			_paused = true;
			_progress.paused = true;
			log(u"遇到 FLOOD_WAIT，已暂停"_q);
			publish();
		}
		return;
	}
	if (retry == Phase::ResolveBot) {
		log(u"解析失败：%1，跳过该机器人"_q.arg(type));
		finishBotKeyword();
		return;
	}
	if (retry == Phase::FetchAdmin && !_adminQueue.empty()) {
		const auto index = _adminQueue.front();
		log(u"读取管理员失败：%1"_q.arg(type));
		applyAdmins(index, u"读取失败："_q + type, QString());
		return;
	}
	log(u"请求失败：%1"_q.arg(type));
	if (retry == Phase::ClickCategory || retry == Phase::ClickNext) {
		advanceCategory();
		enter(Phase::ClickCategory);
	}
}

void Service::backfillAdmins(int runId) {
	_adminQueue.clear();
	for (auto i = 0; i < int(_results.size()); ++i) {
		if (runId > 0 && _results[i].runId != runId) {
			continue;
		}
		if (_results[i].type == Category::Group && _results[i].admins.isEmpty()) {
			_adminQueue.push_back(i);
		}
	}
	if (_adminQueue.empty()) {
		log(u"没有需要补采管理员的群"_q);
		publish();
		return;
	}
	if (_running && !_adminOnly) {
		log(u"已加入补采队列，共 %1 个群"_q.arg(_adminQueue.size()));
		publish();
		return;
	}
	const auto healthy = healthyAccounts();
	if (healthy.empty()) {
		log(u"没有可用账号来补采管理员"_q);
		_adminQueue.clear();
		publish();
		return;
	}
	_adminOnly = true;
	_running = true;
	_paused = false;
	_startedAt = crl::now();
	_progress = Progress();
	_progress.headline = u"补采管理员/机器人"_q;
	log(u"开始补采 %1 个群"_q.arg(_adminQueue.size()));
	auto *account = accountFor(_settings.accounts.workingUserId);
	if (!account || failed(account->session().userId().bare)) {
		account = healthy.front().get();
	}
	switchTo(account, Phase::FetchAdmin);
}

void Service::start(
		not_null<Window::SessionController*> controller,
		const QString &keywords) {
	if (_running) {
		log(u"任务已经在运行"_q);
		publish();
		return;
	}
	_controller = controller;
	_keywords = KeywordsFrom(keywords);
	_bots.clear();
	for (const auto &bot : _settings.bots) {
		if (bot.enabled && !CleanUsername(bot.username).isEmpty()) {
			auto copy = bot;
			copy.username = CleanUsername(bot.username);
			_bots.push_back(std::move(copy));
		}
	}
	_categories.clear();
	for (const auto category : AllCategories()) {
		if (_settings.categories[int(category)]) {
			_categories.push_back(category);
		}
	}
	if (_keywords.empty()) {
		log(u"请先输入关键词"_q);
		publish();
		return;
	}
	if (_bots.empty()) {
		log(u"请至少启用一个有用户名的搜索机器人"_q);
		publish();
		return;
	}
	if (_categories.empty()) {
		log(u"请至少勾选一种结果类型"_q);
		publish();
		return;
	}
	if (!_settings.accounts.workingUserId) {
		_settings.accounts.workingUserId = controller->session().userId().bare;
		SaveSettings(_settings);
	}
	const auto healthy = healthyAccounts();
	if (healthy.empty()) {
		_paused = true;
		_running = true;
		_progress.waitingAccounts = true;
		_progress.headline = u"没有可用的工作号或备用号"_q;
		log(_progress.headline);
		notice(
			_settings.notify.onExhausted,
			nullptr,
			u"【搜索采集】没有可用账号，任务未开始"_q);
		publish();
		return;
	}
	_running = true;
	_paused = false;
	_adminOnly = false;
	auto record = CollectionRecord();
	record.id = ++_nextRunId;
	record.startedAt = QDateTime::currentSecsSinceEpoch();
	record.status = u"采集中"_q;
	auto keywordText = QStringList();
	for (const auto &keyword : _keywords) {
		keywordText.push_back(keyword);
	}
	record.keywords = keywordText.join(u"、"_q);
	auto botText = QStringList();
	for (const auto &bot : _bots) {
		botText.push_back(u"@"_q + bot.username);
	}
	record.bots = botText.join(u", "_q);
	_records.push_back(std::move(record));
	_currentRunId = _nextRunId;
	_countRunId = _nextRunId;
	_searchStageLogged = false;
	_finishedBots.clear();
	_progress.completed = false;
	persist();
	_botIndex = 0;
	_keywordIndex = 0;
	_categoryIndex = 0;
	resetHomeNav();
	_page = 0;
	_botsQueried = 0;
	_startedAt = crl::now();
	_progress = Progress();
	_historyLinks = _links;
	_progress.hasHistoryContext = !_historyLinks.isEmpty();
	_progress.headline = u"开始搜索"_q;
	log(u"任务开始，关键词 %1 个，机器人 %2 个，分类 %3 个"_q
		.arg(_keywords.size())
		.arg(_bots.size())
		.arg(_categories.size()));
	auto *account = accountFor(_settings.accounts.workingUserId);
	if (!account
		|| !account->sessionExists()
		|| account->session().frozen()
		|| failed(account->session().userId().bare)) {
		account = healthy.front().get();
	}
	switchTo(account, Phase::ResolveBot);
}

void Service::pause() {
	if (!_running || _paused) {
		return;
	}
	_paused = true;
	_progress.paused = true;
	_timer.cancel();
	_quiet.cancel();
	_progress.headline = u"已暂停"_q;
	log(u"已暂停"_q);
	publish();
}

void Service::resume() {
	if (!_running) {
		return;
	}
	_paused = false;
	_progress.paused = false;
	_progress.waitingAccounts = false;
	log(u"继续任务"_q);
	if (!_bind) {
		const auto healthy = healthyAccounts();
		if (healthy.empty()) {
			_paused = true;
			_progress.waitingAccounts = true;
			log(u"仍然没有可用账号"_q);
			publish();
			return;
		}
		switchTo(healthy.front(), _adminOnly
			? Phase::FetchAdmin
			: Phase::ResolveBot);
		return;
	}
	enter(_phase == Phase::Idle ? Phase::ResolveBot : _phase);
}

void Service::stop() {
	_running = false;
	_paused = false;
	_adminOnly = false;
	_failoverQueued = false;
	_timer.cancel();
	_quiet.cancel();
	if (_bind && _requestId) {
		_bind->api.request(base::take(_requestId)).cancel();
	}
	_adminQueue.clear();
	_progress.running = false;
	_progress.paused = false;
	_progress.headline = u"已停止"_q;
	log(u"已停止"_q);
	finishCurrentRecord(u"已停止"_q);
	persist();
	publish();
}

void Service::finishRun(bool completed) {
	_running = false;
	_paused = false;
	_adminOnly = false;
	_progress.running = false;
	_progress.completed = completed;
	_progress.headline = completed ? u"✅ 全部采集完成"_q : u"已停止"_q;
	_progress.detail = completed
		? (u"用时 "_q + ElapsedText(_startedAt))
		: QString();
	if (completed) {
		noteSearchStageDone();
		if (_settings.collectAdmins) {
			auto written = 0;
			for (const auto &row : _results) {
				if (row.runId == _countRunId
					&& row.type == Category::Group
					&& !row.admins.isEmpty()) {
					++written;
				}
			}
			log(written
				? u"✅ 群管理员与管理机器人采集完成（已写入 %1 个群）"_q.arg(written)
				: u"✅ 群管理员与管理机器人采集完成（无需补采）"_q);
		}
		log(u"✅ 全部任务已完成，可前往「③ 结果」导出"_q);
	}
	finishCurrentRecord(completed ? u"已完成"_q : u"已停止"_q);
	const auto elapsed = ElapsedText(_startedAt);
	log(u"任务完成，采集 %1 条，去重后 %2 条，用时 %3"_q
		.arg(_progress.collected)
		.arg(_progress.kept)
		.arg(elapsed));
	persist();
	if (completed) {
		auto *session = _bind
			? static_cast<Main::Session*>(_bind->session)
			: nullptr;
		notice(
			_settings.notify.onFinished,
			session,
			(_progress.hasHistoryContext
				? u"【搜索采集】任务完成\n关键词：%1 个\n机器人：%2 个\n采集：%3 条，与历史对照去重后新增 %4 条\n用时：%5"_q
				: u"【搜索采集】任务完成\n关键词：%1 个\n机器人：%2 个\n采集：%3 条，去重后 %4 条\n用时：%5"_q)
				.arg(_keywords.size())
				.arg(_botsQueried)
				.arg(_progress.collected)
				.arg(_progress.kept)
				.arg(elapsed));
		sendFinishedExcel(session);
		exportFinishedKeywords();
	}
	publish();
}

void Service::sendFinishedExcel(Main::Session *session) {
	if (!_settings.notify.enabled || !_settings.notify.sendExcel) {
		return;
	}
	auto rows = resultsForRun(_countRunId);
	if (rows.empty()) {
		return;
	}
	const auto filename = ExportFileName(rows);
	const auto bytes = BuildXlsx(rows);
	const auto caption = (_progress.hasHistoryContext
		? u"【搜索采集】结果表格\n关键词：%1\n完成时间：%2\n群组：已采集 %3 / 去重 %4 / 去重后新增 %5\n频道：已采集 %6 / 去重 %7 / 去重后新增 %8\n与历史对照去重后新增\n工作号：%9\n剩余备用号：%10"_q
		: u"【搜索采集】结果表格\n关键词：%1\n完成时间：%2\n群组：已采集 %3 / 去重 %4 / 最终 %5\n频道：已采集 %6 / 去重 %7 / 最终 %8\n工作号：%9\n剩余备用号：%10"_q)
		.arg([&] {
			auto list = QStringList();
			for (const auto &keyword : _keywords) {
				list.push_back(keyword);
			}
			return list.isEmpty() ? u"-"_q : list.join(u"、"_q);
		}())
		.arg(QDateTime::currentDateTime().toString(u"MM-dd HH:mm"_q))
		.arg(_progress.rawGroups)
		.arg(_progress.dedupedGroups)
		.arg(_progress.finalGroups)
		.arg(_progress.rawChannels)
		.arg(_progress.dedupedChannels)
		.arg(_progress.finalChannels)
		.arg(_activeUserId ? accountLabel(_activeUserId) : u"未选择"_q)
		.arg(healthyBackups());
	_notifier.sendDocument(
		_settings,
		session,
		bytes,
		filename,
		caption,
		[=](bool ok, const QString &detail) {
			log(ok ? u"结果表格已发送到通知频道"_q : detail);
			publish();
		});
}

void Service::sendTest(Fn<void(bool, const QString &)> done) {
	Main::Session *session = nullptr;
	if (const auto healthy = healthyAccounts(); !healthy.empty()) {
		session = &healthy.front()->session();
	} else if (_controller) {
		session = &_controller->session();
	}
	_notifier.send(
		_settings,
		session,
		u"【搜索采集】测试通知\n通知频道已接通。冻结切号、备用号用尽和任务完成提醒会发到这里。"_q,
		std::move(done));
}

} // namespace Ayu::SearchCollect
