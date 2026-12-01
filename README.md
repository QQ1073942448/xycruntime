# XyCRT —— XyOs 裸机 C 运行时库

> **这是一个"纯" C 运行时库：不依赖任何操作系统，也不依赖任何宿主 CRT。**
> 它为 [XyOs](https://github.com/) 内核提供可靠、可审计的 C 语言运行支撑；
> 由于零依赖，同样可以直接被任何裸内核（UEFI 应用、自制 bootloader、
> 嵌入式 RTOS、甚至 Linux 内核模块）复用。

当前版本：**1.0.0**（详见 [CHANGELOG.md](CHANGELOG.md)）

---

## 1. 为什么需要这个库

XyOs 是一个自研内核。内核入口代码是用 C / C++ 写的，但此时**还没有任何操作系统**：

- 编译器（MSVC / GCC / Clang）在优化后会**自动生成**对 `memset`、`memcpy`、
  `memmove`、`strlen` 等函数的调用（例如结构体整体赋值、大块局部变量初始化、
  循环向量化）。这些符号在裸机环境下**没人提供**，链接阶段直接 `LNK2019` /
  `undefined reference`；
- C++ 的全局对象需要在 `main` 之前构造，编译器为此生成 `.CRT$XC*` 段和
  对 `atexit` 的调用；
- 纯虚函数被误调用时需要 `_purecall` 兜底，否则跳到空地址；
- 大栈帧（> 4KB）在 x64 上会调用 `__chkstk` 做栈探测，否则可能跨越未提交页
  直接蓝屏 / 三重故障；
- 内核要打印调试信息，但 `printf` 的"输出"在内核里根本不是 stdout。

XyCRT 就是把这些"编译器认为天经地义存在、但裸机下并不存在"的东西，用**不依赖
任何外部环境的方式**补齐。它被设计成**可以直接 `/NODEFAULTLIB` 链接**：
库里的每个符号都自成体系，不会偷偷去调宿主 libc。

---

## 2. 每个文件是干什么的

| 文件 | 作用 | 关键点 |
| --- | --- | --- |
| `Asm.asm` | **内存/字符串层的 MSVC 实现**（12 个函数） | MASM 手写汇编。用途见下方"为什么必须用汇编" |
| `MemPortable.c` | **内存/字符串层的可移植 C 实现**（同样 11 个函数 + 无 `__chkstk`） | 给 GCC / Clang / 非 MSVC 工具链用；MSVC 构建时不参与编译 |
| `CRT.cpp` | C++ 运行时支撑层：`CallGlobalConstructors()`、`atexit()`、`_purecall()`、`_putchar()`、`_fltused` | 全局构造函数遍历分三支：MSVC 走 `.CRT$XC*`、MinGW 走 PE 的 `.ctors`、其余走 ELF 的 `.init_array` |
| `printf.c` | 微型 `printf` 族：`printf_` / `vprintf_` / `sprintf_` / `snprintf_` / `vsnprintf_` / `fctprintf` | 输出出口只有一个 `_putchar` 或用户回调，不含设备驱动 |
| `DllEntry.c` | 仅 DLL 构建使用：提供 `_DllMainCRTStartup` | 因为 DLL 用 `/NODEFAULTLIB`，没有启动代码，必须自己给 |
| `C_Runtime.def` | DLL 导出表（20 个符号） | 相当于一份对外 ABI 清单，改导出集合不用改源码 |
| `bin/include/CRT.h` | **对外唯一入口头文件** | 版本宏、`size_t` 兜底定义、全部 API 的 Doxygen 注释 |
| `bin/include/printf.h` | `printf` 族声明 | 保留上游 Marco Paland 的 MIT 声明 |
| `CMakeLists.txt` | 跨平台构建脚本 | 一键出 `lib` 或 `dll`；MSVC 走 `Asm.asm`，其它走 `MemPortable.c` |
| `CMakePresets.json` | 开箱即用的构建预设 | 静态库 / 动态库 / 可移植实现校验 / MinGW 与 GCC |
| `tests/crt_selftest.c` | **MSVC 零 CRT 功能自测**（70+ 断言） | 用 `/NODEFAULTLIB` 断宿主管线，直接调 `kernel32` 输出，测到的必然是库本体 |
| `tests/crt_smoke.cpp` | **GCC/Clang 冒烟测试** | 用 C++ 编译、`extern "C"` 调用，顺带验证 `.ctors` 构造函数表 |
| `C_Runtime.vcxproj` / `.sln` | 原有 Visual Studio 工程 | 保持可用，供 VS 内直接 F7 |
| `bin/` | **产物目录（约定不可改）** | XyOs 各模块 `.inf` 里硬编码了 `bin\C_Runtime.lib` 与 `bin\include` |
| `README.md` / `CHANGELOG.md` / `LICENSE` / `Doxyfile` | 说明、发布日志、许可证、API 文档配置 | — |

### 2.1 为什么内存/字符串层要用汇编（`Asm.asm`）

这不是"为了炫技"，而是三个硬性需求：

1. **绕开 MSVC 的 intrinsic 内建展开。**
   MSVC 在 `/O2 /Oi` 下会把 `memset(x, 0, n)`、`strlen(s)` 直接展开成内联
   SSE 指令，或替换成对 CRT 库的调用。对**库的实现者自己**来说这是致命的：
   我们自己就是 `memset`，编译器却把它换成了"另一个 memset"，形成
   **无限递归**。手写汇编是唯一能 100% 保证"你写什么，机器就执行什么"的手段。

2. **保证语义精确、可审计。**
   例如 `memmove` 必须处理两个方向的重叠、`memcmp` 必须返回"符号有意义"的
   差值、`strstr` 必须能回溯匹配。汇编版对这些细节逐条控制，没有"编译器可能
   按标准 N1570 7.24.4 的宽松措辞改成别的行为"的余地。

3. **裸机下的确定性与性能。**
   能用 `rep stosb` / `rep movsb` / `repe cmpsb` 这种硬件批量指令就用，
   并且**全程不使用 SSE 寄存器**（不碰 XMM、不假设 16 字节对齐）：
   裸机早期页表可能还没映射全部内存，ACPI 表里的字符串起始地址常常不是
   16 字节对齐，一旦用 `movdqa` 就会 `#GP` 崩溃。

汇编实现还额外遵守两条 x64 ABI 细节：**进入时用 `cld` 清方向标志**（保证
`rep` 系列按地址递增方向工作，不受调用方残留 DF 影响），并且**不修改任何
非易失寄存器**（`rbx/rbp/rdi/rsi/r12-r15`），因为它们由调用方负责保存。

### 2.2 为什么还需要 `MemPortable.c`

`Asm.asm` 是 MASM 专用语法，GCC / Clang 无法汇编。而本库的定位是"任何裸内核
都能用"，所以必须有一条标准 C 的等价实现路径：

- **MSVC 构建** → 用 `Asm.asm`（性能与精确性优先）；
- **GCC / Clang / 其它构建** → 用 `MemPortable.c`。

两条路径导出的符号名、参数、返回值、副作用**完全一致**，上层代码无需任何条件
编译。`MemPortable.c` 里对每个函数都做了**防自我递归**处理（`-fno-builtin` +
GCC 的 `optimize("no-tree-loop-distribute-patterns")` + 刻意避开"库函数惯用
循环形状"三层手段），否则 `-O2` 下 `memset` 会调用自己。

---

## 3. 对外 API

### 3.1 内存 / 字符串层（`CRT.h`）

```c
void*  memset (void* dst, int c, size_t n);
void*  memcpy (void* dst, const void* src, size_t n);
void*  memmove(void* dst, const void* src, size_t n);
int    memcmp (const void* s1, const void* s2, size_t n);
size_t strlen (const char* s);
int    strcmp (const char* s1, const char* s2);
int    strncmp(const char* s1, const char* s2, size_t n);
char*  strcpy (char* dest, const char* src);
char*  strncpy(char* dest, const char* src, size_t n);
char*  strstr (const char* str, const char* substr);
char*  strchr (const char* s, int c);
```

### 3.2 C++ 运行时支撑层

```c
void CallGlobalConstructors(void);   /* 遍历 .CRT$XC* 段，执行全局对象构造 */
int  atexit(void (*func)(void));     /* 注册退出钩子（裸机不退出，仅满足链接与语义） */
int  _purecall(void);                /* 纯虚函数误调用的兜底 */
void _putchar(char character);       /* printf 族的唯一输出出口，由使用者实现 */
```

### 3.3 格式化输出层（`printf.h`）

```c
int printf_ (const char* format, ...);
int vprintf_(const char* format, va_list va);
int sprintf_(char* buffer, const char* format, ...);
int snprintf_(char* buffer, size_t count, const char* format, ...);
int vsnprintf_(char* buffer, size_t count, const char* format, va_list va);
int fctprintf(void (*out)(char character, void* arg), void* arg, const char* format, ...);
```

> 注意：带下划线后缀是本库的命名约定，用于和宿主 `printf` 明确区分，
> 避免在"既链接本库又链接宿主 CRT"的场景下撞名。

---

## 4. 快速开始：编译成静态库（推荐，裸机主用）

```cmd
:: 1) 静态库（默认，产物 bin\C_Runtime.lib）
cmake --preset msvc-static
cmake --build --preset msvc-static-release

:: 2) 动态库（产物 bin\C_Runtime.dll + bin\C_Runtime_import.lib）
cmake --preset msvc-shared
cmake --build --preset msvc-shared-release

:: 3) 校验可移植实现（强制用 MemPortable.c 代替 Asm.asm）
cmake --preset msvc-portable-check
cmake --build --preset msvc-portable-check

:: 4) GCC / 其它 ELF 平台（产物 bin/libC_Runtime.a）
::    Windows + MinGW-w64：用 MinGW Makefiles 生成器
cmake --preset mingw-static
cmake --build --preset mingw-release

::    Linux / 裸机交叉编译：用 Unix Makefiles 生成器
cmake --preset gcc-release
cmake --build --preset gcc-release
```

不使用预设也可以：

```cmd
cmake -S . -B build -G "Visual Studio 18 2026" -A x64
cmake --build build --config Release
```

### 4.1 预设与产物一览

| 预设 | 库类型 | 内存层实现 | 产物 |
| --- | --- | --- | --- |
| `msvc-static` | STATIC | `Asm.asm` | `bin\C_Runtime.lib` |
| `msvc-shared` | SHARED | `Asm.asm` | `bin\C_Runtime.dll`、`bin\C_Runtime_import.lib`、`bin\C_Runtime_import.exp` |
| `msvc-portable-check` | STATIC | `MemPortable.c` | `bin\C_Runtime.lib` |
| `gcc-release` | STATIC | `MemPortable.c` | `bin\libC_Runtime.a`（需 `Unix Makefiles`，即 Linux / 交叉编译环境） |
| `mingw-static` | STATIC | `MemPortable.c` | `bin\libC_Runtime.a`（`MinGW Makefiles`，Windows 上用 MinGW-w64 GCC） |
| `msvc-test-asm` | STATIC + 自测程序 | `Asm.asm` | `build\msvc-test-asm\lib\C_Runtime.lib`、`tests\bin\xycrt_selftest.exe` |
| `msvc-test-portable` | STATIC + 自测程序 | `MemPortable.c` | `build\msvc-test-portable\lib\C_Runtime.lib`、`tests\bin\xycrt_selftest.exe` |
| `mingw-test` | STATIC + 冒烟测试 | `MemPortable.c` | `build\mingw-test\lib\libC_Runtime.a`、`tests\bin\xycrt_smoke.exe` |

> **Windows 上 `gcc-release` 跑不起来？** 它固定使用 `Unix Makefiles` 生成器，
> 需要 `make`。Windows 下请改用 `mingw-static` / `mingw-test`（`MinGW Makefiles`），
> 两者编译器与编译选项完全一致，只是生成器不同。

> **为什么 DLL 的导入库叫 `C_Runtime_import.lib` 而不是 `C_Runtime.lib`？**
> 因为 `bin\C_Runtime.lib` 是 XyOs 全部模块硬编码链接的**裸机静态库**。
> 如果 DLL 构建把同名导入库写进去，所有内核模块会瞬间链接到一个
> "需要 C_Runtime.dll" 的导入 stub 上，裸机根本加载不了。改名是必须的。

> **为什么 DLL 要加 `/NODEFAULTLIB` 并自带 `_DllMainCRTStartup`？**
> 本库自己实现了 `atexit`，与 `LIBCMT.lib(utility.obj)` 冲突（`LNK2005`）；
> 加 `/NODEFAULTLIB` 后又失去启动代码（`LNK2001: _DllMainCRTStartup`），
> 所以在 `DllEntry.c` 里自己提供入口，并在 `DLL_PROCESS_ATTACH` 时调用
> `CallGlobalConstructors()`。链接时出现的 `LNK4210: 存在 .CRT 节` 是**预期**
> 的——本库正是故意去遍历 `.CRT$XC*` 段。

### 4.2 功能自测（CTest）

`tests/crt_selftest.c` 用 70 余条断言分别验证两条内存/字符串实现路径
（`Asm.asm` 与 `MemPortable.c`），确保二者行为完全一致。它采用**零 CRT 链接**
（`/NODEFAULTLIB /ENTRY:xycrt_test_entry`），输出通道直接调用 `kernel32` 的
`WriteFile`——这样 `atexit`、`_purecall`、`strlen` 就不会和宿主系统库撞名，
测到的必然是库里的实现。

| 预设 | 工具链 | 被测实现 |
| --- | --- | --- |
| `msvc-test-asm` | MSVC | 链接 `Asm.asm` 版本的 `C_Runtime.lib` |
| `msvc-test-portable` | MSVC | 同一套用例，改链 `MemPortable.c` 版本 |
| `mingw-test` | MinGW-w64 GCC | `tests/crt_smoke.cpp` 链接 `MemPortable.c` 版本，并校验 `.ctors` 构造函数表 |

```bat
cmake --preset msvc-test-asm
cmake --build --preset msvc-test-asm-release
ctest --preset msvc-test-asm
```

通过时输出：

```
1/1 Test #1: xycrt_selftest ...................   Passed    0.01 sec
100% tests passed, 0 tests failed out of 1
```

也可以直接跑 `tests\bin\xycrt_selftest.exe`：正常打印 `OK fail=0 >` 并返回 0，
失败打印 `FAIL id=... >` 并返回失败条数。

GCC 侧换一个测试程序（宿主环境正常链接，不再零 CRT）：

```bat
cmake --preset mingw-test
cmake --build --preset mingw-test-release
ctest --preset mingw-test
```

`tests/crt_smoke.cpp` 用 C++ 编译、以 `extern "C"` 调用本库，因此额外覆盖了
`CallGlobalConstructors()` 的真实行为：它定义了一个全局对象，调用后断言
计数器已递增，再调用一次断言不会重复遗漏。测试输出刻意使用 `fputs`/`fputc`
而不是 `printf`——`printf.h` 会把 `printf` 宏重定向到 `printf_`，而 `printf_` 最终
落在裸机弱符号 `_putchar()` 上，在宿主环境里不会产生任何可见输出。

> **为什么 MinGW 链接 `xycrt_smoke` 要加 `-Wl,--allow-multiple-definition`？**
> 本库自带 `atexit`（裸机没有 CRT 帮忙登记析构，必须自己实现），而 MinGW 的
> `crt2.o` 也自带一份 `atexit` 包装，两者同名。托管宿主里让 CRT 的那份生效即可，
> 因此允许重复定义，而不是去改动库的裸机语义。

> **为什么自测模式下库产物不落在 `bin\`？**
> `XYCRT_BUILD_TESTS=ON` 时 `CMakeLists.txt` 会把 `C_Runtime` 的输出目录改到
> `build/<预设>/lib`。否则跑一次可移植实现的测试，`bin\C_Runtime.lib` 就会被
> 换成可移植版本，悄悄改变 XyOs 实际链接的产物。

> **为什么 `CMakeLists.txt` 里 `/GS-` 要写成 `SHELL:/GS-`？**
> 直接写 `/GS-` 会被 CMake 翻译成 `<BufferSecurityCheck></BufferSecurityCheck>`
> 空元素，MSBuild 当成"未设置"而回落到默认 `/GS`，导致链接期缺
> `__security_check_cookie` / `__GSHandlerCheck`。加 `SHELL:` 前缀后原样进入
> `AdditionalOptions`，排在属性开关之后才真正生效。
---

## 5. 集成到 XyOs（以及任何裸内核）

三步即可：

1. **头文件**：把 `bin\include` 加入包含路径。

   ```inf
   [BuildOptions]
     MSFT:*_*_X64_CC_FLAGS = /I"...\C_Runtime\bin\include" /NODEFAULTLIB ...
   ```

2. **链接本库**：

   ```inf
   [BuildOptions]
     MSFT:*_*_X64_DLINK_FLAGS = /NODEFAULTLIB ... "...\C_Runtime\bin\C_Runtime.lib" ...
   ```

3. **提供输出出口**（可选，只有用 `printf_` 时才需要）：

   ```c
   #include "CRT.h"
   #include "printf.h"

   void _putchar(char c) { XySerialWriteByte(c); }   /* 串口、帧缓冲、调试端口随你 */

   void XyKernelMain(void)
   {
       CallGlobalConstructors();     /* 先跑全局构造函数 */
       printf_("XyOs %s ready\n", XYCRT_VERSION_STRING);
   }
   ```

### 5.1 移植到其它裸内核的检查清单

- [ ] 目标架构是 x64 且用 MSVC → 直接可用；**非 MSVC 或非 x64** → 用
      `MemPortable.c` 路径（`cmake -DXYCRT_USE_PORTABLE_MEM=ON` 或直接
      `gcc -ffreestanding -fno-builtin`）；
- [ ] 编译期关掉宿主 CRT：`/NODEFAULTLIB`（MSVC）或 `-nostdlib -ffreestanding`（GCC）；
- [ ] 关掉栈保护：`/GS-` 或 `-fno-stack-protector`（裸机没有 `__stack_chk_fail`）；
- [ ] 关掉异常与 RTTI（C++ 部分）：`/EHs-c- /GR-` 或 `-fno-exceptions -fno-rtti`；
- [ ] 在入口处调用一次 `CallGlobalConstructors()`；
- [ ] 实现 `_putchar`（若使用 `printf_` 族）；
- [ ] 若目标不是 x64，`__chkstk` 需要自行提供（x86/x64 MSVC 特有）。

---

## 6. 编码约定

| 文件 | 编码 | 原因 |
| --- | --- | --- |
| 所有 `.c` / `.h` / `.cpp` / `.vcxproj` / `.sln` / `.def` / `CMakeLists.txt` / `CMakePresets.json` / `README.md` / `CHANGELOG.md` | **UTF-8 with BOM（带签名 UTF-8）+ CRLF** | 带签名（EF BB BF）能让 MSVC、VS、Notepad、Git 都正确识别为 UTF-8，不依赖系统代码页（本机为 936/GBK） |
| `Asm.asm` | **UTF-8 无 BOM + CRLF** | `ml64.exe` **不跳过 BOM**，带 BOM 会直接报 `error A2044: invalid character in file`。这是工具链硬限制，已在 `Asm.asm` 与 `CRT.h` 中注明 |
| `.gitignore` / `Doxyfile` | UTF-8 无 BOM（纯 ASCII） | Git 会把 BOM 当成 `.gitignore` 第一条规则的第一个字符；Doxygen 对 Doxyfile 的 BOM 兼容性不稳定 |

所有源文件均使用 **CRLF** 行尾（与原有工程一致，避免整个仓库出现"全文件改动"）。

换行转换由 `.gitattributes` **显式固定**，不依赖每台机器的 `core.autocrlf`
配置：仓库内部保存为 LF，检出到工作区一律为 CRLF。这样 clone 下来即是
CRLF，不会因为协作者的 Git 配置不同而出现整文件 diff。

> 提示：`Asm.asm` 的"无 BOM"是**刚性要求**。如果编辑器（或某些一键转码工具）
> 给它加上了 BOM，构建会立刻失败：`error A2044: invalid character in file`。

---

## 7. API 文档（Doxygen）

所有源文件都带有**中文 Doxygen 注释**：文件级 `@file/@brief/@details`、函数级
`@brief/@param/@return/@note`，并且对"为什么这么实现"逐条说明（而不是只描述
"做了什么"）。生成 HTML 文档：

```cmd
doxygen Doxyfile
:: 输出到 docs/html/index.html
```

---

## 8. 验证记录（1.0.0）

构建验证一（Visual Studio 2026 / MSVC 14.51 / CMake 4.3.3 / x64）：

| 项目 | 结果 |
| --- | --- |
| `msvc-static` 构建 | 通过，`bin\C_Runtime.lib`（40704 字节） |
| `bin\C_Runtime.lib` 符号清点（`dumpbin /linkermember:1`） | 28 个公开符号齐全 |
| `msvc-shared` 构建 | 通过，`bin\C_Runtime.dll`（20 个导出，`dumpbin /exports` 已验证） |
| `msvc-portable-check` 构建 | 通过（`MemPortable.c` 路径可用） |
| 功能自测（汇编实现，**零 CRT 链接** `/NODEFAULTLIB`） | 全部用例通过，退出码 0 |
| 功能自测（可移植实现，同一套用例） | 全部用例通过，退出码 0 |
| `ctest --preset msvc-test-asm` | 1/1 通过（`xycrt_selftest` 0.01s） |
| `ctest --preset msvc-test-portable` | 1/1 通过（`xycrt_selftest` 0.02s） |

构建验证二（MinGW-w64 GCC 13.1.0 / x86_64-posix-seh / CMake 4.3.3 / MinGW Makefiles）：

| 项目 | 结果 |
| --- | --- |
| `mingw-static` + `mingw-release` | 通过，零告警，`bin\libC_Runtime.a`（16312 字节） |
| `libC_Runtime.a` 符号清点（`nm`） | 24 个可链接符号齐全 |
| `mingw-test` 构建 | 通过，`tests\bin\xycrt_smoke.exe` |
| `ctest --preset mingw-test` | 1/1 通过（`xycrt_smoke` 0.01s，含构造函数表断言） |

功能自测覆盖 12 个函数、70+ 条断言：`memset` 越界检查与 `n=0`、`memcpy`/`memmove`
非对齐地址（偏移 1~7）、`memmove` 两个重叠方向、`memcmp` 符号语义与 `n=0`、
`strlen`/`strcmp`/`strncmp` 空前缀与截断、`strcpy` 不多写一个字节、
`strncpy` 补 '\0' / 截断不写 '\0' / `n=0` 不越界、
`strstr` 空 needle / needle 比 haystack 长 / 需要回溯匹配、`strchr` 查找结尾
`'\0'`、`__chkstk` 大栈帧探测。

> `gcc-release` 预设使用 `Unix Makefiles` 生成器，Windows 上没有 `make`，
> 故本机改以 `mingw-static`（`MinGW Makefiles`）验证同一套 GCC 编译选项；
> Linux 与裸机交叉编译环境直接使用 `gcc-release` 即可。

GCC 路径并非"能编过就算"，实测中因此发现了两个真实缺陷，均已修复：

1. **`CallGlobalConstructors()` 在 GCC 上引用不存在的段符号。**
   原实现无条件使用 `__init_array_start` / `__init_array_end`——这是 ELF 链接
   脚本约定，PE/COFF（Windows、EFI）上根本没有，链接期直接
   `undefined reference`。现改为三分支：MSVC 遍历 `.CRT$XC*`；MinGW 遍历 PE 的
   `.ctors`；其余（ELF、裸机交叉工具链）保留 `.init_array`。
2. **MinGW 的 `.ctors` 表没有 `__CTOR_END__` 符号。**
   `ld --verbose` 只定义 `__CTOR_LIST__`，首元素是 `-1` 标记。
   实测表布局为 `[-1][构造函数…][0]`，因此从 `__CTOR_LIST__ + 1` 起遍历，
   遇 `0` 或 `-1` 停止。（顺带修正了 MSVC 分支的多余解引用 `(**pf)()` → `(*pf)()`。）

`_purecall` / `vsprintf_` 在 GCC 上"缺失"是**预期**的：前者是 MSVC 专有符号，
GCC 的等价物是 `__cxa_pure_virtual`；后者本库头文件从未声明，无需提供。

---

## 9. 许可证

MIT License，见 [LICENSE](LICENSE)。

`printf.c` / `printf.h` 源自 Marco Paland 的
[printf](https://github.com/mpaland/printf)（MIT），版权声明保留在文件内。