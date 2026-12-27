#include "ayu/features/account_cleaner/cleaner_layout.h"

#include "ayu/features/account_cleaner/cleaner_config.h"
#include "ayu/features/account_cleaner/cleaner_panel.h"
#include "main/main_session.h"
#include "styles/style_ayu_styles.h"
#include "window/main_window.h"
#include "window/window_controller.h"
#include "window/window_session_controller.h"

#include <rpl/variable.h>

namespace Ayu::AccountCleaner {
namespace {

rpl::variable<bool> PanelOpenState = false;
base::weak_ptr<Window::MainWindow> PrimaryWindow;
Main::Session *BoundSession = nullptr;
object_ptr<Panel> BoundPanel = { nullptr };

} // namespace

int PanelWidth() {
	return st::accountCleanerPanelWidth;
}

int LockedWindowWidth() {
	return st::accountCleanerWindowWidth
		+ (PanelOpen() ? PanelWidth() : 0);
}

bool PanelOpen() {
	return PanelOpenState.current();
}

rpl::producer<bool> PanelOpenValue() {
	return PanelOpenState.value();
}

void ApplyWindowLock(not_null<Window::MainWindow*> window) {
	if (!window->controller().isPrimary()) {
		return;
	}
	const auto width = LockedWindowWidth();
	window->setMinimumWidth(width);
	window->setMaximumWidth(width);
	if (window->isMaximized() || window->isFullScreen()) {
		window->showNormal();
	}
	if (window->width() != width) {
		window->resize(width, window->height());
	}
	window->recountGeometryConstraints();
}

void SetPanelOpen(bool open) {
	if (PanelOpenState.current() == open) {
		if (const auto window = PrimaryWindow.get()) {
			ApplyWindowLock(window);
		}
		return;
	}
	PanelOpenState = open;
	if (BoundPanel) {
		BoundPanel->setVisible(open);
	}
	if (const auto window = PrimaryWindow.get()) {
		ApplyWindowLock(window);
		window->updateControlsGeometry();
	}
}

void TogglePanel(Window::SessionController *controller) {
	if (controller) {
		BindSession(&controller->session());
	}
	SetPanelOpen(!PanelOpen());
}

void BindSession(Main::Session *session) {
	if (BoundSession == session && BoundPanel) {
		return;
	}
	BoundSession = session;
	BoundPanel.destroy();
	const auto window = PrimaryWindow.get();
	if (!window || !session) {
		return;
	}
	const auto body = window->bodyWidget();
	const auto parent = (body && body->parentWidget())
		? body->parentWidget()
		: static_cast<QWidget*>(window);
	BoundPanel.create(parent, session);
	BoundPanel->raise();
	BoundPanel->setVisible(PanelOpen());
	window->updateControlsGeometry();
}

void SetupPrimaryWindow(not_null<Window::MainWindow*> window) {
	if (!window->controller().isPrimary()) {
		return;
	}
	PrimaryWindow = window;
	ApplyWindowLock(window);
	window->sizeValue(
	) | rpl::on_next([=](QSize size) {
		const auto locked = LockedWindowWidth();
		if (size.width() != locked) {
			ApplyWindowLock(window);
		}
	}, window->lifetime());
	PanelOpenValue(
	) | rpl::on_next([=](bool) {
		window->updateControlsGeometry();
	}, window->lifetime());
}

Panel *CurrentPanel() {
	return BoundPanel.data();
}

} // namespace Ayu::AccountCleaner
