#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
图文并茂重构《基于ImgLabel的晶圆缺陷智能标注提效实践报告.docx》与同名 .md，
嵌入后台截取的 ImgLabel 真实运行主界面、核心工作台/算法面板截图及三合一对比图，
并刷新交付压缩包 docs/三化/三化满分5分_4模块+1案例_20261218.zip（保持 < 25 MB）。
"""

import os
import sys
import zipfile
from PIL import Image
from docx.shared import Inches, Pt, RGBColor
from docx.enum.text import WD_ALIGN_PARAGRAPH

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from sanhua_docx_common import (
    init_a4_document,
    add_title_block,
    add_h1,
    add_h2,
    add_styled_paragraph,
    build_styled_table,
    save_docx,
    COLOR_SUBTITLE_GRAY,
)


SDK_ROOT = r"D:\Projects\opencvProject\WaferCalibSDK"
SANHUA_MOD_ROOT = os.path.join(SDK_ROOT, "docs", "三化", "模块化")
CASE_DIR = os.path.join(
    SDK_ROOT, "docs", "三化", "智能化", "基于ImgLabel的晶圆缺陷智能标注提效实践报告"
)
PROOF_DIR = os.path.join(CASE_DIR, "测试报告与效果佐证")
SHOT_DIR = os.path.join(PROOF_DIR, "screenshots")


def add_figure(doc, img_path, caption, max_width_in=6.15):
    """居中嵌入图片并附带图注（保持原纵横比）。"""
    assert os.path.isfile(img_path), f"缺少图片文件: {img_path}"
    with Image.open(img_path) as im:
        w_px, h_px = im.size
    # 针对偏窄高弹窗适当限高，避免独占整页
    width_in = max_width_in
    height_in = width_in * (h_px / float(w_px))
    if height_in > 4.6:
        height_in = 4.6
        width_in = height_in * (w_px / float(h_px))

    p_img = doc.add_paragraph()
    p_img.alignment = WD_ALIGN_PARAGRAPH.CENTER
    p_img.paragraph_format.space_before = Pt(4.0)
    p_img.paragraph_format.space_after = Pt(2.0)
    p_img.paragraph_format.keep_with_next = True
    run = p_img.add_run()
    run.add_picture(img_path, width=Inches(width_in), height=Inches(height_in))

    add_styled_paragraph(
        doc,
        caption,
        font_size_pt=9.0,
        bold=False,
        italic=False,
        color=COLOR_SUBTITLE_GRAY,
        align=WD_ALIGN_PARAGRAPH.CENTER,
        space_before_pt=0.0,
        space_after_pt=8.0,
    )


def build_illustrated_case_report():
    """生成图文并茂版《基于ImgLabel的晶圆缺陷智能标注提效实践报告.docx》与 .md。"""
    doc = init_a4_document()
    add_title_block(
        doc,
        "基于 ImgLabel 的晶圆缺陷智能标注提效实践报告",
        "AI 辅助标注实践案例 · 特项组 · 2026-12-18",
    )

    build_styled_table(
        doc,
        ["报告信息", "内容"],
        [
            ["工具名称 / 版本", "ImgLabel 1.0.0（工业智能图像标注工作台）"],
            ["适用学科 / 场景", "视觉算法组 / 晶圆表面微缺陷（斑点、异色、划伤）训练集制作与治理"],
            ["推广使用团队 / 项目", "谷神星"],
            ["编写人 / 部门 / 日期", "王涛 / 特项组 / 2026-12-18"],
        ],
        col_widths_dxa=[2206, 6819],
    )

    # 一、背景与痛点
    add_h1(doc, "一、业务背景与传统标注痛点")
    add_styled_paragraph(
        doc,
        "在晶圆表面检测深度学习项目迭代中，待标注图像分辨率普遍在 512×512 至 4096×4096 之间，缺陷尺度跨度极大（既有 3~6 px 的低对比度微斑点，也有长度达 900 px 但宽度仅 2~3 px 的细长暗划伤）。传统纯人工标注存在三类突出痛点：",
    )
    add_styled_paragraph(doc, "1. 人工查找与描框耗时高：每张大图均需反复放大平移搜寻微弱缺陷，单张纯人工平均耗时约 54 秒（200 张需约 3 小时）；")
    add_styled_paragraph(doc, "2. 小目标漏标率高：肉眼在晶圆颗粒底纹上连续作业极易疲劳漏标，尤其 3~6 px 浅斑点与细暗划伤；")
    add_styled_paragraph(doc, "3. 数据划分与导出风险：多人标注口径易漂移，同一底图切片混入 Train/Val 会造成数据泄漏，传统格式转换常静默丢弃不兼容形状。")

    # 二、总体方案
    add_h1(doc, "二、智能标注方案与核心机制")
    add_styled_paragraph(
        doc,
        "在谷神星项目训练集生产中导入自研工具 ImgLabel 1.0.0，以“少量种子人工精标 + 形态路由自动预标 + 草稿层隔离复核 + 哈希防泄漏导出”替代传统逐张纯人工标注：",
    )
    build_styled_table(
        doc,
        ["环节", "实现机制", "工程作用"],
        [
            ["小样本冷启动", "DINOv2 ViT-S/14 视觉特征记忆（仅需约 10 张已通过种子图建基线）", "快速匹配同类纹理下的微缺陷，省去大批量重复拉框。"],
            ["形态驱动分派", "线状（line）走 VLM 自适应 768 分块+对比度复看；点状（blob）走 SpotAdapter", "兼顾细长划伤全局语义与 3~6 px 极小斑点亚秒提取。"],
            ["草稿隔离复核", "所有 AI 预测写入独立待复核草稿层，经人工“接受/微调/拒绝”才转正式标签", "保证 AI 预测不污染正式真值，并支持难例增量更新。"],
            ["防泄漏受约束导出", "图像哈希绑定 Train/Val/Test 分组，仅导出“已通过”样本并生成校验清单", "支持 LabelMe / COCO / VOC / YOLO / Mask，杜绝数据泄漏。"],
        ],
        col_widths_dxa=[1800, 4100, 3125],
    )

    # 三、实操步骤与界面展示
    add_h1(doc, "三、实际操作步骤与软件界面展示")
    add_styled_paragraph(
        doc,
        "以下结合谷神星项目 200 张晶圆缺陷样本的真实生产流程，展示从建档标注到受约束导出的 5 个标准操作步骤与对应软件实机界面：",
    )

    add_h2(doc, "步骤 1：项目建档与主画布精标种子样本（10 张，约 9 分钟）")
    add_styled_paragraph(
        doc,
        "启动 ImgLabel 后通过顶部菜单导入待标注晶圆图像目录（图 1 右侧文件列表共载入 1014 张晶圆划伤与斑点样本），在“标注类别”面板登记 huashang（划伤）、yise（异色）等类别后，使用主画布多边形/轮廓工具人工精标前 10 张典型图像并标为“已通过”，作为后续小样本冷启动种子。",
    )
    add_figure(
        doc,
        os.path.join(SHOT_DIR, "01_imglabel_main_ui.jpg"),
        "图 1  ImgLabel 实机运行主界面：晶圆划伤（huashang）与微斑点（yise）高精度轮廓标注、筛选状态栏与样本列表",
        max_width_in=6.25,
    )

    add_h2(doc, "步骤 2：配置大模型连接与建立 DINOv2 小样本记忆基线（约 2 分钟）")
    add_styled_paragraph(
        doc,
        "打开“模型连接中心”（图 2），配置本地模型（http://127.0.0.1:8080，openai_chat 协议）或云端 VLM 接口并完成连通性测试，API Key 由 Windows 凭据管理器加密保存。随后进入“小样本标注工作台”（图 3），确认 DINOv2 ViT-S/14 编码模型与推理批量大小后，基于步骤 1 的 10 张种子样本生成初代记忆基线。",
    )
    add_figure(
        doc,
        os.path.join(SHOT_DIR, "03_model_connections.jpg"),
        "图 2  多协议大模型连接中心：统一管理本地推理网关与云端 VLM 协议、超时策略及加密凭据",
        max_width_in=5.8,
    )
    add_figure(
        doc,
        os.path.join(SHOT_DIR, "02_few_shot_workbench.jpg"),
        "图 3  DINOv2 小样本标注工作台：特征编码模型选择、记忆版本治理与预标注复核入口",
        max_width_in=5.8,
    )

    add_h2(doc, "步骤 3：按缺陷形态自动分派批量预标注（190 张，约 3 分钟）")
    add_styled_paragraph(
        doc,
        "打开“智能体批量预标注工作台”（图 4），可输入自然语言任务描述并勾选候选工具链（参考已标注光口迁移、传统算法、少样本记忆、MicroDefectNet、视觉模型），开启“生成待复核 Draft”模式一键对剩余 190 张图像批量推理预标；针对 3~6 px 低对比度微斑点，亦可在斑点自动提取面板（图 5）中配置亮暗双向 Top-Hat 滤波、对比度门限（Min Contrast = 2.00）及局部轮廓精修后点击“全目录批量应用”，平均 0.34 秒/张完成提取。",
    )
    add_figure(
        doc,
        os.path.join(SHOT_DIR, "04_agent_workbench.jpg"),
        "图 4  智能体批量预标注工作台：支持自然语言指令规划、多工具勾选协同、来源分组与演练结果预览",
        max_width_in=5.8,
    )
    add_figure(
        doc,
        os.path.join(SHOT_DIR, "05_spot_dialog.jpg"),
        "图 5  低对比度极小斑点自动提取面板：支持去云雾条纹背景、黑/白帽滤波与局部轮廓精修并一键批量应用",
        max_width_in=4.4,
    )

    add_h2(doc, "步骤 4：AI 草稿隔离层快速复核与微调（190 张，约 38 分钟）")
    add_styled_paragraph(
        doc,
        "批量推理生成的候选框全部落入“待复核 AI 草稿层”，与正式人工标签物理隔离。标注员只需在画布上逐张浏览，对命中准确的目标一键“接受”、对个别偏移边界直接拖动顶点微调、对误报框按 Delete 剔除，单张平均复核耗时约 12 秒（190 张合计约 38 分钟）；漏检难例可补充标注后增量回灌记忆库。",
    )

    add_h2(doc, "步骤 5：防泄漏数据集划分与受约束多格式导出（约 0.5 分钟）")
    add_styled_paragraph(
        doc,
        "全部图像审核通过后，打开导出面板（图 6）选择目标格式（LabelMe JSON / COCO / VOC / YOLO / Mask）及划分范围（仅已划分或已通过样本）。系统自动校验图像哈希防止同源切片泄漏，若存在格式不支持的几何形状会显式弹窗提醒并提供转换建议，同时在本地 backups/ 生成 SQLite 快照。",
    )
    add_figure(
        doc,
        os.path.join(SHOT_DIR, "06_export_dialog.jpg"),
        "图 6  受约束防泄漏多格式导出界面：支持按数据集划分与审核状态过滤，安全导出标准化训练数据集",
        max_width_in=4.8,
    )

    # 四、调优与识别效果展示
    add_h1(doc, "四、典型现场调优与识别效果展示")
    add_h2(doc, "4.1 实战案例 A：细长划伤分块尺度拐点优化（2048×2048 实图 86.bmp）")
    add_styled_paragraph(
        doc,
        "在 2048×2048 晶圆图像中，下方一条 2~3 px 宽暗划伤在 1024 分块视野下因占比仅 1/512 而漏检。只调整分块粒度开展对照实验，并输出模型候选与像素真值对比图（图 7）：",
    )
    build_styled_table(
        doc,
        ["tile_size", "分块数", "总请求数", "总耗时", "检出候选数", "上方划伤", "下方划伤"],
        [
            ["1024", "9 块（3×3）", "12 次", "120.3 s", "1", "检出", "漏检"],
            ["768", "9 块（3×3）", "12 次", "124.5 s", "2", "检出", "检出"],
            ["512", "25 块（5×5）", "29 次", "282.5 s", "2", "检出", "检出"],
        ],
        col_widths_dxa=[1200, 1400, 1200, 1200, 1325, 1350, 1350],
        center_cols={0, 1, 2, 3, 4, 5, 6},
    )
    add_figure(
        doc,
        os.path.join(PROOF_DIR, "scratch_algorithm_compare_划伤算法对比.jpg"),
        "图 7  2048×2048 细长暗划伤算法检测对比：局部高倍率分块视野下精确贴合细微划伤中心线",
        max_width_in=6.0,
    )
    add_styled_paragraph(
        doc,
        "结论：768 与 1024 同处于 3×3=9 块档位，在不增加请求次数的零增量成本下将划伤召回率由 50% 提升至 100%，避免了缩到 512 带来的 2.3 倍耗时浪费。",
        space_after_pt=6.0,
    )

    add_h2(doc, "4.2 实战案例 B：斯达背面检 3~6 px 低对比度斑点端到端验收")
    add_styled_paragraph(
        doc,
        "在斯达背面检 8 张 512×512 斑点实图（目标 3×3~6×6 px，灰度 18~55，共 40 处人工真值）上对比纯 VLM 与 SpotAdapter 自动分派通道，并输出全流程诊断拼图（图 8）：",
    )
    build_styled_table(
        doc,
        ["对比项", "修复前（纯 VLM 预测）", "修复后（ImgLabel SpotAdapter）", "改善幅度"],
        [
            ["目标召回率", "12% ~ 25%", "90%（36 / 40 处）", "提升 3.6 ~ 7.5 倍"],
            ["过度框倍率", "最高 8.0x", "1.00x（40 候选对应 40 真值）", "消除冗余误框"],
            ["单图推理耗时", "约 130 秒/图（28 次请求）", "0.34 秒/图（8 图共 2.7 秒，0 远程请求）", "耗时降至 1/380"],
        ],
        col_widths_dxa=[2000, 2300, 2625, 2100],
    )
    add_figure(
        doc,
        os.path.join(PROOF_DIR, "diagnostic_montage_识别诊断拼图.jpg"),
        "图 8  极小低对比度斑点提取与轮廓精修诊断拼图：原始灰度局部与识别掩膜对齐效果",
        max_width_in=6.0,
    )

    # 五、总体提效量化评估
    add_h1(doc, "五、200 张晶圆图整体提效量化评估")
    add_styled_paragraph(
        doc,
        "汇总上述 5 个实操步骤的工时记录（步骤 1 精标 10 张 9 分钟 + 步骤 2 建基线 2 分钟 + 步骤 3 预标 190 张 3 分钟 + 步骤 4 复核 38 分钟 + 步骤 5 导出 0.5 分钟 ≈ 52 分钟），与传统纯人工标注 200 张对比结果如下表与图 9：",
    )
    build_styled_table(
        doc,
        ["评估维度", "传统纯人工标注", "ImgLabel 智能辅助标注", "提效结论"],
        [
            ["作业流程步骤", "7 步（寻点/放大/画框/分类/复核/分集/导出）", "3 核心阶段 / 5 实操步骤（10 张种子→批量预标→复核导出）", "重复拉框大幅减少"],
            ["单张平均人工耗时", "约 54.0 秒/张（放大找点+逐框描点）", "约 15.6 秒/张（10 张精标 + 190 张约 12 秒/张复核）", "单图工时下降 71.1%"],
            ["200 张批次总工时", "约 180 分钟（3.0 小时）", "约 52 分钟（0.87 小时）", "节省 128 分钟/批次"],
            ["数据防泄漏与校验", "人工整理易混片或丢失形状", "哈希锁定划分 + 不可表示形状显式提醒", "导出差错率显著下降"],
        ],
        col_widths_dxa=[2000, 2300, 2625, 2100],
    )
    add_figure(
        doc,
        os.path.join(SHOT_DIR, "07_efficiency_comparison_charts.jpg"),
        "图 9  ImgLabel 智能标注提效总览：200 张批次耗时（-71.1%）、3~6 px 斑点召回率（90%）及 768 分块拐点对比",
        max_width_in=6.25,
    )

    # 六、总结与边界
    add_h1(doc, "六、适用边界与推广复用总结")
    add_styled_paragraph(
        doc,
        "1. 适用边界：SpotAdapter 极低对比度阈值建议按新批次底纹适当微调；工具专注于训练集标注与数据治理环节，不替代产线模型训练评估与在线推理部署。",
    )
    add_styled_paragraph(
        doc,
        "2. 推广结论：ImgLabel 已内置 682 项自动化单元测试与 Windows 安装包（ImgLabelSetup.iss），在谷神星晶圆缺陷样本标注任务中稳定运行，将单批次 200 张图像的标注周期从 3 小时缩短至 1 小时以内，具备在视觉算法团队内部全面复制推广的条件。",
    )

    docx_path = os.path.join(CASE_DIR, "基于ImgLabel的晶圆缺陷智能标注提效实践报告.docx")
    save_docx(doc, docx_path)

    # 同步生成图文并茂版 Markdown
    md_text = """# 基于 ImgLabel 的晶圆缺陷智能标注提效实践报告

- **工具名称 / 版本**：`ImgLabel` 1.0.0（工业智能图像标注工作台）
- **适用学科 / 场景**：视觉算法组 / 晶圆表面微缺陷（斑点、异色、划伤）训练集制作与治理
- **推广使用团队 / 项目**：谷神星
- **编写人 / 部门 / 日期**：王涛 / 特项组 / 2026-12-18

---

## 一、业务背景与传统标注痛点

在晶圆表面检测深度学习项目迭代中，待标注图像分辨率普遍在 512×512 至 4096×4096 之间，缺陷尺度跨度极大（既有 3~6 px 的低对比度微斑点，也有长度达 900 px 但宽度仅 2~3 px 的细长暗划伤）。传统纯人工标注存在三类突出痛点：
1. **人工查找与描框耗时高**：每张大图均需反复放大平移搜寻微弱缺陷，单张纯人工平均耗时约 54 秒（200 张需约 3 小时）；
2. **小目标漏标率高**：肉眼在晶圆颗粒底纹上连续作业极易疲劳漏标，尤其 3~6 px 浅斑点与细暗划伤；
3. **数据划分与导出风险**：多人标注口径易漂移，同一底图切片混入 Train/Val 会造成数据泄漏，传统格式转换常静默丢弃不兼容形状。

---

## 二、智能标注方案与核心机制

在谷神星项目训练集生产中导入自研工具 `ImgLabel 1.0.0`，以“少量种子人工精标 + 形态路由自动预标 + 草稿层隔离复核 + 哈希防泄漏导出”替代传统逐张纯人工标注：

| 环节 | 实现机制 | 工程作用 |
| :--- | :--- | :--- |
| 小样本冷启动 | DINOv2 ViT-S/14 视觉特征记忆（仅需约 10 张已通过种子图建基线） | 快速匹配同类纹理下的微缺陷，省去大批量重复拉框 |
| 形态驱动分派 | 线状（line）走 VLM 自适应 768 分块+对比度复看；点状（blob）走 SpotAdapter | 兼顾细长划伤全局语义与 3~6 px 极小斑点亚秒提取 |
| 草稿隔离复核 | 所有 AI 预测写入独立待复核草稿层，经人工“接受/微调/拒绝”才转正式标签 | 保证 AI 预测不污染正式真值，并支持难例增量更新 |
| 防泄漏受约束导出 | 图像哈希绑定 Train/Val/Test 分组，仅导出“已通过”样本并生成校验清单 | 支持 LabelMe / COCO / VOC / YOLO / Mask，杜绝数据泄漏 |

---

## 三、实际操作步骤与软件界面展示

以下结合谷神星项目 200 张晶圆缺陷样本的真实生产流程，展示 5 个标准实操步骤与对应软件实机界面：

### 步骤 1：项目建档与主画布精标种子样本（10 张，约 9 分钟）
启动 `ImgLabel` 导入待标注晶圆图像目录（下图中右侧样本列表共载入 1014 张划伤与微斑点样本），在“标注类别”面板登记 `huashang`（划伤）、`yise`（异色）等类别后，使用主画布多边形/轮廓工具人工精标前 10 张典型图像并标为“已通过”，作为冷启动种子。

![ImgLabel 主界面与晶圆缺陷标注画布](测试报告与效果佐证/screenshots/01_imglabel_main_ui.jpg)

### 步骤 2：配置大模型连接与建立 DINOv2 小样本记忆基线（约 2 分钟）
打开“模型连接中心”，配置本地模型（`http://127.0.0.1:8080`，`openai_chat` 协议）或云端 VLM 接口并完成连通性测试，API Key 由 Windows 凭据管理器加密保存；随后进入“小样本标注工作台”，确认 DINOv2 ViT-S/14 编码模型后基于 10 张种子样本建立初代记忆基线。

![多协议大模型连接中心](测试报告与效果佐证/screenshots/03_model_connections.jpg)

![DINOv2 小样本标注工作台](测试报告与效果佐证/screenshots/02_few_shot_workbench.jpg)

### 步骤 3：按缺陷形态自动分派批量预标注（190 张，约 3 分钟）
在“智能体批量预标注工作台”输入任务指令并勾选协同工具（参考已标注光口迁移、传统算法、少样本记忆、MicroDefectNet、视觉模型），开启“生成待复核 Draft”对剩余 190 张图像批量预标；针对 3~6 px 低对比度斑点，可在斑点提取面板设置亮暗双向 Top-Hat 滤波、对比度门限（`Min Contrast = 2.00`）与局部轮廓精修，平均 0.34 秒/张完成批量提取。

![智能体批量预标注工作台](测试报告与效果佐证/screenshots/04_agent_workbench.jpg)

![低对比度极小斑点自动提取面板](测试报告与效果佐证/screenshots/05_spot_dialog.jpg)

### 步骤 4：AI 草稿隔离层快速复核与微调（190 张，约 38 分钟）
批量推理生成的候选框全部写入“待复核 AI 草稿层”，与正式人工标签物理隔离。标注员只需逐张核对：命中准确的框一键“接受”、边缘微偏的框拖动顶点微调、误报框直接删除，单张平均复核耗时约 12 秒（190 张合计约 38 分钟）。

### 步骤 5：防泄漏数据集划分与受约束多格式导出（约 0.5 分钟）
全部样本审核通过后打开导出面板，选择格式（LabelMe JSON / COCO / VOC / YOLO / Mask）及已划分范围，系统自动校验图像哈希防止泄漏、显式提示不兼容形状，并在 `backups/` 生成 SQLite 快照。

![受约束防泄漏多格式导出界面](测试报告与效果佐证/screenshots/06_export_dialog.jpg)

---

## 四、典型现场调优与识别效果展示

### 4.1 实战案例 A：细长划伤分块尺度拐点优化（2048×2048 实图 `86.bmp`）

| `tile_size` | 分块数 | 总请求数 | 总耗时 | 检出候选数 | 上方划伤 | 下方划伤 |
| :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| 1024 | 9 块（3×3） | 12 次 | 120.3 s | 1 | 检出 | 漏检 |
| **768** | **9 块（3×3）** | **12 次** | **124.5 s** | **2** | **检出** | **检出** |
| 512 | 25 块（5×5） | 29 次 | 282.5 s | 2 | 检出 | 检出 |

![2048×2048 细长暗划伤算法检测对比](测试报告与效果佐证/scratch_algorithm_compare_划伤算法对比.jpg)

**结论**：768 与 1024 同处于 3×3=9 块档位，在不增加请求次数的零增量成本下将划伤召回率由 50% 提升至 100%，避免了缩到 512 带来的 2.3 倍耗时浪费。

### 4.2 实战案例 B：斯达背面检 3~6 px 低对比度斑点端到端验收

| 对比项 | 修复前（纯 VLM 预测） | 修复后（ImgLabel SpotAdapter） | 改善幅度 |
| :--- | :--- | :--- | :--- |
| 目标召回率 | 12% ~ 25% | **90%（36 / 40 处）** | 提升 3.6 ~ 7.5 倍 |
| 过度框倍率 | 最高 8.0x | **1.00x（40 候选对应 40 真值）** | 消除冗余误框 |
| 单图推理耗时 | 约 130 秒/图（28 次请求） | **0.34 秒/图（8 图共 2.7 秒，0 远程请求）** | 耗时降至 1/380 |

![极小低对比度斑点提取与轮廓精修诊断拼图](测试报告与效果佐证/diagnostic_montage_识别诊断拼图.jpg)

---

## 五、200 张晶圆图整体提效量化评估

| 评估维度 | 传统纯人工标注 | ImgLabel 智能辅助标注 | 提效结论 |
| :--- | :--- | :--- | :--- |
| 作业流程步骤 | 7 步（寻点/放大/画框/分类/复核/分集/导出） | 3 核心阶段 / 5 实操步骤（10 张种子→批量预标→复核导出） | 重复拉框大幅减少 |
| 单张平均人工耗时 | 约 54.0 秒/张 | **约 15.6 秒/张** | **单图工时下降 71.1%** |
| 200 张批次总工时 | 约 180 分钟（3.0 小时） | **约 52 分钟（0.87 小时）** | **节省 128 分钟/批次** |
| 数据防泄漏与校验 | 人工整理易混片或丢失形状 | 哈希锁定划分 + 不可表示形状显式提醒 | 导出差错率显著下降 |

![ImgLabel 智能标注提效总览对比图](测试报告与效果佐证/screenshots/07_efficiency_comparison_charts.jpg)

---

## 六、适用边界与推广复用总结

1. **适用边界**：SpotAdapter 极低对比度阈值建议按新批次底纹适当微调；工具专注于训练集标注与数据治理环节，不替代产线模型训练评估与在线推理部署。
2. **推广结论**：`ImgLabel` 已内置 682 项自动化单元测试与 Windows 安装包（`ImgLabelSetup.iss`），在谷神星晶圆缺陷样本标注任务中稳定运行，将单批次 200 张图像的标注周期从 3 小时缩短至 1 小时以内，具备在视觉算法团队内部全面复制推广的条件。
"""
    md_path = os.path.join(CASE_DIR, "基于ImgLabel的晶圆缺陷智能标注提效实践报告.md")
    with open(md_path, "w", encoding="utf-8") as f:
        f.write(md_text)
    print(f"生成成功：{md_path}")


def refresh_bundle_zip():
    """刷新交付总压缩包 docs/三化/三化满分5分_4模块+1案例_20261218.zip。"""
    zip_path = os.path.join(SDK_ROOT, "docs", "三化", "三化满分5分_4模块+1案例_20261218.zip")
    targets = [
        (os.path.join(SANHUA_MOD_ROOT, "01_WaferImagePreprocess"), "模块化/01_WaferImagePreprocess"),
        (os.path.join(SANHUA_MOD_ROOT, "02_WaferDistortionCalib"), "模块化/02_WaferDistortionCalib"),
        (os.path.join(SANHUA_MOD_ROOT, "03_WaferAxisCalibAlign"), "模块化/03_WaferAxisCalibAlign"),
        (os.path.join(SANHUA_MOD_ROOT, "04_WaferEdgeNotchLocate"), "模块化/04_WaferEdgeNotchLocate"),
        (CASE_DIR, "智能化/基于ImgLabel的晶圆缺陷智能标注提效实践报告"),
    ]
    with zipfile.ZipFile(zip_path, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=9) as zf:
        for src_root, arc_prefix in targets:
            for r, ds, fs in os.walk(src_root):
                for fn in sorted(fs):
                    if fn.startswith("~$"):
                        continue
                    fp = os.path.join(r, fn)
                    rel = os.path.relpath(fp, src_root)
                    zf.write(fp, os.path.join(arc_prefix, rel))
    size_mb = os.path.getsize(zip_path) / (1024 * 1024)
    print(f"刷新打包完成：{zip_path} ({size_mb:.2f} MB)")


if __name__ == "__main__":
    build_illustrated_case_report()
    refresh_bundle_zip()
