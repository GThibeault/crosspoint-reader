#include "FolderContents.h"

#include <FsHelpers.h>
#include <HalStorage.h>
#include <Logging.h>
#include <Memory.h>

#include <cstring>
#include <string_view>

#include "CrossPointSettings.h"
#include "util/BookCacheUtils.h"

namespace {
constexpr size_t NAME_BUFFER_SIZE = 500;
}  // namespace

int FolderContents::openInitial() {
  // Directory scans and recursive deletes share one buffer across the screen lifetime.
  fileNameBuffer = makeUniqueNoThrow<char[]>(NAME_BUFFER_SIZE);
  if (!fileNameBuffer) {
    LOG_ERR("FileBrowser", "OOM: name buffer");
    return 0;
  }
  while (basepath.size() > 1 && basepath.back() == '/') basepath.pop_back();
  auto root = Storage.open(basepath.c_str());
  if (!root) {
    basepath = "/";
  } else if (!root.isDirectory()) {
    return openContainingFolder(false);
  }
  reload();
  return 0;
}

void FolderContents::clear() {
  files.clear();
  fileNameBuffer.reset();
}

std::string FolderContents::fullPath(const std::string& entry) const {
  std::string path;
  path.reserve(basepath.size() + 1 + entry.size());
  path += basepath;
  if (path.back() != '/') path += '/';
  path += entry;
  return path;
}

void FolderContents::openChild(const std::string& entry) {
  if (basepath.back() != '/') basepath += '/';
  basepath.append(entry, 0, entry.size() - 1);  // drop the directory marker
  reload();
}

std::optional<int> FolderContents::openParent() {
  if (basepath == "/") return std::nullopt;
  return openContainingFolder(true);
}

bool FolderContents::openRoot() {
  if (mode != Mode::Books || basepath == "/") return false;
  basepath = "/";
  reload();
  return true;
}

int FolderContents::openContainingFolder(const bool directory) {
  // Keep the original FAT name intact until the parent rows have been loaded.
  const std::string childPath = std::move(basepath);
  basepath = FsHelpers::extractFolderPath(childPath);
  reload();
  const auto name = std::string_view(childPath).substr(childPath.find_last_of('/') + 1);
  for (size_t i = 0; i < files.size(); ++i) {
    std::string_view entry = files[i];
    if ((entry.back() == '/') != directory) continue;
    if (directory) entry.remove_suffix(1);
    if (entry == name) return static_cast<int>(i);
  }
  return 0;
}

void FolderContents::reload() {
  files.clear();

  auto root = Storage.open(basepath.c_str());
  if (!root || !root.isDirectory()) {
    LOG_ERR("FileBrowser", "Cannot open folder: %s", basepath.c_str());
    return;
  }

  root.rewindDirectory();

  if (!fileNameBuffer) {
    LOG_ERR("FileBrowser", "fileNameBuffer not allocated");
    return;
  }

  files.reserve(16);  // Reuse the directory's capacity on subsequent scans.
  for (auto file = root.openNextFile(); file; file = root.openNextFile()) {
    if (!file.getName(fileNameBuffer.get(), NAME_BUFFER_SIZE)) continue;
    const bool isDirectory = file.isDirectory();
    if ((!SETTINGS.showHiddenFiles && fileNameBuffer[0] == '.') ||
        strcmp(fileNameBuffer.get(), "System Volume Information") == 0) {
      continue;
    }

    if (isDirectory) {
      files.emplace_back(std::string(fileNameBuffer.get()) + "/");
    } else {
      std::string_view filename{fileNameBuffer.get()};
      if (mode == Mode::PickFirmware) {
        // Firmware picker: only show .bin files.
        if (FsHelpers::checkFileExtension(filename, ".bin")) {
          files.emplace_back(filename);
        }
      } else if (FsHelpers::hasEpubExtension(filename) || FsHelpers::hasXtcExtension(filename) ||
                 FsHelpers::hasTxtExtension(filename) || FsHelpers::hasMarkdownExtension(filename) ||
                 FsHelpers::hasBmpExtension(filename) || FsHelpers::hasPngExtension(filename)) {
        files.emplace_back(filename);
      }
    }
  }
  FsHelpers::sortFileList(files);
}

// To avoid traversing directories twice (once for cache clearing, once for deletion),
// we do both in one pass here, instead of using Storage.removeDir
bool FolderContents::removeDirFile(const std::string& fullPath) {
  auto file = Storage.open(fullPath.c_str());
  if (!file) {
    LOG_ERR("FileBrowser", "Failed to open for metadata clearing: %s", fullPath.c_str());
    return false;
  }

  if (!file.isDirectory()) {
    file.close();
    clearBookCache(fullPath);
    return Storage.remove(fullPath.c_str());
  }
  file.close();

  if (!fileNameBuffer) {
    LOG_ERR("FileBrowser", "fileNameBuffer not allocated");
    return false;
  }

  // Stack of (dirPath, postOrder): postOrder=true means rmdir this path after children are processed.
  std::vector<std::pair<std::string, bool>> stack;
  stack.reserve(16);
  stack.push_back({fullPath, false});

  while (!stack.empty()) {
    auto [currentPath, postOrder] = std::move(stack.back());
    stack.pop_back();

    if (postOrder) {
      if (!Storage.rmdir(currentPath.c_str())) {
        LOG_ERR("FileBrowser", "Failed to rmdir: %s", currentPath.c_str());
        return false;
      }
      continue;
    }

    auto dir = Storage.open(currentPath.c_str());
    if (!dir) {
      LOG_ERR("FileBrowser", "Failed to open dir: %s", currentPath.c_str());
      return false;
    }
    if (!dir.isDirectory()) {
      LOG_ERR("FileBrowser", "Not a directory: %s", currentPath.c_str());
      return false;
    }

    // Push this dir for post-order rmdir (after all children are processed).
    stack.push_back({currentPath, true});

    dir.rewindDirectory();
    for (auto entry = dir.openNextFile(); entry; entry = dir.openNextFile()) {
      entry.getName(fileNameBuffer.get(), NAME_BUFFER_SIZE);
      if (strcmp(fileNameBuffer.get(), ".") == 0 || strcmp(fileNameBuffer.get(), "..") == 0) {
        continue;
      }
      std::string entryPath = currentPath;
      if (entryPath.back() != '/') {
        entryPath += "/";
      }
      entryPath += fileNameBuffer.get();

      const bool isDir = entry.isDirectory();
      entry.close();

      if (isDir) {
        stack.push_back({std::move(entryPath), false});
      } else {
        clearBookCache(entryPath);
        if (!Storage.remove(entryPath.c_str())) {
          LOG_ERR("FileBrowser", "Failed to remove file: %s", entryPath.c_str());
          return false;
        }
      }
    }
  }

  return true;
}
