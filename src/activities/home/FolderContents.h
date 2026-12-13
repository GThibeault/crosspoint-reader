#pragma once

#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "activities/ListHierarchy.h"

// Only the current directory is resident. Parent navigation reconstructs
// the previous selection from the path instead of retaining a stack of rows.
class FolderContents final : public ListHierarchy {
 public:
  enum class Mode { Books, PickFirmware };

  FolderContents(std::string path, Mode filter) : mode(filter), basepath(path.empty() ? "/" : std::move(path)) {}

  int openInitial();
  void openChild(const std::string& entry);
  std::optional<int> openParent() override;
  bool openRoot() override;
  void reload();
  void clear();

  const std::string& path() const { return basepath; }
  const std::vector<std::string>& entries() const { return files; }
  std::string fullPath(const std::string& entry) const;
  bool removeDirFile(const std::string& fullPath);

  const Mode mode;

 private:
  int openContainingFolder(bool directory);

  std::string basepath;
  std::vector<std::string> files;
  std::unique_ptr<char[]> fileNameBuffer;
};
