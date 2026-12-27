#include "Common/BookStoreTestFixture.hpp"

#include "reader/Storage/BookStore.hpp"
#include "reader/Text/TextImporter.hpp"
#include "reader/Text/TextNormalizer.hpp"
#include "reader/Text/TextStore.hpp"

#include <gtest/gtest.h>
#include <zlib.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

namespace {

void appendLe16(std::string& out, uint16_t value) {
    out.push_back(static_cast<char>(value & 0xFF));
    out.push_back(static_cast<char>((value >> 8) & 0xFF));
}

void appendLe32(std::string& out, uint32_t value) {
    out.push_back(static_cast<char>(value & 0xFF));
    out.push_back(static_cast<char>((value >> 8) & 0xFF));
    out.push_back(static_cast<char>((value >> 16) & 0xFF));
    out.push_back(static_cast<char>((value >> 24) & 0xFF));
}

uint32_t crcOf(const std::string& data) {
    uLong crc = crc32(0L, Z_NULL, 0);
    if (!data.empty()) {
        crc =
            crc32(crc, reinterpret_cast<const Bytef*>(data.data()), static_cast<uInt>(data.size()));
    }
    return static_cast<uint32_t>(crc);
}

std::string deflateData(const std::string& data) {
    z_stream stream{};
    if (deflateInit2(&stream, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8,
                     Z_DEFAULT_STRATEGY) != Z_OK) {
        return {};
    }
    std::string out(std::max<size_t>(64, data.size() + 32), '\0');
    stream.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(data.data()));
    stream.avail_in = static_cast<uInt>(data.size());
    stream.next_out = reinterpret_cast<Bytef*>(out.data());
    stream.avail_out = static_cast<uInt>(out.size());

    while (true) {
        const int status = deflate(&stream, Z_FINISH);
        if (status == Z_STREAM_END) {
            break;
        }
        if (status == Z_OK || status == Z_BUF_ERROR) {
            if (stream.avail_out == 0) {
                const size_t produced = stream.total_out;
                out.resize(out.size() * 2);
                stream.next_out = reinterpret_cast<Bytef*>(out.data() + produced);
                stream.avail_out = static_cast<uInt>(out.size() - produced);
                continue;
            }
        }
        deflateEnd(&stream);
        return {};
    }
    out.resize(stream.total_out);
    deflateEnd(&stream);
    return out;
}

std::string buildZip(const std::vector<std::pair<std::string, std::string>>& entries,
                     bool compress) {
    struct LocalHeader {
        std::string name;
        uint16_t method = 0;
        uint32_t crc = 0;
        uint32_t compressedSize = 0;
        uint32_t uncompressedSize = 0;
        uint32_t offset = 0;
    };

    std::string out;
    std::vector<LocalHeader> headers;

    for (const auto& [name, content] : entries) {
        LocalHeader header;
        header.name = name;
        header.offset = static_cast<uint32_t>(out.size());
        header.crc = crcOf(content);
        header.uncompressedSize = static_cast<uint32_t>(content.size());
        std::string payload;
        if (compress) {
            header.method = 8;
            payload = deflateData(content);
        } else {
            header.method = 0;
            payload = content;
        }
        header.compressedSize = static_cast<uint32_t>(payload.size());

        appendLe32(out, 0x04034b50U);
        appendLe16(out, 20);
        appendLe16(out, 0);
        appendLe16(out, header.method);
        appendLe16(out, 0);
        appendLe16(out, 0);
        appendLe32(out, header.crc);
        appendLe32(out, header.compressedSize);
        appendLe32(out, header.uncompressedSize);
        appendLe16(out, static_cast<uint16_t>(name.size()));
        appendLe16(out, 0);
        out += name;
        out += payload;
        headers.push_back(std::move(header));
    }

    const uint32_t centralOffset = static_cast<uint32_t>(out.size());
    for (const auto& header : headers) {
        appendLe32(out, 0x02014b50U);
        appendLe16(out, 20);
        appendLe16(out, 20);
        appendLe16(out, 0);
        appendLe16(out, header.method);
        appendLe16(out, 0);
        appendLe16(out, 0);
        appendLe32(out, header.crc);
        appendLe32(out, header.compressedSize);
        appendLe32(out, header.uncompressedSize);
        appendLe16(out, static_cast<uint16_t>(header.name.size()));
        appendLe16(out, 0);
        appendLe16(out, 0);
        appendLe16(out, 0);
        appendLe16(out, 0);
        appendLe32(out, 0);
        appendLe32(out, header.offset);
        out += header.name;
    }
    const uint32_t centralSize = static_cast<uint32_t>(out.size()) - centralOffset;

    appendLe32(out, 0x06054b50U);
    appendLe16(out, 0);
    appendLe16(out, 0);
    appendLe16(out, static_cast<uint16_t>(headers.size()));
    appendLe16(out, static_cast<uint16_t>(headers.size()));
    appendLe32(out, centralSize);
    appendLe32(out, centralOffset);
    appendLe16(out, 0);
    return out;
}

std::string sampleEpub(bool compress) {
    const std::string container =
        "<?xml version=\"1.0\"?>"
        "<container version=\"1.0\" "
        "xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\">"
        "<rootfiles><rootfile full-path=\"OEBPS/content.opf\" "
        "media-type=\"application/oebps-package+xml\"/></rootfiles></container>";
    const std::string opf =
        "<?xml version=\"1.0\"?><package xmlns=\"http://www.idpf.org/2007/opf\" "
        "version=\"3.0\"><metadata><title>EPUB title</title></metadata>"
        "<manifest>"
        "<item id=\"second\" href=\"text/aaa.xhtml\" media-type=\"application/xhtml+xml\"/>"
        "<item id=\"first\" href=\"text/zzz.xhtml\" media-type=\"application/xhtml+xml\"/>"
        "</manifest>"
        "<spine><itemref idref=\"first\"/><itemref idref=\"second\"/></spine>"
        "</package>";
    const std::string firstDoc =
        "<?xml version=\"1.0\"?><html xmlns=\"http://www.w3.org/1999/xhtml\">"
        "<head><title>Should not import</title><style>p { color: red; }</style></head>"
        "<body><h1>First Heading</h1><p>Alpha &amp; beta.</p>"
        "<p>Second paragraph.</p></body></html>";
    const std::string secondDoc =
        "<?xml version=\"1.0\"?><html xmlns=\"http://www.w3.org/1999/xhtml\">"
        "<body><p>Gamma delta.</p></body></html>";
    return buildZip({{"mimetype", "application/epub+zip"},
                     {"META-INF/container.xml", container},
                     {"OEBPS/content.opf", opf},
                     {"OEBPS/text/zzz.xhtml", firstDoc},
                     {"OEBPS/text/aaa.xhtml", secondDoc}},
                    compress);
}

std::string singleChapterEpub() {
    const std::string container =
        "<container><rootfiles><rootfile full-path=\"book.opf\"/></rootfiles></container>";
    const std::string opf = "<package><manifest><item id=\"c1\" href=\"ch1.xhtml\"/></manifest>"
                            "<spine><itemref idref=\"c1\"/></spine></package>";
    const std::string doc = "<html><body><p>Stored entry paragraph.</p></body></html>";
    return buildZip({{"META-INF/container.xml", container}, {"book.opf", opf}, {"ch1.xhtml", doc}},
                    false);
}

} // namespace

class TextStoreTest : public BookStoreTestFixture {
  protected:
    void SetUp() override {
        BookStoreTestFixture::SetUp();
        store = std::make_unique<BookStore>(tempDir.string());
        store->prepare();
        importer = std::make_unique<TextImporter>(*store);
        text = std::make_unique<TextStore>(*store);
    }

    void TearDown() override {
        text.reset();
        importer.reset();
        store.reset();
        BookStoreTestFixture::TearDown();
    }

    std::unique_ptr<BookStore> store;
    std::unique_ptr<TextImporter> importer;
    std::unique_ptr<TextStore> text;
};

TEST_F(TextStoreTest, EmptyStoreHasNoDocument) {
    EXPECT_FALSE(text->hasDocument());
    EXPECT_FALSE(text->document().has_value());
    EXPECT_TRUE(text->displayText().empty());
    EXPECT_TRUE(text->nodes().empty());
    EXPECT_TRUE(text->tokensInRange(0, 10).empty());
    EXPECT_FALSE(text->isIndexCurrent());
    const auto result = text->search("hello");
    EXPECT_EQ(result.totalMatches, 0);
    EXPECT_TRUE(result.hits.empty());
}

TEST_F(TextStoreTest, ImportPlainTextCreatesHierarchyTokensAndOffsets) {
    const std::string input = "First sentence. Second sentence!\n\nNew paragraph here.";
    const auto result = importer->importText(input, "txt", "source.txt");
    ASSERT_TRUE(result.imported);
    EXPECT_FALSE(result.unchanged);
    EXPECT_EQ(result.contentHash, TextNormalizer::contentHash(input));
    EXPECT_EQ(result.displayLength, input.size());
    EXPECT_EQ(result.tokenCount, 7);
    EXPECT_EQ(result.nodeCount, 5);

    const auto doc = text->document();
    ASSERT_TRUE(doc.has_value());
    EXPECT_EQ(doc.value().id, 1);
    EXPECT_EQ(doc.value().sourcePath, "source.txt");
    EXPECT_EQ(doc.value().sourceFormat, "txt");
    EXPECT_EQ(doc.value().contentHash, result.contentHash);
    EXPECT_EQ(doc.value().importVersion, 1);
    EXPECT_EQ(doc.value().normalizationVersion, TextNormalizer::kNormalizationVersion);
    EXPECT_EQ(doc.value().tokenizerVersion, TextNormalizer::kTokenizerVersion);
    EXPECT_EQ(doc.value().nodeCount, 5);
    EXPECT_EQ(doc.value().tokenCount, 7);
    EXPECT_EQ(doc.value().displayLength, input.size());
    EXPECT_TRUE(text->isIndexCurrent());
    EXPECT_EQ(text->displayText(), input);

    const auto nodes = text->nodes();
    ASSERT_EQ(nodes.size(), 5U);
    EXPECT_EQ(nodes[0].kind, TextNodeKind::Paragraph);
    EXPECT_EQ(nodes[0].displayText, "First sentence. Second sentence!");
    EXPECT_EQ(nodes[0].parentId, 0);
    EXPECT_EQ(nodes[0].depth, 0);
    EXPECT_EQ(nodes[1].kind, TextNodeKind::Sentence);
    EXPECT_EQ(nodes[1].displayText, "First sentence.");
    EXPECT_EQ(nodes[1].parentId, nodes[0].id);
    EXPECT_EQ(nodes[1].depth, 1);
    EXPECT_EQ(nodes[2].kind, TextNodeKind::Sentence);
    EXPECT_EQ(nodes[2].displayText, "Second sentence!");
    EXPECT_EQ(nodes[2].parentId, nodes[0].id);
    EXPECT_EQ(nodes[3].kind, TextNodeKind::Paragraph);
    EXPECT_EQ(nodes[3].displayText, "New paragraph here.");
    EXPECT_EQ(nodes[4].kind, TextNodeKind::Sentence);
    EXPECT_EQ(nodes[4].displayText, "New paragraph here.");
    EXPECT_EQ(nodes[4].parentId, nodes[3].id);

    for (const auto& node : nodes) {
        EXPECT_EQ(input.substr(node.displayStart, node.displayEnd - node.displayStart),
                  node.displayText);
        EXPECT_EQ(node.normalizedText, TextNormalizer::normalize(node.displayText));
    }

    const std::vector<std::string> expectedTokens = {"first", "sentence",  "second", "sentence",
                                                     "new",   "paragraph", "here"};
    const std::vector<std::string> expectedDisplay = {"First", "sentence",  "Second", "sentence",
                                                      "New",   "paragraph", "here"};
    const auto tokens = text->tokensInRange(0, 7);
    ASSERT_EQ(tokens.size(), 7U);
    for (size_t i = 0; i < tokens.size(); ++i) {
        EXPECT_EQ(tokens[i].globalIndex, static_cast<int64_t>(i));
        EXPECT_EQ(tokens[i].text, expectedTokens[i]);
        EXPECT_EQ(
            input.substr(tokens[i].displayStart, tokens[i].displayEnd - tokens[i].displayStart),
            expectedDisplay[i]);
    }

    const auto firstSentenceTokens = text->tokensForNode(nodes[1].id);
    ASSERT_EQ(firstSentenceTokens.size(), 2U);
    EXPECT_EQ(firstSentenceTokens[0].tokenIndex, 0);
    EXPECT_EQ(firstSentenceTokens[1].tokenIndex, 1);
    EXPECT_EQ(firstSentenceTokens[0].text, "first");
    EXPECT_EQ(firstSentenceTokens[1].text, "sentence");

    const auto secondToken = text->tokenAtGlobalIndex(2);
    ASSERT_TRUE(secondToken.has_value());
    EXPECT_EQ(secondToken.value().text, "second");
    EXPECT_EQ(secondToken.value().nodeId, nodes[2].id);

    const size_t newOffset = input.find("New");
    const auto tokenAtNew = text->tokenAtDisplayOffset(newOffset);
    ASSERT_TRUE(tokenAtNew.has_value());
    EXPECT_EQ(tokenAtNew.value().text, "new");
    const auto globalAtNew = text->globalTokenAtDisplayOffset(newOffset);
    ASSERT_TRUE(globalAtNew.has_value());
    EXPECT_EQ(globalAtNew.value(), 4);
    EXPECT_FALSE(text->globalTokenAtDisplayOffset(input.size()).has_value());
}

TEST_F(TextStoreTest, ReimportUnchangedIsNoOpAndChangedReplacesData) {
    const std::string first = "Hello world. Brave new world.";
    const auto firstResult = importer->importText(first, "txt", "book.txt");
    ASSERT_TRUE(firstResult.imported);

    const auto secondResult = importer->importText(first, "txt", "book.txt");
    EXPECT_FALSE(secondResult.imported);
    EXPECT_TRUE(secondResult.unchanged);
    EXPECT_EQ(secondResult.contentHash, firstResult.contentHash);
    EXPECT_EQ(secondResult.nodeCount, firstResult.nodeCount);
    EXPECT_EQ(secondResult.tokenCount, firstResult.tokenCount);
    EXPECT_EQ(text->search("world").totalMatches, 2);

    const auto changedResult = importer->importText("Alpha beta.", "txt", "book.txt");
    ASSERT_TRUE(changedResult.imported);
    EXPECT_FALSE(changedResult.unchanged);
    EXPECT_EQ(changedResult.tokenCount, 2);
    EXPECT_EQ(text->displayText(), "Alpha beta.");
    EXPECT_EQ(text->search("world").totalMatches, 0);
    EXPECT_EQ(text->search("hello").totalMatches, 0);
    EXPECT_EQ(text->search("alpha").totalMatches, 1);

    EXPECT_THROW(importer->importText("ignored", "pdf", "bad.pdf"), std::runtime_error);
    EXPECT_EQ(text->displayText(), "Alpha beta.");
    EXPECT_EQ(text->search("alpha").totalMatches, 1);
}

TEST_F(TextStoreTest, SearchSupportsWordsPrefixPhrasesAndAndSemantics) {
    const std::string textValue =
        "Alpha beta gamma. Alphabet soup is good. The quick brown fox jumps. "
        "Quickness matters. Alpha soup.";
    ASSERT_TRUE(importer->importText(textValue, "txt", "search.txt").imported);

    const auto alpha = text->search("alpha");
    EXPECT_EQ(alpha.query, "alpha");
    EXPECT_EQ(alpha.ftsQuery, "\"alpha\"");
    EXPECT_EQ(alpha.totalMatches, 2);
    ASSERT_EQ(alpha.hits.size(), 2U);
    EXPECT_LT(alpha.hits[0].displayStart, alpha.hits[1].displayStart);
    for (const auto& hit : alpha.hits) {
        EXPECT_EQ(hit.kind, TextNodeKind::Sentence);
        EXPECT_EQ(textValue.substr(hit.displayStart, hit.displayEnd - hit.displayStart), "Alpha");
        EXPECT_NE(hit.snippet.find("Alpha"), std::string::npos);
        EXPECT_EQ(
            hit.displayText.substr(hit.nodeDisplayStart, hit.nodeDisplayEnd - hit.nodeDisplayStart),
            "Alpha");
    }

    const auto prefixStar = text->search("alpha*");
    EXPECT_EQ(prefixStar.ftsQuery, "\"alpha\"*");
    EXPECT_EQ(prefixStar.totalMatches, 3);

    const auto prefixOption =
        text->search("alpha", SearchOptions{.limit = 50, .offset = 0, .prefixLast = true});
    EXPECT_EQ(prefixOption.totalMatches, 3);

    const auto phrase = text->search("\"quick brown\"");
    EXPECT_EQ(phrase.ftsQuery, "\"quick brown\"");
    EXPECT_EQ(phrase.totalMatches, 1);
    ASSERT_EQ(phrase.hits.size(), 1U);
    EXPECT_EQ(textValue.substr(phrase.hits[0].displayStart,
                               phrase.hits[0].displayEnd - phrase.hits[0].displayStart),
              "quick");
    EXPECT_NE(phrase.hits[0].snippet.find("quick brown fox"), std::string::npos);

    const auto andQuery = text->search("alpha soup");
    EXPECT_EQ(andQuery.ftsQuery, "\"alpha\" AND \"soup\"");
    EXPECT_EQ(andQuery.totalMatches, 1);
    ASSERT_EQ(andQuery.hits.size(), 1U);
    EXPECT_FALSE(andQuery.hits[0].displayText.empty());
    EXPECT_NE(andQuery.hits[0].displayText.find("Alpha soup."), std::string::npos);

    const auto reversedAnd = text->search("soup alphabet");
    EXPECT_EQ(reversedAnd.totalMatches, 1);
    ASSERT_EQ(reversedAnd.hits.size(), 1U);
    EXPECT_EQ(textValue.substr(reversedAnd.hits[0].displayStart,
                               reversedAnd.hits[0].displayEnd - reversedAnd.hits[0].displayStart),
              "Alphabet");

    const auto noMatch = text->search("zebra");
    EXPECT_EQ(noMatch.totalMatches, 0);
    EXPECT_TRUE(noMatch.hits.empty());

    EXPECT_EQ(text->search("!!!").totalMatches, 0);
    EXPECT_EQ(text->search("").totalMatches, 0);
    EXPECT_THROW(text->search("\"unterminated"), std::runtime_error);
}

TEST_F(TextStoreTest, SearchPagingUsesTextOrderAndReportsHasMore) {
    const std::string textValue = "One soup. Two soup. Three soup.";
    ASSERT_TRUE(importer->importText(textValue, "txt", "paging.txt").imported);

    SearchOptions options;
    options.limit = 2;
    const auto firstPage = text->search("soup", options);
    EXPECT_EQ(firstPage.totalMatches, 3);
    ASSERT_EQ(firstPage.hits.size(), 2U);
    EXPECT_TRUE(firstPage.hasMore);
    EXPECT_LT(firstPage.hits[0].displayStart, firstPage.hits[1].displayStart);

    options.offset = 2;
    const auto secondPage = text->search("soup", options);
    ASSERT_EQ(secondPage.hits.size(), 1U);
    EXPECT_FALSE(secondPage.hasMore);
    EXPECT_GT(secondPage.hits[0].displayStart, firstPage.hits[1].displayStart);

    options.offset = 10;
    const auto pastEnd = text->search("soup", options);
    EXPECT_EQ(pastEnd.totalMatches, 3);
    EXPECT_TRUE(pastEnd.hits.empty());
    EXPECT_FALSE(pastEnd.hasMore);
}

TEST_F(TextStoreTest, SearchMapsCyrillicAndYoBackToDisplayOffsets) {
    const std::string textValue = "Привет, мир! Это тестовый текст про ёжика.";
    ASSERT_TRUE(importer->importText(textValue, "txt", "cyrillic.txt").imported);

    const auto hello = text->search("привет");
    ASSERT_EQ(hello.totalMatches, 1);
    ASSERT_EQ(hello.hits.size(), 1U);
    const auto& helloHit = hello.hits[0];
    EXPECT_EQ(textValue.substr(helloHit.displayStart, helloHit.displayEnd - helloHit.displayStart),
              "Привет");
    EXPECT_EQ(helloHit.displayText.substr(helloHit.nodeDisplayStart,
                                          helloHit.nodeDisplayEnd - helloHit.nodeDisplayStart),
              "Привет");
    EXPECT_NE(helloHit.snippet.find("Привет"), std::string::npos);

    const auto hedgehog = text->search("ежика");
    ASSERT_EQ(hedgehog.totalMatches, 1);
    ASSERT_EQ(hedgehog.hits.size(), 1U);
    const auto& hedgehogHit = hedgehog.hits[0];
    EXPECT_EQ(textValue.substr(hedgehogHit.displayStart,
                               hedgehogHit.displayEnd - hedgehogHit.displayStart),
              "ёжика");
    EXPECT_NE(hedgehogHit.snippet.find("ёжика"), std::string::npos);

    const auto shortSnippet = text->search("ежика", SearchOptions{.snippetRadius = 2});
    ASSERT_EQ(shortSnippet.hits.size(), 1U);
    EXPECT_FALSE(shortSnippet.hits[0].snippet.empty());
    EXPECT_NE(shortSnippet.hits[0].snippet.find("ёжика"), std::string::npos);
}

TEST_F(TextStoreTest, Fb2ParsesHeadingsParagraphsEntitiesAndSkipsBinary) {
    const std::string fb2 =
        "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
        "<FictionBook xmlns=\"http://www.gribuser.ru/xml/fictionbook/2.0\">"
        "<description><title-info><book-title>Ignored Book Title</book-title></title-info>"
        "</description>"
        "<body><section>"
        "<title>Глава первая</title>"
        "<p>Tom &amp; Jerry.</p>"
        "<p>Hello &amp;amp; welcome &lt;friend&gt;.</p>"
        "<p>Second <emphasis>italic</emphasis> part.</p>"
        "<p><![CDATA[Raw <cdata> text.]]></p>"
        "<binary id=\"bin1\" content-type=\"image/png\">AAAA</binary>"
        "</section></body></FictionBook>";
    const auto result = importer->importText(fb2, "fb2", "book.fb2");
    ASSERT_TRUE(result.imported);

    const std::string display = text->displayText();
    EXPECT_NE(display.find("Глава первая"), std::string::npos);
    EXPECT_NE(display.find("Tom & Jerry."), std::string::npos);
    EXPECT_NE(display.find("Hello &amp; welcome <friend>."), std::string::npos);
    EXPECT_NE(display.find("Second italic part."), std::string::npos);
    EXPECT_NE(display.find("Raw <cdata> text."), std::string::npos);
    EXPECT_EQ(display.find("Ignored Book Title"), std::string::npos);
    EXPECT_EQ(display.find("AAAA"), std::string::npos);

    const auto nodes = text->nodes();
    ASSERT_FALSE(nodes.empty());
    EXPECT_EQ(nodes[0].kind, TextNodeKind::Heading);
    EXPECT_EQ(nodes[0].displayText, "Глава первая");

    EXPECT_EQ(text->search("friend").totalMatches, 1);
    EXPECT_EQ(text->search("italic").totalMatches, 1);
    EXPECT_EQ(text->search("cdata").totalMatches, 1);
    EXPECT_EQ(text->search("jerry").totalMatches, 1);
    EXPECT_EQ(text->search("ignored").totalMatches, 0);
}

TEST_F(TextStoreTest, EpubParsesSpineInOrderAndInflatesEntries) {
    const auto result = importer->importBytes(sampleEpub(/*compress=*/true), "epub", "book.epub");
    ASSERT_TRUE(result.imported);

    const std::string display = text->displayText();
    const size_t heading = display.find("First Heading");
    const size_t alpha = display.find("Alpha & beta.");
    const size_t gamma = display.find("Gamma delta.");
    ASSERT_NE(heading, std::string::npos);
    ASSERT_NE(alpha, std::string::npos);
    ASSERT_NE(gamma, std::string::npos);
    EXPECT_LT(heading, alpha);
    EXPECT_LT(alpha, gamma);
    EXPECT_EQ(display.find("Should not import"), std::string::npos);
    EXPECT_EQ(display.find("color: red"), std::string::npos);

    const auto nodes = text->nodes();
    ASSERT_FALSE(nodes.empty());
    EXPECT_EQ(nodes[0].kind, TextNodeKind::Heading);
    EXPECT_EQ(nodes[0].displayText, "First Heading");

    const auto alphaHit = text->search("alpha");
    ASSERT_EQ(alphaHit.totalMatches, 1);
    ASSERT_EQ(alphaHit.hits.size(), 1U);
    EXPECT_NE(alphaHit.hits[0].displayText.find("Alpha & beta."), std::string::npos);
    EXPECT_EQ(text->search("gamma").totalMatches, 1);
    EXPECT_EQ(text->search("second").totalMatches, 1);
}

TEST_F(TextStoreTest, EpubRejectsMalformedArchiveWithoutReplacingText) {
    ASSERT_TRUE(importer->importText("Keep me.", "txt", "existing.txt").imported);
    EXPECT_THROW(importer->importBytes("not a zip archive", "epub", "bad.epub"),
                 std::runtime_error);
    EXPECT_EQ(text->displayText(), "Keep me.");
    EXPECT_EQ(text->search("keep").totalMatches, 1);

    const auto stored = importer->importBytes(singleChapterEpub(), "epub", "stored.epub");
    ASSERT_TRUE(stored.imported);
    EXPECT_EQ(text->displayText(), "Stored entry paragraph.");
    EXPECT_EQ(text->search("stored").totalMatches, 1);
}

TEST_F(TextStoreTest, ImportFileChoosesFormatFromExtension) {
    const auto path = tempDir / "sample.txt";
    {
        std::ofstream out(path);
        out << "File imported from disk.";
    }
    const auto result = importer->importFile(path.string());
    ASSERT_TRUE(result.imported);
    EXPECT_EQ(text->document().value().sourceFormat, "txt");
    EXPECT_EQ(text->search("disk").totalMatches, 1);
    EXPECT_THROW(importer->importFile((tempDir / "missing.txt").string()), std::runtime_error);
}
