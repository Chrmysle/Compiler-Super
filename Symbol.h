#ifndef COMPILER_SYMBOL_H
// 首次包含这个头文件时才进入下面的定义区。
#define COMPILER_SYMBOL_H
// 标记已经包含过本文件，下一次跳过重复定义。

#include <stddef.h>
// 引入长度类型 size_t 等标准定义。

typedef enum{
// 源语言的基础类型，区别于 TokenType。
    TYPE_INT,
    // 整数值，对应 LLVM i32。
    TYPE_CHAR,
    // 字符值，对应 LLVM i8。
    TYPE_VOID
    // 无返回值，只用于函数。
} BaseType;
// 是否数组由另一字段表示。

typedef struct {
// 每个形参都要保留两个检查维度。
    BaseType baseType;
    // 元素的基本类型。
    int isArray;
    // 区分 int 和 int 数组。
} ParamType;
// 调用时与实参 ExprInfo 逐一比较。

/*
 * Symbol 记一次声明。const int a[3] 的 isConst 和 isArray 都是 1。
 * 读 a[1] 时符号仍然代表整个数组，表达式的 ExprInfo.isArray 才会变成 0。
 * line 记录声明行。对常量写入报 h 时应取发生写入的标识符所在行。
 * 函数的 baseType 表示返回类型，params[0..paramCount) 按顺序描述各形参。
 */
typedef struct{
// 每个声明注册一项，使用时按作用域找最近一项。
    const char *name;
    // 保留声明名字的原拼写。
    size_t name_length;
    // 和名称一起用于精确匹配。
    size_t line;
    // 重复声明通常在新声明这行报告。
    BaseType baseType;
    // 变量元素类型或函数返回类型。
    int isConst;
    // 检查写常量的 h 时用这个字段。
    int isArray;
    // 声明是数组不代表 a[i] 也是数组。
    int isParameter;
    // 形参数组只有首地址，不能把指针宽度误当作元素数。
    int isStatic;
    // 区分静态对象和普通局部量。
    int pendingDefinition;
    // 函数是否只登记了原型，定义出现后清零。
    int isFunction;
    // 用于阻止把函数名当作普通变量。
    ParamType *params;
    // 依次描述各形参的基本类型和数组属性。
    size_t paramCount;
    // 检查实参数量，错误码 d。
} Symbol;
// 语义符号不存 LLVM 地址，生成阶段另查 Var。

typedef struct Scope {
// 每一层花括号都可能形成新表。
    size_t id;
    // 输出 symbol.txt 使用的作用域编号。
    struct Scope *parent;
    // 此层找不到名字再沿它向外找。
    Symbol *symbols;
    // 同一层登记的声明数组。
    size_t symbolCount;
    // 实际登记数。
    size_t symbolCapacity;
    // 分配容量，满了再扩容。
} Scope;
// 离开当前层时要恢复原来的 Scope 指针。

Scope *scopeCreate(Scope *parent);
// 接口。传父作用域，返回新 Scope，失败返回 NULL。最外层没有父节点。
void scopeFree(Scope *scope);
// 接口。释放当前层及其持有的参数表。外层逐个回收，不能继续使用取出的 Symbol 指针。
Symbol *scopeFindLocal(Scope *scope, const char *name, size_t nameLength);
// 接口。输入当前层、名称和长度。只找本层，同层查重用它。
Symbol *scopeLookup(Scope *scope, const char *name, size_t nameLength);
// 接口。输入当前层、名称和长度。由内向外找最近声明，找不到返回 NULL。
int scopeInsert(Scope *scope, Symbol *symbol);
// 接口。将 Symbol 拷贝到当前层。1 成功，0 同名，-1 参数或分配失败。扩容可能改变旧元素地址。

#endif
// 结束本头文件的防重复包含区域。
