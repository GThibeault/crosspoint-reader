#pragma once

#include <Epub/Page.h>

#include <memory>
#include <string_view>

// Text available for a lookup. SD readers load a single page on demand.
// A stacked definition can lend its existing page or a plain-text span
// because it stays alive until the selector closes.
struct ReaderText {
  std::unique_ptr<Page> owned{};
  const Page* borrowed = nullptr;
  int left = 0;
  int top = 0;
  std::string_view word{};
  // The suspended definition owns the source name throughout selection.
  std::string_view dictionary{};

  const Page* page() const { return owned ? owned.get() : borrowed; }
};
