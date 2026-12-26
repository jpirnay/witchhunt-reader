#pragma once
#include <I18n.h>

#include <string>

#include "../MenuListActivity.h"
#include "BookReaderSettings.h"
#include "ProfileRow.h"
#include "ReaderFontSizes.h"

// Bottom-of-the-toolbox quick-overrides menu: shows only the book's reading profile and the per-book overrides
// (the Profile row, font family, size, Publisher Fonts, embedded style, image rendering, bionic, guide dots,
// paragraph alignment, line spacing, anti-aliasing, hyphenation). Optimised for snappy in-book toggling:
// renders in FAST_REFRESH mode and reports back through MenuResult; the parent
// reader applies the result through its existing applyBookReaderOverrides()
// path, which itself short-circuits when nothing changed.
class QuickOverridesActivity final : public MenuListActivity {
 public:
  QuickOverridesActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, BookReaderSettings initial,
                         bool verticalAllowed);

  void onEnter() override;
  void render(RenderLock&&) override;

 private:
  void buildMenuItems(bool verticalAllowed);
  void finishWithResult(bool cancelled);

  void onBackPressed() override;
  void onSettingToggled(int index) override;

  BookReaderSettings pending;  // the book's settings; the screen edits pending.own
  ProfileRow profileRow{pending};
  // The sizes the pending font family offers. The size row lists these, and a pending size
  // override is one of them (see ReaderSizeList).
  ReaderSizeList pendingSizeList() const;
};
