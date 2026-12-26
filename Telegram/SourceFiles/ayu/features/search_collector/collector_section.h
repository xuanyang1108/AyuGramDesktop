// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

class QWidget;

namespace Window {
class SessionController;
} // namespace Window

namespace Ayu::SearchCollect {

void ShowPanel(
	not_null<Window::SessionController*> controller,
	int tab = 0,
	bool wide = false,
	bool toggle = true);
void ClosePanel(not_null<Window::SessionController*> controller);
void RebindPanel(not_null<Window::SessionController*> controller);
[[nodiscard]] bool IsPanel(QWidget *widget);
[[nodiscard]] bool PanelShown();
[[nodiscard]] bool PanelColumnActive();
[[nodiscard]] bool PanelExpanded();
[[nodiscard]] int PanelPreferredWidth();
void RememberPanelWidth(int width);
void SetPanelExpanded(bool expanded);

} // namespace Ayu::SearchCollect
