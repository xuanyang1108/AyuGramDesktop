// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/account_remark/account_remark.h"

#include "settings.h"

#include <rpl/event_stream.h>
#include <rpl/filter.h>
#include <rpl/map.h>
#include <rpl/then.h>

#include <QtCore/QDataStream>
#include <QtCore/QFile>

#include <map>

namespace Ayu::AccountRemark {
namespace {

constexpr auto kMaxLength = 64;

struct State {
	std::map<uint64, QString> remarks;
	rpl::event_stream<uint64> changes;
	bool loaded = false;
};

[[nodiscard]] State &state() {
	static auto *const result = new State();
	return *result;
}

[[nodiscard]] QString FilePath() {
	return cWorkingDir() + u"tdata/ayu_account_remarks"_q;
}

void Load() {
	auto &data = state();
	if (data.loaded) {
		return;
	}
	data.loaded = true;
	QFile file(FilePath());
	if (!file.open(QIODevice::ReadOnly)) {
		return;
	}
	QDataStream stream(&file);
	stream.setVersion(QDataStream::Qt_5_15);
	auto version = qint32(0);
	auto count = qint32(0);
	stream >> version >> count;
	if (version != 1 || count < 0 || count > 1000) {
		return;
	}
	for (auto i = 0; i != count; ++i) {
		auto sessionId = quint64(0);
		auto text = QString();
		stream >> sessionId >> text;
		if (stream.status() != QDataStream::Ok) {
			data.remarks.clear();
			return;
		}
		text = text.trimmed().left(kMaxLength);
		if (!text.isEmpty()) {
			data.remarks.emplace(sessionId, text);
		}
	}
}

void Save() {
	const auto &remarks = state().remarks;
	QFile file(FilePath());
	if (!file.open(QIODevice::WriteOnly)) {
		return;
	}
	QDataStream stream(&file);
	stream.setVersion(QDataStream::Qt_5_15);
	stream << qint32(1) << qint32(remarks.size());
	for (const auto &[sessionId, text] : remarks) {
		stream << quint64(sessionId) << text;
	}
}

} // namespace

QString Get(uint64 sessionId) {
	Load();
	const auto i = state().remarks.find(sessionId);
	return (i == state().remarks.end()) ? QString() : i->second;
}

void Set(uint64 sessionId, const QString &text) {
	Load();
	const auto trimmed = text.trimmed().left(kMaxLength);
	auto &remarks = state().remarks;
	if (trimmed.isEmpty()) {
		if (!remarks.erase(sessionId)) {
			return;
		}
	} else {
		const auto i = remarks.find(sessionId);
		if (i != remarks.end() && i->second == trimmed) {
			return;
		}
		remarks.insert_or_assign(sessionId, trimmed);
	}
	Save();
	state().changes.fire_copy(sessionId);
}

rpl::producer<QString> Value(uint64 sessionId) {
	Load();
	return rpl::single(Get(sessionId)) | rpl::then(
		state().changes.events() | rpl::filter([=](uint64 id) {
			return id == sessionId;
		}) | rpl::map([=](uint64) {
			return Get(sessionId);
		}));
}

} // namespace Ayu::AccountRemark
