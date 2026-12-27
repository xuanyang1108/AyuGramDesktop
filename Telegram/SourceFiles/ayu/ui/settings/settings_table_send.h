// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

class QWidget;

namespace Ui {
class VerticalLayout;
} // namespace Ui

namespace Window {
class Controller;
} // namespace Window

namespace Settings {

void FillTableSendSetup(
	not_null<Ui::VerticalLayout*> layout,
	not_null<Window::Controller*> window,
	Fn<void()> openLive,
	Fn<void()> refresh);
void FillTableSendLive(
	not_null<Ui::VerticalLayout*> layout,
	not_null<Window::Controller*> window,
	Fn<void()> refresh);

} // namespace Settings
