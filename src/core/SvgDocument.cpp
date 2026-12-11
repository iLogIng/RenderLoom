#include "core/SvgDocument.hpp"

#include <pugixml.hpp>

#include <algorithm>
#include <cerrno>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace renderloom::detail::svg {

namespace {

constexpr double kDefaultWidth = 300.0;
constexpr double kDefaultHeight = 150.0;
constexpr double kExToPx = 8.0;   // 16px font, 1ex == 8px
constexpr double kEmToPx = 16.0;

char lower(char c)
{
    return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
}

bool iequals(std::string_view a, std::string_view b)
{
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (lower(a[i]) != lower(b[i])) {
            return false;
        }
    }
    return true;
}

bool istartsWith(std::string_view text, std::string_view prefix)
{
    return text.size() >= prefix.size() && iequals(text.substr(0, prefix.size()), prefix);
}

bool containsCaseInsensitive(std::string_view text, std::string_view needle)
{
    if (needle.empty() || text.size() < needle.size()) {
        return false;
    }
    for (std::size_t i = 0; i + needle.size() <= text.size(); ++i) {
        if (iequals(text.substr(i, needle.size()), needle)) {
            return true;
        }
    }
    return false;
}

std::string_view trimmed(std::string_view text)
{
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) {
        text.remove_prefix(1);
    }
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) {
        text.remove_suffix(1);
    }
    return text;
}

std::string lowerText(std::string_view text)
{
    std::string out(text);
    for (char& c : out) {
        c = lower(c);
    }
    return out;
}

bool parseNumber(std::string_view text, double* value)
{
    std::string buffer(text);
    char* end = nullptr;
    errno = 0;
    const double parsed = std::strtod(buffer.c_str(), &end);
    if (end == buffer.c_str() || errno == ERANGE) {
        return false;
    }
    while (*end != '\0' && std::isspace(static_cast<unsigned char>(*end))) {
        ++end;
    }
    if (*end != '\0') {
        return false;
    }
    *value = parsed;
    return true;
}

// Converts a CSS length to user units at 96 DPI.
// Percentages and unknown units fall back to the viewBox.
std::optional<double> lengthToPx(std::string_view value)
{
    const auto text = trimmed(value);
    if (text.empty()) {
        return std::nullopt;
    }

    std::string buffer(text);
    char* end = nullptr;
    errno = 0;
    const double number = std::strtod(buffer.c_str(), &end);
    if (end == buffer.c_str() || errno == ERANGE) {
        return std::nullopt;
    }

    std::string_view unit(end, static_cast<std::size_t>(buffer.c_str() + buffer.size() - end));
    unit = trimmed(unit);
    if (unit.empty() || iequals(unit, "px")) {
        return number;
    }
    if (iequals(unit, "ex")) {
        return number * kExToPx;
    }
    if (iequals(unit, "em")) {
        return number * kEmToPx;
    }
    if (iequals(unit, "pt")) {
        return number * 96.0 / 72.0;
    }
    if (iequals(unit, "pc")) {
        return number * 16.0;
    }
    if (iequals(unit, "in")) {
        return number * 96.0;
    }
    if (iequals(unit, "cm")) {
        return number * 96.0 / 2.54;
    }
    if (iequals(unit, "mm")) {
        return number * 96.0 / 25.4;
    }
    return std::nullopt;
}

struct ViewBox {
    double x = 0.0;
    double y = 0.0;
    double width = 0.0;
    double height = 0.0;
};

std::optional<ViewBox> parseViewBox(std::string_view value)
{
    std::vector<double> numbers;
    std::size_t i = 0;
    while (i < value.size()) {
        while (i < value.size()
               && (std::isspace(static_cast<unsigned char>(value[i])) || value[i] == ',')) {
            ++i;
        }
        if (i >= value.size()) {
            break;
        }
        const std::size_t begin = i;
        while (i < value.size() && !std::isspace(static_cast<unsigned char>(value[i]))
               && value[i] != ',') {
            ++i;
        }
        double number = 0.0;
        if (!parseNumber(value.substr(begin, i - begin), &number)) {
            return std::nullopt;
        }
        numbers.push_back(number);
    }
    if (numbers.size() != 4 || numbers[2] <= 0.0 || numbers[3] <= 0.0) {
        return std::nullopt;
    }
    return ViewBox{numbers[0], numbers[1], numbers[2], numbers[3]};
}

std::string formatNumber(double value)
{
    if (!std::isfinite(value)) {
        return "0";
    }
    const double rounded = std::round(value * 100.0) / 100.0;
    std::string text = std::to_string(rounded);
    const auto dot = text.find('.');
    if (dot != std::string::npos) {
        while (!text.empty() && text.back() == '0') {
            text.pop_back();
        }
        if (!text.empty() && text.back() == '.') {
            text.pop_back();
        }
    }
    if (text == "-0") {
        text = "0";
    }
    return text;
}

std::string formatOpacity(double value)
{
    if (value >= 1.0) {
        return "1";
    }
    if (value <= 0.0) {
        return "0";
    }
    std::string text = std::to_string(value);
    const auto dot = text.find('.');
    if (dot != std::string::npos) {
        text.resize(std::min(text.size(), dot + 4));
        while (!text.empty() && text.back() == '0') {
            text.pop_back();
        }
        if (!text.empty() && text.back() == '.') {
            text.pop_back();
        }
    }
    return text;
}

bool isAllowedElement(std::string_view name)
{
    static const std::string_view kAllowed[] = {
        "svg", "g", "defs", "path", "rect", "circle", "ellipse", "line", "polyline",
        "polygon", "text", "tspan", "use", "symbol", "marker", "a", "clippath", "mask",
        "lineargradient", "radialgradient", "stop", "title", "desc", "pattern",
    };
    const std::string lowerName = lowerText(name);
    for (const auto candidate : kAllowed) {
        if (lowerName == candidate) {
            return true;
        }
    }
    return false;
}

bool isNamespaceAttribute(std::string_view name)
{
    return iequals(name, "xmlns") || istartsWith(name, "xmlns:");
}

bool isAllowedAttribute(std::string_view name)
{
    static const std::string_view kAllowed[] = {
        "id", "class", "style", "width", "height", "viewbox", "preserveaspectratio",
        "fill", "fill-opacity", "fill-rule", "stroke", "stroke-width", "stroke-opacity",
        "stroke-linecap", "stroke-linejoin", "stroke-miterlimit", "stroke-dasharray",
        "stroke-dashoffset", "opacity", "color", "transform", "d", "points", "x", "y",
        "x1", "y1", "x2", "y2", "cx", "cy", "r", "rx", "ry", "dx", "dy", "rotate",
        "text-anchor", "font-family", "font-size", "font-style", "font-weight",
        "dominant-baseline", "alignment-baseline", "vertical-align", "marker-start",
        "marker-mid", "marker-end", "clip-path", "mask", "filter", "clip-rule", "display",
        "visibility", "overflow", "pointer-events", "shape-rendering", "text-rendering",
        "color-interpolation", "vector-effect", "role", "focusable", "aria-hidden",
        "aria-label", "aria-describedby", "href", "xlink:href",
    };
    const std::string lowerName = lowerText(name);
    for (const auto candidate : kAllowed) {
        if (lowerName == candidate) {
            return true;
        }
    }
    // Accessibility and test metadata are inert. Keep them so generated SVGs
    // remain inspectable without allowing arbitrary presentation attributes.
    return istartsWith(lowerName, "aria-") || istartsWith(lowerName, "data-")
           || iequals(name, "xml:space") || iequals(name, "xml:lang");
}

bool isHrefAttribute(std::string_view name)
{
    return iequals(name, "href") || iequals(name, "xlink:href");
}

bool isPresentationUrlAttribute(std::string_view name)
{
    return iequals(name, "marker-start") || iequals(name, "marker-mid")
           || iequals(name, "marker-end") || iequals(name, "clip-path")
           || iequals(name, "mask") || iequals(name, "filter");
}

bool isPaintAttribute(std::string_view name)
{
    return iequals(name, "fill") || iequals(name, "stroke");
}

bool isSafeFragmentReference(std::string_view value)
{
    const auto text = trimmed(value);
    return text.size() > 1 && text.front() == '#';
}

bool hasUnsafeUrl(std::string_view value)
{
    const std::string lowerValue = lowerText(value);
    std::size_t cursor = 0;
    while ((cursor = lowerValue.find("url(", cursor)) != std::string::npos) {
        const std::size_t begin = cursor + 4;
        const std::size_t end = lowerValue.find(')', begin);
        if (end == std::string::npos) {
            return true;
        }
        const auto target = trimmed(std::string_view(lowerValue).substr(begin, end - begin));
        if (!isSafeFragmentReference(target)) {
            return true;
        }
        cursor = end + 1;
    }
    return lowerValue.find("javascript:") != std::string::npos
           || lowerValue.find("vbscript:") != std::string::npos
           || lowerValue.find("data:") != std::string::npos;
}

bool isSafeHref(std::string_view value)
{
    return isSafeFragmentReference(value);
}

bool isSafePresentationUrl(std::string_view value)
{
    const auto text = trimmed(value);
    if (iequals(text, "none")) {
        return true;
    }
    const std::string lowerValue = lowerText(text);
    if (lowerValue.empty() || lowerValue.rfind("url(", 0) != 0 || lowerValue.back() != ')') {
        return false;
    }
    const auto target = trimmed(
        std::string_view(lowerValue).substr(4, lowerValue.size() - 5));
    return isSafeFragmentReference(target);
}

bool isSafeStyleValue(std::string_view value)
{
    const std::string lowerValue = lowerText(value);
    return lowerValue.find("url(") == std::string::npos
           && lowerValue.find("@import") == std::string::npos
           && lowerValue.find("expression") == std::string::npos
           && lowerValue.find("javascript:") == std::string::npos
           && lowerValue.find("vbscript:") == std::string::npos
           && lowerValue.find("data:") == std::string::npos;
}

bool isAllowedStyleProperty(std::string_view name)
{
    static const std::string_view kAllowed[] = {
        "vertical-align", "color", "fill", "stroke", "stroke-width", "font-family",
        "font-size", "font-style", "font-weight", "text-anchor", "dominant-baseline",
        "alignment-baseline", "opacity", "fill-opacity", "stroke-opacity", "display",
        "visibility", "max-width", "max-height", "min-width", "min-height",
        "line-height", "white-space",
    };
    const std::string lowerName = lowerText(name);
    for (const auto candidate : kAllowed) {
        if (lowerName == candidate) {
            return true;
        }
    }
    return false;
}

std::string sanitizeStyle(std::string_view value, bool* changed, SanitizeStats* stats)
{
    std::string output;
    bool modified = false;
    std::size_t cursor = 0;
    while (cursor <= value.size()) {
        const auto end = value.find(';', cursor);
        const auto declaration = value.substr(
            cursor, end == std::string_view::npos ? std::string_view::npos : end - cursor);
        const auto colon = declaration.find(':');
        if (colon != std::string_view::npos) {
            const auto property = trimmed(declaration.substr(0, colon));
            const auto propertyValue = trimmed(declaration.substr(colon + 1));
            if (!property.empty() && !propertyValue.empty()) {
                if (isAllowedStyleProperty(property) && isSafeStyleValue(propertyValue)) {
                    output.append(property.data(), property.size());
                    output += ": ";
                    output.append(propertyValue.data(), propertyValue.size());
                    output += ';';
                } else {
                    modified = true;
                    if (!isSafeStyleValue(propertyValue)) {
                        ++stats->droppedUrls;
                    }
                }
            } else {
                modified = true;
            }
        } else if (!trimmed(declaration).empty()) {
            modified = true;
        }

        if (end == std::string_view::npos) {
            break;
        }
        cursor = end + 1;
    }

    if (!modified) {
        return std::string(value);
    }
    *changed = true;
    return output;
}

bool isEventAttribute(std::string_view name)
{
    return name.size() > 2 && istartsWith(name, "on")
           && std::isalpha(static_cast<unsigned char>(name[2])) != 0;
}

std::size_t countElementNodes(const pugi::xml_node& node)
{
    std::size_t count = 0;
    for (const auto child : node.children()) {
        if (child.type() == pugi::node_element) {
            ++count;
            count += countElementNodes(child);
        }
    }
    return count;
}

void dropElement(pugi::xml_node node, SanitizeStats* stats)
{
    stats->droppedElements += 1;
    stats->droppedElements += countElementNodes(node);
    node.parent().remove_child(node);
}

void sanitizeAttributes(pugi::xml_node node, SanitizeStats* stats)
{
    for (pugi::xml_attribute attribute = node.first_attribute(); attribute;) {
        const pugi::xml_attribute next = attribute.next_attribute();
        const std::string name = attribute.name();
        bool remove = false;

        if (isEventAttribute(name)) {
            remove = true;
        } else if (!isNamespaceAttribute(name) && !isAllowedAttribute(name)) {
            remove = true;
        } else if (isHrefAttribute(name)) {
            if (!isSafeHref(attribute.value())) {
                remove = true;
                ++stats->droppedUrls;
            }
        } else if (isPresentationUrlAttribute(name)) {
            if (!isSafePresentationUrl(attribute.value())) {
                remove = true;
                ++stats->droppedUrls;
            }
        } else if (isPaintAttribute(name)) {
            if (hasUnsafeUrl(attribute.value())) {
                remove = true;
                ++stats->droppedUrls;
            }
        } else if (iequals(name, "style")) {
            bool changed = false;
            const std::string sanitized = sanitizeStyle(attribute.value(), &changed, stats);
            if (changed) {
                if (sanitized.empty()) {
                    remove = true;
                } else {
                    attribute.set_value(sanitized.c_str());
                    ++stats->droppedAttributes;
                }
            }
        }

        if (remove) {
            node.remove_attribute(attribute);
            ++stats->droppedAttributes;
        }
        attribute = next;
    }
}

void sanitizeNode(pugi::xml_node node, SanitizeStats* stats)
{
    sanitizeAttributes(node, stats);
    for (pugi::xml_node child = node.first_child(); child;) {
        const pugi::xml_node next = child.next_sibling();
        if (child.type() == pugi::node_element) {
            if (!isAllowedElement(child.name())) {
                dropElement(child, stats);
            } else {
                sanitizeNode(child, stats);
            }
        } else if (child.type() == pugi::node_comment || child.type() == pugi::node_pi
                   || child.type() == pugi::node_doctype) {
            node.remove_child(child);
        }
        child = next;
    }
}

bool validateTree(const pugi::xml_node& node,
                  std::size_t depth,
                  const Options& options,
                  std::size_t* nodes,
                  std::size_t* attributes,
                  std::string* error)
{
    if (depth > options.maxDepth) {
        *error = "SVG nesting exceeds the depth limit";
        return false;
    }
    for (const auto attribute : node.attributes()) {
        if (++*attributes > options.maxAttributes) {
            *error = "SVG attribute count exceeds the limit";
            return false;
        }
        if (std::string_view(attribute.value()).size() > options.maxAttributeBytes) {
            *error = "SVG attribute value exceeds the limit";
            return false;
        }
    }
    for (const auto child : node.children()) {
        if (child.type() == pugi::node_element) {
            if (++*nodes > options.maxNodes) {
                *error = "SVG node count exceeds the limit";
                return false;
            }
            if (!validateTree(child, depth + 1, options, nodes, attributes, error)) {
                return false;
            }
        }
    }
    return true;
}

std::optional<std::uint8_t> hexDigit(char c)
{
    if (c >= '0' && c <= '9') {
        return static_cast<std::uint8_t>(c - '0');
    }
    if (c >= 'a' && c <= 'f') {
        return static_cast<std::uint8_t>(c - 'a' + 10);
    }
    if (c >= 'A' && c <= 'F') {
        return static_cast<std::uint8_t>(c - 'A' + 10);
    }
    return std::nullopt;
}

bool parseHexColor(std::string_view text,
                   std::uint8_t* r,
                   std::uint8_t* g,
                   std::uint8_t* b,
                   std::uint8_t* a,
                   bool* hasAlpha)
{
    const auto value = trimmed(text);
    if (value.size() != 7 && value.size() != 9) {
        return false;
    }
    if (value.front() != '#') {
        return false;
    }
    const auto digit = hexDigit(value[1]);
    if (!digit) {
        return false;
    }
    unsigned int parsed = static_cast<unsigned int>(*digit);
    for (std::size_t i = 2; i < value.size(); ++i) {
        const auto next = hexDigit(value[i]);
        if (!next) {
            return false;
        }
        parsed = (parsed << 4) | static_cast<unsigned int>(*next);
    }

    if (value.size() == 7) {
        *r = static_cast<std::uint8_t>((parsed >> 16) & 0xFF);
        *g = static_cast<std::uint8_t>((parsed >> 8) & 0xFF);
        *b = static_cast<std::uint8_t>(parsed & 0xFF);
        *a = 0xFF;
        *hasAlpha = false;
        return true;
    }
    *r = static_cast<std::uint8_t>((parsed >> 24) & 0xFF);
    *g = static_cast<std::uint8_t>((parsed >> 16) & 0xFF);
    *b = static_cast<std::uint8_t>((parsed >> 8) & 0xFF);
    *a = static_cast<std::uint8_t>(parsed & 0xFF);
    *hasAlpha = true;
    return true;
}

void expandEightDigitPaint(pugi::xml_node node)
{
    for (pugi::xml_attribute attribute = node.first_attribute(); attribute;
         attribute = attribute.next_attribute()) {
        if (!isPaintAttribute(attribute.name())) {
            continue;
        }
        std::uint8_t r = 0;
        std::uint8_t g = 0;
        std::uint8_t b = 0;
        std::uint8_t a = 0xFF;
        bool hasAlpha = false;
        if (!parseHexColor(attribute.value(), &r, &g, &b, &a, &hasAlpha) || !hasAlpha) {
            continue;
        }

        char hex[8];
        std::snprintf(hex, sizeof(hex), "#%02x%02x%02x", r, g, b);
        const std::string opacityName = std::string(attribute.name()) + "-opacity";
        double opacity = static_cast<double>(a) / 255.0;
        pugi::xml_attribute existing = node.attribute(opacityName.c_str());
        if (existing) {
            double value = 0.0;
            if (parseNumber(existing.value(), &value) && value >= 0.0 && value <= 1.0) {
                opacity *= value;
            }
            node.remove_attribute(existing);
        }
        attribute.set_value(hex);
        if (opacity < 1.0) {
            pugi::xml_attribute added = node.append_attribute(opacityName.c_str());
            if (added) {
                added.set_value(formatOpacity(opacity).c_str());
            }
        }
    }
    for (const auto child : node.children()) {
        if (child.type() == pugi::node_element) {
            expandEightDigitPaint(child);
        }
    }
}

void resolveCurrentColor(pugi::xml_node node, std::string_view foreground)
{
    for (pugi::xml_attribute attribute = node.first_attribute(); attribute;
         attribute = attribute.next_attribute()) {
        std::string value(attribute.value());
        std::size_t position = 0;
        bool changed = false;
        while ((position = value.find("currentColor", position)) != std::string::npos) {
            value.replace(position, 12, foreground);
            position += foreground.size();
            changed = true;
        }
        if (changed) {
            attribute.set_value(value.c_str());
        }
    }
    for (const auto child : node.children()) {
        if (child.type() == pugi::node_element) {
            resolveCurrentColor(child, foreground);
        }
    }
}

} // namespace

Result normalize(std::string_view svg, const Options& options)
{
    Result result;
    if (svg.size() > options.maxInputBytes) {
        result.errorCode = RenderErrorCode::result_too_large;
        result.error = "SVG exceeds the input size limit";
        return result;
    }
    if (containsCaseInsensitive(svg, "<!doctype") || containsCaseInsensitive(svg, "<!entity")) {
        result.errorCode = RenderErrorCode::svg_parse_failed;
        result.error = "SVG doctype/entity declarations are not allowed";
        return result;
    }

    pugi::xml_document document;
    const pugi::xml_parse_result parsed
        = document.load_buffer(svg.data(), svg.size(), pugi::parse_default | pugi::parse_ws_pcdata);
    if (!parsed) {
        result.errorCode = RenderErrorCode::svg_parse_failed;
        std::ostringstream message;
        message << "SVG parse failed at offset " << parsed.offset << ": " << parsed.description();
        result.error = message.str();
        return result;
    }

    pugi::xml_node root = document.document_element();
    if (!root || !iequals(root.name(), "svg")) {
        result.errorCode = RenderErrorCode::svg_parse_failed;
        result.error = "no <svg> root element";
        return result;
    }

    std::size_t nodes = 0;
    std::size_t attributes = 0;
    std::string limitError;
    if (!validateTree(root, 0, options, &nodes, &attributes, &limitError)) {
        result.errorCode = RenderErrorCode::svg_parse_failed;
        result.error = std::move(limitError);
        return result;
    }

    const auto viewBoxAttribute = root.attribute("viewBox");
    const bool hasViewBox = static_cast<bool>(viewBoxAttribute);
    ViewBox viewBox;
    if (hasViewBox) {
        const auto parsedViewBox = parseViewBox(viewBoxAttribute.value());
        if (!parsedViewBox) {
            result.errorCode = RenderErrorCode::svg_parse_failed;
            result.error = "invalid viewBox";
            return result;
        }
        viewBox = *parsedViewBox;
    }

    double width = 0.0;
    double height = 0.0;
    if (const auto widthAttribute = root.attribute("width")) {
        if (const auto px = lengthToPx(widthAttribute.value()); px && *px > 0.0) {
            width = *px;
        }
    }
    if (const auto heightAttribute = root.attribute("height")) {
        if (const auto px = lengthToPx(heightAttribute.value()); px && *px > 0.0) {
            height = *px;
        }
    }

    if (width <= 0.0 && height <= 0.0) {
        width = hasViewBox ? viewBox.width : kDefaultWidth;
        height = hasViewBox ? viewBox.height : kDefaultHeight;
    } else if (width <= 0.0) {
        width = hasViewBox ? height * viewBox.width / viewBox.height : height;
    } else if (height <= 0.0) {
        height = hasViewBox ? width * viewBox.height / viewBox.width : width;
    }

    if (!(width > 0.0) || !(height > 0.0)) {
        result.errorCode = RenderErrorCode::svg_parse_failed;
        result.error = "cannot determine SVG size";
        return result;
    }
    if (width > options.maxDimension || height > options.maxDimension) {
        result.errorCode = RenderErrorCode::svg_parse_failed;
        result.error = "SVG exceeds the maximum dimension";
        return result;
    }

    if (options.sanitize) {
        sanitizeNode(root, &result.dropped);
    }

    pugi::xml_attribute widthAttribute = root.attribute("width");
    if (!widthAttribute) {
        widthAttribute = root.append_attribute("width");
    }
    widthAttribute.set_value(formatNumber(width).c_str());
    pugi::xml_attribute heightAttribute = root.attribute("height");
    if (!heightAttribute) {
        heightAttribute = root.append_attribute("height");
    }
    heightAttribute.set_value(formatNumber(height).c_str());
    if (!root.attribute("viewBox")) {
        root.append_attribute("viewBox").set_value(
            ("0 0 " + formatNumber(width) + " " + formatNumber(height)).c_str());
    }

    expandEightDigitPaint(root);
    if (!options.foreground.empty()) {
        resolveCurrentColor(root, options.foreground);
    }

    std::ostringstream output;
    document.save(output, "", pugi::format_raw | pugi::format_no_declaration);
    result.svg = output.str();
    result.ok = true;
    result.size = Size{width, height};
    return result;
}

} // namespace renderloom::detail::svg
