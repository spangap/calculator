# calculator — Basic, Scientific and Programmer, on the screen and in the browser

```
key pressed (tap, keyboard, paste)   → Calc::press(id)     the engine edits the expression
 ↓
the expression so far                → preview()           shown dim under it while typing
 ↓ '='
evaluate(expression)                 → answer | error      answer large, expression dim above it
 ↓ another key
operator / postfix                   → continue from the answer
digit / function / constant          → start a new expression
 '=' again                           → repeat the last operation on the answer
```

A calculator in three modes. **Basic** is the four-function keypad with
percent. **Scientific** adds trigonometry (degrees, radians or gradians —
400 to the circle — hyperbolic, inverses), logarithms, powers and roots, factorial, scientific notation, a
memory and the previous answer. **Programmer** works in 8-, 16-, 32- or 64-bit
two's-complement integers, shows every value in hex, decimal, octal and binary
at once, and has the bitwise operators, shifts and rotates.

It is two apps over one engine: a launcher app on the device screen (with
[spangap-lcd](../spangap-lcd) in the build) and a Dock window in the browser.
Each calculates on its own; nothing passes between them. The engine is written
twice — C++ for the device, TypeScript for the browser — and both are tested
against the same vectors, so the two give the same answers digit for digit.

Add it to a build with `--with spangap/calculator`, or list it in a
buildable's `additional_installs:`. On a build without the screen the browser
window is all there is.

## How it calculates

You type an **expression**, and what you see is what is evaluated: `2+3×4` is
14, `(2+3)×4` is 20. While you type, the answer so far shows dim under the
expression; `=` makes it the answer.

- **Precedence**, lowest first: `+ −`, then `× ÷ mod`, then implied
  multiplication, then a leading minus, then `^` and `yroot` (right to left:
  `2^3^2` is 512), then the postfix `! % ² ³ ⁻¹`. So `−2^2` is −4, and `1÷2π`
  is 1÷(2π) — implied multiplication binds tighter than `÷`.
- **Brackets** close themselves: `=` on `sin(30` is `sin(30)`.
- **Implied multiplication**: `2π`, `2(3+4)`, `(1+1)(2+2)`, `2sin(30)`.
- **Percent** is a hundredth, except as the right side of `+` or `−`, where it
  is that share of the left: `50+10%` is 55, `200×10%` is 20.
- **Answers** show 15 significant digits, positionally from 1E−7 up to 1E15
  and in scientific notation (`1.5E20`) outside that. A sum that cancels to
  within rounding of zero is zero (`0.1+0.2−0.3` is 0); `sin(180°)` is 0 and
  `tan(90°)` is an error, not 1.6E16.
- **Continuing** from an answer: an operator or a postfix key continues it
  (the answer is shown at 15 digits but carried at full precision, so
  `1÷3 = × 3 =` is 1); a digit, function, constant or bracket starts afresh.
  `=` again repeats the last operation: `2 × 3 = = =` is 6, 18, 54.
- **Errors** — *Syntax error*, *Can't divide by 0*, *Invalid input* (outside a
  function's domain: `√(−1)`, `ln(0)`, `sin⁻¹(2)`), *Overflow* — show in place
  of the answer and leave the expression to fix.
- **mod** in Basic/Scientific takes the sign of the divisor (`−7 mod 3` is 2);
  `x!` of a non-integer is Γ(x+1).

**Programmer** evaluates in the word size chosen, wrapping on overflow as the
hardware does. Lowest precedence first: `OR NOR`, `XOR`, `AND NAND`,
`<< >> RoL RoR`, `+ −`, `× ÷ mod`, then `−` and `NOT` in front. Division
truncates toward zero and `mod` takes the sign of the dividend, as in C. With
**signed** on, decimal reads the word as two's complement and `>>` shifts the
sign in; with **unsigned**, it does not. Typing a digit that would overflow the
word, or one the base does not have, does nothing. Changing the base rewrites
the expression's numbers in the new base; changing the word size truncates
them.

## The keys

```
Basic        Scientific (beside or above the numpad)      Programmer
AC ⌫  %  ÷   2nd  (    )    Ans                             A   B   C   AND
7  8  9  ×   sin  cos  tan  π      2nd: sin⁻¹ cos⁻¹ tan⁻¹ e  D   E   F   OR
4  5  6  −   ln   log  √x   xʸ     2nd: eˣ  10ˣ  ³√x  ʸ√x    <<  >>  NOT XOR
1  2  3  +   x²   1/x  x!   EE     2nd: x³  |x|  log₂ mod    RoL RoR NAND NOR
±  0  .  =   hyp  MC   MR   M+     2nd: M−                   (   )   mod Ans
```

`2nd` shifts the Scientific keys to the functions above for one key; `hyp`
makes the next `sin cos tan` hyperbolic (with `2nd`, their inverses). `±`
negates the number being typed, or the answer. `⌫` takes back the last key —
a whole `sin(` at once — and held, clears everything; after an answer it
clears. `EE` starts an exponent: `1 EE − 3` is `1E−3`. `MR` puts the memory
into the expression, `M+`/`M−` add the answer (or the expression so far) to
it, `MC` clears it; an amber **M** shows while it holds anything. In
Programmer, `%` and `.` are off and the digits a base lacks are dimmed.

### From a keyboard

| Key | Basic / Scientific | Programmer |
|---|---|---|
| `0`–`9` | digits | digits |
| `a`–`f` | — | hex digits |
| `+ - * /` | `+ − × ÷` (`x` is `×` too) | `+ − × ÷` |
| `( )` | brackets | brackets |
| Enter, `=` | `=` | `=` |
| Backspace | `⌫` | `⌫` |
| Delete (browser: Esc too) | AC | AC |
| `. ,` | decimal point | — |
| `^ ! %` | power, factorial, percent | `^` XOR, `%` mod |
| `& \| ~ < >` | — | AND, OR, NOT, <<, >> |
| `p e E` | π, e, EE | — |
| `s c t l g r a` | sin cos tan ln log √ Ans | — |

On the device the keys of a hardware keyboard (the T-Deck's) type straight in;
Esc stays the shell's Back.

## On the device screen

The app is **Calculator** in the launcher. The display shows the mode pills
(Basic, Sci, Prog), the mode's settings — DEG/RAD/GRAD in Scientific, the word size
and signed/unsigned in Programmer, each a tap to change — and ≡ for the
history. Below it, the keys fill what is left of the screen: the function block
beside the numpad on a wide screen, above it on a tall one. On a screen under
300 lines tall it takes the status bar's rows too.

Programmer shows HEX, DEC, OCT and BIN rows under the expression; the
highlighted one is the base you type in, and a tap on another switches to it.

The **history** holds the last 50 calculations, newest first; tap one to bring
its answer back as the current answer. Basic on a wide screen keeps it beside
the numpad; otherwise ≡ opens it over the keys, and Back closes it. The
history, memory and current expression stay for as long as the device is up,
across closing the app; they do not survive a restart.

## In the browser

**Calculator** in the Dock opens a window that lays itself out by its own
shape: the function block beside the numpad once the window is about as wide
as it is tall, the history beside the keys when there is room for it and over
them when not. Programmer adds a row of bit switches when the window is tall
enough — click a bit to flip it in the value shown. Click the answer to copy
it; paste an expression to type it in. The window's keyboard is live while it
is the focused window.

The mode, angle unit, base, word size, signedness, memory and history are kept
in the browser's local storage, per browser.

## Storage

The device app remembers its modes in these persistent keys; nothing else is
stored, and nothing is read by any other straddle.

| Key | Values | Default | Meaning |
|---|---|---|---|
| `s.calc.mode` | `basic`, `sci`, `prog` | `basic` | the mode last used |
| `s.calc.angle` | `deg`, `rad`, `grad` | `deg` | Scientific's angle unit |
| `s.calc.base` | `16`, `10`, `8`, `2` | `10` | Programmer's input base |
| `s.calc.word` | `64`, `32`, `16`, `8` | `64` | Programmer's word size in bits |
| `s.calc.signed` | `1`, `0` | `1` | Programmer's decimal is two's complement |

The browser keeps its own in local storage under `calculator.prefs` and
`calculator.history`.

## Tests

Both engines run [`test/vectors.txt`](test/vectors.txt) — expressions with
their answers, and key sequences with the display they leave:

```sh
node --experimental-strip-types browser/test/vectors.test.ts
cd esp-idf/test/host && g++ -std=c++17 -fno-exceptions -Wall -Wextra -I../../include \
    test_engine.cpp ../../src/calc_engine.cpp -o /tmp/test_engine && /tmp/test_engine ../../../test/vectors.txt
```

Maintainer detail is in [INTERNALS.md](INTERNALS.md).
