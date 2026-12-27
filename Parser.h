#ifndef COMPILER_PARSER_H
// 首次包含这个头文件时才进入下面的定义区。
#define COMPILER_PARSER_H
// 标记已经包含过本文件，下一次跳过重复定义。

#include "Token.h"
// 引入词法类别、原始拼写和源码行号。
#include "Lexer.h"
// 引入字符扫描器和单词表接口。
#include "Ast.h"
// 引入语法树节点和挂接、释放接口。

typedef struct {
// 错误排序要同时保留行号和先后顺序。
    size_t line;
    // 展示给用户的行号。
    char code;
    // 单字母诊断类型。
    size_t order;
    // 同一行优先保留较早登记的一项。
} ParserError;
// 由 parserWriteErrors 排序并写出。

typedef struct{
// 递归下降各函数共享的上下文。
    Token *tokens;
    // 借用 Lexer 切好的记号。
    size_t tokenCount;
    // 用于检查预读边界。
    size_t position;
    // 下一个待读的词序号，回退时与错误数一起恢复。

    ParserError *errors;
    // 所有阶段共用的诊断列表。
    size_t errorCount;
    // 有效条目数。回退时缩短即可丢弃试读产生的错误。
    size_t errorCapacity;
    // 已申请的条目上限。
} Parser;
// 调用 parseX 后，调用者看到的是同一个已推进的游标。

void parserInit(Parser *parser, Lexer *lexer);
// 接口。从 Lexer 借用 Token 数组，游标归零并转入词法错误记录。不能先释放 Lexer。
AstNode *parseCompUnit(Parser *parser);
// 接口。读全局声明、函数与 main，返回根。若仍有剩余 Token 会释放树并返回 NULL。
void parserFree(Parser *parser);
// 接口。释放 Parser 自己的诊断存储。树和词法数组分别由 freeSyntaxTree、lexerFree 回收。
int parserWriteErrors(Parser *parser, FILE *output);
// 接口。传诊断表所属的 Parser 和输出流。每行只写第一项，并在函数内关闭流。
void addError(Parser *parser, size_t line, char code);
// 接口。向解析器的错误表登记行号和错误码，各阶段共用它。

#endif
// 结束本头文件的防重复包含区域。
