# termproxy

C17 终端代理选择器。交付物是单个可执行文件，内置菜单、代理检测和会话启动功能，直接运行即可。

## 使用

在 macOS、Linux 或 WSL，运行对应平台的可执行文件。

~~~sh
./build/termproxy                             # 打开代理选择菜单
./build/termproxy list                        # 列出检测到的代理
./build/termproxy set http://127.0.0.1:7890    # 直接开启带指定代理的会话
./build/termproxy off                         # 开启清空代理变量的会话
./build/termproxy --shell fish                # 指定新会话使用 Fish
./build/termproxy run off -- curl https://example.com  # 只为这条命令清空代理变量
~~~

在 Windows 的 CMD 和 PowerShell 中都可以按相同方式启动。

~~~text
.\build\termproxy.exe
.\build\termproxy.exe --shell cmd
.\build\termproxy.exe --shell pwsh
.\build\termproxy.exe off
.\build\termproxy.exe run set http://127.0.0.1:7890 -- curl.exe https://example.com
~~~

菜单中用 ↑ / ↓ 选择，按 Enter 应用，按 Esc 或 Q 取消。菜单也可以手动输入 URL，或选择关闭代理。传统控制台和旧版 Git Bash / Mintty 可使用编号菜单。支持终端拥有可用控制台时的 ANSI 界面，包括 Windows Terminal、VS Code 集成终端和常见 POSIX 终端。

程序在同一个终端窗口里启动一个新的 Shell 会话，并把设置传给会话中运行的程序。输入 `exit` 回到上一级 Shell，继续使用上一级的环境。程序优先识别当前 Shell，包括 CMD、Windows PowerShell、PowerShell 7、Bash、Zsh、Fish、sh、Dash、Ksh、Tcsh 和 Nushell。也可以通过 `--shell` 指定 Shell 名称或可执行文件路径。`run ... -- PROGRAM` 只启动指定命令并返回该命令的退出状态。

会话设置使用 `http_proxy`、`https_proxy`、`all_proxy` 和 `no_proxy` 环境变量，并处理大小写。工具自己的代理配置、系统代理和客户端 TUN 设置由各自管理。SOCKS 模式需要目标程序支持使用 SOCKS 代理。

## 代理检测

- 读取当前环境变量，以及 macOS、Windows 和 Linux GNOME 的系统手动代理设置。
- 在操作系统允许查看端口归属时，发现已识别进程使用的非默认端口。支持的进程名包括 Clash / ClashX / Clash Verge / Mihomo / Mihomo Party / FlClash、v2rayN / V2Ray / Xray、sing-box、Hiddify、NekoRay / NekoBox、Surge、Shadowsocks、Tor、Privoxy、Squid、GOST、OpenSSH、Tailscale、Cloudflare WARP、Charles、Fiddler 和 mitmproxy。
- 结合 Clash 系列常见配置文件和常见代理端口，通过 IPv4 与 IPv6 回环连接验证 HTTP CONNECT 或 SOCKS5 协议。列表中的进程名来自系统监听信息。协议检测只验证本地监听，实际出站由客户端决定。
- 客户端只开启 TUN、仅提供 PAC/WPAD，或端口归属和协议均无法探测时，可在客户端确认已开放的本地 HTTP/SOCKS 端口并手动添加。代理用户名和密码在菜单及列表中隐藏。

## 构建

项目通过 [mise](https://mise.jdx.dev/) 固定 Meson、Ninja 的版本。系统安装的 uv 负责引导 Meson 的安装，LLVM 和 SDK 也由系统提供。Meson 会通过 Wrap 下载固定版本的 libuv 源码和补丁，校验 SHA-256 后静态链接。首次安装工具和构建需要网络。

### macOS

安装 Xcode 命令行工具，在项目根目录运行：

~~~sh
brew install mise llvm uv
export PATH="$(brew --prefix llvm)/bin:$PATH"
mise install
mise run build
~~~

### Linux / WSL

在系统中安装 Clang、LLVM、mise 和 uv。确认 `clang` 和 `llvm-ar` 可从 PATH 找到，在项目根目录运行：

~~~sh
mise install
mise run build
~~~

macOS 和 Linux 的产物为 `build/termproxy`。

### Windows

使用 Scoop 安装 mise、LLVM 和 uv：

~~~powershell
scoop install mise llvm uv
~~~

原生 ARM64 可使用 Scoop 的 `llvm-arm64` 包。通过 Visual Studio Installer 安装 [Visual Studio Build Tools](https://visualstudio.microsoft.com/downloads/#build-tools-for-visual-studio) 的 C++ 生成工具和 [Windows SDK](https://learn.microsoft.com/en-us/windows/apps/windows-sdk/)。构建使用 Scoop 提供的官方 LLVM `clang-cl` 和 `lld-link`，以及系统安装的 Windows SDK 和 VC/UCRT 库。

打开目标架构的 Developer PowerShell，在项目根目录运行：

~~~powershell
$llvmBin = Join-Path (scoop prefix llvm) 'bin'
$env:Path = "$llvmBin;$env:Path"
Get-Command clang-cl, lld-link, llvm-lib
mise install
mise run build
~~~

如果安装的是 `llvm-arm64`，将上面的 `scoop prefix llvm` 改为 `scoop prefix llvm-arm64`。生成的 `build\termproxy.exe` 可直接从 CMD、PowerShell 或 Windows Terminal 运行。
