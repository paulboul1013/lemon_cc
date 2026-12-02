# lemon_cc

照 Nora Sandler《Writing a C Compiler》一章一章用 C 寫的 C 編譯器。

目前完成第二部分（第一到十八章）：最後一章加入 `struct`、`union`、`.` 與 `->`，並依 System V 呼叫慣例傳遞與回傳 structure，可與 GCC 編譯的程式互相呼叫。實作與書上不同的地方見 [ch18 筆記第 12.3 節](docs/ch18-structures.md)。前處理只支援 `#include "file"`，其他指令一律略過。

## 建置與使用

C 前端產生 QBE IR，由 QBE 輸出組語，再交給 GCC 組譯及連結。需要 GCC 和支援聚合型別與 `blit` 的 QBE。執行時先選用環境變數 `QBE` 指定的執行檔，其次在 `PATH` 尋找 `qbe`。建置時若已有相鄰的 `../qbe/qbe`，也會把它記為備用路徑。

```sh
make
./main file.c        # 在 file.c 旁產生執行檔 file
./main -S file.c     # 只輸出組語 file.s
./main -c file.c     # 只輸出目的檔 file.o
./main --qbe file.c > file.ssa  # 輸出 QBE IR（--tacky 也會輸出 QBE IR）
./main --codegen file.c        # 執行 QBE 並檢查是否成功，不保留組語
./main --validate file.c       # 只跑到語意檢查
python3 tests/ch15_regressions.py ./main  # 第十五章補充回歸測試
python3 tests/ch16_regressions.py ./main  # 第十六章補充回歸與 GCC 呼叫互通測試
python3 tests/ch17_regressions.py ./main  # 第十七章 void、void 指標與 sizeof 回歸測試
python3 tests/ch18_regressions.py ./main  # 第十八章 structure、union 與 GCC 傳值互通測試
python3 tests/qbe_backend.py ./main       # QBE IR 與編譯器命令列測試
```

## 各章筆記

各章筆記記錄原本的 TACKY 與 x86-64 後端實作。

| 章節 | 筆記 |
|---|---|
| 第一章 | [A Minimal Compiler](docs/ch01-minimal-compiler.md) |
| 第二章 | [Unary Operators](docs/ch02-unary-operators.md) |
| 第三章 | [Binary Operators](docs/ch03-binary-operators.md) |
| 第四章 | [Logical and Relational Operators](docs/ch04-logical-relational-operators.md) |
| 第五章 | [Local Variables](docs/ch05-local-variables.md) |
| 第六章 | [If Statements and Conditional Expressions](docs/ch06-if-statements.md) |
| 第七章 | [Compound Statements](docs/ch07-compound-statements.md) |
| 第八章 | [Loops](docs/ch08-loops.md) |
| 第九章 | [Functions](docs/ch09-functions.md) |
| 第十章 | [File Scope Variable Declarations and Storage-Class Specifiers](docs/ch10-file-scope-and-storage-class.md) |
| 第十一章 | [Long Integers](docs/ch11-long-integers.md) |
| 第十二章 | [Unsigned Integers](docs/ch12-unsigned-integers.md) |
| 第十三章 | [Floating-Point Numbers](docs/ch13-floating-point-numbers.md) |
| 第十四章 | [Pointers](docs/ch14-pointers.md) |
| 第十五章 | [Arrays and Pointer Arithmetic](docs/ch15-arrays-and-pointer-arithmetic.md) |
| 第十六章 | [Characters and Strings](docs/ch16-characters-and-strings.md) |
| 第十七章 | [Supporting Dynamic Memory Allocation](docs/ch17-supporting-dynamic-memory-allocation.md) |
| 第十八章 | [Structures](docs/ch18-structures.md) |
| 附錄 A | [Debugging Assembly Code with GDB or LLDB](docs/appA-debugging-with-gdb-lldb.md) |
