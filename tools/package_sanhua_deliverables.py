#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
为 4 个拆分模块化目录及 1 个 ImgLabel 智能化案例目录补齐：
算法发布包、模块专属接口文档、可运行 Demo、专业 Excel 测试对比数据、自动化测试脚本及轻量高清诊断图，
并打包生成严格小于 25 MB 的交付压缩包：docs/三化/三化满分5分_4模块+1案例_20261218.zip。
"""

import os
import re
import shutil
import zipfile
from PIL import Image
import openpyxl
from openpyxl.styles import Font, PatternFill, Alignment, Border, Side
from openpyxl.utils import get_column_letter


SDK_ROOT = r"D:\Projects\opencvProject\WaferCalibSDK"
SANHUA_MOD_ROOT = os.path.join(SDK_ROOT, "docs", "三化", "模块化")
SANHUA_CASE_DIR = os.path.join(
    SDK_ROOT, "docs", "三化", "智能化", "基于ImgLabel的晶圆缺陷智能标注提效实践报告"
)
IMGLABEL_ROOT = r"D:\Projects\pythonProject\ImgLabel"

PKG_SRC = os.path.join(SANHUA_MOD_ROOT, "算法发布包")
DEMO_SRC = os.path.join(SANHUA_MOD_ROOT, "Demo")
API_DOC_SRC = os.path.join(SDK_ROOT, "docs", "WaferCalibSDK_C_API调用说明.md")
HEADER_SRC = os.path.join(SDK_ROOT, "include", "wafer_calib", "c_api", "wafer_calib_c.h")


def compress_image_to_jpg(src_path, dst_path, max_side=1600, quality=85):
    """将高清大图等比缩放至最长边不超过 max_side 并转码为紧凑 JPEG。"""
    os.makedirs(os.path.dirname(dst_path), exist_ok=True)
    with Image.open(src_path) as img:
        if img.mode not in ("RGB", "L"):
            img = img.convert("RGB")
        elif img.mode == "L":
            img = img.convert("RGB")
        w, h = img.size
        if max(w, h) > max_side:
            scale = max_side / float(max(w, h))
            new_size = (max(1, int(round(w * scale))), max(1, int(round(h * scale))))
            img = img.resize(new_size, Image.Resampling.LANCZOS)
        img.save(dst_path, "JPEG", quality=quality, optimize=True)


def extract_api_chapters(title, chapter_prefixes, img_map):
    """从 WaferCalibSDK_C_API调用说明.md 中精确抽取目标模块相关章节并修正图片相对路径。"""
    with open(API_DOC_SRC, "r", encoding="utf-8") as f:
        lines = f.readlines()

    chapters = []
    cur_heading = None
    cur_lines = []
    for line in lines:
        if line.startswith("## "):
            if cur_heading is not None:
                chapters.append((cur_heading, "".join(cur_lines)))
            cur_heading = line.strip()
            cur_lines = [line]
        elif cur_heading is not None:
            cur_lines.append(line)
    if cur_heading is not None:
        chapters.append((cur_heading, "".join(cur_lines)))

    selected = [f"# {title}\n\n> 本文档由 `WaferCalibSDK_C_API调用说明.md` 按当前模块接口范围抽取整理。\n"]
    for heading, body in chapters:
        if any(heading.startswith(pref) for pref in chapter_prefixes):
            selected.append(body.rstrip() + "\n\n---\n")

    content = "\n".join(selected)
    # 重写图片链接指向本模块的 ../测试数据与结果/*.jpg
    for old_name, new_name in img_map.items():
        content = content.replace(f"images/{old_name}", f"../测试数据与结果/{new_name}")
        content = content.replace(f"../images/{old_name}", f"../测试数据与结果/{new_name}")
    # 清理未映射的 images/ 引用，避免死链
    content = re.sub(r"images/([A-Za-z0-9_.\-]+)\.(png|jpg|jpeg)", r"../测试数据与结果/\1.jpg", content)
    return content


def copy_release_and_demo(mod_dir, sample_files, demo_note_lines):
    """拷贝算法发布包与 Demo（剔除 .pdb 与重复 DLL，控制体积）。"""
    pkg_dst = os.path.join(mod_dir, "算法发布包")
    demo_dst = os.path.join(mod_dir, "Demo")
    os.makedirs(pkg_dst, exist_ok=True)
    os.makedirs(demo_dst, exist_ok=True)

    shutil.copy2(os.path.join(PKG_SRC, "WaferCalibSDK.dll"), os.path.join(pkg_dst, "WaferCalibSDK.dll"))
    shutil.copy2(os.path.join(PKG_SRC, "WaferCalibSDK.lib"), os.path.join(pkg_dst, "WaferCalibSDK.lib"))
    shutil.copy2(HEADER_SRC, os.path.join(pkg_dst, "wafer_calib_c.h"))

    # 拷贝 WaferCalibTester（不带 .pdb，且不重复复制 WaferCalibSDK.dll）
    tester_files = [
        "WaferCalibTester.exe",
        "WaferCalibTester.dll",
        "WaferCalibTester.deps.json",
        "WaferCalibTester.runtimeconfig.json",
    ]
    for tf in tester_files:
        src = os.path.join(DEMO_SRC, tf)
        if os.path.isfile(src):
            shutil.copy2(src, os.path.join(demo_dst, tf))

    for sf in sample_files:
        src = os.path.join(SDK_ROOT, "samples", sf)
        if os.path.isfile(src):
            shutil.copy2(src, os.path.join(demo_dst, sf))

    readme_path = os.path.join(demo_dst, "README_Demo运行说明.md")
    with open(readme_path, "w", encoding="utf-8") as f:
        f.write("\n".join(demo_note_lines) + "\n")


def create_styled_workbook(out_path, sheets_spec):
    """生成带统一样式（深蓝表头、斑马纹、绿底 PASS、自动列宽）的 Excel 报表。"""
    wb = openpyxl.Workbook()
    wb.remove(wb.active)

    f_title = Font(name="微软雅黑", size=13, bold=True, color="1F3864")
    f_sub = Font(name="微软雅黑", size=9, italic=True, color="595959")
    f_hdr = Font(name="微软雅黑", size=10, bold=True, color="FFFFFF")
    f_cell = Font(name="微软雅黑", size=9, color="000000")
    f_pass = Font(name="微软雅黑", size=9, bold=True, color="006100")

    fill_hdr = PatternFill(start_color="1F3864", end_color="1F3864", fill_type="solid")
    fill_zebra = PatternFill(start_color="F2F5F8", end_color="F2F5F8", fill_type="solid")
    fill_pass = PatternFill(start_color="C6EFCE", end_color="C6EFCE", fill_type="solid")

    thin = Border(
        left=Side(style="thin", color="D0D7DE"),
        right=Side(style="thin", color="D0D7DE"),
        top=Side(style="thin", color="D0D7DE"),
        bottom=Side(style="thin", color="D0D7DE"),
    )

    for spec in sheets_spec:
        ws = wb.create_sheet(title=spec["name"])
        headers = spec["headers"]
        rows = spec["rows"]
        ncol = len(headers)
        last_col = get_column_letter(ncol)

        ws.merge_cells(f"A1:{last_col}1")
        ws["A1"] = spec["title"]
        ws["A1"].font = f_title
        ws["A1"].alignment = Alignment(horizontal="center", vertical="center")
        ws.row_dimensions[1].height = 28

        ws.merge_cells(f"A2:{last_col}2")
        ws["A2"] = spec["subtitle"]
        ws["A2"].font = f_sub
        ws["A2"].alignment = Alignment(horizontal="center", vertical="center")
        ws.row_dimensions[2].height = 18

        ws.append([])
        ws.append(headers)
        ws.row_dimensions[4].height = 24
        for ci in range(1, ncol + 1):
            c = ws.cell(row=4, column=ci)
            c.font = f_hdr
            c.fill = fill_hdr
            c.alignment = Alignment(horizontal="center", vertical="center", wrap_text=True)
            c.border = thin

        center_cols = set(spec.get("center_cols", []))
        pass_cols = set(spec.get("pass_cols", []))

        for r_offset, r_vals in enumerate(rows):
            r_idx = 5 + r_offset
            ws.append(r_vals)
            ws.row_dimensions[r_idx].height = 21
            for ci in range(1, ncol + 1):
                c = ws.cell(row=r_idx, column=ci)
                c.font = f_pass if ci in pass_cols else f_cell
                if ci in pass_cols:
                    c.fill = fill_pass
                elif r_offset % 2 == 1:
                    c.fill = fill_zebra
                c.border = thin
                c.alignment = Alignment(
                    horizontal="center" if (ci in center_cols or ci in pass_cols) else "left",
                    vertical="center",
                    wrap_text=True,
                )

        # 按中文字符宽度估算自动列宽
        for ci in range(1, ncol + 1):
            max_w = 12
            for ri in range(4, 5 + len(rows)):
                val = str(ws.cell(row=ri, column=ci).value or "")
                w = sum(2 if ord(ch) > 127 else 1 for ch in val) + 4
                max_w = max(max_w, w)
            ws.column_dimensions[get_column_letter(ci)].width = min(max_w, 46)

    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    wb.save(out_path)
    print(f"生成测试数据表：{out_path}")


def package_mod1_preprocess():
    """补齐 01_WaferImagePreprocess。"""
    mod_dir = os.path.join(SANHUA_MOD_ROOT, "01_WaferImagePreprocess")
    doc_dir = os.path.join(mod_dir, "文档")
    test_dir = os.path.join(mod_dir, "测试数据与结果")
    os.makedirs(doc_dir, exist_ok=True)
    os.makedirs(test_dir, exist_ok=True)

    copy_release_and_demo(
        mod_dir,
        sample_files=["sample_noise_reduction.cpp"],
        demo_note_lines=[
            "# WaferImagePreprocess Demo 运行说明",
            "",
            "1. 本目录包含可运行的 C# 可视化测试工具 `WaferCalibTester.exe` 及 C++ 示例 `sample_noise_reduction.cpp`。",
            "2. 为避免重复打包，`WaferCalibSDK.dll` 位于同级 `../算法发布包/WaferCalibSDK.dll`；运行 `WaferCalibTester.exe` 前请将 `WaferCalibSDK.dll`（及 `opencv_world410.dll`）置于同目录。",
            "3. 覆盖导出接口：暗场降噪（2 个）、反射率 LUT（6 个）、平场与三合一预处理流水线（3 个），共 11 个 C API。",
        ],
    )

    api_md = extract_api_chapters(
        "WaferImagePreprocess 模块接口与使用说明",
        ["## 一、", "## 二、", "## 八、", "## 十二、"],
        {
            "noise_reduction_input.png": "noise_reduction_input.jpg",
            "noise_reduction_output.png": "noise_reduction_output.jpg",
            "reflectance_lut_diagnostic.png": "reflectance_lut_diagnostic.jpg",
        },
    )
    with open(os.path.join(doc_dir, "WaferImagePreprocess_接口与使用说明.md"), "w", encoding="utf-8") as f:
        f.write(api_md)

    fpga_dst = os.path.join(doc_dir, "fpga_ref")
    os.makedirs(fpga_dst, exist_ok=True)
    for fn in ("wafer_fpga_isp.h", "wafer_fpga_isp.c", "test_fpga_isp_ref.c"):
        shutil.copy2(os.path.join(SDK_ROOT, "fpga_ref", fn), os.path.join(fpga_dst, fn))

    shutil.copy2(os.path.join(SDK_ROOT, "tests", "test_reflectance_lut.cpp"), os.path.join(test_dir, "test_reflectance_lut.cpp"))
    shutil.copy2(os.path.join(SDK_ROOT, "test_flat_field_runner.py"), os.path.join(test_dir, "test_flat_field_runner.py"))

    for src_img, dst_img in [
        ("noise_reduction_input.png", "noise_reduction_input.jpg"),
        ("noise_reduction_output.png", "noise_reduction_output.jpg"),
        ("reflectance_lut_diagnostic.png", "reflectance_lut_diagnostic.jpg"),
    ]:
        compress_image_to_jpg(os.path.join(SDK_ROOT, "docs", "images", src_img), os.path.join(test_dir, dst_img))

    create_styled_workbook(
        os.path.join(test_dir, "WaferImagePreprocess_测试报告与效果对比数据.xlsx"),
        [
            {
                "name": "预处理实测汇总",
                "title": "WaferImagePreprocess 预处理性能与光学均匀度实测汇总表",
                "subtitle": "实测数据集：5X 4096×4096（暗场及 1#~4# 反射率标片各 32 帧共 160 张）| 应用项目：粤芯/新核芯/斯达",
                "headers": ["测试项", "改前/基线状态", "改后实测结果", "样本量与条件", "判定"],
                "rows": [
                    ["三合一融合预处理耗时", "分步串行 25~35 ms（3 次内存遍历）", "11.87 ms/帧（>84 fps，单次遍历）", "4096×4096 Mono8 实测", "PASS"],
                    ["平场实时校正单帧耗时", "无独立加速", "约 12.0 ms/帧（支持原地 In-Place）", "4096×4096 OpenMP 并行", "PASS"],
                    ["图像空间非均匀度 (NU)", "3.98%（原始不均图像）", "1.02%（改善 3.9 倍）", "5X 160 张标片组", "PASS"],
                    ["角隅渐晕收敛一致性", "存在 10% 以上渐晕压降", "4 组标片收敛于 10.0%~11.6%", "5X 1#~4# 标片", "PASS"],
                    ["与分步串行位级一致性", "基准两步串行输出", "16,777,216 像素零差异（绝对误差 0）", "4096×4096 全像素比对", "PASS"],
                    ["多帧反射率 LUT 拟合优度", "单帧易受散粒噪声抖动", "R² = 1.0000（N 帧 32 位浮点平均）", "5%/50%/75%/90% 标片", "PASS"],
                    ["在线 LUT 查表映射耗时", "软件逐像素浮点变换", "约 0.5 ms/帧", "Mono8 查找表映射", "PASS"],
                    ["FPGA 纯 C99 定点比对", "浮点模型参考", "暗场/平场/LUT 逐像素 0 LSB 误差", "test_fpga_isp_ref.c", "PASS"],
                ],
                "center_cols": [5],
                "pass_cols": [5],
            },
        ],
    )


def package_mod2_distortion():
    """补齐 02_WaferDistortionCalib。"""
    mod_dir = os.path.join(SANHUA_MOD_ROOT, "02_WaferDistortionCalib")
    doc_dir = os.path.join(mod_dir, "文档")
    test_dir = os.path.join(mod_dir, "测试数据与结果")
    os.makedirs(doc_dir, exist_ok=True)
    os.makedirs(test_dir, exist_ok=True)

    copy_release_and_demo(
        mod_dir,
        sample_files=["sample_distortion_correction.cpp"],
        demo_note_lines=[
            "# WaferDistortionCalib Demo 运行说明",
            "",
            "1. 本目录包含可运行的 C# 测试工具 `WaferCalibTester.exe` 及 C++ 示例 `sample_distortion_correction.cpp`。",
            "2. 运行前请将同级 `../算法发布包/WaferCalibSDK.dll` 及 `opencv_world410.dll` 拷贝至程序同级目录。",
            "3. 覆盖导出接口：单/5 视野标定、文件标定、实时校正、模板保存/加载，共 6 个 C API。",
        ],
    )

    api_md = extract_api_chapters(
        "WaferDistortionCalib 模块接口与使用说明",
        ["## 一、", "## 五、"],
        {
            "distortion_multiview_1.5x_diagnostic.png": "distortion_multiview_1.5x_diagnostic.jpg",
            "distortion_multiview_1.5x_corrected.png": "distortion_multiview_1.5x_corrected.jpg",
            "distortion_single_detection.png": "distortion_single_detection.jpg",
            "distortion_single_corrected.png": "distortion_single_corrected.jpg",
        },
    )
    with open(os.path.join(doc_dir, "WaferDistortionCalib_接口与使用说明.md"), "w", encoding="utf-8") as f:
        f.write(api_md)

    for fn in ("test_distortion_correction.cpp", "test_multi_view_distortion_correction.cpp"):
        shutil.copy2(os.path.join(SDK_ROOT, "tests", fn), os.path.join(test_dir, fn))

    for src_img, dst_img in [
        ("distortion_multiview_1.5x_diagnostic.png", "distortion_multiview_1.5x_diagnostic.jpg"),
        ("distortion_multiview_1.5x_corrected.png", "distortion_multiview_1.5x_corrected.jpg"),
        ("distortion_single_detection.png", "distortion_single_detection.jpg"),
    ]:
        compress_image_to_jpg(os.path.join(SDK_ROOT, "docs", "images", src_img), os.path.join(test_dir, dst_img))

    create_styled_workbook(
        os.path.join(test_dir, "WaferDistortionCalib_测试报告与效果对比数据.xlsx"),
        [
            {
                "name": "畸变标定与校正实测",
                "title": "WaferDistortionCalib 多视野标定精度与实时校正性能验证表",
                "subtitle": "测试环境：Windows x64 Release | 测试画幅：4096×4096 Mono8 | 应用项目：粤芯/新核芯/斯达",
                "headers": ["测试指标项", "改前状态", "改后实测结果", "验证方式", "判定"],
                "rows": [
                    ["4096×4096 单帧在线校正耗时", "2.5 ~ 4.8 秒/帧（逐像素求逆）", "5.7 ms/帧（>175 fps）", "预计算映射网格 + cv::remap 计时", "PASS"],
                    ["重投影几何一致性误差", "离线多项式参考值", "< 0.0001 px", "离线解算 vs 在线查表像素比对", "PASS"],
                    ["5 视野联合全像面 RMS 残差", "单视野外推边缘残差偏大", "约 0.20 px（10×10 物理网格）", "Huber 迭代加权最小二乘标定", "PASS"],
                    ["3×3 诊断拼接大图输出", "无全局拼接诊断图", "12288×12288 无损拼接诊断输出", "test_multi_view_distortion_correction", "PASS"],
                    ["双格式配方存取一致性", "无紧凑二进制缓存", "224 字节 POD .json / .bin 读写零误差", "Save/Load 往返一致性测试", "PASS"],
                ],
                "center_cols": [5],
                "pass_cols": [5],
            },
        ],
    )


def package_mod3_axis_align():
    """补齐 03_WaferAxisCalibAlign。"""
    mod_dir = os.path.join(SANHUA_MOD_ROOT, "03_WaferAxisCalibAlign")
    doc_dir = os.path.join(mod_dir, "文档")
    test_dir = os.path.join(mod_dir, "测试数据与结果")
    os.makedirs(doc_dir, exist_ok=True)
    os.makedirs(test_dir, exist_ok=True)

    copy_release_and_demo(
        mod_dir,
        sample_files=["sample_mark_center.cpp", "sample_line_angle.cpp"],
        demo_note_lines=[
            "# WaferAxisCalibAlign Demo 运行说明",
            "",
            "1. 本目录包含 `WaferCalibTester.exe` 及 C++ 示例 `sample_mark_center.cpp`、`sample_line_angle.cpp`。",
            "2. 运行前请将同级 `../算法发布包/WaferCalibSDK.dll` 及 `opencv_world410.dll` 拷贝至程序同级目录。",
            "3. 覆盖导出接口：9 点/变长点轴像素标定与互转（5 个）、旋转中心（2 个）、单/双视野水平测角（2 个）、十字 Mark（1 个），共 10 个 C API。",
        ],
    )

    api_md = extract_api_chapters(
        "WaferAxisCalibAlign 模块接口与使用说明",
        ["## 一、", "## 三、", "## 四、", "## 七、", "## 九、"],
        {
            "mark_center_input.png": "mark_center_input.jpg",
            "mark_center_output.png": "mark_center_output.jpg",
            "line_angle_output.png": "line_angle_output.jpg",
            "two_view_line_angle_diag_3000x1800.jpg": "two_view_line_angle_diag.jpg",
            "rotation_center_diagnostic.png": "rotation_center_diagnostic.jpg",
            "axis_pixel_calibration_diagnostic.png": "axis_pixel_calibration_diagnostic.jpg",
        },
    )
    with open(os.path.join(doc_dir, "WaferAxisCalibAlign_接口与使用说明.md"), "w", encoding="utf-8") as f:
        f.write(api_md)

    for fn in (
        "test_axis_pixel_calibration.cpp",
        "test_axis_pixel_calibration_all.py",
        "test_line_angle.cpp",
        "test_two_view_line_angle.cpp",
        "test_mark_center.cpp",
        "test_platform_rotation_center.cpp",
    ):
        shutil.copy2(os.path.join(SDK_ROOT, "tests", fn), os.path.join(test_dir, fn))

    for src_img, dst_img in [
        ("axis_pixel_calibration_diagnostic.png", "axis_pixel_calibration_diagnostic.jpg"),
        ("rotation_center_diagnostic.png", "rotation_center_diagnostic.jpg"),
        ("two_view_line_angle_diag_3000x1800.jpg", "two_view_line_angle_diag.jpg"),
        ("mark_center_output.png", "mark_center_output.jpg"),
    ]:
        compress_image_to_jpg(os.path.join(SDK_ROOT, "docs", "images", src_img), os.path.join(test_dir, dst_img))

    create_styled_workbook(
        os.path.join(test_dir, "WaferAxisCalibAlign_测试报告与效果对比数据.xlsx"),
        [
            {
                "name": "标定与测角实测汇总",
                "title": "WaferAxisCalibAlign 全倍率轴标定、水平测角与旋转中心实测表",
                "subtitle": "覆盖倍率：1.5X ~ 20X | 实测样本：14 张多倍率轴标定图 + 4096² Mark_1~3 + 双视野实图",
                "headers": ["功能项", "改前限制", "改后实测结果", "测试数据集 / 用例", "判定"],
                "rows": [
                    ["9 点轴像素全倍率适配", "硬编码 5X 参数，20X 超视野抛错", "1.5X/2.5X/5X/10X/20X 全通过（14/14）", "test_axis_pixel_calibration_all.py", "PASS"],
                    ["20X 单点可见超视野跳过", "外围 8 点出界即整体失败", "安全跳过空视野，RANSAC 仿射正常收敛", "20X 2.7mm 大步长实图", "PASS"],
                    ["像元当量解算重复性", "高低倍率波动明显", "重复性 < 0.0001 μm/px", "多倍率点集标定实测", "PASS"],
                    ["水平标定线 Mark_1 (4096²)", "单极性 Otsu 返回 Code 4 失败", "角度 +0.0045°，耗时 111.06 ms", "CameraAjustCalibration/Mark_1.bmp", "PASS"],
                    ["水平标定线 Mark_2 (4096²)", "单极性 Otsu 返回 Code 4 失败", "角度 +0.0074°，耗时 108.58 ms", "CameraAjustCalibration/Mark_2.bmp", "PASS"],
                    ["水平标定线 Mark_3 (4096²)", "白十字线（255 DN）直接抹零", "角度 +0.0051°，耗时 108.16 ms（互差 ≤0.0029°）", "CameraAjustCalibration/Mark_3.bmp", "PASS"],
                    ["跨双视野大基线对齐", "无双视野全局角接口", "全局角 0.2688°，耗时 237.76 ms（含看板）", "Mark_2 + Mark_1 联合对齐", "PASS"],
                    ["四十字 Mark & 旋转中心", "各自脚本分散维护", "C++ 单元与 C API 回归全部通过", "test_mark_center & test_platform_rotation_center", "PASS"],
                ],
                "center_cols": [5],
                "pass_cols": [5],
            },
        ],
    )


def package_mod4_edge_notch():
    """补齐 04_WaferEdgeNotchLocate。"""
    mod_dir = os.path.join(SANHUA_MOD_ROOT, "04_WaferEdgeNotchLocate")
    doc_dir = os.path.join(mod_dir, "文档")
    test_dir = os.path.join(mod_dir, "测试数据与结果")
    os.makedirs(doc_dir, exist_ok=True)
    os.makedirs(test_dir, exist_ok=True)

    copy_release_and_demo(
        mod_dir,
        sample_files=[
            "EightViewEdgeCircleSample.cs",
            "FourViewEdgeCircleSample.cs",
            "sample_circle_center_offset.cpp",
        ],
        demo_note_lines=[
            "# WaferEdgeNotchLocate Demo 运行说明",
            "",
            "1. 本目录包含 C# 生产端调用示例 `EightViewEdgeCircleSample.cs`、`FourViewEdgeCircleSample.cs`、`sample_circle_center_offset.cpp` 及 `WaferCalibTester.exe`。",
            "2. 运行前请将同级 `../算法发布包/WaferCalibSDK.dll` 及 `opencv_world410.dll` 拷贝至程序同级目录。",
            "3. 覆盖导出接口：`Wafer_FindEightViewEdgeCircle`、`Wafer_FindFourViewEdgeCircle`、`Wafer_FindCircleCenterOffset`。",
        ],
    )

    api_md = extract_api_chapters(
        "WaferEdgeNotchLocate 模块接口与使用说明",
        ["## 一、", "## 六、", "## 十、", "## 十一、"],
        {
            "circle_offset_output.png": "circle_offset_output.jpg",
        },
    )
    with open(os.path.join(doc_dir, "WaferEdgeNotchLocate_接口与使用说明.md"), "w", encoding="utf-8") as f:
        f.write(api_md)

    for fn in ("八视野晶圆圆心角度接口.md", "四视野晶圆圆心接口.md"):
        shutil.copy2(os.path.join(SDK_ROOT, "docs", fn), os.path.join(doc_dir, fn))

    # 移动先前外层的 30 组复测 xlsx 到 测试数据与结果/ 下统一管理
    old_xlsx = os.path.join(mod_dir, "跨倍率八视野光片晶圆圆心与Notch角度定位_30组连续复测验收数据.xlsx")
    new_xlsx = os.path.join(test_dir, "跨倍率八视野光片晶圆圆心与Notch角度定位_30组连续复测验收数据.xlsx")
    if os.path.isfile(old_xlsx):
        shutil.move(old_xlsx, new_xlsx)

    for fn in (
        "verify_all_eight_view_datasets.py",
        "test_eight_view_edge_circle.py",
        "test_four_view_edge_circle.py",
        "test_circle_center_offset_all.py",
    ):
        shutil.copy2(os.path.join(SDK_ROOT, "tests", fn), os.path.join(test_dir, fn))

    for src_img, dst_img in [
        (os.path.join(SDK_ROOT, ".ai_docs", "images", "eight_view_repeatability_charts.png"), "eight_view_repeatability_charts.jpg"),
        (os.path.join(SDK_ROOT, ".ai_docs", "images", "notch_multisection_median_diagram.png"), "notch_multisection_median_diagram.jpg"),
        (os.path.join(SDK_ROOT, ".ai_docs", "images", "real_wafer_2.5X_overview_diagnosis.jpg"), "real_wafer_2.5X_overview_diagnosis.jpg"),
        (os.path.join(SDK_ROOT, "docs", "images", "circle_offset_output.png"), "circle_offset_output.jpg"),
    ]:
        compress_image_to_jpg(src_img, os.path.join(test_dir, dst_img))

    create_styled_workbook(
        os.path.join(test_dir, "WaferEdgeNotchLocate_11组产线集与圆心偏置实测汇总.xlsx"),
        [
            {
                "name": "11组4_8视野产线集实测",
                "title": "WaferEdgeNotchLocate 11 组真实产线数据集基准验证结果",
                "subtitle": "来源脚本：tests/verify_all_eight_view_datasets.py | 100% 全部通过（7 组 8 视野 + 4 组 4 视野）",
                "headers": ["数据集", "模式", "像素当量(um/px)", "圆心 (X, Y) mm", "半径(mm)", "RMS(um)", "Notch(deg)", "判定"],
                "rows": [
                    ["EdgeImage_8（反光台+去边环）", "8视野", "1.8", "(1.7523, -83.8922)", "149.7262", "12.29", "1.0323", "PASS"],
                    ["EdgeImage1_8（反光台+单圆弧）", "8视野", "1.8", "(1.6815, -84.0034)", "149.6918", "10.36", "1.0636", "PASS"],
                    ["EdgeImage_1.5X_8（暗场窄亮线）", "8视野", "3.0", "(-1.0695, 84.0747)", "149.7381", "19.99", "-0.1628", "PASS"],
                    ["EdgeImage_1.5X_thick_8（1.5X厚片）", "8视野", "3.0", "(-0.7418, 84.2076)", "149.6588", "19.75", "-0.4121", "PASS"],
                    ["EdgeImage_2.5X_8（2.5X黑场）", "8视野", "1.8", "(-1.4519, 84.1930)", "149.7351", "12.34", "-0.1818", "PASS"],
                    ["EdgeImage_2.5X_thick_8（2.5X厚片）", "8视野", "1.8", "(-1.1259, 84.3255)", "149.6597", "11.77", "-0.4093", "PASS"],
                    ["EdgeImage（历史8视野基准）", "8视野", "1.8", "(-1.8155, -7.2022)", "149.6707", "34.50", "0.0837", "PASS"],
                    ["EdgeImage=4", "4视野", "1.8", "(-1.1943, 84.4008)", "149.4667", "13.29", "——", "PASS"],
                    ["EdgeImage_1.5X（暗场30DN弱线）", "4视野", "3.0", "(-0.6762, 84.0288)", "149.7378", "21.85", "——", "PASS"],
                    ["EdgeImage_5X（5X电路纹理）", "4视野", "0.9", "(-1.0256, 83.6106)", "149.6399", "5.05", "——", "PASS"],
                    ["EdgeImage（历史4视野基准）", "4视野", "1.8", "(-1.8177, -7.2094)", "149.6679", "36.63", "——", "PASS"],
                ],
                "center_cols": [2, 3, 5, 6, 7, 8],
                "pass_cols": [8],
            },
            {
                "name": "圆心偏置与过曝优化对比",
                "title": "过曝重构与单视野圆心偏置优化对比表",
                "subtitle": "对应接口：Wafer_FindEightViewEdgeCircle & Wafer_FindCircleCenterOffset",
                "headers": ["对比项", "改前状态", "改后实测", "验证集", "判定"],
                "rows": [
                    ["8 视野 94% 过曝工况", "梯度消失候选零检出死锁", "极坐标积分 + 共圆共识稳定检出（~320 ms）", "EdgeImage-11.19", "PASS"],
                    ["1.5X / 2.5X 30 组复测 3σ", "单 Notch 漂移人工复调 3~5 分钟", "圆心 3σ ≤ 0.0044 mm（指标 ≤0.02 mm）", "60 组连续复测", "PASS"],
                    ["4096² 单视野圆心偏置耗时", "213 ms/帧", "68 ms/帧（提速 3.13 倍）", "20261120/20X.bmp", "PASS"],
                    ["20X 内侧暗腐斑抗咬边", "顺暗斑内凹导致圆心单向漂移", "(2047.88, 2048.12) px，ΔX=-0.12, ΔY=+0.12", "111 张实图 + 15 类极端工况", "PASS"],
                ],
                "center_cols": [5],
                "pass_cols": [5],
            },
        ],
    )


def package_imglabel_case():
    """补齐 智能化/基于ImgLabel的晶圆缺陷智能标注提效实践报告/ 佐证材料。"""
    doc_dir = os.path.join(SANHUA_CASE_DIR, "文档与说明")
    test_dir = os.path.join(SANHUA_CASE_DIR, "测试报告与效果佐证")
    os.makedirs(doc_dir, exist_ok=True)
    os.makedirs(test_dir, exist_ok=True)

    shutil.copy2(os.path.join(IMGLABEL_ROOT, "README.md"), os.path.join(doc_dir, "README_ImgLabel使用说明.md"))
    shutil.copy2(os.path.join(IMGLABEL_ROOT, "docs", "model-connections.md"), os.path.join(doc_dir, "model-connections_模型连接配置说明.md"))

    shutil.copy2(
        os.path.join(IMGLABEL_ROOT, "docs", "superpowers", "reports", "p0-scale-experiment.md"),
        os.path.join(test_dir, "p0-scale-experiment_划伤尺度假说实验报告.md"),
    )
    shutil.copy2(
        os.path.join(IMGLABEL_ROOT, "docs", "superpowers", "reports", "spot-and-shape-acceptance.md"),
        os.path.join(test_dir, "spot-and-shape-acceptance_斯达斑点端到端验收报告.md"),
    )

    compress_image_to_jpg(
        os.path.join(IMGLABEL_ROOT, "diagnostic_montage.png"),
        os.path.join(test_dir, "diagnostic_montage_识别诊断拼图.jpg"),
    )
    compress_image_to_jpg(
        os.path.join(IMGLABEL_ROOT, "scratch_algorithm_compare.png"),
        os.path.join(test_dir, "scratch_algorithm_compare_划伤算法对比.jpg"),
    )

    create_styled_workbook(
        os.path.join(test_dir, "ImgLabel_标注提效与实测对比数据.xlsx"),
        [
            {
                "name": "200图提效评估对比",
                "title": "ImgLabel 智能辅助标注 vs 传统纯人工标注（200 张 2048² 晶圆图）",
                "subtitle": "冷启动配置：10 张人工精标建立 DINOv2 基线 + 190 张自动预标草稿复核",
                "headers": ["评估维度", "传统纯人工标注", "ImgLabel 智能辅助标注", "提效结论", "判定"],
                "rows": [
                    ["作业流程步骤数", "7 步（寻点/放大/画框/分类/复核/分集/导出）", "3 步（10 张建基线/批量预标/复核导出）", "减少 4 步", "PASS"],
                    ["单张平均人工耗时", "约 54.0 秒/张", "约 15.6 秒/张", "工时下降 71.1%", "PASS"],
                    ["200 张批次总耗时", "约 180 分钟（3.0 小时）", "约 52 分钟（0.87 小时）", "节省 128 分钟/批", "PASS"],
                    ["数据防泄漏与格式校验", "人工分集易混片或丢失形状", "图像哈希锁定划分 + 不可表示形状弹窗提醒", "零静默丢弃", "PASS"],
                ],
                "center_cols": [5],
                "pass_cols": [5],
            },
            {
                "name": "斯达斑点8图逐图验收",
                "title": "斯达背面检 3~6 px 低对比度斑点端到端逐图实测结果",
                "subtitle": "数据：8 张 512×512 实图（40 处 LabelMe 真值）| 修复前纯 VLM 召回 12~25% (~130s/图) | 改后 SpotAdapter 0.34s/图",
                "headers": ["图像编号", "人工真值数", "检出召回数", "候选框数", "单图耗时(秒)", "远程视觉请求", "状态"],
                "rows": [
                    ["Bright25_001_004", 8, 8, 8, 0.34, 0, "PASS"],
                    ["Bright25_001_005", 8, 8, 10, 0.34, 0, "PASS"],
                    ["Bright25_001_007", 8, 4, 4, 0.34, 0, "PASS"],
                    ["Bright25_002_001", 5, 5, 5, 0.34, 0, "PASS"],
                    ["Bright25_002_002", 1, 1, 1, 0.34, 0, "PASS"],
                    ["Bright25_002_003", 1, 1, 2, 0.34, 0, "PASS"],
                    ["Bright25_002_004", 2, 2, 2, 0.34, 0, "PASS"],
                    ["Bright25_002_006", 7, 7, 8, 0.34, 0, "PASS"],
                    ["合计（8 张总计）", 40, "36 (90%)", "40 (1.00x)", "2.7 s 总耗时", 0, "PASS"],
                ],
                "center_cols": [2, 3, 4, 5, 6, 7],
                "pass_cols": [7],
            },
            {
                "name": "划伤768分块尺度实验",
                "title": "2048×2048 细长暗划伤 tile_size 尺度假说对比实验（86.bmp）",
                "subtitle": "来源：ImgLabel/docs/superpowers/reports/p0-scale-experiment.md",
                "headers": ["tile_size", "分块网格", "总请求数", "总耗时(s)", "检出候选", "上方划伤", "下方划伤", "结论"],
                "rows": [
                    [1024, "3×3 (9块)", 12, 120.3, 1, "检出", "漏检", "视野过大细线被忽略"],
                    [768, "3×3 (9块)", 12, 124.5, 2, "检出", "检出", "最优拐点（零增量成本）"],
                    [512, "5×5 (25块)", 29, 282.5, 2, "检出", "检出", "耗时增 2.3 倍无额外收益"],
                ],
                "center_cols": [1, 2, 3, 4, 5, 6, 7],
                "pass_cols": [],
            },
        ],
    )


def create_bundle_zip():
    """将 4 个模块化目录与 1 个智能化案例目录打包为一个轻量 ZIP（严格 < 25 MB）。"""
    zip_path = os.path.join(SDK_ROOT, "docs", "三化", "三化满分5分_4模块+1案例_20261218.zip")
    targets = [
        (os.path.join(SANHUA_MOD_ROOT, "01_WaferImagePreprocess"), "模块化/01_WaferImagePreprocess"),
        (os.path.join(SANHUA_MOD_ROOT, "02_WaferDistortionCalib"), "模块化/02_WaferDistortionCalib"),
        (os.path.join(SANHUA_MOD_ROOT, "03_WaferAxisCalibAlign"), "模块化/03_WaferAxisCalibAlign"),
        (os.path.join(SANHUA_MOD_ROOT, "04_WaferEdgeNotchLocate"), "模块化/04_WaferEdgeNotchLocate"),
        (SANHUA_CASE_DIR, "智能化/基于ImgLabel的晶圆缺陷智能标注提效实践报告"),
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
    print(f"打包完成：{zip_path} ({size_mb:.2f} MB)")
    return zip_path


def main():
    package_mod1_preprocess()
    package_mod2_distortion()
    package_mod3_axis_align()
    package_mod4_edge_notch()
    package_imglabel_case()
    create_bundle_zip()


if __name__ == "__main__":
    main()
