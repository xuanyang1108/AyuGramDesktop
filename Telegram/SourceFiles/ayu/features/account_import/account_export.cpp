// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/account_import/account_export.h"

#include "ayu/features/account_import/account_import.h"
#include "ayu/libs/sqlite/sqlite3.h"
#include "config.h"
#include "core/application.h"
#include "core/utils.h"
#include "data/data_user.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "storage/details/storage_file_utilities.h"
#include "storage/serialize_common.h"
#include "storage/storage_account.h"
#include "ui/painter.h"

#include <QtCore/QDir>
#include <QtCore/QDirIterator>
#include <QtCore/QFile>
#include <QtCore/QFileInfo>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QPointer>
#include <QtCore/QProcess>
#include <QtCore/QUrl>
#include <QtCore/QVariant>
#include <QtGui/QDesktopServices>
#include <QtGui/QEnterEvent>
#include <QtGui/QPainterPath>
#include <QtWidgets/QAbstractButton>
#include <QtWidgets/QApplication>
#include <QtWidgets/QDialog>
#include <QtWidgets/QFileDialog>
#include <QtWidgets/QFrame>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QScrollArea>
#include <QtWidgets/QVBoxLayout>

namespace Ayu::AccountExport {
namespace {

enum class Format {
	Tdata,
	Zip,
	Json,
};

[[nodiscard]] QColor Blue() {
	return QColor(0x25, 0x63, 0xEB);
}

[[nodiscard]] QColor BlueHover() {
	return QColor(0x1D, 0x4E, 0xD8);
}

[[nodiscard]] QColor BlueSoft() {
	return QColor(0xEF, 0xF6, 0xFF);
}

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
		QDirIterator it(
			from,
			QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot,
			QDirIterator::Subdirectories);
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
	const auto legacyUserId = Serialize::read<qint32>(stream);
	const auto legacyMainDcId = Serialize::read<qint32>(stream);
	if (((uint64(legacyUserId) << 32) | uint64(legacyMainDcId)) == ~uint64(0)) {
		result.userId = Serialize::read<quint64>(stream);
		result.dcId = Serialize::read<qint32>(stream);
	} else {
		result.userId = quint64(uint32(legacyUserId));
		result.dcId = legacyMainDcId;
	}
	const auto count = Serialize::read<qint32>(stream);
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

[[nodiscard]] bool InsideLiveTdata(const QString &path) {
	const auto live = QDir(cWorkingDir() + u"tdata"_q).absolutePath();
	const auto dest = QFileInfo(path).absoluteFilePath();
	return (dest == live) || dest.startsWith(live + '/');
}

[[nodiscard]] QString ExportTdata(
		not_null<Main::Account*> account,
		int index,
		const QString &root) {
	using namespace Storage::details;
	if (InsideLiveTdata(root)) {
		return u"导出目录不能放在当前客户端的 tdata 里面"_q;
	}
	account->local().writeMtpData();
	account->local().writeMap();
	Sync();
	const auto source = cWorkingDir() + u"tdata/"_q;
	const auto tdata = root + u"/tdata"_q;
	QDir(root).removeRecursively();
	QDir().mkpath(tdata);
	FileReadDescriptor keyData;
	if (!ReadFile(keyData, u"key_"_q + cDataFile(), source)) {
		return u"找不到当前 key_datas"_q;
	}
	auto salt = QByteArray();
	auto keyEncrypted = QByteArray();
	auto infoEncrypted = QByteArray();
	keyData.stream >> salt >> keyEncrypted >> infoEncrypted;
	if (!CheckStreamStatus(keyData.stream) || salt.size() != LocalEncryptSaltSize) {
		return u"当前 key_datas 无法读取"_q;
	}
	const auto passcodeKey = CreateLocalKey(QByteArray(), salt);
	auto keyInner = EncryptedDescriptor();
	if (!DecryptLocal(keyInner, keyEncrypted, passcodeKey)) {
		return u"当前客户端设置了本地密码，无法导出独立 tdata"_q;
	}
	const auto key = Serialize::read<MTP::AuthKey::Data>(keyInner.stream);
	const auto localKey = std::make_shared<MTP::AuthKey>(key);
	auto info = EncryptedDescriptor(sizeof(qint32) * 3);
	info.stream << qint32(1) << qint32(index) << qint32(index);
	{
		FileWriteDescriptor written(u"key_"_q + cDataFile(), tdata + '/', true);
		written.writeData(salt);
		written.writeData(keyEncrypted);
		written.writeEncrypted(info, localKey);
	}
	Sync();
	const auto part = ToFilePart(DataNameKey(ComposeDataName(index)));
	const auto copiedModern = CopyPath(source + part + 's', tdata + '/' + part + 's');
	const auto copiedLegacy0 = CopyPath(source + part + '0', tdata + '/' + part + '0');
	const auto copiedLegacy1 = CopyPath(source + part + '1', tdata + '/' + part + '1');
	const auto copiedDir = CopyPath(source + part, tdata + '/' + part);
	if (!copiedModern && !copiedLegacy0 && !copiedDir) {
		return u"没有找到这个账号自己的 tdata 文件"_q;
	}
	return {};
}

[[nodiscard]] QString ExportJson(
		not_null<Main::Account*> account,
		const QString &root) {
	if (InsideLiveTdata(root)) {
		return u"导出目录不能放在当前客户端的 tdata 里面"_q;
	}
	const auto parts = ParseAuthorization(account->serializeMtpAuthorization());
	if (parts.key.size() != 256 || parts.dcId <= 0) {
		return u"无法读取这个账号的登录密钥"_q;
	}
	QDir(root).removeRecursively();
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
	if (error) {
		sqlite3_free(error);
		error = nullptr;
	}
	sqlite3_stmt *stmt = nullptr;
	sqlite3_prepare_v2(
		db,
		"INSERT INTO sessions (dc_id, server_address, port, auth_key, takeout_id) VALUES (?, '', 443, ?, NULL);",
		-1,
		&stmt,
		nullptr);
	if (!stmt) {
		sqlite3_close(db);
		return u"无法写入 session"_q;
	}
	sqlite3_bind_int(stmt, 1, parts.dcId);
	sqlite3_bind_blob(stmt, 2, parts.key.constData(), parts.key.size(), SQLITE_TRANSIENT);
	const auto inserted = sqlite3_step(stmt) == SQLITE_DONE;
	sqlite3_finalize(stmt);
	sqlite3_close(db);
	return inserted ? QString() : u"无法写入 session"_q;
}

class ColorButton final : public QAbstractButton {
public:
	ColorButton(
		QWidget *parent,
		const QString &text,
		QColor fill,
		QColor hover,
		bool primary)
	: QAbstractButton(parent)
	, _fill(fill)
	, _hover(hover)
	, _primary(primary) {
		setText(text);
		setCursor(Qt::PointingHandCursor);
		setMinimumHeight(36);
		setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
	}

	void setPrimary(bool primary) {
		_primary = primary;
		update();
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		Painter p(this);
		PainterHighQualityEnabler hq(p);
		auto path = QPainterPath();
		path.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
		if (_primary) {
			p.fillPath(path, underMouse() ? _hover : _fill);
			p.setPen(Qt::NoPen);
			p.drawPath(path);
			p.setPen(QColor(0xFF, 0xFF, 0xFF));
		} else {
			p.fillPath(path, underMouse() ? BlueSoft() : QColor(0xFF, 0xFF, 0xFF));
			p.setPen(QColor(0xBF, 0xDB, 0xFE));
			p.drawPath(path);
			p.setPen(Blue());
		}
		p.drawText(rect(), Qt::AlignCenter, text());
	}

	void enterEvent(QEnterEvent *e) override {
		QAbstractButton::enterEvent(e);
		update();
	}

	void leaveEvent(QEvent *e) override {
		QAbstractButton::leaveEvent(e);
		update();
	}

private:
	QColor _fill;
	QColor _hover;
	bool _primary = false;

};

class DrawerButton final : public QAbstractButton {
public:
	DrawerButton(QWidget *parent, const QString &text, QColor fill, QColor hover)
	: QAbstractButton(parent)
	, _fill(fill)
	, _hover(hover) {
		setText(text);
		setCursor(Qt::PointingHandCursor);
		setFixedHeight(28);
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		Painter p(this);
		PainterHighQualityEnabler hq(p);
		auto path = QPainterPath();
		path.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
		p.fillPath(path, underMouse() ? _hover : _fill);
		p.setPen(QColor(0xFF, 0xFF, 0xFF));
		p.drawText(rect(), Qt::AlignCenter, text());
	}

	void enterEvent(QEnterEvent *e) override {
		QAbstractButton::enterEvent(e);
		update();
	}

	void leaveEvent(QEvent *e) override {
		QAbstractButton::leaveEvent(e);
		update();
	}

private:
	QColor _fill;
	QColor _hover;

};

class AccountRow final : public QAbstractButton {
public:
	AccountRow(
		QWidget *parent,
		not_null<Main::Account*> account,
		int index,
		bool current)
	: QAbstractButton(parent)
	, _account(account)
	, _index(index)
	, _current(current) {
		setCheckable(true);
		setCursor(Qt::PointingHandCursor);
		setFixedHeight(56);
		setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
		const auto user = account->session().user();
		_name = user->name();
		_username = user->username();
		_phone = user->phone();
		_id = QString::number(account->session().userId().bare);
		_initial = _name.isEmpty() ? u"?"_q : _name.left(1);
		auto search = _name;
		if (!_username.isEmpty()) {
			search += u" @"_q + _username;
		}
		if (!_phone.isEmpty()) {
			search += u" "_q + _phone;
		}
		search += u" "_q + _id;
		_search = search;
	}

	[[nodiscard]] Main::Account *account() const {
		return _account;
	}

	[[nodiscard]] int index() const {
		return _index;
	}

	[[nodiscard]] QString title() const {
		return _name;
	}

	[[nodiscard]] bool matches(const QString &query) const {
		return query.isEmpty() || _search.contains(query, Qt::CaseInsensitive);
	}

protected:
	void paintEvent(QPaintEvent *e) override {
		Painter p(this);
		PainterHighQualityEnabler hq(p);
		const auto selected = isChecked();
		auto path = QPainterPath();
		path.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
		p.fillPath(path, selected ? BlueSoft() : QColor(0xFF, 0xFF, 0xFF));
		p.setPen(selected ? Blue() : QColor(0xE2, 0xE8, 0xF0));
		p.drawPath(path);

		const auto box = QRect(10, 18, 18, 18);
		p.setPen(selected ? Blue() : QColor(0x94, 0xA3, 0xB8));
		p.setBrush(selected ? Blue() : QColor(0xFF, 0xFF, 0xFF));
		p.drawRoundedRect(box, 4, 4);
		if (selected) {
			p.setPen(QPen(QColor(0xFF, 0xFF, 0xFF), 2));
			p.drawLine(QPoint(14, 27), QPoint(17, 31));
			p.drawLine(QPoint(17, 31), QPoint(24, 22));
		}

		const auto avatar = QRect(38, 10, 36, 36);
		p.setPen(Qt::NoPen);
		p.setBrush(Blue());
		p.drawEllipse(avatar);
		p.setPen(QColor(0xFF, 0xFF, 0xFF));
		p.drawText(avatar, Qt::AlignCenter, _initial);

		auto textLeft = 84;
		p.setPen(QColor(0x11, 0x18, 0x27));
		auto nameFont = font();
		nameFont.setBold(true);
		p.setFont(nameFont);
		p.drawText(textLeft, 24, _name);
		if (_current) {
			const auto nameWidth = p.fontMetrics().horizontalAdvance(_name);
			const auto badge = QRect(textLeft + nameWidth + 8, 8, 36, 18);
			p.setPen(Qt::NoPen);
			p.setBrush(BlueSoft());
			p.drawRoundedRect(badge, 6, 6);
			p.setPen(Blue());
			auto badgeFont = font();
			badgeFont.setBold(false);
			p.setFont(badgeFont);
			p.drawText(badge, Qt::AlignCenter, u"当前"_q);
		}
		auto detail = QString();
		if (!_username.isEmpty()) {
			detail += u"@"_q + _username;
		}
		if (!_phone.isEmpty()) {
			if (!detail.isEmpty()) {
				detail += u"  "_q;
			}
			detail += _phone;
		}
		if (!detail.isEmpty()) {
			detail += u"  "_q;
		}
		detail += _id;
		p.setPen(QColor(0x64, 0x74, 0x8B));
		auto detailFont = font();
		detailFont.setBold(false);
		p.setFont(detailFont);
		p.drawText(textLeft, 44, detail);
	}

private:
	Main::Account *_account = nullptr;
	int _index = 0;
	bool _current = false;
	QString _name;
	QString _username;
	QString _phone;
	QString _id;
	QString _initial;
	QString _search;

};

class ExportDialog final : public QDialog {
public:
	explicit ExportDialog(QWidget *parent)
	: QDialog(parent) {
		setWindowTitle(u"导出账号"_q);
		resize(520, 640);
		setStyleSheet(u"QDialog { background: #F8FAFC; }"_q);
		const auto root = new QVBoxLayout(this);
		root->setContentsMargins(16, 14, 16, 14);
		root->setSpacing(8);
		const auto title = new QLabel(u"导出账号"_q, this);
		auto titleFont = title->font();
		titleFont.setBold(true);
		title->setFont(titleFont);
		root->addWidget(title);
		const auto hint = new QLabel(
			u"勾选要导出的账号，每个账号独立导出、互不混号"_q,
			this);
		hint->setWordWrap(true);
		auto hintPalette = hint->palette();
		hintPalette.setColor(QPalette::WindowText, QColor(0x47, 0x55, 0x69));
		hint->setPalette(hintPalette);
		root->addWidget(hint);
		_search = new QLineEdit(this);
		_search->setPlaceholderText(u"搜索昵称、用户名或 ID"_q);
		_search->setMinimumHeight(34);
		_search->setStyleSheet(
			u"QLineEdit { background: #FFFFFF; border: 1px solid #BFDBFE; border-radius: 8px; padding: 4px 10px; }"_q);
		root->addWidget(_search);
		const auto tools = new QHBoxLayout();
		_all = new ColorButton(this, u"全选"_q, Blue(), BlueHover(), false);
		_none = new ColorButton(this, u"取消全选"_q, Blue(), BlueHover(), false);
		_count = new QLabel(u"已选 0 / 0"_q, this);
		auto countFont = _count->font();
		countFont.setBold(true);
		_count->setFont(countFont);
		tools->addWidget(_all);
		tools->addWidget(_none);
		tools->addStretch();
		tools->addWidget(_count);
		root->addLayout(tools);
		_scroll = new QScrollArea(this);
		_scroll->setWidgetResizable(true);
		_scroll->setFrameShape(QFrame::NoFrame);
		_scroll->setStyleSheet(u"QScrollArea { background: transparent; }"_q);
		_list = new QWidget(_scroll);
		_list->setStyleSheet(u"background: transparent;"_q);
		_listLayout = new QVBoxLayout(_list);
		_listLayout->setContentsMargins(0, 0, 0, 0);
		_listLayout->setSpacing(6);
		_scroll->setWidget(_list);
		root->addWidget(_scroll, 1);
		const auto formats = new QHBoxLayout();
		_tdata = new ColorButton(this, u"独立 tdata 文件夹"_q, Blue(), BlueHover(), true);
		_zip = new ColorButton(this, u"独立 .zip 压缩包"_q, Blue(), BlueHover(), false);
		_json = new ColorButton(this, u"JSON / Session"_q, Blue(), BlueHover(), false);
		formats->addWidget(_tdata);
		formats->addWidget(_zip);
		formats->addWidget(_json);
		root->addLayout(formats);
		_dir = new QLineEdit(this);
		_dir->setPlaceholderText(u"导出目录"_q);
		_dir->setMinimumHeight(34);
		_dir->setStyleSheet(
			u"QLineEdit { background: #FFFFFF; border: 1px solid #BFDBFE; border-radius: 8px; padding: 4px 10px; }"_q);
		const auto pick = new ColorButton(this, u"选择目录"_q, Blue(), BlueHover(), false);
		pick->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
		pick->setMinimumWidth(96);
		const auto dirRow = new QHBoxLayout();
		dirRow->addWidget(_dir, 1);
		dirRow->addWidget(pick);
		root->addLayout(dirRow);
		const auto actions = new QHBoxLayout();
		_start = new ColorButton(this, u"开始导出"_q, Blue(), BlueHover(), true);
		const auto cancel = new ColorButton(this, u"取消"_q, Blue(), BlueHover(), false);
		actions->addWidget(_start);
		actions->addWidget(cancel);
		root->addLayout(actions);
		_result = new QLabel(this);
		_result->setWordWrap(true);
		_result->setTextInteractionFlags(Qt::TextSelectableByMouse);
		root->addWidget(_result);
		_open = new ColorButton(this, u"打开导出目录"_q, Blue(), BlueHover(), false);
		_open->hide();
		root->addWidget(_open);
		fillAccounts();
		connect(_search, &QLineEdit::textChanged, this, [=](const QString &) {
			applyFilter();
		});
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
			QDesktopServices::openUrl(QUrl::fromLocalFile(_dir->text().trimmed()));
		});
		connect(_tdata, &QAbstractButton::clicked, this, [=] { setFormat(Format::Tdata); });
		connect(_zip, &QAbstractButton::clicked, this, [=] { setFormat(Format::Zip); });
		connect(_json, &QAbstractButton::clicked, this, [=] { setFormat(Format::Json); });
	}

private:
	void fillAccounts() {
		const auto &active = Core::App().domain().active();
		for (const auto &[index, account] : Core::App().domain().accounts()) {
			if (!account->sessionExists()) {
				continue;
			}
			const auto row = new AccountRow(
				_list,
				account.get(),
				index,
				account.get() == &active);
			_listLayout->addWidget(row);
			_rows.push_back(row);
			connect(row, &QAbstractButton::toggled, this, [=](bool) {
				refreshCount();
			});
		}
		_listLayout->addStretch();
		refreshCount();
	}

	void applyFilter() {
		const auto query = _search->text().trimmed();
		for (const auto row : _rows) {
			row->setVisible(row->matches(query));
		}
	}

	void setAll(bool on) {
		for (const auto row : _rows) {
			if (row->isVisible()) {
				row->setChecked(on);
			}
		}
		refreshCount();
	}

	void refreshCount() {
		auto selected = 0;
		for (const auto row : _rows) {
			if (row->isChecked()) {
				++selected;
			}
		}
		_count->setText(
			u"已选 "_q + QString::number(selected)
				+ u" / "_q + QString::number(int(_rows.size())));
	}

	void setFormat(Format format) {
		_format = format;
		_tdata->setPrimary(format == Format::Tdata);
		_zip->setPrimary(format == Format::Zip);
		_json->setPrimary(format == Format::Json);
	}

	void exportSelected() {
		const auto root = _dir->text().trimmed();
		if (root.isEmpty()) {
			_result->setText(u"请先选择导出目录"_q);
			return;
		}
		auto lines = QStringList();
		for (const auto row : _rows) {
			if (!row->isChecked()) {
				continue;
			}
			const auto account = row->account();
			if (!account || !account->sessionExists()) {
				lines.push_back(row->title() + u"  失败：账号已退出"_q);
				continue;
			}
			const auto folder = root + '/' + QString::number(
				account->session().userId().bare);
			auto error = QString();
			if (_format == Format::Json) {
				error = ExportJson(account, folder);
			} else {
				error = ExportTdata(account, row->index(), folder);
				if (error.isEmpty() && _format == Format::Zip) {
					const auto zip = folder + u".zip"_q;
					QFile::remove(zip);
					QProcess process;
					process.start(
						u"tar"_q,
						{ u"-a"_q, u"-cf"_q, zip, u"-C"_q, folder, u"."_q });
					if (!process.waitForFinished(60000) || process.exitCode() != 0) {
						error = u"无法写成 zip"_q;
					} else {
						QDir(folder).removeRecursively();
					}
				}
			}
			lines.push_back(row->title() + (error.isEmpty()
				? u"  成功"_q
				: (u"  失败："_q + error)));
			QApplication::processEvents();
		}
		_result->setText(lines.isEmpty() ? u"请先勾选账号"_q : lines.join('\n'));
		_open->setVisible(!lines.isEmpty());
	}

	QLineEdit *_search = nullptr;
	ColorButton *_all = nullptr;
	ColorButton *_none = nullptr;
	QLabel *_count = nullptr;
	QScrollArea *_scroll = nullptr;
	QWidget *_list = nullptr;
	QVBoxLayout *_listLayout = nullptr;
	ColorButton *_tdata = nullptr;
	ColorButton *_zip = nullptr;
	ColorButton *_json = nullptr;
	QLineEdit *_dir = nullptr;
	ColorButton *_start = nullptr;
	QLabel *_result = nullptr;
	ColorButton *_open = nullptr;
	Format _format = Format::Tdata;
	std::vector<AccountRow*> _rows;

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
