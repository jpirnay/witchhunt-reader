#include "ImageToFramebufferDecoder.h"

#include <GfxRenderer.h>
#include <HalDisplay.h>
#include <Logging.h>

bool ImageToFramebufferDecoder::validateImageDimensions(int width, int height, const std::string& format) {
  if (imageDimensionsWouldOverflow(width, height, MAX_SOURCE_PIXELS)) {
    const int64_t area = static_cast<int64_t>(width) * static_cast<int64_t>(height);
    LOG_ERR("IMG", "Image too large (%dx%d = %lld pixels %s), max supported: %d pixels", width, height,
            static_cast<long long>(area), format.c_str(), MAX_SOURCE_PIXELS);
    (void)area;
    (void)format;
    return false;
  }
  return true;
}

void ImageToFramebufferDecoder::warnUnsupportedFeature(const std::string& feature, const std::string& imagePath) {
  LOG_ERR("IMG", "Warning: Unsupported feature '%s' in image '%s'. Image may not display correctly.", feature.c_str(),
          imagePath.c_str());
  (void)feature;
  (void)imagePath;
}

bool ImageToFramebufferDecoder::framedGap(GfxRenderer& renderer, const RenderConfig& config) {
  if (HalDisplay::kMayLendGray8Canvas && config.gray8) return false;
  const int w = config.maxWidth;
  const int h = config.maxHeight;
  if (w <= 0 || h <= 0) return true;
  // A cache-only decode (the reader's image lane) must leave the displayed frame alone; the raw
  // pixel writers already see a zero-row window, this box would not.
  if (renderer.getWriteRows() == 0) return true;
  if (config.x < 0 || config.y < 0 || config.x + w > renderer.getScreenWidth() ||
      config.y + h > renderer.getScreenHeight()) {
    return true;
  }
  constexpr int BORDER = 1;
  renderer.drawRect(config.x, config.y, w, h, BORDER, true);
  return true;
}
