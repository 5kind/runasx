# TASKS — runasx 任务清单

> 状态：`[ ]` 待办 / `[~]` 进行中 / `[x]` 完成。验收以 `SPEC.md` 为准；变更顺序：SPEC → 本文件 → 实现。

## Backlog（未来特性，本版不做）

- [ ] **B1 alias 映射**：如切到 `system` 时实际切到同 uid 的 `android`。
- [ ] **B2 `/proc` 快速切换**：从已存在进程读取身份做快速切换；进程不存在时仍独立构造。
- [ ] **B3 Magisk policy 维护**。

## M0 工程骨架与本地构建

- [x] **T0.1 工程骨架与四 ABI 交叉编译**：`CMakeLists.txt`、`src/main.c`、`.gitignore`（忽略 `build/`、`prebuilt/` 等构建产物）；`ANDROID_PLATFORM=android-24`；四 ABI 产出可执行文件；`-h` 退出 0（SPEC §5.1、§7.1）。
- [x] **T0.2 CLI 骨架与退出码**：解析器与用法错误路径；缺包名退出 2 且不打印身份行（SPEC §5.1、§6.2）。
- [x] **T0.3 Dockerfile 与容器构建入口**：Dockerfile 提供 NDK r26+、CMake、Ninja、git/curl/unzip 等全部构建依赖及统一容器内构建入口（libselinux 脚本 + 四 ABI 编译），不依赖宿主 NDK；`docker build -t <image>:local .` 可直接用于本地预检与 CI；头部注释只写通用 `docker` 用法（SPEC §7.1、§8）。

## M1 libselinux 静态供应链

- [x] **T1.1 `scripts/build_libselinux.sh`**：默认 `AOSP_TAG=android-14.0.0_r67`、`PCRE2_VERSION=10.44`（环境变量可覆盖）；按 tag 拉取 libselinux、`libpackagelistparser`、`liblog` 头文件、`android_filesystem_config.h`；核对并记录实际源码路径、`Android.bp` 编译宏、产物清单（`libselinux.a` + PCRE2 静态库）与头文件裁剪范围；逐 ABI 产物输出到 `prebuilt/selinux/<abi>/`；幂等、失败信息清晰（SPEC §7.2、D6）。
- [x] **T1.2 符号与链接校验**：校验四 ABI 产物含 `selinux_android_setcontext`、`setcon`、`getcon`、`freecon`；确认 `c++_static`/`c++abi`/`unwind` 与 NDK `liblog` 链接方案（SPEC §2.1、§7.2）。
- [x] **T1.3 `src/aid.h` 内嵌 AID 表**：由同一 tag 的 `android_filesystem_config.h` 整理名称→GID 表（含 `AID_EVERYBODY`、`AID_CACHE_GID_START`、`AID_SHARED_GID_START`、`AID_APP_START` 等常量）；文件头注明来源 tag；未知名返回失败；无 `getgrnam()` 调用（SPEC §3.3、D5）。
- [x] **T1.4 API 24 兼容**：本工具提供 `__system_properties_init` 空实现；自有代码与静态库不直接链接 API 24 之后引入的 bionic 函数；四 ABI 链接通过（SPEC §7.2）。

## M2 身份模型

- [x] **T2.1 packages.list 解析**：前 5 字段校验、`gids|none`、忽略后续数字标志、首个含 `/lib/` 的绝对路径作 `nativeLibraryDir`、同包多行取首行、包不存在/不可读/字段不足报错（SPEC §3.1）。
- [x] **T2.2 UID/GID 计算**：`appId = uidField % 100000`、普通 app 与系统级分支、`effectiveUserId`、`--user` 范围校验（SPEC §3.2、D4）。
- [x] **T2.3 补充组合并**：固有 gids（文件顺序 + EVERYBODY + 普通 app 的 cache/shared，shared 无 user 偏移）、追加/覆盖、空组集、去重保序（SPEC §3.3）。
- [x] **T2.4 `--groups` 解析**：GID 与组名 token、语法/范围错退 2、未知名退 1；host 单测覆盖空 spec、空元素、逗号、负数、超限、非法字符、合法混合（SPEC §3.3、§6.2）。

## M3 CLI 解析

- [x] **T3.1 选项解析器**：按 SPEC §5.1 实现边界、`--`、重复规则、不支持短选项合并与 `--opt=value`、`-h` 短路；host 单测覆盖 §5.1 全部示例与边界，含 `runasx -h pkg`、`runasx pkg -h` 短路退 0，以及 `runasx pkg ls -h` 将 `-h` 透传给命令。
- [x] **T3.2 执行计划构建器（可 host 测试）**：纯逻辑输出 finalHome、chdir、环境差异、shell 选择与 argv、命令搜索方式；覆盖 非登录/登录 × 带/无 command × `-p` × `--home` × `--env` × `nativeLibraryDir` × `$SHELL` 可用性（SPEC §5.3、D1/D2/D7）。

## M4 降权执行

- [x] **T4.1 预检与错误上报**：`root check`；三行错误格式；current 采集；target best-effort（`?`）；context 三态（SPEC §4 步骤 0、§6.1）。
- [x] **T4.2 身份切换系统调用**：严格按 SPEC §4 步骤 4–9 执行；验证顺序与失败步骤名；不落 `run-as` 域。
- [x] **T4.3 exec 与环境**：命令解析（路径/最终 PATH/`<dataDir>/<cmd>` 常规文件与目标身份可执行判定、失败退出 127）、shell 选择与登录 argv、chdir、`--env`、`-v` 输出（SPEC §5.3、§6.4）。

## M5 测试与验收

> 环境与连接方式仅记录于 `.workbuddy`，不写入本文件或任何项目文档。

- [x] **T5.1 基础身份一致性**：非 debuggable 包（目标进程不运行）切换后与真实 app 的 `id`/`id -Z` 对比；无 `run-as` 域（SPEC §9.1、§9.2）。
- [x] **T5.2 补充组**：派生组与真实 zygote app 一致；追加、名称解析、覆盖、空组集（SPEC §9.8）。
- [x] **T5.3 系统条目与多用户**：`com.android.shell` 等真实 context；`--user 10` 偏移与派生组；系统共享 uid 不偏移（SPEC §9.3、§9.4）。
- [x] **T5.4 登录态矩阵**：HOME 推导/回退、chdir、PATH/SHELL/LD_PRELOAD/LD_LIBRARY_PATH、shell 查找顺序、`argv[0]` 与 `-l`（SPEC §9.5）。
- [x] **T5.5 非登录态与 `-p`**：HOME 仅 `--home`、LD_LIBRARY_PATH 按需、无命令写 SHELL、`-p` 仅保留 `--home`/`--env`（SPEC §9.5、§9.6）。
- [x] **T5.6 CLI、退出码与失败路径**：边界示例、`--`、0/1/2/127、CLI 错误无身份行、三态 context、current/target 行齐全（SPEC §9.7、§9.9）。
- [x] **T5.7 版本与 ABI 矩阵**：覆盖 API 24（如可得）及较新 Android（含 14/15）；覆盖可用 ABI；记录未覆盖项。已测三台 Android 13（SDK 33）/ Android 14（SDK 34）设备 arm64-v8a，含各 42 项 Termux 环境登录/非登录 shell、命令解析、组策略、CLI 与退出码矩阵，以及跨包身份与运行中进程对照；未覆盖 API 24、Android 15 与 armeabi-v7a/x86/x86_64 运行（无对应设备/模拟器，四 ABI 产物已构建校验）。

## M6 CI 与发布

- [x] **T6.1 `build.yml`**：每次运行先构建 `:local` 镜像并用其在镜像内执行 libselinux 脚本与四 ABI 编译（不依赖 runner 宿主 NDK）；push 上传 Artifact 且不推镜像；`v*` tag / `workflow_dispatch`（`version` 输入）在编译成功后推 GHCR，打 `sha256-<镜像 ID 前12位>` 与 `latest` 双标签，再发 Release 并记录完整 ID/digest 与标签；权限 `contents: write` + `packages: write`（SPEC §8.1）。
- [x] **T6.2 上线前本地门禁**：以 Dockerfile 构建 `:local` 镜像，在镜像内按 CI 同一入口命令编译四 ABI 成功；未通过不推送 GitHub/镜像仓库（SPEC §8.2）。
- [x] **T6.3 工作流校验**：YAML/远端运行验证；确认 `prebuilt/` 未入库；Release 资产命名一致；核对双标签、digest 记录与编译失败不推镜像（SPEC §8.1、§8.3）。

## M7 收尾

- [x] **T7.1 文档同步**：回填 TASKS 状态；新决策补 SPEC §10；需修订先改 SPEC。
- [x] **T7.2 验收汇报**：按 SPEC §9 逐条给出通过/未覆盖结论与证据摘要。
