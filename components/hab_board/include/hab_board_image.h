// The board ID inside every firmware image, so an update meant for another board can be refused
// before it runs (hab_updates checks it, for uploads and for GitHub releases).
//
// The block sits at a fixed offset, right after ESP-IDF's app description: ESP-IDF's linker
// scripts keep the .rodata_custom_desc section second in the image for this. hab_board puts
// one in every image that links it; hab_updates links it.
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HAB_IMAGE_DESC_MAGIC 0x44424148u  // "HABD" in the image's bytes
// sizeof(esp_image_header_t) + sizeof(esp_image_segment_header_t) + sizeof(esp_app_desc_t);
// hab_updates checks this at compile time.
#define HAB_IMAGE_DESC_OFFSET 0x120

typedef struct {
    uint32_t magic;        // HAB_IMAGE_DESC_MAGIC
    char board_id[32];     // CONFIG_HAB_BOARD_ID, e.g. "waveshare_s3_lcd_2_1"; "none" with no board
    uint32_t reserved[7];  // zero; room for more without moving anything
} hab_image_desc_t;

// This firmware's own block.
extern const hab_image_desc_t hab_image_desc;

#ifdef __cplusplus
}
#endif
