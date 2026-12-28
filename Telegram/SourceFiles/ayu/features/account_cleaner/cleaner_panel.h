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
class QSpinBox;
class QVBoxLayout;
class QWidget;

namespace Ayu::AccountCleaner {

class Engine;

class Panel final : public Ui::RpWidget {
public:
	Panel(QWidget *parent, not_null<Main::Session*> session);
	~Panel();

	void setSession(not_null<Main::Session*> session);

protected:
	void paintEvent(QPaintEvent *e) override;
	void resizeEvent(QResizeEvent *e) override;

private:
	void setup();
	void bindEngine();
	void loadFieldsFromConfig();
	void refreshAccount();
	void refresh();
	void rebuildCleanupList();
	void rebuildBotList();
	void rebuildParseHints();
	void showTab(int tab);
	void persistFromUi();
	void syncScopeButtons();
	[[nodiscard]] Engine &engine() const;
	[[nodiscard]] QFrame *makeCard(QWidget *parent);
	[[nodiscard]] QLabel *makeChip(QWidget *parent, const QString &text, const QString &kind);

	not_null<Main::Session*> _session;
	Engine *_engine = nullptr;

	QLabel *_title = nullptr;
	QLabel *_account = nullptr;
	QLabel *_runPill = nullptr;
	QPushButton *_stopAll = nullptr;
	QPushButton *_close = nullptr;
	QPushButton *_tabCleanup = nullptr;
	QPushButton *_tabBots = nullptr;
	QWidget *_cleanupPage = nullptr;
	QWidget *_botPage = nullptr;
	QLabel *_statAll = nullptr;
	QLabel *_statPending = nullptr;
	QLabel *_statProtected = nullptr;
	QVBoxLayout *_cleanupList = nullptr;
	QPlainTextEdit *_follow = nullptr;
	QLabel *_parsed = nullptr;
	QLineEdit *_groupFolder = nullptr;
	QLineEdit *_channelFolder = nullptr;
	QLineEdit *_botFolder = nullptr;
	QCheckBox *_groupFolderOn = nullptr;
	QCheckBox *_groupArchiveOn = nullptr;
	QCheckBox *_channelFolderOn = nullptr;
	QCheckBox *_channelArchiveOn = nullptr;
	QCheckBox *_botFolderOn = nullptr;
	QCheckBox *_botArchiveOn = nullptr;
	QLineEdit *_keyword = nullptr;
	QSpinBox *_timeout = nullptr;
	QSpinBox *_interval = nullptr;
	QPushButton *_scopeAll = nullptr;
	QPushButton *_scopeTargets = nullptr;
	QPushButton *_scopeFolder = nullptr;
	QLabel *_botTested = nullptr;
	QLabel *_botOnline = nullptr;
	QLabel *_botFailed = nullptr;
	QVBoxLayout *_botList = nullptr;
	QLabel *_status = nullptr;
	QPushButton *_preview = nullptr;
	QPushButton *_start = nullptr;
	QPushButton *_startAll = nullptr;
	QPushButton *_copy = nullptr;

	int _tab = 0;
	bool _loadingFields = false;
	rpl::lifetime _lifetime;
	rpl::lifetime _engineLifetime;

};

} // namespace Ayu::AccountCleaner
