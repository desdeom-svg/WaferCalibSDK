# WaferAxisCalibAlign 模块接口与使用说明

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

## 三、 四十字 Mark 对角线交点定位功能 (MarkCenter)

### 3.1 业务场景与技术原理

在晶圆切割、划片、光刻与粗对准工步中，载片台四角或特定视场布置有四个高反差十字 Mark。为了建立晶圆全局坐标基准，需定位该四个十字 Mark 并计算其两组空间对角线的几何中心交点。

算法流程包含：

1. 自适应阈值分割与十字几何拓扑筛选；
2. 亚像素轮廓边缘提取与角点重心亚像素精定位；
3. 空间拓扑分配：自动识别左上、右上、左下、右下四个 Mark；
4. 求解对角线 $L_1(P_{TL}, P_{BR})$ 与 $L_2(P_{TR}, P_{BL})$ 的解析几何交点 $(C_x, C_y)$。

### 3.2 核心接口说明 (Wafer_FindFourCrossMarkCenter)

```c

int Wafer_FindFourCrossMarkCenter(
    const unsigned char* image_buffer,
    int width,
    int height,
    double* calculated_center_x,
    double* calculated_center_y,
    unsigned char* result_bgr
);
```

#### 参数详解

| 参数名 | 传递方向 | 数据类型 | 说明 |
|---|---|---|---|
| `image_buffer` | 输入 | `const unsigned char*` | 输入 Mono8 图像指针，长度为 `width * height` 字节。 |
| `width` | 输入 | `int` | 图像宽度（像素）。 |
| `height` | 输入 | `int` | 图像高度（像素）。 |
| `calculated_center_x` | 输出 | `double*` | 两对角线交点的亚像素 X 坐标（以图像左上角为原点）。 |
| `calculated_center_y` | 输出 | `double*` | 两对角线交点的亚像素 Y 坐标（以图像左上角为原点）。 |
| `result_bgr` | 输出 | `unsigned char*` | 输出 BGR 彩色标注图缓冲区（大小为 `width * height * 3` 字节），包含十字标记框、对角线与中心交点十字标注。传 NULL 表示不输出。 |

### 3.3 C# 调用代码示例

```csharp

using System;
using System.Runtime.InteropServices;
using WaferVisionSystem.Interop;

public class MarkCenterDemo {
    public static void LocateWaferMarkCenter(IntPtr imageBuffer, int width, int height) {
        int bgrSize = width * height * 3;
        IntPtr resultBgrPtr = Marshal.AllocHGlobal(bgrSize);

        try {
            int ret = WaferCalibNative.Wafer_FindFourCrossMarkCenter(
                imageBuffer,
                width,
                height,
                out double centerX,
                out double centerY,
                resultBgrPtr
            );

            if (ret != WaferCalibNative.WAFER_SUCCESS) {
                throw new Exception($"十字 Mark 定位失败，错误码: {ret}");
            }

            Console.WriteLine($"四十字 Mark 对角线交点亚像素坐标: X = {centerX:F3}, Y = {centerY:F3}");
            // 可将 resultBgrPtr 的 BGR 数据送入 UI 控件进行画面实时渲染呈现
        } finally {
            Marshal.FreeHGlobal(resultBgrPtr);
        }
    }
}
```

### 3.4 实测效果展示

| 输入晶圆四十字 Mark 图像 | 输出亚像素标注与对角线交点诊断图 |
|:---:|:---:|
| ![四十字Mark原图](../测试数据与结果/mark_center_input.jpg) | ![四十字Mark交点定位诊断图](../测试数据与结果/mark_center_output.jpg) |
| *含有 4 个高对比度十字标记点的晶圆微观原图* | *精确定位 4 个十字亚像素中心，绘制对角线并求出交点坐标* |

---

---

## 四、 水平标定线角度检测功能 (LineAngle)

### 4.1 业务场景与技术原理

半导体晶圆通常具备平边（Flat）或基准直边，机械手臂在抓取放置后存在微小旋转安装偏角 $\theta$。为了实现晶圆角度自动对正，需要高精度测量该参考直线的水平倾角。

算法通过高精度方向差分与自适应背景抑制提取直线上数百个亚像素边缘点，结合长程连通闭运算与成对中轴对称合成，输出物理角度值 $\theta$（角度精度优于 $\pm 0.005^\circ$）。

**算法多模态技术架构升级（2026-11-09 重大重构）**：
- **双极性垂直一维自适应高通滤波**：沿垂直方向估计局部平滑背景，消除大面积暗角与不均匀光照漂移，统一兼容暗线、亮线、暗带、亮带、弱刻痕及纯白瞄准十字线；
- **长程方向性形态学闭运算**：沿水平方向长程连接断裂微弱刻槽与划线，消除垂直杂斑；
- **密集骨架亚像素拟合**：密集提取骨架质心，通过最小二乘/M-估计拟合求取倾角与残差 RMSE；
- **成对伴随边缘对称中轴合成**：针对宽条带（如 100~200 像素宽的标定条），将其成对的上下边界合成对称几何物理中轴：{center} = \frac{1}{2}(y_{top} + y_{bottom})$，保证物理切点绝对无偏；
- **综合能量评分锁定主标定线**：融合有效跨度、对比度能量、长宽比与残差，精确锁定主标定线系。

**角度坐标系定义**：

- 范围：$[-90.0^\circ, 90.0^\circ)$；
- 水平基准：完美水平线角度为 $0.0^\circ$；
- 符号规则：直线从左至右**向下倾斜为正角度 ($+$)**，从左至右**向上翘起为负角度 ($-$)**。

### 4.2 核心接口说明 (Wafer_FindHorizontalLineAngle)

```c

int Wafer_FindHorizontalLineAngle(
    const unsigned char* image_buffer,
    int width,
    int height,
    double* angle_degrees,
    unsigned char* result_bgr
);
```

#### 参数详解

| 参数名 | 传递方向 | 数据类型 | 说明 |
|---|---|---|---|
| `image_buffer` | 输入 | `const unsigned char*` | 输入 Mono8 图像指针，长度为 `width * height` 字节。 |
| `width` | 输入 | `int` | 图像宽度（像素）。 |
| `height` | 输入 | `int` | 图像高度（像素）。 |
| `angle_degrees` | 输出 | `double*` | 检测到的直线水平偏角，单位为度（Degree）。 |
| `result_bgr` | 输出 | `unsigned char*` | 输出 BGR 彩色标注图缓冲区（`width * height * 3` 字节），包含采样边缘点集与拟合参考线。传 NULL 表示不输出。 |

### 4.3 C# 调用代码示例

```csharp

using System;
using System.Runtime.InteropServices;
using WaferVisionSystem.Interop;

public class LineAngleDemo {
    public static double MeasureWaferRotation(IntPtr imageBuffer, int width, int height) {
        int bgrSize = width * height * 3;
        IntPtr resultBgrPtr = Marshal.AllocHGlobal(bgrSize);

        try {
            int ret = WaferCalibNative.Wafer_FindHorizontalLineAngle(
                imageBuffer,
                width,
                height,
                out double angleDeg,
                resultBgrPtr
            );

            if (ret != WaferCalibNative.WAFER_SUCCESS) {
                throw new Exception($"水平线角度检测失败，错误码: {ret}");
            }

            Console.WriteLine($"检测到晶圆基准线倾角: {angleDeg:F4}° (旋转平台需反向补偿 {-angleDeg:F4}°)");
            return angleDeg;
        } finally {
            Marshal.FreeHGlobal(resultBgrPtr);
        }
    }
}
```

### 4.4 单视野实测效果展示

| 水平基准线提取与高精度角度检测诊断图 |
|:---:|
| ![水平标定线检测标注图](../测试数据与结果/line_angle_output.jpg) |
| *绿线为 RANSAC 鲁棒拟合直线，实时输出极小微米级倾角偏差* |

### 4.5 跨双视野大基线全局角度检测 (Wafer_FindTwoViewHorizontalLineAngle)

#### 4.5.1 业务场景与技术原理

在超高精度的半导体晶圆校平与旋转粗/精对位工序中，若仅使用单个局部视场（如 4096 像素，在约 $0.9009\ \mu\text{m/px}$ 像元下视场仅约 3.69 mm）来估算晶圆标定线角度，单像素采样跳动或边缘粗糙度会对角度带来约 $\pm 0.01^\circ \sim 0.03^\circ$ 的不确定度。

为了突破单视场的光学尺寸物理局限，本接口支持**大基线跨视场对准测角**：

1. **工作模式**：机台相机固定，机械载物台沿 X 轴方向平移大跨距物理行程（例如 $\Delta X_{\text{stage}} = 285.000\text{ mm}$），在标定板或晶圆上的同一条水平线上分别拍摄最左端起点【视野 1】与最右端终点【视野 2】；
2. **机台约束**：由于机台在此过程中 Y 轴保持静止锁定，因此**无需传入任何 Y 轴位移参数**；
3. **几何解算**：
   - 算法在视野 1 提取亚像素直线，求出其在图像中心列 $u_c = W/2$ 处的精确像面高度 $v_1$；
   - 算法在视野 2 提取亚像素直线，求出其在图像中心列 $u_c = W/2$ 处的精确像面高度 $v_2$；
   - 两视野中心测点之间的像面垂直落差为 $\Delta v = v_2 - v_1$（像素）；
   - 结合垂直方向像元当量 $s_y = \text{pixel\_scale\_y\_um} / 1000.0$（mm/px，可直接取自 9 点标定输出参数），换算得到物理世界垂直落差：

     $$\Delta Y_{\text{world}} = -(v_2 - v_1) \times \left(\frac{\text{pixel\_scale\_y\_um}}{1000.0}\right) \quad (\text{mm})$$

   - 结合机械 X 轴位移 $\Delta X_{\text{stage}}$（mm），解算超长基线下的全局绝对倾角：

     $$\Theta_{\text{global}} = \arctan\left(\frac{\Delta Y_{\text{world}}}{\Delta X_{\text{stage}}}\right) \times \frac{180}{\pi} \quad (\text{度})$$

     $$\Theta_{\text{arcmin}} = \Theta_{\text{global}} \times 60 \quad (\text{角分})$$

4. **精度增益**：

   基线跨度由单图视场 3.69 mm 扩展至 285 mm，**几何测角信噪比与抗像元离散误差能力提升了约 77 倍**！测角精度直接进入角秒/超微米级。

#### 4.5.2 核心接口说明 (Wafer_FindTwoViewHorizontalLineAngle)

```c

int Wafer_FindTwoViewHorizontalLineAngle(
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
```

#### 参数详解

| 参数名 | 传递方向 | 数据类型 | 说明 |
|---|---|---|---|
| `mono8_view1` | 输入 | `const unsigned char*` | 视野 1 (最左端起点) Mono8 图像指针，长度为 `width * height` 字节。 |
| `mono8_view2` | 输入 | `const unsigned char*` | 视野 2 (最右端终点) Mono8 图像指针，长度为 `width * height` 字节。 |
| `width` | 输入 | `int` | 图像宽度（像素，如 4096）。 |
| `height` | 输入 | `int` | 图像高度（像素，如 4096）。 |
| `stage_delta_x_mm` | 输入 | `double` | 机械 X 轴从视野 1 平移至视野 2 的物理位移绝对跨度（mm，如 285.000）。 |
| `pixel_scale_y_um` | 输入 | `double` | 像元垂直方向物理当量（微米/像素，如 0.9009，可直接由 9 点标定接口输出）。 |
| `out_global_angle_deg` | 输出 | `double*` | 输出：跨双视野大基线超高精度全局角度（度，范围 [-90, 90)）。 |
| `out_view1_angle_deg` | 输出 | `double*` | 可选输出：视野 1 单图局部拟合角度（度）；传 NULL 则忽略。 |
| `out_view2_angle_deg` | 输出 | `double*` | 可选输出：视野 2 单图局部拟合角度（度）；传 NULL 则忽略。 |
| `diagnostic_bgr` | 输出 | `unsigned char*` | 可选输出：双视野联合对齐综合诊断看板大图缓冲区（3 通道 BGR，大小为 `diag_width * diag_height * 3` 字节）；传 NULL 表示不生成，零耗时零开销。 |
| `diag_width` | 输入 | `int` | 诊断大图宽度（**推荐工业标准看板尺寸：3000**）。 |
| `diag_height` | 输入 | `int` | 诊断大图高度（**推荐工业标准看板尺寸：1800**）。 |

#### 4.5.3 C# 调用代码示例

```csharp

using System;
using System.Runtime.InteropServices;
using WaferVisionSystem.Interop;

public class TwoViewLineAngleDemo {
    public static void MeasureLongBaselineGlobalAngle(
        IntPtr view1Ptr, IntPtr view2Ptr, int width, int height) {

        // 工况参数：机械 X 轴移动 285 mm，像元 Y 当量 0.9009 um/px
        double stageDeltaXMm = 285.000;
        double pixelScaleYUm = 0.9009;

        // 诊断大图推荐尺寸：3000 x 1800 (BGR 3通道，约 16.2 MB)
        int diagWidth = 3000;
        int diagHeight = 1800;
        int diagBufferSize = diagWidth * diagHeight * 3;
        IntPtr diagBgrPtr = Marshal.AllocHGlobal(diagBufferSize);

        try {
            int ret = WaferCalibNative.Wafer_FindTwoViewHorizontalLineAngle(
                view1Ptr,
                view2Ptr,
                width,
                height,
                stageDeltaXMm,
                pixelScaleYUm,
                out double globalAngleDeg,
                out double view1AngleDeg,
                out double view2AngleDeg,
                diagBgrPtr,
                diagWidth,
                diagHeight
            );

            if (ret != WaferCalibNative.WAFER_SUCCESS) {
                throw new Exception($"双视野大基线标定线测角失败，错误码: {ret}");
            }

            double globalArcmin = globalAngleDeg * 60.0;
            Console.WriteLine($"[大基线测角成功]");
            Console.WriteLine($"  全局大基线直线角度: {globalAngleDeg:F4}° ({globalArcmin:F2} 角分)");
            Console.WriteLine($"  左端视野1单图角度:  {view1AngleDeg:F4}°");
            Console.WriteLine($"  右端视野2单图角度:  {view2AngleDeg:F4}°");
            Console.WriteLine($"  两端局部一致性偏差: {Math.Abs(view1AngleDeg - view2AngleDeg):F4}°");

            // 可将 diagBgrPtr 写入位图或送入工控大屏 PictureBox 显示
        } finally {
            Marshal.FreeHGlobal(diagBgrPtr);
        }
    }
}
```

### 4.6 双视野综合诊断看板大图 (3000 × 1800)

针对 4096×4096 高分辨率图像，直接并排（8192×4096）将产生高达 100MB 内存开销并引起工控界面渲染卡顿。本 SDK 精心打造了 **`3000 × 1800` 工业级宽屏全景综合看板**：

- **顶部 HUD 状态栏**：醒目绿色大字呈现全局角度与角分值、通过状态、两端单视野局部角度与一致性偏差；
- **主体双视口对比区**：
  - 左通道：展示视野 1 全景缩略图及直线走向 + 中心测点亚像素 1:1 ROI 特写图（标明 $v_1 = 2145.19\text{ px}$）；
  - 右通道：展示视野 2 全景缩略图及直线走向 + 中心测点亚像素 1:1 ROI 特写图（标明 $v_2 = 403.85\text{ px}$）；
  - 中间对齐桥：直观标尺与双向箭头展示垂直像面落差 $\Delta v = -1741.3\text{ px}$ 与物理落差 $\Delta Y = +1.569\text{ mm}$；
- **底部指标卡片区**：详细列出机械行程、像元分辨率当量、空间落差、解算公式展开与 77 倍基线信噪比增益。

| 跨双视野大基线水平标定线联合对齐综合诊断看板大图 (3000 × 1800) |
|:---:|
| ![双视野大基线标定线对齐看板大图](../测试数据与结果/two_view_line_angle_diag.jpg) |
| *实测 4096×4096 双视野解算：全局大基线角度 0.3154° (18.92 角分)，基线跨度 285mm，像面落差 -1741.35px* |

---

---

## 七、 平台旋转中心计算功能 (RotationCenter)

### 7.1 业务场景与旋转采样点数工程选型

在晶圆半导体制造与封装对位设备中，承载晶圆的真空吸盘或机械旋转平台在旋转时，其物理旋转轴心并不一定严格重合于相机的图像中心。为了建立机台旋转坐标系与相机视觉坐标系的精确映射关系，实现晶圆预对准（Pre-aligner）与旋转补偿，必须准确标定出**运动平台旋转中心在相机像素坐标系中的绝对坐标 $(C_x, C_y)$ 以及特征点的旋转偏心半径 $R$**。

标定作业流程为：将带有十字 Mark（交叉中心刻有高精度微标小圆，直径约 53 像素）的标准标定片吸附在平台上，相机视野固定。平台旋转一圈（360°），使十字 Mark 全程保持在视野内。

#### 旋转角度步长与采样点数的行业选型决策

针对用户关心的“数据量、精度、性能、行业做法”权衡，SDK 推荐并采用了 **12 个点（步长 $30^\circ$，即 $0^\circ, 30^\circ, \dots, 330^\circ$）** 的标定方案：

1. **几何约束与矩阵条件数**：根据平面圆几何定理，最少仅需 3 点即可确定一个圆，但在实际机械运转与光学成像中，3 点的几何条件数极差，任何微米级振动都会造成圆心剧烈偏移。采用 360° 全周均匀分布的 12 点，其最小二乘与特征值分解矩阵的条件数接近理想状态，彻底消除局部采样造成的奇异性。
2. **精度边际收益（$\frac{1}{\sqrt{N}}$ 定律）**：圆心估计的标准差随有效点数 $N$ 呈 $\sigma_{center} \propto \frac{\sigma_{point}}{\sqrt{N}}$ 衰减。
   - 当 $N=3$ 时，误差传递系数为 $0.577$；
   - 增加到 $N=12$ 时，误差迅速下降至 $0.288$（精度提升翻倍以上，残差压降至亚像素 1 像素以内）；
   - 若进一步增加到 24 点或 36 点，误差仅下降至 $0.204$ 或 $0.166$（提升幅度不足 0.1 像素），但机台启停旋转、图像曝光传输的总耗时将增加 2~3 倍。因此 **12 点是半导体与 AOI 行业公认的黄金平衡点**。
3. **抗干扰鲁棒性与离群容错**：在工业现场，晶圆或标定片表面可能偶发划痕、粉尘或强反光。12 点采样结合 SDK 内置的无偏 Taubin 几何圆拟合与自适应残差离群点剔除机制，即使有 1~2 帧受到严重干扰，算法仍能自动剔除异常点并精准输出，确保标定零失败。

#### 核心算法逻辑

1. **亚像素微标小圆高精度提取**：
   - 针对 12 张输入图像，通过自适应几何形态学滤波与连通域面积/长宽比多重约束，100% 滤除巨大的十字标定臂与杂散噪点；
   - 在十字交叉中心发射 72 条径向亚像素边缘搜索射线，通过高斯亚像素插值提取圆周边缘点集，结合 Taubin 闭式解拟合出各角度下微标小圆的物理中心 $(x_i, y_i)$，单点测量重复精度高达 $\pm 0.03\text{ px}$。
2. **全局旋转大圆无偏拟合**：
   - 采用 Taubin 散度最小化代数拟合闭式解，计算平台旋转中心 $(C_x, C_y)$ 与旋转半径 $R$；
   - 计算各采样点的径向偏差 $\Delta r_i = |(x_i - C_x)^2 + (y_i - C_y)^2|^{1/2} - R$ 及全局均方根误差 RMS；
   - 自动执行自适应离群点剔除并二次重拟合，输出最优平台旋转中心。
3. **高质感工业诊断大图生成**：
   - 渲染包含 12 个采样位置轨迹点、点位序号与坐标、微标小圆放大标注、大圆理论旋转圆弧轨迹、旋转中心精密十字准星；
   - 采用 **100 倍径向放大矢量线** 直观呈现亚像素级几何残差；
   - 绘制半透明磨砂质感的工业 HUD 数据看板，直观反馈所有核心参数。

---

### 7.2 核心数据结构：WaferPlatformRotationCenterResult

平台旋转中心计算结果结构体 `WaferPlatformRotationCenterResult` 定义如下（与 C# 的 `StructLayout(LayoutKind.Sequential)` 严格对齐）：

```c

#define WAFER_ROTATION_CENTER_MAX_POINTS 36

typedef struct WaferPlatformRotationCenterResult {
    double center_x;                                        // 拟合平台旋转中心 X 坐标 (像素)
    double center_y;                                        // 拟合平台旋转中心 Y 坐标 (像素)
    double radius;                                          // 拟合旋转偏心半径 R (像素)
    double rms_error;                                       // 全局 RMS 拟合残差 (像素)
    double max_error;                                       // 最大单点径向偏差 (像素)
    int valid_point_count;                                  // 实际成功识别并参与拟合的点数
    double point_x[WAFER_ROTATION_CENTER_MAX_POINTS];        // 各特征圆点的 X 坐标 (像素)
    double point_y[WAFER_ROTATION_CENTER_MAX_POINTS];        // 各特征圆点的 Y 坐标 (像素)
    double point_residual[WAFER_ROTATION_CENTER_MAX_POINTS]; // 各特征圆点的径向残差 (dist - R, 像素)
} WaferPlatformRotationCenterResult;
```

#### 字段说明

| 字段名称 | 类型 | 说明 |
|---|---|---|
| `center_x` | `double` | 平台物理旋转中心在相机像素系中的水平坐标 $C_x$（像素）。 |
| `center_y` | `double` | 平台物理旋转中心在相机像素系中的垂直坐标 $C_y$（像素）。 |
| `radius` | `double` | 十字微标中心相对于平台旋转中心的旋转偏心距离 $R$（像素）。 |
| `rms_error` | `double` | 全局均方根几何残差 $\sqrt{\frac{1}{N}\sum (r_i - R)^2}$（像素），优于 2.0 像素即为优质机械同心度。 |
| `max_error` | `double` | 所有有效采样点中的最大单点径向残差（像素）。 |
| `valid_point_count`| `int` | 成功定位并参与拟合的特征点数量（输入 12 张图时通常为 12）。 |
| `point_x` | `double[36]` | 记录每个有效采样点位微标小圆心的 X 坐标。 |
| `point_y` | `double[36]` | 记录每个有效采样点位微标小圆心的 Y 坐标。 |
| `point_residual` | `double[36]` | 记录每个采样点实际半径与拟合半径的差值，正值表示偏外，负值表示偏内。 |

---

### 7.3 核心接口说明 (Wafer_CalculatePlatformRotationCenter)

针对工业自动化机台纯内存采集交互，SDK 提供标准 C ABI 函数：

```c

int Wafer_CalculatePlatformRotationCenter(
    const unsigned char** image_buffers,
    int image_count,
    int width,
    int height,
    WaferPlatformRotationCenterResult* out_result,
    unsigned char* result_bgr
);
```

#### 参数详解

| 参数名 | 传递方向 | 数据类型 | 说明 |
|---|---|---|---|
| `image_buffers` | 输入 | `const unsigned char**` | 输入 Mono8 图像指针数组，共包含 `image_count` 个指针，每个指针指向大小为 `width * height` 字节的连续图像内存。 |
| `image_count` | 输入 | `int` | 输入图像帧数，必须大于等于 3（工业推荐且典型值为 12）。 |
| `width` | 输入 | `int` | 图像宽度（像素，如 4096）。 |
| `height` | 输入 | `int` | 图像高度（像素，如 4096）。 |
| `out_result` | 输出 | `WaferPlatformRotationCenterResult*` | 输出旋转中心及拟合质量分析结果结构体指针，不能为空。 |
| `result_bgr` | 输出 | `unsigned char*` | 输出全画幅 BGR 可视化诊断大图缓冲区，调用方需分配 `width * height * 3` 字节；传 NULL 表示不生成诊断大图以换取极限运行速度。 |

---

### 7.4 C# 调用代码示例

以下展示在 C# 客户端中使用相机采集的多帧图像内存计算平台旋转中心，并将全画幅诊断大图保存为位图的完整代码（无需文件磁盘中转）：

```csharp

using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;
using WaferVisionSystem.Interop;

public class PlatformRotationCenterService {
    /// <summary>
    /// 计算晶圆承载平台旋转中心 (内存流方式)
    /// </summary>
    /// <param name="frameBuffers">12 张连续旋转采集的 Mono8 图像非托管内存指针数组</param>
    /// <param name="width">图像宽度 (如 4096)</param>
    /// <param name="height">图像高度 (如 4096)</param>
    /// <param name="diagnosticSavePath">诊断大图保存路径，传 null 时不保存</param>
    public static WaferCalibNative.WaferPlatformRotationCenterResult CalibrateRotationCenter(
        IntPtr[] frameBuffers,
        int width,
        int height,
        string diagnosticSavePath = null) {

        if (frameBuffers == null || frameBuffers.Length < 3) {
            throw new ArgumentException("旋转中心计算至少需要 3 帧图像，推荐 12 帧！");
        }

        var result = new WaferCalibNative.WaferPlatformRotationCenterResult();
        int bgrSize = width * height * 3;
        IntPtr resultBgrPtr = IntPtr.Zero;

        if (!string.IsNullOrEmpty(diagnosticSavePath)) {
            resultBgrPtr = Marshal.AllocHGlobal(bgrSize);
        }

        try {
            int ret = WaferCalibNative.Wafer_CalculatePlatformRotationCenter(
                frameBuffers,
                frameBuffers.Length,
                width,
                height,
                ref result,
                resultBgrPtr
            );

            if (ret != WaferCalibNative.WAFER_SUCCESS) {
                throw new Exception($"平台旋转中心计算失败，错误码: {ret}");
            }

            Console.WriteLine("================ 平台旋转中心标定成功 ================");
            Console.WriteLine($"参与拟合点数: {result.ValidPointCount} / {frameBuffers.Length}");
            Console.WriteLine($"旋转中心坐标: ({result.CenterX:F2}, {result.CenterY:F2}) 像素");
            Console.WriteLine($"旋转偏心半径: {result.Radius:F2} 像素");
            Console.WriteLine($"拟合 RMS 残差: {result.RmsError:F4} 像素");
            Console.WriteLine($"最大径向偏差: {result.MaxError:F4} 像素");

            // 保存诊断大结果图
            if (resultBgrPtr != IntPtr.Zero && !string.IsNullOrEmpty(diagnosticSavePath)) {
                using (var bmp = new Bitmap(width, height, width * 3, PixelFormat.Format24bppRgb, resultBgrPtr)) {
                    bmp.Save(diagnosticSavePath, ImageFormat.Png);
                }
                Console.WriteLine($"全画幅诊断大图已成功保存至: {diagnosticSavePath}");
            }

            return result;
        } finally {
            if (resultBgrPtr != IntPtr.Zero) {
                Marshal.FreeHGlobal(resultBgrPtr);
            }
        }
    }
}
```

---

### 7.5 实测拟合大结果图展示

使用现场实测 12 张旋转图像（`Pos_0.bmp` ~ `Pos_330.bmp`，4096×4096 Mono8）生成的全画幅拟合大结果诊断图如下：

| 平台旋转中心 12 点大圆拟合全画幅诊断大图 |
|:---:|
| ![平台旋转中心大圆拟合图](../测试数据与结果/rotation_center_diagnostic.jpg) |
| *图解说明：<br>1. 青色虚线大圆为拟合得到的平台旋转轨迹圆弧，中心青色准星标出平台物理旋转中心 $(2228.18, 1718.25)$ 像素；<br>2. 12 个绿色同心圆标注各旋转角度下提取到的微标小圆亚像素中心及其测量圆弧；<br>3. 黄色放射线标出各点相对旋转中心的径向残差（经 100 倍放大，直观呈现亚像素微小偏差）；<br>4. 右上角半透明 HUD 仪表盘实时展示总点数、中心坐标、半径、RMS 残差与最大偏差。* |

---

---

## 九、 9点标定与在线坐标转换功能 (AxisPixelCalibration)

### 9.1 业务场景与走位轨迹拓扑推导

在晶圆微观检测设备（如“谷神星”系列）中，高精度物理运动台（XY Table）承载晶圆，定倍率显微物镜与高分辨率工业相机（如 4096×4096 Mono8）用于成像。

为了实现视觉引导对位（如将晶圆上的缺陷/特征点精准移动到视场中心）、物理量测（将像素距离换算为微米）以及多视场拼接，必须精确标定**相机图像坐标系（Pixel $(u, v)$）**与**机械轴运动坐标系（Axis $(X, Y)$）**之间的映射关系。

#### 9.1.1 9点微标图像亚像素特征提取实测数据

针对实际采集的 9 张 4096×4096 图像（位于 `D:\images\谷神星\标准化\AxisPixelCalibration\Mark_0.bmp` ~ `Mark_8.bmp`），算法通过高精度径向梯度边缘拟合微标小圆亚像素中心，实测数据如下：

| 图像序号 | 像面像素坐标 $(u, v)$ | 微标圆半径 (px) | 相对 Mark_0 偏移 $(\Delta u, \Delta v)$ | 视场拓扑方位 | 网格相对偏置 $(\Delta k_x, \Delta k_y)$ |
| :--- | :--- | :--- | :--- | :--- | :--- |
| **Mark_0** | **(2051.95, 2039.01)** | 26.77 | $(0.00, 0.00)$ | **中心基准点 (Center)** | $(0, 0)$ |
| **Mark_1** | **(218.01, 2034.75)** | 26.79 | $(-1833.93, -4.26)$ | **正西 (West / Left)** | $(-1, 0)$ |
| **Mark_2** | **(214.44, 3868.25)** | 26.72 | $(-1837.51, +1829.23)$ | **西南 (South-West / Bot-Left)** | $(-1, +1)$ |
| **Mark_3** | **(2046.20, 3869.87)** | 26.66 | $(-5.75, +1830.86)$ | **正南 (South / Bot)** | $(0, +1)$ |
| **Mark_4** | **(3879.62, 3873.13)** | 26.82 | $(+1827.68, +1834.12)$ | **东南 (South-East / Bot-Right)** | $(+1, +1)$ |
| **Mark_5** | **(3883.65, 2041.30)** | 26.88 | $(+1831.70, +2.29)$ | **正东 (East / Right)** | $(+1, 0)$ |
| **Mark_6** | **(3888.26, 210.47)** | 26.53 | $(+1836.32, -1828.54)$ | **东北 (North-East / Top-Right)** | $(+1, -1)$ |
| **Mark_7** | **(2054.85, 207.77)** | 26.68 | $(+2.90, -1831.25)$ | **正北 (North / Top)** | $(0, -1)$ |
| **Mark_8** | **(223.52, 204.08)** | 26.79 | $(-1828.42, -1834.93)$ | **西北 (North-West / Top-Left)** | $(-1, -1)$ |

#### 9.1.2 运动轨迹与拓扑规律推导

分析相邻图片之间的运动位移：

- $0 \to 1$: $\Delta u = -1833.93\text{ px}, \Delta v = -4.26\text{ px} \implies$ **纯向西移动 1 步 (1833.93 px)**
- $1 \to 2$: $\Delta u = -3.58\text{ px}, \Delta v = +1833.49\text{ px} \implies$ **纯向南移动 1 步 (1833.50 px)**
- $2 \to 3$: $\Delta u = +1831.76\text{ px}, \Delta v = +1.62\text{ px} \implies$ **纯向东移动 1 步 (1831.76 px)**
- $3 \to 4$: $\Delta u = +1833.43\text{ px}, \Delta v = +3.26\text{ px} \implies$ **纯向东移动 1 步 (1833.43 px)**
- $4 \to 5$: $\Delta u = +4.02\text{ px}, \Delta v = -1831.83\text{ px} \implies$ **纯向北移动 1 步 (1831.83 px)**
- $5 \to 6$: $\Delta u = +4.61\text{ px}, \Delta v = -1830.83\text{ px} \implies$ **纯向北移动 1 步 (1830.84 px)**
- $6 \to 7$: $\Delta u = -1833.41\text{ px}, \Delta v = -2.71\text{ px} \implies$ **纯向西移动 1 步 (1833.41 px)**
- $7 \to 8$: $\Delta u = -1831.33\text{ px}, \Delta v = -3.68\text{ px} \implies$ **纯向西移动 1 步 (1831.33 px)**

**拓扑走位结论**：

1. **外周环绕闭环轨迹**：运动台以**中心 Mark_0 为基准出发，逆时针沿 8 邻域外周连续单步环绕扫描**（Perimeter Loop 轨迹）：

   `中心(0) -> 西(1) -> 西南(2) -> 南(3) -> 东南(4) -> 东(5) -> 东北(6) -> 北(7) -> 西北(8)`；

2. **曼哈顿单步极短行程**：相邻图片每一次步进的物理移动距离**严格恒定为单个步长（$1.65\text{ mm}$，像素跨度 $1832 \pm 2\text{ px}$）**。无对角线斜跳，无长行程回退，运动平稳性最优；
3. **像元物理尺寸**：

   $$Scale \approx \frac{1.65\text{ mm}}{1831.5\text{ px}} \approx 0.0009009\text{ mm/px} = 0.9009\ \mu\text{m/pixel}$$

---

### 9.2 业务调用流程与极简设计逻辑 (无句柄透明缓存)

针对上层 C# 及工业自动化平台调用的便捷性与高可靠性要求，本 SDK 的 9 点标定模块采用**极简无状态架构**：

```mermaid

graph TD
    subgraph 离线标定阶段 (标定片微标采集)
        A1[运动台按 0->1->...->8 走位采集 9 张图片] --> A2[调用 Wafer_CalibrateAxisPixelGrid 一键解算]
        A2 --> A3[自动输出标准 JSON 配方文件与综合诊断大图]
    end

    subgraph 在线生产阶段 (无句柄高速对位，耗时 < 50us)
        B1[视觉识别像面像素坐标 u, v] --> B2[调用 Wafer_TransformPixelToAxis 传入配方路径与 u, v]
        B2 --> B3[SDK 内部透明内存缓存: 首次按需载入 / 文件更新自动热重载]
        B3 --> B4[极速仿射矩阵计算，输出物理绝对轴坐标 X, Y]
        B5[已知 CAD 物理轴坐标 X, Y] --> B6[调用 Wafer_TransformAxisToPixel 传入配方路径与 X, Y]
        B6 --> B7[极速仿射逆矩阵计算，输出像面像素坐标 u, v]
    end
```

#### 极简化设计核心优势：

1. **零句柄生命周期维护**：完全去除 `WaferAxisPixelCalibHandle` 及其创建（`Load`）与释放（`Destroy`），彻底规避由 C# 垃圾回收（GC）延迟或忘记调用释放导致的非托管内存泄漏；
2. **零复杂配置结构体交互**：C# 侧无需定义任何复杂的配置或结果映射结构体，标定主接口直接以 `double initial_axis_x`, `double initial_axis_y`, `double step_size_mm` 等基础类型平铺传参；
3. **线程安全的高性能透明内存缓存**：
   - 坐标变换接口只接收标定配方文件路径 `calib_json_path`；
   - 底层内部使用全局线程安全的 `std::unordered_map` 缓存仿射正逆系数；
   - 自动检测配方文件的磁盘最后修改时间戳（`last_write_time`）。当配方未被修改时，直接在内存完成仿射乘加（单次耗时微秒级，无磁盘 I/O）；当机台重新标定并覆写 JSON 文件时，缓存无感自动热更新。

---

### 9.3 核心接口说明 (极简 3 接口参数详解)

#### 1. Wafer_CalibrateAxisPixelGrid (9点网格标定主接口)

```c

int Wafer_CalibrateAxisPixelGrid(
    const unsigned char** mono8_buffers, // 9 张连续内存 Mono8 图像指针数组 (顺序: Mark_0 ~ Mark_8)
    int image_count,                     // 图像数量，固定为 9
    int width,                           // 图像宽度 (如 4096)
    int height,                          // 图像高度 (如 4096)
    double initial_axis_x,               // Mark_0 处机械轴绝对 X 坐标 (mm，如 0.02905)
    double initial_axis_y,               // Mark_0 处机械轴绝对 Y 坐标 (mm，如 83.58272)
    double step_size_mm,                 // 单步移动步长 (mm，如 1.65)
    const char* output_calib_json_path,  // 输出标定配方 JSON 文件路径 (传 NULL 则不写盘)
    double* out_pixel_scale_x_um,        // 输出 X 方向像元物理尺寸当量 (um/px，传 NULL 表示不获取)
    double* out_pixel_scale_y_um,        // 输出 Y 方向像元物理尺寸当量 (um/px，传 NULL 表示不获取)
    unsigned char* diagnostic_bgr,       // 输出综合诊断图缓冲区 (3000x2400x3 字节，传 NULL 表示不生成)
    int diag_width,                      // 诊断图宽度 (如 3000)
    int diag_height                      // 诊断图高度 (如 2400)
);
```

- **功能**：输入 9 张 Mono8 图像及初始参数，自动识别小圆亚像素中心，推导并拟合仿射变换矩阵，直接输出 X 与 Y 方向的像元物理尺寸当量，保存标定 JSON 配方并渲染综合诊断大图。
- **返回值**：`WAFER_SUCCESS (0)` 或对应错误码。

#### 2. Wafer_TransformPixelToAxis (在线生产高速坐标正变换)

```c

int Wafer_TransformPixelToAxis(
    const char* calib_json_path, // 标定配方 JSON 文件路径
    double u,                    // 像面像素坐标 U
    double v,                    // 像面像素坐标 V
    double* out_axis_x,          // 输出物理轴 X 坐标 (mm)
    double* out_axis_y           // 输出物理轴 Y 坐标 (mm)
);
```

- **功能**：根据指定的标定配方，将像面像素坐标快速换算为物理轴绝对坐标（视觉引导运动台精准移动对位）。
- **性能**：内部透明缓存，调用耗时 $< 50\ \mu\text{s}$。

#### 3. Wafer_TransformAxisToPixel (在线生产高速坐标逆变换)

```c

int Wafer_TransformAxisToPixel(
    const char* calib_json_path, // 标定配方 JSON 文件路径
    double axis_x,               // 物理轴 X 坐标 (mm)
    double axis_y,               // 物理轴 Y 坐标 (mm)
    double* out_u,               // 输出像面像素坐标 U
    double* out_v                // 输出像面像素坐标 V
);
```

- **功能**：根据指定的标定配方，将已知物理 CAD 坐标反算预测到相机视场像素坐标。
- **性能**：内部透明缓存，调用耗时 $< 50\ \mu\text{s}$。

---

### 9.4 C# 调用代码示例 (纯内存流与在线对位)

```csharp

using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;
using WaferVisionSystem.Interop;

public class AxisPixelCalibrationService {
    /// <summary>
    /// 离线阶段：通过 9 张相机图像内存流执行 9 点标定，并一键保存配方与诊断大图
    /// </summary>
    public static void CalibrateAndSaveRecipe(IntPtr[] mono8Buffers, int width, int height, string recipeJsonPath, string diagBmpPath) {
        double initialAxisX = 0.02905;
        double initialAxisY = 83.58272;
        double stepSizeMm = 1.65;

        int diagW = 3000;
        int diagH = 2400;
        int diagSize = diagW * diagH * 3;
        IntPtr diagPtr = Marshal.AllocHGlobal(diagSize);

        double pixelScaleXUm = 0.0;
        double pixelScaleYUm = 0.0;

        try {
            // 一键调用 9 点标定主接口 (直接返回 X/Y 像素物理当量)
            int ret = WaferCalibNative.Wafer_CalibrateAxisPixelGrid(
                mono8Buffers, 9, width, height,
                initialAxisX, initialAxisY, stepSizeMm,
                recipeJsonPath,
                out pixelScaleXUm, out pixelScaleYUm,
                diagPtr, diagW, diagH
            );

            if (ret != WaferCalibNative.WAFER_SUCCESS) {
                throw new Exception($"9点标定计算失败，错误码: {ret}");
            }

            Console.WriteLine($"9点标定成功，已自动保存配方至: {recipeJsonPath}");
            Console.WriteLine($"  直接输出像元物理当量: X = {pixelScaleXUm:F4} um/px, Y = {pixelScaleYUm:F4} um/px");

            // 保存高分辨率综合诊断大图
            using (var bmp = new Bitmap(diagW, diagH, diagW * 3, PixelFormat.Format24bppRgb, diagPtr)) {
                bmp.Save(diagBmpPath, ImageFormat.Png);
            }
        } finally {
            Marshal.FreeHGlobal(diagPtr);
        }
    }

    /// <summary>
    /// 在线生产阶段：直接传配方路径执行超高速坐标转换（无句柄维护，透明高速缓存）
    /// </summary>
    public static void ProductionAlignmentDemo(string recipeJsonPath) {
        // 假设相机在像面 (2500.0, 1800.0) 处检测到晶圆目标特征点
        double targetPixelU = 2500.0;
        double targetPixelV = 1800.0;

        // 1. 像面像素坐标 -> 机械轴物理绝对坐标 (引导对位)
        double axisX = 0.0, axisY = 0.0;
        int ret = WaferCalibNative.Wafer_TransformPixelToAxis(
            recipeJsonPath, targetPixelU, targetPixelV, out axisX, out axisY
        );
        if (ret != WaferCalibNative.WAFER_SUCCESS) {
            throw new Exception($"像素转物理轴坐标失败，错误码: {ret}");
        }
        Console.WriteLine($"视觉引导对位目标轴坐标: X = {axisX:F5} mm, Y = {axisY:F5} mm");

        // 2. 机械轴物理绝对坐标 -> 像面像素坐标 (反投视场)
        double reprojectU = 0.0, reprojectV = 0.0;
        ret = WaferCalibNative.Wafer_TransformAxisToPixel(
            recipeJsonPath, axisX, axisY, out reprojectU, out reprojectV
        );
        if (ret != WaferCalibNative.WAFER_SUCCESS) {
            throw new Exception($"物理轴转像素坐标失败，错误码: {ret}");
        }
        Console.WriteLine($"反向投影像素坐标: U = {reprojectU:F2}, V = {reprojectV:F2}");
    }
}
```

---

### 9.5 实测标定与综合诊断大图展示

使用标定片实测 9 张图像（4096×4096 Mono8，起始轴 $(0.02905, 83.58272)$，步长 $1.65\text{ mm}$）输出的 $3000 \times 2400$ 工业级综合诊断看板如下：

| 晶圆检测平台 9 点手眼/轴-像素标定综合工业诊断大图 |
|:---:|
| ![9点标定综合诊断大图](../测试数据与结果/axis_pixel_calibration_diagnostic.jpg) |
| *看板图解：<br>1. **左侧 3×3 视场特写与走位轨迹图**：9 宫格完整呈现 9 个点位微标的局部放大，绿色绘制高精度亚像素检测圆与十字中心，黄色粗箭头直观还原从中心 Mark_0 出发逆时针环绕外周单步步进的 $0 \to 1 \to 2 \to \dots \to 8$ 拓扑闭环轨迹；<br>2. **右上重投影残差矢量图 (放大 500x)**：灰色十字表示标称理想网格位置，绿色小圆表示由实际像素反算得到的绝对物理位置，红色矢量箭头将误差放大 500 倍呈现，清晰呈现两轴各向同性极优；<br>3. **右下精密参数与残差明细面板**：详细列出像元分辨率 $s_x = 0.9004\ \mu\text{m/px}, s_y = 0.9009\ \mu\text{m/px}$、长宽比 $0.9994$、安装旋转倾角 $-0.0929^\circ$，以及**全局 RMS 残差仅 $0.670\ \mu\text{m}$ ($0.74\text{ px}$)**、最大单点误差仅 $1.047\ \mu\text{m}$ 的计量级精度。* |

---

---
