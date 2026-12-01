# =============================================================================
# CMakeLists.txt —— XyOs 裸机 C 运行时（XyCRT）跨平台构建脚本
# =============================================================================
# 本文件的目标只有一个：**用一条命令把 XyCRT 编译成静态库或动态库**，
# 并且让产物落在与现有 MSVC 工程完全一致的位置（bin/C_Runtime.lib），
# 这样 XyOs 各模块的 .inf（DLINK_FLAGS 里写死了 bin\C_Runtime.lib）无需任何改动。
#
# 典型用法：
#   # 1) 默认配置 —— 生成静态库（裸机嵌入式的标准做法，推荐）
#   cmake -S . -B build -G "Visual Studio 18 2026" -A x64
#   cmake --build build --config Release
#   #   => bin/C_Runtime.lib
#
#   # 2) 生成 DLL（仅用于在 Windows 用户态做单元测试/工具，不要链进内核）
#   cmake -S . -B build -G "Visual Studio 18 2026" -A x64 -DXYCRT_BUILD_SHARED=ON
#   cmake --build build --config Release
#   #   => bin/C_Runtime.dll + bin/C_Runtime.lib（导入库）
#
#   # 3) Linux / 其它 ELF 平台（GCC/Clang，使用 MemPortable.c 的可移植实现）
#   cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
#   cmake --build build -j
#   #   => bin/libC_Runtime.a
#
# 设计要点（为什么这样写）：
# - **默认静态库**：裸机内核/EFI 模块最终是链接成单体的 .efi，动态库没有加载器，
#   静态库才是正确形态；DLL 只是给“想在 PC 上验证函数正确性”的场景留的口子。
# - **产物目录固定为 bin/**：因为 XyOs 的构建脚本硬编码了这个路径，改成
#   build/Release 之类会让整个 XyOs 链接失败。
# - **MSVC 下用 Asm.asm，其它工具链用 MemPortable.c**：见各自文件头部的说明。
# - **编译选项与 C_Runtime.vcxproj 逐项对齐**：保证 CMake 产物和 VS 产物二进制
#   行为一致（同样的 /O2、/MT、关闭异常、关闭 GS、关闭 intrinsic 展开）。
# =============================================================================

cmake_minimum_required(VERSION 3.20)

# 版本号与 bin/include/CRT.h 中的 XYCRT_VERSION_* 保持一致；
# 这里用 project() 声明，是为了让 DLL 的 VERSION/SOVERSION 自动一致。
project(C_Runtime
		VERSION 1.0.0
		DESCRIPTION "XyOs 裸机 C 运行时库：不依赖任何操作系统的纯 C 运行时（freestanding CRT）"
		HOMEPAGE_URL "https://github.com/1073942448/C_Runtime"
		LANGUAGES C CXX)

# -----------------------------------------------------------------------------
# 构建选项
# -----------------------------------------------------------------------------
option(XYCRT_BUILD_SHARED
	   "构建动态库（DLL/SO）而不是静态库。裸机内核请保持 OFF。" OFF)

option(XYCRT_USE_PORTABLE_MEM
	   "强制使用 MemPortable.c 的 C 实现，忽略 Asm.asm（用于在 MSVC 下验证可移植实现）。" OFF)

# 头文件目录：这是 XyOs 各模块 .inf 里 /I 指向的路径，**不可更改**。
set(XYCRT_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/bin/include")

# 产物目录：同上，XyOs 的 DLINK_FLAGS 里写死了 bin\C_Runtime.lib。
set(XYCRT_OUTPUT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/bin")

# -----------------------------------------------------------------------------
# 语言标准
# 用 C11/C++17 而不是“编译器默认”，避免不同 VS/GCC 版本默认标准不一致导致
# 同名内建函数（如 strchr 的重载）在不同环境下解析到不同原型。
# -----------------------------------------------------------------------------
set(CMAKE_C_STANDARD          11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD        17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# MSVC 需要显式启用 MASM 汇编语言支持，否则 Asm.asm 会被当成“未知扩展名”忽略，
# 于是 memset/memcpy 等符号全部缺失，链接期报一堆 LNK2001。
if(MSVC AND NOT XYCRT_USE_PORTABLE_MEM)
	enable_language(ASM_MASM)
endif()

# -----------------------------------------------------------------------------
# 源文件划分
# -----------------------------------------------------------------------------
# printf.c 与 CRT.cpp 与平台无关，永远参与构建。
set(XYCRT_COMMON_SOURCES
	"${CMAKE_CURRENT_SOURCE_DIR}/printf.c"
	"${CMAKE_CURRENT_SOURCE_DIR}/CRT.cpp")

# 内存/字符串层的实现二选一。
set(XYCRT_MEM_SOURCES "")
if(MSVC AND NOT XYCRT_USE_PORTABLE_MEM)
	# MSVC：用 MASM 汇编实现，绕开编译器 intrinsic 展开与 CRT 依赖。
	set(XYCRT_MEM_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/Asm.asm")
	set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/Asm.asm"
								PROPERTIES LANGUAGE ASM_MASM)
else()
	# 非 MSVC（或显式要求可移植实现）：用标准 C 实现。
	set(XYCRT_MEM_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/MemPortable.c")
endif()

# -----------------------------------------------------------------------------
# 目标类型
# -----------------------------------------------------------------------------
if(XYCRT_BUILD_SHARED)
	set(XYCRT_LIB_TYPE SHARED)
else()
	set(XYCRT_LIB_TYPE STATIC)
endif()

# 动态库需要自己的入口点（见 DllEntry.c 里的详细说明）：一旦去掉 MSVC 默认库，
# link.exe 就找不到 _DllMainCRTStartup，我们把它补上。
set(XYCRT_SHARED_SOURCES "")
if(XYCRT_BUILD_SHARED AND MSVC)
	set(XYCRT_SHARED_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/DllEntry.c")
endif()

add_library(C_Runtime ${XYCRT_LIB_TYPE}
			${XYCRT_COMMON_SOURCES}
			${XYCRT_MEM_SOURCES}
			${XYCRT_SHARED_SOURCES})

# 允许上层直接 #include "CRT.h" / #include "printf.h"。
target_include_directories(C_Runtime PUBLIC "${XYCRT_INCLUDE_DIR}")

# 让源文件按 UTF-8 解析，并让 __cplusplus 宏返回正确值（printf.h 依赖）。
# /Zc:__cplusplus 是必要的：MSVC 默认把 __cplusplus 报成 199711L，
# 会让 printf.h 里的 C++ 特性探测失效。
target_compile_features(C_Runtime PUBLIC c_std_11)

# -----------------------------------------------------------------------------
# 输出目录
# 用 $<1:...> 生成器表达式包一层，作用是**阻止多配置生成器（VS/Xcode）自动追加
# Release/ Debug/ 子目录**，从而保证产物永远落在 bin/ 下，与 XyOs 的路径约定一致。
# -----------------------------------------------------------------------------
set_target_properties(C_Runtime PROPERTIES
	OUTPUT_NAME                      "C_Runtime"
	ARCHIVE_OUTPUT_DIRECTORY         "$<1:${XYCRT_OUTPUT_DIR}>"
	LIBRARY_OUTPUT_DIRECTORY         "$<1:${XYCRT_OUTPUT_DIR}>"
	RUNTIME_OUTPUT_DIRECTORY         "$<1:${XYCRT_OUTPUT_DIR}>"
	PDB_OUTPUT_DIRECTORY             "$<1:${XYCRT_OUTPUT_DIR}>"
	COMPILE_PDB_OUTPUT_DIRECTORY     "$<1:${XYCRT_OUTPUT_DIR}>"
	POSITION_INDEPENDENT_CODE        ON
	VERSION                          ${PROJECT_VERSION}
	SOVERSION                        ${PROJECT_VERSION_MAJOR})

# 动态库需要显式导出符号：MSVC 的默认规则是“一律不导出”。
# 用一个 .def 文件显式列出全部公开符号，比 __declspec(dllexport) 更干净——
# 后者会污染头文件，导致静态库用户也必须带着 dllexport 编译。
if(XYCRT_BUILD_SHARED AND MSVC)
	target_sources(C_Runtime PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/C_Runtime.def")

	# 动态库产出的导入库改名为 C_Runtime_import.lib。
	# 原因：裸机静态库的产物也叫 C_Runtime.lib，而 XyOs 各模块硬编码链接前者；
	# 如果 DLL 构建把它覆盖成一个只有导入 stub 的 .lib，整个 XyOs 链接会静默损坏。
	set_target_properties(C_Runtime PROPERTIES
		ARCHIVE_OUTPUT_NAME "C_Runtime_import")
endif()

# -----------------------------------------------------------------------------
# 编译器选项
# -----------------------------------------------------------------------------
if(MSVC)
	# 去掉 CMake 默认注入的 /EHsc：下面的 /EHs-c- 会覆盖它并触发 D9025 警告。
	string(REPLACE "/EHsc" "" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")

	# 注意：target_compile_options 默认会对**目标下的所有语言**生效，包括
	# ASM_MASM。把 /O2、/permissive- 这类 MSVC C/C++ 选项直接写进去，
	# ml64.exe 会报一屏 A4018 “invalid command-line option”（甚至 A4008）。
	# 因此这里用 $<COMPILE_LANGUAGE:...> 生成表达式把选项**精确限定到 C / CXX**。
	#
	# 真正需要下发给汇编器的只有 /I（头文件路径）与 /D（宏定义），那是 CMake
	# 自己通过 target_include_directories / target_compile_definitions 管理的。

	# C 与 C++ 共用的选项
	set(XYCRT_MSVC_COMMON
		# /O2: 与 vcxproj 的 Optimization=MaxSpeed 对齐
		/O2
		# /Oi-: 关闭编译器 intrinsic 展开（vcxproj: IntrinsicFunctions=false）。
		#       这是关键项——否则 MSVC 会把用户的 memset 调用直接内联成一段
		#       mov 序列，我们的汇编实现永远不会被调用，行为不可控。
		/Oi-
		# /utf-8: 源文件与执行字符集统一为 UTF-8（中文注释必需）。
		/utf-8
		# /GS-: 不生成栈 cookie 检查。裸机没有 __security_cookie 的初始化，
		#       也没有 __report_gsfailure 的兜底，保留 /GS 只会在溢出时跳进空指针。
		/GS-
		# /sdl-: 关掉 SDL 安全检查带来的额外 CRT 依赖（裸机场景只会误报）。
		/sdl-
		/W4)

	# 仅 C++ 有意义 / 合法 的选项
	set(XYCRT_MSVC_CXX
		/permissive-          # 严格标准符合性（vcxproj: ConformanceMode=true）
		/Zc:__cplusplus       # 让 __cplusplus 返回真实标准版本，否则一直是 199711L
		# /EHs-c-: 完全关闭 C++ 异常。裸机没有 SEH 展开器（unwinder），
		#       一旦允许 throw，链接期就要找 __CxxFrameHandler4 等符号。
		/EHs-c-
		# /GR-: 关闭 RTTI（无异常时 RTTI 也几乎无用，且会引入 type_info 符号）。
		/GR-)

	target_compile_options(C_Runtime PRIVATE
		"$<$<COMPILE_LANGUAGE:C>:${XYCRT_MSVC_COMMON}>"
		"$<$<COMPILE_LANGUAGE:CXX>:${XYCRT_MSVC_COMMON};${XYCRT_MSVC_CXX}>")

	# /GL + /LTCG：与 vcxproj 的 WholeProgramOptimization=true 对齐。
	# 全程序优化能让 printf 的热路径跨 TU 内联，代价是编译变慢。
	target_compile_options(C_Runtime PRIVATE "$<$<AND:$<CONFIG:Release>,$<COMPILE_LANGUAGE:C,CXX>>:/GL>")
	target_link_options(C_Runtime PRIVATE "$<$<CONFIG:Release>:/LTCG>")

	# 动态库必须彻底丢掉 MSVC 的默认 CRT。
	# 本库自己实现了 atexit / memset / memcpy ...；一旦让 libcmt.lib 也掺进来，
	# 链接期就会报 “LNK2005: atexit 已经在 LIBCMT.lib(utility.obj) 中定义”。
	# 去掉默认库后唯一缺的就是 _DllMainCRTStartup，由 DllEntry.c 补上。
	if(XYCRT_BUILD_SHARED)
		target_link_options(C_Runtime PRIVATE /NODEFAULTLIB)
	endif()

	# 静态链接 CRT：/MT。裸机镜像里不可能存在 MSVC 的 DLL 版 CRT，
	# 用 /MD 会产生一堆无法解析的 __imp_* 符号。
	# （这个属性只影响 C/CXX 编译，不会传给 ml64。）
	set_property(TARGET C_Runtime PROPERTY
				 MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

	if(XYCRT_USE_PORTABLE_MEM)
		# 强制走 MemPortable.c 时，让文件内部的 #if 走非 MSVC 分支。
		target_compile_definitions(C_Runtime PRIVATE XYCRT_FORCE_PORTABLE)
		target_compile_options(C_Runtime PRIVATE "$<$<COMPILE_LANGUAGE:C>:/wd4206>")  # 空翻译单元告警
	endif()
else()
	# ---- GCC / Clang ----
	# 选项先放进列表变量，再用生成表达式限定到 C/CXX 语言。
	# （直接把带换行的文本写进生成表达式会变成“一个含换行的参数”，
	#   编译器会把它当成未知的单个开关，因此必须先展开为列表。）
	set(XYCRT_GNU_OPTS
		# -ffreestanding: 告诉编译器“没有宿主环境”，禁止它假设标准库可用。
		-ffreestanding
		# -fno-builtin: 关键项。禁止把循环改写成 memset/memcpy 调用，
		#               否则 MemPortable.c 里自己实现的 memset 会自我递归。
		-fno-builtin
		# -fno-stack-protector: 裸机没有 __stack_chk_fail。
		-fno-stack-protector

		# -fno-common: 不生成 common 段符号，避免与汇编实现重复定义。
		-fno-common
		-Wall
		-Wextra)
	target_compile_options(C_Runtime PRIVATE
		"$<$<COMPILE_LANGUAGE:C,CXX>:${XYCRT_GNU_OPTS}>")

	# -fno-exceptions / -fno-rtti 只对 C++ 有意义（没有 unwinder，不能有异常与动态类型信息）。
	# 必须单独限定到 CXX：混进上面那组会让 GCC 对每个 .c 文件都打一条
	# “command-line option '-fno-rtti' is valid for C++/D/ObjC++ but not for C”。
	set(XYCRT_GNU_CXX_OPTS
		-fno-exceptions
		-fno-rtti)
	target_compile_options(C_Runtime PRIVATE
		"$<$<COMPILE_LANGUAGE:CXX>:${XYCRT_GNU_CXX_OPTS}>")

	# 汇编实现是 MSVC MASM 专用，ELF 平台一律走 MemPortable.c，无需额外处理。
endif()

# -----------------------------------------------------------------------------
# 功能自测（可选，默认关闭）
#
# 为什么需要它：内存/字符串层有两条实现路径（Asm.asm 与 MemPortable.c），
# 两份实现必须行为完全一致。tests/crt_selftest.c 用同一套断言分别验证两者。
#
# 为什么只在 MSVC 下构建：自测程序采用 /NODEFAULTLIB + /ENTRY 的“零 CRT”链接，
# 并直接声明 kernel32 导入做输出，属于 Windows 专用测试脚手架。库本身仍然跨平台。
# -----------------------------------------------------------------------------
option(XYCRT_BUILD_TESTS
	   "构建功能自测程序（MSVC 用 tests/crt_selftest.c，其它工具链用 tests/crt_smoke.cpp）" OFF)

if(XYCRT_BUILD_TESTS)
	enable_testing()

	# 自测模式下把库产物挪到构建目录：否则每跑一次测试，bin\C_Runtime.lib
	# 就会被换成当前配置（例如可移植实现）的版本，污染 XyOs 真正链接的产物。
	set_target_properties(C_Runtime PROPERTIES
		ARCHIVE_OUTPUT_DIRECTORY     "$<1:${CMAKE_CURRENT_BINARY_DIR}/lib>"
		LIBRARY_OUTPUT_DIRECTORY     "$<1:${CMAKE_CURRENT_BINARY_DIR}/lib>"
		RUNTIME_OUTPUT_DIRECTORY     "$<1:${CMAKE_CURRENT_BINARY_DIR}/lib>"
		PDB_OUTPUT_DIRECTORY         "$<1:${CMAKE_CURRENT_BINARY_DIR}/lib>"
		COMPILE_PDB_OUTPUT_DIRECTORY "$<1:${CMAKE_CURRENT_BINARY_DIR}/lib>")

	if(MSVC)
		# ---- MSVC：零 CRT 链接的严格自测（Asm.asm / MemPortable.c 两条路径都能测） ----
		add_executable(xycrt_selftest "${CMAKE_CURRENT_SOURCE_DIR}/tests/crt_selftest.c")

		# 直接链接被测库本体，保证测到的就是即将发布的产物。
		target_link_libraries(xycrt_selftest PRIVATE C_Runtime)

		# XYCRT_NO_CRT 让测试自带入口点 xycrt_test_entry（见源文件末尾）。
		target_compile_definitions(xycrt_selftest PRIVATE XYCRT_NO_CRT)

		# 强制走 MemPortable.c 时，测试内部换用较小的栈帧（可移植实现不提供 __chkstk）。
		if(XYCRT_USE_PORTABLE_MEM)
			target_compile_definitions(xycrt_selftest PRIVATE XYCRT_FORCE_PORTABLE)
		endif()

		# /Od /Oi-：关掉优化与内建展开，让每条断言真正调用被测函数，而不是被内联替换。
		# SHELL:/GS-：必须绕开 CMake 的选项翻译。直接写 /GS- 时 CMake 会把它变成
		#   <BufferSecurityCheck></BufferSecurityCheck> 空元素，MSBuild 视为“未设置”
		#   而回落到默认 /GS，于是链接期找不到 __security_check_cookie / __GSHandlerCheck。
		#   加上 SHELL: 前缀后原样进入 AdditionalOptions，排在属性开关之后，才能真正生效。
		# /utf-8：源文件是带 BOM 的 UTF-8，显式声明可避免 936 代码页告警。
		target_compile_options(xycrt_selftest PRIVATE
			/Od
			/Oi-
			"SHELL:/GS-"
			/utf-8)

		# /NODEFAULTLIB：彻底断开宿主 CRT，避免与库自带的 strlen / atexit / _purecall 冲突；
		# /ENTRY：随之失去默认启动代码，改为源文件里自实现的入口。
		target_link_options(xycrt_selftest PRIVATE
			/NODEFAULTLIB
			/ENTRY:xycrt_test_entry)

		# 去掉默认库后，kernel32 需要显式链接（WriteFile / GetStdHandle / ExitProcess）。
		target_link_libraries(xycrt_selftest PRIVATE kernel32.lib)

		# 产物放到 tests/bin，与库产物目录隔离，避免污染 bin/。
		set_target_properties(xycrt_selftest PROPERTIES
			OUTPUT_NAME                   "xycrt_selftest"
			RUNTIME_OUTPUT_DIRECTORY      "$<1:${CMAKE_CURRENT_SOURCE_DIR}/tests/bin>"
			PDB_OUTPUT_DIRECTORY          "$<1:${CMAKE_CURRENT_SOURCE_DIR}/tests/bin>"
			COMPILE_PDB_OUTPUT_DIRECTORY  "$<1:${CMAKE_CURRENT_SOURCE_DIR}/tests/bin>")

		add_test(NAME xycrt_selftest COMMAND xycrt_selftest)
	else()
		# ---- 非 MSVC（MinGW-w64 / GCC / Clang）：宿主环境正常链接的冒烟测试 ----
		# 这条路径测的是 MemPortable.c 实现；PE/COFF 与 ELF 的构造函数表差异也在这里覆盖。
		add_executable(xycrt_smoke "${CMAKE_CURRENT_SOURCE_DIR}/tests/crt_smoke.cpp")
		target_link_libraries(xycrt_smoke PRIVATE C_Runtime)

		if(MINGW)
			# MinGW 的 crt2.o 自带 atexit 包装，与本库自带的 atexit 重名。
			# 本库的 atexit 面向裸机（没有 CRT 帮忙登记析构），在托管宿主里让位即可，
			# 因此这里允许重复定义，而不是去改库的行为。
			target_link_options(xycrt_smoke PRIVATE "-Wl,--allow-multiple-definition")
		endif()

		set_target_properties(xycrt_smoke PROPERTIES
			OUTPUT_NAME                   "xycrt_smoke"
			RUNTIME_OUTPUT_DIRECTORY      "$<1:${CMAKE_CURRENT_SOURCE_DIR}/tests/bin>")

		add_test(NAME xycrt_smoke COMMAND xycrt_smoke)
	endif()
endif()
# -----------------------------------------------------------------------------
# 打印一份构建摘要，方便确认“这次到底产出了什么”。
# -----------------------------------------------------------------------------
message(STATUS "")
message(STATUS "==================== XyCRT 构建配置 ====================")
message(STATUS "  版本        : ${PROJECT_VERSION}")
message(STATUS "  库类型      : ${XYCRT_LIB_TYPE}  (XYCRT_BUILD_SHARED=${XYCRT_BUILD_SHARED})")
if(MSVC AND NOT XYCRT_USE_PORTABLE_MEM)
	message(STATUS "  内存/字符串 : Asm.asm (MASM 汇编实现)")
else()
	message(STATUS "  内存/字符串 : MemPortable.c (可移植 C 实现)")
endif()
message(STATUS "  头文件目录  : ${XYCRT_INCLUDE_DIR}")
message(STATUS "  产物目录    : ${XYCRT_OUTPUT_DIR}")
if(XYCRT_BUILD_TESTS AND MSVC)
	message(STATUS "  功能自测    : 已启用（ctest -C Release / --preset 运行）")
endif()
message(STATUS "=======================================================")
message(STATUS "")
