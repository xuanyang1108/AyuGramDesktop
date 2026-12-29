// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/account_import/account_import.h"

#include "ayu/features/observer/observer_env.h"
#include "ayu/features/observer/observer_light.h"
#include "ayu/libs/sqlite/sqlite3.h"
#include "settings.h"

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
#include <QtWidgets/QAbstractButton>
#include <QtWidgets/QFileDialog>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QTextEdit>
#include <QtWidgets/QVBoxLayout>

namespace Ayu::AccountImport {
namespace {

void CopyTree(const QString &from, const QString &to) {
	QDir().mkpath(to);
	auto iterator = QDirIterator(
		from,
		QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot);
	while (iterator.hasNext()) {
		iterator.next();
		const auto info = iterator.fileInfo();
		const auto dest = to + '/' + info.fileName();
		if (info.isDir()) {
			CopyTree(info.absoluteFilePath(), dest);
		} else {
			QFile::copy(info.absoluteFilePath(), dest);
		}
	}
}

[[nodiscard]] QString FindTdataRoot(const QString &path) {
	if (QFileInfo::exists(path + u"/key_datas"_q)) {
		return path;
	}
	if (QFileInfo::exists(path + u"/tdata/key_datas"_q)) {
		return path + u"/tdata"_q;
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
	for (const auto &entry : dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
		if (const auto nested = FindTdataRoot(dir.filePath(entry)); !nested.isEmpty()) {
			roots.push_back(nested);
		}
	}
	return roots;
}

[[nodiscard]] QString NextAccountDir() {
	const auto parent = QFileInfo(cWorkingDir()).absolutePath();
	for (auto index = 2; index < 100; ++index) {
		const auto dest = parent + u"/Account_%1"_q.arg(index, 2, 10, QChar('0'));
		if (!QDir(dest).exists()) {
			return dest;
		}
	}
	return {};
}

[[nodiscard]] QString CreateInstance(
		const QString &tdataRoot,
		const QString &authNote) {
	const auto dest = NextAccountDir();
	if (dest.isEmpty()) {
		return {};
	}
	QDir().mkpath(dest);
	const auto exe = cExeDir() + cExeName();
	QFile::copy(exe, dest + '/' + cExeName());
	if (QDir(cWorkingDir() + u"modules"_q).exists()) {
		CopyTree(cWorkingDir() + u"modules"_q, dest + u"/modules"_q);
	}
	if (!tdataRoot.isEmpty()) {
		CopyTree(tdataRoot, dest + u"/tdata"_q);
	}
	QFile portable(dest + u"/TelegramForcePortable"_q);
	if (portable.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		portable.write("1");
	}
	const auto identity = Ayu::Observer::RandomIdentity();
	auto file = QFile(dest + u"/observer.json"_q);
	if (file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		const auto json = QString(
			"{\n"
			"  \"identity\": {\n"
			"    \"deviceModel\": \"%1\",\n"
			"    \"systemVersion\": \"%2\",\n"
			"    \"langCode\": \"zh-hans\"\n"
			"  }\n"
			"}\n")
			.arg(QString::fromStdString(identity.deviceModel))
			.arg(QString::fromStdString(identity.systemVersion));
		file.write(json.toUtf8());
	}
	if (!authNote.isEmpty()) {
		auto note = QFile(dest + u"/import_auth.json"_q);
		if (note.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
			note.write(authNote.toUtf8());
		}
	}
	QProcess::startDetached(dest + '/' + cExeName(), {}, dest);
	return dest;
}

[[nodiscard]] QString ReadSessionNote(const QString &path) {
	sqlite3 *db = nullptr;
	const auto utf = path.toUtf8();
	if (sqlite3_open_v2(utf.constData(), &db, SQLITE_OPEN_READONLY, nullptr) != SQLITE_OK) {
		if (db) {
			sqlite3_close(db);
		}
		return {};
	}
	sqlite3_stmt *stmt = nullptr;
	QString note;
	if (sqlite3_prepare_v2(
			db,
			"SELECT dc_id, auth_key FROM sessions LIMIT 1",
			-1,
			&stmt,
			nullptr) == SQLITE_OK
		&& sqlite3_step(stmt) == SQLITE_ROW) {
		const auto dc = sqlite3_column_int(stmt, 0);
		const auto bytes = sqlite3_column_bytes(stmt, 1);
		const auto blob = static_cast<const char*>(sqlite3_column_blob(stmt, 1));
		note = QStringLiteral("{\"dc_id\":%1,\"auth_key\":\"%2\"}")
			.arg(dc)
			.arg(QString::fromLatin1(QByteArray(blob, bytes).toHex()));
	}
	if (stmt) {
		sqlite3_finalize(stmt);
	}
	sqlite3_close(db);
	return note;
}

class ImportDialog final : public Ayu::Observer::LightDialog {
public:
	explicit ImportDialog(QWidget *parent)
	: LightDialog(parent) {
		setWindowTitle(u"导入账号"_q);
		resize(480, 420);
		const auto root = new QVBoxLayout(this);
		const auto hint = new QLabel(
			u"支持 tdata 文件夹、批量上级目录、zip，以及 JSON / .session。每个账号会生成独立的 Account_XX 目录。"_q,
			this);
		hint->setWordWrap(true);
		hint->setAutoFillBackground(false);
		auto hintPalette = hint->palette();
		hintPalette.setColor(QPalette::WindowText, QColor(0x0F, 0x17, 0x2A));
		hint->setPalette(hintPalette);
		root->addWidget(hint);
		const auto buttons = new QHBoxLayout();
		const auto tdata = new Ayu::Observer::LightPillButton(
			this,
			u"选择 tdata / zip"_q,
			Ayu::Observer::PillKind::Primary);
		const auto json = new Ayu::Observer::LightPillButton(
			this,
			u"选择 JSON / .session"_q,
			Ayu::Observer::PillKind::Ghost);
		buttons->addWidget(tdata);
		buttons->addWidget(json);
		root->addLayout(buttons);
		_log = new QTextEdit(this);
		_log->setReadOnly(true);
		_log->setAutoFillBackground(true);
		auto palette = _log->palette();
		palette.setColor(QPalette::Base, QColor(0xFF, 0xFF, 0xFF));
		palette.setColor(QPalette::Text, QColor(0x0F, 0x17, 0x2A));
		_log->setPalette(palette);
		root->addWidget(_log, 1);
		connect(tdata, &QAbstractButton::clicked, this, [=] { pickTdata(); });
		connect(json, &QAbstractButton::clicked, this, [=] { pickJson(); });
	}

private:
	void append(const QString &text) {
		_log->append(text);
	}

	void pickTdata() {
		auto chosen = QFileDialog::getExistingDirectory(
			this,
			u"选择 tdata 文件夹或上级目录"_q);
		if (chosen.isEmpty()) {
			chosen = QFileDialog::getOpenFileName(
				this,
				u"或选择 zip 压缩包"_q,
				QString(),
				u"Zip (*.zip)"_q);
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
				append(u"无法解开 zip"_q);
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
			append(u"没有找到可读取的 tdata"_q);
			return;
		}
		for (const auto &root : roots) {
			const auto dest = CreateInstance(root, QString());
			append(dest.isEmpty()
				? u"创建独立目录失败"_q
				: (u"已启动 "_q + dest));
		}
		_temp = std::move(temp);
	}

	void pickJson() {
		const auto paths = QFileDialog::getOpenFileNames(
			this,
			u"选择 JSON 或 Session 文件"_q,
			QString(),
			u"账号文件 (*.json *.session)"_q);
		for (const auto &path : paths) {
			auto note = QString();
			if (path.endsWith(u".json"_q, Qt::CaseInsensitive)) {
				auto file = QFile(path);
				if (file.open(QIODevice::ReadOnly)) {
					note = QString::fromUtf8(file.readAll());
				}
				const auto session = QFileInfo(path).dir().filePath(
					QFileInfo(path).completeBaseName() + u".session"_q);
				if (note.isEmpty() || !note.contains(u"auth_key"_q)) {
					if (QFileInfo::exists(session)) {
						note = ReadSessionNote(session);
					}
				}
			} else {
				note = ReadSessionNote(path);
			}
			const auto sibling = FindTdataRoot(QFileInfo(path).absolutePath());
			const auto dest = CreateInstance(sibling, note);
			append(dest.isEmpty()
				? (u"导入失败："_q + path)
				: (u"已启动 "_q + dest));
		}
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
