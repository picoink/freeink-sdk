#if FREEINK_DEVICE_METALIO_EINK4_PLUS || FREEINK_DEVICE_PICOINK_PRO
#include <E0470Reading.h>
#include <ResourceMemory.h>
#include <epdiy.h>
#include "e0470_gl4.h"

namespace freeink {
const EpdWaveform* e0470ReadingGl4() {
  static EpdWaveformPhases phases{};
  static const EpdWaveformPhases* ranges[]{&phases};
  static const EpdWaveformMode mode{MODE_GL16, 1, ranges};
  static const EpdWaveformMode* modes[]{&mode};
  static const EpdWaveformTempInterval interval{0, 50};
  static const EpdWaveform waveform{1, 1, modes, &interval};
  if (phases.luts) return &waveform;

  const EpdWaveformPhases* source = nullptr;
  for (int i = 0; i < MY_WAVEFORM.num_modes; ++i) {
    if (MY_WAVEFORM.mode_data[i]->type == MODE_GL16)
      source = MY_WAVEFORM.mode_data[i]->range_data[0];
  }
  using Row = uint8_t[16][4];
  auto* data = static_cast<Row*>(resources::Memory::get().allocate(
      E0470_GL4_SOURCE_PHASES * sizeof(Row), resources::Category::System, 0,
      resources::Lifetime::System));
  if (!data) return nullptr;
  const auto count = e0470_gl4_build(source, data);
  if (count != E0470_GL4_PHASES) {
    resources::release(data);
    return nullptr;
  }
  phases = {count, reinterpret_cast<const uint8_t*>(data), nullptr};
  return &waveform;
}
}
#endif
