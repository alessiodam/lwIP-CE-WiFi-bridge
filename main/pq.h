#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

bool pq_mlkem_decaps(unsigned set, const uint8_t *seed, const uint8_t *ct, uint8_t *ss);
bool pq_mldsa44_verify(const uint8_t *pk, const uint8_t *sig, const uint8_t *msg, size_t msg_len);
