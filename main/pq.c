#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

#include "pq.h"

#define MLK_CONFIG_MULTILEVEL_BUILD
#define MLK_CONFIG_NAMESPACE_PREFIX mlk
#define MLK_CONFIG_NO_RANDOMIZED_API
#define MLK_CONFIG_NO_ENCAPS_API
#define MLK_CONFIG_CUSTOM_ALLOC_FREE
#define MLK_CUSTOM_ALLOC(v, T, N) T *(v) = (T *)aligned_alloc(MLK_DEFAULT_ALIGN, MLK_ALIGN_UP(sizeof(T) * (N)))
#define MLK_CUSTOM_FREE(v, T, N) free(v)
#define MLK_CONFIG_MULTILEVEL_WITH_SHARED
#define MLK_CONFIG_MONOBUILD_KEEP_SHARED_HEADERS
#define MLK_CONFIG_PARAMETER_SET 512
#include "mlkem_native.c"
#undef MLK_CONFIG_PARAMETER_SET
#undef MLK_CONFIG_MULTILEVEL_WITH_SHARED
#undef MLK_CONFIG_MONOBUILD_KEEP_SHARED_HEADERS
#define MLK_CONFIG_MULTILEVEL_NO_SHARED
#define MLK_CONFIG_PARAMETER_SET 768
#include "mlkem_native.c"

#define MLD_CONFIG_NAMESPACE_PREFIX mld44
#define MLD_CONFIG_PARAMETER_SET 44
#define MLD_CONFIG_NO_RANDOMIZED_API
#define MLD_CONFIG_NO_KEYPAIR_API
#define MLD_CONFIG_NO_SIGN_API
#define MLD_CONFIG_REDUCE_RAM
#define MLD_CONFIG_CUSTOM_ALLOC_FREE
#define MLD_CUSTOM_ALLOC(v, T, N) T *(v) = (T *)aligned_alloc(MLD_DEFAULT_ALIGN, MLD_ALIGN_UP(sizeof(T) * (N)))
#define MLD_CUSTOM_FREE(v, T, N) free(v)
#include "mldsa_native.c"

static void wipe(void *p, size_t n)
{
    volatile uint8_t *v = p;

    while (n--) {
        *v++ = 0;
    }
}

bool pq_mlkem_decaps(unsigned set, const uint8_t *seed, const uint8_t *ct, uint8_t *ss)
{
    uint8_t *pk = malloc(1184 + 2400);
    uint8_t *sk = pk + 1184;
    bool ok = false;

    if (pk == NULL) {
        return false;
    }
    if (set == 512) {
        ok = mlk512_keypair_derand(pk, sk, seed) == 0 && mlk512_dec(ss, ct, sk) == 0;
    } else if (set == 768) {
        ok = mlk768_keypair_derand(pk, sk, seed) == 0 && mlk768_dec(ss, ct, sk) == 0;
    }
    wipe(sk, 2400);
    free(pk);
    return ok;
}

bool pq_mldsa44_verify(const uint8_t *pk, const uint8_t *sig, const uint8_t *msg, size_t msg_len)
{
    return mld44_verify(sig, msg, msg_len, NULL, 0, pk) == 0;
}
