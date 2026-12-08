#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "renderloom/types.h"

// NDJSON v1 wire protocol between the host and a qjs renderer worker.
//
// One UTF-8 JSON object per line. The worker sends `ready` first, then one
// `response` per `request`; `shutdown` asks the worker to exit. The protocol
// carries text only: no paths, no binaries, no host objects.

namespace renderloom::protocol {

inline constexpr int kVersion = 1;
inline constexpr std::size_t kMaxRequestBytes = 1u << 20;
inline constexpr std::size_t kMaxResponseBytes = 16u << 20;
inline constexpr std::size_t kMaxIdBytes = 128;
inline constexpr std::size_t kMaxErrorMessageBytes = 4096;

struct ReadyInfo {
    int protocolVersion = 0;
    std::string worker;
    std::string rendererVersion;
    std::string runtimeVersion;
    std::vector<std::string> capabilities;
};

struct Response {
    std::string id;
    bool ok = false;
    std::string svg;
    RenderError error;
    long long elapsedMs = 0;
};

// request envelope for one render job
std::string encodeRequest(unsigned long long id, const RenderRequest& request);

// shutdown envelope
std::string encodeShutdown();

// Returns false and fills `error` on malformed input or unsupported messages.
bool decodeReady(std::string_view line, ReadyInfo* info, std::string* error);
bool decodeResponse(std::string_view line, Response* response, std::string* error);

// Message type of a decoded line, or an empty string when the line is not a
// JSON object with a string `type` field.
std::string messageType(std::string_view line);

// Maps a worker error code (wire string) to the library error taxonomy.
ErrorCode errorCodeFromWorkerCode(std::string_view code);

} // namespace renderloom::protocol
