# Third-party notices

fpvforlaptap is free software under the GNU General Public License, version 2 only (LICENSE), without any warranty.
Its source code: https://github.com/jiwanlee0502-create/fpvforlaptap

It is fpvDROID 0.1.0 (https://github.com/Auburn/fpvDROID, GPL-2.0), changed on 2026-12-11 to run on Windows laptops,
and it contains:

| What | Where | License |
|---|---|---|
| [kepyur](https://github.com/gilankpam/kepyur) and [Play RX](https://github.com/scerstt/PlayRX), which fpvDROID is built on | native | GPL-2.0 |
| [wifi-sdr](https://github.com/snokvist/wifi-sdr) (changed) | third_party/wifi-sdr | GPL-2.0-only |
| [devourer](https://github.com/OpenIPC/devourer) (changed), with Realtek's driver code and firmware | third_party/wifi-sdr/external/devourer | GPL-2.0 |
| RTL8852AU register tables, after Linux's rtw89 and [rtl8852au](https://github.com/lwfinger/rtl8852au) | third_party/wifi-sdr/src/ax8852a_tables.h | GPL-2.0-only |
| [libusb](https://libusb.info) | third_party/libusb | LGPL-2.1-or-later |
| [Dear ImGui](https://github.com/ocornut/imgui), Copyright (c) 2014-2026 Omar Cornut | third_party/imgui | MIT, below |
| The HDZero OSD font of [hdzero-goggle](https://github.com/hd-zero/hdzero-goggle) (`mkapp/app/resource/OSD/FC/BTFL_000.bmp`, unmodified), Copyright (c) 2022 The HDZero Goggle Project | native/windows/BTFL_000.bmp | MIT, below |

## MIT License

```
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
