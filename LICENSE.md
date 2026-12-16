# License

This repository, **calculator** (a Basic, Scientific and Programmer
calculator for the spangap device screen and browser), is released under the
**Apache License, Version 2.0**.

Full license text: <https://www.apache.org/licenses/LICENSE-2.0>

Copyright (c) 2026 by spangap project contributors.

## Third-party software

Nothing is vendored. The gamma function behind a non-integer `x!` uses the
published Lanczos coefficients for g = 7, n = 9 (Paul Godfrey's set), which are
numbers, not code.

The LCD half builds against LVGL (MIT) as supplied by
[spangap-lcd](../spangap-lcd); the browser half against Vue (MIT) and Quasar
(MIT) as supplied by the buildable's web interface.
