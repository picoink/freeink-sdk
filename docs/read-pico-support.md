# Read Pico

Select `FREEINK_DEVICE_READ_PICO=1` and link `BoardReadPico` and the pinned
EPDiy submodule. The `read_pico` environment in `platformio.sample.ini` uses
Arduino-ESP32 4, ESP-IDF 6.1, 16 MiB QIO flash and 8 MiB octal PSRAM. The
prebuilt Arduino profile runs flash and PSRAM at 80 MHz. The BSP also carries
the Zbit ZB25VQ128 HPM table for a custom 120 MHz IDF build.

## Panel

| | Read Pico | Metalio E-Ink4-Plus |
|---|---|---|
| Panel | E0470A01, 1216 × 684 | E0470A14-AF, 1216 × 684 |
| Parallel output | ESP32-S3, 16 data pins, 152 active clocks per line at 2 bits per pixel | ESP32-S31, 8 data pins, 304 active clocks per line |
| EPD power | SY7636A with PGOOD on the FCA9555 and factory VCOM from the CW32 | TPS65185 |
| Scan timing | 18 MHz initial pixel clock, 701 total lines, explicit latch and trailing blanking | Metalio latch, blanking and border timing |

Both boards use the SDK's EPDiy framebuffer, differential refresh and E0470
waveform tables. Read Pico reads its per-unit VCOM before enabling the panel
rails. The Read Pico build prepares every row of a waveform phase in PSRAM
before the LCD starts scanning. The LCD DMA buffers stay in internal RAM.
Use the flash guard linker flags in `platformio.sample.ini` and call
`freeink::resources::coordinateFlashAccess()` after boot peripherals initialize
so that flash writes wait for any active scan. The BSP retains the vendor
full and fast scan timing profiles and continuous DU driver. The
`EpdiyConfig` takes a full waveform for panel conditioning and a trimmed
waveform for normal updates.

## Peripherals

| Device | SDK entry points and wiring |
|---|---|
| CST836U | `InputManager`, two contact IDs, GPIO43 interrupt and expander reset. The SDK maps portrait raw coordinates to the native panel. |
| Three bezel keys | From left to right the SDK maps the electrodes to previous/up, next/down and Home. A Home tap emits Back and a hold emits the Home action. Movement between the glass and bezel requires a lift before a new action. |
| Physical power key | `InputManager` and `PowerManager` read the CW32 debounced key state. The PMU supervises soft sleep, power-off and power-on. |
| CW32L010 | `BatteryMonitor`, `Rtc`, and `PowerManager` share the PMU transport. It reports voltage, estimated charge and charger state. The RTC supports UTC and a one-shot alarm from 10 seconds to 31 days. `ReadPicoHardware.h` exposes the red/white indicator override and release. The complete command and diagnostics interface is in `read_pico_pmu.h`. |
| FCA9555 and SY7636A | The board owns I²C0 on GPIO39/40 at 400 kHz. Low-level register, rail, temperature and expander diagnostics are available through `read_pico_board.h`. |
| SC7A20H | `Imu` exposes acceleration in the device frame and a motion interrupt on GPIO1. Use the borrowed board sensor handle with `sc7a20h_lab.h` for FIFO, tap, orientation and free-fall. |
| TF slot | `SDCardManager` drives 1-bit native SDMMC at up to 40 MHz on CLK38, CMD42 and D0 44. P0.6 of the FCA9555 is card detect. Standalone factory tools can use the reference `read_pico_sd.h` probe and remount interface as the sole SD host owner. |
| Buzzer | GPIO2. `Buzzer` supports tones. `read_pico_buzzer.h` exposes score playback, PWM/1-bit audio, duty mapping and diagnostics. Use one playback driver at a time. |

The board and peripheral sources were ported from MindReset's firmware. The
component license texts are in `libs/hardware/BoardReadPico/licenses`.
[Reference revision](https://github.com/MindReset/read_pico_firmware/tree/6a247cc94420b85c650b32a6b2c063a360070eee)

## Compilation and host validation

PicoInk builds both the Read Pico and Metalio environments. The SDK host tests
exercise touch orientation and ID tracking, bezel boundaries, release after
transport failures, power input, both parallel bus widths, prefill and scan
profile changes. The full, trimmed, eight-gray and follow DU table hashes are
compared with the pinned Read Pico reference, and the Metalio suite checks its
existing waveform hashes. The EPDiy host suite exercises the renderer with a simulated
LCD and queues. These checks run without an attached board.

## Hardware validation

On 2026-11-28, a Read Pico with ESP32-S3 rev 0.2, 16 MiB flash and 8 MiB
PSRAM booted PicoInk from a verified USB flash. Streaming the first GC16
phase with 32 or 126 rows prefilled exhausted a line queue at row 343 or 367
respectively. Preparing the whole phase produced a visible launcher. Serial
diagnostics reported `refresh_succeeded=true`, `scan_faults=0` and a mounted
TF card. The launcher discovered the Reader, Settings and Wallpaper packages
on internal storage.

Further hardware checks include factory VCOM, PGOOD and measured pixel clock,
grayscale and partial-refresh patterns, touch corners and all four keys, TF card
remount, acceleration and interrupt direction, battery and charge readings,
buzzer and indicator output, key and RTC wake, and current with ESP EN low.
