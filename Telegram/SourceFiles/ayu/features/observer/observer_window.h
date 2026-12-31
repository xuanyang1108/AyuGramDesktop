// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include <cstdint>

namespace Window {
class SessionController;
class MainWindow;
} // namespace Window

namespace Ayu::Observer {

void Attach(not_null<Window::SessionController*> controller);
void TogglePanel(not_null<Window::SessionController*> controller);
void SetPanelOpen(not_null<Window::SessionController*> controller, bool open);
[[nodiscard]] bool PanelOpen();
[[nodiscard]] int PanelWidth();
[[nodiscard]] int LockedWidth();
void OpenDetail(std::int64_t peerId);
void CloseDetail();
[[nodiscard]] bool DetailOpen();
[[nodiscard]] std::int64_t DetailPeer();
void ApplyWindowLock(not_null<Window::MainWindow*> window);
void LayoutPanel(not_null<Window::MainWindow*> window);

} // namespace Ayu::Observer
