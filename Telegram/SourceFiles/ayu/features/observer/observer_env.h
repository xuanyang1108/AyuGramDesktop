// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include "ayu/features/observer/observer_types.h"
#include "mtproto/mtproto_proxy_data.h"

#include <QtCore/QString>

namespace Ayu::Observer {

void LoadEnv();
void ApplyEnv();

[[nodiscard]] IdentitySettings CurrentIdentity();
[[nodiscard]] ProxySettings CurrentProxy();
[[nodiscard]] bool KillSwitchEnabled();
[[nodiscard]] bool HasCustomIdentity();

[[nodiscard]] QString EffectiveDeviceModel(const QString &fallback);
[[nodiscard]] QString EffectiveSystemVersion(const QString &fallback);
[[nodiscard]] QString EffectiveLangCode(const QString &fallback);

[[nodiscard]] MTP::ProxyData MakeProxyData(const ProxySettings &proxy);
void SaveProxy(const ProxySettings &proxy);
void SaveIdentity(const IdentitySettings &identity);
[[nodiscard]] IdentitySettings RandomIdentity();

void CheckProxy(Fn<void(EnvStatus)> done);
[[nodiscard]] EnvStatus CurrentStatus();

[[nodiscard]] QString CloneInstance();
[[nodiscard]] QString InstancePathLabel();

} // namespace Ayu::Observer
