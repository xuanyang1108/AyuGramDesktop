// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/observer/observer_window.h"

#include "ayu/features/observer/observer_controller.h"
#include "ayu/features/observer/observer_detail.h"
#include "ayu/features/observer/observer_panel.h"
#include "core/application.h"
#include "main/main_account.h"
#include "main/main_domain.h"
#include "main/main_session.h"
#include "mainwindow.h"
#include "styles/style_observer.h"
#include "window/window_session_controller.h"

#include "base/unique_qptr.h"

namespace Ayu::Observer {
namespace {

base::weak_qptr<Panel> ActivePanel;
base::weak_qptr<DetailPanel> ActiveDetail;
base::weak_ptr<Window::SessionController> ActiveController;
rpl::lifetime WindowLifetime;
rpl::lifetime AccountLifetime;
bool Open = false;
bool DetailShown = false;
std::int64_t DetailPeerId = 0;
bool Locking = false;
bool WatchingAccounts = false;

[[nodiscard]] Window::SessionController *LiveController() {
	return ActiveController.get();
}

void CloseDetailNow() {
	DetailShown = false;
	DetailPeerId = 0;
	if (ActiveDetail) {
		ActiveDetail->clearPeer();
		ActiveDetail->hide();
	}
}

} // namespace

void Attach(not_null<Window::SessionController*> controller) {
	const auto switched = ActiveController.get()
		&& ActiveController.get() != controller.get();
	ActiveController = controller;
	Controller::Get(&controller->session());
	const auto window = controller->widget();
	if (!ActivePanel) {
		auto panel = base::make_unique_q<Panel>(window->body(), controller);
		ActivePanel = panel.get();
		panel->hide();
		panel.release();
	} else {
		ActivePanel->rebind(controller);
	}
	if (!ActiveDetail) {
		auto detail = base::make_unique_q<DetailPanel>(window->body(), controller);
		ActiveDetail = detail.get();
		detail->hide();
		detail.release();
	} else {
		ActiveDetail->rebind(controller);
	}
	if (switched) {
		CloseDetailNow();
		if (Open) {
			Controller::Get(&controller->session()).setPanelOpen(true);
		} else {
			Open = Controller::Get(&controller->session()).config().panelOpen;
		}
	} else {
		Open = Controller::Get(&controller->session()).config().panelOpen;
	}
	if (ActivePanel) {
		ActivePanel->setVisible(Open);
		if (Open) {
			ActivePanel->refresh();
		}
	}
	if (ActiveDetail) {
		ActiveDetail->setVisible(false);
	}
	ApplyWindowLock(window);
	LayoutPanel(window);

	WindowLifetime.destroy();
	controller->widget()->sizeValue(
	) | rpl::on_next([=](QSize size) {
		const auto live = LiveController();
		if (!live || Locking) {
			return;
		}
		const auto want = LockedWidth();
		if (size.width() != want) {
			Locking = true;
			live->widget()->resize(want, size.height());
			Locking = false;
		}
		ApplyWindowLock(live->widget());
		LayoutPanel(live->widget());
	}, WindowLifetime);

	if (!WatchingAccounts) {
		WatchingAccounts = true;
		Core::App().domain().activeChanges(
		) | rpl::on_next([=](not_null<Main::Account*>) {
			CloseDetailNow();
		}, AccountLifetime);
	}
}

void TogglePanel(not_null<Window::SessionController*> controller) {
	SetPanelOpen(controller, !Open);
}

void SetPanelOpen(not_null<Window::SessionController*> controller, bool open) {
	ActiveController = controller;
	Open = open;
	if (!open) {
		CloseDetailNow();
	}
	Controller::Get(&controller->session()).setPanelOpen(open);
	if (ActivePanel) {
		ActivePanel->setVisible(open);
		if (open) {
			ActivePanel->refresh();
		}
	}
	if (ActiveDetail) {
		ActiveDetail->setVisible(open && DetailShown);
	}
	ApplyWindowLock(controller->widget());
	controller->widget()->resize(
		LockedWidth(),
		controller->widget()->height());
	LayoutPanel(controller->widget());
	controller->updateColumnLayout();
}

bool PanelOpen() {
	return Open;
}

int PanelWidth() {
	return Open ? st::observerPanelWidth : 0;
}

int LockedWidth() {
	if (!Open) {
		return st::observerCollapsedWidth;
	}
	return DetailShown
		? st::observerDetailExpandedWidth
		: st::observerExpandedWidth;
}

void OpenDetail(std::int64_t peerId) {
	const auto live = LiveController();
	if (!live || !Open || !peerId) {
		return;
	}
	DetailShown = true;
	DetailPeerId = peerId;
	if (ActiveDetail) {
		ActiveDetail->showPeer(peerId);
		ActiveDetail->setVisible(true);
	}
	const auto window = live->widget();
	ApplyWindowLock(window);
	window->resize(LockedWidth(), window->height());
	LayoutPanel(window);
	live->updateColumnLayout();
}

void CloseDetail() {
	CloseDetailNow();
	const auto live = LiveController();
	if (!live) {
		return;
	}
	const auto window = live->widget();
	ApplyWindowLock(window);
	window->resize(LockedWidth(), window->height());
	LayoutPanel(window);
	live->updateColumnLayout();
}

bool DetailOpen() {
	return DetailShown;
}

std::int64_t DetailPeer() {
	return DetailPeerId;
}

void ApplyWindowLock(not_null<Window::MainWindow*> window) {
	const auto width = LockedWidth();
	window->setMinimumWidth(width);
	window->setMaximumWidth(width);
	window->setMaximumHeight(QWIDGETSIZE_MAX);
}

void LayoutPanel(not_null<Window::MainWindow*> window) {
	if (!ActivePanel) {
		return;
	}
	const auto body = window->body();
	const auto width = PanelWidth();
	const auto detail = (Open && DetailShown) ? st::observerDetailWidth : 0;
	ActivePanel->setGeometry(
		body->width() - width - detail,
		0,
		width,
		body->height());
	ActivePanel->raise();
	if (ActiveDetail) {
		ActiveDetail->setGeometry(
			body->width() - detail,
			0,
			detail,
			body->height());
		if (detail) {
			ActiveDetail->raise();
		}
	}
}

} // namespace Ayu::Observer
