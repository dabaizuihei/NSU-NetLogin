# NSU-NetLogin · 成都东软学院校园网自动登录工具

针对成都东软学院 WebCC 校园网（认证接口 `http://2.2.2.2/Auth.ashx`）的跨平台自动登录工具。提供原生图形界面和命令行工具（CLI）两种使用方式，支持多账号保存与切换、套餐自动获取、校园网环境检测、掉线自动重连、满员设备踢下线与电话验证等待。

## 免责声明

- 本项目为非官方校园网登录工具，仅适配学校认证接口 `http://2.2.2.2/Auth.ashx`，不绕过校园网计费、验证码或运营商策略。使用者需遵守学校校园网相关规定，因使用本工具产生的一切后果由使用者自行承担。
- 本工具目前处于测试阶段，欢迎提交 Issue 反馈问题。
- 真实账号上下线、电话验证与插拔切换受现场网络环境影响，建议同时保留校园网官方网页认证方式作为备份。

<br />

## 安装与启动

从 [Releases](https://github.com/dabaizuihei/NSU-NetLogin/releases) 获取对应平台的安装包，按平台安装并启动：

- **Windows**：x64 设备运行 `NSU-NetLogin-v2.0.0-windows-x64-setup.exe`，ARM64 设备运行 `NSU-NetLogin-v2.0.0-windows-arm64-setup.exe`（按当前用户安装，无需管理员权限），开始菜单和桌面会创建快捷方式；程序目录同时包含图形界面程序 `NSU-NetLogin.exe` 和命令行工具 `nsu.exe`。
- **macOS**：打开 DMG，将 `NSU-NetLogin.app` 拖入「应用程序」。未使用开发者证书签名，首次打开如被系统拦截，请在「系统设置 → 隐私与安全性」中允许，或执行：
  ```bash
  xattr -dr com.apple.quarantine /Applications/NSU-NetLogin.app
  ```
- **Linux**：赋予执行权限后直接运行图形界面：
  ```bash
  chmod +x NSU-NetLogin-v2.0.0-linux-x86_64.AppImage
  ./NSU-NetLogin-v2.0.0-linux-x86_64.AppImage
  # ARM64 设备改用 NSU-NetLogin-v2.0.0-linux-arm64.AppImage
  ```
  AppImage 内的命令行通过 `cli` 子命令调用，例如 `./NSU-NetLogin-v2.0.0-linux-x86_64.AppImage cli self-test`。

<br />

## CLI

CLI 与图形界面共用同一套纯 C 核心库、加密存储和数据目录（默认存档 `config.native` + 多账号槽位 `acct_<id>.native` / `accounts_index.ini`），并遵循相同的校园网环境门控：操作前会探测 `2.2.2.2` 是否为 WebCC 登录页，非校园网环境下 `login` / `logout` / `status` / `check` 直接提示「非校园网环境」退出，不会长时间挂起等待。

Windows 安装目录、macOS 构建产物或 Linux AppImage 的 `cli` 子命令均提供同一套命令：

```text
用法：nsu <命令> [选项]

  login   [--profile <槽位或序号>] [--package <完整套餐名>] [--kick|--no-kick] [--wait-phone]
                            上线（重新校验密码并连接，非校园网环境直接拒绝）
  logout  [--profile <槽位或序号>]  下线当前会话
  status  [--profile <槽位或序号>]  查询在线状态、姓名与套餐（无需本地账号配置）
  check                       检查是否处于校园网并测试认证接口
  plans   [--profile <槽位或序号>]  登录后列出该账号可用套餐
  adapters                    列出物理网卡与 IPv4/MAC（仅诊断用）

  config list                 列出全部已存账号配置与当前激活项（[*] 为当前项）
  config show [--profile <槽位>]  显示当前或指定账号配置（不显示密码）
  config set --account <账号> --password <密码> [--package <完整套餐名>]
             [--provider 移动|联通|电信] [--slot <槽位ID>]
  config use <槽位ID或序号>      切换激活账号（同步给图形界面）
  autostart status|install|uninstall

  self-test                   运行离线自检（不访问网络与真实配置）
  --version, -V               显示版本
  --help, -h                  显示帮助
```

常用示例：

```bash
# 查询状态：无需先配置账号，直接输出状态、姓名与当前套餐
nsu status

# 保存多个账号（--provider 可省略，不再默认「移动」；同账号不同套餐也会存为独立配置）
nsu config set --account 2023123456 --password 'your-password' --package '学生-电信-200M'
nsu config set --account 2023654321 --password 'other-password'
nsu config list
nsu config use 1

# 查看套餐并指定上线套餐（账号仅 1 个套餐且未指定 package 时会自动选择）
nsu plans
nsu config set --account 2023123456 --package '学生-电信-200M'
nsu login

# 用指定账号临时上线而不改变全局激活配置；设备满员时按 GUI 设置踢下线（可用 --kick/--no-kick 覆盖）
nsu login --profile 2 --wait-phone
nsu logout
```

> 说明：
>
> - `login` 与界面点击「上线 / 重新上线」一致：每次发起全新 `Login` 重新校验密码（不拿缓存的在线状态冒充成功），已在线时会先下线再重新上线；`logout` 只发送 `CloseNet` 下线请求，不做 MAC 匹配。
> - 套餐匹配优先级：`--package` / 已保存的 `package`（完整名称精确匹配） > `provider` 关键字唯一匹配；`package` 留空且账号仅有 1 个套餐时自动选中，存在多个套餐时列出清单并提示指定。
> - 设备满员踢下线默认读取 `ui_prefs.ini` 的 `kick_on_full`（与界面「设备满员时踢下线」开关一致）。
> - 遇到电话验证时默认快速提示退出；加 `--wait-phone` 后每 8 秒串行重试上线请求（最长 10 分钟），期间不并发发送状态查询请求。
> - `config use` 同时更新默认存档 `config.native` 与槽位索引 `active`，下次启动图形界面即为该账号；`login --profile` 仅为单次指定，不改激活项。
> - `autostart install/uninstall` 注册的是「当前这个可执行文件」。三端图形界面里的「开机启动」开关会正确注册桌面程序，日常使用推荐通过界面开关操作。
> - CLI 与图形界面的认证请求都使用原生 TCP socket 直连 `2.2.2.2:80`，**不读取** `HTTP_PROXY`、`HTTPS_PROXY`、`ALL_PROXY` 等环境变量，也不调用系统代理设置。

<br />

## 功能特性

- **校园网环境门控**：自动探测 `2.2.2.2` 是否返回 WebCC 登录页；非校园网环境下界面只显示「非校园网环境」并禁用上线/下线，自动重连与后台登录也不执行。
- **直接上下线请求（不做 MAC 匹配）**：校园网侧按路由/NAT 出口识别会话，程序只做上下线与重登请求，不再比对网卡 MAC，适配路由器接入场景。
- **套餐自动获取与多账号多套餐**：登录成功或点击「登录」后自动扫描账号下全部套餐并选择，支持同一账号的多个套餐保存为不同配置并下拉切换；CLI 提供 `plans` 与 `config list/use`。
- **账号密码加密存储**：配置写入本机用户目录并加密保存，日志不记录账号、密码或电话验证号码。
- **开机自启**：Windows 使用任务计划程序（登录 + 解锁触发），macOS 使用 LaunchAgent，Linux 使用 XDG autostart；通过开关一键启停，注册前校验配置，失败时给出具体阶段。
- **全新原生卡片界面**：支持深色模式跟随系统/浅色/深色切换，支持中文/英文跟随系统或手动切换；账号配置内嵌主页，自绘开关与分段选择控件，所有提示均内嵌界面展示（无 Toast 弹窗），记住窗口位置；支持托盘常驻、关闭到托盘、静默启动、自动上线、可自定义间隔的掉线自动登录（默认 30 秒）、电话验证 8 秒间隔自动重试与窗口状态实时展示。
- **全程防代理直连**：认证请求使用原生 TCP socket 直连 `2.2.2.2:80`，并在 Windows 绑定 `IP_UNICAST_IF`、macOS 绑定 `IP_BOUND_IF`、Linux 绑定源地址与接口，避免系统代理或 Clash TUN 虚拟网卡劫持；界面打开验证网页时优先以 `--no-proxy-server` 独立浏览器配置启动 Chrome/Edge，绕过系统代理。
- **轻量打包**：wxWidgets 静态链接且仅启用 `wx::core` / `wx::base`，关闭 WebView、HTML、媒体等模块；CLI `nsu` 不依赖任何图形库。

<br />

## 配置说明

| 配置项         | 说明             | 默认值 / 备注                                  |
| ----------- | -------------- | ----------------------------------------- |
| `account`   | 校园网账号（学号或上网账号） | 必填                                        |
| `password`  | 校园网密码          | 首次或换账号必填；同账号留空保留原密码                       |
| `provider`  | 运营商过滤关键字（可选）   | 默认留空，不再硬编码「移动」；仅在无完整套餐名时用于筛选              |
| `package`   | 完整套餐名          | 推荐由登录后套餐列表选择；留空时自动选择唯一套餐                  |
| `NSU_THEME` | 环境变量，预设界面外观模式  | 可选 `light`（浅色）、`dark`（深色）、`auto`（跟随系统，默认） |

各平台数据与自启动位置如下：

| 平台      | 配置与日志目录                                               | 配置加密                                  | 开机自启位置                                            |
| ------- | ----------------------------------------------------- | ------------------------------------- | ------------------------------------------------- |
| Windows | `%LOCALAPPDATA%\CampusNetworkLogin`                   | Windows DPAPI（当前用户）                   | 任务计划程序 `NSU-net-autologin-<SID>`                  |
| macOS   | `~/Library/Application Support/CampusNetworkLogin`    | `NSUC2` 封装：本机密钥派生 + ChaCha20-Poly1305 | `~/Library/LaunchAgents/com.nsu.netlogin.plist`   |
| Linux   | `${XDG_DATA_HOME:-~/.local/share}/CampusNetworkLogin` | `NSUC2` 封装：本机密钥派生 + ChaCha20-Poly1305 | `$XDG_CONFIG_HOME/autostart/nsu-netlogin.desktop` |

- 当前激活账号写入 `config.native`；多账号槽位文件为 `acct_<槽位ID>.native`，索引与缓存姓名存于 `accounts_index.ini`，GUI 与 CLI 共享。
- 界面偏好保存在 `ui_prefs.ini`（开机启动、静默启动、自动上线、满员踢下线、掉线自动登录与检测秒数、外观、语言、窗口位置等，修改后立即持久化）。
- 日志文件 `CampusLogin.log` 超过 1 MB 自动轮转，仅记录固定提示，不记录密码。
- 测试或便携运行可设置环境变量 `NSU_DATA_DIR` 覆盖数据目录（离线自检使用隔离的临时目录）。
- 图形界面使用本地回环 TCP 端口（`127.0.0.1`）实现单实例唤醒，该回环通信不经过外网也不经过代理；命令行不占用单实例端口。

<br />

## 常见问题

| 现象                                           | 原因与处理                                                                                                                                                                                                                                                                                                                                                   |
| -------------------------------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| 开启了 Clash 代理后无法正常访问 `2.2.2.2`                | **程序自身的登录、下线与状态查询请求不会走任何代理**（裸 TCP socket 直连 `2.2.2.2:80` 并绑定物理网卡 IP/接口，不读 `HTTP_PROXY` 等变量）。此前浏览器打不开 `2.2.2.2` 是因为系统浏览器本身受 Clash 系统代理影响；现在点击「直连验证网页」会自动以 `--no-proxy-server` 和独立配置目录启动 Chrome/Edge 绕过系统代理。若机器上只有其他浏览器，或 Clash **TUN（增强）模式**仍在 IP 层劫持 `2.2.2.2` 的路由，请在 Clash 规则顶部添加直连规则 `IP-CIDR,2.2.2.2/32,DIRECT,no-resolve`（或在系统代理绕过列表加入 `2.2.2.2`）。 |
| 提示需要电话验证                                     | 运营商/学校侧要求二次验证。点击「打开 WebCC」按网页提示完成拨号或验证码验证，建议勾选「设为常用设备」。验证期间客户端会自动以 8 秒间隔温和重试上线（最长 10 分钟），期间不并发发送状态刷新请求；CLI 对应参数为 `nsu login --wait-phone`。                                                                                                                                                                                                              |
| 提示存在多个可匹配套餐                                  | 当前账号下有多个套餐。界面中先点「登录」拉取套餐列表，再从下拉框选中目标套餐后点「保存」；CLI 中用 `nsu plans` 查看完整套餐名后用 `--package` 指定。                                                                                                                                                                                                                                                               |
| 上线/下线按钮呈灰色无法点击                               | 非校园网环境下上线/下线会被禁用并只显示「非校园网环境」；此外未配置账号、正在执行网络请求或等待电话验证时按钮也会暂时不可用。「刷新」按钮始终可点击。                                                                                                                                                                                                                                                                             |
| Windows SmartScreen / 杀毒软件提示，或 macOS 提示未知开发者 | 安装包未购买商业代码签名证书，属预期提示。Windows 可点「仍要运行」；macOS 按上文「安装与启动」处理隔离属性。                                                                                                                                                                                                                                                                                           |
| 状态查询失败后不再自动刷新                                | 为避免频繁触发接口，状态查询失败后自动查询会暂停一段时间。点击「刷新」按钮或插拔网卡可立即重新查询。                                                                                                                                                                                                                                                                                                      |

<br />

## 持续集成与发布

- `.github/workflows/release.yml`：推送 `main` 分支或手动触发 `workflow_dispatch` 时，在 Windows（x64 / ARM64）、macOS（通用包）与 Linux（x86_64 / ARM64）五个目标上构建并运行 CTest，生成安装包与 `SHA256SUMS.txt`，并发布/更新 GitHub Release `v2.0.0`。

<br />

## 项目结构

```text
src/core/        纯 C 核心库：配置、加密、协议、JSON、直连传输、网卡、自启、单实例、离线测试
src/cli/nsu.c    纯 C 命令行工具（CLI）
src/ui/          wxWidgets 3.2 原生 GUI（卡片式主窗口、自定义控件、关于窗口、托盘、多语言）
packaging/       macOS DMG、Linux AppImage、Windows NSIS 安装脚本与图标资源
CMakeLists.txt   跨平台构建与 CTest 测试定义
```

<br />

## 注意事项

1. **协议适配范围**：仅适配 `2.2.2.2/Auth.ashx` 的登录协议；学校调整认证接口后可能需要更新。
2. **结果以现场网络为准**：离线自检已覆盖协议模拟、DES 向量、配置加解密与损坏拒绝、JSON/JSONP 解析、网卡匹配等；真实上下线、电话验证、插拔切换与重启自启仍需在校园网现场环境中确认，最终结果以校园网认证系统显示为准。
3. **保持网络环境**：需要保持电脑不睡眠以维持后台检测与自动重连；切换网络环境后程序会自动重新识别网卡。
4. **账号凭证安全**：校园网密码请妥善保管，本项目始终以加密形式将密码写入 `config.native`，但也请勿将个人配置文件或日志分享给他人。测试时建议用环境变量 `NSU_DATA_DIR` 指向独立目录，避免覆盖日常配置。
