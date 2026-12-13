#pragma once

#include <Epub/Page.h>
#include <I18n.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "ReaderActivity.h"
#include "util/Dictionary.h"

// Paged viewer for one dictionary definition. HTML definitions are laid out
// through the EPUB chapter parser into styled Pages; anything else (plain
// text, or HTML too damaged to parse) is word-wrapped once on entry and each
// page renders spans of the original string, so no per-line copies are held.
class DictionaryDefinitionActivity final : public ReaderActivity {
 public:
  explicit DictionaryDefinitionActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, Dictionary& dict,
                                        Dictionary::Matches&& matches, std::string&& definition, bool htmlDefinition)
      : ReaderActivity("DictionaryDefinition", renderer, mappedInput, "", false, true),
        dict(dict),
        matches(std::move(matches)),
        definition(std::move(definition)),
        htmlDefinition(htmlDefinition) {}

  static StrId lookupMessage(Dictionary::LookupResult result);
  void onEnter() override;
  void onExit() override;

 private:
  // One wrapped display line: a byte span of `definition`. Wrapping keeps
  // lines under the screen width, so uint16_t length is ample.
  struct Line {
    uint32_t start;
    uint16_t len;
  };

  // Usable body-text area between the header and the button hints.
  struct BodyArea {
    int x;
    int y;
    int width;
    int height;
  };

  BodyArea bodyArea() const;
  int subtitleHeight() const;
  void openMatchPicker();
  void openWikipedia();
  void openMatch(int index);
  void prepareDefinition();
  void showError(StrId message);
  bool findWordAt(int x, int y, const char*& word, uint32_t& terminatorOffset) const;
  bool openLookupAt(int x, int y);
  bool layoutHtmlPages();
  void wrapText();
  int measureSpan(int fontId, const char* text, size_t len) const;
  void drawBody(int fontId, int x, int startY) const;
  bool loadBook() override { return true; }
  std::string getBookTitle() const override { return matches[currentMatch].headword.get(); }
  bool pageTurn(bool isForward) override;
  bool skipPages(int amount) override;
  bool isAtEndOfBook() const override { return false; }
  bool updateReaderState() override;
  bool frontButtonsTurnPages() const override;
  bool performReaderAction(ReaderAction action, int x, int y) override;
  void renderBook() override;

  Dictionary& dict;
  const Dictionary::Matches matches;
  std::string definition;
  bool htmlDefinition;
  int currentMatch = 0;
  const char* errorMessage = nullptr;
  unsigned long errorTime = 0;
  // Styled path: reader-identical Pages laid out from the HTML definition.
  // Empty means the plain-text span path below is active.
  std::vector<std::unique_ptr<Page>> pages;
  std::vector<Line> lines;
  int currentPage = 0;
  int totalPages = 1;
  int linesPerPage = 1;
};
