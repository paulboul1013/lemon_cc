# lemon_cc

依照《Writing a C Compiler》實作的 C 編譯器。這裡定義各階段共用的術語，實作細節寫在 `docs/chNN-*.md`。

## 物件與值

**Object（物件）**:
記憶體中存放值的位置，有固定的位址和可更新的內容。
_Avoid_: 變數（變數只是指向物件的一種名字）

**Lvalue**:
可能指向某個 object 的運算式，包括 `Var`、`Dereference`、`Subscript`、`String` 和 `Arrow`；`Dot` 只在它的 structure 運算元是 lvalue 時才是。陣列與字串字面值也可以是 lvalue，但不能整體賦值。
_Avoid_: 左值的值、可賦值的東西

**Lvalue conversion**:
使用 object 時，把它換成目前內容的動作。`=` 的左邊和 `&` 的運算元不做這個轉換。

**Referenced type**:
指標指向的型別，例如 `int *` 的 referenced type 是 `int`。
_Avoid_: 把它叫 basic type（basic type 是 specifier 決定的型別）

**Array-to-pointer decay（陣列轉指標）**:
陣列運算式轉成指向第一個元素之指標的隱式轉換，轉換結果不是 lvalue。顯式 `&` 的運算元保留陣列型別。
_Avoid_: 陣列就是指標、多維陣列轉成雙重指標

**Subscript（下標）**:
`a[i]` 的運算式節點，表示 `*(a + i)` 指到的物件。索引的單位是元素，不是 byte。

**Compound initializer（複合初始值）**:
初始化陣列或 structure 的大括號列表，每一項依序初始化一個元素或成員，元素本身是 aggregate 時使用巢狀列表。Union 的列表只初始化第一個成員。
_Avoid_: compound literal（另一種建立匿名物件的語法）

**Null pointer constant**:
值為 0 的整數常數字面值，例如 `0`、`0ul`。`0.0`、`10 - 10`、`(long)0` 都不算。
_Avoid_: null 指標（null 指標是值，這個詞指的是原始碼裡的常數）

## 宣告

**Basic type**:
宣告中由 specifiers 決定的型別，還沒套用任何 declarator 推導。

**Declarator**:
宣告裡 specifiers 以外的部分：要宣告的名字，加上要套用在 basic type 上的型別推導。

**Abstract declarator**:
沒有名字的 declarator，用在 cast 的型別裡。

## Structure 與 union

**Structure type**:
由 `struct` 或 `union` 宣告的型別，以 tag 識別；本專案的 structure type 同時涵蓋 struct 與 union，差別只在成員的 offset。
_Avoid_: record、object（object 是記憶體位置）

**Structure tag**:
`struct` 或 `union` 後面的名字。Tag 自成一個 namespace，有 scope、會被內層 shadow；identifier resolution 把每個 tag 換成唯一 ID。
_Avoid_: 型別名稱（那是 `typedef`，本書不支援）

**Member**:
structure type 裡有名字、有型別、有 byte offset 的欄位。每個 structure type 有自己的成員 namespace。
_Avoid_: field（標準用 member）

**Complete type / Incomplete type**:
知道大小的型別是 complete。`void` 永遠 incomplete；structure type 在定義出現之前是 incomplete，之後是 complete。
_Avoid_: 未定義型別

**Type table**:
唯一 tag 對應到 structure 的大小、對齊與成員列表的全域表。Tag 在表中，表示該 structure 在這一點已是 complete。
_Avoid_: symbol table（那張表記函式與變數）

**Subobject**:
aggregate object 裡從某個 byte offset 開始的部分，例如成員或陣列元素。TACKY 用 `CopyToOffset`、`CopyFromOffset` 存取。

**Eightbyte**:
System V 呼叫慣例把 structure 切成的 8-byte 區塊，最後一塊可能較短。每塊分為 INTEGER、SSE 或 MEMORY 類別，決定它走一般暫存器、XMM 暫存器還是記憶體。
_Avoid_: quadword（quadword 是運算元大小，不是分類單位）
