/*----------------------------------------------*/
/* TJpgDec System Configurations R0.03          */
/*----------------------------------------------*/
/*
 * CrossPoint configuration of ChaN's TJpgDec (vendored, see library.json).
 * Used as the baseline-JPEG decode engine (progressive renders a placeholder).
 * Modified from upstream here (config + the JD_FASTPATH macro below) and in tjpgd.c
 * (the JD_FASTPATH annotations on the hot decode functions, plus a BYTECLIP clamp
 * on the grayscale output path that fixes an upstream wrap-around bug — see the
 * note in mcu_output), a one-block MCU for every one-component frame, whatever sampling
 * factor it declares (jd_prepare's SOF0 case: upstream took a grayscale frame's factor as
 * its MCU size and refused any but 1x1, 2x2 and 2x1), and
 * jd_decomp_rows() -- jd_decomp in resumable slices, which
 * jd_decomp itself now calls -- in tjpgd.c/tjpgd.h (JDCURSOR); tjpgd.h is otherwise
 * verbatim.
 * Also CrossPoint's: the Huffman tables each component's scan selects (JDEC::hsel, set in
 * jd_prepare's SOS case and read by mcu_load) -- upstream took them from the component's position;
 * mcu_load's entropy decode through a BitReader held in locals for the whole MCU (with
 * JD_FASTDECODE 2; huffext/bitext remain for the other levels), no C blocks for a
 * one-component frame under gray output, and at 1/2 with gray output each Y block's 2x2
 * means computed straight from its coefficients (block_idct_half) instead of averaged
 * from the full IDCT; jd_prepare() wants SOI as the stream's first two bytes (upstream
 * searched the whole input for it); and a Huffman or quantiser table defined again is written
 * over the first (create_huffman_tbl, create_qt_tbl) where upstream took new blocks from the pool.
 */

#define JD_SZBUF 512
/* Specifies size of stream input buffer */

#define JD_FORMAT 2
/* Output pixel format. 2 = Grayscale (8-bit/pix) — matches the EIGHT_BIT_GRAYSCALE
/  pipeline (DirectPixelWriter/DirectCacheWriter/ditherers consume 8-bit gray). */

#define JD_USE_SCALE 1
/* Enable 1/1·1/2·1/4·1/8 output descaling (mapped from chooseJpegScale()). */

#define JD_TBLCLIP 1
/* Use table conversion for saturation arithmetic. A bit faster, +1 KB code. */

#define JD_FASTDECODE 2
/* Optimization level. 2 = + table-driven huffman decode (32-bit barrel shifter
/  plus a 1<<HUFF_BIT LUT per huffman table). The LUTs are carved from the caller's
/  work pool (~6 KB extra for a colour JPEG), so TJPG_WORK_POOL_SIZE is sized for it.
/  Worth it here: baseline decode is huffman-bound on the single-core C3 and the RAM
/  is available. (lovyan03's dual-core decomp_multitask is N/A — C3 is single-core.) */

/*----------------------------------------------*/
/* Hot-path placement (CrossPoint, ESP32-C3)    */
/*----------------------------------------------*/
/* On the C3 the per-MCU decode loop executes from flash through the instruction
/  cache. JD_FASTPATH_IRAM=1 links the functions marked JD_FASTPATH in tjpgd.c into
/  IRAM instead. It is off: on the X3 it took 2.8 KB of IRAM, which the C3 carves
/  from the heap (3 KB less heap from boot on), and saved about 1 % of JPEG decode
/  time (image decoder review 2026-11-30, H2). The knob stays for A/B runs, set as a
/  build flag; default 0 also keeps host builds (no esp_attr.h) clean. */
#ifndef JD_FASTPATH_IRAM
#define JD_FASTPATH_IRAM 0
#endif

#if JD_FASTPATH_IRAM
#include "esp_attr.h"
#define JD_FASTPATH IRAM_ATTR
#else
#define JD_FASTPATH
#endif
