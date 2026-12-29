// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/observer/observer_logic.h"

#include <QtCore/QDateTime>

#include <algorithm>
#include <vector>

namespace Ayu::Observer {
namespace {

[[nodiscard]] QDateTime BeijingDateTime(std::int64_t timestamp) {
	return QDateTime::fromSecsSinceEpoch(timestamp + 8 * 3600, Qt::UTC);
}

[[nodiscard]] QString CompactSimilar(const QString &text) {
	auto result = QString();
	result.reserve(text.size());
	for (const auto ch : text) {
		if (ch.isLetterOrNumber()) {
			result.append(ch.toLower());
		}
	}
	return result;
}

} // namespace

QString BeijingDate(std::int64_t timestamp) {
	return BeijingDateTime(timestamp).toString(u"yyyy-MM-dd"_q);
}

QString BeijingTime(std::int64_t timestamp) {
	return BeijingDateTime(timestamp).toString(u"HH:mm"_q);
}

QString BeijingStamp(std::int64_t timestamp) {
	return BeijingDateTime(timestamp).toString(u"yyyy-MM-dd HH:mm:ss"_q);
}

QString TodayBeijing() {
	return QDateTime::currentDateTimeUtc()
		.addSecs(8 * 3600)
		.toString(u"yyyy-MM-dd"_q);
}

QString NormalizeText(const QString &text) {
	return text.simplified();
}

bool HighlySimilar(const QString &left, const QString &right) {
	const auto a = NormalizeText(left);
	const auto b = NormalizeText(right);
	if (a.isEmpty() || b.isEmpty()) {
		return false;
	}
	if (a.compare(b, Qt::CaseInsensitive) == 0) {
		return true;
	}
	const auto ca = CompactSimilar(a);
	const auto cb = CompactSimilar(b);
	if (ca.isEmpty() || cb.isEmpty()) {
		return false;
	}
	if (ca == cb) {
		return true;
	}
	const auto shorter = std::min(ca.size(), cb.size());
	const auto longer = std::max(ca.size(), cb.size());
	if (longer <= 0) {
		return false;
	}
	if ((ca.contains(cb) || cb.contains(ca))
		&& (double(shorter) / double(longer) >= 0.85)) {
		return true;
	}
	return false;
}

QString FirstLineSnippet(const QString &text, int limit) {
	auto line = text.trimmed();
	const auto cut = line.indexOf('\n');
	if (cut >= 0) {
		line = line.left(cut).trimmed();
	}
	if (line.size() > limit) {
		line = line.left(limit - 1) + u"…"_q;
	}
	return line;
}

QString ChannelPostLink(
		const QString &username,
		std::int64_t bareId,
		std::int32_t messageId) {
	if (!username.isEmpty()) {
		return u"https://t.me/%1/%2"_q.arg(username).arg(messageId);
	}
	return u"https://t.me/c/%1/%2"_q.arg(bareId).arg(messageId);
}

QString EscapeCsv(const QString &value) {
	auto escaped = value;
	escaped.replace('"', u"\"\""_q);
	if (escaped.contains(',')
		|| escaped.contains('"')
		|| escaped.contains('\n')
		|| escaped.contains('\r')) {
		return '"' + escaped + '"';
	}
	return escaped;
}

QByteArray WithUtf8Bom(const QString &body) {
	auto bytes = QByteArray("\xEF\xBB\xBF", 3);
	bytes += body.toUtf8();
	return bytes;
}

QString SpeakerCsv(const std::vector<SpeakerRow> &rows) {
	auto text = QString(
		u"日期,群名称,群ID,用户ID,用户名,显示名称,发言条数,高频标出条数,首次采集时间,最近发言时间\n"_q);
	for (const auto &row : rows) {
		const auto name = row.username.empty()
			? QString()
			: ('@' + QString::fromStdString(row.username));
		text += EscapeCsv(QString::fromStdString(row.date)) + ',';
		text += EscapeCsv(QString::fromStdString(row.groupTitle)) + ',';
		text += EscapeCsv(QString::number(row.bareId)) + ',';
		text += EscapeCsv(QString::number(row.userId)) + ',';
		text += EscapeCsv(name) + ',';
		text += EscapeCsv(QString::fromStdString(row.displayName)) + ',';
		text += EscapeCsv(QString::number(row.speakCount)) + ',';
		text += EscapeCsv(QString::number(row.spamCount)) + ',';
		text += EscapeCsv(BeijingStamp(row.firstSeen)) + ',';
		text += EscapeCsv(BeijingStamp(row.lastSpeak)) + '\n';
	}
	return text;
}

QString TextCsv(const std::vector<TextRow> &rows) {
	auto text = QString(
		u"日期,时间,群名称,群ID,用户ID,显示名称,用户名,文字内容,高频标记\n"_q);
	for (const auto &row : rows) {
		const auto name = row.username.empty()
			? QString()
			: ('@' + QString::fromStdString(row.username));
		text += EscapeCsv(QString::fromStdString(row.date)) + ',';
		text += EscapeCsv(QString::fromStdString(row.time)) + ',';
		text += EscapeCsv(QString::fromStdString(row.groupTitle)) + ',';
		text += EscapeCsv(QString::number(row.bareId)) + ',';
		text += EscapeCsv(QString::number(row.userId)) + ',';
		text += EscapeCsv(QString::fromStdString(row.displayName)) + ',';
		text += EscapeCsv(name) + ',';
		text += EscapeCsv(QString::fromStdString(row.text)) + ',';
		text += EscapeCsv(row.spam ? u"是"_q : u"否"_q) + '\n';
	}
	return text;
}

QString ChannelCsv(const std::vector<ChannelRow> &rows) {
	auto text = QString(
		u"日期,时间,频道名称,频道ID,内容标题,原帖链接,高频标记\n"_q);
	for (const auto &row : rows) {
		text += EscapeCsv(QString::fromStdString(row.date)) + ',';
		text += EscapeCsv(QString::fromStdString(row.time)) + ',';
		text += EscapeCsv(QString::fromStdString(row.channelTitle)) + ',';
		text += EscapeCsv(QString::number(row.bareId)) + ',';
		text += EscapeCsv(QString::fromStdString(row.title)) + ',';
		text += EscapeCsv(QString::fromStdString(row.link)) + ',';
		text += EscapeCsv(row.spam ? u"是"_q : u"否"_q) + '\n';
	}
	return text;
}

std::vector<QString> SplitTelegramText(const QString &text, int limit) {
	auto result = std::vector<QString>();
	auto rest = text;
	while (!rest.isEmpty()) {
		if (rest.size() <= limit) {
			result.push_back(rest);
			break;
		}
		auto cut = rest.lastIndexOf('\n', limit - 1);
		if (cut <= 0) {
			cut = limit;
		}
		result.push_back(rest.left(cut));
		rest = rest.mid(cut).trimmed();
		if (!rest.isEmpty()) {
			rest.prepend(u"【观察工具汇总】续\n"_q);
		}
	}
	return result;
}

QString BuildPushReport(const CollectedData &data, const QString &stamp) {
	auto text = u"【观察工具汇总】 "_q + stamp + '\n';
	text += u"发言人 "_q + QString::number(int(data.speakers.size()))
		+ u" 人，文字记录 "_q + QString::number(int(data.texts.size()))
		+ u" 条，频道链接 "_q + QString::number(int(data.channels.size()))
		+ u" 条，高频标出 "_q + QString::number(int(data.spamHits.size()))
		+ u" 条\n"_q;
	auto current = std::int64_t(0);
	for (const auto &row : data.speakers) {
		if (row.peerId != current) {
			current = row.peerId;
			text += u"\n群："_q + QString::fromStdString(row.groupTitle) + '\n';
		}
		text += QString::number(row.userId) + ' ';
		text += row.username.empty()
			? u"无用户名"_q
			: ('@' + QString::fromStdString(row.username));
		text += ' ' + QString::fromStdString(row.displayName);
		text += u" 发言 "_q + QString::number(row.speakCount);
		text += u" 高频 "_q + QString::number(row.spamCount) + '\n';
	}
	if (!data.channels.empty()) {
		text += u"\n频道链接\n"_q;
		for (const auto &row : data.channels) {
			text += QString::fromStdString(row.date) + ' '
				+ QString::fromStdString(row.time) + ' '
				+ QString::fromStdString(row.channelTitle) + ' '
				+ QString::fromStdString(row.title) + ' '
				+ QString::fromStdString(row.link) + '\n';
		}
	}
	return text;
}

void RecountSpam(CollectedData &data, const SpamSettings &settings) {
	const auto yellow = std::max(settings.yellowThreshold, 2);
	data.spamHits.clear();
	auto resetText = [&](TextRow &row) {
		row.spam = false;
		row.repeatIndex = 1;
	};
	auto resetChannel = [&](ChannelRow &row) {
		row.spam = false;
		row.repeatIndex = 1;
	};
	if (!settings.enabled) {
		for (auto &row : data.texts) {
			resetText(row);
		}
		for (auto &row : data.channels) {
			resetChannel(row);
		}
		for (auto &row : data.speakers) {
			row.spamCount = 0;
			if (row.rawSpeakCount > 0) {
				row.speakCount = row.rawSpeakCount;
			}
		}
		return;
	}
	for (auto &row : data.texts) {
		resetText(row);
	}
	for (auto &row : data.channels) {
		resetChannel(row);
	}
	for (auto &row : data.speakers) {
		row.spamCount = 0;
		if (row.rawSpeakCount <= 0) {
			row.rawSpeakCount = row.speakCount;
		}
		row.speakCount = row.rawSpeakCount;
	}

	auto order = std::vector<int>(data.texts.size());
	for (auto i = 0; i != int(data.texts.size()); ++i) {
		order[i] = i;
	}
	std::sort(order.begin(), order.end(), [&](int a, int b) {
		return data.texts[a].timestamp < data.texts[b].timestamp;
	});
	for (const auto index : order) {
		auto &row = data.texts[index];
		auto seen = 0;
		for (const auto other : order) {
			if (other == index) {
				break;
			}
			const auto &prev = data.texts[other];
			if (prev.peerId == row.peerId
				&& prev.date == row.date
				&& HighlySimilar(
					QString::fromStdString(prev.text),
					QString::fromStdString(row.text))) {
				++seen;
			}
		}
		row.repeatIndex = seen + 1;
		if (row.repeatIndex >= yellow) {
			row.spam = true;
			data.spamHits.push_back({
				.peerId = row.peerId,
				.messageId = row.messageId,
				.date = row.date,
				.time = row.time,
				.title = row.groupTitle,
				.text = row.text,
				.repeats = row.repeatIndex,
			});
		}
	}
	auto channelOrder = std::vector<int>(data.channels.size());
	for (auto i = 0; i != int(data.channels.size()); ++i) {
		channelOrder[i] = i;
	}
	std::sort(channelOrder.begin(), channelOrder.end(), [&](int a, int b) {
		return data.channels[a].timestamp < data.channels[b].timestamp;
	});
	for (const auto index : channelOrder) {
		auto &row = data.channels[index];
		auto seen = 0;
		for (const auto other : channelOrder) {
			if (other == index) {
				break;
			}
			const auto &prev = data.channels[other];
			if (prev.peerId == row.peerId
				&& prev.date == row.date
				&& HighlySimilar(
					QString::fromStdString(prev.title),
					QString::fromStdString(row.title))) {
				++seen;
			}
		}
		row.repeatIndex = seen + 1;
		if (row.repeatIndex >= yellow) {
			row.spam = true;
			data.spamHits.push_back({
				.peerId = row.peerId,
				.messageId = row.messageId,
				.date = row.date,
				.time = row.time,
				.title = row.channelTitle,
				.text = row.title,
				.repeats = row.repeatIndex,
			});
		}
	}
	for (auto &speaker : data.speakers) {
		auto speak = 0;
		auto spam = 0;
		for (const auto &row : data.texts) {
			if (row.peerId != speaker.peerId
				|| row.userId != speaker.userId
				|| row.date != speaker.date) {
				continue;
			}
			if (row.spam) {
				++spam;
			}
			if (!settings.excludeFromCounts || !row.spam) {
				++speak;
			}
		}
		speaker.spamCount = spam;
		if (settings.excludeFromCounts && speak + spam > 0) {
			speaker.speakCount = speak;
		} else {
			speaker.speakCount = speaker.rawSpeakCount;
		}
	}
}

} // namespace Ayu::Observer
