/*
 * SPDX-License-Identifier: Apache-2.0
 * 中文：有界 HID 输入描述符解析；只产生键盘与消费者按键的按下边沿。
 * English: bounded HID input descriptor parser emitting keyboard/consumer press edges.
 * 冻结：不把鼠标、触控或任意报文偏移当作按键。/ Frozen: no mouse, touch or fixed-offset key guesses.
 */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
#define RP_HID_REPORTS 8
#define RP_HID_FIELDS 128
#define RP_HID_KEYS 16
#define RP_HID_DESCRIPTOR_MAX 2048
#define RP_HID_PACKET_MAX 64
#define RP_HID_KEY(page, usage) (((uint32_t)(page) << 16) | (usage))
typedef struct {
    uint16_t offset, page, usage, maximum; ///< 位位置与用法范围 / Bit position and usage range
    int32_t logical; ///< 数组逻辑下界 / Array logical minimum
    uint8_t size, count, report; ///< 字段尺寸、数量与报表槽 / Size, count and report slot
    bool variable; ///< 位图/变量字段 / Bitmap or variable field
} rp_hid_field_t;
typedef struct {
    uint8_t id, held_count; ///< 报表 ID 与按住数量 / Report ID and held count
    uint16_t bits; ///< 输入报表总位数 / Total input bits
    uint32_t held[RP_HID_KEYS]; ///< 上次按住集合 / Previous held set
} rp_hid_report_t;
typedef struct {
    rp_hid_field_t fields[RP_HID_FIELDS]; ///< 有界字段 / Bounded fields
    rp_hid_report_t reports[RP_HID_REPORTS]; ///< 有界报表 / Bounded reports
    uint16_t field_count; ///< 字段数量 / Field count
    uint8_t report_count; ///< 报表数量 / Report count
} rp_hid_map_t;
/// 失败后清空映射；无堆分配。/ Clear mapping on failure; no heap allocation.
bool rp_hid_parse(rp_hid_map_t *map, const uint8_t *bytes, size_t length);
/// GATT 报表 ID 单独传入，数据不含 ID；回调只报告新按下。/ GATT ID is separate; callbacks report new presses only.
bool rp_hid_input(rp_hid_map_t *map, uint8_t id, const uint8_t *bytes, size_t length,
                  void (*press)(uint32_t key, void *ctx), void *ctx);
/// 断连/切页时清除按住状态。/ Clear held state on disconnect or page transition.
void rp_hid_release(rp_hid_map_t *map);
#ifdef __cplusplus
}
#endif
