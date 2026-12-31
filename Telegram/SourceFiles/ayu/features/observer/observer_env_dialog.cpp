// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/observer/observer_env_dialog.h"

#include "ayu/features/observer/observer_env.h"
#include "ayu/features/observer/observer_light.h"
#include "core/file_utilities.h"
#include "window/window_session_controller.h"

#include <array>

#include <QtCore/QPointer>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QVBoxLayout>

namespace Ayu::Observer {
namespace {

class EnvDialog final : public LightDialog {
public:
	EnvDialog(
		QWidget *parent,
		not_null<Window::SessionController*> controller)
	: LightDialog(parent)
	, _controller(controller) {
		setWindowTitle(u"环境隔离"_q);
		resize(460, 640);
		const auto root = new QVBoxLayout(this);
		root->setContentsMargins(12, 12, 12, 12);
		root->setSpacing(8);
		const auto proxy = CurrentProxy();
		const auto status = CurrentStatus();
		root->addWidget(new LightLabel(this, u"独立代理强绑 & 禁直连防漏"_q, QColor(0x0F, 0x17, 0x2A), true));
		const auto tabs = new QHBoxLayout();
		const auto names = std::array{ u"SOCKS5"_q, u"HTTP"_q, u"MTProto"_q };
		for (auto i = 0; i != 3; ++i) {
			const auto tab = new LightPillButton(
				this,
				names[i],
				int(proxy.kind) == i ? PillKind::Green : PillKind::Ghost);
			tabs->addWidget(tab);
			connect(tab, &QAbstractButton::clicked, this, [=] { _kind = i; });
		}
		root->addLayout(tabs);
		_kind = int(proxy.kind);
		_host = MakeLightField(this, u"代理服务器 IP / 域名"_q);
		_host->setText(QString::fromStdString(proxy.host));
		_port = MakeLightField(this, u"端口"_q);
		if (proxy.port) {
			_port->setText(QString::number(proxy.port));
		}
		_user = MakeLightField(this, u"代理账号（可选）"_q);
		_user->setText(QString::fromStdString(proxy.user));
		_password = MakeLightField(this, u"代理密码（可选）"_q);
		_password->setText(QString::fromStdString(proxy.password));
		_password->setEchoMode(QLineEdit::Password);
		root->addWidget(_host);
		root->addWidget(_port);
		root->addWidget(_user);
		root->addWidget(_password);
		const auto killRow = new QHBoxLayout();
		killRow->addWidget(new LightLabel(this, u"代理断开时强制断网"_q, QColor(0x0F, 0x17, 0x2A)));
		killRow->addStretch();
		_kill = new LightToggleSwitch(this, true);
		_kill->setChecked(proxy.killSwitch);
		killRow->addWidget(_kill);
		root->addLayout(killRow);
		_status = new LightLabel(
			this,
			(proxy.host.empty() || proxy.port <= 0)
				? u"未启用（本机直连）"_q
				: (status.latencyMs >= 0
					? (u"已连接 · "_q + QString::number(status.latencyMs) + u"ms"_q)
					: u"未核验"_q),
			QColor(0x47, 0x55, 0x69));
		root->addWidget(_status);
		const auto check = new LightPillButton(this, u"重新测速核验"_q, PillKind::Ghost);
		root->addWidget(check);
		connect(check, &QAbstractButton::clicked, this, [=] {
			saveProxy();
			CheckProxy([=](EnvStatus next) {
				_status->setText(next.latencyMs >= 0
					? (u"已连接 · "_q + QString::number(next.latencyMs) + u"ms"_q)
					: u"未核验"_q);
			});
		});

		const auto identity = CurrentIdentity();
		root->addWidget(new LightLabel(this, u"虚拟电脑身份伪装"_q, QColor(0x0F, 0x17, 0x2A), true));
		_device = MakeLightField(this, u"虚拟设备型号"_q);
		_device->setText(QString::fromStdString(identity.deviceModel));
		_system = MakeLightField(this, u"虚拟系统版本"_q);
		_system->setText(QString::fromStdString(identity.systemVersion));
		_lang = MakeLightField(this, u"客户端语言"_q);
		_lang->setText(QString::fromStdString(identity.langCode));
		root->addWidget(_device);
		root->addWidget(_system);
		root->addWidget(_lang);
		const auto random = new LightPillButton(this, u"随机生成一套虚拟电脑"_q, PillKind::Ghost);
		const auto saveId = new LightPillButton(this, u"保存虚拟身份"_q, PillKind::Primary);
		root->addWidget(random);
		root->addWidget(saveId);
		connect(random, &QAbstractButton::clicked, this, [=] {
			const auto next = RandomIdentity();
			_device->setText(QString::fromStdString(next.deviceModel));
			_system->setText(QString::fromStdString(next.systemVersion));
			_lang->setText(u"zh-hans"_q);
		});
		connect(saveId, &QAbstractButton::clicked, this, [=] {
			auto next = CurrentIdentity();
			next.deviceModel = _device->text().trimmed().toStdString();
			next.systemVersion = _system->text().trimmed().toStdString();
			next.langCode = _lang->text().trimmed().toStdString();
			SaveIdentity(next);
			_controller->showToast(u"虚拟身份已保存"_q);
		});

		root->addWidget(new LightLabel(this, u"当前多开目录隔离状态"_q, QColor(0x0F, 0x17, 0x2A), true));
		root->addWidget(new LightLabel(this, InstancePathLabel(), QColor(0x47, 0x55, 0x69)));
		const auto clone = new LightPillButton(this, u"一键克隆新多开目录"_q, PillKind::Green);
		const auto open = new LightPillButton(this, u"打开目录"_q, PillKind::Ghost);
		root->addWidget(clone);
		root->addWidget(open);
		connect(clone, &QAbstractButton::clicked, this, [=] {
			const auto path = CloneInstance();
			_controller->showToast(path.isEmpty() ? u"克隆失败"_q : (u"已生成 "_q + path));
		});
		connect(open, &QAbstractButton::clicked, this, [=] {
			File::ShowInFolder(InstancePathLabel());
		});
	}

private:
	void saveProxy() {
		auto next = CurrentProxy();
		next.kind = (_kind == 1)
			? ProxyKind::Http
			: (_kind == 2)
			? ProxyKind::Mtproto
			: ProxyKind::Socks5;
		next.host = _host->text().trimmed().toStdString();
		next.port = _port->text().toInt();
		next.user = _user->text().toStdString();
		next.password = _password->text().toStdString();
		next.killSwitch = _kill->isChecked();
		SaveProxy(next);
	}

	const not_null<Window::SessionController*> _controller;
	int _kind = 0;
	QLineEdit *_host = nullptr;
	QLineEdit *_port = nullptr;
	QLineEdit *_user = nullptr;
	QLineEdit *_password = nullptr;
	LightToggleSwitch *_kill = nullptr;
	LightLabel *_status = nullptr;
	QLineEdit *_device = nullptr;
	QLineEdit *_system = nullptr;
	QLineEdit *_lang = nullptr;
};

QPointer<EnvDialog> Shown;

} // namespace

void ShowEnvDialog(
		QWidget *parent,
		not_null<Window::SessionController*> controller) {
	if (Shown) {
		Shown->raise();
		Shown->activateWindow();
		return;
	}
	const auto dialog = new EnvDialog(parent, controller);
	dialog->setAttribute(Qt::WA_DeleteOnClose);
	Shown = dialog;
	dialog->show();
}

} // namespace Ayu::Observer
