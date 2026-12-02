static char qbe_value_type(Type *type){
    switch (type->kind){
        case TYPE_CHAR: case TYPE_SCHAR: case TYPE_UCHAR:
        case TYPE_INT: case TYPE_UINT:
            return 'w';
        case TYPE_LONG: case TYPE_ULONG: case TYPE_POINTER:
        case TYPE_ARRAY: case TYPE_STRUCTURE: case TYPE_FUNCTION:
            return 'l';
        case TYPE_DOUBLE:
            return 'd';
        case TYPE_VOID:
            break;
    }
    fprintf(stderr,"Codegen Error: invalid QBE value type\n");
    exit(1);
}

static void qbe_abi_type(FILE *out,Type *type){
    if (type->kind==TYPE_STRUCTURE) fprintf(out,":%s",type->tag);
    else if (is_character_type(type)) fputs(type_is_signed(type) ? "sb" : "ub",out);
    else if (type->kind!=TYPE_VOID) fputc(qbe_value_type(type),out);
}

static int variable_alignment(Type *type){
    //System V requires 16-byte alignment for array objects of at least 16 bytes.
    if (type->kind==TYPE_ARRAY && type_size(type)>=16) return 16;
    return type_alignment(type);
}

static void qbe_type_member(FILE *out,Type *type){
    unsigned long count=1;
    while (type->kind==TYPE_ARRAY){
        count*=type->count;
        type=type->referenced;
    }
    if (type->kind==TYPE_STRUCTURE) fprintf(out,":%s",type->tag);
    else fputc(is_character_type(type) ? 'b' : qbe_value_type(type),out);
    if (count>1) fprintf(out," %lu",count);
}

static void qbe_emit_type(FILE *out,StructEntry *entry){
    if (!entry) return;
    //New definitions are prepended to the table. QBE needs dependencies first.
    qbe_emit_type(out,entry->next);
    fprintf(out,"type :%s = align %d { ",entry->tag,entry->alignment);
    for (int i=0;i<entry->member_count;i++){
        if (entry->is_union) fputs("{ ",out);
        else if (i) fputs(", ",out);
        qbe_type_member(out,entry->members[i].type);
        if (entry->is_union) fputs(" } ",out);
    }
    fputs("}\n",out);
}

static void qbe_emit_types(FILE *out){
    qbe_emit_type(out,type_table);
}

static void qbe_static_init(FILE *out,const StaticInit *init){
    switch (init->type){
        case INIT_ZERO: fprintf(out,"z %ld",init->value); break;
        case INIT_CHAR: case INIT_UCHAR: fprintf(out,"b %ld",init->value); break;
        case INIT_INT: case INIT_UINT: fprintf(out,"w %ld",init->value); break;
        case INIT_LONG: case INIT_ULONG: fprintf(out,"l %ld",init->value); break;
        case INIT_DOUBLE: {
            long bits;
            memcpy(&bits,&init->dvalue,sizeof(bits));
            fprintf(out,"l %ld",bits);
            break;
        }
        case INIT_POINTER: fprintf(out,"l $%s",init->pointer_name); break;
        case INIT_STRING:
            fputs("b \"",out);
            for (int i=0;i<init->string.bytes.length;i++){
                fprintf(out,"\\%03o",(unsigned int)(unsigned char)init->string.bytes.data[i]);
            }
            if (init->string.null_terminated) fputs("\\000",out);
            fputc('"',out);
            break;
    }
}

static void qbe_emit_data(FILE *out,Symbol *symbols){
    for (Symbol *entry=symbols;entry;entry=entry->next){
        if (entry->attr_type!=SYMBOL_ATTR_STATIC && entry->attr_type!=SYMBOL_ATTR_CONSTANT) continue;
        if (entry->init.type==INITIAL_NONE) continue;
        if (entry->global) fputs("export ",out);
        if (entry->attr_type==SYMBOL_ATTR_CONSTANT){
#ifdef __APPLE__
            fputs("section \"__TEXT\" \"__cstring,cstring_literals\" ",out);
#else
            fputs("section \".rodata\" ",out);
#endif
        }
        fprintf(out,"data $%s = align %d { ",entry->name,variable_alignment(entry->type));
        if (entry->init.type==INITIAL_TENTATIVE){
            fprintf(out,"z %d",type_size(entry->type));
        }else{
            for (int i=0;i<entry->init.value.count;i++){
                if (i) fputs(", ",out);
                qbe_static_init(out,&entry->init.value.items[i]);
            }
        }
        fputs(" }\n",out);
    }
}
