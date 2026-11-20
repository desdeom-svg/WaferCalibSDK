# 任务清单：8 视野/4 视野圆弧求圆心及 Notch 定位算法可靠性重构与全量验证

- [x] **阶段 1：问题根因剖析与数据集全面探查**
  - [x] 核查 `D:\images\谷神星\标准化\8视野圆弧求圆心` 下全部 10 个子目录及 `D:\images\谷神星\标准化\EdgeImage`，梳理 8 组 8 视野集与 4 组 4 视野集的光学与机械特征
  - [x] 量化统计 `EdgeImage-11.19` 全 8 视野图像灰度分布：V0~V5 及 V7 高达 `92.8% ~ 94.9%` 像素饱和至 `255`，`<42` 像素为 `0.000%`，确认系严重过曝抬升暗倒角谷底（`57 ~ 62`）并触发旧算法三重绝对灰度硬阈值死锁所致
  - [x] 审查历史代码 `extractRowCandidates` / `extractCandidateArcs` / `selectBestOuterArcs` / View 7 提取流程，定位五大方法论缺陷

- [x] **阶段 2：四阶段高鲁棒统一算法架构重构（`src/c_api/four_view_edge_circle.cpp`）**
  - [x] 实现极坐标展平重采样（`extractPolarStrip`），消除 45° 对角与 0°/90° 正交几何采样差异
  - [x] 实现无绝对阈值依赖的多尺度相对梯度与 `O(1)` 前缀和阶跃融合 + 单次双极性 Signed Radon（`extractArcsSignedRadon`）
  - [x] 实现跨视野广泛张角三点定圆共识投票、同边间隙自适应去重、极性自动切换与部分共识窄带引导补提（`selectConsensusForPolarity` + `guidedReextractViewArc`）
  - [x] 实现 View 7 Polar-DP（Viterbi）单峰最优轮廓提取，融合**单侧非单调振荡粗糙度 $R_{\text{osc}}$**（`2x` 振荡窗 `win_rough = 2 * win_med`）、**正常弧外侧先验（`hit_normal`）**与**同坡单调爬坡（Same-Lobe Hill-Climbing）**精定位（`extractView7ProfileDP`）
  - [x] 实现基于最大连通凹陷段的 Notch 跨度识别（`findNotchSpan`）与径向离群点清洗（`cleanRadialOutliers`）
  - [x] 更新头文件 [`include/wafer_calib/c_api/wafer_calib_c.h`](file:///d:/Projects/opencvProject/WaferCalibSDK/include/wafer_calib/c_api/wafer_calib_c.h) 算法说明注释，100% 保持 C ABI 兼容

- [x] **阶段 3：编译构建、单元测试补充与全量数据集回归验证**
  - [x] VS2022 Release 编译 [`build/Release/WaferCalibSDK.dll`](file:///d:/Projects/opencvProject/WaferCalibSDK/build/Release/WaferCalibSDK.dll)（0 错误 0 警告）并同步部署至 [`docs/WaferCalibSDK.dll`](file:///d:/Projects/opencvProject/WaferCalibSDK/docs/WaferCalibSDK.dll) 及 [`output/CircleCenterOffsetTool/WaferCalibSDK.dll`](file:///d:/Projects/opencvProject/WaferCalibSDK/output/CircleCenterOffsetTool/WaferCalibSDK.dll)
  - [x] 在 [`tests/test_eight_view_edge_circle.py`](file:///d:/Projects/opencvProject/WaferCalibSDK/tests/test_eight_view_edge_circle.py) 新增 `test_extreme_production_conditions`（覆盖亮场极性反转、严重过曝白台面+白晶圆窄暗槽、强光照渐变+弱对比+噪声、单视野 40% 大面积遮挡、全白过曝图与纯噪声拒识），并加入 `EdgeImage-11.19` 至 `--replay`
  - [x] 更新 [`tests/verify_all_eight_view_datasets.py`](file:///d:/Projects/opencvProject/WaferCalibSDK/tests/verify_all_eight_view_datasets.py) 自动扫描并校验 `8视野圆弧求圆心` 下全部满足 8 视野的子目录
  - [x] 执行全部 4 项验证套件并 100% 通过：`test_four_view_edge_circle.py` (3/3 OK)、`test_eight_view_edge_circle.py` (5/5 OK)、`verify_all_eight_view_datasets.py` (12/12 PASS)、`test_eight_view_edge_circle.py --replay` (8/8 PASS)

- [x] **阶段 4：可视化复核与开发文档归档**
  - [x] 生成 `EdgeImage-11.19` 全 8 视野拟合圆弧与 Notch 轴线叠加可视化诊断图 [`.ai_docs/EdgeImage-11.19_verification.jpg`](file:///d:/Projects/opencvProject/WaferCalibSDK/.ai_docs/EdgeImage-11.19_verification.jpg) 并人工视觉核验通过
  - [x] 更新 [`.ai_docs/implementation_plan.md`](file:///d:/Projects/opencvProject/WaferCalibSDK/.ai_docs/implementation_plan.md)、[`.ai_docs/task.md`](file:///d:/Projects/opencvProject/WaferCalibSDK/.ai_docs/task.md) 与 [`.ai_docs/walkthrough.md`](file:///d:/Projects/opencvProject/WaferCalibSDK/.ai_docs/walkthrough.md)


---

# 后续扩展任务：9 点标定（轴像素标定）多倍率全场景重构与全量验证

- [x] **阶段 1：全倍率数据集排查与旧算法根因定位**
  - [x] 核查 [`D:\images\谷神星\标准化\9点标定`](file:///D:/images/谷神星/标准化/9点标定) 下全部 3 大目录 7 组 63 张 4096×4096 图像（`AxisPixelCalibration`、`AxisPixelCalibration2`、`AxisPixelCalibration3` 的 `1Dot5X`、`2Dot5X`、`5X`、`10X`、`20X`）
  - [x] 定位旧版 7 大结构性缺陷：5X 尺度硬编码（DoG/面积/26.5px 先验）、`98%~99.5%` 全局分位数被大面积十字臂劫持、`fitCircleTaubin` `A0` 公式缺失 `Mz*Mz` 项、原始 3×3 Sobel 无尺度平滑离散跳变、`detectMarkerDot` 缺乏十字臂拓扑与极性约束、缺失多帧仿射共识与防混叠校验、`orthogonality_skew_deg` 180° 跨越误差
  - [x] 查明 `20X` 部分无圆及异常现象原因：机台步长误设为 `2.7 mm`（远超 `~0.92 mm` 满视野），仅 `M0` 含主圆（`R ≈ 98 px`），`M2/M4/M6/M8` 为不同象限辅助圆点，`M1/M3/M5/M7` 视野内无圆（仅大白十字臂）

- [x] **阶段 2：无绝对阈值多尺度 9 点标定架构重构**
  - [x] 修复 [`fitCircleTaubin`](file:///d:/Projects/opencvProject/WaferCalibSDK/src/modules/axis_pixel_calibration.cpp) Chernov Taubin `Var_z` 公式并增加 10 次 Gauss-Newton 正交几何精化
  - [x] 实现 6 级倍频程可分离 `MORPH_RECT` Top-Hat / Black-Hat 金字塔、尺度自适应 120 射线双向符号阶跃精定位、8 扇区 360° 封闭性校验、一阶背景平面去趋势及斜坡跨度抑伪、双环核区一致性验证与十字臂正交拓扑评分
  - [x] 实现多帧双极性 + 降序半径聚类 + 广张角三点仿射共识 + 视野内未检出帧引导复检 + 辅助点防混叠保护，支持缺帧容错（实测最低 `4` 帧共识）及无圆超视野帧安全忽略
  - [x] 修复 [`orthogonality_skew_deg`](file:///d:/Projects/opencvProject/WaferCalibSDK/src/modules/axis_pixel_calibration.cpp) 向量点积正交计算，消除 ±180° 安装角下的伪倾斜角跳变
  - [x] 更新 [`axis_pixel_calibration.hpp`](file:///d:/Projects/opencvProject/WaferCalibSDK/include/wafer_calib/modules/axis_pixel_calibration.hpp)、[`wafer_calib_c.h`](file:///d:/Projects/opencvProject/WaferCalibSDK/include/wafer_calib/c_api/wafer_calib_c.h) 及 [`wafer_calib_c.cpp`](file:///d:/Projects/opencvProject/WaferCalibSDK/src/c_api/wafer_calib_c.cpp)，新增导出 [`Wafer_DetectAxisCalibMarkerDot`](file:///d:/Projects/opencvProject/WaferCalibSDK/include/wafer_calib/c_api/wafer_calib_c.h) 与 [`Wafer_CalibrateAxisPixelPoints`](file:///d:/Projects/opencvProject/WaferCalibSDK/include/wafer_calib/c_api/wafer_calib_c.h)

- [x] **阶段 3：Release 编译部署、自动化测试与可视化结果图复查**
  - [x] Release 编译 [`build/Release/WaferCalibSDK.dll`](file:///d:/Projects/opencvProject/WaferCalibSDK/build/Release/WaferCalibSDK.dll)（0 错误 0 警告）并同步至 [`docs/WaferCalibSDK.dll`](file:///d:/Projects/opencvProject/WaferCalibSDK/docs/WaferCalibSDK.dll) 与 [`output/CircleCenterOffsetTool/WaferCalibSDK.dll`](file:///d:/Projects/opencvProject/WaferCalibSDK/output/CircleCenterOffsetTool/WaferCalibSDK.dll)（SHA-256 `353A8E657D797403700ACEF0A5A370CF02FAEF52241F734E66E80365C4FF2EDF` 一致）
  - [x] 新增并运行 [`tests/test_axis_pixel_calibration_all.py`](file:///d:/Projects/opencvProject/WaferCalibSDK/tests/test_axis_pixel_calibration_all.py) 全部 4 项测试通过（覆盖 7 组 63 张实拍图 + 12 项产线极端合成工况）
  - [x] 回归通过 [`tests/test_four_view_edge_circle.py`](file:///d:/Projects/opencvProject/WaferCalibSDK/tests/test_four_view_edge_circle.py) (3/3 OK) 与 [`tests/test_eight_view_edge_circle.py`](file:///d:/Projects/opencvProject/WaferCalibSDK/tests/test_eight_view_edge_circle.py) (5/5 OK)
  - [x] 生成并人工逐张核验 [`.ai_docs/axis_pixel_calib_results`](file:///d:/Projects/opencvProject/WaferCalibSDK/.ai_docs/axis_pixel_calib_results) 下全部 14 张全局叠加/局部放大对比图与 SDK 3000×2400 诊断图


---

# 后续扩展任务：`Wafer_FindCircleCenterOffset`（圆中心与图像中心差值）全尺度高精度与高鲁棒重构

- [x] **阶段 1：算法瓶颈定位与全数据集基线排查**
  - [x] 实测分析 [`images/求圆中心与图像中心的差值/20261120/20X.bmp`](file:///d:/Projects/opencvProject/WaferCalibSDK/images/求圆中心与图像中心的差值/20261120/20X.bmp)（4096×4096，`R ≈ 108 px`）：发现旧版固定 `DoG(9, 65)` 使大圆空心化并与内侧腐蚀微暗斑粘连，造成轮廓锯齿凹陷（`Circ = 0.722`、`RMS = 0.742`）、半径缩水（`107.228 px`）及高耗时（`213.2 ms`）
  - [x] 全面压力摸底：定位旧版在 `1.5X`（`R ≈ 7.5 px`）、`R=320+edge dirt`（误差 `312.9 px`）、过曝+十字臂、低对比度+噪声上均失效或严重偏心，且缺少谐波形态防伪与大分辨率自适应标注缩放

- [x] **阶段 2：多尺度无阈值与边缘宽度自适应算法重构**
  - [x] 更新 [`circle_center_offset.hpp`](file:///d:/Projects/opencvProject/WaferCalibSDK/include/wafer_calib/modules/circle_center_offset.hpp) Doxygen 说明注释，100% 保持 C/C++ ABI 与只读参数校验契约不变
  - [x] 重构 [`circle_center_offset.cpp`](file:///d:/Projects/opencvProject/WaferCalibSDK/src/modules/circle_center_offset.cpp)：
    - [x] 实现二进高斯金字塔多尺度 `MORPH_RECT` 顶帽/黑帽候选提议（超大图优先从 `pyr[1]` 搜索并在未命中时按需回退 `lvl=0`；最粗层叠加一阶平面去趋势与 `q15` 低分位背景基线支持 `>50%` 占空比巨圆）
    - [x] 实现 `1 px` 360° 中位剖面自适应测算真实光学边缘宽度 `w_edge`，驱动 180 射线极坐标条带循环切向平滑 + 径向平滑 + 3 点抛物线亚像素定位
    - [x] 实现确定性大张角三点 RANSAC 初始化 + 修正 Chernov Taubin + 10 轮 Gauss-Newton 正交精化
    - [x] 融合相对圆度（`max(0.75, 0.032*R)`）、2 次/4 次谐波形状防伪、8 扇区封闭性、一阶平面去趋势+台阶虚坡抑制（兼容强渐变与空心环）与十字臂上下文先验评分
    - [x] 升级高分辨率自适应诊断标注绘图（`ui_scale` 自适应缩放与防越界文字钳制）

- [x] **阶段 3：Release 编译部署、全量测试与视觉复查归档**
  - [x] Release 编译 [`WaferCalibSDK.dll`](file:///d:/Projects/opencvProject/WaferCalibSDK/build/Release/WaferCalibSDK.dll)、[`circle_center_offset_tool.exe`](file:///d:/Projects/opencvProject/WaferCalibSDK/build/Release/circle_center_offset_tool.exe) 等目标（0 错误 0 警告）并同步部署至 `docs/` 与 `output/CircleCenterOffsetTool/`（SHA-256 完全一致）
  - [x] C++ 单元测试 [`test_circle_center_offset.cpp`](file:///d:/Projects/opencvProject/WaferCalibSDK/tests/test_circle_center_offset.cpp) `48 / 48 (100%)` `[PASS]`（平均 `57.97 ms/帧`）
  - [x] 新增并全过 [`tests/test_circle_center_offset_all.py`](file:///d:/Projects/opencvProject/WaferCalibSDK/tests/test_circle_center_offset_all.py)（`Ran 4 tests in 12.759s — OK`：覆盖 `20261120/20X.bmp` `68.1 ms`、`20260822_0` 48 帧、9 点标定全倍率 63 帧与 15 项极端工况）
  - [x] 跨模块回归通过：`test_axis_pixel_calibration_all.py` (4/4 OK)、`test_four_view_edge_circle.py` (3/3 OK)、`test_eight_view_edge_circle.py` (5/5 OK)
  - [x] 生成并人工逐张核验 [`.ai_docs/circle_center_offset_results`](file:///d:/Projects/opencvProject/WaferCalibSDK/.ai_docs/circle_center_offset_results) 下全部 4 张可视化复核图，并更新 `.ai_docs` 开发文档
