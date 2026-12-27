#ifndef COMPILER_CODEGEN_H
// 首次包含这个头文件时才进入下面的定义区。
#define COMPILER_CODEGEN_H
// 标记已经包含过本文件，下一次跳过重复定义。
#include "Ast.h"
// 引入语法树节点和挂接、释放接口。
#include "Parser.h"
// 共享诊断表，数组长度求出后才能比较初值数。
#include <stdio.h>
// 引入文件流和格式化读写。
/* Generate LLVM 12 typed-pointer IR. Does not read standard input. */
int codegenWrite(const AstNode *root, FILE *out, Parser *diagnostics, int strictInit);
// 接口。从根节点生成完整 IR 模块，传入已打开的输出流。返回 1 表示成功。
#endif
// 结束本头文件的防重复包含区域。
