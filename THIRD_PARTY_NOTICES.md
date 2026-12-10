# Third-party notices

The [Unlicense](LICENSE) dedication covers only the original code in this repository. The parts below come from other projects and stay under their own licenses. If you redistribute this project, keep these notices and license files with it.

| Part | Where | Source | License | License text |
|---|---|---|---|---|
| no-OS-FatFS-SD-SDIO-SPI-RPi-Pico | `third_party/no-OS-FatFS/` | Carl J Kugler III (carlk3), https://github.com/carlk3/no-OS-FatFS-SD-SDIO-SPI-RPi-Pico | Apache-2.0 | `third_party/no-OS-FatFS/LICENSE` |
| FatFs | `third_party/no-OS-FatFS/ff15/` | ChaN, http://elm-chan.org/fsw/ff/ | FatFs license (BSD-style, 1 clause) | `third_party/no-OS-FatFS/ff15/LICENSE.txt` |
| AMOLED panel and touch init sequences, QSPI PIO approach | `board/amoled.c`, `board/qspi.pio`, `board/touch.c` | Waveshare, https://github.com/waveshareteam/RP2350-Touch-AMOLED-1.8 | Apache-2.0 | `third_party/LICENSE-waveshare-apache-2.0` |
| ES8311 codec register setup and audio PIO approach | `board/audio.c`, `board/audio.pio` | Waveshare 02-ES8311 example; Espressif ES8311 driver | MIT | below |
| Inter typeface (rendered into bitmaps) | `board/fonts_aa.c` | The Inter Project Authors, https://rsms.me/inter/ | SIL Open Font License 1.1 | `third_party/LICENSE-Inter-OFL.txt` |

## MIT License (ES8311 setup)

Portions of `board/audio.c` follow the ES8311 driver by Espressif Systems (Shanghai) Co., Ltd. and Waveshare's ES8311 example.

```
Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in
all copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
THE SOFTWARE.
```
