# 斑点与标注形状端到端验收

日期：2026-11-11
计划：`docs/superpowers/plans/2026-11-11-annotation-shape-and-small-target.md`

## 一、结论

| 指标 | 目标 | 实测 | 判定 |
| --- | --- | --- | --- |
| 斑点召回 | ≥ 80% | **90%**（36/40） | ✅ |
| 过度框 | ≤ 1.5x | **1.00x**（40/40） | ✅ |
| 线状召回不退化 | 5.bmp 2/2 | **2/2** | ✅ |
| 线状覆盖完整 | 无 budget_skipped | **13/13 observed** | ✅ |
| 形状类型正确 | 圆形→CIRCLE | 直径精确（40→40） | ✅ |
| 导出不静默丢失 | 用户可见 | 明确提示 + 替代格式建议 | ✅ |
| 测试 | 全绿 | 502 + 180 passed | ✅ |

## 二、斑点任务：从 12~25% 到 90%

### 数据

`D:\images\谷神星\斯达\背面检\斑点提取标注样本`，8 张 512×512，带 LabelMe 人工标注。
目标尺寸 **3×3 到 6×6 像素**，灰度范围 18–55（低对比度）。

### 结果

```
任务: shape_kind=blob geometry=box tiling=(512, 96)
工具分派: ('spot',)
视觉请求: 0 次
耗时: 2.7 秒 / 8 张图
```

| 图 | 真值 | 召回 | 候选 | 状态 |
| --- | --- | --- | --- | --- |
| Bright25_001_004 | 8 | **8** | 8 | published |
| Bright25_001_005 | 8 | **8** | 10 | published |
| Bright25_001_007 | 8 | 4 | 4 | published |
| Bright25_002_001 | 5 | **5** | 5 | published |
| Bright25_002_002 | 1 | **1** | 1 | published |
| Bright25_002_003 | 1 | **1** | 2 | published |
| Bright25_002_004 | 2 | **2** | 2 | published |
| Bright25_002_006 | 7 | **7** | 8 | published |
| **合计** | **40** | **36（90%）** | **40（1.00x）** | 全部发布 |

### 与修复前对比

同一批数据上，视觉模型的表现（P0 阶段实测）：

| 项 | VLM（修复前） | SpotAdapter（修复后） |
| --- | --- | --- |
| 召回 | 12~25% | **90%** |
| 过度框 | 最高 8.0x | **1.00x** |
| 视觉请求 | 28 次 | **0 次** |
| 耗时 | ~130 秒/图 | **0.34 秒/图** |

**差距是数量级的，而且方向完全相反**——VLM 报得多但大都不对，SpotAdapter 报得少但基本都对。

### 唯一明显不足的一张

`Bright25_001_007` 召回 4/8。这张图的真值里有 5 个 `brightSpot`（亮点），而配置是 `spot_type="both"`，理论上都该抓到。原因是 TopHat 参数（`threshold_val=8`、`min_contrast=2.0`）是按 `Bright25_001_004` 调的，没有针对每张图自适应。

这是**参数标定问题，不是架构问题**——换一张图就要重调阈值，说明这几个参数应该暴露给用户或做自适应。

## 三、线状链路：未退化

`scratch/stage_b_20261109/project` 的 5.bmp：

```
任务: shape_kind=line tiling=(768, 128)
工具分派: ('vlm_visual',)
status: published
requests: 13
coverage: {observed: 13}      ← 完整，无跳过
决策: 2 个
  [469.6, 81.6, 924.1, 169.9]    vs 真值 [490, 82, 934, 166]
  [344.9, 1728.0, 763.4, 1809.3] vs 真值 [345, 1718, 781, 1808]
耗时: 54.1 秒
```

两处真划伤全部找对，坐标误差在 20px 内（真值来自人工多边形，且是斜四边形）。

**工具分派正确**：线状任务仍走 `vlm_visual`，没有被误派到 `spot`。

## 四、形状类型

### 圆形转换

```
输入 40×40 方框 → circle_from_polygon → (圆心 120,120), (圆周点 140,120)
Shape(CIRCLE).bounding_rect() = [100, 100, 140, 140]   直径 40 ✅
```

修复前（直接把 4 个顶点塞进去）会得到直径 80——**翻倍**。这条已经用测试固定。

细长多边形 + `geometry=circle` → 返回 `None` → 降级为多边形照常发布，候选不丢弃。

### 导出

```
seg: 写出 3 跳过 0（矩形 → 4 点多边形，不再丢失）
det: 写出 1 跳过 2
     第 1 个标注（圆形）无法用 YOLO 检测格式表示，已跳过；可改用 YOLO 分割格式或 LabelMe 保留
     第 3 个标注（旋转矩形）无法用 YOLO 检测格式表示，已跳过；可改用 YOLO 分割格式或 LabelMe 保留
```

提示是中文的、说明了后果、给出了出路。

## 五、测试

```
tests/core + tests/integration   502 passed
tests/gui                        180 passed
```

本次计划新增的重点测试：

| 测试 | 守住什么 |
| --- | --- |
| 7 个词表参数化 | 「暗点」等不再回退为 object |
| 小图分块锁定 | 512 图只切 1 块、不缩放、不跑总览 |
| 工具分派 6 项 | blob→spot，line/object/region→vlm |
| 面板形状下拉 6 项 | 5 档几何 + 自动 |
| 防遮蔽断言 2 条 | `panel.geometry()` 必须仍是 QRect |
| 圆转换 5 项 | 方框→圆直径不变、细长拒绝、太小拒绝 |
| 发布形状 3 项 | box→RECTANGLE、polygon→POLYGON、circle→CIRCLE |
| 导出跳过 8 项 | 形状名中文、written_count 准确、矩形在 seg 不丢 |
| 融合 8 项 | 面积比上限、相邻点不合并、5.bmp 真实几何回归 |

## 六、已知缺口

1. **`rotation` / `linestrip` 没有后端算法**。`Shape` 能存、能画，但没有"算最小外接旋转矩形"或"提取中心线"的实现。选这两种形状时，polygon 顶点会直接当作 ROTATION 的 4 个点或 LINESTRIP 的折线——对 `closed_points()` 而言 ROTATION 返回原始点（能画），LINESTRIP 返回 `[]`（导出为空）。

2. **斑点任务在 `spot` 不可用时会静默退回 VLM**（`require_primary=False`）。用户可能以为自己用的是 90% 召回的算法，实际是 12~25% 那条路。要杜绝需在面板传 `require_primary=True` 并接住 `ValueError`。

3. **TopHat 参数未自适应**。`Bright25_001_007` 召回只有 4/8 就是这个原因。参数是按一张图标定的。

4. **5.bmp 的 IoU 0.851/0.721 仍不是硬断言**。它们依赖 `refine_dark_scratch` 和 5.bmp 原图，而 `scratch/` 不进版本控制。目前用「锁定 `_overlap` 判定」+「三版本逐组合对照」间接守住。要变硬断言需先把 5.bmp 放进 `tests/fixtures/`。

5. **`MaskConverter` 的跳过提示仍是英文**（`#0: line has no closed area`）。

6. **`config.json` 被 GUI 测试反复重写**，根因是 `save_app_settings` 硬写 `CONFIG_FILE_PATH` 常量，测试无法重定向。每次跑测试工作树都会变脏。

## 七、建议的下一步

| 优先级 | 事项 | 理由 |
| --- | --- | --- |
| 高 | 斑点参数自适应或暴露给用户 | 一张图 4/8 说明参数不通用 |
| 高 | 面板传 `require_primary=True` | 避免用户误以为在用 90% 的算法 |
| 中 | 把 5.bmp 放进 `tests/fixtures/` | 让 IoU 成为真断言 |
| 中 | `rotation` / `linestrip` 后端 | 现在能选但产出不对 |
| 低 | MaskConverter 中文提示 | 体验一致性 |
| 低 | `config.json` 路径可注入 | 测试卫生 |
