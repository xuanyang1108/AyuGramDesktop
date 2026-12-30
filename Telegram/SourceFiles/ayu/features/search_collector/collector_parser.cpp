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

#include <algorithm>
#include <optional>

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

[[nodiscard]] QString StripActiveMark(QString text) {
	text.replace(u"✅"_q, QString());
	text.replace(u"☑"_q, QString());
	text.replace(u"✔"_q, QString());
	return text.trimmed();
}

[[nodiscard]] bool HasCheckMark(const QString &text) {
	return text.contains(u"✅"_q)
		|| text.contains(u"☑"_q)
		|| text.contains(u"✔"_q);
}

[[nodiscard]] bool IsNoiseButton(const QString &text) {
	const auto folded = FoldButton(StripActiveMark(text));
	if (folded.isEmpty()) {
		return true;
	}
	static const QRegularExpression kPage(
		uR"(^\d+\s*/\s*\d+$)"_q);
	static const QRegularExpression kIndex(
		uR"(^\d{1,2}$)"_q);
	if (kPage.match(folded).hasMatch()
		|| kIndex.match(folded).hasMatch()) {
		return true;
	}
	return ContainsAny(folded, {
		u"下一页"_q,
		u"下一頁"_q,
		u"上一页"_q,
		u"上一頁"_q,
		u"下页"_q,
		u"下頁"_q,
		u"上页"_q,
		u"上頁"_q,
		u"next"_q,
		u"prev"_q,
		u"previous"_q,
		u"最新"_q,
		u"过滤"_q,
		u"广告"_q,
		u"购买广告"_q,
		u"更多筛选"_q,
		u"翻页"_q,
		u"加载更多"_q,
		u"关闭"_q,
		u"收录"_q,
		u"刷新"_q,
		u"🔚"_q,
		u"🚦"_q,
	});
}

[[nodiscard]] std::optional<Category> MatchCategoryText(const QString &raw) {
	const auto text = FoldButton(StripActiveMark(raw));
	if (text.isEmpty() || IsNoiseButton(text)) {
		return std::nullopt;
	}
	if (ContainsAny(text, {
		u"📢"_q,
		u"📣"_q,
		u"📡"_q,
		u"📻"_q,
		u"频道"_q,
		u"頻道"_q,
		u"channel"_q,
		u"channels"_q,
	}) && !text.contains(u"群"_q)) {
		return Category::Channel;
	}
	if (ContainsAny(text, {
		u"🎬"_q,
		u"🎥"_q,
		u"📹"_q,
		u"🎞"_q,
		u"📺"_q,
		u"视频"_q,
		u"視頻"_q,
		u"影片"_q,
		u"video"_q,
		u"videos"_q,
	})) {
		return Category::Video;
	}
	if (ContainsAny(text, {
		u"🖼"_q,
		u"🖼️"_q,
		u"🏞"_q,
		u"📷"_q,
		u"📸"_q,
		u"🎨"_q,
		u"图片"_q,
		u"圖片"_q,
		u"图像"_q,
		u"圖像"_q,
		u"照片"_q,
		u"相册"_q,
		u"image"_q,
		u"photo"_q,
		u"pic"_q,
	})) {
		return Category::Image;
	}
	if (ContainsAny(text, {
		u"🎧"_q,
		u"🎵"_q,
		u"🎶"_q,
		u"🎤"_q,
		u"🎼"_q,
		u"🔊"_q,
		u"音频"_q,
		u"音頻"_q,
		u"音乐"_q,
		u"音樂"_q,
		u"语音"_q,
		u"audio"_q,
		u"music"_q,
		u"voice"_q,
	})) {
		return Category::Audio;
	}
	if ((ContainsAny(text, {
		u"👥"_q,
		u"👤"_q,
		u"👪"_q,
		u"👨‍👩‍👧‍👦"_q,
		u"👫"_q,
		u"👬"_q,
		u"👭"_q,
		u"群组"_q,
		u"群組"_q,
		u"群聊"_q,
		u"讨论群"_q,
		u"超级群"_q,
		u"group"_q,
		u"groups"_q,
		u"综合"_q,
	}) || text.contains(u"群"_q) || text == u"切换"_q)
		&& !text.contains(u"频道"_q)
		&& !text.contains(u"頻道"_q)) {
		return Category::Group;
	}
	if (ContainsAny(text, {
		u"💬"_q,
		u"📝"_q,
		u"💭"_q,
		u"📰"_q,
		u"文本"_q,
		u"文字"_q,
		u"文章"_q,
		u"帖子"_q,
		u"聊天"_q,
		u"讨论"_q,
		u"text"_q,
		u"post"_q,
		u"msg"_q,
		u"ℹ"_q,
	})) {
		return Category::Text;
	}
	if (ContainsAny(text, {
		u"🤖"_q,
		u"🕹"_q,
		u"机器人"_q,
		u"機器人"_q,
		u"bot"_q,
		u"bots"_q,
	}) && !text.contains(u"广告"_q)) {
		return Category::Bot;
	}
	if (ContainsAny(text, {
		u"📁"_q,
		u"📂"_q,
		u"🗂"_q,
		u"🗂️"_q,
		u"📄"_q,
		u"📃"_q,
		u"📎"_q,
		u"📦"_q,
		u"💾"_q,
		u"文件"_q,
		u"文档"_q,
		u"文檔"_q,
		u"压缩包"_q,
		u"file"_q,
		u"doc"_q,
		u"document"_q,
	})) {
		return Category::File;
	}
	return std::nullopt;
}

[[nodiscard]] bool CallbackLooksPaged(const QString &data) {
	return ContainsAny(data, {
		u"next"_q,
		u"prev"_q,
		u"previous"_q,
		u"back"_q,
		u"page="_q,
		u"p="_q,
	});
}

[[nodiscard]] std::optional<Category> MatchCategoryData(const QByteArray &raw) {
	const auto data = QString::fromUtf8(raw).toLower();
	if (data.isEmpty()
		|| CallbackLooksPaged(data)
		|| data.contains(u"ad"_q)
		|| data.contains(u"buy"_q)) {
		return std::nullopt;
	}
	if (ContainsAny(data, { u"channel"_q, u"pindao"_q })
		&& !data.contains(u"group"_q)) {
		return Category::Channel;
	}
	if (ContainsAny(data, { u"video"_q })) {
		return Category::Video;
	}
	if (ContainsAny(data, { u"photo"_q, u"image"_q, u"pic"_q })) {
		return Category::Image;
	}
	if (ContainsAny(data, { u"audio"_q, u"music"_q, u"voice"_q })) {
		return Category::Audio;
	}
	if (ContainsAny(data, { u"text"_q, u"post"_q, u"msg"_q })) {
		return Category::Text;
	}
	if (ContainsAny(data, { u"bot"_q }) && !data.contains(u"ad"_q)) {
		return Category::Bot;
	}
	if (ContainsAny(data, { u"file"_q, u"doc"_q, u"document"_q })) {
		return Category::File;
	}
	if (ContainsAny(data, { u"group"_q, u"supergroup"_q, u"qun"_q })
		&& !data.contains(u"channel"_q)) {
		return Category::Group;
	}
	return std::nullopt;
}

[[nodiscard]] bool IsPrevText(const QString &raw) {
	const auto text = FoldButton(raw);
	if (text.isEmpty()) {
		return false;
	}
	if (ContainsAny(text, {
		u"上一页"_q,
		u"上一頁"_q,
		u"上页"_q,
		u"上頁"_q,
		u"prev"_q,
		u"previous"_q,
		u"back"_q,
		u"首页"_q,
		u"首頁"_q,
		u"末页"_q,
		u"广告"_q,
		u"购买广告"_q,
		u"更多筛选"_q,
		u"返回"_q,
	})) {
		return true;
	}
	return ContainsAny(text, {
		u"⬅"_q,
		u"◀"_q,
		u"‹"_q,
		u"«"_q,
		u"←"_q,
	}) || text.contains(u"👈"_q);
}

[[nodiscard]] bool IsNextText(const QString &raw) {
	const auto text = FoldButton(raw);
	if (text.isEmpty() || IsPrevText(text)) {
		return false;
	}
	if (ContainsAny(text, {
		u"下一页"_q,
		u"下一頁"_q,
		u"下页"_q,
		u"下頁"_q,
		u"下1页"_q,
		u"next"_q,
		u"翻页"_q,
		u"下一批"_q,
		u"加载更多"_q,
		u"更多结果"_q,
	})) {
		return true;
	}
	return ContainsAny(text, {
		u"➡"_q,
		u"▶"_q,
		u"▷"_q,
		u"▸"_q,
		u"›"_q,
		u"»"_q,
		u"→"_q,
		u"⏩"_q,
		u"⏭"_q,
		u">"_q,
		u"👉"_q,
	});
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

[[nodiscard]] QString LeadingMark(const QString &line) {
	auto text = line.trimmed();
	text.replace(QChar(0xFE0F), QString());
	if (text.isEmpty()) {
		return QString();
	}
	auto size = 1;
	if (text.at(0).isHighSurrogate() && text.size() > 1) {
		size = 2;
	}
	return text.left(size);
}

[[nodiscard]] std::optional<Category> CategoryFromMark(const QString &mark) {
	return MatchCategoryText(mark);
}

[[nodiscard]] QString StripListPrefix(QString text) {
	static const QRegularExpression kIndex(
		uR"(^\d{1,3}[\.\)、]\s*)"_q);
	text.remove(kIndex);
	return text.trimmed();
}

[[nodiscard]] std::optional<Category> CategoryFromLine(const QString &line) {
	auto text = StripListPrefix(FoldButton(line));
	if (text.isEmpty()) {
		return std::nullopt;
	}
	if (const auto marked = MatchCategoryText(LeadingMark(text))) {
		return marked;
	}
	static const QRegularExpression kTag(
		uR"(^[\[【]\s*([^\]】]{1,12})\s*[\]】])"_q);
	const auto match = kTag.match(text);
	if (match.hasMatch()) {
		return MatchCategoryText(match.captured(1));
	}
	return MatchCategoryText(text.left(qMin(8, text.size())));
}

[[nodiscard]] bool IsHotLine(const QString &line) {
	const auto text = line.trimmed();
	return text.startsWith(u"热搜"_q)
		|| text.startsWith(u"🔥"_q)
		|| text.contains(u"相似内容"_q);
}

[[nodiscard]] bool IsAdMark(const QString &mark) {
	return mark == u"🥇"_q
		|| mark == u"🥈"_q
		|| mark == u"🥉"_q
		|| mark == u"🥕"_q;
}

[[nodiscard]] bool IsAdLine(const QString &line) {
	const auto text = line.trimmed();
	if (text.isEmpty() || IsHotLine(text)) {
		return false;
	}
	if (text.startsWith(u"广告"_q)
		|| text.startsWith(u"推广"_q)
		|| text.startsWith(u"赞助"_q)
		|| text.startsWith(u"sponsored"_q, Qt::CaseInsensitive)
		|| text.startsWith(u"[AD]"_q, Qt::CaseInsensitive)
		|| text.startsWith(u"【AD】"_q, Qt::CaseInsensitive)
		|| text.startsWith(u"[广告]"_q)
		|| text.startsWith(u"【广告】"_q)) {
		return true;
	}
	return IsAdMark(LeadingMark(text));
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
	line = StripListPrefix(line.trimmed());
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
	static const QRegularExpression kBareSpace(
		uR"((?:\s|[·•|｜])(\d{2,6})\s*$)"_q);
	auto match = kWithUnit.match(line);
	if (!match.hasMatch()) {
		match = kBare.match(line);
	}
	if (!match.hasMatch()) {
		match = kBareSpace.match(line);
		if (match.hasMatch()) {
			const auto number = match.captured(1).toInt();
			const auto rest = line.left(match.capturedStart()).trimmed();
			if ((match.captured(1).size() == 4
					&& number >= 2020
					&& number <= 2030)
				|| rest.endsWith(u"第"_q)
				|| rest.endsWith(u"年"_q)) {
				return {};
			}
		}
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
		const QString &botUsername,
		const QString &remark,
		std::optional<Category> category) {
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
	for (auto &row : rows) {
		if (NormalizeLink(row.link) == normalized) {
			if (!remark.isEmpty()) {
				row.remark = remark;
			}
			return;
		}
	}
	if (name.isEmpty()) {
		name = normalized;
	}
	rows.push_back({ name, normalized, members, remark, category });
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
			entry.iconId = button.visual.iconId;
			entry.callback = (button.type == Type::Callback);
			entry.urlButton = (button.type == Type::Url);
			if (entry.urlButton) {
				entry.url = QString::fromUtf8(button.data);
			}
			result.push_back(std::move(entry));
		}
	}
	return result;
}

std::vector<CategoryHit> FindCategoryButtons(
		const std::vector<MarkupButton> &buttons) {
	auto result = std::vector<CategoryHit>();
	auto used = std::array<bool, kCategoryCount>{};
	for (const auto &button : buttons) {
		if (!button.callback || button.data.isEmpty()) {
			continue;
		}
		if (IsNextText(button.text) || IsPrevText(button.text)) {
			continue;
		}
		auto matched = MatchCategoryText(button.text);
		if (!matched) {
			if (IsNoiseButton(button.text)) {
				continue;
			}
			matched = MatchCategoryData(button.data);
		}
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
	if (!result.empty()) {
		return result;
	}
	auto firstRow = std::vector<MarkupButton>();
	for (const auto &button : buttons) {
		if (button.row == 0 && button.callback && !button.data.isEmpty()) {
			firstRow.push_back(button);
		}
	}
	if (firstRow.size() < 3) {
		return result;
	}
	for (const auto &button : firstRow) {
		const auto folded = FoldButton(button.text);
		if (!folded.isEmpty() && folded.size() > 2) {
			return result;
		}
	}
	const Category order[] = {
		Category::Group,
		Category::Channel,
		Category::Video,
		Category::File,
		Category::Image,
		Category::Audio,
		Category::Text,
		Category::Bot,
	};
	for (auto i = 0; i < int(firstRow.size()) && i < 8; ++i) {
		result.push_back({
			order[i],
			firstRow[i].row,
			firstRow[i].column,
			firstRow[i].data,
			firstRow[i].text,
		});
	}
	return result;
}

[[nodiscard]] bool NumberedVoteButtons(
		const std::vector<MarkupButton> &buttons,
		const QString &messageText) {
	if (!messageText.contains(u"点赞"_q)
		&& !messageText.contains(u"举报"_q)) {
		return false;
	}
	for (const auto &button : buttons) {
		const auto text = FoldButton(button.text);
		if (text.size() == 1 && text.at(0).isDigit()) {
			return true;
		}
	}
	return false;
}

[[nodiscard]] bool CallbackIsNext(const QByteArray &raw, int currentPage) {
	const auto data = QString::fromUtf8(raw).toLower();
	if (data.isEmpty()
		|| data.contains(u"prev"_q)
		|| data.contains(u"back"_q)) {
		return false;
	}
	if (data.contains(u"next"_q)) {
		return true;
	}
	const auto want = std::max(1, currentPage + 1);
	static const QRegularExpression kPage(
		uR"((?:^|[^\w])(?:page|p)\s*=\s*(\d+))"_q);
	const auto match = kPage.match(data);
	return match.hasMatch() && match.captured(1).toInt() == want;
}

std::optional<MarkupButton> FindHomeButton(
	const std::vector<MarkupButton> &buttons);

std::optional<MarkupButton> FindNextButton(
		const std::vector<MarkupButton> &buttons,
		int currentPage,
		const QString &messageText) {
	const MarkupButton *found = nullptr;
	for (const auto &button : buttons) {
		if (!button.callback || button.data.isEmpty()) {
			continue;
		}
		if (FindHomeButton({ button }) || !IsNextText(button.text)) {
			continue;
		}
		if (!found
			|| button.row > found->row
			|| (button.row == found->row && button.column > found->column)) {
			found = &button;
		}
	}
	if (found) {
		return *found;
	}
	const auto skipVotes = NumberedVoteButtons(buttons, messageText);
	for (const auto &button : buttons) {
		if (!button.callback || button.data.isEmpty()) {
			continue;
		}
		if (IsPrevText(button.text)
			|| FindHomeButton({ button })
			|| MatchCategoryText(button.text)
			|| MatchCategoryData(button.data)
			|| button.text.contains(u"广告"_q)) {
			continue;
		}
		const auto folded = FoldButton(button.text);
		if (skipVotes && folded.size() == 1 && folded.at(0).isDigit()) {
			continue;
		}
		if (!CallbackIsNext(button.data, currentPage)) {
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

std::optional<MarkupButton> FindHomeButton(
		const std::vector<MarkupButton> &buttons) {
	for (const auto &button : buttons) {
		if (!button.callback || button.data.isEmpty()) {
			continue;
		}
		const auto folded = FoldButton(button.text);
		if (folded.isEmpty()
			|| ContainsAny(folded, {
				u"下一页"_q,
				u"下一頁"_q,
				u"上一页"_q,
				u"上一頁"_q,
				u"广告"_q,
				u"关闭"_q,
			})) {
			continue;
		}
		if (ContainsAny(folded, {
			u"首页"_q,
			u"首頁"_q,
			u"返回首页"_q,
			u"返回分类"_q,
			u"返回"_q,
			u"↩"_q,
			u"🔙"_q,
			u"🏠"_q,
		})) {
			return button;
		}
	}
	return std::nullopt;
}

bool HasActiveCategoryMark(const std::vector<MarkupButton> &buttons) {
	for (const auto &button : buttons) {
		if (HasCheckMark(button.text) && MatchCategoryText(button.text)) {
			return true;
		}
	}
	return false;
}

std::vector<ParsedRow> ParseResultMessage(
		not_null<HistoryItem*> item,
		const QString &botUsername,
		bool,
		std::optional<Category> activeCategory) {
	const auto &text = item->originalText();
	const auto lines = SplitLines(text.text);
	auto rows = std::vector<ParsedRow>();
	const auto takeLine = [&](const LineSpan &line, const QString &link) {
		const auto trimmed = line.text.trimmed();
		if (trimmed.isEmpty() || IsHotLine(trimmed)) {
			return;
		}
		auto category = CategoryFromLine(trimmed);
		const auto ad = IsAdLine(trimmed);
		const auto membersHint = SplitMembers(trimmed);
		if (!category && !ad && activeCategory && !link.isEmpty()
			&& (!membersHint.members.isEmpty()
				|| trimmed.contains(u"t.me/"_q, Qt::CaseInsensitive))) {
			category = activeCategory;
		}
		if (!category && !ad) {
			return;
		}
		const auto members = SplitMembers(trimmed);
		auto name = CleanName(
			members.rest.isEmpty() ? trimmed : members.rest,
			members.members);
		if (name.isEmpty()) {
			name = link;
		}
		AddRow(
			rows,
			name,
			link,
			members.members,
			botUsername,
			ad ? u"广告"_q : QString(),
			category);
	};
	for (const auto &entity : text.entities) {
		const auto link = EntityLink(text, entity);
		if (link.isEmpty()) {
			continue;
		}
		if (const auto line = LineAt(lines, entity.offset())) {
			takeLine(*line, link);
		}
	}
	static const QRegularExpression kRawLink(
		uR"((?:https?://)?(?:t\.me|telegram\.me)/[A-Za-z0-9_+/=-]{3,})"_q);
	for (const auto &line : lines) {
		auto cursor = kRawLink.globalMatch(line.text);
		while (cursor.hasNext()) {
			takeLine(line, cursor.next().captured());
		}
	}
	for (const auto &button : ReadButtons(item)) {
		if (!button.urlButton || button.data.isEmpty()) {
			continue;
		}
		if (MatchCategoryText(button.text)
			|| IsNoiseButton(button.text)
			|| IsNextText(button.text)) {
			continue;
		}
		const auto link = QString::fromUtf8(button.data);
		if (!IsTelegramLink(link)) {
			continue;
		}
		const auto members = SplitMembers(button.text);
		AddRow(
			rows,
			CleanName(button.text, members.members),
			link,
			members.members,
			botUsername,
			u"广告"_q,
			std::nullopt);
	}
	return rows;
}

bool MessageHasResultLinks(not_null<HistoryItem*> item) {
	const auto &text = item->originalText();
	if (text.text.contains(u"t.me/"_q, Qt::CaseInsensitive)
		|| text.text.contains(u"telegram.me/"_q, Qt::CaseInsensitive)) {
		return true;
	}
	for (const auto &entity : text.entities) {
		const auto link = EntityLink(text, entity);
		if (!link.isEmpty()
			&& IsTelegramLink(link)
			&& !SkipTelegramPath(link)) {
			return true;
		}
	}
	return false;
}

namespace {

[[nodiscard]] QString NormalizeCaptchaText(const QString &text) {
	auto result = QString();
	result.reserve(text.size());
	for (auto i = 0; i < text.size(); ++i) {
		const auto ch = text.at(i);
		if (ch >= u'0' && ch <= u'9') {
			auto next = i + 1;
			if (next < text.size() && text.at(next) == QChar(0xFE0F)) {
				++next;
			}
			if (next < text.size() && text.at(next) == QChar(0x20E3)) {
				result += ch;
				i = next;
				continue;
			}
		}
		if (ch == QChar(0x2212)) {
			result += u'-';
		} else {
			result += ch;
		}
	}
	return result;
}

[[nodiscard]] std::optional<int> ButtonNumber(const QString &text) {
	const auto normalized = NormalizeCaptchaText(text);
	static const auto kNumber = QRegularExpression(u"-?\\d+"_q);
	const auto match = kNumber.match(normalized);
	if (!match.hasMatch()) {
		return std::nullopt;
	}
	return match.captured().toInt();
}

} // namespace

CaptchaSolve SolveCaptcha(not_null<HistoryItem*> item) {
	auto result = CaptchaSolve();
	const auto raw = item->originalText().text;
	const auto text = NormalizeCaptchaText(raw);
	const auto buttons = ReadButtons(item);
	static const auto kExpr = QRegularExpression(
		u"(-?\\d+)\\s*([+\\-×xX*÷/])\\s*(-?\\d+)"_q);
	const auto match = kExpr.match(text);
	const auto phrased = text.contains(u"请点击下面答案的正确按钮进行身份验证"_q)
		|| text.contains(u"身份验证"_q)
		|| text.contains(u"人机验证"_q)
		|| text.contains(u"请点击下方按钮"_q)
		|| (text.contains(u"验证"_q) && match.hasMatch());
	auto numericButtons = 0;
	for (const auto &button : buttons) {
		if (button.callback && ButtonNumber(button.text)) {
			++numericButtons;
		}
	}
	if (!phrased && !(match.hasMatch() && numericButtons >= 2)) {
		return result;
	}
	result.captcha = true;
	if (!match.hasMatch()) {
		return result;
	}
	result.left = match.captured(1).toInt();
	result.right = match.captured(3).toInt();
	result.op = match.captured(2);
	const auto op = result.op;
	if (op == u"+"_q) {
		result.answer = result.left + result.right;
	} else if (op == u"-"_q) {
		result.answer = result.left - result.right;
	} else if (op == u"×"_q || op == u"x"_q || op == u"X"_q || op == u"*"_q) {
		result.answer = result.left * result.right;
	} else if ((op == u"÷"_q || op == u"/"_q) && result.right != 0
		&& (result.left % result.right) == 0) {
		result.answer = result.left / result.right;
	} else {
		return result;
	}
	for (const auto &button : buttons) {
		if (!button.callback || button.data.isEmpty()) {
			continue;
		}
		const auto value = ButtonNumber(button.text);
		if (value && *value == result.answer) {
			result.button = button;
			result.solved = true;
			break;
		}
	}
	return result;
}

UrlVerify FindUrlVerify(not_null<HistoryItem*> item) {
	auto result = UrlVerify();
	const auto text = item->originalText().text;
	const auto buttons = ReadButtons(item);
	static const auto kLink = QRegularExpression(
		uR"((?:https?://)?t\.me/([A-Za-z0-9_]{4,})\?start=([A-Za-z0-9_\-]+))"_q,
		QRegularExpression::CaseInsensitiveOption);
	const auto consider = [&](const QString &url) {
		const auto match = kLink.match(url);
		if (!match.hasMatch()) {
			return false;
		}
		result.found = true;
		result.bot = match.captured(1);
		result.param = match.captured(2);
		return true;
	};
	for (const auto &button : buttons) {
		if (button.urlButton && consider(button.url)) {
			return result;
		}
	}
	const auto prompt = text.contains(u"验证"_q)
		|| text.contains(u"点我启动"_q)
		|| text.contains(u"完成验证"_q);
	if (prompt) {
		consider(text);
	}
	return result;
}

std::optional<MarkupButton> FindConfirmButton(
		const std::vector<MarkupButton> &buttons) {
	for (const auto &button : buttons) {
		if (!button.callback || button.data.isEmpty()) {
			continue;
		}
		const auto folded = button.text.trimmed().toLower();
		if (folded.contains(u"验证"_q)
			|| folded.contains(u"确认"_q)
			|| folded.contains(u"开始验证"_q)
			|| folded.contains(u"我不是机器人"_q)
			|| folded.contains(u"通过"_q)) {
			return button;
		}
	}
	return std::nullopt;
}

} // namespace Ayu::SearchCollect
