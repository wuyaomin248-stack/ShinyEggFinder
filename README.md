# 奇波蛋标记

《蓝色星原：旅谣》的 Cabbird 插件：显示蛋名、距离和位置，保留品质颜色，隐藏品质与词条文字。

[下载安装包](https://github.com/wuyaomin248-stack/ShinyEggFinder/releases/latest) · [来源](NOTICE.md) · [免责声明](DISCLAIMER.md)

## 使用

1. 安装 [Cabbird v1.2.1](https://github.com/CabbirdAP/Cabbird/releases/tag/v1.2.1)，下载本仓库 Release 中的 **Windows x64 安装包**。
2. 退出游戏，将压缩包内 `ShinyEggFinder` 文件夹放入 `Cabbird/plugins/`，保留整个文件夹。
3. 启动游戏，在 Cabbird 启用 **奇波蛋标记**，点击 **扫描一次**，或开启 **每两秒刷新**。

- 地图：蛋名、距离及彩色菱形；列表另有 XYZ 坐标。
- 对应颜色取自游戏品质表，未知保持灰色；不显示词条及品质等级文字。
- 保留候选/未知筛选和原配置，不自动移动、拾取或孵化。
- 已在国服官服验证加载与地图标签；不提供拾取前闪光判定。其他客户端及长期稳定性待验证。

## 构建

Windows x64、MinGW GCC、Python 3.11；安装依赖后执行：

```powershell
python -m pip install pefile lupa
python tests/run.py --sdk sdk/include
```

产物：`out/ShinyEggFinder/`。版本 `0.2.3+local.clean-labels.1`，标签 `v0.2.3-clean-labels.1`；离线检查覆盖生产 Lua、UI、颜色、配置与 ABI。

非官方项目；原生插件在游戏进程内读取数据，更新或反作弊可能导致异常及账号风险，按现状提供。来源和许可见 [NOTICE.md](NOTICE.md)，**AGPL-3.0-only**，完整条款见 [LICENSE](LICENSE)。
