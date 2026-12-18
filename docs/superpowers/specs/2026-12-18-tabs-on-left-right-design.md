# Left / Right switch tabs on four-key boards: design

Discussion #1174 (X3): in Settings, short Left/Right step through the rows, which Up/Down already do,
so reaching another tab means climbing back to the tab bar first. On a board whose Left, Right, Up and
Down are all keys of their own, the second stepping pair adds little; switching tabs with it does.

## Decided (2026-12-18)

- **Boards:** only where `HalCapabilities::hasFourDirectionKeys()` holds (X3, X4, X4 Classic). On the
  other boards Left/Right are hint boxes on a touch screen, where a tab is one tap away; they keep the
  default stepping pair.
- **Screens:** every `TabbedUiListActivity` (Settings, the reader menu, Reading Stats' book list), since
  the button scheme is the base class's.
- **Short Left / Right:** previous / next tab, wrapping, opening the tab where it was left: the same
  command as a long Up/Down (`TabPrev` / `TabNext`, `switchTab()`). A double press moves two tabs, as it
  makes two steps on the default pair.
- **Long Left / Right:** unchanged, page back / forward with hold-repeat.
- **Long Up / Down:** unchanged, still switch tabs (user's decision: no habit breaks, same as touch
  boards).
- **Hints:** the front Left/Right boxes name the tab they go to after the page glyph: `« Display`,
  `» Controls`. The glyph keeps meaning "hold to page".
- **Declared pairs** still replace the default pair; no tabbed screen declares one today.

## Approaches considered

1. **A grammar shape flag (chosen).** `ListDeclaration` / `ListGrammar::Shape` gain one flag;
   `TabbedUiListActivity` sets it from the capability. The rule lives in `ListGrammar`, where the
   host tests pin every other rule, and the hint text comes from the same `labelsFor()` call.
2. **Each tabbed screen declares a Left/Right action pair.** Reuses R2 as is, but the declared label is a
   fixed `StrId` and cannot name the neighbouring tab, three screens repeat the wiring, and R2's rule
   that an action pair is per-row availability does not fit a list-wide move.
3. **All boards.** Simpler (no capability), but changes touch boards nobody asked about, where the T5S3's
   Left box is one of its few ways to step up.

## Left to the builder

Names of the flag and the host hook, and the test cases, within the rules above.
