#include "reader/Text/TextNormalizer.hpp"

#include <cctype>
#include <cstdint>
#include <iomanip>
#include <sstream>

namespace {

struct DecodedCodepoint {
    uint32_t cp = 0;
    size_t start = 0;
    size_t end = 0;
};

std::vector<DecodedCodepoint> decodeUtf8(std::string_view text) {
    std::vector<DecodedCodepoint> out;
    out.reserve(text.size());
    size_t i = 0;
    const auto byteAt = [&](size_t pos) -> unsigned char {
        return static_cast<unsigned char>(text[pos]);
    };

    while (i < text.size()) {
        const size_t start = i;
        const unsigned char lead = byteAt(i);
        uint32_t cp = 0;
        size_t extra = 0;
        if (lead < 0x80) {
            cp = lead;
            extra = 0;
        } else if ((lead & 0xE0) == 0xC0) {
            cp = lead & 0x1F;
            extra = 1;
        } else if ((lead & 0xF0) == 0xE0) {
            cp = lead & 0x0F;
            extra = 2;
        } else if ((lead & 0xF8) == 0xF0) {
            cp = lead & 0x07;
            extra = 3;
        } else {
            out.push_back({0xFFFD, start, start + 1});
            ++i;
            continue;
        }

        if (i + extra >= text.size()) {
            out.push_back({0xFFFD, start, start + 1});
            ++i;
            continue;
        }

        bool valid = true;
        for (size_t k = 1; k <= extra; ++k) {
            const unsigned char cont = byteAt(i + k);
            if ((cont & 0xC0) != 0x80) {
                valid = false;
                break;
            }
            cp = (cp << 6) | static_cast<uint32_t>(cont & 0x3F);
        }
        if (!valid) {
            out.push_back({0xFFFD, start, start + 1});
            ++i;
            continue;
        }
        // Reject overlong encodings and invalid scalar values.
        if ((extra == 1 && cp < 0x80) || (extra == 2 && cp < 0x800) ||
            (extra == 3 && cp < 0x10000) || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
            out.push_back({0xFFFD, start, start + 1});
            ++i;
            continue;
        }
        i += extra + 1;
        out.push_back({cp, start, i});
    }
    return out;
}

void appendUtf8(std::string& out, uint32_t cp) {
    if (cp <= 0x7F) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

bool isCombiningMark(uint32_t cp) {
    return (cp >= 0x0300 && cp <= 0x036F) || (cp >= 0x1AB0 && cp <= 0x1AFF) ||
           (cp >= 0x1DC0 && cp <= 0x1DFF) || (cp >= 0x20D0 && cp <= 0x20FF) ||
           (cp >= 0xFE20 && cp <= 0xFE2F);
}

bool isDelimiter(uint32_t cp) {
    if (cp <= 0x20 || (cp >= 0x7F && cp <= 0x9F)) {
        return true;
    }
    if (cp < 0x80) {
        return std::isalnum(static_cast<unsigned char>(cp)) == 0;
    }
    if (cp == 0x00A0 || cp == 0x1680 || (cp >= 0x2000 && cp <= 0x200A) || cp == 0x2028 ||
        cp == 0x2029 || cp == 0x202F || cp == 0x205F || cp == 0x3000) {
        return true;
    }
    if (cp == 0x00AB || cp == 0x00BB || cp == 0x00A1 || cp == 0x00A7 || cp == 0x00B6 ||
        cp == 0x00B7 || cp == 0x00BF || cp == 0x00D7 || cp == 0x00F7) {
        return true;
    }
    if ((cp >= 0x2010 && cp <= 0x2027) || (cp >= 0x2030 && cp <= 0x205E)) {
        return true;
    }
    if ((cp >= 0x3001 && cp <= 0x3003) || (cp >= 0x3008 && cp <= 0x301F) || cp == 0x30FB ||
        (cp >= 0xFF01 && cp <= 0xFF0F) || (cp >= 0xFF1A && cp <= 0xFF20) ||
        (cp >= 0xFF3B && cp <= 0xFF40) || (cp >= 0xFF5B && cp <= 0xFF65)) {
        return true;
    }
    return false;
}

bool isWordCodepoint(uint32_t cp) {
    if (cp < 0x80) {
        return std::isalnum(static_cast<unsigned char>(cp)) != 0;
    }
    if (isCombiningMark(cp)) {
        return false;
    }
    return !isDelimiter(cp);
}

// Applies case folding, diacritic removal, ё -> е and fullwidth folding.
// Returns false if the codepoint should be skipped (combining mark).
bool foldCodepoint(uint32_t cp, std::string& out) {
    if (isCombiningMark(cp)) {
        return false;
    }
    if (cp >= 0xFF01 && cp <= 0xFF5E) {
        cp = cp - 0xFF01 + 0x21;
    }

    // Cyrillic case folding.
    if (cp == 0x0401 || cp == 0x0451) {
        appendUtf8(out, 0x0435); // Ё/ё -> е
        return true;
    }
    if (cp >= 0x0410 && cp <= 0x042F) {
        appendUtf8(out, cp + 32);
        return true;
    }
    if (cp >= 0x0400 && cp <= 0x040F) {
        appendUtf8(out, cp + 80);
        return true;
    }
    if (cp >= 0x0430 && cp <= 0x044F) {
        appendUtf8(out, cp);
        return true;
    }
    if (cp >= 0x0450 && cp <= 0x045F) {
        appendUtf8(out, cp);
        return true;
    }

    // Latin-1 letters: fold to lowercase ASCII base (strips diacritics).
    if (cp >= 0x00C0 && cp <= 0x00FF) {
        switch (cp) {
        case 0x00C6:
        case 0x00E6:
            out += "ae";
            return true;
        case 0x00D0:
        case 0x00F0:
            out.push_back('d');
            return true;
        case 0x00D8:
        case 0x00F8:
            out.push_back('o');
            return true;
        case 0x00DE:
        case 0x00FE:
            out += "th";
            return true;
        case 0x00DF:
            out += "ss";
            return true;
        default:
            break;
        }
        if (cp >= 0x00C0 && cp <= 0x00C5) {
            out.push_back('a');
            return true;
        }
        if (cp >= 0x00C7) {
            if (cp == 0x00C7 || cp == 0x00E7) {
                out.push_back('c');
                return true;
            }
        }
        if (cp >= 0x00C8 && cp <= 0x00CB) {
            out.push_back('e');
            return true;
        }
        if (cp >= 0x00CC && cp <= 0x00CF) {
            out.push_back('i');
            return true;
        }
        if (cp == 0x00D1 || cp == 0x00F1) {
            out.push_back('n');
            return true;
        }
        if ((cp >= 0x00D2 && cp <= 0x00D6) || (cp >= 0x00D9 && cp <= 0x00DC)) {
            out.push_back((cp <= 0x00D6) ? 'o' : 'u');
            return true;
        }
        if (cp == 0x00DD || cp == 0x00FD || cp == 0x00FF) {
            out.push_back('y');
            return true;
        }
        if (cp >= 0x00E0 && cp <= 0x00E5) {
            out.push_back('a');
            return true;
        }
        if (cp >= 0x00E8 && cp <= 0x00EB) {
            out.push_back('e');
            return true;
        }
        if (cp >= 0x00EC && cp <= 0x00EF) {
            out.push_back('i');
            return true;
        }
        if (cp >= 0x00F2 && cp <= 0x00F6) {
            out.push_back('o');
            return true;
        }
        if (cp >= 0x00F9 && cp <= 0x00FC) {
            out.push_back('u');
            return true;
        }
        appendUtf8(out, cp);
        return true;
    }

    // Latin Extended-A common letters.
    switch (cp) {
    case 0x0152:
    case 0x0153:
        out += "oe";
        return true;
    case 0x0100:
    case 0x0101:
    case 0x0102:
    case 0x0103:
    case 0x0104:
    case 0x0105:
        out.push_back('a');
        return true;
    case 0x0106:
    case 0x0107:
    case 0x0108:
    case 0x0109:
    case 0x010A:
    case 0x010B:
    case 0x010C:
    case 0x010D:
        out.push_back('c');
        return true;
    case 0x010E:
    case 0x010F:
    case 0x0110:
    case 0x0111:
        out.push_back('d');
        return true;
    case 0x0112:
    case 0x0113:
    case 0x0114:
    case 0x0115:
    case 0x0116:
    case 0x0117:
    case 0x0118:
    case 0x0119:
    case 0x011A:
    case 0x011B:
        out.push_back('e');
        return true;
    case 0x011E:
    case 0x011F:
    case 0x0120:
    case 0x0121:
    case 0x0122:
    case 0x0123:
        out.push_back('g');
        return true;
    case 0x0124:
    case 0x0125:
        out.push_back('h');
        return true;
    case 0x0128:
    case 0x0129:
    case 0x012A:
    case 0x012B:
    case 0x012C:
    case 0x012D:
    case 0x012E:
    case 0x012F:
    case 0x0130:
    case 0x0131:
        out.push_back('i');
        return true;
    case 0x0132:
    case 0x0133:
        out += "ij";
        return true;
    case 0x0134:
    case 0x0135:
        out.push_back('j');
        return true;
    case 0x0136:
    case 0x0137:
        out.push_back('k');
        return true;
    case 0x0139:
    case 0x013A:
    case 0x013B:
    case 0x013C:
    case 0x013D:
    case 0x013E:
    case 0x013F:
    case 0x0140:
    case 0x0141:
    case 0x0142:
        out.push_back('l');
        return true;
    case 0x0143:
    case 0x0144:
    case 0x0145:
    case 0x0146:
    case 0x0147:
    case 0x0148:
    case 0x0149:
        out.push_back('n');
        return true;
    case 0x014C:
    case 0x014D:
    case 0x014E:
    case 0x014F:
    case 0x0150:
    case 0x0151:
        out.push_back('o');
        return true;
    case 0x0154:
    case 0x0155:
    case 0x0156:
    case 0x0157:
    case 0x0158:
    case 0x0159:
        out.push_back('r');
        return true;
    case 0x015A:
    case 0x015B:
    case 0x015C:
    case 0x015D:
    case 0x015E:
    case 0x015F:
    case 0x0160:
    case 0x0161:
        out.push_back('s');
        return true;
    case 0x0162:
    case 0x0163:
    case 0x0164:
    case 0x0165:
    case 0x0166:
    case 0x0167:
        out.push_back('t');
        return true;
    case 0x0168:
    case 0x0169:
    case 0x016A:
    case 0x016B:
    case 0x016C:
    case 0x016D:
    case 0x016E:
    case 0x016F:
    case 0x0170:
    case 0x0171:
    case 0x0172:
    case 0x0173:
        out.push_back('u');
        return true;
    case 0x0174:
    case 0x0175:
        out.push_back('w');
        return true;
    case 0x0176:
    case 0x0177:
    case 0x0178:
        out.push_back('y');
        return true;
    case 0x0179:
    case 0x017A:
    case 0x017B:
    case 0x017C:
    case 0x017D:
    case 0x017E:
        out.push_back('z');
        return true;
    default:
        break;
    }

    if (cp >= 'A' && cp <= 'Z') {
        out.push_back(static_cast<char>(cp + ('a' - 'A')));
        return true;
    }
    appendUtf8(out, cp);
    return true;
}

} // namespace

std::string TextNormalizer::normalizeDisplay(std::string_view utf8) {
    size_t start = 0;
    if (utf8.size() >= 3 && static_cast<unsigned char>(utf8[0]) == 0xEF &&
        static_cast<unsigned char>(utf8[1]) == 0xBB &&
        static_cast<unsigned char>(utf8[2]) == 0xBF) {
        start = 3;
    }
    std::string out;
    out.reserve(utf8.size() - start);
    for (size_t i = start; i < utf8.size(); ++i) {
        const char c = utf8[i];
        if (c == '\r') {
            if (i + 1 < utf8.size() && utf8[i + 1] == '\n') {
                ++i;
            }
            out.push_back('\n');
        } else {
            out.push_back(c);
        }
    }
    return out;
}

std::vector<NormalizedToken> TextNormalizer::analyze(std::string_view display) {
    std::vector<NormalizedToken> tokens;
    const auto codepoints = decodeUtf8(display);

    std::string current;
    size_t tokenStart = 0;
    size_t tokenEnd = 0;
    bool hasToken = false;

    auto flush = [&]() {
        if (hasToken && !current.empty()) {
            tokens.push_back(NormalizedToken{std::move(current), tokenStart, tokenEnd});
        }
        current.clear();
        hasToken = false;
    };

    for (const auto& decoded : codepoints) {
        uint32_t cp = decoded.cp;
        if (cp == 0xFFFD) {
            flush();
            continue;
        }
        // Fullwidth ASCII punctuation should delimit like ASCII punctuation.
        uint32_t effective = cp;
        if (effective >= 0xFF01 && effective <= 0xFF5E) {
            effective = effective - 0xFF01 + 0x21;
        }
        if (isCombiningMark(cp)) {
            if (hasToken) {
                tokenEnd = decoded.end;
            }
            continue;
        }
        if (isDelimiter(effective)) {
            flush();
            continue;
        }
        if (!isWordCodepoint(effective)) {
            flush();
            continue;
        }
        std::string folded;
        if (!foldCodepoint(cp, folded) || folded.empty()) {
            continue;
        }
        if (!hasToken) {
            hasToken = true;
            tokenStart = decoded.start;
        }
        current += folded;
        tokenEnd = decoded.end;
    }
    flush();
    return tokens;
}

std::vector<std::string> TextNormalizer::tokenize(std::string_view display) {
    const auto analyzed = analyze(display);
    std::vector<std::string> out;
    out.reserve(analyzed.size());
    for (const auto& token : analyzed) {
        out.push_back(token.text);
    }
    return out;
}

std::string TextNormalizer::normalize(std::string_view display) {
    const auto tokens = tokenize(display);
    std::string out;
    for (size_t i = 0; i < tokens.size(); ++i) {
        if (i != 0) {
            out.push_back(' ');
        }
        out += tokens[i];
    }
    return out;
}

std::string TextNormalizer::contentHash(std::string_view bytes) {
    uint64_t hash = 14695981039346656037ULL;
    for (unsigned char c : bytes) {
        hash ^= static_cast<uint64_t>(c);
        hash *= 1099511628211ULL;
    }
    std::ostringstream stream;
    stream << std::hex << std::nouppercase << std::setw(16) << std::setfill('0') << hash;
    return stream.str();
}

std::string TextNormalizer::normalizeWord(std::string_view word) {
    const auto tokens = tokenize(word);
    std::string out;
    for (const auto& token : tokens) {
        out += token;
    }
    return out;
}

bool TextNormalizer::isBlank(std::string_view utf8) {
    bool onlySpace = true;
    for (char c : utf8) {
        if (c != ' ' && c != '\t' && c != '\n' && c != '\r' && c != '\f' && c != '\v') {
            onlySpace = false;
            break;
        }
    }
    // Non-ASCII whitespace is rare in test input; treat any non-ASCII as non-blank.
    return onlySpace;
}
