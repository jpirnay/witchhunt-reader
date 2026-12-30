#pragma once

/// What a reader without USB cannot be asked otherwise: which bootloader it has, and whether that one falls back to the
/// firmware from before a failed update. Only in a build with NETWORK_TEST_API, which is for such readers.
namespace bootloader_copy {

#if NETWORK_TEST_API
/// Once from setup(), with the card mounted and before update_trial::confirm(). Copies the bootloader and the partition
/// table to /logs/bootloader.bin, unless a whole copy is there, and logs the boot record's state. The flash is only
/// read.
void save();
#else
inline void save() {}
#endif

}  // namespace bootloader_copy
