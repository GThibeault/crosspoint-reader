#include <gtest/gtest.h>

#include <algorithm>
#include <string>

#include "HtmlArticle.h"
#include "UrlUtils.h"

namespace {
bool writeString(void* ctx, const char* data, size_t n) {
  static_cast<std::string*>(ctx)->append(data, n);
  return true;
}

bool feed(HtmlArticle& article, std::string_view input) {
  return article.feed(reinterpret_cast<const uint8_t*>(input.data()), input.size());
}

std::string convert(std::string_view input, size_t chunk = 1) {
  std::string output;
  HtmlArticle article(writeString, &output);
  while (!input.empty()) {
    const auto n = std::min(input.size(), chunk);
    if (!feed(article, input.substr(0, n))) return {};
    input.remove_prefix(n);
  }
  return article.finish() ? output : std::string{};
}

TEST(HtmlArticle, BlockAndInlineStylesSurviveEveryChunkSize) {
  const std::string html =
      "<!DOCTYPE html><html><head><title>ignore</title></head><BODY><section><H3> Heading </H3>"
      "<p>A <strong>bold</strong>, <em>café</em> &amp; a <a href='x > y'>link</a>.<br>Next</p>"
      "<ul><li><p>First</p></li><li>Second</li></ul></section></BODY></html>";
  for (size_t i = 1; i <= html.size(); ++i) {
    ASSERT_EQ(convert(html, i),
              "<html><body><h2>Heading</h2><p>A <b>bold</b>, <i>café</i> &amp; a link.</p>"
              "<p>Next</p><li>First</li><li>Second</li></body></html>")
        << i;
  }
}

TEST(HtmlArticle, SuppressesWikiFurnitureAndUnboundedAttributes) {
  const std::string html =
      "<body><style>.x { content: '<'; }</style><!-- <p>ignore > me</p> -->"
      "<table class='infobox'><tr><td><table>inner</table>hidden</td></tr></table>"
      "<div class='shortdescription'>hidden</div>"
      "<p data-mw='" +
      std::string(65536, 'x') +
      " > <'>Body"
      "<sup class='mw-ref reference'><a>[1]</a></sup> text.</p>"
      "<ol class='mw-references references'><li>cite</li></ol>"
      "<script>if (a < 3) b++;</script><figure>ignored</figure><nav>menu</nav>"
      "<p>End</p></body>";
  EXPECT_EQ(convert(html, 37), "<html><body><p>Body text.</p><p>End</p></body></html>");
}

TEST(HtmlArticle, EmitsOnlySafeMarkup) {
  EXPECT_EQ(convert("<body><p>2 < 3 & 4 &bogus; &lt;i&gt; &#x2014; &#X41; &#0; &mdash;</p></body>"),
            "<html><body><p>2 &lt; 3 &amp; 4 &amp;bogus; &lt;i&gt; &#x2014; &#x41; &amp;#0; —</p></body></html>");
  EXPECT_EQ(convert("<body><b><em>both</b></em><img src=x></body>"),
            "<html><body><p><b><i>both</i></b></p></body></html>");
}

TEST(HtmlArticle, RejectsEmptyOrTruncatedResponsesAndShortWrites) {
  EXPECT_TRUE(convert("error").empty());
  EXPECT_TRUE(convert("<body><p>partial").empty());
  EXPECT_TRUE(convert("<body><script>hidden</script></body>").empty());
  HtmlArticle full([](void*, const char*, size_t) { return false; }, nullptr);
  EXPECT_FALSE(feed(full, "<body>" + std::string(1000, 'a')));
  EXPECT_FALSE(full.finish());
  EXPECT_TRUE(full.writeFailed());
  HtmlArticle last([](void*, const char*, size_t) { return false; }, nullptr);
  EXPECT_TRUE(feed(last, "<body>ok</body>"));
  EXPECT_FALSE(last.finish());
  EXPECT_TRUE(last.writeFailed());
}

TEST(HtmlArticle, LongParagraphsKeepStylesAndUtf8AtSplits) {
  std::string word;
  for (size_t i = 0; i < 2048; ++i) word += "雪";
  auto xhtml = convert("<body><b>" + word + "</b></body>", 17);
  const std::string split = "</b></p><p><b>";
  auto pos = xhtml.find(split);
  ASSERT_NE(pos, std::string::npos);
  while (pos != std::string::npos) {
    ASSERT_EQ((pos - std::string_view("<html><body><p><b>").size()) % 3, 0u);
    xhtml.erase(pos, split.size());
    pos = xhtml.find(split);
  }
  EXPECT_EQ(xhtml, "<html><body><p><b>" + word + "</b></p></body></html>");
}

TEST(HtmlArticle, MultiMegabyteArticleUsesBoundedWrites) {
  static_assert(sizeof(HtmlArticle) <= 1024);
  size_t written = 0;
  HtmlArticle article(
      [](void* ctx, const char*, size_t n) {
        *static_cast<size_t*>(ctx) += n;
        return n <= 512;
      },
      &written);
  constexpr std::string_view PARA = "<p>A paragraph with <b>styled</b> text.</p>";
  ASSERT_TRUE(feed(article, "<body>"));
  for (int i = 0; i < 60000; ++i) ASSERT_TRUE(feed(article, PARA));
  ASSERT_TRUE(feed(article, "</body>"));
  ASSERT_TRUE(article.finish());
  EXPECT_EQ(written, 60000 * PARA.size() + std::string_view("<html><body></body></html>").size());
}

TEST(HtmlArticle, PreservesTitleCaseAndEscapesPathSeparators) {
  EXPECT_EQ(UrlUtils::wikipediaArticleUrl("AC/DC 100%?#+ Å"),
            "https://en.wikipedia.org/w/rest.php/v1/page/AC%2FDC_100%25%3F%23%2B_%C3%85/html");
  EXPECT_NE(UrlUtils::wikipediaArticleUrl("US"), UrlUtils::wikipediaArticleUrl("Us"));
  EXPECT_NE(UrlUtils::wikipediaArticleUrl("..").find("/%2E%2E/"), std::string::npos);
}
}  // namespace
