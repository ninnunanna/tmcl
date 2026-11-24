# Account System — 功能规格

## 数据结构

```c
typedef struct {
  char username[32];       // 游戏内显示名称
  char uuid[64];           // Minecraft UUID (xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx)
  char type[16];           // offline / microsoft / littleskin / third_party
  char access_token[2048]; // OAuth2 / Yggdrasil access token（MC JWT 实测 1078 字节）
  char refresh_token[1024]; // Microsoft refresh token（实测 393 字节）
  char auth_server[256];   // 第三方 Yggdrasil API 根 URL (仅 third_party)
  char skin_path[256];     // PNG 皮肤文件路径 (仅 offline, 64x64)
  int selected;            // 当前选中账户
} AccountInfo;
```

## 存储

- 路径: `~/.tmcl/accounts.json`
- 格式: cJSON 数组

## Token 长度

Minecraft access token 是 JWT，实测 1078 字节；MS 的 access token（device code /
refresh 换来的，只在内存里流转）1865 字节，XBL token 1698 字节。

早先 `access_token[512]` 会把 JWT 截断成 511 字节，用这种 token 请求
`/minecraft/profile` 一律回 401（表现为「登录成功但联机进不去」）。现在统一 2048，
`ms_full_login` 里另加长度检查：存不下就报 `Minecraft token too long to store`，
不再静默截断。老的 `accounts.json` 里被截断的 token 会在启动时 `account_refresh_token()`
重新换取并覆写。

## UUID v3 生成 (离线账户)

- Namespace: DNS (`6ba7b810-9dad-11d1-80b4-00c04fd430c8`)
- Name: `OfflinePlayer:<username>`
- 算法: MD5 → UUID 格式化

## 账户类型

| 类型 | 登录方式 | Token 来源 |
|------|---------|-----------|
| offline | 仅用户名 | 无需 token |
| microsoft | OAuth2 device code | Xbox Live 链 |
| littleskin | 邮箱 + 密码 | Yggdrasil /authserver/authenticate |
| third_party | 邮箱 + 密码 | 自定义 Yggdrasil 服务器 |

## 登录流程

### Microsoft
1. POST device code → 显示 microsoft.com/link + 用户码
2. 用户在手机上授权
3. 轮询 token endpoint
4. MS token → Xbox Live → XSTS → Minecraft token
5. GET Minecraft profile → UUID + username

#### 状态码处理（`account_http_fetch`）

认证请求统一经 `src/account/account.c` 的 `account_http_fetch()`，它把 HTTP 状态码
透给各步判断（`status_out`，0 = DNS/连不上/超时这类网络层失败）：

- 超时：`--connect-timeout 10`、`--max-time 30`，避免认证界面永久卡住
- 重试：网络失败 / 429 / 5xx 最多 3 次（间隔 1s、2s）；401/403/404 不重试
- 401 一律视为 token 失效；404 在 profile 一步表示「账号还没建 Java 档案」，
  和网络故障分开报

| 步骤 | 失败状态 | 界面提示 |
|------|---------|---------|
| device code | 任意 | `Cannot request device code (<状态>).` |
| Xbox Live | 任意 | `Xbox Live login failed (<状态>).` |
| XSTS | 401 + `XErr` | 封禁 / 无 Xbox 账号 / 儿童账号三条专门提示（`XErr` 在 401 响应体里，必须先解析再判 Token） |
| XSTS | 其它 | `XSTS authorization failed (<状态>).` |
| login_with_xbox | 任意 | `Minecraft login failed (<状态>).` |
| entitlements/mcstore | 非 200 | `Cannot check game license (<状态>).`（不是「你没有 Java 版」） |
| entitlements/mcstore | 200 无条目 | `This Microsoft account does not own Minecraft Java Edition.` |
| profile | 404 | `This account owns Java Edition but has no Java profile yet.` + 提示先用官方启动器启动一次 Java 版建档 |
| profile | 401 | `Minecraft session expired (HTTP 401). Please log in again.` |
| profile | 其它 | `Cannot load Minecraft profile (<状态>).` |

`<状态>` 为 `network error` 或 `HTTP <code>`。

已知边界：Microsoft 账户若没有建过 Java 档案，`/minecraft/profile` 返回 404 而
entitlements 仍显示拥有 Java 版（`source: PURCHASE`）。官方启动器同样拿 404，
并记录 `Account has no java profile setup`——这属于账号状态，需要玩家先创建档案。

### LittleSkin
1. 用户输入邮箱 + 密码
2. POST /authserver/authenticate → access_token + profiles
3. 用户选择角色 → 存储 UUID + username + token

## 启动时使用

`begin_version()` 读取选中账户:
- `--username` → account.username
- `--uuid` → account.uuid
- `--accessToken` → account.access_token (offline 用 "0")
- `--userType` → microsoft 用 "msa"，其他用 "mojang"
