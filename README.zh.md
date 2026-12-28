<p align="center">
  <img src="tmcl.png" width="80" alt="TMCL logo" />
</p>
<h1 align="center">Terminal Minecraft Launcher</h1>

> *[English](README.md)*

## 介绍

Terminal Minecraft Launcher（TMCL）是一款轻量级、基于 TUI 的 Minecraft Java 版启动器，
使用 C 语言开发，主要面向 GNU/Linux 系统，以 GPLv3 许可证发布。

### 开发进度

#### 已实现

- **安装与启动**——原版、Fabric、Forge（1.13+ 新版与 1.7.10–1.12.2 旧版）与 NeoForge（1.20.2+）
- **账户**——微软正版登录（设备码授权）、离线账户、LittleSkin 与自定义 Yggdrasil 验证服务
- **模组**——从 CurseForge 或 Modrinth 搜索、安装， 模组管理；支持解析依赖和冲突
- **配置**——全局或按版本单独指定 Java 路径（自动检测或手动选择）、内存与 JVM 参数
- **版本维护**——`check & complete` 补全缺失文件、重命名、删除

#### 未实现

- **整合包**——不支持导入或安装 CurseForge / Modrinth 整合包
- **光影包与资源包**——不支持浏览、下载与管理
- **OptiFine**——不支持自动安装
- **Quilt**——安装器尚未支持（目前仅作为模组筛选项出现）
- **本地化**——界面文案目前只有英文
- **下载进度条**——安装与模组下载期间只输出文本日志，没有单行刷新的进度条
- **文件校验**——下载文件只检查存在性与 ZIP 魔数，未与预期的 SHA1 比对

## 安装

### 依赖

构建依赖：

- **GCC**（C 编译器）
- **ncursesw** ——TUI 库
- **cJSON** ——JSON 解析库
- **libcurl** ——HTTP 客户端库
- **pthread** ——多线程

运行时需要：

- **unzip** ——解压 Forge / NeoForge 安装包
- **Java** ——TMCL不需要，运行游戏所需，需自行安装；可在 Config 页手动指定

Debian / Ubuntu:

```bash
sudo apt install gcc libncurses-dev libcjson-dev libcurl4-openssl-dev unzip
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

### 微软登录常见错误

微软登录失败时，TMCL 会用整屏错误页显示可操作提示，以及微软返回的 `error` 和
`error_description`。常见情况：

- `expired_token` / `bad_verification_code`：设备码过期或输入有误，请在 Account
  页重新开始登录。
- `authorization_declined`：授权请求被拒绝，请重新开始并批准授权。
- `invalid_grant`：授权已失效，请重新开始登录。
- 网络错误：检查网络连接后重试。

这些错误只表示本次登录需要重新开始，并不要求修改账户安全设置（例如开启两步验证）。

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

目前 TMCL 的唯一贡献者是 ninnu，一位自由软件爱好者。
项目启动时，作者还只是一名高中生，编程经验有限、空闲时间不多——请多包涵。
我们也欢迎你的加入。

<p align="center"><i>给我们买杯咖啡——这对我们意义重大</i></p>

#### 联系方式

- ninnu   &lt;ninnunanna@163.com&gt;
