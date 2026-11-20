# 8 视野 / 4 视野晶圆圆弧求圆心与 Notch 角度定位算法系统性重构方案

## 1. 背景与 `EdgeImage-11.19` 故障根因定位

### 1.1 问题背景
产线新增数据集 `D:\images\谷神星\标准化\8视野圆弧求圆心\EdgeImage-11.19`（8 张 4096×4096 Mono8 BMP，`pixel_size_um = 1.8 um/px`）在旧版 `Wafer_FindEightViewEdgeCircle` 下完全失效（返回无特征错误）。同时用户明确提出要求：**不能每次遇到新异常样本才打补丁，必须从方法论层面剖析旧算法的结构性缺陷，设计覆盖产线各类极端光学与机械工况的高可靠性、高鲁棒性、高兼容性统一算法。**

### 1.2 `EdgeImage-11.19` 实测物理特性与旧算法死锁机理
对 `EdgeImage-11.19` 全部 8 张原图进行像素统计，实测结果如下：
- **V0 ~ V5 及 V7（共 7 个视野）**：`92.8% ~ 94.9%` 的像素完全饱和至 `255`（过曝白载物台背景 + 过曝白晶圆内部），仅晶圆边缘倒角处保留一条极窄深灰暗带，全局最低灰度仅为 `58 ~ 62`（`p0.5 = 67.0 ~ 69.0`），灰度 `< 42` 的像素占比为 **`0.000%`**。
- **V6（顶部正交视野）**：上方存在大面积深灰吸盘空槽（`min = 57`，`p50 = 116.0`，`255` 饱和占比 `48.8%`），下方过渡到晶圆过曝区域。
- **物理共圆边**：沿着晶圆外侧指向圆心的方向，全 8 视野共同存在的唯一连续圆周是**暗倒角内边界**（灰度从约 `60` 跃升至 `255` 的正极性上升沿，半径约 `149.7124 mm`）；暗倒角外边界在 V6 吸盘空槽处缺失。

旧版实现（`src/c_api/four_view_edge_circle.cpp` 历史版本 `extractRowCandidates`）存在**三重绝对灰度硬阈值死锁**，导致对 `EdgeImage-11.19` 检出点数为 `0`：
1. `if (row[x] < 42.0)`：入口条件硬性要求起点灰度低于 `42`，而过曝图像最小灰度已抬升至 `57 ~ 62`；
2. `b < 40.0`：背景百分位基线同样写死 `< 40`；
3. `s < 254.5`：高台阶上限写死 `< 254.5`，直接拒识所有饱和至 `255` 的晶圆内表面（即使把 `row[x] < 42` 放宽依然会被 `s < 254.5` 拦截）。

---

## 2. 旧算法方法层面五大结构性弊端剖析

通过逐行审查旧版架构（`extractRowCandidates` + `extractCandidateArcs` + `filterEdgeWithSlope` + `selectBestOuterArcs` + `Wafer_FindEightViewEdgeCircle` View 7），识别出以下五大根本性缺陷：

1. **强依赖绝对灰度硬阈值与单一亮暗假设**：
   - 将暗背景（`< 40`）、非饱和晶圆（`< 254.5`）及正极性跳变写死在扫描入口；
   - 一旦现场出现光源过曝（灰度抬升 + 255 饱和）、欠曝、强光照渐变（30→170）或亮场背光极性反转（白背景 235 + 黑晶圆 25），整条边缘直接“失明”。
2. **笛卡尔逐行/转置扫描的几何失真与正交割裂**：
   - 对 45° 对角视野按固定 $y$ 行扫描，切向分辨率退化且梯度方向与扫描轴成 45° 夹角；对正交视野必须依赖人工硬编码的转置方向与 `scan_from_right` 分支；
   - `extractRowCandidates` 以每 8 像素跨步试探、`step=4` 相邻视野扫描步距过大，导致窄脉宽亮线或微弱特征漏检。
3. **局部贪心链条追踪缺乏全局结构约束**：
   - 先提取单行零碎跳变点再按局部线性预测拼接短链，在厚晶圆高反光宽倒角内侧易粘连激光字符（如“5A”）、表面污渍或斜划痕，在车刀纹金属载物台背景下极易断链或连成伪链。
4. **选弧阶段依赖 `mean_r` 最大外弧贪心 + 单纯二次替换，缺乏几何共圆共识**：
   - 先各自取最外侧候选拟合初始圆，若多个视野外侧被车刀纹伪链或局部遮挡污染，初始圆即已跑偏，后续 `pass < 2` 替换极易陷入局部最优。
5. **View 7 Notch 分离与高精度抗干扰能力脆弱**：
   - 旧版在 Notch 区间 `[left - 60, right + 60]` 内仅用全局最小/最大越界 `x` 作为区间边界，任意孤立毛刺点即可导致正常弧被误切或 Notch 凹口内车刀纹混入轮廓；同时缺乏针对平滑缓坡与周期性刀纹的区分度量。

---

## 3. 新一代四阶段统一架构设计原理

针对产线常见及极端工况，在严格保持 [`wafer_calib_c.h`](file:///d:/Projects/opencvProject/WaferCalibSDK/include/wafer_calib/c_api/wafer_calib_c.h) 中 C ABI 签名、结构体布局、只读输入契约及错误处理完全不变的前提下，在 [`four_view_edge_circle.cpp`](file:///d:/Projects/opencvProject/WaferCalibSDK/src/c_api/four_view_edge_circle.cpp) 重构出物理一致的四阶段统一架构：

### 阶段 1：极坐标展平重采样（`extractPolarStrip`）
- 由 `stage_xy_mm` 前四视野轴坐标均值构建 `approx_center` 与参考半径 $r_0$，确定图像坐标系下由外向内径向单位向量 $(\hat{d}_u, \hat{d}_v)$ 与切向单位向量 $(\hat{t}_u, \hat{t}_v)$；
- 对任意视野（无论 45° 对角还是 0°/90° 正交）统一重采样至极坐标 $(\theta, s)$ 条带（$s = r_0 - \rho$ 由晶圆外侧向内侧递增），**从几何物理上把所有圆弧拉直为近水平直线**，彻底消除斜向采样失真与象限特判，天然兼容任意图像尺寸与像素当量。
- 在垂直边缘方向（切向）支持 3-tap 抗混叠滤波，提升弱对比度下的信噪比。

### 阶段 2：多尺度有符号 Radon 变换与亚像素精细提取（`computeRadialFeatures` + `extractArcsSignedRadon`）
- **真空白图保护**：仅对有效像素区使用真实极差 `max - min < 4.0` 拒识（避免低分位数误杀仅占 0.2% 面积的极细亮线，同时 100% 拒识纯白/纯黑饱和无特征图）。
- **无绝对灰度阈值的相对结构特征**：结合径向高斯一阶导数 $g$（精细定位）与 $O(1)$ 前缀和构造的中尺度双窗阶跃 $s$（抑制孤立高频毛刺与微颗粒），融合为截断有符号响应 `signed_resp`。
- **单次双极性 Signed Radon**：在极坐标 $(\theta, s)$ 空间沿斜率 `-0.22 ~ +0.22` 做单次有符号 Radon 累加（大于 1500 col 时 2x 径向分箱加速）。周期性金属车刀纹与高斯白噪声在有符号积分下正负自然抵消归零，真实圆弧相干增强；一次 Radon 同时提取正极性（`+1`，外暗内亮）与负极性（`-1`，外亮内暗，如亮场背光反转）多条平行/嵌套候选弧。
- **亚像素精定位与鲁棒二次拟合（`fitRobustQuadraticArc`）**：回到原始 1px 梯度图 `grad` 上做 3 点抛物线亚像素峰值定位，执行 4 次 MAD 鲁棒二次拟合与物理切线斜率/弧长/RMS 校验；并通过 `cv::parallel_for_` 多核并行处理基础视野。

### 阶段 3：全局跨视野共圆共识与困难视野引导补提（`selectConsensusForPolarity` + `guidedReextractViewArc`）
- **优先正极性、失败自动切换负极性**（兼顾双去边环与亮场背光反转）。
- **广泛张角三点定圆枚举 + 全视野共识投票**：优先从几何张角最大的四对角视野组合中确定性枚举三点外接圆假设（并按同边间隙阈值 `same_edge_gap = min(0.10, max(0.025, 25*scale))` 区分同边/内外环），逐一匹配各视野最优同圆候选并做 Gauss-Newton 正交几何圆拟合，锁定所有全视野共圆假说中**半径最外侧、RMS 最优**的真实晶圆主外圆弧（彻底免疫 `EdgeImage-11.19` V6 空槽缺失外侧暗带导致的伪圆弧诱捕）。
- **部分共识窄带引导补提**：当少数视野因严重局部遮挡或极弱对比度导致 Radon 漏检时，若剩余至少 `max(3, n_views - 2)` 个视野形成高精度共识圆，则以其引导缺失视野在 `[-0.35, +0.35] mm` 极坐标窄带内定向补提同极性圆弧，大幅提升极端遮挡容错率。

### 阶段 4：View 7 Polar-DP（Viterbi）精确轮廓跟踪与 Notch 分离（`extractView7ProfileDP` + `findNotchSpan` + `calcNotchAngle`）
- 基于前 7 视野高精度共识基准圆，在 View 7 围绕 `depth_mm in [-0.35, +1.50] mm` 展开 512 射线深度窄带，沿用胜出极性提取全局最优单一连续轮廓：
  1. **单侧非单调振荡粗糙度 $R_{\text{osc}}$ 加权（`quiet_w`）**：
     利用有符号梯度前缀和 `pref_gs` 与绝对梯度前缀和 `pref_g` 在 `win_rough = 2 * win_med` 的单侧窗口 $[a, b)$ 上计算：
     $$R_{\text{osc}}(a, b) = \frac{\max\left(0,\; \sum_{i=a}^{b-1}|g_i| - \left|\sum_{i=a}^{b-1} g_i\right|\right)}{b - a}$$
     该算子对**任意过渡宽度的单调阶跃、过曝暗槽上升沿、离焦缓坡及线性光照渐变**严格满足 $R_{\text{osc}} \equiv 0$（零惩罚、绝不将拟合边界向内推偏）；而对**Notch 凹口内的金属车刀纹周期振荡与颗粒噪点**，$\sum|g_i| \gg |\sum g_i|$，可被高权重有效压制。
  2. **正常弧外侧先验（`hit_normal`）**：当射线在正常圆周深度带 `|depth_mm| <= 0.12 mm` 已命中高置信边界时，压制晶圆内部 `depth_mm > 0.15 mm` 处的“5A”激光字符、表面脏污与内去边环干扰。
  3. **Viterbi 全局最优路径 + 同坡单调爬坡（Same-Lobe Hill-Climbing）精定位**：回溯时在 `k0 ± 2` 选定同极性种子点后，沿无加权原始梯度 `grad_raw` 严格递增方向爬坡至真实局部极大值（最多 `max(6, win_med / 2)` 步），彻底消除任何窗口边界截断误差，再执行 3 点抛物线亚像素定位。
  4. **最大连通凹陷段识别 Notch（`findNotchSpan`）**：通过 `depth_thr = max(0.06, 6 * scale)` 提取最大连续凹陷段认定 Notch 物理跨度，免疫孤立毛刺误切正常弧；切除两侧肩部过渡缓冲（`buf_px = max(55, 0.55 / scale)`）及 `cleanRadialOutliers` 清洗后将 V7 正常弧并入 8 视野联合拟合，最后在 `0.3 ~ 1.0 mm` 深度截面计算 Notch 对称中心角。

---

## 4. 接口与 ABI 兼容性保障
- 严格保留 [`wafer_calib_c.h`](file:///d:/Projects/opencvProject/WaferCalibSDK/include/wafer_calib/c_api/wafer_calib_c.h) 中 `Wafer_FindFourViewEdgeCircle`（`WaferEdgeCircleResult`，40 字节）与 `Wafer_FindEightViewEdgeCircle`（`WaferEightViewEdgeCircleResult`，48 字节）的函数签名、调用约定、结构体内存布局、参数校验逻辑、只读输入保障及失败全字段置 `NaN` 行为。
- 已完成编译构建 `build/Release/WaferCalibSDK.dll`，并同步更新部署至 `docs/WaferCalibSDK.dll` 与 `output/CircleCenterOffsetTool/WaferCalibSDK.dll`。


---

# 9 点标定（轴像素标定）多倍率全场景系统性重构方案

## 1. 全倍率实拍数据集排查与旧算法七大结构性弊端

### 1.1 实拍样本深度分析（7 组 63 张 4096×4096 Mono8）
核查 `D:\images\谷神星\标准化\9点标定` 全部图像，涵盖不同倍镜与多种恶劣光学成像条件：
1. **`AxisPixelCalibration`（历史 5X，step = 1.65 mm）**：背景灰度 66~78，目标圆点 96~112，半径 `R ≈ 26 px`；`M1/M8` 视野存在低灰度脏污斑点（`R ≈ 20 px`，77→28）；`M3` 显著离焦；旧版 JSON `M3` 残差高达 `7.844 um (8.709 px)`，全局 `RMS = 2.631 um`。
2. **`AxisPixelCalibration2`（历史 5X，step = 1.65 mm）**：偏暗低照度，背景 50~61，目标 76~91，半径 `R ≈ 26 px`，`M1/M8` 同样存在暗污点。
3. **`AxisPixelCalibration3\1Dot5X`（step = 0.4 mm）**：极高亮度过曝（背景 ~208，圆点饱和 `255`），主圆微小（`R ≈ 7.5 px`）；**旧 DLL 直接失败返回 `code = 4`**。
4. **`AxisPixelCalibration3\2Dot5X`（step = 3.2 mm）**：过曝（背景 ~200，圆点 `255`），十字中心主圆 `R ≈ 13 px`，周边存在约 16 个辅助圆点（`R ≈ 5.5 px`）；**旧 DLL 返回 `code = 4`**。
5. **`AxisPixelCalibration3\5X`（step = 1.65 mm）**：过曝（背景 ~207，圆点 `255`），主圆 `R ≈ 27 px`，其中 `M6/M7/M8` 主圆紧邻图像顶边（`y ≈ 52 px`），周边含辅助圆点 `R ≈ 12 px`。
6. **`AxisPixelCalibration3\10X`（step = 0.8 mm）**：正常曝光（背景 ~138，圆点 ~230），主圆 `R ≈ 52 px`，角隅存在辅助点 `R ≈ 23 px`；**旧 DLL 静默误检辅助点，返回 `code = 0` 但像素当量完全错乱为 `sx = 0.4506, sy = 2.9231 um/px`**。
7. **`AxisPixelCalibration3\20X`（机台步长误设为 `2.7 mm`）**：20X 像素当量约 `0.225 um/px`，满视野仅约 `0.92 mm × 0.92 mm`。由于 `2.7 mm >> 0.92 mm`，`M0` 拍到离焦主圆（`R ≈ 98 px`），`M1/M3/M5/M7` 视野内仅有巨幅大白十字臂边带而**完全无圆**，`M2/M4/M6/M8` 则分别落入四个不同象限的角隅辅助圆点（`R ≈ 37 ~ 49 px`，且 `M2/M4` 存在像散、`M6` 边缘有局部缺损）；**旧 DLL 返回 `code = 4`**。

### 1.2 旧版 [`axis_pixel_calibration.cpp`](file:///d:/Projects/opencvProject/WaferCalibSDK/src/modules/axis_pixel_calibration.cpp) 方法层面七大弊端
1. **5X 专属尺度硬编码**：固定 DoG 核、固定连通域面积上下限、固定裁剪框与 `26.5 px` 先验评分，在 `1.5X`（`R ≈ 7.5 px`）、`2.5X`（`R ≈ 13 px`）、`10X`（`R ≈ 52 px`）与 `20X`（`R ≈ 98 px`）下系统性失效或误锁辅助点。
2. **全局百分位阈值被十字臂与大亮块劫持**：旧版基于 `98% ~ 99.5%` 全局灰度分位数二值化；当十字臂面积远大于圆点或图像过曝时，阈值被大面积白条带拉高或拉穿。
3. **`fitCircleTaubin` 数学公式缺陷**：`A0` 计算项 `Var_z * Cov_xy` 漏减 `Mz * Mz` 耦合项，小张角或局部噪声下引入系统性拟合偏置。
4. **未按尺度自适应平滑的原始 3×3 Sobel 梯度取无符号极值**：对离焦缓坡边缘（如 `AxisPixelCalibration M3` 或 `20X M0`）极易触发多峰或噪声偏移，缺乏亚像素抛物线拟合与符号极性方向一致性约束。
5. **缺乏拓扑上下文与极性统一校验**：未利用主标记圆周围正交/斜交十字臂先验区分主圆与辅助点，也缺乏圆形度与背景差异度自适应校验。
6. **无跨视野多帧仿射共识与防混叠拦截**：单帧检出后直接全量最小二乘，既不能容忍少数超视野无圆帧，也无法拦截如 `20X` 跨不同物理点形成的混叠假标定解。
7. **`orthogonality_skew_deg` 计算受 ±180° 跨越污染**：当安装旋转角接近 `-180°`（如 `AxisPixelCalibration3` 全组），传统角度差值未考虑向量正交点积周期包裹，导致正交度偏差报错。

---

## 2. 新一代多尺度无阈值 9 点标定核心架构

在保持 [`axis_pixel_calibration.hpp`](file:///d:/Projects/opencvProject/WaferCalibSDK/include/wafer_calib/modules/axis_pixel_calibration.hpp) 与 [`wafer_calib_c.h`](file:///d:/Projects/opencvProject/WaferCalibSDK/include/wafer_calib/c_api/wafer_calib_c.h) 既有 C ABI 100% 兼容的前提下，在 [`axis_pixel_calibration.cpp`](file:///d:/Projects/opencvProject/WaferCalibSDK/src/modules/axis_pixel_calibration.cpp) 构建四级鲁棒算法链：

1. **精确圆拟合底座（`fitCircleTaubin`）**：
   - 修复 Chernov Taubin 正交代数矩公式，并在收敛后叠加 10 次 Gauss-Newton 几何距离精化（直接最小化 $\sum (r_i - R)^2$）。
2. **6 级倍频程可分离形态学顶帽/黑帽金字塔（`detectMarkerDotCandidates`）**：
   - 使用可分离 `MORPH_RECT`（$O(1)$ 复杂度，单张 4K 图像仅需约 `18~25 ms`）覆盖 `R = 4 px ~ 220 px` 连续尺度空间，同步提取正（暗底亮圆）与负（亮底暗圆）双极性局部相对结构极值，彻底脱离绝对灰度依赖与大面积十字臂的面积劫持。
3. **尺度自适应 120 射线精细定界与双物理防伪门控（`refineAndVerifyCircle`）**：
   - 按候选半径缩放高斯平滑核（$\sigma \propto R$）与径向双边阶跃步距，在 120 条 360° 射线上搜索同极性最大有符号一阶差分并做 3 点抛物线亚像素定位，经 MAD 迭代权重迭代求解精确圆心与半径。
   - **8 扇区 360° 封闭性校验**：将 120 射线均分为 8 扇区（每扇区 15 射线），要求有效在界扇区不少于 6 个且至少 `(valid_sec_cnt - 1)` 个扇区的中位梯度峰达到全局 80 分位峰值的 `28%`（下限 `2.5`），从几何完备性上杜绝直线台阶边、划痕、L 型拐角等非闭合边界伪响应（彻底拦截 `20X M7` 十字臂垂直台阶边旁的假斑点）。
   - **一阶背景平面去趋势、斜坡跨度抑伪与核区平整度校验**：对外环局部拟合一阶倾斜平面消除强烈线性光照渐变，剔除背景平面跨直径斜坡总跨度过大（`plane_span > 0.85 * contrast + 8.0`）的明暗大台阶虚高样本；验证局部 `SNR >= 4.5`、`contrast >= 8.0`、核心平坦覆盖率 `core_ok >= 0.80` 及内部离散度 `in_mad <= max(0.20 * contrast, 1.5 * out_mad)`。
   - **十字臂上下文拓扑评分**：统计圆周外 `1.5R ~ 5.5R` 范围内 0°/90°/180°/270° 主轴及 ±45° 对角线上同极性十字臂存在证据，大幅拉升主标记圆优先级（准确区分 `2.5X / 5X / 10X` 主圆与辅助点）。
4. **跨视野物理共识、缺帧容错与防混叠校验（`calibratePoints` + `renderDiagnostic`）**：
   - 将各帧合法候选按**极性一致性 + 降序半径聚类**分组，确保优先锁定公共主十字圆（`10X` 优先锁定 `R≈52px` 组）。
   - 在有效标定帧（最少仅需 4 帧即可建仿射模型）中通过**最大面积非共线三点仿射共识**筛选几何内点，并对视野内的未检出帧或被污染帧按共识仿射预测位置进行局部导向复检（自动消除 `AxisPixelCalibration M1/M3/M8` 暗污点与离焦影响）。
   - **跨视野防混叠卫士**：检验所有共识点（`>= 4` 个且轴坐标非共线）、最大/重投影残差与仿射退化率，拒绝如 `20X` 跨多倍视野误拍不同角隅辅助圆点所导致的错误标定输出（返回明确错误码，同时逐帧检测接口 [`Wafer_DetectAxisCalibMarkerDot`](file:///d:/Projects/opencvProject/WaferCalibSDK/include/wafer_calib/c_api/wafer_calib_c.h) 可精准返回每帧是否有圆及精确圆心/半径）。
   - **正确正交斜偏角度**：利用旋转后的图像 $u, v$ 基向量夹角余弦点积计算 `orthogonality_skew_deg`，彻底消除 `-180°` 安装角附近的符号突变误差。
   - **自适应诊断大图（`renderDiagnostic`）**：按 `clamp(5*R, 120, 600)` 自适应裁剪放大每个网格单元，清晰标识 `NO CIRCLE / IGNORED` 超视野无圆空帧，采用轴边界归一化坐标系渲染高精度残差矢量分布图。


---

# `Wafer_FindCircleCenterOffset`（圆中心与图像中心差值）全尺度鲁棒重构方案

## 1. 背景与旧版算法缺陷定位

对用户提供的 [`images/求圆中心与图像中心的差值/20261120/20X.bmp`](file:///d:/Projects/opencvProject/WaferCalibSDK/images/求圆中心与图像中心的差值/20261120/20X.bmp)（4096×4096 Mono8）、历史目录 `20260822_0`（48 张 2048×2048）及跨倍率数据集进行深入实测分析后，发现旧版 [`circle_center_offset.cpp`](file:///d:/Projects/opencvProject/WaferCalibSDK/src/modules/circle_center_offset.cpp) 虽然在 `20261120/20X.bmp` 上能返回 `ret = 0`，但方法层面存在以下结构性缺陷：

1. **固定 `DoG(9, 65)` 空心化与边缘暗斑粘连**：
   - `20261120/20X.bmp` 的亮圆半径 `R ≈ 108 px`（直径约 `216 px`），远超 `GaussianBlur(65, 65, 15.0)` 尺度，使目标被差分为空心亮环；圆周内侧 `r ≈ 103..107 px` 处天然存在一圈腐蚀微暗斑，`DoG` 阈值分割轮廓直接沿着暗斑向内凹陷咬边，导致实测 `Circ = 0.722`、`RMS = 0.742 px`、拟合中心左偏且半径缩水至 `107.228 px`。
2. **`98%~99.5%` 全局直方图高响应分位数被大目标/十字臂劫持**：
   - 遇到过曝 `205->255` 十字臂或巨型目标时，前 `0.5%~2%` 高响应像素被条臂独占，圆形特征直接漏检（`code = 4`）。
3. **固定面积、半径硬阈值与全图 4K/2K 计算冗余**：
   - 旧版写死 `area < 250`、`fit_r < 10.0`，导致 `1.5X`（`R ≈ 7.5 px`）及微小点全军覆没；同时在 `4096×4096` 上单帧耗时高达 `213.2 ms`。
4. **轮廓整数化 Kåsa 拟合、缺乏遮挡 RANSAC 与形状防伪**：
   - 在半径 `R = 320 px` 叠加边缘单点脏污时，腐蚀/闭合切口与最小二乘外弧被脏污切断（误差 `312.9 px`）；对微弱对比度加噪声（`dI = 12, sigma = 3`）直接漏检；正方形、噪声斑等缺少谐波形态与背景平面抑伪门槛。
5. **高分辨率标注可读性差**：
   - 4096×4096 图像上仍使用固定 `0.55~0.75` 号字体和 `40 px` 十字，缩小全图时 HUD 几乎不可见。

---

## 2. 新一代三阶段统一重构架构

在保持 [`circle_center_offset.hpp`](file:///d:/Projects/opencvProject/WaferCalibSDK/include/wafer_calib/modules/circle_center_offset.hpp) 与 [`wafer_calib_c.h`](file:///d:/Projects/opencvProject/WaferCalibSDK/include/wafer_calib/c_api/wafer_calib_c.h) 中 C/C++ ABI 与只读契约 100% 不变的前提下，在 [`circle_center_offset.cpp`](file:///d:/Projects/opencvProject/WaferCalibSDK/src/modules/circle_center_offset.cpp) 构建三阶段算法链：

### 阶段 1：二进高斯金字塔多尺度候选提议（`proposeCircleCandidates` + `sampleMedianMad`）
- **空白图极速拒识**：全局极差 `g_max - g_min < 6.0` 在 `< 0.5 ms` 内直接拦截纯白/纯黑无特征图。
- **高效倍频程金字塔与延迟 `lvl=0` 策略**：建立 `pyr[0..5]`（最低分辨率下限 `128 px`），对于 `max(W, H) >= 2500` 超大图优先从 `lvl = 1`（`2048×2048`）向下搜索（`lvl = 1` 采用 `ks ∈ {15, 31}`、`r_lo_l = 2.0`，已无缝覆盖全图 `R ∈ [4.0, 48.0] px` 且无需再加 `GaussianBlur`），跳过 `4K` 原图形态学，仅当无候选验证通过时才触发 `lvl = 0`（`ks = {15}`）补检极小目标，将 `4096×4096` 耗时从 `213.2 ms` 降至 **`68.1 ms`**。
- **双极性可分离形态学 + 最粗层平面去趋势 + 大占空比基线**：每层运行 `MORPH_RECT` Top-Hat / Black-Hat，最粗层额外叠加一阶最小二乘平面去趋势差分图；`sampleMedianMad` 在检测到 `q50 > 0.25 * max_val` 时自动切换 `q15` 低尾基线，确保占空比超过 `50%` 的巨圆（如 `Giant R=420` 占 `52.8%` 面积）完整成块提取。

### 阶段 2：边缘宽度自适应 180 射线精定位与多维物理防伪（`refineAndVerifyCircle`）
- **实测光学边缘宽度 `w_edge`**：对每个粗候选沿 360° 采样计算**角度中位径向剖面**（对局部暗斑与 25% 遮挡天然鲁棒），在 `1 px` 高斯一阶导数上求半高全宽 `w_edge`，自适应确定平滑宽度 `sig_r = clamp(0.22 * w_edge, 0.85, 5.0)` 与差分步距 `step_px = clamp(0.30 * w_edge, 1.0, 5.0)` —— 在 `20X.bmp` 上避开内侧腐蚀暗斑并精准锁住外边缘，同时在重度离焦（`sigma = 12, w_edge = 29 px`）下自动放宽。
- **亚像素定界与确定性 RANSAC + Taubin + Gauss-Newton 拟合**：
  - 180 射线极坐标重采样 + 循环 3-tap 切向平滑 + 1D 径向高斯滤波 + 3 点抛物线亚像素插值；
  - 采用大张角三点确定性 `ransacInitCircle` 初始化器（彻底解决部分遮挡质心偏移），结合修正 Chernov Taubin 与 10 轮 Gauss-Newton 几何正交精化，迭代 MAD 剔除离散污点与孤立缺口。
- **五重物理与几何防伪门控**：
  1. 界内射线及内点率门槛（`ib_cnt >= 72`、`inlier >= 48`、`inl_ratio >= 0.55`）；
  2. 相对圆度硬门槛（`frms <= max(0.75, 0.032 * R)`），拦阻内部污渍团并兼容边角像散小圆；
  3. 2 次/4 次谐波形状防伪（椭圆度 `e2 <= 0.06`、方形度 `e4 <= 0.035`），拒识方形、矩形与菱形；
  4. 8 扇区 360° 封闭性校验（允许最多 2 个局部遮挡扇区，拦截直线台阶与单侧光斑）；
  5. **一阶背景平面去趋势环形对比度校验**：沿最终内点角度采样内环、120°×8 径采样外环并扣除一阶平面（`contrast >= 7.0`、`snr >= 3.6`、`core_ok >= 0.72`），并以 `plane_span > 0.85 * contrast + 8.0 && out_mad > 0.08 * plane_span` 拦截大台阶虚坡（同时放行真线性光照渐变与空心亮环）；缺失 2 扇区时触发加严 SNR/均匀度护栏。
- **综合质量与拓扑打分**：综合几何圆度、对数压缩 SNR、尺度权重、视场中心距离惩罚、实心核奖励及 `[4R, 30R]` 正交/斜交十字臂探测，稳定胜出多点视野中的主十字中心圆。

### 阶段 3：高分辨率自适应诊断标注（`drawCircleDiagnostic`）
- 按 `ui_scale = clamp(min(W, H) / 1024.0, 1.0, 2.8)` 自适应缩放字体、标记线宽与左上角半透明 HUD 面板，亚像素内点以亮黄色散点精准描绘拟合边界（避免缺口处拉直线），并对标签位置执行边界防裁剪钳制。
