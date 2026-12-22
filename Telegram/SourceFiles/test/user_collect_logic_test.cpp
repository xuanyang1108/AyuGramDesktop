// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/user_relay/collect_logic.h"

#include <iostream>
#include <string>

namespace {

int gFailures = 0;

void Expect(bool ok, const char *what) {
	if (ok) {
		return;
	}
	std::cerr << "FAIL " << what << '\n';
	++gFailures;
}

UserCollect::CollectSettings Base() {
	auto settings = UserCollect::CollectSettings();
	settings.enabled = true;
	settings.enabledAt = 1'000;
	settings.groups.push_back(UserCollect::CollectGroup{
		.peerId = 100,
		.bareId = 100,
		.title = "group",
	});
	return settings;
}

UserCollect::SpeakView Speak(std::uint64_t user, std::int64_t date) {
	auto speak = UserCollect::SpeakView();
	speak.groupId = 100;
	speak.userId = user;
	speak.date = date;
	speak.fromUser = true;
	return speak;
}

} // namespace

int main() {
	using namespace UserCollect;
	auto settings = Base();
	Expect(ValidateCollect(settings).empty(), "group is enough");
	Expect(AcceptSpeak(settings, Speak(7, 1'000)), "live after enable");
	Expect(!AcceptSpeak(settings, Speak(7, 999)), "before enable stays out");

	auto bot = Speak(8, 1'100);
	bot.bot = true;
	Expect(!AcceptSpeak(settings, bot), "bot skipped");
	auto service = Speak(7, 1'100);
	service.service = true;
	Expect(!AcceptSpeak(settings, service), "service skipped");
	auto anonymous = Speak(0, 1'100);
	anonymous.fromUser = false;
	Expect(!AcceptSpeak(settings, anonymous), "anonymous skipped");

	settings.startTime = 2'000;
	Expect(!AcceptSpeak(settings, Speak(7, 1'500)), "before start");
	Expect(AcceptSpeak(settings, Speak(7, 2'000)), "start inclusive");

	auto users = std::vector<CollectedUser>();
	auto first = CollectedUser{
		.groupId = 100,
		.bareGroupId = 100,
		.userId = 7,
		.groupTitle = "group",
		.username = "alice",
		.displayName = "Alice",
		.firstSeen = 3'000,
		.lastSpeak = 2'100,
	};
	Expect(RememberSpeak(users, first, true), "first row");
	Expect(users.size() == 1 && users.front().speakCount == 1, "first count");
	auto again = first;
	again.username = "alice2";
	again.displayName = "Alice Two";
	again.firstSeen = 4'000;
	again.lastSpeak = 2'400;
	Expect(RememberSpeak(users, again, true), "same user updates");
	Expect(users.size() == 1, "no duplicate row");
	Expect(users.front().speakCount == 2, "second message counted");
	Expect(users.front().username == "alice2", "username refreshed");
	Expect(users.front().lastSpeak == 2'400, "latest speak kept");
	Expect(users.front().firstSeen == 3'000, "first collect time stays");
	auto older = again;
	older.lastSpeak = 2'000;
	Expect(!RememberSpeak(users, older, false), "repeat message is not counted");
	Expect(users.front().speakCount == 2, "count stays");

	auto other = first;
	other.userId = 9;
	other.username.clear();
	other.displayName = "Bob";
	other.speakCount = 0;
	Expect(RememberSpeak(users, other, true), "second user");
	Expect(RememberSpeak(users, other, true), "second user again");
	Expect(RememberSpeak(users, other, true), "second user third");
	const auto report = BuildCollectReport(users, "2026-12-22 12:00:00");
	Expect(report.find("【群发言用户采集汇总】") == 0, "report title");
	Expect(report.find("无用户名") != std::string::npos, "missing username");
	Expect(report.find("发言总数（2 条）") != std::string::npos, "speak total");
	Expect(
		report.find("Bob") < report.find("Alice Two"),
		"more messages come first");

	const auto row = FormatCollectRow(users.front());
	Expect(row.find("@alice2") != std::string::npos, "username has at");
	Expect(CollectCsvHeader().find("发言条数") != std::string::npos, "count column");
	Expect(CollectCsvHeader().find("群名称") == 0, "chinese header");
	Expect(
		CollectStatus(settings, 1, true, {}).find("正在回溯历史") == 0,
		"scan status");

	if (gFailures) {
		std::cerr << gFailures << " failed\n";
		return 1;
	}
	std::cout << "user collect logic tests passed\n";
	return 0;
}
