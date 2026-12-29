#include "ayu/features/account_import/account_import.h"

#include "ayu/features/account_cleaner/cleaner_config.h"
#include "ayu/libs/sqlite/sqlite3.h"
#include "config.h"
#include "core/application.h"
#include "core/utils.h"
#include "data/data_user.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "mtproto/sender.h"
#include "storage/details/storage_file_utilities.h"
#include "storage/details/storage_settings_scheme.h"
#include "storage/serialize_common.h"

#include <algorithm>

#include <QShortcut>
#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QMimeData>
#include <QtCore/QPointer>
#include <QtCore/QProcess>
#include <QtCore/QTemporaryDir>
#include <QtCore/QUrl>
#include <QtGui/QClipboard>
#include <QtGui/QDragEnterEvent>
#include <QtGui/QDragMoveEvent>
#include <QtGui/QDropEvent>
#include <QtGui/QKeyEvent>
#include <QtWidgets/QApplication>
#include <QtWidgets/QDialog>
#include <QtWidgets/QFileDialog>
#include <QtWidgets/QFrame>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QStyle>
#include <QtWidgets/QTextEdit>
#include <QtWidgets/QVBoxLayout>

namespace Ayu::AccountImport {
namespace {

using Ayu::AccountCleaner::Zh;

struct ImportedAuth {
	QByteArray authorization;
	quint64 userId = 0;
	QString label;
	QString format;
	QString display;
	QString error;
};

struct ScanBatch {
	std::vector<ImportedAuth> items;
	std::vector<std::shared_ptr<QTemporaryDir>> temps;
	QStringList usedSessions;
};

[[nodiscard]] QString DialogStyle() {
	return QString::fromUtf8(
		"QDialog { background: #e6eee8; color: #1c3328; }"
		"QLabel#title { font-size: 16px; font-weight: 700; color: #1c3328; }"
		"QLabel#hint { color: #6d7f74; font-size: 12px; }"
		"QPushButton#primary { background: #2e7d5a; color: white; border: 1px solid #266b4c; border-radius: 8px; font-weight: 700; min-height: 36px; max-height: 36px; }"
		"QPushButton#ghost { background: #ffffff; color: #2e7d5a; border: 1px solid #d6e0da; border-radius: 8px; font-weight: 700; min-height: 36px; max-height: 36px; }"
		"QFrame#dropIdle { border: 1.5px dashed #8cb8a2; border-radius: 10px; background: #ffffff; }"
		"QFrame#dropActive { border: 1.5px dashed #8cb8a2; border-radius: 10px; background: #f5faf7; }"
		"QFrame#resultCard { background: #ffffff; border: 1px solid #d6e0da; border-radius: 10px; }"
		"QLabel#pill { color: #2e7d5a; background: #eaf4ee; border: 1px solid #c3dccd; border-radius: 5px; padding: 2px 8px; }"
		"QLabel#statusPill { color: #1f6e43; background: #e6f4ec; border-radius: 8px; padding: 2px 8px; }"
		"QLabel#summary { color: #2e7d5a; font-weight: 700; }"
		"QTextEdit { background: white; border: none; color: #1c3328; }");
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

[[nodiscard]] QString DisplayFor(const ImportedAuth &item) {
	if (!item.display.isEmpty()) {
		return item.display;
	}
	if (item.userId) {
		return QString::number(item.userId);
	}
	return item.label;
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

[[nodiscard]] std::vector<ImportedAuth> ReadTdata(
		const QString &tdataPath,
		const QString &format) {
	using namespace Storage::details;
	auto result = std::vector<ImportedAuth>();
	FileReadDescriptor keyData;
	const auto keyName = u"key_"_q + cDataFile();
	if (!ReadFile(keyData, keyName, tdataPath)) {
		result.push_back(ImportedAuth{
			.label = tdataPath,
			.format = format,
			.error = Zh("找不到 key_datas，无法读取这个 tdata"),
		});
		return result;
	}
	QByteArray salt, keyEncrypted, infoEncrypted;
	keyData.stream >> salt >> keyEncrypted >> infoEncrypted;
	if (!CheckStreamStatus(keyData.stream) || salt.size() != LocalEncryptSaltSize) {
		result.push_back(ImportedAuth{
			.label = tdataPath,
			.format = format,
			.error = Zh("key_datas 已损坏"),
		});
		return result;
	}
	const auto passcodeKey = CreateLocalKey(QByteArray(), salt);
	EncryptedDescriptor keyInner;
	if (!DecryptLocal(keyInner, keyEncrypted, passcodeKey)) {
		result.push_back(ImportedAuth{
			.label = tdataPath,
			.format = format,
			.error = Zh("这个 tdata 设置了本地密码，当前只支持空密码"),
		});
		return result;
	}
	const auto key = Serialize::read<MTP::AuthKey::Data>(keyInner.stream);
	const auto localKey = std::make_shared<MTP::AuthKey>(key);
	EncryptedDescriptor info;
	if (!DecryptLocal(info, infoEncrypted, localKey)) {
		result.push_back(ImportedAuth{
			.label = tdataPath,
			.format = format,
			.error = Zh("无法解密账号列表"),
		});
		return result;
	}
	auto count = qint32();
	info.stream >> count;
	if (count <= 0 || count > Main::Domain::kPremiumMaxAccounts) {
		result.push_back(ImportedAuth{
			.label = tdataPath,
			.format = format,
			.error = Zh("账号数量无效"),
		});
		return result;
	}
	for (auto i = 0; i != count; ++i) {
		auto index = qint32();
		info.stream >> index;
		auto item = ImportedAuth();
		item.label = tdataPath + u" #"_q + QString::number(index);
		item.format = format;
		item.authorization = ReadAuthorization(
			tdataPath,
			localKey,
			index,
			&item.error);
		item.userId = UserIdFromAuthorization(item.authorization);
		item.display = item.userId
			? QString::number(item.userId)
			: item.label;
		result.push_back(std::move(item));
	}
	return result;
}

[[nodiscard]] QString FindTdataRoot(const QString &path) {
	const auto info = QFileInfo(path);
	if (!info.exists()) {
		return {};
	}
	const auto keyFile = u"/key_"_q + cDataFile() + u"s"_q;
	if (info.isDir() && QFileInfo::exists(path + keyFile)) {
		return path.endsWith('/') ? path : (path + '/');
	}
	const auto nested = path + u"/tdata"_q;
	if (QFileInfo(nested).isDir() && QFileInfo::exists(nested + keyFile)) {
		return nested + '/';
	}
	return {};
}

[[nodiscard]] QByteArray DecodeKeyText(QString text) {
	text = text.trimmed();
	if (text.size() == 512) {
		return QByteArray::fromHex(text.toLatin1());
	}
	return QByteArray::fromBase64(text.toLatin1());
}

[[nodiscard]] ImportedAuth ReadSessionFile(
		const QString &sessionPath,
		quint64 userId,
		const QString &label,
		const QString &format,
		const QString &display) {
	auto item = ImportedAuth{
		.userId = userId,
		.label = label,
		.format = format,
		.display = display,
	};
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
	if (item.display.isEmpty()) {
		item.display = item.userId
			? QString::number(item.userId)
			: QFileInfo(sessionPath).fileName();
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

[[nodiscard]] QString JsonDisplay(const QJsonObject &obj, const QString &path) {
	const auto phone = obj.value(u"phone"_q).toString().trimmed();
	if (!phone.isEmpty()) {
		return phone;
	}
	const auto username = obj.value(u"username"_q).toString().trimmed();
	if (!username.isEmpty()) {
		return username.startsWith(QChar('@')) ? username : (u"@"_q + username);
	}
	const auto name = (obj.value(u"first_name"_q).toString()
		+ ' '
		+ obj.value(u"last_name"_q).toString()).trimmed();
	if (!name.isEmpty()) {
		return name;
	}
	const auto id = JsonUserId(obj);
	return id ? QString::number(id) : QFileInfo(path).fileName();
}

[[nodiscard]] QString PairedSessionPath(const QString &jsonPath, const QJsonObject &obj) {
	auto sessionName = obj.value(u"session_file"_q).toString();
	if (sessionName.isEmpty()) {
		sessionName = QFileInfo(jsonPath).completeBaseName();
	}
	if (!sessionName.endsWith(u".session"_q)) {
		sessionName += u".session"_q;
	}
	return QFileInfo(jsonPath).dir().filePath(sessionName);
}

[[nodiscard]] ImportedAuth ReadJsonFile(
		const QString &path,
		const QString &format,
		QStringList *usedSessions) {
	auto item = ImportedAuth{
		.label = path,
		.format = format,
	};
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
	item.display = JsonDisplay(obj, path);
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
	const auto sessionPath = PairedSessionPath(path, obj);
	if (!QFileInfo::exists(sessionPath)) {
		item.error = Zh("找不到配对的 .session 文件");
		return item;
	}
	if (usedSessions) {
		usedSessions->push_back(QFileInfo(sessionPath).absoluteFilePath());
	}
	return ReadSessionFile(
		sessionPath,
		item.userId,
		path,
		format,
		item.display);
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

void ScanPath(const QString &path, const QString &zipFormat, ScanBatch &batch);

void ScanDirectory(const QString &path, const QString &zipFormat, ScanBatch &batch) {
	if (const auto root = FindTdataRoot(path); !root.isEmpty()) {
		const auto format = zipFormat.isEmpty() ? Zh("tdata") : zipFormat;
		auto parsed = ReadTdata(root, format);
		batch.items.insert(batch.items.end(), parsed.begin(), parsed.end());
		return;
	}
	const auto dir = QDir(path);
	if (!dir.exists()) {
		return;
	}
	auto jsonFiles = QStringList();
	auto sessionFiles = QStringList();
	for (const auto &entry : dir.entryInfoList(
			QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot)) {
		if (entry.isDir()) {
			if (!FindTdataRoot(entry.absoluteFilePath()).isEmpty()
				|| entry.fileName() != u"tdata"_q) {
				ScanDirectory(entry.absoluteFilePath(), zipFormat, batch);
			}
		} else if (entry.suffix().compare(u"zip"_q, Qt::CaseInsensitive) == 0) {
			ScanPath(entry.absoluteFilePath(), zipFormat, batch);
		} else if (entry.suffix().compare(u"json"_q, Qt::CaseInsensitive) == 0) {
			jsonFiles.push_back(entry.absoluteFilePath());
		} else if (entry.suffix().compare(u"session"_q, Qt::CaseInsensitive) == 0) {
			sessionFiles.push_back(entry.absoluteFilePath());
		}
	}
	const auto jsonFormat = Zh("JSON+Session");
	for (const auto &json : jsonFiles) {
		batch.items.push_back(ReadJsonFile(json, jsonFormat, &batch.usedSessions));
	}
	const auto sessionFormat = Zh("Session");
	for (const auto &session : sessionFiles) {
		if (batch.usedSessions.contains(QFileInfo(session).absoluteFilePath())) {
			continue;
		}
		batch.items.push_back(ReadSessionFile(
			session,
			0,
			session,
			sessionFormat,
			QString()));
	}
}

void ScanPath(const QString &path, const QString &zipFormat, ScanBatch &batch) {
	const auto info = QFileInfo(path);
	if (!info.exists()) {
		batch.items.push_back(ImportedAuth{
			.label = path,
			.format = Zh("文件"),
			.display = path,
			.error = Zh("路径不存在"),
		});
		return;
	}
	if (info.isDir()) {
		ScanDirectory(info.absoluteFilePath(), zipFormat, batch);
		return;
	}
	if (info.suffix().compare(u"zip"_q, Qt::CaseInsensitive) == 0) {
		auto temp = std::make_shared<QTemporaryDir>();
		QProcess process;
		process.start(
			u"tar"_q,
			{ u"-xf"_q, info.absoluteFilePath(), u"-C"_q, temp->path() });
		if (!temp->isValid()
			|| !process.waitForFinished(60000)
			|| process.exitCode() != 0) {
			batch.items.push_back(ImportedAuth{
				.label = path,
				.format = Zh("zip → tdata"),
				.display = info.fileName(),
				.error = Zh("无法解开 zip"),
			});
			return;
		}
		batch.temps.push_back(temp);
		ScanDirectory(temp->path(), Zh("zip → tdata"), batch);
		return;
	}
	if (info.suffix().compare(u"json"_q, Qt::CaseInsensitive) == 0) {
		batch.items.push_back(ReadJsonFile(
			info.absoluteFilePath(),
			Zh("JSON+Session"),
			&batch.usedSessions));
		return;
	}
	if (info.suffix().compare(u"session"_q, Qt::CaseInsensitive) == 0) {
		const auto absolute = info.absoluteFilePath();
		if (batch.usedSessions.contains(absolute)) {
			return;
		}
		batch.items.push_back(ReadSessionFile(
			absolute,
			0,
			absolute,
			Zh("Session"),
			QString()));
	}
}

[[nodiscard]] QString BadgeHtml(
		const QString &text,
		const QString &fg,
		const QString &bg) {
	return u"<span style=\"color:"_q
		+ fg
		+ u";background:"_q
		+ bg
		+ u";border-radius:6px;padding:1px 6px;\">"_q
		+ text.toHtmlEscaped()
		+ u"</span>"_q;
}

class ImportDialog final : public QDialog {
public:
	explicit ImportDialog(QWidget *parent)
	: QDialog(parent) {
		setWindowTitle(Zh("导入账号（直接登录）"));
		setStyleSheet(DialogStyle());
		setAcceptDrops(true);
		resize(520, 560);
		const auto root = new QVBoxLayout(this);
		root->setContentsMargins(12, 10, 12, 10);
		root->setSpacing(8);
		auto *title = new QLabel(Zh("导入账号"), this);
		title->setObjectName(u"title"_q);
		root->addWidget(title);
		auto *hint = new QLabel(
			Zh("支持 tdata 文件夹、含多个账号的目录、zip、JSON / Session。程序自动识别格式并导入到当前客户端左侧账号列表，已登录账号自动跳过。"),
			this);
		hint->setObjectName(u"hint"_q);
		hint->setWordWrap(true);
		root->addWidget(hint);

		const auto buttons = new QHBoxLayout();
		buttons->setSpacing(8);
		const auto folder = new QPushButton(Zh("选择文件夹"), this);
		const auto files = new QPushButton(Zh("选择文件"), this);
		folder->setObjectName(u"primary"_q);
		files->setObjectName(u"ghost"_q);
		buttons->addWidget(folder, 1);
		buttons->addWidget(files, 1);
		root->addLayout(buttons);

		_drop = new QFrame(this);
		_drop->setObjectName(u"dropIdle"_q);
		_drop->setAcceptDrops(true);
		_drop->installEventFilter(this);
		_drop->setMinimumHeight(180);
		_dropLayout = new QVBoxLayout(_drop);
		_dropLayout->setContentsMargins(16, 18, 16, 18);
		_dropLayout->setSpacing(8);
		_dropTitle = new QLabel(Zh("按 Ctrl+V 粘贴文件 / 文件夹，或直接拖到这里"), _drop);
		_dropTitle->setAlignment(Qt::AlignCenter);
		_dropTitle->setWordWrap(true);
		_dropHint = new QLabel(
			Zh("支持一次复制或拖入多个 tdata、zip、JSON / Session\n混合放入也能自动识别，无需手动区分格式"),
			_drop);
		_dropHint->setObjectName(u"hint"_q);
		_dropHint->setAlignment(Qt::AlignCenter);
		_dropHint->setWordWrap(true);
		const auto pills = new QHBoxLayout();
		pills->addStretch();
		for (const auto &text : {
			Zh("Ctrl + V 粘贴"),
			Zh("拖拽导入"),
			Zh("自动识别格式"),
		}) {
			auto *pill = new QLabel(text, _drop);
			pill->setObjectName(u"pill"_q);
			pills->addWidget(pill);
		}
		pills->addStretch();
		_dropLayout->addStretch();
		_dropLayout->addWidget(_dropTitle);
		_dropLayout->addWidget(_dropHint);
		_dropLayout->addLayout(pills);
		_dropLayout->addStretch();
		root->addWidget(_drop);

		_result = new QFrame(this);
		_result->setObjectName(u"resultCard"_q);
		_result->hide();
		const auto resultLayout = new QVBoxLayout(_result);
		resultLayout->setContentsMargins(10, 10, 10, 10);
		resultLayout->setSpacing(8);
		const auto header = new QHBoxLayout();
		auto *resultTitle = new QLabel(
			Zh("导入结果（直接写入当前客户端左侧列表）"),
			_result);
		_status = new QLabel(Zh("导入中"), _result);
		_status->setObjectName(u"statusPill"_q);
		header->addWidget(resultTitle, 1);
		header->addWidget(_status, 0, Qt::AlignRight);
		resultLayout->addLayout(header);
		_log = new QTextEdit(_result);
		_log->setReadOnly(true);
		resultLayout->addWidget(_log, 1);
		_summary = new QLabel(_result);
		_summary->setObjectName(u"summary"_q);
		resultLayout->addWidget(_summary);
		root->addWidget(_result, 1);

		connect(folder, &QPushButton::clicked, this, [=] { pickFolder(); });
		connect(files, &QPushButton::clicked, this, [=] { pickFiles(); });
		const auto paste = new QShortcut(QKeySequence::Paste, this);
		paste->setContext(Qt::WidgetWithChildrenShortcut);
		connect(paste, &QShortcut::activated, this, [=] { pasteClipboard(); });
	}

protected:
	bool eventFilter(QObject *watched, QEvent *event) override {
		if (watched == _drop
			&& (event->type() == QEvent::DragEnter
				|| event->type() == QEvent::DragMove)) {
			const auto mime = static_cast<QDropEvent*>(event)->mimeData();
			if (mime->hasUrls() || mime->hasText()) {
				event->accept();
				return true;
			}
		} else if (watched == _drop && event->type() == QEvent::Drop) {
			const auto drop = static_cast<QDropEvent*>(event);
			importPaths(pathsFromMime(drop->mimeData()));
			drop->acceptProposedAction();
			return true;
		}
		return QDialog::eventFilter(watched, event);
	}

	void dragEnterEvent(QDragEnterEvent *e) override {
		if (e->mimeData()->hasUrls() || e->mimeData()->hasText()) {
			e->acceptProposedAction();
		}
	}

	void dragMoveEvent(QDragMoveEvent *e) override {
		if (e->mimeData()->hasUrls() || e->mimeData()->hasText()) {
			e->acceptProposedAction();
		}
	}

	void dropEvent(QDropEvent *e) override {
		importPaths(pathsFromMime(e->mimeData()));
		e->acceptProposedAction();
	}

	void keyPressEvent(QKeyEvent *e) override {
		if (e->matches(QKeySequence::Paste)) {
			pasteClipboard();
			return;
		}
		QDialog::keyPressEvent(e);
	}

private:
	[[nodiscard]] QStringList pathsFromMime(const QMimeData *mime) const {
		auto paths = QStringList();
		if (!mime) {
			return paths;
		}
		for (const auto &url : mime->urls()) {
			const auto local = url.toLocalFile();
			if (!local.isEmpty()) {
				paths.push_back(local);
			}
		}
		if (paths.isEmpty() && mime->hasText()) {
			for (auto line : mime->text().split(QChar('\n'))) {
				line = line.trimmed();
				if (line.startsWith(QChar('"')) && line.endsWith(QChar('"'))) {
					line = line.mid(1, line.size() - 2);
				}
				if (!line.isEmpty() && QFileInfo::exists(line)) {
					paths.push_back(line);
				}
			}
		}
		return paths;
	}

	void pasteClipboard() {
		importPaths(pathsFromMime(QApplication::clipboard()->mimeData()));
	}

	void showActiveDrop() {
		_drop->setObjectName(u"dropActive"_q);
		_drop->setMinimumHeight(48);
		_drop->setMaximumHeight(56);
		_dropTitle->setText(Zh("继续按 Ctrl+V 粘贴，或拖入更多文件 / 文件夹"));
		_dropHint->hide();
		_drop->style()->unpolish(_drop);
		_drop->style()->polish(_drop);
		_result->show();
	}

	void appendResult(
			const QString &badge,
			const QString &fg,
			const QString &bg,
			const ImportedAuth &item,
			const QString &detail) {
		_log->append(
			BadgeHtml(badge, fg, bg)
			+ u" "_q
			+ item.format.toHtmlEscaped()
			+ u" · "_q
			+ DisplayFor(item).toHtmlEscaped()
			+ (detail.isEmpty()
				? QString()
				: (u" · "_q + detail.toHtmlEscaped())));
	}

	void finishOne(
			const ImportedAuth &item,
			int *ok,
			int *skipped,
			int *failed,
			Fn<void()> next) {
		if (!item.error.isEmpty() || item.authorization.isEmpty()) {
			++*failed;
			appendResult(
				Zh("失败"),
				u"#b42318"_q,
				u"#fdecea"_q,
				item,
				item.error);
			next();
			return;
		}
		if (AlreadyLoggedIn(item.userId)) {
			++*skipped;
			appendResult(
				Zh("跳过"),
				u"#7a6216"_q,
				u"#faf3dc"_q,
				item,
				Zh("已在列表"));
			next();
			return;
		}
		auto error = QString();
		const auto account = Core::App().domain().addImported(
			item.authorization,
			&error);
		if (!account) {
			++*failed;
			appendResult(
				Zh("失败"),
				u"#b42318"_q,
				u"#fdecea"_q,
				item,
				error);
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
				appendResult(
					Zh("失败"),
					u"#b42318"_q,
					u"#fdecea"_q,
					item,
					detail);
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
				appendResult(
					Zh("跳过"),
					u"#7a6216"_q,
					u"#faf3dc"_q,
					item,
					Zh("已在列表"));
				DropAccount(account);
				next();
				return;
			}
			account->local().writeMtpData();
			++*ok;
			auto shown = item;
			if (account->sessionExists()) {
				const auto user = account->session().user();
				shown.display = user->username().isEmpty()
					? user->name()
					: (u"@"_q + user->username());
				if (!user->phone().isEmpty()) {
					shown.display += u" · "_q + user->phone();
				}
			}
			appendResult(
				Zh("成功"),
				u"#1f6e43"_q,
				u"#e6f4ec"_q,
				shown,
				QString());
			next();
		});
	}

	void pumpQueue() {
		if (_busy || _queue.empty()) {
			if (!_busy && _recognized > 0) {
				_status->setText(Zh("已完成"));
				_summary->setText(Zh("本次共识别 %1 个：成功 %2 个，跳过 %3 个，失败 %4 个")
					.arg(_recognized)
					.arg(_ok)
					.arg(_skipped)
					.arg(_failed));
			}
			return;
		}
		_busy = true;
		_status->setText(Zh("导入中"));
		const auto item = _queue.front();
		_queue.erase(_queue.begin());
		const auto weak = QPointer<ImportDialog>(this);
		finishOne(item, &_ok, &_skipped, &_failed, [=] {
			if (!weak) {
				return;
			}
			_busy = false;
			pumpQueue();
		});
	}

	void importPaths(const QStringList &paths) {
		if (paths.isEmpty()) {
			return;
		}
		auto batch = ScanBatch();
		for (const auto &path : paths) {
			ScanPath(path, QString(), batch);
		}
		if (batch.items.empty()) {
			batch.items.push_back(ImportedAuth{
				.label = paths.join(u", "_q),
				.format = Zh("自动识别"),
				.display = paths.front(),
				.error = Zh("没有识别到可导入的账号"),
			});
		}
		showActiveDrop();
		_recognized += int(batch.items.size());
		_temps.insert(_temps.end(), batch.temps.begin(), batch.temps.end());
		_queue.insert(_queue.end(), batch.items.begin(), batch.items.end());
		pumpQueue();
	}

	void pickFolder() {
		const auto path = QFileDialog::getExistingDirectory(
			this,
			Zh("选择文件夹"));
		if (!path.isEmpty()) {
			importPaths({ path });
		}
	}

	void pickFiles() {
		const auto paths = QFileDialog::getOpenFileNames(
			this,
			Zh("选择文件"),
			QString(),
			Zh("账号文件 (*.zip *.json *.session);;所有文件 (*)"));
		if (!paths.isEmpty()) {
			importPaths(paths);
		}
	}

	QFrame *_drop = nullptr;
	QVBoxLayout *_dropLayout = nullptr;
	QLabel *_dropTitle = nullptr;
	QLabel *_dropHint = nullptr;
	QFrame *_result = nullptr;
	QLabel *_status = nullptr;
	QTextEdit *_log = nullptr;
	QLabel *_summary = nullptr;
	std::vector<ImportedAuth> _queue;
	std::vector<std::shared_ptr<QTemporaryDir>> _temps;
	int _recognized = 0;
	int _ok = 0;
	int _skipped = 0;
	int _failed = 0;
	bool _busy = false;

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
