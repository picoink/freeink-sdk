#include <E0470Waveform.h>
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
static void digest(const EpdWaveform* waveform) {
    assert(waveform);
    for (int m = 0; m < waveform->num_modes; ++m) {
        const EpdWaveformPhases* p = waveform->mode_data[m]->range_data[0];
        assert(p && p->luts && p->phases > 0);
        uint32_t hash = 2166136261u;
        for (int i = 0; i < p->phases * 64; ++i) hash = (hash ^ p->luts[i]) * 16777619u;
        printf("%d:%d:%08x\n", waveform->mode_data[m]->type, p->phases, hash);
    }
}
int main(void) {
    my_waveform_init();
    digest(&MY_WAVEFORM);
    digest(my_waveform_fast());
    digest(my_waveform_gray8());
    digest(my_waveform_short_du());
}
