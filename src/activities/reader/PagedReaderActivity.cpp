#include "PagedReaderActivity.h"

#include <HalTiltSensor.h>
#include <Memory.h>

#include "CrossPointSettings.h"
#include "DictionaryWordSelectActivity.h"
#include "ReaderUtils.h"

bool PagedReaderActivity::openDictionaryWordSelect(const int x, const int y) {
  RenderLock lock(*this);
  auto text = textForLookup(x, y);
  if (!text.page() && text.word.empty()) return false;
  automaticPageTurnActive = false;
  pendingManualTurn = 0;
  // The selector owns the text source across frames. No word boxes or
  // extra pages are retained by a reader outside a selection.
  auto selector = makeUniqueNoThrow<DictionaryWordSelectActivity>(renderer, mappedInput, std::move(text), x, y);
  if (!selector) {
    LOG_ERR("READER", "OOM: dictionary word selection");
    return true;
  }
  presentWordSelector(std::move(selector));
  return true;
}

void PagedReaderActivity::presentWordSelector(std::unique_ptr<DictionaryWordSelectActivity> selector) {
  activityManager.pushActivity(std::move(selector));
}

bool PagedReaderActivity::handleMenuHold(const bool homeKey, const unsigned long heldMs) {
  switch (SETTINGS.longPressMenuFunction) {
    case CrossPointSettings::LP_MENU_BOOKMARK:
      return (homeKey || heldMs >= ReaderUtils::BOOKMARK_HOLD_MS) && performReaderAction(ReaderAction::ToggleBookmark);
    case CrossPointSettings::LP_MENU_KOSYNC:
      return (homeKey || heldMs >= ReaderUtils::GO_HOME_MS) && performReaderAction(ReaderAction::Sync);
    case CrossPointSettings::LP_MENU_DICTIONARY:
      if (!homeKey && heldMs < ReaderUtils::BOOKMARK_HOLD_MS) return false;
      // An unavailable dictionary can display a message. Don't also open the menu.
      openDictionaryWordSelect();
      return true;
    case CrossPointSettings::LP_MENU_READER_MENU:
      return homeKey && performReaderAction(ReaderAction::OpenMenu);
    default:
      return false;
  }
}

void PagedReaderActivity::loop() {
  if (updateReaderState()) return;

  const bool touchEnabled = SETTINGS.touchReaderControls && mappedInput.hasTouch();
  int touchX = 0;
  int touchY = 0;
  if (touchEnabled && mappedInput.wasScreenLongPress(touchX, touchY, /*trackDrag=*/true)) {
    openDictionaryWordSelect(touchX, touchY);
    return;
  }
  const bool tapped = touchEnabled && mappedInput.wasScreenTapped(touchX, touchY);
  if (tapped && performReaderAction(ReaderAction::ActivateAtPoint, touchX, touchY)) return;

  const bool touchMenu = ReaderUtils::isTouchMenuGesture(renderer, mappedInput);
  // A swipe from the left edge still turns a book page in swipe mode.
  const bool edgeBack = mappedInput.wasBackGesture();
  const bool backTriggered = edgeBack ? acceptsBackSwipe()
                                      : (mappedInput.wasLongPressed(MappedInputManager::Button::Back, BACK_HOLD_MS) ||
                                         mappedInput.wasReleased(MappedInputManager::Button::Back));
  const bool confirmReleased = mappedInput.wasReleased(MappedInputManager::Button::Confirm);
  const unsigned long heldMs = mappedInput.getHeldTime();

  if (automaticPageTurnActive) {
    if (confirmReleased || backTriggered || touchMenu) {
      automaticPageTurnActive = false;
      requestUpdate();
      return;
    }
    if (!canTurnReaderPage()) {
      requestUpdate();
      return;
    }
    if (RenderLock::peek()) {
      lastPageTurnTime = millis();
      return;
    }
    if ((millis() - lastPageTurnTime) >= pageTurnDuration) {
      pageTurn(true);
      requestUpdate();
      return;
    }
  }

  const bool homeKeyHold = mappedInput.wasHomeKeyHold();
  if ((confirmReleased || homeKeyHold) && handleMenuHold(homeKeyHold, heldMs)) return;
  if (handleContentMenu()) return;
  if (confirmReleased && onReaderConfirm()) return;
  if (touchMenu && performReaderAction(ReaderAction::OpenMenu)) return;
  if (backTriggered) {
    goBack();
    return;
  }
  handlePageTurns(tapped, touchX, heldMs);
}

void PagedReaderActivity::handlePageTurns(const bool tapped, const int touchX, const unsigned long heldMs) {
  const bool powerReleased = mappedInput.wasReleased(MappedInputManager::Button::Power);
  const bool downReleased = mappedInput.wasReleased(MappedInputManager::Button::Down);
  if (SETTINGS.shortPwrBtn == CrossPointSettings::SHORT_PWRBTN::LINKS && powerReleased && !downReleased &&
      performReaderAction(ReaderAction::OpenLinks)) {
    return;
  }

  const auto swipe = mappedInput.hasTouch() && SETTINGS.touchReaderControls == CrossPointSettings::TOUCH_READER_SWIPE
                         ? mappedInput.wasSwipe()
                         : MappedInputManager::SwipeDir::None;
  const int screenWidth = renderer.getScreenWidth();
  const int zoneWidth = screenWidth / 3;
  constexpr unsigned long MIN_MANUAL_TURN_GAP_MS = 200;
  const bool turnGuardActive = RenderLock::peek() || (millis() - lastPageTurnTime) < MIN_MANUAL_TURN_GAP_MS;
  if (pendingManualTurn != 0 && !turnGuardActive) {
    if (!canTurnReaderPage()) {
      pendingManualTurn = 0;
      return;
    }
    const bool forward = pendingManualTurn > 0;
    pendingManualTurn = 0;
    if (pageTurn(forward)) requestUpdate();
    return;
  }

  const bool usePress = SETTINGS.longPressButtonBehavior == SETTINGS.OFF;
  const bool tiltNext = SETTINGS.tiltPageTurn && halTiltSensor.wasTiltedForward();
  const bool tiltPrev = SETTINGS.tiltPageTurn && halTiltSensor.wasTiltedBack();
  const bool swapFront = mappedInput.isNavDirectionSwapped();
  const auto prevButton = swapFront ? MappedInputManager::Button::Right : MappedInputManager::Button::Left;
  const auto nextButton = swapFront ? MappedInputManager::Button::Left : MappedInputManager::Button::Right;
  const auto pageButtonTriggered = [&](const MappedInputManager::Button button) {
    if (usePress) return mappedInput.wasPressed(button);
    return mappedInput.wasLongPressed(button, ReaderUtils::SKIP_HOLD_MS) || mappedInput.wasReleased(button);
  };
  const bool useFrontButtons = frontButtonsTurnPages();
  bool prevTriggered = tiltPrev || pageButtonTriggered(MappedInputManager::Button::PageBack) ||
                       (useFrontButtons && pageButtonTriggered(prevButton));
  const bool powerTurn = SETTINGS.shortPwrBtn == CrossPointSettings::SHORT_PWRBTN::PAGE_TURN && powerReleased;
  bool nextTriggered = tiltNext || pageButtonTriggered(MappedInputManager::Button::PageForward) || powerTurn ||
                       (useFrontButtons && pageButtonTriggered(nextButton));
  const bool fromTilt = tiltPrev || tiltNext;
  unsigned long pageHeldMs = heldMs;

  if (swipe == MappedInputManager::SwipeDir::Left) {
    nextTriggered = true;
    pageHeldMs = 0;
  } else if (swipe == MappedInputManager::SwipeDir::Right) {
    prevTriggered = true;
    pageHeldMs = 0;
  } else if (tapped && SETTINGS.touchReaderControls != CrossPointSettings::TOUCH_READER_SWIPE) {
    const bool inverted = SETTINGS.touchReaderControls == CrossPointSettings::TOUCH_READER_INVERTED_TAP;
    if (touchX < zoneWidth) {
      prevTriggered = !inverted;
      nextTriggered = inverted;
    } else if (touchX >= screenWidth - zoneWidth) {
      prevTriggered = inverted;
      nextTriggered = !inverted;
    }
  }
  if (!prevTriggered && !nextTriggered) return;
  if (interceptPageTurn(prevTriggered, nextTriggered)) return;

  if (powerReleased && downReleased) return;

  const bool longPress = !fromTilt && pageHeldMs >= ReaderUtils::SKIP_HOLD_MS;
  if (longPress && SETTINGS.longPressButtonBehavior == SETTINGS.CHAPTER_SKIP) {
    if (skipPages((nextTriggered ? 1 : -1) * longPressSkipAmount())) requestUpdate();
    return;
  }
  if (longPress && SETTINGS.longPressButtonBehavior == SETTINGS.ORIENTATION_CHANGE) {
    const uint8_t newOrientation =
        nextTriggered ? (SETTINGS.orientation - 1 + SETTINGS.ORIENTATION_COUNT) % SETTINGS.ORIENTATION_COUNT
                      : (SETTINGS.orientation + 1) % SETTINGS.ORIENTATION_COUNT;
    if (applyReaderOrientation(newOrientation)) {
      requestUpdate();
      return;
    }
  }
  if (!canTurnReaderPage()) {
    requestUpdate();
    return;
  }
  if (turnGuardActive) {
    pendingManualTurn = prevTriggered ? -1 : 1;
    return;
  }

  if (pageTurn(!prevTriggered)) requestUpdate();
}

bool PagedReaderActivity::handleForcedRefresh() {
  {
    RenderLock lock(*this);
    pagesUntilFullRefresh = 1;
    forcedRefreshPending = true;
  }
  requestUpdate();
  return true;
}
