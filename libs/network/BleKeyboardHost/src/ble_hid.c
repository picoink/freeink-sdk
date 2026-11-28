/*
 * SPDX-License-Identifier: Apache-2.0
 * 中文：独立实现的 HID 描述符解析与按下去重，不依赖设备型号。
 * English: independently implemented HID descriptor parsing and press deduplication.
 * 冻结：拒绝超限或不完整描述符，不猜测报文格式。/ Frozen: reject excessive/incomplete maps; never guess layouts.
 */
#include "ble_hid.h"
#include <string.h>
typedef struct { uint32_t page, size, count, id; int32_t logical; } globals_t;
static bool supported(uint32_t page) { return page == 7 || page == 12; }
static uint32_t usage_value(uint32_t value, unsigned size, uint32_t page) {
    return size == 4 ? value : RP_HID_KEY(page, value);
}
static int report_slot(rp_hid_map_t *m, unsigned id) {
    for (int i = 0; i < m->report_count; ++i) if (m->reports[i].id == id) return i;
    if (m->report_count == RP_HID_REPORTS) return -1;
    int i = m->report_count++; m->reports[i].id = id; return i;
}
static bool parse(rp_hid_map_t *m, const uint8_t *data, size_t length) {
    globals_t g = {0}, stack[4]; unsigned depth = 0, collections = 0;
    uint32_t usages[32], minimum = 0, maximum = 0; unsigned nusage = 0;
    bool has_min = false, has_max = false;
    if (!length || length > RP_HID_DESCRIPTOR_MAX) return false;
    for (size_t i = 0; i < length;) {
        uint8_t prefix = data[i++];
        if (prefix == 0xfe) return false;
        unsigned size = prefix & 3; if (size == 3) size = 4;
        if (i + size > length) return false;
        uint32_t value = 0;
        for (unsigned b = 0; b < size; ++b) value |= (uint32_t)data[i++] << (b * 8);
        unsigned type = (prefix >> 2) & 3, tag = prefix >> 4;
        if (type == 1) {
            switch (tag) {
            case 0: if (value > 65535) return false; g.page = value; break;
            case 1: g.logical = size == 1 ? (int8_t)value : size == 2 ? (int16_t)value : (int32_t)value; break;
            case 7: g.size = value; break;
            case 8: if (!value || value > 255) return false; g.id = value; break;
            case 9: g.count = value; break;
            case 10: if (depth == 4) return false; stack[depth++] = g; break;
            case 11: if (!depth) return false; g = stack[--depth]; break;
            default: break;
            }
        } else if (type == 2) {
            value = usage_value(value, size, g.page);
            if (tag == 0) { if (nusage == 32) return false; usages[nusage++] = value; }
            else if (tag == 1) { minimum = value; has_min = true; }
            else if (tag == 2) { maximum = value; has_max = true; }
            else if (tag == 10) return false;
        } else if (type == 0) {
            if (tag == 10) { if (++collections > 16) return false; }
            else if (tag == 12) { if (!collections) return false; --collections; }
            else if (tag == 8) {
                if (!g.size || g.size > 32 || !g.count || g.count > 255) return false;
                int r = report_slot(m, g.id); if (r < 0) return false;
                unsigned offset = m->reports[r].bits, bits = g.size * g.count;
                if (offset + bits > RP_HID_PACKET_MAX * 8) return false;
                m->reports[r].bits += bits;
                if (!(value & 1) && !(value & 4)) {
                    bool variable = value & 2;
                    if (has_min != has_max || (has_min && (maximum < minimum || (minimum >> 16) != (maximum >> 16)))) return false;
                    for (unsigned j = 0; j < (variable ? g.count : 1); ++j) {
                        uint32_t usage = has_min ? (minimum + j <= maximum ? minimum + j : maximum) : nusage ? usages[j < nusage ? j : nusage - 1] : 0;
                        uint32_t page = usage >> 16;
                        // A declared single-bit button has a stable identity even without a standard name.
                        bool button = variable && g.size == 1 && (page == 9 || page >= 0xff00);
                        if (!supported(page) && !button) continue;
                        // 数组只接受明确的连续范围；变量支持逐项 Usage。/ Arrays require an explicit range; variables support individual usages.
                        if (!variable && !has_min) return false;
                        if (m->field_count == RP_HID_FIELDS) return false;
                        rp_hid_field_t *f = &m->fields[m->field_count++];
                        *f = (rp_hid_field_t){ .offset = offset + j * g.size, .page = page, .usage = usage & 65535,
                            .maximum = variable ? usage & 65535 : maximum & 65535, .logical = g.logical,
                            .size = g.size, .count = variable ? 1 : g.count, .report = r, .variable = variable };
                    }
                }
            }
            nusage = 0; has_min = has_max = false;
        }
    }
    if (collections || depth || !m->field_count) return false;
    // 不能混用编号报表和无编号输入。/ Numbered and unnumbered input reports cannot be mixed.
    for (int i = 0; i < m->report_count; ++i) if (!m->reports[i].id && m->report_count > 1) return false;
    return true;
}
bool rp_hid_parse(rp_hid_map_t *m, const uint8_t *data, size_t length) {
    if (!m) return false;
    memset(m, 0, sizeof(*m));
    if (data && parse(m, data, length)) return true;
    memset(m, 0, sizeof(*m)); return false;
}
static uint32_t bits(const uint8_t *data, unsigned offset, unsigned size) {
    uint32_t value = 0;
    for (unsigned i = 0; i < size; ++i) value |= (uint32_t)((data[(offset + i) / 8] >> ((offset + i) % 8)) & 1) << i;
    return value;
}
bool rp_hid_input(rp_hid_map_t *m, uint8_t id, const uint8_t *data, size_t length,
                  void (*press)(uint32_t, void *), void *ctx) {
    if (!m || !data || !press || length > RP_HID_PACKET_MAX) return false;
    unsigned slot = 0;
    while (slot < m->report_count && m->reports[slot].id != id) ++slot;
    if (slot == m->report_count || length != (m->reports[slot].bits + 7u) / 8u) return false;
    uint32_t keys[RP_HID_KEYS]; unsigned count = 0;
    for (unsigned i = 0; i < m->field_count; ++i) {
        rp_hid_field_t *f = &m->fields[i]; if (f->report != slot) continue;
        for (unsigned j = 0; j < f->count; ++j) {
            uint32_t value = bits(data, f->offset + j * f->size, f->size);
            int64_t usage = f->variable ? (value ? f->usage : 0) : (int64_t)value - f->logical + f->usage;
            if (!f->variable && (usage < f->usage || usage > f->maximum)) continue;
            if (usage <= 0 || usage > 65535) continue;
            if (f->page == 7 && usage <= 3) return false;
            if (f->page == 7 && usage >= 0xe0 && usage <= 0xe7) continue;
            uint32_t key = RP_HID_KEY(f->page, usage);
            unsigned k = 0; while (k < count && keys[k] != key) ++k;
            if (k < count) continue;
            if (count == RP_HID_KEYS) return false;
            keys[count++] = key;
        }
    }
    rp_hid_report_t *r = &m->reports[slot];
    for (unsigned i = 0; i < count; ++i) {
        unsigned j = 0; while (j < r->held_count && r->held[j] != keys[i]) ++j;
        if (j == r->held_count) press(keys[i], ctx);
    }
    memcpy(r->held, keys, count * sizeof(*keys)); r->held_count = count;
    return true;
}
void rp_hid_release(rp_hid_map_t *m) {
    if (m) for (unsigned i = 0; i < m->report_count; ++i) m->reports[i].held_count = 0;
}
