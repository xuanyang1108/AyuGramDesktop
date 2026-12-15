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

};

} // namespace Mile
