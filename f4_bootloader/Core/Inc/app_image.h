#pragma once

#include <stdint.h>

#define APP_BASE_ADDR             0x08004000UL
#define APP_MAX_SIZE_BYTES        0x000FC000UL
#define APP_HEADER_OFFSET_BYTES   0x00000200UL
#define APP_HEADER_ADDR           (APP_BASE_ADDR + APP_HEADER_OFFSET_BYTES)

#define APP_IMAGE_MAGIC           0x41505031UL /* "APP1" */
#define APP_HEADER_VERSION        0x00000001UL

#define APP_IMAGE_HASH_LEN        32U
#define APP_IMAGE_SIGNATURE_LEN   64U

typedef struct __attribute__((packed)) {
  uint32_t magic;
  uint32_t header_version;
  uint32_t firmware_version;
  uint32_t image_size_bytes;
  uint8_t image_hash[APP_IMAGE_HASH_LEN];
  uint8_t signature[APP_IMAGE_SIGNATURE_LEN];
} app_image_header_t;
