#pragma once
#include <BoardConfig.h>
#if FREEINK_CAP_CHARGE_CONTROL
#include <Cx25601n.h>
namespace freeink { using ChargeController = Cx25601n; }
#else
namespace freeink {
class ChargeController {
 public:
  enum class ServiceResult { Ok, ShutdownRequested };
  bool present() const { return false; }
  bool begin(uint16_t) { return false; }
  bool getCurrent(uint16_t&) const { return false; }
  bool setCurrent(uint16_t) { return false; }
  bool enterShipMode() { return false; }
  ServiceResult service(uint16_t, bool, uint16_t, bool) { return ServiceResult::Ok; }
};
}
#endif
