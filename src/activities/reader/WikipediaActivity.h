#pragma once

#include <I18n.h>

#include <atomic>
#include <string>

#include "PagedReaderActivity.h"
#include "components/themes/BaseTheme.h"
#include "util/HtmlArticlePages.h"

class WikipediaActivity final : public PagedReaderActivity {
 public:
  WikipediaActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, const char* headword)
      : PagedReaderActivity("Wikipedia", renderer, mappedInput), title(headword) {}

  void onEnter() override;
  void onExit() override;
  void render(RenderLock&&) override;
  bool preventAutoSleep() override { return state == State::Downloading; }

 private:
  enum class State { Connecting, Downloading, Reading, Error };
  void connect();
  void connected(bool success);
  bool download(StrId& error);
  void returnToBook();
  void onBackButton() override { returnToBook(); }
  bool updateReaderState() override;
  bool onReaderConfirm() override { return openDictionaryWordSelect(); }
  ReaderText textForLookup(int x, int y) override;
  void presentWordSelector(std::unique_ptr<DictionaryWordSelectActivity> selector) override;
  bool pageTurn(bool forward) override { return skipPages(forward ? 1 : -1); }
  bool skipPages(int amount) override;
  void showMessage(const char* message);
  void renderPage();

  std::string title;
  std::string pendingTitle;
  HtmlArticlePages article;
  std::atomic<State> state{State::Connecting};
  StrId errorMessage = StrId::STR_WIKI_UNAVAILABLE;
  std::atomic<unsigned> downloadedKB{0};
  bool cancelled = false;
  bool goHome = false;
  bool returningToBook = false;
  int currentPage = 0;
  Rect pageBounds;
};
