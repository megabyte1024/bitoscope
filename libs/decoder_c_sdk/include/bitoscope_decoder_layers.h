/*
 * SPDX-License-Identifier: MIT
 */

#ifndef BITOSCOPE_DECODER_LAYERS_H
#define BITOSCOPE_DECODER_LAYERS_H

#include <stdint.h>

#include "bitoscope_decoder.h"

#ifdef __cplusplus
extern "C" {
#endif

uint64_t bitoscope_settle_due(const bitoscope_annotations* out);

uint64_t bitoscope_progress_step(const bitoscope_annotations* out);

void bitoscope_ask_oldest_open(bitoscope_annotations* out, uint64_t (*ask)(void* user, uint64_t reached), void* user);

int bitoscope_is_telling(const bitoscope_decode_input* in);

void bitoscope_reached(bitoscope_decode_input* in, uint64_t sample);

int bitoscope_would_wait(const bitoscope_decode_input* in, uint64_t sample);

#ifdef __cplusplus
}
#endif

#endif
