/*
 * 上机改题先看这里。按一个例子从左到右跟，遇到哪一步不对就查哪个文件。
 *   源码字符 → Lexer.c 分词 → Parser.c 建树 → Semantic.c 查声明和类型
 *            → Codegen.c 写 LLVM IR → Mips.c 读 IR 并生成汇编
 *
 * 新增符号先查 Token.h、Lexer.c。新增表达式再查 parseUnaryExp / parseMulExp 等优先级入口、
 * analyzeExpr 和 expression。新增独立语句则对照 parseStmt、analyzeStmt、statement。
 * 判断依据是能放在哪里。例如能写在 x = ... 的右侧，就要能给外层表达式返回一个值。
 *
 * 排查顺序
 *   1. 构建失败先读终端第一条 GCC 错误。编译测试程序失败再看终端和 error.txt。
 *   2. 想看分词或建树结果，编译时打开下面对应的输出宏。parser.txt 只在无诊断时写树。
 *   3. 输出不对先读本次运行的 llvm_before.ll，再对照 llvm_ir.ll、mips.txt。
 *      前者错先查生成，只有开优化才错时再比较优化前后。最小示例及预期结果见 00-Start.md。
 *   4. 用 --no-opt 和 --opt 跑同一输入。直接运行 Compiler 时先确认已用新代码重编。
 */

/*
 * 复习顺序按本地《上机回忆》和公开学生记录整理。题面可能改变，以现场要求为准。
 * 先练往届方向
 *   读数并写变量 / 声明时读数 → parseStmt 或 parseVarDef → analyzeStmt 或 registerVarDef
 *                              → statement 或 declaration。找 get_int、address、store。
 *   bitand / 区间求和 → parseMulExp → analyzeExpr 的 allowed → constant 和 expression。
 *                        新 IR 还要看 Mips.translate 与 arithmetic。优先试一组来自输入的变量。
 *   数组初值个数 → registerVarDef 取长度来源，analyzeInitializer 数元素，再看 declaration。
 *   函数第 5 个参数 → Mips.arguments 写栈、function 读栈。寄存器分配 → Registers.h。
 *   优化前后留档 → generateTarget。先看当次输出文件名，不能用旧测试文件替代。
 * 再练变式
 *   复合赋值 / 自增 / 交换 → 先求一次地址，保留旧值，按顺序写回，表达式还要决定返回谁。
 *   新条件 / 循环 → parseCond、parseStmt → analyzeStmt → condition、statement。
 *   新格式 → analyzePrintf 两轮检查和 print。新库函数 → initRuntime、codegenWrite、syscallId。
 * 查函数用编辑器搜索定义。跨文件同名函数先看参数，Lexer 看字符，Parser 看 Token，Mips 看 IR 词。
 */
#include "Lexer.h"
// 引入字符扫描器和单词表接口。
#include "Parser.h"
// 引入递归下降解析器及共享诊断表。
#include "Ast.h"
// 引入语法树节点和挂接、释放接口。
#include "Semantic.h"
// 引入语义分析入口和表达式类型。
#include "Codegen.h"
// 引入生成 LLVM 中间代码的入口。
#include "Mips.h"
// 引入中间代码优化与汇编翻译接口。
#include "Options.h"
// 引入共用的优化开关表和 opt 配置。
#include <stdio.h>
// 引入文件流和格式化读写。
#include <stdlib.h>
// 引入内存分配、释放及通用工具。
#include <string.h>
// 引入字符串比较和内存复制。

/* 可用 -DCOMPILER_OUTPUT_LEXER=1 打开单词文件，不影响内存中的单词表。 */
#ifndef COMPILER_OUTPUT_LEXER
// 外部未指定输出选项时才设置默认值。
#define COMPILER_OUTPUT_LEXER 0
// 默认关闭词法列表输出。
#endif
// 结束这项输出的条件编译，后面的代码两种配置都会保留。

#ifndef COMPILER_OUTPUT_PARSER
// 外部未指定输出选项时才设置默认值。
#define COMPILER_OUTPUT_PARSER 0
// 默认关闭语法树输出。
#endif
// 结束这项输出的条件编译，后面的代码两种配置都会保留。

/* 用 &length 接收文件长度，返回堆上的源文本。main 最后 free，读取失败要检查 NULL。 */
static char *readSource(size_t *length) {
// 从这里往回看　Compiler.main 会用到这个函数。
    FILE *input = fopen("testfile.txt", "rb");
    // 从运行目录读待编译的 SysY 程序。input.txt 是给 MARS 运行汇编时用的。
    char *source;
    // 保留源码首地址。
    long fileSize;
    // 接收文件长度，ftell 失败可能给负值。
    if (input == NULL) {
    // 先检查文件有没有打开。
        perror("testfile.txt");
        // 打印系统给出的失败原因。
        return NULL;
        // 用空指针通知主函数。
    }
    if (fseek(input, 0, SEEK_END) != 0 || (fileSize = ftell(input)) < 0 ||
        fseek(input, 0, SEEK_SET) != 0) {
    // 移到末尾测字节数，再回到开头准备读取。
        fprintf(stderr, "Cannot determine input size.\n");
        // 长度或定位失败，停止读取。
        fclose(input);
        // 关闭已打开的输入流。
        return NULL;
        // 本次没有可返回的源码。
    }
    if ((uintmax_t)fileSize >= (uintmax_t)SIZE_MAX) {
    // 多留一字节放结尾零，防止长度加一回绕。
        fprintf(stderr, "Input is too large.\n");
        // 报告超出可分配范围。
        fclose(input);
        // 归还文件句柄。
        return NULL;
        // 拒绝过大输入。
    }
    *length = (size_t)fileSize;
    // 把不含结尾零的真实长度写给调用者。
    source = malloc(*length + 1);
    // 为原文字节和末尾零一起分配空间。
    if (source == NULL) {
    // 检查内存是否分配成功。
        fprintf(stderr, "Out of memory.\n");
        // 内存不足时报告原因。
        fclose(input);
        // 即使失败也关闭输入。
        return NULL;
        // 通知上层放弃本次编译。
    }
    if (fread(source, 1, *length, input) != *length || ferror(input)) {
    // 必须读满预计的长度，同时检查流错误。
        fprintf(stderr, "Cannot read input.\n");
        // 提示读取失败。
        free(source);
        // 丢弃没读完整的源码。
        fclose(input);
        // 关闭输入流。
        return NULL;
        // 不把残缺程序送给 Lexer。
    }
    if (fclose(input) != 0) {
    // 关闭文件也可能报告延迟错误。
        free(source);
        // 失败时释放已经读好的缓冲区。
        return NULL;
        // 上层据此退出。
    }
    source[*length] = '\0';
    // 补字符串结束符，长度仍按原文件计算。
    return source;
    // 所有权交给 main，分析完成后再释放。
}

/* 按宏开关写单词和树，再输出按行整理的诊断。返回值表示写文件是否成功。 */
static int writeResults(const Lexer *lexer, Parser* parser, const AstNode *root) {
// 从这里往回看　Compiler.main 会用到这个函数。
    FILE *output;
    // 共用一个输出流指针，各阶段分别打开文件。

#if COMPILER_OUTPUT_LEXER
// 只有编译时开启词法输出才保留下方代码。
    size_t i;
    // 遍历词法表的下标。
    output = fopen("lexer.txt", "wb");
    // 覆盖生成当前程序的词法清单。
    if (output == NULL) return 0;
    // 创建失败就报告写出失败。
    for (i = 0; i < lexer->tokenCount; ++i) {
    // 按源码顺序逐词输出。
        const Token *token = &lexer->tokens[i];
        // 借用数组里第 i 个词。
        if (fprintf(output, "%s ", tokenTypeName(token->type)) < 0 ||
            fwrite(token->lexeme, 1, token->lexemeLength, output) != token->lexemeLength ||
            fputc('\n', output) == EOF) {
        // 依次写类别、原拼写和换行，任一步失败都要收尾。
            fclose(output);
            // 关闭写到一半的文件。
            return 0;
            // 通知调用者本次写出不完整。
        }
    }
    if (fclose(output) != 0) return 0;
    // 关闭时也要确认缓冲数据成功写到磁盘。
#else
// 关闭这项输出时编译下面的分支。
    (void)lexer;
    // 词法文件开关关闭时消除未使用参数警告。
#endif
// 结束这项输出的条件编译，后面的代码两种配置都会保留。

    output = fopen("parser.txt", "wb");
    // 创建语法输出，即使没有内容也清掉上次结果。
    if (output == NULL) return 0;
    // 无法创建语法文件就退出。
#if COMPILER_OUTPUT_PARSER
// 只有编译时开启语法输出才保留下方代码。
    if (parser->errorCount == 0) writeSyntaxTree(root, output);
    // 只在打开输出宏且没有诊断时写树。空文件不一定表示没有建树。
#else
// 关闭这项输出时编译下面的分支。
    (void)root;
    // 关闭语法输出时明确说明不使用 root。
#endif
// 结束这项输出的条件编译，后面的代码两种配置都会保留。
    if (fclose(output) != 0) return 0;
    // 关闭时也要确认缓冲数据成功写到磁盘。
    output = fopen("error.txt", "wb");
    // 建立本次诊断文件。
    if (output == NULL) return 0;
    // 错误文件打不开就不能提交本次结果。
    if (!parserWriteErrors(parser, output)) return 0;
    // 排序并写错误，parserWriteErrors 负责关流。
    
    return 1;
    // 所需输出均已完成。
}

#define PREFIX "ir_"
// 为留档文件设置统一前缀，和普通输出文件分开。
#define DEFAULT(key, enabled) .key = enabled,
// 将每个选项变成结构体中对应字段的默认初值。
Options opt = { OPT_LIST(DEFAULT) };
// 根据 Options.h 中每项的默认值初始化开关。
#undef DEFAULT
// 用完就撤销临时宏 DEFAULT，防止后续同名内容被替换。

/* 每次传一个参数。识别成功返回 1 并更新 opt，不认识返回 0。先设全局再覆盖单项。 */
static int strictInit=0;
// 默认允许少填补零，单独用 --strict-init 打开数量相等练习。
static int configure(const char *arg) {
    if (!strcmp(arg,"--strict-init")) { strictInit=1; return 1; }
    // 与优化开关独立，切换优化不会重置题目的语义。
// 从这里往回看　Compiler.main 会用到这个函数。
    if (!strcmp(arg,"--opt") || !strcmp(arg,"--no-opt")) {
    // 处理全开或全关。命令行后面的单项可覆盖它。
#define SET_ALL(key, enabled) opt.key = !strcmp(arg,"--opt");
// 让当前参数决定每个优化字段开还是关。
        OPT_LIST(SET_ALL)
        // 对配置表的每一项执行同一次开关设置。
#undef SET_ALL
// 用完就撤销临时宏 SET_ALL，防止后续同名内容被替换。
        return 1;
        // 该参数已识别。
    }
#define SET_ONE(key, enabled) \
    if (!strcmp(arg,"--on=" #key)) { opt.key = 1; return 1; } \
    if (!strcmp(arg,"--off=" #key)) { opt.key = 0; return 1; }
// SET_ONE 生成两个分支。--on=名字 将这项设为 1，--off=名字 将它设为 0，匹配就返回成功。
    OPT_LIST(SET_ONE)
    // 将上面两种单项判断展开到全表。
#undef SET_ONE
// 用完就撤销临时宏 SET_ONE，防止后续同名内容被替换。
    return 0;
    // 不认识的参数交由 main 提示。
}

/* 原始 IR 和实际送给后端的 IR 分开留档。考场版用英文文件名，留档名见 PREFIX。 */
/* 传可回卷的输入流和目标路径，复制后源流到末尾。复读前先 fseek 回开头。 */
static int copyIR(FILE *src, const char *name) {
// 从这里往回看　Compiler.generateTarget 会用到这个函数。
    if (fseek(src,0,SEEK_SET)) return 0;
    // 把已写过的 IR 流倒回开头，失败就终止复制。
    FILE *dst = fopen(name,"wb");
    // 用题目要求的名字创建副本。
    if (!dst) return 0;
    // 目标文件打不开就返回失败。
    int ch;
    // 用 int 同时表示字节和 EOF。
    while ((ch=fgetc(src))!=EOF && fputc(ch,dst)!=EOF) {}
    // 逐字节复制，遇到流结束或写入失败就停。
    int ok = !ferror(src) && !ferror(dst);
    // 分别检查读端和写端是否出错。
    return fclose(dst)==0 && ok;
    // 关闭时也要确认缓冲数据成功写到磁盘。
}

/* root 是整棵树，target 是已打开的汇编输出流。返回 0 时先找最早出现的报错。 */
static int generateTarget(const AstNode *root, FILE *target, int optimize, Parser *diagnostics) {
// 联动检查　要找失败阶段先看 error.txt、llvm_before.ll、llvm_ir.ll、mips.txt。一次只改一个优化开关，比较相同输入的结果。配置文件 config.json 描述语言和目标，JSON 内不能写注释。
    FILE *before = fopen("llvm_before.ll", "w+b");
    // 保存未经中间优化的 IR，定位生成错误先看它。
    FILE *after = fopen("llvm_ir.ll", "w+b");
    // 建立给 MIPS 读取的最终 IR 文件。
    int passes = opt.fold || opt.algebra || opt.canonical || opt.local || opt.entry ||
        opt.boolean || opt.cse || opt.calls || opt.dse || opt.dce || opt.unused;
    // 这些开关决定是否运行中间优化。只开汇编优化也可能跳过此步。
    int ok = before && after && codegenWrite(root,before,diagnostics,strictInit) &&
             !diagnostics->errorCount &&
             copyIR(before,PREFIX "before.txt") && !fseek(before,0,SEEK_SET);
    // 从语法树生成原始 IR，复制留档后回到开头供下一步读取。
    if (ok && passes) ok = irOptimize(before,after);
    // 开了中间优化就从 before 读、往 after 写。
    if (ok && !passes) {
    // 不开时也要准备完整的 after 文件。
        int ch;
        // 用 int 接收字节或 EOF。
        while ((ch=fgetc(before))!=EOF && fputc(ch,after)!=EOF) {}
        // 逐字节照抄，此时两份 IR 应一致。
        ok = !ferror(before) && !ferror(after);
        // 检查读写双方是否成功。
    }
    if (ok) ok = copyIR(after,PREFIX "after.txt") &&
                 !fseek(after,0,SEEK_SET) && mipsWrite(after,target,optimize);
    // 保存优化后的副本，重新定位后将最终 IR 交给 mipsWrite。
    if (before && fclose(before)) ok = 0;
    // 关闭优化前文件时收集错误。
    if (after && fclose(after)) ok = 0;
    // 关闭优化后文件时同样检查。
    if (diagnostics->errorCount) {
    // 初值数量要等到取到数组实际长度后才能判断。
        remove("llvm_before.ll");
        // 有诊断时不保留无法使用的 IR。
        remove("llvm_ir.ll");
        // 避免读取未生成的结果。
        return 1;
        // 可报告的源程序错误仍走正常写 error.txt 路径。
    }
    return ok;
    // 把整条生成路径的成败返回给 main。
}

/* 从这里跟程序。先读命令行和 testfile.txt，生成树，检查诊断数量，再决定是否写 IR 和汇编。 */
int main(int argc, char **argv) {
// 联动检查　要找失败阶段先看 error.txt、llvm_before.ll、llvm_ir.ll、mips.txt。一次只改一个优化开关，比较相同输入的结果。配置文件 config.json 描述语言和目标，JSON 内不能写注释。
    size_t length;
    // 接收源程序字节数。
    Lexer lexer;
    // 持有字符游标、单词数组和词法错误。
    Parser parser;
    // 持有单词游标和统一的错误列表。
    for (int i=1; i<argc; ++i) {
    // 参数按出现顺序生效，后写的可覆盖前面的选择。
        if (!strcmp(argv[i],"--list")) {
        // 查看当前配置时不需要 testfile.txt。
#define SHOW(key, enabled) printf("%s=%d\n", #key, opt.key);
// 把开关名转成字符串，再打印当前字段值。
            OPT_LIST(SHOW)
            // 展开开关表，逐一打印当前值。
#undef SHOW
// 用完就撤销临时宏 SHOW，防止后续同名内容被替换。
            return 0;
            // 列表模式到此结束，不生成代码。
        }
        if (!configure(argv[i])) {
        // 未识别的参数不能静默忽略。
            fprintf(stderr,"Unknown option %s (see --list)\n", argv[i]);
            // 指出出错的参数并提示查看合法选项。
            return EXIT_FAILURE;
            // 命令行无效，停止编译。
        }
    }
#define ANY(key, enabled) || opt.key
// 把每个选项接到逻辑或表达式上，判断是否至少开启一项。
    int optimize = 0 OPT_LIST(ANY);
    // 只要有一项打开，就允许后端选择相应优化。
#undef ANY
// 用完就撤销临时宏 ANY，防止后续同名内容被替换。
    /* 防止语法错误后误读上一轮的 IR。 */
    remove("llvm_ir.ll");
    // 清掉旧最终 IR，避免本次失败后误看上次结果。
    remove("llvm_before.ll");
    // 同样清理旧的原始 IR。
    remove(PREFIX "before.txt");
    // 移除上一轮带前缀的原始副本。
    remove(PREFIX "after.txt");
    // 移除上一轮带前缀的优化副本。
    FILE *target = fopen("mips.txt", "wb");
    // 创建或截断本轮目标汇编。
    if (target == NULL) {
    // 检查输出文件能否打开。
        perror("mips.txt");
        // 报告文件系统错误。
        return EXIT_FAILURE;
        // 无法生成目标就结束。
    }
    char *source = readSource(&length);
    // 读 testfile.txt 并得到原始长度。
    if (source == NULL) {
    // 读取失败时清理刚刚打开的输出。
        fclose(target);
        // 关掉尚未写入的汇编文件。
        return EXIT_FAILURE;
        // 读不到源程序就不能继续。
    }
    lexerInit(&lexer, source, length);
    // 让词法器从源字符串起点开始。
    lexerScanAll(&lexer);
    // 将完整输入切为 Token。新符号第一站检查 Lexer。
    parserInit(&parser, &lexer);
    // 共享词法数组，同时接收词法错误。
    AstNode *root = parseCompUnit(&parser);
    // 从 CompUnit 开始构造整棵语法树。
    int success = root != NULL && semanticAnalyze(root, &parser);
    // 树存在才进入类型和作用域检查，诊断另存于 parser。
    /* 有诊断时跳过代码生成。main 开头会清理上一轮的 IR，先看这一轮的 error.txt。 */
    if (success && parser.errorCount == 0)
    // 分析成功且没有诊断才允许生成目标。报错题在这里停下是正常的。
        success = generateTarget(root, target, optimize, &parser);
        // 统一产出前后两版 IR 和最终 MIPS。
    if (fclose(target) != 0)
    // 检查最后一次汇编写入。
        success = 0;
        // 关闭失败也算生成失败。
    if (!success || parser.errorCount)
    // 有诊断或生成器失败时删除不可靠的输出。
        remove("mips.txt");
        // 移除半成品，防止误交。
    if (!writeResults(&lexer, &parser, root))
    // 即使有语义错误也要写 error.txt。
        success = 0;
        // 写诊断失败要反映到退出状态。

    freeSyntaxTree(root);
    // 先释放引用 Token 的树。
    parserFree(&parser);
    // 再释放诊断表。
    lexerFree(&lexer);
    // 此时才能释放 Token 的原文和解码值。
    free(source);
    // 最后释放字符缓冲。
    if (!success)
    // 检查流程本身是否失败。
        fprintf(stderr, "Cannot generate or write output files.\n");
        // 报告文件或生成流程失败，具体原因往前看。
    return success ? EXIT_SUCCESS : EXIT_FAILURE;
    // 进程成功与无诊断是两件事，还要看 error.txt。
}
