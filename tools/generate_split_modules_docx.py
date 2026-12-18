#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
将 WaferCalibSDK 拆分为 4 个业务边界独立、C API 零重叠的标准算法模块，
分别生成对应的三化申请表、版本履历 Word 文档及测试数据副本（共 8 个 DOCX）。
"""

import os
import sys
import shutil

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from sanhua_docx_common import (
    init_a4_document,
    add_title_block,
    add_h1,
    add_h2,
    add_styled_paragraph,
    build_styled_table,
    save_docx,
)


MOD_ROOT = r"D:\Projects\opencvProject\WaferCalibSDK\docs\三化\模块化"
GIT_ROOT = "https://sc.hyc.com/Technology_center/TECH_Algorithm/algogroup/waferaoi/wafercalibsdk"
APPLY_DATE = "2026-12-18"

PROJECTS_ROWS = [
    ["粤芯", "粤芯", "1.0.0", "2条产线", "2026-11 上线，确认人：王涛"],
    ["新核芯", "新核芯", "1.0.0", "1条产线", "2026-11 上线，确认人：王涛"],
    ["斯达", "斯达", "1.0.0", "3条产线", "2026-11 上线，确认人：王涛"],
]


MODULES = [
    {
        "dir_name": "01_WaferImagePreprocess",
        "pkg_name": "WaferImagePreprocess",
        "cn_name": "晶圆光学图像预处理模块",
        "direction": "晶圆光学图像暗场、平场、反射率线性化与流式预处理",
        "target_obj": "16M / 9M Mono8 面阵相机（最高 4096×4096）；1.5X~20X 物镜；8 寸 / 12 寸晶圆；Windows x64",
        "bg_now": "暗场扣除、平场增益与反射率 LUT 查表分散在各机台脚本中串联调用，每次处理需多次申请与遍历 4096×4096 图像缓冲，且多帧标定缺乏统一均值去噪与异常限幅保护。",
        "bg_pain": "分步串联调用内存拷贝开销大，5X 光片图像非均匀度（NU）达 3.98%；单帧 LUT 标定受曝光抖动影响大，易产生死区拟合偏差；FPGA 下沉缺少等价纯 C99 定点参考实现。",
        "bg_trigger": "粤芯、新核芯、斯达晶圆检测产线对高均匀度成像与高速飞拍提出明确要求，需将光度辐射预处理能力独立封装为可复用的标准模块。",
        "metrics": [
            ["预处理内存遍历次数", "分步串行 3 次完整图像遍历", "单次融合遍历（三合一流水线）", "代码与内存带宽分析"],
            ["4096×4096 预处理耗时", "分步串行约 25~35 ms/帧", "11.87 ms/帧（与串行 0 位差异）", "Release 实测计时与像素比对"],
            ["5X 图像非均匀度（NU）", "3.98%（未校正原图）", "1.02%（改善 3.9 倍）", "160 张 5X 实图统计"],
            ["反射率 LUT 拟合优度", "单帧易受散粒噪声波动", "R² = 1.0000（N 帧浮点均值去噪）", "4 阶标片拟合验证"],
        ],
        "problems": [
            ["P1", "三步预处理串行调用反复分配释放缓冲，4096×4096 吞吐受限", "功能清单第 1、4、6 项", "融合单次访存降至 11.87 ms"],
            ["P2", "单帧平场与 LUT 易受暗电流和脏污放大影响，图像非均匀度达 3.98%", "功能清单第 2、3、5 项", "NU 降至 1.02%，R² 达 1.0000"],
            ["P3", "上位机预处理与相机端硬件定点数规则缺少等价参考实现", "功能清单第 7、8 项", "提供纯 C99 0-LSB 对齐参考模型"],
            ["边界", "仅负责图像光度与辐射度校正，不涉及几何畸变重采样、轴标定与晶圆圆心定位", "——", "——"],
        ],
        "features": [
            ["1", "暗场背景模板生成", "输入 N 帧 Mono8 暗场图，支持均值、中值、3-Sigma 剔除生成等尺寸暗场模板"],
            ["2", "平场增益标定", "输入亮场图与可选暗场模板，按中心 1/4 区域归一化输出 32 位浮点增益图，含 max_gain_clamp 防脏污放大"],
            ["3", "实时平场校正", "支持无暗场分支与原地（In-Place）OpenMP 并行校正，避免额外内存申请"],
            ["4", "单帧与多帧反射率 LUT 标定", "基于 5%/50%/75%/90% 标片输入 N 帧图像，32 位浮点平均后做单调 PCHIP 样条与死区拟合"],
            ["5", "反射率 LUT 在线查表与存取", "输入 256 字节 LUT 对 Mono8 图像高速映射（~0.5 ms），支持配方文件保存与加载"],
            ["6", "暗场-平场-LUT 三合一流水线", "单次内存遍历融合扣除、增益与查表三步运算，4096×4096 单帧耗时 11.87 ms"],
            ["7", "32 位浮点 TIFF/BIN 配方互通", "支持直接保存或从上位机传入 32 位浮点增益图指针，实现零损耗配方传递"],
            ["8", "FPGA 定点预处理参考实现", "配套 fpga_ref 纯 C99 实现（Q2.14 增益与 256×8 LUT 查表），支持 0-LSB 等价校验"],
        ],
        "versions": [
            ["0.1.0", "2026-08-03", "新增能力", "实现暗场背景模板合成（均值、中值、3-Sigma 剔除）及文件路径接口", "——"],
            ["0.2.0", "2026-09-07", "新增能力", "新增反射率 LUT 标定、在线查表及配方文件读写接口", "——"],
            ["0.3.0", "2026-10-27", "新增能力", "新增平场标定、原地平场校正及暗场-平场-LUT 三合一极速流水线", "——"],
            ["1.0.0", "2026-11-03", "新增能力", "新增多帧反射率 LUT 均值标定（R²=1.0000），完成 160 张 5X 实图验证并发布 1.0.0", "——"],
        ],
        "depth": [
            ["支持范围", "包含暗场模板生成、平场标定与校正、单/多帧反射率 LUT 标定与应用、三合一融合流水线（对应 11 个 C ABI 导出函数）；不含几何畸变与对位测量。"],
            ["异常处理", "统一返回状态码（0/1/2/3/6/999），入口包裹异常隔离；增益图启用 max_gain_clamp（默认 3.5）限幅，空暗场自动走无暗场分支；缓冲由调用方管理。"],
            ["验证方式", "在 5X 实测集（暗场及 4 阶标片各 32 帧共 160 张 4096×4096 图）与单元测试中验证通过，三合一与串行 16,777,216 像素零差异，已在粤芯、新核芯、斯达上线。"],
            ["边界与限制", "Windows x64（C++17 / OpenCV 4.10.0）；输入须为连续内存 Mono8（Stride == Width），平场增益缓冲为单通道 float32。"],
        ],
        "deliverables": [
            ["源码", "■", "include/wafer_calib/modules/{noise_reduction,flat_field,reflectance_lut}.hpp、src/modules/*.cpp、fpga_ref/"],
            ["算法交付物", "■", "WaferCalibSDK.dll + wafer_calib_c.h（导出 11 个预处理 C API），版本 1.0.0"],
            ["Demo / 示例工程", "■", "samples/sample_noise_reduction.cpp"],
            ["仿真 / 验证报告", "■", "tests/test_reflectance_lut.cpp、160 张 5X 实图预处理验证记录"],
            ["使用说明 / 接口文档", "■", "docs/WaferCalibSDK_C_API调用说明.md（第二、八、十二章）与 FPGA 交接规范"],
            ["Release Note", "■", "WaferImagePreprocess_版本履历_1.0.0.docx"],
            ["效果对比数据", "■", "5X 160 图 NU 对比（3.98%→1.02%）与 4096² 耗时对比（11.87 ms）"],
            ["命名规范", "■", "模块名与发布目录统一为 WaferImagePreprocess，版本三位 1.0.0"],
        ],
        "archive_src": "wafercalibsdk（预处理模块：noise_reduction / flat_field / reflectance_lut）",
        "extra_note": "模块导出 11 个 C ABI：Wafer_CreateDarkFrameTemplate/FromFiles、Wafer_CalibrateReflectanceLut/FromFiles/MultiFrame、Wafer_ApplyLutToImage、Wafer_SaveLutToFile/LoadLutFromFile、Wafer_CalibrateFlatField、Wafer_ApplyFlatFieldCorrection、Wafer_ApplyPreprocessPipeline。",
    },
    {
        "dir_name": "02_WaferDistortionCalib",
        "pkg_name": "WaferDistortionCalib",
        "cn_name": "显微多视野点阵畸变校正模块",
        "direction": "显微物镜点阵光学畸变建模与实时重采样校正",
        "target_obj": "16M / 9M Mono8 面阵相机（最高 4096×4096）；大视场高倍显微物镜；Windows x64",
        "bg_now": "显微物镜存在桶形/枕形光学畸变，大画幅物镜边缘区域单视野难以完整标定；早期在线畸变校正在线逐像素求解三阶逆多项式，计算极慢。",
        "bg_pain": "4096×4096 单帧在线校正耗时达 2.5~4.8 秒，严重阻塞产线飞拍节拍；边缘视场无约束时全像面几何残差难以收敛至亚像素级。",
        "bg_trigger": "粤芯、新核芯、斯达设备需在 >60 fps 飞拍节拍下保证全像面几何精度，需将多视野联合点阵建模与查表重采样能力独立封装发布。",
        "metrics": [
            ["4096×4096 在线校正耗时", "2.5 ~ 4.8 秒/帧（逐像素多项式求解）", "5.7 ms/帧（>175 fps）", "Release 实测计时"],
            ["全像面几何校正残差", "单视野外推边缘残差较大", "5 视野联合 RMS ~0.20 px，重投影差 <0.0001 px", "10×10 物理网格标定验证"],
            ["标定视野拼接诊断能力", "无拼接可视复核", "自动输出 12288×12288 3×3 无损诊断大图", "诊断图输出结果核验"],
        ],
        "problems": [
            ["P1", "4096×4096 在线逐像素解逆多项式耗时 2.5~4.8 秒，无法满足飞拍节拍", "功能清单第 4 项", "预计算逆向网格后降至 5.7 ms"],
            ["P2", "单视野点阵边缘覆盖不足，导致物镜边角畸变拟合发散", "功能清单第 2、3 项", "5 视野联合 RMS 达 ~0.20 px"],
            ["P3", "标定配方缺少跨语言二进制紧凑存储与多视角可视化核查手段", "功能清单第 5、6 项", "支持 .json/.bin 读写及 3×3 诊断大图"],
            ["边界", "仅负责光学几何点阵畸变建模、模板存取与图像重采样，不涉及光度校正与晶圆对位测量", "——", "——"],
        ],
        "features": [
            ["1", "单视野点阵畸变模板标定", "基于单张规则圆点阵 Mono8 图拟合 10 项二维三阶多项式映射模板（224 字节 POD 结构）"],
            ["2", "5 视野平移联合畸变标定", "输入 [中心, 左上, 左下, 右上, 右下] 5 视野图像，自动锁定 101 个锚点并用 Huber 加权最小二乘求解全局模板"],
            ["3", "文件路径方式 5 视野联合标定", "支持直接传入 5 张图像文件路径与物理步长生成全局模板并导出诊断图"],
            ["4", "5.7 ms 实时图像畸变校正", "将多项式模板预计算为逆向坐标网格，配合定点化空间插值（cv::remap）对 4096×4096 单帧 5.7 ms 完成校正"],
            ["5", "3×3 十字物理拓扑诊断大图输出", "5 视野标定自动拼接输出 (3W×3H) BGR 诊断大图，直观复核各视野圆点残差与重叠对齐度"],
            ["6", "双格式模板持久化", "支持 .json（可读）与 .bin（高速紧凑）双格式保存和加载，结构体不含指针可跨语言直接读写"],
        ],
        "versions": [
            ["0.1.0", "2026-08-03", "新增能力", "实现单视野点阵畸变建模、实时校正与模板文件存取接口", "——"],
            ["0.2.0", "2026-08-24", "新增能力", "新增 5 视野平移联合畸变标定（Huber 鲁棒拟合，RMS ~0.20 px）与 3×3 诊断大图", "——"],
            ["1.0.0", "2026-11-03", "功能优化", "重构在线校正引擎为预计算逆向映射表，4096×4096 耗时由 2.5~4.8 秒降至 5.7 ms，发布 1.0.0", "——"],
        ],
        "depth": [
            ["支持范围", "涵盖单视野点阵标定、5 视野联合点阵标定（内存/文件双入口）、模板读写与实时图像重采样校正（对应 6 个 C ABI 导出函数）。"],
            ["异常处理", "入参宽高或格式不匹配返回 WAFER_ERR_FORMAT_MISMATCH (3)，有效圆点不足返回 WAFER_ERR_FEATURE_NOT_FOUND (4) 或 FITTING_FAILED (5)，入口捕获异常不跨 ABI。"],
            ["验证方式", "通过 test_distortion_correction 与 test_multi_view_distortion_correction 验证，5 视野实测 RMS ~0.20 px，4096×4096 在线校正 5.7 ms（重投影差 <0.0001 px），已在粤芯、新核芯、斯达上线。"],
            ["边界与限制", "Windows x64（C++17 / OpenCV 4.10.0）；输入须为连续 Mono8 图像，校正时图像宽高须与模板 image_width / image_height 严格相等。"],
        ],
        "deliverables": [
            ["源码", "■", "include/wafer_calib/modules/distortion_correction.hpp、src/modules/distortion_correction.cpp"],
            ["算法交付物", "■", "WaferCalibSDK.dll + wafer_calib_c.h（导出 6 个畸变标定与校正 C API），版本 1.0.0"],
            ["Demo / 示例工程", "■", "samples/sample_distortion_correction.cpp"],
            ["仿真 / 验证报告", "■", "tests/test_distortion_correction.cpp、tests/test_multi_view_distortion_correction.cpp"],
            ["使用说明 / 接口文档", "■", "docs/WaferCalibSDK_C_API调用说明.md（第五章）与 docs/images/ 实测效果图"],
            ["Release Note", "■", "WaferDistortionCalib_版本履历_1.0.0.docx"],
            ["效果对比数据", "■", "4096×4096 在线校正耗时对比（2.5~4.8 s → 5.7 ms）与 RMS 0.20 px 验证记录"],
            ["命名规范", "■", "模块名与发布目录统一为 WaferDistortionCalib，版本三位 1.0.0"],
        ],
        "archive_src": "wafercalibsdk（畸变校正模块：distortion_correction）",
        "extra_note": "模块导出 6 个 C ABI：Wafer_CreateDotGridDistortionTemplate、Wafer_CreateMultiViewDotGridDistortionTemplate、Wafer_CreateMultiViewDotGridTemplateFromFiles、Wafer_CorrectImageByDotGridTemplate、Wafer_SaveDistortionTemplateToFile、Wafer_LoadDistortionTemplateFromFile。",
    },
    {
        "dir_name": "03_WaferAxisCalibAlign",
        "pkg_name": "WaferAxisCalibAlign",
        "cn_name": "晶圆平台轴像素标定与调平模块",
        "direction": "机台装调阶段的轴像素标定、旋转中心求解与正交调平对齐",
        "target_obj": "16M / 9M Mono8 面阵相机（1024×1024~4096×4096）；1.5X~20X 物镜；XYθ 运动平台；Windows x64",
        "bg_now": "晶圆检测机台装调需完成 9 点轴像素标定、平台旋转中心拟合、水平标定线角度对齐与四十字 Mark 定位。此前 9 点标定硬编码 5X 参数且强制要求 9 张满图，水平线仅支持暗线极性。",
        "bg_pain": "在 20X 高倍下移轴后外围 8 点移出视野导致 9 点标定直接抛错中断；现场出现高亮标定条带（191 DN）与白十字（255 DN）时单极性 Otsu 漏检；不同倍率调参平均耗费 3~5 人日。",
        "bg_trigger": "粤芯、新核芯、斯达多倍率机台调试亟需一套适配 1.5X~20X 全倍率、支持超视野空帧跳过及亮暗双极性测角的标准装调标定模块。",
        "metrics": [
            ["9 点轴像素标定适配倍率", "仅 5X（硬编码核径且强制 9 点满图）", "1.5X~20X 全倍率（支持 20X 单点超视野跳过）", "14 张全倍率实图验证"],
            ["像元当量解算重复性", "高/低倍率误差波动大", "重复性 < 0.0001 μm/px（14/14 通过）", "多倍率实测统计"],
            ["水平标定线角度稳定度", "亮线/宽条带场景报错（Code 4）", "Mark_1~3 互差 ≤ 0.0029°（单图 ~109 ms）", "4096×4096 实图回放"],
            ["双视野大基线对齐耗时", "人工目视分步对调", "单次联合对齐 237.76 ms（含诊断看板）", "双视野实图测试"],
        ],
        "problems": [
            ["P1", "9 点标定硬编码 5X 参数，1.5X~20X 尺度跨度十倍失效且超视野空帧报错", "功能清单第 1、2、3 项", "覆盖 1.5X~20X 全倍率，重复性 <0.0001 μm/px"],
            ["P2", "单极性 Otsu 假设无法识别亮线与宽条带（Mark_1~3 报错），单侧边缘拟合偏倚", "功能清单第 5、6 项", "双极性 + 对称中轴拟合，互差 ≤0.0029°"],
            ["P3", "平台旋转中心与四十字 Mark 在低对比度/不同倍率下需重复适配", "功能清单第 4、7、8 项", "统一 C ABI 封装，装调时间大幅缩短"],
            ["边界", "仅负责相机-运动轴标定与机台装调对准，不涉及光片 4/8 视野外缘圆心与 Notch 定位", "——", "——"],
        ],
        "features": [
            ["1", "9 点网格轴像素全倍率标定", "支持 1~9 张 Mono8 图，采用倍频程形态学金字塔 + 120 射线剖面适应 1.5X~20X，空帧自动跳过"],
            ["2", "单帧标定圆点亚像素检测", "独立暴露 Wafer_DetectAxisCalibMarkerDot，返回亚像素中心、半径、置信度与 8 扇区封闭性"],
            ["3", "变长有效点集仿射共识标定", "基于任意数量有效点位与轴坐标通过 RANSAC 仿射共识求解像元当量与安装倾角"],
            ["4", "像素与机械轴双向坐标互转", "根据标定 JSON 配方实现图像 (u, v) 与机械轴 (X, Y) 亚像素正反双向转换"],
            ["5", "单视野水平标定线双极性测角", "垂直一维自适应高通滤波 + 水平闭运算 + 成对边缘对称中轴拟合，兼容暗线、亮线与宽条带"],
            ["6", "跨双视野大基线水平角对齐", "结合左右两视野标定线与轴跨距解算全局倾角，并可生成 3000×1800 诊断看板图"],
            ["7", "四十字 Mark 对角线交点定位", "自适应各倍率十字 Mark 尺寸，利用投影极值求四象限对角线亚像素几何交点"],
            ["8", "平台旋转中心多角度拟合", "输入多角度旋转 Mark 图像序列（内存/文件双入口），最小二乘拟合旋转中心与半径"],
        ],
        "versions": [
            ["0.1.0", "2026-08-03", "新增能力", "实现四十字 Mark 定位与基础水平标定线角度检测", "——"],
            ["0.2.0", "2026-09-07", "新增能力", "新增多角度平台旋转中心拟合（内存与文件路径双接口）", "——"],
            ["0.3.0", "2026-09-14", "新增能力", "新增 9 点轴像素标定与正反坐标转换，升级多尺度 DoG 与动态阈值", "——"],
            ["0.4.0", "2026-11-09", "功能优化", "重构水平线双极性高通与伴随边缘对称中轴拟合，新增双视野大基线测角", "——"],
            ["1.0.0", "2026-11-20", "功能优化", "重构 9 点标定适配 1.5X~20X 全倍率与 20X 空视野跳过，新增 2 个导出接口，发布 1.0.0", "——"],
        ],
        "depth": [
            ["支持范围", "覆盖 9 点/变长点集轴像素标定、单点圆心检测、像素/轴坐标互转、平台旋转中心、单/双视野水平线测角及四十字 Mark 定位（对应 10 个 C ABI 导出函数）。"],
            ["异常处理", "9 点标定在 20X 移轴出界时安全跳过空视野而不崩溃；8 扇区封闭性拦截残缺噪点；全部入口捕获异常并返回统一错误码，输出指针失败置 NaN。"],
            ["验证方式", "14 张 1.5X~20X 轴标定实图（含 20X 单点可见工况）100% 通过；4096² Mark_1~3 实图互差 ≤0.0029°；test_mark_center、test_line_angle、test_two_view_line_angle、test_platform_rotation_center 全部通过；已在粤芯、新核芯、斯达上线。"],
            ["边界与限制", "Windows x64（C++17 / OpenCV 4.10.0）；输入须为连续 Mono8 图像；轴坐标互转需依赖已生成的标定 JSON 配方。"],
        ],
        "deliverables": [
            ["源码", "■", "include/wafer_calib/modules/{axis_pixel_calibration,rotation_center,line_angle,mark_center}.hpp 及对应 .cpp"],
            ["算法交付物", "■", "WaferCalibSDK.dll + wafer_calib_c.h（导出 10 个标定对齐 C API），版本 1.0.0"],
            ["Demo / 示例工程", "■", "samples/sample_mark_center.cpp、samples/sample_line_angle.cpp"],
            ["仿真 / 验证报告", "■", "tests/test_axis_pixel_calibration*、test_line_angle、test_two_view_line_angle、test_mark_center、test_platform_rotation_center"],
            ["使用说明 / 接口文档", "■", "docs/WaferCalibSDK_C_API调用说明.md（第三、四、七、九章）"],
            ["Release Note", "■", "WaferAxisCalibAlign_版本履历_1.0.0.docx"],
            ["效果对比数据", "■", "14 张全倍率 9 点实测（重复性 <0.0001 μm/px）及 Mark_1~3 实测记录"],
            ["命名规范", "■", "模块名与发布目录统一为 WaferAxisCalibAlign，版本三位 1.0.0"],
        ],
        "archive_src": "wafercalibsdk（轴标定与调平模块：axis_pixel_calibration / rotation_center / line_angle / mark_center）",
        "extra_note": "模块导出 10 个 C ABI：Wafer_CalibrateAxisPixelGrid、Wafer_TransformPixelToAxis、Wafer_TransformAxisToPixel、Wafer_DetectAxisCalibMarkerDot、Wafer_CalibrateAxisPixelPoints、Wafer_CalculatePlatformRotationCenter/FromFiles、Wafer_FindHorizontalLineAngle、Wafer_FindTwoViewHorizontalLineAngle、Wafer_FindFourCrossMarkCenter。",
    },
    {
        "dir_name": "04_WaferEdgeNotchLocate",
        "pkg_name": "WaferEdgeNotchLocate",
        "cn_name": "跨倍率多视野晶圆圆心与 Notch 定位模块",
        "direction": "无特征光片及多工况晶圆的圆心与 Notch 角度高精对位",
        "target_obj": "16M / 9M Mono8 面阵相机（≥512×256）；1.5X~5X 物镜；8 寸 / 12 寸光片、图形片、去边环片及厚片；Windows x64",
        "bg_now": "光片晶圆表面无 Die/Mark，原系统依靠单一视野 Notch 灰度模板匹配确定位置；局部视野圆心偏差计算原采用固定小核 DoG(9,65) 与极高分位数阈值，易受内侧暗腐斑咬边。",
        "bg_pain": "单 Notch 仅占外缘不足 1%，倍率切换（1.5X/2.5X/5X）、反光底座、去边环双圆弧及 94% 过曝工况下匹配频发漂移或死锁，人工补调每次 3~5 分钟；4096² 单视野圆心偏置原耗时 213 ms。",
        "bg_trigger": "粤芯、新核芯、斯达光片及复杂表面晶圆产线要求在跨倍率多工况下实现圆心误差 ≤0.05 mm、3σ ≤0.02 mm、Notch 误差 ≤0.1° 的稳定自动对位。",
        "metrics": [
            ["跨倍率八视野定位精度与耗时", "单 Notch 模板匹配漂移，人工复调 3~5 分钟", "11 组实图 100% 通过（~320 ms）；30 组复测圆心 3σ ≤0.0044 mm，Notch 误差 ≤0.0102°", "11 组产线集 + 60 组复测数据表"],
            ["94% 过曝与去边环工况", "梯度消失死锁或误抓内圆弧", "极坐标梯度积分 + 共圆共识 + Polar-DP，RMS 5~20 μm", "EdgeImage-11.19 及 EdgeImage_8 实测"],
            ["4096×4096 圆心偏置耗时与抗咬边", "213 ms/帧，内侧暗腐斑引起偏心", "68 ms/帧（提速 3.13 倍），180 射线切向平滑消除咬边", "111 张实图 + 20X 暗斑图验证"],
        ],
        "problems": [
            ["P1", "单 Notch 模板在倍率切换、反光台、去边环与过曝工况下失准死锁，人工补调 3~5 分钟", "功能清单第 1、2、3 项", "11 组实图通过率 100%，单次约 320 ms"],
            ["P2", "单视野圆心偏置固定 DoG 与分位数易被高光劫持、被暗斑咬边且耗时 213 ms", "功能清单第 4、5、6 项", "68 ms 完成且 15 类极端工况 100% 检出"],
            ["边界", "仅负责晶圆边缘圆心与 Notch 角度几何定位，不涉及光度预处理、点阵畸变与轴像素标定", "——", "——"],
        ],
        "features": [
            ["1", "四视野晶圆外缘圆心拟合", "输入 4 个对角象限 Mono8 图像与轴坐标，输出 40 字节结构体（圆心 X/Y、半径、RMS/Max 残差）"],
            ["2", "八视野外缘圆心与 Notch 角度定位", "结合 4 角点 + 4 主轴图像，通过极坐标重采样与 7+1 共圆共识输出 48 字节结果（含 Notch 角度）"],
            ["3", "Notch 8 层截面与 Polar-DP 测角", "在 0.3~1.0 mm 径向深度取 8 层等深交点中值并结合粗糙度滤波，重复性优于 ±0.002°"],
            ["4", "过曝/反光/去边环自适应提取", "兼容 94% 饱和过曝、65~75 DN 反光台、暗场窄脉冲亮线及去边环内外双圆弧分离"],
            ["5", "单视野圆心与图像中心偏置计算", "二进高斯金字塔 + 180 射线切向平滑 + Taubin/Gauss-Newton 正交拟合，抗暗斑咬边（4096² 耗时 68 ms）"],
            ["6", "谐波防伪与缺失保底保护", "通过 e2/e4 傅里叶谐波与 8 扇区覆盖拦截伪圆；缺失 Notch 时仍保底输出圆心（角度置 NaN）"],
        ],
        "versions": [
            ["0.1.0", "2026-08-24", "新增能力", "实现单视野圆中心与图像中心偏置计算（2048² 耗时 ~32 ms，半径标准差 <0.07 px）", "——"],
            ["0.2.0", "2026-10-12", "新增能力", "新增四视野与八视野晶圆外缘圆心及 Notch 角度联合拟合导出接口", "——"],
            ["0.3.0", "2026-10-20", "功能优化", "增加 0.3~1.0 mm 8 层等深截面中值测角与缺口自动剔除，Notch 重复性达 ±0.001°", "——"],
            ["0.4.0", "2026-11-05", "功能优化", "引入倒角暗谷状态机与 2D 连续圆弧链聚类，适配反光台、去边环双圆弧与暗场窄亮线", "——"],
            ["1.0.0", "2026-11-20", "功能优化", "8 视野极坐标梯度过曝重构（~320 ms）与圆心偏置抗暗斑提速至 68 ms，发布 1.0.0", "——"],
        ],
        "depth": [
            ["支持范围", "包含 4 视野外缘圆拟合、8 视野联合圆拟合与 Notch 角度定位、单视野圆心偏置定位（对应 3 个 C ABI 导出函数）。"],
            ["异常处理", "入参非法、视野次序错误或特征不足返回明确错误码，结果字段全置 NaN；无缺口或 Notch 不可辨时仍保底输出高精度圆心，仅 notch_angle_deg 置 NaN。"],
            ["验证方式", "包含 EdgeImage-11.19 在内的全部 11 组产线数据集 100% 通过，1.5X/2.5X 各 30 组复测圆心 3σ ≤0.0044 mm（指标 ≤0.02 mm），圆心偏置 111 张实图与 15 类极端工况 100% 通过，已在粤芯、新核芯、斯达上线。"],
            ["边界与限制", "Windows x64（C++17 / OpenCV 4.10.0）；4/8 视野要求连续 Mono8 图宽 ≥512、高 ≥256，按规定象限/轴向序传入且采图过程平台旋转角 θ 固定。"],
        ],
        "deliverables": [
            ["源码", "■", "include/wafer_calib/modules/circle_center_offset.hpp、src/c_api/four_view_edge_circle.cpp、src/modules/circle_center_offset.cpp"],
            ["算法交付物", "■", "WaferCalibSDK.dll + wafer_calib_c.h（导出 3 个圆心与 Notch 定位 C API），版本 1.0.0"],
            ["Demo / 示例工程", "■", "samples/FourViewEdgeCircleSample.cs、EightViewEdgeCircleSample.cs、sample_circle_center_offset.cpp"],
            ["仿真 / 验证报告", "■", "tests/verify_all_eight_view_datasets.py、test_eight_view_edge_circle.py、test_circle_center_offset_all.py"],
            ["使用说明 / 接口文档", "■", "docs/WaferCalibSDK_C_API调用说明.md（第六、十、十一章）与八视野/四视野接口说明"],
            ["Release Note", "■", "WaferEdgeNotchLocate_版本履历_1.0.0.docx"],
            ["效果对比数据", "■", "跨倍率八视野光片晶圆圆心与Notch角度定位_30组连续复测验收数据.xlsx（及 .csv）"],
            ["命名规范", "■", "模块名与发布目录统一为 WaferEdgeNotchLocate，版本三位 1.0.0"],
        ],
        "archive_src": "wafercalibsdk（晶圆边缘与 Notch 定位模块：four_view_edge_circle / circle_center_offset）",
        "extra_note": "模块导出 3 个 C ABI：Wafer_FindFourViewEdgeCircle、Wafer_FindEightViewEdgeCircle、Wafer_FindCircleCenterOffset。",
    },
]


def build_module_application_docx(mod):
    """生成单个拆分模块的三化申请 DOCX。"""
    doc = init_a4_document()
    add_title_block(doc, "三化申请", "算法 · 模块化 · 通用算法算子/组件库")

    add_h1(doc, "一、申请信息")
    build_styled_table(
        doc,
        ["字段", "填写内容"],
        [
            ["名称", f"{mod['pkg_name']}（{mod['cn_name']}）"],
            ["领域", "■ 算法\u3000\u3000□ 视觉"],
            ["三化类别", "□ 标准化\u3000\u3000■ 模块化\u3000\u3000□ 智能化"],
            ["内容类别", "通用算法算子/组件库"],
            ["申请类型", "■ 新建\u3000\u3000□ 迭代"],
            ["方向 / 专业", mod["direction"]],
            ["适用对象", mod["target_obj"]],
            ["版本", "1.0.0"],
            ["Git 仓库根地址", GIT_ROOT],
            ["发布地址", "--"],
            ["维护人 A / B", "王涛"],
            ["申请人 / 部门 / 日期", f"王涛 / 特项组 / {APPLY_DATE}"],
        ],
        col_widths_dxa=[2206, 6819],
    )

    add_h1(doc, "二、背景")
    build_styled_table(
        doc,
        ["层次", "填写内容"],
        [
            ["现状", mod["bg_now"]],
            ["痛点", mod["bg_pain"]],
            ["触发点", mod["bg_trigger"]],
        ],
        col_widths_dxa=[1404, 7621],
    )
    add_styled_paragraph(doc, "", space_before_pt=2.0, space_after_pt=2.0)
    build_styled_table(
        doc,
        ["指标", "现状（改前）", "目标（改后）", "度量方式"],
        mod["metrics"],
        col_widths_dxa=[2206, 2206, 2206, 2407],
    )

    add_h1(doc, "三、解决的问题")
    build_styled_table(
        doc,
        ["序号", "问题（含量化）", "对应能力项", "预期收益"],
        mod["problems"],
        col_widths_dxa=[902, 4212, 2106, 1805],
        center_cols={0},
    )

    add_h1(doc, "四、功能信息")
    add_h2(doc, "4.1 新建：支持的功能")
    build_styled_table(
        doc,
        ["序号", "功能", "说明（输入 / 输出 / 约束）"],
        mod["features"],
        col_widths_dxa=[784, 2354, 5887],
        center_cols={0},
    )

    add_h2(doc, "4.2 迭代：版本信息")
    build_styled_table(
        doc,
        ["版本", "日期", "变更类型", "变更内容", "关联问题单"],
        mod["versions"],
        col_widths_dxa=[1152, 1344, 1536, 3649, 1344],
        center_cols={0, 1, 2, 4},
    )
    add_styled_paragraph(
        doc,
        "兼容性：■ 向下兼容\u3000\u3000□ 需迁移",
        bold=True,
        space_before_pt=4.0,
        space_after_pt=4.0,
    )

    add_h2(doc, "4.3 功能深度")
    build_styled_table(
        doc,
        ["项目", "填写内容"],
        mod["depth"],
        col_widths_dxa=[1604, 7421],
    )

    add_h1(doc, "五、交付物")
    build_styled_table(
        doc,
        ["交付物", "已提交", "位置 / 说明"],
        mod["deliverables"],
        col_widths_dxa=[2607, 1203, 5215],
        center_cols={1},
    )

    add_h1(doc, "六、应用项目")
    build_styled_table(
        doc,
        ["机种 / 项目", "客户", "使用版本", "产线 / 设备", "备注"],
        PROJECTS_ROWS,
        col_widths_dxa=[2206, 1604, 1504, 1905, 1806],
        center_cols={2},
    )

    add_h1(doc, "七、归档路径")
    build_styled_table(
        doc,
        ["类型", "路径"],
        [
            ["代码（Git 仓库根）", GIT_ROOT],
            ["Demo", "见附件"],
            ["算法发布包", "见附件"],
            ["文档", "见附件"],
            ["版本履历", f"见附件（{mod['pkg_name']}_版本履历_1.0.0.docx）"],
        ],
        col_widths_dxa=[2607, 6418],
    )

    out_path = os.path.join(
        MOD_ROOT,
        mod["dir_name"],
        f"三化申请_{mod['pkg_name']}_1.0.0_{APPLY_DATE.replace('-', '')}.docx",
    )
    save_docx(doc, out_path)


def build_module_version_history_docx(mod):
    """生成单个拆分模块的版本履历 DOCX（与申请表 4.2 逐字对齐）。"""
    doc = init_a4_document()
    add_title_block(
        doc,
        f"{mod['pkg_name']} 版本履历",
        f"{mod['cn_name']} · V1.0.0",
    )

    add_h1(doc, "一、基本信息")
    build_styled_table(
        doc,
        ["项目", "内容"],
        [
            ["模块名称", f"{mod['pkg_name']}（{mod['cn_name']}）"],
            ["当前正式版本", "1.0.0"],
            ["Git 仓库根地址", GIT_ROOT],
            ["所属工程", mod["archive_src"]],
            ["运行平台与依赖", "Windows x64 / C++17 / OpenCV 4.10.0"],
            ["维护人 / 部门", "王涛 / 特项组"],
            ["更新日期", APPLY_DATE],
        ],
        col_widths_dxa=[2206, 6819],
    )

    add_h1(doc, "二、版本总览")
    overview_rows = [
        [v[0], v[1], v[2], v[3], "——" if v[0] == "0.1.0" else "向下兼容", v[4]]
        for v in mod["versions"]
    ]
    build_styled_table(
        doc,
        ["版本", "日期", "变更类型", "变更内容", "兼容性", "关联问题单"],
        overview_rows,
        col_widths_dxa=[950, 1250, 1150, 3675, 1000, 1000],
        center_cols={0, 1, 2, 4, 5},
    )

    add_h1(doc, "三、版本说明与接口范围")
    build_styled_table(
        doc,
        ["项目", "说明"],
        [
            ["导出接口清单", mod["extra_note"]],
            ["版本规则", "采用 MAJOR.MINOR.PATCH 三位版本号；0.x.x 为内部迭代版本，1.0.0 为正式发布基线，C ABI 保持向下兼容。"],
            ["应用项目验证", "已在粤芯（2条产线）、新核芯（1条产线）、斯达（3条产线）上线验证。"],
        ],
        col_widths_dxa=[2000, 7025],
    )

    out_path = os.path.join(
        MOD_ROOT,
        mod["dir_name"],
        f"{mod['pkg_name']}_版本履历_1.0.0.docx",
    )
    save_docx(doc, out_path)


def copy_acceptance_xlsx_for_mod4():
    """将八视野 30 组复测验收数据复制一份放入第 4 模块目录。"""
    src = os.path.join(
        MOD_ROOT,
        "测试记录与数据",
        "谷神星项目 - 跨倍率八视野光片晶圆圆心与Notch角度定位 30组连续复测验收数据.xlsx",
    )
    dst = os.path.join(
        MOD_ROOT,
        "04_WaferEdgeNotchLocate",
        "跨倍率八视野光片晶圆圆心与Notch角度定位_30组连续复测验收数据.xlsx",
    )
    if os.path.isfile(src):
        os.makedirs(os.path.dirname(dst), exist_ok=True)
        shutil.copy2(src, dst)
        print(f"已复制验收数据表：{dst}")


def main():
    for mod in MODULES:
        build_module_application_docx(mod)
        build_module_version_history_docx(mod)
    copy_acceptance_xlsx_for_mod4()


if __name__ == "__main__":
    main()
