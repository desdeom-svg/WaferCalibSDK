#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
生成《WaferCalibSDK_版本履历_1.0.0.docx》的脚本。
版本号、日期、变更类型与核心摘要严格与三化申请 4.2 表格及 docs/CHANGELOG.md 对齐。
"""

import os
from docx import Document
from docx.shared import Inches, Pt, RGBColor
from docx.enum.text import WD_ALIGN_PARAGRAPH
from docx.enum.table import WD_TABLE_ALIGNMENT, WD_ALIGN_VERTICAL
from docx.oxml import OxmlElement, parse_xml
from docx.oxml.ns import qn, nsdecls


COLOR_PRIMARY_DARK = RGBColor(0x1F, 0x38, 0x64)
COLOR_SECONDARY_BLUE = RGBColor(0x2E, 0x54, 0x96)
COLOR_TEXT_BLACK = RGBColor(0x00, 0x00, 0x00)

HEX_HEADER_FILL = "D9E2F3"
HEX_ZEBRA_FILL = "F2F2F2"
HEX_BORDER_GRAY = "808080"

CONTENT_WIDTH_DXA = 9025


def set_run_font(run, font_size_pt=10.0, bold=False, italic=False, color=None):
    """统一设置中英文字体（Calibri + 宋体）与字号、颜色。"""
    run.font.name = "Calibri"
    run.font.size = Pt(font_size_pt)
    run.bold = bold
    run.italic = italic
    if color is not None:
        run.font.color.rgb = color

    rPr = run._r.get_or_add_rPr()
    rFonts = rPr.find(qn("w:rFonts"))
    if rFonts is None:
        rFonts = OxmlElement("w:rFonts")
        rPr.insert(0, rFonts)
    rFonts.set(qn("w:ascii"), "Calibri")
    rFonts.set(qn("w:hAnsi"), "Calibri")
    rFonts.set(qn("w:eastAsia"), "宋体")


def add_styled_paragraph(
    doc,
    text,
    font_size_pt=10.0,
    bold=False,
    italic=False,
    color=None,
    align=None,
    space_before_pt=0.0,
    space_after_pt=0.0,
    keep_with_next=False,
):
    """添加带统一样式与间距的段落。"""
    p = doc.add_paragraph()
    if align is not None:
        p.alignment = align
    pf = p.paragraph_format
    pf.space_before = Pt(space_before_pt)
    pf.space_after = Pt(space_after_pt)
    pf.keep_with_next = keep_with_next

    if text:
        run = p.add_run(text)
        set_run_font(
            run,
            font_size_pt=font_size_pt,
            bold=bold,
            italic=italic,
            color=color,
        )
    return p


def set_cell_shading(cell, fill_hex):
    """设置单元格底纹（w:val='clear' 避免黑底）。"""
    tcPr = cell._tc.get_or_add_tcPr()
    for old in tcPr.findall(qn("w:shd")):
        tcPr.remove(old)
    shd = parse_xml(
        f'<w:shd {nsdecls("w")} w:val="clear" w:color="auto" w:fill="{fill_hex}"/>'
    )
    tcPr.append(shd)


def set_cell_margins(cell, top=70, bottom=70, left=90, right=90):
    """设置单元格内边距（DXA）。"""
    tcPr = cell._tc.get_or_add_tcPr()
    for old in tcPr.findall(qn("w:tcMar")):
        tcPr.remove(old)
    tcMar = parse_xml(
        f'<w:tcMar {nsdecls("w")}>'
        f'<w:top w:w="{top}" w:type="dxa"/>'
        f'<w:left w:w="{left}" w:type="dxa"/>'
        f'<w:bottom w:w="{bottom}" w:type="dxa"/>'
        f'<w:right w:w="{right}" w:type="dxa"/>'
        f'</w:tcMar>'
    )
    tcPr.append(tcMar)


def set_cell_width_dxa(cell, width_dxa):
    """设置单元格精确 DXA 宽度。"""
    tcPr = cell._tc.get_or_add_tcPr()
    for old in tcPr.findall(qn("w:tcW")):
        tcPr.remove(old)
    tcW = parse_xml(
        f'<w:tcW {nsdecls("w")} w:w="{width_dxa}" w:type="dxa"/>'
    )
    tcPr.append(tcW)


def configure_table_structure(table, col_widths_dxa):
    """配置表格固定布局、边框、tblW 与 tblGrid。"""
    assert sum(col_widths_dxa) == CONTENT_WIDTH_DXA, (
        f"列宽总和 {sum(col_widths_dxa)} 必须等于 {CONTENT_WIDTH_DXA}"
    )

    table.alignment = WD_TABLE_ALIGNMENT.CENTER
    table.autofit = False

    tblPr = table._tbl.tblPr
    for tag in ("w:tblW", "w:tblBorders", "w:tblLayout"):
        for old in tblPr.findall(qn(tag)):
            tblPr.remove(old)

    tblW = parse_xml(
        f'<w:tblW {nsdecls("w")} w:w="{CONTENT_WIDTH_DXA}" w:type="dxa"/>'
    )
    tblBorders = parse_xml(
        f'<w:tblBorders {nsdecls("w")}>'
        f'<w:top w:val="single" w:sz="4" w:space="0" w:color="{HEX_BORDER_GRAY}"/>'
        f'<w:left w:val="single" w:sz="4" w:space="0" w:color="{HEX_BORDER_GRAY}"/>'
        f'<w:bottom w:val="single" w:sz="4" w:space="0" w:color="{HEX_BORDER_GRAY}"/>'
        f'<w:right w:val="single" w:sz="4" w:space="0" w:color="{HEX_BORDER_GRAY}"/>'
        f'<w:insideH w:val="single" w:sz="4" w:space="0" w:color="{HEX_BORDER_GRAY}"/>'
        f'<w:insideV w:val="single" w:sz="4" w:space="0" w:color="{HEX_BORDER_GRAY}"/>'
        f'</w:tblBorders>'
    )
    tblLayout = parse_xml(
        f'<w:tblLayout {nsdecls("w")} w:type="fixed"/>'
    )
    tblPr.append(tblW)
    tblPr.append(tblBorders)
    tblPr.append(tblLayout)

    tblGrid = table._tbl.tblGrid
    if tblGrid is None:
        tblGrid = OxmlElement("w:tblGrid")
        table._tbl.insert(1, tblGrid)
    for old in list(tblGrid):
        tblGrid.remove(old)
    for w in col_widths_dxa:
        gridCol = parse_xml(f'<w:gridCol {nsdecls("w")} w:w="{w}"/>')
        tblGrid.append(gridCol)


def set_row_flags(row, is_header=False):
    """设置表头跨页重复与数据行防劈裂。"""
    trPr = row._tr.get_or_add_trPr()
    for tag in ("w:tblHeader", "w:cantSplit"):
        for old in trPr.findall(qn(tag)):
            trPr.remove(old)
    trPr.append(parse_xml(f'<w:cantSplit {nsdecls("w")}/>'))
    if is_header:
        trPr.append(parse_xml(f'<w:tblHeader {nsdecls("w")}/>'))


def write_cell_lines(cell, text, is_header=False, align=WD_ALIGN_PARAGRAPH.LEFT, bold=False):
    """写入单元格内容并设置字体与对齐。"""
    cell.vertical_alignment = WD_ALIGN_VERTICAL.CENTER
    lines = str(text).split("\n")

    for idx in range(len(cell.paragraphs) - 1, 0, -1):
        p = cell.paragraphs[idx]._element
        p.getparent().remove(p)

    for idx, line in enumerate(lines):
        p = cell.paragraphs[0] if idx == 0 else cell.add_paragraph()
        p.alignment = align
        p.paragraph_format.space_before = Pt(0)
        p.paragraph_format.space_after = Pt(2 if idx < len(lines) - 1 else 0)
        p.paragraph_format.line_spacing = 1.15

        for r in list(p.runs):
            r._element.getparent().remove(r._element)

        run = p.add_run(line)
        if is_header:
            set_run_font(run, font_size_pt=10.0, bold=True, color=COLOR_PRIMARY_DARK)
        else:
            set_run_font(run, font_size_pt=10.0, bold=bold, color=COLOR_TEXT_BLACK)


def build_styled_table(
    doc,
    headers,
    rows,
    col_widths_dxa,
    center_cols=None,
    bold_first_col=False,
):
    """创建并格式化表格。"""
    if center_cols is None:
        center_cols = set()

    table = doc.add_table(rows=1 + len(rows), cols=len(headers))
    configure_table_structure(table, col_widths_dxa)

    hdr_row = table.rows[0]
    set_row_flags(hdr_row, is_header=True)
    for c_idx, h_text in enumerate(headers):
        cell = hdr_row.cells[c_idx]
        set_cell_width_dxa(cell, col_widths_dxa[c_idx])
        set_cell_margins(cell)
        set_cell_shading(cell, HEX_HEADER_FILL)
        write_cell_lines(cell, h_text, is_header=True, align=WD_ALIGN_PARAGRAPH.CENTER)

    for r_idx, row_data in enumerate(rows, start=1):
        row = table.rows[r_idx]
        set_row_flags(row, is_header=False)
        use_zebra = (r_idx % 2 == 0)
        for c_idx, val in enumerate(row_data):
            cell = row.cells[c_idx]
            set_cell_width_dxa(cell, col_widths_dxa[c_idx])
            set_cell_margins(cell)
            if use_zebra:
                set_cell_shading(cell, HEX_ZEBRA_FILL)
            col_align = (
                WD_ALIGN_PARAGRAPH.CENTER
                if c_idx in center_cols
                else WD_ALIGN_PARAGRAPH.LEFT
            )
            col_bold = (c_idx == 0 and bold_first_col)
            write_cell_lines(
                cell,
                val,
                is_header=False,
                align=col_align,
                bold=col_bold,
            )

    return table


def add_section_h1(doc, title):
    """添加一级标题段落。"""
    return add_styled_paragraph(
        doc,
        title,
        font_size_pt=16.0,
        bold=True,
        color=COLOR_PRIMARY_DARK,
        space_before_pt=14.0,
        space_after_pt=6.0,
        keep_with_next=True,
    )


def add_section_h2(doc, title):
    """添加二级标题段落。"""
    return add_styled_paragraph(
        doc,
        title,
        font_size_pt=13.0,
        bold=True,
        color=COLOR_SECONDARY_BLUE,
        space_before_pt=10.0,
        space_after_pt=4.0,
        keep_with_next=True,
    )


def build_version_history_docx(output_path):
    """生成并保存 WaferCalibSDK 版本履历 Word 文档。"""
    doc = Document()

    sec = doc.sections[0]
    sec.page_width = Inches(8.27)
    sec.page_height = Inches(11.69)
    sec.top_margin = Inches(1.00)
    sec.bottom_margin = Inches(1.00)
    sec.left_margin = Inches(0.98)
    sec.right_margin = Inches(0.98)

    normal_style = doc.styles["Normal"]
    normal_style.font.name = "Calibri"
    normal_style.font.size = Pt(10.0)
    rPr = normal_style._element.get_or_add_rPr()
    rFonts = rPr.find(qn("w:rFonts"))
    if rFonts is None:
        rFonts = OxmlElement("w:rFonts")
        rPr.insert(0, rFonts)
    rFonts.set(qn("w:ascii"), "Calibri")
    rFonts.set(qn("w:hAnsi"), "Calibri")
    rFonts.set(qn("w:eastAsia"), "宋体")

    # 抬头区
    add_styled_paragraph(
        doc,
        "WaferCalibSDK 版本履历",
        font_size_pt=26.0,
        bold=True,
        color=COLOR_PRIMARY_DARK,
        align=WD_ALIGN_PARAGRAPH.CENTER,
        space_before_pt=24.0,
        space_after_pt=6.0,
    )
    add_styled_paragraph(
        doc,
        "半导体晶圆标定与几何定位算法库 · V1.0.0",
        font_size_pt=15.0,
        bold=True,
        color=COLOR_SECONDARY_BLUE,
        align=WD_ALIGN_PARAGRAPH.CENTER,
        space_before_pt=0.0,
        space_after_pt=12.0,
    )

    # 一、基本信息
    add_section_h1(doc, "一、基本信息")
    build_styled_table(
        doc,
        ["项目", "内容"],
        [
            ["模块名称", "WaferCalibSDK（晶圆标定与几何定位算法库）"],
            ["当前正式版本", "1.0.0（Git Tag：v1.0.0）"],
            ["Git 仓库根地址", "https://sc.hyc.com/Technology_center/TECH_Algorithm/algogroup/waferaoi/wafercalibsdk"],
            ["发布包地址", "\\\\192.168.15.20\\Standard\\Algorithm\\WaferCalibSDK\\1.0.0"],
            ["运行平台与依赖", "Windows x64 / C++17 / OpenCV 4.10.0（导出 30 个标准 C ABI 接口）"],
            ["维护人 / 部门", "王涛 / 特项组"],
            ["更新日期", "2026-12-07"],
        ],
        col_widths_dxa=[2206, 6819],
        center_cols=set(),
        bold_first_col=False,
    )

    # 二、版本总览（与三化申请 4.2 表格逐行对齐）
    add_section_h1(doc, "二、版本总览")
    build_styled_table(
        doc,
        ["版本", "日期", "变更类型", "变更内容", "兼容性", "关联问题单"],
        [
            ["0.1.0", "2026-08-03", "新增能力", "初始化 SDK，实现暗场降噪、十字 Mark 定位、水平线测角及单视野畸变校正", "——", "——"],
            ["0.2.0", "2026-09-07", "新增能力", "新增 5 视野联合畸变标定、圆心偏置、反射率 LUT 标定与平台旋转中心拟合", "向下兼容", "——"],
            ["0.3.0", "2026-10-20", "新增能力", "优化 9 点轴像素标定；新增 4/8 视野外缘圆心与 Notch 8 层截面角度定位", "向下兼容", "——"],
            ["0.4.0", "2026-11-03", "新增能力", "新增平场校正与三合一预处理（11.87 ms）、多帧 LUT；畸变校正提速至 5.7 ms", "向下兼容", "——"],
            ["0.5.0", "2026-11-09", "功能优化", "重构 4/8 视野外缘提取（适配反光台与去边环双圆弧）及水平线双极性检测", "向下兼容", "——"],
            ["1.0.0", "2026-11-20", "功能优化", "8 视野过曝自适应、9 点标定 1.5X~20X 泛化、圆心偏置抗暗斑并降至 68 ms，发布 1.0.0 正式版", "向下兼容", "——"],
        ],
        col_widths_dxa=[950, 1250, 1150, 3675, 1000, 1000],
        center_cols={0, 1, 2, 4, 5},
        bold_first_col=False,
    )

    # 三、各版本变更明细
    add_section_h1(doc, "三、各版本变更明细")

    details = [
        (
            "3.1 版本 1.0.0（2026-11-20 · 功能优化 · 正式版）",
            [
                ["变更项", "1. 8/4 视野过曝自适应：沿法线方向做极坐标重采样与有符号梯度积分，支持 94% 饱和过曝图（EdgeImage-11.19）；引入共圆共识引导与 View 7 Polar-DP 振荡滤波。\n"
                           "2. 9 点轴像素标定全倍率泛化：采用倍频程形态学金字塔与 120 射线剖面，覆盖 1.5X~20X 倍率，支持 20X 超视野空帧跳过及 RANSAC 仿射共识。\n"
                           "3. 圆心偏置抗暗斑与提速：采用 180 射线切向平滑、Taubin + Gauss-Newton 拟合及 e2/e4 谐波防伪，延迟原图精化降低全图遍历耗时。"],
                ["涉及接口与文件", "four_view_edge_circle.cpp、axis_pixel_calibration.cpp、circle_center_offset.cpp；新增导出 Wafer_DetectAxisCalibMarkerDot、Wafer_CalibrateAxisPixelPoints"],
                ["验证与指标", "11 组 4/8 视野真实数据集全部通过（5120×5120 约 320 ms，RMS 5~20 μm，Notch 重复性 ±0.002°）；14 张 1.5X~20X 轴标定图全部通过（重复性 <0.0001 μm/px）；4096×4096 圆心偏置由 213 ms 降至 68 ms，111 张实图及 15 类合成工况全部通过；已在粤芯（2 条产线）、新核芯（1 条产线）、斯达（3 条产线）上线验证。"],
                ["兼容性与备注", "向下兼容既有 C ABI 调用；整理形成 1.0.0 正式基线（11 项功能、30 个导出接口）。"],
            ],
        ),
        (
            "3.2 版本 0.5.0（2026-11-09 · 功能优化）",
            [
                ["变更项", "1. 4/8 视野反光台与去边环双圆弧重构：加入倒角暗谷状态机、局部双窗口多候选提取、2D 连续圆弧链聚类与切线斜率约束，分离去边环内外圆弧并抑制 5X 电路纹理。\n"
                           "2. 水平标定线重构：垂直自适应高通滤波（|I - I_bg|）与水平长程闭运算，兼容暗线、亮线及宽条带伴随边缘对称中轴合成。"],
                ["涉及接口与文件", "four_view_edge_circle.cpp、line_angle.cpp（Wafer_FindFourViewEdgeCircle、Wafer_FindEightViewEdgeCircle、Wafer_FindHorizontalLineAngle、Wafer_FindTwoViewHorizontalLineAngle）"],
                ["验证与指标", "11 组产线数据集（含去边环、厚片倒角、反光台、5X 电路片）全部通过，耗时约 315 ms；4096×4096 实图 Mark_1~3 角度互差 ≤ 0.0029°，单图约 109 ms；双视野对齐 237.76 ms。"],
                ["兼容性与备注", "向下兼容。"],
            ],
        ),
        (
            "3.3 版本 0.4.0（2026-11-03 · 新增能力）",
            [
                ["变更项", "1. 新增平场标定、实时校正及暗场-平场-LUT 三合一单次访存融合流水线（支持 .tiff/.bin 配方与原地校正）。\n"
                           "2. 新增多帧反射率 LUT 标定（32 位浮点平均去噪 + PCHIP 样条）。\n"
                           "3. 点阵畸变校正改为预计算逆向映射网格表 + 定点化 cv::remap。"],
                ["涉及接口与文件", "flat_field.cpp、reflectance_lut.cpp、distortion_correction.cpp；新增导出 Wafer_CalibrateFlatField、Wafer_ApplyFlatFieldCorrection、Wafer_ApplyPreprocessPipeline、Wafer_CalibrateReflectanceLutMultiFrame"],
                ["验证与指标", "160 张 5X 实图非均匀度 NU 由 3.98% 降至 1.02%，三合一单帧耗时 11.87 ms（与串行结果零差异）；多帧 LUT 拟合 R² 达 1.0000；4096×4096 畸变校正由 2.5~4.8 秒降至 5.7 ms（残差 <0.0001 px）。"],
                ["兼容性与备注", "向下兼容，原单帧 LUT 接口内部委托多帧版本 N=1 实现。"],
            ],
        ),
        (
            "3.4 版本 0.3.0（2026-10-20 · 新增能力）",
            [
                ["变更项", "1. 新增 4 视野与 8 视野晶圆外缘圆心与 Notch 角度定位，引入 7+1 两阶段拟合与 0.3~1.0 mm 8 层等深截面中值测角。\n"
                           "2. 9 点轴像素标定升级多尺度 DoG 与动态分位数二值化，适应不同曝光。"],
                ["涉及接口与文件", "four_view_edge_circle.cpp、axis_pixel_calibration.cpp；新增导出 Wafer_FindFourViewEdgeCircle、Wafer_FindEightViewEdgeCircle、Wafer_CalibrateAxisPixelGrid、Wafer_TransformPixelToAxis、Wafer_TransformAxisToPixel"],
                ["验证与指标", "历史 1.5X/2.5X 样本及合成几何测试全部通过，Notch 重复性 ±0.001°，处理耗时 330~375 ms；9 点标定特征提取成功率 100%，当量误差 <0.0001 μm/px。"],
                ["兼容性与备注", "向下兼容，缺失 Notch 时保底返回圆心并置 notch_angle_deg 为 NaN。"],
            ],
        ),
        (
            "3.5 版本 0.2.0（2026-09-07 · 新增能力）",
            [
                ["变更项", "1. 新增 5 视野平移联合点阵畸变标定（Huber 鲁棒最小二乘）与 .json/.bin 模板存取。\n"
                           "2. 新增圆中心与图像几何中心偏移计算、反射率光电响应 LUT 标定与查表、多角度平台旋转中心拟合。"],
                ["涉及接口与文件", "distortion_correction.cpp、circle_center_offset.cpp、reflectance_lut.cpp、rotation_center.cpp（新增导出 Wafer_CreateMultiViewDotGridDistortionTemplate 等 11 个 C API）"],
                ["验证与指标", "5 视野联合标定全像面 RMS 残差约 0.20 px；2048×2048 圆心偏置单核耗时约 32 ms，拟合半径标准差 <0.07 px。"],
                ["兼容性与备注", "向下兼容。"],
            ],
        ),
        (
            "3.6 版本 0.1.0（2026-08-03 · 新增能力）",
            [
                ["变更项", "建立 CMake + C++17 + OpenCV 工程结构与 C ABI 规范；实现暗场背景降噪、四十字 Mark 中心定位、水平标定线角度检测与单视野点阵畸变校正。"],
                ["涉及接口与文件", "CMakeLists.txt、wafer_calib_c.h、noise_reduction.cpp、mark_center.cpp、line_angle.cpp、distortion_correction.cpp"],
                ["验证与指标", "完成 samples 示例与基础单元测试构建，Windows x64 Release 编译 0 error。"],
                ["兼容性与备注", "初始基线版本。"],
            ],
        ),
    ]

    for title, rows in details:
        add_section_h2(doc, title)
        build_styled_table(
            doc,
            ["项目", "说明"],
            rows,
            col_widths_dxa=[1604, 7421],
            center_cols=set(),
            bold_first_col=False,
        )

    # 四、版本与兼容性约定
    add_section_h1(doc, "四、版本与兼容性约定")
    build_styled_table(
        doc,
        ["约定项", "说明"],
        [
            ["版本号规范", "采用 MAJOR.MINOR.PATCH 三位语义化版本：破坏性变更升 MAJOR，新增能力升 MINOR，功能优化或缺陷修复升 PATCH；0.x.x 为正式发布前的内部演进版本，1.0.0 为当前三化正式发布基线（对应 Tag v1.0.0）。"],
            ["ABI 兼容性", "C ABI 导出结构体采用紧凑 POD 布局，输入输出缓冲区全部由调用方分配与释放；不改变既有结构体内存布局的前提下保持向下兼容。"],
            ["同步维护要求", "每次正式发版须同步更新仓库 docs/CHANGELOG.md、公共盘发布包及本版本履历文档，保证三处版本号与变更内容一致。"],
        ],
        col_widths_dxa=[1805, 7220],
        center_cols=set(),
        bold_first_col=False,
    )

    os.makedirs(os.path.dirname(output_path), exist_ok=True)
    doc.save(output_path)
    print(f"成功生成版本履历 Word 文档：{output_path}")


if __name__ == "__main__":
    target = os.path.join(
        os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
        "docs",
        "三化",
        "WaferCalibSDK_版本履历_1.0.0.docx",
    )
    build_version_history_docx(target)
