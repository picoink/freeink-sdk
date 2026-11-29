#pragma once
#ifdef FREEINK_HOST
#include <HostRuntime.h>
#endif

// Native framebuffer DrawTarget — renders FreeInkUI with NO external graphics
// library. This is the default render path for SDK apps: it needs only a raw
// 1-bit framebuffer you already own (e.g. FreeInkDisplay::getFrameBuffer()), so
// nothing here depends on CrossPoint's GfxRenderer (that adapter,
// FreeInkUIGfxRenderer.h, stays an opt-in for firmwares that ship GfxRenderer).
// Being dependency-free, the exact same drawing code runs in host unit tests.
//
// Framebuffer convention (matches FreeInkDisplay): 1bpp, MSB-first (bit 7 is the
// leftmost pixel), row-major, `widthBytes` bytes per row. A SET bit is WHITE, a
// CLEAR bit is BLACK ink — i.e. clearScreen(0xFF) yields a white page.
//
// Text uses the bundled Noto Sans bitmap font (FreeInkUIFont.h). Every font
// slot defaults to it; call setFont() to swap in your own BitmapFont (see
// docs/freeink-ui.md and tools/gen_font.py for generating one from any TTF).
// Gray paints are reproduced on the 1-bit panel with an ordered Bayer dither;
// anti-aliased fonts (gen_font.py --alpha, BitmapFont::bpp == 4) reuse the
// same dither to reproduce glyph edge coverage.
//
// Orientation: the target draws in LOGICAL coordinates and rotates each pixel
// into the panel's native framebuffer at draw time, so apps lay out a screen in
// whatever orientation they intend without a separate rotated framebuffer. The
// constructor takes the PANEL's native dimensions; the 4-arg overload picks a
// sensible default — a landscape-native panel (width > height, e.g. the Xteink
// X3/X4) defaults to Portrait so a held-tall e-reader reads upright, while a
// portrait-native panel keeps its native orientation. Pass an explicit
// Orientation to the 5-arg overload to override (the rotation transforms match
// CrossPoint's GfxRenderer: Portrait = 90° CW).

#include <FreeInkUI.h>
#include <FreeInkUIFont.h>
#include <cstring>
#include <algorithm>

namespace freeink {
namespace ui {

// Runtime glyph provider consulted when the active BitmapFont has no glyph
// for a codepoint — the path that lets UI chrome render scripts too large to
// pre-bake (Hangul, CJK) from a TTF on the card. `pixelSize` is the slot's
// line height so fallback glyphs match each slot's size. Coverage is 8-bit;
// the target dithers it exactly like its 4-bpp alpha fonts. See
// FreeInkUIBookFont.h for the TtfFont-backed implementation.
class RuntimeGlyphSource {
 public:
  struct Glyph {
    const uint8_t* coverage;
    uint16_t width;
    uint16_t height;
    int16_t xoff;
    int16_t yoff;     // from baseline, negative = above
    int16_t advance;
  };
  virtual ~RuntimeGlyphSource() = default;
  virtual bool glyph(uint32_t codepoint, uint16_t pixelSize, Glyph* out) = 0;
  virtual int16_t advance(uint32_t codepoint, uint16_t pixelSize) = 0;
};

class FallbackGlyphSource final : public RuntimeGlyphSource {
 public:
  FallbackGlyphSource(RuntimeGlyphSource& primary, RuntimeGlyphSource& fallback)
      : primary_(primary), fallback_(fallback) {}
  bool glyph(uint32_t cp,uint16_t size,Glyph* out) override {
    return primary_.glyph(cp,size,out) || fallback_.glyph(cp,size,out);
  }
  int16_t advance(uint32_t cp,uint16_t size) override {
    const auto n = primary_.advance(cp,size);
    if (n != 0) return n;
    Glyph found{};
    // Combining marks can legitimately have zero advance.
    return primary_.glyph(cp,size,&found) ? 0 : fallback_.advance(cp,size);
  }
 private:
  RuntimeGlyphSource& primary_;
  RuntimeGlyphSource& fallback_;
};

class DisplayTarget final : public DrawTarget {
 public:
  // Logical font slots. ThemeTokens.fontSmall/Body/Title are just FontId values
  // the app assigns; they index these slots. All default to the bundled font.
  static constexpr FontId FONT_SLOTS = 8;

  Rect clipRect() const override { return clip_; }
  bool setClipRect(Rect rect) override { clip_ = rect; return true; }


  // Panel-native dimensions + explicit logical orientation. The optional
  // Gray8 target uses one byte per pixel and blends glyph coverage with the
  // existing background. The default 1-bit output remains unchanged.
  DisplayTarget(uint8_t* framebuffer, int16_t panelWidth, int16_t panelHeight, int16_t panelWidthBytes,
                Orientation orientation, bool gray8 = false)
      : gray8_(gray8), fb_(framebuffer),
        pw_(panelWidth),
        ph_(panelHeight),
        pwb_(panelWidthBytes),
        orientation_(orientation),
        w_(isPortrait(orientation) ? panelHeight : panelWidth),
        h_(isPortrait(orientation) ? panelWidth : panelHeight) {
    for (FontId i = 0; i < FONT_SLOTS; ++i) fonts_[i] = &kNotoSansFont;
  }

  // Default orientation: landscape-native panels (width > height) read upright
  // when held tall, so default them to Portrait; portrait-native panels stay
  // native. Override with the 5-arg constructor.
  DisplayTarget(uint8_t* framebuffer, int16_t panelWidth, int16_t panelHeight, int16_t panelWidthBytes)
      : DisplayTarget(framebuffer, panelWidth, panelHeight, panelWidthBytes,
                      panelWidth > panelHeight ? Orientation::Portrait : Orientation::LandscapeCounterClockwise) {}

  // Runtime orientation change (a reader's portrait/landscape setting):
  // swaps the logical frame; callers must refresh their DeviceContext
  // (deviceContext()) and fully repaint.
  void setOrientation(Orientation orientation) {
    orientation_ = orientation;
    w_ = isPortrait(orientation) ? ph_ : pw_;
    h_ = isPortrait(orientation) ? pw_ : ph_;
  }

  // Fallback for codepoints missing from the bitmap fonts (nullptr = off).
  void setGlyphFallback(RuntimeGlyphSource* source) { fallback_ = source; }

  // Draw one slot entirely from a runtime source (a TTF, say — see
  // FreeInkUIRasterFont.h) at a fixed pixel size, with the given line metrics.
  // The source must outlive the target. setFont(slot, BitmapFont) undoes it.
  void setFont(const FontId slot, RuntimeGlyphSource& source, const uint16_t pixelSize, const int16_t lineHeight,
               const int16_t ascent) {
    if (slot >= FONT_SLOTS) return;
    // A BitmapFont with no glyphs carries the metrics; every codepoint then
    // reaches the slot's source.
    BitmapFont& f = runtimeFonts_[slot];
    f = BitmapFont{nullptr, nullptr, 1, 0, static_cast<uint8_t>(lineHeight), static_cast<uint8_t>(ascent),
                   static_cast<uint8_t>(pixelSize), static_cast<uint8_t>(lineHeight), 1};
    runtimeSources_[slot] = &source;
    runtimeSizes_[slot] = pixelSize;
    fonts_[slot] = &f;
  }

  // Point one slot, or every slot, at a different BitmapFont.
  void setFont(const FontId slot, const BitmapFont& font) {
    if (slot < FONT_SLOTS) {
      fonts_[slot] = &font;
      runtimeSources_[slot] = nullptr;
    }
  }
  void setFont(const BitmapFont& font) {
    for (FontId i = 0; i < FONT_SLOTS; ++i) setFont(i, font);
  }

  // Convenience: a DeviceContext sized to this target's LOGICAL frame, carrying
  // the orientation the target rotates into so touch mapping (touchToLogical)
  // and layout agree.
  DeviceContext deviceContext() const {
    DeviceContext device;
    device.width = w_;
    device.height = h_;
    device.orientation = orientation_;
    device.touchOrientation = touchOrientation();
    device.hasButtons = true;
    return device;
  }

  // The touchToLogical() transform that inverts this target's render rotation.
  // pixel() maps logical->panel as Portrait = 90° CW, PortraitInverted = 90°
  // CCW, LandscapeClockwise = 180°, LandscapeCounterClockwise = native; touch
  // arrives panel-native and must go the other way.
  Orientation touchOrientation() const { return touchOrientationFor(orientation_); }

  Orientation orientation() const { return orientation_; }
  int16_t logicalWidth() const { return w_; }
  int16_t logicalHeight() const { return h_; }
  bool ready() const { return fb_ != nullptr; }

  Size measureText(const FontId font, const char* text, const TextStyle) const override {
    const BitmapFont& f = fontFor(font);
    if (!text) return Size{0, static_cast<int16_t>(f.yAdvance)};
    int16_t width = 0;
    const char* p = text;
    while (*p) {
      uint32_t cp;
      p += decodeUtf8(p, cp);
      width = static_cast<int16_t>(width + runAdvance(f, cp));
    }
    return Size{width, static_cast<int16_t>(f.yAdvance)};
  }

  int16_t lineHeight(const FontId font) const override { return static_cast<int16_t>(fontFor(font).yAdvance); }

  void fill(const Rect rect, const Paint paint, const uint8_t radius = 0,
            const uint8_t corners = CornersAll) override {
    if (rect.empty() || paint.kind == PaintKind::None) return;
    if (paint.kind == PaintKind::Bitmap) {
      bitmap(rect, paint.bitmap.bitmap, paint.bitmap.mode, Paint::solid(Color::Black));
      return;
    }
    if (paint.color == Color::Transparent) return;
    if (gray8_) {
      const int r = std::min<int>(radius,std::min(rect.width,rect.height)/2);
      if (!r) { fillGrayRect(rect,paint.color); return; }
      // Only the four corner squares require per-pixel shape tests.
      fillGrayRect({int16_t(rect.x+r),rect.y,int16_t(rect.width-2*r),rect.height},paint.color);
      fillGrayRect({rect.x,int16_t(rect.y+r),int16_t(r),int16_t(rect.height-2*r)},paint.color);
      fillGrayRect({int16_t(rect.right()-r),int16_t(rect.y+r),int16_t(r),int16_t(rect.height-2*r)},paint.color);
      for (int cy : {int(rect.y),int(rect.bottom()-r)}) for (int cx : {int(rect.x),int(rect.right()-r)})
        for (int y=cy;y<cy+r;++y) for (int x=cx;x<cx+r;++x)
          if (insideRounded(rect,r,corners,x,y)) plot(x,y,paint.color);
      return;
    }
    for (int16_t y = rect.y; y < rect.bottom(); ++y) {
      for (int16_t x = rect.x; x < rect.right(); ++x) {
        if (radius > 0 && !insideRounded(rect, radius, corners, x, y)) continue;
        plot(x, y, paint.color);
      }
    }
  }

  void stroke(const Rect rect, const Paint paint, const uint8_t width, const uint8_t radius = 0,
              const uint8_t corners = CornersAll) override {
    if (rect.empty() || width == 0 || paint.kind == PaintKind::None || paint.color == Color::Transparent) return;
    const Rect inner = rect.inset(Insets{static_cast<int16_t>(width), static_cast<int16_t>(width),
                                         static_cast<int16_t>(width), static_cast<int16_t>(width)});
    const int edge = std::min<int>(width+radius,std::min(rect.width,rect.height));
    if (gray8_ && rect.width>2*edge && rect.height>2*edge) {
      // Straight border spans do not need rounded-shape tests. Keep the
      // existing corner predicate, including its inner-radius semantics.
      fillGrayRect({int16_t(rect.x+edge),rect.y,int16_t(rect.width-2*edge),width},paint.color);
      fillGrayRect({int16_t(rect.x+edge),int16_t(rect.bottom()-width),int16_t(rect.width-2*edge),width},paint.color);
      fillGrayRect({rect.x,int16_t(rect.y+edge),width,int16_t(rect.height-2*edge)},paint.color);
      fillGrayRect({int16_t(rect.right()-width),int16_t(rect.y+edge),width,int16_t(rect.height-2*edge)},paint.color);
      for (int cy : {int(rect.y),int(rect.bottom()-edge)}) for (int cx : {int(rect.x),int(rect.right()-edge)})
        for (int y=cy;y<cy+edge;++y) for (int x=cx;x<cx+edge;++x)
          if ((radius==0 || insideRounded(rect,radius,corners,x,y)) &&
              !(radius==0 ? inner.contains(x,y) : insideRounded(inner,radius,corners,x,y)))
            plot(x,y,paint.color);
      return;
    }
    for (int16_t y = rect.y; y < rect.bottom(); ++y) {
      for (int16_t x = rect.x; x < rect.right(); ++x) {
        if (gray8_ && y>=rect.y+edge && y<rect.bottom()-edge && x>=rect.x+edge && x<rect.right()-edge) {
          x=rect.right()-edge-1; continue;
        }
        const bool onOuter = radius == 0 || insideRounded(rect, radius, corners, x, y);
        if (!onOuter) continue;
        const bool inHole = !inner.empty() && (radius == 0 ? inner.contains(x, y)
                                                           : insideRounded(inner, radius, corners, x, y));
        if (!inHole) plot(x, y, paint.color);
      }
    }
  }

  void line(const Point from, const Point to, const uint8_t width, const Paint paint) override {
    if (paint.kind == PaintKind::None || paint.color == Color::Transparent) return;
    int x0 = from.x, y0 = from.y;
    const int x1 = to.x, y1 = to.y;
    const int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    const int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    const int half = width / 2;
    while (true) {
      for (int by = -half; by <= half; ++by)
        for (int bx = -half; bx <= half; ++bx)
          plot(static_cast<int16_t>(x0 + bx), static_cast<int16_t>(y0 + by), paint.color);
      if (x0 == x1 && y0 == y1) break;
      const int e2 = 2 * err;
      if (e2 >= dy) { err += dy; x0 += sx; }
      if (e2 <= dx) { err += dx; y0 += sy; }
    }
  }

  void triangle(const Point a, const Point b, const Point c, const Paint paint) override {
    if (paint.kind == PaintKind::None || paint.color == Color::Transparent) return;
    const int16_t minX = min3(a.x, b.x, c.x), maxX = max3(a.x, b.x, c.x);
    const int16_t minY = min3(a.y, b.y, c.y), maxY = max3(a.y, b.y, c.y);
    for (int16_t y = minY; y <= maxY; ++y) {
      for (int16_t x = minX; x <= maxX; ++x) {
        if (inTriangle(x, y, a, b, c)) plot(x, y, paint.color);
      }
    }
  }

  void text(const Rect rect, const char* text, const TextStyle style) override {
#ifdef FREEINK_HOST
    freeink::host::textDrawn(rect.x, rect.y, rect.width, rect.height, text);
#endif
    if (!text || rect.empty()) return;
    const BitmapFont& f = fontFor(style.font);
    // A solid foreground (the common case) maps to a 1-bit ink/paper pair; a
    // dithered foreground (e.g. a disabled row's dither(LightGray)) keeps its
    // gray level so plot() dithers it through the Bayer matrix instead of
    // collapsing to solid black. inverted flips solid colors; a gray stays gray.
    const Color inkColor = style.inverted && style.color != Color::Transparent
                               ? invertedColor(style.color)
                               : style.color;
    const bool ink = inkColor == Color::Black;
    if (style.align == TextAlign::Center && style.rotation == Rotation::None &&
        text[0] >= '0' && text[0] <= '9' && text[1] == '\0') {
      const FontGlyph* glyph = glyphFor(f, static_cast<uint32_t>(text[0]));
      if (glyph && glyph->width > 0 && glyph->height > 0 && glyph->width <= rect.width && glyph->height <= rect.height) {
        const int16_t x = static_cast<int16_t>(rect.x + (rect.width - glyph->width) / 2 - glyph->xOffset);
        const int16_t baseline = static_cast<int16_t>(rect.y + (rect.height - glyph->height) / 2 - glyph->yOffset);
        drawGlyph(f, *glyph, x, baseline, ink, inkColor);
        return;
      }
    }
    layoutText(*this, rect, text, style, [&](const char* line, const Rect lineRect) {
      drawRun(f, line, lineRect.x, static_cast<int16_t>(lineRect.y + f.ascent), ink, inkColor);
    });
  }

  void bitmap(const Rect rect, const BitmapRef bitmap, const BitmapMode mode,
              const Paint foreground = Paint::solid(Color::Black),
              const Rotation rotation = Rotation::None) override {
    if (!bitmap || rect.empty()) return;
    if (bitmap.format==BitmapFormat::Mask4) {
      const Color color=foreground.kind==PaintKind::None ? Color::Black : foreground.color;
      if (color==Color::Transparent) return;
      forEachBitmapSample(rect,bitmap,mode,[&](int16_t x,int16_t y,uint8_t coverage) {
        if (gray8_) plot(x,y,color,coverage*17);
        else if (coverage==15 || coverage>bayerAt(x,y)) plot(x,y,color);
      },rotation);
      return;
    }
    if (bitmap.format==BitmapFormat::Gray4) {
      if (gray8_ && mode==BitmapMode::Stretch && rotation==Rotation::None) {
        stretchGray<4>(rect,bitmap); return;
      }
      forEachBitmapSample(rect,bitmap,mode,[&](int16_t x,int16_t y,uint8_t level) { plotGray(x,y,level*17); },rotation);
      return;
    }
    if (bitmap.format==BitmapFormat::Gray2) {
      if (gray8_ && mode==BitmapMode::Stretch && rotation==Rotation::None) {
        stretchGray<2>(rect,bitmap); return;
      }
      const Color levels[]={Color::Black,Color::DarkGray,Color::LightGray,Color::White};
      forEachBitmapSample(rect,bitmap,mode,[&](int16_t x,int16_t y,uint8_t level) { plot(x,y,levels[level]); },rotation);
      return;
    }
    // Both row-major, MSB-first; forEachBitmapPixel folds in the per-format
    // polarity (BW1 set-bit-is-ink, Mask1 the Icon convention: 0 = draw).
    if (bitmap.format != BitmapFormat::BW1 && bitmap.format != BitmapFormat::Mask1) return;
    const Color color = foreground.kind == PaintKind::None ? Color::Black : foreground.color;
    if (color == Color::Transparent) return;
    forEachBitmapPixel(
        rect, bitmap, mode, [&](const int16_t px, const int16_t py) { plot(px, py, color); }, rotation);
  }

 private:
  void grayGlyph(Rect rect, const uint8_t* coverage, Color color) {
    if (!fb_ || !coverage || color==Color::Transparent) return;
    const int left=std::max<int>({0,rect.x,clip_.x}), top=std::max<int>({0,rect.y,clip_.y});
    const int right=std::min<int>({w_,rect.right(),clip_.right()});
    const int bottom=std::min<int>({h_,rect.bottom(),clip_.bottom()});
    if (right<=left || bottom<=top) return;
    int px=left,py=top,lx=left,ly=top,columns=right-left,rows=bottom-top;
    int columnStep=1,rowStep=rect.width;
    switch (orientation_) {
      case Orientation::Portrait:
        px=top; py=ph_-right; lx=right-1; columnStep=rect.width; rowStep=-1; std::swap(columns,rows); break;
      case Orientation::PortraitInverted:
        px=pw_-bottom; py=left; ly=bottom-1; columnStep=-rect.width; rowStep=1; std::swap(columns,rows); break;
      case Orientation::LandscapeClockwise:
        px=pw_-right; py=ph_-bottom; lx=right-1; ly=bottom-1; columnStep=-1; rowStep=-rect.width; break;
      default: break;
    }
    const int start=(ly-rect.y)*rect.width+lx-rect.x;
    const uint32_t level=grayLevel(color);
    // Rotate and clip once per glyph, then blend in physical row order so
    // opaque strokes use contiguous stores without reading PSRAM back.
    for (int row=0;row<rows;++row) {
      const auto* source=coverage+start+row*rowStep;
      auto* destination=fb_+size_t(py+row)*pwb_+px;
      for (int column=0;column<columns;++column) {
        const uint32_t alpha=source[column*columnStep];
        if (alpha==255) destination[column]=level;
        else if (alpha) destination[column]=(level*alpha+uint32_t(destination[column])*(255-alpha)+127)/255;
      }
    }
  }
  template<unsigned Bits> void stretchGray(Rect rect, const BitmapRef& bitmap) {
    if (!fb_) return;
    const int left=std::max<int>({0,rect.x,clip_.x}), top=std::max<int>({0,rect.y,clip_.y});
    const int right=std::min<int>({w_,rect.right(),clip_.right()});
    const int bottom=std::min<int>({h_,rect.bottom(),clip_.bottom()});
    if (right<=left || bottom<=top) return;
    const bool transposed=isPortrait(orientation_);
    int px=left,py=top,width=right-left,height=bottom-top,lx=left,ly=top,step=1;
    switch (orientation_) {
      case Orientation::Portrait: px=top; py=ph_-right; lx=right-1; std::swap(width,height); break;
      case Orientation::PortraitInverted: px=pw_-bottom; py=left; ly=bottom-1; step=-1; std::swap(width,height); break;
      case Orientation::LandscapeClockwise: px=pw_-right; py=ph_-bottom; lx=right-1; ly=bottom-1; step=-1; break;
      default: break;
    }
    const int sourceSize=transposed ? bitmap.height : bitmap.width;
    const int destinationSize=transposed ? rect.height : rect.width;
    const int start=((transposed ? ly-rect.y : lx-rect.x)*sourceSize);
    const int increment=step*sourceSize;
    const int quotient=increment>=0 ? increment/destinationSize : -((-increment+destinationSize-1)/destinationSize);
    const int remainder=increment-quotient*destinationSize;
    constexpr unsigned perByte=8/Bits, mask=(1u<<Bits)-1;
    const int stride=(bitmap.width+perByte-1)/perByte;
    const uint8_t levels[]={0,64,192,255};
    // Traverse physical rows: contiguous PSRAM stores, no per-pixel rotation,
    // clipping, division or read/modify/write of the destination.
    for (int row=0;row<height;++row) {
      const int sourceFixed=transposed ? (lx-rect.x)*bitmap.width/rect.width : (ly-rect.y)*bitmap.height/rect.height;
      int source=start/destinationSize,error=start%destinationSize;
      uint8_t* destination=fb_+size_t(py+row)*pwb_+px;
      for (int column=0;column<width;++column) {
        const int sx=transposed ? sourceFixed : source,sy=transposed ? source : sourceFixed;
        const auto level=(bitmap.data[sy*stride+sx/perByte]>>(8-Bits-Bits*(sx%perByte)))&mask;
        destination[column]=Bits==4 ? level*17 : levels[level];
        source+=quotient; error+=remainder;
        if (error>=destinationSize) { error-=destinationSize; ++source; }
      }
      if (transposed) lx+=orientation_==Orientation::Portrait ? -1 : 1;
      else ly+=step;
    }
  }
  static uint8_t grayLevel(Color color) {
    return color==Color::Black ? 0 : color==Color::DarkGray ? 64 : color==Color::LightGray ? 192 : 255;
  }
  void plotGray(int16_t x,int16_t y,uint8_t level) {
    if (!fb_ || x<0 || y<0 || x>=w_ || y>=h_ || !clip_.contains(x,y)) return;
    int px=x,py=y;
    switch (orientation_) {
      case Orientation::Portrait: px=y; py=ph_-1-x; break;
      case Orientation::PortraitInverted: px=pw_-1-y; py=x; break;
      case Orientation::LandscapeClockwise: px=pw_-1-x; py=ph_-1-y; break;
      default: break;
    }
    if (gray8_) { fb_[size_t(py)*pwb_+px]=level; return; }
    auto& byte=fb_[size_t(py)*pwb_+px/8]; const uint8_t bit=0x80>>(px%8);
    if (level < 255 && (255-level)*16 > bayerAt(x,y)*255) byte&=~bit;
    else byte|=bit;
  }
  void fillGrayRect(Rect rect, Color color) {
    if (!fb_ || rect.empty()) return;
    int x=std::max<int>({0,rect.x,clip_.x}), y=std::max<int>({0,rect.y,clip_.y});
    int right=std::min<int>({w_,int(rect.x)+rect.width,int(clip_.x)+clip_.width});
    int bottom=std::min<int>({h_,int(rect.y)+rect.height,int(clip_.y)+clip_.height});
    if (right<=x || bottom<=y) return;
    int width=right-x,height=bottom-y,px=x,py=y;
    switch (orientation_) {
      case Orientation::Portrait: px=y; py=ph_-right; std::swap(width,height); break;
      case Orientation::PortraitInverted: px=pw_-bottom; py=x; std::swap(width,height); break;
      case Orientation::LandscapeClockwise: px=pw_-right; py=ph_-bottom; break;
      default: break;
    }
    const auto level=grayLevel(color);
    for (int row=py;row<py+height;++row) std::memset(fb_+size_t(row)*pwb_+px,level,width);
  }
  Rect clip_{0, 0, 32767, 32767};
  bool gray8_ = false;
  uint8_t* fb_;
  int16_t pw_;   // panel-native width (px)
  int16_t ph_;   // panel-native height (px)
  int16_t pwb_;  // panel-native bytes per row
  Orientation orientation_;
  int16_t w_;  // logical width (pw_/ph_ swapped under portrait)
  int16_t h_;  // logical height
  const BitmapFont* fonts_[FONT_SLOTS];
  RuntimeGlyphSource* fallback_ = nullptr;
  // Slots drawn from a runtime source (setFont(slot, source, ...)).
  BitmapFont runtimeFonts_[FONT_SLOTS]{};
  RuntimeGlyphSource* runtimeSources_[FONT_SLOTS]{};
  uint16_t runtimeSizes_[FONT_SLOTS]{};

  // The source for codepoints `f` lacks, and the pixel size to ask it for:
  // the slot's own for a runtime slot, else the shared fallback.
  RuntimeGlyphSource* sourceFor(const BitmapFont& f, uint16_t& pixelSize) const {
    if (&f >= runtimeFonts_ && &f < runtimeFonts_ + FONT_SLOTS) {
      const size_t slot = static_cast<size_t>(&f - runtimeFonts_);
      if (runtimeSources_[slot] != nullptr) {
        pixelSize = runtimeSizes_[slot];
        return runtimeSources_[slot];
      }
    }
    pixelSize = f.yAdvance;
    return fallback_;
  }

  static bool isPortrait(const Orientation o) {
    return o == Orientation::Portrait || o == Orientation::PortraitInverted;
  }

  const BitmapFont& fontFor(const FontId slot) const { return *fonts_[slot < FONT_SLOTS ? slot : 0]; }

  // 4x4 ordered Bayer matrix (0..15) — reproduces gray levels on a 1-bit panel.
  // Sampled in logical coordinates so the pattern stays stable per UI.
  static uint8_t bayerAt(const int16_t x, const int16_t y) {
    static constexpr uint8_t kBayer[4][4] = {
        {0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
    return kBayer[y & 3][x & 3];
  }

  static bool inkForColor(const Color color, const int16_t x, const int16_t y) {
    switch (color) {
      case Color::Black:
        return true;
      case Color::DarkGray:
        return bayerAt(x, y) < 12;  // ~75% ink
      case Color::LightGray:
        return bayerAt(x, y) < 4;  // ~25% ink
      case Color::White:
      case Color::Transparent:
      default:
        return false;
    }
  }

  void plot(const int16_t x, const int16_t y, const Color color, uint8_t coverage = 255) {
    if (!fb_ || !clip_.contains(x, y)) return;
    if (x < 0 || y < 0 || x >= w_ || y >= h_ || color == Color::Transparent) return;
    // Rotate the logical pixel into panel-native space. Transforms match
    // CrossPoint's GfxRenderer::rotateCoordinates so "up" agrees across stacks.
    int16_t px;
    int16_t py;
    switch (orientation_) {
      case Orientation::Portrait:  // 90° CW
        px = y;
        py = static_cast<int16_t>(ph_ - 1 - x);
        break;
      case Orientation::PortraitInverted:  // 90° CCW
        px = static_cast<int16_t>(pw_ - 1 - y);
        py = x;
        break;
      case Orientation::LandscapeClockwise:  // 180°
        px = static_cast<int16_t>(pw_ - 1 - x);
        py = static_cast<int16_t>(ph_ - 1 - y);
        break;
      case Orientation::LandscapeCounterClockwise:  // native
      default:
        px = x;
        py = y;
        break;
    }
    if (gray8_) {
      const uint8_t level = grayLevel(color);
      auto& pixel = fb_[static_cast<int32_t>(py) * pwb_ + px];
      if (coverage==255) { pixel=level; return; }
      if (!coverage) return;
      pixel = uint8_t((uint32_t(level)*coverage + uint32_t(pixel)*(255-coverage) + 127)/255);
      return;
    }
    uint8_t& byte = fb_[static_cast<int32_t>(py) * pwb_ + (px >> 3)];
    const uint8_t mask = static_cast<uint8_t>(0x80 >> (px & 7));
    // Dither sampled in logical space so the Bayer pattern stays stable per UI.
    if (inkForColor(color, x, y))
      byte = static_cast<uint8_t>(byte & ~mask);  // ink: clear bit -> black
    else if (color == Color::White)
      byte = static_cast<uint8_t>(byte | mask);  // explicit white: set bit
    // gray "off" pixels leave the background untouched (dither shows through)
  }

  // True if (x,y) is inside `rect` once `radius` rounds the selected corners.
  static bool insideRounded(const Rect rect, const uint8_t radius, const uint8_t corners, const int16_t x,
                            const int16_t y) {
    if (x < rect.x || y < rect.y || x >= rect.right() || y >= rect.bottom()) return false;
    int16_t r = radius;
    const int16_t halfW = static_cast<int16_t>(rect.width / 2);
    const int16_t halfH = static_cast<int16_t>(rect.height / 2);
    if (r > halfW) r = halfW;
    if (r > halfH) r = halfH;
    if (r <= 0) return true;
    const bool left = x < rect.x + r;
    const bool right = x >= rect.right() - r;
    const bool top = y < rect.y + r;
    const bool bottom = y >= rect.bottom() - r;
    int16_t cx = 0, cy = 0;
    bool inCorner = false;
    if (left && top && (corners & CornerTopLeft)) { cx = rect.x + r; cy = rect.y + r; inCorner = true; }
    else if (right && top && (corners & CornerTopRight)) { cx = rect.right() - 1 - r; cy = rect.y + r; inCorner = true; }
    else if (left && bottom && (corners & CornerBottomLeft)) { cx = rect.x + r; cy = rect.bottom() - 1 - r; inCorner = true; }
    else if (right && bottom && (corners & CornerBottomRight)) { cx = rect.right() - 1 - r; cy = rect.bottom() - 1 - r; inCorner = true; }
    if (!inCorner) return true;
    const int dxp = x - cx, dyp = y - cy;
    return dxp * dxp + dyp * dyp <= r * r;
  }

  // --- text ------------------------------------------------------------------
  // Decode one UTF-8 codepoint; returns bytes consumed (>=1).
  static int decodeUtf8(const char* s, uint32_t& cp) {
    const uint8_t c0 = static_cast<uint8_t>(s[0]);
    if (c0 < 0x80) { cp = c0; return 1; }
    if ((c0 & 0xE0) == 0xC0 && (s[1] & 0xC0) == 0x80) {
      cp = ((c0 & 0x1Fu) << 6) | (static_cast<uint8_t>(s[1]) & 0x3Fu);
      return 2;
    }
    if ((c0 & 0xF0) == 0xE0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80) {
      cp = ((c0 & 0x0Fu) << 12) | ((static_cast<uint8_t>(s[1]) & 0x3Fu) << 6) | (static_cast<uint8_t>(s[2]) & 0x3Fu);
      return 3;
    }
    if ((c0 & 0xF8) == 0xF0 && (s[1] & 0xC0) == 0x80 && (s[2] & 0xC0) == 0x80 && (s[3] & 0xC0) == 0x80) {
      cp = '?';
      return 4;
    }
    cp = c0;
    return 1;
  }

  static const FontGlyph* glyphFor(const BitmapFont& f, const uint32_t cp) {
    if (cp < f.first || cp > f.last) return nullptr;
    return &f.glyphs[cp - f.first];
  }

  int16_t missingGlyphAdvance(const BitmapFont& f) const {
    const int16_t adv = static_cast<int16_t>(f.yAdvance / 2);
    return adv > 6 ? adv : 6;
  }

  void drawMissingGlyph(const BitmapFont& f, const int16_t penX, const int16_t baseline,
                        const bool ink) {
    const Color color = ink ? Color::Black : Color::White;
    const int16_t w = missingGlyphAdvance(f);
    int16_t h = static_cast<int16_t>((f.yAdvance * 2) / 3);
    if (h < 8) h = 8;
    const int16_t x = penX;
    const int16_t y = static_cast<int16_t>(baseline - h + 2);
    for (int16_t dx = 0; dx < w; ++dx) {
      plot(static_cast<int16_t>(x + dx), y, color);
      plot(static_cast<int16_t>(x + dx), static_cast<int16_t>(y + h - 1), color);
    }
    for (int16_t dy = 0; dy < h; ++dy) {
      plot(x, static_cast<int16_t>(y + dy), color);
      plot(static_cast<int16_t>(x + w - 1), static_cast<int16_t>(y + dy), color);
    }
  }

  // Pen advance for a codepoint, mapping the ellipsis to three dots and unknown
  // codepoints to a visible missing-glyph box — consistent with drawRun().
  int16_t runAdvance(const BitmapFont& f, const uint32_t cp) const {
    if (cp == 0x2026) {  // U+2026 HORIZONTAL ELLIPSIS -> "..."
      const FontGlyph* dot = glyphFor(f, '.');
      if (dot) return static_cast<int16_t>(dot->xAdvance * 3);
    }
    const FontGlyph* g = glyphFor(f, cp);
    if (g) return g->xAdvance;
    uint16_t size;
    if (RuntimeGlyphSource* source = sourceFor(f, size)) {
      const int16_t adv = source->advance(cp, size);
      if (adv > 0) return adv;
    }
    return missingGlyphAdvance(f);
  }

  void drawGlyph(const BitmapFont& f, const FontGlyph& g, const int16_t penX, const int16_t baseline,
                 const bool ink, const Color inkColor = Color::Black) {
    // Solid colors keep the legacy 1-bit ink/paper pair; a dithered foreground
    // (e.g. a disabled row's dither(LightGray)) renders in that gray level via
    // plot()'s inkForColor() dither. The coverage test below is unchanged so
    // solid text stays pixel-identical to before.
    const Color color = (inkColor == Color::Black || inkColor == Color::White)
                            ? (ink ? Color::Black : Color::White)
                            : inkColor;
    if (f.bpp == 4) {
      // Anti-liased glyph: 4-bit coverage per pixel, thresholded against the
      // Bayer matrix so edge coverage becomes an ordered dither on the 1-bit
      // panel. Coverage 15 always plots (a plain a > bayer would drop 1 in 16
      // interior pixels); coverage 0 never does, leaving the background as-is.
      for (int gy = 0; gy < g.height; ++gy) {
        for (int gx = 0; gx < g.width; ++gx) {
          const int idx = gy * g.width + gx;
          const uint8_t byte = f.bitmap[g.bitmapOffset + (idx >> 1)];
          const uint8_t a = (idx & 1) ? (byte & 0x0F) : (byte >> 4);
          if (a == 0) continue;
          const int16_t px = static_cast<int16_t>(penX + g.xOffset + gx);
          const int16_t py = static_cast<int16_t>(baseline + g.yOffset + gy);
          if (gray8_) plot(px, py, color, a*17);
          else if (a == 15 || a > bayerAt(px, py)) plot(px, py, color);
        }
      }
      return;
    }
    for (int gy = 0; gy < g.height; ++gy) {
      for (int gx = 0; gx < g.width; ++gx) {
        const int bit = gy * g.width + gx;
        const uint8_t byte = f.bitmap[g.bitmapOffset + (bit >> 3)];
        if ((byte >> (7 - (bit & 7))) & 0x01) {
          plot(static_cast<int16_t>(penX + g.xOffset + gx), static_cast<int16_t>(baseline + g.yOffset + gy), color);
        }
      }
    }
  }

  void drawRun(const BitmapFont& f, const char* s, int16_t penX, const int16_t baseline,
               const bool ink, const Color inkColor = Color::Black) {
    while (*s) {
      uint32_t cp;
      s += decodeUtf8(s, cp);
      if (cp == 0x2026) {
        const FontGlyph* dot = glyphFor(f, '.');
        if (dot) {
          for (int i = 0; i < 3; ++i) { drawGlyph(f, *dot, penX, baseline, ink, inkColor); penX += dot->xAdvance; }
          continue;
        }
      }
      const FontGlyph* g = glyphFor(f, cp);
      if (g) { drawGlyph(f, *g, penX, baseline, ink, inkColor); penX = static_cast<int16_t>(penX + g->xAdvance); }
      else if (uint16_t size; RuntimeGlyphSource* source = sourceFor(f, size)) {
        RuntimeGlyphSource::Glyph rg;
        if (source->glyph(cp, size, &rg)) {
          const Color color = (inkColor == Color::Black || inkColor == Color::White)
                            ? (ink ? Color::Black : Color::White)
                            : inkColor;
          if (gray8_) grayGlyph({int16_t(penX+rg.xoff),int16_t(baseline+rg.yoff),int16_t(rg.width),int16_t(rg.height)},rg.coverage,color);
          else for (uint16_t gy = 0; gy < rg.height; ++gy) {
             const uint8_t* row = rg.coverage + static_cast<uint32_t>(gy) * rg.width;
             for (uint16_t gx = 0; gx < rg.width; ++gx) {
               const uint8_t a = row[gx];
               if (a == 0) continue;
               const int16_t px = static_cast<int16_t>(penX + rg.xoff + gx);
               const int16_t py = static_cast<int16_t>(baseline + rg.yoff + gy);
               if (a >= 240 || (a >> 4) > bayerAt(px, py)) plot(px, py, color);
             }
           }
          penX = static_cast<int16_t>(penX + rg.advance);
        } else {
          drawMissingGlyph(f, penX, baseline, ink);
          penX = static_cast<int16_t>(penX + runAdvance(f, cp));
        }
      }
      else {
        drawMissingGlyph(f, penX, baseline, ink);
        penX = static_cast<int16_t>(penX + runAdvance(f, cp));
      }
    }
  }

  static int abs(const int v) { return v < 0 ? -v : v; }
  static int16_t min3(const int16_t a, const int16_t b, const int16_t c) {
    const int16_t m = a < b ? a : b;
    return m < c ? m : c;
  }
  static int16_t max3(const int16_t a, const int16_t b, const int16_t c) {
    const int16_t m = a > b ? a : b;
    return m > c ? m : c;
  }
  static bool inTriangle(const int16_t px, const int16_t py, const Point a, const Point b, const Point c) {
    const int32_t d1 = edge(px, py, a, b);
    const int32_t d2 = edge(px, py, b, c);
    const int32_t d3 = edge(px, py, c, a);
    const bool hasNeg = d1 < 0 || d2 < 0 || d3 < 0;
    const bool hasPos = d1 > 0 || d2 > 0 || d3 > 0;
    return !(hasNeg && hasPos);  // all same sign (or on an edge) => inside
  }
  static int32_t edge(const int16_t px, const int16_t py, const Point a, const Point b) {
    return static_cast<int32_t>(px - b.x) * (a.y - b.y) - static_cast<int32_t>(a.x - b.x) * (py - b.y);
  }
};

}  // namespace ui
}  // namespace freeink

// Optional glue for the SDK's own display driver: push the frame FreeInkApp
// just rendered with the panel refresh its RefreshHint asks for. Compiled only
// when FreeInkDisplay's EInkDisplay.h is on the include path, mirroring the
// GfxRenderer adapter's opt-in pattern; host builds skip it.
#if __has_include(<EInkDisplay.h>)
#include <EInkDisplay.h>
#include <FreeInkApp.h>

namespace freeink {
namespace ui {

inline void present(EInkDisplay& display, const RefreshHint hint) {
  switch (hint) {
    case RefreshHint::Full:
    case RefreshHint::Clean:
      display.displayBuffer(EInkDisplay::FULL_REFRESH);
      break;
    case RefreshHint::Fast:
      display.displayBuffer(EInkDisplay::FAST_REFRESH);
      break;
    case RefreshHint::None:
      break;
  }
}

// Non-blocking present: starts the refresh and returns immediately — the
// panel refreshes from its own RAM copy, so keep rendering into the
// framebuffer while it runs. Pair with display.refreshBusy(): push the next
// frame once the panel goes idle. This is what keeps touch and typing
// responsive: a blocking present() is a 0.3-2 s blind window in which the
// loop can't poll input.
inline void presentAsync(EInkDisplay& display, const RefreshHint hint) {
  switch (hint) {
    case RefreshHint::Full:
    case RefreshHint::Clean:
      display.displayBufferAsync(EInkDisplay::FULL_REFRESH);
      break;
    case RefreshHint::Fast:
      display.displayBufferAsync(EInkDisplay::FAST_REFRESH);
      break;
    case RefreshHint::None:
      break;
  }
}

}  // namespace ui
}  // namespace freeink
#endif  // __has_include(<EInkDisplay.h>)
