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
