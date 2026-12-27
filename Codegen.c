#include "Codegen.h"
// 引入生成 LLVM 中间代码的入口。
#include <stdarg.h>
// 引入可变参数，供格式化指令输出。
#include <stdint.h>
// 引入固定位宽整数和范围常量。
#include <stdio.h>
// 引入文件流和格式化读写。
#include <stdlib.h>
// 引入内存分配、释放及通用工具。
#include <string.h>
// 引入字符串比较和内存复制。
#include <setjmp.h>
// 引入跨函数错误恢复，失败时跳回统一出口。

/* Per-module arena: all names, scopes and signatures survive until emission ends. */
typedef struct Mem {
// 用一条链记录本模块申请过的内存。
    void *p;
    // 实际分配的对象。
    struct Mem *next;
    // 下一个待回收的记录。
} Mem;
// 模块结束后一起释放。
/*
 * 先问外层要拿什么。以下 lval 指向 LVal，expr 指向表达式子树。
 *   constant(c, expr)       编译期间就要求出整数，如数组长度。结果是 int32_t。
 *   expression(c, expr)     写出运行时计算的 IR，把结果交给外层。返回 Value。
 *   address(c, lval)        找到写入位置。对数组元素会计算下标，返回的 text 是地址。
 *   statement(c, stmt)      发出一整条语句。没有表达式结果可交给外层。
 *   condition(c, n, y, no)  条件成立跳 y，否则跳 no。用于 if 和循环。
 *
 * Value 的三个字段依次为 ch、array、text。{0,0,"7"} 表示 int 常量 7。
 * ch=1 是 char，array=1 说明这里传递数组。text 是写进 IR 的操作数文本。
 * 同一个结构也被 address 用来装地址，array=0 不保证 text 已经是数值。
 * 例如 int i=4; 地址 %v1 指向 i，load 得到的 %v2 才代表运行时读到的 4。
 */
typedef struct Value {
// 一次求值或寻址的结果，先看来自哪个函数。
    int ch, array;
    // ch 非零表示 i8，array 非零表示数组整体。
    const char *text;
    // 可能是字面量、临时名或地址。address 给位置，expression 通常给数值。
} Value;
// 普通整数用三个字段依次表示整数、标量、操作数文本。
/*
 * Var 记录本阶段的变量名、地址和类型。lookup 沿 Env 查最近声明。
 * v->values 用于已知初值和常量求值，运行时变量改动要发 store，不能去改这份 C 数组。
 */
typedef struct Var {
// 代码生成阶段的变量表项，和语义阶段的 Symbol 分开。
    const char *name, *addr;
    // 左边是源语言名字，右边是 LLVM 地址。
    int ch, array, parameter, constant;
    // 依次记录字符、数组、数组形参、常量属性。
    size_t count;
    // 数组元素数，标量按一项处理。
    int32_t *values;
    // 保存编译期可用的初值，不代表运行时最新内容。
    struct Var *next;
    // 本层下一个声明。
} Var;
// lookup 返回这个结构的指针。
typedef struct Env {
// 变量环境随块嵌套。
    Var *vars;
    // 当前作用域的变量链。
    struct Env *parent;
    // 同名查找从最近一层开始。
} Env;
// 进入块 push，退出恢复旧指针。
typedef struct Function {
// 生成调用需要的函数签名。
    const char *name, *ir;
    // 源名称与发给 LLVM 的函数名。
    int result, visible;
    // 返回类型编码和当前是否可见。
    size_t count;
    // 实参数量应与之相同。
    int *types, *arrays;
    // 逐项保存形参元素宽度和是否传指针。
    struct Function *next;
    // 继续查找其他函数。
} Function;
// call 与 function 必须读同一份签名。
typedef struct Context {
// 把模块内的生成状态集中在 c 中。
    Parser *diagnostics;
    // 复用前端的行号和错误排序。
    int strictInit;
    // 严格模式要求显式初值恰好填满数组。
    FILE *globals, *functions, *body, *allocations;
    // 依次缓存全局定义、函数、当前函数体和入口分配。
    Mem *mem;
    // 记录待释放的动态对象。
    Env *env;
    // 查变量从这层开始。
    Function *funcs;
    // 可调用函数的签名链。
    unsigned serial;
    // 临时值、标签和全局名共用递增编号。
    int result, terminated;
    // 当前返回类型和当前块是否已结束。
    const char *block, *brk, *cont;
    // 当前位置、break 目标、continue 目标。
    jmp_buf failure;
    // 生成失败时统一跳回清理位置。
} Context;
// 同一个模块中的各生成函数共享这份状态。
/* 检查语法节点名称，避免把终结符当成产生式。 */
static int named(const AstNode *n, const char *s) {
// 传 AST 节点和字符串，判断是否为指定文法节点。判断 LVal 传 "LVal"。
    return n && n->name && !strcmp(n->name, s);
    // 按非终结符名字匹配，例如 named(p, "LVal")。
}
/* 判断终结符类别。语句分发通常先看第一个孩子。 */
static int tok(const AstNode *n, TokenType t) {
// 判断叶子是否为指定 TokenType，例如 tok(a, LPARENT)。不能拿字符串代替枚举。
    return n && n->token && n->token->type == t;
    // 只认词法叶子，例如 tok(p, PRINTFTK)。不能传字符串。
}
/* 找指定名称的直接子节点，不跨入内部表达式。 */
static const AstNode *child(const AstNode *n, const char *s) {
// 返回第一个同名直接孩子。找输入目标用 child(n,"LVal")，找不到先检查中间是否还有一层。
    for (const AstNode *p = n ? n->firstChild : NULL; p; p = p->nextSibling)
    // 只枚举一层孩子。
        if (named(p, s))
        // 按文法名比较。
            return p;
            // 第一个匹配就返回，多目标要自己循环。
    return NULL;
    // 没找到时返回空。
}
/* 递归找第一个终结符，用来取得名字或字面量。 */
static const Token *first(const AstNode *n) {
// 递归找最左 Token。要取变量名可用 first(lval)->lexeme，前提是左值树完整。
    if (!n)
    // 先防止空树解引用。
        return NULL;
        // 空树没有首词。
    if (n->token)
    // 叶子已经有词法记录。
        return n->token;
        // 直接返回借用的 Token。
    for (const AstNode *p = n->firstChild; p; p = p->nextSibling) {
    // 否则按顺序遍历孩子。
        const Token *t = first(p);
        // 在当前子树往下找。
        if (t)
        // 找到有效的词。
            return t;
            // 立即交回，不再搜索右侧兄弟。
    }
    return NULL;
    // 找遍仍没有叶子，返回空。
}
/* 报生成错误并跳回 codegenWrite 的恢复处。用户源程序的规定诊断留给前端。 */
static void fail(Context *c, const char *message) {
// 从这里往回看　Codegen.alloc、Codegen.call、Codegen.cast、Codegen.constant 等 会用到这个函数。
    fprintf(stderr, "Code generation: %s\n", message);
    // 将 IR 生成失败的原因写入错误流。
    longjmp(c->failure, 1);
    // 跳回 codegenWrite 的统一清理位置。
}
/* 给当前模块分配清零内存，大小按字节，生成结束统一回收。 */
static void *alloc(Context *c, size_t n) {
// 从这里往回看　Codegen.call、Codegen.declaration、Codegen.function、Codegen.print 等 会用到这个函数。
    void *p = calloc(n ? n : 1, 1);
    // 分配清零空间，空请求也至少给一字节。
    Mem *m = malloc(sizeof(*m));
    // 新建一条回收记录。
    if (!p || !m) {
    // 两次申请必须同时成功。
        free(p);
        // 释放可能已申请的对象。
        free(m);
        // 释放可能已申请的记录。
        fail(c, "out of memory");
        // 通知生成入口统一清理。
    }
    m->p = p;
    // 记住对象地址。
    m->next = c->mem;
    // 接上原内存链。
    c->mem = m;
    // 新记录置于链首。
    return p;
    // 返回实际对象，后续不用逐个手工释放。
}
/* 按格式生成可保留到模块结束的字符串。返回 const char *，不用自己 free。 */
static const char *str(Context *c, const char *f, ...) {
// 从这里往回看　Codegen.codegenWrite、Codegen.collect、Codegen.declaration、Codegen.function 等 会用到这个函数。
    va_list a, b;
    // 准备两份变长参数。
    va_start(a, f);
    // 打开第一份。
    va_copy(b, a);
    // 复制一份给实际写入使用。
    int n = vsnprintf(NULL, 0, f, a);
    // 第一遍只计算结果长度。
    va_end(a);
    // 结束测长。
    if (n < 0) {
    // 格式出错则无法分配正确大小。
        va_end(b);
        // 先关闭第二份参数。
        fail(c, "cannot format IR");
        // 回到统一清理点。
    }
    char *s = alloc(c, (size_t)n + 1);
    // 多分配一字节存结束零。
    vsnprintf(s, (size_t)n + 1, f, b);
    // 第二遍写出完整字符串。
    va_end(b);
    // 结束参数遍历。
    return s;
    // 返回在本模块内有效的文本。
}
/* 生成新的 SSA 临时名。它与物理 MIPS 寄存器没有固定对应关系。 */
/*
 * reg(c) 只取一个新名字，例如 %v3。emit 才写指令，每个结果名只定义一次。
 * 同一变量可以反复 store 到同一地址。两次计算不能都把同一个 %v3 写在等号左边。
 * 用 const char * 接收名字。emit 中 %s 代入已有名字，写字面量百分号用 %% ，每条完整指令结尾写 \n。
 */
static const char *reg(Context *c) {
// 取新的 SSA 名字，实际定义靠 emit。每个运算结果都要独立的新名字。
    return str(c, "%%v%u", ++c->serial);
    // 生成未用过的 SSA 名字，例如 %v3。这里只起名，还没生成计算指令。
}
/* 取新的块名，例如 b3。写定义用名字本身，写跳转引用时要在 IR 中加百分号。 */
static const char *label(Context *c) {
// 从这里往回看　Codegen.condition、Codegen.expression、Codegen.openBlock、Codegen.statement 会用到这个函数。
    return str(c, "b%u", ++c->serial);
    // 为新基本块分配独立名字，例如 b4。
}
/* ch 为 0 返回 i32，非零返回 i8。不要传函数的 void 编码。 */
static const char *ty(int ch) {
// 从这里往回看　Codegen.address、Codegen.call、Codegen.cast、Codegen.condition 等 会用到这个函数。
    return ch ? "i8" : "i32";
    // ch 为真选 i8，否则选 i32。指针的星号由调用处补。
}
/* 包装一个立即数为 Value，文本可直接给 emit 使用，字符值限制为一个字节。 */
static Value val(Context *c, int ch, int32_t n) {
// 从这里往回看　Codegen.expression、Codegen.statement 会用到这个函数。
    Value v = {ch, 0, str(c, "%d", ch ? (int)(uint8_t)n : (int)n)};
    // 生成字面量文本，字符只保留低八位。无需发 load。
    return v;
    // 返回可直接拼进 IR 的值。
}
/* 按格式把文字追加到当前 IR 流。不会自动换行，返回类型是 void。 */
static void emit(Context *c, const char *f, ...) {
// 从这里往回看　Codegen.address、Codegen.call、Codegen.cast、Codegen.condition 等 会用到这个函数。
    va_list a;
    // 暂存格式参数。
    va_start(a, f);
    // 从模板之后开始读取参数。
    vfprintf(c->body ? c->body : c->functions, f, a);
    // 有函数体缓冲就写进去，否则写函数总流。这里只输出文本。
    va_end(a);
    // 结束参数读取。
}
/* 写一个标签，记录当前块，清除已终结状态。前一块若需跳到这里先调 jump。 */
static void start(Context *c, const char *l) {
// 从这里往回看　Codegen.condition、Codegen.expression、Codegen.function、Codegen.openBlock 等 会用到这个函数。
    emit(c, "%s:\n", l);
    // 写标签定义，不带引用时的百分号。
    c->block = l;
    // 记住当前块名，供后续跳转使用。
    c->terminated = 0;
    // 进入新块后允许继续发指令。
}
/* 当前块还没有结束才输出无条件跳转，并标记终结。重复调用不会多发一条 br。 */
static void jump(Context *c, const char *l) {
// 从这里往回看　Codegen.expression、Codegen.statement 会用到这个函数。
    if (!c->terminated) {
    // 仅当当前块尚未以 ret 或 br 结束时才补跳转。
        emit(c, "  br label %%%s\n", l);
        // 生成无条件跳转，目标用百分号引用。
        c->terminated = 1;
        // 标记块已结束，防止同一块有两个终结指令。
    }
}
/* 遇到前一块已终结时开新块，避免把普通指令写在 ret 或 br 之后。 */
static void openBlock(Context *c) {
// 从这里往回看　Codegen.statement、Codegen.walk 会用到这个函数。
    if (c->terminated)
    // 上一条已经终止时不能紧接普通指令。
        start(c, label(c));
        // 开一个有独立标签的新块。
}
/* 给 Context 新增一层变量环境。离开前用保存的旧 env 恢复。 */
static void push(Context *c) {
// 从这里往回看　Codegen.codegenWrite、Codegen.function、Codegen.walk 会用到这个函数。
    Env *e = alloc(c, sizeof(*e));
    // 新建空的局部变量表。
    e->parent = c->env;
    // 外层环境成为父链。
    c->env = e;
    // 后续声明插入新层。
}
/* 输入上下文和名字，按最近声明找 Var，读 ch、array、addr。未找到会触发生成失败。 */
static Var *lookup(Context *c, const char *n) {
// 联动检查　声明信息由 declaration 或 function 登记。p.ch 选宽度，p.array 判断整数组，p.text 是位置。改数组布局时核对 getelementptr 和 Mips.gep。
    for (Env *e = c->env; e; e = e->parent)
    // 从内到外沿环境链寻找。
        for (Var *v = e->vars; v; v = v->next)
        // 逐个看当前层的变量。
            if (!strcmp(v->name, n))
            // 按拼写内容比较，不能用指针相等判断名字。
                return v;
                // 返回最近的 Var，可查 ch、addr 和 array。
    fail(c, "unresolved variable");
    // 若找不到，先检查语义检查与生成的作用域是否一致。
    return NULL;
    // 满足接口返回类型，正常失败已经跳走。
}
/* 按源名字找当前可见签名，返回 Function *。查不到先看 collect 和可见性。 */
static Function *findFunction(Context *c, const char *n) {
// 从这里往回看　Codegen.call 会用到这个函数。
    for (Function *f = c->funcs; f; f = f->next)
    // 遍历收集好的函数。
        if (f->visible && !strcmp(f->name, n))
        // 同时要求名字相同且当前可见。
            return f;
            // 取回签名，用来决定参数和返回类型。
    fail(c, "unresolved function");
    // 无法解析时停止生成，检查 collect 与 visible。
    return NULL;
    // 失败路径已跳至统一清理。
}
/* 从 BType 判断字符类型。返回 1 表示 char，0 表示 int。 */
static int dtype(const AstNode *n) {
// 从这里往回看　Codegen.collect、Codegen.constant、Codegen.constantChar、Codegen.declaration 等 会用到这个函数。
    const Token *t = first(child(n, "BType"));
    // 找出类型节点下第一个词。
    return t && t->type == CHARTK;
    // 字符为真，整数为假。
}
static Value expression(Context *, const AstNode *);
// 提前声明。生成表达式计算并返回 Value。普通标量读值会 load，有副作用的表达式不要重复调用。
static void statement(Context *, const AstNode *);
// 提前声明。输入 Stmt，按孩子分派。赋值发 store，表达式语句可丢弃结果但不能跳过计算。
/*
 * 先区分存放时间和可写性。global 或 static 使用持久存储，const 单独决定是否允许修改。
 * v->count 是实际元素个数。语义阶段的 Symbol.isArray 只有真假，没有长度。
 * 持久对象的初值在生成时计算。普通局部变量即使空间在入口申请，初始化仍应在执行到声明时发生。
 * 例如循环体里 int x=get_int(); 每次进入都要读取。带初值列表的局部数组先清零再逐项写入。
 */
static void declaration(Context *, const AstNode *, int);
// 提前声明。传声明和全局标记。登记 Var、分配空间、处理初始值。数组长度检查在此处。
/*
 * 短路题先画两条边。x && f() 在 x 为假时直接去 no，x || f() 在 x 为真时直接去 yes。
 * 下面生成右侧的代码放在 next 块，运行时只有进入该块才会调用 f。不要提前求两侧的值。
 * 若要做三目，两个分支各算自己的值再汇合。此后端的 phi 有限制，先检查 Mips.c 的 addPhi。
 */
static void condition(Context *, const AstNode *, const char *, const char *);
// 提前声明。传条件节点、真标签、假标签。生成控制流，无数值返回，短路靠右侧代码所在的块实现。
static int copyFile(FILE *, FILE *);
// 提前声明。从源流开头复制到目标流。失败返回 0，用于拼接 alloca、正文、全局定义。
/* Constant folding follows the same i8/i32 rules as runtime expressions. */
/* 从常量表达式推断宽度，影响截断和有符号运算。新增会改变类型的运算要检查这里。 */
static int constantChar(Context *c, const AstNode *n) {
// 联动检查　数组长度和持久初值会用到编译期结果。新纯运算与 expression 对照，宽度变了再改 constantChar。运行时输入、自增均不能在此模拟副作用。
    if (named(n, "Number"))
    // 遇到字面量直接看词的种类。
        return first(n)->type == CHARCON;
        // 只有字符常量走八位路径。
    if (named(n, "LVal"))
    // 名字或数组元素查原声明。
        return lookup(c, first(n)->lexeme)->ch;
        // 从 Var 的 ch 取元素类型，无需计算地址。
    const AstNode *a = n ? n->firstChild : NULL;
    // 取当前的第一棵子树。
    if (!a)
    // 缺孩子时无法确定宽度。
        fail(c, "missing constant type");
        // 拒绝不完整的常量树。
    if (named(n, "PrimaryExp"))
    // 普通基本表达式可能有括号。
        return constantChar(c, tok(a, LPARENT) ? a->nextSibling : a);
        // 跳过左括号向内查，避免拿括号当数值。
    if (tok(a,MATCHTK) || tok(a,ABSTK) || tok(a,CLAMPTK) || tok(a,LENTK) || tok(a,SUMTK)) return 0;
    // 这些内建的结果都是整数。
    if (named(n, "UnaryExp")) {
    // 一元表达式可能改变宽度。
        if (tok(a, LPARENT))
        // 左括号开头是一元层上的显式转换。
            return dtype(n);
            // 使用强转目标类型。
        if (named(a, "UnaryOp"))
        // 看是否为一元运算。
            return first(a)->type == NOT ? 0 : constantChar(c, a->nextSibling);
            // 逻辑非统一返回整数，其他沿用操作数类型。
    }
    if (a->nextSibling && (named(n,"Exp") || named(n,"RelExp") || named(n,"EqExp") || named(n,"LAndExp") || named(n,"LOrExp"))) return 0;
    // 三目、比较和逻辑运算的结果为整数。
    return constantChar(c, a);
    // 普通算术沿左树继续查询。
}
/* 编译期求值供数组长度和常量初始化使用。新运算符需要与运行时 expression 同步。 */
/*
 * 常量题会走到这里，例如 const int k=2+3; int a[k];。
 * 新增纯算术若允许出现在常量表达式，这里和 expression 要算出相同的数。
 * 负数除法注意有符号类型。题面保证范围时也要检查中间乘积，先扩宽再乘。
 * 本练习的自增只在运行时出现，不能靠这里算 x+1 实现写回。
 */
static int32_t constant(Context *c, const AstNode *n) {
// 联动检查　数组长度和持久初值会用到编译期结果。新纯运算与 expression 对照，宽度变了再改 constantChar。运行时输入、自增均不能在此模拟副作用。
    if (!n)
    // 常量树缺失时无法计算。
        fail(c, "missing constant expression");
        // 报告错误，不能以零冒充结果。
    if (named(n, "Number"))
    // 字面量在 Token 里已有数值。
        return (int32_t)first(n)->number;
        // 读取数值字段而非 lexeme 指针。
    const AstNode *a = n->firstChild;
    // 取首孩子用于区分结构。
    if (named(n, "LVal")) {
    // 常量名或常量数组元素。
        Var *v = lookup(c, first(n)->lexeme);
        // 按首词拼写查生成阶段变量表。
        if (!v->constant || !v->values)
        // 必须确实是有值的常量。
            fail(c, "nonconstant array length or static initializer");
            // 拒绝用运行时变量作静态初值或数组长度。
        size_t i = 0;
        // 普通常量取第零项。
        if (a && tok(a->nextSibling, LBRACK))
        // 名字后有方括号才去算下标。
            i = (size_t)(uint32_t)constant(c, a->nextSibling->nextSibling);
            // 越过名字和左括号，在编译期求下标。
        if (i >= v->count)
        // 下标必须落在已有元素范围内。
            fail(c, "constant array index out of bounds");
            // 拒绝越界常量访问。
        return v->values[i];
        // 直接读常量表，不生成运行时 load。
    }
    if (named(n, "PrimaryExp"))
    // 括号不会改变常量的值。
        return constant(c, tok(a, LPARENT) ? a->nextSibling : a);
        // 跳过括号或直接计算唯一孩子。
    if (tok(a,LENTK) || tok(a,SUMTK)) {
    // 编译期只允许对常量数组求和，长度可来自普通数组。
        Var *v=lookup(c,first(child(n,"LVal"))->lexeme);
        // 按最近作用域定位实体数组。
        if (tok(a,LENTK)) return (int32_t)v->count;
        // 长度由声明时求出的值给出。
        if (!v->constant) fail(c,"sumof requires a constant array here");
        // 静态求值不能依赖运行时写入。
        uint32_t sum=0;
        // 以低 32 位累加。
        for (size_t i=0;i<v->count;i++) sum+=(uint32_t)v->values[i];
        // 包含未显式初始化的零元素。
        return (int32_t)sum;
        // 结果以 int 解释。
    }
    if (tok(a,ABSTK) || tok(a,CLAMPTK)) {
    // 常量绝对值和限幅。
        const AstNode *p=child(n,"Exp");
        // 首项是被处理的数。
        int32_t x=constant(c,p);
        // 求值一次。
        if (tok(a,ABSTK)) return x<0?(int32_t)(0u-(uint32_t)x):x;
        // 最小负整数保留低 32 位。
        p=p->nextSibling->nextSibling;
        // 越过逗号指向下界。
        int32_t lo=constant(c,p);
        // 取得下界。
        int32_t hi=constant(c,p->nextSibling->nextSibling);
        // 取得上界。
        if (x<lo) x=lo;
        // 先取较大者。
        return x>hi?hi:x;
        // 再取较小者。
    }
    if (tok(a,MATCHTK)) {
    // 编译期匹配与运行时一致，跳过不需要的候选值。
        const AstNode *p=child(n,"Exp");
        // 取第一个选择表达式。
        int32_t key=constant(c,p);
        // 只计算一次。
        while (p && p->nextSibling && tok(p->nextSibling,COMMA)) {
        // 逗号后可能是键或默认项。
            p=p->nextSibling->nextSibling;
            // 进入下一个键。
            if (!tok(p->nextSibling,COMMA)) return constant(c,p);
            // 最后一个表达式是默认值。
            int32_t k=constant(c,p);
            // 先求键值。
            p=p->nextSibling->nextSibling;
            // 取候选的结果表达式。
            if (key==k) return constant(c,p);
            // 命中时直接返回，后面的项都不会执行。
        }
        fail(c,"missing match default");
        // 正常程序已经在语义层检查了数量。
    }
    if (named(n, "UnaryExp")) {
    // 一元规则也有编译期路径。
        if (named(a, "UnaryOp")) {
        // 符号被包装成 UnaryOp。
            int32_t x = constant(c, a->nextSibling);
            // 计算该符号右边的值一次。
            TokenType op = first(a)->type;
            // 取得符号叶子的类别。
            if (op==BET || op==DECTK) fail(c,"update in constant expression");
            // 自增自减需要实际写回，不能当常量。
            if (op==INVTTK) return (int32_t)~(uint32_t)x;
            // 按位取反使用 32 位模式。
            int32_t result = op == MINU ? (int32_t)(0u - (uint32_t)x) : op == NOT ? !x : x;
            // 负号做零减，逻辑非判断零，正号原样返回。新前缀别误入默认路径。
            return constantChar(c, n) ? (int32_t)(uint8_t)result : result;
            // 字符结果截到 8 位，整数保持 32 位。
        }
        if (tok(a, LPARENT)) {
        // 一元层以左括号起头表示强转。
            int32_t x = constant(c, n->lastChild);
            // 最后一个孩子才是被转换的操作数。
            return dtype(n) ? (int32_t)(uint8_t)x : x;
            // 按目标类型决定是否截断。
        }
        if (named(a,"LVal")) fail(c,"postfix update in constant expression");
        // 后缀更新同样不能在编译期执行。
        if (tok(a, IDENFR))
        // 函数调用在此层首项为名字。
            fail(c, "function call in constant expression");
            // 常量求值期间不能真的调用运行时函数。
    }
    if (!a)
    // 兜底递归前确保存在子树。
        fail(c, "empty constant expression");
        // 缺少内容则停止。
    const AstNode *op = a->nextSibling;
    // 第二个孩子可能是二元符号。
    if (!op || !op->token)
    // 如果没有直接的运算符叶子。
        return constant(c, a);
        // 拆去单层包装继续求值。
    int32_t l=constant(c,a);
    // 先计算左操作数。
    if (tok(op,QUESTK)) return constant(c,l?op->nextSibling:n->lastChild);
    // 三目只计算被选择的分支。
    if (tok(op,AND) && !l) return 0;
    // 左边为假，逻辑与提前结束。
    if (tok(op,OR) && l) return 1;
    // 左边为真，逻辑或提前结束。
    int32_t r=constant(c,op->nextSibling);
    // 只有需要时才计算右边。
    // 左右子树各算一次，不产生 LLVM 指令。
    int32_t result = 0;
    // 暂存本次计算结果。
    switch (op->token->type) {
    // 按词法类别选择宿主 C 运算，另一条路径在 expression。
    case EQL: return l==r;
    // 相等。
    case NEQ: return l!=r;
    // 不等。
    case LSS: return l<r;
    // 小于。
    case LEQ: return l<=r;
    // 小于等于。
    case GRE: return l>r;
    // 大于。
    case GEQ: return l>=r;
    // 大于等于。
    case AND: case OR: return r!=0;
    // 已排除左侧短路，右侧决定结果。
    case SHLTK: return (int32_t)((uint32_t)l<<((uint32_t)r&31));
    // 先转无符号，左移按低 32 位截断。
    case USHRTK: return (int32_t)((uint32_t)l>>((uint32_t)r&31));
    // 逻辑右移高位补零。
    case SHRTK: {
    // 算术右移显式补符号，避免依赖宿主负数右移规则。
        uint32_t amount=(uint32_t)r&31;
        // 只保留低五位，范围是 0 到 31。
        return l<0?(int32_t)~(~(uint32_t)l>>amount):(int32_t)((uint32_t)l>>amount);
        // 负数先反相右移，再反相补一。
    }
    case BANDTK: return l&r;
    // 常量按位与。
    case BORTK: return l|r;
    // 常量按位或。
    case BXORTK: return l^r;
    // 常量按位异或。
    case MINTK: return l<r?l:r;
    // 较小的整数。
    case MAXTK: return l>r?l:r;
    // 较大的整数。
    case RANGETK: {
    // 闭区间求和，反向区间按空集处理。
        int64_t count=(int64_t)r-l+1;
        // 减法前先扩大类型。
        return l>r ? 0 : (int32_t)((((int64_t)l+r)*count)/2);
        // 两端均为 int32，先用宽整数完成计算再取低 32 位。
    }
    case POWTK: {
    // 平方求幂，每轮处理指数最低一位。
        uint32_t x=(uint32_t)l, y=1;
        // 无符号乘法保留低 32 位。
        if (r<0) return 0;
        // 本练习约定负指数为零。
        while (r) {
        // 指数为零时保留乘法单位元。
            if (r&1) y*=x;
            // 当前位为一时把因子乘进结果。
            x*=x;
            // 下一位使用平方后的底数。
            r/=2;
            // 丢弃处理完的低位。
        }
        return (int32_t)y;
        // 约定 0**0 也为 1。
    }
    case PLUS:
    // 加法分支。
        result = (int32_t)((uint32_t)l + (uint32_t)r);
        // 按无符号 32 位加法取得低位再解释为整数。
        break; 
        // 完成加法，跳到统一的宽度处理。
    case MINU:
    // 减法分支。
        result = (int32_t)((uint32_t)l - (uint32_t)r);
        // 先无符号相减，避免宿主有符号溢出。
        break;
        // 保留差值。
    case MULT:
    // 乘法分支。新增同级算法可以在附近另开 case。
        result = (int32_t)((uint32_t)l * (uint32_t)r);
        // 计算乘积低 32 位。
        break;
        // 保留积。
    case DIV:
    // 除法分支。
        if (!r)
        // 先检查除数是否为零。
            fail(c, "constant division by zero");
            // 拒绝非法常量除法。
        result = (int32_t)((int64_t)l / r);
        // 先扩到 64 位再相除，避免最小整数除以负一在宿主溢出。
        break;
        // 保留商。
    case MOD:
    // 取余分支。
        if (!r)
        // 同样要检查零除。
            fail(c, "constant remainder by zero");
            // 拒绝对零取余。
        result = (int32_t)((int64_t)l % r);
        // 宽位求余后还原为 32 位。
        break;
        // 保留余数。
    default:
    // 未匹配到现有常量算法。
        fail(c, "unsupported constant operator");
        // 若新运算只有运行时通过，检查这里有没有漏 case。
    }
    return constantChar(c, n) ? (int32_t)(uint8_t)result : result;
    // 统一按结果类型收窄。常量路径返回宿主整数，不返回寄存器名。
}
/* 将 Value 转换到目标 ch，返回转换后的 Value。int 到 char 截断，char 到 int 零扩展。 */
static Value cast(Context *c, Value v, int ch) {
// 从这里往回看　Codegen.address、Codegen.call、Codegen.declaration、Codegen.expression 等 会用到这个函数。
    if (v.array)
    // 整段数组不能直接变成一个整数。
        fail(c, "array used as scalar");
        // 阻止把数组地址当标量改宽度。
    if (v.ch == ch)
    // 目标宽度已经一致时。
        return v;
        // 原样返回，省一条转换指令。
    const char *r = reg(c);
    // 为转换结果分配一个新名字。
    emit(c, "  %s = %s %s %s to %s\n", r, ch ? "trunc" : "zext", ty(v.ch), v.text, ty(ch));
    // 目标是 char 就截断，目标是 int 就零扩展。
    v.text = r;
    // 使用转换后的 SSA 名。
    v.ch = ch;
    // 更新类型位，下一条 store 才能选对宽度。
    return v;
    // 返回转换后的值。
}
/* 左值寻址。数组对象和数组参数的 GEP 层次不同，写入时不要提前 load。 */
/*
 * a[i] 的树是 IDENFR、[、Exp、]。b 指向 [，b->nextSibling 就是下标。
 * GEP 只求元素位置。局部数组先选整个对象再选元素，数组形参已有首元素指针。
 * 如果要读后再写，例如 a[f()] += 2，先保存一次 address 的结果，后面的 load 和 store 共用它。
 * 再次对同一左值调 expression 会再算一遍地址，可能让 f 多执行一次。
 */
static Value address(Context *c, const AstNode *n) {
// 联动检查　声明信息由 declaration 或 function 登记。p.ch 选宽度，p.array 判断整数组，p.text 是位置。改数组布局时核对 getelementptr 和 Mips.gep。
    Var *v = lookup(c, first(n)->lexeme);
    // 从 LVal 内首个标识符拿名字，再查 Var。到这里已经知道 v->ch，无需与字符串比较。
    Value p = {v->ch, 0, v->addr};
    // 预设结果为标量地址。p.ch 是元素类型，p.text 是写入位置。
    const AstNode *b = n->firstChild->nextSibling;
    // 越过变量名，看看有没有左方括号。
    if (tok(b, LBRACK)) {
    // 有下标就要算元素位置，不能直接往整个数组开头写。
        Value i = cast(c, expression(c, b->nextSibling), 0);
        // 只在这里求一次下标并转成 i32。a[f()] 做复合赋值要复用同一个地址。
        const char *r = reg(c);
        // 为计算出的元素指针分配名字。
        if (v->parameter)
        // 数组形参已经是元素指针，少一层聚合类型。
            emit(c, "  %s = getelementptr %s, %s* %s, i32 %s\n", r, ty(v->ch), ty(v->ch), v->addr,
                 i.text);
            // 给形参指针加下标，例如 int 数组按元素而非裸字节索引。
        else
        // 普通数组保留了完整数组类型，取元素前需要先跨过数组对象这一层。
            emit(c, "  %s = getelementptr [%zu x %s], [%zu x %s]* %s, i32 0, i32 %s\n", r, v->count,
                 ty(v->ch), v->count, ty(v->ch), v->addr, i.text);
            // 普通数组先用 0 进入数组对象，再用下标选择元素。两种路径都只求地址。
        p.text = r;
        // 用元素指针替换整个数组的基址。
    } else if (v->array) {
    // 没有下标却引用数组，整段数据按首地址传递。
        p.array = 1;
        // 标成数组，expression 会跳过普通标量 load。
        if (!v->parameter) {
        // 普通数组需要额外取首元素，数组形参已是指针。
            const char *r = reg(c);
            // 准备存放首元素地址。
            emit(c, "  %s = getelementptr [%zu x %s], [%zu x %s]* %s, i32 0, i32 0\n", r, v->count,
                 ty(v->ch), v->count, ty(v->ch), v->addr);
            // 两个零分别定位当前数组对象和第一个元素。
            p.text = r;
            // 保存可直接传参的指针。
        }
    }
    return p;
    // 返回地址。读值由 expression 再发 load，写入直接 store 到 p.text。
}
/* 按签名生成实参和返回类型，调用结果有副作用时不能重复求值。 */
/*
 * 先算各实参并保存 Value，最后一起输出 call。若边拼调用行边算嵌套实参，会把指令插到行中。
 * 无参整数输入形如 %v1 = call i32 @get_int()，它返回一个数。写变量需另发 store。
 * 调用无返回值的输出函数用 call void @put_int(i32 %v1)，不分配结果名。
 */
static Value call(Context *c, const AstNode *n) {
// 联动检查　签名、调用、函数入口三处要同意形参的顺序和宽度。若只改汇编传参位置，去看 Mips.arguments、inspectFunction 和 function。
    Function *f = findFunction(c, first(n)->lexeme);
    // 从函数名找到签名，返回类型和参数个数都在里面。
    const AstNode *p = child(n, "FuncRParams");
    // 取实参列表。无参数允许找不到。
    Value *args = alloc(c, (f->count ? f->count : 1) * sizeof(*args));
    // 保存每个已生成的实参，先求值再拼 call。
    size_t i = 0;
    // 从第一项形参开始配对。
    for (const AstNode *a = p ? p->firstChild : NULL; a; a = a->nextSibling)
    // 从左到右遍历列表。
        if (named(a, "Exp")) {
        // 只处理 Exp，跳过逗号。
            if (i >= f->count)
            // 防止访问签名之外的位置。
                fail(c, "too many arguments");
                // 实参数量过多，停止生成。
            args[i] = expression(c, a);
            // 为这个实参生成一次代码，函数副作用也只发生一次。
            if (!f->arrays[i])
            // 数组传地址，只有标量需要转换。
                args[i] = cast(c, args[i], f->types[i]);
                // 把数值转成形参要求的位宽。
            i++;
            // 换到下一项。
        }
    if (i != f->count)
    // 末尾仍未填满签名。
        fail(c, "missing arguments");
        // 实参数量不足。
    Value result = {f->result == 1, 0, f->result == 2 ? NULL : reg(c)};
    // 返回 void 时没有结果名，其他调用拿一个新寄存器名。
    if (result.text)
    // 如果本次调用返回一个值。
        emit(c, "  %s = ", result.text);
        // 先写出结果名和等号。
    else
    // 调用没有要保存的返回结果，省去等号左边的名字。
        emit(c, "  ");
        // 无结果调用只写缩进。
    emit(c, "call %s %s(", f->result == 2 ? "void" : ty(f->result), f->ir);
    // 写 call、返回类型和被调函数名字。
    for (i = 0; i < f->count; i++)
    // 按签名顺序组装实参。
        emit(c, "%s%s%s %s", i ? ", " : "", ty(f->types[i]), f->arrays[i] ? "*" : "", args[i].text);
        // 数组类型后加星号，每项使用前面保存的操作数。
    emit(c, ")\n");
    // 关闭括号并换行，完成一条调用。
    return result;
    // 交回表示调用结果的 Value。void 没有可供计算的 text。
}
/* 处理表达式的值。数组名可直接返回地址，标量要读内存。二元运算与 constant 成对维护。 */
/*
 * 跟踪 x = a[i] + 1。外层 statement 取 x 的地址，右侧交给 expression。
 *   1. 左操作数到达 LVal 时先求地址再 load。数字 1 直接用文本 "1"。
 *   2. add 把两个数合成新值，例如 %v6。return 的 Value.text 要指向 %v6。
 *   3. 回到 statement，它拿 %v6 写入 x。生成器里的 return 只把信息交还上一层 C 函数。
 * 源程序的 return 语句需要发出 LLVM ret 指令。这是两个不同动作。
 */
static Value readAt(Context *c, Value p) {
// 从已计算的地址读取，避免重算有副作用的下标。
    Value v={p.ch,0,reg(c)};
    // 返回标量，沿用地址的元素宽度。
    emit(c,"  %s = load %s, %s* %s\n",v.text,ty(p.ch),ty(p.ch),p.text);
    // 取值时才产生 load。
    return v;
    // 返回新的 SSA 名。
}
static void writeAt(Context *c, Value p, Value x) {
// 写入之前统一类型。
    x=cast(c,x,p.ch);
    // 必要时转为字符或整数。
    emit(c,"  store %s %s, %s* %s\n",ty(p.ch),x.text,ty(p.ch),p.text);
    // 写回先前计算的同一个位置。
}
static Value scratch(Context *c) {
// 分支汇合或循环携带值时申请一个局部整型槽。
    Value p={0,0,reg(c)};
    // 槽的名字也必须唯一。
    fprintf(c->allocations,"  %s = alloca i32\n",p.text);
    // 放在函数入口统一分配，不能在每轮运行时扩栈。
    return p;
    // 返回地址，配合 readAt 和 writeAt。
}
static Value binaryIR(Context *c, const char *op, Value x, Value y) {
// 同宽二元运算共用一条输出模板。
    Value r={x.ch,0,reg(c)};
    // 结果使用新编号。
    emit(c,"  %s = %s %s %s, %s\n",r.text,op,ty(x.ch),x.text,y.text);
    // 操作码由调用者明确指定。
    return r;
    // 后续运算直接引用它的文本。
}
static Value testIR(Context *c, const char *pred, Value x, Value y) {
// 将比较结果从一位扩展到整数 0 或 1。
    const char *b=reg(c), *z=reg(c);
    // 比较和扩展各需要一个编号。
    emit(c,"  %s = icmp %s %s %s, %s\n",b,pred,ty(x.ch),x.text,y.text);
    // 比较两个同宽值。
    emit(c,"  %s = zext i1 %s to i32\n",z,b);
    // 得到可参与普通算术的整数。
    return (Value){0,0,z};
    // 作为整数值交给调用者。
}
static void branchIR(Context *c,Value flag,const char *yes,const char *no) {
// 按已有值选择控制流出口。
    const char *b=reg(c);
    // 为真假判断单独命名。
    emit(c,"  %s = icmp ne %s %s, 0\n",b,ty(flag.ch),flag.text);
    // 非零代表真。
    emit(c,"  br i1 %s, label %%%s, label %%%s\n",b,yes,no);
    // 只进入一个后继。
    c->terminated=1;
    // 防止重复添加终结指令。
}
static Value rangeSum(Context *c,Value l,Value r) {
// 用端点配对求闭区间和，结果保留低 32 位。
    Value one=val(c,0,1);
    // 奇偶判断需要常量一。
    Value d=binaryIR(c,"sub",r,l);
    // 有效区间的右减左按无符号距离解释。
    Value half=binaryIR(c,"udiv",d,val(c,0,2));
    // 距离除二取下整，支持跨越正负边界。
    Value pairs=binaryIR(c,"sub",d,half);
    // 左右配对共 ceil(d/2) 对。
    Value ends=binaryIR(c,"add",l,r);
    // 每一对的和相同。
    Value sum=binaryIR(c,"mul",pairs,ends);
    // 先计算所有完整的对。
    Value even=binaryIR(c,"sub",one,binaryIR(c,"and",d,one));
    // 距离为偶数表示还有一个中点。
    Value mid=binaryIR(c,"add",l,half);
    // 计算中间那项。
    sum=binaryIR(c,"add",sum,binaryIR(c,"mul",even,mid));
    // 有中点时补上它，避免先乘后除溢出。
    return binaryIR(c,"mul",sum,testIR(c,"sle",l,r));
    // 起点大于终点时返回零。
}
static Value powerIR(Context *c,Value x,Value n) {
// 运行时快速幂，输入值只求过一次。
    Value base=scratch(c), exp=scratch(c), acc=scratch(c);
    // 三格分别存当前因子、剩余指数、累积结果。
    Value zero=val(c,0,0), one=val(c,0,1);
    // 准备两个循环常量。
    writeAt(c,base,x);
    // 第一轮因子是底数。
    writeAt(c,exp,n);
    // 指数从输入值开始。
    writeAt(c,acc,testIR(c,"sge",n,zero));
    // 非负指数初始化为 1，负指数直接得到 0。
    const char *test=label(c), *body=label(c), *odd=label(c), *step=label(c), *end=label(c);
    // 条件、循环体、奇数分支、更新和出口。
    jump(c,test);
    // 先检查指数。
    start(c,test);
    // 下面每次回到这里都重新读取指数。
    Value e=readAt(c,exp);
    // 当前指数在该轮保持不变。
    branchIR(c,testIR(c,"sgt",e,zero),body,end);
    // 正指数才继续算。
    start(c,body);
    // 查看当前最低位。
    Value b=readAt(c,base);
    // 本轮使用的因子。
    branchIR(c,binaryIR(c,"and",e,one),odd,step);
    // 最低位为 1 才需要累乘。
    start(c,odd);
    // 只在命中的路径读写累积结果。
    writeAt(c,acc,binaryIR(c,"mul",readAt(c,acc),b));
    // 把当前因子乘到答案里。
    jump(c,step);
    // 回到共同更新块。
    start(c,step);
    // 两条路径都要更新底数和指数。
    writeAt(c,base,binaryIR(c,"mul",b,b));
    // 下一个因子是当前因子的平方。
    writeAt(c,exp,binaryIR(c,"udiv",e,val(c,0,2)));
    // 去掉已经处理的指数位。
    jump(c,test);
    // 重新判断循环条件。
    start(c,end);
    // 循环出口。
    return readAt(c,acc);
    // 交回最终整数。
}
static Value chooseIR(Context *c,const AstNode *n) {
// 三目表达式只运行被选中的一臂。
    Value result=scratch(c);
    // 两条控制流都写同一结果槽。
    const char *yes=label(c), *no=label(c), *end=label(c);
    // 准备三个块。
    condition(c,n->firstChild,yes,no);
    // 复用逻辑短路，不提前求值两个候选。
    start(c,yes);
    // 进入真分支。
    writeAt(c,result,expression(c,n->firstChild->nextSibling->nextSibling));
    // 问号后第一个 Exp。
    jump(c,end);
    // 跳过假分支。
    start(c,no);
    // 进入假分支。
    writeAt(c,result,expression(c,n->lastChild));
    // 最右孩子是冒号后的 Exp。
    jump(c,end);
    // 两路正常汇合。
    start(c,end);
    // 控制流回到共同后继。
    return readAt(c,result);
    // 读出唯一执行的那一臂的值。
}
static Value matchIR(Context *c,const AstNode *n) {
// 多路表达式采用惰性匹配。
    const AstNode *p=child(n,"Exp");
    // 找到选择表达式。
    Value key=expression(c,p);
    // 选择值只算一次。
    Value out=scratch(c);
    // 命中值和默认值共用一格。
    const char *end=label(c);
    // 所有成功路径共用出口。
    while (tok(p->nextSibling,COMMA)) {
    // 交替读取键和值。
        p=p->nextSibling->nextSibling;
        // 移动到下一项。
        if (!tok(p->nextSibling,COMMA)) break;
        // 最后一个表达式是默认值。
        Value k=expression(c,p);
        // 只在之前的键都未命中时执行。
        p=p->nextSibling->nextSibling;
        // 本键对应的结果。
        const char *yes=label(c), *next=label(c);
        // 命中与下一次尝试分开。
        branchIR(c,testIR(c,"eq",key,k),yes,next);
        // 比较选择值与当前键。
        start(c,yes);
        // 只有命中才求本项的值。
        writeAt(c,out,expression(c,p));
        // 保存当前答案。
        jump(c,end);
        // 已经命中，跳过剩余项。
        start(c,next);
        // 未命中继续下一个键。
    }
    writeAt(c,out,expression(c,p));
    // 最终仍未命中才执行默认值。
    jump(c,end);
    // 汇合所有路径。
    start(c,end);
    // 开始读取最终结果。
    return readAt(c,out);
    // 作为普通表达式值返回。
}
static Value extremeIR(Context *c,Value x,Value y,int minimum) {
// minof、maxof、absval 与 clamp 共用。
    Value pick=testIR(c,minimum?"slt":"sgt",x,y);
    // 选左边时得到 1，否则得到 0。
    Value delta=binaryIR(c,"sub",x,y);
    // 有限宽度的差值。
    return binaryIR(c,"add",y,binaryIR(c,"mul",delta,pick));
    // 用 y 加上差值或零得到被选中的数。
}
static Value indexedIR(Context *c,Var *v,Value index) {
// 用已有的下标值定位实体数组元素。
    Value p={v->ch,0,reg(c)};
    // 返回元素地址，宽度继承数组元素。
    emit(c,"  %s = getelementptr [%zu x %s], [%zu x %s]* %s, i32 0, i32 %s\n",p.text,v->count,ty(v->ch),v->count,ty(v->ch),v->addr,index.text);
    // 与 address 的非形参路径相同。
    return p;
    // 需要值时再由 readAt 加载。
}
static Value sumIR(Context *c,Var *v) {
// 遍历当前数组内容，不展开成 N 份代码。
    Value i=scratch(c), total=scratch(c), zero=val(c,0,0);
    // 计数器和累加器分开。
    writeAt(c,i,zero);
    // 每次执行表达式都从零开始。
    writeAt(c,total,zero);
    // 清空上一次的和。
    const char *test=label(c), *body=label(c), *end=label(c);
    // 准备测试、累加和出口。
    jump(c,test);
    // 进入第一次判断。
    start(c,test);
    // 循环头。
    Value index=readAt(c,i);
    // 当前下标。
    branchIR(c,testIR(c,"slt",index,val(c,0,(int32_t)v->count)),body,end);
    // 按元素数判断边界。
    start(c,body);
    // 当前下标有效。
    Value item=cast(c,readAt(c,indexedIR(c,v,index)),0);
    // 字符先零扩展再累加。
    writeAt(c,total,binaryIR(c,"add",readAt(c,total),item));
    // 累加当前元素。
    writeAt(c,i,binaryIR(c,"add",index,val(c,0,1)));
    // 移动到下一元素。
    jump(c,test);
    // 重新判断。
    start(c,end);
    // 遍历结束。
    return readAt(c,total);
    // 返回整数和。
}
static Value expression(Context *c, const AstNode *n) {
// 联动检查　照已有分支先看孩子。单目别掉进逻辑非，二元别掉进比较。写回先求一次 address。新增指令再同步 Mips.translate、arithmetic，并检查 Optimize.fold。
    if (!n)
    // 缺少表达式树就无法取值。
        fail(c, "missing expression");
        // 停止并报告树结构错误。
    if (named(n, "Number")) {
    // 字面量无需访问内存。
        const Token *t = first(n);
        // 取词法器保存的数字和类别。
        return val(c, t->type == CHARCON, (int32_t)t->number);
        // 构造立即数，字符与整数用不同位宽。
    }
    if (named(n, "LVal")) {
    // 左值出现在读取位置时才进入这里。
        Value a = address(c, n);
        // 先算存储地址。若目标是写入，到这一步就够了。
        if (a.array)
        // 整个数组充当参数时要传指针。
            return a;
            // 直接返回地址，不读第一个元素。
        const char *r = reg(c);
        // 为读取结果申请名字。
        emit(c, "  %s = load %s, %s* %s\n", r, ty(a.ch), ty(a.ch), a.text);
        // 生成 load，a.text 现在仍是来源地址。
        a.text = r;
        // 同一个 Value 的 text 改成读到的值，此后不能把它当写入地址。
        return a;
        // 交给外层运算作为操作数。
    }
    const AstNode *a = n->firstChild;
    // 取第一个孩子，用来识别括号、函数名或左操作数。
    if (!a)
    // 传了纯叶子或空节点就会走这里。
        fail(c, "empty expression");
        // 如果见到 empty expression，检查是否把 IDENFR 当成了 LVal。
    if (named(n,"Exp") && tok(a->nextSibling,QUESTK)) return chooseIR(c,n);
    // 先分流三目，不能提前计算两臂。
    if (tok(a,LENTK) || tok(a,SUMTK)) {
    // 内建直接读取声明信息。
        Var *v=lookup(c,first(child(n,"LVal"))->lexeme);
        // 语义层保证是真数组。
        if (tok(a,LENTK)) return val(c,0,(int32_t)v->count);
        // 长度直接作为整数常量使用。
        return sumIR(c,v);
        // 求和需要读取运行时数据。
    }
    if (tok(a,ABSTK) || tok(a,CLAMPTK)) {
    // 同一套比较和选择也能构造新内建。
        const AstNode *p=child(n,"Exp");
        // 首项是待处理变量。
        Value x=expression(c,p);
        // 先执行它的所有副作用。
        if (tok(a,ABSTK)) return extremeIR(c,x,binaryIR(c,"sub",val(c,0,0),x),0);
        // 绝对值为 x 和负 x 中较大者。
        p=p->nextSibling->nextSibling;
        // 移动到下界。
        Value lo=expression(c,p);
        // 从左往右依次算完三个实参。
        Value hi=expression(c,p->nextSibling->nextSibling);
        // 最后求上界。
        return extremeIR(c,extremeIR(c,x,lo,0),hi,1);
        // 先提升到下界，再压到上界。
    }
    if (tok(a,MATCHTK)) return matchIR(c,n);
    // 按需生成候选键和值。
    if (named(n, "PrimaryExp"))
    // 普通分组或单值包装。
        return expression(c, tok(a, LPARENT) ? a->nextSibling : a);
        // 左括号后是内层 Exp，否则直接递归首孩子。
    /*
     * 下面的 a 是 n 的第一个孩子。f() 从 IDENFR 分流，(int)x 从 LPARENT 分流。
     * 普通 -x 的第二个孩子仍是 UnaryExp，求它的值后做 0-x。要改写内存的运算另取 LVal。
     * 若新运算没有在自己的分支返回，就可能落入下面的逻辑非或二元处理。
     */
    if (named(n, "UnaryExp")) {
    // 开始处理一元层。写回型运算要在普通求值前先拿 LVal。
        if (tok(a, IDENFR))
        // 直接名字叶子意味着函数调用。
            return call(c, n);
            // 交给 call 组织签名和实参。
        if (tok(a, LPARENT))
        // 一元层直接以左括号开头是强转。
            return cast(c, expression(c, n->lastChild), dtype(n));
            // 先算最后一个孩子的值，再转成目标宽度。
        /*
         * 后置。int i=4; int x=i++; 执行完 i=5，x=4。
         * a 就是 LVal，a->firstChild 只是名字。普通 i 有 PrimaryExp 包裹，走不到这个分支。
         * 下面 old、new 是两个 IR 名字，addr.text 是位置。三者不能互换。
         */
        if(named(a, "LVal")){
        // 第一个孩子直接是 LVal，命中后置 i++ 或 i--。
            const char *old = reg(c);
            // 预留旧值的 IR 名字，最后要把它交给外层。
            const char *new = reg(c);
            // 再取一个名字存增减结果，不能覆盖旧名字。
            /* 只寻址一次。对 a[i++]++，内层自增也只在这一步生成一次。 */
            Value addr = address(c, a);
            // 在此算一次左值位置，若有下标调用，也只执行一次。
            /* 读旧值。old 代表 4，此时 i 的内存尚未改变。 */
            emit(c, "  %s = load i32 , i32* %s\n", old, addr.text);
            // 从该地址读一个 i32 到 old。练习只支持 int 目标。
            /* 算新值。new 代表 5，自减时改用 sub，运算本身不会更新 i。 */
            emit(c, "  %s = %s i32 %s, 1\n", new, tok(a->nextSibling->firstChild,DECTK)?"sub":"add",old);
            // 用旧值加一或减一，得到新寄存器值，内存仍没改变。
            /* 写回 5。外层需要的旧值仍由 old 保存。 */
            emit(c, "  store i32 %s, i32* %s\n", new, addr.text);
            // 把新值写回原地址，单独一条 i++ 也得保留这一步。
            /* 告诉外层这次表达式值为 int 标量 old。即使单独写 i++;，上面的 store 仍会执行。 */
            return (Value){0, 0, old};
            // 后置表达式交给外层的是旧值，两个零表示 int 和非数组。
        } 
        if (named(a, "UnaryOp")) {
        // 普通前缀左边是 UnaryOp。增加 ++ 时别直接把目标读成值。
            /*
             * 前置。int i=4; int x=++i; 执行完 i=5，x=5。
             * 现在 a 是 UnaryOp，a->firstChild 是 BET 叶子，a->nextSibling 才是 LVal。
             * 同样把 5 写回 i，这次把 new 返回给 x。两段 i32 指令对应本题 int 限制。
             */
            if (tok(a->firstChild, BET) || tok(a->firstChild,DECTK)){
            // 运算符在前，检查它下面的叶子，区别于正负号和逻辑非。
                const char *old = reg(c);
                // 取一个新名字保存即将读到的旧值。
                const char *new = reg(c);
                // 再取一个名字表示增减后的值。
                Value addr = address(c, a->nextSibling);
                // 前置时目标是 UnaryOp 右边的 LVal。下标只在这里算一次。
                emit(c, "  %s = load i32 , i32* %s\n", old, addr.text);
                // 把原位置里的 int 读到 old。
                emit(c, "  %s = %s i32 %s, 1\n", new, tok(a->firstChild,DECTK)?"sub":"add",old);
                // 计算 new 等于 old 加一或减一，准备写回。
                emit(c, "  store i32 %s, i32* %s\n", new, addr.text);
                // 把 new 存回同一个目标，后续读取变量会看到它。
                return (Value){0, 0, new};
                // 前置表达式返回新值。若原来是 4，写回和外层拿到的都是 5。
            }
            Value v = expression(c, a->nextSibling);
            // 求符号右侧的操作数，得到旧值而非地址。
            TokenType op = first(a)->type;
            // 下钻一层读符号类型。
            if (op==INVTTK) return binaryIR(c,"xor",v,val(c,0,-1));
            // 和全一位模式异或等价于逐位取反。
            if (op == PLUS)
            // 一元正号不改变值。
                return v;
                // 原样返回，不产生新指令。
            const char *r = reg(c);
            // 为其他一元运算准备结果名。
            if (op == MINU) {
            // 一元负号分支。
                emit(c, "  %s = sub %s 0, %s\n", r, ty(v.ch), v.text);
                // LLVM 用同位宽的零减操作数。
                v.text = r;
                // 把本层结果改为差值。
                return v;
                // 保留原来的宽度返回。
            }
            emit(c, "  %s = icmp eq %s %s, 0\n", r, ty(v.ch), v.text);
            // 剩余路径按逻辑非处理。新增前缀必须在此之前单独分流。
            const char *z = reg(c);
            // 为布尔扩展申请结果名。
            emit(c, "  %s = zext i1 %s to i32\n", z, r);
            // 比较得到 i1，扩展成可作普通整数的 0 或 1。
            Value out = {0, 0, z};
            // 包装为 int 标量。
            return out;
            // 返回逻辑非的数值。
        }
    }
    /*
     * 没有运算符时递归到唯一孩子。典型二元节点有三个孩子，依次是 a、op、op->nextSibling。
     * 一元分支应该在到这里前返回，不能给它硬找一个右操作数。
     */
    const AstNode *op = a->nextSibling;
    // 看第二个孩子能否提供二元操作码。
    if (!op || !op->token)
    // 没有运算符或它不是词法叶子。
        return expression(c, a);
        // 剥掉单孩子包装。新增特殊树形应在这句之前处理。
    TokenType k = op->token->type;
    // 取枚举供后面选择指令。
    /* 当逻辑表达式需要一个值时，先短路分流，再用两条常量边合成布尔值。 */
    if (k == AND || k == OR) {
    // 逻辑与和逻辑或有短路语义，不可先求两个值。
        const char *yes = label(c), *no = label(c), *end = label(c);
        // 为真、假、汇合分别创建标签。
        condition(c, n, yes, no);
        // 按条件分支，只有必要时才计算右侧。
        start(c, yes);
        // 进入真路径。
        jump(c, end);
        // 真路径走向汇合。
        start(c, no);
        // 进入假路径。
        jump(c, end);
        // 假路径也走向汇合。
        start(c, end);
        // 在同一个块承接两种来源。
        const char *r = reg(c);
        // 申请合流后的结果名。
        emit(c, "  %s = phi i32 [ 1, %%%s ], [ 0, %%%s ]\n", r, yes, no);
        // 从真块来取 1，从假块来取 0，标签必须是真正的前驱。
        Value v = {0, 0, r};
        // 把结果当 int 标量。
        return v;
        // 作为表达式值返回。
    }
    /*
     * 左、右各求一次，后面复用 l.text 和 r.text。新增普通二元运算在 switch(k) 选指令。
     * 要用多条指令时，每个中间结果各取一个 reg，最后返回新 Value，避免掉进比较分支。
     * 例 [l,r] 求和，项数 r-l+1，首尾和 l+r。先确认空区间、负数、溢出和除以二的规则。
     */
    Value l = expression(c, a);
    // 左操作数只算一次，然后才进入右子树。
    Value r = expression(c, op->nextSibling);
    // 普通二元运算两边各生成一次。若规定严格求值次序可拆成两句。
    if (k==SHLTK || k==SHRTK || k==USHRTK) {
    // 三个运算共用低五位移位量。
        Value amount=binaryIR(c,"and",r,val(c,0,31));
        // 先限制范围，保证 LLVM 移位量小于 32。
        return binaryIR(c,k==SHLTK?"shl":k==SHRTK?"ashr":"lshr",l,amount);
        // 左移、算术右移和逻辑右移各用原生 IR。
    }
    if (k==RANGETK) return rangeSum(c,l,r);
    // 配对公式复用已有 IR。
    if (k==POWTK) return powerIR(c,l,r);
    // 运行时快速幂。
    if (k==BANDTK || k==BORTK || k==BXORTK) return binaryIR(c,k==BANDTK?"and":k==BORTK?"or":"xor",l,r);
    // 三条按位操作都要求两边求值。
    if (k==MINTK || k==MAXTK) return extremeIR(c,l,r,k==MINTK);
    // 取最值时两边都只执行一次。
    r = cast(c, r, l.ch);
    // 把右侧转成左侧宽度。
    const char *out = reg(c);
    // 给这一次运算留一个唯一结果名。
    const char *inst = NULL;
    // 暂时没选算术指令。
    switch (k) {
    // 按 Token 选 LLVM 名，生成新名字还要确认后端能读。
    case PLUS:
    // 加号。
        inst = "add";
        // 选 add。
        break;
        // 结束选择。
    case MINU:
    // 减号。
        inst = "sub";
        // 选 sub。
        break;
        // 结束选择。
    case MULT:
    // 乘号。加 bitxor 可参照这个分支。
        inst = "mul";
        // 选 mul。
        break;
        // 结束选择。
    case DIV:
    // 除号。
        inst = l.ch ? "udiv" : "sdiv";
        // 字符走无符号除法，整数走有符号除法。
        break;
        // 结束选择。
    case MOD:
    // 取余。
        inst = l.ch ? "urem" : "srem";
        // 按同样的符号规则选余数指令。
        break;
        // 结束选择。
    default:
    // 没有找到算术指令。
        break;
        // 进入下面的比较路径。漏掉新算术操作可能静默生成比较。
    }
    if (inst) {
    // 匹配到普通算术指令就走统一模板。
        emit(c, "  %s = %s %s %s, %s\n", out, inst, ty(l.ch), l.text, r.text);
        // 写出结果名、操作码、类型、左右值。例如 %v3 = add i32 %v1, 2。
        l.text = out;
        // 复用左操作数的类型，文本换成结果名。
        return l;
        // 立刻返回，不能再走下面的比较分支。
    }
    const char *pred = k == EQL   ? "eq"
                       : k == NEQ ? "ne"
                       : k == LSS ? (l.ch ? "ult" : "slt")
                       : k == LEQ ? (l.ch ? "ule" : "sle")
                       : k == GRE ? (l.ch ? "ugt" : "sgt")
                                  : (l.ch ? "uge" : "sge");
    // 选择比较谓词。字符大小用无符号，整数用有符号，最后默认大于等于。
    emit(c, "  %s = icmp %s %s %s, %s\n", out, pred, ty(l.ch), l.text, r.text);
    // 比较结果为一位真假值。
    const char *z = reg(c);
    // 准备容纳扩展后的整数。
    emit(c, "  %s = zext i1 %s to i32\n", z, out);
    // 把 i1 零扩展成 i32。
    Value v = {0, 0, z};
    // 包装为 int 标量。
    return v;
    // 交给外层表达式。
}
/* 传条件节点、真标签、假标签。生成控制流，无数值返回，短路靠右侧代码所在的块实现。 */
static void condition(Context *c, const AstNode *n, const char *yes, const char *no) {
// 联动检查　语义两边都查，运行时看左侧决定是否走右边。需要数值时再看 expression 怎样汇合。若赋值右侧也允许逻辑式，核对 parseExp 入口和结果类型。
    const AstNode *a = n ? n->firstChild : NULL;
    // 条件节点的首孩子可能是包装层或左操作数。
    const AstNode *op = a ? a->nextSibling : NULL;
    // 第二个孩子可能是逻辑运算符。
    if (named(n, "Cond") || (named(n,"Exp") && !op) || (named(n, "LOrExp") && !op) || (named(n, "LAndExp") && !op)) {
    // 剥去 Cond 或单项逻辑层。
        condition(c, a, yes, no);
        // 真假目标保持不变，继续向下判断。
        return;
        // 避免再计算一次。
    }
    if (tok(op, AND) || tok(op, OR)) {
    // 只有真正的逻辑与或才走短路路径。
        const char *next = label(c);
        // 给有必要执行的右侧留一个块。
        condition(c, a, tok(op, AND) ? next : yes, tok(op, AND) ? no : next);
        // 与的左边为假直接去 no，或的左边为真直接去 yes，剩余情况才去 next。
        start(c, next);
        // 从 next 开始写右操作数的代码。
        condition(c, op->nextSibling, yes, no);
        // 右侧决定最终真假，沿用外层出口。
        return;
        // 本层已经生成跳转，不再发普通比较。
    }
    Value v = expression(c, n);
    // 其他条件先算出标量。
    const char *r = reg(c);
    // 给比较结果一个名字。
    emit(c, "  %s = icmp ne %s %s, 0\n", r, ty(v.ch), v.text);
    // 和零比较，非零为真。
    emit(c, "  br i1 %s, label %%%s, label %%%s\n", r, yes, no);
    // 按一位判断结果跳入 yes 或 no。
    c->terminated = 1;
    // 本块已有终结指令，后续必须先开新块。
}
/* 给文字和字节长度，生成字符串常量及输出调用。长度为零直接返回。 */
static void stringOutput(Context *c, const char *s, size_t len) {
// 从这里往回看　Codegen.print 会用到这个函数。
    if (!len)
    // 空片段无需额外的字符串对象。
        return;
        // 直接返回。
    const char *name = str(c, "@.str%u", ++c->serial);
    // 每段普通文本有一个新的全局名字。
    fprintf(c->globals, "%s = private unnamed_addr constant [%zu x i8] c\"", name, len + 1);
    // 声明只读字节数组，长度含末尾零。
    for (size_t i = 0; i < len; i++)
    // 遍历真实字节。
        fprintf(c->globals, "\\%02X", (unsigned char)s[i]);
        // 以十六进制转义写入，避免引号和换行破坏 IR。
    fprintf(c->globals, "\\00\"\n");
    // 写字符串结束零并闭合定义。
    const char *r = reg(c);
    // 为首字节地址申请名字。
    emit(c, "  %s = getelementptr [%zu x i8], [%zu x i8]* %s, i32 0, i32 0\n", r, len + 1, len + 1,
         name);
    // 从全局数组取第一个字符的地址，作为 i8 指针传参。
    emit(c, "  call void @put_string(i8* %s)\n", r);
    // 输出刚准备好的字符串。输入语句不调用 put_string。
}
/* 扫描格式串并消费对应实参。新增格式还要同步 Semantic 的占位符检查。 */
/*
 * 先收集参数再输出。k 第一次用于存放各实参的计算结果，归零后逐个取出。
 * 遇占位符先输出积累的普通文字，再用对应的 put 函数，最后还有一段尾部文字。
 * 若题面要求流式输出且表达式里也有输出，先确认执行顺序，不能直接照搬一次求完全部参数。
 */
static void print(Context *c, const AstNode *n) {
// 联动检查　新格式需要同步两处语义 strchr 和一处生成 strchr，再改期望类型和输出分支。借它写 cin 时保留语句入口，改查 LVal，按目标逐个读写。
    const Token *t = NULL;
    // 准备记录唯一的格式串叶子。输入语句不需要这个变量。
    size_t count = 0;
    // 先统计实际表达式个数，以便分配暂存区。
    for (const AstNode *p = n->firstChild; p; p = p->nextSibling) {
    // 只看 Stmt 的直接孩子，依次经过关键字、括号、格式串、逗号和各个 Exp。
        if (tok(p, STRCON))
        // 用 tok 匹配字符串叶子。LVal 是文法节点，要用 named。
            t = p->token;
            // 保存 Token 指针，后面通过 lexeme 读原始格式。
        if (named(p, "Exp"))
        // 一个 Exp 对应一个输出参数，嵌套运算不单独计数。
            count++;
            // 只增加数量，这一遍还没有输出任何内容。
    }
    Value *args = alloc(c, (count ? count : 1) * sizeof(*args));
    // 按个数暂存参数，零个也给一格以避免空分配。
    size_t k = 0;
    // 从第零格开始填写。
    for (const AstNode *p = n->firstChild; p; p = p->nextSibling)
    // 再次从第一个孩子向右遍历，保留源码顺序。
        if (named(p, "Exp"))
        // 只选待求值的表达式。
            args[k++] = expression(c, p);
            // 每个参数先求值一次再缓存。cin 的目标改用 address，不能照搬 expression。
    if (!t)
    // 检查有没有找到格式串。
        return;
        // 缺少格式串就不再输出。
    /* Decode escapes while keeping escaped '%' distinct from format markers. */
    char *literal = alloc(c, t->valueLength + 1);
    // 分配普通文本缓冲，用来暂存两个占位符之间的字符。
    size_t used = 0;
    // 还没攒下任何普通字节。
    k = 0;
    // 把编号归零。这次 k 表示下一个待输出的参数。
    for (size_t i = 1; i + 1 < t->lexemeLength; i++) {
    // 跳过开头和结尾双引号，逐位读原始拼写。
        unsigned char x = (unsigned char)t->lexeme[i];
        // 取出一个字节，避免有符号 char 扩展。
        if (x == '\\' && i + 2 < t->lexemeLength) {
        // 先处理反斜杠，防止下一位被误认作格式符。
            x = (unsigned char)t->lexeme[++i];
            // 跳到反斜杠后的字母，两个源码字符只消费一次。
            switch (x) {
            // 按转义类型选择实际输出字节。新增转义还要看 Lexer.decodeEscape。
            case 'n':
            // 读到字母 n。
                x = '\n';
                // 转换为换行字节。
                break;
                // 结束本次解码。
            case 't':
            // 读到字母 t。
                x = '\t';
                // 转换为水平制表符。
                break;
                // 结束本次解码。
            case 'r':
            // 读到字母 r。
                x = '\r';
                // 转换为回车。
                break;
                // 结束本次解码。
            case '0':
            // 读到字符零。
                x = 0;
                // 转换为数值零，字符串服务可能在这里停止。
                break;
                // 结束本次解码。
            case 'a':
            // 读到字母 a。
                x = '\a';
                // 转换为响铃符。
                break;
                // 结束本次解码。
            case 'b':
            // 读到字母 b。
                x = '\b';
                // 转换为退格。
                break;
                // 结束本次解码。
            case 'v':
            // 读到字母 v。
                x = '\v';
                // 转换为垂直制表符。
                break;
                // 结束本次解码。
            case 'f':
            // 读到字母 f。
                x = '\f';
                // 转换为换页符。
                break;
                // 结束本次解码。
            default:
            // 其余转义保留第二个字符本身。
                break;
                // 结束这次选择。
            }
            literal[used++] = (char)x;
            // 把解码后的一个字节放到缓冲尾部。
            continue;
            // 跳过下面的格式判断，继续读下一个字符。
        }
        if (x == '%' && i + 2 < t->lexemeLength && strchr("dcsb", t->lexeme[i + 1])) {
        // 检查是否命中 %d、%c、%s、%b。新格式还要同步 analyzePrintf 的两遍扫描。
            stringOutput(c, literal, used);
            // 先打印格式符之前攒下的普通内容，保证顺序正确。
            used = 0;
            // 已经输出的片段清空计数，缓冲可以复用。
            char spec = t->lexeme[++i];
            // 吃掉格式字母，决定调用哪个输出服务。
            if (k >= count)
            // 下一个参数不能越过缓存末尾。
                fail(c, "format argument missing");
                // 缺少实参时停止生成，语义层本应先报 l。
            Value v = args[k++];
            // 取出已算好的第 k 项，随后推进一个位置。不能第二次调用 expression。
            if (spec=='b') v=testIR(c,"ne",v,val(c,0,0));
            // 扩展 %b 先规范化为 0 或 1，再沿用整数输出。
            if (spec == 's')
            // %s 需要的是字符数组首地址。
                emit(c, "  call void @put_string(i8* %s)\n", v.text);
                // 把 i8 指针交给字符串输出，不对它做标量转换。
            else {
            // 数字和字符走标量输出，参数宽度由具体占位符决定。
                v = cast(c, v, spec == 'c');
                // %c 需要 i8，%d 需要 i32，必要时调整宽度。
                emit(c, "  call void @put_%s(%s %s)\n", spec == 'c' ? "char" : "int", ty(v.ch),
                     v.text);
                // 拼出 put_char 或 put_int。输出返回 void，输入应改为有结果名的 call，再 store。
            }
        } else
        // 没命中格式占位符时，当前字符仍属于普通文本。
            literal[used++] = (char)x;
            // 普通字节先缓存，避免每个字节都发一次系统调用。
    }
    stringOutput(c, literal, used);
    // 最后一个占位符之后可能还有换行或文字，结束前要再输出一遍。
}
/* 传声明和全局标记。登记 Var、分配空间、处理初始值。数组长度检查在此处。 */
static size_t initializerCount(const AstNode *init) {
// 计算显式初值个数，不数运算符或分隔符。
    size_t count=0;
    // 空列表的长度是零。
    for (const AstNode *p=init->firstChild;p;p=p->nextSibling) {
    // 只遍历当前初值的直接孩子。
        if (tok(p,STRCON)) return p->token->valueLength+1;
        // 本练习对字符串计解码字节数和一个终止零。
        if (named(p,"Exp") || named(p,"ConstExp")) count++;
        // 每个表达式算一项，内部再多节点也只加一次。
    }
    return count;
    // 与已求值的数组长度比较。
}
static void declaration(Context *c, const AstNode *n, int global) {
// 联动检查　区分全局、static 和每次进入都要执行的局部初始化。数组长度或初值规则连同 registerVarDef、analyzeInitializer 和 address 一起核对。
    int ch = dtype(n), isconst = named(n, "ConstDecl"),
        persistent = global || tok(n->firstChild, STATICTK);
    // 读取基本类型、常量属性和存储期。全局变量与局部 static 都放到全局数据区。
    for (const AstNode *d = n->firstChild; d; d = d->nextSibling) {
    // 一条声明可以定义多个名字，每个名字各分配空间。
        if (!named(d, "VarDef") && !named(d, "ConstDef"))
        // 跳过 BType、分隔符等非定义节点。
            continue;
            // 下一项才可能是具体定义。
        Var *v = alloc(c, sizeof(*v));
        // 为这个声明新建 Var。
        v->name = first(d)->lexeme;
        // 取变量名字。
        v->ch = ch;
        // 保存元素位宽标志。
        v->constant = isconst;
        // 记下能否在常量表达式里取值。
        v->count = 1;
        // 普通标量按一个元素计数。
        const AstNode *b = d->firstChild->nextSibling;
        // 查看名字后面的直接兄弟。
        v->array = tok(b, LBRACK);
        // 左方括号表示要分配数组。
        if (v->array) {
        // 只有数组才需要读取长度。
            int32_t size = constant(c, b->nextSibling);
            // 从左括号后取 ConstExp，在编译期算出实际大小。
            if (size <= 0)
            // 数组长度必须为正。
                fail(c, "array length must be positive");
                // 长度非法时停止生成。
            v->count = (size_t)size;
            // 保存通过检查的元素个数。
        }
        const AstNode *init = child(d, isconst ? "ConstInitVal" : "InitVal");
        // 按声明种类分别寻找常量初值或普通初值。
        if (v->array && init && c->strictInit && initializerCount(init)!=v->count)
            addError(c->diagnostics,first(d)->line,'o');
            // 严格模式按声明名所在行报 o，无显式初值不查数量。
        v->values = alloc(c, v->count * sizeof(*v->values));
        // 为所有元素预留清零的初值表。
        /* Evaluate before insertion, so an outer homonym remains visible in dimensions. */
        if (persistent || isconst) {
        // 全局、静态对象和常量需要提前知道初值。
            size_t i = 0;
            // 指向下一个待填元素。
            for (const AstNode *a = init ? init->firstChild : NULL; a; a = a->nextSibling) {
            // 按初值写入顺序遍历，没有初值就保持零。
                if (tok(a, STRCON)) {
                // 字符串初始化整段字符数组。
                    if (!v->array || !ch)
                    // 检查目标确实是字符数组。
                        fail(c, "invalid string initializer");
                        // 不匹配时停止生成。
                    size_t size = a->token->valueLength + 1;
                    // 字符串解码后的长度再加一个结束零。
                    if (size > v->count)
                    // 检测是否超过声明容量。
                        size = v->count;
                        // 本实现只复制能装下的部分。若题目要求报错要在语义层处理。
                    for (size_t j = 0; j < size; j++)
                    // 逐字节复制。
                        v->values[j] =
                            j < a->token->valueLength ? (unsigned char)a->token->value[j] : 0;
                        // 有内容就保存字符值，尾部还有空间时补零。
                } else if (named(a, "Exp") || named(a, "ConstExp")) {
                // 普通列表每个初值对应一个元素。
                    if (i>=v->count && c->strictInit) break;
                    // 已经记录数量错误，禁止继续处理越界项。
                    if (i >= v->count)
                    // 写入前检查容量，包含恰好填满后一项越界的情况。
                        fail(c, "too many initializers");
                        // 这里是生成失败。题目指定错误码时改 analyzeInitializer 或 registerVarDef。
                    int32_t x = constant(c, a);
                    // 在编译期计算这一项。
                    v->values[i++] = ch ? (int32_t)(uint8_t)x : x;
                    // 字符只保留八位，然后前进到下一项。
                }
            }
        }
        v->addr = persistent ? str(c, "@g%u", ++c->serial) : reg(c);
        // 持久对象用全局名字，局部对象用临时地址名。
        v->next = c->env->vars;
        // 连接本层原有变量链。
        c->env->vars = v;
        // 把新定义放在最前面供 lookup 查找。
        if (persistent) {
        // 全局对象和 static 生成数据定义。
            fprintf(c->globals, "%s = internal %s ", v->addr, isconst ? "constant" : "global");
            // 根据只读属性输出 constant 或 global。
            if (v->array) {
            // 数组需要写聚合类型。
                int zero = 1;
                // 先假定全为零。
                for (size_t i = 0; i < v->count; i++)
                // 遍历初值表。
                    if (v->values[i] != 0)
                    // 只要发现非零项。
                        zero = 0;
                        // 就不能用统一的全零缩写。
                fprintf(c->globals, "[%zu x %s] ", v->count, ty(ch));
                // 输出数组长度和元素类型。
                if (zero)
                // 全零情况可以省去逐项枚举。
                    fprintf(c->globals, "zeroinitializer\n");
                    // 直接写 LLVM 的全零初值。
                else {
                // 存在非零元素，要逐项输出整个数组的初值。
                    fprintf(c->globals, "[");
                    // 开始显式数组列表。
                    for (size_t i = 0; i < v->count; i++)
                    // 依原下标顺序排列。
                        fprintf(c->globals, "%s%s %d", i ? ", " : "", ty(ch), (int)v->values[i]);
                        // 首项不加逗号，后续逐项补类型和值。
                    fprintf(c->globals, "]\n");
                    // 闭合数组初值。
                }
            } else
            // 普通标量只写一个初值，和上面的数组列表分开处理。
                fprintf(c->globals, "%s %d\n", ty(ch), (int)v->values[0]);
                // 标量只输出一项的类型和数值。
        } else {
        // 普通局部量的空间放到函数入口，初始化仍留在执行到声明的位置。
            if (v->array)
            // 局部数组要为整个对象保留空间。
                fprintf(c->allocations, "  %s = alloca [%zu x %s]\n", v->addr, v->count, ty(ch));
                // 把数组 alloca 放到函数入口缓冲区。
            else
            // 单个标量只按自身宽度申请空间。
                fprintf(c->allocations, "  %s = alloca %s\n", v->addr, ty(ch));
                // 局部标量只分配一个元素。
            if (tok(d->lastChild,CINTK)) {
            // 声明式输入只在自动局部对象分配完成后产生调用。
                Value in={ch,0,reg(c)};
                // 宽度取自当前声明的 BType。
                emit(c,"  %s = call %s @get_%s()\n",in.text,ty(ch),ch?"char":"int");
                // 与 cin 语句共享运行时函数。
                writeAt(c,(Value){ch,0,v->addr},in);
                // 直接使用刚分配的地址。
                continue;
                // 不再当作普通初值处理。
            }
            if (!init)
            // 没有初值的普通局部量只分配不写入。
                continue;
                // 转去处理下一个名字。
            if (v->array)
            // 有初值的局部数组先整体清零。
                emit(c, "  store [%zu x %s] zeroinitializer, [%zu x %s]* %s\n", v->count, ty(ch),
                     v->count, ty(ch), v->addr);
                // 用一次聚合写入保证后面没有给值的元素仍为零。
            size_t i = 0;
            // 记录当前填到了第几个位置。
            for (const AstNode *a = init->firstChild; a; a = a->nextSibling) {
            // 遍历初值节点的直接孩子。
                if (tok(a, STRCON)) {
                // 字符串单独展开。
                    for (size_t j = 0; j < a->token->valueLength && j < v->count; j++) {
                    // 取解码长度和声明容量中较小者作为上限。
                        const char *r = reg(c);
                        // 为当前字符的地址取新名字。
                        emit(c, "  %s = getelementptr [%zu x %s], [%zu x %s]* %s, i32 0, i32 %zu\n",
                             r, v->count, ty(ch), v->count, ty(ch), v->addr, j);
                        // 根据 j 算第 j 个字符的地址，前面的零进入数组对象。
                        emit(c, "  store i8 %u, i8* %s\n", (unsigned char)a->token->value[j], r);
                        // 把字节写到刚得到的 i8 指针里。
                    }
                } else if (named(a, "Exp") || named(a, "ConstExp")) {
                // 单个值或列表中的表达式都走这里。
                    if (i>=v->count && c->strictInit) break;
                    // 已经记录数量错误，禁止继续处理越界项。
                    if (i >= v->count)
                    // 写入前阻止下标越界。
                        fail(c, "too many initializers");
                        // 超过容量就停止生成。
                    Value x = cast(c, expression(c, a), ch);
                    // 局部初始化按运行时表达式求值，再调到声明宽度。
                    const char *addr = v->addr;
                    // 默认写入标量自身地址。
                    if (v->array) {
                    // 数组则要定位具体元素。
                        addr = reg(c);
                        // 为元素地址取新名字。
                        emit(c, "  %s = getelementptr [%zu x %s], [%zu x %s]* %s, i32 0, i32 %zu\n",
                             addr, v->count, ty(ch), v->count, ty(ch), v->addr, i);
                        // 用当前初值编号 i 计算写入地址，别把下标和初值本身弄反。
                    }
                    emit(c, "  store %s %s, %s* %s\n", ty(ch), x.text, ty(ch), addr);
                    // 将初值写入刚才选定的位置。初始化要留在原声明执行处。
                    i++;
                    // 下一项填入下一个位置。
                }
            }
        }
    }
}
/* 遍历声明、语句、嵌套块，进入或退出时维护变量环境。 */
static void walk(Context *c, const AstNode *n) {
// 从这里往回看　Codegen.function、Codegen.statement 会用到这个函数。
    if (!n || !n->name)
    // 词法叶子不单独生成语句。
        return;
        // 忽略空节点或分隔符。
    if (named(n, "VarDecl") || named(n, "ConstDecl")) {
    // 识别普通声明与常量声明。
        openBlock(c);
        // 确保有可以写指令的基本块。
        declaration(c, n, 0);
        // 第三个参数为零表示当前在函数内，static 仍由 declaration 判断。
        return;
        // 声明的孩子已处理，不再重复访问。
    }
    if (named(n, "Stmt")) {
    // 完整语句统一交给 statement。
        openBlock(c);
        // 上一个块若已终结，先为后续语句另开块。
        statement(c, n);
        // 生成这一整句的运行行为。
        return;
        // 避免重复发指令。
    }
    Env *save = c->env;
    // 暂存外层变量环境。
    if (named(n, "Block"))
    // 遇到语句块要建立局部层。
        push(c);
        // 让块内同名变量遮住外部变量。
    for (const AstNode *p = n->firstChild; p; p = p->nextSibling)
    // 按源码顺序遍历包装层。
        walk(c, p);
        // 递归处理声明或语句。
    c->env = save;
    // 退出块后还原外层，局部名字不再可见。
}
/* 语句生成总入口。新增输入、分支或循环时先确认 Parser 给出的孩子顺序。 */
/*
 * 按孩子序列选模板。a 是第一个直接孩子，所有括号、等号和分号也占孩子位置。
 *   x = f();     LVal、ASSIGN、Exp、SEMICN。左侧 address，右侧 expression，再 cast 和 store。
 *   f();         Exp、SEMICN。即使不用返回值也要生成调用，否则副作用丢失。
 *   输入语句     若按左值读整数，遍历孩子跳过关键字、运算符和分号，只处理 LVal。
 *   swap(x,y)    若题面要求交换，先各求一次地址并读出两个旧值，再交叉写回。试试同一个元素。
 * 新增分支处理完就 return。看着相同的 LVal 出现在 Stmt 和 UnaryExp 下，含义由父节点决定。
 */
/* 练习模板，假设目标 lv 是已检查过的 int 左值，c 是 Context 指针。
 *   Value p = address(c, lv);              // 得到地址。计算下标和读输入谁在前由题面决定
 *   const char *x = reg(c);               // 得到一个可用于等号左边的新名字
 *   emit(c, "  %s = call i32 @get_int()\n", x);
 *   emit(c, "  store i32 %s, i32* %s\n", x, p.text);
 * 若要求把整数写入 char，先把 (Value){0,0,x} 经 cast(c, 值, p.ch) 转换再写。
 * 若要求直接读字符，则核对 get_char 的 i8 返回类型。两种读取行为不同。
 */
static void statement(Context *c, const AstNode *n) {
// 联动检查　先看 parseStmt 实际挂的第一个孩子。写目标仿赋值，读多项仿 printf 遍历。跳转语句还要对照 loopDepth、switchDepth、brk、cont 和 terminated。
    const AstNode *a = n->firstChild;
    // 取语句首项用于分流。a 是孩子，n 才是整句。
    if (!a)
    // 空语句树没有可执行动作。
        return;
        // 直接结束。
    if (tok(a,CINTK)) {
    // 链式输入从左往右逐项处理。
        for (const AstNode *p=a;p;p=p->nextSibling) if (named(p,"LVal")) {
        // 只有直接的 LVal 是目标，下标里的名字不要再读一次。
            Value addr=address(c,p);
            // 查声明类型并计算地址，前一项已经写回，所以下标能用新值。
            Value in={addr.ch,0,reg(c)};
            // 用目标宽度和一个新的寄存器名记录返回值。
            emit(c,"  %s = call %s @get_%s()\n",in.text,ty(in.ch),in.ch?"char":"int");
            // char 调 get_char，int 调 get_int。
            writeAt(c,addr,in);
            // 立即写回，整个左值只求址一次。
        }
        return;
        // 整条输入语句已经生成。
    }
    if (tok(a,COUTTK)) {
    // 链式输出逐项求值并立即打印。
        for (const AstNode *p=a;p;p=p->nextSibling) {
        // 只走直接孩子，不进入嵌套的实参。
            if (tok(p,STRCON)) stringOutput(c,p->token->value,p->token->valueLength);
            // 字面量已经解码，百分号按普通字符输出。
            if (!named(p,"Exp")) continue;
            // 其他符号没有运行时动作。
            Value v=expression(c,p);
            // 读取变量值、计算表达式或取得数组首地址。
            if (v.array) emit(c,"  call void @put_string(i8* %s)\n",v.text);
            // 语义分析已限定整数组必须是字符数组。
            else emit(c,"  call void @put_%s(%s %s)\n",v.ch?"char":"int",ty(v.ch),v.text);
            // 按值的类型决定打印字符还是数字。
        }
        return;
        // 不额外输出空格或换行。
    }
    if (tok(a,SWAPTK)) {
    // swap 的两个左值可能有副作用。
        const AstNode *lv=child(n,"LVal");
        // 找到第一个操作数。
        Value x=address(c,lv);
        // 先固定左侧地址。
        Value y=address(c,lv->nextSibling->nextSibling);
        // 跳过逗号后固定右侧地址。
        Value oldX=readAt(c,x);
        // 保存左侧旧值。
        Value oldY=readAt(c,y);
        // 写入之前也要保存右侧旧值。
        writeAt(c,x,oldY);
        // 右值写到左边。
        writeAt(c,y,oldX);
        // 左值写到右边，地址相同也安全。
        return;
        // 交换完成。
    }
    if (named(a, "LVal")) {
    // 第一个孩子是 LVal 表示写目标在最前面。cin 要另找目标。
        Value addr = address(c, a);
        // 先算一次写入地址。若是 a[f()]，保存这份地址以免重复调用 f。
        if (!tok(a->nextSibling,ASSIGN)) {
        // 复合赋值走一次寻址、一次读取和一次存储。
            TokenType k=a->nextSibling->token->type;
            // 第二个孩子保存具体的运算符。
            Value before=readAt(c,addr);
            // 先读取旧值，再计算右侧。
            Value rhs=cast(c,expression(c,a->nextSibling->nextSibling),addr.ch);
            // 右边只算一次。
            const char *op=k==PLUSEQ?"add":k==MINUSEQ?"sub":k==MULEQ?"mul":k==XOREQ?"xor":
                           k==DIVEQ?(addr.ch?"udiv":"sdiv"):(addr.ch?"urem":"srem");
                           // 整数除余有符号，字符除余无符号。
            writeAt(c,addr,binaryIR(c,op,before,rhs));
            // 写回最初算出的地址，避免重复执行下标自增。
            return;
            // 不能继续掉入普通赋值。
        }
        Value x = cast(c, expression(c, a->nextSibling->nextSibling), addr.ch);
        // 跳过 LVal 和等号，求右值后转成目标类型。cin 用输入服务代替这一整段右值。
        emit(c, "  store %s %s, %s* %s\n", ty(x.ch), x.text, ty(addr.ch), addr.text);
        // 把 x.text 存入 addr.text。前者是数值，后者是位置，星号只放在地址类型上。
        return;
        // 赋值到此结束。复合赋值应在上面的普通路径之前区分运算符。
    }
    if (named(a, "Exp")) {
    // 以 Exp 开头的独立语句。
        (void)expression(c, a);
        // 保留函数调用、自增等副作用，丢弃最后的数值。
        return;
        // 已经生成，不再分流。
    }
    if (named(a, "Block")) {
    // 花括号块需要新的名字作用域。
        walk(c, a);
        // 交给 walk 负责进入和退出环境。
        return;
        // 一整个块只遍历一次。
    }
    if (tok(a, RETURNTK)) {
    // 返回语句分支。
        const AstNode *e = child(n, "Exp");
        // 找可选的返回值，return 后可以直接是分号。
        if (c->result == 2)
        // 返回类型编码 2 表示 void。
            emit(c, "  ret void\n");
            // 发无值返回指令。
        else {
        // 有返回值的函数要准备同宽的结果并发出 ret。
            Value v = e ? cast(c, expression(c, e), c->result) : val(c, c->result, 0);
            // 非空表达式先求值再转换，缺失时生成同类型零作兜底。
            emit(c, "  ret %s %s\n", ty(c->result), v.text);
            // 把类型和值一起发给 ret。
        }
        c->terminated = 1;
        // 当前块已终止，不能再向它补跳转。
        return;
        // 返回到编译器的外层遍历。
    }
    if (tok(a, PRINTFTK)) {
    // 用 tok 看首叶子的枚举。仿写 cin 就在同一级增加 CINTK 判断。
        print(c, n);
        // 传整句 n，这样 print 能遍历所有孩子。输入也要传整句。
        return;
        // 输出已经完成，不能继续走其他语句分支。
    }
    if (tok(a, BREAKTK)) {
    // 无条件离开循环或 switch。
        if (!c->brk)
        // 当前没有可用出口时不能生成合法跳转。
            fail(c, "break without target");
            // 没有外层目标，停止生成。
        jump(c, c->brk);
        // 跳到最近一层维护的 break 标签。
        return;
        // 当前语句结束。
    }
    if (tok(a, CONTINUETK)) {
    // 跳过本轮剩下的语句。
        if (!c->cont)
        // 必须存在循环提供的 continue 目的地。
            fail(c, "continue without target");
            // 没有循环时报告生成失败。
        jump(c, c->cont);
        // while 回条件，若改 for 要让它先走更新。
        return;
        // 结束本句。
    }
    /*
     * if 的两个 Stmt 名字相同。child 只找到第一个，所以这里用循环分别取 then 和 else。
     * 没有 else 时假分支也要到汇合点。若分支已经 ret，jump 会根据 terminated 跳过重复跳转。
     */
    if (tok(a, IFTK) || tok(a,ELIFTK) || tok(a,UNLESSTK)) {
    // 处理 if。新建 unless 可以复用两条路径并交换真假目标。
        const char *y = label(c), *no = label(c), *end = label(c);
        // 准备真分支、假分支和共同后继。
        int invert=tok(a,UNLESSTK);
        // unless 只对调两条出口，条件里的调用仍然只执行一次。
        condition(c, child(n, "Cond"), invert?no:y, invert?y:no);
        // 按条件跳转，保留短路规则。
        const AstNode *then = NULL, *otherwise = NULL;
        // 暂时还没找到两个分支的语句。
        for (const AstNode *p = a; p; p = p->nextSibling)
        // 从关键字开始按顺序找。
            if (named(p, "Stmt")) {
            // 只接收直接的 Stmt，不要误取嵌套 if 的分支。
                if (!then)
                // 还没有真分支时。
                    then = p;
                    // 第一棵 Stmt 就是 then。
                else
                // 已经遇到过一个 Stmt，这个是 else 的语句。
                    otherwise = p;
                    // 第二棵才是 else 的语句。
            }
        start(c, y);
        // 写真分支的标签。
        statement(c, then);
        // 递归生成真分支内容。
        jump(c, end);
        // 若分支没有自行返回则补到汇合块的跳转。
        start(c, no);
        // 开始假分支，没写 else 也有这个入口。
        if (otherwise)
        // 检查是否有对应的假分支。
            statement(c, otherwise);
            // 有才生成其语句。
        jump(c, end);
        // 未结束的假分支也汇合。
        start(c, end);
        // 后续代码从公共后继开始。
        return;
        // 条件语句生成完毕。
    }
    /* 嵌套循环进出时保存和恢复外层跳转目标，continue 回到条件判断。 */
    /*
     * while 的 test 每次都计算条件，包括最后失败的那一次。continue 回 test，break 去 end。
     * 换成 for 时先执行一次 init，再走 test → body → step → test。continue 必须去 step。
     * 换成 do ... while 时先去 body，再去 test。嵌套时记得恢复外层 brk 和 cont。
     */
    if (tok(a,TIMESTK) || tok(a,FOREACHTK)) {
    // 定次循环和数组遍历共用从 0 到上限的计数模板。
        const AstNode *lv=child(n,"LVal");
        // 有左值说明这是 foreach。
        Var *src=lv?lookup(c,first(lv->nextSibling->nextSibling)->lexeme):NULL;
        // 在进入循环前取得源数组。
        Value limit=src?val(c,0,(int32_t)src->count):expression(c,child(n,"Exp"));
        // times 的次数表达式只算一次。
        Value pos=scratch(c);
        // 匿名计数器不会与用户变量重名。
        writeAt(c,pos,val(c,0,0));
        // 从下标零开始。
        const char *oldbreak=c->brk, *oldcontinue=c->cont;
        // 保存外层目标。
        const char *test=label(c), *body=label(c), *step=label(c), *end=label(c);
        // 四块结构同 for。
        jump(c,test);
        // 先判断次数，非正时不执行。
        start(c,test);
        // 计数器每轮都要重读。
        Value i=readAt(c,pos);
        // 本轮索引。
        branchIR(c,testIR(c,"slt",i,limit),body,end);
        // 小于上限才继续。
        start(c,body);
        // 进入循环体。
        if (src) {
        // 数组遍历多了一次元素复制。
            Value item=readAt(c,indexedIR(c,src,i));
            // 按下标读取当前元素。
            Value target=address(c,lv);
            // 每轮单独计算接收位置。
            writeAt(c,target,item);
            // 修改接收变量不会自动写回源数组。
        }
        c->brk=end;
        // break 离开本循环。
        c->cont=step;
        // continue 也要增加下标。
        statement(c,child(n,"Stmt"));
        // 生成用户循环体。
        jump(c,step);
        // 正常路径进入更新。
        start(c,step);
        // 下标更新入口。
        writeAt(c,pos,binaryIR(c,"add",i,val(c,0,1)));
        // 将下标增加一。
        jump(c,test);
        // 判断是否还有下一轮。
        start(c,end);
        // 退出循环。
        c->brk=oldbreak;
        // 恢复外层 break。
        c->cont=oldcontinue;
        // 恢复外层 continue。
        return;
        // 这一类语句已经处理完。
    }
    if (tok(a,FORTK)) {
    // for 的入口只初始化一次，后续循环回到 test。
        Env *outer=c->env;
        // 记住循环外的名字绑定。
        const char *oldbreak=c->brk, *oldcontinue=c->cont;
        // 嵌套循环需要恢复两个目标。
        const char *test=label(c), *body=label(c), *step=label(c), *end=label(c);
        // 分别表示判断、主体、更新和出口。
        push(c);
        // 循环头声明在这个新环境里登记。
        walk(c,child(n,"ForInit"));
        // 生成声明或逗号分隔的各个初始化语句。
        jump(c,test);
        // 第一次判断条件。
        start(c,test);
        // 每一轮都从这里重新计算条件。
        const AstNode *cond=child(n,"Cond");
        // 空条件没有 Cond 孩子。
        if (cond) condition(c,cond,body,end);
        // 真进主体，假出循环。
        else jump(c,body);
        // 省略条件等价于恒真。
        start(c,body);
        // 开始本轮主体。
        c->brk=end;
        // break 跳过更新直接退出。
        c->cont=step;
        // continue 仍需跑更新段。
        statement(c,child(n,"Stmt"));
        // 直接的 Stmt 才是主体，头部语句在包装节点中。
        jump(c,step);
        // 正常落下也走更新。
        start(c,step);
        // 更新段入口。
        walk(c,child(n,"ForStep"));
        // 按源顺序执行所有更新项。
        jump(c,test);
        // 再次判断。
        start(c,end);
        // 退出本循环。
        c->brk=oldbreak;
        // 恢复外层退出位置。
        c->cont=oldcontinue;
        // 恢复外层更新位置。
        c->env=outer;
        // 循环变量在此失效。
        return;
        // 生成完成。
    }
    if (tok(a,DOTK) || tok(a,REPEATTK)) {
    // 两类后测循环都至少进入主体一次。
        const char *oldbreak=c->brk, *oldcontinue=c->cont;
        // 保存外层控制流。
        const char *body=label(c), *test=label(c), *end=label(c);
        // 主体、判断、退出三块。
        jump(c,body);
        // 首次不经过条件。
        start(c,body);
        // 生成循环体。
        c->brk=end;
        // 中断跳出口。
        c->cont=test;
        // 跳过剩余语句后仍要判断条件。
        statement(c,child(n,"Stmt"));
        // 支持普通语句或大括号块。
        jump(c,test);
        // 正常路径也要判断。
        start(c,test);
        // 只在这里生成条件。
        int until=tok(a,REPEATTK);
        // until 表示条件满足就停止。
        condition(c,child(n,"Cond"),until?end:body,until?body:end);
        // do while 在真边重复，repeat 在假边重复。
        start(c,end);
        // 后测循环的共同出口。
        c->brk=oldbreak;
        // 恢复外层中断目标。
        c->cont=oldcontinue;
        // 恢复外层继续目标。
        return;
        // 生成完成。
    }
    if (tok(a, WHILETK)) {
    // 以 while 为模板时，先明确第一轮是先判断还是先执行。
        const char *test = label(c), *body = label(c), *end = label(c), *oldbreak = c->brk,
                   *oldcontinue = c->cont;
        // 建立条件、循环体、退出三个标签，并保存外层两种跳转目标。
        jump(c, test);
        // 第一次先判断条件。do while 要先到 body。
        start(c, test);
        // 开始发条件块。
        condition(c, child(n, "Cond"), body, end);
        // 为真进入循环体，为假退出。for 省略条件时应直接跳 body。
        start(c, body);
        // 开始发循环体。
        c->brk = end;
        // 本层 break 指向循环结束。
        c->cont = test;
        // 本层 continue 回到条件。for 有更新语句时要改指向更新块。
        statement(c, child(n, "Stmt"));
        // 只生成一次循环体文本，运行时靠跳转重复。
        jump(c, test);
        // 正常走完也回到判断处。for 的正常路径也需要经过更新块。
        start(c, end);
        // 开始循环之后的基本块。
        c->brk = oldbreak;
        // 把 break 还给外层循环或 switch。
        c->cont = oldcontinue;
        // 把 continue 还给外层循环。
        return;
        // 结束循环生成。
    }
    /*
     * 选择表达式只求一次。没有 default 就把默认出口设为 end。
     * 无 break 时按源码顺序落入下一段。这里仅覆盖 brk，外层循环的 continue 目标仍有效。
     */
    if (tok(a, SWITCHTK)) {
    // 多路选择只计算一次判别值。
        Value v = expression(c, child(n, "Exp"));
        // 保存结果给 switch 指令。
        const char *end = label(c), *def = end, *old = c->brk;
        // 没有 default 时直接退出，同时备份外层 break。
        size_t count = 0;
        // 准备统计标签数。
        for (const AstNode *p = n->firstChild; p; p = p->nextSibling)
        // 遍历整句的直接孩子。
            if (named(p, "CaseStmt"))
            // 找普通分支和默认分支。
                count++;
                // 两类都需要一个落点。
        const AstNode **cases = alloc(c, (count ? count : 1) * sizeof(*cases));
        // 保存分支子树供后面按序写代码。
        const char **labels = alloc(c, (count ? count : 1) * sizeof(*labels));
        // 另存每个分支的跳转标签。
        size_t i = 0;
        // 从第一项开始。
        for (const AstNode *p = n->firstChild; p; p = p->nextSibling)
        // 再扫一次建立对应表。
            if (named(p, "CaseStmt")) {
            // 跳过关键字和表达式。
                cases[i] = p;
                // 保存第 i 个分支。
                labels[i] = label(c);
                // 给它分配独立标签。
                if (tok(p->firstChild, DEFAULTTK))
                // 看第一个词是否为 default。
                    def = labels[i];
                    // 找到默认入口就覆盖原来的结束标签。
                i++;
                // 推进分支计数。
            }
        emit(c, "  switch %s %s, label %%%s [\n", ty(v.ch), v.text, def);
        // 发判别值及默认目标，后续逐行补 case 表。
        for (i = 0; i < count; i++)
        // 遍历所有落点。
            if (tok(cases[i]->firstChild, CASETK)) {
            // 只有普通 case 需要显式的常量表项。
                int32_t k = constant(c, child(cases[i], "Number"));
                // 计算标签数值。允许常量表达式后要改此处取的节点名。
                emit(c, "    %s %d, label %%%s\n", ty(v.ch), (int)k, labels[i]);
                // 写常量值到块标签的映射。
            }
        emit(c, "  ]\n");
        // 结束跳转表。
        c->terminated = 1;
        // switch 已经决定控制流，当前块结束。
        c->brk = end;
        // 覆盖 break 目标，但仍保留外层循环的 continue。
        for (i = 0; i < count; i++) {
        // 按源码次序生成各分支。
            start(c, labels[i]);
            // 开始当前标签处的基本块。
            for (const AstNode *p = cases[i]->firstChild; p; p = p->nextSibling)
            // 扫描分支体的每个孩子。
                if (named(p, "Stmt")) {
                // 只对语句生成代码。
                    openBlock(c);
                    // 前一条已结束则另开块。
                    statement(c, p);
                    // 递归处理当前语句。
                }
            jump(c, i + 1 < count ? labels[i + 1] : end);
            // 没有 break 时自然落入下一分支，最后一项走出口。
        }
        start(c, end);
        // 打开共同出口。
        c->brk = old;
        // 恢复之前的 break 目标。
        return;
        // 结束整个选择语句。
    }
}
/* 输入函数名、返回编码、形参数，创建签名并留出各参数的类型和数组信息。 */
static Function *signature(Context *c, const char *name, int result, size_t count) {
// 联动检查　签名、调用、函数入口三处要同意形参的顺序和宽度。若只改汇编传参位置，去看 Mips.arguments、inspectFunction 和 function。
    Function *f = alloc(c, sizeof(*f));
    // 新建空签名。
    f->name = name;
    // 保存源函数名。
    f->result = result;
    // 保存返回类型编码。
    f->count = count;
    // 固定形参数量。
    f->types = alloc(c, (count ? count : 1) * sizeof(int));
    // 为各形参分配基本类型表。
    f->arrays = alloc(c, (count ? count : 1) * sizeof(int));
    // 另建数组形参标志表。
    f->next = c->funcs;
    // 把旧链表接在新签名之后。
    c->funcs = f;
    // 新签名挂到最前面。
    return f;
    // 返回给调用者继续填充。
}
/* 为一个定义写函数头、形参绑定、入口分配和正文。递归或参数出错时对照 call。 */
static void function(Context *c, const AstNode *n) {
// 联动检查　签名、调用、函数入口三处要同意形参的顺序和宽度。若只改汇编传参位置，去看 Mips.arguments、inspectFunction 和 function。
    const Token *name = named(n, "MainFuncDef") ? NULL : first(n->firstChild->nextSibling);
    // 普通函数跳过 FuncType 拿名字，主函数走固定名称。
    const char *text = name ? name->lexeme : "main";
    // 得到查签名时使用的源名称。
    Function *f = c->funcs;
    // 从签名链开头寻找。
    while (f && strcmp(f->name, text))
    // 名字不匹配时继续。
        f = f->next;
        // 移动到下一项。
    if (!f)
    // 查遍还不存在则前面没有正确收集。
        fail(c, "missing function definition");
        // 指出缺失函数定义。
    f->visible = 1;
    // 先设为可见，本函数才能递归调用自己。
    if (named(n,"FuncDecl")) return;
    // 遇到原型只开放对应签名，真正的 define 要等函数体出现。
    c->result = f->result;
    // 记录 ret 应使用的类型。
    c->brk = c->cont = NULL;
    // 新函数不能跳回上一个函数的循环。
    emit(c, "define %s %s(", f->result == 2 ? "void" : ty(f->result), f->ir);
    // 写 define、返回类型和 LLVM 函数名。
    for (size_t i = 0; i < f->count; i++)
    // 按形参顺序写表头。
        emit(c, "%s%s%s %%a%zu", i ? ", " : "", ty(f->types[i]), f->arrays[i] ? "*" : "", i);
        // 数组形参加星号，参数名依次为 %a0、%a1 等。
    emit(c, ") {\n");
    // 结束函数头并开启函数体。
    start(c, "entry");
    // 建立入口块。
    Env *saved = c->env;
    // 暂存全局变量环境。
    push(c);
    // 为本函数形参及外层局部变量建表。
    /* Reserve all local storage once per invocation, including loop locals. */
    c->body = tmpfile();
    // 暂存函数体的执行指令。
    if (!c->body) c->body = fopen("exam_body.tmp", "w+b");
    // 若机房限制系统临时文件，改用当前可写目录下独立的英文临时文件。
    c->allocations = tmpfile();
    // 另存 alloca，最终要排在函数体之前。
    if (!c->allocations) c->allocations = fopen("exam_allocations.tmp", "w+b");
    // 若机房限制系统临时文件，改用当前可写目录下独立的英文临时文件。
    if (!c->body || !c->allocations)
    // 两份临时文件都必须可写。
        fail(c, "cannot open function buffers");
        // 打开失败统一清理。
    const AstNode *p = child(n, "FuncFParams");
    // 取得语法树上的形参列表。
    size_t i = 0;
    // 按形参的位置与签名对照。
    for (const AstNode *q = p ? p->firstChild : NULL; q; q = q->nextSibling)
    // 遍历形参及分隔符。
        if (named(q, "FuncFParam")) {
        // 只创建真正的形参变量。
            Var *v = alloc(c, sizeof(*v));
            // 新建对应的 Var。
            v->ch = f->types[i];
            // 复制元素类型。
            v->array = f->arrays[i];
            // 复制数组属性。
            v->parameter = v->array;
            // 只有数组形参按传入的首地址处理。
            const Token *t = NULL;
            // 等待找到名字叶子。
            for (const AstNode *a = q->firstChild; a; a = a->nextSibling)
            // 逐项看当前形参的类型和名字。
                if (tok(a, IDENFR))
                // 标识符才是变量名。
                    t = a->token;
                    // 保存名字词法记录。
            if (!t)
            // 缺名就不能绑定参数。
                fail(c, "missing parameter name");
                // 停止并指出形参缺名字。
            v->name = t->lexeme;
            // 将原文作为当前环境的查找键。
            if (v->array)
            // 数组已经传入元素指针。
                v->addr = str(c, "%%a%zu", i);
                // 直接使用函数头里的 %aN，不额外分配整个数组。
            else {
            // 标量形参按值传递，函数内部需要自己的可写位置。
                v->addr = reg(c);
                // 标量需要一个可赋值的本地位置。
                fprintf(c->allocations, "  %s = alloca %s\n", v->addr, ty(v->ch));
                // 在入口给标量留空间。
                emit(c, "  store %s %%a%zu, %s* %s\n", ty(v->ch), i, ty(v->ch), v->addr);
                // 将传进来的初值写入本地变量。
            }
            v->next = c->env->vars;
            // 接上已有形参。
            c->env->vars = v;
            // 让函数体可以查到这个名字。
            i++;
            // 转入下一个形参。
        }
    const AstNode *body = child(n, "Block");
    // 获取实际的函数体。
    for (const AstNode *q = body ? body->firstChild : NULL; q; q = q->nextSibling)
    // 不重复创建同层作用域，直接处理块中各项。
        walk(c, q);
        // 递归生成每个块项。
    if (!c->terminated) {
    // 末块没有 ret 或 br 时补一个合法终结。
        if (f->result == 2)
        // 查看是否无返回值。
            emit(c, "  ret void\n");
            // 无返回值就直接返回。
        else
        // 非 void 函数的兜底返回还要写明类型和值。
            emit(c, "  ret %s 0\n", ty(f->result));
            // 其他情况补齐有类型的零返回。
    }
    if (!copyFile(c->allocations, c->functions) || !copyFile(c->body, c->functions))
    // 必须先复制 alloca 再复制正文，保证使用前已经分配。
        fail(c, "cannot write function");
        // 写入失败终止生成。
    fclose(c->allocations);
    // 释放入口分配缓冲。
    fclose(c->body);
    // 释放执行指令缓冲。
    c->allocations = c->body = NULL;
    // 清空旧流指针，以后 emit 改写函数总流。
    emit(c, "}\n\n");
    // 补齐函数右花括号。
    c->env = saved;
    // 还原外层符号环境。
}
/* 从语法树收集函数并创建 IR 名字。普通函数用 @fn_ 前缀，入口用 @main。 */
static void collect(Context *c, const AstNode *n) {
// 从这里往回看　Codegen.codegenWrite 会用到这个函数。
    if (named(n, "FuncDef") || named(n, "MainFuncDef")) {
    // 只对完整函数节点建立签名。
        const Token *t = first(child(n, "FuncType"));
        // 读取返回类型词。
        int result = t && t->type == VOIDTK ? 2 : t && t->type == CHARTK ? 1 : 0;
        // 编码约定为 void 对应 2、char 对应 1、int 对应 0。
        const Token *id = named(n, "MainFuncDef") ? NULL : first(n->firstChild->nextSibling);
        // 普通函数的名字在类型之后，主函数单独处理。
        const char *name = id ? id->lexeme : "main";
        // 使用源函数拼写或固定的 main。
        const AstNode *p = child(n, "FuncFParams");
        // 找可选的形参列表。
        size_t count = 0;
        // 准备统计参数个数。
        for (const AstNode *q = p ? p->firstChild : NULL; q; q = q->nextSibling)
        // 扫描形参孩子。
            if (named(q, "FuncFParam"))
            // 只计真正的参数节点。
                count++;
                // 增加一项。
        Function *f = signature(c, name, result, count);
        // 按个数创建签名表项。
        f->ir = id ? str(c, "@fn_%s", name) : "@main";
        // 普通函数加 fn_ 前缀，入口保留 @main。
        size_t i = 0;
        // 从第一个参数开始填表。
        for (const AstNode *q = p ? p->firstChild : NULL; q; q = q->nextSibling)
        // 按出现顺序二次扫描。
            if (named(q, "FuncFParam")) {
            // 跳过标点。
                f->types[i] = dtype(q);
                // 记录参数基本类型。
                for (const AstNode *a = q->firstChild; a; a = a->nextSibling)
                // 检查这个参数的直接孩子。
                    if (tok(a, LBRACK))
                    // 存在左方括号。
                        f->arrays[i] = 1;
                        // 把传参类型标成指针。
                i++;
                // 准备下一项。
            }
        return;
        // 收集签名时不去生成函数体。
    }
    for (const AstNode *p = n ? n->firstChild : NULL; p; p = p->nextSibling)
    // 其他结构继续向下找定义。
        collect(c, p);
        // 递归收集所有函数的头部。
}
/* 遍历顶层声明，遇到函数定义就跳过。静态局部变量由函数体中的 declaration 处理。 */
static void globals(Context *c, const AstNode *n) {
// 从这里往回看　Codegen.codegenWrite 会用到这个函数。
    if (named(n, "FuncDef") || named(n, "MainFuncDef"))
    // 全局扫描遇见函数定义就停。
        return;
        // 避免把函数里的局部变量提升为全局。
    if (named(n, "VarDecl") || named(n, "ConstDecl")) {
    // 识别文件级变量和常量。
        declaration(c, n, 1);
        // 第三个参数为真，要求生成持久存储。
        return;
        // 已处理整个声明，不能重复登记。
    }
    for (const AstNode *p = n ? n->firstChild : NULL; p; p = p->nextSibling)
    // 继续查找其他顶层节点。
        globals(c, p);
        // 逐棵子树寻找全局声明。
}
/* 遍历各个定义，逐一调用 function。不要把每个函数的参数或局部环境混在一起。 */
static void functions(Context *c, const AstNode *n) {
// 从这里往回看　Codegen.codegenWrite 会用到这个函数。
    if (named(n,"FuncDecl") || named(n, "FuncDef") || named(n, "MainFuncDef")) {
    // 匹配函数定义或入口函数。
        function(c, n);
        // 生成完整函数体。
        return;
        // 不再向函数体中搜索定义。
    }
    for (const AstNode *p = n ? n->firstChild : NULL; p; p = p->nextSibling)
    // 只在外层包装中递归。
        functions(c, p);
        // 寻找下一项函数定义。
}
/* 从源流开头复制到目标流。失败返回 0，用于拼接 alloca、正文、全局定义。 */
static int copyFile(FILE *from, FILE *to) {
// 从这里往回看　Codegen.codegenWrite、Codegen.function 会用到这个函数。
    if (ferror(from) || fflush(from) != 0 || fseek(from, 0, SEEK_SET) != 0)
    // 检查源流、刷出缓冲、回到开头。
        return 0;
        // 准备失败就终止复制。
    char buf[4096];
    // 以 4096 字节为一批。
    size_t n;
    // 记录实际读到的字节数。
    while ((n = fread(buf, 1, sizeof(buf), from)) != 0)
    // 只要还有内容就继续。
        if (fwrite(buf, 1, n, to) != n)
        // 最后一块可能不足整批，按实读数写。
            return 0;
            // 短写即失败。
    return !ferror(from);
    // 区分正常文件尾和读失败。
}
/* 从根节点生成完整 IR 模块，传入已打开的输出流。返回 1 表示成功。 */
int codegenWrite(const AstNode *root, FILE *out, Parser *diagnostics, int strictInit) {
// 联动检查　新增库名查 initRuntime、codegenWrite 的签名表和 declare、syscallId。能翻译成已有调用时复用旧名字，带输入输出的调用还要检查 pureCall。
    Context *c = calloc(1, sizeof(*c));
    // 为一份 IR 模块建清零上下文。
    if (!c)
    // 分配失败时无法启动。
        return 0;
        // 向 generateTarget 报失败。
    c->diagnostics=diagnostics;
    // 记录本次编译使用的诊断表。
    c->strictInit=strictInit;
    // 把数量检查策略带到每个声明。
    c->globals = tmpfile();
    // 建立全局数据缓冲。
    if (!c->globals) c->globals = fopen("exam_globals.tmp", "w+b");
    // 若机房限制系统临时文件，改用当前可写目录下独立的英文临时文件。
    c->functions = tmpfile();
    // 建立函数定义缓冲。
    if (!c->functions) c->functions = fopen("exam_functions.tmp", "w+b");
    // 若机房限制系统临时文件，改用当前可写目录下独立的英文临时文件。
    int ok = 0;
    // 先按失败处理，最终成功拼接才置真。
    if (!c->globals || !c->functions)
    // 任一缓冲打开失败。
        goto done;
        // 转到统一回收。
    if (setjmp(c->failure))
    // 捕获 fail 的长跳转。
        goto done;
        // 失败也要关临时流并释放内存。
    push(c);
    // 建立全局变量环境。
    /*
     * 加库函数要同时核对 Semantic.initRuntime、这里的签名和下面的 declare、Mips.syscallId。
     * ret 依次用 0、1、2 表示 int、char、void。counts 与 names 按同一序号对应。
     * 新语法能直接翻译成已有库函数时只需生成相应调用。不要凭空假定模拟器有新的系统调用。
     */
    const char *names[] = {"get_int", "get_char", "get_string",
                           "put_int", "put_char", "put_string"};
    // 按固定顺序列出输入和输出库名，新增名字时核对下面所有并行数组。
    int ret[] = {0, 1, 2, 2, 2, 2};
    // 每一项对应同位置库函数的返回类型。
    size_t counts[] = {0, 0, 2, 1, 1, 1};
    // 每项对应形参数量。
    for (size_t i = 0; i < 6; i++) {
    // 循环上限必须与库表长度一致。
        Function *f = signature(c, names[i], ret[i], counts[i]);
        // 为这个库函数建立签名。
        f->visible = 1;
        // 库函数从一开始就可见。
        f->ir = str(c, "@%s", names[i]);
        // 使用 @ 加源名作为 LLVM 名。
        if (i == 2) {
        // 第三个是 get_string。
            f->types[0] = 1;
            // 第一个参数的元素类型为字符。
            f->arrays[0] = 1;
            // 表示传字符数组的首地址。
        }
        if (i == 4)
        // 第五个是 put_char。
            f->types[0] = 1;
            // 要求一个 i8 形参。
        if (i == 5) {
        // 第六个是 put_string。
            f->types[0] = 1;
            // 元素为字符。
            f->arrays[0] = 1;
            // 整个参数按字符指针传。
        }
    }
    Function *readInt=signature(c,"getint",0,0);
    // 旧拼写也接受零个参数，返回 int。
    readInt->visible=1;
    // 用户函数尚未收集时已可见。
    readInt->ir="@get_int";
    // 复用原声明和后端服务。
    Function *readChar=signature(c,"getchar",1,0);
    // 对应的字符别名返回 i8。
    readChar->visible=1;
    // 允许在源程序直接调用。
    readChar->ir="@get_char";
    // 不需要加新 syscall。
    collect(c, root);
    // 先收集用户函数签名。
    globals(c, root);
    // 再建立全局数据。
    functions(c, root);
    // 最后生成函数体，此时变量和签名都已准备好。
    fputs("; LLVM 12 compatible typed-pointer IR\ndeclare i8 @get_char()\ndeclare i32 "
          "@get_int()\ndeclare void @get_string(i8*, i32)\ndeclare void @put_int(i32)\ndeclare "
          "void @put_char(i8)\ndeclare void @put_string(i8*)\n\n",
          out);
    // 在模块头统一写出库函数声明。修改返回宽度要同步调用处、语义签名与后端服务。
    ok = copyFile(c->globals, out) && fputs("\n", out) >= 0 && copyFile(c->functions, out);
    // 先复制全局数据，再写函数定义，任一环节失败都会影响返回值。
done:
// 成功和失败都从这里统一回收。
    if (c->body)
    // 检查正文缓冲是否仍打开。
        fclose(c->body);
        // 关闭未完成的函数体缓冲。
    if (c->allocations)
    // 检查入口分配缓冲是否仍打开。
        fclose(c->allocations);
        // 关闭入口分配缓冲。
    if (c->globals)
    // 若已创建全局流。
        fclose(c->globals);
        // 释放全局临时文件。
    if (c->functions)
    // 若已创建函数流。
        fclose(c->functions);
        // 释放函数临时文件。
    while (c->mem) {
    // 遍历本模块分配记录。
        Mem *m = c->mem;
        // 暂存链首。
        c->mem = m->next;
        // 释放前先让链首指向下一项。
        free(m->p);
        // 回收具体数据。
        free(m);
        // 回收链表节点。
    }
    free(c);
    // 最后释放上下文本身。
    return ok;
    // 向调用者报告是否写出了完整模块。
}
