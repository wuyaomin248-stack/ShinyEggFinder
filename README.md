# 奇波蛋标记

《蓝色星原：旅谣》的 Cabbird 插件：显示奇波蛋名称、位置、距离和品质颜色。

[下载安装包](https://github.com/wuyaomin248-stack/ShinyEggFinder/releases/latest) · [来源](NOTICE.md) · [免责声明](DISCLAIMER.md)

## 使用

1. 安装 [Cabbird v1.2.1](https://github.com/CabbirdAP/Cabbird/releases/tag/v1.2.1)，下载本仓库 Release 中的 **Windows x64 安装包**。
2. 退出游戏，将压缩包内 `ShinyEggFinder` 文件夹覆盖到 `Cabbird/plugins/`。
3. 启动游戏，启用 **奇波蛋标记**，进入大世界后点击 **扫描一次**。

- 保留蛋名、距离、XYZ 列表和彩色标记，颜色缺失或冲突时为灰色。
- 新配置默认手动扫描；需要持续显示时打开 **自动刷新（每5秒）**，已有开关设置保留。
- 扫描分批执行，重复点击合并；失败后暂停，回到大世界再手动重试。
- 标记服务不可用时仍可用坐标列表，角色位置不可用时隐藏距离。
- **不提供拾取前闪光判定**，不自动移动、拾取或孵化。

## 0.3.2 日服启动与大列表适配

本地适配目标为日服 PC 1.0.2 / 资源版本 3421686。本版对启动时 Lua 元数据暂未就绪及较大的静态地图物件列表作有界恢复：启动扫描最多退避重试20次，动态/静态物件列表各最多8192条，去重队列最多16384条，每次 Game 回调最多处理128条。超过重试上限或遇到数据/接口不兼容时暂停，需手动点击扫描。

验证：16组离线功能回归、严格编译、x64 PE、导入与本地化检查通过。公开前的运行日志确认0.3.0已在日服扫出地图物件，但本轮没有在新启动的日服进程中完成0.3.2实机复验；日服新版运行结果仍待单独确认。其他机器及客户端兼容性、实机帧率影响也未覆盖。

## 构建

Windows x64、MinGW GCC、Python 3.11：

```powershell
python -m pip install pefile lupa
python tests/run.py --sdk sdk/include
```

产物：`out/ShinyEggFinder/`。版本 `0.3.2+local.jp-adapt.1`，发布标签 `v0.3.2-jp-adapt.1`。源码包包含对应源码和公共 SDK。

非官方项目；原生插件在游戏进程内读取数据，客户端更新或反作弊可能导致异常及账号风险，按现状提供。来源和许可见 [NOTICE.md](NOTICE.md)，**AGPL-3.0-only**，完整条款见 [LICENSE](LICENSE)。
