# The EEGO A4's display controller is shown as Unknown

Part of [Faults found in the code quality review](../code-quality-faults.md). Planned for: after 2.60, not picked yet.

**Open.** System Information and the web interface's status name the A4's display controller "Unknown". Found by reading
the code (2026-12-27); not seen on a reader.

**Why it matters.** Only a label, but it stands in every bug report from an A4.

**Where.** Two tables with the same names: `displayControllerName()` in `src/SystemStatus.h` lacks `UC8279C`, the one in
`lib/hal/HalDisplay.cpp` has it. They also call the T5S3's differently.

**Next step.** One function in `lib/hal`, a `switch` without `default`, so the compiler names a missing one.
