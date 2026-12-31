// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/account_import/account_export.h"

#include "ayu/features/account_import/account_import.h"
#include "ayu/features/observer/observer_light.h"
#include "ayu/libs/sqlite/sqlite3.h"
#include "config.h"
#include "core/application.h"
#include "core/file_utilities.h"
#include "core/utils.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "data/data_user.h"
#include "settings.h"
#include "storage/details/storage_file_utilities.h"
#include "storage/serialize_common.h"
#include "ui/painter.h"

#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QPointer>
#include <QtCore/QProcess>
#include <QtGui/QPainterPath>
#include <QtWidgets/QAbstractButton>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QFileDialog>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QVBoxLayout>

namespace Ayu::AccountExport {
namespace {

enum class Format {
	Tdata,
	Zip,
	Json,
};

[[nodiscard]] QString ComposeDataName(int index) {
	auto result = cDataFile();
	result.replace('#', QString());
	if (index > 0) {
		result += '#' + QString::number(index + 1);
	}
	return result;
}

[[nodiscard]] Storage::FileKey DataNameKey(const QString &dataName) {
	const auto utf8 = dataName.toUtf8();
	Storage::FileKey hash[2] = { 0 };
	hashMd5(utf8.constData(), utf8.size(), hash);
	return hash[0];
}

[[nodiscard]] bool CopyPath(const QString &from, const QString &to) {
	const auto info = QFileInfo(from);
	if (!info.exists()) {
		return false;
	}
	if (info.isDir()) {
		QDir().mkpath(to);
		QDirIterator it(from, QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
		while (it.hasNext()) {
			const auto source = it.next();
			const auto relative = QDir(from).relativeFilePath(source);
			const auto target = to + '/' + relative;
			if (QFileInfo(source).isDir()) {
				QDir().mkpath(target);
			} else {
				QDir().mkpath(QFileInfo(target).path());
				QFile::remove(target);
				if (!QFile::copy(source, target)) {
					return false;
				}
			}
		}
		return true;
	}
	QDir().mkpath(QFileInfo(to).path());
	QFile::remove(to);
	return QFile::copy(from, to);
}

struct AuthParts {
	quint64 userId = 0;
	qint32 dcId = 0;
	QByteArray key;
};

[[nodiscard]] AuthParts ParseAuthorization(const QByteArray &serialized) {
	auto result = AuthParts();
	QDataStream stream(serialized);
	stream.setVersion(QDataStream::Qt_5_1);
	auto legacyUserId = Serialize::read<qint32>(stream);
	auto legacyMainDcId = Serialize::read<qint32>(stream);
	if (((uint64(legacyUserId) << 32) | uint64(legacyMainDcId)) == ~uint64(0)) {
		result.userId = Serialize::read<quint64>(stream);
		result.dcId = Serialize::read<qint32>(stream);
	} else {
		result.userId = quint64(uint32(legacyUserId));
		result.dcId = legacyMainDcId;
	}
	auto count = Serialize::read<qint32>(stream);
	for (auto i = 0; i != count; ++i) {
		const auto dcId = Serialize::read<qint32>(stream);
		auto key = QByteArray(256, Qt::Uninitialized);
		if (stream.readRawData(key.data(), key.size()) != key.size()) {
			return {};
		}
		if (dcId == result.dcId || result.key.isEmpty()) {
			result.dcId = dcId;
			result.key = key;
		}
	}
	return result;
}

[[nodiscard]] QString ExportTdata(
		not_null<Main::Account*> account,
		int index,
		const QString &root) {
	using namespace Storage::details;
	account->local().writeMtpData();
	const auto source = cWorkingDir() + u"tdata/"_q;
	const auto tdata = root + u"/tdata"_q;
	QDir(root).removeRecursively();
	QDir().mkpath(tdata);
	FileReadDescriptor keyData;
	if (!ReadFile(keyData, u"key_"_q + cDataFile(), source)) {
		return u"找不到当前 key_datas"_q;
	}
	QByteArray salt, keyEncrypted, infoEncrypted;
	keyData.stream >> salt >> keyEncrypted >> infoEncrypted;
	if (!CheckStreamStatus(keyData.stream) || salt.size() != LocalEncryptSaltSize) {
		return u"当前 key_datas 无法读取"_q;
	}
	const auto passcodeKey = CreateLocalKey(QByteArray(), salt);
	EncryptedDescriptor keyInner;
	if (!DecryptLocal(keyInner, keyEncrypted, passcodeKey)) {
		return u"当前客户端设置了本地密码，无法导出独立 tdata"_q;
	}
	const auto key = Serialize::read<MTP::AuthKey::Data>(keyInner.stream);
	const auto localKey = std::make_shared<MTP::AuthKey>(key);
	EncryptedDescriptor info(sizeof(qint32) * 3);
	info.stream << qint32(1) << qint32(index) << qint32(index);
	FileWriteDescriptor written(u"key_"_q + cDataFile(), tdata + '/');
	written.writeData(salt);
	written.writeData(keyEncrypted);
	written.writeEncrypted(info, localKey);

	const auto part = ToFilePart(DataNameKey(ComposeDataName(index)));
	const auto copiedFile = CopyPath(source + part + 's', tdata + '/' + part + 's')
		|| CopyPath(source + part, tdata + '/' + part);
	const auto copiedDir = CopyPath(source + part, tdata + '/' + part);
	if (!copiedFile && !copiedDir) {
		return u"没有找到这个账号自己的 tdata 文件"_q;
	}
	return {};
}

[[nodiscard]] QString ExportJson(
		not_null<Main::Account*> account,
		const QString &root) {
	const auto parts = ParseAuthorization(account->serializeMtpAuthorization());
	if (parts.key.size() != 256 || parts.dcId <= 0) {
		return u"无法读取这个账号的登录密钥"_q;
	}
	QDir().mkpath(root);
	auto object = QJsonObject();
	object.insert(u"id"_q, double(parts.userId));
	object.insert(u"dc_id"_q, parts.dcId);
	object.insert(u"auth_key_hex"_q, QString::fromLatin1(parts.key.toHex()));
	auto json = QFile(root + u"/account.json"_q);
	if (!json.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		return u"无法写入 JSON"_q;
	}
	json.write(QJsonDocument(object).toJson(QJsonDocument::Indented));
	json.close();

	const auto sessionPath = (root + u"/account.session"_q).toUtf8();
	sqlite3 *db = nullptr;
	if (sqlite3_open(sessionPath.constData(), &db) != SQLITE_OK) {
		if (db) {
			sqlite3_close(db);
		}
		return u"无法写入 session"_q;
	}
	char *error = nullptr;
	sqlite3_exec(
		db,
		"CREATE TABLE sessions (dc_id integer primary key, server_address text, port integer, auth_key blob, takeout_id integer);",
		nullptr,
		nullptr,
		&error);
	sqlite3_stmt *stmt = nullptr;
	sqlite3_prepare_v2(
		db,
		"INSERT INTO sessions (dc_id, server_address, port, auth_key, takeout_id) VALUES (?, '', 443, ?, NULL);",
		-1,
		&stmt,
		nullptr);
	sqlite3_bind_int(stmt, 1, parts.dcId);
	sqlite3_bind_blob(stmt, 2, parts.key.constData(), parts.key.size(), SQLITE_TRANSIENT);
	const auto inserted = sqlite3_step(stmt) == SQLITE_DONE;
	sqlite3_finalize(stmt);
	sqlite3_close(db);
	return inserted ? QString() : u"无法写入 session"_q;
}

class DrawerButton final : public QAbstractButton {
public:
	DrawerButton(QWidget *parent, const QString &text, QColor fill, QColor hover)
	: QAbstractButton(parent)
	, _fill(fill)
	, _hover(hover) {
		setText(text);
		setCursor(Qt::PointingHandCursor);
		setFixedHeight(26);
		auto textFont = font();
		textFont.setPixelSize(12);
		textFont.setBold(true);
		setFont(textFont);
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		Painter p(this);
		PainterHighQualityEnabler hq(p);
		auto path = QPainterPath();
		path.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 13, 13);
		p.fillPath(path, underMouse() ? _hover : _fill);
		p.setPen(QColor(0xFF, 0xFF, 0xFF));
		p.setFont(font());
		p.drawText(rect(), Qt::AlignCenter, text());
	}

private:
	QColor _fill;
	QColor _hover;

};

class ExportDialog final : public Ayu::Observer::LightDialog {
public:
	explicit ExportDialog(QWidget *parent)
	: LightDialog(parent) {
		setWindowTitle(u"导出账号"_q);
		resize(520, 560);
		Ayu::Observer::PaintLightSurface(this, QColor(0xF8, 0xFA, 0xFC));
		const auto root = new QVBoxLayout(this);
		root->setContentsMargins(16, 14, 16, 14);
		root->setSpacing(8);
		root->addWidget(new Ayu::Observer::LightLabel(this, u"导出账号"_q, QColor(0x11, 0x18, 0x27), true));
		root->addWidget(new Ayu::Observer::LightLabel(
			this,
			u"勾选要导出的账号，每个账号独立导出、互不混号"_q,
			QColor(0x47, 0x55, 0x69)));
		_search = Ayu::Observer::MakeLightField(this, u"搜索昵称、用户名或 ID"_q);
		root->addWidget(_search);
		const auto tools = new QHBoxLayout();
		_all = new Ayu::Observer::LightPillButton(this, u"全选"_q, Ayu::Observer::PillKind::Ghost);
		_none = new Ayu::Observer::LightPillButton(this, u"取消全选"_q, Ayu::Observer::PillKind::Ghost);
		_count = new Ayu::Observer::LightLabel(this, u"已选 0 / 0"_q, QColor(0x11, 0x18, 0x27), true);
		tools->addWidget(_all);
		tools->addWidget(_none);
		tools->addStretch();
		tools->addWidget(_count);
		root->addLayout(tools);
		_scroll = new QScrollArea(this);
		_scroll->setWidgetResizable(true);
		_scroll->setFrameShape(QFrame::NoFrame);
		_list = new QWidget(_scroll);
		_listLayout = new QVBoxLayout(_list);
		_scroll->setWidget(_list);
		root->addWidget(_scroll, 1);
		_tdata = new QCheckBox(u"独立 tdata 文件夹"_q, this);
		_zip = new QCheckBox(u"独立 .zip 压缩包"_q, this);
		_json = new QCheckBox(u"JSON / Session"_q, this);
		_tdata->setChecked(true);
		root->addWidget(_tdata);
		root->addWidget(_zip);
		root->addWidget(_json);
		_dir = Ayu::Observer::MakeLightField(this, u"导出目录"_q);
		const auto pick = new Ayu::Observer::LightPillButton(this, u"选择目录"_q, Ayu::Observer::PillKind::Ghost);
		const auto dirRow = new QHBoxLayout();
		dirRow->addWidget(_dir, 1);
		dirRow->addWidget(pick);
		root->addLayout(dirRow);
		const auto actions = new QHBoxLayout();
		_start = new Ayu::Observer::LightPillButton(this, u"开始导出"_q, Ayu::Observer::PillKind::Primary);
		const auto cancel = new Ayu::Observer::LightPillButton(this, u"取消"_q, Ayu::Observer::PillKind::Ghost);
		actions->addWidget(_start);
		actions->addWidget(cancel);
		root->addLayout(actions);
		_result = new Ayu::Observer::LightLabel(this, QString(), QColor(0x11, 0x18, 0x27));
		_open = new Ayu::Observer::LightPillButton(this, u"打开导出目录"_q, Ayu::Observer::PillKind::Ghost);
		_open->hide();
		root->addWidget(_result);
		root->addWidget(_open);
		fillAccounts();
		connect(_search, &QLineEdit::textChanged, this, [=](const QString &) { applyFilter(); });
		connect(_all, &QAbstractButton::clicked, this, [=] { setAll(true); });
		connect(_none, &QAbstractButton::clicked, this, [=] { setAll(false); });
		connect(pick, &QAbstractButton::clicked, this, [=] {
			const auto path = QFileDialog::getExistingDirectory(this, u"选择导出目录"_q);
			if (!path.isEmpty()) {
				_dir->setText(path);
			}
		});
		connect(_start, &QAbstractButton::clicked, this, [=] { exportSelected(); });
		connect(cancel, &QAbstractButton::clicked, this, [=] { close(); });
		connect(_open, &QAbstractButton::clicked, this, [=] {
			File::ShowInFolder(_dir->text());
		});
		connect(_tdata, &QCheckBox::toggled, this, [=](bool on) {
			if (on) {
				_zip->setChecked(false);
				_json->setChecked(false);
			}
		});
		connect(_zip, &QCheckBox::toggled, this, [=](bool on) {
			if (on) {
				_tdata->setChecked(false);
				_json->setChecked(false);
			}
		});
		connect(_json, &QCheckBox::toggled, this, [=](bool on) {
			if (on) {
				_tdata->setChecked(false);
				_zip->setChecked(false);
			}
		});
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		Painter p(this);
		p.fillRect(rect(), QColor(0xF8, 0xFA, 0xFC));
	}

private:
	void fillAccounts() {
		for (const auto &[index, account] : Core::App().domain().accounts()) {
			if (!account->sessionExists()) {
				continue;
			}
			const auto user = account->session().user();
			const auto box = new QCheckBox(_list);
			const auto username = user->username();
			const auto phone = user->phone();
			box->setText(
				user->name()
				+ (username.isEmpty() ? QString() : (u"  @"_q + username))
				+ (phone.isEmpty() ? QString() : (u"  "_q + phone))
				+ u"  "_q + QString::number(user->id.value));
			box->setProperty("index", index);
			box->setProperty("account", QVariant::fromValue(reinterpret_cast<quintptr>(account.get())));
			_listLayout->addWidget(box);
			_boxes.push_back(box);
			connect(box, &QCheckBox::toggled, this, [=](bool) { refreshCount(); });
		}
		_listLayout->addStretch();
		refreshCount();
	}

	void applyFilter() {
		const auto query = _search->text().trimmed();
		for (const auto box : _boxes) {
			box->setVisible(query.isEmpty() || box->text().contains(query, Qt::CaseInsensitive));
		}
	}

	void setAll(bool on) {
		for (const auto box : _boxes) {
			if (box->isVisible()) {
				box->setChecked(on);
			}
		}
		refreshCount();
	}

	void refreshCount() {
		auto selected = 0;
		for (const auto box : _boxes) {
			if (box->isChecked()) {
				++selected;
			}
		}
		_count->setText(
			u"已选 "_q + QString::number(selected)
				+ u" / "_q + QString::number(_boxes.size()));
	}

	void exportSelected() {
		const auto root = _dir->text().trimmed();
		if (root.isEmpty()) {
			_result->setText(u"请先选择导出目录"_q);
			return;
		}
		const auto format = _json->isChecked()
			? Format::Json
			: (_zip->isChecked() ? Format::Zip : Format::Tdata);
		auto lines = QStringList();
		for (const auto box : _boxes) {
			if (!box->isChecked()) {
				continue;
			}
			const auto account = reinterpret_cast<Main::Account*>(
				box->property("account").value<quintptr>());
			const auto index = box->property("index").toInt();
			if (!account || !account->sessionExists()) {
				lines.push_back(box->text() + u"  失败：账号已退出"_q);
				continue;
			}
			const auto folder = root + '/' + QString::number(account->session().userId().bare);
			auto error = QString();
			if (format == Format::Json) {
				error = ExportJson(account, folder);
			} else {
				error = ExportTdata(account, index, folder);
				if (error.isEmpty() && format == Format::Zip) {
					const auto zip = folder + u".zip"_q;
					QFile::remove(zip);
					QProcess process;
					process.start(u"tar"_q, { u"-a"_q, u"-cf"_q, zip, u"-C"_q, folder, u"."_q });
					if (!process.waitForFinished(60000) || process.exitCode() != 0) {
						error = u"无法写成 zip"_q;
					} else {
						QDir(folder).removeRecursively();
					}
				}
			}
			lines.push_back(box->text() + (error.isEmpty() ? u"  成功"_q : (u"  失败："_q + error)));
		}
		_result->setText(lines.isEmpty() ? u"请先勾选账号"_q : lines.join('\n'));
		_open->setVisible(!lines.isEmpty());
	}

	QLineEdit *_search = nullptr;
	Ayu::Observer::LightPillButton *_all = nullptr;
	Ayu::Observer::LightPillButton *_none = nullptr;
	Ayu::Observer::LightLabel *_count = nullptr;
	QScrollArea *_scroll = nullptr;
	QWidget *_list = nullptr;
	QVBoxLayout *_listLayout = nullptr;
	QCheckBox *_tdata = nullptr;
	QCheckBox *_zip = nullptr;
	QCheckBox *_json = nullptr;
	QLineEdit *_dir = nullptr;
	Ayu::Observer::LightPillButton *_start = nullptr;
	Ayu::Observer::LightLabel *_result = nullptr;
	Ayu::Observer::LightPillButton *_open = nullptr;
	std::vector<QCheckBox*> _boxes;

};

QPointer<ExportDialog> ShownDialog;

} // namespace

void ShowExportDialog(QWidget *parent) {
	if (ShownDialog) {
		ShownDialog->raise();
		ShownDialog->activateWindow();
		return;
	}
	const auto dialog = new ExportDialog(parent);
	dialog->setAttribute(Qt::WA_DeleteOnClose);
	ShownDialog = dialog;
	dialog->show();
}

QWidget *CreateDrawerButtons(QWidget *parent) {
	const auto row = new QWidget(parent);
	const auto layout = new QHBoxLayout(row);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->setSpacing(8);
	const auto import = new DrawerButton(
		row,
		u"导入账号"_q,
		QColor(0x16, 0xA3, 0x4A),
		QColor(0x15, 0x80, 0x3D));
	const auto exportButton = new DrawerButton(
		row,
		u"导出账号"_q,
		QColor(0x25, 0x63, 0xEB),
		QColor(0x1D, 0x4E, 0xD8));
	layout->addWidget(import, 1);
	layout->addWidget(exportButton, 1);
	QObject::connect(import, &QAbstractButton::clicked, parent, [=] {
		Ayu::AccountImport::ShowImportDialog(parent);
	});
	QObject::connect(exportButton, &QAbstractButton::clicked, parent, [=] {
		ShowExportDialog(parent);
	});
	return row;
}

} // namespace Ayu::AccountExport
