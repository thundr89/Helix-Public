/*
 * CoD4 1.7 network codec: static Huffman, bit-stream reader/writer,
 * netchan framing + fragment reassembly + XOR scramble, and stats block.
 *
 * Wire constants and algorithms ported from janost/vcod (GPL-3.0)
 * crates/cod4/src/net/{huffman,stats,pure}.rs and crates/common/src/net/{netchan,codec}.rs.
 *
 * Copyright (C) 2026 Helix-Public contributors
 * Licensed under GNU General Public License v3.0 or later.
 */
#ifndef COD4_NET_CODEC_H
#define COD4_NET_CODEC_H

#include <stddef.h>
#include <stdint.h>

#define COD4_NET_MAX_PACKET 1400
#define COD4_NET_FRAGMENT_SIZE 1300
#define COD4_NET_MAX_MSGLEN 0x20000
#define COD4_NET_RELIABLE_RING 128
#define COD4_NET_MAX_CMD 1024

#define COD4_STATS_BYTES 0x2000
#define COD4_STAT_PACKETS 7
#define COD4_STAT_CHUNK 1240

typedef struct Cod4Huffman {
    uint16_t code[257];
    uint8_t len[257];
    uint16_t trie[512][2];
    int trie_len;
} Cod4Huffman;

typedef struct Cod4MsgReader {
    const uint8_t* data;
    size_t size;
    size_t bit;
    size_t readcount;
    int overflowed;
} Cod4MsgReader;

typedef struct Cod4MsgWriter {
    uint8_t* data;
    size_t size;
    size_t cap;
    size_t bit;
    int overflowed;
} Cod4MsgWriter;

typedef struct Cod4Netchan {
    uint16_t qport;
    int32_t challenge;
    uint32_t incoming_seq;
    uint32_t outgoing_seq;
    uint32_t frag_seq;
    uint8_t* frag_buf;
    size_t frag_len;
    size_t frag_cap;
    char reliable[COD4_NET_RELIABLE_RING][COD4_NET_MAX_CMD];
    int32_t reliable_seq;
    int32_t reliable_ack;
    char server_cmds[COD4_NET_RELIABLE_RING][COD4_NET_MAX_CMD];
    int32_t server_cmd_seq;
} Cod4Netchan;

/* Static CoD4 1.7 Huffman table */
void cod4_huff_init(Cod4Huffman* h);
size_t cod4_huff_compress(const Cod4Huffman* h, const uint8_t* src, size_t src_len,
                          uint8_t* dst, size_t dst_cap);
size_t cod4_huff_decompress(const Cod4Huffman* h, const uint8_t* src, size_t src_len,
                            uint8_t* dst, size_t dst_cap);

/* Bitstream reader/writer matching CoD4 msg_t */
void cod4_msg_reader_init(Cod4MsgReader* r, const uint8_t* data, size_t size);
int32_t cod4_msg_read_bits(Cod4MsgReader* r, int bits);
int32_t cod4_msg_read_packed_bits(Cod4MsgReader* r, int bits);
uint8_t cod4_msg_read_byte(Cod4MsgReader* r);
int16_t cod4_msg_read_short(Cod4MsgReader* r);
int32_t cod4_msg_read_long(Cod4MsgReader* r);
size_t cod4_msg_read_string(Cod4MsgReader* r, char* out, size_t out_cap);

void cod4_msg_writer_init(Cod4MsgWriter* w, uint8_t* buf, size_t cap);
void cod4_msg_write_bits(Cod4MsgWriter* w, int32_t value, int bits);
void cod4_msg_write_packed_bits(Cod4MsgWriter* w, int32_t value, int bits);
void cod4_msg_write_byte(Cod4MsgWriter* w, uint8_t c);
void cod4_msg_write_short(Cod4MsgWriter* w, int16_t s);
void cod4_msg_write_long(Cod4MsgWriter* w, int32_t v);
void cod4_msg_write_string(Cod4MsgWriter* w, const char* s);

/* Netchan + XOR scramble + Com_HashKey */
void cod4_netchan_init(Cod4Netchan* nc, uint16_t qport, int32_t challenge);
void cod4_netchan_free(Cod4Netchan* nc);
void cod4_netchan_store_reliable(Cod4Netchan* nc, int32_t seq, const char* cmd);
void cod4_netchan_store_server_cmd(Cod4Netchan* nc, int32_t seq, const char* cmd);
void cod4_scramble_block(uint8_t seed, const uint8_t* key, size_t key_len,
                         uint8_t* block, size_t block_len);
int32_t cod4_com_hash_key(const char* s, size_t maxlen);

/*
 * Processes an incoming server netchan packet (non-OOB).
 * Returns:
 *   1 if a complete message was assembled and decoded into out_payload (length *out_len,
 *     with server sequence *out_seq and reliable_ack *out_rel_ack),
 *   0 if stale/duplicate/partial fragment,
 *  -1 on error or buffer overflow.
 */
int cod4_netchan_process_in(Cod4Netchan* nc, const uint8_t* pkt, size_t pkt_len,
                            uint32_t* out_seq, int32_t* out_rel_ack,
                            uint8_t* out_payload, size_t out_cap, size_t* out_len);

/*
 * Builds an outgoing client netchan packet:
 * [u32 seq][u16 qport][u8 server_id][i32 msg_ack][i32 rel_ack][scrambled huff(ops)].
 * Returns total packet length, or 0 on overflow.
 */
size_t cod4_netchan_build_out(Cod4Netchan* nc, const Cod4Huffman* h,
                              int32_t server_id, int32_t msg_ack, int32_t rel_ack,
                              const uint8_t* ops, size_t ops_len,
                              uint8_t* out_pkt, size_t out_cap);

/* Stats block + CRC-32 */
uint32_t cod4_block_checksum_key32(const uint8_t* data, size_t len, uint32_t key);
void cod4_stats_init_fresh(uint8_t out_stats[COD4_STATS_BYTES]);
size_t cod4_stats_build_oob_packet(const uint8_t stats[COD4_STATS_BYTES],
                                   uint16_t qport, int idx,
                                   uint8_t* out_pkt, size_t out_cap);

#endif
