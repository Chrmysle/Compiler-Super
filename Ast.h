#ifndef COMPILER_AST_H
// 首次包含这个头文件时才进入下面的定义区。
#define COMPILER_AST_H
// 标记已经包含过本文件，下一次跳过重复定义。

#include "Token.h"
// 引入词法类别、原始拼写和源码行号。
#include <stdio.h>
// 引入文件流和格式化读写。

/*
 * 读树时先确认手里是哪一层。用 a[i] 举例，下面四个孩子都属于 LVal。
 *
 *   LVal                         ← p，name 为 "LVal"，token 为空
 *   ├─ IDENFR a                  ← p->firstChild
 *   ├─ LBRACK [                  ← p->firstChild->nextSibling
 *   ├─ Exp                       ← 再走一次 nextSibling，下标的表达式在这里
 *   └─ RBRACK ]                  ← p->lastChild
 *
 * firstChild / lastChild 向下走一层。nextSibling 向右走一步，仍和原节点同级。
 * 只有一个孩子时 firstChild == lastChild。找兄弟前要先确定当前节点非空。
 * 遍历直接孩子可写 for (const AstNode *q=p->firstChild; q; q=q->nextSibling)。
 *
 * 问什么                         Semantic.c                   Codegen.c
 * 是不是 LVal 这层                named(p, "LVal")             named(p, "LVal")
 * 是不是标识符叶子                terminal(p, IDENFR)          tok(p, IDENFR)
 * 找第一个叫 Exp 的直接孩子       childNamed(p, "Exp")         child(p, "Exp")
 * 取子树中最左边的记号            firstToken(p)                first(p)
 *
 * 叶子有 token，内部节点有 name。想拿 a 的名字，从 LVal 找到 IDENFR 再读 lexeme。
 * firstToken(p) 会向下找，p->firstChild 只走一步。二者的返回类型也不同。
 */
typedef struct AstNode{
// 文法节点和词法叶子共用同一种结构。
    const char *name;
    // 有名字的是文法层，用 named 查 LVal。
    const Token *token;
    // 有 Token 的是叶子，用 terminal 或 tok 查枚举。
    struct AstNode *firstChild;
    // 向下走一层。LVal 的第一个孩子是名字。
    struct AstNode *nextSibling;
    // 在同一层向右走。名字后面可能是左方括号。
    struct AstNode *lastChild;
    // 末尾孩子可直接取得，也方便追加节点。
} AstNode;
// 看树时先确定手里的指针在哪一层。

AstNode *newNonterminal(const char *name);
// 接口。传节点名字符串，返回空父节点。不会改动 Token 游标。
AstNode *newTerminal(const Token *token);
// 接口。传 const Token *，返回借用它的叶子。要同时前进游标可直接用 Parser.take。
void appendChild(AstNode *parent, AstNode *child);
// 接口。参数先父后子。子节点挂到末尾，先加谁就先访问谁。同一子树别挂给两个父节点。
void freeSyntaxTree(AstNode *root);
// 接口。传子树根，递归释放节点。试读失败时只释放尚未挂进正式树的临时子树。
void writeSyntaxTree(const AstNode *root, FILE *output);
// 接口。传根和输出流。按后序写，输出先看到孩子，再看到父节点。

#endif
// 结束本头文件的防重复包含区域。