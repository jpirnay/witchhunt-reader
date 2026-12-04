#pragma once

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

// The panel-probe row of Settings > System > Boot Diagnostics and of GET /api/diagnostics/boot:
// the VER (0x70) bytes the probe read, its FLG byte, its verdict, and whether it captured MTP.
// Two reports are compared byte by byte, so both readers print them through this one function.
// The probe reads seven VER bytes; on a UC8179c the seventh is CHIP_REV 0x0C (UC8179c p. 32).
//
// Prints verCount bytes, at most seven. Writes at most outSize bytes, NUL-terminated whenever
// outSize > 0, and returns the length written.
inline size_t formatPanelProbe(char* out, const size_t outSize, const uint8_t* ver, uint8_t verCount, const uint8_t flg,
                               const uint8_t verdict, const bool mtp) {
  if (outSize == 0) return 0;
  if (verCount > 7) verCount = 7;
  // The longest row, "ver FF FF FF FF FF FF FF flg FF v255 mtp", is 40 bytes with its NUL.
  char row[48];
  size_t n = static_cast<size_t>(snprintf(row, sizeof(row), "ver"));
  for (uint8_t i = 0; i < verCount; i++) {
    n += static_cast<size_t>(snprintf(row + n, sizeof(row) - n, " %02X", ver[i]));
  }
  n += static_cast<size_t>(
      snprintf(row + n, sizeof(row) - n, " flg %02X v%u%s", flg, static_cast<unsigned>(verdict), mtp ? " mtp" : ""));
  const size_t len = n < outSize ? n : outSize - 1;
  memcpy(out, row, len);
  out[len] = '\0';
  return len;
}
