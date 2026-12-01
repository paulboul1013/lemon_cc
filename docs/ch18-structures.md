# 第十八章：結構（Structures）

## 1. 這章在做什麼

本章是第二部分的最後一章，加入最後一項語言功能：**structure**，以及存取成員的 `.` 與 `->` 運算子。每個階段都會用到前幾章的做法：

| 階段 | 本章的工作 | 沿用的前例 |
|---|---|---|
| Identifier resolution | 把 structure tag 換成唯一 ID | 區域變數改名（第 5、7 章） |
| Type checker | 用 **type table** 記錄每個 structure 的大小、對齊與成員 offset | symbol table |
| TACKY generation | 新增 `CopyFromOffset`，用 `SubObject` 表示成員 | 第 14 章的 `DereferencedPointer`、第 15 章的 `CopyToOffset` |
| 後端 | 依 System V 呼叫慣例傳遞與回傳 structure | 第 13 章的 `classify_parameters` |

本章最難的部分在後端：structure 要先切成 **eightbyte**，每塊分到 INTEGER、SSE 或 MEMORY 類別，再決定走一般暫存器、XMM 暫存器還是記憶體。

> 本篇依原書第 18 章、印刷頁 485–554 整理。lemon_cc 已實作本章與 union extra credit，實作時與書上不同的地方見第 12.3 節。

---

## 2. 宣告 structure 型別

### 2.1 Complete 與 incomplete 宣告

```c
struct complete_struct {   // 宣告並定義：有成員列表
	long member1;
	double member2;
};

struct incomplete_struct;  // 只宣告：沒有成員列表
```

- 成員列表至少要有一個成員，`struct empty {};` 不合法。
- 本書的用語：沒有成員列表叫「宣告」型別，有成員列表叫「宣告並定義」型別。這跟 C 標準的用語不同，標準裡的「type definition」通常指 `typedef`。
- 同一個 scope 可以宣告同一個 structure 多次，但只能定義一次。
- 型別宣告沒有 linkage，不能加 `static` 或 `extern`。

定義出現之後，型別才變成 complete：

```c
struct s;              // ① 起：struct s 是 incomplete
struct s *ptr = 0;     // 合法：指標大小已知
struct s {
	int a;
	int b;
};                     // ② 起：struct s 是 complete
struct s x = {0, 0};   // 合法
```

### 2.2 Tag 的 scope 與 shadowing

Structure tag 跟變數名稱一樣有 scope：file scope 宣告的 tag 到檔案結尾都看得到，block scope 宣告的到 block 結尾。同一個 scope 的同名 tag 一定是同一個型別；不同 scope 的同名 tag 是不同型別，內層會 shadow 外層：

```c
struct s { int a; };                 // 4 bytes

int main(void) {
	sizeof (struct s);               // 4：外層 struct s
	struct s { long l; };
	sizeof (struct s);               // 8：內層 struct s
}
```

Tag 被 shadow 之後，舊型別的變數還是能存取成員，只是不能再用這個 tag 寫出舊型別：

```c
struct shadow { int x; };
struct shadow outer;
outer.x = 2;
{
	struct shadow { int y; };
	struct shadow inner;
	inner.y = 3;
	return outer.x + inner.y;        // 合法：outer 仍是舊型別
}
```

所以 identifier resolution 要像處理變數一樣，把每個 tag 換成唯一 ID。

### 2.3 成員的限制

- 成員可以是任何 **complete** 型別：基本型別、陣列、指標、其他 structure。
- 成員不能是 incomplete 型別，所以 structure 不能包含自己；但可以包含指向自己的指標：

```c
struct linked_list_node {    // 這行之後 tag 已可見，但型別 incomplete
	int val;
	struct linked_list_node *next;   // 合法：指標永遠 complete
};                           // 這裡之後型別 complete
```

- 成員不能是函式。Parser 要拒絕成員宣告裡的函式 declarator，例如 `struct s { int foo(void); };`。

### 2.4 三個獨立的 namespace

| Namespace | 內容 | 例子 |
|---|---|---|
| 一般識別字 | 函式、變數 | `int s;` |
| Structure tag | `struct` 後的名字 | `struct s` |
| 每個 structure 的成員 | 各自獨立 | `struct s { int s; };` 合法 |

`struct` 關鍵字讓編譯器知道後面是 tag；`.` 與 `->` 右邊的名字由左運算元的型別決定屬於哪個 structure。同一個 structure 裡的兩個成員不能同名，不同 structure 的成員可以同名。

### 2.5 本書不實作的宣告形式

本書要求**每個宣告只宣告一個函式、變數或型別**，所以拒絕以下 C 標準允許的寫法：

| 寫法 | 例子 | 本書的處理 |
|---|---|---|
| 定義型別同時宣告變數 | `struct s { int m; } x;` | 拒絕 |
| 用到時隱式宣告 incomplete 型別 | `struct s *f(void);`（前面沒宣告 `struct s`） | 拒絕，要先寫 `struct s;` |
| 巢狀宣告 structure | `struct outer { struct inner { int a; } i; };` | 拒絕 |
| 沒有 tag 的 structure | `struct { int a; } x;` | 拒絕 |
| 沒有名字的成員、bit-field | `int : 3;` | 不支援 |

---

## 3. 操作 structure

### 3.1 成員存取與 lvalue

```c
struct s var;
long l = var.member1;        // . 存取成員
struct s *ptr = &var;
long l2 = ptr->member1;      // -> 透過指標存取，等同 (*ptr).member1
```

`.` 與 `->` 只能用在 complete 的 structure 型別上。

| 運算式 | 是不是 lvalue |
|---|---|
| `ptr->member` | 永遠是，因為 `->` 等於解參考指標 |
| `var.member` | 跟 `var` 一樣：`var` 是 lvalue，成員就是 |
| `return_struct().member` | 不是，函式呼叫的結果不是 lvalue |

```c
ptr->member2 = 2.0;              // 合法
var.member2 = 2.0;               // 合法
return_struct().member2 = 2.0;   // 不合法
```

### 3.2 跟陣列不同：structure 不 decay

Structure 跟陣列一樣是 aggregate type，但**不會轉成指標**，所以可以：

- 整個賦值：`foo = bar;`
- 當作函式參數與回傳值
- 出現在條件運算式的兩個分支（兩邊必須是**同一個** structure 型別）
- 取 `sizeof`、cast 成 `void`、取位址（若是 lvalue）

不能 cast 成 structure，也不能從 structure cast 成別的型別。

### 3.3 兩種初始化

```c
struct s var = return_struct();          // 用同型別的運算式

struct example {
	int member1;
	double member2;
	char array[3];
};
struct example var = {1, 2.0, {'a', 'b', 'c'}};   // compound initializer，依序初始化成員
```

Structure 與陣列的 compound initializer 語法相同，可以巢狀組合出 structure 陣列、內含陣列的 structure 等。本書不實作 designated initializer（`.member = 1`）。

---

## 4. 記憶體佈局

規則來自 C 標準與 System V ABI，必須照 ABI 排，才能跟其他編譯器編出的程式互通：

1. 成員依宣告順序排列，**第一個成員的位址等於整個 structure 的位址**。
2. 其餘每個成員放在「下一個符合其對齊的位址」，中間補 padding。
3. Structure 的對齊 = 成員中最嚴格的對齊。
4. Structure 的大小要是自身對齊的倍數，所以結尾可能也要補 padding。

以 `struct example` 為例：

```text
byte    0–3       4–7        8–15       16  17  18   19–23
      member1  <padding>   member2   [0] [1] [2]  <padding>
       int       4 bytes    double     array        5 bytes
```

| 成員 | 大小 | 對齊 | offset |
|---|---|---|---|
| `member1` | 4 | 4 | 0 |
| `member2` | 8 | 8 | 8（4 要進位到 8） |
| `array` | 3 | 1 | 16 |
| 整體 | 24 | 8 | 19 進位到 24 |

結尾 padding 保證 structure 陣列裡每個元素都對齊：第一個元素 8-byte 對齊、每個 24 bytes，後面的元素也都 8-byte 對齊。

---

## 5. Lexer 與 parser

### 5.1 Lexer：三個新 token

| Token | 意義 |
|---|---|
| `struct` | 關鍵字 |
| `.` | 成員存取運算子 |
| `->` | 透過指標存取成員 |

`.` 後面接**非數字**才是 `.` token。後面接數字時，要當作浮點常數去比對；比對失敗就是 lexer error。例如 `.100u` 要報錯，不能拆成 `.` 加 `100u`。

### 5.2 AST 的修改

```text
declaration        = FunDecl(...) | VarDecl(...) | StructDecl(struct_declaration)
struct_declaration = (identifier tag, member_declaration* members)   // members 空 = incomplete 宣告
member_declaration = (identifier member_name, type member_type)
type               = ... | Structure(identifier tag)
exp                = ... | Dot(exp structure, identifier member)
                         | Arrow(exp pointer, identifier member)
```

### 5.3 Grammar

```text
<declaration>        ::= <variable-declaration> | <function-declaration> | <struct-declaration>
<struct-declaration> ::= "struct" <identifier> [ "{" { <member-declaration> }+ "}" ] ";"
<member-declaration> ::= { <type-specifier> }+ <declarator> ";"
<type-specifier>     ::= "int" | "long" | ... | "void" | "struct" <identifier>
<postfix-exp>        ::= <primary-exp> { <postfix-op> }
<postfix-op>         ::= "[" <exp> "]" | "." <identifier> | "->" <identifier>
```

- 有大括號時至少要一個成員。
- 成員宣告不能有 initializer 或 storage class，也不能是函式 declarator（grammar 允許，parser 要另外拒絕）。
- `struct <identifier>` 是兩個 token 組成的 type specifier，不能跟其他 type specifier 組合，但可以加指標、陣列、函式 declarator。
- `.`、`->` 跟第 15 章的 `[]` 一起放進 `<postfix-op>`，優先順序高於所有前綴運算子。

---

## 6. Identifier resolution：解析 structure tag

### 6.1 Structure tag map

另開一張 map，跟變數的 identifier map 分開（不同 namespace）。每個 entry 記：

| 欄位 | 意義 |
|---|---|
| `new_tag` | 換成的唯一 ID |
| `from_current_scope` | 是否在目前 scope 宣告 |

Tag 沒有 linkage，所以不記 `has_linkage`。進入新 scope 時，跟 identifier map 一樣複製一份，把 `from_current_scope` 全設成 False。

### 6.2 `resolve_type`

把 type specifier 裡的 tag 遞迴換掉：

```text
resolve_type(t, structure_map):
    Structure(tag)  → tag 在 map 中 ? Structure(map[tag].new_tag) : fail("undeclared structure type")
    Pointer / Array / FunType → 遞迴處理內部型別
    其他            → 原樣回傳
```

所有出現 type specifier 的地方都要跑：函式與變數宣告、cast、`sizeof`、成員宣告。

### 6.3 `resolve_structure_declaration`

```text
prev = structure_map.get(decl.tag)
if prev 不存在 或 prev 不在目前 scope:
    unique_tag = make_temporary()                    // 新型別
    structure_map.add(decl.tag, (unique_tag, from_current_scope=True))
else:
    unique_tag = prev.new_tag                        // 同 scope 重複宣告 = 同一型別
對每個成員呼叫 resolve_type
回傳 (unique_tag, 處理後的成員)
```

重點：

- **先把 tag 加進 map，再處理成員**，所以 `struct node { struct node *next; }` 能找到自己。
- 成員名稱**不改名**。變數要改名是因為全部放進同一張 symbol table；成員各自放在自己 structure 的成員列表，不會衝突。
- `Dot`、`Arrow` 在 `resolve_exp` 裡照一般運算式遞迴處理。

測試裡有一題專門考這一步：

```c
struct s;
struct s *ptr1 = 0;
int main(void) {
	struct s;            // 內層新的 struct s
	struct s *ptr2 = 0;
	return ptr1 == ptr2; // type checker 要拒絕：兩個指標指向不同型別
}
```

只有 identifier resolution 給兩個 `struct s` 不同 ID，type checker 才看得出它們是不同型別。

---

## 7. Type checker

### 7.1 Type table

```text
struct_entry = StructEntry(int alignment, int size, member_entry* members)
member_entry = MemberEntry(identifier member_name, type member_type, int offset)
```

- Key 是上一階段產生的唯一 tag。
- 成員要能**依名字查**，也要能**依順序走訪**。
- 跟 symbol table 一樣是全域的，後面 TACKY 與 assembly 階段都會查。

### 7.2 填 type table

沒有成員列表的宣告直接略過（它不是 incomplete 宣告，就是對已定義型別的重複宣告）。有成員列表時先驗證：

1. Tag 不在 type table 裡；在的話代表同一 scope 重複定義。
2. 成員名稱不重複。
3. 成員型別是 complete，陣列成員的元素型別也是 complete。

再計算佈局：

```text
size = 0; align = 1
for member in members:
    a      = alignment(member.type)
    offset = round_up(size, a)
    記錄 MemberEntry(name, type, offset)
    align  = max(align, a)
    size   = offset + size(member.type)
size = round_up(size, align)            // 結尾 padding
type_table.add(tag, StructEntry(align, size, entries))
```

### 7.3 輔助函式的變化

| 函式 | 改動 |
|---|---|
| `is_scalar` | `Structure` → False |
| `is_complete` | `Structure(tag)` → tag 在 type table 中才是 True |
| `alignment` / `size` | `Structure` 查 type table；`Array` 遞迴看元素 |
| `convert_by_assignment` | 不用改：型別相同才放行，其他涉及 structure 的轉換都會失敗 |

`is_complete` 查的是**目前這一點**的 type table，所以同一個 structure 可能先 incomplete、後 complete：

```c
struct s;
struct t { struct s member; };   // 錯：此時 struct s 不在 type table
struct s { int a; int b; };
```

注意 `alignment` 算的是**型別**的對齊。第 15 章「16 bytes 以上的陣列**變數**要 16-byte 對齊」是變數層級的規則，要用另一個函式處理。

### 7.4 Incomplete structure 的限制

**宣告**：

| 情況 | 處理 |
|---|---|
| 函式宣告的參數或回傳型別是 incomplete structure | 接受 |
| 函式**定義**的參數或回傳型別是 incomplete structure | 拒絕 |
| `extern` 且沒有 initializer 的變數 | 接受 |
| 其他變數宣告（含 tentative definition） | 拒絕（比 C 標準嚴格） |

**運算式**：incomplete structure 只能用在兩個地方：

```c
extern struct s my_incomplete_struct;
struct s *ptr = &my_incomplete_struct;   // 取位址
struct s *another_ptr = &*ptr;           // 解參考後立刻取位址
```

其他一律拒絕，包括 `(void) my_incomplete_struct;` 與 `*ptr;`。

做法是在 `typecheck_and_convert` 加一條：

```text
typecheck_and_convert(e):
    typed_e = typecheck_exp(e)
    match get_type(typed_e):
        Array(...)     → 轉成指標（第 15 章）
        Structure(tag) → tag 不在 type table 就 fail("Invalid use of incomplete structure type")
        _              → 原樣回傳
```

`typecheck_and_convert` 處理所有運算式，只有三個例外：static initializer、`SizeOf` 的運算元、`AddrOf` 的運算元。所以：

- `AddrOf`：允許 incomplete structure。
- `SizeOf`：第 17 章已拒絕所有 incomplete 型別。
- 其他位置：由這條新規則拒絕。

`void` 運算式不受這條規則影響，因為 void 在好幾個地方合法，incomplete structure 不行。

### 7.5 `.` 與 `->` 的型別檢查

```text
Dot(structure, member):
    typed = typecheck_and_convert(structure)       // incomplete 會在這裡被擋下
    get_type(typed) 必須是 Structure(tag)，否則 fail
    在 type_table[tag] 找 member，找不到就 fail
    結果型別 = 該成員的型別

Arrow(pointer, member):
    同上，但第一個運算元要是 Pointer(Structure(tag))
```

### 7.6 Lvalue 與非 lvalue 陣列

`is_lvalue` 要加兩條：`Arrow` 永遠是 lvalue；`Dot` 要遞迴看第一個運算元。

這樣會出現「不是 lvalue 的陣列」：

```c
struct s { int arr[3]; };
struct s f(void);

int *p[3] = &(f().arr);   // 錯：明確對非 lvalue 取位址
return f().arr[0];        // 合法：陣列仍會 decay，隱式取位址
```

C 標準 6.2.4 第 8 段說，這種運算式指向一個 **temporary lifetime** 物件，生命期在包含它的完整運算式結束時結束。所以 `int *q = f().arr; return q[0];` 是 undefined behavior。

### 7.7 條件運算式

兩個分支都是 structure 時，必須是**同一個** structure 型別。比較的是 tag，不是成員內容。只有一邊是 structure 就拒絕。

### 7.8 非 static 的 compound initializer

```text
typecheck_init(Structure(tag), CompoundInit(list)):
    members = type_table[tag].members
    list 比成員多 → fail("Too many elements in structure initializer")
    每個元素對應的成員型別遞迴 typecheck_init
    不足的成員補 zero_initializer(成員型別)
```

`zero_initializer` 也要支援 structure：對每個成員型別遞迴，包成 `CompoundInit`。

### 7.9 Static structure 的初始值

跟陣列一樣存成 `static_init` 列表，但**要連 padding 一起初始化成零**（C 標準要求）：

```c
struct example var = {1, 2.0, {'a', 'b', 'c'}};   // static
```

```text
Initial([IntInit(1),
         ZeroInit(4),        // member1 與 member2 之間的 padding
         DoubleInit(2.0),
         CharInit(97), CharInit(98), CharInit(99),
         ZeroInit(5)])       // 結尾 padding
```

演算法：

```text
current_offset = 0
for (init, member) in zip(list, members):
    if member.offset != current_offset: 補 ZeroInit(member.offset - current_offset)
    遞迴產生這個成員的 static_init
    current_offset = member.offset + size(member.type)
if size != current_offset: 補 ZeroInit(size - current_offset)   // 未初始化的成員 + 結尾 padding
```

TACKY 沒有 structure 常數，所以用 `SingleInit` 初始化 static structure 是型別錯誤。

---

## 8. TACKY generation

### 8.1 新指令 `CopyFromOffset`

```text
CopyFromOffset(identifier src, int offset, val dst)   // 從 aggregate 變數 src 的 offset 處複製到 dst
CopyToOffset(val src, identifier dst, int offset)     // 第 15 章已有
```

Structure 變數就是一般的 TACKY `Var`。`Copy`、`Load`、`Store`、`Return`、`FunCall` 都能直接搬整個 structure，不用改。`StructDecl` 在這一階段丟掉。

### 8.2 要產生哪些指令

物件原本有三種用法：lvalue conversion、賦值、取位址。Structure 多了第四種：存取成員；成員本身也是物件，四種用法都能再套一次。

| 原始碼 | TACKY |
|---|---|
| `s.m`（讀） | `result = CopyFromOffset(s, offset_m)` |
| `s.m = right` | `CopyToOffset(right, s, offset_m)` |
| `&s.m` | `result = GetAddress(s)`；`result = AddPtr(result, offset_m, scale=1)` |
| `ptr->i = 1` | `p = AddPtr(ptr, offset_i, scale=1)`；`Store(1, p)` |

巢狀成員把 offset 相加。例如：

```c
struct inner { char c; int i; };                 // i 的 offset 是 4
struct outer { int member1; struct inner member2; };   // member2 的 offset 是 4
```

讀 `my_struct.member2.i` 只要一條 `CopyFromOffset("my_struct", 8)`。

### 8.3 `exp_result` 加上 `SubObject`

```text
exp_result = PlainOperand(val)
           | DereferencedPointer(val)
           | SubObject(identifier base, int offset)   // base 是 aggregate 物件，不是指標
```

`Dot` 先處理第一個運算元，**不做** lvalue conversion，再依結果分三種情況：

| 內層結果 | `Dot` 的結果 |
|---|---|
| `PlainOperand(Var(v))` | `SubObject(v, member_offset)` |
| `SubObject(base, off)` | `SubObject(base, off + member_offset)` |
| `DereferencedPointer(ptr)` | `p = AddPtr(ptr, member_offset, 1)`，回傳 `DereferencedPointer(p)` |

內層結果不可能是常數，因為 TACKY 沒有 structure 常數。

`SubObject` 的三種用法：

| 用法 | 指令 |
|---|---|
| lvalue conversion | `dst = CopyFromOffset(base, offset)` |
| 賦值的左邊 | `CopyToOffset(rval, base, offset)` |
| `AddrOf` | `dst = GetAddress(base)`；`dst = AddPtr(dst, offset, scale=1)` |

`Arrow`：先求值並 lvalue convert 指標，`AddPtr` 加上成員 offset，回傳 `DereferencedPointer`。後續處理沿用第 14 章的邏輯。

可選的最佳化：第一個成員 offset 是 0，`Dot`、`AddrOf`、`Arrow` 都可以省掉 `AddPtr`。

### 8.4 Compound initializer

```text
compound_initializer_to_tacky(var_name, offset, init):
    SingleInit(String) 且目標是陣列 → 第 16 章的做法
    SingleInit(e)                   → v = 求值 e；CopyToOffset(v, var_name, offset)
    CompoundInit 且目標是 Structure → 每個成員遞迴，offset + member.offset
    CompoundInit 且目標是 Array     → 第 15 章的做法
```

最上層呼叫時 offset 是 0。即使 `SingleInit` 的值是整個 structure，也只要一條 `CopyToOffset`。

這裡跟 C 標準有一點差距：非 static structure 的 padding 不初始化，測試也不檢查。（C23 加入 `{}` 空 initializer，會把整個物件連 padding 清成零。）

---

## 9. System V 呼叫慣例中的 structure

### 9.1 三種類別

| 類別 | 傳遞方式 | 已有的例子 |
|---|---|---|
| INTEGER | 一般暫存器 | 整數、字元、指標 |
| SSE | XMM 暫存器 | `double` |
| MEMORY | 記憶體 | 本章新增，用於大型 structure |

### 9.2 切成 eightbyte 再分類

把 structure 切成 8-byte 一塊的 **eightbyte**；最後一塊可能不足 8 bytes。分類只看每塊裡有哪些**純量**，不看巢狀結構怎麼包：

```c
struct inner { int i; char ch2; };
struct nested_ints { char ch1; struct inner nested; };
// 在分類演算法眼中等同 struct { char c; int i; char a; }
```

簡化後的規則（本書不支援 `float` 與 union，所以比完整 ABI 簡單）：

| 大小 | 分類 |
|---|---|
| > 16 bytes | 每個 eightbyte 都是 MEMORY |
| ≤ 16 bytes | 含 `double` 的 eightbyte 是 SSE，其他是 INTEGER |

| 型別 | 大小 | 類別 |
|---|---|---|
| `struct { int i; int i2; }` | 8 | `[INTEGER]` |
| `struct { double array[1]; }` | 8 | `[SSE]` |
| `struct { double d; char c; }` | 16 | `[SSE, INTEGER]` |
| `struct { int i; char arr[8]; }` | 12 | `[INTEGER, INTEGER]` |
| `struct { int i; double d; char arr[10]; }` | 32 | `[MEMORY × 4]` |

### 9.3 傳參數

- 一或兩個 eightbyte：每塊放進該類別的下一個可用暫存器。
- **剩下的暫存器不夠放整個 structure 時，整個 structure 推上堆疊**；之後的參數照樣可以用剩下的暫存器。
- MEMORY 類別一律推上堆疊。
- 推堆疊時**從後往前推**，才能保持記憶體中的佈局。

```c
struct two_eightbytes { double d; char c; };
void pass_struct(struct two_eightbytes param);
// x 在 -16(%rbp)
```

```asm
movsd -16(%rbp), %xmm0     # 第一個 eightbyte：SSE
movq  -8(%rbp), %rdi       # 第二個 eightbyte：INTEGER
call  pass_struct
```

```c
struct two_longs { long a; long b; };
void a_bunch_of_arguments(int i0, int i1, int i2, int i3, int i4,
                          struct two_longs param, int i5);
a_bunch_of_arguments(0, 1, 2, 3, 4, arg, 5);   // arg 是 static 變數
```

```asm
movl $0, %edi
movl $1, %esi
movl $2, %edx
movl $3, %ecx
movl $4, %r8d
movl $5, %r9d              # 只剩 R9，放不下 param 的兩個 eightbyte，但 i5 放得下
pushq arg+8(%rip)          # 先推第二個 eightbyte
pushq arg(%rip)            # 再推第一個
call a_bunch_of_arguments
```

`arg+8(%rip)` 是新語法：label 往後 8 bytes 的位址。Callee 建好 stack frame 後在 `16(%rbp)` 找到 `arg.a`，`24(%rbp)` 是 `arg.b`。

### 9.4 回傳值

| 情況 | 回傳方式 |
|---|---|
| 一個 INTEGER eightbyte | RAX |
| 一個 SSE eightbyte | XMM0 |
| 兩個 eightbyte | 依類別各取下一個：INTEGER 用 RAX、**RDX**；SSE 用 XMM0、**XMM1** |
| MEMORY | 見下 |

例如 `[SSE, INTEGER]` 用 XMM0 + RAX；`[SSE, SSE]` 用 XMM0 + XMM1；`[INTEGER, INTEGER]` 用 RAX + RDX。

**MEMORY 類別的回傳**：

1. Caller 配置放回傳值的空間，把位址放在 RDI，當作隱藏的第一個整數參數。
2. 真正的整數參數改從 RSI 開始。
3. Callee 把回傳值複製到 RDI 指的位置，再把這個位址放進 RAX。

```c
struct large_struct { long array[3]; };              // 24 bytes → MEMORY
struct large_struct caller_result = return_a_struct(10);
```

```asm
# caller
leaq -24(%rbp), %rdi       # 回傳值的目的地
movq $10, %rsi             # 第一個參數改用 RSI
call return_a_struct

# callee 回傳時
movq -24(%rbp), %r10
movq %r10, (%rdi)
movq -16(%rbp), %r10
movq %r10, 8(%rdi)
movq -8(%rbp), %r10
movq %r10, 16(%rdi)
movq %rdi, %rax            # ABI 要求 RAX 帶回這個位址
```

ABI 要求回傳空間不能跟 callee 透過其他名字看得到的資料重疊。例如 `var = foo(1, 2, &var)` 不能直接把 `&var` 當回傳空間。我們的 TACKY 每次函式呼叫都產生新的暫存變數存結果，所以不會遇到這個問題。

---

## 10. Assembly generation

### 10.1 Assembly AST 的修改

```text
operand         = ... | Data(identifier, int)     // 新增 offset，可表示 arg+8(%rip)
binary_operator = ... | Shl | ShrTwoOp            // 左移與兩運算元版的邏輯右移
```

- Structure 型別轉成 `ByteArray(size, alignment)`，數值查 type table。
- Structure 型別的 TACKY 變數轉成 `PseudoMem`，跟陣列一樣永遠放記憶體（第三部分做暫存器配置時也一樣）。
- Incomplete structure 型別的 `extern` 變數也轉成 `PseudoMem`，backend symbol table 給一個不會用到的假型別。

### 10.2 複製 structure：`copy_bytes`

不用管成員型別，只要搬正確的位元組數：先 8 bytes 一次，剩不到 8 再 4 bytes 一次，剩不到 4 再 1 byte 一次（AST 不支援 2-byte `mov`）。

```text
Copy(Var("a"), Var("b"))   // 20-byte structure
→ Mov(Quadword, PseudoMem("a", 0),  PseudoMem("b", 0))
  Mov(Quadword, PseudoMem("a", 8),  PseudoMem("b", 8))
  Mov(Longword, PseudoMem("a", 16), PseudoMem("b", 16))

Load(Var("ptr"), Var("y"))  // 6-byte structure
→ Mov(Quadword, Pseudo("ptr"), Reg(AX))
  Mov(Longword, Memory(AX, 0), PseudoMem("y", 0))
  Mov(Byte,     Memory(AX, 4), PseudoMem("y", 4))
  Mov(Byte,     Memory(AX, 5), PseudoMem("y", 5))
```

建議寫一個 `copy_bytes(from, to, count)`，同時用來實作 `Copy`、`Load`、`Store`、`CopyToOffset`、`CopyFromOffset` 五種複製指令，以及記憶體中的參數與回傳值。記憶體到記憶體的 `mov` 留給 fix-up pass 改寫。

### 10.3 分類用的輔助函式

**`classify_structure`**：

```text
size > 16                    → [MEMORY, ...]，每 8 bytes 一個
scalar_types = 攤平成員後的純量型別列表
8 < size ≤ 16                → 只看第一個與最後一個純量是否為 Double
                                [SSE|INTEGER, SSE|INTEGER]
size ≤ 8                     → 第一個純量是 Double ? [SSE] : [INTEGER]
```

大小在 8 到 16 bytes 時，`double` 必定完整佔一個 eightbyte，所以只看頭尾兩個純量就夠了。可以依 tag 快取分類結果。

**`classify_parameters(values, return_in_memory)`**：

- `return_in_memory` 為真時，一般暫存器只剩 5 個。
- Structure 參數先試著把每個 eightbyte 暫時分到 `tentative_ints` / `tentative_doubles`，**兩邊都放得下才確定**；否則每個 eightbyte 都放進 `stack_args`。

**`get_eightbyte_type(offset, struct_size)`**：

| 剩餘 bytes | 組語型別 |
|---|---|
| ≥ 8 | `Quadword` |
| 4 | `Longword` |
| 1 | `Byte` |
| 其他（2、3、5、6、7） | `ByteArray(n, 8)`，不規則大小 |

不規則大小不能用一條 `mov` 搬，否則會讀超過結尾，可能觸發記憶體存取違規（第 9 章談過同樣的問題）。這個函式不看類別，因為它只用在一般暫存器與堆疊。

**`classify_return_value(retval)`** 回傳 `(int_retvals, double_retvals, return_in_memory)`：

| 回傳值 | 結果 |
|---|---|
| `double` | `([], [op], False)` |
| 其他純量 | `([(t, op)], [], False)` |
| MEMORY structure | `([], [], True)` |
| 其他 structure | 依各 eightbyte 類別分到兩個列表，`False` |

它的用途是讓純量與 structure 的回傳值變成相同形狀，後面就能統一處理。

### 10.4 Caller 端：`FunCall`

1. 有 `dst` 時呼叫 `classify_return_value`。如果走記憶體，`Lea(dst, Reg(DI))`，整數參數從 RSI 開始。
2. `classify_parameters(args, return_in_memory)`。
3. 暫存器參數：`ByteArray` 用 `copy_bytes_to_reg`，其他一條 `Mov`。
4. 堆疊參數（反向）：`ByteArray` 先 `subq $8, %rsp` 再 `copy_bytes` 到 `(%rsp)`；ABI 為每個 eightbyte 保留完整的 8-byte slot。其他型別照舊。
5. `Call`、釋放堆疊。
6. 回傳值不走記憶體時，從 RAX/RDX 取整數部分（`ByteArray` 用 `copy_bytes_from_reg`），從 XMM0/XMM1 取 double 部分。走記憶體時什麼都不用做，callee 已經寫好了。

### 10.5 把不規則大小的 eightbyte 搬進、搬出暫存器

一般暫存器只有最低 byte 有別名（DIL、AL 等）可以單獨存取，所以用移位一次搬一個 byte。

**搬進暫存器**（`copy_bytes_to_reg`）：從最後一個 byte 開始，每搬一個就左移 8 bits：

```asm
movb x+2(%rip), %dil
shlq $8, %rdi
movb x+1(%rip), %dil
shlq $8, %rdi
movb x(%rip), %dil         # RDI = 0x030201（x 的位元組是 01 02 03）
```

x86-64 是 little-endian：暫存器最低的 byte 對應最低的記憶體位址，所以**左移等於把 byte 移往較高的位址**。

**搬出暫存器**（`copy_bytes_from_reg`）：從第一個 byte 開始，每搬一個就右移 8 bits：

```asm
movb %dil, -4(%rbp)
shrq $8, %rdi
movb %dil, -3(%rbp)
shrq $8, %rdi
movb %dil, -2(%rbp)
```

我們一次搬 1 byte，但其他編譯器編出的程式可能在安全時一次搬 4 或 8 bytes。

### 10.6 Callee 端：參數與 `Return`

**`set_up_parameters(params, return_in_memory)`**：

- 走記憶體回傳時，先 `Mov(Quadword, Reg(DI), Memory(BP, -8))` 把回傳位址存到 `-8(%rbp)`，整數參數從 RSI 開始。
- 暫存器參數：`ByteArray` 用 `copy_bytes_from_reg`，其他一條 `Mov`。
- 堆疊參數：從 `16(%rbp)` 起每 8 bytes 一個，`ByteArray` 用 `copy_bytes`。

**`Return(val)`**：

| 情況 | 指令 |
|---|---|
| 沒有值 | `Ret` |
| 走記憶體 | `Mov(Quadword, Memory(BP, -8), Reg(AX))`，再 `copy_bytes` 到 `Memory(AX, 0)`，然後 `Ret` |
| 走暫存器 | 整數部分搬進 RAX、RDX（`ByteArray` 用 `copy_bytes_to_reg`），double 部分搬進 XMM0、XMM1，然後 `Ret` |

### 10.7 Backend symbol table 與 pseudo replacement

```text
asm_symtab_entry = ObjEntry(assembly_type, bool is_static, bool is_constant)
                 | FunEntry(bool defined, bool return_on_stack)
```

- `return_on_stack`：函式回傳值走記憶體時為 True。回傳型別是 incomplete structure 的函式（只宣告，不定義也不呼叫）設 False 即可，這個值不會用到。
- Pseudo replacement 兩個改動：
  1. `PseudoMem("v", 10)` 若 `v` 是 static，轉成 `Data("v", 10)`。
  2. `return_on_stack` 的函式保留 `-8(%rbp)` 給回傳位址，pseudo 從更低的位址開始配置（例如第一個 `Longword` 放在 `-12(%rbp)`）。
- Instruction fix-up 不用改：`shl` / `shr` 的來源永遠是立即值 8，目的地永遠是暫存器。

---

## 11. Code emission

| 項目 | 輸出 |
|---|---|
| `Data(identifier, int)` | `<identifier>+<int>(%rip)`；offset 為 0 時可省略 |
| `Shl` | `shl` 加大小後綴 |
| `ShrTwoOp` | `shr` 加大小後綴 |

現有的 `Data` 運算元（浮點常數、`-0.0`、`DoubleToUInt` 的上界）offset 都是 0。

---

## 12. 本章範圍與 lemon_cc 的後續改動

### 12.1 本書這一章的範圍

| 功能 | 處理方式 |
|---|---|
| structure 宣告、定義、shadowing | 本章加入 |
| `.`、`->`、structure 賦值、條件運算式 | 本章加入 |
| structure 當參數與回傳值 | 本章加入，依 System V ABI |
| static structure 的 padding | 初始化為零 |
| 非 static structure 的 padding | 不初始化（與標準略有差異） |
| 定義型別同時宣告變數、巢狀宣告、匿名 structure | 拒絕 |
| 隱式宣告 incomplete structure | 拒絕，必須先宣告 |
| 不完整型別的 tentative definition | 拒絕（比標準嚴格） |
| bit-field、designated initializer、`float` | 不支援 |
| union | extra credit（`--union`） |

### 12.2 接到目前專案時要改哪些地方

以下是依第 17 章架構整理的實作方向，實作時大致照這個表進行：

| 階段 | 要延伸的內容 |
|---|---|
| Lexer | `struct` 關鍵字；`.` 後面接非數字才是 `.` token；`->` |
| AST 與 parser | `StructDecl`、`Structure(tag)` 型別、`Dot` / `Arrow`、`<postfix-op>` 跟 `[]` 合併、拒絕成員的函式 declarator |
| Identifier resolution | 獨立的 structure tag map（`IdentifierMap` 之外另開一張）、`resolve_type`、`resolve_structure_declaration`、scope 複製 |
| Type checker | 全域 type table；`type_size`、`type_alignment`、`is_scalar`、`is_complete` 支援 `Structure`；`typecheck_and_convert` 擋 incomplete structure；`is_lvalue` 加 `Dot` / `Arrow`；條件運算式比對 tag；`zero_initializer` 與 compound initializer 支援 structure |
| Static initializer | `flatten_static_initializer` 要依成員 offset 插入 `ZeroInit` padding |
| TACKY | `CopyFromOffset`；`TackyLvalue` 目前只分 plain 與 deref，要加 `SubObject(base, offset)`；`Dot` / `Arrow` 與 compound initializer 的 offset 累加 |
| Assembly generation | `ByteArray` 支援 structure；`copy_bytes`；`classify_structure`、`get_eightbyte_type`、`classify_return_value`；`classify_parameters`、`convert_function_call`、參數設定、`Return` 支援 eightbyte 與隱藏的 RDI |
| Assembly AST 與輸出 | `AS_DATA` 加 offset；`Shl`、`ShrTwoOp`；backend symbol table 的 `return_on_stack`；pseudo replacement 保留 `-8(%rbp)` |

### 12.3 lemon_cc 實作與書上的差異

| 項目 | 書上 | lemon_cc |
|---|---|---|
| Structure tag map | 另開一張 map | 放進既有的 `IdentifierMap`，用 namespace 旗標區分，scope 複製沿用原本的程式 |
| 不規則大小的 eightbyte | 組語型別 `ByteArray(n, 8)` | `TypedOperand.irregular_size`，不新增組語型別 |
| `Shl`、`ShrTwoOp` | 新增兩個組語運算子 | 沿用既有的左移與邏輯右移（輸出 `sal`、`shr`；`sal` 與 `shl` 是同一條指令） |
| eightbyte 分類 | 只看第一個與最後一個純量 | 攤平所有純量並記下 offset，逐塊判斷；struct 與 union 共用 |
| 型別對齊 | 一個 `alignment` | 拆成 `type_alignment`（型別本身）與 `variable_alignment`（16 bytes 以上的陣列變數改成 16 對齊） |
| 陣列參數轉成指標 | parser | 移到 type checker，因為 parse 時 type table 還是空的，`struct s arr[3]` 參數會被誤判成 incomplete |
| `#include "file"` | 書附測試的標頭裡有 structure 定義 | lexer 依引用檔所在的目錄讀入標頭並就地 lex；`#include <...>` 與其他指令照舊略過。沒有 include guard，同一個標頭引入兩次會重複定義 |
| 走記憶體回傳但沒寫 `return` 的函式 | 未提 | `Return` 一律從 `-8(%rbp)` 載入 RAX，函式結尾自動補上的 `Return` 不會留下垃圾值 |

---

## 13. 用完整例子核對語意

```c
void *malloc(unsigned long size);
void free(void *ptr);

struct example { int member1; double member2; char array[3]; };
struct inner { char c; int i; };
struct outer { int member1; struct inner member2; };
struct node { int val; struct node *next; };

struct example global = {1, 2.0, {'a', 'b', 'c'}};

struct outer make_outer(int v) {             // 12 bytes：[INTEGER, INTEGER]，用 RAX + RDX 回傳
	struct outer o = {v, {'x', v * 2}};
	return o;
}

struct example twice(struct example e) {     // 24 bytes：MEMORY，參數推堆疊、回傳走 RDI
	e.member1 = e.member1 * 2;
	return e;
}

int main(void) {
	struct node *head = malloc(sizeof (struct node));
	head->val = 5;
	head->next = 0;
	struct outer o = make_outer(3);
	struct example copy = twice(global);
	int *p = &o.member2.i;                   // GetAddress + AddPtr(offset 8)
	*p = *p + 1;
	int result = (int) sizeof (struct example) + (int) sizeof (struct outer)
		+ head->val + o.member2.i + copy.member1 + (copy.array[2] - 'c');
	free(head);
	return result;
}
```

| 運算式 | 值 | 原因 |
|---|---|---|
| `sizeof (struct example)` | 24 | 19 bytes 資料與 padding，進位到 8 的倍數 |
| `sizeof (struct outer)` | 12 | `member2` 對齊 4、offset 4，`member2.i` 的 offset 是 8 |
| `head->val` | 5 | `->` 透過 `malloc` 回傳的指標寫入 |
| `o.member2.i` | 7 | `make_outer(3)` 設成 6，再透過 `p` 加 1 |
| `copy.member1` | 2 | `twice` 收到的是複本，`global` 不受影響 |
| `copy.array[2] - 'c'` | 0 | 成員陣列跟著整個 structure 一起複製 |
| `result` | 50 | 24 + 12 + 5 + 7 + 2 + 0 |

lemon_cc 沒有前處理器，會略過 `#include <...>`，所以本例自行宣告 `malloc` 與 `free`。此例用系統 GCC 13.3 以 `-std=c17 -Wall -Wextra -Werror -pedantic` 編譯，結束碼 50；用 lemon_cc 編譯，結束碼也是 50。第 17 章的 lemon_cc 則以 `Lexer Error: Invalid character '.'` 拒絕本例。

---

## 14. 實作後的驗證重點

書附測試工具的分階段命令：

```sh
~/writing-a-c-compiler-tests/test_compiler ./main --chapter 18 --stage lex
~/writing-a-c-compiler-tests/test_compiler ./main --chapter 18 --stage parse
~/writing-a-c-compiler-tests/test_compiler ./main --chapter 18 --stage validate
~/writing-a-c-compiler-tests/test_compiler ./main --chapter 18 --stage tacky
~/writing-a-c-compiler-tests/test_compiler ./main --chapter 18 --stage codegen
~/writing-a-c-compiler-tests/test_compiler ./main --chapter 18
~/writing-a-c-compiler-tests/test_compiler ./main --chapter 18 --union   # extra credit
```

| 目錄 | 內容 |
|---|---|
| `invalid_lex` | `.` 後接數字但不是合法浮點常數 |
| `invalid_struct_tags` | 使用未宣告的 tag，要在 identifier resolution 拒絕 |
| `invalid_types` | 重複定義、成員型別 incomplete、不存在的成員、不同 tag 的比較等 |
| `valid/no_structure_parameters` | 不含 structure 參數與回傳值的其他所有功能，先從這裡除錯 |
| `valid/no_structure_parameters/libraries` | 跨編譯單元傳 structure 指標、全域 structure 陣列，檢查大小、對齊與佈局 |
| `valid/parameters`（含 `libraries`） | structure 參數，不含 structure 回傳值 |
| `valid/params_and_returns`（含 `libraries`） | structure 參數與回傳值 |

建議依上表順序除錯。另外特別核對：

- `.100u` 是 lexer error，不是 `.` 加 `100u`。
- 內外兩個 `struct s` 拿到不同 ID；同一 scope 重複宣告拿到相同 ID。
- 自我參照的 structure 能通過，包含自己的 structure 要拒絕。
- `f().member = 3` 拒絕，`f().arr[0]` 接受，`&(f().arr)` 拒絕。
- `(void) incomplete_var;` 與 `*ptr_to_incomplete;` 拒絕，`&*ptr_to_incomplete` 接受。
- Static structure 的 `static_init` 列表含有內部與結尾的 `ZeroInit`。
- 巢狀 `a.b.c` 只產生一條 `CopyFromOffset`。
- 參數暫存器剩不夠時整個 structure 推堆疊，後面的純量參數仍用剩下的暫存器。
- 走記憶體回傳的函式：caller 用 `lea` 放 RDI，參數從 RSI 開始；callee 存 `-8(%rbp)`，回傳時把位址放進 RAX。
- 3、5、6、7 bytes 的 eightbyte 用 `shl` / `shr` 一次搬一個 byte，不讀超過結尾。

---

## 15. 速記重點

```text
struct s;                → incomplete 宣告；有成員列表才是定義
tag                      → 有 scope、可 shadow；identifier resolution 換成唯一 ID
成員名稱                 → 每個 structure 自己的 namespace，不改名
佈局                     → 依序、各自對齊；整體對齊 = 最嚴格成員；大小進位到對齊的倍數
type table               → tag → (alignment, size, [(name, type, offset)])
is_complete(Structure)   → tag 在 type table 中
incomplete structure     → 只能取位址（含 &*p）；函式定義與非 extern 變數拒絕
a.m 是 lvalue            ⇔ a 是 lvalue；p->m 永遠是 lvalue
TACKY                    → CopyFromOffset；exp_result 加 SubObject(base, offset)
static 初始值            → padding 用 ZeroInit 補滿
eightbyte 分類           → >16 bytes 全 MEMORY；否則含 double 是 SSE，其他 INTEGER
傳參數                   → 暫存器放不下整個 structure 就整個推堆疊（從後往前推）
回傳                     → RAX/RDX + XMM0/XMM1；MEMORY 時 RDI 是隱藏參數、RAX 帶回位址
不規則大小               → shl/shr 一次搬一個 byte
後端新增                 → Data(name, offset)、Shl、ShrTwoOp、return_on_stack、保留 -8(%rbp)
```

## 16. 參考資料

- Nora Sandler，《Writing a C Compiler》第 18 章，印刷頁 485–554。
- System V x86-64 ABI，3.2.3 節 Parameter Passing：<https://gitlab.com/x86-psABIs/x86-64-ABI>
- Agner Fog，*Calling conventions for different C++ compilers and operating systems*，7.1 節表 6、7：<https://www.agner.org/optimize/calling_conventions.pdf>
- [第十三章：浮點數](ch13-floating-point-numbers.md)，`classify_parameters` 與 XMM 參數傳遞。
- [第十四章：指標](ch14-pointers.md)，`DereferencedPointer` 與 lvalue 的三種用法。
- [第十五章：陣列與指標運算](ch15-arrays-and-pointer-arithmetic.md)，`CopyToOffset`、`ByteArray`、`PseudoMem` 與 `typecheck_and_convert`。
- [第十七章：支援動態記憶體配置](ch17-supporting-dynamic-memory-allocation.md)，`is_scalar`、`is_complete` 與 incomplete type 的限制。
