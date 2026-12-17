# calculator — internals

```
boot task   CalculatorApp (services:, when spangap-lcd)  → LcdApp::onInit installs the tile
lcd task    onCreate(root)    → loadSettings() once (s.calc.*), setFullscreen if < 300 lines, buildUi()
lcd task    buildUi()         → measure root → fonts from row heights → display + key blocks → refresh()
lcd task    key / LV_EVENT_KEY on the display → Calc::press(id) → refresh()
lcd task    mode pill         → setMode, storageSet → buildUi() via lv_async_call
browser     registerCalculator() → Dock app + self-mounted CalculatorWindow
browser     click / keydown (focused window) / paste → Calc.press(id) → Vue re-renders from the reactive Calc
```

Two rules hold the straddle together:

- **One engine, two languages.** `esp-idf/src/calc_engine.cpp` and
  `browser/src/lib/calc.ts` are the same design function for function — the
  lexer tables, the parser levels, the key tables, the state machine. A change
  to one is made to the other, and `test/vectors.txt` gets the case that shows
  it; both tests read that file. There is no generated code and no shared
  runtime: the browser does not ask the device to calculate.
- **The expression is the display text.** Keys append display forms
  (`sin(`, `sin⁻¹(`, ` AND `, `−`, `²`) and the lexer reads those same forms
  back; there is no token list beside the string. Editing rules (what a key may
  follow, what `⌫` takes back) are worked out from the string's tail.

## 1. Inventory

| Path | What |
|---|---|
| `straddle.yaml` | `CalculatorApp` service gated `when: spangap/spangap-lcd`; `registerCalculator` browser hook. No `requires:`. |
| `esp-idf/include/calc_engine.h`, `src/calc_engine.cpp` | The device engine: `evaluate`, the formatters, `group`, `class Calc`. No platform includes. Always compiled. |
| `esp-idf/conditional/spangap-lcd/` | `CalculatorApp` (`calculator_app.h`) and its LVGL UI (`calculator_lcd.cpp`). |
| `esp-idf/assets/lcd-icons/calculator.svg` | Launcher tile; also the Dock icon (the build copies `lcd-icons` into the SPA's `app-icons`). |
| `esp-idf/test/host/test_engine.cpp` | Host test of the C++ engine over the vectors. |
| `browser/src/lib/calc.ts` | The browser engine. |
| `browser/src/modules/calculator.ts` | `registerApp` + `registerWindowMount`. |
| `browser/src/panels/CalculatorWindow.vue` | The window. |
| `browser/test/vectors.test.ts` | Node test of the TS engine over the vectors. |
| `test/vectors.txt` | The shared vectors (format in its header). |

The straddle depends on one change outside it: spangap-lcd's UI font subset
(`scripts/lcd-fonts.py`) carries `− √ π ⁻ ʸ ˣ ₂`, which the keys and
expressions draw. Latin-1 already has `× ÷ ± ² ³ ¹`.

## 2. The engine

**Lexer.** Real mode matches, in order: brackets; function forms longest first
(`sinh⁻¹(` before `sinh(` before `sin(`), each consuming its `(`; a number
(`digits[.digits][E[±]digits]`, rejecting a number run straight into another
digit or point, so `1.2.3` is a syntax error rather than `1.2×0.3`); then the
word table (`yroot`, `mod`, `Ans`, `π`/`pi`, `e`, the postfixes, the operators
in Unicode and ASCII). `E` is only ever an exponent; `e` is only Euler's
number. Programmer matches the word table first, case-insensitively, and a
literal stops where a word starts — so `FFAND` reads `FF AND`, and the A and D
of `AND` are never digits. A digit the base lacks is a syntax error.

**Parser.** Recursive descent, levels as the README lists. Real values carry a
`pct` flag set by a final `%`; `+`/`−` read it to make `a + b%` mean
`a + a·b/100`. Integer values are held masked to the word as unsigned
(`maskInt`); signed readings (`toSigned`) happen only where they matter —
division, `mod`, `>>`, decimal display. In C++, `INT64_MIN ÷ −1` wraps to
`INT64_MIN` and `INT64_MIN mod −1` is 0, explicitly, because the hardware
operation traps.

**Errors in C++.** The platform builds without exceptions
(`CONFIG_COMPILER_CXX_EXCEPTIONS=n` in spangap-core's defaults), so `fail()`
records the first error in a file-static and the code returns at once only
where carrying on would loop (the lexer) or trap (integer division by zero);
elsewhere the evaluation runs to its end on a meaningless value and
`evaluate()` reports the recorded error. The TypeScript engine throws. The
static makes the C++ engine single-task, which it is: it runs on the lcd task.

**Numerics.**
- Display rounding is 15 significant digits (`%.14e` / `toExponential(14)`),
  which hides binary-fraction noise (`sin(30°)` is 0.49999999999999994).
- `addSnap`: a `+`/`−` result smaller than 1e−14 of the larger operand is 0.
- Degree and gradian trig share one path, parameterised by the units in a
  circle (360, 400). It reduces mod a circle (tan mod a half) and returns
  exact values at every multiple of an eighth of a circle — 0, ±1, ±√½, tan
  ±1 — with tan at a quarter an error. Radian sin/cos
  within 1e−15·max(1,|x|) of zero, for |x| > 0.1, is 0; tan is an error where
  cos snaps to 0.
- `n!` is an exact product for integers to 170 (171 overflows a double).
  Half-integers go by Γ(½) = √π and the recurrence, exact to the last digit;
  other non-integers use Lanczos (g = 7, n = 9), good to about 1e−15 — the same
  sum in both languages so the two agree.
- `yroot` takes odd roots of negatives (`(−32) yroot 5` is −2) and uses `sqrt`
  and `cbrt` for 2 and 3 so perfect powers come out exact.

**Formatting.** `formatReal` lays the 15 digits out positionally for decimal
exponents −7…14 and as `d.dddE±x` otherwise, with `−` (U+2212) for minus.
`realLiteral` is the shortest digit string that reads back as the same double
(`toExponential()` in JS; the first `%.{p}e` that round-trips through `strtod`
in C). `group()` inserts separators into display text: a literal is a digit
run touching no letter, so exponents and the hex letters of words are left
alone, and the fraction after a point is never grouped.

**The state machine** (`Calc`). The expression's tail is classified
(`kindOf`): empty, operand, binary operator, open (`(` or `NOT`), a unary
minus, or an exponent in progress. Every key consults it:

| Key | Rule |
|---|---|
| digit | after an answer, starts afresh; replaces a lone `0`; after `)`/constant/postfix writes `×` first; refuses past 20 digits, or past the word in Programmer |
| `.` | once per number, `0.` when no number is open, never in an exponent |
| binary op | after an answer, continues from it; at the start `0` is written first (`−` is a sign); after another operator replaces it, except `−` after `× ÷ ^` (a sign); after `(` only `−` |
| postfix | needs an operand; after an answer applies to it |
| function / constant / `(` | after an answer, starts afresh; a digit-led insert (`10^(`, a memory value) after a number writes `×` first |
| `)` | only with an open bracket and an operand before it |
| `±` | toggles `(−` before the number or constant at the end; negates an answer in place |
| `⌫` | removes the longest key form the expression ends with, else one code point; after an answer, clears |
| `=` | evaluates; closes open brackets in the shown expression; records the last top-level operator and its right side for `=` again; pushes history |

**Carrying an answer.** Continuing from an answer writes its 15-digit display
form into the expression and remembers the full double beside it (`carry`).
Evaluation substitutes the double while the expression still begins with that
text and the next character is not part of a number; `⌫` into it drops the
carry. That keeps the display honest and `1÷3×3` exact.

**2nd and hyp.** `keyNow()` maps a key through the 2nd table while 2nd is
latched; `press()` unlatches 2nd after any other key and hyp after the next
trig key. `keyLabel()` gives the UIs the face a key shows now. Programmer
ignores both.

**Mode switches.** Basic ↔ Scientific keep everything. Into or out of
Programmer clears the expression and converts `Ans` (truncated and masked one
way, read signed or not the other). `setBase` rewrites each literal of the
expression in the new base; `setWord` masks them.

## 3. The device app

Everything runs on the lcd task; there are no subscriptions and no worker. The
`Calc` and the settings-loaded flag are file-statics, so eviction loses only
the widgets: `onCreate` rebuilds from the same state. `onClose` nulls the
widget pointers, which every deferred callback checks.

**Layout** (`buildUi`) is computed from the root's content size after a layout
pass (the panel's height when fullscreen was asked for in the same `onCreate`,
since the shell grows the layer after). Wide means width ≥ 0.9 × height:
blocks side by side (8 × 5 keys), else stacked (4 × 10); Basic is 4 × 5, with
the history panel beside it when wide. The display takes 31% of the height
(46% in Programmer). Keys are flex-grown; fonts come from the geometry, not
from `lcdPx` alone, so a large panel gets large keys: digit labels at half the
key, function labels at the largest size where `cosh⁻¹` fits. Text lines pick
from a ladder of `lcdFont(UI, px)` sizes (each step 82% of the last) the
largest the text fits at, measured with `lv_text_get_size`; a text too long
even at the smallest sits right-aligned in a clipping box, so its start runs
off the left and the end of what was typed stays in view. Programmer's value
rows end their ladder with the 8 and 6 px MONO faces, which map to the crisp
bitmap fonts and are what a 64-bit binary needs; its base tags use MONO too
when the rows are under 18 px.

**Two heights, one display.** Basic/Scientific give the expression line and the
answer line `g_bigBoxH`/`g_smallBoxH` and swap them on `=`: the typed
expression is large with its preview small, and the answer large under a small
dim expression.

**Keys.** Each key is an `lv_button` styled by kind (digit, function,
operator, `=`, clear) with its label's colour inherited, so the button's
`CHECKED` (2nd/hyp latched) and `DISABLED` (a digit the base lacks; `%` and
`.` in Programmer) states recolour it. Keys fire on `LV_EVENT_SHORT_CLICKED`,
and `⌫` also on `LV_EVENT_LONG_PRESSED` (clear). `refresh()` re-reads every
label from `keyLabel()` and every state from the engine; it is cheap enough to
run after every key.

**Keyboard.** The display object is the app's member of the input group and
takes `LV_EVENT_KEY` (LVGL sends Enter as a key too). Focus is set 40 ms after
create and show by a one-shot `lv_timer` (not the ledger's `timer()`, which
would keep a pointer to a timer that deletes itself): the launcher tile that
opened the app takes the group on release, after the app's own handlers.

**Deferred work.** Anything that deletes the object whose event is running —
a mode pill rebuilding the UI, a history row closing the overlay, the
overlay's close button — goes through `lv_async_call`. Recall is deferred
whole, since a recall into another mode rebuilds.

**History.** `fillHistory` rebuilds the list only when the history's length or
newest entry changed. The overlay is a full-size child of the root with
`IGNORE_LAYOUT`; Back closes it (`onBack`), and a typed key closes it before
it is pressed.

## 4. The browser window

`reactive(new Calc())` makes the class instance the store: methods called
through the proxy mutate tracked state and the template re-renders. The one
exception is `progValue()`, which caches the last value that evaluated; it is
called on `toRaw(c)` with its inputs named as the computed's dependencies, so a
computed never writes what it reads.

Layout is by the window's own size (a `ResizeObserver` on the root): wide at
width ≥ 0.9 × height and over 420 px, history beside the keys over 520 px
(Basic) or 760 px, the bit grid over 560 px tall. Key text scales with
container query units (`cqmin`). Display lines are right-justified flex rows
with hidden overflow, so a long expression loses its start, not its end; their
font size is the line's maximum or what fits the text's length at a 0.56 em
advance, whichever is smaller.

The keyboard listens on `document` and acts only while this is the focused
window (`focusedWindowId`) and the target is not a text field, the same gate
the phone window uses. Ctrl/Meta/Alt chords are left alone; paste is read
character by character through `keyFor`. A typed key flashes its button.

`setInt` exists for the bit grid only: it puts a value up as the answer. The
device has no bit grid and the C++ engine no `setInt`.

## 5. Pitfalls

- **Keep the engines in step.** A rule added to one engine and not the other
  shows up as a device and a browser disagreeing. Add the vector first; both
  tests must pass.
- **`e` is not a digit.** Key ids are matched against `[0-9A-F]` exactly;
  lower-case `e` is Euler's number and must not reach the digit path.
- **No exceptions on the device.** Any new failure in the C++ engine that can
  loop or divide must return on the spot after `fail()`.
- **UTF-8 in C++.** `−`, `π`, `√`, `⁻¹` are multi-byte; tail checks use
  `endsWith` on whole forms, and the fallback `⌫` strips one code point, never
  one byte.
- **Glyphs.** A new key face or expression form outside Latin-1 and the
  subset above draws as a box on the device until spangap-lcd's UI subset
  carries it.
