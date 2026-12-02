static void emit_qbe_program(FILE *out,Program *prog,Symbol **symbols){
    qbe_emit_types(out);
    qbe_emit_data(out,*symbols);
    for (int i=0;i<prog->declaration_count;i++){
        Declaration *decl=prog->declarations[i];
        if (decl->type==DECL_FUN && decl->fun->has_body)
            qbe_emit_function(out,decl->fun,symbols);
    }
}

static char *path_with_suffix(const char *path,const char *suffix){
    const char *slash=strrchr(path,'/');
    const char *name=slash ? slash+1 : path;
    const char *dot=strrchr(name,'.');
    size_t length=dot && dot!=name ? (size_t)(dot-path) : strlen(path);
    if (!*suffix && length==strlen(path))
        suffix=".out";
    char *result=malloc(length+strlen(suffix)+1);
    if (!result){
        perror("malloc");
        exit(1);
    }
    memcpy(result,path,length);
    strcpy(result+length,suffix);
    return result;
}

static int temporary_file(const char *prefix,char **path){
    const char *tmpdir=getenv("TMPDIR");
    if (!tmpdir || !*tmpdir)
        tmpdir="/tmp";
    const char *directory=prefix ? "" : tmpdir;
    const char *stem=prefix ? prefix : "/lemon-cc";
    const char suffix[]=".XXXXXX";
    size_t length=strlen(directory)+strlen(stem)+sizeof(suffix);
    *path=malloc(length);
    if (!*path){
        perror("malloc");
        exit(1);
    }
    snprintf(*path,length,"%s%s%s",directory,stem,suffix);
    int fd=mkstemp(*path);
    if (fd<0){
        perror(*path);
        free(*path);
        *path=NULL;
    }
    return fd;
}

static int run_compiler_tool(char *const args[],const char *fallback){
    pid_t child=fork();
    if (child<0){
        perror("fork");
        return 1;
    }
    if (child==0){
        execvp(args[0],args);
        if (errno==ENOENT && fallback)
            execv(fallback,args);
        perror(args[0]);
        _exit(127);
    }
    int status;
    pid_t result;
    do {
        result=waitpid(child,&status,0);
    } while (result<0 && errno==EINTR);
    if (result<0){
        perror("waitpid");
        return 1;
    }
    if (WIFSIGNALED(status)){
        fprintf(stderr,"%s terminated by signal %d\n",args[0],WTERMSIG(status));
        return 1;
    }
    return WEXITSTATUS(status);
}

static int compile_qbe(Program *prog,Symbol **symbols,const char *input_path,
                       int codegen_only,int assembly_only,int object_only,
                       char *const libs[],int lib_count){
    char *ir_path=NULL;
    char *asm_path=NULL;
    char *output=NULL;
    int result=1;

    int ir_fd=temporary_file(NULL,&ir_path);
    if (ir_fd<0)
        return 1;
    FILE *ir=fdopen(ir_fd,"w");
    if (!ir){
        perror(ir_path);
        close(ir_fd);
        goto cleanup;
    }
    emit_qbe_program(ir,prog,symbols);
    int ir_error=ferror(ir);
    if (fclose(ir)!=0 || ir_error){
        perror(ir_path);
        goto cleanup;
    }

    if (!codegen_only)
        output=path_with_suffix(input_path,assembly_only ? ".s" : object_only ? ".o" : "");
    int asm_fd=temporary_file(assembly_only && !codegen_only ? output : NULL,&asm_path);
    if (asm_fd<0)
        goto cleanup;
    if (close(asm_fd)!=0){
        perror(asm_path);
        goto cleanup;
    }

    char *qbe=getenv("QBE");
    const char *fallback=NULL;
    if (!qbe || !*qbe){
        qbe="qbe";
#ifdef LOCAL_QBE
        fallback=LOCAL_QBE;
#endif
    }
    char *qbe_args[]={qbe,"-o",asm_path,ir_path,NULL};
    if (run_compiler_tool(qbe_args,fallback)!=0)
        goto cleanup;

    if (codegen_only){
        result=0;
    }else if (assembly_only){
        if (rename(asm_path,output)!=0)
            perror(output);
        else
            result=0;
    }else{
        char *gcc_args[10+lib_count];
        int n=0;
        gcc_args[n++]="gcc";
        if (object_only)
            gcc_args[n++]="-c";
        gcc_args[n++]="-x";
        gcc_args[n++]="assembler";
        gcc_args[n++]=asm_path;
        gcc_args[n++]="-x";
        gcc_args[n++]="none";
        gcc_args[n++]="-o";
        gcc_args[n++]=output;
        if (!object_only)
            for (int i=0;i<lib_count;i++)
                gcc_args[n++]=libs[i];
        gcc_args[n]=NULL;
        result=run_compiler_tool(gcc_args,NULL)==0 ? 0 : 1;
    }

cleanup:
    if (asm_path)
        unlink(asm_path);
    unlink(ir_path);
    free(output);
    free(asm_path);
    free(ir_path);
    return result;
}
