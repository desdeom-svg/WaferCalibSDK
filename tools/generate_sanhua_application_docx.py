#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
生成《三化申请_WaferCalibSDK_1.0.0_20261204.docx》的脚本。
严格对照《视觉算法-三化申请方案_填写规范_V1.0》与《视觉算法-三化申请模板_填写示例》（示例 A）
的表格结构、样式与精简工程化表述生成正式申请件。
"""

import os
from docx import Document
from docx.shared import Inches, Pt, RGBColor
from docx.enum.text import WD_ALIGN_PARAGRAPH
from docx.enum.table import WD_TABLE_ALIGNMENT, WD_ALIGN_VERTICAL
from docx.oxml import OxmlElement, parse_xml
from docx.oxml.ns import qn, nsdecls


# 颜色常量定义（与官方示例 A 保持一致）
COLOR_PRIMARY_DARK = RGBColor(0x1F, 0x38, 0x64)
COLOR_SECONDARY_BLUE = RGBColor(0x2E, 0x54, 0x96)
COLOR_TEXT_BLACK = RGBColor(0x00, 0x00, 0x00)

HEX_HEADER_FILL = "D9E2F3"
HEX_ZEBRA_FILL = "F2F2F2"
HEX_BORDER_GRAY = "808080"

# A4 页面正文可用宽度（8.27in - 0.98in*2 ≈ 9025 DXA）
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
    """设置单元格底纹（强制使用 w:val='clear' 防止全黑背景）。"""
    tcPr = cell._tc.get_or_add_tcPr()
    for old in tcPr.findall(qn("w:shd")):
        tcPr.remove(old)
    shd = parse_xml(
        f'<w:shd {nsdecls("w")} w:val="clear" w:color="auto" w:fill="{fill_hex}"/>'
    )
    tcPr.append(shd)


def set_cell_margins(cell, top=70, bottom=70, left=90, right=90):
    """设置单元格内边距（单位：DXA）。"""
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
    """精确设置单元格 DXA 宽度。"""
    tcPr = cell._tc.get_or_add_tcPr()
    for old in tcPr.findall(qn("w:tcW")):
        tcPr.remove(old)
    tcW = parse_xml(
        f'<w:tcW {nsdecls("w")} w:w="{width_dxa}" w:type="dxa"/>'
    )
    tcPr.append(tcW)


def configure_table_structure(table, col_widths_dxa):
    """设置表格固定布局、边框、tblW 与 tblGrid 列宽。"""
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
    """设置表头跨页重复（tblHeader）与数据行防劈裂（cantSplit）。"""
    trPr = row._tr.get_or_add_trPr()
    for tag in ("w:tblHeader", "w:cantSplit"):
        for old in trPr.findall(qn(tag)):
            trPr.remove(old)
    trPr.append(parse_xml(f'<w:cantSplit {nsdecls("w")}/>'))
    if is_header:
        trPr.append(parse_xml(f'<w:tblHeader {nsdecls("w")}/>'))


def write_cell_lines(cell, text, is_header=False, align=WD_ALIGN_PARAGRAPH.LEFT, bold=False):
    """写入单元格内容（支持换行拆分段落），并设置垂直对齐与字体。"""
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
    """创建并完整格式化一张表格。"""
    if center_cols is None:
        center_cols = set()

    total_rows = 1 + len(rows)
    table = doc.add_table(rows=total_rows, cols=len(headers))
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


def build_application_docx(output_path):
    """构建并保存简约工程风格的 WaferCalibSDK 三化申请文档。"""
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

    # 抬头区（严格对齐示例 A 的两行结构）
    add_styled_paragraph(
        doc,
        "三化申请",
        font_size_pt=26.0,
        bold=True,
        color=COLOR_PRIMARY_DARK,
        align=WD_ALIGN_PARAGRAPH.CENTER,
        space_before_pt=28.0,
        space_after_pt=6.0,
    )
    add_styled_paragraph(
        doc,
        "算法 · 模块化 · 通用算法算子/组件库",
        font_size_pt=18.0,
        bold=True,
        color=COLOR_SECONDARY_BLUE,
        align=WD_ALIGN_PARAGRAPH.CENTER,
        space_before_pt=0.0,
        space_after_pt=12.0,
    )

    # ------------------------------------------------------------------
    # 一、申请信息
    # ------------------------------------------------------------------
    add_section_h1(doc, "一、申请信息")
    table0_headers = ["字段", "填写内容"]
    table0_rows = [
        ["名称", "WaferCalibSDK（晶圆标定与几何定位算法库）"],
        ["领域", "■ 算法\u3000\u3000□ 视觉"],
        ["三化类别", "□ 标准化\u3000\u3000■ 模块化\u3000\u3000□ 智能化"],
        ["内容类别", "通用算法算子/组件库"],
        ["申请类型", "■ 新建\u3000\u3000□ 迭代"],
        ["方向 / 专业", "晶圆标定、图像预处理与几何定位"],
        ["适用对象", "16M / 25M Mono8 面阵相机、BGR8 线扫相机；1.5X~20X 物镜；8 寸 / 12 寸晶圆；Windows x64"],
        ["版本", "1.0.0（新建）"],
        ["Git 仓库根地址", "https://sc.hyc.com/YF-RJ/Standard/standardproject/StandardProjects/Windows/HTLibraryGroup/WaferCalibSDK"],
        ["发布地址", "\\\\192.168.15.20\\Standard\\Algorithm\\WaferCalibSDK\\1.0.0"],
        ["维护人 A / B", "王涛 / 待补"],
        ["申请人 / 部门 / 日期", "王涛 / 特项组 / 2026-12-04"],
    ]
    build_styled_table(
        doc,
        table0_headers,
        table0_rows,
        col_widths_dxa=[2206, 6819],
        center_cols=set(),
        bold_first_col=False,
    )

    # ------------------------------------------------------------------
    # 二、背景
    # ------------------------------------------------------------------
    add_section_h1(doc, "二、背景")
    table1_headers = ["层次", "填写内容"]
    table1_rows = [
        [
            "现状",
            "晶圆检测设备的暗场/平场/LUT 预处理、畸变校正、9 点标定、旋转中心与 4/8 视野圆心定位分散在多个工程脚本中，接口与坐标口径不统一。",
        ],
        [
            "痛点",
            "4096×4096 畸变校正原耗时 2.5~4.8 秒；光片单 Notch 模板切换倍率或反光时常失效，人工复调 3~5 分钟；新工位集成平均 5 人日。",
        ],
        [
            "触发点",
            "谷神星设备导入 1.5X~20X 多倍率量产验证，需统一标定与定位算法库，并为相机 FPGA 在线校正提供 C++ 参考实现。",
        ],
    ]
    build_styled_table(
        doc,
        table1_headers,
        table1_rows,
        col_widths_dxa=[1404, 7621],
        center_cols=set(),
        bold_first_col=False,
    )

    add_styled_paragraph(doc, "", space_before_pt=2.0, space_after_pt=2.0)

    table2_headers = ["指标", "现状（改前）", "目标（改后）", "度量方式"]
    table2_rows = [
        ["标定与定位算法维护处数", "3 套脚本各自维护", "1 个 SDK 模块", "代码检索 + 导出接口清单"],
        ["4096×4096 畸变校正耗时", "2.5~4.8 秒/帧", "5.7 ms/帧", "Release 实测计时"],
        ["三合一预处理耗时与均匀度", "分步串行，NU 3.98%", "11.87 ms/帧，NU 1.02%", "160 张 5X 实图统计"],
        ["新工位集成耗时", "5 人日", "1.5 人日", "工时记录"],
    ]
    build_styled_table(
        doc,
        table2_headers,
        table2_rows,
        col_widths_dxa=[2206, 2206, 2206, 2407],
        center_cols=set(),
        bold_first_col=False,
    )

    # ------------------------------------------------------------------
    # 三、解决的问题
    # ------------------------------------------------------------------
    add_section_h1(doc, "三、解决的问题")
    table3_headers = ["序号", "问题（含量化）", "对应能力项", "预期收益"]
    table3_rows = [
        ["P1", "暗场、平场、LUT 与畸变校正分散维护，4096×4096 畸变校正需 2.5~4.8 秒", "功能清单第 1 至 5 项", "畸变降至 5.7 ms，三合一预处理 11.87 ms"],
        ["P2", "光片单 Notch 模板跨倍率、反光或过曝易失准，人工复调每次 3~5 分钟", "功能清单第 11 项", "11 组实图全部通过，单次约 320 ms"],
        ["P3", "9 点标定与圆心偏置写死 5X 参数，20X 超视野报错、暗斑易导致偏心", "功能清单第 6、9 项", "适配 1.5X~20X，圆心偏置降至 68 ms"],
        ["P4", "水平标定线单极性阈值在亮线失效，且各算子接口不统一，新工位集成需 5 人日", "功能清单第 7、8、10、12 项", "集成降至 1.5 人日"],
        ["边界", "不涉及上位机 UI、运动控制/PLC 通信、缺陷分类与 FPGA 端 RTL 实现", "——", "——"],
    ]
    build_styled_table(
        doc,
        table3_headers,
        table3_rows,
        col_widths_dxa=[902, 4212, 2106, 1805],
        center_cols={0},
        bold_first_col=False,
    )

    # ------------------------------------------------------------------
    # 四、功能信息
    # ------------------------------------------------------------------
    add_section_h1(doc, "四、功能信息")

    add_section_h2(doc, "4.1 新建：支持的功能")
    table4_headers = ["序号", "功能", "说明（输入 / 输出 / 约束）"]
    table4_rows = [
        ["1", "暗场背景模板生成", "输入多帧 Mono8 暗场图，输出暗场模板；支持均值、中值、3-Sigma 剔除"],
        ["2", "平场标定与校正", "输入亮场图与暗场模板，输出 32 位浮点增益图并实时校正；支持最大增益限幅与原地校正"],
        ["3", "反射率 LUT 标定与应用", "输入 5%/50%/75%/90% 标片单帧或多帧图，拟合 256 级线性化 LUT 并在线查表"],
        ["4", "三合一预处理流水线", "单次遍历完成暗场扣除、平场校正与 LUT 映射；4096×4096 单帧 11.87 ms"],
        ["5", "单/五视野点阵畸变校正", "基于点阵图拟合三阶多项式模板（.json/.bin），预计算映射表在线校正 5.7 ms"],
        ["6", "圆心偏置定位", "输入 Mono8 图像，计算圆心相对图像中心偏移 (dx, dy) 并输出标注图；抗暗斑咬边"],
        ["7", "四十字 Mark 中心定位", "检测四象限十字 Mark 并求对角线亚像素交点，适配不同倍率与尺寸"],
        ["8", "单/双视野水平线测角", "检测暗线、亮线及宽条带倾角，支持跨双视野大基线联合对齐"],
        ["9", "多倍率轴像素标定与转换", "支持 9 点或变长点集仿射标定与像素/轴坐标互转；适配 1.5X~20X，空视野自动跳过"],
        ["10", "平台旋转中心拟合", "输入多角度旋转 Mark 图像序列，拟合平台旋转中心坐标与半径"],
        ["11", "四/八视野晶圆圆心与 Notch 定位", "结合轴坐标与 4/8 视野边缘图拟合全局圆心与 Notch 角度；适配反光台、去边环与过曝工况"],
        ["12", "线扫 X 向畸变校正工具", "针对 BGR8 线扫相机标定横向二次畸变配方（JSON），支持离线校正与直线度复核"],
    ]
    build_styled_table(
        doc,
        table4_headers,
        table4_rows,
        col_widths_dxa=[784, 2354, 5887],
        center_cols={0},
        bold_first_col=False,
    )

    add_section_h2(doc, "4.2 迭代：版本信息")
    table5_headers = ["版本", "日期", "变更类型", "变更内容", "关联问题单"]
    table5_rows = [
        ["1.0.0", "2026-12-04", "新增能力", "首次发布 WaferCalibSDK，包含 12 项晶圆标定、预处理与几何定位算子（30 个 C API 接口）", "REQ-待补"],
    ]
    build_styled_table(
        doc,
        table5_headers,
        table5_rows,
        col_widths_dxa=[1152, 1344, 1536, 3649, 1344],
        center_cols={0, 1, 2, 4},
        bold_first_col=False,
    )
    add_styled_paragraph(
        doc,
        "兼容性：■ 向下兼容\u3000\u3000□ 需迁移",
        font_size_pt=10.0,
        bold=True,
        color=COLOR_TEXT_BLACK,
        space_before_pt=4.0,
        space_after_pt=4.0,
    )

    add_section_h2(doc, "4.3 功能深度")
    table6_headers = ["项目", "填写内容"]
    table6_rows = [
        ["支持范围", "晶圆光学前处理（暗场、平场、LUT、畸变）与几何标定定位（圆心、Mark、线角度、轴像素、旋转中心、4/8 视野 Notch）；不含 UI 与缺陷分类。"],
        ["异常处理", "统一返回错误码（0/1/2/3/4/5/6/999），入口捕获异常不跨 ABI；失败时结果置 NaN 或清零，缺 Notch 时保底输出圆心；内存由调用方管理。"],
        ["验证方式", "15 套 C++/Python 测试脚本与实图回放（11 组 4/8 视野集、14 张全倍率 9 点图、160 张预处理图），已在谷神星设备验证。"],
        ["边界与限制", "Windows x64（OpenCV 4.10.0）；面阵接口仅支持连续内存 Mono8（线扫支持 BGR8）；4/8 视野要求宽 ≥ 512、高 ≥ 256 且采图时 θ 固定。"],
    ]
    build_styled_table(
        doc,
        table6_headers,
        table6_rows,
        col_widths_dxa=[1604, 7421],
        center_cols=set(),
        bold_first_col=False,
    )

    # ------------------------------------------------------------------
    # 五、交付物
    # ------------------------------------------------------------------
    add_section_h1(doc, "五、交付物")
    table7_headers = ["交付物", "已提交", "位置 / 说明"]
    table7_rows = [
        ["源码", "■", "CMakeLists.txt、include/、src/（MSVC x64 Release 可编译，0 error）"],
        ["算法交付物", "■", "WaferCalibSDK.dll + WaferCalibSDK.lib + wafer_calib_c.h，版本 1.0.0"],
        ["Demo / 示例工程", "■", "samples/（7 个 C++ 示例、2 个 C# 示例），覆盖主要能力"],
        ["仿真 / 验证报告", "■", "tests/（15 套测试脚本）与八视野验收报告"],
        ["使用说明 / 接口文档", "■", "README.md、docs/WaferCalibSDK_C_API调用说明.pdf/.md"],
        ["Release Note", "■", "docs/CHANGELOG.md"],
        ["效果对比数据", "■", "跨倍率 30 组复测记录表（.xlsx/.csv）及耗时对比数据"],
        ["命名规范", "■", "工程名、DLL 名与发布包名一致（WaferCalibSDK），版本三位 1.0.0"],
    ]
    build_styled_table(
        doc,
        table7_headers,
        table7_rows,
        col_widths_dxa=[2607, 1203, 5215],
        center_cols={1},
        bold_first_col=False,
    )

    # ------------------------------------------------------------------
    # 六、应用项目
    # ------------------------------------------------------------------
    add_section_h1(doc, "六、应用项目")
    table8_headers = ["机种 / 项目", "客户", "使用版本", "产线 / 设备", "备注"]
    table8_rows = [
        ["谷神星", "待补（脱敏）", "1.0.0", "待补", "2026-11 联调验证，确认人：王涛"],
    ]
    build_styled_table(
        doc,
        table8_headers,
        table8_rows,
        col_widths_dxa=[2206, 1604, 1504, 1905, 1806],
        center_cols={2},
        bold_first_col=False,
    )

    # ------------------------------------------------------------------
    # 七、归档路径
    # ------------------------------------------------------------------
    add_section_h1(doc, "七、归档路径")
    table9_headers = ["类型", "路径"]
    table9_rows = [
        ["代码（Git 仓库根）", "https://sc.hyc.com/YF-RJ/Standard/standardproject/StandardProjects/Windows/HTLibraryGroup/WaferCalibSDK（Tag v1.0.0）"],
        ["Demo", ".../htlibrarydemo/WaferCalibSDK"],
        ["算法发布包", "\\\\192.168.15.20\\Standard\\Algorithm\\WaferCalibSDK\\1.0.0"],
        ["文档", "\\\\192.168.15.20\\Standard\\Algorithm\\Docs\\WaferCalibSDK-1.0.0"],
        ["版本履历", "仓库根 docs/CHANGELOG.md 与公共盘版本履历表"],
    ]
    build_styled_table(
        doc,
        table9_headers,
        table9_rows,
        col_widths_dxa=[2607, 6418],
        center_cols=set(),
        bold_first_col=False,
    )

    os.makedirs(os.path.dirname(output_path), exist_ok=True)
    doc.save(output_path)
    print(f"成功生成三化申请文档：{output_path}")


if __name__ == "__main__":
    target_docx = os.path.join(
        os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
        "docs",
        "三化",
        "三化申请_WaferCalibSDK_1.0.0_20261204.docx",
    )
    build_application_docx(target_docx)
