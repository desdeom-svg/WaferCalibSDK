# 验证报告：8 视野 / 4 视野晶圆圆弧求圆心与 Notch 定位算法重构

## 1. 全量自动化单元测试验收结果

| 测试套件 | 测试范围与用例数 | 关键断言阈值 | 实测结果 |
| :--- | :--- | :--- | :--- |
| [`tests/test_four_view_edge_circle.py`](file:///d:/Projects/opencvProject/WaferCalibSDK/tests/test_four_view_edge_circle.py) | 3 个测试（512px 最小宽度 + 高斯噪声、光度增益/偏置变化 + 只读校验 + 圆心 <0.002mm / RMS <3um、非法参数/空白图拒识） | 圆心误差 < 2 um，光度稳定性 < 1 um | **Ran 3 tests in 0.903s — OK** |
| [`tests/test_eight_view_edge_circle.py`](file:///d:/Projects/opencvProject/WaferCalibSDK/tests/test_eight_view_edge_circle.py) | 5 个测试（导出与 48B 结构体、±0.41° Notch 与只读校验、无 Notch/非法/空白图、第 8 视野贡献度、6 类极端产线工况压力测试） | 极端工况圆心误差 < 5~6 um，Notch 误差 < 0.02°~0.03°，全白/纯噪声必须拒识 | **Ran 5 tests in 4.162s — OK** |

其中 `test_extreme_production_conditions` 涵盖的 6 类产线极端合成工况全部一次通过：
1. **亮场背光反转**（白背景 235 + 黑晶圆 25，纯负极性）：圆心误差 < 0.005 mm，Notch 角度误差 < 0.02°；
2. **严重过曝**（白台面 255 + 暗倒角最低 125 + 白晶圆 255 窄暗槽）：圆心误差 < 0.005 mm，Notch 角度误差 < 0.02°；
3. **强光照渐变（30→170）+ 弱对比（18 灰度）+ 高斯噪声（σ=1.8）**：圆心误差 < 0.006 mm，Notch 角度误差 < 0.03°；
4. **单视野 40% 大面积遮挡**（V0 置 400×400 全黑区域）：触发部分共识引导窄带补提，圆心误差 < 0.005 mm；
5. **全白 255 过曝空图拒识**：准确返回特征未找到错误码 `4`，输出字段全置 `NaN`；
6. **纯高斯随机噪声图拒识**：准确拒绝返回错误码 `4` 或 `5`，输出字段全置 `NaN`。

---

## 2. 全量真实产线数据集验收结果（12 / 12 全部 100% 通过）

运行 [`tests/verify_all_eight_view_datasets.py`](file:///d:/Projects/opencvProject/WaferCalibSDK/tests/verify_all_eight_view_datasets.py) 与 `python tests/test_eight_view_edge_circle.py --replay`，对 `D:\images\谷神星\标准化\8视野圆弧求圆心` 下全部 7 组满足 8 视野的数据集、3 组 4 视野数据集，以及 `D:\images\谷神星\标准化\EdgeImage`（同时测 8V 与 4V）合计 12 组数据集进行端到端 DLL 实测：

### 2.1 8 视野真实数据集实测汇总（共 8 组）

| 数据集名称 | 工况与干扰特征 | 像素当量 | 圆心坐标 `(cx, cy) mm` | 半径 `R (mm)` | RMS 残差 | Max 残差 | Notch 角度 | 单次耗时 | 状态 |
| :--- | :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| **`EdgeImage-11.19`** | **新增极端过曝（92.8%~94.9% 像素=255，V6 带吸盘暗槽）** | 1.8 um | `(1.1926, -84.0358)` | `149.7124` | **9.25 um** | 28.56 um | **+0.0057°** | 108.1 ms | **PASS** |
| `EdgeImage_8` | 金属车刀纹底座 + 去边环双圆弧 + V6 暗槽 + V7 槽内刀纹 | 1.8 um | `(1.7550, -83.8931)` | `149.7227` | **7.13 um** | 24.11 um | **+1.0308°** | 188.7 ms | **PASS** |
| `EdgeImage1_8` | 金属车刀纹底座 + 去边环 + V6 暗槽 | 1.8 um | `(1.6823, -84.0015)` | `149.6848` | **8.83 um** | 27.48 um | **+1.0635°** | 170.3 ms | **PASS** |
| `EdgeImage_1.5X_8` | 1.5X 低倍率 + 超暗背景 + 极细亮线 | 3.0 um | `(-1.0822, 84.0840)` | `149.7288` | **18.86 um** | 42.28 um | **-0.1451°** | 102.8 ms | **PASS** |
| `EdgeImage_1.5X_thick_8` | 1.5X 厚晶圆高反光亮倒角 + 脏污 + V7 激光字符“5A” | 3.0 um | `(-0.7432, 84.2087)` | `149.6510` | **21.43 um** | 82.77 um | **-0.4125°** | 126.7 ms | **PASS** |
| `EdgeImage_2.5X_8` | 2.5X 黑底低对比度灰晶圆 | 1.8 um | `(-1.4523, 84.1928)` | `149.7350` | **12.20 um** | 30.58 um | **-0.1530°** | 128.1 ms | **PASS** |
| `EdgeImage_2.5X_thick_8` | 2.5X 厚晶圆亮倒角 + 脏污 | 1.8 um | `(-1.1241, 84.3268)` | `149.6573` | **10.97 um** | 26.76 um | **-0.4108°** | 147.0 ms | **PASS** |
| `EdgeImage` (8V) | 经典黑底亮晶圆 + 表面斜划痕 | 1.8 um | `(-1.8276, -7.1854)` | `149.6729` | **27.43 um** | 79.18 um | **+0.0882°** | 138.9 ms | **PASS** |

### 2.2 4 视野真实数据集回归汇总（共 4 组）

| 数据集名称 | 像素当量 | 圆心坐标 `(cx, cy) mm` | 半径 `R (mm)` | RMS 残差 | Max 残差 | 单次耗时 | 状态 |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| `EdgeImage=4` | 1.8 um | `(-1.1939, 84.4063)` | `149.4639` | **14.32 um** | 42.10 um | 72.5 ms | **PASS** |
| `EdgeImage_1.5X` | 3.0 um | `(-0.6952, 84.0099)` | `149.7268` | **17.12 um** | 44.14 um | 74.3 ms | **PASS** |
| `EdgeImage_5X` | 0.9 um | `(-1.0222, 83.6141)` | `149.6327` | **7.97 um** | 15.39 um | 92.8 ms | **PASS** |
| `EdgeImage` (4V) | 1.8 um | `(-1.8302, -7.1785)` | `149.6698` | **24.48 um** | 72.78 um | 86.7 ms | **PASS** |

> [!NOTE]
> `D:\images\谷神星\标准化\8视野圆弧求圆心` 目录下全部 10 个子目录中，除上述 7 组包含 8 张图片的数据集外，其余 3 组（`EdgeImage=4`、`EdgeImage_1.5X`、`EdgeImage_5X`）均为 4 张图片数据集，且已全部在 4 视野回归测试中通过。`output/EightViewEdgeCircle/dll_replay.json` 已同步更新为最新 Release DLL 回放基线。

---

## 3. `EdgeImage-11.19` 叠加可视化人工核验结果

已生成 8 视野联合拟合可视化图 [`.ai_docs/EdgeImage-11.19_verification.jpg`](file:///d:/Projects/opencvProject/WaferCalibSDK/.ai_docs/EdgeImage-11.19_verification.jpg) 并完成视觉审查：
- **V0 ~ V5**：绿色拟合圆弧在 6 个视野上严格贴合晶圆过曝暗倒角内边界（`60 -> 255` 跃升沿），无偏移与虚警；
- **V6**：上方大面积深灰吸盘空槽被多视野共圆共识与极性统一约束完全规避，绿色拟合圆弧精确贴合下方晶圆物理边缘；
- **V7**：绿色正常弧线与晶圆下缘暗倒角内边界重合良好，红色 Notch 轴线精确穿过底部 V 形缺口对称中心（`Notch Angle = 0.0057°`）。


---

# 9 点标定（轴像素标定）多倍率全场景重构验证报告

## 1. 全量真实产线数据集实测汇总（6 / 6 有效标定组全过 + 20X 逐帧核验与防混叠全过）

执行 [`tests/test_axis_pixel_calibration_all.py`](file:///d:/Projects/opencvProject/WaferCalibSDK/tests/test_axis_pixel_calibration_all.py)（基于 Release [`WaferCalibSDK.dll`](file:///d:/Projects/opencvProject/WaferCalibSDK/build/Release/WaferCalibSDK.dll)），对 [`D:\images\谷神星\标准化\9点标定`](file:///D:/images/谷神星/标准化/9点标定) 下全部 7 组共 63 张 4096×4096 Mono8 图像进行端到端验证：

### 1.1 历史 5X 数据集与 1.5X / 2.5X / 5X / 10X 全倍率标定结果

| 数据集分组 | 工况特点 | 有效点数 | 像素当量 `(sx, sy) um/px` | 宽高比 `aspect` | 安装角 `theta (deg)` | 正交偏差 `skew (deg)` | 全局 RMS 残差 | 最大残差 | 单次总耗时 | 状态 |
| :--- | :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| `AxisPixelCalibration` | 历史 5X，含 M3 离焦及 M1/M8 脏污（旧版 RMS `2.631 um` / Max `7.844 um`） | **9 / 9** | `(0.9003, 0.9005)` | `0.99977` | `-0.1128°` | `-0.0215°` | **0.732 um (0.81 px)** | `1.556 um` | `217 ms` | **PASS** |
| `AxisPixelCalibration2` | 历史 5X，低照度（bg 50~61）及 M1/M8 脏污 | **9 / 9** | `(0.9003, 0.9009)` | `0.99940` | `-0.0937°` | `-0.0434°` | **0.817 um (0.91 px)** | `1.530 um` | `223 ms` | **PASS** |
| `Calib3 - 1Dot5X` | 1.5X 严重过曝（208→255），极小圆 `R ≈ 7.5 px`（旧版失败 `code=4`） | **9 / 9** | `(2.9900, 2.9936)` | `0.99881` | `-179.9945°` | `-0.0154°` | **0.098 um (0.03 px)** | `0.136 um` | `179 ms` | **PASS** |
| `Calib3 - 2Dot5X` | 2.5X 过曝（200→255），`R ≈ 13 px` 主圆 + 16 个 `5.5 px` 辅助点（旧版失败） | **9 / 9** | `(1.8050, 1.8066)` | `0.99915` | `-179.9873°` | `-0.0322°` | **1.364 um (0.76 px)** | `2.169 um` | `189 ms` | **PASS** |
| `Calib3 - 5X` | 5X 过曝（207→255），`M6~M8` 贴近顶边 `y ≈ 52 px` | **9 / 9** | `(0.8998, 0.9003)` | `0.99941` | `-179.9884°` | `-0.0231°` | **0.297 um (0.33 px)** | `0.419 um` | `175 ms` | **PASS** |
| `Calib3 - 10X` | 10X 大圆 `R ≈ 52 px` + `23 px` 辅助点（旧版误选辅助点报错 `0.45/2.92`） | **9 / 9** | `(0.4489, 0.4493)` | `0.99902` | `-179.9796°` | `-0.0236°` | **0.383 um (0.85 px)** | `0.556 um` | `220 ms` | **PASS** |

### 1.2 `AxisPixelCalibration3 - 20X` 逐帧识别、超视野忽略与防混叠验证

| 图像编号 | 物理现象与光学条件 | `Wafer_DetectAxisCalibMarkerDot` 实测输出 | 结论 |
| :---: | :--- | :--- | :--- |
| `Mark_0` | 20X 大主圆（轻度离焦） | 精准检出中心 `(1973.35, 1754.32)`，`R = 97.91 px` | **检出通过** |
| `Mark_1` | 十字臂水平条带，视野内**无圆** | 安全拒识返回 `code = 4`（超视野忽略） | **拒识准确** |
| `Mark_2` | 右上角象限辅助圆点 | 精准检出中心 `(3275.40, 384.42)`，`R = 46.31 px` | **检出通过** |
| `Mark_3` | 十字臂垂直条带，视野内**无圆** | 安全拒识返回 `code = 4`（超视野忽略） | **拒识准确** |
| `Mark_4` | 左上角象限辅助圆点 | 精准检出中心 `(600.01, 444.36)`，`R = 37.37 px` | **检出通过** |
| `Mark_5` | 十字臂水平条带，视野内**无圆** | 安全拒识返回 `code = 4`（超视野忽略） | **拒识准确** |
| `Mark_6` | 左下角带缺损暗边辅助圆点 | 精准检出中心 `(668.00, 3126.04)`，`R = 48.42 px` | **检出通过** |
| `Mark_7` | 十字臂垂直台阶边 + 微弱暗斑，**无圆** | 经 8 扇区封闭性与背景斜坡门控拦截，返回 `code = 4` | **拒识准确** |
| `Mark_8` | 右下角象限辅助圆点 | 精准检出中心 `(3343.79, 3054.92)`，`R = 48.14 px` | **检出通过** |
| **整组联合标定** | 因机台步长设为 `2.7 mm`（远超 `~0.92 mm` 满视野），所检出 5 点分属主圆与 4 个不同物理辅助点 | `Wafer_CalibrateAxisPixelPoints` 防混叠护栏精准触发，返回 `code = 5` 拒绝输出错误像素当量 | **防混叠成功** |

> [!TIP]
> **20X 现场采集步长调优建议**：20X 下实测像素当量约 `0.225 um/px`，4096×4096 满视野宽度仅约 **`0.92 mm`**。本次样本将 9 点移动步长设为 `2.7 mm`（约为满视野的 `2.9 倍`），导致除 `M0` 外其余 8 个点位主圆全部移出视野之外（由十字臂与不同角隅辅助点交替出现）。建议将 20X 9 点标定机台步长修改为 **`0.35 ~ 0.40 mm`**（对应视野内约 `1550 ~ 1780 px` 偏移），即可保证 `R ≈ 98 px` 的同一主标记圆在 9 张图内完整成像并高精度完成 20X 标定。

---

## 2. 12 项极端产线合成工况压力测试与多模块回归验证

运行自动化全量测试 [`tests/test_axis_pixel_calibration_all.py`](file:///d:/Projects/opencvProject/WaferCalibSDK/tests/test_axis_pixel_calibration_all.py)（`Ran 4 tests in 6.015s — OK`）及既有圆弧模块回归测试：
1. **亮场极性反转（`220 → 40`）**：圆心误差 `0.0199 px`，实测 `R = 24.47 px`（真值 `24.5`）；
2. **强光照线性渐变 + 微对比 `+24`**：圆心误差 `0.0145 px`，实测 `R = 24.47 px`（真值 `24.5`）；
3. **极弱对比度（`dI = 16`）**：圆心误差 `0.0178 px`，实测 `R = 24.46 px`（真值 `24.5`）；
4. **重度过曝截断饱和（`205 → 255`）**：圆心误差 `0.0065 px`，实测 `R = 25.15 px`（真值 `24.5`）；
5. **强高斯噪声（`sigma = 5`）**：圆心误差 `0.0675 px`，实测 `R = 24.44 px`（真值 `24.5`）；
6. **低倍微小圆点（`R = 6.5 px`）**：圆心误差 `0.0055 px`，实测 `R = 6.45 px`（真值 `6.5`）；
7. **高倍大幅离焦大圆（`R = 145 px`）**：圆心误差 `0.0111 px`，实测 `R = 144.89 px`（真值 `145.0`）；
8. **图像近边界目标（`cx = 38.4, R = 25`）**：圆心误差 `0.0059 px`，实测 `R = 24.95 px`（真值 `25.0`）；
9. **纯白过曝空图拒识**：准确返回 `code = 4`；
10. **纯高斯噪声空图拒识**：准确返回 `code = 4`；
11. **仅有宽大十字白臂无圆图拒识**：准确返回 `code = 4`；
12. **2 / 9 视野缺失同一标记（7 / 9 共识容错）**：成功忽略 `M2 / M7` 缺失帧，使用 7 帧内点完成高精度标定，`sx = 1.25000 um/px`、`sy = 1.25000 um/px`、`RMS = 0.0029 px`、旋转角 `2.4999°`；
13. **跨模块回归测试**：[`tests/test_four_view_edge_circle.py`](file:///d:/Projects/opencvProject/WaferCalibSDK/tests/test_four_view_edge_circle.py)（`Ran 3 tests in 0.901s — OK`）与 [`tests/test_eight_view_edge_circle.py`](file:///d:/Projects/opencvProject/WaferCalibSDK/tests/test_eight_view_edge_circle.py)（`Ran 5 tests in 4.293s — OK`）全部通过。

---

## 3. 可视化复查结果图清单

全部 14 张全局视野+局部放大对照结果图与 SDK 3000×2400 诊断报表示图均已生成至 [`.ai_docs/axis_pixel_calib_results`](file:///d:/Projects/opencvProject/WaferCalibSDK/.ai_docs/axis_pixel_calib_results) 并完成人工视觉审查：
- 全局与局部对照图（每张均附带全图红框定位及圆点自适应高倍放大拟合轮廓与圆心十字）：
  - [`verify_Calib3_1Dot5X.jpg`](file:///d:/Projects/opencvProject/WaferCalibSDK/.ai_docs/axis_pixel_calib_results/verify_Calib3_1Dot5X.jpg)
  - [`verify_Calib3_2Dot5X.jpg`](file:///d:/Projects/opencvProject/WaferCalibSDK/.ai_docs/axis_pixel_calib_results/verify_Calib3_2Dot5X.jpg)
  - [`verify_Calib3_5X.jpg`](file:///d:/Projects/opencvProject/WaferCalibSDK/.ai_docs/axis_pixel_calib_results/verify_Calib3_5X.jpg)
  - [`verify_Calib3_10X.jpg`](file:///d:/Projects/opencvProject/WaferCalibSDK/.ai_docs/axis_pixel_calib_results/verify_Calib3_10X.jpg)
  - [`verify_Calib3_20X_per_image.jpg`](file:///d:/Projects/opencvProject/WaferCalibSDK/.ai_docs/axis_pixel_calib_results/verify_Calib3_20X_per_image.jpg)（展示 `M0/M2/M4/M6/M8` 精准识别拟合及 `M1/M3/M5/M7` 无圆帧 `NO CIRCLE / OUT OF FOV - IGNORED` 干净忽略效果）
  - [`verify_AxisPixelCalibration_old5X.jpg`](file:///d:/Projects/opencvProject/WaferCalibSDK/.ai_docs/axis_pixel_calib_results/verify_AxisPixelCalibration_old5X.jpg)
  - [`verify_AxisPixelCalibration2_old5X.jpg`](file:///d:/Projects/opencvProject/WaferCalibSDK/.ai_docs/axis_pixel_calib_results/verify_AxisPixelCalibration2_old5X.jpg)
- SDK 原生 3000×2400 诊断报表图（含 3×3 自适应裁剪轨迹图、重投影残差矢量图及指标明细表）：
  - [`diag_Calib3_1Dot5X.jpg`](file:///d:/Projects/opencvProject/WaferCalibSDK/.ai_docs/axis_pixel_calib_results/diag_Calib3_1Dot5X.jpg)
  - [`diag_Calib3_2Dot5X.jpg`](file:///d:/Projects/opencvProject/WaferCalibSDK/.ai_docs/axis_pixel_calib_results/diag_Calib3_2Dot5X.jpg)
  - [`diag_Calib3_5X.jpg`](file:///d:/Projects/opencvProject/WaferCalibSDK/.ai_docs/axis_pixel_calib_results/diag_Calib3_5X.jpg)
  - [`diag_Calib3_10X.jpg`](file:///d:/Projects/opencvProject/WaferCalibSDK/.ai_docs/axis_pixel_calib_results/diag_Calib3_10X.jpg)
  - [`diag_AxisPixelCalibration_old5X.jpg`](file:///d:/Projects/opencvProject/WaferCalibSDK/.ai_docs/axis_pixel_calib_results/diag_AxisPixelCalibration_old5X.jpg)
  - [`diag_AxisPixelCalibration2_old5X.jpg`](file:///d:/Projects/opencvProject/WaferCalibSDK/.ai_docs/axis_pixel_calib_results/diag_AxisPixelCalibration2_old5X.jpg)
  - [`diag_synthetic_7of9_missing.jpg`](file:///d:/Projects/opencvProject/WaferCalibSDK/.ai_docs/axis_pixel_calib_results/diag_synthetic_7of9_missing.jpg)


---

# `Wafer_FindCircleCenterOffset` 重构验证与对比报告

## 1. 新旧实测性能与精度对比（含 `20261120/20X.bmp` 与 `20260822_0`）

| 测试对象 | 工况特征 | 旧版算法表现 | 新版算法实测 | 提升说明 |
| :--- | :--- | :--- | :--- | :--- |
| **[`20261120/20X.bmp`](file:///d:/Projects/opencvProject/WaferCalibSDK/images/求圆中心与图像中心的差值/20261120/20X.bmp)** | 4096×4096，20X 主圆边缘内侧伴随一圈暗腐斑 | `ret=0`，`(1969.764, 1757.062)`，`R=107.228 px`，`Circ=0.722`，`RMS=0.742`，**`213.2 ms`**（轮廓严重咬边缩水） | `ret=0`，**`(1970.190, 1757.229)`**，`offset=(-77.810, -290.771)`，**`R=108.130 px`**，**`Circ=0.977`**，`RMS=0.744`，**`68.1 ms`** | **提速 3.13 倍**；平滑桥接腐斑、贴紧物理真实外边缘，圆度由 `0.722` 跃升至 `0.977` |
| **`20260822_0` 48 帧** | 2048×2048 实拍批量序列 | 48 / 48 通过（整数轮廓 Kåsa 拟合） | C++ [`test_circle_center_offset.exe`](file:///d:/Projects/opencvProject/WaferCalibSDK/tests/test_circle_center_offset.cpp)：**`48 / 48 (100%)`**，均值 `57.97 ms`；Python 套件：均值 **`48.3 ms`**，相对亚像素基准最大偏差 `0.210 px`（中位 `0.176 px`） | 100% 向后兼容并升级为全亚像素 180 射线几何精拟合 |

---

## 2. 跨倍率 `9 点标定` 实拍图兼容验收（[`D:\images\谷神星\标准化\9点标定`](file:///D:/images/谷神星/标准化/9点标定) 全部 7 组 63 张 4K 图）

| 数据集分组 | 工况与干扰特点 | 旧版表现 | 新版实测结果 | 与多帧共识主圆最大偏差 |
| :--- | :--- | :--- | :---: | :---: |
| `AxisPixelCalibration` | 历史 5X，含 M3 离焦与 M1/M8 暗污点 | 通过 | **9 / 9 PASS** | `1.167 px` |
| `AxisPixelCalibration2` | 历史 5X，低照度（bg 50~61） | 通过 | **9 / 9 PASS** | `0.570 px` |
| `Calib3 - 1Dot5X` | 1.5X 严重过曝 `208→255`，极小圆 `R ≈ 7.5 px` | **全部失败 (`code=4`)** | **9 / 9 PASS** | **`0.029 px`** |
| `Calib3 - 2Dot5X` | 2.5X 过曝 + 16 个辅助点 + M4 边角像散 | 部分失败/不稳 | **9 / 9 PASS** | **`0.351 px`** |
| `Calib3 - 5X` | 5X 过曝 + M6~M8 贴近顶边 `y ≈ 52 px` | 依赖近阈值侥幸 | **9 / 9 PASS** | **`0.604 px`** |
| `Calib3 - 10X` | 10X `R ≈ 52 px` 主圆 + `23 px` 辅助圆点 | 易被辅助点干扰 | **9 / 9 PASS** | **`0.718 px`** |
| `Calib3 - 20X` | 5 张有圆图（主圆 `R≈98` + 4 角隅辅助点）+ 4 张无圆十字臂空图 | 部分无圆边界误检/漏检 | **5 / 5 有圆检出，4 / 4 无圆干净拒识 (`code=4`)** | 精准分离有圆与超视野空图 |

---

## 3. 15 项产线极端合成工况压力测试（1024×1024，全部 100% 通过）

运行 [`tests/test_circle_center_offset_all.py`](file:///d:/Projects/opencvProject/WaferCalibSDK/tests/test_circle_center_offset_all.py)（`Ran 4 tests in 12.759s — OK`）：

| 序号 | 测试工况 | 旧版表现 | 新版实测圆心误差 | 新版单帧耗时 | 结论 |
| :---: | :--- | :--- | :---: | :---: | :---: |
| 1 | 超小圆点 `R=6.5` | 受限 `fit_r < 10` 拒识 | **`0.1047 px`** | `11.8 ms` | **PASS** |
| 2 | 超大圆 `R=320` + 边缘强脏污 | **严重偏心误差 `312.925 px`** | **`0.0090 px`** | `17.8 ms` | **PASS** |
| 3 | 巨型高占空比圆 `R=420`（面积 52.8%） | 受全局分位失效 | **`0.0134 px`** | `13.1 ms` | **PASS** |
| 4 | 重度过曝 `200→255` + 宽亮十字臂 | **失败 (`code=4`)** | **`0.0019 px`** | `11.9 ms` | **PASS** |
| 5 | 亮场暗圆极性反转 `220→60, R=120` | — | **`0.0167 px`** | `10.0 ms` | **PASS** |
| 6 | 强线性光照渐变 + 微对比 `+20, R=95` | — | **`0.0130 px`** | `10.5 ms` | **PASS** |
| 7 | 极弱对比度 `dI=12` + 高斯噪声 `sigma=3` | **失败 (`code=4`)** | **`0.0542 px`** | `45.2 ms` | **PASS** |
| 8 | 重度光学离焦 `R=180, sigma=12` | — | **`0.0022 px`** | `9.0 ms` | **PASS** |
| 9 | 空心亮圆环 `R=120 / 95` | — | **`0.0050 px`** | `13.1 ms` | **PASS** |
| 10 | `25%` 弧段局部遮挡 `R=105` | `err=0.211 px` | **`0.0173 px`** | `10.7 ms` | **PASS** |
| 11 | 近图像边界圆 `cx=72.4, R=60` | — | **`0.0366 px`** | `12.7 ms` | **PASS** |
| 12 | `200×200` 正方形干扰（应拒识） | — | **干净拒识 (`code=4`)** | `6.5 ms` | **PASS** |
| 13 | 纯高斯随机噪声 `sigma=10`（应拒识） | — | **干净拒识 (`code=4`)** | `153.1 ms` | **PASS** |
| 14 | 纯白饱和空白图 `255`（应拒识） | — | **干净拒识 (`code=4`)** | `0.1 ms` | **PASS** |
| 15 | 仅宽大亮条无圆（应拒识） | — | **干净拒识 (`code=4`)** | `4.9 ms` | **PASS** |

---

## 4. 跨模块回归测试与二进制部署一致性

- [`tests/test_axis_pixel_calibration_all.py`](file:///d:/Projects/opencvProject/WaferCalibSDK/tests/test_axis_pixel_calibration_all.py)：**Ran 4 tests in 6.576s — OK**；
- [`tests/test_four_view_edge_circle.py`](file:///d:/Projects/opencvProject/WaferCalibSDK/tests/test_four_view_edge_circle.py)：**Ran 3 tests in 0.862s — OK**；
- [`tests/test_eight_view_edge_circle.py`](file:///d:/Projects/opencvProject/WaferCalibSDK/tests/test_eight_view_edge_circle.py)：**Ran 5 tests in 4.706s — OK**；
- 二进制 SHA-256 同步校验一致：
  - [`WaferCalibSDK.dll`](file:///d:/Projects/opencvProject/WaferCalibSDK/build/Release/WaferCalibSDK.dll) / [`docs/WaferCalibSDK.dll`](file:///d:/Projects/opencvProject/WaferCalibSDK/docs/WaferCalibSDK.dll) / [`output/CircleCenterOffsetTool/WaferCalibSDK.dll`](file:///d:/Projects/opencvProject/WaferCalibSDK/output/CircleCenterOffsetTool/WaferCalibSDK.dll)：`113C9DF0A83EE5237FE8E508E82B0A7EEBC99E61278DEB6B5CBEFECEE7FEE3BE`
  - [`circle_center_offset_tool.exe`](file:///d:/Projects/opencvProject/WaferCalibSDK/build/Release/circle_center_offset_tool.exe) / [`output/CircleCenterOffsetTool/circle_center_offset_tool.exe`](file:///d:/Projects/opencvProject/WaferCalibSDK/output/CircleCenterOffsetTool/circle_center_offset_tool.exe)：`6AE07252F488848E56F046E041665ED352D15E0CA328194D7AEA0FBCC125D3B3`

---

## 5. 可视化复查结果图清单

全部 4 张人工视觉复查结果图已保存至 [`.ai_docs/circle_center_offset_results`](file:///d:/Projects/opencvProject/WaferCalibSDK/.ai_docs/circle_center_offset_results) 并完成审查：
- [`verify_20261120_20X.jpg`](file:///d:/Projects/opencvProject/WaferCalibSDK/.ai_docs/circle_center_offset_results/verify_20261120_20X.jpg)：`20261120/20X.bmp` 全图缩略与 3x 局部放大对比及完整 HUD 看板；
- [`verify_20260822_0_samples.jpg`](file:///d:/Projects/opencvProject/WaferCalibSDK/.ai_docs/circle_center_offset_results/verify_20260822_0_samples.jpg)：`20260822_0` 批次代表性帧全图与局部放大贴合验证；
- [`verify_multimag_real.jpg`](file:///d:/Projects/opencvProject/WaferCalibSDK/.ai_docs/circle_center_offset_results/verify_multimag_real.jpg)：`1.5X ~ 20X` 多倍镜实拍跨倍率命中与无圆帧拒识拼图；
- [`verify_synthetic_stress.jpg`](file:///d:/Projects/opencvProject/WaferCalibSDK/.ai_docs/circle_center_offset_results/verify_synthetic_stress.jpg)：15 项产线极端工况全览图。
