// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "settings/settings_common.h"
#include "settings/settings_common_session.h"

namespace Window {
class SessionController;
} // namespace Window

namespace Settings {

class AyuUserRelay : public Section<AyuUserRelay> {
public:
	AyuUserRelay(
		QWidget *parent,
		not_null<Window::SessionController*> controller);

	[[nodiscard]] rpl::producer<QString> title() override;

private:
	void setupContent();

	const not_null<Window::SessionController*> _controller;
	Ui::VerticalLayout *_content = nullptr;

};

void OpenAyuUserRelayPanel(not_null<Window::SessionController*> controller);
void ToggleAyuUserRelayPanel(not_null<Window::SessionController*> controller);
[[nodiscard]] bool AyuUserRelayPanelOpen();
void SaveAyuUserRelayPanel();
void SaveAndCloseAyuUserRelayPanel();

} // namespace Settings
