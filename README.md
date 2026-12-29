# HydroCore Standard

**ESP32-P4 循环水控制器 · v0.1.0-alpha.1**

HydroCore 把仪表接入、采样、泵阀动作和自动计划放在同一块触摸屏上。在 Windows 上，你可以先接入一台模拟仪表，再试试让 pH 越过阈值，观察开关量输入如何阻止水泵启动。

[下载 Windows 离线模拟器](https://github.com/rutther/HydroCore-ESP32/releases/download/v0.1.0-alpha.1/HydroCore-Standard-v0.1.0-alpha.1-Windows.zip) · [版本说明与校验文件](https://github.com/rutther/HydroCore-ESP32/releases/tag/v0.1.0-alpha.1) · [源码构建](docs/BUILD.md)

> 首次预发布面向离线演练与开发验证。Windows 程序使用模拟数据，不连接真实设备。P4 工程只用于编译检查，实物输出锁定。本版不提供现场刷机包。

![原生 LVGL 仪表。左侧勾选测点，右侧同图对比多条曲线](docs/dashboard.png)

## 先试一次

完整解压 Windows 压缩包，在可写目录中双击 `HydroCore-7B.exe`，保留同目录的 `HC7MAP.BIN`。无需安装 Python。点击左侧勾选框，只改变右侧曲线的显示。选择「回放」查看历史，在「实时」返回当前数据。

在解压目录打开 PowerShell，还可以从三个不同的情境开始。

| 想试什么 | 启动命令 | 观察重点 |
| --- | --- | --- |
| 从空机接入 | `.\HydroCore-7B.exe --empty` | 在「设备接入」核对控制板、添加仪表、设采样计划，再配置执行器 |
| 调试已接设备 | `.\HydroCore-7B.exe --commission` | 在「设备调试」查看输入和预置输出，演练手动操作 |
| 双泵联锁 | `.\HydroCore-7B.exe --two-pumps` | 在推演中选择 DI1 闭合，再选择 pH ≥ 8。对照 DI1 断开时的结果 |

### 从接入到自动运行

![B22 控制板的仪表、开关量输入和输出通道](docs/access.png)

- **设备接入**　先核对仪表地址和协议，再选采样参数。图表显示间隔与设备采样计划分开设置。协议示例见 [协议库.json](协议库.json)。
- **动作配置**　把输出通道和动作顺序组合起来，检查每一步的持续时间与等待时间。
- **自动计划**　核对触发条件、恢复条件和联锁。下图中即使恢复调度，DI1 断开仍会阻止整组启动。

![恢复调度前的双泵条件核对](docs/schedule.png)

## 产品线

| 版本 | 目标平台 | 当前状态 |
| --- | --- | --- |
| **Standard 标准版** | 微雪 ESP32-P4-WIFI6-Touch-LCD-7B，1024 × 600，HC7B-B22 外设板 | 本仓库，原生 LVGL 9.5.0 |
| Pro 及以上 | 树莓派或其他 Linux 板卡 | [Linux 项目](https://github.com/rutther/HydroCore4pi) 独立维护 |
| Lite | ESP32-S3 候选 | 规划中，尚未发布 |

后续标准版优先验证真板显示与触控、接口和引脚状态、存储断电恢复、联锁、内存峰值及长期运行。Windows 测试不能证明这些项目已通过，也不能验证板端 Wi-Fi 和手机访问。

## 源码和第三方材料

[构建与测试](docs/BUILD.md) · [首版记录](CHANGELOG.md) · [第三方声明](licenses/README.md)

本项目未为 HydroCore 自有代码指定开源许可证。第三方材料按各自许可使用。
