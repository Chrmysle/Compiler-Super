cmake_minimum_required(VERSION 3.10)
# 要求 CMake 至少为 3.10。
project(Compiler LANGUAGES C)
# 创建名为 Compiler 的 C 工程。
set(CMAKE_C_STANDARD 11)
# 选择 C11 语言标准。
set(CMAKE_C_STANDARD_REQUIRED ON)
# 要求编译器支持所选标准。
set(CMAKE_C_EXTENSIONS OFF)
# 关闭编译器专属语言扩展。
option(COMPILER_OUTPUT_PARSER "Write syntax trace" OFF)
# 配置是否输出语法轨迹，默认关闭。
option(COMPILER_OUTPUT_SYMBOL "Write symbols" ON)
# 配置是否输出符号表，默认打开。
add_executable(Compiler Compiler.c Lexer.c Parser.c Ast.c Semantic.c Symbol.c Codegen.c Mips.c)
# 把八个编译单元链接成 Compiler。新增独立的 C 文件也要加到这里。
target_compile_definitions(Compiler PRIVATE COMPILER_OUTPUT_PARSER=$<BOOL:${COMPILER_OUTPUT_PARSER}> COMPILER_OUTPUT_SYMBOL=$<BOOL:${COMPILER_OUTPUT_SYMBOL}>)
# 把两个构建选项转换为 0 或 1 的宏，交给源码中的条件编译。
