#ifndef WAFER_FPGA_ISP_H_
#define WAFER_FPGA_ISP_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================================
 * 1. 硬件定标位宽与协议常量定义 (严格对齐 WaferCalibSDK)
 * ============================================================================ */

/** 平场增益 Q2.14 定点数小数位宽 (分辨率 2^-14 ≈ 6.1e-5，覆盖范围 [0, 3.9999]) */
#define WAFER_FPGA_FFC_FRAC_BITS        14U
#define WAFER_FPGA_FFC_SCALE            16384U
#define WAFER_FPGA_FFC_ROUND_BIAS       8192U
#define WAFER_FPGA_FFC_MAX_GAIN_FLOAT   3.99993896f

/** 畸变逆向偏移量 S7.8 定点数小数位宽 (分辨率 1/256 px，范围 [-128, +127.996] px) */
#define WAFER_FPGA_REMAP_FRAC_BITS      8U
#define WAFER_FPGA_REMAP_SCALE          256.0
#define WAFER_FPGA_REMAP_MIN_Q8         (-32768)
#define WAFER_FPGA_REMAP_MAX_Q8         32767

/** 四邻域双线性插值定标常量 (Q0.8 * Q0.8 -> 16 位小数，+32768 后右移 16 位) */
#define WAFER_FPGA_INTERP_WEIGHT_ONE    256U
#define WAFER_FPGA_INTERP_ROUND         32768U
#define WAFER_FPGA_INTERP_SHIFT         16U

/** 二维三阶畸变多项式系数总数 (与 SDK kDotGridPolynomialCoefficientCount 一致) */
#define WAFER_FPGA_POLY_COEFF_COUNT     10

/** AXI4-Lite BYPASS_REG 旁路掩码位 (置 1 表示旁路直通，置 0 表示使能) */
#define WAFER_FPGA_BYPASS_DARK          (1U << 0)
#define WAFER_FPGA_BYPASS_FFC           (1U << 1)
#define WAFER_FPGA_BYPASS_LUT           (1U << 2)
#define WAFER_FPGA_BYPASS_DIST          (1U << 3)

/** 畸变坐标越界填充模式 */
#define WAFER_FPGA_BORDER_CONSTANT_BLACK 0U  /* 默认模式：超出像面填 0 (纯黑)，对齐 cv::BORDER_CONSTANT */
#define WAFER_FPGA_BORDER_REPLICATE      1U  /* 可选模式：复制像面最近边缘像素 */

/** 接口返回状态码 */
#define WAFER_FPGA_OK                   0
#define WAFER_FPGA_ERR_INVALID_PARAM    (-1)

/* ============================================================================
 * 2. 硬件数据结构定义 (紧凑对齐，可直接映射 DDR 与寄存器)
 * ============================================================================ */

/**
 * @brief 单像素畸变逆向偏移量 (S7.8 有符号定点数，总共 4 字节对齐 AXI 总线)
 * @note 源图亚像素坐标计算方式:
 *       src_x = dst_x + dx_q8 / 256.0
 *       src_y = dst_y + dy_q8 / 256.0
 */
typedef struct WaferFpgaRemapOffset {
    int16_t dx_q8;  /* 水平相对偏移量的 Q8 定点数 (S7.8) */
    int16_t dy_q8;  /* 垂直相对偏移量的 Q8 定点数 (S7.8) */
} WaferFpgaRemapOffset;

/**
 * @brief FPGA 在线 ISP 流水线配置参数 (对应 AXI4-Lite 控制寄存器组)
 */
typedef struct WaferFpgaIspConfig {
    int width;                    /* 图像宽度 (例如 4096) */
    int height;                   /* 图像高度 (例如 4096) */
    uint32_t bypass_mask;         /* 模块旁路掩码 (WAFER_FPGA_BYPASS_* 按位组合) */
    uint8_t border_mode;          /* 畸变越界填充模式 (0: 纯黑, 1: 复制边缘) */
    int max_vertical_margin;      /* 允许的最大纵向畸变跨度 (行数，如 32) */
    int ring_buf_depth;           /* 环形行缓存行数 (必须为 2 的幂且 >= 2 * margin + 2，如 64 或 128) */
} WaferFpgaIspConfig;

/**
 * @brief 畸变校正环形行缓存 (Ring Line Buffer) 控制块
 * @note 零动态分配：external_mem 由调用方/片上 BRAM 静态预分配，大小为 width * depth 字节
 */
typedef struct WaferFpgaLineBuffer {
    uint8_t* mem;         /* 外部静态/BRAM 行缓存首地址 */
    int width;            /* 每行像素宽度 */
    int depth;            /* 行缓存深度 (必须为 2 的幂) */
    uint32_t depth_mask;  /* 行地址掩码 (depth - 1)，用按位与替代取模 */
} WaferFpgaLineBuffer;

/**
 * @brief 离线构建畸变映射表时输出的统计信息 (用于硬件资源评估与越界校验)
 */
typedef struct WaferFpgaRemapStats {
    double max_abs_dx_px;       /* 全局最大水平偏移绝对值 (像素) */
    double max_abs_dy_px;       /* 全局最大垂直偏移绝对值 (像素) */
    int required_margin_lines;  /* 推荐的纵向安全裕度行数 ceil(max_abs_dy) + 1 */
    int recommended_ring_depth; /* 推荐的 2 的幂次环形缓存深度 (>= 2 * margin + 2) */
    size_t overflow_count;      /* 超出 S7.8 量程 [-128, +127.996] 被饱和截断的像素数 */
} WaferFpgaRemapStats;

/* ============================================================================
 * 3. 离线参数量化接口 (上位机 / ARM 固件端一次性执行，不进 FPGA 实时路径)
 * ============================================================================ */

/**
 * @brief 将平场浮点增益矩阵 (float32) 量化为 FPGA 专用的 Q2.14 无符号定点数 (uint16_t)
 * @param gain_float   输入浮点增益数组 (长度为 pixel_count)
 * @param gain_q14     输出 Q2.14 定点增益数组 (调用方预先分配，长度为 pixel_count)
 * @param pixel_count  像素总数 (width * height)
 * @return WAFER_FPGA_OK 成功，否则返回错误码
 */
int wafer_fpga_quantize_ffc_gain(
    const float* gain_float,
    uint16_t* gain_q14,
    size_t pixel_count
);

/**
 * @brief 根据 SDK 标定得到的三阶多项式系数，使用 Horner 霍纳法则离线生成 S7.8 逆向偏移网格表
 * @param width            图像宽度
 * @param height           图像高度
 * @param coeff_x          X 方向 10 项多项式系数 (output_to_input_x)
 * @param coeff_y          Y 方向 10 项多项式系数 (output_to_input_y)
 * @param out_remap_table  输出偏移网格表 (调用方预先分配，长度为 width * height)
 * @param out_stats        可选统计信息指针 (可为 NULL)
 * @return WAFER_FPGA_OK 成功，否则返回错误码
 */
int wafer_fpga_build_distortion_remap_table(
    int width,
    int height,
    const double coeff_x[WAFER_FPGA_POLY_COEFF_COUNT],
    const double coeff_y[WAFER_FPGA_POLY_COEFF_COUNT],
    WaferFpgaRemapOffset* out_remap_table,
    WaferFpgaRemapStats* out_stats
);

/* ============================================================================
 * 4. FPGA 在线实时像素级核心模块 (无浮点、无除法、无堆分配，1:1 映射 RTL/HLS)
 * ============================================================================ */

/**
 * @brief 模块 1：暗场底噪扣除单像素处理 (9-bit 减法 + 负数下溢截断)
 * @param in_pixel    当前原始输入像素 (8-bit)
 * @param dark_pixel  对应位置暗场模板像素 (8-bit)
 * @param bypass      true 时直通旁路，false 时使能暗场扣除
 * @return 扣除暗场后的像素 (8-bit)
 */
uint8_t wafer_fpga_dark_sub_pixel(
    uint8_t in_pixel,
    uint8_t dark_pixel,
    bool bypass
);

/**
 * @brief 模块 2：平场增益校正单像素处理 (DSP48 8x16 乘法 + 8192 舍入 + 255 饱和截断)
 * @param in_pixel  暗场扣除后的输入像素 (8-bit)
 * @param gain_q14  对应位置 Q2.14 定点增益 (16-bit)
 * @param bypass    true 时直通旁路，false 时使能平场校正
 * @return 光照均匀化后的像素 (8-bit)
 */
uint8_t wafer_fpga_ffc_pixel(
    uint8_t in_pixel,
    uint16_t gain_q14,
    bool bypass
);

/**
 * @brief 模块 3：反射率光电响应 LUT 查表映射 (256x8 双口 BRAM 单拍读取)
 * @param in_pixel  平场校正后的输入像素 (8-bit，作为读地址)
 * @param lut_256   256 字节查找表 (当 bypass=true 或 NULL 时直通)
 * @param bypass    true 时直通旁路，false 时使能查表
 * @return 线性物理反射率像素 (8-bit)
 */
uint8_t wafer_fpga_lut_pixel(
    uint8_t in_pixel,
    const uint8_t lut_256[256],
    bool bypass
);

/**
 * @brief 辐射校正融合流水单元：单像素级联 Dark -> FFC -> LUT (无中间帧缓存，单拍吞吐)
 * @param in_pixel     原始输入像素 (8-bit)
 * @param dark_pixel   暗场模板像素 (8-bit)
 * @param gain_q14     平场 Q2.14 增益 (16-bit)
 * @param lut_256      反射率 256 项查找表
 * @param bypass_mask  旁路掩码 (WAFER_FPGA_BYPASS_DARK/FFC/LUT)
 * @return 辐射校正后的像素 (8-bit)，直接送入后续畸变行缓存
 */
uint8_t wafer_fpga_radiometric_pixel(
    uint8_t in_pixel,
    uint8_t dark_pixel,
    uint16_t gain_q14,
    const uint8_t lut_256[256],
    uint32_t bypass_mask
);

/**
 * @brief 模块 4 核心算子：定点化三级流水四邻域双线性插值 (Q0.8 权重)
 * @param p00    左上邻域像素 I(x0, y0)
 * @param p10    右上邻域像素 I(x0 + 1, y0)
 * @param p01    左下邻域像素 I(x0, y0 + 1)
 * @param p11    右下邻域像素 I(x0 + 1, y0 + 1)
 * @param wx_q8  水平小数权重 [0, 255]
 * @param wy_q8  垂直小数权重 [0, 255]
 * @return 双线性插值定标后的像素 (8-bit)
 */
uint8_t wafer_fpga_bilinear_interp_q8(
    uint8_t p00,
    uint8_t p10,
    uint8_t p01,
    uint8_t p11,
    uint16_t wx_q8,
    uint16_t wy_q8
);

/* ============================================================================
 * 5. FPGA 实时行级环形缓存与全流水线处理接口
 * ============================================================================ */

/**
 * @brief 初始化畸变校正环形行缓存 (仅绑定外部静态内存，不执行 malloc)
 * @param lb            行缓存控制块指针
 * @param external_mem  外部预分配内存首地址 (最小字节数 = width * depth)
 * @param width         图像宽度 (> 0)
 * @param depth         行缓存行数 (必须为 2 的幂，且 >= 4)
 * @return WAFER_FPGA_OK 成功，否则返回错误码
 */
int wafer_fpga_linebuf_init(
    WaferFpgaLineBuffer* lb,
    uint8_t* external_mem,
    int width,
    int depth
);

/**
 * @brief 向环形行缓存写入一行辐射校正后的图像数据 (写指针 = row_idx & depth_mask)
 * @param lb         行缓存控制块指针
 * @param row_idx    当前输入行号 (0 <= row_idx < height)
 * @param line_data  待写入的整行像素数据 (长度 width)
 */
void wafer_fpga_linebuf_write_line(
    WaferFpgaLineBuffer* lb,
    int row_idx,
    const uint8_t* line_data
);

/**
 * @brief 执行单行几何畸变校正输出 (从环形行缓存中读取 4 邻域并执行定点插值)
 * @param lb           只读行缓存控制块
 * @param dst_y        当前待输出的目标行号 (0 <= dst_y < height)
 * @param height       整帧图像高度
 * @param remap_row    当前目标行对应的偏移映射数组 (长度 width)
 * @param border_mode  越界填充模式 (WAFER_FPGA_BORDER_*)
 * @param bypass       true 时直接从缓存原样输出 dst_y 行，false 时执行畸变重采样
 * @param out_line     输出行缓冲区 (长度 width)
 */
void wafer_fpga_distortion_process_line(
    const WaferFpgaLineBuffer* lb,
    int dst_y,
    int height,
    const WaferFpgaRemapOffset* remap_row,
    uint8_t border_mode,
    bool bypass,
    uint8_t* out_line
);

/**
 * @brief 完整 4 级 FPGA 硬件流水线流式仿真驱动 (三段式状态机: Pre-fill -> Steady -> Flush)
 * @note 真实模拟工业相机传感器行扫描数据流：逐像素完成 Dark -> FFC -> LUT，写入 Ring Line Buffer，
 *       到达垂直滞后门限后同步并行触发畸变校正输出，全过程不依赖全帧随机访问。
 * @param cfg            流水线配置结构体
 * @param raw_in         原始输入帧 (width * height)
 * @param dark_template  暗场模板 (可为 NULL；若 bypass_dark=0 且为 NULL 则视为 0)
 * @param gain_q14       Q2.14 平场增益表 (可为 NULL；若 bypass_ffc=0 且为 NULL 则无效)
 * @param lut_256        256 项反射率 LUT (可为 NULL；若 bypass_lut=0 且为 NULL 则直通)
 * @param remap_table    畸变偏移表 (可为 NULL；若 bypass_dist=0 且为 NULL 则返回错误)
 * @param line_buf       调用方提供的已完成 init 的环形行缓存 (仅当畸变使能时必需)
 * @param out_frame      最终输出图像缓冲区 (width * height)
 * @return WAFER_FPGA_OK 成功，否则返回错误码
 */
int wafer_fpga_isp_process_frame_streaming(
    const WaferFpgaIspConfig* cfg,
    const uint8_t* raw_in,
    const uint8_t* dark_template,
    const uint16_t* gain_q14,
    const uint8_t lut_256[256],
    const WaferFpgaRemapOffset* remap_table,
    WaferFpgaLineBuffer* line_buf,
    uint8_t* out_frame
);

#ifdef __cplusplus
}
#endif

#endif /* WAFER_FPGA_ISP_H_ */
