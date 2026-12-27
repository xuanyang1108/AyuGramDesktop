#pragma once

#include "ui/rp_widget.h"

namespace Main {
class Session;
} // namespace Main

namespace Ayu::AccountCleaner {

class Engine;

class Panel final : public Ui::RpWidget {
public:
	Panel(QWidget *parent, not_null<Main::Session*> session);
	~Panel();

protected:
	void paintEvent(QPaintEvent *e) override;
	void resizeEvent(QResizeEvent *e) override;

private:
	void setup();
	void refresh();
	void rebuildCleanupList();
	void rebuildBotList();
	void rebuildParseHints();
	void showTab(int tab);
	void persistFromUi();
	void updateGeometry();

	const not_null<Main::Session*> _session;
	const std::unique_ptr<Engine> _engine;

	object_ptr<Ui::RpWidget> _header = { nullptr };
	object_ptr<Ui::RpWidget> _tabs = { nullptr };
	object_ptr<Ui::ScrollArea> _scroll = { nullptr };
	object_ptr<Ui::RpWidget> _cleanupPage = { nullptr };
	object_ptr<Ui::RpWidget> _botPage = { nullptr };
	object_ptr<Ui::RpWidget> _footer = { nullptr };

	int _tab = 0;
	rpl::lifetime _lifetime;

};

} // namespace Ayu::AccountCleaner
