#include "Lexer.h"
// 引入字符扫描器和单词表接口。
#include <stdio.h>
// 引入文件流和格式化读写。
#include <stdlib.h>
// 引入内存分配、释放及通用工具。
#include <string.h>
// 引入字符串比较和内存复制。

typedef struct {
// 每个关键字需要保存拼写与类别这一对信息。
    const char *word;
    // 源文件中实际出现的单词。
    TokenType type;
    // 交给 Parser 的枚举值。
} Keyword;
// 将这对信息命名为 Keyword。

/*
 * 由字母或下划线开头的单词走 readIdentifier。先读完整名称再查表，
 * 所以把 cin 加成关键字也不会拆开 cin2。符号如 >>、-> 要去 nextToken 调用的 pairType 表。
 */
static const Keyword keywords[] = {
// readIdentifier 读完完整单词才查下表。
    {"cin", CINTK},
    // 完整单词 cin 归入 CINTK。
    {"cout", COUTTK},
    // 完整单词 cout 归入 COUTTK。
    {"swap", SWAPTK},
    // 完整单词 swap 归入 SWAPTK。
    {"bitand", BANDTK},
    // 完整单词 bitand 归入 BANDTK。
    {"bitor", BORTK},
    // 完整单词 bitor 归入 BORTK。
    {"bitxor", BXORTK},
    // 完整单词 bitxor 归入 BXORTK。
    {"unless", UNLESSTK},
    // 完整单词 unless 归入 UNLESSTK。
    {"elif", ELIFTK},
    // 完整单词 elif 归入 ELIFTK。
    {"for", FORTK},
    // 完整单词 for 归入 FORTK。
    {"do", DOTK},
    // 完整单词 do 归入 DOTK。
    {"repeat", REPEATTK},
    // 完整单词 repeat 归入 REPEATTK。
    {"until", UNTILTK},
    // 完整单词 until 归入 UNTILTK。
    {"minof", MINTK},
    // 完整单词 minof 归入 MINTK。
    {"maxof", MAXTK},
    // 完整单词 maxof 归入 MAXTK。
    {"match", MATCHTK},
    // 完整单词 match 归入 MATCHTK。
    {"lenof", LENTK},
    // 完整单词 lenof 归入 LENTK。
    {"sumof", SUMTK},
    // 完整单词 sumof 归入 SUMTK。
    {"absval", ABSTK},
    // 完整单词 absval 归入 ABSTK。
    {"clamp", CLAMPTK},
    // 完整单词 clamp 归入 CLAMPTK。
    {"times", TIMESTK},
    // 完整单词 times 归入 TIMESTK。
    {"foreach", FOREACHTK},
    // 完整单词 foreach 归入 FOREACHTK。
    {"shl", SHLTK},
    // 完整单词 shl 归入 SHLTK。
    {"shr", SHRTK},
    // 完整单词 shr 归入 SHRTK。
    {"ushr", USHRTK},
    // 完整单词 ushr 归入 USHRTK。
    {"const", CONSTTK}, {"int", INTTK}, {"char", CHARTK}, {"void", VOIDTK},
    // 常量修饰符和类型词，增类型还要查 parseBType。
    {"main", MAINTK}, {"if", IFTK}, {"else", ELSETK}, {"while", WHILETK},
    // 程序入口、分支和循环的关键字。
    {"switch", SWITCHTK}, {"case", CASETK}, {"default", DEFAULTTK},
    // 多路选择的三个词，分别在 parseStmt 和 parseCaseStmt 使用。
    {"continue", CONTINUETK}, {"break", BREAKTK}, {"return", RETURNTK},
    // 控制转移的开头，语义检查所处上下文。
    {"printf", PRINTFTK}, {"static", STATICTK}
    // 新增 cin 可跟在这里。两个大于号是标点，交给 nextToken。
};

/* 输入枚举如 PLUS，返回用于打印的名称。输出空名时查 TOKEN_NAME 列表。 */
const char *tokenTypeName(TokenType type) {
// 联动检查　Token.h 增枚举，tokenTypeName 补打印。单词进 keywords，符号进 nextToken。读完后拿旧符号、长符号和相似名字各测一次。
    switch (type) {
    // 把内部枚举换成可打印的词名，便于检查 lexer.txt。
#define TOKEN_NAME(name) case name: return #name;
// 把枚举值转成同名字符串，新增记号要在下面补一项。
        TOKEN_NAME(IDENFR) TOKEN_NAME(INTCON) TOKEN_NAME(CHARCON) TOKEN_NAME(STRCON)
        // 名字和三种字面量的输出名称。
        TOKEN_NAME(CONSTTK) TOKEN_NAME(INTTK) TOKEN_NAME(CHARTK) TOKEN_NAME(VOIDTK)
        // 类型词和 const 的名称。
        TOKEN_NAME(MAINTK) TOKEN_NAME(IFTK) TOKEN_NAME(ELSETK) TOKEN_NAME(WHILETK)
        // 主函数及常用控制流名称。
        TOKEN_NAME(SWITCHTK) TOKEN_NAME(CASETK) TOKEN_NAME(DEFAULTTK)
        // 选择语句和分支标签名称。
        TOKEN_NAME(CONTINUETK) TOKEN_NAME(BREAKTK) TOKEN_NAME(RETURNTK)
        // 控制转移类记号的名称。
        TOKEN_NAME(PRINTFTK) TOKEN_NAME(STATICTK)
        // 新增输入关键字时一起登记 CINTK。
        TOKEN_NAME(PLUS) TOKEN_NAME(MINU) TOKEN_NAME(MULT) TOKEN_NAME(DIV)
        // 新增运算符也要登记打印名。
        TOKEN_NAME(MOD) TOKEN_NAME(NOT) TOKEN_NAME(AND) TOKEN_NAME(OR)
        // 注意区分逻辑运算与按位运算。
        TOKEN_NAME(LSS) TOKEN_NAME(LEQ) TOKEN_NAME(GRE) TOKEN_NAME(GEQ)
        // 关系运算各有独立记号，新增 >> 也需要单独的名字。
        TOKEN_NAME(EQL) TOKEN_NAME(NEQ) TOKEN_NAME(ASSIGN)
        // 相等、不等与赋值各有不同的文法用途。
        TOKEN_NAME(SEMICN) TOKEN_NAME(COMMA) TOKEN_NAME(COLON)
        // 分隔符由外层语句或列表规则接收。
        TOKEN_NAME(LPARENT) TOKEN_NAME(RPARENT) TOKEN_NAME(LBRACK)
        // 圆括号和左方括号的输出名称。
        TOKEN_NAME(RBRACK) TOKEN_NAME(LBRACE) TOKEN_NAME(RBRACE) TOKEN_NAME(BET)
        // 把 BET 也转为可打印的类别名，扫描规则还要看 nextToken。
        TOKEN_NAME(CINTK)
        // 为 CINTK 提供词法和语法输出名。
        TOKEN_NAME(COUTTK)
        // 为 COUTTK 提供词法和语法输出名。
        TOKEN_NAME(SWAPTK)
        // 为 SWAPTK 提供词法和语法输出名。
        TOKEN_NAME(BANDTK)
        // 为 BANDTK 提供词法和语法输出名。
        TOKEN_NAME(BORTK)
        // 为 BORTK 提供词法和语法输出名。
        TOKEN_NAME(BXORTK)
        // 为 BXORTK 提供词法和语法输出名。
        TOKEN_NAME(UNLESSTK)
        // 为 UNLESSTK 提供词法和语法输出名。
        TOKEN_NAME(ELIFTK)
        // 为 ELIFTK 提供词法和语法输出名。
        TOKEN_NAME(FORTK)
        // 为 FORTK 提供词法和语法输出名。
        TOKEN_NAME(DOTK)
        // 为 DOTK 提供词法和语法输出名。
        TOKEN_NAME(REPEATTK)
        // 为 REPEATTK 提供词法和语法输出名。
        TOKEN_NAME(UNTILTK)
        // 为 UNTILTK 提供词法和语法输出名。
        TOKEN_NAME(MINTK)
        // 为 MINTK 提供词法和语法输出名。
        TOKEN_NAME(MAXTK)
        // 为 MAXTK 提供词法和语法输出名。
        TOKEN_NAME(MATCHTK)
        // 为 MATCHTK 提供词法和语法输出名。
        TOKEN_NAME(LENTK)
        // 为 LENTK 提供词法和语法输出名。
        TOKEN_NAME(SUMTK)
        // 为 SUMTK 提供词法和语法输出名。
        TOKEN_NAME(ABSTK)
        // 为 ABSTK 提供词法和语法输出名。
        TOKEN_NAME(CLAMPTK)
        // 为 CLAMPTK 提供词法和语法输出名。
        TOKEN_NAME(TIMESTK)
        // 为 TIMESTK 提供词法和语法输出名。
        TOKEN_NAME(FOREACHTK)
        // 为 FOREACHTK 提供词法和语法输出名。
        TOKEN_NAME(SHLTK)
        // 为 SHLTK 提供词法和语法输出名。
        TOKEN_NAME(SHRTK)
        // 为 SHRTK 提供词法和语法输出名。
        TOKEN_NAME(USHRTK)
        // 为 USHRTK 提供词法和语法输出名。
        TOKEN_NAME(DECTK)
        // 为 DECTK 提供词法和语法输出名。
        TOKEN_NAME(RANGETK)
        // 为 RANGETK 提供词法和语法输出名。
        TOKEN_NAME(POWTK)
        // 为 POWTK 提供词法和语法输出名。
        TOKEN_NAME(OUTTK)
        // 为 OUTTK 提供词法和语法输出名。
        TOKEN_NAME(INTOTK)
        // 为 INTOTK 提供词法和语法输出名。
        TOKEN_NAME(PLUSEQ)
        // 为 PLUSEQ 提供词法和语法输出名。
        TOKEN_NAME(MINUSEQ)
        // 为 MINUSEQ 提供词法和语法输出名。
        TOKEN_NAME(MULEQ)
        // 为 MULEQ 提供词法和语法输出名。
        TOKEN_NAME(DIVEQ)
        // 为 DIVEQ 提供词法和语法输出名。
        TOKEN_NAME(MODEQ)
        // 为 MODEQ 提供词法和语法输出名。
        TOKEN_NAME(XOREQ)
        // 为 XOREQ 提供词法和语法输出名。
        TOKEN_NAME(INVTTK)
        // 为 INVTTK 提供词法和语法输出名。
        TOKEN_NAME(QUESTK)
        // 为 QUESTK 提供词法和语法输出名。
#undef TOKEN_NAME
// 用完就撤销临时宏 TOKEN_NAME，防止后续同名内容被替换。
    }
    return "";
    // 查不到类型时给空串，出现空词名先看上面的映射表。
}

/* old 可为 NULL，bytes 按字节计算。用返回的新地址替换旧指针，分配失败退出。 */
static void *checkedRealloc(void *old, size_t bytes) {
// 从这里往回看　Lexer.copyText、Lexer.growArray、Lexer.readQuoted 会用到这个函数。
    void *memory = realloc(old, bytes);
    // 调整已有内存大小，旧地址为空时相当于首次分配。
    if (memory == NULL) {
    // 无法获得新空间就中止。
        fprintf(stderr, "Out of memory.\n");
        // 向错误流报告原因。
        exit(EXIT_FAILURE);
        // 避免扫描器继续向空地址写入。
    }
    return memory;
    // 返回可能已经变化的新地址。
}

/* 给起始位置和长度，得到额外补零的独立副本。源码中的一段可能没有自己的结束符。 */
static char *copyText(const char *text, size_t length) {
// 从这里往回看　Lexer.makeToken、Lexer.readIdentifier、Lexer.readNumber 会用到这个函数。
    char *copy = checkedRealloc(NULL, length + 1);
    // 比原文多申请一字节存结束符。
    memcpy(copy, text, length);
    // 复制指定长度，内部零字节也照抄。
    copy[length] = '\0';
    // 补字符串结束符。
    return copy;
    // 返回独立副本，最后由 lexerFree 释放。
}

/* 传旧数组、容量地址和单元素字节数。它更新容量并返回新地址，元素个数仍由调用者增加。 */
static void *growArray(void *array, size_t *capacity, size_t elementSize) {
// 从这里往回看　Lexer.addError、Lexer.lexerScanAll 会用到这个函数。
    size_t newCapacity;
    // 计划按元素个数扩容。
    if (*capacity > SIZE_MAX / 2) {
    // 先防止容量翻倍时溢出。
        fprintf(stderr, "Too many tokens or errors.\n");
        // 报告记录过多。
        exit(EXIT_FAILURE);
        // 停止向数组写入。
    }
    newCapacity = *capacity == 0 ? 64 : *capacity * 2;
    // 空表从 64 项起步，否则翻倍。
    if (newCapacity > SIZE_MAX / elementSize) {
    // 再检查元素数乘单项字节数是否安全。
        fprintf(stderr, "Array is too large.\n");
        // 报告所需字节数过大。
        exit(EXIT_FAILURE);
        // 阻止按错误大小分配。
    }
    array = checkedRealloc(array, newCapacity * elementSize);
    // 实际申请更大的数组。
    *capacity = newCapacity;
    // 把新容量写回调用者。
    return array;
    // 交回新数组首地址。
}

/* 对单个字符判断是否为十进制数字，用于读整数和标识符后续字符。 */
static int isDigit(char c) {
// 从这里往回看　Lexer.nextToken、Lexer.readIdentifier、Lexer.readNumber 会用到这个函数。
    return c >= '0' && c <= '9';
    // 判断是否是十进制数字，负号会单独分词。
}

/* 检查标识符起始字符，包含下划线。数字只能出现在后续位置。 */
static int isLetter(char c) {
// 从这里往回看　Lexer.nextToken、Lexer.readIdentifier 会用到这个函数。
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
    // 字母与下划线能起头，数字只能在后续位置出现。
}

/* 判断当前字符是否可跳过。换行计数交给 advance。 */
static int isSpace(char c) {
// 从这里往回看　Lexer.skipTrivia 会用到这个函数。
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' ||
           c == '\v' || c == '\f';
    // 跳过普通空格和各种换行、制表空白。
}

/* 判断字符游标是否读完源文件。循环扫描注释或字面量时要有结束条件。 */
static int atEnd(const Lexer *lexer) {
// 从这里往回看　Lexer.advance、Lexer.nextToken、Lexer.readIdentifier、Lexer.readNumber 等 会用到这个函数。
    return lexer->position >= lexer->length;
    // 字符位置达到输入长度就不再读取。
}

/* 查看后面的字符，不移动位置；越过末尾时返回 '\0'。 */
/* 输入 lexer 和字符偏移。返回字符，越界返回零字符。不会移动游标。 */
static char peek(const Lexer *lexer, size_t offset) {
// 从这里往回看　Lexer.nextToken、Lexer.readIdentifier、Lexer.readNumber、Lexer.skipTrivia 会用到这个函数。
    return offset < lexer->length - lexer->position
               ? lexer->source[lexer->position + offset] : '\0';
    // 安全预看第 offset 个字符，越界给零，不消耗字符。
}

/* 取走当前字符并返回它，遇换行还要更新行号。先用 peek 确认要吃的字符。 */
static char advance(Lexer *lexer) {
// 从这里往回看　Lexer.nextToken、Lexer.readIdentifier、Lexer.readNumber、Lexer.readQuoted 等 会用到这个函数。
    char c;
    // 暂存本次要返回的字符。
    if (atEnd(lexer)) return '\0';
    // 到文件尾就返回零。
    c = lexer->source[lexer->position++];
    // 读当前字符，再把位置推进一格。
    /* LF、CR 均视为换行，CRLF 只计算一次。 */
    if (c == '\r' || (c == '\n' && (lexer->position < 2 ||
        lexer->source[lexer->position - 2] != '\r'))) {
    // 单独的回车或换行算一次，遇 CRLF 不重复计数。
        ++lexer->line;
        // 后续记号的起始行加一。
    }
    return c;
    // 返回刚越过的字符。
}

/* 传 Lexer 地址、源文本和字节数。源文本由外层持有，扫描前要保持有效。 */
void lexerInit(Lexer *lexer, const char *source, size_t length) {
// 从这里往回看　Compiler.main 会用到这个函数。
    memset(lexer, 0, sizeof(*lexer));
    // 清空位置、计数、指针等扫描状态。
    lexer->source = source;
    // 借用 main 读入的原文。
    lexer->length = length;
    // 根据字节数界定读取边界。
    lexer->line = 1;
    // 行号从 1 开始。
    /* 兼容带 UTF-8 BOM 的文件。 */
    if (length >= 3 && (unsigned char)source[0] == 0xef &&
        (unsigned char)source[1] == 0xbb && (unsigned char)source[2] == 0xbf) {
    // 识别开头三个字节是否是 UTF-8 字节顺序标记。
        lexer->position = 3;
        // 跳过标记，让第一个词从真正的源码开始。
    }
}

/* 从当前位置跳过空白和注释。添加斜杠开头的新算符时一起检查这里。 */
static void skipTrivia(Lexer *lexer) {
// 联动检查　加 / 开头的符号先看这里。若字符已经被当作注释跳过，nextToken 就看不到它。
    while (!atEnd(lexer)) {
    // 连续清除空白与注释，直到遇到有效词。
        if (isSpace(peek(lexer, 0))) {
        // 看当前位置是否为空白。
            advance(lexer);
            // 消费一个字符，换行由 advance 计数。
        } else if (peek(lexer, 0) == '/' && peek(lexer, 1) == '/') {
        // 连续两个斜杠开始行注释。
            advance(lexer);
            // 越过第一个斜杠。
            advance(lexer);
            // 越过第二个斜杠。
            while (!atEnd(lexer) && peek(lexer, 0) != '\n' &&
                   peek(lexer, 0) != '\r') advance(lexer);
            // 一直读到行尾，换行留给下一轮空白处理。
        } else if (peek(lexer, 0) == '/' && peek(lexer, 1) == '*') {
        // 斜杠加星号开始块注释。
            advance(lexer);
            // 越过斜杠。
            advance(lexer);
            // 越过起始星号。
            while (!atEnd(lexer) && !(peek(lexer, 0) == '*' &&
                   peek(lexer, 1) == '/')) advance(lexer);
            // 向后扫描到星号加斜杠或文件末尾。
            if (!atEnd(lexer)) {
            // 找到闭合符号才继续消费。
                advance(lexer);
                // 读结束星号。
                advance(lexer);
                // 读结束斜杠。
            }
        } else {
        // 当前既非空白也非注释，可以交给正式扫描。
            break;
            // 这个字符属于下一个有效词，停在这里交给 nextToken。
        }
    }
}

/* 使用从 begin 到当前游标之前的字符建 Token，传入起始行。数值和解码内容由专用函数补。 */
static Token makeToken(const Lexer *lexer, TokenType type, size_t begin,
                       size_t line) {
// 从这里往回看　Lexer.nextToken、Lexer.readIdentifier、Lexer.readNumber、Lexer.readQuoted 会用到这个函数。
    Token token = {0};
    // 先将未填的数值、长度、指针清零。
    token.type = type;
    // 记录词的类别。
    token.line = line;
    // 记录起始行，不能用扫完后的行号。
    token.lexemeLength = lexer->position - begin;
    // 结束位置减起点得到原拼写长度。
    token.lexeme = copyText(lexer->source + begin, token.lexemeLength);
    // 复制原文，包含引号与反斜杠。
    return token;
    // 返回基础 Token，解码后的值由具体分支补上。
}

/* 从单词首字符开始完整读取，返回标识符或命中的关键字。测试 if 和 ifx。 */
static Token readIdentifier(Lexer *lexer) {
// 联动检查　Token.h 增枚举，tokenTypeName 补打印。单词进 keywords，符号进 nextToken。读完后拿旧符号、长符号和相似名字各测一次。
    size_t begin = lexer->position;
    // 记住名字首字符的位置。
    size_t line = lexer->line;
    // 保存开始行。
    size_t i;
    // 用作关键字表下标。
    Token token;
    // 准备接收完整的词。
    do {
    // 首字符已经确定合法，至少读一次。
        advance(lexer);
        // 越过一个名字字符。
    } while (!atEnd(lexer) && (isLetter(peek(lexer, 0)) || isDigit(peek(lexer, 0))));
    // 字母、数字和下划线连续读完，cin2 不会被切成两个词。
    token = makeToken(lexer, IDENFR, begin, line);
    // 先按普通标识符建立记录。
    for (i = 0; i < sizeof(keywords) / sizeof(keywords[0]); ++i) {
    // 逐项遍历关键字表。
        if (strcmp(token.lexeme, keywords[i].word) == 0) {
        // 只有完整拼写完全一致才算关键字。
            token.type = keywords[i].type;
            // 将通用 IDENFR 换成具体枚举。
            break;
            // 匹配一次就够了。
        }
    }
    token.value = copyText(token.lexeme, token.lexemeLength);
    // 标识符的解码值与原拼写相同，但各自保存。
    token.valueLength = token.lexemeLength;
    // 保存值的真实字节长度。
    return token;
    // 交回一个完整的名字或关键字。
}

/* 返回整数 Token。原串和转换值分别看 lexeme 与 number，取数前留意 hasNumber。 */
static unsigned digitOf(char c) {
// 把合法的十六进制字符转成数值。
    if (c >= '0' && c <= '9') return (unsigned)(c-'0');
    // 十进制也复用这一分支。
    if (c >= 'a' && c <= 'f') return (unsigned)(c-'a'+10);
    // 小写字母表示 10 到 15。
    if (c >= 'A' && c <= 'F') return (unsigned)(c-'A'+10);
    // 大写字母的数值相同。
    return 16;
    // 超出所有支持的进制，通知读取循环停下。
}
static void addError(Lexer *, size_t);
// 无效前缀或溢出仍通过原来的词法错误表报告。
static Token readNumber(Lexer *lexer) {
// 从这里往回看　Lexer.nextToken 会用到这个函数。
    size_t begin = lexer->position;
    // 记下数字首位。
    size_t line = lexer->line;
    // 保留原始行号。
    uint64_t number = 0;
    // 十进制从零开始累计。
    int overflow = 0;
    // 记录是否超出宿主整数范围。
    Token token;
    // 准备构造字面量。
    unsigned base = 10;
    // 没有前缀时保留原有十进制规则。
    if (peek(lexer,0)=='0' && (peek(lexer,1)=='x' || peek(lexer,1)=='X')) base=16;
    // 识别 0x 或 0X。
    if (peek(lexer,0)=='0' && (peek(lexer,1)=='b' || peek(lexer,1)=='B')) base=2;
    // 识别 0b 或 0B。
    if (base!=10) {
    // 先越过两个前缀字符。
        advance(lexer);
        // 吃掉开头的零。
        advance(lexer);
        // 吃掉进制字母。
        if (digitOf(peek(lexer,0))>=base) overflow=1;
        // 前缀后至少需要一位合法数字。
    }
    while (!atEnd(lexer) && digitOf(peek(lexer,0))<base) {
    // 按本次进制判断是否继续。
        unsigned digit=digitOf(advance(lexer));
        // 取当前位并推进游标。
        if (number>(UINT64_MAX-digit)/base) overflow=1;
        // 在乘加之前检查上界。
        else if (!overflow) number=number*base+digit;
        // 累计字面量的数值。
    }
    if (base!=10 && (isDigit(peek(lexer,0)) || isLetter(peek(lexer,0)))) {
    // 二进制不接受 2 到 9，两种前缀也不接受非法字母尾巴。
        overflow=1;
        // 登记错误并保持词法同步。
        while (isDigit(peek(lexer,0)) || isLetter(peek(lexer,0))) advance(lexer);
        // 消费剩余非法数字，避免拆成两个相邻整数。
    }
    if (overflow) addError(lexer,line);
    // 统一按 a 报错。
    token = makeToken(lexer, INTCON, begin, line);
    // 把完整数字串归为 INTCON。
    token.hasNumber = !overflow;
    // 只有没溢出时 number 才有效。
    if (!overflow) token.number = number;
    // 保存数值供后续常量计算。
    token.value = copyText(token.lexeme, token.lexemeLength);
    // 保留原始数字文字，便于输出。
    token.valueLength = token.lexemeLength;
    // 记录原有位数。
    return token;
    // 返回整数字面量。
}

/* 输入反斜杠之后的单个字符，返回解码字节。加转义还需核对 Codegen.print。 */
static char decodeEscape(char c) {
// 联动检查　字符串转义有两条路径。初始化看 Token.value 和 valueLength，printf 的 print 又扫描原拼写，规则要一致。
    switch (c) {
    // 按反斜杠后的一位解释转义。修改后核对 Codegen.print 的独立解码。
        case 'a': return '\a';
        // 响铃。
        case 'b': return '\b';
        // 退格。
        case 't': return '\t';
        // 水平制表。
        case 'n': return '\n';
        // 换行。
        case 'v': return '\v';
        // 垂直制表。
        case 'f': return '\f';
        // 换页。
        case 'r': return '\r';
        // 回车。
        case '0': return '\0';
        // 内嵌零字节，长度不能只看 strlen。
        case '\\': return '\\';
        // 反斜杠本身。
        case '\'': return '\'';
        // 转义单引号。
        case '"': return '"';
        // 转义双引号。
        default: return c;
        // 其他字符沿用原值。
    }
}

/* 从开引号开始读。保留字面写法，同时生成解码值和长度，判断字符还是字符串看开引号。 */
static Token readQuoted(Lexer *lexer) {
// 联动检查　字符串转义有两条路径。初始化看 Token.value 和 valueLength，printf 的 print 又扫描原拼写，规则要一致。
    size_t begin = lexer->position;
    // 记住开引号位置，lexeme 会包含它。
    size_t line = lexer->line;
    // 记住开引号所在行。
    char quote = advance(lexer);
    // 消费引号，它决定字符还是字符串。
    size_t end = lexer->position;
    // 先假设内容为空，end 指向有效内容之后。
    size_t i;
    // 解码时使用的原文下标。
    Token token;
    // 准备分词结果。
    /* 先找到结束引号；反斜杠后的引号属于内容，不结束常量。 */
    while (!atEnd(lexer)) {
    // 第一次遍历确定引号范围。
        char c = advance(lexer);
        // 取一个字符。
        if (c == quote) break;
        // 遇到与开头相同的未转义引号就停。
        if (c == '\\' && !atEnd(lexer)) advance(lexer);
        // 越过转义字符对，防止把转义引号当结尾。
        end = lexer->position;
        // 更新不含结束引号的边界。
    }
    token = makeToken(lexer, quote == '\'' ? CHARCON : STRCON, begin, line);
    // 保存包含引号的原文，并区分字符和字符串。
    token.value = checkedRealloc(NULL, end - begin);
    // 为解码结果及结尾零分配空间。
    for (i = begin + 1; i < end; ++i) {
    // 第二次遍历只处理引号内部。
        char c = lexer->source[i];
        // 先按普通字节读取。
        if (c == '\\' && i + 1 < end) c = decodeEscape(lexer->source[++i]);
        // 转义序列合成一个字节，并跳过第二个字符。
        token.value[token.valueLength++] = c;
        // 把真实内容写入 value，同时记长度。
    }
    token.value[token.valueLength] = '\0';
    // 补结尾零，不计入 valueLength。
    if (token.type == CHARCON && token.valueLength > 0) {
    // 字符常量还需要一个数值。
        token.number = (unsigned char)token.value[0];
        // 按无符号字节提取首字符，避免符号扩展。
        token.hasNumber = 1;
        // 允许后续用 number 读取。
    }
    return token;
    // 将拼写和值同时交给上层。
}

/* 登记词法错误 a，只传行号。其他阶段的错误走 Parser 或 Semantic 中的函数。 */
static void addError(Lexer *lexer, size_t line) {
// 从这里往回看　Lexer.nextToken 会用到这个函数。
    if (lexer->errorCount == lexer->errorCapacity) {
    // 词法错误数组已满就扩容。
        lexer->errors = growArray(lexer->errors, &lexer->errorCapacity,
                                 sizeof(*lexer->errors));
        // 按一项 LexicalError 的实际大小申请空间。
    }
    lexer->errors[lexer->errorCount].line = line;
    // 存下非法符号的位置。
    lexer->errors[lexer->errorCount].code = 'a';
    // 词法错误统一标 a。
    ++lexer->errorCount;
    // 下一条错误使用下一个位置。
}

/* 成功取出一个单词返回 1，文件结束返回 0。 */
/* 返回 1 时结果写进 *token。扫描完返回 0。多字符运算在这里决定一次吃几个字符。 */
static TokenType pairType(char first, char second) {
// 只匹配紧挨着的两个字符，注释和空白不跨越。
    static const struct { const char *text; TokenType kind; } table[] = {
    // 同一个表集中维护双字符扩展。
        {"++", BET},
        // 把 ++ 作为一个完整符号。
        {"--", DECTK},
        // 把 -- 作为一个完整符号。
        {"->", RANGETK},
        // 把 -> 作为一个完整符号。
        {"**", POWTK},
        // 把 ** 作为一个完整符号。
        {"<<", OUTTK},
        // 把 << 作为一个完整符号。
        {">>", INTOTK},
        // 把 >> 作为一个完整符号。
        {"+=", PLUSEQ},
        // 把 += 作为一个完整符号。
        {"-=", MINUSEQ},
        // 把 -= 作为一个完整符号。
        {"*=", MULEQ},
        // 把 *= 作为一个完整符号。
        {"/=", DIVEQ},
        // 把 /= 作为一个完整符号。
        {"%=", MODEQ},
        // 把 %= 作为一个完整符号。
        {"^=", XOREQ},
        // 把 ^= 作为一个完整符号。
    };
    for (size_t i=0;i<sizeof(table)/sizeof(table[0]);i++) {
    // 逐项比较两个字符。
        if (table[i].text[0]==first && table[i].text[1]==second) return table[i].kind;
        // 交回命中的枚举。
    }
    return IDENFR;
    // 标点路径不会返回标识符，借它标记没有匹配。
}
static int nextToken(Lexer *lexer, Token *token) {
// 联动检查　Token.h 增枚举，tokenTypeName 补打印。单词进 keywords，符号进 nextToken。读完后拿旧符号、长符号和相似名字各测一次。
    for (;;) {
    // 一轮尝试找到一个记号，跳过无效字符后继续尝试。
        size_t begin;
        // 保留单词的起始位置。
        size_t line;
        // 保留单词起始行。
        char c;
        // 用于判断首字符。
        TokenType type;
        // 记下最终分出的类别。
        skipTrivia(lexer);
        // 先处理空白和两种注释。
        if (atEnd(lexer)) return 0;
        // 字符已用尽，通知外层停止。
        c = peek(lexer, 0);
        // 只看首字符，稍后由命中的读取函数消费。
        if (isLetter(c)) { *token = readIdentifier(lexer); return 1; }
        // 名字或关键字整段交给 readIdentifier。
        if (isDigit(c)) { *token = readNumber(lexer); return 1; }
        // 十进制和带前缀字面量都走数字分支。
        if (c == '\'' || c == '"') { *token = readQuoted(lexer); return 1; }
        // 引号开头交给 readQuoted，内部符号不再单独分词。

        begin = lexer->position;
        // 固定符号的拼写起点。
        line = lexer->line;
        // 保存该符号的起始行。
        c = advance(lexer);
        // 首字符已经吃掉。此后 peek(lexer,0) 看到的是第二个字符。
        /*
         * Lexer 看字符，Parser 看 Token。上面的 advance 已经取走第一个字符 c。
         * 现在 peek(lexer, 0) 是紧跟着的字符。只有确定两字符组成一个记号才再 advance 一次。
         * 两个符号之间如果隔着空格，不能为了凑成双字符记号而跳过它。
         */
        type=pairType(c,peek(lexer,0));
        // 先尝试长符号，保留单字符的原有处理。
        if (type!=IDENFR) {
        // 双字符匹配成功。
            advance(lexer);
            // 吃掉相邻第二个字符。
            *token=makeToken(lexer,type,begin,line);
            // 原文覆盖两个字符。
            return 1;
            // 不再进入旧的单符号分支。
        }
        switch (c) {
        // 原来的 >=、<=、!=、==、&&、|| 仍由本分支处理。
            case '?': type = QUESTK; break;
            // 三目运算的第一个分隔符。
            case '~': type = INVTTK; break;
            // 按位取反。
            case '^': type = BXORTK; break;
            // 与单词 bitxor 共用后续路径。
            case '+': type = PLUS; break;
            // 双加号被提前识别，余下为普通加号。
            case '-': type = MINU; break;
            // 减号后面若是 > 可组合成区间符号，保留原来的负号和减法。
            case '*': type = MULT; break;
            // 乘号若扩展为 **，只在第二个星号存在时前进。
            case '/': type = DIV; break;
            // 注释此前已跳过，剩下的斜杠按除法处理。
            case '%': type = MOD; break;
            // 产生取余符号，字符串里的百分号不会走到这里。
            case ';': type = SEMICN; break;
            // 语句结束，缺它由 Parser.expect 诊断。
            case ',': type = COMMA; break;
            // 分隔实参或声明中的多个定义。
            case ':': type = COLON; break;
            // case 标签结束，三目表达式也可复用。
            case '(': type = LPARENT; break;
            // 调用、条件、分组或强制转换的开始。
            case ')': type = RPARENT; break;
            // 圆括号结束。
            case '[': type = LBRACK; break;
            // 下标或数组声明开始。
            case ']': type = RBRACK; break;
            // 下标或数组声明结束。
            case '{': type = LBRACE; break;
            // 块或初始化列表开始。
            case '}': type = RBRACE; break;
            // 块或初始化列表结束。
            case '!':
            // 首字符是感叹号。
                type = NOT;
                // 暂按逻辑非处理。
                if (peek(lexer, 0) == '=') { advance(lexer); type = NEQ; }
                // 紧接等号才合成不等号。
                break;
                // 结束该记号的分类。
            case '=':
            // 首字符是等号。
                type = ASSIGN;
                // 暂按赋值处理。
                if (peek(lexer, 0) == '=') { advance(lexer); type = EQL; }
                // 再看见等号才改为相等比较。
                break;
                // 停止查看后续字符。
            case '<':
            // 首字符是小于号。
                type = LSS;
                // 默认生成单独的小于。
                if (peek(lexer, 0) == '=') { advance(lexer); type = LEQ; }
                // 连续读到等号才合并为小于等于。
                break;
                // 保留下个词的首字符。
            case '>':
            // 已越过第一个大于号，新增 >> 在这里分辨第二位。
                type = GRE;
                // 没有后续匹配时保持单个大于号。
                if (peek(lexer, 0) == '=') { advance(lexer); type = GEQ; }
                // 先认 >=。加 >> 请用 else if 再判 >，避免一次吃掉三位。
                break;
                // 分类结束，统一交给 makeToken。
            case '&': case '|':
            // 两种逻辑运算都要求同一字符重复。
                type = c == '&' ? AND : OR;
                // 先根据首字符选逻辑与或逻辑或。
                if (peek(lexer, 0) == c) advance(lexer);
                // 只有相同的第二位才会被消费。
                else addError(lexer, line);
                // 缺第二位就记 a。若单个符号要用作按位运算，要改这条规则。
                /* 单个 &、| 按对应逻辑符号恢复，原文仍保留，继续扫描。 */
                break;
                // 结束逻辑运算符分支。
            default:
            // 其余字符没有对应的类型。
                /* 题目只定义 &、| 的 a 类错误；其他未知字符跳过。 */
                continue;
                // 首字符已经消费，跳过它重试。
        }
        *token = makeToken(lexer, type, begin, line);
        // 用起止位置复制完整拼写，双字符记号也只返回一个 Token。
        return 1;
        // 告诉 lexerScanAll 可以将它放入单词数组。
    }
}

/* 循环调用 nextToken，产物保存在 lexer->tokens 和 tokenCount，交给 parserInit。 */
void lexerScanAll(Lexer *lexer) {
// 从这里往回看　Compiler.main 会用到这个函数。
    Token token;
    // 临时接收一个 Token。
    while (nextToken(lexer, &token)) {
    // 重复取词直到 nextToken 返回零。
        if (lexer->tokenCount == lexer->tokenCapacity) {
        // 没有空槽才扩容。
            lexer->tokens = growArray(lexer->tokens, &lexer->tokenCapacity,
                                     sizeof(*lexer->tokens));
            // 调整单词数组大小并更新容量。
        }
        lexer->tokens[lexer->tokenCount++] = token;
        // 将新词放入表尾，再递增计数。
    }
}

/* 释放 Token 及其文本和错误表。等语法树、语义和代码生成都不再读叶子后再调。 */
void lexerFree(Lexer *lexer) {
// 从这里往回看　Compiler.main 会用到这个函数。
    size_t i;
    // 准备遍历每个已分配的词。
    for (i = 0; i < lexer->tokenCount; ++i) {
    // 逐项清理，不访问未用的容量。
        free(lexer->tokens[i].lexeme);
        // 释放原始拼写。
        free(lexer->tokens[i].value);
        // 释放独立保存的解码值。
    }
    free(lexer->tokens);
    // 释放词表本身。
    free(lexer->errors);
    // 释放词法诊断。
    memset(lexer, 0, sizeof(*lexer));
    // 重置所有字段，避免遗留悬空指针。
}
