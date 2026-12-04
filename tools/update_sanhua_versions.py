#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
原地更新《三化申请_WaferCalibSDK_1.0.0_20261204.docx》中 4.2 迭代：版本信息表，
完整保留用户在 Word 中手工编辑的其余所有内容。
"""

import zipfile
import xml.etree.ElementTree as ET
from docx import Document
from docx.shared import Pt, RGBColor
from docx.enum.text import WD_ALIGN_PARAGRAPH
from docx.enum.table import WD_ALIGN_VERTICAL
from docx.oxml import OxmlElement, parse_xml
from docx.oxml.ns import qn, nsdecls


DOCX_PATH = r"D:\Projects\opencvProject\WaferCalibSDK\docs\三化\三化申请_WaferCalibSDK_1.0.0_20261204.docx"
COL_WIDTHS = [1152, 1344, 1536, 3649, 1344]
CENTER_COLS = {0, 1, 2, 4}

VERSIONS = [
    ["0.1.0", "2026-08-03", "新增能力", "初始化 SDK，实现暗场降噪、十字 Mark 定位、水平线测角及单视野畸变校正", "——"],
    ["0.2.0", "2026-09-07", "新增能力", "新增 5 视野联合畸变标定、圆心偏置、反射率 LUT 标定与平台旋转中心拟合", "——"],
    ["0.3.0", "2026-10-20", "新增能力", "优化 9 点轴像素标定；新增 4/8 视野外缘圆心与 Notch 8 层截面角度定位", "——"],
    ["0.4.0", "2026-11-03", "新增能力", "新增平场校正与三合一预处理（11.87 ms）、多帧 LUT；畸变校正提速至 5.7 ms", "——"],
    ["0.5.0", "2026-11-09", "功能优化", "重构 4/8 视野外缘提取（适配反光台与去边环双圆弧）及水平线双极性检测", "——"],
    ["1.0.0", "2026-11-20", "功能优化", "8 视野过曝自适应、9 点标定 1.5X~20X 泛化、圆心偏置抗暗斑并降至 68 ms，发布 1.0.0 正式版", "——"],
]


def format_cell(cell, text, width_dxa, align, use_zebra):
    """格式化单个表格单元格的宽度、边距、底纹与字体。"""
    cell.vertical_alignment = WD_ALIGN_VERTICAL.CENTER
    tcPr = cell._tc.get_or_add_tcPr()
    for tag in ("w:tcW", "w:tcMar", "w:shd"):
        for old in tcPr.findall(qn(tag)):
            tcPr.remove(old)

    tcPr.append(parse_xml(f'<w:tcW {nsdecls("w")} w:w="{width_dxa}" w:type="dxa"/>'))
    tcPr.append(parse_xml(
        f'<w:tcMar {nsdecls("w")}>'
        f'<w:top w:w="70" w:type="dxa"/><w:left w:w="90" w:type="dxa"/>'
        f'<w:bottom w:w="70" w:type="dxa"/><w:right w:w="90" w:type="dxa"/>'
        f'</w:tcMar>'
    ))
    if use_zebra:
        tcPr.append(parse_xml(
            f'<w:shd {nsdecls("w")} w:val="clear" w:color="auto" w:fill="F2F2F2"/>'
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
    t5 = doc.tables[5]

    for r_idx in range(len(t5.rows) - 1, 0, -1):
        tr = t5.rows[r_idx]._tr
        tr.getparent().remove(tr)

    for r_idx, row_data in enumerate(VERSIONS, start=1):
        row = t5.add_row()
        trPr = row._tr.get_or_add_trPr()
        for tag in ("w:tblHeader", "w:cantSplit"):
            for old in trPr.findall(qn(tag)):
                trPr.remove(old)
        trPr.append(parse_xml(f'<w:cantSplit {nsdecls("w")}/>'))

        use_zebra = (r_idx % 2 == 0)
        for c_idx, val in enumerate(row_data):
            align = (
                WD_ALIGN_PARAGRAPH.CENTER
                if c_idx in CENTER_COLS
                else WD_ALIGN_PARAGRAPH.LEFT
            )
            format_cell(row.cells[c_idx], val, COL_WIDTHS[c_idx], align, use_zebra)

    doc.save(DOCX_PATH)
    print("原地更新 4.2 版本表完成。")

    # 校验更新后的文档
    with zipfile.ZipFile(DOCX_PATH, "r") as z:
        assert z.testzip() is None
        for xf in z.namelist():
            if xf.endswith(".xml") or xf.endswith(".rels"):
                ET.fromstring(z.read(xf))

    check_doc = Document(DOCX_PATH)
    assert "wafercalibsdk" in check_doc.tables[0].rows[9].cells[1].text
    assert check_doc.tables[0].rows[11].cells[1].text.strip() == "王涛"
    assert len(check_doc.tables[4].rows) == 12
    assert check_doc.tables[8].rows[1].cells[1].text.strip() == "粤芯"
    assert check_doc.tables[8].rows[1].cells[3].text.strip() == "2条产线"

    ns_w = "{http://schemas.openxmlformats.org/wordprocessingml/2006/main}"
    ct5 = check_doc.tables[5]
    assert len(ct5.rows) == 7 and len(ct5.columns) == 5
    for ri, r in enumerate(ct5.rows):
        ws = [int(c._tc.tcPr.find(f"{ns_w}tcW").attrib[f"{ns_w}w"]) for c in r.cells]
        assert sum(ws) == 9025, f"Row {ri} width sum {sum(ws)} != 9025"
        for c in r.cells:
            shd = c._tc.tcPr.find(f"{ns_w}shd")
            if shd is not None:
                assert shd.attrib.get(f"{ns_w}val") == "clear"
        print(f"T[5] R{ri}: {' | '.join(c.text.strip() for c in r.cells)}")
    print("全部校验通过，用户手工修改已完整保留。")


if __name__ == "__main__":
    main()
