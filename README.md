# PluginBox 插件盒子

一个轻量的 Windows 桌面工具，用来浏览多个 Minecraft 插件市场，并把插件一键安装到 Java 版或基岩版服务器的插件目录里。

单文件绿色版，64 位与 32 位都有，Windows 10 到 Windows 11 全版本可用，不需要安装运行库。

## 功能

- 首次启动显示用户声明，同意后进入
- 多源插件市场：Modrinth、Hangar、GitHub 基岩版插件、自定义 JSON 源，可自由启用、禁用、添加
- 添加多个 Java 版或基岩版服务器目录，自动识别 `plugins` 目录，可设默认目录
- 把服务器文件夹直接拖进窗口即可添加
- 插件卡片支持直接下载或加入购物车，购物车统一选择目标服务器批量安装
- 只有一个服务器时自动选它，多个服务器时弹出选择
- 安装完成提示，支持检查更新与一键更新
- 三种界面风格：Material、Miuix、自定义（主色、圆角、字体缩放、深浅色），默认 Miuix
- 中文与英文界面，中文为内置默认
- 全部界面自绘，不依赖任何第三方 UI 库，内存占用低，老机器也能流畅运行

## 使用流程

1. 打开程序，阅读声明并勾选同意
2. 在「服务器」页添加服务器目录，程序会自动找到 `plugins`
3. 在「市场」页挑选插件，点「下载」或购物车图标
4. 选择目标服务器，等待下载与安装完成
5. 在「已安装」页检查更新，一键更新全部插件

## 插件源

内置源开箱可用，也可以自己加：

| 类型 | 说明 |
| --- | --- |
| Modrinth | 官方 API，按 Paper、Spigot、Purpur、Folia 分别列出 |
| Hangar | PaperMC 官方插件平台，按 Paper、Velocity、Waterfall 分别列出 |
| GitHub | 基岩版 PocketMine 生态，按 star 排序 |
| 自定义 | 任意 JSON 源，格式见 [docs/SOURCE.md](docs/SOURCE.md) |

自定义源支持 HTTPS 直链，字段包含 id、name、author、version、description、category、download、filename、size、page。

## 兼容性

- Windows 10 与 Windows 11，x86 与 x64
- 不写注册表，配置放在 `%APPDATA%\PluginBox`
- 单文件 exe，绿色运行，删除即卸载

## 构建

需要 mingw-w64 交叉编译工具链：

```bash
sudo apt-get install -y mingw-w64 make
python3 tools/make_icon.py src/res/icon.ico
make -j$(nproc) all
```

产物在 `dist/PluginBox64.exe` 与 `dist/PluginBox32.exe`。

在 Windows 上也可以用 MSYS2 的 mingw-w64 环境执行同样的 make 命令。

## 目录结构

```
src/core     字符串、JSON、版本号、文件系统、语言表
src/net      WinHTTP 网络层
src/pack     ZIP 解析与解压，自带 inflate
src/ui       GDI+ 绘制、主题、即时模式控件
src/app      状态、配置、业务逻辑与各个页面
src/res      图标、清单、版本信息
registry     内置精选源
docs         源格式与实现说明
```

## 协议

本项目使用 MIT 协议。你可以商用、自用、修改与再发布，但必须保留原作者署名与协议声明。

作者：VIPDKL

## 免责声明

所有插件由第三方插件源提供，版权归原作者所有。本工具只负责检索、下载与放置文件，不对插件的内容与安全性负责。安装前请自行确认来源可信，并做好服务器备份。
