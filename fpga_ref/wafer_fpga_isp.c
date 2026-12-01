#include "wafer_fpga_isp.h"

#include <math.h>
#include <string.h>

/* ============================================================================
 * 内部辅助函数 (纯定点运算与边界保护)
 * ============================================================================ */

/**
 * @brief 判断整数是否为 2 的正整数次幂 (用于约束 Ring Buffer 深度，便于硬件掩码寻址)
 */
static bool is_power_of_two(int val) {
    return (val > 0) && ((val & (val - 1)) == 0);
}

/**
 * @brief Q8 定点数向下取整除以 256 (等价于硬件补码算术右移 8 位 >>> 8)
 * @param q8_val  带符号 Q8 定点坐标
 * @return 向下取整后的整数坐标 floor(q8_val / 256.0)
 */
static int32_t floor_div_256(int32_t q8_val) {
    if (q8_val >= 0) {
        return q8_val >> 8;
    }

    /* 负数向负无穷取整，确保后续小数权重 wx = q8_val - (x0 << 8) 严格落在 [0, 255] */
    return -(((-q8_val) + 255) >> 8);
}

/**
 * @brief 从环形行缓存中安全读取一个邻域像素，内置边界越界保护
 * @param lb           环形行缓存控制块
 * @param x            源图整数 X 坐标
 * @param y            源图整数 Y 坐标
 * @param height       整帧图像高度
 * @param border_mode  越界填充模式 (0: 纯黑填充, 1: 复制边缘)
 * @return 读取或填充后的 8-bit 像素值
 */
static uint8_t sample_linebuf_pixel(
    const WaferFpgaLineBuffer* lb,
    int32_t x,
    int32_t y,
    int height,
    uint8_t border_mode
) {
    int32_t clamped_x = x;
    int32_t clamped_y = y;
    uint32_t slot_row = 0U;
    size_t offset = 0U;

    if (border_mode == WAFER_FPGA_BORDER_CONSTANT_BLACK) {
        if ((x < 0) || (x >= lb->width) || (y < 0) || (y >= height)) {
            return 0U;
        }
    } else {
        if (clamped_x < 0) {
            clamped_x = 0;
        } else if (clamped_x >= lb->width) {
            clamped_x = lb->width - 1;
        }

        if (clamped_y < 0) {
            clamped_y = 0;
        } else if (clamped_y >= height) {
            clamped_y = height - 1;
        }
    }

    /* 硬件中直接用行号低位与 (depth - 1) 按位与得到 BRAM 行槽位索引，无需除法取模 */
    slot_row = ((uint32_t)clamped_y) & lb->depth_mask;
    offset = ((size_t)slot_row * (size_t)lb->width) + (size_t)clamped_x;
    return lb->mem[offset];
}

/* ============================================================================
 * 1. 离线参数量化接口实现
 * ============================================================================ */

int wafer_fpga_quantize_ffc_gain(
    const float* gain_float,
    uint16_t* gain_q14,
    size_t pixel_count
) {
    size_t i = 0U;

    if ((gain_float == NULL) || (gain_q14 == NULL) || (pixel_count == 0U)) {
        return WAFER_FPGA_ERR_INVALID_PARAM;
    }

    for (i = 0U; i < pixel_count; ++i) {
        double g = (double)gain_float[i];
        long q_val = 0L;

        if (!isfinite(g) || (g <= 0.0)) {
            gain_q14[i] = 0U;
            continue;
        }

        if (g > (double)WAFER_FPGA_FFC_MAX_GAIN_FLOAT) {
            g = (double)WAFER_FPGA_FFC_MAX_GAIN_FLOAT;
        }

        /* 乘以 2^14 (16384) 并四舍五入，饱和钳位到 16-bit 无符号上限 65535 */
        q_val = lround(g * (double)WAFER_FPGA_FFC_SCALE);
        if (q_val < 0L) {
            q_val = 0L;
        } else if (q_val > 65535L) {
            q_val = 65535L;
        }

        gain_q14[i] = (uint16_t)q_val;
    }

    return WAFER_FPGA_OK;
}

int wafer_fpga_build_distortion_remap_table(
    int width,
    int height,
    const double coeff_x[WAFER_FPGA_POLY_COEFF_COUNT],
    const double coeff_y[WAFER_FPGA_POLY_COEFF_COUNT],
    WaferFpgaRemapOffset* out_remap_table,
    WaferFpgaRemapStats* out_stats
) {
    int row = 0;
    int col = 0;
    double scale_x = 0.0;
    double scale_y = 0.0;
    double max_dx = 0.0;
    double max_dy = 0.0;
    size_t overflow_cnt = 0U;

    if ((width <= 0) || (height <= 0) || (coeff_x == NULL) || (coeff_y == NULL) || (out_remap_table == NULL)) {
        return WAFER_FPGA_ERR_INVALID_PARAM;
    }

    for (col = 0; col < WAFER_FPGA_POLY_COEFF_COUNT; ++col) {
        if (!isfinite(coeff_x[col]) || !isfinite(coeff_y[col])) {
            return WAFER_FPGA_ERR_INVALID_PARAM;
        }
    }

    scale_x = (width > 1) ? (2.0 / (double)(width - 1)) : 0.0;
    scale_y = (height > 1) ? (2.0 / (double)(height - 1)) : 0.0;

    /* 严格复用 SDK Horner 霍纳法则行级提公因式，对齐 distortion_correction.cpp */
    for (row = 0; row < height; ++row) {
        const double v = (height > 1) ? ((double)row * scale_y - 1.0) : 0.0;

        /* X 方向多项式行级常数 */
        const double d0_x = coeff_x[0] + v * (coeff_x[2] + v * (coeff_x[5] + v * coeff_x[9]));
        const double d1_x = coeff_x[1] + v * (coeff_x[4] + v * coeff_x[8]);
        const double d2_x = coeff_x[3] + v * coeff_x[7];
        const double d3_x = coeff_x[6];

        /* Y 方向多项式行级常数 */
        const double d0_y = coeff_y[0] + v * (coeff_y[2] + v * (coeff_y[5] + v * coeff_y[9]));
        const double d1_y = coeff_y[1] + v * (coeff_y[4] + v * coeff_y[8]);
        const double d2_y = coeff_y[3] + v * coeff_y[7];
        const double d3_y = coeff_y[6];

        WaferFpgaRemapOffset* out_row = out_remap_table + ((size_t)row * (size_t)width);

        for (col = 0; col < width; ++col) {
            const double u = (width > 1) ? ((double)col * scale_x - 1.0) : 0.0;
            const double src_x = d0_x + u * (d1_x + u * (d2_x + u * d3_x));
            const double src_y = d0_y + u * (d1_y + u * (d2_y + u * d3_y));
            const double dx = src_x - (double)col;
            const double dy = src_y - (double)row;
            const double abs_dx = fabs(dx);
            const double abs_dy = fabs(dy);
            long q_dx = lround(dx * WAFER_FPGA_REMAP_SCALE);
            long q_dy = lround(dy * WAFER_FPGA_REMAP_SCALE);

            if (abs_dx > max_dx) {
                max_dx = abs_dx;
            }
            if (abs_dy > max_dy) {
                max_dy = abs_dy;
            }

            if (q_dx < WAFER_FPGA_REMAP_MIN_Q8) {
                q_dx = WAFER_FPGA_REMAP_MIN_Q8;
                overflow_cnt++;
            } else if (q_dx > WAFER_FPGA_REMAP_MAX_Q8) {
                q_dx = WAFER_FPGA_REMAP_MAX_Q8;
                overflow_cnt++;
            }

            if (q_dy < WAFER_FPGA_REMAP_MIN_Q8) {
                q_dy = WAFER_FPGA_REMAP_MIN_Q8;
                overflow_cnt++;
            } else if (q_dy > WAFER_FPGA_REMAP_MAX_Q8) {
                q_dy = WAFER_FPGA_REMAP_MAX_Q8;
                overflow_cnt++;
            }

            out_row[col].dx_q8 = (int16_t)q_dx;
            out_row[col].dy_q8 = (int16_t)q_dy;
        }
    }

    if (out_stats != NULL) {
        int margin = (int)ceil(max_dy) + 1;
        int min_depth = 2 * margin + 2;
        int rec_depth = 4;

        while (rec_depth < min_depth) {
            rec_depth <<= 1;
        }

        out_stats->max_abs_dx_px = max_dx;
        out_stats->max_abs_dy_px = max_dy;
        out_stats->required_margin_lines = margin;
        out_stats->recommended_ring_depth = rec_depth;
        out_stats->overflow_count = overflow_cnt;
    }

    return WAFER_FPGA_OK;
}

/* ============================================================================
 * 2. FPGA 在线实时像素级核心模块实现
 * ============================================================================ */

uint8_t wafer_fpga_dark_sub_pixel(
    uint8_t in_pixel,
    uint8_t dark_pixel,
    bool bypass
) {
    int16_t diff = 0;

    if (bypass) {
        return in_pixel;
    }

    /* 硬件流水 Stage 1：9-bit 有符号减法与符号位下溢截断 */
    diff = (int16_t)in_pixel - (int16_t)dark_pixel;
    if (diff < 0) {
        return 0U;
    }

    return (uint8_t)diff;
}

uint8_t wafer_fpga_ffc_pixel(
    uint8_t in_pixel,
    uint16_t gain_q14,
    bool bypass
) {
    uint32_t prod = 0U;
    uint32_t scaled = 0U;

    if (bypass) {
        return in_pixel;
    }

    /* 硬件流水 Stage 1 (DSP48)：8-bit * 16-bit 无符号乘法，产生 24-bit 乘积 */
    prod = (uint32_t)in_pixel * (uint32_t)gain_q14;

    /* 硬件流水 Stage 2：加 2^13 (8192) 四舍五入并右移 14 位，检测高位饱和溢出 */
    scaled = (prod + WAFER_FPGA_FFC_ROUND_BIAS) >> WAFER_FPGA_FFC_FRAC_BITS;
    if (scaled > 255U) {
        return 255U;
    }

    return (uint8_t)scaled;
}

uint8_t wafer_fpga_lut_pixel(
    uint8_t in_pixel,
    const uint8_t lut_256[256],
    bool bypass
) {
    if (bypass || (lut_256 == NULL)) {
        return in_pixel;
    }

    /* 硬件流水 Stage 1：以 8-bit 灰度作为双口 BRAM 读地址，单周期查表输出 */
    return lut_256[in_pixel];
}

uint8_t wafer_fpga_radiometric_pixel(
    uint8_t in_pixel,
    uint8_t dark_pixel,
    uint16_t gain_q14,
    const uint8_t lut_256[256],
    uint32_t bypass_mask
) {
    const bool bypass_dark = (bypass_mask & WAFER_FPGA_BYPASS_DARK) != 0U;
    const bool bypass_ffc = (bypass_mask & WAFER_FPGA_BYPASS_FFC) != 0U;
    const bool bypass_lut = (bypass_mask & WAFER_FPGA_BYPASS_LUT) != 0U;

    /* 严格物理级联顺序：Dark(加性) -> FFC(乘性) -> LUT(光电响应非线性) */
    uint8_t p_dark = wafer_fpga_dark_sub_pixel(in_pixel, dark_pixel, bypass_dark);
    uint8_t p_ffc = wafer_fpga_ffc_pixel(p_dark, gain_q14, bypass_ffc);
    uint8_t p_lut = wafer_fpga_lut_pixel(p_ffc, lut_256, bypass_lut);

    return p_lut;
}

uint8_t wafer_fpga_bilinear_interp_q8(
    uint8_t p00,
    uint8_t p10,
    uint8_t p01,
    uint8_t p11,
    uint16_t wx_q8,
    uint16_t wy_q8
) {
    const uint32_t inv_wx = WAFER_FPGA_INTERP_WEIGHT_ONE - (uint32_t)wx_q8;
    const uint32_t inv_wy = WAFER_FPGA_INTERP_WEIGHT_ONE - (uint32_t)wy_q8;
    uint32_t s0 = 0U;
    uint32_t s1 = 0U;
    uint32_t t = 0U;
    uint32_t val = 0U;

    /* 硬件流水 Stage 1：水平方向双通道并行加权 (结果最大 255 * 256 < 65536，16-bit 无溢出) */
    s0 = ((uint32_t)p00 * inv_wx) + ((uint32_t)p10 * (uint32_t)wx_q8);
    s1 = ((uint32_t)p01 * inv_wx) + ((uint32_t)p11 * (uint32_t)wx_q8);

    /* 硬件流水 Stage 2：垂直方向加权汇总 (结果最大 255 * 65536 = 16,711,680 < 2^24) */
    t = (s0 * inv_wy) + (s1 * (uint32_t)wy_q8);

    /* 硬件流水 Stage 3：加半位偏置 32768 四舍五入并右移 16 位，保护性截断输出 */
    val = (t + WAFER_FPGA_INTERP_ROUND) >> WAFER_FPGA_INTERP_SHIFT;
    if (val > 255U) {
        return 255U;
    }

    return (uint8_t)val;
}

/* ============================================================================
 * 3. FPGA 实时行级环形缓存与全流水线接口实现
 * ============================================================================ */

int wafer_fpga_linebuf_init(
    WaferFpgaLineBuffer* lb,
    uint8_t* external_mem,
    int width,
    int depth
) {
    if ((lb == NULL) || (external_mem == NULL) || (width <= 0) || (depth < 4) || !is_power_of_two(depth)) {
        return WAFER_FPGA_ERR_INVALID_PARAM;
    }

    lb->mem = external_mem;
    lb->width = width;
    lb->depth = depth;
    lb->depth_mask = (uint32_t)(depth - 1);
    memset(lb->mem, 0, (size_t)width * (size_t)depth);

    return WAFER_FPGA_OK;
}

void wafer_fpga_linebuf_write_line(
    WaferFpgaLineBuffer* lb,
    int row_idx,
    const uint8_t* line_data
) {
    uint32_t slot_row = 0U;
    uint8_t* dst_slot = NULL;

    if ((lb == NULL) || (lb->mem == NULL) || (line_data == NULL) || (row_idx < 0)) {
        return;
    }

    slot_row = ((uint32_t)row_idx) & lb->depth_mask;
    dst_slot = lb->mem + ((size_t)slot_row * (size_t)lb->width);
    memcpy(dst_slot, line_data, (size_t)lb->width);
}

void wafer_fpga_distortion_process_line(
    const WaferFpgaLineBuffer* lb,
    int dst_y,
    int height,
    const WaferFpgaRemapOffset* remap_row,
    uint8_t border_mode,
    bool bypass,
    uint8_t* out_line
) {
    int dst_x = 0;

    if ((lb == NULL) || (lb->mem == NULL) || (out_line == NULL) || (dst_y < 0) || (dst_y >= height)) {
        return;
    }

    if (bypass || (remap_row == NULL)) {
        const uint32_t slot_row = ((uint32_t)dst_y) & lb->depth_mask;
        const uint8_t* src_slot = lb->mem + ((size_t)slot_row * (size_t)lb->width);
        memcpy(out_line, src_slot, (size_t)lb->width);
        return;
    }

    for (dst_x = 0; dst_x < lb->width; ++dst_x) {
        const int32_t src_x_q8 = (dst_x << 8) + (int32_t)remap_row[dst_x].dx_q8;
        const int32_t src_y_q8 = (dst_y << 8) + (int32_t)remap_row[dst_x].dy_q8;

        const int32_t x0 = floor_div_256(src_x_q8);
        const int32_t y0 = floor_div_256(src_y_q8);
        const uint16_t wx_q8 = (uint16_t)(src_x_q8 - (x0 << 8));
        const uint16_t wy_q8 = (uint16_t)(src_y_q8 - (y0 << 8));

        const uint8_t p00 = sample_linebuf_pixel(lb, x0, y0, height, border_mode);
        const uint8_t p10 = sample_linebuf_pixel(lb, x0 + 1, y0, height, border_mode);
        const uint8_t p01 = sample_linebuf_pixel(lb, x0, y0 + 1, height, border_mode);
        const uint8_t p11 = sample_linebuf_pixel(lb, x0 + 1, y0 + 1, height, border_mode);

        out_line[dst_x] = wafer_fpga_bilinear_interp_q8(p00, p10, p01, p11, wx_q8, wy_q8);
    }
}

int wafer_fpga_isp_process_frame_streaming(
    const WaferFpgaIspConfig* cfg,
    const uint8_t* raw_in,
    const uint8_t* dark_template,
    const uint16_t* gain_q14,
    const uint8_t lut_256[256],
    const WaferFpgaRemapOffset* remap_table,
    WaferFpgaLineBuffer* line_buf,
    uint8_t* out_frame
) {
    bool bypass_ffc = false;
    bool bypass_dist = false;
    int margin = 0;
    int effective_margin = 0;
    int in_y = 0;
    int dst_y = 0;
    int x = 0;

    if ((cfg == NULL) || (raw_in == NULL) || (out_frame == NULL)) {
        return WAFER_FPGA_ERR_INVALID_PARAM;
    }

    if ((cfg->width <= 0) || (cfg->height <= 0)) {
        return WAFER_FPGA_ERR_INVALID_PARAM;
    }

    bypass_ffc = (cfg->bypass_mask & WAFER_FPGA_BYPASS_FFC) != 0U;
    bypass_dist = (cfg->bypass_mask & WAFER_FPGA_BYPASS_DIST) != 0U;

    if (!bypass_ffc && (gain_q14 == NULL)) {
        return WAFER_FPGA_ERR_INVALID_PARAM;
    }

    /* 当畸变模块旁路时，仅需逐像素辐射校正直通写入输出帧，0 行缓存延迟 */
    if (bypass_dist) {
        for (in_y = 0; in_y < cfg->height; ++in_y) {
            const size_t row_off = (size_t)in_y * (size_t)cfg->width;
            for (x = 0; x < cfg->width; ++x) {
                const size_t idx = row_off + (size_t)x;
                const uint8_t d_val = (dark_template != NULL) ? dark_template[idx] : 0U;
                const uint16_t g_val = (gain_q14 != NULL) ? gain_q14[idx] : (uint16_t)WAFER_FPGA_FFC_SCALE;
                out_frame[idx] = wafer_fpga_radiometric_pixel(
                    raw_in[idx], d_val, g_val, lut_256, cfg->bypass_mask);
            }
        }
        return WAFER_FPGA_OK;
    }

    /* 畸变校正使能时的严格硬件约束检查：防止 Ring Buffer 写入覆盖尚未读取的窗口行 */
    margin = cfg->max_vertical_margin;
    if ((remap_table == NULL) || (line_buf == NULL) || (line_buf->mem == NULL) ||
        (line_buf->width != cfg->width) || (margin < 0) ||
        !is_power_of_two(line_buf->depth) || (line_buf->depth < (2 * margin + 2))) {
        return WAFER_FPGA_ERR_INVALID_PARAM;
    }

    effective_margin = (margin > cfg->height) ? cfg->height : margin;

    /* ========================================================================
     * 三段式流式状态机：Pre-fill (预热) -> Steady-State (稳态同步) -> Flush (排空)
     * ======================================================================== */

    /* 阶段 A：Pre-fill 预热期，连续输入前 margin 行经 Dark->FFC->LUT 写入环形行缓存 */
    for (in_y = 0; in_y < effective_margin; ++in_y) {
        const size_t row_off = (size_t)in_y * (size_t)cfg->width;
        const uint32_t slot_row = ((uint32_t)in_y) & line_buf->depth_mask;
        uint8_t* slot_ptr = line_buf->mem + ((size_t)slot_row * (size_t)cfg->width);

        for (x = 0; x < cfg->width; ++x) {
            const size_t idx = row_off + (size_t)x;
            const uint8_t d_val = (dark_template != NULL) ? dark_template[idx] : 0U;
            const uint16_t g_val = (gain_q14 != NULL) ? gain_q14[idx] : (uint16_t)WAFER_FPGA_FFC_SCALE;
            slot_ptr[x] = wafer_fpga_radiometric_pixel(
                raw_in[idx], d_val, g_val, lut_256, cfg->bypass_mask);
        }
    }

    /* 阶段 B：Steady-State 稳态流式期，写入第 in_y 行的同时，畸变引擎输出 dst_y = in_y - margin 行 */
    for (in_y = effective_margin; in_y < cfg->height; ++in_y) {
        const size_t row_off = (size_t)in_y * (size_t)cfg->width;
        const uint32_t slot_row = ((uint32_t)in_y) & line_buf->depth_mask;
        uint8_t* slot_ptr = line_buf->mem + ((size_t)slot_row * (size_t)cfg->width);

        for (x = 0; x < cfg->width; ++x) {
            const size_t idx = row_off + (size_t)x;
            const uint8_t d_val = (dark_template != NULL) ? dark_template[idx] : 0U;
            const uint16_t g_val = (gain_q14 != NULL) ? gain_q14[idx] : (uint16_t)WAFER_FPGA_FFC_SCALE;
            slot_ptr[x] = wafer_fpga_radiometric_pixel(
                raw_in[idx], d_val, g_val, lut_256, cfg->bypass_mask);
        }

        dst_y = in_y - effective_margin;
        wafer_fpga_distortion_process_line(
            line_buf,
            dst_y,
            cfg->height,
            remap_table + ((size_t)dst_y * (size_t)cfg->width),
            cfg->border_mode,
            false,
            out_frame + ((size_t)dst_y * (size_t)cfg->width)
        );
    }

    /* 阶段 C：Flush 帧尾排空期，无新输入行到来，将滞留在环形行缓存中的最后 margin 行全部输出 */
    for (dst_y = cfg->height - effective_margin; dst_y < cfg->height; ++dst_y) {
        wafer_fpga_distortion_process_line(
            line_buf,
            dst_y,
            cfg->height,
            remap_table + ((size_t)dst_y * (size_t)cfg->width),
            cfg->border_mode,
            false,
            out_frame + ((size_t)dst_y * (size_t)cfg->width)
        );
    }

    return WAFER_FPGA_OK;
}
