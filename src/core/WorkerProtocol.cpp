#include "core/WorkerProtocol.hpp"

#include <nlohmann/json.hpp>

#include <limits>

namespace renderloom::detail::protocol {

namespace {

using Json = nlohmann::json;

// 解析JOSN文本对象，返回Json对象
bool parseObject(std::string_view line, Json* out)
{
    if (line.empty() || line.size() > kMaxResponseBytes) {
        return false;
    }
    // 解析
    auto parsed = Json::parse(line.begin(), line.end(), nullptr, false);
    if (parsed.is_discarded() || !parsed.is_object()) {
        return false;
    }
    *out = std::move(parsed);
    return true;
}

// 主题对象
Json themeObject(const MermaidTheme& theme)
{
    Json variables = Json::object();
    for (const auto& [name, value] : theme.variables) {
        variables[name] = value;
    }
    return Json{{"name", theme.name}, {"variables", std::move(variables)}};
}

} // namespace

// 编码请求 见协议docs/PROTOCOL.md
std::string encodeRequest(unsigned long long id, const RenderRequest& request)
{
    Json params = Json::object();
    params["source"] = request.source;

    if (request.kind == Kind::math) {
        params["display"] = request.display;
        if (request.wrapTopLevelLineBreaks) {
            params["wrapTopLevelLineBreaks"] = true;
        }
    } else {
        const auto theme = themeObject(request.mermaidTheme);
        params["theme"] = theme.at("name");
        if (!request.mermaidTheme.variables.empty()) {
            params["themeVariables"] = theme.at("variables");
        }
    }

    const Json envelope{
        {"type", "request"},
        {"id", std::to_string(id)},
        {"op", "render"},
        {"params", std::move(params)},
    };
    return envelope.dump();
}

// 编码shutdown请求
std::string encodeShutdown()
{
    return Json{{"type", "shutdown"}}.dump();
}

// 解析消息类型 见协议docs/PROTOCOL.md
std::string messageType(std::string_view line)
{
    Json object;
    if (!parseObject(line, &object)) {
        return {};
    }
    const auto it = object.find("type");
    if (it == object.end() || !it->is_string()) {
        return {};
    }
    return it->get<std::string>();
}

// 错误码转换
RenderErrorCode errorCodeFromWorkerCode(std::string_view code)
{
    if (code == "invalid_json" || code == "invalid_request" || code == "unsupported_op") {
        return RenderErrorCode::invalid_request;
    }
    if (code == "unsupported_renderer") {
        return RenderErrorCode::protocol_error;
    }
    if (code == "source_too_large") {
        return RenderErrorCode::source_too_large;
    }
    if (code == "result_too_large") {
        return RenderErrorCode::result_too_large;
    }
    if (code == "render_failed") {
        return RenderErrorCode::render_failed;
    }
    return RenderErrorCode::internal;
}

// 解码完成
bool decodeReady(std::string_view line, ReadyInfo* info, std::string* error)
{
    // 接收JSON对象
    Json object;
    if (!parseObject(line, &object)) {
        *error = "ready message is not a JSON object";
        return false;
    }
    if (!object.contains("protocolVersion") || !object["protocolVersion"].is_number_integer()) {
        *error = "ready message has no protocolVersion";
        return false;
    }
    if (!object.contains("worker") || !object["worker"].is_string()) {
        *error = "ready message has no worker name";
        return false;
    }
    if (!object.contains("capabilities") || !object["capabilities"].is_array()) {
        *error = "ready message has no capabilities";
        return false;
    }

    // 按协议docs/PROTOCOL.md接收字段信息
    ReadyInfo parsed;
    parsed.protocolVersion = object["protocolVersion"].get<int>();
    parsed.worker = object["worker"].get<std::string>();
    if (object.contains("rendererVersion") && object["rendererVersion"].is_string()) {
        parsed.rendererVersion = object["rendererVersion"].get<std::string>();
    }
    if (object.contains("runtimeVersion") && object["runtimeVersion"].is_string()) {
        parsed.runtimeVersion = object["runtimeVersion"].get<std::string>();
    }
    for (const auto& capability : object["capabilities"]) {
        if (capability.is_string()) {
            parsed.capabilities.push_back(capability.get<std::string>());
        }
    }
    *info = std::move(parsed);
    return true;
}

// 解码协议响应 docx/PROTOCOL.md
bool decodeResponse(std::string_view line, Response* response, std::string* error)
{
    Json object;
    if (!parseObject(line, &object)) {
        *error = "response is not a JSON object";
        return false;
    }
    if (object.value("type", std::string()) != "response") {
        *error = "message is not a response";
        return false;
    }
    if (!object.contains("id") || !object["id"].is_string()) {
        *error = "response has no id";
        return false;
    }
    if (!object.contains("ok") || !object["ok"].is_boolean()) {
        *error = "response has no boolean ok";
        return false;
    }

    Response parsed;
    parsed.id = object["id"].get<std::string>();
    if (parsed.id.size() > kMaxIdBytes) {
        *error = "response id is too long";
        return false;
    }
    parsed.ok = object["ok"].get<bool>();
    if (object.contains("elapsedMs") && object["elapsedMs"].is_number()) {
        parsed.elapsedMs = object["elapsedMs"].get<long long>();
    }

    if (parsed.ok) {
        if (object.contains("error")) {
            *error = "success response carries an error object";
            return false;
        }
        const auto it = object.find("result");
        if (it == object.end() || !it->is_object()) {
            *error = "success response has no result object";
            return false;
        }
        const auto svgIt = it->find("svg");
        if (svgIt == it->end() || !svgIt->is_string()) {
            *error = "success response has no svg string";
            return false;
        }
        parsed.svg = svgIt->get<std::string>();
    } else {
        if (object.contains("result")) {
            *error = "failure response carries a result object";
            return false;
        }
        const auto it = object.find("error");
        if (it == object.end() || !it->is_object()) {
            *error = "failure response has no error object";
            return false;
        }
        const auto codeIt = it->find("code");
        if (codeIt == it->end() || !codeIt->is_string()) {
            *error = "error object has no code";
            return false;
        }
        const auto messageIt = it->find("message");
        parsed.error.message = messageIt != it->end() && messageIt->is_string()
                                   ? messageIt->get<std::string>()
                                   : std::string();
        if (parsed.error.message.size() > kMaxErrorMessageBytes) {
            parsed.error.message.resize(kMaxErrorMessageBytes);
        }
        parsed.error.code = errorCodeFromWorkerCode(codeIt->get<std::string>());
        if (it->contains("retryable") && (*it)["retryable"].is_boolean()) {
            parsed.error.retryable = (*it)["retryable"].get<bool>();
        }
    }

    *response = std::move(parsed);
    return true;
}

} // namespace renderloom::detail::protocol
