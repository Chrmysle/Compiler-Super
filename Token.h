#ifndef COMPILER_TOKEN_H
// 首次包含这个头文件时才进入下面的定义区。
#define COMPILER_TOKEN_H
// 标记已经包含过本文件，下一次跳过重复定义。

#include <stddef.h>
// 引入长度类型 size_t 等标准定义。
#include <stdint.h>
// 引入固定位宽整数和范围常量。

/*
 * Token 是一个记号。TokenType 只说明它属于哪一类。
 *   int x = 12;   → INTTK  IDENFR  ASSIGN  INTCON  SEMICN
 *   对 x，type 是 IDENFR，lexeme 是 "x"。它是 int 还是 char 要查声明。
 *   对 12，lexeme 是字符串 "12"，number 是可以做算术的整数 12。
 *   LPARENT/RPARENT 是 ( )，LBRACK/RBRACK 是 [ ]，LBRACE/RBRACE 是 { }。
 *   ASSIGN 是赋值 =，EQL 是比较 ==。AND 和 OR 表示逻辑 && 和 ||。
 *
 * 加一个记号要同时登记 tokenTypeName，并让 Lexer.c 真正扫描出它。
 */
typedef enum {
// 词法与语法共享同一组类别，新增名字还要在 Lexer.c 生成它。
    CINTK, COUTTK, SWAPTK, BANDTK, BORTK,
    // Super 扩展记号，对照 Lexer.c 的关键字、双字符表和打印表。
    BXORTK, UNLESSTK, ELIFTK, FORTK, DOTK,
    // Super 扩展记号，对照 Lexer.c 的关键字、双字符表和打印表。
    REPEATTK, UNTILTK, MINTK, MAXTK, MATCHTK,
    // Super 扩展记号，对照 Lexer.c 的关键字、双字符表和打印表。
    LENTK, SUMTK, ABSTK, CLAMPTK, TIMESTK,
    // Super 扩展记号，对照 Lexer.c 的关键字、双字符表和打印表。
    FOREACHTK, SHLTK, SHRTK, USHRTK, DECTK,
    // Super 扩展记号，对照 Lexer.c 的关键字、双字符表和打印表。
    RANGETK, POWTK, OUTTK, INTOTK, PLUSEQ,
    // Super 扩展记号，对照 Lexer.c 的关键字、双字符表和打印表。
    MINUSEQ, MULEQ, DIVEQ, MODEQ, XOREQ,
    // Super 扩展记号，对照 Lexer.c 的关键字、双字符表和打印表。
    INVTTK, QUESTK,
    // Super 扩展记号，对照 Lexer.c 的关键字、双字符表和打印表。
    IDENFR, INTCON, CHARCON, STRCON,
    // 标识符、整数、字符、字符串。a 属于 IDENFR，不能靠它判断声明类型。
    CONSTTK, INTTK, CHARTK, VOIDTK, MAINTK,
    // 声明、函数类型与主函数入口。
    IFTK, ELSETK, WHILETK, SWITCHTK, CASETK, DEFAULTTK,
    // 选择和循环语句开头。
    CONTINUETK, BREAKTK, RETURNTK, PRINTFTK, STATICTK,
    // 跳转、输出、存储期修饰。新增 cin 可用 CINTK。
    PLUS, MINU, MULT, DIV, MOD, NOT, AND, OR,
    // 算术和逻辑运算。单个减号还可能表示一元负号。
    LSS, LEQ, GRE, GEQ, EQL, NEQ, ASSIGN,
    // 比较、相等、赋值。新增双字符符号要保留对应的单字符分支。
    SEMICN, COMMA, COLON, LPARENT, RPARENT,
    // 语句或列表边界和圆括号。
    /* 这里的 BET 是一个完整的 ++，前置和后置共用这个记号。 */
    LBRACK, RBRACK, LBRACE, RBRACE, BET
    // 方括号和花括号后补 BET。它代表整个 ++，前后置共用同一类别。
} TokenType;
// TokenType 只说明拼写类别。

typedef struct {
// 每读出一个词就产生一条记录。
    TokenType type;
    // 判断叶子用 token->type，例如 IDENFR。
    char *lexeme;          /* 原始文本，保留引号、反斜杠和数字的写法。 */
    // 查符号表用它作名字，读原格式串也用它。
    size_t lexemeLength;
    // 传给 scopeLookup 的第三个参数。
    size_t line;           /* 单词起始行，从 1 开始。 */
    // 诊断需要名字行时取这个字段。
    uint64_t number;       /* 整数值或字符值，仅在 hasNumber 为 1 时有效。 */
    // 把数字文本 123 变成可计算的 123。
    int hasNumber;         /* 0 表示没有数值，或整数超过 uint64_t 的范围。 */
    // 数值可用前先看这个标志。
    char *value;           /* 名称、数字文本，或解码后的字符/字符串。 */
    // 字符串转义已解码，变量对应的这个字段仍只是名字。
    size_t valueLength;    /* value 可含空字符，不能只靠 strlen 计算长度。 */
    // 处理内嵌零时按实际长度读取。
} Token;
// Token 不记录变量在执行时的值。

typedef struct {
// 词法阶段先单独记录错误。
    size_t line;
    // 首字符所在行。
    char code;
    // 交给 parserInit 并入公共错误表。
} LexicalError;
// 每一项只携带行号和类别。

const char *tokenTypeName(TokenType type);
// 接口。输入枚举如 PLUS，返回用于打印的名称。输出空名时查 TOKEN_NAME 列表。

#endif
// 结束本头文件的防重复包含区域。
