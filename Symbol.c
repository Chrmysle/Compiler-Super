#include <stdio.h>
// 引入文件流和格式化读写。
#include <string.h>
// 引入字符串比较和内存复制。
#include <stdlib.h>
// 引入内存分配、释放及通用工具。

#include "Symbol.h"
// 引入符号、作用域和查表接口。

/* 传父作用域，返回新 Scope，失败返回 NULL。最外层没有父节点。 */
Scope *scopeCreate(Scope *parent){
// 从这里往回看　Semantic.createScope、Semantic.initRuntime 会用到这个函数。
    Scope *newScope = malloc(sizeof(Scope));
    // 为新作用域单独分配一张表。
    if(newScope == NULL) return NULL;
    // 分配失败交给上层处理。

    newScope->id = 0;
    // 编号稍后由 createScope 指定。
    newScope->parent = parent;
    // 保存外层入口，局部找不到名字就沿这里往外查。
    newScope->symbolCapacity = 0;
    // 尚无可用槽位。
    newScope->symbolCount = 0;
    // 还没登记任何名字。
    newScope->symbols = NULL;
    // 首次插入时再申请数组。

    return newScope;
    // 返回刚建好的空表。
}

/* 释放当前层及其持有的参数表。外层逐个回收，不能继续使用取出的 Symbol 指针。 */
void scopeFree(Scope *scope){
// 从这里往回看　Semantic.semanticAnalyze 会用到这个函数。
    if(scope == NULL) return ;
    // 允许调用者清理未创建的作用域。

    for(size_t i = 0; i < scope->symbolCount; i++){
    // 逐项释放各自拥有的动态数据。
        free(scope->symbols[i].params);
        // 函数签名的形参数组单独分配，普通变量这里通常为空。
    }

    free(scope->symbols);
    // 释放本层的符号数组。
    free(scope);
    // 最后释放本层，父作用域由外部统一管理。
}

/* 只查当前层，用于重定义判断。 */
/*
 * 同名题先判断动作。声明 int x 时检查 scopeFindLocal，同一层有 x 才是重定义。
 * 使用 x 时查 scopeLookup，从内向外找到第一个就停止。查不到返回 NULL，先判空再读 isConst。
 * 例如外层 const int x=1; 内层 { int x=2; x=3; } 写的是内层变量，退出后才重新看见外层常量。
 * nameLength 是实际名称长度，取 token->lexemeLength，不能用 sizeof(指针)。
 */
Symbol *scopeFindLocal(Scope *scope, const char *name, size_t nameLength){
// 输入当前层、名称和长度。只找本层，同层查重用它。
    if(scope == NULL || name == NULL) return NULL;
    // 没有表或姓名就查不到。

    for(size_t i = 0; i < scope->symbolCount; i++){
    // 枚举本层已经登记的声明。
        if(nameLength == scope->symbols[i].name_length && memcmp(name, scope->symbols[i].name, nameLength) == 0) 
        // 先比较长度再比较每个字节，a 和 ab 不能算同名。
            return &scope->symbols[i];
            // 命中后返回表项地址，后续扩容可能使旧地址失效。
    }

    return NULL;
    // 本层没有找到，是否向外查由调用者决定。
}

/* 输入当前层、名称和长度。由内向外找最近声明，找不到返回 NULL。 */
Symbol *scopeLookup(Scope *scope, const char *name, size_t nameLength){
// 从这里往回看　Semantic.analyzeCall、Semantic.analyzeStmt、Semantic.resolveLVal 会用到这个函数。
    Scope *current = scope;
    // 从当前语句所在层开始。
    Symbol *result = NULL;
    // 先假设没找到。

    while(current != NULL){
    // 只要还有外层就继续。
        result = scopeFindLocal(current, name, nameLength);
        // 先查最近的那一层。
        if(result != NULL) return result;
        // 最近的声明优先，局部变量可以遮住全局同名变量。
        current = current->parent;
        // 当前层找不到，再去父层。
    }

    return NULL;
    // 逐层查完仍未定义，使用前要判空。
}

/* 将 Symbol 拷贝到当前层。1 成功，0 同名，-1 参数或分配失败。扩容可能改变旧元素地址。 */
int scopeInsert(Scope *scope, Symbol *symbol){
// 从这里往回看　Semantic.initRuntime、Semantic.insertFunctionSymbol 会用到这个函数。
    if(scope == NULL || symbol == NULL || symbol->name == NULL) return -1;
    // 参数有误用负数通知调用者。

    Symbol *findSymbol = scopeFindLocal(scope, symbol->name, symbol->name_length);
    // 定义时只查本层。若改用 scopeLookup，合法的遮蔽也会被拒绝。

    if(findSymbol != NULL) return 0;
    // 本层已存在同名符号，返回 0 供语义层记 b。

    if(scope->symbolCapacity == scope->symbolCount){
    // 表满时先扩容。
        size_t size = scope->symbolCapacity == 0 ? 8 : scope->symbolCapacity * 2;
        // 空表先给八格，以后每次翻倍。
        Symbol *newAddr = realloc(scope->symbols, size * sizeof(Symbol));
        // 申请连续的 Symbol 空间，原数据跟着迁移。
        if(newAddr == NULL) return -1;
        // 失败用负数区别于重名。
        scope->symbols = newAddr;
        // 更新可能发生移动的表首地址。
        scope->symbolCapacity = size;
        // 同步记住新的上限。
    }

    scope->symbols[scope->symbolCount++] = *symbol;
    // 把结构体复制进下一格，再增加个数。参数指针仍指向原数组。
    return 1;
    // 用 1 告诉调用者登记成功。
}

