// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ui/rp_widget.h"

namespace Main {
class Session;
} // namespace Main

class QCheckBox;
class QFrame;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QVBoxLayout;

namespace Ayu::AccountCleaner {

class Engine;

class Panel final : public Ui::RpWidget {
public:
	Panel(QWidget *parent, not_null<Main::Session*> session);
	~Panel();

	void setSession(not_null<Main::Session*> session);
	void scanPreview();

protected:
	void paintEvent(QPaintEvent *e) override;

private:
	void setup();
	void bindEngine();
	void loadFieldsFromConfig();
	void refresh();
	void rebuildCleanupList();
	void rebuildParseHints();
	void rebuildFollowLists();
	void persistFromUi();
	[[nodiscard]] Engine &engine() const;
	[[nodiscard]] QFrame *makeCard(QWidget *parent);
	[[nodiscard]] QLabel *makeChip(QWidget *parent, const QString &text, const QString &kind);

	not_null<Main::Session*> _session;
	Engine *_engine = nullptr;

	QLabel *_statAll = nullptr;
	QLabel *_statPending = nullptr;
	QLabel *_statProtected = nullptr;
	QVBoxLayout *_cleanupList = nullptr;
	QVBoxLayout *_followLists = nullptr;
	QPushButton *_expandAll = nullptr;
	QLabel *_parsed = nullptr;
	QLineEdit *_folderName = nullptr;
	QCheckBox *_folderOn = nullptr;
	QCheckBox *_archiveOn = nullptr;
	QCheckBox *_localOnly = nullptr;
	QCheckBox *_clearCache = nullptr;
	QLabel *_status = nullptr;
	QPushButton *_preview = nullptr;
	QPushButton *_start = nullptr;

	bool _loadingFields = false;
	rpl::lifetime _lifetime;
	rpl::lifetime _engineLifetime;
};

} // namespace Ayu::AccountCleaner
