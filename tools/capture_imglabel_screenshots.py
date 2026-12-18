#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
截取后台运行的 ImgLabel.exe 主界面、离线渲染关键功能弹窗，并生成三合一提效对比图表，
统一输出为紧凑高清 JPEG 至智能化案例目录。
"""

import os
import sys
import time
import ctypes
from ctypes import wintypes
import win32gui
import win32ui
import win32con
import numpy as np
from PIL import Image
import matplotlib.pyplot as plt


OUT_DIR = (
    r"D:\Projects\opencvProject\WaferCalibSDK\docs\三化\智能化"
    r"\基于ImgLabel的晶圆缺陷智能标注提效实践报告\测试报告与效果佐证\screenshots"
)
IMGLABEL_DIR = r"D:\Projects\pythonProject\ImgLabel"


def save_compact_jpg(pil_img, out_path, max_side=1400, quality=85):
    """等比缩放并保存为紧凑高清 JPEG。"""
    os.makedirs(os.path.dirname(out_path), exist_ok=True)
    if pil_img.mode not in ("RGB", "L"):
        pil_img = pil_img.convert("RGB")
    elif pil_img.mode == "L":
        pil_img = pil_img.convert("RGB")
    w, h = pil_img.size
    if max(w, h) > max_side:
        scale = max_side / float(max(w, h))
        pil_img = pil_img.resize(
            (max(1, int(round(w * scale))), max(1, int(round(h * scale)))),
            Image.Resampling.LANCZOS,
        )
    pil_img.save(out_path, "JPEG", quality=quality, optimize=True)
    print(f"已保存截图：{out_path} ({pil_img.size[0]}x{pil_img.size[1]}, {os.path.getsize(out_path)//1024} KB)")


def find_imglabel_hwnd():
    """查找当前正在运行的 ImgLabel 主窗口句柄。"""
    found = []

    def enum_cb(hwnd, _):
        if win32gui.IsWindowVisible(hwnd):
            title = win32gui.GetWindowText(hwnd)
            if title == "ImgLabel":
                found.append(hwnd)
        return True

    win32gui.EnumWindows(enum_cb, None)
    return found[0] if found else None


def capture_live_imglabel_window(out_path):
    """后台恢复并截取运行中的 ImgLabel.exe 窗口，截完后恢复其原最小化状态。"""
    hwnd = find_imglabel_hwnd()
    if not hwnd:
        print("未找到运行中的 ImgLabel 窗口，将改用离线主窗体渲染。")
        return False

    was_iconic = bool(win32gui.IsIconic(hwnd))
    if was_iconic:
        win32gui.ShowWindow(hwnd, win32con.SW_RESTORE)
        time.sleep(0.8)

    try:
        left, top, right, bottom = win32gui.GetWindowRect(hwnd)
        w = right - left
        h = bottom - top
        if w < 200 or h < 200:
            return False

        hwnd_dc = win32gui.GetWindowDC(hwnd)
        mfc_dc = win32ui.CreateDCFromHandle(hwnd_dc)
        save_dc = mfc_dc.CreateCompatibleDC()
        bmp = win32ui.CreateBitmap()
        bmp.CreateCompatibleBitmap(mfc_dc, w, h)
        save_dc.SelectObject(bmp)

        # PW_RENDERFULLCONTENT = 2
        res = ctypes.windll.user32.PrintWindow(hwnd, save_dc.GetSafeHdc(), 2)
        bmp_info = bmp.GetInfo()
        bmp_bits = bmp.GetBitmapBits(True)
        pil_img = Image.frombuffer(
            "RGB",
            (bmp_info["bmWidth"], bmp_info["bmHeight"]),
            bmp_bits,
            "raw",
            "BGRX",
            0,
            1,
        )

        win32gui.DeleteObject(bmp.GetHandle())
        save_dc.DeleteDC()
        mfc_dc.DeleteDC()
        win32gui.ReleaseDC(hwnd, hwnd_dc)

        # 检查是否为纯黑/全白无效图
        arr = np.asarray(pil_img)
        if res == 0 or arr.std() < 3.0:
            print(f"后台窗口 PrintWindow 结果异常 (res={res}, std={arr.std():.2f})，转用离线渲染。")
            return False

        save_compact_jpg(pil_img, out_path)
        return True
    finally:
        if was_iconic:
            win32gui.ShowWindow(hwnd, win32con.SW_MINIMIZE)


def render_offscreen_dialogs(need_main_ui=False):
    """在当前或离屏 Qt 环境下渲染 ImgLabel 主窗口及关键功能对话框。"""
    os.environ["QT_QPA_PLATFORM"] = "offscreen"
    if IMGLABEL_DIR not in sys.path:
        sys.path.insert(0, IMGLABEL_DIR)
    os.chdir(IMGLABEL_DIR)

    from PyQt5.QtWidgets import QApplication
    from PyQt5.QtCore import Qt
    from PyQt5.QtGui import QImage
    import app as imglabel_app
    from gui.main_window import MainWindow
    from gui.dialogs.few_shot_workbench_dialog import FewShotWorkbenchDialog
    from gui.dialogs.model_connections_dialog import ModelConnectionsDialog
    from gui.dialogs.agent_workbench_dialog import AgentWorkbenchDialog
    from gui.dialogs.spot_dialog import SpotDialog
    from gui.dialogs.export_dialog import ExportDialog

    QApplication.setAttribute(Qt.AA_EnableHighDpiScaling, True)
    QApplication.setAttribute(Qt.AA_UseHighDpiPixmaps, True)
    qt_app = QApplication.instance() or QApplication(["ImgLabel"])
    qt_app.setStyleSheet(imglabel_app.GLOBAL_DARK_STYLE)

    def grab_widget_to_jpg(widget, filename, width=None, height=None):
        if width and height:
            widget.resize(width, height)
        widget.show()
        qt_app.processEvents()
        time.sleep(0.1)
        qt_app.processEvents()
        pm = widget.grab()
        qimg = pm.toImage().convertToFormat(QImage.Format_RGBA8888)
        ptr = qimg.bits()
        ptr.setsize(qimg.byteCount())
        pil = Image.frombytes("RGBA", (qimg.width(), qimg.height()), bytes(ptr)).convert("RGB")
        save_compact_jpg(pil, os.path.join(OUT_DIR, filename))
        widget.close()

    mw = MainWindow()
    if need_main_ui:
        # 优先载入仓库自带样本图，避免空画布
        sample_img = os.path.join(IMGLABEL_DIR, "sample_dataset", "test_img_1.jpg")
        if os.path.isfile(sample_img) and hasattr(mw, "load_folder"):
            try:
                mw.load_folder(os.path.join(IMGLABEL_DIR, "sample_dataset"))
            except Exception:
                pass
        grab_widget_to_jpg(mw, "01_imglabel_main_ui.jpg", 1360, 820)
    else:
        mw.resize(1360, 820)

    specs = [
        ("02_few_shot_workbench.jpg", lambda: FewShotWorkbenchDialog(mw), 1080, 720),
        ("03_model_connections.jpg", lambda: ModelConnectionsDialog(), 960, 620),
        ("04_agent_workbench.jpg", lambda: AgentWorkbenchDialog(mw), 1060, 700),
        ("05_spot_dialog.jpg", lambda: SpotDialog(), 520, 560),
        ("06_export_dialog.jpg", lambda: ExportDialog(), 680, 540),
    ]
    for fname, factory, w, h in specs:
        try:
            dlg = factory()
            grab_widget_to_jpg(dlg, fname, w, h)
        except Exception as exc:
            print(f"[WARN] 渲染 {fname} 失败: {exc}")

    mw.close()


def generate_efficiency_charts():
    """生成三合一量化提效对比图。"""
    plt.rcParams["font.sans-serif"] = ["Microsoft YaHei", "SimHei", "DejaVu Sans"]
    plt.rcParams["axes.unicode_minus"] = False

    fig, axes = plt.subplots(1, 3, figsize=(15.5, 4.8), dpi=160)

    # 子图 1：200 张晶圆图总耗时与步骤对比
    ax1 = axes[0]
    labels1 = ["传统纯人工\n(7步/张)", "ImgLabel 智能辅助\n(3步：10张种子+复核)"]
    times1 = [180, 52]
    colors1 = ["#64748B", "#0284C7"]
    bars1 = ax1.bar(labels1, times1, color=colors1, width=0.52)
    for bar, val in zip(bars1, times1):
        ax1.text(bar.get_x() + bar.get_width() / 2, val + 4, f"{val} min", ha="center", va="bottom", fontweight="bold", fontsize=10)
    ax1.annotate("工时下降 71.1%\n节省 128 min/批", xy=(1, 52), xytext=(0.45, 130),
                 arrowprops=dict(arrowstyle="->", color="#D97706", lw=1.8),
                 fontsize=9.5, fontweight="bold", color="#B45309",
                 bbox=dict(boxstyle="round,pad=0.3", fc="#FEF3C7", ec="#F59E0B"))
    ax1.set_title("200 张 2048² 晶圆图批次耗时对比", fontsize=11, fontweight="bold", color="#1F3864")
    ax1.set_ylabel("总耗时 (分钟)", fontsize=9.5)
    ax1.set_ylim(0, 215)
    ax1.grid(axis="y", linestyle="--", alpha=0.4)

    # 子图 2：斯达背面检 3~6 px 斑点 8 图实测对比
    ax2 = axes[1]
    labels2 = ["修复前 (纯 VLM)\n~130 s/图 · 过度框 8x", "ImgLabel SpotAdapter\n0.34 s/图 · 过度框 1.00x"]
    recalls2 = [18.5, 90.0]  # 12~25% 取中值 18.5% 并在柱顶标区间
    bars2 = ax2.bar(labels2, recalls2, color=["#94A3B8", "#16A34A"], width=0.52)
    ax2.text(bars2[0].get_x() + bars2[0].get_width() / 2, 22, "12%~25%", ha="center", va="bottom", fontweight="bold", fontsize=10)
    ax2.text(bars2[1].get_x() + bars2[1].get_width() / 2, 92, "90% (36/40)", ha="center", va="bottom", fontweight="bold", fontsize=10, color="#15803D")
    ax2.set_title("斯达 3~6 px 低对比度斑点召回对比", fontsize=11, fontweight="bold", color="#1F3864")
    ax2.set_ylabel("目标召回率 (%)", fontsize=9.5)
    ax2.set_ylim(0, 110)
    ax2.grid(axis="y", linestyle="--", alpha=0.4)

    # 子图 3：2048² 细长划伤 tile_size 拐点实验
    ax3 = axes[2]
    tiles = ["1024\n(9块/12请求)", "768 (最优拐点)\n(9块/12请求)", "512\n(25块/29请求)"]
    recalls3 = [50, 100, 100]
    times3 = [120.3, 124.5, 282.5]
    x = np.arange(len(tiles))
    bars3 = ax3.bar(x - 0.16, recalls3, width=0.32, color="#2563EB", label="召回率 (%)")
    ax3_r = ax3.twinx()
    bars3_t = ax3_r.bar(x + 0.16, times3, width=0.32, color="#F97316", alpha=0.85, label="总耗时 (s)")
    for b, v in zip(bars3, recalls3):
        ax3.text(b.get_x() + b.get_width() / 2, v + 2, f"{v}%", ha="center", fontsize=8.5, fontweight="bold", color="#1D4ED8")
    for b, v in zip(bars3_t, times3):
        ax3_r.text(b.get_x() + b.get_width() / 2, v + 6, f"{v}s", ha="center", fontsize=8.5, fontweight="bold", color="#C2410C")
    ax3.set_xticks(x)
    ax3.set_xticklabels(tiles, fontsize=8.5)
    ax3.set_ylim(0, 120)
    ax3_r.set_ylim(0, 340)
    ax3.set_ylabel("划伤召回率 (%)", fontsize=9.5, color="#1D4ED8")
    ax3_r.set_ylabel("总耗时 (秒)", fontsize=9.5, color="#C2410C")
    ax3.set_title("2048² 划伤分块尺度拐点实验 (86.bmp)", fontsize=11, fontweight="bold", color="#1F3864")
    ax3.grid(axis="y", linestyle="--", alpha=0.4)

    plt.tight_layout()
    tmp_png = os.path.join(OUT_DIR, "_tmp_chart.png")
    os.makedirs(OUT_DIR, exist_ok=True)
    plt.savefig(tmp_png, bbox_inches="tight")
    plt.close()
    with Image.open(tmp_png) as im:
        save_compact_jpg(im, os.path.join(OUT_DIR, "07_efficiency_comparison_charts.jpg"), max_side=1500, quality=88)
    os.remove(tmp_png)


def main():
    os.makedirs(OUT_DIR, exist_ok=True)
    main_ui_path = os.path.join(OUT_DIR, "01_imglabel_main_ui.jpg")
    live_ok = capture_live_imglabel_window(main_ui_path)
    render_offscreen_dialogs(need_main_ui=(not live_ok))
    generate_efficiency_charts()


if __name__ == "__main__":
    main()
