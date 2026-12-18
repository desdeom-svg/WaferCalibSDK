#include "wafer_calib/c_api/wafer_calib_c.h"

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <limits>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace {

/**
 * @brief 按需诊断日志写入器：仅当设置环境变量 WAFER_EDGE_CIRCLE_LOG 时写盘，平时零开销。
 */
class DiagLog {
public:
    DiagLog() {
        const std::string log_path = getEnvLogPath();
        if (!log_path.empty()) {
            enabled_ = true;
            path_ = log_path;
        }
    }

    ~DiagLog() {
        flush();
    }

    bool enabled() const {
        return enabled_;
    }

    std::ostringstream& stream() {
        return oss_;
    }

    void flush() {
        if (!enabled_) {
            return;
        }
        static std::mutex s_log_mutex;
        std::lock_guard<std::mutex> lock(s_log_mutex);
        std::ofstream ofs(path_, std::ios::out | std::ios::app);
        if (!ofs.is_open()) {
            return;
        }
        std::time_t now = std::time(nullptr);
        std::tm tm_now{};
#ifdef _WIN32
        localtime_s(&tm_now, &now);
#else
        localtime_r(&now, &tm_now);
#endif
        char time_buf[32] = {0};
        std::strftime(time_buf, sizeof(time_buf), "%Y-%m-%d %H:%M:%S", &tm_now);
        ofs << "[" << time_buf << "]\n" << oss_.str() << "\n";
    }

private:
    static std::string getEnvLogPath() {
#ifdef _WIN32
        char* buf = nullptr;
        size_t len = 0;
        if (_dupenv_s(&buf, &len, "WAFER_EDGE_CIRCLE_LOG") == 0 && buf != nullptr) {
            std::string val(buf);
            std::free(buf);
            return val;
        }
        return {};
#else
        const char* val = std::getenv("WAFER_EDGE_CIRCLE_LOG");
        return (val != nullptr) ? std::string(val) : std::string();
#endif
    }

    bool enabled_ = false;
    std::string path_;
    std::ostringstream oss_;
};

struct View7DiagInfo {
    int dp_pts_count = 0;
    double min_depth_mm = 0.0;
    double max_depth_mm = 0.0;
    double g_raw_ref = 0.0;
    double g_ref = 0.0;
    double s_ref = 0.0;
    double rough_floor = 0.0;
};

struct NotchAngleDiag {
    int std_valid_sections = 0;
    std::array<int, 8> std_crossings{};
    bool used_fallback = false;
    int fallback_valid_sections = 0;
    double max_depth_mm = 0.0;
};

using Points = std::vector<cv::Point2d>;

/**
 * @brief 极坐标展平条带数据与几何映射参数。
 *        横轴 c 对应径向深度索引 s（由晶圆外侧指向内侧递增），
 *        纵轴 ri 对应绕参考圆心的极角射线索引。
 */
struct PolarStripData {
    cv::Mat strip;                  // CV_32FC1, n_theta x s_len
    cv::Mat valid;                  // CV_8UC1, 有效像素掩码 (0/255)
    std::vector<double> t_arc;      // 切向弧长坐标 (px), length = n_theta
    std::vector<double> s_grid;     // 径向坐标 s = r0_px - rho_px, length = s_len
    std::vector<double> th_grid;    // 极角坐标 (rad), length = n_theta
    double r0_px = 0.0;             // 视野中心到参考圆心的距离 (px)
    double du = 0.0;                // 图像坐标系下由外向内单位向量 X
    double dv = 0.0;                // 图像坐标系下由外向内单位向量 Y
    double tu = 0.0;                // 图像坐标系下切向单位向量 X
    double tv = 0.0;                // 图像坐标系下切向单位向量 Y
    double s_min = 0.0;             // 起始径向坐标 s_grid[0]
};

/**
 * @brief 单视野提取出的圆弧候选结构体
 */
struct ArcCandidate {
    Points world_pts;               // 物理世界坐标点集 (mm)
    cv::Point2d mid_pt;             // 弧段中点世界坐标 (mm)
    double mean_r = 0.0;            // 相对近似圆心的平均半径 (mm)
    double med_amp = 0.0;           // 边缘单调跳变幅度中位数 (灰度)
    double rms_px = 0.0;            // 局部二次曲线拟合 RMS 残差 (px)
    int count = 0;                  // 有效内点数
};

/**
 * @brief 多视野全局共圆共识结果
 */
struct ConsensusResult {
    cv::Vec3d circle;               // (cx_mm, cy_mm, radius_mm)
    std::vector<Points> groups;     // 各视野清洗后的物理坐标点集
    double rms_um = 0.0;            // 等权径向 RMS 残差 (um)
    double max_um = 0.0;            // 最大绝对径向残差 (um)
    int polarity = 1;               // +1=暗到亮(由外向内), -1=亮到暗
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

cv::Point2d toWorld(const cv::Point2d& p, const double* stage, int width, int height, double scale) {
    return {
        stage[0] + (p.x - static_cast<double>(width) * 0.5) * scale,
        stage[1] - (p.y - static_cast<double>(height) * 0.5) * scale
    };
}

/**
 * @brief 由三点解析求外接圆 (cx, cy, r)
 */
bool circleFrom3Points(
    const cv::Point2d& p1,
    const cv::Point2d& p2,
    const cv::Point2d& p3,
    cv::Vec3d& out_circle
) {
    const double ax = p1.x;
    const double ay = p1.y;
    const double bx = p2.x;
    const double by = p2.y;
    const double cx = p3.x;
    const double cy = p3.y;

    const double d = 2.0 * (ax * (by - cy) + bx * (cy - ay) + cx * (ay - by));
    if (std::abs(d) < 1e-9) {
        return false;
    }

    const double a2 = ax * ax + ay * ay;
    const double b2 = bx * bx + by * by;
    const double c2 = cx * cx + cy * cy;
    const double ux = (a2 * (by - cy) + b2 * (cy - ay) + c2 * (ay - by)) / d;
    const double uy = (a2 * (cx - bx) + b2 * (ax - cx) + c2 * (bx - ax)) / d;
    const double r = std::hypot(ax - ux, ay - uy);

    if (!std::isfinite(ux) || !std::isfinite(uy) || !std::isfinite(r) || r <= 1.0) {
        return false;
    }
    out_circle = cv::Vec3d(ux, uy, r);
    return true;
}

/**
 * @brief 多视野等权代数初解 + Gauss-Newton 正交几何圆拟合
 */
bool fitCircleGroups(const std::vector<Points>& groups, cv::Vec3d& circle) {
    if (groups.empty()) {
        return false;
    }
    size_t count = 0;
    for (const auto& group : groups) {
        if (group.empty()) {
            return false;
        }
        count += group.size();
    }
    if (count < 30) {
        return false;
    }

    const double num_groups = static_cast<double>(groups.size());
    cv::Point2d origin(0.0, 0.0);
    for (const auto& group : groups) {
        cv::Point2d mean(0.0, 0.0);
        for (const auto& p : group) {
            mean += p;
        }
        origin += mean * (1.0 / (num_groups * static_cast<double>(group.size())));
    }

    cv::Mat a(static_cast<int>(count), 3, CV_64F);
    cv::Mat b(static_cast<int>(count), 1, CV_64F);
    int row = 0;
    for (const auto& group : groups) {
        const double w = 1.0 / std::sqrt(static_cast<double>(group.size()));
        for (const auto& point : group) {
            const cv::Point2d p = point - origin;
            a.at<double>(row, 0) = 2.0 * p.x * w;
            a.at<double>(row, 1) = 2.0 * p.y * w;
            a.at<double>(row, 2) = w;
            b.at<double>(row, 0) = p.dot(p) * w;
            ++row;
        }
    }

    cv::Mat initial;
    if (!cv::solve(a, b, initial, cv::DECOMP_SVD)) {
        return false;
    }
    const double cx = initial.at<double>(0);
    const double cy = initial.at<double>(1);
    const double r2 = initial.at<double>(2) + cx * cx + cy * cy;
    if (!(r2 > 0.0) || !std::isfinite(r2)) {
        return false;
    }

    circle = cv::Vec3d(cx, cy, std::sqrt(r2));
    bool converged = false;
    for (int iteration = 0; iteration < 30; ++iteration) {
        row = 0;
        for (const auto& group : groups) {
            const double w = 1.0 / std::sqrt(static_cast<double>(group.size()));
            for (const auto& point : group) {
                const double x = circle[0] - (point.x - origin.x);
                const double y = circle[1] - (point.y - origin.y);
                const double d = std::hypot(x, y);
                if (d < 1e-12 || !std::isfinite(d)) {
                    return false;
                }
                a.at<double>(row, 0) = (x / d) * w;
                a.at<double>(row, 1) = (y / d) * w;
                a.at<double>(row, 2) = -w;
                b.at<double>(row, 0) = (circle[2] - d) * w;
                ++row;
            }
        }
        cv::Mat delta;
        if (!cv::solve(a, b, delta, cv::DECOMP_SVD)) {
            return false;
        }
        for (int j = 0; j < 3; ++j) {
            circle[j] += delta.at<double>(j);
        }
        if (cv::norm(delta) < 1e-10) {
            converged = true;
            break;
        }
    }

    circle[0] += origin.x;
    circle[1] += origin.y;
    return converged && std::isfinite(circle[0]) && std::isfinite(circle[1]) &&
           std::isfinite(circle[2]) && circle[2] > 0.0;
}

/**
 * @brief 将任意视野图像重采样到以参考圆心为极点的极坐标展平条带 (theta, s)。
 *        无论视野处于 45° 对角还是 0°/90° 正交方位，真实晶圆外圆弧均被展平为近水平线。
 */
bool extractPolarStrip(
    const cv::Mat& image,
    const double* stage_xy,
    const cv::Point2d& ref_center,
    double scale_mm_per_px,
    int n_theta,
    bool use_3tap,
    bool use_depth_window,
    double d_min_mm,
    double d_max_mm,
    double r_ref_mm,
    PolarStripData& out
) {
    const int w = image.cols;
    const int h = image.rows;
    const double vx = ref_center.x - stage_xy[0];
    const double vy = ref_center.y - stage_xy[1];
    const double r0_mm = std::hypot(vx, vy);
    if (r0_mm < 1.0 || n_theta < 16) {
        return false;
    }

    const double r0_px = r0_mm / scale_mm_per_px;
    const double du = vx / r0_mm;
    const double dv = -vy / r0_mm;
    const double tu = -dv;
    const double tv = du;

    const double hw = static_cast<double>(w) * 0.5;
    const double hh = static_cast<double>(h) * 0.5;
    const std::array<cv::Point2d, 4> corners = {
        cv::Point2d(-hw, -hh),
        cv::Point2d(hw, -hh),
        cv::Point2d(-hw, hh),
        cv::Point2d(hw, hh)
    };

    double th_min = std::numeric_limits<double>::max();
    double th_max = -std::numeric_limits<double>::max();
    double rho_min = std::numeric_limits<double>::max();
    double rho_max = -std::numeric_limits<double>::max();
    for (const auto& c : corners) {
        const double rx = c.x - r0_px * du;
        const double ry = c.y - r0_px * dv;
        const double c_cos = rx * (-du) + ry * (-dv);
        const double c_sin = rx * tu + ry * tv;
        const double c_rho = std::hypot(c_cos, c_sin);
        const double c_th = std::atan2(c_sin, c_cos);
        th_min = std::min(th_min, c_th);
        th_max = std::max(th_max, c_th);
        rho_min = std::min(rho_min, c_rho);
        rho_max = std::max(rho_max, c_rho);
    }

    const double margin = std::max(8.0, static_cast<double>(std::min(w, h)) * 0.012);
    double s_min = 0.0;
    double s_max = 0.0;
    if (use_depth_window) {
        const double r_ref_px = r_ref_mm / scale_mm_per_px;
        s_min = std::floor(d_min_mm / scale_mm_per_px) - (r_ref_px - r0_px);
        s_max = std::ceil(d_max_mm / scale_mm_per_px) - (r_ref_px - r0_px);
    } else {
        s_min = std::floor(r0_px - rho_max);
        s_max = std::ceil(r0_px - rho_min);
    }

    const int s_len = static_cast<int>(std::llround(s_max - s_min)) + 1;
    if (s_len < 30 || s_len > 20000) {
        return false;
    }

    out.r0_px = r0_px;
    out.du = du;
    out.dv = dv;
    out.tu = tu;
    out.tv = tv;
    out.s_min = s_min;

    out.th_grid.resize(n_theta);
    out.t_arc.resize(n_theta);
    const double dth_grid = (n_theta > 1) ? (th_max - th_min) / static_cast<double>(n_theta - 1) : 0.0;
    for (int ri = 0; ri < n_theta; ++ri) {
        out.th_grid[ri] = th_min + static_cast<double>(ri) * dth_grid;
        out.t_arc[ri] = r0_px * out.th_grid[ri];
    }

    out.s_grid.resize(s_len);
    std::vector<double> rho_grid(s_len);
    for (int c = 0; c < s_len; ++c) {
        out.s_grid[c] = s_min + static_cast<double>(c);
        rho_grid[c] = r0_px - out.s_grid[c];
    }

    out.strip.create(n_theta, s_len, CV_32FC1);
    out.valid.create(n_theta, s_len, CV_8UC1);

    const double u_origin = hw + r0_px * du;
    const double v_origin = hh + r0_px * dv;
    const double u_max_bound = static_cast<double>(w - 1) - margin;
    const double v_max_bound = static_cast<double>(h - 1) - margin;
    const double w_lim = static_cast<double>(w - 1);
    const double h_lim = static_cast<double>(h - 1);
    const double dth_tap = use_3tap ? (1.5 / std::max(100.0, r0_px)) : 0.0;

    auto sampleBilinear = [&](double u, double v) -> float {
        const double uc = std::max(0.0, std::min(w_lim, u));
        const double vc = std::max(0.0, std::min(h_lim, v));
        const int u0 = static_cast<int>(uc);
        const int v0 = static_cast<int>(vc);
        const int u1 = std::min(w - 1, u0 + 1);
        const int v1 = std::min(h - 1, v0 + 1);
        const double fu = uc - static_cast<double>(u0);
        const double fv = vc - static_cast<double>(v0);
        const unsigned char* row0 = image.ptr<unsigned char>(v0);
        const unsigned char* row1 = image.ptr<unsigned char>(v1);
        const double top = static_cast<double>(row0[u0]) * (1.0 - fu) + static_cast<double>(row0[u1]) * fu;
        const double bot = static_cast<double>(row1[u0]) * (1.0 - fu) + static_cast<double>(row1[u1]) * fu;
        return static_cast<float>(top * (1.0 - fv) + bot * fv);
    };

    for (int ri = 0; ri < n_theta; ++ri) {
        const double th = out.th_grid[ri];
        const double ct = std::cos(th);
        const double st = std::sin(th);
        const double ax = ct * (-du) + st * tu;
        const double ay = ct * (-dv) + st * tv;

        float* strip_row = out.strip.ptr<float>(ri);
        unsigned char* valid_row = out.valid.ptr<unsigned char>(ri);

        if (!use_3tap) {
            for (int c = 0; c < s_len; ++c) {
                const double rho = rho_grid[c];
                const double u = u_origin + rho * ax;
                const double v = v_origin + rho * ay;
                valid_row[c] = (u >= margin && u <= u_max_bound && v >= margin && v <= v_max_bound) ? 255 : 0;
                strip_row[c] = sampleBilinear(u, v);
            }
        } else {
            const double ct_m = std::cos(th - dth_tap);
            const double st_m = std::sin(th - dth_tap);
            const double ax_m = ct_m * (-du) + st_m * tu;
            const double ay_m = ct_m * (-dv) + st_m * tv;

            const double ct_p = std::cos(th + dth_tap);
            const double st_p = std::sin(th + dth_tap);
            const double ax_p = ct_p * (-du) + st_p * tu;
            const double ay_p = ct_p * (-dv) + st_p * tv;

            for (int c = 0; c < s_len; ++c) {
                const double rho = rho_grid[c];
                const double u = u_origin + rho * ax;
                const double v = v_origin + rho * ay;
                valid_row[c] = (u >= margin && u <= u_max_bound && v >= margin && v <= v_max_bound) ? 255 : 0;

                const float s0 = sampleBilinear(u, v);
                const float sm_tap = sampleBilinear(u_origin + rho * ax_m, v_origin + rho * ay_m);
                const float sp_tap = sampleBilinear(u_origin + rho * ax_p, v_origin + rho * ay_p);
                strip_row[c] = (sm_tap + s0 + sp_tap) * (1.0f / 3.0f);
            }
        }
    }

    return true;
}

/**
 * @brief 计算径向精细一阶导数与 O(1) 前缀和中尺度区域阶跃（可选计算单侧/外侧局部粗糙度）。
 */
void computeRadialFeatures(
    const cv::Mat& strip,
    const cv::Mat& valid,
    double sigma_r,
    int win_med,
    int gap,
    cv::Mat& sm_out,
    cv::Mat& grad_out,
    cv::Mat& step_out,
    cv::Mat* min_rough_out,
    cv::Mat* outer_rough_out = nullptr
) {
    const int n_th = strip.rows;
    const int s_len = strip.cols;
    const int ksize = static_cast<int>(std::llround(sigma_r * 6.0)) | 1;
    cv::GaussianBlur(strip, sm_out, cv::Size(ksize, 1), sigma_r, 0.0, cv::BORDER_REPLICATE);

    grad_out = cv::Mat::zeros(n_th, s_len, CV_32FC1);
    for (int ri = 0; ri < n_th; ++ri) {
        const float* s_ptr = sm_out.ptr<float>(ri);
        float* g_ptr = grad_out.ptr<float>(ri);
        for (int c = 1; c < s_len - 1; ++c) {
            g_ptr[c] = 0.5f * (s_ptr[c + 1] - s_ptr[c - 1]);
        }
    }

    step_out = cv::Mat::zeros(n_th, s_len, CV_32FC1);
    const bool need_rough = (min_rough_out != nullptr || outer_rough_out != nullptr);
    if (min_rough_out != nullptr) {
        min_rough_out->create(n_th, s_len, CV_32FC1);
        min_rough_out->setTo(cv::Scalar(10.0f));
    }
    if (outer_rough_out != nullptr) {
        outer_rough_out->create(n_th, s_len, CV_32FC1);
        outer_rough_out->setTo(cv::Scalar(10.0f));
    }

    std::vector<double> pref_s(s_len + 1, 0.0);
    std::vector<double> pref_g;
    std::vector<double> pref_gs;
    if (need_rough) {
        pref_g.resize(s_len + 1, 0.0);
        pref_gs.resize(s_len + 1, 0.0);
    }
    const int off_s = win_med / 2 + gap;
    const int win_rough = win_med * 2;

    for (int ri = 0; ri < n_th; ++ri) {
        const unsigned char* v_ptr = valid.ptr<unsigned char>(ri);
        const float* s_ptr = sm_out.ptr<float>(ri);
        const float* g_ptr = grad_out.ptr<float>(ri);

        int idx0 = -1;
        int idx1 = -1;
        for (int c = 0; c < s_len; ++c) {
            if (v_ptr[c] != 0) {
                if (idx0 < 0) {
                    idx0 = c;
                }
                idx1 = c;
            }
        }
        if (idx0 < 0) {
            continue;
        }

        pref_s[0] = 0.0;
        if (need_rough) {
            pref_g[0] = 0.0;
            pref_gs[0] = 0.0;
        }
        for (int c = 0; c < s_len; ++c) {
            const int c_clamped = std::max(idx0, std::min(idx1, c));
            pref_s[c + 1] = pref_s[c] + static_cast<double>(s_ptr[c_clamped]);
            if (need_rough) {
                pref_g[c + 1] = pref_g[c] + static_cast<double>(std::abs(g_ptr[c]));
                pref_gs[c + 1] = pref_gs[c] + static_cast<double>(g_ptr[c]);
            }
        }

        float* step_row = step_out.ptr<float>(ri);
        float* rough_row = (min_rough_out != nullptr) ? min_rough_out->ptr<float>(ri) : nullptr;
        float* outer_row = (outer_rough_out != nullptr) ? outer_rough_out->ptr<float>(ri) : nullptr;

        for (int c = off_s; c < s_len - off_s; ++c) {
            const int l0 = std::max(0, c - gap - win_med);
            const int l1 = std::max(l0 + 1, c - gap);
            const int r0 = std::min(s_len - 1, c + gap + 1);
            const int r1 = std::min(s_len, c + gap + 1 + win_med);

            const double mean_left = (pref_s[l1] - pref_s[l0]) / static_cast<double>(l1 - l0);
            const double mean_right = (pref_s[r1] - pref_s[r0]) / static_cast<double>(r1 - r0);
            step_row[c] = static_cast<float>(mean_right - mean_left);

            if (need_rough) {
                // 使用有符号/绝对梯度前缀和差值计算单侧非单调振荡粗糙度，对单调斜坡零惩罚而仅抑制周期性车刀纹与振荡噪点
                const int rl0 = std::max(0, c - gap - win_rough);
                const int rl1 = std::max(rl0 + 1, c - gap);
                const int rr0 = std::min(s_len - 1, c + gap + 1);
                const int rr1 = std::min(s_len, c + gap + 1 + win_rough);
                const double r_left = std::max(
                    0.0,
                    (pref_g[rl1] - pref_g[rl0]) - std::abs(pref_gs[rl1] - pref_gs[rl0])
                ) / static_cast<double>(rl1 - rl0);
                const double r_right = std::max(
                    0.0,
                    (pref_g[rr1] - pref_g[rr0]) - std::abs(pref_gs[rr1] - pref_gs[rr0])
                ) / static_cast<double>(rr1 - rr0);
                if (rough_row != nullptr) {
                    rough_row[c] = static_cast<float>(std::min(r_left, r_right));
                }
                if (outer_row != nullptr) {
                    outer_row[c] = static_cast<float>(r_left);
                }
            }
        }
    }
}

/**
 * @brief 在离散极坐标候选点集上执行 4 次迭代鲁棒二次拟合与物理几何校验
 */
bool fitRobustQuadraticArc(
    const std::vector<double>& ta,
    const std::vector<double>& sa,
    const std::vector<double>& amps,
    int min_pts,
    double min_span_px,
    double max_slope,
    double max_rms_px,
    std::vector<double>& out_t,
    std::vector<double>& out_s,
    double& out_med_amp,
    double& out_rms_px
) {
    const size_t n = ta.size();
    if (n < static_cast<size_t>(min_pts)) {
        return false;
    }

    double t_min = ta[0];
    double t_max = ta[0];
    for (double t : ta) {
        t_min = std::min(t_min, t);
        t_max = std::max(t_max, t);
    }
    const double tc = 0.5 * (t_min + t_max);
    const double tsc = std::max(1.0, min_span_px / 0.18);

    std::vector<unsigned char> mask(n, 1);
    cv::Mat coef;
    for (int iter = 0; iter < 4; ++iter) {
        int inlier_cnt = 0;
        for (size_t idx = 0; idx < n; ++idx) {
            if (mask[idx] != 0) {
                ++inlier_cnt;
            }
        }
        if (inlier_cnt < min_pts) {
            return false;
        }

        cv::Mat A(inlier_cnt, 3, CV_64F);
        cv::Mat B(inlier_cnt, 1, CV_64F);
        int row = 0;
        for (size_t idx = 0; idx < n; ++idx) {
            if (mask[idx] != 0) {
                const double tn = (ta[idx] - tc) / tsc;
                A.at<double>(row, 0) = 1.0;
                A.at<double>(row, 1) = tn;
                A.at<double>(row, 2) = tn * tn;
                B.at<double>(row, 0) = sa[idx];
                ++row;
            }
        }
        if (!cv::solve(A, B, coef, cv::DECOMP_SVD)) {
            return false;
        }

        const double c0 = coef.at<double>(0);
        const double c1 = coef.at<double>(1);
        const double c2 = coef.at<double>(2);

        std::vector<double> inlier_res;
        inlier_res.reserve(inlier_cnt);
        for (size_t idx = 0; idx < n; ++idx) {
            if (mask[idx] != 0) {
                const double tn = (ta[idx] - tc) / tsc;
                inlier_res.push_back(sa[idx] - (c0 + c1 * tn + c2 * tn * tn));
            }
        }
        const double med = quantile(inlier_res, 0.5);
        for (double& r : inlier_res) {
            r = std::abs(r - med);
        }
        const double mad = 1.4826 * quantile(inlier_res, 0.5);
        const double lim = std::max(1.8, 3.5 * mad);

        for (size_t idx = 0; idx < n; ++idx) {
            const double tn = (ta[idx] - tc) / tsc;
            const double res = sa[idx] - (c0 + c1 * tn + c2 * tn * tn);
            mask[idx] = (std::abs(res - med) < lim) ? 1 : 0;
        }
    }

    const double c0 = coef.at<double>(0);
    const double c1 = coef.at<double>(1);
    const double c2 = coef.at<double>(2);
    if (std::abs(c1 / tsc) > max_slope) {
        return false;
    }

    out_t.clear();
    out_s.clear();
    std::vector<double> kept_amps;
    double sse = 0.0;
    double f_tmin = std::numeric_limits<double>::max();
    double f_tmax = -std::numeric_limits<double>::max();

    for (size_t idx = 0; idx < n; ++idx) {
        if (mask[idx] != 0) {
            out_t.push_back(ta[idx]);
            out_s.push_back(sa[idx]);
            kept_amps.push_back(amps[idx]);
            f_tmin = std::min(f_tmin, ta[idx]);
            f_tmax = std::max(f_tmax, ta[idx]);
            const double tn = (ta[idx] - tc) / tsc;
            const double err = sa[idx] - (c0 + c1 * tn + c2 * tn * tn);
            sse += err * err;
        }
    }

    if (static_cast<int>(out_t.size()) < min_pts || (f_tmax - f_tmin) < min_span_px) {
        return false;
    }
    out_rms_px = std::sqrt(sse / static_cast<double>(out_t.size()));
    if (!std::isfinite(out_rms_px) || out_rms_px > max_rms_px) {
        return false;
    }
    out_med_amp = quantile(kept_amps, 0.5);
    return true;
}

/**
 * @brief 将极坐标弧段点转换至图像与世界坐标，并加入候选集合去重
 */
void pushArcCandidate(
    std::vector<ArcCandidate>& dest,
    const std::vector<double>& tf,
    const std::vector<double>& sf,
    double med_amp,
    double rms_px,
    const PolarStripData& strip_data,
    const double* stage_xy,
    const cv::Point2d& ref_center,
    int width,
    int height,
    double scale_mm_per_px
) {
    ArcCandidate cand;
    cand.count = static_cast<int>(tf.size());
    cand.med_amp = med_amp;
    cand.rms_px = rms_px;
    cand.world_pts.reserve(tf.size());

    const double hw = static_cast<double>(width) * 0.5;
    const double hh = static_cast<double>(height) * 0.5;
    double sum_r = 0.0;
    for (size_t idx = 0; idx < tf.size(); ++idx) {
        const double th = tf[idx] / strip_data.r0_px;
        const double rho = strip_data.r0_px - sf[idx];
        const double ct = std::cos(th);
        const double st = std::sin(th);
        const double u = hw + strip_data.r0_px * strip_data.du + rho * (ct * (-strip_data.du) + st * strip_data.tu);
        const double v = hh + strip_data.r0_px * strip_data.dv + rho * (ct * (-strip_data.dv) + st * strip_data.tv);
        const cv::Point2d wp = toWorld(cv::Point2d(u, v), stage_xy, width, height, scale_mm_per_px);
        cand.world_pts.push_back(wp);
        sum_r += std::hypot(wp.x - ref_center.x, wp.y - ref_center.y);
    }

    cand.mid_pt = cand.world_pts[cand.world_pts.size() / 2];
    cand.mean_r = sum_r / static_cast<double>(cand.world_pts.size());

    const double dup_tol = std::max(0.025, 15.0 * scale_mm_per_px);
    for (auto& ex : dest) {
        if (std::abs(ex.mean_r - cand.mean_r) < dup_tol) {
            if (cand.rms_px < ex.rms_px * 0.85 ||
                (cand.rms_px <= ex.rms_px * 1.15 && cand.count > ex.count)) {
                ex = std::move(cand);
            }
            return;
        }
    }
    dest.push_back(std::move(cand));
}

/**
 * @brief 多尺度有符号 Radon 极坐标弧段提取（单次 Radon 变换同时捕获正/负极性所有平行/嵌套圆弧）。
 *        高频纹理与白噪声在有符号累加下正负天然抵消归零，完全无任何绝对灰度阈值依赖。
 */
void extractArcsSignedRadon(
    const cv::Mat& image,
    const double* stage_xy,
    const cv::Point2d& ref_center,
    double scale_mm_per_px,
    int n_theta,
    std::vector<ArcCandidate>& out_pos_arcs,
    std::vector<ArcCandidate>& out_neg_arcs
) {
    out_pos_arcs.clear();
    out_neg_arcs.clear();

    PolarStripData ps;
    if (!extractPolarStrip(image, stage_xy, ref_center, scale_mm_per_px, n_theta, true, false, 0.0, 0.0, 0.0, ps)) {
        return;
    }

    const int s_len = ps.strip.cols;
    const int min_dim = std::min(image.cols, image.rows);

    // 空白图保护：仅使用有效区域真实极差（严禁使用百分位截断，以免误杀占比仅 0.2% 的极细亮线）
    double min_val = std::numeric_limits<double>::max();
    double max_val = -std::numeric_limits<double>::max();
    int valid_cnt = 0;
    for (int ri = 0; ri < n_theta; ++ri) {
        const float* s_ptr = ps.strip.ptr<float>(ri);
        const unsigned char* v_ptr = ps.valid.ptr<unsigned char>(ri);
        for (int c = 0; c < s_len; ++c) {
            if (v_ptr[c] != 0) {
                ++valid_cnt;
                min_val = std::min(min_val, static_cast<double>(s_ptr[c]));
                max_val = std::max(max_val, static_cast<double>(s_ptr[c]));
            }
        }
    }
    if (valid_cnt < 200 || (max_val - min_val) < 4.0) {
        return;
    }

    const double sigma_r = std::max(1.2, std::min(2.5, static_cast<double>(min_dim) / 1800.0));
    const int win_med = std::max(6, std::min(36, static_cast<int>(static_cast<double>(min_dim) * 0.008)));
    cv::Mat sm;
    cv::Mat grad;
    cv::Mat step_med;
    computeRadialFeatures(ps.strip, ps.valid, sigma_r, win_med, 1, sm, grad, step_med, nullptr);

    // 收缩有效掩码避开图像边缘截取边界伪影
    const int pad_edge = std::max(8, static_cast<int>(static_cast<double>(min_dim) * 0.008));
    cv::Mat valid_inner = cv::Mat::zeros(n_theta, s_len, CV_8UC1);
    for (int ri = 0; ri < n_theta; ++ri) {
        const unsigned char* v_ptr = ps.valid.ptr<unsigned char>(ri);
        int idx0 = -1;
        int idx1 = -1;
        for (int c = 0; c < s_len; ++c) {
            if (v_ptr[c] != 0) {
                if (idx0 < 0) {
                    idx0 = c;
                }
                idx1 = c;
            }
        }
        if (idx0 >= 0 && (idx1 - idx0 + 1) > 2 * pad_edge + 20) {
            unsigned char* vi_ptr = valid_inner.ptr<unsigned char>(ri);
            for (int c = idx0 + pad_edge; c <= idx1 - pad_edge; ++c) {
                vi_ptr[c] = 255;
            }
        }
    }

    std::vector<float> g_nz;
    std::vector<float> s_nz;
    g_nz.reserve(static_cast<size_t>(valid_cnt));
    s_nz.reserve(static_cast<size_t>(valid_cnt));
    for (int ri = 0; ri < n_theta; ++ri) {
        const unsigned char* vi_ptr = valid_inner.ptr<unsigned char>(ri);
        const float* g_ptr = grad.ptr<float>(ri);
        const float* sp_ptr = step_med.ptr<float>(ri);
        for (int c = 0; c < s_len; ++c) {
            if (vi_ptr[c] != 0) {
                const float ga = std::abs(g_ptr[c]);
                const float sa = std::abs(sp_ptr[c]);
                if (ga > 0.1f) {
                    g_nz.push_back(ga);
                }
                if (sa > 0.5f) {
                    s_nz.push_back(sa);
                }
            }
        }
    }
    if (g_nz.size() < 50) {
        return;
    }

    const double g_sc = std::max(1.0, percentileLinear(std::move(g_nz), 0.90));
    const double s_sc = (s_nz.size() >= 50) ? std::max(4.0, percentileLinear(std::move(s_nz), 0.95)) : 4.0;

    cv::Mat signed_resp = cv::Mat::zeros(n_theta, s_len, CV_32FC1);
    for (int ri = 0; ri < n_theta; ++ri) {
        const unsigned char* vi_ptr = valid_inner.ptr<unsigned char>(ri);
        const float* g_ptr = grad.ptr<float>(ri);
        const float* sp_ptr = step_med.ptr<float>(ri);
        float* sr_ptr = signed_resp.ptr<float>(ri);
        for (int c = 0; c < s_len; ++c) {
            if (vi_ptr[c] != 0) {
                const double g_clip = std::max(-3.0, std::min(3.0, static_cast<double>(g_ptr[c]) / g_sc));
                const double s_clip = std::max(-2.0, std::min(2.0, static_cast<double>(sp_ptr[c]) / s_sc));
                const double same_sign = (g_clip * s_clip > 0.0) ? std::abs(s_clip) : 0.0;
                sr_ptr[c] = static_cast<float>(g_clip * (0.45 + 0.55 * same_sign));
            }
        }
    }

    cv::Mat rb;
    cv::GaussianBlur(signed_resp, rb, cv::Size(5, 1), 1.2, 0.0, cv::BORDER_REPLICATE);

    // 径向分箱加速 Signed Radon（>1500px 宽时 2x 分箱，后续仍在原始 1px grad 上亚像素精定位）
    const int bin_step = (s_len > 1500) ? 2 : 1;
    const int s_bins = (s_len + bin_step - 1) / bin_step;
    cv::Mat rb_bin = cv::Mat::zeros(n_theta, s_bins, CV_32FC1);
    cv::Mat vi_bin = cv::Mat::zeros(n_theta, s_bins, CV_8UC1);
    for (int ri = 0; ri < n_theta; ++ri) {
        const float* r_ptr = rb.ptr<float>(ri);
        const unsigned char* v_ptr = valid_inner.ptr<unsigned char>(ri);
        float* rb_ptr = rb_bin.ptr<float>(ri);
        unsigned char* vb_ptr = vi_bin.ptr<unsigned char>(ri);
        for (int b = 0; b < s_bins; ++b) {
            const int c0 = b * bin_step;
            const int c1 = std::min(s_len, c0 + bin_step);
            float sum_r = 0.0f;
            int cnt = 0;
            for (int c = c0; c < c1; ++c) {
                sum_r += r_ptr[c];
                if (v_ptr[c] != 0) {
                    ++cnt;
                }
            }
            rb_ptr[b] = sum_r / static_cast<float>(c1 - c0);
            vb_ptr[b] = (cnt > 0) ? 1 : 0;
        }
    }

    const int n_slopes = 45;
    std::vector<double> slopes(n_slopes);
    for (int si = 0; si < n_slopes; ++si) {
        slopes[si] = -0.22 + (0.44 * static_cast<double>(si)) / static_cast<double>(n_slopes - 1);
    }
    const double t_mid = 0.5 * (ps.t_arc.front() + ps.t_arc.back());

    cv::Mat rscore = cv::Mat::zeros(n_slopes, s_bins, CV_32FC1);
    cv::Mat rcnt = cv::Mat::zeros(n_slopes, s_bins, CV_32SC1);

    for (int si = 0; si < n_slopes; ++si) {
        const double sl = slopes[si];
        float* rs_row = rscore.ptr<float>(si);
        int* rc_row = rcnt.ptr<int>(si);
        for (int ri = 0; ri < n_theta; ++ri) {
            const int sh = static_cast<int>(std::llround((sl * (ps.t_arc[ri] - t_mid)) / static_cast<double>(bin_step)));
            const float* src_r = rb_bin.ptr<float>(ri);
            const unsigned char* src_v = vi_bin.ptr<unsigned char>(ri);
            if (sh == 0) {
                for (int b = 0; b < s_bins; ++b) {
                    rs_row[b] += src_r[b];
                    rc_row[b] += src_v[b];
                }
            } else if (sh > 0 && sh < s_bins) {
                const int len = s_bins - sh;
                for (int b = 0; b < len; ++b) {
                    rs_row[b] += src_r[b + sh];
                    rc_row[b] += src_v[b + sh];
                }
            } else if (sh < 0 && -sh < s_bins) {
                const int ash = -sh;
                for (int b = ash; b < s_bins; ++b) {
                    rs_row[b] += src_r[b - ash];
                    rc_row[b] += src_v[b - ash];
                }
            }
        }
    }

    const int min_cnt = std::max(20, static_cast<int>(std::ceil(static_cast<double>(n_theta) * 0.16)));
    cv::Mat signed_met = cv::Mat::zeros(n_slopes, s_bins, CV_32FC1);
    std::vector<double> mv_abs;
    mv_abs.reserve(static_cast<size_t>(n_slopes * s_bins));

    for (int si = 0; si < n_slopes; ++si) {
        const float* rs_row = rscore.ptr<float>(si);
        const int* rc_row = rcnt.ptr<int>(si);
        float* m_row = signed_met.ptr<float>(si);
        for (int b = 0; b < s_bins; ++b) {
            if (rc_row[b] >= min_cnt) {
                const float val = rs_row[b] / static_cast<float>(std::pow(static_cast<double>(rc_row[b]), 0.35));
                m_row[b] = val;
                mv_abs.push_back(std::abs(static_cast<double>(val)));
            }
        }
    }
    if (mv_abs.size() < 50) {
        return;
    }

    const double r_mad = 1.4826 * quantile(std::move(mv_abs), 0.5);
    const int sep_bins = std::max(4, static_cast<int>(static_cast<double>(min_dim) * 0.006) / bin_step);
    const int band_half = std::max(10, static_cast<int>(static_cast<double>(min_dim) * 0.006));
    const int max_walk = std::max(20, static_cast<int>(static_cast<double>(min_dim) * 0.02));
    const int min_arc_pts = std::max(20, static_cast<int>(static_cast<double>(n_theta) * 0.14));
    const double min_span = static_cast<double>(min_dim) * 0.18;
    const double max_rms = std::max(3.0, static_cast<double>(min_dim) * 0.002);

    const std::array<int, 2> polarities = {1, -1};
    for (int pol : polarities) {
        cv::Mat met(n_slopes, s_bins, CV_32FC1);
        double gmax_m = 0.0;
        for (int si = 0; si < n_slopes; ++si) {
            const float* sm_row = signed_met.ptr<float>(si);
            float* m_row = met.ptr<float>(si);
            for (int b = 0; b < s_bins; ++b) {
                const float val = std::max(0.0f, sm_row[b] * static_cast<float>(pol));
                m_row[b] = val;
                if (static_cast<double>(val) > gmax_m) {
                    gmax_m = static_cast<double>(val);
                }
            }
        }

        const double radon_snr = gmax_m / std::max(1e-4, r_mad);
        if (gmax_m <= 1e-3 || radon_snr < 6.0) {
            continue;
        }

        const double peak_floor = std::max(0.18 * gmax_m, 5.5 * r_mad);
        std::vector<std::pair<int, double>> peak_lines;
        cv::Mat work_met = met.clone();

        for (int k = 0; k < 6; ++k) {
            double best_m = 0.0;
            cv::Point best_loc;
            cv::minMaxLoc(work_met, nullptr, &best_m, nullptr, &best_loc);
            if (best_m < peak_floor) {
                break;
            }
            const int s0 = best_loc.x * bin_step + bin_step / 2;
            peak_lines.emplace_back(s0, slopes[best_loc.y]);
            const int b_lo = std::max(0, best_loc.x - sep_bins);
            const int b_hi = std::min(s_bins - 1, best_loc.x + sep_bins);
            work_met.colRange(b_lo, b_hi + 1).setTo(cv::Scalar(0.0f));
        }

        std::vector<ArcCandidate>& dest = (pol > 0) ? out_pos_arcs : out_neg_arcs;
        for (const auto& pk : peak_lines) {
            const int s0 = pk.first;
            const double sl = pk.second;

            std::vector<double> ta;
            std::vector<double> sa;
            std::vector<double> amps;
            ta.reserve(n_theta);
            sa.reserve(n_theta);
            amps.reserve(n_theta);

            for (int ri = 0; ri < n_theta; ++ri) {
                const int spred = static_cast<int>(std::llround(static_cast<double>(s0) + sl * (ps.t_arc[ri] - t_mid)));
                const int lo = std::max(1, spred - band_half);
                const int hi = std::min(s_len - 2, spred + band_half);
                if (hi <= lo + 2) {
                    continue;
                }
                const unsigned char* vi_ptr = valid_inner.ptr<unsigned char>(ri);
                if (vi_ptr[lo] == 0 || vi_ptr[hi] == 0) {
                    continue;
                }

                const float* g_ptr = grad.ptr<float>(ri);
                const float* sm_ptr = sm.ptr<float>(ri);
                int best_k = lo;
                double best_g = static_cast<double>(g_ptr[lo]) * static_cast<double>(pol);
                for (int c = lo + 1; c <= hi; ++c) {
                    const double gv = static_cast<double>(g_ptr[c]) * static_cast<double>(pol);
                    if (gv > best_g) {
                        best_g = gv;
                        best_k = c;
                    }
                }
                if (best_g < 0.5 || best_k == lo || best_k == hi) {
                    continue;
                }

                const double gm1 = static_cast<double>(g_ptr[best_k - 1]) * static_cast<double>(pol);
                const double gp1 = static_cast<double>(g_ptr[best_k + 1]) * static_cast<double>(pol);
                const double den = gm1 - 2.0 * best_g + gp1;
                double dl = (std::abs(den) > 1e-6) ? (0.5 * (gm1 - gp1) / den) : 0.0;
                dl = std::max(-0.5, std::min(0.5, dl));

                const double stop_g = 0.08 * best_g;
                int kl = best_k;
                const int lim_l = std::max(1, best_k - max_walk);
                while (kl > lim_l && static_cast<double>(g_ptr[kl - 1]) * static_cast<double>(pol) > stop_g) {
                    --kl;
                }
                int kr = best_k;
                const int lim_r = std::min(s_len - 2, best_k + max_walk);
                while (kr < lim_r && static_cast<double>(g_ptr[kr + 1]) * static_cast<double>(pol) > stop_g) {
                    ++kr;
                }
                const double amp = static_cast<double>(pol) * static_cast<double>(sm_ptr[kr] - sm_ptr[kl]);
                if (amp < 3.5) {
                    continue;
                }

                ta.push_back(ps.t_arc[ri]);
                sa.push_back(ps.s_min + static_cast<double>(best_k) + dl);
                amps.push_back(amp);
            }

            std::vector<double> tf;
            std::vector<double> sf;
            double med_amp = 0.0;
            double rms_px = 0.0;
            if (fitRobustQuadraticArc(ta, sa, amps, min_arc_pts, min_span, 0.30, max_rms, tf, sf, med_amp, rms_px)) {
                pushArcCandidate(
                    dest, tf, sf, med_amp, rms_px, ps, stage_xy, ref_center,
                    image.cols, image.rows, scale_mm_per_px
                );
            }
        }
    }
}

/**
 * @brief 缺失视野引导补提：当个别基础视野受极端大面积遮挡导致 Radon 候选缺失时，
 *        用高置信部分共识引导圆展开 [-0.30, +0.30] mm 极坐标窄带并提取同极性圆弧。
 */
bool guidedReextractViewArc(
    const cv::Mat& image,
    const double* stage_xy,
    const cv::Vec3d& guide_circle,
    int pol,
    double scale_mm_per_px,
    Points& out_world_pts
) {
    out_world_pts.clear();
    const cv::Point2d ref_center(guide_circle[0], guide_circle[1]);
    PolarStripData ps;
    const int n_theta = 256;
    if (!extractPolarStrip(
            image, stage_xy, ref_center, scale_mm_per_px,
            n_theta, true, true, -0.35, 0.35, guide_circle[2], ps)) {
        return false;
    }

    const int min_dim = std::min(image.cols, image.rows);
    const double sigma_r = std::max(1.2, std::min(2.2, static_cast<double>(min_dim) / 2000.0));
    const int win_med = std::max(6, std::min(28, static_cast<int>(static_cast<double>(min_dim) * 0.007)));
    cv::Mat sm;
    cv::Mat grad;
    cv::Mat step_med;
    computeRadialFeatures(ps.strip, ps.valid, sigma_r, win_med, 1, sm, grad, step_med, nullptr);

    const double r_ref_px = guide_circle[2] / scale_mm_per_px;
    const int s_len = ps.strip.cols;
    const int max_walk = std::max(15, static_cast<int>(static_cast<double>(min_dim) * 0.02));

    std::vector<double> ta;
    std::vector<double> sa;
    std::vector<double> amps;
    ta.reserve(n_theta);
    sa.reserve(n_theta);
    amps.reserve(n_theta);

    for (int ri = 0; ri < n_theta; ++ri) {
        const unsigned char* v_ptr = ps.valid.ptr<unsigned char>(ri);
        const float* g_ptr = grad.ptr<float>(ri);
        const float* sm_ptr = sm.ptr<float>(ri);

        int best_k = -1;
        double best_score = 0.0;
        for (int c = 1; c < s_len - 1; ++c) {
            if (v_ptr[c - 1] == 0 || v_ptr[c + 1] == 0) {
                continue;
            }
            const double d_mm = (r_ref_px - (ps.r0_px - (ps.s_min + static_cast<double>(c)))) * scale_mm_per_px;
            if (std::abs(d_mm) > 0.25) {
                continue;
            }
            const double gv = static_cast<double>(g_ptr[c]) * static_cast<double>(pol);
            if (gv >= 0.5 && gv > best_score) {
                best_score = gv;
                best_k = c;
            }
        }
        if (best_k < 0) {
            continue;
        }

        const double gm1 = static_cast<double>(g_ptr[best_k - 1]) * static_cast<double>(pol);
        const double gp1 = static_cast<double>(g_ptr[best_k + 1]) * static_cast<double>(pol);
        const double den = gm1 - 2.0 * best_score + gp1;
        double dl = (std::abs(den) > 1e-6) ? (0.5 * (gm1 - gp1) / den) : 0.0;
        dl = std::max(-0.5, std::min(0.5, dl));

        const double stop_g = 0.08 * best_score;
        int kl = best_k;
        const int lim_l = std::max(1, best_k - max_walk);
        while (kl > lim_l && static_cast<double>(g_ptr[kl - 1]) * static_cast<double>(pol) > stop_g) {
            --kl;
        }
        int kr = best_k;
        const int lim_r = std::min(s_len - 2, best_k + max_walk);
        while (kr < lim_r && static_cast<double>(g_ptr[kr + 1]) * static_cast<double>(pol) > stop_g) {
            ++kr;
        }
        const double amp = static_cast<double>(pol) * static_cast<double>(sm_ptr[kr] - sm_ptr[kl]);
        if (amp < 3.0) {
            continue;
        }

        ta.push_back(ps.t_arc[ri]);
        sa.push_back(ps.s_min + static_cast<double>(best_k) + dl);
        amps.push_back(amp);
    }

    std::vector<double> tf;
    std::vector<double> sf;
    double med_amp = 0.0;
    double rms_px = 0.0;
    const double min_span = static_cast<double>(min_dim) * 0.08;
    const double max_rms = std::max(3.0, static_cast<double>(min_dim) * 0.002);
    if (!fitRobustQuadraticArc(ta, sa, amps, 15, min_span, 0.30, max_rms, tf, sf, med_amp, rms_px)) {
        return false;
    }

    std::vector<ArcCandidate> tmp;
    pushArcCandidate(
        tmp, tf, sf, med_amp, rms_px, ps, stage_xy, ref_center,
        image.cols, image.rows, scale_mm_per_px
    );
    if (tmp.empty()) {
        return false;
    }
    out_world_pts = std::move(tmp[0].world_pts);
    return true;
}

/**
 * @brief 确定性多视野三点共圆全局共识择优：
 *        优先尝试全视野全命中方案，并锁定同极性最外侧物理边缘中的最小 RMS 方案；
 *        若全命中受个别视野大遮挡失败，则使用高质量部分共识引导缺失视野窄带补提。
 */
bool selectConsensusForPolarity(
    const std::vector<std::vector<ArcCandidate>>& view_arcs,
    const std::vector<cv::Mat>& images,
    const double* stage_xy_mm,
    int pol,
    const cv::Point2d& approx_center,
    double r0_mm,
    double pixel_size_um,
    ConsensusResult& out_best
) {
    const int n_views = static_cast<int>(view_arcs.size());
    const double scale = pixel_size_um / 1000.0;

    std::vector<std::array<int, 3>> triples;
    if (n_views == 4) {
        triples = {{0, 1, 2}, {0, 1, 3}, {0, 2, 3}, {1, 2, 3}};
    } else {
        triples = {
            {0, 1, 2}, {0, 1, 3}, {0, 2, 3}, {1, 2, 3},
            {0, 3, 4}, {1, 2, 5}, {0, 3, 6}, {1, 2, 6},
            {4, 5, 6}, {0, 5, 6}, {2, 4, 6}, {1, 5, 6}, {3, 4, 6}
        };
    }

    const double tol = std::max(0.20, 90.0 * scale);
    const double clean_tol = std::max(0.50, 150.0 * scale);
    std::set<std::vector<int>> seen_combos;
    std::vector<ConsensusResult> full_candidates;

    int best_partial_matched = 0;
    double best_partial_rms = std::numeric_limits<double>::max();
    std::vector<int> best_partial_combo;
    cv::Vec3d best_partial_circle;

    for (const auto& tri : triples) {
        const int i = tri[0];
        const int j = tri[1];
        const int k = tri[2];
        const int ni = std::min(4, static_cast<int>(view_arcs[i].size()));
        const int nj = std::min(4, static_cast<int>(view_arcs[j].size()));
        const int nk = std::min(4, static_cast<int>(view_arcs[k].size()));

        for (int ai = 0; ai < ni; ++ai) {
            for (int aj = 0; aj < nj; ++aj) {
                for (int ak = 0; ak < nk; ++ak) {
                    cv::Vec3d hyp;
                    if (!circleFrom3Points(view_arcs[i][ai].mid_pt, view_arcs[j][aj].mid_pt, view_arcs[k][ak].mid_pt, hyp)) {
                        continue;
                    }
                    if (hyp[2] < 0.5 * r0_mm || hyp[2] > 1.5 * r0_mm) {
                        continue;
                    }
                    if (std::hypot(hyp[0] - approx_center.x, hyp[1] - approx_center.y) > 0.35 * r0_mm) {
                        continue;
                    }

                    std::vector<int> combo(n_views, -1);
                    int matched = 0;
                    for (int m = 0; m < n_views; ++m) {
                        int best_idx = -1;
                        double best_err = tol;
                        for (size_t am = 0; am < view_arcs[m].size(); ++am) {
                            std::vector<double> dists;
                            dists.reserve(view_arcs[m][am].world_pts.size());
                            for (const auto& pt : view_arcs[m][am].world_pts) {
                                dists.push_back(std::abs(std::hypot(pt.x - hyp[0], pt.y - hyp[1]) - hyp[2]));
                            }
                            const double med_err = quantile(std::move(dists), 0.5);
                            if (med_err < best_err) {
                                best_err = med_err;
                                best_idx = static_cast<int>(am);
                            }
                        }
                        combo[m] = best_idx;
                        if (best_idx >= 0) {
                            ++matched;
                        }
                    }

                    if (seen_combos.count(combo) != 0) {
                        continue;
                    }
                    seen_combos.insert(combo);

                    if (matched == n_views) {
                        std::vector<Points> groups(n_views);
                        for (int m = 0; m < n_views; ++m) {
                            groups[m] = view_arcs[m][combo[m]].world_pts;
                        }
                        cv::Vec3d cir;
                        if (!fitCircleGroups(groups, cir)) {
                            continue;
                        }
                        bool valid_clean = true;
                        for (int m = 0; m < n_views; ++m) {
                            Points clean;
                            clean.reserve(groups[m].size());
                            for (const auto& pt : groups[m]) {
                                if (std::abs(std::hypot(pt.x - cir[0], pt.y - cir[1]) - cir[2]) < clean_tol) {
                                    clean.push_back(pt);
                                }
                            }
                            if (clean.size() < 20) {
                                valid_clean = false;
                                break;
                            }
                            groups[m] = std::move(clean);
                        }
                        if (!valid_clean || !fitCircleGroups(groups, cir)) {
                            continue;
                        }

                        double mse = 0.0;
                        double max_err = 0.0;
                        for (const auto& g : groups) {
                            double sum = 0.0;
                            for (const auto& pt : g) {
                                const double e = std::hypot(pt.x - cir[0], pt.y - cir[1]) - cir[2];
                                sum += e * e;
                                max_err = std::max(max_err, std::abs(e));
                            }
                            mse += sum / (static_cast<double>(n_views) * static_cast<double>(g.size()));
                        }
                        const double rms_um = std::sqrt(mse) * 1000.0;
                        if (std::isfinite(rms_um) && rms_um <= 100.0 * pixel_size_um) {
                            ConsensusResult res;
                            res.circle = cir;
                            res.groups = std::move(groups);
                            res.rms_um = rms_um;
                            res.max_um = max_err * 1000.0;
                            res.polarity = pol;
                            full_candidates.push_back(std::move(res));
                        }
                    } else if (matched >= std::max(3, n_views - 2)) {
                        std::vector<Points> p_groups;
                        p_groups.reserve(matched);
                        for (int m = 0; m < n_views; ++m) {
                            if (combo[m] >= 0) {
                                p_groups.push_back(view_arcs[m][combo[m]].world_pts);
                            }
                        }
                        cv::Vec3d cir;
                        if (!fitCircleGroups(p_groups, cir)) {
                            continue;
                        }
                        double mse = 0.0;
                        for (const auto& g : p_groups) {
                            double sum = 0.0;
                            for (const auto& pt : g) {
                                const double e = std::hypot(pt.x - cir[0], pt.y - cir[1]) - cir[2];
                                sum += e * e;
                            }
                            mse += sum / (static_cast<double>(matched) * static_cast<double>(g.size()));
                        }
                        const double rms_um = std::sqrt(mse) * 1000.0;
                        if (std::isfinite(rms_um) && rms_um <= 40.0 * pixel_size_um) {
                            if (matched > best_partial_matched ||
                                (matched == best_partial_matched && rms_um < best_partial_rms)) {
                                best_partial_matched = matched;
                                best_partial_rms = rms_um;
                                best_partial_combo = combo;
                                best_partial_circle = cir;
                            }
                        }
                    }
                }
            }
        }
    }

    if (!full_candidates.empty()) {
        double max_r = 0.0;
        for (const auto& c : full_candidates) {
            max_r = std::max(max_r, c.circle[2]);
        }
        const double same_edge_gap = std::min(0.10, std::max(0.025, 25.0 * scale));
        size_t best_idx = 0;
        double best_rms = std::numeric_limits<double>::max();
        for (size_t idx = 0; idx < full_candidates.size(); ++idx) {
            if ((max_r - full_candidates[idx].circle[2]) <= same_edge_gap &&
                full_candidates[idx].rms_um < best_rms) {
                best_rms = full_candidates[idx].rms_um;
                best_idx = idx;
            }
        }
        out_best = std::move(full_candidates[best_idx]);
        return true;
    }

    // 仅当全视野匹配失败且存在高质量部分共识假说时，尝试窄带定向补提缺失视野
    if (best_partial_matched >= std::max(3, n_views - 2) && !images.empty()) {
        std::vector<Points> groups(n_views);
        bool all_ok = true;
        for (int m = 0; m < n_views; ++m) {
            if (best_partial_combo[m] >= 0) {
                groups[m] = view_arcs[m][best_partial_combo[m]].world_pts;
            } else {
                if (!guidedReextractViewArc(images[m], stage_xy_mm + 2 * m, best_partial_circle, pol, scale, groups[m])) {
                    all_ok = false;
                    break;
                }
            }
        }
        if (all_ok) {
            cv::Vec3d cir;
            if (fitCircleGroups(groups, cir)) {
                double mse = 0.0;
                double max_err = 0.0;
                for (const auto& g : groups) {
                    double sum = 0.0;
                    for (const auto& pt : g) {
                        const double e = std::hypot(pt.x - cir[0], pt.y - cir[1]) - cir[2];
                        sum += e * e;
                        max_err = std::max(max_err, std::abs(e));
                    }
                    mse += sum / (static_cast<double>(n_views) * static_cast<double>(g.size()));
                }
                const double rms_um = std::sqrt(mse) * 1000.0;
                if (std::isfinite(rms_um) && rms_um <= 100.0 * pixel_size_um) {
                    out_best.circle = cir;
                    out_best.groups = std::move(groups);
                    out_best.rms_um = rms_um;
                    out_best.max_um = max_err * 1000.0;
                    out_best.polarity = pol;
                    return true;
                }
            }
        }
    }

    return false;
}

/**
 * @brief View 7 全局最优单一连续轮廓提取（Polar-DP + 外侧粗糙度/同极性阶跃门控 + 正常弧先验）。
 *        同时输出图像坐标点集与世界坐标点集（严格按原图横坐标 X 升序排列）。
 */
bool extractView7ProfileDP(
    const cv::Mat& image7,
    const double* stage7,
    const cv::Vec3d& seed_circle,
    int pol,
    double scale_mm_per_px,
    Points& out_world_pts,
    Points& out_img_pts,
    View7DiagInfo* out_diag = nullptr
) {
    out_world_pts.clear();
    out_img_pts.clear();

    const int n_th = 512;
    const cv::Point2d ref_center(seed_circle[0], seed_circle[1]);
    PolarStripData ps;
    if (!extractPolarStrip(
            image7, stage7, ref_center, scale_mm_per_px,
            n_th, false, true, -0.35, 2.20, seed_circle[2], ps)) {
        return false;
    }

    const int s_len = ps.strip.cols;
    const int min_dim = std::min(image7.cols, image7.rows);
    const double sigma_r = std::max(1.2, std::min(2.2, static_cast<double>(min_dim) / 2000.0));
    const int win_med = std::max(6, std::min(28, static_cast<int>(static_cast<double>(min_dim) * 0.007)));
    const int gap = std::max(2, static_cast<int>(std::llround(sigma_r * 1.5)));

    cv::Mat sm;
    cv::Mat grad_raw;
    cv::Mat step_raw;
    cv::Mat min_rough;
    cv::Mat outer_rough;
    computeRadialFeatures(ps.strip, ps.valid, sigma_r, win_med, gap, sm, grad_raw, step_raw, &min_rough, &outer_rough);
    const cv::Mat& active_rough = (pol > 0) ? outer_rough : min_rough;

    const double r_seed_px = seed_circle[2] / scale_mm_per_px;
    std::vector<double> depth_mm(s_len);
    for (int c = 0; c < s_len; ++c) {
        depth_mm[c] = (r_seed_px - (ps.r0_px - ps.s_grid[c])) * scale_mm_per_px;
    }

    // 确定有效行起止范围 [r_start, r_end]，同时收集未加权参考梯度，使粗糙度加权对曝光波动完全尺度不变
    const int min_row_valid = std::max(20, s_len / 2);
    int r_start = -1;
    int r_end = -1;
    std::vector<float> valid_rough_vals;
    std::vector<float> gz_raw_pos;
    double max_raw_g_all = 0.0;
    valid_rough_vals.reserve(static_cast<size_t>(n_th * s_len / 2));
    gz_raw_pos.reserve(static_cast<size_t>(n_th * 64));

    for (int ri = 0; ri < n_th; ++ri) {
        const unsigned char* v_ptr = ps.valid.ptr<unsigned char>(ri);
        const float* mr_ptr = active_rough.ptr<float>(ri);
        const float* g_ptr = grad_raw.ptr<float>(ri);
        int v_cnt = 0;
        for (int c = 0; c < s_len; ++c) {
            if (v_ptr[c] != 0) {
                ++v_cnt;
                valid_rough_vals.push_back(mr_ptr[c]);
                const float g_pos = static_cast<float>(std::max(0.0, static_cast<double>(g_ptr[c]) * pol));
                max_raw_g_all = std::max(max_raw_g_all, static_cast<double>(g_pos));
                if (std::abs(depth_mm[c]) < 0.15 && g_pos > 0.0f) {
                    gz_raw_pos.push_back(g_pos);
                }
            }
        }
        if (v_cnt >= min_row_valid) {
            if (r_start < 0) {
                r_start = ri;
            }
            r_end = ri;
        }
    }
    if (r_start < 0 || (r_end - r_start + 1) < 40 || valid_rough_vals.empty()) {
        return false;
    }

    const double g_raw_ref = (gz_raw_pos.size() >= 10)
        ? std::max(1.0, percentileLinear(std::move(gz_raw_pos), 0.95))
        : std::max(1.0, max_raw_g_all);
    const double r_base = percentileLinear(std::move(valid_rough_vals), 0.15);
    const double rough_floor = std::max(0.08 * g_raw_ref, 1.5 * r_base);
    const double rough_denom = std::max(0.15, 0.25 * g_raw_ref);

    cv::Mat gp(n_th, s_len, CV_32FC1, cv::Scalar(0.0f));
    cv::Mat sp(n_th, s_len, CV_32FC1, cv::Scalar(0.0f));
    std::vector<float> gz_pos;
    std::vector<float> sz_pos;
    gz_pos.reserve(n_th * 128);
    sz_pos.reserve(n_th * 128);

    double max_gp_all = 0.0;
    for (int ri = 0; ri < n_th; ++ri) {
        const unsigned char* v_ptr = ps.valid.ptr<unsigned char>(ri);
        const float* g_ptr = grad_raw.ptr<float>(ri);
        const float* st_ptr = step_raw.ptr<float>(ri);
        const float* mr_ptr = active_rough.ptr<float>(ri);
        float* gp_row = gp.ptr<float>(ri);
        float* sp_row = sp.ptr<float>(ri);

        for (int c = 0; c < s_len; ++c) {
            if (v_ptr[c] != 0) {
                const double excess = std::max(0.0, static_cast<double>(mr_ptr[c]) - rough_floor);
                const double qw = 1.0 / (1.0 + (excess / rough_denom) * (excess / rough_denom));
                const float g_val = static_cast<float>(std::max(0.0, static_cast<double>(g_ptr[c]) * pol) * qw);
                const float s_val = static_cast<float>(std::max(0.0, static_cast<double>(st_ptr[c]) * pol) * qw);
                gp_row[c] = g_val;
                sp_row[c] = s_val;
                max_gp_all = std::max(max_gp_all, static_cast<double>(g_val));
                if (std::abs(depth_mm[c]) < 0.15) {
                    if (g_val > 0.0f) {
                        gz_pos.push_back(g_val);
                    }
                    if (s_val > 0.0f) {
                        sz_pos.push_back(s_val);
                    }
                }
            }
        }
    }

    const double g_ref = (gz_pos.size() >= 10)
        ? std::max(1.0, percentileLinear(std::move(gz_pos), 0.95))
        : std::max(1.0, max_gp_all);
    const double s_ref = (sz_pos.size() >= 10)
        ? std::max(4.0, percentileLinear(std::move(sz_pos), 0.95))
        : 5.0;

    cv::Mat score_map(n_th, s_len, CV_32FC1, cv::Scalar(-1e4f));
    for (int ri = 0; ri < n_th; ++ri) {
        const unsigned char* v_ptr = ps.valid.ptr<unsigned char>(ri);
        const float* gp_row = gp.ptr<float>(ri);
        const float* sp_row = sp.ptr<float>(ri);
        float* sc_row = score_map.ptr<float>(ri);

        bool hit_normal = false;
        for (int c = 0; c < s_len; ++c) {
            if (v_ptr[c] != 0 && std::abs(depth_mm[c]) <= 0.12) {
                if (gp_row[c] >= 0.45 * g_ref && sp_row[c] >= 0.45 * s_ref) {
                    hit_normal = true;
                    break;
                }
            }
        }

        for (int c = 0; c < s_len; ++c) {
            const double dm = depth_mm[c];
            if (v_ptr[c] != 0 && dm >= -0.25 && dm <= 2.00) {
                const double gn = std::min(static_cast<double>(gp_row[c]), 1.5 * g_ref) / g_ref;
                const double sn = std::min(1.2, static_cast<double>(sp_row[c]) / s_ref);
                double reward = 0.0;
                if (sn > 0.0 && sn < 0.10) {
                    reward = gn * sn;
                } else if (sn >= 0.10) {
                    reward = gn * (0.10 + 0.90 * sn);
                }
                if (hit_normal && dm > 0.15) {
                    reward *= 0.20;
                }
                const double outer_pen = (dm < -0.10) ? (-1.5 * (-0.10 - dm)) : 0.0;
                const double depth_bias = -0.015 * std::max(0.0, dm);
                sc_row[c] = static_cast<float>(reward + depth_bias + outer_pen);
            }
        }
    }

    // Viterbi DP 求解全局最优单一连续轨迹
    const double dt_px = std::abs(ps.t_arc[1] - ps.t_arc[0]);
    const int max_jump = std::max(6, static_cast<int>(std::ceil(1.8 * dt_px)));
    const float lam = 0.002f;
    const int n_rows = r_end - r_start + 1;

    std::vector<float> dp_prev(s_len, -1e9f);
    std::vector<float> dp_curr(s_len, -1e9f);
    cv::Mat back(n_rows, s_len, CV_16SC1, cv::Scalar(0));

    {
        const float* sc0 = score_map.ptr<float>(r_start);
        for (int c = 0; c < s_len; ++c) {
            dp_prev[c] = sc0[c] - 1.5f * static_cast<float>(std::abs(depth_mm[c]));
        }
    }

    for (int t = 1; t < n_rows; ++t) {
        const float* sc = score_map.ptr<float>(r_start + t);
        int16_t* b_row = back.ptr<int16_t>(t);
        for (int c = 0; c < s_len; ++c) {
            const int k_lo = std::max(0, c - max_jump);
            const int k_hi = std::min(s_len - 1, c + max_jump);
            float best_v = -1e9f;
            int best_k = c;
            for (int k = k_lo; k <= k_hi; ++k) {
                const float val = dp_prev[k] - lam * static_cast<float>(std::abs(c - k));
                if (val > best_v) {
                    best_v = val;
                    best_k = k;
                }
            }
            dp_curr[c] = best_v + sc[c];
            b_row[c] = static_cast<int16_t>(best_k);
        }
        dp_prev.swap(dp_curr);
    }

    int cur_s = 0;
    float best_end = -1e9f;
    for (int c = 0; c < s_len; ++c) {
        const float val = dp_prev[c] - 1.5f * static_cast<float>(std::abs(depth_mm[c]));
        if (val > best_end) {
            best_end = val;
            cur_s = c;
        }
    }

    std::vector<int> path(n_rows);
    path[n_rows - 1] = cur_s;
    for (int t = n_rows - 1; t > 0; --t) {
        cur_s = static_cast<int>(back.ptr<int16_t>(t)[cur_s]);
        path[t - 1] = cur_s;
    }

    // 沿全局最优路径回到无加权同极性梯度上同坡单调爬坡并定位亚像素峰值
    const double g_min = std::max(0.5, 0.15 * g_ref);
    const int max_climb = std::max(6, win_med / 2);
    const double hw = static_cast<double>(image7.cols) * 0.5;
    const double hh = static_cast<double>(image7.rows) * 0.5;

    std::vector<std::pair<cv::Point2d, cv::Point2d>> paired_pts;
    paired_pts.reserve(n_rows);

    for (int t = 0; t < n_rows; ++t) {
        const int ri = r_start + t;
        const int k0 = path[t];
        const int lo = std::max(1, k0 - 2);
        const int hi = std::min(s_len - 2, k0 + 2);
        const unsigned char* v_ptr = ps.valid.ptr<unsigned char>(ri);
        if (lo > hi || v_ptr[lo] == 0 || v_ptr[hi] == 0) {
            continue;
        }

        const float* g_ptr = grad_raw.ptr<float>(ri);
        int best_k = lo;
        double best_g = static_cast<double>(g_ptr[lo]) * static_cast<double>(pol);
        for (int c = lo + 1; c <= hi; ++c) {
            const double gv = static_cast<double>(g_ptr[c]) * static_cast<double>(pol);
            if (gv > best_g) {
                best_g = gv;
                best_k = c;
            }
        }
        if (best_g > 0.0) {
            for (int step_idx = 0; step_idx < max_climb; ++step_idx) {
                const double gl = (best_k > 1 && v_ptr[best_k - 2] != 0)
                    ? (static_cast<double>(g_ptr[best_k - 1]) * static_cast<double>(pol))
                    : -1e9;
                const double gr = (best_k < s_len - 2 && v_ptr[best_k + 2] != 0)
                    ? (static_cast<double>(g_ptr[best_k + 1]) * static_cast<double>(pol))
                    : -1e9;
                if (gl > best_g && gl >= gr) {
                    best_g = gl;
                    --best_k;
                } else if (gr > best_g) {
                    best_g = gr;
                    ++best_k;
                } else {
                    break;
                }
            }
        }
        if (best_g < g_min || v_ptr[best_k - 1] == 0 || v_ptr[best_k + 1] == 0) {
            continue;
        }

        const double gm1 = static_cast<double>(g_ptr[best_k - 1]) * static_cast<double>(pol);
        const double gp1 = static_cast<double>(g_ptr[best_k + 1]) * static_cast<double>(pol);
        const double den = gm1 - 2.0 * best_g + gp1;
        double dl = (std::abs(den) > 1e-6) ? (0.5 * (gm1 - gp1) / den) : 0.0;
        dl = std::max(-0.5, std::min(0.5, dl));

        const double ss = ps.s_min + static_cast<double>(best_k) + dl;
        const double rf = ps.r0_px - ss;
        const double th = ps.th_grid[ri];
        const double ct = std::cos(th);
        const double st = std::sin(th);
        const double uf = hw + ps.r0_px * ps.du + rf * (ct * (-ps.du) + st * ps.tu);
        const double vf = hh + ps.r0_px * ps.dv + rf * (ct * (-ps.dv) + st * ps.tv);
        const cv::Point2d wp = toWorld(cv::Point2d(uf, vf), stage7, image7.cols, image7.rows, scale_mm_per_px);
        paired_pts.emplace_back(cv::Point2d(uf, vf), wp);
    }

    if (paired_pts.size() < 30) {
        return false;
    }

    std::sort(
        paired_pts.begin(),
        paired_pts.end(),
        [](const std::pair<cv::Point2d, cv::Point2d>& a, const std::pair<cv::Point2d, cv::Point2d>& b) {
            return a.first.x < b.first.x;
        }
    );

    out_img_pts.reserve(paired_pts.size());
    out_world_pts.reserve(paired_pts.size());
    for (const auto& pair_item : paired_pts) {
        out_img_pts.push_back(pair_item.first);
        out_world_pts.push_back(pair_item.second);
    }

    if (out_diag != nullptr) {
        double min_d = std::numeric_limits<double>::max();
        double max_d = -std::numeric_limits<double>::max();
        for (const auto& wp : out_world_pts) {
            const double dm = seed_circle[2] - std::hypot(wp.x - seed_circle[0], wp.y - seed_circle[1]);
            min_d = std::min(min_d, dm);
            max_d = std::max(max_d, dm);
        }
        out_diag->dp_pts_count = static_cast<int>(out_world_pts.size());
        out_diag->min_depth_mm = min_d;
        out_diag->max_depth_mm = max_d;
        out_diag->g_raw_ref = g_raw_ref;
        out_diag->g_ref = g_ref;
        out_diag->s_ref = s_ref;
        out_diag->rough_floor = rough_floor;
    }
    return true;
}

/**
 * @brief 通过最大连通凹陷段识别 Notch 物理跨度，免疫孤立边界毛刺点误切正常弧段
 */
bool findNotchSpan(
    const Points& img7,
    const Points& world7,
    const cv::Vec3d& circle,
    double scale_mm_per_px,
    double& out_left_x,
    double& out_right_x
) {
    out_left_x = -1.0;
    out_right_x = -1.0;

    const double depth_thr = std::max(0.06, 6.0 * scale_mm_per_px);
    std::vector<size_t> deep_idx;
    std::vector<double> depths(world7.size());
    for (size_t i = 0; i < world7.size(); ++i) {
        depths[i] = circle[2] - std::hypot(world7[i].x - circle[0], world7[i].y - circle[1]);
        if (depths[i] > depth_thr) {
            deep_idx.push_back(i);
        }
    }
    if (deep_idx.size() < 5) {
        return false;
    }

    const double max_gap_px = std::max(30.0, 0.25 / scale_mm_per_px);
    size_t seg_start = 0;
    double best_score = -1.0;

    auto evalSegment = [&](size_t a_pos, size_t b_pos) {
        double max_d = 0.0;
        for (size_t k = a_pos; k <= b_pos; ++k) {
            max_d = std::max(max_d, depths[deep_idx[k]]);
        }
        const double lx = img7[deep_idx[a_pos]].x;
        const double rx = img7[deep_idx[b_pos]].x;
        const double span_mm = (rx - lx) * scale_mm_per_px;
        if (max_d >= 0.35 && span_mm >= 0.30) {
            const double score = max_d * span_mm;
            if (score > best_score) {
                best_score = score;
                out_left_x = lx;
                out_right_x = rx;
            }
        }
    };

    for (size_t k = 1; k < deep_idx.size(); ++k) {
        if ((img7[deep_idx[k]].x - img7[deep_idx[k - 1]].x) > max_gap_px) {
            evalSegment(seg_start, k - 1);
            seg_start = k;
        }
    }
    evalSegment(seg_start, deep_idx.size() - 1);
    return best_score > 0.0;
}

Points cleanRadialOutliers(const Points& pts, const cv::Vec3d& circle, double scale_mm_per_px) {
    if (pts.size() < 20) {
        return pts;
    }
    std::vector<double> r_err;
    r_err.reserve(pts.size());
    for (const auto& p : pts) {
        r_err.push_back(std::hypot(p.x - circle[0], p.y - circle[1]) - circle[2]);
    }
    const double med = quantile(r_err, 0.5);
    std::vector<double> abs_dev = r_err;
    for (double& v : abs_dev) {
        v = std::abs(v - med);
    }
    const double mad = 1.4826 * quantile(std::move(abs_dev), 0.5);
    const double lim = std::max({0.015, 3.5 * mad, 4.0 * scale_mm_per_px});

    Points cleaned;
    cleaned.reserve(pts.size());
    for (size_t i = 0; i < pts.size(); ++i) {
        if (std::abs(r_err[i] - med) < lim) {
            cleaned.push_back(pts[i]);
        }
    }
    return cleaned;
}

double calcNotchAngle(
    const Points& world7,
    const Points& img7,
    const cv::Vec3d& circle,
    int width,
    NotchAngleDiag* out_diag = nullptr
) {
    std::vector<double> angles;
    std::vector<double> depths;
    angles.reserve(world7.size());
    depths.reserve(world7.size());

    double max_depth_mm = 0.0;
    for (const auto& q : world7) {
        const double d = circle[2] - std::hypot(q.x - circle[0], q.y - circle[1]);
        angles.push_back(std::atan2(q.x - circle[0], circle[1] - q.y) * 180.0 / CV_PI);
        depths.push_back(d);
        max_depth_mm = std::max(max_depth_mm, d);
    }

    const double max_gap_x = 16.0 * static_cast<double>(std::max(1, width / 1024));
    auto evalSections = [&](
        const std::vector<double>& depth_seq,
        const std::vector<double>& levels,
        bool allow_multi_outer,
        std::array<int, 8>* out_cnts,
        std::vector<double>& out_mids
    ) {
        out_mids.clear();
        for (size_t li = 0; li < levels.size(); ++li) {
            const double level = levels[li];
            struct Crossing {
                double ang;
                bool rising;
            };
            std::vector<Crossing> crossings;
            for (size_t j = 0; j + 1 < world7.size(); ++j) {
                const bool is_rising = (depth_seq[j] <= level && depth_seq[j + 1] > level);
                const bool is_falling = (depth_seq[j] > level && depth_seq[j + 1] <= level);
                if (is_rising || is_falling) {
                    if (std::abs(img7[j + 1].x - img7[j].x) > max_gap_x) {
                        continue;
                    }
                    const double denom = depth_seq[j + 1] - depth_seq[j];
                    if (std::abs(denom) > 1e-12) {
                        const double ang = angles[j] + (level - depth_seq[j]) / denom * (angles[j + 1] - angles[j]);
                        if (std::isfinite(ang)) {
                            crossings.push_back({ang, is_rising});
                        }
                    }
                }
            }
            if (out_cnts != nullptr && li < out_cnts->size()) {
                (*out_cnts)[li] = static_cast<int>(crossings.size());
            }
            if (!allow_multi_outer) {
                if (crossings.size() == 2) {
                    out_mids.push_back((crossings[0].ang + crossings[1].ang) * 0.5);
                }
            } else if (crossings.size() >= 2) {
                if (crossings.size() == 2) {
                    out_mids.push_back((crossings[0].ang + crossings[1].ang) * 0.5);
                } else {
                    // 仅当存在明确上升左壁与下降右壁、且宽度落在合理 Notch 角跨度时才取最外侧壁
                    int first_rise = -1;
                    int last_fall = -1;
                    for (int ci = 0; ci < static_cast<int>(crossings.size()); ++ci) {
                        if (crossings[ci].rising && first_rise < 0) {
                            first_rise = ci;
                        }
                        if (!crossings[ci].rising) {
                            last_fall = ci;
                        }
                    }
                    if (first_rise >= 0 && last_fall > first_rise) {
                        const double span_deg = crossings[last_fall].ang - crossings[first_rise].ang;
                        if (span_deg > 0.05 && span_deg < 3.0) {
                            out_mids.push_back((crossings[first_rise].ang + crossings[last_fall].ang) * 0.5);
                        }
                    }
                }
            }
        }
    };

    const std::vector<double> std_levels = {0.3, 0.4, 0.5, 0.6, 0.7, 0.8, 0.9, 1.0};
    std::array<int, 8> std_cnts{};
    std::vector<double> midpoints;
    evalSections(depths, std_levels, false, &std_cnts, midpoints);

    if (out_diag != nullptr) {
        out_diag->std_valid_sections = static_cast<int>(midpoints.size());
        out_diag->std_crossings = std_cnts;
        out_diag->max_depth_mm = max_depth_mm;
    }

    if (midpoints.size() < 3 && depths.size() >= 7) {
        // 5 点中值平滑消除局部单像素毛刺后执行两级鲁棒回退
        std::vector<double> smooth_depths = depths;
        for (size_t i = 2; i + 2 < depths.size(); ++i) {
            std::array<double, 5> win = {
                depths[i - 2], depths[i - 1], depths[i], depths[i + 1], depths[i + 2]
            };
            std::sort(win.begin(), win.end());
            smooth_depths[i] = win[2];
        }

        std::vector<double> fb_mids;
        evalSections(smooth_depths, std_levels, true, nullptr, fb_mids);
        if (fb_mids.size() < 3 && max_depth_mm >= 0.30) {
            std::vector<double> adapt_levels(8);
            const double lo_d = std::max(0.15, 0.25 * max_depth_mm);
            const double hi_d = std::max(lo_d + 0.10, 0.80 * max_depth_mm);
            for (int k = 0; k < 8; ++k) {
                adapt_levels[k] = lo_d + (hi_d - lo_d) * static_cast<double>(k) / 7.0;
            }
            evalSections(smooth_depths, adapt_levels, true, nullptr, fb_mids);
        }
        if (fb_mids.size() >= 3) {
            midpoints = std::move(fb_mids);
            if (out_diag != nullptr) {
                out_diag->used_fallback = true;
                out_diag->fallback_valid_sections = static_cast<int>(midpoints.size());
            }
        }
    }

    if (midpoints.size() < 3) {
        return std::numeric_limits<double>::quiet_NaN();
    }
    std::sort(midpoints.begin(), midpoints.end());
    const size_t n = midpoints.size();
    return (midpoints[(n - 1) / 2] + midpoints[n / 2]) * 0.5;
}

} // namespace

extern "C" WAFER_API int Wafer_FindFourViewEdgeCircle(
    const unsigned char** image_buffers,
    const double* stage_xy_mm,
    int width,
    int height,
    double pixel_size_um,
    WaferEdgeCircleResult* result
) {
    DiagLog diag;
    if (diag.enabled()) {
        diag.stream() << std::fixed << std::setprecision(4)
                      << "[Wafer_FindFourViewEdgeCircle] size=" << width << "x" << height
                      << " px_um=" << pixel_size_um << "\n";
    }
    if (!result) {
        if (diag.enabled()) {
            diag.stream() << "  return WAFER_ERR_INVALID_PARAM (result==null)\n";
        }
        return WAFER_ERR_INVALID_PARAM;
    }
    const double nan = std::numeric_limits<double>::quiet_NaN();
    *result = {nan, nan, nan, nan, nan};

    if (!image_buffers || !stage_xy_mm || width < 512 || height < 256 ||
        !std::isfinite(pixel_size_um) || pixel_size_um <= 0.0 ||
        static_cast<size_t>(width) > static_cast<size_t>(std::numeric_limits<int>::max()) / height) {
        if (diag.enabled()) {
            diag.stream() << "  return WAFER_ERR_INVALID_PARAM (dim/px_um)\n";
        }
        return WAFER_ERR_INVALID_PARAM;
    }
    for (int i = 0; i < 4; ++i) {
        if (!image_buffers[i] || !std::isfinite(stage_xy_mm[2 * i]) || !std::isfinite(stage_xy_mm[2 * i + 1])) {
            if (diag.enabled()) {
                diag.stream() << "  return WAFER_ERR_INVALID_PARAM (view=" << i << ")\n";
            }
            return WAFER_ERR_INVALID_PARAM;
        }
    }
    if (!(stage_xy_mm[0] > stage_xy_mm[4] && stage_xy_mm[2] > stage_xy_mm[6] &&
          stage_xy_mm[1] > stage_xy_mm[3] && stage_xy_mm[5] > stage_xy_mm[7])) {
        if (diag.enabled()) {
            diag.stream() << "  return WAFER_ERR_INVALID_PARAM (stage orientation)\n";
        }
        return WAFER_ERR_INVALID_PARAM;
    }

    try {
        const double scale = pixel_size_um / 1000.0;
        const cv::Point2d approx_center(
            0.25 * (stage_xy_mm[0] + stage_xy_mm[2] + stage_xy_mm[4] + stage_xy_mm[6]),
            0.25 * (stage_xy_mm[1] + stage_xy_mm[3] + stage_xy_mm[5] + stage_xy_mm[7])
        );
        double r0_mm = 0.0;
        std::vector<cv::Mat> images(4);
        for (int i = 0; i < 4; ++i) {
            images[i] = cv::Mat(height, width, CV_8UC1, const_cast<unsigned char*>(image_buffers[i]));
            r0_mm += 0.25 * std::hypot(stage_xy_mm[2 * i] - approx_center.x, stage_xy_mm[2 * i + 1] - approx_center.y);
        }

        std::vector<std::vector<ArcCandidate>> pos_arcs(4);
        std::vector<std::vector<ArcCandidate>> neg_arcs(4);
        cv::parallel_for_(cv::Range(0, 4), [&](const cv::Range& range) {
            for (int i = range.start; i < range.end; ++i) {
                extractArcsSignedRadon(
                    images[i], stage_xy_mm + 2 * i, approx_center, scale, 256,
                    pos_arcs[i], neg_arcs[i]
                );
            }
        });

        if (diag.enabled()) {
            diag.stream() << "  arc_counts pos/neg:";
            for (int i = 0; i < 4; ++i) {
                diag.stream() << " V" << i << "=" << pos_arcs[i].size() << "/" << neg_arcs[i].size();
            }
            diag.stream() << "\n";
        }

        ConsensusResult chosen;
        if (!selectConsensusForPolarity(pos_arcs, images, stage_xy_mm, 1, approx_center, r0_mm, pixel_size_um, chosen) &&
            !selectConsensusForPolarity(neg_arcs, images, stage_xy_mm, -1, approx_center, r0_mm, pixel_size_um, chosen)) {
            bool any_found = false;
            for (int i = 0; i < 4; ++i) {
                if (!pos_arcs[i].empty() || !neg_arcs[i].empty()) {
                    any_found = true;
                    break;
                }
            }
            const int err = any_found ? WAFER_ERR_FITTING_FAILED : WAFER_ERR_FEATURE_NOT_FOUND;
            if (diag.enabled()) {
                diag.stream() << "  consensus failed -> rc=" << err << "\n";
            }
            return err;
        }

        *result = {chosen.circle[0], chosen.circle[1], chosen.circle[2], chosen.rms_um, chosen.max_um};
        if (diag.enabled()) {
            diag.stream() << "  SUCCESS pol=" << chosen.polarity
                          << " center=(" << chosen.circle[0] << ", " << chosen.circle[1] << ")"
                          << " R=" << chosen.circle[2]
                          << " rms_um=" << chosen.rms_um << " max_um=" << chosen.max_um << "\n";
        }
        return WAFER_SUCCESS;
    } catch (const cv::Exception& ex) {
        if (diag.enabled()) {
            diag.stream() << "  cv::Exception: " << ex.what() << "\n";
        }
        return WAFER_ERR_UNKNOWN;
    } catch (...) {
        if (diag.enabled()) {
            diag.stream() << "  unknown exception\n";
        }
        return WAFER_ERR_UNKNOWN;
    }
}

extern "C" WAFER_API int Wafer_FindEightViewEdgeCircle(
    const unsigned char** image_buffers,
    const double* stage_xy_mm,
    int width,
    int height,
    double pixel_size_um,
    WaferEightViewEdgeCircleResult* result
) {
    DiagLog diag;
    if (diag.enabled()) {
        diag.stream() << std::fixed << std::setprecision(4)
                      << "[Wafer_FindEightViewEdgeCircle] size=" << width << "x" << height
                      << " px_um=" << pixel_size_um << "\n";
    }
    if (!result) {
        if (diag.enabled()) {
            diag.stream() << "  return WAFER_ERR_INVALID_PARAM (result==null)\n";
        }
        return WAFER_ERR_INVALID_PARAM;
    }
    const double nan = std::numeric_limits<double>::quiet_NaN();
    *result = {nan, nan, nan, nan, nan, nan};

    if (!image_buffers || !stage_xy_mm || width < 512 || height < 512 ||
        !std::isfinite(pixel_size_um) || pixel_size_um <= 0.0 ||
        static_cast<size_t>(width) > static_cast<size_t>(std::numeric_limits<int>::max()) / height) {
        if (diag.enabled()) {
            diag.stream() << "  return WAFER_ERR_INVALID_PARAM (dim/px_um)\n";
        }
        return WAFER_ERR_INVALID_PARAM;
    }
    for (int i = 0; i < 8; ++i) {
        if (!image_buffers[i] || !std::isfinite(stage_xy_mm[2 * i]) || !std::isfinite(stage_xy_mm[2 * i + 1])) {
            if (diag.enabled()) {
                diag.stream() << "  return WAFER_ERR_INVALID_PARAM (view=" << i << ")\n";
            }
            return WAFER_ERR_INVALID_PARAM;
        }
    }
    if (diag.enabled()) {
        diag.stream() << "  stage_xy:";
        for (int i = 0; i < 8; ++i) {
            diag.stream() << " V" << i << "=(" << stage_xy_mm[2 * i] << "," << stage_xy_mm[2 * i + 1] << ")";
        }
        diag.stream() << "\n";
    }
    if (!(stage_xy_mm[0] > stage_xy_mm[4] && stage_xy_mm[2] > stage_xy_mm[6] &&
          stage_xy_mm[1] > stage_xy_mm[3] && stage_xy_mm[5] > stage_xy_mm[7] &&
          stage_xy_mm[8] > stage_xy_mm[10] && stage_xy_mm[13] > stage_xy_mm[15])) {
        if (diag.enabled()) {
            diag.stream() << "  return WAFER_ERR_INVALID_PARAM (stage orientation)\n";
        }
        return WAFER_ERR_INVALID_PARAM;
    }

    try {
        const double scale = pixel_size_um / 1000.0;
        const cv::Point2d approx_center(
            0.25 * (stage_xy_mm[0] + stage_xy_mm[2] + stage_xy_mm[4] + stage_xy_mm[6]),
            0.25 * (stage_xy_mm[1] + stage_xy_mm[3] + stage_xy_mm[5] + stage_xy_mm[7])
        );
        double r0_mm = 0.0;
        for (int i = 0; i < 4; ++i) {
            r0_mm += 0.25 * std::hypot(stage_xy_mm[2 * i] - approx_center.x, stage_xy_mm[2 * i + 1] - approx_center.y);
        }

        std::vector<cv::Mat> base_images(7);
        for (int i = 0; i < 7; ++i) {
            base_images[i] = cv::Mat(height, width, CV_8UC1, const_cast<unsigned char*>(image_buffers[i]));
        }

        std::vector<std::vector<ArcCandidate>> pos_arcs(7);
        std::vector<std::vector<ArcCandidate>> neg_arcs(7);
        cv::parallel_for_(cv::Range(0, 7), [&](const cv::Range& range) {
            for (int i = range.start; i < range.end; ++i) {
                extractArcsSignedRadon(
                    base_images[i], stage_xy_mm + 2 * i, approx_center, scale, 256,
                    pos_arcs[i], neg_arcs[i]
                );
            }
        });

        if (diag.enabled()) {
            diag.stream() << "  base_arc_counts pos/neg:";
            for (int i = 0; i < 7; ++i) {
                diag.stream() << " V" << i << "=" << pos_arcs[i].size() << "/" << neg_arcs[i].size();
            }
            diag.stream() << "\n";
        }

        ConsensusResult chosen;
        if (!selectConsensusForPolarity(pos_arcs, base_images, stage_xy_mm, 1, approx_center, r0_mm, pixel_size_um, chosen) &&
            !selectConsensusForPolarity(neg_arcs, base_images, stage_xy_mm, -1, approx_center, r0_mm, pixel_size_um, chosen)) {
            bool any_found = false;
            for (int i = 0; i < 7; ++i) {
                if (!pos_arcs[i].empty() || !neg_arcs[i].empty()) {
                    any_found = true;
                    break;
                }
            }
            const int err = any_found ? WAFER_ERR_FITTING_FAILED : WAFER_ERR_FEATURE_NOT_FOUND;
            if (diag.enabled()) {
                diag.stream() << "  7-view consensus failed -> rc=" << err << "\n";
            }
            return err;
        }

        if (diag.enabled()) {
            diag.stream() << "  seed_consensus pol=" << chosen.polarity
                          << " center=(" << chosen.circle[0] << ", " << chosen.circle[1] << ")"
                          << " R=" << chosen.circle[2]
                          << " rms_um=" << chosen.rms_um << "\n";
        }

        const cv::Mat image7(height, width, CV_8UC1, const_cast<unsigned char*>(image_buffers[7]));
        Points world7;
        Points img7;
        View7DiagInfo v7_diag;
        if (!extractView7ProfileDP(
                image7, stage_xy_mm + 14, chosen.circle, chosen.polarity, scale,
                world7, img7, diag.enabled() ? &v7_diag : nullptr)) {
            if (diag.enabled()) {
                diag.stream() << "  extractView7ProfileDP failed -> rc=" << WAFER_ERR_FEATURE_NOT_FOUND << "\n";
            }
            return WAFER_ERR_FEATURE_NOT_FOUND;
        }

        if (diag.enabled()) {
            diag.stream() << "  view7_dp pts=" << v7_diag.dp_pts_count
                          << " depth=[" << v7_diag.min_depth_mm << ", " << v7_diag.max_depth_mm << "]mm"
                          << " g_raw_ref=" << v7_diag.g_raw_ref << " g_ref=" << v7_diag.g_ref
                          << " s_ref=" << v7_diag.s_ref << " rough_floor=" << v7_diag.rough_floor << "\n";
        }

        double left_x = -1.0;
        double right_x = -1.0;
        const bool has_notch = findNotchSpan(img7, world7, chosen.circle, scale, left_x, right_x);

        const double buf_px = std::max(55.0, 0.55 / scale);
        const double clean7_tol = std::max(0.25, 80.0 * scale);
        Points normal7;
        normal7.reserve(world7.size());
        for (size_t i = 0; i < world7.size(); ++i) {
            if (!has_notch || img7[i].x < left_x - buf_px || img7[i].x > right_x + buf_px) {
                if (std::abs(std::hypot(world7[i].x - chosen.circle[0], world7[i].y - chosen.circle[1]) - chosen.circle[2]) < clean7_tol) {
                    normal7.push_back(world7[i]);
                }
            }
        }
        normal7 = cleanRadialOutliers(normal7, chosen.circle, scale);
        if (diag.enabled()) {
            diag.stream() << "  findNotchSpan has_notch=" << (has_notch ? 1 : 0)
                          << " x=[" << left_x << ", " << right_x << "]"
                          << " normal7_pts=" << normal7.size() << "\n";
        }
        if (normal7.size() < 20) {
            if (diag.enabled()) {
                diag.stream() << "  normal7 insufficient (<20) -> rc=" << WAFER_ERR_FEATURE_NOT_FOUND << "\n";
            }
            return WAFER_ERR_FEATURE_NOT_FOUND;
        }

        std::vector<Points> groups8 = std::move(chosen.groups);
        groups8.push_back(std::move(normal7));

        cv::Vec3d circle8;
        if (!fitCircleGroups(groups8, circle8)) {
            if (diag.enabled()) {
                diag.stream() << "  fitCircleGroups(8) failed -> rc=" << WAFER_ERR_FITTING_FAILED << "\n";
            }
            return WAFER_ERR_FITTING_FAILED;
        }

        double mse = 0.0;
        double maximum = 0.0;
        for (const auto& group : groups8) {
            double sum = 0.0;
            for (const auto& p : group) {
                const double e = std::hypot(p.x - circle8[0], p.y - circle8[1]) - circle8[2];
                sum += e * e;
                maximum = std::max(maximum, std::abs(e));
            }
            mse += sum / (8.0 * static_cast<double>(group.size()));
        }
        const double rms = std::sqrt(mse) * 1000.0;
        if (!std::isfinite(rms) || rms > 100.0 * pixel_size_um) {
            if (diag.enabled()) {
                diag.stream() << "  rms check failed rms_um=" << rms
                              << " limit_um=" << (100.0 * pixel_size_um) << "\n";
            }
            return WAFER_ERR_FITTING_FAILED;
        }

        NotchAngleDiag angle_diag;
        const double angle = has_notch
            ? calcNotchAngle(world7, img7, circle8, width, diag.enabled() ? &angle_diag : nullptr)
            : nan;
        *result = {circle8[0], circle8[1], circle8[2], rms, maximum * 1000.0, angle};
        if (diag.enabled()) {
            diag.stream() << "  calcNotchAngle max_d=" << angle_diag.max_depth_mm
                          << " std_valid=" << angle_diag.std_valid_sections << " crossings=[";
            for (int k = 0; k < 8; ++k) {
                diag.stream() << (k > 0 ? "," : "") << angle_diag.std_crossings[k];
            }
            diag.stream() << "] fallback=" << (angle_diag.used_fallback ? 1 : 0)
                          << "(" << angle_diag.fallback_valid_sections << ")\n"
                          << "  SUCCESS final center=(" << circle8[0] << ", " << circle8[1] << ")"
                          << " R=" << circle8[2] << " rms_um=" << rms << " max_um=" << (maximum * 1000.0)
                          << " angle_deg=" << angle << "\n";
        }
        return WAFER_SUCCESS;
    } catch (const cv::Exception& ex) {
        if (diag.enabled()) {
            diag.stream() << "  cv::Exception: " << ex.what() << "\n";
        }
        return WAFER_ERR_UNKNOWN;
    } catch (...) {
        if (diag.enabled()) {
            diag.stream() << "  unknown exception\n";
        }
        return WAFER_ERR_UNKNOWN;
    }
}
