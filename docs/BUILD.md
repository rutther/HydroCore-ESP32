# 构建与测试

建议在 Windows 的短路径下检出源码。下列命令从仓库根目录执行。已验证的工具版本为 Python 3.13、Zig 0.14.1、Node.js 24 与 npm。请启用 Python 断言。字库和拼音表在 assets 目录，首次制字通过 npm 安装 lv_font_conv 1.5.3。

## Windows 离线程序

先准备 LVGL 9.5.0。已有 ESP-IDF 组件时，将 HC_COMPONENTS 设为包含 lvgl__lvgl 的目录。也可以单独解压对应组件，放置为 managed_components/lvgl__lvgl，确保其下有 src 和 lvgl.h。程序会核对关键源文件的 SHA-256。使用与 dependencies.lock 一致的组件和原始换行格式。

```powershell
$env:PYTHONUTF8 = "1"
$env:HC_ZIG = (Get-Command zig -ErrorAction Stop).Source
$env:HC_COMPONENTS = (Resolve-Path .\managed_components).Path
python -B tools/desktop.py
python -B tools/catalog.py 协议库.json build-host/HC7MAP.BIN
.\build-host\HydroCore-7B.exe
```

如需分发，保留 EXE、协议库 BIN 和 licenses 下的三个第三方许可文本。不要把整个 build-host 打包。

## 离线验证

```powershell
python -B tools/test_catalog.py
python -B tools/test_host.py
python -B tools/test_simulator.py
```

- 协议测试检查映射校验、合并与中断写入。主机测试检查采样、存储、CSV、计划调度和模拟联锁等行为。主机测试使用上面配置的 HC_ZIG。
- 模拟器测试需要已生成的 EXE 与 BIN。也可向脚本传入已解压的 Windows 包目录。两种主题各演练页面切换和十线同图，打印原始帧摘要，临时帧随测试目录清理。
- 发布版与重编版可以有不同的 PE 时间戳。校验下载包时使用同一个 Release 的 SHA256SUMS.txt，比较渲染结果时使用相同场景的帧摘要。

## ESP32-P4 编译检查

使用已激活的 ESP-IDF 5.5.5 环境和一个独立的空目录，路径需为 ASCII。第一次构建由组件管理器获取锁定依赖，后续复用该目录。工具链、制字依赖与联网下载环境由开发者准备。

```powershell
$env:PYTHONUTF8 = "1"
python -B tools/firmware.py C:/hc-build/standard-p4 --check-only
```

输出目录中的 verified 仅供检查。工程内版本号保留 0.1.0-dev，GitHub 预发布标签用于标识源码和模拟器。请勿将检查产物作为交付固件使用。
