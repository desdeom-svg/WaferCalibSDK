#include "wafer_calib/modules/axis_pixel_calibration.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>
#include <vector>

#include <opencv2/calib3d.hpp>
#include <opencv2/imgproc.hpp>

namespace wafer_calib {

namespace {

constexpr double kPi = 3.14159265358979323846;

/**
 * @brief 单个微标圆候选检测结构体（含亚像素圆参数与相对物理质量指标）
 */
struct MarkerDotCandidate {
    double cx = 0.0;
    double cy = 0.0;
    double radius = 0.0;
    int polarity = 1;           // +1=暗背景亮圆，-1=亮背景暗圆
    double rad_rms = 0.0;       // 径向边缘拟合 RMS 残差 (px)
    double rel_rms = 0.0;       // 相对半径残差 (rad_rms / radius)
    double inlier_ratio = 0.0;  // 有效边缘射线占比
    double contrast = 0.0;      // 去趋势双环净对比度 (灰度)
    double snr = 0.0;           // 相对背景粗糙度的信噪比
    int arm_hits = 0;           // 正交十字粗臂命中方位数 (0~4)
    int diag_hits = 0;          // 45度对角线误命中方位数 (0~4)
    double score = 0.0;         // 单帧综合置信评分
};

struct CoarseDotSeed {
    double cx = 0.0;
    double cy = 0.0;
    double radius = 0.0;
    int polarity = 1;
    double circularity = 0.0;
};

struct AffineConsensusModel {
    cv::Mat m_pix2axis;
    cv::Mat m_axis2pix;
    std::vector<std::pair<int, MarkerDotCandidate>> inliers;
    double pixel_scale_x_um = 0.0;
    double pixel_scale_y_um = 0.0;
    double aspect_ratio = 1.0;
    double rotation_deg = 0.0;
    double skew_deg = 0.0;
    double rms_um = 0.0;
    double max_um = 0.0;
    double rms_px = 0.0;
    double max_px = 0.0;
    double avg_arm_hits = 0.0;
    double radius_seed = 0.0;
    bool has_arm_support = false;
};

double quantile(std::vector<double> values, double fraction) {
    if (values.empty()) {
        return 0.0;
    }
    const double clamped = std::max(0.0, std::min(1.0, fraction));
    const size_t k = static_cast<size_t>(clamped * static_cast<double>(values.size() - 1));
    std::nth_element(values.begin(), values.begin() + static_cast<std::ptrdiff_t>(k), values.end());
    return values[k];
}

double percentileLinear(std::vector<float> values, double fraction) {
    if (values.empty()) {
        return 0.0;
    }
    std::sort(values.begin(), values.end());
    if (values.size() == 1) {
        return static_cast<double>(values[0]);
    }
    const double clamped = std::max(0.0, std::min(1.0, fraction));
    const double pos = clamped * static_cast<double>(values.size() - 1);
    const size_t lo = static_cast<size_t>(std::floor(pos));
    const size_t hi = static_cast<size_t>(std::ceil(pos));
    const double weight = pos - static_cast<double>(lo);
    return static_cast<double>(values[lo]) * (1.0 - weight) + static_cast<double>(values[hi]) * weight;
}

float sampleBilinearFloat(const cv::Mat& img, double x, double y) {
    const double xc = std::max(0.0, std::min(static_cast<double>(img.cols - 1), x));
    const double yc = std::max(0.0, std::min(static_cast<double>(img.rows - 1), y));
    const int x0 = static_cast<int>(xc);
    const int y0 = static_cast<int>(yc);
    const int x1 = std::min(img.cols - 1, x0 + 1);
    const int y1 = std::min(img.rows - 1, y0 + 1);
    const double fx = xc - static_cast<double>(x0);
    const double fy = yc - static_cast<double>(y0);
    const float* row0 = img.ptr<float>(y0);
    const float* row1 = img.ptr<float>(y1);
    const double top = static_cast<double>(row0[x0]) * (1.0 - fx) + static_cast<double>(row0[x1]) * fx;
    const double bot = static_cast<double>(row1[x0]) * (1.0 - fx) + static_cast<double>(row1[x1]) * fx;
    return static_cast<float>(top * (1.0 - fy) + bot * fy);
}

/**
 * @brief Chernov 精确 Taubin 代数圆拟合 + Gauss-Newton 正交几何圆精修
 */
bool fitCircleTaubin(
    const std::vector<cv::Point2d>& pts,
    double& out_cx,
    double& out_cy,
    double& out_radius
) {
    if (pts.size() < 3) {
        return false;
    }

    double sum_x = 0.0;
    double sum_y = 0.0;
    for (const auto& p : pts) {
        sum_x += p.x;
        sum_y += p.y;
    }
    const double inv_n = 1.0 / static_cast<double>(pts.size());
    const double mean_x = sum_x * inv_n;
    const double mean_y = sum_y * inv_n;

    double Mxx = 0.0;
    double Myy = 0.0;
    double Mxy = 0.0;
    double Mxz = 0.0;
    double Myz = 0.0;
    double Mzz = 0.0;

    for (const auto& p : pts) {
        const double xi = p.x - mean_x;
        const double yi = p.y - mean_y;
        const double zi = xi * xi + yi * yi;

        Mxx += xi * xi;
        Myy += yi * yi;
        Mxy += xi * yi;
        Mxz += xi * zi;
        Myz += yi * zi;
        Mzz += zi * zi;
    }

    Mxx *= inv_n;
    Myy *= inv_n;
    Mxy *= inv_n;
    Mxz *= inv_n;
    Myz *= inv_n;
    Mzz *= inv_n;

    const double Mz = Mxx + Myy;
    const double Cov_xy = Mxx * Myy - Mxy * Mxy;
    const double Var_z = Mzz - Mz * Mz;
    const double A3 = 4.0 * Mz;
    const double A2 = -3.0 * Mz * Mz - Mzz;
    const double A1 = Var_z * Mz + 4.0 * Cov_xy * Mz - Mxz * Mxz - Myz * Myz;
    const double A0 = Mxz * (Mxz * Myy - Myz * Mxy) + Myz * (Myz * Mxx - Mxz * Mxy) - Var_z * Cov_xy;
    const double A22 = A2 + A2;
    const double A33 = A3 + A3 + A3;

    double x_root = 0.0;
    for (int iter = 0; iter < 25; ++iter) {
        const double y_val = A0 + x_root * (A1 + x_root * (A2 + x_root * A3));
        const double dy_val = A1 + x_root * (A22 + x_root * A33);
        if (std::abs(dy_val) < 1e-12) {
            break;
        }
        const double x_new = x_root - y_val / dy_val;
        if (std::abs(x_new - x_root) < 1e-12) {
            x_root = x_new;
            break;
        }
        x_root = x_new;
    }

    const double DET = x_root * x_root - x_root * Mz + Cov_xy;
    if (std::abs(DET) < 1e-12) {
        return false;
    }

    double x_fit = (Mxz * (Myy - x_root) - Myz * Mxy) / DET / 2.0;
    double y_fit = (Myz * (Mxx - x_root) - Mxz * Mxy) / DET / 2.0;
    const double r2 = x_fit * x_fit + y_fit * y_fit + Mz;
    if (!(r2 > 0.0) || !std::isfinite(r2)) {
        return false;
    }
    double r_fit = std::sqrt(r2);

    // Gauss-Newton 正交几何圆拟合精修，消除残缺弧段与离散偏差引起的偏心
    const int n_pts = static_cast<int>(pts.size());
    cv::Mat jac(n_pts, 3, CV_64F);
    cv::Mat rhs(n_pts, 1, CV_64F);
    cv::Mat delta;

    for (int iter = 0; iter < 10; ++iter) {
        bool degenerate = false;
        for (int i = 0; i < n_pts; ++i) {
            const double dx = x_fit - (pts[i].x - mean_x);
            const double dy = y_fit - (pts[i].y - mean_y);
            const double d = std::hypot(dx, dy);
            if (d < 1e-9 || !std::isfinite(d)) {
                degenerate = true;
                break;
            }
            jac.at<double>(i, 0) = dx / d;
            jac.at<double>(i, 1) = dy / d;
            jac.at<double>(i, 2) = -1.0;
            rhs.at<double>(i, 0) = r_fit - d;
        }
        if (degenerate || !cv::solve(jac, rhs, delta, cv::DECOMP_SVD)) {
            break;
        }
        const double nx = x_fit + delta.at<double>(0);
        const double ny = y_fit + delta.at<double>(1);
        const double nr = r_fit + delta.at<double>(2);
        if (!std::isfinite(nx) || !std::isfinite(ny) || !std::isfinite(nr) || nr <= 0.0) {
            break;
        }
        x_fit = nx;
        y_fit = ny;
        r_fit = nr;
        if (cv::norm(delta) < 1e-9) {
            break;
        }
    }

    out_cx = x_fit + mean_x;
    out_cy = y_fit + mean_y;
    out_radius = r_fit;
    return std::isfinite(out_cx) && std::isfinite(out_cy) && std::isfinite(out_radius) && out_radius > 0.0;
}

/**
 * @brief 尺度自适应有符号径向边缘精修与一阶平面去趋势双环验真（零绝对灰度阈值）
 */
bool refineAndVerifyCircle(
    const cv::Mat& mono8,
    double cx0,
    double cy0,
    double r0,
    int pol,
    MarkerDotCandidate& out_cand
) {
    const int w = mono8.cols;
    const int h = mono8.rows;
    const int roi_half = static_cast<int>(std::ceil(std::max(r0 * 2.8, r0 + 36.0)));
    const int x0 = std::max(0, static_cast<int>(std::llround(cx0)) - roi_half);
    const int y0 = std::max(0, static_cast<int>(std::llround(cy0)) - roi_half);
    const int x1 = std::min(w, static_cast<int>(std::llround(cx0)) + roi_half + 1);
    const int y1 = std::min(h, static_cast<int>(std::llround(cy0)) + roi_half + 1);
    const int pw = x1 - x0;
    const int ph = y1 - y0;
    if (pw < 12 || ph < 12) {
        return false;
    }

    cv::Mat patch;
    mono8(cv::Rect(x0, y0, pw, ph)).convertTo(patch, CV_32F);

    const double sig = std::max(0.8, std::min(5.5, r0 * 0.085));
    const int ksize = static_cast<int>(std::llround(sig * 6.0)) | 1;
    cv::Mat sm;
    cv::GaussianBlur(patch, sm, cv::Size(ksize, ksize), sig, sig, cv::BORDER_REPLICATE);

    constexpr int n_rays = 120;
    std::array<double, n_rays> angles{};
    std::array<double, n_rays> cos_a{};
    std::array<double, n_rays> sin_a{};
    for (int i = 0; i < n_rays; ++i) {
        angles[i] = (2.0 * kPi * static_cast<double>(i)) / static_cast<double>(n_rays);
        cos_a[i] = std::cos(angles[i]);
        sin_a[i] = std::sin(angles[i]);
    }

    double cx = cx0;
    double cy = cy0;
    double r_est = r0;
    std::vector<cv::Point2d> final_pts;
    std::vector<double> final_angles;
    std::vector<unsigned char> final_inliers;
    double final_med_pk = 0.0;

    for (int pass_idx = 0; pass_idx < 2; ++pass_idx) {
        const double lcx = cx - static_cast<double>(x0);
        const double lcy = cy - static_cast<double>(y0);
        const double r_lo = (pass_idx == 0) ? std::max(1.5, r_est * 0.45) : std::max(1.5, r_est * 0.70);
        const double r_hi = (pass_idx == 0) ? std::max(r_est + 8.0, r_est * 1.85) : std::max(r_est + 5.0, r_est * 1.32);
        const double dr = std::max(0.15, std::min(0.5, r_est / 64.0));
        const double step_px = std::max(1.2, std::min(9.0, r_est * 0.11));
        const int step_k = std::max(1, static_cast<int>(std::llround(step_px / dr)));

        const double r_start = r_lo - static_cast<double>(step_k) * dr;
        const int n_grid = static_cast<int>(std::floor((r_hi + static_cast<double>(step_k) * dr - r_start) / dr)) + 1;
        const int n_c = n_grid - 2 * step_k;
        if (n_c < 7) {
            return false;
        }

        std::vector<double> prof(static_cast<size_t>(n_grid));
        std::vector<unsigned char> valid_pt(static_cast<size_t>(n_grid));
        std::vector<double> ray_g(static_cast<size_t>(n_c));
        std::vector<unsigned char> ray_valid(static_cast<size_t>(n_c));

        std::array<double, n_rays> peak_vals{};
        std::array<double, n_rays> sub_radii{};
        std::array<unsigned char, n_rays> ray_ok{};
        std::array<unsigned char, n_rays> ray_in_bounds{};
        std::array<double, n_rays> ray_peak_all{};
        std::vector<double> valid_peaks;
        valid_peaks.reserve(n_rays);
        std::vector<double> all_ib_pks;
        all_ib_pks.reserve(n_rays);
        int ok_ray_cnt = 0;

        for (int i = 0; i < n_rays; ++i) {
            for (int k = 0; k < n_grid; ++k) {
                const double r = r_start + static_cast<double>(k) * dr;
                const double sx = lcx + cos_a[i] * r;
                const double sy = lcy + sin_a[i] * r;
                const bool is_in = (sx >= 1.0 && sx <= static_cast<double>(pw - 2) &&
                                    sy >= 1.0 && sy <= static_cast<double>(ph - 2));
                valid_pt[k] = is_in ? 1 : 0;
                prof[k] = is_in ? static_cast<double>(sampleBilinearFloat(sm, sx, sy)) : 0.0;
            }

            int vc_cnt = 0;
            double best_g = -1e9;
            int best_c = 0;
            for (int c = 0; c < n_c; ++c) {
                const unsigned char vc = (valid_pt[c] != 0 && valid_pt[c + 2 * step_k] != 0) ? 1 : 0;
                ray_valid[c] = vc;
                if (vc != 0) {
                    ++vc_cnt;
                    const double gv = static_cast<double>(pol) * (prof[c] - prof[c + 2 * step_k]);
                    ray_g[c] = gv;
                    if (gv > best_g) {
                        best_g = gv;
                        best_c = c;
                    }
                } else {
                    ray_g[c] = -1e9;
                }
            }

            if (vc_cnt >= std::max(5, n_c / 2)) {
                ray_in_bounds[i] = 1;
                const double ib_pk = std::max(0.0, best_g);
                ray_peak_all[i] = ib_pk;
                all_ib_pks.push_back(ib_pk);

                if (best_c > 0 && best_c < n_c - 1 &&
                    ray_valid[best_c - 1] != 0 && ray_valid[best_c + 1] != 0 && best_g > 0.0) {
                    const double ym1 = ray_g[best_c - 1];
                    const double yp1 = ray_g[best_c + 1];
                    const double den = ym1 - 2.0 * best_g + yp1;
                    double dl = (std::abs(den) > 1e-6) ? (0.5 * (ym1 - yp1) / den) : 0.0;
                    dl = std::max(-0.5, std::min(0.5, dl));

                    ray_ok[i] = 1;
                    peak_vals[i] = best_g;
                    sub_radii[i] = r_start + (static_cast<double>(best_c + step_k) + dl) * dr;
                    valid_peaks.push_back(best_g);
                    ++ok_ray_cnt;
                }
            }
        }

        if (ok_ray_cnt < 40 || valid_peaks.size() < 30) {
            return false;
        }
        const double med_peak = quantile(valid_peaks, 0.5);
        if (med_peak < 4.5) {
            return false;
        }

        const double pk_thr = std::max(2.0, 0.30 * med_peak);
        std::vector<cv::Point2d> pts;
        std::vector<double> used_angles;
        pts.reserve(n_rays);
        used_angles.reserve(n_rays);

        for (int i = 0; i < n_rays; ++i) {
            if (ray_ok[i] == 0 || peak_vals[i] < pk_thr) {
                continue;
            }
            const double best_r = sub_radii[i];
            pts.emplace_back(cx + best_r * cos_a[i], cy + best_r * sin_a[i]);
            used_angles.push_back(angles[i]);
        }

        if (pts.size() < 36) {
            return false;
        }

        std::vector<unsigned char> mask(pts.size(), 1);
        double fcx = 0.0;
        double fcy = 0.0;
        double fr = 0.0;
        for (int iter = 0; iter < 4; ++iter) {
            std::vector<cv::Point2d> kept;
            kept.reserve(pts.size());
            for (size_t idx = 0; idx < pts.size(); ++idx) {
                if (mask[idx] != 0) {
                    kept.push_back(pts[idx]);
                }
            }
            if (kept.size() < 30 || !fitCircleTaubin(kept, fcx, fcy, fr)) {
                return false;
            }

            std::vector<double> kept_res;
            kept_res.reserve(kept.size());
            for (const auto& p : kept) {
                kept_res.push_back(std::hypot(p.x - fcx, p.y - fcy) - fr);
            }
            const double med_r = quantile(kept_res, 0.5);
            for (double& rv : kept_res) {
                rv = std::abs(rv - med_r);
            }
            const double mad_r = 1.4826 * quantile(std::move(kept_res), 0.5);
            const double lim = std::max(0.6, std::min(6.0, std::max(0.04 * fr, 3.0 * mad_r)));

            bool changed = false;
            for (size_t idx = 0; idx < pts.size(); ++idx) {
                const double res = std::hypot(pts[idx].x - fcx, pts[idx].y - fcy) - fr;
                const unsigned char nm = (std::abs(res - med_r) < lim) ? 1 : 0;
                if (nm != mask[idx]) {
                    mask[idx] = nm;
                    changed = true;
                }
            }
            if (!changed) {
                break;
            }
        }

        int inlier_cnt = 0;
        for (unsigned char m : mask) {
            if (m != 0) {
                ++inlier_cnt;
            }
        }
        if (inlier_cnt < 36) {
            return false;
        }
        if (fr < 4.0 || fr > static_cast<double>(std::min(w, h)) * 0.25) {
            return false;
        }
        if (fcx < 1.0 || fcx > static_cast<double>(w - 2) || fcy < 1.0 || fcy > static_cast<double>(h - 2)) {
            return false;
        }

        // 精定位轮次检查 360° 八扇区封闭性，抑制直线台阶边/划痕产生的单侧高梯度伪圆
        if (pass_idx == 1) {
            if (all_ib_pks.size() < 48) {
                return false;
            }
            const double p80_pk = quantile(all_ib_pks, 0.80);
            const double sec_thr = std::max(2.5, 0.28 * p80_pk);
            constexpr int n_sectors = 8;
            constexpr int rays_per_sec = n_rays / n_sectors;
            int valid_sec_cnt = 0;
            int closed_sec_cnt = 0;
            std::vector<double> sec_pks;
            sec_pks.reserve(rays_per_sec);

            for (int sec = 0; sec < n_sectors; ++sec) {
                sec_pks.clear();
                const int i0 = sec * rays_per_sec;
                const int i1 = i0 + rays_per_sec;
                for (int i = i0; i < i1; ++i) {
                    if (ray_in_bounds[i] != 0) {
                        sec_pks.push_back(ray_peak_all[i]);
                    }
                }
                if (static_cast<int>(sec_pks.size()) >= 8) {
                    ++valid_sec_cnt;
                    if (quantile(sec_pks, 0.5) >= sec_thr) {
                        ++closed_sec_cnt;
                    }
                }
            }
            if (valid_sec_cnt < 6 || closed_sec_cnt < valid_sec_cnt - 1) {
                return false;
            }
        }

        cx = fcx;
        cy = fcy;
        r_est = fr;
        final_pts = std::move(pts);
        final_angles = std::move(used_angles);
        final_inliers = std::move(mask);
        final_med_pk = med_peak;
    }

    // 统计最终几何拟合残差与象限分布覆盖率
    double sum_sq = 0.0;
    int inlier_cnt = 0;
    std::array<bool, 4> quad_hit = {false, false, false, false};
    for (size_t idx = 0; idx < final_pts.size(); ++idx) {
        if (final_inliers[idx] != 0) {
            const double err = std::hypot(final_pts[idx].x - cx, final_pts[idx].y - cy) - r_est;
            sum_sq += err * err;
            ++inlier_cnt;
            const int q = static_cast<int>(final_angles[idx] / (0.5 * kPi)) % 4;
            quad_hit[q] = true;
        }
    }
    int quad_cnt = 0;
    for (bool q : quad_hit) {
        if (q) {
            ++quad_cnt;
        }
    }
    const double rad_rms = std::sqrt(sum_sq / static_cast<double>(std::max(1, inlier_cnt)));
    const double rel_rms = rad_rms / r_est;
    const double inlier_ratio = static_cast<double>(inlier_cnt) / static_cast<double>(n_rays);
    if (quad_cnt < 3 || inlier_ratio < 0.50 || rad_rms > std::max(0.95, 0.085 * r_est)) {
        return false;
    }

    // 一阶平面去趋势双环验真（彻底免疫强光照渐变与镜头渐晕）
    const double r_in_max = std::max(1.5, r_est * 0.55);
    const double r_out_min = r_est * 1.45;
    const double r_out_max = r_est * 2.15;

    std::vector<double> in_vals;
    std::vector<double> in_dx;
    std::vector<double> in_dy;
    std::vector<double> out_raw;
    std::vector<double> out_dx;
    std::vector<double> out_dy;
    in_vals.reserve(1024);
    in_dx.reserve(1024);
    in_dy.reserve(1024);
    out_raw.reserve(2048);
    out_dx.reserve(2048);
    out_dy.reserve(2048);

    double s_xx = 0.0;
    double s_xy = 0.0;
    double s_x = 0.0;
    double s_yy = 0.0;
    double s_y = 0.0;
    double s_1 = 0.0;
    double s_vx = 0.0;
    double s_vy = 0.0;
    double s_v = 0.0;

    for (int py = 0; py < ph; ++py) {
        const float* row_ptr = patch.ptr<float>(py);
        const double dy = static_cast<double>(y0 + py) - cy;
        for (int px = 0; px < pw; ++px) {
            const double dx = static_cast<double>(x0 + px) - cx;
            const double d = std::hypot(dx, dy);
            const double val = static_cast<double>(row_ptr[px]);
            if (d <= r_in_max) {
                in_vals.push_back(val);
                in_dx.push_back(dx);
                in_dy.push_back(dy);
            } else if (d >= r_out_min && d <= r_out_max) {
                out_raw.push_back(val);
                out_dx.push_back(dx);
                out_dy.push_back(dy);
                s_xx += dx * dx;
                s_xy += dx * dy;
                s_x += dx;
                s_yy += dy * dy;
                s_y += dy;
                s_1 += 1.0;
                s_vx += val * dx;
                s_vy += val * dy;
                s_v += val;
            }
        }
    }
    if (in_vals.size() < 9 || out_raw.size() < 30) {
        return false;
    }

    const cv::Matx33d m_gram(
        s_xx, s_xy, s_x,
        s_xy, s_yy, s_y,
        s_x, s_y, s_1
    );
    const cv::Vec3d v_rhs(s_vx, s_vy, s_v);
    cv::Vec3d plane_coef;
    if (!cv::solve(m_gram, v_rhs, plane_coef, cv::DECOMP_SVD)) {
        plane_coef = cv::Vec3d(0.0, 0.0, quantile(out_raw, 0.5));
    }

    std::vector<double> out_res(out_raw.size());
    for (size_t idx = 0; idx < out_raw.size(); ++idx) {
        const double bg_pred = plane_coef[0] * out_dx[idx] + plane_coef[1] * out_dy[idx] + plane_coef[2];
        out_res[idx] = out_raw[idx] - bg_pred;
    }
    const double out_med_res = quantile(out_res, 0.5);
    for (double& rv : out_res) {
        rv = std::abs(rv - out_med_res);
    }
    const double out_mad = 1.4826 * quantile(std::move(out_res), 0.5);

    std::vector<double> in_net(in_vals.size());
    for (size_t idx = 0; idx < in_vals.size(); ++idx) {
        const double bg_pred = plane_coef[0] * in_dx[idx] + plane_coef[1] * in_dy[idx] + plane_coef[2];
        in_net[idx] = (in_vals[idx] - bg_pred) * static_cast<double>(pol);
    }
    const double contrast = quantile(in_net, 0.5);
    const double snr = contrast / std::max(1.0, out_mad);
    if (contrast < 8.0 || snr < 4.5) {
        return false;
    }

    // 抑制大尺度明暗阶跃边旁因一阶拟合斜坡虚高造成的假对比度
    const double plane_span = std::hypot(plane_coef[0], plane_coef[1]) * (2.0 * r_est);
    if (plane_span > 0.85 * contrast + 8.0) {
        return false;
    }

    if (final_med_pk < std::max(4.5, 0.16 * contrast)) {
        return false;
    }

    int core_hit = 0;
    const double core_gate = 0.35 * contrast;
    std::vector<double> in_dev(in_net.size());
    for (size_t idx = 0; idx < in_net.size(); ++idx) {
        if (in_net[idx] > core_gate) {
            ++core_hit;
        }
        in_dev[idx] = std::abs(in_net[idx] - contrast);
    }
    const double core_ok = static_cast<double>(core_hit) / static_cast<double>(in_net.size());
    const double in_mad = 1.4826 * quantile(std::move(in_dev), 0.5);
    if (core_ok < 0.80 || in_mad > std::max(0.20 * contrast, 1.5 * out_mad)) {
        return false;
    }

    // 正交十字粗臂上下文探测（纯加分与共识优先级，非拒绝门控）
    const double out_med_raw = quantile(std::move(out_raw), 0.5);
    const double arm_thr = std::max(6.0, 0.40 * contrast);
    auto countRayHits = [&](double base_ang, bool allow_tilt) -> bool {
        const std::array<double, 3> tilts = {0.0, -0.06, 0.06};
        const int n_tilt = allow_tilt ? 3 : 1;
        for (int ti = 0; ti < n_tilt; ++ti) {
            const double ang = base_ang + tilts[ti];
            const double dx_u = std::cos(ang);
            const double dy_u = std::sin(ang);
            int total_ib = 0;
            int total_pos = 0;
            for (int si = 0; si < 16; ++si) {
                const double dist = r_est * (25.0 + (23.0 * static_cast<double>(si)) / 15.0);
                const int sx = static_cast<int>(std::llround(cx + dx_u * dist));
                const int sy = static_cast<int>(std::llround(cy + dy_u * dist));
                if (sx >= 0 && sx < w && sy >= 0 && sy < h) {
                    ++total_ib;
                    const double val = static_cast<double>(mono8.at<unsigned char>(sy, sx));
                    if ((val - out_med_raw) * static_cast<double>(pol) > arm_thr) {
                        ++total_pos;
                    }
                }
            }
            if (total_ib >= 5 && (static_cast<double>(total_pos) / static_cast<double>(total_ib)) >= 0.60) {
                return true;
            }
        }
        return false;
    };

    int arm_hits = 0;
    for (int qi = 0; qi < 4; ++qi) {
        if (countRayHits(static_cast<double>(qi) * (0.5 * kPi), true)) {
            ++arm_hits;
        }
    }
    int diag_hits = 0;
    for (int qi = 0; qi < 4; ++qi) {
        if (countRayHits((static_cast<double>(qi) + 0.5) * (0.5 * kPi), false)) {
            ++diag_hits;
        }
    }

    out_cand.cx = cx;
    out_cand.cy = cy;
    out_cand.radius = r_est;
    out_cand.polarity = pol;
    out_cand.rad_rms = rad_rms;
    out_cand.rel_rms = rel_rms;
    out_cand.inlier_ratio = inlier_ratio;
    out_cand.contrast = contrast;
    out_cand.snr = snr;
    out_cand.arm_hits = arm_hits;
    out_cand.diag_hits = diag_hits;
    return true;
}

/**
 * @brief 多尺度倍频程 Top-Hat/Black-Hat 金字塔候选提取（无任何绝对灰度与像素半径硬阈值）
 */
void detectMarkerDotCandidates(
    const cv::Mat& mono8,
    std::vector<MarkerDotCandidate>& out_candidates
) {
    out_candidates.clear();
    if (mono8.empty() || mono8.type() != CV_8UC1) {
        return;
    }

    const int w = mono8.cols;
    const int h = mono8.rows;
    if (std::min(w, h) < 32) {
        return;
    }

    struct PyrLevel {
        int div = 1;
        int ksz = 21;
        double r_lo = 2.4;
        double r_hi = 8.5;
    };

    std::vector<PyrLevel> configs;
    if (std::min(w, h) <= 1536) {
        configs.push_back({1, 19, 4.0, 8.5});
    }
    configs.push_back({2, 21, 2.4, 8.5});
    configs.push_back({4, 23, 3.0, 9.5});
    configs.push_back({8, 23, 3.0, 9.5});
    configs.push_back({16, 25, 3.0, 10.5});
    configs.push_back({32, 25, 3.0, 11.0});

    // 构建 2 倍降采样面积平均金字塔
    std::vector<std::pair<int, cv::Mat>> pyr;
    pyr.emplace_back(1, mono8);
    cv::Mat curr = mono8;
    for (int d : {2, 4, 8, 16, 32}) {
        if (std::min(curr.cols, curr.rows) < 128) {
            break;
        }
        cv::Mat next;
        cv::resize(curr, next, cv::Size(curr.cols / 2, curr.rows / 2), 0.0, 0.0, cv::INTER_AREA);
        pyr.emplace_back(d, next);
        curr = next;
    }

    auto findPyr = [&](int div) -> const cv::Mat* {
        for (const auto& item : pyr) {
            if (item.first == div) {
                return &item.second;
            }
        }
        return nullptr;
    };

    std::vector<CoarseDotSeed> pos_seeds;
    std::vector<CoarseDotSeed> neg_seeds;

    for (const auto& cfg : configs) {
        const cv::Mat* lvl_img = findPyr(cfg.div);
        if (lvl_img == nullptr) {
            continue;
        }
        const int sw = lvl_img->cols;
        const int sh = lvl_img->rows;
        if (std::min(sw, sh) < cfg.ksz + 4) {
            continue;
        }

        cv::Mat sm;
        cv::GaussianBlur(*lvl_img, sm, cv::Size(3, 3), 0.9, 0.9, cv::BORDER_REPLICATE);
        const cv::Mat kernel = cv::getStructuringElement(cv::MORPH_RECT, cv::Size(cfg.ksz, cfg.ksz));

        cv::Mat tophat;
        cv::Mat blackhat;
        cv::morphologyEx(sm, tophat, cv::MORPH_TOPHAT, kernel);
        cv::morphologyEx(sm, blackhat, cv::MORPH_BLACKHAT, kernel);

        const double a_min = kPi * (cfg.r_lo * 0.65) * (cfg.r_lo * 0.65);
        const double a_max = kPi * (cfg.r_hi * 1.45) * (cfg.r_hi * 1.45);

        const std::array<std::pair<int, const cv::Mat*>, 2> polar_maps = {{
            {1, &tophat},
            {-1, &blackhat}
        }};

        for (const auto& pm : polar_maps) {
            const int pol = pm.first;
            const cv::Mat& rmap = *pm.second;

            std::vector<double> sub_vals;
            sub_vals.reserve(static_cast<size_t>((sh / 2 + 1) * (sw / 2 + 1)));
            double rmax = 0.0;
            for (int r = 0; r < sh; ++r) {
                const unsigned char* ptr = rmap.ptr<unsigned char>(r);
                for (int c = 0; c < sw; ++c) {
                    const double v = static_cast<double>(ptr[c]);
                    if (v > rmax) {
                        rmax = v;
                    }
                    if ((r & 1) == 0 && (c & 1) == 0) {
                        sub_vals.push_back(v);
                    }
                }
            }
            if (sub_vals.empty()) {
                continue;
            }
            const double p50 = quantile(sub_vals, 0.5);
            for (double& sv : sub_vals) {
                sv = std::abs(sv - p50);
            }
            const double mad = std::max(0.5, 1.4826 * quantile(std::move(sub_vals), 0.5));
            const double peak_above = rmax - p50;
            const double noise_floor = std::max(4.5, 5.5 * mad);
            if (peak_above < noise_floor) {
                continue;
            }

            std::vector<double> thrs;
            const std::array<double, 4> fracs = {0.20, 0.35, 0.50, 0.68};
            for (double frac : fracs) {
                const double t = p50 + std::max(noise_floor, peak_above * frac);
                if (t < p50 + peak_above * 0.96) {
                    if (thrs.empty() || std::abs(t - thrs.back()) > 0.5) {
                        thrs.push_back(t);
                    }
                }
            }

            std::vector<CoarseDotSeed>& dest = (pol > 0) ? pos_seeds : neg_seeds;
            for (double thr : thrs) {
                cv::Mat bw;
                cv::threshold(rmap, bw, thr - 1e-3, 255.0, cv::THRESH_BINARY);
                std::vector<std::vector<cv::Point>> contours;
                cv::findContours(bw, contours, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_SIMPLE);

                std::vector<CoarseDotSeed> lvl_cands;
                for (const auto& cnt : contours) {
                    const double area = cv::contourArea(cnt);
                    if (area < a_min || area > a_max) {
                        continue;
                    }
                    const double peri = cv::arcLength(cnt, true);
                    if (peri <= 0.0) {
                        continue;
                    }
                    const double circ = (4.0 * kPi * area) / (peri * peri);
                    if (circ < 0.58) {
                        continue;
                    }
                    cv::Point2f encl_c;
                    float encl_r = 0.0f;
                    cv::minEnclosingCircle(cnt, encl_c, encl_r);
                    const double r_eq = std::sqrt(area / kPi);
                    if (static_cast<double>(encl_r) > r_eq * 1.42) {
                        continue;
                    }

                    CoarseDotSeed seed;
                    seed.cx = (static_cast<double>(encl_c.x) + 0.5) * static_cast<double>(cfg.div) - 0.5;
                    seed.cy = (static_cast<double>(encl_c.y) + 0.5) * static_cast<double>(cfg.div) - 0.5;
                    seed.radius = r_eq * static_cast<double>(cfg.div);
                    seed.polarity = pol;
                    seed.circularity = circ;
                    lvl_cands.push_back(seed);
                }

                if (lvl_cands.size() > 30) {
                    std::sort(
                        lvl_cands.begin(),
                        lvl_cands.end(),
                        [](const CoarseDotSeed& a, const CoarseDotSeed& b) {
                            return a.circularity > b.circularity;
                        }
                    );
                    lvl_cands.resize(30);
                }

                for (const auto& sc : lvl_cands) {
                    bool merged = false;
                    for (auto& ex : dest) {
                        const double merge_tol = std::max(10.0, 0.6 * std::max(ex.radius, sc.radius));
                        if (std::hypot(ex.cx - sc.cx, ex.cy - sc.cy) < merge_tol) {
                            if (sc.circularity > ex.circularity) {
                                ex = sc;
                            }
                            merged = true;
                            break;
                        }
                    }
                    if (!merged) {
                        dest.push_back(sc);
                    }
                }
            }
        }
    }

    auto capSeeds = [](std::vector<CoarseDotSeed>& seeds) {
        if (seeds.size() > 48) {
            std::sort(
                seeds.begin(),
                seeds.end(),
                [](const CoarseDotSeed& a, const CoarseDotSeed& b) {
                    return a.circularity > b.circularity;
                }
            );
            seeds.resize(48);
        }
    };
    capSeeds(pos_seeds);
    capSeeds(neg_seeds);

    // 对正负极性粗候选逐一在原图分辨率下精修与物理验真
    std::vector<MarkerDotCandidate> verified;
    auto processSeeds = [&](const std::vector<CoarseDotSeed>& seeds) {
        for (const auto& sc : seeds) {
            MarkerDotCandidate cand;
            if (!refineAndVerifyCircle(mono8, sc.cx, sc.cy, sc.radius, sc.polarity, cand)) {
                continue;
            }
            bool merged = false;
            for (auto& ex : verified) {
                const double tol = std::max(8.0, 0.5 * std::max(ex.radius, cand.radius));
                if (ex.polarity == cand.polarity && std::hypot(ex.cx - cand.cx, ex.cy - cand.cy) < tol) {
                    if (cand.rad_rms < ex.rad_rms) {
                        ex = cand;
                    }
                    merged = true;
                    break;
                }
            }
            if (!merged) {
                verified.push_back(cand);
            }
        }
    };
    processSeeds(pos_seeds);
    processSeeds(neg_seeds);
    if (verified.empty()) {
        return;
    }

    // 计算全局结构主导极性（识别高亮/暗亮十字臂与背景对称性，无绝对阈值）
    const cv::Mat* stat_img = findPyr(4);
    if (stat_img == nullptr) {
        stat_img = &mono8;
    }
    std::vector<float> stat_vals;
    stat_vals.reserve(static_cast<size_t>(stat_img->total()));
    for (int r = 0; r < stat_img->rows; ++r) {
        const unsigned char* ptr = stat_img->ptr<unsigned char>(r);
        for (int c = 0; c < stat_img->cols; ++c) {
            stat_vals.push_back(static_cast<float>(ptr[c]));
        }
    }
    std::sort(stat_vals.begin(), stat_vals.end());
    auto sortedAt = [&](double frac) -> double {
        const double pos = frac * static_cast<double>(stat_vals.size() - 1);
        const size_t lo = static_cast<size_t>(std::floor(pos));
        const size_t hi = static_cast<size_t>(std::ceil(pos));
        const double w_lerp = pos - static_cast<double>(lo);
        return static_cast<double>(stat_vals[lo]) * (1.0 - w_lerp) + static_cast<double>(stat_vals[hi]) * w_lerp;
    };
    const double p2 = sortedAt(0.02);
    const double p50_g = sortedAt(0.50);
    const double p98 = sortedAt(0.98);
    const double hi_tail = p98 - p50_g;
    const double lo_tail = p50_g - p2;

    int dom_pol = 0;
    if (hi_tail > std::max(12.0, lo_tail * 1.6)) {
        dom_pol = 1;
    } else if (lo_tail > std::max(12.0, hi_tail * 1.6)) {
        dom_pol = -1;
    }

    for (auto& cand : verified) {
        double pol_bonus = 0.0;
        if (dom_pol != 0) {
            pol_bonus = (cand.polarity == dom_pol) ? 6.0 : -4.0;
        }
        double arm_bonus = 0.0;
        if (cand.arm_hits >= 2 && cand.diag_hits == 0) {
            arm_bonus = 10.0 + 2.0 * static_cast<double>(cand.arm_hits);
        } else if (cand.arm_hits == 1 && cand.diag_hits == 0) {
            arm_bonus = 3.0;
        }
        const double size_bonus = 3.5 * std::log(std::max(4.0, cand.radius));
        const double qual_bonus = 4.0 * cand.inlier_ratio - 25.0 * cand.rel_rms + std::min(4.0, 0.15 * cand.snr);
        cand.score = pol_bonus + arm_bonus + size_bonus + qual_bonus;
    }

    std::sort(
        verified.begin(),
        verified.end(),
        [](const MarkerDotCandidate& a, const MarkerDotCandidate& b) {
            return a.score > b.score;
        }
    );
    out_candidates = std::move(verified);
}

/**
 * @brief 最小二乘 SVD 求解 2x3 像素->轴仿射矩阵 [X; Y] = M * [u; v; 1] 及物理指标分解
 */
bool solveAffineModelFromInliers(
    const std::vector<std::pair<int, MarkerDotCandidate>>& inliers,
    const std::vector<Point2D>& axis_pts,
    double radius_seed,
    AffineConsensusModel& out_model
) {
    const int n = static_cast<int>(inliers.size());
    if (n < 4) {
        return false;
    }

    cv::Mat A(2 * n, 6, CV_64F);
    cv::Mat B(2 * n, 1, CV_64F);
    for (int i = 0; i < n; ++i) {
        const auto& c = inliers[i].second;
        const auto& ax = axis_pts[inliers[i].first];
        A.at<double>(2 * i, 0) = c.cx;
        A.at<double>(2 * i, 1) = c.cy;
        A.at<double>(2 * i, 2) = 1.0;
        A.at<double>(2 * i, 3) = 0.0;
        A.at<double>(2 * i, 4) = 0.0;
        A.at<double>(2 * i, 5) = 0.0;
        B.at<double>(2 * i, 0) = ax.x;

        A.at<double>(2 * i + 1, 0) = 0.0;
        A.at<double>(2 * i + 1, 1) = 0.0;
        A.at<double>(2 * i + 1, 2) = 0.0;
        A.at<double>(2 * i + 1, 3) = c.cx;
        A.at<double>(2 * i + 1, 4) = c.cy;
        A.at<double>(2 * i + 1, 5) = 1.0;
        B.at<double>(2 * i + 1, 0) = ax.y;
    }

    cv::Mat X;
    if (!cv::solve(A, B, X, cv::DECOMP_SVD)) {
        return false;
    }

    cv::Mat M(2, 3, CV_64F);
    M.at<double>(0, 0) = X.at<double>(0, 0);
    M.at<double>(0, 1) = X.at<double>(1, 0);
    M.at<double>(0, 2) = X.at<double>(2, 0);
    M.at<double>(1, 0) = X.at<double>(3, 0);
    M.at<double>(1, 1) = X.at<double>(4, 0);
    M.at<double>(1, 2) = X.at<double>(5, 0);

    const double m00 = M.at<double>(0, 0);
    const double m01 = M.at<double>(0, 1);
    const double m02 = M.at<double>(0, 2);
    const double m10 = M.at<double>(1, 0);
    const double m11 = M.at<double>(1, 1);
    const double m12 = M.at<double>(1, 2);

    const double sx_um = std::hypot(m00, m10) * 1000.0;
    const double sy_um = std::hypot(m01, m11) * 1000.0;
    if (!std::isfinite(sx_um) || !std::isfinite(sy_um) || sx_um < 0.05 || sy_um < 0.05) {
        return false;
    }

    const double ar = sx_um / sy_um;
    if (ar < 0.90 || ar > 1.10) {
        return false;
    }

    const double det = m00 * m11 - m01 * m10;
    if (std::abs(det) < 1e-18 || !std::isfinite(det)) {
        return false;
    }

    // 通过两正交列向量夹角精确计算正交剪切偏角，彻底避免角度跨 ±180° 跳变
    const double norm_x = std::hypot(m00, m10);
    const double norm_y = std::hypot(m01, m11);
    const double cos_phi = std::max(-1.0, std::min(1.0, (m00 * m01 + m10 * m11) / (norm_x * norm_y)));
    const double skew_deg = std::acos(cos_phi) * (180.0 / kPi) - 90.0;
    if (!std::isfinite(skew_deg) || std::abs(skew_deg) > 3.0) {
        return false;
    }

    cv::Mat M_inv;
    cv::invertAffineTransform(M, M_inv);
    if (M_inv.empty() || M_inv.rows != 2 || M_inv.cols != 3) {
        return false;
    }

    const double inv00 = M_inv.at<double>(0, 0);
    const double inv01 = M_inv.at<double>(0, 1);
    const double inv02 = M_inv.at<double>(0, 2);
    const double inv10 = M_inv.at<double>(1, 0);
    const double inv11 = M_inv.at<double>(1, 1);
    const double inv12 = M_inv.at<double>(1, 2);

    double sum_sq_um = 0.0;
    double max_um = 0.0;
    double sum_sq_px = 0.0;
    double max_px = 0.0;
    double arm_sum = 0.0;

    for (const auto& item : inliers) {
        const auto& c = item.second;
        const auto& ax = axis_pts[item.first];

        const double pred_x = m00 * c.cx + m01 * c.cy + m02;
        const double pred_y = m10 * c.cx + m11 * c.cy + m12;
        const double err_um = std::hypot(pred_x - ax.x, pred_y - ax.y) * 1000.0;
        sum_sq_um += err_um * err_um;
        max_um = std::max(max_um, err_um);

        const double pred_u = inv00 * ax.x + inv01 * ax.y + inv02;
        const double pred_v = inv10 * ax.x + inv11 * ax.y + inv12;
        const double err_px = std::hypot(pred_u - c.cx, pred_v - c.cy);
        sum_sq_px += err_px * err_px;
        max_px = std::max(max_px, err_px);

        arm_sum += static_cast<double>(c.arm_hits);
    }

    if (!std::isfinite(max_px) || max_px > 10.0) {
        return false;
    }

    out_model.m_pix2axis = M;
    out_model.m_axis2pix = M_inv;
    out_model.inliers = inliers;
    out_model.pixel_scale_x_um = sx_um;
    out_model.pixel_scale_y_um = sy_um;
    out_model.aspect_ratio = ar;
    out_model.rotation_deg = std::atan2(m10, m00) * (180.0 / kPi);
    out_model.skew_deg = skew_deg;
    out_model.rms_um = std::sqrt(sum_sq_um / static_cast<double>(n));
    out_model.max_um = max_um;
    out_model.rms_px = std::sqrt(sum_sq_px / static_cast<double>(n));
    out_model.max_px = max_px;
    out_model.avg_arm_hits = arm_sum / static_cast<double>(n);
    out_model.radius_seed = radius_seed;
    out_model.has_arm_support = (out_model.avg_arm_hits >= 1.5);
    return true;
}

bool isBetterConsensus(const AffineConsensusModel& cand, const AffineConsensusModel& cur) {
    if (cand.has_arm_support != cur.has_arm_support) {
        return cand.has_arm_support;
    }
    if (cand.inliers.size() != cur.inliers.size()) {
        return cand.inliers.size() > cur.inliers.size();
    }
    const long long cb = std::llround(cand.radius_seed / 5.0);
    const long long kb = std::llround(cur.radius_seed / 5.0);
    if (cb != kb) {
        return cb > kb;
    }
    return cand.rms_px < cur.rms_px;
}

std::string getCurrentTimeString() {
    auto now = std::chrono::system_clock::now();
    std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::tm tm_buf;
#ifdef _WIN32
    localtime_s(&tm_buf, &t);
#else
    localtime_r(&t, &tm_buf);
#endif
    std::ostringstream oss;
    oss << std::put_time(&tm_buf, "%Y-%m-%d %H:%M:%S");
    return oss.str();
}

} // namespace

Status AxisPixelCalibrationModule::detectMarkerDot(
    const cv::Mat& mono8,
    Point2D& dot_center,
    double& dot_radius
) {
    if (mono8.empty() || mono8.type() != CV_8UC1) {
        return Status::Error(ErrorCode::ImageFormatMismatch, "输入图像为空或非 Mono8 格式");
    }

    std::vector<MarkerDotCandidate> cands;
    detectMarkerDotCandidates(mono8, cands);
    if (cands.empty()) {
        return Status::Error(ErrorCode::FeatureNotFound, "未能在图像中提取到有效微标圆（目标缺失或已超出视野）");
    }

    dot_center = Point2D(cands[0].cx, cands[0].cy);
    dot_radius = cands[0].radius;
    return Status::OK();
}

Status AxisPixelCalibrationModule::calibratePoints(
    const std::vector<cv::Mat>& mono8_images,
    const std::vector<Point2D>& axis_pts,
    const std::string& objective_id,
    AxisPixelCalibResult& result,
    cv::Mat& diagnostic_bgr,
    int diag_w,
    int diag_h
) {
    const int n_frames = static_cast<int>(mono8_images.size());
    if (n_frames < 4) {
        return Status::Error(ErrorCode::InvalidParam, "多点标定至少需要输入 4 张图像");
    }
    if (static_cast<int>(axis_pts.size()) != n_frames) {
        return Status::Error(ErrorCode::InvalidParam, "图像数量与物理轴坐标点数量不一致");
    }

    const int img_w = mono8_images[0].cols;
    const int img_h = mono8_images[0].rows;
    if (img_w <= 0 || img_h <= 0) {
        return Status::Error(ErrorCode::ImageEmpty, "输入图像尺寸无效");
    }

    for (int i = 0; i < n_frames; ++i) {
        if (mono8_images[i].empty() || mono8_images[i].type() != CV_8UC1) {
            return Status::Error(ErrorCode::ImageFormatMismatch, "存在空图像或非 Mono8 格式图像");
        }
        if (mono8_images[i].cols != img_w || mono8_images[i].rows != img_h) {
            return Status::Error(ErrorCode::ImageFormatMismatch, "输入图像序列尺寸不一致");
        }
        if (!std::isfinite(axis_pts[i].x) || !std::isfinite(axis_pts[i].y)) {
            return Status::Error(ErrorCode::InvalidParam, "存在非法 NaN 或无穷轴坐标");
        }
    }

    result = AxisPixelCalibResult();
    result.timestamp = getCurrentTimeString();
    result.objective_id = objective_id;

    // 1. 多核并行提取所有视野的多尺度圆候选列表
    std::vector<std::vector<MarkerDotCandidate>> frame_cands(n_frames);
    cv::parallel_for_(cv::Range(0, n_frames), [&](const cv::Range& range) {
        for (int i = range.start; i < range.end; ++i) {
            detectMarkerDotCandidates(mono8_images[i], frame_cands[i]);
            if (frame_cands[i].size() > 8) {
                frame_cands[i].resize(8);
            }
        }
    });

    int valid_frame_count = 0;
    for (int i = 0; i < n_frames; ++i) {
        if (!frame_cands[i].empty()) {
            ++valid_frame_count;
        }
    }
    if (valid_frame_count < 4) {
        return Status::Error(ErrorCode::FeatureNotFound, "有效包含标定圆的图像不足 4 张，无法构建跨帧仿射标定模型");
    }

    // 2. 分极性 + 分半径聚类 + 确定性三元组仿射共识投票（自动兼容超视野缺失帧）
    bool has_best = false;
    AffineConsensusModel best_model;
    const std::array<int, 2> polarities = {1, -1};

    for (int pol : polarities) {
        struct PolarFrame {
            int frame_idx = 0;
            std::vector<MarkerDotCandidate> cands;
        };
        std::vector<PolarFrame> pf;
        std::vector<double> raw_radii;

        for (int i = 0; i < n_frames; ++i) {
            PolarFrame item;
            item.frame_idx = i;
            for (const auto& c : frame_cands[i]) {
                if (c.polarity == pol) {
                    item.cands.push_back(c);
                }
            }
            if (!item.cands.empty()) {
                for (size_t k = 0; k < std::min<size_t>(3, item.cands.size()); ++k) {
                    raw_radii.push_back(item.cands[k].radius);
                }
                pf.push_back(std::move(item));
            }
        }
        if (pf.size() < 4 || raw_radii.empty()) {
            continue;
        }

        std::sort(raw_radii.begin(), raw_radii.end(), std::greater<double>());
        std::vector<double> r_seeds;
        for (double rv : raw_radii) {
            bool dup = false;
            for (double ex : r_seeds) {
                if (std::abs(rv - ex) <= std::max(1.2, 0.10 * ex)) {
                    dup = true;
                    break;
                }
            }
            if (!dup) {
                r_seeds.push_back(rv);
            }
        }

        for (double r_seed : r_seeds) {
            const double r_tol = std::max(2.5, 0.25 * r_seed);
            std::vector<PolarFrame> matched_pf;
            for (const auto& item : pf) {
                PolarFrame sub;
                sub.frame_idx = item.frame_idx;
                for (const auto& c : item.cands) {
                    if (std::abs(c.radius - r_seed) <= r_tol) {
                        sub.cands.push_back(c);
                    }
                }
                if (!sub.cands.empty()) {
                    matched_pf.push_back(std::move(sub));
                }
            }
            if (matched_pf.size() < 4) {
                continue;
            }

            // 按轴坐标张角面积降序选取最具几何刚性的非共线三帧组合
            struct TripleItem {
                int i = 0;
                int j = 0;
                int k = 0;
                double area2 = 0.0;
            };
            std::vector<TripleItem> triples;
            const int n_m = static_cast<int>(matched_pf.size());
            for (int i = 0; i < n_m; ++i) {
                const auto& ai = axis_pts[matched_pf[i].frame_idx];
                for (int j = i + 1; j < n_m; ++j) {
                    const auto& aj = axis_pts[matched_pf[j].frame_idx];
                    for (int k = j + 1; k < n_m; ++k) {
                        const auto& ak = axis_pts[matched_pf[k].frame_idx];
                        const double area2 = std::abs(
                            (aj.x - ai.x) * (ak.y - ai.y) - (ak.x - ai.x) * (aj.y - ai.y)
                        );
                        if (area2 > 1e-4) {
                            triples.push_back({i, j, k, area2});
                        }
                    }
                }
            }
            if (triples.empty()) {
                continue;
            }
            std::sort(
                triples.begin(),
                triples.end(),
                [](const TripleItem& a, const TripleItem& b) {
                    return a.area2 > b.area2;
                }
            );
            if (triples.size() > 60) {
                triples.resize(60);
            }

            const double match_tol_px = std::max(15.0, 0.8 * r_seed);
            for (const auto& tr : triples) {
                const auto& list_i = matched_pf[tr.i].cands;
                const auto& list_j = matched_pf[tr.j].cands;
                const auto& list_k = matched_pf[tr.k].cands;
                const size_t ni_c = std::min<size_t>(2, list_i.size());
                const size_t nj_c = std::min<size_t>(2, list_j.size());
                const size_t nk_c = std::min<size_t>(2, list_k.size());

                const auto& axi = axis_pts[matched_pf[tr.i].frame_idx];
                const auto& axj = axis_pts[matched_pf[tr.j].frame_idx];
                const auto& axk = axis_pts[matched_pf[tr.k].frame_idx];

                for (size_t ci_idx = 0; ci_idx < ni_c; ++ci_idx) {
                    for (size_t cj_idx = 0; cj_idx < nj_c; ++cj_idx) {
                        for (size_t ck_idx = 0; ck_idx < nk_c; ++ck_idx) {
                            const cv::Point2f src_ax[3] = {
                                cv::Point2f(static_cast<float>(axi.x), static_cast<float>(axi.y)),
                                cv::Point2f(static_cast<float>(axj.x), static_cast<float>(axj.y)),
                                cv::Point2f(static_cast<float>(axk.x), static_cast<float>(axk.y))
                            };
                            const cv::Point2f dst_px[3] = {
                                cv::Point2f(static_cast<float>(list_i[ci_idx].cx), static_cast<float>(list_i[ci_idx].cy)),
                                cv::Point2f(static_cast<float>(list_j[cj_idx].cx), static_cast<float>(list_j[cj_idx].cy)),
                                cv::Point2f(static_cast<float>(list_k[ck_idx].cx), static_cast<float>(list_k[ck_idx].cy))
                            };
                            const cv::Mat M_a2p = cv::getAffineTransform(src_ax, dst_px);
                            const double a00 = M_a2p.at<double>(0, 0);
                            const double a01 = M_a2p.at<double>(0, 1);
                            const double a02 = M_a2p.at<double>(0, 2);
                            const double a10 = M_a2p.at<double>(1, 0);
                            const double a11 = M_a2p.at<double>(1, 1);
                            const double a12 = M_a2p.at<double>(1, 2);
                            const double sx_p = std::hypot(a00, a10);
                            const double sy_p = std::hypot(a01, a11);
                            if (sx_p < 1e-3 || sy_p < 1e-3) {
                                continue;
                            }
                            const double ar_init = sx_p / sy_p;
                            if (ar_init < 0.85 || ar_init > 1.15) {
                                continue;
                            }

                            std::vector<std::pair<int, MarkerDotCandidate>> inliers;
                            inliers.reserve(n_frames);
                            for (const auto& item : matched_pf) {
                                const auto& ax = axis_pts[item.frame_idx];
                                const double pu = a00 * ax.x + a01 * ax.y + a02;
                                const double pv = a10 * ax.x + a11 * ax.y + a12;
                                double best_err = match_tol_px;
                                int best_idx = -1;
                                for (int idx_c = 0; idx_c < static_cast<int>(item.cands.size()); ++idx_c) {
                                    const double e = std::hypot(item.cands[idx_c].cx - pu, item.cands[idx_c].cy - pv);
                                    if (e < best_err) {
                                        best_err = e;
                                        best_idx = idx_c;
                                    }
                                }
                                if (best_idx >= 0) {
                                    inliers.emplace_back(item.frame_idx, item.cands[best_idx]);
                                }
                            }
                            if (inliers.size() < 4) {
                                continue;
                            }

                            AffineConsensusModel model;
                            if (!solveAffineModelFromInliers(inliers, axis_pts, r_seed, model)) {
                                continue;
                            }

                            // 引导窄带补提：对预测落在画面内的缺失帧，精准定向重提同极性圆
                            if (static_cast<int>(model.inliers.size()) < n_frames) {
                                std::vector<bool> hit_frame(n_frames, false);
                                for (const auto& it : model.inliers) {
                                    hit_frame[it.first] = true;
                                }
                                const double margin_px = std::max(10.0, 0.5 * r_seed);
                                const double guide_tol = std::max(12.0, 0.6 * r_seed);
                                bool added = false;
                                std::vector<std::pair<int, MarkerDotCandidate>> rescued_inliers = model.inliers;

                                for (int fi = 0; fi < n_frames; ++fi) {
                                    if (hit_frame[fi]) {
                                        continue;
                                    }
                                    const double pu = model.m_axis2pix.at<double>(0, 0) * axis_pts[fi].x +
                                                      model.m_axis2pix.at<double>(0, 1) * axis_pts[fi].y +
                                                      model.m_axis2pix.at<double>(0, 2);
                                    const double pv = model.m_axis2pix.at<double>(1, 0) * axis_pts[fi].x +
                                                      model.m_axis2pix.at<double>(1, 1) * axis_pts[fi].y +
                                                      model.m_axis2pix.at<double>(1, 2);
                                    if (pu < margin_px || pu > static_cast<double>(img_w) - margin_px ||
                                        pv < margin_px || pv > static_cast<double>(img_h) - margin_px) {
                                        continue;
                                    }
                                    MarkerDotCandidate rescued;
                                    if (refineAndVerifyCircle(mono8_images[fi], pu, pv, r_seed, pol, rescued)) {
                                        if (std::abs(rescued.radius - r_seed) <= r_tol &&
                                            std::hypot(rescued.cx - pu, rescued.cy - pv) < guide_tol) {
                                            rescued_inliers.emplace_back(fi, rescued);
                                            added = true;
                                        }
                                    }
                                }

                                if (added) {
                                    AffineConsensusModel upgraded;
                                    if (solveAffineModelFromInliers(rescued_inliers, axis_pts, r_seed, upgraded)) {
                                        model = std::move(upgraded);
                                    }
                                }
                            }

                            // 防栅格混叠拦截：若未命中主帧高置信大圆（如 20X M0）且当前解无十字臂支撑又未覆盖大部分视野，直接拦截假解
                            std::vector<bool> final_hit(n_frames, false);
                            double r_sum = 0.0;
                            for (const auto& it : model.inliers) {
                                final_hit[it.first] = true;
                                r_sum += it.second.radius;
                            }
                            const double r_mean = r_sum / static_cast<double>(model.inliers.size());
                            bool has_unhit_bigger_dot = false;
                            for (int fi = 0; fi < n_frames; ++fi) {
                                if (final_hit[fi]) {
                                    continue;
                                }
                                for (const auto& cand : frame_cands[fi]) {
                                    if (cand.snr >= 10.0 && cand.radius > 1.55 * r_mean) {
                                        has_unhit_bigger_dot = true;
                                        break;
                                    }
                                }
                                if (has_unhit_bigger_dot) {
                                    break;
                                }
                            }
                            if (has_unhit_bigger_dot &&
                                model.avg_arm_hits < 1.0 &&
                                static_cast<double>(model.inliers.size()) < 0.7 * static_cast<double>(n_frames)) {
                                continue;
                            }

                            if (!has_best || isBetterConsensus(model, best_model)) {
                                best_model = std::move(model);
                                has_best = true;
                            }
                        }
                    }
                }
            }
        }
    }

    if (!has_best) {
        return Status::Error(ErrorCode::FittingFailed, "未能找到符合物理约束的跨帧同特征仿射标定模型（可能存在步长失配或超视野无圆帧过多）");
    }

    // 3. 按原始图像序号升序填充最终有效标定点与物理统计指标
    std::sort(
        best_model.inliers.begin(),
        best_model.inliers.end(),
        [](const std::pair<int, MarkerDotCandidate>& a, const std::pair<int, MarkerDotCandidate>& b) {
            return a.first < b.first;
        }
    );

    result.m_pix2axis = best_model.m_pix2axis.clone();
    result.m_axis2pix = best_model.m_axis2pix.clone();
    result.pixel_scale_x_um = best_model.pixel_scale_x_um;
    result.pixel_scale_y_um = best_model.pixel_scale_y_um;
    result.pixel_scale_mean_um = 0.5 * (best_model.pixel_scale_x_um + best_model.pixel_scale_y_um);
    result.aspect_ratio = best_model.aspect_ratio;
    result.rotation_angle_deg = best_model.rotation_deg;
    result.orthogonality_skew_deg = best_model.skew_deg;
    result.rms_residual_um = best_model.rms_um;
    result.max_residual_um = best_model.max_um;
    result.rms_residual_px = best_model.rms_px;
    result.max_residual_px = best_model.max_px;

    const double m00 = result.m_pix2axis.at<double>(0, 0);
    const double m01 = result.m_pix2axis.at<double>(0, 1);
    const double m02 = result.m_pix2axis.at<double>(0, 2);
    const double m10 = result.m_pix2axis.at<double>(1, 0);
    const double m11 = result.m_pix2axis.at<double>(1, 1);
    const double m12 = result.m_pix2axis.at<double>(1, 2);
    const double inv00 = result.m_axis2pix.at<double>(0, 0);
    const double inv01 = result.m_axis2pix.at<double>(0, 1);
    const double inv02 = result.m_axis2pix.at<double>(0, 2);
    const double inv10 = result.m_axis2pix.at<double>(1, 0);
    const double inv11 = result.m_axis2pix.at<double>(1, 1);
    const double inv12 = result.m_axis2pix.at<double>(1, 2);

    result.points.resize(best_model.inliers.size());
    for (size_t k = 0; k < best_model.inliers.size(); ++k) {
        const int idx = best_model.inliers[k].first;
        const auto& c = best_model.inliers[k].second;
        const auto& ax = axis_pts[idx];

        const double pred_x = m00 * c.cx + m01 * c.cy + m02;
        const double pred_y = m10 * c.cx + m11 * c.cy + m12;
        const double err_um = std::hypot(pred_x - ax.x, pred_y - ax.y) * 1000.0;

        const double pred_u = inv00 * ax.x + inv01 * ax.y + inv02;
        const double pred_v = inv10 * ax.x + inv11 * ax.y + inv12;
        const double err_px = std::hypot(pred_u - c.cx, pred_v - c.cy);

        result.points[k].index = idx;
        result.points[k].pixel = Point2D(c.cx, c.cy);
        result.points[k].axis = ax;
        result.points[k].dot_radius = c.radius;
        result.points[k].residual_um = err_um;
        result.points[k].residual_px = err_px;
    }

    // 4. 仅当要求输出诊断图尺寸有效时才执行渲染
    if (diag_w > 0 && diag_h > 0) {
        renderDiagnostic(mono8_images, result, diagnostic_bgr, diag_w, diag_h);
    } else {
        diagnostic_bgr.release();
    }

    return Status::OK();
}

Status AxisPixelCalibrationModule::calibrateGrid(
    const std::vector<cv::Mat>& mono8_images,
    const AxisPixelGridConfig& config,
    AxisPixelCalibResult& result,
    cv::Mat& diagnostic_bgr,
    int diag_w,
    int diag_h
) {
    if (mono8_images.size() != 9) {
        return Status::Error(ErrorCode::InvalidParam, "9点标定必须输入恰好 9 张图像");
    }
    if (config.step_size_mm <= 0.0) {
        return Status::Error(ErrorCode::InvalidParam, "标定步长 step_size_mm 必须大于 0");
    }

    // 9 点走位拓扑轨迹 (Mark_0 ~ Mark_8)
    static const int grid_dx[9] = {  0, -1, -1,  0, +1, +1, +1,  0, -1 };
    static const int grid_dy[9] = {  0,  0, +1, +1, +1,  0, -1, -1, -1 };

    std::vector<Point2D> axis_pts(9);
    for (int i = 0; i < 9; ++i) {
        const double ax = config.initial_axis_x + grid_dx[i] * config.step_size_mm * config.axis_direction_x;
        const double ay = config.initial_axis_y + grid_dy[i] * config.step_size_mm * config.axis_direction_y;
        axis_pts[i] = Point2D(ax, ay);
    }

    Status st = calibratePoints(mono8_images, axis_pts, config.objective_id, result, diagnostic_bgr, diag_w, diag_h);
    if (!st.ok()) {
        return st;
    }

    result.initial_axis_x = config.initial_axis_x;
    result.initial_axis_y = config.initial_axis_y;
    result.step_size_mm = config.step_size_mm;

    return Status::OK();
}

Point2D AxisPixelCalibrationModule::transformPixelToAxis(
    const AxisPixelCalibResult& calib,
    const Point2D& pixel_pt
) {
    if (calib.m_pix2axis.empty() || calib.m_pix2axis.rows != 2 || calib.m_pix2axis.cols != 3) {
        return Point2D(0.0, 0.0);
    }
    const double m00 = calib.m_pix2axis.at<double>(0, 0);
    const double m01 = calib.m_pix2axis.at<double>(0, 1);
    const double m02 = calib.m_pix2axis.at<double>(0, 2);
    const double m10 = calib.m_pix2axis.at<double>(1, 0);
    const double m11 = calib.m_pix2axis.at<double>(1, 1);
    const double m12 = calib.m_pix2axis.at<double>(1, 2);

    const double x = m00 * pixel_pt.x + m01 * pixel_pt.y + m02;
    const double y = m10 * pixel_pt.x + m11 * pixel_pt.y + m12;
    return Point2D(x, y);
}

Point2D AxisPixelCalibrationModule::transformAxisToPixel(
    const AxisPixelCalibResult& calib,
    const Point2D& axis_pt
) {
    if (calib.m_axis2pix.empty() || calib.m_axis2pix.rows != 2 || calib.m_axis2pix.cols != 3) {
        return Point2D(0.0, 0.0);
    }
    const double inv00 = calib.m_axis2pix.at<double>(0, 0);
    const double inv01 = calib.m_axis2pix.at<double>(0, 1);
    const double inv02 = calib.m_axis2pix.at<double>(0, 2);
    const double inv10 = calib.m_axis2pix.at<double>(1, 0);
    const double inv11 = calib.m_axis2pix.at<double>(1, 1);
    const double inv12 = calib.m_axis2pix.at<double>(1, 2);

    const double u = inv00 * axis_pt.x + inv01 * axis_pt.y + inv02;
    const double v = inv10 * axis_pt.x + inv11 * axis_pt.y + inv12;
    return Point2D(u, v);
}

Status AxisPixelCalibrationModule::saveCalibrationJson(
    const std::string& filepath,
    const AxisPixelCalibResult& result
) {
    if (filepath.empty()) {
        return Status::Error(ErrorCode::InvalidParam, "保存文件路径为空");
    }
    if (result.m_pix2axis.empty() || result.m_axis2pix.empty()) {
        return Status::Error(ErrorCode::InvalidParam, "标定结果矩阵为空，无法保存");
    }

    std::ostringstream oss;
    oss << std::fixed << std::setprecision(8);
    oss << "{\n";
    oss << "  \"version\": \"" << result.version << "\",\n";
    oss << "  \"calibration_type\": \"AxisPixel_9Point\",\n";
    oss << "  \"timestamp\": \"" << result.timestamp << "\",\n";
    oss << "  \"objective_id\": \"" << result.objective_id << "\",\n";

    oss << "  \"nominal_parameters\": {\n";
    oss << "    \"initial_axis_x\": " << result.initial_axis_x << ",\n";
    oss << "    \"initial_axis_y\": " << result.initial_axis_y << ",\n";
    oss << "    \"step_size_mm\": " << result.step_size_mm << "\n";
    oss << "  },\n";

    oss << "  \"physical_metrics\": {\n";
    oss << "    \"pixel_scale_x_um\": " << result.pixel_scale_x_um << ",\n";
    oss << "    \"pixel_scale_y_um\": " << result.pixel_scale_y_um << ",\n";
    oss << "    \"pixel_scale_mean_um\": " << result.pixel_scale_mean_um << ",\n";
    oss << "    \"aspect_ratio\": " << result.aspect_ratio << ",\n";
    oss << "    \"rotation_angle_deg\": " << result.rotation_angle_deg << ",\n";
    oss << "    \"orthogonality_skew_deg\": " << result.orthogonality_skew_deg << "\n";
    oss << "  },\n";

    oss << "  \"accuracy_metrics\": {\n";
    oss << "    \"rms_reprojection_error_um\": " << result.rms_residual_um << ",\n";
    oss << "    \"max_reprojection_error_um\": " << result.max_residual_um << ",\n";
    oss << "    \"rms_reprojection_error_px\": " << result.rms_residual_px << ",\n";
    oss << "    \"max_reprojection_error_px\": " << result.max_residual_px << "\n";
    oss << "  },\n";

    auto formatMatVal = [](double v) -> std::string {
        std::ostringstream ss;
        ss << std::scientific << std::setprecision(16) << v;
        return ss.str();
    };

    oss << "  \"matrices\": {\n";
    oss << "    \"pixel_to_axis\": [\n";
    oss << "      [" << formatMatVal(result.m_pix2axis.at<double>(0, 0)) << ", " << formatMatVal(result.m_pix2axis.at<double>(0, 1)) << ", " << formatMatVal(result.m_pix2axis.at<double>(0, 2)) << "],\n";
    oss << "      [" << formatMatVal(result.m_pix2axis.at<double>(1, 0)) << ", " << formatMatVal(result.m_pix2axis.at<double>(1, 1)) << ", " << formatMatVal(result.m_pix2axis.at<double>(1, 2)) << "]\n";
    oss << "    ],\n";
    oss << "    \"axis_to_pixel\": [\n";
    oss << "      [" << formatMatVal(result.m_axis2pix.at<double>(0, 0)) << ", " << formatMatVal(result.m_axis2pix.at<double>(0, 1)) << ", " << formatMatVal(result.m_axis2pix.at<double>(0, 2)) << "],\n";
    oss << "      [" << formatMatVal(result.m_axis2pix.at<double>(1, 0)) << ", " << formatMatVal(result.m_axis2pix.at<double>(1, 1)) << ", " << formatMatVal(result.m_axis2pix.at<double>(1, 2)) << "]\n";
    oss << "    ]\n";
    oss << "  },\n";

    oss << "  \"calibrated_points\": [\n";
    for (size_t i = 0; i < result.points.size(); ++i) {
        const auto& p = result.points[i];
        oss << "    {\n";
        oss << "      \"index\": " << p.index << ",\n";
        oss << "      \"pixel\": [" << p.pixel.x << ", " << p.pixel.y << "],\n";
        oss << "      \"axis\": [" << p.axis.x << ", " << p.axis.y << "],\n";
        oss << "      \"dot_radius_px\": " << p.dot_radius << ",\n";
        oss << "      \"residual_um\": " << p.residual_um << ",\n";
        oss << "      \"residual_px\": " << p.residual_px << "\n";
        oss << "    }" << (i + 1 < result.points.size() ? "," : "") << "\n";
    }
    oss << "  ]\n";
    oss << "}\n";

    const std::string json_str = oss.str();

#ifdef _WIN32
    const std::wstring wpath = stringToWstring(filepath);
    std::ofstream ofs(wpath, std::ios::out | std::ios::binary);
#else
    std::ofstream ofs(filepath, std::ios::out | std::ios::binary);
#endif

    if (!ofs.is_open()) {
        return Status::Error(ErrorCode::FileIOError, "无法打开文件以写入 JSON: " + filepath);
    }

    ofs.write(json_str.data(), json_str.size());
    ofs.close();

    return Status::OK();
}

Status AxisPixelCalibrationModule::loadCalibrationJson(
    const std::string& filepath,
    AxisPixelCalibResult& result
) {
    if (filepath.empty()) {
        return Status::Error(ErrorCode::InvalidParam, "文件路径为空");
    }

#ifdef _WIN32
    const std::wstring wpath = stringToWstring(filepath);
    std::ifstream ifs(wpath, std::ios::in | std::ios::binary);
#else
    std::ifstream ifs(filepath, std::ios::in | std::ios::binary);
#endif

    if (!ifs.is_open()) {
        return Status::Error(ErrorCode::FileIOError, "无法打开标定配方文件: " + filepath);
    }

    std::stringstream buffer;
    buffer << ifs.rdbuf();
    const std::string content = buffer.str();
    ifs.close();

    if (content.empty()) {
        return Status::Error(ErrorCode::FileIOError, "标定配方文件内容为空");
    }

    auto findNumber = [&](const std::string& key, double default_val = 0.0) -> double {
        const size_t pos = content.find("\"" + key + "\"");
        if (pos == std::string::npos) {
            return default_val;
        }
        const size_t colon = content.find(':', pos);
        if (colon == std::string::npos) {
            return default_val;
        }
        const size_t start = content.find_first_not_of(" \t\r\n", colon + 1);
        if (start == std::string::npos) {
            return default_val;
        }
        try {
            return std::stod(content.substr(start));
        } catch (...) {
            return default_val;
        }
    };

    auto findString = [&](const std::string& key) -> std::string {
        const size_t pos = content.find("\"" + key + "\"");
        if (pos == std::string::npos) {
            return "";
        }
        const size_t colon = content.find(':', pos);
        if (colon == std::string::npos) {
            return "";
        }
        const size_t q1 = content.find('\"', colon + 1);
        if (q1 == std::string::npos) {
            return "";
        }
        const size_t q2 = content.find('\"', q1 + 1);
        if (q2 == std::string::npos) {
            return "";
        }
        return content.substr(q1 + 1, q2 - q1 - 1);
    };

    result = AxisPixelCalibResult();
    result.version = findString("version");
    result.timestamp = findString("timestamp");
    result.objective_id = findString("objective_id");

    result.initial_axis_x = findNumber("initial_axis_x");
    result.initial_axis_y = findNumber("initial_axis_y");
    result.step_size_mm = findNumber("step_size_mm");

    result.pixel_scale_x_um = findNumber("pixel_scale_x_um");
    result.pixel_scale_y_um = findNumber("pixel_scale_y_um");
    result.pixel_scale_mean_um = findNumber("pixel_scale_mean_um");
    result.aspect_ratio = findNumber("aspect_ratio", 1.0);
    result.rotation_angle_deg = findNumber("rotation_angle_deg");
    result.orthogonality_skew_deg = findNumber("orthogonality_skew_deg");

    result.rms_residual_um = findNumber("rms_reprojection_error_um");
    result.max_residual_um = findNumber("max_reprojection_error_um");
    result.rms_residual_px = findNumber("rms_reprojection_error_px");
    result.max_residual_px = findNumber("max_reprojection_error_px");

    const size_t p2a_pos = content.find("\"pixel_to_axis\"");
    if (p2a_pos != std::string::npos) {
        const size_t arr_start = content.find('[', p2a_pos);
        if (arr_start != std::string::npos) {
            std::vector<double> vals;
            size_t idx = arr_start;
            while (vals.size() < 6 && idx < content.size()) {
                if ((content[idx] >= '0' && content[idx] <= '9') || content[idx] == '-' || content[idx] == '+') {
                    char* end_ptr = nullptr;
                    const double v = std::strtod(&content[idx], &end_ptr);
                    if (end_ptr != &content[idx]) {
                        vals.push_back(v);
                        idx += static_cast<size_t>(end_ptr - &content[idx]);
                        continue;
                    }
                }
                ++idx;
            }
            if (vals.size() == 6) {
                result.m_pix2axis = cv::Mat(2, 3, CV_64F);
                result.m_pix2axis.at<double>(0, 0) = vals[0];
                result.m_pix2axis.at<double>(0, 1) = vals[1];
                result.m_pix2axis.at<double>(0, 2) = vals[2];
                result.m_pix2axis.at<double>(1, 0) = vals[3];
                result.m_pix2axis.at<double>(1, 1) = vals[4];
                result.m_pix2axis.at<double>(1, 2) = vals[5];
            }
        }
    }

    const size_t a2p_pos = content.find("\"axis_to_pixel\"");
    if (a2p_pos != std::string::npos) {
        const size_t arr_start = content.find('[', a2p_pos);
        if (arr_start != std::string::npos) {
            std::vector<double> vals;
            size_t idx = arr_start;
            while (vals.size() < 6 && idx < content.size()) {
                if ((content[idx] >= '0' && content[idx] <= '9') || content[idx] == '-' || content[idx] == '+') {
                    char* end_ptr = nullptr;
                    const double v = std::strtod(&content[idx], &end_ptr);
                    if (end_ptr != &content[idx]) {
                        vals.push_back(v);
                        idx += static_cast<size_t>(end_ptr - &content[idx]);
                        continue;
                    }
                }
                ++idx;
            }
            if (vals.size() == 6) {
                result.m_axis2pix = cv::Mat(2, 3, CV_64F);
                result.m_axis2pix.at<double>(0, 0) = vals[0];
                result.m_axis2pix.at<double>(0, 1) = vals[1];
                result.m_axis2pix.at<double>(0, 2) = vals[2];
                result.m_axis2pix.at<double>(1, 0) = vals[3];
                result.m_axis2pix.at<double>(1, 1) = vals[4];
                result.m_axis2pix.at<double>(1, 2) = vals[5];
            }
        }
    }

    if (result.m_pix2axis.empty()) {
        return Status::Error(ErrorCode::FileIOError, "未能从 JSON 文件中解析出有效的 pixel_to_axis 变换矩阵");
    }

    if (result.m_axis2pix.empty()) {
        cv::invertAffineTransform(result.m_pix2axis, result.m_axis2pix);
    }

    return Status::OK();
}

void AxisPixelCalibrationModule::renderDiagnostic(
    const std::vector<cv::Mat>& mono8_images,
    const AxisPixelCalibResult& result,
    cv::Mat& out_diag_bgr,
    int diag_w,
    int diag_h
) {
    if (diag_w <= 0 || diag_h <= 0) {
        return;
    }

    out_diag_bgr.create(diag_h, diag_w, CV_8UC3);
    out_diag_bgr.setTo(cv::Scalar(22, 26, 34));

    const int header_h = 100;
    const cv::Scalar col_title(255, 255, 255);
    const cv::Scalar col_accent(0, 195, 255);
    const cv::Scalar col_green(80, 220, 100);
    const cv::Scalar col_card_bg(32, 38, 50);
    const cv::Scalar col_card_border(55, 65, 85);
    const cv::Scalar col_text(220, 225, 235);
    const cv::Scalar col_subtext(140, 150, 170);

    // 1. 顶部标题栏
    cv::rectangle(out_diag_bgr, cv::Rect(0, 0, diag_w, header_h), cv::Scalar(16, 20, 26), -1);
    cv::line(out_diag_bgr, cv::Point(0, header_h), cv::Point(diag_w, header_h), col_accent, 2);

    cv::putText(out_diag_bgr, "WAFER CHUCK AXIS-PIXEL CALIBRATION REPORT", cv::Point(50, 50),
                cv::FONT_HERSHEY_DUPLEX, 1.1, col_title, 2, cv::LINE_AA);
    cv::putText(out_diag_bgr, "WaferCalibSDK Multi-Scale Zero-Threshold Cross-View Affine Calibration Diagnostic View",
                cv::Point(50, 80), cv::FONT_HERSHEY_PLAIN, 1.2, col_subtext, 1, cv::LINE_AA);

    const std::string time_str = "Timestamp: " + (result.timestamp.empty() ? getCurrentTimeString() : result.timestamp);
    cv::putText(out_diag_bgr, time_str, cv::Point(diag_w - 500, 55),
                cv::FONT_HERSHEY_PLAIN, 1.2, col_accent, 1, cv::LINE_AA);

    const int margin = 40;
    const int left_x = margin;
    const int left_y = header_h + margin;
    const int left_w = 1520;
    const int left_h = diag_h - header_h - margin * 2;

    const int right_x = left_x + left_w + margin;
    const int right_w = diag_w - right_x - margin;
    const int right_top_y = left_y;
    const int right_top_h = 950;
    const int right_bot_y = right_top_y + right_top_h + margin;
    const int right_bot_h = diag_h - right_bot_y - margin;

    // 2. 构建有效点索引查找表
    int max_idx = 8;
    for (const auto& pt : result.points) {
        if (pt.index > max_idx) {
            max_idx = pt.index;
        }
    }
    std::vector<const AxisPixelPointPair*> pt_by_idx(static_cast<size_t>(max_idx + 1), nullptr);
    for (const auto& pt : result.points) {
        if (pt.index >= 0) {
            pt_by_idx[static_cast<size_t>(pt.index)] = &pt;
        }
    }

    // 3. 左侧模块：3x3 自适应倍率特写面板与轨迹示意图
    cv::rectangle(out_diag_bgr, cv::Rect(left_x, left_y, left_w, left_h), col_card_bg, -1);
    cv::rectangle(out_diag_bgr, cv::Rect(left_x, left_y, left_w, left_h), col_card_border, 2);

    cv::putText(out_diag_bgr, "3x3 GRID PHYSICAL FOV & TRAJECTORY RESTORATION", cv::Point(left_x + 30, left_y + 45),
                cv::FONT_HERSHEY_DUPLEX, 0.9, col_accent, 2, cv::LINE_AA);
    cv::putText(out_diag_bgr, "Adaptive ROI dot crops matched by multi-frame consensus (out-of-FOV frames safely skipped)",
                cv::Point(left_x + 30, left_y + 75), cv::FONT_HERSHEY_PLAIN, 1.1, col_subtext, 1, cv::LINE_AA);

    static const int grid_img_idx[3][3] = {
        { 8, 7, 6 },
        { 1, 0, 5 },
        { 2, 3, 4 }
    };

    const int grid_margin_top = 100;
    const int cell_size = (left_w - 80) / 3;
    const int cell_inner = cell_size - 20;

    std::vector<cv::Point> cell_centers(9);
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            const int mark_id = grid_img_idx[r][c];
            const int cx = left_x + 40 + c * cell_size;
            const int cy = left_y + grid_margin_top + r * cell_size;

            cell_centers[mark_id] = cv::Point(cx + cell_inner / 2, cy + cell_inner / 2);

            cv::rectangle(out_diag_bgr, cv::Rect(cx, cy, cell_inner, cell_inner), cv::Scalar(20, 24, 32), -1);
            cv::rectangle(out_diag_bgr, cv::Rect(cx, cy, cell_inner, cell_inner),
                          (mark_id == 0) ? col_accent : col_card_border, (mark_id == 0) ? 2 : 1);

            const AxisPixelPointPair* pt = pt_by_idx[mark_id];
            if (pt != nullptr && mark_id < static_cast<int>(mono8_images.size()) && !mono8_images[mark_id].empty()) {
                const cv::Mat& src_im = mono8_images[mark_id];
                const int max_dim_ok = std::min(src_im.cols, src_im.rows);
                const int roi_sz = std::max(
                    std::min(120, max_dim_ok),
                    std::min({600, max_dim_ok, static_cast<int>(std::llround(pt->dot_radius * 5.0))})
                );
                const int rx = std::clamp(static_cast<int>(std::llround(pt->pixel.x)) - roi_sz / 2, 0, src_im.cols - roi_sz);
                const int ry = std::clamp(static_cast<int>(std::llround(pt->pixel.y)) - roi_sz / 2, 0, src_im.rows - roi_sz);

                cv::Mat crop_bgr;
                cv::cvtColor(src_im(cv::Rect(rx, ry, roi_sz, roi_sz)), crop_bgr, cv::COLOR_GRAY2BGR);

                const double scale_vis = static_cast<double>(cell_inner) / static_cast<double>(roi_sz);
                cv::Mat cell_vis;
                cv::resize(crop_bgr, cell_vis, cv::Size(cell_inner, cell_inner), 0.0, 0.0, cv::INTER_AREA);

                // 在放大后的细胞图上以亚像素精度绘制检测圆环与十字标
                const cv::Point2d local_pt((pt->pixel.x - rx) * scale_vis, (pt->pixel.y - ry) * scale_vis);
                const int vis_r = std::max(3, static_cast<int>(std::llround(pt->dot_radius * scale_vis)));
                cv::circle(cell_vis, cv::Point(cvRound(local_pt.x), cvRound(local_pt.y)), vis_r, cv::Scalar(0, 255, 0), 2, cv::LINE_AA);
                cv::drawMarker(cell_vis, cv::Point(cvRound(local_pt.x), cvRound(local_pt.y)), cv::Scalar(0, 0, 255), cv::MARKER_CROSS, 24, 2, cv::LINE_AA);
                cell_vis.copyTo(out_diag_bgr(cv::Rect(cx, cy, cell_inner, cell_inner)));
            } else {
                cv::putText(out_diag_bgr, "NO CIRCLE", cv::Point(cx + cell_inner / 2 - 80, cy + cell_inner / 2 - 5),
                            cv::FONT_HERSHEY_DUPLEX, 0.85, cv::Scalar(110, 120, 140), 2, cv::LINE_AA);
                cv::putText(out_diag_bgr, "OUT OF FOV / IGNORED", cv::Point(cx + cell_inner / 2 - 110, cy + cell_inner / 2 + 28),
                            cv::FONT_HERSHEY_PLAIN, 1.2, cv::Scalar(100, 110, 130), 1, cv::LINE_AA);
            }

            std::string pos_tag = "Mark_" + std::to_string(mark_id);
            switch (mark_id) {
                case 0: pos_tag += " [Center]"; break;
                case 1: pos_tag += " [West]"; break;
                case 2: pos_tag += " [South-West]"; break;
                case 3: pos_tag += " [South]"; break;
                case 4: pos_tag += " [South-East]"; break;
                case 5: pos_tag += " [East]"; break;
                case 6: pos_tag += " [North-East]"; break;
                case 7: pos_tag += " [North]"; break;
                case 8: pos_tag += " [North-West]"; break;
                default: break;
            }

            cv::rectangle(out_diag_bgr, cv::Rect(cx, cy, cell_inner, 32), cv::Scalar(10, 14, 20), -1);
            cv::putText(out_diag_bgr, pos_tag, cv::Point(cx + 10, cy + 22),
                        cv::FONT_HERSHEY_DUPLEX, 0.6, (mark_id == 0) ? col_accent : cv::Scalar(240, 240, 240), 1, cv::LINE_AA);

            if (pt != nullptr) {
                std::ostringstream oss;
                oss << std::fixed << std::setprecision(1)
                    << "u=" << pt->pixel.x << " v=" << pt->pixel.y << " R=" << pt->dot_radius;
                cv::putText(out_diag_bgr, oss.str(), cv::Point(cx + 10, cy + cell_inner - 12),
                            cv::FONT_HERSHEY_PLAIN, 1.1, cv::Scalar(0, 255, 255), 1, cv::LINE_AA);
            }
        }
    }

    for (int step = 0; step < 8; ++step) {
        const cv::Point p1 = cell_centers[step];
        const cv::Point p2 = cell_centers[step + 1];
        cv::arrowedLine(out_diag_bgr, p1, p2, cv::Scalar(0, 220, 255), 3, cv::LINE_AA, 0, 0.08);
        const cv::Point mid = (p1 + p2) * 0.5;
        cv::circle(out_diag_bgr, mid, 14, cv::Scalar(20, 24, 32), -1);
        cv::circle(out_diag_bgr, mid, 14, cv::Scalar(0, 220, 255), 2);
        cv::putText(out_diag_bgr, std::to_string(step + 1), cv::Point(mid.x - 5, mid.y + 5),
                    cv::FONT_HERSHEY_DUPLEX, 0.55, cv::Scalar(255, 255, 255), 1, cv::LINE_AA);
    }

    // 4. 右上模块：基于真实机械轴包围盒归一化的重投影残差矢量图
    cv::rectangle(out_diag_bgr, cv::Rect(right_x, right_top_y, right_w, right_top_h), col_card_bg, -1);
    cv::rectangle(out_diag_bgr, cv::Rect(right_x, right_top_y, right_w, right_top_h), col_card_border, 2);

    cv::putText(out_diag_bgr, "REPROJECTION RESIDUAL VECTOR MAP", cv::Point(right_x + 30, right_top_y + 45),
                cv::FONT_HERSHEY_DUPLEX, 0.85, col_accent, 2, cv::LINE_AA);
    cv::putText(out_diag_bgr, "Cross: True Axis Position | Red Arrow: Residual Vector | Labels: Id & Residual (um)",
                cv::Point(right_x + 30, right_top_y + 75), cv::FONT_HERSHEY_PLAIN, 1.1, col_subtext, 1, cv::LINE_AA);

    const int map_cx = right_x + right_w / 2;
    const int map_cy = right_top_y + (right_top_h + 80) / 2;
    const double map_scale = 260.0;

    for (int k = -1; k <= 1; ++k) {
        cv::line(out_diag_bgr,
                 cv::Point(map_cx - static_cast<int>(map_scale * 1.35), map_cy + static_cast<int>(k * map_scale)),
                 cv::Point(map_cx + static_cast<int>(map_scale * 1.35), map_cy + static_cast<int>(k * map_scale)),
                 cv::Scalar(45, 55, 70), 1, cv::LINE_AA);
        cv::line(out_diag_bgr,
                 cv::Point(map_cx + static_cast<int>(k * map_scale), map_cy - static_cast<int>(map_scale * 1.35)),
                 cv::Point(map_cx + static_cast<int>(k * map_scale), map_cy + static_cast<int>(map_scale * 1.35)),
                 cv::Scalar(45, 55, 70), 1, cv::LINE_AA);
    }

    if (!result.points.empty()) {
        double min_ax = result.points[0].axis.x;
        double max_ax = result.points[0].axis.x;
        double min_ay = result.points[0].axis.y;
        double max_ay = result.points[0].axis.y;
        for (const auto& p : result.points) {
            min_ax = std::min(min_ax, p.axis.x);
            max_ax = std::max(max_ax, p.axis.x);
            min_ay = std::min(min_ay, p.axis.y);
            max_ay = std::max(max_ay, p.axis.y);
        }
        const double mid_ax = 0.5 * (min_ax + max_ax);
        const double mid_ay = 0.5 * (min_ay + max_ay);
        const double half_span = std::max(1e-6, 0.5 * std::max(max_ax - min_ax, max_ay - min_ay));
        const double arrow_gain = (result.max_residual_um > 1e-6)
            ? std::min(80.0, (0.35 * map_scale) / result.max_residual_um)
            : 25.0;

        for (const auto& p : result.points) {
            const double nx = (p.axis.x - mid_ax) / half_span;
            const double ny = (p.axis.y - mid_ay) / half_span;
            const cv::Point nom_pt(
                static_cast<int>(std::llround(static_cast<double>(map_cx) + nx * map_scale)),
                static_cast<int>(std::llround(static_cast<double>(map_cy) + ny * map_scale))
            );

            cv::drawMarker(out_diag_bgr, nom_pt, cv::Scalar(180, 190, 200), cv::MARKER_CROSS, 22, 2, cv::LINE_AA);

            const double res_um = p.residual_um;
            const double arrow_len = std::max(6.0, std::min(0.35 * map_scale, res_um * arrow_gain));
            const Point2D pred_axis = AxisPixelCalibrationModule::transformPixelToAxis(result, p.pixel);
            const double d_ax = pred_axis.x - p.axis.x;
            const double d_ay = pred_axis.y - p.axis.y;
            const double angle_rad = std::atan2(d_ay, d_ax);

            const cv::Point arrow_end(
                static_cast<int>(std::llround(static_cast<double>(nom_pt.x) + arrow_len * std::cos(angle_rad))),
                static_cast<int>(std::llround(static_cast<double>(nom_pt.y) + arrow_len * std::sin(angle_rad)))
            );

            cv::circle(out_diag_bgr, arrow_end, 5, col_green, -1, cv::LINE_AA);
            cv::arrowedLine(out_diag_bgr, nom_pt, arrow_end, cv::Scalar(0, 60, 255), 2, cv::LINE_AA, 0, 0.25);

            std::ostringstream res_oss;
            res_oss << "P" << p.index << ": " << std::fixed << std::setprecision(2) << res_um << " um";
            cv::putText(out_diag_bgr, res_oss.str(), cv::Point(nom_pt.x + 12, nom_pt.y - 10),
                        cv::FONT_HERSHEY_PLAIN, 1.1, cv::Scalar(255, 130, 130), 1, cv::LINE_AA);
        }
    }

    // 5. 右下模块：标定精度看板与点对明细表
    cv::rectangle(out_diag_bgr, cv::Rect(right_x, right_bot_y, right_w, right_bot_h), col_card_bg, -1);
    cv::rectangle(out_diag_bgr, cv::Rect(right_x, right_bot_y, right_w, right_bot_h), col_card_border, 2);

    cv::putText(out_diag_bgr, "CALIBRATION METRICS & ERROR EVALUATION DASHBOARD", cv::Point(right_x + 30, right_bot_y + 40),
                cv::FONT_HERSHEY_DUPLEX, 0.85, col_accent, 2, cv::LINE_AA);

    const int text_y = right_bot_y + 80;
    const int col1_x = right_x + 40;
    const int col2_x = right_x + right_w / 2 + 20;

    auto drawMetricColor = [&](const std::string& label, const std::string& val, int x, int y, const cv::Scalar& val_col) {
        cv::putText(out_diag_bgr, label, cv::Point(x, y), cv::FONT_HERSHEY_DUPLEX, 0.65, col_text, 1, cv::LINE_AA);
        cv::putText(out_diag_bgr, val, cv::Point(x + 330, y), cv::FONT_HERSHEY_DUPLEX, 0.7, val_col, 2, cv::LINE_AA);
    };
    auto drawMetric = [&](const std::string& label, const std::string& val, int x, int y) {
        drawMetricColor(label, val, x, y, col_accent);
    };

    std::ostringstream oss;
    oss << (result.objective_id.empty() ? "Auto" : result.objective_id)
        << " (" << result.points.size() << "/" << mono8_images.size() << " pts)";
    drawMetricColor("Objective / Inliers:", oss.str(), col1_x, text_y, cv::Scalar(255, 255, 255));

    oss.str(""); oss << std::fixed << std::setprecision(4) << result.pixel_scale_x_um << " um/px";
    drawMetric("Pixel Scale X (sx):", oss.str(), col1_x, text_y + 35);

    oss.str(""); oss << std::fixed << std::setprecision(4) << result.pixel_scale_y_um << " um/px";
    drawMetric("Pixel Scale Y (sy):", oss.str(), col1_x, text_y + 70);

    oss.str(""); oss << std::fixed << std::setprecision(4) << result.pixel_scale_mean_um << " um/px";
    drawMetric("Mean Pixel Scale:", oss.str(), col1_x, text_y + 105);

    oss.str(""); oss << std::fixed << std::setprecision(5) << result.aspect_ratio;
    drawMetricColor("Aspect Ratio (sx/sy):", oss.str(), col1_x, text_y + 140, col_green);

    oss.str(""); oss << std::fixed << std::setprecision(4) << result.rotation_angle_deg << " deg";
    drawMetric("Mounting Angle (theta):", oss.str(), col2_x, text_y);

    oss.str(""); oss << std::fixed << std::setprecision(4) << result.orthogonality_skew_deg << " deg";
    drawMetric("Orthogonality Skew:", oss.str(), col2_x, text_y + 35);

    oss.str(""); oss << std::fixed << std::setprecision(3) << result.rms_residual_um
                     << " um (" << std::setprecision(2) << result.rms_residual_px << " px)";
    drawMetricColor("Global RMS Residual:", oss.str(), col2_x, text_y + 70, col_green);

    oss.str(""); oss << std::fixed << std::setprecision(3) << result.max_residual_um
                     << " um (" << std::setprecision(2) << result.max_residual_px << " px)";
    drawMetricColor("Max Point Residual:", oss.str(), col2_x, text_y + 105,
                    (result.max_residual_um < 2.5) ? col_green : cv::Scalar(0, 165, 255));

    const int table_y = text_y + 170;
    cv::line(out_diag_bgr, cv::Point(col1_x, table_y), cv::Point(right_x + right_w - 40, table_y), col_card_border, 1);
    cv::putText(out_diag_bgr, "POINT DETAILED MAPPING & REPROJECTION RESIDUAL TABLE", cv::Point(col1_x, table_y + 30),
                cv::FONT_HERSHEY_DUPLEX, 0.7, col_title, 1, cv::LINE_AA);

    const int row_h = 24;
    int table_row_y = table_y + 60;
    cv::putText(out_diag_bgr, "ID", cv::Point(col1_x, table_row_y), cv::FONT_HERSHEY_PLAIN, 1.1, col_subtext, 1, cv::LINE_AA);
    cv::putText(out_diag_bgr, "Pixel (u, v)", cv::Point(col1_x + 60, table_row_y), cv::FONT_HERSHEY_PLAIN, 1.1, col_subtext, 1, cv::LINE_AA);
    cv::putText(out_diag_bgr, "Axis (X, Y) [mm]", cv::Point(col1_x + 360, table_row_y), cv::FONT_HERSHEY_PLAIN, 1.1, col_subtext, 1, cv::LINE_AA);
    cv::putText(out_diag_bgr, "Dot R (px)", cv::Point(col1_x + 720, table_row_y), cv::FONT_HERSHEY_PLAIN, 1.1, col_subtext, 1, cv::LINE_AA);
    cv::putText(out_diag_bgr, "Res (um)", cv::Point(col1_x + 880, table_row_y), cv::FONT_HERSHEY_PLAIN, 1.1, col_subtext, 1, cv::LINE_AA);
    cv::putText(out_diag_bgr, "Res (px)", cv::Point(col1_x + 1040, table_row_y), cv::FONT_HERSHEY_PLAIN, 1.1, col_subtext, 1, cv::LINE_AA);

    table_row_y += 10;
    cv::line(out_diag_bgr, cv::Point(col1_x, table_row_y), cv::Point(right_x + right_w - 40, table_row_y), col_card_border, 1);

    for (size_t i = 0; i < result.points.size(); ++i) {
        table_row_y += row_h;
        if (table_row_y > diag_h - margin - 12) {
            break;
        }
        const auto& p = result.points[i];

        cv::putText(out_diag_bgr, "P" + std::to_string(p.index), cv::Point(col1_x, table_row_y),
                    cv::FONT_HERSHEY_PLAIN, 1.1, col_accent, 1, cv::LINE_AA);

        oss.str(""); oss << std::fixed << std::setprecision(2) << "(" << p.pixel.x << ", " << p.pixel.y << ")";
        cv::putText(out_diag_bgr, oss.str(), cv::Point(col1_x + 60, table_row_y),
                    cv::FONT_HERSHEY_PLAIN, 1.1, col_text, 1, cv::LINE_AA);

        oss.str(""); oss << std::fixed << std::setprecision(5) << "(" << p.axis.x << ", " << p.axis.y << ")";
        cv::putText(out_diag_bgr, oss.str(), cv::Point(col1_x + 360, table_row_y),
                    cv::FONT_HERSHEY_PLAIN, 1.1, col_text, 1, cv::LINE_AA);

        oss.str(""); oss << std::fixed << std::setprecision(2) << p.dot_radius;
        cv::putText(out_diag_bgr, oss.str(), cv::Point(col1_x + 720, table_row_y),
                    cv::FONT_HERSHEY_PLAIN, 1.1, col_text, 1, cv::LINE_AA);

        oss.str(""); oss << std::fixed << std::setprecision(3) << p.residual_um;
        cv::putText(out_diag_bgr, oss.str(), cv::Point(col1_x + 880, table_row_y),
                    cv::FONT_HERSHEY_PLAIN, 1.1, col_green, 1, cv::LINE_AA);

        oss.str(""); oss << std::fixed << std::setprecision(3) << p.residual_px;
        cv::putText(out_diag_bgr, oss.str(), cv::Point(col1_x + 1040, table_row_y),
                    cv::FONT_HERSHEY_PLAIN, 1.1, col_text, 1, cv::LINE_AA);
    }
}

} // namespace wafer_calib
