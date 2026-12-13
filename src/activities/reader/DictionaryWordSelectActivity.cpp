#include "DictionaryWordSelectActivity.h"

#include <FontCacheManager.h>
#include <GfxRenderer.h>
#include <Memory.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <algorithm>
#include <cctype>
#include <climits>
#include <cstdlib>
#include <cstring>

#include "CrossPointSettings.h"
#include "DictionaryDefinitionActivity.h"
#include "activities/UiListActivity.h"
#include "components/UITheme.h"

namespace {

namespace fui = freeink::ui;

constexpr unsigned long POPUP_DURATION_MS = 1500;
constexpr unsigned long WORD_REPEAT_START_MS = 500;
constexpr unsigned long WORD_REPEAT_INTERVAL_MS = 500;
constexpr size_t MAX_PHRASE_BYTES = 224;

StrId lookupMessage(const Dictionary::LookupResult result) {
  switch (result) {
    case Dictionary::LookupResult::LowMemory:
      return StrId::STR_DICT_LOW_MEMORY;
    case Dictionary::LookupResult::Decompress:
      return StrId::STR_DICT_DECOMPRESS_ERROR;
    case Dictionary::LookupResult::ReadError:
      return StrId::STR_DICT_READ_FAILED;
    default:
      return StrId::STR_DICT_NOT_FOUND;
  }
}

std::unique_ptr<DictionaryDefinitionActivity> loadDefinition(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                                             Dictionary& dict, const Dictionary::Match& match,
                                                             StrId& message) {
  std::string definition;
  bool isHtml = false;
  const auto result = dict.readMatch(match, definition, isHtml);
  if (result != Dictionary::LookupResult::Found) {
    message = lookupMessage(result);
    return nullptr;
  }
  auto activity = makeUniqueNoThrow<DictionaryDefinitionActivity>(renderer, mappedInput, match.headword.get(),
                                                                  std::move(definition), isHtml);
  if (!activity) {
    LOG_ERR("DICT", "OOM: dictionary definition activity");
    message = StrId::STR_DICT_LOW_MEMORY;
  }
  return activity;
}

class DictionaryMatchesActivity final : public UiListActivity {
 public:
  DictionaryMatchesActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, Dictionary& dict,
                            Dictionary::Matches&& matches, std::unique_ptr<fui::ListItem[]>&& rows)
      : UiListActivity("DictionaryMatches", renderer, mappedInput),
        dict(dict),
        matches(std::move(matches)),
        rows(std::move(rows)) {}

  void onEnter() override {
    RenderLock lock(*this);
    for (size_t i = 0; i < matches.size(); ++i) {
      rows[i].label = matches[i].headword.get();
      rows[i].subtitle = dict.sourceName(matches[i]);
      rows[i].actionValue = static_cast<int16_t>(i);
    }
    UiListActivity::onEnter();
  }

  void render(RenderLock&& lock) override {
    if (showPopup) {
      GUI.drawPopup(renderer, I18N.get(popupMessage));
      return;
    }
    UiListActivity::render(std::move(lock));
  }

 private:
  int listCount() const override { return static_cast<int>(matches.size()); }
  const char* headerTitle() const override { return tr(STR_DICT_MATCHES); }

  void buildScreen(UiScreen& screen) override {
    auto& theme = UITheme::getInstance();
    const auto& metrics = theme.getMetrics();
    const Rect safe = theme.getScreenSafeArea(renderer, true, false);
    screen.setContentMarginFromScreen(fui::Insets{
        static_cast<int16_t>(safe.y + metrics.topPadding + metrics.headerHeight),
        static_cast<int16_t>(renderer.getScreenWidth() - (safe.x + safe.width)),
        static_cast<int16_t>(renderer.getScreenHeight() - (safe.y + safe.height)), static_cast<int16_t>(safe.x)});
    screen.spacer(static_cast<int16_t>(metrics.verticalSpacing));
    fui::ListProps props;
    props.items = rows.get();
    props.count = static_cast<uint16_t>(matches.size());
    props.action = ACTION_ROW;
    props.inputMask = fui::InputTouch;
    syncListViewport(screen, props, true);
    screen.list(props);
  }

  void activateIndex(const int index) override {
    app.clearTapFlash();
    {
      RenderLock lock(*this);
      popupMessage = StrId::STR_DICT_LOOKING_UP;
      showPopup = true;
    }
    requestUpdateAndWait();
    StrId error = StrId::STR_DICT_ERROR;
    auto activity = loadDefinition(renderer, mappedInput, dict, matches[index], error);
    {
      RenderLock lock(*this);
      if (activity) {
        showPopup = false;
      } else {
        popupMessage = error;
        popupTime = millis();
      }
    }
    if (activity) {
      startActivityForResult(std::move(activity), {});
    } else {
      requestUpdate();
    }
  }

  bool handleCustomInput() override {
    if (!showPopup) return false;
    if (millis() - popupTime >= POPUP_DURATION_MS) {
      RenderLock lock(*this);
      showPopup = false;
      requestUpdate();
    }
    return true;
  }

  Dictionary& dict;
  const Dictionary::Matches matches;
  const std::unique_ptr<fui::ListItem[]> rows;
  StrId popupMessage = StrId::STR_DICT_LOOKING_UP;
  unsigned long popupTime = 0;
  bool showPopup = false;
};

// A token is selectable when it has an ASCII alphanumeric or a non-ASCII
// codepoint outside U+2000-U+206F (dashes, bullets and other General
// Punctuation that appear as standalone tokens are not words).
bool isSelectableToken(const char* text) {
  for (const uint8_t* p = reinterpret_cast<const uint8_t*>(text); *p != 0; p++) {
    if (*p < 0x80) {
      if (std::isalnum(*p)) return true;
    } else if (*p == 0xE2 && (p[1] == 0x80 || p[1] == 0x81)) {
      if (p[2] == 0) break;  // truncated sequence: skipping would step past the NUL
      p += 2;                // skip the 3-byte General Punctuation codepoint
    } else {
      return true;
    }
  }
  return false;
}

void indexBuildYield(void*) { vTaskDelay(1); }

}  // namespace

void DictionaryWordSelectActivity::onEnter() {
  Activity::onEnter();
  if (directWord) {
    performLookup();
    return;
  }

  RenderLock lock(*this);
  fontId = SETTINGS.getReaderFontId();
  lineHeight = renderer.getLineHeight(fontId);
  extractWords();

  if (isDirectLookup()) {
    selected = wordAt(initialTouchX, initialTouchY);
    if (selected < 0) {
      finish();
      return;
    }
    touchAnchor = selected;
    trackingTouch = true;
    requestUpdate();
    return;
  }

  // No null check: a failed allocation just disables the differential
  // fast path (drawHighlightWithSnapshot skips the read), keeping the
  // full-repaint path as the fallback.
  snapshot = makeUniqueNoThrow<uint8_t[]>(SNAPSHOT_CAPACITY);
  // Start on the middle row's word nearest mid-screen instead of top-left:
  // any word on the page is then at most half a page of moves away.
  selected = closestInRow(rowCount / 2, renderer.getScreenWidth() / 2);
  if (selected < 0) selected = adjacentWord(1);
  if (selected < 0) words.clear();
  requestUpdate();
}

void DictionaryWordSelectActivity::extractWords() {
  words.clear();
  words.reserve(128);
  rowCount = 0;

  // Single walk: collect the selectable words while accumulating their text
  // and styles (~2KB transient string, freed on return). Widths are measured
  // afterwards: merging the page's codepoints into the SD font's persistent
  // advance table first keeps getTextAdvanceX on the in-RAM path instead of
  // loading glyphs from SD one overflow slot at a time.
  std::string pageText;
  pageText.reserve(2048);
  uint8_t styleMask = 0;

  for (const auto& element : page->elements) {
    if (element->getTag() != TAG_PageLine) continue;
    const auto* line = static_cast<const PageLine*>(element.get());
    const auto& block = line->getBlock();
    if (!block || !block->valid()) continue;

    const size_t firstInRow = words.size();
    const int ascender = renderer.getFontAscenderSize(fontId);
    const int rubyShift = block->getRubyShift(ascender);
    for (uint16_t i = 0; i < block->wordCount(); i++) {
      const char* text = block->wordText(i);
      if (*text == '\0') continue;

      WordBox box;
      box.x = static_cast<int16_t>(line->xPos + block->wordXpos(i) + marginLeft);
      box.y = static_cast<int16_t>(line->yPos + marginTop + rubyShift);
      box.style = block->wordStyle(i);
      box.width = 0;  // measured below, once the advance table is ready
      box.row = rowCount;
      box.text = text;
      box.selectable = isSelectableToken(text);
      words.push_back(box);

      pageText.append(text);
      pageText.push_back(' ');
      styleMask |= static_cast<uint8_t>(1u << (static_cast<uint8_t>(box.style) & 0x03));
    }
    // Punctuation-only rows stay in the phrase when they lie between its endpoints.
    if (words.size() != firstInRow) rowCount++;
  }

  if (styleMask == 0) styleMask = 0x01;  // REGULAR
  renderer.ensureSdCardFontReady(fontId, pageText.c_str(), styleMask);
  spaceWidth = renderer.getTextAdvanceX(fontId, " ", EpdFontFamily::REGULAR);
  for (auto& word : words) {
    word.width = static_cast<int16_t>(renderer.getTextAdvanceX(fontId, word.text, word.style));
  }
}

int DictionaryWordSelectActivity::wordAt(const int x, const int y, const bool dragging) const {
  constexpr int SLOP = 4;
  int best = -1;
  int bestRowDistance = INT_MAX;
  int bestWordDistance = INT_MAX;
  for (int i = 0; i < static_cast<int>(words.size()); i++) {
    const WordBox& word = words[i];
    if (!word.selectable || y < word.y - SLOP || y >= word.y + lineHeight + SLOP) continue;

    const int dx = std::max({word.x - x, x - word.x - word.width, 0});
    if (!dragging && dx > SLOP) continue;

    const int dy = std::abs(y - word.y - lineHeight / 2);
    if (dy < bestRowDistance || (dy == bestRowDistance && dx < bestWordDistance)) {
      best = i;
      bestRowDistance = dy;
      bestWordDistance = dx;
    }
  }
  return best;
}

int DictionaryWordSelectActivity::adjacentWord(const int direction) const {
  for (int i = selected + direction; i >= 0 && i < static_cast<int>(words.size()); i += direction) {
    if (words[i].selectable) return i;
  }
  return -1;
}

// Index of the word in `row` whose horizontal center is closest to centerX;
// -1 when the row has no words.
int DictionaryWordSelectActivity::closestInRow(const uint16_t row, const int centerX) const {
  int best = -1;
  int bestDistance = INT_MAX;
  for (int i = 0; i < static_cast<int>(words.size()); i++) {
    if (words[i].row != row || !words[i].selectable) continue;
    const int distance = std::abs(words[i].x + words[i].width / 2 - centerX);
    if (distance < bestDistance) {
      bestDistance = distance;
      best = i;
    }
  }
  return best;
}

void DictionaryWordSelectActivity::moveVertical(const int direction) {
  const WordBox& current = words[selected];
  for (int row = current.row + direction; row >= 0 && row < rowCount; row += direction) {
    const int best = closestInRow(static_cast<uint16_t>(row), current.x + current.width / 2);
    if (best >= 0) {
      RenderLock lock(*this);
      selected = best;
      touchAnchor = -1;
      requestUpdate();
      return;
    }
  }
}

bool DictionaryWordSelectActivity::buildPhrase(char* phrase, const size_t capacity, const bool removeLineHyphens,
                                               bool& hasLineHyphen) const {
  const int end = selected.load();
  const int first = std::min(touchAnchor, end);
  const int last = std::max(touchAnchor, end);
  size_t used = 0;
  hasLineHyphen = false;
  for (int i = first; i <= last; ++i) {
    const WordBox& word = words[i];
    if (i > first) {
      const WordBox& previous = words[i - 1];
      const int gap = std::max(word.x - previous.x - previous.width, previous.x - word.x - word.width);
      const bool wrapped = word.row != previous.row;
      if (wrapped && phrase[used - 1] == '-') {
        hasLineHyphen = true;
        if (removeLineHyphens) --used;
      } else if (wrapped || gap > spaceWidth / 2) {
        if (used + 1 >= capacity) return false;
        phrase[used++] = ' ';
      }
    }
    const size_t len = strlen(word.text);
    if (used + len >= capacity) return false;
    memcpy(phrase + used, word.text, len);
    used += len;
  }
  phrase[used] = '\0';
  return true;
}

void DictionaryWordSelectActivity::performLookup() {
  char phrase[MAX_PHRASE_BYTES];
  bool hasLineHyphen = false;
  const char* lookupWord = directWord;
  if (!lookupWord) {
    if (selected < 0 || selected >= static_cast<int>(words.size())) return;
    lookupWord = words[selected].text;
    if (touchAnchor >= 0 && touchAnchor != selected) {
      if (!buildPhrase(phrase, sizeof(phrase), false, hasLineHyphen)) {
        RenderLock lock(*this);
        popup = Popup::Error;
        popupMsg = StrId::STR_DICT_SELECTION_TOO_LONG;
        popupTime = millis();
        requestUpdate();
        return;
      }
      lookupWord = phrase;
    }
  }

  if (!dictOpenAttempted) {
    dictOpenAttempted = true;
    dictOpenOk = dict.open(SETTINGS.dictionaryName);
    // needsIndex() opens and validates the .qidx sidecar, so ask it once per
    // open rather than once per word: the answer only changes when we build
    // the sidecar ourselves, which is handled below.
    dictNeedsIndex = dictOpenOk && dict.needsIndex();
  }
  {
    RenderLock lock(*this);
    popup = Popup::Busy;
    popupMsg = dictNeedsIndex ? StrId::STR_DICT_INDEXING : StrId::STR_DICT_LOOKING_UP;
  }
  requestUpdateAndWait();  // paint the page + busy popup before blocking on SD

  bool ok = dictOpenOk;
  Dictionary::IndexResult indexResult = Dictionary::IndexResult::Ok;
  if (ok && dictNeedsIndex) {
    ok = dict.buildIndex(&indexBuildYield, nullptr, &indexResult);
    dictNeedsIndex = !ok;  // a successful build leaves the sidecar fresh; a failed one retries
  }

  Dictionary::Matches matches;
  auto result = Dictionary::LookupResult::NotFound;
  if (ok) {
    result = dict.findMatches(lookupWord, matches);
    if (result == Dictionary::LookupResult::NotFound && hasLineHyphen &&
        buildPhrase(phrase, sizeof(phrase), true, hasLineHyphen)) {
      result = dict.findMatches(phrase, matches);
    }
  }

  Popup failure = Popup::Error;
  StrId error = StrId::STR_DICT_LOW_MEMORY;
  if (result == Dictionary::LookupResult::Found) {
    if (isDirectLookup()) {
      RenderLock lock(*this);
      page.reset();
      std::vector<WordBox>().swap(words);
    }
    std::unique_ptr<Activity> destination;
    if (matches.size() == 1) {
      destination = loadDefinition(renderer, mappedInput, dict, matches[0], error);
    } else {
      auto rows = makeUniqueNoThrow<fui::ListItem[]>(matches.size());
      if (rows) {
        destination = makeUniqueNoThrow<DictionaryMatchesActivity>(renderer, mappedInput, dict, std::move(matches),
                                                                   std::move(rows));
      }
      if (!destination) LOG_ERR("DICT", "OOM: dictionary matches activity");
    }
    if (destination) {
      {
        RenderLock lock(*this);
        popup = Popup::None;
      }
      startActivityForResult(std::move(destination), [this](const ActivityResult&) {
        if (isDirectLookup()) finish();
      });
      return;
    }
  } else if (!ok) {
    // An index build allocates a scan buffer, so it fails the same way lookups
    // do on a fragmented heap — name that rather than a generic error.
    switch (indexResult) {
      case Dictionary::IndexResult::LowMemory:
        error = StrId::STR_DICT_LOW_MEMORY;
        break;
      case Dictionary::IndexResult::ReadError:
        error = StrId::STR_DICT_READ_FAILED;
        break;
      case Dictionary::IndexResult::Ok:
      default:
        error = StrId::STR_DICT_ERROR;
        break;
    }
  } else {
    if (result == Dictionary::LookupResult::NotFound) failure = Popup::NotFound;
    error = lookupMessage(result);
  }
  RenderLock lock(*this);
  popup = failure;
  popupMsg = error;
  popupTime = millis();
  requestUpdate();
}

bool DictionaryWordSelectActivity::handleTouch() {
  int x, y;
  if (trackingTouch) {
    if (mappedInput.isScreenTouchHeld(x, y)) {
      const int hit = wordAt(x, y, true);
      if (hit >= 0 && hit != selected) {
        // Keep sampling touch while the render task is refreshing the panel.
        selected = hit;
        requestUpdate();
      }
      return true;
    }
    trackingTouch = false;
    if (mappedInput.wasScreenTouchReleased()) {
      performLookup();
    } else if (isDirectLookup()) {
      finish();
    } else {
      RenderLock lock(*this);
      touchAnchor = -1;
      requestUpdate();
    }
    return true;
  }

  if (!mappedInput.wasScreenContactStarted(x, y)) return false;
  const int hit = wordAt(x, y);
  if (hit < 0) return false;

  mappedInput.captureScreenTouch();
  RenderLock lock(*this);
  trackingTouch = true;
  selected = touchAnchor = hit;
  requestUpdate();
  return true;
}

void DictionaryWordSelectActivity::loop() {
  if (popup == Popup::NotFound || popup == Popup::Error) {
    if (millis() - popupTime >= POPUP_DURATION_MS) {
      if (isDirectLookup()) {
        finish();
        return;
      }
      RenderLock lock(*this);
      popup = Popup::None;
      requestUpdate();
    }
    return;
  }

  if (mappedInput.wasReleased(MappedInputManager::Button::Back)) {
    finish();
    return;
  }
  if (words.empty() || handleTouch()) return;

  if (mappedInput.wasReleased(MappedInputManager::Button::Confirm)) {
    performLookup();
    return;
  }

  const unsigned long now = millis();
  const bool repeat =
      mappedInput.getHeldTime() >= WORD_REPEAT_START_MS && now - lastHorizontalMoveTime >= WORD_REPEAT_INTERVAL_MS;
  const bool moveLeft = mappedInput.wasPressed(MappedInputManager::Button::ScreenLeft) ||
                        (repeat && mappedInput.isPressed(MappedInputManager::Button::ScreenLeft));
  const bool moveRight = mappedInput.wasPressed(MappedInputManager::Button::ScreenRight) ||
                         (repeat && mappedInput.isPressed(MappedInputManager::Button::ScreenRight));
  if (moveLeft || moveRight) {
    const int next = adjacentWord(moveLeft ? -1 : 1);
    if (next >= 0) {
      RenderLock lock(*this);
      selected = next;
      touchAnchor = -1;
      lastHorizontalMoveTime = now;
      requestUpdate();
    }
  } else if (mappedInput.wasPressed(MappedInputManager::Button::ScreenUp)) {
    moveVertical(-1);
  } else if (mappedInput.wasPressed(MappedInputManager::Button::ScreenDown)) {
    moveVertical(1);
  }
}

// Saves the pixels under the word's highlight box, then draws the
// highlight over them. Returns false when the pixels could not be saved
// (no buffer / oversize box) — the highlight is drawn regardless, but the
// next cursor move must do a full repaint.
bool DictionaryWordSelectActivity::drawHighlightWithSnapshot(const int wordIndex) {
  const WordBox& word = words[wordIndex];
  int hx = word.x - 2;
  int hy = word.y - 2;
  int hw = word.width + 4;
  int hh = lineHeight + 4;
  // Clamp to the panel so save, draw and restore all use the same box.
  if (hx < 0) {
    hw += hx;
    hx = 0;
  }
  if (hy < 0) {
    hh += hy;
    hy = 0;
  }

  bool saved = false;
  if (snapshot && hw > 0 && hh > 0) {
    saved = renderer.readFramebufferRegion(hx, hy, hw, hh, snapshot.get(), SNAPSHOT_CAPACITY) > 0;
  }
  snapshotX = static_cast<int16_t>(hx);
  snapshotY = static_cast<int16_t>(hy);
  snapshotW = static_cast<int16_t>(hw);
  snapshotH = static_cast<int16_t>(hh);
  snapshotIdx = saved ? wordIndex : -1;

  renderer.fillRect(hx, hy, hw, hh, true);
  renderer.drawText(fontId, word.x, word.y, word.text, false, word.style);
  return saved;
}

// Front-button bar (Back/Confirm/Left/Right). Drawn last on every repaint
// path, including the differential highlight-only path, so it always ends
// up as the top layer even when a highlighted word's box falls under a
// hint's screen area. No side-button hints: the full-bleed reader page has no
// spare gutter for them, so a hint box there would hide text.
void DictionaryWordSelectActivity::drawHints() const {
  // No selectable word on this page: Confirm and navigation are all no-ops
  // (guarded by words.empty() in loop()/performLookup), so only Back does
  // anything and only Back is hinted.
  if (words.empty()) {
    const auto labels = mappedInput.mapLabels(tr(STR_BACK), "", "", "");
    GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
    return;
  }
  const auto labels = mappedInput.mapDirectionalLabels(tr(STR_BACK), tr(STR_LOOKUP), tr(STR_DIR_LEFT),
                                                       tr(STR_DIR_RIGHT), tr(STR_DIR_UP), tr(STR_DIR_DOWN));
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}

void DictionaryWordSelectActivity::render(RenderLock&&) {
  if (!page) {
    if (popup != Popup::None) {
      GUI.drawPopup(renderer, I18N.get(popupMsg));
    }
    return;
  }

  const int end = selected.load();
  const bool hasRange = touchAnchor >= 0 && touchAnchor != end;
  // Differential fast path: only the highlight moved and the framebuffer
  // still holds a clean page (no popup or sub-activity since the last full
  // repaint). Restore the pixels under the old highlight, draw the new one,
  // and push — skipping the two-pass page render entirely.
  if (!hasRange && popup == Popup::None && snapshotIdx >= 0 && !words.empty() && end != snapshotIdx) {
    renderer.writeFramebufferRegion(snapshotX, snapshotY, snapshotW, snapshotH, snapshot.get());
    // The full path's PrewarmScope cleared the glyph cache on exit; batch-load
    // just the highlighted word's glyphs before drawing them white-on-black.
    renderer.getFontCacheManager()->prewarmCache(
        fontId, words[end].text, static_cast<uint8_t>(1u << (static_cast<uint8_t>(words[end].style) & 0x03)));
    if (drawHighlightWithSnapshot(end)) {
      if (!isDirectLookup()) drawHints();
      renderer.displayBuffer(HalDisplay::FAST_REFRESH);
      return;
    }
    // Snapshot failed (oversize box) — fall through to a full repaint.
  }

  renderer.clearScreen();

  // Same prewarm-scan-then-render pass the reader uses, so SD-card fonts hit
  // the in-RAM glyph cache during the real draw.
  auto* fcm = renderer.getFontCacheManager();
  auto scope = fcm->createPrewarmScope();
  page->render(renderer, fontId, marginLeft, marginTop);
  scope.endScanAndPrewarm();
  page->render(renderer, fontId, marginLeft, marginTop);

  if (hasRange) {
    snapshotIdx = -1;
    const int first = std::min(touchAnchor, end);
    const int last = std::max(touchAnchor, end);
    for (int i = first; i <= last; ++i) {
      const WordBox& word = words[i];
      renderer.fillRect(word.x, word.y + lineHeight, word.width, 2);
    }
  } else if (!words.empty()) {
    drawHighlightWithSnapshot(end);
  }

  if (!isDirectLookup()) drawHints();

  if (popup != Popup::None) {
    // The popup overdraws the page, so the snapshot no longer matches the
    // framebuffer — force the next render onto the full-repaint path.
    snapshotIdx = -1;
    // drawPopup overlays the framebuffer and refreshes the display itself.
    // I18N.get directly: tr() only accepts literal key names.
    GUI.drawPopup(renderer, I18N.get(popupMsg));
    return;
  }
  renderer.displayBuffer(HalDisplay::FAST_REFRESH);
}
