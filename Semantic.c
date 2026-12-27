#include "Semantic.h"
// 引入语义分析入口和表达式类型。
#include <stdio.h>
// 引入文件流和格式化读写。
#include <stdlib.h>
// 引入内存分配、释放及通用工具。
#include <string.h>
// 引入字符串比较和内存复制。

#ifndef COMPILER_OUTPUT_SYMBOL
// 外部未指定输出选项时才设置默认值。
#define COMPILER_OUTPUT_SYMBOL 1
// 默认开启符号表输出。
#endif
// 结束这项输出的条件编译，后面的代码两种配置都会保留。

static ExprInfo analyzeExpr(const AstNode *node, Semantic *semantic);
// 提前声明。输入一棵表达式，返回类型。新增表达式要保证正确返回，不能只检查完就落到 invalid。
static ExprInfo analyzeCall(const AstNode *node, Semantic *semantic);
// 提前声明。在作用域查函数并检查形实参。返回可用的结果类型或 invalid。优先核对数量，再核对类型。
static void visitNode(const AstNode *node, Semantic *semantic);
// 提前声明。从树根或子树递归分派。进入块创建新作用域，离开时恢复。已有专用函数的节点会提前返回。

/* 处理内部内存不足并退出。源码类型错误应走 semanticError。 */
static void memoryFailure(void){
// 从这里往回看　Semantic.analyzeFunction、Semantic.analyzeSwitch、Semantic.createScope、Semantic.initRuntime 等 会用到这个函数。
    fprintf(stderr, "Cannot allocate semantic analysis data.\n");
    // 语义阶段申请内存失败，报告系统问题。
    exit(EXIT_FAILURE);
    // 无法继续维护作用域，停止本次编译。
}

/* 检查语法节点名称，避免把终结符当成产生式。 */
static int named(const AstNode *node, const char *name){
// 传节点和名称字符串，判断是否匹配该非终结符。NULL 或叶子返回假。
    return node != NULL && node->name != NULL && strcmp(node->name, name) == 0;
    // 比较非终结符名字，如 LVal。叶子没有 name，不能拿枚举传进来。
}

/* 检查叶子记号类型，区分同名非终结符。 */
static int terminal(const AstNode *node, TokenType type){
// 传节点和枚举，判断是否匹配该 Token。传 LVal 这样的父节点会返回假。
    return node != NULL && node->token != NULL && node->token->type == type;
    // 检查叶子的 Token 类别，如 PRINTFTK。传字符串会类型错误。
}

/* 从子树提取第一个词，常用于取得标识符或错误位置。 */
static const Token *firstToken(const AstNode *node){
// 找子树最左叶子的 Token。空树可返回 NULL。想取名字先找对 LVal。
    if(node == NULL) return NULL;
    // 空树没有词。
    if(node->token != NULL) return node->token;
    // 遇到叶子就返回 Token。
    for(const AstNode *child = node->firstChild; child != NULL; child = child->nextSibling){
    // 按源码顺序走直接孩子。
        const Token *token = firstToken(child);
        // 递归向下找最左侧的词。
        if(token != NULL) return token;
        // 找到第一个就停，a[i] 会得到 a。
    }
    return NULL;
    // 整棵子树都没有叶子时返回空。
}

/* 取子树第一个记号的行号。报错目标跨行时，传目标本身。 */
static size_t nodeLine(const AstNode *node){
// 从这里往回看　Semantic.analyzeExpr、Semantic.analyzeFunction、Semantic.analyzeInitializer、Semantic.analyzeLVal 等 会用到这个函数。
    const Token *token = firstToken(node);
    // 取该子树的第一个词。
    return token != NULL ? token->line : 1;
    // 若无词则回退到第一行。跨行报错要把正确的子树传进来。
}

/* 只查直接孩子，避免误选内层同名表达式。 */
static const AstNode *childNamed(const AstNode *node, const char *name){
// 返回第一个同名直接孩子，找不到返回 NULL。需要多个同名孩子时遍历 nextSibling。
    if(node == NULL) return NULL;
    // 缺父节点就没有孩子。
    for(const AstNode *child = node->firstChild; child != NULL; child = child->nextSibling)
    // 只遍历直接孩子，不进入孙子。
        if(named(child, name)) return child;
        // 只返回第一个同名节点，链式输入需要自己循环。
    return NULL;
    // 没匹配到就返回空。
}

/* The specification guarantees at most one source error per line. */
static void semanticError(Semantic *semantic, size_t line, char code){
// 传语义上下文、行号、字符码。已登记错误的同一行不会重复添加。
    for(size_t i = 0; i < semantic->parser->errorCount; ++i)
    // 先检查之前登记的所有阶段错误。
        if(semantic->parser->errors[i].line == line) return;
        // 同一行已有错误时不再追加，因此缺分号可能先占用这一行。
    addError(semantic->parser, line, code);
    // 将新错误写进共享的 Parser。
    semantic->errorCount++;
    // 更新语义阶段错误计数。
}

/* 给基本类型和是否数组，得到 valid=1 的 ExprInfo。只在类型可用时调用。 */
static ExprInfo expressionType(BaseType type, int isArray){
// 从这里往回看　Semantic.analyzeCall、Semantic.analyzeExpr、Semantic.analyzeLVal、Semantic.analyzeNumber 等 会用到这个函数。
    ExprInfo result = {1, type, isArray};
    // 依次设置有效标志、基本类型和是否数组。
    return result;
    // 交回类型信息，不携带运行时数值。
}

/* 有效、非数组且非 void 才是真。适用于算术操作数、下标、条件。 */
static int scalar(ExprInfo info){
// 从这里往回看　Semantic.analyzeExpr、Semantic.analyzeInitializer、Semantic.analyzeLVal、Semantic.analyzeStmt 等 会用到这个函数。
    return info.valid && !info.isArray && info.baseType != TYPE_VOID;
    // 只有有效、非数组且有值的表达式才是标量。
}

/* 比较基本类型和数组属性。检查 valid 由调用者完成。 */
static int sameType(ExprInfo left, ExprInfo right){
// 从这里往回看　Semantic.analyzeExpr、Semantic.analyzePrintf、Semantic.analyzeStmt、Semantic.analyzeSwitch 会用到这个函数。
    return left.baseType == right.baseType && left.isArray == right.isArray;
    // 基本类型与数组属性都相同才匹配，int 和 int 数组不能混用。
}

/* 从声明的直接孩子 BType 读 char 或 int。不要把整个声明的首词 const 当基本类型。 */
static BaseType readDeclType(const AstNode *node){
// 从这里往回看　Semantic.analyzeExpr、Semantic.analyzeFunction、Semantic.visitNode 会用到这个函数。
    const AstNode *type = childNamed(node, "BType");
    // 找声明直接包含的 BType。
    const Token *token = firstToken(type);
    // 取出 int 或 char 的关键词。
    return token != NULL && token->type == CHARTK ? TYPE_CHAR : TYPE_INT;
    // 字符单独处理，其余按整数。新增类型要扩展这个判断。
}

/* 创建并登记子作用域，供按顺序输出与统一释放。进入前保存旧的 currentScope。 */
static Scope *createScope(Semantic *semantic, Scope *parent){
// 从这里往回看　Semantic.analyzeFunction、Semantic.semanticAnalyze、Semantic.visitNode 会用到这个函数。
    if(semantic->scopeCount == semantic->scopeCapacity){
    // 作用域指针表已满时准备扩容。
        size_t capacity = semantic->scopeCapacity == 0 ? 8 : semantic->scopeCapacity * 2;
        // 首批八项，此后翻倍。
        Scope **scopes = realloc(semantic->scopes, capacity * sizeof(*scopes));
        // 只扩指针数组，各作用域对象的地址不动。
        if(scopes == NULL) memoryFailure();
        // 检查内存失败。
        semantic->scopes = scopes;
        // 保存新数组。
        semantic->scopeCapacity = capacity;
        // 更新容量。
    }
    Scope *scope = scopeCreate(parent);
    // 新表的父链指向传入的外层。
    if(scope == NULL) memoryFailure();
    // 建表失败则停止。
    scope->id = semantic->scopeCount + 1;
    // 给用户作用域分配从 1 开始的编号。
    semantic->scopes[semantic->scopeCount++] = scope;
    // 追加到总表，便于按创建顺序输出。
    return scope;
    // 返回新表，调用方决定何时切换 currentScope。
}

/* Successful insertion transfers ownership of symbol.params to the scope. */
static int insertFunctionSymbol(Semantic *semantic, Scope *scope, Symbol *symbol){
// 封装 scopeInsert，重复报 b。普通变量和形参也用这个入口。
    int status = scopeInsert(scope, symbol);
    // 把变量或函数登记到指定层。
    if(status == 0) semanticError(semantic, symbol->line, 'b');
    // 状态 0 表示本层重名，在声明处报 b。
    if(status < 0) memoryFailure();
    // 负数代表登记失败。
    return status;
    // 把状态交回去，让调用者决定谁负责释放形参表。
}

/* 注册库函数到独立外层作用域。核对函数名、返回值、参数数目及类型。 */
static void initRuntime(Semantic *semantic){
// 联动检查　新增库名查 initRuntime、codegenWrite 的签名表和 declare、syscallId。能翻译成已有调用时复用旧名字，带输入输出的调用还要检查 pureCall。
    static const struct {
    // 列出内置库函数的语义签名。
        const char *name;
        // 调用时查找的源语言拼写。
        BaseType result;
        // 函数调用作为表达式时的返回类型。
        size_t count;
        // 有效形参数量。
        ParamType params[2];
        // 此表最多保存两个形参，扩展时留意容量。
    } functions[] = {
    // 下列条目按名字、返回、数量、形参顺序填写。
        {"getint", TYPE_INT, 0, {{TYPE_INT, 0}, {TYPE_INT, 0}}},
        // 兼容省略下划线的旧输入函数名。
        {"getchar", TYPE_CHAR, 0, {{TYPE_INT, 0}, {TYPE_INT, 0}}},
        // 与 get_char 共用运行时实现。
        {"get_int", TYPE_INT, 0, {{TYPE_INT, 0}, {TYPE_INT, 0}}},
        // 无参读整数，返回 int。cin 读整数复用它。
        {"get_char", TYPE_CHAR, 0, {{TYPE_INT, 0}, {TYPE_INT, 0}}},
        // 无参读一个字符，读取字符和读取数字再截断语义不同。
        {"get_string", TYPE_VOID, 2, {{TYPE_CHAR, 1}, {TYPE_INT, 0}}},
        // 向字符数组读入字符串，还需要一个长度。
        {"put_int", TYPE_VOID, 1, {{TYPE_INT, 0}, {TYPE_INT, 0}}},
        // 输出一个整数，无返回值。
        {"put_char", TYPE_VOID, 1, {{TYPE_CHAR, 0}, {TYPE_INT, 0}}},
        // 输出一个字符，不能拿它来读输入。
        {"put_string", TYPE_VOID, 1, {{TYPE_CHAR, 1}, {TYPE_INT, 0}}}
        // 传入字符数组地址用于输出整串。
    };
    /* This private outer scope has no output ID and is never printed. */
    semantic->runtimeScope = scopeCreate(NULL);
    // 创建独立的最外层库表。
    if(semantic->runtimeScope == NULL) memoryFailure();
    // 检查建表是否成功。
    for(size_t i = 0; i < sizeof(functions) / sizeof(functions[0]); ++i){
    // 按签名表逐个登记。
        Symbol symbol = {0};
        // 清空标志，避免残留旧函数属性。
        symbol.name = functions[i].name;
        // 记录库名。
        symbol.name_length = strlen(symbol.name);
        // 记录查表所需长度。
        symbol.baseType = functions[i].result;
        // 保存返回类型。
        symbol.isFunction = 1;
        // 标明这个名字可以被调用。
        symbol.paramCount = functions[i].count;
        // 只计入真实形参。
        if(symbol.paramCount != 0){
        // 有参数才需要分配数组。
            symbol.params = malloc(symbol.paramCount * sizeof(*symbol.params));
            // 按有效数量分配。
            if(symbol.params == NULL) memoryFailure();
            // 分配失败停止。
            memcpy(symbol.params, functions[i].params, symbol.paramCount * sizeof(*symbol.params));
            // 复制有效的参数描述。
        }
        if(scopeInsert(semantic->runtimeScope, &symbol) != 1) memoryFailure();
        // 插入库表，名字必须唯一。还要核对 codegenWrite 和 syscallId。
    }
}

/*
 * 检查“能不能写”时从目标 LVal 入手。对 a[i]，传整棵 LVal，别传 IDENFR 或下标 Exp。
 *   resolveLVal(lval, semantic) → Symbol *，查声明，找不到报 c。返回 NULL 时不能解引用。
 *   analyzeLVal(lval, semantic) → ExprInfo，内部已查声明，还会递归检查下标。
 *   需要 isConst 时再查声明属性，可参考 analyzeStmt 中赋值分支的 scopeLookup。
 *   name = firstToken(lval)，name->lexeme 是变量名，name->line 是本次使用行。
 * 只读常量合法。仅在赋值、输入、自增等写操作中判 isConst，不能在所有 LVal 上统一报 h。
 * 自测同时用 const int k=1;、a[k] 和 a[missing]，区分写目标与读下标。
 */

/* 传完整 LVal 和 semantic。返回 Symbol *，查不到报 c，拿它的 isConst 判断可写性。 */
static Symbol *resolveLVal(const AstNode *node, Semantic *semantic){
// 联动检查　先用 analyzeLVal 查下标和结果类型。写入时再查 Symbol.isConst，空指针要拦住。生成只求位置用 address，读取标量用 expression。新下标维数还要改声明与形参。
    const Token *name = firstToken(node);
    // 从 LVal 下取名字。LVal 自身的 token 为空。
    if(name == NULL || name->type != IDENFR) return NULL;
    // 没有标识符就不能查表。
    Symbol *symbol = scopeLookup(semantic->currentScope, name->lexeme, name->lexemeLength);
    // 从当前作用域向外找最近声明。
    if(symbol == NULL) semanticError(semantic, name->line, 'c');
    // 未声明在名字行报 c，后面必须允许返回空。
    else if(symbol->isFunction){
    // 查到函数名也不能用作变量。
        semanticError(semantic, name->line, 'e');
        // 名字种类不合适，报告 e。
        return NULL;
        // 阻止上层把函数当成变量。
    }
    return symbol;
    // 返回声明记录。要判只读，先判非空再读 isConst。
}

/* 输入 LVal，递归验证下标，返回 ExprInfo。数组元素是标量，数组名仍有数组属性。 */
static ExprInfo analyzeLVal(const AstNode *node, Semantic *semantic){
// 联动检查　先用 analyzeLVal 查下标和结果类型。写入时再查 Symbol.isConst，空指针要拦住。生成只求位置用 address，读取标量用 expression。新下标维数还要改声明与形参。
    ExprInfo result = {0};
    // 默认无效，避免未定义变量参与后续类型判断。
    if(node == NULL || node->firstChild == NULL) return result;
    // 没有孩子就不再深入。
    Symbol *symbol = resolveLVal(node, semantic);
    // 检查变量名是否有效，再找声明。
    if(symbol != NULL) result = expressionType(symbol->baseType, symbol->isArray);
    // 先沿用声明的基本类型和数组标志。
    const AstNode *bracket = node->firstChild->nextSibling;
    // 跳过名字，看后面有没有左方括号。
    if(terminal(bracket, LBRACK)){
    // 有方括号就必须检查下标。
        ExprInfo index = analyzeExpr(bracket->nextSibling, semantic);
        // 下标也是表达式，a[j] 中未定义的 j 在这里发现。
        if(symbol != NULL && !symbol->isArray){
        // 声明是普通标量却写了下标。
            semanticError(semantic, nodeLine(node), 'e');
            // 目标不能取下标，在变量行报 e。
            result.valid = 0;
            // 标为无效，避免后续连锁诊断。
        }
        if(index.valid && (!scalar(index) || index.baseType != TYPE_INT)){
        // 要求下标本身是 int 标量，不能拿数组或 void 作下标。
            semanticError(semantic, nodeLine(bracket->nextSibling), 'e');
            // 下标类型错误定位到下标表达式。
            result.valid = 0;
            // 整次访问失去有效性。
        }
        if(!index.valid) result.valid = 0;
        // 下标已经出错时向上传播失败。
        result.isArray = 0;
        // 取完一个下标得到元素，原声明的数组属性不变。
    }
    return result;
    // 返回本次使用的类型。它不含 isConst，写操作还要看 Symbol。
}

/* 从数字或字符记号推导类型。无效或无记号时返回无效信息。 */
static ExprInfo analyzeNumber(const AstNode *node){
// 从这里往回看　Semantic.analyzeExpr、Semantic.analyzeSwitch 会用到这个函数。
    ExprInfo invalid = {0};
    // 准备无效结果。
    const Token *token = firstToken(node);
    // 取 Number 下的词。
    if(token == NULL) return invalid;
    // 空节点不提供值。
    if(token->type == INTCON) return expressionType(TYPE_INT, 0);
    // 整数字面量产生 int 标量。
    if(token->type == CHARCON) return expressionType(TYPE_CHAR, 0);
    // 字符字面量产生 char 标量。
    return invalid;
    // 其他类别不能用作数字。
}

/* 表达式类型检查。新二元运算符要在 allowed 放行，同时确定结果类型。 */
/*
 * 从 node 这一整棵表达式推导类型。每个分支要把结果 return 给外层。
 * 比如 int x=f(i+1);，先推出 i 的类型，再看 i+1，随后对照 f 的形参，最后检查 x 的初值。
 * 若只做完检查就落到函数末尾，返回的 invalid 会让外层跳过后续检查。
 * first 代表当前节点的第一个孩子。看树形用 named，看叶子的枚举值用 terminal。
 */
static ExprInfo writable(const AstNode *lv, Semantic *sem, int onlyInt){
// 复用左值分析后再加写入限制，普通读取不走这里。
    ExprInfo info=analyzeLVal(lv,sem);
    // 检查名字、数组属性、下标类型。
    if (!info.valid) return info;
    // 未声明等情况已经报告，避免继续解引用。
    Symbol *v=resolveLVal(lv,sem);
    // 取回只读属性，数组元素也要查原声明。
    if (v && v->isConst) semanticError(sem,nodeLine(lv),'h');
    // 禁止改写常量。
    if (!scalar(info) || (onlyInt && info.baseType!=TYPE_INT)) {
    // 自增和自减只支持整数，其他操作允许字符。
        semanticError(sem,nodeLine(lv),'e');
        // 不能把整个数组当成一个写入单元。
        info.valid=0;
        // 阻止后面的类型连锁诊断。
    }
    return info;
    // 保留元素类型供交换等语句检查。
}
static int intValue(const AstNode *n, Semantic *sem){
// 整数专用的辅助检查。
    ExprInfo x=analyzeExpr(n,sem);
    // 递归检查整棵表达式，包括内部调用。
    if (x.valid && (!scalar(x) || x.baseType!=TYPE_INT)) semanticError(sem,nodeLine(n),'e');
    // 禁止数组、字符及空返回值。
    return x.valid && scalar(x) && x.baseType==TYPE_INT;
    // 在检查三目和匹配表达式后判断可用性。
}
static ExprInfo fixedArray(const AstNode *lv,Semantic *sem) {
// 供数组内建和 foreach 共用。
    ExprInfo x=analyzeLVal(lv,sem);
    // 先检查声明及下标。
    if (!x.valid) return x;
    // 避免对未声明名字重复报错。
    Symbol *v=resolveLVal(lv,sem);
    // 取符号才能区分形参与实体数组。
    if (!x.isArray || !v || v->isParameter) {
    // 拒绝标量、数组元素和未知长度的形参。
        semanticError(sem,nodeLine(lv),'e');
        // 本版统一报类型不符。
        x.valid=0;
        // 阻止后续类型比较。
    }
    return x;
    // 保留元素类型给 foreach。
}
static ExprInfo analyzeExpr(const AstNode *node, Semantic *semantic){
// 联动检查　改孩子次序先看 first 和 nextSibling。新增优先级查 arithmetic、relation、logical 和 allowed。新返回类型要同 constantChar、expression 对上。
    ExprInfo invalid = {0};
    // 先准备失败返回值。
    if(node == NULL || node->name == NULL) return invalid;
    // 这里只接收有名字的节点，直接传 IDENFR 叶子会失败。
    if(named(node, "Number")) return analyzeNumber(node);
    // 字面量取自身类型。
    if(named(node, "LVal")) return analyzeLVal(node, semantic);
    // 变量或下标访问交给左值检查。
    const AstNode *first = node->firstChild;
    // 定位第一个孩子，结合父节点名判断结构。
    if(first == NULL) return invalid;
    // 空包装层无法推出类型。
    if (named(node,"Exp") && terminal(first->nextSibling,QUESTK)) {
    // 类型检查时两臂都要检查，运行时才按需选一臂。
        ExprInfo cond=analyzeExpr(first,semantic);
        // 条件允许整数或字符标量。
        if (cond.valid && !scalar(cond)) semanticError(semantic,nodeLine(first),'e');
        // 数组和空值不能作条件。
        int ok=intValue(first->nextSibling->nextSibling,semantic);
        // 本版限定两臂返回 int。
        ok=intValue(node->lastChild,semantic) && ok;
        // 即使第一臂不合法也检查第二臂。
        return ok && scalar(cond)?expressionType(TYPE_INT,0):invalid;
        // 表达式的结果是整数。
    }
    if (terminal(first,LENTK) || terminal(first,SUMTK)) {
    // 两个内建都返回整数。
        fixedArray(childNamed(node,"LVal"),semantic);
        // 排除没有可知长度的形参。
        return expressionType(TYPE_INT,0);
        // 整数长度或整数累加结果。
    }
    if (terminal(first,MATCHTK) || terminal(first,ABSTK) || terminal(first,CLAMPTK)) {
    // 参数都是整数，个数取决于内建。
    // match 的首项、各对键值和默认项均要求 int。
        size_t count=0;
        // 逗号和括号不计入参数。
        for (const AstNode *p=first;p;p=p->nextSibling) if (named(p,"Exp")) {
        // 只枚举当前层的表达式。
            intValue(p,semantic);
            // 未命中的分支也做静态检查。
            count++;
            // 记录实际项数。
        }
        if (terminal(first,ABSTK)?count!=1:terminal(first,CLAMPTK)?count!=3:(count<4 || count%2)) semanticError(semantic,nodeLine(first),'d');
        // absval 一项，clamp 三项，match 至少一对键值和一个默认值。
        return expressionType(TYPE_INT,0);
        // 结果可以继续参与算术或作为实参。
    }
    if(named(node, "PrimaryExp"))
    // 处理括号或单个基础值。
        return analyzeExpr(terminal(first, LPARENT) ? first->nextSibling : first, semantic);
        // 括号形式跳过左括号，否则直接分析首孩子。
    if(named(node, "UnaryExp")){
    // 一元层还包括调用和强制类型转换。
        if(first->nextSibling == NULL) return analyzeExpr(first, semantic);
        // 单孩子说明没有运算符，直接透传类型。
        if(named(first, "UnaryOp")){
        // 第一个孩子是 UnaryOp 时看它右侧的对象。
            /*
             * ++a[i] 的 first 是 UnaryOp。first->firstChild 是 ++ 叶子，first->nextSibling 才是 LVal。
             * ++ 和 a 跨行时，报 h 取 a 的行号。下面的 analyzeExpr 仍需检查 i 有没有声明。
             */
            if (terminal(first->firstChild,BET) || terminal(first->firstChild,DECTK))
                return writable(first->nextSibling,semantic,1);
                // 前缀的目标在第二个孩子，必须可写且为 int。
            ExprInfo operand = analyzeExpr(first->nextSibling, semantic);
            // 兄弟是操作数，符号的孩子才是词法叶子。
            if(!operand.valid) return invalid;
            // 内部已经出错就停止。
            if(!scalar(operand)){
            // 普通一元运算只能用于标量。
                semanticError(semantic, nodeLine(first), 'e');
                // 数组或无值表达式不允许，在符号处报 e。
                return invalid;
                // 拒绝生成本层的有效结果。
            }
            const Token *op = firstToken(first);
            // 下钻到符号叶子取得具体操作。
            if(op && op->type==INVTTK && operand.baseType!=TYPE_INT) semanticError(semantic,op->line,'e');
            // 按位取反使用 32 位整数。
            if(op != NULL && op->type == NOT) operand.baseType = TYPE_INT;
            // 逻辑非的结果统一是 int，其他前缀要单独决定类型。
            return operand;
            // 一元操作检查通过。前置自增在这里返回类型，运行时写回放在 expression。
        }
        /*
         * a[i]++ 的第一个孩子已经是 LVal，与上面的 UnaryOp 分支并列。
         * 普通 a[i] 在这里的第一个孩子是 PrimaryExp，所以读取 const 不会误入此分支。
         */
        if (named(first,"LVal")) return writable(first,semantic,1);
        // 后缀的左值在第一位，检查与前缀相同。
        if(terminal(first, LPARENT)){
        // 首词是左括号，走显式类型转换。
            const AstNode *operandNode = node->lastChild;
            // 取最后一个孩子作为被转换表达式。
            if(operandNode == node || !named(operandNode, "UnaryExp")) return invalid;
            // 校验树形，防止错递归到自己。
            ExprInfo operand = analyzeExpr(operandNode, semantic);
            // 先分析原值，不能因为强转跳过错误检查。
            if(!operand.valid) return invalid;
            // 原值无效则结束。
            if(!scalar(operand)){
            // 转换只接受标量。
                semanticError(semantic, nodeLine(first), 'e');
                // 在强转开头报 e。
                return invalid;
                // 返回无效类型。
            }
            return expressionType(readDeclType(node), 0);
            // 目标类型从 BType 取，结果为标量。
        }
        if(terminal(first, IDENFR)){
        // 直接以函数名叶子开头，和 LVal 子树区分开。

            return analyzeCall(node, semantic);
            // 转入调用检查，按签名比对实参数量和类型。
        } 
        return invalid;
        // 未识别的一元树形，检查新增的孩子顺序。
    }
    int arithmetic = named(node, "AddExp") || named(node, "MulExp") || named(node,"PowExp") || named(node,"ShiftExp");
    // 标记算术层。新建优先级节点要把节点名加到这里。
    int relation = named(node, "RelExp") || named(node, "EqExp");
    // 关系和相等层产生整型真值。
    int logical = named(node, "LAndExp") || named(node, "LOrExp");
    // 逻辑层允许按真假组合两个标量。
    if(arithmetic || relation || logical){
    // 只对这些已知层执行以下公共检查。
        const AstNode *op = first->nextSibling;
        // 查看第二个孩子是不是运算符。
        if(op == NULL){
        // 没有符号时只有一层包装。
            ExprInfo child = analyzeExpr(first, semantic);
            // 先问下一层是什么类型。
            if(logical && child.valid){
            // 逻辑层即使只有一项也要满足条件语义。
                if(!scalar(child)){
                // 条件不能是数组或 void。
                    semanticError(semantic, nodeLine(first), 'e');
                    // 在操作数行报 e。
                    return invalid;
                    // 拒绝无效条件。
                }
                child.baseType = TYPE_INT;
                // 将逻辑层类型归为 int。
            }
            return child;
            // 单孩子包装处理完毕。
        }
        if(op->token == NULL || op->nextSibling == NULL) return invalid;
        // 二元形式必须有符号叶子及右操作数。
        TokenType kind = op->token->type;
        // 取真正枚举，不能用名字字符串和 kind 比较。
        /*
         * 新二元符号要放进它实际所在的文法层。只改 Parser 会在这里返回 invalid。
         * 两边都要查类型，即使运行时可能短路。算术沿用左侧类型，关系和逻辑表达式返回 int。
         */
        int extra = kind==BANDTK || kind==BORTK || kind==BXORTK || kind==RANGETK || kind==MINTK || kind==MAXTK;
// 这些扩展采用乘除优先级。
        int shift=kind==SHLTK || kind==SHRTK || kind==USHRTK;
        // 移位只能出现在新层，不能直接把它加进 MulExp 白名单。
        int allowed = (named(node,"ShiftExp") && shift) || (named(node,"PowExp") && kind==POWTK) || (named(node, "AddExp") && (kind == PLUS || kind == MINU)) ||
        // 加减只在 AddExp 合法。
                      (named(node, "MulExp") && (extra || kind == MULT || kind == DIV || kind == MOD)) ||
                      // 新增乘除同级符号要在这里放行，同时去改 parseMulExp、constant、expression。
                      (named(node, "RelExp") && (kind == LSS || kind == LEQ || kind == GRE || kind == GEQ)) ||
                      // 关系层允许四种大小比较。
                      (named(node, "EqExp") && (kind == EQL || kind == NEQ)) ||
                      // 相等层允许相等与不等。
                      (named(node, "LAndExp") && kind == AND) ||
                      // 逻辑与只允许 AND。
                      (named(node, "LOrExp") && kind == OR);
                      // 逻辑或只允许 OR。
        if(!allowed) return invalid;
        // 白名单遗漏会返回无效类型，本行没有主动发出新错误码。
        /* Both operands are checked regardless of runtime short-circuiting. */
        ExprInfo left = analyzeExpr(first, semantic);
        // 先分析左边整棵子树。
        ExprInfo right = analyzeExpr(op->nextSibling, semantic);
        // 跨过符号去分析右侧，不能把符号本身交给 analyzeExpr。
        if(!left.valid || !right.valid) return invalid;
        // 任一侧已出错就停止。
        if(!scalar(left) || !scalar(right) || (!logical && !sameType(left, right)) || ((extra || shift || kind==POWTK) && left.baseType!=TYPE_INT)){
        // 两侧都应是标量，非逻辑运算还要求类型一致。
            semanticError(semantic, op->token->line, 'e');
            // 在操作符所在行报告类型错误。
            return invalid;
            // 不再使用这个结果。
        }
        return expressionType(arithmetic ? left.baseType : TYPE_INT, 0);
        // 算术保留左侧基本类型，比较和逻辑产生 int。
    }
    if(named(node, "Cond")){
    // 条件包装层还要检查能否作为真假值。
        ExprInfo child = analyzeExpr(first, semantic);
        // 递归进入逻辑或层。
        if(child.valid && !scalar(child)){
        // 有效但不是标量的表达式不能作条件。
            semanticError(semantic, nodeLine(node), 'e');
            // 条件不合要求，报告 e。
            return invalid;
            // 放弃本层类型。
        }
        if(child.valid) child.baseType = TYPE_INT;
        // 有效条件统一按 int 处理。
        return child;
        // 返回类型信息，实际跳转由 condition 生成。
    }
    if(named(node, "Exp") || named(node, "ConstExp")) return analyzeExpr(first, semantic);
    // 普通表达式和常量表达式在这里共用类型检查，能否编译期求值另判。
    return invalid;
    // 没有命中的节点不能推断类型。
}

/* 核对实参与形参的数量、基本类型及数组属性。 */
/*
 * 先找名字，再查是否函数，再按顺序核对实参。只数 Exp，跳过逗号。
 * f(int a[]) 接收数组名，传 a[0] 已经是标量。看 c 查名字，看 d 查数量，看 e 查类型或数组属性。
 */
static ExprInfo analyzeCall(const AstNode *node, Semantic *semantic){
// 联动检查　形参改 parseFuncFParam 和签名登记，实参改 parseFuncRParams 和 analyzeCall。类型和个数匹配后，检查 Codegen.signature、call、function 传递的值或地址。
    ExprInfo invalid = {0};
    // 预备表示调用无效的结果。
    const Token *name = firstToken(node);
    // 取调用开头的函数名。
    if(name == NULL || name->type != IDENFR) return invalid;
    // 首词必须为标识符。
    Symbol *function = scopeLookup(semantic->currentScope, name->lexeme, name->lexemeLength);
    // 按最近作用域查函数名，局部同名也会遮蔽它。
    if(function == NULL) semanticError(semantic, name->line, 'c');
    // 未声明报 c。
    else if(!function->isFunction) semanticError(semantic, name->line, 'e');
    // 找到了普通变量却拿来调用，报 e。
    size_t count = 0;
    // 还没遇到实参。
    int argsValid = 1, mismatch = 0;
    // 分别记录表达式无效和参数类型不符。
    const AstNode *params = childNamed(node, "FuncRParams");
    // 无参调用没有 FuncRParams，允许为空。
    for(const AstNode *arg = params != NULL ? params->firstChild : NULL; arg != NULL; arg = arg->nextSibling){
    // 逐个检查实参列表的直接孩子。
        if(!named(arg, "Exp")) continue;
        // 跳过逗号和其他叶子。
        ExprInfo info = analyzeExpr(arg, semantic);
        // 递归检查当前实参，即使函数名有误也能发现内部错误。
        if(!info.valid) argsValid = 0;
        // 实参本身不合法时记住这个状态。
        if(info.valid && function != NULL && function->isFunction && count < function->paramCount){
        // 先保证函数存在且当前下标不越界。
            ParamType expected = function->params[count];
            // 取同一位置的形参要求。
            if(info.baseType != expected.baseType || info.isArray != expected.isArray || info.baseType == TYPE_VOID)
            // 比较基本类型、数组属性，拒绝 void 结果。
                mismatch = 1;
                // 先记下类型问题，优先检查总数。
        }
        count++;
        // 只在真正的实参之后推进下标。
    }
    if(function == NULL || !function->isFunction) return invalid;
    // 无对应函数就没有可用的返回类型。
    if(count != function->paramCount){
    // 比较实参和形参总数。
        semanticError(semantic, name->line, 'd');
        // 数量不同报 d。
        return invalid;
        // 结束本次检查。
    }
    if(argsValid && mismatch){
    // 数量正确且子表达式有效后再报告类型不匹配。
        semanticError(semantic, name->line, 'e');
        // 在调用名字行报 e。
        return invalid;
        // 不给外层返回有效值。
    }
    ExprInfo result = expressionType(function->baseType, 0);
    // 用函数返回类型构造调用的结果。
    result.valid = argsValid;
    // 实参无效时调用结果也无效。
    return result;
    // 交回给上层表达式继续分析。
}

/* 输入初值、目标基本类型和数组标志，逐项检查。当前参数不含数组实际长度。 */
static void analyzeInitializer(const AstNode *node, BaseType target, int isArray, Semantic *semantic){
// 联动检查　声明和初值按每个定义分别看。长度是 ConstExp，实际数量只数列表内的值。语义阶段要报错就要能在这里取得长度，生成阶段的 Var.count 建立得更晚。
    if(node == NULL) return;
    // 允许普通变量未初始化。
    for(const AstNode *child = node->firstChild; child != NULL; child = child->nextSibling){
    // 遍历初始化列表的直接孩子。
        if(terminal(child, STRCON)){
        // 字符串常量单独检查。
            if(target != TYPE_CHAR || !isArray) semanticError(semantic, nodeLine(child), 'e');
            // 字符串只适合字符数组。
        } else if(named(child, "Exp") || named(child, "ConstExp")){
        // 普通和常量初值都要查类型。统计个数可在这里数直接孩子。
            ExprInfo value = analyzeExpr(child, semantic);
            // 递归检查每个初值。
            if(value.valid && (!scalar(value) || value.baseType != target))
            // 只接受有效、同类型的标量。
                semanticError(semantic, nodeLine(child), 'e');
                // 类型问题报在这个初值的位置。
        } else if(child->name != NULL){
        // 若还有嵌套的文法层。
            analyzeInitializer(child, target, isArray, semantic);
            // 递归检查下一层，标点直接跳过。
        }
    }
}

/* 检查声明并登记符号，留意同层重定义和常量属性。 */
/*
 * 若考数组初值数量，长度入口在 bracket->nextSibling，初值列表在 init。
 * analyzeExpr 只给类型，size 变量不是具体长度。若允许 n+1 或 const 名，不能只读第一个数字。
 * 先按题面求出长度，再数 InitVal 的 Exp 或 ConstInitVal 的 ConstExp，逗号和括号不计。
 * 字符串用解码后的 valueLength，是否计结尾零、少填能否补零、错报哪行都按当场规则。
 * 验空列表、少一项、刚好、超一项。语义错误要在本阶段报告，不能只等 Codegen 失败。
 */
static void checkConstantSource(const AstNode *node,Semantic *sem,const Token *decl) {
// 把只能在运行时取得的值拦在生成阶段之前。
    if (!node || !node->name) return;
    // 跳过空初值和纯标点。
    const AstNode *head=node->firstChild;
    // 查看结构首项，避免把运算符当变量。
    if (named(node,"UnaryExp")) {
    // 函数调用和自增自减都不能写进常量初值。
        if (terminal(head,LENTK)) {
            const Token *array=firstToken(childNamed(node,"LVal"));
            // lenof 可以查普通数组，但不能在尚未登记地址时引用自身。
            if (decl && array && !strcmp(array->lexeme,decl->lexeme)) semanticError(sem,array->line,'p');
            // 自引用在生成环境里还没有完成登记。
            return;
        }
        // lenof 只需要声明的长度，无需读取数组内容。
        if (terminal(head,IDENFR) || named(head,"LVal") || (named(head,"UnaryOp") && (terminal(head->firstChild,BET) || terminal(head->firstChild,DECTK)))) {
            semanticError(sem,nodeLine(node),'p');
            // 本版用 p 表示常量位置出现运行时操作。
            return;
            // 同一个更新表达式不再重复报告目标。
        }
    }
    if (named(node,"LVal")) {
    // 数组元素也要看原数组是不是常量。
        const Token *name=firstToken(node);
        // 取使用位置的名字和行号。
        Symbol *v=scopeLookup(sem->currentScope,name->lexeme,name->lexemeLength);
        // 只查已有记录，未定义由 analyzeExpr 报 c。
        if (v && (!v->isConst || (decl && v->name==decl->lexeme))) semanticError(sem,name->line,'p');
        // 符号借用声明 Token 的文本地址，因此这里可用指针身份排除自身初值。
    }
    for (const AstNode *p=head;p;p=p->nextSibling) checkConstantSource(p,sem,decl);
    // 继续检查下标、三目两臂和各个候选项。
}
static void registerVarDef(const AstNode *node, BaseType type, Semantic *semantic, int isConst, int isStatic){
// 联动检查　声明和初值按每个定义分别看。长度是 ConstExp，实际数量只数列表内的值。语义阶段要报错就要能在这里取得长度，生成阶段的 Var.count 建立得更晚。
    const Token *ident = firstToken(node);
    // 拿到定义的名字，不能拿整个声明开头的 int。
    if(ident == NULL || ident->type != IDENFR) return;
    // 名字不合法就跳过。
    Symbol symbol = {0};
    // 先清零标志位。
    symbol.name = ident->lexeme;
    // 借用名字拼写。
    symbol.name_length = ident->lexemeLength;
    // 按真实长度比较名字。
    symbol.line = ident->line;
    // 记录声明行，同层重复时用它。
    symbol.baseType = type;
    // 登记元素类型。
    symbol.isConst = isConst;
    // 记住是否 const，之后赋值、输入、自增都要检查它。
    symbol.isStatic = isStatic;
    // 记录静态存储属性。
    const AstNode *bracket = node->firstChild != NULL ? node->firstChild->nextSibling : NULL;
    // 看名字后的直接兄弟。
    symbol.isArray = terminal(bracket, LBRACK);
    // 紧跟左方括号就是数组声明。
    if(symbol.isArray){
    // 数组才需要长度检查。
        ExprInfo size = analyzeExpr(bracket->nextSibling, semantic);
        // 取得长度表达式的类型。这里还没有得到具体长度数值。
        checkConstantSource(bracket->nextSibling,semantic,NULL);
        // 长度只允许依赖已经可知的常量。
        if(size.valid && (!scalar(size) || size.baseType != TYPE_INT))
        // 长度必须是 int 标量。
            semanticError(semantic, nodeLine(bracket->nextSibling), 'e');
            // 在长度表达式处报告 e。
    }
    insertFunctionSymbol(semantic, semantic->currentScope, &symbol);
    // 写入当前层，重名检查发生在这里。
    const AstNode *init = childNamed(node, isConst ? "ConstInitVal" : "InitVal");
    // 匹配声明对应的初值节点，允许没有 InitVal。
    if (terminal(node->lastChild,CINTK) && (isStatic || symbol.isArray || semantic->currentScope==semantic->globalScope))
        semanticError(semantic,ident->line,'e');
        // 声明式输入仅用于自动局部标量，静态存储要求常量初值。
    analyzeInitializer(init, type, symbol.isArray, semantic);
    // 检查各项类型。若要比数量，另求长度的实际数值，不能拿 ExprInfo 当长度。
    if (isConst || isStatic || semantic->currentScope==semantic->globalScope)
        checkConstantSource(init,semantic,ident);
        // 副作用与普通变量读不能出现在常量、静态或全局初值中。
}

/* 维护函数签名、形参作用域及返回要求。 */
/*
 * 处理函数先登记签名，再检查函数体，递归调用才能找到自己。形参与最外层局部声明共享作用域。
 * 非 void 函数按当前规则查看最后一条 BlockItem，缺返回报 g，位置是右花括号。
 * 若题目要求所有路径都返回，就需要另外分析 if 两支等控制流，单看最后一句不够。
 */
static void analyzeFunction(const AstNode *node, Semantic *semantic){
// 联动检查　形参改 parseFuncFParam 和签名登记，实参改 parseFuncRParams 和 analyzeCall。类型和个数匹配后，检查 Codegen.signature、call、function 传递的值或地址。
    const AstNode *ident = NULL, *body = childNamed(node, "Block");
    // 预留函数名并取出函数体。
    const AstNode *params = childNamed(node, "FuncFParams");
    // 形参列表可以为空。
    BaseType returnType = TYPE_INT;
    // 主函数没有普通 FuncType，默认返回 int。
    const Token *type = firstToken(childNamed(node, "FuncType"));
    // 在 FuncType 下读取类型词。
    if(type != NULL) returnType = type->type == VOIDTK ? TYPE_VOID : type->type == CHARTK ? TYPE_CHAR : TYPE_INT;
    // 把返回关键词翻译成语义类型。
    for(const AstNode *child = node->firstChild; child != NULL; child = child->nextSibling)
    // 只遍历函数直接孩子。
        if(terminal(child, IDENFR)) ident = child;
        // 只取直接的标识符，避开形参和函数体内的名字。
    Symbol function = {0};
    // 新建函数符号。
    function.baseType = returnType;
    // 把返回类型写入记录。
    function.isFunction = 1;
    // 标明它可以被调用。
    if(ident != NULL){
    // 主函数不走普通标识符分支。
        function.name = ident->token->lexeme;
        // 保存函数名。
        function.name_length = ident->token->lexemeLength;
        // 保存查表长度。
        function.line = ident->token->line;
        // 记录函数名所在行。
    }
    for(const AstNode *param = params != NULL ? params->firstChild : NULL; param != NULL; param = param->nextSibling)
    // 第一遍扫描形参列表。
        if(named(param, "FuncFParam")) function.paramCount++;
        // 只数形参，不把逗号也算进去。
    if(function.paramCount > 0){
    // 有参数才需要空间。
        function.params = calloc(function.paramCount, sizeof(*function.params));
        // 为签名中的每个形参分配记录。
        if(function.params == NULL) memoryFailure();
        // 检查内存。
    }
    Scope *saved = semantic->currentScope;
    // 记住外层，函数名稍后登记在这一层。
    semantic->currentScope = createScope(semantic, saved);
    // 新建局部表，形参与函数体最外层变量共用它。
    size_t index = 0;
    // 从第一个形参开始填签名。
    for(const AstNode *param = params != NULL ? params->firstChild : NULL; param != NULL; param = param->nextSibling){
    // 再扫一次填写具体类型。
        if(!named(param, "FuncFParam")) continue;
        // 略过分隔符。
        Symbol symbol = {0};
        // 初始化一个局部形参符号。
        symbol.isParameter=1;
        // 标记源程序形参，实参数组长度没有随地址传进来。
        symbol.baseType = readDeclType(param);
        // 从 BType 得到基本类型。
        for(const AstNode *child = param->firstChild; child != NULL; child = child->nextSibling){
        // 在当前形参内找名字和方括号。
            if(terminal(child, IDENFR)){
            // 取到名字叶子。
                symbol.name = child->token->lexeme;
                // 记录名字原文。
                symbol.name_length = child->token->lexemeLength;
                // 记录字节长度。
                symbol.line = child->token->line;
                // 记录位置供重名诊断。
            } else if(terminal(child, LBRACK)) symbol.isArray = 1;
            // 出现左方括号表示传入数组。
        }
        function.params[index++] = (ParamType){symbol.baseType, symbol.isArray};
        // 将形参基本类型和数组属性写入函数签名。
        if(symbol.name != NULL) insertFunctionSymbol(semantic, semantic->currentScope, &symbol);
        // 形参名放在函数内，不能污染全局表。
    }
    int prototype=named(node,"FuncDecl");
    // 原型与定义共用形参分析。
    function.pendingDefinition=prototype;
    // 新出现的原型要在文件末检查是否实现。
    if (ident) {
    // main 没有普通函数标识符。
        Symbol *old=scopeFindLocal(saved,function.name,function.name_length);
        // 只查当前全局层，不把同名运行库当成重复声明。
        if (!old) {
        // 首次遇到这个函数。
            if (insertFunctionSymbol(semantic,saved,&function)!=1) free(function.params);
            // 登记成功后由作用域持有参数表。
        } else {
        // 名字已经存在，核对两套签名。
            int same=old->isFunction && old->baseType==function.baseType && old->paramCount==function.paramCount;
            // 先比返回值和参数个数。
            for (size_t i=0;same && i<function.paramCount;i++) {
            // 再逐项比较类型和数组属性，忽略形参名。
                ParamType a=old->params[i], b=function.params[i];
                // 按位置配对。
                same=a.baseType==b.baseType && a.isArray==b.isArray;
                // int 与 int 数组不能互换。
            }
            if (!old->isFunction || (!prototype && !old->pendingDefinition)) semanticError(semantic,function.line,'b');
            // 变量同名或出现第二个函数体。
            else if (!same) semanticError(semantic,function.line,'e');
            // 原型与定义冲突。
            if (!prototype) old->pendingDefinition=0;
            // 定义到达，避免再报一次缺失定义。
            free(function.params);
            // 保留第一次插入的签名，释放本次临时副本。
        }
    } else free(function.params);
    // main 不需要登记形参表。
    if (prototype) {
    // 原型没有主体和返回语句。
        semantic->currentScope=saved;
        // 退出原型的形参作用域。
        return;
        // 不能再检查函数末尾的 return。
    }
    BaseType savedReturn = semantic->returnType;
    // 暂存调用本函数前的返回类型环境。
    size_t savedLoop = semantic->loopDepth, savedSwitch = semantic->switchDepth;
    // 记住之前的嵌套深度。
    semantic->returnType = returnType;
    // 后续 return 对照当前函数类型。
    semantic->loopDepth = semantic->switchDepth = 0;
    // 新函数不能继承外层的 break 和 continue 权限。
    const AstNode *lastItem = NULL;
    // 准备记录函数末尾的块项。
    for(const AstNode *child = body != NULL ? body->firstChild : NULL; child != NULL; child = child->nextSibling){
    // 直接访问函数体各孩子，避免再为外层块创建一层作用域。
        if(named(child, "BlockItem")) lastItem = child;
        // 最后一次遇到的块项用于尾部 return 检查。
        visitNode(child, semantic);
        // 逐项执行语义检查。
    }
    if(returnType != TYPE_VOID){
    // 非 void 函数需要结尾 return。
        const AstNode *stmt = childNamed(lastItem, "Stmt");
        // 取最后一项中的直接 Stmt。
        if(stmt == NULL || !terminal(stmt->firstChild, RETURNTK)){
        // 本项目按末句判断，未在这里做所有路径分析。
            const AstNode *close = body != NULL ? body->lastChild : NULL;
            // 定位函数体结束花括号。
            semanticError(semantic, nodeLine(close), 'g');
            // 在右花括号行报 g。
        }
    }
    semantic->returnType = savedReturn;
    // 恢复外部返回类型。
    semantic->loopDepth = savedLoop;
    // 恢复原先循环深度。
    semantic->switchDepth = savedSwitch;
    // 恢复原先选择深度。
    semantic->currentScope = saved;
    // 回到之前的符号表。
}

/* 对照格式符和实参，实际输出代码由 Codegen 的 print 生成。 */
/*
 * 新增占位符时这里有两轮扫描。先比数量报 l，再对每个 Exp 检查类型报 e。
 * 两轮都要认识新格式，Codegen.print 还要消费同一个实参。%d 对 int，%c 对 char，%s 对 char 数组。
 */
static void analyzePrintf(const AstNode *node, Semantic *semantic){
// 联动检查　新格式需要同步两处语义 strchr 和一处生成 strchr，再改期望类型和输出分支。借它写 cin 时保留语句入口，改查 LVal，按目标逐个读写。
    const Token *format = NULL;
    // 暂存格式串叶子。cin 没有这项。
    size_t args = 0, formats = 0;
    // 分开统计实际参数数和格式数量。
    for(const AstNode *child = node->firstChild; child != NULL; child = child->nextSibling){
    // 第一遍顺着 Stmt 的直接孩子从左到右走。链式输入可照抄这个循环。
        if(terminal(child, STRCON)) format = child->token;
        // STRCON 是词法叶子，取原始 Token 才能看百分号。
        if(named(child, "Exp")) args++;
        // Exp 是非终结符，每个直接 Exp 只算一个参数，别把参数里的子表达式重复计数。
    }
    if(format != NULL){
    // 找到格式串才读取内容。
        for(size_t i = 1; i + 1 < format->lexemeLength; ++i){
        // 排除两端引号，按源码字符扫描。
            if(format->lexeme[i] == '\\'){ i++; continue; }
            // 反斜杠和后面一位成对跳过，转义内容不算占位符。
            if(format->lexeme[i] == '%' && i + 2 < format->lexemeLength &&
            // 看见百分号并确认后面还有一位有效内容。
               strchr("dcsb", format->lexeme[i + 1]) != NULL){formats++; i++;}
               // 只数 d、c、s 三种格式，命中后越过格式字母。加格式要同步第二遍。
        }
    }
    if(args != formats) semanticError(semantic, nodeLine(node), 'l');
    // 数量不同在 printf 所在行记小写 l。cin 没有格式匹配，不搬这条。
    size_t cursor = 1;
    // 从开引号后开始配对，游标在各参数之间保留。
    for(const AstNode *child = node->firstChild; child != NULL; child = child->nextSibling){
    // 第二遍仍按源码顺序，给每个表达式匹配下一个格式。
        if(!named(child, "Exp")) continue;
        // 只处理 Exp。长得像 cin 的循环要改为只选 LVal。
        ExprInfo info = analyzeExpr(child, semantic);
        // 取得实参类型，同时发现名字或数组下标错误。输入改为检查可写目标。
        char spec = 0;
        // 零表示还没配到格式。
        while(format != NULL && cursor + 1 < format->lexemeLength){
        // 在剩余格式串里继续找，已经匹配过的不会再用。
            if(format->lexeme[cursor] == '\\'){ cursor += 2; continue; }
            // 跳过一个完整转义对。
            if(format->lexeme[cursor] == '%' && cursor + 2 < format->lexemeLength &&
            // 确认是百分号并且下一字符还在引号内。
               strchr("dcsb", format->lexeme[cursor + 1]) != NULL){
               // 第二遍也只接受 d、c、s、b。两处列表和 Codegen.print 必须一致。
                spec = format->lexeme[cursor + 1]; cursor += 2; break;
                // 记住格式字母，游标越过两位，停下来检查当前参数。
            }
            cursor++;
            // 普通文本向后移动一位。
        }
        if(args == formats && info.valid && spec != 0){
        // 只有个数一致、表达式有效且配对成功才进一步比较。
            ExprInfo expected = expressionType((spec == 'd' || spec == 'b') ? TYPE_INT : TYPE_CHAR, spec == 's');
            // %d 和 %b 要 int，%c 要 char，%s 要 char 数组。最后一个参数区分数组与标量。
            if(!sameType(info, expected)) semanticError(semantic, nodeLine(node), 'e');
            // 类型或数组属性不同报 e。若是新格式还要定义这里的预期类型。
        }
    }
}

/* 检查选择值、标签类型、重复 case 和 default，进出时维护 switchDepth。 */
static void analyzeSwitch(const AstNode *node, Semantic *semantic){
// 联动检查　改 case 形式时同步检查标签取值、去重、statement 和 switchEdges。只有 switch 时允许 break，continue 需要外层循环。
    const AstNode *exp = childNamed(node, "Exp");
    // 取出 switch 括号内的判别值。
    ExprInfo value = analyzeExpr(exp, semantic);
    // 检查表达式类型。
    if(value.valid && !scalar(value)) semanticError(semantic, nodeLine(exp), 'e');
    // 整个数组和 void 都不能直接选择分支。
    size_t count = 0;
    // 从零统计标签。
    for(const AstNode *child = node->firstChild; child != NULL; child = child->nextSibling)
    // 遍历 switch 的直属节点。
        if(named(child, "CaseStmt")) count++;
        // 每个 CaseStmt 预留一个位置。
    const Token **seen = count != 0 ? calloc(count, sizeof(*seen)) : NULL;
    // 为检查重复标签准备记录。
    if(count != 0 && seen == NULL) memoryFailure();
    // 检查分配失败。
    size_t seenCount = 0;
    // 当前已有多少个普通 case 值。
    int hasDefault = 0;
    // 默认分支还没出现。
    semantic->switchDepth++;
    // 在检查各分支期间允许 break。
    for(const AstNode *child = node->firstChild; child != NULL; child = child->nextSibling){
    // 按出现顺序扫描。
        if(!named(child, "CaseStmt")) continue;
        // 略过关键字、括号和判别值。
        const AstNode *label = child->firstChild;
        // 第一个词区分 case 和 default。
        if(terminal(label, DEFAULTTK)){
        // 默认分支不需要检查数字。
            if(hasDefault) semanticError(semantic, nodeLine(label), 'n');
            // 第二次出现 default 报 n。
            hasDefault = 1;
            // 记住已遇到默认分支。
        } else if(terminal(label, CASETK)){
        // 普通标签要检查值。
            const AstNode *number = childNamed(child, "Number");
            // 取出 Number，扩展常量标签要同步修改。
            ExprInfo caseType = analyzeNumber(number);
            // 检查字符或整数类型。
            const Token *token = firstToken(number);
            // 取得实际常量，以便比较是否重复。
            if(value.valid && caseType.valid && !sameType(value, caseType))
            // 有效时检查是否匹配判别值的类型。
                semanticError(semantic, nodeLine(label), 'e');
                // 标签类型不符报 e。
            if(token != NULL){
            // 有数字记录才参与比较。
                for(size_t i = 0; i < seenCount; ++i)
                // 逐个看之前出现的标签。
                    if(seen[i]->type == token->type && seen[i]->number == token->number)
                    // 同类型且数值相同就重复，不靠文本拼写。
                        semanticError(semantic, nodeLine(label), 'n');
                        // 在重复处报 n。
                seen[seenCount++] = token;
                // 登记本次常量。
            }
        }
        for(const AstNode *stmt = child->firstChild; stmt != NULL; stmt = stmt->nextSibling)
        // 标签下可以有多条语句。
            if(named(stmt, "Stmt")) visitNode(stmt, semantic);
            // 只递归处理语句，跳过标签和值。
    }
    semantic->switchDepth--;
    // 退出 switch，恢复外层 break 环境。
    free(seen);
    // 释放临时去重数组。
}

/* 检查赋值、跳转和返回等语句。新增写操作必须检查常量左值。 */
/*
 * 新增独立语句在这里按 first 分发。已处理的分支要 return，防止再从通用路径访问。
 * 输入或交换语句只给写目标做 const 检查。循环则先检查条件，进循环体前增加 loopDepth，出来减回。
 * break 允许在循环或 switch，continue 要有外层循环。检查嵌套时用深度，退出内层后外层仍有效。
 */
static void analyzeStmt(const AstNode *node, Semantic *semantic){
// 联动检查　先看 parseStmt 实际挂的第一个孩子。写目标仿赋值，读多项仿 printf 遍历。跳转语句还要对照 loopDepth、switchDepth、brk、cont 和 terminated。
    const AstNode *first = node->firstChild;
    // 由 Stmt 的首孩子决定分支。printf 与 cin 的首项是关键字，赋值的首项是 LVal。
    if(first == NULL) return;
    // 没有内容就结束。
    if (terminal(first,CINTK) || terminal(first,SWAPTK)) {
    // 输入和交换都需要检查每个目标。
        ExprInfo prev={0};
        // 保存交换语句中第一个目标的类型。
        for (const AstNode *p=first;p;p=p->nextSibling) if (named(p,"LVal")) {
        // 跳过关键字和标点。
            ExprInfo x=writable(p,semantic,0);
            // 每个左值单独查类型和常量属性。
            if (terminal(first,SWAPTK) && prev.valid && x.valid && !sameType(prev,x)) semanticError(semantic,nodeLine(p),'e');
            // 交换要求两个对象类型相同。
            prev=x;
            // 链式输入允许两个目标的类型不同。
        }
        return;
        // 不再按普通赋值解释。
    }
    if (terminal(first,COUTTK)) {
    // 输出允许标量、字符串和字符数组。
        for (const AstNode *p=first;p;p=p->nextSibling) if (named(p,"Exp")) {
        // 字面字符串不需要额外类型推断。
            ExprInfo x=analyzeExpr(p,semantic);
            // 检查实参本身。
            if (x.valid && !scalar(x) && !(x.isArray && x.baseType==TYPE_CHAR)) semanticError(semantic,nodeLine(p),'e');
            // 拒绝空返回和整数数组。
        }
        return;
        // 一条输出链检查完毕。
    }
    if (terminal(first,TIMESTK) || terminal(first,FOREACHTK)) {
    // 遍历与定次循环不声明新变量。
        if (terminal(first,TIMESTK)) intValue(childNamed(node,"Exp"),semantic);
        // 循环次数要求 int。
        else {
        // foreach 要分别检查接收者和源数组。
            const AstNode *lv=childNamed(node,"LVal");
            // 第一个直接左值是接收者。
            ExprInfo target=writable(lv,semantic,0);
            // 常量、整数组均不可写作目标。
            ExprInfo source=fixedArray(lv->nextSibling->nextSibling,semantic);
            // 跳过冒号取源。
            if (target.valid && source.valid && target.baseType!=source.baseType) semanticError(semantic,nodeLine(lv),'e');
            // 元素类型必须一致。
        }
        semantic->loopDepth++;
        // 开始允许 break 和 continue。
        visitNode(childNamed(node,"Stmt"),semantic);
        // 只遍历主体，头部已经检查过。
        semantic->loopDepth--;
        // 离开循环恢复层数。
        return;
        // 避免重复检查。
    }
    if (terminal(first,FORTK) || terminal(first,DOTK) || terminal(first,REPEATTK)) {
    // 进入新增循环时同步维护嵌套深度。
        Scope *outer=semantic->currentScope;
        // 退出 for 后恢复原作用域。
        if (terminal(first,FORTK)) semantic->currentScope=createScope(semantic,outer);
        // 循环头声明只在本循环可见。
        semantic->loopDepth++;
        // 允许体内 break 和 continue。
        for (const AstNode *p=first;p;p=p->nextSibling) visitNode(p,semantic);
        // 初始化、条件、更新和循环体均检查一次。
        semantic->loopDepth--;
        // 恢复循环嵌套层数。
        semantic->currentScope=outer;
        // 恢复被循环变量遮蔽的名字。
        return;
        // 防止普通遍历重复登记。
    }
    if(named(first, "LVal")){
    // 仅当第一项为 LVal 才按赋值处理。cin 的目标在关键字后，要另找 LVal。
        const AstNode *assign = first->nextSibling;
        // 第二项是赋值号，右值在它的下一个兄弟位置。
        // 复合赋值和普通赋值共享同型、标量和只读检查。
        ExprInfo left = analyzeLVal(first, semantic);
        // 检查目标名字和下标。新增写操作应保留这一句并传自己的 LVal。
        const Token *name = firstToken(first);
        // 到左值内部取名字 Token，a[i] 应得到 a。
        Symbol *symbol = name != NULL ? scopeLookup(semantic->currentScope, name->lexeme, name->lexemeLength) : NULL;
        // 查声明才能知道是否 const。前一步已对未定义名字报过错。
        if(symbol != NULL && symbol->isConst) semanticError(semantic, nodeLine(first), 'h');
        // 查不到时不能解引用。写常量在目标行报 h，cin 和自增都借用这条。
        ExprInfo right = analyzeExpr(assign != NULL ? assign->nextSibling : NULL, semantic);
        // 越过等号分析右边的 Exp。输入语句没有这一棵右值树。
        if(left.valid && right.valid && (!scalar(left) || !scalar(right) || !sameType(left, right)))
        // 两边有效才比较，要求同类型标量。
            semanticError(semantic, nodeLine(assign), 'e');
            // 不符时在赋值号位置报 e。
        return;
        // 完成专门检查，避免通用遍历再次处理同一棵树。
    }
    if(terminal(first, RETURNTK)){
    // 关键字 return 开头，按当前函数签名检查。
        const AstNode *exp = childNamed(node, "Exp");
        // 没有返回值时这里得到空指针。
        ExprInfo value = {0};
        // 预备一个无效类型，表示尚无表达式。
        if(exp != NULL) value = analyzeExpr(exp, semantic);
        // 有返回值才分析。
        if(semantic->returnType == TYPE_VOID){
        // void 函数不应带值。
            if(exp != NULL) semanticError(semantic, nodeLine(first), 'f');
            // 多带了值就报 f。
        } else if(exp == NULL || (value.valid && (!scalar(value) || value.baseType != semantic->returnType))){
        // 有返回类型时检查是否缺值，或给了数组、错误类型。
            semanticError(semantic, nodeLine(first), 'e');
            // 返回类型不匹配报 e。
        }
        return;
        // 结束返回语句的检查。
    }
    if(terminal(first, BREAKTK) || terminal(first, CONTINUETK)){
    // 两种控制转移共用上下文检查。
        if(semantic->loopDepth == 0 && (terminal(first, CONTINUETK) || semantic->switchDepth == 0))
        // 没有循环时 continue 一定错，break 还要看是否在 switch 中。
            semanticError(semantic, nodeLine(first), 'm');
            // 没有合法目标时报告 m。
        return;
        // 不要把跳转叶子当成表达式。
    }
    if(terminal(first, PRINTFTK)){ analyzePrintf(node, semantic); return; }
    // 首词是 printf 就把整棵 Stmt 交给 analyzePrintf。新增输入可平行分支传 node。
    if(terminal(first, SWITCHTK)){ analyzeSwitch(node, semantic); return; }
    // 选择语句交给专用检查，维护 switchDepth。
    if(terminal(first, WHILETK)){
    // 循环入口，增加其他循环时借用下面的进入与退出逻辑。
        analyzeExpr(childNamed(node, "Cond"), semantic);
        // 先检验循环条件，避免在循环体内才登记条件用到的变量。
        semantic->loopDepth++;
        // 处理循环体期间允许 break 和 continue。
        for(const AstNode *child = first; child != NULL; child = child->nextSibling)
        // 扫描直接孩子。
            if(named(child, "Stmt")) visitNode(child, semantic);
            // 只处理循环体，不要再检查一遍条件。
        semantic->loopDepth--;
        // 退出一层，不能直接清零，否则嵌套循环会出错。
        return;
        // 结束专用遍历。
    }
    for(const AstNode *child = first; child != NULL; child = child->nextSibling)
    // 剩下的语句按直接孩子逐个走。
        visitNode(child, semantic);
        // 交给 visitNode 自动分流。新增写操作只靠遍历检查不出写常量。
}

/* 根据语法节点分发语义检查，避免同一个子树重复上报错误。 */
/*
 * 语义遍历入口。节点名字决定谁负责往下走。新节点如果在某个提前 return 的分支中，
 * 就要显式让那个分支检查孩子。离开 Block 恢复 currentScope，后面的语句才不会看见内层变量。
 */
static void visitNode(const AstNode *node, Semantic *semantic){
// 从树根或子树递归分派。进入块创建新作用域，离开时恢复。已有专用函数的节点会提前返回。
    if(node == NULL || node->name == NULL) return;
    // 叶子没有单独的语义任务。
    if(named(node,"FuncDecl") || named(node, "FuncDef") || named(node, "MainFuncDef")){
    // 普通函数与主函数共用入口。
        analyzeFunction(node, semantic); return;
        // 分析形参、函数体及末尾返回，然后停止当前层遍历。
    }
    if(named(node, "VarDecl") || named(node, "ConstDecl")){
    // 两种声明都可能一次定义多个名字。
        BaseType type = readDeclType(node);
        // 读取共用的 int 或 char。
        int isConst = named(node, "ConstDecl");
        // 区分常量与变量。
        int isStatic = terminal(node->firstChild, STATICTK);
        // 首词是否为 static。
        for(const AstNode *child = node->firstChild; child != NULL; child = child->nextSibling)
        // 从左到右扫描声明项。
            if(named(child, isConst ? "ConstDef" : "VarDef"))
            // 只取对应类型的定义节点。
                registerVarDef(child, type, semantic, isConst, isStatic);
                // 每个名字各登记一次，共用声明属性。
        return;
        // 不再递归登记同一个定义。
    }
    if(named(node, "Stmt")){ analyzeStmt(node, semantic); return; }
    // 遇到 Stmt 后切到按语句种类分发。
    if(named(node, "Exp") || named(node, "ConstExp") || named(node, "Cond") || named(node, "LVal")){
    // 识别直接交给类型检查器的表达式类节点。
        analyzeExpr(node, semantic); return;
        // 递归检查类型和内部错误，不再交给通用遍历。
    }
    Scope *saved = semantic->currentScope;
    // 记住当前作用域。
    if(named(node, "Block")) semantic->currentScope = createScope(semantic, saved);
    // 只有块再建一层作用域。
    for(const AstNode *child = node->firstChild; child != NULL; child = child->nextSibling)
    // 遍历当前层所有孩子。
        visitNode(child, semantic);
        // 递归处理嵌套结构。
    semantic->currentScope = saved;
    // 离开节点时恢复作用域，避免同名变量泄漏。
}

/* 把 Symbol 的多项属性翻译为输出文件中的类型名称。 */
static const char *symbolTypeName(const Symbol *symbol){
// 从这里往回看　Semantic.writeSymbols 会用到这个函数。
    if(symbol->isFunction){
    // 函数单独按返回类型输出类别。
        if(symbol->baseType == TYPE_VOID) return "VoidFunc";
        // 无返回值函数的显示名。
        return symbol->baseType == TYPE_CHAR ? "CharFunc" : "IntFunc";
        // 其余按字符或整数返回区分。
    }
    if(symbol->baseType == TYPE_CHAR){
    // 字符变量先看存储属性。
        if(symbol->isConst) return symbol->isArray ? "ConstCharArray" : "ConstChar";
        // 只读字符对象按数组与否区分。
        if(symbol->isStatic) return symbol->isArray ? "StaticCharArray" : "StaticChar";
        // 静态字符对象按数组与否区分。
        return symbol->isArray ? "CharArray" : "Char";
        // 其余按普通字符或字符数组输出。
    }
    if(symbol->isConst) return symbol->isArray ? "ConstIntArray" : "ConstInt";
    // 整数常量同样区分数组。
    if(symbol->isStatic) return symbol->isArray ? "StaticIntArray" : "StaticInt";
    // 整数静态对象区分数组。
    return symbol->isArray ? "IntArray" : "Int";
    // 默认是普通整数对象或数组。
}

/* 输出登记过的作用域和符号，受输出宏影响。返回是否成功。 */
static int writeSymbols(const Semantic *semantic){
// 从这里往回看　Semantic.semanticAnalyze 会用到这个函数。
    FILE *output = fopen("symbol.txt", "wb");
    // 新建符号表清单。
    if(output == NULL) return 0;
    // 无法打开就向上报告失败。
#if COMPILER_OUTPUT_SYMBOL
// 只有编译时开启符号输出才保留下方代码。
    if(semantic->parser->errorCount == 0){
    // 无诊断且启用清单输出时再打印。
        for(size_t i = 0; i < semantic->scopeCount; ++i){
        // 按作用域建立顺序走。
            const Scope *scope = semantic->scopes[i];
            // 获取当前表。
            for(size_t j = 0; j < scope->symbolCount; ++j){
            // 按声明插入顺序输出。
                const Symbol *symbol = &scope->symbols[j];
                // 读取本次的符号记录。
                if(fprintf(output, "%zu ", scope->id) < 0 ||
                   fwrite(symbol->name, 1, symbol->name_length, output) != symbol->name_length ||
                   fprintf(output, " %s\n", symbolTypeName(symbol)) < 0){
                // 一行写出作用域编号、声明原名和分类名。
                    fclose(output); return 0;
                    // 写失败时关闭文件并退出。
                }
            }
        }
    }
#else
// 关闭这项输出时编译下面的分支。
    (void)semantic;
    // 关闭符号清单时标记参数已处理。
    (void)symbolTypeName;
    // 防止未启用时出现函数未使用警告。
#endif
// 结束这项输出的条件编译，后面的代码两种配置都会保留。
    return fclose(output) == 0;
    // 检查关闭结果，确保最后一批内容已写出。
}

/* 整体语义入口，分析并回收作用域。即使返回成功也要看 parser.errorCount。 */
int semanticAnalyze(const AstNode *root, Parser *parser){
// 从这里往回看　Compiler.main 会用到这个函数。
    Semantic semantic = {0};
    // 每次分析从空状态开始。
    semantic.parser = parser;
    // 让语义和语法共用诊断表。
    initRuntime(&semantic);
    // 注册库函数。
    semantic.globalScope = createScope(&semantic, semantic.runtimeScope);
    // 把库表挂在用户全局表之外。
    semantic.currentScope = semantic.globalScope;
    // 从文件级声明开始查找。
    visitNode(root, &semantic);
    // 遍历全树，检查类型并建表。
    for (size_t i=0;i<semantic.globalScope->symbolCount;i++) {
    // 全部顶层声明处理完后再判定是否缺定义。
        Symbol *f=&semantic.globalScope->symbols[i];
        // 拿到当前全局符号。
        if (f->pendingDefinition) semanticError(&semantic,f->line,'c');
        // 本练习要求普通原型最终都在同一文件定义。
    }
    int success = writeSymbols(&semantic);
    // 先输出，再回收表项。
    for(size_t i = semantic.scopeCount; i > 0; --i) scopeFree(semantic.scopes[i - 1]);
    // 倒序销毁各作用域。
    free(semantic.scopes);
    // 释放保存作用域地址的数组。
    scopeFree(semantic.runtimeScope);
    // 单独释放未计入用户表的库函数层。
    return success;
    // 返回写文件的状态，是否有语义错误另看 parser 的错误数。
}
