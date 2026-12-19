#include "QuickOverridesActivity.h"

#include <Epub/LineSpacing.h>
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
  return sdFontSystem.sizeListFor(bookSdFontFamily(pendingFontFamilyOverride, pendingSdFontFamilyOverride));
}

QuickOverridesActivity::QuickOverridesActivity(
    GfxRenderer& renderer, MappedInputManager& mappedInput, const int8_t initialEmbeddedStyleOverride,
    const int8_t initialImageRenderingOverride, const int8_t initialFontFamilyOverride,
    const std::string& initialSdFontFamilyOverride, const int8_t initialFontSizeOverride,
    const int8_t initialBionicReadingOverride, const int8_t initialGuideDotsOverride,
    const int8_t initialParagraphAlignmentOverride, const int8_t initialTextAntiAliasingOverride,
    const int8_t initialHyphenationOverride, const int8_t initialFontSizeNormalizationOverride,
    const int8_t initialInlineFootnotePreviewsOverride, const int8_t initialLineSpacingOverride,
    const int8_t initialVerticalTextOverride, const int8_t initialPublisherFontsOverride, const bool verticalAllowed)
    : MenuListActivity("QuickOverrides", renderer, mappedInput),
      pendingEmbeddedStyleOverride(initialEmbeddedStyleOverride),
      pendingImageRenderingOverride(initialImageRenderingOverride),
      pendingFontFamilyOverride(initialFontFamilyOverride),
      pendingSdFontFamilyOverride(initialSdFontFamilyOverride),
      pendingFontSizeOverride(initialFontSizeOverride),
      pendingBionicReadingOverride(initialBionicReadingOverride),
      pendingGuideDotsOverride(initialGuideDotsOverride),
      pendingParagraphAlignmentOverride(initialParagraphAlignmentOverride),
      pendingTextAntiAliasingOverride(initialTextAntiAliasingOverride),
      pendingHyphenationOverride(initialHyphenationOverride),
      pendingFontSizeNormalizationOverride(initialFontSizeNormalizationOverride),
      pendingInlineFootnotePreviewsOverride(initialInlineFootnotePreviewsOverride),
      pendingLineSpacingOverride(initialLineSpacingOverride),
      pendingVerticalTextOverride(initialVerticalTextOverride),
      pendingPublisherFontsOverride(initialPublisherFontsOverride) {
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
  menuItems.reserve(14);

  auto* self = this;

  // Embedded style: default / on / off
  menuItems.push_back(SettingInfo::DynamicEnumCtx(
      StrId::STR_EMBEDDED_STYLE, {StrId::STR_DEFAULT_VALUE, StrId::STR_STATE_ON, StrId::STR_STATE_OFF}, self,
      [](const void* ctx) -> uint8_t {
        return threeStateSlotFromOverride(
            static_cast<const QuickOverridesActivity*>(ctx)->pendingEmbeddedStyleOverride);
      },
      [](void* ctx, uint8_t v) {
        static_cast<QuickOverridesActivity*>(ctx)->pendingEmbeddedStyleOverride = threeStateOverrideFromSlot(v);
      }));

  // Image rendering: default(-1) / display(0) / placeholder(1) / suppress(2) / black & white(3)
  menuItems.push_back(SettingInfo::DynamicEnumCtx(
      StrId::STR_IMAGES,
      {StrId::STR_DEFAULT_VALUE, StrId::STR_IMAGES_DISPLAY, StrId::STR_IMAGES_PLACEHOLDER, StrId::STR_IMAGES_SUPPRESS,
       StrId::STR_IMAGES_DISPLAY_BW},
      self,
      [](const void* ctx) -> uint8_t {
        const auto* s = static_cast<const QuickOverridesActivity*>(ctx);
        return (s->pendingImageRenderingOverride < 0) ? 0 : (s->pendingImageRenderingOverride + 1);
      },
      [](void* ctx, uint8_t v) {
        auto* s = static_cast<QuickOverridesActivity*>(ctx);
        s->pendingImageRenderingOverride = (v == 0) ? -1 : static_cast<int8_t>(v - 1);
      }));

  // Font family: built-in only — preserves any SD-family override unless the user
  // explicitly picks a built-in (which clears it, matching the storage semantics).
  menuItems.push_back(SettingInfo::DynamicEnumCtx(
      StrId::STR_FONT_FAMILY, {StrId::STR_DEFAULT_VALUE, StrId::STR_SERIF, StrId::STR_NOTO_SANS}, self,
      [](const void* ctx) -> uint8_t {
        const auto* s = static_cast<const QuickOverridesActivity*>(ctx);
        return (s->pendingFontFamilyOverride < 0) ? 0 : static_cast<uint8_t>(s->pendingFontFamilyOverride + 1);
      },
      [](void* ctx, uint8_t v) {
        auto* s = static_cast<QuickOverridesActivity*>(ctx);
        if (v == 0) {
          s->pendingFontFamilyOverride = -1;
        } else {
          s->pendingFontFamilyOverride = static_cast<int8_t>(v - 1);
          s->pendingSdFontFamilyOverride.clear();
        }
      }));

  // Font size: Default, then the sizes the pending family offers. The override is stored as a point
  // size; option i + 1 is entry i of pendingSizeList().
  auto fontSizeItem =
      SettingInfo::DynamicEnumCtx(
          StrId::STR_FONT_SIZE, {}, self,
          [](const void* ctx) -> uint8_t {
            const auto* s = static_cast<const QuickOverridesActivity*>(ctx);
            if (s->pendingFontSizeOverride < 0) return 0;
            return static_cast<uint8_t>(1 +
                                        s->pendingSizeList().indexOf(static_cast<uint8_t>(s->pendingFontSizeOverride)));
          },
          [](void* ctx, uint8_t v) {
            auto* s = static_cast<QuickOverridesActivity*>(ctx);
            if (v == 0) {
              s->pendingFontSizeOverride = -1;
              return;
            }
            const ReaderSizeList sizes = s->pendingSizeList();
            if (v - 1 < sizes.count) s->pendingFontSizeOverride = static_cast<int8_t>(sizes.points[v - 1]);
          })
          .withDynamicOptions(
              [](const void* ctx) -> uint8_t {
                return static_cast<uint8_t>(1 +
                                            static_cast<const QuickOverridesActivity*>(ctx)->pendingSizeList().count);
              },
              [](const void* ctx, const uint8_t index) -> std::string {
                if (index == 0) return tr(STR_DEFAULT_VALUE);
                const ReaderSizeList sizes = static_cast<const QuickOverridesActivity*>(ctx)->pendingSizeList();
                return index - 1 < sizes.count ? fontPointSizeLabel(sizes.points[index - 1]) : std::string();
              });
  menuItems.push_back(std::move(fontSizeItem));

  // Publisher Fonts: default / off / body text / accents / all text (CrossPointSettings::PUBLISHER_FONTS)
  menuItems.push_back(SettingInfo::DynamicEnumCtx(
      StrId::STR_PUBLISHER_FONTS,
      {StrId::STR_DEFAULT_VALUE, StrId::STR_OVERLAY_OFF, StrId::STR_PUBLISHER_FONTS_BODY,
       StrId::STR_PUBLISHER_FONTS_ACCENTS, StrId::STR_PUBLISHER_FONTS_ALL},
      self,
      [](const void* ctx) -> uint8_t {
        const auto* s = static_cast<const QuickOverridesActivity*>(ctx);
        return (s->pendingPublisherFontsOverride < 0) ? 0 : static_cast<uint8_t>(s->pendingPublisherFontsOverride + 1);
      },
      [](void* ctx, uint8_t v) {
        auto* s = static_cast<QuickOverridesActivity*>(ctx);
        s->pendingPublisherFontsOverride = (v == 0) ? -1 : static_cast<int8_t>(v - 1);
      }));

  // Bionic: default / on / off
  menuItems.push_back(SettingInfo::DynamicEnumCtx(
      StrId::STR_BIONIC_READING, {StrId::STR_DEFAULT_VALUE, StrId::STR_STATE_ON, StrId::STR_STATE_OFF}, self,
      [](const void* ctx) -> uint8_t {
        return threeStateSlotFromOverride(
            static_cast<const QuickOverridesActivity*>(ctx)->pendingBionicReadingOverride);
      },
      [](void* ctx, uint8_t v) {
        static_cast<QuickOverridesActivity*>(ctx)->pendingBionicReadingOverride = threeStateOverrideFromSlot(v);
      }));

  // Guide dots: default / on / off
  menuItems.push_back(SettingInfo::DynamicEnumCtx(
      StrId::STR_GUIDE_DOTS, {StrId::STR_DEFAULT_VALUE, StrId::STR_STATE_ON, StrId::STR_STATE_OFF}, self,
      [](const void* ctx) -> uint8_t {
        return threeStateSlotFromOverride(static_cast<const QuickOverridesActivity*>(ctx)->pendingGuideDotsOverride);
      },
      [](void* ctx, uint8_t v) {
        static_cast<QuickOverridesActivity*>(ctx)->pendingGuideDotsOverride = threeStateOverrideFromSlot(v);
      }));

  // Reading line style is a global reader aid, available without leaving the book.
  menuItems.push_back(SettingInfo::Enum(StrId::STR_READING_LINES, &CrossPointSettings::readingLineStyle,
                         {StrId::STR_STATE_OFF, StrId::STR_LINE_SOLID, StrId::STR_LINE_SHORT, StrId::STR_LINE_MEDIUM,
                          StrId::STR_LINE_LONG, StrId::STR_LINE_DOTS, StrId::STR_LINE_WAVE}, "readingLineStyle", StrId::STR_CAT_READER));
  menuItems.push_back(SettingInfo::Toggle(StrId::STR_READING_LINES_FOLLOW_TEXT, &CrossPointSettings::readingLinesFollowText,
                           "readingLinesFollowText", StrId::STR_CAT_READER));
  menuItems.push_back(SettingInfo::readingLineOffsetSetting());
  menuItems.push_back(SettingInfo::Toggle(StrId::STR_TILT_PAGE_TURN, &CrossPointSettings::tiltPageTurn,
                         "tiltPageTurn", StrId::STR_CAT_READER));

  // Paragraph alignment: default(-1) + the 5 global options
  menuItems.push_back(SettingInfo::DynamicEnumCtx(
      StrId::STR_PARA_ALIGNMENT,
      {StrId::STR_DEFAULT_VALUE, StrId::STR_JUSTIFY, StrId::STR_ALIGN_LEFT, StrId::STR_CENTER, StrId::STR_ALIGN_RIGHT,
       StrId::STR_BOOK_S_STYLE},
      self,
      [](const void* ctx) -> uint8_t {
        const auto* s = static_cast<const QuickOverridesActivity*>(ctx);
        return (s->pendingParagraphAlignmentOverride < 0)
                   ? 0
                   : static_cast<uint8_t>(s->pendingParagraphAlignmentOverride + 1);
      },
      [](void* ctx, uint8_t v) {
        auto* s = static_cast<QuickOverridesActivity*>(ctx);
        s->pendingParagraphAlignmentOverride = (v == 0) ? -1 : static_cast<int8_t>(v - 1);
      }));

  // Line spacing: default(-1) + the global options, the percentages then Book's Style
  menuItems.push_back(SettingInfo::DynamicEnumCtx(
                          StrId::STR_LINE_SPACING, {StrId::STR_DEFAULT_VALUE, StrId::STR_BOOK_S_STYLE}, self,
                          [](const void* ctx) -> uint8_t {
                            const auto* s = static_cast<const QuickOverridesActivity*>(ctx);
                            return (s->pendingLineSpacingOverride < 0)
                                       ? 0
                                       : static_cast<uint8_t>(s->pendingLineSpacingOverride + 1);
                          },
                          [](void* ctx, uint8_t v) {
                            auto* s = static_cast<QuickOverridesActivity*>(ctx);
                            s->pendingLineSpacingOverride = (v == 0) ? -1 : static_cast<int8_t>(v - 1);
                          })
                          .withLiteralOptions(lineSpacingStepLabel, kLineSpacingPercentSteps, 1));

  // Vertical text: default / automatic / on / off, for a book whose language is ever set vertically
  if (verticalAllowed) {
    menuItems.push_back(SettingInfo::DynamicEnumCtx(
        StrId::STR_VERTICAL_TEXT,
        {StrId::STR_DEFAULT_VALUE, StrId::STR_AUTOMATIC, StrId::STR_STATE_ON, StrId::STR_STATE_OFF}, self,
        [](const void* ctx) -> uint8_t {
          const auto* s = static_cast<const QuickOverridesActivity*>(ctx);
          return (s->pendingVerticalTextOverride < 0) ? 0 : static_cast<uint8_t>(s->pendingVerticalTextOverride + 1);
        },
        [](void* ctx, uint8_t v) {
          auto* s = static_cast<QuickOverridesActivity*>(ctx);
          s->pendingVerticalTextOverride = (v == 0) ? -1 : static_cast<int8_t>(v - 1);
        }));
  }

  // Text anti-aliasing: default / off / fast / two-pass, or default / on / off where the panel has no Fast
  // cppcheck-suppress knownConditionTrueFalse ; a compile-time constant on Murphy, live on the other boards
  if (HalCapabilities::panelShowsGray()) {
    menuItems.push_back(SettingInfo::DynamicEnumCtx(
        StrId::STR_TEXT_AA, TextAntiAliasingOption::overrideOptions(display.supportsOnePassText()), self,
        [](const void* ctx) -> uint8_t {
          return TextAntiAliasingOption::overrideSlot(
              static_cast<const QuickOverridesActivity*>(ctx)->pendingTextAntiAliasingOverride,
              display.supportsOnePassText());
        },
        [](void* ctx, uint8_t v) {
          static_cast<QuickOverridesActivity*>(ctx)->pendingTextAntiAliasingOverride =
              TextAntiAliasingOption::overrideFromSlot(v, display.supportsOnePassText());
        }));
  }

  // Hyphenation: default / on / off
  menuItems.push_back(SettingInfo::DynamicEnumCtx(
      StrId::STR_HYPHENATION, {StrId::STR_DEFAULT_VALUE, StrId::STR_STATE_ON, StrId::STR_STATE_OFF}, self,
      [](const void* ctx) -> uint8_t {
        return threeStateSlotFromOverride(static_cast<const QuickOverridesActivity*>(ctx)->pendingHyphenationOverride);
      },
      [](void* ctx, uint8_t v) {
        static_cast<QuickOverridesActivity*>(ctx)->pendingHyphenationOverride = threeStateOverrideFromSlot(v);
      }));

  // Font size normalization: default / on / off
  menuItems.push_back(SettingInfo::DynamicEnumCtx(
      StrId::STR_FONT_SIZE_NORMALIZATION, {StrId::STR_DEFAULT_VALUE, StrId::STR_STATE_ON, StrId::STR_STATE_OFF}, self,
      [](const void* ctx) -> uint8_t {
        return threeStateSlotFromOverride(
            static_cast<const QuickOverridesActivity*>(ctx)->pendingFontSizeNormalizationOverride);
      },
      [](void* ctx, uint8_t v) {
        static_cast<QuickOverridesActivity*>(ctx)->pendingFontSizeNormalizationOverride = threeStateOverrideFromSlot(v);
      }));

  menuItems.push_back(SettingInfo::DynamicEnumCtx(
      StrId::STR_INLINE_FOOTNOTE_PREVIEWS, {StrId::STR_DEFAULT_VALUE, StrId::STR_STATE_ON, StrId::STR_STATE_OFF}, self,
      [](const void* ctx) -> uint8_t {
        return threeStateSlotFromOverride(
            static_cast<const QuickOverridesActivity*>(ctx)->pendingInlineFootnotePreviewsOverride);
      },
      [](void* ctx, uint8_t v) {
        static_cast<QuickOverridesActivity*>(ctx)->pendingInlineFootnotePreviewsOverride =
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
  payload.embeddedStyleOverride = pendingEmbeddedStyleOverride;
  payload.imageRenderingOverride = pendingImageRenderingOverride;
  payload.fontFamilyOverride = pendingFontFamilyOverride;
  payload.sdFontFamilyOverride = pendingSdFontFamilyOverride;
  payload.fontSizeOverride = pendingFontSizeOverride;
  payload.bionicReadingOverride = pendingBionicReadingOverride;
  payload.guideDotsOverride = pendingGuideDotsOverride;
  payload.paragraphAlignmentOverride = pendingParagraphAlignmentOverride;
  payload.textAntiAliasingOverride = pendingTextAntiAliasingOverride;
  payload.hyphenationOverride = pendingHyphenationOverride;
  payload.fontSizeNormalizationOverride = pendingFontSizeNormalizationOverride;
  payload.inlineFootnotePreviewsOverride = pendingInlineFootnotePreviewsOverride;
  payload.lineSpacingOverride = pendingLineSpacingOverride;
  payload.verticalTextOverride = pendingVerticalTextOverride;
  payload.publisherFontsOverride = pendingPublisherFontsOverride;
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
