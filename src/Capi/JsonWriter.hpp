#pragma once

#include <cmath>
#include <iomanip>
#include <sstream>
#include <string>
#include <string_view>

namespace capi_json {

inline std::string quote(std::string_view input) {
    std::string out;
    out.reserve(input.size() + 2);
    out.push_back('"');
    for (unsigned char c : input) {
        switch (c) {
        case '"':
            out += "\\\"";
            break;
        case '\\':
            out += "\\\\";
            break;
        case '\b':
            out += "\\b";
            break;
        case '\f':
            out += "\\f";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            if (c < 0x20) {
                static const char* kHex = "0123456789abcdef";
                out += "\\u00";
                out.push_back(kHex[(c >> 4) & 0x0f]);
                out.push_back(kHex[c & 0x0f]);
            } else {
                out.push_back(static_cast<char>(c));
            }
            break;
        }
    }
    out.push_back('"');
    return out;
}

inline std::string number(double value) {
    if (!std::isfinite(value)) {
        return "null";
    }
    std::ostringstream out;
    out << std::setprecision(15) << value;
    return out.str();
}

inline const char* boolean(bool value) { return value ? "true" : "false"; }

inline const char* nodeKindName(int kind) {
    switch (kind) {
    case 0:
        return "document";
    case 1:
        return "chapter";
    case 2:
        return "heading";
    case 3:
        return "paragraph";
    case 4:
        return "sentence";
    default:
        return "unknown";
    }
}

inline const char* anchorStatusName(int status) {
    switch (status) {
    case 0:
        return "tentative";
    case 1:
        return "confirmed";
    case 2:
        return "rejected";
    default:
        return "unknown";
    }
}

inline const char* coverageStatusName(int status) {
    switch (status) {
    case 0:
        return "processed";
    case 1:
        return "failed";
    case 2:
        return "unresolved";
    default:
        return "unknown";
    }
}

} // namespace capi_json
