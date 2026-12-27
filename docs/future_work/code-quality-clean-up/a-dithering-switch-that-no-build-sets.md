# A dithering switch that no build sets

Part of [Code quality clean-up](../code-quality-clean-up.md). Planned for: after 2.60, not picked yet.

**Open.** `ENABLE_IMAGE_DITHERING_EXTENSION` is asked in 28 places and set in no environment, script or test.

**Why it matters.** The code behind it stands in the middle of the picture decoders and makes them longer to read. No
build checks it.

**Where.** `DitherUtils.h`, `ImageToFramebufferDecoder.h`, the JPEG and PNG converters, `BmpViewerActivity`,
`src/CrossPointSettings.h`, and the texts `STR_IMAGE_DITHER_*`. With it: `RenderConfig::useGrayscale` and
`performanceMode`, which nobody reads.

**Size and risk.** About 290 lines. No risk: the firmware image must be the same byte for byte.

**Next step.** Decide; the proposal is to delete it. The decoders that are built do not change.
