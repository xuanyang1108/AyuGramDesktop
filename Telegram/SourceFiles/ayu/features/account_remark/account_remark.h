// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#pragma once

#include <rpl/producer.h>

#include <QtCore/QString>

namespace Ayu::AccountRemark {

[[nodiscard]] QString Get(uint64 sessionId);
void Set(uint64 sessionId, const QString &text);
[[nodiscard]] rpl::producer<QString> Value(uint64 sessionId);

} // namespace Ayu::AccountRemark
