#ifndef EXAM_OPTIONS_H
// 首次包含这个头文件时才进入下面的定义区。
#define EXAM_OPTIONS_H
// 标记已经包含过本文件，下一次跳过重复定义。
/* 考场没有命令行参数时，只改每行最后的 1 为 0 再编译。
 * 名称、默认值、命令行解析共用这张表。--opt / --no-opt 可覆盖全部默认值。 */
/*
 * 开关排查。命令行从左到右生效，例如 ./Compiler --opt --off=fold。
 * 先全关跑对，再全开对照。若仅全开出错，从全开关一项或全关开一项缩小范围。
 *   IR 已经不同且语义错误 → Optimize.h 的 fold、local、entry、dse、dce 或 calls。
 *   IR 正确但汇编错误 → Mips.c 的常数特判、Registers.h 的分配或 Peephole.h 的 move。
 *   调用附近才错 → saved、across、temp。纯函数相关项目还依赖 pure。
 * 改下面宏时保留各行末尾的续行符。提交前确认题面规定的默认开关。
 */
#define OPT_LIST(X) \
    X(direct, 1) /* 栈对象直接访存，省去一次算地址 */ \
    X(imm, 1) /* 加小常量改用 addiu */ \
    X(gep, 1) /* 常量下标预计算字节偏移 */ \
    X(fold, 1) /* 常量运算和常量类型转换 */ \
    X(algebra, 1) /* 零和一等代数恒等式 */ \
    X(canonical, 1) /* 交换律表达式统一顺序 */ \
    X(local, 1) /* 块内标量值传播 */ \
    X(entry, 1) /* 入口唯一写入的标量跨块传播 */ \
    X(boolean, 1) /* 消去布尔扩展后的非零判断 */ \
    X(cse, 1) /* 块内普通公共子表达式 */ \
    X(pure, 1) /* 纯函数资格分析，供调用消除与缓存使用 */ \
    X(calls, 1) /* 块内纯函数调用复用，依赖 pure */ \
    X(dse, 1) /* CFG 活跃性死存储删除 */ \
    X(dce, 1) /* 逆序删除未使用的计算 */ \
    X(unused, 1) /* 清理无读标量及其写入 */ \
    X(saved, 1) /* 形参与局部标量分配 s 寄存器 */ \
    X(across, 1) /* 跨调用临时值竞争 s 寄存器 */ \
    X(temp, 1) /* 块内短临时复用 t 寄存器 */ \
    X(swap, 1) /* 加乘常量移到右侧 */ \
    X(powmul, 1) /* 二次幂乘法改移位 */ \
    X(powdiv, 1) /* 二次幂除法，负数先加偏置 */ \
    X(powrem, 1) /* 二次幂取余 */ \
    X(magicdiv, 1) /* 正的非二次幂常量有符号除法 */ \
    X(magicrem, 1) /* 正的非二次幂常量有符号取余 */ \
    X(fusion, 1) /* 相邻比较与分支融合 */ \
    X(fall, 1) /* 消除跳往下一块的无条件跳转 */ \
    X(cond, 1) /* 条件真分支直落 */ \
    X(memo, 1) /* 纯递归单项缓存，依赖 pure */ \
    X(copy, 1) /* 汇编 move 复写传播 */ \
    X(self, 1) /* 删除自身 move */ \
    X(deadmove, 1) /* 后向删除无用 move */
    // 上面每行 X 给出开关名和默认值。保留续行符，最后一项结束整张表。
#define FIELD(key, enabled) int key;
// 把每个开关展开为 Options 中一个整数字段。
typedef struct { OPT_LIST(FIELD) } Options;
// 将同一张开关表展开为结构体字段，和命令行选项共用名字。
#undef FIELD
// 用完就撤销临时宏 FIELD，防止后续同名内容被替换。
extern Options opt;
// 声明全局配置，真正的定义在 Compiler.c。
#endif
// 结束本头文件的防重复包含区域。
