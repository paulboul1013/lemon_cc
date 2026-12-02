typedef enum {
    QBE_TEMP,
    QBE_GLOBAL,
    QBE_CONSTANT
} QbeRefKind;

typedef struct {
    QbeRefKind kind;
    union {
        unsigned temp;
        const char *global;
        long constant;
    };
} QbeRef;

typedef struct QbeSlot {
    Symbol *symbol;
    Type *type;
    QbeRef address;
    int address_taken;
    struct QbeSlot *next;
} QbeSlot;

struct QbeFunction {
    FILE *body;
    Symbol **symbols;
    Type *return_type;
    QbeSlot *slots;
    unsigned next_temp;
    unsigned next_block;
    int terminated;
};

static QbeRef qbe_temp(QbeFunction *function){
    return (QbeRef){.kind=QBE_TEMP, .temp=function->next_temp++};
}

static QbeRef qbe_constant(long value){
    return (QbeRef){.kind=QBE_CONSTANT, .constant=value};
}

static QbeRef qbe_global(const char *name){
    return (QbeRef){.kind=QBE_GLOBAL, .global=name};
}

static void qbe_ref(FILE *out,QbeRef ref){
    switch (ref.kind){
        case QBE_TEMP: fprintf(out,"%%v%u",ref.temp); break;
        case QBE_GLOBAL: fprintf(out,"$%s",ref.global); break;
        case QBE_CONSTANT: fprintf(out,"%ld",ref.constant); break;
    }
}

static Symbol *qbe_symbol(QbeFunction *function,const char *name){
    Symbol *symbol=symbol_find(*function->symbols,name);
    if (!symbol){
        fprintf(stderr,"QBE Error: missing symbol '%s'\n",name);
        exit(1);
    }
    return symbol;
}

static Type *qbe_operand_type(QbeFunction *function,LoweredValue *value){
    if (value->type==LOWER_VALUE_CONSTANT) return const_exp_type(value->constant);
    return qbe_symbol(function,value->var_name)->type;
}

static int qbe_is_aggregate(Type *type){
    return type->kind==TYPE_ARRAY || type->kind==TYPE_STRUCTURE;
}

static QbeSlot *qbe_stack_slot(QbeFunction *function,Type *type,Symbol *symbol){
    QbeSlot *slot=malloc(sizeof(*slot));
    if (!slot){
        perror("QBE stack slot");
        exit(1);
    }
    *slot=(QbeSlot){
        .symbol=symbol, .type=type, .address=qbe_temp(function), .next=function->slots
    };
    function->slots=slot;
    return slot;
}

static QbeSlot *qbe_local_slot(QbeFunction *function,Symbol *symbol){
    for (QbeSlot *slot=function->slots;slot;slot=slot->next){
        if (slot->symbol==symbol) return slot;
    }
    return qbe_stack_slot(function,symbol->type,symbol);
}

static QbeRef qbe_address(QbeFunction *function,Symbol *symbol){
    if (symbol->attr_type!=SYMBOL_ATTR_LOCAL) return qbe_global(symbol->name);
    return qbe_local_slot(function,symbol)->address;
}

static void qbe_definition(QbeFunction *function,QbeRef dst,char type,const char *op,QbeRef src){
    FILE *out=function->body;
    fputc('\t',out);
    qbe_ref(out,dst);
    fprintf(out," =%c %s ",type,op);
    qbe_ref(out,src);
}

static QbeRef qbe_unary(QbeFunction *function,char type,const char *op,QbeRef src){
    QbeRef dst=qbe_temp(function);
    qbe_definition(function,dst,type,op,src);
    fputc('\n',function->body);
    return dst;
}

static QbeRef qbe_binary(QbeFunction *function,char type,const char *op,QbeRef left,QbeRef right){
    QbeRef dst=qbe_temp(function);
    FILE *out=function->body;
    qbe_definition(function,dst,type,op,left);
    fputs(", ",out);
    qbe_ref(out,right);
    fputc('\n',out);
    return dst;
}

static QbeRef qbe_offset(QbeFunction *function,QbeRef address,int offset){
    if (offset==0) return address;
    return qbe_binary(function,'l',"add",address,qbe_constant(offset));
}

static QbeRef qbe_load(QbeFunction *function,Type *type,QbeRef address){
    if (qbe_is_aggregate(type)) return address;

    char result=qbe_value_type(type);
    char op[]="loadx";
    op[4]=result;
    if (is_character_type(type)){
        return qbe_unary(function,result,type_is_signed(type) ? "loadsb" : "loadub",address);
    }
    return qbe_unary(function,result,op,address);
}

static void qbe_store(QbeFunction *function,Type *type,QbeRef value,QbeRef address){
    FILE *out=function->body;
    int aggregate=qbe_is_aggregate(type);
    if (aggregate){
        fputs("\tblit ",out);
    }else{
        fprintf(out,"\tstore%c ",is_character_type(type) ? 'b' : qbe_value_type(type));
    }
    qbe_ref(out,value);
    fputs(", ",out);
    qbe_ref(out,address);
    if (aggregate) fprintf(out,", %d",type_size(type));
    fputc('\n',out);
}

static QbeRef qbe_operand(QbeFunction *function,LoweredValue *value){
    if (value->type==LOWER_VALUE_CONSTANT){
        Const c=value->constant;
        if (c.type==CONST_DOUBLE){
            long bits;
            memcpy(&bits,&c.dvalue,sizeof(bits));
            return qbe_constant(bits);
        }
        return qbe_constant(c.value);
    }
    Symbol *symbol=qbe_symbol(function,value->var_name);
    return qbe_load(function,symbol->type,qbe_address(function,symbol));
}

static QbeRef qbe_object_address(QbeFunction *function,LoweredValue *value){
    return qbe_address(function,qbe_symbol(function,value->var_name));
}

static QbeRef qbe_abi_operand(QbeFunction *function,Type *type,LoweredValue *value){
    QbeRef ref=qbe_operand(function,value);
    // QBE can read a full eightbyte when passing or returning a partial one.
    if (type->kind==TYPE_STRUCTURE && ref.kind==QBE_GLOBAL && type_size(type)%8){
        QbeRef slot=qbe_stack_slot(function,type,NULL)->address;
        qbe_store(function,type,ref,slot);
        return slot;
    }
    return ref;
}

static QbeRef qbe_compare(
    QbeFunction *function,Type *type,BinaryOpType operation,QbeRef left,QbeRef right
){
    static const char *relations[]={
        [BINARY_EQ]="eq", [BINARY_NEQ]="ne", [BINARY_LT]="lt",
        [BINARY_LTE]="le", [BINARY_GT]="gt", [BINARY_GTE]="ge"
    };
    const char *sign="";
    if (type->kind!=TYPE_DOUBLE && operation!=BINARY_EQ && operation!=BINARY_NEQ){
        sign=type_is_signed(type) ? "s" : "u";
    }
    char op[8];
    snprintf(op,sizeof(op),"c%s%s%c",sign,relations[operation],qbe_value_type(type));
    return qbe_binary(function,'w',op,left,right);
}

static const char *qbe_arithmetic(BinaryOpType op,Type *type){
    int is_unsigned=type->kind!=TYPE_DOUBLE && !type_is_signed(type);
    switch (op){
        case BINARY_ADD: return "add";
        case BINARY_SUB: return "sub";
        case BINARY_MULT: return "mul";
        case BINARY_DIV: return is_unsigned ? "udiv" : "div";
        case BINARY_REM: return is_unsigned ? "urem" : "rem";
        case BINARY_LSHIFT: return "shl";
        case BINARY_RSHIFT: return is_unsigned ? "shr" : "sar";
        case BINARY_BITWISE_AND: return "and";
        case BINARY_BITWISE_OR: return "or";
        case BINARY_BITWISE_XOR: return "xor";
        default:
            fprintf(stderr,"QBE Error: invalid binary operation\n");
            exit(1);
    }
}

static QbeRef qbe_conversion(QbeFunction *function,LoweringOperation *inst,Type *from,Type *to,QbeRef src){
    char dst_type=qbe_value_type(to);
    const char *op;
    switch (inst->type){
        case LOWER_SIGN_EXTEND:
            op=is_character_type(from) ? "extsb" : "extsw";
            break;
        case LOWER_ZERO_EXTEND:
            op=is_character_type(from) ? "extub" : "extuw";
            break;
        case LOWER_DOUBLE_TO_INT: op="dtosi"; break;
        case LOWER_DOUBLE_TO_UINT: op="dtoui"; break;
        case LOWER_INT_TO_DOUBLE:
            op=qbe_value_type(from)=='w' ? "swtof" : "sltof";
            break;
        case LOWER_UINT_TO_DOUBLE:
            op=qbe_value_type(from)=='w' ? "uwtof" : "ultof";
            break;
        case LOWER_COPY: case LOWER_TRUNCATE:
            // A narrow store uses the low bits of its integer operand.
            return src;
        default:
            fprintf(stderr,"QBE Error: invalid conversion operation\n");
            exit(1);
    }
    return qbe_unary(function,dst_type,op,src);
}

static void qbe_emit_call(QbeFunction *function,LoweringOperation *inst){
    FILE *out=function->body;
    Type *signature=qbe_symbol(function,inst->fun_name)->type;
    QbeRef *args=inst->arg_count ? malloc((size_t)inst->arg_count*sizeof(*args)) : NULL;
    for (int i=0;i<inst->arg_count;i++){
        args[i]=qbe_abi_operand(function,signature->params[i],inst->args[i]);
    }

    QbeRef result={0};
    fputc('\t',out);
    if (inst->dst){
        result=qbe_temp(function);
        qbe_ref(out,result);
        fputs(" =",out);
        qbe_abi_type(out,signature->ret);
        fputc(' ',out);
    }
    fprintf(out,"call $%s(",inst->fun_name);
    for (int i=0;i<inst->arg_count;i++){
        if (i) fputs(", ",out);
        qbe_abi_type(out,signature->params[i]);
        fputc(' ',out);
        qbe_ref(out,args[i]);
    }
    fputs(")\n",out);
    free(args);
    if (inst->dst){
        qbe_store(function,signature->ret,result,qbe_object_address(function,inst->dst));
    }
}

static void qbe_emit_branch(QbeFunction *function,LoweringOperation *inst){
    FILE *out=function->body;
    QbeRef condition=qbe_operand(function,inst->src);
    Type *type=qbe_operand_type(function,inst->src);
    if (qbe_value_type(type)!='w'){
        condition=qbe_compare(function,type,BINARY_NEQ,condition,qbe_constant(0));
    }

    unsigned fallthrough=function->next_block++;
    fputs("\tjnz ",out);
    qbe_ref(out,condition);
    if (inst->type==LOWER_JZ){
        fprintf(out,", @.flow.%u, @.label.%s\n",fallthrough,inst->label_name);
    }else{
        fprintf(out,", @.label.%s, @.flow.%u\n",inst->label_name,fallthrough);
    }
    fprintf(out,"@.flow.%u\n",fallthrough);
}

static void qbe_emit_return(QbeFunction *function,LoweredValue *value){
    FILE *out=function->body;
    if (value){
        QbeRef result=qbe_abi_operand(function,function->return_type,value);
        fputs("\tret ",out);
        qbe_ref(out,result);
        fputc('\n',out);
    }else{
        fputs("\tret\n",out);
    }
    function->terminated=1;
}

static void qbe_emit_assignment(QbeFunction *function,LoweringOperation *inst){
    Type *dst_type=qbe_operand_type(function,inst->dst);
    Type *src_type=qbe_operand_type(function,inst->src);
    QbeRef dst=qbe_object_address(function,inst->dst);
    QbeRef src;

    switch (inst->type){
        case LOWER_GET_ADDRESS: {
            Symbol *symbol=qbe_symbol(function,inst->src->var_name);
            src=qbe_address(function,symbol);
            if (symbol->attr_type==SYMBOL_ATTR_LOCAL)
                qbe_local_slot(function,symbol)->address_taken=1;
            break;
        }
        case LOWER_LOAD:
            src=qbe_load(function,dst_type,qbe_operand(function,inst->src));
            break;
        case LOWER_COPY_FROM_OFFSET: {
            QbeRef base=qbe_object_address(function,inst->src);
            src=qbe_load(function,dst_type,qbe_offset(function,base,inst->offset));
            break;
        }
        case LOWER_UNARY: {
            QbeRef value=qbe_operand(function,inst->src);
            switch (inst->unary_op){
                case UNARY_NOT:
                    src=qbe_compare(function,src_type,BINARY_EQ,value,qbe_constant(0));
                    break;
                case UNARY_NEGATION:
                    src=qbe_unary(function,qbe_value_type(dst_type),"neg",value);
                    break;
                case UNARY_COMPLEMENT:
                    src=qbe_binary(function,qbe_value_type(dst_type),"xor",value,qbe_constant(-1));
                    break;
            }
            break;
        }
        case LOWER_BINARY: {
            QbeRef left=qbe_operand(function,inst->src);
            QbeRef right=qbe_operand(function,inst->src2);
            if (is_comparison_op(inst->binary_op)){
                src=qbe_compare(function,src_type,inst->binary_op,left,right);
            }else{
                const char *op=qbe_arithmetic(inst->binary_op,src_type);
                src=qbe_binary(function,qbe_value_type(dst_type),op,left,right);
            }
            break;
        }
        case LOWER_ADD_PTR: {
            QbeRef base=qbe_operand(function,inst->src);
            QbeRef index=qbe_operand(function,inst->src2);
            if (inst->scale!=1) index=qbe_binary(function,'l',"mul",index,qbe_constant(inst->scale));
            src=qbe_binary(function,'l',"add",base,index);
            break;
        }
        default:
            src=qbe_conversion(function,inst,src_type,dst_type,qbe_operand(function,inst->src));
            break;
    }
    qbe_store(function,dst_type,src,dst);
}

static void qbe_emit_operation(QbeFunction *function,LoweringOperation *inst){
    FILE *out=function->body;
    if (inst->type==LOWER_LABEL){
        fprintf(out,"@.label.%s\n",inst->label_name);
        function->terminated=0;
    }else{
        if (function->terminated){
            fprintf(out,"@.flow.%u\n",function->next_block++);
            function->terminated=0;
        }
        switch (inst->type){
            case LOWER_RETURN:
                qbe_emit_return(function,inst->src);
                break;
            case LOWER_JUMP:
                fprintf(out,"\tjmp @.label.%s\n",inst->label_name);
                function->terminated=1;
                break;
            case LOWER_JZ: case LOWER_JNZ:
                qbe_emit_branch(function,inst);
                break;
            case LOWER_FUN_CALL:
                qbe_emit_call(function,inst);
                break;
            case LOWER_STORE: {
                QbeRef src=qbe_operand(function,inst->src);
                QbeRef dst=qbe_operand(function,inst->dst);
                qbe_store(function,qbe_operand_type(function,inst->src),src,dst);
                break;
            }
            case LOWER_COPY_TO_OFFSET: {
                QbeRef src=qbe_operand(function,inst->src);
                QbeRef base=qbe_object_address(function,inst->dst);
                QbeRef dst=qbe_offset(function,base,inst->offset);
                qbe_store(function,qbe_operand_type(function,inst->src),src,dst);
                break;
            }
            default:
                qbe_emit_assignment(function,inst);
                break;
        }
    }

    free(inst->label_name);
    free(inst->fun_name);
    free(inst->args);
    free(inst);
}

static void qbe_emit_implicit_return(QbeFunction *function){
    FILE *out=function->body;
    Type *type=function->return_type;
    // Callers may discard the result of a non-void function that falls through.
    if (type->kind==TYPE_VOID){
        fputs("\tret\n",out);
    }else if (type->kind==TYPE_STRUCTURE){
        QbeSlot *slot=qbe_stack_slot(function,type,NULL);
        fputs("\tret ",out);
        qbe_ref(out,slot->address);
        fputc('\n',out);
    }else{
        fputs("\tret 0\n",out);
    }
}

static void qbe_emit_slot(QbeFunction *function,QbeSlot *slot){
    FILE *out=function->body;
    Type *type=slot->type;
    int aggregate=qbe_is_aggregate(type);
    int align=variable_alignment(type);
    size_t size=(size_t)type_size(type);

    // QBE's AMD64 ABI may access a partial eightbyte as a full word.
    if (type->kind==TYPE_STRUCTURE){
        size=(size+7)&~(size_t)7;
        if (align<8) align=8;
    }

    if (align>4 && (aggregate || slot->address_taken)){
        // The AMD64 backend can place mixed-alignment slots consecutively.
        // Reserve slack so addresses observed by C can be aligned explicitly.
        QbeRef storage=qbe_temp(function);
        fputc('\t',out);
        qbe_ref(out,storage);
        fprintf(out," =l alloc4 %zu\n",size+(size_t)align-1);
        QbeRef end=qbe_binary(function,'l',"add",storage,qbe_constant(align-1));
        qbe_definition(function,slot->address,'l',"and",end);
        fprintf(out,", %d\n",-align);
    }else{
        if (align<4) align=4;
        fputc('\t',out);
        qbe_ref(out,slot->address);
        fprintf(out," =l alloc%d %zu\n",align,size);
    }

    // QBE builds SSA before simplifying infeasible paths. A scalar read on
    // such a path still needs a definition, for example in 0 && x.
    if (!aggregate)
        qbe_store(function,type,qbe_constant(0),slot->address);
}

static void qbe_emit_function(FILE *out,Function *fn,Symbol **symbols){
    char *body=NULL;
    size_t body_size=0;
    QbeFunction function={
        .body=open_memstream(&body,&body_size),
        .symbols=symbols,
        .return_type=fn->fun_type->ret,
        .next_temp=(unsigned)fn->param_count
    };
    if (!function.body){
        perror("QBE function buffer");
        exit(1);
    }

    for (int i=0;i<fn->param_count;i++){
        Symbol *parameter=qbe_symbol(&function,fn->params[i]);
        QbeRef incoming={.kind=QBE_TEMP, .temp=(unsigned)i};
        QbeRef slot=qbe_address(&function,parameter);
        qbe_store(&function,parameter->type,incoming,slot);
    }

    lower_block_items(fn->body,fn->body_count,&function);
    if (!function.terminated)
        qbe_emit_implicit_return(&function);
    if (fclose(function.body)!=0){
        perror("QBE function buffer");
        exit(1);
    }

    Symbol *symbol=qbe_symbol(&function,fn->name);
    if (symbol->global) fputs("export ",out);
    fputs("function ",out);
    if (function.return_type->kind!=TYPE_VOID){
        qbe_abi_type(out,function.return_type);
        fputc(' ',out);
    }
    fprintf(out,"$%s(",fn->name);
    for (int i=0;i<fn->param_count;i++){
        if (i) fputs(", ",out);
        qbe_abi_type(out,fn->fun_type->params[i]);
        fprintf(out," %%v%d",i);
    }
    fputs(") {\n@.entry\n",out);

    function.body=out;
    while (function.slots){
        QbeSlot *slot=function.slots;
        qbe_emit_slot(&function,slot);
        function.slots=slot->next;
        free(slot);
    }
    fwrite(body,1,body_size,out);
    fputs("}\n\n",out);
    free(body);
}
