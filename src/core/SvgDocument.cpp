#include "core/SvgDocument.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string>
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

// Finds the first '<' of a tag whose name matches, skipping comments and
// processing instructions.
std::size_t findTagStart(std::string_view text, std::string_view name, std::size_t from)
{
    while (from < text.size()) {
        const auto open = text.find('<', from);
        if (open == std::string_view::npos) {
            return std::string_view::npos;
        }
        if (open + 1 < text.size()
            && (text[open + 1] == '!' || text[open + 1] == '?')) {
            const auto close = text.find('>', open);
            if (close == std::string_view::npos) {
                return std::string_view::npos;
            }
            from = close + 1;
            continue;
        }
        if (open + 1 + name.size() <= text.size()) {
            const auto candidate = text.substr(open + 1, name.size());
            if (iequals(candidate, name)) {
                const std::size_t after = open + 1 + name.size();
                if (after >= text.size()) {
                    return open;
                }
                const char c = text[after];
                if (c == '>' || c == '/' || std::isspace(static_cast<unsigned char>(c))) {
                    return open;
                }
            }
        }
        from = open + 1;
    }
    return std::string_view::npos;
}

// End index (exclusive) of the tag starting at `open`, honouring quoted values.
std::size_t findTagEnd(std::string_view text, std::size_t open)
{
    char quote = 0;
    for (std::size_t i = open + 1; i < text.size(); ++i) {
        const char c = text[i];
        if (quote != 0) {
            if (c == quote) {
                quote = 0;
            }
            continue;
        }
        if (c == '"' || c == '\'') {
            quote = c;
        } else if (c == '>') {
            return i + 1;
        }
    }
    return std::string_view::npos;
}

// svg 属性
struct Attribute {
    std::string name;
    std::string value;
    std::size_t rawBegin = 0; // relative to the tag text
    std::size_t rawEnd = 0;
    bool quoted = true;
};

struct Tag {
    std::string name;
    std::vector<Attribute> attributes;
    std::size_t nameEnd = 0;     // relative to tag text
    std::size_t contentEnd = 0;  // position of '>' or of "/>" start
    bool selfClosing = false;
};

bool isNameChar(char c)
{
    return std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_'
           || c == ':' || c == '.';
}

bool parseTag(std::string_view tagText, Tag* tag)
{
    if (tagText.size() < 3 || tagText.front() != '<') {
        return false;
    }
    std::size_t i = 1;
    std::size_t nameBegin = i;
    while (i < tagText.size() && isNameChar(tagText[i])) {
        ++i;
    }
    if (i == nameBegin) {
        return false;
    }
    tag->name = std::string(tagText.substr(nameBegin, i - nameBegin));
    tag->nameEnd = i;
    tag->attributes.clear();

    while (i < tagText.size()) {
        while (i < tagText.size() && std::isspace(static_cast<unsigned char>(tagText[i]))) {
            ++i;
        }
        if (i >= tagText.size()) {
            return false;
        }
        if (tagText[i] == '>') {
            tag->contentEnd = i;
            tag->selfClosing = false;
            return true;
        }
        if (tagText[i] == '/') {
            tag->contentEnd = i;
            tag->selfClosing = true;
            return true;
        }

        const std::size_t attrBegin = i;
        while (i < tagText.size() && isNameChar(tagText[i])) {
            ++i;
        }
        if (i == attrBegin) {
            ++i; // tolerate junk
            continue;
        }
        Attribute attribute;
        attribute.name = std::string(tagText.substr(attrBegin, i - attrBegin));
        while (i < tagText.size() && std::isspace(static_cast<unsigned char>(tagText[i]))) {
            ++i;
        }
        if (i >= tagText.size() || tagText[i] != '=') {
            attribute.quoted = false;
            attribute.rawBegin = attrBegin;
            attribute.rawEnd = i;
            tag->attributes.push_back(std::move(attribute));
            continue;
        }
        ++i; // '='
        while (i < tagText.size() && std::isspace(static_cast<unsigned char>(tagText[i]))) {
            ++i;
        }
        if (i >= tagText.size()) {
            return false;
        }
        const char quote = tagText[i];
        if (quote == '"' || quote == '\'') {
            ++i;
            const std::size_t valueBegin = i;
            while (i < tagText.size() && tagText[i] != quote) {
                ++i;
            }
            if (i >= tagText.size()) {
                return false;
            }
            attribute.value = std::string(tagText.substr(valueBegin, i - valueBegin));
            ++i; // closing quote
            attribute.quoted = true;
        } else {
            const std::size_t valueBegin = i;
            while (i < tagText.size() && !std::isspace(static_cast<unsigned char>(tagText[i]))
                   && tagText[i] != '>' && tagText[i] != '/') {
                ++i;
            }
            attribute.value = std::string(tagText.substr(valueBegin, i - valueBegin));
            attribute.quoted = false;
        }
        attribute.rawBegin = attrBegin;
        attribute.rawEnd = i;
        tag->attributes.push_back(std::move(attribute));
    }
    return false;
}

std::string_view findAttribute(const Tag& tag, std::string_view name)
{
    for (const auto& attribute : tag.attributes) {
        if (iequals(attribute.name, name)) {
            return attribute.value;
        }
    }
    return {};
}

std::optional<double> parseNumber(std::string_view text)
{
    std::string buffer(text);
    char* end = nullptr;
    const double value = std::strtod(buffer.c_str(), &end);
    if (end == buffer.c_str()) {
        return std::nullopt;
    }
    while (*end != '\0' && std::isspace(static_cast<unsigned char>(*end))) {
        ++end;
    }
    if (*end != '\0') {
        return std::nullopt;
    }
    return value;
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

// Converts a CSS length to user units at 96 DPI. Percentages and unknown units
// return nullopt so the caller can fall back to the viewBox.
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
        std::size_t begin = i;
        while (i < value.size() && !std::isspace(static_cast<unsigned char>(value[i]))
               && value[i] != ',') {
            ++i;
        }
        const auto number = parseNumber(value.substr(begin, i - begin));
        if (!number) {
            return std::nullopt;
        }
        numbers.push_back(*number);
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

// Raw `name="value"` slice of a parsed attribute. Editing raw slices keeps
// entities and quoting exactly as the renderer produced them.
std::string_view attributeRaw(std::string_view tagText, const Attribute& attribute)
{
    return tagText.substr(attribute.rawBegin, attribute.rawEnd - attribute.rawBegin);
}

bool isEventAttribute(std::string_view name)
{
    return name.size() > 2 && istartsWith(name, "on")
           && std::isalpha(static_cast<unsigned char>(name[2])) != 0;
}

bool isUrlAttribute(std::string_view name)
{
    return iequals(name, "href") || iequals(name, "xlink:href") || iequals(name, "src");
}

bool hasScriptElement(std::string_view svg)
{
    return findTagStart(svg, "script", 0) != std::string_view::npos;
}

// Removes whole <script> elements.
std::string removeScriptElements(std::string_view svg)
{
    std::string output;
    output.reserve(svg.size());
    std::size_t cursor = 0;
    while (cursor < svg.size()) {
        const auto open = findTagStart(svg, "script", cursor);
        if (open == std::string_view::npos) {
            output.append(svg.substr(cursor));
            break;
        }
        const auto openEnd = findTagEnd(svg, open);
        if (openEnd == std::string_view::npos) {
            output.append(svg.substr(cursor));
            break;
        }
        output.append(svg.substr(cursor, open - cursor));
        const auto close = findTagStart(svg, "/script", openEnd);
        if (close == std::string_view::npos) {
            cursor = svg.size();
            break;
        }
        const auto closeEnd = findTagEnd(svg, close);
        if (closeEnd == std::string_view::npos) {
            cursor = svg.size();
            break;
        }
        cursor = closeEnd;
    }
    return output;
}

// Rewrites a single tag, dropping dangerous attributes.
// Returns false when the tag is unchanged.
bool isDangerousAttribute(const Attribute& attribute)
{
    if (isEventAttribute(attribute.name)) {
        return true;
    }
    return isUrlAttribute(attribute.name)
           && istartsWith(trimmed(attribute.value), "javascript:");
}

bool sanitizeTag(std::string_view tagText, std::string* output)
{
    Tag tag;
    if (!parseTag(tagText, &tag)) {
        return false;
    }
    bool changed = false;
    for (const auto& attribute : tag.attributes) {
        if (isDangerousAttribute(attribute)) {
            changed = true;
            break;
        }
    }
    if (!changed) {
        return false;
    }

    std::string out;
    out.reserve(tagText.size());
    out += '<';
    out += tag.name;
    for (const auto& attribute : tag.attributes) {
        if (isDangerousAttribute(attribute)) {
            continue;
        }
        out += ' ';
        out += attributeRaw(tagText, attribute);
    }
    if (tag.selfClosing) {
        out += "/>";
    } else {
        out += '>';
    }
    *output = std::move(out);
    return true;
}

// Rewrites every tag in a document, keeping text nodes untouched. Returns true
// when at least one tag was rewritten.
bool sanitizeDocument(std::string_view svg, std::string* output)
{
    std::string out;
    out.reserve(svg.size());
    bool anyChanged = false;
    std::size_t cursor = 0;
    while (cursor < svg.size()) {
        const auto open = svg.find('<', cursor);
        if (open == std::string_view::npos) {
            out.append(svg.substr(cursor));
            break;
        }
        // Comments and processing instructions are copied verbatim.
        if (open + 1 < svg.size() && (svg[open + 1] == '!' || svg[open + 1] == '?')) {
            const auto end = findTagEnd(svg, open);
            if (end == std::string_view::npos) {
                out.append(svg.substr(cursor));
                break;
            }
            out.append(svg.substr(cursor, end - cursor));
            cursor = end;
            continue;
        }
        // Closing tags have no attributes worth rewriting.
        if (open + 1 < svg.size() && svg[open + 1] == '/') {
            const auto end = findTagEnd(svg, open);
            if (end == std::string_view::npos) {
                out.append(svg.substr(cursor));
                break;
            }
            out.append(svg.substr(cursor, end - cursor));
            cursor = end;
            continue;
        }
        const auto end = findTagEnd(svg, open);
        if (end == std::string_view::npos) {
            out.append(svg.substr(cursor));
            break;
        }
        out.append(svg.substr(cursor, open - cursor));
        const auto tagText = svg.substr(open, end - open);
        std::string rewritten;
        if (sanitizeTag(tagText, &rewritten)) {
            out += rewritten;
            anyChanged = true;
        } else {
            out.append(tagText);
        }
        cursor = end;
    }
    if (!anyChanged) {
        return false;
    }
    *output = std::move(out);
    return true;
}


bool parseHexColor(std::string_view text, std::uint8_t* r, std::uint8_t* g, std::uint8_t* b,
                   std::uint8_t* a, bool* hasAlpha)
{
    if (text.size() != 7 && text.size() != 9) {
        return false;
    }
    if (text.front() != '#') {
        return false;
    }
    unsigned int value = 0x00;
    for (std::size_t i = 1; i < text.size(); ++i) {
        const char c = text[i];
        int digit = -1;
        if (c >= '0' && c <= '9') {
            digit = c - '0';
        } else if (c >= 'a' && c <= 'f') {
            digit = c - 'a' + 10;
        } else if (c >= 'A' && c <= 'F') {
            digit = c - 'A' + 10;
        } else {
            return false;
        }
        // 0x0 == 0b0000
        value = (value << 4) | static_cast<unsigned int>(digit);
    }
    // RGB
    if (text.size() == 7) {
        *r = static_cast<std::uint8_t>((value >> 16) & 0xFF);
        *g = static_cast<std::uint8_t>((value >> 8) & 0xFF);
        *b = static_cast<std::uint8_t>(value & 0xFF);
        *a = 0xFF;
        *hasAlpha = false;
        return true;
    }
    // RGBA
    *r = static_cast<std::uint8_t>((value >> 24) & 0xFF);
    *g = static_cast<std::uint8_t>((value >> 16) & 0xFF);
    *b = static_cast<std::uint8_t>((value >> 8) & 0xFF);
    *a = static_cast<std::uint8_t>(value & 0xFF);
    *hasAlpha = true;
    return true;
}

bool isPaintAttribute(std::string_view name)
{
    return iequals(name, "fill") || iequals(name, "stroke");
}

// 格式化alpha通道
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

// Translates #RRGGBBAA paint values into #RRGGBB plus fill-opacity/stroke-opacity.
// QtSvg and several SVG 1.1 consumers treat 8-digit hex as invalid and fall back
// to black; Mermaid emits it for translucent fills.
bool expandEightDigitPaint(std::string_view svg, std::string* output)
{
    std::string out;
    out.reserve(svg.size() + 64);
    bool anyChanged = false;
    // svg内容的索引指针
    std::size_t cursor = 0;

    while (cursor < svg.size()) {
        const auto open = svg.find('<', cursor);
        if (open == std::string_view::npos) {
            out.append(svg.substr(cursor));
            break;
        }
        if (open + 1 < svg.size() && (svg[open + 1] == '!' || svg[open + 1] == '?')) {
            const auto end = findTagEnd(svg, open);
            if (end == std::string_view::npos) {
                out.append(svg.substr(cursor));
                break;
            }
            out.append(svg.substr(cursor, end - cursor));
            cursor = end;
            continue;
        }
        const auto end = findTagEnd(svg, open);
        if (end == std::string_view::npos) {
            out.append(svg.substr(cursor));
            break;
        }
        out.append(svg.substr(cursor, open - cursor));
        const auto tagText = svg.substr(open, end - open);
        Tag tag;
        if (!parseTag(tagText, &tag)) {
            out.append(tagText);
            cursor = end;
            continue;
        }

        struct Replacement {
            std::string hex;
            double opacity = 1.0;
        };
        std::vector<Replacement> replacements(tag.attributes.size());
        std::vector<std::size_t> opacityAttributes;
        bool changed = false;

        for (std::size_t i = 0; i < tag.attributes.size(); ++i) {
            const auto& attribute = tag.attributes[i];
            if (!isPaintAttribute(attribute.name)) {
                continue;
            }
            std::uint8_t r = 0;
            std::uint8_t g = 0;
            std::uint8_t b = 0;
            std::uint8_t a = 0xFF;
            bool hasAlpha = false;
            if (!parseHexColor(trimmed(attribute.value), &r, &g, &b, &a, &hasAlpha)
                || !hasAlpha) {
                continue;
            }
            char hex[8];
            std::snprintf(hex, sizeof(hex), "#%02x%02x%02x", r, g, b);
            Replacement replacement;
            replacement.hex = hex;
            replacement.opacity = static_cast<double>(a) / 255.0;
            if (a == 255) {
                replacement.opacity = 1.0;
            }
            replacements[i] = replacement;
            changed = true;

            const std::string opacityName = attribute.name + "-opacity";
            for (std::size_t j = 0; j < tag.attributes.size(); ++j) {
                if (iequals(tag.attributes[j].name, opacityName)) {
                    const auto existing = parseNumber(tag.attributes[j].value);
                    if (existing && *existing >= 0.0 && *existing <= 1.0) {
                        replacement.opacity *= *existing;
                    }
                    replacements[i].opacity = replacement.opacity;
                    opacityAttributes.push_back(j);
                }
            }
        }

        if (!changed) {
            out.append(tagText);
            cursor = end;
            continue;
        }
        anyChanged = true;

        std::string rebuilt;
        rebuilt.reserve(tagText.size() + 48);
        rebuilt += '<';
        rebuilt += tag.name;
        for (std::size_t i = 0; i < tag.attributes.size(); ++i) {
            const auto& attribute = tag.attributes[i];
            if (std::find(opacityAttributes.begin(), opacityAttributes.end(), i)
                != opacityAttributes.end()) {
                continue;
            }
            const auto& replacement = replacements[i];
            if (!replacement.hex.empty()) {
                rebuilt += ' ';
                rebuilt += attribute.name;
                rebuilt += "=\"";
                rebuilt += replacement.hex;
                rebuilt += '"';
                if (replacement.opacity < 1.0) {
                    rebuilt += ' ';
                    rebuilt += attribute.name + "-opacity=\"";
                    rebuilt += formatOpacity(replacement.opacity);
                    rebuilt += '"';
                }
            } else {
                rebuilt += ' ';
                rebuilt += attributeRaw(tagText, attribute);
            }
        }
        if (tag.selfClosing) {
            rebuilt += "/>";
        } else {
            rebuilt += '>';
        }
        out += rebuilt;
        cursor = end;
    }

    if (!anyChanged) {
        return false;
    }
    *output = std::move(out);
    return true;
}

// Replaces `currentColor` inside attribute values only.
std::string resolveCurrentColor(std::string_view svg, std::string_view foreground)
{
    std::string out;
    out.reserve(svg.size());
    std::size_t cursor = 0;
    while (cursor < svg.size()) {
        const auto open = svg.find('<', cursor);
        if (open == std::string_view::npos) {
            out.append(svg.substr(cursor));
            break;
        }
        const auto end = findTagEnd(svg, open);
        if (end == std::string_view::npos) {
            out.append(svg.substr(cursor));
            break;
        }
        out.append(svg.substr(cursor, open - cursor));
        const auto tagText = svg.substr(open, end - open);
        Tag tag;
        if (!parseTag(tagText, &tag)) {
            out.append(tagText);
            cursor = end;
            continue;
        }
        bool changed = false;
        std::string rebuilt;
        rebuilt.reserve(tagText.size());
        rebuilt += '<';
        rebuilt += tag.name;
        std::size_t copied = tag.nameEnd;
        for (const auto& attribute : tag.attributes) {
            rebuilt.append(tagText.substr(copied, attribute.rawBegin - copied));
            const auto position = attribute.value.find("currentColor");
            if (position == std::string::npos) {
                rebuilt.append(attributeRaw(tagText, attribute));
            } else {
                changed = true;
                std::string value(attributeRaw(tagText, attribute));
                std::size_t at = 0;
                while ((at = value.find("currentColor", at)) != std::string::npos) {
                    value.replace(at, 12, foreground);
                    at += foreground.size();
                }
                rebuilt += value;
            }
            copied = attribute.rawEnd;
        }
        rebuilt.append(tagText.substr(copied));
        if (changed) {
            out += rebuilt;
        } else {
            out.append(tagText);
        }
        cursor = end;
    }
    return out;
}

std::string rebuildRootTag(std::string_view tagText,
                           const Tag& tag,
                           double width,
                           double height,
                           bool hasViewBox)
{
    std::string out;
    out.reserve(tagText.size() + 64);
    out += '<';
    out += tag.name;
    out += " width=\"";
    out += formatNumber(width);
    out += "\" height=\"";
    out += formatNumber(height);
    out += '"';
    if (!hasViewBox) {
        out += " viewBox=\"0 0 ";
        out += formatNumber(width);
        out += ' ';
        out += formatNumber(height);
        out += '"';
    }
    for (const auto& attribute : tag.attributes) {
        if (iequals(attribute.name, "width") || iequals(attribute.name, "height")) {
            continue;
        }
        out += ' ';
        out += attributeRaw(tagText, attribute);
    }
    if (tag.selfClosing) {
        out += "/>";
    } else {
        out += '>';
    }
    return out;
}

} // namespace

Result normalize(std::string_view svg, const Options& options)
{
    Result result;

    const std::size_t svgOpen = findTagStart(svg, "svg", 0);
    if (svgOpen == std::string_view::npos) {
        result.error = "no <svg> root element";
        return result;
    }
    const std::size_t svgEnd = findTagEnd(svg, svgOpen);
    if (svgEnd == std::string_view::npos) {
        result.error = "unterminated <svg> root element";
        return result;
    }
    const auto rootText = svg.substr(svgOpen, svgEnd - svgOpen);
    Tag root;
    if (!parseTag(rootText, &root)) {
        result.error = "cannot parse <svg> root element";
        return result;
    }

    const auto viewBoxText = findAttribute(root, "viewBox");
    const bool hasViewBox = !viewBoxText.empty();
    ViewBox viewBox;
    if (hasViewBox) {
        const auto parsed = parseViewBox(viewBoxText);
        if (!parsed) {
            result.error = "invalid viewBox";
            return result;
        }
        viewBox = *parsed;
    }

    double width = 0.0;
    double height = 0.0;
    if (const auto widthText = findAttribute(root, "width"); !widthText.empty()) {
        const auto px = lengthToPx(widthText);
        if (px && *px > 0.0) {
            width = *px;
        }
    }
    if (const auto heightText = findAttribute(root, "height"); !heightText.empty()) {
        const auto px = lengthToPx(heightText);
        if (px && *px > 0.0) {
            height = *px;
        }
    }

    if (width <= 0.0 && height <= 0.0) {
        width = hasViewBox ? viewBox.width : kDefaultWidth;
        height = hasViewBox ? viewBox.height : kDefaultHeight;
    } else if (width <= 0.0) {
        if (hasViewBox) {
            width = height * viewBox.width / viewBox.height;
        } else {
            width = height;
        }
    } else if (height <= 0.0) {
        if (hasViewBox) {
            height = width * viewBox.height / viewBox.width;
        } else {
            height = width;
        }
    }

    if (!(width > 0.0) || !(height > 0.0)) {
        result.error = "cannot determine SVG size";
        return result;
    }
    if (width > options.maxDimension || height > options.maxDimension) {
        result.error = "SVG exceeds the maximum dimension";
        return result;
    }

    std::string document;
    document.reserve(svg.size() + 64);
    document.append(svg.substr(0, svgOpen));
    document += rebuildRootTag(rootText, root, width, height, hasViewBox);
    document.append(svg.substr(svgEnd));

    std::string expanded;
    if (expandEightDigitPaint(document, &expanded)) {
        document = std::move(expanded);
    }

    if (!options.foreground.empty() && document.find("currentColor") != std::string::npos) {
        document = resolveCurrentColor(document, options.foreground);
    }

    if (options.sanitize) {
        if (hasScriptElement(document)) {
            document = removeScriptElements(document);
        }
        std::string sanitized;
        if (sanitizeDocument(document, &sanitized)) {
            document = std::move(sanitized);
        }
    }

    result.ok = true;
    result.svg = std::move(document);
    result.size = Size{width, height};
    return result;
}

} // namespace renderloom::detail::svg
