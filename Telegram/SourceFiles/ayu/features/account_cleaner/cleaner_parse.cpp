#include "ayu/features/account_cleaner/cleaner_parse.h"

#include "ayu/features/account_cleaner/cleaner_config.h"

#include <QtCore/QRegularExpression>
#include <QtCore/QUrl>
#include <QtCore/QUrlQuery>

namespace Ayu::AccountCleaner {
namespace {

[[nodiscard]] QString StripAt(QString value) {
	value = value.trimmed();
	if (value.startsWith(QChar('@'))) {
		value = value.mid(1);
	}
	return value;
}

[[nodiscard]] bool LooksLikeUsername(const QString &value) {
	static const auto re = QRegularExpression(
		u"^[A-Za-z][A-Za-z0-9_]{3,31}$"_q);
	return re.match(value).hasMatch();
}

[[nodiscard]] QString ExtractPath(QString line) {
	line = line.trimmed();
	if (line.startsWith(u"https://"_q, Qt::CaseInsensitive)
		|| line.startsWith(u"http://"_q, Qt::CaseInsensitive)) {
		const auto url = QUrl(line);
		auto path = url.path();
		if (path.startsWith(QChar('/'))) {
			path = path.mid(1);
		}
		return path;
	}
	if (line.startsWith(u"t.me/"_q, Qt::CaseInsensitive)
		|| line.startsWith(u"telegram.me/"_q, Qt::CaseInsensitive)
		|| line.startsWith(u"telegram.dog/"_q, Qt::CaseInsensitive)) {
		const auto slash = line.indexOf(QChar('/'));
		return (slash >= 0) ? line.mid(slash + 1) : QString();
	}
	return QString();
}

[[nodiscard]] QString QueryStart(const QString &line) {
	const auto qpos = line.indexOf(QChar('?'));
	if (qpos < 0) {
		return QString();
	}
	const auto query = QUrlQuery(line.mid(qpos + 1));
	return query.queryItemValue(u"start"_q);
}

} // namespace

QString NormalizeUsername(QString value) {
	return StripAt(std::move(value)).toLower();
}

ParsedTarget ParseTargetLine(const QString &line) {
	auto result = ParsedTarget{ .raw = line.trimmed() };
	if (result.raw.isEmpty() || result.raw.startsWith(QChar('#'))) {
		return result;
	}

	const auto start = QueryStart(result.raw);
	auto path = ExtractPath(result.raw);
	if (path.isEmpty()) {
		const auto username = StripAt(result.raw);
		if (LooksLikeUsername(username)) {
			result.kind = TargetKind::Username;
			result.username = username;
			result.badge = Zh("用户名 · 频道/群/机器人");
		} else {
			result.badge = Zh("无法识别");
		}
		return result;
	}

	if (path.startsWith(QChar('+'))) {
		result.kind = TargetKind::Invite;
		result.inviteHash = path.mid(1);
		result.badge = Zh("私密链接");
		return result;
	}
	if (path.startsWith(u"joinchat/"_q, Qt::CaseInsensitive)) {
		result.kind = TargetKind::Invite;
		result.inviteHash = path.mid(9);
		result.badge = Zh("私密链接");
		return result;
	}

	const auto slash = path.indexOf(QChar('/'));
	const auto username = (slash >= 0) ? path.left(slash) : path;
	if (!LooksLikeUsername(username)) {
		result.badge = Zh("无法识别");
		return result;
	}
	result.username = username;
	if (!start.isEmpty()) {
		result.kind = TargetKind::BotStart;
		result.startParam = start;
		result.badge = Zh("带参启动");
	} else {
		result.kind = TargetKind::Username;
		result.badge = Zh("公开群/频道");
	}
	return result;
}

std::vector<ParsedTarget> ParseTargetList(const QString &text) {
	auto result = std::vector<ParsedTarget>();
	const auto lines = text.split(QChar('\n'));
	result.reserve(lines.size());
	for (const auto &line : lines) {
		const auto parsed = ParseTargetLine(line);
		if (parsed.raw.isEmpty() || parsed.raw.startsWith(QChar('#'))) {
			continue;
		}
		result.push_back(parsed);
	}
	return result;
}

} // namespace Ayu::AccountCleaner
