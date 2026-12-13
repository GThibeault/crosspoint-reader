#pragma once

#include <I18n.h>

#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include "ReaderText.h"
#include "activities/Activity.h"
#include "util/Dictionary.h"

// Word selection over the current reader page. Touch can extend the selection
// across several words before looking up the range on release.
class DictionaryWordSelectActivity final : public Activity {
 public:
  explicit DictionaryWordSelectActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, ReaderText text,
                                        int initialTouchX = -1, int initialTouchY = -1)
      : Activity("DictionaryWordSelect", renderer, mappedInput),
        source(std::move(text)),
        initialTouchX(initialTouchX),
        initialTouchY(initialTouchY),
        directLookup(!source.word.empty() || (initialTouchX >= 0 && initialTouchY >= 0)) {}

  // The parent stays on the stack and handles the selection after we close.
  void returnSelectionTo(std::string& text) { selectionOutput = &text; }
  void onEnter() override;
  void loop() override;
  void render(RenderLock&&) override;

 private:
  // The token points into the source page's TextBlock arena.
  struct WordBox {
    int16_t x;
    int16_t y;
    int16_t width;
    uint16_t row;
    const char* text;
    EpdFontFamily::Style style;
    bool selectable;
  };

  enum class Popup : uint8_t { None, Busy, NotFound, Error };

  void extractWords();
  int closestInRow(uint16_t row, int centerX) const;
  int wordAt(int x, int y, bool dragging = false) const;
  int adjacentWord(int direction) const;
  void moveVertical(int direction);
  bool handleTouch();
  bool buildPhrase(char* phrase, size_t capacity, bool removeLineHyphens, bool& hasLineHyphen) const;
  void performLookup();
  bool drawHighlightWithSnapshot(int wordIndex);
  void drawHints() const;

  ReaderText source;
  const int initialTouchX;
  const int initialTouchY;
  const bool directLookup;
  std::string* selectionOutput = nullptr;
  int fontId = 0;
  int lineHeight = 0;
  int spaceWidth = 0;

  std::vector<WordBox> words;
  std::atomic<int> selected{0};
  int touchAnchor = -1;
  bool trackingTouch = false;
  uint16_t rowCount = 0;
  unsigned long lastHorizontalMoveTime = 0;

  Dictionary dict;
  bool dictOpenAttempted = false;
  bool dictOpenOk = false;
  bool dictNeedsIndex = false;

  Popup popup = Popup::None;
  StrId popupMsg = StrId::STR_DICT_NOT_FOUND;
  unsigned long popupTime = 0;

  // Differential highlight repaint: the pixels under the current highlight
  // box, so a cursor move restores them and repaints only the two affected
  // boxes instead of re-running the full two-pass page render (which also
  // reloads every SD-font glyph on the page). snapshotIdx is the word whose
  // under-pixels are saved; -1 means the framebuffer no longer holds a clean
  // page (popup drawn, sub-activity shown) and the next render must be full.
  static constexpr size_t SNAPSHOT_CAPACITY = 4096;
  std::unique_ptr<uint8_t[]> snapshot;
  int16_t snapshotX = 0;
  int16_t snapshotY = 0;
  int16_t snapshotW = 0;
  int16_t snapshotH = 0;
  int snapshotIdx = -1;
};
