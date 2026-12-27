// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include <QtCore/QString>

namespace UserRelay {

[[nodiscard]] QString TranslateRpcError(const QString &code);
[[nodiscard]] int RpcWaitSeconds(const QString &code);
[[nodiscard]] bool RpcWaitError(const QString &code);

} // namespace UserRelay
