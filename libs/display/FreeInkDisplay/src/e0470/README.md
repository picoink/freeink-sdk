Waveform tables for the Metalio E-Ink4-Plus E0470A14-AF panel, copied unchanged
from the vendor firmware (CloudZao/Metalio-E-INK4-Plus,
main/boards/metalio-e-ink4-plus/display/waveforms, MIT).

`my_gray8_gc16.h` and `my_gray8_gl16.h` originate in wegooo-cell/read-pico-reader
(components/e0470_epaper_waveform) and are Apache-2.0; see `LICENSE.gray8`.

The SDK also uses these five source tables for the Read Pico E0470A01.
Its full, trimmed, eight-gray and proportional follow DU profiles are checked
against the pinned MindReset firmware. The follow DU algorithm is Apache-2.0.
[Read Pico source and validation](../../../../../docs/read-pico-support.md)
