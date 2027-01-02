# Account System — 功能规格

> 状态：**已实施**（2026-11-28 随 docs 目录拆分补记）。

## 数据结构

```c
typedef struct {
  char username[64];       // 游戏内显示名称（UTF-8，最多 16 个字符）
  char uuid[64];           // Minecraft UUID (xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx)
  char type[16];           // offline / microsoft / littleskin / third_party
  char access_token[2048]; // OAuth2 / Yggdrasil access token（MC JWT 实测 1078 字节）
  char refresh_token[1024]; // Microsoft refresh token（实测 393 字节）
  char client_token[64];   // Yggdrasil clientToken（登录时生成并落盘，refresh 必须原样回传）
  char auth_server[256];   // 第三方 Yggdrasil API 根 URL (仅 littleskin / third_party)
  char skin_path[256];     // PNG 皮肤文件路径 (仅 offline, 64x64)
  int selected;            // 当前选中账户
} AccountInfo;
```

## 存储

- 路径: `~/.tmcl/accounts.json`
- 格式: cJSON 数组

## 离线皮肤

仅 `offline` 账户使用，通过 Account 页的皮肤弹窗（`s`）设置 `skin_path`：

- 留空回车清空 `skin_path`；Esc / Ctrl-C 取消并保持当前值
- 非空路径须为存在、可读的普通文件，且是 64x64 的 PNG（校验 PNG 签名与 IHDR）；
  校验失败时显示错误并留在弹窗重新输入，不修改当前路径
- 启动时仅当 `skin_path` 非空才注入 `-Dcustomskinloader.skinPath=<路径>`

## Token 长度

Minecraft access token 是 JWT，实测 1078 字节；MS 的 access token（device code /
refresh 换来的，只在内存里流转）1865 字节，XBL token 1698 字节。

早先 `access_token[512]` 会把 JWT 截断成 511 字节，用这种 token 请求
`/minecraft/profile` 一律回 401（表现为「登录成功但联机进不去」）。现在统一 2048，
`ms_full_login` 里另加长度检查：存不下就报 `Minecraft token too long to store`，
不再静默截断。老的 `accounts.json` 里被截断的 token 会在启动时 `account_refresh_token()`
重新换取并覆写（Microsoft 走 refresh_token 链；Yggdrasil 的截断 token 已被服务端判为
无效，只能重新登录）。

## Yggdrasil clientToken

`clientToken` 是客户端自己生成的不透明字符串（UUID v4 形式，`gen_client_token()`
从 `/dev/urandom` 取）。Yggdrasil 规定 `/authserver/refresh` 必须带上
authenticate 时用的那个 clientToken，所以：

- `ygg_login()` 生成 clientToken 并放进 authenticate 请求体，服务端回传的
  `clientToken` 优先（可能被轮换），落盘到 `accounts.json` 的 `client_token`
- `ygg_refresh_token()` 只用落盘的 clientToken 拼 refresh 请求体

早先的实现完全没有记录 clientToken，refresh 时把 **profile UUID** 当 clientToken
发出去，服务端一律 403 `ForbiddenOperationException`——token 过期后刷新必然失败，
只能重新登录。现在没有 `client_token` 字段的老账户会明确返回「需要重新登录」，
不再静默带失效 token 启动。

### 角色绑定（LittleSkin / Yggdrasil Connect）

authenticate 返回的令牌不一定绑定了角色。LittleSkin 现在签发的是 Yggdrasil Connect
令牌（JWT，`iss` 为 `Yggdrasil Connect`），`selectedProfile` 可能为 `null`：

- 未绑定角色的令牌 `validate` 返回 403，看起来和「令牌失效」一模一样
- `refresh` 不带 `selectedProfile` → 400 `IllegalArgumentException`
  「访问令牌未绑定角色，请在刷新时指定角色」
- 指定角色时 LittleSkin 要求 `selectedProfile` 是对象 `{"id","name"}`，
  经典 Yggdrasil 则接受字符串 id

所以 `ygg_login()` 选好角色后会补一次 refresh 把令牌绑到该角色；
`ygg_refresh_token()` 依次尝试三种形式：不带 `selectedProfile` → 对象 → 字符串 id。
401/403（令牌本身被拒）与网络失败不再换形式，直接收工。

若令牌已经被服务端绑到别的角色、又改绑不了，登录会改用服务端那个角色，避免
`accounts.json` 里的 uuid 和令牌对不上（sessionserver 会因此拒绝联机）。

### Token 刷新（启动前）

`begin_version()` → `account_refresh_token()`，返回值：

| 返回值 | 含义 | `begin_version` 行为 |
|--------|------|---------------------|
| 1 | 无需刷新 / 刷新成功 | 正常启动，刷新结果写回 `accounts.json` |
| 0 | 服务端明确拒绝，token 已失效 | 打印 `Account: could not refresh token for <名字>; re-login in the Account page if multiplayer auth fails.` 后继续启动（离线模式仍可进游戏） |

网络层失败（状态码 0，DNS/超时/连不上）不判失效，返回 1 且不打印警告，避免误报。
Yggdrasil 刷新成功后把新的 `access_token` 与 `client_token` 都写回 `accounts.json`
（旧实现只改内存，下次启动还得再刷一次）。

## UUID v3 生成 (离线账户)

- Namespace: DNS (`6ba7b810-9dad-11d1-80b4-00c04fd430c8`)
- Name: `OfflinePlayer:<username>`
- 算法: MD5 → UUID 格式化

## 离线用户名规则

- 长度：最多 16 个字符（不是字节）；`username[64]` 够放 16 个 3 字节汉字
- 字符集：ASCII 只允许 `[A-Za-z0-9_-]`，其余必须是合法 UTF-8（中文等可显示字符）。
  拒绝超长编码、UTF-16 代理区、C1 控制符等非法序列
- 不含 `'` 和 `\`：`offline_uuid()` 用 `popen("echo -n 'OfflinePlayer:%s' | md5sum")`
  拼命令，白名单保证不会破坏引号
- 需要 UTF-8 locale：JVM 按 locale 解码 argv，非 UTF-8 环境下中文名到游戏里会变成
  乱码、离线 UUID 与服务器算出的对不上，因此直接拒绝并提示 `LANG=zh_CN.UTF-8`
- 输入不用 `getnstr`：它按字节截断，会在半个 UTF-8 字符上切断、退格也只能删一个字节；
  `read_username()` 用 `getch()` 逐字节收，退格删整个字符，只显示完整的字符
- 失败一定有提示（太长 / 非法字符 / 非法 UTF-8 / locale 非 UTF-8），不再静默返回
- 离线账户之间按 `username` 查重，不允许同名

## 重复账户检查

- 同一 `type` 且同一 `uuid` 的账户只允许存在一个；`third_party` 还要 `auth_server`
  相同（不同 Yggdrasil 服务器可各自拥有角色）
- Microsoft 重复登录同一档案、LittleSkin 重复登录同一角色、自定义 Yggdrasil
  重复登录同一服务器的同一角色都会提示 `Account '<name>' already exists!` 并拒绝添加
- 不同类型允许同名，例如已有 `microsoft Test` 时仍可添加离线 `Test`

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

端点与 scope 必须配套（对齐 MinecraftAuth 的官方 Java 版流程）：

- device code：`https://login.live.com/oauth20_connect.srf`
- token（设备码轮询与 refresh）：`https://login.live.com/oauth20_token.srf`
- `client_id`：`00000000402b5328`（Minecraft Java 版 title id）
- `scope`：`service::user.auth.xboxlive.com::MBI_SSL`
- 设备码请求带 `response_type=device_code`；轮询 token 用
  `grant_type=device_code`；refresh 用 `grant_type=refresh_token` 并带同一个 scope。
- 不能再把 `login.microsoftonline.com/consumers/oauth2/v2.0/*` 与 title id 组合：
  v2 端点要求 Azure 应用 id，否则返回 `unauthorized_client`（AADSTS700016）。

轮询规则：每秒读一次键盘（`q` 取消），按服务端返回的 `interval` 发请求；`slow_down`
时 interval 加 5 秒继续；`authorization_pending` 继续等待；到期显示
`Authorization timed out.`。`expired_token` / `authorization_declined`（或
`access_denied`）/ `bad_verification_code` / `invalid_grant` 给出对应可操作提示，
其它错误显示 `Authorization failed: <error>.`。

登录失败统一进入**整屏错误页**：清屏后在屏幕上方显示提示、可选的 `Error: <error>`
和折行后的 `error_description`，底部是 `Press any key to return...`。不再在设备码
界面的最后两行挤压错误文本。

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
2. 生成 clientToken → POST /authserver/authenticate → access_token + clientToken + profiles
3. 用户选择角色（多个角色时弹出选择器）
4. 令牌没有绑定角色时补一次 refresh（`selectedProfile` 对象），把角色绑上去
5. 存储 UUID + username + token + clientToken

请求体用 cJSON 构造，密码里的 `"`、`\` 等字符会被正确转义（手写 JSON 会在这种
密码上直接拼出坏请求）。

## 启动时使用

`begin_version()` 读取选中账户:
- `--username` → account.username
- `--uuid` → account.uuid
- `--accessToken` → account.access_token (offline 用 "0")
- `--userType` → microsoft 用 "msa"，其他用 "mojang"

### authlib-injector

`littleskin` / `third_party` 账户启动前确保 `~/.tmcl/authlib-injector.jar` 可用：

- 已有缓存须通过 ZIP 校验（PK 头 + 中央目录结束标记），无效时删除重下
- 缺失时直连 `https://authlib-injector.yushi.moe/artifact/latest.json` 获取
  `download_url` 并下载，连接超时 15s、总超时 60s，HTTP 错误状态视为失败
- 下载后再次校验 JAR；元数据获取/解析、缺少 `download_url`、下载或校验失败时
  打印具体 `ERROR: <原因>` 与 `ERROR: Launch failed: <版本>`，等待回车返回，
  不启动 Java
- 成功后于 `-cp` 之前注入 `-javaagent:<jar>=<auth_server>` 与
  `-Dauthlibinjector.side=client`；`auth_server` 为空或旧 LittleSkin 地址
  含 `/authserver` 时回退 `https://littleskin.cn/api/yggdrasil`
- authlib-injector 始终直连官方，不走 BMCLAPI 镜像
