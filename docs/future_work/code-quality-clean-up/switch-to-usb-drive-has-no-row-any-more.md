# "Switch to USB Drive" has no row any more

Part of [Code quality clean-up](../code-quality-clean-up.md). Planned for: after 2.60, not picked yet.

**Open.** The row in the settings is commented out. The screen behind it, its action and its texts are still built, and
nothing else opens the screen. USB Drive itself is opened another way and stays.

**Why it matters.** Flash, and two texts to translate for nothing.

**Where.** `SettingAction::SwitchToUsbDrive`, `SwitchToUsbDriveActivity`, `SettingActionDispatch.cpp`,
`STR_SWITCH_TO_USB_DRIVE`, `STR_USB_DRIVE_CONFIRM_BODY`, a line in `ConfirmDialogTest.cpp` and a sentence in
`docs/usb-mass-storage.md`.

**Size and risk.** About 75 lines and two texts in each language. Low risk.

**Next step.** Decide: remove the rest (the proposal), or bring the row back.
