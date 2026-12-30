# Test cards allow what the reader does not

Part of [Code quality clean-up](../code-quality-clean-up.md). Planned for: after 2.60, not picked yet.

**Open.** Seven stand-ins for the SD card exist under `test/`. In four of them, `close()` on a file that was never
opened passes; on the reader it stops the firmware.

**Why it matters.** A host test can pass for code that restarts the reader.

**Where.** The `HalStorage.h` files in `test/shims/`, `test/zip_entry_reader/`, `test/webdav_handler/stubs/`,
`test/file_replace/`, `test/json_file/stubs/` and beside other suites.

**Size and risk.** The first step is small, the second about 600 lines, one suite a PR. Low risk.

**When.** The first step before any other item here that changes code: the tests are its safety net.

**Next step.** First let the four `close()` functions stop as the reader does, and correct the tests that then fail.
Then one card in memory with switches for failing reads, and move the suites onto it one by one.
