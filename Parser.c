#include <stdio.h>
// 引入文件流和格式化读写。
#include <string.h>
// 引入字符串比较和内存复制。
#include <stdlib.h>
// 引入内存分配、释放及通用工具。

#include "Parser.h"
// 引入递归下降解析器及共享诊断表。
#include "Lexer.h"
// 引入字符扫描器和单词表接口。
#include "Token.h"
// 引入词法类别、原始拼写和源码行号。
#include "Ast.h"
// 引入语法树节点和挂接、释放接口。

AstNode *parseBlock(Parser *parser);
// 提前声明。从左花括号读到右花括号，返回 Block。每次读完 BlockItem 都检查游标是否前进。
AstNode *parseStmt(Parser *parser);
// 提前声明。读一整条语句。新增独立语句在这里分支，连同目标、表达式、分隔符按顺序挂树。
AstNode *parseBlockItem(Parser *parser);
// 提前声明。根据当前 Token 选择声明或语句，返回包住它的 BlockItem。
AstNode *parseExp(Parser *parser);
// 提前声明。普通 Exp 从逻辑或开始，再处理最低优先级的三目。
AstNode *parseUnaryOp(Parser *parser);
// 提前声明。吃掉一个获准的一元符号并包装为 UnaryOp。新增符号还要改调用者的入口判断。
AstNode *parseDecl(Parser *parser);
// 提前声明。按有无 const 在常量与普通声明之间选择，返回 Decl。
AstNode *parseLVal(Parser *parser);
// 提前声明。读变量名和可选的一维下标，停在左值之后。返回的整棵树可交给 analyzeLVal 或 address。
AstNode *parseInitVal(Parser *parser);
// 提前声明。读普通变量初值，可为 Exp、花括号列表或字符串。数元素时跳过逗号和括号。
AstNode *parseConstDecl(Parser *parser);
// 提前声明。读 const、基本类型和一组常量定义，最后检查分号。
AstNode *parseConstExp(Parser *parser);
// 提前声明。读普通表达式并包装成 ConstExp。到这里仅有树，真正整数值在 Codegen.constant 求。
AstNode *parseFuncDef(Parser *parser);
// 提前声明。读普通函数头和 Block。若允许函数原型，右括号后要区分分号和函数体。
AstNode *parseFuncRParams(Parser *parser);
// 提前声明。读非空的实参表达式列表。f(a,b) 有两个 Exp，中间还有一个 COMMA。
AstNode *parseBType(Parser *parser);
// 提前声明。读 int 或 char。函数返回类型可能是 void，另看 parseFuncType。
AstNode *parseCond(Parser *parser);
// 提前声明。读条件并返回 Cond。供 if、while 等使用，包含普通 Exp 没有的逻辑比较层。
AstNode *parseCaseStmt(Parser *parser);
// 提前声明。读一个 case 或 default 标签及后续语句。检查遇下一个标签或右花括号时是否停止。
int isExpStart(Parser *parser);
// 提前声明。回答当前记号能否开始表达式。函数实参、return 和表达式语句会提前问它。
int isFuncDefStart(Parser *parser);
// 提前声明。查看类型、标识符和左小括号，区分全局变量与函数。不会消费输入。
int isDeclStartInBlock(Parser *parser);
// 提前声明。判断块项是否以声明开头。新增声明关键字还要检查全局 parseCompUnit。

/* 给 qsort 的比较函数。先比行号，同一行再比原登记顺序。 */
static int compareErrors(const void *left, const void *right) {
// 给 qsort 的比较函数。先比行号，同一行再比原登记顺序。
    const ParserError *a = left;
    // 把通用比较参数还原为第一条诊断。
    const ParserError *b = right;
    // 取得第二条诊断。

    if (a->line < b->line) return -1;
    // 行号小的排在前面。
    if (a->line > b->line) return 1;
    // 行号大的排在后面。

    if (a->order < b->order) return -1;
    // 同一行优先保留先登记的错误。
    if (a->order > b->order) return 1;
    // 后登记的同一行诊断排在后面。

    return 0;
    // 两个排序键都相同。
}

/* 传诊断表所属的 Parser 和输出流。每行只写第一项，并在函数内关闭流。 */
int parserWriteErrors(Parser *parser, FILE *output){
// 联动检查　缺必要分隔符先选恢复点和行号，再看 addError 和 parserWriteErrors。同一行只输出一项，测试错误时先分行写。
    if(parser->errorCount > 1) qsort(parser->errors, parser->errorCount, sizeof(ParserError), compareErrors);
    // 先按源码行号排序，同一行再看发现次序。

    size_t i;
    // 准备逐个扫描排好序的错误。
    for (i = 0; i < parser->errorCount; ++i) {
    // 枚举本次诊断。
        if(i > 0 && parser->errors[i].line == parser->errors[i - 1].line) continue;
        // 与上一条同行就略过，本项目每行最多写一条。
        if (fprintf(output, "%zu %c\n", parser->errors[i].line,
                    parser->errors[i].code) < 0) {
        // 输出行号和单字母错误码，检测写入失败。
            fclose(output);
            // 写失败也要关文件。
            return 0;
            // 通知 writeResults 失败。
        }
    }
    return fclose(output) == 0;
    // 关闭文件并返回关闭是否成功。
}

/* 传 parser、报错行号和单字符错误码。这里只登记，输出去重在 parserWriteErrors。 */
void addError(Parser *parser, size_t line, char code) {
// 联动检查　缺必要分隔符先选恢复点和行号，再看 addError 和 parserWriteErrors。同一行只输出一项，测试错误时先分行写。
    size_t newCapacity;
    // 暂存准备扩到的容量。
    if(parser->errorCapacity == parser->errorCount){
    // 只有旧表已满才申请新空间。
        newCapacity = parser->errorCapacity == 0 ? 16 : parser->errorCapacity * 2;
        // 首批分配十六项，后续翻倍。
        ParserError *newErrors = realloc(parser->errors, newCapacity * sizeof(ParserError));
        // 先保留旧指针，等重分配成功再替换。

        if (newErrors == NULL) {
        // 分配不到内存就不能可靠记录诊断。
            fprintf(stderr, "内存分配失败\n");
            // 报出内存错误。
            exit(EXIT_FAILURE);
            // 停止编译。
        }

        parser->errors = newErrors;
        // 切换到新位置。
        parser->errorCapacity = newCapacity;
        // 更新可写的容量。
    }

    ParserError *err = &parser->errors[parser->errorCount];
    // 取下一条空记录。
    err->code = code;
    // 写入错误分类。
    err->line = line;
    // 写入应显示的源码行。
    err->order = parser->errorCount++;
    // 记录发现次序，再将总数加一。试读回退必须连这个数一起恢复。
}

/* 从 Lexer 借用 Token 数组，游标归零并转入词法错误记录。不能先释放 Lexer。 */
void parserInit(Parser* parser, Lexer *lexer){
// 从这里往回看　Compiler.main 会用到这个函数。
    parser->tokens = lexer->tokens;
    // 直接借用 Lexer 的单词表。
    parser->tokenCount = lexer->tokenCount;
    // 保存可读范围。
    parser->position = 0;
    // 把游标归到第一个词。
    parser->errors = NULL;
    // 诊断表暂时为空。
    parser->errorCount = 0;
    // 还没有导入任何诊断。
    parser->errorCapacity = 0;
    // 等待 addError 首次扩容。

    for(size_t i = 0; i < lexer->errorCount; i++)
    // 枚举词法阶段已经产生的错误。
        addError(parser, lexer->errors[i].line, lexer->errors[i].code);
        // 合并进同一个列表，随后统一排序。
    
}

/* 释放 Parser 自己的诊断存储。树和词法数组分别由 freeSyntaxTree、lexerFree 回收。 */
void parserFree(Parser *parser){
// 从这里往回看　Compiler.main 会用到这个函数。
    free(parser->errors);
    // 只清理 Parser 自己拥有的错误数组。
    parser->errors = NULL;
    // 清空指针，避免悬空。
    parser->errorCount = 0;
    // 清零使用量。
    parser->errorCapacity = 0;
    // 清零容量。
}

/*
 * 读下面的函数时，把 position 想成指向“下一个还没读的 Token”的箭头。
 *   peek(p, 0) 看当前，peek(p, 1) 看下一个。越界会返回 NULL。
 *   check(p, T) 只回答当前是不是 T，重复调用不会往前走。
 *   take(p, parent) 把当前 Token 挂到 parent 下并前进一格。
 *   match(p, T, parent) 匹配才 take，常用来读可选项或循环里的分隔符。
 *   expect(p, T, parent) 用于必选项。缺 ; ) ] 分别报 i j k，保留当前记号以继续解析。
 *   parseXxx(p) 通常读完一个完整成分并返回子树。appendChild 只把这棵树接到父节点上。
 * 递归或循环前问一句，这次有没有读走东西？若在同一位置、同一条件下再次调用自己，就不会结束。
 */

/* 比较 position 和 tokenCount。这里的位置按 Token 计，不能和 Lexer 的字节位置相加。 */
int atEnd(Parser *parser){
// 从这里往回看　Parser.parseBlock、Parser.parseCaseStmt 会用到这个函数。
    if (parser->position == parser->tokenCount) return 1;
    // 到达单词表尾就返回真，供外层循环停下。
    else return 0;
    // 还留有词，外层可以继续读。
}

/* 传 parser 和偏移，返回 Token * 或 NULL。读 peek(parser,1)->type 前检查越界。 */
Token *peek(Parser *parser, size_t offset){
// 从这里往回看　Parser.check、Parser.isFuncDefStart、Parser.parseCompUnit、Parser.parseUnaryExp 等 会用到这个函数。
    if (parser->position + offset < parser->tokenCount) 
    // 先保证向后看 offset 个记号不会越界。
        return &(parser->tokens[parser->position + offset]);
        // 返回那个记号的地址，游标不动。offset 为 0 时就是当前词。
    else return NULL;
    // 预读超出输入时给空指针，调用者不能直接取 type。
}

/* 比较当前位置与指定枚举，返回 1 或 0。没有消费，适合 if 和 while 的入口。 */
int check(Parser *parser, TokenType expectedType){
// 从这里往回看　Parser.expect、Parser.isDeclStartInBlock、Parser.isExpStart、Parser.isFuncDefStart 等 会用到这个函数。
    if (parser == NULL) return 0;
    // 没有解析器就匹配失败。
    Token *token;
    // 暂存当前词的地址。
    token = peek(parser,0);
    // 只看当前位置，没把词挂进树。
    if(token != NULL && token->type == expectedType) return 1;
    // 类型相符才返回真。即使成功，下一行仍能读到同一个词。
    else return 0;
    // 类型不符或已到结尾，留给其他分支试。
}

/* 只移动一个 Token，不建叶子。想让树保留符号，优先用 take。 */
void advance(Parser *parser){
// 从这里往回看　Parser.take 会用到这个函数。
    if(parser->position < parser->tokenCount) parser->position++;
    // 只往后移一个词。若你已经用了 take，就不需要再移一次。
}

/* 把当前记号挂进给定父节点并前进。适合前面已经 check 过的分支。 */
void take(Parser *parser, AstNode *parent){
// 从这里往回看　Parser.expect、Parser.match、Parser.parseAddExp、Parser.parseCaseStmt 等 会用到这个函数。
    if(parser == NULL || parent == NULL) return;
    // 父节点缺失就无法挂孩子，提前结束。
    Token *token = peek(parser, 0);
    // 取出将要消费的词，例如 PRINTFTK。
    if (token == NULL) return;
    // 已到末尾就停，避免构造空叶子。
    AstNode *child;
    // 准备一个指向新叶子的指针。
    child = newTerminal(token);
    // 将已有 Token 包在终结符节点里。此时叶子有 token，没有 name。
    appendChild(parent, child);
    // 把叶子放到父节点的最后。接收顺序就是后续 nextSibling 的顺序。
    advance(parser);
    // 现在才越过这个词。读完 printf 后，当前词应是左括号。
}

/* 能匹配时消费并挂树，返回 1。没有时不动也不报错，适合可选逗号和 else。 */
int match(Parser *parser, TokenType type, AstNode *parent){
// 从这里往回看　Parser.parseBType、Parser.parseConstDecl、Parser.parseConstDef、Parser.parseConstInitVal 等 会用到这个函数。
    if(check(parser, type) == 1) {
    // 先确认是想要的词，用于可省略的符号，例如第二个参数前的逗号。
        take(parser, parent);
        // 命中时已经挂树并前进，循环体不能再取一次逗号。
        return 1;
        // 告诉调用者这次确实读到了分隔符。
    }
    else return 0;
    // 不匹配时保留当前词。遇到右括号正好结束实参循环。
}

/* 取最后一个已经消费的记号行号。下一条语句跨行时也能把缺分号报在上一行。 */
size_t previousLine(Parser *parser){
// 从这里往回看　Parser.expect 会用到这个函数。
    if(parser->position > 0) return parser->tokens[parser->position - 1].line;
    // 报缺分隔符时定位刚读过的词，跨行也不误报下一行。
    else if(parser->tokenCount > 0) return parser->tokens->line;
    // 还没有读过词时退回首词行号。
    else return 1;
    // 空文件没有 Token 可查，使用第 1 行。
}

/* 必选符号匹配时消费。缺 ;、)、] 时登记诊断，其余不匹配会退出，不能拿它探测可选项。 */
void expect(Parser *parser, TokenType type, AstNode *parent){
// 联动检查　缺必要分隔符先选恢复点和行号，再看 addError 和 parserWriteErrors。同一行只输出一项，测试错误时先分行写。
    if(parser == NULL || parent == NULL) return;
    // 解析器和目标父节点都要存在。
    if(check(parser, type) == 1) {
    // 检查当前是否为必需的记号。
        take(parser, parent);
        // 不缺就挂树并移到下一词。
    }
    else {
    // 必选词缺失，接下来根据缺的是哪种符号判断能否恢复。
        size_t line = previousLine(parser);
        // 缺词时记住上一词所在行。不要吞掉下一条语句的开头。
        if(type == SEMICN) 
        // 检查缺的是不是分号。
            addError(parser, line, 'i');
            // 记 i。cin 缺分号直接复用这一条，不用另写报错。
        else if (type == RPARENT)
        // 判断是否少了右圆括号。
            addError(parser, line, 'j');
            // 记 j。例如 printf 少了结束括号。
        else if (type == RBRACK){
        // 判断是否少了数组下标后的右方括号。
            addError(parser, line, 'k');
            // 记 k。a[i 的恢复由 parseLVal 走到这里。
        }
        else{
        // 这个必选词没有登记恢复规则，转到不可恢复的错误分支。
            exit(2);
            // 其他必需词缺失就退出。新错误码若要恢复，必须另加规则。
        }

        return;
        // 把控制权交还给调用者，缺词分支没有前移。
    };
}

/* 从左花括号读到右花括号，返回 Block。每次读完 BlockItem 都检查游标是否前进。 */
AstNode *parseBlock(Parser *parser){
// 从这里往回看　Parser.parseFuncDef、Parser.parseMainFuncDef、Parser.parseStmt 会用到这个函数。
    AstNode *astnode;
    // 先声明一个指向块根的指针，还没有分配节点。
    astnode = newNonterminal("Block");
    // 建 Block 层，后面按顺序接左括号、各项和右括号。
    expect(parser, LBRACE, astnode);
    // 吃掉左花括号，从下一词开始看块内容。

    while (!atEnd(parser) && !check(parser, RBRACE)){
    // 只要块未结束就继续。右花括号留给循环后的 expect。
        /*
         * a[i]=x; 的 Stmt 直接孩子为 LVal、ASSIGN、Exp、SEMICN。
         * a[i]+1; 的 Stmt 直接孩子只有 Exp、SEMICN。先试读 LVal，发现没有 = 就撤销试读。
         * 回滚同时撤销临时诊断。试读只建树，不会真的执行下标里的函数或自增。
         */
        size_t oldPosition = parser->position;
        // 保存本轮入口，防止新增分支什么词也没读就返回。
        AstNode * contentNode = parseBlockItem(parser);
        // 这个位置可以是声明，也可以是语句，由 parseBlockItem 分流。
        appendChild(astnode, contentNode);
        // 把声明或语句接到 Block 末尾，保持源码顺序。
        size_t newPosition = parser->position;
        // 记住处理完一项后的游标。
        if(oldPosition == newPosition) exit(EXIT_FAILURE);
        // 同一位置原地打转会死循环，这里直接中止。
    }

    expect(parser, RBRACE, astnode);
    // 确认块结束并挂上右花括号，返回检查会用到它的行号。
    return astnode;
    // 把整块交给函数体或嵌套语句。
}

/* 读 int main() 和函数体。main 使用 MAINTK，函数头有独立入口。 */
AstNode *parseMainFuncDef(Parser *parser){
// 从这里往回看　Parser.parseCompUnit 会用到这个函数。
    AstNode *mainNode;
    // 留出保存主函数根的位置。
    char *name = "MainFuncDef";
    // 用 MainFuncDef 区分入口与普通函数。
    mainNode = newNonterminal(name);
    // 创建主函数节点，尚未读任何词。
    expect(parser, INTTK, mainNode);
    // 锁定主函数返回类型 int。
    expect(parser, MAINTK, mainNode);
    // 读的是专用的 main 记号，普通函数名才用 IDENFR。
    expect(parser, LPARENT, mainNode);
    // 打开参数区。
    expect(parser, RPARENT, mainNode);
    // 紧接右括号表示 main 没有形参，缺它时报 j。

    AstNode *blockNode;
    // 临时保存即将读到的函数体。
    blockNode = parseBlock(parser);
    // 交给 parseBlock 读完包括花括号的整块。
    appendChild(mainNode, blockNode);
    // 把函数体挂在参数区后面。
    return mainNode;
    // 返回主函数子树，外层把它接在根的末尾。
}

/* 读全局声明、函数与 main，返回根。若仍有剩余 Token 会释放树并返回 NULL。 */
AstNode *parseCompUnit(Parser *parser){
// 从这里往回看　Compiler.main 会用到这个函数。
    AstNode *root;
    // 准备保存整棵语法树的入口。
    char *name = "CompUnit";
    // 指定编译单元的节点名。
    root = newNonterminal(name);
    // 创建总根，接下来分别读取全局声明、函数和 main。

    while (check(parser, INTTK) || check(parser, CHARTK) || check(parser, STATICTK) || check(parser, CONSTTK)) {
    // 文件开头可能是全局声明，也可能已进入函数区。新类型关键字要检查这里。
        const Token *nextToken = peek(parser, 1);
        // 只看下一个词，不要把类型和名字提前消费掉。

        if (check(parser, INTTK) && nextToken != NULL && nextToken->type == MAINTK) break;
        // 看见 int main 就把整段留给主函数规则。
        if (isFuncDefStart(parser)) break;
        // 看见“类型、函数名、左括号”就结束全局变量区。

        AstNode *declNode = parseDecl(parser);
        // 读完一条全局声明，包括末尾分号。
        appendChild(root, declNode);
        // 按出现次序把它挂入顶层。
    }

    while(isFuncDefStart(parser)) appendChild(root, parseFuncDef(parser));
    // 每次处理一个普通函数，直到下一段不满足函数头。

    AstNode *subTreeNode;
    // 暂存最后一个子树。
    subTreeNode = parseMainFuncDef(parser);
    // 读固定形式的入口函数。
    appendChild(root, subTreeNode);
    // 让 main 成为编译单元最终孩子。

    if (parser->position == parser->tokenCount) return root;
    // 整个文件读完才接受语法树。
    else {
    // 读完 main 还有词，整棵树不能当作成功结果交出去。
        freeSyntaxTree(root);
        // 有剩余记号时释放刚刚构造的半成品。
        return NULL;
        // 用空树通知主程序解析失败。
    }
}

/* 根据当前 Token 选择声明或语句，返回包住它的 BlockItem。 */
AstNode *parseBlockItem(Parser *parser){
// 从这里往回看　Parser.parseBlock 会用到这个函数。
    AstNode *BlockItem = newNonterminal("BlockItem");
    // 每个块内项目包一层，下面二选一接 Decl 或 Stmt。

    if (isDeclStartInBlock(parser)) {
    // 先判断声明开头。若新增类型只改 parseBType，块内声明仍可能落到语句分支。
        AstNode *DeclNode = parseDecl(parser);
        // 读一整条声明，包括最后的分号。
        appendChild(BlockItem, DeclNode);
        // 把这条声明挂成块项的孩子。
    } else {
    // 不符合声明开头，交给语句入口决定具体形式。
        AstNode *stmtNode = parseStmt(parser);
        // 其余交给语句入口，cin 在 parseStmtPart 里接住。
        appendChild(BlockItem, stmtNode);
        // 另一种情况把完整语句挂进块项。
    }

    return BlockItem;
    // 交回单个块项，下一项由 parseBlock 继续读。
}

/* 把一个整型或字符字面量包装为 Number。负号在上层 UnaryOp 处理。 */
AstNode *parseNumber(Parser *parser){
// 从这里往回看　Parser.parseCaseStmt、Parser.parsePrimaryExp 会用到这个函数。
    AstNode *numberNode = newNonterminal("Number");
    // 给数字或字符字面量套一层统一的 Number。

    if(check(parser, INTCON) || check(parser, CHARCON)){
    // 整数字面量和字符字面量都归入 Number。
        take(parser, numberNode);
        // 叶子仍保留原始类型，生成阶段可据此选择 i32 或 i8。
    } else exit(EXIT_FAILURE);
    // 其他词无法构成 Number，检查上层是否漏掉新的表达式开头。

    return numberNode;
    // 交给 PrimaryExp 或 case 分支使用，具体数值要继续取叶子。
}

/*
 * 先读懂一条普通表达式。分析 a+2*3 时，调用从上往下，建好的子树从下往上返回。
 *   Exp → AddExp → MulExp → UnaryExp → PrimaryExp → LVal → IDENFR a
 *   各层即使没有运算符也能只包一个孩子。单独一个 a 也走这条路。
 *   parseMulExp 读完 a 看见 + 就停，把 + 留给 parseAddExp。
 *   加号右边再调 parseMulExp，一次读完 2*3，因此得到 a+(2*3)。
 *
 * PrimaryExp 是基本表达式，三种选项是 LVal、Number、( Exp )。括号把整个表达式当一个整体。
 * UnaryExp 还可以表示 -a、!a、f(x) 或类型转换。它的第一个孩子决定后面怎么读。
 * LVal 是标识符加可选下标。a[1] 是左值，1 是数字。const 变量也能建成 LVal，能否修改交给语义层。
 */

/* 读括号表达式、左值或数字。返回 PrimaryExp。调用时游标必须还在该成分开头。 */
AstNode *parsePrimaryExp(Parser *parser){
// 从这里往回看　Parser.parseUnaryExp 会用到这个函数。
    AstNode *PrimaryExpNode = newNonterminal("PrimaryExp");
    // 统一包装括号、左值和字面量三种基础表达式。

    if(check(parser, LPARENT)){
    // 当前左括号属于分组。形如 (int)x 的转换已在上一层分流。
        take(parser, PrimaryExpNode);
        // 把左括号挂到 PrimaryExp 的第一个位置。

        AstNode *ExpNode = parseExp(parser);
        // 递归读括号中的普通表达式。要支持括号内条件时还得考虑 parseCond。
        appendChild(PrimaryExpNode, ExpNode);
        // 左右括号之间挂完整表达式，生成时要跳过左括号。

        expect(parser, RPARENT, PrimaryExpNode);
        // 收掉右括号，缺失时由 expect 记 j。
    } else if (check(parser, IDENFR)) {
    // 此处名字作为变量使用。函数调用已由 parseUnaryExp 提前处理。
        AstNode *LValNode = parseLVal(parser);
        // 连同可能的 [i] 一起读完，得到一棵 LVal。
        appendChild(PrimaryExpNode, LValNode);
        // 普通变量取值时，LVal 在 PrimaryExp 下面一层。
    }else {
    // 括号和名字都不匹配，剩下的分支应为字面量。
        AstNode *numberNode = parseNumber(parser);
        // 剩余合法分支是数字或字符常量。
        appendChild(PrimaryExpNode, numberNode);
        // 挂的是 Number 节点，它下面才是具体字面量。
    }

    return PrimaryExpNode;
    // 将完整基础项交给一元层。
}

/* 区分前缀运算、函数调用、显式转换和普通基本表达式。 */
/*
 * 自增的树可以直接对照 Semantic.c 的 first、Codegen.c 的 a，它们都指向第一列。
 *
 *   源码       UnaryExp 的第一个孩子           第二个孩子
 *   i          PrimaryExp → LVal(i)            无
 *   -i         UnaryOp → MINU                  UnaryExp → PrimaryExp → LVal(i)
 *   ++i        UnaryOp → BET                   LVal(i)
 *   i++        LVal(i)                         UnaryOp → BET
 *   a[i]++     LVal(a[i])                      UnaryOp → BET
 *   f()        IDENFR f                        LPARENT，后面还有 RPARENT
 *
 * 箭头表示下一层，两列之间走 nextSibling。这里用 parseUnaryOp 包住了 BET。
 * 若改用 take 直接挂 BET，树就少一层，语义和生成的取法也得一起改。
 */
AstNode *parseUnaryExp(Parser *parser){
// 联动检查　新前缀能当表达式首词才扩 isExpStart。包成 UnaryOp 才扩 parseUnaryOp。后缀先排除 f()，读完 parseLVal 再看。同步 analyzeExpr、expression，允许常量再查 constant 和 constantChar。
    AstNode *UnaryExpNode = newNonterminal("UnaryExp");
    // 先建同一个父节点，接下来由孩子的种类和顺序区分各种一元形式。

    if (check(parser,LENTK) || check(parser,SUMTK)) {
    // 数组内建只读一个数组名。
        take(parser,UnaryExpNode);
        // 保留具体操作，后面靠它区分长度和求和。
        expect(parser,LPARENT,UnaryExpNode);
        // 读左括号。
        appendChild(UnaryExpNode,parseLVal(parser));
        // 用已有左值节点，语义层会拒绝标量与单个元素。
        expect(parser,RPARENT,UnaryExpNode);
        // 缺右括号报 j。
        return UnaryExpNode;
        // 数组名作为整体传入。
    }
    if (match(parser,MATCHTK,UnaryExpNode) || match(parser,ABSTK,UnaryExpNode) || match(parser,CLAMPTK,UnaryExpNode)) {
    // match(x, k1, v1, k2, v2, fallback) 按次序匹配。
        expect(parser,LPARENT,UnaryExpNode);
        // 开始参数表。
        if (!check(parser,RPARENT)) appendChild(UnaryExpNode,parseExp(parser));
        // 空参数交给语义层报 d，非空时读第一项。
        while (match(parser,COMMA,UnaryExpNode)) appendChild(UnaryExpNode,parseExp(parser));
        // 先收齐候选项，由语义检查配对。
        expect(parser,RPARENT,UnaryExpNode);
        // 用原来的 j 恢复缺右括号。
        return UnaryExpNode;
        // 独立的前缀结构，不能落入普通函数解析。
    }
    if (check(parser, PLUS) || check(parser, MINU) || (check(parser, NOT) || check(parser, INVTTK))){
    // 只判断当前能否走普通前缀。改成新的前缀要核对 isExpStart 和 parseUnaryOp。
        appendChild(UnaryExpNode, parseUnaryOp(parser));
        // 把一元符号包成 UnaryOp。后面判断正负号要到它的第一个孩子取 Token。
        /* -2+3 只递归读 2，+3 留给外层。这里若调 parseExp，会把它读成 -(2+3)。 */
        appendChild(UnaryExpNode, parseUnaryExp(parser));
        // 递归读同一层，-a*b 只把 a 交给负号。若必须可写就改走 parseLVal。
    } 
    /* 前置 ++ 已经确定目标必须是左值，所以接 parseLVal。它也能读完整的 a[i]。 */
    else if ((check(parser, BET) || check(parser, DECTK))){
    // 当前词就是 ++，这里走前置形式。别先让普通一元分支拦走它。
        appendChild(UnaryExpNode, parseUnaryOp(parser));
        // 先挂 UnaryOp，其内部叶子是 BET，游标移到目标名字。
        appendChild(UnaryExpNode, parseLVal(parser));
        // 再读完整左值，语义通过符号节点的 nextSibling 找到它。
    }
    else if(check(parser, IDENFR) && parser->position + 1 < parser->tokenCount && peek(parser, 1)->type == LPARENT){
    // 先认名字后面紧跟左括号的调用。给 i++ 增分支时别先截走 f() 的名字。
        expect(parser, IDENFR, UnaryExpNode);
        // 函数名直接成为第一个叶子，生成阶段据此转入 call。
        expect(parser, LPARENT, UnaryExpNode);
        // 读掉左括号，下一词才可能是首个实参。
        if(isExpStart(parser)) appendChild(UnaryExpNode, parseFuncRParams(parser));
        // 用 isExpStart 区分 f() 和 f(++i)。漏登记前缀时，会误把有参数当无参数。
        expect(parser, RPARENT, UnaryExpNode);
        // 收掉调用的右括号，缺失时记 j。
    }
    else if(check(parser, IDENFR)){
    // 已排除函数调用，剩下的名字可能是普通变量或后置自增。
        /*
         * 函数调用已在上面分流。现在先读完整左值，再看紧随其后的符号。
         * a[i]++ 和 a[i]+1 的第二个记号都是 [，只看 peek(parser, 1) 分不出来。
         * parseLVal 返回后，前一个例子停在 BET，后一个停在 PLUS。
         */
        AstNode * lval = parseLVal(parser);
        // 先读完名字和可选下标，临时保留这棵树，尚未决定怎么挂。
        if((check(parser, BET) || check(parser, DECTK))){
        // 现在看的才是整个左值后面的词，支持 a[i]++。
            appendChild(UnaryExpNode, lval);
            // 先挂 LVal。它在第一个位置就是后置写法的特征。
            appendChild(UnaryExpNode, parseUnaryOp(parser));
            // 后挂 UnaryOp，同时消耗 BET，后面的加号留给外层。
        } else {
        // 名字后面没有后置自增，沿用普通变量的结构，让现有取值逻辑仍然有效。
            /*
             * 此时 a[i] 已经读完。补回普通表达式的 PrimaryExp 层，不动游标。
             * 再调 parsePrimaryExp 就会从 + 开始读，原来的左值已经过去了。
             */
            AstNode *PrimaryExpNode = newNonterminal("PrimaryExp");
            // 没有 ++ 时补回普通变量的包装层，保持原来的树形。
            appendChild(UnaryExpNode, PrimaryExpNode);
            // 先接上 PrimaryExp 这一层。
            appendChild(PrimaryExpNode, lval);
            // 复用已经读好的左值，不再消费一次名字或下标。
        }
        
    }
    else if(check(parser, LPARENT) && parser->position + 1 < parser->tokenCount && (peek(parser, 1)->type == INTTK || peek(parser, 1)->type == CHARTK)){
    // 用括号后的类型词区分 (int)x 与 (x)。扩展类型时同步检查这里。
        expect(parser, LPARENT, UnaryExpNode);
        // 消费强制转换的左括号。
        appendChild(UnaryExpNode, parseBType(parser));
        // 保留目标类型，语义读 readDeclType，生成读 dtype。
        expect(parser, RPARENT, UnaryExpNode);
        // 结束类型部分，后面才是要转换的值。
        appendChild(UnaryExpNode, parseUnaryExp(parser));
        // 读取转换对象并放在最后，后续通过 lastChild 取它。
    }
    else {
    // 其他情况转入基础表达式，复用已有分组和数字规则。
        AstNode *PrimaryExpNode = parsePrimaryExp(parser);
        // 未命中特殊形式时，交给分组、字面量或变量分支。
        appendChild(UnaryExpNode, PrimaryExpNode);
        // 单孩子的 UnaryExp 只包一层，后面可直接递归取值。
    }

    return UnaryExpNode;
    // 返回这一项，若下一词是乘除号就留给上一层。
}

/* 乘除模层，循环把已有树挂在左侧形成左结合。新同级运算符加到 while 条件。 */
/*
 * 例子 a/b/c。第一次循环把 a、/、b 挂到新父节点，第二次把整棵 (a/b) 放在左边。
 * 最终三个直接孩子为 MulExp(a/b)、DIV、UnaryExp(c)。因此生成阶段可以按左、符号、右来取。
 * 若新增同级二元运算，还要看 Semantic.c 的 allowed 和 Codegen.c 的运算分发。
 */
static AstNode *parsePowExp(Parser *parser) {
// 幂比乘法紧，比一元前缀松。
    AstNode *left=parseUnaryExp(parser);
    // 没有幂时直接沿用原先的一元树。
    if (!check(parser,POWTK)) return left;
    // 看不到双星号就交回外层。
    AstNode *node=newNonterminal("PowExp");
    // 只为真正的幂运算增加这一层。
    appendChild(node,left);
    // 左边为底数。
    take(parser,node);
    // 先消费双星号，防止不推进的递归。
    appendChild(node,parsePowExp(parser));
    // 递归读右边，2**3**2 等于 2**9。
    return node;
    // 上层乘法把整棵幂树当成一个操作数。
}
AstNode *parseMulExp(Parser *parser){
// 联动检查　同级加符号改 while 和 analyzeExpr 的 allowed。插入新层要改上一层的首项与右项，再登记新层名。核对 constant、expression，新 IR 再看 translate 和 arithmetic。
    AstNode *MulExpNode_left = newNonterminal("MulExp");
    // 先建只含首项的 MulExp，之后每多一个同级运算就多包一层。
    AstNode *UnaryExpNode = parsePowExp(parser);
    // 从更紧的 PowExp 读首项。插入新层时这处和下面的右项调用要一起改。
    appendChild(MulExpNode_left, UnaryExpNode);
    // 把首项挂在左树下面，即使没有运算符也保留本层节点。

    while(check(parser, MULT) || check(parser, DIV) || check(parser, MOD) ||
          check(parser,BANDTK) || check(parser,BORTK) || check(parser,BXORTK) ||
          check(parser,RANGETK) || check(parser,MINTK) || check(parser,MAXTK)){
    // 下一词仍是乘、除、取余就继续。增加同级运算还要到 analyzeExpr 检查 allowed。
        AstNode *parent = newNonterminal("MulExp");
        // 为这次运算新建 MulExp 父节点，不能把三项直接塞回原左树。
        appendChild(parent, MulExpNode_left);
        // 旧树整体挂到左边，连续运算时自然先算左边。

        take(parser, parent);
        // 把刚才看见的符号吃掉，放在两个操作数中间。

        AstNode *UnaryExpNode_next = parsePowExp(parser);
        // 右项也从 parsePowExp 开始，下一次同级运算由外面的循环处理。
        appendChild(parent, UnaryExpNode_next);
        // 补上第三个孩子，现在按左树、符号、右项排列。

        MulExpNode_left = parent;
        // 把刚拼完的树当作新左边，继续看是否还有同级符号。
    }

    return MulExpNode_left;
    // 返回完整的 MulExp 树，优先级更低的运算留给调用者。
}

/* 组合乘法层，构造左结合加减。若插入新优先级，同时改第一次读取和循环右侧。 */
AstNode *parseAddExp(Parser *parser){
// 联动检查　同级加符号改 while 和 analyzeExpr 的 allowed。插入新层要改上一层的首项与右项，再登记新层名。核对 constant、expression，新 IR 再看 translate 和 arithmetic。
    AstNode *AddExpNode_left = newNonterminal("AddExp");
    // 先建只含首项的 AddExp，之后每多一个同级运算就多包一层。
    AstNode *MulExpNode = parseMulExp(parser);
    // 从更紧的 MulExp 读首项。插入新层时这处和下面的右项调用要一起改。
    appendChild(AddExpNode_left, MulExpNode);
    // 把首项挂在左树下面，即使没有运算符也保留本层节点。

    while(check(parser, PLUS) || check(parser, MINU)){
    // 下一词仍是加、减就继续。增加同级运算还要到 analyzeExpr 检查 allowed。
        AstNode *parent = newNonterminal("AddExp");
        // 为这次运算新建 AddExp 父节点，不能把三项直接塞回原左树。
        appendChild(parent, AddExpNode_left);
        // 旧树整体挂到左边，连续运算时自然先算左边。

        take(parser, parent);
        // 把刚才看见的符号吃掉，放在两个操作数中间。

        AstNode *UnaryExpNode_next = parseMulExp(parser);
        // 右项也从 parseMulExp 开始，下一次同级运算由外面的循环处理。
        appendChild(parent, UnaryExpNode_next);
        // 补上第三个孩子，现在按左树、符号、右项排列。

        AddExpNode_left = parent;
        // 把刚拼完的树当作新左边，继续看是否还有同级符号。
    }

    return AddExpNode_left;
    // 返回完整的 AddExp 树，优先级更低的运算留给调用者。
}

/* 普通 Exp 从逻辑或开始，再处理最低优先级的三目。 */
AstNode *parseLOrExp(Parser *parser);
// 普通表达式现在可以用关系、短路和三目运算。
AstNode *parseExp(Parser *parser){
// 联动检查　本版 ConstExp 和 Cond 都调用 parseExp。比加法更松的新层要检查 parseRelExp 或更外层，常量题同步 constant。
    AstNode *ExpNode = newNonterminal("Exp");
    // 建普通表达式入口，区别于 Cond 和 ConstExp。
    AstNode *v=parseLOrExp(parser);
    // 先读取优先级高于三目的完整条件。
    while (v->firstChild==v->lastChild && v->firstChild && strcmp(v->name,"AddExp")) {
    // 没有实际比较或逻辑操作时恢复旧 Exp 的树形。
        AstNode *inner=v->firstChild;
        // 取下唯一的子树，它仍然由返回的树持有。
        v->firstChild=v->lastChild=NULL;
        // 避免释放已经取下的孩子。
        freeSyntaxTree(v);
        // 清理无运算的空包装层。
        v=inner;
        // 继续找实际参与运算的层次。
    }
    appendChild(ExpNode,v);
    // 三目条件或普通表达式值。
    if (match(parser,QUESTK,ExpNode)) {
    // 遇到问号才读两个分支。
        appendChild(ExpNode,parseExp(parser));
        // 问号后是真分支。
        expect(parser,COLON,ExpNode);
        // 冒号隔开两个分支。
        appendChild(ExpNode,parseExp(parser));
        // 递归使嵌套三目按右结合读取。
    }
    return ExpNode;
    // 交给使用这个值的语句、下标或实参列表。
}

/* 可选表达式的入口判断。加前缀符号时别忘了 return 和实参列表。 */
/*
 * 这里仅决定“要不要开始解析”。即使 parseUnaryExp 已支持新前缀，入口漏登记也会
 * 让 return 后的值、函数第一个实参、独立表达式语句被跳过。后缀表达式仍以 IDENFR 开头。
 */
int isExpStart(Parser *parser){
// 联动检查　新前缀能当表达式首词才扩 isExpStart。包成 UnaryOp 才扩 parseUnaryOp。后缀先排除 f()，读完 parseLVal 再看。同步 analyzeExpr、expression，允许常量再查 constant 和 constantChar。
    if (check(parser,LENTK) || check(parser,SUMTK) || check(parser,ABSTK) || check(parser,CLAMPTK) ||
        check(parser, MATCHTK) || check(parser, INTCON) || 
    // match 和整数字面量可以起头，例如 return 3。
        check(parser, CHARCON) || 
        // 字符字面量可以起头，例如 f('a')。
        check(parser, LPARENT) || 
        // 括号表达式和显式转换都从这里获准进入。
        check(parser, PLUS) || 
        // 这里的 + 是一元正号。新前缀 ++ 要有单独的记号。
        check(parser, MINU) ||
        // 这里的 - 是一元负号。只在中间出现的二元运算符不用登记。
        (check(parser, NOT) || check(parser, INVTTK)) ||
        // 允许 !x 开头。添加其他独立前缀时在这一组并列判断。
        check(parser, IDENFR) ||
        // 旧的标识符入口保留，覆盖 i++、普通 i 和函数调用。
        (check(parser, BET) || check(parser, DECTK))) 
        // 允许 ++ 本身作为第一个词。用 ++i 单句、return ++i 和 f(++i) 验证。
            return 1;
            // 返回“可以开始”，没有消耗任何词。语法能否成立还要继续解析。
    else return 0;
    // 调用者会跳过可选表达式。只在 return 或首实参失效时先查本表。
}

/* 吃掉一个获准的一元符号并包装为 UnaryOp。新增符号还要改调用者的入口判断。 */
AstNode *parseUnaryOp(Parser *parser){
// 联动检查　新前缀能当表达式首词才扩 isExpStart。包成 UnaryOp 才扩 parseUnaryOp。后缀先排除 f()，读完 parseLVal 再看。同步 analyzeExpr、expression，允许常量再查 constant 和 constantChar。
    AstNode *UnaryOpNode = newNonterminal("UnaryOp");
    // 建运算符包装层。若直接 take 到 UnaryExp，得到的树会少这一层。

    if(check(parser, PLUS) || check(parser, MINU) || (check(parser, NOT) || check(parser, INVTTK)) || (check(parser, BET) || check(parser, DECTK))) 
    // 前置和后置都调用这里，必须允许 BET，下面的 take 才能推进游标。
        take(parser, UnaryOpNode);
        // 取走符号，给下一层留下操作数。漏掉它可能让递归一直停在原处。

    return UnaryOpNode;
    // 返回符号子树，操作数由调用者接到它的右边。
}

/* 读 int 或 char。函数返回类型可能是 void，另看 parseFuncType。 */
AstNode *parseBType(Parser *parser){
// 联动检查　新增类型逐处搜 CHARTK。核对全局、块内、返回、形参和强转入口，再走 readDeclType、BaseType、dtype、ty、cast 和 Mips.type，确认存取宽度。
    AstNode *BTypeNode = newNonterminal("BType");
    // 建基本类型节点，实际是 int 还是 char 要看下面的词。

    if(!match(parser, INTTK, BTypeNode) && !match(parser, CHARTK, BTypeNode)) exit(EXIT_FAILURE);
    // 按顺序尝试 int、char，读到一个即停止。新增类型还要检查各处声明入口。

    return BTypeNode;
    // 返回类型子树，变量声明、形参和强转都用它。
}

/* 一个变量的名称、数组长度和可选初值。 */
/*
 * int a[3]={4,5}, b; 只有一个 VarDecl，里面有两个 VarDef。BType 在它们的父节点。
 * a 的长度在 ConstExp 下，初值在 InitVal 下。新增声明式输入先看是否能复用原有的 = Exp。
 * 若题面换成新分隔符，保留原初始化分支，检查全局、局部、static 分别允许哪些形式。
 */
AstNode *parseVarDef(Parser *parser){
// 联动检查　声明和初值按每个定义分别看。长度是 ConstExp，实际数量只数列表内的值。语义阶段要报错就要能在这里取得长度，生成阶段的 Var.count 建立得更晚。
    AstNode *VarDefNode = newNonterminal("VarDef");
    // 每个变量单独建 VarDef，逗号分隔的多个变量共用前面的 BType。

    expect(parser, IDENFR, VarDefNode);
    // 名字是定义的第一个孩子，声明时据此登记符号。

    if(match(parser, LBRACK, VarDefNode)){
    // 可选的左方括号已消费，接下来必须读数组长度。
        appendChild(VarDefNode, parseConstExp(parser));
        // 声明中的长度是 ConstExp，访问时的下标才是 Exp。
        expect(parser, RBRACK, VarDefNode);
        // 读完数组长度后收右方括号，少了记 k。
    }

    if(match(parser, ASSIGN, VarDefNode)) {
    // 有等号才读初始化。声明时输入如果已经是普通函数调用，可以复用这条路。
        if (check(parser,CINTK)) take(parser,VarDefNode);
        // 局部标量可用 int x=cin，类型由外面的声明给出。
        else appendChild(VarDefNode, parseInitVal(parser));
        // 其他初始化仍按原来的表达式、列表或字符串处理。
        // 解析等号后的初值，分号由外面的声明读取。

    }
    return VarDefNode;
    // 返回一个变量的定义，逗号或分号由外层消费。
}

/* 读一整条普通变量声明，含可选 static、类型和多个 VarDef。 */
AstNode *parseVarDecl(Parser *parser){
// 从这里往回看　Parser.parseDecl 会用到这个函数。
    AstNode *VarDeclNode = newNonterminal("VarDecl");
    // 建整条普通声明，可能包含多个 VarDef。

    match(parser, STATICTK, VarDeclNode);
    // 允许可选的 static。语义和生成也要保留存储期信息。
    appendChild(VarDeclNode, parseBType(parser));
    // 先挂这批变量共用的类型。若有 static，类型并非第一个孩子。
    appendChild(VarDeclNode, parseVarDef(parser));
    // 先读第一个名字及其可选初值，后续定义共用同一类型。

    while(match(parser, COMMA, VarDeclNode))
    // 逗号已被读取。每次多一个名字就再解析一个定义。
        appendChild(VarDeclNode, parseVarDef(parser));
        // 逗号后再读一个变量定义，不能重读类型。
    
    expect(parser, SEMICN, VarDeclNode);
    // 结束整条声明，多个定义共用这一个分号。

    return VarDeclNode;
    // 将整条普通声明交回 Decl 外层。
}

/* 按有无 const 在常量与普通声明之间选择，返回 Decl。 */
AstNode *parseDecl(Parser *parser){
// 从这里往回看　Parser.parseBlockItem、Parser.parseCompUnit 会用到这个函数。
    AstNode *DeclNode = newNonterminal("Decl");
    // 建声明包装层，让块内和全局入口共用分流逻辑。
    
    if(check(parser, CONSTTK))
    // const 声明必须有初值，普通变量可以没有。
        appendChild(DeclNode, parseConstDecl(parser));
        // 交给常量声明处理 const 和必需的初值。
    else
    // 没有 const，按普通变量声明处理。
        appendChild(DeclNode, parseVarDecl(parser));
        // 其他声明交给普通变量分支，初值可以省略。

    return DeclNode;
    // 把带具体种类的声明交回当前作用域。
}

/* 判断块项是否以声明开头。新增声明关键字还要检查全局 parseCompUnit。 */
int isDeclStartInBlock(Parser *parser){
// 联动检查　新增类型逐处搜 CHARTK。核对全局、块内、返回、形参和强转入口，再走 readDeclType、BaseType、dtype、ty、cast 和 Mips.type，确认存取宽度。
    if (check(parser, INTTK) || check(parser, CHARTK) || check(parser, STATICTK) || check(parser, CONSTTK)) return 1;
    // 块内只靠这个集合区分声明和语句。加类型还要核对 parseCompUnit 和函数参数入口。
    else return 0;
    // 让块项按语句解析。新类型漏在这里时可能误走表达式。
}

/* 解析名称和可选的下标，赋值左侧和数组元素共用。 */
/*
 * LVal → IDENFR [ '[' Exp ']' ]，外层方括号表示可选，带引号的才是源码字符。
 * a[i+1] 的下标可以很长，交给 parseExp 读到 ] 前。不要用固定偏移猜它在哪里结束。
 */
AstNode *parseLVal(Parser *parser){
// 联动检查　先用 analyzeLVal 查下标和结果类型。写入时再查 Symbol.isConst，空指针要拦住。生成只求位置用 address，读取标量用 expression。新下标维数还要改声明与形参。
    AstNode *LValNode = newNonterminal("LVal");
    // 建左值子树。它只描述名字和下标，读数或写回由外层决定。

    expect(parser, IDENFR, LValNode);
    // 第一个孩子必须是变量名。后续查表都从这个叶子取 lexeme。

    if(match(parser, LBRACK, LValNode)){
    // 有左方括号就吃掉，只有变量名时直接返回。二维下标需考虑重复读取。
        appendChild(LValNode, parseExp(parser));
        // 数组下标是表达式，可以是 i+1 或 f()。整个目标仍是一个 LVal。
        expect(parser, RBRACK, LValNode);
        // 读到右方括号才能继续看后缀，缺失时记 k。
    }

    return LValNode;
    // 交回完整目标，游标已越过可能存在的下标。
}

/* 语句入口。标识符开头先试读左值，若不是赋值就同时回滚位置和试读产生的错误。 */
/*
 * 加语句时先在纸上列直接孩子。例 cin >> a[i]; 按关键字、双大于、LVal、分号依次挂树。
 * 关键字入口先 check 再 take，必需的符号用 expect，允许重复的目标才用 while(match(...))。
 * 若按题面可读多个左值，后两层要遍历所有 LVal，childNamed / child 只返回第一个。
 * 若加 for，两个分号必须分清哪一段结束。可省略的初始化、条件、更新最好用不同节点名包住。
 * 先看本段结束符再决定是否解析。parseStmt 会自己读分号，不宜拿它直接读右括号前的更新。
 */
static int assignmentStart(Parser *parser) {
// 普通赋值、复合赋值和 for 子句使用同一识别条件。
    return check(parser,ASSIGN) || check(parser,PLUSEQ) || check(parser,MINUSEQ) ||
           check(parser,MULEQ) || check(parser,DIVEQ) || check(parser,MODEQ) || check(parser,XOREQ);
           // 这里不吃词，语句分支负责保存实际符号。
}
static AstNode *parseClause(Parser *parser, TokenType stop) {
// for 的初始化和更新允许逗号分隔的赋值或表达式。
    AstNode *group=newNonterminal(stop==SEMICN?"ForInit":"ForStep");
    // 两个区段分别命名，空子句也有节点。
    if (stop==SEMICN && isDeclStartInBlock(parser)) {
    // 允许 for(int i=0;...) 的声明写法。
        appendChild(group,parseDecl(parser));
        // 声明本身已经消费第一个分号。
        return group;
        // 不要重复读分号。
    }
    while (!check(parser,stop) && !atEnd(parser)) {
    // 空子句直接交还外层。
        AstNode *part=newNonterminal("Stmt");
        // 复用原有赋值和表达式语句的语义及 IR。
        size_t pos=parser->position, errors=parser->errorCount;
        // 试读之前记录游标和诊断数。
        AstNode *lv=check(parser,IDENFR)?parseLVal(parser):NULL;
        // 名字可能是赋值，也可能是调用或后缀。
        if (lv && assignmentStart(parser)) {
        // 确定目标后保留左值树。
            appendChild(part,lv);
            // 把左边作为第一个孩子。
            take(parser,part);
            // 保留实际的赋值符号。
        } else {
        // 回到普通表达式的起点。
            freeSyntaxTree(lv);
            // 试读树不再需要。
            parser->position=pos;
            // 恢复原来的词。
            parser->errorCount=errors;
            // 同时撤销试读诊断。
        }
        appendChild(part,parseExp(parser));
        // 读取赋值右侧或完整表达式。
        appendChild(group,part);
        // 按源程序次序保存每一项。
        if (!match(parser,COMMA,group)) break;
        // 没有下一个子句时退出。
    }
    expect(parser,stop,group);
    // 前段在分号结束，末段在右括号结束。
    return group;
    // 返回有序子句列表。
}
static AstNode *parseStmtPart(Parser *parser,int allowElif);
// 只允许前一个分支主动接入 elif。
AstNode *parseStmt(Parser *parser){
// 普通语句入口。
    return parseStmtPart(parser,0);
    // 此处不能单独写 elif。
}
static AstNode *parseStmtPart(Parser *parser,int allowElif){
// 分支链复用普通语句解析。
// 联动检查　新增关键词语句对照 printf，往后接 analyzeStmt 和 statement。名字开头的 += 在试读 LVal 后分流，保留原回退。能返回值的写法还要看表达式入口。
    AstNode *stmtNode = newNonterminal("Stmt");
    // 为整条语句建父节点。不同语句靠第一个孩子区分。
    if (check(parser,CINTK) || check(parser,COUTTK)) {
    // 两种流语句都有一个必选项和若干链式项。
        int input=check(parser,CINTK);
        // 输入要接地址，输出接字符串或普通表达式。
        take(parser,stmtNode);
        // 保存关键字供后两阶段区分方向。
        do {
        // 至少处理一次。
            expect(parser,input?INTOTK:OUTTK,stmtNode);
            // 消费 >> 或 <<。
            if (input) appendChild(stmtNode,parseLVal(parser));
            // 读完整左值，包括数组下标。
            else if (!match(parser,STRCON,stmtNode)) appendChild(stmtNode,parseExp(parser));
            // 字符串直接挂叶子，其余交给表达式。
        } while (check(parser,input?INTOTK:OUTTK));
        // 链式语句按原顺序排列。
        expect(parser,SEMICN,stmtNode);
        // 缺少分号沿用 i。
        return stmtNode;
        // 整句结束。
    }
    if (match(parser,SWAPTK,stmtNode)) {
    // 交换两个可写目标。
        expect(parser,LPARENT,stmtNode);
        // 开始左值对。
        appendChild(stmtNode,parseLVal(parser));
        // 第一个地址。
        expect(parser,COMMA,stmtNode);
        // 两个目标之间的逗号。
        appendChild(stmtNode,parseLVal(parser));
        // 第二个地址。
        expect(parser,RPARENT,stmtNode);
        // 收右括号。
        expect(parser,SEMICN,stmtNode);
        // 结束语句。
        return stmtNode;
        // 交回交换节点。
    }
    if (check(parser,TIMESTK) || check(parser,FOREACHTK)) {
    // 定次循环和数组遍历都只需要一个循环体。
        int each=check(parser,FOREACHTK);
        // 先记住是哪一种循环。
        take(parser,stmtNode);
        // 吃掉起始关键字。
        expect(parser,LPARENT,stmtNode);
        // 读取头部。
        if (each) {
        // foreach 使用已有变量保存元素副本。
            appendChild(stmtNode,parseLVal(parser));
            // 每一轮要写入的位置。
            expect(parser,COLON,stmtNode);
            // 冒号隔开目标与源数组。
            appendChild(stmtNode,parseLVal(parser));
            // 必须是已知长度的数组名。
        } else appendChild(stmtNode,parseExp(parser));
        // times 的次数是普通表达式。
        expect(parser,RPARENT,stmtNode);
        // 头部结束。
        appendChild(stmtNode,parseStmt(parser));
        // 循环体可以嵌套任何语句。
        return stmtNode;
        // 后面不额外消费分号。
    }
    if (match(parser,FORTK,stmtNode)) {
    // 三段式 for。
        expect(parser,LPARENT,stmtNode);
        // 进入循环头。
        appendChild(stmtNode,parseClause(parser,SEMICN));
        // 初始化段自己读完分号。
        if (!check(parser,SEMICN)) appendChild(stmtNode,parseCond(parser));
        // 空条件表示一直循环。
        expect(parser,SEMICN,stmtNode);
        // 分隔条件和更新。
        appendChild(stmtNode,parseClause(parser,RPARENT));
        // 更新段消费右括号。
        appendChild(stmtNode,parseStmt(parser));
        // 最后一个直接 Stmt 是循环体。
        return stmtNode;
        // 结束循环解析。
    }
    if (check(parser,DOTK) || check(parser,REPEATTK)) {
    // 两种后测循环的结构一致。
        int until=check(parser,REPEATTK);
        // repeat 以 until 收尾。
        take(parser,stmtNode);
        // 记录具体的循环方向。
        appendChild(stmtNode,parseStmt(parser));
        // 先读循环体。
        expect(parser,until?UNTILTK:WHILETK,stmtNode);
        // 根据开头识别对应关键字。
        expect(parser,LPARENT,stmtNode);
        // 条件开始。
        appendChild(stmtNode,parseCond(parser));
        // 保留条件结构和短路语义。
        expect(parser,RPARENT,stmtNode);
        // 条件结束。
        expect(parser,SEMICN,stmtNode);
        // 两种都要求尾分号。
        return stmtNode;
        // 交回完整循环。
    }
    if(match(parser, SEMICN, stmtNode)){
    // 分号自己就是空语句，match 已经读完，不能再取一次。

    } 
    else if(match(parser, RETURNTK, stmtNode)){
    // 已消费 return。此时下一词可能是分号，也可能是返回值。
        if (isExpStart(parser) == 1){
        // 在 return 后决定有没有值。新增前缀漏掉 isExpStart 时这里就跳过去了。
            AstNode *expNode = parseExp(parser);
            // 把返回值读成整棵 Exp，后面只需按名字查找这棵子树。
            appendChild(stmtNode, expNode);
            // 把返回表达式接在 return 后，空返回会跳过这里。
        }
        expect(parser, SEMICN, stmtNode);
        // 结束 return，无论有没有值都要分号。
    }
    else if(check(parser, LBRACE) == 1){
    // 花括号开头就递归读块，语义阶段还要切换作用域。
        AstNode *blockNode = parseBlock(parser);
        // 递归读完整花括号块，内部各项自己处理分号。
        appendChild(stmtNode, blockNode);
        // 把 Block 作为一条 Stmt 的内容，不再额外吃分号。
    } 
    else if(check(parser, IDENFR)){
    // 先遇到名字时还分不清 a[i]=x、a[i]+1、f() 或 i++。
        size_t oldPosition = parser->position;
        // 保存名字位置，不是左值后面的位置。回退要从名字重读。
        size_t oldErrorCount = parser->errorCount;
        // 同时保存报错条数，试读失败时不能留下重复诊断。
        AstNode *LValNode = parseLVal(parser);
        // 试读完整左值，越过可能很长的数组下标，再看下一个词。

        if(assignmentStart(parser)){
        // 遇到普通或复合赋值符号才确认赋值。
            appendChild(stmtNode, LValNode);
            // 确认写入后才把试读的树挂上去，后续才能安全回退其他情况。
            take(parser, stmtNode);
            // 将具体赋值符号放在第二个位置，生成阶段由它决定计算方式。
            AstNode *ExpNode = parseExp(parser);
            // 读右侧的值。cin 输入没有右侧表达式，值由运行时读取。
            appendChild(stmtNode, ExpNode);
            // 赋值的三个关键孩子现在是 LVal、等号、Exp。
            expect(parser, SEMICN, stmtNode);
            // 收掉赋值末尾的分号，缺失时由 expect 记 i。
        }
        else {
        // 左值后面没有赋值号，刚才的试读要完全撤销。
            freeSyntaxTree(LValNode);
            // 试读的树还没有挂进 Stmt，释放它才能从头重来。
            parser->position = oldPosition;
            // 把游标退回名字，让 f() 或 i++ 能走完整的表达式规则。
            parser->errorCount = oldErrorCount;
            // 撤销试读产生的诊断。只恢复位置会让报错重复。
            AstNode *ExpNode = parseExp(parser);
            // 重新读整条表达式，使用新的树，不能再使用刚刚释放的左值。
            appendChild(stmtNode, ExpNode);
            // 这里挂的是回退后重建的整棵表达式，例如一次函数调用。
            expect(parser, SEMICN, stmtNode);
            // 结束名字起头的表达式语句。
        }
       
    }
    else if(isExpStart(parser)){
    // 非名字开头的表达式语句从这里进入。单独写 ++i 时尤其要检查这里。
        AstNode *ExpNode = parseExp(parser);
        // 从当前词直接读表达式，不需要左值试读。
        appendChild(stmtNode, ExpNode);
        // 挂入语句。即使结果没人用，里面的调用也要执行。
        expect(parser, SEMICN, stmtNode);
        // 分号不归表达式解析器，留到这里消费。
    }
    else if(check(parser, IFTK) || check(parser,UNLESSTK) || (allowElif && check(parser,ELIFTK))){
    // 进入 if 分支。新增 unless 可沿用孩子顺序，在生成阶段交换真假出口。
        take(parser, stmtNode);
        // 将 if 关键字挂在第一位，后续用它识别语句类别。
        expect(parser, LPARENT, stmtNode);
        // 进入条件区。
        appendChild(stmtNode, parseCond(parser));
        // 读取包含逻辑或、逻辑与和比较的完整条件。
        expect(parser, RPARENT, stmtNode);
        // 收条件右括号，缺它记 j，下一词留给真分支。
        appendChild(stmtNode, parseStmt(parser));
        // 先读真分支的一条完整语句。块本身也算一条语句。
        if(match(parser, ELSETK, stmtNode)) appendChild(stmtNode, parseStmt(parser));
        // else 后接一条普通语句。
        else if(check(parser,ELIFTK)) appendChild(stmtNode,parseStmtPart(parser,1));
        // 若还有 elif 就将它作为第二棵 Stmt。只取第一个 Stmt 会漏掉假分支。
    }
    else if(check(parser, WHILETK)){
    // 进入 while 分支。改循环先标清判断、循环体和退出的顺序。
        expect(parser, WHILETK, stmtNode);
        // 把 while 放到第一个孩子，语义靠它进入循环环境。
        expect(parser, LPARENT, stmtNode);
        // 开始读循环条件。
        appendChild(stmtNode, parseCond(parser));
        // 挂 Cond，代码生成每次回到判断块都要重新求值。
        expect(parser, RPARENT, stmtNode);
        // 收右括号，后面紧跟循环体。
        appendChild(stmtNode, parseStmt(parser));
        // 读循环体，可以是单句、花括号块或另一个循环。
    }
    else if (match(parser, BREAKTK, stmtNode) ||
    // 先试 break。匹配后直接跳过下面的 continue 判断。
        match(parser, CONTINUETK, stmtNode)) {
        // 只有前面失败才试 continue。两者后面都只要分号。
        expect(parser, SEMICN, stmtNode);
        // 两个跳转关键字已经由 match 消费，只需收尾分号。
    }
    else if(check(parser, PRINTFTK)){
    // 只看开头是不是 printf，游标还停在关键字。换成 cin 时把判断改成 CINTK。
        take(parser, stmtNode);
        // 取走 printf 并挂成第一个孩子。改为 cin 后保留这行，后两层就靠它识别输入。
        expect(parser, LPARENT, stmtNode);
        // printf 要求左括号。cin 在这个位置要求 >>，把 LPARENT 换成对应记号。
        expect(parser, STRCON, stmtNode);
        // 这里必须读格式串。cin 没有格式串，改为挂 parseLVal(parser) 返回的目标。

        while(match(parser, COMMA, stmtNode)) appendChild(stmtNode, parseExp(parser));
        // 每匹配一个逗号就读一个 Exp。链式 cin 改成重复读 >> 和 LVal，单目标题删掉循环。

        expect(parser, RPARENT, stmtNode);
        // printf 的右括号与左括号配对。cin 没有括号，去掉这一行。
        expect(parser, SEMICN, stmtNode);
        // 两种语句都以分号结尾，保留 expect，缺分号时自动在前一词所在行记 i。
    }
    else if(check(parser, SWITCHTK)){
    // 处理多路选择，括号中的值是普通 Exp。
        take(parser, stmtNode);
        // 吃掉已确认的 switch，作为语义和生成的分流标志。

        expect(parser, LPARENT, stmtNode);
        // 打开选择表达式的括号。
        appendChild(stmtNode, parseExp(parser));
        // 挂选择值。后端只算一次，再分发到不同标签。
        expect(parser, RPARENT, stmtNode);
        // 结束选择值，缺右括号可恢复。
        expect(parser, LBRACE, stmtNode);
        // 进入标签集合，这里由 switch 自己处理花括号。

        while(check(parser, CASETK) || check(parser, DEFAULTTK)) appendChild(stmtNode, parseCaseStmt(parser));
        // 连续读取 case 或 default，遇到右花括号就停止。

        expect(parser, RBRACE, stmtNode);
        // 停在右花括号时，所有分支都已读完，消费它。
    }
    else {
    // 所有语句起始条件都没有命中，检查新关键字有没有分支接收。
        exit(2);
        // 未识别的语句直接终止。新关键字能分词却在这里退出，说明入口还没接上。
    }

    return stmtNode;
    // 返回整条语句。添加分支时保证游标确实已经向前移动。
}

/* 读普通变量初值，可为 Exp、花括号列表或字符串。数元素时跳过逗号和括号。 */
AstNode *parseInitVal(Parser *parser){
// 从这里往回看　Parser.parseVarDef 会用到这个函数。
    AstNode *InitValNode = newNonterminal("InitVal");
    // 为变量初值建根，下面可能是表达式、列表或字符串。

    if(match(parser, LBRACE, InitValNode)){
    // 左花括号引出列表，下面要区分空列表和有元素的列表。
        if(!check(parser, RBRACE)){
        // 右花括号紧跟开头时允许空列表，不要强读第一个元素。
            appendChild(InitValNode, parseExp(parser));
            // 非空列表先读第一项，首项前没有逗号。

            while(match(parser, COMMA, InitValNode)) appendChild(InitValNode, parseExp(parser));
            // 每遇到一个逗号就再读一个值。统计个数时只数值节点。
        }
        expect(parser, RBRACE, InitValNode);
        // 关闭初值列表，声明末尾的分号还在外面。
    }
    else if(match(parser, STRCON, InitValNode)){}
    // 字符串已经整体消费，后续检查长度时要区分原始文本与解码后的字节数。
    else appendChild(InitValNode, parseExp(parser));
    // 单值初始化直接读一个普通表达式，允许在运行时算值。

    return InitValNode;
    // 返回初值子树，由 VarDef 连接到等号后面。
}

/* 读普通表达式并包装成 ConstExp。到这里仅有树，真正整数值在 Codegen.constant 求。 */
AstNode *parseConstExp(Parser *parser){
// 联动检查　本版 ConstExp 和 Cond 都调用 parseExp。比加法更松的新层要检查 parseRelExp 或更外层，常量题同步 constant。
    AstNode *constExpNode = newNonterminal("ConstExp");
    // 建常量表达式入口。能被语法接受还不代表可以在编译时求值。

    appendChild(constExpNode, parseExp(parser));
    // 与 Exp 共用完整表达式层，但后面要交给 constant 求值，不能只改 expression。

    return constExpNode;
    // 把常量表达式交给数组长度或常量初值等调用位置。
}

/* 常量声明的初值入口。遍历时识别 ConstExp，不能只搜 Exp。 */
AstNode *parseConstInitVal(Parser *parser){
// 从这里往回看　Parser.parseConstDef 会用到这个函数。
    AstNode *constInitValNode = newNonterminal("ConstInitVal");
    // 常量的初值单独包装，列表里寻找的是 ConstExp。

    if(match(parser, LBRACE, constInitValNode)){
    // 左花括号引出列表，下面要区分空列表和有元素的列表。
        if(!check(parser, RBRACE)){
        // 右花括号紧跟开头时允许空列表，不要强读第一个元素。
            appendChild(constInitValNode, parseConstExp(parser));
            // 读非空常量列表的第一项。

            while(match(parser, COMMA, constInitValNode)) appendChild(constInitValNode, parseConstExp(parser));
            // 每遇到一个逗号就再读一个值。统计个数时只数值节点。
        }
        expect(parser, RBRACE, constInitValNode);
        // 常量列表在此闭合，逗号分隔的下一定义仍由外层读取。
    }
    else if(match(parser, STRCON, constInitValNode)){}
    // 字符串已经整体消费，后续检查长度时要区分原始文本与解码后的字节数。
    else appendChild(constInitValNode, parseConstExp(parser));
    // 单值常量也要走 ConstExp，勿和普通 InitVal 混淆。


    return constInitValNode;
    // 交回常量初值，等号已经由定义层处理。
}

/* 解析一个常量定义，必须有等号和初值。长度属于 ConstExp。 */
AstNode *parseConstDef(Parser *parser){
// 联动检查　声明和初值按每个定义分别看。长度是 ConstExp，实际数量只数列表内的值。语义阶段要报错就要能在这里取得长度，生成阶段的 Var.count 建立得更晚。
    AstNode *ConstDefNode = newNonterminal("ConstDef");
    // 建单个常量定义，和同一行的其他常量分别登记。

    expect(parser, IDENFR, ConstDefNode);
    // 取出常量名字，语义登记时要把只读标志设上。

    if(match(parser, LBRACK, ConstDefNode)){
    // 左方括号匹配成功时，这个常量声明为数组。
        appendChild(ConstDefNode, parseConstExp(parser));
        // 把数组长度作为常量表达式挂在两括号之间。
        expect(parser, RBRACK, ConstDefNode);
        // 收右方括号，缺少时报 k。
    }

    expect(parser, ASSIGN, ConstDefNode);
    // 常量定义必须有等号，普通 VarDef 才允许省略。

    appendChild(ConstDefNode, parseConstInitVal(parser));
    // 把必需的初值接到等号后，可能是常量列表。

    return ConstDefNode;
    // 返回单个定义，下一词由常量声明处理。
}

/* 读 const、基本类型和一组常量定义，最后检查分号。 */
AstNode *parseConstDecl(Parser *parser){
// 从这里往回看　Parser.parseDecl 会用到这个函数。
    AstNode *constDeclNode = newNonterminal("ConstDecl");
    // 建常量声明父节点，下面可以有多个定义。

    expect(parser, CONSTTK, constDeclNode);
    // 消费 const，后面的类型适用于这一批常量。
    appendChild(constDeclNode, parseBType(parser));
    // 读共用基本类型，不在逗号后重复读。
    appendChild(constDeclNode, parseConstDef(parser));
    // 首个常量定义不可省略。

    while(match(parser, COMMA, constDeclNode))
    // 有逗号就继续，match 成功时已将分隔符挂树。
        appendChild(constDeclNode, parseConstDef(parser));
        // 再读一个带名字和初值的完整定义。
    
    expect(parser, SEMICN, constDeclNode);
    // 所有定义结束后才消费一个分号。

    return constDeclNode;
    // 把这批常量整体交给声明入口。
}

/* 读函数返回类型，包括 void。签名和 return 检查都要使用同一种类型解释。 */
AstNode *parseFuncType(Parser *parser){
// 联动检查　新增类型逐处搜 CHARTK。核对全局、块内、返回、形参和强转入口，再走 readDeclType、BaseType、dtype、ty、cast 和 Mips.type，确认存取宽度。
    AstNode *funcTypeNode = newNonterminal("FuncType");
    // 单独保存函数返回类型，允许的集合比变量基本类型多 void。

    if(check(parser, INTTK) || check(parser, CHARTK) || check(parser, VOIDTK)) take(parser, funcTypeNode);
    // 函数返回还允许 void。新增类型同时检查 isFuncDefStart。

    return funcTypeNode;
    // 把返回类型交给函数定义，后面再读函数名。
}

/* 单个形参的类型、名字和数组标记。 */
/*
 * 定义 int f(int a[], int n) 走 FuncFParams，每个 FuncFParam 都含类型和名字。
 * 调用 f(arr, 3) 走 FuncRParams，里面是 Exp 和逗号。F 是形参，R 是实参。
 * 新增形参语法要和 Semantic.analyzeFunction、Codegen.collect / function 一起核对。
 */
AstNode *parseFuncFParam(Parser *parser){
// 联动检查　形参改 parseFuncFParam 和签名登记，实参改 parseFuncRParams 和 analyzeCall。类型和个数匹配后，检查 Codegen.signature、call、function 传递的值或地址。
    AstNode *funcFParamNode = newNonterminal("FuncFParam");
    // 为一个形参建节点。形参有类型和名字，实参是表达式。

    appendChild(funcFParamNode, parseBType(parser));
    // 接入元素类型，数组与否另看中括号。
    expect(parser, IDENFR, funcFParamNode);
    // 保存参数名，分析函数体时要把它登记到新作用域。

    if(match(parser, LBRACK, funcFParamNode)) expect(parser, RBRACK, funcFParamNode);
    // 数组形参这里只接受空的 []，后端接收指针。

    return funcFParamNode;
    // 返回一个形参，外层决定是否还有下一个。
}

/* 读非空形参列表。无参时调用者跳过它，树上可能没有这个节点。 */
AstNode *parseFuncFParams(Parser *parser){
// 联动检查　形参改 parseFuncFParam 和签名登记，实参改 parseFuncRParams 和 analyzeCall。类型和个数匹配后，检查 Codegen.signature、call、function 传递的值或地址。
    AstNode *funcFParamsNode = newNonterminal("FuncFParams");
    // 为非空形参列表建节点，空列表时调用者不进入此函数。

    appendChild(funcFParamsNode, parseFuncFParam(parser));
    // 读第一个形参，首项前没有逗号。

    while(match(parser, COMMA, funcFParamsNode)) appendChild(funcFParamsNode, parseFuncFParam(parser));
    // 每吃到一个逗号就再读一个带类型的形参。

    return funcFParamsNode;
    // 返回整组形参，右括号由函数定义消费。
}

/* 读普通函数头和 Block。若允许函数原型，右括号后要区分分号和函数体。 */
AstNode *parseFuncDef(Parser *parser){
// 从这里往回看　Parser.parseCompUnit 会用到这个函数。
    AstNode *funDefNode = newNonterminal("FuncDef");
    // 创建普通函数定义，孩子顺序决定后面怎么取签名和函数体。

    appendChild(funDefNode, parseFuncType(parser));
    // 先挂返回类型。
    expect(parser, IDENFR, funDefNode);
    // 再挂普通标识符作为函数名。
    expect(parser, LPARENT, funDefNode);
    // 打开形参列表，下一词决定列表是否为空。

    if(check(parser, INTTK) || check(parser, CHARTK)) appendChild(funDefNode, parseFuncFParams(parser));
    // 先看类型再决定是否读形参列表。新增类型漏登记会以为空参数。

    expect(parser, RPARENT, funDefNode);
    // 结束形参区，缺右括号时按 j 恢复。

    if (match(parser,SEMICN,funDefNode)) {
    // 右括号后遇到分号说明只有原型。
        funDefNode->name="FuncDecl";
        // 给声明独立的节点名，后端就不会把它当定义收集两次。
        return funDefNode;
        // 原型不带函数体。
    }
    appendChild(funDefNode, parseBlock(parser));
    // 没有分号仍走原来的定义。
    // 定义后面必须是函数体。若支持原型声明，应在这里先分流分号。

    return funDefNode;
    // 返回整棵函数定义，交给顶层继续读下一项。
}

/* 查看类型、标识符和左小括号，区分全局变量与函数。不会消费输入。 */
int isFuncDefStart(Parser *parser){
// 联动检查　新增类型逐处搜 CHARTK。核对全局、块内、返回、形参和强转入口，再走 readDeclType、BaseType、dtype、ty、cast 和 Mips.type，确认存取宽度。
    if(parser->position + 2 < parser->tokenCount && 
    // 预读前先确保至少还剩三个词。
        (check(parser, INTTK) || check(parser, CHARTK) || check(parser, VOIDTK)) && 
        // 第一个必须是返回类型。
        peek(parser, 1)->type == IDENFR && 
        // 第二个必须是普通名字，主函数的 MAINTK 在外层处理。
        peek(parser, 2)->type == LPARENT)
        // 第三个必须是左括号，这才与普通变量声明区分开。
            return 1;
            // 三项预读都成立，通知顶层转入函数区，不消费记号。
    else return 0;
    // 仍由外层尝试声明或主函数分支。
}

/* 读非空的实参表达式列表。f(a,b) 有两个 Exp，中间还有一个 COMMA。 */
AstNode *parseFuncRParams(Parser *parser){
// 联动检查　形参改 parseFuncFParam 和签名登记，实参改 parseFuncRParams 和 analyzeCall。类型和个数匹配后，检查 Codegen.signature、call、function 传递的值或地址。
    AstNode *funcRParams = newNonterminal("FuncRParams");
    // 把一次调用的实际参数装进同一节点，后面只数其中的 Exp。

    appendChild(funcRParams, parseExp(parser));
    // 首个实参直接读 Exp。能否进来由 parseUnaryExp 里的 isExpStart 决定。
    while(match(parser, COMMA, funcRParams)) appendChild(funcRParams, parseExp(parser));
    // 后续实参在逗号后直接读。因此 f(x,++i) 能过不代表 f(++i) 也能过。

    return funcRParams;
    // 交回参数列表，不在内部吃调用的右括号。
}

/* 移位由加减组成，比较再使用移位结果。 */
static AstNode *parseShiftExp(Parser *parser) {
// 移位单独插在加减与关系之间，演示左结合的新层。
    AstNode *left=parseAddExp(parser);
    // 加减优先级更高，先读完整加减式。
    while (check(parser,SHLTK) || check(parser,SHRTK) || check(parser,USHRTK)) {
    // 同级可连续出现。
        AstNode *parent=newNonterminal("ShiftExp");
        // 只有出现移位才建新节点。
        appendChild(parent,left);
        // 把之前读完的树作为新运算的左边。
        take(parser,parent);
        // 保存具体的移位方式。
        appendChild(parent,parseAddExp(parser));
        // 右侧再读加减层，同级下一项留给 while。
        left=parent;
        // 下一次运算以整个当前结果为左边。
    }
    return left;
    // 没有移位时保留原来的 AddExp 树。
}
AstNode *parseRelExp(Parser *parser){
// 联动检查　同级加符号改 while 和 analyzeExpr 的 allowed。插入新层要改上一层的首项与右项，再登记新层名。核对 constant、expression，新 IR 再看 translate 和 arithmetic。
    AstNode *RelExpNode_left = newNonterminal("RelExp");
    // 先建只含首项的 RelExp，之后每多一个同级运算就多包一层。
    AstNode *AddExpNode = parseShiftExp(parser);
    // 从更紧的 ShiftExp 读首项。插入新层时这处和下面的右项调用要一起改。
    appendChild(RelExpNode_left, AddExpNode);
    // 把首项挂在左树下面，即使没有运算符也保留本层节点。

    while(check(parser, LSS) || check(parser, GRE) || check(parser, LEQ) || check(parser, GEQ)){
    // 下一词仍是大小比较就继续。增加同级运算还要到 analyzeExpr 检查 allowed。
        AstNode *parent = newNonterminal("RelExp");
        // 为这次运算新建 RelExp 父节点，不能把三项直接塞回原左树。
        appendChild(parent, RelExpNode_left);
        // 旧树整体挂到左边，连续运算时自然先算左边。

        take(parser, parent);
        // 把刚才看见的符号吃掉，放在两个操作数中间。

        AstNode *UnaryExpNode_next = parseShiftExp(parser);
        // 右项也从 parseShiftExp 开始，下一次同级运算由外面的循环处理。
        appendChild(parent, UnaryExpNode_next);
        // 补上第三个孩子，现在按左树、符号、右项排列。

        RelExpNode_left = parent;
        // 把刚拼完的树当作新左边，继续看是否还有同级符号。
    }

    return RelExpNode_left;
    // 返回完整的 RelExp 树，优先级更低的运算留给调用者。
}

/* 组合关系层的 ==、!=。检查与赋值 = 的区别。 */
AstNode *parseEqExp(Parser *parser){
// 联动检查　同级加符号改 while 和 analyzeExpr 的 allowed。插入新层要改上一层的首项与右项，再登记新层名。核对 constant、expression，新 IR 再看 translate 和 arithmetic。
    AstNode *EqExpNode_left = newNonterminal("EqExp");
    // 先建只含首项的 EqExp，之后每多一个同级运算就多包一层。
    AstNode *RelExpNode = parseRelExp(parser);
    // 从更紧的 RelExp 读首项。插入新层时这处和下面的右项调用要一起改。
    appendChild(EqExpNode_left, RelExpNode);
    // 把首项挂在左树下面，即使没有运算符也保留本层节点。

    while(check(parser, EQL) || check(parser, NEQ)){
    // 下一词仍是相等和不等就继续。增加同级运算还要到 analyzeExpr 检查 allowed。
        AstNode *parent = newNonterminal("EqExp");
        // 为这次运算新建 EqExp 父节点，不能把三项直接塞回原左树。
        appendChild(parent, EqExpNode_left);
        // 旧树整体挂到左边，连续运算时自然先算左边。

        take(parser, parent);
        // 把刚才看见的符号吃掉，放在两个操作数中间。

        AstNode *UnaryExpNode_next = parseRelExp(parser);
        // 右项也从 parseRelExp 开始，下一次同级运算由外面的循环处理。
        appendChild(parent, UnaryExpNode_next);
        // 补上第三个孩子，现在按左树、符号、右项排列。

        EqExpNode_left = parent;
        // 把刚拼完的树当作新左边，继续看是否还有同级符号。
    }

    return EqExpNode_left;
    // 返回完整的 EqExp 树，优先级更低的运算留给调用者。
}

/* 读相等表达式组成的逻辑与。右边运行时是否执行由 condition 决定。 */
AstNode *parseLAndExp(Parser *parser){
// 联动检查　语义两边都查，运行时看左侧决定是否走右边。需要数值时再看 expression 怎样汇合。若赋值右侧也允许逻辑式，核对 parseExp 入口和结果类型。
    AstNode *LAndExpNode_left = newNonterminal("LAndExp");
    // 先建只含首项的 LAndExp，之后每多一个同级运算就多包一层。
    AstNode *EqExpNode = parseEqExp(parser);
    // 从更紧的 EqExp 读首项。插入新层时这处和下面的右项调用要一起改。
    appendChild(LAndExpNode_left, EqExpNode);
    // 把首项挂在左树下面，即使没有运算符也保留本层节点。

    while(check(parser, AND)){
    // 下一词仍是逻辑与就继续。运行时的短路由 condition 负责。
        AstNode *parent = newNonterminal("LAndExp");
        // 为这次运算新建 LAndExp 父节点，不能把三项直接塞回原左树。
        appendChild(parent, LAndExpNode_left);
        // 旧树整体挂到左边，连续运算时自然先算左边。

        take(parser, parent);
        // 把刚才看见的符号吃掉，放在两个操作数中间。

        AstNode *UnaryExpNode_next = parseEqExp(parser);
        // 右项也从 parseEqExp 开始，下一次同级运算由外面的循环处理。
        appendChild(parent, UnaryExpNode_next);
        // 补上第三个孩子，现在按左树、符号、右项排列。

        LAndExpNode_left = parent;
        // 把刚拼完的树当作新左边，继续看是否还有同级符号。
    }

    return LAndExpNode_left;
    // 返回完整的 LAndExp 树，优先级更低的运算留给调用者。
}

/* 读逻辑与组成的逻辑或。a||b&&c 中右侧整体是 b&&c。 */
AstNode *parseLOrExp(Parser *parser){
// 联动检查　语义两边都查，运行时看左侧决定是否走右边。需要数值时再看 expression 怎样汇合。若赋值右侧也允许逻辑式，核对 parseExp 入口和结果类型。
    AstNode *LOrExpNode_left = newNonterminal("LOrExp");
    // 先建只含首项的 LOrExp，之后每多一个同级运算就多包一层。
    AstNode *LAndExpNode = parseLAndExp(parser);
    // 从更紧的 LAndExp 读首项。插入新层时这处和下面的右项调用要一起改。
    appendChild(LOrExpNode_left, LAndExpNode);
    // 把首项挂在左树下面，即使没有运算符也保留本层节点。

    while(check(parser, OR)){
    // 下一词仍是逻辑或就继续。运行时的短路由 condition 负责。
        AstNode *parent = newNonterminal("LOrExp");
        // 为这次运算新建 LOrExp 父节点，不能把三项直接塞回原左树。
        appendChild(parent, LOrExpNode_left);
        // 旧树整体挂到左边，连续运算时自然先算左边。

        take(parser, parent);
        // 把刚才看见的符号吃掉，放在两个操作数中间。

        AstNode *UnaryExpNode_next = parseLAndExp(parser);
        // 右项也从 parseLAndExp 开始，下一次同级运算由外面的循环处理。
        appendChild(parent, UnaryExpNode_next);
        // 补上第三个孩子，现在按左树、符号、右项排列。

        LOrExpNode_left = parent;
        // 把刚拼完的树当作新左边，继续看是否还有同级符号。
    }

    return LOrExpNode_left;
    // 返回完整的 LOrExp 树，优先级更低的运算留给调用者。
}

/* 条件入口，优先级依次下沉到逻辑或、逻辑与、相等和关系表达式。 */
/*
 * Cond → Exp → LOrExp → LAndExp → EqExp → RelExp → ShiftExp → AddExp。
 * 本版 Exp 包含比较、短路和三目。对照题面确认普通表达式是否允许这些扩展。
 * 需要右结合时，解析冒号后的分支要能递归读另一个三目，不能照搬乘法层的左结合循环。
 */
AstNode *parseCond(Parser *parser){
// 联动检查　语义两边都查，运行时看左侧决定是否走右边。需要数值时再看 expression 怎样汇合。若赋值右侧也允许逻辑式，核对 parseExp 入口和结果类型。
    AstNode *CondNode = newNonterminal("Cond");
    // 建条件入口，if 和 while 都从这里开始。

    appendChild(CondNode, parseExp(parser));
    // 条件从逻辑或开始，往下才能依次读到逻辑与、比较和算术层。

    return CondNode;
    // 返回完整条件，真假各往哪跳由生成阶段指定。
}

/* 读一个 case 或 default 标签及后续语句。检查遇下一个标签或右花括号时是否停止。 */
AstNode *parseCaseStmt(Parser *parser){
// 联动检查　改 case 形式时同步检查标签取值、去重、statement 和 switchEdges。只有 switch 时允许 break，continue 需要外层循环。
    AstNode *caseStmtNode = newNonterminal("CaseStmt");
    // 为一条标签和归它管的多条语句建父节点。
    if(check(parser, CASETK)){
    // 有 case 关键字就要读取对应的值。
        take(parser, caseStmtNode);
        // 已确认 case，先挂关键字，下一词才是标签值。
        appendChild(caseStmtNode, parseNumber(parser));
        // 这里只接 Number。若改为常量表达式，analyzeSwitch 与 statement 的取法也要改。
    } else if(check(parser, DEFAULTTK)){
    // default 不带数字，直接接冒号。
        take(parser, caseStmtNode);
        // 已确认 default，挂关键字后直接等冒号。
    } else {
    // 起始词不符合 case 或 default，无法建立标签节点。
        exit(EXIT_FAILURE);
        // 连标签关键字都没有，无法按此文法继续解析。
    }

    expect(parser, COLON, caseStmtNode);
    // 吃掉标签后的冒号，后面允许一条语句都没有。

    while(!atEnd(parser) && !check(parser, CASETK) && !check(parser, DEFAULTTK) && !check(parser, RBRACE)){
    // 下一标签或右花括号属于外层，别把它当作本分支的一条语句。
        size_t oldPosition = parser->position;
        // 记录读这一条语句之前的位置。
        appendChild(caseStmtNode, parseStmt(parser));
        // 只读本标签下的一条语句，循环会继续读其余语句。
        if(parser->position == oldPosition) exit(EXIT_FAILURE);
        // 必须至少前进一个词，否则终止以防死循环。
    }

    return caseStmtNode;
    // 返回这个标签和它的语句，下一标签交给外层。
}
