#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
原地更新《三化申请_WaferCalibSDK_1.0.0_20261204.docx》，将“谷神星”替换为
粤芯（2条产线）、新核芯（1条产线）、斯达（3条产线），完整保留已有手工编辑内容。
"""

from docx import Document
from docx.shared import Pt, RGBColor
from docx.enum.text import WD_ALIGN_PARAGRAPH
from docx.enum.table import WD_ALIGN_VERTICAL
from docx.oxml import OxmlElement, parse_xml
from docx.oxml.ns import qn, nsdecls


DOCX_PATH = r"D:\Projects\opencvProject\WaferCalibSDK\docs\三化\三化申请_WaferCalibSDK_1.0.0_20261204.docx"
T8_WIDTHS = [2206, 1604, 1504, 1905, 1806]
T8_CENTER_COLS = {2}

PROJECTS = [
    ["粤芯", "粤芯", "1.0.0", "2条产线", "2026-11 上线，确认人：王涛"],
    ["新核芯", "新核芯", "1.0.0", "1条产线", "2026-11 上线，确认人：王涛"],
    ["斯达", "斯达", "1.0.0", "3条产线", "2026-11 上线，确认人：王涛"],
]


def set_cell_text_keep_style(cell, text, width_dxa=None, align=WD_ALIGN_PARAGRAPH.LEFT, use_zebra=None):
    """写入单元格文本并保持统一字体、边距与对齐。"""
    cell.vertical_alignment = WD_ALIGN_VERTICAL.CENTER
    tcPr = cell._tc.get_or_add_tcPr()

    if width_dxa is not None:
        for old in tcPr.findall(qn("w:tcW")):
            tcPr.remove(old)
        tcPr.append(parse_xml(f'<w:tcW {nsdecls("w")} w:w="{width_dxa}" w:type="dxa"/>'))

    if use_zebra is not None:
        for old in tcPr.findall(qn("w:shd")):
            tcPr.remove(old)
        if use_zebra:
            tcPr.append(parse_xml(
                f'<w:shd {nsdecls("w")} w:val="clear" w:color="auto" w:fill="F2F2F2"/>'
            ))

    for old in tcPr.findall(qn("w:tcMar")):
        tcPr.remove(old)
    tcPr.append(parse_xml(
        f'<w:tcMar {nsdecls("w")}>'
        f'<w:top w:w="70" w:type="dxa"/><w:left w:w="90" w:type="dxa"/>'
        f'<w:bottom w:w="70" w:type="dxa"/><w:right w:w="90" w:type="dxa"/>'
        f'</w:tcMar>'
    ))

    for idx in range(len(cell.paragraphs) - 1, 0, -1):
        p_el = cell.paragraphs[idx]._element
        p_el.getparent().remove(p_el)

    p = cell.paragraphs[0]
    p.alignment = align
    p.paragraph_format.space_before = Pt(0)
    p.paragraph_format.space_after = Pt(0)
    p.paragraph_format.line_spacing = 1.15
    for r in list(p.runs):
        r._element.getparent().remove(r._element)

    run = p.add_run(text)
    run.font.name = "Calibri"
    run.font.size = Pt(10.0)
    run.bold = False
    run.italic = False
    run.font.color.rgb = RGBColor(0x00, 0x00, 0x00)
    rPr = run._r.get_or_add_rPr()
    rFonts = rPr.find(qn("w:rFonts"))
    if rFonts is None:
        rFonts = OxmlElement("w:rFonts")
        rPr.insert(0, rFonts)
    rFonts.set(qn("w:ascii"), "Calibri")
    rFonts.set(qn("w:hAnsi"), "Calibri")
    rFonts.set(qn("w:eastAsia"), "宋体")


def main():
    doc = Document(DOCX_PATH)

    # 1. 更新二、背景（触发点）中的项目名称
    t1_trigger = doc.tables[1].rows[3].cells[1]
    set_cell_text_keep_style(
        t1_trigger,
        "粤芯、新核芯、斯达等晶圆检测项目导入 1.5X~20X 多倍率量产验证，需统一标定与定位算法库，并为相机 FPGA 在线校正提供 C++ 参考实现。",
        use_zebra=None,
    )

    # 2. 更新四、4.3（验证方式）中的项目名称
    t6_verify = doc.tables[6].rows[3].cells[1]
    set_cell_text_keep_style(
        t6_verify,
        "15 套 C++/Python 测试脚本与实图回放（11 组 4/8 视野集、14 张全倍率 9 点图、160 张预处理图），已在粤芯、新核芯、斯达三个项目验证。",
        use_zebra=None,
    )

    # 3. 重建六、应用项目（T[8]）为粤芯、新核芯、斯达 3 行
    t8 = doc.tables[8]
    for r_idx in range(len(t8.rows) - 1, 0, -1):
        tr = t8.rows[r_idx]._tr
        tr.getparent().remove(tr)

    for r_idx, row_data in enumerate(PROJECTS, start=1):
        row = t8.add_row()
        trPr = row._tr.get_or_add_trPr()
        for tag in ("w:tblHeader", "w:cantSplit"):
            for old in trPr.findall(qn(tag)):
                trPr.remove(old)
        trPr.append(parse_xml(f'<w:cantSplit {nsdecls("w")}/>'))

        use_zebra = (r_idx % 2 == 0)
        for c_idx, val in enumerate(row_data):
            align = (
                WD_ALIGN_PARAGRAPH.CENTER
                if c_idx in T8_CENTER_COLS
                else WD_ALIGN_PARAGRAPH.LEFT
            )
            set_cell_text_keep_style(
                row.cells[c_idx],
                val,
                width_dxa=T8_WIDTHS[c_idx],
                align=align,
                use_zebra=use_zebra,
            )

    doc.save(DOCX_PATH)
    print("WaferCalibSDK 三化申请项目列表已原地更新为：粤芯、新核芯、斯达。")


if __name__ == "__main__":
    main()
