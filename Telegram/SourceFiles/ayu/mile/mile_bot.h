// This file is part of AyuGram Desktop.
#pragma once

#include <QtCore/QJsonObject>
#include <QtCore/QString>

#include "ayu/mile/mile_store.h"

#include <functional>

namespace Main {
class Session;
} // namespace Main

namespace Mile {

class Runtime {
public:
	static void Start(not_null<Main::Session*> session);
	static void Sync(uint64 accountId);
	static void Call(
		const QString &token,
		const QString &method,
		const QJsonObject &args,
		std::function<void(QJsonObject, QString)> done);
	static void Send(
		const QString &token,
		const QString &chatId,
		const QString &text,
		const std::vector<MediaRef> &media,
		std::function<void(QString)> done);
	static void SendMessage(
		const QString &token,
		const QString &chatId,
		const QString &text,
		int replyToMessageId,
		std::function<void(QString)> done);
	static void SendFile(
		const QString &token,
		const QString &chatId,
		const QString &filePath,
		const QString &method,
		const QString &fieldName,
		const QString &caption,
		int replyToMessageId,
		std::function<void(QString)> done);
	static void FetchBotAvatar(
		const QString &token,
		qint64 botUserId,
		std::function<void(QImage)> done);

};

class BackendClient {
public:
	static void StartTelegramLoginPush(
		const QString &baseUrl,
		std::function<void(QString challengeCookie, QString csrf, bool alreadySent, QString error)> done);
	static void PollTelegramLoginStatus(
		const QString &baseUrl,
		const QString &challengeCookie,
		const QString &loginCsrf,
		std::function<void(QString status, QString error)> done);
	static void RedeemTelegramLogin(
		const QString &baseUrl,
		const QString &challengeCookie,
		const QString &loginCsrf,
		std::function<void(QString sessionCookie, QString csrfToken, QJsonObject admin, QString error)> done);
	static void LoginWithPassword(
		const QString &baseUrl,
		const QString &email,
		const QString &password,
		std::function<void(QString sessionCookie, QString csrfToken, QJsonObject admin, QString error)> done);
	static void VerifySession(
		const QString &baseUrl,
		const QString &sessionCookie,
		std::function<void(QString csrfToken, QJsonObject admin, QString error)> done);
	static void FetchBotsAndGroups(
		const QString &baseUrl,
		const QString &sessionCookie,
		const QString &csrfToken,
		std::function<void(std::vector<BackendBot> bots, std::vector<BackendGroup> groups, QString error)> done);
	static void CreateCloneBot(
		const QString &baseUrl,
		const QString &sessionCookie,
		const QString &csrfToken,
		const QString &name,
		const QString &token,
		std::function<void(QString botId, QString error)> done);
	static void DisableCloneBot(
		const QString &baseUrl,
		const QString &sessionCookie,
		const QString &csrfToken,
		const QString &botId,
		std::function<void(QString error)> done);
	static void BindGroupBot(
		const QString &baseUrl,
		const QString &sessionCookie,
		const QString &csrfToken,
		const QString &groupId,
		const QString &chatId,
		const QString &title,
		const QString &botId,
		std::function<void(QString groupIdOut, QString error)> done);

};

} // namespace Mile
