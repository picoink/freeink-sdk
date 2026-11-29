#pragma once
#include "CalibrationPatternData.h"
#include <FreeInkUI.h>

namespace freeink::calibration {
// Decode one packed row into a bounded stack buffer. No full decoded image;
// the immutable run data is mapped directly from firmware flash.
template<class Target> inline void draw(Target& target) {
  const uint16_t* run=Runs;
  uint8_t row[Width/2];
  for(int16_t y=0;y<Height;++y) {
    int x=0;
    while(x<Width) {
      const uint16_t encoded=*run++;
      const uint8_t level=encoded&15;
      for(unsigned n=encoded>>4;n;--n,++x) {
        if(x&1)row[x/2]|=level;
        else row[x/2]=uint8_t(level<<4);
      }
    }
    // Equal source/destination sizes preserve every original pixel and level.
    const int top=int(y)*target.logicalHeight()/Height;
    const int bottom=int(y+1)*target.logicalHeight()/Height;
    if(bottom==top)continue;
    target.bitmap({0,int16_t(top),target.logicalWidth(),int16_t(bottom-top)},{row,Width,1,freeink::ui::BitmapFormat::Gray4},
                  freeink::ui::BitmapMode::Stretch);
  }
}
}
