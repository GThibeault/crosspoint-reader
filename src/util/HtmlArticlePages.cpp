#include "HtmlArticlePages.h"

#include <GfxRenderer.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>

#include "CrossPointSettings.h"

namespace {
constexpr char PAGES_PATH[] = "/.crosspoint/article.pages.tmp";
constexpr char OFFSETS_PATH[] = "/.crosspoint/article.offsets.tmp";
}  // namespace

void HtmlArticlePages::removeFiles() {
  for (const char* file : {HTML_PATH, NEXT_PATH, PAGES_PATH, OFFSETS_PATH}) {
    if (Storage.exists(file) && !Storage.remove(file)) LOG_ERR("ARTICLE", "Cannot remove %s", file);
  }
}

void HtmlArticlePages::suspendLayout() {
  // Release the parser for TLS. Cached pages remain seekable on a miss.
  // Only a turn beyond the cached range needs to rebuild the layout.
  if (!parser) return;
  parser.reset();
  suspended = true;
}

const char* HtmlArticlePages::downloadPath() const { return count && path == HTML_PATH ? NEXT_PATH : HTML_PATH; }

void HtmlArticlePages::finishDownload(const bool success) {
  const char* target = downloadPath();
  if (success && path == target) return;
  const char* discard = success ? path.c_str() : target;
  if (Storage.exists(discard) && !Storage.remove(discard)) LOG_ERR("ARTICLE", "Cannot remove %s", discard);
  if (success) {
    close();
    path = target;
  }
}

void HtmlArticlePages::close() {
  ready.reset();
  parser.reset();
  if (pages) pages.close();
  if (offsets) offsets.close();
  count = 0;
  suspended = false;
  failed = false;
}

void HtmlArticlePages::clear() {
  close();
  removeFiles();
}

bool HtmlArticlePages::begin(GfxRenderer& renderer, const int width, const int height) {
  close();
  if (width <= 0 || height <= 0 || ESP.getFreeHeap() < 40 * 1024 || ESP.getMaxAllocHeap() < 20 * 1024) {
    LOG_ERR("ARTICLE", "Cannot start layout (%dx%d, %u free, %u max block)", width, height, ESP.getFreeHeap(),
            ESP.getMaxAllocHeap());
    return false;
  }
  pages = Storage.open(PAGES_PATH, O_RDWR | O_CREAT | O_TRUNC);
  offsets = Storage.open(OFFSETS_PATH, O_RDWR | O_CREAT | O_TRUNC);
  if (!pages || !offsets) {
    LOG_ERR("ARTICLE", "Cannot open temporary page cache");
    return false;
  }
  // The parser owns the in-flight block and must survive between turns.
  // The input contains no images, links, CSS, or anchor IDs.
  parser = makeUniqueNoThrow<ChapterHtmlSlimParser>(
      nullptr, path, renderer, SETTINGS.getReaderFontId(), SETTINGS.getReaderLineCompression(),
      SETTINGS.extraParagraphSpacing, SETTINGS.paragraphAlignment, width, height, SETTINGS.hyphenationEnabled,
      SETTINGS.focusReadingEnabled,
      [this](std::unique_ptr<Page> page, uint16_t, uint16_t, uint32_t) {
        if (!page || page->elements.empty() || failed) return;
        const int index = count;
        save(*page);
        // A step can emit several pages. Reuse just the one about to be
        // painted instead of reading and allocating it again from SD.
        if (index == requested) ready = std::move(page);
      },
      false, "", "", /*imageRendering=*/2);
  if (!parser) {
    LOG_ERR("ARTICLE", "OOM: chapter parser");
    return false;
  }
  return parser->beginParse();
}

void HtmlArticlePages::save(const Page& page) {
  const uint32_t offset = pages.position();
  if (!page.serialize(pages) || offsets.write(&offset, sizeof(offset)) != sizeof(offset)) {
    LOG_ERR("ARTICLE", "Cannot write page %d", count);
    failed = true;
    return;
  }
  ++count;
}

std::unique_ptr<Page> HtmlArticlePages::load(const int page) {
  // Read only as far as the requested page. Both file cursors can be
  // anywhere after a backward turn, so append from the high-water mark.
  if (parser && count <= page) {
    requested = page;
    if (!pages.seek(pages.size()) || !offsets.seek(offsets.size())) {
      LOG_ERR("ARTICLE", "Cannot append pages");
      return nullptr;
    }
    while (parser && count <= page) {
      if (ESP.getFreeHeap() < 24 * 1024) {
        LOG_ERR("ARTICLE", "Low heap during layout (%u free)", ESP.getFreeHeap());
        return nullptr;
      }
      const auto status = parser->parseStep();
      if (status == ChapterHtmlSlimParser::ParseStatus::Error || failed) return nullptr;
      if (status == ChapterHtmlSlimParser::ParseStatus::Done) {
        if (!parser->finishParse() || failed) return nullptr;
        parser.reset();
      }
      vTaskDelay(1);
    }
    if (ready) return std::move(ready);
  }
  if (count == 0 || page < 0) {
    LOG_ERR("ARTICLE", "No readable page");
    return nullptr;
  }
  const int index = std::min(page, count - 1);
  uint32_t offset = 0;
  if (!offsets.seek(index * sizeof(offset)) || offsets.read(&offset, sizeof(offset)) != sizeof(offset) ||
      offset >= pages.size() || !pages.seek(offset)) {
    LOG_ERR("ARTICLE", "Cannot locate page %d", index);
    return nullptr;
  }
  return Page::deserialize(pages);
}
