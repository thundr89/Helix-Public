/*
 * CoD4 1.7 network codec implementation.
 * Ported from janost/vcod (GPL-3.0) crates/cod4/src/net/ and crates/common/src/net/.
 *
 * Copyright (C) 2026 Helix-Public contributors
 * Licensed under GNU General Public License v3.0 or later.
 */
#include "cod4_net_codec.h"

#include <stdlib.h>
#include <string.h>

#define COD4_HUFF_END 256u
#define COD4_HUFF_LEAF 0x8000u
#define COD4_FRAGMENT_BIT 0x80000000u

static const char* const COD4_HUFF_CODES[257] = {
    "100", "10100", "110110", "110101", "111110", "110010", "00000", "001110",
    "1010111", "0110001", "0000110", "11100101", "11000010", "11010010", "10111011", "0101101",
    "0010001", "0100100", "01100101", "01001110", "111111101", "111010111", "0001001", "01001111",
    "01010100", "111100000", "11101111", "00001110", "01101001", "00010110", "01100000", "11000110",
    "010100", "110111010", "0010111", "111111100", "110000111", "101101000", "110111101", "110001000",
    "111000110", "001101001", "001101011", "010001110", "00111101", "111000000", "110100110", "101011001",
    "0100000", "0011000", "11110101", "11110100", "11011100", "01011100", "01001100", "01001101",
    "10111100", "00001010", "111011001", "101110100", "110100111", "111100010", "01101100", "11100001",
    "0101111", "10110000", "11110011", "01001010", "0001100", "00001000", "110100000", "111101110",
    "00101011", "110011101", "111000111", "001111100", "101010100", "111111111", "0100001", "0111011",
    "00011100", "000010010", "110000010", "000010011", "011111000", "011011100", "011001101", "001011011",
    "111001111", "011101001", "000111011", "110000110", "101101010", "000100010", "001010101", "01011101",
    "11101001", "00011010", "111000101", "101101001", "00010100", "011111001", "01000100", "101110101",
    "00001011", "001111101", "1110101001", "001111000", "11000000", "110111110", "110011111", "111100100",
    "01010111", "011111011", "111111110", "111001110", "101110011", "1111110000", "110100010", "011110101",
    "00011111", "011010111", "011111111", "101100101", "111111010", "110011000", "01000110", "10101000",
    "001001", "10101001", "11000111", "10111111", "01001011", "001011000", "101100100", "101111010",
    "11101000", "011101010", "001011001", "011110110", "00101001", "010101100", "11101101", "110011010",
    "111101101", "001101101", "010101101", "010001011", "101101100", "1110101000", "000111010", "000011110",
    "101110001", "011011101", "101011000", "011010000", "110100011", "000101011", "000101010", "111001100",
    "01101101", "001010001", "010110010", "1110111010", "011110111", "1110111001", "000011111", "1110001000",
    "010101011", "1011110111", "110011110", "1111110001", "010001010", "111011000", "001101010", "001011010",
    "10110111", "110000011", "001101000", "001000000", "010101010", "101101011", "00110111", "110001001",
    "110111111", "001000001", "000100011", "011111010", "111010110", "111111011", "111100001", "00011110",
    "0011001", "01111001", "01111000", "111010101", "01011000", "011101000", "011010110", "101101101",
    "00011011", "001111111", "1111001011", "1110001001", "110111100", "011001111", "010110011", "101110000",
    "111111001", "001101100", "101011010", "001111001", "1111001010", "10111101101", "011000011", "001010000",
    "10101011", "011010001", "1110111011", "011001100", "101010101", "011001110", "111100011", "00010000",
    "11100100", "101011011", "101110010", "011111110", "101111100", "1110111000", "001010100", "101111101",
    "111001101", "011110100", "011000010", "001111110", "110011011", "010001111", "111000001", "00100001",
    "10110011", "110011001", "011101011", "110111011", "111101111", "110011100", "110100001", "00010111",
    "01101010", "111101100", "01101111", "01100100", "01111110", "10110001", "11000101", "011100",
    "10111101100",
};

static uint32_t read_u32_le(const uint8_t* p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint16_t read_u16_le(const uint8_t* p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static void write_u32_le(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)((v >> 8) & 0xffu);
    p[2] = (uint8_t)((v >> 16) & 0xffu);
    p[3] = (uint8_t)((v >> 24) & 0xffu);
}

static void write_u16_le(uint8_t* p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xffu);
    p[1] = (uint8_t)((v >> 8) & 0xffu);
}

void cod4_huff_init(Cod4Huffman* h) {
    int sym;
    memset(h, 0, sizeof(*h));
    h->trie_len = 1;
    for (sym = 0; sym < 257; ++sym) {
        const char* s = COD4_HUFF_CODES[sym];
        size_t n = strlen(s);
        uint16_t bits = 0;
        size_t i;
        int at = 0;
        for (i = 0; i < n; ++i) {
            int b = (s[i] == '1') ? 1 : 0;
            bits |= (uint16_t)(b << i);
            if (i + 1 < n) {
                if (h->trie[at][b] == 0) {
                    h->trie[at][b] = (uint16_t)h->trie_len;
                    h->trie_len++;
                }
                at = (int)h->trie[at][b];
            } else {
                h->trie[at][b] = (uint16_t)(COD4_HUFF_LEAF + (uint16_t)sym);
            }
        }
        h->code[sym] = bits;
        h->len[sym] = (uint8_t)n;
    }
}

size_t cod4_huff_compress(const Cod4Huffman* h, const uint8_t* src, size_t src_len,
                          uint8_t* dst, size_t dst_cap) {
    size_t bit = 0;
    size_t i;
    for (i = 0; i < src_len; ++i) {
        uint16_t code = h->code[src[i]];
        uint8_t len = h->len[src[i]];
        uint8_t k;
        for (k = 0; k < len; ++k) {
            size_t byte_idx = bit >> 3;
            if (byte_idx >= dst_cap) return 0;
            if ((bit & 7u) == 0) dst[byte_idx] = 0;
            if ((code >> k) & 1u) dst[byte_idx] |= (uint8_t)(1u << (bit & 7u));
            bit++;
        }
    }
    return (bit + 7u) >> 3;
}

size_t cod4_huff_decompress(const Cod4Huffman* h, const uint8_t* src, size_t src_len,
                            uint8_t* dst, size_t dst_cap) {
    size_t out_n = 0;
    size_t i;
    int at = 0;
    for (i = 0; i < src_len; ++i) {
        uint8_t byte = src[i];
        int k;
        for (k = 0; k < 8; ++k) {
            int b = (byte >> k) & 1;
            uint16_t link = h->trie[at][b];
            if (link < COD4_HUFF_LEAF) {
                at = (int)link;
                continue;
            }
            if ((uint16_t)(link - COD4_HUFF_LEAF) == COD4_HUFF_END) {
                return out_n;
            }
            if (out_n >= dst_cap) return out_n;
            dst[out_n++] = (uint8_t)(link - COD4_HUFF_LEAF);
            at = 0;
        }
    }
    return out_n;
}

static int32_t sign_extend(uint32_t value, int width, int is_signed) {
    if (is_signed && width > 0 && width < 32) {
        uint32_t sign = 1u << (width - 1);
        if (value & sign) {
            return (int32_t)(value | ~((1u << width) - 1u));
        }
    }
    return (int32_t)value;
}

void cod4_msg_reader_init(Cod4MsgReader* r, const uint8_t* data, size_t size) {
    r->data = data;
    r->size = size;
    r->bit = 0;
    r->readcount = 0;
    r->overflowed = 0;
}

static uint8_t msg_next_bit(Cod4MsgReader* r) {
    uint8_t v;
    if ((r->bit & 7u) == 0) {
        if (r->readcount >= r->size) {
            r->overflowed = 1;
            return 0;
        }
        r->bit = r->readcount * 8u;
        r->readcount++;
    }
    v = (uint8_t)((r->data[r->bit >> 3] >> (r->bit & 7u)) & 1u);
    r->bit++;
    return v;
}

static uint8_t msg_next_byte(Cod4MsgReader* r) {
    if (r->readcount >= r->size) {
        r->overflowed = 1;
        return 0;
    }
    return r->data[r->readcount++];
}

int32_t cod4_msg_read_bits(Cod4MsgReader* r, int bits) {
    int is_signed = bits < 0;
    int width = is_signed ? -bits : bits;
    uint32_t value = 0;
    int i;
    if (width <= 0 || r->overflowed) return 0;
    if (width > 32) width = 32;
    for (i = 0; i < width; ++i) {
        value |= (uint32_t)msg_next_bit(r) << i;
    }
    return sign_extend(value, width, is_signed);
}

int32_t cod4_msg_read_packed_bits(Cod4MsgReader* r, int bits) {
    int is_signed = bits < 0;
    int width = is_signed ? -bits : bits;
    int rem, got, i;
    uint32_t value = 0;
    if (width <= 0 || r->overflowed) return 0;
    if (width > 32) width = 32;
    rem = width & 7;
    for (i = 0; i < rem; ++i) {
        value |= (uint32_t)msg_next_bit(r) << i;
    }
    got = rem;
    while (got < width) {
        value |= (uint32_t)msg_next_byte(r) << got;
        got += 8;
    }
    return sign_extend(value, width, is_signed);
}

uint8_t cod4_msg_read_byte(Cod4MsgReader* r) {
    if (r->overflowed) return 0;
    return msg_next_byte(r);
}

int16_t cod4_msg_read_short(Cod4MsgReader* r) {
    uint8_t lo = cod4_msg_read_byte(r);
    uint8_t hi = cod4_msg_read_byte(r);
    return (int16_t)((uint16_t)lo | ((uint16_t)hi << 8));
}

int32_t cod4_msg_read_long(Cod4MsgReader* r) {
    uint32_t b0 = cod4_msg_read_byte(r);
    uint32_t b1 = cod4_msg_read_byte(r);
    uint32_t b2 = cod4_msg_read_byte(r);
    uint32_t b3 = cod4_msg_read_byte(r);
    return (int32_t)(b0 | (b1 << 8) | (b2 << 16) | (b3 << 24));
}

size_t cod4_msg_read_string(Cod4MsgReader* r, char* out, size_t out_cap) {
    size_t n = 0;
    for (;;) {
        uint8_t c = cod4_msg_read_byte(r);
        if (c == 0 || r->overflowed) break;
        if (out && out_cap > 0 && n + 1 < out_cap) {
            out[n++] = (char)c;
        }
    }
    if (out && out_cap > 0) out[n] = '\0';
    return n;
}

void cod4_msg_writer_init(Cod4MsgWriter* w, uint8_t* buf, size_t cap) {
    w->data = buf;
    w->size = 0;
    w->cap = cap;
    w->bit = 0;
    w->overflowed = 0;
}

static void msg_put_bit(Cod4MsgWriter* w, uint8_t b) {
    if (w->overflowed) return;
    if ((w->bit & 7u) == 0) {
        if (w->size >= w->cap) {
            w->overflowed = 1;
            return;
        }
        w->bit = w->size * 8u;
        w->data[w->size++] = 0;
    }
    if (b & 1u) {
        w->data[w->bit >> 3] |= (uint8_t)(1u << (w->bit & 7u));
    }
    w->bit++;
}

void cod4_msg_write_byte(Cod4MsgWriter* w, uint8_t c) {
    if (w->overflowed) return;
    if (w->size >= w->cap) {
        w->overflowed = 1;
        return;
    }
    w->data[w->size++] = c;
}

void cod4_msg_write_short(Cod4MsgWriter* w, int16_t s) {
    uint16_t u = (uint16_t)s;
    cod4_msg_write_byte(w, (uint8_t)(u & 0xffu));
    cod4_msg_write_byte(w, (uint8_t)((u >> 8) & 0xffu));
}

void cod4_msg_write_long(Cod4MsgWriter* w, int32_t v) {
    uint32_t u = (uint32_t)v;
    cod4_msg_write_byte(w, (uint8_t)(u & 0xffu));
    cod4_msg_write_byte(w, (uint8_t)((u >> 8) & 0xffu));
    cod4_msg_write_byte(w, (uint8_t)((u >> 16) & 0xffu));
    cod4_msg_write_byte(w, (uint8_t)((u >> 24) & 0xffu));
}

void cod4_msg_write_string(Cod4MsgWriter* w, const char* s) {
    if (s) {
        while (*s) {
            cod4_msg_write_byte(w, (uint8_t)*s++);
        }
    }
    cod4_msg_write_byte(w, 0);
}

void cod4_msg_write_bits(Cod4MsgWriter* w, int32_t value, int bits) {
    int width = bits < 0 ? -bits : bits;
    uint32_t u = (uint32_t)value;
    int i;
    if (width <= 0 || w->overflowed) return;
    if (width > 32) width = 32;
    for (i = 0; i < width; ++i) {
        msg_put_bit(w, (uint8_t)(u & 1u));
        u >>= 1;
    }
}

void cod4_msg_write_packed_bits(Cod4MsgWriter* w, int32_t value, int bits) {
    int width = bits < 0 ? -bits : bits;
    uint32_t u = (uint32_t)value;
    int rem, nbytes, i;
    if (width <= 0 || w->overflowed) return;
    if (width > 32) width = 32;
    rem = width & 7;
    for (i = 0; i < rem; ++i) {
        msg_put_bit(w, (uint8_t)(u & 1u));
        u >>= 1;
    }
    nbytes = (width - rem) / 8;
    for (i = 0; i < nbytes; ++i) {
        cod4_msg_write_byte(w, (uint8_t)(u & 0xffu));
        u >>= 8;
    }
}

void cod4_netchan_init(Cod4Netchan* nc, uint16_t qport, int32_t challenge) {
    memset(nc, 0, sizeof(*nc));
    nc->qport = qport;
    nc->challenge = challenge;
    nc->outgoing_seq = 1;
}

void cod4_netchan_free(Cod4Netchan* nc) {
    if (!nc) return;
    free(nc->frag_buf);
    nc->frag_buf = NULL;
    nc->frag_len = 0;
    nc->frag_cap = 0;
}

void cod4_netchan_store_reliable(Cod4Netchan* nc, int32_t seq, const char* cmd) {
    int slot = seq & (COD4_NET_RELIABLE_RING - 1);
    size_t n = cmd ? strlen(cmd) : 0;
    if (n >= COD4_NET_MAX_CMD) n = COD4_NET_MAX_CMD - 1;
    if (cmd && n > 0) memcpy(nc->reliable[slot], cmd, n);
    nc->reliable[slot][n] = '\0';
    if (seq > nc->reliable_seq) nc->reliable_seq = seq;
}

void cod4_netchan_store_server_cmd(Cod4Netchan* nc, int32_t seq, const char* cmd) {
    int slot = seq & (COD4_NET_RELIABLE_RING - 1);
    size_t n = cmd ? strlen(cmd) : 0;
    if (n >= COD4_NET_MAX_CMD) n = COD4_NET_MAX_CMD - 1;
    if (cmd && n > 0) memcpy(nc->server_cmds[slot], cmd, n);
    nc->server_cmds[slot][n] = '\0';
    if (seq > nc->server_cmd_seq) nc->server_cmd_seq = seq;
}

void cod4_scramble_block(uint8_t seed, const uint8_t* key, size_t key_len,
                         uint8_t* block, size_t block_len) {
    size_t index = 0;
    size_t i;
    uint8_t k = seed;
    for (i = 0; i < block_len; ++i) {
        uint8_t c;
        if (index >= key_len) index = 0;
        c = (key && key_len > 0) ? key[index] : 0;
        k ^= (uint8_t)(c << (i & 1u));
        index++;
        block[i] ^= k;
    }
}

int32_t cod4_com_hash_key(const char* s, size_t maxlen) {
    int32_t hash = 0;
    size_t i;
    if (!s) return 0;
    for (i = 0; i < maxlen && s[i] != '\0'; ++i) {
        int32_t b = (int32_t)(int8_t)s[i];
        hash = (int32_t)((uint32_t)hash + (uint32_t)(b * (int32_t)(i + 0x77)));
    }
    return (hash >> 10) ^ hash ^ (hash >> 20);
}

int cod4_netchan_process_in(Cod4Netchan* nc, const uint8_t* pkt, size_t pkt_len,
                            uint32_t* out_seq, int32_t* out_rel_ack,
                            uint8_t* out_payload, size_t out_cap, size_t* out_len) {
    uint32_t raw, seq;
    int fragmented;
    const uint8_t* body;
    size_t body_len;
    int32_t rel_ack;
    const char* key_str;
    uint8_t seed;

    if (pkt_len < 4) return -1;
    raw = read_u32_le(pkt);
    fragmented = (raw & COD4_FRAGMENT_BIT) != 0;
    seq = raw & ~COD4_FRAGMENT_BIT;
    if (seq <= nc->incoming_seq) return 0;

    if (!fragmented) {
        body = pkt + 4;
        body_len = pkt_len - 4;
        if (body_len > out_cap) return -1;
        memcpy(out_payload, body, body_len);
        nc->incoming_seq = seq;
    } else {
        uint32_t fstart;
        uint16_t flen;
        if (pkt_len < 10) return 0;
        fstart = read_u32_le(pkt + 4);
        flen = read_u16_le(pkt + 8);
        if (10u + (size_t)flen > pkt_len) return 0;
        if (seq != nc->frag_seq) {
            nc->frag_seq = seq;
            nc->frag_len = 0;
        }
        if ((size_t)fstart != nc->frag_len) return 0;
        if (nc->frag_len + (size_t)flen > COD4_NET_MAX_MSGLEN) return 0;
        if (nc->frag_len + (size_t)flen > nc->frag_cap) {
            size_t ncap = nc->frag_cap ? nc->frag_cap * 2 : 4096;
            uint8_t* grown;
            while (ncap < nc->frag_len + (size_t)flen) ncap *= 2;
            grown = (uint8_t*)realloc(nc->frag_buf, ncap);
            if (!grown) return -1;
            nc->frag_buf = grown;
            nc->frag_cap = ncap;
        }
        memcpy(nc->frag_buf + nc->frag_len, pkt + 10, flen);
        nc->frag_len += flen;
        if (flen == COD4_NET_FRAGMENT_SIZE) return 0;
        if (nc->frag_len > out_cap) {
            nc->frag_len = 0;
            return -1;
        }
        memcpy(out_payload, nc->frag_buf, nc->frag_len);
        body_len = nc->frag_len;
        nc->frag_len = 0;
        nc->incoming_seq = seq;
    }

    rel_ack = (body_len >= 4) ? (int32_t)read_u32_le(out_payload) : 0;
    nc->reliable_ack = rel_ack;
    key_str = nc->reliable[rel_ack & (COD4_NET_RELIABLE_RING - 1)];
    if (body_len > 4) {
        seed = (uint8_t)((uint32_t)nc->challenge ^ seq);
        cod4_scramble_block(seed, (const uint8_t*)key_str, strlen(key_str),
                            out_payload + 4, body_len - 4);
    }
    if (out_seq) *out_seq = seq;
    if (out_rel_ack) *out_rel_ack = rel_ack;
    if (out_len) *out_len = body_len;
    return 1;
}

size_t cod4_netchan_build_out(Cod4Netchan* nc, const Cod4Huffman* h,
                              int32_t server_id, int32_t msg_ack, int32_t rel_ack,
                              const uint8_t* ops, size_t ops_len,
                              uint8_t* out_pkt, size_t out_cap) {
    uint8_t comp[COD4_NET_MAX_PACKET];
    size_t comp_len;
    const char* key_str;
    uint8_t seed;
    size_t total;

    if (out_cap < 15) return 0;
    comp_len = cod4_huff_compress(h, ops, ops_len, comp, sizeof(comp));
    if (comp_len == 0 && ops_len > 0) return 0;
    if (9u + comp_len >= COD4_NET_FRAGMENT_SIZE) return 0;
    total = 15u + comp_len;
    if (total > out_cap) return 0;

    key_str = nc->server_cmds[rel_ack & (COD4_NET_RELIABLE_RING - 1)];
    seed = (uint8_t)((uint32_t)nc->challenge ^ (uint32_t)server_id ^ (uint32_t)msg_ack);
    cod4_scramble_block(seed, (const uint8_t*)key_str, strlen(key_str), comp, comp_len);

    write_u32_le(out_pkt, nc->outgoing_seq++);
    write_u16_le(out_pkt + 4, nc->qport);
    out_pkt[6] = (uint8_t)(server_id & 0xff);
    write_u32_le(out_pkt + 7, (uint32_t)msg_ack);
    write_u32_le(out_pkt + 11, (uint32_t)rel_ack);
    if (comp_len > 0) memcpy(out_pkt + 15, comp, comp_len);
    return total;
}

uint32_t cod4_block_checksum_key32(const uint8_t* data, size_t len, uint32_t key) {
    uint32_t crc = ~key;
    size_t i;
    for (i = 0; i < len; ++i) {
        int b;
        crc ^= (uint32_t)data[i];
        for (b = 0; b < 8; ++b) {
            uint32_t mask = (crc & 1u) ? 0xffffffffu : 0u;
            crc = (crc >> 1) ^ (0xedb88320u & mask);
        }
    }
    return ~crc;
}

static void stats_set(uint8_t stats[COD4_STATS_BYTES], uint16_t index, uint32_t val) {
    if (index < 2000u) {
        stats[4u + index] = (uint8_t)(val & 0xffu);
    } else if (index < 3498u) {
        size_t off = (size_t)index * 4u - 5996u;
        write_u32_le(stats + off, val);
    }
}

void cod4_stats_init_fresh(uint8_t out_stats[COD4_STATS_BYTES]) {
    static const struct { uint16_t idx; uint32_t val; } kDefaults[] = {
        {101, 1}, {102, 1}, {103, 1}, {154, 1}, {156, 1}, {160, 1}, {161, 1}, {162, 1},
        {167, 1}, {176, 1}, {184, 1}, {186, 1}, {190, 1}, {201, 25}, {202, 5}, {205, 191},
        {206, 160}, {207, 154}, {208, 103}, {211, 10}, {213, 2}, {214, 3}, {215, 184},
        {216, 156}, {217, 162}, {218, 101}, {221, 81}, {223, 2}, {225, 176}, {226, 167},
        {227, 161}, {228, 103}, {231, 71}, {235, 186}, {236, 156}, {237, 154}, {238, 102},
        {241, 61}, {244, 3}, {245, 176}, {246, 160}, {247, 161}, {248, 101}, {299, 10},
        {3000, 9}, {3002, 9}, {3010, 769}, {3011, 769}, {3020, 801}, {3025, 801},
        {3061, 769}, {3071, 769}, {3080, 769}, {3081, 769},
    };
    size_t i;
    uint32_t crc;
    memset(out_stats, 0, COD4_STATS_BYTES);
    for (i = 0; i < sizeof(kDefaults) / sizeof(kDefaults[0]); ++i) {
        stats_set(out_stats, kDefaults[i].idx, kDefaults[i].val);
    }
    crc = cod4_block_checksum_key32(out_stats + 4, COD4_STATS_BYTES - 4, 0);
    write_u32_le(out_stats, crc);
}

size_t cod4_stats_build_oob_packet(const uint8_t stats[COD4_STATS_BYTES],
                                   uint16_t qport, int idx,
                                   uint8_t* out_pkt, size_t out_cap) {
    size_t start, chunk, total;
    if (idx < 0 || idx >= COD4_STAT_PACKETS) return 0;
    start = (size_t)idx * COD4_STAT_CHUNK;
    chunk = COD4_STATS_BYTES - start;
    if (chunk > COD4_STAT_CHUNK) chunk = COD4_STAT_CHUNK;
    total = 4u + 6u + 2u + 1u + chunk; /* 0xffffffff + "stats\0" + qport + idx + chunk */
    if (total > out_cap) return 0;
    out_pkt[0] = out_pkt[1] = out_pkt[2] = out_pkt[3] = 0xffu;
    memcpy(out_pkt + 4, "stats", 6);
    write_u16_le(out_pkt + 10, qport);
    out_pkt[12] = (uint8_t)idx;
    memcpy(out_pkt + 13, stats + start, chunk);
    return total;
}
