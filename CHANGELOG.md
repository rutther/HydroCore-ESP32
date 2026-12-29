# HydroCore Standard 版本记录

## v0.1.0-alpha.1

HydroCore Standard 首个 ESP32-P4 预发布版，基于 7B 297 R23M。面向 Windows 离线演练和源码验证。

### 下载与运行

下载 `HydroCore-Standard-v0.1.0-alpha.1-Windows.zip`，完整解压，双击 `HydroCore-7B.exe`。请保留同目录下的 `HC7MAP.BIN`。无需 Python 或开发板。GitHub 自动生成的 Source code 压缩包供开发使用。

在解压目录的 PowerShell 中运行 `.\HydroCore-7B.exe --two-pumps` 可直接进入双泵联锁推演。另有 `--empty` 空机接入和 `--commission` 手动调试场景。

### 本版内容

- 原生 LVGL 多曲线仪表、实时与回放、深浅主题。
- 传感器协议、开关量输入、采样计划和执行器配置。
- 动作编排、自动计划、双泵联锁与恢复核对。

### 验证范围

协议测试和离线主机测试已通过。下载包与独立重编版的两种主题共 88 帧画面逐帧一致。P4 实物输出保持锁定，尚未完成真板验收。本次没有可供现场安装的固件。

Windows ZIP 的 SHA-256

```text
b4cd115b75d996c5c053a5060f802525b34601beb2ee41ef9dc06121032a9c23
```
