#include "ayu/features/account_cleaner/cleaner_registry.h"

#include "ayu/features/account_cleaner/cleaner_engine.h"
#include "core/application.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"

#include "base/flat_set.h"

#include <rpl/filter.h>

namespace Ayu::AccountCleaner {

Registry &Registry::Instance() {
	static auto instance = Registry();
	return instance;
}

void Registry::start() {
	if (_started) {
		return;
	}
	_started = true;
	watchSessions();
	Core::App().domain().accountsChanges(
	) | rpl::on_next([=] {
		watchSessions();
		dropMissing();
		notify();
	}, _lifetime);
}

void Registry::watchSessions() {
	_sessionWatches.clear();
	for (const auto &[index, account] : Core::App().domain().accounts()) {
		account->sessionChanges(
		) | rpl::filter([](Main::Session *session) {
			return session == nullptr;
		}) | rpl::on_next([=](Main::Session *) {
			dropMissing();
			notify();
		}, _sessionWatches[index]);
	}
}

Engine &Registry::engine(not_null<Main::Session*> session) {
	start();
	const auto i = _engines.find(session);
	if (i != end(_engines)) {
		return *i->second;
	}
	auto created = std::make_unique<Engine>(session);
	const auto raw = created.get();
	_engines.emplace(session, std::move(created));
	raw->changes() | rpl::on_next([=] {
		notify();
	}, raw->lifetime());
	return *raw;
}

Engine *Registry::find(Main::Session *session) const {
	if (!session) {
		return nullptr;
	}
	for (const auto &[key, runner] : _engines) {
		if (key.get() == session) {
			return runner.get();
		}
	}
	return nullptr;
}

void Registry::dropMissing() {
	auto alive = base::flat_set<not_null<Main::Session*>>();
	for (const auto &[index, account] : Core::App().domain().accounts()) {
		if (account->sessionExists()) {
			alive.emplace(&account->session());
		}
	}
	for (auto i = begin(_engines); i != end(_engines);) {
		if (!alive.contains(i->first)) {
			i->second->stop();
			i = _engines.erase(i);
		} else {
			++i;
		}
	}
}

void Registry::startAllCleanup() {
	start();
	for (const auto &[index, account] : Core::App().domain().accounts()) {
		if (!account->sessionExists()) {
			continue;
		}
		auto &runner = engine(&account->session());
		if (!runner.running()) {
			runner.startCleanupFresh();
		}
	}
	notify();
}

void Registry::startAllBotCheck() {
	start();
	for (const auto &[index, account] : Core::App().domain().accounts()) {
		if (!account->sessionExists()) {
			continue;
		}
		auto &runner = engine(&account->session());
		if (!runner.running()) {
			runner.startBotCheck();
		}
	}
	notify();
}

void Registry::stopAll() {
	for (auto &[session, runner] : _engines) {
		if (runner->running()) {
			runner->stop();
		}
	}
	notify();
}

int Registry::runningCount() const {
	auto result = 0;
	for (const auto &[session, runner] : _engines) {
		if (runner->running()) {
			++result;
		}
	}
	return result;
}

int Registry::loggedInCount() const {
	auto result = 0;
	for (const auto &[index, account] : Core::App().domain().accounts()) {
		if (account->sessionExists()) {
			++result;
		}
	}
	return result;
}

rpl::producer<> Registry::changes() const {
	return _changes.events();
}

void Registry::notify() {
	_changes.fire({});
}

} // namespace Ayu::AccountCleaner
