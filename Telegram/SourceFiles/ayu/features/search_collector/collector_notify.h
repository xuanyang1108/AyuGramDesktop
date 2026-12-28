// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ayu/features/search_collector/collector_types.h"
#include "base/weak_ptr.h"

class PeerData;
class QNetworkAccessManager;

namespace Main {
class Session;
} // namespace Main

namespace Ayu::SearchCollect {

class Notifier final : public base::has_weak_ptr {
public:
	Notifier();
	~Notifier();

	void send(
		const Settings &settings,
		Main::Session *session,
		const QString &text,
		Fn<void(bool ok, const QString &detail)> done);
	void sendDocument(
		const Settings &settings,
		Main::Session *session,
		const QByteArray &bytes,
		const QString &filename,
		const QString &caption,
		Fn<void(bool ok, const QString &detail)> done);

private:
	void sendByBot(
		const QString &token,
		const QString &chatId,
		const QString &text,
		Fn<void(bool ok, const QString &detail)> done);
	void sendDocumentByBot(
		const QString &token,
		const QString &chatId,
		const QByteArray &bytes,
		const QString &filename,
		const QString &caption,
		Fn<void(bool ok, const QString &detail)> done);
	void sendByAccount(
		not_null<Main::Session*> session,
		const QString &target,
		const QString &text,
		Fn<void(bool ok, const QString &detail)> done);
	void sendDocumentByAccount(
		not_null<Main::Session*> session,
		const QString &target,
		const QByteArray &bytes,
		const QString &filename,
		const QString &caption,
		Fn<void(bool ok, const QString &detail)> done);
	void resolveTarget(
		not_null<Main::Session*> session,
		const QString &target,
		Fn<void(PeerData *peer, const QString &error)> done);

	std::unique_ptr<QNetworkAccessManager> _network;
	mtpRequestId _requestId = 0;

};

[[nodiscard]] QString BotChatId(const QString &target);

struct BoundNotifyBot {
	bool ok = false;
	qint64 id = 0;
	QString name;
	QString username;
	QString avatarPath;
	QString error;
};
void BindNotifyBot(
	const QString &token,
	Fn<void(BoundNotifyBot)> done);

} // namespace Ayu::SearchCollect
