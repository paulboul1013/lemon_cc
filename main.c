#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <limits.h>
#include <errno.h>
#include <stdint.h>
#include <sys/wait.h>
#include <unistd.h>

//define Token type
typedef  enum{
    TOK_CHAR, TOK_CHAR_CONSTANT, TOK_STRING, TOK_INT, TOK_LONG, TOK_SIGNED, TOK_UNSIGNED, TOK_DOUBLE, TOK_VOID, TOK_RETURN,
    TOK_STATIC, TOK_EXTERN,

    TOK_IF,
    TOK_ELSE,
    TOK_GOTO,

    TOK_DO,
    TOK_WHILE,
    TOK_FOR,
    TOK_BREAK,
    TOK_CONTINUE,

    TOK_SWITCH,
    TOK_CASE,
    TOK_DEFAULT,
    TOK_SIZEOF,

    TOK_IDENTIFIER, TOK_CONSTANT, TOK_LONG_CONSTANT,
    TOK_UNSIGNED_CONSTANT, TOK_UNSIGNED_LONG_CONSTANT, TOK_DOUBLE_CONSTANT,
    TOK_LPAREN, TOK_RPAREN, TOK_LBRACE, TOK_RBRACE, TOK_LBRACKET, TOK_RBRACKET,
    TOK_SEMICOLON, 
    TOK_COMMA,
    
    TOK_QUESTION, //?
    TOK_COLON, //:
    
    TOK_EOF, 
    TOK_INVALID,

    TOK_NEGATION, // -
    TOK_COMPLEMENT, // ~
    TOK_DECREMENT, // --

    TOK_PLUS, //+
    TOK_MULT, //*
    TOK_DIV, // /
    TOK_REMAINDER, //%

    TOK_LOGICAL_NOT, //!
    TOK_AND, // &&
    TOK_OR, // ||
    TOK_EQ, // ==
    TOK_NEQ, // !=
    TOK_LT, // <
    TOK_GT, // >
    TOK_LTE, // <=
    TOK_GTE, // >=
    TOK_ASSIGN, // =

    TOK_INCREMENT, // ++
    TOK_XOR,// ^

     TOK_BITWISE_AND, // &
    TOK_BITWISE_OR,  // |

    TOK_LSHIFT, // <<
    TOK_RSHIFT, // >>

    TOK_PLUS_ASSIGN, // +=
    TOK_MINUS_ASSIGN, // -=
    TOK_MULT_ASSIGN, // *=
    TOK_DIV_ASSIGN, // /=
    TOK_REM_ASSIGN, // %=
    TOK_AND_ASSIGN, // &=
    TOK_OR_ASSIGN, // |=
    
    TOK_XOR_ASSIGN, // ^=
    TOK_LSHIFT_ASSIGN, // <<=
    TOK_RSHIFT_ASSIGN, // >>=

    TOK_STRUCT,
    TOK_UNION,
    TOK_DOT, // .
    TOK_ARROW, // ->
}TokenType;

typedef struct {
    TokenType type;
    char *value;
}Token;

typedef enum {
    TYPE_CHAR, TYPE_SCHAR, TYPE_UCHAR,
    TYPE_INT,
    TYPE_LONG,
    TYPE_UINT,
    TYPE_ULONG,
    TYPE_DOUBLE,
    TYPE_VOID,
    TYPE_POINTER,
    TYPE_ARRAY,
    TYPE_FUNCTION,
    TYPE_STRUCTURE //struct or union, identified by its tag
} TypeKind;

typedef struct Type {
    TypeKind kind;
    struct Type **params; //for TYPE_FUNCTION
    int param_count;
    struct Type *ret;
    struct Type *referenced; //pointer referenced type or array element
    unsigned long count; //TYPE_ARRAY
    char *tag; //TYPE_STRUCTURE: the source tag until identifier resolution, then the unique tag
    int is_union; //TYPE_STRUCTURE
} Type;

typedef struct {
    char *name;
    Type *type;
    int offset;
} MemberEntry;

typedef struct StructEntry {
    char *tag;
    int is_union;
    int size,alignment;
    MemberEntry *members;
    int member_count;
    int classified; //the eightbyte classification below is cached
    int in_memory;
    int class_count;
    int classes[2];
    struct StructEntry *next;
} StructEntry;

//a structure type is complete once its tag is in this table
static StructEntry *type_table=NULL;

StructEntry *type_table_find(const char *tag){
    for (StructEntry *e=type_table;e;e=e->next) if (strcmp(e->tag,tag)==0) return e;
    return NULL;
}

void type_table_add(StructEntry *entry){
    entry->next=type_table;
    type_table=entry;
}

MemberEntry *member_find(StructEntry *entry,const char *name){
    for (int i=0;i<entry->member_count;i++) if (strcmp(entry->members[i].name,name)==0) return &entry->members[i];
    return NULL;
}

//also the one rejection of an incomplete structure in an expression
static StructEntry *complete_struct_entry(Type *t){
    StructEntry *entry=type_table_find(t->tag);
    if (!entry){ fprintf(stderr,"Type Error: invalid use of incomplete structure type\n"); exit(1); }
    return entry;
}

Type *type_int(void){
    static Type t={.kind=TYPE_INT};
    return &t;
}

Type *type_long(void){
    static Type t={.kind=TYPE_LONG};
    return &t;
}

Type *type_uint(void){
    static Type t={.kind=TYPE_UINT};
    return &t;
}

Type *type_ulong(void){
    static Type t={.kind=TYPE_ULONG};
    return &t;
}

Type *type_double(void){
    static Type t={.kind=TYPE_DOUBLE};
    return &t;
}

Type *type_char(void){ static Type t={.kind=TYPE_CHAR}; return &t; }
Type *type_schar(void){ static Type t={.kind=TYPE_SCHAR}; return &t; }
Type *type_uchar(void){ static Type t={.kind=TYPE_UCHAR}; return &t; }
Type *type_void(void){ static Type t={.kind=TYPE_VOID}; return &t; }

int is_character_type(Type *t){
    return t->kind==TYPE_CHAR || t->kind==TYPE_SCHAR || t->kind==TYPE_UCHAR;
}

Type *integer_promotion(Type *t){ return is_character_type(t) ? type_int() : t; }

int type_size(Type *t){
    if (is_character_type(t)) return 1;
    if (t->kind==TYPE_STRUCTURE) return complete_struct_entry(t)->size;
    if (t->kind==TYPE_ARRAY){
        int element_size=type_size(t->referenced);
        if (t->count<=0 || t->count>(unsigned long)(INT_MAX/element_size)){
            fprintf(stderr,"Type Error: array object is too large\n");
            exit(1);
        }
        return (int)t->count*element_size;
    }
    return (t->kind==TYPE_LONG || t->kind==TYPE_ULONG || t->kind==TYPE_DOUBLE || t->kind==TYPE_POINTER) ? 8 : 4;
}

//alignment of the type itself; variable_alignment adds the rule for large array variables
int type_alignment(Type *t){
    if (t->kind==TYPE_ARRAY) return type_alignment(t->referenced);
    if (t->kind==TYPE_STRUCTURE) return complete_struct_entry(t)->alignment;
    return type_size(t);
}

//sizeof may name a type far larger than any object type_size accepts
unsigned long type_bytes(Type *t){
    if (t->kind==TYPE_ARRAY) return t->count*type_bytes(t->referenced);
    return (unsigned long)type_size(t);
}

int type_is_signed(Type *t){
    return t->kind==TYPE_CHAR || t->kind==TYPE_SCHAR || t->kind==TYPE_INT || t->kind==TYPE_LONG;
}

//wrap v to the range of t, keeping the bit pattern in a long
long convert_value(long v,Type *t){
    switch (t->kind){
        case TYPE_CHAR: case TYPE_SCHAR: return (signed char)v;
        case TYPE_UCHAR: return (unsigned char)v;
        case TYPE_INT: return (int)v;
        case TYPE_UINT: return (unsigned int)v;
        default: return v;
    }
}

Type *make_function_type(Type **params,int param_count,Type *ret){
    Type *t=calloc(1,sizeof(Type));
    t->kind=TYPE_FUNCTION;
    t->params=params;
    t->param_count=param_count;
    t->ret=ret;
    return t;
}

Type *make_pointer_type(Type *referenced){
    Type *t=calloc(1,sizeof(Type));
    t->kind=TYPE_POINTER;
    t->referenced=referenced;
    return t;
}

Type *make_structure_type(const char *tag,int is_union){
    Type *t=calloc(1,sizeof(Type));
    t->kind=TYPE_STRUCTURE; t->tag=strdup(tag); t->is_union=is_union;
    return t;
}

Type *make_array_type(Type *element,unsigned long count){
    Type *t=calloc(1,sizeof(Type));
    t->kind=TYPE_ARRAY; t->referenced=element; t->count=count;
    return t;
}

int type_equal(Type *a,Type *b){
    if (a->kind!=b->kind) return 0;
    if (a->kind==TYPE_ARRAY) return a->count==b->count && type_equal(a->referenced,b->referenced);
    if (a->kind==TYPE_POINTER) return type_equal(a->referenced,b->referenced);
    if (a->kind==TYPE_STRUCTURE) return strcmp(a->tag,b->tag)==0;
    if (a->kind!=TYPE_FUNCTION) return 1;

    if (a->param_count!=b->param_count) return 0;
    if (!type_equal(a->ret,b->ret)) return 0;
    for (int i=0;i<a->param_count;i++){
        if (!type_equal(a->params[i],b->params[i])) return 0;
    }
    return 1;
}

int is_scalar(Type *t){
    return t->kind!=TYPE_VOID && t->kind!=TYPE_ARRAY && t->kind!=TYPE_FUNCTION && t->kind!=TYPE_STRUCTURE;
}

//checks the type table as it stands at this point of type checking
int is_complete(Type *t){
    if (t->kind==TYPE_STRUCTURE) return type_table_find(t->tag)!=NULL;
    return t->kind!=TYPE_VOID;
}

int is_pointer_to_complete(Type *t){
    return t->kind==TYPE_POINTER && is_complete(t->referenced);
}

//an array of an incomplete type is illegal however deep it is nested
void validate_type_specifier(Type *t){
    switch (t->kind){
        case TYPE_ARRAY:
            if (!is_complete(t->referenced)){ fprintf(stderr,"Type Error: illegal array of incomplete type\n"); exit(1); }
            validate_type_specifier(t->referenced);
            return;
        case TYPE_POINTER:
            validate_type_specifier(t->referenced);
            return;
        case TYPE_FUNCTION:
            for (int i=0;i<t->param_count;i++) validate_type_specifier(t->params[i]);
            validate_type_specifier(t->ret);
            return;
        default:
            return;
    }
}

typedef enum {
    CONST_CHAR, CONST_UCHAR,
    CONST_INT,
    CONST_LONG,
    CONST_UINT,
    CONST_ULONG,
    CONST_DOUBLE
} ConstType;

typedef struct {
    ConstType type;
    union {
        long value; //bit pattern, already wrapped by convert_value
        double dvalue; //CONST_DOUBLE
    };
} Const;

Type *const_exp_type(Const c){
    switch (c.type){
        case CONST_CHAR: return type_schar();
        case CONST_UCHAR: return type_uchar();
        case CONST_LONG: return type_long();
        case CONST_UINT: return type_uint();
        case CONST_ULONG: return type_ulong();
        case CONST_DOUBLE: return type_double();
        default: return type_int();
    }
}

typedef enum {
    INIT_STRING, INIT_POINTER,
    INIT_CHAR, INIT_UCHAR,
    INIT_INT,
    INIT_LONG,
    INIT_UINT,
    INIT_ULONG,
    INIT_DOUBLE,
    INIT_ZERO
} StaticInitType;

typedef struct { char *data; int length; } ByteString;

typedef struct {
    StaticInitType type;
    union {
        long value;
        double dvalue; //INIT_DOUBLE
        struct { ByteString bytes; int null_terminated; } string;
        char *pointer_name;
    };
} StaticInit;

typedef struct { StaticInit *items; int count; } StaticInitList;

typedef enum {
    EXP_STRING,
    EXP_CONSTANT,
    EXP_CAST,
    EXP_UNARY,
    EXP_BINARY,
    EXP_VAR,
    EXP_ASSIGN,
    EXP_COMPOUND_ASSIGN, // += -= *= /= %=
    EXP_PREFIX_OP, //++a,--a
    EXP_POSTFIX_OP, //a++,a--
    EXP_CONDITIONAL,
    EXP_FUNCTION_CALL,
    EXP_DEREFERENCE, // *e
    EXP_ADDR_OF, // &e
    EXP_SUBSCRIPT,
    EXP_SIZEOF, // sizeof e
    EXP_SIZEOF_TYPE, // sizeof (type-name)
    EXP_DOT, // e.member
    EXP_ARROW, // e->member
}ExpType;

typedef enum {
    BINARY_ADD, BINARY_SUB, BINARY_MULT, BINARY_DIV, BINARY_REM,
    BINARY_LSHIFT, BINARY_RSHIFT,
    BINARY_BITWISE_AND, BINARY_BITWISE_OR, BINARY_BITWISE_XOR, // bit operation
    BINARY_LOGICAL_AND, BINARY_LOGICAL_OR, // logical operation
    BINARY_EQ, BINARY_NEQ, BINARY_LT, BINARY_LTE, BINARY_GT, BINARY_GTE,
    BINARY_SHR, // asm only: logical right shift of an unsigned operand

}BinaryOpType;

typedef enum {
    UNARY_NEGATION, // -
    UNARY_COMPLEMENT, // ~
    UNARY_NOT // !
}UnaryOpType;

typedef struct Exp {
    ExpType type;
    Type *exp_type; //set by the type checker
    union {
        Const constant; //for EXP_CONSTANT
        struct { ByteString bytes; char *name; } string;
        char *var_name; //for EXP_VAR
        struct { //for EXP_CAST
            Type *target_type;
            struct Exp *exp;
        } cast;

        struct { //for EXP_UNARY
            UnaryOpType op;
            struct Exp *exp;
        }unary;

        struct {
            BinaryOpType op;
            struct Exp *left;
            struct Exp *right;
        }binary;

        struct { //for EXP_ASSIGN
            struct Exp *lvalue;
            struct Exp *rvalue;
        } assign;

        struct {
            BinaryOpType op; //record += or -= ...
            struct Exp *lvalue;
            struct Exp *rvalue;
        } compound;

        struct {
           struct Exp *lvalue; //use Exp node replace pure string
           int is_increment; // 1 for ++ ,0 for --
        } inc_dec;      

        struct {
            struct Exp *condition;
            struct Exp *true_expr;
            struct Exp *false_expr;
        } conditional;

        struct {
            char *name;
            struct Exp **args;
            int arg_count;
        } function_call;

        struct { struct Exp *left,*right; } subscript;

        struct { //for EXP_DEREFERENCE
            struct Exp *exp;
        } deref;

        struct { //for EXP_ADDR_OF
            struct Exp *exp;
        } addr_of;

        struct { //for EXP_DOT and EXP_ARROW
            struct Exp *exp;
            char *name;
        } member;

        struct Exp *sizeof_exp; //for EXP_SIZEOF
        Type *sizeof_type; //for EXP_SIZEOF_TYPE
    };
} Exp;

typedef struct Initializer {
    int compound;
    Type *type;
    Exp *exp;
    struct Initializer **items;
    int count;
} Initializer;

// for save lexer make all tokens
Token * token_list=NULL;
int token_count=0;
int token_pos=0;

// c AST Node
typedef enum {
    STMT_RETURN,
    STMT_EXPRESSION,
    STMT_IF,
    STMT_NULL,
    STMT_GOTO,
    STMT_LABEL,
    STMT_COMPOUND,

    STMT_BREAK,
    STMT_CONTINUE,
    STMT_WHILE,
    STMT_DO_WHILE,
    STMT_FOR,   

    STMT_SWITCH,
    STMT_CASE,
    STMT_DEFAULT,

}StmtType;

typedef enum {
    STORAGE_NONE,
    STORAGE_STATIC,
    STORAGE_EXTERN
} StorageClass;

typedef struct {
    char *name;
    Initializer *init; //optional
    Type *var_type;
    StorageClass storage_class;
} VariableDeclaration;

typedef struct Function Function;

typedef enum {
    DECL_VAR,
    DECL_FUN,
    DECL_STRUCT
} DeclarationType;

typedef struct {
    char *name;
    Type *type;
} MemberDeclaration;

//no members: declares the tag without defining the type
typedef struct {
    char *tag;
    int is_union;
    MemberDeclaration *members;
    int member_count;
} StructDeclaration;

typedef struct Declaration {
    DeclarationType type;
    union {
        VariableDeclaration *var;
        Function *fun;
        StructDeclaration *structure;
    };
} Declaration;

typedef enum {
    FOR_INIT_DECL,
    FOR_INIT_EXP
}ForInitType;

typedef struct {
    ForInitType type;
    VariableDeclaration *decl;// when type is FOR_INIT_DECL
    Exp *exp;// when type is FOR_INIT_EXP , NULL means empty
} ForInit;

typedef enum {
    BI_STMT,
    BI_DECL
} BlockItemType;

typedef struct SwitchCaseInfo{
    long value;
    char *label;
    struct SwitchCaseInfo *next;
}SwitchCaseInfo;

typedef struct BlockItem BlockItem;
typedef struct Statement{
    StmtType type;
    Exp *exp;// return / expression

    struct {
        Exp *condition;
        struct Statement *then_branch;
        struct Statement *else_branch;
    } if_stmt;

    struct {
        Exp *condition;
        struct Statement *body;
    }while_stmt;

    struct {
        struct Statement *body;
        Exp *condition;
    } do_while_stmt;

    struct {
        ForInit *init;
        Exp *condition; //optional
        Exp *post; //optional
        struct Statement *body;
    } for_stmt;

    BlockItem **block_items;
    int block_count;

    char *label;
    char *loop_label;
    /*for goto label
                label:        */

    struct {
        Exp *control;
        struct Statement *body;
        SwitchCaseInfo *cases;
        char *default_label;
    } switch_stmt;

    struct {
        Exp *value_exp; //origin case expresion
        long value;     // converted to the switch control's type after type checking
        struct Statement *body;
        char *case_label; // internal label for QBE lowering
    } case_stmt;

    struct {
        struct Statement *body;
        char *default_label; // internal label for QBE lowering
    } default_stmt;


} Statement;


typedef struct BlockItem{
    BlockItemType type;
    union {
        Statement *stmt;
        Declaration *decl;
    };
} BlockItem;

typedef struct Function {
    char *name; 

    char **params;
    int param_count;

    BlockItem **body; 
    int body_count;

    int has_body; //1= function definition, 0 = function declaration
    Type *fun_type;
    StorageClass storage_class;
} Function;

typedef struct {
    Declaration **declarations;
    int declaration_count;
} Program;




//Exp helper function
//build constant node
Exp *make_constant_exp(Const c){
    Exp *e=calloc(1,sizeof(Exp));
    e->type=EXP_CONSTANT;
    e->constant=c;
    return e;
}

Exp *make_cast_exp(Type *target_type,Exp *inner){
    Exp *e=calloc(1,sizeof(Exp));
    e->type=EXP_CAST;
    e->cast.target_type=target_type;
    e->cast.exp=inner;
    return e;
}

//build unary node
Exp *make_unary_exp(UnaryOpType op,Exp *inner){
    Exp *e=calloc(1,sizeof(Exp));
    e->type=EXP_UNARY;
    e->unary.op=op;
    e->unary.exp=inner;
    return e;
}

Exp *make_binary_exp(BinaryOpType op,Exp *left,Exp *right){
    Exp *e=calloc(1,sizeof(Exp));
    e->type=EXP_BINARY;
    e->binary.op=op;
    e->binary.left=left;
    e->binary.right=right;
    return e;
}

//var AST node
Exp *make_var_exp(char *name){
    Exp *e=calloc(1,sizeof(Exp));
    e->type=EXP_VAR;
    e->var_name=strdup(name);
    return e;
}

Exp *make_assign_exp(Exp *left,Exp *right){
    Exp *e=calloc(1,sizeof(Exp));
    e->type=EXP_ASSIGN;
    e->assign.lvalue=left;
    e->assign.rvalue=right;
    return e;
}

Exp *make_compound_assign_exp(BinaryOpType op,Exp *left,Exp *right){
    Exp *e=calloc(1,sizeof(Exp));
    e->type=EXP_COMPOUND_ASSIGN;
    e->compound.op=op;
    e->compound.lvalue=left;
    e->compound.rvalue=right;
    return e;
}

Exp *make_inc_dec_exp(ExpType type,int is_increment,Exp *lvalue){
    Exp *e=calloc(1,sizeof(Exp));
    e->type=type;
    e->inc_dec.lvalue=lvalue;
    e->inc_dec.is_increment=is_increment;
    return e;
}

Exp *make_dereference_exp(Exp *inner){
    Exp *e=calloc(1,sizeof(Exp));
    e->type=EXP_DEREFERENCE;
    e->deref.exp=inner;
    return e;
}

Exp *make_addr_of_exp(Exp *inner){
    Exp *e=calloc(1,sizeof(Exp));
    e->type=EXP_ADDR_OF;
    e->addr_of.exp=inner;
    return e;
}

Exp *make_function_call_exp(char *name, Exp **args,int arg_count){
    Exp *e=calloc(1,sizeof(Exp));
    e->type=EXP_FUNCTION_CALL;
    e->function_call.name=strdup(name);
    e->function_call.args=args;
    e->function_call.arg_count=arg_count;
    return e;
}

//precedence section

//build precedence table
int get_precedence(TokenType op){
    switch (op) {
        case TOK_MULT:
        case TOK_DIV:
        case TOK_REMAINDER:
            return 50;
        case TOK_PLUS:
        case TOK_NEGATION: //it's minus
            return 45;
        case TOK_LSHIFT:
        case TOK_RSHIFT:
            return 40;
        case TOK_LT:
        case TOK_LTE:
        case TOK_GT:
        case TOK_GTE:
            return 35;
        case TOK_EQ:
        case TOK_NEQ:
            return 30;
        case TOK_BITWISE_AND:
            return 25;
        case TOK_XOR:
            return 20;
        case TOK_BITWISE_OR:
            return 15;
        case TOK_AND:
            return 10;
        case TOK_OR:
            return 5;
        case TOK_QUESTION:
            return 3;
        case TOK_ASSIGN:
        case TOK_PLUS_ASSIGN:
        case TOK_MINUS_ASSIGN:
        case TOK_MULT_ASSIGN:
        case TOK_DIV_ASSIGN:
        case TOK_REM_ASSIGN:
        case TOK_AND_ASSIGN:
        case TOK_OR_ASSIGN:
        case TOK_XOR_ASSIGN:
        case TOK_LSHIFT_ASSIGN:
        case TOK_RSHIFT_ASSIGN:
            return 1;
        default: //not binary operator
            return -1;
    }
}

BinaryOpType token_to_binary_op(TokenType type){
    switch (type){
        case TOK_PLUS: return BINARY_ADD;
        case TOK_NEGATION: return BINARY_SUB;
        case TOK_MULT: return BINARY_MULT;
        case TOK_DIV: return BINARY_DIV;
        case TOK_REMAINDER: return BINARY_REM;


        case TOK_AND: return BINARY_LOGICAL_AND;
        case TOK_OR: return BINARY_LOGICAL_OR;

        case TOK_XOR: return BINARY_BITWISE_XOR;
        case TOK_BITWISE_AND: return BINARY_BITWISE_AND;
        case TOK_BITWISE_OR: return BINARY_BITWISE_OR;

        case TOK_LSHIFT: return BINARY_LSHIFT;
        case TOK_RSHIFT: return BINARY_RSHIFT;


        case TOK_EQ: return BINARY_EQ;
        case TOK_NEQ: return BINARY_NEQ;

        case TOK_LT: return BINARY_LT;
        case TOK_LTE: return BINARY_LTE;
        case TOK_GT: return BINARY_GT;
        case TOK_GTE: return BINARY_GTE;
        default: exit(1);
    }
}


BinaryOpType compound_token_to_binary_op(TokenType type){
    switch (type){
        case TOK_PLUS_ASSIGN: return BINARY_ADD;
        case TOK_MINUS_ASSIGN: return BINARY_SUB;
        case TOK_MULT_ASSIGN: return BINARY_MULT;
        case TOK_DIV_ASSIGN: return BINARY_DIV;
        case TOK_REM_ASSIGN: return BINARY_REM;
        case TOK_AND_ASSIGN: return BINARY_BITWISE_AND;
        case TOK_OR_ASSIGN: return BINARY_BITWISE_OR;
        case TOK_XOR_ASSIGN: return BINARY_BITWISE_XOR;
        case TOK_LSHIFT_ASSIGN: return BINARY_LSHIFT;
        case TOK_RSHIFT_ASSIGN: return BINARY_RSHIFT;
        default: exit(1);
    }
}

//The lowering routines pass one operation at a time to the QBE emitter.
typedef enum {
    LOWER_VALUE_CONSTANT,
    LOWER_VALUE_VAR
} LoweredValueKind;

typedef struct {
    LoweredValueKind type;
    union {
        Const constant;
        char *var_name;
    };
} LoweredValue;

typedef enum {
    LOWER_RETURN,
    LOWER_SIGN_EXTEND,
    LOWER_ZERO_EXTEND,
    LOWER_TRUNCATE,
    LOWER_DOUBLE_TO_INT,
    LOWER_DOUBLE_TO_UINT,
    LOWER_INT_TO_DOUBLE,
    LOWER_UINT_TO_DOUBLE,
    LOWER_UNARY,
    LOWER_BINARY,
    LOWER_COPY,
    LOWER_JUMP,
    LOWER_JZ,
    LOWER_JNZ,
    LOWER_LABEL,
    LOWER_FUN_CALL,
    LOWER_LOAD, // dst = *src
    LOWER_STORE, // *dst = src
    LOWER_GET_ADDRESS, // dst = &src
    LOWER_ADD_PTR,
    LOWER_COPY_TO_OFFSET, // dst[offset] = src
    LOWER_COPY_FROM_OFFSET // dst = src[offset]
} LoweringOp;

typedef struct LoweringOperation{
    LoweringOp type;
    UnaryOpType unary_op;
    BinaryOpType binary_op;
    LoweredValue *src;
    LoweredValue *src2;
    LoweredValue *dst;
    int scale,offset;
    char *label_name;

    char *fun_name;
    LoweredValue **args;
    int arg_count;
    
} LoweringOperation;

int label_counter=0;

char *make_label(const char *prefix){
    char *name=malloc(32);
    sprintf(name,"%s_%d",prefix,label_counter++);
    return name;
}

//temporal variable
int temp_counter=0;

char *make_temporary(){
    char *name=malloc(16);
    sprintf(name,"tmp.%d",temp_counter++);
    return name;
}

//casting a double outside the target's range (or NaN) is UB in this compiler's own C
static int double_fits(double d,Type *t){
    switch (t->kind){
        case TYPE_CHAR: case TYPE_SCHAR: return d>-129.0 && d<128.0;
        case TYPE_UCHAR: return d>-1.0 && d<256.0;
        case TYPE_LONG: return d>=-9223372036854775808.0 && d<9223372036854775808.0;
        case TYPE_UINT: return d>-1.0 && d<4294967296.0;
        case TYPE_ULONG: return d>-1.0 && d<18446744073709551616.0;
        default: return d>-2147483649.0 && d<2147483648.0;
    }
}

//every compile-time conversion: integer wrap, int<->double, double->int truncates toward zero
Const convert_const(Const c,Type *t){
    Const r;
    switch (t->kind){
        case TYPE_CHAR: case TYPE_SCHAR: r.type=CONST_CHAR; break;
        case TYPE_UCHAR: r.type=CONST_UCHAR; break;
        case TYPE_LONG: r.type=CONST_LONG; break;
        case TYPE_UINT: r.type=CONST_UINT; break;
        case TYPE_ULONG:
        case TYPE_POINTER: r.type=CONST_ULONG; break;
        case TYPE_DOUBLE: r.type=CONST_DOUBLE; break;
        default: r.type=CONST_INT; break;
    }

    if (c.type==CONST_DOUBLE){
        if (t->kind!=TYPE_DOUBLE && !double_fits(c.dvalue,t)){
            fprintf(stderr,"Type Error: constant %g is out of range of its integer type\n",c.dvalue);
            exit(1);
        }
        switch (t->kind){
            case TYPE_DOUBLE: r.dvalue=c.dvalue; break;
            case TYPE_CHAR: case TYPE_SCHAR: r.value=(signed char)c.dvalue; break;
            case TYPE_UCHAR: r.value=(unsigned char)c.dvalue; break;
            case TYPE_LONG: r.value=(long)c.dvalue; break;
            case TYPE_UINT: r.value=(unsigned int)c.dvalue; break;
            case TYPE_ULONG: r.value=(long)(unsigned long)c.dvalue; break;
            default: r.value=(int)c.dvalue; break;
        }
    }else if (t->kind==TYPE_DOUBLE){
        r.dvalue=c.type==CONST_ULONG ? (double)(unsigned long)c.value : (double)c.value;
    }else{
        r.value=convert_value(c.value,t);
    }
    return r;
}

Const make_const(Type *t,long value){
    Const c={CONST_LONG,{value}};
    return convert_const(c,t);
}

LoweredValue *lowered_constant(Const c){
    LoweredValue *v=malloc(sizeof(LoweredValue));
    v->type=LOWER_VALUE_CONSTANT;
    v->constant=c;
    return v;
}

LoweredValue *lowered_variable(char *name){
    LoweredValue *v=malloc(sizeof(LoweredValue));
    v->type=LOWER_VALUE_VAR;
    v->var_name=strdup(name);
    return v;
}
//lexer save Token
void add_token(TokenType type,const char *val){
    token_list =realloc(token_list,sizeof(Token)*(token_count+1));
    token_list[token_count].type=type;
    token_list[token_count].value=val? strdup(val):NULL;
    token_count++;
}

TokenType check_keyword(const char *s){
    if (strcmp(s,"char")==0) return TOK_CHAR;
    if (strcmp(s,"int")==0) return TOK_INT;
    if (strcmp(s,"long")==0) return TOK_LONG;
    if (strcmp(s,"signed")==0) return TOK_SIGNED;
    if (strcmp(s,"unsigned")==0) return TOK_UNSIGNED;
    if (strcmp(s,"double")==0) return TOK_DOUBLE;
    if (strcmp(s,"void")==0) return TOK_VOID;
    if (strcmp(s,"return")==0) return TOK_RETURN;
    if (strcmp(s,"static")==0) return TOK_STATIC;
    if (strcmp(s,"extern")==0) return TOK_EXTERN;

    if (strcmp(s,"if")==0) return TOK_IF;
    if (strcmp(s,"else")==0) return TOK_ELSE;
    if (strcmp(s,"goto")==0) return TOK_GOTO;

    if (strcmp(s,"do")==0) return TOK_DO;
    if (strcmp(s,"while")==0) return TOK_WHILE;
    if (strcmp(s,"for")==0) return TOK_FOR;
    if (strcmp(s,"break")==0) return TOK_BREAK;
    if (strcmp(s,"continue")==0) return TOK_CONTINUE;

    if (strcmp(s,"switch")==0) return TOK_SWITCH;
    if (strcmp(s,"case")==0) return TOK_CASE;
    if (strcmp(s,"default")==0) return TOK_DEFAULT;
    if (strcmp(s,"sizeof")==0) return TOK_SIZEOF;
    if (strcmp(s,"struct")==0) return TOK_STRUCT;
    if (strcmp(s,"union")==0) return TOK_UNION;

    return TOK_IDENTIFIER;
}

static char decode_escape(char c){
    const char *escapes="'\"?\\abfnrtv";
    const char values[]={'\'', '\"', '?', '\\', '\a', '\b', '\f', '\n', '\r', '\t', '\v'};
    const char *position=strchr(escapes,c);
    if (!c || !position){ fprintf(stderr,"Lexer Error: invalid escape sequence\n"); exit(1); }
    return values[position-escapes];
}

char *read_file(const char *filename);

/*
The only preprocessing done: #include "file" is lexed in place, relative to the
including file. Every other directive line, #include <...> included, is skipped.
*/
static void lex_include(const char *directive,const char *including_path);

static void lex_source(const char *input,const char *path){
    const char *p=input;
    while (*p!='\0'){
        // skip space
        if (isspace(*p)){
            p++;
            continue;
        }

        if (*p=='#'){
            lex_include(p,path);
            while (*p!='\0' && *p!='\n') {
                p++;
            }
            continue;
        }

        //deal with comments
        if (*p=='/' && (*(p+1)=='/' || *(p+1)=='*')){
            if (*(p+1)=='/'){ //single  comments
                while (*p!='\0' && *p!='\n') {
                    p++;
                }
            }else{ //multiple comments
                p+=2;
                while (*p!='\0' && !(*p=='*' && *(p+1)=='/')){
                    p++;
                }
                if (*p!='\0') p+=2;
            }
            continue;
        }
        
        if (*p=='\'' || *p=='"'){
            char quote=*p++;
            char *bytes=malloc(strlen(p)+1);
            int length=0;
            while (*p && *p!=quote){
                if (*p=='\n' || *p=='\r'){ fprintf(stderr,"Lexer Error: newline in literal\n"); exit(1); }
                char value=*p++;
                if (value=='\\') value=decode_escape(*p++);
                bytes[length++]=value;
            }
            if (*p!=quote || (quote=='\'' && length!=1)){
                fprintf(stderr,"Lexer Error: invalid or unterminated literal\n"); exit(1);
            }
            p++; bytes[length]=0;
            add_token(quote=='\'' ? TOK_CHAR_CONSTANT : TOK_STRING,bytes);
            free(bytes); continue;
        }

        //identifier and keyword
        if (isalpha(*p) || *p=='_'){
            const char *start=p;
            while (isalnum(*p) || *p=='_') p++;
            int len=p-start;
            char *buf=malloc(len+1);
            strncpy(buf,start,len);
            buf[len]='\0';
            add_token(check_keyword(buf),buf);
            
            // printf("Token: %s\n",buf);
            free(buf);
            continue;
        }

        //constant number
        if (isdigit(*p) || (*p=='.' && isdigit(*(p+1)))){
            const char *start=p;
            int is_double=0;
            while (isdigit(*p)) p++;
            if (*p=='.'){
                is_double=1;
                p++;
                while (isdigit(*p)) p++;
            }
            //an exponent needs digits; otherwise the e is left to fail the boundary check
            if (*p=='e' || *p=='E'){
                const char *q=p+1;
                if (*q=='+' || *q=='-') q++;
                if (isdigit(*q)){
                    is_double=1;
                    while (isdigit(*q)) q++;
                    p=q;
                }
            }
            int len=p-start;

            //integer suffix: l, u, ul or lu in any case
            int is_long=0,is_unsigned=0;
            if (!is_double && (*p=='l' || *p=='L')){
                is_long=1;
                p++;
                if (*p=='u' || *p=='U'){
                    is_unsigned=1;
                    p++;
                }
            }else if (!is_double && (*p=='u' || *p=='U')){
                is_unsigned=1;
                p++;
                if (*p=='l' || *p=='L'){
                    is_long=1;
                    p++;
                }
            }
            TokenType const_type=is_double ? TOK_DOUBLE_CONSTANT
                : is_unsigned
                ? (is_long ? TOK_UNSIGNED_LONG_CONSTANT : TOK_UNSIGNED_CONSTANT)
                : (is_long ? TOK_LONG_CONSTANT : TOK_CONSTANT);

            //123abc can't pass，need to 123_abc will pass
            if (isalnum(*p) || *p=='_' || *p=='.'){
                fprintf(stderr, "Lexer Error: Invalid identifier starting with digit at '%c'\n", *p);
                exit(1);
            }

            char *buf=malloc(len+1);
            strncpy(buf,start,len);
            buf[len]='\0';
            add_token(const_type,buf);
            free(buf);
            continue;
        }
        
        switch (*p){
            case '(' : 
                add_token(TOK_LPAREN,NULL);
                break;
            case ')': 
                add_token(TOK_RPAREN,NULL);
                break;
            case '[': add_token(TOK_LBRACKET,NULL); break;
            case ']': add_token(TOK_RBRACKET,NULL); break;
            case '{': 
                add_token(TOK_LBRACE,NULL);
                break;
            case '}': 
                add_token(TOK_RBRACE,NULL);
                break;
            case ';':
                add_token(TOK_SEMICOLON,NULL);
                break;
            case ',':
                add_token(TOK_COMMA,NULL);
                break;
            case '?':
                add_token(TOK_QUESTION,NULL);
                break;
            case ':':
                add_token(TOK_COLON,NULL);
                break;
            case '~':
                add_token(TOK_COMPLEMENT,NULL);
                break;
            //a '.' followed by a digit was lexed as a floating constant above
            case '.':
                add_token(TOK_DOT,NULL);
                break;
            case '+':
                if (*(p+1)=='+') {add_token(TOK_INCREMENT,NULL);p++;}
                else if (*(p+1)=='=') {add_token(TOK_PLUS_ASSIGN,NULL),p++;}
                else{add_token(TOK_PLUS,NULL);}
                break;
            case '*':
                if (*(p+1)=='=') {add_token(TOK_MULT_ASSIGN,NULL),p++;}
                else{add_token(TOK_MULT,NULL);}
                break;
            case '/':
                if (*(p+1)=='=') {add_token(TOK_DIV_ASSIGN,NULL),p++;}
                else{add_token(TOK_DIV,NULL);}
                break;
            case '%':
                if (*(p+1)=='=') {add_token(TOK_REM_ASSIGN,NULL),p++;}
                else{add_token(TOK_REMAINDER,NULL);}
                break;
            case '-':
                if (*(p+1)=='-'){ //deal with --
                    add_token(TOK_DECREMENT,NULL);
                    p++;
                }else if (*(p+1)=='='){
                    add_token(TOK_MINUS_ASSIGN,NULL);
                    p++;
                }else if (*(p+1)=='>'){
                    add_token(TOK_ARROW,NULL);
                    p++;
                }
                else{ //deal with -
                    add_token(TOK_NEGATION,NULL);
                }
                break;
            case '!':
                if (*(p+1)=='='){
                    add_token(TOK_NEQ,NULL);
                    p++;
                }else{
                    add_token(TOK_LOGICAL_NOT,NULL);
                }
                break;
            
            case '=':
                if (*(p+1)=='='){
                    add_token(TOK_EQ,NULL);
                    p++;
                }else{
                    add_token(TOK_ASSIGN,NULL);
                }
                break;
            case '<':
                if (*(p+1)=='<'){
                    if (*(p+2)=='='){
                        add_token(TOK_LSHIFT_ASSIGN,NULL);
                        p+=2;
                    }else{
                        add_token(TOK_LSHIFT,NULL);
                        p++;
                    }
                }
                else if (*(p+1)=='='){
                    add_token(TOK_LTE,NULL);
                    p++;
                }else{
                    add_token(TOK_LT,NULL);
                }
                break;
            case '>':
                if (*(p+1)=='>'){
                    if (*(p+2)=='='){
                        add_token(TOK_RSHIFT_ASSIGN,NULL);
                        p+=2;
                    }else{
                        add_token(TOK_RSHIFT,NULL);
                        p++;
                    }
                }
                else if (*(p+1)=='='){
                    add_token(TOK_GTE,NULL);
                    p++;
                }else{
                    add_token(TOK_GT,NULL);
                }
                break;
            case '&':
                if (*(p+1)=='&'){
                    add_token(TOK_AND,NULL);
                    p++;
                }else if (*(p+1)=='='){
                    add_token(TOK_AND_ASSIGN,NULL);
                    p++;
                }else{
                    add_token(TOK_BITWISE_AND,NULL);
                }
                break;
            case '|':
                if (*(p+1)=='|'){
                    add_token(TOK_OR,NULL);
                    p++;
                }else if (*(p+1)=='='){
                    add_token(TOK_OR_ASSIGN,NULL);
                    p++;
                }else{
                    add_token(TOK_BITWISE_OR,NULL);
                }
                break;

            case '^':
                if (*(p+1)=='='){
                    add_token(TOK_XOR_ASSIGN,NULL);
                    p++;
                }else{
                    add_token(TOK_XOR,NULL);
                }
                break;

            default:
                fprintf(stderr,"Lexer Error: Invalid character '%c'\n",*p);
                exit(1);
        }
        p++;
    }
}

static void lex_include(const char *directive,const char *including_path){
    //a file that includes itself would otherwise recurse until the stack overflows
    static int depth=0;
    const char *p=directive+1;
    while (*p==' ' || *p=='\t') p++;
    if (strncmp(p,"include",7)!=0) return;
    p+=7;
    while (*p==' ' || *p=='\t') p++;
    if (*p!='"') return;
    const char *name=++p;
    while (*p && *p!='"' && *p!='\n') p++;
    if (*p!='"'){ fprintf(stderr,"Lexer Error: malformed #include\n"); exit(1); }

    const char *slash=strrchr(including_path,'/');
    int dir_length=slash ? (int)(slash-including_path)+1 : 0;
    int name_length=(int)(p-name);
    char *path=malloc((size_t)dir_length+name_length+1);
    memcpy(path,including_path,(size_t)dir_length);
    memcpy(path+dir_length,name,(size_t)name_length);
    path[dir_length+name_length]='\0';

    char *text=read_file(path);
    if (!text){ fprintf(stderr,"Lexer Error: cannot open include file %s\n",path); exit(1); }
    if (++depth>200){ fprintf(stderr,"Lexer Error: #include nested too deeply\n"); exit(1); }
    lex_source(text,path);
    depth--;
}

void lex(const char *input,const char *path){
    lex_source(input,path);
    add_token(TOK_EOF,NULL);
}

//Parser section
Token peek() {return token_list[token_pos];}
Token take() {return token_list[token_pos++];}
Exp *parse_exp(int min_prec);
Exp *parse_cast_exp(void);
Exp *parse_unary_exp(void);
Statement *parse_statement();

Declaration *parse_declaration();
BlockItem *parse_block_item();


Exp *parse_optional_exp(TokenType end_token);
ForInit *parse_for_init();
Statement *parse_for_statement();
Statement *parse_do_while_statement();
Statement *parse_while_statement();

Statement *parse_switch_statement();
Statement *parse_case_statement();
Statement *parse_default_statement();


typedef struct IdentifierMap{
    char *user_name;
    char *unique_name;
    //from_current_block is represnet current scope
    int from_current_block;

    // 1= have linkage for function, 0 = no linkage for local variable / parameter
    int has_linkage;

    //structure tags share the map and its scoping but form their own namespace
    int is_tag;
    int is_union;

    struct IdentifierMap *next;
} IdentifierMap;

void resolve_for_init(ForInit *init,IdentifierMap **map);
void label_statement(Statement *stmt,char *current_break_label,char *current_continue_label);
void label_block_items(BlockItem **items,int count,char *current_break_label,char *current_continue_label);
void resolve_file_scope_variable_declaration(VariableDeclaration *decl,IdentifierMap **map);
void resolve_local_variable_declaration(VariableDeclaration *decl,IdentifierMap **map);
void resolve_expression(Exp *e,IdentifierMap *map);
void resolve_initializer(Initializer *init,IdentifierMap *map){
    if (!init) return;
    if (!init->compound) resolve_expression(init->exp,map);
    for (int i=0;i<init->count;i++) resolve_initializer(init->items[i],map);
}

void expect(TokenType type){
    Token t=take();
    if (t.type!=type){
        fprintf(stderr, "Parse Error: Expected type %d but got %d\n", type, t.type);
        exit(1);//pass invalid_parse test
    }
}

void resolve_for_init(ForInit *init,IdentifierMap **map){
    if (!init){
        return;
    }

    if (init->type==FOR_INIT_DECL){
        resolve_local_variable_declaration(init->decl,map);
    }else{
        if(init->exp){
            resolve_expression(init->exp,*map);
        }
    }
}

int is_type_specifier(TokenType type){
    return type==TOK_CHAR || type==TOK_INT || type==TOK_LONG || type==TOK_SIGNED || type==TOK_UNSIGNED || type==TOK_DOUBLE || type==TOK_VOID
        || type==TOK_STRUCT || type==TOK_UNION;
}

//"struct" <identifier> and "union" <identifier> are two-token type specifiers
static TokenType take_type_specifier(Type **structure){
    Token tok=take();
    if (tok.type==TOK_STRUCT || tok.type==TOK_UNION){
        Token tag=take();
        if (tag.type!=TOK_IDENTIFIER){
            fprintf(stderr,"Parse Error: expected structure tag\n");
            exit(1);
        }
        *structure=make_structure_type(tag.value,tok.type==TOK_UNION);
    }
    return tok.type;
}

int is_declaration_start(void) {
    TokenType type=peek().type;
    return is_type_specifier(type) || type==TOK_STATIC || type==TOK_EXTERN;
}

// specifiers in any order, none repeated, not both signed and unsigned; double, void and structures stand alone
Type *parse_type(TokenType *types,int count,Type *structure){
    if (structure){
        if (count!=1){
            fprintf(stderr,"Parse Error: invalid type specifier\n");
            exit(1);
        }
        return structure;
    }
    int has_char=0,has_int=0,has_long=0,has_signed=0,has_unsigned=0,has_double=0,has_void=0;

    for (int i=0;i<count;i++){
        int *seen=types[i]==TOK_CHAR ? &has_char :
                  types[i]==TOK_DOUBLE ? &has_double :
                  types[i]==TOK_VOID ? &has_void :
                  types[i]==TOK_INT ? &has_int :
                  types[i]==TOK_LONG ? &has_long :
                  types[i]==TOK_SIGNED ? &has_signed : &has_unsigned;
        if (*seen){
            fprintf(stderr,"Parse Error: invalid type specifier\n");
            exit(1);
        }
        *seen=1;
    }

    if (count==0 || (has_signed && has_unsigned) || (has_double && count>1) || (has_void && count>1) || (has_char && (has_int || has_long || has_double))){
        fprintf(stderr,"Parse Error: invalid type specifier\n");
        exit(1);
    }

    if (has_char) return has_unsigned ? type_uchar() : has_signed ? type_schar() : type_char();
    if (has_double) return type_double();
    if (has_void) return type_void();

    if (has_unsigned) return has_long ? type_ulong() : type_uint();
    return has_long ? type_long() : type_int();
}

// { <type-specifier> }+
Type *parse_type_specifiers(void){
    TokenType types[4];
    int count=0;
    Type *structure=NULL;

    while (is_type_specifier(peek().type)){
        if (count==4){
            fprintf(stderr,"Parse Error: invalid type specifier\n");
            exit(1);
        }
        types[count++]=take_type_specifier(&structure);
    }

    return parse_type(types,count,structure);
}

BlockItem *parse_block_item() {
    BlockItem *bi=calloc(1,sizeof(BlockItem));

    if (is_declaration_start()) {
        bi->type=BI_DECL;
        bi->decl=parse_declaration();
    } else {
        bi->type=BI_STMT;
        bi->stmt=parse_statement();
    }

    return bi;
}

Statement *parse_block(){
    expect(TOK_LBRACE);
    
    Statement *s=malloc(sizeof(Statement));
    s->type=STMT_COMPOUND;

    s->block_items=NULL;
    s->block_count=0;

    while(peek().type!=TOK_RBRACE){
        BlockItem *bi= parse_block_item();

        s->block_items=realloc(
            s->block_items,
            sizeof(BlockItem*) * (s->block_count+1)
        );

        s->block_items[s->block_count++]=bi;
    }

    expect(TOK_RBRACE);
    return s;
}

/*
Grammar order is the reverse of type-derivation order, so a declarator is
parsed into this tree first and turned into a type by process_declarator.
*/
typedef enum {DECLARATOR_IDENT,DECLARATOR_POINTER,DECLARATOR_FUN,DECLARATOR_ARRAY} DeclaratorKind;

typedef struct Declarator Declarator;

typedef struct {
    Type *base;
    Declarator *declarator;
} ParamInfo;

struct Declarator {
    DeclaratorKind kind;
    char *name; //DECLARATOR_IDENT; NULL at the bottom of an abstract declarator
    Declarator *inner; //DECLARATOR_POINTER, DECLARATOR_FUN
    ParamInfo *params; //DECLARATOR_FUN
    int param_count;
    unsigned long array_count;
};

typedef struct {
    char *name;
    Type *type;
    char **param_names;
} DeclInfo;

static Declarator *make_declarator(DeclaratorKind kind,Declarator *inner){
    Declarator *d=calloc(1,sizeof(Declarator));
    d->kind=kind;
    d->inner=inner;
    return d;
}

ParamInfo *parse_param_list(int *count);
Const parse_constant(Token t);

// <declarator>        ::= "*" <declarator> | <direct-declarator>
// <direct-declarator> ::= <simple-declarator> [ <param-list> ]
// <simple-declarator> ::= <identifier> | "(" <declarator> ")"
//
// abstract: no identifier allowed, no function suffix
// <abstract-declarator>        ::= "*" [ <abstract-declarator> ] | <direct-abstract-declarator>
// <direct-abstract-declarator> ::= "(" <abstract-declarator> ")"
Declarator *parse_declarator(int abstract){
    if (peek().type==TOK_MULT){
        take();
        return make_declarator(DECLARATOR_POINTER,parse_declarator(abstract));
    }

    Declarator *d;
    if (peek().type==TOK_LPAREN){
        take();
        if (abstract && peek().type!=TOK_MULT && peek().type!=TOK_LPAREN && peek().type!=TOK_LBRACKET){
            fprintf(stderr,"Parse Error: malformed abstract declarator\n");
            exit(1);
        }
        d=parse_declarator(abstract);
        expect(TOK_RPAREN);
    }else if (abstract){
        d=make_declarator(DECLARATOR_IDENT,NULL);
    }else{
        Token id=take();
        if (id.type!=TOK_IDENTIFIER){
            fprintf(stderr,"Parse Error: expected identifier in declarator\n");
            exit(1);
        }
        d=make_declarator(DECLARATOR_IDENT,NULL);
        d->name=strdup(id.value);
    }

    int function_suffix=0;
    while (peek().type==TOK_LBRACKET || (!abstract && peek().type==TOK_LPAREN)){
        if (peek().type==TOK_LBRACKET){
            if (function_suffix){ fprintf(stderr,"Parse Error: array suffix after function suffix\n"); exit(1); }
            take();
            Token count=take();
            if (count.type!=TOK_CHAR_CONSTANT && count.type!=TOK_CONSTANT && count.type!=TOK_LONG_CONSTANT && count.type!=TOK_UNSIGNED_CONSTANT && count.type!=TOK_UNSIGNED_LONG_CONSTANT){
                fprintf(stderr,"Parse Error: array length must be an integer literal\n"); exit(1);
            }
            unsigned long n=(unsigned long)parse_constant(count).value;
            if (!n){ fprintf(stderr,"Parse Error: unsupported array length\n"); exit(1); }
            expect(TOK_RBRACKET);
            Declarator *array=make_declarator(DECLARATOR_ARRAY,d);
            array->array_count=n; d=array; continue;
        }
        take();
        Declarator *fun=make_declarator(DECLARATOR_FUN,d);
        fun->params=parse_param_list(&fun->param_count);
        expect(TOK_RPAREN);
        d=fun; function_suffix=1;
    }

    return d;
}

// <param-list> without its parentheses: "void" | <param> { "," <param> }
// <param> ::= { <type-specifier> }+ <declarator>
ParamInfo *parse_param_list(int *count) {
    ParamInfo *params=NULL;
    *count=0;

    if (peek().type==TOK_VOID && token_list[token_pos+1].type==TOK_RPAREN) {
        take();
        return NULL;
    }

    if (!is_type_specifier(peek().type)) {
        fprintf(stderr,"Parse Error: expected parameter list\n");
        exit(1);
    }

    while (1) {
        params=realloc(params,sizeof(ParamInfo) * (*count+1));
        params[*count].base=parse_type_specifiers();
        params[*count].declarator=parse_declarator(0);
        (*count)++;

        if (peek().type!=TOK_COMMA) {
            return params;
        }
        take();
    }
}

DeclInfo process_declarator(Declarator *d,Type *base){
    switch (d->kind){
        case DECLARATOR_ARRAY:
            if (base->kind==TYPE_FUNCTION){ fprintf(stderr,"Type Error: array of functions\n"); exit(1); }
            return process_declarator(d->inner,make_array_type(base,d->array_count));
        case DECLARATOR_POINTER:
            return process_declarator(d->inner,make_pointer_type(base));

        case DECLARATOR_FUN: {
            if (d->inner->kind!=DECLARATOR_IDENT){
                fprintf(stderr,"Parse Error: function pointers and functions returning functions are not supported\n");
                exit(1);
            }

            Type **types=d->param_count ? calloc(d->param_count,sizeof(Type*)) : NULL;
            char **names=d->param_count ? calloc(d->param_count,sizeof(char*)) : NULL;

            for (int i=0;i<d->param_count;i++){
                DeclInfo param=process_declarator(d->params[i].declarator,d->params[i].base);
                if (param.type->kind==TYPE_FUNCTION){
                    fprintf(stderr,"Parse Error: function-typed parameter '%s' is not supported\n",param.name);
                    exit(1);
                }
                //array parameters decay in the type checker, once structure completeness is known
                types[i]=param.type;
                names[i]=param.name;
            }

            return (DeclInfo){d->inner->name,make_function_type(types,d->param_count,base),names};
        }

        case DECLARATOR_IDENT:
            break;
    }
    return (DeclInfo){d->name,base,NULL};
}

Exp *parse_optional_exp(TokenType end_token){
    if (peek().type==end_token){
        return NULL;
    }
    return parse_exp(0);
}

ForInit *parse_for_init(){
    ForInit *init=calloc(1,sizeof(ForInit));

    if (is_declaration_start()){
        Declaration *decl=parse_declaration();

        if (decl->type!=DECL_VAR){
            fprintf(stderr,"Parse Error: function declaration is not allowed in for initializer\n");
            exit(1);
        }

        init->type=FOR_INIT_DECL;
        init->decl=decl->var;
        init->exp=NULL;
    }else{
        init->type=FOR_INIT_EXP;
        init->decl=NULL;
        init->exp=parse_optional_exp(TOK_SEMICOLON);
        expect(TOK_SEMICOLON);
    }

    return init;
}

Statement *parse_while_statement(){
    expect(TOK_WHILE);
    expect(TOK_LPAREN);
    Exp *cond=parse_exp(0);
    expect(TOK_RPAREN);

    Statement *body=parse_statement();

    Statement *s=malloc(sizeof(Statement));
    s->type=STMT_WHILE;
    s->while_stmt.condition=cond;
    s->while_stmt.body=body;

    return s;
}

Statement *parse_do_while_statement(){
    expect(TOK_DO);

    Statement *body=parse_statement();

    expect(TOK_WHILE);
    expect(TOK_LPAREN);
    Exp *cond=parse_exp(0);
    expect(TOK_RPAREN);
    expect(TOK_SEMICOLON);
    

    Statement *s=malloc(sizeof(Statement));
    s->type=STMT_DO_WHILE;
    s->do_while_stmt.body=body;
    s->do_while_stmt.condition=cond;
    return s;
}

Statement *parse_for_statement(){
    expect(TOK_FOR);
    expect(TOK_LPAREN);

    ForInit *init=parse_for_init();

    Exp *cond=parse_optional_exp(TOK_SEMICOLON);
    expect(TOK_SEMICOLON);

    Exp *post=parse_optional_exp(TOK_RPAREN);
    expect(TOK_RPAREN);

    Statement *body=parse_statement();

    Statement *s=malloc(sizeof(Statement));
    s->type=STMT_FOR;
    s->for_stmt.init=init;
    s->for_stmt.condition=cond;
    s->for_stmt.post=post;
    s->for_stmt.body=body;

    return s;
}

Statement *parse_switch_statement(){
    expect(TOK_SWITCH);
    expect(TOK_LPAREN);
    Exp *cond=parse_exp(0);
    expect(TOK_RPAREN);

    Statement *body=parse_statement();

    Statement *s=calloc(1,sizeof(Statement));
    s->type=STMT_SWITCH;
    s->switch_stmt.control=cond;
    s->switch_stmt.body=body;
    s->switch_stmt.cases=NULL;
    s->switch_stmt.default_label=NULL;

    return s;
}

Statement *parse_case_statement(){
    expect(TOK_CASE);

    Exp *value_exp=parse_exp(0);
    expect(TOK_COLON);

    Statement *body=parse_statement();

    Statement *s=calloc(1,sizeof(Statement));
    s->type=STMT_CASE;
    s->case_stmt.value_exp=value_exp;
    s->case_stmt.body=body;
    s->case_stmt.case_label=NULL;

    return s;
}

Statement *parse_default_statement(){
    expect(TOK_DEFAULT);
    expect(TOK_COLON);

    Statement *body=parse_statement();

    Statement *s=calloc(1,sizeof(Statement));
    s->type=STMT_DEFAULT;
    s->default_stmt.body=body;
    s->default_stmt.default_label=NULL;

    return s;
}

// binary operators (precedence handled by parse_exp)
//
// assignment
//   = += -= *= /= %= &= |= ^= <<= >>=
//
// logical
//   || &&
//
// bitwise
//   | ^ &
//
// comparison
//   == != < <= > >=
//
// shift
//   << >>
//
// arithmetic
//   + - * / %
Exp *parse_exp(int min_prec){
   Exp *left=parse_cast_exp();
   Token next=peek();

   while (get_precedence(next.type)>=min_prec){
        TokenType op_type=next.type;
        int prec=get_precedence(op_type);

        if (op_type==TOK_ASSIGN){
            //right-associative: a=b=c -> a=(b=c)
            take();
            Exp *right=parse_exp(prec);
            left=make_assign_exp(left,right);
        }else if (op_type==TOK_QUESTION){
            take(); //consume ?

            Exp *middle=parse_exp(0);

            expect(TOK_COLON);

            Exp *right=parse_exp(prec);

            Exp *node=calloc(1,sizeof(Exp));
            node->type=EXP_CONDITIONAL;
            node->conditional.condition=left;
            node->conditional.true_expr=middle;
            node->conditional.false_expr=right;

            left=node;
        }
        else if (op_type>=TOK_PLUS_ASSIGN && op_type <=TOK_RSHIFT_ASSIGN){
            take();
            Exp *right=parse_exp(prec); //right-associative(like =)
            left=make_compound_assign_exp(compound_token_to_binary_op(op_type),left,right);
        }
        else{
            //left-associative, pass prec+1
            take();
            Exp *right=parse_exp(prec+1);
            left=make_binary_exp(token_to_binary_op(op_type),left,right);
        }

        next=peek();
   }

   return left;
} 

Exp **parse_argument_list(int *out_count) {
    Exp **args=NULL;
    int count=0;

    if (peek().type==TOK_RPAREN) {
        *out_count=0;
        return NULL;
    }

    while (1) {
        Exp *arg=parse_exp(0);
        
        args=realloc(args,sizeof(Exp*)*(count+1));
        args[count++]=arg;

        if (peek().type==TOK_COMMA) {
            take();
            continue;
        }

        break;
    }

    
    *out_count=count;
    return args;
}

// <int> fits in int -> ConstInt, otherwise ConstLong; <long> -> ConstLong
// <uint> fits in unsigned int -> ConstUInt, otherwise ConstULong; <ulong> -> ConstULong
Const parse_constant(Token t){
    if (t.type==TOK_CHAR_CONSTANT) return make_const(type_int(),(unsigned char)t.value[0]);
    if (t.type==TOK_DOUBLE_CONSTANT){
        Const c;
        c.type=CONST_DOUBLE;
        c.dvalue=strtod(t.value,NULL);
        return c;
    }

    int is_unsigned=(t.type==TOK_UNSIGNED_CONSTANT || t.type==TOK_UNSIGNED_LONG_CONSTANT);
    const unsigned long max=is_unsigned ? ULONG_MAX : LONG_MAX;
    unsigned long v=0;

    for (const char *p=t.value;*p;p++){
        unsigned long digit=(unsigned long)(*p-'0');
        if (v > (max-digit)/10){
            fprintf(stderr,"Parse Error: constant %s is too large to represent\n",t.value);
            exit(1);
        }
        v=v*10+digit;
    }

    Const c;
    c.value=(long)v;
    if (is_unsigned){
        c.type=(t.type==TOK_UNSIGNED_CONSTANT && v<=UINT_MAX) ? CONST_UINT : CONST_ULONG;
    }else{
        c.type=(t.type==TOK_CONSTANT && v<=INT_MAX) ? CONST_INT : CONST_LONG;
    }
    return c;
}

// <type-name> ::= { <type-specifier> }+ [ <abstract-declarator> ]
Type *parse_type_name(void){
    Type *base=parse_type_specifiers();
    return process_declarator(parse_declarator(1),base).type;
}

// <cast-exp> ::= "(" <type-name> ")" <cast-exp> | <unary-exp>
Exp *parse_cast_exp(void){
    if (peek().type==TOK_LPAREN && is_type_specifier(token_list[token_pos+1].type)){
        take();
        Type *target_type=parse_type_name();
        expect(TOK_RPAREN);
        return make_cast_exp(target_type,parse_cast_exp());
    }
    return parse_unary_exp();
}

// <unary-exp> ::= <unop> <cast-exp> | "sizeof" <unary-exp> | "sizeof" "(" <type-name> ")" | <postfix-exp>
Exp *parse_unary_exp(void){
    Token t=peek();
    Exp *inner = NULL;

    if (t.type==TOK_CHAR_CONSTANT){
        take(); inner=make_constant_exp(parse_constant(t));
    }
    else if (t.type==TOK_STRING){
        inner=calloc(1,sizeof(Exp)); inner->type=EXP_STRING;
        inner->string.bytes.data=calloc(1,1);
        while (peek().type==TOK_STRING){
            Token part=take(); int length=(int)strlen(part.value);
            ByteString *bytes=&inner->string.bytes;
            bytes->data=realloc(bytes->data,(size_t)bytes->length+length+1);
            memcpy(bytes->data+bytes->length,part.value,(size_t)length+1);
            bytes->length+=length;
        }
    }
    else if (t.type==TOK_CONSTANT || t.type==TOK_LONG_CONSTANT ||
        t.type==TOK_UNSIGNED_CONSTANT || t.type==TOK_UNSIGNED_LONG_CONSTANT ||
        t.type==TOK_DOUBLE_CONSTANT){
        take();
        inner=make_constant_exp(parse_constant(t));
    }
    else if (t.type==TOK_SIZEOF){
        take();
        Exp *e=calloc(1,sizeof(Exp));
        if (peek().type==TOK_LPAREN && is_type_specifier(token_list[token_pos+1].type)){
            take();
            e->type=EXP_SIZEOF_TYPE; e->sizeof_type=parse_type_name();
            expect(TOK_RPAREN);
        }else{
            e->type=EXP_SIZEOF; e->sizeof_exp=parse_unary_exp();
        }
        return e;
    }
    // prefix ++ / --
    else if (t.type==TOK_INCREMENT || t.type==TOK_DECREMENT){
        take();
        int is_inc=(t.type==TOK_INCREMENT);
        Exp *operand=parse_cast_exp(); //right-associative
        return make_inc_dec_exp(EXP_PREFIX_OP,is_inc,operand);
    }
    else if (t.type==TOK_IDENTIFIER){
        take();

        if (peek().type==TOK_LPAREN){
            take(); //comsume '('
            
            int arg_count=0;
            Exp **args=parse_argument_list(&arg_count);

            expect(TOK_RPAREN);

            inner=make_function_call_exp(t.value,args,arg_count);
            
        } else{
            inner=make_var_exp(t.value);
        }

    }
    else if (t.type==TOK_NEGATION || t.type==TOK_COMPLEMENT || t.type==TOK_LOGICAL_NOT){
        take();
        UnaryOpType op;
        if (t.type==TOK_NEGATION) {
            op=UNARY_NEGATION;
        }
        else if (t.type==TOK_COMPLEMENT) {
            op=UNARY_COMPLEMENT;
        }
        else{
            op=UNARY_NOT;
        }

        Exp *inner=parse_cast_exp();
        return make_unary_exp(op,inner);
    }
    else if (t.type==TOK_MULT){
        take();
        return make_dereference_exp(parse_cast_exp());
    }
    else if (t.type==TOK_BITWISE_AND){
        take();
        return make_addr_of_exp(parse_cast_exp());
    }
    else if (t.type==TOK_LPAREN){
        take();
        inner =parse_exp(0); // PAREN inter predence reset to 0
        expect(TOK_RPAREN);
        
    }else{
        fprintf(stderr, "Parse Error: Expected factor but got %d\n", t.type);
        exit(1);
    }

    //handle postfix ++/--
    // now  IDENTIFIER and LPAREN can continue parse ++ or --
    Token next=peek();
    while (next.type==TOK_INCREMENT || next.type==TOK_DECREMENT || next.type==TOK_LBRACKET || next.type==TOK_DOT || next.type==TOK_ARROW){
        if (next.type==TOK_LBRACKET){
            take();
            Exp *sub=calloc(1,sizeof(Exp)); sub->type=EXP_SUBSCRIPT;
            sub->subscript.left=inner; sub->subscript.right=parse_exp(0);
            expect(TOK_RBRACKET); inner=sub; next=peek(); continue;
        }
        if (next.type==TOK_DOT || next.type==TOK_ARROW){
            take();
            Token member=take();
            if (member.type!=TOK_IDENTIFIER){
                fprintf(stderr,"Parse Error: expected member name\n");
                exit(1);
            }
            Exp *access=calloc(1,sizeof(Exp));
            access->type=next.type==TOK_DOT ? EXP_DOT : EXP_ARROW;
            access->member.exp=inner; access->member.name=strdup(member.value);
            inner=access; next=peek(); continue;
        }
        take();
        int is_inc=(next.type==TOK_INCREMENT);
        inner = make_inc_dec_exp(EXP_POSTFIX_OP, is_inc, inner);
        next=peek();
    }

    return inner;
}

Statement *parse_if_statment();
Statement *parse_statement();


// <statement> ::= "return" <expression> ";"
//               | <expression> ";"
//               | ";"
//               | "if" "(" <expression> ")" <statement>
//               | "if" "(" <expression> ")" <statement> "else" <statement>
//               | "goto" <identifier> ";"
//               | <identifier> ":" <statement>
Statement *parse_statement() {

    if (peek().type==TOK_IF){
        return parse_if_statment();
    }

    if (peek().type==TOK_LBRACE){
        return parse_block();
    }

    if (peek().type==TOK_WHILE){
        return parse_while_statement();
    }

    if (peek().type==TOK_DO){
        return parse_do_while_statement();
    }

    if (peek().type==TOK_FOR){
        return parse_for_statement();
    }

    if (peek().type==TOK_SWITCH){
        return parse_switch_statement();
    }

    if (peek().type==TOK_CASE){
        return parse_case_statement();
    }

    if (peek().type==TOK_DEFAULT){
        return parse_default_statement();
    }

    Statement *s=malloc(sizeof(Statement));

    if (peek().type==TOK_RETURN){
        take();
        s->type=STMT_RETURN;
        s->exp=parse_optional_exp(TOK_SEMICOLON);
        expect(TOK_SEMICOLON);
    }
    else if (peek().type==TOK_BREAK){
        take();
        expect(TOK_SEMICOLON);
        s->type=STMT_BREAK;
        s->exp=NULL;
    }
    else if (peek().type==TOK_CONTINUE){
        take();
        expect(TOK_SEMICOLON);
        s->type=STMT_CONTINUE;
        s->exp=NULL;
    }
    else if (peek().type==TOK_GOTO){
        take();
        Token id=take();

        if (id.type!=TOK_IDENTIFIER){
            fprintf(stderr,"Parse Error: expected label after goto\n");
            exit(1);
        }

        expect(TOK_SEMICOLON);

        Statement *s=malloc(sizeof(Statement));
        s->type=STMT_GOTO;
        s->label=strdup(id.value);
        return s;
    }
    else if (peek().type==TOK_IDENTIFIER && token_list[token_pos+1].type==TOK_COLON){
        Token id=take();
        take(); //consume :

        Statement *inner=parse_statement();

        Statement *s=malloc(sizeof(Statement));
        s->type=STMT_LABEL;
        s->label=strdup(id.value);
        s->exp=NULL;
        s->if_stmt.then_branch=inner;

        return s;
    }
    else if (peek().type==TOK_SEMICOLON){
        take();
        s->type=STMT_NULL;
        s->exp=NULL;
    }else{
        s->type=STMT_EXPRESSION;
        s->exp=parse_exp(0);
        expect(TOK_SEMICOLON);
    }
    return s;
}
// <if_statement> ::= "if" "(" <expression> ")" <statement>
//                  | "if" "(" <expression> ")" <statement> "else" <statement>
Statement *parse_if_statment(){
    expect(TOK_IF);
    expect(TOK_LPAREN);

    Exp *cond=parse_exp(0);

    expect(TOK_RPAREN);

    Statement *then_stmt=parse_statement();

    Statement *else_stmt=NULL;

    if (peek().type==TOK_ELSE){
        take();
        else_stmt=parse_statement();
    }

    Statement *s=malloc(sizeof(Statement));
    s->type=STMT_IF;

    s->if_stmt.condition=cond;
    s->if_stmt.then_branch=then_stmt;
    s->if_stmt.else_branch=else_stmt;

    return s;
}

typedef struct {
    Type *type;
    StorageClass storage_class;
} ParsedSpecifiers;

int is_specifier_token(TokenType type){
    return is_type_specifier(type) || type==TOK_STATIC || type==TOK_EXTERN;
}

ParsedSpecifiers parse_type_and_storage_class(){
    TokenType *specifiers=NULL;
    int specifier_count=0;
    Type *structure=NULL;

    while(is_specifier_token(peek().type)){
        specifiers=realloc(
            specifiers,
            sizeof(TokenType)*(specifier_count+1)
        );
        specifiers[specifier_count++]=take_type_specifier(&structure);
    }

    TokenType *types=malloc(sizeof(TokenType)*(specifier_count+1));
    int type_count=0;
    int storage_count=0;
    StorageClass storage=STORAGE_NONE;

    for(int i=0;i<specifier_count;i++){
        if (is_type_specifier(specifiers[i])){
            types[type_count++]=specifiers[i];
        }else if (specifiers[i]==TOK_STATIC){
            storage_count++;
            storage=STORAGE_STATIC;
        }else if (specifiers[i]==TOK_EXTERN){
            storage_count++;
            storage=STORAGE_EXTERN;
        }
    }

    free(specifiers);

    Type *type=parse_type(types,type_count,structure);
    free(types);

    if (storage_count>1){
        fprintf(stderr,"Parse Error: invalid storage class\n");
        exit(1);
    }

    ParsedSpecifiers result;
    result.type=type;
    result.storage_class=storage;
    return result;
}

// the declarator is already consumed; only ';' or the body remain
Function *parse_function_rest(DeclInfo info,StorageClass storage_class){
    Function *f=calloc(1,sizeof(Function));
    f->name=strdup(info.name);
    f->params=info.param_names;
    f->param_count=info.type->param_count;
    f->body=NULL;
    f->body_count=0;
    f->has_body=0;
    f->fun_type=info.type;
    f->storage_class=storage_class;

    if (peek().type==TOK_SEMICOLON){
        take();
        return f;
    }

    if (peek().type!=TOK_LBRACE){
        fprintf(stderr,"Parse Error: expected function body or ';'\n");
        exit(1);
    }

    take();

    f->has_body=1;

    while(peek().type!=TOK_RBRACE){
        if (peek().type==TOK_EOF){
            fprintf(stderr,"Parse Error: expected '}' before end of file\n");
            exit(1);
        }

        BlockItem *bi=parse_block_item();

        f->body=realloc(
            f->body,
            sizeof(BlockItem*)*(f->body_count+1)
        );
        f->body[f->body_count++]=bi;
    }

    expect(TOK_RBRACE);
    return f;
}

Initializer *parse_initializer(void){
    Initializer *init=calloc(1,sizeof(Initializer));
    if (peek().type!=TOK_LBRACE){ init->exp=parse_exp(0); return init; }
    take(); init->compound=1;
    do {
        init->items=realloc(init->items,sizeof(Initializer*)*(init->count+1));
        init->items[init->count++]=parse_initializer();
        if (peek().type!=TOK_COMMA) break;
        take();
    } while (peek().type!=TOK_RBRACE);
    expect(TOK_RBRACE); return init;
}

// <struct-declaration> ::= ("struct" | "union") <identifier> [ "{" { <member-declaration> }+ "}" ] ";"
// <member-declaration> ::= { <type-specifier> }+ <declarator> ";"
static Declaration *parse_struct_declaration(void){
    StructDeclaration *structure=calloc(1,sizeof(StructDeclaration));
    structure->is_union=take().type==TOK_UNION;
    structure->tag=strdup(take().value);

    if (peek().type==TOK_LBRACE){
        take();
        if (peek().type==TOK_RBRACE){
            fprintf(stderr,"Parse Error: structure declaration needs at least one member\n");
            exit(1);
        }
        while (peek().type!=TOK_RBRACE){
            Type *base=parse_type_specifiers();
            DeclInfo member=process_declarator(parse_declarator(0),base);
            if (member.type->kind==TYPE_FUNCTION){
                fprintf(stderr,"Parse Error: structure member '%s' declared as a function\n",member.name);
                exit(1);
            }
            expect(TOK_SEMICOLON);
            structure->members=realloc(structure->members,sizeof(MemberDeclaration)*(structure->member_count+1));
            structure->members[structure->member_count++]=(MemberDeclaration){member.name,member.type};
        }
        take();
    }
    expect(TOK_SEMICOLON);

    Declaration *decl=calloc(1,sizeof(Declaration));
    decl->type=DECL_STRUCT;
    decl->structure=structure;
    return decl;
}

Declaration *parse_declaration(){
    if ((peek().type==TOK_STRUCT || peek().type==TOK_UNION) && token_list[token_pos+1].type==TOK_IDENTIFIER){
        TokenType after_tag=token_list[token_pos+2].type;
        if (after_tag==TOK_LBRACE || after_tag==TOK_SEMICOLON) return parse_struct_declaration();
    }

    ParsedSpecifiers specs=parse_type_and_storage_class();

    DeclInfo info=process_declarator(parse_declarator(0),specs.type);

    Declaration *decl=calloc(1,sizeof(Declaration));

    if (info.type->kind==TYPE_FUNCTION){
        decl->type=DECL_FUN;
        decl->fun=parse_function_rest(info,specs.storage_class);
        return decl;
    }

    VariableDeclaration *var=calloc(1,sizeof(VariableDeclaration));
    var->name=strdup(info.name);
    var->var_type=info.type;
    var->storage_class=specs.storage_class;

    if (peek().type==TOK_ASSIGN){
        take();
        var->init=parse_initializer();
    }else{
        var->init=NULL;
    }

    expect(TOK_SEMICOLON);

    decl->type=DECL_VAR;
    decl->var=var;
    return decl;
}

Program *parse_program() {
    Program *prog=calloc(1,sizeof(Program));

    while(peek().type!=TOK_EOF){
        Declaration *decl=parse_declaration();

        prog->declarations=realloc(
            prog->declarations,
            sizeof(Declaration*)*(prog->declaration_count+1)
        );
        prog->declarations[prog->declaration_count++]=decl;
    }

    return prog;
}

//Semantic analysis
typedef struct LabelMap{
    char *name;
    struct LabelMap *next;
}LabelMap;

int label_exists(LabelMap *map,const char *name){
    while(map){
        if (strcmp(map->name,name)==0) {
            return 1;
        }
        map=map->next;
    }
    return 0;
}


typedef enum {
    SYMBOL_ATTR_CONSTANT,
    SYMBOL_ATTR_FUNCTION,
    SYMBOL_ATTR_STATIC,
    SYMBOL_ATTR_LOCAL
} SymbolAttrType;

typedef enum {
    INITIAL_TENTATIVE,
    INITIAL_VALUE,
    INITIAL_NONE
} InitialValueType;

typedef struct {
    InitialValueType type;
    StaticInitList value;
} InitialValue;

typedef struct Symbol {
    char *name;
    Type *type;

    SymbolAttrType attr_type;

    int defined;
    int global;

    InitialValue init;

    struct Symbol *next;
} Symbol;

Symbol *typecheck_program(Program *prog);
void typecheck_function_declaration(Function *fn,Symbol **symbols);
void typecheck_block_items(BlockItem **items,int count,Symbol **symbols);
void typecheck_file_scope_variable_declaration(VariableDeclaration *decl,Symbol **symbols);
void typecheck_local_variable_declaration(VariableDeclaration *decl,Symbol **symbols);
void typecheck_statement(Statement *stmt,Symbol **symbols);
void typecheck_expression(Exp *exp,Symbol **symbols);
void typecheck_and_convert(Exp **slot,Symbol **symbols){
    if (!*slot) return;
    typecheck_expression(*slot,symbols);
    if ((*slot)->exp_type->kind==TYPE_ARRAY){
        Exp *decay=make_addr_of_exp(*slot);
        decay->exp_type=make_pointer_type((*slot)->exp_type->referenced);
        *slot=decay;
    }else if ((*slot)->exp_type->kind==TYPE_STRUCTURE){
        complete_struct_entry((*slot)->exp_type);
    }
}
void typecheck_for_init(ForInit *init,Symbol **symbols);
static int eval_const_expr(Exp *e,Const *out);

//return type of the function whose body is being type checked
static Type *current_return_type=NULL;

Symbol *symbol_find(Symbol *symbols,const char *name) {
    while(symbols) {
        if (strcmp(symbols->name,name)==0){
            return symbols;
        }
        symbols=symbols->next;
    }

    return NULL;
}

InitialValue make_initial_value(InitialValueType type,StaticInitList value) {
    InitialValue init;
    init.type=type;
    init.value=value;
    return init;
}

//convert a constant to a static initializer of type t, truncating like a C cast
StaticInit const_to_static_init(Const c,Type *t) {
    Const converted=convert_const(c,t);
    StaticInit init;
    switch (converted.type){
        case CONST_CHAR: init.type=INIT_CHAR; break;
        case CONST_UCHAR: init.type=INIT_UCHAR; break;
        case CONST_LONG: init.type=INIT_LONG; break;
        case CONST_UINT: init.type=INIT_UINT; break;
        case CONST_ULONG: init.type=INIT_ULONG; break;
        case CONST_DOUBLE: init.type=INIT_DOUBLE; break;
        default: init.type=INIT_INT; break;
    }
    if (converted.type==CONST_DOUBLE){
        init.dvalue=converted.dvalue;
    }else{
        init.value=converted.value;
    }
    return init;
}

Symbol *symbol_add(Symbol **symbols,const char *name,Type *type) {
    Symbol *entry=calloc(1,sizeof(Symbol));
    if (!entry){
        perror("calloc Symbol");
        exit(1);
    }

    entry->name=strdup(name);
    entry->type=type;
    entry->next=*symbols;
    *symbols=entry;

    return entry;
}

void symbol_add_local(Symbol **symbols,const char *name,Type *type) {
    Symbol *entry=symbol_add(symbols,name,type);
    entry->attr_type=SYMBOL_ATTR_LOCAL;
}

void symbol_add_static(
    Symbol **symbols,
    const char *name,
    Type *type,
    InitialValue init,
    int global
) {
    Symbol *entry=symbol_add(symbols,name,type);
    entry->attr_type=SYMBOL_ATTR_STATIC;
    entry->init=init;
    entry->global=global;
}

void symbol_add_function(
    Symbol **symbols,
    const char *name,
    Type *type,
    int defined,
    int global
) {
    Symbol *entry=symbol_add(symbols,name,type);
    entry->attr_type=SYMBOL_ATTR_FUNCTION;
    entry->defined=defined;
    entry->global=global;
}

static char *register_string_constant(Symbol **symbols,ByteString bytes){
    char *name=make_label("string.");
    Symbol *entry=symbol_add(symbols,name,make_array_type(type_char(),(unsigned long)bytes.length+1));
    entry->attr_type=SYMBOL_ATTR_CONSTANT;
    entry->init.type=INITIAL_VALUE;
    entry->init.value.count=1;
    entry->init.value.items=calloc(1,sizeof(StaticInit));
    entry->init.value.items[0].type=INIT_STRING;
    entry->init.value.items[0].string.bytes=bytes;
    entry->init.value.items[0].string.null_terminated=1;
    return name;
}

Type *get_common_type(Type *t1,Type *t2) {
    t1=integer_promotion(t1); t2=integer_promotion(t2);
    if (type_equal(t1,t2)) {
        return t1;
    }
    if (t1->kind==TYPE_DOUBLE || t2->kind==TYPE_DOUBLE) {
        return type_double();
    }
    if (type_size(t1)==type_size(t2)) {
        return type_is_signed(t1) ? t2 : t1;
    }
    return type_size(t1)>type_size(t2) ? t1 : t2;
}

//wrap *slot in a cast to t unless it already has type t
void convert_to(Exp **slot,Type *t) {
    if (type_equal((*slot)->exp_type,t)) {
        return;
    }

    Exp *cast=make_cast_exp(t,*slot);
    cast->exp_type=t;
    *slot=cast;
}

static void check_variable_redeclaration(
    Symbol *old_symbol,
    VariableDeclaration *decl
) {
    if (old_symbol->type->kind==TYPE_FUNCTION) {
        fprintf(
            stderr,
            "Type Error: function '%s' redeclared as variable\n",
            decl->name
        );
        exit(1);
    }

    if (!type_equal(old_symbol->type,decl->var_type)) {
        fprintf(
            stderr,
            "Type Error: conflicting types for variable '%s'\n",
            decl->name
        );
        exit(1);
    }
}

static int is_shift_op(BinaryOpType op) {
    return op==BINARY_LSHIFT || op==BINARY_RSHIFT || op==BINARY_SHR;
}

static int is_comparison_op(BinaryOpType op) {
    return op>=BINARY_EQ && op<=BINARY_GTE;
}

//%, bitwise and shift operators only take integer operands
static int is_integer_only_op(BinaryOpType op) {
    return op==BINARY_REM || is_shift_op(op) ||
           op==BINARY_BITWISE_AND || op==BINARY_BITWISE_OR || op==BINARY_BITWISE_XOR;
}

static int is_double(Type *t) {
    return t->kind==TYPE_DOUBLE;
}

static int is_pointer(Type *t) {
    return t->kind==TYPE_POINTER;
}

static int is_integer_type(Type *t) {
    return is_character_type(t) || t->kind==TYPE_INT || t->kind==TYPE_UINT || t->kind==TYPE_LONG || t->kind==TYPE_ULONG;
}

static int is_arithmetic(Type *t) {
    return is_integer_type(t) || is_double(t);
}

static int is_void_pointer(Type *t) {
    return is_pointer(t) && t->referenced->kind==TYPE_VOID;
}

static void typecheck_scalar(Exp **slot,Symbol **symbols,const char *context) {
    typecheck_and_convert(slot,symbols);
    if (!is_scalar((*slot)->exp_type)) {
        fprintf(stderr,"Type Error: %s must be scalar\n",context);
        exit(1);
    }
}

int is_lvalue(Exp *e) {
    if (e->type==EXP_DOT) return is_lvalue(e->member.exp);
    return e->type==EXP_STRING || e->type==EXP_VAR || e->type==EXP_DEREFERENCE || e->type==EXP_SUBSCRIPT || e->type==EXP_ARROW;
}

static void check_lvalue(Exp *e,const char *context) {
    if (!is_lvalue(e)) {
        fprintf(stderr,"Type Error: invalid lvalue in %s\n",context);
        exit(1);
    }
}

//only an integer literal 0 qualifies: 0.0, (long)0 and 10-10 do not
int is_null_pointer_constant(Exp *e) {
    return e->type==EXP_CONSTANT && e->constant.type!=CONST_DOUBLE && e->constant.value==0;
}

Type *get_common_pointer_type(Exp *a,Exp *b) {
    if (type_equal(a->exp_type,b->exp_type)) {
        return a->exp_type;
    }
    if (is_null_pointer_constant(a)) {
        return b->exp_type;
    }
    if (is_null_pointer_constant(b)) {
        return a->exp_type;
    }
    if ((is_void_pointer(a->exp_type) && is_pointer(b->exp_type)) ||
        (is_void_pointer(b->exp_type) && is_pointer(a->exp_type))) {
        return make_pointer_type(type_void());
    }
    fprintf(stderr,"Type Error: expressions have incompatible pointer types\n");
    exit(1);
}

Type *common_operand_type(Exp *a,Exp *b) {
    if (is_pointer(a->exp_type) || is_pointer(b->exp_type)) {
        return get_common_pointer_type(a,b);
    }
    return get_common_type(a->exp_type,b->exp_type);
}

//the implicit conversion of assignment, arguments, initializers and return
void convert_by_assignment(Exp **slot,Type *t) {
    Type *from=(*slot)->exp_type;
    int both_arithmetic=is_arithmetic(from) && is_arithmetic(t);
    int void_pointer=(is_void_pointer(t) && is_pointer(from)) || (is_pointer(t) && is_void_pointer(from));

    if (type_equal(from,t) || both_arithmetic || void_pointer ||
        (is_pointer(t) && is_null_pointer_constant(*slot))) {
        convert_to(slot,t);
        return;
    }

    fprintf(stderr,"Type Error: cannot convert type as if by assignment\n");
    exit(1);
}

void check_binary_operands(BinaryOpType op,Type *left,Type *right) {
    if (op==BINARY_LOGICAL_AND || op==BINARY_LOGICAL_OR) {
        if (!is_scalar(left) || !is_scalar(right)) {
            fprintf(stderr,"Type Error: logical operators only apply to scalar expressions\n");
            exit(1);
        }
        return;
    }

    int has_pointer=is_pointer(left) || is_pointer(right);

    //pointer equality is checked by get_common_pointer_type
    if ((op==BINARY_EQ || op==BINARY_NEQ) && has_pointer) {
        return;
    }

    if (is_integer_only_op(op)) {
        if (!is_integer_type(left) || !is_integer_type(right)) {
            fprintf(stderr,"Type Error: operator requires integer operands\n");
            exit(1);
        }
        return;
    }

    if (has_pointer) {
        int valid=0;
        if (op==BINARY_ADD) valid=(is_pointer_to_complete(left) && is_integer_type(right)) || (is_integer_type(left) && is_pointer_to_complete(right));
        else if (op==BINARY_SUB) valid=(is_pointer_to_complete(left) && is_integer_type(right)) || (is_pointer_to_complete(left) && type_equal(left,right));
        else if (is_comparison_op(op)) valid=is_pointer(left) && is_pointer(right) && type_equal(left,right);
        if (!valid){ fprintf(stderr,"Type Error: incompatible pointer operands\n"); exit(1); }
        return;
    }

    if (!is_arithmetic(left) || !is_arithmetic(right)) {
        fprintf(stderr,"Type Error: operator requires arithmetic operands\n");
        exit(1);
    }
}

static Type *sizeof_operand_type(Exp *e) {
    return e->type==EXP_SIZEOF ? e->sizeof_exp->exp_type : e->sizeof_type;
}

static Const sizeof_value(Exp *e) {
    return make_const(type_ulong(),(long)type_bytes(sizeof_operand_type(e)));
}

void typecheck_expression(Exp *exp,Symbol **symbols) {
    if (!exp) {
        return;
    }

    switch(exp->type) {
        case EXP_STRING:
            exp->exp_type=make_array_type(type_char(),(unsigned long)exp->string.bytes.length+1);
            exp->string.name=register_string_constant(symbols,exp->string.bytes);
            return;
        case EXP_CONSTANT:
            exp->exp_type=const_exp_type(exp->constant);
            return;

        case EXP_CAST:
            validate_type_specifier(exp->cast.target_type);
            typecheck_and_convert(&exp->cast.exp,symbols);
            exp->exp_type=exp->cast.target_type;
            if (exp->exp_type->kind==TYPE_VOID) return;
            if (!is_scalar(exp->cast.target_type) || !is_scalar(exp->cast.exp->exp_type)) {
                fprintf(stderr,"Type Error: can only cast scalar expressions to scalar type or void\n");
                exit(1);
            }
            if ((is_pointer(exp->cast.target_type) && is_double(exp->cast.exp->exp_type)) ||
                (is_double(exp->cast.target_type) && is_pointer(exp->cast.exp->exp_type))) {
                fprintf(stderr,"Type Error: can't cast between a pointer and a double\n");
                exit(1);
            }
            return;

        case EXP_VAR: {
            Symbol *entry=symbol_find(*symbols,exp->var_name);

            if (!entry) {
                fprintf(stderr,"Type Error: unknown identifier '%s'\n",exp->var_name);
                exit(1);
            }

            if (entry->type->kind==TYPE_FUNCTION) {
                fprintf(
                    stderr,
                    "Type Error: function '%s' used as variable\n",
                    exp->var_name
                );
                exit(1);
            }

            exp->exp_type=entry->type;
            return;
        }

        case EXP_FUNCTION_CALL: {
            Symbol *entry=symbol_find(*symbols,exp->function_call.name);

            if (!entry) {
                fprintf(
                    stderr,
                    "Type Error: unknown function '%s'\n",
                    exp->function_call.name
                );
                exit(1);
            }

            Type *fun_type=entry->type;

            if (fun_type->kind!=TYPE_FUNCTION) {
                fprintf(
                    stderr,
                    "Type Error: called object '%s' is not a function\n",
                    exp->function_call.name
                );
                exit(1);
            }

            if (fun_type->param_count!=exp->function_call.arg_count) {
                fprintf(
                    stderr,
                    "Type Error: function '%s' expects %d arguments but got %d\n",
                    exp->function_call.name,
                    fun_type->param_count,
                    exp->function_call.arg_count
                );
                exit(1);
            }

            for(int i=0;i<exp->function_call.arg_count;i++){
                typecheck_and_convert(&exp->function_call.args[i],symbols);
                convert_by_assignment(&exp->function_call.args[i],fun_type->params[i]);
            }

            exp->exp_type=fun_type->ret;
            return;
        }

        case EXP_UNARY:
            if (exp->unary.op==UNARY_NOT) {
                typecheck_scalar(&exp->unary.exp,symbols,"operand of !");
            }else{
                typecheck_and_convert(&exp->unary.exp,symbols);
                if (!is_arithmetic(exp->unary.exp->exp_type)) {
                    fprintf(stderr,"Type Error: can only negate or complement arithmetic values\n");
                    exit(1);
                }
            }
            if (exp->unary.op==UNARY_COMPLEMENT && is_double(exp->unary.exp->exp_type)) {
                fprintf(stderr,"Type Error: can't take the bitwise complement of a double\n");
                exit(1);
            }
            if (exp->unary.op!=UNARY_NOT) convert_to(&exp->unary.exp,integer_promotion(exp->unary.exp->exp_type));
            exp->exp_type=(exp->unary.op==UNARY_NOT) ? type_int() : exp->unary.exp->exp_type;
            return;

        case EXP_BINARY: {
            BinaryOpType op=exp->binary.op;
            typecheck_and_convert(&exp->binary.left,symbols);
            typecheck_and_convert(&exp->binary.right,symbols);
            check_binary_operands(op,exp->binary.left->exp_type,exp->binary.right->exp_type);

            if (op==BINARY_LOGICAL_AND || op==BINARY_LOGICAL_OR) {
                exp->exp_type=type_int();
                return;
            }

            Type *left=exp->binary.left->exp_type,*right=exp->binary.right->exp_type;
            if ((op==BINARY_ADD || op==BINARY_SUB) && (is_pointer(left) || is_pointer(right))){
                if (is_pointer(left) && is_pointer(right)) exp->exp_type=type_long();
                else if (is_pointer(left)){ convert_to(&exp->binary.right,type_long()); exp->exp_type=left; }
                else { convert_to(&exp->binary.left,type_long()); exp->exp_type=right; }
                return;
            }

            //a shift has its left operand's type; no usual arithmetic conversions
            if (is_shift_op(op)) {
                Type *left_type=integer_promotion(exp->binary.left->exp_type);
                convert_to(&exp->binary.left,left_type);
                convert_to(&exp->binary.right,left_type);
                exp->exp_type=left_type;
                return;
            }

            Type *common_type=common_operand_type(exp->binary.left,exp->binary.right);
            convert_to(&exp->binary.left,common_type);
            convert_to(&exp->binary.right,common_type);

            exp->exp_type=is_comparison_op(op) ? type_int() : common_type;
            return;
        }

        case EXP_ASSIGN:
            typecheck_and_convert(&exp->assign.lvalue,symbols);
            typecheck_and_convert(&exp->assign.rvalue,symbols);
            check_lvalue(exp->assign.lvalue,"assignment");
            convert_by_assignment(&exp->assign.rvalue,exp->assign.lvalue->exp_type);
            exp->exp_type=exp->assign.lvalue->exp_type;
            return;

        /*
        a op= b computes in the common type of a and b (in a's type for shifts);
        Lowering reads that type from the converted rvalue.
        */
        case EXP_COMPOUND_ASSIGN: {
            typecheck_and_convert(&exp->compound.lvalue,symbols);
            typecheck_and_convert(&exp->compound.rvalue,symbols);
            check_lvalue(exp->compound.lvalue,"compound assignment");

            Type *left_type=exp->compound.lvalue->exp_type;
            check_binary_operands(exp->compound.op,left_type,exp->compound.rvalue->exp_type);
            if (is_pointer(left_type)){
                if ((exp->compound.op!=BINARY_ADD && exp->compound.op!=BINARY_SUB) || !is_integer_type(exp->compound.rvalue->exp_type)){
                    fprintf(stderr,"Type Error: invalid pointer compound assignment\n"); exit(1);
                }
                convert_to(&exp->compound.rvalue,type_long()); exp->exp_type=left_type; return;
            }
            if (is_pointer(exp->compound.rvalue->exp_type)){
                fprintf(stderr,"Type Error: pointer cannot be assigned to an arithmetic object\n"); exit(1);
            }
            Type *op_type=is_shift_op(exp->compound.op)
                ? integer_promotion(left_type)
                : get_common_type(left_type,exp->compound.rvalue->exp_type);

            convert_to(&exp->compound.rvalue,op_type);
            exp->exp_type=left_type;
            return;
        }

        case EXP_PREFIX_OP:
        case EXP_POSTFIX_OP:
            typecheck_and_convert(&exp->inc_dec.lvalue,symbols);
            check_lvalue(exp->inc_dec.lvalue,"increment/decrement");
            exp->exp_type=exp->inc_dec.lvalue->exp_type;
            check_binary_operands(
                exp->inc_dec.is_increment ? BINARY_ADD : BINARY_SUB,
                exp->exp_type,
                type_int()
            );
            return;

        case EXP_CONDITIONAL: {
            typecheck_scalar(&exp->conditional.condition,symbols,"condition in conditional operator");
            typecheck_and_convert(&exp->conditional.true_expr,symbols);
            typecheck_and_convert(&exp->conditional.false_expr,symbols);

            Type *t1=exp->conditional.true_expr->exp_type,*t2=exp->conditional.false_expr->exp_type;
            Type *common_type;
            if (t1->kind==TYPE_VOID && t2->kind==TYPE_VOID) common_type=type_void();
            else if (is_arithmetic(t1) && is_arithmetic(t2)) common_type=get_common_type(t1,t2);
            else if (is_pointer(t1) || is_pointer(t2)) common_type=get_common_pointer_type(exp->conditional.true_expr,exp->conditional.false_expr);
            else if (t1->kind==TYPE_STRUCTURE && type_equal(t1,t2)) common_type=t1;
            else {
                fprintf(stderr,"Type Error: cannot convert branches of conditional to a common type\n");
                exit(1);
            }
            convert_to(&exp->conditional.true_expr,common_type);
            convert_to(&exp->conditional.false_expr,common_type);
            exp->exp_type=common_type;
            return;
        }

        case EXP_SUBSCRIPT: {
            typecheck_and_convert(&exp->subscript.left,symbols);
            typecheck_and_convert(&exp->subscript.right,symbols);
            Exp **ptr=&exp->subscript.left,**idx=&exp->subscript.right;
            if (!is_pointer((*ptr)->exp_type)){ ptr=&exp->subscript.right; idx=&exp->subscript.left; }
            if (!is_pointer_to_complete((*ptr)->exp_type) || !is_integer_type((*idx)->exp_type)){
                fprintf(stderr,"Type Error: invalid subscript operands\n"); exit(1);
            }
            convert_to(idx,type_long()); exp->exp_type=(*ptr)->exp_type->referenced; return;
        }
        case EXP_DEREFERENCE:
            typecheck_and_convert(&exp->deref.exp,symbols);
            if (!is_pointer(exp->deref.exp->exp_type)) {
                fprintf(stderr,"Type Error: can't dereference a non-pointer\n");
                exit(1);
            }
            if (is_void_pointer(exp->deref.exp->exp_type)) {
                fprintf(stderr,"Type Error: can't dereference a pointer to void\n");
                exit(1);
            }
            exp->exp_type=exp->deref.exp->exp_type->referenced;
            return;

        case EXP_DOT:
        case EXP_ARROW: {
            typecheck_and_convert(&exp->member.exp,symbols);
            Type *t=exp->member.exp->exp_type;
            if (exp->type==EXP_ARROW){
                if (!is_pointer(t)){
                    fprintf(stderr,"Type Error: -> requires a pointer to a structure\n");
                    exit(1);
                }
                t=t->referenced;
            }
            if (t->kind!=TYPE_STRUCTURE){
                fprintf(stderr,"Type Error: member access on a non-structure\n");
                exit(1);
            }
            MemberEntry *member=member_find(complete_struct_entry(t),exp->member.name);
            if (!member){
                fprintf(stderr,"Type Error: structure has no member '%s'\n",exp->member.name);
                exit(1);
            }
            exp->exp_type=member->type;
            return;
        }

        case EXP_ADDR_OF:
            typecheck_expression(exp->addr_of.exp,symbols);
            check_lvalue(exp->addr_of.exp,"address-of");
            exp->exp_type=make_pointer_type(exp->addr_of.exp->exp_type);
            return;

        //the operand is not decayed: sizeof of an array is the whole array
        case EXP_SIZEOF:
        case EXP_SIZEOF_TYPE:
            if (exp->type==EXP_SIZEOF) typecheck_expression(exp->sizeof_exp,symbols);
            else validate_type_specifier(exp->sizeof_type);
            if (!is_complete(sizeof_operand_type(exp))) {
                fprintf(stderr,"Type Error: can't get the size of an incomplete type\n");
                exit(1);
            }
            exp->exp_type=type_ulong();
            return;
    }
}

//a union initializer only ever initializes its first member
static int initialized_member_count(StructEntry *entry){
    return entry->is_union ? 1 : entry->member_count;
}

static Initializer *zero_initializer(Type *t){
    Initializer *init=calloc(1,sizeof(Initializer)); init->type=t;
    if (t->kind==TYPE_ARRAY){
        init->compound=1; init->count=(int)t->count;
        init->items=calloc(t->count,sizeof(Initializer*));
        for (int i=0;i<(int)t->count;i++) init->items[i]=zero_initializer(t->referenced);
    }else if (t->kind==TYPE_STRUCTURE){
        StructEntry *entry=complete_struct_entry(t);
        init->compound=1; init->count=initialized_member_count(entry);
        init->items=calloc(init->count,sizeof(Initializer*));
        for (int i=0;i<init->count;i++) init->items[i]=zero_initializer(entry->members[i].type);
    }else{
        init->exp=make_constant_exp(make_const(t,0)); init->exp->exp_type=t;
    }
    return init;
}

static void check_initializer(Initializer *init,Type *t,Symbol **symbols){
    init->type=t;
    if (t->kind==TYPE_ARRAY && !init->compound && init->exp->type==EXP_STRING){
        if (!is_character_type(t->referenced) || (unsigned long)init->exp->string.bytes.length>t->count){
            fprintf(stderr,"Type Error: string does not fit character array\n"); exit(1);
        }
        init->exp->exp_type=t;
        return;
    }
    if (t->kind==TYPE_STRUCTURE && init->compound){
        StructEntry *entry=complete_struct_entry(t);
        int count=initialized_member_count(entry);
        if (init->count>count){ fprintf(stderr,"Type Error: too many elements in structure initializer\n"); exit(1); }
        for (int i=0;i<init->count;i++) check_initializer(init->items[i],entry->members[i].type,symbols);
        init->items=realloc(init->items,sizeof(Initializer*)*count);
        while (init->count<count){ init->items[init->count]=zero_initializer(entry->members[init->count].type); init->count++; }
        return;
    }
    if (t->kind!=TYPE_ARRAY){
        if (init->compound){ fprintf(stderr,"Type Error: scalar initializer cannot be a list\n"); exit(1); }
        typecheck_and_convert(&init->exp,symbols); convert_by_assignment(&init->exp,t); return;
    }
    if (!init->compound || init->count>(int)t->count){ fprintf(stderr,"Type Error: invalid array initializer shape\n"); exit(1); }
    for (int i=0;i<init->count;i++) check_initializer(init->items[i],t->referenced,symbols);
    init->items=realloc(init->items,sizeof(Initializer*)*t->count);
    while (init->count<(int)t->count) init->items[init->count++]=zero_initializer(t->referenced);
}

static void append_static_init(StaticInitList *list,StaticInit value){
    if (value.type==INIT_ZERO && list->count && list->items[list->count-1].type==INIT_ZERO){
        list->items[list->count-1].value+=value.value; return;
    }
    list->items=realloc(list->items,sizeof(StaticInit)*(list->count+1));
    list->items[list->count++]=value;
}

static StaticInitList zero_static_list(Type *t){
    StaticInitList list={0}; append_static_init(&list,(StaticInit){INIT_ZERO,{type_size(t)}}); return list;
}

static void flatten_static_initializer(Initializer *init,StaticInitList *list){
    //padding between members and at the end is zeroed too
    if (init->compound && init->type->kind==TYPE_STRUCTURE){
        StructEntry *entry=complete_struct_entry(init->type);
        long current=0;
        for (int i=0;i<init->count;i++){
            MemberEntry *member=&entry->members[i];
            if (member->offset>current) append_static_init(list,(StaticInit){INIT_ZERO,{member->offset-current}});
            flatten_static_initializer(init->items[i],list);
            current=member->offset+type_size(member->type);
        }
        if (entry->size>current) append_static_init(list,(StaticInit){INIT_ZERO,{entry->size-current}});
    }else if (init->compound){
        for (int i=0;i<init->count;i++) flatten_static_initializer(init->items[i],list);
    }else if (init->type->kind==TYPE_ARRAY && init->exp->type==EXP_STRING){
        ByteString bytes=init->exp->string.bytes;
        int terminated=(unsigned long)bytes.length<init->type->count;
        StaticInit string={.type=INIT_STRING};
        string.string.bytes=bytes; string.string.null_terminated=terminated;
        append_static_init(list,string);
        long padding=(long)init->type->count-bytes.length-terminated;
        if (padding) append_static_init(list,(StaticInit){INIT_ZERO,{padding}});
    }else if (init->type->kind==TYPE_POINTER && init->exp->type==EXP_ADDR_OF && init->exp->addr_of.exp->type==EXP_STRING){
        StaticInit pointer={.type=INIT_POINTER};
        pointer.pointer_name=init->exp->addr_of.exp->string.name;
        append_static_init(list,pointer);
    }else{
        Const c;
        if (init->type->kind==TYPE_STRUCTURE || !eval_const_expr(init->exp,&c)){ fprintf(stderr,"Type Error: non-constant static initializer\n"); exit(1); }
        StaticInit v=const_to_static_init(c,init->type);
        unsigned long bits=0;
        if (v.type==INIT_DOUBLE) memcpy(&bits,&v.dvalue,sizeof(bits)); else bits=(unsigned long)v.value;
        if (bits==0) v=(StaticInit){INIT_ZERO,{type_size(init->type)}};
        append_static_init(list,v);
    }
}

static StaticInitList eval_static_initializer(Initializer *init,Type *target,Symbol **symbols){
    check_initializer(init,target,symbols);
    StaticInitList list={0}; flatten_static_initializer(init,&list); return list;
}

static int round_up(int n,int alignment){
    return (n+alignment-1)/alignment*alignment;
}

//a declaration with members defines the type: lay it out and add it to the type table
void typecheck_struct_declaration(StructDeclaration *decl) {
    if (decl->member_count==0) return;
    if (type_table_find(decl->tag)) {
        fprintf(stderr,"Type Error: structure type redefined\n");
        exit(1);
    }

    StructEntry *entry=calloc(1,sizeof(StructEntry));
    entry->tag=decl->tag;
    entry->is_union=decl->is_union;
    entry->members=calloc(decl->member_count,sizeof(MemberEntry));
    entry->alignment=1;
    int size=0;

    for (int i=0;i<decl->member_count;i++) {
        MemberDeclaration *member=&decl->members[i];
        for (int j=0;j<i;j++) {
            if (strcmp(decl->members[j].name,member->name)==0) {
                fprintf(stderr,"Type Error: duplicate member '%s'\n",member->name);
                exit(1);
            }
        }
        validate_type_specifier(member->type);
        if (!is_complete(member->type)) {
            fprintf(stderr,"Type Error: member '%s' has incomplete type\n",member->name);
            exit(1);
        }
        int alignment=type_alignment(member->type);
        int member_size=type_size(member->type);
        int offset=decl->is_union ? 0 : round_up(size,alignment);
        if (member_size>INT_MAX-offset) {
            fprintf(stderr,"Type Error: structure is too large\n");
            exit(1);
        }
        entry->members[i]=(MemberEntry){member->name,member->type,offset};
        if (alignment>entry->alignment) entry->alignment=alignment;
        if (offset+member_size>size) size=offset+member_size;
    }

    entry->member_count=decl->member_count;
    entry->size=round_up(size,entry->alignment);
    type_table_add(entry);
}

static void validate_variable_type(VariableDeclaration *decl) {
    validate_type_specifier(decl->var_type);
    if (decl->var_type->kind==TYPE_VOID) {
        fprintf(stderr,"Type Error: variable '%s' declared void\n",decl->name);
        exit(1);
    }
}

void typecheck_file_scope_variable_declaration(
    VariableDeclaration *decl,
    Symbol **symbols
) {
    InitialValue initial_value;
    validate_variable_type(decl);
    if (decl->init || decl->storage_class!=STORAGE_EXTERN) type_size(decl->var_type);

    if (decl->init) {
        initial_value=make_initial_value(INITIAL_VALUE,eval_static_initializer(decl->init,decl->var_type,symbols));
    }
    else if (decl->storage_class==STORAGE_EXTERN) {
        initial_value=make_initial_value(INITIAL_NONE,(StaticInitList){0});
    }
    else {
        initial_value=make_initial_value(INITIAL_TENTATIVE,zero_static_list(decl->var_type));
    }

    int global=(decl->storage_class!=STORAGE_STATIC);

    Symbol *old_symbol=symbol_find(*symbols,decl->name);

    if (old_symbol) {
        check_variable_redeclaration(old_symbol,decl);

        if (old_symbol->attr_type!=SYMBOL_ATTR_STATIC) {
            fprintf(
                stderr,
                "Type Error: conflicting declaration of variable '%s'\n",
                decl->name
            );
            exit(1);
        }

        if (decl->storage_class==STORAGE_EXTERN) {
            global=old_symbol->global;
        }
        else if (old_symbol->global!=global) {
            fprintf(
                stderr,
                "Type Error: conflicting variable linkage for '%s'\n",
                decl->name
            );
            exit(1);
        }

        if (old_symbol->init.type==INITIAL_VALUE) {
            if (initial_value.type==INITIAL_VALUE) {
                fprintf(
                    stderr,
                    "Type Error: conflicting file-scope definitions of '%s'\n",
                    decl->name
                );
                exit(1);
            }

            initial_value=old_symbol->init;
        }
        else if (
            initial_value.type!=INITIAL_VALUE &&
            old_symbol->init.type==INITIAL_TENTATIVE
        ) {
            initial_value=old_symbol->init;
        }

        old_symbol->attr_type=SYMBOL_ATTR_STATIC;
        old_symbol->init=initial_value;
        old_symbol->global=global;
        return;
    }

    symbol_add_static(
        symbols,
        decl->name,
        decl->var_type,
        initial_value,
        global
    );
}

void typecheck_local_variable_declaration(
    VariableDeclaration *decl,
    Symbol **symbols
) {
    validate_variable_type(decl);
    if (decl->storage_class!=STORAGE_EXTERN) type_size(decl->var_type);
    if (decl->storage_class==STORAGE_EXTERN) {
        if (decl->init) {
            fprintf(
                stderr,
                "Type Error: initializer on local extern variable '%s'\n",
                decl->name
            );
            exit(1);
        }

        Symbol *old_symbol=symbol_find(*symbols,decl->name);

        if (old_symbol) {
            check_variable_redeclaration(old_symbol,decl);

            return;
        }

        symbol_add_static(
            symbols,
            decl->name,
            decl->var_type,
            make_initial_value(INITIAL_NONE,(StaticInitList){0}),
            1
        );
        return;
    }

    if (decl->storage_class==STORAGE_STATIC) {
        InitialValue initial_value;

        if (decl->init) {
            initial_value=make_initial_value(INITIAL_VALUE,eval_static_initializer(decl->init,decl->var_type,symbols));
        }
        else {
            initial_value=make_initial_value(INITIAL_VALUE,zero_static_list(decl->var_type));
        }

        symbol_add_static(
            symbols,
            decl->name,
            decl->var_type,
            initial_value,
            0
        );
        return;
    }

    symbol_add_local(symbols,decl->name,decl->var_type);

    if (decl->init) {
        check_initializer(decl->init,decl->var_type,symbols);
    }
}

void typecheck_for_init(ForInit *init,Symbol **symbols) {
    if (!init) {
        return;
    }

    if (init->type==FOR_INIT_DECL) {
        if (init->decl->storage_class!=STORAGE_NONE) {
            fprintf(
                stderr,
                "Type Error: storage-class specifier is not allowed in for-loop declaration\n"
            );
            exit(1);
        }

        typecheck_local_variable_declaration(
            init->decl,
            symbols
        );
        return;
    }

    if (init->exp) {
        typecheck_and_convert(&init->exp,symbols);
    }
}

void typecheck_statement(Statement *stmt,Symbol **symbols) {
    if (!stmt) {
        return;
    }

    switch(stmt->type) {
        case STMT_RETURN:
            if (current_return_type->kind==TYPE_VOID) {
                if (stmt->exp) {
                    fprintf(stderr,"Type Error: void function cannot return a value\n");
                    exit(1);
                }
                return;
            }
            if (!stmt->exp) {
                fprintf(stderr,"Type Error: non-void function must return a value\n");
                exit(1);
            }
            typecheck_and_convert(&stmt->exp,symbols);
            convert_by_assignment(&stmt->exp,current_return_type);
            return;

        case STMT_EXPRESSION:
            if (stmt->exp) {
                typecheck_and_convert(&stmt->exp,symbols);
            }
            return;

        case STMT_IF:
            typecheck_scalar(&stmt->if_stmt.condition,symbols,"if condition");
            typecheck_statement(stmt->if_stmt.then_branch,symbols);

            if (stmt->if_stmt.else_branch) {
                typecheck_statement(stmt->if_stmt.else_branch,symbols);
            }
            return;

        case STMT_COMPOUND:
            typecheck_block_items(
                stmt->block_items,
                stmt->block_count,
                symbols
            );
            return;

        case STMT_LABEL:
            typecheck_statement(
                stmt->if_stmt.then_branch,
                symbols
            );
            return;

        case STMT_WHILE:
            typecheck_scalar(&stmt->while_stmt.condition,symbols,"loop condition");
            typecheck_statement(
                stmt->while_stmt.body,
                symbols
            );
            return;

        case STMT_DO_WHILE:
            typecheck_statement(
                stmt->do_while_stmt.body,
                symbols
            );
            typecheck_scalar(&stmt->do_while_stmt.condition,symbols,"loop condition");
            return;

        case STMT_FOR:
            typecheck_for_init(
                stmt->for_stmt.init,
                symbols
            );

            if (stmt->for_stmt.condition) {
                typecheck_scalar(&stmt->for_stmt.condition,symbols,"loop condition");
            }

            if (stmt->for_stmt.post) {
                typecheck_and_convert(&stmt->for_stmt.post,symbols);
            }

            typecheck_statement(
                stmt->for_stmt.body,
                symbols
            );
            return;

        case STMT_SWITCH:
            typecheck_and_convert(&stmt->switch_stmt.control,symbols);
            convert_to(&stmt->switch_stmt.control,integer_promotion(stmt->switch_stmt.control->exp_type));
            if (!is_integer_type(stmt->switch_stmt.control->exp_type)) {
                fprintf(stderr,"Type Error: switch controlling expression must be an integer\n");
                exit(1);
            }
            typecheck_statement(
                stmt->switch_stmt.body,
                symbols
            );
            return;

        case STMT_CASE:
            typecheck_and_convert(&stmt->case_stmt.value_exp,symbols);
            if (!is_integer_type(stmt->case_stmt.value_exp->exp_type)) {
                fprintf(stderr,"Type Error: case label must be an integer\n");
                exit(1);
            }
            typecheck_statement(
                stmt->case_stmt.body,
                symbols
            );
            return;

        case STMT_DEFAULT:
            typecheck_statement(
                stmt->default_stmt.body,
                symbols
            );
            return;

        case STMT_BREAK:
        case STMT_CONTINUE:
        case STMT_GOTO:
        case STMT_NULL:
            return;
    }
}

void typecheck_block_items(
    BlockItem **items,
    int count,
    Symbol **symbols
) {
    for(int i=0;i<count;i++) {
        BlockItem *bi=items[i];

        if (bi->type==BI_DECL) {
            if (bi->decl->type==DECL_STRUCT) {
                typecheck_struct_declaration(bi->decl->structure);
            }
            else if (bi->decl->type==DECL_VAR) {
                typecheck_local_variable_declaration(
                    bi->decl->var,
                    symbols
                );
            }
            else {
                typecheck_function_declaration(
                    bi->decl->fun,
                    symbols
                );
            }
        }
        else if (bi->type==BI_STMT) {
            typecheck_statement(
                bi->stmt,
                symbols
            );
        }
    }
}

void typecheck_function_declaration(
    Function *fn,
    Symbol **symbols
) {
    if (fn->fun_type->ret->kind==TYPE_ARRAY){ fprintf(stderr,"Type Error: function returns array\n"); exit(1); }
    validate_type_specifier(fn->fun_type);
    for (int i=0;i<fn->fun_type->param_count;i++) {
        Type *param=fn->fun_type->params[i];
        if (param->kind==TYPE_VOID) {
            fprintf(stderr,"Type Error: parameter of function '%s' declared void\n",fn->name);
            exit(1);
        }
        if (param->kind==TYPE_ARRAY) fn->fun_type->params[i]=make_pointer_type(param->referenced);
        //a definition needs the size of every parameter and of the return value
        if (fn->has_body && param->kind==TYPE_STRUCTURE && !is_complete(param)) {
            fprintf(stderr,"Type Error: parameter of function '%s' has incomplete type\n",fn->name);
            exit(1);
        }
    }
    if (fn->has_body && fn->fun_type->ret->kind==TYPE_STRUCTURE && !is_complete(fn->fun_type->ret)) {
        fprintf(stderr,"Type Error: function '%s' returns an incomplete type\n",fn->name);
        exit(1);
    }

    int has_body=fn->has_body;
    int already_defined=0;
    int global=(fn->storage_class!=STORAGE_STATIC);

    Symbol *old_symbol=symbol_find(*symbols,fn->name);

    if (old_symbol) {
        if (old_symbol->type->kind!=TYPE_FUNCTION) {
            fprintf(
                stderr,
                "Type Error: '%s' redeclared as function\n",
                fn->name
            );
            exit(1);
        }

        if (!type_equal(old_symbol->type,fn->fun_type)) {
            fprintf(
                stderr,
                "Type Error: incompatible declarations of function '%s'\n",
                fn->name
            );
            exit(1);
        }

        already_defined=old_symbol->defined;

        if (already_defined && has_body) {
            fprintf(
                stderr,
                "Type Error: function '%s' defined more than once\n",
                fn->name
            );
            exit(1);
        }

        if (
            old_symbol->global &&
            fn->storage_class==STORAGE_STATIC
        ) {
            fprintf(
                stderr,
                "Type Error: static declaration of function '%s' follows non-static declaration\n",
                fn->name
            );
            exit(1);
        }

        global=old_symbol->global;
        old_symbol->defined=(already_defined || has_body);
        old_symbol->global=global;
        old_symbol->attr_type=SYMBOL_ATTR_FUNCTION;
    }
    else {
        symbol_add_function(
            symbols,
            fn->name,
            fn->fun_type,
            has_body,
            global
        );
    }

    if (!has_body) {
        return;
    }

    for(int i=0;i<fn->param_count;i++) {
        symbol_add_local(
            symbols,
            fn->params[i],
            fn->fun_type->params[i]
        );
    }

    current_return_type=fn->fun_type->ret;

    typecheck_block_items(
        fn->body,
        fn->body_count,
        symbols
    );
}

Symbol *typecheck_program(Program *prog) {
    if (!prog) {
        return NULL;
    }

    Symbol *symbols=NULL;

    for(int i=0;i<prog->declaration_count;i++) {
        Declaration *decl=prog->declarations[i];

        if (decl->type==DECL_FUN) {
            typecheck_function_declaration(
                decl->fun,
                &symbols
            );
        }
        else if (decl->type==DECL_STRUCT) {
            typecheck_struct_declaration(decl->structure);
        }
        else {
            typecheck_file_scope_variable_declaration(
                decl->var,
                &symbols
            );
        }
    }

    return symbols;
}

void check_labels_statement(Statement *stmt,LabelMap **map){
    if (stmt->type==STMT_LABEL){
        if (label_exists(*map,stmt->label)){
            fprintf(stderr,"Semantic Error: duplicate label '%s'\n",stmt->label);
            exit(1);
        }

        LabelMap *entry=malloc(sizeof(LabelMap));
        entry->name=strdup(stmt->label);
        entry->next=*map;
        *map=entry;

        check_labels_statement(stmt->if_stmt.then_branch,map);
    }

    else if (stmt->type==STMT_IF){
        check_labels_statement(stmt->if_stmt.then_branch,map);

        if (stmt->if_stmt.else_branch){
            check_labels_statement(stmt->if_stmt.else_branch,map);
        }
    }
    else if (stmt->type==STMT_COMPOUND){
        for(int i=0;i<stmt->block_count;i++){
            BlockItem *bi=stmt->block_items[i];
            if (bi->type==BI_STMT){
                check_labels_statement(bi->stmt,map);
            }
        }
    }
    else if (stmt->type==STMT_WHILE){
        check_labels_statement(stmt->while_stmt.body,map);
    }
    else if (stmt->type==STMT_DO_WHILE){
        check_labels_statement(stmt->do_while_stmt.body,map);
    }
    else if (stmt->type==STMT_FOR){
        check_labels_statement(stmt->for_stmt.body,map);
    }
    else if (stmt->type==STMT_SWITCH){
        check_labels_statement(stmt->switch_stmt.body,map);
    }
    else if (stmt->type==STMT_CASE){
        check_labels_statement(stmt->case_stmt.body,map);
    }
    else if (stmt->type==STMT_DEFAULT){
        check_labels_statement(stmt->default_stmt.body,map);
    }
}



void resolve_block_items(BlockItem **items,int count,IdentifierMap **map);

IdentifierMap *map_find(IdentifierMap *map, const char *name){
    while (map) {
        if (!map->is_tag && strcmp(map->user_name,name)==0) {
            return map;
        }
        map=map->next;
    }
    return NULL;
}

IdentifierMap *tag_find(IdentifierMap *map,const char *tag){
    while (map) {
        if (map->is_tag && strcmp(map->user_name,tag)==0) return map;
        map=map->next;
    }
    return NULL;
}

//find vairable in  the mapping table 
char *map_get(IdentifierMap *map,const char *name){
    IdentifierMap *entry=map_find(map,name);
    return entry ? entry->unique_name : NULL;
}

void map_add(IdentifierMap **map,
            const char *user_name,
            const char *unique_name,
            int from_current_block,
            int has_linkage) {
                IdentifierMap *entry=calloc(1,sizeof(IdentifierMap));
                entry->user_name=strdup(user_name);
                entry->unique_name=strdup(unique_name);
                entry->from_current_block=from_current_block;
                entry->has_linkage=has_linkage;
                entry->next=*map;
                *map=entry;
            }

IdentifierMap *copy_identifier_map(IdentifierMap *map){
    IdentifierMap *new_head=NULL;
    IdentifierMap **tail=&new_head;

    while(map){
        IdentifierMap *node=malloc(sizeof(IdentifierMap));
        node->user_name=strdup(map->user_name);
        node->unique_name=strdup(map->unique_name);
        node->from_current_block=0;
        node->has_linkage=map->has_linkage;
        node->is_tag=map->is_tag;
        node->is_union=map->is_union;
        node->next=NULL;

        *tail=node;
        tail=&node->next;

        map=map->next;
    }

    return new_head;
}

// C labels are function-scoped but .L symbols are file-scoped, so qualify each
// label with its function; '.' can't appear in an identifier, so names stay unique
static char *qualify_label(const char *fun_name,const char *label){
    char *name=malloc(strlen(fun_name)+strlen(label)+2);
    sprintf(name,"%s.%s",fun_name,label);
    return name;
}

void check_goto_statement(Statement *stmt,LabelMap *labels,const char *fun_name){
    if (stmt->type==STMT_GOTO){
        //check label exist
        if (!label_exists(labels,stmt->label)){
            fprintf(stderr, "Semantic Error: goto to undefined label '%s'\n", stmt->label);
            exit(1);
        }

        stmt->label=qualify_label(fun_name,stmt->label);
    }

    else if (stmt->type==STMT_LABEL){
        stmt->label=qualify_label(fun_name,stmt->label);
        check_goto_statement(stmt->if_stmt.then_branch,labels,fun_name);
    }

    else if (stmt->type==STMT_IF){
        check_goto_statement(stmt->if_stmt.then_branch,labels,fun_name);

        if (stmt->if_stmt.else_branch){
            check_goto_statement(stmt->if_stmt.else_branch,labels,fun_name);
        }
    }

    else if (stmt->type==STMT_COMPOUND){
        for(int i=0;i<stmt->block_count;i++){
            BlockItem *bi=stmt->block_items[i];
            if (bi->type==BI_STMT){
                check_goto_statement(bi->stmt,labels,fun_name);
            }
        }
    }

    else if (stmt->type==STMT_WHILE){
        check_goto_statement(stmt->while_stmt.body,labels,fun_name);
    }
    else if (stmt->type==STMT_DO_WHILE){
        check_goto_statement(stmt->do_while_stmt.body,labels,fun_name);
    }
    else if (stmt->type==STMT_FOR){
        check_goto_statement(stmt->for_stmt.body,labels,fun_name);
    }
    else if (stmt->type==STMT_SWITCH){
        check_goto_statement(stmt->switch_stmt.body,labels,fun_name);
    }
    else if (stmt->type==STMT_CASE){
        check_goto_statement(stmt->case_stmt.body,labels,fun_name);
    }
    else if (stmt->type==STMT_DEFAULT){
        check_goto_statement(stmt->default_stmt.body,labels,fun_name);
    }
}

//replace every structure tag in t with the unique tag currently in scope
Type *resolve_type(Type *t,IdentifierMap *map){
    switch (t->kind){
        case TYPE_STRUCTURE: {
            IdentifierMap *entry=tag_find(map,t->tag);
            if (!entry){
                fprintf(stderr,"Semantic Error: undeclared structure tag '%s'\n",t->tag);
                exit(1);
            }
            if (entry->is_union!=t->is_union){
                fprintf(stderr,"Semantic Error: tag '%s' used with the wrong kind of structure\n",t->tag);
                exit(1);
            }
            return make_structure_type(entry->unique_name,t->is_union);
        }
        case TYPE_POINTER:
            return make_pointer_type(resolve_type(t->referenced,map));
        case TYPE_ARRAY:
            return make_array_type(resolve_type(t->referenced,map),t->count);
        case TYPE_FUNCTION: {
            Type **params=t->param_count ? calloc(t->param_count,sizeof(Type*)) : NULL;
            for (int i=0;i<t->param_count;i++) params[i]=resolve_type(t->params[i],map);
            return make_function_type(params,t->param_count,resolve_type(t->ret,map));
        }
        default:
            return t;
    }
}

static char *make_unique_tag(const char *tag){
    static int tag_counter=0;
    char *name=malloc(strlen(tag)+16);
    sprintf(name,"%s.%d",tag,tag_counter++);
    return name;
}

//the tag enters the map before its members, so a structure can point to itself
void resolve_struct_declaration(StructDeclaration *decl,IdentifierMap **map){
    IdentifierMap *prev=tag_find(*map,decl->tag);
    char *unique;
    if (prev && prev->from_current_block){
        if (prev->is_union!=decl->is_union){
            fprintf(stderr,"Semantic Error: tag '%s' redeclared as a different kind of structure\n",decl->tag);
            exit(1);
        }
        unique=prev->unique_name;
    }else{
        unique=make_unique_tag(decl->tag);
        map_add(map,decl->tag,unique,1,0);
        (*map)->is_tag=1;
        (*map)->is_union=decl->is_union;
    }
    decl->tag=strdup(unique);
    for (int i=0;i<decl->member_count;i++) decl->members[i].type=resolve_type(decl->members[i].type,*map);
}

void resolve_expression(Exp *e,IdentifierMap *map){
    if (!e) return;
    switch (e->type){
        case EXP_DOT:
        case EXP_ARROW:
            resolve_expression(e->member.exp,map);
            break;

        case EXP_CONDITIONAL:
            resolve_expression(e->conditional.condition,map);
            resolve_expression(e->conditional.true_expr,map);
            resolve_expression(e->conditional.false_expr,map);
            break;

        case EXP_STRING:
        case EXP_CONSTANT:
            break;

        case EXP_CAST:
            e->cast.target_type=resolve_type(e->cast.target_type,map);
            resolve_expression(e->cast.exp,map);
            break;

        case EXP_COMPOUND_ASSIGN:
            resolve_expression(e->compound.lvalue,map);
            resolve_expression(e->compound.rvalue,map);
            break;
        case EXP_PREFIX_OP:
        case EXP_POSTFIX_OP:
            resolve_expression(e->inc_dec.lvalue, map);
            break;
        case EXP_VAR: {
            char *unique=map_get(map,e->var_name);
            if (!unique) {
                fprintf(stderr, "Semantic Error: Undeclared variable '%s'\n", e->var_name);
                exit(1);
            }
            free(e->var_name);
            e->var_name=strdup(unique);
            break;
        }

        case EXP_FUNCTION_CALL: {
            IdentifierMap *entry=map_find(map,e->function_call.name);

            if (!entry) {
                fprintf(stderr,
                        "Semantic Error: undeclared function '%s'\n",
                    e->function_call.name);
                exit(1);
            }

            free(e->function_call.name);
            e->function_call.name=strdup(entry->unique_name);

            for(int i=0;i<e->function_call.arg_count;i++) {
                resolve_expression(e->function_call.args[i],map);
            }
            
            break;
        }

        case EXP_ASSIGN:
            resolve_expression(e->assign.lvalue,map);
            resolve_expression(e->assign.rvalue,map);
            break;
        
        case EXP_UNARY:
            resolve_expression(e->unary.exp,map);
            break;
        
        case EXP_BINARY:
            resolve_expression(e->binary.left,map);
            resolve_expression(e->binary.right,map);
            break;

        case EXP_SUBSCRIPT:
            resolve_expression(e->subscript.left,map);
            resolve_expression(e->subscript.right,map);
            return;
        case EXP_DEREFERENCE:
            resolve_expression(e->deref.exp,map);
            break;

        case EXP_ADDR_OF:
            resolve_expression(e->addr_of.exp,map);
            break;

        case EXP_SIZEOF:
            resolve_expression(e->sizeof_exp,map);
            break;
        case EXP_SIZEOF_TYPE:
            e->sizeof_type=resolve_type(e->sizeof_type,map);
            break;
    }
}

char *resolve_local_name(const char *name,IdentifierMap **map){
    IdentifierMap *curr=*map;

    while(curr) {
        if (
            !curr->is_tag &&
            strcmp(curr->user_name,name)==0 &&
            curr->from_current_block
        ) {
            fprintf(
                stderr,
                "Semantic Error: duplicate declaration of '%s'\n",
                name
            );
            exit(1);
        }

        curr=curr->next;
    }

    char *unique=make_temporary();

    map_add(
        map,
        name,
        unique,
        1,
        0
    );

    return unique;
}

void resolve_file_scope_variable_declaration(
    VariableDeclaration *decl,
    IdentifierMap **map
) {
    decl->var_type=resolve_type(decl->var_type,*map);
    map_add(
        map,
        decl->name,
        decl->name,
        1,
        1
    );
}

void resolve_local_variable_declaration(
    VariableDeclaration *decl,
    IdentifierMap **map
) {
    decl->var_type=resolve_type(decl->var_type,*map);
    IdentifierMap *prev=map_find(*map,decl->name);

    if (prev && prev->from_current_block) {
        if (!(
            prev->has_linkage &&
            decl->storage_class==STORAGE_EXTERN
        )) {
            fprintf(
                stderr,
                "Semantic Error: conflicting local declarations of '%s'\n",
                decl->name
            );
            exit(1);
        }
    }

    if (decl->storage_class==STORAGE_EXTERN) {
        map_add(
            map,
            decl->name,
            decl->name,
            1,
            1
        );

        return;
    }

    char *unique=make_temporary();

    map_add(
        map,
        decl->name,
        unique,
        1,
        0
    );

    if (decl->init) {
        resolve_initializer(decl->init,*map);
    }

    free(decl->name);
    decl->name=strdup(unique);
}

void resolve_function_declaration(
    Function *fn,
    IdentifierMap **map
) {
    IdentifierMap *prev=map_find(*map,fn->name);

    if (
        prev &&
        prev->from_current_block &&
        !prev->has_linkage
    ) {
        fprintf(
            stderr,
            "Semantic Error: conflicting function declaration '%s'\n",
            fn->name
        );
        exit(1);
    }

    fn->fun_type=resolve_type(fn->fun_type,*map);
    map_add(
        map,
        fn->name,
        fn->name,
        1,
        1
    );

    IdentifierMap *inner_map=copy_identifier_map(*map);

    for(int i=0;i<fn->param_count;i++) {
        char *unique=resolve_local_name(
            fn->params[i],
            &inner_map
        );

        free(fn->params[i]);
        fn->params[i]=strdup(unique);
    }

    if (fn->has_body) {
        resolve_block_items(
            fn->body,
            fn->body_count,
            &inner_map
        );
    }
}


void resolve_statement(Statement *stmt,IdentifierMap *map){
    if (stmt->type==STMT_RETURN || stmt->type==STMT_EXPRESSION){
        if (stmt->exp){
            resolve_expression(stmt->exp,map);
        }
    }
    else if (stmt->type==STMT_IF){
        // resolve if condition statement
        resolve_expression(stmt->if_stmt.condition,map);

        //resolve if true statement
        resolve_statement(stmt->if_stmt.then_branch,map);

        //if have else statement, resolve it
        if (stmt->if_stmt.else_branch){
            resolve_statement(stmt->if_stmt.else_branch,map);
        }
    }
    else if (stmt->type==STMT_LABEL){
        resolve_statement(stmt->if_stmt.then_branch,map);
    }
    else if (stmt->type==STMT_COMPOUND){
        //inner block gets a copy of current map
        IdentifierMap *inner_map=copy_identifier_map(map);
        resolve_block_items(stmt->block_items,stmt->block_count,&inner_map);
    }
    else if (stmt->type==STMT_WHILE){
        resolve_expression(stmt->while_stmt.condition,map);
        resolve_statement(stmt->while_stmt.body,map);
    }
    else if (stmt->type==STMT_DO_WHILE){
        resolve_statement(stmt->do_while_stmt.body,map);
        resolve_expression(stmt->do_while_stmt.condition,map);
    }
    else if (stmt->type==STMT_FOR){
        IdentifierMap *inner_map=copy_identifier_map(map);

        resolve_for_init(stmt->for_stmt.init,&inner_map);

        if (stmt->for_stmt.condition){
            resolve_expression(stmt->for_stmt.condition,inner_map);
        }

        if (stmt->for_stmt.post){
            resolve_expression(stmt->for_stmt.post,inner_map);
        }

        resolve_statement(stmt->for_stmt.body,inner_map);
    }
    else if (stmt->type==STMT_BREAK || stmt->type==STMT_CONTINUE){
        return;
    }
    else if (stmt->type==STMT_SWITCH){
        resolve_expression(stmt->switch_stmt.control,map);
        resolve_statement(stmt->switch_stmt.body,map);
    }
    else if (stmt->type==STMT_CASE){
        resolve_expression(stmt->case_stmt.value_exp,map);
        resolve_statement(stmt->case_stmt.body,map);
    }
    else if (stmt->type==STMT_DEFAULT){
        resolve_statement(stmt->default_stmt.body,map);
    }

    //don't need deal with STMT_NULL
}

void resolve_block_items(BlockItem **items,int count,IdentifierMap **map){
    for(int i=0;i<count;i++){
        BlockItem *bi=items[i];

        if (bi->type==BI_DECL){
            if (bi->decl->type==DECL_STRUCT){
                resolve_struct_declaration(bi->decl->structure,map);
            }
            else if (bi->decl->type==DECL_VAR){
                resolve_local_variable_declaration(
                    bi->decl->var,
                    map
                );
            }
            else {
                Function *fn=bi->decl->fun;

                if (fn->has_body){
                    fprintf(
                        stderr,
                        "Semantic Error: nested function definition '%s'\n",
                        fn->name
                    );
                    exit(1);
                }

                if (fn->storage_class==STORAGE_STATIC){
                    fprintf(
                        stderr,
                        "Semantic Error: block-scope function declaration '%s' cannot be static\n",
                        fn->name
                    );
                    exit(1);
                }

                resolve_function_declaration(
                    fn,
                    map
                );
            }
        }
        else if (bi->type==BI_STMT){
            resolve_statement(
                bi->stmt,
                *map
            );
        }
    }
}

void label_block_items(BlockItem **items,int count ,char *current_break_label,char *current_continue_label){
    for(int i=0;i<count;i++){
        BlockItem *bi=items[i];
        if (bi->type==BI_STMT){
            label_statement(bi->stmt,current_break_label,current_continue_label);
        }
    }
}

void label_statement(Statement *stmt,char *current_break_label,char *current_continue_label){
    if (!stmt) return;

    if (stmt->type==STMT_BREAK){
        if (!current_break_label){
            fprintf(stderr,"Label Error: Break statement outside of loop\n");
            exit(1);
        }
        stmt->loop_label=strdup(current_break_label);
    }

    else if (stmt->type==STMT_CONTINUE){
        if (!current_continue_label){
            fprintf(stderr, "Semantic Error: continue statement outside of loop\n");
            exit(1);
        }
        stmt->loop_label=strdup(current_continue_label);
    }
    else if (stmt->type==STMT_WHILE){
        char *new_label=make_label("loop");
        stmt->loop_label=strdup(new_label);
        label_statement(stmt->while_stmt.body,new_label,new_label);
    }
    else if (stmt->type==STMT_DO_WHILE){
        char *new_label=make_label("loop");
        stmt->loop_label=strdup(new_label);
        label_statement(stmt->do_while_stmt.body,new_label,new_label);
    }
    else if (stmt->type==STMT_FOR){
        char *new_label=make_label("loop");
        stmt->loop_label=strdup(new_label);
        label_statement(stmt->for_stmt.body,new_label,new_label);
    }
    else if (stmt->type==STMT_SWITCH){
        char *new_label=make_label("switch");
        stmt->loop_label=strdup(new_label);
        label_statement(stmt->switch_stmt.body,new_label,current_continue_label);
    }
    else if (stmt->type==STMT_CASE){
        label_statement(stmt->case_stmt.body,current_break_label,current_continue_label);
    }
    else if (stmt->type==STMT_DEFAULT){
        label_statement(stmt->default_stmt.body,current_break_label,current_continue_label);
    }
    else if (stmt->type==STMT_IF){
        label_statement(stmt->if_stmt.then_branch,current_break_label,current_continue_label);
        if (stmt->if_stmt.else_branch){
            label_statement(stmt->if_stmt.else_branch,current_break_label,current_continue_label);
        }
    }
    else if (stmt->type==STMT_LABEL){
        label_statement(stmt->if_stmt.then_branch,current_break_label,current_continue_label);
    }
    else if (stmt->type==STMT_COMPOUND){
        label_block_items(stmt->block_items,stmt->block_count,current_break_label,current_continue_label);
    }
}

//eval case/default expression
/*
Fold an already type-checked constant expression. Integer arithmetic runs in
long (wrapping through unsigned to avoid host overflow), then every node is
wrapped to its own type, so results match what gcc computes, e.g.
(1 << 31) is INT_MIN rather than 2^31. Operands of an unsigned type are
already non-negative or raw bit patterns, so their division, shifts and
comparisons run in unsigned long. Double operands fold with host double ops.
*/
static int const_is_true(Const c){
    return c.type==CONST_DOUBLE ? c.dvalue!=0 : c.value!=0;
}

static int eval_double_binary(BinaryOpType op,double l,double r,Type *t,Const *out){
    switch (op){
        case BINARY_ADD: out->dvalue=l+r; break;
        case BINARY_SUB: out->dvalue=l-r; break;
        case BINARY_MULT: out->dvalue=l*r; break;
        case BINARY_DIV: out->dvalue=l/r; break;
        case BINARY_EQ: *out=make_const(t,l==r); return 1;
        case BINARY_NEQ: *out=make_const(t,l!=r); return 1;
        case BINARY_LT: *out=make_const(t,l<r); return 1;
        case BINARY_LTE: *out=make_const(t,l<=r); return 1;
        case BINARY_GT: *out=make_const(t,l>r); return 1;
        case BINARY_GTE: *out=make_const(t,l>=r); return 1;
        default: return 0;
    }
    out->type=CONST_DOUBLE;
    return 1;
}

static int eval_const_value(Exp *e,Const *out){
    switch(e->type){
        case EXP_CONSTANT:
            *out=e->constant;
            return 1;

        case EXP_CAST:
            return eval_const_expr(e->cast.exp,out);

        case EXP_SIZEOF:
        case EXP_SIZEOF_TYPE:
            *out=sizeof_value(e);
            return 1;

        case EXP_UNARY: {
            Const c;
            if (!eval_const_expr(e->unary.exp,&c)) return 0;
            long v=c.value;

            switch (e->unary.op){
                case UNARY_NEGATION:
                    if (c.type==CONST_DOUBLE){
                        out->type=CONST_DOUBLE;
                        out->dvalue=-c.dvalue;
                        return 1;
                    }
                    *out=make_const(e->exp_type,(long)(0UL-(unsigned long)v));
                    return 1;
                case UNARY_COMPLEMENT: *out=make_const(e->exp_type,~v); return 1;
                case UNARY_NOT: *out=make_const(e->exp_type,!const_is_true(c)); return 1;
            }
            
            return 0;
        }

        case EXP_BINARY:{
            Const lc,rc;
            if (!eval_const_expr(e->binary.left,&lc)) return 0;
            if (!eval_const_expr(e->binary.right,&rc)) return 0;

            Type *t=e->exp_type;
            BinaryOpType op=e->binary.op;

            if (op==BINARY_LOGICAL_AND){
                *out=make_const(t,const_is_true(lc) && const_is_true(rc));
                return 1;
            }
            if (op==BINARY_LOGICAL_OR){
                *out=make_const(t,const_is_true(lc) || const_is_true(rc));
                return 1;
            }

            if (lc.type==CONST_DOUBLE){
                return eval_double_binary(op,lc.dvalue,rc.dvalue,t,out);
            }

            long l=lc.value,r=rc.value;
            unsigned long ul=(unsigned long)l;
            unsigned long ur=(unsigned long)r;

            if (!type_is_signed(e->binary.left->exp_type)){
                switch (op){
                    case BINARY_DIV:
                        if (ur==0) return 0;
                        *out=make_const(t,(long)(ul/ur));
                        return 1;
                    case BINARY_REM:
                        if (ur==0) return 0;
                        *out=make_const(t,(long)(ul%ur));
                        return 1;
                    case BINARY_RSHIFT: *out=make_const(t,(long)(ul>>(r&63))); return 1;
                    case BINARY_LT: *out=make_const(t,ul<ur); return 1;
                    case BINARY_LTE: *out=make_const(t,ul<=ur); return 1;
                    case BINARY_GT: *out=make_const(t,ul>ur); return 1;
                    case BINARY_GTE: *out=make_const(t,ul>=ur); return 1;
                    default: break;
                }
            }

            long v;
            switch (op){
                case BINARY_ADD : v=(long)(ul+ur); break;
                case BINARY_SUB: v=(long)(ul-ur); break;
                case BINARY_MULT: v=(long)(ul*ur); break;
                case BINARY_DIV:
                    if (r==0) return 0;
                    v=(r==-1) ? (long)(0UL-ul) : l/r;
                    break;
                case BINARY_REM:
                    if (r==0) return 0;
                    v=(r==-1) ? 0 : l%r;
                    break;

                case BINARY_LSHIFT: v=(long)(ul<<(r&63)); break;
                case BINARY_RSHIFT: v=l>>(r&63); break;
                case BINARY_SHR: v=(long)(ul>>(r&63)); break;
                
                case BINARY_BITWISE_AND: v=l&r; break;
                case BINARY_BITWISE_OR: v=l|r; break;
                case BINARY_BITWISE_XOR: v=l^r; break;

                case BINARY_EQ: v=(l==r); break;
                case BINARY_NEQ: v=(l!=r); break;
                case BINARY_LT: v=(l<r); break;
                case BINARY_LTE: v=(l<=r); break;
                case BINARY_GT: v=(l>r); break;
                case BINARY_GTE: v=(l>=r); break;
                default: return 0;
            }

            *out=make_const(t,v);
            return 1;
        }

        case EXP_CONDITIONAL:{
            Const cond;
            if (!eval_const_expr(e->conditional.condition,&cond)) return 0;
            if (const_is_true(cond)) return eval_const_expr(e->conditional.true_expr,out);
            return eval_const_expr(e->conditional.false_expr,out);
        }

        default:
            return 0;
    }
}

static int eval_const_expr(Exp *e,Const *out){
    if (!e || !eval_const_value(e,out)) {
        return 0;
    }

    *out=convert_const(*out,e->exp_type);
    return 1;
}

static int switch_case_exists(SwitchCaseInfo *cases,long value){
    while(cases){
        if (cases->value==value) return 1;
        cases=cases->next;
    }
    return 0;
}

static void add_switch_case(Statement *switch_stmt,long value,const char *label){
    SwitchCaseInfo *node=calloc(1,sizeof(SwitchCaseInfo));
    node->value=value;
    node->label=strdup(label);
    node->next=NULL;

    if (!switch_stmt->switch_stmt.cases){
        switch_stmt->switch_stmt.cases=node;
        return;
    }

    SwitchCaseInfo *curr=switch_stmt->switch_stmt.cases;
    while(curr->next) curr=curr->next;
    curr->next=node;
}

void collect_switch_cases_block_items(BlockItem **items,int count,Statement *current_switch);

void collect_switch_cases_statement(Statement *stmt,Statement *current_switch){
    if (!stmt) return;

    switch (stmt->type){
        case STMT_SWITCH:
            stmt->switch_stmt.cases=NULL;
            stmt->switch_stmt.default_label=NULL;
            collect_switch_cases_statement(stmt->switch_stmt.body,stmt);
            return;

        case STMT_CASE: {
            if (!current_switch){
                fprintf(stderr, "Semantic Error: case label outside of switch\n");
                exit(1);
            }

            Const case_value;
            if (!eval_const_expr(stmt->case_stmt.value_exp,&case_value)){
                fprintf(stderr, "Semantic Error: case label is not an integer constant expression\n");
                exit(1);
            }

            long value=convert_const(case_value,current_switch->switch_stmt.control->exp_type).value;

            if (switch_case_exists(current_switch->switch_stmt.cases,value)){
                fprintf(stderr, "Semantic Error: duplicate case value %ld\n",value);
                exit(1);
            }

            stmt->case_stmt.value=value;
            stmt->case_stmt.case_label=make_label("case");
            add_switch_case(current_switch,value,stmt->case_stmt.case_label);

            collect_switch_cases_statement(stmt->case_stmt.body,current_switch);
            return;
        }

        case STMT_DEFAULT:{
            if (!current_switch){
                fprintf(stderr, "Semantic Error: default label outside of switch\n");
                exit(1);
            }

            if (current_switch->switch_stmt.default_label){
                fprintf(stderr, "Semantic Error: multiple default labels in one switch\n");
                exit(1);
            }

            stmt->default_stmt.default_label=make_label("default");
            current_switch->switch_stmt.default_label=strdup(stmt->default_stmt.default_label);

            collect_switch_cases_statement(stmt->default_stmt.body,current_switch);
            return;

        }

        case STMT_IF:
            collect_switch_cases_statement(stmt->if_stmt.then_branch,current_switch);
            if (stmt->if_stmt.else_branch){
                collect_switch_cases_statement(stmt->if_stmt.else_branch,current_switch);
            }
            return;

        case STMT_LABEL:
            collect_switch_cases_statement(stmt->if_stmt.then_branch,current_switch);
            return;

        case STMT_COMPOUND:
            collect_switch_cases_block_items(stmt->block_items,stmt->block_count,current_switch);
            return;

        case STMT_WHILE:
            collect_switch_cases_statement(stmt->while_stmt.body,current_switch);
            return;

        case STMT_FOR:
            collect_switch_cases_statement(stmt->for_stmt.body,current_switch);
            return;

        case STMT_DO_WHILE:
            collect_switch_cases_statement(stmt->do_while_stmt.body,current_switch);
            return;

        default:
            return;
    }
}

void collect_switch_cases_block_items(BlockItem **items,int count ,Statement *current_switch){
    for (int i=0;i<count;i++){
        BlockItem *bi=items[i];
        if (bi->type==BI_STMT){
            collect_switch_cases_statement(bi->stmt,current_switch);
        }
    }
}

void validate_program_pass(Function *fn) {
    if (!fn || !fn->has_body) {
        return;
    }

    LabelMap *labels=NULL;

    for(int i=0;i<fn->body_count;i++){
        BlockItem *bi=fn->body[i];

        if (bi->type==BI_STMT){
            check_labels_statement(
                bi->stmt,
                &labels
            );
        }
    }

    for(int i=0;i<fn->body_count;i++){
        BlockItem *bi=fn->body[i];

        if (bi->type==BI_STMT){
            check_goto_statement(
                bi->stmt,
                labels,
                fn->name
            );
        }
    }

    label_block_items(
        fn->body,
        fn->body_count,
        NULL,
        NULL
    );
}

//case values are converted to the control's type, so this runs after type checking
void collect_program_switch_cases(Program *prog){
    for(int i=0;i<prog->declaration_count;i++) {
        Declaration *decl=prog->declarations[i];

        if (decl->type==DECL_FUN && decl->fun->has_body) {
            collect_switch_cases_block_items(
                decl->fun->body,
                decl->fun->body_count,
                NULL
            );
        }
    }
}

void resolve_program(Program *prog){
    if (!prog) {
        return;
    }

    IdentifierMap *map=NULL;

    for(int i=0;i<prog->declaration_count;i++) {
        Declaration *decl=prog->declarations[i];

        if (decl->type==DECL_STRUCT) {
            resolve_struct_declaration(decl->structure,&map);
        }
        else if (decl->type==DECL_VAR) {
            resolve_file_scope_variable_declaration(
                decl->var,
                &map
            );
        }
        else {
            resolve_function_declaration(
                decl->fun,
                &map
            );
        }
    }

    for(int i=0;i<prog->declaration_count;i++) {
        Declaration *decl=prog->declarations[i];

        if (decl->type==DECL_FUN) {
            validate_program_pass(
                decl->fun
            );
        }
    }
}

typedef struct QbeFunction QbeFunction;
static void lower_block_items(BlockItem **items,int count,QbeFunction *function);

#include "qbe_types.inc"
#include "qbe_emit.inc"

//Lower C expressions and statements into QBE IR.
void lower_declaration(VariableDeclaration *decl,QbeFunction *function);
void lower_statement(Statement *stmt,QbeFunction *function);
static char *make_loop_target(const char *kind,const char *loop_id);
static void lower_label(QbeFunction *function,const char *label);
static void lower_jump(QbeFunction *function,const char *label);
static void lower_jz(QbeFunction *function,LoweredValue *cond,const char *label);
static void lower_jnz(QbeFunction *function,LoweredValue *cond,const char *label);
static void lower_for_init(ForInit *init,QbeFunction *function);
static void emit_switch_dispatch(
    QbeFunction *function,
    LoweredValue *control,
    Type *control_type,
    SwitchCaseInfo *cases,
    const char *default_label,
    const char *break_label
);

static LoweredValue *make_lowering_temp(QbeFunction *function,Type *type){
    char *name=make_temporary();
    symbol_add_local(function->symbols,name,type);
    return lowered_variable(name);
}

static void emit_src_dst(
    QbeFunction *function,
    LoweringOp type,
    LoweredValue *src,
    LoweredValue *dst
){
    LoweringOperation *inst=calloc(1,sizeof(LoweringOperation));
    inst->type=type;
    inst->src=src;
    inst->dst=dst;
    qbe_emit_operation(function,inst);
}

//convert val from one type to another; no instruction when the types match
static LoweredValue *lower_cast(
    QbeFunction *function,
    LoweredValue *val,
    Type *from,
    Type *to
){
    if (type_equal(from,to)){
        return val;
    }
    if (to->kind==TYPE_DOUBLE && is_character_type(from)){
        val=lower_cast(function,val,from,type_int());
        return lower_cast(function,val,type_int(),to);
    }
    if (from->kind==TYPE_DOUBLE && is_character_type(to)){
        val=lower_cast(function,val,from,type_int());
        return lower_cast(function,val,type_int(),to);
    }

    LoweredValue *dst=make_lowering_temp(function,to);
    LoweringOp type;
    if (to->kind==TYPE_DOUBLE){
        type=type_is_signed(from) ? LOWER_INT_TO_DOUBLE : LOWER_UINT_TO_DOUBLE;
    }else if (from->kind==TYPE_DOUBLE){
        type=type_is_signed(to) ? LOWER_DOUBLE_TO_INT : LOWER_DOUBLE_TO_UINT;
    }else if (type_size(from)==type_size(to)){
        type=LOWER_COPY;
    }else if (type_size(from)>type_size(to)){
        type=LOWER_TRUNCATE;
    }else{
        type=type_is_signed(from) ? LOWER_SIGN_EXTEND : LOWER_ZERO_EXTEND;
    }
    emit_src_dst(function,type,val,dst);
    return dst;
}

typedef enum {
    LVALUE_PLAIN, //val is the object itself
    LVALUE_DEREF, //val points to the object
    LVALUE_SUBOBJECT //the object sits offset bytes into the aggregate variable base
} LoweredLvalueKind;

typedef struct {
    LoweredLvalueKind kind;
    LoweredValue *val; //PLAIN, DEREF
    char *base; //SUBOBJECT
    int offset; //SUBOBJECT
} LoweredLvalue;

static LoweredLvalue plain_lvalue(LoweredValue *val){ return (LoweredLvalue){LVALUE_PLAIN,val,NULL,0}; }
static LoweredLvalue deref_lvalue(LoweredValue *ptr){ return (LoweredLvalue){LVALUE_DEREF,ptr,NULL,0}; }

LoweredValue *lower_expression(Exp *e,QbeFunction *function);

static LoweredValue *lower_binary(
    QbeFunction *function,BinaryOpType op,LoweredValue *left,LoweredValue *right,
    Type *lt,Type *rt,Type *result
){
    if ((op==BINARY_ADD || op==BINARY_SUB) && (is_pointer(lt) || is_pointer(rt))){
        if (is_pointer(lt) && is_pointer(rt)){
            LoweredValue *bytes=make_lowering_temp(function,type_long());
            LoweringOperation *sub=calloc(1,sizeof(LoweringOperation));
            sub->type=LOWER_BINARY;
            sub->binary_op=BINARY_SUB;
            sub->src=left;
            sub->src2=right;
            sub->dst=bytes;
            qbe_emit_operation(function,sub);
            LoweredValue *scale=lowered_constant(make_const(type_long(),type_size(lt->referenced)));
            return lower_binary(function,BINARY_DIV,bytes,scale,type_long(),type_long(),type_long());
        }
        if (!is_pointer(lt)){
            LoweredValue *swap=left;
            left=right;
            right=swap;
            lt=rt;
        }
        if (op==BINARY_SUB){
            LoweredValue *negative=make_lowering_temp(function,type_long());
            LoweringOperation *neg=calloc(1,sizeof(LoweringOperation));
            neg->type=LOWER_UNARY;
            neg->unary_op=UNARY_NEGATION;
            neg->src=right;
            neg->dst=negative;
            qbe_emit_operation(function,neg);
            right=negative;
        }
        LoweredValue *dst=make_lowering_temp(function,result);
        LoweringOperation *add=calloc(1,sizeof(LoweringOperation));
        add->type=LOWER_ADD_PTR;
        add->src=left;
        add->src2=right;
        add->scale=type_size(lt->referenced);
        add->dst=dst;
        qbe_emit_operation(function,add);
        return dst;
    }
    LoweredValue *dst=make_lowering_temp(function,result);
    LoweringOperation *bin=calloc(1,sizeof(LoweringOperation));
    bin->type=LOWER_BINARY;
    bin->binary_op=op;
    bin->src=left;
    bin->src2=right;
    bin->dst=dst;
    qbe_emit_operation(function,bin);
    return dst;
}

//ptr + offset bytes, as a new char-scaled pointer temporary
static LoweredValue *emit_byte_offset(QbeFunction *function,LoweredValue *ptr,int offset,Type *pointer_type){
    if (offset==0) return ptr;
    LoweredValue *dst=make_lowering_temp(function,pointer_type);
    LoweringOperation *add=calloc(1,sizeof(LoweringOperation));
    add->type=LOWER_ADD_PTR;
    add->src=ptr;
    add->src2=lowered_constant(make_const(type_long(),offset));
    add->scale=1;
    add->dst=dst;
    qbe_emit_operation(function,add);
    return dst;
}

static int member_offset(Type *structure,const char *name){
    return member_find(complete_struct_entry(structure),name)->offset;
}

LoweredLvalue lower_lvalue(Exp *e,QbeFunction *function){
    switch (e->type){
        case EXP_STRING:
            return plain_lvalue(lowered_variable(e->string.name));
        case EXP_VAR:
            return plain_lvalue(lowered_variable(e->var_name));
        case EXP_SUBSCRIPT: {
            Exp *ptr=e->subscript.left,*idx=e->subscript.right;
            if (!is_pointer(ptr->exp_type)){ Exp *swap=ptr; ptr=idx; idx=swap; }
            LoweredValue *p=lower_expression(ptr,function),*i=lower_expression(idx,function);
            return deref_lvalue(lower_binary(function,BINARY_ADD,p,i,ptr->exp_type,idx->exp_type,ptr->exp_type));
        }
        case EXP_DEREFERENCE:
            return deref_lvalue(lower_expression(e->deref.exp,function));
        case EXP_DOT: {
            int offset=member_offset(e->member.exp->exp_type,e->member.name);
            LoweredLvalue inner=lower_lvalue(e->member.exp,function);
            switch (inner.kind){
                case LVALUE_PLAIN:
                    return (LoweredLvalue){LVALUE_SUBOBJECT,NULL,inner.val->var_name,offset};
                case LVALUE_SUBOBJECT:
                    inner.offset+=offset;
                    return inner;
                case LVALUE_DEREF:
                    return deref_lvalue(emit_byte_offset(function,inner.val,offset,make_pointer_type(e->exp_type)));
            }
            break;
        }
        case EXP_ARROW: {
            int offset=member_offset(e->member.exp->exp_type->referenced,e->member.name);
            LoweredValue *ptr=lower_expression(e->member.exp,function);
            return deref_lvalue(emit_byte_offset(function,ptr,offset,make_pointer_type(e->exp_type)));
        }
        default:
            break;
    }
    //not an lvalue, e.g. a structure returned by a call: its value is the object
    return plain_lvalue(lower_expression(e,function));
}

static void emit_copy_offset(QbeFunction *function,LoweringOp type,LoweredValue *src,LoweredValue *dst,int offset){
    LoweringOperation *copy=calloc(1,sizeof(LoweringOperation));
    copy->type=type;
    copy->src=src;
    copy->dst=dst;
    copy->offset=offset;
    qbe_emit_operation(function,copy);
}

LoweredValue *emit_lvalue_load(LoweredLvalue lv,Type *t,QbeFunction *function){
    if (lv.kind==LVALUE_PLAIN){
        return lv.val;
    }

    LoweredValue *dst=make_lowering_temp(function,t);
    if (lv.kind==LVALUE_DEREF){
        emit_src_dst(function,LOWER_LOAD,lv.val,dst);
    }else{
        emit_copy_offset(function,LOWER_COPY_FROM_OFFSET,lowered_variable(lv.base),dst,lv.offset);
    }
    return dst;
}

//returns the value of the assignment expression
LoweredValue *emit_lvalue_store(LoweredLvalue lv,LoweredValue *v,QbeFunction *function){
    switch (lv.kind){
        case LVALUE_PLAIN: emit_src_dst(function,LOWER_COPY,v,lv.val); break;
        case LVALUE_DEREF: emit_src_dst(function,LOWER_STORE,v,lv.val); break;
        case LVALUE_SUBOBJECT: emit_copy_offset(function,LOWER_COPY_TO_OFFSET,v,lowered_variable(lv.base),lv.offset); break;
    }
    return v;
}

// Lower an expression while preserving its C evaluation order.
//
// Handles:
//   constants
//   variables
//   unary expressions
//   binary expressions
//   assignment
//   compound assignment
//   ++ / --
//   conditional (?:)
//   dereference and address-of
//   short-circuit logical operators (&&, ||)
LoweredValue *lower_expression(Exp *e,QbeFunction *function){
    if (e->type==EXP_STRING) return lowered_variable(e->string.name);
    if (e->type==EXP_CONSTANT){
        return lowered_constant(e->constant);
    }
    else if (e->type==EXP_SIZEOF || e->type==EXP_SIZEOF_TYPE){
        return lowered_constant(sizeof_value(e));
    }
    else if (e->type==EXP_CAST){
        LoweredValue *inner=lower_expression(e->cast.exp,function);
        if (e->exp_type->kind==TYPE_VOID) return NULL;
        return lower_cast(function,inner,e->cast.exp->exp_type,e->cast.target_type);
    }
    else if (e->type==EXP_FUNCTION_CALL) {
        int arg_count= e->function_call.arg_count;
        LoweredValue **args=NULL;

        if (arg_count > 0) {
            args = calloc(
                (size_t)arg_count,
                sizeof(LoweredValue*)
            );
        }

        //orderly calculate arguments
        for(int i=0; i< arg_count;i++){
            args[i]=lower_expression(
                e->function_call.args[i],
                function
            );
        }

        LoweredValue *dst = e->exp_type->kind==TYPE_VOID ? NULL : make_lowering_temp(function,e->exp_type);

        LoweringOperation *call = calloc(1,sizeof(LoweringOperation));

        call->type = LOWER_FUN_CALL;
        call->fun_name = strdup(e->function_call.name);
        call->args = args;
        call->arg_count = arg_count;
        call->dst = dst;

        qbe_emit_operation(function,call);

        return dst;
    }
    else if (e->type==EXP_CONDITIONAL){
        char *false_label=make_label("cond_false");
        char *end_label=make_label("cond_end");
        //a void conditional keeps its jumps but has no value to copy
        LoweredValue *dst=e->exp_type->kind==TYPE_VOID ? NULL : make_lowering_temp(function,e->exp_type);

        //1. calculate condition
        LoweredValue *cond=lower_expression(e->conditional.condition,function);

        //2. JumpIfZero(cond,false_label)
        LoweringOperation *jz=calloc(1,sizeof(LoweringOperation));
        jz->type=LOWER_JZ;
        jz->src=cond;
        jz->label_name=strdup(false_label);
        qbe_emit_operation(function,jz);

        //3. calculate true_expr，and copy to dst
        LoweredValue *v1=lower_expression(e->conditional.true_expr,function);
        if (dst) emit_src_dst(function,LOWER_COPY,v1,dst);

        //4. jump(end_label) skip false_expr
        LoweringOperation *jmp=calloc(1,sizeof(LoweringOperation));
        jmp->type=LOWER_JUMP;
        jmp->label_name=strdup(end_label);
        qbe_emit_operation(function,jmp);

        //5. label(false_label)
        LoweringOperation *l_false=calloc(1,sizeof(LoweringOperation));
        l_false->type=LOWER_LABEL;
        l_false->label_name=strdup(false_label);
        qbe_emit_operation(function,l_false);


        //6. calculate false_expr，and copy to dst
        LoweredValue *v2=lower_expression(e->conditional.false_expr,function);
        if (dst) emit_src_dst(function,LOWER_COPY,v2,dst);

        //7. label(end_label)
        LoweringOperation *l_end=calloc(1,sizeof(LoweringOperation));
        l_end->type=LOWER_LABEL;
        l_end->label_name=strdup(end_label);
        qbe_emit_operation(function,l_end);

        return dst;

    }
    else if (e->type==EXP_COMPOUND_ASSIGN){
        LoweredLvalue lv=lower_lvalue(e->compound.lvalue,function);
        LoweredValue *rhs_val=lower_expression(e->compound.rvalue,function);

        //the type checker converted the rvalue to the type the operation runs in
        Type *lhs_type=e->compound.lvalue->exp_type;
        Type *op_type=e->compound.rvalue->exp_type;
        LoweredValue *lhs_val=emit_lvalue_load(lv,lhs_type,function);

        Type *calculation_type=is_pointer(lhs_type) ? lhs_type : op_type;
        LoweredValue *left=is_pointer(lhs_type) ? lhs_val : lower_cast(function,lhs_val,lhs_type,op_type);
        LoweredValue *tmp=lower_binary(function,e->compound.op,left,rhs_val,calculation_type,op_type,calculation_type);
        return emit_lvalue_store(lv,lower_cast(function,tmp,calculation_type,lhs_type),function);
    }
    //  ++ / --
    else if (e->type==EXP_PREFIX_OP || e->type==EXP_POSTFIX_OP){
        LoweredLvalue lv=lower_lvalue(e->inc_dec.lvalue,function);
        Type *lhs_type=e->inc_dec.lvalue->exp_type;
        LoweredValue *lhs_val=emit_lvalue_load(lv,lhs_type,function);
        Type *op_type=integer_promotion(lhs_type);
        LoweredValue *one_val=lowered_constant(make_const(is_pointer(lhs_type) ? type_long() : op_type,1));
        BinaryOpType op=e->inc_dec.is_increment ? BINARY_ADD :BINARY_SUB;

        LoweredValue *old_val=NULL;

        //if is a++ (postfix)，need to backup old value，because the expression want old value
        if (e->type==EXP_POSTFIX_OP){
            old_val=make_lowering_temp(function,lhs_type);
            LoweringOperation *save_old=calloc(1,sizeof(LoweringOperation));
            save_old->type=LOWER_COPY;
            save_old->src=lhs_val;
            save_old->dst=old_val;
            qbe_emit_operation(function,save_old);
        }

        LoweredValue *promoted=lower_cast(function,lhs_val,lhs_type,op_type);
        LoweredValue *tmp=lower_binary(function,op,promoted,one_val,op_type,is_pointer(lhs_type) ? type_long() : op_type,op_type);
        tmp=lower_cast(function,tmp,op_type,lhs_type);

        //soter new value to a
        emit_lvalue_store(lv,tmp,function);

        return (e->type==EXP_POSTFIX_OP) ? old_val : tmp;
    }
    else if (e->type==EXP_VAR){
        return lowered_variable(e->var_name);
    }
    else if (e->type==EXP_ASSIGN){
        LoweredLvalue lv=lower_lvalue(e->assign.lvalue,function);
        //calculate right side value
        LoweredValue *rhs_val=lower_expression(e->assign.rvalue,function);

        //the value is what was stored, and a later call may change a source variable
        if (rhs_val->type==LOWER_VALUE_VAR){
            LoweredValue *stored=make_lowering_temp(function,e->exp_type);
            emit_src_dst(function,LOWER_COPY,rhs_val,stored);
            rhs_val=stored;
        }

        return emit_lvalue_store(lv,rhs_val,function);
    }
    else if (e->type==EXP_DEREFERENCE || e->type==EXP_SUBSCRIPT || e->type==EXP_DOT || e->type==EXP_ARROW){
        return emit_lvalue_load(lower_lvalue(e,function),e->exp_type,function);
    }
    else if (e->type==EXP_ADDR_OF){
        LoweredLvalue lv=lower_lvalue(e->addr_of.exp,function);
        //&*p is p: neither operator is evaluated
        if (lv.kind==LVALUE_DEREF){
            return lv.val;
        }

        LoweredValue *dst=make_lowering_temp(function,e->exp_type);
        LoweredValue *object=lv.kind==LVALUE_PLAIN ? lv.val : lowered_variable(lv.base);
        emit_src_dst(function,LOWER_GET_ADDRESS,object,dst);
        return lv.kind==LVALUE_SUBOBJECT ? emit_byte_offset(function,dst,lv.offset,e->exp_type) : dst;
    }
    else if (e->type==EXP_UNARY){
        //deal with inner expression first,get sorce operator
        LoweredValue *src=lower_expression(e->unary.exp,function);

        //build a temporal variable for dest
        LoweredValue *dst=make_lowering_temp(function,e->exp_type);

        LoweringOperation *inst=calloc(1, sizeof(LoweringOperation));
        inst->type=LOWER_UNARY;
        inst->unary_op=e->unary.op;
        inst->src=src;
        inst->dst=dst;
        qbe_emit_operation(function,inst);

        //return temporal variable，let outter layer function can use it
        return dst;
    }
    else if (e->type==EXP_BINARY){

        //deal with && Short-circuiting  logic
        if (e->binary.op==BINARY_LOGICAL_AND){
            char *false_label=make_label("and_false");
            char *end_label=make_label("and_end");
            LoweredValue *dst=make_lowering_temp(function,type_int());

            // calculate left exp
            LoweredValue *v1=lower_expression(e->binary.left,function);
            // if v1  is zero， jump to false label
            LoweringOperation *jz=calloc(1,sizeof(LoweringOperation));
            jz->type=LOWER_JZ;
            jz->src=v1;
            jz->label_name=strdup(false_label);
            qbe_emit_operation(function,jz);

            //calculate right exp
            LoweredValue *v2=lower_expression(e->binary.right,function);
            // if v2 is zero，jump fase label
            LoweringOperation *jz2=calloc(1,sizeof(LoweringOperation));
            jz2->type=LOWER_JZ;
            jz2->src=v2;
            jz2->label_name=strdup(false_label);
            qbe_emit_operation(function,jz2);

            // if execute here，it's mean v1,v2 result is non-zero
            LoweringOperation *cp1=calloc(1,sizeof(LoweringOperation));
            cp1->type=LOWER_COPY;
            cp1->src=lowered_constant(make_const(type_int(),1));
            cp1->dst=dst;
            qbe_emit_operation(function,cp1);

            LoweringOperation *jmp=calloc(1,sizeof(LoweringOperation));
            jmp->type=LOWER_JUMP;
            jmp->label_name=strdup(end_label);
            qbe_emit_operation(function,jmp);

            // false label : result setting 0
            LoweringOperation *l_false=calloc(1,sizeof(LoweringOperation));
            l_false->type=LOWER_LABEL;
            l_false->label_name=strdup(false_label);
            qbe_emit_operation(function,l_false);

            LoweringOperation *cp0=calloc(1,sizeof(LoweringOperation));
            cp0->type=LOWER_COPY;
            cp0->src=lowered_constant(make_const(type_int(),0));
            cp0->dst=dst;
            qbe_emit_operation(function,cp0);

            //end label
            LoweringOperation *l_end=calloc(1,sizeof(LoweringOperation));
            l_end->type=LOWER_LABEL;
            l_end->label_name=strdup(end_label);
            qbe_emit_operation(function,l_end);

            return dst;
        }

        // deal with ||  Short-circuiting  logic
        if (e->binary.op==BINARY_LOGICAL_OR){
            char *true_label=make_label("or_true");
            char *end_label=make_label("or_end");
            LoweredValue *dst=make_lowering_temp(function,type_int());

            LoweredValue *v1=lower_expression(e->binary.left,function);
            // if v1 not zero ，jump true label
            LoweringOperation *jnz=calloc(1,sizeof(LoweringOperation));
            jnz->type=LOWER_JNZ;
            jnz->src=v1;
            jnz->label_name=strdup(true_label);
            qbe_emit_operation(function,jnz);

            LoweredValue *v2=lower_expression(e->binary.right,function);
            // if v2 not zero ，jump true label
            LoweringOperation *jnz2=calloc(1,sizeof(LoweringOperation));
            jnz2->type=LOWER_JNZ;
            jnz2->src=v2;
            jnz2->label_name=strdup(true_label);
            qbe_emit_operation(function,jnz2);

            // both result all 0
            LoweringOperation *cp0=calloc(1,sizeof(LoweringOperation));
            cp0->type=LOWER_COPY;
            cp0->src=lowered_constant(make_const(type_int(),0));
            cp0->dst=dst;
            qbe_emit_operation(function,cp0);

            LoweringOperation *jmp=calloc(1,sizeof(LoweringOperation));
            jmp->type=LOWER_JUMP;
            jmp->label_name=strdup(end_label);
            qbe_emit_operation(function,jmp);

            //true label
            LoweringOperation *l_true=calloc(1,sizeof(LoweringOperation));
            l_true->type=LOWER_LABEL;
            l_true->label_name=strdup(true_label);
            qbe_emit_operation(function,l_true);

            LoweringOperation *cp1=calloc(1,sizeof(LoweringOperation));
            cp1->type=LOWER_COPY;
            cp1->src=lowered_constant(make_const(type_int(),1));
            cp1->dst=dst;
            qbe_emit_operation(function,cp1);

            //end label
            LoweringOperation *l_end=calloc(1,sizeof(LoweringOperation));
            l_end->type=LOWER_LABEL;
            l_end->label_name=strdup(end_label);
            qbe_emit_operation(function,l_end);

            return dst;
        }

        //deal with normal binary or logic operator(EQ,NEQ,LT,GT,etc)

        //deal with left side expression，get result position v1
        LoweredValue *v1=lower_expression(e->binary.left,function);

        LoweredValue *v2=lower_expression(e->binary.right,function);

        return lower_binary(function,e->binary.op,v1,v2,e->binary.left->exp_type,e->binary.right->exp_type,e->exp_type);
    }

    return NULL;
}

// Lower a statement to QBE IR.
//
// Handles:
//   return
//   expression
//   if / else
//   goto
//   label
void lower_statement(Statement *stmt,QbeFunction *function){
    if (stmt->type==STMT_RETURN){
        LoweredValue *val=stmt->exp ? lower_expression(stmt->exp,function) : NULL;
        LoweringOperation *ret=calloc(1,sizeof(LoweringOperation));
        ret->type=LOWER_RETURN;
        ret->src=val;
        qbe_emit_operation(function,ret);
    }else if (stmt->type==STMT_LABEL){
        LoweringOperation *lab=calloc(1,sizeof(LoweringOperation));
        lab->type=LOWER_LABEL;
        lab->label_name=strdup(stmt->label);

        qbe_emit_operation(function,lab);

        lower_statement(stmt->if_stmt.then_branch,function);
    }
    else if (stmt->type==STMT_GOTO){
       LoweringOperation *jmp=calloc(1,sizeof(LoweringOperation));
       jmp->type=LOWER_JUMP;
       jmp->label_name=strdup(stmt->label);

       qbe_emit_operation(function,jmp);
    }
    else if (stmt->type==STMT_EXPRESSION){
        if (stmt->exp){
            lower_expression(stmt->exp,function);
        }
    }
    else if (stmt->type==STMT_IF){
        LoweredValue *cond=lower_expression(stmt->if_stmt.condition,function);
        char *end_label=make_label("if_end");

        if (stmt->if_stmt.else_branch){
            //have else branch condition
            char *else_label=make_label("if_else");

            //JumpIfZero(cond,else_label)
            LoweringOperation *jz=calloc(1,sizeof(LoweringOperation));
            jz->type=LOWER_JZ;
            jz->src=cond;
            jz->label_name=strdup(else_label);
            qbe_emit_operation(function,jz);

            // execute then section
            lower_statement(stmt->if_stmt.then_branch,function);

            //jump(end_label)(execute then，and skip else section)
            LoweringOperation *jmp=calloc(1,sizeof(LoweringOperation));
            jmp->type=LOWER_JUMP;
            jmp->label_name=strdup(end_label);
            qbe_emit_operation(function,jmp);

            //label(else_label)
            LoweringOperation *l_else=calloc(1,sizeof(LoweringOperation));
            l_else->type=LOWER_LABEL;
            l_else->label_name=strdup(else_label);
            qbe_emit_operation(function,l_else);

            lower_statement(stmt->if_stmt.else_branch,function);

        }else{
            //no else branch situation，condition if it's false just jump to end_label
            //JumpIfZero(cond,else_label)
            LoweringOperation *jz=calloc(1,sizeof(LoweringOperation));
            jz->type=LOWER_JZ;
            jz->src=cond;
            jz->label_name=strdup(end_label);
            qbe_emit_operation(function,jz);

            //execute then section
            lower_statement(stmt->if_stmt.then_branch,function);
        }

        //label(end_label)
        LoweringOperation *l_end=calloc(1,sizeof(LoweringOperation));
        l_end->type=LOWER_LABEL;
        l_end->label_name=strdup(end_label);
        qbe_emit_operation(function,l_end);
    }
    else if(stmt->type==STMT_COMPOUND){
        lower_block_items(stmt->block_items,stmt->block_count,function);
    }
    else if (stmt->type==STMT_NULL){
        return;
    }
    else if (stmt->type==STMT_BREAK){
        char *break_label=make_loop_target("break",stmt->loop_label);
        lower_jump(function,break_label);
    }
    else if (stmt->type==STMT_CONTINUE){
        char *continue_label=make_loop_target("continue",stmt->loop_label);
        lower_jump(function,continue_label);
    }
    else if (stmt->type==STMT_WHILE){
        char *continue_label=make_loop_target("continue",stmt->loop_label);
        char *break_label=make_loop_target("break",stmt->loop_label);

        lower_label(function,continue_label);

        LoweredValue *cond=lower_expression(stmt->while_stmt.condition,function);
        lower_jz(function,cond,break_label);

        lower_statement(stmt->while_stmt.body,function);

        lower_jump(function,continue_label);
        lower_label(function,break_label);
    }
    else if (stmt->type==STMT_DO_WHILE){
        char *start_label=make_loop_target("start",stmt->loop_label);
        char *continue_label=make_loop_target("continue",stmt->loop_label);
        char *break_label=make_loop_target("break",stmt->loop_label);

        lower_label(function,start_label);

        lower_statement(stmt->do_while_stmt.body,function);

        lower_label(function,continue_label);

        LoweredValue *cond=lower_expression(stmt->do_while_stmt.condition,function);
        lower_jnz(function,cond,start_label);

        lower_label(function,break_label);

    }
    else if (stmt->type==STMT_FOR){
        char *start_label=make_loop_target("start",stmt->loop_label);
        char *continue_label=make_loop_target("continue",stmt->loop_label);
        char *break_label=make_loop_target("break",stmt->loop_label);

        lower_for_init(stmt->for_stmt.init,function);

        lower_label(function,start_label);

        if (stmt->for_stmt.condition){
            LoweredValue *cond=lower_expression(stmt->for_stmt.condition,function);
            lower_jz(function,cond,break_label);
        }

        lower_statement(stmt->for_stmt.body,function);

        lower_label(function,continue_label);

        if (stmt->for_stmt.post){
            (void)lower_expression(stmt->for_stmt.post,function);
        }

        lower_jump(function,start_label);
        lower_label(function,break_label);
    }
    else if (stmt->type==STMT_SWITCH){
        char *break_label=make_loop_target("break",stmt->loop_label);

        LoweredValue *control=lower_expression(stmt->switch_stmt.control,function);

        emit_switch_dispatch(
            function,
            control,
            stmt->switch_stmt.control->exp_type,
            stmt->switch_stmt.cases,
            stmt->switch_stmt.default_label,
            break_label
        );

        lower_statement(stmt->switch_stmt.body,function);

        lower_label(function,break_label);
    }
    else if (stmt->type==STMT_CASE){
        lower_label(function,stmt->case_stmt.case_label);
        lower_statement(stmt->case_stmt.body,function);
    }
    else if (stmt->type==STMT_DEFAULT){
        lower_label(function,stmt->default_stmt.default_label);
        lower_statement(stmt->default_stmt.body,function);
    }
}

static void emit_switch_dispatch(
    QbeFunction *function,
    LoweredValue *control,
    Type *control_type,
    SwitchCaseInfo *cases,
    const char *default_label,
    const char *break_label
){
    for(SwitchCaseInfo *c=cases;c;c=c->next){
        LoweredValue *is_match=make_lowering_temp(function,type_int());

        LoweringOperation *cmp=calloc(1,sizeof(LoweringOperation));
        cmp->type=LOWER_BINARY;
        cmp->binary_op=BINARY_EQ;
        cmp->src=control;
        cmp->src2=lowered_constant(make_const(control_type,c->value));
        cmp->dst=is_match;
        qbe_emit_operation(function,cmp);

        lower_jnz(function,is_match,c->label);

    }

    if (default_label){
        lower_jump(function,default_label);
    }else{
        lower_jump(function,break_label);
    }
}

static void lower_initializer(Initializer *init,char *name,int offset,int aggregate,QbeFunction *function){
    if (!init->compound && init->type->kind==TYPE_ARRAY && init->exp->type==EXP_STRING){
        ByteString bytes=init->exp->string.bytes;
        for (unsigned long i=0;i<init->type->count;i++){
            long value=i<(unsigned long)bytes.length ? (unsigned char)bytes.data[i] : 0;
            LoweringOperation *copy=calloc(1,sizeof(LoweringOperation));
            copy->type=LOWER_COPY_TO_OFFSET; copy->offset=offset+(int)i;
            copy->src=lowered_constant(make_const(init->type->referenced,value));
            copy->dst=lowered_variable(name); qbe_emit_operation(function,copy);
        }
    }else if (init->compound && init->type->kind==TYPE_STRUCTURE){
        StructEntry *entry=complete_struct_entry(init->type);
        for (int i=0;i<init->count;i++) lower_initializer(init->items[i],name,offset+entry->members[i].offset,1,function);
    }else if (init->compound){
        int step=type_size(init->type->referenced);
        for (int i=0;i<init->count;i++) lower_initializer(init->items[i],name,offset+i*step,1,function);
    }else{
        LoweredValue *src=lower_expression(init->exp,function);
        LoweringOperation *copy=calloc(1,sizeof(LoweringOperation));
        copy->type=aggregate ? LOWER_COPY_TO_OFFSET : LOWER_COPY;
        copy->src=src; copy->dst=lowered_variable(name); copy->offset=offset; qbe_emit_operation(function,copy);
    }
}

void lower_declaration(VariableDeclaration *decl,QbeFunction *function){
    if (decl && decl->storage_class==STORAGE_NONE && decl->init) lower_initializer(decl->init,decl->name,0,decl->init->compound || decl->var_type->kind==TYPE_ARRAY,function);
}

static void lower_block_items(BlockItem **items,int count,QbeFunction *function){
    for (int i=0;i<count;i++){
        BlockItem *bi=items[i];
        if (bi->type==BI_STMT){
            lower_statement(bi->stmt,function);
        }else if (bi->type==BI_DECL){
            if (bi->decl->type==DECL_VAR){
                lower_declaration(bi->decl->var,function);
            }else{
                continue;
            }
        }
    }
}

static char *make_loop_target(const char *kind,const char *loop_id){
    size_t len=strlen(kind)+1+strlen(loop_id)+1;
    char *name=malloc(len);
    snprintf(name,len,"%s_%s",kind,loop_id);
    return name;
}

static void lower_label(QbeFunction *function,const char *label){
    LoweringOperation *inst=calloc(1,sizeof(LoweringOperation));
    inst->type=LOWER_LABEL;
    inst->label_name=strdup(label);
    qbe_emit_operation(function,inst);
}

static void lower_jump(QbeFunction *function,const char *label){
    LoweringOperation *inst=calloc(1,sizeof(LoweringOperation));
    inst->type=LOWER_JUMP;
    inst->label_name=strdup(label);
    qbe_emit_operation(function,inst);
}

static void lower_jz(QbeFunction *function,LoweredValue *cond,const char *label){
    LoweringOperation *inst=calloc(1,sizeof(LoweringOperation));
    inst->type=LOWER_JZ;
    inst->src=cond;
    inst->label_name=strdup(label);
    qbe_emit_operation(function,inst);
}

static void lower_jnz(QbeFunction *function,LoweredValue *cond,const char *label){
    LoweringOperation *inst=calloc(1,sizeof(LoweringOperation));
    inst->type=LOWER_JNZ;
    inst->src=cond;
    inst->label_name=strdup(label);
    qbe_emit_operation(function,inst);
}

static void lower_for_init(ForInit *init,QbeFunction *function){
    if (!init) return;

    if (init->type==FOR_INIT_DECL){
        lower_declaration(init->decl,function);
    }else{
        if (init->exp){
            (void)lower_expression(init->exp,function);
        }
    }
}

char *read_file(const char *filename){
    FILE *f=fopen(filename,"rb");
    if (!f){
        perror(filename);
        return NULL;
    }

    fseek(f,0,SEEK_END);
    long length=ftell(f);
    fseek(f,0,SEEK_SET);

    char *buffer=malloc(length+1);
    if (buffer){
        size_t bytes_read =fread(buffer,1,length,f);
        buffer[bytes_read ]='\0';
    }

    fclose(f);

    return buffer;
}

#include "compiler_driver.inc"

int main(int argc,char *argv[]){
    char *input_path=NULL;
    enum { STAGE_LEX, STAGE_PARSE, STAGE_VALIDATE, STAGE_IR, STAGE_CODEGEN, STAGE_RUN };
    int stage=STAGE_RUN;
    int s_flag=0;
    int c_flag=0;
    char *libs[argc];
    int lib_count=0;

    for(int i=1;i<argc;i++){
        if (strcmp(argv[i],"--lex")==0){
            stage=STAGE_LEX;
            continue;
        }
        else if (strcmp(argv[i],"--parse")==0){
            stage=STAGE_PARSE;
            continue;
        }
        else if (strcmp(argv[i], "--validate") == 0) {
            stage=STAGE_VALIDATE;
            continue;
        }
        else if (strcmp(argv[i],"--qbe")==0 || strcmp(argv[i],"--tacky")==0){
            stage=STAGE_IR;
            continue;
        }
        else if (strcmp(argv[i],"--codegen")==0){
            stage=STAGE_CODEGEN;
            continue;
        }
        else if (strcmp(argv[i],"-S")==0){
            s_flag=1;
            continue;
        }
        else if (strcmp(argv[i],"-c")==0){
            c_flag=1;
            continue;
        }
        else if (strncmp(argv[i],"-l",2)==0){
            libs[lib_count++]=argv[i];
            continue;
        }
        else if (argv[i][0]!='-'){
            input_path =argv[i];
        }
    }

    if (!input_path ){
        fprintf(stderr, "Usage: %s [--lex|--parse|--validate|--qbe|--codegen|-S|-c] file.c [-lLIB]\n", argv[0]);
        return 1;
    }

    
    char *input=read_file(input_path);
    if (!input){
        fprintf(stderr, "Error: Could not read file %s\n", input_path);
        return 1;
    }

    //lex
    lex(input,input_path);
    if (stage==STAGE_LEX){
        return 0;
    }

    //parse
    Program *prog = parse_program();
    if (stage==STAGE_PARSE){
        return 0;
    }

    //semantic analysis

    //identifer resolution
    resolve_program(prog);

    //type checking
    Symbol *symbols=typecheck_program(prog);
    collect_program_switch_cases(prog);

    if (stage==STAGE_VALIDATE){ //--validate
        return 0;
    }

    if (stage==STAGE_IR){
        emit_qbe_program(stdout,prog,&symbols);
        if (fflush(stdout)!=0 || ferror(stdout)){
            perror("stdout");
            return 1;
        }
        return 0;
    }

    return compile_qbe(prog,&symbols,input_path,stage==STAGE_CODEGEN,s_flag,c_flag,libs,lib_count);
}
