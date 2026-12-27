#pragma once

#include "base/flat_map.h"

#include <memory>
#include <rpl/producer.h>

namespace Main {
class Session;
} // namespace Main

namespace Ayu::AccountCleaner {

class Engine;

class Registry final {
public:
	[[nodiscard]] static Registry &Instance();

	void start();
	[[nodiscard]] Engine &engine(not_null<Main::Session*> session);
	[[nodiscard]] Engine *find(Main::Session *session) const;

	void startAllCleanup();
	void startAllBotCheck();
	void stopAll();

	[[nodiscard]] int runningCount() const;
	[[nodiscard]] int loggedInCount() const;
	[[nodiscard]] rpl::producer<> changes() const;
	void notify();

private:
	Registry() = default;

	void dropMissing();
	void watchSessions();

	base::flat_map<not_null<Main::Session*>, std::unique_ptr<Engine>> _engines;
	base::flat_map<int, rpl::lifetime> _sessionWatches;
	rpl::event_stream<> _changes;
	rpl::lifetime _lifetime;
	bool _started = false;

};

} // namespace Ayu::AccountCleaner
