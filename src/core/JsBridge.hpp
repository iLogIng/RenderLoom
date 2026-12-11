#pragma once

#include <cstddef>
#include <string>
#include <string_view>

#include "renderloom/Errors.hpp"
#include "renderloom/Types.hpp"

// Internal JSON envelope between the host and an embedded renderer bundle.
//
// The thread runtime passes one JSON object to the bundle and receives one JSON response.
// The bundle metadata is read directly by QuickJsEngine,
// so this bridge contains only the request/response path.
//
// The envelope carries text only: no paths, no binaries, no host objects.
// It is an implementation detail, not a public extension point.

namespace renderloom::detail::jsbridge {

inline constexpr int kVersion = 1;
inline constexpr std::size_t kMaxRequestBytes = 1u << 20;
inline constexpr std::size_t kMaxResponseBytes = 16u << 20;
inline constexpr std::size_t kMaxIdBytes = 128;
inline constexpr std::size_t kMaxErrorMessageBytes = 4096;

// 线程内渲染响应
struct Response {
    std::string id;
    bool ok = false;
    std::string svg;
    RenderError error;
    long long elapsedMs = 0;
};

// 编码请求
std::string encodeRequest(unsigned long long id, const RenderRequest& request);

// 解码请求
bool decodeResponse(std::string_view json, Response* response, std::string* error);

// 渲染任务的错误码
RenderErrorCode errorCodeFromWorkerCode(std::string_view code);

} // namespace renderloom::detail::jsbridge
