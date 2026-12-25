#include "reader/Text/TextImporter.hpp"

#include "reader/Logging/logging.hpp"
#include "reader/Sync/SyncStore.hpp"
#include "reader/Text/TextNormalizer.hpp"

#include <zlib.h>

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

struct ParsedBlock {
    TextNodeKind kind = TextNodeKind::Paragraph;
    size_t start = 0;
    size_t end = 0;
};

struct ParsedDocument {
    std::string displayText;
    std::vector<ParsedBlock> blocks;
};

bool isAsciiSpace(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}

bool isSpaceAt(const std::string& text, size_t pos) {
    if (isAsciiSpace(text[pos])) {
        return true;
    }
    // UTF-8 NBSP (C2 A0)
    return pos + 1 < text.size() && static_cast<unsigned char>(text[pos]) == 0xC2 &&
           static_cast<unsigned char>(text[pos + 1]) == 0xA0;
}

size_t spaceWidthAt(const std::string& text, size_t pos) {
    return (pos + 1 < text.size() && static_cast<unsigned char>(text[pos]) == 0xC2 &&
            static_cast<unsigned char>(text[pos + 1]) == 0xA0)
               ? 2
               : 1;
}

std::pair<size_t, size_t> trimSpan(const std::string& text, size_t start, size_t end) {
    while (start < end && isSpaceAt(text, start)) {
        start += spaceWidthAt(text, start);
    }
    while (end > start) {
        size_t prev = end - 1;
        if (isAsciiSpace(text[prev])) {
            --end;
            continue;
        }
        if (prev >= 1 && static_cast<unsigned char>(text[prev]) == 0xA0 &&
            static_cast<unsigned char>(text[prev - 1]) == 0xC2) {
            prev -= 1;
            end = prev;
            continue;
        }
        break;
    }
    return {start, end};
}

std::string trimString(std::string value) {
    auto [start, end] = trimSpan(value, 0, value.size());
    return value.substr(start, end - start);
}

std::string collapseWhitespace(const std::string& value) {
    std::string out;
    out.reserve(value.size());
    bool pendingSpace = false;
    for (size_t i = 0; i < value.size();) {
        if (isSpaceAt(value, i)) {
            pendingSpace = !out.empty();
            i += spaceWidthAt(value, i);
            continue;
        }
        if (pendingSpace) {
            out.push_back(' ');
            pendingSpace = false;
        }
        out.push_back(value[i]);
        ++i;
    }
    return out;
}

std::string toLowerAscii(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value;
}

bool isSentenceTerminator(const std::string& text, size_t pos, size_t& width) {
    if (pos >= text.size()) {
        return false;
    }
    const char c = text[pos];
    if (c == '.' || c == '!' || c == '?') {
        width = 1;
        return true;
    }
    // UTF-8 ellipsis U+2026
    if (pos + 2 < text.size() && static_cast<unsigned char>(text[pos]) == 0xE2 &&
        static_cast<unsigned char>(text[pos + 1]) == 0x80 &&
        static_cast<unsigned char>(text[pos + 2]) == 0xA6) {
        width = 3;
        return true;
    }
    return false;
}

std::vector<std::pair<size_t, size_t>> splitSentences(const std::string& text, size_t start,
                                                      size_t end) {
    std::vector<std::pair<size_t, size_t>> out;
    auto [trimmedStart, trimmedEnd] = trimSpan(text, start, end);
    if (trimmedStart >= trimmedEnd) {
        return out;
    }
    size_t sentenceStart = trimmedStart;
    size_t i = trimmedStart;
    while (i < trimmedEnd) {
        size_t termWidth = 0;
        if (!isSentenceTerminator(text, i, termWidth)) {
            ++i;
            continue;
        }
        // Don't split decimals or dotted abbreviations like "a.b" without whitespace.
        if (termWidth == 1 && text[i] == '.') {
            size_t after = i + 1;
            if (after < trimmedEnd) {
                const unsigned char next = static_cast<unsigned char>(text[after]);
                if (std::isalnum(next) != 0) {
                    i = after;
                    continue;
                }
            }
        }
        size_t sentenceEnd = i + termWidth;
        // Consume repeated terminators and closing quotes/brackets.
        while (sentenceEnd < trimmedEnd) {
            size_t extra = 0;
            if (isSentenceTerminator(text, sentenceEnd, extra)) {
                sentenceEnd += extra;
                continue;
            }
            const char closing = text[sentenceEnd];
            if (closing == '"' || closing == '\'' || closing == ')' || closing == ']' ||
                closing == '}' || closing == '>' || closing == 0xC2) {
                if (closing == 0xC2 && sentenceEnd + 1 < trimmedEnd &&
                    static_cast<unsigned char>(text[sentenceEnd + 1]) == 0xBB) {
                    sentenceEnd += 2;
                    continue;
                }
                if (closing != 0xC2) {
                    ++sentenceEnd;
                    continue;
                }
            }
            break;
        }
        auto span = trimSpan(text, sentenceStart, sentenceEnd);
        if (span.first < span.second) {
            out.push_back(span);
        }
        size_t next = sentenceEnd;
        while (next < trimmedEnd && isSpaceAt(text, next)) {
            next += spaceWidthAt(text, next);
        }
        sentenceStart = next;
        i = next;
    }
    if (sentenceStart < trimmedEnd) {
        auto span = trimSpan(text, sentenceStart, trimmedEnd);
        if (span.first < span.second) {
            out.push_back(span);
        }
    }
    return out;
}

ParsedDocument parsePlainText(const std::string& display) {
    ParsedDocument doc;
    doc.displayText = display;
    size_t pos = 0;
    std::optional<size_t> paraStart;
    size_t paraEnd = 0;

    auto flushParagraph = [&]() {
        if (!paraStart.has_value()) {
            return;
        }
        auto [start, end] = trimSpan(doc.displayText, *paraStart, paraEnd);
        if (start < end) {
            doc.blocks.push_back(ParsedBlock{TextNodeKind::Paragraph, start, end});
        }
        paraStart.reset();
    };

    while (pos <= display.size()) {
        size_t lineEnd = display.find('\n', pos);
        if (lineEnd == std::string::npos) {
            lineEnd = display.size();
        }
        const auto [lineStartTrim, lineEndTrim] = trimSpan(display, pos, lineEnd);
        const bool blank = lineStartTrim >= lineEndTrim;
        if (blank) {
            flushParagraph();
        } else {
            if (!paraStart.has_value()) {
                paraStart = lineStartTrim;
            }
            paraEnd = lineEndTrim;
        }
        if (lineEnd == display.size()) {
            break;
        }
        pos = lineEnd + 1;
    }
    flushParagraph();
    return doc;
}

std::string decodeXmlEntities(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '&') {
            out.push_back(text[i]);
            continue;
        }
        const size_t semi = text.find(';', i + 1);
        if (semi == std::string::npos || semi - i > 12) {
            out.push_back(text[i]);
            continue;
        }
        const std::string entity = text.substr(i + 1, semi - i - 1);
        if (entity == "amp") {
            out.push_back('&');
        } else if (entity == "lt") {
            out.push_back('<');
        } else if (entity == "gt") {
            out.push_back('>');
        } else if (entity == "quot") {
            out.push_back('"');
        } else if (entity == "apos") {
            out.push_back('\'');
        } else if (entity == "nbsp") {
            out.push_back(' ');
        } else if (!entity.empty() && entity[0] == '#') {
            unsigned long cp = 0;
            try {
                if (entity.size() > 2 && (entity[1] == 'x' || entity[1] == 'X')) {
                    cp = std::stoul(entity.substr(2), nullptr, 16);
                } else {
                    cp = std::stoul(entity.substr(1), nullptr, 10);
                }
            } catch (...) {
                out.append(text, i, semi - i + 1);
                i = semi;
                continue;
            }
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
        } else {
            out.append(text, i, semi - i + 1);
        }
        i = semi;
    }
    return out;
}

struct RawBlock {
    TextNodeKind kind = TextNodeKind::Paragraph;
    std::string text;
};

ParsedDocument assembleBlocks(std::string format, const std::vector<RawBlock>& rawBlocks) {
    (void)format;
    ParsedDocument doc;
    for (const auto& raw : rawBlocks) {
        std::string cleaned = trimString(collapseWhitespace(decodeXmlEntities(raw.text)));
        if (cleaned.empty()) {
            continue;
        }
        if (!doc.displayText.empty()) {
            doc.displayText += "\n\n";
        }
        const size_t start = doc.displayText.size();
        doc.displayText += cleaned;
        const size_t end = doc.displayText.size();
        doc.blocks.push_back(ParsedBlock{raw.kind, start, end});
    }
    return doc;
}

std::vector<RawBlock> parseFb2Blocks(const std::string& xml) {
    std::vector<RawBlock> blocks;
    bool inBinary = false;
    bool inTitle = false;
    bool inPara = false;
    std::string activeTag;
    std::string titleText;
    std::string paraText;

    auto emitPara = [&]() {
        if (!paraText.empty()) {
            blocks.push_back(
                RawBlock{activeTag == "subtitle" ? TextNodeKind::Heading : TextNodeKind::Paragraph,
                         paraText});
        }
        paraText.clear();
        inPara = false;
        activeTag.clear();
    };

    size_t i = 0;
    while (i < xml.size()) {
        if (xml[i] != '<') {
            const size_t next = xml.find('<', i);
            const size_t endPos = (next == std::string::npos) ? xml.size() : next;
            const std::string chunk = xml.substr(i, endPos - i);
            if (!inBinary) {
                if (inTitle) {
                    titleText += chunk;
                } else if (inPara) {
                    paraText += chunk;
                }
            }
            i = endPos;
            continue;
        }
        if (xml.compare(i, 4, "<!--") == 0) {
            const size_t endComment = xml.find("-->", i + 4);
            i = (endComment == std::string::npos) ? xml.size() : endComment + 3;
            continue;
        }
        if (xml.compare(i, 9, "<![CDATA[") == 0) {
            const size_t endCdata = xml.find("]]>", i + 9);
            const size_t endPos = (endCdata == std::string::npos) ? xml.size() : endCdata;
            const std::string chunk = xml.substr(i + 9, endPos - i - 9);
            if (!inBinary) {
                if (inTitle) {
                    titleText += chunk;
                } else if (inPara) {
                    paraText += chunk;
                }
            }
            i = (endCdata == std::string::npos) ? xml.size() : endCdata + 3;
            continue;
        }
        const size_t tagEnd = xml.find('>', i + 1);
        if (tagEnd == std::string::npos) {
            break;
        }
        std::string tag = xml.substr(i + 1, tagEnd - i - 1);
        tag = trimString(tag);
        const bool closing = !tag.empty() && tag[0] == '/';
        const bool selfClosing = !tag.empty() && tag.back() == '/';
        if (closing) {
            tag.erase(0, 1);
        }
        if (selfClosing && !tag.empty()) {
            tag.pop_back();
        }
        const size_t space = tag.find_first_of(" \t\r\n");
        const std::string name =
            toLowerAscii(space == std::string::npos ? tag : tag.substr(0, space));

        if (name == "binary") {
            inBinary = !closing;
        } else if (!inBinary) {
            if (name == "title") {
                if (!closing) {
                    inTitle = true;
                    titleText.clear();
                } else if (inTitle) {
                    std::string cleaned = trimString(collapseWhitespace(titleText));
                    if (!cleaned.empty()) {
                        blocks.push_back(RawBlock{TextNodeKind::Heading, cleaned});
                    }
                    titleText.clear();
                    inTitle = false;
                }
            } else if (!inTitle && (name == "p" || name == "v" || name == "subtitle")) {
                if (!closing) {
                    if (!inPara && !selfClosing) {
                        inPara = true;
                        activeTag = name;
                        paraText.clear();
                    }
                } else if (inPara && activeTag == name) {
                    emitPara();
                }
            }
        }
        i = tagEnd + 1;
    }
    if (inPara) {
        emitPara();
    }
    return blocks;
}

ParsedDocument parseFb2(const std::string& xml) {
    return assembleBlocks("fb2", parseFb2Blocks(xml));
}

// ---------------------------------------------------------------------------
// Minimal ZIP reader for EPUB (stored + deflate entries)
// ---------------------------------------------------------------------------

uint16_t readLe16(const std::string& data, size_t pos) {
    if (pos + 2 > data.size()) {
        throw std::runtime_error("TextImporter: truncated zip data");
    }
    return static_cast<uint16_t>(static_cast<unsigned char>(data[pos]) |
                                 (static_cast<unsigned char>(data[pos + 1]) << 8));
}

uint32_t readLe32(const std::string& data, size_t pos) {
    if (pos + 4 > data.size()) {
        throw std::runtime_error("TextImporter: truncated zip data");
    }
    return static_cast<uint32_t>(static_cast<unsigned char>(data[pos])) |
           (static_cast<uint32_t>(static_cast<unsigned char>(data[pos + 1])) << 8) |
           (static_cast<uint32_t>(static_cast<unsigned char>(data[pos + 2])) << 16) |
           (static_cast<uint32_t>(static_cast<unsigned char>(data[pos + 3])) << 24);
}

struct ZipEntry {
    uint16_t method = 0;
    uint32_t compressedSize = 0;
    uint32_t uncompressedSize = 0;
    uint32_t localHeaderOffset = 0;
};

std::map<std::string, ZipEntry> readZipDirectory(const std::string& data) {
    if (data.size() < 22) {
        throw std::runtime_error("TextImporter: invalid EPUB zip");
    }
    const size_t searchStart = data.size() > 65557 ? data.size() - 65557 : 0;
    size_t eocd = std::string::npos;
    for (size_t pos = data.size() - 22;; --pos) {
        if (readLe32(data, pos) == 0x06054b50U) {
            eocd = pos;
            break;
        }
        if (pos == searchStart) {
            break;
        }
    }
    if (eocd == std::string::npos) {
        throw std::runtime_error("TextImporter: EPUB zip end record not found");
    }
    const uint16_t entryCount = readLe16(data, eocd + 10);
    const uint32_t cdOffset = readLe32(data, eocd + 16);
    std::map<std::string, ZipEntry> entries;
    size_t pos = cdOffset;
    for (uint16_t i = 0; i < entryCount; ++i) {
        if (pos + 46 > data.size() || readLe32(data, pos) != 0x02014b50U) {
            throw std::runtime_error("TextImporter: invalid EPUB central directory");
        }
        ZipEntry entry;
        entry.method = readLe16(data, pos + 10);
        entry.compressedSize = readLe32(data, pos + 20);
        entry.uncompressedSize = readLe32(data, pos + 24);
        const uint16_t nameLen = readLe16(data, pos + 28);
        const uint16_t extraLen = readLe16(data, pos + 30);
        const uint16_t commentLen = readLe16(data, pos + 32);
        entry.localHeaderOffset = readLe32(data, pos + 42);
        if (pos + 46 + nameLen > data.size()) {
            throw std::runtime_error("TextImporter: truncated EPUB entry name");
        }
        const std::string name = data.substr(pos + 46, nameLen);
        entries[name] = entry;
        pos += 46 + nameLen + extraLen + commentLen;
    }
    return entries;
}

std::string readZipEntry(const std::string& data, const ZipEntry& entry) {
    const size_t local = entry.localHeaderOffset;
    if (local + 30 > data.size() || readLe32(data, local) != 0x04034b50U) {
        throw std::runtime_error("TextImporter: invalid EPUB local header");
    }
    const uint16_t nameLen = readLe16(data, local + 26);
    const uint16_t extraLen = readLe16(data, local + 28);
    const size_t dataStart = local + 30 + nameLen + extraLen;
    if (dataStart + entry.compressedSize > data.size()) {
        throw std::runtime_error("TextImporter: truncated EPUB entry data");
    }
    if (entry.method == 0) {
        return data.substr(dataStart, entry.compressedSize);
    }
    if (entry.method != 8) {
        throw std::runtime_error("TextImporter: unsupported EPUB compression method");
    }
    z_stream stream{};
    if (inflateInit2(&stream, -MAX_WBITS) != Z_OK) {
        throw std::runtime_error("TextImporter: zlib initialization failed");
    }
    std::string out;
    const size_t chunkLimit = 64 * 1024;
    out.resize(entry.uncompressedSize > 0 ? entry.uncompressedSize : 1024);
    stream.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(data.data() + dataStart));
    stream.avail_in = entry.compressedSize;
    stream.next_out = reinterpret_cast<Bytef*>(out.data());
    stream.avail_out = static_cast<uInt>(out.size());
    int status = Z_OK;
    while (true) {
        status = inflate(&stream, Z_FINISH);
        if (status == Z_STREAM_END) {
            break;
        }
        if (status == Z_OK || status == Z_BUF_ERROR) {
            if (stream.avail_out == 0) {
                const size_t producedNow = stream.total_out;
                out.resize(out.size() + chunkLimit);
                stream.next_out = reinterpret_cast<Bytef*>(out.data() + producedNow);
                stream.avail_out = static_cast<uInt>(out.size() - producedNow);
                continue;
            }
            if (status == Z_BUF_ERROR && stream.avail_in == 0) {
                inflateEnd(&stream);
                throw std::runtime_error("TextImporter: truncated EPUB entry stream");
            }
            continue;
        }
        inflateEnd(&stream);
        throw std::runtime_error("TextImporter: failed to inflate EPUB entry");
    }
    const size_t produced = stream.total_out;
    inflateEnd(&stream);
    out.resize(produced);
    return out;
}

std::string percentDecode(const std::string& value) {
    std::string out;
    out.reserve(value.size());
    for (size_t i = 0; i < value.size(); ++i) {
        if (value[i] == '%' && i + 2 < value.size()) {
            const auto hex = [](char c) -> int {
                if (c >= '0' && c <= '9') {
                    return c - '0';
                }
                if (c >= 'a' && c <= 'f') {
                    return c - 'a' + 10;
                }
                if (c >= 'A' && c <= 'F') {
                    return c - 'A' + 10;
                }
                return -1;
            };
            const int hi = hex(value[i + 1]);
            const int lo = hex(value[i + 2]);
            if (hi >= 0 && lo >= 0) {
                out.push_back(static_cast<char>((hi << 4) | lo));
                i += 2;
                continue;
            }
        }
        out.push_back(value[i]);
    }
    return out;
}

std::string attributeValue(const std::string& tag, const std::string& attrName) {
    size_t pos = 0;
    while (pos < tag.size()) {
        pos = tag.find(attrName, pos);
        if (pos == std::string::npos) {
            return {};
        }
        const bool boundaryBefore =
            pos == 0 || std::isspace(static_cast<unsigned char>(tag[pos - 1]));
        const size_t afterName = pos + attrName.size();
        if (!boundaryBefore || afterName >= tag.size() || tag[afterName] != '=') {
            ++pos;
            continue;
        }
        size_t valuePos = afterName + 1;
        if (valuePos >= tag.size()) {
            return {};
        }
        const char quote = tag[valuePos];
        if (quote != '"' && quote != '\'') {
            return {};
        }
        ++valuePos;
        const size_t endQuote = tag.find(quote, valuePos);
        if (endQuote == std::string::npos) {
            return {};
        }
        return decodeXmlEntities(tag.substr(valuePos, endQuote - valuePos));
    }
    return {};
}

std::string resolveZipPath(const std::string& baseFile, const std::string& href) {
    std::string cleanHref = href;
    const size_t hash = cleanHref.find('#');
    if (hash != std::string::npos) {
        cleanHref.erase(hash);
    }
    cleanHref = percentDecode(cleanHref);
    if (!cleanHref.empty() && cleanHref[0] == '/') {
        cleanHref.erase(0, 1);
    }
    std::filesystem::path basePath(baseFile);
    std::filesystem::path dir = basePath.parent_path();
    std::filesystem::path joined = dir / cleanHref;
    return joined.lexically_normal().string();
}

std::vector<RawBlock> parseXhtmlBlocks(const std::string& html) {
    std::vector<RawBlock> blocks;
    bool inHead = false;
    bool inCapture = false;
    bool captureHeading = false;
    int skipDepth = 0;
    std::string activeTag;
    std::string buffer;
    auto blocks_enabled = true;

    auto flush = [&]() {
        if (inCapture && !buffer.empty()) {
            blocks.push_back(
                RawBlock{captureHeading ? TextNodeKind::Heading : TextNodeKind::Paragraph, buffer});
        }
        buffer.clear();
        inCapture = false;
        activeTag.clear();
    };

    size_t i = 0;
    while (i < html.size()) {
        if (html[i] != '<') {
            const size_t next = html.find('<', i);
            const size_t endPos = (next == std::string::npos) ? html.size() : next;
            const std::string chunk = html.substr(i, endPos - i);
            if (blocks_enabled && !inHead && skipDepth == 0) {
                if (inCapture) {
                    buffer += chunk;
                } else if (!chunk.empty()) {
                    // Capture loose text inside body as paragraph text.
                    const std::string trimmed = trimString(collapseWhitespace(chunk));
                    if (!trimmed.empty()) {
                        blocks.push_back(RawBlock{TextNodeKind::Paragraph, trimmed});
                    }
                }
            }
            i = endPos;
            continue;
        }
        if (html.compare(i, 4, "<!--") == 0) {
            const size_t endComment = html.find("-->", i + 4);
            i = (endComment == std::string::npos) ? html.size() : endComment + 3;
            continue;
        }
        const size_t tagEnd = html.find('>', i + 1);
        if (tagEnd == std::string::npos) {
            break;
        }
        std::string tag = trimString(html.substr(i + 1, tagEnd - i - 1));
        const bool closing = !tag.empty() && tag[0] == '/';
        const bool selfClosing = !tag.empty() && tag.back() == '/';
        if (closing) {
            tag.erase(0, 1);
        }
        if (selfClosing && !tag.empty()) {
            tag.pop_back();
        }
        const size_t space = tag.find_first_of(" \t\r\n");
        const std::string name =
            toLowerAscii(space == std::string::npos ? tag : tag.substr(0, space));

        if (name == "head") {
            inHead = !closing;
        } else if (name == "script" || name == "style") {
            if (!selfClosing) {
                skipDepth += closing ? -1 : 1;
            }
        } else if (!inHead && skipDepth == 0) {
            const bool isHeading = name == "h1" || name == "h2" || name == "h3" || name == "h4" ||
                                   name == "h5" || name == "h6";
            const bool isBlock = name == "p" || isHeading || name == "li" || name == "blockquote" ||
                                 name == "dt" || name == "dd";
            if (isBlock) {
                if (selfClosing) {
                    // A self-closing block ends any active capture.
                    flush();
                } else if (!closing) {
                    if (inCapture && activeTag == name) {
                        // Nested same tag; keep capturing.
                    } else if (!inCapture) {
                        inCapture = true;
                        activeTag = name;
                        captureHeading = isHeading;
                        buffer.clear();
                    }
                } else if (inCapture && activeTag == name) {
                    flush();
                }
            }
        }
        i = tagEnd + 1;
    }
    flush();
    return blocks;
}

ParsedDocument parseEpub(const std::string& bytes) {
    const auto entries = readZipDirectory(bytes);
    auto readEntryByName = [&](const std::string& name) -> std::optional<std::string> {
        auto it = entries.find(name);
        if (it == entries.end()) {
            return std::nullopt;
        }
        return readZipEntry(bytes, it->second);
    };

    std::string opfPath;
    if (auto container = readEntryByName("META-INF/container.xml"); container.has_value()) {
        size_t pos = 0;
        while ((pos = container->find("<rootfile", pos)) != std::string::npos) {
            const size_t end = container->find('>', pos);
            if (end == std::string::npos) {
                break;
            }
            const std::string tag = container->substr(pos, end - pos + 1);
            opfPath = attributeValue(tag, "full-path");
            if (!opfPath.empty()) {
                break;
            }
            pos = end + 1;
        }
    }
    if (opfPath.empty()) {
        for (const auto& [name, entry] : entries) {
            (void)entry;
            if (name.size() >= 4 && toLowerAscii(name.substr(name.size() - 4)) == ".opf") {
                opfPath = name;
                break;
            }
        }
    }
    if (opfPath.empty()) {
        throw std::runtime_error("TextImporter: EPUB has no OPF package file");
    }
    auto opf = readEntryByName(opfPath);
    if (!opf.has_value()) {
        throw std::runtime_error("TextImporter: EPUB OPF file not found in archive");
    }

    std::map<std::string, std::string> manifest;
    std::vector<std::string> spine;
    size_t pos = 0;
    while ((pos = opf->find('<', pos)) != std::string::npos) {
        if (opf->compare(pos, 4, "<!--") == 0) {
            const size_t endComment = opf->find("-->", pos + 4);
            pos = (endComment == std::string::npos) ? opf->size() : endComment + 3;
            continue;
        }
        const size_t tagEnd = opf->find('>', pos + 1);
        if (tagEnd == std::string::npos) {
            break;
        }
        const std::string tag = opf->substr(pos + 1, tagEnd - pos - 1);
        const std::string lower = toLowerAscii(tag);
        if (lower.rfind("item", 0) == 0 &&
            (lower.size() == 4 || std::isspace(static_cast<unsigned char>(lower[4])) != 0 ||
             lower[4] == '/')) {
            const std::string id = attributeValue(tag, "id");
            const std::string href = attributeValue(tag, "href");
            if (!id.empty() && !href.empty()) {
                manifest[id] = resolveZipPath(opfPath, href);
            }
        } else if (lower.rfind("itemref", 0) == 0) {
            const std::string idref = attributeValue(tag, "idref");
            if (!idref.empty()) {
                spine.push_back(idref);
            }
        }
        pos = tagEnd + 1;
    }

    std::vector<RawBlock> allBlocks;
    std::vector<std::string> docs;
    if (!spine.empty()) {
        for (const auto& idref : spine) {
            auto it = manifest.find(idref);
            if (it != manifest.end()) {
                docs.push_back(it->second);
            }
        }
    } else {
        for (const auto& [id, href] : manifest) {
            (void)id;
            docs.push_back(href);
        }
    }
    if (docs.empty()) {
        throw std::runtime_error("TextImporter: EPUB manifest has no readable content");
    }
    for (const auto& docPath : docs) {
        auto content = readEntryByName(docPath);
        if (!content.has_value()) {
            continue;
        }
        auto blocks = parseXhtmlBlocks(*content);
        allBlocks.insert(allBlocks.end(), blocks.begin(), blocks.end());
    }
    if (allBlocks.empty()) {
        // Fallback: strip tags from the first document and treat as plain text.
        auto content = readEntryByName(docs.front());
        if (content.has_value()) {
            std::string stripped;
            bool inTag = false;
            for (char c : *content) {
                if (c == '<') {
                    inTag = true;
                } else if (c == '>') {
                    inTag = false;
                    stripped.push_back(' ');
                } else if (!inTag) {
                    stripped.push_back(c);
                }
            }
            auto doc = parsePlainText(TextNormalizer::normalizeDisplay(stripped));
            for (const auto& block : doc.blocks) {
                allBlocks.push_back(
                    RawBlock{TextNodeKind::Paragraph,
                             doc.displayText.substr(block.start, block.end - block.start)});
            }
        }
    }
    return assembleBlocks("epub", allBlocks);
}

std::string readFileBytes(const std::string& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("TextImporter: cannot open file '" + path + "'");
    }
    std::ostringstream stream;
    stream << input.rdbuf();
    if (!input.good() && !input.eof()) {
        throw std::runtime_error("TextImporter: failed while reading file '" + path + "'");
    }
    return stream.str();
}

std::string detectFormat(const std::string& path, const std::string& explicitFormat) {
    if (!explicitFormat.empty()) {
        return toLowerAscii(explicitFormat);
    }
    std::string ext = std::filesystem::path(path).extension().string();
    if (!ext.empty() && ext[0] == '.') {
        ext.erase(0, 1);
    }
    ext = toLowerAscii(ext);
    if (ext == "text") {
        return "txt";
    }
    return ext;
}

ParsedDocument parseByFormat(std::string_view bytes, const std::string& format) {
    const std::string normalizedFormat = format == "text" ? "txt" : format;
    if (normalizedFormat == "txt") {
        return parsePlainText(TextNormalizer::normalizeDisplay(bytes));
    }
    if (normalizedFormat == "fb2") {
        return parseFb2(TextNormalizer::normalizeDisplay(bytes));
    }
    if (normalizedFormat == "epub") {
        return parseEpub(std::string(bytes));
    }
    throw std::runtime_error("TextImporter: unsupported text format '" + format + "'");
}

} // namespace

TextImporter::TextImporter(BookStore& store) : store_(&store) {}

TextImportResult TextImporter::importFile(const std::string& path, const std::string& format) {
    const std::string bytes = readFileBytes(path);
    const std::string detectedFormat = detectFormat(path, format);
    return importBytes(bytes, detectedFormat, path);
}

TextImportResult TextImporter::importText(const std::string& text, const std::string& format,
                                          const std::string& sourceName) {
    return importBytes(text, detectFormat(sourceName, format), sourceName);
}

TextImportResult TextImporter::importBytes(std::string_view bytes, const std::string& format,
                                           const std::string& sourceName) {
    auto logger = Logging::Get();
    const std::string normalizedFormat = format == "text" ? "txt" : toLowerAscii(format);
    if (normalizedFormat != "txt" && normalizedFormat != "fb2" && normalizedFormat != "epub") {
        throw std::runtime_error("TextImporter: unsupported text format '" + format + "'");
    }

    const std::string contentHash = TextNormalizer::contentHash(bytes);

    // Check the unchanged fast path before parsing.
    {
        auto lock = store_->lock();
        auto& db = store_->db();
        std::optional<TextImportResult> unchangedResult;
        db << "SELECT content_hash, source_format, normalization_version, tokenizer_version, "
              "node_count, token_count, length(display_text) FROM text_documents WHERE id = 1;" >>
            [&](std::string storedHash, std::string storedFormat, int normVersion, int tokenVersion,
                int64_t nodeCount, int64_t tokenCount, int64_t displayLen) {
                if (storedHash == contentHash && storedFormat == normalizedFormat &&
                    normVersion == TextNormalizer::kNormalizationVersion &&
                    tokenVersion == TextNormalizer::kTokenizerVersion) {
                    TextImportResult result;
                    result.imported = false;
                    result.unchanged = true;
                    result.contentHash = storedHash;
                    result.nodeCount = nodeCount;
                    result.tokenCount = tokenCount;
                    result.displayLength = static_cast<size_t>(displayLen);
                    unchangedResult = result;
                }
            };
        if (unchangedResult.has_value()) {
            logger->info("Text import skipped (unchanged): book='{}', hash='{}'", store_->bookDir(),
                         contentHash);
            return *unchangedResult;
        }
    }

    // Parse outside the database lock so heavy formats do not block readers.
    ParsedDocument parsed = parseByFormat(bytes, normalizedFormat);

    auto lock = store_->lock();
    auto& db = store_->db();
    const int64_t now = currentUnixSeconds();
    int64_t nodeCount = 0;
    int64_t tokenCount = 0;
    int64_t globalTokenIndex = 0;

    try {
        store_->beginWrite();

        int64_t createdAt = now;
        db << "SELECT created_at FROM text_documents WHERE id = 1;" >>
            [&](int64_t created) { createdAt = created; };

        db << "DELETE FROM search_fts;";
        db << "DELETE FROM text_nodes WHERE document_id = 1;";
        db << "DELETE FROM text_documents WHERE id = 1;";

        db << "INSERT INTO text_documents(id, source_path, source_format, content_hash, "
              "import_version, normalization_version, tokenizer_version, display_text, "
              "node_count, token_count, created_at, updated_at) "
              "VALUES(1, ?, ?, ?, 1, ?, ?, ?, 0, 0, ?, ?);"
           << sourceName << normalizedFormat << contentHash << TextNormalizer::kNormalizationVersion
           << TextNormalizer::kTokenizerVersion << parsed.displayText << createdAt << now;

        auto nodeStmt =
            db << "INSERT INTO text_nodes(document_id, parent_id, order_index, kind, depth, "
                  "display_text, normalized_text, display_start, display_end) "
                  "VALUES(1, ?, ?, ?, ?, ?, ?, ?, ?);";
        auto tokenStmt =
            db << "INSERT INTO tokens(node_id, token_index, global_index, text, display_start, "
                  "display_end, normalized_start, normalized_end) VALUES(?, ?, ?, ?, ?, ?, ?, ?);";
        auto ftsStmt = db << "INSERT INTO search_fts(rowid, normalized_text) VALUES(?, ?);";

        int orderIndex = 0;
        auto insertLeaf = [&](TextNodeKind kind, int64_t parentId, int depth, size_t start,
                              size_t end, bool indexFts) -> int64_t {
            auto [trimmedStart, trimmedEnd] = trimSpan(parsed.displayText, start, end);
            if (trimmedStart >= trimmedEnd) {
                return 0;
            }
            const std::string nodeText =
                parsed.displayText.substr(trimmedStart, trimmedEnd - trimmedStart);
            const std::string normalized = TextNormalizer::normalize(nodeText);

            nodeStmt.reset();
            nodeStmt << parentId << orderIndex << static_cast<int>(kind) << depth << nodeText
                     << normalized << static_cast<int64_t>(trimmedStart)
                     << static_cast<int64_t>(trimmedEnd);
            nodeStmt.execute();
            const int64_t nodeId = static_cast<int64_t>(db.last_insert_rowid());
            ++orderIndex;
            ++nodeCount;

            int64_t localTokenIndex = 0;
            auto leafAnalyzed = TextNormalizer::analyze(nodeText);
            size_t normOffset = 0;
            for (const auto& token : leafAnalyzed) {
                const size_t normStart = normOffset;
                const size_t normEnd = normStart + token.text.size();
                normOffset = normEnd + 1;
                tokenStmt.reset();
                tokenStmt << nodeId << static_cast<int>(localTokenIndex) << globalTokenIndex
                          << token.text << static_cast<int64_t>(trimmedStart + token.displayStart)
                          << static_cast<int64_t>(trimmedStart + token.displayEnd)
                          << static_cast<int64_t>(normStart) << static_cast<int64_t>(normEnd);
                tokenStmt.execute();
                ++localTokenIndex;
                ++globalTokenIndex;
                ++tokenCount;
            }

            if (indexFts && !normalized.empty()) {
                ftsStmt.reset();
                ftsStmt << nodeId << normalized;
                ftsStmt.execute();
            }
            return nodeId;
        };

        for (const auto& block : parsed.blocks) {
            auto [blockStart, blockEnd] = trimSpan(parsed.displayText, block.start, block.end);
            if (blockStart >= blockEnd) {
                continue;
            }
            if (block.kind == TextNodeKind::Heading) {
                insertLeaf(TextNodeKind::Heading, 0, 0, blockStart, blockEnd, true);
                continue;
            }
            // Paragraph node (not indexed itself; sentence children are).
            const std::string paraText =
                parsed.displayText.substr(blockStart, blockEnd - blockStart);
            const std::string normalizedPara = TextNormalizer::normalize(paraText);
            nodeStmt.reset();
            nodeStmt << 0 << orderIndex << static_cast<int>(TextNodeKind::Paragraph) << 0
                     << paraText << normalizedPara << static_cast<int64_t>(blockStart)
                     << static_cast<int64_t>(blockEnd);
            nodeStmt.execute();
            const int64_t paragraphId = static_cast<int64_t>(db.last_insert_rowid());
            ++orderIndex;
            ++nodeCount;

            auto sentences = splitSentences(parsed.displayText, blockStart, blockEnd);
            if (sentences.empty()) {
                sentences.push_back({blockStart, blockEnd});
            }
            for (const auto& [sentenceStart, sentenceEnd] : sentences) {
                insertLeaf(TextNodeKind::Sentence, paragraphId, 1, sentenceStart, sentenceEnd,
                           true);
            }
        }

        db << "UPDATE text_documents SET node_count = ?, token_count = ? WHERE id = 1;" << nodeCount
           << tokenCount;
        db << "INSERT OR REPLACE INTO book_meta(key, value) VALUES('text_content_hash', ?);"
           << contentHash;
        db << "INSERT OR REPLACE INTO book_meta(key, value) VALUES('text_format', ?);"
           << normalizedFormat;

        store_->commit();

        logger->info("Text import completed: book='{}', format='{}', hash='{}', nodes={}, "
                     "tokens={}, display_bytes={}",
                     store_->bookDir(), normalizedFormat, contentHash, nodeCount, tokenCount,
                     parsed.displayText.size());

        TextImportResult result;
        result.imported = true;
        result.unchanged = false;
        result.contentHash = contentHash;
        result.nodeCount = nodeCount;
        result.tokenCount = tokenCount;
        result.displayLength = parsed.displayText.size();
        return result;
    } catch (const std::exception& e) {
        store_->rollback();
        logger->error("Text import failed: book='{}', error='{}'", store_->bookDir(), e.what());
        throw std::runtime_error(std::string("TextImporter: import failed: ") + e.what());
    }
}
