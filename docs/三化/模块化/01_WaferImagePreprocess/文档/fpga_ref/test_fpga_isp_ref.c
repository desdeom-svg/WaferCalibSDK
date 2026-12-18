#include "wafer_fpga_isp.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* ============================================================================
 * 辅助工具函数 (计时、断言与浮点黄金参考模型)
 * ============================================================================ */

static double get_time_ms(void) {
    struct timespec ts;
    if (timespec_get(&ts, TIME_UTC) != 0) {
        return ((double)ts.tv_sec * 1000.0) + ((double)ts.tv_nsec / 1000000.0);
    }
    return ((double)clock() * 1000.0) / (double)CLOCKS_PER_SEC;
}

static int g_failed_checks = 0;

#define CHECK_ASSERT(cond, msg)                                                 \
    do {                                                                        \
        if (!(cond)) {                                                          \
            printf("  [FAIL] %s (Line %d)\n", (msg), __LINE__);                 \
            g_failed_checks++;                                                  \
        }                                                                       \
    } while (0)

/**
 * @brief 浮点软件黄金参考模型：用于与 FPGA 定点流水线进行逐像素误差比对
 */
static void reference_float_pipeline(
    int width,
    int height,
    const uint8_t* raw_in,
    const uint8_t* dark_tpl,
    const float* gain_float,
    const uint8_t lut_256[256],
    const double coeff_x[WAFER_FPGA_POLY_COEFF_COUNT],
    const double coeff_y[WAFER_FPGA_POLY_COEFF_COUNT],
    uint8_t* out_radiometric,
    uint8_t* out_final
) {
    int y = 0;
    int x = 0;
    const double scale_x = (width > 1) ? (2.0 / (double)(width - 1)) : 0.0;
    const double scale_y = (height > 1) ? (2.0 / (double)(height - 1)) : 0.0;

    /* 1. 浮点辐射校正阶段: Dark -> FFC -> LUT */
    for (y = 0; y < height; ++y) {
        const size_t row_off = (size_t)y * (size_t)width;
        for (x = 0; x < width; ++x) {
            const size_t idx = row_off + (size_t)x;
            float val = ((float)raw_in[idx] - (float)dark_tpl[idx]) * gain_float[idx];
            uint8_t ffc_u8 = 0U;

            if (val < 0.0f) {
                val = 0.0f;
            } else if (val > 255.0f) {
                val = 255.0f;
            }

            ffc_u8 = (uint8_t)(val + 0.5f);
            out_radiometric[idx] = lut_256[ffc_u8];
        }
    }

    /* 2. 浮点几何畸变校正阶段 (与 SDK evaluatePolynomial + 双线性插值对齐) */
    for (y = 0; y < height; ++y) {
        const double v = (height > 1) ? ((double)y * scale_y - 1.0) : 0.0;
        const size_t row_off = (size_t)y * (size_t)width;

        const double d0_x = coeff_x[0] + v * (coeff_x[2] + v * (coeff_x[5] + v * coeff_x[9]));
        const double d1_x = coeff_x[1] + v * (coeff_x[4] + v * coeff_x[8]);
        const double d2_x = coeff_x[3] + v * coeff_x[7];
        const double d3_x = coeff_x[6];

        const double d0_y = coeff_y[0] + v * (coeff_y[2] + v * (coeff_y[5] + v * coeff_y[9]));
        const double d1_y = coeff_y[1] + v * (coeff_y[4] + v * coeff_y[8]);
        const double d2_y = coeff_y[3] + v * coeff_y[7];
        const double d3_y = coeff_y[6];

        for (x = 0; x < width; ++x) {
            const double u = (width > 1) ? ((double)x * scale_x - 1.0) : 0.0;
            const double sx = d0_x + u * (d1_x + u * (d2_x + u * d3_x));
            const double sy = d0_y + u * (d1_y + u * (d2_y + u * d3_y));

            const int x0 = (int)floor(sx);
            const int y0 = (int)floor(sy);
            const double fx = sx - (double)x0;
            const double fy = sy - (double)y0;

            const uint8_t p00 = ((x0 >= 0) && (x0 < width) && (y0 >= 0) && (y0 < height))
                ? out_radiometric[(size_t)y0 * (size_t)width + (size_t)x0] : 0U;
            const uint8_t p10 = ((x0 + 1 >= 0) && (x0 + 1 < width) && (y0 >= 0) && (y0 < height))
                ? out_radiometric[(size_t)y0 * (size_t)width + (size_t)(x0 + 1)] : 0U;
            const uint8_t p01 = ((x0 >= 0) && (x0 < width) && (y0 + 1 >= 0) && (y0 + 1 < height))
                ? out_radiometric[(size_t)(y0 + 1) * (size_t)width + (size_t)x0] : 0U;
            const uint8_t p11 = ((x0 + 1 >= 0) && (x0 + 1 < width) && (y0 + 1 >= 0) && (y0 + 1 < height))
                ? out_radiometric[(size_t)(y0 + 1) * (size_t)width + (size_t)(x0 + 1)] : 0U;

            const double top = (1.0 - fx) * (double)p00 + fx * (double)p10;
            const double bot = (1.0 - fx) * (double)p01 + fx * (double)p11;
            const double val = (1.0 - fy) * top + fy * bot;
            long rounded = lround(val);

            if (rounded < 0L) {
                rounded = 0L;
            } else if (rounded > 255L) {
                rounded = 255L;
            }

            out_final[row_off + (size_t)x] = (uint8_t)rounded;
        }
    }
}

/**
 * @brief 定点整帧全图缓存参考实现：用于验证流式 Ring Line Buffer 0 误差 (Bit-Exact)
 */
static void reference_fixed_fullframe(
    const WaferFpgaIspConfig* cfg,
    const uint8_t* raw_in,
    const uint8_t* dark_tpl,
    const uint16_t* gain_q14,
    const uint8_t lut_256[256],
    const WaferFpgaRemapOffset* remap_table,
    uint8_t* full_radiometric_buf,
    uint8_t* out_final
) {
    const int w = cfg->width;
    const int h = cfg->height;
    int y = 0;
    int x = 0;

    for (y = 0; y < h; ++y) {
        const size_t row_off = (size_t)y * (size_t)w;
        for (x = 0; x < w; ++x) {
            const size_t idx = row_off + (size_t)x;
            full_radiometric_buf[idx] = wafer_fpga_radiometric_pixel(
                raw_in[idx], dark_tpl[idx], gain_q14[idx], lut_256, cfg->bypass_mask);
        }
    }

    if ((cfg->bypass_mask & WAFER_FPGA_BYPASS_DIST) != 0U) {
        memcpy(out_final, full_radiometric_buf, (size_t)w * (size_t)h);
        return;
    }

    /* 整帧模式下将 depth 设为直接可全图寻址的“全图缓存视图” */
    for (y = 0; y < h; ++y) {
        const size_t row_off = (size_t)y * (size_t)w;
        for (x = 0; x < w; ++x) {
            const WaferFpgaRemapOffset off = remap_table[row_off + (size_t)x];
            const int32_t sx_q8 = (x << 8) + (int32_t)off.dx_q8;
            const int32_t sy_q8 = (y << 8) + (int32_t)off.dy_q8;
            const int32_t x0 = (sx_q8 >= 0) ? (sx_q8 >> 8) : -(((-sx_q8) + 255) >> 8);
            const int32_t y0 = (sy_q8 >= 0) ? (sy_q8 >> 8) : -(((-sy_q8) + 255) >> 8);
            const uint16_t wx = (uint16_t)(sx_q8 - (x0 << 8));
            const uint16_t wy = (uint16_t)(sy_q8 - (y0 << 8));

            uint8_t p00 = 0U;
            uint8_t p10 = 0U;
            uint8_t p01 = 0U;
            uint8_t p11 = 0U;

            if (cfg->border_mode == WAFER_FPGA_BORDER_CONSTANT_BLACK) {
                p00 = ((x0 >= 0) && (x0 < w) && (y0 >= 0) && (y0 < h)) ? full_radiometric_buf[(size_t)y0 * (size_t)w + (size_t)x0] : 0U;
                p10 = ((x0 + 1 >= 0) && (x0 + 1 < w) && (y0 >= 0) && (y0 < h)) ? full_radiometric_buf[(size_t)y0 * (size_t)w + (size_t)(x0 + 1)] : 0U;
                p01 = ((x0 >= 0) && (x0 < w) && (y0 + 1 >= 0) && (y0 + 1 < h)) ? full_radiometric_buf[(size_t)(y0 + 1) * (size_t)w + (size_t)x0] : 0U;
                p11 = ((x0 + 1 >= 0) && (x0 + 1 < w) && (y0 + 1 >= 0) && (y0 + 1 < h)) ? full_radiometric_buf[(size_t)(y0 + 1) * (size_t)w + (size_t)(x0 + 1)] : 0U;
            } else {
                const int cx0 = (x0 < 0) ? 0 : ((x0 >= w) ? (w - 1) : x0);
                const int cx1 = (x0 + 1 < 0) ? 0 : ((x0 + 1 >= w) ? (w - 1) : (x0 + 1));
                const int cy0 = (y0 < 0) ? 0 : ((y0 >= h) ? (h - 1) : y0);
                const int cy1 = (y0 + 1 < 0) ? 0 : ((y0 + 1 >= h) ? (h - 1) : (y0 + 1));
                p00 = full_radiometric_buf[(size_t)cy0 * (size_t)w + (size_t)cx0];
                p10 = full_radiometric_buf[(size_t)cy0 * (size_t)w + (size_t)cx1];
                p01 = full_radiometric_buf[(size_t)cy1 * (size_t)w + (size_t)cx0];
                p11 = full_radiometric_buf[(size_t)cy1 * (size_t)w + (size_t)cx1];
            }

            out_final[row_off + (size_t)x] = wafer_fpga_bilinear_interp_q8(p00, p10, p01, p11, wx, wy);
        }
    }
}

/* ============================================================================
 * 测试项 1：逐模块单像素算子与 Bypass 单元测试
 * ============================================================================ */
static void run_unit_tests(void) {
    uint8_t lut[256];
    float f_gain[4] = {1.0f, 1.5f, 3.5f, 5.0f};
    uint16_t q_gain[4] = {0U};
    int i = 0;

    printf("[Test 1] 逐模块定点算子与 Bypass 单元测试...\n");

    for (i = 0; i < 256; ++i) {
        lut[i] = (uint8_t)(255 - i);
    }

    /* 1.1 暗场下溢与直通 */
    CHECK_ASSERT(wafer_fpga_dark_sub_pixel(10U, 25U, false) == 0U, "暗场负数下溢截断到 0");
    CHECK_ASSERT(wafer_fpga_dark_sub_pixel(100U, 25U, false) == 75U, "暗场正常相减");
    CHECK_ASSERT(wafer_fpga_dark_sub_pixel(10U, 25U, true) == 10U, "暗场 Bypass 直通");

    /* 1.2 平场量化、四舍五入与饱和保护 */
    CHECK_ASSERT(wafer_fpga_quantize_ffc_gain(f_gain, q_gain, 4U) == WAFER_FPGA_OK, "平场增益量化");
    CHECK_ASSERT(q_gain[0] == 16384U, "增益 1.0f 定点值应为 16384");
    CHECK_ASSERT(q_gain[1] == 24576U, "增益 1.5f 定点值应为 24576");
    CHECK_ASSERT(q_gain[2] == 57344U, "增益 3.5f 定点值应为 57344");
    CHECK_ASSERT(q_gain[3] == 65535U, "超高增益应饱和钳位至 65535");

    CHECK_ASSERT(wafer_fpga_ffc_pixel(100U, q_gain[0], false) == 100U, "平场 1.0x 无损");
    CHECK_ASSERT(wafer_fpga_ffc_pixel(17U, q_gain[1], false) == 26U, "平场 17 * 1.5 = 25.5 -> 26 舍入");
    CHECK_ASSERT(wafer_fpga_ffc_pixel(100U, q_gain[2], false) == 255U, "平场 350 -> 255 高位饱和");
    CHECK_ASSERT(wafer_fpga_ffc_pixel(100U, q_gain[2], true) == 100U, "平场 Bypass 直通");

    /* 1.3 LUT 查表与 Bypass */
    CHECK_ASSERT(wafer_fpga_lut_pixel(42U, lut, false) == 213U, "LUT 查表映射");
    CHECK_ASSERT(wafer_fpga_lut_pixel(42U, lut, true) == 42U, "LUT Bypass 直通");
    CHECK_ASSERT(wafer_fpga_lut_pixel(42U, NULL, false) == 42U, "LUT 空指针安全直通");

    /* 1.4 四邻域双线性插值定点验证 */
    CHECK_ASSERT(wafer_fpga_bilinear_interp_q8(10U, 20U, 30U, 40U, 128U, 128U) == 25U, "双线性中点插值");
    CHECK_ASSERT(wafer_fpga_bilinear_interp_q8(255U, 255U, 255U, 255U, 255U, 255U) == 255U, "双线性极大值不溢出");

    printf("  -> 单像素算子与 Bypass 校验完成 (累计失败项: %d)\n", g_failed_checks);
}

/* ============================================================================
 * 测试项 2 & 3：1024x1024 全流程浮点 vs 定点对照 + 流式 Ring Buffer Bit-Exact 检验
 * ============================================================================ */
static void run_pipeline_accuracy_and_streaming_tests(void) {
    const int width = 1024;
    const int height = 1024;
    const size_t pixels = (size_t)width * (size_t)height;

    uint8_t* raw = (uint8_t*)malloc(pixels);
    uint8_t* dark = (uint8_t*)malloc(pixels);
    float* gain_f = (float*)malloc(pixels * sizeof(float));
    uint16_t* gain_q14 = (uint16_t*)malloc(pixels * sizeof(uint16_t));
    uint8_t lut[256];
    WaferFpgaRemapOffset* remap_tbl = (WaferFpgaRemapOffset*)malloc(pixels * sizeof(WaferFpgaRemapOffset));

    uint8_t* float_rad = (uint8_t*)malloc(pixels);
    uint8_t* float_final = (uint8_t*)malloc(pixels);
    uint8_t* fixed_rad_tmp = (uint8_t*)malloc(pixels);
    uint8_t* fixed_fullframe_out = (uint8_t*)malloc(pixels);
    uint8_t* fixed_streaming_out = (uint8_t*)malloc(pixels);
    uint8_t* ring_mem = NULL;

    WaferFpgaRemapStats stats;
    WaferFpgaLineBuffer lb;
    WaferFpgaIspConfig cfg;
    double coeff_x[WAFER_FPGA_POLY_COEFF_COUNT] = {0};
    double coeff_y[WAFER_FPGA_POLY_COEFF_COUNT] = {0};
    int y = 0;
    int x = 0;
    size_t i = 0U;

    int max_err_rad = 0;
    size_t diff1_rad = 0U;
    int max_err_final = 0;
    size_t diff1_final = 0U;
    int max_err_stream_vs_full = 0;
    size_t diff_stream_vs_full = 0U;

    printf("\n[Test 2 & 3] 1024x1024 浮点 vs 定点精度对齐与流式 Ring Buffer 一致性验证...\n");

    CHECK_ASSERT(raw && dark && gain_f && gain_q14 && remap_tbl &&
                 float_rad && float_final && fixed_rad_tmp &&
                 fixed_fullframe_out && fixed_streaming_out, "测试缓冲区分配");

    /* 构造合成纹理图像、热噪暗场与渐晕平场 */
    for (y = 0; y < height; ++y) {
        const double ny = (2.0 * (double)y / (double)(height - 1)) - 1.0;
        for (x = 0; x < width; ++x) {
            const size_t idx = (size_t)y * (size_t)width + (size_t)x;
            const double nx = (2.0 * (double)x / (double)(width - 1)) - 1.0;
            const double r2 = nx * nx + ny * ny;
            const uint8_t d_val = (uint8_t)(6U + ((x * 3U + y * 5U) % 14U));
            const float g_val = (float)(1.0 + 0.55 * r2);
            const double signal = 110.0 + 45.0 * sin((double)x * 0.03) * cos((double)y * 0.03);
            double raw_d = (signal / (double)g_val) + (double)d_val;

            if (raw_d < 0.0) {
                raw_d = 0.0;
            } else if (raw_d > 255.0) {
                raw_d = 255.0;
            }

            dark[idx] = d_val;
            gain_f[idx] = g_val;
            raw[idx] = (uint8_t)lround(raw_d);
        }
    }

    /* 构造单调非线性反射率 LUT (Gamma 0.85) */
    for (i = 0U; i < 256U; ++i) {
        lut[i] = (uint8_t)lround(255.0 * pow((double)i / 255.0, 0.85));
    }

    /* 构造对称三阶桶形畸变多项式 (四角最大径向偏移 ~18 像素) */
    coeff_x[0] = (double)(width - 1) * 0.5;
    coeff_x[1] = (double)(width - 1) * 0.5;
    coeff_x[6] = -9.0;  /* u^3 项 */
    coeff_x[8] = -9.0;  /* u * v^2 项 */

    coeff_y[0] = (double)(height - 1) * 0.5;
    coeff_y[2] = (double)(height - 1) * 0.5;
    coeff_y[7] = -9.0;  /* u^2 * v 项 */
    coeff_y[9] = -9.0;  /* v^3 项 */

    /* 离线量化与建表 */
    CHECK_ASSERT(wafer_fpga_quantize_ffc_gain(gain_f, gain_q14, pixels) == WAFER_FPGA_OK, "离线量化平场增益");
    CHECK_ASSERT(wafer_fpga_build_distortion_remap_table(width, height, coeff_x, coeff_y, remap_tbl, &stats) == WAFER_FPGA_OK,
                 "离线生成 Remap 映射表");

    printf("  -> Remap 统计: max|dx|=%.3f px, max|dy|=%.3f px, margin=%d 行, 推荐环形深度=%d 行, 溢出=%zu\n",
           stats.max_abs_dx_px, stats.max_abs_dy_px,
           stats.required_margin_lines, stats.recommended_ring_depth, stats.overflow_count);

    /* 运行浮点参考模型 */
    reference_float_pipeline(width, height, raw, dark, gain_f, lut, coeff_x, coeff_y, float_rad, float_final);

    /* 配置流式流水线 */
    cfg.width = width;
    cfg.height = height;
    cfg.bypass_mask = 0U;
    cfg.border_mode = WAFER_FPGA_BORDER_CONSTANT_BLACK;
    cfg.max_vertical_margin = stats.required_margin_lines;
    cfg.ring_buf_depth = stats.recommended_ring_depth;

    ring_mem = (uint8_t*)malloc((size_t)width * (size_t)cfg.ring_buf_depth);
    CHECK_ASSERT(ring_mem != NULL, "分配环形行缓存");
    CHECK_ASSERT(wafer_fpga_linebuf_init(&lb, ring_mem, width, cfg.ring_buf_depth) == WAFER_FPGA_OK, "初始化环形行缓存");

    /* 运行定点整帧参考与定点流式版本 */
    reference_fixed_fullframe(&cfg, raw, dark, gain_q14, lut, remap_tbl, fixed_rad_tmp, fixed_fullframe_out);
    CHECK_ASSERT(wafer_fpga_isp_process_frame_streaming(&cfg, raw, dark, gain_q14, lut, remap_tbl, &lb, fixed_streaming_out) == WAFER_FPGA_OK,
                 "流式 FPGA 流水线运行");

    /* 误差统计比对 */
    for (i = 0U; i < pixels; ++i) {
        const int err_rad = abs((int)fixed_rad_tmp[i] - (int)float_rad[i]);
        const int err_final = abs((int)fixed_streaming_out[i] - (int)float_final[i]);
        const int err_stream = abs((int)fixed_streaming_out[i] - (int)fixed_fullframe_out[i]);

        if (err_rad > max_err_rad) {
            max_err_rad = err_rad;
        }
        if (err_rad > 0) {
            diff1_rad++;
        }

        if (err_final > max_err_final) {
            max_err_final = err_final;
        }
        if (err_final > 0) {
            diff1_final++;
        }

        if (err_stream > max_err_stream_vs_full) {
            max_err_stream_vs_full = err_stream;
        }
        if (err_stream > 0) {
            diff_stream_vs_full++;
        }
    }

    printf("  -> [Dark+FFC+LUT] 定点 vs 浮点: 最大误差 = %d LSB, 非零差异占比 = %.4f%%\n",
           max_err_rad, (double)diff1_rad * 100.0 / (double)pixels);
    printf("  -> [全 4 级流水线] 定点 vs 浮点: 最大误差 = %d LSB, 误差>=1 占比 = %.4f%%\n",
           max_err_final, (double)diff1_final * 100.0 / (double)pixels);
    printf("  -> [流式 Ring Buffer vs 整帧随机访问]: 最大误差 = %d LSB, 差异像素数 = %zu (Bit-Exact 要求 = 0)\n",
           max_err_stream_vs_full, diff_stream_vs_full);

    CHECK_ASSERT(max_err_rad <= 1, "辐射校正阶段定点 vs 浮点误差 <= 1 LSB");
    CHECK_ASSERT(max_err_final <= 1, "全流程定点 vs 浮点插值误差 <= 1 LSB");
    CHECK_ASSERT(max_err_stream_vs_full == 0, "流式环形行缓存必须与整帧全图缓存实现 0 LSB Bit-Exact");

    /* 检验 Bypass 全旁路直通 */
    cfg.bypass_mask = WAFER_FPGA_BYPASS_DARK | WAFER_FPGA_BYPASS_FFC | WAFER_FPGA_BYPASS_LUT | WAFER_FPGA_BYPASS_DIST;
    CHECK_ASSERT(wafer_fpga_isp_process_frame_streaming(&cfg, raw, dark, gain_q14, lut, remap_tbl, NULL, fixed_streaming_out) == WAFER_FPGA_OK,
                 "全 Bypass 流水线直通");
    CHECK_ASSERT(memcmp(raw, fixed_streaming_out, pixels) == 0, "全 Bypass 必须 100% 原样直通无损");

    free(ring_mem);
    free(fixed_streaming_out);
    free(fixed_fullframe_out);
    free(fixed_rad_tmp);
    free(float_final);
    free(float_rad);
    free(remap_tbl);
    free(gain_q14);
    free(gain_f);
    free(dark);
    free(raw);
}

/* ============================================================================
 * 测试项 4：边界越界填充模式专项测试 (纯黑填 0 vs 复制边缘)
 * ============================================================================ */
static void run_border_tests(void) {
    const int w = 16;
    const int h = 16;
    const size_t pixels = (size_t)w * (size_t)h;
    uint8_t raw[256];
    uint16_t gain_q14[256];
    WaferFpgaRemapOffset remap[256];
    uint8_t ring_mem[16 * 16];
    uint8_t out_black[256];
    uint8_t out_rep[256];
    WaferFpgaLineBuffer lb;
    WaferFpgaIspConfig cfg;
    size_t i = 0U;

    printf("\n[Test 4] 畸变坐标越界填充模式 (纯黑填充 vs 边缘复制) 测试...\n");

    for (i = 0U; i < pixels; ++i) {
        raw[i] = (uint8_t)(50U + (i % 150U));
        gain_q14[i] = (uint16_t)WAFER_FPGA_FFC_SCALE;
        /* 左上角向外越界 -3.5 px，右下角向外越界 +3.5 px */
        remap[i].dx_q8 = (int16_t)(((int)(i % (size_t)w) < 8) ? (-896) : (896));
        remap[i].dy_q8 = (int16_t)(((int)(i / (size_t)w) < 8) ? (-896) : (896));
    }

    CHECK_ASSERT(wafer_fpga_linebuf_init(&lb, ring_mem, w, 16) == WAFER_FPGA_OK, "边界测试行缓存初始化");

    cfg.width = w;
    cfg.height = h;
    cfg.bypass_mask = WAFER_FPGA_BYPASS_DARK | WAFER_FPGA_BYPASS_FFC | WAFER_FPGA_BYPASS_LUT;
    cfg.max_vertical_margin = 5;
    cfg.ring_buf_depth = 16;

    cfg.border_mode = WAFER_FPGA_BORDER_CONSTANT_BLACK;
    CHECK_ASSERT(wafer_fpga_isp_process_frame_streaming(&cfg, raw, NULL, gain_q14, NULL, remap, &lb, out_black) == WAFER_FPGA_OK,
                 "纯黑填充模式运行");
    CHECK_ASSERT(out_black[0] == 0U, "左上越界点在纯黑模式下应为 0");
    CHECK_ASSERT(out_black[pixels - 1U] == 0U, "右下越界点在纯黑模式下应为 0");

    cfg.border_mode = WAFER_FPGA_BORDER_REPLICATE;
    CHECK_ASSERT(wafer_fpga_isp_process_frame_streaming(&cfg, raw, NULL, gain_q14, NULL, remap, &lb, out_rep) == WAFER_FPGA_OK,
                 "边缘复制模式运行");
    CHECK_ASSERT(out_rep[0] == raw[0], "左上越界点在复制模式下应等于 (0, 0) 像素");
    CHECK_ASSERT(out_rep[pixels - 1U] == raw[pixels - 1U], "右下越界点在复制模式下应等于 (w-1, h-1) 像素");

    printf("  -> 边界保护测试通过 (out_black[0]=%u, out_rep[0]=%u)\n", out_black[0], out_rep[0]);
}

/* ============================================================================
 * 测试项 5：4096x4096 全画幅单核 C 基准测试与 FPGA 资源评估
 * ============================================================================ */
static void run_4k_benchmark(void) {
    const int width = 4096;
    const int height = 4096;
    const size_t pixels = (size_t)width * (size_t)height;
    const int margin = 30;
    const int ring_depth = 64; /* >= 2 * 30 + 2 = 62，取 2 的幂 64 */

    uint8_t* raw = (uint8_t*)malloc(pixels);
    uint8_t* dark = (uint8_t*)malloc(pixels);
    uint16_t* gain_q14 = (uint16_t*)malloc(pixels * sizeof(uint16_t));
    uint8_t lut[256];
    WaferFpgaRemapOffset* remap = (WaferFpgaRemapOffset*)malloc(pixels * sizeof(WaferFpgaRemapOffset));
    uint8_t* ring_mem = (uint8_t*)malloc((size_t)width * (size_t)ring_depth);
    uint8_t* out_frame = (uint8_t*)malloc(pixels);

    WaferFpgaLineBuffer lb;
    WaferFpgaIspConfig cfg;
    double t0 = 0.0;
    double t1 = 0.0;
    size_t i = 0U;

    printf("\n[Test 5] 4096x4096 全画幅纯 C 单核流式基准测试与资源报告...\n");

    CHECK_ASSERT(raw && dark && gain_q14 && remap && ring_mem && out_frame, "4K 基准内存分配");

    for (i = 0U; i < pixels; ++i) {
        raw[i] = (uint8_t)(i & 255U);
        dark[i] = 8U;
        gain_q14[i] = (uint16_t)(16384U + (i & 4095U));
        remap[i].dx_q8 = (int16_t)((int)(i & 15U) * 16 - 128);
        remap[i].dy_q8 = (int16_t)(((int)((i >> 4) & 31U) - 16) * 256 + 64);
    }
    for (i = 0U; i < 256U; ++i) {
        lut[i] = (uint8_t)i;
    }

    CHECK_ASSERT(wafer_fpga_linebuf_init(&lb, ring_mem, width, ring_depth) == WAFER_FPGA_OK, "4K 环形行缓存初始化");

    cfg.width = width;
    cfg.height = height;
    cfg.bypass_mask = 0U;
    cfg.border_mode = WAFER_FPGA_BORDER_CONSTANT_BLACK;
    cfg.max_vertical_margin = margin;
    cfg.ring_buf_depth = ring_depth;

    t0 = get_time_ms();
    CHECK_ASSERT(wafer_fpga_isp_process_frame_streaming(&cfg, raw, dark, gain_q14, lut, remap, &lb, out_frame) == WAFER_FPGA_OK,
                 "4K 流式流水线执行");
    t1 = get_time_ms();

    printf("  -> 4096x4096 单核纯 C 全流水耗时: %.2f ms (用于逻辑等价仿真)\n", t1 - t0);
    printf("  -> FPGA 硬件资源汇总 (60 fps @ 4096x4096, 像素时钟 >= 200MHz 时):\n");
    printf("     * 暗场模板 DDR 占用: %.1f MB (带宽 @60fps = %.2f GB/s)\n",
           (double)pixels / (1024.0 * 1024.0), (double)pixels * 60.0 / (1024.0 * 1024.0 * 1024.0));
    printf("     * 平场 Q2.14 增益 DDR 占用: %.1f MB (带宽 @60fps = %.2f GB/s)\n",
           (double)(pixels * sizeof(uint16_t)) / (1024.0 * 1024.0),
           (double)(pixels * sizeof(uint16_t)) * 60.0 / (1024.0 * 1024.0 * 1024.0));
    printf("     * 反射率 LUT 片上 BRAM: 256 Bytes (乒乓双缓冲共 512 Bytes)\n");
    printf("     * 畸变 S7.8 映射表 DDR 占用: %.1f MB (带宽 @60fps = %.2f GB/s)\n",
           (double)(pixels * sizeof(WaferFpgaRemapOffset)) / (1024.0 * 1024.0),
           (double)(pixels * sizeof(WaferFpgaRemapOffset)) * 60.0 / (1024.0 * 1024.0 * 1024.0));
    printf("     * 畸变 Ring Line Buffer 片上 BRAM: %d 行 * %d px = %.1f KB\n",
           ring_depth, width, (double)((size_t)ring_depth * (size_t)width) / 1024.0);

    free(out_frame);
    free(ring_mem);
    free(remap);
    free(gain_q14);
    free(dark);
    free(raw);
}

int main(void) {
    printf("========================================================================\n");
    printf("  WaferCalibSDK FPGA 纯 C99 实时流水线参考实现自测与精度验证套件\n");
    printf("========================================================================\n");

    run_unit_tests();
    run_pipeline_accuracy_and_streaming_tests();
    run_border_tests();
    run_4k_benchmark();

    printf("\n========================================================================\n");
    if (g_failed_checks == 0) {
        printf("  ALL TESTS PASSED (0 failed checks)!\n");
        printf("========================================================================\n");
        return 0;
    }

    printf("  TESTS FAILED: %d failed check(s)!\n", g_failed_checks);
    printf("========================================================================\n");
    return 1;
}
