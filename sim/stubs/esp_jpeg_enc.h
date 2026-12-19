#pragma once
#include <cstdint>
typedef enum { JPEG_ERR_OK = 0, JPEG_ERR_FAIL = -1 } jpeg_error_t;
typedef enum { JPEG_PIXEL_FORMAT_RGB565_LE = 0 } jpeg_pixel_format_t;
typedef enum { JPEG_SUBSAMPLE_420 = 0 } jpeg_subsampling_t;
typedef enum { JPEG_ROTATE_0D = 0 } jpeg_rotate_t;
typedef void *jpeg_enc_handle_t;
typedef struct {
    int width, height;
    jpeg_pixel_format_t src_type;
    jpeg_subsampling_t subsampling;
    uint8_t quality;
    jpeg_rotate_t rotate;
    bool task_enable;
} jpeg_enc_config_t;
#define DEFAULT_JPEG_ENC_CONFIG() {320, 240, JPEG_PIXEL_FORMAT_RGB565_LE, JPEG_SUBSAMPLE_420, 75, JPEG_ROTATE_0D, false}
static inline jpeg_error_t jpeg_enc_open(jpeg_enc_config_t *, jpeg_enc_handle_t *) { return JPEG_ERR_FAIL; }
static inline jpeg_error_t jpeg_enc_process(jpeg_enc_handle_t, const uint8_t *, int, uint8_t *, int, int *) { return JPEG_ERR_FAIL; }
static inline jpeg_error_t jpeg_enc_close(jpeg_enc_handle_t) { return JPEG_ERR_OK; }
