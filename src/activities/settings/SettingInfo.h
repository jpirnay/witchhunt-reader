#pragma once
#include <I18n.h>

#include <algorithm>
#include <cassert>
#include <iterator>
#include <string>
#include <vector>

#include "CrossPointSettings.h"
#include "activities/ScreenMemory.h"

// One byte, as SettingAction (and its forward declaration in UiListActivity.h): the Settings screen keeps a copy of
// every row of the tab it shows, so a row's size is paid about 60 times there.
enum class SettingType : uint8_t { TOGGLE, ENUM, ACTION, VALUE, STRING };

// What a setting NEEDS from the hardware, so the list can ask "can this board
// do it" instead of "which board is this".
//
// The old form was SettingDeviceTarget{BOTH, X3, X4} and resolved through
// gpio.deviceIsX3(). That conflates unrelated questions and does not survive a
// third board: on X4 Pro deviceIsX3() is false, so every X4-targeted setting
// would silently appear there whether or not the hardware supports it, and
// every X3-targeted one would silently vanish. Widening the enum to name four
// boards multiplies the problem rather than fixing it. See
// docs/contributing/board-support.md, "Ask what the board can do".
//
// Each value below names one capability, answered from the HAL or the active
// board profile in SettingsListDetail::boardHas(). Add a value when a setting needs
// something no existing one covers — never a board name.
enum class SettingRequires : uint8_t {
  Nothing,     // always visible
  TouchPanel,  // a touch controller (BoardConfig touch.controller != None)
  TiltSensor,  // an IMU for tilt page turning (sensors.imuType != None)
  // The panel shows gray at all, so anti-aliasing is a real choice.
  GrayscalePanel,
  // A PWM frontlight/backlight the firmware can drive (BoardConfig frontlight
  // config, or the PM1 PWM path). Answered through HalFrontlight so a board
  // whose light is probed at runtime reports honestly. Named ReadingLight, not
  // Frontlight: HalFrontlight.h defines `Frontlight` as a singleton macro, and
  // a macro does not respect the enum's scope.
  ReadingLight,
  // A second (warm) light channel, so colour temperature is a real control.
  // Sub-capability of Frontlight — the T5S3's single backlight channel has none.
  WarmLight,
  // A reading light and a hardware RTC that keeps the time of day through sleep: what Dark Mode's night hours need
  // (HalCapabilities::hasFrontlightAndRtc).
  ReadingLightAndClock,
  // A touch controller that reports more than one contact (GT911). Pinch and
  // rotation can never fire without it. Sub-capability of TouchPanel.
  MultiTouchPanel,
  // The panel fades in direct sunlight unless powered down between refreshes,
  // so the compensation is worth its cost here. Recorded per board
  // (BoardProfile::panelFadesInSunlight) because it is a property of the glass
  // and the enclosure: boards around the same controllers differ, so there is
  // nothing to derive it from and nothing to probe.
  SunlightFadingPanel,
  // A two-position slide switch (BoardConfig input.toggleSwitch), BOOX Picco.
  SlideSwitch,
  // A Bluetooth LE radio this build drives (HalCapabilities::hasBleRadio): a build property, so shown and kept alike.
  BleRadio,
  // A panel whose driver returns while its waveform runs (HalDisplay::panelRefreshesAsync), so a frame can be shown
  // without holding up the work that follows it. Asked of the driver, which is chosen at boot.
  AsyncRefreshPanel,
  // A panel with a full sync beside its plain half refresh (HalCapabilities::panelNeedsHalfRefreshSettle), so the
  // Thorough full refresh is a real choice. A property of the controller the board profile names.
  ThoroughRefreshPanel,
};

enum class SettingAction : uint8_t {
  None,
  RemapFrontButtons,
  ButtonActionsOverview,
  GestureActionsOverview,
  CustomiseStatusBar,
  DownloadFonts,
  ClockSettings,
  KOReaderSync,
  OPDSBrowser,
  Network,
  ClearCache,
  ScreenRepair,
  CalibrateDisplay,
  CheckForUpdates,
  SdFirmwareUpdate,
  AllFiles,
  Language,
  KeyboardLayouts,
  SystemInfo,
  BootDiagnostics,
  FontScalingTest,
  DetectTimezone,
  SyncTime,
  Weather,
  ReadingStats,
  DictionarySelect,
  SleepTimeoutPicker,
  RefreshFrequencyPicker,
  KOSyncOnClosePicker,
  KOSyncIntervalPicker,
  FrontlightBrightnessPicker,
  FrontlightWarmthPicker,
  SwitchToUsbDrive,
  BleRemote,
  ReadingProfiles,
  Submenu,
};

struct SettingInfo {
  StrId nameId;
  SettingType type;
  uint8_t CrossPointSettings::* valuePtr = nullptr;
  // Where a row's options come from:
  //
  //   enumValues        -- StrId references, localized through I18N.get(). The normal case.
  //   enumLiteralLabelFn -- for options whose text is not a translatable phrase and is known at
  //                         compile time: literals in flash. It EXTENDS enumValues, so a row can
  //                         carry translated options and literal ones side by side. See its own
  //                         note below.
  //   enumCountFn/enumLabelFn -- options read when asked, for lists that follow live state or come
  //                              from the SD card: a point size ("14pt"), a font family. See
  //                              withDynamicOptions().
  //
  // Everything that displays, cycles or bounds options goes through getEnumOptionCount() /
  // getEnumOptionLabel(). Read a vector directly and a row using one of the other forms renders
  // blank and clamps to zero, which is how this has now failed twice.
  std::vector<StrId> enumValues;

  // For options that are not translatable text: the first enumValues.size()
  // options come from StrIds as usual, and the options at and after that index come from this
  // callback, which returns a pointer into flash. enumLiteralAt can put them earlier: the StrIds
  // before it come first, then the literals, then the rest of the StrIds (a line-spacing row is
  // Default, then its percentages, then Book's Style).
  //
  // Not a vector<std::string>: forEachSetting() rebuilds every row on every settings save AND load,
  // so the timezone row's 86 city names would mean 86 heap strings per call, for labels that are
  // string literals and never change.
  //
  // A FUNCTION rather than a const char* array for the same reason the settings rows are built
  // at runtime (see the note at the top of SettingsList.h): the array would
  // want a function-local static to assemble it, and the guard variable on first use pulls
  // __cxa_guard_acquire and a FreeRTOS mutex onto a stack that forEachSetting() is already deep
  // into, called as it is from inside SETTINGS.loadFromFile() at boot. A captureless lambda
  // decays to a plain function pointer, needs no storage at all, and cannot allocate.
  //
  using LiteralLabelFn = const char* (*)(uint8_t literalIndex);
  LiteralLabelFn enumLiteralLabelFn = nullptr;
  uint8_t enumLiteralCount = 0;
  // The option index the literals start at. Past enumValues (the default), they follow all of them.
  uint8_t enumLiteralAt = UINT8_MAX;

  // Adds flash-resident option labels, after the translated ones or from option `at` on. See
  // enumLiteralLabelFn.
  SettingInfo& withLiteralOptions(const LiteralLabelFn labelFn, const uint8_t count, const uint8_t at = UINT8_MAX) {
    enumLiteralLabelFn = labelFn;
    enumLiteralCount = count;
    enumLiteralAt = at;
    return *this;
  }

  // For options that follow live state. A font-size row lists the sizes of the
  // family selected right now, and that changes while the screen holding the row is open (choose a
  // family, then a size, in the same submenu). The other forms are filled in when the row is
  // built, so they would go on listing the previous family's sizes. And for options as many as the
  // card has: a font-family row holds none of the names, however many screens copy the row.
  //
  // Function pointers taking accessorCtx, for the same reason as the dynamic getter and setter
  // (no std::function heap). Wins over the other two forms when set. An option's number has 16 bits:
  // a card can hold more than 255 font families.
  using OptionCountFn = uint16_t (*)(const void* ctx);
  using OptionLabelFn = std::string (*)(const void* ctx, uint16_t index);
  OptionCountFn enumCountFn = nullptr;
  OptionLabelFn enumLabelFn = nullptr;

  SettingInfo& withDynamicOptions(const OptionCountFn countFn, const OptionLabelFn labelFn) {
    enumCountFn = countFn;
    enumLabelFn = labelFn;
    return *this;
  }

  // Where an option's value differs from its position. By default option i stores i; a row with these stores
  // enumValueOfOptionFn(i) instead, and its field's value v shows as option enumOptionOfValueFn(v) (-1: none of
  // them, which reads as option 0). A button action row uses them to leave out what the board cannot do without moving
  // any other option off its value (ButtonActionOptions.h). Function pointers, not a table, for the reason the literal
  // labels above are one. Every reader of an ENUM row's field goes through enumValueOf() / enumOptionOf().
  using OptionValueFn = uint8_t (*)(uint8_t option);
  using ValueOptionFn = int (*)(uint8_t value);
  OptionValueFn enumValueOfOptionFn = nullptr;
  ValueOptionFn enumOptionOfValueFn = nullptr;

  SettingInfo& withOptionValues(const OptionValueFn valueOfOption, const ValueOptionFn optionOfValue) {
    enumValueOfOptionFn = valueOfOption;
    enumOptionOfValueFn = optionOfValue;
    return *this;
  }
  // The value option `option` stores.
  [[nodiscard]] uint16_t enumValueOf(const uint16_t option) const {
    return enumValueOfOptionFn ? enumValueOfOptionFn(static_cast<uint8_t>(option)) : option;
  }
  // The option that stores `value`, -1 when none does.
  [[nodiscard]] int enumOptionOf(const uint16_t value) const {
    if (enumOptionOfValueFn) return enumOptionOfValueFn(static_cast<uint8_t>(value));
    return value < getEnumOptionCount() ? value : -1;
  }
  SettingAction action = SettingAction::None;

  struct ValueRange {
    uint8_t min;
    uint8_t max;
    uint8_t step;
  };
  ValueRange valueRange = {};

  const char* key = nullptr;             // JSON API key (nullptr for ACTION types)
  StrId category = StrId::STR_NONE_OPT;  // Category for web UI grouping
  bool obfuscated = false;               // Save/load via base64 obfuscation (passwords)
  SettingRequires requiredCapability = SettingRequires::Nothing;

  // Direct char[] string fields (for settings stored in CrossPointSettings)
  size_t stringOffset = 0;
  size_t stringMaxLen = 0;

  // Dynamic accessors (for settings stored outside CrossPointSettings, e.g. KOReaderCredentialStore).
  // Function pointers + opaque context avoid the heap allocation of std::function. Stateless
  // lambdas pass ctx=nullptr; captures must be hand-written as trampoline functions. See
  // DynamicEnumCtx / DynamicStringCtx factories below.
  using ValueGetterFn = uint16_t (*)(const void*);
  using ValueSetterFn = void (*)(void*, uint16_t);
  using StringGetterFn = std::string (*)(void*);
  using StringSetterFn = void (*)(void*, const std::string&);

  void* accessorCtx = nullptr;
  ValueGetterFn valueGetter = nullptr;
  ValueSetterFn valueSetter = nullptr;
  StringGetterFn stringGetter = nullptr;
  StringSetterFn stringSetter = nullptr;

  uint16_t callValueGetter() const {
    assert(valueGetter && "SettingInfo::callValueGetter requires a non-null valueGetter");
    return valueGetter(accessorCtx);
  }
  void callValueSetter(uint16_t v) const {
    assert(valueSetter && "SettingInfo::callValueSetter requires a non-null valueSetter");
    valueSetter(accessorCtx, v);
  }
  std::string callStringGetter() const {
    assert(stringGetter && "SettingInfo::callStringGetter requires a non-null stringGetter");
    return stringGetter(accessorCtx);
  }
  void callStringSetter(const std::string& v) const {
    assert(stringSetter && "SettingInfo::callStringSetter requires a non-null stringSetter");
    stringSetter(accessorCtx, v);
  }

  struct SubmenuData {
    StrId id = StrId::STR_NONE_OPT;
    std::vector<SettingInfo> items;
  };

  static void prepareSubmenus(std::vector<SettingInfo>& items, std::vector<SubmenuData>& submenuData);

  // Walks `items` and inserts a SettingInfo::Separator before each item whose subcategory
  // differs from the previous one — same rule used by SettingsActivity for the main tabs.
  // Existing separator rows preserve their own nameId as the running subcategory so a
  // manually placed Separator suppresses an immediate auto-insert for the same group.
  static void insertSubcategorySeparators(std::vector<SettingInfo>& items);

  // The list a screen shows: submenu rows lifted out first, then the headings inserted into what each
  // list is left holding. The other order strands headings in the list the rows moved out of, which
  // is why both screens that group their rows (SettingsActivity, MenuListActivity) call this and
  // not the two passes themselves.
  static void groupRows(std::vector<SettingInfo>& items, std::vector<SubmenuData>& submenuData);

  // What a copy of `rows` takes from the heap.
  static ScreenMemory::HeapNeed heapOfRows(const std::vector<SettingInfo>& rows) {
    const size_t block = rows.size() * sizeof(SettingInfo);
    size_t total = block;
    // cppcheck-suppress useStlAlgorithm ; std::accumulate would say the same in more words
    for (const SettingInfo& row : rows) total += row.enumValues.size() * sizeof(StrId);
    return {total, block};
  }

  SettingInfo& withObfuscated() {
    obfuscated = true;
    return *this;
  }

  static SettingInfo Toggle(StrId nameId, uint8_t CrossPointSettings::* ptr, const char* key = nullptr,
                            StrId category = StrId::STR_NONE_OPT) {
    SettingInfo s;
    s.nameId = nameId;
    s.type = SettingType::TOGGLE;
    s.valuePtr = ptr;
    s.key = key;
    s.category = category;
    return s;
  }

  static SettingInfo Enum(StrId nameId, uint8_t CrossPointSettings::* ptr, std::vector<StrId> values,
                          const char* key = nullptr, StrId category = StrId::STR_NONE_OPT) {
    SettingInfo s;
    s.nameId = nameId;
    s.type = SettingType::ENUM;
    s.valuePtr = ptr;
    s.enumValues = std::move(values);
    s.key = key;
    s.category = category;
    return s;
  }

  static SettingInfo Action(StrId nameId, SettingAction action) {
    SettingInfo s;
    s.nameId = nameId;
    s.type = SettingType::ACTION;
    s.action = action;
    return s;
  }

  // Attach a stateless display-value getter to an ACTION entry so it shows the current
  // value instead of ">>". ctx is passed through; nullptr for stateless lambdas.
  SettingInfo& withDisplayGetter(StringGetterFn fn, void* ctx = nullptr) {
    stringGetter = fn;
    accessorCtx = ctx;
    return *this;
  }

  static SettingInfo Value(StrId nameId, uint8_t CrossPointSettings::* ptr, const ValueRange valueRange,
                           const char* key = nullptr, StrId category = StrId::STR_NONE_OPT) {
    SettingInfo s;
    s.nameId = nameId;
    s.type = SettingType::VALUE;
    s.valuePtr = ptr;
    s.valueRange = valueRange;
    s.key = key;
    s.category = category;
    return s;
  }

  static SettingInfo String(StrId nameId, char* ptr, size_t maxLen, const char* key = nullptr,
                            StrId category = StrId::STR_NONE_OPT) {
    SettingInfo s;
    s.nameId = nameId;
    s.type = SettingType::STRING;
    s.stringOffset = (size_t)ptr - (size_t)&SETTINGS;
    s.stringMaxLen = maxLen;
    s.key = key;
    s.category = category;
    return s;
  }

  // Stateless variant of Toggle — for a flag whose authority is not a
  // CrossPointSettings field alone. The frontlight's on/off is one: the setter
  // must reach the hardware as well as the setting, or the light would only
  // follow the switch after a reboot.
  static SettingInfo DynamicToggle(StrId nameId, ValueGetterFn getter, ValueSetterFn setter, const char* key = nullptr,
                                   StrId category = StrId::STR_NONE_OPT) {
    SettingInfo s;
    s.nameId = nameId;
    s.type = SettingType::TOGGLE;
    s.valueGetter = getter;
    s.valueSetter = setter;
    s.key = key;
    s.category = category;
    return s;
  }

  static SettingInfo DynamicValue(StrId nameId, const ValueRange valueRange, ValueGetterFn getter, ValueSetterFn setter,
                                  const char* key = nullptr, StrId category = StrId::STR_NONE_OPT) {
    SettingInfo s;
    s.nameId = nameId;
    s.type = SettingType::VALUE;
    s.valueRange = valueRange;
    s.valueGetter = getter;
    s.valueSetter = setter;
    s.key = key;
    s.category = category;
    return s;
  }

  // Stateless variant — getter/setter are free/static functions with no captured state.
  static SettingInfo DynamicEnum(StrId nameId, std::vector<StrId> values, ValueGetterFn getter, ValueSetterFn setter,
                                 const char* key = nullptr, StrId category = StrId::STR_NONE_OPT) {
    SettingInfo s;
    s.nameId = nameId;
    s.type = SettingType::ENUM;
    s.enumValues = std::move(values);
    s.valueGetter = getter;
    s.valueSetter = setter;
    s.key = key;
    s.category = category;
    return s;
  }

  // Context-carrying variant — trampolines receive `ctx` as first argument and cast it back to
  // their concrete owner type.
  static SettingInfo DynamicEnumCtx(StrId nameId, std::vector<StrId> values, void* ctx, ValueGetterFn getter,
                                    ValueSetterFn setter, const char* key = nullptr,
                                    StrId category = StrId::STR_NONE_OPT) {
    SettingInfo s = DynamicEnum(nameId, std::move(values), getter, setter, key, category);
    s.accessorCtx = ctx;
    return s;
  }

  static SettingInfo DynamicString(StrId nameId, StringGetterFn getter, StringSetterFn setter,
                                   const char* key = nullptr, StrId category = StrId::STR_NONE_OPT) {
    SettingInfo s;
    s.nameId = nameId;
    s.type = SettingType::STRING;
    s.stringGetter = getter;
    s.stringSetter = setter;
    s.key = key;
    s.category = category;
    return s;
  }

  static SettingInfo DynamicStringCtx(StrId nameId, void* ctx, StringGetterFn getter, StringSetterFn setter,
                                      const char* key = nullptr, StrId category = StrId::STR_NONE_OPT) {
    SettingInfo s = DynamicString(nameId, getter, setter, key, category);
    s.accessorCtx = ctx;
    return s;
  }

  static SettingInfo Separator(StrId nameId) {
    SettingInfo s;
    s.nameId = nameId;
    s.type = SettingType::ACTION;
    s.isSeparator = true;
    return s;
  }

  // Where this row's value LIVES, for rows whose UI type does not carry a field pointer of its
  // own: a slider ACTION, chiefly, which is edited through SliderSetting rather than by toggling.
  //
  // Deliberately not `valuePtr`. That member means "the UI reads and writes this directly", and
  // getDisplayValue()/toggleValue() prefer it over a row's getter — so putting a field there
  // would shadow the live value of a dynamic row. This one is about storage only.
  //
  // Rows that declare it are saved and loaded by the generic loop in JsonSettingsIO like any
  // other field. Rows that do not, are not — which is how five slider rows came to need
  // hand-written serialisation lines, and how two of them (the frontlight levels) ended up with
  // none at all: they worked for a session and reset at the next boot.
  uint8_t CrossPointSettings::* persistPtr = nullptr;
  // Inclusive upper bound for a loaded value. Above it the compiled default is used instead,
  // which is the same protection the generic loop gives an ENUM via its option count.
  uint8_t persistMax = 100;

  // Declares where this row's value is stored and under what key. See persistPtr.
  SettingInfo& persisting(uint8_t CrossPointSettings::* field, const char* storageKey, const uint8_t maxValue = 100) {
    persistPtr = field;
    key = storageKey;
    persistMax = maxValue;
    return *this;
  }

  bool isSeparator = false;
  bool usesSelectorActivity = false;        // Confirm opens a full-screen selector instead of inline cycling
  StrId subcategory = StrId::STR_NONE_OPT;  // Triggers a separator row on first use and on change
  StrId submenu = StrId::STR_NONE_OPT;      // Routes item into a submenu; hidden from main list

  // Marks this entry as requiring a full-screen selector activity on Confirm
  // (instead of inline value cycling). The SettingsActivity / SettingsSubmenuActivity
  // intercept entries with this flag before toggleValue() is called.
  SettingInfo& withSelectorActivity() {
    usesSelectorActivity = true;
    return *this;
  }

  SettingInfo& withCategory(StrId cat) {
    category = cat;
    return *this;
  }

  // Inserts a separator row in the parent tab when this item's subcategory first appears or changes.
  SettingInfo& withSubcategory(StrId sub) {
    subcategory = sub;
    return *this;
  }

  // Hides this item from the parent tab and places it inside a SettingsSubmenuActivity instead.
  // All items sharing the same submenu StrId are grouped under one placeholder entry.
  SettingInfo& withSubmenu(StrId sub) {
    submenu = sub;
    return *this;
  }

  // Hide this setting on hardware that cannot do the thing it controls.
  // Default is SettingRequires::Nothing (always visible).
  SettingInfo& requiring(SettingRequires capability) {
    requiredCapability = capability;
    return *this;
  }

  // A row the settings screen lists only while this answers true: one that means something only in a mode another row
  // picks (Dark Mode's hours, under Scheduled). SettingsActivity asks again after each change it makes. Saved, loaded
  // and offered to the web settings either way. A plain function pointer, as the getters above.
  using ShownWhenFn = bool (*)();
  ShownWhenFn shownWhen = nullptr;
  SettingInfo& shownOnlyWhen(const ShownWhenFn fn) {
    shownWhen = fn;
    return *this;
  }

  // For internal use by SettingsActivity: placeholder entry that launches the submenu.
  static SettingInfo SubmenuEntry(StrId titleId) {
    SettingInfo s;
    s.nameId = titleId;
    s.type = SettingType::ACTION;
    s.action = SettingAction::Submenu;
    return s;
  }

  // Returns the localised title; separators are decorated automatically.
  [[nodiscard]] std::string getTitle() const;

  // Returns the current display value string (ON/OFF for toggles, enum label, numeric value, >>).
  [[nodiscard]] std::string getDisplayValue() const;

  // The boolean behind a TOGGLE row, read from wherever this row keeps it (a CrossPointSettings
  // field, or a dynamic getter for state the settings struct does not own -- the reading light
  // asks the hardware). Split out so the on-screen SWITCH and the ON/OFF text cannot disagree
  // about which is lit: getDisplayValue() reads it through here too. False for any other type.
  [[nodiscard]] bool getToggleState() const;

  // Toggles/cycles the underlying value for TOGGLE, ENUM, and VALUE types.
  // Does nothing for ACTION and STRING types (callers handle those separately).
  // Marked const because it mutates the external SETTINGS global (via valuePtr),
  // not the SettingInfo itself.
  void toggleValue() const;

  // --- ENUM option accessors, used by the full-screen EnumSelectionActivity ---
  // These mirror the read/write logic in getDisplayValue()/toggleValue() but expose
  // the option set directly so a list selector can render every choice and jump to
  // one, instead of cycling. All are no-ops / empty for non-ENUM types.

  // Number of selectable options (0 for non-ENUM).
  [[nodiscard]] uint16_t getEnumOptionCount() const {
    if (type != SettingType::ENUM) return 0;
    if (enumCountFn) return enumCountFn(accessorCtx);
    return static_cast<uint16_t>(enumValues.size() + enumLiteralCount);
  }

  // The option's label as a BORROWED pointer, or nullptr when this row makes its labels as they
  // are asked for (withDynamicOptions()) and there is no such pointer to hand out.
  //
  // For the one caller that can use a borrowed pointer and would otherwise pay to copy: the web
  // settings API passes these straight to ArduinoJson, which stores a const char* by reference
  // but copies a std::string. Going through getEnumOptionLabel() there would copy every option
  // of every enum row into the document -- around 1.7 KB for the timezone row's 86 names alone,
  // where before it stored 86 pointers into flash. Everything else should use
  // getEnumOptionLabel() and not think about lifetimes.
  [[nodiscard]] const char* getEnumOptionFlashLabel(uint16_t index) const {
    if (type != SettingType::ENUM || enumLabelFn) return nullptr;
    const size_t literalAt = std::min<size_t>(enumLiteralAt, enumValues.size());
    if (index < literalAt) return I18N.get(enumValues[index]);
    const size_t literal = index - literalAt;
    if (enumLiteralLabelFn && literal < enumLiteralCount) return enumLiteralLabelFn(static_cast<uint8_t>(literal));
    if (literal < enumLiteralCount) return nullptr;
    const size_t translated = index - enumLiteralCount;
    if (translated < enumValues.size()) return I18N.get(enumValues[translated]);
    return nullptr;
  }

  // Localised label for option `index` (empty if out of range or non-ENUM).
  [[nodiscard]] std::string getEnumOptionLabel(uint16_t index) const {
    if (type != SettingType::ENUM) return {};
    if (enumLabelFn) return index < getEnumOptionCount() ? enumLabelFn(accessorCtx, index) : std::string{};
    const char* flash = getEnumOptionFlashLabel(index);
    return flash ? std::string(flash) : std::string{};
  }

  // Currently selected option index (0 if unreadable).
  [[nodiscard]] uint16_t getEnumSelectedIndex() const {
    if (type != SettingType::ENUM) return 0;
    uint16_t value;
    if (valuePtr)
      value = SETTINGS.*(valuePtr);
    else if (valueGetter)
      value = callValueGetter();
    else
      return 0;
    if (!enumOptionOfValueFn) return value;  // unbounded, as it always read: the pickers bound it themselves
    const int option = enumOptionOfValueFn(static_cast<uint8_t>(value));
    return option < 0 ? 0 : static_cast<uint16_t>(option);
  }

  // Writes the selected option index through the same path getDisplayValue() reads.
  void setEnumSelectedIndex(uint16_t index) const {
    if (type != SettingType::ENUM) return;
    if (index >= getEnumOptionCount()) return;
    if (valuePtr)
      SETTINGS.*(valuePtr) = static_cast<uint8_t>(enumValueOf(index));
    else if (valueSetter)
      callValueSetter(enumValueOf(index));
  }
};

// Both passes work in the list itself. They used to fill a second one beside it, and under -fno-exceptions a block the
// heap does not have is a restart: the X3 restarted here with 24 KB free, opening Settings.
inline void SettingInfo::prepareSubmenus(std::vector<SettingInfo>& items,
                                         std::vector<SettingInfo::SubmenuData>& submenuData) {
  struct Opened {
    StrId id;
    size_t placeholderAt;  // where the row that opens it landed
    size_t firstRow;       // its first row that came from this list
  };
  std::vector<Opened> opened;

  size_t kept = 0;  // never past the row being read: a submenu's placeholder takes the place of its first row
  for (size_t i = 0; i < items.size(); ++i) {
    const StrId submenuId = items[i].submenu;
    if (submenuId == StrId::STR_NONE_OPT) {
      if (kept != i) items[kept] = std::move(items[i]);
      ++kept;
      continue;
    }

    auto it = std::find_if(submenuData.begin(), submenuData.end(),
                           [submenuId](const SubmenuData& d) { return d.id == submenuId; });
    if (it == submenuData.end()) {
      submenuData.push_back({submenuId, {}});
      it = submenuData.end() - 1;
    }
    const bool first =
        std::none_of(opened.begin(), opened.end(), [submenuId](const Opened& o) { return o.id == submenuId; });
    if (first) {
      opened.push_back({submenuId, kept, it->items.size()});
      const auto rows = std::count_if(items.begin() + i, items.end(),
                                      [submenuId](const SettingInfo& row) { return row.submenu == submenuId; });
      it->items.reserve(it->items.size() + rows);
    }
    items[i].submenu = StrId::STR_NONE_OPT;
    it->items.push_back(std::move(items[i]));
    if (first) items[kept++] = SettingInfo::SubmenuEntry(submenuId);
  }
  items.erase(items.begin() + kept, items.end());

  for (const Opened& submenu : opened) {
    auto& rows = std::find_if(submenuData.begin(), submenuData.end(), [&submenu](const SubmenuData& d) {
                   return d.id == submenu.id;
                 })->items;
    const auto firstRow = rows.begin() + submenu.firstRow;

    // The placeholder takes its first row's subcategory unless another row behind it names a
    // different one -- the shape of "Refresh", "Front light" or "Reader Font", where the heading
    // is really about the row that opens the submenu. The first row alone names it there, as a
    // heading is named everywhere else (and read by the web page): on the row its section starts
    // at. Requiring EVERY row to name it left those headings below their submenus, over the next
    // row of the section that stayed in the tab.
    //
    // The gesture rows are the other shape: one submenu holding four groups (swipes, taps, long
    // taps, multi-touch). Inheriting from the first of them put a "Swipes" heading over a row
    // that leads to all twenty gestures, and left the other three headings behind in the parent
    // tab with nothing under them once their rows had moved into the submenu. The grouping
    // describes the children, so it belongs to the submenu, not to the row that opens it.
    const StrId heading = firstRow->subcategory;
    const bool noneDisagree = std::all_of(firstRow, rows.end(), [heading](const SettingInfo& child) {
      return child.subcategory == heading || child.subcategory == StrId::STR_NONE_OPT;
    });
    items[submenu.placeholderAt].subcategory = noneDisagree ? heading : StrId::STR_NONE_OPT;
    // A heading the placeholder took describes it, so it is not repeated inside the submenu, under the submenu's own
    // title. Only these copies lose it: the web page reads the rows from forEachSetting().
    if (noneDisagree) {
      std::for_each(firstRow, rows.end(), [](SettingInfo& child) { child.subcategory = StrId::STR_NONE_OPT; });
    }

    // Carry the grouping INTO the submenu, which is the list the rows actually appear in.
    // SettingsSubmenuActivity has always known how to draw separator rows; nothing ever put any
    // in front of it. Re-running over a list that already has them is harmless: the pass tracks
    // an existing separator as the running heading rather than adding a second one.
    insertSubcategorySeparators(rows);
  }
}

inline void SettingInfo::groupRows(std::vector<SettingInfo>& items, std::vector<SubmenuData>& submenuData) {
  prepareSubmenus(items, submenuData);
  insertSubcategorySeparators(items);
}

inline void SettingInfo::insertSubcategorySeparators(std::vector<SettingInfo>& items) {
  // Whether `item` needs a heading put before it, `running` being the one the rows before it stand under.
  const auto startsGroup = [](const SettingInfo& item, StrId& running) {
    const StrId heading = item.isSeparator ? item.nameId : item.subcategory;
    if (!item.isSeparator && (heading == StrId::STR_NONE_OPT || heading == running)) return false;
    running = heading;
    return !item.isSeparator;
  };

  StrId running = StrId::STR_NONE_OPT;
  const auto headings =
      std::count_if(items.begin(), items.end(), [&](const SettingInfo& item) { return startsGroup(item, running); });
  if (headings == 0) return;
  // To the size needed, not doubled as an insert would grow it.
  items.reserve(items.size() + headings);
  running = StrId::STR_NONE_OPT;
  for (size_t i = 0; i < items.size(); ++i) {
    if (!startsGroup(items[i], running)) continue;
    items.insert(items.begin() + i, SettingInfo::Separator(running));
    ++i;  // onto the row itself
  }
}
