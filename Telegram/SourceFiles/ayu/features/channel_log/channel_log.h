// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "base/basic_types.h"

namespace Window {
class Controller;
} // namespace Window

namespace Ayu::ChannelLog {

void Start();
void ShowSettings(not_null<Window::Controller*> window);

} // namespace Ayu::ChannelLog
