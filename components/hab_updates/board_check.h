// Shared by hab_ota.c (uploads) and hab_updates.c (GitHub releases).
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "esp_partition.h"

// Reads the board ID block (hab_board_image.h) of the image written to `part` and says whether
// it may run here: yes if the IDs match, or either side has no board ID ("none", or firmware
// from before board IDs). `board_id` gets the image's ID, "" if it has none.
bool hab_updates_board_ok(const esp_partition_t *part, char *board_id, size_t len);
