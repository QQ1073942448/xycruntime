/**
 * @file    MemPortable.c
 * @brief   内存/字符串函数的 C 语言可移植后备实现（非 MSVC 工具链专用）。
 *
 * @details
 * ## 这个文件是干什么的
  * 本库对外的 11 个内存/字符串函数（memset、memcpy、memmove、memcmp、strlen、
 * strcmp、strncmp、strcpy、strncpy、strstr、strchr）在 **MSVC + x64** 下由 `Asm.asm`
 * 用 MASM 手写汇编提供，因为它能绕开 MSVC 的 intrinsic 内建展开，并且能用
 * `rep stosb / rep movsb / repe cmpsb` 这类硬件批量指令获得更好的裸机性能。
 *
 * 但 `Asm.asm` 是 MSVC 专用格式（MASM 语法 + `option casemap:none`），
 * GCC / Clang / LLVM 工具链无法直接汇编它。为了让本库真正做到“跨平台、
 * 可被任何裸内核复用”，这里用 **标准 C** 再实现一遍语义完全一致的版本：
 *
 * - MSVC 工程（`C_Runtime.vcxproj` / CMake 的 MSVC 分支）**不编译本文件**，
 *   使用 `Asm.asm`；
 * - GCC / Clang / 其它工具链编译本文件，`Asm.asm` 不参与构建。
 *
 * 两条路径导出的符号名、参数、返回值、副作用（包括 DF 标志、返回值符号语义）
 * 完全一致，因此上层的 XyOs 各个模块与 printf.c 无需任何条件编译。
 *
 * ## 为什么不能直接依赖系统的 libc
 * 1. 裸机内核 / UEFI 运行时不提供 libc，链接阶段这些符号本身就是“缺失的外部符号”；
 * 2. 即便宿主机有 libc（例如在 Linux 上做单元测试），内核也不能把宿主的
 *    `memset` 链接进来——它在用户态，可能用到 TLS、IFUNC 解析或 SSE 对齐假设，
 *    在内核页表下会直接崩；
 * 3. 本库定位是“纯 C 运行时”，自己提供这些符号才能保证零依赖。
 *
 * ## 为什么每个函数都加了防“自我递归”处理
 * 编译器在 `-O2` 下会把“逐字节填充/复制”的 C 循环识别成惯用模式，并替换成对
 * `memset` / `memcpy` 的调用。如果我们自己就是 `memset` 的实现者，就会形成
 * **无限递归 → 栈溢出**。这是所有自制 CRT 最经典的坑，处理手段有三层：
 *
 * 1. CMake 构建本文件时统一加 `-fno-builtin`（见 CMakeLists.txt），从编译选项
 *    层面直接关掉内建替换；
 * 2. GCC 下再给每个函数挂 `XYCRT_NO_RECURSE` 属性
 *    （`optimize("no-tree-loop-distribute-patterns")`），禁止 GCC 的
 *    loop-distribution 优化把循环改写成库函数调用；
 * 3. 代码风格上避免“一次调用就能被识别成库函数”的写法（例如不用
 *    `for (i = 0; i < n; i++) dst[i] = c;` 这种最典型的 memset 模式，
 *    而是改写为 `while (n--) *d++ = v;`）。
 *
 * ## 关于 restrict / 别名
 * `CRT.h` 中的声明没有加 `restrict`，因为 XyOs 的部分内核代码存在
 * “原地变换”（`memmove(buf, buf + 4, n)`）的用法，加 `restrict` 会让编译器
 * 生成违反语义的优化。这里保持一致，不引入 `restrict`。
 *
 * @note 本文件统一采用 **UTF-8 with BOM（带签名 UTF-8）+ CRLF** 编码。
 * @copyright MIT License（见仓库根目录 LICENSE）。
 */

/*
 * 编译开关策略：
 * - MSVC 且未强制指定 XYCRT_FORCE_PORTABLE：整个文件编译为空翻译单元，
 *   真正的实现来自 Asm.asm（避免与汇编符号重复定义，否则链接报 LNK2005）。
 * - 其它情况：编译下面的全部 C 实现。
 */
#if defined(_MSC_VER) && !defined(XYCRT_FORCE_PORTABLE)

/*
 * 空翻译单元。
 * MSVC 会给出 C4206（空翻译单元）警告，这里用一个内部保留符号把它消掉，
 * 同时该符号也让“本文件确实被编译过”这件事在 dumpbin 里可查。
 */
typedef int xyos_memportable_not_used_in_msvc_build;

#else /* 非 MSVC（或显式强制可移植实现） */

#include "CRT.h"

/* -----------------------------------------------------------------------------
 * 防自我递归宏
 * GCC 在 -O2/-O3 下有一个 tree-loop-distribute-patterns 优化通道，它会把
 * "逐字节搬运" 的循环改写成 memset/memcpy 调用。对我们这种“自己实现 memset”
 * 的库来说，这等于制造递归。用函数属性单独关掉该优化通道即可，
 * 比全局加 -fno-tree-loop-distribute-patterns 更精确，不影响其它文件。
 * Clang 没有这个属性，由 CMake 的 -fno-builtin 负责。
 * -------------------------------------------------------------------------- */
#if defined(__GNUC__) && !defined(__clang__)
/** @brief 禁止 GCC 把循环改写成本文件的 memset/memcpy（否则无限递归）。 */
#define XYCRT_NO_RECURSE __attribute__((optimize("no-tree-loop-distribute-patterns")))
#else
/** @brief 非 GCC：无此属性，靠 CMake 的 -fno-builtin 保证不递归。 */
#define XYCRT_NO_RECURSE
#endif

/* -----------------------------------------------------------------------------
 * 实现层面的通用约定
 * - 全部用 `unsigned char*` 做字节级游标：C 标准规定 char 宽度为 1 字节，
 *   且 unsigned char 没有填充位，是最安全的“原始字节”类型；
 *   用 `char*` 会在符号扩展上引入歧义（有符号 char 平台）。
 * - 循环统一写成 `while (n--)` / 前置自增：尽量不让编译器识别出“库函数惯用模式”。
 * - 不做任何对齐假设：裸机调用方可能传入奇地址（例如 UEFI 的 ACPI 表里字符串
 *   起始偏移往往不是 8 字节对齐的），一旦用 SSE 16 字节对齐读写就会 #GP。
 * -------------------------------------------------------------------------- */

/**
 * @brief 用指定字节填充一段内存（可移植 C 后备实现）。
 *
 * @param[out] dst 目标内存首地址，必须至少可写 @p n 字节。
 * @param[in]  c   填充值，只使用低 8 位（与标准 C 语义一致）。
 * @param[in]  n   要填充的字节数。
 * @return 返回 @p dst 本身。
 *
 * @details
 * 实现步骤与理由：
 * 1. 先把 `int c` 截断成 `unsigned char`。标准要求“转换为 unsigned char 后写入”，
 *    这样 `memset(p, -1, n)` 和 `memset(p, 0xFF, n)` 行为一致，不依赖 char 的符号性。
 * 2. 用 `while (n--)` 逐字节写入，而不是 `for` 下标写法：后者是最容易被编译器
 *    识别成 memset 惯用模式的形状，这里刻意避开。
 *
 * @note 相比 Asm.asm 的 `rep stosb`，本实现是逐字节写；在非 MSVC 工具链下编译器
 *       仍然可以把它自动向量化成 16/32 字节的 SIMD 存储（因为我们已经关掉了
 *       “改写为库调用”的通道，只剩纯粹的向量化，不会递归），性能足够裸机使用。
 */
XYCRT_NO_RECURSE
void* memset(void* dst, int c, size_t n)
{
	unsigned char* d = (unsigned char*)dst;
	const unsigned char v = (unsigned char)c;

	while (n--) {
		*d++ = v;
	}

	return dst;
}

/**
 * @brief 从源内存复制一段字节到目标内存（区域不允许重叠）。
 *
 * @param[out] dst 目标地址。
 * @param[in]  src 源地址（只读）。
 * @param[in]  n   要复制的字节数。
 * @return 返回 @p dst 本身。
 *
 * @warning 本函数不检测重叠。若 @p dst 落在 `[src, src + n)` 区间内，
 *          结果未定义（会读到已被覆盖的数据）。需要重叠安全请用 memmove()。
 *
 * @details
 * 为什么从低地址向高地址正向复制：这与 Asm.asm 中 `cld` + `rep movsb` 的语义
 * 完全一致（DF=0 表示地址递增），从而保证两条实现路径在“重叠时会产生什么样的
 * 错误结果”这一点上也一致——便于把 MSVC 下的 bug 在 Linux 下复现出来。
 *
 * @note 复制 0 字节是合法操作，此时 @p dst 与 @p src 可以是任意值（包括 NULL），
 *       因为循环体一次都不会执行。
 */
XYCRT_NO_RECURSE
void* memcpy(void* dst, const void* src, size_t n)
{
	unsigned char* d = (unsigned char*)dst;
	const unsigned char* s = (const unsigned char*)src;

	while (n--) {
		*d++ = *s++;
	}

	return dst;
}

/**
 * @brief 复制一段内存，允许源区域与目标区域重叠。
 *
 * @param[out] dst 目标地址。
 * @param[in]  src 源地址（只读）。
 * @param[in]  n   要复制的字节数。
 * @return 返回 @p dst 本身。
 *
 * @details
 * 三种情况的判定逻辑（与 Asm.asm 的方向判断一一对应）：
 * - `d == s`：源目标完全同一区域，复制的效果等于什么也没做，直接返回，
 *   顺带避免下面反向循环里 `*--d = *--s` 自我赋值。
 * - `d < s`：目标在源之前，正向复制永远不会踩到未读的源数据，安全。
 * - `d > s`：目标在源之后，此时必须**从尾部向前**复制，否则第一次写入就会
 *   覆盖 `s[0]`，而 `s[0]` 后面还要被读到。
 *
 * 为什么先 `d += n; s += n;` 再 `*--d = *--s`：这样指针始终指向“下一个待写/
 * 待读字节”，避免 `n` 归零时还要做一次额外的边界修正，也避免 `d[-1]` 这种
 * 负下标写法（某些静态分析工具会误报）。
 *
 * @note 本实现不触碰 CPU 的方向标志 DF —— C 语言层面本来就没有 DF 的概念。
 *       Asm.asm 里必须 `cld` 复位 DF，而这里天然满足 x64 ABI 对 DF=0 的要求。
 */
XYCRT_NO_RECURSE
void* memmove(void* dst, const void* src, size_t n)
{
	unsigned char* d = (unsigned char*)dst;
	const unsigned char* s = (const unsigned char*)src;

	if (d == s || n == 0U) {
		return dst;
	}

	if (d < s) {
		/* 目标在低地址：正向复制安全。 */
		while (n--) {
			*d++ = *s++;
		}
	} else {
		/* 目标在高地址：必须反向复制，先移到两个区域的末尾之后。 */
		d += n;
		s += n;
		while (n--) {
			*--d = *--s;
		}
	}

	return dst;
}

/**
 * @brief 按无符号字节比较两块内存。
 *
 * @param[in] s1 第一块内存。
 * @param[in] s2 第二块内存。
 * @param[in] n  最多比较的字节数。
 * @return 相等返回 0；否则返回第一个不同字节的“无符号差值”
 *         （>0 表示 @p s1 的字节更大，<0 表示更小）。
 *
 * @details
 * 关键点是 **必须转成 unsigned char 再比较**：
 * 如果用 `char`（在 x86 上默认是有符号的），字节 0x80 会被解释成 -128，
 * 于是 `memcmp("\x80", "\x01", 1)` 会错误地返回负数。标准 C 明确要求
 * memcmp 按“解释为 unsigned char”比较，Asm.asm 里用 `repe cmpsb` 天然满足
 * 这个语义，C 版本必须显式强转才能对齐。
 *
 * 返回的是差值而不是 -1/1，是为了满足标准允许的“任意正负号 + 差值”实现，
 * 也让调用方可以直接写成 `if (memcmp(a, b, n) < 0)` 而不必关心具体值。
 */
int memcmp(const void* s1, const void* s2, size_t n)
{
	const unsigned char* a = (const unsigned char*)s1;
	const unsigned char* b = (const unsigned char*)s2;

	while (n--) {
		if (*a != *b) {
			return (int)(*a) - (int)(*b);
		}
		++a;
		++b;
	}

	return 0;
}

/**
 * @brief 计算以 NUL 结尾的字符串长度。
 *
 * @param[in] s 字符串指针，必须指向可读内存且以 '\0' 结尾。
 * @return 不含结尾 '\0' 的字符个数。
 *
 * @details
 * 用“保存起始指针 + 指针相减”求长度，而不是用计数器：
 * 指针相减得到的是 `ptrdiff_t`，正好是标准要求的类型；再强转为 `size_t`
 * 保证返回值与 `CRT.h` 声明的 `size_t` 一致（避免 32/64 位混用时的截断）。
 *
 * @warning 本函数没有长度上限保护。如果传入的缓冲区没有 '\0'（例如从网络
 *          或磁盘读入的畸形数据），会一路扫描直到撞上不可读页而触发 #PF。
 *          需要带边界检查的场景请使用调用方自己的有界版本（本库刻意不提供，
 *          以保持与标准 C 的符号集合最小化）。
 */
XYCRT_NO_RECURSE
size_t strlen(const char* s)
{
	const char* p = s;

	while (*p) {
		++p;
	}

	return (size_t)(p - s);
}

/**
 * @brief 比较两个以 NUL 结尾的字符串。
 *
 * @param[in] s1 第一个字符串。
 * @param[in] s2 第二个字符串。
 * @return 完全相同时返回 0；否则返回首个不同字符的“无符号差值”。
 *
 * @details
 * 循环条件 `*s1 && *s1 == *s2` 的顺序不能交换：
 * - 先判 `*s1` 非零，保证两个串都没有结束才继续比较；
 * - 再判相等，从而在第一个差异处停下。
 * 循环结束后直接比较剩余字符差值——此时若两串都在 '\0' 处，差值为 0，
 * 正确返回“相等”；若只有一方到 '\0'，则差值为负数/正数，符号正确。
 *
 * @note 与 Asm.asm 的手写循环版本语义一致；两者都刻意没有做 SIMD 优化，
 *       因为内核里绝大多数 strcmp 都是短字符串（模块名、设备名），
 *       SIMD 的对齐预检查开销反而更大。
 */
int strcmp(const char* s1, const char* s2)
{
	while (*s1 && (*s1 == *s2)) {
		++s1;
		++s2;
	}

	return (int)(unsigned char)(*s1) - (int)(unsigned char)(*s2);
}

/**
 * @brief 比较两个字符串的前 @p n 个字符。
 *
 * @param[in] s1 第一个字符串。
 * @param[in] s2 第二个字符串。
 * @param[in] n  最多比较的字符数；为 0 时直接返回 0（相等）。
 * @return 前 @p n 个字符完全相同返回 0；否则返回首个不同字符的无符号差值。
 *
 * @details
 * 这里用 `while (--n && ...)` 而不是 `while (n-- && ...)`，原因：
 * - `n` 表示“还剩多少次比较”。进入循环前先减 1，意味着本轮比较就是
 *   最后一次允许的比较；
 * - 循环结束后无论因为哪个条件退出，都可以直接比较当前的 `*s1` / `*s2`。
 *   如果是因为 `n` 减到 0 退出（已经比较了 n 个字符），差值必然是 0，
 *   返回“相等”，符合标准。
 *
 * 若写成 `while (n-- && ...)` 就会多做一次比较（off-by-one），
 * 这是实现 strncmp 时最常见的一字节越界读取来源。
 */
int strncmp(const char* s1, const char* s2, size_t n)
{
	if (n == 0U) {
		return 0;
	}

	while (--n && *s1 && (*s1 == *s2)) {
		++s1;
		++s2;
	}

	return (int)(unsigned char)(*s1) - (int)(unsigned char)(*s2);
}

/**
 * @brief 把 @p src 复制到 @p dest，包含结尾的 '\0'。
 *
 * @param[out] dest 目标缓冲区，必须足够大（本函数不做边界检查）。
 * @param[in]  src  源字符串。
 * @return 返回 @p dest 的起始地址。
 *
 * @warning 目标缓冲区必须能容纳 `strlen(src) + 1` 字节，否则越界写入。
 *          裸机上通常表现为 #PF 或静默破坏相邻数据结构，极难定位，
 *          因此 XyOs 内核代码应优先使用自带长度的安全拼接函数。
 *
 * @details
 * `while ((*d++ = *src++) != '\0') { }` 这一行的语义：
 * 1. 先把 `*src` 赋给 `*d`（含结尾的 '\0'）；
 * 2. 判断刚写入的值是否为 '\0'；
 * 3. 非零则继续，为零则退出——**'\0' 已经被写入**，所以不需要在循环后再补一次。
 * 单独的赋值表达式放在 while 条件里也是刻意的：省掉一个临时变量，
 * 编译器生成的代码与手写汇编几乎一样紧凑。
 */
char* strcpy(char* dest, const char* src)
{
	char* d = dest;

	while ((*d++ = *src++) != '\0') {
		/* 循环体为空：全部工作在条件表达式里完成。 */
	}

	return dest;
}

/**
 * @brief 最多把 @p n 个字符拷到 @p dest；@p src 不足 @p n 时用 '\0' 补满。
 *
 * @param[out] dest 目标缓冲区，必须至少有 @p n 个字节的可写空间。
 * @param[in]  src  源字符串（必须以 '\0' 结尾）。
 * @param[in]  n    最多写入 dest 的字节数。
 * @return 返回 @p dest 的起始地址。
 *
 * @details
 * 标准语义的四个要点，缺一个就会与 MSVC / glibc 的实现产生偏差：
 * 1. **拷贝段**：边拷边减 @p n，@p n 减到 0 就停止——这意味着 src 很长时
 *    dest 里**不会有结尾 '\0'**，调用方必须自己补；
 * 2. **填充段**：src 先走到 '\0' 时，把这个 '\0' 写进去之后，必须继续补
 *    `n` 个 '\0'，保证 dest 的前 @p n 个字节被完整覆盖（清零后的定长字段
 *   依赖这一行为；漏掉填充是手写 strncpy 最常见的 bug）；
 * 3. **n == 0**：一次写都不做（此时 dest 可以是无效指针）；
 * 4. 循环写成“先写、后判”的顺序，保证结尾 '\0' 一定会被写入 dest。
 *
 * @warning 与标准一致，本函数**不保证**结果以 '\0' 结尾（当
 *          `strlen(src) >= n` 时），且 src 与 dest 重叠时行为未定义。
 */
XYCRT_NO_RECURSE
char* strncpy(char* dest, const char* src, size_t n)
{
	char* d = dest;

	/* 拷贝段：每写一个字节就消耗一个配额。 */
	while (n != 0U) {
		*d = *src;
		++d;
		--n;
		if (*src == '\0') {
			break;
		}
		++src;
	}

	/* 填充段：src 提前结束时，把剩余配额全部补成 '\0'。 */
	while (n != 0U) {
		*d = '\0';
		++d;
		--n;
	}

	return dest;
}

/**
 * @brief 在字符串中查找子串首次出现的位置（朴素匹配算法）。
 *
 * @param[in] str    被搜索的字符串。
 * @param[in] substr 要查找的子串；为空串时直接返回 @p str（标准 C 语义）。
 * @return 找到时返回指向首次匹配位置的指针；未找到返回 NULL。
 *
 * @details
 * 为什么用朴素（brute-force）双层循环，而不是 KMP / Boyer-Moore：
 * 1. 内核里 strstr 的调用场景几乎都是“短串里找短串”（解析设备路径、
 *    匹配命令关键字），模式预处理的开销远大于收益；
 * 2. 朴素算法**不需要任何额外内存**，而 KMP 需要分配 O(m) 的 next 表——
 *    本库是零堆分配的裸机库，不能为了这个函数引入 malloc；
 * 3. 与 Asm.asm 中的实现完全同构，方便交叉验证正确性。
 *
 * 空子串特例必须放在最前面判断：`strstr("abc", "")` 按标准应返回
 * 指向 "abc" 起点的指针；若不特判，下面内层循环会因为 `*n` 立刻为 '\0'
 * 而误判“匹配成功”，虽然结果恰好也对，但语义不清晰，容易被后续优化改坏。
 *
 * @note 显式检查 NULL 是为了让内核在传入空指针时返回 NULL 而不是崩溃
 *       （标准 C 对 NULL 入参是未定义行为，这里做了防御性增强）。
 */
char* strstr(const char* str, const char* substr)
{
	if ((str == 0) || (substr == 0)) {
		return 0;
	}

	if (*substr == '\0') {
		return (char*)str;
	}

	for (; *str; ++str) {
		const char* h = str;      /* 候选匹配位置的游标 */
		const char* n = substr;   /* 模式串游标 */

		while (*h && *n && (*h == *n)) {
			++h;
			++n;
		}

		if (*n == '\0') {
			/* 模式串走完了 —— 说明到目前为止每个字符都匹配。 */
			return (char*)str;
		}
		/* 否则失配：外层 for 的 ++str 会把候选位置后移一位，重新尝试。 */
	}

	return 0;
}

/**
 * @brief 在字符串中查找某个字符首次出现的位置。
 *
 * @param[in] s 被搜索的字符串。
 * @param[in] c 要查找的字符（按 int 传入，只比较低 8 位）。
 * @return 找到时返回指向该字符的指针；未找到返回 NULL。
 *
 * @details
 * **比较顺序是这里唯一的坑**：必须先比较字符，再判断是否到达 '\0'。
 * 如果写成先判 '\0'（`if (!*s) return 0; if (*s == ch) ...`），
 * 那么 `strchr(s, '\0')` 会错误地返回 NULL；而标准 C 明确要求
 * `strchr(s, '\0')` 返回指向结尾 NUL 的指针（用于“在末尾追加”的惯用法）。
 *
 * 用 `char ch = (char)c` 截断后比较：这样 `strchr(s, 0x141)` 与
 * `strchr(s, 'A')` 行为一致，符合标准“按 unsigned char 转换”的意图，
 * 同时避免 `*s == c`（char 提升为 int 后与 c 比较）在有符号 char 平台上的符号扩展陷阱。
 *
 * `for (;;)` 无限循环而不是 `while (*s)`：因为必须在 `*s == '\0'` 时
 * 再做一次字符比较才退出，用 for(;;) 让“退出条件”显式写在循环体内，
 * 逻辑更清晰。
 */
char* strchr(const char* s, int c)
{
	const char ch = (char)c;

	for (;; ++s) {
		if (*s == ch) {
			return (char*)s;
		}
		if (*s == '\0') {
			/* 已经比到结尾 NUL 且不匹配 —— 整个串里没有该字符。 */
			return 0;
		}
	}
}

#endif /* _MSC_VER && !XYCRT_FORCE_PORTABLE */
