// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/account_import.h"

#include "ayu/libs/json.hpp"
#include "ayu/libs/sqlite/sqlite3.h"
#include "core/application.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "mtproto/mtproto_auth_key.h"
#include "config.h"
#include "storage/details/storage_file_utilities.h"
#include "storage/details/storage_settings_scheme.h"
#include "storage/serialize_common.h"
#include "storage/storage_account.h"
#include "window/window_session_controller.h"

#include <QtCore/QCryptographicHash>

#include <QtCore/QDataStream>
#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QMimeData>
#include <QtCore/QTemporaryDir>
#include <QtCore/QRegularExpression>
#include <QtGui/QClipboard>
#include <QtGui/QDragEnterEvent>
#include <QtGui/QDropEvent>
#include <QtGui/QGuiApplication>
#include <QtGui/QKeyEvent>
#include <QtWidgets/QDialog>
#include <QtWidgets/QFileDialog>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QListWidget>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QVBoxLayout>

#include <minizip/unzip.h>

#include <cstring>

namespace Ayu {
namespace {

constexpr auto kWideIdsTag = quint64(0xFFFFFFFFFFFFFFFFULL);

struct FoundAccount {
	QString source;
	QString sessionPath;
	QString jsonPath;
	QString tdataPath;
};

[[nodiscard]] QByteArray SerializeAuth(
		quint64 userId,
		qint32 dcId,
		const QByteArray &authKey) {
	auto result = QByteArray();
	QDataStream stream(&result, QIODevice::WriteOnly);
	stream.setVersion(QDataStream::Qt_5_1);
	stream << kWideIdsTag << userId << dcId;
	stream << qint32(1);
	stream << dcId;
	stream.writeRawData(authKey.constData(), authKey.size());
	stream << qint32(0);
	return result;
}

[[nodiscard]] bool AlreadyLoggedIn(quint64 userId, const QByteArray &authKey) {
	if (!Core::App().domain().started()) {
		return false;
	}
	for (const auto account : Core::App().domain().orderedAccounts()) {
		if (!account->sessionExists()) {
			continue;
		}
		if (userId && account->session().userId().bare == userId) {
			return true;
		}
		const auto serialized = account->serializeMtpAuthorization();
		if (!authKey.isEmpty() && serialized.contains(authKey)) {
			return true;
		}
	}
	return false;
}

[[nodiscard]] QByteArray ReadSessionKey(
		const QString &path,
		qint32 &dcId,
		quint64 &userId) {
	sqlite3 *db = nullptr;
	if (sqlite3_open_v2(
			path.toUtf8().constData(),
			&db,
			SQLITE_OPEN_READONLY,
			nullptr) != SQLITE_OK) {
		if (db) {
			sqlite3_close(db);
		}
		return {};
	}
	auto key = QByteArray();
	const auto read = [&](const char *sql) {
		sqlite3_stmt *stmt = nullptr;
		if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
			return;
		}
		if (sqlite3_step(stmt) == SQLITE_ROW) {
			dcId = sqlite3_column_int(stmt, 0);
			const auto bytes = sqlite3_column_blob(stmt, 1);
			const auto size = sqlite3_column_bytes(stmt, 1);
			if (bytes && size == MTP::AuthKey::kSize) {
				key = QByteArray(static_cast<const char*>(bytes), size);
			}
			if (sqlite3_column_count(stmt) > 2
				&& sqlite3_column_type(stmt, 2) != SQLITE_NULL) {
				userId = quint64(sqlite3_column_int64(stmt, 2));
			}
		}
		sqlite3_finalize(stmt);
	};
	read("SELECT dc_id, auth_key, user_id FROM sessions LIMIT 1");
	if (key.isEmpty()) {
		read("SELECT dc_id, auth_key FROM sessions LIMIT 1");
	}
	sqlite3_close(db);
	return key;
}

void CollectPath(const QString &path, std::vector<FoundAccount> &found);

void CollectZip(const QString &path, std::vector<FoundAccount> &found) {
	const auto zip = unzOpen(path.toUtf8().constData());
	if (!zip) {
		return;
	}
	QTemporaryDir temp;
	if (!temp.isValid()) {
		unzClose(zip);
		return;
	}
	if (unzGoToFirstFile(zip) == UNZ_OK) {
		do {
			char name[512] = {};
			unz_file_info info = {};
			if (unzGetCurrentFileInfo(
					zip,
					&info,
					name,
					sizeof(name),
					nullptr,
					0,
					nullptr,
					0) != UNZ_OK) {
				continue;
			}
			const auto relative = QString::fromUtf8(name);
			const auto target = temp.path() + u"/"_q + relative;
			if (relative.endsWith(u'/')) {
				QDir().mkpath(target);
				continue;
			}
			QDir().mkpath(QFileInfo(target).absolutePath());
			if (unzOpenCurrentFile(zip) != UNZ_OK) {
				continue;
			}
			auto out = QFile(target);
			if (out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
				char buffer[8192];
				auto read = 0;
				while ((read = unzReadCurrentFile(zip, buffer, sizeof(buffer))) > 0) {
					out.write(buffer, read);
				}
			}
			unzCloseCurrentFile(zip);
		} while (unzGoToNextFile(zip) == UNZ_OK);
	}
	unzClose(zip);
	CollectPath(temp.path(), found);
}

void CollectPath(const QString &path, std::vector<FoundAccount> &found) {
	const auto info = QFileInfo(path);
	if (!info.exists()) {
		return;
	}
	if (info.isFile()) {
		const auto suffix = info.suffix().toLower();
		if (suffix == u"zip"_q) {
			CollectZip(info.absoluteFilePath(), found);
			return;
		}
		if (suffix == u"session"_q) {
			auto item = FoundAccount();
			item.source = info.absoluteFilePath();
			item.sessionPath = info.absoluteFilePath();
			const auto json = info.absolutePath()
				+ u"/"_q
				+ info.completeBaseName()
				+ u".json"_q;
			if (QFile::exists(json)) {
				item.jsonPath = json;
			}
			found.push_back(item);
		}
		return;
	}
	const auto dir = info.absoluteFilePath();
	if (QFileInfo(dir + u"/key_datas"_q).exists()
		|| QDir(dir).dirName() == u"tdata"_q) {
		auto item = FoundAccount();
		item.source = dir;
		item.tdataPath = dir;
		found.push_back(item);
	}
	QDirIterator it(
		dir,
		QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot,
		QDirIterator::Subdirectories);
	while (it.hasNext()) {
		const auto child = it.next();
		const auto childInfo = QFileInfo(child);
		if (childInfo.isDir()
			&& (childInfo.fileName() == u"tdata"_q
				|| QFileInfo(child + u"/key_datas"_q).exists())) {
			auto item = FoundAccount();
			item.source = child;
			item.tdataPath = child;
			found.push_back(item);
		} else if (childInfo.isFile()) {
			const auto suffix = childInfo.suffix().toLower();
			if (suffix == u"session"_q || suffix == u"zip"_q) {
				CollectPath(child, found);
			}
		}
	}
}

[[nodiscard]] quint64 DataNameKey(const QString &dataName) {
	const auto hash = QCryptographicHash::hash(
		dataName.toUtf8(),
		QCryptographicHash::Md5);
	auto key = quint64(0);
	memcpy(&key, hash.constData(), sizeof(key));
	return key;
}

[[nodiscard]] QString ComposeDataName(int index) {
	return (index > 0)
		? u"#"_q + QString::number(index + 1)
		: QString();
}

[[nodiscard]] std::vector<QByteArray> ReadTdataAuth(const QString &tdataPath) {
	auto result = std::vector<QByteArray>();
	auto base = tdataPath;
	if (!base.endsWith(u'/')) {
		base += u'/';
	}
	using namespace Storage::details;
	FileReadDescriptor keyData;
	if (!ReadFile(keyData, u"key_data"_q, base)) {
		return result;
	}
	QByteArray salt, keyEncrypted, infoEncrypted;
	keyData.stream >> salt >> keyEncrypted >> infoEncrypted;
	if (salt.size() != LocalEncryptSaltSize) {
		return result;
	}
	const auto passKey = CreateLocalKey(QByteArray(), salt);
	EncryptedDescriptor keyInner, info;
	if (!DecryptLocal(keyInner, keyEncrypted, passKey)) {
		return result;
	}
	const auto keyBytes = Serialize::read<MTP::AuthKey::Data>(keyInner.stream);
	const auto localKey = std::make_shared<MTP::AuthKey>(keyBytes);
	if (!DecryptLocal(info, infoEncrypted, localKey)) {
		return result;
	}
	auto count = qint32(0);
	info.stream >> count;
	if (count <= 0 || count > 200) {
		return result;
	}
	for (auto i = 0; i != count; ++i) {
		auto index = qint32(0);
		info.stream >> index;
		if (index < 0) {
			continue;
		}
		FileReadDescriptor mtp;
		const auto name = ToFilePart(DataNameKey(ComposeDataName(index)));
		if (!ReadEncryptedFile(mtp, name, base, localKey)) {
			continue;
		}
		while (!mtp.stream.atEnd()) {
			quint32 blockId = 0;
			mtp.stream >> blockId;
			if (blockId == quint32(dbiMtpAuthorization)) {
				auto serialized = QByteArray();
				mtp.stream >> serialized;
				if (!serialized.isEmpty()) {
					result.push_back(serialized);
				}
				break;
			}
			break;
		}
	}
	return result;
}

[[nodiscard]] QString ImportSerialized(const QByteArray &serialized) {
	if (serialized.isEmpty()) {
		return u"失败（授权数据为空）"_q;
	}
	if (AlreadyLoggedIn(0, serialized.mid(20, MTP::AuthKey::kSize))) {
		return u"跳过（已登录）"_q;
	}
	const auto account = Core::App().domain().addImported(serialized);
	return account ? u"成功"_q : u"失败（账号数量已达上限）"_q;
}

[[nodiscard]] QString ImportOne(const FoundAccount &item) {
	if (!item.tdataPath.isEmpty()) {
		const auto auths = ReadTdataAuth(item.tdataPath);
		if (auths.empty()) {
			return u"失败（无法读取 tdata 授权，可能设置了本地密码）"_q;
		}
		auto notes = QStringList();
		for (const auto &auth : auths) {
			notes.push_back(ImportSerialized(auth));
		}
		return notes.join(u"，"_q);
	}
	auto dcId = qint32(0);
	auto userId = quint64(0);
	const auto key = ReadSessionKey(item.sessionPath, dcId, userId);
	if (key.size() != MTP::AuthKey::kSize || dcId <= 0) {
		return u"失败（无法读取 session 授权）"_q;
	}
	if (!item.jsonPath.isEmpty()) {
		auto file = QFile(item.jsonPath);
		if (file.open(QIODevice::ReadOnly)) {
			try {
				const auto json = nlohmann::json::parse(
					file.readAll().toStdString());
				if (json.contains("user_id")) {
					userId = json.value("user_id", userId);
				} else if (json.contains("id")) {
					userId = json.value("id", userId);
				}
			} catch (...) {
			}
		}
	}
	if (AlreadyLoggedIn(userId, key)) {
		return u"跳过（已登录）"_q;
	}
	const auto serialized = SerializeAuth(userId, dcId, key);
	const auto account = Core::App().domain().addImported(serialized);
	if (!account) {
		return u"失败（账号数量已达上限）"_q;
	}
	return u"成功"_q;
}

class DropArea final : public QLabel {
public:
	explicit DropArea(QWidget *parent) : QLabel(parent) {
		setAcceptDrops(true);
		setAlignment(Qt::AlignCenter);
		setWordWrap(true);
		setMinimumHeight(140);
		setText(u"拖入文件夹、文件或 zip，或按 Ctrl+V 粘贴路径"_q);
		setStyleSheet(
			u"background: white; border: 1px dashed #9bb5a8; border-radius: 8px;"_q);
	}

	Fn<void(QStringList)> chosen;

protected:
	void dragEnterEvent(QDragEnterEvent *e) override {
		if (e->mimeData()->hasUrls() || e->mimeData()->hasText()) {
			e->acceptProposedAction();
		}
	}
	void dropEvent(QDropEvent *e) override {
		auto paths = QStringList();
		for (const auto &url : e->mimeData()->urls()) {
			paths.push_back(url.toLocalFile());
		}
		if (paths.isEmpty() && e->mimeData()->hasText()) {
			paths = e->mimeData()->text().split(u'\n', Qt::SkipEmptyParts);
		}
		if (chosen) {
			chosen(paths);
		}
	}
	void keyPressEvent(QKeyEvent *e) override {
		if (e->matches(QKeySequence::Paste)) {
			const auto mime = QGuiApplication::clipboard()->mimeData();
			auto paths = QStringList();
			if (mime) {
				for (const auto &url : mime->urls()) {
					paths.push_back(url.toLocalFile());
				}
				if (paths.isEmpty() && mime->hasText()) {
					paths = mime->text().split(
						QRegularExpression(u"[\\r\\n]+"_q),
						Qt::SkipEmptyParts);
				}
			}
			if (chosen) {
				chosen(paths);
			}
			return;
		}
		QLabel::keyPressEvent(e);
	}
};

} // namespace

void ShowAccountImport(not_null<Window::SessionController*> controller) {
	const auto dialog = new QDialog(controller->widget());
	dialog->setAttribute(Qt::WA_DeleteOnClose);
	dialog->setWindowTitle(u"导入账号"_q);
	dialog->resize(460, 420);
	const auto layout = new QVBoxLayout(dialog);
	const auto actions = new QHBoxLayout();
	const auto folder = new QPushButton(u"选择文件夹"_q, dialog);
	const auto file = new QPushButton(u"选择文件"_q, dialog);
	actions->addWidget(folder);
	actions->addWidget(file);
	layout->addLayout(actions);
	const auto drop = new DropArea(dialog);
	drop->setFocusPolicy(Qt::StrongFocus);
	layout->addWidget(drop);
	const auto results = new QListWidget(dialog);
	layout->addWidget(results, 1);
	const auto run = [=](const QStringList &paths) {
		auto found = std::vector<FoundAccount>();
		for (const auto &path : paths) {
			CollectPath(path.trimmed(), found);
		}
		if (found.empty()) {
			results->addItem(u"失败（没有识别到可导入的账号）"_q);
			return;
		}
		for (const auto &item : found) {
			results->addItem(item.source + u" · "_q + ImportOne(item));
		}
	};
	drop->chosen = run;
	folder->connect(folder, &QPushButton::clicked, dialog, [=] {
		const auto path = QFileDialog::getExistingDirectory(
			dialog,
			u"选择文件夹"_q);
		if (!path.isEmpty()) {
			run({ path });
		}
	});
	file->connect(file, &QPushButton::clicked, dialog, [=] {
		const auto paths = QFileDialog::getOpenFileNames(
			dialog,
			u"选择文件"_q,
			QString(),
			u"账号文件 (*.session *.zip *.json);;所有文件 (*)"_q);
		if (!paths.isEmpty()) {
			run(paths);
		}
	});
	dialog->show();
	drop->setFocus();
}

} // namespace Ayu
