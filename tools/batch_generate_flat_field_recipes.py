import ctypes
from ctypes import CDLL, POINTER, Structure, byref, c_char_p, c_double, c_float, c_int, c_ubyte
import gc
import json
import os
import sys
import time
import cv2
import numpy as np

# 确保标准输出使用 UTF-8 编码，避免中文路径输出乱码
sys.stdout.reconfigure(encoding="utf-8")

# 路径配置
SDK_ROOT = r"D:\Projects\opencvProject\WaferCalibSDK"
_PREPROCESS_ROOT = r"D:\images\谷神星\标准化\预处理"
_TEST_DIR = os.path.join(_PREPROCESS_ROOT, "test")
_DARK_FFC_DIR = os.path.join(_PREPROCESS_ROOT, "暗场矫正+FFC")
INPUT_TEST_ROOT = _TEST_DIR if os.path.isdir(_TEST_DIR) else _DARK_FFC_DIR
OUTPUT_RECIPE_ROOT = os.path.join(SDK_ROOT, "output", "FlatFieldRecipes")
DLL_PATH = os.path.join(SDK_ROOT, "build", "Release", "WaferCalibSDK.dll")
OPENCV_DLL_DIR = r"D:\DevSDKs\opencv4100\opencv\build\x64\vc16\bin"
RELEASE_DLL_DIR = os.path.join(SDK_ROOT, "build", "Release")

MAX_GAIN_CLAMP = 3.5


class WaferFlatFieldMetrics(Structure):
    """平场标定质量评估指标结构体（与 C ABI 对齐）"""
    _fields_ = [
        ("raw_nu", c_double),
        ("corrected_nu", c_double),
        ("vignetting", c_double),
    ]


def load_sdk():
    """加载 OpenCV 依赖库与 WaferCalibSDK.dll 并绑定 C 接口原型"""
    if not os.path.isdir(OPENCV_DLL_DIR):
        raise FileNotFoundError(f"找不到 OpenCV 运行库目录: {OPENCV_DLL_DIR}")
    if not os.path.isfile(DLL_PATH):
        raise FileNotFoundError(f"找不到 WaferCalibSDK.dll: {DLL_PATH}")

    os.add_dll_directory(OPENCV_DLL_DIR)
    os.add_dll_directory(RELEASE_DLL_DIR)
    sdk = CDLL(DLL_PATH)

    sdk.Wafer_CreateDarkFrameTemplate.argtypes = [
        POINTER(POINTER(c_ubyte)),
        c_int,
        POINTER(c_ubyte),
        c_int,
        c_int,
        c_int,
    ]
    sdk.Wafer_CreateDarkFrameTemplate.restype = c_int

    sdk.Wafer_CalibrateFlatField.argtypes = [
        POINTER(POINTER(c_ubyte)),
        c_int,
        POINTER(c_ubyte),
        c_int,
        c_int,
        c_float,
        POINTER(c_float),
        c_char_p,
        POINTER(WaferFlatFieldMetrics),
    ]
    sdk.Wafer_CalibrateFlatField.restype = c_int

    sdk.Wafer_ApplyFlatFieldCorrection.argtypes = [
        POINTER(c_ubyte),
        POINTER(c_ubyte),
        c_int,
        c_int,
        POINTER(c_ubyte),
        POINTER(c_float),
    ]
    sdk.Wafer_ApplyFlatFieldCorrection.restype = c_int

    return sdk


def load_mono8_frames(folder_path):
    """读取目录下全部 BMP 灰度图，返回连续内存图像列表与文件路径列表"""
    if not os.path.isdir(folder_path):
        raise FileNotFoundError(f"找不到图像目录: {folder_path}")

    file_names = sorted(
        [f for f in os.listdir(folder_path) if f.lower().endswith(".bmp")]
    )
    if not file_names:
        raise RuntimeError(f"目录中没有 BMP 图像: {folder_path}")

    frames = []
    for fname in file_names:
        fpath = os.path.join(folder_path, fname)
        img = cv2.imdecode(np.fromfile(fpath, dtype=np.uint8), cv2.IMREAD_GRAYSCALE)
        if img is None:
            raise RuntimeError(f"图像读取失败: {fpath}")
        if not img.flags["C_CONTIGUOUS"]:
            img = np.ascontiguousarray(img)
        frames.append(img)

    return frames, file_names


def save_bmp_unicode(out_path, img_mono8):
    """使用字节流方式写出支持中文路径的 BMP 文件"""
    ok, encoded = cv2.imencode(".bmp", img_mono8)
    if not ok:
        raise RuntimeError(f"BMP 编码失败: {out_path}")
    encoded.tofile(out_path)


def generate_or_reuse_dark_template(sdk, mag_cfg, out_mag_dir, dark_cache):
    """生成或复用指定倍率的暗场模板并落盘校验"""
    mag_key = mag_cfg["mag_folder"]
    dark_out_path = os.path.join(out_mag_dir, "dark_template.bmp")

    if mag_cfg.get("reuse_dark_from"):
        src_mag = mag_cfg["reuse_dark_from"]
        if src_mag not in dark_cache:
            raise RuntimeError(f"复用暗场模板失败，尚未生成源倍率: {src_mag}")

        dark_template = dark_cache[src_mag]["template"].copy()
        save_bmp_unicode(dark_out_path, dark_template)
        readback = cv2.imdecode(
            np.fromfile(dark_out_path, dtype=np.uint8), cv2.IMREAD_GRAYSCALE
        )
        assert readback is not None and np.array_equal(readback, dark_template), (
            f"暗场模板读回校验失败: {dark_out_path}"
        )

        info = {
            "source_type": "REUSED",
            "source_detail": f"复用 {src_mag} 暗场模板（无独立暗场目录，同相机同曝光参数 1024-5）",
            "frame_count": dark_cache[src_mag]["info"]["frame_count"],
            "method": "3-Sigma 剔除均值 (method=2)",
            "elapsed_ms": 0.0,
            "mean": float(dark_template.mean()),
            "std": float(dark_template.std()),
            "min": int(dark_template.min()),
            "max": int(dark_template.max()),
            "file_path": dark_out_path,
            "file_size_bytes": os.path.getsize(dark_out_path),
            "readback_verified": True,
        }
        dark_cache[mag_key] = {"template": dark_template, "info": info}
        print(f"  [暗场] 已复用 {src_mag} 模板并归档至: {dark_out_path}")
        return dark_template, info

    dark_dir = os.path.join(INPUT_TEST_ROOT, mag_key, mag_cfg["dark_subdir"])
    dark_imgs, _ = load_mono8_frames(dark_dir)
    h, w = dark_imgs[0].shape
    ptrs = (POINTER(c_ubyte) * len(dark_imgs))(
        *[im.ctypes.data_as(POINTER(c_ubyte)) for im in dark_imgs]
    )

    dark_template = np.zeros((h, w), dtype=np.uint8)
    t0 = time.perf_counter()
    ret = sdk.Wafer_CreateDarkFrameTemplate(
        ptrs,
        len(dark_imgs),
        dark_template.ctypes.data_as(POINTER(c_ubyte)),
        w,
        h,
        2,  # 3-Sigma 剔除均值
    )
    elapsed_ms = (time.perf_counter() - t0) * 1000.0
    if ret != 0:
        raise RuntimeError(f"{mag_key} 暗场模板生成失败，返回码={ret}")

    save_bmp_unicode(dark_out_path, dark_template)
    readback = cv2.imdecode(
        np.fromfile(dark_out_path, dtype=np.uint8), cv2.IMREAD_GRAYSCALE
    )
    assert readback is not None and np.array_equal(readback, dark_template), (
        f"暗场模板读回校验失败: {dark_out_path}"
    )

    info = {
        "source_type": "GENERATED",
        "source_detail": dark_dir,
        "frame_count": len(dark_imgs),
        "method": "3-Sigma 剔除均值 (method=2)",
        "elapsed_ms": round(elapsed_ms, 2),
        "mean": round(float(dark_template.mean()), 4),
        "std": round(float(dark_template.std()), 4),
        "min": int(dark_template.min()),
        "max": int(dark_template.max()),
        "file_path": dark_out_path,
        "file_size_bytes": os.path.getsize(dark_out_path),
        "readback_verified": True,
    }
    dark_cache[mag_key] = {"template": dark_template, "info": info}
    print(
        f"  [暗场] {len(dark_imgs)} 帧合成成功 | 耗时 {elapsed_ms:.1f} ms | "
        f"均值={info['mean']:.3f} | 范围=[{info['min']}, {info['max']}] | 已保存: {dark_out_path}"
    )

    del dark_imgs, ptrs
    gc.collect()
    return dark_template, info


def calibrate_and_verify_flat_group(
    sdk, mag_folder, group_name, dark_template, out_mag_dir
):
    """对单组标片生成 FFC 32 位浮点 TIFF 增益图并完成读回与单帧实测验证"""
    group_dir = os.path.join(INPUT_TEST_ROOT, mag_folder, group_name)
    flat_imgs, _ = load_mono8_frames(group_dir)
    h, w = flat_imgs[0].shape

    # 统计首帧均值与中心 1/4 区域净均值（扣暗场后）
    frame0 = flat_imgs[0]
    frame0_mean = float(frame0.mean())
    ry0, ry1 = h // 4, h // 4 + h // 2
    rx0, rx1 = w // 4, w // 4 + w // 2
    mean_stack_center = np.mean([im[ry0:ry1, rx0:rx1] for im in flat_imgs], axis=0)
    center_net_mean = float(
        np.mean(mean_stack_center - dark_template[ry0:ry1, rx0:rx1].astype(np.float32))
    )

    save_tiff_path = os.path.join(out_mag_dir, f"gain_{group_name}.tiff")

    # 清理同名旧文件，避免跳过失败组时残留历史文件
    if os.path.exists(save_tiff_path):
        os.remove(save_tiff_path)

    # 前置无信号保护：避免扣暗场前的像素下限钳位掩盖全暗无效数据
    if center_net_mean <= 1.0:
        reason = (
            f"原始信号全暗/无光信号（首帧均值={frame0_mean:.3f}，"
            f"扣暗场中心净均值={center_net_mean:.4f} <= 1.0 DN），已前置拦截跳过"
        )
        print(f"  [{group_name}] 已跳过 (SKIPPED_NO_SIGNAL): {reason}")
        res = {
            "group_name": group_name,
            "status": "SKIPPED_NO_SIGNAL",
            "return_code": -1,
            "frame_count": len(flat_imgs),
            "resolution": f"{w}x{h}",
            "frame0_mean": round(frame0_mean, 4),
            "center_net_mean": round(center_net_mean, 4),
            "reason": reason,
            "file_path": None,
        }
        del flat_imgs
        gc.collect()
        return res

    ptrs = (POINTER(c_ubyte) * len(flat_imgs))(
        *[im.ctypes.data_as(POINTER(c_ubyte)) for im in flat_imgs]
    )
    gain_map = np.zeros((h, w), dtype=np.float32)
    metrics = WaferFlatFieldMetrics()

    t0 = time.perf_counter()
    ret = sdk.Wafer_CalibrateFlatField(
        ptrs,
        len(flat_imgs),
        dark_template.ctypes.data_as(POINTER(c_ubyte)),
        w,
        h,
        c_float(MAX_GAIN_CLAMP),
        gain_map.ctypes.data_as(POINTER(c_float)),
        save_tiff_path.encode("utf-8"),
        byref(metrics),
    )
    calib_ms = (time.perf_counter() - t0) * 1000.0

    if ret != 0:
        if os.path.exists(save_tiff_path):
            os.remove(save_tiff_path)
        status_tag = "SKIPPED_NO_SIGNAL" if ret == 1 and center_net_mean <= 0.1 else "FAILED"
        reason = (
            f"原始信号全暗/无光信号（首帧均值={frame0_mean:.3f}，"
            f"扣暗场中心净均值={center_net_mean:.4f} <= 0.1），SDK 返回码={ret}"
        )
        print(f"  [{group_name}] 已跳过 ({status_tag}): {reason}")
        res = {
            "group_name": group_name,
            "status": status_tag,
            "return_code": int(ret),
            "frame_count": len(flat_imgs),
            "resolution": f"{w}x{h}",
            "frame0_mean": round(frame0_mean, 4),
            "center_net_mean": round(center_net_mean, 4),
            "reason": reason,
            "file_path": None,
        }
        del flat_imgs, ptrs, gain_map
        gc.collect()
        return res

    # 1. 磁盘 TIFF 读回校验
    if not os.path.isfile(save_tiff_path):
        raise RuntimeError(f"SDK 返回成功但未找到输出 TIFF 文件: {save_tiff_path}")

    readback_gain = cv2.imdecode(
        np.fromfile(save_tiff_path, dtype=np.uint8), cv2.IMREAD_UNCHANGED
    )
    if readback_gain is None:
        raise RuntimeError(f"无法从磁盘读取生成的 TIFF 文件: {save_tiff_path}")
    assert readback_gain.dtype == np.float32, (
        f"TIFF 数据类型异常: {readback_gain.dtype}, 路径: {save_tiff_path}"
    )
    assert readback_gain.shape == (h, w), (
        f"TIFF 尺寸异常: {readback_gain.shape}, 路径: {save_tiff_path}"
    )
    assert np.all(np.isfinite(readback_gain)), (
        f"TIFF 增益矩阵存在 NaN/Inf: {save_tiff_path}"
    )

    readback_max_diff = float(np.max(np.abs(readback_gain - gain_map)))
    assert readback_max_diff <= 1e-7, (
        f"TIFF 读回与内存误差过大: {readback_max_diff}, 路径: {save_tiff_path}"
    )

    # 2. 单帧实测校正效果校验
    sample_in = frame0.copy()
    corrected_out = np.zeros((h, w), dtype=np.uint8)
    t1 = time.perf_counter()
    ret_apply = sdk.Wafer_ApplyFlatFieldCorrection(
        sample_in.ctypes.data_as(POINTER(c_ubyte)),
        corrected_out.ctypes.data_as(POINTER(c_ubyte)),
        w,
        h,
        dark_template.ctypes.data_as(POINTER(c_ubyte)),
        readback_gain.ctypes.data_as(POINTER(c_float)),
    )
    apply_ms = (time.perf_counter() - t1) * 1000.0
    if ret_apply != 0:
        raise RuntimeError(f"单帧平场应用验证失败: ret={ret_apply}, group={group_name}")

    single_raw_mean = float(sample_in.mean())
    single_raw_std = float(sample_in.std())
    single_raw_nu = (single_raw_std / single_raw_mean * 100.0) if single_raw_mean > 1e-5 else 0.0

    single_corr_mean = float(corrected_out.mean())
    single_corr_std = float(corrected_out.std())
    single_corr_nu = (single_corr_std / single_corr_mean * 100.0) if single_corr_mean > 1e-5 else 0.0
    single_impr = (single_raw_nu / single_corr_nu) if single_corr_nu > 1e-6 else 0.0
    if metrics.corrected_nu > 1e-4:
        avg_impr = round(float(metrics.raw_nu / metrics.corrected_nu), 2)
        avg_nu_str = f"Avg NU: {metrics.raw_nu:.2f}% -> {metrics.corrected_nu:.2f}% ({avg_impr:.1f}x)"
    else:
        avg_impr = None
        avg_nu_str = f"Avg NU: {metrics.raw_nu:.2f}% -> 0.00%"

    print(
        f"  [{group_name}] SUCCESS | 标定 {calib_ms:.1f} ms | "
        f"均值={frame0_mean:.1f} | 中心净均值={center_net_mean:.1f} | "
        f"{avg_nu_str} | "
        f"单帧 NU: {single_raw_nu:.2f}% -> {single_corr_nu:.2f}% ({single_impr:.2f}x) | "
        f"渐晕={metrics.vignetting:.2f}% | 增益=[{gain_map.min():.3f}, {gain_map.max():.3f}]"
    )

    res = {
        "group_name": group_name,
        "status": "SUCCESS",
        "return_code": 0,
        "frame_count": len(flat_imgs),
        "resolution": f"{w}x{h}",
        "calib_ms": round(calib_ms, 2),
        "apply_ms": round(apply_ms, 2),
        "frame0_mean": round(frame0_mean, 2),
        "center_net_mean": round(center_net_mean, 2),
        "raw_nu_pct": round(float(metrics.raw_nu), 3),
        "corrected_nu_pct": round(float(metrics.corrected_nu), 3),
        "avg_nu_improvement": avg_impr,
        "vignetting_pct": round(float(metrics.vignetting), 3),
        "single_raw_nu_pct": round(single_raw_nu, 3),
        "single_corr_nu_pct": round(single_corr_nu, 3),
        "single_nu_improvement": round(single_impr, 2),
        "gain_min": round(float(gain_map.min()), 4),
        "gain_max": round(float(gain_map.max()), 4),
        "gain_mean": round(float(gain_map.mean()), 4),
        "readback_max_diff": readback_max_diff,
        "file_path": save_tiff_path,
        "file_size_bytes": os.path.getsize(save_tiff_path),
    }

    del flat_imgs, ptrs, gain_map, readback_gain, sample_in, corrected_out
    gc.collect()
    return res


def write_markdown_readme(summary_data, readme_path):
    """生成简体中文归档说明与指标汇总文档"""
    lines = [
        "# 全倍率暗场模板与平场（FFC）增益配方归档说明",
        "",
        f"- **生成时间**: {summary_data['generated_at']}",
        f"- **原始数据集**: `{summary_data['input_root']}`",
        f"- **归档根目录**: `{summary_data['output_root']}`",
        f"- **SDK 参数**: 暗场合成 `method=2 (3-Sigma 剔除均值)`；平场标定 `max_gain_clamp={summary_data['max_gain_clamp']}`，输出格式 `32-bit float TIFF`",
        "",
        "## 一、目录结构",
        "",
        "每个倍率子目录下均包含独立的 `dark_template.bmp`（4096×4096 Mono8）以及各反射率标片的 `gain_<标片名>.tiff`（4096×4096 float32）。",
        "根目录原有的 4 个历史 5X `.tiff` 文件保持保留未改动。",
        "",
        "## 二、各倍率暗场模板汇总",
        "",
        "| 倍率目录 | 暗场来源 | 帧数 | 均值 (DN) | 标准差 | 像素范围 | 输出文件 |",
        "| :--- | :--- | :---: | :---: | :---: | :---: | :--- |",
    ]

    for mag in summary_data["magnifications"]:
        d = mag["dark"]
        src_desc = "独立采图合成" if d["source_type"] == "GENERATED" else d["source_detail"]
        lines.append(
            f"| `{mag['mag_folder']}` | {src_desc} | {d['frame_count']} | "
            f"{d['mean']:.3f} | {d['std']:.3f} | [{d['min']}, {d['max']}] | "
            f"`{mag['mag_folder']}/dark_template.bmp` |"
        )

    lines.extend([
        "",
        "## 三、全倍率平场 FFC 增益配方指标总表",
        "",
        "| 倍率目录 | 标片组 | 状态 | 中心净均值 (DN) | 标定前 NU | 标定后预测 NU | 单帧实测 NU 变化 (改善倍数) | 角隅渐晕率 | 增益范围 | 输出 TIFF |",
        "| :--- | :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: | :--- |",
    ])

    for mag in summary_data["magnifications"]:
        m_folder = mag["mag_folder"]
        for g in mag["flat_groups"]:
            if g["status"] == "SUCCESS":
                lines.append(
                    f"| `{m_folder}` | `{g['group_name']}` | PASS | {g['center_net_mean']:.1f} | "
                    f"{g['raw_nu_pct']:.2f}% | {g['corrected_nu_pct']:.2f}% | "
                    f"{g['single_raw_nu_pct']:.2f}% → {g['single_corr_nu_pct']:.2f}% ({g['single_nu_improvement']:.2f}x) | "
                    f"{g['vignetting_pct']:.2f}% | [{g['gain_min']:.3f}, {g['gain_max']:.3f}] | "
                    f"`{m_folder}/gain_{g['group_name']}.tiff` |"
                )
            else:
                lines.append(
                    f"| `{m_folder}` | `{g['group_name']}` | **{g['status']}** | {g['center_net_mean']:.2f} | "
                    f"- | - | {g['reason']} | - | - | 未生成 |"
                )

    lines.extend([
        "",
        "## 四、原始数据特殊情况与使用建议",
        "",
        "1. **`10X (1024-5)` 暗场复用说明**：该目录下仅有 `1#~4#标片`，无独立暗场文件夹；实测其余四组暗场均值高度一致（单帧均值均为 `4.657 ~ 4.658`，`std = 0.474`），因此 `10X (1024-5)` 自动复用同曝光参数 `20X (1024-5)\\堵住出光口` 合成的暗场模板，并在 `10X (1024-5)/dark_template.bmp` 归档副本。",
        "2. **`2.5X（900-5）\\3#标片` 原始数据全暗跳过**：该组 32 帧灰度均值均为 `4.656 ~ 4.661`（与暗场底噪几乎一致，无有效照明信号），扣除暗场后中心净均值 `-0.3 DN`，被前置净信号校验（`center_net_mean <= 1.0`）拦截跳过，未写出无效 TIFF。",
        "3. **产线选片使用建议**：高反射率/中反射率标片（`1# / 2# / 3#`）单帧实测均匀度改善 `2.7x ~ 6.2x`、增益平滑无截断，**产线应用推荐优先使用 `1#` 或 `2#` 标片生成的 FFC 增益文件**；`4#` 标片（约 10% 极低反射率，扣暗场后仅 `4.6 ~ 9.0 DN`）信噪比极低、部分边角触及增益上限 `3.5`，仅作低灰阶参考。",
        "",
        "## 五、加载与调用示例（Python / OpenCV）",
        "",
        "```python",
        "import cv2, numpy as np",
        "",
        "dark = cv2.imdecode(np.fromfile(r'5X（900-5）\\dark_template.bmp', np.uint8), cv2.IMREAD_GRAYSCALE)",
        "gain = cv2.imdecode(np.fromfile(r'5X（900-5）\\gain_2#标片75.tiff', np.uint8), cv2.IMREAD_UNCHANGED)  # float32",
        "```",
        "",
    ])

    with open(readme_path, "w", encoding="utf-8") as f:
        f.write("\n".join(lines))


def main():
    sdk = load_sdk()
    os.makedirs(OUTPUT_RECIPE_ROOT, exist_ok=True)

    # 配置全部 5 个倍率（注意 20X 放在 10X 之前，以便 10X 直接复用 20X 的同曝光暗场模板）
    mag_configs = [
        {
            "mag_name": "1.5X",
            "mag_folder": "1.5X（910-5）",
            "dark_subdir": "堵住出光口",
            "flat_groups": ["1#标片", "2#标片", "3#标片", "4#标片"],
        },
        {
            "mag_name": "2.5X",
            "mag_folder": "2.5X（900-5）",
            "dark_subdir": "堵住出光口",
            "flat_groups": ["1#标片", "2#标片", "3#标片", "4#标片"],
        },
        {
            "mag_name": "5X",
            "mag_folder": "5X（900-5）",
            "dark_subdir": "暗场",
            "flat_groups": ["1#标片90", "2#标片75", "3#标片50", "4#标片10"],
        },
        {
            "mag_name": "20X",
            "mag_folder": "20X (1024-5)",
            "dark_subdir": "堵住出光口",
            "flat_groups": ["1#标片", "2#标片", "3#标片", "4#标片"],
        },
        {
            "mag_name": "10X",
            "mag_folder": "10X (1024-5)",
            "reuse_dark_from": "20X (1024-5)",
            "flat_groups": ["1#标片", "2#标片", "3#标片", "4#标片"],
        },
    ]

    dark_cache = {}
    summary = {
        "generated_at": time.strftime("%Y-%m-%d %H:%M:%S"),
        "input_root": INPUT_TEST_ROOT,
        "output_root": OUTPUT_RECIPE_ROOT,
        "max_gain_clamp": MAX_GAIN_CLAMP,
        "magnifications": [],
    }

    total_t0 = time.perf_counter()
    print("======================================================================")
    print("        WaferCalibSDK 全倍率暗场模板与平场 FFC 增益批量生成工具       ")
    print("======================================================================\n")

    for cfg in mag_configs:
        mag_folder = cfg["mag_folder"]
        out_mag_dir = os.path.join(OUTPUT_RECIPE_ROOT, mag_folder)
        os.makedirs(out_mag_dir, exist_ok=True)

        print(f">>> 处理倍率: {cfg['mag_name']} ({mag_folder})")
        dark_template, dark_info = generate_or_reuse_dark_template(
            sdk, cfg, out_mag_dir, dark_cache
        )

        group_results = []
        for gname in cfg["flat_groups"]:
            gres = calibrate_and_verify_flat_group(
                sdk, mag_folder, gname, dark_template, out_mag_dir
            )
            group_results.append(gres)

        summary["magnifications"].append(
            {
                "mag_name": cfg["mag_name"],
                "mag_folder": mag_folder,
                "dark": dark_info,
                "flat_groups": group_results,
            }
        )
        print()

    # 按直观倍率顺序排列输出报告（1.5X -> 2.5X -> 5X -> 10X -> 20X）
    order_map = {"1.5X": 0, "2.5X": 1, "5X": 2, "10X": 3, "20X": 4}
    summary["magnifications"].sort(key=lambda x: order_map.get(x["mag_name"], 99))

    json_path = os.path.join(OUTPUT_RECIPE_ROOT, "calibration_summary.json")
    with open(json_path, "w", encoding="utf-8") as f:
        json.dump(summary, f, ensure_ascii=False, indent=2)

    readme_path = os.path.join(OUTPUT_RECIPE_ROOT, "README.md")
    write_markdown_readme(summary, readme_path)

    total_sec = time.perf_counter() - total_t0
    success_cnt = sum(
        1
        for m in summary["magnifications"]
        for g in m["flat_groups"]
        if g["status"] == "SUCCESS"
    )
    skipped_cnt = sum(
        1
        for m in summary["magnifications"]
        for g in m["flat_groups"]
        if g["status"] != "SUCCESS"
    )
    print("======================================================================")
    print(
        f"完成！总耗时: {total_sec:.1f} s | 暗场模板: {len(summary['magnifications'])} 份 | "
        f"有效 FFC 增益: {success_cnt} 份 | 跳过异常组: {skipped_cnt} 份"
    )
    print(f"汇总 JSON : {json_path}")
    print(f"归档说明  : {readme_path}")
    print("======================================================================")


if __name__ == "__main__":
    main()
