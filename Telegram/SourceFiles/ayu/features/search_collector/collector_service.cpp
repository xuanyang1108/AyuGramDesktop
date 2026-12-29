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

AccountJob::Bind::Bind(not_null<Main::Session*> session)
: session(session)
, api(&session->mtp()) {
}

Settings &AccountJob::settings() {
	return _owner->settings();
}

const Settings &AccountJob::settings() const {
	return _owner->settings();
}

AccountJob::AccountJob(uint64 userId, not_null<Service*> owner)
: _owner(owner)
, _ownerUserId(userId) {
	const auto saved = LoadCollector(userId);
	_records = saved.records;
	_results = saved.items;
	_skips = saved.skips;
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

void AccountJob::persist() {
	recountRecords();
	SaveCollector(_ownerUserId, { _records, _results, _skips });
}

QString AccountJob::statusLabel() const {
	if (_running && _paused) {
		return u"已暂停"_q;
	} else if (_running) {
		return u"采集中"_q;
	} else if (_progress.completed) {
		return u"已完成"_q;
	}
	return u"空闲"_q;
}

void AccountJob::recountRecords() {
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

CollectionRecord *AccountJob::currentRecord() {
	for (auto &record : _records) {
		if (record.id == _currentRunId) {
			return &record;
		}
	}
	return nullptr;
}

void AccountJob::finishCurrentRecord(const QString &status) {
	if (const auto record = currentRecord()) {
		record->status = status;
		record->finishedAt = QDateTime::currentSecsSinceEpoch();
	}
	_currentRunId = 0;
}

std::vector<ResultRow> AccountJob::resultsForRun(int runId) const {
	auto rows = std::vector<ResultRow>();
	for (const auto &row : _results) {
		if (row.runId == runId) {
			rows.push_back(row);
		}
	}
	return rows;
}

std::vector<ResultRow> AccountJob::resultsForKeyword(const QString &keyword) const {
	auto rows = std::vector<ResultRow>();
	const auto key = keyword.trimmed();
	for (const auto &row : _results) {
		if (row.keyword.trimmed().compare(key, Qt::CaseInsensitive) == 0) {
			rows.push_back(row);
		}
	}
	return rows;
}

std::vector<CaptchaSkip> AccountJob::skipsForKeyword(const QString &keyword) const {
	auto result = std::vector<CaptchaSkip>();
	for (const auto &skip : _skips) {
		if (keyword.trimmed().isEmpty()
			|| skip.keyword.trimmed().compare(
				keyword.trimmed(),
				Qt::CaseInsensitive) == 0) {
			result.push_back(skip);
		}
	}
	return result;
}

std::vector<CollectionRecord> AccountJob::keywordRecords() const {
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
	for (const auto &skip : _skips) {
		const auto key = skip.keyword.trimmed().toLower();
		if (key.isEmpty()) {
			continue;
		}
		auto found = false;
		for (auto &record : result) {
			if (record.keywords.trimmed().toLower() == key) {
				found = true;
				break;
			}
		}
		if (!found) {
			auto record = CollectionRecord();
			record.keywords = skip.keyword.trimmed();
			record.startedAt = QDateTime::currentSecsSinceEpoch();
			record.status = u"首采"_q;
			result.push_back(record);
		}
	}
	for (auto &record : result) {
		auto bots = QStringList();
		auto detail = QStringList();
		for (const auto &skip : _skips) {
			if (skip.keyword.trimmed().compare(
					record.keywords.trimmed(),
					Qt::CaseInsensitive) != 0) {
				continue;
			}
			++record.skipCount;
			if (!bots.contains(skip.bot, Qt::CaseInsensitive)) {
				bots.push_back(skip.bot);
			}
			detail.push_back(u"⚠️ @"_q + skip.bot + u" · "_q + skip.reason);
		}
		record.skipDetail = detail.join(u"\n"_q);
		record.allSkipped = record.skipCount > 0
			&& record.groupCount == 0
			&& record.channelCount == 0;
		if (record.allSkipped) {
			record.status = u"⚠️ 跳验证"_q;
		} else if (record.skipCount > 0) {
			record.status += u" ⚠️ "_q
				+ QString::number(record.skipCount)
				+ u"跳验证"_q;
		}
	}
	std::sort(result.begin(), result.end(), [](const auto &a, const auto &b) {
		return a.startedAt > b.startedAt;
	});
	return result;
}

void AccountJob::setExportDir(const QString &path) {
	settings().exportDir = path.trimmed();
	saveSettings();
}

void AccountJob::exportFinishedKeywords() {
	const auto dirPath = settings().exportDir.trimmed();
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
		const auto skips = skipsForKeyword(keyword);
		if (rows.empty() && skips.empty()) {
			continue;
		}
		auto latest = 0;
		auto runs = QSet<int>();
		for (const auto &row : rows) {
			runs.insert(row.runId);
			latest = std::max(latest, row.runId);
		}
		const auto name = ExportFileName(
			rows,
			keyword,
			u".xlsx"_q,
			accountLabel(_ownerUserId),
			int(skips.size()));
		const auto path = QDir(dirPath).filePath(name);
		if (WriteExportFile(
				path,
				BuildXlsx(rows, latest, runs.size() > 1, skips))) {
			log(u"已自动保存 "_q + path);
		} else {
			log(u"自动保存失败："_q + path);
		}
	}
}

void AccountJob::deleteKeyword(const QString &keyword) {
	const auto key = keyword.trimmed();
	_results.erase(
		std::remove_if(_results.begin(), _results.end(), [&](const ResultRow &row) {
			return row.keyword.trimmed().compare(key, Qt::CaseInsensitive) == 0;
		}),
		_results.end());
	_skips.erase(
		std::remove_if(_skips.begin(), _skips.end(), [&](const CaptchaSkip &skip) {
			return skip.keyword.trimmed().compare(key, Qt::CaseInsensitive) == 0;
		}),
		_skips.end());
	rebuildLinkIndex();
	persist();
	publish();
}

void AccountJob::deleteRecord(int runId) {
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

void AccountJob::saveSettings() {
	SaveSettings(settings());
	publish();
}

void AccountJob::resetSettings() {
	const auto accounts = settings().accounts;
	const auto notify = settings().notify;
	settings() = DefaultSettings();
	settings().accounts = accounts;
	settings().notify = notify;
	saveSettings();
}

void AccountJob::clearResults() {
	_results.clear();
	_records.clear();
	_skips.clear();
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

void AccountJob::rebuildLinkIndex() {
	_links.clear();
	for (const auto &row : _results) {
		_links.insert(NormalizeLink(row.link));
	}
}

void AccountJob::setKeepChatVisible(bool keep) {
	_keepChat = keep;
}

void AccountJob::rememberWindow(not_null<Window::SessionController*> controller) {
	_controller = controller;
}

void AccountJob::log(const QString &line) {
	const auto stamp = QDateTime::currentDateTime().toString(u"HH:mm:ss"_q);
	_progress.log.push_back(stamp + u"  "_q + line);
	if (_progress.log.size() > 400) {
		_progress.log.erase(
			_progress.log.begin(),
			_progress.log.begin() + 80);
	}
}

void AccountJob::publish() {
	_owner->noteJobUpdate();
	_progress.running = _running;
	_progress.paused = _paused;
	_progress.maxPages = std::max(0, settings().maxPages);
	_progress.page = _page;
	_progress.backupsLeft = healthyBackups();
	_progress.accountLine = _activeUserId
		? u"当前工作号：%1 · 空闲备用号 %2 个"_q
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
		const auto skippedNow = ranges::contains(
			_captchaSkippedBots,
			_bots[i].username);
		const auto skippedList = _botSkippedKeywords.value(_bots[i].username);
		const auto doneCount = _botDoneKeywords.value(_bots[i].username);
		if ((skippedNow || !skippedList.isEmpty())
			&& !(_running && i == _botIndex && !skippedNow)) {
			status.state = u"⚠️"_q;
			if (_keywords.size() <= 1) {
				status.detail = u"跳验证"_q;
			} else if (doneCount > 0) {
				status.detail = u"完成 %1 词 / 跳验证 %2 词（%3）"_q
					.arg(doneCount)
					.arg(skippedList.size())
					.arg(skippedList.join(u"、"_q));
			} else if (skippedList.size() > 1) {
				status.detail = u"跳验证（%1）"_q.arg(skippedList.join(u"、"_q));
			} else {
				status.detail = u"跳验证"_q;
			}
		} else if (!_running && _progress.completed) {
			auto groups = 0;
			auto channels = 0;
			countRunItems(_bots[i].username, QString(), groups, channels);
			status.state = u"✅"_q;
			if (_keywords.size() > 1) {
				status.detail = u"已完成 %1 词（群 %2 / 频道 %3）"_q
					.arg(std::max(doneCount, int(_keywords.size())))
					.arg(groups)
					.arg(channels);
			} else {
				status.detail = _progress.hasHistoryContext
					? u"已完成（去重后新增 群 %1 / 频道 %2）"_q
						.arg(groups)
						.arg(channels)
					: u"已完成（群 %1 / 频道 %2）"_q
						.arg(groups)
						.arg(channels);
			}
		} else if ((finished || doneCount > 0) && _running && _keywords.size() > 1) {
			auto groups = 0;
			auto channels = 0;
			countRunItems(_bots[i].username, QString(), groups, channels);
			status.state = u"✅"_q;
			status.detail = u"已完成 %1 词（群 %2 / 频道 %3）"_q
				.arg(std::max(doneCount, 1))
				.arg(groups)
				.arg(channels);
		} else if (finished && _running) {
			auto groups = 0;
			auto channels = 0;
			countRunItems(
				_bots[i].username,
				_progress.keyword,
				groups,
				channels);
			status.state = u"✅"_q;
			status.detail = _progress.hasHistoryContext
				? u"「%1」已完成（去重后新增 群 %2 / 频道 %3）"_q
					.arg(_progress.keyword)
					.arg(groups)
					.arg(channels)
				: u"「%1」已完成（群 %2 / 频道 %3）"_q
					.arg(_progress.keyword)
					.arg(groups)
					.arg(channels);
		} else if (i == _botIndex && _running) {
			status.state = _paused ? u"已暂停"_q : u"进行中"_q;
			status.detail = _progress.keyword;
		} else {
			status.state = u"待采集"_q;
		}
		_progress.bots.push_back(std::move(status));
	}
	_updates.fire({});
}

void AccountJob::arm(crl::time delay, Fn<void()> action) {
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

void AccountJob::onTimer() {
	if (!_running || _paused) {
		return;
	}
	auto action = std::move(_onTimer);
	_onTimer = nullptr;
	if (action) {
		action();
	}
}

void AccountJob::onQuiet() {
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

bool AccountJob::searchReplyReady() const {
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

int AccountJob::randomDelay(int minSeconds, int maxSeconds) const {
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

Main::Account *AccountJob::accountFor(uint64 userId) const {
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

bool AccountJob::failed(uint64 userId) const {
	for (const auto &item : settings().accounts.failed) {
		if (item.userId == userId) {
			return true;
		}
	}
	return false;
}

bool AccountJob::disabled(uint64 userId) const {
	return ranges::contains(settings().accounts.disabled, userId);
}

std::vector<not_null<Main::Account*>> AccountJob::healthyAccounts() const {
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
	push(settings().accounts.workingUserId);
	for (const auto id : settings().accounts.backupOrder) {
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

int AccountJob::healthyBackups() const {
	auto count = 0;
	for (const auto account : healthyAccounts()) {
		const auto id = account->session().userId().bare;
		if (id != _activeUserId && _owner->accountIdle(id)) {
			++count;
		}
	}
	return count;
}

QString AccountJob::accountLabel(uint64 userId) const {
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

QString AccountJob::checkpointText() const {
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

void AccountJob::rememberFailure(uint64 userId, const QString &reason) {
	for (auto &item : settings().accounts.failed) {
		if (item.userId == userId) {
			item.reason = reason;
			saveSettings();
			return;
		}
	}
	settings().accounts.failed.push_back({ userId, reason });
	saveSettings();
}

std::vector<AccountRow> AccountJob::accountRows() const {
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
		row.working = (userId == settings().accounts.workingUserId);
		row.backup = !row.working && !disabled(userId);
		if (failed(userId)) {
			row.badge = AccountBadge::Failed;
			for (const auto &item : settings().accounts.failed) {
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

void AccountJob::setWorkingAccount(uint64 userId) {
	settings().accounts.workingUserId = userId;
	settings().accounts.disabled.erase(
		ranges::remove(settings().accounts.disabled, userId),
		settings().accounts.disabled.end());
	settings().accounts.backupOrder.erase(
		ranges::remove(settings().accounts.backupOrder, userId),
		settings().accounts.backupOrder.end());
	saveSettings();
}

void AccountJob::setBackupEnabled(uint64 userId, bool enabled) {
	if (userId == settings().accounts.workingUserId) {
		return;
	}
	auto &disabled = settings().accounts.disabled;
	auto &order = settings().accounts.backupOrder;
	disabled.erase(ranges::remove(disabled, userId), disabled.end());
	if (!enabled) {
		disabled.push_back(userId);
		order.erase(ranges::remove(order, userId), order.end());
	} else if (!ranges::contains(order, userId)) {
		order.push_back(userId);
	}
	saveSettings();
}

void AccountJob::moveBackup(uint64 userId, int delta) {
	auto &order = settings().accounts.backupOrder;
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

void AccountJob::clearAccountFailure(uint64 userId) {
	auto &failed = settings().accounts.failed;
	failed.erase(
		ranges::remove(
			failed,
			userId,
			&FailedAccount::userId),
		failed.end());
	saveSettings();
}

void AccountJob::clearAllFailures() {
	settings().accounts.failed.clear();
	saveSettings();
}

void AccountJob::notice(
		bool enabled,
		Main::Session *session,
		const QString &text) {
	if (!settings().notify.enabled || !enabled) {
		return;
	}
	_notifier.send(
		settings(),
		session,
		u"账号：%1\n"_q.arg(accountLabel(_ownerUserId)) + text,
		[=](bool ok, const QString &detail) {
		log(ok ? u"通知已发送"_q : detail);
		publish();
	});
}

void AccountJob::bindSession(not_null<Main::Session*> session) {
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

void AccountJob::dropPeer() {
	if (_bind && _requestId) {
		_bind->api.request(base::take(_requestId)).cancel();
	}
	_peerId = 0;
	_sentId = 0;
	_resultId = 0;
	_lockedResult = false;
	_fingerprint.clear();
}

void AccountJob::failover(const QString &reason, const QString &code) {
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

void AccountJob::failoverNow(const QString &reason, const QString &code) {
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
			const auto id = account->session().userId().bare;
			if (id != failedId && _owner->accountIdle(id)) {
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
			settings().notify.onExhausted,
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
		settings().notify.onFailover,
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

void AccountJob::switchTo(not_null<Main::Account*> account, Phase next) {
	const auto target = account->sessionExists()
		? account->session().userId().bare
		: 0;
	if (!target) {
		failover(u"掉线"_q, u"NO_SESSION"_q);
		return;
	}
	bindSession(&account->session());
	enter(next);
}

void AccountJob::enter(Phase phase) {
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
				if (_bind && _resultId) {
					if (const auto item = _bind->session->data().message(
							FullMsgId(_peerId, _resultId))) {
						if (SolveCaptcha(item).captcha) {
							skipCaptcha();
							return;
						}
					}
				}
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

void AccountJob::checkSentFailed() {
	if (!_bind || !_sentId || !_peerId) {
		return;
	}
	const auto item = _bind->session->data().message(
		FullMsgId(_peerId, _sentId));
	if (item && item->hasFailed()) {
		failover(u"发送失败"_q, u"SEND_FAIL"_q);
	}
}

void AccountJob::revealPeer() {
	if (!_keepChat || !_peerId || !_bind) {
		return;
	}
	auto *window = Core::App().activePrimaryWindow();
	const auto controller = window ? window->sessionController() : nullptr;
	if (!controller
		|| controller->session().userId().bare
			!= _bind->session->userId().bare) {
		return;
	}
	if (const auto peer = _bind->session->data().peerLoaded(_peerId)) {
		controller->showPeerHistory(
			peer,
			Window::SectionShow(
				Window::SectionShow::Way::ClearStack,
				anim::type::instant,
				anim::activation::background));
	}
}

void AccountJob::onMessage(not_null<HistoryItem*> item) {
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
		if (SolveCaptcha(item).captcha || FindUrlVerify(item).found) {
			_resultId = item->id;
			handleCaptcha(item);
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

void AccountJob::resolveBot() {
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
	if (_captchaStreak.value(username) >= 2) {
		noteCaptchaSkip(u"连续验证失败，本批后续关键词跳过"_q);
		finishBotKeyword(false);
		return;
	}
	_captchaTries = 0;
	_captchaPending = false;
	_urlVerify = false;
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
		beginBotSearch();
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

void AccountJob::beginBotSearch() {
	if (!_bind || !_peerId || _botIndex >= int(_bots.size())) {
		enter(Phase::SendKeyword);
		return;
	}
	const auto &bot = _bots[_botIndex];
	const auto username = CleanUsername(bot.username);
	if (BotStarted(_ownerUserId, username, bot.startParam)) {
		enter(Phase::SendKeyword);
		return;
	}
	const auto peer = _bind->session->data().peerLoaded(_peerId);
	const auto user = peer ? peer->asUser() : nullptr;
	if (!user) {
		enter(Phase::SendKeyword);
		return;
	}
	const auto history = _bind->session->data().history(peer);
	const auto needsStart = !bot.startParam.isEmpty()
		|| history->isEmpty();
	MarkBotStarted(_ownerUserId, username, bot.startParam);
	if (!needsStart) {
		enter(Phase::SendKeyword);
		return;
	}
	if (!bot.startParam.isEmpty()) {
		log(u"首次使用 @%1，发送推广启动参数"_q.arg(username));
		const auto randomId = QRandomGenerator::global()->generate64();
		_bind->api.request(MTPmessages_StartBot(
			user->inputUser(),
			MTP_inputPeerEmpty(),
			MTP_long(randomId),
			MTP_string(bot.startParam)
		)).done([=](const MTPUpdates &result) {
			_bind->session->api().applyUpdates(result);
		}).send();
	} else {
		log(u"首次使用 @%1，发送 /start"_q.arg(username));
		auto action = Api::SendAction(history);
		action.clearDraft = false;
		auto message = Api::MessageToSend(std::move(action));
		message.textWithTags = { u"/start"_q };
		_bind->session->api().sendMessage(std::move(message));
	}
	arm(crl::time(1800), [=] {
		enter(Phase::SendKeyword);
	});
}

void AccountJob::sendKeyword() {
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

void AccountJob::clickCategory() {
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

void AccountJob::afterCategorySettle() {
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
				settings().switchDelayMin,
				settings().switchDelayMax);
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

void AccountJob::clickNext() {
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
	if (!next || !settings().autoPage || !settings().clickNext) {
		log(_plainCatalog
			? u"没有下一页，结束当前机器人"_q
			: u"没有下一页，换下一个分类"_q);
		if (_plainCatalog) {
			finishBotKeyword();
			return;
		}
		advanceCategory();
		const auto seconds = randomDelay(
			settings().switchDelayMin,
			settings().switchDelayMax);
		arm(crl::time(seconds) * 1000, [=] { enter(Phase::ClickCategory); });
		return;
	}
	if (settings().stopWhenNoNext && next->data.isEmpty()) {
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

void AccountJob::afterPageSettle() {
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
			settings().switchDelayMin,
			settings().switchDelayMax);
		arm(crl::time(seconds) * 1000, [=] { enter(Phase::ClickCategory); });
		return;
	}
	_settleRetries = 0;
	_fingerprint = fingerprint;
	++_page;
	collectPage(false);
}

void AccountJob::collectPage(bool fromCategory) {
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
		settings().filterAds,
		_plainCatalog ? std::optional<Category>() : category);
	auto added = 0;
	auto pageDupes = 0;
	auto pageHistoryDupes = 0;
	for (const auto &row : rows) {
		const auto rowCategory = row.category.value_or(category);
		if (row.remark.isEmpty()
			&& row.category
			&& !settings().categories[int(*row.category)]) {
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
		if (settings().dedupeByLink && _links.contains(key)) {
			if (!row.remark.isEmpty()) {
				for (auto &stored : _results) {
					if (NormalizeLink(stored.link) == key
						&& stored.remark.isEmpty()) {
						stored.remark = row.remark;
					}
				}
			}
			++_progress.skippedDupes;
			++pageDupes;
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
		log(u"第 %1 页解析 %2 条，去重 %3 条（含历史对照 %4 条），新增 %5 条"_q
			.arg(_page)
			.arg(rows.size())
			.arg(pageDupes)
			.arg(pageHistoryDupes)
			.arg(added));
	} else {
		log(u"第 %1 页解析 %2 条，去重 %3 条，新增 %4 条"_q
			.arg(_page)
			.arg(rows.size())
			.arg(pageDupes)
			.arg(added));
	}
	enqueueAdmins(before);
	const auto pageCap = std::max(0, settings().maxPages);
	const auto more = fromCategory
		|| (_page < pageCap);
	auto next = Phase::ClickCategory;
	auto delaySeconds = randomDelay(
		settings().switchDelayMin,
		settings().switchDelayMax);
	if (more
		&& settings().autoPage
		&& settings().clickNext
		&& _page < pageCap) {
		next = Phase::ClickNext;
		delaySeconds = randomDelay(
			settings().pageDelayMin,
			settings().pageDelayMax);
		_progress.detail = u"下一页将在 %1 秒后（间隔 %2–%3 秒）"_q
			.arg(delaySeconds)
			.arg(settings().pageDelayMin)
			.arg(settings().pageDelayMax);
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
			.arg(settings().adminDelayMin)
			.arg(settings().adminDelayMax);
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

void AccountJob::finishCategory() {
	_resultId = 0;
	_lockedResult = false;
	if (_categoryIndex >= int(_categories.size())) {
		finishBotKeyword();
		return;
	}
	enter(Phase::ClickCategory);
}

void AccountJob::noteTypeCount(Category type, bool kept, bool duplicate) {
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

void AccountJob::countRunItems(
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

void AccountJob::noteBotKeywordDone() {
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
	if (!ranges::contains(_finishedBots, _bots[_botIndex].username)) {
		_finishedBots.push_back(_bots[_botIndex].username);
	}
	const auto username = _bots[_botIndex].username;
	_botDoneKeywords[username] = _botDoneKeywords.value(username) + 1;
	_captchaStreak[username] = 0;
}

void AccountJob::noteSearchStageDone() {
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

void AccountJob::resetHomeNav() {
	_returningHome = false;
	_triedHomeForCategory = false;
}

void AccountJob::advanceCategory() {
	++_categoryIndex;
	resetHomeNav();
}

void AccountJob::noteCaptchaSkip(const QString &reason) {
	if (_botIndex < 0 || _botIndex >= int(_bots.size())) {
		return;
	}
	const auto username = _bots[_botIndex].username;
	const auto keyword = (_keywordIndex >= 0 && _keywordIndex < int(_keywords.size()))
		? _keywords[_keywordIndex]
		: QString();
	if (!ranges::contains(_captchaSkippedBots, username)) {
		_captchaSkippedBots.push_back(username);
	}
	auto &list = _botSkippedKeywords[username];
	if (!keyword.isEmpty() && !list.contains(keyword)) {
		list.push_back(keyword);
	}
	_captchaStreak[username] = _captchaStreak.value(username) + 1;
	auto skip = CaptchaSkip();
	skip.keyword = keyword;
	skip.bot = username;
	skip.reason = reason;
	skip.time = QDateTime::currentDateTime().toString(u"yyyy-MM-dd HH:mm:ss"_q);
	skip.runId = _currentRunId;
	_skips.push_back(std::move(skip));
	persist();
	log(u"@%1 跳验证"_q.arg(username));
}

void AccountJob::skipCaptcha() {
	noteCaptchaSkip(u"触发跳转验证未自动通过"_q);
	_captchaPending = false;
	_urlVerify = false;
	finishBotKeyword(false);
}

void AccountJob::afterCaptchaClick() {
	_captchaPending = false;
	if (!_running || _paused) {
		return;
	}
	if (_bind && _peerId) {
		if (const auto item = _bind->session->data().message(
				FullMsgId(_peerId, _resultId))) {
			if (searchReplyReady() && !SolveCaptcha(item).captcha) {
				_quiet.callOnce(kSettle);
				return;
			}
		}
		const auto history = _bind->session->data().history(
			_bind->session->data().peer(_peerId));
		if (const auto last = history->lastMessage()) {
			if (last->id != _resultId && !SolveCaptcha(last).captcha) {
				const auto buttons = ReadButtons(last);
				if (!FindCategoryButtons(buttons).empty()
					|| FindNextButton(buttons, _page, last->originalText().text)
					|| MessageHasResultLinks(last)) {
					_resultId = last->id;
					_lockedResult = true;
					_quiet.callOnce(kSettle);
					return;
				}
			}
		}
	}
	if (_captchaTries < 2) {
		log(u"验证后未出现结果，重新发送关键词"_q);
		enter(Phase::SendKeyword);
		return;
	}
	skipCaptcha();
}

void AccountJob::finishUrlVerify(bool ok) {
	_urlVerify = false;
	_captchaPending = false;
	if (_searchPeerId) {
		_peerId = _searchPeerId;
	}
	if (!ok) {
		skipCaptcha();
		return;
	}
	log(u"跳转验证已处理，重新发送关键词"_q);
	enter(Phase::SendKeyword);
}

void AccountJob::beginUrlVerify(const UrlVerify &verify) {
	if (!_bind || _captchaPending) {
		return;
	}
	_captchaPending = true;
	_urlVerify = true;
	_searchPeerId = _peerId;
	_verifyBot = verify.bot;
	_verifyParam = verify.param;
	log(u"开始跳转验证 @%1"_q.arg(verify.bot));
	const auto session = _bind->session;
	const auto adopt = [=](not_null<PeerData*> peer) {
		if (!peer->isUser() || !peer->asUser()->isBot()) {
			finishUrlVerify(false);
			return;
		}
		_verifyPeerId = peer->id;
		const auto history = session->data().history(peer);
		auto action = Api::SendAction(history);
		action.clearDraft = false;
		auto message = Api::MessageToSend(std::move(action));
		message.textWithTags = { u"/start "_q + _verifyParam };
		session->api().sendMessage(std::move(message));
		arm(crl::time(3000), [=] {
			if (!_urlVerify || !_bind) {
				return;
			}
			const auto verifyPeer = _bind->session->data().peerLoaded(_verifyPeerId);
			if (!verifyPeer) {
				finishUrlVerify(false);
				return;
			}
			const auto history = _bind->session->data().history(verifyPeer);
			const auto last = history->lastMessage();
			if (!last) {
				finishUrlVerify(false);
				return;
			}
			const auto confirm = FindConfirmButton(ReadButtons(last));
			if (!confirm) {
				finishUrlVerify(true);
				return;
			}
			_bind->api.request(MTPmessages_GetBotCallbackAnswer(
				MTP_flags(MTPmessages_GetBotCallbackAnswer::Flag::f_data),
				verifyPeer->input(),
				MTP_int(last->id),
				MTP_bytes(confirm->data),
				MTP_inputCheckPasswordEmpty()
			)).send();
			arm(crl::time(2500), [=] { finishUrlVerify(true); });
		});
	};
	if (const auto peer = session->data().peerByUsername(verify.bot)) {
		adopt(peer);
		return;
	}
	using Flag = MTPcontacts_ResolveUsername::Flag;
	_bind->api.request(MTPcontacts_ResolveUsername(
		MTP_flags(Flag()),
		MTP_string(verify.bot),
		MTP_string(QString())
	)).done([=](const MTPcontacts_ResolvedPeer &result) {
		result.match([&](const MTPDcontacts_resolvedPeer &data) {
			session->data().processUsers(data.vusers());
			session->data().processChats(data.vchats());
			const auto peerId = peerFromMTP(data.vpeer());
			if (const auto peer = session->data().peerLoaded(peerId)) {
				adopt(peer);
			} else {
				finishUrlVerify(false);
			}
		});
	}).fail([=](const MTP::Error &) {
		finishUrlVerify(false);
	}).send();
}

void AccountJob::handleCaptcha(not_null<HistoryItem*> item) {
	if (_captchaPending) {
		return;
	}
	const auto username = (_botIndex >= 0 && _botIndex < int(_bots.size()))
		? _bots[_botIndex].username
		: QString();
	if (!username.isEmpty() && _captchaStreak.value(username) >= 2) {
		skipCaptcha();
		return;
	}
	const auto urlVerify = FindUrlVerify(item);
	if (urlVerify.found) {
		beginUrlVerify(urlVerify);
		return;
	}
	const auto solved = SolveCaptcha(item);
	if (!solved.solved || _captchaTries >= 2 || !_bind) {
		skipCaptcha();
		return;
	}
	++_captchaTries;
	_captchaPending = true;
	log(u"自动通过算术验证（%1 %2 %3 = %4）"_q
		.arg(solved.left)
		.arg(solved.op)
		.arg(solved.right)
		.arg(solved.answer));
	_requestId = _bind->api.request(MTPmessages_GetBotCallbackAnswer(
		MTP_flags(MTPmessages_GetBotCallbackAnswer::Flag::f_data),
		item->history()->peer->input(),
		MTP_int(item->id),
		MTP_bytes(solved.button.data),
		MTP_inputCheckPasswordEmpty()
	)).done([=](const MTPmessages_BotCallbackAnswer &) {
		_requestId = 0;
	}).fail([=](const MTP::Error &) {
		_requestId = 0;
	}).send();
	arm(crl::time(2500), [=] { afterCaptchaClick(); });
}

void AccountJob::finishBotKeyword(bool counted) {
	if (counted) {
		noteBotKeywordDone();
	}
	dropPeer();
	_categoryIndex = 0;
	resetHomeNav();
	_page = 0;
	++_botIndex;
	if (_botIndex < int(_bots.size())) {
		const auto seconds = randomDelay(
			settings().switchDelayMin,
			settings().switchDelayMax);
		_progress.detail = u"切换机器人将在 %1 秒后"_q.arg(seconds);
		log(_progress.detail);
		publish();
		arm(crl::time(seconds) * 1000, [=] { enter(Phase::ResolveBot); });
		return;
	}
	++_keywordIndex;
	_botIndex = 0;
	_finishedBots.clear();
	if (_keywordIndex >= int(_keywords.size())) {
		noteSearchStageDone();
		enter(Phase::Finished);
		return;
	}
	_captchaSkippedBots.clear();
	log(u"关键词「%1」已完成，开始下一个关键词"_q.arg(
		_keywords[_keywordIndex - 1]));
	const auto seconds = randomDelay(
		settings().switchDelayMin,
		settings().switchDelayMax);
	arm(crl::time(seconds) * 1000, [=] { enter(Phase::ResolveBot); });
}

void AccountJob::enqueueAdmins(int fromIndex) {
	if (!settings().collectAdmins && !_adminOnly) {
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

void AccountJob::applyAdmins(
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
		settings().adminDelayMin,
		settings().adminDelayMax);
	_progress.detail = u"下一条管理员将在 %1 秒后"_q.arg(seconds);
	publish();
	arm(crl::time(seconds) * 1000, [=] { enter(Phase::FetchAdmin); });
}

void AccountJob::noteHiddenAdmins(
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

void AccountJob::loadAdmins(int index, not_null<PeerData*> peer) {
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

void AccountJob::fetchNextAdmin() {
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

void AccountJob::continueAfterAdmins() {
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

void AccountJob::handleApiFail(const QString &type, Phase retry) {
	const auto failure = Classify(
		type,
		settings().accounts.floodFailoverSeconds);
	if (failure.fatal) {
		failover(failure.reason, type);
		return;
	}
	if (failure.floodSeconds > 0) {
		if (settings().respectFloodWait) {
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

void AccountJob::backfillAdmins(int runId) {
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
	auto *account = accountFor(_ownerUserId);
	if (!account || !account->sessionExists()) {
		log(u"当前账号未登录，无法补采"_q);
		publish();
		return;
	}
	switchTo(account, Phase::FetchAdmin);
}

void AccountJob::start(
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
	for (const auto &bot : settings().bots) {
		if (bot.enabled && !CleanUsername(bot.username).isEmpty()) {
			auto copy = bot;
			copy.username = CleanUsername(bot.username);
			_bots.push_back(std::move(copy));
		}
	}
	_categories.clear();
	for (const auto category : AllCategories()) {
		if (settings().categories[int(category)]) {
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
	auto *account = accountFor(_ownerUserId);
	if (!account
		|| !account->sessionExists()
		|| account->session().frozen()
		|| failed(_ownerUserId)) {
		log(u"当前账号不可用，无法开始搜索"_q);
		publish();
		return;
	}
	if (!_owner->accountIdle(_ownerUserId)) {
		log(u"当前账号正在执行其他采集任务"_q);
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
	_captchaSkippedBots.clear();
	_botSkippedKeywords.clear();
	_botDoneKeywords.clear();
	_captchaStreak.clear();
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
	switchTo(account, Phase::ResolveBot);
}

void AccountJob::pause() {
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

void AccountJob::resume() {
	if (!_running) {
		return;
	}
	_paused = false;
	_progress.paused = false;
	_progress.waitingAccounts = false;
	log(u"继续任务"_q);
	if (!_bind) {
		auto *account = accountFor(_ownerUserId);
		if (!account
			|| !account->sessionExists()
			|| account->session().frozen()
			|| failed(_ownerUserId)) {
			account = nullptr;
			for (const auto candidate : healthyAccounts()) {
				const auto id = candidate->session().userId().bare;
				if (_owner->accountIdle(id)) {
					account = candidate.get();
					break;
				}
			}
		}
		if (!account) {
			_paused = true;
			_progress.waitingAccounts = true;
			log(u"仍然没有可用账号"_q);
			publish();
			return;
		}
		switchTo(account, _adminOnly
			? Phase::FetchAdmin
			: Phase::ResolveBot);
		return;
	}
	enter(_phase == Phase::Idle ? Phase::ResolveBot : _phase);
}

void AccountJob::stop() {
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

void AccountJob::finishRun(bool completed) {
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
		if (settings().collectAdmins) {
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
			settings().notify.onFinished,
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

void AccountJob::sendFinishedExcel(Main::Session *session) {
	if (!settings().notify.enabled || !settings().notify.sendExcel) {
		return;
	}
	auto rows = resultsForRun(_countRunId);
	auto skips = std::vector<CaptchaSkip>();
	for (const auto &skip : _skips) {
		if (!_countRunId || skip.runId == _countRunId) {
			skips.push_back(skip);
		}
	}
	if (rows.empty() && skips.empty()) {
		return;
	}
	const auto filename = ExportFileName(
		rows,
		QString(),
		u".xlsx"_q,
		accountLabel(_ownerUserId),
		int(skips.size()));
	const auto bytes = BuildXlsx(rows, 0, false, skips);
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
		settings(),
		session,
		bytes,
		filename,
		caption,
		[=](bool ok, const QString &detail) {
			log(ok ? u"结果表格已发送到通知频道"_q : detail);
			publish();
		});
}

void AccountJob::sendTest(Fn<void(bool, const QString &)> done) {
	Main::Session *session = nullptr;
	if (const auto healthy = healthyAccounts(); !healthy.empty()) {
		session = &healthy.front()->session();
	} else if (_controller) {
		session = &_controller->session();
	}
	_notifier.send(
		settings(),
		session,
		u"【搜索采集】测试通知\n通知频道已接通。冻结切号、备用号用尽和任务完成提醒会发到这里。"_q,
		std::move(done));
}

Service &Service::Instance() {
	static auto service = Service();
	return service;
}

Service::Service()
: _settings(LoadSettings()) {
	MigrateLegacyCollector(_settings.accounts.workingUserId);
}

void Service::saveSettings() {
	SaveSettings(_settings);
	noteJobUpdate();
}

void Service::resetSettings() {
	const auto accounts = _settings.accounts;
	const auto notify = _settings.notify;
	const auto exportDir = _settings.exportDir;
	_settings = DefaultSettings();
	_settings.accounts = accounts;
	_settings.notify = notify;
	_settings.exportDir = exportDir;
	saveSettings();
}

void Service::selectAccount(uint64 userId) {
	if (!userId) {
		return;
	}
	if (!_settings.accounts.workingUserId) {
		MigrateLegacyCollector(userId);
	}
	_selectedUserId = userId;
	job(userId);
	noteJobUpdate();
}

AccountJob &Service::job(uint64 userId) {
	for (const auto &item : _jobs) {
		if (item->userId() == userId) {
			return *item;
		}
	}
	_jobs.push_back(std::make_unique<AccountJob>(userId, this));
	return *_jobs.back();
}

AccountJob &Service::selectedJob() {
	if (!_selectedUserId) {
		if (const auto window = Core::App().activePrimaryWindow()) {
			if (const auto session = window->maybeSession()) {
				_selectedUserId = session->userId().bare;
			}
		}
	}
	if (!_selectedUserId) {
		_selectedUserId = _settings.accounts.workingUserId;
	}
	return job(_selectedUserId ? _selectedUserId : 1);
}

bool Service::accountIdle(uint64 userId) const {
	for (const auto &item : _jobs) {
		if (!item->busy()) {
			continue;
		}
		if (item->userId() == userId || item->workerId() == userId) {
			return false;
		}
	}
	return true;
}

QString Service::accountStatus(uint64 userId) const {
	for (const auto &item : _jobs) {
		if (item->userId() == userId) {
			return item->statusLabel();
		}
	}
	return u"空闲"_q;
}

const std::vector<ResultRow> &Service::results() const {
	if (!_selectedUserId) {
		return _emptyResults;
	}
	return const_cast<Service*>(this)->job(_selectedUserId).results();
}

const std::vector<CollectionRecord> &Service::records() const {
	if (!_selectedUserId) {
		return _emptyRecords;
	}
	return const_cast<Service*>(this)->job(_selectedUserId).records();
}

std::vector<ResultRow> Service::resultsForKeyword(const QString &keyword) const {
	return const_cast<Service*>(this)->selectedJob().resultsForKeyword(keyword);
}

std::vector<CollectionRecord> Service::keywordRecords() const {
	return const_cast<Service*>(this)->selectedJob().keywordRecords();
}

std::vector<CaptchaSkip> Service::skipsForKeyword(const QString &keyword) const {
	return const_cast<Service*>(this)->selectedJob().skipsForKeyword(keyword);
}

void Service::setExportDir(const QString &path) {
	_settings.exportDir = path.trimmed();
	saveSettings();
}

void Service::clearResults() {
	selectedJob().clearResults();
}

void Service::deleteKeyword(const QString &keyword) {
	selectedJob().deleteKeyword(keyword);
}

const Progress &Service::progress() const {
	if (!_selectedUserId) {
		return _emptyProgress;
	}
	return const_cast<Service*>(this)->job(_selectedUserId).progress();
}

void Service::noteJobUpdate() {
	_updates.fire({});
}

bool Service::running() const {
	return const_cast<Service*>(this)->selectedJob().running();
}

std::vector<AccountRow> Service::accountRows() const {
	auto rows = std::vector<AccountRow>();
	if (!Core::App().domain().started()) {
		return rows;
	}
	for (const auto account : Core::App().domain().orderedAccounts()) {
		if (!account->sessionExists()) {
			continue;
		}
		const auto user = account->session().user();
		auto row = AccountRow();
		row.userId = peerToUser(user->id).bare;
		row.name = user->name();
		row.username = user->username();
		row.phone = user->phone();
		row.loggedIn = true;
		row.working = (row.userId == _settings.accounts.workingUserId);
		row.backup = !row.working
			&& !ranges::contains(_settings.accounts.disabled, row.userId);
		row.badge = accountIdle(row.userId)
			? AccountBadge::Standby
			: AccountBadge::Working;
		rows.push_back(std::move(row));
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
		ranges::remove(failed, userId, &FailedAccount::userId),
		failed.end());
	saveSettings();
}

void Service::clearAllFailures() {
	_settings.accounts.failed.clear();
	saveSettings();
}

void Service::setKeepChatVisible(bool keep) {
	for (const auto &item : _jobs) {
		item->setKeepChatVisible(keep);
	}
}

void Service::rememberWindow(not_null<Window::SessionController*> controller) {
	selectAccount(controller->session().userId().bare);
	selectedJob().rememberWindow(controller);
}

void Service::start(
		not_null<Window::SessionController*> controller,
		const QString &keywords) {
	if (!_selectedUserId) {
		selectAccount(controller->session().userId().bare);
	}
	selectedJob().start(controller, keywords);
}

void Service::pause() {
	selectedJob().pause();
}

void Service::resume() {
	selectedJob().resume();
}

void Service::stop() {
	selectedJob().stop();
}

void Service::sendTest(Fn<void(bool ok, const QString &detail)> done) {
	selectedJob().sendTest(std::move(done));
}

void Service::bindNotifyBot(Fn<void(bool ok, const QString &detail)> done) {
	const auto token = _settings.notify.botToken.trimmed();
	BindNotifyBot(token, [=](BoundNotifyBot bot) {
		if (!bot.ok) {
			done(false, bot.error.isEmpty() ? u"Token 无效"_q : bot.error);
			noteJobUpdate();
			return;
		}
		_settings.notify.botId = bot.id;
		_settings.notify.botName = bot.name;
		_settings.notify.botUsername = bot.username;
		_settings.notify.botAvatarPath = bot.avatarPath;
		saveSettings();
		done(true, bot.name);
	});
}

Main::Account *Service::accountFor(uint64 userId) const {
	if (!Core::App().domain().started()) {
		return nullptr;
	}
	for (const auto account : Core::App().domain().orderedAccounts()) {
		if (account->sessionExists()
			&& account->session().userId().bare == userId) {
			return account;
		}
	}
	return nullptr;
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

QString Service::exportAccountName() const {
	if (const auto account = accountFor(_selectedUserId)) {
		const auto user = account->session().user();
		if (!user->username().isEmpty()) {
			return user->username();
		}
		if (!user->name().isEmpty()) {
			return user->name();
		}
	}
	return QString::number(_selectedUserId);
}

} // namespace Ayu::SearchCollect
