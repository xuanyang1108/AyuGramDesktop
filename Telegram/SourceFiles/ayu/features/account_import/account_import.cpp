#include "ayu/features/account_import/account_import.h"

#include "ayu/features/account_cleaner/cleaner_config.h"
#include "ayu/libs/sqlite/sqlite3.h"
#include "config.h"
#include "core/application.h"
#include "core/utils.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "mtproto/sender.h"
#include "storage/details/storage_file_utilities.h"
#include "storage/details/storage_settings_scheme.h"
#include "storage/serialize_common.h"

#include <algorithm>

#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QPointer>
#include <QtCore/QProcess>
#include <QtCore/QTemporaryDir>
#include <QtWidgets/QDialog>
#include <QtWidgets/QFileDialog>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QTextEdit>
#include <QtWidgets/QVBoxLayout>

namespace Ayu::AccountImport {
namespace {

using Ayu::AccountCleaner::Zh;

struct ImportedAuth {
	QByteArray authorization;
	quint64 userId = 0;
	QString label;
	QString error;
};

[[nodiscard]] QString DialogStyle() {
	return QString::fromUtf8(
		"QDialog { background: #e6eee8; color: #1c3328; }"
		"QFrame#card { background: #ffffff; border: 1px solid #d6e0da; border-radius: 12px; }"
		"QLabel#title { font-size: 16px; font-weight: 600; color: #1c3328; }"
		"QLabel#hint { color: #6d7f74; font-size: 11px; }"
		"QPushButton#primary { background: #2e7d5a; color: white; border: none; border-radius: 8px; padding: 8px 12px; font-weight: 600; }"
		"QPushButton#ghost { background: #ffffff; color: #2e7d5a; border: 1px solid #d6e0da; border-radius: 8px; padding: 8px 12px; }"
		"QTextEdit { background: white; border: 1px solid #d6e0da; border-radius: 8px; padding: 4px; color: #1c3328; }");
}

[[nodiscard]] QByteArray SerializeAuthorization(
		quint64 userId,
		qint32 dcId,
		const QByteArray &key) {
	auto result = QByteArray();
	QDataStream stream(&result, QIODevice::WriteOnly);
	stream.setVersion(QDataStream::Qt_5_1);
	stream << quint64(~quint64(0)) << quint64(userId) << qint32(dcId);
	stream << qint32(1) << qint32(dcId);
	stream.writeRawData(key.constData(), key.size());
	stream << qint32(0);
	return result;
}

[[nodiscard]] quint64 UserIdFromAuthorization(const QByteArray &serialized) {
	QDataStream stream(serialized);
	stream.setVersion(QDataStream::Qt_5_1);
	auto legacyUserId = Serialize::read<qint32>(stream);
	auto legacyMainDcId = Serialize::read<qint32>(stream);
	if (((uint64(legacyUserId) << 32) | uint64(legacyMainDcId)) == ~uint64(0)) {
		return Serialize::read<quint64>(stream);
	}
	return quint64(uint32(legacyUserId));
}

[[nodiscard]] bool AlreadyLoggedIn(quint64 userId) {
	if (!userId) {
		return false;
	}
	for (const auto &[index, account] : Core::App().domain().accounts()) {
		if (account->sessionExists()
			&& account->session().userId().bare == userId) {
			return true;
		}
	}
	return false;
}

[[nodiscard]] Storage::FileKey DataNameKey(const QString &dataName) {
	const auto utf8 = dataName.toUtf8();
	Storage::FileKey hash[2] = { 0 };
	hashMd5(utf8.constData(), utf8.size(), hash);
	return hash[0];
}

[[nodiscard]] QString ComposeDataName(int index) {
	auto result = cDataFile();
	result.replace('#', QString());
	if (index > 0) {
		result += '#' + QString::number(index + 1);
	}
	return result;
}

[[nodiscard]] QByteArray ReadAuthorization(
		const QString &tdataPath,
		const MTP::AuthKeyPtr &localKey,
		int index,
		QString *error) {
	using namespace Storage::details;
	FileReadDescriptor mtp;
	const auto name = ToFilePart(DataNameKey(ComposeDataName(index)));
	if (!ReadEncryptedFile(mtp, name, tdataPath, localKey)) {
		if (error) {
			*error = Zh("无法读取账号授权文件");
		}
		return {};
	}
	while (!mtp.stream.atEnd()) {
		quint32 blockId = 0;
		mtp.stream >> blockId;
		if (!CheckStreamStatus(mtp.stream)) {
			break;
		}
		if (blockId == Storage::details::dbiMtpAuthorization) {
			auto serialized = QByteArray();
			mtp.stream >> serialized;
			if (CheckStreamStatus(mtp.stream) && !serialized.isEmpty()) {
				return serialized;
			}
			break;
		}
		if (error) {
			*error = Zh("授权文件格式无法识别");
		}
		return {};
	}
	if (error) {
		*error = Zh("授权文件里没有登录密钥");
	}
	return {};
}

[[nodiscard]] std::vector<ImportedAuth> ReadTdata(const QString &tdataPath) {
	using namespace Storage::details;
	auto result = std::vector<ImportedAuth>();
	FileReadDescriptor keyData;
	const auto keyName = u"key_"_q + cDataFile();
	if (!ReadFile(keyData, keyName, tdataPath)) {
		result.push_back(ImportedAuth{
			.error = Zh("找不到 key_datas，无法读取这个 tdata"),
			.label = tdataPath,
		});
		return result;
	}
	QByteArray salt, keyEncrypted, infoEncrypted;
	keyData.stream >> salt >> keyEncrypted >> infoEncrypted;
	if (!CheckStreamStatus(keyData.stream) || salt.size() != LocalEncryptSaltSize) {
		result.push_back(ImportedAuth{
			.error = Zh("key_datas 已损坏"),
			.label = tdataPath,
		});
		return result;
	}
	const auto passcodeKey = CreateLocalKey(QByteArray(), salt);
	EncryptedDescriptor keyInner;
	if (!DecryptLocal(keyInner, keyEncrypted, passcodeKey)) {
		result.push_back(ImportedAuth{
			.error = Zh("这个 tdata 设置了本地密码，当前只支持空密码"),
			.label = tdataPath,
		});
		return result;
	}
	const auto key = Serialize::read<MTP::AuthKey::Data>(keyInner.stream);
	const auto localKey = std::make_shared<MTP::AuthKey>(key);
	EncryptedDescriptor info;
	if (!DecryptLocal(info, infoEncrypted, localKey)) {
		result.push_back(ImportedAuth{
			.error = Zh("无法解密账号列表"),
			.label = tdataPath,
		});
		return result;
	}
	auto count = qint32();
	info.stream >> count;
	if (count <= 0 || count > Main::Domain::kPremiumMaxAccounts) {
		result.push_back(ImportedAuth{
			.error = Zh("账号数量无效"),
			.label = tdataPath,
		});
		return result;
	}
	for (auto i = 0; i != count; ++i) {
		auto index = qint32();
		info.stream >> index;
		auto item = ImportedAuth();
		item.label = tdataPath + u" #"_q + QString::number(index);
		item.authorization = ReadAuthorization(
			tdataPath,
			localKey,
			index,
			&item.error);
		item.userId = UserIdFromAuthorization(item.authorization);
		result.push_back(std::move(item));
	}
	return result;
}

[[nodiscard]] QString FindTdataRoot(const QString &path) {
	const auto info = QFileInfo(path);
	if (!info.exists()) {
		return {};
	}
	if (info.isDir() && QFileInfo::exists(path + u"/key_"_q + cDataFile() + u"s"_q)) {
		return path.endsWith('/') ? path : (path + '/');
	}
	const auto nested = path + u"/tdata"_q;
	if (QFileInfo(nested).isDir()
		&& QFileInfo::exists(nested + u"/key_"_q + cDataFile() + u"s"_q)) {
		return nested + '/';
	}
	return {};
}

[[nodiscard]] std::vector<QString> CollectTdataRoots(const QString &path) {
	auto roots = std::vector<QString>();
	if (const auto direct = FindTdataRoot(path); !direct.isEmpty()) {
		roots.push_back(direct);
		return roots;
	}
	const auto dir = QDir(path);
	if (!dir.exists()) {
		return roots;
	}
	for (const auto &entry : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
		if (const auto nested = FindTdataRoot(dir.filePath(entry)); !nested.isEmpty()) {
			roots.push_back(nested);
		}
	}
	return roots;
}

[[nodiscard]] QByteArray DecodeKeyText(QString text) {
	text = text.trimmed();
	if (text.size() == 512) {
		return QByteArray::fromHex(text.toLatin1());
	}
	const auto decoded = QByteArray::fromBase64(text.toLatin1());
	return decoded;
}

[[nodiscard]] ImportedAuth ReadSessionFile(
		const QString &sessionPath,
		quint64 userId,
		const QString &label) {
	auto item = ImportedAuth{ .userId = userId, .label = label };
	sqlite3 *db = nullptr;
	const auto path = sessionPath.toUtf8();
	if (sqlite3_open_v2(
			path.constData(),
			&db,
			SQLITE_OPEN_READONLY,
			nullptr) != SQLITE_OK) {
		item.error = Zh("无法打开 session 数据库");
		if (db) {
			sqlite3_close(db);
		}
		return item;
	}
	sqlite3_stmt *stmt = nullptr;
	if (sqlite3_prepare_v2(
			db,
			"SELECT dc_id, auth_key FROM sessions LIMIT 1",
			-1,
			&stmt,
			nullptr) != SQLITE_OK) {
		item.error = Zh("session 里没有 sessions 表");
		sqlite3_close(db);
		return item;
	}
	if (sqlite3_step(stmt) != SQLITE_ROW) {
		item.error = Zh("session 里没有登录密钥");
		sqlite3_finalize(stmt);
		sqlite3_close(db);
		return item;
	}
	const auto dcId = sqlite3_column_int(stmt, 0);
	const auto bytes = sqlite3_column_bytes(stmt, 1);
	const auto blob = static_cast<const char*>(sqlite3_column_blob(stmt, 1));
	auto key = QByteArray(blob, bytes);
	sqlite3_finalize(stmt);
	if (!item.userId) {
		sqlite3_stmt *userStmt = nullptr;
		if (sqlite3_prepare_v2(
				db,
				"SELECT user_id FROM sessions LIMIT 1",
				-1,
				&userStmt,
				nullptr) == SQLITE_OK
			&& sqlite3_step(userStmt) == SQLITE_ROW) {
			item.userId = quint64(sqlite3_column_int64(userStmt, 0));
		}
		if (userStmt) {
			sqlite3_finalize(userStmt);
		}
	}
	sqlite3_close(db);
	if (key.size() != 256 || dcId <= 0) {
		item.error = Zh("session 密钥长度或 dc_id 无效");
		return item;
	}
	item.authorization = SerializeAuthorization(item.userId, dcId, key);
	return item;
}

[[nodiscard]] quint64 JsonUserId(const QJsonObject &obj) {
	if (obj.contains(u"user_id"_q)) {
		return quint64(obj.value(u"user_id"_q).toDouble());
	}
	if (obj.contains(u"id"_q)) {
		return quint64(obj.value(u"id"_q).toDouble());
	}
	return 0;
}

[[nodiscard]] ImportedAuth ReadJsonFile(const QString &path) {
	auto item = ImportedAuth{ .label = path };
	auto file = QFile(path);
	if (!file.open(QIODevice::ReadOnly)) {
		item.error = Zh("无法打开 JSON");
		return item;
	}
	const auto doc = QJsonDocument::fromJson(file.readAll());
	if (!doc.isObject()) {
		item.error = Zh("JSON 格式无效");
		return item;
	}
	const auto obj = doc.object();
	item.userId = JsonUserId(obj);
	const auto keyText = obj.value(u"auth_key_hex"_q).toString().isEmpty()
		? obj.value(u"auth_key"_q).toString()
		: obj.value(u"auth_key_hex"_q).toString();
	const auto dcId = obj.value(u"dc_id"_q).toInt();
	if (!keyText.isEmpty() && dcId > 0) {
		const auto key = DecodeKeyText(keyText);
		if (key.size() != 256) {
			item.error = Zh("JSON 里的 auth_key 不是 256 字节");
			return item;
		}
		item.authorization = SerializeAuthorization(item.userId, dcId, key);
		return item;
	}
	auto sessionName = obj.value(u"session_file"_q).toString();
	if (sessionName.isEmpty()) {
		sessionName = QFileInfo(path).completeBaseName();
	}
	if (!sessionName.endsWith(u".session"_q)) {
		sessionName += u".session"_q;
	}
	const auto sessionPath = QFileInfo(path).dir().filePath(sessionName);
	if (!QFileInfo::exists(sessionPath)) {
		item.error = Zh("找不到配对的 .session 文件");
		return item;
	}
	return ReadSessionFile(sessionPath, item.userId, path);
}

void FetchSelfThen(
		not_null<Main::Account*> account,
		Fn<void(bool, QString)> done) {
	if (account->sessionExists()) {
		done(true, QString());
		return;
	}
	auto api = std::make_shared<MTP::Sender>(&account->mtp());
	api->request(MTPusers_GetUsers(
		MTP_vector<MTPInputUser>(1, MTP_inputUserSelf())
	)).done([=](const MTPVector<MTPUser> &result) {
		if (result.v.isEmpty()) {
			done(false, Zh("服务器没有返回账号资料"));
			return;
		}
		auto created = false;
		result.v.front().match([&](const MTPDuser &data) {
			if (!account->sessionExists()) {
				account->createSession(result.v.front());
			}
			created = account->sessionExists();
		}, [&](const MTPDuserEmpty &) {
		});
		done(created, created ? QString() : Zh("账号资料为空"));
	}).fail([=](const MTP::Error &error) {
		done(false, error.type());
	}).handleFloodErrors().send();
}

void DropAccount(not_null<Main::Account*> account) {
	account->removeLocal();
	if (!account->sessionExists()) {
		Core::App().domain().removeRedundantAccounts();
	}
}

class ImportDialog final : public QDialog {
public:
	explicit ImportDialog(QWidget *parent)
	: QDialog(parent) {
		setWindowTitle(Zh("导入账号文件（直接登录）"));
		setStyleSheet(DialogStyle());
		resize(460, 420);
		const auto root = new QVBoxLayout(this);
		root->setContentsMargins(12, 10, 12, 10);
		root->setSpacing(8);
		auto *title = new QLabel(Zh("导入账号文件（直接登录）"), this);
		title->setObjectName(u"title"_q);
		root->addWidget(title);
		auto *hint = new QLabel(
			Zh("支持 tdata 文件夹、含多个账号的目录、zip，以及 JSON / Session。已登录账号会跳过。"),
			this);
		hint->setObjectName(u"hint"_q);
		hint->setWordWrap(true);
		root->addWidget(hint);
		const auto tdata = new QPushButton(Zh("导入 tdata 文件夹 / 压缩包"), this);
		const auto json = new QPushButton(Zh("导入 JSON / Session 文件"), this);
		tdata->setObjectName(u"primary"_q);
		json->setObjectName(u"ghost"_q);
		root->addWidget(tdata);
		root->addWidget(json);
		_log = new QTextEdit(this);
		_log->setReadOnly(true);
		root->addWidget(_log, 1);
		connect(tdata, &QPushButton::clicked, this, [=] { pickTdata(); });
		connect(json, &QPushButton::clicked, this, [=] { pickJson(); });
	}

private:
	void append(const QString &line) {
		_log->append(line);
	}

	void finishOne(
			const ImportedAuth &item,
			int *ok,
			int *skipped,
			int *failed,
			Fn<void()> next) {
		if (!item.error.isEmpty() || item.authorization.isEmpty()) {
			++*failed;
			append(Zh("失败：%1（%2）").arg(item.label, item.error));
			next();
			return;
		}
		if (AlreadyLoggedIn(item.userId)) {
			++*skipped;
			append(Zh("已在列表 · 跳过：%1").arg(item.label));
			next();
			return;
		}
		auto error = QString();
		const auto account = Core::App().domain().addImported(
			item.authorization,
			&error);
		if (!account) {
			++*failed;
			append(Zh("失败：%1（%2）").arg(item.label, error));
			next();
			return;
		}
		account->local().writeMtpData();
		const auto userId = item.userId;
		const auto weak = QPointer<ImportDialog>(this);
		FetchSelfThen(account, [=](bool success, const QString &detail) {
			if (!weak) {
				return;
			}
			if (!success) {
				++*failed;
				append(Zh("失败：%1（%2）").arg(item.label, detail));
				DropAccount(account);
				next();
				return;
			}
			const auto loggedId = account->sessionExists()
				? account->session().userId().bare
				: userId;
			auto duplicate = false;
			for (const auto &[index, other] : Core::App().domain().accounts()) {
				if (other.get() != account
					&& other->sessionExists()
					&& loggedId
					&& other->session().userId().bare == loggedId) {
					duplicate = true;
					break;
				}
			}
			if (duplicate) {
				++*skipped;
				append(Zh("已在列表 · 跳过：%1").arg(item.label));
				DropAccount(account);
				next();
				return;
			}
			account->local().writeMtpData();
			++*ok;
			append(Zh("成功：%1").arg(item.label));
			next();
		});
	}

	void importItems(std::vector<ImportedAuth> items) {
		auto ok = std::make_shared<int>(0);
		auto skipped = std::make_shared<int>(0);
		auto failed = std::make_shared<int>(0);
		auto index = std::make_shared<int>(0);
		const auto next = std::make_shared<Fn<void()>>();
		*next = [=] {
			if (*index >= int(items.size())) {
				append(Zh("成功 %1 个，跳过 %2 个，失败 %3 个")
					.arg(*ok)
					.arg(*skipped)
					.arg(*failed));
				return;
			}
			const auto item = items[(*index)++];
			finishOne(item, ok.get(), skipped.get(), failed.get(), *next);
		};
		(*next)();
	}

	void pickTdata() {
		const auto path = QFileDialog::getExistingDirectory(
			this,
			Zh("选择 tdata 文件夹或上级目录"));
		auto chosen = path;
		if (chosen.isEmpty()) {
			chosen = QFileDialog::getOpenFileName(
				this,
				Zh("或选择 zip 压缩包"),
				QString(),
				Zh("Zip 压缩包 (*.zip)"));
		}
		if (chosen.isEmpty()) {
			return;
		}
		auto roots = std::vector<QString>();
		std::unique_ptr<QTemporaryDir> temp;
		if (chosen.endsWith(u".zip"_q, Qt::CaseInsensitive)) {
			temp = std::make_unique<QTemporaryDir>();
			QProcess process;
			process.start(u"tar"_q, { u"-xf"_q, chosen, u"-C"_q, temp->path() });
			if (!process.waitForFinished(60000) || process.exitCode() != 0) {
				append(Zh("失败：无法解开 zip"));
				append(Zh("成功 0 个，跳过 0 个，失败 1 个"));
				return;
			}
			roots = CollectTdataRoots(temp->path());
			QDirIterator it(
				temp->path(),
				QDir::Dirs | QDir::NoDotAndDotDot,
				QDirIterator::Subdirectories);
			while (it.hasNext()) {
				if (const auto nested = FindTdataRoot(it.next()); !nested.isEmpty()) {
					if (std::find(roots.begin(), roots.end(), nested) == roots.end()) {
						roots.push_back(nested);
					}
				}
			}
		} else {
			roots = CollectTdataRoots(chosen);
		}
		if (roots.empty()) {
			append(Zh("失败：没有找到可读取的 tdata"));
			append(Zh("成功 0 个，跳过 0 个，失败 1 个"));
			return;
		}
		auto items = std::vector<ImportedAuth>();
		for (const auto &root : roots) {
			auto parsed = ReadTdata(root);
			items.insert(items.end(), parsed.begin(), parsed.end());
		}
		_temp = std::move(temp);
		importItems(std::move(items));
	}

	void pickJson() {
		const auto paths = QFileDialog::getOpenFileNames(
			this,
			Zh("选择 JSON 或 Session 文件"),
			QString(),
			Zh("账号文件 (*.json *.session)"));
		if (paths.isEmpty()) {
			return;
		}
		auto items = std::vector<ImportedAuth>();
		auto seen = QStringList();
		for (const auto &path : paths) {
			if (path.endsWith(u".json"_q, Qt::CaseInsensitive)) {
				items.push_back(ReadJsonFile(path));
				seen.push_back(QFileInfo(path).completeBaseName());
			}
		}
		for (const auto &path : paths) {
			if (!path.endsWith(u".session"_q, Qt::CaseInsensitive)) {
				continue;
			}
			if (seen.contains(QFileInfo(path).completeBaseName())) {
				continue;
			}
			items.push_back(ReadSessionFile(path, 0, path));
		}
		importItems(std::move(items));
	}

	QTextEdit *_log = nullptr;
	std::unique_ptr<QTemporaryDir> _temp;

};

QPointer<ImportDialog> ShownDialog;

} // namespace

void ShowImportDialog(QWidget *parent) {
	if (ShownDialog) {
		ShownDialog->raise();
		ShownDialog->activateWindow();
		return;
	}
	const auto dialog = new ImportDialog(parent);
	dialog->setAttribute(Qt::WA_DeleteOnClose);
	ShownDialog = dialog;
	dialog->show();
}

} // namespace Ayu::AccountImport
