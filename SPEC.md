# SPEC — runasx 规范

- 版本：1.2（2027-01-02）
- 状态：已冻结
- 权威性：行为、CLI、错误语义、构建与发布的唯一事实来源；变更先改本文并更新 §10。

## 0. 设计原则

- 正向约束与反向约束冗余时，删除冗余一方。
- 可唯一确定应然做法的实现细节自行决定；存在多种合理取舍时先讨论，结论记入 §10。
- 失败显式：不静默降级或回退。

## 1. 定位

runasx 是用 Android NDK 编写的原生命令行工具，运行在 **Android 7.0+（API 24+）**。它把调用者（通常是 root）的进程身份切换成目标包的**真实运行时身份**——UID、GID、补充组、SELinux 上下文——然后 exec 指定命令。

| 维度 | AOSP run-as | runasx |
| --- | --- | --- |
| debuggable 要求 | 必需 | 无 |
| 目标进程是否需已运行 | 隐含依赖 | 不需要 |
| SELinux 域 | `u:r:run-as:s0` | 目标包自身的域（如 `untrusted_app` / `shell`） |
| 切换机制 | 受限降权 | 等同 zygote：setgroups → setresgid → setresuid → setcon → exec |
| 提权回程 | 无 | 无（单向降权） |

## 2. 范围

### 2.1 本版支持

- Android 7.0+ / API 24+；NDK 编译 `ANDROID_PLATFORM=android-24` / `minSdkVersion 24`。
- 四 ABI：`arm64-v8a`、`armeabi-v7a`、`x86`、`x86_64`。
- 允许动态链接系统库（libc、libdl、liblog 等）；**libselinux 必须静态链接、自包含**。
- 兼容 `packages.list` 中任意包，含 `com.android.shell`、`android` 等系统级条目：uid < 10000，不套 100000 偏移，按自身 seinfo 经 seapp_contexts 匹配域。
- `--user <userId>` 多用户，默认 0。

### 2.2 明确不做

- 不调用 `dumpsys` / PMS binder；不以 `/proc` 中进程为身份来源；不要求目标 app 运行。
- 不处理 SELinux policy 放行：假设调用者完全 root、su 域 permissive。
- 不支持不在 `packages.list` 中的任意目录路径的身份还原。
- 不解析 `packages.xml`（含 ABX，见 §3.5）。
- 不实现任何提权回程。

## 3. 身份模型

### 3.1 数据来源

唯一权威来源为 `/data/system/packages.list`（root 可读）。解析器须容错：

```
<pkgName> <uidField> <debugFlag> <dataDir> <seinfo> <gids|none> [profileableFromShell] [longVersionCode] [profileable] [installer] [cpuAbi...] [nativeLibraryDir...]
```

- 前 5 个 token 固定：包名、uid 字段（user 0 的完整 uid）、debug 标志（忽略）、dataDir、seinfo。
- 第 6 个 token 为 gids：逗号分隔的十进制 GID，或 `none`。
- 其后的纯数字 token 是 profileable/versionCode 等标志，忽略。
- 其后**首个**以 `/` 开头且含 `/lib/` 的 token 记为 `nativeLibraryDir`；其余 token 忽略。
- 目标行不存在、文件不可读或目标行不足 5 个 token → 身份构造失败（§6）。同包多行取第一行。

### 3.2 UID / GID

- `uidField` = packages.list 的 uid 字段；`appId = uidField % 100000`。
- 常量：`AID_APP_START=10000`、`AID_APP_END=19999`、`AID_USER_OFFSET=100000`。
- 普通 app（`appId ∈ [10000, 19999]`）：`effectiveUserId = userId`，`finalUid = userId*100000 + appId`，`finalGid = finalUid`。
- 系统级条目（其余 appId，含 uid < 10000 的系统共享 uid 及 `appId > 19999` 的隔离/SDK sandbox 等非普通区间）：`effectiveUserId = 0`；`--user` 对其整体无效（不报错、不参与任何推导）；`finalUid = finalGid = uidField`。
- `--user` 仅接受非负十进制整数，计算结果须落在 32 位无符号 `uid_t`/`gid_t` 范围，否则 CLI 错误退出 2。

### 3.3 补充组

- 固有 gids 顺序：
  1. packages.list 的 gids（`none` 为空，保序）；
  2. 所有包追加 `effectiveUserId*100000 + AID_EVERYBODY(9997)`；
  3. 仅普通 app（`appId ∈ [AID_APP_START, AID_APP_END]`，`index = appId - AID_APP_START`）追加 `effectiveUserId*100000 + AID_CACHE_GID_START(20000) + index` 与 `AID_SHARED_GID_START(50000) + index`（无 user 偏移）；其余 appId（含 `appId > 19999` 的隔离/SDK sandbox 区间）与系统级条目同分支，不派生这两项。
- 策略：默认 `finalGids = 固有 + 自定义`；`--replace-groups` 时 `finalGids = 自定义`。`--groups` 缺省时自定义为空；此时 `--replace-groups` 合法，结果为空组集（`setgroups(0, NULL)`）。最终**去重保序**（保留首次出现）。
- `--groups <spec>`：逗号分隔的非空 token 列表：
  - 全数字 token（`0-9`）→ 十进制 GID，≤ 4294967295；
  - 组名 token 须匹配 `[A-Za-z_][A-Za-z0-9_]*`，由 `src/aid.h` 内嵌表解析（数据源：固定 AOSP tag 的 `private/android_filesystem_config.h` 的 `AID_*`）；未知名 → 组解析失败退出 1；
  - 语法或范围不合法（空 spec、空元素、首尾或连续逗号、负号、超限、非法字符）→ CLI 错误退出 2。
- 自定义组在降权系统调用前解析完成；不调用运行期 `getgrnam()`。

### 3.4 SELinux 上下文

- 目标 context 须与目标包一致：domain 由 `seinfo` 经 seapp_contexts 解析；末尾 category 按真实策略由 `finalUid` 推导（`levelFrom=app/all` 不得省略）；系统条目可能无 category，以真实规则为准，不强制伪造。
- 通过 `selinux_android_setcontext(finalUid, 0, seinfo, pkgName)` 构造并 `setcon()`；禁止落到 `u:r:run-as:s0`。
- 在第 4 节第 8 步执行；失败语义见 §6。

### 3.5 ABX 注意

Android 11+ 的 `packages.xml` 是二进制 XML（ABX）。本版只读 packages.list；未来若读取，必须兼容 ABX，或解析失败时清晰降级报错，不得按文本 XML 静默误解析。

## 4. 降权执行流程

严格按以下顺序，任一失败走 §6：

0. root 预检：`geteuid() == 0`，否则步骤 `root check` 失败退出 1；在 CLI 解析后、读 packages.list 前。
1. 解析 CLI（§5）。
2. 读 packages.list → pkgName / uidField / dataDir / seinfo / 固有 gids / nativeLibraryDir。
3. 计算 finalUid / finalGid / 派生 gids；解析并合并自定义组。
4. `setgroups()` 设置补充组（须在 root 身份与完整 capabilities 下完成）。
5. 丢弃 capability bounding set：`0..CAP_LAST_CAP` 逐个 `prctl(PR_CAPBSET_DROP, cap)`，失败忽略。
6. `setresgid(finalUid, finalUid, finalUid)`。
7. `setresuid(finalUid, finalUid, finalUid)`（有效 capabilities 随之丢失）。
8. `selinux_android_setcontext(finalUid, 0, seinfo, pkg)` 构造并设置目标 context（对齐 zygote，在 uid/gid 切换后；调用者域需 `setcon` 权限）。
9. `getcon()` 取回已设目标 context 备用输出。
10. 配置 exec 环境（§5.3）→ `execve()`。

不实现任何提权回程。

## 5. CLI 规范

### 5.0 语法

```
runasx <package-name> [--user <userId>] [-|-i|-l|--login]
       [--groups <spec>] [--replace-groups]
       [-p|--preserve-environment] [--home <dir>] [--env NAME=VALUE]...
       [-v|--verbose] [-h|--help]
       [--] [command [args...]]
```

### 5.1 解析规则

- 从左到右扫描；选项只在进入 command 前解析，可出现在包名前后。
- 遇首个非选项 token：包名未定则为包名并继续解析选项；包名已定则从该 token 起为 `command`，其后所有 token（含 `-` 开头）原样作为参数，不再解析选项。
- `--` 结束选项解析：其后首 token（包名未定则包名，否则 command），再后全部为命令参数；`--` 本身不入命令。
- 未被 `--` 终止的 `-` 开头 token（含单独 `-`）均按选项处理；不支持短选项合并（`-lv` 视为未知）和 `--opt=value`（`--user=10` 视为未知）。
- `-` / `-i` / `-l` / `--login` 等价，均为登录态。
- 缺包名退出 2；仅包名（无 command）启动交互式 shell。
- `-h` / `--help`：进入 command 前出现即打印完整用法到 stdout 并退出 0，不执行其他校验。
- 重复：单值选项（`--user`、`--groups`、`--home`）最后一次生效；`--env` 按序累加、同名后者覆盖；开关幂等。
- 示例：`runasx pkg ls -l` → command `ls -l`；`runasx pkg -l` 与 `runasx -l pkg` → 登录 shell；`runasx pkg -- -l` → 命令 `-l`；`runasx -- pkg ls -l` → `--` 后首 token 为包名；`runasx -- -pkg` → 包名 `-pkg`。

### 5.2 选项

- `--user <userId>`：语义见 §3.2。
- `-` / `-i` / `-l` / `--login`：登录态（§5.3）。
- `--groups <spec>`、`--replace-groups`：见 §3.3。
- `-p` / `--preserve-environment`：跳过全部隐式环境整理（HOME 默认值、SHELL 写入、PATH、LD_PRELOAD 清除、LD_LIBRARY_PATH）；仅 `--home` / `--env` 生效；不影响登录态 chdir 与 shell 选择。
- `--home <dir>`：显式设置 HOME，覆盖默认推导；须非空，否则退出 2。
- `--env NAME=VALUE`：可重复；须含 `=` 且 `NAME` 非空（按第一个 `=` 分割），否则退出 2；在隐式整理之后应用。
- `-v` / `--verbose`：成功时额外打印最终身份到 stderr（§6.4）。
- `-h` / `--help`、`--`：见 §5.1。

### 5.3 执行模式

**公共定义**

- `finalHome`：显式 `--home` 优先；否则 `effectiveUserId == 0` → `/data/data/<pkg>`；否则 `/data/user/<userId>/<pkg>`（不存在则回退 `/data/data/<pkg>`）。
- shell 候选（顺序，取首个可用）：调用者原始 `$SHELL` → `<root>/files/usr/bin/bash` → `<root>/files/usr/bin/zsh` → `<root>/bin/sh` → `/system/bin/sh`。登录态 `<root> = finalHome`；非登录无 command 时 `<root> = packages.list 的 dataDir`。
- “可用”：绝对路径、存在、普通文件、按目标身份（finalUid/finalGid/finalGids）权限位可执行。`$SHELL` 取进程启动时原始环境，不受 `--env` 影响。
- 命令解析（适用于带 command 的两种模式，`<cmd>` 为 command 首 token）：
  1. `<cmd>` 含 `/` → 直接 `execve`，失败即 127，不回退；
  2. 否则按**最终子进程环境的 PATH** 搜索（`:` 分割，空段跳过；`ENOENT`/`EACCES` 继续下一候选；`argv[0] = <cmd>`）；
  3. 仍无 → 检查 `<dataDir>/<cmd>`（dataDir 取自 packages.list）：须为普通文件且按目标身份权限位可执行，满足则 `execve`，失败即 127；
  4. 不存在或不可用 → 127。最终环境无 PATH 时跳过第 2 步。
- 环境合成顺序：继承调用者环境 → 隐式整理（下表；`-p` 跳过）→ 显式 `--home` 设 HOME → 按出现顺序应用 `--env`。

| 模式 | 隐式整理（未指定 `-p`） |
| --- | --- |
| 非登录，带 command | 仅按需设 `LD_LIBRARY_PATH`（nativeLibraryDir 非空）；不改 HOME、PATH，不清 LD_PRELOAD，不写 SHELL |
| 非登录，无 command | 同上；另写 `SHELL = 所选 shell 路径`；仍不改 HOME、PATH，不清 LD_PRELOAD |
| 登录，带 command | 删 `LD_PRELOAD`；设 `HOME=finalHome`、`SHELL=所选 shell`、`PATH=<finalHome>/files/usr/bin:<finalHome>/bin:/system/bin:/system/xbin`；nativeLibraryDir 非空时设 `LD_LIBRARY_PATH` 为其值 |
| 登录，无 command | 同登录带 command；另以登录 shell 方式启动（见下） |

**非登录态**

- 带 command：按上述命令解析 exec；不 `chdir`，保持当前工作目录。
- 无 command：启动交互式 shell：`argv[0] = <shell 文件名>`，不附 `-l`；不 `chdir`。
- HOME 仅在显式 `--home` 时设置；LD_LIBRARY_PATH 按需；SHELL 仅在无 command 启动 shell 时写入。

**登录态**

- `finalHome` 目录存在则 `chdir(finalHome)`，不存在则跳过；`-p` 不取消 chdir。
- 带 command：在登录环境 exec，`argv[0] = <cmd>`，不附 `-l`；SHELL 仍按登录态 shell 候选写入（除非 `-p`）。
- 无 command：启动登录 shell：`argv[0] = "-<shell 文件名>"`，并附参数 `-l`；SHELL 取登录态 shell 候选。

**失败**

- shell 候选全部不可用（含 `/system/bin/sh` 不存在）→ 步骤 `exec` 失败，退出 127。
- `LD_LIBRARY_PATH` 仅在 nativeLibraryDir 存在且非空且未指定 `-p` 时设置，否则不改动继承值。

## 6. 错误处理与输出

### 6.1 失败输出

身份构造失败、预检失败或任一降权/执行步骤失败时，stderr 输出三行：

```
runasx: <step>: <reason>
current: uid=<u> gid=<g> groups=<list> context=<ctx>
target: uid=<u> gid=<g> groups=<list> context=<ctx>
```

- `<step>`：`root check` / `parse packages.list` / `resolve groups` / `setgroups` / `drop capabilities` / `setresgid` / `setresuid` / `setcontext` / `getcon` / `exec`。
- `<reason>`：对应系统调用或解析器的具体原因（如 `strerror`、未知组名）。
- `current`：失败时刻真实身份，数值形式；`groups` 为逗号分隔 GID（空则 `groups=`）；`context` 来自 `getcon()`，失败打印 `?`。
- `target`：已确定字段照常打印，尚未确定字段打印 `?`；`groups` 为去重保序后的最终列表。
- `target` 的 `context` 三态：
  1. 失败发生在第 4 节第 8 步开始前：`context=<构造失败>`；
  2. 第 8 步构造失败：`context=<构造失败: 原因>`；
  3. 构造成功但 `setcon()` 失败，或第 8 步之后失败：打印构造出的 context 字符串（若 `getcon()` 成功则取读回值）；第 9 步 `getcon()` 失败时 `target` 仍打印已构造值，不得写 `?`（`current` 的 context 仍按上文规则为 `?`）。

### 6.2 CLI 用法错误

- stderr 打印 `runasx: <message>` 与简短用法提示，不打印 current/target 行。
- 退出 2：缺少包名、未知选项、选项缺值、`--user` 格式/范围非法、`--groups` 语法/范围非法、`--env` 格式非法、`--home` 为空、`--opt=value`、短选项合并。
- `-h` / `--help` 不属错误：输出到 stdout，退出 0。

### 6.3 退出码

- `0`：成功（含 `-h`）。
- `1`：身份构造/预检/降权失败（含 packages.list 不可读或包不存在、组解析失败如未知组名、`geteuid() != 0`、`setcontext` 失败等）。
- `2`：CLI 用法错误。
- `127`：命令或目标 shell 的 exec 失败（含找不到）。

### 6.4 成功输出

- 默认静默。
- `-v` / `--verbose`：stderr 打印 `target: uid=<u> gid=<g> groups=<list> context=<ctx>`（`context` 为 `getcon()` 实际值）。

## 7. 构建与依赖

### 7.1 总则

- NDK r26 或更新；`ANDROID_PLATFORM=android-24`、`minSdkVersion 24`；CMake `android.toolchain.cmake`。
- 四 ABI：`arm64-v8a`、`armeabi-v7a`、`x86`、`x86_64`；自有代码 C11；允许动态链接系统库。
- 仓库包含 `Dockerfile` 作为本地预检与 CI 的**唯一构建环境定义**：镜像内提供 NDK r26+、CMake、Ninja、git/curl/unzip 等全部构建依赖，不依赖宿主 NDK/工具链；`docker build -f Dockerfile .` 即可复现环境，头部注释只写通用 `docker` 用法。
- 镜像内提供统一构建入口（执行 `scripts/build_libselinux.sh` + 四 ABI 交叉编译），本地预检与 CI 使用同一镜像、同一入口命令。
- `build_libselinux.sh` 所需源码按 §7.2 在构建时获取；镜像不内置 AOSP/PCRE2 源码。

### 7.2 libselinux 供应链

- 固定源码版本：默认 `AOSP_TAG=android-14.0.0_r67`、`PCRE2_VERSION=10.44`，均允许环境变量覆盖。
- `scripts/build_libselinux.sh`：
  - 按锁定 tag 拉取 libselinux 及依赖（`libpackagelistparser`、`liblog` 头文件、`private/android_filesystem_config.h`）；
  - 源码清单与编译宏对齐该 tag 下 `libselinux/Android.bp` 的 android 目标，**不编入 legacy backend**；
  - 构建 PCRE2 静态库（`seapp_contexts` 正则依赖）并与 `libselinux.a` 一并链接；
  - 产物输出 `prebuilt/selinux/<abi>/lib/`（`libselinux.a`、PCRE2 静态库）与 `prebuilt/selinux/<abi>/include/`。
- `prebuilt/` 产物**不入库**，由脚本生成；脚本幂等，失败信息清晰（缺网络、缺 tag、缺工具链等）。
- `src/aid.h`：内嵌 AID 名称→GID 表，来源同一固定 tag 的 `android_filesystem_config.h`；入库并随 tag 升级同步；组名解析只走该表，不调用运行期 `getgrnam()`。
- 主程序链接：自有目标 + `libselinux.a` + PCRE2 静态库 + `c++_static` + `c++abi` + `unwind` + NDK `liblog` 与系统库。
- `__system_properties_init`（libc 仅 API 29+ 导出）由本工具提供空实现；`libpackagelistparser` 以 C++ 源码编入；编译期避免 API 24 之后引入的 bionic 函数。
- CI 构建前必须执行该脚本；产物缺失或脚本失败时清晰报错。

## 8. CI / 发布

### 8.1 工作流 `.github/workflows/build.yml`

- 同一工作流同时构建**镜像**与**产物**：每次运行先 `docker build -f Dockerfile -t <image>:local .`，随后统一通过该镜像执行 `scripts/build_libselinux.sh` 与四 ABI 交叉编译；runner 宿主不提供 NDK/构建工具链。
- **push**：镜像内完成四 ABI 编译并上传 Artifact（默认通道）；**不推送镜像**。
- **tag `v*` 或 `workflow_dispatch`**：镜像内编译成功后，发布 Release（按需通道）：四 ABI 二进制；tag 触发以 tag 名为 Release 名，dispatch 以 `version` 输入为 Release 名。同时在编译成功后将**同一镜像**推送到 GHCR（`ghcr.io/${{ github.repository }}-build`，即 `<owner>/<repo>-build`），打两个标签：
  - 不可变哈希标签 `sha256-<镜像 ID 前 12 位十六进制>`（由 `docker image inspect` 的 `.Id` 取得）；
  - `latest`（指向最新一次 release 通道的镜像）。
- 推送镜像前必须已完成四 ABI 编译，编译失败不推送镜像、不发 Release。推送后把完整镜像 ID、registry digest 与实际标签写入构建日志与 Release 说明，供他人按哈希标签或 digest 精确复现；`latest` 仅作便利标签。
- 工作流权限：`contents: write`（Release）、`packages: write`（GHCR），使用 `GITHUB_TOKEN`。

### 8.2 上线前本地门禁

- 推送 GitHub 或镜像仓库前，须先本地以 `Dockerfile` 构建 `:local` 镜像，并在镜像内按 CI 相同入口命令编译四 ABI 成功；未通过不得推送。
- 本地预检与 CI 共用同一镜像构建命令与容器内编译入口，禁止两套逻辑。

### 8.3 产物

- 四 ABI 各产出一个可执行文件，工作流与 Release 资产命名一致。
- 构建前执行 `scripts/build_libselinux.sh`；缺失/失败清晰报错。

## 9. 验收要点

1. 任意非 debuggable 包可切换，uid/gid/groups/context 与真实 app 的 `id -Z` 一致。
2. 不出现 `run-as` 域；目标进程不存在时仍能构造完整身份。
3. `--user 10` 时普通 app 正确偏移且派生组使用偏移；系统共享 uid 的 finalUid/finalGid/EVERYBODY 组均不偏移（`effectiveUserId=0`）。
4. `com.android.shell` 等系统条目可切换，context 按 seapp_contexts 真实规则。
5. 登录态 HOME/PATH/shell/环境符合 §5.3；非登录态默认不改 HOME、按需设 LD_LIBRARY_PATH、无命令写 SHELL、不 chdir/不改 PATH/不清 LD_PRELOAD。
6. `-p` 跳过全部隐式环境整理，仅 `--home`/`--env` 生效。
7. CLI 边界（如 `runasx pkg ls -l` 中 `-l` 属命令参数）、`--` 语义、退出码 0/1/2/127 符合 §5.1/§6；CLI 错误不打印身份行。
8. 组策略（追加 / 覆盖含空组集 / 内嵌表组名 / 去重保序 / 语法错退 2 与未知名退 1）符合 §3.3。
9. 全失败路径打印 current 与 target 身份；target context 三态符合 §6.1。
10. 四 ABI 可由脚本构建；`prebuilt/` 不入库；`AOSP_TAG`/`PCRE2_VERSION` 可覆盖。
11. CI 由 `Dockerfile` 镜像完成镜像与产物构建；release 通道编译成功后推送 GHCR，镜像同时具备 `sha256-<12hex>` 与 `latest` 标签，Release 记录完整 ID/digest；push 通道不推镜像。
12. 上线前本地 `:local` 镜像按 CI 相同入口命令编译通过，未通过不推送。

## 10. 决策记录

| 编号 | 日期 | 议题 | 决议 |
| --- | --- | --- | --- |
| D1 | 2027-01-02 | 非登录态 HOME/SHELL | 默认不改写 HOME，仅 `--home` 设置；按需设 LD_LIBRARY_PATH；无 command 启动 shell 时写 SHELL；不 chdir、不改 PATH、不清 LD_PRELOAD |
| D2 | 2027-01-02 | `-p` 与 SHELL | `-p` 跳过全部隐式整理（含 SHELL 写入、HOME 默认、LD_LIBRARY_PATH）；仅 `--home`/`--env` 生效；`$SHELL` 仍用于选 shell 文件；不影响 chdir |
| D3 | 2027-01-02 | 选项/命令边界 | 解析到首个非选项 token；首位置参数为包名；之后遇非选项 token 进入 command 并全部透传；`--` 任意位置终止选项解析；不支持短选项合并与 `--opt=value` |
| D4 | 2027-01-02 | 系统 uid 与 `--user` | `appId ∉ [10000,19999]` 的条目 `effectiveUserId=0`，用于 finalUid、EVERYBODY、HOME 推导；仅普通 app 偏移并派生 cache/shared 组 |
| D5 | 2027-01-02 | 组名解析 | 采用 `src/aid.h` 编译期内嵌 AID 表，删除 `getgrnam()` 运行期解析；与固定 AOSP tag 绑定 |
| D6 | 2027-01-02 | libselinux 供应链 | 默认 `AOSP_TAG=android-14.0.0_r67`、`PCRE2_VERSION=10.44`，环境变量可覆盖；`prebuilt/` 不入库、脚本生成；CI 缺失时清晰失败 |
| D7 | 2027-01-02 | PATH 与命令搜索 | PATH=`<finalHome>/files/usr/bin:<finalHome>/bin:/system/bin:/system/xbin`；按最终环境 PATH 搜索，失败回退 `<dataDir>/<cmd>`；“可用”=绝对路径、存在、普通文件、目标身份可执行；`$SHELL` 取原始环境 |
| D8 | 2027-01-02 | 错误语义与退出码 | 步骤名对应 §4 序号；target context 三态；退出 2 仅含用法错误（含“缺包名”）；shell 找不到退出 127；`--groups` 语法/范围错退 2、未知名退 1；CLI 错误不打印身份行 |
| D9 | 2027-01-02 | 次要默认 | 补全语法中 `-p/--home/--env/-h`；`--replace-groups` 可空组集；`--env` 同名后者覆盖；登录态 `--home` 亦为 chdir 目标（不存在跳过）；非 root 以 `root check` 退出 1；`-v` 复用 `target:` 行 |
| D10 | 2027-01-02 | CI 容器镜像与上线门禁 | Dockerfile 为构建环境唯一定义；CI 先建镜像再用同镜像编译四 ABI；release 通道编译成功后推 GHCR，打 `sha256-<镜像 ID 前12位>` 与 `latest` 双标签并记录完整 ID/digest；push 不推镜像；上线前本地 `:local` 镜像按同入口命令编译通过 |
