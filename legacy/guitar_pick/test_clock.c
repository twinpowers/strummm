/* Run with: cc -std=c11 -Wall -Wextra -Werror test_clock.c -o test_clock && ./test_clock */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "guitar_pick.c"

static uint8_t messages[16][3];
static int lengths[16];

static void send_realtime(midi_fx_api_v1_t *api, void *instance, uint8_t status) {
    assert(api->process_midi(instance, &status, 1, messages, lengths, 16) == 1);
    assert(lengths[0] == 1 && messages[0][0] == status);
}

static void hold_note(midi_fx_api_v1_t *api, void *instance) {
    const uint8_t note[] = {0x92, 60, 97};
    assert(api->process_midi(instance, note, 3, messages, lengths, 16) == 0);
}

static int render(midi_fx_api_v1_t *api, void *instance) {
    return api->tick(instance, 128, 44100, messages, lengths, 16);
}

static void expect_on(midi_fx_api_v1_t *api, void *instance) {
    int n = render(api, instance);
    assert(n == 1 && lengths[0] == 3);
    assert(messages[0][0] == 0x92 && messages[0][1] == 60 && messages[0][2] == 97);
}

static void expect_off(midi_fx_api_v1_t *api, void *instance) {
    int n = render(api, instance);
    assert(n == 1 && messages[0][0] == 0x82 && messages[0][1] == 60);
}

static void next_step(midi_fx_api_v1_t *api, void *instance, int clocks) {
    for (int i = 0; i < clocks - 1; ++i) {
        send_realtime(api, instance, 0xf8);
        assert(render(api, instance) == 0);
    }
    send_realtime(api, instance, 0xf8);
    expect_on(api, instance);
}

int main(void) {
    midi_fx_api_v1_t *api = move_midi_fx_init(NULL);
    assert(api && api->api_version == 1);

    /* Enable sync during playback: the old voice is released and clocks alone
     * (without another Start) drive the next step. */
    void *p = api->create_instance(NULL, NULL); assert(p);
    api->set_param(p, "length", "1");
    send_realtime(api, p, 0xfa);
    hold_note(api, p);
    expect_on(api, p);
    api->set_param(p, "sync", "Clock");
    expect_off(api, p);
    next_step(api, p, 12); /* Schwung uses 24 PPQN, default rate 1/8. */

    /* Stop releases sounding notes; clocks while stopped cannot restart it. */
    send_realtime(api, p, 0xfc);
    expect_off(api, p);
    for (int i = 0; i < 24; ++i) {
        send_realtime(api, p, 0xf8);
        assert(render(api, p) == 0);
    }
    send_realtime(api, p, 0xfb);
    next_step(api, p, 12);
    api->destroy_instance(p);

    /* Restore a saved clock-enabled state after Start has already arrived. */
    p = api->create_instance(NULL, NULL); assert(p);
    send_realtime(api, p, 0xfa);
    hold_note(api, p);
    api->set_param(p, "state", "{\"sync\":1,\"division\":4,\"length\":1,\"step1\":1}");
    next_step(api, p, 6);
    api->destroy_instance(p);

    /* A newly loaded plugin missed Start entirely: incoming clocks join it. */
    p = api->create_instance(NULL, NULL); assert(p);
    api->set_param(p, "state", "{\"sync\":1,\"division\":1,\"length\":1,\"step1\":1}");
    hold_note(api, p);
    next_step(api, p, 24);
    api->destroy_instance(p);

    /* A Stop observed in Free mode remains authoritative after enabling sync. */
    p = api->create_instance(NULL, NULL); assert(p);
    send_realtime(api, p, 0xfc);
    api->set_param(p, "sync", "Clock");
    hold_note(api, p);
    for (int i = 0; i < 12; ++i) {
        send_realtime(api, p, 0xf8);
        assert(render(api, p) == 0);
    }
    send_realtime(api, p, 0xfa);
    expect_on(api, p);
    api->destroy_instance(p);

    puts("Clock sync regression checks passed");
    return 0;
}
