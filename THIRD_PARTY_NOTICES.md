# Third-party notices

## Klyro Captcha engine and widget

The Klyro Captcha C++ engine (`server/src/CaptchaPort.h`,
`server/src/CaptchaState.cpp`, `server/src/CaptchaObservation.cpp`,
`server/src/CaptchaDetection.cpp`, `server/src/CaptchaEngine.cpp` and the
related glue in `server/src/Captcha.h` and `server/src/Captcha.cpp`) and the
browser widget (`server/web/klyro-captcha.js`) are a line-by-line port and
adaptation of FCaptcha (https://github.com/WebDecoy/FCaptcha).

FCaptcha is distributed under the MIT License:

```text
MIT License

Copyright (c) 2025 WebDecoy

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## Rook engine (test/rook-engine branch)

The Klyro client renders the 3D world and its characters with Rook
(https://github.com/AsyncFinn/rook), vendored under `third_party/rook` on the
`test/rook-engine` branch. Rook is copyright the Rook Contributors and
licensed under the Apache License 2.0. The license and NOTICE files are kept
in `third_party/rook/LICENSE` and `third_party/rook/NOTICE`. See
`third_party/rook/KLYRO_BRIDGE.md` for the integration.
