#include "test_support.h"

#include "core/SvgDocument.hpp"
#include "renderloom/Renderer.hpp"
#include "renderloom/Runtime.hpp"

#include <atomic>
#include <string>
#include <thread>
#include <vector>

using namespace renderloom;
namespace svg = renderloom::detail::svg;

namespace {

class FakeRuntime final : public RuntimeEnv {
public:
    explicit FakeRuntime(Kind kind)
        : kind_(kind)
    {
    }

    std::string_view name() const override { return "fake"; }
    Kind kind() const override { return kind_; }
    RuntimeCapabilities capabilities() const override
    {
        return RuntimeCapabilities{RuntimeIsolation::thread, false, true, 1};
    }
    bool submit(JobHandle handle, const RenderRequest&, RuntimeCompletion completion) override
    {
        RuntimeResult result;
        result.ok = true;
        result.svg = payload;
        completion(handle, std::move(result));
        return true;
    }
    bool cancel(JobHandle) override { return false; }
    void cancelAll() override {}
    void shutdown() override {}
    RuntimeStats stats() const override { return {}; }

    std::string payload;

private:
    Kind kind_;
};

std::unique_ptr<Renderer> makeFakeRenderer(std::string payload, RendererConfig config)
{
    config.mathRuntime = std::make_unique<FakeRuntime>(Kind::math);
    static_cast<FakeRuntime*>(config.mathRuntime.get())->payload = payload;
    config.mermaidRuntime = std::make_unique<FakeRuntime>(Kind::mermaid);
    static_cast<FakeRuntime*>(config.mermaidRuntime.get())->payload = payload;
    std::string error;
    auto renderer = createRenderer(std::move(config), &error);
    CHECK_MSG(renderer != nullptr, error);
    return renderer;
}

RenderRequest mathRequest(const std::string& source = "x")
{
    RenderRequest request;
    request.kind = Kind::math;
    request.source = source;
    return request;
}

const char* kPrefix = R"(<svg xmlns="http://www.w3.org/2000/svg" width="10" height="10">)";
const char* kSuffix = "</svg>";

std::string document(const std::string& body)
{
    return std::string(kPrefix) + body + kSuffix;
}

void testForeignObjectIsDropped()
{
    const auto result = svg::normalize(
        document(R"(<foreignObject><div><p>label</p></div></foreignObject><rect width="1" height="1"/>)"),
        svg::Options{});
    CHECK(result.ok);
    CHECK(result.svg.find("foreignObject") == std::string::npos);
    CHECK(result.svg.find("<rect") != std::string::npos);
    CHECK(result.dropped.droppedElements >= 3u);
}

void testDataUrlsAreDropped()
{
    const auto result = svg::normalize(
        document(R"(<a href="data:image/png;base64,AAAA"><rect width="1" height="1"/></a>)"),
        svg::Options{});
    CHECK(result.ok);
    CHECK(result.svg.find("data:") == std::string::npos);
    CHECK(result.svg.find("href=") == std::string::npos);
    CHECK(result.dropped.droppedUrls >= 1u);
}

void testExternalAndJavascriptUrlsAreDropped()
{
    const auto result = svg::normalize(
        document(R"(<a href="https://example.invalid/x"><rect width="1" height="1"/></a>)"
                 R"svg(<a xlink:href="javascript:alert(1)"><rect width="1" height="1"/></a>)svg"),
        svg::Options{});
    CHECK(result.ok);
    CHECK(result.svg.find("https://example.invalid") == std::string::npos);
    CHECK(result.svg.find("javascript:") == std::string::npos);
    CHECK(result.dropped.droppedUrls >= 2u);
}

void testSafeFragmentHrefIsKept()
{
    const auto result = svg::normalize(
        document(R"(<a xlink:href="#target"><rect width="1" height="1"/></a>)"), svg::Options{});
    CHECK(result.ok);
    CHECK(result.svg.find("xlink:href=\"#target\"") != std::string::npos);
    CHECK(result.dropped.droppedUrls == 0u);
}

void testUnknownElementDropsSubtreeAndContinues()
{
    const auto result = svg::normalize(
        document(R"(<unknown><rect width="1" height="1"/></unknown><circle cx="1" cy="1" r="1"/>)"),
        svg::Options{});
    CHECK(result.ok);
    CHECK(result.svg.find("<unknown") == std::string::npos);
    CHECK(result.svg.find("<rect") == std::string::npos);
    CHECK(result.svg.find("<circle") != std::string::npos);
}

void testEventAndUnknownAttributesAreDropped()
{
    const auto result = svg::normalize(
        document(R"svg(<rect width="1" height="1" onclick="evil()" made-up="x" fill="red"/>)svg"),
        svg::Options{});
    CHECK(result.ok);
    CHECK(result.svg.find("onclick") == std::string::npos);
    CHECK(result.svg.find("made-up") == std::string::npos);
    CHECK(result.svg.find("fill=\"red\"") != std::string::npos);
}

void testStylePolicy()
{
    const auto result = svg::normalize(
        document(R"(<text style="vertical-align: -0.4ex; background: url(data:x); color: red">x</text>)"),
        svg::Options{});
    CHECK(result.ok);
    CHECK(result.svg.find("vertical-align") != std::string::npos);
    CHECK(result.svg.find("color: red") != std::string::npos);
    CHECK(result.svg.find("background") == std::string::npos);
    CHECK(result.svg.find("data:") == std::string::npos);
    CHECK(result.dropped.droppedUrls >= 1u);
}

void testStyleElementIsDropped()
{
    const auto result = svg::normalize(
        document(R"(<style>.x{fill:red}</style><rect width="1" height="1"/>)"), svg::Options{});
    CHECK(result.ok);
    CHECK(result.svg.find("<style") == std::string::npos);
    CHECK(result.svg.find("<rect") != std::string::npos);
    CHECK(result.dropped.droppedElements >= 1u);
}

void testDoctypeAndEntityAreRejected()
{
    const auto doctype = svg::normalize(
        R"(<!DOCTYPE svg [<!ENTITY xxe SYSTEM "file:///etc/passwd">]><svg width="1" height="1"/>)",
        svg::Options{});
    CHECK(!doctype.ok);
    CHECK_EQ(static_cast<int>(doctype.errorCode),
             static_cast<int>(RenderErrorCode::svg_parse_failed));

    const auto entity = svg::normalize(
        R"(<!ENTITY xxe SYSTEM "file:///etc/passwd"><svg width="1" height="1"/>)",
        svg::Options{});
    CHECK(!entity.ok);
    CHECK_EQ(static_cast<int>(entity.errorCode),
             static_cast<int>(RenderErrorCode::svg_parse_failed));
}

void testMalformedSvgIsReportedAsParseFailure()
{
    const auto result = svg::normalize("<svg width=\"1\" height=\"1\"><g></svg>", svg::Options{});
    CHECK(!result.ok);
    CHECK_EQ(static_cast<int>(result.errorCode),
             static_cast<int>(RenderErrorCode::svg_parse_failed));
}

void testDepthLimit()
{
    std::string input = R"(<svg width="10" height="10">)";
    for (int i = 0; i < 20; ++i) {
        input += "<g>";
    }
    input += R"(<rect width="1" height="1"/>)";
    for (int i = 0; i < 20; ++i) {
        input += "</g>";
    }
    input += "</svg>";

    svg::Options options;
    options.maxDepth = 4;
    const auto result = svg::normalize(input, options);
    CHECK(!result.ok);
    CHECK_EQ(static_cast<int>(result.errorCode),
             static_cast<int>(RenderErrorCode::svg_parse_failed));
}

void testSanitizeCanBeDisabled()
{
    const std::string input = document(
        R"(<foreignObject><div/></foreignObject><a href="data:text/plain,x"><rect width="1" height="1"/></a>)");
    svg::Options options;
    options.sanitize = false;
    const auto result = svg::normalize(input, options);
    CHECK(result.ok);
    CHECK(result.svg.find("foreignObject") != std::string::npos);
    CHECK(result.svg.find("data:") != std::string::npos);
    CHECK(result.dropped.empty());
}

void testDefaultOptionsSanitize()
{
    const svg::Options options;
    CHECK(options.sanitize);
    CHECK_EQ(std::string(toString(RenderErrorCode::svg_parse_failed)), "svg_parse_failed");
}

void testRendererReportsParseFailure()
{
    RendererConfig config;
    auto renderer = makeFakeRenderer("<svg><g></svg>", std::move(config));
    CHECK(renderer != nullptr);
    if (!renderer) {
        return;
    }
    const auto result = renderer->renderSync(mathRequest("x"));
    CHECK(!result.ok);
    CHECK_EQ(static_cast<int>(result.error.code),
             static_cast<int>(RenderErrorCode::svg_parse_failed));
    renderer->shutdown();
}

void testRendererLogsPolicyOnCompletionThread()
{
    RendererConfig config;
    std::atomic<bool> sawPolicyLog{false};
    std::thread::id logThread;
    config.log = [&sawPolicyLog, &logThread](std::string_view message) {
        if (message.find("svg policy: dropped") != std::string_view::npos) {
            sawPolicyLog.store(true);
            logThread = std::this_thread::get_id();
        }
    };
    auto renderer = makeFakeRenderer(
        document(R"(<foreignObject><div/></foreignObject><rect width="1" height="1"/>)"),
        std::move(config));
    CHECK(renderer != nullptr);
    if (!renderer) {
        return;
    }
    const auto result = renderer->renderSync(mathRequest("x"));
    CHECK(result.ok);
    CHECK(sawPolicyLog.load());
    CHECK(logThread != std::this_thread::get_id());
    renderer->shutdown();
}

} // namespace

int main()
{
    testForeignObjectIsDropped();
    testDataUrlsAreDropped();
    testExternalAndJavascriptUrlsAreDropped();
    testSafeFragmentHrefIsKept();
    testUnknownElementDropsSubtreeAndContinues();
    testEventAndUnknownAttributesAreDropped();
    testStylePolicy();
    testStyleElementIsDropped();
    testDoctypeAndEntityAreRejected();
    testMalformedSvgIsReportedAsParseFailure();
    testDepthLimit();
    testSanitizeCanBeDisabled();
    testDefaultOptionsSanitize();
    testRendererReportsParseFailure();
    testRendererLogsPolicyOnCompletionThread();
    return testResult("test_svg_policy");
}
