/*
 * SPDX-License-Identifier: Apache-2.0
 * 中文：真实 HID 解析器的布局、边沿和畸形报文回归。
 * English: real HID parser layout, edge and malformed-packet regressions.
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "ble_hid.h"
static unsigned presses;
static uint32_t last;
static void press(uint32_t key, void *ctx) { (void)ctx; ++presses; last = key; }
int main(void) {
    rp_hid_map_t map;
    const uint8_t keyboard[] = {5,1,9,6,0xa1,1,5,7,0x19,0xe0,0x29,0xe7,0x15,0,0x25,1,0x75,1,0x95,8,0x81,2,
        0x75,8,0x95,1,0x81,1,0x19,0,0x29,0x65,0x15,0,0x25,0x65,0x75,8,0x95,6,0x81,0,0xc0};
    assert(rp_hid_parse(&map, keyboard, sizeof(keyboard)));
    uint8_t packet[8] = {0,0,0x4e};
    assert(rp_hid_input(&map,0,packet,8,press,NULL) && presses == 1 && last == RP_HID_KEY(7,0x4e));
    assert(rp_hid_input(&map,0,packet,8,press,NULL) && presses == 1);
    assert(!rp_hid_input(&map,0,packet,7,press,NULL));
    packet[2] = 1; assert(!rp_hid_input(&map,0,packet,8,press,NULL));
    packet[2] = 0x4e; assert(rp_hid_input(&map,0,packet,8,press,NULL) && presses == 1);
    packet[2] = 0; assert(rp_hid_input(&map,0,packet,8,press,NULL));
    packet[2] = 0x4e; assert(rp_hid_input(&map,0,packet,8,press,NULL) && presses == 2);
    const uint8_t consumer[] = {5,12,9,1,0xa1,1,0x85,3,0x19,0,0x2a,0xff,3,0x15,0,0x26,0xff,3,0x75,16,0x95,1,0x81,0,0xc0};
    assert(rp_hid_parse(&map, consumer, sizeof(consumer)));
    uint8_t media[] = {0xb5,0};
    assert(rp_hid_input(&map,3,media,2,press,NULL) && last == RP_HID_KEY(12,0xb5));
    assert(!rp_hid_input(&map,0,media,2,press,NULL));
    const uint8_t bitmap[] = {5,7,0x19,0x4b,0x29,0x52,0x15,0,0x25,1,0x75,1,0x95,8,0x81,2};
    assert(rp_hid_parse(&map, bitmap, sizeof(bitmap)));
    uint8_t one = 8; assert(rp_hid_input(&map,0,&one,1,press,NULL) && last == RP_HID_KEY(7,0x4e));
    for (size_t n = 0; n < sizeof(keyboard); ++n) assert(!rp_hid_parse(&map, keyboard, n));
    uint32_t seed = 13; uint8_t noise[128];
    for (int n = 0; n < 20000; ++n) {
        for (unsigned i = 0; i < sizeof(noise); ++i) { seed = seed * 1664525u + 1013904223u; noise[i] = seed >> 24; }
        if (rp_hid_parse(&map, noise, sizeof(noise))) (void)rp_hid_input(&map,0,noise,64,press,NULL);
    }
    puts("BLE HID parser tests passed");
}
