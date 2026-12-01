/**
 * @file    crt_selftest.c
 * @brief   XyCRT 功能自测：对内存/字符串层与 __chkstk 做逐条断言验证。
 *
 * @details
 * ## 这个文件是干什么的
 * 本库的内存/字符串层有**两条实现路径**：MSVC 下走 `Asm.asm`（MASM 汇编），
 * 其它工具链走 `MemPortable.c`（标准 C）。两份实现必须**行为完全一致**，
 * 否则"在 VS 里能跑、换 GCC 就崩"这类问题会非常难查。
 *
 * 本文件就是那条统一的验收标准：同一份用例，分别链接两种实现各跑一遍。
 *
 * ## 为什么用"零 CRT 链接"的方式来测
 * 测试可执行文件使用 `/NODEFAULTLIB /ENTRY:xycrt_test_entry` 链接，即
 * **完全不链接宿主 C 运行库**。原因有三：
 *
 * 1. 本库自带 `strlen`/`atexit`/`_purecall` 等符号，与 MSVC 的
 *    `libcmt`/`libvcruntime` 会重复定义（`LNK2005`）。XyOs 正是靠
 *    `/NODEFAULTLIB` 使用本库的，测试采用同样的链接方式才叫"贴合真实场景"；
 * 2. 如果链接了宿主 CRT，被测函数可能被 CRT 的同名符号悄悄替换掉，
 *    测出来的就不是本库的实现了；
 * 3. 顺带证明"本库在没有宿主 CRT 的环境里真的能跑"。
 *
 * ## 输出通道为什么不走 printf
 * 被测函数里就有 `strlen`/`strcpy`，而宿主 `printf` 内部大量使用它们。
 * 如果用 `printf` 输出日志，就等于"用被测函数去报告被测函数的结果"，
 * 一旦实现有 bug，日志本身也会跟着崩，排查时毫无信息量。
 * 因此这里只手工声明两个 kernel32 导入函数（`WriteFile` / `GetStdHandle`），
 * 输出通道与被测代码完全解耦。
 *
 * ## 判定方式
 * 每条断言带一个固定编号；失败时把编号写进日志，**退出码 = 失败条数**。
 * 因此 CI 里只需要看退出码是否为 0。
 *
 * ## 用例覆盖范围
 * - `memset`：返回值、越界不写、`n=0`、`int` 截断为 `unsigned char`
 * - `memcpy` / `memmove`：返回值、非对齐地址（偏移 1~7）、`memmove` 两个重叠方向
 * - `memcmp`：符号语义（"-1/0/1 之外也算对"）、`n=0`、只比前若干字节
 * - `strlen` / `strcmp` / `strncmp`：空串、前缀更短、`n=0`、截断比较
 * - `strcpy`：返回值、不多写一个字节、空串
  * - `strncpy`：返回值、只写 n 字节、src 短于 n 时补零、n 用尽不写 '\0'、`n=0`
 * - `strstr`：空 needle、needle 比 haystack 长、需要回溯的匹配
 * - `strchr`：普通字符、未找到、查找结尾 `'\0'`
 * - `__chkstk`：> 4KB 的栈帧（仅 MSVC 汇编实现提供）
 *
 * @note 本文件统一采用 **UTF-8 with BOM（带签名 UTF-8）+ CRLF** 编码。
 * @copyright MIT License（见仓库根目录 LICENSE）。
 */
#include "CRT.h"

typedef unsigned long DWORD32;
typedef void* HANDLE32;
__declspec(dllimport) HANDLE32 __stdcall GetStdHandle(DWORD32 nStdHandle);
__declspec(dllimport) int __stdcall WriteFile(HANDLE32 hFile, const void* lpBuffer,
                                              DWORD32 nBytesToWrite,
                                              DWORD32* lpNumberOfBytesWritten,
                                              void* lpOverlapped);
#define XY_STD_OUTPUT_HANDLE ((DWORD32)-11)

#ifdef XYCRT_NO_CRT
__declspec(dllimport) void __stdcall ExitProcess(unsigned int uExitCode);
#endif

static unsigned int g_fail;
static unsigned int g_ids[64];

#define CHECK(cond, id) do { if (!(cond)) { if (g_fail < 64) g_ids[g_fail] = (id); ++g_fail; } } while (0)

static size_t put_uint(char* buf, size_t pos, unsigned int v)
{
	char tmp[12];
	size_t n = 0;
	if (v == 0) { buf[pos++] = '0'; return pos; }
	while (v != 0) { tmp[n++] = (char)('0' + (v % 10)); v /= 10; }
	while (n != 0) { buf[pos++] = tmp[--n]; }
	return pos;
}

int main(void)
{
	unsigned char a[64];
	unsigned char b[64];
	char d[16];
	char log[512];
	size_t pos = 0;
	unsigned int i, off;
	DWORD32 written;
	const char* hay;
	const char* hit;

	/* 1. memset */
	for (i = 0; i < sizeof(a); ++i) a[i] = 0;
	CHECK(memset(a, 0xAA, 16) == (void*)a, 101);
	for (i = 0; i < 16; ++i) CHECK(a[i] == 0xAA, 102);
	CHECK(a[16] == 0x00, 103);
	memset(a, -1, 4);
	CHECK(a[0] == 0xFF && a[3] == 0xFF, 104);
	memset(a, 0, 0);
	CHECK(a[0] == 0xFF, 105);
	for (off = 1; off < 8; ++off) { memset(a + off, 0x5A, 8); CHECK(a[off] == 0x5A && a[off + 7] == 0x5A, 106); }

	/* 2. memcpy */
	for (i = 0; i < sizeof(a); ++i) { a[i] = (unsigned char)i; b[i] = 0; }
	CHECK(memcpy(b, a, 32) == (void*)b, 201);
	for (i = 0; i < 32; ++i) CHECK(b[i] == (unsigned char)i, 202);
	CHECK(b[32] == 0, 203);
	for (off = 1; off < 8; ++off) { memcpy(b + off, a + off, 8); CHECK(b[off] == (unsigned char)off && b[off + 7] == (unsigned char)(off + 7), 204); }

	/* 3. memmove */
	for (i = 0; i < sizeof(a); ++i) a[i] = (unsigned char)i;
	CHECK(memmove(a + 4, a, 16) == (void*)(a + 4), 301);
	for (i = 0; i < 16; ++i) CHECK(a[4 + i] == (unsigned char)i, 302);
	for (i = 0; i < sizeof(a); ++i) a[i] = (unsigned char)i;
	CHECK(memmove(a, a + 4, 16) == (void*)a, 303);
	for (i = 0; i < 16; ++i) CHECK(a[i] == (unsigned char)(i + 4), 304);

	/* 4. memcmp */
	memset(a, 0x11, 8);
	memset(b, 0x11, 8);
	CHECK(memcmp(a, b, 8) == 0, 401);
	b[7] = 0x12;
	CHECK(memcmp(a, b, 8) < 0, 402);
	CHECK(memcmp(b, a, 8) > 0, 403);
	CHECK(memcmp(a, b, 7) == 0, 404);
	CHECK(memcmp(a, b, 0) == 0, 405);
	b[7] = 0x00;
	CHECK(memcmp(a, b, 8) > 0, 406);

	/* 5. strlen */
	{
		static const char s0[] = "";
		static const char s16[] = "0123456789abcdef";
		CHECK(strlen(s0) == 0, 501);
		CHECK(strlen("x") == 1, 502);
		CHECK(strlen(s16) == 16, 503);
		CHECK(strlen(s16 + 3) == 13, 504);
		CHECK(strlen(s16 + 1) == 15, 505);
	}

	/* 6/7. strcmp / strncmp */
	CHECK(strcmp("abc", "abc") == 0, 601);
	CHECK(strcmp("abc", "abd") < 0, 602);
	CHECK(strcmp("abd", "abc") > 0, 603);
	CHECK(strcmp("ab", "abc") < 0, 604);
	CHECK(strcmp("abc", "ab") > 0, 605);
	CHECK(strcmp("", "") == 0, 606);
	CHECK(strcmp("", "a") < 0, 607);
	CHECK(strncmp("abcX", "abcY", 3) == 0, 701);
	CHECK(strncmp("abcX", "abcY", 4) < 0, 702);
	CHECK(strncmp("abc", "abd", 0) == 0, 703);
	CHECK(strncmp("ab", "abc", 5) < 0, 704);

	/* 8. strcpy */
	memset(d, 0xCC, sizeof(d));
	CHECK(strcpy(d, "hello") == d, 801);
	CHECK(d[0] == 'h' && d[4] == 'o' && d[5] == 0, 802);
	CHECK(d[6] == (char)0xCC, 803);
	CHECK(strcpy(d, "") == d && d[0] == 0, 804);

	/* 8b. strncpy */
	memset(d, 0xCC, sizeof(d));
	CHECK(strncpy(d, "hi", 8) == d, 1201);
	CHECK(d[0] == 'h' && d[1] == 'i' && d[2] == 0, 1202);
	CHECK(d[7] == 0 && d[8] == (char)0xCC, 1203);   /* 恰好写满 8 字节，不越界 */
	memset(d, 0xCC, sizeof(d));
	CHECK(strncpy(d, "abcdefghij", 4) == d, 1204);
	CHECK(d[0] == 'a' && d[3] == 'd', 1205);
	CHECK(d[4] == (char)0xCC, 1206);                /* n 用尽：不写 '\0'，也不多写 */
	memset(d, 0xCC, sizeof(d));
	CHECK(strncpy(d, "", 4) == d, 1207);
	CHECK(d[0] == 0 && d[3] == 0 && d[4] == (char)0xCC, 1208); /* 空串：补满 4 个 '\0' */
	memset(d, 0xCC, sizeof(d));
	CHECK(strncpy(d, "abc", 0) == d, 1209);
	CHECK(d[0] == (char)0xCC, 1210);                /* n == 0：一个字节都不写 */
	memset(d, 0xCC, sizeof(d));
	CHECK(strncpy(d, "abcd", 4) == d, 1211);
	CHECK(d[0] == 'a' && d[3] == 'd' && d[4] == (char)0xCC, 1212); /* 刚好装下，无 '\0' */

	/* 9. strstr */
	hay = "hello world";
	hit = strstr(hay, "world");
	CHECK(hit == hay + 6, 901);
	CHECK(strstr(hay, "hello") == hay, 902);
	CHECK(strstr(hay, "xyz") == 0, 903);
	CHECK(strstr(hay, "") == hay, 904);
	CHECK(strstr("", "") != 0, 905);
	CHECK(strstr("ab", "abc") == 0, 906);
	hay = "aaab";
	CHECK(strstr(hay, "aab") == hay + 1, 907);
	hay = "aXaXaY";
	CHECK(strstr(hay, "aY") == hay + 4, 908);
	hay = "abcabcabd";
	CHECK(strstr(hay, "abcabd") == hay + 3, 909);

	/* 10. strchr */
	hay = "hello";
	CHECK(strchr(hay, 'l') == hay + 2, 1001);
	CHECK(strchr(hay, 'z') == 0, 1002);
	CHECK(strchr(hay, '\0') == hay + 5, 1003);
	CHECK(strchr("", '\0') != 0, 1004);
	CHECK(strchr(hay, 'h') == hay, 1005);
	CHECK(strchr(hay, 'o') == hay + 4, 1006);

	/* 11. __chkstk */
	{
#if defined(XYCRT_FORCE_PORTABLE)
		volatile unsigned char big[2048];
		big[0] = 1;
		big[2047] = 2;
		CHECK(big[0] == 1 && big[2047] == 2, 1101);
#else
		volatile unsigned char big[8192];
		big[0] = 1;
		big[8191] = 2;
		CHECK(big[0] == 1 && big[8191] == 2, 1101);
#endif
	}

	log[pos++] = (g_fail == 0) ? 'O' : 'X';
	log[pos++] = 'K';
	log[pos++] = ' ';
	log[pos++] = 'f';
	log[pos++] = 'a';
	log[pos++] = 'i';
	log[pos++] = 'l';
	log[pos++] = '=';
	pos = put_uint(log, pos, g_fail);
	log[pos++] = ' ';
	log[pos++] = '>';
	log[pos++] = ' ';
	for (i = 0; i < g_fail && i < 48; ++i) { pos = put_uint(log, pos, g_ids[i]); log[pos++] = ','; }
	log[pos++] = '\n';

	WriteFile(GetStdHandle(XY_STD_OUTPUT_HANDLE), log, (DWORD32)pos, &written, 0);
	return (int)g_fail;
}

#ifdef XYCRT_NO_CRT
void xycrt_test_entry(void)
{
	ExitProcess((unsigned int)main());
}
#endif
