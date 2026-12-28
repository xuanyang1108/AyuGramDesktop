// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/search_collector/collector_notify.h"
#include "ayu/features/search_collector/collector_storage.h"

#include "api/api_common.h"
#include "apiwrap.h"
#include "data/data_channel.h"
#include "data/data_peer.h"
#include "data/data_peer_id.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "history/history.h"
#include "main/main_session.h"
#include "storage/localimageloader.h"
#include "ui/chat/attach/attach_prepare.h"

#include <QtCore/QDir>
#include <QtCore/QFile>
#include <QtCore/QUrlQuery>
#include <QtNetwork/QHttpMultiPart>
#include <QtNetwork/QHttpPart>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>

namespace Ayu::SearchCollect {

Notifier::Notifier() = default;

Notifier::~Notifier() = default;

namespace {

constexpr auto kHttpTimeout = 20 * 1000;

[[nodiscard]] QString StripTarget(QString target) {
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
	return target;
}

[[nodiscard]] QString InviteHashOf(const QString &target) {
	auto text = StripTarget(target);
	if (text.startsWith(u'+')) {
		text.remove(0, 1);
		const auto slash = text.indexOf(u'/');
		return (slash >= 0) ? text.left(slash) : text;
	}
	if (text.startsWith(u"joinchat/"_q, Qt::CaseInsensitive)) {
		text = text.mid(9);
		const auto slash = text.indexOf(u'/');
		return (slash >= 0) ? text.left(slash) : text;
	}
	return QString();
}

[[nodiscard]] QString UsernameOf(QString target) {
	if (target.trimmed().startsWith(u'-')) {
		return QString();
	}
	target = StripTarget(target);
	if (target.startsWith(u'-')) {
		return QString();
	}
	const auto slash = target.indexOf(u'/');
	if (slash >= 0) {
		const auto head = target.left(slash);
		if (head == u"c"_q || head.compare(u"joinchat"_q, Qt::CaseInsensitive) == 0) {
			return QString();
		}
		target = head;
	}
	target.remove(u'@');
	if (target.isEmpty()
		|| target.at(0).isDigit()
		|| target.startsWith(u'+')
		|| target.startsWith(u'-')) {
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
	if (text.isEmpty() || !text.at(0).isDigit()) {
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

[[nodiscard]] QString BotChatIdOfPeer(not_null<PeerData*> peer) {
	if (peer->isChannel()) {
		return u"-100"_q + QString::number(peerToChannel(peer->id).bare);
	}
	if (peer->isChat()) {
		return u"-"_q + QString::number(peerToChat(peer->id).bare);
	}
	return QString::number(peer->id.value);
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

[[nodiscard]] bool WriteTempFile(const QString &path, const QByteArray &bytes) {
	auto file = QFile(path);
	if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		return false;
	}
	return file.write(bytes) == bytes.size();
}

void PostDocument(
		not_null<Main::Session*> session,
		not_null<PeerData*> peer,
		const QString &path,
		const QString &filename,
		const QString &caption) {
	const auto history = session->data().history(peer);
	auto action = Api::SendAction(history);
	action.clearDraft = false;
	auto list = Ui::PreparedList();
	auto file = Ui::PreparedFile(path);
	file.displayName = filename;
	file.caption = { caption };
	list.files.push_back(std::move(file));
	session->api().sendFiles(
		std::move(list),
		SendMediaType::File,
		nullptr,
		std::move(action));
}

[[nodiscard]] QString BotErrorDetail(const QString &body) {
	auto detail = body;
	const auto description = body.indexOf(u"description"_q);
	if (description >= 0) {
		detail = body.mid(description);
	}
	return detail.left(180);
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
	if (!text.isEmpty() && text.at(0).isDigit()) {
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
	const auto invite = InviteHashOf(target);
	if (!invite.isEmpty()) {
		if (!session) {
			done(false, u"私密邀请链接需要可用账号来解析"_q);
			return;
		}
		resolveTarget(session, target, [=](PeerData *peer, const QString &error) {
			if (!peer) {
				done(false, error);
				return;
			}
			if (!token.isEmpty()) {
				sendByBot(token, BotChatIdOfPeer(peer), text, done);
				return;
			}
			PostText(session, peer, text);
			done(true, u"已用账号发送到 "_q + peer->name());
		});
		return;
	}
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

void Notifier::sendDocument(
		const Settings &settings,
		Main::Session *session,
		const QByteArray &bytes,
		const QString &filename,
		const QString &caption,
		Fn<void(bool, const QString &)> done) {
	const auto target = settings.notify.target.trimmed();
	if (target.isEmpty()) {
		done(false, u"请先填写通知频道"_q);
		return;
	}
	if (bytes.isEmpty() || filename.isEmpty()) {
		done(false, u"结果表格是空的"_q);
		return;
	}
	const auto token = settings.notify.botToken.trimmed();
	const auto invite = InviteHashOf(target);
	if (!invite.isEmpty()) {
		if (!session) {
			done(false, u"私密邀请链接需要可用账号来解析"_q);
			return;
		}
		resolveTarget(session, target, [=](PeerData *peer, const QString &error) {
			if (!peer) {
				done(false, error);
				return;
			}
			if (!token.isEmpty()) {
				sendDocumentByBot(
					token,
					BotChatIdOfPeer(peer),
					bytes,
					filename,
					caption,
					done);
				return;
			}
			const auto path = QDir::temp().filePath(filename);
			if (!WriteTempFile(path, bytes)) {
				done(false, u"无法写出临时表格文件"_q);
				return;
			}
			PostDocument(session, peer, path, filename, caption);
			done(true, u"已用账号发送表格到 "_q + peer->name());
		});
		return;
	}
	if (!token.isEmpty()) {
		sendDocumentByBot(
			token,
			BotChatId(target),
			bytes,
			filename,
			caption,
			std::move(done));
		return;
	}
	if (!session) {
		done(false, u"没有可用账号，请填写 Bot Token"_q);
		return;
	}
	sendDocumentByAccount(
		session,
		target,
		bytes,
		filename,
		caption,
		std::move(done));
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
			done(false, u"Bot API 发送失败："_q + BotErrorDetail(body));
			return;
		}
		done(true, u"已通过 Bot API 发送"_q);
	});
}

void Notifier::sendDocumentByBot(
		const QString &token,
		const QString &chatId,
		const QByteArray &bytes,
		const QString &filename,
		const QString &caption,
		Fn<void(bool, const QString &)> done) {
	if (!_network) {
		_network = std::make_unique<QNetworkAccessManager>();
	}
	const auto multi = new QHttpMultiPart(QHttpMultiPart::FormDataType);
	auto chatPart = QHttpPart();
	chatPart.setHeader(
		QNetworkRequest::ContentDispositionHeader,
		QVariant(u"form-data; name=\"chat_id\""_q));
	chatPart.setBody(chatId.toUtf8());
	multi->append(chatPart);
	auto captionPart = QHttpPart();
	captionPart.setHeader(
		QNetworkRequest::ContentDispositionHeader,
		QVariant(u"form-data; name=\"caption\""_q));
	captionPart.setBody(caption.toUtf8());
	multi->append(captionPart);
	auto filePart = QHttpPart();
	filePart.setHeader(
		QNetworkRequest::ContentTypeHeader,
		QVariant(u"application/vnd.openxmlformats-officedocument.spreadsheetml.sheet"_q));
	filePart.setHeader(
		QNetworkRequest::ContentDispositionHeader,
		QVariant(u"form-data; name=\"document\"; filename=\""_q
			+ filename
			+ u"\""_q));
	filePart.setBody(bytes);
	multi->append(filePart);
	auto request = QNetworkRequest(QUrl(
		u"https://api.telegram.org/bot"_q + token + u"/sendDocument"_q));
	request.setTransferTimeout(kHttpTimeout);
	const auto reply = _network->post(request, multi);
	multi->setParent(reply);
	const auto weak = base::make_weak(this);
	QObject::connect(reply, &QNetworkReply::finished, reply, [=] {
		const auto body = QString::fromUtf8(reply->readAll());
		const auto failed = (reply->error() != QNetworkReply::NoError);
		reply->deleteLater();
		if (!weak) {
			return;
		}
		if (failed || body.contains(u"\"ok\":false"_q)) {
			done(false, u"Bot API 发送表格失败："_q + BotErrorDetail(body));
			return;
		}
		done(true, u"已通过 Bot API 发送表格"_q);
	});
}

void Notifier::resolveTarget(
		not_null<Main::Session*> session,
		const QString &target,
		Fn<void(PeerData *, const QString &)> done) {
	const auto invite = InviteHashOf(target);
	if (!invite.isEmpty()) {
		session->api().request(base::take(_requestId)).cancel();
		_requestId = session->api().request(MTPmessages_CheckChatInvite(
			MTP_string(invite)
		)).done([=](const MTPChatInvite &result) {
			_requestId = 0;
			result.match([&](const MTPDchatInviteAlready &data) {
				done(session->data().processChat(data.vchat()), QString());
			}, [&](const MTPDchatInvitePeek &data) {
				done(session->data().processChat(data.vchat()), QString());
			}, [&](const MTPDchatInvite &) {
				done(nullptr, u"当前账号尚未加入该私密频道，请先加入"_q);
			});
		}).fail([=](const MTP::Error &error) {
			_requestId = 0;
			done(nullptr, u"解析私密邀请失败："_q + error.type());
		}).send();
		return;
	}
	const auto username = UsernameOf(target);
	if (!username.isEmpty()) {
		if (const auto peer = session->data().peerByUsername(username)) {
			done(peer, QString());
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
					done(peer, QString());
				} else {
					done(nullptr, u"没有解析到通知频道"_q);
				}
			});
		}).fail([=](const MTP::Error &error) {
			_requestId = 0;
			done(nullptr, u"解析通知频道失败："_q + error.type());
		}).send();
		return;
	}
	const auto peerId = PeerFromTarget(target);
	if (!peerId) {
		done(nullptr, u"通知频道格式无法识别"_q);
		return;
	}
	if (const auto peer = session->data().peerLoaded(*peerId)) {
		done(peer, QString());
		return;
	}
	done(
		nullptr,
		u"当前账号还没有这个频道。请先加入，或改用 Bot Token"_q);
}

void Notifier::sendByAccount(
		not_null<Main::Session*> session,
		const QString &target,
		const QString &text,
		Fn<void(bool, const QString &)> done) {
	resolveTarget(session, target, [=](PeerData *peer, const QString &error) {
		if (!peer) {
			done(false, error);
			return;
		}
		PostText(session, peer, text);
		done(true, u"已用账号发送到 "_q + peer->name());
	});
}

void Notifier::sendDocumentByAccount(
		not_null<Main::Session*> session,
		const QString &target,
		const QByteArray &bytes,
		const QString &filename,
		const QString &caption,
		Fn<void(bool, const QString &)> done) {
	resolveTarget(session, target, [=](PeerData *peer, const QString &error) {
		if (!peer) {
			done(false, error);
			return;
		}
		const auto path = QDir::temp().filePath(filename);
		if (!WriteTempFile(path, bytes)) {
			done(false, u"无法写出临时表格文件"_q);
			return;
		}
		PostDocument(session, peer, path, filename, caption);
		done(true, u"已用账号发送表格到 "_q + peer->name());
	});
}

void GetBotApi(
		not_null<QNetworkAccessManager*> network,
		const QString &url,
		Fn<void(bool failed, QByteArray body)> done) {
	auto request = QNetworkRequest(QUrl(url));
	request.setTransferTimeout(20 * 1000);
	const auto reply = network->get(request);
	QObject::connect(reply, &QNetworkReply::finished, reply, [=] {
		const auto body = reply->readAll();
		const auto failed = (reply->error() != QNetworkReply::NoError);
		reply->deleteLater();
		done(failed, body);
	});
}

void BindNotifyBot(
		const QString &token,
		Fn<void(BoundNotifyBot)> done) {
	const auto clean = token.trimmed();
	if (clean.isEmpty()) {
		done({ .error = u"未填写 Token"_q });
		return;
	}
	const auto network = new QNetworkAccessManager();
	GetBotApi(
		network,
		u"https://api.telegram.org/bot"_q + clean + u"/getMe"_q,
		[=](bool failed, QByteArray body) {
			auto result = BoundNotifyBot();
			const auto json = QJsonDocument::fromJson(body).object();
			if (failed || !json.value(u"ok"_q).toBool()) {
				result.error = u"Token 无效"_q;
				network->deleteLater();
				done(result);
				return;
			}
			const auto user = json.value(u"result"_q).toObject();
			result.ok = true;
			result.id = qint64(user.value(u"id"_q).toDouble());
			result.name = user.value(u"first_name"_q).toString();
			const auto last = user.value(u"last_name"_q).toString();
			if (!last.isEmpty()) {
				result.name += u" "_q + last;
			}
			result.username = user.value(u"username"_q).toString();
			GetBotApi(
				network,
				u"https://api.telegram.org/bot"_q
					+ clean
					+ u"/getUserProfilePhotos?user_id="_q
					+ QString::number(result.id)
					+ u"&limit=1"_q,
				[=](bool photoFailed, QByteArray photoBody) {
					const auto photos = QJsonDocument::fromJson(photoBody).object();
					const auto list = photos.value(u"result"_q).toObject()
						.value(u"photos"_q).toArray();
					if (photoFailed
						|| list.isEmpty()
						|| list.at(0).toArray().isEmpty()) {
						network->deleteLater();
						done(result);
						return;
					}
					const auto sizes = list.at(0).toArray();
					const auto fileId = sizes.at(sizes.size() - 1).toObject()
						.value(u"file_id"_q).toString();
					GetBotApi(
						network,
						u"https://api.telegram.org/bot"_q
							+ clean
							+ u"/getFile?file_id="_q
							+ fileId,
						[=](bool fileFailed, QByteArray fileBody) {
							const auto file = QJsonDocument::fromJson(fileBody)
								.object()
								.value(u"result"_q)
								.toObject();
							const auto path = file.value(u"file_path"_q).toString();
							if (fileFailed || path.isEmpty()) {
								network->deleteLater();
								done(result);
								return;
							}
							GetBotApi(
								network,
								u"https://api.telegram.org/file/bot"_q
									+ clean
									+ u"/"_q
									+ path,
								[=](bool downloadFailed, QByteArray bytes) {
									auto saved = result;
									if (!downloadFailed && !bytes.isEmpty()) {
										QDir().mkpath(StorageDir());
										const auto local = StorageDir()
											+ u"/notify_bot_avatar_"_q
											+ QString::number(saved.id)
											+ u".jpg"_q;
										auto out = QFile(local);
										if (out.open(
												QIODevice::WriteOnly
												| QIODevice::Truncate)
											&& out.write(bytes) == bytes.size()) {
											saved.avatarPath = local;
										}
									}
									network->deleteLater();
									done(saved);
								});
						});
				});
		});
}

} // namespace Ayu::SearchCollect
