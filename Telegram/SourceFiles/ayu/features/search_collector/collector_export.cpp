// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/search_collector/collector_export.h"

#include <QtCore/QFile>

#include <zlib.h>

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

QByteArray BuildXlsx(const std::vector<ResultRow> &rows) {
	auto sheet = QString::fromLatin1(
		"<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
		"<worksheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\"><sheetData>");
	const auto writeRow = [&](int index, const QStringList &cells) {
		sheet += u"<row r=\""_q + QString::number(index) + u"\">"_q;
		for (auto column = 0; column < cells.size(); ++column) {
			const auto ref = ColumnName(column) + QString::number(index);
			sheet += u"<c r=\""_q
				+ ref
				+ u"\" t=\"inlineStr\"><is><t>"_q
				+ XmlEscape(cells[column])
				+ u"</t></is></c>"_q;
		}
		sheet += u"</row>"_q;
	};
	writeRow(1, HeaderCells());
	auto index = 2;
	for (const auto &row : rows) {
		writeRow(index, RowCells(row));
		++index;
	}
	sheet += u"</sheetData></worksheet>"_q;
	const auto workbook = QString::fromLatin1(
		"<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
		"<workbook xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\" "
		"xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\">"
		"<sheets><sheet name=\"")
		+ XmlEscape(u"搜索采集"_q)
		+ QString::fromLatin1("\" sheetId=\"1\" r:id=\"rId1\"/></sheets></workbook>");
	const auto entries = std::vector<ZipEntry>{
		{
			u"[Content_Types].xml"_q,
			Utf8Xml(
				"<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
				"<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
				"<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
				"<Default Extension=\"xml\" ContentType=\"application/xml\"/>"
				"<Override PartName=\"/xl/workbook.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml\"/>"
				"<Override PartName=\"/xl/worksheets/sheet1.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml\"/>"
				"<Override PartName=\"/xl/styles.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.styles+xml\"/>"
				"</Types>"),
		},
		{
			u"_rels/.rels"_q,
			Utf8Xml(
				"<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
				"<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
				"<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"xl/workbook.xml\"/>"
				"</Relationships>"),
		},
		{ u"xl/workbook.xml"_q, workbook.toUtf8() },
		{
			u"xl/_rels/workbook.xml.rels"_q,
			Utf8Xml(
				"<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
				"<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
				"<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet\" Target=\"worksheets/sheet1.xml\"/>"
				"<Relationship Id=\"rId2\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/styles\" Target=\"styles.xml\"/>"
				"</Relationships>"),
		},
		{
			u"xl/styles.xml"_q,
			Utf8Xml(
				"<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
				"<styleSheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\">"
				"<fonts count=\"1\"><font><sz val=\"11\"/><name val=\"Calibri\"/></font></fonts>"
				"<fills count=\"1\"><fill><patternFill patternType=\"none\"/></fill></fills>"
				"<borders count=\"1\"><border/></borders>"
				"<cellStyleXfs count=\"1\"><xf numFmtId=\"0\" fontId=\"0\" fillId=\"0\" borderId=\"0\"/></cellStyleXfs>"
				"<cellXfs count=\"1\"><xf numFmtId=\"0\" fontId=\"0\" fillId=\"0\" borderId=\"0\" xfId=\"0\"/></cellXfs>"
				"</styleSheet>"),
		},
		{ u"xl/worksheets/sheet1.xml"_q, sheet.toUtf8() },
	};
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
