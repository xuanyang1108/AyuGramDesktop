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

namespace Ayu::Observer {

void ShowEnvDialog(
	QWidget *parent,
	not_null<Window::SessionController*> controller);

} // namespace Ayu::Observer
