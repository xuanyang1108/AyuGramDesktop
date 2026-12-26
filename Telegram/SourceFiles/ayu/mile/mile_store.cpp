// This file is part of AyuGram Desktop.
#include "ayu/mile/mile_store.h"
#include "ayu/mile/mile_bot.h"

#include "data/data_peer_id.h"
#include "main/main_session.h"
#include "settings.h"

#include <map>
#include <memory>

#include <QtCore/QDateTime>
#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QMimeData>
#include <QtCore/QRegularExpression>
#include <QtCore/QUrl>
#include <QtGui/QImage>
#include <QtGui/QImageReader>
#include <QtGui/QPainter>
#include <QtGui/QPainterPath>

namespace Mile {
namespace {

QString Field(const QJsonObject &object, const char *key) {
	return object.value(QLatin1String(key)).toString();
}

int FieldInt(const QJsonObject &object, const char *key, int fallback) {
	const auto value = object.value(QLatin1String(key));
	return value.isDouble() ? value.toInt() : fallback;
}

bool FieldBool(const QJsonObject &object, const char *key, bool fallback) {
	const auto value = object.value(QLatin1String(key));
	return value.isBool() ? value.toBool() : fallback;
}

qint64 FieldLong(const QJsonObject &object, const char *key) {
	const auto value = object.value(QLatin1String(key));
	if (value.isString()) {
		return value.toString().toLongLong();
	}
	return qint64(value.toDouble());
}

MediaRef ReadMedia(const QJsonObject &object) {
	auto result = MediaRef();
	result.path = Field(object, "path");
	result.name = Field(object, "name");
	result.video = FieldBool(object, "video", false);
	result.width = FieldInt(object, "width", 0);
	result.height = FieldInt(object, "height", 0);
	return result;
}

QJsonObject WriteMedia(const MediaRef &media) {
	return QJsonObject{
		{ u"path"_q, media.path },
		{ u"name"_q, media.name },
		{ u"video"_q, media.video },
		{ u"width"_q, media.width },
		{ u"height"_q, media.height },
	};
}

std::vector<MediaRef> ReadMediaList(const QJsonValue &value) {
	auto result = std::vector<MediaRef>();
	if (value.isArray()) {
		for (const auto &item : value.toArray()) {
			auto media = ReadMedia(item.toObject());
			if (!media.path.isEmpty()) {
				result.push_back(std::move(media));
			}
		}
		return result;
	}
	if (value.isObject()) {
		auto media = ReadMedia(value.toObject());
		if (!media.path.isEmpty()) {
			result.push_back(std::move(media));
		}
	}
	return result;
}

QJsonArray WriteMediaList(const std::vector<MediaRef> &files) {
	auto array = QJsonArray();
	for (const auto &media : files) {
		if (!media.path.isEmpty()) {
			array.append(WriteMedia(media));
		}
	}
	return array;
}

std::vector<TextButton> ReadButtons(const QJsonArray &array) {
	auto result = std::vector<TextButton>();
	result.reserve(array.size());
	for (const auto &value : array) {
		const auto object = value.toObject();
		result.push_back({
			.text = Field(object, "text"),
			.url = Field(object, "url"),
		});
	}
	return result;
}

QJsonArray WriteButtons(const std::vector<TextButton> &buttons) {
	auto array = QJsonArray();
	for (const auto &button : buttons) {
		array.append(QJsonObject{
			{ u"text"_q, button.text },
			{ u"url"_q, button.url },
		});
	}
	return array;
}

std::vector<NamedText> ReadNamed(const QJsonArray &array) {
	auto result = std::vector<NamedText>();
	result.reserve(array.size());
	for (const auto &value : array) {
		const auto object = value.toObject();
		result.push_back({
			.name = Field(object, "name"),
			.text = Field(object, "text"),
			.enabled = FieldBool(object, "enabled", true),
			.media = ReadMediaList(object.value(u"media"_q)),
		});
	}
	return result;
}

QJsonArray WriteNamed(const std::vector<NamedText> &rows) {
	auto array = QJsonArray();
	for (const auto &row : rows) {
		array.append(QJsonObject{
			{ u"name"_q, row.name },
			{ u"text"_q, row.text },
			{ u"enabled"_q, row.enabled },
			{ u"media"_q, WriteMediaList(row.media) },
		});
	}
	return array;
}

GroupConfig ReadConfig(uint64 peerKey, const QJsonObject &object) {
	auto config = GroupConfig();
	config.peerKey = peerKey;
	config.chatId = Field(object, "chatId");
	config.token = Field(object, "token");
	config.botName = Field(object, "botName");
	config.botUsername = Field(object, "botUsername");
	config.bound = FieldBool(object, "bound", false);
	config.startText = Field(object, "startText");
	config.startEnabled = FieldBool(object, "startEnabled", false);
	config.startMedia = ReadMediaList(object.value(u"startMedia"_q));
	config.startButtons = ReadButtons(object.value(u"startButtons"_q).toArray());
	config.autoReplies = ReadNamed(object.value(u"autoReplies"_q).toArray());
	config.autoReplyDraft = ReadMediaList(object.value(u"autoReplyDraft"_q));
	config.serviceChatId = Field(object, "serviceChatId");
	config.serviceMedia = ReadMediaList(object.value(u"serviceMedia"_q));
	config.broadcastText = Field(object, "broadcastText");
	config.broadcastMedia = ReadMediaList(object.value(u"broadcastMedia"_q));
	config.privateCommands = ReadNamed(
		object.value(u"privateCommands"_q).toArray());
	config.groupCommands = ReadNamed(
		object.value(u"groupCommands"_q).toArray());
	config.verifyEnabled = FieldBool(object, "verifyEnabled", false);
	config.verifyJoinRequest = FieldBool(object, "verifyJoinRequest", false);
	config.verifySeconds = FieldInt(object, "verifySeconds", 180);
	config.verifyFail = Field(object, "verifyFail");
	if (config.verifyFail.isEmpty()) {
		config.verifyFail = u"kick"_q;
	}
	config.verifyNeedUsername = FieldBool(object, "verifyNeedUsername", false);
	config.verifyNeedPremium = FieldBool(object, "verifyNeedPremium", false);
	config.verifyBioNoLink = FieldBool(object, "verifyBioNoLink", false);
	config.verifyPrompt = Field(object, "verifyPrompt");
	config.verifyBanText = Field(object, "verifyBanText");
	config.verifyPendingText = Field(object, "verifyPendingText");
	config.welcomeEnabled = FieldBool(object, "welcomeEnabled", false);
	config.welcomeText = Field(object, "welcomeText");
	if (config.welcomeText.isEmpty()) {
		config.welcomeText = u"{用户名字} {用户名} {ID}"_q;
	}
	config.welcomeMedia = ReadMediaList(object.value(u"welcomeMedia"_q));
	config.welcomeButtons = ReadButtons(
		object.value(u"welcomeButtons"_q).toArray());
	config.welcomeDeleteAfter = Field(object, "welcomeDeleteAfter");
	if (config.welcomeDeleteAfter.isEmpty()) {
		config.welcomeDeleteAfter = u"off"_q;
	}
	config.welcomeDeleteMode = Field(object, "welcomeDeleteMode");
	if (config.welcomeDeleteMode.isEmpty()) {
		config.welcomeDeleteMode = u"none"_q;
	}
	config.keywords = ReadNamed(object.value(u"keywords"_q).toArray());
	config.filterMedia = FieldBool(object, "filterMedia", false);
	config.filterForward = FieldBool(object, "filterForward", false);
	config.filterFlood = FieldBool(object, "filterFlood", false);
	config.filterPenalty = Field(object, "filterPenalty");
	if (config.filterPenalty.isEmpty()) {
		config.filterPenalty = u"none"_q;
	}
	config.filterDelete = FieldBool(object, "filterDelete", true);
	config.filterAdminExempt = FieldBool(object, "filterAdminExempt", true);
	config.filterNotice = Field(object, "filterNotice");
	config.filterNoticeMedia = ReadMediaList(
		object.value(u"filterNoticeMedia"_q));
	config.blockLinks = FieldBool(object, "blockLinks", false);
	config.blockForwards = FieldBool(object, "blockForwards", false);
	config.blockMedia = FieldBool(object, "blockMedia", false);
	config.speechPrompt = Field(object, "speechPrompt");
	config.speechPromptMedia = ReadMediaList(
		object.value(u"speechPromptMedia"_q));
	for (const auto &value : object.value(u"schedules"_q).toArray()) {
		const auto row = value.toObject();
		config.schedules.push_back({
			.text = Field(row, "text"),
			.everyMinutes = FieldInt(row, "everyMinutes", 60),
			.nextAt = FieldLong(row, "nextAt"),
			.enabled = FieldBool(row, "enabled", true),
			.media = ReadMediaList(row.value(u"media"_q)),
		});
	}
	config.scheduleDraft = ReadMediaList(object.value(u"scheduleDraft"_q));
	config.coldEnabled = FieldBool(object, "coldEnabled", false);
	config.coldMinutes = FieldInt(object, "coldMinutes", 30);
	config.coldText = Field(object, "coldText");
	config.coldMedia = ReadMediaList(object.value(u"coldMedia"_q));
	config.rules = ReadNamed(object.value(u"rules"_q).toArray());
	config.pointsEnabled = FieldBool(object, "pointsEnabled", false);
	config.pointsPerMessage = FieldInt(object, "pointsPerMessage", 1);
	config.pointsCheckin = FieldInt(object, "pointsCheckin", 10);
	for (const auto &value : object.value(u"levels"_q).toArray()) {
		const auto row = value.toObject();
		config.levels.push_back({
			.name = Field(row, "name"),
			.minPoints = FieldInt(row, "minPoints", 0),
		});
	}
	for (const auto &value : object.value(u"members"_q).toArray()) {
		const auto row = value.toObject();
		config.members.push_back({
			.userId = FieldLong(row, "userId"),
			.name = Field(row, "name"),
			.points = FieldInt(row, "points", 0),
			.lastCheckin = FieldLong(row, "lastCheckin"),
		});
	}
	for (const auto &value : object.value(u"ledger"_q).toArray()) {
		const auto row = value.toObject();
		config.ledger.push_back({
			.userId = FieldLong(row, "userId"),
			.name = Field(row, "name"),
			.delta = FieldInt(row, "delta", 0),
			.reason = Field(row, "reason"),
			.at = FieldLong(row, "at"),
		});
	}
	config.archives = ReadNamed(object.value(u"archives"_q).toArray());
	config.archiveDraft = ReadMediaList(object.value(u"archiveDraft"_q));
	config.templates = ReadNamed(object.value(u"templates"_q).toArray());
	config.tags = ReadNamed(object.value(u"tags"_q).toArray());
	for (const auto &value : object.value(u"logs"_q).toArray()) {
		config.logs.push_back(value.toString());
	}
	config.topicGroup = Field(object, "topicGroup");
	config.pushChannel = Field(object, "pushChannel");
	config.twoWay = FieldBool(object, "twoWay", false);
	config.botRole = FieldInt(object, "botRole", 0);
	config.botUserId = FieldLong(object, "botUserId");
	config.roleToken[0] = Field(object, "roleToken0");
	config.roleToken[1] = Field(object, "roleToken1");
	config.roleToken[2] = Field(object, "roleToken2");
	config.dailyActivity = Field(object, "dailyActivity");
	config.hostedBotId = Field(object, "hostedBotId");
	config.hostedGroupId = Field(object, "hostedGroupId");
	config.hostedBotName = Field(object, "hostedBotName");
	config.hostedBotUsername = Field(object, "hostedBotUsername");
	config.hostedLinked = object.value(u"hostedLinked"_q).toBool();
	if (config.roleToken[0].isEmpty()) {
		config.roleToken[0] = config.token;
	}
	return config;
}

QJsonObject WriteConfig(const GroupConfig &config) {
	auto schedules = QJsonArray();
	for (const auto &row : config.schedules) {
		schedules.append(QJsonObject{
			{ u"text"_q, row.text },
			{ u"everyMinutes"_q, row.everyMinutes },
			{ u"nextAt"_q, double(row.nextAt) },
			{ u"enabled"_q, row.enabled },
			{ u"media"_q, WriteMediaList(row.media) },
		});
	}
	auto levels = QJsonArray();
	for (const auto &row : config.levels) {
		levels.append(QJsonObject{
			{ u"name"_q, row.name },
			{ u"minPoints"_q, row.minPoints },
		});
	}
	auto members = QJsonArray();
	for (const auto &row : config.members) {
		members.append(QJsonObject{
			{ u"userId"_q, double(row.userId) },
			{ u"name"_q, row.name },
			{ u"points"_q, row.points },
			{ u"lastCheckin"_q, double(row.lastCheckin) },
		});
	}
	auto ledger = QJsonArray();
	for (const auto &row : config.ledger) {
		ledger.append(QJsonObject{
			{ u"userId"_q, double(row.userId) },
			{ u"name"_q, row.name },
			{ u"delta"_q, row.delta },
			{ u"reason"_q, row.reason },
			{ u"at"_q, double(row.at) },
		});
	}
	auto logs = QJsonArray();
	for (const auto &line : config.logs) {
		logs.append(line);
	}
	return QJsonObject{
		{ u"chatId"_q, config.chatId },
		{ u"token"_q, config.token },
		{ u"botName"_q, config.botName },
		{ u"botUsername"_q, config.botUsername },
		{ u"bound"_q, config.bound },
		{ u"startText"_q, config.startText },
		{ u"startEnabled"_q, config.startEnabled },
		{ u"startMedia"_q, WriteMediaList(config.startMedia) },
		{ u"startButtons"_q, WriteButtons(config.startButtons) },
		{ u"autoReplies"_q, WriteNamed(config.autoReplies) },
		{ u"autoReplyDraft"_q, WriteMediaList(config.autoReplyDraft) },
		{ u"serviceChatId"_q, config.serviceChatId },
		{ u"serviceMedia"_q, WriteMediaList(config.serviceMedia) },
		{ u"broadcastText"_q, config.broadcastText },
		{ u"broadcastMedia"_q, WriteMediaList(config.broadcastMedia) },
		{ u"privateCommands"_q, WriteNamed(config.privateCommands) },
		{ u"groupCommands"_q, WriteNamed(config.groupCommands) },
		{ u"verifyEnabled"_q, config.verifyEnabled },
		{ u"verifyJoinRequest"_q, config.verifyJoinRequest },
		{ u"verifySeconds"_q, config.verifySeconds },
		{ u"verifyFail"_q, config.verifyFail },
		{ u"verifyNeedUsername"_q, config.verifyNeedUsername },
		{ u"verifyNeedPremium"_q, config.verifyNeedPremium },
		{ u"verifyBioNoLink"_q, config.verifyBioNoLink },
		{ u"verifyPrompt"_q, config.verifyPrompt },
		{ u"verifyBanText"_q, config.verifyBanText },
		{ u"verifyPendingText"_q, config.verifyPendingText },
		{ u"welcomeEnabled"_q, config.welcomeEnabled },
		{ u"welcomeText"_q, config.welcomeText },
		{ u"welcomeMedia"_q, WriteMediaList(config.welcomeMedia) },
		{ u"welcomeButtons"_q, WriteButtons(config.welcomeButtons) },
		{ u"welcomeDeleteAfter"_q, config.welcomeDeleteAfter },
		{ u"welcomeDeleteMode"_q, config.welcomeDeleteMode },
		{ u"keywords"_q, WriteNamed(config.keywords) },
		{ u"filterMedia"_q, config.filterMedia },
		{ u"filterForward"_q, config.filterForward },
		{ u"filterFlood"_q, config.filterFlood },
		{ u"filterPenalty"_q, config.filterPenalty },
		{ u"filterDelete"_q, config.filterDelete },
		{ u"filterAdminExempt"_q, config.filterAdminExempt },
		{ u"filterNotice"_q, config.filterNotice },
		{ u"filterNoticeMedia"_q, WriteMediaList(config.filterNoticeMedia) },
		{ u"blockLinks"_q, config.blockLinks },
		{ u"blockForwards"_q, config.blockForwards },
		{ u"blockMedia"_q, config.blockMedia },
		{ u"speechPrompt"_q, config.speechPrompt },
		{ u"speechPromptMedia"_q, WriteMediaList(config.speechPromptMedia) },
		{ u"schedules"_q, schedules },
		{ u"scheduleDraft"_q, WriteMediaList(config.scheduleDraft) },
		{ u"coldEnabled"_q, config.coldEnabled },
		{ u"coldMinutes"_q, config.coldMinutes },
		{ u"coldText"_q, config.coldText },
		{ u"coldMedia"_q, WriteMediaList(config.coldMedia) },
		{ u"rules"_q, WriteNamed(config.rules) },
		{ u"pointsEnabled"_q, config.pointsEnabled },
		{ u"pointsPerMessage"_q, config.pointsPerMessage },
		{ u"pointsCheckin"_q, config.pointsCheckin },
		{ u"levels"_q, levels },
		{ u"members"_q, members },
		{ u"ledger"_q, ledger },
		{ u"archives"_q, WriteNamed(config.archives) },
		{ u"archiveDraft"_q, WriteMediaList(config.archiveDraft) },
		{ u"templates"_q, WriteNamed(config.templates) },
		{ u"tags"_q, WriteNamed(config.tags) },
		{ u"logs"_q, logs },
		{ u"topicGroup"_q, config.topicGroup },
		{ u"pushChannel"_q, config.pushChannel },
		{ u"twoWay"_q, config.twoWay },
		{ u"botRole"_q, config.botRole },
		{ u"botUserId"_q, double(config.botUserId) },
		{ u"roleToken0"_q, config.roleToken[0] },
		{ u"roleToken1"_q, config.roleToken[1] },
		{ u"roleToken2"_q, config.roleToken[2] },
		{ u"dailyActivity"_q, config.dailyActivity },
		{ u"hostedBotId"_q, config.hostedBotId },
		{ u"hostedGroupId"_q, config.hostedGroupId },
		{ u"hostedBotName"_q, config.hostedBotName },
		{ u"hostedBotUsername"_q, config.hostedBotUsername },
		{ u"hostedLinked"_q, config.hostedLinked },
	};
}

} // namespace

QString BotChatId(not_null<PeerData*> peer) {
	if (peer->isChannel()) {
		const auto bare = qint64(peerToChannel(peer->id).bare);
		return u"-"_q + QString::number(qint64(1000000000000LL) + bare);
	} else if (peer->isChat()) {
		return u"-"_q + QString::number(qint64(peerToChat(peer->id).bare));
	}
	return QString::number(qint64(peerToUser(peer->id).bare));
}

uint64 PeerKey(not_null<PeerData*> peer) {
	return uint64(peer->id.value);
}

QString CopyIntoLibrary(const QString &sourcePath) {
	if (sourcePath.isEmpty() || !QFile::exists(sourcePath)) {
		return QString();
	}
	const auto dir = cWorkingDir() + u"mile/media/"_q;
	QDir().mkpath(dir);
	const auto name = QString::number(QDateTime::currentMSecsSinceEpoch())
		+ u"_"_q
		+ QFileInfo(sourcePath).fileName();
	const auto dest = dir + name;
	return QFile::copy(sourcePath, dest) ? dest : QString();
}

QString SaveImageToLibrary(const QImage &image, const QString &stem) {
	if (image.isNull()) {
		return QString();
	}
	const auto dir = cWorkingDir() + u"mile/media/"_q;
	QDir().mkpath(dir);
	const auto dest = dir
		+ QString::number(QDateTime::currentMSecsSinceEpoch())
		+ u"_"_q
		+ stem
		+ u".png"_q;
	return image.save(dest, "PNG") ? dest : QString();
}

QStringList LibraryFiles() {
	const auto dir = QDir(cWorkingDir() + u"mile/media/"_q);
	auto names = dir.entryList(QDir::Files, QDir::Time);
	auto result = QStringList();
	for (const auto &name : names) {
		result.push_back(dir.absoluteFilePath(name));
	}
	return result;
}

namespace {

constexpr auto kMaxDropBytes = 80 * 1024 * 1024;

[[nodiscard]] QString WindowsMime(const QString &name) {
	return u"application/x-qt-windows-mime;value=\"%1\""_q.arg(name);
}

[[nodiscard]] QString FromUtf16Bytes(const QByteArray &bytes) {
	if (bytes.size() < 2) {
		return {};
	}
	auto text = QString::fromUtf16(
		reinterpret_cast<const char16_t*>(bytes.constData()),
		bytes.size() / 2);
	const auto end = text.indexOf(QChar(0));
	if (end >= 0) {
		text.truncate(end);
	}
	return text.trimmed();
}

[[nodiscard]] bool IsMediaName(const QString &name) {
	const auto suffix = QFileInfo(name).suffix().toLower();
	return suffix == u"jpg"_q
		|| suffix == u"jpeg"_q
		|| suffix == u"png"_q
		|| suffix == u"gif"_q
		|| suffix == u"webp"_q
		|| suffix == u"bmp"_q
		|| suffix == u"mp4"_q
		|| suffix == u"mov"_q
		|| suffix == u"webm"_q
		|| suffix == u"mkv"_q
		|| suffix == u"avi"_q;
}

[[nodiscard]] QString SniffExtension(const QByteArray &bytes) {
	if (bytes.size() >= 3
		&& bytes.startsWith("\xFF\xD8\xFF")) {
		return u"jpg"_q;
	}
	if (bytes.size() >= 8
		&& bytes.startsWith("\x89PNG\r\n\x1A\n")) {
		return u"png"_q;
	}
	if (bytes.size() >= 6 && bytes.startsWith("GIF8")) {
		return u"gif"_q;
	}
	if (bytes.size() >= 12
		&& bytes.startsWith("RIFF")
		&& bytes.mid(8, 4) == "WEBP") {
		return u"webp"_q;
	}
	if (bytes.size() >= 2 && bytes.startsWith("BM")) {
		return u"bmp"_q;
	}
	if (bytes.size() >= 12 && bytes.mid(4, 4) == "ftyp") {
		return u"mp4"_q;
	}
	if (bytes.size() >= 4 && bytes.startsWith("\x1A\x45\xDF\xA3")) {
		return u"webm"_q;
	}
	if (bytes.size() >= 12
		&& bytes.startsWith("RIFF")
		&& bytes.mid(8, 4) == "AVI ") {
		return u"avi"_q;
	}
	return {};
}

[[nodiscard]] QString LibraryDir() {
	return cWorkingDir() + u"mile/media/"_q;
}

[[nodiscard]] QString WriteLibraryFile(
		const QByteArray &bytes,
		QString name) {
	if (bytes.size() < 8 || bytes.size() > kMaxDropBytes) {
		return {};
	}
	const auto sniffed = SniffExtension(bytes.left(32));
	const auto suffix = QFileInfo(name).suffix().toLower();
	if (sniffed.isEmpty() && !IsMediaName(name)) {
		return {};
	}
	if (!sniffed.isEmpty()
		&& (suffix.isEmpty()
			|| suffix == u"dat"_q
			|| suffix == u"bin"_q
			|| suffix == u"tmp"_q)) {
		auto base = QFileInfo(name).completeBaseName();
		if (base.isEmpty() || base == u"."_q) {
			base = u"drop"_q;
		}
		name = base + u"."_q + sniffed;
	}
	QDir().mkpath(LibraryDir());
	const auto dest = LibraryDir()
		+ QString::number(QDateTime::currentMSecsSinceEpoch())
		+ u"_"_q
		+ QFileInfo(name).fileName();
	QFile file(dest);
	if (!file.open(QIODevice::WriteOnly)) {
		return {};
	}
	if (file.write(bytes) != bytes.size()) {
		file.remove();
		return {};
	}
	return dest;
}

[[nodiscard]] QString DescriptorName(const QByteArray &raw, bool wide) {
	constexpr auto kName = 4 + 72;
	if (raw.size() < kName + (wide ? 4 : 2)) {
		return {};
	}
	if (wide) {
		return FromUtf16Bytes(raw.mid(kName));
	}
	auto name = QString::fromLocal8Bit(raw.constData() + kName);
	const auto end = name.indexOf(QChar(0));
	if (end >= 0) {
		name.truncate(end);
	}
	return name.trimmed();
}

[[nodiscard]] QByteArray FileContentsBytes(const QMimeData *data) {
	const auto base = WindowsMime(u"FileContents"_q);
	for (const auto &format : data->formats()) {
		if (format == base || format.startsWith(base)) {
			const auto bytes = data->data(format);
			if (!bytes.isEmpty()) {
				return bytes;
			}
		}
	}
	return {};
}

[[nodiscard]] QString FirstMediaPath(const QList<QUrl> &urls) {
	auto fallback = QString();
	for (const auto &url : urls) {
		if (!url.isLocalFile()) {
			continue;
		}
		const auto path = url.toLocalFile();
		if (!QFile::exists(path)) {
			continue;
		}
		if (IsMediaName(path)) {
			return path;
		}
		QFile file(path);
		if (fallback.isEmpty()
			&& file.open(QIODevice::ReadOnly)
			&& !SniffExtension(file.read(32)).isEmpty()) {
			fallback = path;
		}
	}
	return fallback;
}

[[nodiscard]] QString HtmlFilePath(const QString &html) {
	const auto match = QRegularExpression(
		u"file://[^\\\"'\\s>]+"_q).match(html);
	if (!match.hasMatch()) {
		return {};
	}
	const auto path = QUrl(match.captured(0)).toLocalFile();
	return QFile::exists(path) ? path : QString();
}

} // namespace

bool IsVideoMediaName(const QString &name) {
	const auto suffix = QFileInfo(name).suffix().toLower();
	return suffix == u"gif"_q
		|| suffix == u"mp4"_q
		|| suffix == u"mov"_q
		|| suffix == u"webm"_q
		|| suffix == u"mkv"_q
		|| suffix == u"avi"_q;
}

void SetMediaFile(MediaRef *ref, const QString &path, bool copyIntoLibrary) {
	if (!ref || path.isEmpty() || !QFile::exists(path)) {
		return;
	}
	const auto stored = copyIntoLibrary ? CopyIntoLibrary(path) : path;
	if (stored.isEmpty()) {
		return;
	}
	ref->path = stored;
	ref->name = QFileInfo(stored).fileName();
	ref->video = IsVideoMediaName(stored);
	if (!ref->video) {
		const auto size = QImageReader(stored).size();
		ref->width = std::max(0, size.width());
		ref->height = std::max(0, size.height());
	}
}

bool ExternalDropPossible(const QMimeData *data) {
	if (!data) {
		return false;
	}
	if (data->hasUrls() || data->hasImage()) {
		return true;
	}
	if (data->hasHtml() && data->html().contains(u"file://"_q)) {
		return true;
	}
	for (const auto &format : data->formats()) {
		if (format.contains(u"FileName"_q)
			|| format.contains(u"FileGroupDescriptor"_q)
			|| format.contains(u"FileContents"_q)
			|| format.contains(u"UniformResourceLocator"_q)
			|| format.startsWith(u"image/"_q)
			|| format.startsWith(u"video/"_q)) {
			return true;
		}
	}
	return false;
}

bool TakeExternalDrop(const QMimeData *data, MediaRef *ref) {
	if (!data || !ref) {
		return false;
	}
	const auto fromPath = [&](const QString &path) {
		if (path.isEmpty()) {
			return false;
		}
		QFile file(path);
		if (!file.open(QIODevice::ReadOnly)) {
			return false;
		}
		const auto sniffed = SniffExtension(file.read(32));
		if (!IsMediaName(path) && sniffed.isEmpty()) {
			return false;
		}
		SetMediaFile(ref, path, true);
		if (!sniffed.isEmpty()
			&& !IsMediaName(ref->name)
			&& !ref->path.isEmpty()) {
			const auto renamed = ref->path + u"."_q + sniffed;
			if (QFile::rename(ref->path, renamed)) {
				ref->path = renamed;
				ref->name = QFileInfo(renamed).fileName();
				ref->video = IsVideoMediaName(renamed);
			}
		}
		return !ref->path.isEmpty();
	};
	if (const auto path = FirstMediaPath(data->urls()); fromPath(path)) {
		return true;
	}
	for (const auto &format : {
		WindowsMime(u"FileNameW"_q),
		WindowsMime(u"FileName"_q),
	}) {
		if (!data->hasFormat(format)) {
			continue;
		}
		const auto raw = data->data(format);
		const auto path = format.endsWith(u"W\""_q)
			? FromUtf16Bytes(raw)
			: QString::fromLocal8Bit(raw).trimmed();
		if (fromPath(path)) {
			return true;
		}
	}
	const auto wide = data->hasFormat(WindowsMime(u"FileGroupDescriptorW"_q));
	const auto ansi = data->hasFormat(WindowsMime(u"FileGroupDescriptor"_q));
	if (wide || ansi) {
		const auto raw = data->data(wide
			? WindowsMime(u"FileGroupDescriptorW"_q)
			: WindowsMime(u"FileGroupDescriptor"_q));
		const auto saved = WriteLibraryFile(
			FileContentsBytes(data),
			DescriptorName(raw, wide));
		if (!saved.isEmpty()) {
			SetMediaFile(ref, saved, false);
			return true;
		}
	} else if (const auto saved = WriteLibraryFile(FileContentsBytes(data), u"drop.bin"_q);
		!saved.isEmpty()) {
		SetMediaFile(ref, saved, false);
		return true;
	}
	for (const auto &format : {
		u"image/jpeg"_q,
		u"image/png"_q,
		u"image/gif"_q,
		u"image/webp"_q,
		u"image/bmp"_q,
		u"video/mp4"_q,
		u"video/webm"_q,
	}) {
		if (!data->hasFormat(format)) {
			continue;
		}
		const auto saved = WriteLibraryFile(data->data(format), u"drop."_q + format.section(u'/' , 1));
		if (!saved.isEmpty()) {
			SetMediaFile(ref, saved, false);
			return true;
		}
	}
	if (data->hasHtml()) {
		if (fromPath(HtmlFilePath(data->html()))) {
			return true;
		}
	}
	if (data->hasFormat(WindowsMime(u"UniformResourceLocatorW"_q))) {
		const auto url = QUrl(FromUtf16Bytes(
			data->data(WindowsMime(u"UniformResourceLocatorW"_q))));
		if (url.isLocalFile() && fromPath(url.toLocalFile())) {
			return true;
		}
	}
	if (data->hasImage()) {
		const auto image = qvariant_cast<QImage>(data->imageData());
		const auto saved = SaveImageToLibrary(image, u"drop"_q);
		if (!saved.isEmpty()) {
			SetMediaFile(ref, saved, false);
			return true;
		}
	}
	return false;
}

int AppendDroppedMedia(const QMimeData *data, std::vector<MediaRef> *files) {
	if (!data || !files) {
		return 0;
	}
	const auto before = int(files->size());
	const auto pushPath = [&](const QString &path) {
		if (path.isEmpty() || !QFile::exists(path)) {
			return;
		}
		QFile file(path);
		if (!file.open(QIODevice::ReadOnly)) {
			return;
		}
		const auto sniffed = SniffExtension(file.read(32));
		if (!IsMediaName(path) && sniffed.isEmpty()) {
			return;
		}
		auto ref = MediaRef();
		SetMediaFile(&ref, path, true);
		if (!sniffed.isEmpty()
			&& !IsMediaName(ref.name)
			&& !ref.path.isEmpty()) {
			const auto renamed = ref.path + u"."_q + sniffed;
			if (QFile::rename(ref.path, renamed)) {
				ref.path = renamed;
				ref.name = QFileInfo(renamed).fileName();
				ref.video = IsVideoMediaName(renamed);
			}
		}
		if (!ref.path.isEmpty()) {
			files->push_back(std::move(ref));
		}
	};
	auto sawFile = false;
	for (const auto &url : data->urls()) {
		if (!url.isLocalFile()) {
			continue;
		}
		sawFile = true;
		pushPath(url.toLocalFile());
	}
	if (sawFile) {
		return int(files->size()) - before;
	}
	auto one = MediaRef();
	if (TakeExternalDrop(data, &one) && !one.path.isEmpty()) {
		files->push_back(std::move(one));
	}
	return int(files->size()) - before;
}

bool HasMedia(const std::vector<MediaRef> &files) {
	for (const auto &file : files) {
		if (!file.path.isEmpty()) {
			return true;
		}
	}
	return false;
}

QString MediaLabel(const std::vector<MediaRef> &files) {
	if (files.empty()) {
		return {};
	}
	if (files.size() == 1) {
		return files.front().name;
	}
	return QString::number(int(files.size())) + u" 个文件"_q;
}

Store &Store::Get(not_null<Main::Session*> session) {
	return Get(uint64(session->userId().bare));
}

Store &Store::Get(uint64 accountId) {
	static auto stores = std::map<uint64, std::unique_ptr<Store>>();
	auto &store = stores[accountId];
	if (!store) {
		store = std::unique_ptr<Store>(new Store(accountId));
	}
	return *store;
}

Store::Store(uint64 accountId)
: _accountId(accountId) {
	load();
}

uint64 Store::accountId() const {
	return _accountId;
}

QString Store::path() const {
	return cWorkingDir()
		+ u"mile/"_q
		+ QString::number(_accountId)
		+ u".json"_q;
}

void Store::load() {
	QFile file(path());
	if (!file.open(QIODevice::ReadOnly)) {
		return;
	}
	const auto root = QJsonDocument::fromJson(file.readAll()).object();
	const auto groups = root.value(u"groups"_q).toObject();
	_groups.clear();
	for (auto i = groups.begin(); i != groups.end(); ++i) {
		_groups.push_back(ReadConfig(
			i.key().toULongLong(),
			i.value().toObject()));
	}
	const auto backendObj = root.value(u"backend"_q).toObject();
	_backend = BackendConfig();
	if (!backendObj.isEmpty()) {
		_backend.linked = backendObj.value(u"linked"_q).toBool();
		const auto url = backendObj.value(u"baseUrl"_q).toString().trimmed();
		if (!url.isEmpty()) {
			_backend.baseUrl = url;
		}
		_backend.sessionCookie = backendObj.value(u"sessionCookie"_q).toString();
		_backend.csrfToken = backendObj.value(u"csrfToken"_q).toString();
		_backend.adminName = backendObj.value(u"adminName"_q).toString();
		_backend.adminRole = backendObj.value(u"adminRole"_q).toString();
		_backend.adminTelegramId = qint64(backendObj.value(u"adminTelegramId"_q).toDouble());
		_backend.manualKey = backendObj.value(u"manualKey"_q).toString();
		for (const auto &v : backendObj.value(u"bots"_q).toArray()) {
			const auto o = v.toObject();
			BackendBot b;
			b.id = o.value(u"id"_q).toString();
			b.name = o.value(u"name"_q).toString();
			b.username = o.value(u"username"_q).toString();
			b.status = o.value(u"status"_q).toString();
			b.isMain = o.value(u"isMain"_q).toBool();
			b.groupCount = o.value(u"groupCount"_q).toInt();
			b.token = o.value(u"token"_q).toString();
			b.botUserId = qint64(o.value(u"botUserId"_q).toDouble());
			if (!b.id.isEmpty() || !b.token.isEmpty()) {
				_backend.bots.push_back(std::move(b));
			}
		}
		for (const auto &v : backendObj.value(u"groups"_q).toArray()) {
			const auto o = v.toObject();
			BackendGroup g;
			g.id = o.value(u"id"_q).toString();
			g.chatId = o.value(u"chatId"_q).toString();
			g.title = o.value(u"title"_q).toString();
			g.botId = o.value(u"botId"_q).toString();
			g.botName = o.value(u"botName"_q).toString();
			g.botUsername = o.value(u"botUsername"_q).toString();
			if (!g.id.isEmpty() || !g.chatId.isEmpty()) {
				_backend.groups.push_back(std::move(g));
			}
		}
	}
	_savedBots.clear();
	for (const auto &v : root.value(u"savedBots"_q).toArray()) {
		const auto o = v.toObject();
		const auto tok = o.value(u"token"_q).toString().trimmed();
		if (!tok.isEmpty()) {
			_savedBots.push_back(SendAsBot{
				.token = tok,
				.name = o.value(u"name"_q).toString().trimmed(),
				.username = o.value(u"username"_q).toString().trimmed(),
				.botUserId = qint64(o.value(u"botUserId"_q).toDouble()),
			});
		}
	}
	_sendAsBots.clear();
	const auto sendAsObj = root.value(u"sendAsBots"_q).toObject();
	for (auto i = sendAsObj.begin(); i != sendAsObj.end(); ++i) {
		const auto k = i.key().toULongLong();
		const auto tok = i.value().toString().trimmed();
		if (k && !tok.isEmpty()) {
			_sendAsBots[k] = tok;
		}
	}
	_sendAsGroupTitles.clear();
	const auto titlesObj = root.value(u"sendAsGroupTitles"_q).toObject();
	for (auto i = titlesObj.begin(); i != titlesObj.end(); ++i) {
		const auto k = i.key().toULongLong();
		const auto title = i.value().toString().trimmed();
		if (k && !title.isEmpty()) {
			_sendAsGroupTitles[k] = title;
		}
	}
	rebuildSavedBotUserIds();
}

void Store::save() const {
	const auto filePath = path();
	QDir().mkpath(QFileInfo(filePath).absolutePath());
	auto groups = QJsonObject();
	for (const auto &config : _groups) {
		groups.insert(QString::number(config.peerKey), WriteConfig(config));
	}
	auto botsArr = QJsonArray();
	for (const auto &b : _backend.bots) {
		botsArr.append(QJsonObject{
			{ u"id"_q, b.id },
			{ u"name"_q, b.name },
			{ u"username"_q, b.username },
			{ u"status"_q, b.status },
			{ u"isMain"_q, b.isMain },
			{ u"groupCount"_q, b.groupCount },
			{ u"token"_q, b.token },
			{ u"botUserId"_q, double(b.botUserId) },
		});
	}
	auto bgArr = QJsonArray();
	for (const auto &g : _backend.groups) {
		bgArr.append(QJsonObject{
			{ u"id"_q, g.id },
			{ u"chatId"_q, g.chatId },
			{ u"title"_q, g.title },
			{ u"botId"_q, g.botId },
			{ u"botName"_q, g.botName },
			{ u"botUsername"_q, g.botUsername },
		});
	}
	const auto backendObj = QJsonObject{
		{ u"linked"_q, _backend.linked },
		{ u"baseUrl"_q, _backend.baseUrl },
		{ u"sessionCookie"_q, _backend.sessionCookie },
		{ u"csrfToken"_q, _backend.csrfToken },
		{ u"adminName"_q, _backend.adminName },
		{ u"adminRole"_q, _backend.adminRole },
		{ u"adminTelegramId"_q, double(_backend.adminTelegramId) },
		{ u"manualKey"_q, _backend.manualKey },
		{ u"bots"_q, botsArr },
		{ u"groups"_q, bgArr },
	};
	auto savedBotsArr = QJsonArray();
	for (const auto &b : _savedBots) {
		if (!b.token.trimmed().isEmpty()) {
			savedBotsArr.append(QJsonObject{
				{ u"token"_q, b.token.trimmed() },
				{ u"name"_q, b.name },
				{ u"username"_q, b.username },
				{ u"botUserId"_q, double(b.botUserId) },
			});
		}
	}
	auto sendAsObj = QJsonObject();
	for (const auto &[k, v] : _sendAsBots) {
		if (!v.isEmpty()) {
			sendAsObj.insert(QString::number(k), v);
		}
	}
	auto titlesObj = QJsonObject();
	for (const auto &[k, v] : _sendAsGroupTitles) {
		if (!v.isEmpty()) {
			titlesObj.insert(QString::number(k), v);
		}
	}
	QFile file(filePath);
	if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		return;
	}
	file.write(QJsonDocument(QJsonObject{
		{ u"groups"_q, groups },
		{ u"backend"_q, backendObj },
		{ u"savedBots"_q, savedBotsArr },
		{ u"sendAsBots"_q, sendAsObj },
		{ u"sendAsGroupTitles"_q, titlesObj },
	}).toJson(QJsonDocument::Compact));
}

GroupConfig Store::config(uint64 peerKey) const {
	for (const auto &config : _groups) {
		if (config.peerKey == peerKey) {
			return config;
		}
	}
	auto created = GroupConfig();
	created.peerKey = peerKey;
	created.verifyFail = u"kick"_q;
	created.verifySeconds = 180;
	created.welcomeText = u"{用户名字} {用户名} {ID}"_q;
	created.welcomeDeleteAfter = u"off"_q;
	created.welcomeDeleteMode = u"none"_q;
	created.filterPenalty = u"none"_q;
	created.filterDelete = true;
	created.filterAdminExempt = true;
	created.coldMinutes = 30;
	created.pointsPerMessage = 1;
	created.pointsCheckin = 10;
	return created;
}

void Store::write(uint64 peerKey, const GroupConfig &config) {
	auto stored = config;
	stored.peerKey = peerKey;
	if (stored.logs.size() > 200) {
		stored.logs.erase(
			stored.logs.begin(),
			stored.logs.end() - 200);
	}
	if (stored.ledger.size() > 200) {
		stored.ledger.erase(
			stored.ledger.begin(),
			stored.ledger.end() - 200);
	}
	for (auto &group : _groups) {
		if (group.peerKey == peerKey) {
			group = std::move(stored);
			rebuildSavedBotUserIds();
			save();
			return;
		}
	}
	_groups.push_back(std::move(stored));
	rebuildSavedBotUserIds();
	save();
}

void Store::addLog(uint64 peerKey, const QString &text) {
	auto config = this->config(peerKey);
	const auto stamp = QDateTime::currentDateTime().toString(
		u"MM-dd HH:mm"_q);
	config.logs.push_back(stamp + u"  "_q + text);
	write(peerKey, config);
}

void Store::noteDay(uint64 peerKey, int messages, int joins, int leaves) {
	auto config = this->config(peerKey);
	const auto today = QDate::currentDate().toString(u"MM-dd"_q);
	auto rows = QStringList();
	auto found = false;
	for (const auto &part : config.dailyActivity.split(';', Qt::SkipEmptyParts)) {
		auto bits = part.split(':');
		if (bits.size() < 4) {
			continue;
		}
		if (bits[0] != today) {
			rows.push_back(part);
			continue;
		}
		bits[1] = QString::number(bits[1].toInt() + messages);
		bits[2] = QString::number(bits[2].toInt() + joins);
		bits[3] = QString::number(bits[3].toInt() + leaves);
		rows.push_back(bits.join(':'));
		found = true;
	}
	if (!found) {
		rows.push_back(today
			+ u":"_q + QString::number(messages)
			+ u":"_q + QString::number(joins)
			+ u":"_q + QString::number(leaves));
	}
	while (rows.size() > 14) {
		rows.removeFirst();
	}
	config.dailyActivity = rows.join(';');
	write(peerKey, config);
}

std::vector<GroupConfig> Store::bound() const {
	auto result = std::vector<GroupConfig>();
	for (const auto &config : _groups) {
		if (config.bound && !config.token.isEmpty()) {
			result.push_back(config);
		}
	}
	return result;
}

BackendConfig Store::backend() const {
	return _backend;
}

void Store::setBackend(const BackendConfig &backend) {
	_backend = backend;
	rebuildSavedBotUserIds();
	save();
	_sendAsBotChanges.fire(0);
}

std::vector<SendAsBot> Store::availableBotsForSendAs(uint64 peerKey) const {
	auto result = std::vector<SendAsBot>();
	const auto addBot = [&](const QString &token, const QString &name, const QString &username, qint64 botUserId) {
		const auto clean = token.trimmed();
		if (clean.isEmpty()) {
			return;
		}
		for (const auto &existing : result) {
			if (existing.token == clean) {
				return;
			}
		}
		auto label = name.trimmed();
		if (label.isEmpty()) {
			label = username.isEmpty() ? u"机器人"_q : (u"@"_q + username);
		}
		result.push_back(SendAsBot{
			.token = clean,
			.name = label,
			.username = username.trimmed(),
			.botUserId = botUserId,
		});
	};
	for (const auto &b : _savedBots) {
		addBot(b.token, b.name, b.username, b.botUserId);
	}
	for (const auto &config : _groups) {
		if (config.peerKey == peerKey) {
			addBot(config.token, config.botName, config.botUsername, config.botUserId);
			for (int i = 0; i < 3; ++i) {
				addBot(config.roleToken[i], config.botName, config.botUsername, config.botUserId);
			}
			break;
		}
	}
	for (const auto &b : _backend.bots) {
		addBot(b.token, b.name, b.username, b.botUserId);
	}
	for (const auto &config : _groups) {
		if (config.peerKey != peerKey) {
			addBot(config.token, config.botName, config.botUsername, config.botUserId);
		}
	}
	return result;
}

void Store::addSavedBot(const SendAsBot &bot) {
	const auto clean = bot.token.trimmed();
	if (clean.isEmpty()) {
		return;
	}
	auto item = bot;
	item.token = clean;
	item.name = item.name.trimmed();
	item.username = item.username.trimmed();
	if (item.name.isEmpty()) {
		item.name = item.username.isEmpty() ? u"机器人"_q : (u"@"_q + item.username);
	}
	auto updated = false;
	for (auto &existing : _savedBots) {
		if (existing.token == clean) {
			existing = item;
			updated = true;
			break;
		}
	}
	if (!updated) {
		_savedBots.push_back(item);
	}
	rebuildSavedBotUserIds();
	save();
	ensureBotAvatar(item);
	_sendAsBotChanges.fire(0);
}

void Store::removeSavedBot(const QString &token) {
	const auto clean = token.trimmed();
	if (clean.isEmpty()) {
		return;
	}
	_savedBots.erase(
		std::remove_if(
			_savedBots.begin(),
			_savedBots.end(),
			[&](const SendAsBot &b) { return b.token.trimmed() == clean; }),
		_savedBots.end());
	for (auto i = _sendAsBots.begin(); i != _sendAsBots.end();) {
		if (i->second == clean) {
			i = _sendAsBots.erase(i);
		} else {
			++i;
		}
	}
	for (auto &g : _groups) {
		if (g.token.trimmed() == clean) {
			g.token.clear();
			g.bound = false;
		}
		for (int idx = 0; idx < 3; ++idx) {
			if (g.roleToken[idx].trimmed() == clean) {
				g.roleToken[idx].clear();
			}
		}
	}
	for (auto &b : _backend.bots) {
		if (b.token.trimmed() == clean) {
			b.token.clear();
		}
	}
	rebuildSavedBotUserIds();
	save();
	_sendAsBotChanges.fire(0);
}

QString Store::boundGroupTitleForBot(const QString &token, uint64 excludePeerKey) const {
	const auto clean = token.trimmed();
	if (clean.isEmpty()) {
		return {};
	}
	for (const auto &[k, tok] : _sendAsBots) {
		if (k != excludePeerKey && tok == clean) {
			const auto it = _sendAsGroupTitles.find(k);
			if (it != _sendAsGroupTitles.end() && !it->second.isEmpty()) {
				return it->second;
			}
			return u"其他群"_q;
		}
	}
	return {};
}

void Store::setSelectedSendAsBot(uint64 peerKey, const QString &token, const QString &groupTitle) {
	const auto clean = token.trimmed();
	if (clean.isEmpty()) {
		_sendAsBots.erase(peerKey);
	} else {
		_sendAsBots[peerKey] = clean;
		if (!groupTitle.trimmed().isEmpty()) {
			_sendAsGroupTitles[peerKey] = groupTitle.trimmed();
		}
	}
	save();
	_sendAsBotChanges.fire_copy(peerKey);
}

QString Store::selectedSendAsBotToken(uint64 peerKey) const {
	const auto i = _sendAsBots.find(peerKey);
	return (i != _sendAsBots.end()) ? i->second : QString();
}

std::optional<SendAsBot> Store::selectedSendAsBot(uint64 peerKey) const {
	const auto tok = selectedSendAsBotToken(peerKey);
	if (tok.isEmpty()) {
		return std::nullopt;
	}
	for (const auto &b : availableBotsForSendAs(peerKey)) {
		if (b.token == tok) {
			return b;
		}
	}
	return std::nullopt;
}

rpl::producer<uint64> Store::sendAsBotChanges() const {
	return _sendAsBotChanges.events();
}

qint64 ExtractBotUserId(const QString &token, qint64 knownId) {
	if (knownId > 0) {
		return knownId;
	}
	const auto clean = token.trimmed();
	const auto colon = clean.indexOf(QLatin1Char(':'));
	if (colon > 0) {
		auto ok = false;
		const auto parsed = clean.left(colon).toLongLong(&ok);
		if (ok && parsed > 0) {
			return parsed;
		}
	}
	return 0;
}

void Store::rebuildSavedBotUserIds() {
	_savedBotUserIds.clear();
	const auto addId = [&](const QString &token, qint64 knownId) {
		if (const auto id = ExtractBotUserId(token, knownId); id > 0) {
			_savedBotUserIds.insert(uint64(id));
		}
	};
	for (const auto &b : _savedBots) {
		addId(b.token, b.botUserId);
	}
	for (const auto &b : _backend.bots) {
		addId(b.token, b.botUserId);
	}
	for (const auto &g : _groups) {
		addId(g.token, g.botUserId);
		for (int i = 0; i < 3; ++i) {
			addId(g.roleToken[i], 0);
		}
	}
}

bool Store::isSavedBotUserId(uint64 bareUserId) const {
	return (bareUserId > 0) && _savedBotUserIds.contains(bareUserId);
}

QImage Store::botAvatar(qint64 botUserId, int sizePx) const {
	if (botUserId <= 0 || sizePx <= 0) {
		return {};
	}
	QImage source;
	if (const auto it = _botAvatars.find(botUserId); it != _botAvatars.end()) {
		source = it->second;
	} else {
		const auto cachePath = cWorkingDir()
			+ u"tdata/mile_bot_avatars/"_q
			+ QString::number(botUserId)
			+ u".jpg"_q;
		if (QFile::exists(cachePath)) {
			QImage loaded(cachePath);
			if (!loaded.isNull()) {
				_botAvatars[botUserId] = loaded;
				source = loaded;
			}
		}
	}
	if (source.isNull()) {
		return {};
	}
	const auto scaled = source.scaled(
		sizePx,
		sizePx,
		Qt::KeepAspectRatioByExpanding,
		Qt::SmoothTransformation);
	const auto cropX = std::max(0, (scaled.width() - sizePx) / 2);
	const auto cropY = std::max(0, (scaled.height() - sizePx) / 2);
	const auto square = scaled.copy(cropX, cropY, sizePx, sizePx);
	QImage out(sizePx, sizePx, QImage::Format_ARGB32_Premultiplied);
	out.fill(Qt::transparent);
	QPainter p(&out);
	p.setRenderHint(QPainter::Antialiasing, true);
	QPainterPath clip;
	clip.addEllipse(0, 0, sizePx, sizePx);
	p.setClipPath(clip);
	p.drawImage(0, 0, square);
	return out;
}

void Store::ensureBotAvatar(const SendAsBot &bot) {
	const auto botId = ExtractBotUserId(bot.token, bot.botUserId);
	const auto cleanToken = bot.token.trimmed();
	if (botId <= 0 || cleanToken.isEmpty()) {
		return;
	}
	if (_botAvatars.find(botId) != _botAvatars.end()) {
		return;
	}
	const auto cachePath = cWorkingDir()
		+ u"tdata/mile_bot_avatars/"_q
		+ QString::number(botId)
		+ u".jpg"_q;
	if (QFile::exists(cachePath)) {
		QImage loaded(cachePath);
		if (!loaded.isNull()) {
			_botAvatars[botId] = std::move(loaded);
			return;
		}
	}
	if (_botAvatarFetching.contains(botId) || _botAvatarChecked.contains(botId)) {
		return;
	}
	_botAvatarFetching.insert(botId);
	const auto accountId = _accountId;
	Runtime::FetchBotAvatar(cleanToken, botId, [=](QImage image) {
		Store::Get(accountId).onBotAvatarDownloaded(botId, std::move(image));
	});
}

void Store::onBotAvatarDownloaded(qint64 botUserId, QImage image) {
	_botAvatarFetching.erase(botUserId);
	_botAvatarChecked.insert(botUserId);
	if (image.isNull()) {
		return;
	}
	const auto dirPath = cWorkingDir() + u"tdata/mile_bot_avatars"_q;
	QDir().mkpath(dirPath);
	const auto cachePath = dirPath
		+ u"/"_q
		+ QString::number(botUserId)
		+ u".jpg"_q;
	image.save(cachePath, "JPEG", 90);
	_botAvatars[botUserId] = std::move(image);
	_botAvatarChanges.fire_copy(botUserId);
	_sendAsBotChanges.fire(0);
}

rpl::producer<qint64> Store::botAvatarChanges() const {
	return _botAvatarChanges.events();
}

} // namespace Mile
