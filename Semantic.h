#ifndef COMPILER_SEMANTIC_H
// 首次包含这个头文件时才进入下面的定义区。
#define COMPILER_SEMANTIC_H
// 标记已经包含过本文件，下一次跳过重复定义。

#include "Ast.h"
// 引入语法树节点和挂接、释放接口。
#include "Symbol.h"
// 引入符号、作用域和查表接口。
#include "Parser.h"
// 引入递归下降解析器及共享诊断表。

int semanticAnalyze(const AstNode *root, Parser *parser);
// 接口。整体语义入口，分析并回收作用域。即使返回成功也要看 parser.errorCount。

typedef struct {
// 语义遍历期间随作用域和语句变化的状态。
    Scope *globalScope;
    // 用户全局变量和函数所在的表。
    Scope *currentScope;
    // 查找从这一层开始。
    Scope **scopes;
    // 保留已创建的作用域，便于输出和统一释放。
    size_t scopeCount;
    // 已有多少个用户作用域。
    size_t scopeCapacity;
    // 当前能容纳的作用域个数。
    size_t errorCount;
    // 语义阶段新登记的错误数。
    Parser *parser;
    // 通过它向统一诊断表写入错误。
    Scope *runtimeScope;
    // 库函数作为全局表的外层，普通名字查不到时仍可查到库。
    BaseType returnType;
    // 检查 return 时期待的类型。
    size_t loopDepth;
    // 判断 continue 或 break 能否使用。
    size_t switchDepth;
    // switch 内可以 break，单独的 switch 不提供 continue 目标。
} Semantic;
// 退出嵌套结构时注意恢复相应字段。

typedef struct {
// 判断一个表达式能否用作值时先取这个结构。
    /*
     * analyzeExpr 的返回值描述表达式类型。valid 为 0 时不要再据此判断类型冲突。
     * int a[3] 中，a 是 {1, TYPE_INT, 1}，a[i] 是 {1, TYPE_INT, 0}。
     * 常量属性保存在 Symbol，地址和计算结果由 Codegen 的 Value 表示。
     */
    int valid;
    // 子表达式是否分析成功，失败时避免继续报连锁错误。
    BaseType baseType;
    // 例如 int 数组和它的元素在这里都是 TYPE_INT。
    int isArray;
    // a 是数组，a[i] 的这个字段清零。
} ExprInfo;
// 要检查只读属性还要找到 Symbol。

#endif
// 结束本头文件的防重复包含区域。
