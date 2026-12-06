# lemon_cc

照 Nora Sandler《Writing a C Compiler》一章一章用 C 寫的 C 編譯器。

目前完成第二部分（第一到十八章）：最後一章加入 `struct`、`union`、`.` 與 `->`，並依 System V 呼叫慣例傳遞與回傳 structure，可與 GCC 編譯的程式互相呼叫。實作與書上不同的地方見 [ch18 筆記第 12.2 節](https://github.com/paulboul1013/lemon_cc/blob/notes/docs/ch18-structures.md)。前處理只支援 `#include "file"`，其他指令一律略過。

## 建置與使用

```sh
make
./main file.c        # 在 file.c 旁產生執行檔 file
./main -S file.c     # 只輸出組語 file.s
./main --lex|--parse|--validate|--tacky|--codegen file.c   # 只跑到某個階段
make test            # 文件引用檢查與第十五到十八章補充回歸測試（含 GCC 互通）
make booktest        # 書附測試第一到十八章，需先 clone 到 ~/writing-a-c-compiler-tests
```

## 各章筆記

各章學習筆記與術語表放在 [`notes` 分支](https://github.com/paulboul1013/lemon_cc/tree/notes)，和程式碼分開。
