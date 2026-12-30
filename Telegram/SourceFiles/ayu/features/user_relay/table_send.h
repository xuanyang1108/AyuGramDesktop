// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "rpl/event_stream.h"

#include <QtCore/QHash>
#include <QtCore/QMap>
#include <QtCore/QString>

#include <cstdint>
#include <map>
#include <memory>
#include <vector>

namespace Main {
class Session;
} // namespace Main

namespace TableSend {

enum class TaskStatus {
	Idle,
	Running,
	Paused,
	WaitingSlot,
	Finished,
	Stopped,
};

enum class RowState {
	Queued,
	Countdown,
	Sending,
	Sent,
	Error,
};

struct Row {
	QString seq;
	QString role;
	QString text;
	QString replySeq;
};

struct TargetGroup {
	std::uint64_t peerId = 0;
	QString title;
	QString username;
};

struct TimeSlot {
	QString start;
	QString end;
	int minSec = 8;
	int maxSec = 20;
};

struct GroupResult {
	std::uint64_t peerId = 0;
	RowState state = RowState::Queued;
	QString error;
	QString sentAt;
	std::int64_t messageId = 0;
};

struct QueueItem {
	Row row;
	RowState state = RowState::Queued;
	QString error;
	QString sentAt;
	std::uint64_t accountId = 0;
	std::vector<GroupResult> groups;
};

struct ScriptTask {
	QString id;
	QString name;
	std::vector<TargetGroup> targets;
	QString excelPath;
	QString fileName;
	std::vector<Row> rows;
	std::vector<QString> roles;
	std::map<std::uint64_t, QString> accountRole;
	QHash<QString, std::uint64_t> roleAccount;
	std::vector<TimeSlot> slots;
	bool autoReply = true;
	bool skipOnMuted = true;
	TaskStatus status = TaskStatus::Idle;
	int cursor = 0;
	int sentCount = 0;
	int skippedCount = 0;
	int skippedUnassigned = 0;
	int countdown = 0;
	QHash<std::uint64_t, int> sentByAccount;
	QHash<std::uint64_t, int> skippedByAccount;
	QMap<std::uint64_t, QString> lastSkipReasonByAccount;
	QString waitUntil;
	QString slotNote;
	std::vector<QueueItem> queue;
	QHash<QString, QHash<QString, std::int64_t>> sentIds;
};

class Engine final {
public:
	[[nodiscard]] static Engine &Instance();
	~Engine();

	void ensureStarted();

	[[nodiscard]] const std::vector<ScriptTask> &tasks() const;
	[[nodiscard]] ScriptTask *task(const QString &id);
	[[nodiscard]] const ScriptTask *task(const QString &id) const;

	QString createTask();
	void removeTask(const QString &id);
	void saveTask(const ScriptTask &task);

	[[nodiscard]] QString importError() const;
	bool importFile(const QString &id, const QString &path);
	void autoMatch(const QString &id);

	[[nodiscard]] QString validate(const QString &id) const;
	void start(const QString &id);
	void pause(const QString &id);
	void resume(const QString &id);
	void stop(const QString &id);
	void skipCurrent(const QString &id);
	void sendNow(const QString &id);
	void startFrom(const QString &id, int index);
	void ensureQueue(const QString &id);
	void resend(const QString &id, int index, std::uint64_t accountId);

	[[nodiscard]] int runningCount() const;
	[[nodiscard]] bool accountSending(std::uint64_t accountId) const;
	[[nodiscard]] QString accountBusyTask(
		std::uint64_t accountId,
		const QString &exceptId) const;

	[[nodiscard]] rpl::producer<> changes() const;
	[[nodiscard]] rpl::producer<> countdownTicks() const;

private:
	Engine();

	void load();
	void save() const;
	void bump();
	void tick();
	void rebuildQueue(ScriptTask &task);
	void rebuildRoleIndex(ScriptTask &task);
	void clearAccountStats(ScriptTask &task);
	void recountAccountStats(ScriptTask &task);
	void noteSent(ScriptTask &task, std::uint64_t accountId);
	void noteSkip(ScriptTask &task, std::uint64_t accountId);
	void undoResult(ScriptTask &task, const QueueItem &item);
	void pump(const QString &id);
	void schedule(const QString &id, int seconds);
	void sendRow(const QString &id, int index, std::uint64_t accountId, bool advance);
	void sendGroup(
		const QString &id,
		int index,
		int groupIndex,
		std::uint64_t accountId,
		bool advance);
	void finishGroup(
		const QString &id,
		int index,
		int groupIndex,
		bool ok,
		const QString &error,
		std::int64_t messageId,
		bool advance);
	[[nodiscard]] std::uint64_t accountForRole(
		const ScriptTask &task,
		const QString &role) const;
	[[nodiscard]] Main::Session *sessionFor(std::uint64_t accountId) const;

	std::vector<ScriptTask> _tasks;
	std::map<QString, std::unique_ptr<class TaskTimer>> _timers;
	std::map<QString, int> _pending;
	QString _importError;
	bool _loaded = false;
	rpl::event_stream<> _changes;
	rpl::event_stream<> _ticks;

};

[[nodiscard]] bool WriteTemplate(const QString &path);
[[nodiscard]] QString AccountMuted(
	Main::Session *session,
	const TargetGroup &target);
[[nodiscard]] std::vector<QString> TaskRoles(const ScriptTask &task);
[[nodiscard]] int MissingRoles(const ScriptTask &task);

} // namespace TableSend
