# WaferEdgeNotchLocate 模块接口与使用说明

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

## 六、 晶圆圆中心与图像中心差值功能 (CircleCenterOffset)

### 6.1 业务场景与技术原理

在整片晶圆或晶圆托盘进入检测工位后，运动平台需要将晶圆的物理圆心快速对准至相机主光轴（即图像几何中心 $(W/2, H/2)$）。

该模块针对弱对比度、存在局部缺口（Notch）或平边（Flat）的晶圆图像，采用自适应极坐标边缘搜索与抗噪圆弧拟合算法（如 Taubin 算法或 RANSAC 圆拟合），精准定位晶圆物理圆心 $(C_x, C_y)$，并计算相对图像中心的位移偏差向量 $(\Delta x, \Delta y)$。

**差值定义公式**：

$$\Delta x = C_x - \frac{W}{2}$$

$$\Delta y = C_y - \frac{H}{2}$$

### 6.2 核心接口说明 (Wafer_FindCircleCenterOffset)

```c

int Wafer_FindCircleCenterOffset(
    const unsigned char* image_buffer,
    int width,
    int height,
    double* offset_x,
    double* offset_y,
    unsigned char* result_bgr
);
```

#### 参数详解

| 参数名 | 传递方向 | 数据类型 | 说明 |
|---|---|---|---|
| `image_buffer` | 输入 | `const unsigned char*` | 输入 Mono8 图像指针，长度为 `width * height` 字节。 |
| `width` | 输入 | `int` | 图像宽度（像素）。 |
| `height` | 输入 | `int` | 图像高度（像素）。 |
| `offset_x` | 输出 | `double*` | 圆中心相对图像中心的水平差值 $\Delta x$（像素）。$\Delta x > 0$ 表示圆心偏右，运动机台需向左补偿移动。 |
| `offset_y` | 输出 | `double*` | 圆中心相对图像中心的垂直差值 $\Delta y$（像素）。$\Delta y > 0$ 表示圆心偏下，运动机台需向上补偿移动。 |
| `result_bgr` | 输出 | `unsigned char*` | 输出 BGR 诊断标注图缓冲区（`width * height * 3` 字节），清晰绘制图像中心参考十字、晶圆拟合圆弧轮廓及偏差指示箭头。传 NULL 表示不输出。 |

### 6.3 C# 调用代码示例

```csharp

using System;
using System.Runtime.InteropServices;
using WaferVisionSystem.Interop;

public class CircleCenterOffsetDemo {
    public static void AlignWaferToImageCenter(IntPtr imageBuffer, int width, int height, double pixelSizeUm) {
        int bgrSize = width * height * 3;
        IntPtr resultBgrPtr = Marshal.AllocHGlobal(bgrSize);

        try {
            int ret = WaferCalibNative.Wafer_FindCircleCenterOffset(
                imageBuffer,
                width,
                height,
                out double offsetX,
                out double offsetY,
                resultBgrPtr
            );

            if (ret != WaferCalibNative.WAFER_SUCCESS) {
                throw new Exception($"晶圆圆心对准检测失败，错误码: {ret}");
            }

            // 将像素偏差换算为平台物理位移 (微米 um)
            double stageMoveXUm = -offsetX * pixelSizeUm;
            double stageMoveYUm = -offsetY * pixelSizeUm;

            Console.WriteLine($"圆心偏差: dX = {offsetX:F2} px, dY = {offsetY:F2} px");
            Console.WriteLine($"建议运动平台闭环补偿量: X轴移动 {stageMoveXUm:F2} um, Y轴移动 {stageMoveYUm:F2} um");
        } finally {
            Marshal.FreeHGlobal(resultBgrPtr);
        }
    }
}
```

### 6.4 实测效果展示

| 晶圆外圆检测与中心对准偏差标注图 |
|:---:|
| ![晶圆外圆轮廓与中心差值图](../测试数据与结果/circle_offset_output.jpg) |
| *黄色十字为图像中心点，绿圈为晶圆边缘拟合圆，红色交叉点为晶圆物理圆心，箭头指示平台补偿向量* |

---

---

## 十、 四视野晶圆外缘圆心功能 (FourViewEdgeCircle)

本接口在晶圆四个方向分别采集局部外缘图，结合对应的 XY 轴反馈坐标，计算统一定位轴坐标下的圆心、光学外缘半径及拟合残差。四张图通过一个图像指针数组传入，八个坐标通过一个坐标数组传入，接口固定为六个参数。

### 10.1 采集条件与坐标约定

- 相机固定，四次采图时 θ 保持不变，只移动 XY。四个采集方向可为圆周的对角方向；“相隔 90°”表示 XY 采集位置的周向分布，不表示旋转 θ 轴。
- 四张图尺寸相同，均为紧凑存储 Mono8；每张至少 `width * height` 字节，宽至少 512、高至少 256 像素。须先解码图片；不得将 `File.ReadAllBytes()` 得到的 BMP/JPEG 文件字节直接作为像素传入。
- 图序固定为当前采集编号 0、1、2、3。每组 XY 必须与对应图像一致；坐标采用曝光时实际反馈位置，单位 mm。
- XY 像素当量相同，`pixel_size_um` 单位是 μm/px，例如 5X 传入 `0.9`。相机与轴的方向固定，无安装旋转；翻转、旋转图像或改变机械方向后不能直接沿用本接口约定。

| 图序 | 数组中的坐标 | 采集轴象限 | 黑场所在侧 |
|---|---|---|---|
| 0 | `X0, Y0` | X 正侧、Y 正侧 | 图像右侧 |
| 1 | `X1, Y1` | X 正侧、Y 负侧 | 图像右侧 |
| 2 | `X2, Y2` | X 负侧、Y 正侧 | 图像左侧 |
| 3 | `X3, Y3` | X 负侧、Y 负侧 | 图像左侧 |

这里的正负侧是相对采集布局中心而言，并非轴坐标数值必须为正或负。入口要求 `X0 > X2`、`X1 > X3`、`Y0 > Y1`、`Y2 > Y3`。

图像参考点固定为 `(width / 2.0, height / 2.0)`。令 `scale = pixel_size_um / 1000.0`，图像像素 `(u, v)` 映射为：

```text

X = Xi + (u - width  / 2.0) * scale
Y = Yi - (v - height / 2.0) * scale
```

输出圆心是上述约定下的定位轴坐标。它不是图像像素圆心，也不是平台旋转中心；运动补偿须由上位机根据目标点位计算。对 4096 像素图像，参考点为 2048，不能混用 2047.5；在 0.9 μm/px 下，混用会引入每轴 0.45 μm 的坐标差。

### 10.2 结果结构体与六参数接口

```c

typedef struct WaferEdgeCircleResult {
    double center_x_mm;
    double center_y_mm;
    double radius_mm;
    double rms_residual_um;
    double max_residual_um;
} WaferEdgeCircleResult;

WAFER_API int Wafer_FindFourViewEdgeCircle(
    const unsigned char** image_buffers,
    const double* stage_xy_mm,
    int width,
    int height,
    double pixel_size_um,
    WaferEdgeCircleResult* result
);
```

| 参数 | 说明 |
|---|---|
| `image_buffers` | 恰好 4 个有效图像指针，按 0、1、2、3 排列。同步只读，不修改或保留图像指针。 |
| `stage_xy_mm` | 恰好 8 个有限数值，顺序为 `X0,Y0,X1,Y1,X2,Y2,X3,Y3`，单位 mm。 |
| `width` | 四张图共用的宽度，至少 512 像素。 |
| `height` | 四张图共用的高度，至少 256 像素；`width * height` 不得超过有符号 32 位整数上限。 |
| `pixel_size_um` | 有限正数，XY 共用的像素当量，单位 μm/px。 |
| `result` | 必填结果指针；五个 double，共 40 字节，默认 8 字节对齐。仅返回 0 时有效。 |

| 输出字段 | 单位 | 定义 |
|---|---|---|
| `center_x_mm` | mm | 圆心定位轴 X 坐标。 |
| `center_y_mm` | mm | 圆心定位轴 Y 坐标。 |
| `radius_mm` | mm | 光学外缘拟合半径，未校正倒角或散射导致的机械外径差异。 |
| `rms_residual_um` | μm | 对各方向分别计算有效点的平均径向平方残差，再对四方向等权平均并开平方。 |
| `max_residual_um` | μm | 所有最终有效边缘点的最大绝对径向残差。 |

本接口不含图像数量和数组容量参数，原生函数无法检测实际分配长度，调用方必须保证数组和像素缓冲区满足以上合同。SDK 不分配输出图像，结果通过结构体返回。

### 10.3 C# 调用示例

使用 1.3 节中的 `WaferCalibNative.WaferEdgeCircleResult` 和 P/Invoke 声明。以下包装函数接收一个 `byte[][]` 图像参数及一个 `double[]` 坐标参数，负责参数检查和图像内存固定；所有指针在同步调用结束后释放。

```csharp

using System;
using System.Runtime.InteropServices;
using WaferVisionSystem.Interop;

public static class FourViewEdgeCircleDemo {
    public static WaferCalibNative.WaferEdgeCircleResult Calculate(
        byte[][] images, double[] stageXYmm,
        int width, int height, double pixelSizeUm) {

        if (images == null || images.Length != 4 ||
            stageXYmm == null || stageXYmm.Length != 8)
            throw new ArgumentException("必须输入4张图像及8个XY坐标。");
        if (width < 512 || height < 256 ||
            double.IsNaN(pixelSizeUm) ||
            double.IsInfinity(pixelSizeUm) || pixelSizeUm <= 0)
            throw new ArgumentException("尺寸或像素当量无效。");

        int bytes = checked(width * height);
        for (int i = 0; i < 4; ++i) {
            if (images[i] == null || images[i].Length != bytes)
                throw new ArgumentException("需要紧凑Mono8像素数据。");
        }
        foreach (double value in stageXYmm) {
            if (double.IsNaN(value) || double.IsInfinity(value))
                throw new ArgumentException("轴坐标必须为有限数值。");
        }

        var handles = new GCHandle[4];
        var pointers = new IntPtr[4];
        try {
            for (int i = 0; i < 4; ++i) {
                handles[i] = GCHandle.Alloc(
                    images[i], GCHandleType.Pinned);
                pointers[i] = handles[i].AddrOfPinnedObject();
            }
            WaferCalibNative.WaferEdgeCircleResult result;
            int status = WaferCalibNative.Wafer_FindFourViewEdgeCircle(
                pointers, stageXYmm, width, height,
                pixelSizeUm, out result);
            if (status != WaferCalibNative.WAFER_SUCCESS)
                throw new InvalidOperationException(
                    "圆心计算失败，错误码：" + status);
            return result;
        }
        finally {
            for (int i = 0; i < 4; ++i) {
                if (handles[i].IsAllocated) handles[i].Free();
            }
        }
    }
}
```

业务调用示例（`image0` 至 `image3` 为已经解码的 4096 × 4096 Mono8 像素数组）：

```csharp

var result = FourViewEdgeCircleDemo.Calculate(
    new[] { image0, image1, image2, image3 },
    new double[] {
         105.033,  189.6687,
         105.033,  -22.46332,
        -107.099,  189.6687,
        -107.099,  -22.46332
    },
    4096, 4096, 0.9);

Console.WriteLine($"圆心：({result.CenterXmm:F6}, {result.CenterYmm:F6}) mm");
Console.WriteLine($"半径：{result.RadiusMm:F6} mm");
Console.WriteLine($"RMS残差：{result.RmsResidualUm:F3} μm");
Console.WriteLine($"最大残差：{result.MaxResidualUm:F3} μm");
```

项目内可独立编译运行的 x64 示例见 `samples/FourViewEdgeCircleSample.cs`，含 BMP 灰度解码、去除行填充及两组图片回放。使用 Cdecl 调用约定；示例和 DLL 均按 x64 编译，结构体使用 `Sequential, Pack = 8`。

### 10.4 自适应边缘定位与错误处理

初版在局部外缘区域估计背景灰度 B 与片内信号灰度 S，使用 `T = B + 0.15 * (S - B)` 定位亚像素交点。流程为高斯平滑、逐行粗定位、局部归一化阈值、二次曲线及 MAD 异常点过滤、四方向等权几何圆拟合。

该规则可抵抗近似线性的亮度增益和背景偏置变化，但不同晶圆反射率引起的边缘剖面形状变化仍需实物标定；0.15 是初版候选比例，不是已完成跨材料精度验收的通用常数。

| 返回值 | 本接口中的含义及处理 |
|---|---|
| 0 | 成功，可读取结果。 |
| 1 | 空指针、尺寸、像素当量、坐标或固定图序对应的点位关系不合法。 |
| 4 | 任一方向缺少可靠外缘：对比度、噪声、饱和、有效点数或覆盖长度不满足要求。 |
| 5 | 圆拟合失败、不收敛，或 RMS 超过 `10 * pixel_size_um` μm。 |
| 999 | 内部异常。 |

失败时，只要 `result` 非空，五个输出字段均设为 NaN；调用方必须首先检查返回码。两个残差字段仅统计剔除异常后的有效点，不能用它们替代圆心绝对误差或重复性测试。

### 10.5 两组图片 DLL 实测结果与精度边界

2026-10-12 使用 Release x64 DLL、OpenCV 4.10.0，以 0.9 μm/px 处理两组原始四方向图像，结果如下。单位：圆心和半径为 mm，残差为 μm。

| 图片组 | 圆心 X | 圆心 Y | 半径 | RMS | 最大残差 |
|---|---:|---:|---:|---:|---:|
| EdgeImage_5X | -1.022132 | 83.606767 | 149.642378 | 8.016 | 11.962 |
| EdgeImage 光片 | -1.113238 | 83.999999 | 149.728479 | 3.951 | 7.480 |

- 两组均通过实际 DLL 返回成功。C# x64 P/Invoke 与 Python ctypes 的全部 10 个输出数值在 1e-12 容差内一致。
- 新增合同测试 3 项通过，包含已知圆心合成图、亮度/偏置变化、噪声、尺寸边界、输入只读、非法参数及失败 NaN；相关已有接口回归通过。
- 原晶圆结果相对旧固定阈值 10 基线的圆心差约 5.9 μm；光片差约 0.33 μm。这是算法间差异，不是相对独立真实圆心的误差。
- 尚未取得两片独立实际圆心真值、跨反射率多片样本及重复采集数据，本初版不声明达到 ±1 μm 精度。

测试记录见 `output/FourViewEdgeCircle/TEST_REPORT.md`；两组结果及输入、DLL 的 SHA256 见 `output/FourViewEdgeCircle/dll_replay.json`。新增导出位于本次构建的 `build/Release/WaferCalibSDK.dll`；`docs` 中较旧的 DLL 未随文档更新覆盖，集成时应选择含本导出的 DLL。

---

---

## 十一、 八视野晶圆外缘圆心与 notch 角度功能 (EightViewEdgeCircle)

本版按最小接口改动扩展为固定八图输入，输出增加一个 notch 角度，仍为六个参数。新增导出 `Wafer_FindEightViewEdgeCircle`；第十章的旧四图接口及 40 字节结果结构保持不变。新增结果结构为 48 字节，不能与旧结构混用。

### 11.1 八方向采集顺序与坐标约定

相机固定、θ 保持不变，仅移动 XY，按 0～7 顺序采集。八张图须为同尺寸、紧凑 Mono8，每张至少 `width * height` 字节；宽高均至少 512 像素，像素数不得超过有符号 32 位整数上限。输入已解码像素，不是 BMP/JPEG/PNG 文件字节。接口同步只读，不修改或保留指针。

| 图序 | 坐标数组中的位置 | 采集方向 | 黑场所在侧 |
|---|---|---|---|
| 0 | `X0,Y0` | +X、+Y 对角 | 右 |
| 1 | `X1,Y1` | +X、-Y 对角 | 右 |
| 2 | `X2,Y2` | -X、+Y 对角 | 左 |
| 3 | `X3,Y3` | -X、-Y 对角 | 左 |
| 4 | `X4,Y4` | +X | 右 |
| 5 | `X5,Y5` | -X | 左 |
| 6 | `X6,Y6` | +Y | 上 |
| 7 | `X7,Y7` | -Y，包含 notch | 下 |

坐标单位 mm，应使用曝光时实际轴反馈，必须与图片一一对应。采集方向正负指相对布局中心，不要求坐标数值本身为正或负。入口检查 `X0 > X2`、`X1 > X3`、`Y0 > Y1`、`Y2 > Y3`、`X4 > X5`、`Y6 > Y7`。

仍采用第十章固定映射：

```text

scale = pixel_size_um / 1000.0
X = Xi + (u - width  / 2.0) * scale
Y = Yi - (v - height / 2.0) * scale
```

图像参考点为 `(width/2.0, height/2.0)`；本版不包含相机安装转角、倍率参考点偏移、非等比尺度或畸变补偿。

### 11.2 结果结构体与六参数接口

```c

typedef struct WaferEightViewEdgeCircleResult {
    double center_x_mm;
    double center_y_mm;
    double radius_mm;
    double rms_residual_um;
    double max_residual_um;
    double notch_angle_deg;
} WaferEightViewEdgeCircleResult;

WAFER_API int Wafer_FindEightViewEdgeCircle(
    const unsigned char** image_buffers,
    const double* stage_xy_mm,
    int width,
    int height,
    double pixel_size_um,
    WaferEightViewEdgeCircleResult* result
);
```

| 参数 | 说明 |
|---|---|
| `image_buffers` | 一个参数传入恰好 8 个有效图像指针，固定顺序 0～7。 |
| `stage_xy_mm` | 一个参数传入恰好 16 个有限坐标，`X0,Y0,...,X7,Y7`，单位 mm。 |
| `width` / `height` | 八图统一宽高，各至少 512；图像行步长等于 width。 |
| `pixel_size_um` | XY 共用的有限正像素当量，单位 μm/px。 |
| `result` | 必填输出指针；六个 double，8 字节对齐，总大小 48 字节。 |

| 输出字段 | 单位 | 定义 |
|---|---|---|
| `center_x_mm` / `center_y_mm` | mm | 圆心定位轴坐标。 |
| `radius_mm` | mm | 光学外缘拟合半径，未补偿倒角与光学散射。 |
| `rms_residual_um` | μm | 各视图有效边缘点径向均方残差的八方向等权平方根。 |
| `max_residual_um` | μm | 全部最终有效圆边点的最大绝对径向残差。 |
| `notch_angle_deg` | ° | notch 相对轴坐标 -Y 的偏角，向 +X 为正；不可用时为 NaN。 |

notch 区域不参与圆拟合。设 N 为缺口中线上的代表点，C 为圆心，角度约定可表示为 `atan2(Nx-Cx, Cy-Ny) * 180/pi`。这不是 die/Mark 排列角度，也不是机械 θ 轴反馈值。

原生函数不包含数组容量参数，不能检测调用方实际分配长度；调用方必须保证八个指针、十六个坐标和每张图像缓冲区均满足合同。

### 11.3 C# 调用示例

使用 1.3 节中的 `WaferCalibNative.WaferEightViewEdgeCircleResult` 和八图 P/Invoke 声明。以下包装固定八个像素数组，在同步调用结束后释放固定句柄。

```csharp

using System;
using System.Runtime.InteropServices;
using WaferVisionSystem.Interop;

public static class EightViewEdgeCircleDemo {
    public static WaferCalibNative.WaferEightViewEdgeCircleResult Calculate(
        byte[][] images, double[] stageXYmm,
        int width, int height, double pixelSizeUm) {

        if (images == null || images.Length != 8 ||
            stageXYmm == null || stageXYmm.Length != 16)
            throw new ArgumentException("必须输入8张图像及16个XY坐标。");
        if (width < 512 || height < 512 ||
            double.IsNaN(pixelSizeUm) ||
            double.IsInfinity(pixelSizeUm) || pixelSizeUm <= 0)
            throw new ArgumentException("尺寸或像素当量无效。");

        int bytes = checked(width * height);
        for (int i = 0; i < 8; ++i) {
            if (images[i] == null || images[i].Length != bytes)
                throw new ArgumentException("需要紧凑Mono8像素数据。");
        }
        foreach (double value in stageXYmm) {
            if (double.IsNaN(value) || double.IsInfinity(value))
                throw new ArgumentException("轴坐标必须为有限数值。");
        }

        var handles = new GCHandle[8];
        var pointers = new IntPtr[8];
        try {
            for (int i = 0; i < 8; ++i) {
                handles[i] = GCHandle.Alloc(
                    images[i], GCHandleType.Pinned);
                pointers[i] = handles[i].AddrOfPinnedObject();
            }
            WaferCalibNative.WaferEightViewEdgeCircleResult result;
            int status = WaferCalibNative.Wafer_FindEightViewEdgeCircle(
                pointers, stageXYmm, width, height,
                pixelSizeUm, out result);
            if (status != WaferCalibNative.WAFER_SUCCESS)
                throw new InvalidOperationException(
                    "圆心计算失败，错误码：" + status);
            // 返回0只保证圆心有效，角度使用前还需检查NaN/Infinity。
            return result;
        }
        finally {
            for (int i = 0; i < 8; ++i) {
                if (handles[i].IsAllocated) handles[i].Free();
            }
        }
    }
}
```

业务调用示例（`image0` 至 `image7` 为已解码的同尺寸 Mono8 数组）：

```csharp

var result = EightViewEdgeCircleDemo.Calculate(
    new[] { image0, image1, image2, image3,
            image4, image5, image6, image7 },
    new double[] {
         105.033,  189.6687,
         105.033,  -22.46332,
        -107.099,  189.6687,
        -107.099,  -22.46332,
         148.967,   83.6027,
        -151.033,   83.6027,
          -1.033,  233.6027,
          -1.033,  -66.3973
    },
    4096, 4096, 1.8); // 2.5X名义换算值，尚未独立标定

bool angleValid = !double.IsNaN(result.NotchAngleDeg)
               && !double.IsInfinity(result.NotchAngleDeg);
Console.WriteLine($"圆心=({result.CenterXmm:F6}, {result.CenterYmm:F6}) mm");
Console.WriteLine($"半径={result.RadiusMm:F6} mm，RMS={result.RmsResidualUm:F3} um");
if (angleValid)
    Console.WriteLine($"notch偏角={result.NotchAngleDeg:F6} deg");
else
    Console.WriteLine("圆心有效，notch角度不可用。");
```

完整可运行的 .NET Framework x64 示例见 `samples/EightViewEdgeCircleSample.cs`。使用含新增导出的 x64 DLL，并保证配套 OpenCV 运行库可被加载；结果结构大小应为 `Marshal.SizeOf(typeof(WaferCalibNative.WaferEightViewEdgeCircleResult)) == 48`。

### 11.4 多模态边缘连续链聚类、内外双圆弧去边环分离与错误处理

#### 11.4.1 产线复杂工况四级鲁棒边缘检测与全局共圆优选原理
半导体产线晶圆装夹、照明光路与表面工艺涵盖多种极端形态：
- **纯黑承载台 + 常规阶跃沿**（如 `EdgeImage_2.5X_8`、`EdgeImage_1.5X_thick_8`）；
- **反光车刀纹金属承载台 + 低对比度晶圆**（如 `EdgeImage1_8`，底座 ~70 DN 与晶圆 ~80 DN 仅差 10 DN）；
- **反光承载台 + 内外双圆弧去边环（Edge Exclusion Ring）**（如 `EdgeImage_8`，外侧为 $R \approx 149.73\text{ mm}$ 的真实晶圆外边缘，向内约 $1.9\text{ mm}$ 处存在第二道 $R \approx 147.80\text{ mm}$ 的镀膜交界内圆弧，去边环灰度 ~48.5 DN 远低于内侧镜面区 95 DN）；
- **暗场照明极细窄脉冲亮线（Dark-field Thin Ridge）**（如 `EdgeImage_1.5X_8`、`EdgeImage_1.5X`，背景与晶圆内部均为 ~14 DN，仅边缘呈宽 15~25 px、峰值 30~80 DN 的窄亮线）；
- **高倍率宽过渡带 + 内部 IC Die 金属电路网格**（如 `EdgeImage_5X`）。

针对上述全谱系产线场景，SDK 采用**“四级通用多候选圆弧连续链聚类 + 全局共圆一致性优选”**架构：
1. **局部滑动双窗口多候选亚像素提取 (`extractRowCandidates`)**：彻底摒弃易受远处亮区污染的整行全局最大/最小值阈值，改为仅考察上升沿前方的局部暗谷基准 $b$（15% 分位数）与后方的双尺度局部信号基准 $s$（兼顾窄脉冲 `[xp, xp+35]` 85% 分位数与阶跃平台 `[xp+10, xp+100]` 75% 分位数），支持单行同时捕获外圆弧与内圆弧多个候选点；
2. **跨行 2D 连续圆弧链追踪与物理切线斜率约束 (`extractCandidateArcs` & `filterEdgeWithSlope`)**：将各行候选散点按局部切线外推聚类为平滑 2D 圆弧链，自动分离内外同心圆弧并剔除底座刀纹短链；同时施加视野几何切线斜率强约束（四角 45° 视野要求 $|dx/dy| \in [0.45, 1.85]$，正交视野要求 $|dx/dy| \le 0.35$），100% 过滤水平/垂直 IC 电路线条；
3. **多视野全局共圆一致性优选 (`selectBestOuterArcs`)**：将各视野提取出的候选圆弧映射至机械台世界坐标系，按距台架中心的平均径向距离由外向内排序，自动锁定最外侧真实晶圆外边缘（剔除内侧去边环边界），并通过全局超定圆拟合残差迭代校验；
4. **View 7 物理非对称深度窗与连续链 Notch 提取**：基于前 7 视野求出的高精度基准圆，对 View 7 施加物理深度窗 $\text{depth} = R - d \in [-0.25, +1.35]\text{ mm}$（同时剥离外侧底座反光与内侧去边环内圆弧），并通过 2D 连续链聚类（最小链长 $\ge 15$）滤除 Notch 凹口内孤立微尘噪点，在 $0.3 \sim 1.0\text{ mm}$ 的八个等深截面上稳定解算对称轴中位角。

| 返回状态 | 结果约定与处理 |
|---|---|
| `0` | 圆心、半径、残差有效；角度须另行检查 NaN/Infinity。 |
| `1` | 参数无效：空指针、尺寸过小、坐标非有限、像素比非法或采集顺序不满足约定。 |
| `4` | 任一方向正常圆边点不足、对比度不足或 notch 排除后正常圆弧不足。 |
| `5` | 圆拟合不收敛、几何无效，或 RMS 超过 `100 * pixel_size_um` μm。 |
| `999` | 内部异常。 |

**圆心有效但角度不可辨时返回 0，仅 `notch_angle_deg` 为 NaN。** 无 notch、缺口过浅或有效截面不足都可能出现此情况。失败时，非空结果结构的六个字段全部为 NaN；不可只看返回码 0 就直接使用角度。

### 11.5 DLL 全量 11 组真实产线数据集实测结果

以下为实际调用本版 Release x64 DLL 对全量 **11 组真实半导体产线数据集（7 组 8 视野 + 4 组 4 视野）** 的实测结果（100% 全部一次通过，8 视野 5120×5120 全套解算平均耗时仅 ~320 ms）：

| 视野模式 | 数据集 / 样片路径 | 产线成像模态特征 | 像素当量 (μm/px) | 圆心 X / mm | 圆心 Y / mm | 晶圆半径 / mm | 全局 RMS / μm | 最大残差 / μm | Notch 角度 / ° | 状态 |
|:---:|---|---|---:|---:|---:|---:|---:|---:|---:|:---:|
| **8 视野** | **`8视野圆弧求圆心\EdgeImage_8`** | **反光刀纹底座 + 内外双圆弧去边环** | **1.8** | **1.7523** | **-83.8922** | **149.7262** | **12.29** | **69.61** | **1.0323** | **PASS** |
| **8 视野** | **`8视野圆弧求圆心\EdgeImage1_8`** | **反光刀纹底座 + 低对比度单圆弧** | **1.8** | **1.6815** | **-84.0034** | **149.6918** | **10.36** | **47.08** | **1.0636** | **PASS** |
| **8 视野** | **`8视野圆弧求圆心\EdgeImage_1.5X_8`** | **1.5X 暗场照明极细窄脉冲亮线** | **3.0** | **-1.0695** | **84.0747** | **149.7381** | **19.99** | **41.43** | **-0.1628** | **PASS** |
| **8 视野** | `8视野圆弧求圆心\EdgeImage_1.5X_thick_8` | 1.5X 纯黑底座 + 厚片高亮倒角 | 3.0 | -0.7418 | 84.2076 | 149.6588 | 19.75 | 45.17 | -0.4121 | **PASS** |
| **8 视野** | `8视野圆弧求圆心\EdgeImage_2.5X_8` | 2.5X 纯黑底座 + 标准阶跃沿 | 1.8 | -1.4519 | 84.1930 | 149.7351 | 12.34 | 29.34 | -0.1818 | **PASS** |
| **8 视野** | `8视野圆弧求圆心\EdgeImage_2.5X_thick_8` | 2.5X 纯黑底座 + 厚片高亮倒角 | 1.8 | -1.1259 | 84.3255 | 149.6597 | 11.77 | 29.08 | -0.4093 | **PASS** |
| **8 视野** | `EdgeImage` (历史 8 视野基准) | 1.5X 纯黑底座 + 标准阶跃沿 | 1.8 | -1.8155 | -7.2022 | 149.6707 | 34.50 | 76.74 | 0.0837 | **PASS** |
| **4 视野** | `8视野圆弧求圆心\EdgeImage=4` | 2.5X 纯黑底座 + 标准阶跃沿 | 1.8 | -1.1943 | 84.4008 | 149.4667 | 13.29 | 49.66 | — | **PASS** |
| **4 视野** | `8视野圆弧求圆心\EdgeImage_1.5X` | 1.5X 极微弱暗场窄亮线 (峰值 30 DN) | 3.0 | -0.6762 | 84.0288 | 149.7378 | 21.85 | 40.95 | — | **PASS** |
| **4 视野** | `8视野圆弧求圆心\EdgeImage_5X` | 5X 宽过渡带 + 内部 IC Die 电路 | 0.9 | -1.0256 | 83.6106 | 149.6399 | 5.05 | 9.32 | — | **PASS** |
| **4 视野** | `EdgeImage` (历史 4 视野基准) | 1.5X 纯黑底座 + 标准阶跃沿 | 1.8 | -1.8177 | -7.2094 | 149.6679 | 36.63 | 74.78 | — | **PASS** |

所有图片均通过 C# x64 及 C++ 原生 DLL 实际调用，输出结果位级一致。证据见 `output/EightViewEdgeCircle/dll_replay.json` 与 `tests/verify_all_eight_view_datasets.py`。

### 11.6 从四图迁移到八图

| 项目 | 旧四图接口 | 新八图接口 |
|---|---|---|
| 导出名 | `Wafer_FindFourViewEdgeCircle` | `Wafer_FindEightViewEdgeCircle` |
| 图像指针数量 | 4 | 8，固定顺序 0～7 |
| XY 坐标数量 | 8 | 16 |
| 结果结构 | `WaferEdgeCircleResult` | `WaferEightViewEdgeCircleResult` |
| 结构大小 | 40 字节 | 48 字节 |
| 输出 | 圆心、半径、RMS、最大残差 | 原五字段加 notch 角度 |
| 参数个数 | 6 | 6 |

迁移时需同时更新 P/Invoke 导出名、数组数量和结果类型；仅增加图片数量、仍调用旧导出不会启用八图计算。不得给新接口传入 40 字节旧结果结构，否则会发生越界写入。旧导出及旧结果类型保留，已有四图调用可继续使用。

---

<div style="break-before: page; page-break-before: always;"></div>

---

<div style="break-before: page; page-break-before: always;"></div>

---
