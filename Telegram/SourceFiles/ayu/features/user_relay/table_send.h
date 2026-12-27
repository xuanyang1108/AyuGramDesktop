// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "base/timer.h"
#include "rpl/event_stream.h"

#include <QtCore/QString>

#include <cstdint>
#include <map>
#include <optional>
#include <vector>

namespace Main {
class Session;
} // namespace Main

namespace TableSend {

enum class Pace {
	TableWait,
	RandomWait,
	Clock,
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
	QString wait;
};

struct QueueItem {
	Row row;
	RowState state = RowState::Queued;
	QString error;
	QString sentAt;
	std::uint64_t accountId = 0;
	std::int64_t messageId = 0;
	int waitSeconds = 0;
};

struct Target {
	std::uint64_t peerId = 0;
	QString title;
	QString username;
};

class Engine final {
public:
	[[nodiscard]] static Engine &Instance();

	void ensureStarted();

	[[nodiscard]] const Target &target() const;
	void setTarget(Target target);

	[[nodiscard]] const std::vector<Row> &rows() const;
	[[nodiscard]] QString fileName() const;
	[[nodiscard]] QString importError() const;
	bool importFile(const QString &path);
	void clearRows();

	[[nodiscard]] std::vector<QString> roles() const;
	[[nodiscard]] std::uint64_t accountFor(const QString &role) const;
	void setAccountFor(const QString &role, std::uint64_t accountId);
	void autoMatchRoles();

	[[nodiscard]] Pace pace() const;
	void setPace(Pace pace);
	[[nodiscard]] int randomMin() const;
	[[nodiscard]] int randomMax() const;
	void setRandomRange(int minimum, int maximum);
	[[nodiscard]] bool replyEnabled() const;
	void setReplyEnabled(bool enabled);
	[[nodiscard]] bool skipMuted() const;
	void setSkipMuted(bool enabled);
	[[nodiscard]] int startRow() const;
	void setStartRow(int row);

	[[nodiscard]] bool running() const;
	[[nodiscard]] bool paused() const;
	[[nodiscard]] bool finished() const;
	[[nodiscard]] bool stopped() const;
	[[nodiscard]] bool hasQueue() const;
	[[nodiscard]] const std::vector<QueueItem> &queue() const;
	[[nodiscard]] int cursor() const;
	[[nodiscard]] int countdown() const;
	[[nodiscard]] int successCount() const;
	[[nodiscard]] int skipCount() const;

	[[nodiscard]] QString validate() const;
	void start();
	void pause();
	void resume();
	void skipCurrent();
	void stop();
	void sendNow();
	void startFrom(int index);
	void resend(int index, std::uint64_t accountId);

	[[nodiscard]] rpl::producer<> changes() const;

private:
	Engine();

	void load();
	void save() const;
	void pump();
	void schedule(int seconds);
	void sendIndex(int index, std::uint64_t accountId, bool advance);
	void finishRow(int index, bool ok, const QString &error, std::int64_t messageId);
	[[nodiscard]] int delayFor(const QueueItem &item) const;
	[[nodiscard]] Main::Session *sessionFor(std::uint64_t accountId) const;
	void bump();

	Target _target;
	std::vector<Row> _rows;
	QString _fileName;
	QString _importError;
	std::map<QString, std::uint64_t> _roles;
	Pace _pace = Pace::TableWait;
	int _randomMin = 8;
	int _randomMax = 20;
	bool _replyEnabled = true;
	bool _skipMuted = true;
	int _startRow = 1;
	std::vector<QueueItem> _queue;
	std::map<QString, std::int64_t> _sentIds;
	int _cursor = 0;
	int _countdown = 0;
	bool _running = false;
	bool _paused = false;
	bool _finished = false;
	bool _stopped = false;
	bool _sending = false;
	base::Timer _timer;
	rpl::event_stream<> _changes;
};

[[nodiscard]] bool WriteTemplate(const QString &path);
[[nodiscard]] QString AccountMuted(
	Main::Session *session,
	const Target &target);

} // namespace TableSend
