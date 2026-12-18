"""9点标定（AxisPixelCalibration）全倍率实拍图与极端工况综合测试与可视化生成脚本。"""
import ctypes as C
import hashlib
import json
import math
import os
import pathlib
import re
import time
import unittest

import cv2
import numpy as np
from scipy.special import ndtr

ROOT = pathlib.Path(__file__).resolve().parents[1]
DLL = ROOT / "build/Release/WaferCalibSDK.dll"
os.add_dll_directory(r"D:\DevSDKs\opencv4100\opencv\build\x64\vc16\bin")

DATASET_ROOT = pathlib.Path(r"D:\images\谷神星\标准化\9点标定")
OUT_IMG_DIR = ROOT / ".ai_docs/axis_pixel_calib_results"
OUT_JSON_DIR = ROOT / "output/AxisPixelCalibration"

lib = C.CDLL(str(DLL))

# 绑定 C API 函数签名
fn_grid = lib.Wafer_CalibrateAxisPixelGrid
fn_grid.argtypes = [
    C.POINTER(C.POINTER(C.c_ubyte)),
    C.c_int,
    C.c_int,
    C.c_int,
    C.c_double,
    C.c_double,
    C.c_double,
    C.c_char_p,
    C.POINTER(C.c_double),
    C.POINTER(C.c_double),
    C.POINTER(C.c_ubyte),
    C.c_int,
    C.c_int,
]
fn_grid.restype = C.c_int

fn_points = lib.Wafer_CalibrateAxisPixelPoints
fn_points.argtypes = [
    C.POINTER(C.POINTER(C.c_ubyte)),
    C.POINTER(C.c_double),
    C.c_int,
    C.c_int,
    C.c_int,
    C.c_char_p,
    C.POINTER(C.c_double),
    C.POINTER(C.c_double),
    C.POINTER(C.c_ubyte),
    C.c_int,
    C.c_int,
]
fn_points.restype = C.c_int

fn_detect = lib.Wafer_DetectAxisCalibMarkerDot
fn_detect.argtypes = [
    C.POINTER(C.c_ubyte),
    C.c_int,
    C.c_int,
    C.POINTER(C.c_double),
    C.POINTER(C.c_double),
    C.POINTER(C.c_double),
]
fn_detect.restype = C.c_int

fn_pix2ax = lib.Wafer_TransformPixelToAxis
fn_pix2ax.argtypes = [C.c_char_p, C.c_double, C.c_double, C.POINTER(C.c_double), C.POINTER(C.c_double)]
fn_pix2ax.restype = C.c_int

fn_ax2pix = lib.Wafer_TransformAxisToPixel
fn_ax2pix.argtypes = [C.c_char_p, C.c_double, C.c_double, C.POINTER(C.c_double), C.POINTER(C.c_double)]
fn_ax2pix.restype = C.c_int


def detect_single(img):
    """调用 C API 对单帧图像提取微标圆心与半径。"""
    arr = np.ascontiguousarray(img, dtype=np.uint8)
    h, w = arr.shape
    cx, cy, r = C.c_double(0.0), C.c_double(0.0), C.c_double(0.0)
    code = fn_detect(
        arr.ctypes.data_as(C.POINTER(C.c_ubyte)),
        w,
        h,
        C.byref(cx),
        C.byref(cy),
        C.byref(r),
    )
    return code, cx.value, cy.value, r.value


def calibrate_points(imgs, axis_pts, json_path=None, with_diag=True):
    """调用 C API 执行多点标定并返回结果与可选诊断大图。"""
    arrs = [np.ascontiguousarray(im, dtype=np.uint8) for im in imgs]
    n = len(arrs)
    h, w = arrs[0].shape
    ptrs = (C.POINTER(C.c_ubyte) * n)(*[a.ctypes.data_as(C.POINTER(C.c_ubyte)) for a in arrs])
    xy = (C.c_double * (2 * n))(*np.asarray(axis_pts, dtype=np.float64).ravel())
    sx, sy = C.c_double(0.0), C.c_double(0.0)
    dw, dh = (3000, 2400) if with_diag else (0, 0)
    diag = np.zeros((dh, dw, 3), dtype=np.uint8) if with_diag else None
    diag_ptr = diag.ctypes.data_as(C.POINTER(C.c_ubyte)) if with_diag else None
    jpath = str(json_path).encode("utf-8") if json_path else None

    t0 = time.perf_counter()
    code = fn_points(ptrs, xy, n, w, h, jpath, C.byref(sx), C.byref(sy), diag_ptr, dw, dh)
    dt_ms = (time.perf_counter() - t0) * 1000.0
    return code, sx.value, sy.value, diag, dt_ms


def calibrate_grid(imgs, init_x, init_y, step_mm, json_path=None, with_diag=False):
    """调用 C API 执行经典 9 点网格标定。"""
    arrs = [np.ascontiguousarray(im, dtype=np.uint8) for im in imgs]
    n = len(arrs)
    h, w = arrs[0].shape
    ptrs = (C.POINTER(C.c_ubyte) * n)(*[a.ctypes.data_as(C.POINTER(C.c_ubyte)) for a in arrs])
    sx, sy = C.c_double(0.0), C.c_double(0.0)
    dw, dh = (3000, 2400) if with_diag else (0, 0)
    diag = np.zeros((dh, dw, 3), dtype=np.uint8) if with_diag else None
    diag_ptr = diag.ctypes.data_as(C.POINTER(C.c_ubyte)) if with_diag else None
    jpath = str(json_path).encode("utf-8") if json_path else None

    code = fn_grid(ptrs, n, w, h, init_x, init_y, step_mm, jpath, C.byref(sx), C.byref(sy), diag_ptr, dw, dh)
    return code, sx.value, sy.value, diag


def save_jpg_unicode(path, img_bgr, quality=92):
    """兼容中文路径保存 JPEG 图像。"""
    path = pathlib.Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    ok, buf = cv2.imencode(".jpg", img_bgr, [cv2.IMWRITE_JPEG_QUALITY, quality])
    assert ok, f"Failed to encode {path}"
    path.write_bytes(buf.tobytes())


def render_3x3_full_and_zoom(title, imgs, det_list, out_path, summary_line):
    """生成 3x3 人工复查大图：左半显示全画幅与红框定位，右半显示以检测圆为中心的局部放大贴合效果。"""
    grid_idx = [[8, 7, 6], [1, 0, 5], [2, 3, 4]]
    tile_w, tile_h = 840, 440
    header_h = 80
    canvas = np.full((header_h + 3 * tile_h, 3 * tile_w, 3), 24, dtype=np.uint8)

    cv2.rectangle(canvas, (0, 0), (3 * tile_w, header_h), (16, 20, 26), -1)
    cv2.putText(canvas, title, (24, 34), cv2.FONT_HERSHEY_DUPLEX, 0.95, (0, 220, 255), 2, cv2.LINE_AA)
    cv2.putText(canvas, summary_line, (24, 66), cv2.FONT_HERSHEY_SIMPLEX, 0.72, (120, 255, 140), 2, cv2.LINE_AA)

    for rr in range(3):
        for cc in range(3):
            idx = grid_idx[rr][cc]
            x0 = cc * tile_w
            y0 = header_h + rr * tile_h
            im = imgs[idx]
            h, w = im.shape
            info = det_list[idx]

            panel = np.full((tile_h, tile_w, 3), 30, dtype=np.uint8)
            # 顶部条
            cv2.rectangle(panel, (0, 0), (tile_w, 42), (18, 22, 28), -1)

            # 左半部全画幅缩略图 (400 x 385)
            fw, fh = 395, 385
            full_vis = cv2.cvtColor(cv2.resize(im, (fw, fh), interpolation=cv2.INTER_AREA), cv2.COLOR_GRAY2BGR)
            rx = fw / w
            ry = fh / h

            # 右半部特写或拒识说明 (395 x 385)
            zoom_vis = np.full((fh, fw, 3), 26, dtype=np.uint8)

            if info is not None:
                cx, cy, rad, extra = info
                px_s, py_s = int(round(cx * rx)), int(round(cy * ry))
                box_r = max(14, int(round(rad * rx * 2.5)))
                cv2.rectangle(full_vis, (px_s - box_r, py_s - box_r), (px_s + box_r, py_s + box_r), (0, 0, 255), 2)
                cv2.circle(full_vis, (px_s, py_s), max(3, int(round(rad * rx))), (0, 255, 0), 1, cv2.LINE_AA)

                half_crop = max(35, min(260, int(round(rad * 2.6))))
                cx_i, cy_i = int(round(cx)), int(round(cy))
                x_a = max(0, min(w - 2 * half_crop, cx_i - half_crop))
                y_a = max(0, min(h - 2 * half_crop, cy_i - half_crop))
                crop = im[y_a : y_a + 2 * half_crop, x_a : x_a + 2 * half_crop]
                zoom_vis = cv2.cvtColor(cv2.resize(crop, (fw, fh), interpolation=cv2.INTER_AREA), cv2.COLOR_GRAY2BGR)
                zx_s = fw / crop.shape[1]
                zy_s = fh / crop.shape[0]
                zcx = (cx - x_a) * zx_s
                zcy = (cy - y_a) * zy_s
                zrad = rad * 0.5 * (zx_s + zy_s)
                cv2.circle(zoom_vis, (int(round(zcx)), int(round(zcy))), max(2, int(round(zrad))), (0, 255, 0), 2, cv2.LINE_AA)
                cv2.drawMarker(zoom_vis, (int(round(zcx)), int(round(zcy))), (0, 0, 255), cv2.MARKER_CROSS, 24, 2, cv2.LINE_AA)

                tag = f"M{idx}: ({cx:.2f}, {cy:.2f}) R={rad:.2f}px {extra}"
                cv2.putText(panel, tag, (10, 28), cv2.FONT_HERSHEY_SIMPLEX, 0.56, (100, 255, 130), 1, cv2.LINE_AA)
            else:
                tag = f"M{idx}: NO CIRCLE / OUT OF FOV (IGNORED)"
                cv2.putText(panel, tag, (10, 28), cv2.FONT_HERSHEY_SIMPLEX, 0.56, (100, 180, 255), 1, cv2.LINE_AA)
                cv2.putText(zoom_vis, "NO CIRCLE", (85, fh // 2 - 12), cv2.FONT_HERSHEY_DUPLEX, 1.0, (120, 140, 180), 2, cv2.LINE_AA)
                cv2.putText(zoom_vis, "OUT OF FOV - IGNORED", (55, fh // 2 + 26), cv2.FONT_HERSHEY_SIMPLEX, 0.72, (100, 180, 255), 2, cv2.LINE_AA)

            panel[48 : 48 + fh, 16 : 16 + fw] = full_vis
            panel[48 : 48 + fh, 428 : 428 + fw] = zoom_vis
            cv2.rectangle(panel, (0, 0), (tile_w - 1, tile_h - 1), (60, 72, 92), 2)
            canvas[y0 : y0 + tile_h, x0 : x0 + tile_w] = panel

    save_jpg_unicode(out_path, canvas, quality=90)


def load_calib3_groups():
    """读取 AxisPixelCalibration3 下全部倍率分组及真实坐标。"""
    fdir = DATASET_ROOT / "AxisPixelCalibration3"
    groups = {}
    for fp in sorted(fdir.glob("*.bmp")):
        m = re.match(r"^Mark_(\d+)__([^_]+)_X([-\d\.eE]+)_Y([-\d\.eE]+)\.bmp$", fp.name)
        if m:
            idx = int(m.group(1))
            mag = m.group(2)
            ax = float(m.group(3))
            ay = float(m.group(4))
            groups.setdefault(mag, []).append((idx, ax, ay, fp))
    for mag in groups:
        groups[mag].sort(key=lambda t: t[0])
    return groups


class AxisPixelCalibrationTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        OUT_IMG_DIR.mkdir(parents=True, exist_ok=True)
        OUT_JSON_DIR.mkdir(parents=True, exist_ok=True)

    def test_real_legacy_5x_datasets(self):
        """验证历史 5X 数据集 (AxisPixelCalibration / AxisPixelCalibration2) 完全兼容且精度大幅提升。"""
        grid_dx = [0, -1, -1, 0, 1, 1, 1, 0, -1]
        grid_dy = [0, 0, 1, 1, 1, 0, -1, -1, -1]
        axis_pts = [(0.02905 + dx * 1.65, 83.58272 + dy * 1.65) for dx, dy in zip(grid_dx, grid_dy)]

        for folder_name in ["AxisPixelCalibration", "AxisPixelCalibration2"]:
            fdir = DATASET_ROOT / folder_name
            imgs = [cv2.imdecode(np.fromfile(fdir / f"Mark_{i}.bmp", np.uint8), cv2.IMREAD_GRAYSCALE) for i in range(9)]
            before = [hashlib.sha256(a.tobytes()).digest() for a in imgs]

            jpath_pts = OUT_JSON_DIR / f"{folder_name}_points.json"
            code, sx, sy, diag, dt_ms = calibrate_points(imgs, axis_pts, jpath_pts, with_diag=True)
            self.assertEqual(code, 0, f"{folder_name} calibrate_points failed with {code}")
            self.assertEqual(before, [hashlib.sha256(a.tobytes()).digest() for a in imgs], "input modified")
            self.assertAlmostEqual(sx, 0.9005, delta=0.005)
            self.assertAlmostEqual(sy, 0.9005, delta=0.005)

            data = json.loads(jpath_pts.read_text(encoding="utf-8"))
            acc = data["accuracy_metrics"]
            phys = data["physical_metrics"]
            self.assertEqual(len(data["calibrated_points"]), 9)
            self.assertLess(acc["rms_reprojection_error_um"], 1.2)
            self.assertLess(acc["max_reprojection_error_um"], 2.2)
            self.assertLess(abs(phys["orthogonality_skew_deg"]), 0.2)

            # 兼容性检查：Wafer_CalibrateAxisPixelGrid 必须返回一致精度
            jpath_grid = OUT_JSON_DIR / f"{folder_name}_grid.json"
            gcode, gsx, gsy, _ = calibrate_grid(imgs, 0.02905, 83.58272, 1.65, jpath_grid, with_diag=False)
            self.assertEqual(gcode, 0)
            self.assertAlmostEqual(gsx, sx, delta=1e-4)
            self.assertAlmostEqual(gsy, sy, delta=1e-4)

            # 往返变换一致
            ax_x, ax_y = C.c_double(0.0), C.c_double(0.0)
            ru, rv = C.c_double(0.0), C.c_double(0.0)
            self.assertEqual(fn_pix2ax(str(jpath_pts).encode("utf-8"), 2048.0, 2048.0, C.byref(ax_x), C.byref(ax_y)), 0)
            self.assertEqual(fn_ax2pix(str(jpath_pts).encode("utf-8"), ax_x.value, ax_y.value, C.byref(ru), C.byref(rv)), 0)
            self.assertLess(math.hypot(ru.value - 2048.0, rv.value - 2048.0), 1e-4)

            save_jpg_unicode(OUT_IMG_DIR / f"diag_{folder_name}_old5X.jpg", diag)
            det_list = [None] * 9
            for p in data["calibrated_points"]:
                det_list[p["index"]] = (p["pixel"][0], p["pixel"][1], p["dot_radius_px"], f"err={p['residual_um']:.2f}um")
            render_3x3_full_and_zoom(
                f"{folder_name} (Legacy 5X)",
                imgs,
                det_list,
                OUT_IMG_DIR / f"verify_{folder_name}_old5X.jpg",
                f"sx={sx:.4f} sy={sy:.4f} um/px | 9/9 pts | RMS={acc['rms_reprojection_error_um']:.3f} um | Max={acc['max_reprojection_error_um']:.3f} um ({dt_ms:.0f}ms)",
            )
            print(
                f"PASS [{folder_name:22s}]: 9/9 | sx={sx:.4f}, sy={sy:.4f} um/px | "
                f"RMS={acc['rms_reprojection_error_um']:.3f}um ({acc['rms_reprojection_error_px']:.3f}px) | "
                f"Max={acc['max_reprojection_error_um']:.3f}um | skew={phys['orthogonality_skew_deg']:+.4f}deg | {dt_ms:.0f}ms"
            )

    def test_real_calib3_normal_magnifications(self):
        """验证 AxisPixelCalibration3 下 1.5X / 2.5X / 5X / 10X 全部精准标定并兼容 Grid 接口。"""
        groups = load_calib3_groups()
        specs = [
            ("1Dot5X", 0.40, 2.992, 0.05, 0.5, 1.0),
            ("2Dot5X", 3.20, 1.805, 0.05, 2.0, 3.0),
            ("5X", 1.65, 0.900, 0.02, 0.6, 1.0),
            ("10X", 0.80, 0.449, 0.02, 0.8, 1.5),
        ]
        for mag, step_mm, exp_um, tol_um, max_rms_um, max_pt_um in specs:
            lst = groups[mag]
            imgs = [cv2.imdecode(np.fromfile(fp, np.uint8), cv2.IMREAD_GRAYSCALE) for _, _, _, fp in lst]
            axis_pts = [(ax, ay) for _, ax, ay, _ in lst]

            jpath = OUT_JSON_DIR / f"Calib3_{mag}.json"
            code, sx, sy, diag, dt_ms = calibrate_points(imgs, axis_pts, jpath, with_diag=True)
            self.assertEqual(code, 0, f"Calib3 {mag} failed with {code}")
            self.assertAlmostEqual(sx, exp_um, delta=tol_um)
            self.assertAlmostEqual(sy, exp_um, delta=tol_um)

            data = json.loads(jpath.read_text(encoding="utf-8"))
            acc = data["accuracy_metrics"]
            phys = data["physical_metrics"]
            self.assertEqual(len(data["calibrated_points"]), 9)
            self.assertLess(acc["rms_reprojection_error_um"], max_rms_um)
            self.assertLess(acc["max_reprojection_error_um"], max_pt_um)
            self.assertLess(abs(phys["orthogonality_skew_deg"]), 0.2)

            # 注意 AxisPixelCalibration3 与旧数据集相比，轴坐标系方向相同 (grid_dx, grid_dy 对应方向同)，Grid 接口亦应一致
            gcode, gsx, gsy, _ = calibrate_grid(imgs, axis_pts[0][0], axis_pts[0][1], step_mm, None, with_diag=False)
            self.assertEqual(gcode, 0, f"Calib3 {mag} calibrate_grid failed")
            self.assertAlmostEqual(gsx, sx, delta=1e-4)
            self.assertAlmostEqual(gsy, sy, delta=1e-4)

            save_jpg_unicode(OUT_IMG_DIR / f"diag_Calib3_{mag}.jpg", diag)
            det_list = [None] * 9
            for p in data["calibrated_points"]:
                det_list[p["index"]] = (p["pixel"][0], p["pixel"][1], p["dot_radius_px"], f"err={p['residual_um']:.2f}um")
            render_3x3_full_and_zoom(
                f"AxisPixelCalibration3 - {mag}",
                imgs,
                det_list,
                OUT_IMG_DIR / f"verify_Calib3_{mag}.jpg",
                f"sx={sx:.4f} sy={sy:.4f} um/px | 9/9 pts | RMS={acc['rms_reprojection_error_um']:.3f} um | Max={acc['max_reprojection_error_um']:.3f} um ({dt_ms:.0f}ms)",
            )
            print(
                f"PASS [Calib3 - {mag:13s}]: 9/9 | sx={sx:.4f}, sy={sy:.4f} um/px | "
                f"RMS={acc['rms_reprojection_error_um']:.3f}um ({acc['rms_reprojection_error_px']:.3f}px) | "
                f"Max={acc['max_reprojection_error_um']:.3f}um | skew={phys['orthogonality_skew_deg']:+.4f}deg | {dt_ms:.0f}ms"
            )

    def test_real_calib3_20x_per_image_and_antialiasing(self):
        """验证 Calib3 20X：5 张有圆图全部精准识别，4 张超视野无圆图干净拒识，且拒绝输出混叠假解。"""
        groups = load_calib3_groups()
        lst = groups["20X"]
        imgs = [cv2.imdecode(np.fromfile(fp, np.uint8), cv2.IMREAD_GRAYSCALE) for _, _, _, fp in lst]
        axis_pts = [(ax, ay) for _, ax, ay, _ in lst]

        det_list = [None] * 9
        has_circle_indices = {0, 2, 4, 6, 8}
        empty_indices = {1, 3, 5, 7}

        for i, im in enumerate(imgs):
            code, cx, cy, rad = detect_single(im)
            if i in has_circle_indices:
                self.assertEqual(code, 0, f"20X M{i} expected circle, got code={code}")
                if i == 0:
                    self.assertGreater(rad, 80.0)
                else:
                    self.assertGreater(rad, 30.0)
                    self.assertLess(rad, 65.0)
                det_list[i] = (cx, cy, rad, f"ax=({axis_pts[i][0]:.2f},{axis_pts[i][1]:.2f})")
                print(f"  20X M{i}: DETECTED center=({cx:7.2f}, {cy:7.2f}) R={rad:5.2f}px")
            else:
                self.assertEqual(code, 4, f"20X M{i} expected NO CIRCLE (code=4), got code={code} ({cx:.1f},{cy:.1f},R={rad:.1f})")
                print(f"  20X M{i}: REJECTED CLEANLY (code=4, out of FOV)")

        # 由于 20X 步长 2.7mm 导致主圆仅在 M0 出现，其余 4 角拍到的是各自象限的独立辅助圆，绝不能混叠出假 2.017 um/px 标定模型
        code, sx, sy, _, _ = calibrate_points(imgs, axis_pts, None, with_diag=False)
        self.assertNotEqual(code, 0, f"20X aliased grid should be rejected, got sx={sx}, sy={sy}")
        print(f"  20X multi-frame anti-aliasing guard: CLEANLY REJECTED (code={code})")

        render_3x3_full_and_zoom(
            "AxisPixelCalibration3 - 20X Per-Image Verification",
            imgs,
            det_list,
            OUT_IMG_DIR / "verify_Calib3_20X_per_image.jpg",
            "5/5 circle views detected accurately (M0 main R~98px, M2/4/6/8 corner dots); 4/4 empty cross-arm views rejected (code=4); aliased calibration rejected",
        )

    def test_synthetic_extreme_production_conditions(self):
        """12 项产线极端光学与缺失工况 DLL 端到端测试。"""
        n = 1024
        yy, xx = np.mgrid[:n, :n]
        rng = np.random.default_rng(7)
        cx_t, cy_t, r_t = 483.37, 541.82, 24.5
        dist = np.hypot(xx - cx_t, yy - cy_t)

        single_cases = [
            ("1. Polarity inverted (220->40)", np.rint(np.clip(220 - 180 * ndtr((r_t - dist) / 1.5), 0, 255)).astype(np.uint8), True, (cx_t, cy_t, r_t), 0.3),
            ("2. Strong gradient +24 low contrast", np.rint(np.clip(40 + 160 * (xx / n) + 24 * ndtr((r_t - dist) / 1.5), 0, 255)).astype(np.uint8), True, (cx_t, cy_t, r_t), 0.3),
            ("3. Very low contrast (dI=16)", np.rint(np.clip(120 + 16 * ndtr((r_t - dist) / 1.5), 0, 255)).astype(np.uint8), True, (cx_t, cy_t, r_t), 0.3),
            ("4. Overexposed saturated (205->255)", np.rint(np.clip(205 + 80 * ndtr((r_t - dist) / 1.2), 0, 255)).astype(np.uint8), True, (cx_t, cy_t, r_t), 1.0),
            ("5. Heavy Gaussian noise (sigma=5)", np.rint(np.clip(90 + 45 * ndtr((r_t - dist) / 1.5) + rng.normal(0, 5.0, (n, n)), 0, 255)).astype(np.uint8), True, (cx_t, cy_t, r_t), 0.4),
            ("6. Tiny dot (R=6.5px)", np.rint(np.clip(180 + 75 * ndtr((6.5 - dist) / 0.9), 0, 255)).astype(np.uint8), True, (cx_t, cy_t, 6.5), 0.3),
            ("7. Huge defocused dot (R=145px)", np.rint(np.clip(70 + 60 * ndtr((145.0 - dist) / 10.0), 0, 255)).astype(np.uint8), True, (cx_t, cy_t, 145.0), 0.5),
            ("8. Near border (cx=38.4, R=25)", np.rint(np.clip(180 + 75 * ndtr((25.0 - np.hypot(xx - 38.4, yy - 512.0)) / 1.5), 0, 255)).astype(np.uint8), True, (38.4, 512.0, 25.0), 0.3),
            ("9. Pure white blank (reject)", np.full((n, n), 255, np.uint8), False, None, 0.0),
            ("10. Pure Gaussian noise (reject)", np.rint(np.clip(rng.normal(128, 12, (n, n)), 0, 255)).astype(np.uint8), False, None, 0.0),
            ("11. Wide bright arm only (reject)", np.where((xx > 300) & (xx < 700), 220, 80).astype(np.uint8), False, None, 0.0),
        ]

        print("\n=== Synthetic Single-Frame Extreme Stress Tests (DLL) ===")
        for label, im, expect_ok, gt, max_err in single_cases:
            code, cx, cy, rad = detect_single(im)
            if expect_ok:
                self.assertEqual(code, 0, f"{label} failed with code={code}")
                err = math.hypot(cx - gt[0], cy - gt[1])
                self.assertLess(err, max_err, f"{label}: err={err:.3f}px >= {max_err}")
                print(f"  PASS {label:36s}: err={err:.4f}px, R={rad:.2f} (gt {gt[2]})")
            else:
                self.assertEqual(code, 4, f"{label} expected code=4, got {code}")
                print(f"  PASS {label:36s}: cleanly rejected (code=4)")

        # 12. 多帧超视野缺失容错：9 张图中 M2、M7 为无圆空图（7/9 有效），旋转 2.5 deg，scale = 1.25 um/px
        scale_mm = 0.00125
        theta = math.radians(2.5)
        rot = np.array([[math.cos(theta), -math.sin(theta)], [math.sin(theta), math.cos(theta)]])
        grid_dx = [0, -1, -1, 0, 1, 1, 1, 0, -1]
        grid_dy = [0, 0, 1, 1, 1, 0, -1, -1, -1]
        step_mm = 0.45
        syn_imgs = []
        syn_axes = []
        missing_set = {2, 7}
        for i in range(9):
            ax = 1.0 + grid_dx[i] * step_mm
            ay = -5.0 + grid_dy[i] * step_mm
            syn_axes.append((ax, ay))
            if i in missing_set:
                # 无圆空图（仅背景+宽白十字臂）
                blank_arm = np.where(np.abs(xx - 512) < 80, 190, 95).astype(np.uint8)
                syn_imgs.append(blank_arm)
            else:
                delta_ax = np.array([ax - 1.0, ay + 5.0])
                uv_off = (rot.T @ delta_ax) / scale_mm
                cu = 512.0 + uv_off[0]
                cv_y = 512.0 + uv_off[1]
                im = np.rint(np.clip(95 + 110 * ndtr((22.0 - np.hypot(xx - cu, yy - cv_y)) / 1.5), 0, 255)).astype(np.uint8)
                syn_imgs.append(im)

        jpath_syn = OUT_JSON_DIR / "synthetic_7of9_missing_views.json"
        code, sx, sy, diag, dt_ms = calibrate_points(syn_imgs, syn_axes, jpath_syn, with_diag=True)
        self.assertEqual(code, 0, f"7/9 missing-view tolerance failed with code={code}")
        self.assertAlmostEqual(sx, 1.25, delta=1.25 * 0.001)
        self.assertAlmostEqual(sy, 1.25, delta=1.25 * 0.001)
        data_syn = json.loads(jpath_syn.read_text(encoding="utf-8"))
        self.assertEqual(len(data_syn["calibrated_points"]), 7)
        self.assertLess(data_syn["accuracy_metrics"]["rms_reprojection_error_px"], 0.2)
        self.assertAlmostEqual(data_syn["physical_metrics"]["rotation_angle_deg"], 2.5, delta=0.05)
        self.assertLess(abs(data_syn["physical_metrics"]["orthogonality_skew_deg"]), 0.05)
        save_jpg_unicode(OUT_IMG_DIR / "diag_synthetic_7of9_missing.jpg", diag)
        print(
            f"  PASS 12. 7/9 out-of-FOV fault tolerance: code=0, inliers=7/9, sx={sx:.5f}, sy={sy:.5f} um/px, "
            f"RMS={data_syn['accuracy_metrics']['rms_reprojection_error_px']:.4f}px, angle={data_syn['physical_metrics']['rotation_angle_deg']:.4f}deg"
        )


if __name__ == "__main__":
    unittest.main(verbosity=2)
