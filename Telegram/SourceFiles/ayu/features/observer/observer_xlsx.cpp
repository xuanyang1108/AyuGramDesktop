// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/observer/observer_xlsx.h"

#include "ayu/features/observer/observer_logic.h"
#include "ayu/features/observer/observer_store.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>

#include <minizip/zip.h>

#include <algorithm>
#include <array>
#include <map>

namespace Ayu::Observer {
namespace {

[[nodiscard]] QByteArray Xml(const QString &text) {
	auto result = QString();
	result.reserve(text.size());
	for (const auto ch : text) {
		if (ch == '&') {
			result.append(u"&amp;"_q);
		} else if (ch == '<') {
			result.append(u"&lt;"_q);
		} else if (ch == '>') {
			result.append(u"&gt;"_q);
		} else if (ch == '"') {
			result.append(u"&quot;"_q);
		} else {
			result.append(ch);
		}
	}
	return result.toUtf8();
}

[[nodiscard]] QByteArray Cell(
		const QString &ref,
		const QString &text,
		int style) {
	return "<c r=\"" + ref.toUtf8() + "\" t=\"inlineStr\" s=\""
		+ QByteArray::number(style)
		+ "\"><is><t>" + Xml(text) + "</t></is></c>";
}

[[nodiscard]] bool AddFile(zipFile zip, const QString &path, const QByteArray &body) {
	if (zipOpenNewFileInZip(
			zip,
			path.toUtf8().constData(),
			nullptr,
			nullptr,
			0,
			nullptr,
			0,
			nullptr,
			Z_DEFLATED,
			Z_DEFAULT_COMPRESSION) != ZIP_OK) {
		return false;
	}
	const auto written = zipWriteInFileInZip(zip, body.constData(), body.size());
	zipCloseFileInZip(zip);
	return written == ZIP_OK;
}

[[nodiscard]] QString SafeName(QString name) {
	const auto bad = QStringLiteral("\\/:*?\"<>|");
	for (const auto ch : bad) {
		name.replace(ch, '_');
	}
	return name.isEmpty() ? u"observer"_q : name;
}

} // namespace

QString WriteExcel(
		const CollectedData &data,
		const Config &config,
		const QString &directory) {
	const auto target = FindTarget(config, config.selectedPeerId);
	const auto title = (config.selectedPeerId == 0)
		? u"整体汇总"_q
		: (target ? QString::fromStdString(target->title) : u"observer"_q);
	QDir().mkpath(directory);
	const auto path = directory
		+ '/'
		+ SafeName(title)
		+ '_'
		+ QString::fromStdString(config.selectedDate)
		+ u".xlsx"_q;

	if (target && target->kind == TargetKind::Channel) {
		auto posts = std::vector<ChannelRow>();
		for (const auto &row : data.channels) {
			if (row.peerId == config.selectedPeerId
				&& row.date == config.selectedDate) {
				posts.push_back(row);
			}
		}
		auto sheet = QByteArray(
			"<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
			"<worksheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\"><sheetData><row r=\"1\">");
		const auto headers = std::array{
			u"频道名字"_q, u"发布时间"_q, u"浏览量"_q, u"正文内容"_q, u"提取链接与按钮"_q, u"备注"_q };
		for (auto i = 0; i != 6; ++i) {
			sheet += Cell(QChar('A' + i) + u"1"_q, headers[i], 1);
		}
		sheet += "</row>";
		auto excelRow = 2;
		for (const auto &row : posts) {
			const auto style = (row.repeatIndex >= config.spam.threshold)
				? 3
				: (row.repeatIndex >= config.spam.yellowThreshold ? 2 : 0);
			sheet += "<row r=\"" + QByteArray::number(excelRow) + "\">";
			sheet += Cell(u"A"_q + QString::number(excelRow), QString::fromStdString(row.channelTitle), style);
			sheet += Cell(u"B"_q + QString::number(excelRow), QString::fromStdString(row.time), style);
			sheet += Cell(u"C"_q + QString::number(excelRow), QString::number(row.views), style);
			sheet += Cell(u"D"_q + QString::number(excelRow), QString::fromStdString(row.title), style);
			sheet += Cell(u"E"_q + QString::number(excelRow), QString::fromStdString(row.extracted), style);
			sheet += Cell(u"F"_q + QString::number(excelRow), QString::fromStdString(row.note), style);
			sheet += "</row>";
			++excelRow;
		}
		sheet += "</sheetData></worksheet>";
		auto links = QByteArray(
			"<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
			"<worksheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\"><sheetData><row r=\"1\">");
		links += Cell(u"A1"_q, u"类型"_q, 1);
		links += Cell(u"B1"_q, u"文字"_q, 1);
		links += Cell(u"C1"_q, u"链接"_q, 1);
		links += Cell(u"D1"_q, u"次数"_q, 1);
		links += Cell(u"E1"_q, u"频道"_q, 1);
		links += "</row>";
		auto linkRow = 2;
		auto seen = std::map<QString, int>();
		auto order = std::vector<QString>();
		auto types = std::map<QString, QString>();
		auto texts = std::map<QString, QString>();
		auto channels = std::map<QString, QString>();
		for (const auto &row : posts) {
			const auto parts = QString::fromStdString(row.extracted).split(u" | "_q, Qt::SkipEmptyParts);
			for (const auto &part : parts) {
				const auto key = part.trimmed();
				if (key.isEmpty()) {
					continue;
				}
				if (!seen[key]) {
					order.push_back(key);
					const auto lower = key.toLower();
					types[key] = key.startsWith('@')
						? u"@号"_q
						: lower.contains(u"bot"_q)
						? u"机器"_q
						: key.contains('(')
						? u"按钮"_q
						: lower.contains(u"t.me/"_q)
						? u"频道"_q
						: u"外链"_q;
					texts[key] = key;
					channels[key] = QString::fromStdString(row.channelTitle);
				}
				++seen[key];
			}
		}
		for (const auto &key : order) {
			links += "<row r=\"" + QByteArray::number(linkRow) + "\">";
			links += Cell(u"A"_q + QString::number(linkRow), types[key], 0);
			links += Cell(u"B"_q + QString::number(linkRow), texts[key], 0);
			links += Cell(u"C"_q + QString::number(linkRow), key, 0);
			links += Cell(u"D"_q + QString::number(linkRow), QString::number(seen[key]), 0);
			links += Cell(u"E"_q + QString::number(linkRow), channels[key], 0);
			links += "</row>";
			++linkRow;
		}
		links += "</sheetData></worksheet>";
		const auto zip = zipOpen(path.toUtf8().constData(), APPEND_STATUS_CREATE);
		if (!zip) {
			return QString();
		}
		const auto ok = AddFile(zip, u"[Content_Types].xml"_q,
				"<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
				"<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
				"<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
				"<Default Extension=\"xml\" ContentType=\"application/xml\"/>"
				"<Override PartName=\"/xl/workbook.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml\"/>"
				"<Override PartName=\"/xl/styles.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.styles+xml\"/>"
				"<Override PartName=\"/xl/worksheets/sheet1.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml\"/>"
				"<Override PartName=\"/xl/worksheets/sheet2.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml\"/>"
				"</Types>")
			&& AddFile(zip, u"_rels/.rels"_q,
				"<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
				"<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
				"<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"xl/workbook.xml\"/>"
				"</Relationships>")
			&& AddFile(zip, u"xl/workbook.xml"_q,
				"<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
				"<workbook xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\""
				" xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\">"
				"<sheets>"
				"<sheet name=\"频道帖子明细\" sheetId=\"1\" r:id=\"rId1\"/>"
				"<sheet name=\"去重链接与按钮表\" sheetId=\"2\" r:id=\"rId2\"/>"
				"</sheets></workbook>")
			&& AddFile(zip, u"xl/_rels/workbook.xml.rels"_q,
				"<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
				"<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
				"<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet\" Target=\"worksheets/sheet1.xml\"/>"
				"<Relationship Id=\"rId2\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet\" Target=\"worksheets/sheet2.xml\"/>"
				"<Relationship Id=\"rId3\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/styles\" Target=\"styles.xml\"/>"
				"</Relationships>")
			&& AddFile(zip, u"xl/styles.xml"_q,
				"<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
				"<styleSheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\">"
				"<fonts count=\"2\"><font><sz val=\"11\"/><name val=\"Calibri\"/></font>"
				"<font><b/><sz val=\"11\"/><color rgb=\"FFFFFFFF\"/><name val=\"Calibri\"/></font></fonts>"
				"<fills count=\"5\">"
				"<fill><patternFill patternType=\"none\"/></fill>"
				"<fill><patternFill patternType=\"gray125\"/></fill>"
				"<fill><patternFill patternType=\"solid\"><fgColor rgb=\"FF2563EB\"/></patternFill></fill>"
				"<fill><patternFill patternType=\"solid\"><fgColor rgb=\"FFFEF9C3\"/></patternFill></fill>"
				"<fill><patternFill patternType=\"solid\"><fgColor rgb=\"FFFEE2E2\"/></patternFill></fill>"
				"</fills>"
				"<borders count=\"1\"><border/></borders>"
				"<cellStyleXfs count=\"1\"><xf/></cellStyleXfs>"
				"<cellXfs count=\"4\">"
				"<xf fontId=\"0\" fillId=\"0\"/>"
				"<xf fontId=\"1\" fillId=\"2\" applyFont=\"1\" applyFill=\"1\"/>"
				"<xf fontId=\"0\" fillId=\"3\" applyFill=\"1\"/>"
				"<xf fontId=\"0\" fillId=\"4\" applyFill=\"1\"/>"
				"</cellXfs></styleSheet>")
			&& AddFile(zip, u"xl/worksheets/sheet1.xml"_q, sheet)
			&& AddFile(zip, u"xl/worksheets/sheet2.xml"_q, links);
		zipClose(zip, nullptr);
		return ok ? path : QString();
	}

	auto rows = std::vector<TextRow>();
	for (const auto &row : data.texts) {
		if ((config.selectedPeerId == 0 || row.peerId == config.selectedPeerId)
			&& row.date == config.selectedDate) {
			rows.push_back(row);
		}
	}
	std::sort(rows.begin(), rows.end(), [](const TextRow &a, const TextRow &b) {
		return a.timestamp < b.timestamp;
	});

	auto sheet = QByteArray(
		"<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
		"<worksheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\""
		" xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\">"
		"<sheetData>");
	sheet += "<row r=\"1\">";
	const auto headers = std::array{
		u"群名字"_q, u"发言人"_q, u"ID"_q, u"时间"_q, u"内容"_q, u"备注"_q };
	for (auto i = 0; i != 6; ++i) {
		sheet += Cell(QChar('A' + i) + u"1"_q, headers[i], 1);
	}
	sheet += "</row>";

	auto rels = QByteArray(
		"<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
		"<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">");
	auto links = QByteArray();
	auto relId = 1;
	auto excelRow = 2;
	for (const auto &row : rows) {
		const auto style = (row.repeatIndex >= config.spam.threshold)
			? 3
			: (row.repeatIndex >= config.spam.yellowThreshold ? 2 : 0);
		auto note = QString::fromStdString(row.note);
		if (row.repeatIndex >= config.spam.threshold) {
			note = u"高频重复（第"_q
				+ QString::number(row.repeatIndex)
				+ u"次）"_q
				+ (note.isEmpty() ? QString() : (' ' + note));
		} else if (row.repeatIndex >= config.spam.yellowThreshold) {
			note = u"重复（第"_q
				+ QString::number(row.repeatIndex)
				+ u"次）"_q
				+ (note.isEmpty() ? QString() : (' ' + note));
		}
		const auto stamp = QString::fromStdString(row.date).mid(5).replace('-', '-')
			+ ' '
			+ QString::fromStdString(row.time);
		sheet += "<row r=\"" + QByteArray::number(excelRow) + "\">";
		sheet += Cell(u"A"_q + QString::number(excelRow), QString::fromStdString(row.groupTitle), style);
		sheet += Cell(u"B"_q + QString::number(excelRow), QString::fromStdString(row.displayName), style);
		sheet += Cell(u"C"_q + QString::number(excelRow), QString::number(row.userId), style);
		sheet += Cell(u"D"_q + QString::number(excelRow), stamp, style);
		sheet += Cell(u"E"_q + QString::number(excelRow), QString::fromStdString(row.text), style);
		sheet += Cell(u"F"_q + QString::number(excelRow), note, style);
		sheet += "</row>";
		if (!row.mediaPath.empty()) {
			const auto ref = u"E"_q + QString::number(excelRow);
			links += "<hyperlink ref=\"" + ref.toUtf8()
				+ "\" r:id=\"rId" + QByteArray::number(relId) + "\"/>";
			rels += "<Relationship Id=\"rId" + QByteArray::number(relId)
				+ "\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/hyperlink\""
				+ " Target=\"../" + Xml(QString::fromStdString(row.mediaPath))
				+ "\" TargetMode=\"External\"/>";
			++relId;
		}
		++excelRow;
	}
	sheet += "</sheetData>";
	if (!links.isEmpty()) {
		sheet += "<hyperlinks>" + links + "</hyperlinks>";
	}
	sheet += "</worksheet>";
	rels += "</Relationships>";

	auto stats = QByteArray(
		"<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
		"<worksheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\">"
		"<sheetData><row r=\"1\">");
	stats += Cell(u"A1"_q, u"发言人"_q, 1);
	stats += Cell(u"B1"_q, u"ID"_q, 1);
	stats += Cell(u"C1"_q, u"条数"_q, 1);
	stats += Cell(u"D1"_q, u"最近发言"_q, 1);
	stats += "</row>";
	auto statRow = 2;
	for (const auto &row : data.speakers) {
		if (row.peerId != config.selectedPeerId
			|| row.date != config.selectedDate) {
			continue;
		}
		stats += "<row r=\"" + QByteArray::number(statRow) + "\">";
		stats += Cell(u"A"_q + QString::number(statRow), QString::fromStdString(row.displayName), 0);
		stats += Cell(u"B"_q + QString::number(statRow), QString::number(row.userId), 0);
		stats += Cell(u"C"_q + QString::number(statRow), QString::number(row.speakCount), 0);
		stats += Cell(u"D"_q + QString::number(statRow), BeijingTime(row.lastSpeak), 0);
		stats += "</row>";
		++statRow;
	}
	stats += "</sheetData></worksheet>";

	const auto zip = zipOpen(path.toUtf8().constData(), APPEND_STATUS_CREATE);
	if (!zip) {
		return QString();
	}
	const auto ok = AddFile(zip, u"[Content_Types].xml"_q,
			"<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
			"<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
			"<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
			"<Default Extension=\"xml\" ContentType=\"application/xml\"/>"
			"<Override PartName=\"/xl/workbook.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml\"/>"
			"<Override PartName=\"/xl/styles.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.styles+xml\"/>"
			"<Override PartName=\"/xl/worksheets/sheet1.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml\"/>"
			"<Override PartName=\"/xl/worksheets/sheet2.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml\"/>"
			"</Types>")
		&& AddFile(zip, u"_rels/.rels"_q,
			"<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
			"<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
			"<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"xl/workbook.xml\"/>"
			"</Relationships>")
		&& AddFile(zip, u"xl/workbook.xml"_q,
			"<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
			"<workbook xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\""
			" xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\">"
			"<sheets>"
			"<sheet name=\"聊天记录\" sheetId=\"1\" r:id=\"rId1\"/>"
			"<sheet name=\"发言人统计\" sheetId=\"2\" r:id=\"rId2\"/>"
			"</sheets></workbook>")
		&& AddFile(zip, u"xl/_rels/workbook.xml.rels"_q,
			"<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
			"<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
			"<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet\" Target=\"worksheets/sheet1.xml\"/>"
			"<Relationship Id=\"rId2\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet\" Target=\"worksheets/sheet2.xml\"/>"
			"<Relationship Id=\"rId3\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/styles\" Target=\"styles.xml\"/>"
			"</Relationships>")
		&& AddFile(zip, u"xl/styles.xml"_q,
			"<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
			"<styleSheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\">"
			"<fonts count=\"2\"><font><sz val=\"11\"/><name val=\"Calibri\"/></font>"
			"<font><b/><sz val=\"11\"/><color rgb=\"FFFFFFFF\"/><name val=\"Calibri\"/></font></fonts>"
			"<fills count=\"5\">"
			"<fill><patternFill patternType=\"none\"/></fill>"
			"<fill><patternFill patternType=\"gray125\"/></fill>"
			"<fill><patternFill patternType=\"solid\"><fgColor rgb=\"FF2563EB\"/></patternFill></fill>"
			"<fill><patternFill patternType=\"solid\"><fgColor rgb=\"FFFEF9C3\"/></patternFill></fill>"
			"<fill><patternFill patternType=\"solid\"><fgColor rgb=\"FFFEE2E2\"/></patternFill></fill>"
			"</fills>"
			"<borders count=\"1\"><border/></borders>"
			"<cellStyleXfs count=\"1\"><xf/></cellStyleXfs>"
			"<cellXfs count=\"4\">"
			"<xf fontId=\"0\" fillId=\"0\"/>"
			"<xf fontId=\"1\" fillId=\"2\" applyFont=\"1\" applyFill=\"1\"/>"
			"<xf fontId=\"0\" fillId=\"3\" applyFill=\"1\"/>"
			"<xf fontId=\"0\" fillId=\"4\" applyFill=\"1\"/>"
			"</cellXfs></styleSheet>")
		&& AddFile(zip, u"xl/worksheets/sheet1.xml"_q, sheet)
		&& AddFile(zip, u"xl/worksheets/sheet2.xml"_q, stats)
		&& (relId == 1
			|| AddFile(zip, u"xl/worksheets/_rels/sheet1.xml.rels"_q, rels));
	zipClose(zip, nullptr);
	return ok ? path : QString();
}

QString WriteBlacklistExcel(
		const std::vector<BlacklistEntry> &rows,
		const QString &directory) {
	QDir().mkpath(directory);
	const auto path = directory + u"/黑名单.xlsx"_q;
	auto sheet = QByteArray(
		"<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
		"<worksheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\"><sheetData><row r=\"1\">");
	sheet += Cell(u"A1"_q, u"显示名"_q, 1);
	sheet += Cell(u"B1"_q, u"用户 ID"_q, 1);
	sheet += Cell(u"C1"_q, u"来源"_q, 1);
	sheet += Cell(u"D1"_q, u"加入时间"_q, 1);
	sheet += "</row>";
	auto excelRow = 2;
	for (const auto &row : rows) {
		sheet += "<row r=\"" + QByteArray::number(excelRow) + "\">";
		sheet += Cell(u"A"_q + QString::number(excelRow), QString::fromStdString(row.displayName), 0);
		sheet += Cell(u"B"_q + QString::number(excelRow), QString::number(row.userId), 0);
		sheet += Cell(u"C"_q + QString::number(excelRow), QString::fromStdString(row.source), 0);
		sheet += Cell(u"D"_q + QString::number(excelRow), QString::fromStdString(row.addedAt), 0);
		sheet += "</row>";
		++excelRow;
	}
	sheet += "</sheetData></worksheet>";
	const auto zip = zipOpen(path.toUtf8().constData(), APPEND_STATUS_CREATE);
	if (!zip) {
		return QString();
	}
	const auto ok = AddFile(zip, u"[Content_Types].xml"_q,
			"<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
			"<Types xmlns=\"http://schemas.openxmlformats.org/package/2006/content-types\">"
			"<Default Extension=\"rels\" ContentType=\"application/vnd.openxmlformats-package.relationships+xml\"/>"
			"<Default Extension=\"xml\" ContentType=\"application/xml\"/>"
			"<Override PartName=\"/xl/workbook.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml\"/>"
			"<Override PartName=\"/xl/styles.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.styles+xml\"/>"
			"<Override PartName=\"/xl/worksheets/sheet1.xml\" ContentType=\"application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml\"/>"
			"</Types>")
		&& AddFile(zip, u"_rels/.rels"_q,
			"<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
			"<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
			"<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument\" Target=\"xl/workbook.xml\"/>"
			"</Relationships>")
		&& AddFile(zip, u"xl/workbook.xml"_q,
			"<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
			"<workbook xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\""
			" xmlns:r=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships\">"
			"<sheets><sheet name=\"黑名单\" sheetId=\"1\" r:id=\"rId1\"/></sheets></workbook>")
		&& AddFile(zip, u"xl/_rels/workbook.xml.rels"_q,
			"<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
			"<Relationships xmlns=\"http://schemas.openxmlformats.org/package/2006/relationships\">"
			"<Relationship Id=\"rId1\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet\" Target=\"worksheets/sheet1.xml\"/>"
			"<Relationship Id=\"rId2\" Type=\"http://schemas.openxmlformats.org/officeDocument/2006/relationships/styles\" Target=\"styles.xml\"/>"
			"</Relationships>")
		&& AddFile(zip, u"xl/styles.xml"_q,
			"<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
			"<styleSheet xmlns=\"http://schemas.openxmlformats.org/spreadsheetml/2006/main\">"
			"<fonts count=\"2\"><font><sz val=\"11\"/><name val=\"Calibri\"/></font>"
			"<font><b/><sz val=\"11\"/><color rgb=\"FFFFFFFF\"/><name val=\"Calibri\"/></font></fonts>"
			"<fills count=\"3\"><fill><patternFill patternType=\"none\"/></fill>"
			"<fill><patternFill patternType=\"gray125\"/></fill>"
			"<fill><patternFill patternType=\"solid\"><fgColor rgb=\"FF2563EB\"/></patternFill></fill></fills>"
			"<borders count=\"1\"><border/></borders>"
			"<cellStyleXfs count=\"1\"><xf/></cellStyleXfs>"
			"<cellXfs count=\"2\"><xf fontId=\"0\" fillId=\"0\"/>"
			"<xf fontId=\"1\" fillId=\"2\" applyFont=\"1\" applyFill=\"1\"/></cellXfs>"
			"</styleSheet>")
		&& AddFile(zip, u"xl/worksheets/sheet1.xml"_q, sheet);
	zipClose(zip, nullptr);
	return ok ? path : QString();
}

} // namespace Ayu::Observer
