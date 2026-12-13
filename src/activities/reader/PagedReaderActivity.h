#pragma once

#include "ReaderText.h"
#include "activities/Activity.h"

class DictionaryWordSelectActivity;

// Shared input and action dispatch for paged content. Book persistence,
// layout and rendering belong to the concrete reader.
class PagedReaderActivity : public Activity {
 protected:
  using Activity::Activity;
  int pagesUntilFullRefresh = 0;
  bool forcedRefreshPending = false;
  unsigned long lastPageTurnTime = 0;
  unsigned long pageTurnDuration = 0;
  int8_t pendingManualTurn = 0;
  bool automaticPageTurnActive = false;

  enum class ReaderAction { ActivateAtPoint, ToggleBookmark, Sync, OpenMenu, OpenLinks };
  virtual bool performReaderAction(ReaderAction action, int x = -1, int y = -1) { return false; }
  virtual bool updateReaderState() { return false; }
  virtual bool handleContentMenu() { return false; }
  virtual bool interceptPageTurn(bool prev, bool next) { return false; }
  virtual bool acceptsBackSwipe() const { return true; }
  virtual bool onReaderConfirm() { return performReaderAction(ReaderAction::OpenMenu); }

  // Called under the render lock. Negative coordinates request button selection.
  virtual ReaderText textForLookup(int x, int y) { return {}; }
  bool openDictionaryWordSelect(int x = -1, int y = -1);
  virtual void presentWordSelector(std::unique_ptr<DictionaryWordSelectActivity> selector);

  virtual bool pageTurn(bool isForward) = 0;
  virtual bool skipPages(int amount) { return pageTurn(amount > 0); }
  virtual bool frontButtonsTurnPages() const { return true; }
  virtual bool canTurnReaderPage() const { return true; }
  virtual int longPressSkipAmount() const { return 10; }
  virtual bool applyReaderOrientation(uint8_t orientation) { return false; }

 public:
  void loop() final;
  bool isReaderActivity() const final { return true; }
  bool handleForcedRefresh() final;

 private:
  bool handleMenuHold(bool homeKey, unsigned long heldMs);
  void handlePageTurns(bool tapped, int touchX, unsigned long heldMs);
};
