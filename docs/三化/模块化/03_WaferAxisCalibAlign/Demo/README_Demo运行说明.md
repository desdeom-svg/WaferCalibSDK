# WaferAxisCalibAlign Demo 运行说明

1. 本目录包含 `WaferCalibTester.exe` 及 C++ 示例 `sample_mark_center.cpp`、`sample_line_angle.cpp`。
2. 运行前请将同级 `../算法发布包/WaferCalibSDK.dll` 及 `opencv_world410.dll` 拷贝至程序同级目录。
3. 覆盖导出接口：9 点/变长点轴像素标定与互转（5 个）、旋转中心（2 个）、单/双视野水平测角（2 个）、十字 Mark（1 个），共 10 个 C API。
