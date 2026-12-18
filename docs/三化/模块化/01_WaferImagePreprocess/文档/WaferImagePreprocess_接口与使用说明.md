# WaferImagePreprocess 模块接口与使用说明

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

## 二、 暗场背景降噪功能 (NoiseReduction)

### 2.1 业务场景与技术原理

在半导体晶圆微观缺陷检测与高精度对准中，CIS/CCD 图像传感器受热噪声、暗电流不均匀性及暗信号非均匀性（DSNU/FPN）影响，在无光照射或微光背景下存在固定底噪，降低弱边缘对比度。

该功能将相机在遮光闭光环境下连续采集的 $N$ 帧暗场图像进行统计学合成，建立高信噪比的背景降噪基准模板（Dark Frame Template）。

### 2.2 核心接口说明 (Wafer_CreateDarkFrameTemplate)

```c

int Wafer_CreateDarkFrameTemplate(
    const unsigned char** frame_buffers,
    int frame_count,
    unsigned char* out_dark_template,
    int width,
    int height,
    int method
);
```

#### 参数详解

| 参数名 | 传递方向 | 数据类型 | 说明 |
|---|---|---|---|
| `frame_buffers` | 输入 | `const unsigned char**` | 包含 `frame_count` 个指向 Mono8 图像首地址的指针数组。每帧内存大小为 `width * height` 字节。 |
| `frame_count` | 输入 | `int` | 参与合成的暗场图像帧数，通常建议 8~32 帧以获得最佳信噪比。 |
| `out_dark_template` | 输出 | `unsigned char*` | 调用方预先分配的输出模板缓冲区，大小为 `width * height` 字节。 |
| `width` | 输入 | `int` | 图像宽度（像素）。 |
| `height` | 输入 | `int` | 图像高度（像素）。 |
| `method` | 输入 | `int` | 合成算法策略：<br>• `0`: **平均值法 (Mean)**，平滑高斯白噪声最快；<br>• `1`: **中值滤波法 (Median)**，强力剔除传感器随机坏点和脉冲散粒噪声；<br>• `2`: **3-Sigma 剔除均值法 (Truncated Mean)**，半导体级最高精度合成。 |

### 2.3 C# 调用代码示例

```csharp

using System;
using System.Runtime.InteropServices;
using WaferVisionSystem.Interop;

public class NoiseReductionDemo {
    public static void GenerateDarkTemplate(IntPtr[] cameraDarkFrames, int width, int height) {
        int frameCount = cameraDarkFrames.Length;
        int bufferSize = width * height;
        IntPtr outTemplatePtr = Marshal.AllocHGlobal(bufferSize);

        try {
            // 使用 3-Sigma 剔除均值法 (method = 2) 合成高质量暗场底模
            int ret = WaferCalibNative.Wafer_CreateDarkFrameTemplate(
                cameraDarkFrames,
                frameCount,
                outTemplatePtr,
                width,
                height,
                2
            );

            if (ret != WaferCalibNative.WAFER_SUCCESS) {
                throw new Exception($"暗场模板合成失败，错误码: {ret}");
            }

            // 读取合成出的 Mono8 模板数据 (可持久化保存为标定底图)
            byte[] darkTemplateBytes = new byte[bufferSize];
            Marshal.Copy(outTemplatePtr, darkTemplateBytes, 0, bufferSize);
            Console.WriteLine("暗场模板生成成功！");
        } finally {
            Marshal.FreeHGlobal(outTemplatePtr);
        }
    }
}
```

### 2.4 实测效果展示

| 输入单帧暗场原始图像 | 输出统计合成降噪模板 |
|:---:|:---:|
| ![暗场输入图](../测试数据与结果/noise_reduction_input.jpg) | ![降噪合成模板](../测试数据与结果/noise_reduction_output.jpg) |
| *可见传感器固有固定模式噪声与暗电流斑驳条纹* | *通过多帧 3-Sigma 剔除平滑后的干净基准底模* |

---

---

## 八、 反射率光电响应标定与灰度线性化 LUT 功能 (ReflectanceLut)

### 8.1 业务场景与物理基准原理

在晶圆半导体缺陷检测、微观膜厚干涉测量与高精度对位中，相机拍摄到的表面灰度直接反映了材料微观表面的物理反射率（如裸硅、二氧化硅薄膜、金属走线等）。

#### 行业痛点与技术诉求

1. **跨机台灰度不一致（Machine-to-Machine Drift）**：不同机台的 CMOS 感光芯片存在制造差异、黑电平漂移（Dark Current）、光电转换非线性（PRNU / Gamma 响应），加上光源发光强度差异与透镜边缘衰减，导致同一批次晶圆在机台 A 与机台 B 拍摄的灰度相差极大，使缺陷分类与灰度阈值算法失效。
2. **非线性失真**：相机未标定时输出灰度与物理反射率不呈严格正比，导致膜厚推算失准。

#### 物理基准推导 (为什么是 13, 128, 192, 230？)

采用 4 块已知反射率的漫反射标准板（5%、50%、75%、90%）：

- 标称两极：$R=5\% \to G=13$（暗场低位），$R=90\% \to G=230$（高光高位）；
- 两极理想物理线性斜率：

  $$k = \frac{230 - 13}{90 - 5} = \frac{217}{85} \approx 2.5529\text{ (灰度 / \%)}$$

- 根据该斜率换算中间反射率的理论物理灰阶：
  - 当 $R=50\%$ 时：$G_{50\%} = 13 + (50 - 5) \times 2.5529 = 127.88 \approx \mathbf{128}$
  - 当 $R=75\%$ 时：$G_{75\%} = 13 + (75 - 5) \times 2.5529 = 191.70 \approx \mathbf{192}$
- **结论**：13, 128, 192, 230 是经过严格物理比例换算得到的标准基准灰阶。

#### 7 段死区锁定映射机制 (Deadband Quantization)

针对工业机台光学微小抖动与高光过曝，SDK 提供图示所示的 7 段死区锁定映射：

```text

输入区间         输出区间/值         物理工程意图
0 ~ 13       ->  0                 黑电平截断 / 底噪抑制（5% 以下暗杂散光统归为纯黑）
14 ~ 122     ->  1 ~ 127           线性过渡段（斜率约 1.17）
123 ~ 133    ->  128               50% 标称灰度平台锁定（消除 ±5 灰度抖动噪声）
134 ~ 186    ->  129 ~ 191         线性过渡段（斜率约 1.19）
187 ~ 197    ->  192               75% 标称灰度平台锁定（消除 ±5 灰度抖动噪声）
198 ~ 224    ->  193 ~ 229         线性过渡段（斜率约 1.38）
225 ~ 255    ->  230               90% 高光饱和钳位（抑制高反光溢出过曝漂移）
```

同时支持**单调平滑样条模式（PCHIP）**，生成连续平滑无阶梯伪影的灰度校正曲线。

---

### 8.2 核心数据结构：WaferReflectanceLutConfig 与 WaferReflectanceLutResult

```c

typedef struct WaferReflectanceLutConfig {
    int lut_mode;              // 0: 分段阶梯死区模式(手绘图模式); 1: 单调平滑样条模式(PCHIP)
    int roi_center_width;       // 中心测量 ROI 宽度 (像素)，0 表示全幅
    int roi_center_height;      // 中心测量 ROI 高度 (像素)，0 表示全幅
    int deadband_width;        // 死区半宽 (像素灰度级，默认 5)
    double target_values[4];   // 目标物理基准灰度 [13, 128, 192, 230]
} WaferReflectanceLutConfig;

typedef struct WaferReflectanceLutResult {
    unsigned char lut[256];    // 生成的 256 元素灰度映射查找表 (输出 = lut[输入])
    double measured_peaks[4];  // 4 张标定图像实际统计提取到的波峰灰度值
    double target_values[4];   // 标定使用的 4 阶目标基准灰度值
    double raw_linearity_r2;   // 校正前实测灰度与物理反射率的线性拟合优度 R^2
    double corrected_linearity_r2; // 校正后目标灰度与物理反射率的线性拟合优度 R^2
} WaferReflectanceLutResult;
```

---

### 8.3 核心接口说明 (Wafer_CalibrateReflectanceLut 与 Wafer_ApplyLutToImage)

#### 1. 离线多帧均值标定接口：Wafer_CalibrateReflectanceLutMultiFrame (推荐，抗拍摄噪声)

针对晶圆半导体检测机台存在的光学散粒噪声、机械微小抖动及重复曝光差异，支持每个反射率梯阶（5%, 50%, 75%, 90%）输入 $N$ 张重复拍摄图像（总计输入 $4 \times N$ 张 Mono8 图像），算法内部自动按 $N$ 分组求 32 位浮点算术平均去噪后再进行 LUT 拟合：

```c
int Wafer_CalibrateReflectanceLutMultiFrame(
    const unsigned char** image_buffers,
    int images_per_group,
    int width,
    int height,
    const WaferReflectanceLutConfig* config,
    WaferReflectanceLutResult* out_result,
    unsigned char* result_bgr
);
```

| 参数 | 进出方向 | 类型 | 说明 |
|---|---|---|---|
| `image_buffers` | 入 | `const unsigned char**` | 包含 $4 \times N$ 张 Mono8 图像内存指针的数组（前 $N$ 张为 5%, 紧随 $N$ 张为 50%, 紧随 $N$ 张为 75%, 最后 $N$ 张为 90%）。 |
| `images_per_group` | 入 | `int` | 每阶重复采图帧数 $N$（要求 $N \ge 1$）。 |
| `width` | 入 | `int` | 图像宽度（像素）。 |
| `height` | 入 | `int` | 图像高度（像素）。 |
| `config` | 入 | `const WaferReflectanceLutConfig*` | 配置参数指针（传 NULL 采用默认死区模式与基准目标值）。 |
| `out_result` | 出 | `WaferReflectanceLutResult*` | 输出 256 元素灰度映射查找表、各阶提取波峰与拟合优度 $R^2$。 |
| `result_bgr` | 出 | `unsigned char*` | 可选输出 2048×1536 工业四合一综合诊断大图（传 NULL 表示不输出）。 |

- **多帧去噪机理**：算法内部采用 32 位浮点累加器（`cv::accumulate`）进行像素级无损累加均值化，将随机散粒噪声降低 $\sqrt{N}$ 倍，极大稳定直方图波峰，实测拟合优度 $R^2$ 稳定达到 **1.0000**。

#### 2. 离线单帧标定接口：Wafer_CalibrateReflectanceLut (向后兼容)

```c

int Wafer_CalibrateReflectanceLut(
    const unsigned char** image_buffers,
    int width,
    int height,
    const WaferReflectanceLutConfig* config,
    WaferReflectanceLutResult* out_result,
    unsigned char* result_bgr
);
```

- `image_buffers`：输入 4 张 Mono8 图像内存指针数组（必须依次对应 5%, 50%, 75%, 90% 反射率板）；
- `config`：配置参数，传 NULL 时采用系统默认最佳参数（中心 1000×1000 ROI，死区半宽 5，基准 13, 128, 192, 230）；
- `result_bgr`：可选输出 2048×1536 工业级四合一综合诊断看板（分配 `2048 * 1536 * 3` 字节），传 NULL 表示不输出。

#### 2. 在线极速校正接口：Wafer_ApplyLutToImage

```c

int Wafer_ApplyLutToImage(
    const unsigned char* src_mono8,
    int width,
    int height,
    const unsigned char* lut_256,
    unsigned char* dst_mono8
);
```

- 利用 CPU AVX2 向量化硬件加速与紧凑内存查表，**4096×4096（1600万像素）单帧耗时仅 0.52 ms**，完全零机台节拍消耗。

#### 3. 配方持久化接口

```c

int Wafer_SaveLutToFile(const char* file_path, const unsigned char* lut_256);
int Wafer_LoadLutFromFile(const char* file_path, unsigned char* lut_256);
```

---

### 8.4 C# 调用代码示例

```csharp

using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;
using WaferVisionSystem.Interop;

public class ReflectanceLutService {
    /// <summary>
    /// 离线阶段：通过 4 张标定片内存计算 LUT 并保存配方与诊断大图
    /// </summary>
    public static byte[] CalibrateAndSaveRecipe(IntPtr[] calibBuffers, int width, int height, string recipePath, string diagPath) {
        var config = new WaferCalibNative.WaferReflectanceLutConfig {
            LutMode = 0, // 死区平台模式
            RoiCenterWidth = 1000,
            RoiCenterHeight = 1000,
            DeadbandWidth = 5,
            TargetValues = new double[] { 13.0, 128.0, 192.0, 230.0 }
        };

        var result = new WaferCalibNative.WaferReflectanceLutResult();
        int diagSize = 2048 * 1536 * 3;
        IntPtr diagPtr = Marshal.AllocHGlobal(diagSize);

        try {
            int ret = WaferCalibNative.Wafer_CalibrateReflectanceLut(calibBuffers, width, height, ref config, ref result, diagPtr);
            if (ret != WaferCalibNative.WAFER_SUCCESS) {
                throw new Exception($"反射率 LUT 标定失败，错误码: {ret}");
            }

            Console.WriteLine($"标定成功! 线性拟合优度: R^2 = {result.CorrectedLinearityR2:F6}");
            for (int i = 0; i < 4; ++i) {
                Console.WriteLine($"  靶标 {i + 1}: 实测波峰={result.MeasuredPeaks[i]:F2} px -> 目标基准={result.TargetValues[i]:F1} px");
            }

            // 保存 LUT 配方文件
            WaferCalibNative.Wafer_SaveLutToFile(recipePath, result.Lut);

            // 保存诊断大图
            using (var bmp = new Bitmap(2048, 1536, 2048 * 3, PixelFormat.Format24bppRgb, diagPtr)) {
                bmp.Save(diagPath, ImageFormat.Png);
            }

            return result.Lut;
        } finally {
            Marshal.FreeHGlobal(diagPtr);
        }
    }

    /// <summary>
    /// 在线生产阶段：实时查表校正单帧相机图像 (每帧耗时约 0.5ms)
    /// </summary>
    public static void CorrectOnlineFrame(IntPtr srcMono8, IntPtr dstMono8, int width, int height, byte[] activeLut) {
        int ret = WaferCalibNative.Wafer_ApplyLutToImage(srcMono8, width, height, activeLut, dstMono8);
        if (ret != WaferCalibNative.WAFER_SUCCESS) {
            throw new Exception($"LUT 图像校正失败，错误码: {ret}");
        }
    }
}
```

---

### 8.5 实测标定与综合诊断大图展示

使用实测 4 张图像（`5%.bmp`、`50%.bmp`、`75%.bmp`、`90%.bmp`，4096×4096 Mono8）生成的 2048×1536 工业级综合诊断大图如下：

| 反射率光电响应标定与灰度线性化 LUT 综合诊断看板 |
|:---:|
| ![反射率LUT综合诊断大图](../测试数据与结果/reflectance_lut_diagnostic.jpg) |
| *看板图解：<br>1. **左上面板 [Panel 1]**：4 阶反射率输入直方图分布叠加曲线，精确提取出 8.3 px、147.6 px、212.2 px、255.0 px 波峰；<br>2. **右上面板 [Panel 2]**：生成的 256 阶传递函数（LUT），高亮展示 50% 与 75% 死区锁定平台（抗光学噪点波动）；<br>3. **左下面板 [Panel 3]**：物理反射率与灰度线性度评估对比，校正后线性拟合优度达到 $R^2 = 0.999998$ 的理想物理线性；<br>4. **右下面板 [Panel 4]**：计量基准数据表、分段映射规则及在线硬件每帧 0.52 ms 的极速性能指标。* |

---

---

## 十二、 平场校正与暗场-平场-LUT极速预处理流水线 (FlatField & PreprocessPipeline)

### 12.1 业务场景与物理链路架构

半导体与晶圆检测光学系统中，工业相机采集的原始图像（Raw Image）通常存在以下三类物理畸变与噪声：

1. **暗电流与固定模式噪声 (FPN / Dark Current)**：相机传感器在无光照时由于热激励产生的底噪偏置，导致黑色不纯；
2. **光学渐晕与像元光电响应非均匀性 (Vignetting & PRNU)**：镜头光学通量中心高、边缘低（自然渐晕与余弦四次方定律 $\cos^4\theta$），以及各感光像元量子效率微小差异；
3. **相机传感器光电转换非线性 (Sensor Non-linearity)**：传感器输出灰度值（DN）与晶圆表面物理反射率（Reflectance）之间并非理想线性，难以直接进行薄膜膜厚、缺陷灰度量化。

为了彻底消除上述非理想效应，系统在软件接收到相机图像后，必须进行严格有序的预处理：

```mermaid

flowchart LR
    Raw["相机采集原始图<br/>(Raw Image)"] --> D["暗场扣除<br/>net = in - dark"]
    D --> F["平场校正<br/>val = net * gain"]
    F --> L["LUT 映射<br/>out = lut[val]"]
    L --> Dst["标准预处理图<br/>(Preprocessed Image)"]
```

---

### 12.2 离线标定流程与物理因果逻辑

三个预处理模块的模板标定具有严格的**物理前后因果依赖**。若顺序颠倒或混淆，会导致严重误差：

```mermaid

sequenceDiagram
    autonumber
    participant HW as 工业相机 / 标定板
    participant App as 上位机控制软件
    participant SDK as WaferCalibSDK
    participant Storage as 硬盘配方库 (.tiff / .lut)

    Note over HW, Storage: 步骤 1：暗场底噪标定 (遮光环境)
    HW->>App: 连续采集 32 帧全黑暗场图像
    App->>SDK: Wafer_CreateDarkFrameTemplate(frames, 32, dark_out)
    SDK-->>App: 返回 8位暗场模板 (均值约 4.9 DN)
    App->>Storage: 保存 dark_template.bmp

    Note over HW, Storage: 步骤 2：平场渐晕标定 (高反射率均匀白板, 如 75% 标片)
    HW->>App: 连续采集 32 帧均匀白板图像
    App->>SDK: Wafer_CalibrateFlatField(frames, 32, dark_template, max_gain=3.5, gain_out, "gain.tiff")
    SDK-->>App: 计算中心 1/4 ROI 净均值基准，导出 32 位浮点增益矩阵
    SDK->>Storage: 自动保存 gain.tiff (单通道 Float32)

    Note over HW, Storage: 步骤 3：反射率 LUT 标定 (10%, 50%, 75%, 90% 4 组标板)
    HW->>App: 采集 4 组标片各自 32 帧并时序求均值
    App->>SDK: 调用平场接口对 4 组均值图进行校正 (消除渐晕影响)
    App->>SDK: Wafer_CalibrateReflectanceLut(calib_4_frames, lut_result)
    SDK-->>App: 解算 256 元素灰度线性化映射表
    App->>Storage: 保存 reflectance.lut
```

#### 关键技术要点说明：

1. **为什么平场标定必须拍 32 张图？**

   平场针对的是全图 $4096 \times 4096 \approx 1678$ 万个独立像素各自的增益。单个像素受光子随机散粒噪声影响较大。32 帧时序平均将散粒噪声压降 $\sqrt{32} \approx 5.66$ 倍，确保增益矩阵不会将随机噪声固化进配方。

2. **为什么 LUT 标定不需要新增多张接口？**

   LUT 是提取全图中心大 ROI（数十万像素）的宏观平均灰度或直方图峰值，空间统计本身具备极强的高斯滤波平滑特性。更重要的是，**LUT 必须映射经过暗场和平场校正后的均匀灰度**；因此在标定时，先对 4 组标片平均图进行平场校正，再输入现有的 `Wafer_CalibrateReflectanceLut` 才是物理严谨的最佳闭环。

---

### 12.3 在线流水线处理架构：分步串行 vs 融合单次访存

在产线在线高速运行期间，软件接收到每一帧相机原图，有两种预处理调用模式：

| 模式 | 实现方式 | 4096×4096 单帧耗时 | 吞吐能力 | 特点与适用场景 |
| :--- | :--- | :---: | :---: | :--- |
| **模式 A：两步分步串行** | 1. `Wafer_ApplyFlatFieldCorrection`<br>2. `Wafer_ApplyLutToImage` | 约 $12.9\text{ ms}$ | ~77 fps | 代码完全解耦，支持中间平场调试分析，支持原地就地校正 (`out == in`) |
| **模式 B：三合一极速流水线** | 调用 `Wafer_ApplyPreprocessPipeline` | **约 $11.8\text{ ms}$** | **>84 fps** | **单次内存遍历**，彻底消除中间缓冲区与缓存换出，性能极致，100% 位级等价 |

#### 融合流水线核心数学内核：

在单次多核 OpenMP 并行循环中执行：

$$I_{\text{out}}[i] = \text{LUT}\left[ \text{clamp}\left( (I_{\text{in}}[i] - D[i]) \times \text{Gain}[i] + 0.5 \right) \right]$$

若 $D$（暗场）为 `NULL`，内部自动跳过减法；若 $\text{LUT}$ 为 `NULL`，则直接输出平场值。

---

### 12.4 核心数据结构与极简接口参数详解

#### 1. 平场标定质量评估结构体 `WaferFlatFieldMetrics`

```c

typedef struct WaferFlatFieldMetrics {
    double raw_nu;        // 校正前全图非均匀度 Non-Uniformity (%)
    double corrected_nu;  // 校正后全图非均匀度预测值 (%)
    double vignetting;    // 镜头角隅光学渐晕衰减率 (%)
} WaferFlatFieldMetrics;
```

#### 2. `Wafer_CalibrateFlatField` (平场标定接口)

```c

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
```

- `flat_buffers`: 输入平场多帧灰度图像指针数组（推荐 16~32 帧）；
- `flat_count`: 平场图像帧数；
- `dark_template`: 暗场底噪模板指针（Mono8，可为 `NULL`）；
- `width, height`: 图像宽高（如 4096, 4096）；
- `max_gain_clamp`: 增益截断上限（默认传入 `3.5f`，防止暗角脏污被极度放大）；
- `out_gain_map`: 接收 32 位浮点增益矩阵指针（需由调用方预分配 `width * height * sizeof(float)` 字节）；
- `save_template_path`: 配方自动保存路径（支持 `.tiff` 32位图 或 `.bin`，传 `NULL` 或空串表示仅在内存计算）；
- `out_metrics`: 输出标定质量指标（可为 `NULL`）。

#### 3. `Wafer_ApplyFlatFieldCorrection` (实时平场校正接口)

```c

WAFER_API int Wafer_ApplyFlatFieldCorrection(
    const unsigned char* input_image,
    unsigned char* output_image,
    int width,
    int height,
    const unsigned char* dark_template,
    const float* gain_map
);
```

- `input_image`: 待校正原始图像指针；
- `output_image`: 校正输出图像指针（**支持原地就地校正：`output_image == input_image`**）；
- `dark_template`: 暗场模板指针（传 `NULL` 表示不扣暗场）；
- `gain_map`: 32 位浮点平场增益矩阵指针。

#### 4. `Wafer_ApplyPreprocessPipeline` (三合一极速预处理流水线接口)

```c

WAFER_API int Wafer_ApplyPreprocessPipeline(
    const unsigned char* input_image,
    unsigned char* output_image,
    int width,
    int height,
    const unsigned char* dark_template,
    const float* gain_map,
    const unsigned char* lut_256
);
```

- `lut_256`: 256 元素灰度映射查表指针（若传 `NULL` 则跳过查表直接输出平场灰度）。

---

### 12.5 C# P/Invoke 原生互操作与端到端示例

```csharp

using System;
using System.IO;
using System.Runtime.InteropServices;

public static class WaferPreprocessNative
{
    [StructLayout(LayoutKind.Sequential)]
    public struct WaferFlatFieldMetrics
    {
        public double raw_nu;
        public double corrected_nu;
        public double vignetting;
    }

    [DllImport("WaferCalibSDK.dll", CallingConvention = CallingConvention.Cdecl)]
    public static extern int Wafer_CalibrateFlatField(
        IntPtr[] flatBuffers,
        int flatCount,
        IntPtr darkTemplate,
        int width,
        int height,
        float maxGainClamp,
        IntPtr outGainMap,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string saveTemplatePath,
        ref WaferFlatFieldMetrics outMetrics
    );

    [DllImport("WaferCalibSDK.dll", CallingConvention = CallingConvention.Cdecl)]
    public static extern int Wafer_ApplyFlatFieldCorrection(
        IntPtr inputImage,
        IntPtr outputImage,
        int width,
        int height,
        IntPtr darkTemplate,
        IntPtr gainMap
    );

    [DllImport("WaferCalibSDK.dll", CallingConvention = CallingConvention.Cdecl)]
    public static extern int Wafer_ApplyPreprocessPipeline(
        IntPtr inputImage,
        IntPtr outputImage,
        int width,
        int height,
        IntPtr darkTemplate,
        IntPtr gainMap,
        IntPtr lut256
    );
}

// 在线相机回调中就地处理示例：
public unsafe void OnCameraFrameArrived(byte* pCamBuffer, int width, int height)
{
    // pCamBuffer: 相机采集直出缓冲区 (Mono8)
    // _pDarkTemplate: 8位暗场模板指针
    // _pGainMap: 32位浮点增益矩阵指针
    // _pLut256: 256字节线性化LUT表指针

    // 原地三合一极速预处理：单次访存直出，耗时仅 ~11.8ms (4096x4096)
    int ret = WaferPreprocessNative.Wafer_ApplyPreprocessPipeline(
        (IntPtr)pCamBuffer,
        (IntPtr)pCamBuffer, // 就地覆盖
        width,
        height,
        (IntPtr)_pDarkTemplate,
        (IntPtr)_pGainMap,
        (IntPtr)_pLut256
    );

    if (ret != 0)
    {
        // 异常处理
    }
}
```

---

### 12.6 32位浮点 TIFF 配方存储与指针零损传输规范

- **配方保存**：调用 `Wafer_CalibrateFlatField` 时传入路径如 `D:/recipes/gain_5x.tiff`，SDK 内部直接写入单通道 32 位浮点 TIFF 图像（文件大小约为 `4096 * 4096 * 4 = 67.1 MB`）；
- **配方载入**：在 C# 或 C++ 上位机中，使用标准的 OpenCV 或工业图像库将该 TIFF 读取至单通道 32 位浮点内存中（如 `CV_32FC1` 或 `float[]`）；
- **指针无损传递**：直接获取该内存的首地址指针（`float*`），传入 `Wafer_ApplyPreprocessPipeline`。经 SDK 实测验证，磁盘 TIFF 读取的浮点数组与原内存矩阵的**绝对误差为 0.00000000（位级零损耗）**。

---

### 12.7 真实产线实测性能与效果验证

测试数据集：`D:\images\谷神星\标准化\预处理\test\5X（900-5）`（暗场与 1#~4# 标片各 32 帧共 160 张全画幅 $4096 \times 4096$ 图）：

| 标定板反射率 | 标定总耗时 | 原始图像均值 | 原始非均匀度 (NU) | 镜头角隅光学渐晕率 | 增益系数范围 | 配方文件规格 |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: |
| **1# 标片 (90%)** | 1941 ms | 197.64 DN | **3.81 %** | **10.78 %** | [0.941, 1.326] | 64 MB 32位 TIFF |
| **2# 标片 (75%)** | 1441 ms | 166.39 DN | **3.98 %** | **11.13 %** | [0.937, 1.344] | 64 MB 32位 TIFF |
| **3# 标片 (50%)** | 1714 ms | 114.28 DN | **4.24 %** | **11.57 %** | [0.926, 1.344] | 64 MB 32位 TIFF |
| **4# 标片 (10%)** | 1471 ms | 22.84 DN | **5.83 %** | **10.00 %** | [0.553, 3.500] | 64 MB 32位 TIFF |

#### 实测核心指标结论：

1. **光学渐晕物理自洽**：四组不同反射率均匀标定板测得的镜头角隅渐晕衰减率稳定在 **$10.0\% \sim 11.6\%$**；
2. **单帧图像质量改善**：校正后单帧非均匀度从 **$3.98\%$** 压降至 **$1.02\%$**（改善 **3.90 倍**），残余的 $1.02\%$ 达到了物理散粒噪声下限；
3. **流水线处理耗时**：$4096 \times 4096$ 全画幅原地处理耗时稳定在 **$11.87\text{ ms}$**，极限帧率超 **$84\text{ fps}$**，与分步串行处理结果 **100% 位级吻合**。

---
