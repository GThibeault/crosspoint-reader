#include "WikipediaActivity.h"

#include <Epub/hyphenation/Hyphenator.h>
#include <FontCacheManager.h>
#include <HalPowerManager.h>
#include <Logging.h>
#include <Memory.h>
#include <WiFi.h>

#include <algorithm>
#include <cstdio>
#include <functional>

#include "CrossPointSettings.h"
#include "CrossPointState.h"
#include "DictionaryWordSelectActivity.h"
#include "ReaderUtils.h"
#include "SilentRestart.h"
#include "activities/network/WifiSelectionActivity.h"
#include "components/UITheme.h"
#include "fontIds.h"
#include "network/HttpDownloader.h"
#include "util/HtmlArticle.h"
#include "util/UrlUtils.h"

namespace {
constexpr char USER_AGENT[] =
    "CrossPointReader/" CROSSPOINT_VERSION " (https://github.com/GThibeault/crosspoint-reader)";
constexpr size_t MAX_DOWNLOAD = 32 * 1024 * 1024;
constexpr unsigned long PROGRESS_INTERVAL_MS = 2000;
}  // namespace

void WikipediaActivity::onEnter() {
  Activity::onEnter();
  if (auto* fonts = renderer.getFontCacheManager()) fonts->releaseSdFontCaches();
  if (WiFi.status() == WL_CONNECTED) {
    connected(true);
    return;
  }
  auto wifi = makeUniqueNoThrow<WifiSelectionActivity>(renderer, mappedInput);
  if (!wifi) {
    LOG_ERR("WIKI", "OOM: Wi-Fi selection");
    errorMessage = StrId::STR_MEMORY_ERROR;
    state = State::Error;
    requestUpdate();
    return;
  }
  startActivityForResult(std::move(wifi), [this](const ActivityResult& result) { connected(!result.isCancelled); });
}

void WikipediaActivity::connected(bool success) {
  if (success) {
    {
      RenderLock lock(*this);
      state = State::Downloading;
    }
    requestUpdateAndWait();
    HalPowerManager::Lock powerLock;
    success = download(errorMessage);
  } else {
    cancelled = true;
  }
  // Release the radio and TLS working set before constructing the layout parser.
  WiFi.mode(WIFI_OFF);
  {
    RenderLock lock(*this);
    if (success) {
      Hyphenator::setPreferredLanguage("en");
    } else {
      article.clear();
    }
    ReaderUtils::applyOrientation(renderer, SETTINGS.orientation);
    if (auto* fonts = renderer.getFontCacheManager()) fonts->releaseSdFontCaches();
    state = success ? State::Reading : State::Error;
  }
  if (goHome) {
    onGoHome();
  } else if (cancelled) {
    returnToBook();
  } else {
    requestUpdate();
  }
}

bool WikipediaActivity::download(StrId& error) {
  HalFile file = Storage.open(HtmlArticlePages::HTML_PATH, O_WRONLY | O_CREAT | O_TRUNC);
  if (!file) {
    LOG_ERR("WIKI", "Cannot create temporary article");
    error = StrId::STR_WIKI_STORAGE;
    return false;
  }
  // One fixed parser and sector-sized writer for the transfer. Neither
  // belongs on the network call stack or needs to survive into layout.
  auto html = makeUniqueNoThrow<HtmlArticle>(
      [](void* ctx, const char* data, size_t n) { return static_cast<HalFile*>(ctx)->write(data, n) == n; }, &file);
  if (!html) {
    LOG_ERR("WIKI", "OOM: HTML converter");
    error = StrId::STR_MEMORY_ERROR;
    return false;
  }
  const auto url = UrlUtils::wikipediaArticleUrl(title);
  LOG_DBG("WIKI", "Before HTTPS: %u free, %u max block", ESP.getFreeHeap(), ESP.getMaxAllocHeap());
  if (ESP.getFreeHeap() < HttpDownloader::MIN_TLS_FREE_HEAP ||
      ESP.getMaxAllocHeap() < HttpDownloader::MIN_TLS_MAX_ALLOC) {
    LOG_ERR("WIKI", "Low heap for download (%u free, %u max block)", ESP.getFreeHeap(), ESP.getMaxAllocHeap());
    error = StrId::STR_MEMORY_ERROR;
    return false;
  }

  size_t bytes = 0;
  unsigned long lastPaint = millis();
  auto lastInput = lastPaint;
  const auto consume = [&](const uint8_t* data, size_t len) {
    const auto now = millis();
    if (now - lastInput >= 30) {
      lastInput = now;
      mappedInput.update();
      goHome = mappedInput.wasHomeGesture();
      cancelled = goHome || mappedInput.wasBackGesture() || mappedInput.wasReleased(MappedInputManager::Button::Back);
      if (cancelled) return false;
      vTaskDelay(1);
    }
    if (len > MAX_DOWNLOAD - bytes) {
      LOG_ERR("WIKI", "Article exceeds download limit");
      return false;
    }
    bytes += len;
    if (!html->feed(data, len)) return false;
    if (now - lastPaint >= PROGRESS_INTERVAL_MS) {
      lastPaint = now;
      downloadedKB.store(bytes / 1024);
      requestUpdate(true);
    }
    return true;
  };
  if (!HttpDownloader::fetchVerified(url, USER_AGENT, std::cref(consume)) || !html->finish()) {
    if (html->writeFailed()) error = StrId::STR_WIKI_STORAGE;
    LOG_ERR("WIKI", "Article transfer stopped after %zu bytes", bytes);
    return false;
  }
  LOG_DBG("WIKI", "Downloaded %zu bytes, XHTML %zu bytes, heap %u", bytes, html->size(), ESP.getFreeHeap());
  return true;
}

void WikipediaActivity::returnToBook() {
  returningToBook = true;
  activityManager.goToReader(APP_STATE.openEpubPath);
}

void WikipediaActivity::onExit() {
  Activity::onExit();
  article.clear();
  if (auto* fonts = renderer.getFontCacheManager()) fonts->releaseSdFontCaches();
  if (WiFi.getMode() != WIFI_MODE_NULL) WiFi.mode(WIFI_OFF);
  renderer.setOrientation(GfxRenderer::Orientation::Portrait);
  if (returningToBook) silentRestartToReader();
}

bool WikipediaActivity::handleHomeGesture() {
  if (SETTINGS.shortHomePress != CrossPointSettings::SHORT_HOME_PRESS::HOME_BACK) return false;
  returnToBook();
  return true;
}

bool WikipediaActivity::handleForcedRefresh() {
  RenderLock lock(*this);
  pagesUntilFullRefresh = 1;
  requestUpdate();
  return true;
}

void WikipediaActivity::openLookup(const int touchX, const int touchY) {
  RenderLock lock(*this);
  if (state != State::Reading || currentPage >= article.pageCount()) return;
  if (touchX >= 0 && (touchX < pageBounds.x || touchX >= pageBounds.x + pageBounds.width || touchY < pageBounds.y ||
                      touchY >= pageBounds.y + pageBounds.height)) {
    return;
  }

  // The selector owns just this cached page. The article and its layout
  // cursor stay on the activity stack while the dictionary is open.
  auto page = article.load(currentPage);
  if (!page) {
    LOG_ERR("WIKI", "Cannot read page %d for lookup", currentPage);
    return;
  }
  auto selector = makeUniqueNoThrow<DictionaryWordSelectActivity>(renderer, mappedInput, std::move(page), pageBounds.x,
                                                                  pageBounds.y, touchX, touchY);
  if (!selector) {
    LOG_ERR("WIKI", "OOM: dictionary word selection");
    return;
  }
  activityManager.pushActivity(std::move(selector));
}

void WikipediaActivity::loop() {
  if (mappedInput.wasBackGesture() || mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    returnToBook();
    return;
  }
  if (state == State::Error) {
    int x, y;
    if (mappedInput.wasReleased(MappedInputManager::Button::Confirm) || mappedInput.wasScreenTapped(x, y)) {
      returnToBook();
    }
    return;
  }
  if (state != State::Reading) return;
  int touchX = -1;
  int touchY = -1;
  if ((SETTINGS.touchReaderControls && mappedInput.hasTouch() &&
       mappedInput.wasScreenLongPress(touchX, touchY, /*trackDrag=*/true)) ||
      mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    openLookup(touchX, touchY);
    return;
  }
  const auto buttons = ReaderUtils::detectPageTurn(mappedInput);
  const auto touch = ReaderUtils::detectTouchPageTurn(renderer, mappedInput);
  const bool prev = buttons.prev || touch.prev;
  if (!prev && !buttons.next && !touch.next) return;
  RenderLock lock(*this);
  const bool skip = SETTINGS.longPressButtonBehavior == SETTINGS.CHAPTER_SKIP && !buttons.fromTilt &&
                    (touch.prev || touch.next ? touch.heldMs : mappedInput.getHeldTime()) >= ReaderUtils::SKIP_HOLD_MS;
  const int amount = skip ? 10 : 1;
  const int target = std::max(0, currentPage + (prev ? -amount : amount));
  if (state != State::Reading || target == currentPage ||
      (!prev && article.complete() && currentPage + 1 == article.pageCount()))
    return;
  currentPage = target;
  requestUpdate();
}

void WikipediaActivity::showMessage(const char* message) {
  renderer.clearScreen();
  const auto safe = UITheme::getInstance().getScreenSafeArea(renderer, true);
  const auto& metrics = UITheme::getInstance().getMetrics();
  GUI.drawHeader(renderer, Rect(safe.x, safe.y + metrics.topPadding, safe.width, metrics.headerHeight), tr(STR_WIKI));
  UITheme::drawCenteredWrappedText(renderer, safe, UI_12_FONT_ID, message, 3);
  const auto hints = mappedInput.mapLabels(state == State::Downloading ? tr(STR_CANCEL) : tr(STR_BACK), "", "", "");
  GUI.drawButtonHints(renderer, hints.btn1, hints.btn2, hints.btn3, hints.btn4);
  renderer.displayBuffer(HalDisplay::FAST_REFRESH);
}

void WikipediaActivity::render(RenderLock&&) {
  if (state == State::Connecting) return;
  if (state == State::Downloading) {
    char message[96];
    snprintf(message, sizeof(message), tr(STR_WIKI_DOWNLOAD), downloadedKB.load());
    showMessage(message);
    return;
  }
  if (state == State::Reading) {
    renderPage();
    if (state == State::Error) article.clear();
  }
  if (state == State::Error) {
    showMessage(I18N.get(errorMessage));
  }
}

void WikipediaActivity::renderPage() {
  auto& theme = UITheme::getInstance();
  const auto& metrics = theme.getMetrics();
  const Rect safe = theme.getScreenSafeArea(renderer, true);
  int top, right, bottom, left;
  renderer.getOrientedViewableTRBL(&top, &right, &bottom, &left);
  const int inset = std::max<int>(metrics.contentSidePadding, SETTINGS.screenMargin);
  const int x = safe.x + left + inset;
  const int y = safe.y + top + metrics.topPadding + metrics.headerHeight;
  const int width = safe.width - left - right - 2 * inset;
  const int height = safe.y + safe.height - bottom - metrics.verticalSpacing - y;
  if (pageBounds.width != width || pageBounds.height != height) {
    if (!article.begin(renderer, width, height)) {
      errorMessage = StrId::STR_PAGE_LOAD_ERROR;
      state = State::Error;
      return;
    }
  }
  pageBounds = Rect(x, y, width, height);

  auto page = article.load(currentPage);
  if (!page) {
    LOG_ERR("WIKI", "Cannot load page %d", currentPage);
    errorMessage = StrId::STR_PAGE_LOAD_ERROR;
    state = State::Error;
    return;
  }
  currentPage = std::min(currentPage, article.pageCount() - 1);
  renderer.clearScreen();
  char counter[48];
  if (article.complete()) {
    snprintf(counter, sizeof(counter), "%d/%d", currentPage + 1, article.pageCount());
  } else {
    snprintf(counter, sizeof(counter), tr(STR_WIKI_PAGE), static_cast<unsigned>(currentPage + 1));
  }
  GUI.drawSubHeader(renderer, Rect(safe.x, safe.y + top + metrics.topPadding, safe.width, metrics.headerHeight),
                    title.c_str(), counter);
  const int font = SETTINGS.getReaderFontId();
  auto scope = renderer.getFontCacheManager()->createPrewarmScope();
  page->render(renderer, font, x, y);
  scope.endScanAndPrewarm();
  page->render(renderer, font, x, y);
  const bool hasNext = !article.complete() || currentPage + 1 < article.pageCount();
  const auto hints = mappedInput.mapLabels(tr(STR_BACK), tr(STR_LOOKUP), currentPage > 0 ? tr(STR_PREV_PAGE) : "",
                                           hasNext ? tr(STR_NEXT_PAGE) : "");
  GUI.drawButtonHints(renderer, hints.btn1, hints.btn2, hints.btn3, hints.btn4);
  ReaderUtils::displayWithRefreshCycle(renderer, pagesUntilFullRefresh);
}
