#pragma once

#include <Epub/Page.h>
#include <Epub/parsers/ChapterHtmlSlimParser.h>
#include <HalStorage.h>

#include <memory>
#include <string>

// One temporary article session. Pages and their offsets live on SD so
// random access to visited pages costs no reparse or growing RAM index.
class HtmlArticlePages {
 public:
  static constexpr char HTML_PATH[] = "/.crosspoint/article.xhtml.tmp";
  static void removeFiles();

  bool begin(GfxRenderer& renderer, int width, int height);
  std::unique_ptr<Page> load(int page);
  void clear();

  int pageCount() const { return count; }
  bool complete() const { return !parser; }

 private:
  void save(const Page& page);
  void close();

  // ChapterHtmlSlimParser borrows the path until finishParse/abortParse.
  const std::string path = HTML_PATH;
  std::unique_ptr<ChapterHtmlSlimParser> parser;
  HalFile pages;
  HalFile offsets;
  int requested = 0;
  std::unique_ptr<Page> ready;
  int count = 0;
  bool failed = false;
};
