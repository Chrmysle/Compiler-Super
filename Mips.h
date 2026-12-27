#ifndef COMPILER_MIPS_H
// 首次包含这个头文件时才进入下面的定义区。
#define COMPILER_MIPS_H
// 标记已经包含过本文件，下一次跳过重复定义。

#include <stdio.h>
// 引入文件流和格式化读写。

/* Translate the typed-pointer LLVM IR emitted by Codegen.c. */
int mipsWrite(FILE *ir, FILE *output, int optimize);
// 接口。从 IR 生成 MIPS。若打开汇编优化则先写临时文件，再交给 optimizeAssembly。
int irOptimize(FILE *ir, FILE *output);
// 接口。从 IR 流读入并写出优化的 IR。调用者再次读取输出流前需要回卷。

#endif
// 结束本头文件的防重复包含区域。
