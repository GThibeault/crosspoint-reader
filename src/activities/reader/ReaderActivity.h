#pragma once

#include <atomic>
#include <memory>
#include <string>

#include "EndOfBookOptions.h"
#include "PagedReaderActivity.h"

// Book lifecycle and navigation shared by EPUB, TXT and XTC.
class ReaderActivity : public PagedReaderActivity {
 protected:
  std::string bookPath;
  explicit ReaderActivity(const char* name, GfxRenderer& renderer, MappedInputManager& mappedInput,
                          std::string bookPath, bool allowFastInitialRefresh);
  virtual bool loadBook() = 0;
  virtual std::string getBookTitle() const = 0;
  virtual std::string getBookAuthor() const { return ""; }
  virtual std::string getBookThumbBmpPath() const { return ""; }
  virtual bool isAtEndOfBook() const = 0;
  virtual void onReturnFromEndOfBook() {}
  virtual void renderBook() = 0;
  virtual void applyInitialOrientation();
  virtual void onEndOfBookRendered() {}
  void disableFastInitialRefresh();

 public:
  static std::unique_ptr<ReaderActivity> create(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                                std::string path, bool allowFastInitialRefresh);
  void onEnter() override;
  void onExit() override;
  void render(RenderLock&& lock) override;

 private:
  std::unique_ptr<EndOfBookOptions> endOfBookOptions;
  std::atomic<bool> endOfBookOptionsReady{false};

  bool acceptsBackSwipe() const override { return false; }
  void onBackButton() override { leaveBook(false); }
  void onLongBackButton() override { leaveBook(true); }
  void leaveBook(bool longPress);
  bool handleContentMenu() override;
  bool interceptPageTurn(bool prev, bool next) override;
  void clearEndOfBookOptionsIfNeeded();
};
