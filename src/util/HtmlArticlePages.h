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
  static void removeFiles();

  // Stage a replacement independently of the visible article.
  void suspendLayout();
  const char* downloadPath() const;
  void finishDownload(bool success);
  bool needsLayout(int page) const { return count == 0 || (suspended && page >= count); }
  bool begin(GfxRenderer& renderer, int width, int height);
  std::unique_ptr<Page> load(int page);
  void clear();

  int pageCount() const { return count; }
  bool complete() const { return !parser && !suspended; }

 private:
  void save(const Page& page);
  void close();

  // ChapterHtmlSlimParser borrows the path until finishParse/abortParse.
  static constexpr char HTML_PATH[] = "/.crosspoint/article.xhtml.tmp";
  static constexpr char NEXT_PATH[] = "/.crosspoint/article.next.tmp";
  std::string path = HTML_PATH;
  bool suspended = false;
  std::unique_ptr<ChapterHtmlSlimParser> parser;
  HalFile pages;
  HalFile offsets;
  int requested = 0;
  std::unique_ptr<Page> ready;
  int count = 0;
  bool failed = false;
};
