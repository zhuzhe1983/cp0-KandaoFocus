#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace kfocus {

// Decode JPEG bytes using libjpeg (with fast DCT downscaling) into an aspect-preserving
// RGB565 buffer fitting inside [max_w x max_h].
bool decode_jpeg_to_rgb565(const uint8_t *jpeg_data,
                           size_t jpeg_len,
                           uint32_t max_w,
                           uint32_t max_h,
                           std::vector<uint8_t> &out_rgb565,
                           uint32_t &out_w,
                           uint32_t &out_h);

// Convert packed YUYV (4:2:2) frame to aspect-preserving RGB565 fitting [max_w x max_h].
bool convert_yuyv_to_rgb565(const uint8_t *yuyv,
                            uint32_t src_w,
                            uint32_t src_h,
                            uint32_t max_w,
                            uint32_t max_h,
                            std::vector<uint8_t> &out_rgb565,
                            uint32_t &out_w,
                            uint32_t &out_h);

// Write an uncompressed valid RGB24 PNG file (used for deterministic 320x170 screenshots).
bool write_rgb24_png(const std::string &path, const uint8_t *rgb, uint32_t w, uint32_t h);

}  // namespace kfocus
