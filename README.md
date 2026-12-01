# C_Runtime (XyCRT) — XyOS 裸机 C 运行时（静态库）

纯裸机、**零依赖**的 C 运行时静态库：不链接任何宿主 CRT/libc，可直接链入
UEFI 驱动 / 内核 / bootloader。对外产物为 `bin/C_Runtime.lib`。

## 源文件

| 文件 | 作用 |
|------|------|
| `printf.c` / `bin/include/printf.h` | 格式化输出（printf 家族） |
| `CRT.cpp` / `bin/include/CRT.h`  | 启动流程、全局构造/析构、基础封装 |
| `Asm.asm` | x64 MASM 底层实现：memset/memcpy/memmove/memcmp/strlen/strcmp/strncmp/strcpy/strncpy/strstr/strchr 及 `__chkstk` |

> 内存/字符串函数用汇编实现，是为了绕开 MSVC 的 intrinsic 展开与 CRT 依赖，
> 保证符号必定存在且不自我递归。

## 依赖

- **Visual Studio 2026**（MSVC v145 工具集，含 `ml64.exe`）
- **CMake 3.25+**

## 在 XyOS 运行时体系中的位置

XyCRT 是**最底层、零依赖**的库，其它运行时模块都建立在它之上：

```
XyCRT (本库, 最底层)
 ├─ 被 XyCPPRT (C++_Runtime) 依赖 —— 提供 CRT.h
 ├─ 被 XyDDK  (xyoskrnlLib)  依赖 —— 提供 CRT.h（memcmp）
 └─ 被 xymemory (堆管理器)    依赖
```

因此**请先克隆/构建本库**，再处理其它模块：

```powershell
git clone https://github.com/QQ1073942448/xycruntime.git     # ① 本库（先）
git clone https://github.com/QQ1073942448/xycppruntime.git   # ② XyCPPRT
git clone https://github.com/QQ1073942448/xyoskrnllib.git    # ③ XyDDK
```

## 构建 / 生成 slnx

**方式一 — 只生成解决方案：**

```bat
cmake --preset vs2026
```

→ 生成 `build/C_Runtime.slnx`，用 Visual Studio 2026 打开即可（Debug / Release 均可编译）。

**方式二 — 一条命令：配置 + 编译（推荐）：**

```bat
cmake --workflow --preset release   :: -> bin/C_Runtime.lib（Release）
cmake --workflow --preset debug     :: -> bin/C_Runtime.lib（Debug）
```

> 注意：直接 `cmake --build --preset release` 之前必须先 `cmake --preset vs2026`
> 完成配置，否则会报 “not a CMake build directory (missing CMakeCache.txt)”。
> 用上面的 `--workflow` 预设可自动完成配置+构建，避免这一步。

## 说明

- 优化等级由 CMake 按配置决定（Debug=`/Od`+`/RTC1`，Release=`/O2`），
  避免两者混用导致的 `D8016: "/O2" 和 "/RTC1" 不兼容`。

## 版权

Copyright (c) XyOS Core Team. All rights reserved.（见 `LICENSE`）