#pragma once

#include <I18n.h>

#include <atomic>
#include <string>

#include "activities/Activity.h"
#include "components/themes/BaseTheme.h"
#include "util/HtmlArticlePages.h"

class WikipediaActivity final : public Activity {
 public:
  WikipediaActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, const char* headword)
      : Activity("Wikipedia", renderer, mappedInput), title(headword) {}

  void onEnter() override;
  void loop() override;
  void onExit() override;
  void render(RenderLock&&) override;
  bool isReaderActivity() const override { return true; }
  bool preventAutoSleep() override { return state == State::Downloading; }
  bool handleHomeGesture() override;
  bool handleForcedRefresh() override;

 private:
  enum class State { Connecting, Downloading, Reading, Error };
  void connected(bool success);
  bool download(StrId& error);
  void returnToBook();
  void openLookup(int touchX, int touchY);
  void showMessage(const char* message);
  void renderPage();

  const std::string title;
  HtmlArticlePages article;
  std::atomic<State> state{State::Connecting};
  StrId errorMessage = StrId::STR_WIKI_UNAVAILABLE;
  std::atomic<unsigned> downloadedKB{0};
  bool cancelled = false;
  bool goHome = false;
  bool returningToBook = false;
  int currentPage = 0;
  int pagesUntilFullRefresh = 0;
  Rect pageBounds;
};
