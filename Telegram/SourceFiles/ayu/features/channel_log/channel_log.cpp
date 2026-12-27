// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/channel_log/channel_log.h"

#include "ayu/features/account_remark/account_remark.h"
#include "ayu/features/inbox_summary/inbox_summary_rules.h"
#include "apiwrap.h"
#include "base/flat_map.h"
#include "base/flat_set.h"
#include "base/unixtime.h"
#include "core/application.h"
#include "data/data_channel.h"
#include "data/data_peer.h"
#include "data/data_session.h"
#include "data/data_user.h"
#include "history/history.h"
#include "history/history_item.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "settings.h"
#include "ui/layers/box_content.h"
#include "ui/layers/generic_box.h"
#include "ui/widgets/checkbox.h"
#include "ui/widgets/fields/input_field.h"
#include "ui/widgets/labels.h"
#include "window/window_controller.h"
#include "styles/style_layers.h"
#include "styles/style_widgets.h"

#include <QtCore/QDateTime>
#include <QtCore/QFile>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QTimeZone>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

namespace Ayu::ChannelLog {
namespace {

constexpr auto kCommonChatsLimit = 100;

struct Settings {
	bool enabled = false;
	QString token;
	QString channelId;
};

struct Inquiry {
	QString name;
	QString accountId;
	QString time;
};

struct Pending {
	QString key;
	QString senderId;
	QString accountId;
	QString accountName;
	QString remark;
	QString senderName;
	QString username;
	QString groupTitle;
	QString stamp;
	QString clock;
	QString day;
	bool topic = false;
	uint64 sessionId = 0;
};

[[nodiscard]] QString SettingsPath() {
	return cWorkingDir() + u"tdata/ayu_channel_log.json"_q;
}

[[nodiscard]] QString DayPath() {
	return cWorkingDir() + u"tdata/ayu_channel_log_day.json"_q;
}

[[nodiscard]] QDateTime Beijing(TimeId date) {
	return QDateTime::fromSecsSinceEpoch(
		date,
		QTimeZone::fromSecondsAheadOfUtc(8 * 3600));
}

[[nodiscard]] QString Today() {
	return Beijing(base::unixtime::now()).date().toString(u"yyyy-MM-dd"_q);
}

[[nodiscard]] QString Escape(QString text) {
	text.replace(u"&"_q, u"&amp;"_q);
	text.replace(u"<"_q, u"&lt;"_q);
	text.replace(u">"_q, u"&gt;"_q);
	text.replace(u"\""_q, u"&quot;"_q);
	return text;
}

[[nodiscard]] QString PairKey(const QString &senderId, const QString &accountId) {
	return senderId + u":"_q + accountId;
}

[[nodiscard]] Settings ReadSettings() {
	auto result = Settings();
	QFile file(SettingsPath());
	if (!file.open(QIODevice::ReadOnly)) {
		return result;
	}
	const auto doc = QJsonDocument::fromJson(file.readAll());
	const auto object = doc.object();
	result.enabled = object.value(u"enabled"_q).toBool();
	result.token = object.value(u"token"_q).toString().trimmed();
	result.channelId = object.value(u"channelId"_q).toString().trimmed();
	return result;
}

void WriteSettings(const Settings &settings) {
	QJsonObject object;
	object.insert(u"enabled"_q, settings.enabled);
	object.insert(u"token"_q, settings.token);
	object.insert(u"channelId"_q, settings.channelId);
	QFile file(SettingsPath());
	if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		return;
	}
	file.write(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

[[nodiscard]] Main::Session *SessionById(uint64 sessionId) {
	for (const auto &[index, account] : Core::App().domain().accounts()) {
		if (const auto session = account->maybeSession()) {
			if (session->uniqueId() == sessionId) {
				return session;
			}
		}
	}
	return nullptr;
}

[[nodiscard]] InboxSummary::Candidate CandidateFor(not_null<HistoryItem*> item) {
	const auto peer = item->history()->peer;
	const auto channel = peer->asChannel();
	auto candidate = InboxSummary::Candidate();
	candidate.outgoing = item->out();
	candidate.service = item->isService();
	candidate.saved = peer->isSelf();
	candidate.oneToOne = peer->asUser() && !candidate.saved;
	candidate.channel = channel && channel->isBroadcast();
	candidate.monoforum = channel && channel->isMonoforum();
	candidate.forum = peer->isForum()
		&& !candidate.monoforum
		&& !candidate.channel
		&& !candidate.saved;
	candidate.group = !candidate.oneToOne
		&& !candidate.channel
		&& !candidate.monoforum
		&& (peer->asChat()
			|| (channel
				&& (channel->isMegagroup() || channel->isGigagroup())));
	return candidate;
}

class Logger final : public QObject {
public:
	static Logger &instance() {
		static auto *const result = new Logger();
		return *result;
	}

	void start() {
		if (_started) {
			return;
		}
		_started = true;
		_settings = ReadSettings();
		loadDay();
		syncAccounts();
		Core::App().domain().accountsChanges(
		) | rpl::on_next([=] {
			syncAccounts();
		}, _lifetime);
	}

	[[nodiscard]] Settings settings() const {
		return _settings;
	}

	void saveSettings(Settings settings) {
		settings.token = settings.token.trimmed();
		settings.channelId = settings.channelId.trimmed();
		_settings = std::move(settings);
		WriteSettings(_settings);
	}

	void sendTest(
			const QString &token,
			const QString &channelId,
			Fn<void(bool, QString)> done) {
		post(token.trimmed(), channelId.trimmed(), u"频道记录测试"_q, std::move(done));
	}

private:
	Logger() = default;

	void syncAccounts() {
		for (const auto &[index, account] : Core::App().domain().accounts()) {
			if (!_watched.emplace(account.get()).second) {
				continue;
			}
			account->sessionValue(
			) | rpl::on_next([=](Main::Session *session) {
				if (session) {
					watch(session);
				}
			}, _lifetime);
		}
	}

	void watch(not_null<Main::Session*> session) {
		const auto sessionId = session->uniqueId();
		if (!_sessions.emplace(sessionId).second) {
			return;
		}
		session->data().newItemAdded(
		) | rpl::on_next([=](not_null<HistoryItem*> item) {
			consider(item);
		}, session->lifetime());
		session->lifetime().add([=] {
			_sessions.remove(sessionId);
		});
	}

	void consider(not_null<HistoryItem*> item) {
		if (!_settings.enabled
			|| _settings.token.isEmpty()
			|| _settings.channelId.isEmpty()
			|| !item->isRegular()) {
			return;
		}
		const auto kind = InboxSummary::Classify(CandidateFor(item));
		if (kind != InboxSummary::Kind::Private
			&& kind != InboxSummary::Kind::Topic) {
			return;
		}
		const auto from = item->from()->asUser();
		if (!from || from->isSelf()) {
			return;
		}
		const auto session = &item->history()->session();
		const auto senderId = QString::number(from->id.to<UserId>().bare);
		const auto accountId = QString::number(session->userId().bare);
		const auto key = PairKey(senderId, accountId);
		const auto when = Beijing(item->date());
		ensureDay(when.date().toString(u"yyyy-MM-dd"_q));
		if (_logged.find(key) != _logged.end()
			|| _pending.find(key) != _pending.end()) {
			return;
		}
		_pending.emplace(key);
		auto pending = Pending{
			.key = key,
			.senderId = senderId,
			.accountId = accountId,
			.accountName = session->user()->name(),
			.remark = Ayu::AccountRemark::Get(session->uniqueId()).trimmed(),
			.senderName = from->name(),
			.username = from->username(),
			.groupTitle = item->history()->peer->name(),
			.stamp = when.toString(u"yyyy-MM-dd HH:mm:ss"_q),
			.clock = when.toString(u"HH:mm"_q),
			.day = when.date().toString(u"yyyy-MM-dd"_q),
			.topic = (kind == InboxSummary::Kind::Topic),
			.sessionId = session->uniqueId(),
		};
		lookup(std::move(pending), from);
	}

	void lookup(Pending pending, not_null<UserData*> from) {
		const auto session = SessionById(pending.sessionId);
		if (!session) {
			_pending.remove(pending.key);
			return;
		}
		session->api().request(MTPmessages_GetCommonChats(
			from->inputUser(),
			MTP_long(0),
			MTP_int(kCommonChatsLimit)
		)).done([=](const MTPmessages_Chats &result) {
			auto titles = QStringList();
			if (const auto current = SessionById(pending.sessionId)) {
				const auto &chats = result.match([](const auto &data) {
					return data.vchats().v;
				});
				for (const auto &chat : chats) {
					const auto peer = current->data().processChat(chat);
					const auto shown = peer->migrateTo()
						? peer->migrateTo()
						: peer;
					const auto title = shown->name().trimmed();
					if (!title.isEmpty() && !titles.contains(title)) {
						titles.push_back(title);
					}
				}
			}
			deliver(pending, titles);
		}).fail([=](const MTP::Error &) {
			deliver(pending, {});
		}).send();
	}

	void deliver(const Pending &pending, const QStringList &titles) {
		ensureDay(pending.day);
		if (_logged.find(pending.key) != _logged.end()) {
			_pending.remove(pending.key);
			return;
		}
		const auto text = format(pending, titles);
		post(_settings.token, _settings.channelId, text, [=](bool ok, QString) {
			_pending.remove(pending.key);
			if (!ok) {
				return;
			}
			ensureDay(pending.day);
			_logged.emplace(pending.key);
			_inquiries[pending.senderId].push_back({
				pending.accountName,
				pending.accountId,
				pending.clock,
			});
			saveDay();
		});
	}

	[[nodiscard]] QString sourceLine(
			const QString &remark,
			const QStringList &titles) const {
		if (titles.isEmpty()) {
			return u"客户来源：未知，无共同群"_q;
		}
		auto chosen = QStringList();
		if (!remark.isEmpty()) {
			for (const auto &title : titles) {
				if (title.contains(remark, Qt::CaseInsensitive)) {
					chosen.push_back(title);
				}
			}
		}
		if (chosen.isEmpty()) {
			chosen = titles;
		}
		const auto joined = Escape(chosen.join(u"、"_q));
		return remark.isEmpty()
			? (u"客户来源：共同群："_q + joined)
			: (u"客户来源："_q + joined);
	}

	[[nodiscard]] QString format(
			const Pending &pending,
			const QStringList &titles) const {
		const auto profile = pending.username.isEmpty()
			? (u"tg://user?id="_q + pending.senderId)
			: (u"https://t.me/"_q + pending.username);
		const auto username = pending.username.isEmpty()
			? u"无用户名"_q
			: (u"@"_q + pending.username);
		auto lines = QStringList();
		lines.push_back(pending.topic
			? (u"#备注："_q + Escape(pending.groupTitle))
			: u"#备注：私聊"_q);
		lines.push_back(
			u"用户：<a href=\""_q
			+ Escape(profile)
			+ u"\">"_q
			+ Escape(pending.senderName)
			+ u"</a>（"_q
			+ Escape(username)
			+ u"｜ID: <code>"_q
			+ Escape(pending.senderId)
			+ u"</code>）"_q);
		lines.push_back(pending.remark.isEmpty()
			? (u"客服："_q
				+ Escape(pending.accountName)
				+ u"｜ID: <code>"_q
				+ Escape(pending.accountId)
				+ u"</code>"_q)
			: (u"客服："_q
				+ Escape(pending.accountName)
				+ u" "_q
				+ Escape(pending.remark)
				+ u"｜ID: <code>"_q
				+ Escape(pending.accountId)
				+ u"</code>"_q));
		lines.push_back(sourceLine(pending.remark, titles));
		lines.push_back(u"时间："_q + pending.stamp);
		auto earlier = QStringList();
		const auto found = _inquiries.find(pending.senderId);
		if (found != _inquiries.end()) {
			for (const auto &inquiry : found->second) {
				if (inquiry.accountId == pending.accountId) {
					continue;
				}
				earlier.push_back(
					Escape(inquiry.name)
					+ u"（"_q
					+ inquiry.time
					+ u"）"_q);
			}
		}
		if (!earlier.isEmpty()) {
			lines.push_back(u"今日已询："_q + earlier.join(u"、"_q));
		}
		return lines.join(u"\n"_q);
	}

	void post(
			const QString &token,
			const QString &channelId,
			const QString &text,
			Fn<void(bool, QString)> done) {
		if (token.isEmpty() || channelId.isEmpty()) {
			done(false, u"请填写 Bot Token 和频道 ID"_q);
			return;
		}
		auto request = QNetworkRequest(QUrl(
			u"https://api.telegram.org/bot"_q + token + u"/sendMessage"_q));
		request.setHeader(
			QNetworkRequest::ContentTypeHeader,
			u"application/json"_q);
		QJsonObject body;
		body.insert(u"chat_id"_q, channelId);
		body.insert(u"text"_q, text);
		body.insert(u"parse_mode"_q, u"HTML"_q);
		body.insert(u"disable_web_page_preview"_q, true);
		const auto reply = _network.post(
			request,
			QJsonDocument(body).toJson(QJsonDocument::Compact));
		QObject::connect(reply, &QNetworkReply::finished, this, [=] {
			const auto raw = reply->readAll();
			reply->deleteLater();
			const auto object = QJsonDocument::fromJson(raw).object();
			if (reply->error() == QNetworkReply::NoError
				&& object.value(u"ok"_q).toBool()) {
				done(true, QString());
				return;
			}
			auto error = object.value(u"description"_q).toString();
			if (error.isEmpty()) {
				error = reply->errorString();
			}
			done(false, error);
		});
	}

	void ensureDay(const QString &day) {
		if (_day == day) {
			return;
		}
		_day = day;
		_logged.clear();
		_inquiries.clear();
		saveDay();
	}

	void loadDay() {
		_day = Today();
		QFile file(DayPath());
		if (!file.open(QIODevice::ReadOnly)) {
			return;
		}
		const auto object = QJsonDocument::fromJson(file.readAll()).object();
		if (object.value(u"date"_q).toString() != _day) {
			return;
		}
		for (const auto &value : object.value(u"logged"_q).toArray()) {
			_logged.emplace(value.toString());
		}
		const auto inquiries = object.value(u"inquiries"_q).toObject();
		for (auto i = inquiries.begin(); i != inquiries.end(); ++i) {
			auto list = std::vector<Inquiry>();
			for (const auto &value : i.value().toArray()) {
				const auto item = value.toObject();
				list.push_back({
					item.value(u"name"_q).toString(),
					item.value(u"accountId"_q).toString(),
					item.value(u"time"_q).toString(),
				});
			}
			_inquiries.emplace(i.key(), std::move(list));
		}
	}

	void saveDay() const {
		QJsonObject object;
		object.insert(u"date"_q, _day);
		auto logged = QJsonArray();
		for (const auto &key : _logged) {
			logged.append(key);
		}
		object.insert(u"logged"_q, logged);
		QJsonObject inquiries;
		for (const auto &[senderId, list] : _inquiries) {
			auto array = QJsonArray();
			for (const auto &inquiry : list) {
				QJsonObject item;
				item.insert(u"name"_q, inquiry.name);
				item.insert(u"accountId"_q, inquiry.accountId);
				item.insert(u"time"_q, inquiry.time);
				array.append(item);
			}
			inquiries.insert(senderId, array);
		}
		object.insert(u"inquiries"_q, inquiries);
		QFile file(DayPath());
		if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
			return;
		}
		file.write(QJsonDocument(object).toJson(QJsonDocument::Compact));
	}

	Settings _settings;
	QString _day;
	base::flat_set<QString> _logged;
	base::flat_set<QString> _pending;
	base::flat_map<QString, std::vector<Inquiry>> _inquiries;
	base::flat_set<Main::Account*> _watched;
	base::flat_set<uint64> _sessions;
	QNetworkAccessManager _network;
	rpl::lifetime _lifetime;
	bool _started = false;

};

} // namespace

void Start() {
	Logger::instance().start();
}

void ShowSettings(not_null<Window::Controller*> window) {
	Start();
	window->showBox(Box([=](not_null<Ui::GenericBox*> box) {
		const auto current = Logger::instance().settings();
		box->setTitle(rpl::single(u"频道记录"_q));
		const auto enabled = box->addRow(object_ptr<Ui::Checkbox>(
			box,
			u"启用频道记录"_q,
			current.enabled,
			st::defaultBoxCheckbox));
		const auto token = box->addRow(object_ptr<Ui::InputField>(
			box,
			st::defaultInputField,
			rpl::single(u"Bot Token"_q),
			current.token));
		const auto channel = box->addRow(object_ptr<Ui::InputField>(
			box,
			st::defaultInputField,
			rpl::single(u"频道 ID"_q),
			current.channelId));
		const auto status = box->addRow(object_ptr<Ui::FlatLabel>(
			box,
			QString(),
			st::defaultFlatLabel));
		box->addLeftButton(rpl::single(u"测试发送"_q), [=] {
			status->setText(u"正在发送…"_q);
			Logger::instance().sendTest(
				token->getLastText(),
				channel->getLastText(),
				crl::guard(box, [=](bool ok, QString error) {
					status->setText(ok
						? u"测试发送成功"_q
						: (u"测试发送失败："_q + error));
				}));
		});
		box->addButton(rpl::single(u"保存"_q), [=] {
			Logger::instance().saveSettings({
				.enabled = enabled->checked(),
				.token = token->getLastText(),
				.channelId = channel->getLastText(),
			});
			box->closeBox();
		});
		box->addButton(rpl::single(u"取消"_q), [=] {
			box->closeBox();
		});
	}), Ui::LayerOption::KeepOther, anim::type::normal);
}

} // namespace Ayu::ChannelLog
