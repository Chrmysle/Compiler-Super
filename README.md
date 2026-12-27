# Compiler Super

用 C11 实现的 SysY 扩展编译器，生成 LLVM IR 和 MIPS 汇编。仓库包含逐句注释、22 组文法与功能说明、40 个运行样例和 36 个诊断样例。

**[下载完整练习包 Compiler-Super.zip](https://raw.githubusercontent.com/Chrmysle/Compiler-Super/main/Compiler-Super.zip)** · [快速开始](00-Start.md) · [功能与源码定位](01-Features.md) · [全部测试](04-Tests.md)

## 运行第一个样例

在解压后的目录中打开 PowerShell。若目录中已有 `testfile.txt`，先另存自己的程序。

```powershell
gcc -std=c11 -O2 *.c -o Compiler.exe
# 编译全部八个 C 源文件。
Copy-Item .\Examples\07-bits.sy .\testfile.txt
# 选取按位运算样例。
.\Compiler.exe --opt
# 生成 llvm_before.ll、llvm_ir.ll 和 mips.txt。
```

在课程版 MARS 中运行 `mips.txt`，输入 `6` 并回车，预期输出 `2 7 5 5 -7 22`。

## 自动检查

```powershell
python check.py
# 重编译工程，检查生成文件和诊断。
python check.py --mars .\mars-2026-BUAA.jar
# 另用本地课程模拟器运行汇编。模拟器需要自行提供。
```

两种模式都会分别打开和关闭优化。自拟扩展的类型、优先级及错误码约定参见[功能说明](01-Features.md)。

- [从 printf 到 cin 的实现与修改联动](02-Transfer.md)
- [IR、MIPS 与寄存器分配实例](03-Backend.md)
- [逐文件改动和移植依赖](05-Changes.md)

原始练习包的 SHA-256 为 `b12e088bdd5069babb5de096f918c5819074e7733d389185b11d756e5f2d3d92`。
