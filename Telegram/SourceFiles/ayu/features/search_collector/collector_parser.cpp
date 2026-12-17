// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/search_collector/collector_parser.h"

#include "history/history_item.h"
#include "history/history_item_components.h"
#include "ui/text/text_entity.h"

#include <QtCore/QRegularExpression>
#include <QtCore/QUrl>
#include <QtCore/QUrlQuery>

namespace Ayu::SearchCollect {
namespace {

struct LineSpan {
	int start = 0;
	int length = 0;
	QString text;
};

[[nodiscard]] bool ContainsAny(
		const QString &text,
		const std::initializer_list<QString> &needles) {
	for (const auto &needle : needles) {
		if (text.contains(needle, Qt::CaseInsensitive)) {
			return true;
		}
	}
	return false;
}

[[nodiscard]] QString FoldButton(QString text) {
	text.replace(QChar(0xFE0F), QString());
	text.replace(QChar(0x200D), QString());
	return text.trimmed();
}

[[nodiscard]] bool IsNoiseButton(const QString &text) {
	const auto folded = FoldButton(text);
	if (folded.isEmpty()) {
		return true;
	}
	static const QRegularExpression kPage(
		uR"(^\d+\s*/\s*\d+$)"_q);
	if (kPage.match(folded).hasMatch()) {
		return true;
	}
	return ContainsAny(folded, {
		u"下一页"_q,
		u"上一页"_q,
		u"下页"_q,
		u"上页"_q,
		u"next"_q,
		u"prev"_q,
		u"最新"_q,
		u"过滤"_q,
		u"广告"_q,
	});
}

[[nodiscard]] std::optional<Category> MatchCategoryText(const QString &raw) {
	const auto text = FoldButton(raw);
	if (text.isEmpty() || IsNoiseButton(text)) {
		return std::nullopt;
	}
	if (ContainsAny(text, { u"📢"_q, u"📣"_q, u"频道"_q, u"channel"_q })
		&& !text.contains(u"群"_q)) {
		return Category::Channel;
	}
	if (ContainsAny(text, {
		u"🎬"_q,
		u"🎥"_q,
		u"视频"_q,
		u"video"_q,
	})) {
		return Category::Video;
	}
	if (ContainsAny(text, {
		u"🖼"_q,
		u"🖼️"_q,
		u"🏞"_q,
		u"📷"_q,
		u"图片"_q,
		u"图像"_q,
		u"照片"_q,
		u"image"_q,
		u"photo"_q,
	})) {
		return Category::Image;
	}
	if (ContainsAny(text, {
		u"🎧"_q,
		u"🎵"_q,
		u"🎶"_q,
		u"🎤"_q,
		u"音频"_q,
		u"音乐"_q,
		u"audio"_q,
		u"music"_q,
	})) {
		return Category::Audio;
	}
	if (ContainsAny(text, {
		u"💬"_q,
		u"📝"_q,
		u"💭"_q,
		u"文本"_q,
		u"文字"_q,
		u"聊天"_q,
		u"讨论"_q,
		u"text"_q,
	})) {
		return Category::Text;
	}
	if (ContainsAny(text, { u"🤖"_q, u"机器人"_q, u"bot"_q })
		&& !text.contains(u"广告"_q)) {
		return Category::Bot;
	}
	if (ContainsAny(text, {
		u"📄"_q,
		u"🗂"_q,
		u"🗂️"_q,
		u"📁"_q,
		u"📂"_q,
		u"📃"_q,
		u"文件"_q,
		u"file"_q,
	})) {
		return Category::File;
	}
	if (ContainsAny(text, {
		u"👥"_q,
		u"👤"_q,
		u"👫"_q,
		u"👬"_q,
		u"👭"_q,
		u"群组"_q,
		u"群聊"_q,
		u"group"_q,
		u"综合"_q,
	}) || text == u"群"_q || text == u"切换"_q) {
		return Category::Group;
	}
	return std::nullopt;
}

[[nodiscard]] bool IsNextText(const QString &raw) {
	const auto text = FoldButton(raw);
	if (text.isEmpty()) {
		return false;
	}
	if (ContainsAny(text, {
		u"上一"_q,
		u"上页"_q,
		u"prev"_q,
		u"back"_q,
	})) {
		return false;
	}
	if (ContainsAny(text, { u"下一页"_q, u"下页"_q, u"next"_q })) {
		return true;
	}
	static const auto kArrows = QString::fromUtf8(
		"➡➡️▶▷▸›»→⏩>");
	if (text.size() <= 3) {
		for (const auto ch : text) {
			if (kArrows.contains(ch)) {
				return true;
			}
		}
	}
	return false;
}

[[nodiscard]] std::vector<LineSpan> SplitLines(const QString &text) {
	auto lines = std::vector<LineSpan>();
	auto start = 0;
	for (auto i = 0; i <= text.size(); ++i) {
		if (i == text.size() || text[i] == u'\n') {
			auto slice = text.mid(start, i - start);
			if (slice.endsWith(u'\r')) {
				slice.chop(1);
			}
			lines.push_back({ start, slice.size(), slice });
			start = i + 1;
		}
	}
	return lines;
}

[[nodiscard]] const LineSpan *LineAt(
		const std::vector<LineSpan> &lines,
		int offset) {
	for (const auto &line : lines) {
		if (offset >= line.start
			&& offset <= line.start + line.length) {
			return &line;
		}
	}
	return lines.empty() ? nullptr : &lines.back();
}

[[nodiscard]] bool IsAdLine(const QString &line) {
	const auto text = line.trimmed();
	if (text.isEmpty()) {
		return false;
	}
	return ContainsAny(text, {
		u"热搜"_q,
		u"广告"_q,
		u"推广"_q,
		u"赞助"_q,
		u"sponsored"_q,
	});
}

[[nodiscard]] bool NameChar(QChar ch) {
	if (ch.isLetterOrNumber()) {
		return true;
	}
	switch (ch.unicode()) {
	case u'【':
	case u'】':
	case u'[':
	case u']':
	case u'(':
	case u')':
	case u'（':
	case u'）':
	case u'「':
	case u'」':
	case u'《':
	case u'》':
	case u'-':
	case u'_':
	case u'+':
	case u'#':
	case u'@':
	case u'·':
	case u' ':
		return true;
	default:
		return ch.unicode() >= 0x4E00;
	}
}

[[nodiscard]] QString CleanName(QString line, const QString &members) {
	line = line.trimmed();
	line.replace(QChar(0xFE0F), QString());
	if (!members.isEmpty()) {
		const auto at = line.lastIndexOf(members);
		if (at >= 0) {
			line = line.left(at);
		}
	}
	auto begin = 0;
	while (begin < line.size() && !NameChar(line[begin])) {
		++begin;
	}
	line = line.mid(begin).trimmed();
	while (line.endsWith(u'·')
		|| line.endsWith(u'|')
		|| line.endsWith(u'｜')
		|| line.endsWith(u'-')) {
		line.chop(1);
		line = line.trimmed();
	}
	return line;
}

struct MemberSplit {
	QString members;
	QString rest;
};

[[nodiscard]] MemberSplit SplitMembers(const QString &line) {
	static const QRegularExpression kWithUnit(
		uR"((?:^|[\s·•|｜])(\d+(?:\.\d+)?)\s*([kKmMwW万])\s*$)"_q);
	static const QRegularExpression kBare(
		uR"([·•|｜]\s*(\d{2,})\s*$)"_q);
	auto match = kWithUnit.match(line);
	if (!match.hasMatch()) {
		match = kBare.match(line);
	}
	if (!match.hasMatch()) {
		return {};
	}
	auto result = MemberSplit();
	result.members = line.mid(match.capturedStart(1), line.size() - match.capturedStart(1)).trimmed();
	result.rest = line.left(match.capturedStart()).trimmed();
	return result;
}

[[nodiscard]] QString EntityLink(
		const TextWithEntities &text,
		const EntityInText &entity) {
	if (entity.type() == EntityType::CustomUrl) {
		return entity.data();
	}
	if (entity.type() == EntityType::Url) {
		return text.text.mid(entity.offset(), entity.length());
	}
	return QString();
}

[[nodiscard]] bool SkipTelegramPath(const QString &link) {
	const auto lower = NormalizeLink(link);
	return lower.contains(u"/share"_q)
		|| lower.contains(u"/addstickers"_q)
		|| lower.contains(u"/iv?"_q)
		|| lower.contains(u"/proxy"_q)
		|| lower.endsWith(u"/boost"_q);
}

void AddRow(
		std::vector<ParsedRow> &rows,
		QString name,
		const QString &link,
		const QString &members,
		const QString &botUsername) {
	const auto normalized = NormalizeLink(link);
	if (!IsTelegramLink(normalized) || SkipTelegramPath(normalized)) {
		return;
	}
	if (!botUsername.isEmpty()) {
		const auto self = u"https://t.me/"_q + botUsername.toLower();
		if (normalized == self || normalized.startsWith(self + u"/"_q)) {
			return;
		}
	}
	for (const auto &row : rows) {
		if (NormalizeLink(row.link) == normalized) {
			return;
		}
	}
	if (name.isEmpty()) {
		name = normalized;
	}
	rows.push_back({ name, normalized, members });
}

} // namespace

QString NormalizeLink(const QString &link) {
	auto text = link.trimmed();
	if (text.startsWith(u"tg://resolve"_q, Qt::CaseInsensitive)) {
		const auto domain = QUrlQuery(QUrl(text).query()).queryItemValue(
			u"domain"_q);
		if (!domain.isEmpty()) {
			text = u"https://t.me/"_q + domain;
		}
	}
	auto lower = text.toLower();
	if (lower.startsWith(u"http://"_q)) {
		lower = lower.mid(7);
	} else if (lower.startsWith(u"https://"_q)) {
		lower = lower.mid(8);
	}
	if (lower.startsWith(u"www."_q)) {
		lower = lower.mid(4);
	}
	const auto hash = lower.indexOf(u'#');
	if (hash >= 0) {
		lower = lower.left(hash);
	}
	const auto query = lower.indexOf(u'?');
	if (query >= 0) {
		lower = lower.left(query);
	}
	while (lower.endsWith(u'/')) {
		lower.chop(1);
	}
	if (lower.startsWith(u"telegram.me/"_q)) {
		lower = u"t.me/"_q + lower.mid(12);
	}
	if (lower.startsWith(u"t.me/"_q)) {
		return u"https://"_q + lower;
	}
	return lower.contains(u"://"_q) ? text.trimmed() : lower;
}

bool IsTelegramLink(const QString &link) {
	const auto normalized = NormalizeLink(link);
	return normalized.startsWith(u"https://t.me/"_q)
		&& normalized.size() > 13;
}

QString MessageFingerprint(not_null<HistoryItem*> item) {
	const auto &text = item->originalText();
	auto fingerprint = text.text;
	if (const auto markup = item->inlineReplyMarkup()) {
		for (const auto &row : markup->data.rows) {
			for (const auto &button : row) {
				fingerprint += u'\n';
				fingerprint += button.text;
			}
		}
	}
	return fingerprint;
}

std::vector<MarkupButton> ReadButtons(not_null<HistoryItem*> item) {
	auto result = std::vector<MarkupButton>();
	const auto markup = item->inlineReplyMarkup();
	if (!markup) {
		return result;
	}
	using Type = HistoryMessageMarkupButton::Type;
	for (auto row = 0; row < int(markup->data.rows.size()); ++row) {
		const auto &buttons = markup->data.rows[row];
		for (auto column = 0; column < int(buttons.size()); ++column) {
			const auto &button = buttons[column];
			auto entry = MarkupButton();
			entry.row = row;
			entry.column = column;
			entry.text = button.text;
			entry.data = button.data;
			entry.callback = (button.type == Type::Callback);
			entry.url = (button.type == Type::Url);
			result.push_back(std::move(entry));
		}
	}
	return result;
}

std::vector<CategoryHit> FindCategoryButtons(
		const std::vector<MarkupButton> &buttons) {
	struct Row {
		int index = 0;
		std::vector<MarkupButton> buttons;
	};
	auto rows = std::vector<Row>();
	for (const auto &button : buttons) {
		if (rows.empty() || rows.back().index != button.row) {
			rows.push_back({ button.row, {} });
		}
		rows.back().buttons.push_back(button);
	}
	const Row *best = nullptr;
	auto bestScore = -1;
	for (const auto &row : rows) {
		if (row.buttons.size() < 6) {
			continue;
		}
		auto noise = false;
		auto score = 0;
		for (const auto &button : row.buttons) {
			if (IsNoiseButton(button.text)
				&& MatchCategoryText(button.text) == std::nullopt) {
				if (IsNextText(button.text)
					|| button.text.contains(u"最新"_q)
					|| button.text.contains(u"过滤"_q)) {
					noise = true;
				}
			}
			if (MatchCategoryText(button.text)) {
				++score;
			}
		}
		if (noise) {
			continue;
		}
		if (score > bestScore
			|| (score == bestScore
				&& best
				&& row.buttons.size() > best->buttons.size())) {
			best = &row;
			bestScore = score;
		}
	}
	auto result = std::vector<CategoryHit>();
	if (!best) {
		return result;
	}
	auto used = std::array<bool, kCategoryCount>{};
	for (const auto &button : best->buttons) {
		if (!button.callback || button.data.isEmpty()) {
			continue;
		}
		const auto matched = MatchCategoryText(button.text);
		if (!matched || used[int(*matched)]) {
			continue;
		}
		used[int(*matched)] = true;
		result.push_back({
			*matched,
			button.row,
			button.column,
			button.data,
			button.text,
		});
	}
	if (best->buttons.size() == kCategoryCount) {
		auto index = 0;
		for (const auto &button : best->buttons) {
			const auto category = AllCategories()[index];
			++index;
			if (!button.callback
				|| button.data.isEmpty()
				|| used[int(category)]) {
				continue;
			}
			if (MatchCategoryText(button.text)) {
				continue;
			}
			used[int(category)] = true;
			result.push_back({
				category,
				button.row,
				button.column,
				button.data,
				button.text,
			});
		}
	}
	return result;
}

std::optional<MarkupButton> FindNextButton(
		const std::vector<MarkupButton> &buttons) {
	const MarkupButton *found = nullptr;
	for (const auto &button : buttons) {
		if (!button.callback || button.data.isEmpty()) {
			continue;
		}
		if (!IsNextText(button.text)) {
			continue;
		}
		if (!found
			|| button.row > found->row
			|| (button.row == found->row && button.column > found->column)) {
			found = &button;
		}
	}
	if (!found) {
		return std::nullopt;
	}
	return *found;
}

std::vector<ParsedRow> ParseResultMessage(
		not_null<HistoryItem*> item,
		const QString &botUsername,
		bool filterAds) {
	const auto &text = item->originalText();
	const auto lines = SplitLines(text.text);
	auto dropped = std::vector<bool>(lines.size(), false);
	if (filterAds) {
		for (auto i = 0; i < int(lines.size()); ++i) {
			const auto trimmed = lines[i].text.trimmed();
			if (trimmed.startsWith(u"热搜"_q)
				|| trimmed.startsWith(u"广告"_q)) {
				for (auto j = i; j < int(lines.size()); ++j) {
					dropped[j] = true;
				}
				break;
			}
			if (IsAdLine(trimmed)) {
				dropped[i] = true;
			}
		}
	}
	auto rows = std::vector<ParsedRow>();
	for (const auto &entity : text.entities) {
		const auto link = EntityLink(text, entity);
		if (link.isEmpty()) {
			continue;
		}
		const auto line = LineAt(lines, entity.offset());
		if (!line) {
			continue;
		}
		const auto index = int(line - lines.data());
		if (index >= 0
			&& index < int(dropped.size())
			&& dropped[index]) {
			continue;
		}
		const auto members = SplitMembers(line->text);
		auto name = CleanName(
			members.rest.isEmpty() ? line->text : members.rest,
			members.members);
		if (name.isEmpty()) {
			name = text.text.mid(entity.offset(), entity.length()).trimmed();
		}
		AddRow(rows, name, link, members.members, botUsername);
	}
	static const QRegularExpression kRawLink(
		uR"((?:https?://)?(?:t\.me|telegram\.me)/[A-Za-z0-9_+/=-]{3,})"_q);
	for (auto i = 0; i < int(lines.size()); ++i) {
		if (dropped[i]) {
			continue;
		}
		auto cursor = kRawLink.globalMatch(lines[i].text);
		while (cursor.hasNext()) {
			const auto match = cursor.next();
			const auto members = SplitMembers(lines[i].text);
			auto name = CleanName(
				members.rest.isEmpty() ? lines[i].text : members.rest,
				members.members);
			name.replace(match.captured(), QString());
			name = CleanName(name, QString());
			AddRow(
				rows,
				name,
				match.captured(),
				members.members,
				botUsername);
		}
	}
	for (const auto &button : ReadButtons(item)) {
		if (!button.url || button.data.isEmpty()) {
			continue;
		}
		if (MatchCategoryText(button.text) || IsNoiseButton(button.text)) {
			continue;
		}
		const auto link = QString::fromUtf8(button.data);
		const auto members = SplitMembers(button.text);
		AddRow(
			rows,
			CleanName(button.text, members.members),
			link,
			members.members,
			botUsername);
	}
	return rows;
}

} // namespace Ayu::SearchCollect
