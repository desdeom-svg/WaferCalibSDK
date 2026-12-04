# WaferCalibSDK 三化申请邮件与提交前核对

> 申请文档：[三化申请_WaferCalibSDK_1.0.0_20261204.docx](file:///d:/Projects/opencvProject/WaferCalibSDK/docs/三化/三化申请_WaferCalibSDK_1.0.0_20261204.docx)

---

## 一、申请邮件（对照规范 2.2）

- **收件人**：三化评审组
- **抄送**：直属主管、部门负责人
- **附件**：`三化申请_WaferCalibSDK_1.0.0_20261204.docx`

### 主题
```text
【三化申请】新建-算法-模块化-通用算法算子/组件库-WaferCalibSDK-1.0.0-特项组-王涛
```

### 正文
```text
晶圆标定、光学预处理与几何定位算子收敛为 WaferCalibSDK 模块，4096×4096 畸变校正降至 5.7 ms，新工位集成从 5 人日降到 1.5 人日；新建申请，名称 WaferCalibSDK，版本 1.0.0；Git 仓库根见申请第七节；算法包发布至 \\192.168.15.20\Standard\Algorithm\WaferCalibSDK\1.0.0；当前应用机种 1 个（谷神星）。

附件为申请表，请评审。
```

---

## 二、发送前需补齐事项

1. **补填文档中的 `待补` 字段**：
   - 第 1 节：维护人 B 姓名；
   - 第 4.2 节：关联需求单号（替换 `REQ-待补`）；
   - 第 6 节：谷神星对应的脱敏客户代号与实际产线/设备台数。
2. **确认仓库、Tag 与公共盘路径**：
   - 在公司 `HTLibraryGroup` 下开通 `WaferCalibSDK` 受控仓库并打 `v1.0.0` Tag，同步 `samples/` 到 `htlibrarydemo`；
   - 确认工程/DLL 命名是否需要加 `HYC.` 前缀；
   - 将 `WaferCalibSDK.dll`、`WaferCalibSDK.lib`、`wafer_calib_c.h` 及接口 PDF 放到公共盘对应 `1.0.0` 目录；
   - 仓库根目录补一份 `NOTICE` 文件注明依赖 `OpenCV 4.10.0 (Apache-2.0)`。
