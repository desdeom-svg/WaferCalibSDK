#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
DOCX 公共排版与表格样式工具模块，供各三化申请与规范报告生成脚本复用。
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
COLOR_SUBTITLE_GRAY = RGBColor(0x40, 0x40, 0x40)
COLOR_TEXT_BLACK = RGBColor(0x00, 0x00, 0x00)

HEX_HEADER_FILL = "D9E2F3"
HEX_ZEBRA_FILL = "F2F2F2"
HEX_BORDER_GRAY = "808080"
CONTENT_WIDTH_DXA = 9025


def init_a4_document():
    """初始化标准 A4 竖版文档与默认字体（Calibri + 宋体）。"""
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
    return doc


def set_run_font(run, font_size_pt=10.0, bold=False, italic=False, color=None, font_name="Calibri"):
    """统一设置中英文字体、字号与颜色。"""
    run.font.name = font_name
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
    rFonts.set(qn("w:ascii"), font_name)
    rFonts.set(qn("w:hAnsi"), font_name)
    rFonts.set(qn("w:eastAsia"), "宋体" if font_name == "Calibri" else font_name)


def add_styled_paragraph(
    doc,
    text,
    font_size_pt=10.0,
    bold=False,
    italic=False,
    color=COLOR_TEXT_BLACK,
    align=None,
    space_before_pt=0.0,
    space_after_pt=4.0,
    keep_with_next=False,
    line_spacing=1.15,
    font_name="Calibri",
):
    """添加带统一样式的段落。"""
    p = doc.add_paragraph()
    if align is not None:
        p.alignment = align
    pf = p.paragraph_format
    pf.space_before = Pt(space_before_pt)
    pf.space_after = Pt(space_after_pt)
    pf.keep_with_next = keep_with_next
    pf.line_spacing = line_spacing

    if text:
        run = p.add_run(text)
        set_run_font(
            run,
            font_size_pt=font_size_pt,
            bold=bold,
            italic=italic,
            color=color,
            font_name=font_name,
        )
    return p


def add_title_block(doc, title, subtitle):
    """添加居中的双行抬头。"""
    add_styled_paragraph(
        doc,
        title,
        font_size_pt=24.0,
        bold=True,
        color=COLOR_PRIMARY_DARK,
        align=WD_ALIGN_PARAGRAPH.CENTER,
        space_before_pt=24.0,
        space_after_pt=6.0,
    )
    add_styled_paragraph(
        doc,
        subtitle,
        font_size_pt=15.0,
        bold=True,
        color=COLOR_SECONDARY_BLUE,
        align=WD_ALIGN_PARAGRAPH.CENTER,
        space_before_pt=0.0,
        space_after_pt=12.0,
    )


def add_h1(doc, text):
    """一级标题。"""
    return add_styled_paragraph(
        doc,
        text,
        font_size_pt=16.0,
        bold=True,
        color=COLOR_PRIMARY_DARK,
        space_before_pt=14.0,
        space_after_pt=6.0,
        keep_with_next=True,
    )


def add_h2(doc, text):
    """二级标题。"""
    return add_styled_paragraph(
        doc,
        text,
        font_size_pt=13.0,
        bold=True,
        color=COLOR_SECONDARY_BLUE,
        space_before_pt=10.0,
        space_after_pt=4.0,
        keep_with_next=True,
    )


def add_code_block(doc, code_text):
    """添加带浅灰底纹的等宽代码块段落。"""
    p = doc.add_paragraph()
    pf = p.paragraph_format
    pf.space_before = Pt(3.0)
    pf.space_after = Pt(6.0)
    pf.left_indent = Pt(12.0)
    pf.right_indent = Pt(12.0)
    pf.line_spacing = 1.1

    pPr = p._p.get_or_add_pPr()
    pPr.append(parse_xml(
        f'<w:shd {nsdecls("w")} w:val="clear" w:color="auto" w:fill="F5F7FA"/>'
    ))
    pPr.append(parse_xml(
        f'<w:pBdr {nsdecls("w")}>'
        f'<w:left w:val="single" w:sz="12" w:space="6" w:color="2E5496"/>'
        f'</w:pBdr>'
    ))

    lines = code_text.strip("\n").split("\n")
    for idx, line in enumerate(lines):
        if idx > 0:
            p.add_run().add_break()
        run = p.add_run(line)
        set_run_font(run, font_size_pt=9.0, bold=False, color=COLOR_TEXT_BLACK, font_name="Consolas")
    return p


def _set_cell_shading(cell, fill_hex):
    tcPr = cell._tc.get_or_add_tcPr()
    for old in tcPr.findall(qn("w:shd")):
        tcPr.remove(old)
    tcPr.append(parse_xml(
        f'<w:shd {nsdecls("w")} w:val="clear" w:color="auto" w:fill="{fill_hex}"/>'
    ))


def _set_cell_margins(cell, top=70, bottom=70, left=90, right=90):
    tcPr = cell._tc.get_or_add_tcPr()
    for old in tcPr.findall(qn("w:tcMar")):
        tcPr.remove(old)
    tcPr.append(parse_xml(
        f'<w:tcMar {nsdecls("w")}>'
        f'<w:top w:w="{top}" w:type="dxa"/><w:left w:w="{left}" w:type="dxa"/>'
        f'<w:bottom w:w="{bottom}" w:type="dxa"/><w:right w:w="{right}" w:type="dxa"/>'
        f'</w:tcMar>'
    ))


def _set_cell_width(cell, width_dxa):
    tcPr = cell._tc.get_or_add_tcPr()
    for old in tcPr.findall(qn("w:tcW")):
        tcPr.remove(old)
    tcPr.append(parse_xml(
        f'<w:tcW {nsdecls("w")} w:w="{width_dxa}" w:type="dxa"/>'
    ))


def build_styled_table(doc, headers, rows, col_widths_dxa, center_cols=None, bold_first_col=False):
    """创建与官方模板样式完全一致的固定列宽表格。"""
    assert sum(col_widths_dxa) == CONTENT_WIDTH_DXA, (
        f"列宽总和 {sum(col_widths_dxa)} 必须等于 {CONTENT_WIDTH_DXA}"
    )
    if center_cols is None:
        center_cols = set()

    table = doc.add_table(rows=1 + len(rows), cols=len(headers))
    table.alignment = WD_TABLE_ALIGNMENT.CENTER
    table.autofit = False

    tblPr = table._tbl.tblPr
    for tag in ("w:tblW", "w:tblBorders", "w:tblLayout"):
        for old in tblPr.findall(qn(tag)):
            tblPr.remove(old)
    tblPr.append(parse_xml(f'<w:tblW {nsdecls("w")} w:w="{CONTENT_WIDTH_DXA}" w:type="dxa"/>'))
    tblPr.append(parse_xml(
        f'<w:tblBorders {nsdecls("w")}>'
        f'<w:top w:val="single" w:sz="4" w:space="0" w:color="{HEX_BORDER_GRAY}"/>'
        f'<w:left w:val="single" w:sz="4" w:space="0" w:color="{HEX_BORDER_GRAY}"/>'
        f'<w:bottom w:val="single" w:sz="4" w:space="0" w:color="{HEX_BORDER_GRAY}"/>'
        f'<w:right w:val="single" w:sz="4" w:space="0" w:color="{HEX_BORDER_GRAY}"/>'
        f'<w:insideH w:val="single" w:sz="4" w:space="0" w:color="{HEX_BORDER_GRAY}"/>'
        f'<w:insideV w:val="single" w:sz="4" w:space="0" w:color="{HEX_BORDER_GRAY}"/>'
        f'</w:tblBorders>'
    ))
    tblPr.append(parse_xml(f'<w:tblLayout {nsdecls("w")} w:type="fixed"/>'))

    tblGrid = table._tbl.tblGrid
    if tblGrid is None:
        tblGrid = OxmlElement("w:tblGrid")
        table._tbl.insert(1, tblGrid)
    for old in list(tblGrid):
        tblGrid.remove(old)
    for w in col_widths_dxa:
        tblGrid.append(parse_xml(f'<w:gridCol {nsdecls("w")} w:w="{w}"/>'))

    def write_cell(cell, text, is_header=False, align=WD_ALIGN_PARAGRAPH.LEFT, bold=False):
        cell.vertical_alignment = WD_ALIGN_VERTICAL.CENTER
        lines = str(text).split("\n")
        for idx in range(len(cell.paragraphs) - 1, 0, -1):
            p_el = cell.paragraphs[idx]._element
            p_el.getparent().remove(p_el)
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

    # 表头
    hdr = table.rows[0]
    trPr = hdr._tr.get_or_add_trPr()
    for tag in ("w:tblHeader", "w:cantSplit"):
        for old in trPr.findall(qn(tag)):
            trPr.remove(old)
    trPr.append(parse_xml(f'<w:cantSplit {nsdecls("w")}/>'))
    trPr.append(parse_xml(f'<w:tblHeader {nsdecls("w")}/>'))
    for c_idx, h_text in enumerate(headers):
        cell = hdr.cells[c_idx]
        _set_cell_width(cell, col_widths_dxa[c_idx])
        _set_cell_margins(cell)
        _set_cell_shading(cell, HEX_HEADER_FILL)
        write_cell(cell, h_text, is_header=True, align=WD_ALIGN_PARAGRAPH.CENTER)

    # 数据行
    for r_idx, r_data in enumerate(rows, start=1):
        row = table.rows[r_idx]
        r_trPr = row._tr.get_or_add_trPr()
        for tag in ("w:tblHeader", "w:cantSplit"):
            for old in r_trPr.findall(qn(tag)):
                r_trPr.remove(old)
        r_trPr.append(parse_xml(f'<w:cantSplit {nsdecls("w")}/>'))
        use_zebra = (r_idx % 2 == 0)
        for c_idx, val in enumerate(r_data):
            cell = row.cells[c_idx]
            _set_cell_width(cell, col_widths_dxa[c_idx])
            _set_cell_margins(cell)
            if use_zebra:
                _set_cell_shading(cell, HEX_ZEBRA_FILL)
            align = WD_ALIGN_PARAGRAPH.CENTER if c_idx in center_cols else WD_ALIGN_PARAGRAPH.LEFT
            write_cell(cell, val, is_header=False, align=align, bold=(c_idx == 0 and bold_first_col))

    return table


def save_docx(doc, path):
    """创建目录并保存文档。"""
    os.makedirs(os.path.dirname(path), exist_ok=True)
    doc.save(path)
    print(f"生成成功：{path}")
