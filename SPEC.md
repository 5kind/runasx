# runasx 设计规格（SPEC）

> 本文件是项目的权威设计文档。实现与评审以本文件为准。
> 命名：**runasx**（run-as extended），产物二进制名 `runasx-<abi>`。

## 0. 设计原则

- 正向约束与反向约束并存时，若一方已足够强、另一方多余，则删除冗余的一方。
- 实现细节若可唯一确定应然做法，直接自行决定；仅当存在多种合理取舍时再讨论。

## 1. 定位

runasx 是一个用 Android NDK 编写的原生命令行工具，运行在 **Android 7.0+（API 24+）** 设备上。它把调用者（通常是 root）的进程身份切换成目标包的**真实运行时身份**——UID、GID、补充组、SELinux 上下文——然后 exec 指定命令。

与 AOSP `run-as` 的区别：

| 维度 | AOSP run-as | runasx |
| --- | --- | --- |
| debuggable 要求 | 必需 | 无 |
| 目标进程是否需已在运行 | 隐含依赖 | 不需要 |
| SELinux 域 | `u:r:run-as:s0` | 目标包自身的域（如 `untrusted_app` / `shell`） |
| 切换机制 | 受限降权 | 等同 zygote：setgroups → setresgid → setresuid → setcon → exec |
| 提权回程 | 无 | 无（单向降权） |

## 2. 范围

### 2.1 本版支持

- Android 7.0+ / API 24+；NDK 编译时 `ANDROID_PLATFORM=android-24` / `minSdkVersion 24`。
- 四 ABI：`arm64-v8a`、`armeabi-v7a`、`x86`、`x86_64`。
- 允许动态链接 Android 系统库（libc、libdl 等）；**libselinux 必须静态链接、自包含**。
- 兼容 `packages.list` 中存在的**任意包**，包括 `com.android.shell`、`android` 这类非普通 App 的系统级条目。它们 uid < 10000，不套 100000 偏移，按自身 seinfo 经 seapp_contexts 匹配域。
- `--user <userId>` 多用户，默认 0。

### 2.2 明确不做

- 不调用 `dumpsys` / PMS binder。
- 不以 `/proc` 中已存在进程作为权威身份来源；不要求目标 app 正在运行。
- 本二进制程序不处理 SELinux policy 放行：假设完全 root、su 域 permissive。
- 不支持“完全不在 `packages.list` 中的任意目录路径”的完整身份还原。

### 2.3 未来特性（本版不做，仅记录）

- alias 映射：例如切到 `system` 时实际切到同 uid 的 `android`。
- 从 `/proc` 读取已存在进程身份做快速切换（进程不存在时仍独立构造）。
- Magisk policy 维护。

## 3. 身份模型

### 3.1 权威数据来源

唯一权威来源为本地系统文件，优先 `/data/system/packages.list`（root 可读）。字段随 Android 版本变化，解析器需容错：

```
<pkgName> <uid> <debugFlag> <dataDir> <seinfo> <gids|none> [profileableFromShell] [longVersionCode] [profileable] [installer] [cpuAbi...] [nativeLibraryDir...]
```

- 前 5 个字段固定：包名、uid、debug 标志、dataDir、seinfo。
- **紧随 seinfo 的第一个 token** 才是补充组 gids（逗号分隔或 `none`）；其后的纯数字 token 是 profileable/versionCode 等标志，必须忽略，不得当作 gids；以 `/` 开头且含 `/lib/` 的 token 视为 nativeLibraryDir；其余忽略。
- 目标包不存在或文件不可读 → 构造失败，按第 6 节报错。

### 3.2 UID / GID 计算

- `appId` 取自 packages.list 的 uid 字段。
- `AID_APP_START = 10000`，`AID_USER_OFFSET = 100000`。
- 系统共享 uid（uid < 10000，如 shell=2000、system=1000、media=1013）**保持原值，不套偏移**，`--user` 对其无效。
- 普通 app：`finalUid = userId * 100000 + (appId % 100000)`。
- `finalGid = finalUid`（与 Android app 一致）。

### 3.3 补充组

- 默认**追加**：`gids = 固有gids + 自定义gids`，去重保序。
- `--replace-groups` 开关：改为**覆盖**固有 gids，仅用自定义 gids。
- `--groups <spec>`：逗号分隔，接受十进制数字 GID 与组名。组名由 bionic 的 AID 名称表解析（`getgrnam()`，其数据源为 AOSP `private/android_filesystem_config.h` 的 `AID_*` 定义；Android 8+ 不再导出 `android_ids[]`），见 `src/aid.h`，未知名报错。
- 固有 gids 还包含 AOSP AMS/zygote 按 uid 派生的组：所有包追加 `userId * 100000 + AID_EVERYBODY(9997)`；普通 app（`appId = uid % 100000`，范围 `AID_APP_START..AID_APP_END`）另追加 `AID_CACHE_GID_START(20000) + appId` 与 `AID_SHARED_GID_START(50000) + appId`。系统共享 uid 不派生后两项。
- 未指定 `--groups` 时仅使用固有 gids。

### 3.4 SELinux 上下文

- 目标 context 必须与目标包自身一致：
  - domain 由 `seinfo` 经 seapp_contexts 解析；
  - 末尾 category 由 **finalUid** 推导（`levelFrom=app/all`），不得省略；
  - 系统级条目（如 shell）按其自身 seapp_contexts 规则，可能无 app category，以真实规则为准，**不强制伪造 category**。
- 通过 libselinux 的 `selinux_android_setcontext(uid, 0, seinfo, pkgName)` 构造并 `setcon()`；禁止落到 `u:r:run-as:s0`。
- libselinux 以静态库形式按 ABI 预编译到 `prebuilt/selinux/<abi>/`，随工程链接，避免运行时依赖。

### 3.5 ABX 注意

`packages.xml` 在 Android 11+ 是二进制 XML（ABX）。本版**优先只读 packages.list**，不解析 packages.xml；如未来需要读取，必须兼容 ABX，或解析失败时给出清晰降级提示，不得静默按文本 XML 误解析。

## 4. 降权执行流程

顺序严格如下（任一步失败走第 6 节）：

1. 解析 CLI。
2. 读 packages.list → 解析 appId / dataDir / seinfo / 固有 gids / nativeLibraryDir。
3. 计算 finalUid / finalGid；合并自定义组。
4. `setgroups()` 设置补充组（须在 root 身份与完整 capabilities 下完成；先切到 app 域会失去 `CAP_SETGID`）。
5. 尽力丢弃 capability bounding set（`prctl(PR_CAPBSET_DROP, ...)`，best-effort）。
6. `setresgid(finalUid, finalUid, finalUid)`。
7. `setresuid(finalUid, finalUid, finalUid)`（此时自动丢失有效 capabilities）。
8. `selinux_android_setcontext(finalUid, 0, seinfo, pkg)` → 构造并设置目标 context（对齐 zygote，在 uid/gid 切换后进行；调用者域需具备 `setcon` 权限）。
9. `getcon()` 取回已设置的目标 context，备用输出。
10. 配置 exec 环境（第 5 节）→ `execve()`。

不实现任何提权回程。

## 5. CLI 规范

基准（贴近 run-as，选项可出现在包名前后）：

```
runasx <package-name> [--user <userId>] [-|-i|-l] [--groups <spec>] [--replace-groups] [-v] [--] [command [args...]]
```

### 5.1 选项

- `--user <userId>`：Android 用户 ID，默认 0；`finalUid = userId * 100000 + (appId % 100000)`（系统 uid 例外见 3.2）。
- `-` / `-i` / `-l` / `--login`：四者等价，均表示**登录态**。
- `--groups <spec>`：追加（或配合 `--replace-groups` 覆盖）指定组。
- `--replace-groups`：把组策略从“追加”改为“覆盖”。
- `-v` / `--verbose`：成功时也打印最终身份（默认成功静默）。
- `-h` / `--help`：显示详细用法并退出（退出码 0）。
- `-p` / `--preserve-environment`：保留调用者环境，跳过隐式 HOME/PATH/LD_PRELOAD/LD_LIBRARY_PATH 整理；显式 `--home`/`--env` 仍生效。
- `--home <dir>`：显式设置 HOME，覆盖第 5.2 节推导值。
- `--env NAME=VALUE`：在子进程中设置/覆盖环境变量，可重复；须含 `=`。
- `--`：停止选项解析，其后 token 强制作为 command。

### 5.2 执行模式

**未指定登录标志**：

- 直接按目标身份 `execve` 命令。
- `runasx <pkg> <elfname> [args...]` 明确支持：优先直接 `execve` 给定路径/ELF；裸命令名按 `PATH` 搜索；仍找不到时尝试 `<dataDir>/<cmd>`，再失败则清晰报错。
- 不带 `command`：启动目标包对应的交互式 shell（非登录态，不整理 HOME/PATH，保持当前工作目录）。shell 选择顺序与登录态相同，但以 `dataDir` 代替 `home` 作为查找根；`argv[0] = <shellBasename>`，不附加 `-l`。
- 保持当前工作目录不变。

**指定登录标志（`-`/`-i`/`-l`）**：

- HOME 设为目标数据目录：
  - `userId == 0` → `/data/data/<pkg>`；
  - `userId != 0` → `/data/user/<userId>/<pkg>`（不存在时回退 `/data/data/<pkg>`）。
- `chdir` 到 HOME（若存在）；环境变量按以下规则整理：
  - 登录态无条件清除 `LD_PRELOAD`；非登录态只设置必要的运行相关变量，不改动其余继承的环境；
  - 登录态设置 `HOME`、`SHELL`、`PATH`（含 `<home>/files/usr/bin` 以适配 Termux 类场景）；`SHELL` 取按第 5.2 节顺序选定的目标 shell，启动 shell 时（含非登录态无命令场景）同步写入子进程环境，避免沿用调用者的旧值；
  - `LD_LIBRARY_PATH`：只要 nativeLibraryDir 存在且非空即设置，登录态与非登录态均适用；
  - 显式 `--home` 覆盖默认 HOME 推导；非登录态也会设置 HOME，但不 `chdir`、不改写 PATH；
  - `--env NAME=VALUE` 在上述隐式整理之后应用，可覆盖任意变量；
  - `--preserve-environment` 跳过全部隐式环境变量整理（含 `LD_PRELOAD`、`PATH`、`LD_LIBRARY_PATH`），仅保留显式 `--home`/`--env` 的效果。
- 带 `command`：在登录环境下 exec 该命令（登录态命令执行）。
- 不带 `command`：启动目标对应的登录 shell。选择顺序：`$SHELL`（可用则）→ `<home>/files/usr/bin/bash` / `zsh` → `<home>/bin/sh` → `/system/bin/sh`（非登录态无命令时以 `dataDir` 代替 `home`）；以 `argv[0] = "-<shellBasename>"` 及 `-l` 启动登录 shell。

## 6. 错误处理与输出

- 身份构造失败（包名未找到、文件不可读、`--groups` 含未知组名或非法 GID、setcon 失败等）或任一降权步骤失败：stderr 打印
  - 失败步骤与 `strerror`（组解析失败打印具体原因）；
  - 当前身份（id -Z 风格）：`current: uid=.. gid=.. groups=.. context=..`；
  - 目标身份：`target: uid=.. gid=.. groups=.. context=..`；目标 context 构造失败时打印 `context=<构造失败: 原因>`；若失败发生在第 4 步 setcon 之前，context 尚未构造，打印 `context=<构造失败>`，其余字段照常输出。
- 退出码：`1` = 身份构造/降权步骤失败（含组解析失败）；`127` = 命令 exec 失败；`2` = CLI 用法错误（缺参、参数格式错误、未知选项、未给出包名或命令）。
- 成功默认静默；`-v` 时打印最终身份到 stderr。

## 7. 构建与依赖

- 工具链：NDK，`ANDROID_PLATFORM=android-24`，CMake `android.toolchain.cmake`。
- ABI：`arm64-v8a`、`armeabi-v7a`、`x86`、`x86_64`。允许动态链接 Android 系统库。
- **libselinux**：按 ABI 静态编译为 `prebuilt/selinux/<abi>/lib/libselinux.a`，头文件在 `prebuilt/selinux/<abi>/include/`。需包含 Android 扩展 `selinux_android_setcontext`、`setcon`、`getcon`、`freecon`。构建脚本同时从 AOSP `system/core` 交付 `private/android_filesystem_config.h` 至同一 include 目录，供 libselinux 编译期使用；组名解析走 bionic（见 3.3）。`android_platform.c` 依赖的 `libpackagelistparser` 以 C++ 源码一并编入，链接 `c++_static`。源码清单与编译宏严格对齐 AOSP `libselinux/Android.bp` 的 android 目标，不编入 legacy backend。为保持 API 24 兼容，`__system_properties_init`（libc 仅 API 29+ 导出）由本工具提供空实现；C++ helper 需链接 `c++abi` 与 `unwind`。
- **PCRE2**：`libselinux` 的 `seapp_contexts` 正则匹配依赖，由 `scripts/build_libselinux.sh` 编译为静态库并随 `libselinux.a` 一并链接；属构建期底层依赖，不是业务层额外引入的重型依赖。
- **liblog**：`libselinux` 的 Android 扩展依赖 `log/log.h` 与 `__android_log_*`；构建脚本从 AOSP `system/logging` 暂存头文件，链接期使用 NDK 提供的 `liblog`。
- 编译期避免调用 API 24 之后才引入的 bionic 函数。

## 8. CI / 发布

- `.github/workflows/build.yml`：
  - **push**：四架构交叉编译，上传 Artifact（默认通道）。
  - **tag（`v*`）或 `workflow_dispatch`**：编译并将四架构二进制发布为 Release（按需通道）。
  - 构建前执行 libselinux 静态库准备脚本；缺失时给出清晰失败信息。

## 9. 验收要点

1. 任意非 debuggable 包可切换，uid/gid/groups/context 与 `id -Z` 观测到的真实 app 身份一致。
2. 不出现 `run-as` 域；目标进程不存在时仍能构造完整身份。
3. `--user 10` 时 uid 正确偏移，系统共享 uid 不偏移。
4. `com.android.shell` 等系统条目可切换，context 按 seapp_contexts 真实规则。
5. `-`/`-i`/`-l` 登录态 HOME / shell / 环境变量符合第 5 节。
6. 全失败路径均打印当前与目标身份。
