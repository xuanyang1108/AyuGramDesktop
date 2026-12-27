// This is the source code of AyuGram for Desktop.
//
// We do not and cannot prevent the use of our code,
// but be respectful and credit the original author.
//
// Copyright @Radolyn, 2026
#include "ayu/features/user_relay/relay_errors.h"

#include <algorithm>

namespace UserRelay {

int RpcWaitSeconds(const QString &code) {
	const auto split = code.lastIndexOf(QLatin1Char('_'));
	if (split < 0) {
		return 0;
	}
	auto ok = false;
	const auto seconds = code.mid(split + 1).toInt(&ok);
	return (ok && seconds > 0) ? seconds : 0;
}

bool RpcWaitError(const QString &code) {
	return code.startsWith(QString::fromUtf8("FLOOD_WAIT_"))
		|| code.startsWith(QString::fromUtf8("FLOOD_PREMIUM_WAIT_"))
		|| code.startsWith(QString::fromUtf8("SLOWMODE_WAIT_"));
}

QString TranslateRpcError(const QString &code) {
	if (code.isEmpty()) {
		return QString::fromUtf8("发送失败");
	}
	if (code == QString::fromUtf8("USER_BANNED_IN_CHANNEL")) {
		return QString::fromUtf8("该号在目标群被禁言/封禁");
	} else if (code == QString::fromUtf8("CHAT_WRITE_FORBIDDEN")) {
		return QString::fromUtf8("目标群禁止发言");
	} else if (code == QString::fromUtf8("CHAT_SEND_PLAIN_FORBIDDEN")) {
		return QString::fromUtf8("目标群禁止发文字");
	} else if (code == QString::fromUtf8("CHAT_RESTRICTED")) {
		return QString::fromUtf8("目标群已被限制");
	} else if (code == QString::fromUtf8("CHANNEL_PRIVATE")
		|| code == QString::fromUtf8("PEER_ID_INVALID")
		|| code == QString::fromUtf8("USER_NOT_PARTICIPANT")) {
		return QString::fromUtf8("该号未加入目标群或群已私密");
	} else if (code == QString::fromUtf8("MESSAGE_TOO_LONG")) {
		return QString::fromUtf8("消息字数超限");
	} else if (code.startsWith(QString::fromUtf8("SLOWMODE_WAIT_"))) {
		return QString::fromUtf8("触发群慢速模式，需等待 ")
			+ QString::number(std::max(RpcWaitSeconds(code), 1))
			+ QString::fromUtf8(" 秒");
	} else if (code.startsWith(QString::fromUtf8("FLOOD_WAIT_"))
		|| code.startsWith(QString::fromUtf8("FLOOD_PREMIUM_WAIT_"))) {
		return QString::fromUtf8("发送过快触发限流，需等待 ")
			+ QString::number(std::max(RpcWaitSeconds(code), 1))
			+ QString::fromUtf8(" 秒");
	}
	return QString::fromUtf8("发送失败 (") + code + QString::fromUtf8(")");
}

} // namespace UserRelay
