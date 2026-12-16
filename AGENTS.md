# AGENTS.md — runasx

权威设计见 `SPEC.md`。实现与改动不得违反以下约束：

1. 身份权威来源只能是本地系统文件（优先 `/data/system/packages.list`）；禁止 `dumpsys` / binder PMS；本版不读 `/proc`。
2. 不进入 `u:r:run-as:s0` 域。SELinux 上下文必须由 `seinfo` + 最终 uid 经 libselinux（`selinux_android_setcontext`）构造；category 按最终 uid 推导，真实 seapp_contexts 规则优先，不伪造。
3. 降权顺序固定：构造/设置 SELinux 上下文（仍为 root）→ `setgroups` → 丢弃 capability bounding set → `setresgid` → `setresuid` → `execve`；无提权回程。
4. 非 root 调用不预先拒绝，让降权步骤自然失败，并按 SPEC 第 6 节把当前身份与目标身份打印到 stderr。
5. 系统共享 uid（< 10000）不套 `userId * 100000` 偏移；普通 app 才套。组名以 AOSP `private/android_filesystem_config.h` 为权威来源。
6. libselinux 按 ABI 静态链接、自包含；NDK `ANDROID_PLATFORM=android-24`；四 ABI。
7. packages.list 解析需容错字段变化；不解析 packages.xml（ABX 风险）。
8. CI：push 出 Artifact；tag / `workflow_dispatch` 出 Release。
9. 未来特性（alias 映射、/proc 快路径、Magisk policy）本版不实现。
10. 正向约束与反向约束并存且一方足够强时，删除冗余的一方。
11. 实现细节若可唯一确定应然做法，自行决定；拿不定主意的再讨论。
