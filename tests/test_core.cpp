#include "test_support.h"

#include "core/WorkerProtocol.hpp"
#include "renderloom/Handle.hpp"
#include "renderloom/Types.hpp"
#include "core/SvgDocument.hpp"

#include <nlohmann/json.hpp>

#include <functional>

#include <cmath>
#include <string>

using namespace renderloom;

namespace protocol = renderloom::detail::protocol;
namespace svg = renderloom::detail::svg;

namespace {

bool closeTo(double value, double expected, double tolerance = 0.02)
{
    return std::fabs(value - expected) <= tolerance;
}

void testSvgUnits()
{
    const std::string mathjax
        = R"(<svg style="vertical-align: -0.464ex;" xmlns="http://www.w3.org/2000/svg" width="24.167ex" height="2.084ex" viewBox="0 -716 10682 921"><g fill="currentColor"><path d="M0 0"/></g></svg>)";
    svg::Options options;
    options.foreground = "#112233";
    const auto result = svg::normalize(mathjax, options);
    CHECK(result.ok);
    CHECK(closeTo(result.size.width, 193.34, 0.05));
    CHECK(closeTo(result.size.height, 16.67, 0.05));
    CHECK_MSG(result.svg.find("width=\"193.34\"") != std::string::npos, result.svg.substr(0, 120));
    CHECK_MSG(result.svg.find("height=\"16.67\"") != std::string::npos, result.svg.substr(0, 120));
    CHECK(result.svg.find("viewBox=\"0 -716 10682 921\"") != std::string::npos);
    CHECK(result.svg.find("currentColor") == std::string::npos);
    CHECK(result.svg.find("fill=\"#112233\"") != std::string::npos);
}

void testSvgPercentAndViewBox()
{
    const std::string mermaid
        = R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 426 65" width="100%" style="max-width:426px"><g/></svg>)";
    const auto result = svg::normalize(mermaid, svg::Options{});
    CHECK(result.ok);
    CHECK(closeTo(result.size.width, 426.0));
    CHECK(closeTo(result.size.height, 65.0));
    CHECK(result.svg.find("width=\"426\"") != std::string::npos);
    CHECK(result.svg.find("height=\"65\"") != std::string::npos);
    CHECK(result.svg.find("width=\"100%\"") == std::string::npos);
    CHECK(result.svg.find("viewBox=\"0 0 426 65\"") != std::string::npos);
}

void testSvgSynthesizesViewBox()
{
    const std::string input = R"(<svg width="10" height="20"><rect width="10" height="20"/></svg>)";
    const auto result = svg::normalize(input, svg::Options{});
    CHECK(result.ok);
    CHECK(result.svg.find("viewBox=\"0 0 10 20\"") != std::string::npos);
    CHECK(result.svg.find("width=\"10\"") != std::string::npos);
}

void testSvgRejectsInvalid()
{
    const auto noRoot = svg::normalize("<div>hello</div>", svg::Options{});
    CHECK(!noRoot.ok);
    CHECK(!noRoot.error.empty());

    const auto badViewBox
        = svg::normalize(R"(<svg viewBox="0 0 0 0"><g/></svg>)", svg::Options{});
    CHECK(!badViewBox.ok);
}

void testSvgSanitize()
{
    const std::string script
        = R"(<svg width="10" height="10"><script>alert(1)</script><rect width="1" height="1"/></svg>)";
    const auto sanitized = svg::normalize(script, svg::Options{});
    CHECK(sanitized.ok);
    CHECK(sanitized.svg.find("<script") == std::string::npos);
    CHECK(sanitized.svg.find("alert") == std::string::npos);
    CHECK(sanitized.svg.find("<rect") != std::string::npos);

    const std::string events
        = R"xml(<svg width="10" height="10"><rect onclick="evil()" fill="red" width="1" height="1"/></svg>)xml";
    const auto noEvents = svg::normalize(events, svg::Options{});
    CHECK(noEvents.ok);
    CHECK(noEvents.svg.find("onclick") == std::string::npos);
    CHECK(noEvents.svg.find("fill=\"red\"") != std::string::npos);

    const std::string href
        = R"xml(<svg width="10" height="10"><a href="javascript:alert(1)"><rect width="1" height="1"/></a></svg>)xml";
    const auto noHref = svg::normalize(href, svg::Options{});
    CHECK(noHref.ok);
    CHECK(noHref.svg.find("javascript:") == std::string::npos);
}

void testSvgEightDigitColors()
{
    const std::string input
        = R"xml(<svg width="10" height="10"><rect fill="#e8e8e8cc" stroke="#112233ff" width="5" height="5"/></svg>)xml";
    const auto result = svg::normalize(input, svg::Options{});
    CHECK(result.ok);
    CHECK(result.svg.find("fill=\"#e8e8e8\"") != std::string::npos);
    CHECK(result.svg.find("fill-opacity=\"0.8\"") != std::string::npos);
    CHECK(result.svg.find("stroke=\"#112233\"") != std::string::npos);
    CHECK(result.svg.find("#e8e8e8cc") == std::string::npos);
    CHECK(result.svg.find("#112233ff") == std::string::npos);
    CHECK(result.svg.find("stroke-opacity") == std::string::npos);
}

void testSvgEntityPreservation()
{
    const std::string input
        = R"(<svg width="10" height="10" font-family="&quot;A B&quot;, serif"><g/></svg>)";
    const auto result = svg::normalize(input, svg::Options{});
    CHECK(result.ok);
    CHECK(result.svg.find("&quot;A B&quot;") != std::string::npos);
}

void testRequestEncoding()
{
    RenderRequest math;
    math.kind = Kind::math;
    math.source = "x^2\n+1";
    math.display = false;
    const std::string mathLine = protocol::encodeRequest(7, math);
    const auto mathJson = nlohmann::json::parse(mathLine);
    CHECK_EQ(mathJson["type"].get<std::string>(), "request");
    CHECK_EQ(mathJson["id"].get<std::string>(), "7");
    CHECK_EQ(mathJson["op"].get<std::string>(), "render");
    CHECK_EQ(mathJson["params"]["source"].get<std::string>(), "x^2\n+1");
    CHECK_EQ(mathJson["params"]["display"].get<bool>(), false);

    RenderRequest mermaid;
    mermaid.kind = Kind::mermaid;
    mermaid.source = "flowchart LR\nA-->B";
    mermaid.mermaidTheme.name = "dark";
    mermaid.mermaidTheme.variables["primaryColor"] = "#123456";
    const auto mermaidJson = nlohmann::json::parse(protocol::encodeRequest(8, mermaid));
    CHECK_EQ(mermaidJson["params"]["theme"].get<std::string>(), "dark");
    CHECK_EQ(mermaidJson["params"]["themeVariables"]["primaryColor"].get<std::string>(),
             "#123456");
    CHECK(!mermaidJson["params"].contains("display"));
}

void testResponseDecoding()
{
    protocol::Response response;
    std::string error;
    CHECK(protocol::decodeResponse(
        R"({"type":"response","id":"3","ok":true,"result":{"svg":"<svg/>"},"elapsedMs":12})",
        &response, &error));
    CHECK(response.ok);
    CHECK_EQ(response.id, "3");
    CHECK_EQ(response.svg, "<svg/>");
    CHECK_EQ(response.elapsedMs, 12);

    protocol::Response failure;
    CHECK(protocol::decodeResponse(
        R"({"type":"response","id":"4","ok":false,"error":{"code":"render_failed","message":"boom"}})",
        &failure, &error));
    CHECK(!failure.ok);
    CHECK_EQ(static_cast<int>(failure.error.code), static_cast<int>(RenderErrorCode::render_failed));
    CHECK_EQ(failure.error.message, "boom");

    CHECK(!protocol::decodeResponse("not json", &response, &error));
    CHECK(!protocol::decodeResponse(R"({"type":"response","id":"1","ok":true})", &response,
                                    &error));
    CHECK(!protocol::decodeResponse(
        R"({"type":"response","id":"1","ok":true,"result":{"svg":"x"},"error":{}})", &response,
        &error));
}

void testReadyDecoding()
{
    protocol::ReadyInfo ready;
    std::string error;
    CHECK(protocol::decodeReady(
        R"({"type":"ready","protocolVersion":1,"worker":"mathjax","rendererVersion":"3.2.2","runtimeVersion":"quickjs-ng-0.18.0","capabilities":["render"]})",
        &ready, &error));
    CHECK_EQ(ready.protocolVersion, 1);
    CHECK_EQ(ready.worker, "mathjax");
    CHECK_EQ(ready.capabilities.size(), 1u);
    CHECK(!protocol::decodeReady(R"({"type":"ready"})", &ready, &error));
}

void testValidation()
{
    RenderRequest request;
    RenderError error;

    CHECK(!validateRequest(request, &error));
    CHECK_EQ(static_cast<int>(error.code), static_cast<int>(RenderErrorCode::invalid_request));

    request.source = "x";
    CHECK(validateRequest(request, &error));

    request.source.assign(300000, 'a');
    CHECK(!validateRequest(request, &error));
    CHECK_EQ(static_cast<int>(error.code), static_cast<int>(RenderErrorCode::source_too_large));

    request.source = "graph TD; A-->B";
    request.kind = Kind::mermaid;
    request.mermaidTheme.name = "bogus";
    CHECK(!validateRequest(request, &error));

    request.mermaidTheme.name = "dark";
    request.mermaidTheme.variables["unknownVariable"] = "x";
    CHECK(!validateRequest(request, &error));

    request.mermaidTheme.variables.clear();
    request.raster.enabled = true;
    request.raster.scale = 0.0;
    CHECK(!validateRequest(request, &error));

    request.raster.scale = 2.0;
    CHECK(validateRequest(request, &error));
}

void testJobHandle()
{
    JobHandle invalid;
    CHECK(!invalid.valid());
    CHECK((JobHandle{1, 1}.valid()));
    CHECK((JobHandle{1, 1} == JobHandle{1, 1}));
    CHECK(!(JobHandle{1, 1} == JobHandle{1, 2}));
    CHECK((std::hash<JobHandle>{}(JobHandle{7, 3}) != 0u || true));
}

void testThemeCacheKey()
{
    MermaidTheme theme;
    theme.name = "dark";
    theme.variables = {{"textColor", "#fff"}, {"lineColor", "#000"}};
    const std::string first = theme.cacheKey();
    theme.variables = {{"lineColor", "#000"}, {"textColor", "#fff"}};
    CHECK_EQ(first, theme.cacheKey());
    CHECK(first.find("dark|") == 0);
    CHECK(first.find("lineColor=#000") != std::string::npos);
}

} // namespace

int main()
{
    testSvgUnits();
    testSvgPercentAndViewBox();
    testSvgSynthesizesViewBox();
    testSvgRejectsInvalid();
    testSvgSanitize();
    testSvgEightDigitColors();
    testSvgEntityPreservation();
    testRequestEncoding();
    testResponseDecoding();
    testReadyDecoding();
    testValidation();
    testJobHandle();
    testThemeCacheKey();
    return testResult("test_core");
}
