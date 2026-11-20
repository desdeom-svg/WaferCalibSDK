#include "wafer_calib/modules/circle_center_offset.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace wafer_calib {
namespace {

constexpr double kPi = 3.14159265358979323846;

struct CoarseCandidate {
    double prio = 0.0;
    int pol = 1;
    double cx = 0.0;
    double cy = 0.0;
    double r = 0.0;
};

struct VerifiedCandidate {
    double cx = 0.0;
    double cy = 0.0;
    double r = 0.0;
    double circularity = 0.0;
    double rms = 0.0;
    double score = 0.0;
    std::vector<cv::Point> contour;
};

// 快速线性插值分位数计算
double quantile(std::vector<double> vals, double q) {
    if (vals.empty()) {
        return 0.0;
    }

    const double qc = std::clamp(q, 0.0, 1.0);
    const double pos = qc * static_cast<double>(vals.size() - 1);
    const size_t lo = static_cast<size_t>(std::floor(pos));
    const size_t hi = static_cast<size_t>(std::ceil(pos));

    std::nth_element(vals.begin(), vals.begin() + static_cast<std::ptrdiff_t>(lo), vals.end());
    const double v_lo = vals[lo];
    if (lo == hi) {
        return v_lo;
    }

    const auto hi_it = std::min_element(vals.begin() + static_cast<std::ptrdiff_t>(lo) + 1, vals.end());
    const double v_hi = *hi_it;
    const double frac = pos - static_cast<double>(lo);
    return v_lo + frac * (v_hi - v_lo);
}

// 从正响应图抽样计算背景基线与鲁棒 MAD（兼容占空比超过 50% 的超大目标）
void sampleMedianMad(const cv::Mat& img, double max_val, double& out_base, double& out_mad) {
    std::vector<double> samples;
    const int step_y = std::max(1, img.rows / 64);
    const int step_x = std::max(1, img.cols / 64);
    samples.reserve(static_cast<size_t>((img.rows / step_y + 1) * (img.cols / step_x + 1)));

    for (int y = 0; y < img.rows; y += step_y) {
        const unsigned char* row_ptr = img.ptr<unsigned char>(y);
        for (int x = 0; x < img.cols; x += step_x) {
            samples.push_back(static_cast<double>(row_ptr[x]));
        }
    }

    if (samples.empty()) {
        out_base = 0.0;
        out_mad = 0.0;
        return;
    }

    const double q50 = quantile(samples, 0.5);
    const double q15 = quantile(samples, 0.15);

    if (q50 > 0.25 * max_val) {
        out_base = q15;
        std::vector<double> low_devs;
        low_devs.reserve(samples.size());
        for (double v : samples) {
            if (v <= q50) {
                low_devs.push_back(std::abs(v - q15));
            }
        }
        out_mad = low_devs.empty() ? 0.0 : (1.4826 * quantile(std::move(low_devs), 0.5));
        return;
    }

    out_base = q50;
    std::vector<double> devs(samples.size());
    for (size_t i = 0; i < samples.size(); ++i) {
        devs[i] = std::abs(samples[i] - q50);
    }
    out_mad = 1.4826 * quantile(std::move(devs), 0.5);
}

// 修正 Chernov Taubin 代数圆拟合 + 10 轮 Gauss-Newton 几何正交精化
bool fitCircleTaubinGN(
    const std::vector<cv::Point2d>& pts,
    double& out_cx,
    double& out_cy,
    double& out_r,
    double& out_rms
) {
    const size_t n = pts.size();
    if (n < 5) {
        return false;
    }

    double mx = 0.0;
    double my = 0.0;
    for (const auto& p : pts) {
        mx += p.x;
        my += p.y;
    }
    const double inv_n = 1.0 / static_cast<double>(n);
    mx *= inv_n;
    my *= inv_n;

    double mxx = 0.0;
    double myy = 0.0;
    double mxy = 0.0;
    double mxz = 0.0;
    double myz = 0.0;
    double mzz = 0.0;

    for (const auto& p : pts) {
        const double x = p.x - mx;
        const double y = p.y - my;
        const double z = x * x + y * y;
        mxx += x * x;
        myy += y * y;
        mxy += x * y;
        mxz += x * z;
        myz += y * z;
        mzz += z * z;
    }

    mxx *= inv_n;
    myy *= inv_n;
    mxy *= inv_n;
    mxz *= inv_n;
    myz *= inv_n;
    mzz *= inv_n;

    const double mz = mxx + myy;
    const double cov_xy = mxx * myy - mxy * mxy;
    const double var_z = mzz - mz * mz;

    const double a3 = 4.0 * mz;
    const double a2 = -3.0 * mz * mz - mzz;
    const double a1 = var_z * mz + 4.0 * cov_xy * mz - mxz * mxz - myz * myz;
    const double a0 = mxz * (mxz * myy - myz * mxy) + myz * (myz * mxx - mxz * mxy) - var_z * cov_xy;
    const double a22 = 2.0 * a2;
    const double a33 = 3.0 * a3;

    double eta = 0.0;
    for (int iter = 0; iter < 20; ++iter) {
        const double f = a0 + eta * (a1 + eta * (a2 + eta * a3));
        const double df = a1 + eta * (a22 + eta * a33);
        if (std::abs(df) < 1e-12) {
            break;
        }
        const double eta_next = eta - f / df;
        if (eta_next < 0.0) {
            eta = 0.0;
            break;
        }
        if (std::abs(eta_next - eta) < 1e-12) {
            eta = eta_next;
            break;
        }
        eta = eta_next;
    }

    const double det = eta * eta - eta * mz + cov_xy;
    if (std::abs(det) < 1e-12) {
        return false;
    }

    const double xc = (mxz * (myy - eta) - myz * mxy) / (2.0 * det);
    const double yc = (myz * (mxx - eta) - mxz * mxy) / (2.0 * det);
    const double r_sq = xc * xc + yc * yc + mz;
    if (!std::isfinite(r_sq) || r_sq <= 1e-9) {
        return false;
    }

    double cx = xc + mx;
    double cy = yc + my;
    double r = std::sqrt(r_sq);

    // 通过正规方程进行 10 轮 Gauss-Newton 几何正交距离精化
    for (int iter = 0; iter < 10; ++iter) {
        double h00 = 0.0;
        double h01 = 0.0;
        double h02 = 0.0;
        double h11 = 0.0;
        double h12 = 0.0;
        double h22 = 0.0;
        double g0 = 0.0;
        double g1 = 0.0;
        double g2 = 0.0;
        int valid_cnt = 0;

        for (const auto& p : pts) {
            const double dx = p.x - cx;
            const double dy = p.y - cy;
            const double d = std::hypot(dx, dy);
            if (d <= 1e-9) {
                continue;
            }
            const double j0 = -dx / d;
            const double j1 = -dy / d;
            const double j2 = -1.0;
            const double rhs = r - d;

            h00 += j0 * j0;
            h01 += j0 * j1;
            h02 += j0 * j2;
            h11 += j1 * j1;
            h12 += j1 * j2;
            h22 += j2 * j2;

            g0 += j0 * rhs;
            g1 += j1 * rhs;
            g2 += j2 * rhs;
            ++valid_cnt;
        }

        if (valid_cnt < 5) {
            break;
        }

        const cv::Matx33d mat_h(
            h00, h01, h02,
            h01, h11, h12,
            h02, h12, h22
        );
        const cv::Vec3d vec_g(g0, g1, g2);
        cv::Vec3d delta;
        if (!cv::solve(mat_h, vec_g, delta, cv::DECOMP_SVD)) {
            break;
        }
        if (!std::isfinite(delta[0]) || !std::isfinite(delta[1]) || !std::isfinite(delta[2])) {
            break;
        }
        if (r + delta[2] <= 0.5) {
            break;
        }

        cx += delta[0];
        cy += delta[1];
        r += delta[2];

        const double step_norm = std::sqrt(delta[0] * delta[0] + delta[1] * delta[1] + delta[2] * delta[2]);
        if (step_norm < 1e-7) {
            break;
        }
    }

    if (!std::isfinite(cx) || !std::isfinite(cy) || !std::isfinite(r) || r <= 0.0) {
        return false;
    }

    double sum_sq = 0.0;
    for (const auto& p : pts) {
        const double err = std::hypot(p.x - cx, p.y - cy) - r;
        sum_sq += err * err;
    }

    out_cx = cx;
    out_cy = cy;
    out_r = r;
    out_rms = std::sqrt(sum_sq * inv_n);
    return true;
}

// 确定性大张角三点 RANSAC 初始化器（免疫局部遮挡造成的质心偏移）
std::vector<unsigned char> ransacInitCircle(
    const std::vector<cv::Point2d>& pts,
    double r_hint,
    double tol
) {
    const size_t n = pts.size();
    std::vector<unsigned char> fallback(n, 1);
    if (n < 6) {
        return fallback;
    }

    std::vector<unsigned char> best_mask;
    size_t best_cnt = 0;
    const size_t n_trials = std::min<size_t>(60, n);
    const double r_min = std::max(3.5, 0.5 * r_hint);
    const double r_max = 1.65 * r_hint;

    for (size_t t = 0; t < n_trials; ++t) {
        const size_t i1 = (t * 3) % n;
        const size_t i2 = (i1 + std::max<size_t>(1, n / 3) + (t % 7) + n - 3) % n;
        const size_t i3 = (i1 + std::max<size_t>(2, (2 * n) / 3) + n - (t % 5) + 2) % n;
        if (i1 == i2 || i2 == i3 || i1 == i3) {
            continue;
        }

        const cv::Point2d& p1 = pts[i1];
        const cv::Point2d& p2 = pts[i2];
        const cv::Point2d& p3 = pts[i3];

        const double denom = 2.0 * (p1.x * (p2.y - p3.y) + p2.x * (p3.y - p1.y) + p3.x * (p1.y - p2.y));
        if (std::abs(denom) < 1e-6) {
            continue;
        }

        const double s1 = p1.x * p1.x + p1.y * p1.y;
        const double s2 = p2.x * p2.x + p2.y * p2.y;
        const double s3 = p3.x * p3.x + p3.y * p3.y;

        const double cx = (s1 * (p2.y - p3.y) + s2 * (p3.y - p1.y) + s3 * (p1.y - p2.y)) / denom;
        const double cy = (s1 * (p3.x - p2.x) + s2 * (p1.x - p3.x) + s3 * (p2.x - p1.x)) / denom;
        const double r = std::hypot(p1.x - cx, p1.y - cy);
        if (r < r_min || r > r_max) {
            continue;
        }

        std::vector<unsigned char> mask(n, 0);
        size_t cnt = 0;
        for (size_t i = 0; i < n; ++i) {
            if (std::abs(std::hypot(pts[i].x - cx, pts[i].y - cy) - r) <= tol) {
                mask[i] = 1;
                ++cnt;
            }
        }

        if (cnt > best_cnt) {
            best_cnt = cnt;
            best_mask = std::move(mask);
        }
    }

    if (best_mask.empty() || best_cnt < 36) {
        return fallback;
    }
    return best_mask;
}

// 计算亚像素内点闭合多边形圆度
double computePolygonCircularity(
    const std::vector<cv::Point2d>& pts,
    double rms,
    double r
) {
    if (pts.size() < 5) {
        return 1.0 / (1.0 + 4.0 * rms / std::max(1.0, r));
    }

    std::vector<cv::Point2f> poly;
    poly.reserve(pts.size());
    for (const auto& p : pts) {
        poly.emplace_back(static_cast<float>(p.x), static_cast<float>(p.y));
    }

    const double area = cv::contourArea(poly);
    const double perim = cv::arcLength(poly, true);
    if (perim <= 1e-6 || area <= 0.0) {
        return 1.0 / (1.0 + 4.0 * rms / std::max(1.0, r));
    }

    const double circ = (4.0 * kPi * area) / (perim * perim);
    return std::clamp(circ, 0.0, 1.0);
}

// 对单张响应图执行相对统计动态分割并提取粗糙圆形候选
void collectCandidatesFromResponse(
    const cv::Mat& rmap,
    int pol,
    int scale,
    double r_lo_l,
    double r_hi_l,
    int full_min_dim,
    bool is_lvl0,
    std::vector<CoarseCandidate>& out_cands
) {
    double min_val = 0.0;
    double max_val = 0.0;
    cv::minMaxLoc(rmap, &min_val, &max_val);
    if (max_val < 6.0) {
        return;
    }

    double med = 0.0;
    double mad = 0.0;
    sampleMedianMad(rmap, max_val, med, mad);
    const double span = max_val - med;
    if (span < std::max(6.0, 3.5 * mad)) {
        return;
    }

    const std::vector<double> fracs = is_lvl0 ? std::vector<double>{0.35, 0.62} : std::vector<double>{0.22, 0.45, 0.70};
    std::vector<int> seen_thresholds;
    seen_thresholds.reserve(fracs.size());

    const int ph = rmap.rows;
    const int pw = rmap.cols;
    const double max_area = 0.75 * static_cast<double>(ph * pw);
    const double min_area = 0.65 * kPi * r_lo_l * r_lo_l;

    cv::Mat binary;
    std::vector<std::vector<cv::Point>> contours;
    std::vector<cv::Point> hull;

    for (double fr : fracs) {
        const double raw_t = std::max(med + std::max(4.5, 3.5 * mad), med + fr * span);
        const int th = static_cast<int>(std::llround(raw_t));
        if (th >= static_cast<int>(max_val) || th <= 0) {
            continue;
        }
        if (std::find(seen_thresholds.begin(), seen_thresholds.end(), th) != seen_thresholds.end()) {
            continue;
        }
        seen_thresholds.push_back(th);

        cv::threshold(rmap, binary, static_cast<double>(th), 255.0, cv::THRESH_BINARY);
        contours.clear();
        cv::findContours(binary, contours, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_NONE);

        for (const auto& c : contours) {
            const double area = cv::contourArea(c);
            if (area < min_area || area > max_area) {
                continue;
            }

            const double perim = cv::arcLength(c, true);
            if (perim <= 0.0) {
                continue;
            }

            const double circ = (4.0 * kPi * area) / (perim * perim);
            if (circ < 0.42) {
                continue;
            }

            const cv::RotatedRect min_rect = cv::minAreaRect(c);
            const double rw = static_cast<double>(min_rect.size.width);
            const double rh = static_cast<double>(min_rect.size.height);
            if (rw <= 0.0 || rh <= 0.0) {
                continue;
            }
            const double aspect = std::max(rw, rh) / std::min(rw, rh);
            if (aspect > 1.65) {
                continue;
            }

            hull.clear();
            cv::convexHull(c, hull);
            const double hull_area = cv::contourArea(hull);
            if (hull_area <= 0.0 || (area / hull_area) < 0.68) {
                continue;
            }

            const cv::Moments mom = cv::moments(c);
            if (mom.m00 <= 0.0) {
                continue;
            }
            const double cx_l = mom.m10 / mom.m00;
            const double cy_l = mom.m01 / mom.m00;

            std::vector<double> rads;
            rads.reserve(c.size());
            for (const auto& pt : c) {
                rads.push_back(std::hypot(static_cast<double>(pt.x) - cx_l, static_cast<double>(pt.y) - cy_l));
            }
            const double r_l = quantile(std::move(rads), 0.5);
            if (r_l < r_lo_l || r_l > r_hi_l) {
                continue;
            }

            const double sc = static_cast<double>(scale);
            const double cx_f = (cx_l + 0.5) * sc - 0.5;
            const double cy_f = (cy_l + 0.5) * sc - 0.5;
            const double r_f = r_l * sc;
            if (r_f < 4.0 || r_f > 0.48 * static_cast<double>(full_min_dim)) {
                continue;
            }

            const double prio = circ * std::sqrt(r_f) * (span / std::max(1.0, mad + 1.0));
            CoarseCandidate cand;
            cand.prio = prio;
            cand.pol = pol;
            cand.cx = cx_f;
            cand.cy = cy_f;
            cand.r = r_f;
            out_cands.push_back(cand);
        }
    }
}

// 阶段 1：二进高斯金字塔多尺度无阈值候选圆提议
std::vector<CoarseCandidate> proposeCircleCandidates(const cv::Mat& mono8, bool force_lvl0_only = false) {
    double g_min = 0.0;
    double g_max = 0.0;
    cv::minMaxLoc(mono8, &g_min, &g_max);
    if ((g_max - g_min) < 6.0) {
        return {};
    }

    const int img_w = mono8.cols;
    const int img_h = mono8.rows;
    const int full_min_dim = std::min(img_w, img_h);
    const int full_max_dim = std::max(img_w, img_h);

    std::vector<cv::Mat> pyr;
    std::vector<int> scales;
    pyr.push_back(mono8);
    scales.push_back(1);

    if (!force_lvl0_only) {
        while (std::min(pyr.back().rows, pyr.back().cols) >= 128 && pyr.size() < 6) {
            cv::Mat down;
            cv::pyrDown(pyr.back(), down);
            pyr.push_back(std::move(down));
            scales.push_back(scales.back() * 2);
        }
    }

    std::vector<CoarseCandidate> raw_cands;
    const int num_levels = static_cast<int>(pyr.size());
    const int start_lvl = (!force_lvl0_only && full_max_dim >= 2500 && num_levels > 1) ? 1 : 0;

    for (int lvl = start_lvl; lvl < num_levels; ++lvl) {
        const cv::Mat& pim = pyr[lvl];
        const int sc = scales[lvl];
        const int ph = pim.rows;
        const int pw = pim.cols;
        const int lmin = std::min(ph, pw);
        const bool is_lvl0 = (lvl == 0);
        const bool is_coarsest = (!force_lvl0_only && lvl == num_levels - 1);

        std::vector<int> ks_list;
        double r_lo_l = 3.2;
        double r_hi_l = 28.0;

        if (is_lvl0) {
            if (force_lvl0_only) {
                ks_list = {15};
                r_lo_l = 3.2;
                r_hi_l = 10.0;
            } else {
                ks_list = {15, 31};
                r_lo_l = 3.2;
                r_hi_l = 24.0;
            }
        } else if (is_coarsest) {
            for (int ks : {17, 35, 69}) {
                if (ks < lmin - 4) {
                    ks_list.push_back(ks);
                }
            }
            r_lo_l = 3.5;
            r_hi_l = 0.48 * static_cast<double>(lmin);
        } else {
            for (int ks : {15, 31}) {
                if (ks < lmin - 4) {
                    ks_list.push_back(ks);
                }
            }
            r_lo_l = (lvl == 1 && full_max_dim >= 2500) ? 2.0 : 3.2;
            r_hi_l = 28.0;
        }

        cv::Mat sm;
        if (lvl <= 1) {
            sm = pim;
        } else {
            cv::GaussianBlur(pim, sm, cv::Size(3, 3), 0.7, 0.7, cv::BORDER_REPLICATE);
        }

        for (int ks : ks_list) {
            if (ks >= lmin - 4) {
                continue;
            }
            const cv::Mat kern = cv::getStructuringElement(cv::MORPH_RECT, cv::Size(ks, ks));
            cv::Mat tophat;
            cv::Mat blackhat;
            cv::morphologyEx(sm, tophat, cv::MORPH_TOPHAT, kern);
            cv::morphologyEx(sm, blackhat, cv::MORPH_BLACKHAT, kern);
            collectCandidatesFromResponse(tophat, 1, sc, r_lo_l, r_hi_l, full_min_dim, is_lvl0, raw_cands);
            collectCandidatesFromResponse(blackhat, -1, sc, r_lo_l, r_hi_l, full_min_dim, is_lvl0, raw_cands);
        }

        // 在最粗金字塔层叠加全图一阶平面去趋势响应，保障超大/重度离焦目标成整块连通域
        if (is_coarsest) {
            double s_xx = 0.0;
            double s_xy = 0.0;
            double s_x = 0.0;
            double s_yy = 0.0;
            double s_y = 0.0;
            double s_1 = 0.0;
            double s_vx = 0.0;
            double s_vy = 0.0;
            double s_v = 0.0;

            for (int y = 0; y < ph; ++y) {
                const unsigned char* row_ptr = pim.ptr<unsigned char>(y);
                const double dy = static_cast<double>(y);
                for (int x = 0; x < pw; ++x) {
                    const double dx = static_cast<double>(x);
                    const double v = static_cast<double>(row_ptr[x]);
                    s_xx += dx * dx;
                    s_xy += dx * dy;
                    s_x += dx;
                    s_yy += dy * dy;
                    s_y += dy;
                    s_1 += 1.0;
                    s_vx += v * dx;
                    s_vy += v * dy;
                    s_v += v;
                }
            }

            const cv::Matx33d gram(
                s_xx, s_xy, s_x,
                s_xy, s_yy, s_y,
                s_x, s_y, s_1
            );
            const cv::Vec3d rhs(s_vx, s_vy, s_v);
            cv::Vec3d coef;
            if (cv::solve(gram, rhs, coef, cv::DECOMP_SVD)) {
                cv::Mat det_pos(ph, pw, CV_8UC1);
                cv::Mat det_neg(ph, pw, CV_8UC1);

                for (int y = 0; y < ph; ++y) {
                    const unsigned char* row_ptr = pim.ptr<unsigned char>(y);
                    unsigned char* pos_ptr = det_pos.ptr<unsigned char>(y);
                    unsigned char* neg_ptr = det_neg.ptr<unsigned char>(y);
                    const double dy = static_cast<double>(y);

                    for (int x = 0; x < pw; ++x) {
                        const double bg = coef[0] * static_cast<double>(x) + coef[1] * dy + coef[2];
                        const double diff = static_cast<double>(row_ptr[x]) - bg;
                        pos_ptr[x] = cv::saturate_cast<unsigned char>(std::max(0.0, diff));
                        neg_ptr[x] = cv::saturate_cast<unsigned char>(std::max(0.0, -diff));
                    }
                }

                collectCandidatesFromResponse(det_pos, 1, sc, r_lo_l, r_hi_l, full_min_dim, false, raw_cands);
                collectCandidatesFromResponse(det_neg, -1, sc, r_lo_l, r_hi_l, full_min_dim, false, raw_cands);
            }
        }
    }

    std::sort(raw_cands.begin(), raw_cands.end(), [](const CoarseCandidate& a, const CoarseCandidate& b) {
        return a.prio > b.prio;
    });

    std::vector<CoarseCandidate> dedup;
    dedup.reserve(24);
    for (const auto& c : raw_cands) {
        bool is_dup = false;
        for (const auto& d : dedup) {
            if (d.pol == c.pol) {
                const double dist = std::hypot(d.cx - c.cx, d.cy - c.cy);
                const double dist_thr = std::max(6.0, 0.35 * std::min(d.r, c.r));
                const double r_diff = std::abs(d.r - c.r) / std::max(d.r, c.r);
                if (dist < dist_thr && r_diff < 0.35) {
                    is_dup = true;
                    break;
                }
            }
        }
        if (!is_dup) {
            dedup.push_back(c);
            if (dedup.size() >= 24) {
                break;
            }
        }
    }

    return dedup;
}

// 阶段 2：边缘宽度自适应 180 射线亚像素定界与物理防伪验证
bool refineAndVerifyCircle(
    const cv::Mat& img_f,
    const CoarseCandidate& cand,
    VerifiedCandidate& out
) {
    const int w = img_f.cols;
    const int h = img_f.rows;
    const int min_dim = std::min(w, h);
    const int pol = cand.pol;

    constexpr int n_rays = 180;
    std::array<double, n_rays> angles{};
    std::array<double, n_rays> cos_a{};
    std::array<double, n_rays> sin_a{};
    for (int i = 0; i < n_rays; ++i) {
        angles[i] = (2.0 * kPi * static_cast<double>(i)) / static_cast<double>(n_rays);
        cos_a[i] = std::cos(angles[i]);
        sin_a[i] = std::sin(angles[i]);
    }

    double cx = cand.cx;
    double cy = cand.cy;
    double r_est = cand.r;

    // 2a. 从 360° 角度中位剖面实测光学边缘过渡宽度 w_edge（免疫局部暗斑与部分遮挡）
    const double dr0 = std::clamp(r_est / 160.0, 0.25, 0.5);
    const double r_a = std::max(1.0, 0.50 * r_est);
    const double r_b = std::max(r_est + 16.0, 1.48 * r_est);
    const int n_r0 = static_cast<int>(std::floor((r_b - r_a) / dr0)) + 1;
    if (n_r0 < 12) {
        return false;
    }

    cv::Mat map0_x(n_rays, n_r0, CV_32FC1);
    cv::Mat map0_y(n_rays, n_r0, CV_32FC1);
    std::vector<unsigned char> ib0(static_cast<size_t>(n_rays * n_r0), 0);

    for (int i = 0; i < n_rays; ++i) {
        float* mx_row = map0_x.ptr<float>(i);
        float* my_row = map0_y.ptr<float>(i);
        for (int k = 0; k < n_r0; ++k) {
            const double r = r_a + static_cast<double>(k) * dr0;
            const double sx = cx + cos_a[i] * r;
            const double sy = cy + sin_a[i] * r;
            mx_row[k] = static_cast<float>(sx);
            my_row[k] = static_cast<float>(sy);
            if (sx >= 1.0 && sx <= static_cast<double>(w - 2) &&
                sy >= 1.0 && sy <= static_cast<double>(h - 2)) {
                ib0[static_cast<size_t>(i * n_r0 + k)] = 1;
            }
        }
    }

    cv::Mat pol0;
    cv::remap(img_f, pol0, map0_x, map0_y, cv::INTER_LINEAR, cv::BORDER_REPLICATE);

    std::vector<double> med_prof(static_cast<size_t>(n_r0), 0.0);
    std::vector<unsigned char> col_ok(static_cast<size_t>(n_r0), 0);
    std::vector<double> valid_col_vals;
    valid_col_vals.reserve(static_cast<size_t>(n_r0));
    std::vector<double> col_buf;
    col_buf.reserve(n_rays);

    for (int k = 0; k < n_r0; ++k) {
        col_buf.clear();
        for (int i = 0; i < n_rays; ++i) {
            if (ib0[static_cast<size_t>(i * n_r0 + k)] != 0) {
                col_buf.push_back(static_cast<double>(pol0.at<float>(i, k)));
            }
        }
        if (col_buf.size() >= 20) {
            const double mv = quantile(std::move(col_buf), 0.5);
            med_prof[static_cast<size_t>(k)] = mv;
            col_ok[static_cast<size_t>(k)] = 1;
            valid_col_vals.push_back(mv);
        }
    }

    if (valid_col_vals.size() < 10) {
        return false;
    }

    const double prof_fallback = quantile(valid_col_vals, 0.5);
    cv::Mat p_fill(1, n_r0, CV_32FC1);
    float* p_fill_ptr = p_fill.ptr<float>(0);
    for (int k = 0; k < n_r0; ++k) {
        p_fill_ptr[k] = static_cast<float>(col_ok[static_cast<size_t>(k)] != 0 ? med_prof[static_cast<size_t>(k)] : prof_fallback);
    }

    const double sig_1px = 1.0 / dr0;
    const int k_1px = 2 * static_cast<int>(std::ceil(2.5 * sig_1px)) + 1;
    cv::Mat p1_mat;
    cv::GaussianBlur(p_fill, p1_mat, cv::Size(k_1px, 1), sig_1px, 0.0, cv::BORDER_REPLICATE);
    const float* p1 = p1_mat.ptr<float>(0);

    const int k1 = std::max(1, static_cast<int>(std::llround(1.0 / dr0)));
    if (n_r0 <= 2 * k1 + 2) {
        return false;
    }

    const int n_dp1 = n_r0 - 2 * k1;
    std::vector<double> dp1(static_cast<size_t>(n_dp1), 0.0);
    int pk_k = 0;
    double pk_val = -1e9;
    for (int k = 0; k < n_dp1; ++k) {
        const double dv = static_cast<double>(pol) * static_cast<double>(p1[k] - p1[k + 2 * k1]);
        dp1[static_cast<size_t>(k)] = dv;
        if (dv > pk_val) {
            pk_val = dv;
            pk_k = k;
        }
    }

    if (pk_val <= 1.2) {
        return false;
    }

    const double half_pk = 0.5 * pk_val;
    int kl = pk_k;
    while (kl > 0 && dp1[static_cast<size_t>(kl)] > half_pk) {
        --kl;
    }
    int kr = pk_k;
    while (kr < n_dp1 - 1 && dp1[static_cast<size_t>(kr)] > half_pk) {
        ++kr;
    }

    const double w_edge = std::max(2.0, static_cast<double>(kr - kl) * dr0);
    r_est = r_a + static_cast<double>(pk_k + k1) * dr0;

    // 由实测光学过渡宽度决定径向平滑与中心差分步距
    const double sig_r = std::clamp(0.22 * w_edge, 0.85, 5.0);
    const double step_px = std::clamp(0.30 * w_edge, 1.0, 5.0);

    std::vector<cv::Point2d> final_inlier_pts;
    std::vector<double> final_inlier_angles;
    double final_med_pk = 0.0;
    double final_inl_ratio = 0.0;
    double final_sec_ratio = 0.0;
    double final_rms = 0.0;
    int final_closed_sec = 0;
    int final_valid_sec = 0;

    // 2b. 两轮 180 射线极坐标条带亚像素精化
    for (int pass_idx = 0; pass_idx < 2; ++pass_idx) {
        double r_lo = 1.5;
        double r_hi = r_est + 10.0;
        if (pass_idx == 0) {
            r_lo = std::max(1.5, r_est * 0.55);
            r_hi = std::max(r_est + 12.0, r_est * 1.48);
        } else {
            const double hband = std::clamp(std::max(5.5, 1.5 * w_edge), 4.5, std::max(6.0, 0.22 * r_est));
            r_lo = std::max(1.5, r_est - hband);
            r_hi = r_est + hband;
        }

        const double dr = std::clamp(r_est / 128.0, 0.15, 0.5);
        const int step_k = std::max(1, static_cast<int>(std::llround(step_px / dr)));
        const double r_start = r_lo - static_cast<double>(step_k) * dr;
        const int n_grid = static_cast<int>(std::floor((r_hi + static_cast<double>(step_k) * dr - r_start) / dr)) + 1;
        const int n_c = n_grid - 2 * step_k;
        if (n_c < 7) {
            return false;
        }

        cv::Mat map_x(n_rays, n_grid, CV_32FC1);
        cv::Mat map_y(n_rays, n_grid, CV_32FC1);
        cv::Mat valid_pt(n_rays, n_grid, CV_8UC1);

        for (int i = 0; i < n_rays; ++i) {
            float* mx_row = map_x.ptr<float>(i);
            float* my_row = map_y.ptr<float>(i);
            unsigned char* vp_row = valid_pt.ptr<unsigned char>(i);
            for (int k = 0; k < n_grid; ++k) {
                const double r = r_start + static_cast<double>(k) * dr;
                const double sx = cx + cos_a[i] * r;
                const double sy = cy + sin_a[i] * r;
                mx_row[k] = static_cast<float>(sx);
                my_row[k] = static_cast<float>(sy);
                const bool is_in = (sx >= 1.0 && sx <= static_cast<double>(w - 2) &&
                                    sy >= 1.0 && sy <= static_cast<double>(h - 2));
                vp_row[k] = is_in ? 1 : 0;
            }
        }

        cv::Mat strip;
        cv::remap(img_f, strip, map_x, map_y, cv::INTER_LINEAR, cv::BORDER_REPLICATE);

        // 对足够大圆执行首尾循环 3-tap 切向平滑（保持零径向模糊）
        if (r_est >= 14.0) {
            cv::Mat tan_sm(n_rays, n_grid, CV_32FC1);
            for (int i = 0; i < n_rays; ++i) {
                const int im1 = (i + n_rays - 1) % n_rays;
                const int ip1 = (i + 1) % n_rays;
                const float* rp = strip.ptr<float>(im1);
                const float* rc = strip.ptr<float>(i);
                const float* rn = strip.ptr<float>(ip1);
                float* dst = tan_sm.ptr<float>(i);
                for (int k = 0; k < n_grid; ++k) {
                    dst[k] = 0.25f * rp[k] + 0.5f * rc[k] + 0.25f * rn[k];
                }
            }
            strip = std::move(tan_sm);
        }

        const double sig_bin = std::max(0.8, sig_r / dr);
        const int k_rad = 2 * static_cast<int>(std::ceil(2.5 * sig_bin)) + 1;
        cv::Mat strip_sm;
        cv::GaussianBlur(strip, strip_sm, cv::Size(k_rad, 1), sig_bin, 0.0, cv::BORDER_REPLICATE);

        std::array<unsigned char, n_rays> ray_in_bounds{};
        std::array<double, n_rays> ray_peak_all{};
        std::array<unsigned char, n_rays> ray_ok{};
        std::array<double, n_rays> peak_vals{};
        std::array<double, n_rays> sub_radii{};
        std::vector<double> valid_peaks;
        valid_peaks.reserve(n_rays);
        std::vector<double> all_ib_pks;
        all_ib_pks.reserve(n_rays);

        std::vector<double> ray_g(static_cast<size_t>(n_c), -1e9);
        std::vector<unsigned char> ray_vc(static_cast<size_t>(n_c), 0);

        int ok_ray_cnt = 0;
        int ib_cnt = 0;

        for (int i = 0; i < n_rays; ++i) {
            const unsigned char* vp_row = valid_pt.ptr<unsigned char>(i);
            const float* sm_row = strip_sm.ptr<float>(i);
            int vc_cnt = 0;
            int best_c = 0;
            double best_g = -1e9;

            for (int c = 0; c < n_c; ++c) {
                const unsigned char vc = (vp_row[c] != 0 && vp_row[c + 2 * step_k] != 0) ? 1 : 0;
                ray_vc[static_cast<size_t>(c)] = vc;
                if (vc != 0) {
                    ++vc_cnt;
                    const double gv = static_cast<double>(pol) * static_cast<double>(sm_row[c] - sm_row[c + 2 * step_k]);
                    ray_g[static_cast<size_t>(c)] = gv;
                    if (gv > best_g) {
                        best_g = gv;
                        best_c = c;
                    }
                } else {
                    ray_g[static_cast<size_t>(c)] = -1e9;
                }
            }

            if (vc_cnt >= std::max(5, n_c / 2)) {
                ray_in_bounds[i] = 1;
                ++ib_cnt;
                const double ib_pk = std::max(0.0, best_g);
                ray_peak_all[i] = ib_pk;
                all_ib_pks.push_back(ib_pk);

                if (best_c > 0 && best_c < n_c - 1 &&
                    ray_vc[static_cast<size_t>(best_c - 1)] != 0 &&
                    ray_vc[static_cast<size_t>(best_c + 1)] != 0 &&
                    best_g > 0.0) {
                    const double ym1 = ray_g[static_cast<size_t>(best_c - 1)];
                    const double yp1 = ray_g[static_cast<size_t>(best_c + 1)];
                    const double den = ym1 - 2.0 * best_g + yp1;
                    double dl = (std::abs(den) > 1e-6) ? (0.5 * (ym1 - yp1) / den) : 0.0;
                    dl = std::clamp(dl, -0.5, 0.5);

                    ray_ok[i] = 1;
                    peak_vals[i] = best_g;
                    sub_radii[i] = r_start + (static_cast<double>(best_c + step_k) + dl) * dr;
                    valid_peaks.push_back(best_g);
                    ++ok_ray_cnt;
                }
            }
        }

        if (ok_ray_cnt < 48) {
            return false;
        }

        const double med_peak = quantile(valid_peaks, 0.5);
        if (med_peak < 1.8) {
            return false;
        }
        const double pk_gate = std::max(1.8, 0.22 * med_peak);

        std::vector<cv::Point2d> pts;
        std::vector<double> used_angles;
        pts.reserve(n_rays);
        used_angles.reserve(n_rays);

        for (int i = 0; i < n_rays; ++i) {
            if (ray_ok[i] != 0 && peak_vals[i] >= pk_gate) {
                pts.emplace_back(cx + sub_radii[i] * cos_a[i], cy + sub_radii[i] * sin_a[i]);
                used_angles.push_back(angles[i]);
            }
        }

        if (pts.size() < 48) {
            return false;
        }

        const double tol_init = std::max(1.8, std::min(std::max(4.0, 0.04 * r_est), 1.2 * w_edge));
        std::vector<unsigned char> mask = ransacInitCircle(pts, r_est, tol_init);

        double fcx = cx;
        double fcy = cy;
        double fr = r_est;
        double frms = 0.0;
        std::vector<cv::Point2d> sub_pts;
        sub_pts.reserve(pts.size());

        for (int it = 0; it < 6; ++it) {
            sub_pts.clear();
            for (size_t idx = 0; idx < pts.size(); ++idx) {
                if (mask[idx] != 0) {
                    sub_pts.push_back(pts[idx]);
                }
            }
            if (sub_pts.size() < 36) {
                return false;
            }

            if (!fitCircleTaubinGN(sub_pts, fcx, fcy, fr, frms)) {
                return false;
            }

            std::vector<double> in_res;
            in_res.reserve(sub_pts.size());
            std::vector<double> all_res(pts.size(), 0.0);
            for (size_t idx = 0; idx < pts.size(); ++idx) {
                const double rv = std::abs(std::hypot(pts[idx].x - fcx, pts[idx].y - fcy) - fr);
                all_res[idx] = rv;
                if (mask[idx] != 0) {
                    in_res.push_back(rv);
                }
            }

            const double mad = 1.4826 * quantile(std::move(in_res), 0.5);
            double tol = 1.5;
            if (pass_idx == 0) {
                tol = std::max(0.85, std::min(std::max(2.5, 0.035 * fr), 3.0 * mad));
            } else {
                tol = std::max(0.80, std::min(std::max(1.8, 0.025 * fr), 2.8 * mad));
            }

            std::vector<unsigned char> next_mask(pts.size(), 0);
            size_t next_cnt = 0;
            for (size_t idx = 0; idx < pts.size(); ++idx) {
                if (all_res[idx] <= tol) {
                    next_mask[idx] = 1;
                    ++next_cnt;
                }
            }
            if (next_cnt < 36) {
                break;
            }
            if (next_mask == mask) {
                break;
            }
            mask = std::move(next_mask);
        }

        if (fr < 4.0 || fr > 0.48 * static_cast<double>(min_dim)) {
            return false;
        }
        if (fcx < 1.0 || fcx > static_cast<double>(w - 2) ||
            fcy < 1.0 || fcy > static_cast<double>(h - 2)) {
            return false;
        }

        std::vector<cv::Point2d> inlier_pts;
        std::vector<double> inlier_angles;
        inlier_pts.reserve(pts.size());
        inlier_angles.reserve(pts.size());
        for (size_t idx = 0; idx < pts.size(); ++idx) {
            if (mask[idx] != 0) {
                inlier_pts.push_back(pts[idx]);
                inlier_angles.push_back(used_angles[idx]);
            }
        }
        if (inlier_pts.size() < 48) {
            return false;
        }

        if (pass_idx == 1) {
            if (ib_cnt < 72) {
                return false;
            }

            const double inl_ratio = static_cast<double>(inlier_pts.size()) / static_cast<double>(std::max(1, ib_cnt));
            if (inl_ratio < 0.55) {
                return false;
            }

            // 相对圆度硬门槛：拦截局部暗污渍团等粗糙非圆特征，同时兼容边角像散小圆
            if (frms > std::max(0.75, 0.032 * fr)) {
                return false;
            }

            // 2 次与 4 次傅里叶谐波形状防伪：抑制正方形、菱形与扁椭圆
            double sum_c2 = 0.0;
            double sum_s2 = 0.0;
            double sum_c4 = 0.0;
            double sum_s4 = 0.0;
            for (size_t idx = 0; idx < inlier_pts.size(); ++idx) {
                const double dr_in = std::hypot(inlier_pts[idx].x - fcx, inlier_pts[idx].y - fcy) - fr;
                const double th = inlier_angles[idx];
                sum_c2 += dr_in * std::cos(2.0 * th);
                sum_s2 += dr_in * std::sin(2.0 * th);
                sum_c4 += dr_in * std::cos(4.0 * th);
                sum_s4 += dr_in * std::sin(4.0 * th);
            }
            const double inv_m = 1.0 / static_cast<double>(inlier_pts.size());
            const double e2 = 2.0 * std::hypot(sum_c2 * inv_m, sum_s2 * inv_m) / fr;
            const double e4 = 2.0 * std::hypot(sum_c4 * inv_m, sum_s4 * inv_m) / fr;
            if (e2 > 0.06 || e4 > 0.035) {
                return false;
            }

            // 8 扇区 360° 封闭性校验
            const double p80_pk = quantile(all_ib_pks, 0.80);
            const double sec_thr = std::max(2.0, 0.25 * p80_pk);
            constexpr int n_sectors = 8;
            constexpr int rays_per_sec = n_rays / n_sectors;
            int valid_sec = 0;
            int closed_sec = 0;
            std::vector<double> sec_pks;
            sec_pks.reserve(static_cast<size_t>(rays_per_sec + 1));

            for (int s = 0; s < n_sectors; ++s) {
                sec_pks.clear();
                const int i0 = s * n_rays / n_sectors;
                const int i1 = (s + 1) * n_rays / n_sectors;
                for (int i = i0; i < i1; ++i) {
                    if (ray_in_bounds[i] != 0) {
                        sec_pks.push_back(ray_peak_all[i]);
                    }
                }
                if (sec_pks.size() >= 10) {
                    ++valid_sec;
                    if (quantile(sec_pks, 0.5) >= sec_thr) {
                        ++closed_sec;
                    }
                }
            }

            if (valid_sec < 6 || closed_sec < valid_sec - 2) {
                return false;
            }

            final_inlier_pts = std::move(inlier_pts);
            final_inlier_angles = std::move(inlier_angles);
            final_med_pk = med_peak;
            final_inl_ratio = inl_ratio;
            final_sec_ratio = static_cast<double>(closed_sec) / static_cast<double>(valid_sec);
            final_rms = frms;
            final_closed_sec = closed_sec;
            final_valid_sec = valid_sec;
        }

        cx = fcx;
        cy = fcy;
        r_est = fr;
    }

    // 2c. 一阶背景平面去趋势环形对比度校验（同时兼容实心圆与空心圆环）
    const double r_out_min = r_est + std::clamp(0.65 * w_edge + 1.5, 2.5, 14.0);
    const double r_out_max = r_est + std::clamp(0.35 * r_est + 0.8 * w_edge, 7.0, 42.0);
    const double r_in_max = std::max(0.0, r_est - std::clamp(0.55 * w_edge + 1.0, 1.8, 12.0));
    const double r_in_min = (r_est >= 14.0) ? std::max(0.0, r_est - std::clamp(0.30 * r_est + 0.5 * w_edge, 4.5, 28.0)) : 0.0;

    constexpr int n_ang_out = 120;
    constexpr int n_rad_out = 8;
    cv::Mat map_out_x(n_ang_out, n_rad_out, CV_32FC1);
    cv::Mat map_out_y(n_ang_out, n_rad_out, CV_32FC1);

    for (int i = 0; i < n_ang_out; ++i) {
        const double th = (2.0 * kPi * static_cast<double>(i)) / static_cast<double>(n_ang_out);
        const double ct = std::cos(th);
        const double st = std::sin(th);
        float* mx_row = map_out_x.ptr<float>(i);
        float* my_row = map_out_y.ptr<float>(i);
        for (int j = 0; j < n_rad_out; ++j) {
            const double frac = static_cast<double>(j) / static_cast<double>(n_rad_out - 1);
            const double rr = r_out_min + frac * (r_out_max - r_out_min);
            mx_row[j] = static_cast<float>(cx + ct * rr);
            my_row[j] = static_cast<float>(cy + st * rr);
        }
    }

    cv::Mat out_patch;
    cv::remap(img_f, out_patch, map_out_x, map_out_y, cv::INTER_LINEAR, cv::BORDER_REPLICATE);

    std::vector<double> out_vals;
    std::vector<double> out_dx;
    std::vector<double> out_dy;
    out_vals.reserve(n_ang_out * n_rad_out);
    out_dx.reserve(n_ang_out * n_rad_out);
    out_dy.reserve(n_ang_out * n_rad_out);

    double s_xx = 0.0;
    double s_xy = 0.0;
    double s_x = 0.0;
    double s_yy = 0.0;
    double s_y = 0.0;
    double s_1 = 0.0;
    double s_vx = 0.0;
    double s_vy = 0.0;
    double s_v = 0.0;

    for (int i = 0; i < n_ang_out; ++i) {
        const float* mx_row = map_out_x.ptr<float>(i);
        const float* my_row = map_out_y.ptr<float>(i);
        const float* val_row = out_patch.ptr<float>(i);
        for (int j = 0; j < n_rad_out; ++j) {
            const double sx = static_cast<double>(mx_row[j]);
            const double sy = static_cast<double>(my_row[j]);
            if (sx >= 0.0 && sx <= static_cast<double>(w - 1) &&
                sy >= 0.0 && sy <= static_cast<double>(h - 1)) {
                const double dx = sx - cx;
                const double dy = sy - cy;
                const double v = static_cast<double>(val_row[j]);
                out_vals.push_back(v);
                out_dx.push_back(dx);
                out_dy.push_back(dy);
                s_xx += dx * dx;
                s_xy += dx * dy;
                s_x += dx;
                s_yy += dy * dy;
                s_y += dy;
                s_1 += 1.0;
                s_vx += v * dx;
                s_vy += v * dy;
                s_v += v;
            }
        }
    }

    if (out_vals.size() < 30) {
        return false;
    }

    const cv::Matx33d gram(
        s_xx, s_xy, s_x,
        s_xy, s_yy, s_y,
        s_x, s_y, s_1
    );
    const cv::Vec3d rhs(s_vx, s_vy, s_v);
    cv::Vec3d plane_coef;
    if (!cv::solve(gram, rhs, plane_coef, cv::DECOMP_SVD)) {
        plane_coef = cv::Vec3d(0.0, 0.0, quantile(out_vals, 0.5));
    }

    std::vector<double> out_res(out_vals.size());
    for (size_t idx = 0; idx < out_vals.size(); ++idx) {
        const double bg_pred = plane_coef[0] * out_dx[idx] + plane_coef[1] * out_dy[idx] + plane_coef[2];
        out_res[idx] = out_vals[idx] - bg_pred;
    }
    const double out_med = quantile(out_res, 0.5);
    for (double& rv : out_res) {
        rv = std::abs(rv - out_med);
    }
    const double out_mad = 1.4826 * quantile(std::move(out_res), 0.5);

    // 沿内点角度采样内环区域（天然适应局部遮挡与空心环）
    const int n_ang_in = static_cast<int>(final_inlier_angles.size());
    constexpr int n_rad_in = 6;
    cv::Mat map_in_x(n_ang_in, n_rad_in, CV_32FC1);
    cv::Mat map_in_y(n_ang_in, n_rad_in, CV_32FC1);

    for (int i = 0; i < n_ang_in; ++i) {
        const double th = final_inlier_angles[static_cast<size_t>(i)];
        const double ct = std::cos(th);
        const double st = std::sin(th);
        float* mx_row = map_in_x.ptr<float>(i);
        float* my_row = map_in_y.ptr<float>(i);
        for (int j = 0; j < n_rad_in; ++j) {
            const double frac = static_cast<double>(j) / static_cast<double>(n_rad_in - 1);
            const double rr = r_in_min + frac * (r_in_max - r_in_min);
            mx_row[j] = static_cast<float>(cx + ct * rr);
            my_row[j] = static_cast<float>(cy + st * rr);
        }
    }

    cv::Mat in_patch;
    cv::remap(img_f, in_patch, map_in_x, map_in_y, cv::INTER_LINEAR, cv::BORDER_REPLICATE);

    std::vector<double> in_net;
    in_net.reserve(static_cast<size_t>(n_ang_in * n_rad_in));
    for (int i = 0; i < n_ang_in; ++i) {
        const float* mx_row = map_in_x.ptr<float>(i);
        const float* my_row = map_in_y.ptr<float>(i);
        const float* val_row = in_patch.ptr<float>(i);
        for (int j = 0; j < n_rad_in; ++j) {
            const double sx = static_cast<double>(mx_row[j]);
            const double sy = static_cast<double>(my_row[j]);
            if (sx >= 0.0 && sx <= static_cast<double>(w - 1) &&
                sy >= 0.0 && sy <= static_cast<double>(h - 1)) {
                const double bg_pred = plane_coef[0] * (sx - cx) + plane_coef[1] * (sy - cy) + plane_coef[2];
                in_net.push_back((static_cast<double>(val_row[j]) - bg_pred) * static_cast<double>(pol));
            }
        }
    }

    if (in_net.size() < 16) {
        return false;
    }

    const double contrast = quantile(in_net, 0.5);
    const double snr = contrast / std::max(1.0, out_mad);
    if (contrast < 7.0 || snr < 3.6) {
        return false;
    }
    if (final_med_pk < std::max(2.2, 0.14 * contrast)) {
        return false;
    }

    // 台阶虚坡抑制：若拟出陡峭外环平面且外环拟合残差过大，则拒识大台阶旁假斑点（保留强线性渐变真圆）
    const double plane_span = std::hypot(plane_coef[0], plane_coef[1]) * (2.0 * r_est);
    if (plane_span > 0.85 * contrast + 8.0 && out_mad > 0.08 * plane_span) {
        return false;
    }

    int core_hit = 0;
    const double core_gate = 0.30 * contrast;
    std::vector<double> in_dev(in_net.size());
    for (size_t idx = 0; idx < in_net.size(); ++idx) {
        if (in_net[idx] > core_gate) {
            ++core_hit;
        }
        in_dev[idx] = std::abs(in_net[idx] - contrast);
    }

    const double core_ok = static_cast<double>(core_hit) / static_cast<double>(in_net.size());
    const double in_mad = 1.4826 * quantile(std::move(in_dev), 0.5);
    if (core_ok < 0.72 || in_mad > std::max(0.28 * contrast, 1.8 * out_mad)) {
        return false;
    }

    if (final_closed_sec <= final_valid_sec - 2) {
        if (snr < 5.0 || in_mad > std::max(0.20 * contrast, 1.4 * out_mad)) {
            return false;
        }
    }

    // 实心圆核软奖励（不拒识空心圆环，仅在同等条件下偏向实心主目标）
    constexpr int n_core_ang = 30;
    constexpr int n_core_rad = 4;
    cv::Mat map_core_x(n_core_ang, n_core_rad, CV_32FC1);
    cv::Mat map_core_y(n_core_ang, n_core_rad, CV_32FC1);
    for (int i = 0; i < n_core_ang; ++i) {
        const double th = (2.0 * kPi * static_cast<double>(i)) / static_cast<double>(n_core_ang);
        const double ct = std::cos(th);
        const double st = std::sin(th);
        float* mx_row = map_core_x.ptr<float>(i);
        float* my_row = map_core_y.ptr<float>(i);
        for (int j = 0; j < n_core_rad; ++j) {
            const double rr = (0.45 * r_est * static_cast<double>(j)) / static_cast<double>(n_core_rad - 1);
            mx_row[j] = static_cast<float>(cx + ct * rr);
            my_row[j] = static_cast<float>(cy + st * rr);
        }
    }

    cv::Mat core_patch;
    cv::remap(img_f, core_patch, map_core_x, map_core_y, cv::INTER_LINEAR, cv::BORDER_REPLICATE);
    std::vector<double> core_net;
    core_net.reserve(n_core_ang * n_core_rad);
    for (int i = 0; i < n_core_ang; ++i) {
        const float* mx_row = map_core_x.ptr<float>(i);
        const float* my_row = map_core_y.ptr<float>(i);
        const float* val_row = core_patch.ptr<float>(i);
        for (int j = 0; j < n_core_rad; ++j) {
            const double sx = static_cast<double>(mx_row[j]);
            const double sy = static_cast<double>(my_row[j]);
            if (sx >= 0.0 && sx <= static_cast<double>(w - 1) &&
                sy >= 0.0 && sy <= static_cast<double>(h - 1)) {
                const double bg_pred = plane_coef[0] * (sx - cx) + plane_coef[1] * (sy - cy) + plane_coef[2];
                core_net.push_back((static_cast<double>(val_row[j]) - bg_pred) * static_cast<double>(pol));
            }
        }
    }
    const bool is_solid = (!core_net.empty() && quantile(std::move(core_net), 0.5) > 0.35 * contrast);

    // 十字臂拓扑上下文探测：在 [4*R, min(30*R, max_len)] 探测正交及 45° 对角十字臂先验
    const double max_arm_len = std::min(30.0 * r_est, 0.5 * std::hypot(static_cast<double>(w), static_cast<double>(h)));
    const double arm_r0 = std::max(2.5 * r_est, std::min(4.0 * r_est, 0.7 * max_arm_len));
    int best_arm_hits = 0;

    if (max_arm_len > arm_r0 + 2.0) {
        constexpr int n_arm_pts = 24;
        const std::array<double, 2> base_angles = {0.0, 0.25 * kPi};
        std::vector<double> arm_vals;
        arm_vals.reserve(n_arm_pts);

        for (double base_ang : base_angles) {
            int hits = 0;
            for (int ka = 0; ka < 4; ++ka) {
                const double th = base_ang + static_cast<double>(ka) * 0.5 * kPi;
                const double ct = std::cos(th);
                const double st = std::sin(th);

                cv::Mat ax_map(1, n_arm_pts, CV_32FC1);
                cv::Mat ay_map(1, n_arm_pts, CV_32FC1);
                float* ax_ptr = ax_map.ptr<float>(0);
                float* ay_ptr = ay_map.ptr<float>(0);

                for (int j = 0; j < n_arm_pts; ++j) {
                    const double frac = static_cast<double>(j) / static_cast<double>(n_arm_pts - 1);
                    const double rr = arm_r0 + frac * (max_arm_len - arm_r0);
                    ax_ptr[j] = static_cast<float>(cx + ct * rr);
                    ay_ptr[j] = static_cast<float>(cy + st * rr);
                }

                cv::Mat a_patch;
                cv::remap(img_f, a_patch, ax_map, ay_map, cv::INTER_LINEAR, cv::BORDER_REPLICATE);
                const float* a_ptr = a_patch.ptr<float>(0);

                arm_vals.clear();
                for (int j = 0; j < n_arm_pts; ++j) {
                    const double sx = static_cast<double>(ax_ptr[j]);
                    const double sy = static_cast<double>(ay_ptr[j]);
                    if (sx >= 0.0 && sx <= static_cast<double>(w - 1) &&
                        sy >= 0.0 && sy <= static_cast<double>(h - 1)) {
                        const double bg_pred = plane_coef[0] * (sx - cx) + plane_coef[1] * (sy - cy) + plane_coef[2];
                        arm_vals.push_back((static_cast<double>(a_ptr[j]) - bg_pred) * static_cast<double>(pol));
                    }
                }

                if (arm_vals.size() >= 3 && quantile(arm_vals, 0.80) > 0.35 * contrast) {
                    ++hits;
                }
            }
            best_arm_hits = std::max(best_arm_hits, hits);
        }
    }

    const double arm_score = (best_arm_hits >= 2) ? static_cast<double>(best_arm_hits - 1) / 3.0 : 0.0;
    const double diag_half = 0.5 * std::hypot(static_cast<double>(w), static_cast<double>(h));
    const double dist_c = std::hypot(cx - 0.5 * static_cast<double>(w), cy - 0.5 * static_cast<double>(h));

    const double q_geom = (0.55 * final_inl_ratio + 0.45 * final_sec_ratio) /
                          (1.0 + 12.0 * (final_rms / std::max(6.0, r_est)));
    const double q_snr = std::min(2.5, std::log1p(snr) / std::log1p(12.0)) * std::min(1.6, contrast / 20.0);
    const double q_scale = std::pow(std::min(r_est, 0.35 * static_cast<double>(min_dim)), 0.65);
    const double q_center = 1.0 / (1.0 + 0.18 * (dist_c / std::max(1.0, diag_half)));

    out.cx = cx;
    out.cy = cy;
    out.r = r_est;
    out.rms = final_rms;
    out.circularity = computePolygonCircularity(final_inlier_pts, final_rms, r_est);
    out.score = q_geom * (0.4 + 0.6 * q_snr) * q_scale * q_center *
                (is_solid ? 1.15 : 1.0) * (1.0 + 0.85 * arm_score);

    out.contour.clear();
    out.contour.reserve(final_inlier_pts.size());
    for (const auto& p : final_inlier_pts) {
        out.contour.emplace_back(cvRound(p.x), cvRound(p.y));
    }

    return true;
}

// 阶段 3：绘制自适应高分辨率检测与中心偏移诊断图
void drawCircleDiagnostic(
    const cv::Mat& mono8,
    const CircleDetectionResult& result,
    const std::vector<cv::Point>& contour,
    cv::Mat& result_bgr
) {
    cv::cvtColor(mono8, result_bgr, cv::COLOR_GRAY2BGR);

    const int img_w = mono8.cols;
    const int img_h = mono8.rows;
    const double ui_scale = std::clamp(static_cast<double>(std::min(img_w, img_h)) / 1024.0, 1.0, 2.8);
    const int line_thick = std::max(2, static_cast<int>(std::llround(1.6 * ui_scale)));
    const int marker_sz = static_cast<int>(std::llround(36.0 * ui_scale));
    const double lbl_font = 0.52 * ui_scale;
    const int lbl_thick = std::max(1, static_cast<int>(std::llround(ui_scale)));
    const int safe_pad = static_cast<int>(std::llround(12.0 * ui_scale));

    auto clampTextOrigin = [&](const cv::Point& desired, const std::string& text, double font_scale, int thick) -> cv::Point {
        int baseline = 0;
        const cv::Size sz = cv::getTextSize(text, cv::FONT_HERSHEY_SIMPLEX, font_scale, thick, &baseline);
        const int x_max = std::max(safe_pad, img_w - sz.width - safe_pad);
        const int y_min = std::min(img_h - safe_pad, sz.height + safe_pad);
        const int y_max = std::max(y_min, img_h - safe_pad - baseline);
        return cv::Point(
            std::clamp(desired.x, safe_pad, x_max),
            std::clamp(desired.y, y_min, y_max)
        );
    };

    // 1. 绘制图像中心（红色十字及动态防遮挡文字）
    const cv::Point img_center_pt(cvRound(result.image_center.x), cvRound(result.image_center.y));
    cv::drawMarker(result_bgr, img_center_pt, cv::Scalar(0, 0, 255), cv::MARKER_CROSS, marker_sz, line_thick, cv::LINE_AA);

    const std::string img_lbl = cv::format("ImgCenter(%.1f, %.1f)", result.image_center.x, result.image_center.y);
    int img_lbl_base = 0;
    const cv::Size img_lbl_sz = cv::getTextSize(img_lbl, cv::FONT_HERSHEY_SIMPLEX, lbl_font, lbl_thick, &img_lbl_base);
    const int off_x_step = static_cast<int>(std::llround(18.0 * ui_scale));
    const int off_y_dn = static_cast<int>(std::llround(28.0 * ui_scale));
    const int off_y_up = static_cast<int>(std::llround(16.0 * ui_scale));

    cv::Point img_text_org(
        (result.offset_x < 0.0) ? (img_center_pt.x + off_x_step) : (img_center_pt.x - img_lbl_sz.width - off_x_step),
        (result.offset_y < 0.0) ? (img_center_pt.y + off_y_dn) : (img_center_pt.y - off_y_up)
    );
    img_text_org = clampTextOrigin(img_text_org, img_lbl, lbl_font, lbl_thick);
    cv::putText(result_bgr, img_lbl, img_text_org, cv::FONT_HERSHEY_SIMPLEX, lbl_font, cv::Scalar(0, 0, 255), lbl_thick, cv::LINE_AA);

    // 2. 绘制实际采得的亚像素边缘内点（亮黄色圆点/短段，避免遮挡缺口拉直线）
    const int pt_rad = std::max(1, static_cast<int>(std::llround(1.5 * ui_scale)));
    for (const auto& pt : contour) {
        cv::circle(result_bgr, pt, pt_rad, cv::Scalar(0, 255, 255), cv::FILLED, cv::LINE_AA);
    }

    // 3. 绘制拟合圆周（青色理想圆环）
    const cv::Point circle_center_pt(cvRound(result.circle_center.x), cvRound(result.circle_center.y));
    const int draw_radius = std::max(1, cvRound(result.radius));
    cv::circle(result_bgr, circle_center_pt, draw_radius, cv::Scalar(255, 255, 0), line_thick, cv::LINE_AA);

    // 4. 绘制圆中心（绿色十字及动态文字）
    cv::drawMarker(result_bgr, circle_center_pt, cv::Scalar(0, 255, 0), cv::MARKER_CROSS, marker_sz, line_thick, cv::LINE_AA);

    const std::string cir_lbl = cv::format("CircleCenter(%.2f, %.2f)", result.circle_center.x, result.circle_center.y);
    int cir_lbl_base = 0;
    const cv::Size cir_lbl_sz = cv::getTextSize(cir_lbl, cv::FONT_HERSHEY_SIMPLEX, lbl_font, lbl_thick, &cir_lbl_base);
    cv::Point cir_text_org(
        (result.offset_x >= 0.0) ? (circle_center_pt.x + off_x_step) : (circle_center_pt.x - cir_lbl_sz.width - off_x_step),
        (result.offset_y >= 0.0) ? (circle_center_pt.y + off_y_dn) : (circle_center_pt.y - off_y_up)
    );
    cir_text_org = clampTextOrigin(cir_text_org, cir_lbl, lbl_font, lbl_thick);
    cv::putText(result_bgr, cir_lbl, cir_text_org, cv::FONT_HERSHEY_SIMPLEX, lbl_font, cv::Scalar(0, 255, 0), lbl_thick, cv::LINE_AA);

    // 5. 绘制两中心间偏移矢量连线（洋红色）
    cv::line(result_bgr, img_center_pt, circle_center_pt, cv::Scalar(255, 0, 255), line_thick, cv::LINE_AA);

    // 6. 左上角自适应尺寸半透明信息展示面板
    const std::string text_offset = cv::format("Offset: dx=%.3f px, dy=%.3f px", result.offset_x, result.offset_y);
    const std::string text_circle = cv::format("Circle: R=%.3f px, Circ=%.3f, RMS=%.3f", result.radius, result.circularity, result.rms_residual);

    const double hud_font = 0.70 * ui_scale;
    const int hud_thick = std::max(1, static_cast<int>(std::llround(1.6 * ui_scale)));
    int base1 = 0;
    int base2 = 0;
    const cv::Size sz1 = cv::getTextSize(text_offset, cv::FONT_HERSHEY_SIMPLEX, hud_font, hud_thick, &base1);
    const cv::Size sz2 = cv::getTextSize(text_circle, cv::FONT_HERSHEY_SIMPLEX, hud_font, hud_thick, &base2);

    const int margin_x = static_cast<int>(std::llround(18.0 * ui_scale));
    const int margin_y = static_cast<int>(std::llround(18.0 * ui_scale));
    const int pad_x = static_cast<int>(std::llround(14.0 * ui_scale));
    const int pad_y = static_cast<int>(std::llround(12.0 * ui_scale));
    const int line_gap = static_cast<int>(std::llround(12.0 * ui_scale));

    const int box_w = std::max(sz1.width, sz2.width) + 2 * pad_x;
    const int box_h = sz1.height + sz2.height + line_gap + 2 * pad_y + base2;
    const cv::Rect bg_rect(
        margin_x - pad_x,
        margin_y - pad_y,
        std::min(box_w, img_w - std::max(0, margin_x - pad_x)),
        std::min(box_h, img_h - std::max(0, margin_y - pad_y))
    );

    if (bg_rect.width > 0 && bg_rect.height > 0 &&
        bg_rect.x >= 0 && bg_rect.y >= 0 &&
        bg_rect.x + bg_rect.width <= img_w && bg_rect.y + bg_rect.height <= img_h) {
        cv::Mat roi = result_bgr(bg_rect);
        cv::Mat black_box(roi.size(), CV_8UC3, cv::Scalar(0, 0, 0));
        cv::addWeighted(roi, 0.35, black_box, 0.65, 0.0, roi);
    }

    const int y_line1 = margin_y + sz1.height;
    const int y_line2 = y_line1 + line_gap + sz2.height;
    cv::putText(result_bgr, text_offset, cv::Point(margin_x, y_line1), cv::FONT_HERSHEY_SIMPLEX, hud_font, cv::Scalar(0, 255, 255), hud_thick, cv::LINE_AA);
    cv::putText(result_bgr, text_circle, cv::Point(margin_x, y_line2), cv::FONT_HERSHEY_SIMPLEX, hud_font, cv::Scalar(0, 255, 0), hud_thick, cv::LINE_AA);
}

} // namespace

Status CircleCenterOffsetModule::findCircleCenterOffset(
    const cv::Mat& mono8,
    CircleDetectionResult& result,
    cv::Mat& result_bgr
) {
    if (mono8.empty()) {
        return Status::Error(ErrorCode::ImageEmpty, "输入图像为空");
    }
    if (mono8.type() != CV_8UC1) {
        return Status::Error(ErrorCode::ImageFormatMismatch, "仅支持 CV_8UC1 (Mono8) 灰度图像");
    }
    if (mono8.cols < 16 || mono8.rows < 16) {
        return Status::Error(ErrorCode::InvalidParam, "图像尺寸过小，无法进行特征提取");
    }

    const int img_w = mono8.cols;
    const int img_h = mono8.rows;
    const Point2D image_center(static_cast<double>(img_w) * 0.5, static_cast<double>(img_h) * 0.5);

    double g_min = 0.0;
    double g_max = 0.0;
    cv::minMaxLoc(mono8, &g_min, &g_max);
    if ((g_max - g_min) < 6.0) {
        return Status::Error(ErrorCode::FeatureNotFound, "未能在图像中检测到符合条件的圆形特征");
    }

    const std::vector<CoarseCandidate> coarse = proposeCircleCandidates(mono8, false);
    cv::Mat img_f;
    std::vector<VerifiedCandidate> verified;

    if (!coarse.empty()) {
        mono8.convertTo(img_f, CV_32F);
        verified.reserve(coarse.size());
        for (const auto& c : coarse) {
            VerifiedCandidate vc;
            if (refineAndVerifyCircle(img_f, c, vc)) {
                verified.push_back(std::move(vc));
            }
        }
    }

    // 超高分辨率图像若下采样金字塔未检出目标，回退至原图尺度补检微小圆点
    if (verified.empty() && std::max(img_w, img_h) >= 2500) {
        const std::vector<CoarseCandidate> tiny_coarse = proposeCircleCandidates(mono8, true);
        if (!tiny_coarse.empty()) {
            if (img_f.empty()) {
                mono8.convertTo(img_f, CV_32F);
            }
            verified.reserve(tiny_coarse.size());
            for (const auto& c : tiny_coarse) {
                VerifiedCandidate vc;
                if (refineAndVerifyCircle(img_f, c, vc)) {
                    verified.push_back(std::move(vc));
                }
            }
        }
    }

    if (verified.empty()) {
        return Status::Error(ErrorCode::FeatureNotFound, "未能在图像中检测到符合条件的圆形特征");
    }

    // 选择综合物理与几何质量评分最高的最佳圆目标
    const auto best_it = std::max_element(verified.begin(), verified.end(), [](const VerifiedCandidate& a, const VerifiedCandidate& b) {
        return a.score < b.score;
    });
    const VerifiedCandidate& best = *best_it;

    result.circle_center = Point2D(best.cx, best.cy);
    result.radius = best.r;
    result.image_center = image_center;
    result.offset_x = best.cx - image_center.x;
    result.offset_y = best.cy - image_center.y;
    result.circularity = best.circularity;
    result.rms_residual = best.rms;

    drawCircleDiagnostic(mono8, result, best.contour, result_bgr);

    return Status::OK();
}

} // namespace wafer_calib
