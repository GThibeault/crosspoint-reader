#pragma once

#include <string>
#include <vector>

#include "FolderContents.h"
#include "activities/UiListActivity.h"

class FileBrowserActivity final : public UiListActivity {
 public:
  using Mode = FolderContents::Mode;

 private:
  FolderContents folder;

  // Cached across repaints so that moving the cursor doesn't allocate a
  // new name, extension and ListItem for every file.
  std::vector<std::string> rowNames;
  std::vector<std::string> rowExtensions;
  std::vector<freeink::ui::ListItem> rowItems;
  // getFileName()'s "[folder]" bracket formatting depends on the active
  // theme's showsFileIcons(); tracked so a theme change while this activity is
  // paused underneath (e.g. a Settings screen reached via a picker flow)
  // invalidates the cached rows on return instead of rendering stale ones.
  bool rowsUseFileIcons = false;

  void rebuildRowItems();

  int listCount() const override { return static_cast<int>(folder.entries().size()); }
  ListHierarchy* listHierarchy() override { return &folder; }
  void onListContentChanged() override { rebuildRowItems(); }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  void onRowLongPress(int index) override;
  // Header shows the current folder name (battery indicator via GUI.drawHeader);
  // footer labels depend on path depth and picker mode.
  void drawChrome() override;
  void drawFooter() override;
  // forceDelete routes the touch long-press to the delete branch; button
  // navigation leaves it false and relies on getHeldTime() instead.
  void activateSelected(bool forceDelete = false);

 public:
  explicit FileBrowserActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, std::string initialPath = "/",
                               Mode mode = Mode::Books);
  void onEnter() override;
  void onExit() override;
};
