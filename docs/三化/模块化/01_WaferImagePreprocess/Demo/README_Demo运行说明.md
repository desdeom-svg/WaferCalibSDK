# WaferImagePreprocess Demo 运行说明

1. 本目录包含可运行的 C# 可视化测试工具 `WaferCalibTester.exe` 及 C++ 示例 `sample_noise_reduction.cpp`。
2. 为避免重复打包，`WaferCalibSDK.dll` 位于同级 `../算法发布包/WaferCalibSDK.dll`；运行 `WaferCalibTester.exe` 前请将 `WaferCalibSDK.dll`（及 `opencv_world410.dll`）置于同目录。
3. 覆盖导出接口：暗场降噪（2 个）、反射率 LUT（6 个）、平场与三合一预处理流水线（3 个），共 11 个 C API。
