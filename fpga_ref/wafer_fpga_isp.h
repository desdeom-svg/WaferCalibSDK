#ifndef WAFER_FPGA_ISP_H_
#define WAFER_FPGA_ISP_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/**
 * @file wafer_fpga_isp.h
 * @brief WaferCalibSDK 工业相机在线实时图像校正 FPGA 纯 C99 定点参考库头文件
 *
 * ============================================================================
 * 全模块函数清单与数据流总览 (共 11 个对外接口 + 3 个内部 static 辅助算子)
 * ============================================================================
 *
 * 一、离线参数准备阶段 (上位机 / 相机 ARM 端在上电或切换配方时执行一次，不进 FPGA 像素实时链路)
 *   1. wafer_fpga_quantize_ffc_gain             : 将浮点平场增益 (float32) 量化为 Q2.14 定点增益 (uint16_t)
 *   2. wafer_fpga_build_distortion_remap_table  : 用 Horner 霍纳法则将 10 系数多项式展开为 S7.8 逆向偏移网格
 *
 * 二、FPGA 在线实时像素级核心算子 (像素时钟域逐拍流式执行: 0 浮点、0 除法、0 动态内存分配)
 *   3. wafer_fpga_dark_sub_pixel                : [模块 1] 暗场底噪扣除 (9-bit 减法 + 负数下溢置 0，1 cycle)
 *   4. wafer_fpga_ffc_pixel                     : [模块 2] 平场增益校正 (DSP48 8x16 乘法 + 8192 舍入 >> 14 + 255 饱和，2 cycles)
 *   5. wafer_fpga_lut_pixel                     : [模块 3] 反射率光电响应 LUT 查表 (256x8 双口 BRAM 寻址，1 cycle)
 *   6. wafer_fpga_radiometric_pixel             : [模块 1->2->3 融合] 单像素无缓存级联 Dark -> FFC -> LUT
 *   7. wafer_fpga_bilinear_interp_q8            : [模块 4 算子] Q0.8 权重三级流水四邻域双线性插值 (3 cycles)
 *
 * 三、FPGA 实时行级环形缓存 (Ring Line Buffer) 与整帧流式状态机驱动
 *   8. wafer_fpga_linebuf_init                  : 初始化畸变环形行缓存，绑定外部预分配 BRAM/内存与按位与掩码
 *   9. wafer_fpga_linebuf_write_line            : 向环形行缓存写入一行辐射校正后的数据 (槽位 = row_idx & depth_mask)
 *  10. wafer_fpga_distortion_process_line       : [模块 4 行引擎] 根据 S7.8 偏移从环形缓存取 4 邻域 + 越界保护 + 插值输出整行
 *  11. wafer_fpga_isp_process_frame_streaming   : 完整 4 级流水线顶层驱动 (三段式状态机: Pre-fill -> Steady -> Flush)
 *
 * 四、内部 static 辅助函数 (位于 wafer_fpga_isp.c，用于硬件等价位操作)
 *  12. is_power_of_two                          : 校验行缓存深度是否为 2 的幂 (保证用 & 掩码替代 % 取模)
 *  13. floor_div_256                            : Q8 定点数向负无穷取整除 256 (等价于硬件补码算术右移 >>> 8)
 *  14. sample_linebuf_pixel                     : 从 Ring Line Buffer 读取 1 个邻域像素 (含填黑/复制边缘越界保护)
 *
 * 数据流拓扑 (物理顺序严禁颠倒):
 *   CMOS RAW -> [1. Dark] -> [2. FFC] -> [3. LUT] -> Ring Line Buffer (BRAM) -> [4. Distortion Remap] -> 输出流
 * ============================================================================
 */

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
 * @brief [离线量化] 将平场浮点增益矩阵 (float32) 量化为 FPGA 专用的 Q2.14 无符号定点数 (uint16_t)
 * @details
 *   - 所属阶段: 上位机/ARM 离线参数准备阶段 (不进入 FPGA 像素时钟实时通路)。
 *   - 核心逻辑: 对每个像元执行 round(gain_float[i] * 16384)，负值/NaN 置 0，上限钳位至 65535 (3.9999)。
 *   - 硬件对接: 输出的 uint16_t 数组直接存入相机板载 DDR4，供平场模块行突发读取。
 * @param gain_float   [输入] 浮点增益数组 (float32，长度 = pixel_count)
 * @param gain_q14     [输出] Q2.14 定点增益数组 (16-bit 无符号，调用方预先分配，长度 = pixel_count)
 * @param pixel_count  [输入] 像素总数 (width * height)
 * @return WAFER_FPGA_OK 成功，WAFER_FPGA_ERR_INVALID_PARAM 参数无效
 */
int wafer_fpga_quantize_ffc_gain(
    const float* gain_float,
    uint16_t* gain_q14,
    size_t pixel_count
);

/**
 * @brief [离线建表] 将 SDK 标定得到的三阶多项式系数展开为全画幅 S7.8 逆向偏移网格表
 * @details
 *   - 所属阶段: 上位机/ARM 离线配方加载阶段 (避免 FPGA 实时计算 10 项三阶交叉乘积)。
 *   - 核心逻辑: 采用 Horner 霍纳法则对每行提取 4 个行级常数 (D0~D3)，逐列求解亚像素源坐标 (src_x, src_y)，
 *               减去目标整数坐标得到相对偏移 (dx, dy)，再乘以 256 四舍五入量化为 int16_t (S7.8)。
 *   - 硬件对接: 每个像素占 4 字节 (dx_q8, dy_q8)，直接对齐 AXI 32-bit/64-bit 突发读写位宽，并输出推荐 BRAM 行深度。
 * @param width            [输入] 图像宽度 (> 0)
 * @param height           [输入] 图像高度 (> 0)
 * @param coeff_x          [输入] X 方向 10 项三阶多项式系数 (对应 SDK output_to_input_x)
 * @param coeff_y          [输入] Y 方向 10 项三阶多项式系数 (对应 SDK output_to_input_y)
 * @param out_remap_table  [输出] 偏移网格表 (调用方预先分配，长度 = width * height)
 * @param out_stats        [输出] 可选统计信息指针 (最大偏移/推荐 BRAM 行数/溢出计数，可为 NULL)
 * @return WAFER_FPGA_OK 成功，WAFER_FPGA_ERR_INVALID_PARAM 参数或系数无效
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
 * @brief [在线模块 1] 暗场底噪扣除单像素算子 (9-bit 有符号减法 + 负数下溢截断)
 * @details
 *   - 数学模型: out = max(0, in_pixel - dark_pixel)
 *   - 硬件映射: 1 个 9-bit 减法器 + 符号位判断置 0 + 1 个 Bypass 多路选择器 (MUX)，流水深度 1 cycle。
 * @param in_pixel    [输入] 当前 CMOS 原始输入像素 (8-bit 无符号)
 * @param dark_pixel  [输入] 对应坐标暗场底噪模板像素 (8-bit 无符号，来自 DDR 行 FIFO)
 * @param bypass      [控制] true: 旁路直通输出 in_pixel；false: 使能暗场扣除
 * @return 扣除暗场底噪后的 8-bit 像素值 [0, 255]
 */
uint8_t wafer_fpga_dark_sub_pixel(
    uint8_t in_pixel,
    uint8_t dark_pixel,
    bool bypass
);

/**
 * @brief [在线模块 2] 平场增益校正单像素算子 (Q2.14 定点乘法 + 四舍五入 + 饱和保护)
 * @details
 *   - 数学模型: out = min(255, ((in_pixel * gain_q14) + 8192) >> 14)
 *   - 硬件映射: Stage 1 为 1 个 DSP48 8x16 无符号乘法器 (24-bit 乘积)；
 *               Stage 2 为加半位偏置 8192 后固定截位右移 14 位，高位非零时饱和钳位至 255；流水深度 2 cycles。
 * @param in_pixel  [输入] 暗场扣除后的输入像素 (8-bit 无符号)
 * @param gain_q14  [输入] 对应坐标 Q2.14 定点平场增益 (16-bit 无符号，1.0 对应 16384)
 * @param bypass    [控制] true: 旁路直通输出 in_pixel；false: 使能平场校正
 * @return 光照均匀化后的 8-bit 像素值 [0, 255]
 */
uint8_t wafer_fpga_ffc_pixel(
    uint8_t in_pixel,
    uint16_t gain_q14,
    bool bypass
);

/**
 * @brief [在线模块 3] 反射率光电响应 LUT 查表映射单像素算子 (256x8 双口 BRAM 单周期读取)
 * @details
 *   - 数学模型: out = LUT[in_pixel]
 *   - 硬件映射: 直接映射片上 256 深度 × 8-bit 宽双口 BRAM (或分布式 LUT RAM)，in_pixel 直接连读地址端口；
 *               工程上建议例化 Ping-Pong 双份 RAM 在 SOF 帧消隐期无缝切表；流水深度 1 cycle。
 * @param in_pixel  [输入] 平场校正后的输入像素 (8-bit，作为 LUT 表读地址 0~255)
 * @param lut_256   [输入] 256 字节反射率查找表首地址 (由 SDK 离线标定生成)
 * @param bypass    [控制] true 或 lut_256==NULL 时旁路直通输出 in_pixel；false 时使能查表
 * @return 线性物理反射率目标灰度 (8-bit)
 */
uint8_t wafer_fpga_lut_pixel(
    uint8_t in_pixel,
    const uint8_t lut_256[256],
    bool bypass
);

/**
 * @brief [在线模块 1->2->3 融合] 单像素辐射校正级联流水单元 (Dark -> FFC -> LUT)
 * @details
 *   - 设计目的: 将前 3 项逐像素点对点运算直接在寄存器链上串行拼接，无需写回整帧 DDR，总计仅 4 cycles 延迟。
 *   - 物理顺序: 严格按 Dark(减加性偏置) -> FFC(乘性渐晕增益) -> LUT(光电非线性响应) 级联。
 * @param in_pixel     [输入] CMOS 传感器原始输入像素 (8-bit)
 * @param dark_pixel   [输入] 暗场模板像素 (8-bit)
 * @param gain_q14     [输入] 平场 Q2.14 增益 (16-bit)
 * @param lut_256      [输入] 256 项反射率 LUT 查找表
 * @param bypass_mask  [控制] 旁路控制掩码 (Bit0: Dark, Bit1: FFC, Bit2: LUT；置 1 旁路)
 * @return 辐射校正完成的 8-bit 像素值，直接送入畸变模块环形行缓存 (Ring Line Buffer)
 */
uint8_t wafer_fpga_radiometric_pixel(
    uint8_t in_pixel,
    uint8_t dark_pixel,
    uint16_t gain_q14,
    const uint8_t lut_256[256],
    uint32_t bypass_mask
);

/**
 * @brief [在线模块 4 核心算子] 定点化三级流水四邻域双线性插值 (Q0.8 权重)
 * @details
 *   - 数学模型: s0 = p00*(256-wx) + p10*wx; s1 = p01*(256-wx) + p11*wx;
 *               t = s0*(256-wy) + s1*wy; out = (t + 32768) >> 16
 *   - 硬件映射: Stage 1 水平 4 乘 2 加 (< 65536，16-bit 无溢出)；Stage 2 垂直 2 乘 1 加 (< 2^24)；
 *               Stage 3 加 32768 四舍五入右移 16 位并钳位至 255；流水深度 3 cycles，全整数无除法。
 * @param p00    [输入] 源图左上邻域像素 I(x0, y0)
 * @param p10    [输入] 源图右上邻域像素 I(x0 + 1, y0)
 * @param p01    [输入] 源图左下邻域像素 I(x0, y0 + 1)
 * @param p11    [输入] 源图右下邻域像素 I(x0 + 1, y0 + 1)
 * @param wx_q8  [输入] 水平小数权重 [0, 255] (Q0.8)
 * @param wy_q8  [输入] 垂直小数权重 [0, 255] (Q0.8)
 * @return 双线性插值定标后的 8-bit 像素值 [0, 255]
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
 * @brief 初始化畸变校正环形行缓存 (仅绑定外部静态内存/BRAM，不执行 malloc)
 * @details
 *   - 硬件映射: 对应 FPGA 片上双口 BRAM 行缓存阵列的控制寄存器初始化，清零行缓存并设置位与掩码 (depth - 1)。
 *   - 约束要求: depth 必须为 2 的幂且 >= 4，以便 RTL 用行号低位直接截位寻址，消除取模除法器。
 * @param lb            [输出] 行缓存控制块结构体指针
 * @param external_mem  [输入] 外部静态预分配内存首地址 (最小容量 = width * depth 字节)
 * @param width         [输入] 图像宽度 (> 0)
 * @param depth         [输入] 行缓存行数 (必须为 2 的幂且 >= 2 * margin + 2)
 * @return WAFER_FPGA_OK 成功，WAFER_FPGA_ERR_INVALID_PARAM 参数不满足约束
 */
int wafer_fpga_linebuf_init(
    WaferFpgaLineBuffer* lb,
    uint8_t* external_mem,
    int width,
    int depth
);

/**
 * @brief 向环形行缓存写入一行辐射校正后的图像数据
 * @details
 *   - 硬件映射: 对应行扫描视频流在每行有效期内向 BRAM 写端口按槽位 (row_idx & depth_mask) 顺序写入一行数据。
 * @param lb         [输入/输出] 行缓存控制块指针
 * @param row_idx    [输入] 当前输入行号 (0 <= row_idx < height)
 * @param line_data  [输入] 待写入的整行像素数据指针 (长度 = lb->width)
 */
void wafer_fpga_linebuf_write_line(
    WaferFpgaLineBuffer* lb,
    int row_idx,
    const uint8_t* line_data
);

/**
 * @brief [在线模块 4 行引擎] 执行单行几何畸变校正并输出整行像素
 * @details
 *   - 核心流程: 逐列读入偏移 (dx_q8, dy_q8) -> 加上 (dst_x, dst_y) << 8 得到 Q8 绝对源坐标 ->
 *               使用 floor_div_256 拆分整数坐标 (x0, y0) 与小数权重 (wx_q8, wy_q8) ->
 *               从环形行缓存安全读取 4 邻域 (带越界纯黑/边缘复制保护) -> 调用双线性插值核输出。
 * @param lb           [输入] 只读环形行缓存控制块 (需确保 [dst_y - margin, dst_y + margin + 1] 已驻留)
 * @param dst_y        [输入] 当前待输出的目标行号 (0 <= dst_y < height)
 * @param height       [输入] 整帧图像高度
 * @param remap_row    [输入] 当前目标行对应的 S7.8 偏移映射数组 (长度 = lb->width)
 * @param border_mode  [输入] 越界填充模式 (0: 纯黑填充, 1: 复制边缘像素)
 * @param bypass       [控制] true 或 remap_row==NULL 时直接从缓存拷贝 dst_y 行原样输出；false 执行重采样
 * @param out_line     [输出] 输出行缓冲区 (长度 = lb->width)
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
 * @brief [全流水线顶层驱动] 完整 4 级 FPGA 硬件流水线流式处理 (三段式状态机)
 * @details
 *   - 核心流程:
 *     1. 若畸变被旁路 (BYPASS_DIST=1): 无需行缓存，0 行延迟直接逐像素执行 Dark->FFC->LUT 输出；
 *     2. 若畸变使能: 严格校验 depth >= 2*margin+2 且为 2 的幂，随后运行三段式行级状态机:
 *        - 阶段 A (Pre-fill 预热期): 输入前 margin 行做辐射校正写入 Ring Buffer，暂不输出；
 *        - 阶段 B (Steady-State 稳态期): 输入第 in_y 行写入缓存的同时，畸变引擎同步输出 dst_y = in_y - margin 行；
 *        - 阶段 C (Flush 帧尾排空期): 输入结束后将缓存内滞留的最后 margin 行全部畸变输出。
 * @param cfg            [输入] 流水线配置结构体 (分辨率、旁路掩码、边界模式、垂直裕度、缓存深度)
 * @param raw_in         [输入] 原始输入帧缓冲区 (width * height 字节)
 * @param dark_template  [输入] 暗场模板 (可为 NULL；若未旁路且为 NULL 则视为全 0)
 * @param gain_q14       [输入] Q2.14 平场增益表 (当 FFC 未旁路时不可为 NULL)
 * @param lut_256        [输入] 256 项反射率 LUT 表 (可为 NULL；为 NULL 时 LUT 自动直通)
 * @param remap_table    [输入] 畸变 S7.8 偏移表 (当畸变未旁路时不可为 NULL)
 * @param line_buf       [输入/输出] 已 init 的环形行缓存 (仅当畸变未旁路时必需)
 * @param out_frame      [输出] 最终校正图像输出缓冲区 (width * height 字节)
 * @return WAFER_FPGA_OK 成功，WAFER_FPGA_ERR_INVALID_PARAM 配置或缓冲区约束无效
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
