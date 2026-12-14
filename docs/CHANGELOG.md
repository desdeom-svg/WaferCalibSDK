# WaferCalibSDK 版本履历 (Changelog)

本文档记录 `WaferCalibSDK` 算法库的正式版本演进、新增能力、性能优化及实测验证结果，版本号与三化申请文档（4.2 节）保持严格一致。

## 版本总览

| 版本 | 日期 | 变更类型 | 变更内容 | 兼容性 | 关联问题单 |
| :---: | :---: | :---: | :--- | :---: | :---: |
| `0.1.0` | `2026-08-03` | 新增能力 | 初始化 SDK，实现暗场降噪、十字 Mark 定位、水平线测角及单视野畸变校正 | —— | —— |
| `0.2.0` | `2026-09-07` | 新增能力 | 新增 5 视野联合畸变标定、圆心偏置、反射率 LUT 标定与平台旋转中心拟合 | 向下兼容 | —— |
| `0.3.0` | `2026-10-20` | 新增能力 | 优化 9 点轴像素标定；新增 4/8 视野外缘圆心与 Notch 8 层截面角度定位 | 向下兼容 | —— |
| `0.4.0` | `2026-11-03` | 新增能力 | 新增平场校正与三合一预处理（11.87 ms）、多帧 LUT；畸变校正提速至 5.7 ms | 向下兼容 | —— |
| `0.5.0` | `2026-11-09` | 功能优化 | 重构 4/8 视野外缘提取（适配反光台与去边环双圆弧）及水平线双极性检测 | 向下兼容 | —— |
| `1.0.0` | `2026-11-20` | 功能优化 | 8 视野过曝自适应、9 点标定 1.5X~20X 泛化、圆心偏置抗暗斑并降至 68 ms，发布 1.0.0 正式版 | 向下兼容 | —— |

---

## [1.0.0] - 2026-11-20

- **变更类型**：功能优化（正式发布基线，Tag：`v1.0.0`）
- **兼容性**：向下兼容

### 变更内容
1. **8 视野 / 4 视野过曝自适应重构**（`src/c_api/four_view_edge_circle.cpp`）
   - 针对 `EdgeImage-11.19` 整图 94% 区域饱和至 255 DN 的过曝工况，改为沿法线方向做极坐标重采样与双极性有符号梯度积分，解除对绝对亮度阶跃与整行分位数的硬依赖。
   - 引入跨视野共圆一致性共识机制，个别视野边缘微弱时由其余 7 个视野拟合出的全局基准圆引导补提，避免局部缺失导致整组失败。
   - View 7 Notch 定位引入极坐标动态规划（Polar-DP）结合振荡粗糙度滤波与同坡单调截面求交，抑制过曝亮点与微尘跳变。
2. **9 点轴像素标定全倍率泛化**（`src/modules/axis_pixel_calibration.cpp`）
   - 采用倍频程形态学金字塔与多尺度 DoG 自适应核径，覆盖 1.5X（圆点半径约 15 px）至 20X（半径超 200 px）全部倍率；采用 120 条径向射线一阶导数剖面与 8 扇区封闭性校验，剔除辅助 Mark 误锁。
   - 支持 20X 大步长移轴导致外围 8 点移出视野的空帧安全跳过，结合 RANSAC 仿射共识求解像元当量与相机安装倾角。
   - 新增导出接口：`Wafer_DetectAxisCalibMarkerDot`、`Wafer_CalibrateAxisPixelPoints`。
3. **圆中心偏置抗暗斑咬边与提速**（`src/modules/circle_center_offset.cpp`）
   - 改用二进高斯金字塔粗检估计光学边缘宽度，沿 180 条径向射线做切向邻域平滑与高斯一阶导亚像素过零点定位，消除内侧暗腐斑（如 `20261120/20X.bmp`）造成的单向咬边偏心。
   - 采用 Taubin 代数初值 + 10 轮 Gauss-Newton 正交拟合，加入 2 次/4 次谐波（$e_2 \le 0.06, e_4 \le 0.035$）与 8 扇区覆盖率校验；引入延迟原图精化策略降低全分辨率遍历耗时。

### 验证结果
- **8 视野 / 4 视野**：通过含 `EdgeImage-11.19` 在内的全部 11 组真实产线数据集，5120×5120 八视野联合解算约 320 ms，圆拟合 RMS 残差 5~20 μm，Notch 重复性优于 $\pm 0.002^\circ$。
- **9 点轴像素标定**：14 张 1.5X~20X 产线实图（含 20X 仅中心单点在视野内场景）100% 通过，像元当量重复性优于 0.0001 μm/px。
- **圆心偏置**：4096×4096 单图耗时由 213 ms 降至 68 ms；`20261120/20X.bmp` 及历史 111 张实图、15 类极端合成工况全部通过。
- **产线基线**：整理完成 11 项核心能力、30 个导出 C ABI 接口，于 2026-11 在粤芯（2 条产线）、新核芯（1 条产线）、斯达（3 条产线）上线验证。

---

## [0.5.0] - 2026-11-09

- **变更类型**：功能优化
- **兼容性**：向下兼容

### 变更内容
1. **4/8 视野反光台与去边环双圆弧重构**（`src/c_api/four_view_edge_circle.cpp`）
   - 在 `extractEdgeDirectional` 中引入倒角暗谷确认状态机与局部双窗口候选提取（`extractRowCandidates`），同时兼容纯黑背景、反光金属台（底噪 65~75 DN）与暗场窄脉冲亮线（峰值 30~80 DN）。
   - 新增 2D 连续圆弧链聚类（`extractCandidateArcs`）与切线斜率约束（对角 $|dx/dy| \in [0.45, 1.85]$、正交 $|dx/dy| \le 0.35$），自动分离去边环内外双圆弧并过滤 5X 晶圆内部 IC 电路纹理。
   - View 7 增加物理深度窗 $\text{depth} \in [-0.25, +1.35]\text{ mm}$ 与链长滤波（$\ge 15$ 点），滤除凹槽内微尘干扰。
2. **水平标定线双极性高通与对称中轴重构**（`src/modules/line_angle.cpp`）
   - 弃用单一 `THRESH_BINARY_INV | THRESH_OTSU` 暗线假定，改为垂直一维自适应高通滤波（`|I - I_bg|`）与水平长程闭运算（`kw × 1`），同时捕获暗线、亮线与宽条带。
   - 增加垂直分层聚类与成对伴随边缘对称中轴合成（$y_{\text{center}} = (y_{\text{top}} + y_{\text{bottom}}) / 2$），解决宽条带单侧拉偏问题。

### 验证结果
- **4/8 视野**：全部 11 组真实产线集（7 组 8 视野 + 4 组 4 视野，含去边环 `EdgeImage_8`、1.5X/2.5X 厚片倒角、5X 电路片）100% 通过，耗时约 315 ms。
- **水平标定线**：`CameraAjustCalibration` 目录下 4096×4096 实图 `Mark_1/2/3.bmp` 全部通过（角度分别为 +0.0045°、+0.0074°、+0.0051°，互差 $\le 0.0029^\circ$，单图耗时约 109 ms）；双视野联合对齐耗时 237.76 ms（含看板绘制）。

---

## [0.4.0] - 2026-11-03

- **变更类型**：新增能力
- **兼容性**：向下兼容

### 变更内容
1. **平场校正与三合一预处理流水线**（`src/modules/flat_field.cpp`）
   - 新增导出接口：`Wafer_CalibrateFlatField`、`Wafer_ApplyFlatFieldCorrection`、`Wafer_ApplyPreprocessPipeline`。
   - 支持中心 1/4 区域归一化与 `max_gain_clamp`（默认 3.5）保护、32 位浮点 TIFF/BIN 增益配方导出及原地（In-Place）校正。
   - 三合一接口在单次内存遍历内融合暗场扣除、平场增益与 LUT 查表，消除中间缓冲分配。
2. **多帧反射率 LUT 标定升级**（`src/modules/reflectance_lut.cpp`）
   - 新增导出接口：`Wafer_CalibrateReflectanceLutMultiFrame`，支持每阶（5%、50%、75%、90%）输入 $N$ 帧图像经 32 位浮点平均去噪后做单调 PCHIP 样条拟合。
3. **点阵畸变在线校正提速**（`src/modules/distortion_correction.cpp`）
   - 将 `Wafer_CorrectImageByDotGridTemplate` 由逐像素求解三阶逆多项式改为预计算逆向映射网格表 + 定点化 `cv::remap` 空间插值。

### 验证结果
- **平场与流水线**：在 5X 实图集（暗场及 4 阶标片各 32 帧共 160 张 4096×4096 图像）上验证，非均匀度 NU 由 3.98% 降至 1.02%，三合一处理单帧耗时 11.87 ms（与分步串行 16,777,216 像素零差异）。
- **多帧 LUT**：拟合优度 $R^2$ 达到 1.0000，单帧查表耗时约 0.5 ms。
- **畸变校正**：4096×4096 全画幅单帧在线校正耗时由 2.5~4.8 秒降至 5.7 ms（>175 fps），重投影几何残差 < 0.0001 px。

---

## [0.3.0] - 2026-10-20

- **变更类型**：新增能力
- **兼容性**：向下兼容

### 变更内容
1. **四视野 / 八视野晶圆外缘圆心与 Notch 角度定位**（`src/c_api/four_view_edge_circle.cpp`）
   - 新增导出接口：`Wafer_FindFourViewEdgeCircle`（40 字节结果结构）与 `Wafer_FindEightViewEdgeCircle`（48 字节结果结构，增加 `notch_angle_deg`）。
   - 实现机械台物理坐标映射与 7+1 两阶段拟合，在 View 7 的 0.3~1.0 mm 径向深度范围内按 0.1 mm 步长取 8 层等深截面左右交点中点并取中位数求解 Notch 角度。
   - 缺口不可辨时仍保底返回有效圆心，仅将 `notch_angle_deg` 置 `NaN`。
2. **9 点标定与坐标转换优化**（`src/modules/axis_pixel_calibration.cpp`）
   - 新增导出接口：`Wafer_CalibrateAxisPixelGrid`、`Wafer_TransformPixelToAxis`、`Wafer_TransformAxisToPixel`。
   - 引入多尺度 DoG 背景消除与动态分位数二值化，解决不同曝光下特征提取不稳定问题。

### 验证结果
- **8 视野 / 4 视野**：完成历史 1.5X / 2.5X 真实样本及合成几何验证，Notch 角度重复性达 $\pm 0.001^\circ$，单次处理耗时约 330~375 ms。
- **9 点标定**：测试集特征提取成功率 100%，像元物理当量误差 < 0.0001 μm/px。

---

## [0.2.0] - 2026-09-07

- **变更类型**：新增能力
- **兼容性**：向下兼容

### 变更内容
1. **5 视野联合点阵畸变标定**（`src/modules/distortion_correction.cpp`）
   - 新增导出接口：`Wafer_CreateMultiViewDotGridDistortionTemplate`、`Wafer_CreateMultiViewDotGridTemplateFromFiles`。
   - 支持平移 [中心, 左上, 左下, 右上, 右下] 5 视野采图，利用 Huber 鲁棒加权最小二乘求解全局三维三阶双多项式模板，支持 `.json` 与 `.bin` 读写及 3×3 拼接诊断大图输出。
2. **圆中心与图像中心偏移计算**（`src/modules/circle_center_offset.cpp`）
   - 新增导出接口：`Wafer_FindCircleCenterOffset`，计算晶圆圆心相对 `(W/2, H/2)` 的偏差 `(dx, dy)` 并输出标注图。
3. **反射率光电响应 LUT 标定与查表**（`src/modules/reflectance_lut.cpp`）
   - 新增导出接口：`Wafer_CalibrateReflectanceLut`、`Wafer_CalibrateReflectanceLutFromFiles`、`Wafer_ApplyLutToImage`、`Wafer_SaveLutToFile`、`Wafer_LoadLutFromFile`。
4. **平台旋转中心计算**（`src/modules/rotation_center.cpp`）
   - 新增导出接口：`Wafer_CalculatePlatformRotationCenter`、`Wafer_CalculatePlatformRotationCenterFromFiles`，支持多角度旋转点序列最小二乘圆拟合与粗差剔除。

### 验证结果
- **5 视野畸变标定**：全像面 RMS 残差约 0.20 px。
- **圆中心偏移**：2048×2048 单核耗时约 32 ms，拟合半径标准差 < 0.07 px。

---

## [0.1.0] - 2026-08-03

- **变更类型**：新增能力（初始版本）
- **兼容性**：——

### 变更内容
1. **建立 SDK 基础架构与 C ABI 规范**（`CMakeLists.txt`、`include/wafer_calib/c_api/wafer_calib_c.h`）
   - 确定 C++17 / OpenCV 4.x 编译体系与 Windows x64 动态库导出方式；统一 Mono8 连续内存约定、调用方缓冲区管理与错误码定义（`0/1/2/3/4/5/6/999`）。
2. **初始四个核心算法模块**
   - 暗场背景降噪（`src/modules/noise_reduction.cpp`）：导出 `Wafer_CreateDarkFrameTemplate`、`Wafer_CreateDarkFrameTemplateFromFiles`，支持均值、中值、3-Sigma 剔除均值。
   - 四十字 Mark 定位（`src/modules/mark_center.cpp`）：导出 `Wafer_FindFourCrossMarkCenter`，求解四象限十字对角线交点。
   - 水平标定线角度检测（`src/modules/line_angle.cpp`）：导出 `Wafer_FindHorizontalLineAngle`，测量暗色标定直线倾角。
   - 单视野点阵畸变校正（`src/modules/distortion_correction.cpp`）：导出 `Wafer_CreateDotGridDistortionTemplate`、`Wafer_CorrectImageByDotGridTemplate`、`Wafer_SaveDistortionTemplateToFile`、`Wafer_LoadDistortionTemplateFromFile`。

### 验证结果
- 完成初始 C++ 示例工程（`samples/`）与基础单元测试（`tests/`）构建通过，Release 编译 0 error。
