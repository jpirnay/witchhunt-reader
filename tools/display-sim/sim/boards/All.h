// Every board the simulator knows. Each header registers its boards for the flavour (firmware env) that builds them.
#pragma once
#include "boards/X4Ssd1677.h"
#if __has_include("boards/X3.h")
#include "boards/X3.h"  // Xteink X3: UC8253X3 and UC8279 drivers (flavour c3)
#endif
#if __has_include("boards/X4UltraChip.h")
#include "boards/X4UltraChip.h"  // X4, X4 Pro, X4 Classic units with a UC8179 or UC8279 (c3, x4pro, x4c)
#endif
#if __has_include("boards/SsdS3.h")
#include "boards/SsdS3.h"  // X4 Pro, X4 Classic (SSD1677) and Sticky (SSD1677, SSD2677) (x4pro, x4c, sticky)
#endif
#if __has_include("boards/Picco.h")
#include "boards/Picco.h"  // Onyx Picco: SSD1677 panels and the SSD2677 panel (picco)
#endif
#if __has_include("boards/MurphyA4.h")
#include "boards/MurphyA4.h"  // Murphy M3 (UC8253) and EEGO A4 (UC8279C) (murphy, eego_a4)
#endif
#if __has_include("boards/T5S3.h")
#include "boards/T5S3.h"  // LilyGo T5S3: LovyanGFX Panel_EPD (lilygo)
#endif
