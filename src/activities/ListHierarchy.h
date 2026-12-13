#pragma once

#include <optional>

// A list provider loads one level at a time. The selection identifies
// the child we just left, even if the parent's ordering has changed.
class ListHierarchy {
 public:
  virtual std::optional<int> openParent() = 0;  // no value at the top level
  virtual bool openRoot() = 0;                  // true when the list changed

 protected:
  ~ListHierarchy() = default;  // owned by the screen
};
