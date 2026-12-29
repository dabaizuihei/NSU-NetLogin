# NSU-NetLogin · 成都东软学院校园网自动登录工具

针对成都东软学院 WebCC 校园网（认证接口 `http://2.2.2.2/Auth.ashx`）的跨平台自动登录工具。支持 **Windows / macOS / Linux**，提供原生图形界面和命令行工具 `nsu` 两种使用方式，能自动识别网线 / Wi-Fi、完成上下线、双网卡切换、运营商套餐匹配、开机自启与电话验证提醒。

原版 Windows 实现由 **L1Xu4n** 编写（[L1Xu4n/NSU-net-autologin](https://github.com/L1Xu4n/NSU-net-autologin)），本仓库（[dabaizuihei/NSU-NetLogin](https://github.com/dabaizuihei/NSU-NetLogin)）是在保留全部原版功能与作者署名的基础上进行的跨平台重构，当前版本 **v2.0.0**。

纯 C 核心库 + **wxWidgets 3.2** 原生图形界面（仅静态链接 `wx::core` / `wx::base`），命令行 `nsu` **零图形库依赖**；登录请求**不走任何代理**，直接绑定物理网卡访问校园网。

<br />

## 免责声明

- 本项目为非官方校园网登录工具，仅适配学校认证接口 `http://2.2.2.2/Auth.ashx`，不绕过校园网计费、验证码或运营商策略。使用者需遵守学校校园网相关规定，因使用本工具产生的一切后果由使用者自行承担。
- 本工具目前处于测试阶段，欢迎提交 Issue 反馈问题。
- 真实账号上下线、电话验证与插拔切换受现场网络环境影响，建议同时保留校园网官方网页认证方式作为备份。

<br />

## 快速开始

### 1. 连接校园网络

连接校园网 Wi-Fi `NSU-SDN` 或插入校园网网线。程序会自动识别物理网卡（网线 / Wi-Fi）并显示连接状态、IPv4 地址和 MAC 地址。

### 2. 首次配置账号

账号配置直接放在主界面内的「账号配置」卡片中，**不需要打开弹窗**：

1. 填写「校园网账号」和「登录密码」，选择「运营商」（移动 / 联通 / 电信）。
2. 「套餐」可填写完整套餐名（例如 `学生-移动-200M`）；留空时程序会自动选择唯一匹配的校园网套餐。
3. 点击右侧「保存账号配置」。密码加密保存在本机用户目录，日志不会记录账号和密码；顶部状态区会显示当前使用的账号、运营商与套餐。

> 注意：
>
> - 已有配置且不更换账号时，密码输入框留空表示**保留原密码**；更换账号时必须填写新密码。
> - 已保存密码不会明文回填到输入框，保存成功后密码框会自动清空并提示「密码已保存，不修改可留空」。
> - 若提示无法确认套餐或套餐匹配失败，请在「套餐」中填写校园网页面显示的完整套餐名称。

### 3. 上线与日常使用

1. 在「认证网卡」卡片中点击选择要用的网卡（网线 / Wi-Fi），点击主按钮「上线」。未配置账号或网卡未连接时，上线、下线与刷新按钮会自动禁用。
2. 点击「下线」只下线当前所选网卡的本机会话，并**暂停本次运行期间的自动重连**，直到再次点击「上线」恢复。
3. 上线前会自动等待 Wi-Fi 或网线就绪（最多约 3 分钟）；程序每约 2 秒检测网卡插拔，插网线或切到校园网 Wi-Fi 时会自动切换登录并只下线与本机 IP/MAC 精确匹配的旧会话。
4. 「校园网」状态行显示当前会话状态，约每 20 秒自动查询一次；点击「刷新」可手动查询。出现电话验证时会弹出专用提示并保留「直连验证网页」入口，按网页指引完成拨号或验证码验证即可；建议在校园网网页中将本机设为常用设备以减少后续验证。
5. 在「通用设置」中通过**开关（Switch）**开启或关闭「开机自动启动」：开启时注册开机自启动；关闭时会询问是否同时删除已保存的账号配置（默认仅卸载自启动、保留配置）。自启动注册前会校验配置，失败时显示具体阶段原因。
6. 界面外观支持「跟随系统 / 浅色 / 深色」三档切换。选择「跟随系统」时，系统外观切换深浅色后程序会在约 2 秒内自动跟随调整（Windows 10/11 下窗口标题栏也会同步）。
7. 关闭主窗口会留在系统托盘继续后台检测，右键托盘菜单可选择「打开主窗口」或「退出」，双击托盘图标也可打开主窗口；重复启动程序会自动唤起已运行的主窗口（单实例）。

> 注意：命令行接口检查与状态查询不会修改网卡设置，也不会更改系统路由或 MAC。图形界面里的「开机自动启动」开关注册的是桌面主程序本身。

<br />

## 安装与启动

从 [Releases](https://github.com/dabaizuihei/NSU-NetLogin/releases) 获取对应平台的安装包：

| 平台 | 安装包文件名 |
| --- | --- |
| Windows x64 | `NSU-NetLogin-v2.0.0-windows-x64-setup.exe` |
| macOS（universal，Apple Silicon + Intel） | `NSU-NetLogin-v2.0.0-macos-universal.dmg` |
| Linux x86_64 | `NSU-NetLogin-v2.0.0-linux-x86_64.AppImage` |

同一 Release 附带的 `SHA256SUMS.txt` 可用于校验文件完整性：

```bash
sha256sum -c SHA256SUMS.txt        # Linux
shasum -a 256 -c SHA256SUMS.txt    # macOS
certutil -hashfile <文件名> SHA256 # Windows
```

按平台安装并启动：

- **Windows**：运行 `NSU-NetLogin-v2.0.0-windows-x64-setup.exe`（按当前用户安装，无需管理员权限），开始菜单和桌面会创建快捷方式；程序目录同时包含图形界面程序 `NSU-NetLogin.exe` 和命令行工具 `nsu.exe`。
- **macOS**：打开 DMG，将 `NSU-NetLogin.app` 拖入「应用程序」。未使用开发者证书签名，首次打开如被系统拦截，请在「系统设置 → 隐私与安全性」中允许，或执行：
  ```bash
  xattr -dr com.apple.quarantine /Applications/NSU-NetLogin.app
  ```
- **Linux**：赋予执行权限后直接运行图形界面：
  ```bash
  chmod +x NSU-NetLogin-v2.0.0-linux-x86_64.AppImage
  ./NSU-NetLogin-v2.0.0-linux-x86_64.AppImage
  ```
  AppImage 内的命令行通过 `cli` 子命令调用，例如 `./NSU-NetLogin-v2.0.0-linux-x86_64.AppImage cli self-test`。

<br />

## 命令行工具 `nsu`

Windows 安装目录、macOS 构建产物或 Linux AppImage 的 `cli` 子命令均提供同一套命令：

```text
用法：nsu <命令> [选项]

  login   [--wired|--wifi]    上线（默认优先网线，双网卡可指定）
  logout  [--wired|--wifi]    下线所选网卡的本机会话
  status  [--wired|--wifi]    查询校园网会话状态（不改变连接）
  check                       只读检查校园网接口
  adapters                    列出物理网卡与 IPv4/MAC

  config show                 显示当前账号配置（不显示密码）
  config set --account <账号> --password <密码> [--provider 移动|联通|电信]
             [--package <完整套餐名>]
  autostart status|install|uninstall
  self-test                   运行离线自检（不访问网络与真实配置）
  --version, -V               显示版本
  --help, -h                  显示帮助
```

常用示例：

```bash
nsu adapters
nsu config set --account 2023123456 --password 'your-password' --provider 移动 --package 学生-移动-200M
nsu config show
nsu login --wired
nsu status
nsu logout --wired
nsu self-test
```

> 注意：
>
> - `autostart install/uninstall` 注册的是「当前这个可执行文件」。三端图形界面里的「开机自动启动」开关会正确注册桌面程序，日常使用推荐通过界面开关操作；命令行适合查询状态与脚本化调用。
> - `nsu` 与图形界面的校园网认证请求都使用原生 TCP socket 直连固定地址 `2.2.2.2:80`，**不读取** `HTTP_PROXY`、`HTTPS_PROXY`、`ALL_PROXY` 等环境变量，也不调用系统代理设置。

<br />

## 功能特性

- **三端一致的上网流程**：上线、下线、只读状态查询、接口检查；上线前等待 Wi-Fi 或网线就绪（最多约 3 分钟）。
- **网卡识别与双网卡切换**：自动区分网线 / Wi-Fi，显示连接状态、IPv4、MAC；双连接时可主动选择网卡（自动启动时若双网卡均可用会弹出选择提示，10 秒未选择默认使用网线），切换前只下线与本机 IP/MAC 精确匹配的旧会话。
- **运营商与套餐**：支持移动 / 联通 / 电信，可填写完整套餐名（如 `学生-移动-200M`），留空时自动选择唯一匹配项。
- **账号密码加密存储**：配置写入本机用户目录并加密保存，日志不记录账号、密码或电话验证号码。
- **开机自启**：Windows 使用任务计划程序（登录 + 解锁触发），macOS 使用 LaunchAgent，Linux 使用 XDG autostart；通过开关一键启停，注册前校验配置，失败时给出具体阶段。
- **全新原生卡片界面**：支持深色模式与跟随系统自动切换，账号配置内嵌主页，自绘开关与分段选择控件，系统字体、DPI 自适应；保留托盘常驻、关闭到托盘、单实例唤起、后台线程执行耗时操作、右下角不抢焦点状态提示与电话验证指引。
- **全程防代理直连**：认证请求使用原生 TCP socket 直连 `2.2.2.2:80`，并在 Windows 绑定 `IP_UNICAST_IF`、macOS 绑定 `IP_BOUND_IF`、Linux 绑定源地址与接口，避免系统代理或 Clash TUN 虚拟网卡劫持；界面打开验证网页时优先以 `--no-proxy-server` 独立浏览器配置启动 Chrome/Edge，绕过系统代理。
- **轻量打包与原版署名**：wxWidgets 静态链接且仅启用 `wx::core` / `wx::base`，关闭 WebView、HTML、媒体等模块；`nsu` 不依赖任何图形库；界面与 CLI 均保留原版作者 L1Xu4n 与原仓库署名。

<br />

## 配置说明

| 配置项 | 说明 | 默认值 / 备注 |
| --- | --- | --- |
| `account` | 校园网账号（学号或上网账号） | 必填 |
| `password` | 校园网密码 | 首次或换账号必填；同账号留空保留原密码 |
| `provider` | 运营商 | `移动` / `联通` / `电信` |
| `package` | 完整套餐名 | 留空时自动选择唯一匹配套餐 |
| `NSU_THEME` | 环境变量，预设界面外观模式 | 可选 `light`（浅色）、`dark`（深色）、`auto`（跟随系统，默认） |

各平台数据与自启动位置如下：

| 平台 | 配置与日志目录 | 配置加密 | 开机自启位置 |
| --- | --- | --- | --- |
| Windows | `%LOCALAPPDATA%\CampusNetworkLogin` | Windows DPAPI（当前用户） | 任务计划程序 `NSU-net-autologin-<SID>` |
| macOS | `~/Library/Application Support/CampusNetworkLogin` | `NSUC2` 封装：本机密钥派生 + ChaCha20-Poly1305 | `~/Library/LaunchAgents/com.nsu.netlogin.plist` |
| Linux | `${XDG_DATA_HOME:-~/.local/share}/CampusNetworkLogin` | `NSUC2` 封装：本机密钥派生 + ChaCha20-Poly1305 | `$XDG_CONFIG_HOME/autostart/nsu-netlogin.desktop` |

- 配置文件名为 `config.native`；日志文件 `CampusLogin.log` 超过 1 MB 自动轮转，仅记录固定提示，不记录密码。
- 测试或便携运行可设置环境变量 `NSU_DATA_DIR` 覆盖数据目录（离线自检使用隔离的临时目录）。
- 图形界面使用本地回环 TCP 端口（`127.0.0.1`）实现单实例唤醒，该回环通信不经过外网也不经过代理；命令行不占用单实例端口。

<br />

## 常见问题

| 现象 | 原因与处理 |
| --- | --- |
| 开启了 Clash 代理后无法正常访问 `2.2.2.2` | **程序自身的登录、下线与状态查询请求不会走任何代理**（裸 TCP socket 直连 `2.2.2.2:80` 并绑定物理网卡 IP/接口，不读 `HTTP_PROXY` 等变量）。此前浏览器打不开 `2.2.2.2` 是因为系统浏览器本身受 Clash 系统代理影响；现在点击「直连验证网页」会自动以 `--no-proxy-server` 和独立配置目录启动 Chrome/Edge 绕过系统代理。若机器上只有其他浏览器，或 Clash **TUN（增强）模式**仍在 IP 层劫持 `2.2.2.2` 的路由，请在 Clash 规则顶部添加直连规则 `IP-CIDR,2.2.2.2/32,DIRECT,no-resolve`（或在系统代理绕过列表加入 `2.2.2.2`）。 |
| 提示需要电话验证 | 运营商/学校侧要求二次验证。点击「直连验证网页」，按网页提示完成拨号或验证码验证，建议勾选「设为常用设备」，完成后再点「上线」。电话验证提示会保留约 2 分钟，验证号码不会写入日志。 |
| 提示套餐无法自动选择 | 当前账号存在多个可匹配套餐。在「账号配置」的「套餐」一栏填写校园网网页上显示的完整套餐名称后重新保存。 |
| 按钮呈灰色无法点击 | 通常是尚未配置账号、所选网卡尚未获取到 IP 地址或正在执行其他操作。先检查顶部账号提示和网卡卡片状态，等待操作完成后重试。 |
| Windows SmartScreen / 杀毒软件提示，或 macOS 提示未知开发者 | 安装包未购买商业代码签名证书，属预期提示。Windows 可点「仍要运行」；macOS 按上文「安装与启动」处理隔离属性。 |
| macOS 提示网卡不一致或 MAC 异常 | 部分 macOS 版本 `getifaddrs` 会返回占位 MAC（`02:00:00:00:00:00`），程序会回退读取 `ifconfig` / `networksetup` 硬件地址；若系统开启了「私有 Wi-Fi 地址」，回退得到的硬件 MAC 可能与当前网络实际使用的地址不一致，建议在校园网中关闭该网络的私有地址或优先使用网线。 |
| 状态查询失败后不再自动刷新 | 为避免频繁触发接口，状态查询失败后自动查询会暂停一段时间。点击「刷新」按钮或插拔网卡可立即重新查询。 |

<br />

## 持续集成与发布

- `.github/workflows/test.yml`：保留的原版 Windows 回归测试（验证 `app/` 下原版 Win32 实现）。
- `.github/workflows/release.yml`：在 Windows / macOS / Linux 三端构建并运行 CTest，生成三端安装包与 `SHA256SUMS.txt`，然后自动发布 GitHub Release `v2.0.0`。

<br />

## 项目结构

```text
src/core/        纯 C 核心库：配置、加密、协议、JSON、直连传输、网卡、自启、单实例、离线测试
src/cli/nsu.c    纯 C 命令行工具 nsu
src/ui/          wxWidgets 3.2 原生 GUI（卡片式主窗口、自定义开关/分段/按钮控件、选择/关于弹窗、托盘、提示窗）
packaging/       macOS DMG、Linux AppImage、Windows NSIS 与资源模板
CMakeLists.txt   跨平台构建与 CTest 测试定义
app/             原版 Windows Win32 实现（v1.3，保留不动，由原 test.yml 覆盖）
docs/            原版代码导读与协议说明
```

注：仓库根目录的 `VERSION` 文件沿用原版 `1.3`，供原版 Win32 构建与回归测试使用；跨平台重构版版本号由 `CMakeLists.txt`、`src/core/nsu.h` 及打包资源统一为 `2.0.0`。

<br />

## 注意事项

1. **协议适配范围**：仅适配 `2.2.2.2/Auth.ashx` 的登录协议；学校调整认证接口后可能需要更新。
2. **结果以现场网络为准**：离线自检已覆盖协议模拟、DES 向量、配置加解密与损坏拒绝、JSON/JSONP 解析、网卡匹配等；真实上下线、电话验证、插拔切换与重启自启仍需在校园网现场环境中确认，最终结果以校园网认证系统显示为准。
3. **保持网络环境**：需要保持电脑不睡眠以维持后台检测与自动重连；切换网络环境后程序会自动重新识别网卡。
4. **账号凭证安全**：校园网密码请妥善保管，本项目始终以加密形式将密码写入 `config.native`，但也请勿将个人配置文件或日志分享给他人。测试时建议用环境变量 `NSU_DATA_DIR` 指向独立目录，避免覆盖日常配置。

<br />

## 署名与许可

- **原版作者**：L1Xu4n — [L1Xu4n/NSU-net-autologin](https://github.com/L1Xu4n/NSU-net-autologin)
- **跨平台重构**：dabaizuihei — [dabaizuihei/NSU-NetLogin](https://github.com/dabaizuihei/NSU-NetLogin)
- 原仓库未附带正式开源许可证文件，本仓库同样未新增许可证；原版代码及协议实现的版权归原作者所有，使用、分发或二次开发前请遵循原仓库说明并保留原作者署名。
