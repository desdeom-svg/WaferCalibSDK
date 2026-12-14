#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
生成两套标准化规范文档及其配套三化申请 DOCX（共 4 个文件）：
1. 晶圆视觉算法标准化库接口封装与上位机集成规范-V1.0-20261214.docx
2. 三化申请_晶圆视觉算法标准化库接口封装与上位机集成规范_1.0.0_20261214.docx
3. 工业相机在线实时图像校正算法与FPGA硬件交接规范-V1.0-20261214.docx
4. 三化申请_工业相机在线实时图像校正算法与FPGA硬件交接规范_1.0.0_20261214.docx
"""

import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from sanhua_docx_common import (
    init_a4_document,
    add_title_block,
    add_h1,
    add_h2,
    add_styled_paragraph,
    add_code_block,
    build_styled_table,
    save_docx,
    COLOR_TEXT_BLACK,
)


OUT_DIR = r"D:\Projects\opencvProject\WaferCalibSDK\docs\三化"


def build_dll_interface_spec_docx():
    """1. 生成《晶圆视觉算法标准化库接口封装与上位机集成规范 V1.0》。"""
    doc = init_a4_document()
    add_title_block(
        doc,
        "晶圆视觉算法标准化库接口封装与上位机集成规范",
        "V1.0 · 受控技术标准（基于 WaferCalibSDK 实践）",
    )

    build_styled_table(
        doc,
        ["文档属性", "内容"],
        [
            ["文档编号", "STD-ALG-WAFER-001"],
            ["版本号 / 生效日期", "V1.0 / 2026-12-14"],
            ["适用基准库", "WaferCalibSDK（C++17 / OpenCV 4.10.0 / Windows x64）"],
            ["适用项目", "粤芯（2条产线）、新核芯（1条产线）、斯达（3条产线）"],
            ["归档路径", "\\\\192.168.15.20\\Standard\\Algorithm\\SOP\\晶圆视觉算法标准化库接口封装与上位机集成规范-V1.0-20261214.docx"],
            ["编制 / 部门", "王涛 / 特项组"],
        ],
        col_widths_dxa=[2206, 6819],
    )

    add_h1(doc, "1. 适用范围与术语约定")
    add_styled_paragraph(
        doc,
        "本规范基于 WaferCalibSDK 动态库在晶圆检测设备上的工程实践制定，用于统一晶圆视觉算法库（C++17 / OpenCV）对 C# (.NET / WPF / WinForms)、C++ 上位机的接口封装、内存约定、错误码及发布检查要求。",
    )
    build_styled_table(
        doc,
        ["术语", "定义"],
        [
            ["Mono8", "单通道 8 位无符号灰度图像（CV_8UC1），每像素占 1 字节，取值范围 0~255。"],
            ["Stride（行步长）", "图像相邻两行起始地址的字节间隔；本规范强制连续紧凑存储，即 Stride == Width。"],
            ["POD 结构体", "不含指针、虚函数或 C++ 容器的顺序布局结构体（Plain Old Data），供 C ABI 跨语言直通。"],
        ],
        col_widths_dxa=[2206, 6819],
    )

    add_h1(doc, "2. 工程目录与版本命名规范")
    add_styled_paragraph(
        doc,
        "算法模块须采用单一仓库与 CMake 构建，保持仓库名、工程名、DLL 名与发布包名一致，不使用中文与空格；版本号严格遵循三位语义化格式 MAJOR.MINOR.PATCH（如 1.0.0），Git Tag、DLL 元数据与 Release Note 三处一致。",
    )
    build_styled_table(
        doc,
        ["目录 / 文件", "职责要求"],
        [
            ["include/<lib>/c_api/", "唯一对外 C ABI 导出头文件（如 wafer_calib_c.h），禁止暴露 STL/OpenCV 类型。"],
            ["src/modules/ & src/c_api/", "C++ 算法模块实现与纯 C 包装层分离；导出宏统一使用 __declspec(dllexport/dllimport)。"],
            ["samples/ & tests/", "提供可编译运行的 C++/C# 示例与自动化回归脚本，覆盖接口正常/异常分支。"],
            ["docs/", "随包提供接口说明、版本履历（CHANGELOG.md）及三方组件声明（NOTICE）。"],
        ],
        col_widths_dxa=[2607, 6418],
    )

    add_h1(doc, "3. 图像数据与内存对齐规范")
    build_styled_table(
        doc,
        ["数据类型", "像素排列与通道", "缓冲区最小字节数", "说明"],
        [
            ["面阵输入/输出图", "Mono8（单通道连续）", "width * height", "严格要求 Stride == width，不接受带行尾补齐的位图内存。"],
            ["单图诊断标注图", "BGR8（三通道交织）", "width * height * 3", "result_bgr 为可选输出，传入 NULL 时跳过绘制以节省耗时。"],
            ["多视野拼接诊断图", "BGR8（3×3 拓扑拼接）", "(width * 3) * (height * 3) * 3", "如 5 视野点阵联合标定诊断大图，由调用方按 9 倍画幅预分配。"],
            ["浮点平场增益图", "32-bit float 单通道", "width * height * 4", "与 32 位浮点 TIFF 配方像素一一对应，支持直传指针零损耗复用。"],
        ],
        col_widths_dxa=[1900, 1900, 2225, 3000],
    )

    add_h1(doc, "4. 缓冲区生命周期管理约定")
    add_styled_paragraph(
        doc,
        "所有导出接口均遵循“谁分配、谁释放”原则：输入输出图像缓冲区、256 字节 LUT 表、畸变模板及结果结构体全部由上位机调用方预先分配与释放。SDK 内部不得在堆上申请并向调用方返回需跨 DLL 释放的指针，杜绝 CRT 堆不一致导致的崩溃与内存泄漏。",
    )

    add_h1(doc, "5. C ABI 导出与 POD 结构体规范")
    add_styled_paragraph(
        doc,
        "所有对外函数使用 extern \"C\" 导出，Windows x64 下采用 __cdecl 调用约定（与 C# CallingConvention.Cdecl 对应）。批量多图输入使用指针数组（const unsigned char**）配合显式宽高参数，禁止隐式依赖图像文件头。",
    )
    add_code_block(
        doc,
        """typedef struct WaferEightViewEdgeCircleResult {
    double center_x_mm;
    double center_y_mm;
    double radius_mm;
    double rms_residual_um;
    double max_residual_um;
    double notch_angle_deg;
} WaferEightViewEdgeCircleResult; // 6 个 double，固定 48 字节，无指针""",
    )

    add_h1(doc, "6. 统一状态码与异常隔离规范")
    add_styled_paragraph(
        doc,
        "所有 C ABI 函数必须以 int 状态码作为返回值，并在函数最外层包裹 try { ... } catch (...) { return WAFER_ERR_UNKNOWN; }，严禁 C++ 异常跨越 ABI 边界。函数执行失败时，输出结构体数值字段须统一清零或置为 NaN，防止上位机误用脏数据。",
    )
    build_styled_table(
        doc,
        ["状态码常量", "值", "含义", "上位机处理建议"],
        [
            ["WAFER_SUCCESS", "0", "执行成功", "正常读取输出缓冲区与结构体结果。"],
            ["WAFER_ERR_INVALID_PARAM", "1", "参数无效", "检查空指针、非法宽高、负数步长或 NaN 输入。"],
            ["WAFER_ERR_IMAGE_EMPTY", "2", "图像为空", "检查图像指针或采集帧有效性。"],
            ["WAFER_ERR_FORMAT_MISMATCH", "3", "尺寸或格式不匹配", "核对图像宽高与标定模板记录尺寸是否一致。"],
            ["WAFER_ERR_FEATURE_NOT_FOUND", "4", "未检出有效特征", "检查曝光、对焦、视野遮挡或轴坐标顺序。"],
            ["WAFER_ERR_FITTING_FAILED", "5", "几何拟合发散", "有效点不足或输入点序/轴坐标异常。"],
            ["WAFER_ERR_FILE_IO", "6", "配方文件读写失败", "检查路径权限、磁盘空间及模板文件完整性。"],
            ["WAFER_ERR_UNKNOWN", "999", "未分类内部异常", "记录现场图像与参数日志以便复现排查。"],
        ],
        col_widths_dxa=[2600, 700, 2000, 3725],
        center_cols={1},
    )

    add_h1(doc, "7. 参数与配方外置持久化规范")
    add_styled_paragraph(
        doc,
        "机种相关物理量（像素当量 um/px、轴坐标 stage_xy_mm、点阵间距、反射率阶梯）必须作为接口入参或外置配方传入，不得硬编码在算法源码中。配方统一支持人类可读文本格式（.json / .csv）与紧凑二进制/图像格式（.bin / 32-bit .tiff）。",
    )

    add_h1(doc, "8. C# (.NET) P/Invoke 上位机集成范例")
    add_styled_paragraph(
        doc,
        "上位机调用须使用 [StructLayout(LayoutKind.Sequential)] 匹配 C 结构体内存布局，图像字节数组通过 GCHandle.Alloc(..., GCHandleType.Pinned) 固定后在 try-finally 中释放，实现零内存拷贝直通调用：",
    )
    add_code_block(
        doc,
        """[DllImport("WaferCalibSDK.dll", CallingConvention = CallingConvention.Cdecl)]
public static extern int Wafer_FindEightViewEdgeCircle(
    IntPtr[] imageBuffers, double[] stageXyMm,
    int width, int height, double pixelSizeUm, out EightViewResult result);

// 固定 8 帧托管数组并保证 finally 释放句柄
GCHandle[] handles = new GCHandle[8];
IntPtr[] ptrs = new IntPtr[8];
try {
    for (int i = 0; i < 8; i++) {
        handles[i] = GCHandle.Alloc(frames[i], GCHandleType.Pinned);
        ptrs[i] = handles[i].AddrOfPinnedObject();
    }
    int code = Wafer_FindEightViewEdgeCircle(ptrs, stageXy, w, h, pxUm, out var res);
    if (code == 0 && !double.IsNaN(res.NotchAngle_deg)) { /* 使用结果 */ }
} finally {
    for (int i = 0; i < 8; i++) if (handles[i].IsAllocated) handles[i].Free();
}""",
    )

    add_h1(doc, "9. 发布前点检表（CheckList）与变更记录")
    build_styled_table(
        doc,
        ["序号", "检查项", "合格要求"],
        [
            ["1", "x64 构建与符号导出", "Release x64 干净编译 0 error，dumpbin /exports 无 C++ 修饰名漏出。"],
            ["2", "调用约定一致", "头文件与 C# P/Invoke 均显式声明 Cdecl，无栈平衡异常。"],
            ["3", "Stride 边界检查", "入口校验指针非空与尺寸下限，防止越界访存。"],
            ["4", "异常安全隔离", "C API 入口全部含 try-catch(...)，异常不穿透至托管层。"],
            ["5", "失败输出保护", "返回非 0 时结果字段置 NaN 或清零，缺 Notch 场景按约定保底返回圆心。"],
            ["6", "只读输入校验", "输入图像缓冲区在算法执行前后字节哈希一致（非 In-Place 接口）。"],
            ["7", "无内存泄漏", "连续循环压测 1000 次以上私有字节与句柄数稳定。"],
            ["8", "参数零硬编码", "不含机种名称、固定路径或客户专用阈值硬编码。"],
            ["9", "配套文档与示例", "README、C API 说明、CHANGELOG 与 C# 可运行 Demo 随包齐全。"],
            ["10", "多项目复核通过", "已在至少 2 个产线或机种上位机完成集成联调与回归。"],
        ],
        col_widths_dxa=[800, 2400, 5825],
        center_cols={0},
    )

    add_h2(doc, "版本变更记录")
    build_styled_table(
        doc,
        ["版本", "日期", "变更类型", "变更内容", "编制人"],
        [["1.0.0", "2026-12-14", "新建", "首次发布《晶圆视觉算法标准化库接口封装与上位机集成规范 V1.0》", "王涛"]],
        col_widths_dxa=[1152, 1344, 1344, 3841, 1344],
        center_cols={0, 1, 2, 4},
    )

    save_docx(doc, os.path.join(OUT_DIR, "晶圆视觉算法标准化库接口封装与上位机集成规范-V1.0-20261214.docx"))


def build_dll_spec_application_docx():
    """2. 生成《三化申请_晶圆视觉算法标准化库接口封装与上位机集成规范_1.0.0_20261214.docx》。"""
    doc = init_a4_document()
    add_title_block(doc, "三化申请", "算法 · 标准化 · 设计标准/规范/流程")

    add_h1(doc, "一、申请信息")
    build_styled_table(
        doc,
        ["字段", "填写内容"],
        [
            ["名称", "晶圆视觉算法标准化库接口封装与上位机集成规范 V1.0"],
            ["领域", "■ 算法\u3000\u3000□ 视觉"],
            ["三化类别", "■ 标准化\u3000\u3000□ 模块化\u3000\u3000□ 智能化"],
            ["内容类别", "设计标准/规范/流程"],
            ["申请类型", "■ 新建\u3000\u3000□ 迭代"],
            ["方向 / 专业", "晶圆视觉算法库接口封装与上位机软件集成"],
            ["适用对象", "WaferCalibSDK 动态库开发与 C# / C++ 上位机视觉集成开发"],
            ["版本", "1.0.0（新建）"],
            ["Git 仓库根地址", "不适用（标准化类，受控文件归档于公共盘受控目录）"],
            ["发布地址", "\\\\192.168.15.20\\Standard\\Algorithm\\SOP\\晶圆视觉算法标准化库接口封装与上位机集成规范-V1.0-20261214.docx"],
            ["维护人 A / B", "王涛 / 待填"],
            ["申请人 / 部门 / 日期", "王涛 / 特项组 / 2026-12-14"],
        ],
        col_widths_dxa=[2206, 6819],
    )

    add_h1(doc, "二、背景")
    build_styled_table(
        doc,
        ["层次", "填写内容"],
        [
            ["现状", "此前各晶圆检测机种的底层算法 DLL 在接口签名、图像内存步长（Stride）、错误码定义及 C# 传参方式上缺乏统一约束，上位机常需针对不同算子单独做内存拷贝与异常适配。"],
            ["痛点", "不同工位集成平均需 3~5 人日联调内存对齐与异常问题，且易因跨 DLL 堆释放或结构体字节不匹配导致偶发崩溃。"],
            ["触发点", "结合 WaferCalibSDK 在粤芯、新核芯、斯达三个项目的标准化落地经验，输出统一接口封装与集成规范并供团队复用。"],
        ],
        col_widths_dxa=[1404, 7621],
    )
    add_styled_paragraph(doc, "", space_after_pt=2.0)
    build_styled_table(
        doc,
        ["指标", "现状（改前）", "目标（改后）", "度量方式"],
        [
            ["接口与错误码标准数量", "各算子各自约定，无统一文档", "1 份受控接口规范（8 项状态码）", "规范文件条款核查"],
            ["上位机接口适配集成耗时", "平均 5 人日/工位", "降至 1.5 人日/工位", "工程联调工时记录"],
            ["跨语言调用崩溃/泄漏率", "偶发内存对齐或释放问题", "0 次（全量走调用方缓冲 + Cdecl）", "1000 次压测与产线运行记录"],
        ],
        col_widths_dxa=[2206, 2206, 2206, 2407],
    )

    add_h1(doc, "三、解决的问题")
    build_styled_table(
        doc,
        ["序号", "问题（含量化）", "对应条款", "预期收益"],
        [
            ["P1", "图像通道、步长与诊断图尺寸口径不一，集成时反复出现错位或越界", "条款 3、4", "统一 Mono8/BGR8 缓冲约定，消除图像错位"],
            ["P2", "跨语言结构体布局与异常捕获无标准，C++ 异常偶发穿透导致上位机闪退", "条款 5、6", "固定 POD + 8 项状态码，崩溃归零"],
            ["P3", "新工位 C# P/Invoke 封装每次从头编写，平均联调 5 人日", "条款 7、8、9", "提供标准模板与点检表，集成降至 1.5 人日"],
            ["边界", "仅规范视觉算法动态库 C ABI 接口封装与上位机调用，不覆盖算法内部数学实现与 UI 设计", "——", "——"],
        ],
        col_widths_dxa=[902, 4212, 2106, 1805],
        center_cols={0},
    )

    add_h1(doc, "四、功能信息")
    add_h2(doc, "4.1 新建：支持的条款")
    build_styled_table(
        doc,
        ["序号", "条款 / 章节", "说明（输入 / 输出 / 约束）"],
        [
            ["1", "适用范围与术语定义", "界定 Mono8、Stride、POD 结构体等核心概念，适用于 C++ DLL 与 C# 上位机。"],
            ["2", "工程目录与版本命名", "规定 include/src/samples/tests 结构、x64 构建及三位版本号一致性。"],
            ["3", "图像数据与内存对齐", "强制 Mono8 连续内存（Stride==Width），明确 BGR8 单图与 3×3 拼接图尺寸公式。"],
            ["4", "缓冲区生命周期管理", "明确全部缓冲由调用方分配与释放，禁止跨 DLL 传递堆内存指针。"],
            ["5", "C ABI 导出与 POD 结构体", "统一 extern \"C\" + Cdecl 调用约定及无指针顺序布局结果结构体。"],
            ["6", "统一状态码与异常隔离", "固化 0/1/2/3/4/5/6/999 状态码、try-catch(...) 拦截及失败清零/置 NaN 约定。"],
            ["7", "参数与配方外置持久化", "规定物理参数入参化与 .json/.bin/.csv/.tiff 外置配方，禁止硬编码。"],
            ["8", "C# P/Invoke 标准调用范例", "给出 StructLayout、GCHandle 固定内存及 try-finally 释放标准代码模板。"],
            ["9", "发布前点检表（CheckList）", "定义 10 项可执行发布检查条目，作为上线评审门禁。"],
            ["10", "版本变更记录机制", "规定规范与对应 SDK 版本联动更新及公共盘归档规则。"],
        ],
        col_widths_dxa=[784, 2354, 5887],
        center_cols={0},
    )

    add_h2(doc, "4.2 迭代：版本信息")
    build_styled_table(
        doc,
        ["版本", "日期", "变更类型", "变更内容", "关联问题单"],
        [["1.0.0", "2026-12-14", "新增能力", "首次发布《晶圆视觉算法标准化库接口封装与上位机集成规范 V1.0》", "——"]],
        col_widths_dxa=[1152, 1344, 1536, 3649, 1344],
        center_cols={0, 1, 2, 4},
    )
    add_styled_paragraph(doc, "兼容性：■ 向下兼容\u3000\u3000□ 需迁移", bold=True, space_before_pt=4.0, space_after_pt=4.0)

    add_h2(doc, "4.3 功能深度")
    build_styled_table(
        doc,
        ["项目", "填写内容"],
        [
            ["适用范围", "适用于公司内部基于 C++/OpenCV 封装的晶圆视觉算法动态库及其 C# 上位机集成项目；不含内部算法原理与 UI 样式。"],
            ["执行一致性", "全部接口遵循条款 3~6 统一约定，并通过条款 9 的 10 项发布前点检表复核。"],
            ["验证方式", "已直接指导 WaferCalibSDK 1.0.0（30 个导出接口）开发并完成 15 套自动化测试，在粤芯、新核芯、斯达 3 个项目上线采纳。"],
            ["边界与限制", "当前规范面向 Windows x64（C++17 / .NET）；若新增 Linux .so 或非 Mono8/BGR8 格式需升版补充。"],
        ],
        col_widths_dxa=[1604, 7421],
    )

    add_h1(doc, "五、交付物")
    build_styled_table(
        doc,
        ["交付物", "已提交", "位置 / 说明"],
        [
            ["受控规范文件", "■", "晶圆视觉算法标准化库接口封装与上位机集成规范-V1.0-20261214.docx"],
            ["点检表（CheckList）", "■", "规范第 9 章（10 项发布前自检条目）"],
            ["标准代码范例", "■", "规范第 8 章及 WaferCalibSDK/samples/*.cs"],
            ["落地验证记录", "■", "WaferCalibSDK 1.0.0 回归测试记录与 C API 手册"],
            ["命名规范", "■", "文件名带版本号 V1.0 与生效日期 20261214"],
        ],
        col_widths_dxa=[2607, 1203, 5215],
        center_cols={1},
    )

    add_h1(doc, "六、应用项目")
    build_styled_table(
        doc,
        ["机种 / 项目", "客户", "使用版本", "产线 / 设备", "备注"],
        [
            ["粤芯", "粤芯", "1.0.0", "2条产线", "按规范完成 WaferCalibSDK 上位机对接，确认人：王涛"],
            ["新核芯", "新核芯", "1.0.0", "1条产线", "按规范完成 WaferCalibSDK 上位机对接，确认人：王涛"],
            ["斯达", "斯达", "1.0.0", "3条产线", "按规范完成 WaferCalibSDK 上位机对接，确认人：王涛"],
        ],
        col_widths_dxa=[2206, 1604, 1504, 1905, 1806],
        center_cols={2},
    )

    add_h1(doc, "七、归档路径")
    build_styled_table(
        doc,
        ["类型", "路径"],
        [
            ["受控规范文件", "\\\\192.168.15.20\\Standard\\Algorithm\\SOP\\晶圆视觉算法标准化库接口封装与上位机集成规范-V1.0-20261214.docx"],
            ["配套示例工程", "https://sc.hyc.com/Technology_center/TECH_Algorithm/algogroup/waferaoi/wafercalibsdk（samples/）"],
            ["版本履历", "规范第 9 章版本变更记录 + 公共盘版本履历表"],
        ],
        col_widths_dxa=[2607, 6418],
    )

    save_docx(doc, os.path.join(OUT_DIR, "三化申请_晶圆视觉算法标准化库接口封装与上位机集成规范_1.0.0_20261214.docx"))


def build_fpga_handover_spec_docx():
    """3. 生成《工业相机在线实时图像校正算法与 FPGA 硬件交接规范 V1.0》。"""
    doc = init_a4_document()
    add_title_block(
        doc,
        "工业相机在线实时图像校正算法与 FPGA 硬件交接规范",
        "V1.0 · 受控技术标准（暗场 / 平场 / LUT / 畸变）",
    )

    build_styled_table(
        doc,
        ["文档属性", "内容"],
        [
            ["文档编号", "STD-ALG-FPGA-001"],
            ["版本号 / 生效日期", "V1.0 / 2026-12-14"],
            ["关联算法与参考实现", "WaferCalibSDK 1.0.0 及 fpga_ref/（wafer_fpga_isp.h / .c / test_fpga_isp_ref.c）"],
            ["面向团队", "视觉算法组、FPGA 逻辑开发团队、相机嵌入式固件团队"],
            ["归档路径", "\\\\192.168.15.20\\Standard\\Algorithm\\SOP\\工业相机在线实时图像校正算法与FPGA硬件交接规范-V1.0-20261214.docx"],
            ["编制 / 部门", "王涛 / 特项组"],
        ],
        col_widths_dxa=[2206, 6819],
    )

    add_h1(doc, "1. 适用范围与关键硬件指标（KPI）")
    add_styled_paragraph(
        doc,
        "本规范用于约束将 WaferCalibSDK 上位机实时图像预处理（暗场、平场、反射率 LUT、几何畸变）下沉至工业相机内部 FPGA 的算法拓扑顺序、定点量化精度、总线协议及软硬件 bit-exact 验收标准。",
    )
    build_styled_table(
        doc,
        ["指标项", "规格要求", "说明"],
        [
            ["支持分辨率", "最大 4096×4096", "兼容 2048×2048、4096×3072 等可变 ROI。"],
            ["像素位宽", "Mono8（兼容 Mono10/12）", "内部数据流建议按 12-bit 位宽对齐。"],
            ["流水吞吐率", "≥ 60 fps @ 4096×4096", "像素时钟 ≥ 200 MHz，对应吞吐 ≥ 200 Mpixels/sec。"],
            ["处理延迟", "行级流水延迟 < 100 μs", "前三项均为 1~2 cycle，仅畸变需缓存约 66 行。"],
            ["硬件精度门限", "暗场/平场/LUT: 0 LSB；畸变: ≤ ±1 LSB", "严格与纯 C99 黄金参考模型逐像素对齐。"],
            ["总线与调试", "AXI4-Stream + AXI4-Lite", "4 个模块均须支持独立 cfg_bypass 旁路直通。"],
        ],
        col_widths_dxa=[1900, 2900, 4225],
    )

    add_h1(doc, "2. 四级串行 ISP 流水线拓扑及顺序依据")
    add_styled_paragraph(
        doc,
        "硬件数据通路必须严格按“CMOS RAW → 1. 暗场扣除 → 2. 平场增益校正 → 3. 反射率 LUT → 4. 几何畸变重采样 → DMA 输出”串行执行，不可颠倒：",
    )
    build_styled_table(
        doc,
        ["级次", "模块", "物理与数学依据"],
        [
            ["第 1 级", "暗场扣除（DSNU）", "热暗电流为加性直流偏置，须最先减去，确保后续处理在纯光电响应信号上进行。"],
            ["第 2 级", "平场校正（PRNU）", "镜头渐晕与像元响应差异为乘性因子，仅在扣除加性直流偏置后才严格成立。"],
            ["第 3 级", "反射率 LUT 映射", "在空间照度均一化后的信号上执行 256 级查表，校准非线性光电响应。"],
            ["第 4 级", "几何畸变校正", "跨行跨列双线性插值必须在辐射度完全均匀的图像上执行，防止渐晕与噪声扩散。"],
        ],
        col_widths_dxa=[1100, 2200, 5725],
        center_cols={0},
    )

    add_h1(doc, "3. 视频流、控制总线与旁路机制")
    add_styled_paragraph(
        doc,
        "数据通道采用 AXI4-Stream（tdata、tvalid、tready、tuser=SOF、tlast=EOL）；参数与使能通道采用 AXI4-Lite 挂载至相机控制总线。每个模块内部实现由 cfg_bypass 控制的 MUX 旁路开关，保证 1 cycle 直通以便分步联调。",
    )

    add_h1(doc, "4. 暗场扣除与平场校正定点化规范")
    build_styled_table(
        doc,
        ["模块", "输入 / 存储", "定点计算逻辑", "硬件延迟"],
        [
            ["暗场扣除", "I_in(8-bit)、DDR 暗场模板 D(8-bit)", "做 9-bit 有符号减法 diff = I_in - D；若 diff < 0 截断为 0，否则取低 8 位。", "1 cycle"],
            ["平场校正", "I_sub(8-bit)、DDR 增益 G(Q2.14, uint16)", "val = (I_sub * G[15:0] + 8192) >> 14；超过 255 饱和截断为 255。", "1~2 cycle"],
        ],
        col_widths_dxa=[1400, 2500, 3925, 1200],
        center_cols={3},
    )

    add_h1(doc, "5. 反射率 LUT 与乒乓换表时序")
    add_styled_paragraph(
        doc,
        "采用片上双口 BRAM（深度 256、位宽 8-bit），将 I_ffc 作为读地址 [7:0] 在 1 个时钟周期内输出 I_lut。为支持产线不停机切换配方，须配置两组 BRAM 构成乒乓（Ping-Pong）结构：上位机写后台表后，仅在下一帧 SOF 帧消隐期切换读表指针，杜绝画面撕裂。",
    )

    add_h1(doc, "6. 几何畸变重采样与行缓存设计")
    build_styled_table(
        doc,
        ["设计要素", "工程规格"],
        [
            ["逆向映射表存储", "由上位机离线使用 Horner 法则将三阶畸变多项式展开为 S7.8 相对偏移（int16_t dx, dy）预存 DDR。"],
            ["片上行缓存深度", "最大纵向畸变约 ±32 行，片上 BRAM 须配置不少于 66 行（如 2 的幂 128 行 Ring Buffer），宽度 4096。"],
            ["四邻域双线性插值", "取整数坐标 (u0, v0) 与 Q0.8 小数权重 (wx, wy)，通过三级定点乘加（+32768 >> 16）输出 8-bit 像素。"],
            ["越界填充保护", "当映射源坐标超出 [0, Width-1] × [0, Height-1] 时，输出强制填 0（纯黑）。"],
        ],
        col_widths_dxa=[2206, 6819],
    )

    add_h1(doc, "7. 离线/在线分工与纯 C99 黄金参考验证")
    add_styled_paragraph(
        doc,
        "所有浮点建表与量化（wafer_fpga_quantize_ffc_gain、wafer_fpga_build_distortion_remap_table）仅在切换配方或上电时由上位机/ARM 离线执行 1 次；FPGA 像素时钟域保持 0 浮点、0 动态堆分配、0 硬件除法。硬件联调须以 fpga_ref/wafer_fpga_isp.c 与 test_fpga_isp_ref.c 生成黄金测试向量，逐像素比对满足：前三级 0 LSB、畸变 ≤ ±1 LSB。",
    )

    add_h1(doc, "8. 交接点检表（CheckList）与版本记录")
    build_styled_table(
        doc,
        ["序号", "核查条目", "交接确认标准"],
        [
            ["1", "流水顺序锁定", "RTL 拓扑严格为 暗场 → 平场 → LUT → 畸变，不可调整顺序。"],
            ["2", "独立 Bypass 功能", "4 个模块均可通过 AXI4-Lite 寄存器独立旁路。"],
            ["3", "平场定点格式", "增益系数按 Q2.14 量化，含 +8192 四舍五入与 255 饱和截断。"],
            ["4", "LUT 乒乓切换", "支持 SOF 帧消隐无撕裂换表。"],
            ["5", "畸变行缓存深度", "Line Buffer 深度满足最大纵向畸变跨度且不溢出。"],
            ["6", "越界保护", "畸变源坐标越界时像素稳定输出 0。"],
            ["7", "DDR 带宽与吞吐", "4096×4096 @ ≥60 fps 无掉帧、无 AXIS 反压死锁。"],
            ["8", "0-LSB 黄金比对", "暗场/平场/LUT 输出与 C99 参考模型逐像素 0 误差。"],
            ["9", "畸变插值精度", "畸变输出与 C99 定点模型误差 ≤ ±1 LSB。"],
            ["10", "测试向量归档", "测试激励、预期输出与仿真比对报告随版本归档。"],
        ],
        col_widths_dxa=[800, 2400, 5825],
        center_cols={0},
    )

    add_h2(doc, "版本变更记录")
    build_styled_table(
        doc,
        ["版本", "日期", "变更类型", "变更内容", "编制人"],
        [["1.0.0", "2026-12-14", "新建", "首次发布《工业相机在线实时图像校正算法与 FPGA 硬件交接规范 V1.0》", "王涛"]],
        col_widths_dxa=[1152, 1344, 1344, 3841, 1344],
        center_cols={0, 1, 2, 4},
    )

    save_docx(doc, os.path.join(OUT_DIR, "工业相机在线实时图像校正算法与FPGA硬件交接规范-V1.0-20261214.docx"))


def build_fpga_spec_application_docx():
    """4. 生成《三化申请_工业相机在线实时图像校正算法与FPGA硬件交接规范_1.0.0_20261214.docx》。"""
    doc = init_a4_document()
    add_title_block(doc, "三化申请", "算法 · 标准化 · 设计标准/规范/流程")

    add_h1(doc, "一、申请信息")
    build_styled_table(
        doc,
        ["字段", "填写内容"],
        [
            ["名称", "工业相机在线实时图像校正算法与 FPGA 硬件交接规范 V1.0"],
            ["领域", "■ 算法\u3000\u3000□ 视觉"],
            ["三化类别", "■ 标准化\u3000\u3000□ 模块化\u3000\u3000□ 智能化"],
            ["内容类别", "设计标准/规范/流程"],
            ["申请类型", "■ 新建\u3000\u3000□ 迭代"],
            ["方向 / 专业", "图像预处理算法硬件化与 FPGA 软硬协同交接"],
            ["适用对象", "工业相机 FPGA 实时校正（暗场/平场/LUT/畸变），最高 4096×4096 @ ≥60 fps"],
            ["版本", "1.0.0（新建）"],
            ["Git 仓库根地址", "不适用（标准化类，受控文件归档于公共盘受控目录）"],
            ["发布地址", "\\\\192.168.15.20\\Standard\\Algorithm\\SOP\\工业相机在线实时图像校正算法与FPGA硬件交接规范-V1.0-20261214.docx"],
            ["维护人 A / B", "王涛 / 待填"],
            ["申请人 / 部门 / 日期", "王涛 / 特项组 / 2026-12-14"],
        ],
        col_widths_dxa=[2206, 6819],
    )

    add_h1(doc, "二、背景")
    build_styled_table(
        doc,
        ["层次", "填写内容"],
        [
            ["现状", "暗场、平场、LUT 与畸变校正原在上位机 CPU 运行（4096×4096 单帧合计约 17.57 ms），向相机 FPGA 团队交接时存在顺序理解偏差、定点数格式不统一及验证无黄金标准等问题。"],
            ["痛点", "若缺少固定流水顺序、Q 格式量化约定与纯 C99 黄金模型，硬件联调返工周期长达 1~2 周，且难以实现 0-LSB 对齐验收。"],
            ["触发点", "配合 WaferCalibSDK 1.0.0 在粤芯、新核芯、斯达项目的实时飞拍升级，将原有零散交接文档整合为受控硬件交接规范。"],
        ],
        col_widths_dxa=[1404, 7621],
    )
    add_styled_paragraph(doc, "", space_after_pt=2.0)
    build_styled_table(
        doc,
        ["指标", "现状（改前）", "目标（改后）", "度量方式"],
        [
            ["上位机预处理 CPU 耗时", "17.57 ms/帧（11.87+5.7 ms）", "下沉相机 FPGA 线速直出（延迟 <100 μs）", "算法下沉架构指标对比"],
            ["软硬交接文档数量", "3 份分散说明，无统一门禁", "1 份受控交接规范 + C99 黄金参考", "受控文件与点检表核查"],
            ["算法等价性验收标准", "人工目视抽检", "前三级 0 LSB、畸变 ≤ ±1 LSB 逐像素比对", "test_fpga_isp_ref.c 输出比对"],
        ],
        col_widths_dxa=[2206, 2206, 2206, 2407],
    )

    add_h1(doc, "三、解决的问题")
    build_styled_table(
        doc,
        ["序号", "问题（含量化）", "对应条款", "预期收益"],
        [
            ["P1", "暗场/平场/LUT/畸变顺序容易混淆导致渐晕噪声在插值中扩散", "条款 2", "锁定四级串行拓扑，保障光度与几何精度"],
            ["P2", "浮点算法无法直接综合，缺少 Q2.14 / S7.8 / Q0.8 量化规范与行缓存推导", "条款 4、5、6", "消除 0 浮点/0 除法转换沟通成本"],
            ["P3", "硬件仿真缺少无 OpenCV 依赖的逐像素比对黄金向量，联调周期长", "条款 7、8", "提供纯 C99 参考模型与 10 项门禁点检表"],
            ["边界", "仅定义算法计算逻辑、定点数格式、总线约定与参考模型接口，不涉及具体 FPGA 型号 RTL 编码与 PCB 设计", "——", "——"],
        ],
        col_widths_dxa=[902, 4212, 2106, 1805],
        center_cols={0},
    )

    add_h1(doc, "四、功能信息")
    add_h2(doc, "4.1 新建：支持的条款")
    build_styled_table(
        doc,
        ["序号", "条款 / 章节", "说明（输入 / 输出 / 约束）"],
        [
            ["1", "关键硬件 KPI 定义", "规定 4096×4096 最大分辨率、≥60 fps、≥200 MHz 时钟及 <100 μs 行级延迟。"],
            ["2", "四级串行流水线顺序", "强制按 暗场 → 平场 → LUT → 畸变 顺序级联并给出物理依据。"],
            ["3", "AXI 总线与 Bypass 机制", "约定 AXI4-Stream 视频流信号、AXI4-Lite 控制及独立旁路开关。"],
            ["4", "暗场扣除定点规范", "规定 9-bit 减法与下溢截断置 0，流水延迟 1 cycle。"],
            ["5", "平场增益 Q2.14 规范", "规定 16-bit Q2.14 增益乘法、+8192 四舍五入右移 14 位及 255 饱和截断。"],
            ["6", "反射率 LUT 乒乓结构", "规定 256×8 双口 BRAM 及帧消隐期（SOF）无撕裂切表时序。"],
            ["7", "畸变偏移表与行缓存", "规定 Horner 展开 S7.8 偏移表、≥66 行片上 Ring Buffer 及越界填 0。"],
            ["8", "四邻域 Q0.8 双线性插值", "定义四邻域像素读取与三级定点乘加（+32768 >> 16）插值公式。"],
            ["9", "纯 C99 黄金参考验证", "基于 fpga_ref/ 代码定义前三级 0 LSB、畸变 ≤ ±1 LSB 验收门限。"],
            ["10", "FPGA 交接点检表", "明确 10 项软硬件交接验收条款及版本控制要求。"],
        ],
        col_widths_dxa=[784, 2354, 5887],
        center_cols={0},
    )

    add_h2(doc, "4.2 迭代：版本信息")
    build_styled_table(
        doc,
        ["版本", "日期", "变更类型", "变更内容", "关联问题单"],
        [["1.0.0", "2026-12-14", "新增能力", "首次发布《工业相机在线实时图像校正算法与 FPGA 硬件交接规范 V1.0》", "——"]],
        col_widths_dxa=[1152, 1344, 1536, 3649, 1344],
        center_cols={0, 1, 2, 4},
    )
    add_styled_paragraph(doc, "兼容性：■ 向下兼容\u3000\u3000□ 需迁移", bold=True, space_before_pt=4.0, space_after_pt=4.0)

    add_h2(doc, "4.3 功能深度")
    build_styled_table(
        doc,
        ["项目", "填写内容"],
        [
            ["适用范围", "适用于晶圆检测相机 FPGA 在线实时预处理开发，涵盖暗场、平场、LUT、畸变四模块及离线量化准备阶段。"],
            ["执行一致性", "算法组按 WaferCalibSDK 配方格式与 fpga_ref/ 提供量化函数，FPGA 团队按规范 8 章点检表完成逐像素验证。"],
            ["验证方式", "已提供零依赖纯 C99 参考源码及单元测试 test_fpga_isp_ref.c（MSVC / GCC 可编），并随 WaferCalibSDK 在粤芯、新核芯、斯达项目开展技术交接。"],
            ["边界与限制", "当前定点数与表深针对 Mono8 输出优化；若扩展 10/12-bit 输出需同步调整 LUT 深度与截断位宽。"],
        ],
        col_widths_dxa=[1604, 7421],
    )

    add_h1(doc, "五、交付物")
    build_styled_table(
        doc,
        ["交付物", "已提交", "位置 / 说明"],
        [
            ["受控规范文件", "■", "工业相机在线实时图像校正算法与FPGA硬件交接规范-V1.0-20261214.docx"],
            ["纯 C99 黄金参考代码", "■", "fpga_ref/wafer_fpga_isp.h、wafer_fpga_isp.c、test_fpga_isp_ref.c（可确认随仓库交付）"],
            ["点检表（CheckList）", "■", "规范第 8 章（10 项硬件交接门禁检查）"],
            ["前置技术参考文档", "■", "docs/FPGA在线校正功能开发需求与交接说明.md 等 3 份基础说明"],
            ["命名规范", "■", "文件名带版本号 V1.0 与生效日期 20261214"],
        ],
        col_widths_dxa=[2607, 1203, 5215],
        center_cols={1},
    )

    add_h1(doc, "六、应用项目")
    build_styled_table(
        doc,
        ["机种 / 项目", "客户", "使用版本", "产线 / 设备", "备注"],
        [
            ["粤芯", "粤芯", "1.0.0", "2条产线", "作为实时图像校正硬件化技术交接依据，确认人：王涛"],
            ["新核芯", "新核芯", "1.0.0", "1条产线", "作为实时图像校正硬件化技术交接依据，确认人：王涛"],
            ["斯达", "斯达", "1.0.0", "3条产线", "作为实时图像校正硬件化技术交接依据，确认人：王涛"],
        ],
        col_widths_dxa=[2206, 1604, 1504, 1905, 1806],
        center_cols={2},
    )

    add_h1(doc, "七、归档路径")
    build_styled_table(
        doc,
        ["类型", "路径"],
        [
            ["受控规范文件", "\\\\192.168.15.20\\Standard\\Algorithm\\SOP\\工业相机在线实时图像校正算法与FPGA硬件交接规范-V1.0-20261214.docx"],
            ["配套黄金参考实现", "https://sc.hyc.com/Technology_center/TECH_Algorithm/algogroup/waferaoi/wafercalibsdk（docs/ 与 fpga_ref/）"],
            ["版本履历", "规范第 8 章版本变更记录 + 公共盘版本履历表"],
        ],
        col_widths_dxa=[2607, 6418],
    )

    save_docx(doc, os.path.join(OUT_DIR, "三化申请_工业相机在线实时图像校正算法与FPGA硬件交接规范_1.0.0_20261214.docx"))


if __name__ == "__main__":
    build_dll_interface_spec_docx()
    build_dll_spec_application_docx()
    build_fpga_handover_spec_docx()
    build_fpga_spec_application_docx()
