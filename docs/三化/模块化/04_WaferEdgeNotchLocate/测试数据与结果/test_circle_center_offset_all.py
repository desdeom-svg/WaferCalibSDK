"""Wafer_FindCircleCenterOffset 全倍率实拍图与极端产线工况端到端测试及可视化验证脚本。"""
import ctypes as C
import hashlib
import math
import os
import pathlib
import re
import time
import unittest

import cv2
import numpy as np

ROOT = pathlib.Path(__file__).resolve().parents[1]
DLL = ROOT / "build/Release/WaferCalibSDK.dll"
os.add_dll_directory(r"D:\DevSDKs\opencv4100\opencv\build\x64\vc16\bin")

OFFSET_IMG_DIR = ROOT / "images/求圆中心与图像中心的差值"
CALIB_IMG_DIR = pathlib.Path(r"D:\images\谷神星\标准化\9点标定")
OUT_IMG_DIR = ROOT / ".ai_docs/circle_center_offset_results"

lib = C.CDLL(str(DLL))

# 绑定 Wafer_FindCircleCenterOffset 签名
fn_offset = lib.Wafer_FindCircleCenterOffset
fn_offset.argtypes = [
    C.POINTER(C.c_ubyte),
    C.c_int,
    C.c_int,
    C.POINTER(C.c_double),
    C.POINTER(C.c_double),
    C.POINTER(C.c_ubyte),
]
fn_offset.restype = C.c_int

# 绑定 Wafer_CalibrateAxisPixelPoints 获取多倍镜主标记圆真值参考
fn_calib_pts = lib.Wafer_CalibrateAxisPixelPoints
fn_calib_pts.argtypes = [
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
fn_calib_pts.restype = C.c_int

# 绑定 Wafer_DetectAxisCalibMarkerDot 辅助交叉比对
fn_dot = lib.Wafer_DetectAxisCalibMarkerDot
fn_dot.argtypes = [
    C.POINTER(C.c_ubyte),
    C.c_int,
    C.c_int,
    C.POINTER(C.c_double),
    C.POINTER(C.c_double),
    C.POINTER(C.c_double),
]
fn_dot.restype = C.c_int


def read_gray_unicode(path: pathlib.Path) -> np.ndarray:
    """支持 Windows 中文路径读取 Mono8 灰度图像。"""
    return cv2.imdecode(np.fromfile(str(path), dtype=np.uint8), cv2.IMREAD_GRAYSCALE)


def save_jpg_unicode(path: pathlib.Path, img: np.ndarray, quality: int = 92):
    """支持 Windows 中文路径保存 JPG 可视化图像。"""
    path.parent.mkdir(parents=True, exist_ok=True)
    ok, buf = cv2.imencode(".jpg", img, [int(cv2.IMWRITE_JPEG_QUALITY), quality])
    if ok:
        buf.tofile(str(path))


def run_offset(im: np.ndarray):
    """调用 Wafer_FindCircleCenterOffset，校验只读并解析结果与耗时。"""
    h, w = im.shape
    dx = C.c_double(0.0)
    dy = C.c_double(0.0)
    bgr = np.zeros((h, w, 3), dtype=np.uint8)
    t0 = time.perf_counter()
    ret = fn_offset(
        im.ctypes.data_as(C.POINTER(C.c_ubyte)),
        w,
        h,
        C.byref(dx),
        C.byref(dy),
        bgr.ctypes.data_as(C.POINTER(C.c_ubyte)),
    )
    dt_ms = (time.perf_counter() - t0) * 1000.0
    cx = 0.5 * w + dx.value
    cy = 0.5 * h + dy.value
    return ret, dx.value, dy.value, cx, cy, bgr, dt_ms


def make_zoom_panel(bgr: np.ndarray, cx: float, cy: float, half_crop: int, out_sz: int = 420) -> np.ndarray:
    """截取围绕圆心的局部区域并缩放为固定展示面板。"""
    h, w = bgr.shape[:2]
    half_crop = max(32, min(min(w, h) // 2, int(half_crop)))
    cx_i = int(round(cx))
    cy_i = int(round(cy))
    x0 = max(0, min(w - 2 * half_crop, cx_i - half_crop))
    y0 = max(0, min(h - 2 * half_crop, cy_i - half_crop))
    crop = bgr[y0 : y0 + 2 * half_crop, x0 : x0 + 2 * half_crop]
    interp = cv2.INTER_NEAREST if crop.shape[0] < out_sz // 2 else cv2.INTER_AREA
    return cv2.resize(crop, (out_sz, out_sz), interpolation=interp)


def load_calib3_groups():
    """读取 AxisPixelCalibration3 各倍镜分组。"""
    fdir = CALIB_IMG_DIR / "AxisPixelCalibration3"
    groups = {}
    for fp in sorted(fdir.glob("*.bmp")):
        m = re.match(r"^Mark_(\d+)__([^_]+)_X([-\d\.eE]+)_Y([-\d\.eE]+)\.bmp$", fp.name)
        if m:
            groups.setdefault(m.group(2), []).append((int(m.group(1)), float(m.group(3)), float(m.group(4)), fp))
    for mag in groups:
        groups[mag].sort(key=lambda t: t[0])
    return groups


class CircleCenterOffsetAllTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        OUT_IMG_DIR.mkdir(parents=True, exist_ok=True)
        # 预先热身一次 OpenCV 内核与 DLL，消除首次统计中的冷启动抖动
        dummy = np.full((64, 64), 100, dtype=np.uint8)
        run_offset(dummy)

    def test_20261120_20x_image(self):
        """实测 20261120/20X.bmp：高精度中心拟合、HUD 可读性、输入只读与耗时检验。"""
        fp = OFFSET_IMG_DIR / "20261120/20X.bmp"
        self.assertTrue(fp.exists(), f"未找到目标图像: {fp}")
        im = read_gray_unicode(fp)
        self.assertEqual(im.shape, (4096, 4096))
        sha_before = hashlib.sha256(im.tobytes()).digest()

        ret, dx, dy, cx, cy, bgr, dt_ms = run_offset(im)
        self.assertEqual(hashlib.sha256(im.tobytes()).digest(), sha_before, "输入图像缓冲区被篡改")
        self.assertEqual(ret, 0, f"20X.bmp 识别失败: code={ret}")
        self.assertLess(abs(cx - 1970.35), 0.6, f"20X.bmp X 圆心偏离期望: {cx:.3f}")
        self.assertLess(abs(cy - 1757.35), 0.6, f"20X.bmp Y 圆心偏离期望: {cy:.3f}")
        self.assertLess(dt_ms, 150.0, f"4096x4096 单帧耗时超出阈值: {dt_ms:.1f} ms")

        print(f"\n[20261120/20X.bmp] ret={ret}, center=({cx:.3f}, {cy:.3f}), offset=({dx:.3f}, {dy:.3f}), time={dt_ms:.1f}ms")

        # 拼接左缩略全图 + 右局部 3x 放大（含右上 HUD 面板拼图）
        full_vis = cv2.resize(bgr, (720, 720), interpolation=cv2.INTER_AREA)
        zoom_vis = make_zoom_panel(bgr, cx, cy, half_crop=145, out_sz=720)
        hud_crop = bgr[0:190, 0:1550]
        hud_resized = cv2.resize(hud_crop, (720, int(round(190 * 720 / 1550))), interpolation=cv2.INTER_AREA)
        zoom_vis[0 : hud_resized.shape[0], 0 : hud_resized.shape[1]] = hud_resized

        canvas = np.full((800, 1480, 3), (22, 24, 30), dtype=np.uint8)
        title = f"20261120/20X.bmp Verification | Center=({cx:.2f}, {cy:.2f}) | Offset=({dx:+.3f}, {dy:+.3f}) px | {dt_ms:.1f} ms"
        cv2.putText(canvas, title, (20, 42), cv2.FONT_HERSHEY_SIMPLEX, 0.72, (120, 245, 160), 2, cv2.LINE_AA)
        canvas[65:785, 20:740] = full_vis
        canvas[65:785, 750:1470] = zoom_vis
        save_jpg_unicode(OUT_IMG_DIR / "verify_20261120_20X.jpg", canvas)

    def test_20260822_0_all_48_images(self):
        """全量验证 20260822_0 目录下 48 张图像：100% 通过且与亚像素基准一致。"""
        raw_dir = OFFSET_IMG_DIR / "20260822_0"
        raws = sorted([p for p in raw_dir.glob("*.bmp") if "output" not in p.name and "result" not in p.name])
        self.assertGreaterEqual(len(raws), 48)

        times = []
        diffs = []
        vis_tiles = []
        pick_indices = {0, 4, 12, 24, 36, len(raws) - 1}

        for idx, p in enumerate(raws):
            im = read_gray_unicode(p)
            sha_before = hashlib.sha256(im.tobytes()).digest()
            ret, dx, dy, cx, cy, bgr, dt_ms = run_offset(im)
            self.assertEqual(hashlib.sha256(im.tobytes()).digest(), sha_before)
            self.assertEqual(ret, 0, f"{p.name} 失败: ret={ret}")
            times.append(dt_ms)

            ref_cx = C.c_double(0.0)
            ref_cy = C.c_double(0.0)
            ref_r = C.c_double(0.0)
            r_ref = fn_dot(im.ctypes.data_as(C.POINTER(C.c_ubyte)), im.shape[1], im.shape[0], C.byref(ref_cx), C.byref(ref_cy), C.byref(ref_r))
            self.assertEqual(r_ref, 0)
            diff = math.hypot(cx - ref_cx.value, cy - ref_cy.value)
            diffs.append(diff)
            self.assertLess(diff, 0.5, f"{p.name} 与亚像素基准差异过大: {diff:.3f}px")

            if idx in pick_indices:
                tile = np.full((340, 620, 3), (20, 22, 28), dtype=np.uint8)
                fv = cv2.resize(bgr, (280, 280), interpolation=cv2.INTER_AREA)
                zv = make_zoom_panel(bgr, cx, cy, half_crop=65, out_sz=280)
                tile[48:328, 16:296] = fv
                tile[48:328, 320:600] = zv
                cv2.putText(tile, f"{p.name} | ({cx:.2f}, {cy:.2f}) diff={diff:.3f}px {dt_ms:.1f}ms", (12, 30), cv2.FONT_HERSHEY_SIMPLEX, 0.55, (110, 245, 160), 1, cv2.LINE_AA)
                vis_tiles.append(tile)

        print(f"\n[20260822_0] {len(raws)}/{len(raws)} PASS | avg_time={np.mean(times):.1f}ms | max_diff_vs_ref={max(diffs):.3f}px (med={np.median(diffs):.3f}px)")

        canvas = np.full((3 * 340 + 70, 2 * 620, 3), (15, 17, 22), dtype=np.uint8)
        cv2.putText(
            canvas,
            f"20260822_0 ({len(raws)}/{len(raws)} PASS) | avg={np.mean(times):.1f}ms | max_diff_vs_ref={max(diffs):.3f}px",
            (20, 42),
            cv2.FONT_HERSHEY_SIMPLEX,
            0.78,
            (100, 220, 255),
            2,
            cv2.LINE_AA,
        )
        for k, t in enumerate(vis_tiles[:6]):
            r, c = divmod(k, 2)
            canvas[70 + r * 340 : 70 + (r + 1) * 340, c * 620 : (c + 1) * 620] = t
        save_jpg_unicode(OUT_IMG_DIR / "verify_20260822_0_samples.jpg", canvas)

    def test_multimag_9point_compatibility(self):
        """跨倍率兼容性验证：1.5X~10X 54/54 主圆命中 + 20X 有圆检出/无圆拒识。"""
        grid_dx = [0, -1, -1, 0, 1, 1, 1, 0, -1]
        grid_dy = [0, 0, 1, 1, 1, 0, -1, -1, -1]
        legacy_pts = [(0.02905 + dx * 1.65, 83.58272 + dy * 1.65) for dx, dy in zip(grid_dx, grid_dy)]

        datasets = []
        for name in ["AxisPixelCalibration", "AxisPixelCalibration2"]:
            fdir = CALIB_IMG_DIR / name
            imgs = [read_gray_unicode(fdir / f"Mark_{i}.bmp") for i in range(9)]
            datasets.append((name, imgs, legacy_pts))

        c3 = load_calib3_groups()
        for mag in ["1Dot5X", "2Dot5X", "5X", "10X"]:
            items = c3[mag]
            imgs = [read_gray_unicode(t[3]) for t in items]
            pts = [(t[1], t[2]) for t in items]
            datasets.append((f"Calib3_{mag}", imgs, pts))

        vis_tiles = []
        for gname, imgs, axis_pts in datasets:
            # 用 Wafer_CalibrateAxisPixelPoints 获取本组已验证的多帧共识主圆坐标
            h, w = imgs[0].shape
            ptr_arr = (C.POINTER(C.c_ubyte) * len(imgs))(*[im.ctypes.data_as(C.POINTER(C.c_ubyte)) for im in imgs])
            flat_ax = (C.c_double * (2 * len(imgs)))()
            for idx, (ax, ay) in enumerate(axis_pts):
                flat_ax[2 * idx] = ax
                flat_ax[2 * idx + 1] = ay
            sx = C.c_double(0.0)
            sy = C.c_double(0.0)
            jpath = ROOT / "output/CircleCenterOffsetTool" / f"tmp_{gname}_ref.json"
            jpath.parent.mkdir(parents=True, exist_ok=True)
            ret_cal = fn_calib_pts(ptr_arr, flat_ax, len(imgs), w, h, str(jpath).encode("utf-8"), C.byref(sx), C.byref(sy), None, 0, 0)
            self.assertEqual(ret_cal, 0)

            import json
            jdata = json.loads(jpath.read_text(encoding="utf-8"))
            gt_map = {p["index"]: (p["pixel"][0], p["pixel"][1], p["dot_radius_px"]) for p in jdata["calibrated_points"]}
            jpath.unlink(missing_ok=True)

            errs = []
            for idx, im in enumerate(imgs):
                ret, dx, dy, cx, cy, bgr, dt_ms = run_offset(im)
                self.assertEqual(ret, 0, f"{gname} Mark_{idx} 检测失败")
                gx, gy, gr = gt_map[idx]
                err = math.hypot(cx - gx, cy - gy)
                errs.append(err)
                self.assertLess(err, 2.5, f"{gname} Mark_{idx} 未命中主标记圆: got=({cx:.2f},{cy:.2f}) vs gt=({gx:.2f},{gy:.2f}) err={err:.2f}px")

                if idx == 0 or (gname == "Calib3_5X" and idx == 7) or (gname == "Calib3_10X" and idx == 2):
                    tile = np.full((340, 620, 3), (20, 22, 28), dtype=np.uint8)
                    fv = cv2.resize(bgr, (280, 280), interpolation=cv2.INTER_AREA)
                    zv = make_zoom_panel(bgr, cx, cy, half_crop=max(36, int(round(gr * 2.5))), out_sz=280)
                    tile[48:328, 16:296] = fv
                    tile[48:328, 320:600] = zv
                    cv2.putText(tile, f"{gname} M{idx}: R={gr:.1f} err={err:.2f}px {dt_ms:.0f}ms", (12, 30), cv2.FONT_HERSHEY_SIMPLEX, 0.55, (110, 245, 160), 1, cv2.LINE_AA)
                    vis_tiles.append(tile)

            print(f"  {gname:22s}: 9/9 PASS | max_err_vs_main={max(errs):.3f}px")

        # 验证 Calib3 20X：5 有圆全过 + 4 无圆干净拒识
        items_20x = c3["20X"]
        expect_has_circle = {0: True, 1: False, 2: True, 3: False, 4: True, 5: False, 6: True, 7: False, 8: True}
        for idx, _, _, fp in items_20x:
            im = read_gray_unicode(fp)
            ret, dx, dy, cx, cy, bgr, dt_ms = run_offset(im)
            if expect_has_circle[idx]:
                self.assertEqual(ret, 0, f"Calib3_20X M{idx} 漏检")
                if idx in (0, 6):
                    tile = np.full((340, 620, 3), (20, 22, 28), dtype=np.uint8)
                    fv = cv2.resize(bgr, (280, 280), interpolation=cv2.INTER_AREA)
                    zv = make_zoom_panel(bgr, cx, cy, half_crop=140, out_sz=280)
                    tile[48:328, 16:296] = fv
                    tile[48:328, 320:600] = zv
                    cv2.putText(tile, f"Calib3_20X M{idx}: ({cx:.1f},{cy:.1f}) {dt_ms:.0f}ms", (12, 30), cv2.FONT_HERSHEY_SIMPLEX, 0.55, (110, 245, 160), 1, cv2.LINE_AA)
                    vis_tiles.append(tile)
            else:
                self.assertEqual(ret, 4, f"Calib3_20X 无圆图 M{idx} 发生误检: ({cx:.2f}, {cy:.2f})")
                if idx == 7:
                    tile = np.full((340, 620, 3), (20, 22, 28), dtype=np.uint8)
                    fv = cv2.cvtColor(cv2.resize(im, (280, 280), interpolation=cv2.INTER_AREA), cv2.COLOR_GRAY2BGR)
                    zv = np.full((280, 280, 3), (30, 32, 38), dtype=np.uint8)
                    cv2.putText(zv, "NO CIRCLE", (55, 130), cv2.FONT_HERSHEY_DUPLEX, 0.9, (100, 180, 255), 2, cv2.LINE_AA)
                    cv2.putText(zv, "REJECTED (code=4)", (38, 170), cv2.FONT_HERSHEY_SIMPLEX, 0.65, (100, 180, 255), 2, cv2.LINE_AA)
                    tile[48:328, 16:296] = fv
                    tile[48:328, 320:600] = zv
                    cv2.putText(tile, "Calib3_20X M7: Out-of-FOV Cross Arm", (12, 30), cv2.FONT_HERSHEY_SIMPLEX, 0.55, (100, 180, 255), 1, cv2.LINE_AA)
                    vis_tiles.append(tile)

        print("  Calib3_20X            : 5/5 circle PASS, 4/4 no-circle REJECTED (code=4)")

        # 拼接 11 个精选面板至 4x3 网格
        n_rows = (len(vis_tiles) + 2) // 3
        canvas = np.full((n_rows * 340 + 70, 3 * 620, 3), (15, 17, 22), dtype=np.uint8)
        cv2.putText(canvas, "Cross-Magnification Real Image Compatibility (1.5X ~ 20X, Legacy 5X + Calib3)", (20, 42), cv2.FONT_HERSHEY_SIMPLEX, 0.85, (100, 220, 255), 2, cv2.LINE_AA)
        for k, t in enumerate(vis_tiles):
            r, c = divmod(k, 3)
            canvas[70 + r * 340 : 70 + (r + 1) * 340, c * 620 : (c + 1) * 620] = t
        save_jpg_unicode(OUT_IMG_DIR / "verify_multimag_real.jpg", canvas)

    def test_synthetic_15_extreme_stress_cases(self):
        """15 项产线极端合成工况压力测试（11 项精准检出 <0.35px + 4 项严格拒识）。"""
        yy, xx = np.mgrid[0:1024, 0:1024]
        rng = np.random.default_rng(7)

        im_over_arms = np.full((1024, 1024), 200.0)
        im_over_arms[462:562, :300] = 255.0
        im_over_arms[462:562, 724:] = 255.0
        im_over_arms[:300, 462:562] = 255.0
        im_over_arms[724:, 462:562] = 255.0
        im_over_arms[np.hypot(xx - 520.4, yy - 495.6) <= 100.0] = 255.0

        im_occ = np.where(np.hypot(xx - 510.6, yy - 505.4) <= 105.0, 130.0, 70.0)
        im_occ[(xx > 510.6) & (yy < 505.4) & (np.hypot(xx - 510.6, yy - 505.4) > 75.0)] = 70.0

        cases = [
            ("1. Small R=6.5", cv2.GaussianBlur(np.where(np.hypot(xx - 520.3, yy - 490.7) <= 6.5, 150.0, 70.0), (5, 5), 1.0).astype(np.uint8), (520.3, 490.7, 6.5)),
            ("2. Huge R=320+dirt", cv2.GaussianBlur(np.where(np.hypot(xx - 510.2, yy - (520.8 - 315.0)) <= 18.0, 65.0, np.where(np.hypot(xx - 510.2, yy - 520.8) <= 320.0, 128.0, 72.0)), (15, 15), 3.5).astype(np.uint8), (510.2, 520.8, 320.0)),
            ("3. Giant R=420", cv2.GaussianBlur(np.where(np.hypot(xx - 535.4, yy - 492.6) <= 420.0, 165.0, 65.0), (11, 11), 2.5).astype(np.uint8), (535.4, 492.6, 420.0)),
            ("4. Overexp R=100+arms", cv2.GaussianBlur(im_over_arms, (7, 7), 1.5).astype(np.uint8), (520.4, 495.6, 100.0)),
            ("5. Dark R=120 (220->60)", cv2.GaussianBlur(np.where(np.hypot(xx - 490.6, yy - 530.4) <= 120.0, 60.0, 220.0), (7, 7), 1.5).astype(np.uint8), (490.6, 530.4, 120.0)),
            ("6. StrongGrad+20 R=95", np.clip(cv2.GaussianBlur((40.0 + 160.0 * xx / 1024.0) + np.where(np.hypot(xx - 540.3, yy - 480.6) <= 95.0, 20.0, 0.0), (7, 7), 1.5), 0, 255).astype(np.uint8), (540.3, 480.6, 95.0)),
            ("7. LowCon dI=12+s3 R=100", np.clip(cv2.GaussianBlur(np.where(np.hypot(xx - 515.2, yy - 490.8) <= 100.0, 92.0, 80.0), (7, 7), 1.5) + rng.normal(0, 3.0, (1024, 1024)), 0, 255).astype(np.uint8), (515.2, 490.8, 100.0)),
            ("8. Defocus R=180 sig=12", cv2.GaussianBlur(np.where(np.hypot(xx - 495.5, yy - 525.5) <= 180.0, 135.0, 70.0), (61, 61), 12.0).astype(np.uint8), (495.5, 525.5, 180.0)),
            ("9. Hollow ring R=120/95", cv2.GaussianBlur(np.where((np.hypot(xx - 525.4, yy - 495.6) <= 120.0) & (np.hypot(xx - 525.4, yy - 495.6) >= 95.0), 160.0, 70.0), (7, 7), 1.5).astype(np.uint8), (525.4, 495.6, 120.0)),
            ("10. 25% Occluded R=105", cv2.GaussianBlur(im_occ, (7, 7), 1.5).astype(np.uint8), (510.6, 505.4, 105.0)),
            ("11. Border R=60 cx=72.4", cv2.GaussianBlur(np.where(np.hypot(xx - 72.4, yy - 512.3) <= 60.0, 150.0, 70.0), (5, 5), 1.0).astype(np.uint8), (72.4, 512.3, 60.0)),
            ("12. Square 200 (REJECT)", cv2.GaussianBlur(np.where((xx >= 412) & (xx < 612) & (yy >= 412) & (yy < 612), 150.0, 70.0), (5, 5), 1.0).astype(np.uint8), None),
            ("13. Pure noise (REJECT)", np.clip(100.0 + rng.normal(0, 10.0, (1024, 1024)), 0, 255).astype(np.uint8), None),
            ("14. White blank (REJECT)", np.full((1024, 1024), 255, np.uint8), None),
            ("15. Bright bar (REJECT)", cv2.GaussianBlur(np.where((xx >= 380) & (xx < 640), 140.0, 75.0), (9, 9), 2.0).astype(np.uint8), None),
        ]

        print("\n=== Synthetic 15 Extreme Stress Cases ===")
        tiles = []
        for name, im, gt in cases:
            ret, dx, dy, cx, cy, bgr, dt_ms = run_offset(im)
            tile = np.full((260, 320, 3), (20, 22, 28), dtype=np.uint8)
            if gt is not None:
                self.assertEqual(ret, 0, f"{name} 检测失败: code={ret}")
                err = math.hypot(cx - gt[0], cy - gt[1])
                self.assertLess(err, 0.35, f"{name} 中心误差超标: {err:.4f}px")
                print(f"  PASS {name:26s}: err={err:.4f}px, center=({cx:.2f}, {cy:.2f}), {dt_ms:.1f}ms")
                crop_v = cv2.resize(bgr, (220, 220), interpolation=cv2.INTER_AREA)
                tile[36:256, 50:270] = crop_v
                cv2.putText(tile, f"{name} err={err:.3f}px", (8, 22), cv2.FONT_HERSHEY_SIMPLEX, 0.48, (110, 245, 160), 1, cv2.LINE_AA)
            else:
                self.assertEqual(ret, 4, f"{name} 未干净拒识: ret={ret}, center=({cx:.2f}, {cy:.2f})")
                print(f"  PASS {name:26s}: cleanly rejected (code={ret}), {dt_ms:.1f}ms")
                crop_v = cv2.cvtColor(cv2.resize(im, (220, 220), interpolation=cv2.INTER_AREA), cv2.COLOR_GRAY2BGR)
                cv2.putText(crop_v, "REJECTED", (38, 105), cv2.FONT_HERSHEY_DUPLEX, 0.85, (80, 170, 255), 2, cv2.LINE_AA)
                cv2.putText(crop_v, "code=4", (65, 140), cv2.FONT_HERSHEY_SIMPLEX, 0.7, (80, 170, 255), 2, cv2.LINE_AA)
                tile[36:256, 50:270] = crop_v
                cv2.putText(tile, name, (8, 22), cv2.FONT_HERSHEY_SIMPLEX, 0.48, (100, 180, 255), 1, cv2.LINE_AA)
            tiles.append(tile)

        canvas = np.full((3 * 260 + 60, 5 * 320, 3), (15, 17, 22), dtype=np.uint8)
        cv2.putText(canvas, "Wafer_FindCircleCenterOffset - 15 Extreme Production Stress Cases (11 Detect + 4 Reject)", (20, 38), cv2.FONT_HERSHEY_SIMPLEX, 0.82, (100, 220, 255), 2, cv2.LINE_AA)
        for k, t in enumerate(tiles):
            r, c = divmod(k, 5)
            canvas[60 + r * 260 : 60 + (r + 1) * 260, c * 320 : (c + 1) * 320] = t
        save_jpg_unicode(OUT_IMG_DIR / "verify_synthetic_stress.jpg", canvas)


if __name__ == "__main__":
    unittest.main(verbosity=2)
