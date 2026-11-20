#ifndef WAFER_CALIB_C_API_H_
#define WAFER_CALIB_C_API_H_

/**
 * @file wafer_calib_c.h
 * @brief WaferCalibSDK 的 C ABI；可直接用于 C、C++ 及 C# P/Invoke。
 *
 * 除另行说明外，所有图像缓冲区均为紧凑存储的 Mono8：
 * 每行步长固定为 width，缓冲区长度为 width * height 字节。
 */

#ifdef _WIN32
  #ifdef WAFER_CALIB_EXPORTS
    /** @brief DLL 内部编译时导出符号。 */
    #define WAFER_API __declspec(dllexport)
  #else
    /** @brief DLL 使用方导入符号。 */
    #define WAFER_API __declspec(dllimport)
  #endif
#else
  /** @brief 非 Windows 平台的默认符号可见性。 */
  #define WAFER_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

/** @brief 调用成功。 */
#define WAFER_SUCCESS 0
/** @brief 空指针、尺寸、方法编号或其他参数无效。 */
#define WAFER_ERR_INVALID_PARAM 1
/** @brief 输入图像为空或无法读取。 */
#define WAFER_ERR_IMAGE_EMPTY 2
/** @brief 图像格式或图像尺寸不符合接口要求。 */
#define WAFER_ERR_FORMAT_MISMATCH 3
/** @brief 未找到所需的 Mark、直线、圆点阵等特征。 */
#define WAFER_ERR_FEATURE_NOT_FOUND 4
/** @brief 几何、直线或多项式拟合失败。 */
#define WAFER_ERR_FITTING_FAILED 5
/** @brief 文件读写失败。 */
#define WAFER_ERR_FILE_IO 6
/** @brief 未分类的内部错误。 */
#define WAFER_ERR_UNKNOWN 999

/** @brief 三阶二维多项式中每个输出坐标轴的系数数量。 */
#define WAFER_DOT_GRID_POLYNOMIAL_COEFFICIENT_COUNT 10

/** @brief 四视野晶圆外缘圆拟合结果；失败时全部字段为 NaN。 */
typedef struct WaferEdgeCircleResult {
    double center_x_mm;       /**< 圆心定位轴 X，mm。 */
    double center_y_mm;       /**< 圆心定位轴 Y，mm。 */
    double radius_mm;         /**< 光学外缘拟合半径，mm。 */
    double rms_residual_um;   /**< 四方向等权的有效点径向 RMS，um。 */
    double max_residual_um;   /**< 有效点的最大绝对径向残差，um。 */
} WaferEdgeCircleResult;

/**
 * @brief 固定四视野外缘亚像素定位并联合拟合晶圆圆心。
 * @param image_buffers 恰好4个只读图像指针，顺序为当前采集编号0/1/2/3。
 * 每张为同尺寸紧凑Mono8，至少width*height字节；同步调用，不修改或保留指针。
 * @param stage_xy_mm 恰好8个有限轴反馈坐标：X0,Y0,X1,Y1,X2,Y2,X3,Y3，mm。
 * 采图θ保持不变，0/1为X正侧，2/3为X负侧，0/2为Y正侧，1/3为Y负侧。
 * @param width 图像宽，至少512像素。
 * @param height 图像高，至少256像素。
 * @param pixel_size_um XY统一像素当量，um/px，有限正数。
 * @param result 必填输出；仅返回WAFER_SUCCESS时有效。
 * @details 固定映射X=Sx+(u-width/2)*scale，Y=Sy-(v-height/2)*scale，scale=像素当量/1000。
 * 假定相机无安装旋转、图像未翻转且XY像素当量相同。内部采用极坐标展平 +
 * 多尺度有符号 Radon 变换 + 多视野全局三点共圆共识拟合，自动兼容过曝、
 * 亮场背光反转、反光车刀纹、弱对比度及双圆弧去边环工况。
 * RMS为四方向均方残差的等权平方根，不表示圆心绝对精度；半径是光学边缘半径。
 * @return WAFER_SUCCESS或现有WAFER_ERR_*；失败时非空result全部字段置NaN。
 */
WAFER_API int Wafer_FindFourViewEdgeCircle(
    const unsigned char** image_buffers,
    const double* stage_xy_mm,
    int width,
    int height,
    double pixel_size_um,
    WaferEdgeCircleResult* result
);

/** @brief 八视野结果，六个double共48字节；旧四视野结果结构不变。 */
typedef struct WaferEightViewEdgeCircleResult {
    double center_x_mm;
    double center_y_mm;
    double radius_mm;
    double rms_residual_um;
    double max_residual_um;
    double notch_angle_deg; /**< 相对轴-Y，向+X为正；缺口角度不可用时为NaN。 */
} WaferEightViewEdgeCircleResult;

/**
 * @brief 固定八视野外缘圆拟合与第7图notch方向计算；六参数。
 * @param image_buffers 恰好8个紧凑Mono8缓冲区，尺寸相同，同步只读。
 * 顺序0/1/2/3为四个对角，4为+X、5为-X、6为+Y、7为-Y（含notch）。
 * @param stage_xy_mm 恰好16个实际轴坐标X0,Y0,...,X7,Y7，mm；采图theta固定。
 * @param width 图像宽，至少512。
 * @param height 图像高，至少512。
 * @param pixel_size_um 统一XY像素当量um/px，有限正数。
 * @param result 必填；成功时圆心、半径、残差有效。角度须另外检查是否有限。
 * @details 沿用四图映射：X=Sx+(u-width/2)*scale，Y=Sy-(v-height/2)*scale。
 * 前7视野通过极坐标有符号 Radon 与全局共圆共识建立高精度基准圆，随后在View 7
 * 采用单侧平坦度加权与全局最优 Polar-DP（Viterbi）分离提取 Notch 轮廓，自动免疫过曝、
 * 亮场极性反转、车刀纹底座、激光字符、污渍划痕及去边环双圆弧；notch不参与圆拟合。
 * 第7图0.3~1.0mm径向深度截面至少3个具有唯一左右交点时，取中线角度中位数。
 * 无缺口/角度不可辨时仍可成功返回圆心，notch_angle_deg为NaN。
 * 失败时六个输出double全部NaN；RMS不是圆心绝对误差。
 */
WAFER_API int Wafer_FindEightViewEdgeCircle(
    const unsigned char** image_buffers,
    const double* stage_xy_mm,
    int width,
    int height,
    double pixel_size_um,
    WaferEightViewEdgeCircleResult* result
);

/**
 * @brief 单张规则点阵建立的固定视野畸变校正模板。
 *
 * 该结构体不含指针，可由 C# 按顺序布局直接保存和恢复。
 * 模板仅适用于 image_width × image_height 的 Mono8 图像。
 */
typedef struct WaferDotGridDistortionTemplate {
    /** @brief 建立模板时的图像宽度，单位：像素。 */
    int image_width;
    /** @brief 建立模板时的图像高度，单位：像素。 */
    int image_height;
    /**
     * @brief 从校正后输出坐标映射到原始输入 X 坐标的 10 个三阶多项式系数。
     * @details 系数项顺序：1、x、y、x2、xy、y2、x3、x2y、xy2、y3；x/y 为归一化输出坐标。
     */
    double output_to_input_x[WAFER_DOT_GRID_POLYNOMIAL_COEFFICIENT_COUNT];
    /**
     * @brief 从校正后输出坐标映射到原始输入 Y 坐标的 10 个三阶多项式系数。
     * @details 系数项顺序与 output_to_input_x 相同。
     */
    double output_to_input_y[WAFER_DOT_GRID_POLYNOMIAL_COEFFICIENT_COUNT];
    /** @brief 实际参与映射拟合的有效圆点数量。 */
    int detected_point_count;
    /** @brief 有效圆点的映射 RMS 残差，单位：像素。 */
    double rms_error_pixels;
} WaferDotGridDistortionTemplate;

/**
 * @brief 将 N 帧暗场 Mono8 图像合成为暗场背景噪声模板。
 * @param frame_buffers 包含 frame_count 个图像指针的数组；每帧长度为 width * height 字节。
 * @param frame_count 输入暗场图像帧数，必须大于 0。
 * @param out_dark_template 输出暗场模板缓冲区，由调用方分配 width * height 字节。
 * @param width 图像宽度，单位：像素。
 * @param height 图像高度，单位：像素。
 * @param method 合成方法：0=均值，1=中值，2=3 Sigma 剔除均值。
 * @return WAFER_SUCCESS 或 WAFER_ERR_* 错误码。
 */
WAFER_API int Wafer_CreateDarkFrameTemplate(
    const unsigned char** frame_buffers,
    int frame_count,
    unsigned char* out_dark_template,
    int width,
    int height,
    int method
);

/**
 * @brief 在一张 Mono8 图像中检测四个十字 Mark，并计算两条对角线的交点。
 * @param image_buffer 输入 Mono8 图像，长度为 width * height 字节。
 * @param width 图像宽度，单位：像素。
 * @param height 图像高度，单位：像素。
 * @param calculated_center_x 输出四个 Mark 对角线交点的 X 坐标。
 * @param calculated_center_y 输出四个 Mark 对角线交点的 Y 坐标。
 * @param result_bgr 输出 BGR 标注图缓冲区，由调用方分配 width * height * 3 字节。
 * @return WAFER_SUCCESS 或 WAFER_ERR_* 错误码。
 */
WAFER_API int Wafer_FindFourCrossMarkCenter(
    const unsigned char* image_buffer,
    int width,
    int height,
    double* calculated_center_x,
    double* calculated_center_y,
    unsigned char* result_bgr
);

/**
 * @brief 检测 Mono8 图像中黑色水平标定线的角度。
 * @param image_buffer 输入 Mono8 图像，长度为 width * height 字节。
 * @param width 图像宽度，单位：像素。
 * @param height 图像高度，单位：像素。
 * @param angle_degrees 输出角度，范围 [-90, 90)；从左向右向下倾斜为正。
 * @param result_bgr 输出 BGR 标注图缓冲区，由调用方分配 width * height * 3 字节。
 * @return WAFER_SUCCESS 或 WAFER_ERR_* 错误码。
 */
WAFER_API int Wafer_FindHorizontalLineAngle(
    const unsigned char* image_buffer,
    int width,
    int height,
    double* angle_degrees,
    unsigned char* result_bgr
);

/**
 * @brief 跨双视野大基线高精度水平标定线全局角度检测。
 * @note 适用于相机视野固定，机械轴仅在 X 方向移动大跨度距离分别拍摄左右两端视野的场景。
 *       结合 X 轴移动物理跨距与像面亚像素垂直落差，将测角精度提高 1~2 个数量级。
 * @param mono8_view1 视野 1 (最左端) Mono8 图像指针，长度 width * height 字节。
 * @param mono8_view2 视野 2 (最右端) Mono8 图像指针，长度 width * height 字节。
 * @param width 图像宽度，单位：像素 (如 4096)。
 * @param height 图像高度，单位：像素 (如 4096)。
 * @param stage_delta_x_mm 机械 X 轴从视野 1 到视野 2 移动的物理距离，单位：毫米 (mm，如 285.000)。
 * @param pixel_scale_y_um 垂直 Y 方向像元当量，单位：微米/像素 (um/px，如 0.9009，可直接由 9点标定输出)。
 * @param out_global_angle_deg 输出大基线超高精度全局角度，单位：度 (范围 [-90, 90))。
 * @param out_view1_angle_deg 可选输出视野 1 单图局部拟合角度 (度)；传 NULL 则不获取。
 * @param out_view2_angle_deg 可选输出视野 2 单图局部拟合角度 (度)；传 NULL 则不获取。
 * @param diagnostic_bgr 可选输出双视野联合对齐诊断拼接大图缓冲区 (3通道 BGR，大小为 diag_width * diag_height * 3 字节；传 NULL 表示不生成)。
 * @param diag_width 诊断大图宽度 (推荐 3000)。
 * @param diag_height 诊断大图高度 (推荐 1800)。
 * @return WAFER_SUCCESS 或 WAFER_ERR_* 错误码。
 */
WAFER_API int Wafer_FindTwoViewHorizontalLineAngle(
    const unsigned char* mono8_view1,
    const unsigned char* mono8_view2,
    int width,
    int height,
    double stage_delta_x_mm,
    double pixel_scale_y_um,
    double* out_global_angle_deg,
    double* out_view1_angle_deg,
    double* out_view2_angle_deg,
    unsigned char* diagnostic_bgr,
    int diag_width,
    int diag_height
);

/**
 * @brief 从一张规则圆点阵 Mono8 图建立固定视野畸变校正模板。
 * @param calibration_image_buffer 输入标定点阵 Mono8 图像，长度为 width * height 字节。
 * @param width 标定图宽度，单位：像素。
 * @param height 标定图高度，单位：像素。
 * @param grid_columns 期望点阵列数，必须不小于 2。
 * @param grid_rows 期望点阵行数，必须不小于 2。
 * @param point_spacing_mm 相邻圆点的物理间距，单位：mm，必须大于 0。
 * @param out_template 输出可保存、可复用的畸变校正模板。
 * @param result_bgr 输出 BGR 诊断图缓冲区，含圆心编号、理想网格与残差，长度为 width * height * 3 字节。
 * @return WAFER_SUCCESS 或 WAFER_ERR_* 错误码。
 */
WAFER_API int Wafer_CreateDotGridDistortionTemplate(
    const unsigned char* calibration_image_buffer,
    int width,
    int height,
    int grid_columns,
    int grid_rows,
    double point_spacing_mm,
    WaferDotGridDistortionTemplate* out_template,
    unsigned char* result_bgr
);

/**
 * @brief 结合 5 个视野图像缓冲区进行多视野畸变标定，生成单一全局标定模板。
 * @param image_buffers 包含 5 个图像指针的数组，顺序固定为：[中心, 左上, 左下, 右上, 右下]；每帧长度为 width * height 字节。
 * @param width 图像宽度，单位：像素。
 * @param height 图像高度，单位：像素。
 * @param grid_columns 标定板网格列数 (如 10)。
 * @param grid_rows 标定板网格行数 (如 10)。
 * @param point_spacing_mm 该倍率下标定板大圆物理间距，单位：毫米。
 * @param stage_step_mm 机台位移步长先验值，单位：毫米；若传 0.0 则由算法纯视觉自适应匹配。
 * @param out_template 输出单一全局畸变模板结构体指针。
 * @param result_bgr 输出 3*3 空间拓扑无损拼接 BGR 诊断大图缓冲区，尺寸为 (width * 3) * (height * 3)，所需长度为 (width * 3) * (height * 3) * 3 字节；传 NULL 表示不输出。
 * @return WAFER_SUCCESS 或 WAFER_ERR_* 错误码。
 */
WAFER_API int Wafer_CreateMultiViewDotGridDistortionTemplate(
    const unsigned char** image_buffers,
    int width,
    int height,
    int grid_columns,
    int grid_rows,
    double point_spacing_mm,
    double stage_step_mm,
    WaferDotGridDistortionTemplate* out_template,
    unsigned char* result_bgr
);

/**
 * @brief 从 5 个视野文件路径读取图像并进行多视野畸变标定，可直接保存诊断图。
 * @param file_paths 包含 5 个图像文件路径的数组，顺序固定为：[中心, 左上, 左下, 右上, 右下]；支持 Windows Unicode 中文路径。
 * @param grid_columns 标定板网格列数 (如 10)。
 * @param grid_rows 标定板网格行数 (如 10)。
 * @param point_spacing_mm 该倍率下标定板大圆物理间距，单位：毫米。
 * @param stage_step_mm 机台位移步长先验值，单位：毫米；若传 0.0 则由算法纯视觉自适应匹配。
 * @param out_template 输出单一全局畸变模板结构体指针；传 NULL 时不获取结构体。
 * @param save_diagnostic_image_path 诊断图保存路径；传 NULL 或空字符串时不保存。
 * @return WAFER_SUCCESS 或 WAFER_ERR_* 错误码。
 */
WAFER_API int Wafer_CreateMultiViewDotGridTemplateFromFiles(
    const char** file_paths,
    int grid_columns,
    int grid_rows,
    double point_spacing_mm,
    double stage_step_mm,
    WaferDotGridDistortionTemplate* out_template,
    const char* save_diagnostic_image_path
);

/**
 * @brief 使用同尺寸点阵畸变模板校正一张 Mono8 图像。
 * @param image_buffer 输入 Mono8 图像，长度为 width * height 字节。
 * @param width 输入图宽度，必须等于 distortion_template->image_width。
 * @param height 输入图高度，必须等于 distortion_template->image_height。
 * @param distortion_template 由 Wafer_CreateDotGridDistortionTemplate 得到或恢复的模板。
 * @param corrected_mono8 输出校正后的 Mono8 图像缓冲区，由调用方分配 width * height 字节。
 * @return WAFER_SUCCESS 或 WAFER_ERR_* 错误码。
 */
WAFER_API int Wafer_CorrectImageByDotGridTemplate(
    const unsigned char* image_buffer,
    int width,
    int height,
    const WaferDotGridDistortionTemplate* distortion_template,
    unsigned char* corrected_mono8
);

/**
 * @brief 将畸变标定模板保存到磁盘文件 (支持 .json 或 .bin 格式)。
 * @param file_path 保存文件路径；支持 Windows Unicode 中文路径。
 * @param distortion_template 待保存的标定模板指针。
 * @return WAFER_SUCCESS 或 WAFER_ERR_* 错误码。
 */
WAFER_API int Wafer_SaveDistortionTemplateToFile(
    const char* file_path,
    const WaferDotGridDistortionTemplate* distortion_template
);

/**
 * @brief 从磁盘文件加载畸变标定模板 (支持 .json 或 .bin 格式)。
 * @param file_path 标定文件路径；支持 Windows Unicode 中文路径。
 * @param out_template 输出恢复的标定模板指针。
 * @return WAFER_SUCCESS 或 WAFER_ERR_* 错误码。
 */
WAFER_API int Wafer_LoadDistortionTemplateFromFile(
    const char* file_path,
    WaferDotGridDistortionTemplate* out_template
);

/**
 * @brief 从文件路径读取 N 张暗场图，合成暗场模板，并可选保存模板图。
 * @param file_paths 包含 file_count 个图像文件路径的数组；支持 Windows Unicode 中文路径。
 * @param file_count 文件路径数量，必须大于 0。
 * @param save_output_path 模板保存路径；传 NULL 或空字符串时不保存文件。
 * @param method 合成方法：0=均值，1=中值，2=3 Sigma 剔除均值。
 * @return WAFER_SUCCESS 或 WAFER_ERR_* 错误码。
 */
WAFER_API int Wafer_CreateDarkFrameTemplateFromFiles(
    const char** file_paths,
    int file_count,
    const char* save_output_path,
    int method
);

/**
 * @brief 在 Mono8 图像中检测圆形目标，计算圆中心与图像几何中心的差值 (dx, dy)，并生成诊断标注图。
 * @param image_buffer 输入 Mono8 图像缓冲区，长度为 width * height 字节。
 * @param width 图像宽度，单位：像素。
 * @param height 图像高度，单位：像素。
 * @param offset_x 输出圆中心与图像中心的 X 差值 (circle_center_x - image_center_x)，单位：像素。
 * @param offset_y 输出圆中心与图像中心的 Y 差值 (circle_center_y - image_center_y)，单位：像素。
 * @param result_bgr 输出 BGR 诊断标注图缓冲区，由调用方分配 width * height * 3 字节。
 * @return WAFER_SUCCESS 或 WAFER_ERR_* 错误码。
 */
WAFER_API int Wafer_FindCircleCenterOffset(
    const unsigned char* image_buffer,
    int width,
    int height,
    double* offset_x,
    double* offset_y,
    unsigned char* result_bgr
);

/** @brief 平台旋转中心计算单次支持的最大采样点数。 */
#define WAFER_ROTATION_CENTER_MAX_POINTS 36

/**
 * @brief 平台旋转中心计算结果结构体
 */
typedef struct WaferPlatformRotationCenterResult {
    /** @brief 拟合平台旋转中心 X 坐标，单位：像素。 */
    double center_x;
    /** @brief 拟合平台旋转中心 Y 坐标，单位：像素。 */
    double center_y;
    /** @brief 拟合旋转偏心半径 R，单位：像素。 */
    double radius;
    /** @brief 全局 RMS 拟合几何残差，单位：像素。 */
    double rms_error;
    /** @brief 最大单点径向偏差，单位：像素。 */
    double max_error;
    /** @brief 实际成功识别并参与拟合的特征圆点数量。 */
    int valid_point_count;
    /** @brief 各特征圆点的 X 坐标 (最多支持 36 点)。 */
    double point_x[WAFER_ROTATION_CENTER_MAX_POINTS];
    /** @brief 各特征圆点的 Y 坐标 (最多支持 36 点)。 */
    double point_y[WAFER_ROTATION_CENTER_MAX_POINTS];
    /** @brief 各特征圆点的径向残差 (dist - R，最多支持 36 点)。 */
    double point_residual[WAFER_ROTATION_CENTER_MAX_POINTS];
} WaferPlatformRotationCenterResult;

/**
 * @brief 结合多张旋转图像计算载晶圆平台的旋转中心、偏心半径并生成全画幅诊断大图。
 * @param image_buffers 包含 image_count 个图像指针的数组；每帧长度为 width * height 字节。
 * @param image_count 输入图像帧数，必须大于等于 3（典型为 12 张）。
 * @param width 图像宽度，单位：像素。
 * @param height 图像高度，单位：像素。
 * @param out_result 输出平台旋转中心计算结果结构体指针。
 * @param result_bgr 输出全画幅 BGR 可视化诊断大图缓冲区，由调用方分配 width * height * 3 字节；传 NULL 表示不输出。
 * @return WAFER_SUCCESS 或 WAFER_ERR_* 错误码。
 */
WAFER_API int Wafer_CalculatePlatformRotationCenter(
    const unsigned char** image_buffers,
    int image_count,
    int width,
    int height,
    WaferPlatformRotationCenterResult* out_result,
    unsigned char* result_bgr
);

/**
 * @brief 从文件路径读取多张旋转图像计算载晶圆平台旋转中心，可直接保存全画幅诊断大图。
 * @param file_paths 包含 file_count 个图像文件路径的数组；支持 Windows Unicode 中文路径。
 * @param file_count 文件路径数量，必须大于等于 3（典型为 12 张）。
 * @param out_result 输出平台旋转中心计算结果结构体指针；传 NULL 时不获取结构体。
 * @param save_diagnostic_image_path 诊断大图保存路径；传 NULL 或空字符串时不保存。
 * @return WAFER_SUCCESS 或 WAFER_ERR_* 错误码。
 */
WAFER_API int Wafer_CalculatePlatformRotationCenterFromFiles(
    const char** file_paths,
    int file_count,
    WaferPlatformRotationCenterResult* out_result,
    const char* save_diagnostic_image_path
);

/**
 * @brief 反射率光电响应标定参数配置结构体
 */
typedef struct WaferReflectanceLutConfig {
    /** @brief 算法模式：0=分段阶梯死区模式(手绘图模式)，1=单调平滑样条模式(PCHIP) */
    int lut_mode;
    /** @brief 中心测量 ROI 宽度 (像素)，传 0 表示全图 */
    int roi_center_width;
    /** @brief 中心测量 ROI 高度 (像素)，传 0 表示全图 */
    int roi_center_height;
    /** @brief 目标基准值附近的死区半宽 (像素灰度级，推荐 5) */
    int deadband_width;
    /** @brief 4 阶反射率 (5%, 50%, 75%, 90%) 目标理想灰度 (如 13, 128, 192, 230) */
    double target_values[4];
} WaferReflectanceLutConfig;

/**
 * @brief 反射率光电响应标定结果结构体
 */
typedef struct WaferReflectanceLutResult {
    /** @brief 生成的 256 元素灰度映射查找表 (输出灰度 = lut[输入灰度]) */
    unsigned char lut[256];
    /** @brief 4 张标定图像实际统计提取到的波峰灰度值 */
    double measured_peaks[4];
    /** @brief 标定使用的 4 阶目标基准灰度值 */
    double target_values[4];
    /** @brief 校正前实测灰度与物理反射率的线性拟合优度 R^2 */
    double raw_linearity_r2;
    /** @brief 校正后目标灰度与物理反射率的线性拟合优度 R^2 */
    double corrected_linearity_r2;
} WaferReflectanceLutResult;

/**
 * @brief 结合 4 张已知反射率标定图 (5%, 50%, 75%, 90%) 标定计算 256 元素灰度映射 LUT，并可选生成高分辨率四合一工业诊断大图。
 * @param image_buffers 包含 4 张图像指针的数组；每帧长度为 width * height 字节 (顺序: 5%, 50%, 75%, 90%)。
 * @param width 图像宽度，单位：像素。
 * @param height 图像高度，单位：像素。
 * @param config 标定配置参数，传 NULL 时采用默认参数 (死区模式，中心 1000x1000 ROI，基准 13, 128, 192, 230)。
 * @param out_result 输出标定计算结果结构体指针，不能为空。
 * @param result_bgr 输出高分辨率四合一工业诊断大图缓冲区 (2048 * 1536 * 3 字节)；传 NULL 表示不输出。
 * @return WAFER_SUCCESS 或 WAFER_ERR_* 错误码。
 */
WAFER_API int Wafer_CalibrateReflectanceLut(
    const unsigned char** image_buffers,
    int width,
    int height,
    const WaferReflectanceLutConfig* config,
    WaferReflectanceLutResult* out_result,
    unsigned char* result_bgr
);

/**
 * @brief 从文件路径读取 4 张已知反射率标定图标定计算 LUT，并可选直接保存诊断大图。
 * @param file_paths 包含 4 个图像文件路径的数组 (顺序: 5%, 50%, 75%, 90%)。
 * @param config 标定配置参数，传 NULL 时采用默认参数。
 * @param out_result 输出标定结果结构体指针；传 NULL 时不获取。
 * @param save_diagnostic_image_path 诊断大图保存路径；传 NULL 或空字符串时不保存。
 * @return WAFER_SUCCESS 或 WAFER_ERR_* 错误码。
 */
WAFER_API int Wafer_CalibrateReflectanceLutFromFiles(
    const char** file_paths,
    const WaferReflectanceLutConfig* config,
    WaferReflectanceLutResult* out_result,
    const char* save_diagnostic_image_path
);

/**
 * @brief 结合 4 组已知反射率标定图 (每组输入 N 张重复拍摄图片) 标定计算 256 元素灰度映射 LUT。
 * 算法内部将 4 * images_per_group 张图片分为 4 组，每组求平均后再进行直方图波峰拟合。
 * @param image_buffers 包含 4 * images_per_group 张图像指针的数组；每帧长度为 width * height 字节。
 *                      排列顺序：前 N 张为 5%, 接下来 N 张为 50%, 接下来 N 张为 75%, 最后 N 张为 90%。
 * @param images_per_group 每组反射率下的重复拍摄图片张数 N (N >= 1)。
 * @param width 图像宽度，单位：像素。
 * @param height 图像高度，单位：像素。
 * @param config 标定配置参数，传 NULL 时采用默认参数。
 * @param out_result 输出标定计算结果结构体指针，不能为空。
 * @param result_bgr 输出高分辨率四合一工业诊断大图缓冲区 (2048 * 1536 * 3 字节)；传 NULL 表示不输出。
 * @return WAFER_SUCCESS 或 WAFER_ERR_* 错误码。
 */
WAFER_API int Wafer_CalibrateReflectanceLutMultiFrame(
    const unsigned char** image_buffers,
    int images_per_group,
    int width,
    int height,
    const WaferReflectanceLutConfig* config,
    WaferReflectanceLutResult* out_result,
    unsigned char* result_bgr
);



/**
 * @brief 使用 256 元素 LUT 对单张 Mono8 图像进行超高速查表线性化校正 (在线生产每帧耗时约 1~2ms)。
 * @param src_mono8 输入原始 Mono8 图像，长度为 width * height 字节。
 * @param width 图像宽度，单位：像素。
 * @param height 图像高度，单位：像素。
 * @param lut_256 包含 256 字节的 LUT 查找表指针。
 * @param dst_mono8 输出校正后的 Mono8 图像，由调用方分配 width * height 字节。
 * @return WAFER_SUCCESS 或 WAFER_ERR_* 错误码。
 */
WAFER_API int Wafer_ApplyLutToImage(
    const unsigned char* src_mono8,
    int width,
    int height,
    const unsigned char* lut_256,
    unsigned char* dst_mono8
);

/**
 * @brief 将 256 元素 LUT 查找表保存为配方文件 (支持 .lut、.csv)。
 */
WAFER_API int Wafer_SaveLutToFile(
    const char* file_path,
    const unsigned char* lut_256
);

/**
 * @brief 从配方文件中加载 256 元素 LUT 查找表。
 */
WAFER_API int Wafer_LoadLutFromFile(
    const char* file_path,
    unsigned char* lut_256
);

/* ========================================================================= */
/* 9. 9点标定（手眼/轴-像素标定，AxisPixelCalibration）与在线坐标转换        */
/* ========================================================================= */

/**
 * @brief 基于 9 张网格图像与初始步长配置执行 9 点手眼/轴-像素标定。
 * @note 内部根据 Mark_0 ~ Mark_8 顺时针/逆时针步进轨迹自动解算 2x3 仿射变换矩阵，
 *       评估亚像素残差，并可持久化输出配方 JSON 文件与综合高分辨率诊断大图。
 * @param mono8_buffers 9 张连续内存 Mono8 图像指针数组 (顺序必须为: Mark_0 ~ Mark_8)。
 * @param image_count 图像数量，固定为 9。
 * @param width 图像宽度，单位：像素 (如 4096)。
 * @param height 图像高度，单位：像素 (如 4096)。
 * @param initial_axis_x Mark_0 (中心基准点) 处机械轴绝对 X 坐标，单位：毫米 (mm，如 0.02905)。
 * @param initial_axis_y Mark_0 (中心基准点) 处机械轴绝对 Y 坐标，单位：毫米 (mm，如 83.58272)。
 * @param step_size_mm 单步移动步长，单位：毫米 (mm，如 1.65)。
 * @param output_calib_json_path 输出标定配方 JSON 文件路径 (传 NULL 或空字符串则不写盘)。
 * @param out_pixel_scale_x_um 可选输出 X 方向像元物理尺寸当量，单位：微米/像素 (um/px)；传 NULL 表示不获取。
 * @param out_pixel_scale_y_um 可选输出 Y 方向像元物理尺寸当量，单位：微米/像素 (um/px)；传 NULL 表示不获取。
 * @param diagnostic_bgr 可选输出综合诊断大图缓冲区 (3通道 BGR，大小为 diag_width * diag_height * 3 字节；传 NULL 表示不生成)。
 * @param diag_width 诊断图宽度 (如 3000)。
 * @param diag_height 诊断图高度 (如 2400)。
 * @return WAFER_SUCCESS 或 WAFER_ERR_* 错误码。
 */
WAFER_API int Wafer_CalibrateAxisPixelGrid(
    const unsigned char** mono8_buffers,
    int image_count,
    int width,
    int height,
    double initial_axis_x,
    double initial_axis_y,
    double step_size_mm,
    const char* output_calib_json_path,
    double* out_pixel_scale_x_um,
    double* out_pixel_scale_y_um,
    unsigned char* diagnostic_bgr,
    int diag_width,
    int diag_height
);

/**
 * @brief 在线生产高速坐标正变换 (像素坐标 -> 机械轴物理绝对坐标)。
 * @note 内部集成线程安全的基于文件修改时间戳的透明内存模型缓存，避免重复读盘，单次转换达纳秒级。
 * @param calib_json_path 标定配方 JSON 文件路径。
 * @param u 像面像素坐标 U。
 * @param v 像面像素坐标 V。
 * @param out_axis_x 输出物理轴 X 坐标，单位：毫米 (mm)。
 * @param out_axis_y 输出物理轴 Y 坐标，单位：毫米 (mm)。
 * @return WAFER_SUCCESS 或 WAFER_ERR_* 错误码。
 */
WAFER_API int Wafer_TransformPixelToAxis(
    const char* calib_json_path,
    double u,
    double v,
    double* out_axis_x,
    double* out_axis_y
);

/**
 * @brief 在线生产高速坐标逆变换 (机械轴物理绝对坐标 -> 像素坐标)。
 * @note 内部集成线程安全的基于文件修改时间戳的透明内存模型缓存，避免重复读盘，单次转换达纳秒级。
 * @param calib_json_path 标定配方 JSON 文件路径。
 * @param axis_x 物理轴 X 坐标，单位：毫米 (mm)。
 * @param axis_y 物理轴 Y 坐标，单位：毫米 (mm)。
 * @param out_u 输出像面像素坐标 U。
 * @param out_v 输出像面像素坐标 V。
 * @return WAFER_SUCCESS 或 WAFER_ERR_* 错误码。
 */
WAFER_API int Wafer_TransformAxisToPixel(
    const char* calib_json_path,
    double axis_x,
    double axis_y,
    double* out_u,
    double* out_v
);

/**
 * @brief 单张图像跨倍率无绝对阈值提取 9 点标定微标圆亚像素中心与半径。
 * @param mono8_buffer 输入 Mono8 灰度图像缓冲区，长度为 width * height 字节。
 * @param width 图像宽度，单位：像素。
 * @param height 图像高度，单位：像素。
 * @param out_center_x 输出微标圆心 X 像素坐标。
 * @param out_center_y 输出微标圆心 Y 像素坐标。
 * @param out_radius_px 可选输出微标圆亚像素半径，单位：像素；传 NULL 表示不获取。
 * @return WAFER_SUCCESS，或 WAFER_ERR_FEATURE_NOT_FOUND（无圆/超出视野），或其它 WAFER_ERR_* 错误码。
 */
WAFER_API int Wafer_DetectAxisCalibMarkerDot(
    const unsigned char* mono8_buffer,
    int width,
    int height,
    double* out_center_x,
    double* out_center_y,
    double* out_radius_px
);

/**
 * @brief 基于任意 >= 4 组图像与显式机械轴绝对坐标执行跨倍率鲁棒轴-像素标定。
 * @note 自动通过跨帧仿射共识与物理自检匹配同一物理主圆，自动忽略超出视野的无圆异常帧并拒绝辅助点阵误配。
 * @param mono8_buffers point_count 张同尺寸 Mono8 灰度图指针数组。
 * @param axis_xy_mm 恰好 2 * point_count 个机械轴绝对坐标 [X0, Y0, X1, Y1, ...]，单位：mm。
 * @param point_count 输入点位与图像数量，至少为 4（典型为 9）。
 * @param width 图像宽度，单位：像素。
 * @param height 图像高度，单位：像素。
 * @param output_calib_json_path 输出标定配方 JSON 文件路径（传 NULL 或空字符串时不写盘）。
 * @param out_pixel_scale_x_um 可选输出 X 方向像元物理当量（um/px）；传 NULL 表示不获取。
 * @param out_pixel_scale_y_um 可选输出 Y 方向像元物理当量（um/px）；传 NULL 表示不获取。
 * @param diagnostic_bgr 可选输出综合诊断大图缓冲区（3 通道 BGR，diag_width * diag_height * 3 字节；传 NULL 表示不生成）。
 * @param diag_width 诊断图宽度（如 3000）。
 * @param diag_height 诊断图高度（如 2400）。
 * @return WAFER_SUCCESS 或 WAFER_ERR_* 错误码。
 */
WAFER_API int Wafer_CalibrateAxisPixelPoints(
    const unsigned char** mono8_buffers,
    const double* axis_xy_mm,
    int point_count,
    int width,
    int height,
    const char* output_calib_json_path,
    double* out_pixel_scale_x_um,
    double* out_pixel_scale_y_um,
    unsigned char* diagnostic_bgr,
    int diag_width,
    int diag_height
);

/**
 * @brief 平场标定质量评估指标结构体
 */
typedef struct WaferFlatFieldMetrics {
    /** @brief 校正前全图非均匀度 Non-Uniformity (%) */
    double raw_nu;
    /** @brief 校正后全图非均匀度预测值 (%) */
    double corrected_nu;
    /** @brief 镜头角隅光学渐晕衰减率 (%)，即 1 - 四角均值 / 中心均值 */
    double vignetting;
} WaferFlatFieldMetrics;

/**
 * @brief 平场标定接口：输入多帧平场 Mono8 图像指针与暗场模板指针，计算全画幅 32 位浮点增益矩阵。
 * @param flat_buffers 包含 flat_count 个平场图像指针的数组；每帧为 Mono8，长度至少为 width * height 字节。
 * @param flat_count 输入平场图像帧数 (N >= 1)。
 * @param dark_template 暗场底噪模板指针 (Mono8，长度 width * height 字节)；传 NULL 表示不扣暗场。
 * @param width 图像宽度，单位：像素。
 * @param height 图像高度，单位：像素。
 * @param max_gain_clamp 增益截断上限 (防止边缘死点噪点爆炸，传 <=0.0 时默认取 3.5)。
 * @param out_gain_map 输出逐像素 32 位浮点增益矩阵指针 (由调用方预分配 width * height * sizeof(float) 字节)。
 * @param save_template_path 可选保存路径 (如 "D:/recipes/gain.tiff" 或 ".bin")；传 NULL 或空串时不保存。
 * @param out_metrics 可选输出质量指标；传 NULL 表示不获取。
 * @return WAFER_SUCCESS (0) 或 WAFER_ERR_* 错误码。
 * @note 内部固定策略：均值融合，自动取图像中心 1/4 区域 (width/2 * height/2) 净均值作为归一化基准。
 */
WAFER_API int Wafer_CalibrateFlatField(
    const unsigned char** flat_buffers,
    int flat_count,
    const unsigned char* dark_template,
    int width,
    int height,
    float max_gain_clamp,
    float* out_gain_map,
    const char* save_template_path,
    WaferFlatFieldMetrics* out_metrics
);

/**
 * @brief 实时平场校正接口：对单张 Mono8 图像执行暗场扣除与 32 位浮点增益矩阵映射。
 * @param input_image 输入原始待校正图像指针 (Mono8，长度 width * height 字节)。
 * @param output_image 输出校正后图像指针 (Mono8，由调用方预分配 width * height 字节，支持与 input_image 相同以原地校正)。
 * @param width 图像宽度，单位：像素。
 * @param height 图像高度，单位：像素。
 * @param dark_template 暗场底噪模板指针 (Mono8，长度 width * height 字节)；传 NULL 表示不扣暗场。
 * @param gain_map 32 位浮点平场增益矩阵指针 (长度 width * height 个 float)。
 * @return WAFER_SUCCESS (0) 或 WAFER_ERR_* 错误码。
 * @note 内部采用多核 OpenMP / SIMD 向量化加速，4096×4096 耗时稳定在 2.5ms 左右。
 */
WAFER_API int Wafer_ApplyFlatFieldCorrection(
    const unsigned char* input_image,
    unsigned char* output_image,
    int width,
    int height,
    const unsigned char* dark_template,
    const float* gain_map
);

/**
 * @brief 暗场-平场-LUT 一体化极速预处理流水线接口。
 * @details 在单次内存遍历循环中同时完成：
 *          1. 暗场底噪扣除 (net = in - dark)
 *          2. 平场增益校正 (val = net * gain)
 *          3. 灰度截断与四舍五入 (0~255)
 *          4. 反射率线性化 LUT 查表映射 (out = lut[val])
 *          单次访存直出最终图像，消除多步调用的中间缓冲区与 CPU 缓存频繁换出开销。
 * @param input_image 输入原始相机待校正图像指针 (Mono8，长度 width * height 字节)。
 * @param output_image 输出预处理完成图像指针 (Mono8，由调用方预分配 width * height 字节，支持与 input_image 相同以原地就地处理)。
 * @param width 图像宽度，单位：像素。
 * @param height 图像高度，单位：像素。
 * @param dark_template 暗场底噪模板指针 (Mono8，长度 width * height 字节)；传 NULL 表示不扣除暗场。
 * @param gain_map 32 位浮点平场增益矩阵指针 (长度 width * height 个 float)。
 * @param lut_256 256 字节灰度映射 LUT 表指针 (out = lut[val])；传 NULL 表示跳过 LUT 映射直接输出平场校正灰度。
 * @return WAFER_SUCCESS (0) 或 WAFER_ERR_* 错误码。
 * @note 内部采用多核 OpenMP / 向量化并行，支持原地就地操作。
 */
WAFER_API int Wafer_ApplyPreprocessPipeline(
    const unsigned char* input_image,
    unsigned char* output_image,
    int width,
    int height,
    const unsigned char* dark_template,
    const float* gain_map,
    const unsigned char* lut_256
);

#ifdef __cplusplus
}
#endif

#endif // WAFER_CALIB_C_API_H_
