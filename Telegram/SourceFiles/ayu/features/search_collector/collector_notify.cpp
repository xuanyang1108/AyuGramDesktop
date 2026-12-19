// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/search_collector/collector_notify.h"

#include "api/api_common.h"
#include "apiwrap.h"
#include "data/data_channel.h"
#include "data/data_peer.h"
#include "data/data_peer_id.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "history/history.h"
#include "main/main_session.h"

#include <QtCore/QUrlQuery>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

namespace Ayu::SearchCollect {

Notifier::Notifier() = default;

Notifier::~Notifier() = default;

namespace {

constexpr auto kHttpTimeout = 20 * 1000;

[[nodiscard]] QString UsernameOf(QString target) {
	target = target.trimmed();
	if (target.startsWith(u'@')) {
		target.remove(0, 1);
	}
	auto lower = target.toLower();
	for (const auto prefix : {
		u"https://t.me/"_q,
		u"http://t.me/"_q,
		u"https://telegram.me/"_q,
		u"http://telegram.me/"_q,
		u"t.me/"_q,
		u"telegram.me/"_q,
	}) {
		if (lower.startsWith(prefix)) {
			target = target.mid(prefix.size());
			break;
		}
	}
	const auto slash = target.indexOf(u'/');
	if (slash >= 0) {
		const auto head = target.left(slash);
		if (head == u"c"_q) {
			return QString();
		}
		target = head;
	}
	target.remove(u'@');
	if (target.isEmpty() || target[0].isDigit() || target.startsWith(u'+')) {
		return QString();
	}
	return target;
}

[[nodiscard]] std::optional<PeerId> PeerFromTarget(const QString &target) {
	auto text = target.trimmed();
	if (text.startsWith(u"https://"_q) || text.startsWith(u"http://"_q)) {
		text = text.mid(text.indexOf(u"://"_q) + 3);
	}
	if (text.startsWith(u"t.me/"_q, Qt::CaseInsensitive)
		|| text.startsWith(u"telegram.me/"_q, Qt::CaseInsensitive)) {
		const auto path = text.mid(text.indexOf(u'/') + 1);
		if (path.startsWith(u"c/"_q)) {
			const auto id = path.mid(2).section(u'/', 0, 0).toULongLong();
			if (id) {
				return peerFromChannel(ChannelId(id));
			}
		}
		return std::nullopt;
	}
	auto negative = false;
	if (text.startsWith(u'-')) {
		negative = true;
		text.remove(0, 1);
	}
	if (text.isEmpty() || !text[0].isDigit()) {
		return std::nullopt;
	}
	if (text.startsWith(u"100"_q) && negative && text.size() > 5) {
		const auto id = text.mid(3).toULongLong();
		if (id) {
			return peerFromChannel(ChannelId(id));
		}
	}
	const auto id = text.toULongLong();
	if (!id) {
		return std::nullopt;
	}
	if (!negative) {
		return peerFromChannel(ChannelId(id));
	}
	return peerFromChat(ChatId(id));
}

void PostText(
		not_null<Main::Session*> session,
		not_null<PeerData*> peer,
		const QString &text) {
	const auto history = session->data().history(peer);
	auto action = Api::SendAction(history);
	action.clearDraft = false;
	auto message = Api::MessageToSend(std::move(action));
	message.textWithTags = { text };
	session->api().sendMessage(std::move(message));
}

} // namespace

QString BotChatId(const QString &target) {
	const auto username = UsernameOf(target);
	if (!username.isEmpty()) {
		return u"@"_q + username;
	}
	auto text = target.trimmed();
	if (text.startsWith(u"https://"_q) || text.startsWith(u"http://"_q)) {
		text = text.mid(text.indexOf(u"://"_q) + 3);
	}
	if (text.startsWith(u"t.me/c/"_q, Qt::CaseInsensitive)
		|| text.startsWith(u"telegram.me/c/"_q, Qt::CaseInsensitive)) {
		const auto id = text.mid(text.indexOf(u"/c/"_q) + 3)
			.section(u'/', 0, 0);
		if (!id.isEmpty()) {
			return u"-100"_q + id;
		}
	}
	if (text.startsWith(u'-')) {
		return text;
	}
	if (!text.isEmpty() && text[0].isDigit()) {
		return u"-100"_q + text;
	}
	return text;
}

void Notifier::send(
		const Settings &settings,
		Main::Session *session,
		const QString &text,
		Fn<void(bool, const QString &)> done) {
	const auto target = settings.notify.target.trimmed();
	if (target.isEmpty()) {
		done(false, u"请先填写通知频道"_q);
		return;
	}
	const auto token = settings.notify.botToken.trimmed();
	if (!token.isEmpty()) {
		sendByBot(token, BotChatId(target), text, std::move(done));
		return;
	}
	if (!session) {
		done(false, u"没有可用账号，请填写 Bot Token"_q);
		return;
	}
	sendByAccount(session, target, text, std::move(done));
}

void Notifier::sendByBot(
		const QString &token,
		const QString &chatId,
		const QString &text,
		Fn<void(bool, const QString &)> done) {
	if (!_network) {
		_network = std::make_unique<QNetworkAccessManager>();
	}
	auto query = QUrlQuery();
	query.addQueryItem(u"chat_id"_q, chatId);
	query.addQueryItem(u"text"_q, text);
	auto request = QNetworkRequest(QUrl(
		u"https://api.telegram.org/bot"_q + token + u"/sendMessage"_q));
	request.setHeader(
		QNetworkRequest::ContentTypeHeader,
		u"application/x-www-form-urlencoded"_q);
	request.setTransferTimeout(kHttpTimeout);
	const auto reply = _network->post(
		request,
		query.toString(QUrl::FullyEncoded).toUtf8());
	const auto weak = base::make_weak(this);
	QObject::connect(reply, &QNetworkReply::finished, reply, [=] {
		const auto body = QString::fromUtf8(reply->readAll());
		const auto failed = (reply->error() != QNetworkReply::NoError);
		reply->deleteLater();
		if (!weak) {
			return;
		}
		if (failed || body.contains(u"\"ok\":false"_q)) {
			auto detail = body;
			const auto description = body.indexOf(u"description"_q);
			if (description >= 0) {
				detail = body.mid(description);
			}
			done(false, u"Bot API 发送失败："_q + detail.left(180));
			return;
		}
		done(true, u"已通过 Bot API 发送"_q);
	});
}

void Notifier::sendByAccount(
		not_null<Main::Session*> session,
		const QString &target,
		const QString &text,
		Fn<void(bool, const QString &)> done) {
	const auto username = UsernameOf(target);
	const auto deliver = [=](not_null<PeerData*> peer) {
		PostText(session, peer, text);
		done(true, u"已用账号发送到 "_q + peer->name());
	};
	if (!username.isEmpty()) {
		if (const auto peer = session->data().peerByUsername(username)) {
			deliver(peer);
			return;
		}
		using Flag = MTPcontacts_ResolveUsername::Flag;
		session->api().request(base::take(_requestId)).cancel();
		_requestId = session->api().request(MTPcontacts_ResolveUsername(
			MTP_flags(Flag()),
			MTP_string(username),
			MTP_string(QString())
		)).done([=](const MTPcontacts_ResolvedPeer &result) {
			_requestId = 0;
			result.match([&](const MTPDcontacts_resolvedPeer &data) {
				session->data().processUsers(data.vusers());
				session->data().processChats(data.vchats());
				const auto peerId = peerFromMTP(data.vpeer());
				if (const auto peer = session->data().peerLoaded(peerId)) {
					deliver(peer);
				} else {
					done(false, u"没有解析到通知频道"_q);
				}
			});
		}).fail([=](const MTP::Error &error) {
			_requestId = 0;
			done(false, u"解析通知频道失败："_q + error.type());
		}).send();
		return;
	}
	const auto peerId = PeerFromTarget(target);
	if (!peerId) {
		done(false, u"通知频道格式无法识别"_q);
		return;
	}
	if (const auto peer = session->data().peerLoaded(*peerId)) {
		deliver(peer);
		return;
	}
	done(
		false,
		u"当前账号还没有这个频道。请先加入，或改用 Bot Token"_q);
}

} // namespace Ayu::SearchCollect
