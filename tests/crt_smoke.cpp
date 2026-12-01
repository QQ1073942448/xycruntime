/**
 * @file    crt_smoke.cpp
 * @brief   XyCRT 在 GCC / Clang 工具链上的功能冒烟测试（Windows MinGW 与 Linux 均可）。
 *
 * @details
 * **为什么需要这个文件**
 * `tests/crt_selftest.c` 是给 MSVC 用的“零 CRT 链接”测试脚手架，它依赖
 * `/NODEFAULTLIB`、`/ENTRY:xycrt_test_entry` 和 kernel32 直调，GCC 上跑不起来。
 * 而本库的内存/字符串层在非 MSVC 平台走的是 `MemPortable.c`（另一份实现），
 * 所以必须有一份**宿主环境正常链接**的测试来验证这条路径：
 *
 * - 直接链接 `libC_Runtime.a`，用标准 `main()` 启动；
 * - 覆盖 11 个内存/字符串函数 + `snprintf_` / `sprintf_` / `fctprintf`；
 * - 额外验证 `CallGlobalConstructors()`：MinGW 走的是 PE/COFF 的 `.ctors` 表，
 *   与 MSVC 的 `.CRT$XCU`、ELF 的 `.init_array` 都不同，属于最容易写错的一条分支。
 *
 * **输出为什么用 fputs 而不是 printf**
 * `printf.h` 里为了不与标准库同名，把 `printf` 宏重定向到了本库的 `printf_`。
 * 如果测试里写 `printf(...)`，输出会走本库的 `_putchar()`（裸机弱符号，无实际输出），
 * 于是失败信息全部丢失、只看到一个非零退出码。改用 `fputs` / `fputc` 直连 stdio，
 * 让“被测代码”和“测试诊断输出”彻底解耦。
 *
 * @note 本文件只在非 MSVC 工具链下参与构建（见 CMakeLists.txt 的 XYCRT_BUILD_TESTS）。
 */

#include <stdio.h>
#include <stdint.h>

#include <CRT.h>
#include <printf.h>

/** @brief 累计失败用例数量，作为进程退出码返回。 */
static int g_fail;

/**
 * @brief 断言一条用例，失败时打印编号。
 * @param cond 断言条件，非 0 视为通过。
 * @param id   用例编号（字符串常量，便于定位）。
 */
static void chk(int cond, const char* id) {
    if (!cond) {
        g_fail++;
        fputs("FAIL ", stdout);
        fputs(id, stdout);
        fputc('\n', stdout);
        fflush(stdout);
    }
}

/** @brief fctprintf 的输出缓冲区。 */
static char g_out[64];
/** @brief fctprintf 的输出游标。 */
static int g_pos;

/**
 * @brief fctprintf 的回调：把字符追加到静态缓冲区。
 * @param c   待追加字符。
 * @param arg 用户上下文（本测试未使用）。
 */
static void out_cb(char c, void* arg) {
    (void)arg;
    if (g_pos < (int)sizeof(g_out) - 1) {
        g_out[g_pos++] = c;
        g_out[g_pos] = '\0';
    }
}

/** @brief 全局对象构造计数器，用于确认 CallGlobalConstructors() 真的遍历到了构造函数表。 */
static int g_ctor_count;

/** @brief 一个只用来触发全局构造的探针对象。 */
struct Probe {
    Probe() { g_ctor_count++; }
};
static Probe g_probe;

/**
 * @brief 测试主函数。
 * @return 0 表示全部通过；否则返回失败条数。
 */
int main(void) {
    char a[32];
    char b[32];
    const char* hay = "hello world";
    char* hit;

    /* ---- 全局构造函数表（MinGW: .ctors / ELF: .init_array） ---- */
    /* 托管环境下 CRT 启动代码已在 main 之前执行过一次，所以此刻应为 1。 */
    chk(g_ctor_count == 1, "premain-ctor");
    CallGlobalConstructors();
    chk(g_ctor_count == 2, "CallGlobalConstructors");

    /* ---- memset ---- */
    memset(a, 'x', 5);
    a[5] = '\0';
    chk(strcmp(a, "xxxxx") == 0, "memset");

    /* ---- memmove：向右重叠 ---- */
    strcpy(b, "abcdef");
    memmove(b + 1, b, 5);
    b[6] = '\0';
    chk(strcmp(b, "aabcde") == 0, "memmove-overlap-right");

    /* ---- memmove：向左重叠（尾部残留的 'f' 不应被清掉，这是 memmove 语义） ---- */
    strcpy(b, "abcdef");
    memmove(b, b + 1, 5);
    chk(strcmp(b, "bcdeff") == 0, "memmove-overlap-left");

    /* ---- memcmp ---- */
    chk(memcmp("abc", "abd", 2) == 0, "memcmp-eq");
    chk(memcmp("abc", "abd", 3) < 0, "memcmp-lt");
    chk(memcmp("abcdef", "abcxyz", 0) == 0, "memcmp-n0");

    /* ---- strlen / strcmp / strncmp ---- */
    chk(strlen("hello") == 5, "strlen");
    chk(strcmp("abc", "abc") == 0, "strcmp");
    chk(strncmp("abcdef", "abcxyz", 3) == 0, "strncmp");

    /* ---- strstr ---- */
    hit = strstr(hay, "world");
    chk(hit != 0 && (hit - hay) == 6, "strstr");
    chk(strstr(hay, "") == hay, "strstr-empty");
    {
        const char* nd = "aaaab";
        const char* ne = "aab";
        chk(strstr(nd, ne) != 0, "strstr-backtrack");
    }

    /* ---- strchr（含查找结尾 '\0'） ---- */
    chk(strchr(hay, 'o') == hay + 4, "strchr");
    chk(strchr(hay, '\0') == hay + 11, "strchr-nul");

    /* ---- strncpy（src 过短时补 '\0'，够长时不写 '\0'） ---- */
    memset(a, 'x', sizeof(a));
    chk(strncpy(a, "hi", 6) == a, "strncpy-ret");
    chk(a[0] == 'h' && a[1] == 'i' && a[2] == '\0' && a[5] == '\0', "strncpy-pad");
    chk(a[6] == 'x', "strncpy-nobounds");
    memset(a, 'x', sizeof(a));
    chk(strncpy(a, "abcdefgh", 4) == a, "strncpy-trunc-ret");
    chk(strncmp(a, "abcd", 4) == 0 && a[4] == 'x', "strncpy-trunc");

    /* ---- 格式化层 ---- */
    snprintf_(a, sizeof(a), "%s=%d/%u/%x", "v", -42, 42u, 0xAB);
    chk(strcmp(a, "v=-42/42/ab") == 0, "snprintf_");

    /* ---- XyOS 扩展：%a = 8 位 ANSI/UTF-8 字符串 ---- */
    snprintf_(a, sizeof(a), "  %-6a - %a", "help", "show help");
    chk(strcmp(a, "  help   - show help") == 0, "snprintf_a");

    /* 空指针必须降级成 "(null)"，不能在日志函数里去解引用地址 0 */
    snprintf_(a, sizeof(a), "%a", (char*)0);
    chk(strcmp(a, "(null)") == 0, "snprintf_a_null");

    /* 关键回归点：%a 必须消费掉它的指针参数，否则后面的占位符全部错位 */
    snprintf_(a, sizeof(a), "%a/%u/%016llx", "x", 7u, 0xDEADBEEFCAFEBABEull);
    chk(strcmp(a, "x/7/deadbeefcafebabe") == 0, "snprintf_a_argorder");

    /* ---- XyOS 扩展：%r = EFI_STATUS（UINTN，按指针宽度零填充十六进制） ---- */
    snprintf_(a, sizeof(a), "%r", (uintptr_t)0xAB);
    chk(strncmp(a, "0x", 2) == 0, "snprintf_r_prefix");
    chk(strlen(a) == 2 + sizeof(void*) * 2, "snprintf_r_width");
    chk(strcmp(a + strlen(a) - 2, "ab") == 0, "snprintf_r_digits");

    /* %r 同样必须消费参数：后面紧跟的 %u 不能读到垃圾 */
    snprintf_(a, sizeof(a), "%r/%u", (uintptr_t)0x1, 9u);
    chk(strcmp(a + strlen(a) - 3, "1/9") == 0, "snprintf_r_argorder");

    sprintf_(b, "[%5.2f]", 3.14159);
    chk(strcmp(b, "[ 3.14]") == 0, "sprintf_float");

    g_pos = 0;
    g_out[0] = '\0';
    fctprintf(out_cb, 0, "n=%d", 1234);
    chk(strcmp(g_out, "n=1234") == 0, "fctprintf");

    if (g_fail == 0) {
        fputs("OK fail=0 >\n", stdout);
        return 0;
    }
    fputs("FAILED\n", stdout);
    return g_fail;
}
