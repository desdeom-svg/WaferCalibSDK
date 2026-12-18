# WaferDistortionCalib 模块接口与使用说明

> 本文档由 `WaferCalibSDK_C_API调用说明.md` 按当前模块接口范围抽取整理。

## 一、 通用约定与基础规范

### 1.1 图像格式与内存对齐

- **输入图像格式**：全算法模块均针对工业灰度相机设计，输入数据为标准 **Mono8**（灰度图，单通道 8 位，`CV_8UC1`），每个像素占用 1 字节。
- **图像行对齐与步长**：图像内存必须为连续紧凑存储，行步长（Step / Stride）固定等于图像宽度 `width`。
- **缓冲区大小分配**：
  - Mono8 输入/输出图像：缓冲区最小长度为 `width * height` 字节。
  - 普通单图诊断/标注彩色结果图（`result_bgr`）：缓冲区最小长度为 `width * height * 3` 字节，像素排列遵循标准 **BGR** 顺序（每个像素依次为 Blue、Green、Red）。
  - **5视野联合标定诊断大图 (`result_bgr`)**：因输出为 **3*3 空间拓扑无损拼接大图**，输出分辨率为 `(width * 3) * (height * 3)`，所需缓冲区最小长度为 **`(width * 3) * (height * 3) * 3` 字节**。
- **内存生命周期原则**：所有由接口传出的图像缓冲区、模板结构体均由**调用方（上层应用）预先分配与释放**。SDK 内部绝不在堆上为输出图像重新申请内存，杜绝内存泄漏隐患。

### 1.2 SDK 状态返回码

所有 C API 函数的整型返回值均表示执行状态：

| 错误码常量 | 数值 | 含义说明 | 上层应用排查与处理建议 |
|---|---:|---|---|
| `WAFER_SUCCESS` | 0 | 执行成功 | 可正常读取输出数据或输出图像。 |
| `WAFER_ERR_INVALID_PARAM` | 1 | 参数无效 | 检查是否传入了空指针（`IntPtr.Zero`）、负数宽高、不支持的算法模式或超出合法范围的参数。 |
| `WAFER_ERR_IMAGE_EMPTY` | 2 | 图像为空 | 检查图像指针是否为 NULL 或长度为 0。 |
| `WAFER_ERR_FORMAT_MISMATCH` | 3 | 尺寸或格式不匹配 | 确保校正图像尺寸与畸变模板中的 `image_width` / `image_height` 严格相等。 |
| `WAFER_ERR_FEATURE_NOT_FOUND` | 4 | 未识别到特征 | 标定板未入画、曝光过暗/过曝、对比度不足，或特征圆/十字被遮挡。 |
| `WAFER_ERR_FITTING_FAILED` | 5 | 几何数学拟合失败 | 有效特征点过少（少于 10 个），导致多项式或直线最小二乘求解奇异。 |
| `WAFER_ERR_FILE_IO` | 6 | 文件读写失败 | 检查目标路径是否存在、是否具备写入权限或配方文件是否已损坏。 |
| `WAFER_ERR_UNKNOWN` | 999 | 未分类异常 | 内部未捕获的严重异常，请检查底层运行日志。 |

> **调用准则**：在读取输出参数（如坐标、角度、校正图）之前，**必须首先断言返回值等于 0 (`WAFER_SUCCESS`)**。八视野接口另有部分结果约定：返回 0 表示圆心有效，角度仍须检查是否为有限数值，详见 11.4 节。

### 1.3 C# P/Invoke 原生互操作基类定义

在 C# 客户端项目中，建议统一封装一个名为 `WaferCalibNative.cs` 的静态互操作类（已剔除任何基于文件路径的接口，纯内存流交互）：

```csharp

using System;
using System.Runtime.InteropServices;

namespace WaferVisionSystem.Interop {
    /// <summary>
    /// WaferCalibSDK 原生 C API P/Invoke 声明类
    /// </summary>
    public static class WaferCalibNative {
        public const string DllName = "WaferCalibSDK.dll";

        // 状态码常量
        public const int WAFER_SUCCESS = 0;
        public const int WAFER_ERR_INVALID_PARAM = 1;
        public const int WAFER_ERR_IMAGE_EMPTY = 2;
        public const int WAFER_ERR_FORMAT_MISMATCH = 3;
        public const int WAFER_ERR_FEATURE_NOT_FOUND = 4;
        public const int WAFER_ERR_FITTING_FAILED = 5;
        public const int WAFER_ERR_FILE_IO = 6;
        public const int WAFER_ERR_UNKNOWN = 999;

        // 畸变多项式映射系数数量 (三阶 2D 多项式固定为 10)
        public const int PolynomialCoefficientCount = 10;

        /// <summary>
        /// 畸变校正模板结构体 (与 C 结构体 WaferDotGridDistortionTemplate 顺序和字节严格对齐)
        /// </summary>
        [StructLayout(LayoutKind.Sequential)]
        public struct WaferDotGridDistortionTemplate {
            public int ImageWidth;
            public int ImageHeight;

            [MarshalAs(UnmanagedType.ByValArray, SizeConst = PolynomialCoefficientCount)]
            public double[] OutputToInputX;

            [MarshalAs(UnmanagedType.ByValArray, SizeConst = PolynomialCoefficientCount)]
            public double[] OutputToInputY;

            public int DetectedPointCount;
            public double RmsErrorPixels;
        }

        // ================= 各业务功能接口 P/Invoke 声明 =================

        // 1. 暗场背景降噪
        [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
        public static extern int Wafer_CreateDarkFrameTemplate(
            IntPtr[] frameBuffers,
            int frameCount,
            IntPtr outDarkTemplate,
            int width,
            int height,
            int method
        );

        // 2. 四十字 Mark 对角线交点定位
        [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
        public static extern int Wafer_FindFourCrossMarkCenter(
            IntPtr imageBuffer,
            int width,
            int height,
            out double calculatedCenterX,
            out double calculatedCenterY,
            IntPtr resultBgr
        );

        // 3.1 水平标定线单视野角度检测
        [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
        public static extern int Wafer_FindHorizontalLineAngle(
            IntPtr imageBuffer,
            int width,
            int height,
            out double angleDegrees,
            IntPtr resultBgr
        );

        // 3.2 跨双视野大基线高精度水平标定线全局角度检测
        [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
        public static extern int Wafer_FindTwoViewHorizontalLineAngle(
            IntPtr mono8View1,
            IntPtr mono8View2,
            int width,
            int height,
            double stageDeltaXMm,
            double pixelScaleYUm,
            out double outGlobalAngleDeg,
            out double outView1AngleDeg,
            out double outView2AngleDeg,
            IntPtr diagnosticBgr,
            int diagWidth,
            int diagHeight
        );

        // 4.1 畸变校正 - 单视野点阵标定
        [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
        public static extern int Wafer_CreateDotGridDistortionTemplate(
            IntPtr calibrationImageBuffer,
            int width,
            int height,
            int gridColumns,
            int gridRows,
            double pointSpacingMm,
            ref WaferDotGridDistortionTemplate outTemplate,
            IntPtr resultBgr
        );

        // 4.2 畸变校正 - 5视野联合多点位点阵标定
        [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
        public static extern int Wafer_CreateMultiViewDotGridDistortionTemplate(
            IntPtr[] imageBuffers,
            int width,
            int height,
            int gridColumns,
            int gridRows,
            double pointSpacingMm,
            double stageStepMm,
            ref WaferDotGridDistortionTemplate outTemplate,
            IntPtr resultBgr
        );

        // 4.3 畸变校正 - 标定模板持久化保存到文件
        [DllImport(DllName, CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Ansi)]
        public static extern int Wafer_SaveDistortionTemplateToFile(
            string filePath,
            ref WaferDotGridDistortionTemplate distortionTemplate
        );

        // 4.4 畸变校正 - 从文件加载已标定的模板
        [DllImport(DllName, CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Ansi)]
        public static extern int Wafer_LoadDistortionTemplateFromFile(
            string filePath,
            ref WaferDotGridDistortionTemplate outTemplate
        );

        // 4.5 畸变校正 - 图像高速畸变校正 (生产在线)
        [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
        public static extern int Wafer_CorrectImageByDotGridTemplate(
            IntPtr imageBuffer,
            int width,
            int height,
            ref WaferDotGridDistortionTemplate distortionTemplate,
            IntPtr correctedMono8
        );

        // 5. 晶圆圆中心与图像中心差值
        [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
        public static extern int Wafer_FindCircleCenterOffset(
            IntPtr imageBuffer,
            int width,
            int height,
            out double offsetX,
            out double offsetY,
            IntPtr resultBgr
        );

        // 四视野晶圆外缘圆心：五个double，8字节对齐，总大小40字节
        [StructLayout(LayoutKind.Sequential, Pack = 8)]
        public struct WaferEdgeCircleResult {
            public double CenterXmm;
            public double CenterYmm;
            public double RadiusMm;
            public double RmsResidualUm;
            public double MaxResidualUm;
        }

        [DllImport(DllName, ExactSpelling = true,
            CallingConvention = CallingConvention.Cdecl)]
        public static extern int Wafer_FindFourViewEdgeCircle(
            [In, MarshalAs(UnmanagedType.LPArray, SizeConst = 4)]
            IntPtr[] imageBuffers,
            [In, MarshalAs(UnmanagedType.LPArray, SizeConst = 8)]
            double[] stageXYmm,
            int width,
            int height,
            double pixelSizeUm,
            out WaferEdgeCircleResult result
        );

        // 八视野晶圆外缘圆心与notch角度：六个double，共48字节
        [StructLayout(LayoutKind.Sequential, Pack = 8)]
        public struct WaferEightViewEdgeCircleResult {
            public double CenterXmm;
            public double CenterYmm;
            public double RadiusMm;
            public double RmsResidualUm;
            public double MaxResidualUm;
            public double NotchAngleDeg;
        }

        [DllImport(DllName, ExactSpelling = true,
            CallingConvention = CallingConvention.Cdecl)]
        public static extern int Wafer_FindEightViewEdgeCircle(
            [In, MarshalAs(UnmanagedType.LPArray, SizeConst = 8)]
            IntPtr[] imageBuffers,
            [In, MarshalAs(UnmanagedType.LPArray, SizeConst = 16)]
            double[] stageXYmm,
            int width,
            int height,
            double pixelSizeUm,
            out WaferEightViewEdgeCircleResult result
        );

        // 平台旋转中心最大支持点数
        public const int MaxRotationCenterPoints = 36;

        /// <summary>
        /// 平台旋转中心计算结果结构体 (与 C 结构体 WaferPlatformRotationCenterResult 内存对齐)
        /// </summary>
        [StructLayout(LayoutKind.Sequential)]
        public struct WaferPlatformRotationCenterResult {
            public double CenterX;
            public double CenterY;
            public double Radius;
            public double RmsError;
            public double MaxError;
            public int ValidPointCount;

            [MarshalAs(UnmanagedType.ByValArray, SizeConst = MaxRotationCenterPoints)]
            public double[] PointX;

            [MarshalAs(UnmanagedType.ByValArray, SizeConst = MaxRotationCenterPoints)]
            public double[] PointY;

            [MarshalAs(UnmanagedType.ByValArray, SizeConst = MaxRotationCenterPoints)]
            public double[] PointResidual;
        }

        // 6. 平台旋转中心计算
        [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
        public static extern int Wafer_CalculatePlatformRotationCenter(
            IntPtr[] imageBuffers,
            int imageCount,
            int width,
            int height,
            ref WaferPlatformRotationCenterResult outResult,
            IntPtr resultBgr
        );

        /// <summary>
        /// 反射率光电响应标定配置结构体
        /// </summary>
        [StructLayout(LayoutKind.Sequential)]
        public struct WaferReflectanceLutConfig {
            public int LutMode;              // 0: 分段阶梯死区模式; 1: 单调平滑样条模式(PCHIP)
            public int RoiCenterWidth;       // 中心测量 ROI 宽度 (像素)，0 表示全幅
            public int RoiCenterHeight;      // 中心测量 ROI 高度 (像素)，0 表示全幅
            public int DeadbandWidth;        // 死区半宽 (像素灰度级，默认 5)

            [MarshalAs(UnmanagedType.ByValArray, SizeConst = 4)]
            public double[] TargetValues;    // 目标物理基准灰度 [13, 128, 192, 230]
        }

        /// <summary>
        /// 反射率光电响应标定结果结构体
        /// </summary>
        [StructLayout(LayoutKind.Sequential)]
        public struct WaferReflectanceLutResult {
            [MarshalAs(UnmanagedType.ByValArray, SizeConst = 256)]
            public byte[] Lut;               // 256 元素灰度映射查找表

            [MarshalAs(UnmanagedType.ByValArray, SizeConst = 4)]
            public double[] MeasuredPeaks;   // 实测波峰灰度值

            [MarshalAs(UnmanagedType.ByValArray, SizeConst = 4)]
            public double[] TargetValues;    // 标定使用的目标基准值

            public double RawLinearityR2;    // 校正前非线性 R^2
            public double CorrectedLinearityR2; // 校正后线性 R^2
        }

        // 7. 反射率光电响应标定与 LUT 生成 (离线标定)
        [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
        public static extern int Wafer_CalibrateReflectanceLut(
            IntPtr[] imageBuffers,
            int width,
            int height,
            ref WaferReflectanceLutConfig config,
            ref WaferReflectanceLutResult outResult,
            IntPtr resultBgr
        );

        // 8. 单帧图像高速查表线性化校正 (在线生产, 每帧 ~0.5ms)
        [DllImport(DllName, CallingConvention = CallingConvention.Cdecl)]
        public static extern int Wafer_ApplyLutToImage(
            IntPtr srcMono8,
            int width,
            int height,
            byte[] lut256,
            IntPtr dstMono8
        );

        // 9. LUT 配方文件保存与载入
        [DllImport(DllName, CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Ansi)]
        public static extern int Wafer_SaveLutToFile(string filePath, byte[] lut256);

        [DllImport(DllName, CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Ansi)]
        public static extern int Wafer_LoadLutFromFile(string filePath, byte[] lut256);

        // 10. 9点标定计算 (极简接口：传入初始坐标与步长，直接输出 X/Y 像元物理当量，自动导出配方 JSON 与诊断大图)
        [DllImport(DllName, CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Ansi)]
        public static extern int Wafer_CalibrateAxisPixelGrid(
            IntPtr[] mono8Buffers,
            int imageCount,
            int width,
            int height,
            double initialAxisX,
            double initialAxisY,
            double stepSizeMm,
            string outputCalibJsonPath,
            out double outPixelScaleXUm,
            out double outPixelScaleYUm,
            IntPtr diagnosticBgr,
            int diagWidth,
            int diagHeight
        );

        // 11. 在线高速坐标正变换 (像素 -> 轴，底层基于修改时间戳透明内存缓存，无需管理句柄)
        [DllImport(DllName, CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Ansi)]
        public static extern int Wafer_TransformPixelToAxis(
            string calibJsonPath,
            double u,
            double v,
            out double outAxisX,
            out double outAxisY
        );

        // 12. 在线高速坐标逆变换 (轴 -> 像素，底层基于修改时间戳透明内存缓存，无需管理句柄)
        [DllImport(DllName, CallingConvention = CallingConvention.Cdecl, CharSet = CharSet.Ansi)]
        public static extern int Wafer_TransformAxisToPixel(
            string calibJsonPath,
            double axisX,
            double axisY,
            out double outU,
            out double outV
        );
    }
}
```

### 1.4 工业相机采集内存传递规范

在主流工业相机 SDK（如海康 MVS、大恒 Galaxy、巴斯勒 Pylon 等）的回调函数中，相机的原始数据指针为非托管指针 `IntPtr`。

- **零拷贝直传（推荐）**：可直接将相机回调提供的 `pFrameInfo.pBufAddr` 或 `IntPtr` 传入 `WaferCalibSDK`，无需通过 `Marshal.Copy` 复制到托管 `byte[]` 中，最大限度节省 CPU 内存带宽与 GC 压力。
- **托管数组传递**：若图像已在 C# `byte[]` 数组中，可使用 `GCHandle.Alloc(bytes, GCHandleType.Pinned)` 固定句柄后获取其指针，调用结束后必须调用 `handle.Free()` 释放。

---

---

## 五、 镜头畸变校正功能 (DistortionCorrection)

### 5.1 业务场景与技术架构

高倍率远心镜头与显微镜头普遍存在枕形、桶形光学畸变，导致图像边缘尺寸拉伸或压缩，严重影响亚微米级量测精度。

本 SDK 提供基于高阶二维多项式的反畸变模型：

- **单视野标定 (`Wafer_CreateDotGridDistortionTemplate`)**：适用于标定板尺寸大于相机视野（标定板能充满整个图像像面）的标准工况。
- **5视野联合标定 (`Wafer_CreateMultiViewDotGridDistortionTemplate`)**：适用于相机视野较大、标定板尺寸无法覆盖全视野的微观场景。在相机位置固定的前提下，通过载有标定板的平台平移至**左上、左下、右上、右下、中心** 5 个点位进行拍摄，由算法自动识别白圆与特征圆、对齐外参并联合优化，生成全局单一校正模板。

### 5.2 核心数据结构：WaferDotGridDistortionTemplate

```c

typedef struct WaferDotGridDistortionTemplate {
    int image_width;
    int image_height;
    double output_to_input_x[10];
    double output_to_input_y[10];
    int detected_point_count;
    double rms_error_pixels;
} WaferDotGridDistortionTemplate;
```

#### 字段物理意义

| 结构体字段 | 数据类型 | 物理含义 | 在线生产校正时是否使用 |
|---|---|---|:---:|
| `image_width` | `int` | 标定时的图像宽度（像素）。用于安全性校验，防止模板被错用于不同分辨率相机。 | **是** |
| `image_height` | `int` | 标定时的图像高度（像素）。 | **是** |
| `output_to_input_x[10]` | `double[10]` | 二维三阶反向映射多项式在 X 方向的 10 个解算系数。 | **是** |
| `output_to_input_y[10]` | `double[10]` | 二维三阶反向映射多项式在 Y 方向的 10 个解算系数。 | **是** |
| `detected_point_count` | `int` | 参与标定拟合的总有效特征圆点数。 | 否 (仅供记录) |
| `rms_error_pixels` | `double` | 标定点阵的全局均方根拟合残差（RMS Error，单位像素），用于评定镜头标定质量（一般应小于 0.25 像素）。 | 否 (仅供记录) |

> **数学多项式映射模型**：

> 设校正后输出归一化坐标为 $(u, v) \in [0, 1]^2$，则原始输入畸变坐标 $(x, y)$ 通过以下 10 项三阶多项式求得：

> $$x = a_0 + a_1 u + a_2 v + a_3 u^2 + a_4 uv + a_5 v^2 + a_6 u^3 + a_7 u^2v + a_8 uv^2 + a_9 v^3$$

> $$y = b_0 + b_1 u + b_2 v + b_3 u^2 + b_4 uv + b_5 v^2 + b_6 u^3 + b_7 u^2v + b_8 uv^2 + b_9 v^3$$

### 5.3 业务调用流程与设计逻辑 (离线标定 vs 在线生产)

工业产线视觉系统的工作流程严格划分为**离线标定阶段**与**在线高速生产校正阶段**：

```mermaid

flowchart TD
    subgraph Phase1["阶段一：离线标定工步 (设备组装 / 定期维保 / 换型时执行一次)"]
        A1[确定标定板与视野覆盖情况] --> B1{标定板能否充满视野?}
        B1 -- 能充满 --> C1[采集单张点阵图]
        C1 --> D1["Wafer_CreateDotGridDistortionTemplate\n(单视野标定)"]
        B1 -- 视野大/无法充满 --> C2["平台移动至左上、左下、右上、右下、中心 5 个点位采集 5 张图像"]
        C2 --> D2["Wafer_CreateMultiViewDotGridDistortionTemplate\n(5视野联合标定)"]
        D1 --> E1[生成全局唯一 WaferDotGridDistortionTemplate 模板]
        D2 --> E1
        E1 --> F1["Wafer_SaveDistortionTemplateToFile\n(持久化保存为配方文件 *.bin / *.json)"]
    end

    subgraph Phase2["阶段二：在线生产高速校正工步 (实时生产检测，持续高频执行)"]
        A2[产线启动 / 载入生产品种配方] --> B2["Wafer_LoadDistortionTemplateFromFile\n(从磁盘配方文件载入模板，耗时 < 1ms)"]
        B2 --> C3[相机连续触发拍照获取 Mono8 原始图像]
        C3 --> D3["Wafer_CorrectImageByDotGridTemplate\n(高速重映射校正，微秒级消除畸变)"]
        D3 --> E3[输出无畸变图像给后续高精度量测与对位模块]
        E3 --> C3
    end
```

#### 5 视野联合标定算法逻辑拆解

1. **高信噪比亚像素圆心提取**：采用顶帽变换（Top-Hat）消除大视场光照不均匀，结合轮廓重心与椭圆拟合，亚像素提取图像中发白大圆；
2. **中心标记圆自动识别与拓扑索引**：自动定位标定板第 101 个中心特征圆，自适应恢复完整的 $10 \times 10$ 点阵行列物理网格索引；
3. **SVD 外参刚体初值估计**：利用视野重叠区域的对应特征点集，通过 SVD 奇异值分解自动解算各视野相对于中心视野的刚体变换初值；
4. **全局非线性联合优化**：构建全像面特征点集合，以最小化像面重投影残差为目标，求解全局单一多项式模型；
5. **无损全画幅 3x3 拼接诊断图**：将 5 视野原图按照物理移动拓扑无损拼接入 3x3 大图中，各自独立标注圆点与网格编号，直观展示全像面边缘覆盖度。

### 5.4 接口定义与参数详解

#### 1. Wafer_CreateDotGridDistortionTemplate (单视野标定)

从单张规则圆点阵 Mono8 图像建立固定视野畸变校正模板。

```c

int Wafer_CreateDotGridDistortionTemplate(
    const unsigned char* calibration_image_buffer,
    int width,
    int height,
    int grid_columns,
    int grid_rows,
    double point_spacing_mm,
    WaferDotGridDistortionTemplate* out_template,
    unsigned char* result_bgr
);
```

| 参数名 | 传递方向 | 数据类型 | 说明 |
|---|---|---|---|
| `calibration_image_buffer` | 输入 | `const unsigned char*` | 标定点阵 Mono8 图像首地址，长度为 `width * height` 字节。 |
| `width` | 输入 | `int` | 图像宽度（像素）。 |
| `height` | 输入 | `int` | 图像高度（像素）。 |
| `grid_columns` | 输入 | `int` | 点阵网格列数（如 10）。 |
| `grid_rows` | 输入 | `int` | 点阵网格行数（如 10）。 |
| `point_spacing_mm` | 输入 | `double` | 相邻圆点的物理间距（单位：mm，例如 0.6 或 1.0）。 |
| `out_template` | 输出 | `WaferDotGridDistortionTemplate*` | 输出生成的畸变校正模板指针。 |
| `result_bgr` | 输出 | `unsigned char*` | 输出 BGR 诊断图缓冲区（`width * height * 3` 字节），传 NULL 表示不输出。 |

---

#### 2. Wafer_CreateMultiViewDotGridDistortionTemplate (5视野联合标定)

结合 5 个视野图像缓冲区进行多视野联合优化标定，生成全画幅单一全局标定模板。

```c

int Wafer_CreateMultiViewDotGridDistortionTemplate(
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
```

| 参数名 | 传递方向 | 数据类型 | 说明 |
|---|---|---|---|
| `image_buffers` | 输入 | `const unsigned char**` | 包含 5 个图像指针的数组，**顺序固定为：`[中心, 左上, 左下, 右上, 右下]`**。每个缓冲区大小为 `width * height` 字节。 |
| `width` | 输入 | `int` | 图像宽度（像素）。 |
| `height` | 输入 | `int` | 图像高度（像素）。 |
| `grid_columns` | 输入 | `int` | 标定板网格列数（通常为 10）。 |
| `grid_rows` | 输入 | `int` | 标定板网格行数（通常为 10）。 |
| `point_spacing_mm` | 输入 | `double` | 该倍率下标定板两圆物理间距（单位：mm，例如 1.5倍率为 1.0mm，5倍率为 0.6mm 等）。 |
| `stage_step_mm` | 输入 | `double` | 机台位移步长先验值（mm）。**若传 `0.0`，算法将启用全自动纯视觉拓扑自适应匹配**。 |
| `out_template` | 输出 | `WaferDotGridDistortionTemplate*` | 输出计算得到的全局单一畸变模板指针。 |
| `result_bgr` | 输出 | `unsigned char*` | 输出 **3*3 空间拓扑无损拼接 BGR 诊断大图**缓冲区，输出分辨率为 `(width * 3) * (height * 3)`，所需缓冲区最小长度为 **`(width * 3) * (height * 3) * 3` 字节**。中央为中心视野，四角对应机台 4 个边缘点位，各视野独立保留原图并标注自身圆点编号与残差，右侧集成全局标定汇总仪表盘。传 NULL 表示不输出。 |

---

#### 3. Wafer_SaveDistortionTemplateToFile (标定配方持久化保存)

将计算得到的模板保存到磁盘配方文件中。

```c

int Wafer_SaveDistortionTemplateToFile(
    const char* file_path,
    const WaferDotGridDistortionTemplate* distortion_template
);
```

| 参数名 | 传递方向 | 数据类型 | 说明 |
|---|---|---|---|
| `file_path` | 输入 | `const char*` | 目标文件路径（支持 Windows 包含中文字符的路径）。推荐扩展名为 `.bin`（紧凑二进制格式）或 `.json`（人类可读文本格式）。 |
| `distortion_template` | 输入 | `const WaferDotGridDistortionTemplate*` | 待保存的标定模板指针。 |

---

#### 4. Wafer_LoadDistortionTemplateFromFile (标定配方持久化载入)

从磁盘配方文件载入预先标定好的模板，耗时通常小于 1ms。

```c

int Wafer_LoadDistortionTemplateFromFile(
    const char* file_path,
    WaferDotGridDistortionTemplate* out_template
);
```

| 参数名 | 传递方向 | 数据类型 | 说明 |
|---|---|---|---|
| `file_path` | 输入 | `const char*` | 配方文件路径（支持 Windows 中文字符路径）。 |
| `out_template` | 输出 | `WaferDotGridDistortionTemplate*` | 接收读取数据的模板结构体指针。 |

---

#### 5. Wafer_CorrectImageByDotGridTemplate (图像实时高速畸变校正)

使用预先加载好的模板对在线相机采集的 Mono8 图像进行高速畸变消除。

```c

int Wafer_CorrectImageByDotGridTemplate(
    const unsigned char* image_buffer,
    int width,
    int height,
    const WaferDotGridDistortionTemplate* distortion_template,
    unsigned char* corrected_mono8
);
```

| 参数名 | 传递方向 | 数据类型 | 说明 |
|---|---|---|---|
| `image_buffer` | 输入 | `const unsigned char*` | 原始待校正 Mono8 图像指针，长度为 `width * height` 字节。 |
| `width` | 输入 | `int` | 图像宽度（像素），**必须等于 `distortion_template->image_width`**。 |
| `height` | 输入 | `int` | 图像高度（像素），**必须等于 `distortion_template->image_height`**。 |
| `distortion_template` | 输入 | `const WaferDotGridDistortionTemplate*` | 预先标定好的畸变模板指针。 |
| `corrected_mono8` | 输出 | `unsigned char*` | 调用方预先分配的校正后 Mono8 图像缓冲区，长度为 `width * height` 字节。 |

> [!TIP]
> **【2026-11-03 核心性能重大突破：实时校正提速至 5.7 ms】**
> - **原瓶颈分析**：早期版本在每次校正调用时，对图像每一个像素在线代数求解高阶二维多项式方程，面对 4096×4096（1600万像素）工业大图单帧耗时高达 2.5 ~ 4.8 秒，无法满足机台在线飞拍节拍要求；
> - **优化架构革新**：全面升级为“预计算逆向网格坐标映射表（Remap Look-Up Grid）+ 硬件加速空间双线性插值（`cv::remap` 与定点化优化）”。在标定或加载模板时，一次性预先解算并缓存浮点坐标网格，在线逐帧校正仅需极速查表重采样；
> - **实测基准数据**：在 4096×4096 Mono8 全画幅工业图像上，单帧实时校正耗时由 **数秒** 骤降至 **5.7 ms**（吞吐能力超 **175 fps**，完全消除在线飞拍瓶颈）；
> - **数学与几何保真度**：校正重投影残差 $< 0.0001\text{ px}$，与原离线高精度多项式结果保持几何级一致性。

---

### 5.5 C# 完整端到端调用示例

以下展示完整的 C# 工业控制集成逻辑（包含离线 5 视野标定、配方保存、在线配方载入与实时连续帧校正）：

```csharp

using System;
using System.IO;
using System.Runtime.InteropServices;
using WaferVisionSystem.Interop;

public class DistortionCorrectionPipeline {
    private WaferCalibNative.WaferDotGridDistortionTemplate _activeTemplate;
    private bool _isTemplateLoaded = false;

    /// <summary>
    /// 阶段一：离线 5 视野标定并保存配方文件
    /// </summary>
    public void RunMultiViewCalibrationAndSaveRecipe(
        IntPtr[] fiveViewBuffers, // 必须按顺序包含: [中心, 左上, 左下, 右上, 右下]
        int width,
        int height,
        string recipeSavePath
    ) {
        if (fiveViewBuffers == null || fiveViewBuffers.Length != 5) {
            throw new ArgumentException("必须严格提供 5 个视野的图像内存指针！");
        }

        var calibTemplate = new WaferCalibNative.WaferDotGridDistortionTemplate();
        // 注意：5视野联合标定输出的是 3*3 空间拓扑无损拼接诊断大图
        int diagWidth = width * 3;
        int diagHeight = height * 3;
        int bgrSize = diagWidth * diagHeight * 3;
        IntPtr diagnosticBgr = Marshal.AllocHGlobal(bgrSize);

        try {
            // 以 1.5 倍率为例，圆物理间距为 1.0 mm，机台步长传 0.0 由算法纯视觉自适应匹配
            int ret = WaferCalibNative.Wafer_CreateMultiViewDotGridDistortionTemplate(
                fiveViewBuffers,
                width,
                height,
                gridColumns: 10,
                gridRows: 10,
                pointSpacingMm: 1.0,
                stageStepMm: 0.0,
                ref calibTemplate,
                diagnosticBgr
            );

            if (ret != WaferCalibNative.WAFER_SUCCESS) {
                throw new Exception($"5 视野标定计算失败，错误码: {ret}");
            }

            Console.WriteLine($"标定成功！有效圆点数: {calibTemplate.DetectedPointCount}, 全局 RMS 残差: {calibTemplate.RmsErrorPixels:F4} 像素");

            // 保存配方文件到磁盘
            int saveRet = WaferCalibNative.Wafer_SaveDistortionTemplateToFile(recipeSavePath, ref calibTemplate);
            if (saveRet != WaferCalibNative.WAFER_SUCCESS) {
                throw new Exception($"标定模板保存配方失败，错误码: {saveRet}");
            }

            Console.WriteLine($"配方已成功持久化至: {recipeSavePath}");
        } finally {
            Marshal.FreeHGlobal(diagnosticBgr);
        }
    }

    /// <summary>
    /// 阶段二：在线生产 - 载入配方文件
    /// </summary>
    public void LoadRecipeForProduction(string recipePath) {
        if (!File.Exists(recipePath)) {
            throw new FileNotFoundException($"找不到指定的标定配方文件: {recipePath}");
        }

        _activeTemplate = new WaferCalibNative.WaferDotGridDistortionTemplate();
        int ret = WaferCalibNative.Wafer_LoadDistortionTemplateFromFile(recipePath, ref _activeTemplate);
        if (ret != WaferCalibNative.WAFER_SUCCESS) {
            throw new Exception($"载入畸变配方文件失败，错误码: {ret}");
        }

        _isTemplateLoaded = true;
        Console.WriteLine($"配方载入成功！分辨率: {_activeTemplate.ImageWidth}x{_activeTemplate.ImageHeight}, RMS: {_activeTemplate.RmsErrorPixels:F4} px");
    }

    /// <summary>
    /// 阶段二：在线生产 - 实时图像畸变高速校正 (相机每产生一帧调用一次)
    /// </summary>
    public void CorrectOnlineFrame(IntPtr rawCameraBuffer, IntPtr outCorrectedBuffer, int width, int height) {
        if (!_isTemplateLoaded) {
            throw new InvalidOperationException("生产前必须先载入有效的畸变标定配方！");
        }

        int ret = WaferCalibNative.Wafer_CorrectImageByDotGridTemplate(
            rawCameraBuffer,
            width,
            height,
            ref _activeTemplate,
            outCorrectedBuffer
        );

        if (ret != WaferCalibNative.WAFER_SUCCESS) {
            throw new Exception($"图像畸变校正失败，错误码: {ret}");
        }

        // outCorrectedBuffer 中已是平整、去除光学畸变的真实几何图像，可直接送入对位测量算法
    }
}
```

### 5.6 实测标定与校正效果展示

#### 1. 单视野标定与校正效果

| 单视野圆点识别与网格拓扑定位 | 单视野多项式反畸变校正后正交图像 |
|:---:|:---:|
| ![单视野点阵识别图](../测试数据与结果/distortion_single_detection.jpg) | ![单视野校正后正交图](../测试数据与结果/distortion_single_corrected.jpg) |
| *绿圈标出亚像素圆点，粉色方框标示中心索引基准点* | *经多项式逆变换校正后，点阵恢复严格正交网格，消除桶形畸变* |

#### 2. 5 视野多点位全画幅 3x3 拼接诊断图与校正效果

| 5 视野多点位无损拼接诊断大图 (左上/左下/右上/右下/中心) | 5 视野全局模型校正后全景正交效果图 |
|:---:|:---:|
| ![5视野3x3无损拼接诊断大图](../测试数据与结果/distortion_multiview_1.5x_diagnostic.jpg) | ![校正后全景正交图](../测试数据与结果/distortion_multiview_1.5x_corrected.jpg) |
| *3x3 空间拓扑大图：中央为中心视野，四角对应机台 4 个边缘点位，独立标注各视野圆点编号，右侧整合仪表盘* | *通过 5 视野联合约束，实现全画幅边缘无死角的高精度反畸变映射* |

---

---
