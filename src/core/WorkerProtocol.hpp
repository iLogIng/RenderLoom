#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "renderloom/Errors.hpp"
#include "renderloom/Types.hpp"

// Internal JSON envelope between the host and an embedded renderer bundle.
//
// The thread runtime passes one JSON object to the bundle and receives one JSON
// response. The request/response helpers are the active path; the ready and
// shutdown helpers are retained as internal compatibility code for the bundle
// metadata and tests.
//
// The envelope carries text only: no paths, no binaries, no host objects. It is
// an implementation detail, not a public extension point.

namespace renderloom::detail::protocol {

inline constexpr int kVersion = 1;
inline constexpr std::size_t kMaxRequestBytes = 1u << 20;
inline constexpr std::size_t kMaxResponseBytes = 16u << 20;
inline constexpr std::size_t kMaxIdBytes = 128;
inline constexpr std::size_t kMaxErrorMessageBytes = 4096;

// 准备信息
struct ReadyInfo {
    int protocolVersion = 0;
    std::string worker;
    std::string rendererVersion;
    std::string runtimeVersion;
    std::vector<std::string> capabilities;
};

// 协议响应
struct Response {
    std::string id;
    bool ok = false;
    std::string svg;
    RenderError error;
    long long elapsedMs = 0;
};

std::string encodeRequest(unsigned long long id, const RenderRequest& request);
std::string encodeShutdown();

bool decodeReady(std::string_view line, ReadyInfo* info, std::string* error);
bool decodeResponse(std::string_view line, Response* response, std::string* error);

std::string messageType(std::string_view line);

RenderErrorCode errorCodeFromWorkerCode(std::string_view code);

} // namespace renderloom::detail::protocol
