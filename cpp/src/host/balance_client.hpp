// 余额查询（宿主侧唯一查询点）：按服务商映射到余额/用量接口。
//
// 失败口径统一：provider 只负责成功路径，任何失败一律落成
// unsupported / credential-missing / fetch-error —— 绝不静默伪造 0 余额。
#pragma once

#include <functional>
#include <string>

#include "app_settings.hpp"
#include "json_types.hpp"

namespace dsh::host {

using KeyResolver = std::function<std::string(const std::string& credentialRef)>;

// 查询一次余额，返回写进 sections.balance 的 data
Json QueryBalance(const std::string& provider, const KeyResolver& resolveKey, const HttpFn& http);

// 已登记（可查余额）的服务商 id → 需要的密钥名（空串 = 无密钥；nullopt = 不支持查询）
struct BalanceProviderInfo {
  std::string id;
  std::string keyRef;      // 空串 = 该路由没有 API Key
  std::string shape;       // money / windows
};

}  // namespace dsh::host
