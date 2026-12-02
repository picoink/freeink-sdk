#if FREEINK_E0470_PICKER
#include "EpdiyDriver.h"
#include <E0470Waveform.h>
#include <E0470Pulse.h>
#include <esp_heap_caps.h>
#include <cstring>

namespace freeink {
namespace {
struct FollowWaveform {
  uint8_t data[8][16][4]{};
  EpdWaveformPhases phases{};
  const EpdWaveformPhases* ranges[1]{&phases};
  EpdWaveformMode mode{MODE_DU, 1, ranges};
  const EpdWaveformMode* modes[1]{&mode};
  EpdWaveformTempInterval range{0,50};
  EpdWaveform waveform{1,1,modes,&range};
  explicit FollowWaveform(int count) {
    e0470_follow_lut_build(count,data);
    phases={count,&data[0][0][0],nullptr};
  }
};
EpdiyDriver& driver() { return static_cast<EpdiyDriver&>(epdiyDriver()); }
}
bool previewBusy() { return driver()._working.load(); }

bool previewBegin(PreviewState& s, EpdRect area, PreviewMode mode, int lineUs) {
  auto& d=driver();
  if (previewBusy() || !d._worker || !d._panelKnown || d._faulted || s.debt ||
      !d._cfg.readingWaveform || area.x<0 || area.y<0 || area.width<=0 || area.height<=0 ||
      area.width>epd_width()-area.x || area.height>epd_height()-area.y ||
      (area.x & 1) || (area.width & 1)) return false;
  if (lineUs && (mode==PreviewMode::Text24 || !d._cfg.readingTiming ||
      (lineUs!=14 && lineUs!=12 && lineUs!=10 && lineUs!=9))) return false;
  s={}; s.area=area; s.mode=mode; s.lineUs=lineUs;
  s.debt=static_cast<int8_t*>(heap_caps_calloc(area.width*area.height,1,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT));
  return s.debt!=nullptr;
}

bool previewSubmit(PreviewState& s,const uint8_t* binary,int stride) {
  auto& d=driver();
  if (previewBusy() || !s.debt || d._faulted || !d._panelKnown ||
      (binary && stride<s.area.width)) return false;
  // Front tracks the last requested binary target. Back changes only after
  // successful scans. Reversing an unfinished pixel resets its pulse budget.
  for (int y=0;binary && y<s.area.height;++y) {
    auto* dst=d._hl.front_fb+(s.area.y+y)*epd_width()/2+s.area.x/2;
    auto* debt=s.debt+y*s.area.width;
    for (int x=0;x<s.area.width;x+=2) {
      uint8_t levels=(binary[y*stride+x] ? 15 : 0) | (binary[y*stride+x+1] ? 240 : 0);
      const uint8_t changed=dst[x/2]^levels;
      if (!changed) continue;
      for (int i=0;i<2;++i) {
        const int mask=15<<(4*i);
        if (changed & mask) debt[x+i]=(levels & mask) ? -CONTINUOUS_LIGHT_PHASES : CONTINUOUS_DARK_PHASES;
      }
      dst[x/2]=levels;
      s.pending=true;
    }
  }
  s.metrics={};
  if (!s.pending) return true;
  d._previewJob=&s;
  d._jobReading=d._jobGray4=d._jobFull=false;
  d._queuedAt=micros(); d._working.store(true); xTaskNotifyGive(d._worker);
  return true;
}

EpdDrawError EpdiyDriver::scanPreview(PreviewState& s,int temp) {
  const auto a=s.area;
  const int width=epd_width();
  // Bound conversion to the changed strip. The row and column masks suppress
  // all other pixels while the existing LCD engine clocks every physical row.
  memset(_hl.dirty_lines,0,epd_height()*sizeof(bool));
  memset(_hl.dirty_columns,0,width/2);
  memset(_hl.dirty_columns+a.x/2,0xff,a.width/2);
  for (int y=0;y<a.height;++y) {
    auto* diff=_hl.difference_fb+(a.y+y)*width+a.x;
    auto* cells=s.debt+y*a.width;
    bool dirty=false;
    for (int x=0;x<a.width;++x) {
      diff[x]=e0470_pulse_difference(cells[x]);
      dirty |= cells[x]!=0;
    }
    _hl.dirty_lines[a.y+y]=dirty;
  }
  static FollowWaveform follow(8),single(1);
  const bool text=s.mode==PreviewMode::Text24;
  const bool continuous=s.mode==PreviewMode::Continuous;
  const auto* waveform=text ? _cfg.readingWaveform : continuous ? &single.waveform : &follow.waveform;
  auto mode=static_cast<EpdDrawMode>((text ? MODE_GL16 : MODE_DU)|MODE_PACKING_1PPB_DIFFERENCE);
  auto err=s.lineUs ? _cfg.readingTiming->begin(s.lineUs,_hl,temp) : EPD_DRAW_SUCCESS;
  if (err==EPD_DRAW_SUCCESS)
    err=epd_draw_base(epd_full_screen(),_hl.difference_fb,epd_full_screen(),mode,temp,
                      _hl.dirty_lines,_hl.dirty_columns,waveform);
  s.metrics=epd_metrics_get();
  const unsigned expected=text ? 24 : continuous ? 1 : 8;
  if (err==EPD_DRAW_SUCCESS && (s.metrics.completed!=expected || s.metrics.faults))
    err=EPD_DRAW_EMPTY_LINE_QUEUE;
  if (err==EPD_DRAW_SUCCESS && _cfg.railsReady && !_cfg.railsReady()) err=EPD_DRAW_POWER_FAULT;
  if (s.lineUs) _cfg.readingTiming->end(s.lineUs,err==EPD_DRAW_SUCCESS);
  if (err!=EPD_DRAW_SUCCESS) return err;
  s.pending=false;
  for (int i=0;i<a.width*a.height;++i) {
    s.debt[i]=continuous ? e0470_remaining_after_scan(s.debt[i]) : 0;
    s.pending |= s.debt[i]!=0;
  }
  if (!s.pending) {
    for (int y=a.y;y<a.y+a.height;++y) {
      const int pos=y*width/2+a.x/2;
      memcpy(_hl.back_fb+pos,_hl.front_fb+pos,a.width/2);
    }
  }
  return err;
}
void previewEnd(PreviewState& s) {
  if (!previewBusy()) { heap_caps_free(s.debt); s.debt=nullptr; }
}
}
#endif
