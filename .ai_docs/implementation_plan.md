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
