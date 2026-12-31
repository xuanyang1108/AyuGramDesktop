// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ui/rp_widget.h"
#include "rpl/lifetime.h"

#include <vector>

class QLineEdit;
class QScrollArea;
class QGridLayout;
class QVBoxLayout;
class QWidget;

namespace Window {
class SessionController;
} // namespace Window

namespace Ayu::Observer {

class LightCard;
class LightLabel;
class LightPillButton;
class LightToggleSwitch;
class ObserverSearch;

class Panel final : public Ui::RpWidget {
public:
	Panel(
		QWidget *parent,
		not_null<Window::SessionController*> controller);
	~Panel();

	void refresh();
	void rebuildSoon();
	void rebind(not_null<Window::SessionController*> controller);

protected:
	void paintEvent(QPaintEvent *e) override;

private:
	void build();
	void showPage(int page);
	void syncRows();
	void applyFilter();
	void syncBlacklist();
	void showCollectMenu(std::int64_t peerId, QPoint globalPos);
	void showBotDialog();
	void showChannelPicker();
	void scheduleSync();
	void syncAccounts();
	void watchSession();
	[[nodiscard]] Window::SessionController *controller() const;

	Window::SessionController *_controller = nullptr;
	rpl::lifetime _sessionLifetime;
	rpl::lifetime _accountsLifetime;
	bool _syncScheduled = false;
	int _page = 0;
	bool _channelMode = false;
	LightPillButton *_collectTab = nullptr;
	LightPillButton *_pushTab = nullptr;
	LightPillButton *_blackTab = nullptr;
	LightCard *_accountsCard = nullptr;
	LightLabel *_accountsTitle = nullptr;
	LightLabel *_accountsSummary = nullptr;
	QWidget *_accountsGrid = nullptr;
	QGridLayout *_accountsLayout = nullptr;
	LightPillButton *_groupTab = nullptr;
	LightPillButton *_channelTab = nullptr;
	ObserverSearch *_search = nullptr;
	QWidget *_collectPage = nullptr;
	QWidget *_pushPage = nullptr;
	QWidget *_blackPage = nullptr;
	QScrollArea *_scroll = nullptr;
	QWidget *_list = nullptr;
	QVBoxLayout *_listLayout = nullptr;
	LightToggleSwitch *_pushToggle = nullptr;
	LightPillButton *_bindBot = nullptr;
	LightPillButton *_channel = nullptr;
	LightPillButton *_freq = nullptr;
	LightPillButton *_testPush = nullptr;
	LightPillButton *_split = nullptr;
	LightPillButton *_combined = nullptr;
	LightPillButton *_openDir = nullptr;
	LightLabel *_blackCount = nullptr;
	QLineEdit *_blackSearch = nullptr;
	LightPillButton *_exportBlack = nullptr;
	QWidget *_blackList = nullptr;
	QVBoxLayout *_blackLayout = nullptr;
	std::vector<Ui::RpWidget*> _rows;

};

} // namespace Ayu::Observer
