/**
 * @file    DllEntry.c
 * @brief   XyCRT 动态库（`XYCRT_BUILD_SHARED=ON`）专用的 DLL 入口点。
 *
 * @details
 * ## 为什么需要这个文件
 * XyCRT 的定位是**完全不含 CRT 的运行时库**：它自己提供 memset/memcpy、
 * 自己实现 atexit 与 _purecall、自己遍历 `.CRT$XC*` 调用全局构造函数。
 * 因此生成 DLL 时我们给链接器加了 `/NODEFAULTLIB`，不让 MSVC 的
 * `libcmt.lib` 掺进来——否则 `atexit`、`memset` 会和 CRT 的同名符号
 * 直接冲突（实测报错：`LNK2005: atexit 已经在 LIBCMT.lib(utility.obj) 中定义`）。
 *
 * 但一旦去掉默认库，链接器就找不到 MSVC 偷偷塞进来的 DLL 入口
 * `_DllMainCRTStartup`，于是报：
 * ```
 * LINK : error LNK2001: 无法解析的外部符号 _DllMainCRTStartup
 * ```
 * 所以这里用 20 行代码把它补上：标准 CRT 版的 `_DllMainCRTStartup` 做的事是
 * “初始化 CRT → 调用全局构造函数 → 再转发给用户的 DllMain”，
 * 我们只需要中间那一步（前一步在裸机 CRT 里不存在）。
 *
 * ## 只参与动态库构建
 * 静态库（`XYCRT_BUILD_SHARED=OFF`，裸机内核唯一正确的形态）**不编译**本文件：
 * 静态库没有入口点概念，`.efi`/内核镜像的入口由 UEFI 加载器或内核自己指定。
 *
 * ## 关于 __stdcall / 调用约定
 * `_DllMainCRTStartup` 在 x64 上只有一种调用约定，直接按 C 声明即可；
 * 为了兼容 32 位构建，这里显式写上 `__stdcall`（x64 下会被编译器忽略）。
 *
 * @note 本文件统一采用 **UTF-8 with BOM（带签名 UTF-8）+ CRLF** 编码。
 * @copyright MIT License（见仓库根目录 LICENSE）。
 */

#include "CRT.h"

/* Windows 加载器传给入口点的 “原因码”，这里只关心前两个。 */
#define XYCRT_DLL_PROCESS_ATTACH 1  /**< 进程把 DLL 映射进地址空间（只发生一次）。 */
#define XYCRT_DLL_PROCESS_DETACH 0  /**< 进程卸载 DLL / 进程退出。 */

/**
 * @brief 自实现的 DLL 入口点，替代被 `/NODEFAULTLIB` 去掉的 CRT 版本。
 *
 * @param[in] hinstDll    本模块的基地址（HMODULE）。裸机语义下无意义，
 *                        这里保留参数是为了满足加载器的调用契约。
 * @param[in] fdwReason   调用原因码：1 = 进程附加，0 = 进程分离。
 * @param[in] lpvReserved 保留参数，进程附加时为 NULL。
 * @return 恒返回 1（TRUE，表示初始化成功）。返回 0 会让加载器直接判定
 *         `LoadLibrary` 失败，所以**任何情况下都不能返回 0**。
 *
 * @details
 * 处理逻辑与理由：
 * - **PROCESS_ATTACH**：调用一次 `CallGlobalConstructors()`。
 *   动态库同样可能包含带构造函数的全局 C++ 对象（例如将来加入的日志器单例），
 *   如果不在这里初始化，DLL 内的代码会在“构造函数从未运行”的状态下工作，
 *   这是裸机 CRT 上最典型的隐性 bug 来源。
 * - **PROCESS_DETACH**：什么也不做。本库的 `atexit()` 是空实现，
 *   全局析构函数本来就不会执行；而且在进程退出阶段，其它 DLL 可能已经卸载，
 *   此时执行析构代码极易踩到已释放的内存。
 * - 不处理线程附加/分离（2/3）：本库不使用 TLS，没有任何线程级状态需要初始化。
 *
 * @note 该函数位于 DLL 内部，不对外导出（`C_Runtime.def` 中刻意不列出它）。
 */
int __stdcall _DllMainCRTStartup(void* hinstDll,
								 unsigned long fdwReason,
								 void* lpvReserved)
{
	/* 屏蔽未使用参数的警告：它们由加载器约定提供，本实现不需要。 */
	(void)hinstDll;
	(void)lpvReserved;

	if (fdwReason == XYCRT_DLL_PROCESS_ATTACH) {
		/* 必须先于 DLL 内任何“带构造函数”的全局对象的使用。 */
		CallGlobalConstructors();
	}

	return 1;
}
