/*
 * uzlib  -  tiny deflate/inflate library (deflate, gzip, zlib)
 *
 * Copyright (c) 2003 by Joergen Ibsen / Jibz
 * All Rights Reserved
 * http://www.ibsensoftware.com/
 *
 * Copyright (c) 2014-2018 by Paul Sokolovsky
 *
 * This software is provided 'as-is', without any express
 * or implied warranty.  In no event will the authors be
 * held liable for any damages arising from the use of
 * this software.
 *
 * Permission is granted to anyone to use this software
 * for any purpose, including commercial applications,
 * and to alter it and redistribute it freely, subject to
 * the following restrictions:
 *
 * 1. The origin of this software must not be
 *    misrepresented; you must not claim that you
 *    wrote the original software. If you use this
 *    software in a product, an acknowledgment in
 *    the product documentation would be appreciated
 *    but is not required.
 *
 * 2. Altered source versions must be plainly marked
 *    as such, and must not be misrepresented as
 *    being the original software.
 *
 * 3. This notice may not be removed or altered from
 *    any source distribution.
 */

#include <assert.h>
#include <string.h>
#include "tinf.h"

#define UZLIB_DUMP_ARRAY(heading, arr, size) \
    { \
        printf("%s", heading); \
        for (int i = 0; i < size; ++i) { \
            printf(" %d", (arr)[i]); \
        } \
        printf("\n"); \
    }

uint32_t tinf_get_le_uint32(TINF_DATA *d);
uint32_t tinf_get_be_uint32(TINF_DATA *d);

/* --------------------------------------------------- *
 * -- uninitialized global data (static structures) -- *
 * --------------------------------------------------- */

#ifdef RUNTIME_BITS_TABLES

/* extra bits and base tables for length codes */
unsigned char length_bits[30];
unsigned short length_base[30];

/* extra bits and base tables for distance codes */
unsigned char dist_bits[30];
unsigned short dist_base[30];

#else

const unsigned char length_bits[30] = {
   0, 0, 0, 0, 0, 0, 0, 0,
   1, 1, 1, 1, 2, 2, 2, 2,
   3, 3, 3, 3, 4, 4, 4, 4,
   5, 5, 5, 5
};
const unsigned short length_base[30] = {
   3, 4, 5, 6, 7, 8, 9, 10,
   11, 13, 15, 17, 19, 23, 27, 31,
   35, 43, 51, 59, 67, 83, 99, 115,
   131, 163, 195, 227, 258
};

const unsigned char dist_bits[30] = {
   0, 0, 0, 0, 1, 1, 2, 2,
   3, 3, 4, 4, 5, 5, 6, 6,
   7, 7, 8, 8, 9, 9, 10, 10,
   11, 11, 12, 12, 13, 13
};
const unsigned short dist_base[30] = {
   1, 2, 3, 4, 5, 7, 9, 13,
   17, 25, 33, 49, 65, 97, 129, 193,
   257, 385, 513, 769, 1025, 1537, 2049, 3073,
   4097, 6145, 8193, 12289, 16385, 24577
};

#endif

/* special ordering of code length codes */
const unsigned char clcidx[] = {
   16, 17, 18, 0, 8, 7, 9, 6,
   10, 5, 11, 4, 12, 3, 13, 2,
   14, 1, 15
};

/* ----------------------- *
 * -- utility functions -- *
 * ----------------------- */

#ifdef RUNTIME_BITS_TABLES
/* build extra bits and base tables */
static void tinf_build_bits_base(unsigned char *bits, unsigned short *base, int delta, int first)
{
   int i, sum;

   /* build bits table */
   for (i = 0; i < delta; ++i) bits[i] = 0;
   for (i = 0; i < 30 - delta; ++i) bits[i + delta] = i / delta;

   /* build base table */
   for (sum = first, i = 0; i < 30; ++i)
   {
      base[i] = sum;
      sum += 1 << bits[i];
   }
}
#endif

/* build the fixed huffman trees */
static void tinf_build_fixed_trees(TINF_TREE *lt, TINF_TREE *dt)
{
   int i;

   /* build fixed length tree */
   for (i = 0; i < 7; ++i) lt->table[i] = 0;

   lt->table[7] = 24;
   lt->table[8] = 152;
   lt->table[9] = 112;

   for (i = 0; i < 24; ++i) lt->trans[i] = 256 + i;
   for (i = 0; i < 144; ++i) lt->trans[24 + i] = i;
   for (i = 0; i < 8; ++i) lt->trans[24 + 144 + i] = 280 + i;
   for (i = 0; i < 112; ++i) lt->trans[24 + 144 + 8 + i] = 144 + i;

   /* build fixed distance tree */
   for (i = 0; i < 5; ++i) dt->table[i] = 0;

   dt->table[5] = 32;

   for (i = 0; i < 32; ++i) dt->trans[i] = i;
}

/* given an array of code lengths, build a tree */
static void tinf_build_tree(TINF_TREE *t, const unsigned char *lengths, unsigned int num)
{
   unsigned short offs[16];
   unsigned int i, sum;

   /* clear code length count table */
   for (i = 0; i < 16; ++i) t->table[i] = 0;

   /* scan symbol lengths, and sum code length counts */
   for (i = 0; i < num; ++i) t->table[lengths[i]]++;

   #if UZLIB_CONF_DEBUG_LOG >= 2
   UZLIB_DUMP_ARRAY("codelen counts:", t->table, TINF_ARRAY_SIZE(t->table));
   #endif

   /* In the lengths array, 0 means unused code. So, t->table[0] now contains
      number of unused codes. But table's purpose is to contain # of codes of
      particular length, and there're 0 codes of length 0. */
   t->table[0] = 0;

   /* compute offset table for distribution sort */
   for (sum = 0, i = 0; i < 16; ++i)
   {
      offs[i] = sum;
      sum += t->table[i];
   }

   #if UZLIB_CONF_DEBUG_LOG >= 2
   UZLIB_DUMP_ARRAY("codelen offsets:", offs, TINF_ARRAY_SIZE(offs));
   #endif

   /* create code->symbol translation table (symbols sorted by code) */
   for (i = 0; i < num; ++i)
   {
      if (lengths[i]) t->trans[offs[lengths[i]]++] = i;
   }
}

/* Local change (table-driven Huffman decoding, scripts/uzlib_patches/0003-tinflate-table-huffman.patch): the lookup
   table for the tree built from these code lengths. Entry i is the code its low TINF_FAST_BITS
   bits start with (deflate packs codes most significant bit first, so a code's bits are reversed): len << 12 |
   symbol, or 0 when the code is longer or is no code of the tree. Codes are assigned in canonical order (RFC 1951
   3.2.2), the order tinf_decode_symbol()'s bit-by-bit walk reads them in, so both decode a code alike. An
   over-subscribed tree (no valid deflate stream has one) gets no table and is decoded bit by bit, as before. */
static const unsigned short *tinf_build_fast(const unsigned char *lengths, unsigned int num, unsigned short *fast)
{
   unsigned short count[16];
   unsigned short next[16];
   unsigned int i, len, code;
   int left = 1;

   /* counted here, not taken from the tree: tinf_build_fixed_trees() sets only the counts its lengths use */
   for (len = 0; len < 16; ++len) count[len] = 0;
   for (i = 0; i < num; ++i) count[lengths[i]]++;
   count[0] = 0;
   for (len = 1; len < 16; ++len) {
      left = (left << 1) - count[len];
      if (left < 0) return 0;
   }
   for (code = 0, len = 1; len < 16; ++len) {
      code = (code + count[len - 1]) << 1;
      next[len] = (unsigned short)code;
   }
   memset(fast, 0, sizeof(unsigned short) << TINF_FAST_BITS);
   for (i = 0; i < num; ++i) {
      unsigned int rev = 0, k;
      len = lengths[i];
      if (len == 0) continue;
      code = next[len]++;
      if (len > TINF_FAST_BITS) continue;
      for (k = 0; k < len; ++k) rev |= ((code >> k) & 1u) << (len - 1 - k);
      for (k = rev; k < (1u << TINF_FAST_BITS); k += 1u << len) fast[k] = (unsigned short)(len << 12 | i);
   }
   return fast;
}

/* ---------------------- *
 * -- decode functions -- *
 * ---------------------- */

unsigned char uzlib_get_byte(TINF_DATA *d)
{
    /* If end of source buffer is not reached, return next byte from source
       buffer. */
    if (d->source < d->source_limit) {
        return *d->source++;
    }

    /* Otherwise if there's callback and we haven't seen EOF yet, try to
       read next byte using it. (Note: the callback can also update ->source
       and ->source_limit). */
    if (d->readSource && !d->eof) {
        int val = d->readSource(d);
        if (val >= 0) {
            return (unsigned char)val;
        }
    }

    /* Otherwise, we hit EOF (either from ->readSource() or from exhaustion
       of the buffer), and it will be "sticky", i.e. further calls to this
       function will end up here too. */
    d->eof = true;

    return 0;
}

/* a trailer after the stream: its first bytes may already sit in the bit buffer (local change, see tinf_refill) */
static int tinf_aligned_byte(TINF_DATA *d);

static uint32_t tinf_trailer_byte(TINF_DATA *d)
{
    const int byte = tinf_aligned_byte(d);
    if (byte < 0) {
        d->eof = true;
        return 0;
    }
    return (uint32_t)byte;
}

uint32_t tinf_get_le_uint32(TINF_DATA *d)
{
    uint32_t val = 0;
    int i;
    for (i = 4; i--;) {
        val = val >> 8 | tinf_trailer_byte(d) << 24;
    }
    return val;
}

uint32_t tinf_get_be_uint32(TINF_DATA *d)
{
    uint32_t val = 0;
    int i;
    for (i = 4; i--;) {
        val = val << 8 | tinf_trailer_byte(d);
    }
    return val;
}

/* Local change (table-driven Huffman decoding): the bit buffer holds up to 32 input bits and is topped up to at least
   25 a byte at a time, so a field or a code (at most 16 bits) comes out of a register instead of a call per bit. Past
   the end of the input it takes zero bytes and counts them (padbits): a decode that takes such a bit was cut short,
   which TINF_CUT_SHORT tells. uzlib read a byte only when it needed one and took d->eof for that; with the look-ahead,
   eof means only that the input has ended. */
#define TINF_CUT_SHORT(d) ((d)->bitcount < (d)->padbits)

static void tinf_refill(TINF_DATA *d)
{
   while (d->bitcount <= 24) {
      unsigned int byte;
      if (d->source < d->source_limit) {
         byte = *d->source++;
      } else {
         byte = uzlib_get_byte(d);
         if (d->eof) d->padbits += 8;
      }
      d->tag |= byte << d->bitcount;
      d->bitcount += 8;
   }
}

/* read a num bit value (num <= 16) from a stream */
static unsigned int tinf_bits(TINF_DATA *d, int num)
{
   unsigned int val;
   if (d->bitcount < (unsigned int)num) tinf_refill(d);
   val = d->tag & ((1u << num) - 1);
   d->tag >>= num;
   d->bitcount -= num;
   return val;
}

/* get one bit from source stream */
static int tinf_getbit(TINF_DATA *d)
{
   return (int)tinf_bits(d, 1);
}

/* read a num bit value from a stream and add base */
static unsigned int tinf_read_bits(TINF_DATA *d, int num, int base)
{
   return tinf_bits(d, num) + base;
}

/* The next whole byte at a byte boundary (a stored block's, a trailer's): whole bytes the bit buffer holds come first,
   then the source. -1 when the input has none. Not d->eof: the look-ahead sets it while the buffer still holds the
   input's last bytes. */
static int tinf_aligned_byte(TINF_DATA *d)
{
   unsigned char byte;
   if (d->bitcount & 7) tinf_bits(d, d->bitcount & 7);
   if (d->bitcount >= 8) {
      byte = (unsigned char)tinf_bits(d, 8);
      return TINF_CUT_SHORT(d) ? -1 : byte;
   }
   byte = uzlib_get_byte(d);
   return d->eof ? -1 : byte;
}

/* given a data stream and a tree (with its lookup table, or NULL), decode a symbol */
static int tinf_decode_symbol(TINF_DATA *d, TINF_TREE *t, const unsigned short *fast)
{
   int sum = 0, cur = 0, len = 0;

   /* a code takes at most 16 bits, including the one that finds it is none */
   if (d->bitcount < 16) tinf_refill(d);
   if (fast) {
      const unsigned int entry = fast[d->tag & ((1u << TINF_FAST_BITS) - 1)];
      if (entry) {
         d->tag >>= entry >> 12;
         d->bitcount -= entry >> 12;
         return (int)(entry & 0x0fff);
      }
   }

   /* get more bits while code value is above sum */
   do {

      cur = 2*cur + (int)(d->tag & 1);
      d->tag >>= 1;
      d->bitcount--;

      if (++len == TINF_ARRAY_SIZE(t->table)) {
         return TINF_DATA_ERROR;
      }

      sum += t->table[len];
      cur -= t->table[len];

   } while (cur >= 0);

   sum += cur;
   #if UZLIB_CONF_PARANOID_CHECKS
   if (sum < 0 || sum >= TINF_ARRAY_SIZE(t->trans)) {
      return TINF_DATA_ERROR;
   }
   #endif

   return t->trans[sum];
}

/* given a data stream, decode dynamic trees from it */
static int tinf_decode_trees(TINF_DATA *d, TINF_TREE *lt, TINF_TREE *dt)
{
   /* code lengths for 288 literal/len symbols and 32 dist symbols */
   unsigned char lengths[288+32];
   unsigned int hlit, hdist, hclen, hlimit;
   unsigned int i, num, length;

   /* get 5 bits HLIT (257-286) */
   hlit = tinf_read_bits(d, 5, 257);

   /* get 5 bits HDIST (1-32) */
   hdist = tinf_read_bits(d, 5, 1);

   /* get 4 bits HCLEN (4-19) */
   hclen = tinf_read_bits(d, 4, 4);

   for (i = 0; i < 19; ++i) lengths[i] = 0;

   /* read code lengths for code length alphabet */
   for (i = 0; i < hclen; ++i)
   {
      /* get 3 bits code length (0-7) */
      unsigned int clen = tinf_read_bits(d, 3, 0);

      lengths[clcidx[i]] = clen;
   }

   /* build code length tree, temporarily use length tree */
   tinf_build_tree(lt, lengths, 19);

   /* decode code lengths for the dynamic trees */
   hlimit = hlit + hdist;
   for (num = 0; num < hlimit; )
   {
      int sym = tinf_decode_symbol(d, lt, 0);
      unsigned char fill_value = 0;
      int lbits, lbase = 3;

      /* error decoding */
      if (sym < 0) return sym;

      switch (sym)
      {
      case 16:
         /* copy previous code length 3-6 times (read 2 bits) */
         if (num == 0) return TINF_DATA_ERROR;
         fill_value = lengths[num - 1];
         lbits = 2;
         break;
      case 17:
         /* repeat code length 0 for 3-10 times (read 3 bits) */
         lbits = 3;
         break;
      case 18:
         /* repeat code length 0 for 11-138 times (read 7 bits) */
         lbits = 7;
         lbase = 11;
         break;
      default:
         /* values 0-15 represent the actual code lengths */
         lengths[num++] = sym;
         /* continue the for loop */
         continue;
      }

      /* special code length 16-18 are handled here */
      length = tinf_read_bits(d, lbits, lbase);
      if (num + length > hlimit) return TINF_DATA_ERROR;
      for (; length; --length)
      {
         lengths[num++] = fill_value;
      }
   }

   #if UZLIB_CONF_DEBUG_LOG >= 2
   printf("lit code lengths (%d):", hlit);
   UZLIB_DUMP_ARRAY("", lengths, hlit);
   printf("dist code lengths (%d):", hdist);
   UZLIB_DUMP_ARRAY("", lengths + hlit, hdist);
   #endif

   #if UZLIB_CONF_PARANOID_CHECKS
   /* Check that there's "end of block" symbol */
   if (lengths[256] == 0) {
      return TINF_DATA_ERROR;
   }
   #endif

   /* the tree's header ran past the end of the input */
   if (TINF_CUT_SHORT(d)) return TINF_DATA_ERROR;

   /* build dynamic trees */
   tinf_build_tree(lt, lengths, hlit);
   tinf_build_tree(dt, lengths + hlit, hdist);
   if (d->fast_buf) {
      d->lfast = tinf_build_fast(lengths, hlit, d->fast_buf);
      d->dfast = tinf_build_fast(lengths + hlit, hdist, d->fast_buf + (1u << TINF_FAST_BITS));
   }

   return TINF_OK;
}

/* ----------------------------- *
 * -- block inflate functions -- *
 * ----------------------------- */

/* given a stream and two trees, inflate next chunk of output (a byte or more) */
static int tinf_inflate_block_data(TINF_DATA *d, TINF_TREE *lt, TINF_TREE *dt)
{
    if (d->curlen == 0) {
        unsigned int offs;
        int dist;
        int sym = tinf_decode_symbol(d, lt, d->lfast);
        //printf("huff sym: %02x\n", sym);

        /* Local change: the code took bits past the end of the input (d->eof says only that the look-ahead reached
           it, see tinf_refill) */
        if (TINF_CUT_SHORT(d)) {
            return TINF_DATA_ERROR;
        }

        /* no code of an incomplete tree: tinf_decode_symbol's error, not a literal */
        if (sym < 0) {
            return sym;
        }

        /* literal bytes. Local change: decoded here while there is room for them, not one per call through
           uzlib_uncompress()'s dispatch, which most of a text's output is */
        while (sym < 256) {
            TINF_PUT(d, sym);
            if (d->dest >= d->dest_limit) {
                return TINF_OK;
            }
            sym = tinf_decode_symbol(d, lt, d->lfast);
            if (TINF_CUT_SHORT(d)) {
                return TINF_DATA_ERROR;
            }
            if (sym < 0) {
                return sym;
            }
        }

        /* end of block */
        if (sym == 256) {
            return TINF_DONE;
        }

        /* substring from sliding dictionary */
        sym -= 257;
        if (sym >= 29) {
            return TINF_DATA_ERROR;
        }

        /* possibly get more bits from length code */
        d->curlen = tinf_read_bits(d, length_bits[sym], length_base[sym]);

        dist = tinf_decode_symbol(d, dt, d->dfast);
        /* a negative dist is tinf_decode_symbol's error; as an index it read before dist_bits/dist_base */
        if (dist < 0 || dist >= 30) {
            return TINF_DATA_ERROR;
        }

        /* possibly get more bits from distance code */
        offs = tinf_read_bits(d, dist_bits[dist], dist_base[dist]);

        /* Local change: a back-reference whose length, distance or extra bits ran past the end of the input is not
           copied (uzlib copied it from zero bits and failed at the next symbol) */
        if (TINF_CUT_SHORT(d)) {
            d->curlen = 0;
            return TINF_DATA_ERROR;
        }

        /* calculate and validate actual LZ offset to use */
        if (d->dict_ring) {
            if (offs > d->dict_size) {
                return TINF_DICT_ERROR;
            }
            /* Note: unlike full-dest-in-memory case below, we don't
               try to catch offset which points to not yet filled
               part of the dictionary here. Doing so would require
               keeping another variable to track "filled in" size
               of the dictionary. Appearance of such an offset cannot
               lead to accessing memory outside of the dictionary
               buffer, and clients which don't want to leak unrelated
               information, should explicitly initialize dictionary
               buffer passed to uzlib. */

            d->lzOff = d->dict_idx - offs;
            if (d->lzOff < 0) {
                d->lzOff += d->dict_size;
            }
        } else {
            /* catch trying to point before the start of dest buffer */
            if (offs > (unsigned)(d->dest - d->destStart)) {
                return TINF_DATA_ERROR;
            }
            d->lzOff = -offs;
        }
    }

    /* copy next byte(s) from dict substring */
    if (d->dict_ring) {
        /* Copy the whole run that fits in the current dest window in one go,
           instead of re-entering uzlib_uncompress()'s per-byte dispatch loop
           (block-type switch + curlen test) for every output byte. The bulk of
           PNG output is back-references, so this is the hot path.

           Stays byte-wise on purpose: a memcpy() would be wrong here because
           (a) source and dest overlap when lzOff trails dict_idx by less than
           curlen (RLE-style fills, e.g. distance 1), and (b) lzOff and dict_idx
           wrap around the ring independently. Bounding by dest_limit preserves
           the original cross-read() streaming behaviour (curlen carries over). */
        unsigned int run = d->curlen;
        const unsigned int dest_space = (unsigned int)(d->dest_limit - d->dest);
        if (run > dest_space) {
            run = dest_space;
        }
        d->curlen -= run;
        while (run--) {
            const unsigned char c = d->dict_ring[d->lzOff];
            *d->dest++ = c;
            d->dict_ring[d->dict_idx++] = c;
            if (d->dict_idx == d->dict_size) {
                d->dict_idx = 0;
            }
            if ((unsigned)++d->lzOff == d->dict_size) {
                d->lzOff = 0;
            }
        }
        return TINF_OK;
    }

    #if UZLIB_CONF_USE_MEMCPY
    /* copy as much as possible, in one memcpy() call */
    unsigned int to_copy = d->curlen, dest_len = d->dest_limit - d->dest;
    if (to_copy > dest_len) {
        to_copy = dest_len;
    }
    /* memcpy() requires non-overlapping ranges, and LZ77 run-fills (e.g.
       distance 1) rely on byte propagation that memcpy() does not provide.
       The source sits offs == -lzOff bytes behind dest, so only the first
       offs bytes are safe to bulk-copy; the rest of the run is finished on
       the next call(s), by which point those bytes have been materialised. */
    const unsigned int dist = (unsigned int)(-d->lzOff);
    if (to_copy > dist) {
        to_copy = dist;
    }
    memcpy(d->dest, d->dest + d->lzOff, to_copy);
    d->dest += to_copy;
    d->curlen -= to_copy;
    return TINF_OK;
    #else
    d->dest[0] = d->dest[d->lzOff];
    d->dest++;
    #endif
    d->curlen--;
    return TINF_OK;
}

/* inflate next byte from uncompressed block of data */
static int tinf_inflate_uncompressed_block(TINF_DATA *d)
{
    if (d->curlen == 0) {
        unsigned int length, invlength;

        /* Local change: the block starts at a byte boundary, and whole bytes the bit buffer read ahead are its own
           (see tinf_refill): the rest of the current byte is dropped, LEN and NLEN come out of the buffer */
        tinf_bits(d, d->bitcount & 7);
        /* get length */
        length = tinf_bits(d, 16);
        /* get one's complement of length */
        invlength = tinf_bits(d, 16);
        /* check length */
        if (TINF_CUT_SHORT(d) || length != (~invlength & 0x0000ffff)) return TINF_DATA_ERROR;

        /* increment length to properly return TINF_DONE below, without
           producing data at the same time */
        d->curlen = length + 1;
    }

    if (--d->curlen == 0) {
        return TINF_DONE;
    }

    const int c = tinf_aligned_byte(d);
    /* The input ended inside the block (a stream cut short, or a read that failed): its rest is
       missing, not zeros. Local change: uzlib wrote zeros up to the block's stated length, so a
       failed read in an archive's last stored block passed as a whole entry of the right size. */
    if (c < 0) return TINF_DATA_ERROR;
    TINF_PUT(d, (unsigned char)c);
    return TINF_OK;
}

/* ---------------------- *
 * -- public functions -- *
 * ---------------------- */

/* initialize global (static) data */
void uzlib_init(void)
{
#ifdef RUNTIME_BITS_TABLES
   /* build extra bits and base tables */
   tinf_build_bits_base(length_bits, length_base, 4, 3);
   tinf_build_bits_base(dist_bits, dist_base, 2, 1);

   /* fix a special case */
   length_bits[28] = 0;
   length_base[28] = 258;
#endif
}

/* initialize decompression structure */
void uzlib_uncompress_init(TINF_DATA *d, void *dict, unsigned int dictLen)
{
   d->eof = 0;
   d->tag = 0;
   d->bitcount = 0;
   d->padbits = 0;
   /* fast_buf is the caller's, set before or after this; the tables in it belong to no tree yet */
   d->lfast = 0;
   d->dfast = 0;
   d->bfinal = 0;
   d->btype = -1;
   d->dict_size = dictLen;
   d->dict_ring = dict;
   d->dict_idx = 0;
   d->curlen = 0;
}

/* inflate next output bytes from compressed stream */
int uzlib_uncompress(TINF_DATA *d)
{
    do {
        int res;

        /* start a new block */
        if (d->btype == -1) {
            int old_btype;
next_blk:
            old_btype = d->btype;
            /* read final block flag */
            d->bfinal = tinf_getbit(d);
            /* read block type (2 bits) */
            d->btype = tinf_read_bits(d, 2, 0);
            /* Local change: a block header past the end of the input (see tinf_refill) */
            if (TINF_CUT_SHORT(d)) {
                return TINF_DATA_ERROR;
            }

            #if UZLIB_CONF_DEBUG_LOG >= 1
            printf("Started new block: type=%d final=%d\n", d->btype, d->bfinal);
            #endif

            if (d->btype == 1 && old_btype != 1) {
                /* build fixed huffman trees */
                tinf_build_fixed_trees(&d->ltree, &d->dtree);
                d->lfast = d->dfast = 0;
                if (d->fast_buf) {
                    unsigned char lengths[288];
                    int i;
                    for (i = 0; i < 144; ++i) lengths[i] = 8;
                    for (; i < 256; ++i) lengths[i] = 9;
                    for (; i < 280; ++i) lengths[i] = 7;
                    for (; i < 288; ++i) lengths[i] = 8;
                    d->lfast = tinf_build_fast(lengths, 288, d->fast_buf);
                    for (i = 0; i < 32; ++i) lengths[i] = 5;
                    d->dfast = tinf_build_fast(lengths, 32, d->fast_buf + (1u << TINF_FAST_BITS));
                }
            } else if (d->btype == 2) {
                /* decode trees from stream; the code length tree is built over ltree */
                d->lfast = d->dfast = 0;
                res = tinf_decode_trees(d, &d->ltree, &d->dtree);
                if (res != TINF_OK) {
                    return res;
                }
            }
        }

        /* process current block */
        switch (d->btype)
        {
        case 0:
            /* decompress uncompressed block */
            res = tinf_inflate_uncompressed_block(d);
            break;
        case 1:
        case 2:
            /* decompress block with fixed/dynamic huffman trees */
            /* trees were decoded previously, so it's the same routine for both */
            res = tinf_inflate_block_data(d, &d->ltree, &d->dtree);
            break;
        default:
            return TINF_DATA_ERROR;
        }

        if (res == TINF_DONE && !d->bfinal) {
            /* the block has ended (without producing more data), but we
               can't return without data, so start procesing next block */
            goto next_blk;
        }

        if (res != TINF_OK) {
            return res;
        }

    } while (d->dest < d->dest_limit);

    return TINF_OK;
}

/* inflate next output bytes from compressed stream, updating
   checksum, and at the end of stream, verify it */
int uzlib_uncompress_chksum(TINF_DATA *d)
{
    int res;
    unsigned char *data = d->dest;

    res = uzlib_uncompress(d);

    if (res < 0) return res;

    switch (d->checksum_type) {

    case TINF_CHKSUM_ADLER:
        d->checksum = uzlib_adler32(data, d->dest - data, d->checksum);
        break;

    case TINF_CHKSUM_CRC:
        d->checksum = uzlib_crc32(data, d->dest - data, d->checksum);
        break;
    }

    if (res == TINF_DONE) {
        unsigned int val;

        switch (d->checksum_type) {

        case TINF_CHKSUM_ADLER:
            val = tinf_get_be_uint32(d);
            if (d->checksum != val) {
                return TINF_CHKSUM_ERROR;
            }
            break;

        case TINF_CHKSUM_CRC:
            val = tinf_get_le_uint32(d);
            if (~d->checksum != val) {
                return TINF_CHKSUM_ERROR;
            }
            // Uncompressed size. TODO: Check
            val = tinf_get_le_uint32(d);
            break;
        }
    }

    return res;
}
