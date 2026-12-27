#pragma once

#include <rpl/producer.h>

namespace Window {
class MainWindow;
class SessionController;
} // namespace Window

namespace Main {
class Session;
} // namespace Main

class MainWindow;

namespace Ayu::AccountCleaner {

void SetupPrimaryWindow(not_null<Window::MainWindow*> window);
void TogglePanel(Window::SessionController *controller);
void SetPanelOpen(bool open);
[[nodiscard]] bool PanelOpen();
[[nodiscard]] rpl::producer<bool> PanelOpenValue();
[[nodiscard]] int LockedWindowWidth();
[[nodiscard]] int PanelWidth();
void ApplyWindowLock(not_null<Window::MainWindow*> window);
void BindSession(Main::Session *session);

class Panel;
[[nodiscard]] Panel *CurrentPanel();

} // namespace Ayu::AccountCleaner
