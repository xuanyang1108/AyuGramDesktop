// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/search_collector/collector_types.h"

namespace Ayu::SearchCollect {
namespace {

struct Meta {
	Category category;
	QString key;
	QString label;
};

const std::array<Meta, kCategoryCount> &MetaTable() {
	static const auto table = std::array<Meta, kCategoryCount>{{
		{ Category::Channel, u"channel"_q, u"频道"_q },
		{ Category::Group, u"group"_q, u"群组"_q },
		{ Category::Video, u"video"_q, u"视频"_q },
		{ Category::Image, u"image"_q, u"图片"_q },
		{ Category::Audio, u"audio"_q, u"音频"_q },
		{ Category::Text, u"text"_q, u"文本"_q },
		{ Category::Bot, u"bot"_q, u"机器人"_q },
		{ Category::File, u"file"_q, u"文件"_q },
	}};
	return table;
}

} // namespace

QString CategoryKey(Category category) {
	const auto index = int(category);
	if (index < 0 || index >= kCategoryCount) {
		return QString();
	}
	return MetaTable()[index].key;
}

QString CategoryLabel(Category category) {
	const auto index = int(category);
	if (index < 0 || index >= kCategoryCount) {
		return QString();
	}
	return MetaTable()[index].label;
}

std::optional<Category> CategoryFromKey(const QString &key) {
	for (const auto &meta : MetaTable()) {
		if (key == meta.key) {
			return meta.category;
		}
	}
	return std::nullopt;
}

std::array<Category, kCategoryCount> AllCategories() {
	return {
		Category::Channel,
		Category::Group,
		Category::Video,
		Category::Image,
		Category::Audio,
		Category::Text,
		Category::Bot,
		Category::File,
	};
}

Settings DefaultSettings() {
	auto result = Settings();
	result.categories.fill(true);
	result.bots = {
		{ u"kuai"_q, u"快搜"_q, QString(), true },
		{ u"haisou"_q, u"海搜"_q, QString(), false },
		{ QString(), u"SOSO搜搜"_q, QString(), false },
		{ QString(), u"超级索引"_q, QString(), false },
		{ QString(), u"神马搜索"_q, QString(), false },
		{ QString(), u"极搜"_q, QString(), false },
	};
	return result;
}

QString BadgeLabel(AccountBadge badge) {
	switch (badge) {
	case AccountBadge::Working:
		return u"工作中"_q;
	case AccountBadge::Standby:
		return u"备用待命"_q;
	case AccountBadge::Failed:
		return u"已冻结/异常"_q;
	case AccountBadge::Disabled:
		return u"未启用"_q;
	case AccountBadge::Offline:
		return u"未登录"_q;
	}
	return QString();
}

} // namespace Ayu::SearchCollect
