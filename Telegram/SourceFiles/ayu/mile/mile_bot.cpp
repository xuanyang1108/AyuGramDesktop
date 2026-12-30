// This file is part of AyuGram Desktop.
#include "ayu/mile/mile_bot.h"

#include <QtCore/QDateTime>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QTimer>
#include <QtNetwork/QHttpMultiPart>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>
#ifndef QT_NO_SSL
#include <QtNetwork/QSslError>
#endif
#include <QtCore/QUrlQuery>
#include <QtCore/QVariant>

#include "main/main_session.h"

#include <algorithm>
#include <map>
#include <memory>

namespace Mile {
namespace {

constexpr auto kPollTimeout = 25;
constexpr auto kFloodCount = 5;
constexpr auto kFloodWindow = 10;

QString ChatIdOf(const QJsonObject &chat) {
	return QString::number(qint64(chat.value(u"id"_q).toDouble()));
}

qint64 UserIdOf(const QJsonObject &user) {
	return qint64(user.value(u"id"_q).toDouble());
}

QString UserLabel(const QJsonObject &user) {
	const auto first = user.value(u"first_name"_q).toString();
	const auto username = user.value(u"username"_q).toString();
	if (!username.isEmpty()) {
		return first + u" @"_q + username;
	}
	return first.isEmpty()
		? QString::number(UserIdOf(user))
		: first;
}

QString ApplyPlaceholders(QString text, const QJsonObject &user) {
	const auto first = user.value(u"first_name"_q).toString();
	const auto last = user.value(u"last_name"_q).toString();
	const auto name = (first + u" "_q + last).trimmed();
	const auto username = user.value(u"username"_q).toString();
	text.replace(u"{用户名字}"_q, name);
	text.replace(
		u"{用户名}"_q,
		username.isEmpty() ? name : (u"@"_q + username));
	text.replace(u"{ID}"_q, QString::number(UserIdOf(user)));
	return text;
}

QJsonObject SendPermissions(bool allow) {
	return QJsonObject{
		{ u"can_send_messages"_q, allow },
		{ u"can_send_audios"_q, allow },
		{ u"can_send_documents"_q, allow },
		{ u"can_send_photos"_q, allow },
		{ u"can_send_videos"_q, allow },
		{ u"can_send_video_notes"_q, allow },
		{ u"can_send_voice_notes"_q, allow },
		{ u"can_send_polls"_q, allow },
		{ u"can_send_other_messages"_q, allow },
		{ u"can_add_web_page_previews"_q, allow },
		{ u"can_invite_users"_q, allow },
	};
}

QJsonObject Keyboard(const std::vector<TextButton> &buttons) {
	auto rows = QJsonArray();
	for (const auto &button : buttons) {
		if (button.text.trimmed().isEmpty()) {
			continue;
		}
		auto key = QJsonObject{ { u"text"_q, button.text.trimmed() } };
		if (!button.url.trimmed().isEmpty()) {
			key.insert(u"url"_q, button.url.trimmed());
		}
		rows.append(QJsonArray{ key });
	}
	if (rows.isEmpty()) {
		return {};
	}
	return QJsonObject{ { u"inline_keyboard"_q, rows } };
}

bool ContainsWord(const QString &text, const NamedText &word) {
	if (!word.enabled || word.name.trimmed().isEmpty()) {
		return false;
	}
	const auto needle = word.name.trimmed();
	if (word.text == u"equals"_q) {
		return text.trimmed().compare(needle, Qt::CaseInsensitive) == 0;
	}
	return text.contains(needle, Qt::CaseInsensitive);
}

bool HasLink(const QString &text) {
	const auto lower = text.toLower();
	return lower.contains(u"http://"_q)
		|| lower.contains(u"https://"_q)
		|| lower.contains(u"t.me/"_q);
}

bool HasMedia(const QJsonObject &message) {
	return message.contains(u"photo"_q)
		|| message.contains(u"video"_q)
		|| message.contains(u"animation"_q)
		|| message.contains(u"document"_q)
		|| message.contains(u"sticker"_q)
		|| message.contains(u"voice"_q)
		|| message.contains(u"audio"_q)
		|| message.contains(u"video_note"_q);
}

bool IsForward(const QJsonObject &message) {
	return message.contains(u"forward_origin"_q)
		|| message.contains(u"forward_from"_q)
		|| message.contains(u"forward_from_chat"_q);
}

QString MessageText(const QJsonObject &message) {
	const auto text = message.value(u"text"_q).toString();
	return text.isEmpty()
		? message.value(u"caption"_q).toString()
		: text;
}

void Post(
		QNetworkAccessManager &network,
		QObject *context,
		const QString &token,
		const QString &method,
		const QJsonObject &args,
		std::function<void(QJsonObject, QString)> done) {
	auto request = QNetworkRequest(QUrl(
		u"https://api.telegram.org/bot%1/%2"_q.arg(token, method)));
	request.setHeader(
		QNetworkRequest::ContentTypeHeader,
		u"application/json"_q);
	request.setTransferTimeout(
		(method == u"getUpdates"_q) ? 40000 : 20000);
	const auto reply = network.post(
		request,
		QJsonDocument(args).toJson(QJsonDocument::Compact));
	reply->setParent(context);
	QObject::connect(reply, &QNetworkReply::finished, context, [=] {
		const auto bytes = reply->readAll();
		const auto failed = (reply->error() != QNetworkReply::NoError);
		reply->deleteLater();
		if (!done) {
			return;
		}
		const auto object = QJsonDocument::fromJson(bytes).object();
		if (failed || !object.value(u"ok"_q).toBool()) {
			auto description = object.value(u"description"_q).toString();
			if (description.isEmpty()) {
				description = u"网络错误"_q;
			}
			done({}, description);
			return;
		}
		const auto result = object.value(u"result"_q);
		if (result.isObject()) {
			done(result.toObject(), {});
		} else if (result.isArray()) {
			done(QJsonObject{ { u"list"_q, result.toArray() } }, {});
		} else {
			done(QJsonObject{ { u"ok"_q, true } }, {});
		}
	});
}

struct Binding {
	uint64 accountId = 0;
	uint64 peerKey = 0;
	QString chatId;

};

struct PendingVerify {
	QString chatId;
	qint64 userId = 0;
	int messageId = 0;
	qint64 until = 0;
	QString fail;
	uint64 accountId = 0;
	uint64 peerKey = 0;

};

class Poller final : public QObject {
public:
	Poller(QString token, QObject *parent);

	void setBindings(std::vector<Binding> bindings);
	[[nodiscard]] const std::vector<Binding> &bindings() const;
	[[nodiscard]] bool empty() const;
	void poke();

	QString token;

private:
	void poll();
	void handleList(const QJsonArray &list);
	void handleUpdate(const QJsonObject &update);
	void handleMessage(
		const Binding &binding,
		GroupConfig config,
		const QJsonObject &message);
	void handlePrivate(
		const Binding &binding,
		const GroupConfig &config,
		const QJsonObject &message);
	void handleJoin(
		const Binding &binding,
		const GroupConfig &config,
		const QJsonObject &request);
	void finishJoin(
		const Binding &binding,
		const GroupConfig &config,
		const QJsonObject &user,
		bool bioHasLink);
	void sendText(
		const QString &chatId,
		const QString &text,
		const QJsonObject &markup,
		std::function<void(QJsonObject)> done);
	void sendReady(
		const QString &chatId,
		const QString &text,
		const std::vector<MediaRef> &media,
		const QJsonObject &markup);
	void sendMedia(
		const QString &chatId,
		const QString &text,
		const MediaRef &media,
		const QJsonObject &markup);
	void sendAlbum(
		const QString &chatId,
		const QString &text,
		const std::vector<MediaRef> &files,
		int offset,
		int count);
	void restrictUser(
		const QString &chatId,
		qint64 userId,
		bool allow,
		qint64 until);
	void punish(
		const GroupConfig &config,
		const QString &chatId,
		qint64 userId,
		int messageId,
		const QString &reason);
	void refreshAdmins(const QString &chatId);
	[[nodiscard]] bool isAdmin(const QString &chatId, qint64 userId) const;
	void tickClock();
	void addPoints(
		GroupConfig config,
		qint64 userId,
		const QString &name,
		int delta,
		const QString &reason);

	QNetworkAccessManager _network;
	std::vector<Binding> _bindings;
	std::vector<PendingVerify> _pending;
	std::map<QString, std::vector<qint64>> _admins;
	std::map<QString, qint64> _coldLast;
	std::map<QString, bool> _coldSent;
	std::map<QString, std::vector<qint64>> _flood;
	qint64 _offset = 0;
	bool _skipBacklog = true;
	bool _inFlight = false;
	qint64 _adminsAt = 0;
	QTimer _clock;

};

Poller::Poller(QString token, QObject *parent)
: QObject(parent)
, token(std::move(token)) {
	_clock.setInterval(20 * 1000);
	QObject::connect(&_clock, &QTimer::timeout, this, [=] { tickClock(); });
	_clock.start();
}

void Poller::setBindings(std::vector<Binding> bindings) {
	_bindings = std::move(bindings);
}

const std::vector<Binding> &Poller::bindings() const {
	return _bindings;
}

bool Poller::empty() const {
	return _bindings.empty();
}

void Poller::poke() {
	poll();
}

void Poller::poll() {
	if (_inFlight || _bindings.empty()) {
		return;
	}
	_inFlight = true;
	Post(
		_network,
		this,
		token,
		u"getUpdates"_q,
		QJsonObject{
			{ u"offset"_q, double(_offset) },
			{ u"timeout"_q, kPollTimeout },
			{ u"allowed_updates"_q, QJsonArray{
				u"message"_q,
				u"edited_message"_q,
				u"callback_query"_q,
				u"chat_join_request"_q,
			} },
		},
		[=](QJsonObject result, QString error) {
			_inFlight = false;
			if (!error.isEmpty()) {
				QTimer::singleShot(3000, this, [=] { poll(); });
				return;
			}
			handleList(result.value(u"list"_q).toArray());
			if (!_bindings.empty()) {
				poll();
			}
		});
}

void Poller::handleList(const QJsonArray &list) {
	if (_skipBacklog) {
		_skipBacklog = false;
		if (!list.isEmpty()) {
			const auto last = list.last().toObject();
			_offset = qint64(last.value(u"update_id"_q).toDouble()) + 1;
		}
		return;
	}
	for (const auto &value : list) {
		const auto update = value.toObject();
		_offset = qint64(update.value(u"update_id"_q).toDouble()) + 1;
		handleUpdate(update);
	}
}

const Binding *FindGroup(const std::vector<Binding> &bindings, const QString &chatId) {
	for (const auto &binding : bindings) {
		if (binding.chatId == chatId) {
			return &binding;
		}
	}
	return nullptr;
}

void Poller::handleUpdate(const QJsonObject &update) {
	if (const auto query = update.value(u"callback_query"_q); query.isObject()) {
		const auto object = query.toObject();
		const auto data = object.value(u"data"_q).toString();
		const auto from = UserIdOf(object.value(u"from"_q).toObject());
		const auto message = object.value(u"message"_q).toObject();
		const auto chatId = ChatIdOf(message.value(u"chat"_q).toObject());
		Post(
			_network,
			this,
			token,
			u"answerCallbackQuery"_q,
			QJsonObject{ { u"callback_query_id"_q, object.value(u"id"_q) } },
			nullptr);
		if (!data.startsWith(u"mile:ok:"_q)) {
			return;
		}
		if (data.mid(8).toLongLong() != from) {
			return;
		}
		const auto binding = FindGroup(_bindings, chatId);
		if (!binding) {
			return;
		}
		restrictUser(chatId, from, true, 0);
		const auto messageId = message.value(u"message_id"_q).toInt();
		if (messageId) {
			Post(
				_network,
				this,
				token,
				u"deleteMessage"_q,
				QJsonObject{
					{ u"chat_id"_q, chatId },
					{ u"message_id"_q, messageId },
				},
				nullptr);
		}
		_pending.erase(
			std::remove_if(
				_pending.begin(),
				_pending.end(),
				[&](const PendingVerify &row) {
					return row.chatId == chatId && row.userId == from;
				}),
			_pending.end());
		Store::Get(binding->accountId).addLog(
			binding->peerKey,
			u"验证通过 "_q + QString::number(from));
		return;
	}
	if (const auto request = update.value(u"chat_join_request"_q); request.isObject()) {
		const auto object = request.toObject();
		const auto chatId = ChatIdOf(object.value(u"chat"_q).toObject());
		const auto binding = FindGroup(_bindings, chatId);
		if (!binding) {
			return;
		}
		handleJoin(
			*binding,
			Store::Get(binding->accountId).config(binding->peerKey),
			object);
		return;
	}
	const auto messageValue = update.contains(u"message"_q)
		? update.value(u"message"_q)
		: update.value(u"edited_message"_q);
	if (!messageValue.isObject()) {
		return;
	}
	const auto message = messageValue.toObject();
	const auto chat = message.value(u"chat"_q).toObject();
	const auto type = chat.value(u"type"_q).toString();
	const auto chatId = ChatIdOf(chat);
	if (type == u"private"_q) {
		if (_bindings.empty()) {
			return;
		}
		const auto &binding = _bindings.front();
		handlePrivate(
			binding,
			Store::Get(binding.accountId).config(binding.peerKey),
			message);
		return;
	}
	const auto binding = FindGroup(_bindings, chatId);
	if (!binding) {
		return;
	}
	auto config = Store::Get(binding->accountId).config(binding->peerKey);
	handleMessage(*binding, std::move(config), message);
}

void Poller::sendText(
		const QString &chatId,
		const QString &text,
		const QJsonObject &markup,
		std::function<void(QJsonObject)> done) {
	if (chatId.isEmpty() || text.trimmed().isEmpty()) {
		return;
	}
	auto args = QJsonObject{
		{ u"chat_id"_q, chatId },
		{ u"text"_q, text },
	};
	if (!markup.isEmpty()) {
		args.insert(u"reply_markup"_q, markup);
	}
	Post(_network, this, token, u"sendMessage"_q, args, [=](QJsonObject result, QString) {
		if (done) {
			done(result);
		}
	});
}

void Poller::sendReady(
		const QString &chatId,
		const QString &text,
		const std::vector<MediaRef> &media,
		const QJsonObject &markup) {
	auto files = std::vector<MediaRef>();
	for (const auto &file : media) {
		if (!file.path.isEmpty() && QFile::exists(file.path)) {
			files.push_back(file);
		}
	}
	if (files.empty()) {
		if (!text.trimmed().isEmpty() || !markup.isEmpty()) {
			sendText(chatId, text, markup, nullptr);
		}
		return;
	}
	auto caption = text;
	if (files.size() == 1 || !markup.isEmpty()) {
		sendMedia(chatId, caption, files.front(), markup);
		if (files.size() == 1) {
			return;
		}
		files.erase(files.begin());
		caption.clear();
	}
	for (auto offset = 0; offset < int(files.size()); offset += 10) {
		const auto count = std::min(10, int(files.size()) - offset);
		sendAlbum(
			chatId,
			(offset == 0) ? caption : QString(),
			files,
			offset,
			count);
	}
}

void Poller::sendMedia(
		const QString &chatId,
		const QString &text,
		const MediaRef &media,
		const QJsonObject &markup) {
	if (media.path.isEmpty() || !QFile::exists(media.path)) {
		sendText(chatId, text, markup, nullptr);
		return;
	}
	const auto suffix = QFileInfo(media.path).suffix().toLower();
	const auto method = (suffix == u"mp4"_q || suffix == u"mov"_q || suffix == u"webm"_q)
		? u"sendVideo"_q
		: (suffix == u"gif"_q)
		? u"sendAnimation"_q
		: u"sendPhoto"_q;
	const auto field = (method == u"sendVideo"_q)
		? u"video"_q
		: (method == u"sendAnimation"_q)
		? u"animation"_q
		: u"photo"_q;
	auto *multi = new QHttpMultiPart(QHttpMultiPart::FormDataType);
	const auto addField = [&](const QString &name, const QByteArray &body) {
		auto part = QHttpPart();
		part.setHeader(
			QNetworkRequest::ContentDispositionHeader,
			u"form-data; name=\"%1\""_q.arg(name));
		part.setBody(body);
		multi->append(part);
	};
	addField(u"chat_id"_q, chatId.toUtf8());
	if (!text.trimmed().isEmpty()) {
		addField(u"caption"_q, text.toUtf8());
	}
	if (!markup.isEmpty()) {
		addField(
			u"reply_markup"_q,
			QJsonDocument(markup).toJson(QJsonDocument::Compact));
	}
	auto *file = new QFile(media.path);
	if (!file->open(QIODevice::ReadOnly)) {
		file->deleteLater();
		multi->deleteLater();
		sendText(chatId, text, markup, nullptr);
		return;
	}
	file->setParent(multi);
	auto part = QHttpPart();
	part.setHeader(
		QNetworkRequest::ContentDispositionHeader,
		u"form-data; name=\"%1\"; filename=\"%2\""_q.arg(
			field,
			QFileInfo(media.path).fileName()).toUtf8());
	part.setBodyDevice(file);
	multi->append(part);
	auto request = QNetworkRequest(QUrl(
		u"https://api.telegram.org/bot%1/%2"_q.arg(token, method)));
	request.setTransferTimeout(60000);
	const auto reply = _network.post(request, multi);
	multi->setParent(reply);
	QObject::connect(reply, &QNetworkReply::finished, this, [=] {
		reply->deleteLater();
	});
}

void Poller::sendAlbum(
		const QString &chatId,
		const QString &text,
		const std::vector<MediaRef> &files,
		int offset,
		int count) {
	if (count < 1 || offset < 0 || offset >= int(files.size())) {
		return;
	}
	count = std::min(count, int(files.size()) - offset);
	auto *multi = new QHttpMultiPart(QHttpMultiPart::FormDataType);
	const auto addField = [&](const QString &name, const QByteArray &body) {
		auto part = QHttpPart();
		part.setHeader(
			QNetworkRequest::ContentDispositionHeader,
			u"form-data; name=\"%1\""_q.arg(name));
		part.setBody(body);
		multi->append(part);
	};
	auto media = QJsonArray();
	for (auto i = 0; i < count; ++i) {
		const auto &file = files[offset + i];
		const auto suffix = QFileInfo(file.path).suffix().toLower();
		const auto type = (suffix == u"gif"_q)
			? u"animation"_q
			: (file.video ? u"video"_q : u"photo"_q);
		const auto attach = u"file"_q + QString::number(i);
		auto item = QJsonObject{
			{ u"type"_q, type },
			{ u"media"_q, u"attach://"_q + attach },
		};
		if (i == 0 && !text.trimmed().isEmpty()) {
			item.insert(u"caption"_q, text);
		}
		media.append(item);
		auto *source = new QFile(file.path);
		if (!source->open(QIODevice::ReadOnly)) {
			source->deleteLater();
			continue;
		}
		source->setParent(multi);
		auto part = QHttpPart();
		part.setHeader(
			QNetworkRequest::ContentDispositionHeader,
			u"form-data; name=\"%1\"; filename=\"%2\""_q.arg(
				attach,
				QFileInfo(file.path).fileName()).toUtf8());
		part.setBodyDevice(source);
		multi->append(part);
	}
	addField(u"chat_id"_q, chatId.toUtf8());
	addField(u"media"_q, QJsonDocument(media).toJson(QJsonDocument::Compact));
	auto request = QNetworkRequest(QUrl(
		u"https://api.telegram.org/bot%1/sendMediaGroup"_q.arg(token)));
	request.setTransferTimeout(60000);
	const auto reply = _network.post(request, multi);
	multi->setParent(reply);
	QObject::connect(reply, &QNetworkReply::finished, this, [=] {
		reply->deleteLater();
	});
}

void Poller::restrictUser(
		const QString &chatId,
		qint64 userId,
		bool allow,
		qint64 until) {
	auto args = QJsonObject{
		{ u"chat_id"_q, chatId },
		{ u"user_id"_q, double(userId) },
		{ u"permissions"_q, SendPermissions(allow) },
	};
	if (!allow && until > 0) {
		args.insert(u"until_date"_q, double(until));
	}
	Post(_network, this, token, u"restrictChatMember"_q, args, nullptr);
}

void Poller::punish(
		const GroupConfig &config,
		const QString &chatId,
		qint64 userId,
		int messageId,
		const QString &reason) {
	const auto penalty = config.filterPenalty;
	if (config.filterDelete && messageId) {
		Post(
			_network,
			this,
			token,
			u"deleteMessage"_q,
			QJsonObject{
				{ u"chat_id"_q, chatId },
				{ u"message_id"_q, messageId },
			},
			nullptr);
	}
	if (penalty == u"mute"_q) {
		restrictUser(
			chatId,
			userId,
			false,
			QDateTime::currentSecsSinceEpoch() + 3600);
	} else if (penalty == u"ban"_q) {
		Post(
			_network,
			this,
			token,
			u"banChatMember"_q,
			QJsonObject{
				{ u"chat_id"_q, chatId },
				{ u"user_id"_q, double(userId) },
			},
			nullptr);
	}
	for (const auto &binding : _bindings) {
		if (binding.chatId == chatId) {
			Store::Get(binding.accountId).addLog(
				binding.peerKey,
				u"过滤 "_q + reason + u" "_q + QString::number(userId));
			break;
		}
	}
}

void Poller::refreshAdmins(const QString &chatId) {
	const auto now = QDateTime::currentSecsSinceEpoch();
	if (_adminsAt && (now - _adminsAt) < 600 && _admins.contains(chatId)) {
		return;
	}
	_adminsAt = now;
	Post(
		_network,
		this,
		token,
		u"getChatAdministrators"_q,
		QJsonObject{ { u"chat_id"_q, chatId } },
		[=](QJsonObject result, QString) {
			auto ids = std::vector<qint64>();
			for (const auto &value : result.value(u"list"_q).toArray()) {
				ids.push_back(UserIdOf(
					value.toObject().value(u"user"_q).toObject()));
			}
			_admins[chatId] = std::move(ids);
		});
}

bool Poller::isAdmin(const QString &chatId, qint64 userId) const {
	const auto found = _admins.find(chatId);
	if (found == _admins.end()) {
		return false;
	}
	return std::find(found->second.begin(), found->second.end(), userId)
		!= found->second.end();
}

void Poller::addPoints(
		GroupConfig config,
		qint64 userId,
		const QString &name,
		int delta,
		const QString &reason) {
	if (!delta) {
		return;
	}
	auto found = false;
	for (auto &member : config.members) {
		if (member.userId == userId) {
			member.points += delta;
			if (!name.isEmpty()) {
				member.name = name;
			}
			found = true;
			break;
		}
	}
	if (!found) {
		config.members.push_back({
			.userId = userId,
			.name = name,
			.points = delta,
		});
	}
	config.ledger.push_back({
		.userId = userId,
		.name = name,
		.delta = delta,
		.reason = reason,
		.at = QDateTime::currentSecsSinceEpoch(),
	});
	for (const auto &binding : _bindings) {
		if (binding.peerKey == config.peerKey) {
			Store::Get(binding.accountId).write(binding.peerKey, config);
			break;
		}
	}
}

void Poller::handlePrivate(
		const Binding &binding,
		const GroupConfig &config,
		const QJsonObject &message) {
	const auto from = message.value(u"from"_q).toObject();
	if (from.value(u"is_bot"_q).toBool()) {
		return;
	}
	const auto text = MessageText(message);
	const auto chatId = ChatIdOf(message.value(u"chat"_q).toObject());
	if (text.startsWith(u"/start"_q)) {
		GroupConfig chosen = config;
		for (const auto &item : _bindings) {
			const auto group = Store::Get(item.accountId).config(item.peerKey);
			if (group.startEnabled
				&& (!group.startText.trimmed().isEmpty()
					|| !HasMedia(group.startMedia))) {
				chosen = group;
				break;
			}
		}
		if (!chosen.startEnabled) {
			return;
		}
		sendReady(
			chatId,
			chosen.startText,
			chosen.startMedia,
			Keyboard(chosen.startButtons));
		return;
	}
	for (const auto &item : _bindings) {
		const auto group = Store::Get(item.accountId).config(item.peerKey);
		for (const auto &reply : group.autoReplies) {
			if (ContainsWord(text, reply)
				&& (!reply.text.trimmed().isEmpty()
					|| !HasMedia(reply.media))) {
				sendReady(chatId, reply.text, reply.media, {});
				return;
			}
		}
		if (!group.serviceChatId.trimmed().isEmpty() && !text.trimmed().isEmpty()) {
			sendReady(
				group.serviceChatId.trimmed(),
				u"私聊 "_q + UserLabel(from) + u"\n"_q + text,
				group.serviceMedia,
				{});
			return;
		}
	}
}

void Poller::finishJoin(
		const Binding &binding,
		const GroupConfig &config,
		const QJsonObject &user,
		bool bioHasLink) {
	const auto userId = UserIdOf(user);
	const auto chatId = config.chatId;
	auto decline = false;
	if (config.verifyNeedUsername
		&& user.value(u"username"_q).toString().isEmpty()) {
		decline = true;
	}
	if (config.verifyNeedPremium && !user.value(u"is_premium"_q).toBool()) {
		decline = true;
	}
	if (config.verifyBioNoLink && bioHasLink) {
		decline = true;
	}
	const auto method = decline
		? u"declineChatJoinRequest"_q
		: u"approveChatJoinRequest"_q;
	if (decline || !config.verifyEnabled) {
		Post(
			_network,
			this,
			token,
			method,
			QJsonObject{
				{ u"chat_id"_q, chatId },
				{ u"user_id"_q, double(userId) },
			},
			nullptr);
	}
	Store::Get(binding.accountId).addLog(
		binding.peerKey,
		(decline ? u"拒绝入群申请 "_q : u"入群申请 "_q) + UserLabel(user));
}

void Poller::handleJoin(
		const Binding &binding,
		const GroupConfig &config,
		const QJsonObject &request) {
	if (!config.verifyJoinRequest && !config.verifyEnabled) {
		return;
	}
	const auto user = request.value(u"from"_q).toObject();
	if (!config.verifyBioNoLink) {
		finishJoin(binding, config, user, false);
		return;
	}
	Post(
		_network,
		this,
		token,
		u"getChat"_q,
		QJsonObject{ { u"chat_id"_q, double(UserIdOf(user)) } },
		[=](QJsonObject result, QString) {
			const auto bio = result.value(u"bio"_q).toString();
			finishJoin(binding, config, user, HasLink(bio));
		});
}

void Poller::handleMessage(
		const Binding &binding,
		GroupConfig config,
		const QJsonObject &message) {
	const auto chatId = config.chatId.isEmpty()
		? ChatIdOf(message.value(u"chat"_q).toObject())
		: config.chatId;
	_coldLast[chatId] = QDateTime::currentSecsSinceEpoch();
	_coldSent[chatId] = false;
	refreshAdmins(chatId);
	const auto from = message.value(u"from"_q).toObject();
	if (from.value(u"is_bot"_q).toBool()) {
		return;
	}
	Store::Get(binding.accountId).noteDay(binding.peerKey, 1, 0, 0);
	const auto userId = UserIdOf(from);
	const auto messageId = message.value(u"message_id"_q).toInt();
	for (const auto &value : message.value(u"new_chat_members"_q).toArray()) {
		const auto member = value.toObject();
		if (member.value(u"is_bot"_q).toBool()) {
			continue;
		}
		const auto joined = UserIdOf(member);
		Store::Get(binding.accountId).noteDay(binding.peerKey, 0, 1, 0);
		if (config.welcomeEnabled) {
			const auto text = ApplyPlaceholders(config.welcomeText, member);
			const auto markup = Keyboard(config.welcomeButtons);
			const auto delay = config.welcomeDeleteAfter.toInt();
			const auto removeLater = (config.welcomeDeleteMode != u"none"_q)
				&& (delay > 0);
			if (HasMedia(config.welcomeMedia)) {
				sendReady(chatId, text, config.welcomeMedia, markup);
			} else {
				sendText(chatId, text, markup, [=](QJsonObject sent) {
					const auto messageId = sent.value(u"message_id"_q).toInt();
					if (!removeLater || !messageId) {
						return;
					}
					QTimer::singleShot(delay * 1000, this, [=] {
						Post(
							_network,
							this,
							token,
							u"deleteMessage"_q,
							QJsonObject{
								{ u"chat_id"_q, chatId },
								{ u"message_id"_q, messageId },
							},
							nullptr);
					});
				});
			}
			Store::Get(binding.accountId).addLog(
				binding.peerKey,
				u"欢迎 "_q + UserLabel(member));
		}
		if (config.verifyEnabled) {
			const auto until = QDateTime::currentSecsSinceEpoch()
				+ std::max(config.verifySeconds, 15);
			restrictUser(chatId, joined, false, until);
			auto prompt = config.verifyPrompt.trimmed();
			if (prompt.isEmpty()) {
				prompt = u"请在 %1 秒内点击按钮完成验证"_q.arg(
					config.verifySeconds);
			}
			prompt = ApplyPlaceholders(prompt, member);
			auto markup = QJsonObject{ { u"inline_keyboard"_q, QJsonArray{
				QJsonArray{ QJsonObject{
					{ u"text"_q, u"确认"_q },
					{ u"callback_data"_q, u"mile:ok:%1"_q.arg(joined) },
				} },
			} } };
			sendText(chatId, prompt, markup, [=](QJsonObject sent) {
				_pending.push_back({
					.chatId = chatId,
					.userId = joined,
					.messageId = sent.value(u"message_id"_q).toInt(),
					.until = until,
					.fail = config.verifyFail,
					.accountId = binding.accountId,
					.peerKey = binding.peerKey,
				});
			});
		}
	}
	if (const auto left = message.value(u"left_chat_member"_q); left.isObject()) {
		const auto member = left.toObject();
		if (!member.value(u"is_bot"_q).toBool()) {
			Store::Get(binding.accountId).addLog(
				binding.peerKey,
				u"退群 "_q + UserLabel(member));
			Store::Get(binding.accountId).noteDay(binding.peerKey, 0, 0, 1);
		}
	}
	const auto text = MessageText(message);
	if (text.startsWith(u"/checkin"_q) || text.startsWith(u"/签到"_q)) {
		if (!config.pointsEnabled) {
			return;
		}
		const auto day = QDateTime::currentSecsSinceEpoch() / 86400;
		for (const auto &member : config.members) {
			if (member.userId == userId && member.lastCheckin == day) {
				sendText(chatId, u"今天已经签到过了"_q, {}, nullptr);
				return;
			}
		}
		auto found = false;
		for (auto &member : config.members) {
			if (member.userId == userId) {
				member.lastCheckin = day;
				found = true;
				break;
			}
		}
		if (!found) {
			config.members.push_back({
				.userId = userId,
				.name = UserLabel(from),
				.lastCheckin = day,
			});
		}
		addPoints(
			config,
			userId,
			UserLabel(from),
			config.pointsCheckin,
			u"签到"_q);
		sendText(
			chatId,
			u"签到成功，+%1"_q.arg(config.pointsCheckin),
			{},
			nullptr);
		return;
	}
	const auto exempt = config.filterAdminExempt && isAdmin(chatId, userId);
	if (!exempt && userId) {
		auto hit = QString();
		auto speech = false;
		if (config.blockLinks && HasLink(text)) {
			hit = u"链接"_q;
			speech = true;
		} else if ((config.blockForwards || config.filterForward) && IsForward(message)) {
			hit = u"转发"_q;
			speech = config.blockForwards;
		} else if ((config.blockMedia || config.filterMedia) && HasMedia(message)) {
			hit = u"媒体"_q;
			speech = config.blockMedia;
		} else {
			for (const auto &word : config.keywords) {
				if (ContainsWord(text, word)) {
					hit = word.name;
					break;
				}
			}
			if (hit.isEmpty()) {
				for (const auto &rule : config.rules) {
					if (ContainsWord(text, rule)) {
						hit = rule.name;
						break;
					}
				}
			}
		}
		if (hit.isEmpty() && config.filterFlood && !text.isEmpty()) {
			const auto key = chatId + u":"_q + QString::number(userId);
			auto &stamps = _flood[key];
			const auto now = QDateTime::currentSecsSinceEpoch();
			stamps.push_back(now);
			stamps.erase(
				std::remove_if(
					stamps.begin(),
					stamps.end(),
					[&](qint64 at) { return (now - at) > kFloodWindow; }),
				stamps.end());
			if (int(stamps.size()) >= kFloodCount) {
				hit = u"刷屏"_q;
				stamps.clear();
			}
		}
		if (!hit.isEmpty()) {
			if (speech) {
				config.filterDelete = true;
				sendReady(
					chatId,
					config.speechPrompt,
					config.speechPromptMedia,
					{});
			} else {
				sendReady(
					chatId,
					config.filterNotice,
					config.filterNoticeMedia,
					{});
			}
			punish(config, chatId, userId, messageId, hit);
			return;
		}
	}
	if (config.pointsEnabled && !text.isEmpty() && userId) {
		addPoints(
			config,
			userId,
			UserLabel(from),
			config.pointsPerMessage,
			u"发言"_q);
	}
}

void Poller::tickClock() {
	const auto now = QDateTime::currentSecsSinceEpoch();
	for (auto i = _pending.begin(); i != _pending.end();) {
		if (i->until > now) {
			++i;
			continue;
		}
		const auto row = *i;
		i = _pending.erase(i);
		if (row.fail == u"ban"_q) {
			Post(
				_network,
				this,
				token,
				u"banChatMember"_q,
				QJsonObject{
					{ u"chat_id"_q, row.chatId },
					{ u"user_id"_q, double(row.userId) },
				},
				nullptr);
		} else if (row.fail == u"mute"_q) {
			restrictUser(row.chatId, row.userId, false, now + 86400);
		} else {
			Post(
				_network,
				this,
				token,
				u"banChatMember"_q,
				QJsonObject{
					{ u"chat_id"_q, row.chatId },
					{ u"user_id"_q, double(row.userId) },
				},
				[=](QJsonObject, QString) {
					Post(
						_network,
						this,
						token,
						u"unbanChatMember"_q,
						QJsonObject{
							{ u"chat_id"_q, row.chatId },
							{ u"user_id"_q, double(row.userId) },
						},
						nullptr);
				});
		}
		if (row.messageId) {
			Post(
				_network,
				this,
				token,
				u"deleteMessage"_q,
				QJsonObject{
					{ u"chat_id"_q, row.chatId },
					{ u"message_id"_q, row.messageId },
				},
				nullptr);
		}
		Store::Get(row.accountId).addLog(
			row.peerKey,
			u"验证超时 "_q + QString::number(row.userId));
	}
	for (const auto &binding : _bindings) {
		auto stored = Store::Get(binding.accountId).config(binding.peerKey);
		auto changed = false;
		if (stored.coldEnabled
			&& stored.coldMinutes > 0
			&& (!stored.coldText.trimmed().isEmpty()
				|| HasMedia(stored.coldMedia))) {
			const auto last = _coldLast[binding.chatId];
			if (last
				&& !_coldSent[binding.chatId]
				&& (now - last) >= qint64(stored.coldMinutes) * 60) {
				_coldSent[binding.chatId] = true;
				sendReady(
					binding.chatId,
					stored.coldText,
					stored.coldMedia,
					{});
				const auto stamp = QDateTime::currentDateTime().toString(
					u"MM-dd HH:mm"_q);
				stored.logs.push_back(stamp + u"  冷场提醒"_q);
				changed = true;
			}
		}
		for (auto &item : stored.schedules) {
			if (!item.enabled
				|| (item.text.trimmed().isEmpty() && !HasMedia(item.media))) {
				continue;
			}
			if (item.everyMinutes < 1) {
				item.everyMinutes = 1;
			}
			if (item.nextAt <= 0) {
				item.nextAt = now + qint64(item.everyMinutes) * 60;
				changed = true;
				continue;
			}
			if (item.nextAt <= now) {
				sendReady(stored.chatId, item.text, item.media, {});
				item.nextAt = now + qint64(item.everyMinutes) * 60;
				changed = true;
				const auto stamp = QDateTime::currentDateTime().toString(
					u"MM-dd HH:mm"_q);
				stored.logs.push_back(stamp + u"  定时消息"_q);
			}
		}
		if (changed) {
			Store::Get(binding.accountId).write(binding.peerKey, stored);
		}
	}
}

std::map<QString, std::unique_ptr<Poller>> &Pollers() {
	static auto pollers = std::map<QString, std::unique_ptr<Poller>>();
	return pollers;
}

QObject *Anchor() {
	static auto anchor = new QObject();
	return anchor;
}

QNetworkAccessManager *SharedNetwork() {
	static auto network = new QNetworkAccessManager();
	return network;
}

} // namespace

void Runtime::Start(not_null<Main::Session*> session) {
	Sync(uint64(session->userId().bare));
}

void Runtime::Sync(uint64 accountId) {
	for (auto &[token, poller] : Pollers()) {
		auto left = std::vector<Binding>();
		for (const auto &binding : poller->bindings()) {
			if (binding.accountId != accountId) {
				left.push_back(binding);
			}
		}
		poller->setBindings(std::move(left));
	}
	for (const auto &config : Store::Get(accountId).bound()) {
		auto &poller = Pollers()[config.token];
		if (!poller) {
			poller = std::make_unique<Poller>(config.token, Anchor());
		}
		auto bindings = poller->bindings();
		bindings.push_back({
			.accountId = accountId,
			.peerKey = config.peerKey,
			.chatId = config.chatId,
		});
		poller->setBindings(std::move(bindings));
		poller->poke();
	}
	for (auto i = Pollers().begin(); i != Pollers().end();) {
		if (i->second->empty()) {
			i = Pollers().erase(i);
		} else {
			++i;
		}
	}
}

void Runtime::Call(
		const QString &token,
		const QString &method,
		const QJsonObject &args,
		std::function<void(QJsonObject, QString)> done) {
	Post(*SharedNetwork(), Anchor(), token, method, args, std::move(done));
}

void Runtime::Send(
		const QString &token,
		const QString &chatId,
		const QString &text,
		const std::vector<MediaRef> &media,
		std::function<void(QString)> done) {
	if (!HasMedia(media)) {
		Call(
			token,
			u"sendMessage"_q,
			QJsonObject{
				{ u"chat_id"_q, chatId },
				{ u"text"_q, text },
			},
			[=](QJsonObject, QString error) {
				if (done) {
					done(error);
				}
			});
		return;
	}
	auto files = std::vector<MediaRef>();
	for (const auto &file : media) {
		if (!file.path.isEmpty() && QFile::exists(file.path)) {
			files.push_back(file);
		}
	}
	if (files.empty()) {
		if (done) {
			done(u"打不开媒体文件"_q);
		}
		return;
	}
	if (files.size() == 1) {
		const auto &chosen = files.front();
		const auto suffix = QFileInfo(chosen.path).suffix().toLower();
		const auto method = (suffix == u"mp4"_q
				|| suffix == u"mov"_q
				|| suffix == u"webm"_q
				|| suffix == u"mkv"_q
				|| suffix == u"avi"_q)
			? u"sendVideo"_q
			: (suffix == u"gif"_q)
			? u"sendAnimation"_q
			: u"sendPhoto"_q;
		const auto field = (method == u"sendVideo"_q)
			? u"video"_q
			: (method == u"sendAnimation"_q)
			? u"animation"_q
			: u"photo"_q;
		auto *multi = new QHttpMultiPart(QHttpMultiPart::FormDataType);
		const auto addField = [&](const QString &name, const QByteArray &body) {
			auto part = QHttpPart();
			part.setHeader(
				QNetworkRequest::ContentDispositionHeader,
				u"form-data; name=\"%1\""_q.arg(name));
			part.setBody(body);
			multi->append(part);
		};
		addField(u"chat_id"_q, chatId.toUtf8());
		if (!text.trimmed().isEmpty()) {
			addField(u"caption"_q, text.toUtf8());
		}
		auto *source = new QFile(chosen.path);
		if (!source->open(QIODevice::ReadOnly)) {
			source->deleteLater();
			multi->deleteLater();
			if (done) {
				done(u"打不开媒体文件"_q);
			}
			return;
		}
		source->setParent(multi);
		auto part = QHttpPart();
		part.setHeader(
			QNetworkRequest::ContentDispositionHeader,
			u"form-data; name=\"%1\"; filename=\"%2\""_q.arg(
				field,
				QFileInfo(chosen.path).fileName()).toUtf8());
		part.setBodyDevice(source);
		multi->append(part);
		auto request = QNetworkRequest(QUrl(
			u"https://api.telegram.org/bot%1/%2"_q.arg(token, method)));
		request.setTransferTimeout(60000);
		const auto reply = SharedNetwork()->post(request, multi);
		multi->setParent(reply);
		QObject::connect(reply, &QNetworkReply::finished, Anchor(), [=] {
			const auto failed = (reply->error() != QNetworkReply::NoError);
			const auto object = QJsonDocument::fromJson(reply->readAll()).object();
			reply->deleteLater();
			if (!done) {
				return;
			}
			if (failed || !object.value(u"ok"_q).toBool()) {
				auto description = object.value(u"description"_q).toString();
				done(description.isEmpty() ? u"发送失败"_q : description);
				return;
			}
			done({});
		});
		return;
	}
	auto *multi = new QHttpMultiPart(QHttpMultiPart::FormDataType);
	const auto addField = [&](const QString &name, const QByteArray &body) {
		auto part = QHttpPart();
		part.setHeader(
			QNetworkRequest::ContentDispositionHeader,
			u"form-data; name=\"%1\""_q.arg(name));
		part.setBody(body);
		multi->append(part);
	};
	auto items = QJsonArray();
	const auto count = std::min(10, int(files.size()));
	for (auto i = 0; i < count; ++i) {
		const auto &file = files[i];
		const auto suffix = QFileInfo(file.path).suffix().toLower();
		const auto type = (suffix == u"gif"_q)
			? u"animation"_q
			: (file.video ? u"video"_q : u"photo"_q);
		const auto attach = u"file"_q + QString::number(i);
		auto item = QJsonObject{
			{ u"type"_q, type },
			{ u"media"_q, u"attach://"_q + attach },
		};
		if (i == 0 && !text.trimmed().isEmpty()) {
			item.insert(u"caption"_q, text);
		}
		items.append(item);
		auto *source = new QFile(file.path);
		if (!source->open(QIODevice::ReadOnly)) {
			source->deleteLater();
			continue;
		}
		source->setParent(multi);
		auto part = QHttpPart();
		part.setHeader(
			QNetworkRequest::ContentDispositionHeader,
			u"form-data; name=\"%1\"; filename=\"%2\""_q.arg(
				attach,
				QFileInfo(file.path).fileName()).toUtf8());
		part.setBodyDevice(source);
		multi->append(part);
	}
	addField(u"chat_id"_q, chatId.toUtf8());
	addField(u"media"_q, QJsonDocument(items).toJson(QJsonDocument::Compact));
	auto request = QNetworkRequest(QUrl(
		u"https://api.telegram.org/bot%1/sendMediaGroup"_q.arg(token)));
	request.setTransferTimeout(60000);
	const auto reply = SharedNetwork()->post(request, multi);
	multi->setParent(reply);
	QObject::connect(reply, &QNetworkReply::finished, Anchor(), [=] {
		const auto failed = (reply->error() != QNetworkReply::NoError);
		const auto object = QJsonDocument::fromJson(reply->readAll()).object();
		reply->deleteLater();
		if (!done) {
			return;
		}
		if (failed || !object.value(u"ok"_q).toBool()) {
			auto description = object.value(u"description"_q).toString();
			done(description.isEmpty() ? u"发送失败"_q : description);
			return;
		}
		done({});
	});
}

void Runtime::SendMessage(
		const QString &token,
		const QString &chatId,
		const QString &text,
		int replyToMessageId,
		std::function<void(QString)> done) {
	if (token.trimmed().isEmpty() || chatId.trimmed().isEmpty()) {
		if (done) {
			done(u"机器人 Token 或群 ID 为空"_q);
		}
		return;
	}
	auto args = QJsonObject{
		{ u"chat_id"_q, chatId },
		{ u"text"_q, text },
	};
	if (replyToMessageId > 0) {
		args.insert(u"reply_to_message_id"_q, replyToMessageId);
	}
	Post(
		*SharedNetwork(),
		Anchor(),
		token.trimmed(),
		u"sendMessage"_q,
		args,
		[done = std::move(done)](QJsonObject, QString error) {
			if (done) {
				done(error);
			}
		});
}

void Runtime::SendFile(
		const QString &token,
		const QString &chatId,
		const QString &filePath,
		const QString &method,
		const QString &fieldName,
		const QString &caption,
		int replyToMessageId,
		std::function<void(QString)> done) {
	constexpr qint64 kMaxBotApiBytes = 50LL * 1024 * 1024;
	const auto info = QFileInfo(filePath);
	if (!info.exists() || !info.isFile()) {
		if (done) {
			done(u"找不到要发送的文件"_q);
		}
		return;
	}
	if (info.size() > kMaxBotApiBytes) {
		if (done) {
			done(u"文件超过 Bot API 50MB 限制"_q);
		}
		return;
	}
	auto *source = new QFile(filePath);
	if (!source->open(QIODevice::ReadOnly)) {
		source->deleteLater();
		if (done) {
			done(u"无法读取文件"_q);
		}
		return;
	}
	auto *multi = new QHttpMultiPart(QHttpMultiPart::FormDataType);
	source->setParent(multi);
	const auto addField = [&](const QString &name, const QByteArray &body) {
		auto part = QHttpPart();
		part.setHeader(
			QNetworkRequest::ContentDispositionHeader,
			u"form-data; name=\"%1\""_q.arg(name));
		part.setBody(body);
		multi->append(part);
	};
	addField(u"chat_id"_q, chatId.toUtf8());
	if (!caption.trimmed().isEmpty()) {
		addField(u"caption"_q, caption.toUtf8());
	}
	if (replyToMessageId > 0) {
		addField(
			u"reply_to_message_id"_q,
			QByteArray::number(replyToMessageId));
	}
	auto filePart = QHttpPart();
	filePart.setHeader(
		QNetworkRequest::ContentDispositionHeader,
		u"form-data; name=\"%1\"; filename=\"%2\""_q.arg(
			fieldName,
			info.fileName()).toUtf8());
	filePart.setBodyDevice(source);
	multi->append(filePart);

	auto request = QNetworkRequest(QUrl(
		u"https://api.telegram.org/bot%1/%2"_q.arg(token.trimmed(), method)));
	request.setTransferTimeout(90000);
	const auto reply = SharedNetwork()->post(request, multi);
	multi->setParent(reply);
	QObject::connect(reply, &QNetworkReply::finished, Anchor(), [=] {
		const auto failed = (reply->error() != QNetworkReply::NoError);
		const auto object = QJsonDocument::fromJson(reply->readAll()).object();
		reply->deleteLater();
		if (!done) {
			return;
		}
		if (failed || !object.value(u"ok"_q).toBool()) {
			auto description = object.value(u"description"_q).toString();
			done(description.isEmpty() ? u"机器人发送失败"_q : description);
			return;
		}
		done({});
	});
}

void Runtime::FetchBotAvatar(
		const QString &token,
		qint64 botUserId,
		std::function<void(QImage)> done) {
	const auto cleanToken = token.trimmed();
	if (cleanToken.isEmpty() || botUserId <= 0) {
		if (done) {
			done(QImage());
		}
		return;
	}
	Call(
		cleanToken,
		u"getUserProfilePhotos"_q,
		QJsonObject{
			{ u"user_id"_q, double(botUserId) },
			{ u"limit"_q, 1 },
		},
		[=](QJsonObject result, QString error) {
			if (!error.isEmpty()) {
				if (done) {
					done(QImage());
				}
				return;
			}
			const auto photos = result.value(u"photos"_q).toArray();
			if (photos.isEmpty()) {
				if (done) {
					done(QImage());
				}
				return;
			}
			const auto sizes = photos.first().toArray();
			QString fileId;
			int bestWidth = 0;
			for (const auto &v : sizes) {
				const auto o = v.toObject();
				const auto fid = o.value(u"file_id"_q).toString().trimmed();
				const auto w = o.value(u"width"_q).toInt();
				if (fid.isEmpty()) {
					continue;
				}
				if (fileId.isEmpty()
					|| (bestWidth < 160 && w > bestWidth)
					|| (w >= 160 && (bestWidth < 160 || w < bestWidth))) {
					fileId = fid;
					bestWidth = w;
				}
			}
			if (fileId.isEmpty()) {
				if (done) {
					done(QImage());
				}
				return;
			}
			Call(
				cleanToken,
				u"getFile"_q,
				QJsonObject{ { u"file_id"_q, fileId } },
				[=](QJsonObject fileRes, QString fileErr) {
					const auto filePath = fileRes.value(u"file_path"_q).toString().trimmed();
					if (!fileErr.isEmpty() || filePath.isEmpty()) {
						if (done) {
							done(QImage());
						}
						return;
					}
					auto request = QNetworkRequest(QUrl(
						u"https://api.telegram.org/file/bot%1/%2"_q.arg(cleanToken, filePath)));
					request.setTransferTimeout(20000);
					const auto reply = SharedNetwork()->get(request);
					QObject::connect(reply, &QNetworkReply::finished, Anchor(), [=] {
						const auto failed = (reply->error() != QNetworkReply::NoError);
						const auto bytes = reply->readAll();
						reply->deleteLater();
						if (!done) {
							return;
						}
						if (failed || bytes.isEmpty()) {
							done(QImage());
							return;
						}
						done(QImage::fromData(bytes));
					});
				});
		});
}

namespace {

QString NormalizeBaseUrl(QString baseUrl) {
	baseUrl = baseUrl.trimmed();
	while (baseUrl.endsWith('/')) {
		baseUrl.chop(1);
	}
	if (baseUrl.isEmpty()) {
		baseUrl = u"https://192.255.143.109"_q;
	} else if (!baseUrl.startsWith(u"http://"_q)
		&& !baseUrl.startsWith(u"https://"_q)) {
		baseUrl = u"https://"_q + baseUrl;
	}
	return baseUrl;
}

QString ExtractNamedCookie(const QNetworkReply *reply, const QString &name) {
	const auto prefix = name + u"="_q;
	const auto raw = reply->rawHeader("Set-Cookie");
	const auto lines = QString::fromUtf8(raw).split('\n', Qt::SkipEmptyParts);
	for (const auto &line : lines) {
		const auto parts = line.split(';');
		if (!parts.isEmpty()) {
			const auto first = parts.first().trimmed();
			if (first.startsWith(prefix)) {
				return first;
			}
		}
	}
	const auto headerVal = reply->header(QNetworkRequest::SetCookieHeader);
	if (headerVal.isValid()) {
		const auto txt = headerVal.toString();
		const auto idx = txt.indexOf(prefix);
		if (idx >= 0) {
			const auto end = txt.indexOf(';', idx);
			return (end > idx) ? txt.mid(idx, end - idx).trimmed() : txt.mid(idx).trimmed();
		}
	}
	return {};
}

QString NormalizeCookieHeader(const QString &cookie, const QString &defaultName) {
	const auto clean = cookie.trimmed();
	if (clean.isEmpty()) {
		return {};
	}
	if (clean.contains('=')) {
		return clean;
	}
	return defaultName + u"="_q + clean;
}

void BackendApiCall(
		const QString &rawBaseUrl,
		bool isGet,
		const QString &action,
		const QJsonObject &input,
		const QString &cookieHeader,
		const QString &csrfHeaderName,
		const QString &csrfValue,
		std::function<void(QJsonObject obj, QString sessionCookie, QString challengeCookie, QString error)> done) {
	const auto baseUrl = NormalizeBaseUrl(rawBaseUrl);
	const auto parsedBase = QUrl(baseUrl);
	const auto allowedHost = parsedBase.host();

	QUrl url(baseUrl + u"/api/v1"_q);
	if (isGet) {
		QUrlQuery q;
		q.addQueryItem(u"action"_q, action);
		for (auto i = input.begin(); i != input.end(); ++i) {
			q.addQueryItem(i.key(), i.value().toVariant().toString());
		}
		url.setQuery(q);
	}
	QNetworkRequest req(url);
	req.setTransferTimeout(20000);
	req.setRawHeader("Origin", baseUrl.toUtf8());
	if (!cookieHeader.trimmed().isEmpty()) {
		req.setRawHeader("Cookie", cookieHeader.trimmed().toUtf8());
	}
	if (!csrfHeaderName.isEmpty() && !csrfValue.isEmpty()) {
		req.setRawHeader(csrfHeaderName.toUtf8(), csrfValue.toUtf8());
	}
	QNetworkReply *reply = nullptr;
	if (isGet) {
		reply = SharedNetwork()->get(req);
	} else {
		req.setHeader(QNetworkRequest::ContentTypeHeader, u"application/json"_q);
		const auto body = QJsonObject{
			{ u"action"_q, action },
			{ u"input"_q, input },
		};
		reply = SharedNetwork()->post(
			req,
			QJsonDocument(body).toJson(QJsonDocument::Compact));
	}
#ifndef QT_NO_SSL
	QObject::connect(reply, &QNetworkReply::sslErrors, Anchor(), [=](const QList<QSslError> &errors) {
		if (!allowedHost.isEmpty() && reply->url().host() == allowedHost) {
			reply->ignoreSslErrors(errors);
		}
	});
#endif
	QObject::connect(reply, &QNetworkReply::finished, Anchor(), [=] {
		const auto bytes = reply->readAll();
		const auto netErr = reply->error();
		const auto netErrStr = reply->errorString();
		const auto sessCookie = ExtractNamedCookie(reply, u"qun_session"_q);
		const auto chalCookie = ExtractNamedCookie(reply, u"qun_login_challenge"_q);
		reply->deleteLater();
		if (!done) {
			return;
		}
		const auto obj = QJsonDocument::fromJson(bytes).object();
		if (!obj.value(u"ok"_q).toBool()) {
			auto err = obj.value(u"error"_q).toString();
			if (err.isEmpty()) {
				err = (netErr != QNetworkReply::NoError)
					? netErrStr
					: u"弥勒后台返回异常"_q;
			}
			done(obj, sessCookie, chalCookie, err);
			return;
		}
		done(obj, sessCookie, chalCookie, {});
	});
}

} // namespace

void BackendClient::StartTelegramLoginPush(
		const QString &baseUrl,
		std::function<void(QString, QString, bool, QString)> done) {
	BackendApiCall(
		baseUrl,
		false,
		u"login_push"_q,
		QJsonObject{},
		{},
		{},
		{},
		[done = std::move(done)](QJsonObject obj, QString, QString chalCookie, QString err) {
			if (!done) return;
			if (!err.isEmpty()) {
				done({}, {}, false, err);
				return;
			}
			done(
				chalCookie,
				obj.value(u"csrf"_q).toString(),
				obj.value(u"alreadySent"_q).toBool(),
				{});
		});
}

void BackendClient::PollTelegramLoginStatus(
		const QString &baseUrl,
		const QString &challengeCookie,
		const QString &loginCsrf,
		std::function<void(QString, QString)> done) {
	BackendApiCall(
		baseUrl,
		false,
		u"login_status"_q,
		QJsonObject{},
		NormalizeCookieHeader(challengeCookie, u"qun_login_challenge"_q),
		u"x-login-csrf"_q,
		loginCsrf,
		[done = std::move(done)](QJsonObject obj, QString, QString, QString err) {
			if (!done) return;
			if (!err.isEmpty()) {
				done({}, err);
				return;
			}
			done(obj.value(u"status"_q).toString(), {});
		});
}

void BackendClient::RedeemTelegramLogin(
		const QString &baseUrl,
		const QString &challengeCookie,
		const QString &loginCsrf,
		std::function<void(QString, QString, QJsonObject, QString)> done) {
	BackendApiCall(
		baseUrl,
		false,
		u"login_redeem"_q,
		QJsonObject{},
		NormalizeCookieHeader(challengeCookie, u"qun_login_challenge"_q),
		u"x-login-csrf"_q,
		loginCsrf,
		[done = std::move(done)](QJsonObject obj, QString sessCookie, QString, QString err) {
			if (!done) return;
			if (!err.isEmpty()) {
				done({}, {}, {}, err);
				return;
			}
			done(
				sessCookie,
				obj.value(u"csrfToken"_q).toString(),
				obj.value(u"admin"_q).toObject(),
				{});
		});
}

void BackendClient::LoginWithPassword(
		const QString &baseUrl,
		const QString &email,
		const QString &password,
		std::function<void(QString, QString, QJsonObject, QString)> done) {
	BackendApiCall(
		baseUrl,
		false,
		u"login"_q,
		QJsonObject{
			{ u"email"_q, email.trimmed() },
			{ u"password"_q, password },
		},
		{},
		{},
		{},
		[done = std::move(done)](QJsonObject obj, QString sessCookie, QString, QString err) {
			if (!done) return;
			if (!err.isEmpty()) {
				done({}, {}, {}, err);
				return;
			}
			done(
				sessCookie,
				obj.value(u"csrfToken"_q).toString(),
				obj.value(u"admin"_q).toObject(),
				{});
		});
}

void BackendClient::VerifySession(
		const QString &baseUrl,
		const QString &sessionCookie,
		std::function<void(QString, QJsonObject, QString)> done) {
	BackendApiCall(
		baseUrl,
		true,
		u"me"_q,
		QJsonObject{},
		NormalizeCookieHeader(sessionCookie, u"qun_session"_q),
		{},
		{},
		[done = std::move(done)](QJsonObject obj, QString, QString, QString err) {
			if (!done) return;
			if (!err.isEmpty()) {
				done({}, {}, err);
				return;
			}
			done(
				obj.value(u"csrfToken"_q).toString(),
				obj.value(u"admin"_q).toObject(),
				{});
		});
}

void BackendClient::FetchBotsAndGroups(
		const QString &baseUrl,
		const QString &sessionCookie,
		const QString &csrfToken,
		std::function<void(std::vector<BackendBot>, std::vector<BackendGroup>, QString)> done) {
	const auto cookie = NormalizeCookieHeader(sessionCookie, u"qun_session"_q);
	BackendApiCall(
		baseUrl,
		true,
		u"bots"_q,
		QJsonObject{},
		cookie,
		u"x-csrf-token"_q,
		csrfToken,
		[=](QJsonObject botsObj, QString, QString, QString err) {
			if (!err.isEmpty()) {
				if (done) done({}, {}, err);
				return;
			}
			auto bots = std::vector<BackendBot>();
			for (const auto &v : botsObj.value(u"bots"_q).toArray()) {
				const auto o = v.toObject();
				BackendBot b;
				b.id = o.value(u"id"_q).toString();
				b.name = o.value(u"name"_q).toString();
				b.username = o.value(u"username"_q).toString();
				b.status = o.value(u"status"_q).toString();
				b.groupCount = o.value(u"groupCount"_q).toInt();
				const auto parentId = o.value(u"parentBotId"_q).toString();
				const auto parentIdSnake = o.value(u"parent_bot_id"_q).toString();
				b.isMain = (b.id == u"0667574d-5a02-42d9-8038-835e496cb680"_q)
					|| (parentId.isEmpty() && parentIdSnake.isEmpty()
						&& b.username.compare(u"PCmile_bot"_q, Qt::CaseInsensitive) == 0);
				if (!b.id.isEmpty()) {
					bots.push_back(std::move(b));
				}
			}
			BackendApiCall(
				baseUrl,
				true,
				u"groups"_q,
				QJsonObject{},
				cookie,
				u"x-csrf-token"_q,
				csrfToken,
				[done, bots = std::move(bots)](QJsonObject grpObj, QString, QString, QString err2) mutable {
					if (!err2.isEmpty()) {
						if (done) done(std::move(bots), {}, err2);
						return;
					}
					auto groups = std::vector<BackendGroup>();
					auto countByBot = std::map<QString, int>();
					for (const auto &v : grpObj.value(u"groups"_q).toArray()) {
						const auto o = v.toObject();
						BackendGroup g;
						g.id = o.value(u"id"_q).toString();
						g.chatId = o.value(u"telegramChatId"_q).toString();
						if (g.chatId.isEmpty()) {
							g.chatId = o.value(u"telegram_chat_id"_q).toString();
						}
						g.title = o.value(u"title"_q).toString();
						g.botId = o.value(u"botId"_q).toString();
						if (g.botId.isEmpty()) {
							g.botId = o.value(u"bot_id"_q).toString();
						}
						g.botName = o.value(u"botName"_q).toString();
						g.botUsername = o.value(u"botUsername"_q).toString();
						if (!g.botId.isEmpty()) {
							countByBot[g.botId] += 1;
						}
						if (!g.id.isEmpty() || !g.chatId.isEmpty()) {
							groups.push_back(std::move(g));
						}
					}
					for (auto &b : bots) {
						if (b.groupCount == 0 && countByBot.count(b.id)) {
							b.groupCount = countByBot[b.id];
						}
					}
					if (done) {
						done(std::move(bots), std::move(groups), {});
					}
				});
		});
}

void BackendClient::CreateCloneBot(
		const QString &baseUrl,
		const QString &sessionCookie,
		const QString &csrfToken,
		const QString &name,
		const QString &token,
		std::function<void(QString, QString)> done) {
	const auto cookie = NormalizeCookieHeader(sessionCookie, u"qun_session"_q);
	const auto cleanName = name.trimmed().isEmpty() ? u"克隆机器人"_q : name.trimmed();
	BackendApiCall(
		baseUrl,
		false,
		u"create_bot"_q,
		QJsonObject{
			{ u"name"_q, cleanName },
			{ u"token"_q, token.trimmed() },
		},
		cookie,
		u"x-csrf-token"_q,
		csrfToken,
		[=](QJsonObject obj, QString, QString, QString err) {
			if (!err.isEmpty()) {
				if (done) done({}, err);
				return;
			}
			const auto botId = obj.value(u"bot"_q).toObject().value(u"id"_q).toString();
			const auto id = botId.isEmpty() ? obj.value(u"id"_q).toString() : botId;
			if (!id.isEmpty()) {
				// Trigger server-side check_bot to activate webhook/status
				BackendApiCall(
					baseUrl,
					false,
					u"check_bot"_q,
					QJsonObject{ { u"botId"_q, id } },
					cookie,
					u"x-csrf-token"_q,
					csrfToken,
					[done, id](QJsonObject, QString, QString, QString) {
						if (done) done(id, {});
					});
			} else if (done) {
				done(id, {});
			}
		});
}

void BackendClient::DisableCloneBot(
		const QString &baseUrl,
		const QString &sessionCookie,
		const QString &csrfToken,
		const QString &botId,
		std::function<void(QString)> done) {
	BackendApiCall(
		baseUrl,
		false,
		u"disable_bot"_q,
		QJsonObject{ { u"botId"_q, botId } },
		NormalizeCookieHeader(sessionCookie, u"qun_session"_q),
		u"x-csrf-token"_q,
		csrfToken,
		[done = std::move(done)](QJsonObject, QString, QString, QString err) {
			if (done) done(err);
		});
}

void BackendClient::BindGroupBot(
		const QString &baseUrl,
		const QString &sessionCookie,
		const QString &csrfToken,
		const QString &groupId,
		const QString &chatId,
		const QString &title,
		const QString &botId,
		std::function<void(QString, QString)> done) {
	const auto cookie = NormalizeCookieHeader(sessionCookie, u"qun_session"_q);
	const auto isUpdate = !groupId.trimmed().isEmpty();
	const auto action = isUpdate ? u"update_group"_q : u"create_group"_q;
	auto input = QJsonObject{
		{ u"botId"_q, botId },
		{ u"telegramChatId"_q, chatId },
		{ u"title"_q, title },
	};
	if (isUpdate) {
		input.insert(u"groupId"_q, groupId);
	}
	BackendApiCall(
		baseUrl,
		false,
		action,
		input,
		cookie,
		u"x-csrf-token"_q,
		csrfToken,
		[done = std::move(done), groupId](QJsonObject obj, QString, QString, QString err) {
			if (!done) return;
			if (!err.isEmpty()) {
				done({}, err);
				return;
			}
			const auto gid = obj.value(u"group"_q).toObject().value(u"id"_q).toString();
			done(gid.isEmpty() ? groupId : gid, {});
		});
}

} // namespace Mile
