// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "base/object_ptr.h"
#include "ui/rp_widget.h"
#include "ui/widgets/buttons.h"
#include "ui/widgets/fields/input_field.h"

namespace Window {
class SessionController;
} // namespace Window

namespace Ayu::Observer {

class Panel final : public Ui::RpWidget {
public:
	Panel(
		QWidget *parent,
		not_null<Window::SessionController*> controller);
	~Panel();

protected:
	void paintEvent(QPaintEvent *e) override;
	void resizeEvent(QResizeEvent *e) override;
	void mousePressEvent(QMouseEvent *e) override;

private:
	void rebuild();
	void layoutChildren();
	void paintCollect(Painter &p);
	void paintEnv(Painter &p);
	void pickPushTarget();
	void saveProxyFromFields();
	void saveIdentityFromFields();

	const not_null<Window::SessionController*> _controller;
	int _page = 0;
	int _previewTab = 0;
	int _proxyTab = 0;
	int _scroll = 0;

	object_ptr<Ui::InputField> _threshold = { nullptr };
	object_ptr<Ui::InputField> _interval = { nullptr };
	object_ptr<Ui::InputField> _host = { nullptr };
	object_ptr<Ui::InputField> _port = { nullptr };
	object_ptr<Ui::InputField> _user = { nullptr };
	object_ptr<Ui::InputField> _password = { nullptr };
	object_ptr<Ui::InputField> _device = { nullptr };
	object_ptr<Ui::InputField> _system = { nullptr };
	object_ptr<Ui::InputField> _lang = { nullptr };
	object_ptr<Ui::RoundButton> _close = { nullptr };

};

} // namespace Ayu::Observer
