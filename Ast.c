#include <stdio.h>
// 引入文件流和格式化读写。
#include <string.h>
// 引入字符串比较和内存复制。
#include <stdlib.h>
// 引入内存分配、释放及通用工具。

#include "Token.h"
// 引入词法类别、原始拼写和源码行号。
#include "Lexer.h"
// 引入字符扫描器和单词表接口。
#include "Ast.h"
// 引入语法树节点和挂接、释放接口。
#include "Parser.h"
// 引入递归下降解析器及共享诊断表。

/* 建立文法节点，孩子按源码顺序追加。 */
/*
 * 这三个函数都不改 Parser 的 position。newNonterminal 创建空的父节点，
 * newTerminal 包装一个已有 Token，appendChild 连接节点。真正读输入的是 Parser 的 take 等函数。
 * 例子：手里已有 lval，想得到 PrimaryExp → LVal，只需建一个父节点再把 lval 挂上。
 */
AstNode *newNonterminal(const char *name){
// 传节点名字符串，返回空父节点。不会改动 Token 游标。
    AstNode *astnode = malloc(sizeof(AstNode));
    // 为一个文法节点申请空间。

    if (astnode == NULL) {
    // 容量不足时不能继续挂树。
        fprintf(stderr, "内存分配失败\n");
        // 把原因写到标准错误。
        exit(EXIT_FAILURE);
        // 立即停止，避免解引用空指针。
    }

    astnode->name = name;
    // 文法节点只有规则名，例如 LVal。
    astnode->token = NULL;
    // 它本身没有 Token。要取变量名请向下找叶子。
    astnode->firstChild = NULL;
    // 刚创建还没有孩子。
    astnode->nextSibling = NULL;
    // 还没和右边的兄弟相连。
    astnode->lastChild = NULL;
    // 尾指针也为空，首次追加要同时写首尾。

    return astnode;
    // 把建好的空节点交给解析函数。
}

/* 传 const Token *，返回借用它的叶子。要同时前进游标可直接用 Parser.take。 */
AstNode *newTerminal(const Token *token){
// 从这里往回看　Parser.take 会用到这个函数。
    AstNode *astnode = malloc(sizeof(AstNode));
    // 给一个词单独建叶子。

    if (astnode == NULL) {
    // 没拿到空间就走错误路径。
        fprintf(stderr, "内存分配失败\n");
        // 在错误流报告分配失败。
        exit(EXIT_FAILURE);
        // 终止本次编译。
    }

    astnode->name = NULL;
    // 叶子没有文法名，不能用 named 检查它。
    astnode->token = token;
    // 借用词法表的 Token，取 type 和 lexeme 要走这里。
    astnode->firstChild = NULL;
    // 终结符不再展开。
    astnode->nextSibling = NULL;
    // 初始没有下一个兄弟。
    astnode->lastChild = NULL;
    // 没有孩子也就没有尾孩子。

    return astnode;
    // 返回可以直接挂树的叶子。
}

/* 参数先父后子。子节点挂到末尾，先加谁就先访问谁。同一子树别挂给两个父节点。 */
void appendChild(AstNode *parent, AstNode *child){
// 从这里往回看　Parser.parseAddExp、Parser.parseBlock、Parser.parseBlockItem、Parser.parseCaseStmt 等 会用到这个函数。
    if (parent == NULL || child == NULL) return;
    // 缺父节点或缺孩子就不接入。
    if (parent->firstChild == NULL && parent->lastChild == NULL) {
    // 首尾都为空表示还没挂过孩子。
        parent->firstChild = child;
        // 让第一个孩子能从父节点直接找到。
        parent->lastChild = child;
        // 唯一的孩子同时也是末尾。
    }
    else if(parent->firstChild != NULL){
    // 已有孩子，保留原来的起点。
        parent->lastChild->nextSibling = child;
        // 把新节点接到旧尾巴右边，之后可用 nextSibling 顺着走。
        parent->lastChild = child;
        // 将尾指针移到新孩子，下一次追加无需从头找。
    }
}

/* 传子树根，递归释放节点。试读失败时只释放尚未挂进正式树的临时子树。 */
void freeSyntaxTree(AstNode *root){
// 从这里往回看　Compiler.main、Parser.parseCompUnit、Parser.parseStmt 会用到这个函数。
    if (root == NULL) return;
    // 空树不用释放。
    
    AstNode *ptr = root->firstChild;
    // 从最左边的孩子开始。
    while(ptr != NULL){
    // 只要还有子树就继续。
        AstNode *ptrNext = ptr->nextSibling;
        // 释放当前节点前先保存右邻，否则会访问已释放内存。
        freeSyntaxTree(ptr);
        // 先释放这个孩子及其后代。
        root->firstChild = ptrNext;
        // 父节点现在指向剩下的第一个孩子。
        ptr = root->firstChild;
        // 沿保存的地址处理下一个兄弟。
    }

    free(root);
    // 所有孩子都释放后再释放根，Token 留给 lexerFree。
}

/* 按语法树顺序输出词法与语法成分，用于检查新产生式。 */
/*
 * 这里是后序输出，先写孩子再写父节点，并省略下面列出的三个名字。
 * 所以 parser.txt 里先看到 IDENFR a 再看到 <LVal>，画树时 LVal 要画在上面。
 */
void writeSyntaxTree(const AstNode *root, FILE *output){
// 传根和输出流。按后序写，输出先看到孩子，再看到父节点。
    if (root == NULL || output == NULL) return;
    // 缺树或输出流就跳过。
    if (root->token != NULL){
    // 带 Token 的节点直接输出词法信息。
        const Token *token = root->token;
        // 取叶子借用的单词。
        fprintf(output, "%s ", tokenTypeName(token->type)); 
        // 先写类别名称，新增记号漏了 tokenTypeName 会在这里暴露。
        fwrite(token->lexeme, 1, token->lexemeLength, output);
        // 按原始字节写拼写，保留引号和转义。
        fputc('\n', output);
        // 一个词占一行。
        return;      
        // 叶子不再向下递归。
    } else {
    // 文法节点没有词法叶子的原文，要先输出所有孩子，再看是否打印自己的规则名。
        AstNode *ptr = root->firstChild;
        // 从第一个直接孩子开始。
        while(ptr != NULL) {
        // 依次处理同一层的孩子。
            writeSyntaxTree(ptr, output); 
            // 先输出整棵子树。
            ptr = ptr->nextSibling;          
            // 向右移一位。
        }
        if(strcmp(root->name, "Decl") != 0 &&
        strcmp(root->name, "BType") != 0 &&
        strcmp(root->name, "BlockItem") != 0)
        // 输出时略去 Decl、BType、BlockItem 三种包装层，树里仍有这些节点。
            fprintf(output, "<%s>\n", root->name);
            // 孩子都写完才输出父节点名，所以是后序遍历。
        return;
        // 结束当前子树的输出。
    }
}