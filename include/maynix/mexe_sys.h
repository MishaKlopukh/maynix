#ifndef MAYNIX_MEXE_SYS_H
#define MAYNIX_MEXE_SYS_H

/* Standard-C syscall wrappers for MEX2 standalone apps when compiled with mcc.
 * Ignored under legacy maynix_cc (which provides these as compiler built-ins). */
#ifdef __MCC__

static int _mexe_sys(int num, int a0, int a1, int a2) {
    asm("    PUSH #FP+5");
    asm("    PUSH #FP+4");
    asm("    PUSH #FP+3");
    asm("    PUSH #FP+2");
#ifdef __MAYN64__
    asm("    #0x1000000000011 ~> IP");
#else
    asm("    #0x100011 ~> IP");
#endif
    asm("    SP+4 ~> SP");
    asm("    #FP ~> SP");
    asm("    POP FP");
    asm("    POP RP");
    asm("    RET");
    return num + a0 + a1 + a2;
}

#define peek(a)             (*(int *)(a))
#define poke(a, v)          (*(int *)(a) = (v))

#define read(fd, b, n)      _mexe_sys(2,  (int)(fd), (int)(b), (int)(n))
#define write(fd, b, n)     _mexe_sys(3,  (int)(fd), (int)(b), (int)(n))
#define open(p, f)          _mexe_sys(4,  (int)(p),  (int)(f), 0)
#define close(fd)           _mexe_sys(5,  (int)(fd), 0, 0)
#define unlink(p)           _mexe_sys(6,  (int)(p),  0, 0)
#define mkdir(p)            _mexe_sys(7,  (int)(p),  0, 0)
#define chdir(p)            _mexe_sys(8,  (int)(p),  0, 0)
#define getpid()            _mexe_sys(9,  0, 0, 0)
#define ticks()             _mexe_sys(10, 0, 0, 0)
#define putint(v)           _mexe_sys(11, (int)(v), 0, 0)
#define puts(s)             _mexe_sys(12, (int)(s), 0, 0)
#define putc(c)             _mexe_sys(13, (int)(c), 0, 0)
#define putchar(c)          _mexe_sys(13, (int)(c), 0, 0)
#define getc()              _mexe_sys(14, 0, 0, 0)
#define getchar()           _mexe_sys(14, 0, 0, 0)
#define sync()              _mexe_sys(15, 0, 0, 0)
#define bank_alloc()        _mexe_sys(16, 0, 0, 0)
#define bank_free(b)        _mexe_sys(17, (int)(b), 0, 0)
#define bank_map(s, b)      _mexe_sys(18, (int)(s), (int)(b), 0)
#define sdiv(a, b)          _mexe_sys(19, (int)(a), (int)(b), 0)
#define smod(a, b)          _mexe_sys(20, (int)(a), (int)(b), 0)
#define stat(p, st)         _mexe_sys(21, (int)(p), (int)(st), 0)
#define sys_stat(p, st)     _mexe_sys(21, (int)(p), (int)(st), 0)
#define sys_readdir(d,i,n)  _mexe_sys(22, (int)(d), (int)(i), (int)(n))
#define readdir_at(d,i,n,s) ((void)(s), _mexe_sys(22, (int)(d), (int)(i), (int)(n)))
#define getcwd(b, c)        _mexe_sys(23, (int)(b), (int)(c), 0)
#define sys_argc()          _mexe_sys(24, 0, 0, 0)
#define sys_argv(i)         _mexe_sys(25, (int)(i), 0, 0)
#define hwinfo(p)           _mexe_sys(29, (int)(p), 0, 0)
#define rename(o, n)        _mexe_sys(30, (int)(o), (int)(n), 0)
#define gfx_sys(op, a, b)   _mexe_sys(32, (int)(op), (int)(a), (int)(b))
#define lseek(fd, o, w)     _mexe_sys(33, (int)(fd), (int)(o), (int)(w))
#define res_req(k)          _mexe_sys(34, (int)(k), 0, 0)
#define res_rel(k, u)       _mexe_sys(35, (int)(k), (int)(u), 0)
#define dup(fd)             _mexe_sys(36, (int)(fd), 0, 0)
#define dup2(o, n)          _mexe_sys(37, (int)(o), (int)(n), 0)
#define pipe(fds)           _mexe_sys(38, (int)(fds), 0, 0)
#define system(c)           _mexe_sys(40, (int)(c), 0, 0)
#define sh_exec(c)          _mexe_sys(40, (int)(c), 0, 0)
#define getenv(n)           _mexe_sys(41, (int)(n), 0, 0)
#define setenv(n, v, o)     _mexe_sys(42, (int)(n), (int)(v), (int)(o))
#define unsetenv(n)         _mexe_sys(43, (int)(n), 0, 0)
#define env_at(i, b, c)     _mexe_sys(44, (int)(i), (int)(b), (int)(c))
#define spawn(p, av, fl)    _mexe_sys(45, (int)(p), (int)(av), (int)(fl))
#define waitpid(pid, st, o) _mexe_sys(46, (int)(pid), (int)(st), (int)(o))
#define kill(pid, sig)      _mexe_sys(47, (int)(pid), (int)(sig), 0)
#define kstat(op, a, b)     _mexe_sys(53, (int)(op), (int)(a), (int)(b))
#define dma_sys(op, a, b)   _mexe_sys(54, (int)(op), (int)(a), (int)(b))
#define fpu_sys(op, a, b)   _mexe_sys(55, (int)(op), (int)(a), (int)(b))
#define thread_sys(op, a, b)  _mexe_sys(56, (int)(op), (int)(a), (int)(b))
#define smp_job_sys(op, a, b) _mexe_sys(57, (int)(op), (int)(a), (int)(b))
#define isatty(fd)            _mexe_sys(51, (int)(fd), 0, 0)
#define tty_ctl(op, arg)      _mexe_sys(52, (int)(op), (int)(arg), 0)
#define openpty(fds)          _mexe_sys(58, 0, (int)(fds), 0)
#define pty_set_size(fd,c,r)  _mexe_sys(58, 1, (int)(fd), (((r) & 0xFFFF) << 16) | ((c) & 0xFFFF))
#define pty_get_size(fd)      _mexe_sys(58, 2, (int)(fd), 0)
#define pty_avail(fd)         _mexe_sys(58, 3, (int)(fd), 0)
#define usleep(cyc)           _mexe_sys(67, (int)(cyc), 0, 0)
#define sched_yield()         _mexe_sys(68, 0, 0, 0)

#endif /* __MCC__ */
#endif /* MAYNIX_MEXE_SYS_H */
