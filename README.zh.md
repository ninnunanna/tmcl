<p align="center">
  <img src="tmcl.png" width="80" alt="TMCL logo" />
</p>
<h1 align="center">Terminal Minecraft Launcher</h1>

> *[English](README.md)*

## 介绍

Terminal Minecraft Launcher（TMCL）是一款轻量级、基于 TUI 的 Minecraft Java 版启动器，
使用 C 语言开发，主要面向 GNU/Linux 系统，以 GPLv3 许可证发布。

### 开发进度

TMCL 目前支持安装和启动以下游戏版本：
- **原版**（Vanilla）——所有正式版、快照版及远古版本
- **Fabric** ——自动列出该版本可用的 Loader 供选择
- **Forge** ——1.13+ 新版及 1.7.10–1.12.2 旧版
- **NeoForge** ——1.20.2 及以上

TMCL 可以加载、管理、下载模组，但不包含模组依赖处理、光影包、资源包、整合包或 OptiFine 自动安装等功能。

#### 其他功能

- **账户**：微软正版登录（设备码授权）、离线账户、LittleSkin 与自定义 Yggdrasil 验证服务（自动注入 authlib-injector）
- **模组来源**：CurseForge 或 Modrinth，支持关键词搜索、按游戏版本 / 加载器筛选、启用与禁用、删除
- **启动配置**：全局或按版本单独指定 Java 路径、内存与 JVM 参数，可选每个版本独立存档 / 模组目录
- **下载源**：官方源或 BMCLAPI 镜像

## 安装

### 依赖

构建依赖：

- **GCC**（C 编译器）
- **ncursesw** ——终端 UI 库
- **cJSON** ——JSON 解析库
- **pthread** ——多线程

运行时需要：

- **curl** ——全部 HTTP 请求都通过它完成
- **unzip** ——解压 Forge / NeoForge 安装包
- **Java** ——TMCL不需要，运行游戏所需，版本随游戏版本而定，需自行安装；也可在 Config 页手动指定

Debian / Ubuntu:

```bash
sudo apt install gcc libncurses-dev libcjson-dev curl unzip
```

Arch Linux:

```bash
sudo pacman -S gcc ncurses cjson curl unzip
```

### 从源码构建

```bash
git clone https://codeberg.org/ninnu/tmcl.git
cd tmcl
make                        # 仅编译
sudo make install           # 安装到 /usr/local/bin/tmcl
sudo make uninstall         # 卸载
```

### 打包安装（Arch Linux）

仓库里自带 AUR 用的 `PKGBUILD`，可以直接构建成 pacman 包：

```bash
git clone https://codeberg.org/ninnu/tmcl.git
cd tmcl/packaging/aur/tmcl-git
makepkg -si                 # 构建并安装到 /usr/bin/tmcl
```

包名 `tmcl-git`，上架 AUR 后可直接 `yay -S tmcl-git`（AUR 目前暂停新账号注册，恢复后会补上）。

## 操作说明

- 中括号标注的字母为快捷键（如 `[C]onfig` 表示按大写 `C` 进入设置页），区分大小写
- 支持类 Vim 按键导航：`h` / `j` / `k` / `l` 移动光标，`Enter` 确认，`q` 返回或退出
- `T` / `V` / `C` / `A` 直接切换到 Home / Version / Config / Account 页，`H` / `L` 前后翻页
- 界面文案目前为英文

### 数据目录

配置与账户数据保存在 `~/.tmcl/`：

| 文件 | 内容 |
|------|------|
| `tmcl.json` | 全局配置 |
| `accounts.json` | 账户列表（含明文访问令牌，请注意权限） |
| `authlib-injector.jar` | LittleSkin / 自定义验证服务的登录组件缓存 |

## 参与贡献

- 在 [Codeberg](https://codeberg.org/ninnu/tmcl) 上提交 Issue 报告 Bug 或功能请求
- Fork 仓库并提交 Pull Request

## 开源协议

本项目基于 **GPLv3** 发布，附以下附加条款（依据 GPLv3 第七条）：

- 您不得移除该程序所显示的版权声明（7(b)）

## 免责声明

我们支持正版游戏。
请遵守微软的 EULA 和其他关于 Minecraft 的相关规定。
Minecraft 的版权归 Mojang Studios 和微软所有。
软件开发者对因使用 TMCL 引发的任何版权问题概不负责。
TMCL 用户必须自行确保其游戏来源的合法性。
用户在使用 TMCL 时有义务确保自己拥有正版账户。
用户因使用 TMCL 产生的一切后果由用户自行承担。
任何涉及 TMCL 的法律纠纷和冲突均与开发者无关，TMCL 及开发者不承担任何责任。

## 致谢与联系

- 原始仓库：https://codeberg.org/ninnu/tmcl ——如果喜欢 TMCL，欢迎点个 Star

#### 贡献者

目前 TMCL 的唯一贡献者是 **ninnu**，一位自由软件爱好者。
项目启动时，作者还只是一名高中生，编程经验有限、空闲时间不多——请多包涵。
我们也欢迎你的加入。

<p align="center"><i>给我们买杯咖啡——这对我们意义重大</i></p>

#### 联系方式

- ninnu   &lt;ninnunanna@163.com&gt;
