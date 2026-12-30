// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/account_import/account_export.h"

#include "ayu/libs/sqlite/sqlite3.h"
#include "core/application.h"
#include "data/data_user.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "mtproto/mtp_instance.h"
#include "mtproto/mtproto_auth_key.h"
#include "mtproto/mtproto_dc_options.h"
#include "storage/details/storage_file_utilities.h"
#include "storage/storage_account.h"
#include "storage/storage_domain.h"

#include <QtCore/QCryptographicHash>
#include <QtCore/QDate>
#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QProcess>
#include <QtCore/QStandardPaths>
#include <QtCore/QUrl>
#include <QtGui/QDesktopServices>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QDialog>
#include <QtWidgets/QFileDialog>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QPushButton>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QVBoxLayout>

#include <cstring>

namespace Ayu::AccountExport {
namespace {

enum class Format {
	Tdata,
	Zip,
	Session,
};

[[nodiscard]] QString DialogStyle() {
	return QString::fromUtf8(
		"QDialog { background: #F4F8FB; color: #1c3328; }"
		"QLabel#title { font-size: 16px; font-weight: 700; color: #1c3328; }"
		"QLabel#hint { color: #6d7f74; font-size: 12px; }"
		"QPushButton#primary { background: #2563EB; color: white; border: none; border-radius: 8px; font-weight: 700; min-height: 36px; }"
		"QPushButton#primary:hover { background: #1D4ED8; }"
		"QPushButton#ghost { background: #ffffff; color: #2563EB; border: 1px solid #BFDBFE; border-radius: 8px; font-weight: 700; min-height: 36px; }"
		"QPushButton#pill { background: #ffffff; color: #1c3328; border: 1px solid #D5E8EE; border-radius: 8px; min-height: 32px; }"
		"QPushButton#pill:checked { background: #EFF6FF; color: #1D4ED8; border: 1px solid #2563EB; font-weight: 700; }"
		"QFrame#card { background: white; border: 1px solid #BFDBFE; border-radius: 10px; }"
		"QLineEdit { background: white; border: 1px solid #D5E8EE; border-radius: 8px; padding: 4px 8px; }"
		"QCheckBox { spacing: 6px; }"
		"QScrollArea { background: transparent; border: none; }");
}

[[nodiscard]] QString SafeName(QString name) {
	name = name.trimmed();
	const auto bad = QStringLiteral("\\/:*?\"<>|");
	for (const auto ch : bad) {
		name.replace(ch, u'_');
	}
	return name.isEmpty() ? u"account"_q : name;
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
	return (index > 0) ? (u"#"_q + QString::number(index + 1)) : QString();
}

[[nodiscard]] QString FilePart(int index) {
	return Storage::details::ToFilePart(DataNameKey(ComposeDataName(index)));
}

[[nodiscard]] int AccountIndex(not_null<Main::Account*> account) {
	for (const auto &[index, item] : Core::App().domain().accounts()) {
		if (item.get() == account.get()) {
			return index;
		}
	}
	return 0;
}

[[nodiscard]] bool CopyPath(const QString &from, const QString &to) {
	const auto info = QFileInfo(from);
	if (!info.exists()) {
		return false;
	}
	if (info.isDir()) {
		QDir().mkpath(to);
		QDirIterator it(from, QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot);
		auto ok = true;
		while (it.hasNext()) {
			const auto child = it.next();
			ok = CopyPath(child, to + u"/"_q + QFileInfo(child).fileName()) && ok;
		}
		return ok;
	}
	QDir().mkpath(QFileInfo(to).absolutePath());
	QFile::remove(to);
	return QFile::copy(from, to);
}

[[nodiscard]] QString WriteSingleAccountKey(const QString &tdataPath) {
	using namespace Storage::details;
	const auto localKey = Core::App().domain().local().localKey();
	if (!localKey) {
		return u"本地密钥不可用"_q;
	}
	FileReadDescriptor keyData;
	if (!ReadFile(keyData, u"key_data"_q, cWorkingDir() + u"tdata/"_q)) {
		return u"无法读取当前 key_datas"_q;
	}
	QByteArray salt, keyEncrypted, infoEncrypted;
	keyData.stream >> salt >> keyEncrypted >> infoEncrypted;
	if (salt.isEmpty() || keyEncrypted.isEmpty()) {
		return u"当前 key_datas 不完整"_q;
	}
	QDir().mkpath(tdataPath);
	FileWriteDescriptor key(u"key_data"_q, tdataPath);
	key.writeData(salt);
	key.writeData(keyEncrypted);
	EncryptedDescriptor info(sizeof(qint32) * 3);
	info.stream << qint32(1) << qint32(0) << qint32(0);
	key.writeEncrypted(info, localKey);
	return QString();
}

[[nodiscard]] QString ExportTdata(
		not_null<Main::Account*> account,
		const QString &folder) {
	account->local().writeMtpData();
	const auto tdata = folder + u"/tdata/"_q;
	const auto keyError = WriteSingleAccountKey(tdata);
	if (!keyError.isEmpty()) {
		return keyError;
	}
	const auto sourceBase = cWorkingDir() + u"tdata/"_q;
	const auto sourcePart = FilePart(AccountIndex(account));
	const auto destPart = FilePart(0);
	auto copied = false;
	for (const auto suffix : { u"s"_q, u"0"_q, u"1"_q }) {
		const auto from = sourceBase + sourcePart + suffix;
		if (QFileInfo::exists(from)) {
			copied = CopyPath(from, tdata + destPart + suffix) || copied;
		}
	}
	const auto fromDir = sourceBase + sourcePart;
	if (QFileInfo(fromDir).isDir()) {
		copied = CopyPath(fromDir, tdata + destPart) || copied;
	}
	return copied ? QString() : u"没有找到该账号的本地数据文件"_q;
}

[[nodiscard]] QString ZipFolder(const QString &folder, const QString &zipPath) {
	QFile::remove(zipPath);
	QProcess process;
	process.start(
		u"tar"_q,
		{ u"-a"_q, u"-cf"_q, zipPath, u"-C"_q, folder, u"tdata"_q });
	if (!process.waitForFinished(120000) || process.exitCode() != 0) {
		return u"无法生成 zip"_q;
	}
	return QString();
}

[[nodiscard]] QString ExportSession(
		not_null<Main::Account*> account,
		const QString &basePath) {
	const auto keys = account->mtp().getKeysForWrite();
	const auto dcId = account->mtp().mainDcId();
	const MTP::AuthKeyPtr *matched = nullptr;
	for (const auto &key : keys) {
		if (key && key->dcId() == dcId) {
			matched = &key;
			break;
		}
	}
	if (!matched && !keys.empty()) {
		matched = &keys.front();
	}
	if (!matched || !*matched) {
		return u"没有可导出的登录密钥"_q;
	}
	const auto raw = (*matched)->data();
	const auto keyBytes = QByteArray(
		reinterpret_cast<const char*>(raw.data()),
		int(raw.size()));
	if (keyBytes.size() != MTP::AuthKey::kSize) {
		return u"登录密钥长度无效"_q;
	}
	auto address = QString();
	auto port = 443;
	const auto variants = account->mtp().dcOptions().lookup(
		(*matched)->dcId(),
		MTP::DcType::Regular,
		false);
	const auto &ipv4 = variants.data[MTP::DcOptions::Variants::IPv4]
		[MTP::DcOptions::Variants::Tcp];
	if (!ipv4.empty()) {
		address = QString::fromStdString(ipv4.front().ip);
		port = ipv4.front().port;
	}
	if (address.isEmpty()) {
		address = u"149.154.167.50"_q;
	}
	const auto sessionPath = basePath + u".session"_q;
	QFile::remove(sessionPath);
	sqlite3 *db = nullptr;
	if (sqlite3_open(sessionPath.toUtf8().constData(), &db) != SQLITE_OK) {
		if (db) {
			sqlite3_close(db);
		}
		return u"无法创建 session 文件"_q;
	}
	char *error = nullptr;
	sqlite3_exec(
		db,
		"CREATE TABLE version (version integer primary key);"
		"INSERT INTO version VALUES (7);"
		"CREATE TABLE sessions ("
		"dc_id integer primary key, server_address text, port integer,"
		"auth_key blob, takeout_id integer);",
		nullptr,
		nullptr,
		&error);
	if (error) {
		sqlite3_free(error);
		sqlite3_close(db);
		return u"无法写入 session 表"_q;
	}
	sqlite3_stmt *stmt = nullptr;
	sqlite3_prepare_v2(
		db,
		"INSERT INTO sessions (dc_id, server_address, port, auth_key, takeout_id) "
		"VALUES (?, ?, ?, ?, NULL)",
		-1,
		&stmt,
		nullptr);
	sqlite3_bind_int(stmt, 1, (*matched)->dcId());
	const auto addressUtf8 = address.toUtf8();
	sqlite3_bind_text(stmt, 2, addressUtf8.constData(), -1, SQLITE_TRANSIENT);
	sqlite3_bind_int(stmt, 3, port);
	sqlite3_bind_blob(stmt, 4, keyBytes.constData(), keyBytes.size(), SQLITE_TRANSIENT);
	const auto inserted = sqlite3_step(stmt) == SQLITE_DONE;
	sqlite3_finalize(stmt);
	sqlite3_close(db);
	if (!inserted) {
		return u"写入 session 失败"_q;
	}
	const auto user = account->session().user();
	auto json = QJsonObject();
	json.insert(u"user_id"_q, double(user->id.value));
	json.insert(u"dc_id"_q, (*matched)->dcId());
	json.insert(u"phone"_q, user->phone());
	json.insert(u"username"_q, user->username());
	json.insert(u"first_name"_q, user->name());
	auto file = QFile(basePath + u".json"_q);
	if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		return u"无法写入 JSON"_q;
	}
	file.write(QJsonDocument(json).toJson(QJsonDocument::Indented));
	return QString();
}

struct AccountChoice {
	not_null<Main::Account*> account;
	QCheckBox *check = nullptr;
	QWidget *row = nullptr;
	QString haystack;
};

class ExportDialog final : public QDialog {
public:
	explicit ExportDialog(QWidget *parent)
	: QDialog(parent) {
		setWindowTitle(u"导出账号"_q);
		setStyleSheet(DialogStyle());
		resize(520, 640);
		const auto root = new QVBoxLayout(this);
		root->setContentsMargins(12, 10, 12, 10);
		root->setSpacing(8);
		auto *title = new QLabel(u"导出账号"_q, this);
		title->setObjectName(u"title"_q);
		root->addWidget(title);
		auto *hint = new QLabel(
			u"勾选要导出的已登录账号，按账号逐个独立导出，互不混号。导出不会影响当前客户端继续在线。"_q,
			this);
		hint->setObjectName(u"hint"_q);
		hint->setWordWrap(true);
		root->addWidget(hint);

		const auto actions = new QHBoxLayout();
		_start = new QPushButton(this);
		_start->setObjectName(u"primary"_q);
		_choose = new QPushButton(u"选择保存目录"_q, this);
		_choose->setObjectName(u"ghost"_q);
		_cancel = new QPushButton(u"取消"_q, this);
		_cancel->setObjectName(u"ghost"_q);
		actions->addWidget(_start, 1);
		actions->addWidget(_choose, 1);
		actions->addWidget(_cancel);
		root->addLayout(actions);

		const auto formats = new QHBoxLayout();
		_tdata = MakePill(u"独立 tdata 文件夹"_q);
		_zip = MakePill(u"独立 .zip 压缩包"_q);
		_session = MakePill(u"JSON / Session"_q);
		_tdata->setChecked(true);
		formats->addWidget(_tdata);
		formats->addWidget(_zip);
		formats->addWidget(_session);
		root->addLayout(formats);

		const auto pathRow = new QHBoxLayout();
		_path = new QLabel(this);
		_path->setWordWrap(true);
		_open = new QPushButton(u"打开导出目录"_q, this);
		_open->setObjectName(u"ghost"_q);
		pathRow->addWidget(_path, 1);
		pathRow->addWidget(_open);
		root->addLayout(pathRow);

		const auto card = new QFrame(this);
		card->setObjectName(u"card"_q);
		const auto cardLayout = new QVBoxLayout(card);
		const auto selectRow = new QHBoxLayout();
		_all = new QCheckBox(u"全选"_q, card);
		_count = new QLabel(card);
		_search = new QLineEdit(card);
		_search->setPlaceholderText(u"搜索昵称 / 用户名 / 手机号 / ID"_q);
		selectRow->addWidget(_all);
		selectRow->addWidget(_count);
		selectRow->addWidget(_search, 1);
		cardLayout->addLayout(selectRow);
		const auto scroll = new QScrollArea(card);
		scroll->setWidgetResizable(true);
		scroll->setFrameShape(QFrame::NoFrame);
		const auto host = new QWidget(scroll);
		_list = new QVBoxLayout(host);
		_list->setContentsMargins(0, 0, 0, 0);
		scroll->setWidget(host);
		cardLayout->addWidget(scroll, 1);
		root->addWidget(card, 1);

		_result = new QLabel(u"导出完成后此处逐条显示：成功 / 失败"_q, this);
		_result->setObjectName(u"hint"_q);
		_result->setWordWrap(true);
		root->addWidget(_result);

		_dir = DefaultDir();
		RefreshPath();
		FillAccounts();
		RefreshCount();

		connect(_choose, &QPushButton::clicked, this, [=] {
			const auto chosen = QFileDialog::getExistingDirectory(
				this,
				u"选择保存目录"_q,
				_dir);
			if (!chosen.isEmpty()) {
				_dir = chosen;
				RefreshPath();
			}
		});
		connect(_open, &QPushButton::clicked, this, [=] {
			QDir().mkpath(_dir);
			QDesktopServices::openUrl(QUrl::fromLocalFile(_dir));
		});
		connect(_cancel, &QPushButton::clicked, this, [=] { close(); });
		connect(_start, &QPushButton::clicked, this, [=] { RunExport(); });
		connect(_all, &QCheckBox::toggled, this, [=](bool checked) {
			for (auto &choice : _choices) {
				if (choice.row->isVisible()) {
					choice.check->setChecked(checked);
				}
			}
			RefreshCount();
		});
		connect(_search, &QLineEdit::textChanged, this, [=](const QString &text) {
			const auto needle = text.trimmed();
			for (auto &choice : _choices) {
				choice.row->setVisible(
					needle.isEmpty()
					|| choice.haystack.contains(needle, Qt::CaseInsensitive));
			}
		});
		for (const auto pill : { _tdata, _zip, _session }) {
			connect(pill, &QPushButton::clicked, this, [=] {
				_tdata->setChecked(pill == _tdata);
				_zip->setChecked(pill == _zip);
				_session->setChecked(pill == _session);
			});
		}
	}

private:
	[[nodiscard]] QPushButton *MakePill(const QString &text) {
		const auto button = new QPushButton(text, this);
		button->setObjectName(u"pill"_q);
		button->setCheckable(true);
		return button;
	}

	[[nodiscard]] QString DefaultDir() const {
		const auto docs = QStandardPaths::writableLocation(
			QStandardPaths::DocumentsLocation);
		const auto root = docs.isEmpty() ? cWorkingDir() : docs;
		return root
			+ u"/exported_accounts/"_q
			+ QDate::currentDate().toString(u"yyyy-MM-dd"_q);
	}

	void RefreshPath() {
		_path->setText(u"保存至："_q + _dir);
	}

	void FillAccounts() {
		const auto active = Core::App().domain().active().sessionExists()
			? Core::App().domain().active().session().userId().bare
			: 0;
		for (const auto account : Core::App().domain().orderedAccounts()) {
			if (!account->sessionExists()) {
				continue;
			}
			const auto user = account->session().user();
			const auto row = new QWidget(this);
			const auto layout = new QHBoxLayout(row);
			layout->setContentsMargins(4, 4, 4, 4);
			const auto check = new QCheckBox(row);
			check->setChecked(true);
			const auto name = new QLabel(
				user->name()
					+ (user->id.value == active ? u"  当前"_q : QString())
					+ u"\n"_q
					+ user->phone()
					+ (user->username().isEmpty()
						? QString()
						: (u"  @"_q + user->username()))
					+ u"  · ID: "_q
					+ QString::number(user->id.value),
				row);
			layout->addWidget(check);
			layout->addWidget(name, 1);
			_list->addWidget(row);
			_choices.push_back({
				account,
				check,
				row,
				user->name() + user->username() + user->phone()
					+ QString::number(user->id.value),
			});
			connect(check, &QCheckBox::toggled, this, [=](bool) {
				RefreshCount();
			});
		}
		_list->addStretch(1);
	}

	void RefreshCount() {
		auto selected = 0;
		for (const auto &choice : _choices) {
			if (choice.check->isChecked()) {
				++selected;
			}
		}
		_count->setText(u"已选 %1 / %2"_q.arg(selected).arg(_choices.size()));
		_start->setText(u"开始导出 (%1 个账号)"_q.arg(selected));
		_start->setEnabled(selected > 0);
	}

	void RunExport() {
		QDir().mkpath(_dir);
		auto lines = QStringList();
		for (const auto &choice : _choices) {
			if (!choice.check->isChecked() || !choice.account->sessionExists()) {
				continue;
			}
			const auto user = choice.account->session().user();
			const auto stem = SafeName(user->name())
				+ u"_"_q
				+ QString::number(user->id.value);
			auto error = QString();
			if (_session->isChecked()) {
				error = ExportSession(choice.account, _dir + u"/"_q + stem);
			} else {
				const auto folder = _dir + u"/"_q + stem;
				QDir(folder).removeRecursively();
				error = ExportTdata(choice.account, folder);
				if (error.isEmpty() && _zip->isChecked()) {
					error = ZipFolder(folder, _dir + u"/"_q + stem + u".zip"_q);
					if (error.isEmpty()) {
						QDir(folder).removeRecursively();
					}
				}
			}
			lines.push_back(
				user->name()
				+ (error.isEmpty() ? u" · 成功"_q : (u" · 失败（"_q + error + u"）"_q)));
		}
		_result->setText(lines.isEmpty()
			? u"没有选中可导出的账号"_q
			: lines.join(u"\n"_q));
	}

	QString _dir;
	QPushButton *_start = nullptr;
	QPushButton *_choose = nullptr;
	QPushButton *_cancel = nullptr;
	QPushButton *_open = nullptr;
	QPushButton *_tdata = nullptr;
	QPushButton *_zip = nullptr;
	QPushButton *_session = nullptr;
	QCheckBox *_all = nullptr;
	QLabel *_count = nullptr;
	QLabel *_path = nullptr;
	QLabel *_result = nullptr;
	QLineEdit *_search = nullptr;
	QVBoxLayout *_list = nullptr;
	std::vector<AccountChoice> _choices;
};

} // namespace

void ShowExportDialog(QWidget *parent) {
	const auto dialog = new ExportDialog(parent);
	dialog->setAttribute(Qt::WA_DeleteOnClose);
	dialog->show();
}

} // namespace Ayu::AccountExport
