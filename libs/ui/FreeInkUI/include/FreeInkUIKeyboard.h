#pragma once
#include "FreeInkUICore.h"

namespace freeink::ui {

// Physical keyboard focus is resolved against each complete frame. Remember
// logical controls, since their registration order can change during painting.
class KeyboardNavigation {
  struct Target {
    ActionId action = NO_ACTION;
    int16_t value = 0;
    bool matches(const Interaction& item) const {
      return action != NO_ACTION && action == item.action && value == item.value;
    }
  };
  struct PageFocus { uint32_t page; Target target; };
  PageFocus history_[16]{};
  unsigned used_ = 0;
  uint32_t page_ = 0;
  uint16_t modal_ = 0;
  Target target_{}, requested_{};
  bool active_ = false, modalPresented_ = false, drainingModal_ = false;
  uint32_t closedAt_ = 0;

  Rect viewport_{};
  bool visible(const Interaction& item) const {
    const Rect r = item.rect;
    return !r.empty() && r.x < viewport_.right() && r.right() > viewport_.x &&
           r.y < viewport_.bottom() && r.bottom() > viewport_.y && !hasState(item.state, StateDisabled);
  }
  bool content(const Interaction& item) const {
    return visible(item) &&
           acceptsInput(item.inputMask, InputFocus) && !acceptsInput(item.inputMask, InputTab);
  }
  static Target identity(const Interaction& item) { return {item.action, item.value}; }
  Target recall(uint32_t page) const {
    for (unsigned i = 0; i < used_; ++i)
      if (history_[i].page == page) return history_[i].target;
    return {};
  }
  void remember() {
    if (modal_ || !target_.action) return;
    unsigned i = 0;
    while (i < used_ && history_[i].page != page_) ++i;
    if (i == used_) {
      if (used_ < sizeof(history_)/sizeof(history_[0])) ++used_;
      else --i;
    }
    for (; i > 0; --i) history_[i] = history_[i - 1];
    history_[0] = {page_, target_};
  }
  int initial(const Interaction* items, size_t n, bool modal) const {
    int first = -1;
    for (size_t i = 0; i < n; ++i) {
      if (!content(items[i])) continue;
      if (modal && hasState(items[i].state, StateSelected)) return int(i);
      if (first < 0 || items[i].rect.y < items[first].rect.y ||
          (items[i].rect.y == items[first].rect.y && items[i].rect.x < items[first].rect.x))
        first = int(i);
    }
    return first;
  }
  int neighbor(const Interaction* items, size_t n, int from, KeyboardMove move) const {
    const bool horizontal = move == KeyboardMove::Left || move == KeyboardMove::Right;
    const int sign = move == KeyboardMove::Left || move == KeyboardMove::Up ? -1 : 1;
    const Rect r = items[from].rect;
    int best = -1, bestAlong = 0, bestAcross = 0;
    bool bestAligned = false;
    for (size_t i = 0; i < n; ++i) {
      if (!content(items[i])) continue;
      const Rect s = items[i].rect;
      const int dx = 2 * (s.x-r.x) + s.width-r.width;
      const int dy = 2 * (s.y-r.y) + s.height-r.height;
      const int along = sign * (horizontal ? dx : dy);
      if (along <= 0) continue;
      const int cross = horizontal ? dy : dx;
      const int across = cross < 0 ? -cross : cross;
      const bool sameRow = r.y < s.bottom() && s.y < r.bottom();
      const bool aligned = horizontal ? sameRow : r.x < s.right() && s.x < r.right();
      if (horizontal ? !sameRow : sameRow) continue;
      if (best < 0 || (aligned != bestAligned ? aligned :
          along < bestAlong || (along == bestAlong && across < bestAcross))) {
        best = int(i); bestAlong = along; bestAcross = across; bestAligned = aligned;
      }
    }
    return best;
  }
public:
  bool active() const { return active_; }
  void presented(uint32_t at) {
    const bool modal = modal_ != 0;
    if (!modal && modalPresented_) {
      closedAt_ = at;
      drainingModal_ = at != 0;
    }
    modalPresented_ = modal;
  }
  void touched(const Interaction& item) {
    active_ = false;
    requested_ = {};
    if (content(item)) target_ = identity(item);
  }
  void dismiss() { active_ = false; target_ = {}; requested_ = {}; }
  void request(ActionId action, int16_t value) {
    active_ = true;
    requested_ = {action, value};
  }
  int index(const Interaction* items, size_t n) const {
    if (active_) for (size_t i = 0; i < n; ++i)
      if (content(items[i]) && target_.matches(items[i])) return int(i);
    return -1;
  }
  void compose(uint32_t page, uint16_t modal, const Interaction* items, size_t n, Rect viewport) {
    viewport_ = viewport;
    if (page != page_ || modal != modal_) {
      remember();
      page_ = page; modal_ = modal;
      target_ = modal ? Target{} : recall(page);
    }
    if (!active_) return;
    if (requested_.action) { target_ = requested_; requested_ = {}; }
    if (index(items,n) < 0) {
      const int i = initial(items,n,modal_ != 0);
      target_ = i < 0 ? Target{} : identity(items[i]);
    }
  }
  ActionEvent route(KeyboardMove move, const Interaction* items, size_t n, bool& changed, uint32_t at = 0) {
    if (at && drainingModal_ && int32_t(at - closedAt_) >= 0) drainingModal_ = false;
    if (move == KeyboardMove::NextTab || move == KeyboardMove::PreviousTab) {
      // Input queued while a closing dialog was visible still belongs to it.
      if (modal_ || !n || (at && drainingModal_)) return {};
      const bool forward = move == KeyboardMove::NextTab;
      int selected = -1;
      for (size_t i = 0; i < n; ++i)
        if (acceptsInput(items[i].inputMask,InputTab) && hasState(items[i].state,StateSelected))
          selected = int(i);
      int i = selected < 0 ? (forward ? int(n)-1 : 0) : selected;
      for (size_t step = 0; step < n; ++step) {
        i = forward ? (i+1)%int(n) : (i+int(n)-1)%int(n);
        const auto& item = items[i];
        if (i != selected && acceptsInput(item.inputMask,InputTab) && visible(item)) {
          active_ = true;
          return {item.action,item.value,item.state};
        }
      }
      return {};
    }
    int from = index(items,n);
    if (move == KeyboardMove::Confirm) {
      if (from < 0 && modal_) from = initial(items,n,true);
      if (from >= 0 && acceptsInput(items[from].inputMask,InputConfirm)) {
        active_ = true;
        target_ = identity(items[from]);
        return {items[from].action,items[from].value,items[from].state};
      }
      return {};
    }
    const int to = from < 0 ? initial(items,n,modal_ != 0) : neighbor(items,n,from,move);
    if (to >= 0) { active_ = true; target_ = identity(items[to]); changed = true; }
    return {};
  }
};

} // namespace freeink::ui
