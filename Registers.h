/* Keep mutable scalars and arguments live for the whole function.
   Only SSA temporaries within a single basic block share registers. */
static const char *savedRegs[]={"$s0","$s1","$s2","$s3","$s4","$s5","$s6","$s7"};
// 跨调用或长期使用的值可选八个 s 寄存器，入口和出口负责保护它们。
static const char *temps[]={"$t3","$t4","$t5","$t6","$t7","$t9"};
// 短期值可用六个 t 寄存器，避开算术和大偏移用的暂存寄存器。

/* 第一遍定区间和跨调用情况，第二遍按引用次数选长驻值，最后复用短期寄存器。 */
/*
 * 口试时可拿一个 %v 举例。记录它的定义行 start、最后使用行 end、引用次数 refs。
 * 例第 3 行定义，第 5 行 call，第 7 行仍要用，值跨调用，需要能跨调用保存的位置。
 * 固定对象或合适的跨调用值按引用次数竞争 s0 到 s7，被调者负责保存恢复用到的 s 寄存器。
 * 块内短临时从 temps 选，until[k] 小于当前行才能复用。没分到寄存器的值仍可通过栈槽读写。
 * t0、t1、t2 和 t8 在其他翻译逻辑中作临时用途，不要随手加入 temps。
 */
static void assignRegisters(Mips *m,size_t first,size_t last){
// 联动检查　只在汇编出错时先看临时值是否跨调用，是否误用翻译器的工作寄存器。新汇编指令还要核对 compact 对读写寄存器的判断。
    size_t block=first, call=0;
    // 初始基本块与最近一次调用位置。
    Slot *hot[8]={0};
    // 只保留引用数靠前的八个候选。
    for(size_t i=first-1;i<last;i++){
    // 从函数头开始，形参也要加入统计。
        Line *l=m->lines+i;
        // 取当前 IR 行。
        if(isLabel(l)) block=i;
        // 标签出现时记录新块开始。
        for(size_t j=0;j<l->count;j++){
        // 逐个看指令里的名字。
            char *name=l->words[j];
            // 取当前词。
            if(!local(name)) continue;
            // 常数和标签无需分配槽。
            Slot *s=slot(m,name,0);
            // 查这个名字对应的槽。
            if(!s->start){
            // 首次见到它就登记。
                s->start=i;
                // 活跃区间左端取首次出现位置。
                s->block=block;
                // 记住值在哪一块定义。
                s->fixed=name[1]=='a'||s->object;
                // 参数和实际栈对象使用固定候选规则。
                s->skip=s->object? l->count!=4 : eq(opcode(l),"phi");
                // 数组对象和 phi 合流结果不进入普通候选。
            } else {
            // 这个名字前面已经出现过，现在要检查它的生存区间跨过了什么。
                if(!s->fixed && s->block!=block) s->skip=1;
                // 普通临时量跨块时放弃这套块内分配。
                if(call>s->start && call<i) s->across=1;
                // 定义和本次使用之间经过一次调用就标记 across。
                s->refs++;
                // 统计引用以比较优先级。
            }
            s->end=i;
            // 把最后出现位置更新到当前行。
        }
        /* 先处理本行实参，再更新最近调用位置。否则会掩盖上一次调用。 */
        if(eq(opcode(l),"call")) call=i;
        // 实参看完再更新最近调用。若先更新，上一调用会被遮住，漏判跨调用。
    }
    /* Select high-frequency persistent values by reference count. */
    for(size_t i=first-1;i<last;i++){
    // 第二遍挑选适合 s 寄存器的对象。
        Line *l=m->lines+i;
        // 读出当前行。
        for(size_t j=0;j<l->count;j++){
        // 查看每个词。
            if(!local(l->words[j])) continue;
            // 跳过普通文本。
            Slot *s=slot(m,l->words[j],0);
            // 查局部名字的记录。
            if(s->fixed ? !opt.saved : !opt.across) continue;
            // 固定类受 saved 控制，跨调用短值受 across 控制。
            if(s->start!=i || s->skip || !s->refs || (!s->fixed&&!s->across)) continue;
            // 只在定义点考虑有使用且符合限制的候选。
            for(int k=0;k<8 && s;k++){
            // 至多尝试八个位置。
                if(!hot[k] || hot[k]->refs<s->refs){
                // 空位或者前一候选使用更少时。
                    Slot *p=hot[k]; hot[k]=s; s=p;
                    // 把高频候选插入，被挤出的继续尝试下一位。
                }
            }
        }
    }
    for(int k=0;k<8 && hot[k];k++){
    // 依排名给入围对象分配 s 寄存器。
        hot[k]->reg=savedRegs[k];
        // 记录物理寄存器名。
        m->saved[k]=allocate(m,4,4);
        // 为原先的寄存器内容留一个栈槽。
        m->nsaved++;
        // 入口和尾声据此保存并恢复相同数量。
    }
    if (!opt.temp) return;
    // 若关闭短期分配就保留前面的分配结果。
    /* until 是上一个使用者的最后一行，同一行禁止复用。 */
    size_t until[6]={0};
    // 记录六个 t 寄存器分别被占用到哪行。
    for(size_t i=first;i<last;i++){
    // 逐行尝试分配块内临时值。
        Line *l=m->lines+i;
        // 当前这一行。
        if(!defines(l)) continue;
        // 只有定义点能给新值分配。
        Slot *s=slot(m,l->words[0],0);
        // 取结果槽。
        if(s->fixed || s->skip || s->across || !s->refs) continue;
        // 排除固定、跨块、跨调用和无使用的值。
        for(int k=0;k<6;k++) if(until[k]<i){
        // 只有上一值已在更早的行结束才算空闲。
            s->reg=temps[k]; until[k]=s->end; break;
            // 写入寄存器名，更新占用截止行并结束选择。
        }
    }
}
