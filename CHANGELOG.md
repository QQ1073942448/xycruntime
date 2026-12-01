# 变更日志 / Changelog

本项目的所有重要变更都记录在此文件中。
格式参考 [Keep a Changelog](https://keepachangelog.com/zh-CN/1.1.0/)，
版本号遵循 [语义化版本](https://semver.org/lang/zh-CN/)。

---

## [未发布]

### 新增

- **`strncpy`：带长度上限的字符串拷贝**（`Asm.asm` / `MemPortable.c` 双实现）
  - 语义与 C 标准 / MSVC 完全一致：`strlen(src) < n` 时用 '\0' 把 dest 补满
    n 个字节；`strlen(src) >= n` 时只拷 n 个字节、**不写结尾 '\0'**；
    `n == 0` 时一个字节都不写（dest 可以是无效指针）。
  - `Asm.asm`：拷贝段逐字节写，`dec r10` 归零即停；源串提前结束时用
    `rep stosb` 把剩余配额补成 '\0'，全程只用易失寄存器与 RDI/RSI。
  - `MemPortable.c`：两段式循环（拷贝段 + 填充段），并挂 `XYCRT_NO_RECURSE`，
    防止填充段被 GCC 的 tree-loop-distribute-patterns 改写成对 `memset` 的调用。
  - 同步加入 `CRT.h` / `bin/include/CRT.h` 声明与 `C_Runtime.def` 导出表。
  - 自测新增 12 条断言：返回值、补零、截断、`n=0`、恰好 n 字节不越界。

### 修复

- **`printf.c`：补齐 `%a` / `%r` 转换符** —— 内核日志与终端输出"全是 a"的根因。
  - 上游 tiny printf 不认识 `%a`，会落到 `default:` 分支把转换符字符**原样输出**
    并且**不消费对应的 varargs 参数**：`"  %-10a - %a"` 因此打印成 `a - a`，
    而且从这一处起后面所有占位符都会读到错位的参数（`%d`/`%u` 打出栈上垃圾值）。
  - `%a`：8 位 ANSI/UTF-8 字节流字符串，与 `XyWdk\include\xyos_inline.h` 的
    内核约定一致（当前与 `%s` 实现相同，但保留独立语义，便于将来把 `%s`
    改为 16 位宽字符）。
  - `%r`：UEFI `EFI_STATUS`（`UINTN`），按指针宽度输出十六进制，形如
    `0x800000000000000e`。
  - `%a` / `%s` 遇到空指针时输出 `(null)`，不再去解引用地址 0 ——
    日志函数在异常路径上被调用时不能反过来把内核打挂。
- **`tests/crt_smoke.cpp`**：新增 `%a` / `%r` 回归用例，包含"空指针降级"与
  "转换符必须消费参数、后续占位符不错位"两条关键断言。

> **升级提示**：本次改动位于 `printf.c`，必须重新构建 `bin\C_Runtime.lib`
> （`msbuild C_Runtime.vcxproj /p:Configuration=Release /p:Platform=x64` 或
> `cmake --build --preset msvc-static-release`），再重新链接 XyOs 各模块，
> 否则运行时仍然是旧实现。

---

## [1.0.0] - 2026-10-26

首个正式版本。XyCRT 从一个"能编过就行"的内部静态库，升级为**可对外发布、
可被任意裸内核复用的纯 C 运行时库**。

### 新增

- **跨平台 CMake 构建系统**（`CMakeLists.txt` + `CMakePresets.json`）
  - 一键产出静态库：`cmake --build --preset msvc-static-release` → `bin\C_Runtime.lib`
  - 一键产出动态库：`cmake --build --preset msvc-shared-release` → `bin\C_Runtime.dll`
  - 新增 `XYCRT_BUILD_SHARED` 选项，默认 `OFF`（裸机嵌入式以静态库为主）
  - 新增 `XYCRT_USE_PORTABLE_MEM` 选项，强制使用 C 可移植实现以校验正确性
  - 构建产物目录固定为 `bin/`，与 XyOs 各模块 `.inf` 的硬编码路径保持一致
- **`MemPortable.c`：内存/字符串层的可移植 C 实现**
  - 让 GCC / Clang / 任意非 MSVC 工具链也能完整使用本库，真正实现"跨平台"
  - 10 个函数全部实现，并做三层防自我递归处理
    （`-fno-builtin`、GCC `optimize("no-tree-loop-distribute-patterns")`、
    刻意避开"库函数惯用循环形状"）
  - 不假设任何对齐要求，不使用 SSE，奇地址安全
- **`DllEntry.c`：DLL 专用启动入口**
  - 提供 `_DllMainCRTStartup`，在 `DLL_PROCESS_ATTACH` 时调用
    `CallGlobalConstructors()`，使 DLL 能在 `/NODEFAULTLIB` 下正常加载
- **`C_Runtime.def`：DLL 导出表**
  - 集中声明 19 个对外符号，相当于一份 ABI 契约清单；
    减少对头文件的 `__declspec(dllexport)` 污染，静态库用户完全无感
- **`_purecall` 实现**（`CRT.cpp`）
  - 纯虚函数被误调用时不再跳到空地址；先尝试经由 `printf_` 输出诊断信息，
    再进入不可恢复的停机循环，便于定位 C++ 对象生命周期错误
- **`CallGlobalConstructors()` 三工具链支持**
  - MSVC 下用 `__xc_a` / `__xc_z` 链接器符号遍历 `.CRT$XC*` 段；
  - MinGW-w64（Windows / EFI 的 PE-COFF）下遍历 `.ctors` 表；
  - 其余 ELF 平台（Linux、裸机交叉工具链）用 `__init_array_start` / `__init_array_end`；
  - 三支互斥编译，同一份源码在 MSVC / MinGW / ELF 上都能正确执行全局构造
- **`tests/crt_smoke.cpp`：GCC / Clang 冒烟测试**
  - 用 C++ 编译、以 `extern "C"` 调用本库，因此能真实检验
    `CallGlobalConstructors()` 是否执行了全局构造函数
  - 输出刻意使用 `fputs` / `fputc` 而非 `printf`：`printf.h` 会把 `printf`
    宏重定向到 `printf_`，而 `printf_` 最终落在裸机弱符号 `_putchar()` 上
  - 配套 `mingw-test` 预设与 CTest 集成，`-Wl,--allow-multiple-definition`
    用于化解本库自带 `atexit` 与 MinGW `crt2.o` 的同名冲突
- **`mingw-static` / `mingw-release` 预设**
  - Windows 上没有 `make`，`gcc-release`（`Unix Makefiles`）无法运行；
    新增 `MinGW Makefiles` 版本，编译选项与 `gcc-release` 完全一致
- **`Doxyfile`**：API 文档生成配置（输出 `docs/html`）
- **`README.md`**：项目定位、逐文件作用表、编译指引、移植清单、编码约定、验证记录
- **`.gitignore`**：排除中间目录与二进制产物，同时**保留 `bin/include`**
- **`tests/crt_selftest.c`：功能自测程序**
  - 60 余条断言覆盖 11 个内存/字符串函数：越界写保护、`n=0`、奇地址非对齐、
    `memmove` 双向重叠、`memcmp` 符号语义、`strstr` 回溯匹配与空 needle、
    `strchr` 查找结尾 `'\0'`、`__chkstk` 大栈帧探测等
  - 同一份用例可分别链接 `Asm.asm` 与 `MemPortable.c` 两条实现路径，
    用于证明二者行为完全一致
  - 采用**零 CRT 链接**（`/NODEFAULTLIB /ENTRY:xycrt_test_entry`），
    输出走 `kernel32!WriteFile`，与被测代码彻底解耦，不会出现
    `LNK2005: atexit / _purecall` 之类的符号冲突
- **`XYCRT_BUILD_TESTS` 选项 + CTest 集成**（默认 `OFF`）
  - `cmake --preset msvc-test-asm` / `msvc-test-portable` → 构建 → `ctest --preset ...`
  - 自测模式下 `C_Runtime` 产物改落 `build/<预设>/lib`，防止跑测试时
    把 `bin\C_Runtime.lib` 换成可移植版本、污染 XyOs 实际链接的产物

### 变更

- **全项目注释重写为中文 Doxygen 注释**
  - 每个文件都有文件级 `@file / @brief / @details`，说明"这个文件是干什么的"
  - 每个函数都有 `@brief / @param / @return / @note`，
    并额外说明**"为什么必须这么做"**（而不是只描述"做了什么"）
  - `Asm.asm` 增加 60 行文件头设计说明：为什么内存层必须用汇编
    （绕开 MSVC intrinsic 展开、保证语义可审计、裸机确定性与性能）、
    x64 ABI 约束（`cld` 清方向标志、不修改非易失寄存器、不使用 SSE/XMM、
    不假设 16 字节对齐）
- **统一文件编码为「带签名 UTF-8」（UTF-8 with BOM）**
  - 原 `Asm.asm` 为 GBK 无 BOM，其余文件混用；现统一为 UTF-8 BOM + CRLF
  - **例外**：`Asm.asm` 保持 UTF-8 **无 BOM**——`ml64.exe` 不跳过 BOM，
    带 BOM 会直接 `error A2044: invalid character in file`。
    该限制已在 `Asm.asm` 与 `CRT.h` 中明确注明
  - 统一 CRLF 行尾，与原工程风格一致，避免整仓库"全文件改动"
- **`CRT.h` 重构**
  - 新增版本宏：`XYCRT_VERSION_MAJOR/MINOR/PATCH` 与 `XYCRT_VERSION_STRING "1.0.0"`
  - `size_t` 改为条件定义（不重复定义宿主已提供的类型）
  - 调用约定宏 `XYCRT_CDECL`，兼容 MSVC 与非 MSVC
  - 新增 `_purecall` 声明
  - 补充"库的定位 / 三层结构 / 输出出口 / 如何集成"的文件级说明
- **`printf.c` / `printf.h` 注释全面中文化**，保留上游 MIT 版权声明原文
- **`C_Runtime.def` 导出策略调整**：DLL 导入库改名为 `C_Runtime_import.lib`，
  避免覆盖 XyOs 硬编码链接的裸机静态库 `bin\C_Runtime.lib`

### 修复

- 修复 DLL 构建时 `LNK2005: atexit 已经在 LIBCMT.lib(utility.obj) 中定义`
  —— 通过 `target_link_options(/NODEFAULTLIB)` 隔离宿主 CRT
- 修复随后的 `LNK2001: 无法解析的外部符号 _DllMainCRTStartup`
  —— 通过 `DllEntry.c` 自实现启动入口
- 修复 MASM 汇编被 MSVC 编译选项污染的问题
  —— `target_compile_options` 增加 `$<COMPILE_LANGUAGE:C>` / `$<COMPILE_LANGUAGE:CXX>`
  限定，否则 `ml64.exe` 会收到 `/O2`、`/MT` 等无效选项并产生一屏 `A4018/A4008` 警告
- 修复 **GCC 路径下 `CallGlobalConstructors()` 链接失败**
  —— 原实现无条件引用 `__init_array_start` / `__init_array_end`，这是 ELF 链接脚本
  约定，PE/COFF（Windows、EFI）上根本不存在，链接期直接 `undefined reference`
- 修复 **MinGW 的 `.ctors` 表遍历越界**
  —— PE 链接脚本只定义 `__CTOR_LIST__`，**没有 `__CTOR_END__` 符号**。
  实测表布局为 `[-1][构造函数…][0]`，改为从 `__CTOR_LIST__ + 1` 起遍历、
  遇 `0` 或 `-1` 停止
- 修正 `CallGlobalConstructors()` 中 MSVC 分支的多余解引用：
  `(**pf)()` → `(*pf)()`（函数指针数组元素本身即函数指针，解引用两次是错的）

### 已知限制

- `Asm.asm` 为 MASM 专用，仅 MSVC 可用；其它工具链请走 `MemPortable.c`
- 当前汇编实现针对 **x64**（Microsoft x64 calling convention）。
  32 位 x86（`__cdecl` 栈传参）与 ARM64 需要各自的汇编版本或改用
  `MemPortable.c`
- 链接 DLL 时会出现 `LNK4210: 存在 .CRT 节` 警告，属**预期行为**
  （本库故意遍历 `.CRT$XC*` 段以执行全局构造），不影响功能
- `gcc-release` 预设在 Windows 上无法直接运行（它使用 `Unix Makefiles` 生成器，
  需要 `make`）；Windows 请改用 `mingw-static` / `mingw-test`，编译选项完全一致
- `_purecall` 是 MSVC 专有符号，GCC 的等价物是 `__cxa_pure_virtual`；
  GCC 工具链下不提供 `_purecall` 属预期行为

### 验证

| 项目 | 结果 |
| --- | --- |
| `msvc-static` 构建 | 通过，`bin\C_Runtime.lib`（40704 字节） |
| 静态库公开符号清点（`dumpbin /linkermember:1`） | 28 个符号齐全 |
| `msvc-shared` 构建 | 通过，`bin\C_Runtime.dll`，`dumpbin /exports` 验证 19 个导出 |
| `msvc-portable-check` 构建 | 通过 |
| 功能自测（汇编实现，`/NODEFAULTLIB` 零 CRT 链接） | 60+ 条断言全部通过，退出码 0 |
| 功能自测（可移植实现，同一套用例） | 60+ 条断言全部通过，退出码 0 |
| `mingw-static` + `mingw-release`（GCC 13.1.0） | 通过，零告警，`bin\libC_Runtime.a`（16312 字节） |
| GCC 冒烟测试（`tests/crt_smoke.cpp` + `.ctors` 断言） | 全部通过，退出码 0 |
| `ctest --preset mingw-test` | 1/1 通过 |

---

## 历史

1.0.0 之前，本项目只作为 XyOs 内核的内部静态库存在：
`Asm.asm` + `CRT.cpp` + `printf.c` 三个源文件配一个 `C_Runtime.vcxproj`，
无文档、无跨平台构建、无版本号。1.0.0 是其首次对外发布。