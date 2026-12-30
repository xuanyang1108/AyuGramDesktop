// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/account_import/account_import.h"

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
#include "storage/storage_account.h"
#include "ui/painter.h"
#include "ui/rp_widget.h"

#include <algorithm>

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
#include <QtGui/QDropEvent>
#include <QtGui/QKeyEvent>
#include <QtGui/QPainterPath>
#include <QtWidgets/QAbstractButton>
#include <QtWidgets/QApplication>
#include <QtWidgets/QDialog>
#include <QtWidgets/QFileDialog>
#include <QtWidgets/QFrame>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QStyle>
#include <QtWidgets/QVBoxLayout>

namespace Ayu::AccountImport {
namespace {

struct ImportedAuth {
	QByteArray authorization;
	quint64 userId = 0;
	QString label;
	QString error;
};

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
			*error = u"无法读取账号授权文件"_q;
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
			*error = u"授权文件格式无法识别"_q;
		}
		return {};
	}
	if (error) {
		*error = u"授权文件里没有登录密钥"_q;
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
			.label = tdataPath,
			.error = u"找不到 key_datas，无法读取这个 tdata"_q,
		});
		return result;
	}
	QByteArray salt, keyEncrypted, infoEncrypted;
	keyData.stream >> salt >> keyEncrypted >> infoEncrypted;
	if (!CheckStreamStatus(keyData.stream) || salt.size() != LocalEncryptSaltSize) {
		result.push_back(ImportedAuth{
			.label = tdataPath,
			.error = u"key_datas 已损坏"_q,
		});
		return result;
	}
	const auto passcodeKey = CreateLocalKey(QByteArray(), salt);
	EncryptedDescriptor keyInner;
	if (!DecryptLocal(keyInner, keyEncrypted, passcodeKey)) {
		result.push_back(ImportedAuth{
			.label = tdataPath,
			.error = u"这个 tdata 设置了本地密码，当前只支持空密码"_q,
		});
		return result;
	}
	const auto key = Serialize::read<MTP::AuthKey::Data>(keyInner.stream);
	const auto localKey = std::make_shared<MTP::AuthKey>(key);
	EncryptedDescriptor info;
	if (!DecryptLocal(info, infoEncrypted, localKey)) {
		result.push_back(ImportedAuth{
			.label = tdataPath,
			.error = u"无法解密账号列表"_q,
		});
		return result;
	}
	auto count = qint32();
	info.stream >> count;
	if (count <= 0 || count > Main::Domain::kPremiumMaxAccounts) {
		result.push_back(ImportedAuth{
			.label = tdataPath,
			.error = u"账号数量无效"_q,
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

void CollectTdataRootsInto(const QString &path, std::vector<QString> &roots) {
	if (const auto direct = FindTdataRoot(path); !direct.isEmpty()) {
		if (std::find(roots.begin(), roots.end(), direct) == roots.end()) {
			roots.push_back(direct);
		}
		return;
	}
	const auto dir = QDir(path);
	if (!dir.exists()) {
		return;
	}
	for (const auto &entry : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
		CollectTdataRootsInto(dir.filePath(entry), roots);
	}
}

[[nodiscard]] std::vector<QString> CollectTdataRoots(const QString &path) {
	auto roots = std::vector<QString>();
	CollectTdataRootsInto(path, roots);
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
		item.error = u"无法打开 session 数据库"_q;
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
		item.error = u"session 里没有 sessions 表"_q;
		sqlite3_close(db);
		return item;
	}
	if (sqlite3_step(stmt) != SQLITE_ROW) {
		item.error = u"session 里没有登录密钥"_q;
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
		item.error = u"session 密钥长度或 dc_id 无效"_q;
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
		item.error = u"无法打开 JSON"_q;
		return item;
	}
	const auto doc = QJsonDocument::fromJson(file.readAll());
	if (!doc.isObject()) {
		item.error = u"JSON 格式无效"_q;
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
			item.error = u"JSON 里的 auth_key 不是 256 字节"_q;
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
		item.error = u"找不到配对的 .session 文件"_q;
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
			done(false, u"服务器没有返回账号资料"_q);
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
		done(created, created ? QString() : u"账号资料为空"_q);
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

class ImportButton final : public QAbstractButton {
public:
	ImportButton(QWidget *parent, const QString &text, bool primary)
	: QAbstractButton(parent)
	, _primary(primary) {
		setText(text);
		setCursor(Qt::PointingHandCursor);
		setMinimumHeight(36);
		setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		Painter p(this);
		PainterHighQualityEnabler hq(p);
		auto path = QPainterPath();
		path.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
		p.fillPath(path, _primary ? QColor(0x2E, 0x7D, 0x5A) : QColor(0xFF, 0xFF, 0xFF));
		p.setPen(_primary ? QColor(0x2E, 0x7D, 0x5A) : QColor(0xD6, 0xE0, 0xDA));
		p.drawPath(path);
		p.setPen(_primary ? QColor(0xFF, 0xFF, 0xFF) : QColor(0x2E, 0x7D, 0x5A));
		p.drawText(rect(), Qt::AlignCenter, text());
	}

private:
	bool _primary = false;

};

class DropZone final : public Ui::RpWidget {
public:
	explicit DropZone(QWidget *parent) : RpWidget(parent) {
		setAcceptDrops(true);
		setMinimumHeight(220);
	}

	void setCompact(bool compact) {
		_compact = compact;
		setMinimumHeight(compact ? 44 : 220);
		update();
	}

	void setDropHandler(Fn<void(QStringList)> handler) {
		_handler = std::move(handler);
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		Painter p(this);
		PainterHighQualityEnabler hq(p);
		p.fillRect(rect(), QColor(0xFF, 0xFF, 0xFF));
		QPen pen(QColor(0x2E, 0x7D, 0x5A), 1.2, Qt::DashLine);
		p.setPen(pen);
		p.setBrush(Qt::NoBrush);
		p.drawRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 10, 10);
		p.setPen(QColor(0x1C, 0x33, 0x28));
		if (_compact) {
			p.drawText(rect(), Qt::AlignCenter, u"继续按 Ctrl+V 粘贴，或拖入更多文件 / 文件夹"_q);
			return;
		}
		auto title = font();
		title.setBold(true);
		p.setFont(title);
		p.drawText(rect().adjusted(16, 48, -16, 0), Qt::AlignHCenter | Qt::AlignTop,
			u"按 Ctrl+V 粘贴文件 / 文件夹，或直接拖到这里"_q);
		p.setFont(font());
		p.setPen(QColor(0x6D, 0x7F, 0x74));
		p.drawText(rect().adjusted(24, 84, -24, 0), Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap,
			u"支持一次复制或拖入多个 tdata、.zip、JSON / Session，混合放入也能自动识别，无需手动区分格式"_q);
	}

	void dragEnterEvent(QDragEnterEvent *e) override {
		if (e->mimeData()->hasUrls() || e->mimeData()->hasText()) {
			e->acceptProposedAction();
		}
	}

	void dropEvent(QDropEvent *e) override {
		auto paths = QStringList();
		for (const auto &url : e->mimeData()->urls()) {
			if (url.isLocalFile()) {
				paths.push_back(url.toLocalFile());
			}
		}
		if (paths.isEmpty() && e->mimeData()->hasText()) {
			paths = e->mimeData()->text().split('\n', Qt::SkipEmptyParts);
		}
		if (_handler && !paths.isEmpty()) {
			_handler(paths);
		}
	}

private:
	bool _compact = false;
	Fn<void(QStringList)> _handler;

};

class ResultRow final : public Ui::RpWidget {
public:
	ResultRow(QWidget *parent, const QString &tag, const QString &text, QColor color)
	: RpWidget(parent)
	, _tag(tag)
	, _text(text)
	, _color(color) {
		setFixedHeight(24);
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		Painter p(this);
		p.setPen(_color);
		p.drawText(QRect(0, 0, 40, height()), Qt::AlignVCenter | Qt::AlignLeft, _tag);
		p.drawText(QRect(44, 0, width() - 44, height()), Qt::AlignVCenter | Qt::AlignLeft, _text);
	}

private:
	QString _tag;
	QString _text;
	QColor _color;

};

class ImportDialog final : public QDialog {
public:
	explicit ImportDialog(QWidget *parent)
	: QDialog(parent) {
		setWindowTitle(u"导入账号（直接登录）"_q);
		setAcceptDrops(true);
		resize(520, 560);
		const auto root = new QVBoxLayout(this);
		root->setContentsMargins(16, 14, 16, 14);
		root->setSpacing(10);
		const auto title = new QLabel(u"导入账号"_q, this);
		auto titleFont = title->font();
		titleFont.setBold(true);
		title->setFont(titleFont);
		root->addWidget(title);
		const auto hint = new QLabel(
			u"支持 tdata 文件夹、含多个账号的目录、zip、JSON / Session。程序自动识别格式并导入到当前客户端左侧账号列表，已登录账号自动跳过。"_q,
			this);
		hint->setWordWrap(true);
		hint->setAutoFillBackground(false);
		auto palette = hint->palette();
		palette.setColor(QPalette::WindowText, QColor(0x6D, 0x7F, 0x74));
		hint->setPalette(palette);
		root->addWidget(hint);
		const auto buttons = new QHBoxLayout();
		const auto folder = new ImportButton(this, u"选择文件夹"_q, true);
		const auto file = new ImportButton(this, u"选择文件"_q, false);
		buttons->addWidget(folder);
		buttons->addWidget(file);
		root->addLayout(buttons);
		_drop = new DropZone(this);
		_drop->setDropHandler([=](QStringList paths) { importPaths(paths); });
		root->addWidget(_drop, 1);
		_result = new QWidget(this);
		_result->setAutoFillBackground(true);
		auto resultPalette = _result->palette();
		resultPalette.setColor(QPalette::Window, QColor(0xFF, 0xFF, 0xFF));
		_result->setPalette(resultPalette);
		_result->hide();
		const auto resultLayout = new QVBoxLayout(_result);
		resultLayout->setContentsMargins(12, 10, 12, 10);
		const auto resultHead = new QHBoxLayout();
		const auto resultTitle = new QLabel(
			u"导入结果（直接写入当前客户端左侧列表）"_q,
			_result);
		auto resultFont = resultTitle->font();
		resultFont.setBold(true);
		resultTitle->setFont(resultFont);
		resultHead->addWidget(resultTitle);
		resultHead->addStretch();
		_done = new QLabel(u"已完成"_q, _result);
		_done->hide();
		resultHead->addWidget(_done);
		resultLayout->addLayout(resultHead);
		_rows = new QWidget(_result);
		_rowsLayout = new QVBoxLayout(_rows);
		_rowsLayout->setContentsMargins(0, 0, 0, 0);
		_rowsLayout->setSpacing(2);
		const auto scroll = new QScrollArea(_result);
		scroll->setWidgetResizable(true);
		scroll->setFrameShape(QFrame::NoFrame);
		scroll->setWidget(_rows);
		resultLayout->addWidget(scroll, 1);
		_summary = new QLabel(_result);
		resultLayout->addWidget(_summary);
		root->addWidget(_result, 1);
		connect(folder, &QAbstractButton::clicked, this, [=] { pickFolder(); });
		connect(file, &QAbstractButton::clicked, this, [=] { pickFiles(); });
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		Painter p(this);
		p.fillRect(rect(), QColor(0xE6, 0xEE, 0xE8));
	}

	void keyPressEvent(QKeyEvent *e) override {
		if (e->matches(QKeySequence::Paste)) {
			pasteClipboard();
			return;
		}
		QDialog::keyPressEvent(e);
	}

	void dragEnterEvent(QDragEnterEvent *e) override {
		if (e->mimeData()->hasUrls() || e->mimeData()->hasText()) {
			e->acceptProposedAction();
		}
	}

	void dropEvent(QDropEvent *e) override {
		auto paths = QStringList();
		for (const auto &url : e->mimeData()->urls()) {
			if (url.isLocalFile()) {
				paths.push_back(url.toLocalFile());
			}
		}
		if (!paths.isEmpty()) {
			importPaths(paths);
		}
	}

private:
	void pickFolder() {
		const auto path = QFileDialog::getExistingDirectory(this, u"选择文件夹"_q);
		if (!path.isEmpty()) {
			importPaths({ path });
		}
	}

	void pickFiles() {
		const auto paths = QFileDialog::getOpenFileNames(
			this,
			u"选择文件"_q,
			QString(),
			u"账号文件 (*.zip *.json *.session);;所有文件 (*)"_q);
		if (!paths.isEmpty()) {
			importPaths(paths);
		}
	}

	void pasteClipboard() {
		const auto mime = QApplication::clipboard()->mimeData();
		auto paths = QStringList();
		if (mime->hasUrls()) {
			for (const auto &url : mime->urls()) {
				if (url.isLocalFile()) {
					paths.push_back(url.toLocalFile());
				}
			}
		}
		if (paths.isEmpty() && mime->hasText()) {
			for (auto line : mime->text().split('\n', Qt::SkipEmptyParts)) {
				line = line.trimmed();
				if (line.startsWith(u"file://"_q)) {
					line = QUrl(line).toLocalFile();
				}
				if (QFileInfo::exists(line)) {
					paths.push_back(line);
				}
			}
		}
		if (!paths.isEmpty()) {
			importPaths(paths);
		}
	}

	void collectPath(const QString &path, std::vector<ImportedAuth> &items) {
		const auto info = QFileInfo(path);
		if (!info.exists()) {
			items.push_back(ImportedAuth{ .label = path, .error = u"路径不存在"_q });
			return;
		}
		if (info.isFile() && path.endsWith(u".zip"_q, Qt::CaseInsensitive)) {
			auto temp = std::make_unique<QTemporaryDir>();
			QProcess process;
			process.start(u"tar"_q, { u"-xf"_q, path, u"-C"_q, temp->path() });
			if (!process.waitForFinished(60000) || process.exitCode() != 0) {
				items.push_back(ImportedAuth{ .label = path, .error = u"无法解开 zip"_q });
				return;
			}
			auto found = false;
			auto roots = CollectTdataRoots(temp->path());
			QDirIterator nestedDirs(temp->path(), QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
			while (nestedDirs.hasNext()) {
				const auto nested = FindTdataRoot(nestedDirs.next());
				if (!nested.isEmpty()
					&& std::find(roots.begin(), roots.end(), nested) == roots.end()) {
					roots.push_back(nested);
				}
			}
			for (const auto &root : roots) {
				auto parsed = ReadTdata(root);
				items.insert(items.end(), parsed.begin(), parsed.end());
				found = true;
			}
			QDirIterator files(temp->path(), QDir::Files, QDirIterator::Subdirectories);
			while (files.hasNext()) {
				const auto nested = files.next();
				if (nested.endsWith(u".json"_q, Qt::CaseInsensitive)
					|| nested.endsWith(u".session"_q, Qt::CaseInsensitive)) {
					collectPath(nested, items);
					found = true;
				}
			}
			if (!found) {
				items.push_back(ImportedAuth{ .label = path, .error = u"压缩包里没有可导入的账号"_q });
			}
			_temps.push_back(std::move(temp));
			return;
		}
		if (info.isDir()) {
			auto found = false;
			const auto roots = CollectTdataRoots(path);
			for (const auto &root : roots) {
				auto parsed = ReadTdata(root);
				items.insert(items.end(), parsed.begin(), parsed.end());
				found = true;
			}
			QDirIterator files(path, QDir::Files, QDirIterator::Subdirectories);
			while (files.hasNext()) {
				const auto nested = files.next();
				if (nested.endsWith(u".json"_q, Qt::CaseInsensitive)
					|| nested.endsWith(u".session"_q, Qt::CaseInsensitive)
					|| nested.endsWith(u".zip"_q, Qt::CaseInsensitive)) {
					collectPath(nested, items);
					found = true;
				}
			}
			if (!found) {
				items.push_back(ImportedAuth{ .label = path, .error = u"没有找到可读取的账号文件"_q });
			}
			return;
		}
		if (path.endsWith(u".json"_q, Qt::CaseInsensitive)) {
			items.push_back(ReadJsonFile(path));
			return;
		}
		if (path.endsWith(u".session"_q, Qt::CaseInsensitive)) {
			items.push_back(ReadSessionFile(path, 0, path));
			return;
		}
		items.push_back(ImportedAuth{ .label = path, .error = u"无法识别的文件"_q });
	}

	void addResult(const QString &tag, const QString &text, QColor color) {
		_rowsLayout->addWidget(new ResultRow(_rows, tag, text, color));
	}

	void importPaths(const QStringList &paths) {
		_drop->setCompact(true);
		_result->show();
		auto items = std::vector<ImportedAuth>();
		auto seenSession = QStringList();
		for (const auto &path : paths) {
			collectPath(path, items);
		}
		auto filtered = std::vector<ImportedAuth>();
		for (const auto &item : items) {
			if (item.label.endsWith(u".json"_q, Qt::CaseInsensitive)) {
				seenSession.push_back(QFileInfo(item.label).completeBaseName());
			}
		}
		for (auto &item : items) {
			if (item.label.endsWith(u".session"_q, Qt::CaseInsensitive)
				&& seenSession.contains(QFileInfo(item.label).completeBaseName())) {
				continue;
			}
			filtered.push_back(std::move(item));
		}
		importItems(std::move(filtered));
	}

	void finishOne(
			const ImportedAuth &item,
			int *ok,
			int *skipped,
			int *failed,
			Fn<void()> next) {
		if (!item.error.isEmpty() || item.authorization.isEmpty()) {
			++*failed;
			addResult(u"失败"_q, item.label + u" · "_q + item.error, QColor(0xB9, 0x1C, 0x1C));
			next();
			return;
		}
		if (AlreadyLoggedIn(item.userId)) {
			++*skipped;
			addResult(u"跳过"_q, item.label + u" · 已在当前账号列表中"_q, QColor(0xA1, 0x62, 0x07));
			next();
			return;
		}
		auto error = QString();
		const auto account = Core::App().domain().addImported(item.authorization, &error);
		if (!account) {
			++*failed;
			addResult(u"失败"_q, item.label + u" · "_q + error, QColor(0xB9, 0x1C, 0x1C));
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
				addResult(u"失败"_q, item.label + u" · "_q + detail, QColor(0xB9, 0x1C, 0x1C));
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
				addResult(u"跳过"_q, item.label + u" · 已在当前账号列表中"_q, QColor(0xA1, 0x62, 0x07));
				DropAccount(account);
				next();
				return;
			}
			account->local().writeMtpData();
			++*ok;
			addResult(u"成功"_q, item.label + u"（已加入左侧列表）"_q, QColor(0x2E, 0x7D, 0x5A));
			next();
		});
	}

	void importItems(std::vector<ImportedAuth> items) {
		_ok = 0;
		_skipped = 0;
		_failed = 0;
		_done->hide();
		_summary->setText(QString());
		auto ok = std::make_shared<int>(0);
		auto skipped = std::make_shared<int>(0);
		auto failed = std::make_shared<int>(0);
		auto index = std::make_shared<int>(0);
		const auto next = std::make_shared<Fn<void()>>();
		const auto copy = std::make_shared<std::vector<ImportedAuth>>(std::move(items));
		*next = [=] {
			if (*index >= int(copy->size())) {
				_done->show();
				_summary->setText(
					u"本次共识别 "_q + QString::number(copy->size())
					+ u" 个：成功 "_q + QString::number(*ok)
					+ u" 个，跳过 "_q + QString::number(*skipped)
					+ u" 个，失败 "_q + QString::number(*failed)
					+ u" 个"_q);
				return;
			}
			const auto item = (*copy)[(*index)++];
			finishOne(item, ok.get(), skipped.get(), failed.get(), *next);
		};
		(*next)();
	}

	DropZone *_drop = nullptr;
	QWidget *_result = nullptr;
	QLabel *_done = nullptr;
	QLabel *_summary = nullptr;
	QWidget *_rows = nullptr;
	QVBoxLayout *_rowsLayout = nullptr;
	std::vector<std::unique_ptr<QTemporaryDir>> _temps;
	int _ok = 0;
	int _skipped = 0;
	int _failed = 0;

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
