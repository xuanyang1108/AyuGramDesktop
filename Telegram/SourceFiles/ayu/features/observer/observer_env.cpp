// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/observer/observer_env.h"

#include "ayu/features/observer/observer_store.h"
#include "base/random.h"
#include "core/application.h"
#include "core/core_settings.h"
#include "settings.h"

#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QElapsedTimer>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtNetwork/QNetworkAccessManager>
#include <QtNetwork/QNetworkProxy>
#include <QtNetwork/QNetworkReply>
#include <QtNetwork/QNetworkRequest>

#include <array>

namespace Ayu::Observer {
namespace {

Config EnvConfig;
EnvStatus Status;
bool Loaded = false;

const auto kModels = std::array{
	"ThinkPad X1 Carbon Gen 11",
	"ThinkPad T14 Gen 4",
	"Dell XPS 15 9530",
	"Dell Latitude 7440",
	"HP Spectre x360 14",
	"HP EliteBook 840 G10",
	"Surface Laptop 5",
	"Surface Pro 9",
	"Lenovo Yoga 9i",
	"ASUS Zenbook 14 OLED",
	"Acer Swift Go 14",
	"MSI Prestige 14",
};

const auto kSystems = std::array{
	"Windows 10",
	"Windows 10 22H2",
	"Windows 11 22H2",
	"Windows 11 23H2",
	"Windows 11 24H2",
};

[[nodiscard]] bool ShouldSkipCloneName(const QString &name) {
	const auto lower = name.toLower();
	return (name == u"多开隔离"_q)
		|| (name == u"历史版本"_q)
		|| (lower == u"tdata"_q)
		|| (lower == u"tdummy"_q)
		|| (lower == u"log.txt"_q)
		|| (lower == u"observer.json"_q)
		|| (lower == u"observer_data.json"_q)
		|| (lower == u"observer_blacklist.json"_q)
		|| (lower == u"observer_export"_q)
		|| (lower == u"debuglogs"_q)
		|| (lower == u"tupdates"_q)
		|| lower.endsWith(u".csv"_q)
		|| lower.endsWith(u".dmp"_q)
		|| lower.endsWith(u".mdmp"_q)
		|| lower.endsWith(u".log"_q)
		|| lower.contains(u"crash"_q)
		|| lower.contains(u"export"_q)
		|| name.contains(u"导出"_q);
}

[[nodiscard]] bool IsRuntimeDirectory(const QString &name) {
	const auto lower = name.toLower();
	return (lower == u"modules"_q)
		|| (lower == u"platforms"_q)
		|| (lower == u"styles"_q)
		|| (lower == u"imageformats"_q)
		|| (lower == u"iconengines"_q)
		|| (lower == u"tls"_q)
		|| (lower == u"generic"_q)
		|| (lower == u"networkinformation"_q)
		|| (lower == u"sqldrivers"_q)
		|| (lower == u"multimedia"_q);
}

[[nodiscard]] bool IsRuntimeFile(const QString &name) {
	const auto lower = name.toLower();
	return lower.endsWith(u".exe"_q) || lower.endsWith(u".dll"_q);
}

void CopyRuntimeTree(const QString &from, const QString &to, bool nested) {
	QDir().mkpath(to);
	auto iterator = QDirIterator(
		from,
		QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot);
	while (iterator.hasNext()) {
		iterator.next();
		const auto info = iterator.fileInfo();
		const auto name = info.fileName();
		if (ShouldSkipCloneName(name)) {
			continue;
		}
		const auto dest = to + '/' + name;
		if (info.isDir()) {
			if (nested || IsRuntimeDirectory(name)) {
				CopyRuntimeTree(info.absoluteFilePath(), dest, true);
			}
		} else if (nested || IsRuntimeFile(name)) {
			QFile::copy(info.absoluteFilePath(), dest);
		}
	}
}

[[nodiscard]] QString IsolationRoot() {
	auto exe = QDir(cExeDir()).absolutePath();
	const auto parent = QFileInfo(exe).absolutePath();
	if (QFileInfo(parent).fileName() == u"多开隔离"_q) {
		return parent;
	}
	return exe + u"/多开隔离"_q;
}

} // namespace

void LoadEnv() {
	EnvConfig = LoadConfig();
	Loaded = true;
	Status.deviceModel = EnvConfig.identity.deviceModel;
	Status.killSwitch = EnvConfig.proxy.killSwitch;
	Status.proxyReady = !EnvConfig.proxy.host.empty() && EnvConfig.proxy.port > 0;
}

void ApplyEnv() {
	if (!Loaded) {
		LoadEnv();
	}
	if (!EnvConfig.identity.deviceModel.empty() && Core::IsAppLaunched()) {
		Core::App().settings().setCustomDeviceModel(
			QString::fromStdString(EnvConfig.identity.deviceModel));
	}
	if (!Core::IsAppLaunched()) {
		return;
	}
	const auto proxy = MakeProxyData(EnvConfig.proxy);
	if (EnvConfig.proxy.killSwitch) {
		if (proxy.valid()) {
			Core::App().setCurrentProxy(
				proxy,
				MTP::ProxyData::Settings::Enabled);
		} else {
			auto blocked = MTP::ProxyData();
			blocked.type = MTP::ProxyData::Type::Socks5;
			blocked.host = u"127.0.0.1"_q;
			blocked.port = 1;
			Core::App().setCurrentProxy(
				blocked,
				MTP::ProxyData::Settings::Enabled);
		}
	} else if (proxy.valid()) {
		Core::App().setCurrentProxy(
			proxy,
			MTP::ProxyData::Settings::Enabled);
	}
}

IdentitySettings CurrentIdentity() {
	if (!Loaded) {
		LoadEnv();
	}
	return EnvConfig.identity;
}

ProxySettings CurrentProxy() {
	if (!Loaded) {
		LoadEnv();
	}
	return EnvConfig.proxy;
}

bool KillSwitchEnabled() {
	return CurrentProxy().killSwitch;
}

bool HasCustomIdentity() {
	const auto identity = CurrentIdentity();
	return !identity.deviceModel.empty() || !identity.systemVersion.empty();
}

QString EffectiveDeviceModel(const QString &fallback) {
	const auto value = CurrentIdentity().deviceModel;
	return value.empty() ? fallback : QString::fromStdString(value);
}

QString EffectiveSystemVersion(const QString &fallback) {
	const auto value = CurrentIdentity().systemVersion;
	return value.empty() ? fallback : QString::fromStdString(value);
}

QString EffectiveLangCode(const QString &fallback) {
	const auto value = CurrentIdentity().langCode;
	return value.empty() ? fallback : QString::fromStdString(value);
}

MTP::ProxyData MakeProxyData(const ProxySettings &proxy) {
	auto result = MTP::ProxyData();
	switch (proxy.kind) {
	case ProxyKind::Http:
		result.type = MTP::ProxyData::Type::Http;
		break;
	case ProxyKind::Mtproto:
		result.type = MTP::ProxyData::Type::Mtproto;
		break;
	case ProxyKind::Socks5:
		result.type = MTP::ProxyData::Type::Socks5;
		break;
	}
	result.host = QString::fromStdString(proxy.host);
	result.port = uint32(std::max(proxy.port, 0));
	result.user = QString::fromStdString(proxy.user);
	result.password = QString::fromStdString(proxy.password);
	return result;
}

void SaveProxy(const ProxySettings &proxy) {
	if (!Loaded) {
		LoadEnv();
	}
	EnvConfig.proxy = proxy;
	auto stored = LoadConfig();
	stored.proxy = proxy;
	SaveConfig(stored);
	Status.killSwitch = proxy.killSwitch;
	Status.proxyReady = !proxy.host.empty() && proxy.port > 0;
	ApplyEnv();
}

void SaveIdentity(const IdentitySettings &identity) {
	if (!Loaded) {
		LoadEnv();
	}
	EnvConfig.identity = identity;
	auto stored = LoadConfig();
	stored.identity = identity;
	SaveConfig(stored);
	Status.deviceModel = identity.deviceModel;
	if (!identity.deviceModel.empty() && Core::IsAppLaunched()) {
		Core::App().settings().setCustomDeviceModel(
			QString::fromStdString(identity.deviceModel));
	}
}

IdentitySettings RandomIdentity() {
	auto identity = IdentitySettings();
	identity.deviceModel = kModels[base::RandomIndex(int(kModels.size()))];
	identity.systemVersion = kSystems[base::RandomIndex(int(kSystems.size()))];
	identity.langCode = "zh-hans";
	return identity;
}

void CheckProxy(Fn<void(EnvStatus)> done) {
	const auto proxy = CurrentProxy();
	Status.lastError.clear();
	Status.latencyMs = -1;
	if (proxy.host.empty() || proxy.port <= 0) {
		Status.lastError = "请先填写代理地址和端口";
		done(Status);
		return;
	}
	const auto manager = new QNetworkAccessManager();
	if (proxy.kind != ProxyKind::Mtproto) {
		auto network = QNetworkProxy();
		network.setType(proxy.kind == ProxyKind::Http
			? QNetworkProxy::HttpProxy
			: QNetworkProxy::Socks5Proxy);
		network.setHostName(QString::fromStdString(proxy.host));
		network.setPort(quint16(proxy.port));
		network.setUser(QString::fromStdString(proxy.user));
		network.setPassword(QString::fromStdString(proxy.password));
		manager->setProxy(network);
	}
	const auto timer = std::make_shared<QElapsedTimer>();
	timer->start();
	const auto reply = manager->get(QNetworkRequest(
		QUrl(u"http://ip-api.com/json/?fields=status,country,regionName,query"_q)));
	QObject::connect(reply, &QNetworkReply::finished, [=] {
		Status.latencyMs = int(timer->elapsed());
		if (reply->error() != QNetworkReply::NoError) {
			Status.lastError = reply->errorString().toStdString();
			Status.exitIp.clear();
			Status.region.clear();
		} else {
			const auto doc = QJsonDocument::fromJson(reply->readAll());
			const auto object = doc.object();
			Status.exitIp = object.value(u"query"_q).toString().toStdString();
			Status.region = (object.value(u"country"_q).toString()
				+ ' '
				+ object.value(u"regionName"_q).toString()).trimmed().toStdString();
			Status.proxyReady = !Status.exitIp.empty();
		}
		reply->deleteLater();
		manager->deleteLater();
		done(Status);
	});
}

EnvStatus CurrentStatus() {
	if (!Loaded) {
		LoadEnv();
	}
	Status.deviceModel = EnvConfig.identity.deviceModel;
	Status.killSwitch = EnvConfig.proxy.killSwitch;
	Status.proxyReady = !EnvConfig.proxy.host.empty() && EnvConfig.proxy.port > 0;
	return Status;
}

QString CloneInstance() {
	const auto current = QDir(cExeDir()).absolutePath();
	const auto root = IsolationRoot();
	if (!QDir().mkpath(root)) {
		return QString();
	}
	auto index = 2;
	auto dest = QString();
	while (true) {
		dest = root + u"/Account_%1"_q.arg(index, 2, 10, QChar('0'));
		if (!QDir(dest).exists()) {
			break;
		}
		++index;
		if (index > 99) {
			return QString();
		}
	}
	CopyRuntimeTree(current, dest, false);
	QFile portable(dest + u"/TelegramForcePortable"_q);
	if (portable.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		portable.write("1");
	}
	const auto identity = RandomIdentity();
	auto file = QFile(dest + u"/observer.json"_q);
	if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		const auto json = QString(
			"{\n"
			"  \"identity\": {\n"
			"    \"deviceModel\": \"%1\",\n"
			"    \"systemVersion\": \"%2\",\n"
			"    \"langCode\": \"zh-hans\"\n"
			"  },\n"
			"  \"proxy\": { \"killSwitch\": true }\n"
			"}\n")
			.arg(QString::fromStdString(identity.deviceModel))
			.arg(QString::fromStdString(identity.systemVersion));
		file.write(json.toUtf8());
	}
	return dest;
}

QString InstancePathLabel() {
	return QDir(InstanceDir()).absolutePath();
}

} // namespace Ayu::Observer
