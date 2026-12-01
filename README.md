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
- **CMake 3.20+**

## 构建 / 生成 slnx

```bat
cmake --preset vs2026            :: 生成 build/C_Runtime.slnx
cmake --build --preset release   :: 产出 bin/C_Runtime.lib
```

用 Visual Studio 2026 打开 `build/C_Runtime.slnx` 即可浏览/编辑/编译。

## 版权

Copyright (c) XyOS Core Team. All rights reserved.（见 `LICENSE`）