# Read Pico

Select `FREEINK_DEVICE_READ_PICO=1` and link `BoardReadPico` and the pinned
EPDiy submodule. The `read_pico` environment in `platformio.sample.ini` uses
Arduino-ESP32 4, ESP-IDF 6.1, 16 MiB QIO flash and 8 MiB octal PSRAM. The
Read Pico profile uses the factory octal PSRAM setting of 120 MHz, a 64 KiB
data cache and 64-byte cache lines. The board owns the Zbit ZB25VQ128 volatile
HPM enable table. From the consuming firmware directory, run
`python3 freeink-sdk/tools/read-pico/framework.py` before `pio run -e read_pico`.
The builder installs its toolchain privately and exports the S3 libraries to
`.tools/read-pico-libs`. The application header remains compatible with the
existing bootloader.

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
before the LCD starts scanning. Two producers fill the inactive PSRAM wire
image while GDMA scans its immutable predecessor. The driver writes back cache
lines before publishing the descriptor chain, checks end-of-frame and reuses
identical phases. The board releases panel power after eight idle seconds or
when entering sleep.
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
| Three bezel keys | Left and right deliver previous/up and next/down on release. Releasing the middle key after a short tap delivers Back immediately. Holding the middle key until the configured Home hold threshold requests the launcher once and consumes the release. PicoInk sets this threshold to 500 ms. Overlapping bezel contacts are ignored until lift. |
| Physical power key | `InputManager` and `PowerManager` read the CW32 debounced key state. The PMU supervises soft sleep, power-off and power-on. |
| CW32L010 | `BatteryMonitor`, `Rtc`, and `PowerManager` share the PMU transport. It reports voltage, estimated charge and charger state. The RTC supports UTC and a one-shot alarm from 10 seconds to 31 days. `ReadPicoHardware.h` exposes the red/white indicator override and release. The complete command and diagnostics interface is in `read_pico_pmu.h`. |
| FCA9555 and SY7636A | The board owns I²C0 on GPIO39/40 at 400 kHz. Low-level register, rail, temperature and expander diagnostics are available through `read_pico_board.h`. |
| SC7A20H | `Imu` exposes acceleration in the device frame and a motion interrupt on GPIO1. Use the borrowed board sensor handle with `sc7a20h_lab.h` for FIFO, tap, orientation and free-fall. |
| TF slot | `SDCardManager` drives 1-bit native SDMMC at up to 40 MHz on CLK38, CMD42 and D0 44. P0.6 of the FCA9555 is card detect. Standalone factory tools can use the reference `read_pico_sd.h` probe and remount interface as the sole SD host owner. |
| USB and BLE | `UsbMassStorage` switches the S3 internal PHY between Serial/JTAG and device OTG. Export either TF or internal FAT exclusively. `PageTurner` uses NimBLE-Arduino 2.6.0 Central for scanning, pairing, learning, reconnect and mapped input. |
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

The same unit completed the following driver checks on 2026-11-28.

| Interface | Observed on the board |
|---|---|
| USB and storage | macOS mounted a 31.3 GB TF volume and the 10.3 MB internal FAT separately. File writes, readback, host eject, CDC restoration and filesystem remount succeeded. The card-detect pin reported present. Removal fences raw I/O until previous handles close and the card is mounted again. The card-removal fence also has a host regression test. |
| CW32 power and charge | The PMU reported both active charging and inferred full on USB. Voltage, state of charge and frame validity were available. A relative alarm armed and cancelled successfully. A 15-second alarm woke the board after USB disappeared on suspend, with wake reason 6. A clock read returned the firmware's stored time. After the alarm wake the PMU reported its clock as unsynchronized. |
| Display power and scan | Both PMU and panel reported 1540 mV VCOM. PGOOD asserted and panel temperature was readable. Alternating bytes, walking bits and gray ramps completed at an instrumented pixel-clock setting of 18 MHz with zero DMA faults. DU completed 20 phases and GL16 completed 37. |
| CST836U, bezel and power key | Firmware revision 17 and valid touch reports were readable. Host tests cover position, contact tracking, release and the three bezel actions. The driver read the idle power key. |
| SC7A20H, FCA9555 and SY7636A | All five board I²C devices acknowledged. The accelerometer returned ID 0x11, version 40 and acceleration on all three axes. INT1 level on GPIO1 was readable. The expander and PMIC responded during card detection and rail sequencing. |
| LED and buzzer | The red and white overrides, indicator release and an 880 Hz tone command returned success. |
| BLE HID | The production S3 stack started, scanned and discovered advertising peers. The previous enable setting was restored. Physical remote pairing, learned key presses and reconnect require the intended remote. |

Electrical pin timing, optical gray levels, ghosting, current in sleep,
physical bezel/key presses, motion interrupt edges, unplugged charging state
and optical/acoustic output require observation at the board. The clock and
bus frequencies above are firmware readings or configuration values.

### Board initialization with EPDiy configuration, 2026-11-29

A Read Pico (ESP32-S3 rev 0.2) reported firmware ELF SHA-256
`2c0ef867d65825ff2824514a50bf7d355df23bf8744e4187d24c05de39fab5e0`
with SDK `39a545c` and EPDiy `f6d5c8c`. The first USB reset produced a ROM
boot message, then the diagnostic connection was lost. After reconnection,
the running application reported the expected hash and a mounted TF card.
Reader listed 23 books and reopened the saved EPUB position.

Serial-injected next and previous page keys moved the reader from page index
19 to 20 and back. Both 16-gray scans completed all 37 phases, with zero
scan faults or recovery attempts. The driver measured 411.161 ms and
410.987 ms of scan time. On returning to page index 19, the EPUB spine index
(26), character offset (3744) and framebuffer digest (`4b33d3bcdfbba335`)
all matched their values before the forward turn.
