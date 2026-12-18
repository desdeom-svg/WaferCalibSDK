# WaferDistortionCalib Demo 运行说明

1. 本目录包含可运行的 C# 测试工具 `WaferCalibTester.exe` 及 C++ 示例 `sample_distortion_correction.cpp`。
2. 运行前请将同级 `../算法发布包/WaferCalibSDK.dll` 及 `opencv_world410.dll` 拷贝至程序同级目录。
3. 覆盖导出接口：单/5 视野标定、文件标定、实时校正、模板保存/加载，共 6 个 C API。
