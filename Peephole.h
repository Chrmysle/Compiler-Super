/* Final copy propagation on the small assembly dialect emitted here.
   A register reference has three bytes ($t0, $s0, $v0, ...). Only rewrite
   temporaries copied from other three-byte registers. */
typedef struct {
// 每一项暂存一行汇编及本地分析信息。
    char *text;
    // 保留可原地改写的指令文本。
    unsigned reads;
    // 用位图记录本行读取的寄存器。
    int dest, copy, drop;
    // 记录写入目标、是否 move、是否删除。
} MachineLine;
// 每次只分析一个有限指令片段。

/* 把可识别寄存器转成位号，返回 -1 时不要拿它做移位或替换。 */
static int regIndex(const char *p) {
// 从这里往回看　Peephole.compact 会用到这个函数。
    if (*p != '$' || p[2] < '0' || p[2] > '9') return -1;
    // 只识别有美元符号和数字后缀的名字。
    switch (p[1]) {
    // 按寄存器家族分配不重叠的位号。
        case 't': return p[2]-'0';
        // t0 到 t9 占最前十位。
        case 's': return 10+p[2]-'0';
        // s 寄存器从第十位开始。
        case 'a': return 18+p[2]-'0';
        // 参数寄存器从第十八位开始。
        case 'v': return 22+p[2]-'0';
        // 返回寄存器从第二十二位开始。
        default: return -1;
        // 其他名字不跟踪，避免误改特殊寄存器。
    }
}

/* 正向跟踪 move 别名，写源寄存器时要让旧别名失效。再倒序判断结果是否有人读取。 */
/*
 * 例 move $t3, $t4 后紧跟读取 $t3，可以考虑改读 $t4。若中间重新写了 $t4，就不能替换。
 * 新汇编指令先判断第一个参数是读还是写。sw 的第一个寄存器是被保存的数据，不能当成被覆盖的目标。
 * 只在打开 copy、self 或 deadmove 后出错时，检查这里的 writes、reads 和分段边界。
 */
static void compact(FILE *out, MachineLine *lines, size_t n, int liveTemps) {
// 联动检查　只在汇编出错时先看临时值是否跨调用，是否误用翻译器的工作寄存器。新汇编指令还要核对 compact 对读写寄存器的判断。
    const char *alias[10]={0};
    // 记录各 t 寄存器当前等于哪个来源。
    for (size_t i=0;i<n;i++) {
    // 第一次从前往后传播 move。
        MachineLine *l=lines+i;
        // 读本条可修改的记录。
        char *op=l->text+2;
        // 跳过统一的两个缩进空格。
        int writes = *op!='b' && *op!='j' && strncmp(op,"sw ",3) &&
                     strncmp(op,"sb ",3) && strncmp(op,"mult ",5) &&
                     strncmp(op,"div ",4) && strncmp(op,"divu ",5);
        // 排除首操作数只读的分支、存储、乘除等指令。加新汇编操作要检查这一判断。
        char *arg=strchr(op,' ');
        // 找到操作码与参数的分界。
        l->dest=writes && arg ? regIndex(arg+1) : -1;
        // 如果首参数是写目标就记录它的位号。
        l->copy=!strncmp(op,"move ",5);
        // 识别是否为寄存器复制。
        for (char *r=arg; r && (r=strchr(r,'$')); ++r) {
        // 扫描所有以美元符号开头的寄存器名。
            if (writes && r==arg+1) continue;
            // 首操作数若为写入目标，不能用别名替换。
            int k=regIndex(r);
            // 查询当前读取的寄存器编号。
            if (opt.copy && k>=0 && k<10 && alias[k]) {
            // 确定是可追踪临时寄存器且有有效来源。
                memcpy(r,alias[k],3);
                // 用等价来源覆盖三个字符。
                k=regIndex(r);
                // 替换后重新确定实际读的是谁。
            }
            if (k>=0) l->reads|=1u<<k;
            // 将实际读取的名字加入读取集合。
        }
        if (l->dest<0) continue;
        // 没有明确写目标就不更新别名。
        if (opt.self && l->copy && regIndex(arg+6)==l->dest) {
        // 复制源和目标已相同则 move 没作用。
            l->drop=1;
            // 标为不输出。
            continue;
            // 原值没被改变，别名也不应失效。
        }
        for (int k=0;k<10;k++)
        // 逐个检查以前记下的等价关系。
            if (k==l->dest || (alias[k] && regIndex(alias[k])==l->dest))
            // 写入了别名自身或它依赖的源寄存器。
                alias[k]=NULL;
                // 使对应旧关系失效。
        if (l->copy && l->dest<10 && regIndex(arg+6)>=0)
        // 若本行是可追踪的 move，目标为 t 且源可辨认。
            alias[l->dest]=arg+6;
            // 记住这份新复制关系。
    }
    unsigned live=liveTemps ? 1023u : 0u;
    // 如果片段外还可能读取临时值，就先把十个 t 寄存器都视为活跃。
    for (size_t i=n;i>0;) {
    // 第二遍从后往前追踪谁需要旧内容。
        MachineLine *l=lines+ --i;
        // 先移动到前一条记录。
        if (l->drop) continue;
        // 忽略已删行。
        if (l->dest>=0) {
        // 本行有确定的写目标时。
            unsigned bit=1u<<l->dest;
            // 构造它的单个位掩码。
            if (opt.deadmove && l->copy && l->dest<10 && !(live&bit)) {
            // 一个写临时寄存器的 move，其结果之后无处读取。
                l->drop=1;
                // 将它标记为无用。
                continue;
                // 删除后不再把源寄存器误判为被读取。
            }
            live &= ~bit;
            // 写入覆盖旧值，跨过本行后撤销这项活跃需求。
        }
        live |= l->reads;
        // 本行要用的来源在到达本行前必须有效。
    }
    for (size_t i=0;i<n;i++) {
    // 第三遍恢复原顺序。
        if (!lines[i].drop) fputs(lines[i].text,out);
        // 只写尚未删除的指令。
        free(lines[i].text);
        // 无论是否输出，都释放本行的副本。
    }
}

/* Internal branch targets (switch tables, zeroing loops, cache probes)
   can carry scratch registers. Keep them live on all such boundaries. */
/* 按标签与跳转等边界切段，将片段交给 compact，返回处理是否成功。 */
static int optimizeAssembly(FILE *in, FILE *out) {
// 从这里往回看　Mips.mipsWrite 会用到这个函数。
    MachineLine lines[256];
    // 一个片段最多保存 256 行。
    size_t n=0;
    // 初始没有待处理指令。
    char buf[4096];
    // 逐行读取的临时缓冲区。
    int text=0, ok=1;
    // 尚未进入代码段，默认成功。
    if (fseek(in,0,SEEK_SET)) return 0;
    // 从刚写好的临时汇编开头重新读。
    while (fgets(buf,sizeof(buf),in)) {
    // 循环读取一行或一段。
        if (!strchr(buf,'\n')) {
        // 没有换行说明可能截断了超长行。
            compact(out,lines,n,1);
            // 以保守的出口活跃条件先处理旧片段。
            n=0;
            // 清空计数。
            fputs(buf,out);
            // 原样写出已读前半段。
            int ch;
            // 准备读取剩余字节。
            while ((ch=fgetc(in))!=EOF && fputc(ch,out)!='\n' && !ferror(out)) {}
            // 不在半行上分析，直接复制到换行或文件末尾。
            continue;
            // 转到下一行。
        }
        if (!strcmp(buf,".text\n")) text=1;
        // 遇到代码段标记才开始处理机器指令。
        if (!text || strncmp(buf,"  ",2) || !strncmp(buf,"  syscall",9)) {
        // 数据、标签和 syscall 作为片段边界。
            int block=!strncmp(buf,"block_",6) || !strncmp(buf,"return_",7);
            // 判断是否明确到达基本块或函数尾声。
            compact(out,lines,n,!block);
            // 边界不明确时保守保留临时寄存器值。
            n=0;
            // 重置已缓冲条数。
            fputs(buf,out);
            // 边界行原样输出。
            continue;
            // 跳过该行的普通指令分析。
        }
        char *row=malloc(strlen(buf)+1);
        // 为这条指令创建独立可改写副本。
        if (!row) { ok=0; break; }
        // 申请失败就记录失败并退出读取。
        strcpy(row,buf);
        // 复制内容，避免下次读入覆盖。
        lines[n++]=(MachineLine){.text=row};
        // 把新行加入片段，其余字段初始化为零。
        if (buf[2]=='j' || buf[2]=='b' || n==256) {
        // 跳转、分支或容量上限都会结束片段。
            int internal=buf[2]=='b' && !strstr(buf,", block_");
            // 判断是否跳向内部短标签，需保守保留跨段临时值。
            compact(out,lines,n,internal || n==256);
            // 处理当前片段，内部跳转或缓冲满时不假设临时量都死了。
            n=0;
            // 复用数组从头记录。
        }
    }
    compact(out,lines,n,1);
    // 处理文件末尾最后一段。
    return ok && !ferror(in) && !ferror(out);
    // 合并分配状态与两个流的错误状态。
}
