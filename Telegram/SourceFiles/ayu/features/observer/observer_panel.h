// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ui/rp_widget.h"

#include <vector>

class QLineEdit;
class QScrollArea;
class QVBoxLayout;
class QWidget;

namespace Window {
class SessionController;
} // namespace Window

namespace Ayu::Observer {

class LightLabel;
class LightPillButton;
class LightToggleSwitch;

class Panel final : public Ui::RpWidget {
public:
	Panel(
		QWidget *parent,
		not_null<Window::SessionController*> controller);
	~Panel();

	void refresh();
	void rebuildSoon();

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

	const not_null<Window::SessionController*> _controller;
	int _page = 0;
	bool _channelMode = false;
	LightPillButton *_collectTab = nullptr;
	LightPillButton *_pushTab = nullptr;
	LightPillButton *_blackTab = nullptr;
	LightPillButton *_status = nullptr;
	LightPillButton *_groupTab = nullptr;
	LightPillButton *_channelTab = nullptr;
	Ui::RpWidget *_groupIcon = nullptr;
	Ui::RpWidget *_channelIcon = nullptr;
	QLineEdit *_search = nullptr;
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
