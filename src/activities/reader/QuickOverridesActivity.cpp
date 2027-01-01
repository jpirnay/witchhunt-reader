#include "QuickOverridesActivity.h"

#include <Epub/LineSpacing.h>
#include <Epub/TextSpacing.h>
#include <GfxRenderer.h>
#include <HalCapabilities.h>
#include <HalDisplay.h>
#include <I18n.h>

#include "MappedInputManager.h"
#include "SdCardFontGlobals.h"
#include "activities/ActivityResult.h"
#include "activities/settings/TextAntiAliasingOption.h"
#include "components/UITheme.h"
#include "components/themes/HeaderLayout.h"
#include "fontIds.h"

ReaderSizeList QuickOverridesActivity::pendingSizeList() const {
  return sdFontSystem.sizeListFor(bookSdFontFamily(pending));
}

QuickOverridesActivity::QuickOverridesActivity(GfxRenderer& renderer, MappedInputManager& mappedInput,
                                               BookReaderSettings initial, const bool verticalAllowed)
    : MenuListActivity("QuickOverrides", renderer, mappedInput), pending(std::move(initial)) {
  opensAsOverlay_ = true;
  buildMenuItems(verticalAllowed);
}

namespace {

// Three-state cycle helper for overrides represented as int8_t with -1 = default.
//   slot 0 -> -1 (default)
//   slot 1 -> 1  (on)
//   slot 2 -> 0  (off)
uint8_t threeStateSlotFromOverride(int8_t value) {
  if (value < 0) return 0;
  if (value > 0) return 1;
  return 2;
}

int8_t threeStateOverrideFromSlot(uint8_t slot) {
  if (slot == 0) return -1;
  if (slot == 1) return 1;
  return 0;
}

}  // namespace

void QuickOverridesActivity::buildMenuItems(const bool verticalAllowed) {
  menuItems.reserve(16);
  menuItems.push_back(profileRow.item());

  auto* self = this;

  // Embedded style: default / on / off
  menuItems.push_back(SettingInfo::DynamicEnumCtx(
      StrId::STR_EMBEDDED_STYLE, {StrId::STR_DEFAULT_VALUE, StrId::STR_STATE_ON, StrId::STR_STATE_OFF}, self,
      [](const void* ctx) -> uint16_t {
        return threeStateSlotFromOverride(
            static_cast<const QuickOverridesActivity*>(ctx)->pending.own.embeddedStyleOverride);
      },
      [](void* ctx, uint16_t v) {
        static_cast<QuickOverridesActivity*>(ctx)->pending.own.embeddedStyleOverride = threeStateOverrideFromSlot(v);
      }));

  // Image rendering: default(-1) / display(0) / placeholder(1) / suppress(2) / black & white(3)
  menuItems.push_back(SettingInfo::DynamicEnumCtx(
      StrId::STR_IMAGES,
      {StrId::STR_DEFAULT_VALUE, StrId::STR_IMAGES_DISPLAY, StrId::STR_IMAGES_PLACEHOLDER, StrId::STR_IMAGES_SUPPRESS,
       StrId::STR_IMAGES_DISPLAY_BW},
      self,
      [](const void* ctx) -> uint16_t {
        const auto* s = static_cast<const QuickOverridesActivity*>(ctx);
        return (s->pending.own.imageRenderingOverride < 0) ? 0 : (s->pending.own.imageRenderingOverride + 1);
      },
      [](void* ctx, uint16_t v) {
        auto* s = static_cast<QuickOverridesActivity*>(ctx);
        s->pending.own.imageRenderingOverride = (v == 0) ? -1 : static_cast<int8_t>(v - 1);
      }));

  // Font family: built-in only — preserves any SD-family override unless the user
  // explicitly picks a built-in (which clears it, matching the storage semantics).
  menuItems.push_back(SettingInfo::DynamicEnumCtx(
      StrId::STR_FONT_FAMILY, {StrId::STR_DEFAULT_VALUE, StrId::STR_SERIF, StrId::STR_NOTO_SANS}, self,
      [](const void* ctx) -> uint16_t {
        const auto* s = static_cast<const QuickOverridesActivity*>(ctx);
        return (s->pending.own.fontFamilyOverride < 0) ? 0
                                                       : static_cast<uint8_t>(s->pending.own.fontFamilyOverride + 1);
      },
      [](void* ctx, uint16_t v) {
        auto* s = static_cast<QuickOverridesActivity*>(ctx);
        if (v == 0) {
          s->pending.own.fontFamilyOverride = -1;
        } else {
          s->pending.own.fontFamilyOverride = static_cast<int8_t>(v - 1);
          s->pending.own.sdFontFamilyOverride.clear();
        }
      }));

  // Font size: Default, then the sizes the pending family offers. The override is stored as a point
  // size; option i + 1 is entry i of pendingSizeList().
  auto fontSizeItem =
      SettingInfo::DynamicEnumCtx(
          StrId::STR_FONT_SIZE, {}, self,
          [](const void* ctx) -> uint16_t {
            const auto* s = static_cast<const QuickOverridesActivity*>(ctx);
            if (s->pending.own.fontSizeOverride < 0) return 0;
            return static_cast<uint8_t>(
                1 + s->pendingSizeList().indexOf(static_cast<uint8_t>(s->pending.own.fontSizeOverride)));
          },
          [](void* ctx, uint16_t v) {
            auto* s = static_cast<QuickOverridesActivity*>(ctx);
            if (v == 0) {
              s->pending.own.fontSizeOverride = -1;
              return;
            }
            const ReaderSizeList sizes = s->pendingSizeList();
            if (v - 1 < sizes.count) s->pending.own.fontSizeOverride = static_cast<int8_t>(sizes.points[v - 1]);
          })
          .withDynamicOptions(
              [](const void* ctx) -> uint16_t {
                return static_cast<uint8_t>(1 +
                                            static_cast<const QuickOverridesActivity*>(ctx)->pendingSizeList().count);
              },
              [](const void* ctx, const uint16_t index) -> std::string {
                if (index == 0) return tr(STR_DEFAULT_VALUE);
                const ReaderSizeList sizes = static_cast<const QuickOverridesActivity*>(ctx)->pendingSizeList();
                return index - 1 < sizes.count ? fontPointSizeLabel(sizes.points[index - 1]) : std::string();
              });
  menuItems.push_back(std::move(fontSizeItem));

  // Font weight: default, normal, then the heavier steps
  menuItems.push_back(SettingInfo::DynamicEnumCtx(
                          StrId::STR_FONT_WEIGHT, {StrId::STR_DEFAULT_VALUE, StrId::STR_NORMAL}, self,
                          [](const void* ctx) -> uint16_t {
                            const auto* s = static_cast<const QuickOverridesActivity*>(ctx);
                            return static_cast<uint16_t>(s->pending.own.fontWeightOverride + 1);
                          },
                          [](void* ctx, uint16_t v) {
                            static_cast<QuickOverridesActivity*>(ctx)->pending.own.fontWeightOverride =
                                static_cast<int8_t>(v - 1);
                          })
                          .withLiteralOptions(heavierFontWeightLabel, kHeavierFontWeights));

  // Publisher Fonts: default / off / body text / accents / all text (CrossPointSettings::PUBLISHER_FONTS)
  menuItems.push_back(SettingInfo::DynamicEnumCtx(
      StrId::STR_PUBLISHER_FONTS,
      {StrId::STR_DEFAULT_VALUE, StrId::STR_OVERLAY_OFF, StrId::STR_PUBLISHER_FONTS_BODY,
       StrId::STR_PUBLISHER_FONTS_ACCENTS, StrId::STR_PUBLISHER_FONTS_ALL},
      self,
      [](const void* ctx) -> uint16_t {
        const auto* s = static_cast<const QuickOverridesActivity*>(ctx);
        return (s->pending.own.publisherFontsOverride < 0)
                   ? 0
                   : static_cast<uint8_t>(s->pending.own.publisherFontsOverride + 1);
      },
      [](void* ctx, uint16_t v) {
        auto* s = static_cast<QuickOverridesActivity*>(ctx);
        s->pending.own.publisherFontsOverride = (v == 0) ? -1 : static_cast<int8_t>(v - 1);
      }));

  // Bionic: default / on / off
  menuItems.push_back(SettingInfo::DynamicEnumCtx(
      StrId::STR_BIONIC_READING, {StrId::STR_DEFAULT_VALUE, StrId::STR_STATE_ON, StrId::STR_STATE_OFF}, self,
      [](const void* ctx) -> uint16_t {
        return threeStateSlotFromOverride(
            static_cast<const QuickOverridesActivity*>(ctx)->pending.own.bionicReadingOverride);
      },
      [](void* ctx, uint16_t v) {
        static_cast<QuickOverridesActivity*>(ctx)->pending.own.bionicReadingOverride = threeStateOverrideFromSlot(v);
      }));

  // Guide dots: default / on / off
  menuItems.push_back(SettingInfo::DynamicEnumCtx(
      StrId::STR_GUIDE_DOTS, {StrId::STR_DEFAULT_VALUE, StrId::STR_STATE_ON, StrId::STR_STATE_OFF}, self,
      [](const void* ctx) -> uint16_t {
        return threeStateSlotFromOverride(
            static_cast<const QuickOverridesActivity*>(ctx)->pending.own.guideDotsOverride);
      },
      [](void* ctx, uint16_t v) {
        static_cast<QuickOverridesActivity*>(ctx)->pending.own.guideDotsOverride = threeStateOverrideFromSlot(v);
      }));

  // Paragraph alignment: default(-1) + the 5 global options
  menuItems.push_back(SettingInfo::DynamicEnumCtx(
      StrId::STR_PARA_ALIGNMENT,
      {StrId::STR_DEFAULT_VALUE, StrId::STR_JUSTIFY, StrId::STR_ALIGN_LEFT, StrId::STR_CENTER, StrId::STR_ALIGN_RIGHT,
       StrId::STR_BOOK_S_STYLE},
      self,
      [](const void* ctx) -> uint16_t {
        const auto* s = static_cast<const QuickOverridesActivity*>(ctx);
        return (s->pending.own.paragraphAlignmentOverride < 0)
                   ? 0
                   : static_cast<uint8_t>(s->pending.own.paragraphAlignmentOverride + 1);
      },
      [](void* ctx, uint16_t v) {
        auto* s = static_cast<QuickOverridesActivity*>(ctx);
        s->pending.own.paragraphAlignmentOverride = (v == 0) ? -1 : static_cast<int8_t>(v - 1);
      }));

  // Line spacing: default(-1) + the global options, the percentages then Book's Style
  menuItems.push_back(SettingInfo::DynamicEnumCtx(
                          StrId::STR_LINE_SPACING, {StrId::STR_DEFAULT_VALUE, StrId::STR_BOOK_S_STYLE}, self,
                          [](const void* ctx) -> uint16_t {
                            const auto* s = static_cast<const QuickOverridesActivity*>(ctx);
                            return (s->pending.own.lineSpacingOverride < 0)
                                       ? 0
                                       : static_cast<uint8_t>(s->pending.own.lineSpacingOverride + 1);
                          },
                          [](void* ctx, uint16_t v) {
                            auto* s = static_cast<QuickOverridesActivity*>(ctx);
                            s->pending.own.lineSpacingOverride = (v == 0) ? -1 : static_cast<int8_t>(v - 1);
                          })
                          .withLiteralOptions(lineSpacingStepLabel, kLineSpacingPercentSteps, 1));

  // Word and character spacing: default(-1) + the settings' steps, which are numbers in every language
  menuItems.push_back(SettingInfo::DynamicEnumCtx(
                          StrId::STR_WORD_SPACING, {StrId::STR_DEFAULT_VALUE}, self,
                          [](const void* ctx) -> uint16_t {
                            const auto* s = static_cast<const QuickOverridesActivity*>(ctx);
                            return static_cast<uint16_t>(s->pending.own.wordSpacingOverride + 1);
                          },
                          [](void* ctx, uint16_t v) {
                            static_cast<QuickOverridesActivity*>(ctx)->pending.own.wordSpacingOverride =
                                static_cast<int8_t>(v - 1);
                          })
                          .withLiteralOptions(wordSpacingLabel, kWordSpacingSteps));
  menuItems.push_back(SettingInfo::DynamicEnumCtx(
                          StrId::STR_CHARACTER_SPACING, {StrId::STR_DEFAULT_VALUE}, self,
                          [](const void* ctx) -> uint16_t {
                            const auto* s = static_cast<const QuickOverridesActivity*>(ctx);
                            return static_cast<uint16_t>(s->pending.own.characterSpacingOverride + 1);
                          },
                          [](void* ctx, uint16_t v) {
                            static_cast<QuickOverridesActivity*>(ctx)->pending.own.characterSpacingOverride =
                                static_cast<int8_t>(v - 1);
                          })
                          .withLiteralOptions(letterSpacingLabel, kLetterSpacingSteps));

  // Vertical text: default / automatic / on / off, for a book whose language is ever set vertically
  if (verticalAllowed) {
    menuItems.push_back(SettingInfo::DynamicEnumCtx(
        StrId::STR_VERTICAL_TEXT,
        {StrId::STR_DEFAULT_VALUE, StrId::STR_AUTOMATIC, StrId::STR_STATE_ON, StrId::STR_STATE_OFF}, self,
        [](const void* ctx) -> uint16_t {
          const auto* s = static_cast<const QuickOverridesActivity*>(ctx);
          return (s->pending.own.verticalTextOverride < 0)
                     ? 0
                     : static_cast<uint8_t>(s->pending.own.verticalTextOverride + 1);
        },
        [](void* ctx, uint16_t v) {
          auto* s = static_cast<QuickOverridesActivity*>(ctx);
          s->pending.own.verticalTextOverride = (v == 0) ? -1 : static_cast<int8_t>(v - 1);
        }));
  }

  // Text anti-aliasing: default / off / fast / two-pass, or default / on / off where the panel has no Fast
  // cppcheck-suppress knownConditionTrueFalse ; a compile-time constant on Murphy, live on the other boards
  if (HalCapabilities::panelShowsGray()) {
    menuItems.push_back(SettingInfo::DynamicEnumCtx(
        StrId::STR_TEXT_AA, TextAntiAliasingOption::overrideOptions(display.supportsOnePassText()), self,
        [](const void* ctx) -> uint16_t {
          return TextAntiAliasingOption::overrideSlot(
              static_cast<const QuickOverridesActivity*>(ctx)->pending.own.textAntiAliasingOverride,
              display.supportsOnePassText());
        },
        [](void* ctx, uint16_t v) {
          static_cast<QuickOverridesActivity*>(ctx)->pending.own.textAntiAliasingOverride =
              TextAntiAliasingOption::overrideFromSlot(v, display.supportsOnePassText());
        }));
  }

  // Hyphenation: default / on / off
  menuItems.push_back(SettingInfo::DynamicEnumCtx(
      StrId::STR_HYPHENATION, {StrId::STR_DEFAULT_VALUE, StrId::STR_STATE_ON, StrId::STR_STATE_OFF}, self,
      [](const void* ctx) -> uint16_t {
        return threeStateSlotFromOverride(
            static_cast<const QuickOverridesActivity*>(ctx)->pending.own.hyphenationOverride);
      },
      [](void* ctx, uint16_t v) {
        static_cast<QuickOverridesActivity*>(ctx)->pending.own.hyphenationOverride = threeStateOverrideFromSlot(v);
      }));

  // Font size normalization: default / on / off
  menuItems.push_back(SettingInfo::DynamicEnumCtx(
      StrId::STR_FONT_SIZE_NORMALIZATION, {StrId::STR_DEFAULT_VALUE, StrId::STR_STATE_ON, StrId::STR_STATE_OFF}, self,
      [](const void* ctx) -> uint16_t {
        return threeStateSlotFromOverride(
            static_cast<const QuickOverridesActivity*>(ctx)->pending.own.fontSizeNormalizationOverride);
      },
      [](void* ctx, uint16_t v) {
        static_cast<QuickOverridesActivity*>(ctx)->pending.own.fontSizeNormalizationOverride =
            threeStateOverrideFromSlot(v);
      }));

  menuItems.push_back(SettingInfo::DynamicEnumCtx(
      StrId::STR_INLINE_FOOTNOTE_PREVIEWS, {StrId::STR_DEFAULT_VALUE, StrId::STR_STATE_ON, StrId::STR_STATE_OFF}, self,
      [](const void* ctx) -> uint16_t {
        return threeStateSlotFromOverride(
            static_cast<const QuickOverridesActivity*>(ctx)->pending.own.inlineFootnotePreviewsOverride);
      },
      [](void* ctx, uint16_t v) {
        static_cast<QuickOverridesActivity*>(ctx)->pending.own.inlineFootnotePreviewsOverride =
            threeStateOverrideFromSlot(v);
      }));
}

void QuickOverridesActivity::onEnter() {
  MenuListActivity::onEnter();
  // Fast refresh keeps the menu feeling responsive when cycling options. The
  // parent reader is responsible for its own full refresh on resume if any
  // override actually changed (applyBookReaderOverrides short-circuits if not).
  renderer.setNextDisplayRefreshMode(HalDisplay::FAST_REFRESH);
}

void QuickOverridesActivity::onSettingToggled(int /*index*/) {
  // No persistence on each toggle — overrides are committed on exit through
  // the result handler in the parent reader activity.
  renderer.setNextDisplayRefreshMode(HalDisplay::FAST_REFRESH);
}

void QuickOverridesActivity::onBackPressed() { finishWithResult(/*cancelled=*/false); }

void QuickOverridesActivity::finishWithResult(bool cancelled) {
  ActivityResult result;
  result.isCancelled = cancelled;
  MenuResult payload;
  payload.action = -1;
  payload.nameId = -1;
  payload.overrides = pending.own;
  result.data = std::move(payload);
  setResult(std::move(result));
  finish();
}

void QuickOverridesActivity::render(RenderLock&&) {
  renderer.clearScreen();
  const Rect contentRect = listContentRect();

  const std::string title = tr(STR_QUICK_OVERRIDES);
  const int titleX = contentRect.x +
                     (contentRect.width - renderer.getTextWidth(UI_12_FONT_ID, title.c_str(), EpdFontFamily::BOLD)) / 2;
  renderer.drawText(UI_12_FONT_ID, titleX, HeaderLayout::overlayTitleY(contentRect), title.c_str(), true,
                    EpdFontFamily::BOLD);

  // Below the title's line, which grows with the UI font size: at a fixed 50 the large font's
  // descenders ran into the first row.
  drawMenuList(HeaderLayout::overlayBody(contentRect, renderer.getLineHeight(UI_12_FONT_ID)));

  drawListHints();

  renderer.displayBuffer(HalDisplay::FAST_REFRESH);
}
