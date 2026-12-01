# =============================================================================
#  C_Runtime —— XyOs 裸机 C 运行时（XyCRT）静态库
#
#  只做一件事：用 MSVC x64 把 printf.c / CRT.cpp / Asm.asm 编成静态库
#  bin/C_Runtime.lib，并可用 CMake 生成 Visual Studio 2026 的 .slnx。
#  纯裸机、零依赖（不链接任何宿主 CRT/libc）。
#
#  用法（任选）：
#    cmake --preset vs2026                  # 仅生成 build/C_Runtime.slnx
#    cmake --workflow --preset release      # 一条命令：配置 + 构建 bin/C_Runtime.lib
#    cmake --workflow --preset debug        # 同上，Debug 配置
# =============================================================================
cmake_minimum_required(VERSION 3.25)
project(C_Runtime VERSION 1.0.0 LANGUAGES C CXX)

if(NOT MSVC)
	message(FATAL_ERROR "本工程只支持 MSVC(Visual Studio 2026) 构建。")
endif()

enable_language(ASM_MASM)

set(CMAKE_C_STANDARD            11)
set(CMAKE_C_STANDARD_REQUIRED   ON)
set(CMAKE_CXX_STANDARD          17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# 公共头文件目录（XyOs 各模块以 -I 指向此处）与产物目录。
set(XYCRT_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/bin/include")
set(XYCRT_OUTPUT_DIR  "${CMAKE_CURRENT_SOURCE_DIR}/bin")

# -----------------------------------------------------------------------------
# 静态库目标：printf 格式化 + CRT 启动/封装 + Asm.asm 内存/字符串底层
# -----------------------------------------------------------------------------
add_library(C_Runtime STATIC
	printf.c
	CRT.cpp
	Asm.asm)

set_source_files_properties(Asm.asm PROPERTIES LANGUAGE ASM_MASM)

target_include_directories(C_Runtime PUBLIC "${XYCRT_INCLUDE_DIR}")
target_compile_features(C_Runtime PUBLIC c_std_11)

set_target_properties(C_Runtime PROPERTIES
	OUTPUT_NAME                  "C_Runtime"
	# $<1:...> 阻止多配置生成器追加 Debug/Release 子目录，固定产出到 bin/。
	ARCHIVE_OUTPUT_DIRECTORY     "$<1:${XYCRT_OUTPUT_DIR}>"
	PDB_OUTPUT_DIRECTORY         "$<1:${XYCRT_OUTPUT_DIR}>"
	COMPILE_PDB_OUTPUT_DIRECTORY "$<1:${XYCRT_OUTPUT_DIR}>"
	POSITION_INDEPENDENT_CODE    ON)

# -----------------------------------------------------------------------------
# 编译选项（与裸机 / XyOS .inf 约定对齐）
#
# 优化等级交给 CMake 按配置决定：Debug=/Od(+/RTC1)，Release=/O2。
# 这里**不要**再手动加 /O2，否则 Debug 下会与默认的 /RTC1 冲突（D8016：
# "/O2" 和 "/RTC1" 命令行选项不兼容）。
# -----------------------------------------------------------------------------
# 去掉 CMake 默认注入的 /EHsc，避免与下面的 /EHs-c- 冲突产生 D9025 警告。
string(REPLACE "/EHsc" "" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")

set(XYCRT_MSVC_COMMON
	/Oi-    # 关闭 intrinsic 展开，保证 Asm.asm 的 memset/memcpy 真正被调用
	/utf-8  # 源码/执行字符集统一 UTF-8（中文注释必需）
	/GS-    # 裸机无 __security_cookie
	/sdl-   # 关闭 SDL 带来的额外 CRT 依赖
	/W4)
set(XYCRT_MSVC_CXX
	/permissive-
	/Zc:__cplusplus
	/EHs-c-  # 关闭 C++ 异常（裸机无 unwinder）
	/GR-)    # 关闭 RTTI

target_compile_options(C_Runtime PRIVATE
	"$<$<COMPILE_LANGUAGE:C>:${XYCRT_MSVC_COMMON}>"
	"$<$<COMPILE_LANGUAGE:CXX>:${XYCRT_MSVC_COMMON};${XYCRT_MSVC_CXX}>")

# 静态链接 CRT(/MT)：裸机镜像不存在 MSVC 的 DLL 版 CRT。
set_property(TARGET C_Runtime PROPERTY
	MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

message(STATUS "XyCRT 静态库: ${XYCRT_OUTPUT_DIR}/C_Runtime.lib")