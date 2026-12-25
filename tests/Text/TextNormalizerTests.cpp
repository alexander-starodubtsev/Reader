#include "reader/Text/TextNormalizer.hpp"

#include <gtest/gtest.h>

#include <string>
#include <vector>

TEST(TextNormalizerTest, NormalizeDisplayStripsBomAndNormalizesLineEndings) {
    const std::string input = "\xEF\xBB\xBFline1\r\nline2\rline3\n";
    EXPECT_EQ(TextNormalizer::normalizeDisplay(input), "line1\nline2\nline3\n");
}

TEST(TextNormalizerTest, TokenizesCyrillicAndFoldsYo) {
    const auto tokens = TextNormalizer::tokenize("Ёлка, ёжик! ЁЖ");
    const std::vector<std::string> expected = {"елка", "ежик", "еж"};
    EXPECT_EQ(tokens, expected);
    EXPECT_EQ(TextNormalizer::normalize("Ёлка, ёжик! ЁЖ"), "елка ежик еж");
}

TEST(TextNormalizerTest, TokenizesLatinCaseAndStripsDiacritics) {
    const auto tokens = TextNormalizer::tokenize("Café—naïve, ÉCOLE über");
    const std::vector<std::string> expected = {"cafe", "naive", "ecole", "uber"};
    EXPECT_EQ(tokens, expected);
}

TEST(TextNormalizerTest, FoldsFullwidthAscii) {
    const auto tokens = TextNormalizer::tokenize("ＡＢＣ１２３");
    const std::vector<std::string> expected = {"abc123"};
    EXPECT_EQ(tokens, expected);
}

TEST(TextNormalizerTest, OffsetsMapToOriginalUtf8DisplayBytes) {
    const std::string display = "Привет, мир!";
    const auto tokens = TextNormalizer::analyze(display);
    ASSERT_EQ(tokens.size(), 2U);
    EXPECT_EQ(tokens[0].text, "привет");
    EXPECT_EQ(tokens[0].displayStart, 0U);
    EXPECT_EQ(tokens[0].displayEnd, 12U);
    EXPECT_EQ(display.substr(tokens[0].displayStart, tokens[0].displayEnd - tokens[0].displayStart),
              "Привет");

    EXPECT_EQ(tokens[1].text, "мир");
    EXPECT_EQ(tokens[1].displayStart, 14U);
    EXPECT_EQ(tokens[1].displayEnd, 20U);
    EXPECT_EQ(display.substr(tokens[1].displayStart, tokens[1].displayEnd - tokens[1].displayStart),
              "мир");
}

TEST(TextNormalizerTest, CombiningMarkExtendsDisplaySpan) {
    const std::string display = "e\xCC\x81 x";
    const auto tokens = TextNormalizer::analyze(display);
    ASSERT_EQ(tokens.size(), 2U);
    EXPECT_EQ(tokens[0].text, "e");
    EXPECT_EQ(tokens[0].displayStart, 0U);
    EXPECT_EQ(tokens[0].displayEnd, 3U);
    EXPECT_EQ(tokens[1].text, "x");
    EXPECT_EQ(tokens[1].displayStart, 4U);
    EXPECT_EQ(tokens[1].displayEnd, 5U);
}

TEST(TextNormalizerTest, HyphensAndNumbersSplitConsistently) {
    const auto tokens = TextNormalizer::tokenize("well-known 123-45");
    const std::vector<std::string> expected = {"well", "known", "123", "45"};
    EXPECT_EQ(tokens, expected);
}

TEST(TextNormalizerTest, ContentHashIsStableAndSensitive) {
    const std::string first = TextNormalizer::contentHash("hello");
    const std::string second = TextNormalizer::contentHash("hello");
    const std::string other = TextNormalizer::contentHash("hellO");
    EXPECT_EQ(first, second);
    EXPECT_EQ(first.size(), 16U);
    EXPECT_NE(first, other);
}

TEST(TextNormalizerTest, NormalizeWordAndIsBlank) {
    EXPECT_EQ(TextNormalizer::normalizeWord("Ёлка!"), "елка");
    EXPECT_TRUE(TextNormalizer::isBlank(""));
    EXPECT_TRUE(TextNormalizer::isBlank(" \t\r\n"));
    EXPECT_FALSE(TextNormalizer::isBlank("Привет"));
    EXPECT_FALSE(TextNormalizer::isBlank(" \xEF\xBB\xBF"));
}
