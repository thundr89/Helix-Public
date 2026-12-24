/*
 * Unit tests for cod4_net_codec, cod4_net_proto, and cod4_net_adapter.
 */
#include "cod4_net_adapter.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_failures = 0;

#define CHECK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        g_failures++; \
    } \
} while (0)

typedef struct MockBus {
    uint8_t sv_pkts[32][1500];
    size_t sv_lens[32];
    int sv_count;
    char hx_pkts[32][1500];
    int hx_count;
} MockBus;

static void mock_send_server(void* ud, const uint8_t* data, size_t len) {
    MockBus* b = (MockBus*)ud;
    if (b->sv_count < 32 && len <= sizeof(b->sv_pkts[0])) {
        memcpy(b->sv_pkts[b->sv_count], data, len);
        b->sv_lens[b->sv_count] = len;
        b->sv_count++;
    }
}

static void mock_send_helix(void* ud, const uint8_t* data, size_t len) {
    MockBus* b = (MockBus*)ud;
    if (b->hx_count < 32 && len < sizeof(b->hx_pkts[0])) {
        memcpy(b->hx_pkts[b->hx_count], data, len);
        b->hx_pkts[b->hx_count][len] = '\0';
        b->hx_count++;
    }
}

static void test_huffman_roundtrip(void) {
    Cod4Huffman h;
    uint8_t src[264];
    uint8_t comp[1024];
    uint8_t back[1024];
    size_t clen, dlen;
    int i;
    cod4_huff_init(&h);
    for (i = 0; i < 256; ++i) src[i] = (uint8_t)i;
    memcpy(src + 256, "svc_EOF", 8);
    clen = cod4_huff_compress(&h, src, sizeof(src), comp, sizeof(comp));
    CHECK(clen > 0);
    dlen = cod4_huff_decompress(&h, comp, clen, back, sizeof(back));
    CHECK(dlen >= sizeof(src));
    CHECK(memcmp(src, back, sizeof(src)) == 0);
}

static void test_stats_checksum_and_packets(void) {
    uint8_t stats[COD4_STATS_BYTES];
    uint8_t pkt[1500];
    uint32_t stored_crc, calc_crc;
    size_t n0, n6;
    cod4_stats_init_fresh(stats);
    stored_crc = (uint32_t)stats[0] | ((uint32_t)stats[1] << 8) |
                 ((uint32_t)stats[2] << 16) | ((uint32_t)stats[3] << 24);
    calc_crc = cod4_block_checksum_key32(stats + 4, COD4_STATS_BYTES - 4, 0);
    CHECK(stored_crc == calc_crc);
    CHECK(stats[4 + 205] == 191);
    n0 = cod4_stats_build_oob_packet(stats, 0x1234, 0, pkt, sizeof(pkt));
    n6 = cod4_stats_build_oob_packet(stats, 0x1234, 6, pkt, sizeof(pkt));
    CHECK(n0 == 4 + 6 + 2 + 1 + 1240);
    CHECK(n6 == 4 + 6 + 2 + 1 + 752);
}

static void test_netchan_fragment_and_scramble(void) {
    Cod4Netchan nc;
    uint8_t raw[2000];
    uint8_t frag1[1400], frag2[1400], out[2400];
    uint32_t seq = 0;
    int32_t ack = 0;
    size_t out_len = 0;
    size_t i;

    cod4_netchan_init(&nc, 0x1234, 0x55aa);
    cod4_netchan_store_reliable(&nc, 1, "cp @ 123");
    /* Build raw payload: rel_ack=1, then 1996 bytes of pattern */
    raw[0] = 1; raw[1] = 0; raw[2] = 0; raw[3] = 0;
    for (i = 4; i < sizeof(raw); ++i) raw[i] = (uint8_t)(i & 0xff);
    /* Scramble payload[4..] as server would for seq=5 */
    cod4_scramble_block((uint8_t)(0x55aa ^ 5), (const uint8_t*)"cp @ 123", 8, raw + 4, sizeof(raw) - 4);

    /* Fragment 1: start=0, len=1300 */
    frag1[0] = 5; frag1[1] = 0; frag1[2] = 0; frag1[3] = 0x80;
    frag1[4] = 0; frag1[5] = 0; frag1[6] = 0; frag1[7] = 0;
    frag1[8] = (uint8_t)(1300 & 0xff); frag1[9] = (uint8_t)(1300 >> 8);
    memcpy(frag1 + 10, raw, 1300);

    /* Fragment 2: start=1300, len=700 */
    frag2[0] = 5; frag2[1] = 0; frag2[2] = 0; frag2[3] = 0x80;
    frag2[4] = (uint8_t)(1300 & 0xff); frag2[5] = (uint8_t)(1300 >> 8); frag2[6] = 0; frag2[7] = 0;
    frag2[8] = (uint8_t)(700 & 0xff); frag2[9] = (uint8_t)(700 >> 8);
    memcpy(frag2 + 10, raw + 1300, 700);

    CHECK(cod4_netchan_process_in(&nc, frag1, 1310, &seq, &ack, out, sizeof(out), &out_len) == 0);
    CHECK(cod4_netchan_process_in(&nc, frag2, 710, &seq, &ack, out, sizeof(out), &out_len) == 1);
    CHECK(seq == 5);
    CHECK(ack == 1);
    CHECK(out_len == sizeof(raw));
    CHECK(out[4] == 4 && out[1999] == (uint8_t)(1999 & 0xff));
    cod4_netchan_free(&nc);
}

static void build_synthetic_server_packet(Cod4Netchan* sv_side_ref, const Cod4Huffman* h,
                                          uint32_t seq, int32_t rel_ack,
                                          const uint8_t* plain, size_t plain_len,
                                          uint8_t* out_pkt, size_t* out_len) {
    uint8_t comp[2048];
    size_t clen = cod4_huff_compress(h, plain, plain_len, comp, sizeof(comp));
    const char* key = sv_side_ref->reliable[rel_ack & (COD4_NET_RELIABLE_RING - 1)];
    cod4_scramble_block((uint8_t)((uint32_t)sv_side_ref->challenge ^ seq),
                        (const uint8_t*)key, strlen(key), comp, clen);
    out_pkt[0] = (uint8_t)(seq & 0xffu);
    out_pkt[1] = (uint8_t)((seq >> 8) & 0xffu);
    out_pkt[2] = (uint8_t)((seq >> 16) & 0xffu);
    out_pkt[3] = (uint8_t)((seq >> 24) & 0xffu);
    out_pkt[4] = (uint8_t)(rel_ack & 0xffu);
    out_pkt[5] = (uint8_t)((rel_ack >> 8) & 0xffu);
    out_pkt[6] = (uint8_t)((rel_ack >> 16) & 0xffu);
    out_pkt[7] = (uint8_t)((rel_ack >> 24) & 0xffu);
    memcpy(out_pkt + 8, comp, clen);
    *out_len = 8 + clen;
}

static void test_adapter_full_handshake_and_gamestate(void) {
    MockBus bus;
    Cod4NetAdapter ad;
    uint8_t oob[64];
    uint8_t gs_plain[512], gs_pkt[1024];
    size_t gs_pkt_len = 0;
    Cod4MsgWriter w;

    memset(&bus, 0, sizeof(bus));
    CHECK(cod4_adapter_init(&ad, 0x2222, mock_send_server, mock_send_helix, &bus));

    /* 1. Helix sends OPEN */
    CHECK(cod4_adapter_on_helix_packet(&ad, "HXNET1 42 OPEN 127.0.0.1:28960 Soap", 35, 100));
    CHECK(ad.state == COD4_ADAPTER_CHALLENGING);
    CHECK(bus.sv_count == 1);
    CHECK(memcmp(bus.sv_pkts[0] + 4, "getchallenge 0 ", 15) == 0);

    /* 2. Server replies challengeResponse */
    oob[0] = oob[1] = oob[2] = oob[3] = 0xffu;
    memcpy(oob + 4, "challengeResponse 77777", 23);
    cod4_adapter_on_server_packet(&ad, oob, 27, 120);
    CHECK(ad.state == COD4_ADAPTER_CONNECTING);
    CHECK(bus.sv_count == 2);
    CHECK(memcmp(bus.sv_pkts[1] + 4, "connect \"", 9) == 0);

    /* 3. Server replies connectResponse -> adapter sends stats */
    memcpy(oob + 4, "connectResponse", 15);
    cod4_adapter_on_server_packet(&ad, oob, 19, 140);
    CHECK(ad.state == COD4_ADAPTER_SENDING_STATS);
    CHECK(bus.sv_count == 3);
    CHECK(memcmp(bus.sv_pkts[2] + 4, "stats", 5) == 0);

    /* 4. Server accepts stats with statResponse 0 -> adapter waits for gamestate */
    memcpy(oob + 4, "statResponse 0", 14);
    cod4_adapter_on_server_packet(&ad, oob, 18, 160);
    CHECK(ad.state == COD4_ADAPTER_WAIT_GAMESTATE);

    /* 5. Server sends minimal svc_gamestate with mapname=mp_killhouse, g_gametype=dm */
    cod4_msg_writer_init(&w, gs_plain, sizeof(gs_plain));
    cod4_msg_write_byte(&w, COD4_SVC_GAMESTATE);
    cod4_msg_write_long(&w, 0); /* server_command_sequence */
    cod4_msg_write_byte(&w, COD4_SVC_CONFIGSTRING);
    cod4_msg_write_short(&w, 2);
    /* idx 0: serverinfo */
    cod4_msg_write_bits(&w, 1, 1); /* last+1 = 0 */
    cod4_msg_write_string(&w, "\\mapname\\mp_killhouse\\g_gametype\\dm");
    /* idx 1: systeminfo */
    cod4_msg_write_bits(&w, 1, 1); /* last+1 = 1 */
    cod4_msg_write_string(&w, "\\sv_serverid\\9");
    cod4_msg_write_byte(&w, COD4_SVC_EOF); /* end of gamestate ops */
    cod4_msg_write_long(&w, 3);     /* client_num */
    cod4_msg_write_long(&w, 12345); /* checksum_feed */
    cod4_msg_write_byte(&w, COD4_SVC_EOF); /* end of server message */

    build_synthetic_server_packet(&ad.netchan, &ad.client.huff, 1, 0,
                                  gs_plain, w.size, gs_pkt, &gs_pkt_len);
    cod4_adapter_on_server_packet(&ad, gs_pkt, gs_pkt_len, 180);

    CHECK(ad.state == COD4_ADAPTER_ACTIVE);
    CHECK(ad.client.client_num == 3);
    CHECK(ad.client.server_id == 9);
    CHECK(bus.hx_count == 1);
    CHECK(strcmp(bus.hx_pkts[0], "HXNET1 42 READY 3 mp_killhouse dm") == 0);

    /* 6. Helix sends INPUT -> adapter emits clc_move with queued "cp @ 12345" */
    CHECK(cod4_adapter_on_helix_packet(&ad, "HXNET1 42 INPUT 5.0 90.0 127 0 0 1", 34, 220));
    int before_sv = bus.sv_count;
    cod4_adapter_tick(&ad, 250);
    CHECK(bus.sv_count == before_sv + 1);

    cod4_adapter_free(&ad);
}

int main(void) {
    test_huffman_roundtrip();
    test_stats_checksum_and_packets();
    test_netchan_fragment_and_scramble();
    test_adapter_full_handshake_and_gamestate();
    if (g_failures == 0) {
        printf("cod4_net_adapter_test: PASS\n");
        return 0;
    }
    fprintf(stderr, "cod4_net_adapter_test: %d failures\n", g_failures);
    return 1;
}
