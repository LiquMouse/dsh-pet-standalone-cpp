// host 模块的 JSON 别名。
//
// 统一用 ordered_json：配置里的 `memes` 顺序是**可见语义**（chatImageLimit 的“前 N 张”
// 与交给模型看的清单都按书写顺序走），nlohmann 的默认 json 会按字典序重排键，那会改掉语义。
#pragma once

#include <nlohmann/json.hpp>

namespace dsh::host {

using Json = nlohmann::ordered_json;

}  // namespace dsh::host
