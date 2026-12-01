# 工业相机在线实时校正 FPGA 纯 C99 参考代码逻辑与硬件转换指南

- **面向对象**：FPGA 逻辑开发工程师（Verilog / SystemVerilog / Vitis HLS）、数字 IC 设计工程师
- **代码定位**：从 `WaferCalibSDK`（C++ / OpenCV）剥离出的**零第三方依赖、全定点化、无动态堆分配**纯 C99 硬件等效参考实现
- **覆盖功能**：暗场校正、平场校正、反射率 LUT 映射、几何畸变校正（Ring Line Buffer 流式重采样）

---

## 一、 文件清单与编译运行方式

### 1.1 源码文件清单

所有纯 C99 参考代码独立位于 `fpga_ref/` 目录，**不依赖 OpenCV、Eigen 或任何操作系统专有库**，可直接导入 Vitis HLS 进行综合参考，或对照每一行代码编写 RTL（Verilog / VHDL）：

| 文件路径 | 核心职责 | 备注 |
|---|---|---|
| [`fpga_ref/wafer_fpga_isp.h`](../fpga_ref/wafer_fpga_isp.h) | 硬件定标常量、数据结构（紧凑对齐）、离线量化接口、实时像素级与行级流水线声明 | C99 / C++ 兼容 |
| [`fpga_ref/wafer_fpga_isp.c`](../fpga_ref/wafer_fpga_isp.c) | 全部 4 个在线模块的定点算子、Ring Line Buffer 状态机与 Horner 建表实现 | 0 动态 `malloc`、0 实时浮点、0 硬件除法 |
| [`fpga_ref/test_fpga_isp_ref.c`](../fpga_ref/test_fpga_isp_ref.c) | 单元测试、浮点 vs 定点对照验证、Ring Buffer 0-LSB 对齐检验与 4K 基准程序 | 含黄金浮点参考对照 |

### 1.2 独立编译与运行命令（Windows MSVC 示例）

在项目根目录下执行以下命令（使用 VS2022 编译器，无 OpenCV 依赖）：

```bat
cmd /c "\"D:\soft\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat\" && cl /nologo /O2 /W4 /TC /utf-8 /Fe:fpga_ref\test_fpga_isp_ref.exe fpga_ref\wafer_fpga_isp.c fpga_ref\test_fpga_isp_ref.c && fpga_ref\test_fpga_isp_ref.exe"
```

Linux / GCC 或 HLS 仿真环境编译命令：

```bash
gcc -std=c99 -O2 -Wall -Wextra fpga_ref/wafer_fpga_isp.c fpga_ref/test_fpga_isp_ref.c -lm -o test_fpga_isp_ref && ./test_fpga_isp_ref
```

---

## 二、 整体数据流架构与离线/在线分工

为兼顾相机内部 FPGA 的实时性（$\ge 200\text{ MHz}$ 单拍单像素吞吐）与资源占用，系统将复杂浮点运算**全部剥离到上位机/ARM 离线阶段**，FPGA 内部只跑纯粹的定点整数与查表流水线：

```mermaid
flowchart TB
    subgraph Offline["1. 上位机 / ARM 离线准备阶段 (仅切配方/上电时执行 1 次)"]
        O1["平场 float32 增益图"] --> Q1["wafer_fpga_quantize_ffc_gain()<br>量化为 Q2.14 (uint16_t)"]
        O2["10 系数畸变多项式"] --> Q2["wafer_fpga_build_distortion_remap_table()<br>Horner 展开为 S7.8 偏移 (int16 x2)"]
        O3["暗场模板 (8-bit) / 反射率 LUT (256B)"]
    end

    Q1 -->|写入相机 DDR4| DDR["板载 DDR4 外部存储器"]
    Q2 -->|写入相机 DDR4| DDR
    O3 -->|暗场入 DDR / LUT 入 BRAM| DDR

    subgraph Online["2. FPGA 实时像素流水线 (像素时钟域 clk_pixel, 0 浮点, 0 除法)"]
        CIS["CMOS RAW 流<br>in_pixel (8-bit)"] --> M1["模块 1: wafer_fpga_dark_sub_pixel<br>(9-bit 减法 + 下溢置 0)"]
        M1 --> M2["模块 2: wafer_fpga_ffc_pixel<br>(8x16 DSP 乘法 + 8192 舍入 >> 14)"]
        M2 --> M3["模块 3: wafer_fpga_lut_pixel<br>(256x8 双口 BRAM 查表)"]
        M3 -->|逐行写入| LB["Ring Line Buffer (片上 BRAM)<br>depth >= 2*margin + 2 (2 的幂)"]
        LB -->|Pre-fill 滞后 margin 行后同步读 4 邻域| M4["模块 4: wafer_fpga_distortion_process_line<br>+ wafer_fpga_bilinear_interp_q8"]
        M4 --> OUT["校正后 AXI4-Stream 视频流"]
    end

    DDR -.->|行突发 AXI-MM 预取| M1
    DDR -.->|行突发 AXI-MM 预取| M2
    DDR -.->|行突发 AXI-MM 预取| M4
```

---

## 三、 逐模块代码逻辑、流程与硬件映射详解

### 3.1 模块 1：暗场底噪扣除单元（Dark Field Subtraction）

- **对应 C 函数**：`wafer_fpga_dark_sub_pixel(uint8_t in_pixel, uint8_t dark_pixel, bool bypass)`
- **输入输出与位宽**：
  - 输入：`in_pixel` (`uint8_t`, 8-bit)，`dark_pixel` (`uint8_t`, 8-bit，来自 DDR 行 FIFO)，`bypass` (`1-bit`)
  - 输出：`uint8_t` (8-bit)
- **内部代码逻辑流程**：

```mermaid
flowchart LR
    A["in_pixel [7:0]<br>dark_pixel [7:0]"] --> B["符号扩展至 9-bit<br>diff = in - dark"]
    B --> C{"diff < 0 ?<br>(符号位为 1)"}
    C -- 是 --> D["下溢截断输出 0"]
    C -- 否 --> E["取低 8 位 diff[7:0]"]
    D --> M{"bypass == 1 ?"}
    E --> M
    A -.->|直通路径| M
    M -- 是 --> F["输出 in_pixel"]
    M -- 否 --> G["输出扣除结果"]
```

- **定点公式与溢出保护**：
  $$\text{diff}[8:0] = \text{int16\_t}(\text{in\_pixel}) - \text{int16\_t}(\text{dark\_pixel})$$
  $$\text{out} = (\text{diff} < 0)\ ?\ 0\ :\ \text{uint8\_t}(\text{diff})$$
- **硬件原语与时序**：1 个 9-bit LUT 减法器 + 1 个多路选择器（MUX），**流水深度 1 个时钟周期**。

---

### 3.2 模块 2：平场增益校正单元（Flat Field Correction）

- **离线量化函数**：`wafer_fpga_quantize_ffc_gain`
  将上位机 `CV_32FC1` 浮点增益矩阵 $G(x,y)$ 乘以 $2^{14} = 16384$ 并四舍五入钳位到 `[0, 65535]`（**$Q2.14$ 无符号定点数**，最大可表达增益 `3.9999`，覆盖 SDK 默认钳位上限 `3.5f`）。
- **在线 C 函数**：`wafer_fpga_ffc_pixel(uint8_t in_pixel, uint16_t gain_q14, bool bypass)`
- **输入输出与位宽**：
  - 输入：`in_pixel` (8-bit)，`gain_q14` (`uint16_t`, 16-bit $Q2.14$)，`bypass` (`1-bit`)
  - 输出：`uint8_t` (8-bit)
- **内部代码逻辑流程**：

```mermaid
flowchart LR
    A["in_pixel [7:0]<br>gain_q14 [15:0]"] --> B["DSP48 无符号乘法<br>prod[23:0] = in * gain"]
    B --> C["加半位舍入偏置<br>sum = prod + 8192"]
    C --> D["固定右移 14 位<br>scaled[9:0] = sum >> 14"]
    D --> E{"scaled > 255 ?<br>(高位 [9:8] != 0)"}
    E -- 是 --> F["饱和截断输出 255"]
    E -- 否 --> G["输出 scaled[7:0]"]
```

- **定点公式与溢出保护**：
  $$\text{prod}[23:0] = \text{uint32\_t}(\text{in\_pixel}) \times \text{uint32\_t}(\text{gain\_q14})$$
  $$\text{scaled}[9:0] = (\text{prod} + 8192\text{U}) \gg 14, \quad \text{out} = \min(255\text{U},\ \text{scaled})$$
- **硬件原语与时序**：1 个 DSP48 乘法器（$8 \times 16 \to 24$ 位）+ 1 个常量加法器/位截取 + 高位比较器，**流水深度 2 个时钟周期**。

---

### 3.3 模块 3：反射率 LUT 查表单元（Reflectance LUT）

- **对应 C 函数**：`wafer_fpga_lut_pixel(uint8_t in_pixel, const uint8_t lut_256[256], bool bypass)`
- **辐射融合函数**：`wafer_fpga_radiometric_pixel(...)` 直接把 Dark $\to$ FFC $\to$ LUT 级联在单像素寄存器链上，**无任何中间整帧 DDR 回写**。
- **输入输出与位宽**：
  - 输入：`in_pixel` (8-bit，直连双口 RAM 读地址端口 `addr_a[7:0]`)
  - 输出：`lut_256[in_pixel]` (8-bit)
- **硬件原语与时序**：
  - 使用片上 1 块 18K BRAM（仅用 $256 \times 8\text{ bit} = 256\text{ B}$）或分布式 LUT RAM；
  - 工程上例化 `LUT_Ping` 与 `LUT_Pong` 两份 RAM，上位机通过 AXI-Lite 写入后台 RAM，并在下一帧 `SOF (tuser)` 消隐沿瞬时切换读选通信号；
  - **流水深度 1 个时钟周期**。

---

### 3.4 模块 4：几何畸变校正单元（Distortion Remap + Ring Line Buffer）

- **离线建表函数**：`wafer_fpga_build_distortion_remap_table`
  完全复用 `WaferCalibSDK` 中 `distortion_correction.cpp` 的 **Horner 霍纳法则行级提取**（避免 FPGA 实时计算 10 项三阶交叉乘积）：
  1. 将归一化行坐标 $v = \frac{2 \cdot \text{row}}{H-1} - 1$ 预先坍缩为每行的 4 个常数 $D_0, D_1, D_2, D_3$；
  2. 对每列计算相对偏移 $\Delta x = \text{src\_x} - \text{col}$、$\Delta y = \text{src\_y} - \text{row}$；
  3. 量化为 **$S7.8$ 有符号定点数** `WaferFpgaRemapOffset`（`int16_t dx_q8, dy_q8`，共 4 字节对齐），覆盖 $[-128, +127.996]$ 像素偏移，精度 $\frac{1}{256}$ 像素，并统计最大纵向跨度 `required_margin_lines` 与建议 2 的幂缓存深度 `recommended_ring_depth`。

- **在线 C 函数**：
  - `wafer_fpga_linebuf_init` / `wafer_fpga_linebuf_write_line`：片上环形行缓存管理；
  - `wafer_fpga_distortion_process_line`：单行坐标还原、边界保护与 4 邻域取数；
  - `wafer_fpga_bilinear_interp_q8`：三级流水双线性插值核。

- **单像素重采样与三级插值流程**：

```mermaid
flowchart LR
    Off["DDR 偏移量<br>dx_q8, dy_q8 (S7.8)"] --> Add["coord_q8 = (dst << 8) + offset_q8"]
    Add --> Split["floor_div_256 拆解<br>整数坐标 (x0, y0)<br>小数权重 wx, wy [0..255]"]
    Split --> Border{"坐标越界检查"}
    Border -- "越界 & 模式 0" --> Zero["邻域赋 0 (纯黑)"]
    Border -- "越界 & 模式 1" --> Clamp["钳位至 [0..w-1, 0..h-1]"]
    Border -- 正常 --> RingAddr["slot = y & (depth - 1)<br>读 BRAM P00,P10,P01,P11"]
    Clamp --> RingAddr
    Zero --> S1
    RingAddr --> S1["Stage 1 (水平加权)<br>s0 = p00*(256-wx) + p10*wx<br>s1 = p01*(256-wx) + p11*wx"]
    S1 --> S2["Stage 2 (垂直加权)<br>t = s0*(256-wy) + s1*wy"]
    S2 --> S3["Stage 3 (定标输出)<br>val = (t + 32768) >> 16"]
```

- **三级流水插值定点推导**：
  - $\text{inv\_wx} = 256 - w_x$，$\text{inv\_wy} = 256 - w_y$（范围 $[1, 256]$）；
  - Stage 1 最大值：$255 \times 256 = 65280 < 2^{16}$（16-bit 无符号不溢出）；
  - Stage 2 最大值：$65280 \times 256 = 16{,}711{,}680 < 2^{24}$（25-bit 加法器绰绰有余）；
  - Stage 3 定标：$(t + 32768) \gg 16$，保留上限保护 `min(255, val)`。

---

## 四、 Ring Line Buffer 实时流式状态机与防覆盖约束

在 `wafer_fpga_isp_process_frame_streaming` 中，为了**不将整帧 16MB 图像缓存到外部 DDR 再二次读回**，算法采用**片上环形行缓存（Ring Line Buffer）+ 三段式行级状态机**实现线速直出：

### 4.1 三段式状态机时序图

设纵向最大畸变安全裕度为 $M = \text{max\_vertical\_margin}$（例如 30 行），行缓存深度 $D = 64$（2 的幂）：

```mermaid
gantt
    title FPGA 行级流式流水线三段式状态机 (以 Height=H, Margin=M 为例)
    dateFormat X
    axisFormat 第 %s 行周期

    section 输入流 (Dark->FFC->LUT 写入 Ring Buffer)
    Pre-fill 预热期 (写入 0 .. M-1)          :active, in1, 0, 30
    Steady-State 稳态期 (写入 M .. H-1)      :in2, 30, 100
    Flush 期 (无新行写入，等待帧结束)         :done, in3, 100, 130

    section 输出流 (畸变校正读取并输出)
    等待前 M 行蓄水 (不输出)                  :crit, out1, 0, 30
    Steady-State 同步输出 (输出 0 .. H-M-1)  :active, out2, 30, 100
    Flush 排空输出 (输出 H-M .. H-1)         :out3, 100, 130
```

### 4.2 为什么必须强制要求 $D \ge 2M + 2$ 且 $D$ 为 2 的幂？

1. **无除法寻址**：当 $D$ 为 2 的幂（如 64、128）时，第 $y$ 行在 BRAM 中的物理槽位直接为：
   $$\text{slot}(y) = y \ \& \ (D - 1)$$
   在 RTL 中仅需截取行计数器的低 $\log_2 D$ 位（零逻辑延时）。
2. **防读写碰撞定理**：
   在稳态期刚把第 `in_y` 行写入缓存并准备输出 `dst_y = in_y - M` 行时：
   - 畸变双线性插值需要的垂直窗口范围是 $[dst\_y - M,\ dst\_y + M + 1]$（含 `+1` 下邻行），即 $[in\_y - 2M,\ in\_y + 1]$；
   - 其中最新刚写入的是第 `in_y` 行，最老需要保留的是第 `in_y - 2M` 行，二者行号差为 $2M$（共 $2M + 1$ 个整数行需要同时有效，加双线性向下行共 $2M + 2$ 行槽位）；
   - 只要满足 $D \ge 2M + 2$，写指针 `in_y` 绕回后绝对不会踩踏仍处于可读窗口最底端的 `in_y - 2M` 行，确保 **Ring Line Buffer 方案与整帧随机访问达到 0 LSB 逐像素完全一致**。

---

## 五、 实时性设计要点与 C-to-FPGA 转换 Checklist

| 设计维度 | 纯 C 参考代码实现 | FPGA (Verilog / HLS) 对应转换方式 |
|---|---|---|
| **禁止实时浮点** | `float`/`double` 仅出现在 `quantize` 与 `build_remap` 两个离线函数 | 上位机/ARM 算好后写 DDR，FPGA 实时通路全为 `uint8_t` / `int16_t` / `uint16_t` / `uint32_t` |
| **禁止实时除法/取模** | 全部采用 `>> 14`、`>> 16`、`(int32 >> 8)` 与 `& depth_mask` | RTL 直接截位（Wire Slicing），不消耗任何除法器 IP |
| **零动态内存分配** | 实时函数零 `malloc`/`free`，行缓存通过外部指针绑定 | 在 Verilog 中声明双口 BRAM IP 核阵列；在 HLS 中加 `#pragma HLS ARRAY_PARTITION` |
| **行缓存读写带宽** | `sample_linebuf_pixel` 在单列周期内读取 `p00, p10, p01, p11` | 将相邻奇偶行分成 **Even/Odd 双 Bank BRAM**，再配合移位寄存器缓存相邻两列，即可实现 **1 clock/pixel** 无阻塞四邻域并行读取 |
| **多像素并行扩展** | 当前按单像素/单周期逻辑撰写 | 如需 $> 200\text{ MHz}$ 以上更高吞吐，可将 Dark/FFC/LUT 通道复制为 2-pixel/4-pixel 并行；畸变模块则扩充 BRAM 读端口为 2/4 路查找 |
| **调试与旁路支持** | `bypass_mask` 控制 4 位独立旁路 | 直接映射至 AXI4-Lite `0x004` 寄存器 (`BYPASS_REG`)，上电全旁路便于现场联调 |
