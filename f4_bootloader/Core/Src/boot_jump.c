#include "main.h"
#include "stm32f4xx.h"
#include "boot_jump.h"
#include "app_image.h"

#include <stddef.h>
#include <string.h>

#define SRAM_START 0x20000000U
#define SRAM_END   0x20020000U

typedef void (*pFunction)(void);

enum {
    APP_VALID_OK = 0,
    APP_VALID_ERR_MAGIC = 1,
    APP_VALID_ERR_HEADER_VERSION = 2,
    APP_VALID_ERR_IMAGE_SIZE = 3,
    APP_VALID_ERR_MSP = 4,
    APP_VALID_ERR_RESET = 5,
    APP_VALID_ERR_HASH = 6
};

static int g_app_validation_error = APP_VALID_OK;

#if defined(__GNUC__)
#define SHA_OPT __attribute__((optimize("O2")))
#else
#define SHA_OPT
#endif

typedef struct {
    uint8_t data[64];
    uint32_t datalen;
    uint64_t bitlen;
    uint32_t state[8];
} sha256_ctx_t;

#define ROTRIGHT(a, b) (((a) >> (b)) | ((a) << (32U - (b))))
#define CH(x, y, z) (((x) & (y)) ^ (~(x) & (z)))
#define MAJ(x, y, z) (((x) & (y)) ^ ((x) & (z)) ^ ((y) & (z)))
#define EP0(x) (ROTRIGHT((x), 2) ^ ROTRIGHT((x), 13) ^ ROTRIGHT((x), 22))
#define EP1(x) (ROTRIGHT((x), 6) ^ ROTRIGHT((x), 11) ^ ROTRIGHT((x), 25))
#define SIG0(x) (ROTRIGHT((x), 7) ^ ROTRIGHT((x), 18) ^ ((x) >> 3))
#define SIG1(x) (ROTRIGHT((x), 17) ^ ROTRIGHT((x), 19) ^ ((x) >> 10))

static const uint32_t k_sha256[64] = {
    0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U, 0x3956c25bU, 0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U,
    0xd807aa98U, 0x12835b01U, 0x243185beU, 0x550c7dc3U, 0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U, 0xc19bf174U,
    0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU, 0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU,
    0x983e5152U, 0xa831c66dU, 0xb00327c8U, 0xbf597fc7U, 0xc6e00bf3U, 0xd5a79147U, 0x06ca6351U, 0x14292967U,
    0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU, 0x53380d13U, 0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
    0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U, 0xd192e819U, 0xd6990624U, 0xf40e3585U, 0x106aa070U,
    0x19a4c116U, 0x1e376c08U, 0x2748774cU, 0x34b0bcb5U, 0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU, 0x682e6ff3U,
    0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U, 0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U
};

static SHA_OPT void sha256_transform(sha256_ctx_t *ctx, const uint8_t data[])
{
    uint32_t a, b, c, d, e, f, g, h, i, j, t1, t2, m[64];

    for (i = 0U, j = 0U; i < 16U; ++i, j += 4U) {
        m[i] = ((uint32_t)data[j] << 24) |
               ((uint32_t)data[j + 1U] << 16) |
               ((uint32_t)data[j + 2U] << 8) |
               ((uint32_t)data[j + 3U]);
    }
    for (; i < 64U; ++i) {
        m[i] = SIG1(m[i - 2U]) + m[i - 7U] + SIG0(m[i - 15U]) + m[i - 16U];
    }

    a = ctx->state[0];
    b = ctx->state[1];
    c = ctx->state[2];
    d = ctx->state[3];
    e = ctx->state[4];
    f = ctx->state[5];
    g = ctx->state[6];
    h = ctx->state[7];

    for (i = 0U; i < 64U; ++i) {
        t1 = h + EP1(e) + CH(e, f, g) + k_sha256[i] + m[i];
        t2 = EP0(a) + MAJ(a, b, c);
        h = g;
        g = f;
        f = e;
        e = d + t1;
        d = c;
        c = b;
        b = a;
        a = t1 + t2;
    }

    ctx->state[0] += a;
    ctx->state[1] += b;
    ctx->state[2] += c;
    ctx->state[3] += d;
    ctx->state[4] += e;
    ctx->state[5] += f;
    ctx->state[6] += g;
    ctx->state[7] += h;
}

static SHA_OPT void sha256_init(sha256_ctx_t *ctx)
{
    ctx->datalen = 0U;
    ctx->bitlen = 0U;
    ctx->state[0] = 0x6a09e667U;
    ctx->state[1] = 0xbb67ae85U;
    ctx->state[2] = 0x3c6ef372U;
    ctx->state[3] = 0xa54ff53aU;
    ctx->state[4] = 0x510e527fU;
    ctx->state[5] = 0x9b05688cU;
    ctx->state[6] = 0x1f83d9abU;
    ctx->state[7] = 0x5be0cd19U;
}

static SHA_OPT void sha256_update(sha256_ctx_t *ctx, const uint8_t *data, uint32_t len)
{
    uint32_t i;

    for (i = 0U; i < len; ++i) {
        ctx->data[ctx->datalen] = data[i];
        ctx->datalen++;
        if (ctx->datalen == 64U) {
            sha256_transform(ctx, ctx->data);
            ctx->bitlen += 512U;
            ctx->datalen = 0U;
        }
    }
}

static SHA_OPT void sha256_final(sha256_ctx_t *ctx, uint8_t hash[32])
{
    uint32_t i = ctx->datalen;

    if (ctx->datalen < 56U) {
        ctx->data[i++] = 0x80U;
        while (i < 56U) {
            ctx->data[i++] = 0x00U;
        }
    } else {
        ctx->data[i++] = 0x80U;
        while (i < 64U) {
            ctx->data[i++] = 0x00U;
        }
        sha256_transform(ctx, ctx->data);
        memset(ctx->data, 0, 56U);
    }

    ctx->bitlen += (uint64_t)ctx->datalen * 8ULL;
    ctx->data[63] = (uint8_t)(ctx->bitlen);
    ctx->data[62] = (uint8_t)(ctx->bitlen >> 8);
    ctx->data[61] = (uint8_t)(ctx->bitlen >> 16);
    ctx->data[60] = (uint8_t)(ctx->bitlen >> 24);
    ctx->data[59] = (uint8_t)(ctx->bitlen >> 32);
    ctx->data[58] = (uint8_t)(ctx->bitlen >> 40);
    ctx->data[57] = (uint8_t)(ctx->bitlen >> 48);
    ctx->data[56] = (uint8_t)(ctx->bitlen >> 56);
    sha256_transform(ctx, ctx->data);

    for (i = 0U; i < 4U; ++i) {
        hash[i]      = (uint8_t)((ctx->state[0] >> (24U - (i * 8U))) & 0x000000ffU);
        hash[i + 4U] = (uint8_t)((ctx->state[1] >> (24U - (i * 8U))) & 0x000000ffU);
        hash[i + 8U] = (uint8_t)((ctx->state[2] >> (24U - (i * 8U))) & 0x000000ffU);
        hash[i + 12U] = (uint8_t)((ctx->state[3] >> (24U - (i * 8U))) & 0x000000ffU);
        hash[i + 16U] = (uint8_t)((ctx->state[4] >> (24U - (i * 8U))) & 0x000000ffU);
        hash[i + 20U] = (uint8_t)((ctx->state[5] >> (24U - (i * 8U))) & 0x000000ffU);
        hash[i + 24U] = (uint8_t)((ctx->state[6] >> (24U - (i * 8U))) & 0x000000ffU);
        hash[i + 28U] = (uint8_t)((ctx->state[7] >> (24U - (i * 8U))) & 0x000000ffU);
    }
}

static int app_hash_matches(const app_image_header_t *hdr)
{
    uint8_t computed_hash[APP_IMAGE_HASH_LEN];
    uint8_t zero_hash[APP_IMAGE_HASH_LEN] = {0};
    sha256_ctx_t ctx;

    uint32_t hash_region_start = APP_HEADER_OFFSET_BYTES + (uint32_t)offsetof(app_image_header_t, image_hash);
    uint32_t hash_region_end = hash_region_start + APP_IMAGE_HASH_LEN;
    uint32_t size = hdr->image_size_bytes;

    if (size < hash_region_end) {
        return 0;
    }

    sha256_init(&ctx);
    sha256_update(&ctx, (const uint8_t *)APP_BASE_ADDR, hash_region_start);
    sha256_update(&ctx, zero_hash, APP_IMAGE_HASH_LEN);
    sha256_update(&ctx, (const uint8_t *)(APP_BASE_ADDR + hash_region_end), size - hash_region_end);
    sha256_final(&ctx, computed_hash);

    return (memcmp(computed_hash, hdr->image_hash, APP_IMAGE_HASH_LEN) == 0) ? 1 : 0;
}

int app_validation_error(void)
{
    return g_app_validation_error;
}

int app_is_valid(void)
{
    const app_image_header_t *hdr = (const app_image_header_t *)APP_HEADER_ADDR;
    uint32_t msp = *(volatile uint32_t *)APP_BASE_ADDR;
    uint32_t reset = *(volatile uint32_t *)(APP_BASE_ADDR + 4U);

    g_app_validation_error = APP_VALID_OK;

    if (hdr->magic != APP_IMAGE_MAGIC) {
        g_app_validation_error = APP_VALID_ERR_MAGIC;
        return 0;
    }

    if (hdr->header_version != APP_HEADER_VERSION) {
        g_app_validation_error = APP_VALID_ERR_HEADER_VERSION;
        return 0;
    }

    if ((hdr->image_size_bytes < (APP_HEADER_OFFSET_BYTES + sizeof(app_image_header_t))) ||
        (hdr->image_size_bytes > APP_MAX_SIZE_BYTES)) {
        g_app_validation_error = APP_VALID_ERR_IMAGE_SIZE;
        return 0;
    }

    if ((msp < SRAM_START) || (msp > SRAM_END)) {
        g_app_validation_error = APP_VALID_ERR_MSP;
        return 0;
    }

    if (((reset & 0xFF000000U) != 0x08000000U) ||
        ((reset & 0x1U) == 0U) ||
        (reset < APP_BASE_ADDR) ||
        (reset >= (APP_BASE_ADDR + hdr->image_size_bytes))) {
        g_app_validation_error = APP_VALID_ERR_RESET;
        return 0;
    }

    if (!app_hash_matches(hdr)) {
        g_app_validation_error = APP_VALID_ERR_HASH;
        return 0;
    }

    return 1;
}

void jump_to_app(void)
{
    uint32_t app_msp   = *(volatile uint32_t *)APP_BASE_ADDR;
    uint32_t app_reset = *(volatile uint32_t *)(APP_BASE_ADDR + 4U);

    __disable_irq();

    HAL_RCC_DeInit();
    HAL_DeInit();

    SysTick->CTRL = 0;
    SysTick->LOAD = 0;
    SysTick->VAL  = 0;

    for (int i = 0; i < 8; i++) {
        NVIC->ICER[i] = 0xFFFFFFFFU;
        NVIC->ICPR[i] = 0xFFFFFFFFU;
    }

    SCB->VTOR = APP_BASE_ADDR;
    __DSB();
    __ISB();

    __set_MSP(app_msp);
    __set_CONTROL(0U);
    __set_BASEPRI(0U);
    __set_PRIMASK(0U);
    __set_FAULTMASK(0U);
    __DSB();
    __ISB();
    ((pFunction)app_reset)();

    while (1) {}
}
