#pragma once

#include "base/object_ptr.h"
#include "ui/rp_widget.h"
#include "ui/widgets/scroll_area.h"

namespace Main {
class Session;
} // namespace Main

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
	void refreshAccount();
	void refresh();
	void rebuildCleanupList();
	void rebuildBotList();
	void rebuildParseHints();
	void showTab(int tab);
	void persistFromUi();
	void updateGeometry();
	[[nodiscard]] Engine &engine() const;

	not_null<Main::Session*> _session;
	Engine *_engine = nullptr;

	object_ptr<Ui::RpWidget> _header = { nullptr };
	object_ptr<Ui::RpWidget> _tabs = { nullptr };
	object_ptr<Ui::ScrollArea> _scroll = { nullptr };
	object_ptr<Ui::RpWidget> _cleanupPage = { nullptr };
	object_ptr<Ui::RpWidget> _botPage = { nullptr };
	object_ptr<Ui::RpWidget> _footer = { nullptr };

	int _tab = 0;
	rpl::lifetime _lifetime;
	rpl::lifetime _engineLifetime;

};

} // namespace Ayu::AccountCleaner
