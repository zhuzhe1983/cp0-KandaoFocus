#include "kf_image.h"

#include <algorithm>
#include <csetjmp>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <jpeglib.h>

namespace kfocus {
namespace {

inline uint16_t pack_rgb565(uint8_t r, uint8_t g, uint8_t b) {
    return static_cast<uint16_t>(((r & 0xF8u) << 8) | ((g & 0xFCu) << 3) | (b >> 3));
}

inline uint8_t clamp_u8(int v) {
    return static_cast<uint8_t>(v < 0 ? 0 : (v > 255 ? 255 : v));
}

struct JpegErrMgr {
    jpeg_error_mgr pub;
    jmp_buf setjmp_buffer;
};

void jpeg_error_exit_cb(j_common_ptr cinfo) {
    auto *myerr = reinterpret_cast<JpegErrMgr *>(cinfo->err);
    longjmp(myerr->setjmp_buffer, 1);
}

void jpeg_output_message_cb(j_common_ptr) {}

void compute_fit_size(uint32_t src_w, uint32_t src_h, uint32_t max_w, uint32_t max_h,
                      uint32_t &dst_w, uint32_t &dst_h) {
    if (src_w == 0 || src_h == 0 || max_w == 0 || max_h == 0) {
        dst_w = 0;
        dst_h = 0;
        return;
    }
    double sx = static_cast<double>(max_w) / static_cast<double>(src_w);
    double sy = static_cast<double>(max_h) / static_cast<double>(src_h);
    double scale = std::min(sx, sy);
    if (scale > 1.0) scale = 1.0;
    dst_w = std::max<uint32_t>(1, static_cast<uint32_t>(src_w * scale + 0.5));
    dst_h = std::max<uint32_t>(1, static_cast<uint32_t>(src_h * scale + 0.5));
    if (dst_w > max_w) dst_w = max_w;
    if (dst_h > max_h) dst_h = max_h;
}

uint32_t crc32_ieee(const uint8_t *data, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b) {
            crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
        }
    }
    return ~crc;
}

void put_be32(std::vector<uint8_t> &buf, uint32_t v) {
    buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    buf.push_back(static_cast<uint8_t>(v & 0xFFu));
}

void append_png_chunk(std::vector<uint8_t> &png, const char type[4], const uint8_t *data, size_t len) {
    put_be32(png, static_cast<uint32_t>(len));
    size_t start = png.size();
    png.insert(png.end(), type, type + 4);
    if (len > 0 && data) png.insert(png.end(), data, data + len);
    uint32_t crc = crc32_ieee(png.data() + start, 4 + len);
    put_be32(png, crc);
}

}  // namespace

bool decode_jpeg_to_rgb565(const uint8_t *jpeg_data,
                           size_t jpeg_len,
                           uint32_t max_w,
                           uint32_t max_h,
                           std::vector<uint8_t> &out_rgb565,
                           uint32_t &out_w,
                           uint32_t &out_h) {
    out_w = 0;
    out_h = 0;
    out_rgb565.clear();
    if (!jpeg_data || jpeg_len < 4 || jpeg_data[0] != 0xFF || jpeg_data[1] != 0xD8 ||
        max_w == 0 || max_h == 0) {
        return false;
    }

    jpeg_decompress_struct cinfo{};
    JpegErrMgr jerr{};
    cinfo.err = jpeg_std_error(&jerr.pub);
    jerr.pub.error_exit = jpeg_error_exit_cb;
    jerr.pub.output_message = jpeg_output_message_cb;

    if (setjmp(jerr.setjmp_buffer)) {
        jpeg_destroy_decompress(&cinfo);
        out_rgb565.clear();
        out_w = 0;
        out_h = 0;
        return false;
    }

    jpeg_create_decompress(&cinfo);
    jpeg_mem_src(&cinfo, jpeg_data, static_cast<unsigned long>(jpeg_len));
    if (jpeg_read_header(&cinfo, TRUE) != JPEG_HEADER_OK) {
        jpeg_destroy_decompress(&cinfo);
        return false;
    }

    cinfo.out_color_space = JCS_RGB;
    cinfo.dct_method = JDCT_FASTEST;
    cinfo.do_fancy_upsampling = FALSE;
    cinfo.do_block_smoothing = FALSE;

    // Pick fastest DCT downscale factor that still keeps >= target dimensions
    unsigned int denom = 1;
    if (cinfo.image_width >= max_w * 8 && cinfo.image_height >= max_h * 8) denom = 8;
    else if (cinfo.image_width >= max_w * 4 && cinfo.image_height >= max_h * 4) denom = 4;
    else if (cinfo.image_width >= max_w * 2 && cinfo.image_height >= max_h * 2) denom = 2;
    cinfo.scale_num = 1;
    cinfo.scale_denom = denom;

    jpeg_start_decompress(&cinfo);
    const uint32_t sw = cinfo.output_width;
    const uint32_t sh = cinfo.output_height;
    const uint32_t comps = static_cast<uint32_t>(cinfo.output_components);
    if (sw == 0 || sh == 0 || (comps != 3 && comps != 1)) {
        jpeg_destroy_decompress(&cinfo);
        return false;
    }

    uint32_t dw = 0, dh = 0;
    compute_fit_size(sw, sh, max_w, max_h, dw, dh);
    if (dw == 0 || dh == 0) {
        jpeg_destroy_decompress(&cinfo);
        return false;
    }

    std::vector<uint8_t> row_buf(static_cast<size_t>(sw) * comps);
    std::vector<uint32_t> x_map(dw);
    for (uint32_t x = 0; x < dw; ++x) {
        x_map[x] = std::min<uint32_t>(sw - 1, (x * sw) / dw);
    }

    out_rgb565.resize(static_cast<size_t>(dw) * dh * 2u);
    uint32_t next_dy = 0;
    uint32_t next_sy = 0;

    while (cinfo.output_scanline < sh) {
        JSAMPROW row_ptr = row_buf.data();
        uint32_t cur_sy = cinfo.output_scanline;
        jpeg_read_scanlines(&cinfo, &row_ptr, 1);

        while (next_dy < dh && next_sy == cur_sy) {
            uint8_t *dst_row = out_rgb565.data() + static_cast<size_t>(next_dy) * dw * 2u;
            if (comps == 3) {
                for (uint32_t x = 0; x < dw; ++x) {
                    const uint8_t *p = row_buf.data() + static_cast<size_t>(x_map[x]) * 3u;
                    uint16_t px = pack_rgb565(p[0], p[1], p[2]);
                    dst_row[x * 2u + 0] = static_cast<uint8_t>(px & 0xFFu);
                    dst_row[x * 2u + 1] = static_cast<uint8_t>((px >> 8) & 0xFFu);
                }
            } else {
                for (uint32_t x = 0; x < dw; ++x) {
                    uint8_t g = row_buf[x_map[x]];
                    uint16_t px = pack_rgb565(g, g, g);
                    dst_row[x * 2u + 0] = static_cast<uint8_t>(px & 0xFFu);
                    dst_row[x * 2u + 1] = static_cast<uint8_t>((px >> 8) & 0xFFu);
                }
            }
            next_dy++;
            next_sy = (next_dy < dh) ? std::min<uint32_t>(sh - 1, (next_dy * sh) / dh) : sh;
        }
    }

    jpeg_finish_decompress(&cinfo);
    jpeg_destroy_decompress(&cinfo);
    out_w = dw;
    out_h = dh;
    return true;
}

bool convert_yuyv_to_rgb565(const uint8_t *yuyv,
                            uint32_t src_w,
                            uint32_t src_h,
                            uint32_t max_w,
                            uint32_t max_h,
                            std::vector<uint8_t> &out_rgb565,
                            uint32_t &out_w,
                            uint32_t &out_h) {
    out_w = 0;
    out_h = 0;
    out_rgb565.clear();
    if (!yuyv || src_w < 2 || src_h < 2) return false;
    uint32_t dw = 0, dh = 0;
    compute_fit_size(src_w, src_h, max_w, max_h, dw, dh);
    if (dw == 0 || dh == 0) return false;

    out_rgb565.resize(static_cast<size_t>(dw) * dh * 2u);
    for (uint32_t dy = 0; dy < dh; ++dy) {
        uint32_t sy = std::min<uint32_t>(src_h - 1, (dy * src_h) / dh);
        const uint8_t *row = yuyv + static_cast<size_t>(sy) * src_w * 2u;
        uint8_t *dst = out_rgb565.data() + static_cast<size_t>(dy) * dw * 2u;
        for (uint32_t dx = 0; dx < dw; ++dx) {
            uint32_t sx = std::min<uint32_t>(src_w - 1, (dx * src_w) / dw);
            uint32_t pair = (sx & ~1u) * 2u;
            int y = (sx & 1u) ? row[pair + 2] : row[pair + 0];
            int u = static_cast<int>(row[pair + 1]) - 128;
            int v = static_cast<int>(row[pair + 3]) - 128;
            int c = y - 16;
            uint8_t r = clamp_u8((298 * c + 409 * v + 128) >> 8);
            uint8_t g = clamp_u8((298 * c - 100 * u - 208 * v + 128) >> 8);
            uint8_t b = clamp_u8((298 * c + 516 * u + 128) >> 8);
            uint16_t px = pack_rgb565(r, g, b);
            dst[dx * 2u + 0] = static_cast<uint8_t>(px & 0xFFu);
            dst[dx * 2u + 1] = static_cast<uint8_t>((px >> 8) & 0xFFu);
        }
    }
    out_w = dw;
    out_h = dh;
    return true;
}

bool write_rgb24_png(const std::string &path, const uint8_t *rgb, uint32_t w, uint32_t h) {
    if (!rgb || w == 0 || h == 0) return false;
    const size_t raw_row = 1u + static_cast<size_t>(w) * 3u;
    std::vector<uint8_t> raw;
    raw.reserve(raw_row * h);
    for (uint32_t y = 0; y < h; ++y) {
        raw.push_back(0);
        const uint8_t *row = rgb + static_cast<size_t>(y) * w * 3u;
        raw.insert(raw.end(), row, row + static_cast<size_t>(w) * 3u);
    }

    // Store in uncompressed zlib blocks (valid standard PNG without zlib dependency)
    std::vector<uint8_t> zbuf;
    zbuf.push_back(0x78);
    zbuf.push_back(0x01);
    size_t pos = 0;
    while (pos < raw.size()) {
        size_t chunk = std::min<size_t>(65535u, raw.size() - pos);
        bool final_blk = (pos + chunk == raw.size());
        zbuf.push_back(final_blk ? 0x01 : 0x00);
        uint16_t len = static_cast<uint16_t>(chunk);
        uint16_t nlen = static_cast<uint16_t>(~len);
        zbuf.push_back(static_cast<uint8_t>(len & 0xFFu));
        zbuf.push_back(static_cast<uint8_t>((len >> 8) & 0xFFu));
        zbuf.push_back(static_cast<uint8_t>(nlen & 0xFFu));
        zbuf.push_back(static_cast<uint8_t>((nlen >> 8) & 0xFFu));
        zbuf.insert(zbuf.end(), raw.begin() + static_cast<std::ptrdiff_t>(pos),
                    raw.begin() + static_cast<std::ptrdiff_t>(pos + chunk));
        pos += chunk;
    }
    uint32_t s1 = 1, s2 = 0;
    for (uint8_t b : raw) {
        s1 = (s1 + b) % 65521u;
        s2 = (s2 + s1) % 65521u;
    }
    put_be32(zbuf, (s2 << 16) | s1);

    std::vector<uint8_t> png = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    std::vector<uint8_t> ihdr;
    put_be32(ihdr, w);
    put_be32(ihdr, h);
    ihdr.push_back(8);  // bit depth
    ihdr.push_back(2);  // color type RGB
    ihdr.push_back(0);
    ihdr.push_back(0);
    ihdr.push_back(0);
    append_png_chunk(png, "IHDR", ihdr.data(), ihdr.size());
    append_png_chunk(png, "IDAT", zbuf.data(), zbuf.size());
    append_png_chunk(png, "IEND", nullptr, 0);

    std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
    if (!ofs.is_open()) return false;
    ofs.write(reinterpret_cast<const char *>(png.data()), static_cast<std::streamsize>(png.size()));
    return ofs.good();
}

}  // namespace kfocus
