// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include <QtCore/QString>

namespace Ui {
class VerticalLayout;
} // namespace Ui

namespace Main {
class Session;
} // namespace Main

namespace Window {
class Controller;
} // namespace Window

class PeerData;

namespace Settings {

void ShowJoinedGroupPicker(
	not_null<Window::Controller*> window,
	Main::Session *session,
	const QString &title,
	bool allowBroadcast,
	bool requireForwarding,
	bool requireCanPost,
	bool closeAfterPick,
	Fn<void(not_null<PeerData*>)> chosen);

void FillTableSendList(
	not_null<Ui::VerticalLayout*> layout,
	not_null<Window::Controller*> window,
	Fn<void(QString)> openEdit,
	Fn<void(QString)> openLive,
	Fn<void()> refresh);
void FillTableSendEdit(
	not_null<Ui::VerticalLayout*> layout,
	not_null<Window::Controller*> window,
	const QString &taskId,
	Fn<void(QString)> openLive,
	Fn<void()> refresh);
void FillTableSendLive(
	not_null<Ui::VerticalLayout*> layout,
	not_null<Window::Controller*> window,
	const QString &taskId,
	Fn<void(QString)> openLive,
	Fn<void()> refresh);

} // namespace Settings
