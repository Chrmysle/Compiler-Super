#ifndef COMPILER_LEXER_H
// 首次包含这个头文件时才进入下面的定义区。
#define COMPILER_LEXER_H
// 标记已经包含过本文件，下一次跳过重复定义。

#include "Token.h"
// 引入词法类别、原始拼写和源码行号。

typedef struct {
// 一个扫描器对应一份输入。
    const char *source;       /* 借用输入文本，调用 lexerFree 前不能释放。 */
    // 原始字节由主程序保管。
    size_t length;
    // 总字节数，不计末尾补零。
    size_t position;          /* 下一个待扫描字符的下标。 */
    // 下一次读取的字符位置。
    size_t line;
    // 当前行号，advance 负责更新。
    Token *tokens;           /* 动态数组，保存所有单词供后续阶段使用。 */
    // 已经切好的单词数组。
    size_t tokenCount;
    // 实际产生的词数。
    size_t tokenCapacity;
    // 数组可以容纳的词数。
    LexicalError *errors;
    // 词法诊断数组。
    size_t errorCount;
    // 已经记录的错误数。
    size_t errorCapacity;
    // 诊断数组的容量。
} Lexer;
// 扫描结束后由 Parser 借用词表。

void lexerInit(Lexer *lexer, const char *source, size_t length);
// 接口。传 Lexer 地址、源文本和字节数。源文本由外层持有，扫描前要保持有效。
void lexerScanAll(Lexer *lexer);
// 接口。循环调用 nextToken，产物保存在 lexer->tokens 和 tokenCount，交给 parserInit。
void lexerFree(Lexer *lexer);
// 接口。释放 Token 及其文本和错误表。等语法树、语义和代码生成都不再读叶子后再调。

#endif
// 结束本头文件的防重复包含区域。