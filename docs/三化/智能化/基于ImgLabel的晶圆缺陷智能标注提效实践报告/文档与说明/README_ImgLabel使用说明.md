# ImgLabel 工业智能图像标注工作台

ImgLabel 是一款面向工业视觉检测、缺陷分析与高精度图像分割/检测的高效标注系统。系统基于 **PyQt5** 开发，内置 **小样本视觉记忆引擎（DINOv2）**、**多协议大模型连接中心（VLM/LLM Agent）** 以及严格的 **工业级数据版本治理与受约束导出流程**。

---

## 核心特性

- **多模式标注支持**：支持矩形框检测（Detection）、多边形分割（Segmentation）、轮廓提取与微调。
- **小样本视觉记忆预标注**：
  - 基于 DINOv2 视觉特征编码器，仅需标注少量种子样本（约 10 张）即可建立基线记忆；
  - 预测结果写入“AI 草稿复核层”，绝不破坏已有正式人工标签；
  - 支持正样本、负样本（Hard Negative）持续增量学习与历史版本回溯。
- **多模型连接中心（Model Connections）**：
  - 深度集成 OpenAI、Anthropic Claude、Google Gemini、本地 Ollama 以及自定义 HTTP 服务；
  - 密钥安全管理（通过 Windows 凭据管理器加密存储）；
  - 支持基于大语言/多模态模型（VLM）的 Agent 辅助规划与自动初标。
- **多配方与版本管控**：
  - 单个项目支持多种独立配方，同一底图在不同配方下拥有独立标注和标签集；
  - 严格的状态机管理：`未标注` -> `标注中` -> `已完成` -> `待审核` -> `已通过` / `已退回`；
  - 数据集划分防泄漏校验：Train / Val / Test 隔离，相同哈希图像强制归入同一划分。
- **安全受约束导出**：
  - 严格限制仅导出“当前活动配方”中“已完成且审核通过”的数据；
  - 支持标准 COCO、VOC、LabelMe JSON 多种格式导出，附带防篡改清单 `export_manifest.json`；
  - 自动创建 SQLite 双重热备与操作版本撤销。

---

## 目录结构

```text
ImgLabel/
├── app.py                             # 应用程序主入口
├── config.json                        # 运行时默认配置
├── requirements-model-connections.txt # 模型连接中心依赖库
├── core/                              # 核心业务逻辑层
│   ├── agent/                         # VLM 智能体辅助与规划算法
│   ├── annotation/                    # 标注几何图形管理与状态机
│   ├── database/                      # SQLite 项目事实库与版本归档
│   ├── memory/                        # DINOv2 小样本视觉记忆引擎
│   └── model_connections/             # 多协议大模型通信与凭据管理
├── gui/                               # 用户交互界面层 (PyQt5)
│   ├── canvas.py                      # 标注核心画布组件
│   ├── main_window.py                 # 主工作窗口
│   ├── model_connection_center.py     # 模型连接中心面板
│   └── few_shot_dialog.py             # 小样本工作台界面
├── docs/                              # 技术架构说明与开发规范
└── tests/                             # 单元测试与集成测试套件
```

---

## 运行环境与安装部署

### 1. 基础环境
- 操作系统：Windows 10/11 (x64)
- Python 版本：Python 3.10+
- 推荐使用 CUDA 11.8 / 12.x 环境（RTX 30/40系列 GPU 可启用硬件加速）

### 2. 虚拟环境配置
```powershell
# 创建并激活虚拟环境
python -m venv .venv
.\.venv\Scripts\Activate.ps1

# 升级基础包管理器
python -m pip install --upgrade pip

# 安装基础图形与核心图像依赖
pip install PyQt5 opencv-python numpy pillow torch torchvision

# 安装大模型连接中心依赖（可选）
pip install -r requirements-model-connections.txt
```

### 3. 验证 GPU 硬件加速
```powershell
# 1. 确认 PyTorch 是否绑定了 CUDA
python -c "import torch; print('CUDA 可用性:', torch.cuda.is_available()); print('设备:', torch.cuda.get_device_name(0) if torch.cuda.is_available() else 'CPU')"

# 2. 实时观察 GPU 显存占用与调用情况
nvidia-smi -l 1
```

### 4. 启动程序
```powershell
python app.py
```
或直接双击运行根目录下的 `run.bat`。

---

## 核心操作指引

### 1. 项目创建与图片导入
1. 点击菜单栏 **“文件” -> “新建项目”**，选择空目录并设定项目名称。
2. 创建专属配方，定义目标类别与颜色配置。
3. 批量导入待标注图样，系统将自动哈希去重并存入 `assets/images/`，避免引用外部路径失效。

### 2. 小样本预标注工作流
1. 先人工细致完成约 10 张样本标注并标记为“已通过”。
2. 点击顶部菜单栏 **“智能” -> “小样本标注工作台”**。
3. 在“模型与运行环境”中确认 DINOv2 模型（推荐 `ViT-S/14`）已就绪。
4. 切换到“记忆版本治理”，点击 **“建立新记忆基线”** 生成初代记忆特征。
5. 在“预标注与复核”中框选测试图像批次，点击 **“开始预标注”**。
6. 进入“AI 草稿复核”面板，人工审查接受/拒绝/修正候选框，提交后自动生成迭代优化模型版本。

### 3. 数据集受约束导出
- 仅支持导出状态为 **“已完成且已通过”** 的样本。
- 支持直接导出为标准的 COCO 或 LabelMe 格式，导出物料会自动包含统一重命名的 `sample_id`，防止不同目录下同名图片冲突。

---

## 注意事项
- 项目所有元数据均存储于工程目录下的 `project.sqlite`，关闭程序时会自动在 `backups/` 生成快照，切勿在运行中强行修改或锁定数据库。
- 模型大权重文件（如 `.pt`, `.onnx`）请放置于本地独立模型目录，项目 `.gitignore` 已配置过滤，避免无意提交导致仓库膨胀。
