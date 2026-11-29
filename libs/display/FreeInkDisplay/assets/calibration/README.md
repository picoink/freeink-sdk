# Metalio calibration source

`margin_calibration.png` is the unmodified 684 x 1216, 16-level image from
[Metalio-E-INK4-Plus](https://github.com/CloudZao/Metalio-E-INK4-Plus/blob/7cfae83fba5fbaf6c4f4388553c0406e989509e0/main/assets/embedded/margin_calibration.png).
Source commit: `7cfae83fba5fbaf6c4f4388553c0406e989509e0`.
Git blob: `368708a886850738fd53d03026a516892bd3be83`.
The firmware distributes the original MIT notice in `licenses/Metalio-MIT.txt`.
Run `python3 tools/build_calibration_pattern.py` from the FreeInkDisplay library
to regenerate the packed rows (requires Pillow). The firmware draws directly
from flash using 342 bytes of row scratch. Matching displays preserve each
source pixel; other dimensions scale the reference to the available surface.
