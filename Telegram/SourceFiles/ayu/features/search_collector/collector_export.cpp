// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/search_collector/collector_export.h"

#include <QtCore/QDateTime>
#include <QtCore/QFile>
#include <QtCore/QHash>
#include <QtCore/QRegularExpression>
#include <QtCore/QStringList>

#include <zlib.h>

#include <algorithm>

namespace Ayu::SearchCollect {
namespace {

[[nodiscard]] QString CsvCell(const QString &value) {
	auto text = value;
	text.replace(u'"', u"\"\""_q);
	return u"\""_q + text + u"\""_q;
}

[[nodiscard]] QString XmlEscape(QString text) {
	auto cleaned = QString();
	cleaned.reserve(text.size());
	for (const auto ch : text) {
		const auto code = ch.unicode();
		if (code < 0x20 && code != 0x09 && code != 0x0A && code != 0x0D) {
			continue;
		}
		cleaned.push_back(ch);
	}
	cleaned.replace(u'&', u"&amp;"_q);
	cleaned.replace(u'<', u"&lt;"_q);
	cleaned.replace(u'>', u"&gt;"_q);
	cleaned.replace(u'"', u"&quot;"_q);
	return cleaned;
}

[[nodiscard]] QString ColumnName(int index) {
	auto name = QString();
	auto value = index + 1;
	while (value > 0) {
		--value;
		name.prepend(QChar(u'A' + (value % 26)));
		value /= 26;
	}
	return name;
}

void Append16(QByteArray &out, quint16 value) {
	out.append(char(value & 0xFF));
	out.append(char((value >> 8) & 0xFF));
}

void Append32(QByteArray &out, quint32 value) {
	out.append(char(value & 0xFF));
	out.append(char((value >> 8) & 0xFF));
	out.append(char((value >> 16) & 0xFF));
	out.append(char((value >> 24) & 0xFF));
}

[[nodiscard]] quint32 CrcOf(const QByteArray &data) {
	const auto *bytes = data.isEmpty()
		? nullptr
		: reinterpret_cast<const Bytef*>(data.constData());
	return quint32(::crc32(0L, bytes, uInt(data.size())));
}

struct ZipEntry {
	QString name;
	QByteArray data;
};

[[nodiscard]] QByteArray StoreZip(const std::vector<ZipEntry> &entries) {
	auto local = QByteArray();
	struct Placed {
		QString name;
		QByteArray nameBytes;
		quint32 crc = 0;
		quint32 size = 0;
		quint32 offset = 0;
	};
	auto placed = std::vector<Placed>();
	placed.reserve(entries.size());
	for (const auto &entry : entries) {
		auto item = Placed();
		item.name = entry.name;
		item.nameBytes = entry.name.toUtf8();
		item.crc = CrcOf(entry.data);
		item.size = quint32(entry.data.size());
		item.offset = quint32(local.size());
		Append32(local, 0x04034b50);
		Append16(local, 20);
		Append16(local, 0);
		Append16(local, 0);
		Append16(local, 0);
		Append16(local, 0);
		Append32(local, item.crc);
		Append32(local, item.size);
		Append32(local, item.size);
		Append16(local, quint16(item.nameBytes.size()));
		Append16(local, 0);
		local.append(item.nameBytes);
		local.append(entry.data);
		placed.push_back(std::move(item));
	}
	auto central = QByteArray();
	for (const auto &item : placed) {
		Append32(central, 0x02014b50);
		Append16(central, 20);
		Append16(central, 20);
		Append16(central, 0);
		Append16(central, 0);
		Append16(central, 0);
		Append16(central, 0);
		Append32(central, item.crc);
		Append32(central, item.size);
		Append32(central, item.size);
		Append16(central, quint16(item.nameBytes.size()));
		Append16(central, 0);
		Append16(central, 0);
		Append16(central, 0);
		Append16(central, 0);
		Append32(central, 0);
		Append32(central, item.offset);
		central.append(item.nameBytes);
	}
	auto end = QByteArray();
	Append32(end, 0x06054b50);
	Append16(end, 0);
	Append16(end, 0);
	Append16(end, quint16(placed.size()));
	Append16(end, quint16(placed.size()));
	Append32(end, quint32(central.size()));
	Append32(end, quint32(local.size()));
	Append16(end, 0);
	local.append(central);
	local.append(end);
	return local;
}

[[nodiscard]] QStringList HeaderCells() {
	return {
		u"#"_q,
		u"来源机器人"_q,
		u"关键词"_q,
		u"群/频道名称"_q,
		u"链接"_q,
		u"人数"_q,
		u"类型"_q,
		u"备注"_q,
		u"群管理员"_q,
		u"管理机器人"_q,
		u"采集时间"_q,
	};
}

[[nodiscard]] QStringList RowCells(const ResultRow &row) {
	return {
		QString::number(row.id),
		row.bot,
		row.keyword,
		row.name,
		row.link,
		row.members,
		CategoryLabel(row.type),
		row.remark,
		row.admins,
		row.adminBots,
		row.time,
	};
}

} // namespace

QByteArray BuildCsv(const std::vector<ResultRow> &rows) {
	auto lines = QStringList();
	auto header = QStringList();
	for (const auto &cell : HeaderCells()) {
		header.push_back(CsvCell(cell));
	}
	lines.push_back(header.join(u','));
	for (const auto &row : rows) {
		auto cells = QStringList();
		for (const auto &cell : RowCells(row)) {
			cells.push_back(CsvCell(cell));
		}
		lines.push_back(cells.join(u','));
	}
	auto bytes = QByteArray("\xEF\xBB\xBF");
	bytes.append(lines.join(u"\r\n"_q).toUtf8());
	bytes.append("\r\n");
	return bytes;
}

[[nodiscard]] QByteArray Utf8Xml(const char *text) {
	return QByteArray(text);
}

[[nodiscard]] bool IsAdRow(const ResultRow &row) {
	return row.remark.contains(u"广告"_q);
}

[[nodiscard]] QString SanitizeFilePart(QString text) {
	text.replace(QRegularExpression(uR"([\\/:*?"<>|\r\n\t])"_q), u"_"_q);
	text.replace(u'、', u'_');
	while (text.contains(u"__"_q)) {
		text.replace(u"__"_q, u"_"_q);
	}
	text = text.trimmed();
	while (text.startsWith(u'_') || text.startsWith(u'.')) {
		text.remove(0, 1);
	}
	return text.isEmpty() ? u"采集"_q : text;
}

[[nodiscard]] QString KeywordPart(
		const std::vector<ResultRow> &rows,
		const QString &keywordHint) {
	auto keys = QStringList();
	const auto push = [&](const QString &value) {
		const auto trimmed = value.trimmed();
		if (!trimmed.isEmpty() && !keys.contains(trimmed)) {
			keys.push_back(trimmed);
		}
	};
	if (!keywordHint.trimmed().isEmpty()) {
		for (const auto &part : keywordHint.split(
				QRegularExpression(u"[、,，]"_q),
				Qt::SkipEmptyParts)) {
			push(part);
		}
	}
	for (const auto &row : rows) {
		push(row.keyword);
	}
	if (keys.isEmpty()) {
		return u"采集"_q;
	}
	if (keys.size() == 1) {
		return SanitizeFilePart(keys.front());
	}
	auto text = SanitizeFilePart(keys.at(0))
		+ u"_"_q
		+ SanitizeFilePart(keys.at(1));
	if (keys.size() > 2) {
		text += u"等"_q;
	}
	return text;
}

[[nodiscard]] QString ColsXml(const std::vector<int> &widths) {
	auto xml = QString::fromLatin1("<cols>");
	for (auto i = 0; i < int(widths.size()); ++i) {
		xml += u"<col min=\""_q
			+ QString::number(i + 1)
			+ u"\" max=\""_q
			+ QString::number(i + 1)
			+ u"\" width=\""_q
			+ QString::number(widths[i])
			+ u"\" customWidth=\"1\"/>"_q;
	}
	xml += u"</cols>"_q;
	return xml;
}

[[nodiscard]] QString SheetXml(
		const QStringList &header,
		const std::vector<QStringList> &body,
		const std::vector<int> &widths,
		const std::vector<bool> &fresh = {}) {
	auto sheet = QString::fromLatin1(
		"<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
		"<worksheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\">");
	sheet += ColsXml(widths);
	sheet += u"<sheetData>"_q;
	const auto writeRow = [&](int index, const QStringList &cells, int style) {
		sheet += u"<row r=\""_q + QString::number(index) + u"\">"_q;
		for (auto column = 0; column < cells.size(); ++column) {
			const auto ref = ColumnName(column) + QString::number(index);
			sheet += u"<c r=\""_q
				+ ref
				+ u"\" s=\""_q
				+ QString::number(style)
				+ u"\" t=\"inlineStr\"><is><t>"_q
				+ XmlEscape(cells[column])
				+ u"</t></is></c>"_q;
		}
		sheet += u"</row>"_q;
	};
	writeRow(1, header, 1);
	auto index = 2;
	for (auto i = 0; i < int(body.size()); ++i) {
		const auto highlight = (i < int(fresh.size())) && fresh[i];
		writeRow(index, body[i], highlight ? 3 : 2);
		++index;
	}
	sheet += u"</sheetData></worksheet>"_q;
	return sheet;
}

QString ExportFileName(
		const std::vector<ResultRow> &rows,
		const QString &keywordHint,
		const QString &extension,
		const QString &accountName,
		int skipCount) {
	auto groups = 0;
	auto channels = 0;
	for (const auto &row : rows) {
		if (IsAdRow(row)) {
			continue;
		}
		if (row.type == Category::Group) {
			++groups;
		} else if (row.type == Category::Channel) {
			++channels;
		}
	}
	const auto stamp = QDateTime::currentDateTime().toString(u"MMdd_HHmm"_q);
	auto name = KeywordPart(rows, keywordHint);
	if (!accountName.trimmed().isEmpty()) {
		name += u"_"_q + SanitizeFilePart(accountName.trimmed());
	}
	name += u"_"_q
		+ stamp
		+ u"_群"_q
		+ QString::number(groups)
		+ u"_频道"_q
		+ QString::number(channels);
	if (skipCount > 0 && groups == 0 && channels == 0) {
		name += u"_全跳验证"_q;
	} else if (skipCount > 0) {
		name += u"_"_q + QString::number(skipCount) + u"跳验证"_q;
	}
	name += extension;
	return SanitizeFilePart(name.left(name.size() - extension.size()))
		+ extension;
}

QByteArray BuildXlsx(
		const std::vector<ResultRow> &rows,
		int,
		bool,
		const std::vector<CaptchaSkip> &skips) {
	auto latestByKeyword = QHash<QString, int>();
	auto firstByKeyword = QHash<QString, int>();
	for (const auto &row : rows) {
		const auto key = row.keyword.trimmed().toLower();
		latestByKeyword[key] = std::max(latestByKeyword.value(key), row.runId);
		if (!firstByKeyword.contains(key)) {
			firstByKeyword[key] = row.runId;
		} else if (firstByKeyword.value(key) != row.runId) {
			firstByKeyword[key] = -1;
		}
	}
	auto ordered = rows;
	std::stable_partition(ordered.begin(), ordered.end(), [&](const ResultRow &row) {
		const auto key = row.keyword.trimmed().toLower();
		return firstByKeyword.value(key) < 0
			&& row.runId == latestByKeyword.value(key);
	});
	auto groups = std::vector<QStringList>();
	auto channels = std::vector<QStringList>();
	auto others = std::vector<QStringList>();
	auto groupFresh = std::vector<bool>();
	auto channelFresh = std::vector<bool>();
	auto otherFresh = std::vector<bool>();
	for (const auto &row : ordered) {
		const auto key = row.keyword.trimmed().toLower();
		const auto fresh = firstByKeyword.value(key) < 0
			&& row.runId == latestByKeyword.value(key);
		if (!IsAdRow(row) && row.type == Category::Group) {
			groups.push_back({
				QString::number(int(groups.size()) + 1),
				row.name,
				row.link,
				row.members,
				row.keyword,
				row.bot,
				row.remark,
				row.admins,
				row.adminBots,
				row.time,
			});
			groupFresh.push_back(fresh);
		} else if (!IsAdRow(row) && row.type == Category::Channel) {
			channels.push_back({
				QString::number(int(channels.size()) + 1),
				row.name,
				row.link,
				row.members,
				row.keyword,
				row.bot,
				row.remark,
				row.time,
			});
			channelFresh.push_back(fresh);
		} else {
			others.push_back({
				QString::number(int(others.size()) + 1),
				CategoryLabel(row.type),
				row.name,
				row.link,
				row.members,
				row.keyword,
				row.bot,
				row.remark,
				row.time,
			});
			otherFresh.push_back(fresh);
		}
	}
	struct Sheet {
		QString name;
		QString xml;
	};
	auto sheets = std::vector<Sheet>();
	sheets.push_back({
		u"群组"_q,
		SheetXml(
			{
				u"序号"_q,
				u"名称"_q,
				u"链接"_q,
				u"人数"_q,
				u"关键词"_q,
				u"来源机器人"_q,
				u"备注"_q,
				u"群管理员"_q,
				u"管理机器人"_q,
				u"采集时间"_q,
			},
			groups,
			{ 8, 32, 38, 12, 16, 16, 12, 22, 22, 18 },
			groupFresh),
	});
	sheets.push_back({
		u"频道"_q,
		SheetXml(
			{
				u"序号"_q,
				u"名称"_q,
				u"链接"_q,
				u"人数"_q,
				u"关键词"_q,
				u"来源机器人"_q,
				u"备注"_q,
				u"采集时间"_q,
			},
			channels,
			{ 8, 32, 38, 12, 16, 16, 12, 18 },
			channelFresh),
	});
	if (!others.empty()) {
		sheets.push_back({
			u"广告与其他"_q,
			SheetXml(
				{
					u"序号"_q,
					u"类型"_q,
					u"名称"_q,
					u"链接"_q,
					u"人数"_q,
					u"关键词"_q,
					u"来源机器人"_q,
					u"备注"_q,
					u"采集时间"_q,
				},
				others,
				{ 8, 10, 32, 38, 12, 16, 16, 12, 18 },
				otherFresh),
		});
	}
	if (!skips.empty()) {
		auto body = std::vector<QStringList>();
		for (const auto &skip : skips) {
			body.push_back({
				skip.keyword,
				skip.bot,
				u"⚠️ 跳验证"_q,
				skip.reason,
				skip.time,
			});
		}
		sheets.push_back({
			u"跳验证记录"_q,
			SheetXml(
				{
					u"关键词"_q,
					u"机器人"_q,
					u"状态"_q,
					u"说明"_q,
					u"触发时间"_q,
				},
				body,
				{ 16, 16, 14, 28, 22 }),
		});
	}
	if (sheets.empty()) {
		sheets.push_back({
			u"群组"_q,
			SheetXml({ u"序号"_q }, {}, { 8 }),
		});
	}
	auto types = QString::fromLatin1(
		"<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
		"<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
		"<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
		"<Default Extension=\"xml\" ContentType=\"application/xml\"/>"
		"<Override PartName=\"/xl/workbook.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml\"/>"
		"<Override PartName=\"/xl/styles.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.styles+xml\"/>");
	auto workbook = QString::fromLatin1(
		"<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
		"<workbook xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\" "
		"xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\">"
		"<sheets>");
	auto rels = QString::fromLatin1(
		"<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
		"<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">");
	auto entries = std::vector<ZipEntry>();
	for (auto i = 0; i < int(sheets.size()); ++i) {
		const auto id = QString::number(i + 1);
		types += u"<Override PartName=\"/xl/worksheets/sheet"_q
			+ id
			+ u".xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml\"/>"_q;
		workbook += u"<sheet name=\""_q
			+ XmlEscape(sheets[i].name)
			+ u"\" sheetId=\""_q
			+ id
			+ u"\" r:id=\"rId"_q
			+ id
			+ u"\"/>"_q;
		rels += u"<Relationship Id=\"rId"_q
			+ id
			+ u"\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet\" Target=\"worksheets/sheet"_q
			+ id
			+ u".xml\"/>"_q;
		entries.push_back({
			u"xl/worksheets/sheet"_q + id + u".xml"_q,
			sheets[i].xml.toUtf8(),
		});
	}
	types += u"</Types>"_q;
	workbook += u"</sheets></workbook>"_q;
	const auto styleId = QString::number(int(sheets.size()) + 1);
	rels += u"<Relationship Id=\"rId"_q
		+ styleId
		+ u"\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/styles\" Target=\"styles.xml\"/>"_q;
	rels += u"</Relationships>"_q;
	entries.insert(entries.begin(), {
		u"[Content_Types].xml"_q,
		types.toUtf8(),
	});
	entries.insert(entries.begin() + 1, {
		u"_rels/.rels"_q,
		Utf8Xml(
			"<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
			"<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
			"<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"xl/workbook.xml\"/>"
			"</Relationships>"),
	});
	entries.insert(entries.begin() + 2, {
		u"xl/workbook.xml"_q,
		workbook.toUtf8(),
	});
	entries.insert(entries.begin() + 3, {
		u"xl/_rels/workbook.xml.rels"_q,
		rels.toUtf8(),
	});
	entries.insert(entries.begin() + 4, {
		u"xl/styles.xml"_q,
		Utf8Xml(
			"<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
			"<styleSheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\">"
			"<fonts count=\"2\">"
			"<font><sz val=\"11\"/><name val=\"Calibri\"/></font>"
			"<font><b/><sz val=\"11\"/><name val=\"Calibri\"/></font>"
			"</fonts>"
			"<fills count=\"4\">"
			"<fill><patternFill patternType=\"none\"/></fill>"
			"<fill><patternFill patternType=\"gray125\"/></fill>"
			"<fill><patternFill patternType=\"solid\"><fgColor rgb=\"FFE8F3EC\"/><bgColor indexed=\"64\"/></patternFill></fill>"
			"<fill><patternFill patternType=\"solid\"><fgColor rgb=\"FFE8F5EE\"/><bgColor indexed=\"64\"/></patternFill></fill>"
			"</fills>"
			"<borders count=\"2\">"
			"<border/>"
			"<border>"
			"<left style=\"thin\"/><right style=\"thin\"/><top style=\"thin\"/><bottom style=\"thin\"/>"
			"</border>"
			"</borders>"
			"<cellStyleXfs count=\"1\"><xf numFmtId=\"0\" fontId=\"0\" fillId=\"0\" borderId=\"0\"/></cellStyleXfs>"
			"<cellXfs count=\"4\">"
			"<xf numFmtId=\"0\" fontId=\"0\" fillId=\"0\" borderId=\"0\" xfId=\"0\"/>"
			"<xf numFmtId=\"0\" fontId=\"1\" fillId=\"2\" borderId=\"1\" xfId=\"0\" applyFont=\"1\" applyFill=\"1\" applyBorder=\"1\"/>"
			"<xf numFmtId=\"0\" fontId=\"0\" fillId=\"0\" borderId=\"1\" xfId=\"0\" applyBorder=\"1\"/>"
			"<xf numFmtId=\"0\" fontId=\"0\" fillId=\"3\" borderId=\"1\" xfId=\"0\" applyFill=\"1\" applyBorder=\"1\"/>"
			"</cellXfs>"
			"</styleSheet>"),
	});
	return StoreZip(entries);
}

bool WriteExportFile(const QString &path, const QByteArray &bytes) {
	auto file = QFile(path);
	if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		return false;
	}
	return file.write(bytes) == bytes.size();
}

} // namespace Ayu::SearchCollect
